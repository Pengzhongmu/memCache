# MemCache 三级缓存 Spec 评审意见

**被评审文档**：`doc/spec_three_tier_cache.md`
**评审日期**：2026-05-27
**评审方式**：人工评审 + 代码交叉验证

---

## 评审结论：不通过（需修改后重审）

**阻断项**：1 个 Critical + 3 个 Major

---

## 问题清单

### Critical（必须修复）

#### C1. MoveTo(true) 取首个 blob 的 type 存在介质误判

- **位置**：Spec 4.5 节；代码 `mmc_mem_obj_meta.cpp:132-142`
- **问题**：`MoveTo(true)` 遍历 `blobs_` 取第一个非空 blob 的 type 作为源介质。当 key 同时持有多种介质 blob 时（如 DRAM + SSD），取到的可能是 DRAM，导致 `MoveDown(DRAM)` 返回 `MEDIA_SSD`（正确）；但如果取到 SSD，`MoveDown(SSD)` 返回 `MEDIA_NONE`，进入 Remove 而非淘汰到 SSD。更隐蔽的情况：`blobs_` 顺序取决于历史 `AddBlob` 调用顺序，行为不确定。当前 `EvictCallBackFunction`（`mmc_meta_manager.cpp:670`）通过 `MoveUp(dstMedium)` 反推 srcMedium 缓解了部分问题，但 MoveTo 本身的不确定语义仍是隐患。
- **修复建议**：`EvictCallBackFunction` 中淘汰时已知要淘汰哪个介质（即触发水线溢出的介质），应**显式传入 srcMediaType** 而非依赖 `MoveTo` 的顺序行为。或者修改 `MoveTo` 签名为 `MoveTo(bool down, MediaType hintType = MEDIA_NONE)`，当 hintType 有效时直接基于 hintType 计算，不取首个 blob。

---

### Major（应该修复）

#### M1. 全局 Lease 处理流程未做全量审计，存在遗漏

- **位置**：Spec 8 节、5.3 节、9 节
- **问题**：基于代码 `mmc_blob_state.cpp:58-66` 的现有状态转换表，Lease 机制覆盖了 ALLOCATED→READABLE 的写保护和 READABLE→REMOVING 的读保护。但 Spec 中新增的多个操作流程**未标注 Lease 的介入点**，需要逐操作对齐：

| 操作 | Spec 位置 | Lease 应介入点 | 当前 Spec 是否描述 |
|------|----------|---------------|-------------------|
| DRAM→SSD 淘汰：Alloc SSD blob | 5.1 | ALLOCATED → LeaseAdd（写保护） | 未描述 |
| DRAM→SSD 淘汰：CopyBlob 完成 | 5.1 | WRITE_OK → LeaseRemove + 转为 READABLE | 未描述 |
| SSD→DRAM 回温：Alloc DRAM blob | 5.3 | ALLOCATED → LeaseAdd | 未描述 |
| SSD→DRAM 回温：Alloc 失败 | 5.3/9 | ALLOCATED → LeaseRemove（清理） | **缺失** |
| SSD→DRAM 回温：CopyBlob 完成 | 5.3 | WRITE_OK → LeaseRemove + 转为 READABLE | 未描述 |
| SSD 淘汰：REMOVE_START | 5.2 | READABLE → LeaseWait → REMOVING | 未描述 |
| SSD 回温期间读 SSD | 5.3 | READABLE → READ_START → LeaseAdd | 未描述 |
| 回温后 Client 读 DRAM | 5.3 | READABLE → READ_START → LeaseAdd + READ_FINISH → LeaseRemove | 未描述 |

- **修复建议**：
  1. 在 5.1、5.2、5.3 各节数据流中标注每个 Lease 操作点（用 `[Lease: Add/Remove/Wait]` 标记）
  2. 特别补充：回温 DRAM Alloc 失败时 **必须 LeaseRemove** 清理已分配的 DRAM blob，否则 blob 状态为 ALLOCATED 且被 Lease 锁住，到 TTL 超时前（2s）其他操作无法对其进行 REMOVE_START
  3. 补充 8 节与现有状态转换表（`mmc_blob_state.cpp`）的兼容性说明——新增的"超时等待"机制是否需要扩展状态转换表

#### M2. 所有处理流程缺少失败回滚路径

- **位置**：Spec 5.1、5.2、5.3、5.5 节
- **问题**：Spec 各数据流主要描述了正常路径上每一步成功后的下一步，未系统性地覆盖"中间步骤失败后如何回退已执行步骤的副作用"。需要逐操作补充回滚路径：

| 操作流程 | 失败点 | 已执行的副作用 | 回滚动作 | Spec 是否描述 |
|----------|--------|---------------|----------|--------------|
| DRAM→SSD 淘汰 | Alloc SSD 成功，CopyBlob 失败 | SSD blob 已分配（ALLOCATED 状态） | Free SSD blob（释放 Allocation） | 部分描述（5.1 第 6 步写了 Free SSD blob） |
| DRAM→SSD 淘汰 | CopyBlob 成功，FreeBlobs(DRAM) 失败 | SSD blob READABLE，DRAM blob 仍在 | 取决于策略——保留两份或重试 Free DRAM | 未描述 |
| SSD→DRAM 回温 | Alloc DRAM 成功，CopyBlob 失败 | DRAM blob 已分配（ALLOCATED + LeaseAdd），SSD blob LeaseAdd 中 | Free DRAM blob + LeaseRemove(DRAM) + LeaseRemove(SSD) | 未完整描述 |
| SSD→DRAM 回温 | CopyBlob 成功，UpdateState(WRITE_OK) 失败 | DRAM blob 处于 WRITE_OK 但状态未转 READABLE | 重试 UpdateState 或 Free DRAM blob | 未描述 |
| SSD 淘汰 | Erase metaContainer 成功，ubsIoProxy_->Delete 失败 | 元数据已删除，SSD 实际数据残留 | 通过 Backup 同步元数据回 MetaService 后重新淘汰 | 部分描述（9 节一句话提及） |
| Remove（含 SSD） | Erase + FreeBlobs 成功，ubsIoProxy_->Delete 失败 | 同 SSD 淘汰 | 同上 | 未描述 |

- **修复建议**：
  1. 在 5.1、5.2、5.3、5.5 各节中为每一步增加"失败 → 回滚"分支注释，格式如 `[失败: 回滚动作]`
  2. 特别关注涉及多个 blob 状态变更的操作（如回温涉及 SSD Lease + DRAM Lease），回滚时需成对清理，避免残留 Lease 锁
  3. 与 M1（Lease 审计）协同修改——回滚路径中的 LeaseRemove 也要标注

#### M3. 缺少 Backup SSD 元数据同步独立章节

- **位置**：Spec 新增章节
- **问题**：SSD 不同于 HBM/DRAM——HBM/DRAM 的 blob 生命周期完全由 MetaService 控制，数据与元数据一致性强。但 SSD 淘汰、Remove、故障恢复等场景下，元数据（metaContainer）与实际数据（UBSIO）可能出现不一致。Spec 目前仅在 9 节错误处理表中零散提及，缺少系统性的同步机制说明。需要单独章节覆盖以下两个核心场景：

  **场景 A — 重新选主后的 SSD 元数据同步**：
  - K8s HA 模式下，Leader 切换后新主需要从 Backup 恢复 MetaContainer
  - Backup 中 SSD blob 的恢复路径已在 m5 中说明（按 mediaType 分流）

  **场景 B — SSD 淘汰/Remove 的 Delete 失败回写**：
  - 当前流程：Erase metaContainer → 异步 Delete UBSIO
  - 若 Delete 失败，元数据已删除，SSD 残留数据成为"孤儿"
  - Spec 9 节提到"通过 Backup 元数据同步机制在主节点恢复该 key 的 SSD blob 信息，后续重新淘汰删除"，但未展开具体步骤

- **修复建议**：
  1. 新增独立章节（建议编号为第 9 节或附录），标题如"SSD 元数据同步与一致性保证"
  2. 场景 A 至少覆盖：Leader 切换 → Backup 恢复 → 遍历 UBSIO 现有 key → 与 MetaContainer 做 diff → 清理孤儿数据
  3. 场景 B 至少覆盖：Delete 失败 → 构造该 key 的 MmcMemBlobDesc（GVA=0, MEDIA_SSD）→ 写回 MetaContainer → 标记为待重试删除 → 异步重试或等待下次淘汰
  4. 不需要深入到 Backup 格式层面，但需要把同步的**流程和触发条件**说清楚

---

### Minor（建议修复）

#### m1. 配置项命名需与既有字段一致

- **位置**：Spec 3.1、3.5 节
- **问题**：配置文件侧为 `ock.mmc.local_service.ssd.size`，结构体侧为 `localSSDSize`。需与既有 DRAM/HBM 字段命名对齐。当前 `mmc_local_service_config_t` 中的现有字段统一使用 `lowerCamelCase`（如 `localDramSize`），Spec 中 `localSSDSize` 符合此规则。但配置键名需确认是否遵循 `local_service.<介质缩写>.size` 模式，如已有 `ock.mmc.local_service.dram.size`。
- **修复建议**：在 Spec 3.1 节配置示例中与既有 DRAM/HBM 配置放在一起，直观展示命名一致性。如实际不一致，修正为一致。

#### m2. 明确声明本次仅支持同 rank 回温

- **位置**：Spec 1.3 约束、12 节待定项
- **问题**：5.3 节未明确声明"本次仅支持同 rank 内 SSD→DRAM 回温"。虽然后续 Plan 不覆盖跨 rank，但 Spec 应先建立这个边界约束。
- **修复建议**：1.3 约束新增一条"本次回温仅支持同一 rank 内 SSD→DRAM，跨 rank 回温列入后续迭代"。12 节待定项中列出"跨 rank SSD 回温（需 midBlob 中转方案）"。

#### m3. 水线参数与各介质容量关系需明确，缺少设计动机说明

- **位置**：Spec 3.4 节
- **问题**：3.4 节写"复用现有全局水线参数，不做按介质区分"，但有以下遗漏：
  1. 未说明水线参数如何作用于不同介质——当前 `evict_threshold_high/low` 是一个百分比值，作用于各介质**各自**的容量（例如 HBM 100GB 的 90% = 90GB，SSD 1TB 的 90% = 900GB），Spec 应明确此计算关系
  2. **未说明为什么不做按介质区分**——本次是为了快速实现，参照 HBM/DRAM 已有的水线参数直接适用于 SSD，后续根据验证情况判断是否新增 SSD 独立水线参数
- **修复建议**：
  1. 在 3.4 节补充"水线百分比（如 90%）对 HBM/DRAM/SSD 三个介质统一适用，各介质的实际触发阈值 = 百分比 × 该介质容量"
  2. 在 3.4 节或 12 节明确说明"当前为快速实现参照 HBM/DRAM 水线参数，后续根据线上验证情况决定是否新增 SSD 独立水线配置"

#### m4. 补充重复回温的去重机制

- **位置**：Spec 5.3 节
- **问题**：11.3 测试要点提到"多个 Get 同时命中 SSD 同一 key → 仅触发一次回温"，但 5.3 节数据流未描述此去重逻辑。
- **修复建议**：在 5.3 节步骤"触发回温"之后、Alloc DRAM 之前增加判断："若 objMeta 中已存在 ALLOCATED 或 WRITE_OK 状态的 DRAM blob（说明已有请求在执行回温），则等待该 blob 转为 READABLE 后返回，不重复触发"。

#### m5. RebuildMeta 恢复路径需补充按介质类型分流的说明

- **位置**：Spec 9 节
- **问题**：9 节表写"MetaService 重启 → SSD Allocator 通过 Backup 恢复重建"，方案已确认：RebuildMeta 时通过 blob 的 `mediaType_` 字段识别 MEDIA_SSD，分流到 `MmcSsdBlobAllocator::BuildFromBlobs`，非 SSD 走原有 `MmcBlobAllocator::BuildFromBlobs`。现有 `MmcMemBlobDesc` 序列化已包含 `mediaType_` 字段，无需格式变更。但 Spec 正文未记录此分流逻辑。
- **修复建议**：在 9 节或新增 9.1 子节中补充一句话：RebuildMeta 遍历 blobMap_ 时按 `mediaType_` 分流——`MEDIA_SSD` 走 `MmcSsdBlobAllocator::BuildFromBlobs`（累加 allocatedSize_），其余走 `MmcBlobAllocator::BuildFromBlobs`（重建地址树）。

---

### Suggestion（可选优化）

#### s1. 1.2 目标中补充 Lease 并发优化

1.2 节目前未列出第 8 节的 Lease 优化目标。建议新增一条："Get 请求在 Blob 处于写入状态（ALLOCATED/WRITE_OK）时以超时等待替代直接返回不存在，解决写入期间并发读不可见问题"。

#### s2. 淘汰失败移除 key 的策略建议增加日志和监控

虽然淘汰失败后 Remove key 是当前设计决策（目的是释放 DRAM 空间），但这是一个有数据丢失风险的操作。建议在 5.1 节补充：1) Remove 前打 WARN 级别日志记录原因；2) 建议增加淘汰失败次数的 Prometheus 指标，便于线上监控。

#### s3. Put 多副本不写 SSD 的约束建议前置到 1.3 节

11.1 测试要点提到"Put 多副本 → 不落 SSD"，这个约束在 1.3 节没有明确。建议在 1.3 约束中补充"Put 路径不产生 SSD 数据，SSD 数据唯一来源是 DRAM 淘汰"（与 5.4 节呼应）。

#### s4. 多 SSD 副本策略的设计动机需在 Spec 中说明

当前 Spec 对"是否允许多 SSD 副本"没有明确表态。经确认设计方案为**允许多 SSD 副本**——原因是 `mmc_put` 支持多副本内存策略（如 4 个 DRAM 副本分布在多个 rank），DRAM 水线触发时，各 rank 独立判断本 rank SSD 层是否有空间、是否已存在同 key 的 blob，满足条件则各自淘汰产生 SSD 副本。建议在 1.2 或 4.5 节将此设计决策及其动机记录在案，避免后续阅读 Spec 时产生"是否应该去重"的疑问。

---

## 代码交叉验证结果

| Spec 引用 | 代码实际 | 一致性 |
|-----------|---------|--------|
| MoveUp/MoveDown 宏 `mmc_types.h:84-108` | 已确认，含 MEDIA_SSD 分支 | ✅ 一致 |
| MEDIA_SSD 枚举 `mmc_types.h:80` | 已存在，为第 3 个枚举值 | ✅ 一致 |
| MmcMemBlobDesc 结构 `mmc_blob_common.h:22-50` | GVA=UINT64_MAX 默认值，SSD 时 GVA=0 有效 | ✅ 兼容 |
| MmcBlobAllocator 基类 `mmc_blob_allocator.h:42-107` | 含 addressTree_/sizeTree_/capacity_/allocatedSize_ | ✅ 一致 |
| BlobCopyRequest `mmc_msg_client_meta.h:684-715` | 仅含 srcBlob_/dstBlob_，无 midBlob_ | ✅ 同 rank 场景够用 |
| 状态转换表 `mmc_blob_state.cpp:58-66` | ALLOCATED/READABLE/REMOVING 三态 + Lease | ✅ 一致 |
| EvictCallBackFunction `mmc_meta_manager.cpp:661-709` | MoveTo(true) → MoveUp(dst) 获取 srcMedium | ⚠️ 见 C1 |
| FreeBlobs `mmc_mem_obj_meta.cpp:44+` | 按 filter 匹配释放 blob | ✅ 兼容 SSD |
| ubsIoEnable 引用 | 15 个文件中使用 | ⚠️ 删除影响面大 |

---

## 修订后重审要求

修改 Spec 后，请一并提交变更说明，标注每个问题的修点。重审不再逐行全量检查，聚焦于本次标注的 Critical + Major 项是否已修正确认。

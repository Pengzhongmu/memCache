# UBSIO/SSD 安全审查报告

## 审查概要

- **审查范围**: 7 个 UBSIO/SSD 实现提交，38 个 `src/` 文件
- **审查维度**: 11 个（内存泄露、死锁、数值溢出、除零、空指针、入参校验、分支异常、数组越界、资源泄露、跨节点校验、日志不规范）
- **发现问题**: 2 个 High, 3 个 Medium, 5 个后续修复

---

## High

### H1: SsdPreFreeHandler 静态回调在 Stop 后未重置——潜在 UAF

**文件**: `src/memcache/csrc/entities/mmc_mem_blob.cpp:17`, `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:118-125`, `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:130-138`

**根因**: `ssdPreFreeHandler_` 是 `MmcMemBlob` 的 **静态** `std::function` 成员，在 `MmcMetaManager::Start()` 中通过 lambda 捕获 `this`:
```cpp
MmcMemBlob::ssdPreFreeHandler_ = [this](const std::string &key, const MmcMemBlobDesc &desc) -> Result {
    Result ret = BlobDeleteRpc(key, desc);
    ...
};
```
`MmcMetaManager::Stop()` 未将 `ssdPreFreeHandler_` 重置为 `nullptr`。析构函数 `~MmcMetaManager()` 调用 `Stop()` 后，静态 handler 仍持有已析构对象的 `this` 指针。如果此后任何代码路径调用 `MmcMemBlob::SsdPreFree`（如在 `FreeBlobs` 中），将导致 use-after-free。

当前 `threadPool_->Destroy()` 在 `Stop()` 中先于 `started_ = false` 调用，会等待所有任务完成，因此在正常 shutdown 流程中 handler 不会被触发。但若未来引入新的异步释放路径或 shutdown 顺序变更，此问题将成为隐患。

**触发条件**: `MmcMetaManager` 析构后，有任何代码路径触发 `FreeBlobs` → `SsdPreFree` 调用链。

**修复建议**: 在 `MmcMetaManager::Stop()` 中重置 handler:
```cpp
MmcMemBlob::ssdPreFreeHandler_ = nullptr;
```

---

### H2: SsdBlobAllocator 中 AllocSizeAlignUp 溢出返回值未被调用方处理

**文件**: `src/memcache/csrc/meta_service/mmc_blob_allocator.h:125,136` 结合 `src/memcache/csrc/meta_service/mmc_blob_allocator.cpp:244-253`

**根因**: `AllocSizeAlignUp` 在输入过大时返回 `UINT64_MAX`（第 249 行），但调用方 `MmcSsdBlobAllocator::CanAlloc` 和 `Alloc` 直接使用该返回值参与加法运算:
```cpp
// CanAlloc line 125:
bool can = (capacity_ >= allocatedSize_ + AllocSizeAlignUp(blobSize));
// Alloc line 138:
if (allocatedSize_ + alignedSize > capacity_)
```
当 `AllocSizeAlignUp` 返回 `UINT64_MAX` 时，`allocatedSize_ + UINT64_MAX` 会回绕为一个极小值，导致 `capacity_ >= 回绕值` 恒为 true，从而绕过容量检查，分配出超过容量的 blob。

**触发条件**: 传入一个接近 `UINT64_MAX - 4096 + 1` 的 `blobSize`，使得 `AllocSizeAlignUp` 返回 `UINT64_MAX`。

**修复建议**: 在 `CanAlloc` 和 `Alloc` 中检查 `AllocSizeAlignUp` 返回值是否为 `UINT64_MAX`，若是则直接返回 false / nullptr。

---

---

## Medium

### M1: RewarmFromSSD 中 UpdateState(MMC_ALLOCATED_OK) 返回值未检查

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:834`

**根因**: `newBlobs[0]->UpdateState(MMC_ALLOCATED_OK)` 的返回值被忽略。如果状态更新失败（例如 blob 当前状态不允许此转换），blob 保持 NONE 状态，后续 `AddBlob`、RPC CopyBlob、`UpdateState(MMC_WRITE_OK)` 都基于错误状态执行。

**修复建议**: 检查返回值，失败时释放已分配的 blob 并返回错误。

---

### M2: DestroyBm 将正常未初始化场景当作错误处理

**文件**: `src/memcache/csrc/local_service/mmc_local_service_default.cpp:141`

**根因**: `MMC_RETURN_ERROR(bmProxyPtr_ == nullptr, "bm proxy has not been initialized.")` —— 当 `bmProxyPtr_` 为 nullptr 时（例如 `Start()` 在 `InitBm()` 之前失败），此宏会打印 ERROR 级别日志并返回 `MMC_ERROR`。但这是正常的未初始化状态，不应记为 ERROR 级别。虽然 `Stop()` 忽略返回值不会导致功能问题，但 ERROR 日志会干扰监控告警。

**修复建议**: 改为 `if (bmProxyPtr_ == nullptr) { MMC_LOG_WARN("bm proxy has not been initialized, skip destroy"); return MMC_OK; }`。

---

### M3: FillObjMetaWithRewarm 中 ssdBlob->UpdateState 返回值未检查

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:99`

**根因**: `ssdBlob->UpdateState(key, opRankId, opSeq, MMC_READ_START)` 返回值被丢弃。如果状态更新失败，`ssdBlob` 未被标记为 READING，但后续仍会触发 RewarmFromSSD。这可能导致并发 Get 重复触发回温。

**修复建议**: 检查返回值，失败时直接返回错误或回退到返回 SSD blob。

---

---

## 后续修复

以下发现当前影响较低或已有缓解措施，建议在后续迭代中处理。

### D1: CopyBlob SSD→DRAM 路径未校验 dst 缓冲区大小

**原编号**: H1

**文件**: `src/memcache/csrc/local_service/mmc_local_service_default.cpp:276`

**根因**: `src.mediaType_ == MEDIA_SSD` 分支中，`ubsIoProxyPtr_->Get(key, dst.gva_, src.size_)` 直接使用来自 RPC 反序列化的 `src.size_` 作为写入长度，未校验 `dst.gva_` 对应的 BM 缓冲区是否 >= `src.size_` 字节。

**`src.size_` 数据流追踪**:
1. MetaService 端 `CopyBlob`（`mmc_meta_manager.cpp:637`）通过 `blobs[0]->GetDesc()` 获取目标 blob 描述符，其中 `size_` 来自 GlobalAllocator 分配时设定的 `allocOpt.blobSize_`（line 621: `allocOpt.blobSize_ = srcBlob.size_`），而 `srcBlob` 是调用方传入的源 blob 描述符
2. 构造 `BlobCopyRequest{key, srcBlob, blobDesc}`（line 644），其中 `srcBlob` 包含源 blob 的 `size_`，`blobDesc` 包含目标 blob 的 `size_`
3. 通过 `metaNetServer_->SyncCall()` 经 RPC 发送至目标 rank 的 LocalService
4. LocalService 侧 `CopyBlob` 反序列化得到 `src` 和 `dst` 两个 `MmcMemBlobDesc`，直接使用 `src.size_` 作为 `ubsIoProxyPtr_->Get()` 的读取/写入长度

虽然正常流程中 MetaService 会按 `srcBlob.size_` 分配 DRAM blob，但 LocalService 侧直接信任 RPC 传入的值，无独立校验。

**触发条件**: MetaService 被攻破、RPC 消息被篡改、或软件 bug 导致 MetaService 传入了不匹配的 src/dst 大小。

**修复建议**: 在 `CopyBlob` 的 SSD→DRAM 分支中，增加校验 `src.size_ <= dst.size_`（或通过 BM proxy 查询 dst.gva_ 对应的实际分配大小），不匹配时拒绝操作。

---

### D2: RewarmFromSSD 重加锁后 InsertLru 可能覆盖并发 Remove

**原编号**: H4

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:864-872`

**根因**: `RewarmFromSSD` 在 line 837 `guard.unlock()` 释放 objMeta 锁后执行 RPC（最长 60 秒超时），并在 line 864 `guard.lock()` 重新获取锁。重加锁后代码调用 `newBlobs[0]->UpdateState(MMC_WRITE_OK)` 和 `metaContainer_->InsertLru(key, MEDIA_DRAM)`，**未验证** key 是否在 RPC 窗口期间被并发 Remove 删除。

**缓解因素**:
1. `MmcRef<MmcMemBlob>` 智能指针持有 `newBlobs[0]` 的引用，blob 对象本身不会被释放（无 UAF 风险）
2. `UpdateState` 内部有状态转换表校验（`mmc_mem_blob.cpp:29-34`），非法状态转换会被拒绝并返回 `MMC_UNMATCHED_STATE`

**剩余风险**: 即使 `UpdateState` 成功，`InsertLru(key, MEDIA_DRAM)` 会将已被 Remove 的 key 重新插入 LRU 容器，相当于撤销了并发 Remove 操作——属于正确性问题而非内存安全问题。

**触发条件**: 回温 RPC 期间（约 60 秒超时窗口），同一 key 被并发 Remove。

**修复建议**: 重加锁后通过 `metaContainer_->Get(key, ...)` 验证 key 是否仍存在，若已被 Remove 则回滚 DRAM 分配并返回错误。

---

### D3: metadata_ 内存 map 无上限控制

**原编号**: M2

**文件**: `src/memcache/csrc/meta_service/mmc_meta_service.cpp:260-265`

**根因**: `PutMetadata` 直接向 `std::map<std::string, std::string> metadata_` 插入，无容量限制。

**触发链路**: HTTP `PUT /metadata` 端点（`mmc_http_server.cpp:185`）→ `MmcRestApiFacade::PutMetadata(key, req.body)`（`mmc_rest_api_facade.cpp:108`）→ `MmcMetaService::PutMetadata(key, value)`（`mmc_meta_service.cpp:260`）→ `metadata_[key] = value`。这是对外暴露的 REST API，任何能访问 MetaService HTTP 端口的客户端均可调用，无频率限制和容量上限。`metadata_` 从外部持久化 store 改为纯内存存储后，如果被高频调用（正常业务或恶意触发），map 会无限增长直至 OOM。

**触发条件**: HTTP API `/metadata` PUT 端点被高频调用。

**修复建议**: 增加容量上限检查，或使用 LRU 淘汰策略限制 metadata_ 大小。

---

### D4: CopyBlob 失败时的清理路径可简化但无实际缺陷

**原编号**: M5

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:667-671`

**根因**: `CopyBlob` 中 `allocOpt.numBlobs_ = 1`（line 622），始终只分配单个 blob。失败清理路径 `globalAllocator_->Free(blob)` 遍历 `blobs` 释放已分配的 blob。

**分析**: 如果 `UpdateState(MMC_WRITE_OK)` 先成功再 `AddBlob` 失败（line 660-663），虽然 blob 状态已被更新为 READABLE，但 AddBlob 失败意味着 blob 未被挂载到 objMeta——仅需 Free 从分配器回收即可，无需额外从 objMeta 移除。清理路径是正确且充分的。

**修复建议**: 无需修改，当前清理逻辑正确。可考虑在清理路径增加 `MMC_LOG_WARN` 以便排障。

---

### D5: BlobDeleteRequest 反序列化后未校验字段合法性

**原编号**: M6

**文件**: `src/memcache/csrc/proto/mmc_msg_client_meta.h:961-969`, `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:394-401`

**根因**: `BlobDeleteRequest::Deserialize` 直接将网络数据反序列化到 `key_`、`rank_`、`blob_` 字段。`BlobDeleteRpc` 使用 `blob.rank_` 作为 RPC 目标 rank，不对 rank 值做范围校验（如是否在集群已知 rank 列表内）。

**数据来源**: 反序列化的数据来自网络 RPC 消息——远端节点通过 `metaNetServer_` 发送 `LM_BLOB_DELETE_REQ` 消息，`NetMsgUnpacker` 从原始网络字节流中解析出 `BlobDeleteRequest` 结构体。数据源是集群中任意建立 RPC 连接的对端节点，非本节点可信数据。虽然这不会导致内存安全问题，但恶意或损坏的消息可导致错误路由或探测。

**触发条件**: 恶意或损坏的 `BlobDeleteRequest` 消息。

**修复建议**: 在 `BlobDeleteRpc` 中校验 `blob.rank_` 是否在有效 rank 范围内。

---

## 总结

| 级别 | 数量 | 关键主题 |
|---|---|---|
| High | 2 | UAF、数值溢出绕过 |
| Medium | 3 | 返回值忽略、日志噪音 |
| 后续修复 | 5 | 缓冲区校验、并发正确性、OOM、清理路径、字段校验 |

**最优先修复项**: H1（SsdPreFreeHandler UAF）、H2（AllocSizeAlignUp 溢出检查）。

---

## 补充：关键路径日志与异常退出信息审计

审查了 7 个核心文件中 UBSIO/SSD 相关的所有函数，按以下三类标记缺失点：

### L1: 关键路径缺少入口/出口日志

#### L1.1 FillObjMetaWithRewarm — Get 核心路径无入口日志

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:43-46`

**问题**: 该函数是 Get 请求的热路径入口，回温触发、blob 选择、状态更新均在此完成，但没有任何入口日志。当 Get 返回错误或异常结果时，无法从日志判断是否进入了此函数还是在上游就失败了。

**建议**: 增加 `MMC_LOG_INFO("Get key=" << key << " operateId=" << operateId)`。

---

#### L1.2 CopyBlob (LocalService 侧) — 三个分支均无成功日志

**文件**: `src/memcache/csrc/local_service/mmc_local_service_default.cpp:268-301`

**问题**: 函数有三个分支（SSD→DRAM / DRAM→SSD / G2G），只有错误路径有 ERROR 日志，成功时完全静默。当 CopyBlob 链路上出现性能问题或状态不一致时，无法追踪是哪一跳、哪种介质间拷贝完成。

**建议**: 在每个分支的成功返回前增加 `MMC_LOG_DEBUG`，至少包含 key、src/dst 介质类型和 size。

---

#### L1.3 BlobDelete — 无入口和成功日志

**文件**: `src/memcache/csrc/local_service/mmc_local_service_default.cpp:304-321`

**问题**: 删除 SSD 数据的 RPC 入口，仅错误路径有 ERROR 日志。成功删除没有任何记录。当排查"某 key 的 SSD 数据是否被删除过"时，日志中完全不可见。

**建议**: 增加入口 `MMC_LOG_DEBUG("BlobDelete key=" << key << " rank=" << blob.rank_)` 和成功日志。

---

#### L1.4 BlobDeleteRpc — 无成功日志

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:394-409`

**问题**: 跨节点 SSD 删除 RPC，失败时有详细 ERROR 日志，但成功时静默返回。跨节点 RPC 调用是排障关键节点，缺失成功日志使得无法区分"未调用"和"调用成功"。

**建议**: 成功返回前增加 `MMC_LOG_INFO("BlobDeleteRpc success key=" << key << " rank=" << blob.rank_)`。

---

#### L1.5 InitUbsIo / DestroyUbsIo — 无入口和成功日志

**文件**: `src/memcache/csrc/local_service/mmc_local_service_default.cpp:221-224`, `src/memcache/csrc/under_api/ubs_io/mmc_ubs_io_proxy.cpp:27-57`

**问题**: SSD 子系统初始化/销毁的边界事件。`InitUbsIo` 失败时有 ERROR（但缺少 deviceId/ssdSize 参数），成功时完全静默。`DestroyUbsIo` 无任何日志。SSD 子系统的生命周期在日志中完全不可追踪。

**建议**:
- `InitUbsIo`: 成功时 `MMC_LOG_INFO("InitUbsIo success, deviceId=" << deviceId << ", ssdSize=" << ssdSize)`
- `DestroyUbsIo`: 增加 `MMC_LOG_INFO("DestroyUbsIo completed")`
- 错误路径补充 deviceId 和 ssdSize 参数

---

#### L1.6 EvictCallBackFunction — 无入口日志，淘汰决策不可见

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:766-812`

**问题**: 淘汰回调是内存压力触发的关键路径。函数有三个出口（REMOVE 删除、MOVE_DOWN 迁移、FAIL），但没有任何入口日志记录"正在淘汰 key=X from medium=Y"。出问题后无法从日志判断某个 key 是被淘汰了还是被删除了。

**建议**: 入口增加 `MMC_LOG_DEBUG("Evict key=" << key << " from " << srcMediaType)`，REMOVE 和 MOVE_DOWN 出口分别增加结果日志。

---

#### L1.7 CopyBlob (MetaManager 侧) — 分配和成功无日志

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:613-673`

**问题**: 该函数执行 Alloc → RPC CopyBlob → UpdateState → AddBlob 四个步骤，但 Alloc 成功后无日志、整体成功后也无日志。失败排查时只能看到 RPC 失败或 AddBlob 失败的 ERROR，无法看到成功的分配信息。

**建议**: Alloc 成功后增加 `MMC_LOG_DEBUG("CopyBlob alloc ok, key=" << key << ", dstRank=" << blobDesc.rank_ << ", size=" << blobDesc.size_)`，整体成功后增加成功日志。

---

### L2: 异常退出记录信息不足

#### L2.1 RewarmFromSSD: UpdateState / AddBlob 失败无声

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:834-835`

**问题**: `newBlobs[0]->UpdateState(MMC_ALLOCATED_OK)` 和 `objMeta->AddBlob(newBlobs[0])` 的返回值均被丢弃。如果 AddBlob 失败（例如 size 不匹配或重复），代码继续执行 RPC CopyBlob，错误被完全掩盖。排查"回温后 blob 状态不对"时无法定位根因。

**建议**: 检查返回值，失败时记录 ERROR 日志含 key、blob desc、ret，不继续执行后续步骤。

---

#### L2.2 FillObjMetaWithRewarm: ssdBlob UpdateState 失败无声

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:99`

**问题**: `ssdBlob->UpdateState(key, opRankId, opSeq, MMC_READ_START)` 的返回值被丢弃。这是标记 SSD blob 为"正在读取"的关键状态转换，如果失败但仍触发 RewarmFromSSD，可能导致并发 Get 重复触发回温。日志中完全看不到此异常。

**建议**: 检查返回值，失败时记录 ERROR 并直接返回错误，不触发 RewarmFromSSD。

---

#### L2.3 RewarmFromSSD: rollbackDram lambda 内无日志

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:840-843`

**问题**: rollback 是异常恢复路径，调用了 `FreeBlobs` 但无任何日志。如果 rollback 执行了，从日志上完全看不出——无法判断回温失败后 DRAM blob 是否被正确回滚，还是成了泄漏。

**建议**: 增加 `MMC_LOG_WARN("RewarmFromSSD rollback, key=" << key)`。

---

#### L2.4 SsdBlobAllocator::Alloc: MmcMakeRef 失败无日志

**文件**: `src/memcache/csrc/meta_service/mmc_blob_allocator.h:146`

**问题**: `MmcMakeRef<MmcMemBlob>(...)` 可能返回 nullptr（内存不足），此时函数返回 nullptr 但无 ERROR 日志。调用方只能看到"分配失败"但不知道是容量不足还是内存分配失败。

**建议**: 在 `MmcMakeRef` 返回 nullptr 时增加 `MMC_LOG_ERROR("SsdBlobAllocator MmcMakeRef failed, rank=" << rank_)`。

---

#### L2.5 MmcUbsIoProxy::Get/Put/Delete: DL API 调用失败无 ERROR 日志

**文件**: `src/memcache/csrc/under_api/ubs_io/mmc_ubs_io_proxy.cpp:67,80,104`

**问题**: `Get`/`Put`/`Delete` 调用底层 DL API 后只返回 ret 值，虽然有 TP_TRACE 但无 ERROR 日志。调用方 `CopyBlob` 和 `BlobDelete` 在拿到错误返回值后会打 ERROR 日志，但底层丢失了更精确的失败上下文（如 errno）。

**建议**: 在 `ret != 0` 时增加 `MMC_LOG_ERROR("ubsIo Get/Put/Delete failed, key=" << key << ", ret=" << ret)`。

---

#### L2.6 EvictCallBackFunction: REMOVE 路径缺少淘汰原因日志

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:782-791`

**问题**: 两个 REMOVE 分支（dstMedium == MEDIA_NONE 和 目标空间不足）都只调了 `PushRemoveList` 然后返回，没有 WARN/INFO 说明为什么 key 被直接删除而非迁移。运维排查"为什么我的 key 被删了"时日志中不可见。

**建议**: 在每个 REMOVE 出口增加 `MMC_LOG_WARN("Evict REMOVE key=" << key << " from " << srcMediaType << " reason=no_lower_tier/no_space")`。

---

#### L2.7 CopyBlob (MetaManager 侧) 失败清理路径无日志

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:667-671`

**问题**: 当 `CopyBlob` 失败时，清理代码 `globalAllocator_->Free(blob)` 释放已分配的 blob，但无任何日志。无法区分"分配了但释放了"和"从未分配过"。

**建议**: 增加 `MMC_LOG_WARN("CopyBlob cleanup: free " << blobs.size() << " blobs for key=" << key)`。

---

#### L2.8 InitUbsIo 错误日志缺少关键参数

**文件**: `src/memcache/csrc/under_api/ubs_io/mmc_ubs_io_proxy.cpp:35-44`

**问题**: 两条 ERROR 日志都只包含 `result` 值，缺少 `deviceId` 和 `ssdSize` 参数。当多设备或多 rank 环境出现初始化失败时，仅靠错误码无法定位是哪个设备。

**建议**: 补充 `deviceId` 和 `ssdSize`: `"Failed to load ubsio library, deviceId=" << deviceId << ", ssdSize=" << ssdSize << ", error: " << result`。

---

### L3: 运维可见性不足

#### L3.1 SSD 初始化跳过时无日志

**文件**: `src/memcache/csrc/local_service/mmc_local_service_default.cpp:59`

**问题**: 当 `options_.localSsdSize == 0` 时，SSD 子系统被静默跳过。运维无法从日志确认"这个 LocalService 没有启用 SSD"是配置意图还是配置遗漏。

**建议**: 增加 `MMC_LOG_INFO("SSD disabled (localSsdSize=0), rank=" << options_.rankId)`。

---

#### L3.2 RegisterBm: SSD 未挂载时无日志

**文件**: `src/memcache/csrc/local_service/mmc_local_service_default.cpp:180-185`

**问题**: 当 `ubsIoProxyPtr_ == nullptr` 时（SSD 未初始化），RegisterBm 静默跳过 SSD 上报。但 ubsIoProxyPtr_ 为 nullptr 可能有两种原因：InitUbsIo 未调用（localSsdSize==0 的正常情况），或 InitUbsIo 失败。后者是异常，但日志中无法区分。

**建议**: 区分两种情况：如果 `localSsdSize > 0 && ubsIoProxyPtr_ == nullptr` 记录 ERROR；如果 `localSsdSize == 0` 记录 INFO。

---

#### L3.3 MoveBlob 去重路径完成时无日志

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp:717-718`

**问题**: 去重路径释放了 src blob 并跳过了 CopyBlob，但只有一个 INFO 日志。`FreeBlobs` 成功与否、释放了几个 blob、gva2updateMap 清理是否成功都无法追踪。

**建议**: 在 `FreeBlobs` 后增加 `MMC_LOG_DEBUG("dedup: freed " << blobs.size() << " src blobs, skip CopyBlob")`。

---

#### L3.4 SsdBlobAllocator: Alloc/Release 操作无追踪日志

**文件**: `src/memcache/csrc/meta_service/mmc_blob_allocator.h:130-166`

**问题**: 分配和释放是资源管理的核心操作，当前只有失败时有 WARN/ERROR。成功时完全静默，无法追踪 SSD 空间的使用模式。运维排查"SSD 空间去哪了"只能靠当前的 allocatedSize_ 快照。

**建议**: `Alloc` 成功后增加 `MMC_LOG_DEBUG("SsdAlloc rank=" << rank_ << " allocated=" << blobSize << " total=" << allocatedSize_ << "/" << capacity_)`; `Release` 成功后同样。

---

#### L3.5 MmcPeriodicTask 任务执行无耗时记录

**文件**: `src/memcache/csrc/common/mmc_periodic_task.h:156-164`

**问题**: 周期性任务执行时无耗时统计。如果 `BuildMetricsSummary` 慢到影响周期调度，日志中无法发现。

**建议**: 在 `entry.task()` 前后记录时间，超过一定阈值（如 interval 的 50%）时打印 WARN。

---

#### L3.6 MmcUbsIoProxy::DestroyUbsIo 无析构日志

**文件**: `src/memcache/csrc/under_api/ubs_io/mmc_ubs_io_proxy.cpp:51-57`

**问题**: SSD 子系统卸载时完全静默。如果进程异常退出，无法从日志判断 SSD 库是否被正常卸载。

**建议**: 增加 `MMC_LOG_INFO("DestroyUbsIo completed")`。

---

### 日志审计总结

| 类别 | 数量 | 影响 |
|---|---|---|
| L1: 关键路径无入口/出口日志 | 7 | 排障时无法追踪请求流向和成功/失败边界 |
| L2: 异常退出信息不足 | 8 | 错误被掩盖、回滚不可见、根因定位困难 |
| L3: 运维可见性不足 | 6 | SSD 生命周期和资源变化不可追踪 |

**优先修复项**: L2.1（RewarmFromSSD 无声失败）、L2.2（ssdBlob UpdateState 无声失败）、L1.5（SSD 初始化/销毁无日志）、L3.1（SSD 禁用无日志）。

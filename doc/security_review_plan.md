# UBSIO/SSD 安全审查计划

## 审查范围

基于以下 7 个 UBSIO/SSD 实现提交，仅审查 `src/` 目录下的 38 个文件：

| 提交 | 内容 |
|---|---|
| `c0787c9` | P1.3-P1.5 SSD 配置加载、序列化、模板实现 |
| `78486ac` | P1.6 ubsIoEnable → localSsdSize 全量替换 |
| `2c219f7` | P2 MmcSsdBlobAllocator 分配器子类 + Mount 分流 |
| `9e92123` | P1-P3 三级缓存基础: MoveDown 淘汰链、SSD I/O 收敛到 LocalService |
| `207ca1b` | SSD blob pre-free handler 跨 rank 删除 |
| `46bd1b3` | P4-P5 SSD 删除和回温: BlobDelete、RewarmFromSSD、去重 |
| `326a1de` | P6 CopyBlob SSD→DRAM 回温、RegisterBm SSD 上报 |

## 审查维度

| # | 维度 | 说明 |
|---|---|---|
| 1 | 内存泄露 | 分配/释放不配对、错误路径未回收、handler/callback 中资源累积 |
| 2 | 死锁 | 多锁加锁顺序不一致、持锁期间 RPC/IO、异常路径未释放锁 |
| 3 | 数值溢出 | 无符号加减回绕、有符号运算溢出、对齐后溢出、反序列化 size 未校验 |
| 4 | 除零/余零 | 除法或取余运算分母未校验是否为 0 |
| 5 | 空指针访问 | 裸指针/智能指针解引用前未判空、函数返回指针未检查、handler/callback 为空仍调用 |
| 6 | 内部入参校验 | 函数内部对入参合法性检查不足（指针、size、rank、mediaType 等），导致越界或未定义行为 |
| 7 | 分支异常 | 枚举/switch 未覆盖、错误码/返回值未检查或忽略、异常路径被吞掉 |
| 8 | 数组越界 | 索引未检查、buffer 大小与操作长度不匹配、反序列化长度未校验 |
| 9 | 系统资源泄露 | 文件描述符、socket、线程、锁等系统资源在异常路径未释放 |
| 10 | 跨节点校验 | RPC 中 rank/nodeId 未验证发送方身份、remote size/offset 未校验本地范围、删除/修改操作无权限校验 |
| 11 | 日志不规范 | 敏感数据明文打印（key、地址、token）、格式串注入、日志级别不当 |

---

## 审查清单

### 1. MmcSsdBlobAllocator 分配器安全

**文件**: `src/memcache/csrc/meta_service/mmc_blob_allocator.h`

| 检查点 | 维度 |
|---|---|
| `Alloc`: `allocatedSize_ + alignedSize` 是否可能溢出 UINT64_MAX | 数值溢出 |
| `Alloc`: `blobSize` 为 0 时行为是否正确（是否应拒绝 0 大小的分配） | 内部入参校验 |
| `Release`: 入参 `blob` 为 nullptr 时是否会导致空指针解引用 | 空指针访问 |
| `Release`: 下溢检查是否与 Alloc 时对齐一致（Attacker 传入伪造 size 触发释放比分配更大的值） | 数值溢出 |
| `Release` 失败时不回滚，调用方是否正确处理 | 分支异常 |
| `BuildFromBlobs`: 遍历中 `erase` 后 `++it` 是否正确 | 分支异常 |
| `BuildFromBlobs`: `blobMap` 中 `rank_`/`mediaType_` 为非法值时是否安全处理 | 内部入参校验 |
| `CanAlloc`/`Alloc`/`Release` 中 spinlock 在提前 return 时是否正确释放 | 死锁 |
| `AllocSizeAlignUp`: 入参 size 为 0 或接近 UINT64_MAX 时对齐结果是否溢出 | 数值溢出 |
| `AllocSizeAlignUp`: 对齐运算中是否有分母为 0 的风险（对齐粒度常量是否为 0） | 除零/余零 |

**文件**: `src/memcache/csrc/meta_service/mmc_global_allocator.h`

| 检查点 | 维度 |
|---|---|
| `Mount` 通过 `Create` 分流 MEDIA_SSD，`loc.mediaType_` 是否可能为未预期值导致创建错误类型 | 分支异常 |
| `Create` 工厂方法中 `loc.mediaType_ == MEDIA_SSD` 路径，`info.capacity_` 为 0 时是否应拒绝创建 | 内部入参校验 |

---

### 2. SsdPreFreeHandler 静态回调安全

**文件**: `src/memcache/csrc/entities/mmc_mem_blob.cpp`, `mmc_mem_blob.h`

| 检查点 | 维度 |
|---|---|
| `ssdPreFreeHandler_` 是 static 成员，lambda 捕获 `this`（MmcMetaManager），Stop/Destroy 后 handler 是否仍可被调用导致 UAF | 空指针访问 |
| 多实例场景：如果存在多个 MmcMetaManager，后 Start 的会覆盖 handler，这是否为设计意图 | 分支异常 |
| `SsdPreFree` 中 `desc.mediaType_ == MEDIA_SSD` 判断后直接调用 handler——handler 若已被其他线程置为 nullptr 存在 TOCTOU 风险 | 空指针访问 |
| handler 中调用 `BlobDeleteRpc` 失败时仅 WARN，RPC 失败后 SSD 远端数据是否泄漏 | 内存泄露 |
| `SsdPreFree` 的 `key` 和 `desc` 参数未被 handler 修改——但 handler 实现中是否有意或无意修改了这些入参 | 内部入参校验 |

**文件**: `src/memcache/csrc/entities/mmc_mem_obj_meta.cpp`

| 检查点 | 维度 |
|---|---|
| `FreeBlobs` 中调用 `SsdPreFree`，如果 handler 为 nullptr（未初始化或被重置），SSD 远端数据是否泄漏 | 内存泄露 |
| `FreeBlobs` 调用 `SsdPreFree` 后忽略其返回值继续执行——是否应检查返回值并在失败时阻止后续 `allocator->Free` | 返回未处理 |
| `FreeBlobs` 传入的 filter 为 nullptr 时释放所有 blob——SSD handler 对每个 blob 都会被调用，如果其中一个失败后续 blob 是否继续释放 | 分支异常 |

---

### 3. RewarmFromSSD 并发与异常安全

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp`

| 检查点 | 维度 |
|---|---|
| 入参持有 `guard`（objMeta 锁），内部解锁执行 RPC 后重加锁——解锁窗口期 objMeta 被其他线程修改（如 blob 被删除）怎么办 | 死锁 |
| 入参 `objMeta` 为 nullptr 时解引用崩溃 | 空指针访问 |
| 入参 `ssdDesc.size_` 为 0 时是否应拒绝回温（避免分配 0 大小的 DRAM blob） | 内部入参校验 |
| rollback lambda `rollbackDram` 按引用捕获 `objMeta`、`key`，在 RPC 失败时才调用——此时这些引用是否仍然有效 | 空指针访问 |
| `AddBlob` 成功后如果 `CopyBlob` RPC 失败，rollback 调 `FreeBlobs(filter, false)`，`false` 参数是否跳过了 SSD handler（避免错误释放 SSD 远端数据） | 分支异常 |
| `UpdateState(MMC_WRITE_OK)` 失败时仅 WARN 继续——blob 状态不一致会影响后续 Get/Evict 吗 | 返回未处理 |
| `FillObjMetaWithRewarm` 先获取 `memObj->Mutex()` 再调 `RewarmFromSSD`（内部解锁/重加锁），调用方 `Get` 是否预期到锁被中间释放 | 死锁 |
| `RewarmFromSSD` 中 `newBlobs[0]->UpdateState(MMC_ALLOCATED_OK)` 返回值未检查 | 返回未处理 |
| `metaNetServer_->SyncCall` RPC 超时后，远端可能仍完成 CopyBlob——此时 rollback 释放 DRAM blob 后远端状态是否一致 | 分支异常 |
| `guard.lock()` 重加锁后未校验 `objMeta` 中 blob 是否仍存在（TOC） | 内部入参校验 |
| 日志中打印 `key` 是否为明文，是否存在敏感 key 泄露风险 | 日志不规范 |

---

### 4. CopyBlob SSD 数据路径

**文件**: `src/memcache/csrc/local_service/mmc_local_service_default.cpp`

| 检查点 | 维度 |
|---|---|
| `src.mediaType_ == MEDIA_SSD` 分支: `ubsIoProxyPtr_->Get(key, dst.gva_, src.size_)` — `dst.gva_` 是否保证 >= `src.size_` 字节 | 数组越界 |
| 恶意对端能否发送伪造的 `src.size_` 大于 DRAM 实际分配量，导致写越界 | 跨节点校验 |
| SSD 源路径：是否校验 `src.rank_` 等于本地 rank（否则可读取其他节点的 SSD 数据） | 跨节点校验 |
| `src.size_` 为 0 时 `ubsIoProxyPtr_->Get` 行为是否安全 | 内部入参校验 |
| `ubsIoProxyPtr_` 判空后直接使用——多线程下是否存在 TOCTOU 被置为 nullptr 的风险 | 空指针访问 |
| `InitUbsIo` 移到 `metaNetClient_` 初始化之后——但如果 `localSsdSize > 0` 且 `InitUbsIo` 失败，错误路径是否完整清理（`DestroyBm` + `metaNetClient_->Stop()`） | 系统资源泄露 |
| `CopyBlob` 中 `ubsIoProxyPtr_->Get` 返回之后未校验返回值就直接 return MMC_OK（如果 ubsIo Get 部分写入也返回成功） | 返回未处理 |
| `dst.mediaType_ == MEDIA_SSD` 分支中 `ubsIoProxyPtr_->Put` 的返回值是否被正确检查 | 返回未处理 |
| `CopyBlob` 入参 `key` 为空字符串时的行为 | 内部入参校验 |

**文件**: `src/memcache/csrc/local_service/mmc_local_service_default.h`

| 检查点 | 维度 |
|---|---|
| `BlobDelete` 新增方法声明，调用方是否都正确传入了非空的 `key` 和有效的 `blob` | 内部入参校验 |

---

### 5. BlobDelete 跨节点 RPC 安全

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp`

| 检查点 | 维度 |
|---|---|
| `BlobDeleteRpc`: 使用 `blob.rank_` 作为 RPC 目标——如果 rank 被伪造，能否删除任意节点的 SSD 数据 | 跨节点校验 |
| `BlobDeleteRpc`: `metaNetServer_.Get()` 返回 nullptr 时仅 WARN + 返回 MMC_ERROR，调用方 `SsdPreFree` lambda 中失败后也仅 WARN，SSD 数据是否泄漏 | 返回未处理 |

**文件**: `src/memcache/csrc/local_service/mmc_local_service_default.cpp`

| 检查点 | 维度 |
|---|---|
| `BlobDelete`: 仅检查 `mediaType_ != MEDIA_SSD`，无调用方认证——任意节点能否 RPC 删除本节点 SSD 数据 | 跨节点校验 |
| `BlobDelete`: `ubsIoProxyPtr_` 判空后直接使用——是否存在 TOCTOU 风险 | 空指针访问 |
| `BlobDelete`: `ubsIoProxyPtr_->Delete(key)` — key 是否可能包含路径穿越字符 | 内部入参校验 |
| `BlobDelete` 入参 `key` 为空时的行为 | 内部入参校验 |
| `BlobDelete` 中 `ubsIoProxyPtr_->Delete` 返回值被检查，但失败后仍 return ret，调用方是否正确处理删除失败的情况 | 返回未处理 |

**文件**: `src/memcache/csrc/proto/mmc_msg_client_meta.h`

| 检查点 | 维度 |
|---|---|
| `BlobDeleteRequest::Deserialize`: `NetMsgUnpacker` 反序列化 `key_`、`rank_`、`blob_` 是否有边界检查 | 数组越界 |
| 消息类型 `LM_BLOB_DELETE_REQ/RSP` 是否已在消息分发器中注册，未注册的消息类型会被静默丢弃吗 | 分支异常 |
| `BlobDeleteRequest` 中 `rank_`、`blob_` 字段反序列化后未做合法性校验（rank 是否在有效范围、blob 各字段是否合法） | 内部入参校验 |

---

### 6. MoveBlob / Evict 去重与锁顺序

**文件**: `src/memcache/csrc/meta_service/mmc_meta_manager.cpp`

| 检查点 | 维度 |
|---|---|
| MoveBlob 去重路径: 先 `FreeBlobs`（释放 src blob），再 `InsertLru`。如果 `FreeBlobs` 部分失败，LRU 状态是否错乱 | 分支异常 |
| MoveBlob 去重路径: dstFilter 判空后使用，如果 `MmcMakeRef` 返回 nullptr 是否安全处理 | 空指针访问 |
| MoveBlob: `blobsDesc[0]` 在 `blobsDesc.empty()` 检查后直接访问，大小检查与访问之间存在竞态吗 | 空指针访问 |
| `EvictCallBackFunction`: `PushRemoveList(key, objMeta, srcFilter)` — 仅释放 srcMediaType 的 blob，SSD 的 handler + RPC delete 是否正确触发 | 内存泄露 |
| `EvictCallBackFunction`: 入参 `objMeta` 为 nullptr 时提前 return，但 `srcMediaType` 未校验是否为合法枚举值 | 内部入参校验 |
| `PushRemoveList` 线程池/同步两条路径，锁获取顺序 `metaL->Mutex()` → `gvaMutex_` 是否与其他路径一致 | 死锁 |
| `PushRemoveList`: `future.valid()` 为 false 时同步执行 FreeBlobs——此时是否仍然持锁，是否可能死锁 | 死锁 |
| `dstSameRank` 使用 `blobsDesc[0].rank_` 而非 src rank——如果 blobsDesc[0] 的 rank 与预期不一致 | 分支异常 |
| `EvictCallBackFunction` 中 `globalAllocator_->GetFreeSpace(dstMedium)` 返回值是否有符号/无符号混淆风险 | 数值溢出 |
| `InsertLru` 调用后未检查返回值 | 返回未处理 |
| 日志中打印 `key` 是否为明文 | 日志不规范 |

---

### 7. 配置解析与数值安全

**文件**: `src/memcache/csrc/config/mmc_config_const.h`, `mmc_configuration.cpp`, `mmc_configuration.h`

| 检查点 | 维度 |
|---|---|
| `localSsdSize` 解析时是否有上限校验（`MAX_SSD_SIZE = 10TB`），0 值是否正确处理为禁用 | 数值溢出 |
| `SetWithStrAutoConvert` 解析 SSD size 字符串时，异常输入（负数、超大值、非数字）是否会溢出或未定义行为 | 数值溢出 |
| 字符串转整数时是否使用了有符号类型导致负值绕过 > 0 检查（如 `-1GB` 被解析为负数但转为 uint64_t 后变成超大值） | 数值溢出 |
| SSD size 解析后参与 `capacity_`、`allocatedSize_` 等计算，中间结果是否有符号/无符号混用 | 数值溢出 |
| 配置文件中的 `ssd.size` 值是否可能被外部修改（如配置文件权限）导致非预期的 SSD 初始化 | 内部入参校验 |

---

### 8. MmcPeriodicTask / MetaService 生命周期

**文件**: `src/memcache/csrc/meta_service/mmc_meta_service.cpp`, `mmc_meta_service.h`, `src/memcache/csrc/common/mmc_periodic_task.h`

| 检查点 | 维度 |
|---|---|
| `StartMetricsReportTask` 中 lambda 捕获 `this`，`StopPeriodicTask` 是否在所有析构路径前调用（包括 `Start` 失败的 partial init 路径） | 空指针访问 |
| `StopPeriodicTask` 未等待已触发的任务完成——Stop 后如果 lambda 仍在执行中访问已析构的成员 | 空指针访问 |
| `StartPeriodicTask` 中 `periodicTask_->RegisterTask` 失败时未回滚已注册的其他任务 | 系统资源泄露 |
| `periodicTask_` 的线程在 `Start` 失败时是否正确清理（线程泄露） | 系统资源泄露 |
| `metadata_` 从外部 store 改为内存 `std::map` + `mutex_`——`GetMetadata` 签名从 `const` 改为非 const（因为加锁），调用方是否有依赖 const 语义的 | 分支异常 |
| `metadata_` 没有上限控制——如果 `PutMetadata` 被无限调用（恶意或 bug），map 无限增长导致 OOM | 内存泄露 |
| 周期性任务中 `BuildMetricsSummary` 失败时仅 WARN 不中断——是否有资源在失败路径未释放 | 系统资源泄露 |
| `StartMetricsReportTask` 中 `options_.metricsReportIntervalSeconds` 为异常小值（如 1 秒），是否会导致 CPU 过高或日志风暴 | 内部入参校验 |

---

### 9. HTTP DELETE 端点输入校验

**文件**: `src/memcache/csrc/meta_service/mmc_http_server.cpp`

| 检查点 | 维度 |
|---|---|
| DELETE `/key`: `GetRequiredParam` 对 key 是否有长度限制（超长 key 传入移除逻辑） | 内部入参校验 |
| DELETE `/key`: key 为空字符串时是否被正确拒绝 | 内部入参校验 |
| DELETE `/key`: key 中包含特殊字符（如 `../`、null byte）是否会穿透到文件系统或导致未预期行为 | 内部入参校验 |
| DELETE `/all_keys`: 无条件清空所有 key，无确认机制——是否存在被 CSRF 或误调用的风险 | 跨节点校验 |
| 日志中打印了 key 值——是否存在敏感 key 泄露风险 | 日志不规范 |

**文件**: `src/memcache/csrc/meta_service/mmc_rest_api_facade.cpp`

| 检查点 | 维度 |
|---|---|
| `RemoveKey`/`RemoveAllKeys` 仅判空 metaMgrProxy_，下游 Remove 失败时的错误传播是否正确 | 返回未处理 |
| `RemoveAllKeys` 无任何权限检查或限流——是否应校验调用方身份 | 跨节点校验 |

---

### 10. Client / Proxy 层变更

**文件**: `src/memcache/csrc/client/mmc_client_default.cpp`, `mmc_client_default.h`

| 检查点 | 维度 |
|---|---|
| 移除了 ubsIo 直连和 SSD 回退逻辑——旧的 batch Get 路径中 `ProcessUbsIoBatchGetWithHBM` 结构体保留但未使用，是预期内的吗 | 分支异常 |
| Client 侧 `localSsdSize` 移除后，是否有路径仍尝试读取已删除的 `ubsIoEnable` 字段导致读取未初始化内存 | 空指针访问 |

**文件**: `src/memcache/csrc/client/mmc_meta_net_client.cpp`, `mmc_meta_net_client.h`

| 检查点 | 维度 |
|---|---|
| 新增的 BlobDelete 消息处理路径中，接收到的 `BlobDeleteRequest` 反序列化后是否校验关键字段（rank、blob）的合法性 | 内部入参校验 |

**文件**: `src/memcache/csrc/meta_service/mmc_meta_mgr_proxy.cpp`, `mmc_meta_mgr_proxy.h`

| 检查点 | 维度 |
|---|---|
| Proxy 层移除 ubsIoEnable 相关逻辑后，向下游传递的参数是否有遗漏或默认值覆盖了有效值 | 分支异常 |
| `RemoveAll` 新增方法——是否在所有调用路径上正确传递到 LocalService | 分支异常 |

---

### 11. 其他文件补充审查

**文件**: `src/memcache/csrc/meta_service/mmc_meta_container.h`, `mmc_meta_container_lru.cpp`

| 检查点 | 维度 |
|---|---|
| LRU 容器 MoveDown 链改造后——`InsertLru` 对 MEDIA_SSD 的处理是否正确，是否会错误将 SSD 插入不存在的层级 | 分支异常 |
| LRU 淘汰时 `MultiLevelElimination` 回调签名变更（新增 `MediaType srcMediaType`），旧的回调函数是否可能仍使用旧签名导致未定义行为 | 空指针访问 |

**文件**: `src/memcache/csrc/mmc.cpp`, `src/memcache/include/mmc.h`, `src/memcache/include/mmc_def.h`

| 检查点 | 维度 |
|---|---|
| C API 中 `localSsdSize` 替换 `ubsIoEnable` 后，旧的 ABI 调用方传入 bool 而新结构体期望 uint64_t，是否存在 ABI 兼容问题 | 内部入参校验 |
| `mmc_local_service_config_t` 新增 `localSsdSize` 字段默认值是否为 0 | 内部入参校验 |

**文件**: `src/memcache/csrc/python_wrapper/pymmc.cpp`

| 检查点 | 维度 |
|---|---|
| pybind11 绑定中 `localSsdSize` 的类型转换是否正确（Python int → C++ uint64_t），是否有负数传入导致隐式转换为超大值 | 数值溢出 |

**文件**: `src/memcache/csrc/under_api/ubs_io/mmc_ubs_io_proxy.cpp`, `mmc_ubs_io_proxy.h`

| 检查点 | 维度 |
|---|---|
| `InitUbsIo` 签名新增 `ssdSize` 参数——实现是否正确校验 ssdSize > 0 | 内部入参校验 |
| `InitUbsIo` 失败时，已打开的文件描述符或已加载的动态库是否被正确关闭 | 系统资源泄露 |
| `Get`/`Put`/`Delete` 操作的内部实现中，是否有空指针解引用风险 | 空指针访问 |

**文件**: `src/memcache/csrc/under_api/ubs_io/dl_ubsio_api.h`

| 检查点 | 维度 |
|---|---|
| 动态库函数指针声明变更后，`dlsym` 加载失败的符号是否有默认 fallback 或判空 | 空指针访问 |

**文件**: `src/memcache/csrc/under_api/mf_smem/smem_bm_def.h`

| 检查点 | 维度 |
|---|---|
| stream 字段为 nullptr 时 BM 操作的默认行为是否正确 | 空指针访问 |

---

## 审查产出

每个确认的问题按以下格式输出：

```
[严重级别] 文件:行号 — 一句话概述
根因: ...
触发条件: ...
修复建议: ...
```

严重级别:
- **Critical**: 远程可触发，导致代码执行、任意内存读写、coredump
- **High**: 可触发，导致数据损坏、死锁、内存泄露（持续累积至 OOM）
- **Medium**: 需特定时序/条件，导致资源泄露、状态不一致
- **Low**: 代码异味，当前不可利用

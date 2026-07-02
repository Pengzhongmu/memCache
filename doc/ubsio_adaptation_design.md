# UBS IO 适配 — 与 per_rank_metrics 分支差异分析

## 概述

`feature/ubsio_adapt` 分支在 `per_rank_metrics` 基础上做了 UBS IO 外部存储对接改造，共 10 个 commit，涉及 31 个文件，净增约 150 行。

核心变化是 **MetaService 交出 SSD 的管控权**。旧方案中 MetaService 通过 GlobalAllocator 管理 SSD 容量分配、跟踪使用率、触发淘汰，和其他介质（DRAM、HBM）一视同仁。新方案中 SSD 被 UBS IO 完全接管，MetaService 不再感知 SSD 容量，只在 key 级别维护"这个 key 在 SSD 上有没有副本"的元数据。

这个转变带来一条新的控制通道：UBS IO → LocalService → MetaService 的事件回调链路，用于通知 MetaService "某个 key 从 SSD 被删除了"或"某个 key 恢复到了 SSD 上"。

---

## 一、配置层面的变化

删除了 `ock.mmc.local_service.storage.size`（即 `localSsdSize`），它是一个 64 位无符号整数，表示每个 rank 上报的 SSD 容量。新增了 `ock.mmc.local_service.storage.enabled`，一个布尔开关，纯粹控制"是否启用 UBS IO 存储"，不再承载容量信息。

所有原先依赖 `localSsdSize > 0` 做判断的地方，统一改为检查 `ubsIoProxyPtr_ == nullptr`。这意味着判断逻辑从"配置了多少 SSD"变成了"UBS IO 是否初始化成功"。一个直接的好处是：如果 UBS IO 初始化失败，所有 SSD 相关路径都会走到统一的无 SSD 兜底逻辑，不会出现"配置了但不可用"的中间状态。

新增错误码 `MMC_SSD_NOT_AVAILABLE`，表示 UBS IO 未初始化、SSD 写入路径不可用。在淘汰路径中，这个错误码是关键的控制信号——MetaService 收到后会设置 `s_sSsdWriteAvailable = false`，此后所有 SSD 淘汰都会被跳过，保证集群所有节点的淘汰行为一致。

---

## 二、LocalService 侧 blobMap 的多 desc 支持

旧方案的 `blobMap_` 是一个 `map<string, MmcMemBlobDesc>`，一个 key 只能存一个 blob 描述符。当 DRAM blob 被淘汰到 SSD 后，需要通过 UpdateMetaBackup 的 REMOVE+ADD 原子操作把内存中的 DRAM desc 替换为 SSD desc——这意味着 key 在任何时刻只有一个介质上的副本被元数据追踪。

新方案中 `blobMap_` 变为 `map<string, vector<MmcMemBlobDesc>>`，一个 key 可以同时持有 DRAM 和 SSD 两个描述符。这带来几个连锁变化：

- **UpdateMetaBackup 的 ADD 语义**从"覆盖写入"变为"同介质覆盖、不同介质追加"。如果同一个 mediaType 的 desc 已存在则原地更新，否则 push_back。这保证了 DRAM 淘汰到 SSD 时，DRAM desc 和 SSD desc 可以在 blobMap 中共存。
- **REMOVE 语义**从"匹配则删整个 entry"变为"精确匹配删除单个 desc"，只有当 vector 为空时才 erase 整个 map entry。这样 DRAM desc 被清理不会误删 SSD desc。
- **RegisterBm 恢复路径**改为双层遍历。同时引入了一个补偿逻辑：如果某个 key 在 blobMap 中只有 DRAM desc 但 UBS IO 的 Exist 接口返回 true（说明 UBS IO 上有对应的 SSD 数据），则自动补一个 SSD desc 上报给 MS。反之，如果 blobMap 中有 SSD desc 但 Exist 返回 false，则跳过不上报。这个补偿机制是恢复路径的重要兜底，防止 blobMap 和 UBS IO 实际状态不一致。

---

## 三、去掉 SSD Allocator

这是本次改动量最大的部分。

`MmcSsdBlobAllocator` 整个类被删除。它之前做的事情和其他介质 Allocator 一样：记录容量、跟踪已分配量、提供 Alloc/Release/CanAlloc 接口。但 UBS IO 自己管理内部 DRAM FLOW 和 DISK FLOW 两级存储，MetaService 侧再维护一套 SSD 容量分配器既冗余又容易产生不一致。

`MmcGlobalAllocator` 中所有接触 SSD 的路径都加了短路返回：Free 对 SSD blob 直接返回 OK（不释放任何东西，因为 SSD 从未被 Allocator 分配过），GetFreeSpace 返回 0，IsAboveUsageRatio 返回 false，GetNeedEvictList 跳过 SSD 层。这些改动确保了 GlobalAllocator 的淘汰触发逻辑永远不会把 SSD 当作淘汰目标或淘汰源。

`GetEvictWatermark` 中 SSD 的特殊分支被移除。旧代码为 SSD 单独返回 `{100, 100}`（意味着 SSD 使用率达到 100% 才触发淘汰，实际永不触发），之后被改为 `{0, 0}`。现在整个分支直接删除——既然 GlobalAllocator 的淘汰逻辑已经全线跳过 SSD，这个水位值根本没有消费者，留着只会误导。配置文件中的 `evict_ssd_threshold_high/low` 也一并清理。

---

## 四、UBS IO 元数据事件回调链路

这是本次改动最核心的新增机制，建立了一条从 UBS IO 到 MetaService 的事件通知通道。

### 事件的两种类型

RECOVER 事件（type=0）：UBS IO 启动时扫描本地持久化数据，发现哪些 key 在 SSD 上有有效数据，逐批上报。对应 MetaService 侧操作是 `AddSsdBlob`——为该 key 创建 SSD blob 元数据。

DELETE 事件（type=1）：UBS IO 内部触发淘汰，删除某个 key 的 SSD 数据后回调通知。对应 MetaService 侧操作是 `RemoveSsdBlob`——删除该 key 的 SSD blob 元数据。

### 回调注册时机

回调在 `UbsioClientInit` 之前注册，这是刻意设计的时序。UBS IO 的 Init 函数内部会立刻执行 recovery 扫描并发送 RECOVER 事件，如果回调注册在 Init 之后，这批 recovery 事件就会丢失。先注册回调再 Init 保证了不会漏掉任何一个恢复事件。

### 四段式调用链

第一段是 C ABI 层（`dl_ubsio_api.h`）。定义了 `UbsioMetaEventTypeC` 枚举、`UbsioMetaEventC` 结构体和 `UbsioMetaEventCallbackC` 函数指针类型。这些是纯 C 类型，用于跨 .so 边界的 dlsym 调用，避免 C++ name mangling 问题。对应的动态库符号是 `UbsioKvCacheRegisterMetaEventCallback`。

第二段是 MmcUbsIoProxy 的适配层（`mmc_ubs_io_proxy.cpp`）。`StaticMetaEventCallback` 作为静态方法接收 C ABI 回调，内部按事件 type 将 key 分别收集到 addKeys 和 deleteKeys 两个 vector 中，然后分别回调 C++ 侧的 `std::function`。这样做的目的是把一批事件中的 RECOVER 和 DELETE 分开处理，避免上层需要再做拆分。

第三段是 LocalService 的转发层（`mmc_local_service_default.cpp`）。`HandleUbsIoMetaEvents` 接收分好类的 type + keys，直接构造对应的 RPC 请求体（`UbsIoMetaRecoverRequest` 或 `UbsIoMetaDeleteRequest`），通过 `SyncCallMeta` 同步发送给 MetaService。注意这里没有做事件队列缓存——收到一批就立刻发出一批。`InitUbsIo` 中在设置回调前还增加了一个 network readiness 检查，确保 MetaService 连接已建立，否则回调来了也无法转发。

第四段是 MetaService 的处理层。`MetaNetServer` 在 Start 时注册了两个新的 opcode handler（22 和 23），收到请求后反序列化并转发给 `MmcMetaMgrProxy`，Proxy 再遍历 keys 逐个调用 `MmcMetaManager` 的 `AddSsdBlob` 或 `RemoveSsdBlob`，同时记录 `UBSIO_META_RECOVER` 和 `UBSIO_META_DELETE` 两类指标。

### AddSsdBlob 和 RemoveSsdBlob

`AddSsdBlob` 负责在 MetaService 的元数据容器中创建 SSD blob。如果 key 已经有了 objMeta（说明 DRAM 上有数据），就直接追加一个 SSD blob；如果 key 不存在，就新建 objMeta 并用唯一的 SSD blob 初始化。SSD blob 的 size 设为 0，因为 RECOVER 事件不携带数据大小——这是一个已知的占位行为，可能影响后续基于 size 的指标统计。

`RemoveSsdBlob` 负责清理 SSD 元数据。它通过 BlobFilter 精确匹配 rank + mediaType 为 SSD 的 blob，调用 FreeBlobs 触发删除，FreeBlobs 内部会自动通知 LS 侧清理 blobMap（通过 BackupRemove）。如果删除后 objMeta 没有任何 blob 残留，则连同 objMeta 一起从容器中 Erase。

---

## 五、RPC 协议新增

新增了两个 Local-to-Meta 的消息对：

- opcode 22：`ML_UBSIO_META_RECOVER_REQ` / `ML_UBSIO_META_RECOVER_RESP`，请求体携带 rank 和 key 列表，响应体仅含返回值。
- opcode 23：`ML_UBSIO_META_DELETE_REQ` / `ML_UBSIO_META_DELETE_RESP`，结构与 RECOVER 完全对称。

两个消息的序列化格式一致：msgVer、msgId、destRankId、rank_、keys_（vector<string>）。设计上选择了每批事件发一次 RPC 而不是每个 key 发一次，减少了网络往返。

---

## 六、淘汰路径（DRAM→SSD）的改造

### CopyBlob 的 SSD 快速路径

`CopyBlob` 函数在原有的"分配目标介质 → RPC 拷贝"逻辑之前，插入了一个 SSD 目标专属的快速路径。当目标介质是 SSD 时：

1. 不走 GlobalAllocator 分配。直接构造一个 gva=0，size 等于源 blob 大小的 SSD desc。
2. 释放 objMeta 锁（避免 RPC 期间长时间持锁），通过 `metaNetServer_->SyncCall` 向目标 rank 的 LS 发起 RPC，LS 侧执行 UBS IO PUT 将数据写入 SSD。
3. RPC 成功后重新获取锁，创建 SSD blob（状态 READABLE）并通过 AddBlob 挂到 objMeta 下，再调用 Backup 通知 LS 记录到 blobMap。

这个路径和 DRAM/HBM 的 CopyBlob 最大的不同在于"先写后记账"——先通过 RPC 把数据写到 UBS IO，成功了才创建元数据。而 DRAM 路径是"先记账再写"——先在 GlobalAllocator 分配并 AddBlob，再发 RPC。

### EvictCallBackFunction 的 SSD 路径变化

淘汰回调在目标为 SSD 时增加了三层判断：

1. 如果 `s_sSsdWriteAvailable` 为 false（之前写 SSD 失败过），直接删除源 blob，不尝试写 SSD。
2. 如果 DRAM 使用率已经超过回温水线，跳过 SSD 写入直接删除。因为此时 DRAM 空间更为紧迫，不值得为保存数据而额外消耗 DRAM buffer。
3. SSD 目标不检查容量。原来有一个 `freeSize < objMeta->Size()` 的判断用于所有介质，现在对 SSD 跳过，因为容量由 UBS IO 管理，MetaService 查不到真实剩余空间。

MoveBlob 执行失败时，如果错误码是 `MMC_SSD_NOT_AVAILABLE`，会设置 `s_sSsdWriteAvailable = false`。这个错误码表示 UBS IO 根本没有初始化，意味着当前节点不具备 SSD 写入能力。一旦翻为 false，后续所有 SSD 写入（淘汰、回温、预取）都会被跳过，直到进程重启。设置这个标志的核心目的是**强制所有节点的淘汰行为一致**——当某个节点没有启用 UBS IO 时，其他节点也不应该执行 SSD 淘汰，否则会导致各节点之间数据分布不均。统一走删除路径，保证集群层面淘汰结果一致。

### LRU 容器对 SSD 的排除

SSD blob 不参与 LRU 驱逐排序——InsertLru 时 SSD blob 被设为 `MEDIA_NONE` 且不插入链表，UpdateLru 也会跳过 SSD。淘汰校验中 `mediaType == MEDIA_SSD` 被视为无效候选。这保证了 MetaService 的 LRU 驱逐逻辑完全不会触及 SSD blob，SSD 上数据的生命周期完全由 UBS IO 决定。

---

## 七、回温和预取的适配

回温路径（`RewarmBlob`）增加了两个变更：

- 入口处检查 `s_sSsdWriteAvailable`，如果 SSD 写不可用则直接返回 `MMC_SSD_NOT_AVAILABLE`。这个判断放在函数最前面，避免了在 SSD 已不可用的情况下继续尝试分配 DRAM 空间。
- 在 Alloc DRAM 成功后调用 Backup，通知 LS 侧记录新的 DRAM desc。这是配合多 desc blobMap 的必要调用——之前回温只创建 DRAM blob 但不 backup，LS 侧的 blobMap 不会更新。

预取路径（`TriggerPrefetch`）同样在入口增加了 `s_sSsdWriteAvailable` 检查，不可用时直接返回不做任何操作。

---

## 八、数据流总览

**PUT 写入**：Client → MS → Alloc DRAM → RPC WRITE → Backup ADD DRAM desc → LS blobMap 记录。

**淘汰 DRAM→SSD**：MS 判断需淘汰 → CopyBlob SSD 路径 → RPC 通知 LS 写 UBS IO → 写成功后 AddBlob SSD → Backup ADD SSD desc → LS blobMap 追加（DRAM 和 SSD desc 共存）→ FreeBlobs DRAM → BackupRemove DRAM desc。

**回温 SSD→DRAM**：MS 触发回温 → RPC 通知 LS 从 UBS IO 读数据 → Alloc DRAM → AddBlob DRAM → Backup ADD DRAM desc → LS blobMap 追加。

**UBS IO 内部淘汰**：UBS IO 删除数据 → 回调 MmcUbsIoProxy → StaticMetaEventCallback 分拣 DELETE 事件 → LS HandleUbsIoMetaEvents → RPC 发送 DeleteRequest → MS RemoveSsdBlob → BackupRemove SSD desc → LS blobMap 清理。

**UBS IO Recovery**：UBS IO 启动扫描 → 回调 MmcUbsIoProxy → StaticMetaEventCallback 分拣 RECOVER 事件 → LS HandleUbsIoMetaEvents → RPC 发送 RecoverRequest → MS AddSsdBlob → 创建/补全 SSD 元数据。

**MS 故障恢复**：LS blobMap 上报所有 desc → MS RebuildMeta 恢复内存元数据 → 对 SSD desc 做 UbsioExist 校验过滤 → UBS IO 的 RECOVER 回调做增量校准。

---

## 九、遗留问题

**AddSsdBlob 的 size=0 占位**：RECOVER 事件不携带数据大小信息，导致 AddSsdBlob 创建的 SSD blob 元数据中 size 字段为 0。后续如果有基于 blob size 的决策逻辑（如指标聚合、淘汰优先级计算），这个 0 值可能导致偏差。需要 UBS IO 侧在回调中补充 size，或者在 MetaService 侧增加一步 RPC 查询回填 size。

**RECOVER 事件尚未端到端验证**：当前 UBS IO 实现的回调仅包含 DELETE 事件（内部淘汰触发）。RECOVER 事件需要在 UBS IO 侧实现 recovery 扫描逻辑后，才能完成端到端验证。

**DELETE 事件可靠性不足**：当前 RPC 失败后仅打印告警日志后丢弃，没有重试机制。事件也完全在内存中处理，LS 崩溃则积压事件全部丢失。目前依赖 `RegisterBm` 阶段的 UbsioExist 校验作为兜底清理，但该校验仅在 MS 重启或 HA 切主时触发。

**UBS IO 未初始化的运行时恢复**：`s_sSsdWriteAvailable` 一旦置 false 就永久生效直到进程重启。设计意图是保证所有节点淘汰行为一致——一旦检测到 UBS IO 未初始化，整个集群统一跳过 SSD 淘汰。但 UBS IO 初始化失败的节点也可能后续被重新部署修复，当前没有自动恢复机制。

# [Feature] 支持标准化 KV Cache 事件广播发布者（基于 Mooncake RFC #1527）

## 一、背景与动机 (Motivation)

memcache 基于 MemFabric 已实现极致的跨机、跨介质（HBM/DRAM/SSD）内存直连与数据面传输能力。但在**控制面**上，集群的全局调度器（vLLM-ascend 路由层或外部全局 Router）无法实时感知 memcache 内部 KV Block 的物理分布与驱逐状态，产生“缓存盲区”，无法实现精准的缓存感知调度（Cache-aware Routing），造成算力浪费与重复计算。

为彻底解耦存储层与调度层，本特性在 memcache 引入一套基于 [Mooncake RFC #1527](https://github.com/kvcache-ai/Mooncake/issues/1527) 的标准 KV Cache 事件广播机制，向外实时发布 `stored` / `removed` / `cleared` 事件，赋能上游生态。

参考实现：[Mooncake PR #2214](https://github.com/kvcache-ai/Mooncake/pull/2214)（在 `mooncake_master` 上实现 opt-in 的 ZMQ publisher）。本 issue 已对该 PR 的实现思路与**已知缺陷**做了核对，方案在对齐其设计的同时规避其坑（见第六节）。

## 二、核心架构设计 (Architecture Design)

- **部署位置：MetaService 中心化单点发布**。与 Mooncake 将 publisher 置于 `master` 一致。memcache 的对象可见性（`READABLE`）与驱逐决策的**权威状态机都在 MetaService 的 `MmcMetaManager`**，而非 client 数据面热路径。因此 publisher 落在 MetaService，由 `MmcMetaManager` 持有。
- **HA：仅 Leader 发布**。多活 MetaService 下，结合 `mmc_leader_election`，仅当前 leader 启用/bind publisher，follower 不发，避免重复事件。第一版不做 failover 时的事件重放（gap replay）。
- **完全异步、解耦、有损防阻塞**。生产者（MetaManager RPC 线程）→ 有界队列 → 独立 Background Worker 线程 → ZMQ 网络发送。发布失败/拥塞**绝不阻塞** MetaService 元数据 RPC 线程。
- **传输协议**：ZeroMQ `ZMQ_PUB` 广播。
- **序列化格式**：MessagePack（msgpack-c），禁用 JSON。

```mermaid
flowchart LR
  Client["mmc client (data plane)"]
  Meta["MetaService / MmcMetaManager"]
  Pub["KvEventPublisher (async bounded queue)"]
  Worker["Background worker thread"]
  Zmq["ZMQ_PUB socket"]
  Router["External global Router / indexer"]

  Client -->|"Alloc / UpdateState / Remove RPC"| Meta
  Meta -->|"UpdateState READABLE"| Pub
  Meta -->|"Evict / Remove / Move"| Pub
  Meta -->|"startup / shutdown"| Pub
  Pub -->|"enqueue (stored 满即丢; removed/cleared 不丢)"| Worker
  Worker -->|"msgpack 3-frame batch"| Zmq
  Zmq -->|"tcp PUB"| Router
```

## 三、事件粒度（参照 RFC #1527 组合主键）

Router 索引的组合主键为 **`(seq_hash, backend_id, medium)`**，memcache 按此粒度逐副本、逐介质发送事件（**不可**像 Mooncake 那样按整对象聚合成单一 medium，见第六节缺陷）。

- **副本维度（Replica）**：同一前缀在卡 A（`backend_id="npu-0"`）与卡 B（`backend_id="npu-1"`）各自落盘时，分别发各自的 `stored`。Router 在同一 `seq_hash` 下挂载两个 `backend_id`。
- **降级维度（Tiering / Downgrade）**：一块 cache 从 HBM 换出到 Host DRAM，语义等价于同一 `backend_id` 下：
  - 发 `removed`：`medium="hbm"`, `seq_hash=X`
  - 发 `stored`：`medium="dram"`, `seq_hash=X`
  - 让 Router 知道去哪取数据及其延迟代价。

因此埋点必须能拿到**每个 blob 副本的 `rank`（→ `backend_id`）与 `MediaType`（→ `medium`）**。

## 四、详细技术规格 (Technical Specifications)

### 4.1 数据结构与载荷 (Payload)

事件结构遵循 RFC 标准并兼容底层硬件拓扑：

```cpp
struct KvEvent {
    uint64_t event_id;       // 单调递增序列号（按 (backend_id, medium) 流维度递增，并发安全）
    uint64_t timestamp;      // 毫秒级 Unix 时间戳（仅信息用，不参与排序）
    std::string event_type;  // "stored" / "removed" / "cleared"

    // 维度信息
    std::string model_name;
    uint32_t    block_size;
    std::string tenant_id;   // 多租户隔离标识
    std::string backend_id;  // 映射规则：NodeID(rankId) + NPU卡号(deviceId)，如 "npu-0"
    std::string medium;      // 介质：MediaType 映射为 "hbm" / "dram" / "ssd"（远端可细分 "remote_dram"）

    // 数据载荷（仅 stored/removed）
    std::vector<uint64_t>   seq_hashes;     // 由 object_key 解析得到（见 4.3）
    std::optional<uint32_t> base_block_idx; // memcache 无序列树，默认 nil
    std::optional<uint64_t> parent_hash;    // 同上，默认 nil
};
```

### 4.2 序列化 (msgpack)

- ZMQ 三帧批量格式（对齐 Mooncake / vLLM / SGLang）：空 topic 帧 + 大端序列号帧 + msgpack payload 帧 `[timestamp, [events], dp_rank]`。
- **map size 必须动态计算**：按 `std::optional` 字段是否有值、是否开启 legacy 兼容字段，精确声明 map 的键值对数量。硬编码 size 会在反序列化端 Crash（Mooncake 此处有 bug，见第六节）。
- 可选 legacy 兼容字段（`type`、`block_hashes`，默认开启），便于 Dynamo/vLLM relay 模式无适配转发。
- **网络字节序使用 `htobe64`**，禁止手写循环位移。

### 4.3 seq_hash 来源（解析而非计算）

- **不在 memcache 侧计算 XXH3**。对齐 Mooncake：通过 `ParseSeqHashFromObjectKey(object_key)` 从 key 解析得到 u64 哈希，解析失败的 key **跳过**并计入 `skipped_unparsed_keys` 指标。
- **⚠️ 遗留项（后续讨论）**：vllm-ascend `AscendStoreConnector` 的真实 key 是 composite 形式 `{model_name}@pcp{r}@dcp{r}@head_or_tp_rank:{r}@pp_rank:{r}@{block_hash_hex}`（per-layer 传输还会加 `@{layer_id}` 后缀，来源 vLLM RFC #38474 / vllm-ascend kv_pool 文档），**不是裸 `0x` hex**。因此具体解析规则（如何切分取 `block_hash_hex`、宽度是否 ≤64bit、与 Router 的 hash 空间是否一致）**留待后续与 connector / Router owner 讨论后确定**。本期先把 `ParseSeqHashFromObjectKey` 设计为可替换的解析点。

### 4.4 异步并发控制

- **防 CPU 空转**：Background Worker 使用 `std::condition_variable::wait(lock, predicate)` 阻塞挂起，**禁止**使用固定 timeout 的 `wait_for` 轮询（Mooncake 此处用了 5ms 轮询，本期改正）。注意 `#include <condition_variable>`。
- **背压与丢弃（非对称策略）**：
  - 热路径 `Emit()` 入队非阻塞。
  - 队列满时：`stored` 事件**可丢弃**（仅损失一次缓存命中，安全）并计 `dropped_events`；`removed` / `cleared` 事件**不丢弃**（丢弃会导致 Router 出现指向已释放内存的“幽灵缓存”）。
  - 建议队列容量可配置（默认如 65536）。
- **优雅退出 (Graceful Shutdown)**：析构 / 捕获 SIGTERM 时（接入 MetaService 已有的 `MmcMetaServiceProcess::Exit` 流程），置 `stop_=true`、唤醒条件变量，**用 while 循环排空**整个队列后再销毁 ZMQ context（Mooncake 退出时只 drain 一个 batch 会丢尾批，本期改正）。
- **资源安全**：`zmq_msg_t` 用 RAII 封装，避免发送失败路径下的内存泄漏（Mooncake 此处有泄漏风险）。

## 五、核心埋点位置 (Hook Injection Points)

> 落点均在 MetaService / `MmcMetaManager` 侧。

- **EmitStored**：`MmcMetaManager::UpdateState`，blob 状态 `MMC_WRITE_OK` → `READABLE` 成功之后（与 Get 可见性严格一致）。
- **EmitRemoved（主动删除）**：`MmcMetaManager::Remove` / `RemoveAll`；以及写失败 `MMC_WRITE_FAIL` 触发的清理。
- **EmitRemoved（被动驱逐 — 极易遗漏）**：`EvictCallBackFunction` → `PushRemoveList` → `MmcMemObjMeta::FreeBlobs`（`allocator->Free`）物理释放之后。
- **EmitRemoved + EmitStored（降级搬迁）**：`EvictCallBackFunction` 的 `MOVE_DOWN` / `MoveBlob` 完成后——源介质发 `removed` + 目标介质发 `stored`。
- **EmitCleared**：节点启动初始化完成（`MmcMetaServiceProcess` 启动成功）；以及节点退出 / 致命异常宕机前（`MmcMetaService::Stop` / `Exit`），清空 Router 脏拓扑。

## 六、必须规避的 Mooncake PR #2214 缺陷（落实到实现 + UT）

核对 PR 源码与 gemini-code-assist review 后确认的缺陷，本期实现须规避：

1. **msgpack map size 硬编码错误**：Mooncake 声明 `pack_map(17/14)` 但实际 pack 了 18/15 个键 → 反序列化崩。→ **动态计算 map size** 并加 UT 校验。
2. **副本/介质粒度缺失**：Mooncake 仅当整对象所有副本失效才发 `removed`，且只取单一 medium → 单副本/单介质驱逐时 Router 不知情。→ 本期按 `(seq_hash, backend_id, medium)` 粒度逐副本逐介质发（见第三节）。
3. **端序手写**：Mooncake 用 `for` 循环翻字节。→ 用 `htobe64`。
4. **退出 drain 不完整**：Mooncake 退出只 drain 一个 batch。→ while 循环排空。
5. **worker 轮询**：Mooncake 用 `wait_for(5ms)`。→ `wait(lock, pred)` 阻塞挂起。
6. （附）reviewer 指出 ZMQ msg 泄漏、缺 `#include <condition_variable>`。→ RAII + 补 include。

## 七、配置项 (Configuration)

参照 `mmc_config_const.h` + `MetaServiceConfig::LoadDefault` + `mmc_def.h` 的现有模式新增（默认全部关闭）：

- `ock.mmc.kv_events.enable`：默认 `false`。
- `ock.mmc.kv_events.endpoint`：ZMQ PUB bind 地址，如 `tcp://0.0.0.0:5557`。
- `ock.mmc.kv_events.model_name` / `tenant_id` / `backend_id` / `block_size` / `dp_rank`。
- `ock.mmc.kv_events.queue_capacity`：默认 65536。
- `ock.mmc.kv_events.emit_legacy_compat`：默认 `true`。

依赖（msgpack-c C++ headers + libzmq 静态库）为 `3rdparty/` 下的 **git submodule**（`3rdparty/msgpack-c`、`3rdparty/libzmq`），随 `git submodule update --init 3rdparty/` 与 nlohmann/spdlog 一并拉取；libzmq 静态库由 `3rdparty/CMakeLists.txt` 在 `MMC_ENABLE_KV_EVENTS=ON` 时构建。加编译开关 `MMC_ENABLE_KV_EVENTS` 默认 `OFF`，未启用时不构建 kv_event 模块。

## 八、指标与运维 (Observability)

- 接入 `MmcMetaMetricManager` + `MmcRestApiFacade::BuildPrometheusMetrics`（已有 prometheus-cpp-lite），暴露：`published_batches` / `published_events` / `dropped_events` / `skipped_unparsed_keys`。
- 新增 HTTP 端点 `GET /kv_events/status`（对齐 Mooncake），返回 `enabled` 与上述统计。

## 九、开放问题 / 遗留项 (Open Questions)

- **[遗留] seq_hash 解析规则**：vllm-ascend composite key 的具体解析方式、`block_hash_hex` 宽度与编码、与 Router hash 空间（vLLM `BlockHash` vs RFC XXH3-1337）的一致性 —— 后续与 connector / Router owner 讨论确定。
- **副本/降级最终粒度**：与 SE 进一步确认。
- **HA failover 事件重放**：第一版不做。

## 十、开发与实施计划 (Target: develop branch)

**Phase 0：契约对齐（遗留项可并行推进，不阻塞 Phase 1 脚手架）**

- [ ] 与 vllm-ascend connector owner 确认 memcache backend 的 key 格式 / `block_hash_hex` 宽度 / hash 语义。
- [ ] 与 SE 敲定副本/降级事件粒度。

**Phase 1：基础设施（已完成）**

- [x] CMake `find_library`/`find_path` 探测 libzmq + msgpack-c，加 `MMC_ENABLE_KV_EVENTS`（默认 OFF，不影响现有构建）。
- [x] 定义 `KvEvent` 结构与 msgpack codec：用单一来源 `EmitEventMapFields` 同时驱动 `pack_map` 计数与打包，从结构上规避 Mooncake 的 map-size 缺陷；`htobe64` 大端帧；optional 按值 `pack_nil`。
- [x] 实现 `ParseSeqHashFromObjectKey`（可替换解析点；当前对齐 Mooncake 整串语义，composite 解析按遗留项落地）。
- [x] UT：核心 `test_kv_event`（依赖无关，10/10 通过）；`test_kv_event_codec`（门控，序列化/反序列化往返，3/3 通过）。
- 落地位置：`src/memcache/csrc/kv_event/`（`mmc_kv_event.{h,cpp}` 核心、`mmc_kv_event_codec.{h,cpp}` 门控），测试 `test/ut/testcase/memcache/csrc/kv_event/`。

**Phase 2：核心引擎 KvEventPublisher（进行中）**

- [x] `mutex + condition_variable::wait(lock,pred)` 有界队列，非对称丢弃（stored 满即丢、removed/cleared 不丢）。
- [x] 单 Background Worker + while 循环 drain 优雅退出；每介质流 `event_id` 单调递增。
- [x] 传输层抽象 `IKvEventTransport` + `ZmqPubTransport`（3 帧 + `htobe64` + RAII `zmq_msg_t`）+ `MakeZmqPubTransport` 工厂。
- [x] UT：`test_kv_event_publisher`（fake transport，5/5）；ZMQ 环回端到端冒烟验证通过。
- [x] 配置项接入：`mmc_config_const.h`（`ock.mmc.kv_events.*`）+ `mmc_def.h`（`mmc_meta_service_config_t` 新字段）+ `MetaServiceConfig::LoadDefault`/`GetMetaServiceConfig` + `create_default_meta_config` + pybind 属性；`BuildKvEventConfig` 映射 + UT（默认 UT 12/12 通过）。
- [x] publisher 所有权接入 `MmcMetaService`（`#ifdef MMC_ENABLE_KV_EVENTS` 门控）：`Start` 经 `BuildKvEventConfig` + `MakeZmqPubTransport` 创建；`Stop` 在 `metaMgrProxy_->Stop` 前 `reset()` 触发 drain。
- [x] HA：仅 leader 发布——publisher 增 `SetActive(bool)`；`haEnable=false` 单节点 Start 即 active；`haEnable=true` 由 `MmcMetaServiceProcess` 主循环按 `leaderElection_->GetSnapshot().role == "leader"` 切换 `SetPublishActive`。
- [x] ODR 安全：`MMC_ENABLE_KV_EVENTS` / `MSGPACK_NO_BOOST` 在顶层 `add_compile_definitions` 全局开启（ON 时），保证库与测试 TU 对 `MmcMetaService` 类布局一致。
- [x] 指标与运维：`/metrics` 追加 `memcache_kv_events_{published,dropped,skipped_unparsed}_total`（经 `MmcRestApiFacade` 直接读 `metaService_->GetKvEventStats()`，不改 `MmcMetaMetricManager`、无重复计数）；新增 `GET /kv_events/status` 返回 `{enabled, published_batches, published_events, dropped_events, skipped_unparsed_keys}`。未启用/OFF 构建时端点存在但 `enabled=false`、计数为 0。
- 落地位置：`mmc_kv_event_publisher.{h,cpp}`、`mmc_kv_event_zmq_transport.{h,cpp}`、`mmc_kv_event_config.{h,cpp}`；接线 `mmc_meta_service.{h,cpp}`、`mmc_meta_service_process.cpp`、`mmc_rest_api_facade.{h,cpp}`、`mmc_http_server.cpp`。

> Phase 2 全部完成。

**Phase 3：业务埋点与测试（已完成核心埋点）**

- [x] 解耦设计：新增纯头文件接口 `kv_event/mmc_kv_event_sink.h`（`IKvEventSink`，仅依赖 `<string>`）。`MmcMetaManager` 只持有 `IKvEventSink*`（非持有，nullptr 即禁用），不直接耦合 publisher / ZMQ / msgpack——OFF 构建零依赖零开销、无需在业务代码散布 `#ifdef`，且可用 fake sink 单测。`KvEventPublisher` 实现该接口（`OnStored/OnRemoved/OnCleared` 转发到 `Publish*`）。
- [x] 逐副本 backend_id：`Publish*` 增加可选 `backendId` 形参（空则回退配置静态值）；`event_id` 流维度由 `medium` 升级为 RFC 组合主键 `(backend_id, medium)`。`MmcMetaManager` 用 `EventBackendId(base, rank)`（`{base}-{rank}`）+ `EventMedium(MediaType)`（小写 `hbm/dram/ssd`）映射逐 blob 的 rank/介质。
- [x] **stored** 埋点：`UpdateState` 与 `UpdateBlobState` 的 `MMC_WRITE_OK` 成功（`ALLOCATED→READABLE`，与 Get 可见性一致）；`CopyBlob` 目标副本写成功后（覆盖新副本 `ReplicateBlob` 与降级目标介质）。
- [x] **removed** 埋点：统一在物理释放点（`MmcMemObjMeta::FreeBlobs` 返回的已释放 blob）逐副本逐介质发出，覆盖 `PushRemoveList`（异步线程池 + 同步回退两分支，含 `Remove`/`RemoveAll`/驱逐直删）、`MoveBlob`（降级源介质）、`Unmount`。
- [x] **降级搬迁**：`EvictCallBackFunction` 的 `MOVE_DOWN → MoveBlob` 自动产生「目标介质 stored（CopyBlob）+ 源介质 removed（FreeBlobs）」一对事件。
- [x] **cleared** 埋点：节点启动完成（非 HA 立即；HA 由 process 主循环在 follower→leader 翻转时补发）、退出前（`MmcMetaService::Stop` 销毁 publisher 前）。
- [x] 生命周期安全：`Stop()` 调整顺序——先发 cleared，再停 `metaMgrProxy_`（线程池）与 `metaNetServer_`（RPC 线程），确认无埋点线程后再解除 manager 的 sink 引用并 `reset()` publisher（析构 while 循环 drain 排空尾批），杜绝 UAF。
- [x] **UT**：`test_mmc_meta_manager_kv_events.cpp`（fake sink，依赖无关，并入 `test_mmc_test`）覆盖 stored 时机/粒度、Remove/RemoveAll 异步 removed、sink 为空 no-op；连同既有 KvEvent 用例本地 16/16 通过。
- [x] **E2E**：`test/python/memcache/kv_events/kv_events_e2e.py`（pyzmq + msgpack）。严格按线格式解码三帧 + msgpack `[ts,[events],dp_rank]`，校验：ZMQ seq 单调、每 `(backend_id, medium)` 流 `event_id` 连续无空洞/重复/回退、顺序无关地观测降级（同一 `seq_hash` 的 `removed(mA)+stored(mB)`），并可选经 `/kv_events/status` 交叉核对 published/dropped/skipped。
  - `subscribe` 模式订阅真实 MetaService；`selftest` 模式本地合成同样线格式自检（无需服务）。本地 `selftest` 通过（降级 dram→hbm 检出、event_id 连续、stored/removed/cleared 计数正确）。
- 落地位置：新增 `kv_event/mmc_kv_event_sink.h`；改 `kv_event/mmc_kv_event_publisher.{h,cpp}`、`meta_service/mmc_meta_manager.{h,cpp}`、`meta_service/mmc_meta_service.{h,cpp}`、`meta_service/mmc_meta_service_process.cpp`；测试 `meta_service/test_mmc_meta_manager_kv_events.cpp`、`test/python/memcache/kv_events/kv_events_e2e.py`。

> Phase 3 完成：开启特性并 mount/写入/删除/驱逐时即按 `(seq_hash, backend_id, medium)` 粒度对外广播 stored/removed/cleared，已有 C++ 埋点 UT + Python E2E 订阅校验覆盖。唯一剩余为 seq_hash composite key 解析（遗留项，见第九节，需与 connector/Router owner 对齐）。

### E2E 用法

```bash
# 依赖（运行 E2E 脚本的机器）
pip install pyzmq msgpack
#   外部管控环境(PEP 668, 如较新 Ubuntu/WSL)二选一：
#   pip install --user --break-system-packages pyzmq msgpack
#   或  python3 -m venv venv && ./venv/bin/pip install pyzmq msgpack

# 1) 先启动脚本订阅（就绪后再触发存取负载，规避 ZMQ PUB/SUB 慢加入丢包）
python3 test/python/memcache/kv_events/kv_events_e2e.py subscribe \
    --endpoint tcp://<meta_host>:5557 \
    --status-url http://<meta_host>:<http_port>/kv_events/status \
    --duration 60 --expect-events 100 --verbose

# 2) 不依赖服务，本地自检脚本解码/校验逻辑
python3 test/python/memcache/kv_events/kv_events_e2e.py selftest
```

对应 MetaService 侧需开启配置（见第七节）：`ock.mmc.kv_events.enable=true`、
`ock.mmc.kv_events.endpoint=tcp://0.0.0.0:5557`、`ock.mmc.kv_events.backend_id=<节点标识>`。

**联调步骤、已知问题与故障排查**见 [memcache_kv_events_e2e_guide.md](./memcache_kv_events_e2e_guide.md)。

## 参考

- Mooncake RFC #1527：https://github.com/kvcache-ai/Mooncake/issues/1527
- Mooncake PR #2214：https://github.com/kvcache-ai/Mooncake/pull/2214
- vLLM Mooncake Store Connector RFC #38474：https://github.com/vllm-project/vllm/issues/38474

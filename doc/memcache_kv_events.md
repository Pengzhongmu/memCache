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

**构建 vs 运行开关（两层）**

| 层级 | 开关 | 作用 |
|------|------|------|
| 编译 | `MMC_ENABLE_KV_EVENTS`（CMake，默认 OFF） | 是否编译/链接 `kv_event/`、msgpack、libzmq |
| 运行 | `ock.mmc.kv_events.enable`（默认 false） | 是否在 `MmcMetaService::Start` 创建 publisher |

业务代码（`mmc_meta_service` / `process`）不再散落 `#ifdef`：由 `MmcMetaKvEvents`（`mmc_meta_kv_events.{h,cpp}`）封装生命周期；编译门控仅在该 bridge 的 `.cpp` 内。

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
    // wire 上 stored 仍带 nil：base_block_idx / parent_hash / token_ids（C++ 结构体无对应字段）
};
```

### 4.2 序列化 (msgpack)

- ZMQ 三帧批量格式（对齐 Mooncake / vLLM / SGLang）：空 topic 帧 + 大端序列号帧 + msgpack payload 帧 `[timestamp, [events], dp_rank]`。
- **map size 必须动态计算**：按 `std::optional` 字段是否有值、是否开启 legacy 兼容字段，精确声明 map 的键值对数量。硬编码 size 会在反序列化端 Crash（Mooncake 此处有 bug，见第六节）。
- 可选 legacy 兼容字段（`type`、`block_hashes` 等，**代码默认开启**）。当前**无** `ock.mmc.kv_events.emit_legacy_compat` 配置项（固定 `KvEventConfig::emitLegacyCompat=true`）；RFC 消费端可忽略这些 duplicate 字段。
- **网络字节序使用 `htobe64`**，禁止手写循环位移。

### 4.3 seq_hash 来源（从 composite key 末段提取，不计算）

- **不在 memcache 侧计算 hash**。vllm(-ascend) MooncakeStore connector 的 key 形如
  `{model}@tp_rank:{r}@pcp{r}@dcp{r}@pp_rank:{r}@group:{g}@{block_hash_hex}`，其中
  `block_hash_hex = BlockHash(bytes).hex()`（vLLM 默认 sha256 → 64 个十六进制字符）。
- **`ExtractBlockHashFromObjectKey(object_key)`**：取最后一个 `@` 之后的末段作为 block_hash hex，去可选 `0x` 前缀并校验为非空 hex；失败（空/非 hex）则跳过并计入 `skipped_unparsed_keys`。字段顺序随 vLLM 版本可能变，故按**末段**而非固定位置切分。
- **hash 形态可配**（`ock.mmc.kv_events.hash_as_int`，默认 `true`）：
  - `true`（默认）：发**低 64 位整数**（取 hex 末 16 字符大端值），对齐 vLLM **默认** `VLLM_KV_EVENTS_USE_INT_BLOCK_HASHES=1` 的 int64 形态——与 `maybe_convert_block_hash` 的 `int.from_bytes(big) & ((1<<64)-1)` 逐位等价。vLLM 引擎本体与 mooncake connector 发给 Router 的 `block_hashes` 默认均为此形态。
  - `false`：发**完整 hex 字符串**，不丢信息，对齐 vLLM 关闭该 env 时的 `bytes` 形态。
- **对齐要点**：消费端（indexer/Router）join 的是 vLLM 引擎本体发的 `block_hashes`，其形态由 vLLM 的 `VLLM_KV_EVENTS_USE_INT_BLOCK_HASHES`（默认 True）与 `caching_hash_algo`/`PYTHONHASHSEED` 决定。mmc 的 `hash_as_int` 默认 `true` 即对齐 vLLM 默认；仅当部署显式关闭该 env 时才需切 `false`。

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

`ock.mmc.kv_events.*` 定义见 `mmc_config_const.h`，映射见 `BuildKvEventConfig`：

- `ock.mmc.kv_events.enable`：默认 `false`。
- `ock.mmc.kv_events.endpoint`：ZMQ PUB bind，如 `tcp://0.0.0.0:5557`（**必填**，空则 transport 失败）。
- `ock.mmc.kv_events.model_name` / `tenant_id` / `block_size` / `queue_capacity`（默认 65536）。
- `ock.mmc.kv_events.hash_as_int`：默认 `true`（见 4.3）。
- `ock.mmc.kv_events.backend_id`：**可选**。空且 `enable=true` 时自动解析：`MMC_KV_EVENTS_BACKEND_ID` → 非 loopback IP → hostname。逐副本事件追加 `-{rank}`。
- Legacy：`KvEventConfig::emitLegacyCompat` 默认 `true`，**无** ini 项；RFC 消费端可忽略 `type`/`block_hashes` 等 duplicate 键。

编译 vs 运行两层开关见**第二节**。依赖为 `3rdparty/msgpack-c`、`3rdparty/libzmq` submodule，`MMC_ENABLE_KV_EVENTS=ON` 时由 `3rdparty/CMakeLists.txt` 构建 libzmq。

## 八、指标与运维 (Observability)

- 接入 `MmcMetaMetricManager` + `MmcRestApiFacade::BuildPrometheusMetrics`（已有 prometheus-cpp-lite），暴露：`published_batches` / `published_events` / `dropped_events` / `skipped_unparsed_keys`。
- 新增 HTTP 端点 `GET /kv_events/status`（对齐 Mooncake），返回 `enabled` 与上述统计。

## 九、开放问题 / 遗留项 (Open Questions)

- **hash 算法空间**：mmc 不计算 hash，只解析 key 末段；与 vLLM `caching_hash_algo` / `PYTHONHASHSEED` 的一致性由 connector 保证 key 形态。
- **HA failover 事件重放**：第一版不做。

## 十、开发与实施计划 (Target: develop branch)

**Phase 0：契约对齐（遗留项可并行推进，不阻塞 Phase 1 脚手架）**

- [ ] 与 vllm-ascend connector owner 确认 memcache backend 的 key 格式 / `block_hash_hex` 宽度 / hash 语义。
- [ ] 与 SE 敲定副本/降级事件粒度。

**Phase 1：基础设施（已完成）**

- [x] CMake `find_library`/`find_path` 探测 libzmq + msgpack-c，加 `MMC_ENABLE_KV_EVENTS`（默认 OFF，不影响现有构建）。
- [x] 定义 `KvEvent` 结构与 msgpack codec：用单一来源 `EmitEventMapFields` 同时驱动 `pack_map` 计数与打包，从结构上规避 Mooncake 的 map-size 缺陷；`htobe64` 大端帧；optional 按值 `pack_nil`。
- [x] 实现 `ExtractBlockHashFromObjectKey` / `ParseSeqHashFromObjectKey`：取 composite key **最后一个 `@` 之后**的 hex 末段（见 4.3、十二节）。
- [x] UT：核心 `test_kv_event`（依赖无关，10/10 通过）；`test_kv_event_codec`（门控，序列化/反序列化往返，3/3 通过）。
- 落地位置：`src/memcache/csrc/kv_event/`（`mmc_kv_event.{h,cpp}` 核心、`mmc_kv_event_codec.{h,cpp}` 门控），测试 `test/ut/testcase/memcache/csrc/kv_event/`。

**Phase 2：核心引擎 KvEventPublisher（进行中）**

- [x] `mutex + condition_variable::wait(lock,pred)` 有界队列，非对称丢弃（stored 满即丢、removed/cleared 不丢）。
- [x] 单 Background Worker + while 循环 drain 优雅退出；每介质流 `event_id` 单调递增。
- [x] 传输层抽象 `IKvEventTransport` + `ZmqPubTransport`（3 帧 + `htobe64` + RAII `zmq_msg_t`）+ `MakeZmqPubTransport` 工厂。
- [x] UT：`test_kv_event_publisher`（fake transport，5/5）；ZMQ 环回端到端冒烟验证通过。
- [x] 配置项接入：`mmc_config_const.h`（`ock.mmc.kv_events.*`）+ `mmc_def.h`（`mmc_meta_service_config_t` 新字段）+ `MetaServiceConfig::LoadDefault`/`GetMetaServiceConfig` + `create_default_meta_config` + pybind 属性；`BuildKvEventConfig` 映射 + UT（默认 UT 12/12 通过）。
- [x] publisher 经 `MmcMetaKvEvents` 接入 `MmcMetaService`：`Start` → `BuildKvEventConfig` + `MakeZmqPubTransport` + 注入 `MmcMetaManager::SetEventSink`；`Stop` 顺序：cleared → 停 RPC/线程池 → `Shutdown`（解绑 sink + drain）。
- [x] HA：仅 leader 发布——publisher 增 `SetActive(bool)`；`haEnable=false` 单节点 Start 即 active；`haEnable=true` 由 `MmcMetaServiceProcess` 主循环按 `leaderElection_->GetSnapshot().role == "leader"` 切换 `SetPublishActive`。
- [x] ODR 安全：`MMC_ENABLE_KV_EVENTS` / `MSGPACK_NO_BOOST` 在顶层 `add_compile_definitions` 全局开启（ON 时），保证库与测试 TU 对 `MmcMetaService` 类布局一致。
- [x] 指标与运维：`/metrics` 追加 `memcache_kv_events_{published,dropped,skipped_unparsed}_total`（经 `MmcRestApiFacade` 直接读 `metaService_->GetKvEventStats()`，不改 `MmcMetaMetricManager`、无重复计数）；新增 `GET /kv_events/status` 返回 `{enabled, published_batches, published_events, dropped_events, skipped_unparsed_keys}`。未启用/OFF 构建时端点存在但 `enabled=false`、计数为 0。
- 落地位置：`mmc_kv_event_publisher.{h,cpp}`、`mmc_kv_event_zmq_transport.{h,cpp}`、`mmc_kv_event_config.{h,cpp}`、`mmc_meta_kv_events.{h,cpp}`；接线 `mmc_meta_service.{h,cpp}`、`mmc_meta_service_process.cpp`、`mmc_rest_api_facade.{h,cpp}`、`mmc_http_server.cpp`。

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

> Phase 3 完成：开启特性并 mount/写入/删除/驱逐时即按 `(seq_hash, backend_id, medium)` 粒度对外广播 stored/removed/cleared，已有 C++ 埋点 UT + Python E2E 订阅校验覆盖。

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

对应 MetaService 侧需开启配置（见第七节）：`ock.mmc.kv_events.enable=true`、`ock.mmc.kv_events.endpoint=tcp://0.0.0.0:5557`；`backend_id` 可省略（自动解析）或显式设置。

**联调步骤、已知问题与故障排查**见 [memcache_kv_events_e2e_guide.md](./memcache_kv_events_e2e_guide.md)。

## 十一、当前实现：写入路径全链路（代码级，供讲解）

> 目标：讲清「上层的 object_key 如何到达 mmc 并最终触发一条 `stored` 广播」。结论先记：**mmc 全程把 object_key 当不透明字符串透传、落库；hash 不是上层单独传的字段，而是广播前一刻从 key 末段提取；rank/medium 来自 blob 物理属性（mmc 权威数据面信息）。**

逐跳调用链（写入 → 落库 → 触发事件）：

| 跳 | 代码位置 | 作用 / key 形态 |
|---|---|---|
| ① 入口 | `mmcache_store.cpp:208 MmcacheStore::PutFrom(key, buffer, direct, ...)` | 上层只给 object_key 字符串（≤256B）；`medium` 由 `direct`(L2G→HBM / H2G→DRAM) 决定，是**物理位置**非语义 |
| ② C API | `mmc_client.cpp:62 mmcc_put(key, ...)` | 仅校验 key 非空 / ≤256；**无 metadata/hash 形参** |
| ③ 客户端 | `mmc_client_default.cpp:174 MmcClientDefault::Put` | 两跳 RPC：`AllocRequest{key,...}` 分配 → 数据面写 → `BatchUpdateRequest{MMC_WRITE_OK}` 转可见 |
| ④ Alloc | `mmc_meta_net_server.cpp:169 HandleAlloc` → `mmc_meta_manager.cpp:179 MmcMetaManager::Alloc(key,...)` | `metaContainer_->Insert(key, metaObj)`：key 成为元数据主键；GVA 场景记入 `gva2updateMap_(key)` |
| ⑤ UpdateState | `mmc_meta_net_server.cpp:227 HandleUpdate` → `mmc_meta_manager.cpp:252 UpdateState(key, loc, MMC_WRITE_OK,...)` | blob `ALLOCATED→READABLE` 成功后收集 `(rank, medium)` 并 `EmitStored(key, rank, media)` |
| ⑥ 埋点 | `mmc_meta_manager.cpp:47 EmitStored` → `eventSink_->OnStored(key, EventMedium(media), EventBackendId(base, rank))` | key 原样透传；`EventMedium`=小写 hbm/dram/ssd；`EventBackendId`=`{base}-{rank}` |
| ⑦ 广播 | `mmc_kv_event_publisher.cpp` `PublishBatch` → `ExtractBlockHashFromObjectKey` → `SerializeEventBatch` → ZMQ 3 帧 | 末段 hash 提取在 worker 线程；`emitHashAsInt` 来自配置 |

```mermaid
sequenceDiagram
  participant U as 上层(connector/py)
  participant C as mmc client
  participant M as MetaService/MmcMetaManager
  participant P as KvEventPublisher(worker)
  participant R as Router/indexer
  U->>C: PutFrom(key, buf)
  C->>M: AllocRequest{key} (RPC)
  C->>M: 数据面写 + UpdateRequest{WRITE_OK}
  M->>M: UpdateState: ALLOCATED→READABLE
  M->>P: EmitStored(key, rank, medium) [OnStored]
  P->>P: ExtractBlockHashFromObjectKey(key) 取末段 hash
  P->>R: ZMQ 3 帧 [topic][seq BE][msgpack batch]
```

**关键事实（讲解要点）**：
- `mmcc_put` 签名 `(key, buf, options, flags)` **无 metadata 参数** → 当前上层无法把结构化 block_hash 透传进来，mmc 只能从 key 末段事后提取（这是“为何解析末段”的根因）。
- rank/medium 来自 `blob->Rank()` / `blob->Type()`，是 mmc 掌握的数据面真值——这也是 mmc 相对“connector 只发 stored”的差异化能力来源（见十四节）。

## 十二、seq_hash 解析与 hash 形态对齐（代码级）

**解析（`mmc_kv_event.cpp`）**：

```cpp
// ExtractBlockHashFromObjectKey: 取最后一个 '@' 之后的末段，去 0x 前缀，校验非空 hex
const auto pos = objectKey.rfind('@');
std::string tail = (pos == npos) ? objectKey : objectKey.substr(pos + 1);
// ...去 0x、find_first_not_of("0-9a-fA-F") 校验；空/非 hex -> nullopt(计 skipped)

// BlockHashHexToU64: 取末 16 个 hex 字符(低 64 位，大端)，stoull(base16)
if (hex.size() > 16) hex = hex.substr(hex.size() - 16);
return std::stoull(hex, nullptr, 16);
```

**与 vLLM 的等价性**（`kv_cache_utils.py:77 maybe_convert_block_hash`）：

| | vLLM | mmc `BlockHashHexToU64` |
|---|---|---|
| 输入 | 原始 32 字节 `hash_bytes` | key 末段 hex（= `hash_bytes.hex()`） |
| 取值 | `int.from_bytes(big) & ((1<<64)-1)` = 末 8 字节大端 | 末 16 hex 字符 `stoull(16)` = 末 8 字节大端 |
| 结果 | 大端低 64 位 | 大端低 64 位（**逐位等价**） |

**形态可配 `ock.mmc.kv_events.hash_as_int`（默认 `true`）**：见 4.3。默认 int64 对齐 vLLM 默认（`VLLM_KV_EVENTS_USE_INT_BLOCK_HASHES=1`）；`false` 发完整 hex 串。

## 十三、上层推理引擎（vLLM）实现与对接（代码级）

### 13.1 vLLM 的 KV event 主干：scheduler 中央发布

vLLM 的 KV event **不在 connector 各自发**，而是由 scheduler 统一收集后用一个 publisher 发：

```python
# vllm/v1/core/sched/scheduler.py:137  scheduler 持有唯一 publisher
self.kv_event_publisher = EventPublisherFactory.create(...)
# scheduler.py:1583-1597  每调度步收集两路事件并发布
events = self.kv_cache_manager.take_events()          # ① 引擎自身 GPU prefix cache 事件
connector_events = self.connector.take_events()       # ② connector 旁路补充事件
events.extend(connector_events)
self.kv_event_publisher.publish(KVEventBatch(ts=..., events=events))
```

- 来源①（`block_pool.py:510 take_events`）：引擎自身 `BlockStored/BlockRemoved/AllBlocksCleared`，**完整**（含 removed/cleared）。
- 来源②（connector `take_events`）：各存储后端补充，**实践中基本只发 BlockStored**（见十四节）。
- 发布器 `ZmqEventPublisher`（`kv_events.py:274`）：ZMQ PUB + 后台线程 + 序列号 + ROUTER replay buffer；线格式 3 帧 `[topic][8B seq BE][msgpack]`，payload `EventBatch=[ts,[events],dp_rank]`（`kv_events.py:25/434`）。

### 13.2 block_hash 怎么算（链式前缀哈希）

```python
# vllm/v1/core/kv_cache_utils.py:541 hash_block_tokens
block_hash = hash_function((parent_block_hash, tuple(curr_block_token_ids), extra_keys))
```

- 链式：每块依赖父块 hash；首块父用随机 `NONE_HASH`。`hash_function` 默认 sha256（→ 32 字节 bytes）。
- 发 KV event 时过 `maybe_convert_block_hash`（`kv_cache_utils.py:77`），受 `VLLM_KV_EVENTS_USE_INT_BLOCK_HASHES` 控制，**默认 `True`**（`envs.py:241`）→ event 里 `block_hashes` 默认是 int64。

### 13.3 存储 key 怎么拼（connector 产物，非引擎核心）

```python
# vllm/.../mooncake/store/data.py:58 PoolKey.to_string
f"{model}@tp_rank:{tp}@pcp{pcp}@dcp{dcp}@pp_rank:{pp}@group:{g}@{chunk_hash}"
# data.py:149 process_tokens: chunk_hash = block_hash.hex()  (完整 hex，无 0x)
```

即 mmc 收到的 object_key 末段 = `block_hash.hex()`。**注意两个出口**：存储 key 里永远是完整 hex；KV event 的 `block_hashes` 默认是 int64。mmc 解析末段 hex 后按 `hash_as_int` 转 int64 即可与 event 对齐。

### 13.4 connector 接口（一个能用的 connector 要实现什么）

`KVConnectorBase_V1`（`base.py`）的 `@abstractmethod` 全是**存取传输职责**，KV event 只是可选附属：

| 必实现（abstract） | 职责 | mmc 对应 |
|---|---|---|
| `get_num_new_matched_tokens` | 查存储命中多少前缀 | `mmcc_query`/`batch_exist` |
| `update_state_after_alloc` / `build_connector_meta` | 构造本步 load/save 元数据 | 组织 key 列表 |
| `start_load_kv` / `wait_for_layer_load` | 从存储 load 回 GPU | `mmcc_get`/`GetIntoLayers` |
| `save_kv_layer` / `wait_for_save` | GPU KV 存进存储 | `mmcc_put`/`PutFromLayers` |
| `take_events` / `get_kv_connector_kv_cache_events`（**非 abstract，可选**） | 产 KV event | 见十节路线 |

### 13.5 mmc 与 vLLM 的对接定位（RFC #1408 两 Scheme）

[RFC #1408](https://github.com/kvcache-ai/Mooncake/issues/1408) 讨论存储侧如何把事件接入 indexer：

- **Scheme 1（存储侧上报，透传 block_hash/token_ids）**：connector 在 put 时把语义透传进存储，存储首个 stored 带出 block_hash。
- **Scheme 2（connector 上报绑定，存储只报 mooncake_key+副本位置）**。

**mmc 定位**：在 **C++ MetaService 存储侧广播**（数据面：副本位置/medium/驱逐/迁移/cleared），block_hash 经 connector 拼进 object_key 末段透传过来由 mmc 提取——既保留存储侧集中广播（跨框架复用），又避免 mmc 重算 hash。indexer 用 block_hash（int64）把 vLLM 引擎事件与 mmc 存储事件 join。

## 十四、竞品现状对照（代码级，仅作对标参考）

> 作为同级存储后端，列出业界两种已落地形态，便于评审我们的取舍。

### 14.1 Mooncake 的两条路并存（尚未收敛）

- **存储侧 C++ publisher**（RFC #1527 / PR #2214，对应 Scheme 1 风格）：在 master 进程发事件，含副本位置；mmc 本特性与这条路同级别、并在其设计上规避了已知缺陷（见第六节）。
- **vLLM 内的 connector 上报**（`MooncakeStoreConnector`，Scheme 2 简化版）：

```python
# vllm/.../mooncake/store/worker.py:626  put 成功后由 connector 现造 BlockStored
stored_event = BlockStored(block_hashes=[...], parent_block_hash=..., token_ids=...,
                           block_size=..., medium="cpu", ...)  # medium 硬编码 "cpu"
# worker.py:610 block_hashes 经 maybe_convert_block_hash -> 默认 int64
# 经 connector.take_events() 交给 scheduler 的 publisher 统一广播
```

**该路的局限（讲解要点）**：只在 put 时刻补发 `BlockStored`，**拿不到存储内部的驱逐/迁移/副本生命周期**，`medium` 写死 `"cpu"`，无副本位置。即“connector 旁路”普遍退化为“存进去发个 stored”。

### 14.2 LMCache 对照

```python
# vllm/.../lmcache_connector.py:230 get_kv_connector_kv_cache_events
events = self._lmcache_engine.get_kv_events()   # 进程内 engine 本地 pull
blocks = [BlockStored(block_hashes=e.block_hashes, ..., medium=e.medium) for e in events]
```

LMCache 把“取事件”做成 connector 进程内可本地调用的 `get_kv_events()`。**mmc 拓扑不同**：事件权威源在远端 C++ MetaService，connector 手里只有远程 client，不能本地 pull——故 mmc 选择 C++ 存储侧直接广播（或后续若要接 connector pull，需在 client 加 RPC 拉取，见十节路线讨论）。

### 14.3 mmc 的差异化

mmc 在 C++ MetaService 广播**完整数据面事件**：逐副本逐介质的 `stored/removed`、降级搬迁（`removed(src)+stored(dst)`）、`cleared`——这正是上述 connector 旁路普遍缺失的部分，是 mmc 作为存储后端的核心价值。

## 十五、风险与待 committer 确认项（评审清单）

| # | 风险 / 待确认 | 现状与缓解 | 需决策 |
|---|---|---|---|
| 1 | **hash 空间对齐** | mmc `hash_as_int` 默认 `true`，与 vLLM `VLLM_KV_EVENTS_USE_INT_BLOCK_HASHES`（默认 True）+ `caching_hash_algo`(sha256) + `PYTHONHASHSEED` 一致才能 join | 与 Router/indexer owner 锁定这三项；不一致则切 `hash_as_int=false` 或对齐算法 |
| 2 | **hex 模式 str≠bytes** | `hash_as_int=false` 时 mmc 发 msgpack **string**（hex），而 vLLM 关 env 时发 **bytes(bin)**，二者不逐字节相等。默认 int 模式不受影响 | 若确需对齐 vLLM bytes，需把 hex 模式改为发原始 bytes(bin) |
| 3 | **composite key 末段假设** | 解析按“最后一个 `@` 后末段”；当前 vLLM 主仓 `data.py` 末段就是 block_hash hex。若某版本追加 `@{layer_id}` 后缀，末段会变成 layer_id（数字也是合法 hex）→ 误取 | 确认目标 connector 版本 key 结构；必要时改取倒数第二段或按前缀规则 |
| 4 | **线格式差异** | mmc 发 msgpack **具名 map**；vLLM `kv_events.py` 用 msgspec **array_like + tag**（位置数组）。vLLM 原生 `msgspec.Decoder` 解不了 map | 确认消费端是自研 indexer（map 可）还是 vLLM 原生 decoder（需改 array_like+tag） |
| 5 | **可靠性 / replay** | vLLM `ZmqEventPublisher` 有 ROUTER replay + seq buffer；mmc 目前仅单调 seq、无 replay。PUB/SUB 慢加入或丢包后下游无法补洞（与“removed/cleared 不丢”承诺有张力） | 是否需补 replay endpoint，或在文档明确为已知差距 |
| 6 | **消费端契约未最终锁定** | int/hex、字段集、topic、msgpack 编码形态均待与 Router owner 确认 | 一次性敲定契约（决定 #1/#2/#4） |
| 7 | **connector 维护成本** | 接入 vLLM/SGLang 各需一份 connector；mmc 走 ascend out-of-tree 则自维护 | 评估 connector 是否进 vllm-ascend、由谁维护 |

> 当前默认配置（`hash_as_int=true`）已对齐 vLLM 默认形态，上线前唯一**必须**锁定的是 #1 + #6（消费端 hash 空间与契约）。

## 十六、实现速查（调试 / 读代码）

### 16.1 关键源文件

| 模块 | 文件 | 职责 |
|------|------|------|
| Bridge | `meta_service/mmc_meta_kv_events.{h,cpp}` | Start/Shutdown/PublishCleared/SetPublishActive；`MMC_ENABLE_KV_EVENTS` 仅在此 .cpp |
| 配置 | `kv_event/mmc_kv_event_config.cpp` | ini → `KvEventConfig`；`backend_id` 自动解析 |
| 发布 | `kv_event/mmc_kv_event_publisher.{h,cpp}` | 队列、worker、batch、stats |
| 线格式 | `kv_event/mmc_kv_event_codec.cpp` + `mmc_kv_event.h` `EmitEventMapFields` | msgpack map size 与字段一致 |
| 传输 | `kv_event/mmc_kv_event_zmq_transport.cpp` | 3 帧 PUB |
| 埋点 | `meta_service/mmc_meta_manager.cpp` | `EmitStored` / `EmitRemovedBlobs`；`IKvEventSink*` |
| 生命周期 | `meta_service/mmc_meta_service.cpp` | `kvEvents_.Start` → `PublishClearedEvent`；Stop 顺序见 Phase 3 |
| HA | `meta_service/mmc_meta_service_process.cpp` | leader 切换 `SetPublishActive` + follower→leader 补发 cleared |
| 运维 | `meta_service/mmc_rest_api_facade.cpp` | `/metrics`、`/kv_events/status` |

### 16.2 启动 / 发布 checklist

1. 二进制带 `MMC_ENABLE_KV_EVENTS=ON` 编译（否则 `/kv_events/status` 恒 `enabled=false`）。
2. `ock.mmc.kv_events.enable=true`，`endpoint` 非空且 bind 成功。
3. `backend_id` 非空（配置或 auto-resolve）；否则 `MakeZmqPubTransport` 返回 null → 日志 `enabled=0`。
4. 非 HA：`SetActive(true)` 于 Start；HA：仅 leader `active`。
5. 冷启动 cleared：`MmcMetaService::Start` 末尾 `PublishClearedEvent()`（HA follower 时为 no-op，leader 切换时 process 补发）。

### 16.3 日志与指标

```bash
grep -i kv_events /tmp/memcache_hybrid/logs/mmc-meta.log | tail -30
curl -s --noproxy '*' http://127.0.0.1:8000/kv_events/status | python3 -m json.tool
curl -s --noproxy '*' http://127.0.0.1:8000/metrics | grep memcache_kv_events
```

| 日志 / 指标 | 含义 |
|-------------|------|
| `kv_events publisher bound on ...` | ZMQ bind 成功 |
| `backend_id auto-resolved to "..."` | 未配 backend_id，走 env/IP/hostname |
| `publisher created, enabled=1` | transport 就绪，可发布 |
| `enabled=0` | transport 为 null（endpoint/backend/bind 失败） |
| `skipped_unparsed_keys` 增加 | object_key 末段非 hex（见 4.3） |
| `dropped_events` 增加 | stored 队列满被丢弃 |

联调步骤与故障排查详见 [memcache_kv_events_e2e_guide.md](./memcache_kv_events_e2e_guide.md)。

## 参考

- Mooncake RFC #1527（KV event publisher 标准化）：https://github.com/kvcache-ai/Mooncake/issues/1527
- Mooncake PR #2214（存储侧 ZMQ publisher 参考实现）：https://github.com/kvcache-ai/Mooncake/pull/2214
- Mooncake RFC #1408（KV Event Integration / Scheme 1 vs 2）：https://github.com/kvcache-ai/Mooncake/issues/1408
- vLLM Mooncake Store Connector RFC #38474：https://github.com/vllm-project/vllm/issues/38474
- vLLM KV events 实现：`vllm/distributed/kv_events.py`、`vllm/v1/core/sched/scheduler.py`、`vllm/v1/core/kv_cache_utils.py`
- vLLM connector 基类与样例：`vllm/distributed/kv_transfer/kv_connector/v1/base.py`、`.../mooncake/store/`、`.../lmcache_connector.py`

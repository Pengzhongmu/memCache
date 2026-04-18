# MemCache REST 接口对齐与扩展开发说明

## 1. 目的

本文档用于给开发人员和测试人员冻结本次 REST 接口工作的需求、边界、开发顺序和验收方式。

本次工作分两阶段：

1. **第一阶段：按已确认范围，对齐 Mooncake 现有 REST 接口。**
2. **第二阶段：在第一阶段基础上，补齐 MemCache 自己的管理与观测能力。**

本次工作面向初级开发人员，因此本文档不仅给出“要做什么”，还给出：

- 当前项目现状
- 哪些接口必须改、哪些必须新增
- 哪些接口当前缺少底层能力
- 哪些字段已经冻结到可编码程度
- 哪些问题必须放到“待讨论点”

Mooncake 对标事实统一以 `@Mooncake_vLLM_LMCache_Store_REST接口源码核对报告.md` 为准；本文档如果因为单端口实现、字段语义降级或阶段拆分而与 Mooncake 当前源码不一致，必须逐项显式标注偏离点。

---

## 2. 已冻结决策

以下决策已经冻结，开发和测试都必须按此执行，不再在开发过程中临时变更：

### 2.1 兼容级别

第一阶段采用：

> **接口级兼容**

即：

- 优先对齐接口路径、方法、调用参数、主要输出形态和主要状态码
- 当当前项目底层能力不足以完整复现 Mooncake 字段语义时，允许先做**字段语义降级映射**
- **不要求**完全复制 Mooncake 的双服务面、双端口部署方式
- 遇到当前项目架构与 Mooncake 冲突时，必须在本文档和正式 REST 文档里显式写出偏离点

### 2.2 单端口实现

本项目第一阶段**仍然只保留一个 HTTP 端口**。

- 统一监听配置来自 `ock.mmc.meta_service.metrics_url`
- 默认值是 `http://127.0.0.1:8000`
- 不拆分 Metadata HTTP 端口和 Admin HTTP 端口

### 2.3 `GET /health` 统一返回 JSON

虽然 Mooncake 中 Metadata `/health` 是纯文本 `OK`，Admin `/health` 是 JSON，
但在本项目单端口方案下，冲突路径统一按以下规则冻结：

> **物理上只保留一个 `GET /health`，返回 JSON。**

因此：

- Mooncake Metadata `/health` 只保留在对标清单中，不再单独落地为纯文本接口
- Metadata 健康状态纳入统一 JSON `/health` 的 `service_ready` 语义中

### 2.4 仍按 Mooncake 两组接口组织文档

虽然物理实现只有一个端口，但文档仍按 Mooncake 的两组接口组织：

1. **Metadata HTTP 接口组**
2. **Master Admin HTTP 接口组**

这样做的目的不是拆两个 server，而是：

- 保留 Mooncake 对标关系
- 让测试人员知道每个接口原本属于哪一类
- 明确哪些偏离是因为本项目选择了单端口

### 2.5 启动与验收统一使用 `mmc_meta_service`

本次文档、开发和验收统一按 **`mmc_meta_service` 进程** 路径执行。

必须明确：

- **允许**用于验收的启动路径：`mmc_meta_service` / `MmcMetaServiceProcess`
- **不允许**用于 REST 验收的启动路径：`mmcs_meta_service_start()`

原因：`mmcs_meta_service_start()` 只启动 `MmcMetaService`，**不会启动 HTTP server**。

---

## 3. 当前项目事实基线（已按代码核对）

本节不是建议，是当前项目现状。开发人员必须先按这个现状理解，再改文档和代码。

### 3.1 Meta 服务启动入口

当前与本次工作相关的主要代码入口：

- 进程入口：`src/memcache/csrc/daemon/mmc_daemon.cpp`
- 进程流程：`src/memcache/csrc/meta_service/mmc_meta_service_process.cpp`
- Meta 服务：`src/memcache/csrc/meta_service/mmc_meta_service.cpp`
- HTTP 服务：`src/memcache/csrc/meta_service/mmc_http_server.cpp`

构建目标名：

- `mmc_meta_service`

对应 CMake 文件：

- `src/memcache/csrc/daemon/CMakeLists.txt`

### 3.2 当前 HTTP 服务是单 server、单端口

当前代码里只有一个 HTTP server：

- `MmcHttpServer`

监听配置：

- 结构体字段：`config.httpURL`
- 配置项：`ock.mmc.meta_service.metrics_url`
- 默认值：`http://127.0.0.1:8000`

当前代码没有第二个 Admin HTTP server，也没有第二个 Metadata HTTP server。

### 3.3 当前已经存在的 HTTP 路由

当前 `MmcHttpServer` 已注册的接口只有：

- `GET /health`
- `GET /get_all_keys`
- `GET /query_key`
- `GET /get_all_segments`
- `GET /metrics`
- `GET /metrics/summary`
- `GET /metrics/ptracer`

### 3.4 当前已经存在的底层可复用能力

虽然很多 Mooncake 路由还没有 REST 包装，但当前代码里已经有一些可复用能力：

- Config store 已启动：可用于 `/metadata` 包装
- Batch query RPC 已存在：可用于 `/batch_query_keys` 包装
- Segment 容量信息已存在：可用于 `/query_segment` 包装
- HA leader election 内部状态已存在：可用于 `/role` / `/ha_status` / `/leader` 包装
- Ptracer 已存在：可用于第二阶段部分时延指标实现

### 3.5 当前已经确认缺少的底层能力

以下能力当前代码里**没有现成完整实现**：

- drain job 子系统
- drain job 查询 / 取消
- Mooncake 风格的 segment 生命周期状态机
- prefix sharing 命中率数据源
- swap 带宽数据源
- query_key 所需的真实 `buffer_address_` / `transport_endpoint_`
- `view_version` 数据源

---

## 4. Mooncake vs MemCache 架构对比图

```text
Mooncake（源码调研结论）
┌───────────────────────────────┐
│ mooncake_master              │
│  ├─ Metadata HTTP : 8080     │ -> /metadata, /health(text)
│  ├─ Admin HTTP    : 9003     │ -> /metrics, /health(json), /leader ...
│  └─ RPC           : 50051    │
└───────────────────────────────┘

MemCache（本次冻结方案）
┌───────────────────────────────┐
│ mmc_meta_service             │
│  ├─ Unified HTTP : 8000      │ -> /metadata, /metrics, /health(json), ...
│  ├─ Meta RPC     : 5000      │
│  └─ Config store : 6000      │
└───────────────────────────────┘

说明：
1. 文档仍按 Metadata / Admin 两组接口组织
2. 物理上只保留一个 HTTP 端口
3. 同路径冲突按单端口规则统一处理，当前唯一冻结冲突点是 GET /health
```

---

## 5. 强制规则

### 5.1 先文档，后开发

必须先完善 `@doc/memcache_restful_api.md`，评审通过后才允许开始编码。

### 5.2 先做“现状差异表”和“能力映射/差距清单”

开发人员不允许上来直接改代码。

必须先把：

1. 现状差异表
2. 第一阶段能力映射/差距清单
3. 第二阶段数据来源表
4. 统计口径定义

写入文档并冻结。

### 5.3 同路径同方法但不兼容时，必须修改现有接口

如果当前项目已经存在与 Mooncake **相同的方法和路径**，但调用方式、状态码、输出格式或返回内容不兼容，那么必须直接修改现有接口。

不允许新增一个近似接口绕过兼容要求。

### 5.4 当前没有完全相同接口时，必须先判断底层能力是否存在

对于当前项目没有的 REST 接口，必须先分三类：

- **A 类**：当前已有同路径接口，但返回不兼容，直接修改
- **B 类**：当前无该 REST，但已有底层能力，可新增包装
- **C 类**：当前无该 REST，且底层能力也不完整，先列入待讨论，不允许初级开发直接写壳子接口冒充完成

### 5.5 第二阶段允许正式并行开发，但不允许伪造真实统计

第二阶段允许正式并行开发，但必须遵守以下规则：

1. 已有真实数据源的接口，按本文档冻结口径直接实现
2. 尚无真实数据源的接口，允许先落最终响应结构，但必须返回 **0 值结构**
3. 对于上述 0 值结构，必须额外返回：
   - `data_source_ready=false`
   - `degraded=true`
4. 在真实数据源、埋点位置或聚合规则补齐前，不允许把这些 0 值结果描述成真实统计结果

### 5.6 第一阶段对标范围只以 Mooncake 调研报告冻结范围为准

第一阶段只对齐以下两组接口：

1. Metadata HTTP 接口组
2. Master Admin HTTP 接口组

按最新 `@Mooncake_vLLM_LMCache_Store_REST接口源码核对报告.md` 结论，`/api/v1/drain_jobs`、`/api/v1/drain_jobs/query`、`/api/v1/drain_jobs/cancel`、`/api/v1/segments/status` 都属于 Master Admin HTTP 接口组；即使本项目当前缺少完整子系统，也不得从第一阶段对标清单中删除，只能在 A/B/C 分类里显式标注阻塞原因。

不扩写 Mooncake 调研报告之外的外部 Proxy / vLLM / LMCache 自身接口。

补充规则：

- 本轮只修正文档中的 **Mooncake 源码精度问题**
- **不因为全仓补搜结果而扩大第一阶段对标接口清单**

### 5.7 REST 验收必须直接启动 `mmc_meta_service`

验收时必须直接启动 `mmc_meta_service`，再验证接口。

不允许：

- 只用单元测试替代 REST 验收
- 只用 `mmcs_meta_service_start()` 替代进程启动
- 不起服务就宣称接口通过

---

## 全量 REST 接口总表（不区分阶段）

本表汇总**本文档范围内**所有目标 REST 接口和当前项目已有但与本次工作直接相关的 REST 接口，统一回答 4 个问题：接口是什么、功能是什么、当前项目能否实现、数据从哪里来。

| 接口 | 功能 | 当前项目是否可实现 | 数据来源步骤 |
|---|---|---|---|
| `GET /metadata?key=...` | 按 key 读取一条元数据，返回原始 value | 可实现（需新增 REST 包装 + HTTP 层接线） | **前置条件**：当前 `MmcHttpServer` 构造函数只接收 `MmcMetaManagerPtr`，不接收 `ConfigStore`；需先向 HTTP 层注入/暴露 `StorePtr`<br>1) `MmcMetaService::Start()` 通过 `StoreFactory::CreateStoreByUrl(configStoreURL, true)` 创建 `confStore_`<br>2) HTTP 层解析 query `key`<br>3) 调用 `ConfigStore::Get(key, value, 0)` 非阻塞读取字符串值；`NOT_EXIST` 映射为 HTTP `404`<br>4) 原样返回 value |
| `PUT /metadata?key=...` | 按 key 写入或覆盖一条元数据 | 可实现（需新增 REST 包装 + HTTP 层接线） | **前置条件**：同 `GET /metadata`，需先向 HTTP 层注入/暴露 `StorePtr`<br>1) 复用 `MmcMetaService` 中已创建的 `confStore_`<br>2) 解析 query `key` 和原始 body<br>3) 若 key 包含 `rpc_meta`，先调用 `ConfigStore::Get(key, value, 0)` 探测是否已存在；`Get` 返回 `NOT_EXIST` 时继续写入，其他异常按服务端错误处理<br>4) 其他场景调用 `ConfigStore::Set(key, body)` 写入并返回结果 |
| `DELETE /metadata?key=...` | 按 key 删除一条元数据 | 可实现（需新增 REST 包装 + HTTP 层接线） | **前置条件**：同 `GET /metadata`，需先向 HTTP 层注入/暴露 `StorePtr`<br>1) 复用 `MmcMetaService` 中的 `confStore_`<br>2) 解析 query `key`<br>3) 调用 `ConfigStore::Remove(key)` 删除配置项；`Remove` 返回 `NOT_EXIST` 映射为 HTTP `404`，`SUCCESS` 映射为 `200`，其他错误映射为 `500`<br>4) 按删除结果返回纯文本响应 |
| `GET /health` | 统一健康检查接口，兼容 Metadata/Admin 健康语义，返回 JSON | 已实现（需改造现有 `/health` + 状态接线） | **前置条件**：当前 `MmcHttpServer` 只持有 `MmcMetaManagerPtr`，不持有进程/HA/config 状态引用；需先为 `MmcMetaServiceProcess`/`leaderElection_` 增加只读 getter，并将 config/HA 状态注入 `MmcHttpServer`<br>1) 当前 `/health` 路由来自 `MmcHttpServer::RegisterHealthCheckEndpoint()`，现状只返回静态 `OK\n`<br>2) 统一 JSON 需补充 `MmcMetaServiceProcess::MainForPython()` 中 `MmcMetaService::Start()` 的启动结果<br>3) 再补充 `StartHttpServer()` / `MmcHttpServer::Start()` 的监听结果；**注意**：当前 `Start()` 在 `sleep(100ms)` 后直接设 `running_=true` 返回 `true`，不检查 `listen()` 是否真正成功，`service_ready` 需要额外机制保证可靠性<br>4) 若开启 HA，再叠加 `config_.haEnable + leaderElection_` 状态组装 JSON |
| `GET /metrics` | 输出完整 Prometheus 指标 | 已实现（需补对齐输出头） | 1) `/metrics` 路由调用 `MmcMetaMetricManager::GetPrometheusSummary()`<br>2) `GetPrometheusSummary()` 从 Prometheus `registry.Collect()` 收集指标<br>3) 通过 `prometheus::TextSerializer` 序列化为文本<br>4) 直接返回 Prometheus exposition<br>**注意**：`memcache_evict_operations_total` 和 `memcache_stored_keys` 当前已注册但无真实写入路径；`MmcMetaManager::Alloc/Get/Remove` 只更新 `alloc/get/remove` 计数器 |
| `GET /metrics/summary` | 输出单行人可读指标摘要 | 已实现（需改造现有接口 + 状态接线） | **前置条件**：同 `/health`，需将 config/HA 状态注入 `MmcHttpServer`<br>1) 当前 `/metrics/summary` 路由调用 `MmcMetaMetricManager::GetInstance().GetSummary()`<br>2) `GetSummary()` 直接读取 `alloc/remove/get` 计数器拼装文本<br>3) 若按第一阶段目标格式输出，再补充 `config_.haEnable`、`leaderElection_` 和 `discoveryURL` 信息<br>4) 最终统一组装单行摘要返回<br>**注意**：`evict_operations` 和 `stored_keys` 当前无真实写入路径 |
| `GET /metrics/ptracer` | 导出现有 metaservice ptracer 打点数据（**MemCache 专属扩展，非 Mooncake 对标接口**） | 已实现 | 1) `MmcMetaServiceProcess::MainForPython()` 启动时调用 `ptracer_init()` 初始化 tracer<br>2) `/metrics/ptracer` 路由调用 `ptracer_get_all_tp_string()` 获取全量 tracepoint 聚合字符串<br>3) 直接返回 ptracer 文本<br>**注意**：若 `ENABLE_PTRACER` 关闭或 `ptracer_init()` 失败，返回内容可能为空串 |
| `GET /role` | 返回当前角色 | 可实现（需补最小状态导出 + HTTP 层接线） | **前置条件**：`isLeader_` 是 `MmcMetaServiceLeaderElection` 的 private 成员，当前无只读 getter；`MmcHttpServer` 不持有 config/HA 状态引用<br>1) `MmcMetaServiceProcess::MainForPython()` 在 `haEnable=true` 时创建并启动 `leaderElection_`<br>2) `MmcMetaServiceLeaderElection` 在 `ElectionLoop/CheckLeaderStatus/RenewLoop` 中维护 `isLeader_`<br>3) 需先为 `leaderElection_` 增加只读 getter，并将 config/HA 状态注入 `MmcHttpServer`<br>4) 再按 `haEnable + isLeader_` 映射为 `leader/standby`；**注意**：`haEnable=false -> leader` 是 MemCache 本地简化规则，非 Mooncake 源码证明的事实 |
| `GET /ha_status` | 返回当前高可用运行状态 | 可实现（需补最小状态导出 + HTTP 层接线） | **前置条件**：同 `/role`，需为 `leaderElection_` 增加只读 getter，并将 config/HA 状态注入 `MmcHttpServer`；`service_ready` 不是现有运行时数据源，需额外机制<br>1) 复用 `MmcMetaServiceProcess` 的 `config_.haEnable` 和 `leaderElection_` 生命周期状态<br>2) 从 `MmcMetaServiceLeaderElection::isLeader_` 读取当前 leader/backup 结果<br>3) 再结合 `MmcMetaService::Start()` 和 `StartHttpServer()` 的就绪态<br>4) 映射为 `starting/serving/standby` |
| `GET /leader` | 返回当前 leader 是否可确认及可选地址 | 部分可实现（仅最小语义 + 需 HTTP 层接线） | **前置条件**：同 `/role`，需为 `leaderElection_` 增加只读 getter，并将 config/HA 状态注入 `MmcHttpServer`<br>1) 复用 `MmcMetaServiceProcess` 中的 `config_.haEnable` 和 `leaderElection_`<br>2) 读取 `MmcMetaServiceLeaderElection::isLeader_` 作为最小 leader 判定来源<br>3) `leader_address` 近似复用 `config_.discoveryURL` 原始字符串；**注意**：`discoveryURL` 是 meta RPC 地址，不是 HTTP 地址<br>4) 在正式文档里明确标注该字段与 Mooncake 语义偏离 |
| `GET /query_key?key=...` | 查询单个 key 的副本信息，按行输出 JSON | 已实现（需改造现有接口输出格式） | 1) 当前 `/query_key` 路由调用 `metaMetaManager_->Query(key, queryInfo)`<br>2) `MmcMetaManager::Query()` 从 `metaContainer_->Get(key, objMeta)` 取元数据对象<br>3) 读取 blob desc 填充 `MemObjQueryInfo` 的 `size/prot/numBlobs/valid/blobRanks/blobTypes`<br>4) 当前 `toJson(key).dump(4)` 返回整块 JSON 对象；第一阶段需重写 HTTP handler，改为每行一个 JSON 的行式输出，字段映射为 `size/rank/medium/valid` |
| `GET /batch_query_keys?keys=...` | 批量查询多个 key 的副本信息 | 可实现（需新增 REST 包装） | 1) 解析 `keys` 为 key 列表<br>2) 复用内部批量查询链路：`mmc_meta_net_server.cpp::HandleBatchQuery()` → `MmcMetaMgrProxy::BatchQuery()`<br>3) `BatchQuery()` 对每个 key 复用 `MmcMetaManager::Query()`，必要时再走 `ubsIoProxy_->BatchGetLength()` 补长度<br>4) HTTP 层复用 `/query_key` 的字段映射组织批量 JSON |
| `GET /get_all_keys` | 列出全部对象 key | 已实现（需补错误口径） | 1) 当前 `/get_all_keys` 路由调用 `metaMetaManager_->GetAllKeys(keys)`<br>2) `MmcMetaManager::GetAllKeys()` 继续调用 `metaContainer_->GetAllKeys(keys)`<br>3) HTTP 层按行拼接 key 并返回纯文本 |
| `GET /get_all_segments` | 列出全部 segment | 已实现（需改造现有接口输出格式） | 1) 当前 `/get_all_segments` 路由调用 `metaMetaManager_->GetAllSegmentInfo()`<br>2) `MmcMetaManager::GetAllSegmentInfo()` 直接转发到 `MmcGlobalAllocator::GetAllSegmentInfo()`<br>3) `MmcGlobalAllocator` 遍历所有 allocator 并调用 `MmcBlobAllocator::GetInfo()` 得到 `rank/medium/capacity/allocatedSize`<br>4) 当前 handler 返回 `result.dump(4UL)` 即整块 JSON 数组；第一阶段需重写为逐行输出 `segment_id` 文本 |
| `GET /query_segment?segment=...` | 查询某个 segment 的已用容量和总容量 | 部分可实现（需新增聚合逻辑） | 1) 当前代码没有单独 `/query_segment` 实现，最近邻数据源是 `MmcMetaManager::GetAllSegmentInfo()`<br>2) 由 `MmcGlobalAllocator::GetAllSegmentInfo()` 枚举全部 allocator 的 `GetInfo()` 结果<br>3) 按 `segment_id -> rank/medium` 规则匹配目标 segment<br>4) 用 `capacity` 和 `allocatedSize` 计算并输出 `Used/Capacity(bytes)` |
| `POST /api/v1/drain_jobs` | 创建 drain job，把指定 segment 上的数据迁移到目标 segment | 当前不可实现（Mooncake 已确认接口；本项目缺子系统） | 1) Mooncake 源码已确认请求体包含 `segments`、`target_segments`、`max_concurrency`，成功返回 `job_id/status/error_code/error_message`<br>2) 当前源码没有 drain job registry / scheduler / 状态存储<br>3) 最近邻能力只有 `MmcMetaManager::CopyBlob/MoveBlob/ReplicateBlob` 这类迁移原语<br>4) 需先补 job 创建、持久化、并发调度和状态回写后才能落 REST |
| `GET /api/v1/drain_jobs/query?job_id=...` | 查询 drain job 状态和统计信息 | 当前不可实现（Mooncake 已确认接口；本项目缺子系统） | 1) Mooncake 源码已确认 `job_id` 必填且需为合法 UUID，成功返回 `type/status/timestamps/segments/migrated_bytes/error_code/error_message` 等字段<br>2) 当前源码没有 job registry 和 job status 数据结构<br>3) 也没有按 `job_id` 查询任务状态的内部接口<br>4) 需先补齐任务状态存储和查询 API，再提供 REST 包装 |
| `POST /api/v1/drain_jobs/cancel?job_id=...` | 取消 drain job | 当前不可实现（Mooncake 已确认接口；本项目缺子系统） | 1) Mooncake 源码已确认 `job_id` 必填且需为合法 UUID，成功返回 `job_id/status/error_code/error_message`<br>2) 当前源码没有可取消的 drain task runtime<br>3) 最近邻只有 blob copy/move/replicate 原语，没有任务级取消控制面<br>4) 需先补齐 job registry、cancel 标记和执行器协同逻辑 |
| `GET /api/v1/segments/status?segment=...` | 查询某个 segment 当前状态 | 部分可实现（仅“存在返回 OK；不存在返回 404”） | 1) Mooncake 源码已确认 `segment` 必填，成功体包含 `success/segment/status/status_name/error_code/error_message`，缺失参数为 `400`、不存在或未挂载为 `404`<br>2) 当前源码没有 segment 生命周期状态机，最近邻来源是 `MmcMetaManager::GetAllSegmentInfo()`<br>3) 先按 `segment_id` 枚举和匹配现有 segment 条目<br>4) 第一阶段仅对已存在 segment 返回 `OK`；不存在改走 `404`，`DRAINING/DRAINED/UNMOUNTING` 预留后续扩展 |
| `GET /api/v1/capacity/block_usage` | 输出 GPU/CPU Block 占用率 | 可实现（需新增 REST 聚合） | 1) 调用 `MmcGlobalAllocator::GetUsedInfo(totalSize, usedSize)` 汇总各 medium 的 total/used bytes<br>2) `GetUsedInfo()` 内部逐个读取 `MmcBlobAllocator::GetUsageInfo()` 的 `capacity_ / allocatedSize_`<br>3) 按 `MmcBlobAllocator::AllocSizeAlignUp()` 的 4096 字节规则把 bytes 换算成 blocks<br>4) 分别聚合 `MEDIA_HBM -> gpu`、`MEDIA_DRAM -> cpu` |
| `GET /api/v1/capacity/pool_remaining` | 输出池化剩余容量 | 可实现（需新增 REST 聚合） | 1) 调用 `MmcMetaManager::GetAllSegmentInfo()` 获取全部 allocator 的 JSON 信息<br>2) 这些信息来自 `MmcGlobalAllocator::GetAllSegmentInfo()` 对 `MmcBlobAllocator::GetInfo()` 的汇总<br>3) 从每条记录读取 `rank/medium/capacity/allocatedSize`<br>4) 计算 `remaining_bytes = capacity - allocatedSize`、`remaining_ratio = remaining_bytes / capacity`，再映射为 `pool_name` |
| `GET /api/v1/capacity/summary` | 输出容量摘要 | 可实现（需聚合前两项） | 1) 先按 `MmcGlobalAllocator::GetUsedInfo()` 生成 `block_usage` 所需统计<br>2) 再按 `MmcMetaManager::GetAllSegmentInfo()` 生成 `pool_remaining` 所需统计<br>3) 最后在 HTTP 层聚合为统一 capacity summary 结构 |
| `GET /api/v1/efficiency/prefix_sharing` | 输出前缀共享命中率 | 仅可降级实现（无真实数据源） | 1) 当前源码没有 prefix sharing 事件、计数器或聚合器<br>2) 最近邻只有 `MmcMetaMetricManager` 和 `ptracer`，都不提供该统计<br>3) 需先在命中路径新增 `prefix_hits/total_requests` 埋点和 collector<br>4) 在数据源未接入前按降级策略返回 0 值结构 |
| `GET /api/v1/efficiency/internal_fragmentation` | 输出内部碎片率统计 | 部分可实现（缺 `payload_bytes` 数据源） | 1) 现有 `allocated_bytes` 可由 `MmcBlobAllocator::allocatedSize_` 经 `GetUsageInfo()/GetAllSegmentInfo()` 汇总得到<br>2) 当前缺少活动对象 `payload_bytes` 总和的代码来源<br>3) 需新增 payload 统计后再计算 `fragmentation_bytes/fragmentation_ratio`<br>4) 未补齐前按降级策略返回 0 值结构 |
| `GET /api/v1/efficiency/summary` | 输出效能摘要 | 仅可降级实现（依赖前置缺口） | 1) 汇总 `prefix_sharing` 和 `internal_fragmentation` 两个子项<br>2) 当前只有 `allocatedSize_` 部分可复用，prefix 数据源仍为空<br>3) 任一子项未就绪时保持 summary 结构不变并返回降级标志 |
| `GET /api/v1/analysis/alloc_free_latency` | 输出 Allocate/Free 耗时统计 | 仅可降级实现（无专用指标） | 1) 当前没有专用 alloc/free latency 指标<br>2) 最近邻调用链是 `MmcMetaManager::Alloc()` / `MmcBlobAllocator::Alloc()` 和 `MmcBlobAllocator::Release()`<br>3) 需在这些路径或其上层包装增加耗时采样与窗口聚合<br>4) 未补齐前按降级策略返回 0 值结构 |
| `GET /api/v1/analysis/swap_bandwidth` | 输出 Swap 带宽占用 | 仅可降级实现（无明确数据源） | 1) 当前没有 swap bandwidth 专用统计<br>2) 最近邻代码路径是 `MmcMetaManager::CopyBlob/MoveBlob/ReplicateBlob` 以及 `ubsIoProxy` 相关 I/O 路径<br>3) 需先冻结 swap 边界，再在这些路径统计字节数与方向<br>4) 未接入前按降级策略返回 0 值结构 |
| `GET /api/v1/analysis/transfer_latency` | 输出传输延迟统计 | 部分可实现（需基于 ptracer 聚合） | 1) `MmcMetaServiceProcess::MainForPython()` 已调用 `ptracer_init()` 初始化 trace 系统<br>2) 现有 `/metrics/ptracer` 可导出 `mmc_ptracer.h` 中各类 `TP_MMC_*` 样本聚合文本<br>3) 需把 `TP_MMC_META_* / TP_MMC_LOCAL_* / TP_SMEM_BM_* / TP_MMC_CLIENT_*` 等样本统一归类为 transfer latency<br>4) 再计算 `avg/p50/p95/p99/max` 输出 |
| `GET /api/v1/analysis/summary` | 输出分析摘要 | 仅可降级实现（依赖前置缺口） | 1) 聚合 `alloc_free_latency`、`swap_bandwidth`、`transfer_latency` 三类分析子项<br>2) 当前只有 ptracer 可作为 transfer 近邻来源，其余两项仍需新增采样<br>3) 任一子项未就绪时保持 summary 结构并返回降级标志 |
| `GET /api/v1/observability/summary` | 统一输出容量、效能、分析三类摘要 | 部分可实现（容量可真、其余可降级） | 1) 聚合 `capacity/summary`、`efficiency/summary`、`analysis/summary` 三个子域结果<br>2) 容量侧可直接复用 `GetUsedInfo()/GetAllSegmentInfo()`，效能和分析侧部分依赖新埋点<br>3) 对未就绪子域保留结构并透传 `data_source_ready/degraded` 状态 |

---

## 6. 第一阶段：现状差异表

### 6.1 当前接口现状与处理结论

| Mooncake 接口组 | 方法 | 路径 | 本项目现状 | 当前行为 | 处理分类 | 处理结论 |
|---|---|---|---|---|---|---|
| Metadata | GET | `/metadata?key=...` | 不存在 | 无 REST 包装；底层已有 config store | B | 新增 REST 包装 |
| Metadata | PUT | `/metadata?key=...` | 不存在 | 同上 | B | 新增 REST 包装 |
| Metadata | DELETE | `/metadata?key=...` | 不存在 | 同上 | B | 新增 REST 包装 |
| Metadata | GET | `/health` | 已存在冲突路径 | 当前返回纯文本 `OK\n` | A | 与 Admin `/health` 合并，统一改成 JSON |
| Admin | GET | `/metrics` | 已存在 | 返回 Prometheus 文本，但 header 仍是普通 `text/plain` | A | 修改 header 与指标集合说明 |
| Admin | GET | `/metrics/summary` | 已存在 | 当前为多行文本，只有 alloc/remove/get 三项 | A | 改成单行固定格式 |
| Admin | GET | `/health` | 已存在 | 当前返回纯文本 `OK\n` | A | 改成统一 JSON 健康接口 |
| Admin | GET | `/role` | 不存在 | 底层有 `haEnable` 和 `isLeader_` 状态 | B | 新增 REST 包装 |
| Admin | GET | `/ha_status` | 不存在 | 底层有 `haEnable` 和 `isLeader_` 状态 | B | 新增 REST 包装 |
| Admin | GET | `/leader` | 不存在 | 底层可知“自己是否 leader”，但缺少远端 leader 地址源 | B | 新增 REST，先按本项目最小可用语义实现 |
| Admin | GET | `/query_key?key=...` | 已存在 | 当前返回整块 JSON：`key/size/prot/numBlobs/blobs[{rank,medium}]` | A | 改成文本行式输出；字段细节见第 8 节 |
| Admin | GET | `/batch_query_keys?keys=...` | 不存在 | 内部已有 batch query RPC | B | 新增 REST 包装 |
| Admin | GET | `/get_all_keys` | 已存在 | 当前已是逐行文本 | A | 基本保留，补充错误口径 |
| Admin | GET | `/get_all_segments` | 已存在 | 当前返回 JSON 数组，元素是 `rank/medium/bmAddr/capacity/allocatedSize` | A | 改成逐行文本 segment_id |
| Admin | GET | `/query_segment?segment=...` | 不存在 | 底层已有 segment 容量信息 | B | 新增 REST 包装 |
| Admin | POST | `/api/v1/drain_jobs` | 不存在 | Mooncake 已确认存在；当前项目无 drain job 子系统 | C | 保留目标接口契约，列为阻塞项；专项设计评审前不编码 |
| Admin | GET | `/api/v1/drain_jobs/query?job_id=...` | 不存在 | Mooncake 已确认存在；当前项目无 drain job 子系统 | C | 保留目标接口契约，列为阻塞项；专项设计评审前不编码 |
| Admin | POST | `/api/v1/drain_jobs/cancel?job_id=...` | 不存在 | Mooncake 已确认存在；当前项目无 drain job 子系统 | C | 保留目标接口契约，列为阻塞项；专项设计评审前不编码 |
| Admin | GET | `/api/v1/segments/status?segment=...` | 不存在 | 当前无 Mooncake 式 segment 状态机，但可判断 segment 是否存在 | B | 新增 REST，先支持“存在返回 `OK`；不存在返回 `404`” |

### 6.2 本轮第一阶段建议交付边界

为了让初级开发可以落地，第一阶段交付边界按 A/B/C 分类冻结如下：

- **A 类：必须在本轮完成**
  - `/health`
  - `/metrics`
  - `/metrics/summary`
  - `/query_key`
  - `/get_all_keys`
  - `/get_all_segments`
- **B 类：本轮完成，但允许先补最小底层导出能力**
  - `/metadata` GET/PUT/DELETE
  - `/role`
  - `/ha_status`
  - `/leader`
  - `/batch_query_keys`
  - `/query_segment`
  - `/api/v1/segments/status`
- **C 类：Mooncake 已确认存在，但当前无底层子系统；本轮只冻结目标接口契约和阻塞原因，不允许初级开发直接进入编码**
  - `/api/v1/drain_jobs`
  - `/api/v1/drain_jobs/query`
  - `/api/v1/drain_jobs/cancel`

补充规则：C 类接口虽然本轮不进入初级开发编码，但仍属于第一阶段对标范围；正式 REST 文档必须保留其目标方法、路径、请求/响应契约和当前阻塞原因。

---

## 7. 第一阶段：能力映射/差距清单

本节用于说明“为什么某些接口可以直接做，为什么某些接口会卡住”。

| 接口 | 现有底层能力 | 当前代码依据 | 差距 | 处理方式 |
|---|---|---|---|---|
| `/metadata` | 有 | `MmcMetaService` 已启动 `confStore_` | 缺少 HTTP 包装；缺少 **`key contains rpc_meta`** 的重复写保护；**当前 `MmcHttpServer` 不持有 `confStore_`，需先注入** | 直接新增 REST 包装，并补充与 Mooncake 一致的 `rpc_meta` 子串重复写检查；同时需向 `MmcHttpServer` 注入 `StorePtr` |
| `/role` | 有一半 | `MmcMetaServiceLeaderElection` 内部有 `isLeader_` | 缺少外部 getter / 状态汇总；**`MmcHttpServer` 不持有 config/HA 状态** | 给 leader election 或 process 增加只读 getter，并将 config/HA 状态注入 `MmcHttpServer`；`haEnable=false -> leader` 是 MemCache 本地简化规则 |
| `/ha_status` | 有一半 | 有 `haEnable` + `isLeader_` | 没有 Mooncake 那种完整状态机；**`service_ready` 不是现有运行时数据源**；**`MmcHttpServer` 不持有 config/HA 状态** | 第一阶段使用 Mooncake 状态命名，但实际只输出 `starting/serving/standby` 三种映射结果；需额外机制保证 `service_ready` 可靠性 |
| `/leader` | 有一半 | 能判断“自己是不是 leader” | 缺少远端 leader 地址、缺少 `view_version` | 本期先支持 `present + discoveryURL` 的最小语义，并在文档中显式标注偏离 |
| `/query_key` | 有一半 | 只能拿到 `size/prot/numBlobs/valid/blobRanks/blobTypes` | 缺少真实 `buffer_address_` / `transport_endpoint_`；**当前 handler 返回整块 JSON，需重写为行式输出** | 本期只能冻结文本行式输出，字段映射见第 8 节；真实字段留待讨论 |
| `/batch_query_keys` | 有 | 内部已有 BatchQuery RPC | 输出字段依赖 `/query_key` 方案 | 与 `/query_key` 一起改 |
| `/get_all_segments` | 有 | 当前可得 `rank/medium/bmAddr/capacity/allocatedSize` | 没有 Mooncake 风格 segment 名字；**当前 handler 返回整块 JSON 数组，需重写为逐行 `segment_id` 文本** | 架构冻结：`rank + medium` 在当前项目中唯一，对外统一定义 `segment_id` 规则 |
| `/query_segment` | 有 | 同上 | 依赖 `segment_id` 规则 | 按统一 `segment_id` 查询 |
| `/api/v1/segments/status` | 有一半 | 可判断 segment 是否存在 | 没有 drain/unmount 生命周期状态机 | 本期只支持“已存在 `segment_id` -> `OK`”；不存在或未匹配时返回 `404`，其余状态后续扩展 |
| `/api/v1/drain_jobs*` | 无 | 当前代码无 job registry / drain scheduler / segment migration API | 缺少完整子系统 | 属于 Mooncake 已确认 Admin 接口；最近邻迁移原语为 `CopyBlob/MoveBlob/ReplicateBlob`；本轮只冻结契约和阻塞原因，不进入编码 |

---

## 8. 第一阶段：逐接口兼容规格（已补充本项目现状）

### 8.0 第一阶段公共约束

1. 物理上统一走一个端口：`<host>:<port>`，端口来自 `ock.mmc.meta_service.metrics_url`
2. 文档里仍按 Metadata / Admin 两组接口写，但它们不是两个独立 listener
3. 所有 `curl` 示例中的 `<host>:<port>`，默认可理解为 `127.0.0.1:8000`
4. 发生同路径冲突时，以本节冻结规则为准，不允许开发人员自行发挥
5. 第一阶段优先对齐**调用方式和输出形态**；当字段语义无法完全对齐时，允许降级，但必须显式记录偏离点
6. 第一阶段所有接口中的 `leader_address`，统一使用 **`mmc_meta_service` 当前配置中的 `discoveryURL` 原始字符串**
7. `leader_address` 的格式不做二次转换，直接沿用配置原值，例如：`tcp://127.0.0.1:5000`
8. `/health`、`/leader`、`/metrics/summary` 中如果出现 `leader_address`，必须保持完全一致的字符串表示
9. 第一阶段 `leader_address` 是近似字段，正式 REST 文档必须明确标注它与 Mooncake `leader_address` 语义存在偏离
10. Mooncake 当前源码事实一律以 `@Mooncake_vLLM_LMCache_Store_REST接口源码核对报告.md` 为基线；本节如果因工程化实现做了增强、收敛或降级，必须显式写成“偏离”
11. **HTTP 层接线前置条件**：当前 `MmcHttpServer` 构造函数只接收 `MmcMetaManagerPtr`，不持有 `ConfigStore`、`config_`、`leaderElection_` 等引用。以下接口在开发前必须先解决状态注入问题：
    - `/metadata` GET/PUT/DELETE：需向 `MmcHttpServer` 注入/暴露 `StorePtr`
    - `/health`、`/role`、`/ha_status`、`/leader`、`/metrics/summary`：需为 `MmcMetaServiceProcess`/`leaderElection_` 增加只读 getter，并将 config/HA 状态注入 `MmcHttpServer`
    - `MmcMetaServiceLeaderElection::isLeader_` 当前是 private 成员，无只读 getter，需先补充
12. **`MmcHttpServer::Start()` 可靠性**：当前 `Start()` 在 `sleep(100ms)` 后直接设 `running_=true` 返回 `true`，不检查 `httplib::Server::listen()` 是否真正绑定成功。`/health` 的 `service_ready` 依赖“HTTP server 已进入监听态”，需要额外机制保证可靠性

### 8.1 Metadata HTTP 接口组

#### 8.1.1 `GET /metadata?key=...`

- **本项目现状**：当前无 REST；底层已有 config store
- **用途**：按 key 读取一条元数据
- **Method**：`GET`
- **Path**：`/metadata`
- **参数**：Query 参数 `key`
- **成功状态码**：`200`
- **失败状态码**：`400`、`404`
- **Content-Type**：`application/json`
- **开发要求**：
  - 直接调用 config store 的 `Get`
  - 成功时直接返回存进去的原始 value
  - 不重新组织 JSON 对象
- **调用示例**：`curl "http://<host>:<port>/metadata?key=mooncake/rpc_meta/node01"`
- **成功示例**：
  ```json
  {"ip_or_host_name":"node01","rpc_port":12345}
  ```
- **失败示例**：
  ```text
  metadata not found
  ```

#### 8.1.2 `PUT /metadata?key=...`

- **本项目现状**：当前无 REST；底层已有 config store
- **用途**：写入或覆盖一条元数据
- **Method**：`PUT`
- **Path**：`/metadata`
- **参数**：Query 参数 `key`
- **请求体**：原始 body，按原样保存
- **成功状态码**：`200`
- **失败状态码**：`400`
- **Content-Type**：`text/plain`
- **Mooncake 源码精度说明**：Mooncake C++ Metadata Server 触发重复写保护的条件是：**key 字符串中包含 `rpc_meta`**，不是只匹配某个固定前缀
- **开发要求**：
  - 若 key **包含** `rpc_meta` 且目标 key 已存在，则重复写入必须返回：`400` + `Duplicate rpc_meta key not allowed`
  - 其他 key 仍按通用 KV 语义允许覆盖写
  - 直接调用 config store 的 `Set`
  - 成功返回 `metadata updated`
  - 不在第一阶段自行发明其他业务字段校验
- **调用示例**：`curl -X PUT "http://<host>:<port>/metadata?key=mooncake/rpc_meta/node01" -H "Content-Type: application/json" --data-binary '{"ip_or_host_name":"node01","rpc_port":12345}'`
- **成功示例**：
  ```text
  metadata updated
  ```
- **失败示例**：
  ```text
  Duplicate rpc_meta key not allowed
  ```

#### 8.1.3 `DELETE /metadata?key=...`

- **本项目现状**：当前无 REST；底层已有 config store
- **用途**：删除一条元数据
- **Method**：`DELETE`
- **Path**：`/metadata`
- **参数**：Query 参数 `key`
- **成功状态码**：`200`
- **失败状态码**：`400`、`404`
- **Content-Type**：`text/plain`
- **开发要求**：
  - 直接调用 config store 的 `Remove`
  - 成功返回 `metadata deleted`
- **调用示例**：`curl -X DELETE "http://<host>:<port>/metadata?key=mooncake/rpc_meta/node01"`
- **成功示例**：
  ```text
  metadata deleted
  ```
- **失败示例**：
  ```text
  metadata not found
  ```

#### 8.1.4 `GET /health`

- **本项目现状**：当前已有 `/health`，但返回纯文本 `OK\n`
- **冻结结论**：由于单端口冲突，本项目**不再单独保留 Metadata 纯文本 `/health`**
- **实现方式**：统一复用 Admin `/health` JSON 版本
- **文档要求**：
  - 在 `@doc/memcache_restful_api.md` 中明确写出：Metadata `/health` 已被统一到 Admin `/health`
  - 测试人员按统一 JSON `/health` 验收，不再额外验收纯文本 `OK`

### 8.2 Master Admin HTTP 接口组

#### 8.2.1 `GET /metrics`

- **本项目现状**：已存在
- **当前输出**：Prometheus 文本，现有指标主要来自 `MmcMetaMetricManager`
- **用途**：输出完整 Prometheus 指标
- **Method**：`GET`
- **Path**：`/metrics`
- **成功状态码**：`200`
- **Content-Type**：`text/plain; version=0.0.4`
- **开发要求**：
  - 保留 Prometheus 文本格式
  - 第一阶段至少保证以下现有指标仍可输出：
    - `memcache_alloc_operations_total`
    - `memcache_remove_operations_total`
    - `memcache_get_operations_total`
    - `memcache_evict_operations_total`
    - `memcache_stored_keys`
- **调用示例**：`curl "http://<host>:<port>/metrics"`

#### 8.2.2 `GET /metrics/summary`

- **本项目现状**：已存在，但当前是多行文本
- **用途**：输出单行人可读摘要
- **Method**：`GET`
- **Path**：`/metrics/summary`
- **成功状态码**：`200`
- **Content-Type**：`text/plain; version=0.0.4`
- **Mooncake 源码精度说明**：Mooncake 当前源码返回的一行摘要形态是 `role=..., state=..., service_ready=..., master={...}, ha={...}`，并在已观测到 leader 时追加 `leader=..., view_version=...`；它**不是**多行表格，也**不是**固定指标键值清单。本项目为可读性统一，仍冻结为本文定义的摘要格式，这属于**显式偏离**
- **冻结格式**：必须返回单行，固定按以下键顺序输出：
  ```text
  status=<ok|degraded|error>, role=<leader|standby>, ha_state=<starting|serving|standby>, service_ready=<true|false>, alloc_operations=<n>, remove_operations=<n>, get_operations=<n>, evict_operations=<n>, stored_keys=<n>, leader_address=<discoveryURL|unknown>
  ```
- **开发要求**：
  - 不允许再返回多行表格
  - 不允许再使用 `master={...}` / `ha={...}` 这类占位符
  - `leader_address` 有值时必须直接使用 `discoveryURL` 原始字符串
  - `leader_address` 无法获取时填 `unknown`

#### 8.2.3 `GET /health`

- **本项目现状**：已存在，但当前返回纯文本 `OK\n`
- **用途**：统一输出 Meta 服务健康状态
- **Method**：`GET`
- **Path**：`/health`
- **状态码**：固定 `200`
- **Content-Type**：`application/json; charset=utf-8`
- **Mooncake 源码精度说明**：Mooncake Admin `/health` 当前源码中 `status` 固定为 `ok`，`service_ready` 单独表达就绪态；本项目统一 `/health` 为增强诊断能力，仍冻结为 `ok/degraded/error`，这属于**显式偏离**
- **冻结字段**：
  - `status`
  - `role`
  - `ha_state`
  - `service_ready`
  - `leader_address`（可选）
  - `view_version`（可选，当前允许省略）
- **冻结取值规则**：
  - `status`：
    - `service_ready=true` 时返回 `ok`
    - `service_ready=false` 且无内部错误时返回 `degraded`
    - 内部错误时返回 `error`
  - `service_ready`：仅在以下条件同时满足时返回 `true`
    1. `MmcMetaService::Start()` 返回成功
    2. `StartHttpServer()` 返回成功
    3. HTTP server 已进入监听态
  - `role`：
    - `haEnable=false` 时返回 `leader`
    - `haEnable=true` 且当前实例是 leader 时返回 `leader`
    - `haEnable=true` 且当前实例不是 leader 时返回 `standby`
  - `ha_state`：
    - `service_ready=false` 时返回 `starting`
    - `service_ready=true` 且 `role=leader` 时返回 `serving`
    - `service_ready=true` 且 `role=standby` 时返回 `standby`
    - `status=error` 时仍返回 `starting`
  - `leader_address`：
    - 当 `role=leader` 时，直接使用 `discoveryURL` 原始字符串
    - 其他情况允许省略
  - `view_version`：当前项目无代码来源，第一阶段允许省略
- **成功示例**：
  ```json
  {
    "status": "ok",
    "role": "leader",
    "ha_state": "serving",
    "service_ready": true,
    "leader_address": "tcp://127.0.0.1:5000"
  }
  ```

#### 8.2.4 `GET /role`

- **本项目现状**：当前无 REST；底层有 `haEnable` 与 `isLeader_`
- **用途**：返回当前角色
- **Method**：`GET`
- **Path**：`/role`
- **成功状态码**：`200`
- **Content-Type**：`text/plain`
- **Mooncake 源码精度说明**：Mooncake 当前主流程常见返回 `leader` / `standby`，另外保留极少数 fallback `unknown`；本项目第一阶段不单独暴露 `unknown`
- **冻结规则**：
  - `haEnable=false` -> `leader`（**MemCache 本地简化规则**：非 HA 模式下本实例即为唯一服务节点，直接返回 `leader`；这不是 Mooncake 源码证明的事实）
  - `haEnable=true && isLeader=true` -> `leader`
  - `haEnable=true && isLeader=false` -> `standby`

#### 8.2.5 `GET /ha_status`

- **本项目现状**：当前无 REST；底层有 `haEnable` 与 `isLeader_`
- **用途**：返回当前高可用运行状态
- **Method**：`GET`
- **Path**：`/ha_status`
- **成功状态码**：`200`
- **Content-Type**：`text/plain`
- **Mooncake 源码精度说明**：Mooncake 当前源码的 runtime state 可能出现 `starting / serving / standby / candidate / recovering / catching_up / leader_warmup` 等值，另外保留 fallback `unknown`；本项目第一阶段只冻结前三种，属于**显式收敛**
- **第一阶段冻结状态范围**：
  - `starting`
  - `serving`
  - `standby`
- **冻结规则**：
  - 第一阶段沿用 Mooncake 状态命名，但当前实际只输出以上三种状态
  - `service_ready=false` -> `starting`
  - `haEnable=false && service_ready=true` -> `serving`
  - `haEnable=true && isLeader=true && service_ready=true` -> `serving`
  - `haEnable=true && isLeader=false && service_ready=true` -> `standby`
  - 内部错误场景下仍返回 `starting`

#### 8.2.6 `GET /leader`

- **本项目现状**：当前无 REST；底层能判断本实例是否 leader，但没有远端 leader 地址源
- **用途**：返回当前 leader 是否可确认
- **Method**：`GET`
- **Path**：`/leader`
- **成功状态码**：`200`
- **Content-Type**：`application/json`
- **Mooncake 源码精度说明**：Mooncake `/leader` 中的 `present` 表示“当前是否已观测到 leader view”，不是“本机是否 leader”
- **冻结规则**：
  - 第一阶段 `present` 表示当前实例能够以最小语义确认 leader 信息
  - 当 `role=leader` 时返回：
    ```json
    {
      "present": true,
      "leader_address": "tcp://127.0.0.1:5000"
    }
    ```
  - 当 `role=standby` 且当前代码无法给出 leader 地址时返回：
    ```json
    {
      "present": false
    }
    ```
  - `leader_address` 有值时，必须直接使用 `discoveryURL` 原始字符串
  - 第一阶段不强制返回 `view_version`
  - **不能出现 `role` 字段**
  - **正式 REST 文档必须显式标注**：此 `leader_address` 第一阶段使用 `discoveryURL` 近似，不等同于 Mooncake 中“已观测到的 leader 地址”语义

#### 8.2.7 `GET /query_key?key=...`

- **本项目现状**：已存在，但当前返回整块 JSON 对象
- **用途**：查询某个 key 的副本信息
- **Method**：`GET`
- **Path**：`/query_key`
- **参数**：`key`
- **成功状态码**：`200`
- **失败状态码**：`400`、`404`、`500`、`503`
- **Content-Type**：`text/plain; version=0.0.4`
- **Mooncake 源码精度说明**：Mooncake C++ Admin `/query_key` 当前源码里**没有**单独的缺 `key` 返回 `400` 分支；空值也会直接进入底层查询。本项目第一阶段仍冻结 `400`，属于参数校验增强。
- **第一阶段冻结要求**：
  - 输出改为**每行一个 JSON**
  - 每行代表一个 blob / replica
  - 当前代码没有真实 `buffer_address_` / `transport_endpoint_` 数据源，因此第一阶段只冻结为 **MemCache 映射格式**：
    ```json
    {"size":100,"rank":0,"medium":"HBM","valid":true}
    ```
  - 也就是说：
    - 第一阶段对齐的是 **调用方式 + 行式文本输出形态**
    - 不承诺 Mooncake `buffer_descriptor` 的真实字段语义
  - 字段映射必须固定为：
    - `size <- mmc_data_info.size`
    - `rank <- mmc_data_info.ranks[i]`
    - `medium <- mmc_data_info.types[i]` 经过 `MediaType -> string` 转换
    - `valid <- mmc_data_info.valid`
  - 第一阶段明确**不输出**以下 Mooncake 字段：
    - `buffer_address_`
    - `protocol_`
    - `transport_endpoint_`
- **错误冻结规则**：
  - 缺少 `key`：`400` + `Missing 'key' parameter`
  - `key` 不存在：`404` + `Key not found`
  - 服务未就绪：`503`
  - 内部查询失败：`500` + `Internal server error`

#### 8.2.8 `GET /batch_query_keys?keys=...`

- **本项目现状**：当前无 REST，但内部已有 batch query RPC
- **用途**：批量查询多个 key 的副本信息
- **Method**：`GET`
- **Path**：`/batch_query_keys`
- **参数**：`keys`，逗号分隔
- **成功状态码**：`200`
- **Content-Type**：`application/json`
- **第一阶段冻结要求**：
  - 返回结构保留：`success` + `data`
  - 每个 key 的 `values` 项，沿用 `/query_key` 的 **MemCache 映射格式**
  - 第一阶段约束：`key` 本身**不允许包含逗号**
- **错误冻结规则**：
  - 缺少 `keys`：
    ```json
    {
      "success": false,
      "error": "No keys provided. Use ?keys=key1,key2,..."
    }
    ```
  - 若任一 key 本身包含逗号：
    ```json
    {
      "success": false,
      "error": "Keys containing commas are not supported in phase 1"
    }
    ```
  - 底层 batch query 调用失败：
    ```json
    {
      "success": false,
      "error": "batch query failed"
    }
    ```
- **成功示例**：
  ```json
  {
    "success": true,
    "data": {
      "key1": {
        "ok": true,
        "values": [
          {"size": 100, "rank": 0, "medium": "HBM", "valid": true}
        ]
      },
      "key2": {
        "ok": false,
        "error": "OBJECT_NOT_FOUND"
      }
    }
  }
  ```

#### 8.2.9 `GET /get_all_keys`

- **本项目现状**：已存在，当前基本兼容
- **用途**：列出全部对象 key
- **Method**：`GET`
- **Path**：`/get_all_keys`
- **成功状态码**：`200`
- **失败状态码**：`500`、`503`
- **Content-Type**：成功时 `text/plain; version=0.0.4`
- **Mooncake 源码精度说明**：Mooncake 成功时按行返回 key，service plane 未激活时返回 `503` JSON，后端查询失败时返回 `500 Failed to get all keys`
- **成功输出要求**：每行一个 key，末尾带换行

#### 8.2.10 `GET /get_all_segments`

- **本项目现状**：已存在，但当前返回 JSON 数组
- **用途**：列出全部 segment
- **Method**：`GET`
- **Path**：`/get_all_segments`
- **成功状态码**：`200`
- **失败状态码**：`500`、`503`
- **Content-Type**：成功时 `text/plain; version=0.0.4`
- **Mooncake 源码精度说明**：Mooncake 成功时按行返回 segment 名，service plane 未激活时返回 `503` JSON，后端查询失败时返回 `500 Failed to get all segments`；本项目第一阶段仍使用 `segment_id` 对外表示 segment
- **第一阶段冻结规则**：
  - 由于当前代码没有 Mooncake 风格的 segment 名称，本项目定义统一 `segment_id`：
    ```text
    rank-<rank>-<medium-lower>
    ```
  - 例如：`rank-0-dram`、`rank-1-hbm`
  - 架构冻结：当前项目中同一 `rank + medium` 唯一对应一个 allocator / segment，因此该 `segment_id` 视为稳定标识
  - 输出时每行一个 `segment_id`

#### 8.2.11 `GET /query_segment?segment=...`

- **本项目现状**：当前无 REST，但已有 `capacity/allocatedSize` 数据源
- **用途**：查询某个 segment 的已用容量和总容量
- **Method**：`GET`
- **Path**：`/query_segment`
- **参数**：`segment`，取值使用上节冻结的 `segment_id`
- **成功状态码**：`200`
- **失败状态码**：`500`、`503`
- **Content-Type**：`text/plain; version=0.0.4`
- **Mooncake 源码精度说明**：Mooncake C++ Admin `/query_segment` 当前源码里**没有**单独的缺 `segment` 返回 `400` 分支；若底层查询失败，handler 返回 `500 Failed to query segment`。
- **第一阶段冻结规则**：
  - 本项目不额外新增缺 `segment` 的 HTTP `400`
  - 若 `segment_id` 无法匹配到底层 allocator，按查询失败处理并返回 `500 Failed to query segment`
- **成功示例**：
  ```text
  rank-0-dram
  Used(bytes): 1073741824
  Capacity(bytes) : 4294967296
  ```

#### 8.2.12 `POST /api/v1/drain_jobs`

- **本项目现状**：当前无 REST，且无 drain job 子系统
- **Mooncake 源码已确认目标契约**：
  - Method：`POST`
  - Path：`/api/v1/drain_jobs`
  - 请求体：JSON，至少涉及 `segments`、`target_segments`、`max_concurrency`
  - `segments` 必须非空；`target_segments` 可以为空；`max_concurrency` 默认值为 `4`
  - 成功响应字段至少包括：`success`、`job_id`、`status`、`error_code`、`error_message`
  - 常见状态码：`200`、`400`、`404`、`500`、`503`
- **本项目差距**：
  - 当前无 job registry / scheduler / 持久化状态存储
  - 当前只有 blob copy/move/replicate 原语，没有任务级调度和状态回写
- **冻结结论**：
  - 该接口已确认属于 Mooncake Master Admin 对标范围
  - 本轮作为 **C 类阻塞接口**，只冻结目标契约与阻塞原因
  - 未完成专项设计评审前，不进入初级开发编码

#### 8.2.13 `GET /api/v1/drain_jobs/query?job_id=...`

- **本项目现状**：当前无 REST，且无 drain job 子系统
- **Mooncake 源码已确认目标契约**：
  - Method：`GET`
  - Path：`/api/v1/drain_jobs/query`
  - Query 参数：`job_id`
  - `job_id` 必须存在，且必须能解析为合法 UUID
  - 成功响应字段至少包括：`success`、`job_id`、`type`、`type_name`、`status`、`status_name`、`created_at_ms_epoch`、`last_updated_at_ms_epoch`、`segments`、`succeeded_units`、`failed_units`、`blocked_units`、`active_units`、`migrated_bytes`、`message`、`error_code`、`error_message`
  - 常见状态码：`200`、`400`、`404`、`503`
- **本项目差距**：
  - 当前无 job registry、无 job status 数据结构、无按 `job_id` 查询的内部接口
- **冻结结论**：
  - 该接口已确认属于 Mooncake Master Admin 对标范围
  - 本轮作为 **C 类阻塞接口**，只冻结目标契约与阻塞原因
  - 未完成专项设计评审前，不进入初级开发编码

#### 8.2.14 `POST /api/v1/drain_jobs/cancel?job_id=...`

- **本项目现状**：当前无 REST，且无 drain job 子系统
- **Mooncake 源码已确认目标契约**：
  - Method：`POST`
  - Path：`/api/v1/drain_jobs/cancel`
  - Query 参数：`job_id`
  - `job_id` 必须存在，且必须能解析为合法 UUID
  - 成功响应字段至少包括：`success`、`job_id`、`status`、`error_code`、`error_message`
  - 常见状态码：`200`、`400`、`404`、`500`、`503`
- **本项目差距**：
  - 当前无可取消的 drain task runtime，也没有任务级 cancel 控制面
- **冻结结论**：
  - 该接口已确认属于 Mooncake Master Admin 对标范围
  - 本轮作为 **C 类阻塞接口**，只冻结目标契约与阻塞原因
  - 未完成专项设计评审前，不进入初级开发编码

#### 8.2.15 `GET /api/v1/segments/status?segment=...`

- **本项目现状**：当前无 REST，但可以判断 segment 是否存在
- **用途**：查询某个 segment 当前状态
- **Method**：`GET`
- **Path**：`/api/v1/segments/status`
- **参数**：`segment`
- **成功状态码**：`200`
- **失败状态码**：`400`、`404`、`503`
- **Content-Type**：`application/json; charset=utf-8`
- **Mooncake 源码精度说明**：Mooncake 当前源码要求 `segment` query 参数必须存在且非空；不存在或未挂载时返回 `404`；成功响应中的状态枚举包含 `UNDEFINED`、`OK`、`DRAINING`、`DRAINED`、`UNMOUNTING`
- **第一阶段冻结规则**：
  - 本期只支持成功返回 `OK`
  - JSON 响应结构固定为：
    - `success`
    - `segment`
    - `status`
    - `status_name`
    - `error_code`
    - `error_message`
  - 已存在的 `segment_id` 返回 `OK`
  - 缺少 `segment`：返回 `400`
  - 不存在或未匹配到底层 allocator 的 `segment_id`：返回 `404`
  - 第一阶段**不允许**用 `200 + UNDEFINED` 伪装“不存在的 segment”
  - `UNDEFINED` / `DRAINING` / `DRAINED` / `UNMOUNTING` 预留给后续真实状态源接入后再扩展
  - 已存在 `segment_id` 的成功示例：
    ```json
    {
      "success": true,
      "segment": "rank-0-dram",
      "status": 1,
      "status_name": "OK",
      "error_code": 0,
      "error_message": ""
    }
    ```
  - 失败响应保持 Mooncake 同类 JSON 形态：`success=false`，并携带 `error_code` / `error_message`；具体错误码映射在正式 REST 文档中冻结

---

## 9. 第二阶段：统计口径定义

本节是第二阶段所有接口的公共统计口径。第二阶段允许正式并行开发；当真实数据源尚未接入时，允许先返回 0 值结构，但必须附带降级标志。

### 9.1 公共字段口径

1. `timestamp`
   - 类型：`int64`
   - 含义：Unix epoch 毫秒时间戳
   - 取值时点：接口响应生成时刻

2. `window_seconds`
   - 类型：`int`
   - 默认值：`60`
   - 含义：以当前请求时刻为结束点的滑动窗口长度

3. 比例类字段
   - 取值范围：`[0, 1]`
   - JSON 中使用数值类型，不使用百分号字符串

4. 单位
   - 容量：`bytes`
   - 延迟：`us`
   - 带宽：`bytes_per_sec`

5. `data_source_ready`
   - 类型：`bool`
   - 含义：当前响应使用的真实数据源是否已经接入并生效

6. `degraded`
   - 类型：`bool`
   - 含义：当前响应是否使用了占位 / 0 值降级结果

### 9.2 Block 定义

第二阶段 `block_usage` 的 block 不是 Mooncake 概念，而是按 MemCache 当前 allocator 对齐规则定义。

冻结规则：

- `block_size_bytes = 4096`
- 依据：当前 `MmcBlobAllocator::AllocSizeAlignUp()` 采用 4KB 对齐

计算规则：

- `total_blocks = floor(total_bytes / 4096)`
- `used_blocks = floor(used_bytes / 4096)`
- `free_blocks = total_blocks - used_blocks`
- `usage_ratio = used_blocks / total_blocks`，当 `total_blocks=0` 时取 `0`

### 9.3 Pool / Segment 标识规则

为了让第二阶段容量类接口与第一阶段 segment 类接口口径一致，冻结：

> **`pool_name` 与 `segment_id` 使用同一规则：`rank-<rank>-<medium-lower>`**

并且该规则在当前项目中已冻结为唯一标识规则。

例如：

- `rank-0-dram`
- `rank-1-hbm`

### 9.4 百分位口径

`p50` / `p95` / `p99` 统一采用：

- 在窗口内收集样本
- 使用 nearest-rank 方式计算
- 无样本时返回 `0`

### 9.5 碎片率口径

- `allocated_bytes`：窗口时刻所有活动对象的**对齐后**分配字节总和
- `payload_bytes`：窗口时刻所有活动对象的**原始请求字节**总和
- `fragmentation_bytes = max(allocated_bytes - payload_bytes, 0)`
- `fragmentation_ratio = fragmentation_bytes / allocated_bytes`，若 `allocated_bytes=0`，则取 `0`

### 9.6 前缀共享命中率口径

- `total_requests`：窗口内参与前缀共享判定的请求数
- `prefix_hits`：窗口内命中前缀共享的请求数
- `hit_rate = prefix_hits / total_requests`，若 `total_requests=0`，则取 `0`

### 9.7 带宽口径

- `swap_in_bytes_per_sec = window 内 swap_in 总字节数 / window_seconds`
- `swap_out_bytes_per_sec = window 内 swap_out 总字节数 / window_seconds`
- `peak_bytes_per_sec = window 内按 1 秒桶统计的最大带宽值`

---

## 10. 第二阶段：数据来源表

| 接口 | 数据来源 | 当前现状 | 本轮结论 |
|---|---|---|---|
| `/api/v1/capacity/block_usage` | `MmcGlobalAllocator::GetUsedInfo()` + allocator 4KB 对齐规则 | 当前可获得 total/used bytes | 可开发 |
| `/api/v1/capacity/pool_remaining` | `GetAllSegmentInfo()` / `GetFreeSpace()` | 当前可获得 per segment capacity / allocatedSize | 可开发 |
| `/api/v1/capacity/summary` | 聚合前两者 | 当前可开发 | 可开发 |
| `/api/v1/efficiency/prefix_sharing` | 需要上游 LMCache / vLLM 命中事件或本项目新增前缀命中埋点 | 当前无代码来源 | 可并行开发；真实数据源未接入前返回 0 值结构 + 降级标志 |
| `/api/v1/efficiency/internal_fragmentation` | allocator `allocatedSize_` + 活动对象 `payload_bytes` 总和 | 当前只有 `allocatedSize_`，缺 `payload_bytes` 总量 | 可并行开发；真实统计补齐前返回 0 值结构 + 降级标志 |
| `/api/v1/efficiency/summary` | 聚合前缀共享 + 碎片率 | 依赖上两项 | 可并行开发；依赖未就绪时返回降级摘要 |
| `/api/v1/analysis/alloc_free_latency` | 需要在 `MmcBlobAllocator::Alloc/Release` 或等价路径新增统计 | 当前无专用指标，仅有零散 ptracer | 可并行开发；真实统计补齐前返回 0 值结构 + 降级标志 |
| `/api/v1/analysis/swap_bandwidth` | 需要在 BM copy / UBS IO / tier 迁移路径统计字节数与方向 | 当前无明确数据源 | 可并行开发；真实数据源未接入前返回 0 值结构 + 降级标志 |
| `/api/v1/analysis/transfer_latency` | 可部分参考现有 ptracer：meta/local/UBS 路径 | 当前有 ptracer，但无统一 transfer 聚合 | 可并行开发；真实统计补齐前返回 0 值结构 + 降级标志 |
| `/api/v1/analysis/summary` | 聚合上述分析项 | 依赖前述指标 | 可并行开发；依赖未就绪时返回降级摘要 |
| `/api/v1/observability/summary` | 聚合容量/效能/分析三类摘要 | 依赖各 summary 接口 | 可并行开发；未就绪部分按降级策略处理 |

---

## 11. 第二阶段：必须新增的本项目接口

第二阶段允许正式并行开发。

公共规则：

- 若接口底层真实数据源已接入，则返回真实统计，并设置：
  - `data_source_ready=true`
  - `degraded=false`
- 若接口路径已落地但真实数据源尚未接入，则允许先返回最终 schema 的 0 值结构，并设置：
  - `data_source_ready=false`
  - `degraded=true`
- 不允许把上述降级响应描述成“真实统计已完成”

### 11.1 容量侧接口

#### 11.1.1 `GET /api/v1/capacity/block_usage`

- **数据来源**：`MmcGlobalAllocator::GetUsedInfo()`
- **字段**：
  - `timestamp`
  - `block_size_bytes`（固定 `4096`）
  - `gpu.total_blocks`
  - `gpu.used_blocks`
  - `gpu.free_blocks`
  - `gpu.usage_ratio`
  - `cpu.total_blocks`
  - `cpu.used_blocks`
  - `cpu.free_blocks`
  - `cpu.usage_ratio`
- **映射规则**：
  - `gpu` 对应 `HBM`
  - `cpu` 对应 `DRAM`

#### 11.1.2 `GET /api/v1/capacity/pool_remaining`

- **数据来源**：`GetAllSegmentInfo()`
- **字段**：
  - `timestamp`
  - `pools[]`
  - `pools[].pool_name`
  - `pools[].medium`
  - `pools[].total_bytes`
  - `pools[].used_bytes`
  - `pools[].remaining_bytes`
  - `pools[].remaining_ratio`
- **冻结规则**：`pool_name = segment_id = rank-<rank>-<medium-lower>`

#### 11.1.3 `GET /api/v1/capacity/summary`

- **用途**：聚合输出 block 使用情况和 pool 剩余容量
- **字段要求**：至少包含 `timestamp`、`block_usage`、`pool_remaining`

### 11.2 效能侧接口

#### 11.2.1 `GET /api/v1/efficiency/prefix_sharing`

- **当前状态**：当前代码无数据源
- **字段**：
  - `timestamp`
  - `data_source_ready`
  - `degraded`
  - `window_seconds`
  - `total_requests`
  - `prefix_hits`
  - `hit_rate`
- **实现规则**：真实数据源接入前允许先返回 0 值结构 + 降级标志；后续再补真实来源

#### 11.2.2 `GET /api/v1/efficiency/internal_fragmentation`

- **当前状态**：当前只掌握 `allocatedSize_`，还缺 `payload_bytes` 总和
- **字段**：
  - `timestamp`
  - `data_source_ready`
  - `degraded`
  - `window_seconds`
  - `allocated_bytes`
  - `payload_bytes`
  - `fragmentation_bytes`
  - `fragmentation_ratio`

#### 11.2.3 `GET /api/v1/efficiency/summary`

- **用途**：聚合输出前缀共享命中率与内部碎片率

### 11.3 分析侧接口

#### 11.3.1 `GET /api/v1/analysis/alloc_free_latency`

- **当前状态**：当前无 dedicated alloc/free latency 指标
- **字段**：
  - `timestamp`
  - `data_source_ready`
  - `degraded`
  - `window_seconds`
  - `allocate.avg_us`
  - `allocate.p50_us`
  - `allocate.p95_us`
  - `allocate.p99_us`
  - `allocate.max_us`
  - `free.avg_us`
  - `free.p50_us`
  - `free.p95_us`
  - `free.p99_us`
  - `free.max_us`

#### 11.3.2 `GET /api/v1/analysis/swap_bandwidth`

- **当前状态**：当前无明确数据源
- **字段**：
  - `timestamp`
  - `data_source_ready`
  - `degraded`
  - `window_seconds`
  - `swap_in_bytes_per_sec`
  - `swap_out_bytes_per_sec`
  - `peak_bytes_per_sec`

#### 11.3.3 `GET /api/v1/analysis/transfer_latency`

- **当前状态**：可参考现有 `/metrics/ptracer`，但需新增统一聚合
- **字段**：
  - `timestamp`
  - `data_source_ready`
  - `degraded`
  - `window_seconds`
  - `avg_us`
  - `p50_us`
  - `p95_us`
  - `p99_us`
  - `max_us`

#### 11.3.4 `GET /api/v1/analysis/summary`

- **用途**：聚合输出 alloc/free、swap、transfer 三类分析摘要

### 11.4 统一管理与观测接口

#### `GET /api/v1/observability/summary`

- **用途**：统一输出容量、效能、分析三类摘要
- **字段**：
  - `timestamp`
  - `capacity`
  - `efficiency`
  - `analysis`
- **开发顺序**：必须最后实现，不能先做

---

## 12. 第二阶段：统一错误响应规范与降级策略

### 12.1 统一错误响应规范

第二阶段新增接口，以及第一阶段中本项目自定义扩展失败场景，统一采用：

```json
{
  "success": false,
  "error_code": 1000,
  "error_message": "human readable error message",
  "timestamp": 1710000000000
}
```

HTTP 状态码建议：

- `400`：参数错误
- `404`：资源不存在
- `409`：状态冲突
- `501`：能力未接入 / 未实现
- `500`：内部错误

说明：

- 第一阶段 Mooncake 兼容接口，仍优先遵循其目标接口的原始输出口径
- 第二阶段新增接口，统一用本节规范
- 第二阶段中**已落地但真实数据源未接入**的接口，不使用 `501`，而是返回 `200` + 0 值结构 + 降级标志

### 12.2 降级策略

1. **无 HBM / 无 GPU**
   - `gpu.* = 0`
   - 不报错

2. **无 DRAM / 无 CPU pool**
   - `cpu.* = 0`
   - 不报错

3. **窗口内无样本**
   - 保持同一响应结构
   - 数值字段填 `0`

4. **底层能力已接入但当前无数据**
   - 返回 `200`
   - 数值字段填 `0`

5. **底层能力尚未接入**
   - 若接口路径已落地，则返回 `200`
   - 保持最终响应结构
   - 数值字段填 `0`
   - 额外返回：`data_source_ready=false`、`degraded=true`

6. **接口尚未落地或显式禁用**
   - 返回统一错误响应
   - HTTP 状态码使用 `501`

---

## 13. `@doc/memcache_restful_api.md` 必须写清楚的内容

正式开发前，`@doc/memcache_restful_api.md` 至少要为每个接口写清楚以下内容：

1. 所属接口组（Metadata HTTP / Master Admin HTTP / 本项目新增接口）
2. 是否属于 A / B / C 类
3. 本项目现状
4. 方法
5. 路径
6. 参数
7. 请求体
8. 成功状态码
9. 失败状态码
10. `Content-Type`
11. 成功输出示例
12. 失败输出示例
13. 调用命令示例
14. 验证步骤
15. 数据来源（第二阶段必填）
16. 统计口径（第二阶段必填）
17. 降级策略
18. 与 Mooncake 的偏离点（如有）
19. 第二阶段若返回占位统计，必须写清楚 `data_source_ready` / `degraded` 的取值规则

---

## 14. 开发步骤

### 14.1 步骤 1：先改文档

先按本文档完成：

- `@doc/memcache_restful_api.md`
- 现状差异表
- 第一阶段能力映射/差距清单
- 第二阶段数据来源表
- 待讨论点

### 14.2 步骤 2：评审并冻结

评审时必须确认：

1. 单端口方案和 `/health` JSON 方案是否已写清楚
2. A/B/C 分类是否清楚
3. A 类接口改造范围是否清楚
4. B 类接口的底层能力是否真实存在
5. C 类接口的目标契约和阻塞原因是否已明确写清
6. 第二阶段接口的真实数据源或降级策略是否写清楚
7. 验收启动方式是否明确为 `mmc_meta_service`

### 14.3 步骤 3：先做第一阶段 A 类接口

建议顺序：

1. `/health`
2. `/metrics/summary`
3. `/metrics`
4. `/get_all_keys`
5. `/get_all_segments`
6. `/query_key`

### 14.4 步骤 4：再做第一阶段 B 类接口

建议顺序：

1. `/metadata` GET/PUT/DELETE
2. `/role`
3. `/ha_status`
4. `/leader`
5. `/query_segment`
6. `/api/v1/segments/status`
7. `/batch_query_keys`

### 14.5 步骤 5：第二阶段允许正式并行开发

第二阶段开发顺序固定为：

1. 容量侧明细接口
2. 容量侧 summary
3. 效能侧明细接口
4. 效能侧 summary
5. 分析侧明细接口
6. 分析侧 summary
7. `/api/v1/observability/summary`

补充规则：

- 已有真实数据源的接口，直接交付真实统计
- 数据源暂未接入的接口，允许先按最终 schema 交付 0 值结构，但必须带 `data_source_ready=false`、`degraded=true`

---

## 15. 验证方法

### 15.1 验证前提

1. 已构建出 `mmc_meta_service`
2. 已准备配置文件，并设置环境变量：
   ```bash
   export MMC_META_CONFIG_PATH=/path/to/mmc-meta.conf
   ```
3. 配置文件中的 `ock.mmc.meta_service.metrics_url` 指向待验证端口
4. 使用 `mmc_meta_service` 直接启动服务：
   ```bash
   mmc_meta_service
   ```

补充说明：

- 若 `BUILD_PYTHON=ON` 且 `PYTHON_LIBRARY` 缺失，`mmc_meta_service` 目标可能不会生成，必须先解决构建问题
- 不允许用 `mmcs_meta_service_start()` 代替上述服务启动路径
- 验收所需测试数据和环境由测试人员自行准备，本文档不强制提供造数步骤

### 15.2 验证顺序

1. 先验证统一 `/health`
2. 再验证第一阶段 A 类接口
3. 再验证第一阶段 B 类接口
4. C 类接口不参与本轮通过判定，但必须核对正式文档是否已保留目标契约与阻塞原因
5. 第一阶段通过后，再验证第二阶段新增接口

### 15.3 第一阶段验证项

每个接口至少检查：

1. 方法是否正确
2. 路径是否正确
3. 参数是否正确
4. 状态码是否正确
5. `Content-Type` 是否正确
6. 成功输出形态是否与文档一致
7. 失败输出形态是否与文档一致
8. 是否符合单端口方案
9. 是否与 `@doc/memcache_restful_api.md` 一致

### 15.4 第二阶段验证项

对每个新增接口，逐项检查：

1. 字段是否完整
2. 单位是否清楚
3. 统计口径是否与本文档一致
4. 数据来源是否与本文档一致
5. 无数据和降级行为是否与本文档一致
6. 是否可用于运维、分析和排障
7. 若使用占位统计，是否正确返回 `data_source_ready=false`、`degraded=true`

### 15.5 第一阶段通过标准

必须同时满足：

1. A 类接口全部完成
2. B 类接口全部完成
3. `@doc/memcache_restful_api.md` 已同步更新并评审通过
4. 通过 `mmc_meta_service` 启动后可逐项 REST 验收
5. C 类接口的目标契约、阻塞原因和偏离说明已在正式 REST 文档中冻结

### 15.6 第二阶段通过标准

必须同时满足：

1. 统计口径已冻结
2. 文档已更新
3. 接口可按文档验收
4. 已接入真实数据源的接口返回真实统计
5. 尚未接入真实数据源的接口按本文档返回 0 值结构和降级标志

---

## 16. 不允许出现的情况

开发过程中，以下情况一律不允许：

1. 明明是单端口方案，却又偷偷新增第二个 HTTP server 而不改文档
2. 同路径同方法接口不兼容，却新增近似接口绕过
3. 不做现状差异表就直接编码
4. C 类接口没有完成评审，就让初级开发直接写实现
5. 第二阶段只写字段名，不写统计口径和数据来源
6. 不启动 `mmc_meta_service` 就宣称 REST 验收通过
7. 第二阶段在 `data_source_ready=false` 时返回 0 值，却不标注 `degraded=true`
8. 把第一阶段 `leader_address=discoveryURL` 直接描述成与 Mooncake 同语义，而不标注偏离
9. 把第一阶段 `/api/v1/segments/status` 中“不存在的 segment”写成 `200 + UNDEFINED`，而不是显式返回 `404`
10. 因为本项目暂时缺少子系统，就把已确认属于 Mooncake 范围的 drain job 三个接口从对标清单中删除

---

## 17. 后续增强待讨论点（不阻塞当前开发）

以下问题仍需后续补充设计，但**不阻塞**当前按本文档开发和提测；在真实数据源未接入前，统一按第二阶段降级策略处理：

1. **`/query_key` 与 `/batch_query_keys` 是否要继续深化到 Mooncake `buffer_descriptor` 级别字段**
   - 当前现有查询链路只有 `size/prot/numBlobs/rank/type`
   - 缺少真实 `buffer_address_`、`protocol_`、`transport_endpoint_`

2. **drain job 三个接口何时进入正式实现**
   - 最新源码核对已确认这三个接口属于 Mooncake Master Admin 接口组
   - 当前代码仍没有 drain scheduler / job registry / migration lifecycle
   - 若要进入编码，必须先给出完整子系统设计，不适合初级开发独立完成

3. **`/api/v1/segments/status` 何时扩展到完整 Mooncake 状态集**
   - 当前项目没有对应状态机
   - 本文档第一阶段仅冻结“已存在 segment -> `OK`；不存在 -> `404`”
   - `UNDEFINED` / `DRAINING` / `DRAINED` / `UNMOUNTING` 留待后续真实状态源接入

4. **`/api/v1/efficiency/prefix_sharing` 的数据来源到底来自哪里**
   - 当前仓内没有可直接证明的前缀共享命中统计
   - 需要确认是来自 vLLM / LMCache，还是由本项目新增埋点

5. **`/api/v1/analysis/swap_bandwidth` 的“swap”边界怎么定义**
   - 是只统计 BM copy？
   - 还是同时统计 UBS IO / 跨介质迁移？

6. **`/api/v1/analysis/transfer_latency` 的样本集合怎么定义**
   - 是只统计真实数据搬运
   - 还是把 meta RPC 也纳入 transfer

---

## 18. 执行摘要

本次开发按以下顺序执行：

1. 先按本文档冻结“单端口、接口级兼容、`/health` 返回 JSON”的方案
2. 先写 `@doc/memcache_restful_api.md`
3. 第一阶段先完成 A 类接口，再完成 B 类接口
4. C 类接口仍保留在 Mooncake 对标清单中；本轮只冻结目标契约和阻塞原因，不允许初级开发越权拍板
5. 第二阶段允许正式并行开发；尚无真实数据源的接口先返回 0 值结构，并附 `data_source_ready=false`、`degraded=true`
6. 第一阶段凡使用 `leader_address=discoveryURL` 的接口，必须显式标注与 Mooncake 语义偏离
7. 测试统一通过 `mmc_meta_service` 启动服务后进行 REST 验收，验收数据由测试人员自行准备

本文档是当前需求范围内给开发人员和测试人员使用的执行依据。

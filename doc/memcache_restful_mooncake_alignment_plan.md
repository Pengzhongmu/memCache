# MemCache REST 接口对齐与扩展开发说明

## 1. 目的

### 1.1 文档目标

本文档用于冻结 MemCache REST 接口对齐与扩展工作的目标范围、统一约束、接口总表和逐接口开发计划，供开发、测试和评审共同使用。

本文档覆盖本次统一 REST 需求中的全部接口：既包括 Mooncake 对齐接口，也包括 MemCache 自有管理与观测接口。

Mooncake 对标事实统一以 `@Mooncake_vLLM_LMCache_Store_REST接口源码核对报告.md` 为准；若因单端口实现或字段语义降级而与 Mooncake 不一致，必须在接口详情中显式标注偏离。

### 1.2 已冻结总原则

#### 1.2.1 兼容级别

- 对 Mooncake 对齐接口采用**接口级兼容**。
- 优先对齐：方法、路径、参数、成功/失败输出形态、主要状态码。
- 当底层能力不足以完全复现 Mooncake 字段语义时，允许先做**字段语义降级映射**，但必须写清偏离。

#### 1.2.2 单端口方案

- 只保留一个 HTTP 端口。
- 统一监听配置：`ock.mmc.meta_service.metrics_url`
- 默认值：`http://127.0.0.1:8000`
- 不拆 Metadata HTTP 端口和 Admin HTTP 端口。

#### 1.2.3 `/health` 冻结规则

- 物理上只保留一个 `GET /health`。
- 返回统一 JSON，不再单独落地 Mooncake Metadata 纯文本 `OK` 版本。
- Metadata 健康语义并入统一 JSON `/health` 的 `service_ready`。

#### 1.2.4 文档组织规则

- 本文件顶层只保留 3 个一级目录：`目的`、`全量 REST 接口总表`、`接口详情`。
- 接口详情中，每个接口单独一个二级目录，写清开发计划。
- 文档内仍保留接口组信息（Metadata / Master Admin / MemCache 扩展），用于说明来源与对标关系。

#### 1.2.5 启动与验收规则

- 文档、开发和验收统一以 `mmc_meta_service` / `MmcMetaServiceProcess` 为准。
- **允许**用于 REST 验收的启动路径：`mmc_meta_service`。
- **不允许**用于 REST 验收的启动路径：`mmcs_meta_service_start()`，因为它不会启动 HTTP server。

#### 1.2.6 开发流程规则

- 必须先完善 `@doc/memcache_restful_api.md`，评审通过后再编码。
- 同路径同方法但不兼容时，必须修改现有接口，不允许新增近似接口绕过兼容要求。
- 当前无同名 REST 时，先判断底层能力：已有底层能力则新增 REST 包装；底层能力不完整则先冻结契约与阻塞原因，不允许初级开发直接写壳子接口冒充完成。

#### 1.2.7 统计接口降级规则

- 已有真实数据源：返回真实统计，`data_source_ready=true`、`degraded=false`。
- 路径已落地但真实数据源未接入：允许返回最终 schema 的 0 值结构，同时返回 `data_source_ready=false`、`degraded=true`。
- 不允许把 0 值占位结果描述成真实统计完成。

### 1.3 当前代码事实基线

#### 1.3.1 主要代码入口

- 进程入口：`src/memcache/csrc/daemon/mmc_daemon.cpp`
- 进程流程：`src/memcache/csrc/meta_service/mmc_meta_service_process.cpp`
- Meta 服务：`src/memcache/csrc/meta_service/mmc_meta_service.cpp`
- HTTP 服务：`src/memcache/csrc/meta_service/mmc_http_server.cpp`
- 构建目标：`mmc_meta_service`

#### 1.3.2 当前 HTTP 形态

- 当前只有一个 HTTP server：`MmcHttpServer`
- 监听配置来自 `config.httpURL` / `ock.mmc.meta_service.metrics_url`
- 当前无第二个 Admin HTTP server，也无第二个 Metadata HTTP server

#### 1.3.3 当前已存在路由

- `GET /health`
- `GET /get_all_keys`
- `GET /query_key`
- `GET /get_all_segments`
- `GET /metrics`
- `GET /metrics/summary`
- `GET /metrics/ptracer`

#### 1.3.4 当前可复用底层能力

- `confStore_` 已启动：可用于 `/metadata`
- Batch query RPC 已存在：可用于 `/batch_query_keys`
- Segment 容量信息已存在：可用于 `/query_segment`
- HA leader election 内部状态已存在：可用于 `/role` / `/ha_status` / `/leader`
- Ptracer 已存在：可用于分析类指标

#### 1.3.5 当前已确认缺口

- drain job registry / scheduler / query / cancel 子系统
- Mooncake 风格 segment 生命周期状态机
- prefix sharing 命中率数据源
- swap 带宽数据源
- `query_key` 需要的真实 `buffer_address_` / `transport_endpoint_`
- `view_version` 数据源
- `payload_bytes` 聚合来源
- alloc/free latency 专用统计

### 1.4 统一字段、统计与验收口径

#### 1.4.1 统一字段与统计口径

- `timestamp`：Unix epoch 毫秒
- `window_seconds`：默认 `60`
- 比例类字段范围：`[0, 1]`
- 单位：容量 `bytes`，延迟 `us`，带宽 `bytes_per_sec`
- `block_size_bytes` 冻结为 `4096`，依据 `MmcBlobAllocator::AllocSizeAlignUp()`
- `pool_name` 与 `segment_id` 统一为：`rank-<rank>-<medium-lower>`
- 分位点 `p50/p95/p99` 使用 nearest-rank；无样本返回 `0`
- 统计类接口的统一错误响应建议使用：`success=false + error_code + error_message + timestamp`

#### 1.4.2 统一验收要求

- 启动 `mmc_meta_service` 后做 REST 验收。
- 所有接口至少检查：方法、路径、参数、状态码、`Content-Type`、成功/失败输出形态、单端口约束、与 `@doc/memcache_restful_api.md` 一致性。
- 统计类接口额外检查：字段完整性、单位、统计口径、数据来源、无数据/降级行为、`data_source_ready` / `degraded` 取值。

## 2. 全量 REST 接口总表

| 接口组 | 方法 | 路径 | 开发属性 | 当前现状 | 开发结论 | 核心依赖 |
|---|---|---|---|---|---|---|
| Metadata | GET | `/metadata?key=...` | 新增 REST 包装 | 无 REST，底层已有 config store | 新增 REST 包装 | `confStore_` 注入到 HTTP 层 |
| Metadata | PUT | `/metadata?key=...` | 新增 REST 包装 | 无 REST，底层已有 config store | 新增 REST 包装 | `confStore_` + `rpc_meta` 重复写保护 |
| Metadata | DELETE | `/metadata?key=...` | 新增 REST 包装 | 无 REST，底层已有 config store | 新增 REST 包装 | `confStore_` 注入到 HTTP 层 |
| Metadata/Admin | GET | `/health` | 改造现有接口 | 已存在，但返回纯文本 `OK\n` | 改为统一 JSON 健康接口 | service ready 状态导出 |
| Admin | GET | `/metrics` | 保留并补齐说明 | 已存在 | 保留并补对齐 header/说明 | `MmcMetaMetricManager` |
| Admin | GET | `/metrics/summary` | 改造现有接口 | 已存在，多行文本 | 改为固定单行摘要 | metric + HA/config 状态 |
| MemCache 扩展 | GET | `/metrics/ptracer` | 现有扩展 | 已存在 | 保留现状 | `ptracer_get_all_tp_string()` |
| Admin | GET | `/role` | 新增 REST 包装 | 无 REST，有 `haEnable` 和 `isLeader_` | 新增 REST 包装 | `leaderElection_` getter |
| Admin | GET | `/ha_status` | 新增 REST 包装 | 无 REST，有 HA 状态 | 新增 REST 包装 | `haEnable` + `isLeader_` + service ready |
| Admin | GET | `/leader` | 新增最小语义接口 | 无 REST，只有本机 leader 认知 | 新增最小语义 REST | `discoveryURL` 近似 leader_address |
| Admin | GET | `/query_key?key=...` | 改造现有接口 | 已存在，返回整块 JSON | 改为行式输出 | `MmcMetaManager::Query()` |
| Admin | GET | `/batch_query_keys?keys=...` | 新增 REST 包装 | 无 REST，内部已有 BatchQuery RPC | 新增 REST 包装 | batch query RPC |
| Admin | GET | `/get_all_keys` | 保留并补错误口径 | 已存在，基本兼容 | 保留并补错误口径 | `GetAllKeys()` |
| Admin | GET | `/get_all_segments` | 改造现有接口 | 已存在，返回 JSON 数组 | 改为逐行 `segment_id` | `GetAllSegmentInfo()` |
| Admin | GET | `/query_segment?segment=...` | 新增 REST 包装 | 无 REST，但有容量数据源 | 新增 REST 包装 | `GetAllSegmentInfo()` |
| Admin | POST | `/api/v1/drain_jobs` | 冻结契约与阻塞原因 | 无 REST，无 drain job 子系统 | 冻结契约与阻塞原因 | scheduler / registry / 持久化 |
| Admin | GET | `/api/v1/drain_jobs/query?job_id=...` | 冻结契约与阻塞原因 | 无 REST，无 job status 数据 | 冻结契约与阻塞原因 | job query 子系统 |
| Admin | POST | `/api/v1/drain_jobs/cancel?job_id=...` | 冻结契约与阻塞原因 | 无 REST，无 cancel 控制面 | 冻结契约与阻塞原因 | cancel 控制面 |
| Admin | GET | `/api/v1/segments/status?segment=...` | 新增最小状态接口 | 无 REST，可判断存在性 | 新增最小状态接口 | `segment_id` 匹配 |
| MemCache 扩展 | GET | `/api/v1/capacity/block_usage` | 新增统计接口 | 无 REST，数据源存在 | 可开发 | `MmcGlobalAllocator::GetUsedInfo()` |
| MemCache 扩展 | GET | `/api/v1/capacity/pool_remaining` | 新增统计接口 | 无 REST，数据源存在 | 可开发 | `GetAllSegmentInfo()` |
| MemCache 扩展 | GET | `/api/v1/capacity/summary` | 聚合摘要接口 | 无 REST | 聚合前两项 | `block_usage` + `pool_remaining` |
| MemCache 扩展 | GET | `/api/v1/efficiency/prefix_sharing` | 新增统计接口 | 无 REST，无真实数据源 | 可先按降级策略落地 | 新埋点或外部来源 |
| MemCache 扩展 | GET | `/api/v1/efficiency/internal_fragmentation` | 新增统计接口 | 无 REST，仅有部分数据源 | 可先按降级策略落地 | `allocatedSize_` + `payload_bytes` |
| MemCache 扩展 | GET | `/api/v1/efficiency/summary` | 聚合摘要接口 | 无 REST | 聚合前两项 | efficiency 子接口 |
| MemCache 扩展 | GET | `/api/v1/analysis/alloc_free_latency` | 新增统计接口 | 无 REST，无专用指标 | 可先按降级策略落地 | alloc/free 采样 |
| MemCache 扩展 | GET | `/api/v1/analysis/swap_bandwidth` | 新增统计接口 | 无 REST，无明确数据源 | 可先按降级策略落地 | swap 统计埋点 |
| MemCache 扩展 | GET | `/api/v1/analysis/transfer_latency` | 新增统计接口 | 无 REST，ptracer 可部分复用 | 可先按降级策略落地 | ptracer 聚合 |
| MemCache 扩展 | GET | `/api/v1/analysis/summary` | 聚合摘要接口 | 无 REST | 聚合三项 analysis 指标 | analysis 子接口 |
| MemCache 扩展 | GET | `/api/v1/observability/summary` | 聚合摘要接口 | 无 REST | 最后实现的总摘要接口 | capacity + efficiency + analysis |

## 3. 接口详情

### 3.1 `GET /metadata?key=...`

- **所属/开发属性**：Metadata HTTP；新增 REST 包装。
- **当前现状**：无 REST；`MmcMetaService` 已启动 `confStore_`。
- **目标行为**：按 key 读取一条元数据，成功时原样返回 value；`NOT_EXIST` 返回 `404`。
- **数据来源与依赖**：`ConfigStore::Get(key, value, 0)`；需要把 `StorePtr` 注入或暴露给 `MmcHttpServer`。
- **开发计划**：
  1. 给 HTTP 层补 `confStore_` 注入能力。
  2. 在 handler 中解析 query 参数 `key`。
  3. 调用 `ConfigStore::Get`，成功直接返回原始 value。
  4. 统一错误映射：缺 `key` -> `400`，不存在 -> `404`，其余异常 -> `500`。
  5. 在 `@doc/memcache_restful_api.md` 同步成功/失败示例。
- **验收重点**：返回体不重新包装 JSON；值是什么就返回什么。
- **偏离/风险**：无显式偏离；主要风险是当前 HTTP 层未持有 `confStore_`。

### 3.2 `PUT /metadata?key=...`

- **所属/开发属性**：Metadata HTTP；新增 REST 包装。
- **当前现状**：无 REST；底层已有 `ConfigStore::Set`。
- **目标行为**：按原始 body 写入或覆盖元数据；当 key **包含** `rpc_meta` 且目标 key 已存在时，返回 `400` + `Duplicate rpc_meta key not allowed`。
- **数据来源与依赖**：`ConfigStore::Get` + `ConfigStore::Set`；同样需要 HTTP 层持有 `StorePtr`。
- **开发计划**：
  1. 复用 `/metadata` 的 `confStore_` 注入方案。
  2. 解析 `key` 和原始 body。
  3. 若 `key` 包含 `rpc_meta`，先 `Get` 检查是否已存在。
  4. 满足重复写条件时返回固定错误；其他场景直接 `Set`。
  5. 成功返回 `metadata updated`。
- **验收重点**：重复写保护是“包含 `rpc_meta`”，不是固定前缀匹配。
- **偏离/风险**：无；但必须按 Mooncake 核对报告修正文档精度。

### 3.3 `DELETE /metadata?key=...`

- **所属/开发属性**：Metadata HTTP；新增 REST 包装。
- **当前现状**：无 REST；底层已有 `ConfigStore::Remove`。
- **目标行为**：按 key 删除元数据；成功返回 `metadata deleted`，不存在返回 `404`。
- **数据来源与依赖**：`ConfigStore::Remove(key)`；需要 HTTP 层持有 `StorePtr`。
- **开发计划**：
  1. 复用 `/metadata` 系列的 `StorePtr` 注入方案。
  2. 解析 query `key`。
  3. 调用 `Remove` 并做状态码映射：`SUCCESS -> 200`，`NOT_EXIST -> 404`，其他 -> `500`。
  4. 同步正式 REST 文档中的文本响应示例。
- **验收重点**：删除成功和不存在的文本响应要固定。
- **偏离/风险**：无。

### 3.4 `GET /health`

- **所属/开发属性**：Metadata/Admin 统一接口；改造现有接口。
- **当前现状**：已存在，但返回纯文本 `OK\n`。
- **目标行为**：统一返回 JSON，字段至少包含 `status`、`role`、`ha_state`、`service_ready`，可选返回 `leader_address`、`view_version`。
- **数据来源与依赖**：`MmcMetaService::Start()` 结果、`StartHttpServer()` 结果、HTTP server 监听态、`config_.haEnable`、`leaderElection_`、`discoveryURL`。
- **开发计划**：
  1. 为 `MmcMetaServiceProcess` / `MmcMetaServiceLeaderElection` 增加只读 getter。
  2. 向 `MmcHttpServer` 注入 config、HA 状态和 service ready 信息。
  3. 修正 `MmcHttpServer::Start()` 可靠性问题，避免只 sleep 后就宣称 ready。
  4. 按冻结规则映射：`service_ready=true -> status=ok`，未就绪但无内部错误 -> `degraded`，内部错误 -> `error`。
  5. 统一 `role` / `ha_state` / `leader_address` 的计算逻辑。
- **验收重点**：`GET /health` 只有一个物理接口；返回 JSON，不再保留纯文本版本。
- **偏离/风险**：相对 Mooncake，`status=ok/degraded/error` 属于本项目增强；`leader_address` 当前使用 `discoveryURL` 原值，语义有偏离。

### 3.5 `GET /metrics`

- **所属/开发属性**：Master Admin HTTP；保留并补齐说明。
- **当前现状**：已存在，可输出 Prometheus 文本。
- **目标行为**：保留 Prometheus exposition，`Content-Type` 对齐为 `text/plain; version=0.0.4`。
- **数据来源与依赖**：`MmcMetaMetricManager::GetPrometheusSummary()`。
- **开发计划**：
  1. 保持当前指标导出逻辑。
  2. 补齐 HTTP header 和文档说明。
  3. 在正式文档中说明当前已注册但可能暂无真实写入路径的指标。
- **验收重点**：至少仍能看到 `memcache_alloc_operations_total`、`memcache_remove_operations_total`、`memcache_get_operations_total`、`memcache_evict_operations_total`、`memcache_stored_keys`。
- **偏离/风险**：无功能偏离；风险在于部分指标当前仅注册未真实更新，文档必须说明。

### 3.6 `GET /metrics/summary`

- **所属/开发属性**：Master Admin HTTP；改造现有接口。
- **当前现状**：已存在，但当前是多行文本。
- **目标行为**：返回固定单行摘要：`status=..., role=..., ha_state=..., service_ready=..., alloc_operations=..., remove_operations=..., get_operations=..., evict_operations=..., stored_keys=..., leader_address=...`。
- **数据来源与依赖**：`MmcMetaMetricManager::GetSummary()`、`config_.haEnable`、`leaderElection_`、`discoveryURL`、service ready 状态。
- **开发计划**：
  1. 重写现有 handler，不再返回多行文本。
  2. 补齐 HA/config 注入能力。
  3. 统一 `leader_address` 取值规则：优先 `discoveryURL`，否则 `unknown`。
  4. 与 `/health` 保持同一套角色和就绪态映射。
- **验收重点**：必须单行、固定键顺序、可直接用于人工排障。
- **偏离/风险**：与 Mooncake 当前 `master={...}, ha={...}` 形态不同，属于显式偏离。

### 3.7 `GET /metrics/ptracer`

- **所属/开发属性**：MemCache 专属扩展；保留现有接口。
- **当前现状**：已存在。
- **目标行为**：保留当前 ptracer 文本导出能力，作为 `transfer_latency` 的潜在数据来源之一。
- **数据来源与依赖**：`ptracer_init()`、`ptracer_get_all_tp_string()`。
- **开发计划**：
  1. 保持现有接口不回退。
  2. 在文档中明确它不是 Mooncake 对标接口。
  3. 给分析类接口注明可复用关系。
- **验收重点**：在 `ENABLE_PTRACER` 打开且初始化成功时能返回聚合字符串。
- **偏离/风险**：若 ptracer 未启用或初始化失败，返回可能为空串，文档需注明。

### 3.8 `GET /role`

- **所属/开发属性**：Master Admin HTTP；新增 REST 包装。
- **当前现状**：无 REST；底层有 `haEnable` 和 `isLeader_`。
- **目标行为**：返回 `leader` 或 `standby`。
- **数据来源与依赖**：`config_.haEnable`、`MmcMetaServiceLeaderElection::isLeader_`；需要新增只读 getter。
- **开发计划**：
  1. 为 `leaderElection_` 增加 `isLeader` getter。
  2. 向 HTTP 层注入 HA 状态。
  3. 按冻结规则映射：`haEnable=false -> leader`；`haEnable=true && isLeader=true -> leader`；否则 `standby`。
  4. 同步文档说明非 HA 模式返回 `leader` 是 MemCache 本地简化规则。
- **验收重点**：文本响应固定，不引入 `unknown`。
- **偏离/风险**：`haEnable=false -> leader` 不是 Mooncake 源码事实，而是本地简化规则。

### 3.9 `GET /ha_status`

- **所属/开发属性**：Master Admin HTTP；新增 REST 包装。
- **当前现状**：无 REST；底层有 HA 状态，但没有完整状态机。
- **目标行为**：当前只输出 `starting`、`serving`、`standby`。
- **数据来源与依赖**：`haEnable`、`isLeader_`、service ready 状态。
- **开发计划**：
  1. 复用 `/role` 的状态导出能力。
  2. 将 `service_ready=false` 映射为 `starting`。
  3. `service_ready=true && role=leader -> serving`；`service_ready=true && role=standby -> standby`。
  4. 在正式 REST 文档中明确这是对 Mooncake 完整状态集的收敛实现。
- **验收重点**：不要伪造 `candidate/recovering/catching_up/leader_warmup` 等状态。
- **偏离/风险**：显式收敛到三种状态。

### 3.10 `GET /leader`

- **所属/开发属性**：Master Admin HTTP；新增最小语义接口。
- **当前现状**：无 REST；只能判断本机是否 leader，没有可靠的远端 leader 地址源。
- **目标行为**：返回最小语义 JSON：可确认 leader 时 `present=true`，并返回 `leader_address`；否则 `present=false`。
- **数据来源与依赖**：`haEnable`、`isLeader_`、`discoveryURL`。
- **开发计划**：
  1. 复用 `/role` 的状态判断。
  2. 当 `role=leader` 时返回 `present=true` 且 `leader_address=discoveryURL`。
  3. 当 `role=standby` 且无可靠 leader 地址源时返回 `{ "present": false }`。
  4. 当前不强制返回 `view_version`。
- **验收重点**：响应中**不能出现 `role` 字段**；`leader_address` 必须直接使用 `discoveryURL` 原值。
- **偏离/风险**：与 Mooncake 的“已观测到 leader view”语义不同，必须显式标注偏离。

### 3.11 `GET /query_key?key=...`

- **所属/开发属性**：Master Admin HTTP；改造现有接口。
- **当前现状**：已存在，但当前返回整块 JSON 对象。
- **目标行为**：改为**每行一个 JSON**，每行代表一个 blob/replica，字段固定为 `size`、`rank`、`medium`、`valid`。
- **数据来源与依赖**：`MmcMetaManager::Query()`。
- **开发计划**：
  1. 保留底层查询链路。
  2. 重写 HTTP handler，把整块 JSON 改成行式输出。
  3. 固定字段映射：`size <- mmc_data_info.size`，`rank <- ranks[i]`，`medium <- types[i]`，`valid <- valid`。
  4. 明确当前**不输出** `buffer_address_`、`protocol_`、`transport_endpoint_`。
  5. 统一错误口径：缺 `key` -> `400`，不存在 -> `404`，服务未就绪 -> `503`，内部失败 -> `500`。
- **验收重点**：输出形态对齐优先于字段语义完全一致。
- **偏离/风险**：相对 Mooncake，字段语义是降级映射而不是完整 `buffer_descriptor`。

### 3.12 `GET /batch_query_keys?keys=...`

- **所属/开发属性**：Master Admin HTTP；新增 REST 包装。
- **当前现状**：无 REST，但内部已有 BatchQuery RPC。
- **目标行为**：返回 `success + data` 结构；每个 key 的 `values` 复用 `/query_key` 的映射格式。
- **数据来源与依赖**：`HandleBatchQuery()` -> `MmcMetaMgrProxy::BatchQuery()` -> `MmcMetaManager::Query()`。
- **开发计划**：
  1. 新增 HTTP handler，解析 `keys=key1,key2,...`。
  2. 复用现有 batch query RPC。
  3. 将单 key 结果按 `/query_key` 同样规则映射到 `values`。
  4. 冻结当前限制：key 本身不允许包含逗号。
  5. 固定错误响应：缺 `keys`、key 含逗号、batch query 失败。
- **验收重点**：字段格式与 `/query_key` 保持一致。
- **偏离/风险**：逗号限制是当前工程化约束，需要在正式文档中说明。

### 3.13 `GET /get_all_keys`

- **所属/开发属性**：Master Admin HTTP；保留并补错误口径。
- **当前现状**：已存在，基本兼容。
- **目标行为**：成功时每行一个 key，末尾带换行；补齐错误口径。
- **数据来源与依赖**：`MmcMetaManager::GetAllKeys()`。
- **开发计划**：
  1. 保持当前逐行文本输出。
  2. 补齐 `503` / `500` 的处理和文档描述。
  3. 对齐成功/失败时的 `Content-Type` 和返回文案。
- **验收重点**：不要回退成 JSON 数组。
- **偏离/风险**：无明显偏离。

### 3.14 `GET /get_all_segments`

- **所属/开发属性**：Master Admin HTTP；改造现有接口。
- **当前现状**：已存在，但返回 JSON 数组。
- **目标行为**：改为逐行输出 `segment_id`，规则固定为 `rank-<rank>-<medium-lower>`。
- **数据来源与依赖**：`MmcMetaManager::GetAllSegmentInfo()` -> `MmcGlobalAllocator::GetAllSegmentInfo()`。
- **开发计划**：
  1. 保留现有底层枚举逻辑。
  2. 重写 handler，将 JSON 数组输出改为文本行式输出。
  3. 冻结并复用统一 `segment_id` 规则。
  4. 补齐 `503` / `500` 错误口径。
- **验收重点**：每行一个 `segment_id`，不能再返回完整 JSON 数组。
- **偏离/风险**：当前项目无 Mooncake 风格 segment 名称，`segment_id` 属于本项目定义。

### 3.15 `GET /query_segment?segment=...`

- **所属/开发属性**：Master Admin HTTP；新增 REST 包装。
- **当前现状**：无 REST，但已有 `capacity` / `allocatedSize` 数据源。
- **目标行为**：根据 `segment_id` 返回指定 segment 的已用容量和总容量。
- **数据来源与依赖**：`GetAllSegmentInfo()`；依赖统一 `segment_id` 规则。
- **开发计划**：
  1. 新增 handler，解析 query `segment`。
  2. 枚举全部 segment 信息并按 `segment_id` 匹配。
  3. 输出 `Used(bytes)` 和 `Capacity(bytes)`。
  4. 按冻结规则处理异常：不额外新增缺参 `400`；匹配失败或查询失败走 `500 Failed to query segment`。
- **验收重点**：查询参数和输出文本形态要固定。
- **偏离/风险**：相对 Mooncake，此处沿用本项目 `segment_id` 语义。

### 3.16 `POST /api/v1/drain_jobs`

- **所属/开发属性**：Master Admin HTTP；冻结契约与阻塞原因。
- **当前现状**：无 REST；无 drain job registry / scheduler / 持久化状态存储。
- **目标行为**：只冻结 Mooncake 已确认契约，不进入编码。
- **目标契约关键点**：请求体至少包括 `segments`、`target_segments`、`max_concurrency`；成功响应至少包含 `success`、`job_id`、`status`、`error_code`、`error_message`。
- **开发计划**：
  1. 在正式 REST 文档中保留完整方法、路径、请求/响应契约。
  2. 明确阻塞原因：当前仅有 `CopyBlob/MoveBlob/ReplicateBlob` 原语，没有任务级控制面。
  3. 在专项设计评审前，不允许初级开发直接编码 REST 外壳。
- **验收重点**：本轮不以接口可调用为通过标准，但必须检查文档中契约和阻塞原因是否完整。
- **偏离/风险**：风险是被误删出对标清单；文档中不得删除。

### 3.17 `GET /api/v1/drain_jobs/query?job_id=...`

- **所属/开发属性**：Master Admin HTTP；冻结契约与阻塞原因。
- **当前现状**：无 REST；无 job registry、无 job status 数据结构、无按 `job_id` 查询能力。
- **目标行为**：只冻结 Mooncake 已确认契约，不进入编码。
- **目标契约关键点**：`job_id` 必填且需是合法 UUID；成功响应至少包含 `success`、`job_id`、`type`、`type_name`、`status`、`status_name`、`created_at_ms_epoch`、`last_updated_at_ms_epoch`、`segments`、`succeeded_units`、`failed_units`、`blocked_units`、`active_units`、`migrated_bytes`、`message`、`error_code`、`error_message`。
- **开发计划**：
  1. 在正式 REST 文档中冻结字段清单和状态码范围。
  2. 明确阻塞点是缺少任务状态存储与查询 API。
  3. 等专项设计补齐后再进入编码。
- **验收重点**：文档中必须保留完整字段，而不是只留一个简略占位。
- **偏离/风险**：无实现，仅文档冻结。

### 3.18 `POST /api/v1/drain_jobs/cancel?job_id=...`

- **所属/开发属性**：Master Admin HTTP；冻结契约与阻塞原因。
- **当前现状**：无 REST；无可取消任务 runtime，也无 cancel 控制面。
- **目标行为**：只冻结 Mooncake 已确认契约，不进入编码。
- **目标契约关键点**：`job_id` 必填且需是合法 UUID；成功响应至少包含 `success`、`job_id`、`status`、`error_code`、`error_message`。
- **开发计划**：
  1. 在正式 REST 文档中保留目标契约。
  2. 标明缺失项：job registry、cancel 标记、执行器协同。
  3. 未通过专项评审前，不进入实现。
- **验收重点**：检查文档完整性，而不是接口可用性。
- **偏离/风险**：无实现，仅冻结阻塞原因。

### 3.19 `GET /api/v1/segments/status?segment=...`

- **所属/开发属性**：Master Admin HTTP；新增最小状态接口。
- **当前现状**：无 REST；可判断 segment 是否存在，但无 Mooncake 风格生命周期状态机。
- **目标行为**：当前仅支持“存在返回 `OK`；不存在返回 `404`”。
- **数据来源与依赖**：`GetAllSegmentInfo()` + `segment_id` 匹配。
- **开发计划**：
  1. 新增 handler，参数 `segment` 必填。
  2. 成功响应固定为 `success`、`segment`、`status`、`status_name`、`error_code`、`error_message`。
  3. 已存在的 `segment_id` 返回 `OK`；不存在或未匹配返回 `404`。
  4. 预留 `UNDEFINED` / `DRAINING` / `DRAINED` / `UNMOUNTING` 给后续真实状态机。
- **验收重点**：**不允许**用 `200 + UNDEFINED` 伪装不存在的 segment。
- **偏离/风险**：当前只实现最小状态集。

### 3.20 `GET /api/v1/capacity/block_usage`

- **所属/开发属性**：MemCache 扩展；新增统计接口。
- **当前现状**：无 REST；底层 total/used bytes 已可获得。
- **目标行为**：输出 GPU/CPU block 使用情况。
- **数据来源与依赖**：`MmcGlobalAllocator::GetUsedInfo(totalSize, usedSize)`；4KB 对齐规则。
- **开发计划**：
  1. 读取 HBM/DRAM 的 total/used bytes。
  2. 按 `block_size_bytes=4096` 换算 `total_blocks`、`used_blocks`、`free_blocks`、`usage_ratio`。
  3. 映射 `HBM -> gpu`、`DRAM -> cpu`。
  4. 若某类介质不存在，则对应字段返回 0，不报错。
- **验收重点**：字段齐全，单位明确，空介质场景不报错。
- **偏离/风险**：block 概念是 MemCache 当前 allocator 规则，不是 Mooncake 原生概念。

### 3.21 `GET /api/v1/capacity/pool_remaining`

- **所属/开发属性**：MemCache 扩展；新增统计接口。
- **当前现状**：无 REST；已有 per-segment `capacity/allocatedSize`。
- **目标行为**：输出每个 pool 的总量、已用量、剩余量和剩余比例。
- **数据来源与依赖**：`GetAllSegmentInfo()`；`pool_name = segment_id = rank-<rank>-<medium-lower>`。
- **开发计划**：
  1. 枚举全部 segment 信息。
  2. 计算 `remaining_bytes = capacity - allocatedSize`、`remaining_ratio = remaining_bytes / capacity`。
  3. 生成 `pools[]`，其中包含 `pool_name`、`medium`、`total_bytes`、`used_bytes`、`remaining_bytes`、`remaining_ratio`。
- **验收重点**：`pool_name` 与 `/get_all_segments` 中定义的 `segment_id` 规则保持一致。
- **偏离/风险**：无明显偏离。

### 3.22 `GET /api/v1/capacity/summary`

- **所属/开发属性**：MemCache 扩展；聚合摘要接口。
- **当前现状**：无 REST。
- **目标行为**：聚合输出 `block_usage` 和 `pool_remaining`。
- **数据来源与依赖**：依赖 `capacity/block_usage` 与 `capacity/pool_remaining`。
- **开发计划**：
  1. 先完成两个明细接口。
  2. 在 summary 中复用而不是重复实现核心聚合逻辑。
  3. 统一输出 `timestamp`、`block_usage`、`pool_remaining`。
- **验收重点**：先做明细，再做 summary。
- **偏离/风险**：无。

### 3.23 `GET /api/v1/efficiency/prefix_sharing`

- **所属/开发属性**：MemCache 扩展；新增统计接口。
- **当前现状**：无 REST；当前仓内没有真实数据源。
- **目标行为**：输出 `total_requests`、`prefix_hits`、`hit_rate`；数据源未就绪时允许返回 0 值结构。
- **数据来源与依赖**：需要上游 LMCache / vLLM 事件，或本项目新增前缀命中埋点。
- **开发计划**：
  1. 先冻结最终 schema。
  2. 若数据源未接入，落地 0 值结构并返回 `data_source_ready=false`、`degraded=true`。
  3. 后续有真实来源后切换到真实统计，不改 schema。
- **验收重点**：不得把占位值写成真实命中率。
- **偏离/风险**：当前最大风险是数据源来源未决，需要后续专项确认。

### 3.24 `GET /api/v1/efficiency/internal_fragmentation`

- **所属/开发属性**：MemCache 扩展；新增统计接口。
- **当前现状**：无 REST；当前只有 `allocatedSize_`，缺 `payload_bytes` 总和。
- **目标行为**：输出 `allocated_bytes`、`payload_bytes`、`fragmentation_bytes`、`fragmentation_ratio`。
- **数据来源与依赖**：现有 `allocated_bytes` 可取自 allocator；`payload_bytes` 需要新增统计来源。
- **开发计划**：
  1. 先冻结字段和计算口径。
  2. 在未补齐 `payload_bytes` 前，按降级策略返回 0 值结构。
  3. 数据源补齐后，按 `fragmentation_bytes = max(allocated_bytes - payload_bytes, 0)` 计算。
- **验收重点**：文档里必须写清当前缺口是 `payload_bytes`。
- **偏离/风险**：当前只能部分实现。

### 3.25 `GET /api/v1/efficiency/summary`

- **所属/开发属性**：MemCache 扩展；聚合摘要接口。
- **当前现状**：无 REST。
- **目标行为**：聚合 `prefix_sharing` 和 `internal_fragmentation`。
- **数据来源与依赖**：依赖两个 efficiency 明细接口。
- **开发计划**：
  1. 明细接口优先。
  2. summary 透传子项的 `data_source_ready` / `degraded` 状态。
  3. 任一子项未就绪时，summary 自身也要能表达降级状态。
- **验收重点**：summary 不是单独造数，必须复用明细口径。
- **偏离/风险**：依赖前置数据源缺口。

### 3.26 `GET /api/v1/analysis/alloc_free_latency`

- **所属/开发属性**：MemCache 扩展；新增统计接口。
- **当前现状**：无 REST；无 dedicated alloc/free latency 指标。
- **目标行为**：输出 allocate/free 的 `avg/p50/p95/p99/max`。
- **数据来源与依赖**：需要在 `MmcBlobAllocator::Alloc/Release` 或等价路径新增耗时采样与窗口聚合。
- **开发计划**：
  1. 先冻结最终 schema。
  2. 在未接入真实采样前，返回 0 值结构和降级标志。
  3. 后续补窗口聚合与 percentile 计算。
- **验收重点**：字段层级和单位 `us` 必须固定。
- **偏离/风险**：当前完全缺数据源。

### 3.27 `GET /api/v1/analysis/swap_bandwidth`

- **所属/开发属性**：MemCache 扩展；新增统计接口。
- **当前现状**：无 REST；无明确 swap bandwidth 数据源。
- **目标行为**：输出 `swap_in_bytes_per_sec`、`swap_out_bytes_per_sec`、`peak_bytes_per_sec`。
- **数据来源与依赖**：需要先冻结 swap 边界，再在 BM copy / UBS IO / tier 迁移路径统计字节数与方向。
- **开发计划**：
  1. 先冻结 schema 和带宽单位。
  2. 数据源未决前，返回 0 值结构和降级标志。
  3. 待定义完成后再接入真实统计。
- **验收重点**：正式文档里必须写明这是“边界未冻结的占位接口”。
- **偏离/风险**：当前主要风险是“swap”定义未达成一致。

### 3.28 `GET /api/v1/analysis/transfer_latency`

- **所属/开发属性**：MemCache 扩展；新增统计接口。
- **当前现状**：无 REST；ptracer 可作为部分近邻来源。
- **目标行为**：输出 `avg_us`、`p50_us`、`p95_us`、`p99_us`、`max_us`。
- **数据来源与依赖**：`ptracer` 中 `TP_MMC_META_*`、`TP_MMC_LOCAL_*`、`TP_SMEM_BM_*`、`TP_MMC_CLIENT_*` 等样本的统一归类与聚合。
- **开发计划**：
  1. 先冻结 schema。
  2. 初始版本可先按降级策略落地。
  3. 后续基于 ptracer 做统一 transfer 样本聚合。
  4. 明确 transfer 样本边界后再切换到真实统计。
- **验收重点**：不要直接把 `/metrics/ptracer` 原始文本透传成最终接口。
- **偏离/风险**：当前样本集合边界仍待补充设计。

### 3.29 `GET /api/v1/analysis/summary`

- **所属/开发属性**：MemCache 扩展；聚合摘要接口。
- **当前现状**：无 REST。
- **目标行为**：聚合 `alloc_free_latency`、`swap_bandwidth`、`transfer_latency` 三类分析结果。
- **数据来源与依赖**：依赖三个 analysis 明细接口。
- **开发计划**：
  1. 明细接口全部先完成 schema 冻结。
  2. summary 统一透传各子项数据和降级状态。
  3. 任一子项未就绪时，summary 也必须可审计地表达未就绪原因。
- **验收重点**：summary 必须复用子接口口径，不得自定义另一套统计。
- **偏离/风险**：受 alloc/free 和 swap 数据源缺口影响较大。

### 3.30 `GET /api/v1/observability/summary`

- **所属/开发属性**：MemCache 扩展；聚合摘要接口，且必须最后实现。
- **当前现状**：无 REST。
- **目标行为**：统一输出 `capacity`、`efficiency`、`analysis` 三类摘要。
- **数据来源与依赖**：依赖 `capacity/summary`、`efficiency/summary`、`analysis/summary`。
- **开发计划**：
  1. 严格放在三个子域 summary 完成之后。
  2. 聚合输出 `timestamp`、`capacity`、`efficiency`、`analysis`。
  3. 对未就绪子域保留结构，并透传 `data_source_ready` / `degraded` 状态。
- **验收重点**：不能跳过前置接口直接先做总摘要。
- **偏离/风险**：如果前置 summary 没有统一 schema，这个接口会失控，因此必须最后实现。

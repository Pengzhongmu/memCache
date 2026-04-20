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

##### 接口URL
```
GET /metadata?key=...
```

##### 功能描述
- 读取 metadata key 对应的原始元数据值并原样返回。
- 所属/开发属性：Metadata HTTP；新增 REST 包装。
- 当前现状：当前 MemCache 未提供该 REST；Mooncake 侧为原样返回元数据 value。

##### 请求方法
GET

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| key | string | 是 | 元数据 key（来源：请求 query） |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| 原始 value | 直接返回存入的元数据原文，不重组 JSON | Mooncake `HttpMetadataServer`；本计划复用 `ConfigStore::Get()` 原样输出 |
| `metadata not found` | 指定 key 不存在 | Mooncake 固定文本 |
| `Missing key parameter` | `key` 缺失或为空 | Mooncake 固定文本 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/metadata?key=mooncake/rpc_meta/node01"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：原样返回元数据 value；现有示例为一段 JSON 文本。
- 失败：`metadata not found`、`Missing key parameter`。
- 状态码：计划对齐 400/404/500。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
{"ip_or_host_name":"node01","rpc_port":0}
```

##### 返回失败示例
```text
metadata not found
```
```text
Missing key parameter
```

##### 和 Mooncake 对比
- 接口级兼容，保持原样 value 返回。
- 当前 MemCache 无现成 REST，需要补 HTTP 层 `confStore_` 持有。
- 不重新包装返回体。

##### 数据来源和开发步骤
- 数据来源/依赖：`ConfigStore::Get(key, value, 0)`；HTTP 层需要持有 `StorePtr`。
- 开发步骤：补 `confStore_` 注入、解析 `key`、原样返回 value、对齐 400/404/500。
- 验收重点：不重新包装返回体，成功态保持原文。

### 3.2 `PUT /metadata?key=...`

##### 接口URL
```
PUT /metadata?key=...
```

##### 功能描述
- 写入或覆盖 metadata 值，并对 `rpc_meta` 相关重复 key 做保护。
- 所属/开发属性：Metadata HTTP；新增 REST 包装。
- 当前现状：当前 MemCache 未提供该 REST；Mooncake 侧允许原始 body 写入，并对包含 `rpc_meta` 的重复 key 做保护。

##### 请求方法
PUT

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| key | string | 是 | 元数据 key（来源：请求 query） |
| body | JSON/string | 是 | 原始写入内容（来源：请求 body） |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `metadata updated` | 写入或覆盖成功 | Mooncake 固定文本 |
| `Duplicate rpc_meta key not allowed` | key 字符串包含 `rpc_meta` 且该 key 已存在时拒绝重复写入 | Mooncake 固定文本；重复保护是“包含”而非前缀 |
| `Missing key parameter` | `key` 缺失或为空 | Mooncake 固定文本 |

##### CURL请求示例
```bash
curl -X PUT "http://127.0.0.1:8000/metadata?key=mooncake/rpc_meta/node01" \
  -H "Content-Type: application/json" \
  --data-binary '{"ip_or_host_name":"node01","rpc_port":0}'
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：固定文本 `metadata updated`。
- 失败：`Duplicate rpc_meta key not allowed`、`Missing key parameter`。
- 状态码：计划对齐 400/404/500。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
metadata updated
```

##### 返回失败示例
```text
Duplicate rpc_meta key not allowed
```
```text
Missing key parameter
```

##### 和 Mooncake 对比
- 需要与 Mooncake 语义保持一致，特别是 `rpc_meta` 的 substring 重复保护。
- 当前 MemCache 无现成实现，需复用 `/metadata` 注入方案。

##### 数据来源和开发步骤
- 数据来源/依赖：`ConfigStore::Get` + `ConfigStore::Set`；HTTP 层需持有 `StorePtr`。
- 开发步骤：复用 `/metadata` 注入方案，按包含 `rpc_meta` 的条件做重复保护。
- 验收重点：重复保护必须是 substring contains `rpc_meta`。

### 3.3 `DELETE /metadata?key=...`

##### 接口URL
```
DELETE /metadata?key=...
```

##### 功能描述
- 按 key 删除 metadata，并返回固定文本结果。
- 所属/开发属性：Metadata HTTP；新增 REST 包装。
- 当前现状：当前 MemCache 未提供该 REST；Mooncake 侧为按 key 删除并返回固定文本。

##### 请求方法
DELETE

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| key | string | 是 | 元数据 key（来源：请求 query） |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `metadata deleted` | 删除成功 | Mooncake 固定文本 |
| `metadata not found` | 指定 key 不存在 | Mooncake 固定文本 |
| `Missing key parameter` | `key` 缺失或为空 | Mooncake 固定文本 |

##### CURL请求示例
```bash
curl -X DELETE "http://127.0.0.1:8000/metadata?key=mooncake/rpc_meta/node01"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：固定文本 `metadata deleted`。
- 失败：`metadata not found`、`Missing key parameter`。
- 状态码：计划对齐 200/404/500。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
metadata deleted
```

##### 返回失败示例
```text
metadata not found
```
```text
Missing key parameter
```

##### 和 Mooncake 对比
- 需与 Mooncake 的删除语义保持一致。
- 当前无现成 REST，需要补 `/metadata` 注入方案。

##### 数据来源和开发步骤
- 数据来源/依赖：`ConfigStore::Remove(key)`；HTTP 层需要持有 `StorePtr`。
- 开发步骤：复用 `/metadata` 注入方案，映射 200/404/500。
- 验收重点：成功/不存在的文本响应要固定。

### 3.4 `GET /health`

##### 接口URL
```
GET /health
```

##### 功能描述
- 提供统一健康检查，融合 Metadata 与 Admin 的健康语义。
- 所属/开发属性：Metadata/Admin 统一接口；改造现有接口。
- 当前现状：当前 MemCache 物理上只有一个 `/health`，但实现仍是纯文本 `OK\n`；计划目标是单端口统一 JSON。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `status` | 健康状态，冻结为 `ok` / `degraded` / `error` | 本计划统一 JSON 健康口径 |
| `role` | 本机角色，基于 HA 状态导出 | `haEnable` + `isLeader_` |
| `ha_state` | HA 运行态 | `leaderElection_` / service ready |
| `service_ready` | HTTP 与服务是否就绪 | `MmcMetaService::Start()` / `StartHttpServer()` |
| `leader_address` | leader 地址；当前计划以 `discoveryURL` 近似 | `discoveryURL` |
| `view_version` | 视图版本；保留/可选，当前 MemCache 数据源缺失 | 未来只读 getter / 领导视图 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/health"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功/失败：统一 JSON。
- 状态码：待按实现冻结；目前计划以统一 JSON 健康口径输出。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{
  "status": "ok",
  "role": "leader",
  "ha_state": "serving",
  "service_ready": true,
  "leader_address": "127.0.0.1:50051"
}
```

##### 返回失败示例
```json
{
  "status": "error",
  "role": "standby",
  "ha_state": "starting",
  "service_ready": false
}
```

##### 和 Mooncake 对比
- 只保留一个物理 `/health`，并放弃 Mooncake Metadata 纯文本 `OK` 版本。
- `service_ready` 合并 Metadata 健康语义。
- 当前实现仍是纯文本，存在明确偏离。

##### 数据来源和开发步骤
- 数据来源/依赖：`MmcMetaService::Start()`、`StartHttpServer()`、HTTP server 监听态、`config_.haEnable`、`leaderElection_`、`discoveryURL`。
- 开发步骤：补只读 getter、注入 HA/config/ready 信息、修正 ready 判定。
- 验收重点：只保留一个物理 `/health`，并切换为统一 JSON。

### 3.5 `GET /metrics`

##### 接口URL
```
GET /metrics
```

##### 功能描述
- 暴露 Prometheus 文本指标，保留现有抓取方式。
- 所属/开发属性：Master Admin HTTP；保留并补齐说明。
- 当前现状：当前 MemCache 已暴露 Prometheus 文本；当前指标名包含 `memcache_alloc_operations_total`、`memcache_remove_operations_total`、`memcache_get_operations_total`、`memcache_evict_operations_total`、`memcache_stored_keys`。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `memcache_alloc_operations_total` | 分配次数 | `MmcMetaMetricManager::allocCounter_` |
| `memcache_remove_operations_total` | 删除次数 | `removeCounter_` |
| `memcache_get_operations_total` | 查询次数 | `getCounter_` |
| `memcache_evict_operations_total` | 驱逐次数 | `evictCounter_` |
| `memcache_stored_keys` | 当前 key 数 | `keyCountGauge_` |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/metrics"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：Prometheus exposition 文本。
- 失败：`Internal server error`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
# HELP memcache_alloc_operations_total Total number of allocation operations
# TYPE memcache_alloc_operations_total counter
memcache_alloc_operations_total 68
# HELP memcache_remove_operations_total Total number of remove operations
# TYPE memcache_remove_operations_total counter
memcache_remove_operations_total 0
```

##### 返回失败示例
```text
Internal server error
```

##### 和 Mooncake 对比
- 保留现有能力，不做功能性偏离。
- 需说明部分指标可能仅注册未真实更新。

##### 数据来源和开发步骤
- 数据来源/依赖：`MmcMetaMetricManager::GetPrometheusSummary()`。
- 开发步骤：保留 Prometheus exposition，补齐 header 和说明。
- 验收重点：Prometheus 文本仍可直接抓取。

### 3.6 `GET /metrics/summary`

##### 接口URL
```
GET /metrics/summary
```

##### 功能描述
- 输出固定单行摘要，方便排障。
- 所属/开发属性：Master Admin HTTP；改造现有接口。
- 当前现状：当前 MemCache 仍是多行文本；计划目标改为固定单行摘要，方便排障。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `status` | 单行摘要状态 | 本计划统一摘要口径 |
| `role` | 当前角色 | `haEnable` + `isLeader_` |
| `ha_state` | HA 运行态 | `leaderElection_` / service ready |
| `service_ready` | 服务是否就绪 | `MmcMetaService::Start()` / `StartHttpServer()` |
| `alloc_operations` | 分配次数 | `MmcMetaMetricManager::GetSummary()` |
| `remove_operations` | 删除次数 | 同上 |
| `get_operations` | 查询次数 | 同上 |
| `evict_operations` | 驱逐次数 | 同上 |
| `stored_keys` | 当前 key 数 | `keyCountGauge_` |
| `leader_address` | leader 地址 | `discoveryURL` |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/metrics/summary"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：单行文本摘要。
- 失败：`Internal server error`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
status=ok role=leader ha_state=serving service_ready=true alloc_operations=68 remove_operations=0 get_operations=68 evict_operations=0 stored_keys=0 leader_address=127.0.0.1:50051
```

##### 返回失败示例
```text
Internal server error
```

##### 和 Mooncake 对比
- 与 Mooncake `master={...}, ha={...}` 形态不同，属于显式偏离。
- 仍保留 HA/metrics 核心信息，但压缩为单行。

##### 数据来源和开发步骤
- 数据来源/依赖：`MmcMetaMetricManager::GetSummary()`、HA/config、service ready 状态。
- 开发步骤：改为单行输出，键顺序固定，与 `/health` 共用状态映射。
- 验收重点：必须单行、固定键顺序。

### 3.7 `GET /metrics/ptracer`

##### 接口URL
```
GET /metrics/ptracer
```

##### 功能描述
- 输出 ptracer 文本，作为 MemCache 专属扩展保留。
- 所属/开发属性：MemCache 专属扩展；保留现有接口。
- 当前现状：当前 MemCache 已存在，输出 ptracer 文本。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `TIME` | 打点时间 | `ptracer_get_all_tp_string()` 输出 |
| `NAME` | 打点名称 | 同上 |
| `BEGIN/GOOD_END/BAD_END/ON_FLY` | 打点计数 | 同上 |
| `MIN(us)` / `MAX(us)` / `AVG(us)` / `TOTAL(us)` | 耗时统计 | 同上 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/metrics/ptracer"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：ptracer 聚合文本。
- 失败：`Internal server error`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
TIME                   NAME                                    BEGIN          GOOD_END       BAD_END        ON_FLY         MIN(us)        MAX(us)        AVG(us)        TOTAL(us)
2026-01-05 14:57:03    TP_MMC_META_GET                         8              8              0              0              14.820         62.020         31.398         251.180
```

##### 返回失败示例
```text
Internal server error
```

##### 和 Mooncake 对比
- 这是 MemCache 专属扩展，不做 Mooncake 对齐。
- `ptracer` 可供后续 `transfer_latency` 复用。

##### 数据来源和开发步骤
- 数据来源/依赖：`ptracer_init()`、`ptracer_get_all_tp_string()`。
- 开发步骤：保持现有导出能力，并说明可供 `transfer_latency` 复用。
- 验收重点：`ENABLE_PTRACER` 打开且初始化成功时可返回聚合字符串。

### 3.8 `GET /role`

##### 接口URL
```
GET /role
```

##### 功能描述
- 导出本机 HA 角色，固定为 leader / standby。
- 所属/开发属性：Master Admin HTTP；新增 REST 包装。
- 当前现状：当前 MemCache 无该 REST；底层仅有 `haEnable` 和 `isLeader_`。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `leader` | HA 关闭或本机为 leader 时的角色输出 | `haEnable` + `isLeader_` |
| `standby` | HA 开启且本机非 leader 时的角色输出 | 同上 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/role"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：单行文本 `leader` 或 `standby`。
- 失败：`Internal server error`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
leader
```
```text
standby
```

##### 返回失败示例
```text
Internal server error
```

##### 和 Mooncake 对比
- 本地简化规则为 `haEnable=false -> leader`，不是 Mooncake 原生角色语义。
- 不引入 `unknown`。

##### 数据来源和开发步骤
- 数据来源/依赖：`config_.haEnable`、`MmcMetaServiceLeaderElection::isLeader_`；需新增只读 getter。
- 开发步骤：导出 HA 状态并固定映射，不引入 `unknown`。
- 验收重点：文本响应固定。

### 3.9 `GET /ha_status`

##### 接口URL
```
GET /ha_status
```

##### 功能描述
- 输出收敛后的 HA 状态三态：starting / serving / standby。
- 所属/开发属性：Master Admin HTTP；新增 REST 包装。
- 当前现状：当前 MemCache 无该 REST；目标只保留收敛后的三态。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `starting` | 服务未就绪 | `service_ready=false` |
| `serving` | 服务已就绪且角色为 leader | `service_ready=true && role=leader` |
| `standby` | 服务已就绪且角色为 standby | `service_ready=true && role=standby` |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/ha_status"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：单行文本三态之一。
- 失败：`Internal server error`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
starting
```
```text
serving
```
```text
standby
```

##### 返回失败示例
```text
Internal server error
```

##### 和 Mooncake 对比
- 显式收敛到三种状态。
- 不伪造 `candidate/recovering/catching_up/leader_warmup`。

##### 数据来源和开发步骤
- 数据来源/依赖：`haEnable`、`isLeader_`、service ready 状态。
- 开发步骤：复用 `/role` 的状态导出能力并收敛到三态。
- 验收重点：不伪造 `candidate/recovering/catching_up/leader_warmup`。

### 3.10 `GET /leader`

##### 接口URL
```
GET /leader
```

##### 功能描述
- 输出 leader 观测结果的最小语义接口。
- 所属/开发属性：Master Admin HTTP；新增最小语义接口。
- 当前现状：当前 MemCache 无该 REST；Mooncake 侧没有 `role` 字段，只有 leader 观测结果。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `present` | 是否已观测到 leader | `BuildLeaderJson()` / 本计划 leader 观测结果 |
| `leader_address` | leader 地址；仅 `present=true` 时出现 | `discoveryURL` 或 leader view |
| `view_version` | leader 视图版本；可选 | leader view |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/leader"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON，对应 `present=false` 或 `present=true` 两种形态。
- 失败：`Internal server error`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"present": false}
```
```json
{"present": true, "leader_address": "127.0.0.1:50051", "view_version": 1}
```

##### 返回失败示例
```text
Internal server error
```

##### 和 Mooncake 对比
- 语义上仅能近似 leader view，和 Mooncake 的“观测到 leader view”不完全一致。
- 响应中不能出现 `role` 字段。

##### 数据来源和开发步骤
- 数据来源/依赖：`haEnable`、`isLeader_`、`discoveryURL`。
- 开发步骤：复用角色判断，leader 时返回地址；未观测到则只返回 `present=false`。
- 验收重点：响应中不能出现 `role` 字段。

### 3.11 `GET /query_key?key=...`

##### 接口URL
```
GET /query_key?key=...
```

##### 功能描述
- 查询单个 key，并改为行式输出的降级结果。
- 所属/开发属性：Master Admin HTTP；改造现有接口。
- 当前现状：当前 MemCache 已存在，但返回整块 JSON 且会在缺 `key` 时返回 `400 Missing 'key' parameter`；Mooncake 当前 handler 不做 HTTP 层缺参 400。

##### 请求方法
GET

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| key | string | 是 | 待查询 key（来源：请求 query） |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `size` | 对象大小 | `MemObjQueryInfo::size_` |
| `rank` | 副本所在 rank | `blobRanks_[]` |
| `medium` | 介质类型 | `blobTypes_[] -> MediumTypeToString()` |
| `valid` | 查询结果是否有效 | `MemObjQueryInfo::valid_` |
| `Key not found` | key 不存在 | 当前查询链路的 404 文本 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/query_key?key=key_a"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：逐行文本输出（当前目标为行式输出）。
- 失败：`Key not found`、`Internal server error`、`service plane is not active`。
- 状态码：按 Mooncake 口径去掉 HTTP 层缺参 400；其余待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
{"size":100,"rank":0,"medium":"HBM","valid":true}
{"size":100,"rank":1,"medium":"DRAM","valid":true}
```

##### 返回失败示例
```text
Key not found
```
```text
Internal server error
```
```text
service plane is not active
```

##### 和 Mooncake 对比
- 需要把当前 MemCache 的整块 JSON 改为逐行输出，属于明确降级映射。
- 不输出 `buffer_address_`、`protocol_`、`transport_endpoint_`。
- 需按 Mooncake 口径去掉 HTTP 层缺参 400。

##### 数据来源和开发步骤
- 数据来源/依赖：`MmcMetaManager::Query()`；`MemObjQueryInfo`。
- 开发步骤：把整块 JSON 改为逐行输出，仅保留降级字段；不输出 `buffer_address_`、`protocol_`、`transport_endpoint_`。
- 验收重点：行式输出优先；按 Mooncake 口径去掉 HTTP 层缺参 400。

### 3.12 `GET /batch_query_keys?keys=...`

##### 接口URL
```
GET /batch_query_keys?keys=...
```

##### 功能描述
- 批量查询多个 key，复用 BatchQuery RPC。
- 所属/开发属性：Master Admin HTTP；新增 REST 包装。
- 当前现状：当前 MemCache 无该 REST，但已有 BatchQuery RPC。

##### 请求方法
GET

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| keys | string | 是 | 逗号分隔的 key 列表（来源：请求 query） |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 批量查询是否成功 | 统一错误结构 |
| `data{}` | 按 key 映射的查询结果对象 | BatchQuery RPC |
| `ok` | 单 key 查询是否成功 | BatchQuery RPC |
| `values[]` | 单 key 的行式结果，字段降级为 `/query_key` 口径 | `/query_key` 映射 |
| `size` / `rank` / `medium` / `valid` | 单 key 的降级字段集 | `/query_key` 口径 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/batch_query_keys?keys=key_a,key_b"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：JSON，包含 `success=true` 和 `data` 映射。
- 失败：`Missing keys parameter`、`key contains comma`、`batch query failed`。
- 状态码：`400` / `500` 已在现有示例中体现。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{
  "success": true,
  "data": {
    "key_a": {"ok": true, "values": [{"size": 100, "rank": 0, "medium": "HBM", "valid": true}]},
    "key_b": {"ok": false, "values": [{"size": 0, "rank": 0, "medium": "DRAM", "valid": false}]}
  }
}
```

##### 返回失败示例
```json
{"success": false, "error_code": 400, "error_message": "Missing keys parameter"}
```
```json
{"success": false, "error_code": 400, "error_message": "key contains comma"}
```
```json
{"success": false, "error_code": 500, "error_message": "batch query failed"}
```

##### 和 Mooncake 对比
- 通过 BatchQuery RPC 实现，输出与 `/query_key` 同源的降级字段。
- `key` 中含逗号是工程化限制，需要冻结。

##### 数据来源和开发步骤
- 数据来源/依赖：`HandleBatchQuery()` -> `MmcMetaMgrProxy::BatchQuery()` -> `MmcMetaManager::Query()`。
- 开发步骤：新增 HTTP handler，复用 batch query RPC，输出与 `/query_key` 同源的降级字段。
- 验收重点：每个 key 的 `values` 形态要与 `/query_key` 保持一致。

### 3.13 `GET /get_all_keys`

##### 接口URL
```
GET /get_all_keys
```

##### 功能描述
- 返回当前全部 key 列表，保持逐行文本输出。
- 所属/开发属性：Master Admin HTTP；保留并补错误口径。
- 当前现状：当前 MemCache 已存在，且基本就是逐行文本输出。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| 每行一个 key | 返回当前全部 key 列表 | `MmcMetaManager::GetAllKeys()` |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/get_all_keys"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：逐行文本 key 列表。
- 失败：`Internal server error`。
- 状态码：计划补齐 500/503 口径说明。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
key_2
key_1
```

##### 返回失败示例
```text
Internal server error
```

##### 和 Mooncake 对比
- 基本兼容，无明显偏离。
- 不要回退成 JSON 数组。

##### 数据来源和开发步骤
- 数据来源/依赖：`MmcMetaManager::GetAllKeys()`。
- 开发步骤：保持逐行文本输出，并补齐 500/503 的口径说明。
- 验收重点：不要回退成 JSON 数组。

### 3.14 `GET /get_all_segments`

##### 接口URL
```
GET /get_all_segments
```

##### 功能描述
- 枚举所有 segment，并改为逐行 `segment_id` 输出。
- 所属/开发属性：Master Admin HTTP；改造现有接口。
- 当前现状：当前 MemCache 返回 JSON 数组；目标改为逐行 `segment_id`。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| 每行一个 `segment_id` | 逐行输出段标识 | `MmcMetaManager::GetAllSegmentInfo()` -> `MmcGlobalAllocator::GetAllSegmentInfo()` |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/get_all_segments"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：逐行文本 `segment_id`。
- 失败：`service plane is not active`、`Failed to get all segments`。
- 状态码：`503` 已在失败示例中体现。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
rank-0-hbm
rank-1-hbm
rank-0-dram
rank-1-dram
```

##### 返回失败示例
```json
{"success": false, "error_code": 503, "error_message": "service plane is not active"}
```
```text
Failed to get all segments
```

##### 和 Mooncake 对比
- `segment_id` 是本项目定义，需与当前 JSON 输出明确区分。
- 不能再返回完整 JSON 数组。

##### 数据来源和开发步骤
- 数据来源/依赖：`MmcMetaManager::GetAllSegmentInfo()` -> `MmcGlobalAllocator::GetAllSegmentInfo()`。
- 开发步骤：保留底层枚举逻辑，重写 handler 为文本行式输出。
- 验收重点：不能再返回完整 JSON 数组。

### 3.15 `GET /query_segment?segment=...`

##### 接口URL
```
GET /query_segment?segment=...
```

##### 功能描述
- 查询单个 segment 的容量信息，并按文本行输出。
- 所属/开发属性：Master Admin HTTP；新增 REST 包装。
- 当前现状：当前 MemCache 无该 REST；Mooncake 侧没有 HTTP 层缺参 400，直接按 query `segment` 查询。

##### 请求方法
GET

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| segment | string | 是 | segment 标识（来源：请求 query） |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| 第 1 行 `segment-id` | 被查询的 segment 标识 | 请求参数 `segment` |
| `Used(bytes)` | 已用容量 | `GetAllSegmentInfo()` 匹配结果 |
| `Capacity(bytes)` | 总容量 | `GetAllSegmentInfo()` 匹配结果 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/query_segment?segment=rank-0-hbm"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：逐行文本。
- 失败：`Failed to query segment`、`Internal server error`。
- 状态码：不额外引入缺参 `400`。
- Content-Type：待按实现冻结。

##### 返回成功示例
```text
rank-0-hbm
Used(bytes): 368640
Capacity(bytes): 5368709120
```

##### 返回失败示例
```text
Failed to query segment
```
```text
Internal server error
```

##### 和 Mooncake 对比
- 当前项目仍沿用 `segment_id` 语义，与 Mooncake 线下 segment 名可能不同。
- 不额外引入缺参 `400`。

##### 数据来源和开发步骤
- 数据来源/依赖：`GetAllSegmentInfo()`；按统一 `segment_id` 规则匹配。
- 开发步骤：枚举全部 segment 信息并输出文本行，错误时返回固定文案。
- 验收重点：不额外引入缺参 `400`。

### 3.16 `POST /api/v1/drain_jobs`

##### 接口URL
```
POST /api/v1/drain_jobs
```

##### 功能描述
- 创建 drain job；当前只冻结契约，不进入实现。
- 所属/开发属性：Master Admin HTTP；冻结契约与阻塞原因。
- 当前现状：当前 MemCache 无 drain job registry / scheduler / 持久化状态存储。

##### 请求方法
POST

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| segments | array[string] | 是 | 源 segment 列表（来源：Mooncake 已确认契约） |
| target_segments | array[string] | 是 | 目标 segment 列表（来源：Mooncake 已确认契约） |
| max_concurrency | integer | 是 | 并发度（来源：Mooncake 已确认契约） |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 创建是否成功 | `HttpCreateDrainJobResponse` |
| `job_id` | 新建 job 的 UUID 字符串 | `UuidToString(result.value())` |
| `status` | 新建 job 状态 | 成功时固定 `CREATED` |
| `error_code` / `error_message` | 统一错误体 | 统一错误结构 |

##### CURL请求示例
```bash
curl -X POST "http://127.0.0.1:8000/api/v1/drain_jobs" \
  -H "Content-Type: application/json" \
  -d '{"segments":["segment-a"],"target_segments":[],"max_concurrency":4}'
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：JSON。
- 失败：`service plane is not active`、`Invalid JSON body: <parser detail>`。
- 状态码：`-1011`、`-600` 已在失败示例中体现；其余待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"success": true, "job_id": "123456789-987654321", "status": "CREATED", "error_code": 0, "error_message": ""}
```

##### 返回失败示例
```json
{"success": false, "error_code": -1011, "error_message": "service plane is not active"}
```
```json
{"success": false, "error_code": -600, "error_message": "Invalid JSON body: <parser detail>"}
```

##### 和 Mooncake 对比
- 当前仅有 `CopyBlob/MoveBlob/ReplicateBlob` 原语，缺任务级控制面。
- 当前 MemCache 无对应子系统，先冻结契约。

##### 数据来源和开发步骤
- 数据来源/依赖：scheduler / registry / 持久化，当前均缺失。
- 开发步骤：先冻结完整契约与阻塞原因，不进入实现。
- 验收重点：文档中必须保留完整方法、路径和字段。

### 3.17 `GET /api/v1/drain_jobs/query?job_id=...`

##### 接口URL
```
GET /api/v1/drain_jobs/query?job_id=...
```

##### 功能描述
- 查询 drain job 状态；当前只冻结契约。
- 所属/开发属性：Master Admin HTTP；冻结契约与阻塞原因。
- 当前现状：当前 MemCache 无 job registry / status 存储 / 查询 API。

##### 请求方法
GET

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| job_id | string | 是 | 目标 job ID（来源：请求 query） |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `job_id` | 被查询 job 的 ID | `UuidToString(job.id)` |
| `type` / `type_name` | job 类型 | `job.type` / `EnumToString(job.type)` |
| `status` / `status_name` | job 状态 | `job.status` / `EnumToString(job.status)` |
| `created_at_ms_epoch` | 创建时间 | `job.created_at_ms_epoch` |
| `last_updated_at_ms_epoch` | 最近更新时间 | `job.last_updated_at_ms_epoch` |
| `segments` | 关联源 segment 列表 | `job.segments` |
| `succeeded_units` / `failed_units` / `blocked_units` / `active_units` | 迁移单元计数 | `job.*_units` |
| `migrated_bytes` | 已迁移字节数 | `job.migrated_bytes` |
| `message` | job 文本消息 | `job.message` |
| `error_code` / `error_message` | 统一错误体 | 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/drain_jobs/query?job_id=123456789-987654321"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：JSON。
- 失败：`Missing or invalid job_id`、`JOB_NOT_FOUND`、`service plane is not active`。
- 状态码：`-600`、`-1402`、`-1011` 已在失败示例中体现；其余待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"success": true, "job_id": "123456789-987654321", "type": 0, "type_name": "DRAIN", "status": 0, "status_name": "CREATED", "created_at_ms_epoch": 0, "last_updated_at_ms_epoch": 0, "segments": ["segment-a"], "succeeded_units": 0, "failed_units": 0, "blocked_units": 0, "active_units": 0, "migrated_bytes": 0, "message": "", "error_code": 0, "error_message": ""}
```

##### 返回失败示例
```json
{"success": false, "error_code": -600, "error_message": "Missing or invalid job_id"}
```
```json
{"success": false, "error_code": -1402, "error_message": "JOB_NOT_FOUND"}
```
```json
{"success": false, "error_code": -1011, "error_message": "service plane is not active"}
```

##### 和 Mooncake 对比
- 当前仅文档冻结，无实现。
- 需要保留完整字段，不可简略占位。

##### 数据来源和开发步骤
- 数据来源/依赖：job status 存储与查询 API，当前缺失。
- 开发步骤：冻结字段清单和状态码范围，待专项设计补齐后再编码。
- 验收重点：必须保留完整字段，而不是简略占位。

### 3.18 `POST /api/v1/drain_jobs/cancel?job_id=...`

##### 接口URL
```
POST /api/v1/drain_jobs/cancel?job_id=...
```

##### 功能描述
- 取消 drain job；当前只冻结契约。
- 所属/开发属性：Master Admin HTTP；冻结契约与阻塞原因。
- 当前现状：当前 MemCache 无可取消 runtime，也无 cancel 控制面。

##### 请求方法
POST

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| job_id | string | 是 | 待取消 job ID（来源：请求 query） |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `job_id` | 被取消 job 的 ID | `UuidToString(job_id)` |
| `status` | 取消后的状态 | 成功时固定 `CANCELED` |
| `error_code` / `error_message` | 统一错误体 | 统一错误结构 |

##### CURL请求示例
```bash
curl -X POST "http://127.0.0.1:8000/api/v1/drain_jobs/cancel?job_id=123456789-987654321"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：JSON。
- 失败：`Missing or invalid job_id`、`JOB_NOT_FOUND`、`UNAVAILABLE_IN_CURRENT_STATUS`。
- 状态码：`-600`、`-1402`、`-1010` 已在失败示例中体现；其余待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"success": true, "job_id": "123456789-987654321", "status": "CANCELED", "error_code": 0, "error_message": ""}
```

##### 返回失败示例
```json
{"success": false, "error_code": -600, "error_message": "Missing or invalid job_id"}
```
```json
{"success": false, "error_code": -1402, "error_message": "JOB_NOT_FOUND"}
```
```json
{"success": false, "error_code": -1010, "error_message": "UNAVAILABLE_IN_CURRENT_STATUS"}
```

##### 和 Mooncake 对比
- 无实现，仅冻结阻塞原因。
- 需要 job registry / cancel 标记 / 执行器协同。

##### 数据来源和开发步骤
- 数据来源/依赖：job registry / cancel 标记 / 执行器协同，当前均缺失。
- 开发步骤：冻结契约、标明缺失项，未通过专项评审前不实现。
- 验收重点：检查文档完整性，而不是接口可用性。

### 3.19 `GET /api/v1/segments/status?segment=...`

##### 接口URL
```
GET /api/v1/segments/status?segment=...
```

##### 功能描述
- 查询 segment 最小状态集，先实现存在性判断。
- 所属/开发属性：Master Admin HTTP；新增最小状态接口。
- 当前现状：当前 MemCache 无该 REST；但可复用 `GetAllSegmentInfo()` 判断存在性。

##### 请求方法
GET

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| segment | string | 是 | 待查询 segment（来源：请求 query） |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `segment` | 被查询的 segment | 请求参数 |
| `status` / `status_name` | segment 生命周期状态 | `GetAllSegmentInfo()` 与后续状态机 |
| `success` | 是否成功 | 统一错误结构 |
| `error_code` / `error_message` | 失败原因 | 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/segments/status?segment=rank-0-hbm"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：JSON。
- 失败：`Missing segment query parameter`、`SEGMENT_NOT_FOUND`。
- 状态码：`INVALID_PARAMS`、`SEGMENT_NOT_FOUND` 已在失败示例中体现；其余待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"success": true, "segment": "rank-0-hbm", "status": 1, "status_name": "OK", "error_code": 0, "error_message": ""}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INVALID_PARAMS", "error_message": "Missing segment query parameter"}
```
```json
{"success": false, "error_code": "SEGMENT_NOT_FOUND", "error_message": "SEGMENT_NOT_FOUND"}
```

##### 和 Mooncake 对比
- 当前只实现最小状态集。
- 不允许用 `200 + UNDEFINED` 伪装不存在的 segment。

##### 数据来源和开发步骤
- 数据来源/依赖：`GetAllSegmentInfo()` + `segment_id` 匹配。
- 开发步骤：先做存在性判断，再逐步接入更完整状态机。
- 验收重点：不允许用 `200 + UNDEFINED` 伪装不存在的 segment。

### 3.20 `GET /api/v1/capacity/block_usage`

##### 接口URL
```
GET /api/v1/capacity/block_usage
```

##### 功能描述
- 统计 HBM/DRAM 的 block 使用情况。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST，但底层 `GetUsedInfo()` 已可取 total/used bytes。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `gpu` / `cpu` | 分介质 block 使用情况 | `HBM -> gpu`、`DRAM -> cpu` |
| `total_blocks` | 总 block 数 | `GetUsedInfo()` + `block_size_bytes=4096` |
| `used_blocks` | 已用 block 数 | 同上 |
| `free_blocks` | 剩余 block 数 | 同上 |
| `usage_ratio` | 使用率 | 同上 |
| `data_source_ready` | 数据源是否就绪 | 本计划统一统计口径 |
| `degraded` | 是否降级 | 本计划统一统计口径 |
| `success` | 统一错误体成功标记 | 1.4.1 统一错误结构 |
| `error_code` | 统一错误码 | 1.4.1 统一错误结构 |
| `error_message` | 统一错误信息 | 1.4.1 统一错误结构 |
| `timestamp` | 统一错误体时间戳 | 1.4.1 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/capacity/block_usage"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`block usage data source unavailable`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": true, "degraded": false, "gpu": {"total_blocks": 0, "used_blocks": 0, "free_blocks": 0, "usage_ratio": 0}, "cpu": {"total_blocks": 0, "used_blocks": 0, "free_blocks": 0, "usage_ratio": 0}}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INTERNAL_ERROR", "error_message": "block usage data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- `block` 概念是 MemCache allocator 规则，不是 Mooncake 原生概念。
- 空介质返回 0，不报错。

##### 数据来源和开发步骤
- 数据来源/依赖：`MmcGlobalAllocator::GetUsedInfo(totalSize, usedSize)`；4KB 对齐规则。
- 开发步骤：读取 HBM/DRAM 容量并换算 block 统计，空介质返回 0 不报错。
- 验收重点：字段齐全、单位明确、空介质场景不报错。

### 3.21 `GET /api/v1/capacity/pool_remaining`

##### 接口URL
```
GET /api/v1/capacity/pool_remaining
```

##### 功能描述
- 统计每个 pool 的剩余容量。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST，但已有 per-segment `capacity/allocatedSize`。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `pools[]` | 每个 pool 的剩余统计 | `GetAllSegmentInfo()` |
| `pool_name` | pool 名 | `segment_id = rank-<rank>-<medium-lower>` |
| `medium` | 介质类型 | `GetAllSegmentInfo()` |
| `total_bytes` / `used_bytes` / `remaining_bytes` | 容量统计 | `capacity` / `allocatedSize` |
| `remaining_ratio` | 剩余比例 | 计算值 |
| `data_source_ready` / `degraded` | 数据源与降级状态 | 本计划统一统计口径 |
| `success` | 统一错误体成功标记 | 1.4.1 统一错误结构 |
| `error_code` | 统一错误码 | 1.4.1 统一错误结构 |
| `error_message` | 统一错误信息 | 1.4.1 统一错误结构 |
| `timestamp` | 统一错误体时间戳 | 1.4.1 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/capacity/pool_remaining"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`pool remaining data source unavailable`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": true, "degraded": false, "pools": [{"pool_name": "rank-0-hbm", "medium": "HBM", "total_bytes": 0, "used_bytes": 0, "remaining_bytes": 0, "remaining_ratio": 0}]}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INTERNAL_ERROR", "error_message": "pool remaining data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- `pool_name` 与 `/get_all_segments` 的 `segment_id` 规则一致。
- 无明显偏离。

##### 数据来源和开发步骤
- 数据来源/依赖：`GetAllSegmentInfo()`；`pool_name = segment_id = rank-<rank>-<medium-lower>`。
- 开发步骤：枚举全部 segment 并计算剩余量与比例。
- 验收重点：`pool_name` 与 `/get_all_segments` 的 `segment_id` 规则一致。

### 3.22 `GET /api/v1/capacity/summary`

##### 接口URL
```
GET /api/v1/capacity/summary
```

##### 功能描述
- 聚合 capacity 两个明细接口的摘要。
- 所属/开发属性：MemCache 扩展；聚合摘要接口。
- 当前现状：当前 MemCache 无该 REST。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `timestamp` | 采样时间 | 本计划统一统计口径 |
| `block_usage` | block 使用汇总 | `capacity/block_usage` |
| `pool_remaining` | pool 剩余汇总 | `capacity/pool_remaining` |
| `data_source_ready` / `degraded` | 汇总可用性 | 子接口状态 |
| `success` | 统一错误体成功标记 | 1.4.1 统一错误结构 |
| `error_code` | 统一错误码 | 1.4.1 统一错误结构 |
| `error_message` | 统一错误信息 | 1.4.1 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/capacity/summary"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`capacity summary unavailable`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": true, "degraded": false, "block_usage": {...}, "pool_remaining": {...}}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INTERNAL_ERROR", "error_message": "capacity summary unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 无。
- 复用明细接口，不重复造数。

##### 数据来源和开发步骤
- 数据来源/依赖：依赖 `capacity/block_usage` 与 `capacity/pool_remaining`。
- 开发步骤：优先完成两个明细接口，summary 复用而不重复造数。
- 验收重点：先做明细，再做 summary。

### 3.23 `GET /api/v1/efficiency/prefix_sharing`

##### 接口URL
```
GET /api/v1/efficiency/prefix_sharing
```

##### 功能描述
- 统计前缀共享命中情况，当前仅可先降级落地。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST，且仓内无真实数据源。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `total_requests` | 前缀请求总数 | 上游 LMCache / vLLM 事件或本项目埋点 |
| `prefix_hits` | 命中数 | 同上 |
| `hit_rate` | 命中率 | 计算值 |
| `data_source_ready` | 数据源是否就绪 | 本计划统一统计口径 |
| `degraded` | 是否降级 | 本计划统一统计口径 |
| `success` | 统一错误体成功标记 | 1.4.1 统一错误结构 |
| `error_code` | 统一错误码 | 1.4.1 统一错误结构 |
| `error_message` | 统一错误信息 | 1.4.1 统一错误结构 |
| `timestamp` | 统一错误体时间戳 | 1.4.1 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/efficiency/prefix_sharing"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON，先允许 0 值降级结构。
- 失败：`prefix sharing data source unavailable`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "total_requests": 0, "prefix_hits": 0, "hit_rate": 0}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INTERNAL_ERROR", "error_message": "prefix sharing data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 数据源来源未决。
- 未接入数据源前只返回 0 值降级结构，不能写成真实命中率。

##### 数据来源和开发步骤
- 数据来源/依赖：需要上游 LMCache / vLLM 事件或新增前缀命中埋点。
- 开发步骤：先冻结 schema，未接入数据源前返回 0 值降级结构。
- 验收重点：不得把占位值写成真实命中率。

### 3.24 `GET /api/v1/efficiency/internal_fragmentation`

##### 接口URL
```
GET /api/v1/efficiency/internal_fragmentation
```

##### 功能描述
- 统计内部碎片率，当前只能部分实现。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST；已有 `allocatedSize_`，缺 `payload_bytes`。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `allocated_bytes` | 已分配字节数 | allocator |
| `payload_bytes` | 有效载荷字节数 | 需新增统计来源 |
| `fragmentation_bytes` | 碎片字节数 | 计算值 |
| `fragmentation_ratio` | 碎片率 | 计算值 |
| `data_source_ready` / `degraded` | 数据源与降级状态 | 本计划统一统计口径 |
| `success` | 统一错误体成功标记 | 1.4.1 统一错误结构 |
| `error_code` | 统一错误码 | 1.4.1 统一错误结构 |
| `error_message` | 统一错误信息 | 1.4.1 统一错误结构 |
| `timestamp` | 统一错误体时间戳 | 1.4.1 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/efficiency/internal_fragmentation"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON，先允许降级结构。
- 失败：`internal fragmentation data source unavailable`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "allocated_bytes": 0, "payload_bytes": 0, "fragmentation_bytes": 0, "fragmentation_ratio": 0}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INTERNAL_ERROR", "error_message": "internal fragmentation data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 当前只能部分实现。
- 必须写清当前缺口是 `payload_bytes`。

##### 数据来源和开发步骤
- 数据来源/依赖：`allocated_bytes` 可取自 allocator；`payload_bytes` 需要新增统计来源。
- 开发步骤：先冻结字段和口径，未补齐 `payload_bytes` 前返回降级结构。
- 验收重点：必须写清当前缺口是 `payload_bytes`。

### 3.25 `GET /api/v1/efficiency/summary`

##### 接口URL
```
GET /api/v1/efficiency/summary
```

##### 功能描述
- 聚合 efficiency 两个明细接口的摘要。
- 所属/开发属性：MemCache 扩展；聚合摘要接口。
- 当前现状：当前 MemCache 无该 REST。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `prefix_sharing` | 前缀共享摘要 | `prefix_sharing` 明细接口 |
| `internal_fragmentation` | 内部碎片摘要 | `internal_fragmentation` 明细接口 |
| `data_source_ready` / `degraded` | 汇总可用性 | 子接口状态 |
| `success` | 统一错误体成功标记 | 1.4.1 统一错误结构 |
| `error_code` | 统一错误码 | 1.4.1 统一错误结构 |
| `error_message` | 统一错误信息 | 1.4.1 统一错误结构 |
| `timestamp` | 统一错误体时间戳 | 1.4.1 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/efficiency/summary"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`efficiency summary unavailable`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "prefix_sharing": {...}, "internal_fragmentation": {...}}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INTERNAL_ERROR", "error_message": "efficiency summary unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 依赖两个 efficiency 明细接口。
- summary 必须复用明细口径。

##### 数据来源和开发步骤
- 数据来源/依赖：依赖两个 efficiency 明细接口。
- 开发步骤：summary 透传子项状态，任一子项未就绪时也要可审计。
- 验收重点：summary 必须复用明细口径。

### 3.26 `GET /api/v1/analysis/alloc_free_latency`

##### 接口URL
```
GET /api/v1/analysis/alloc_free_latency
```

##### 功能描述
- 统计 allocate/free 延迟分布，当前无专用数据源。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST，且无 dedicated alloc/free latency 指标。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `allocate` / `free` | allocate/free 两类延迟汇总 | `MmcBlobAllocator::Alloc/Release` 采样 |
| `avg_us` / `p50_us` / `p95_us` / `p99_us` / `max_us` | 延迟统计值 | 窗口聚合 |
| `data_source_ready` / `degraded` | 数据源与降级状态 | 本计划统一统计口径 |
| `success` | 统一错误体成功标记 | 1.4.1 统一错误结构 |
| `error_code` | 统一错误码 | 1.4.1 统一错误结构 |
| `error_message` | 统一错误信息 | 1.4.1 统一错误结构 |
| `timestamp` | 统一错误体时间戳 | 1.4.1 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/analysis/alloc_free_latency"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON，先返回 0 值降级结构。
- 失败：`alloc/free latency data source unavailable`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "allocate": {"avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0}, "free": {"avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0}}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INTERNAL_ERROR", "error_message": "alloc/free latency data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 当前完全缺数据源。
- 字段层级和单位 `us` 必须固定。

##### 数据来源和开发步骤
- 数据来源/依赖：需要在 `MmcBlobAllocator::Alloc/Release` 或等价路径新增采样与聚合。
- 开发步骤：先冻结 schema，未接入真实采样前返回 0 值降级结构。
- 验收重点：字段层级和单位 `us` 必须固定。

### 3.27 `GET /api/v1/analysis/swap_bandwidth`

##### 接口URL
```
GET /api/v1/analysis/swap_bandwidth
```

##### 功能描述
- 统计 swap 带宽，当前为占位接口。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST，且无明确 swap bandwidth 数据源。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `swap_in_bytes_per_sec` | swap 进入带宽 | 迁移/IO 埋点 |
| `swap_out_bytes_per_sec` | swap 流出带宽 | 迁移/IO 埋点 |
| `peak_bytes_per_sec` | 峰值带宽 | 计算值 |
| `data_source_ready` / `degraded` | 数据源与降级状态 | 本计划统一统计口径 |
| `success` | 统一错误体成功标记 | 1.4.1 统一错误结构 |
| `error_code` | 统一错误码 | 1.4.1 统一错误结构 |
| `error_message` | 统一错误信息 | 1.4.1 统一错误结构 |
| `timestamp` | 统一错误体时间戳 | 1.4.1 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/analysis/swap_bandwidth"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON，先返回降级结构。
- 失败：`swap bandwidth data source unavailable`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "swap_in_bytes_per_sec": 0, "swap_out_bytes_per_sec": 0, "peak_bytes_per_sec": 0}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INTERNAL_ERROR", "error_message": "swap bandwidth data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- swap 定义未达成一致。
- 当前为占位接口，需先冻结边界。

##### 数据来源和开发步骤
- 数据来源/依赖：需先冻结 swap 边界，再在 copy / IO / tier 迁移路径统计。
- 开发步骤：先冻结 schema 和带宽单位，数据源未决前返回降级结构。
- 验收重点：文档里必须写明这是占位接口。

### 3.28 `GET /api/v1/analysis/transfer_latency`

##### 接口URL
```
GET /api/v1/analysis/transfer_latency
```

##### 功能描述
- 统计传输延迟，基于 ptracer 做聚合。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST；ptracer 可作为部分近邻来源。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `avg_us` / `p50_us` / `p95_us` / `p99_us` / `max_us` | 传输延迟统计 | ptracer 聚合 |
| `data_source_ready` / `degraded` | 数据源与降级状态 | 本计划统一统计口径 |
| `success` | 统一错误体成功标记 | 1.4.1 统一错误结构 |
| `error_code` | 统一错误码 | 1.4.1 统一错误结构 |
| `error_message` | 统一错误信息 | 1.4.1 统一错误结构 |
| `timestamp` | 统一错误体时间戳 | 1.4.1 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/analysis/transfer_latency"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON，先返回降级结构。
- 失败：`transfer latency data source unavailable`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INTERNAL_ERROR", "error_message": "transfer latency data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 不要把 `/metrics/ptracer` 原始文本透传成最终接口。
- 样本边界仍待补充设计。

##### 数据来源和开发步骤
- 数据来源/依赖：`ptracer` 中 `TP_MMC_META_*`、`TP_MMC_LOCAL_*`、`TP_SMEM_BM_*`、`TP_MMC_CLIENT_*` 等样本的统一归类与聚合。
- 开发步骤：先冻结 schema，后续基于 ptracer 做统一 transfer 样本聚合。
- 验收重点：不要把 `/metrics/ptracer` 原始文本透传成最终接口。

### 3.29 `GET /api/v1/analysis/summary`

##### 接口URL
```
GET /api/v1/analysis/summary
```

##### 功能描述
- 聚合三个 analysis 明细接口的摘要。
- 所属/开发属性：MemCache 扩展；聚合摘要接口。
- 当前现状：当前 MemCache 无该 REST。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `alloc_free_latency` | alloc/free 延迟摘要 | `analysis/alloc_free_latency` |
| `swap_bandwidth` | swap 带宽摘要 | `analysis/swap_bandwidth` |
| `transfer_latency` | transfer 延迟摘要 | `analysis/transfer_latency` |
| `data_source_ready` / `degraded` | 汇总可用性 | 子接口状态 |
| `success` | 统一错误体成功标记 | 1.4.1 统一错误结构 |
| `error_code` | 统一错误码 | 1.4.1 统一错误结构 |
| `error_message` | 统一错误信息 | 1.4.1 统一错误结构 |
| `timestamp` | 统一错误体时间戳 | 1.4.1 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/analysis/summary"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`analysis summary unavailable`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "alloc_free_latency": {...}, "swap_bandwidth": {...}, "transfer_latency": {...}}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INTERNAL_ERROR", "error_message": "analysis summary unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 依赖三个 analysis 明细接口。
- summary 必须复用子接口口径。

##### 数据来源和开发步骤
- 数据来源/依赖：依赖三个 analysis 明细接口。
- 开发步骤：明细接口先完成 schema 冻结，summary 透传各子项数据和状态。
- 验收重点：summary 必须复用子接口口径。

### 3.30 `GET /api/v1/observability/summary`

##### 接口URL
```
GET /api/v1/observability/summary
```

##### 功能描述
- 聚合 capacity / efficiency / analysis 三个域的总摘要，必须最后实现。
- 所属/开发属性：MemCache 扩展；聚合摘要接口，且必须最后实现。
- 当前现状：当前 MemCache 无该 REST。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `capacity` | 容量摘要 | `capacity/summary` |
| `efficiency` | 效率摘要 | `efficiency/summary` |
| `analysis` | 分析摘要 | `analysis/summary` |
| `timestamp` | 采样时间 | 本计划统一统计口径 |
| `data_source_ready` / `degraded` | 总摘要可用性 | 子域状态 |
| `success` | 统一错误体成功标记 | 1.4.1 统一错误结构 |
| `error_code` | 统一错误码 | 1.4.1 统一错误结构 |
| `error_message` | 统一错误信息 | 1.4.1 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/observability/summary"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`observability summary unavailable`。
- 状态码：待按实现冻结。
- Content-Type：待按实现冻结。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "capacity": {...}, "efficiency": {...}, "analysis": {...}}
```

##### 返回失败示例
```json
{"success": false, "error_code": "INTERNAL_ERROR", "error_message": "observability summary unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 依赖 `capacity/summary`、`efficiency/summary`、`analysis/summary`。
- 必须最后实现，不能跳过前置接口直接先做总摘要。

##### 数据来源和开发步骤
- 数据来源/依赖：依赖 `capacity/summary`、`efficiency/summary`、`analysis/summary`。
- 开发步骤：必须最后实现，且只在三个子域 summary 完成后聚合。
- 验收重点：不能跳过前置接口直接先做总摘要。

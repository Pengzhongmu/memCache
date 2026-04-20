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

#### 1.2.5 开发流程规则

- 必须先完善 `@doc/memcache_restful_api.md`，评审通过后再编码。
- 同路径同方法但不兼容时，必须修改现有接口，不允许新增近似接口绕过兼容要求。
- 当前无同名 REST 时，先判断底层能力：已有底层能力则新增 REST 包装；底层能力不完整时，直接返回 JSON 错误并说明当前不支持。

#### 1.2.6 统计接口降级规则

- 已有真实数据源：返回真实统计，`data_source_ready=true`、`degraded=false`。
- 路径已落地但真实数据源未接入：允许返回最终 schema 的 0 值结构，同时返回 `data_source_ready=false`、`degraded=true`。
- 统计类接口的**常规未就绪场景**优先走降级成功响应；只有请求无法处理、聚合逻辑异常或依赖调用失败时才返回失败响应。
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
- Meta -> local 的现有 RPC 通道已存在：可用于按需/短周期拉取 local ptracer snapshot 并汇总到 `/metrics/ptracer`

#### 1.3.5 当前已确认缺口

- drain job registry / scheduler / query / cancel 子系统
- Mooncake 风格 segment 生命周期状态机
- key 命中率数据源
- swap 带宽所需的 local bytes 级打点与 telemetry snapshot 聚合能力
- `query_key` 需要的真实 `buffer_address_` / `transport_endpoint_`
- `view_version` 数据源
- alloc/free latency 的 ptracer 打点尚未补齐
- local ptracer snapshot 拉取协议、meta 侧缓存与 `/metrics/ptracer` 汇总逻辑尚未落地

### 1.4 统一字段、统计与验收口径

#### 1.4.1 统一字段与统计口径

- `timestamp`：Unix epoch 毫秒
- JSON 错误响应里的 `error_code` 统一为**整数**，使用本项目自身错误码
- `window_seconds`：默认 `60`
- `window_seconds` 仅出现在确实采用滑动时间窗口聚合的统计接口；未使用时间窗口的接口不强行携带该字段
- 比例类字段范围：`[0, 1]`
- 单位：容量 `bytes`，延迟 `us`，带宽 `bytes_per_sec`
- `segment_name` 与 `segment_id` 统一为：`rank-<rank>-<medium-lower>`
- 分位点 `p50/p95/p99` 使用 nearest-rank；无样本返回 `0`
- Mooncake 风格行式文本成功响应统一使用 `text/plain; version=0.0.4`
- JSON 管理/统计接口成功响应统一使用 `application/json; charset=utf-8`
- 统计类接口的统一错误响应使用：`success=false + error_code + error_message + timestamp`
- 统计类接口成功响应不携带 `success/error_code/error_message`，除非该接口明确声明成功体也包含这些字段

## 2. 全量 REST 接口总表

| 接口组 | 方法 | 路径 | 开发属性 | 当前现状 | 开发结论 | 核心依赖 |
|---|---|---|---|---|---|---|
| Metadata | GET | `/metadata?key=...` | 新增 REST 包装 | 无 REST，底层已有 config store | 新增 REST 包装 | `confStore_` 注入到 HTTP 层 |
| Metadata | PUT | `/metadata?key=...` | 新增 REST 包装 | 无 REST，底层已有 config store | 新增 REST 包装 | `confStore_` + `rpc_meta` 重复写保护 |
| Metadata | DELETE | `/metadata?key=...` | 新增 REST 包装 | 无 REST，底层已有 config store | 新增 REST 包装 | `confStore_` 注入到 HTTP 层 |
| Metadata/Admin | GET | `/health` | 改造现有接口 | 已存在，但返回纯文本 `OK\n` | 改为统一 JSON 健康接口 | service ready 状态导出 |
| Admin | GET | `/metrics` | 保留并补齐说明 | 已存在 | 保留并补对齐 header/说明 | `MmcMetaMetricManager` |
| Admin | GET | `/metrics/summary` | 改造现有接口 | 已存在，多行文本 | 改为 Mooncake 风格单行摘要 | metric + HA/config 状态 |
| MemCache 扩展 | GET | `/metrics/ptracer` | 现有扩展 | 已存在，仅输出 meta 自身打点 | 保留并扩展为 meta + local 统一打点出口 | `ptracer_get_all_tp_string()` + meta->local ptracer 拉取 |
| Admin | GET | `/role` | 新增 REST 包装 | 无 REST，有 `haEnable` 和 `isLeader_` | 新增 REST 包装，保留 `unknown` fallback | `leaderElection_` getter |
| Admin | GET | `/ha_status` | 新增 REST 包装 | 无 REST，有 HA 状态 | 新增 REST 包装，保留完整状态文本 | `leaderElection_` + service ready |
| Admin | GET | `/leader` | 新增最小语义接口 | 无 REST，只有本机 leader 认知 | 新增最小语义 REST | `discoveryURL` 近似 leader_address |
| Admin | GET | `/query_key?key=...` | 改造现有接口 | 已存在，返回整块 JSON | 目标对齐 Mooncake 行式输出；关键字段缺失前不宣称完成对齐 | `MmcMetaManager::Query()` |
| Admin | GET | `/batch_query_keys?keys=...` | 新增 REST 包装 | 无 REST，内部已有 BatchQuery RPC | 目标对齐 Mooncake JSON 结构；关键字段缺失前不宣称完成对齐 | batch query RPC |
| Admin | GET | `/get_all_keys` | 保留并补错误口径 | 已存在，基本兼容 | 保留并补错误口径 | `GetAllKeys()` |
| Admin | GET | `/get_all_segments` | 改造现有接口 | 已存在，返回 JSON 数组 | 改为逐行 `segment_id` | `GetAllSegmentInfo()` |
| Admin | GET | `/query_segment?segment=...` | 新增 REST 包装 | 无 REST，但有容量数据源 | 新增 REST 包装 | `GetAllSegmentInfo()` |
| Admin | POST | `/api/v1/drain_jobs` | 当前不支持，直接返回 JSON 错误 | 无 REST，无 drain job 子系统 | 当前不支持 | scheduler / registry / 持久化 |
| Admin | GET | `/api/v1/drain_jobs/query?job_id=...` | 当前不支持，直接返回 JSON 错误 | 无 REST，无 job status 数据 | 当前不支持 | job query 子系统 |
| Admin | POST | `/api/v1/drain_jobs/cancel?job_id=...` | 当前不支持，直接返回 JSON 错误 | 无 REST，无 cancel 控制面 | 当前不支持 | cancel 控制面 |
| Admin | GET | `/api/v1/segments/status?segment=...` | 新增最小状态接口 | 无 REST，可判断存在性 | 新增最小状态接口 | `segment_id` 匹配 |
| MemCache 扩展 | GET | `/api/v1/capacity/usage` | 新增统计接口 | 无 REST，数据源存在 | 可开发 | `MmcGlobalAllocator::GetUsedInfo()` |
| MemCache 扩展 | GET | `/api/v1/capacity/segment_remaining` | 新增统计接口 | 无 REST，数据源存在 | 可开发 | `GetAllSegmentInfo()` |
| MemCache 扩展 | GET | `/api/v1/capacity/summary` | 聚合摘要接口 | 无 REST | 聚合前两项 | `usage` + `segment_remaining` |
| MemCache 扩展 | GET | `/api/v1/efficiency/key_hit_rate` | 新增统计接口 | 无 REST，无真实数据源 | 可先按降级策略落地 | 新埋点或外部来源 |
| MemCache 扩展 | GET | `/api/v1/efficiency/summary` | 聚合摘要接口 | 无 REST | 聚合当前一项 | `key_hit_rate` |
| MemCache 扩展 | GET | `/api/v1/analysis/alloc_free_latency` | 新增统计接口 | 无 REST，需补 alloc/free 打点并汇总到 `/metrics/ptracer` | 可先按降级策略落地 | `/metrics/ptracer` + alloc/free 打点 |
| MemCache 扩展 | GET | `/api/v1/analysis/swap_bandwidth` | 新增统计接口 | 无 REST，local 打点在 local server，需汇总到 `/metrics/ptracer` | 可先按降级策略落地 | `/metrics/ptracer` + swap bytes 打点 |
| MemCache 扩展 | GET | `/api/v1/analysis/transfer_latency` | 新增统计接口 | 无 REST，local 打点在 local server，需汇总到 `/metrics/ptracer` | 可先按降级策略落地 | `/metrics/ptracer` |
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
- 状态码：`200` / `400` / `404`。
- Content-Type：成功时 `application/json`；失败时 `text/plain; charset=utf-8`。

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
- 开发步骤：补 `confStore_` 注入、解析 `key`、原样返回 value、对齐 `200/400/404`。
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
- 状态码：`200` / `400`。
- Content-Type：`text/plain; charset=utf-8`。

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
- 状态码：`200` / `400` / `404`。
- Content-Type：`text/plain; charset=utf-8`。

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
- 开发步骤：复用 `/metadata` 注入方案，映射 `200/400/404`。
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
| `status` | 健康状态；保持 Mooncake Admin 口径，固定为 `ok` | Mooncake `BuildHealthJson()` |
| `role` | 本机角色，基于 HA 状态导出 | `haEnable` + `isLeader_` |
| `ha_state` | HA 运行态 | `leaderElection_` / service ready |
| `service_ready` | HTTP 与服务是否就绪 | `MmcMetaService::Start()` / `StartHttpServer()` |
| `leader_address` | leader 地址；可选，仅在已观测到 leader 时出现，当前可先以 `discoveryURL` 近似 | `discoveryURL` / leader view |
| `view_version` | 视图版本；可选，仅在 leader view 数据源可用时出现 | leader view |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/health"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：仅保留实现级异常失败，返回统一 JSON 错误体。
- 状态码：成功 `200`；异常失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{
  "status": "ok",
  "role": "leader",
  "ha_state": "serving",
  "service_ready": true,
  "leader_address": "127.0.0.1:50051",
  "view_version": 1
}
```

##### 返回失败示例
```json
{
  "success": false,
  "error_code": 500,
  "error_message": "Internal server error",
  "timestamp": 0
}
```

##### 和 Mooncake 对比
- 只保留一个物理 `/health`，并放弃 Mooncake Metadata 纯文本 `OK` 版本。
- `service_ready` 合并 Metadata 健康语义。
- `status` 保持 Mooncake Admin `/health` 的固定 `ok` 语义，不再扩展 `degraded/error` 枚举。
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
- 当前现状：当前 MemCache 已暴露 Prometheus 文本；当前仅有少量 `memcache_*` 指标，需补齐 Mooncake 的资源、对象、请求、驱逐、快照与 segment 指标。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `master_allocated_bytes` | 当前所有 segment 已分配内存字节数 | `MasterMetricManager` |
| `master_total_capacity_bytes` | 当前所有已挂载 segment 总容量字节数 | `MasterMetricManager` |
| `segment_allocated_bytes{segment=...}` | 单个 segment 已分配内存字节数 | `MasterMetricManager` |
| `segment_total_capacity_bytes{segment=...}` | 单个 segment 总容量字节数 | `MasterMetricManager` |
| `master_allocated_file_size_bytes` | 文件存储已分配字节数 | `MasterMetricManager` |
| `master_total_file_capacity_bytes` | 文件存储总容量字节数 | `MasterMetricManager` |
| `master_key_count` | 当前 key 总数 | `MasterMetricManager` |
| `master_soft_pin_key_count` | 当前 soft-pin key 总数 | `MasterMetricManager` |
| `master_active_clients` | 当前活跃 client 数量 | `MasterMetricManager` |
| `master_value_size_bytes` | value 大小分布直方图 | `MasterMetricManager` |
| `master_exist_key_requests_total` | `ExistKey` 请求累计次数 | `MasterMetricManager` |
| `master_exist_key_failures_total` | `ExistKey` 失败累计次数 | `MasterMetricManager` |
| `master_put_start_requests_total` | `PutStart` 请求累计次数 | `MasterMetricManager` |
| `master_put_start_failures_total` | `PutStart` 失败累计次数 | `MasterMetricManager` |
| `master_put_end_requests_total` | `PutEnd` 请求累计次数 | `MasterMetricManager` |
| `master_put_end_failures_total` | `PutEnd` 失败累计次数 | `MasterMetricManager` |
| `master_put_revoke_requests_total` | `PutRevoke` 请求累计次数 | `MasterMetricManager` |
| `master_put_revoke_failures_total` | `PutRevoke` 失败累计次数 | `MasterMetricManager` |
| `master_get_replica_list_requests_total` | `GetReplicaList` 请求累计次数 | `MasterMetricManager` |
| `master_get_replica_list_failures_total` | `GetReplicaList` 失败累计次数 | `MasterMetricManager` |
| `master_get_replica_list_by_regex_requests_total` | `GetReplicaListByRegex` 请求累计次数 | `MasterMetricManager` |
| `master_get_replica_list_by_regex_failures_total` | `GetReplicaListByRegex` 失败累计次数 | `MasterMetricManager` |
| `master_remove_requests_total` | `Remove` 请求累计次数 | `MasterMetricManager` |
| `master_remove_failures_total` | `Remove` 失败累计次数 | `MasterMetricManager` |
| `master_remove_by_regex_requests_total` | `RemoveByRegex` 请求累计次数 | `MasterMetricManager` |
| `master_remove_by_regex_failures_total` | `RemoveByRegex` 失败累计次数 | `MasterMetricManager` |
| `master_remove_all_requests_total` | `RemoveAll` 请求累计次数 | `MasterMetricManager` |
| `master_remove_all_failures_total` | `RemoveAll` 失败累计次数 | `MasterMetricManager` |
| `master_mount_segment_requests_total` | `MountSegment` 请求累计次数 | `MasterMetricManager` |
| `master_mount_segment_failures_total` | `MountSegment` 失败累计次数 | `MasterMetricManager` |
| `master_unmount_segment_requests_total` | `UnmountSegment` 请求累计次数 | `MasterMetricManager` |
| `master_unmount_segment_failures_total` | `UnmountSegment` 失败累计次数 | `MasterMetricManager` |
| `master_remount_segment_requests_total` | `RemountSegment` 请求累计次数 | `MasterMetricManager` |
| `master_remount_segment_failures_total` | `RemountSegment` 失败累计次数 | `MasterMetricManager` |
| `master_ping_requests_total` | `ping` 请求累计次数 | `MasterMetricManager` |
| `master_ping_failures_total` | `ping` 失败累计次数 | `MasterMetricManager` |
| `master_batch_exist_key_requests_total` | `BatchExistKey` 请求累计次数 | `MasterMetricManager` |
| `master_batch_exist_key_failures_total` | `BatchExistKey` 失败累计次数 | `MasterMetricManager` |
| `master_batch_query_ip_requests_total` | `BatchQueryIp` 请求累计次数 | `MasterMetricManager` |
| `master_batch_query_ip_failures_total` | `BatchQueryIp` 失败累计次数 | `MasterMetricManager` |
| `master_batch_replica_clear_requests_total` | `BatchReplicaClear` 请求累计次数 | `MasterMetricManager` |
| `master_batch_replica_clear_failures_total` | `BatchReplicaClear` 失败累计次数 | `MasterMetricManager` |
| `master_batch_get_replica_list_requests_total` | `BatchGetReplicaList` 请求累计次数 | `MasterMetricManager` |
| `master_batch_get_replica_list_failures_total` | `BatchGetReplicaList` 失败累计次数 | `MasterMetricManager` |
| `master_batch_put_start_requests_total` | `BatchPutStart` 请求累计次数 | `MasterMetricManager` |
| `master_batch_put_start_failures_total` | `BatchPutStart` 失败累计次数 | `MasterMetricManager` |
| `master_batch_put_end_requests_total` | `BatchPutEnd` 请求累计次数 | `MasterMetricManager` |
| `master_batch_put_end_failures_total` | `BatchPutEnd` 失败累计次数 | `MasterMetricManager` |
| `master_batch_put_revoke_requests_total` | `BatchPutRevoke` 请求累计次数 | `MasterMetricManager` |
| `master_batch_put_revoke_failures_total` | `BatchPutRevoke` 失败累计次数 | `MasterMetricManager` |
| `master_successful_evictions_total` | 成功驱逐累计次数 | `MasterMetricManager` |
| `master_attempted_evictions_total` | 尝试驱逐累计次数 | `MasterMetricManager` |
| `master_evicted_key_count` | 累计被驱逐 key 数 | `MasterMetricManager` |
| `master_evicted_size_bytes` | 累计被驱逐对象字节数 | `MasterMetricManager` |
| `master_put_start_discard_cnt` | `PutStart` 丢弃累计次数 | `MasterMetricManager` |
| `master_put_start_release_cnt` | `PutStart` 释放累计次数 | `MasterMetricManager` |
| `master_put_start_discarded_staging_size` | 已丢弃未释放 staging 总字节数 | `MasterMetricManager` |
| `master_snapshot_duration_ms` | 快照耗时分布直方图 | `MasterMetricManager` |
| `master_snapshot_success` | 快照成功累计次数 | `MasterMetricManager` |
| `master_snapshot_fail` | 快照失败累计次数 | `MasterMetricManager` |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/metrics"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：Prometheus exposition 文本。
- 失败：`Internal server error`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`text/plain; version=0.0.4`。

##### 返回成功示例
```text
# HELP master_allocated_bytes Total memory bytes currently allocated across all segments
# TYPE master_allocated_bytes gauge
master_allocated_bytes 0
# HELP master_key_count Total number of keys managed by the master
# TYPE master_key_count gauge
master_key_count 0
# HELP master_exist_key_requests_total Total number of ExistKey requests received
# TYPE master_exist_key_requests_total counter
master_exist_key_requests_total 0
# HELP master_snapshot_success Total number of successful snapshot operations
# TYPE master_snapshot_success counter
master_snapshot_success 0
```

##### 返回失败示例
```text
Internal server error
```

##### 和 Mooncake 对比
- 需补齐 Mooncake 的主指标全集，当前仅保留实现差异说明。
- `segment_*` 为动态 label 指标，实际返回值应以真实 segment 名为准。

##### 数据来源和开发步骤
- 数据来源/依赖：`MasterMetricManager` 与 segment 统计数据。
- 开发步骤：按 Mooncake 指标名补齐资源、对象、请求、驱逐、快照与 segment 指标。
- 验收重点：`/metrics` 的 Prometheus 文本应包含上述指标全集。

### 3.6 `GET /metrics/summary`

##### 接口URL
```
GET /metrics/summary
```

##### 功能描述
- 输出 Mooncake 风格单行摘要，方便排障。
- 所属/开发属性：Master Admin HTTP；改造现有接口。
- 当前现状：当前 MemCache 仍是多行文本；计划目标改为 Mooncake 风格单行摘要。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `role` | 当前角色 | `haEnable` + `isLeader_` |
| `state` | 当前 HA 运行态 | `leaderElection_` / service ready |
| `service_ready` | 服务是否就绪 | `MmcMetaService::Start()` / `StartHttpServer()` |
| `master={...}` | Master 摘要文本块 | 需按 Mooncake 单行摘要形态构造 |
| `Mem Storage` | 内存容量摘要 | `MasterMetricManager` |
| `SSD Storage` | SSD 容量摘要 | `MasterMetricManager` |
| `Keys` | key 总数摘要 | `MasterMetricManager` |
| `soft-pinned` | soft-pin key 数摘要 | `MasterMetricManager` |
| `Clients` | 活跃 client 数摘要 | `MasterMetricManager` |
| `PutStart` | 普通请求成功/总次数 | `MasterMetricManager` |
| `PutEnd` | 普通请求成功/总次数 | `MasterMetricManager` |
| `PutRevoke` | 普通请求成功/总次数 | `MasterMetricManager` |
| `Get` | 普通请求成功/总次数 | `MasterMetricManager` |
| `Exist` | 普通请求成功/总次数 | `MasterMetricManager` |
| `Del` | 普通请求成功/总次数 | `MasterMetricManager` |
| `DelAll` | 普通请求成功/总次数 | `MasterMetricManager` |
| `Ping` | 普通请求成功/总次数 | `MasterMetricManager` |
| `CopyStart` | 普通请求成功/总次数 | `MasterMetricManager` |
| `CopyEnd` | 普通请求成功/总次数 | `MasterMetricManager` |
| `CopyRevoke` | 普通请求成功/总次数 | `MasterMetricManager` |
| `MoveStart` | 普通请求成功/总次数 | `MasterMetricManager` |
| `MoveEnd` | 普通请求成功/总次数 | `MasterMetricManager` |
| `MoveRevoke` | 普通请求成功/总次数 | `MasterMetricManager` |
| `EvictDiskReplica` | 普通请求成功/总次数 | `MasterMetricManager` |
| `Batch Requests` | 批量请求成功/部分成功/总次数与 item 成功/总次数 | `MasterMetricManager` |
| `Eviction` | 成功/尝试、key 数、字节数 | `MasterMetricManager` |
| `Discard` | Released/Total、StagingSize | `MasterMetricManager` |
| `Snapshots` | Success/Fail | `MasterMetricManager` |
| `ha={...}` | HA 摘要文本块 | 需按 Mooncake 单行摘要形态构造 |
| `leader` | leader 地址；可选尾字段 | `discoveryURL` / leader view |
| `view_version` | leader 视图版本；可选尾字段 | leader view |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/metrics/summary"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：单行文本摘要。
- 失败：`Internal server error`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`text/plain; version=0.0.4`。

##### 返回成功示例
```text
role=leader, state=serving, service_ready=true, master={...}, ha={...}, leader=127.0.0.1:50051, view_version=1
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "Internal server error", "timestamp": 0}
```

##### 和 Mooncake 对比
- 目标形态对齐 Mooncake 单行摘要，保留 `master={...}`、`ha={...}` 以及可选 `leader/view_version` 尾字段。
- `master={...}` 内的资源、请求、批量请求、驱逐、Discard、Snapshots 细项需补齐。
- 当前 MemCache 的多行摘要必须整体重写，不能继续沿用旧多行格式。

##### 数据来源和开发步骤
- 数据来源/依赖：`MmcMetaMetricManager::GetSummary()`、HA/config、service ready 状态。
- 开发步骤：改为单行输出，字段顺序对齐 Mooncake，`leader/view_version` 按可选尾字段处理。
- 验收重点：必须单行、固定键顺序。

### 3.7 `GET /metrics/ptracer`

##### 接口URL
```
GET /metrics/ptracer
```

##### 功能描述
- 输出统一 ptracer 文本，既包含 meta 自身打点，也包含从 local server 获取的打点。
- 所属/开发属性：MemCache 专属扩展；保留现有接口。
- 当前现状：当前 MemCache 已存在，但当前只输出 meta server 进程内 ptracer 文本；尚未汇总 local server 打点。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `SOURCE` | 打点来源，`meta` 或 `rank-<rank>` | meta 自身 / local server snapshot |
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
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`text/plain; charset=utf-8`。

##### 返回成功示例
```text
SOURCE      TIME                   NAME                                    BEGIN          GOOD_END       BAD_END        ON_FLY         MIN(us)        MAX(us)        AVG(us)        TOTAL(us)
meta        2026-01-05 14:57:03    TP_MMC_META_GET                         8              8              0              0              14.820         62.020         31.398         251.180
rank-0      2026-01-05 14:57:03    TP_MMC_LOCAL_BATCH_GET                  16             16             0              0              22.100         95.600         41.200         659.200
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "Internal server error", "timestamp": 0}
```

##### 和 Mooncake 对比
- 这是 MemCache 专属扩展，不做 Mooncake 对齐。
- `/metrics/ptracer` 是 analysis 类指标的统一原始数据出口；`alloc_free_latency` / `swap_bandwidth` / `transfer_latency` 都从该接口结果计算。

##### 数据来源和开发步骤
- 数据来源/依赖：meta 自身 `ptracer_init()`、`ptracer_get_all_tp_string()`，以及通过现有 meta -> local RPC 通道拉取 local ptracer snapshot。
- 开发步骤：保持 meta 自身导出能力，并新增 local ptracer 拉取与汇总逻辑；meta server 按需/短周期获取 local server 打点后，按统一文本格式合并到 `/metrics/ptracer` 返回中；`alloc_free_latency` / `swap_bandwidth` / `transfer_latency` 统一从该接口结果计算。
- 验收重点：`ENABLE_PTRACER` 打开且初始化成功时可返回聚合字符串。

### 3.8 `GET /role`

##### 接口URL
```
GET /role
```

##### 功能描述
- 导出本机 HA 角色，保持 Mooncake `leader / standby / unknown` 口径。
- 所属/开发属性：Master Admin HTTP；新增 REST 包装。
- 当前现状：当前 MemCache 无该 REST；底层仅有 `haEnable` 和 `isLeader_`，还缺 Mooncake 的运行态到角色映射。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `leader` | `snapshot.state` 为 `kLeaderWarmup` 或 `kServing` 时的角色输出 | `MasterRuntimeRoleToString(snapshot.state)` |
| `standby` | `snapshot.state` 为 `kStarting`、`kStandby`、`kCandidate`、`kRecovering`、`kCatchingUp` 时的角色输出 | `MasterRuntimeRoleToString(snapshot.state)` |
| `unknown` | fallback 输出 | `MasterRuntimeRoleToString(snapshot.state)` fallback |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/role"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：单行文本 `leader`、`standby` 或 `unknown`。
- 失败：`Internal server error`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`text/plain; charset=utf-8`。

##### 返回成功示例
```text
leader
```
```text
standby
```
```text
unknown
```

##### 返回失败示例
```text
Internal server error
```

##### 和 Mooncake 对比
- 目标返回值保持 Mooncake 口径，保留 `unknown` fallback。
- 当前 MemCache 仍需补齐按 `snapshot.state` 的精确角色映射，不能只按 `haEnable/isLeader_` 二值化处理。

##### 数据来源和开发步骤
- 数据来源/依赖：`config_.haEnable`、`MmcMetaServiceLeaderElection::isLeader_`；需新增只读 getter。
- 开发步骤：导出 HA 状态并补齐 `unknown` 兜底映射。
- 验收重点：文本响应固定。

### 3.9 `GET /ha_status`

##### 接口URL
```
GET /ha_status
```

##### 功能描述
- 输出 Mooncake 风格 HA 状态字符串，不额外做三态收敛。
- 所属/开发属性：Master Admin HTTP；新增 REST 包装。
- 当前现状：当前 MemCache 无该 REST；计划目标是保留 Mooncake 完整状态字符串。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `starting` | 启动态 | `leaderElection_` / service ready |
| `standby` | standby 状态 | 同上 |
| `candidate` | candidate 状态 | 同上 |
| `recovering` | recovering 状态 | 同上 |
| `catching_up` | catching_up 状态 | 同上 |
| `leader_warmup` | leader_warmup 状态 | 同上 |
| `serving` | serving 状态 | 同上 |
| `unknown` | fallback 输出 | 状态映射兜底 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/ha_status"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：单行文本状态字符串。
- 失败：`Internal server error`。
- 状态码：成功 `200`；失败 `500`。
- 返回体：纯文本，不是 JSON。
- Content-Type：`text/plain; charset=utf-8`。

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
```text
candidate
```
```text
recovering
```
```text
catching_up
```
```text
leader_warmup
```
```text
unknown
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "Internal server error", "timestamp": 0}
```

##### 和 Mooncake 对比
- 目标状态集合对齐 Mooncake，不再压缩为三态。
- 当前 MemCache 需要把内部 HA 状态映射到 Mooncake 字符串。

##### 数据来源和开发步骤
- 数据来源/依赖：`haEnable`、`isLeader_`、service ready 状态。
- 开发步骤：复用 HA 状态导出能力，补齐完整状态字符串映射与 `unknown` fallback。
- 验收重点：不再做三态压缩。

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
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{"present": false}
```
```json
{"present": true, "leader_address": "127.0.0.1:50051", "view_version": 1}
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "Internal server error", "timestamp": 0}
```

##### 和 Mooncake 对比
- 语义上仅能近似 leader view，和 Mooncake 的“观测到 leader view”不完全一致。
- 响应中不能出现 `role` 字段。
- `view_version` 仅在 leader view 数据源可用时返回；不可用时直接省略，不造假。

##### 数据来源和开发步骤
- 数据来源/依赖：`haEnable`、`isLeader_`、`discoveryURL`。
- 开发步骤：复用角色判断，leader 时返回地址；未观测到则只返回 `present=false`；`view_version` 数据源未就绪时保持省略。
- 验收重点：响应中不能出现 `role` 字段。

### 3.11 `GET /query_key?key=...`

##### 接口URL
```
GET /query_key?key=...
```

##### 功能描述
- 查询单个 key，并对齐 Mooncake 行式 `buffer_descriptor` 输出。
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
| `size_` | replica 字节大小 | Mooncake `buffer_descriptor` / 待补齐映射 |
| `buffer_address_` | replica 缓冲区地址 | 需补真实数据源 |
| `protocol_` | replica 访问协议 | 需补与 Mooncake 对齐的协议映射 |
| `transport_endpoint_` | replica 访问端点 | 需补真实数据源 |
| `OBJECT_NOT_FOUND` / `REPLICA_IS_NOT_READY` | 底层错误字符串 | Mooncake / 底层错误枚举 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/query_key?key=key_a"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：逐行文本输出，每行一个 `buffer_descriptor` JSON。
- 失败：查询失败返回底层错误字符串；service plane 未激活时返回统一 JSON 错误体。
- 状态码：成功 `200`；查询失败 `404`；service plane 未激活 `503`；异常失败 `500`。
- Content-Type：成功与 `404` 失败为 `text/plain; version=0.0.4`；`503` 失败为 `application/json; charset=utf-8`。

##### 返回成功示例
```text
{"size_":100,"buffer_address_":4096,"protocol_":"tcp","transport_endpoint_":"127.0.0.1:50051"}
{"size_":100,"buffer_address_":8192,"protocol_":"tcp","transport_endpoint_":"127.0.0.1:50052"}
```

##### 返回失败示例
```text
OBJECT_NOT_FOUND
```
```text
REPLICA_IS_NOT_READY
```
```json
{"success": false, "error_code": -1011, "error_message": "service plane is not active"}
```

##### 和 Mooncake 对比
- 目标成功体对齐 Mooncake 行式 `buffer_descriptor`。
- 当前 MemCache 仍缺真实 `buffer_address_` / `transport_endpoint_` 数据源，未补齐前不得用 `rank/medium/valid` 冒充完成对齐。
- 需按 Mooncake 口径去掉 HTTP 层缺参 400。

##### 数据来源和开发步骤
- 数据来源/依赖：`MmcMetaManager::Query()`；`MemObjQueryInfo`。
- 开发步骤：先补齐 `buffer_address_` / `protocol_` / `transport_endpoint_` 的可审计来源，再把整块 JSON 改为 Mooncake 行式输出。
- 验收重点：字段名和错误文本按 Mooncake 口径输出；未补齐关键字段前不得宣称对齐完成。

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
| `success` | 批量查询是否在 handler 层成功处理 | Mooncake `/batch_query_keys` 结构 |
| `data{}` | 按 key 映射的查询结果对象 | BatchQuery RPC |
| `ok` | 单 key 查询是否成功 | BatchQuery RPC |
| `values[]` | 单 key 的 replica 描述符数组 | `/query_key` 同源字段 |
| `size_` / `buffer_address_` / `protocol_` / `transport_endpoint_` | 单 replica 的 Mooncake 字段集 | `/query_key` 目标口径 |
| `error` | 单 key 查询失败时的错误字符串 | Mooncake `/batch_query_keys` 结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/batch_query_keys?keys=key_a,key_b"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 成功：JSON，包含 `success=true` 和 `data` 映射。
- 失败：顶层返回 `success=false` + `error`。
- 状态码：缺少/空 `keys` 为 `400`；service plane 未激活为 `503`；异常失败为 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{
  "success": true,
  "data": {
    "key_a": {"ok": true, "values": [{"size_": 100, "buffer_address_": 4096, "protocol_": "tcp", "transport_endpoint_": "127.0.0.1:50051"}]},
    "key_b": {"ok": false, "error": "OBJECT_NOT_FOUND"}
  }
}
```

##### 返回失败示例
```json
{"success": false, "error": "No keys provided. Use ?keys=key1,key2,..."}
```
```json
{"success": false, "error": "service plane is not active"}
```
```json
{"success": false, "error": "batch query failed"}
```

##### 和 Mooncake 对比
- 目标返回结构对齐 Mooncake；单 key 失败时使用 `error`，不再伪造失败 `values`。
- 当前 MemCache 同样受 `buffer_address_` / `transport_endpoint_` 数据源缺口约束，未补齐前不得宣称完成对齐。
- `keys` 按逗号直接 split；当前冻结为“单个 key 不允许包含逗号”。
- `values[]` 允许为空数组，`ok=true` 不代表一定有值。
- `success` 只表示 handler 层处理成功，不代表每个 key 都成功。

##### 数据来源和开发步骤
- 数据来源/依赖：`HandleBatchQuery()` -> `MmcMetaMgrProxy::BatchQuery()` -> `MmcMetaManager::Query()`。
- 开发步骤：新增 HTTP handler，复用 batch query RPC，输出与 `/query_key` 同源的 Mooncake 字段；关键字段未补齐前只冻结契约，不宣称对齐完成。
- 验收重点：每个 key 只能二选一返回 `values` 或 `error`。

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
- 失败：service plane 未激活时返回统一 JSON 错误体；后端失败时返回 `Failed to get all keys`。
- 状态码：成功 `200`；后端失败 `500`；service plane 未激活 `503`。
- Content-Type：成功与 `500` 失败为 `text/plain; version=0.0.4`；`503` 失败为 `application/json; charset=utf-8`。

##### 返回成功示例
```text
key_2
key_1
```

##### 返回失败示例
```json
{"success": false, "error_code": -1011, "error_message": "service plane is not active"}
```
```text
Failed to get all keys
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
- 状态码：成功 `200`；后端失败 `500`；service plane 未激活 `503`。
- Content-Type：成功与 `500` 失败为 `text/plain; version=0.0.4`；`503` 失败为 `application/json; charset=utf-8`。

##### 返回成功示例
```text
rank-0-hbm
rank-1-hbm
rank-0-dram
rank-1-dram
```

##### 返回失败示例
```json
{"success": false, "error_code": -1011, "error_message": "service plane is not active"}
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
- 失败：service plane 未激活时返回统一 JSON 错误体；查询失败返回 `Failed to query segment`。
- 状态码：成功 `200`；查询失败 `500`；service plane 未激活 `503`；不额外引入缺参 `400`。
- Content-Type：成功与 `500` 失败为 `text/plain; version=0.0.4`；`503` 失败为 `application/json; charset=utf-8`。

##### 返回成功示例
```text
rank-0-hbm
Used(bytes): 368640
Capacity(bytes) : 5368709120
```

##### 返回失败示例
```json
{"success": false, "error_code": -1011, "error_message": "service plane is not active"}
```
```text
Failed to query segment
```

##### 和 Mooncake 对比
- 当前项目仍沿用 `segment_id` 语义，与 Mooncake 线下 segment 名可能不同。
- 不额外引入缺参 `400`。
- 不会对缺少 `segment` 单独返回 `400`。
- 成功体最后一行后面带换行。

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
- 当前不支持 drain job 创建；直接返回 JSON 错误。
- 所属/开发属性：Master Admin HTTP；当前不支持。
- 当前现状：当前 MemCache 无 drain job registry / scheduler / 持久化状态存储。

##### 请求方法
POST

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| segments | array[string] | 是 | 源 segment 列表（来源：Mooncake 已确认契约） |
| target_segments | array[string] | 否 | 目标 segment 列表；允许为空，空时由系统选择候选 target |
| max_concurrency | integer | 否 | 并发度；默认 `4` |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 是否成功 | 统一错误结构 |
| `error_code` | 本项目错误码（整数） | 统一错误结构 |
| `error_message` | 错误信息 | 统一错误结构 |

##### CURL请求示例
```bash
curl -X POST "http://127.0.0.1:8000/api/v1/drain_jobs" \
  -H "Content-Type: application/json" \
  -d '{"segments":["segment-a"],"target_segments":[],"max_concurrency":4}'
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 失败：统一 JSON 错误体，错误信息为 `当前不支持`。
- 状态码：`501`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回失败示例
```json
{"success": false, "error_code": -501, "error_message": "当前不支持"}
```

##### 和 Mooncake 对比
- 当前 MemCache 无对应子系统，直接返回不支持错误。

##### 数据来源和开发步骤
- 数据来源/依赖：scheduler / registry / 持久化，当前均缺失。
- 开发步骤：直接返回 JSON 错误，不做壳子实现。
- 验收重点：确认接口明确返回不支持。

### 3.17 `GET /api/v1/drain_jobs/query?job_id=...`

##### 接口URL
```
GET /api/v1/drain_jobs/query?job_id=...
```

##### 功能描述
- 当前不支持 drain job 查询；直接返回 JSON 错误。
- 所属/开发属性：Master Admin HTTP；当前不支持。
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
| `success` | 是否成功 | 统一错误结构 |
| `error_code` | 本项目错误码（整数） | 统一错误结构 |
| `error_message` | 错误信息 | 统一错误结构 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/drain_jobs/query?job_id=123456789-987654321"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 失败：统一 JSON 错误体，错误信息为 `当前不支持`。
- 状态码：`501`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回失败示例
```json
{"success": false, "error_code": -501, "error_message": "当前不支持"}
```

##### 和 Mooncake 对比
- 当前 MemCache 无对应子系统，直接返回不支持错误。

##### 数据来源和开发步骤
- 数据来源/依赖：job status 存储与查询 API，当前缺失。
- 开发步骤：直接返回 JSON 错误，不做壳子实现。
- 验收重点：确认接口明确返回不支持。

### 3.18 `POST /api/v1/drain_jobs/cancel?job_id=...`

##### 接口URL
```
POST /api/v1/drain_jobs/cancel?job_id=...
```

##### 功能描述
- 当前不支持 drain job 取消；直接返回 JSON 错误。
- 所属/开发属性：Master Admin HTTP；当前不支持。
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
| `success` | 是否成功 | 统一错误结构 |
| `error_code` | 本项目错误码（整数） | 统一错误结构 |
| `error_message` | 错误信息 | 统一错误结构 |

##### CURL请求示例
```bash
curl -X POST "http://127.0.0.1:8000/api/v1/drain_jobs/cancel?job_id=123456789-987654321"
```
【备注】示例使用文档中的样例参数值。

##### 返回格式
- 失败：统一 JSON 错误体，错误信息为 `当前不支持`。
- 状态码：`501`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回失败示例
```json
{"success": false, "error_code": -501, "error_message": "当前不支持"}
```

##### 和 Mooncake 对比
- 当前 MemCache 无对应子系统，直接返回不支持错误。

##### 数据来源和开发步骤
- 数据来源/依赖：job registry / cancel 标记 / 执行器协同，当前均缺失。
- 开发步骤：直接返回 JSON 错误，不做壳子实现。
- 验收重点：确认接口明确返回不支持。

### 3.19 `GET /api/v1/segments/status?segment=...`

##### 接口URL
```
GET /api/v1/segments/status?segment=...
```

##### 功能描述
- 查询 segment 当前状态，先实现存在性判断。
- 所属/开发属性：Master Admin HTTP；新增最小状态接口。
- 当前现状：当前 MemCache 无该 REST；但可复用 `GetAllSegmentInfo()` 判断存在性。

##### 请求方法
GET

##### 请求参数
| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| segment | string | 是 | 待查询 segment（来源：请求 query，必须存在且非空） |

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `segment` | 被查询的 segment | 请求参数 |
| `status` / `status_name` | segment 状态 | `GetAllSegmentInfo()` 与后续状态机 |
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
- 状态码：成功 `200`；缺参 `400`；segment 不存在或未挂载 `404`；service plane 未激活 `503`。
- Content-Type：`application/json; charset=utf-8`。

##### 状态枚举
- `UNDEFINED`
- `OK`
- `DRAINING`
- `DRAINED`
- `UNMOUNTING`

##### 返回成功示例
```json
{"success": true, "segment": "rank-0-hbm", "status": 1, "status_name": "OK", "error_code": 0, "error_message": ""}
```

##### 返回失败示例
```json
{"success": false, "error_code": -600, "error_message": "Missing segment query parameter"}
```
```json
{"success": false, "error_code": -101, "error_message": "SEGMENT_NOT_FOUND"}
```
```json
{"success": false, "error_code": -1011, "error_message": "service plane is not active"}
```

##### 和 Mooncake 对比
- 当前只实现最小状态集。
- `status_name` 需要补齐 Mooncake 的完整枚举口径。
- 成功响应里的 `error_code` 固定为 `0`，`error_message` 固定为空字符串。
- 不允许用 `200 + UNDEFINED` 伪装不存在的 segment。

##### 数据来源和开发步骤
- 数据来源/依赖：`GetAllSegmentInfo()` + `segment_id` 匹配。
- 开发步骤：先做存在性判断，再逐步接入更完整状态机。
- 验收重点：不允许用 `200 + UNDEFINED` 伪装不存在的 segment。

### 3.20 `GET /api/v1/capacity/usage`

##### 接口URL
```
GET /api/v1/capacity/usage
```

##### 功能描述
- 统计 HBM/DRAM 的容量使用情况。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST，但底层 `GetUsedInfo()` 已可取 total/used bytes。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `gpu` / `cpu` | 分介质容量使用情况 | `HBM -> gpu`、`DRAM -> cpu` |
| `total_bytes` | 总容量字节数 | `GetUsedInfo()` |
| `used_bytes` | 已用容量字节数 | 同上 |
| `free_bytes` | 剩余容量字节数 | 同上 |
| `usage_ratio` | 使用率 | 同上 |
| `data_source_ready` | 数据源是否就绪 | 本计划统一统计口径 |
| `degraded` | 是否降级 | 本计划统一统计口径 |
| `timestamp` | 采样时间 | 本计划统一统计口径 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/capacity/usage"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`capacity usage data source unavailable`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": true, "degraded": false, "gpu": {"total_bytes": 0, "used_bytes": 0, "free_bytes": 0, "usage_ratio": 0}, "cpu": {"total_bytes": 0, "used_bytes": 0, "free_bytes": 0, "usage_ratio": 0}}
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "capacity usage data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 当前项目对外不暴露 `block` 概念，统一按容量字节口径输出。
- 空介质返回 0，不报错。

##### 数据来源和开发步骤
- 数据来源/依赖：`MmcGlobalAllocator::GetUsedInfo(totalSize, usedSize)`。
- 开发步骤：读取 HBM/DRAM 总量与已用量，直接输出容量字节统计，空介质返回 0 不报错。
- 验收重点：字段齐全、单位明确、空介质场景不报错。

### 3.21 `GET /api/v1/capacity/segment_remaining`

##### 接口URL
```
GET /api/v1/capacity/segment_remaining
```

##### 功能描述
- 统计每个 segment 的剩余容量。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST，但已有 per-segment `capacity/allocatedSize`。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `segments[]` | 每个 segment 的剩余统计 | `GetAllSegmentInfo()` |
| `segment_name` | segment 名 | `segment_id = rank-<rank>-<medium-lower>` |
| `medium` | 介质类型 | `GetAllSegmentInfo()` |
| `total_bytes` / `used_bytes` / `remaining_bytes` | 容量统计 | `capacity` / `allocatedSize` |
| `remaining_ratio` | 剩余比例 | 计算值 |
| `data_source_ready` / `degraded` | 数据源与降级状态 | 本计划统一统计口径 |
| `timestamp` | 采样时间 | 本计划统一统计口径 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/capacity/segment_remaining"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`segment remaining data source unavailable`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": true, "degraded": false, "segments": [{"segment_name": "rank-0-hbm", "medium": "HBM", "total_bytes": 0, "used_bytes": 0, "remaining_bytes": 0, "remaining_ratio": 0}]}
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "segment remaining data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- `segment_name` 与 `/get_all_segments` 的 `segment_id` 规则一致。
- 无明显偏离。

##### 数据来源和开发步骤
- 数据来源/依赖：`GetAllSegmentInfo()`；`segment_name = segment_id = rank-<rank>-<medium-lower>`。
- 开发步骤：枚举全部 segment 并计算剩余量与比例。
- 验收重点：`segment_name` 与 `/get_all_segments` 的 `segment_id` 规则一致。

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
| `usage` | 容量使用汇总 | `capacity/usage` |
| `segment_remaining` | segment 剩余汇总 | `capacity/segment_remaining` |
| `data_source_ready` / `degraded` | 汇总可用性 | 子接口状态 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/capacity/summary"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`capacity summary unavailable`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": true, "degraded": false, "usage": {...}, "segment_remaining": {...}}
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "capacity summary unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 无。
- 复用明细接口，不重复造数。

##### 数据来源和开发步骤
- 数据来源/依赖：依赖 `capacity/usage` 与 `capacity/segment_remaining`。
- 开发步骤：优先完成两个明细接口，summary 复用而不重复造数。
- 验收重点：先做明细，再做 summary。

### 3.23 `GET /api/v1/efficiency/key_hit_rate`

##### 接口URL
```
GET /api/v1/efficiency/key_hit_rate
```

##### 功能描述
- 统计 key 命中率，定义为 `get key 成功次数 / get key 总次数`，当前仅可先降级落地。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST，且仓内无真实数据源。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `total_get_keys` | get key 总次数；batch get 按 key 数量累计 | 单 key get + batch get key 级统计 |
| `hit_get_keys` | get key 成功次数；batch get 按命中 key 数量累计 | 单 key get + batch get key 级统计 |
| `hit_rate` | key 命中率 | `hit_get_keys / total_get_keys` |
| `data_source_ready` | 数据源是否就绪 | 本计划统一统计口径 |
| `degraded` | 是否降级 | 本计划统一统计口径 |
| `timestamp` | 采样时间 | 本计划统一统计口径 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/efficiency/key_hit_rate"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON，先允许 0 值降级结构。
- 失败：`key hit rate data source unavailable`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "total_get_keys": 0, "hit_get_keys": 0, "hit_rate": 0}
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "key hit rate data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 统计口径已改为 key 命中率，不再使用前缀共享语义。
- batch get 必须按 key 数量累计，不能按请求数累计。
- 未接入数据源前只返回 0 值降级结构，不能写成真实命中率。

##### 数据来源和开发步骤
- 数据来源/依赖：需要单 key get 与 batch get 的 key 级命中统计埋点或等价聚合来源。
- 开发步骤：先冻结 schema 和 key 级统计口径；batch get 按 key 数量累计，未接入数据源前返回 0 值降级结构。
- 验收重点：不得把占位值写成真实命中率。

### 3.24 `GET /api/v1/efficiency/summary`

##### 接口URL
```
GET /api/v1/efficiency/summary
```

##### 功能描述
- 聚合 efficiency 域当前可落地明细接口的摘要。
- 所属/开发属性：MemCache 扩展；聚合摘要接口。
- 当前现状：当前 MemCache 无该 REST。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `key_hit_rate` | key 命中率摘要 | `key_hit_rate` 明细接口 |
| `data_source_ready` / `degraded` | 汇总可用性 | 子接口状态 |
| `timestamp` | 采样时间 | 本计划统一统计口径 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/efficiency/summary"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`efficiency summary unavailable`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "key_hit_rate": {...}}
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "efficiency summary unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 当前仅依赖 `key_hit_rate` 明细接口。
- summary 必须复用明细口径。

##### 数据来源和开发步骤
- 数据来源/依赖：依赖 `key_hit_rate` 明细接口。
- 开发步骤：summary 透传子项状态，任一子项未就绪时也要可审计。
- 验收重点：summary 必须复用明细口径。

### 3.25 `GET /api/v1/analysis/alloc_free_latency`

##### 接口URL
```
GET /api/v1/analysis/alloc_free_latency
```

##### 功能描述
- 统计 allocate/free 延迟分布，数据来源为 ptracer 聚合，并补充必要的 alloc/free 打点。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST；已有 `/metrics/ptracer`，但当前结果尚未包含 local server 打点，且 alloc/free 对应打点尚未补齐。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `allocate` / `free` | allocate/free 两类延迟汇总 | 从 `/metrics/ptracer` 结果解析并聚合（新增 alloc/free 打点） |
| `avg_us` / `p50_us` / `p95_us` / `p99_us` / `max_us` | 延迟统计值 | 窗口聚合 |
| `data_source_ready` / `degraded` | 数据源与降级状态 | 本计划统一统计口径 |
| `timestamp` | 采样时间 | 本计划统一统计口径 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/analysis/alloc_free_latency"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON，先返回 0 值降级结构。
- 失败：`alloc/free latency data source unavailable`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "allocate": {"avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0}, "free": {"avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0}}
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "alloc/free latency data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 数据源路径已明确为 `/metrics/ptracer` 聚合结果，但 alloc/free 对应样本尚未补齐。
- 字段层级和单位 `us` 必须固定。

##### 数据来源和开发步骤
- 数据来源/依赖：依赖 `/metrics/ptracer` 聚合结果；需要在 `MmcBlobAllocator::Alloc/Release` 或等价路径新增 alloc/free 打点，并确保 local server 打点已汇总到 `/metrics/ptracer`。
- 开发步骤：先冻结 schema；补齐 alloc/free 打点，并完成 `/metrics/ptracer` 的 meta + local 汇总后，从 `/metrics/ptracer` 结果解析并计算 `allocate/free` 延迟，未接入真实样本前返回 0 值降级结构。
- 验收重点：analysis 返回必须由 `/metrics/ptracer` 结果计算，字段层级和单位 `us` 必须固定。

### 3.26 `GET /api/v1/analysis/swap_bandwidth`

##### 接口URL
```
GET /api/v1/analysis/swap_bandwidth
```

##### 功能描述
- 统计 swap 带宽，当前为占位接口。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST；相关 copy / IO / tier 迁移打点主要在 local server，且当前 `/metrics/ptracer` 尚未覆盖这些 local 打点。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `swap_in_bytes_per_sec` | swap 进入带宽 | 从 `/metrics/ptracer` 结果计算（swap in bytes 打点） |
| `swap_out_bytes_per_sec` | swap 流出带宽 | 从 `/metrics/ptracer` 结果计算（swap out bytes 打点） |
| `peak_bytes_per_sec` | 峰值带宽 | 计算值 |
| `data_source_ready` / `degraded` | 数据源与降级状态 | 本计划统一统计口径 |
| `timestamp` | 采样时间 | 本计划统一统计口径 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/analysis/swap_bandwidth"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON，先返回降级结构。
- 失败：`swap bandwidth data source unavailable`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "swap_in_bytes_per_sec": 0, "swap_out_bytes_per_sec": 0, "peak_bytes_per_sec": 0}
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "swap bandwidth data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- swap 定义未达成一致。
- 当前为占位接口，需先冻结边界，并先把 local 侧 swap 打点汇总到 `/metrics/ptracer`。

##### 数据来源和开发步骤
- 数据来源/依赖：依赖 `/metrics/ptracer` 聚合结果；需先冻结 swap 边界，再在 copy / IO / tier 迁移路径补齐 bytes 级打点，并把相关 local 打点汇总到 `/metrics/ptracer`。
- 开发步骤：先冻结 schema 和带宽单位；完成 local ptracer 拉取、`/metrics/ptracer` 汇总与窗口 delta 计算逻辑后，再从 `/metrics/ptracer` 结果计算带宽，数据源未决前返回降级结构。
- 验收重点：文档里必须写明这是占位接口；analysis 返回必须从 `/metrics/ptracer` 结果计算。

### 3.27 `GET /api/v1/analysis/transfer_latency`

##### 接口URL
```
GET /api/v1/analysis/transfer_latency
```

##### 功能描述
- 统计传输延迟，基于 ptracer 做聚合。
- 所属/开发属性：MemCache 扩展；新增统计接口。
- 当前现状：当前 MemCache 无该 REST；相关传输打点主要位于 local server，且当前 `/metrics/ptracer` 尚未覆盖这些 local 打点。

##### 请求方法
GET

##### 请求参数
无

##### 返回字段解释
| 字段 | 含义 | 来源 |
|---|---|---|
| `avg_us` / `p50_us` / `p95_us` / `p99_us` / `max_us` | 传输延迟统计 | 从 `/metrics/ptracer` 结果解析并聚合 |
| `data_source_ready` / `degraded` | 数据源与降级状态 | 本计划统一统计口径 |
| `timestamp` | 采样时间 | 本计划统一统计口径 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/analysis/transfer_latency"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON，先返回降级结构。
- 失败：`transfer latency data source unavailable`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0}
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "transfer latency data source unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 不要把 `/metrics/ptracer` 原始文本透传成最终接口。
- 样本边界仍待补充设计。

##### 数据来源和开发步骤
- 数据来源/依赖：依赖 `/metrics/ptracer` 聚合结果；需要把 local server 中与传输相关的 `TP_MMC_LOCAL_*`、`TP_SMEM_BM_*`、`TP_MMC_CLIENT_*` 等样本汇总到 `/metrics/ptracer`，再做统一归类与聚合。
- 开发步骤：先冻结 schema；完成 local ptracer 拉取与 `/metrics/ptracer` 汇总后，从 `/metrics/ptracer` 结果解析 transfer 样本并计算延迟统计。
- 验收重点：不要把 local ptracer 原始快照直接绕过 `/metrics/ptracer` 供 analysis 使用；analysis 数据必须来自 `/metrics/ptracer` 结果。

### 3.28 `GET /api/v1/analysis/summary`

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
| `timestamp` | 采样时间 | 本计划统一统计口径 |

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/analysis/summary"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`analysis summary unavailable`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "alloc_free_latency": {...}, "swap_bandwidth": {...}, "transfer_latency": {...}}
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "analysis summary unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 依赖三个 analysis 明细接口。
- summary 必须复用子接口口径。

##### 数据来源和开发步骤
- 数据来源/依赖：依赖三个 analysis 明细接口。
- 开发步骤：明细接口先完成 schema 冻结，summary 透传各子项数据和状态。
- 验收重点：summary 必须复用子接口口径。

### 3.29 `GET /api/v1/observability/summary`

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

##### CURL请求示例
```bash
curl "http://127.0.0.1:8000/api/v1/observability/summary"
```
【备注】示例使用文档中给出的本地默认监听地址 `http://127.0.0.1:8000`。

##### 返回格式
- 成功：JSON。
- 失败：`observability summary unavailable`。
- 状态码：成功 `200`；失败 `500`。
- Content-Type：`application/json; charset=utf-8`。

##### 返回成功示例
```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "capacity": {...}, "efficiency": {...}, "analysis": {...}}
```

##### 返回失败示例
```json
{"success": false, "error_code": 500, "error_message": "observability summary unavailable", "timestamp": 0}
```

##### 和 Mooncake 对比
- 依赖 `capacity/summary`、`efficiency/summary`、`analysis/summary`。
- 必须最后实现，不能跳过前置接口直接先做总摘要。

##### 数据来源和开发步骤
- 数据来源/依赖：依赖 `capacity/summary`、`efficiency/summary`、`analysis/summary`。
- 开发步骤：必须最后实现，且只在三个子域 summary 完成后聚合。
- 验收重点：不能跳过前置接口直接先做总摘要。

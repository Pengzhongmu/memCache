# MemCache REST 接口对齐与扩展最终计划

## 1. 目的

### 1.1 文档定位

本文档是 **MemCache REST 接口最终冻结计划**，用于一次性明确：

- 本轮 REST 工作的目标范围
- 已冻结的接口契约与技术决策
- 允许降级/固定返回 `501` 的边界
- 推荐开发顺序与验收口径

本文件评审通过后，`doc/memcache_restful_api.md` 作为**对外接口契约文档**，代码实现按两份文档同步收敛。

### 1.2 范围

本文档覆盖三类接口：

1. **Metadata 对齐接口**
2. **Admin 管理接口**
3. **MemCache 扩展观测接口**

### 1.3 已冻结总原则

#### 1.3.1 单端口

- 只保留一个 HTTP 端口。
- 统一监听配置：`ock.mmc.meta_service.metrics_url`
- 默认值：`http://127.0.0.1:8000`
- 不拆 Metadata/Admin 双端口。

#### 1.3.2 兼容策略

- Mooncake 对齐接口采用**接口级兼容**，优先对齐：方法、路径、成功体形态、主要状态码。
- **不复制 Mooncake 的历史瑕疵**：所有必填 query 参数缺失或为空时，统一返回 `400`。
- **不允许伪对齐**：缺真实数据源时，不得用现有字段冒充 Mooncake 字段语义已完成。

#### 1.3.3 `/health` 冻结规则

- 物理上只保留一个 `GET /health`。
- 返回统一 JSON。
- 不再保留 Metadata 纯文本 `OK` 版本。
- 即使服务未 ready，`/health` 也优先返回 `200`，通过 `service_ready=false` 表达未就绪。

#### 1.3.4 `/metrics` 与 `/metrics/summary` 冻结规则

- `/metrics` 采用 **MemCache 原生 Prometheus 契约**。
- 本轮 **不再要求** 克隆 Mooncake `master_*` 指标全集。
- 本轮明确迁移 **第1批 + 第2批** 可落地字段，并同步收口 `/metrics/summary`。
- `/metrics/summary` 采用 MemCache 单行摘要格式，不再沿用旧多行格式。

#### 1.3.5 文档优先

- 先冻结计划文档与 API 文档，再编码。
- 同路径同方法已有接口，必须直接改造，不新增近似接口绕开兼容要求。

#### 1.3.6 降级与不支持策略

- **统计类接口**：真实数据源未接入时，允许返回最终 schema 的 0 值结构，同时返回 `data_source_ready=false`、`degraded=true`。
- **当前明确不做的接口**：直接返回 `501` + 统一 JSON 错误体。
- 不允许把占位结果写成“真实统计已完成”。

#### 1.3.7 推进口径

- 允许进入全量编码推进。
- 但所有未闭环能力必须在文档中明确标注为 `partial alignment`、`degraded` 或 `source pending`。
- 不允许把半对齐结果写成“已完成 Mooncake 对齐”。

### 1.4 已冻结技术决策

#### 1.4.1 HTTP 依赖注入方式

`MmcHttpServer` 不能继续只持有 `MmcMetaManagerPtr`。本轮直接拍板：**直接扩展 `MmcHttpServer` 构造参数**，向 HTTP 层显式注入以下只读依赖：

- `MmcMetaManagerPtr`
- `ock::smem::StorePtr`
- Meta 配置快照（至少包含 `haEnable`、`discoveryURL`、`httpURL`）
- HA 状态读取能力
- 服务就绪态读取能力

不单独新增中间 RuntimeContext 对象；由启动链路直接把所需依赖传入 `MmcHttpServer`。

#### 1.4.2 HA 快照模型

本轮直接拍板：新增只读 HA 快照导出能力，最少包含：

- `role`: `leader | standby | unknown`
- `ha_state`: `starting | standby | serving | unknown`
- `leader_address`
- `view_version`

冻结规则：

- 当前无法稳定映射到上述三种真实状态的内部状态，一律映射为 `unknown`
- `leader_address` 无稳定来源时，固定返回 `unknown`
- `view_version` 无稳定来源时，固定返回 `0`

#### 1.4.3 服务就绪态

本轮直接拍板：新增统一的 `service_ready` 判定，满足以下条件才算 ready：

- MetaService 已成功启动
- HTTP listen 已成功建立
- HTTP 依赖注入已完成

`/health` 使用该状态填充 `service_ready`；其余依赖 service plane 的接口可在未 ready 时返回 `503`。

#### 1.4.4 Query 描述符模型

为支持 `/query_key` 与 `/batch_query_keys`，本轮直接拍板：扩展查询结果模型，目标字段最少包括：

- `size_`
- `buffer_address_`
- `protocol_`
- `transport_endpoint_`
- `ready_`
- `error_text_`

其中：

- `buffer_address_` 优先沿 `MmcMemBlobDesc.gva_` 链路打通，并形成可审计映射
- `protocol_` 冻结映射为配置项 `ock.mmc.local_service.protocol`，不能直接复用现有 `prot_`
- `transport_endpoint_` 目标来源为 `rpc_meta` 链路解析结果

在上述字段没有真实来源前，允许按 **partial alignment** 方式推进实现，但必须明确标注 `source pending`，且不得对外宣称已完成对齐。

#### 1.4.5 Segment 状态接口

`/api/v1/segments/status` 本轮只做**最小可用版**：

- 已存在 segment：返回 `OK`
- 不存在：返回 `404 SEGMENT_NOT_FOUND`

`DRAINING / DRAINED / UNMOUNTING` 作为保留枚举，不在本轮强行补状态机。

#### 1.4.6 drain job 接口

以下接口本轮不实现子系统，直接固定返回 `501`：

- `POST /api/v1/drain_jobs`
- `GET /api/v1/drain_jobs/query`
- `POST /api/v1/drain_jobs/cancel`

#### 1.4.7 完整对齐前置条件

以下事项在进入对应接口**完整对齐验收**前必须先完成：

- `MmcHttpServer` 构造注入扩展完成
- `StorePtr`、HA 快照、`service_ready` 可被 HTTP 层只读访问

未完成前，以下接口允许编码推进，但只能以 `partial` / `source pending` 状态推进，不能宣称完成对齐：

- `/metadata`
- `/health`
- `/role`
- `/ha_status`
- `/leader`
- `/metrics/summary`

### 1.5 当前代码事实基线

#### 1.5.1 当前已有路由

- `GET /health`
- `GET /get_all_keys`
- `GET /query_key`
- `GET /get_all_segments`
- `GET /metrics`
- `GET /metrics/summary`
- `GET /metrics/ptracer`

#### 1.5.2 当前已确认能力

- config store 已在 `MmcMetaService` 内启动
- BatchQuery RPC 已存在
- segment 容量信息已存在
- ptracer 已存在

#### 1.5.3 当前已确认缺口

- HTTP 层无法直接访问 `confStore_`
- HTTP 层无法直接访问 HA 快照与就绪态
- `/query_key` 与 `/batch_query_keys` 当前源码链路只稳定提供 `size_`、`prot_`、`numBlobs_`、`valid_`、`blobRanks_`、`blobTypes_`
- `MmcMemBlobDesc` 虽包含 `gva_`，但当前 `Query` / HTTP 链路并未向外透出 `buffer_address_`
- `protocol_` 已拍板目标来源为 `ock.mmc.local_service.protocol`，当前仍未在查询输出链路中接通
- `transport_endpoint_` 已拍板目标来源为 `rpc_meta` 链路，当前仍未在查询输出链路中接通
- `/metrics/ptracer` 尚未完成 meta + local 聚合
- key hit rate / alloc-free / swap / transfer 真实统计链路未完成
- drain job 子系统不存在

### 1.6 统一约定

#### 1.6.1 通用字段

- `timestamp`：Unix epoch 毫秒；仅用于 Extension 观测接口及 JSON 错误体，Metadata / Admin 接口的成功体不含此字段
- `segment_id` / `segment_name`：`rank-<rank>-<medium-lower>`
- 容量单位：`bytes`
- 延迟单位：`us`
- 带宽单位：`bytes_per_sec`
- 比例范围：`[0, 1]`

#### 1.6.2 Content-Type

- Mooncake 风格文本接口成功响应：`text/plain; version=0.0.4`
- 一般纯文本接口成功响应：`text/plain; charset=utf-8`
- JSON 成功响应：`application/json; charset=utf-8`
- Prometheus 指标响应：`text/plain; version=0.0.4`

#### 1.6.3 JSON 错误体

统一 JSON 错误体：

```json
{
  "success": false,
  "error_code": 500,
  "error_message": "Internal server error",
  "timestamp": 0
}
```

#### 1.6.4 开发阶段划分

- **P1：核心管理接口**
- **P2：查询对齐与 ptracer 汇总**
- **P3：扩展统计与最终汇总**

### 1.7 相对 Mooncake 的明确偏离项

以下差异属于本轮明确拍板的**有意偏离**，不是遗漏，也不是待确认项：

1. 采用**单端口**，不复制 Mooncake Metadata/Admin 双端口模型。
2. 只保留一个 JSON `/health`，不保留 Metadata 纯文本 `OK` 健康检查。
3. `/metrics` 与 `/metrics/summary` 采用 MemCache 原生契约，不克隆 Mooncake `master_*` 指标全集及其 summary 结构。
4. 所有必填 query 参数缺失或为空统一返回 `400`，不复制 Mooncake 在部分接口上的历史宽松行为。
5. `/query_segment` 采用 JSON 成功体，不沿用 Mooncake 文本三行格式。
6. `drain_jobs` 三个接口本轮固定返回 `501`，不实现 Mooncake drain job 子系统。
7. `/api/v1/segments/status` 本轮只交付最小可用版：存在即 `OK`，不存在即 `404 SEGMENT_NOT_FOUND`。

---

## 2. 全量 REST 接口总表

| 接口组 | 方法 | 路径 | 最终结论 | 交付阶段 | 核心依赖 |
|---|---|---|---|---|---|
| Metadata | GET | `/metadata?key=...` | 新增，原样返回 value | P1 | `StorePtr` 注入 |
| Metadata | PUT | `/metadata?key=...` | 新增，保留 `rpc_meta` 重复保护 | P1 | `StorePtr` 注入 |
| Metadata | DELETE | `/metadata?key=...` | 新增，固定文本结果 | P1 | `StorePtr` 注入 |
| Admin | GET | `/health` | 统一 JSON 健康接口 | P1 | readiness + HA snapshot |
| Admin | GET | `/metrics` | MemCache 原生 Prometheus 契约 | P1 | metric snapshot |
| Admin | GET | `/metrics/summary` | 单行文本摘要 | P1 | metric snapshot + HA snapshot |
| Extension | GET | `/metrics/ptracer` | 扩展为 meta + local 聚合 | P2 | ptracer snapshot 聚合 |
| Admin | GET | `/role` | 新增，文本角色输出 | P1 | HA snapshot |
| Admin | GET | `/ha_status` | 新增，文本状态输出 | P1 | HA snapshot |
| Admin | GET | `/leader` | 新增，JSON leader 观测结果 | P1 | HA snapshot |
| Admin | GET | `/query_key?key=...` | 改造为 Mooncake 风格行式输出 | P2 | query 描述符模型 |
| Admin | GET | `/batch_query_keys?keys=...` | 新增，Mooncake 风格 JSON | P2 | BatchQuery + query 描述符模型 |
| Admin | GET | `/get_all_keys` | 保留，逐行文本 | P1 | `GetAllKeys()` |
| Admin | GET | `/get_all_segments` | 改造为逐行 `segment_id` | P1 | `GetAllSegmentInfo()` |
| Admin | GET | `/query_segment?segment=...` | 新增，返回单个 segment 容量信息 | P1 | `GetAllSegmentInfo()` |
| Admin | POST | `/api/v1/drain_jobs` | 固定返回 `501` | P1 | 无 |
| Admin | GET | `/api/v1/drain_jobs/query?job_id=...` | 固定返回 `501` | P1 | 无 |
| Admin | POST | `/api/v1/drain_jobs/cancel?job_id=...` | 固定返回 `501` | P1 | 无 |
| Admin | GET | `/api/v1/segments/status?segment=...` | 最小可用版，仅 `OK`/`404` | P3 | `GetAllSegmentInfo()` |
| Extension | GET | `/api/v1/capacity/usage` | 新增，真实统计 | P1 | `GetUsedInfo()` |
| Extension | GET | `/api/v1/capacity/segment_remaining` | 新增，真实统计 | P1 | `GetAllSegmentInfo()` |
| Extension | GET | `/api/v1/capacity/summary` | 新增，聚合前两项 | P1 | capacity 子接口 |
| Extension | GET | `/api/v1/efficiency/key_hit_rate` | 新增，先降级 | P3 | key 级命中统计 |
| Extension | GET | `/api/v1/efficiency/summary` | 新增，聚合 `key_hit_rate` | P3 | efficiency 子接口 |
| Extension | GET | `/api/v1/analysis/alloc_free_latency` | 新增，先降级 | P2 | ptracer + alloc/free 打点 |
| Extension | GET | `/api/v1/analysis/swap_bandwidth` | 新增，先降级 | P3 | ptracer + bytes 级打点 |
| Extension | GET | `/api/v1/analysis/transfer_latency` | 新增，先降级 | P3 | ptracer 聚合 |
| Extension | GET | `/api/v1/analysis/summary` | 新增，聚合 analysis 子接口 | P3 | analysis 子接口 |
| Extension | GET | `/api/v1/observability/summary` | 新增，最后实现 | P3 | 三个 summary 子域 |

---

## 3. 接口详情

### 3.1 `GET /metadata?key=...`

- **成功体**：原样返回 metadata value，不重组 JSON。
- **成功码**：`200`
- **失败码**：`400 Missing key parameter`、`404 metadata not found`、`500 Internal server error`
- **Content-Type**：成功为 `application/json`；失败为 `text/plain; charset=utf-8`
- **拍板结论**：保持与 Mooncake 一致：成功时 Header 为 `application/json`，但 Body 仍按 config store 原文透传；错误保持纯文本，不额外包装 JSON 错误体。
- **实现要点**：HTTP 层必须直接持有 `StorePtr`。

### 3.2 `PUT /metadata?key=...`

- **成功体**：`metadata updated`
- **成功码**：`200`
- **失败码**：`400 Missing key parameter`、`400 Duplicate rpc_meta key not allowed`、`500 Internal server error`
- **Content-Type**：`text/plain; charset=utf-8`
- **拍板结论**：保留 Mooncake 风格 `rpc_meta` substring 重复保护。
- **实现要点**：请求体按原始文本写入，不做 schema 校验。

### 3.3 `DELETE /metadata?key=...`

- **成功体**：`metadata deleted`
- **成功码**：`200`
- **失败码**：`400 Missing key parameter`、`404 metadata not found`、`500 Internal server error`
- **Content-Type**：`text/plain; charset=utf-8`
- **拍板结论**：删除成功与未命中采用固定文本。

### 3.4 `GET /health`

- **成功体**：

```json
{
  "status": "ok",
  "role": "leader",
  "ha_state": "serving",
  "service_ready": true,
  "leader_address": "unknown",
  "view_version": 0
}
```

- **成功码**：`200`
- **失败码**：仅异常路径返回 `500`
- **Content-Type**：`application/json; charset=utf-8`
- **拍板结论**：`/health` 永远只保留 JSON；未 ready 不返回纯文本 `OK`。
- **实现要点**：`leader_address`、`view_version` 无稳定来源时，固定返回 `unknown`、`0`。

### 3.5 `GET /metrics`

- **成功体**：Prometheus 文本。
- **成功码**：`200`
- **失败码**：`500`
- **Content-Type**：`text/plain; version=0.0.4`
- **拍板结论**：本轮冻结为 MemCache 原生指标契约，不再强制克隆 Mooncake `master_*` 全集。
- **本轮必须覆盖的指标族**：
  - **第1批（直接迁移）**
  - `memcache_alloc_operations_total`
  - `memcache_remove_operations_total`
  - `memcache_get_operations_total`
  - `memcache_evict_operations_total`
  - `memcache_stored_keys`
  - `memcache_segment_capacity_bytes{segment="..."}`
  - `memcache_segment_allocated_bytes{segment="..."}`
  - `memcache_service_ready`
  - **第2批（适配迁移）**
  - `memcache_total_capacity_bytes{medium="hbm|dram"}`
  - `memcache_allocated_bytes{medium="hbm|dram"}`
  - `memcache_query_key_requests_total`
  - `memcache_query_key_failures_total`
  - `memcache_batch_query_keys_requests_total`
  - `memcache_batch_query_keys_failures_total`
  - `memcache_get_all_keys_requests_total`
  - `memcache_get_all_keys_failures_total`
  - `memcache_get_all_segments_requests_total`
  - `memcache_get_all_segments_failures_total`
  - `memcache_query_segment_requests_total`
  - `memcache_query_segment_failures_total`
- **命名约定**：
  - Prometheus 指标仍使用 `memcache_*`
  - 语义上对齐 Mooncake 的 key count / capacity / allocated / request / failure 能力
  - 不直接引入 Mooncake `master_*`、`ha_*`、`file_storage_*` 原名族

### 3.6 `GET /metrics/summary`

- **成功体**：固定单行文本，例如：

```text
role=leader state=serving service_ready=true degraded=true keys=2 hbm_used=368640/5368709120 dram_used=0/5368709120 alloc=68 get=68 remove=0 evict=0 query_key_req=12 query_key_fail=1 batch_query_req=3 batch_query_fail=0 get_all_keys_req=4 get_all_keys_fail=0 get_all_segments_req=2 get_all_segments_fail=0 query_segment_req=5 query_segment_fail=1
```

- **成功码**：`200`
- **失败码**：`500`
- **Content-Type**：`text/plain; version=0.0.4`
- **拍板结论**：采用 MemCache 单行摘要，不再输出旧多行文本。
- **字段顺序固定**：
  1. `role`
  2. `state`
  3. `service_ready`
  4. `degraded`
  5. `keys`
  6. `hbm_used`
  7. `dram_used`
  8. `alloc`
  9. `get`
  10. `remove`
  11. `evict`
  12. `query_key_req`
  13. `query_key_fail`
  14. `batch_query_req`
  15. `batch_query_fail`
  16. `get_all_keys_req`
  17. `get_all_keys_fail`
  18. `get_all_segments_req`
  19. `get_all_segments_fail`
  20. `query_segment_req`
  21. `query_segment_fail`
- **实现要点**：
  - 第1批与第2批字段全部进入摘要
  - `hbm_used` / `dram_used` 格式固定为 `<used>/<total>`
  - 字段缺少真实来源时允许按 `0/false` 降级填充，并增加 `degraded=true` 标识
  - 不引入 Mooncake 的大块 `master={...}` / `ha={...}` 嵌套摘要结构

### 3.7 `GET /metrics/ptracer`

- **成功体**：meta + local 聚合后的 ptracer 文本。
- **成功码**：`200`
- **失败码**：`500`
- **Content-Type**：`text/plain; charset=utf-8`
- **拍板结论**：该接口是 MemCache 扩展原始观测出口，不做 Mooncake 对齐。
- **实现要点**：analysis 类接口一律从其聚合结果计算；聚合未闭环时允许 local-only 或 partial 聚合，但必须标注 degraded。

### 3.8 `GET /role`

- **成功体**：`leader` / `standby` / `unknown`
- **成功码**：`200`
- **失败码**：`500`
- **Content-Type**：`text/plain; charset=utf-8`
- **拍板结论**：
  - `leader_warmup`、`serving` -> `leader`
  - `starting`、`standby`、`candidate`、`recovering`、`catching_up` -> `standby`
  - 其余 -> `unknown`

### 3.9 `GET /ha_status`

- **成功体**：
  - `starting`
  - `standby`
  - `serving`
  - `unknown`
- **成功码**：`200`
- **失败码**：`500`
- **Content-Type**：`text/plain; charset=utf-8`
- **拍板结论**：当前只冻结最小状态集；无法稳定映射的内部状态统一返回 `unknown`。

### 3.10 `GET /leader`

- **成功体**：

```json
{"present": false}
```

或：

```json
{"present": true, "leader_address": "unknown", "view_version": 0}
```

- **成功码**：`200`
- **失败码**：`500`
- **Content-Type**：`application/json; charset=utf-8`
- **拍板结论**：响应中不能出现 `role` 字段。
- **实现要点**：`leader_address` 无稳定来源时固定为 `unknown`；`view_version` 无稳定来源时固定为 `0`。

### 3.11 `GET /query_key?key=...`

- **成功体**：逐行 `buffer_descriptor` JSON，示例：

```text
{"size_":100,"buffer_address_":4096,"protocol_":"tcp","transport_endpoint_":"127.0.0.1:50051"}
{"size_":100,"buffer_address_":8192,"protocol_":"tcp","transport_endpoint_":"127.0.0.1:50052"}
```

- **成功码**：`200`
- **失败码**：
  - `400 Missing key parameter`
  - `404 OBJECT_NOT_FOUND`
  - `404 REPLICA_IS_NOT_READY`
  - `503` 统一 JSON 错误体（service plane inactive）
  - `500` 统一 JSON 错误体
- **Content-Type**：成功与 `400/404` 为 `text/plain; version=0.0.4`；`503/500` 为 `application/json; charset=utf-8`
- **拍板结论**：保留 Mooncake 风格 `buffer_descriptor` 结构；字段来源以本项目源码为准。允许先做半对齐实现，但必须明确为 `partial alignment`。
- **实现要点**：
  - 当前源码已可稳定证明：`size_` 来自 `objMeta->Size()`；`MemObjQueryInfo` 当前只承载 `size_ / prot_ / numBlobs_ / valid_ / blobRanks_ / blobTypes_`
  - `buffer_address_` 目标沿 `MmcMemBlobDesc.gva_` 链路打通；未闭环前标注 `source pending`
  - `protocol_` 冻结映射为 `ock.mmc.local_service.protocol`
  - `transport_endpoint_` 目标来自 `rpc_meta` 链路解析结果
  - 未闭环字段允许阶段性缺失，但不得用 `rank/medium/prot/valid` 冒充目标字段已打通

### 3.12 `GET /batch_query_keys?keys=...`

- **成功体**：

```json
{
  "success": true,
  "data": {
    "key_a": {
      "ok": true,
      "values": [
        {"size_": 100, "buffer_address_": 4096, "protocol_": "tcp", "transport_endpoint_": "127.0.0.1:50051"}
      ]
    },
    "key_b": {
      "ok": false,
      "error": "OBJECT_NOT_FOUND"
    }
  }
}
```

- **成功码**：`200`
- **失败码**：`400 No keys provided`、`503`、`500`
- **Content-Type**：`application/json; charset=utf-8`
- **失败体风格**：保持 Mooncake 风格：`{"success": false, "error": "..."}`
- **拍板结论**：每个 key 只能二选一返回 `values` 或 `error`；顶层失败分支沿用 Mooncake `success + error` 风格，不改成通用 `error_code + error_message`；允许先做半对齐实现，但必须明确为 `partial alignment`。
- **实现要点**：
  - 需扩展 batch query 响应模型，支持 per-key `error`
  - per-key 错误至少区分 `OBJECT_NOT_FOUND`、`REPLICA_IS_NOT_READY`、`INTERNAL_ERROR`
  - `buffer_address_ / protocol_ / transport_endpoint_` 未闭环时，允许阶段性缺失并标注 `source pending`

### 3.13 `GET /get_all_keys`

- **成功体**：逐行文本，每行一个 key
- **成功码**：`200`
- **失败码**：`503`、`500`
- **Content-Type**：成功为 `text/plain; version=0.0.4`；`503/500` 为 JSON 错误体
- **拍板结论**：保持文本行式输出，不回退成 JSON 数组。

### 3.14 `GET /get_all_segments`

- **成功体**：逐行文本，每行一个 `segment_id`
- **成功码**：`200`
- **失败码**：`503`、`500`
- **Content-Type**：成功为 `text/plain; version=0.0.4`；`503/500` 为 JSON 错误体
- **拍板结论**：输出 `rank-<rank>-<medium-lower>`，不再返回完整 JSON 数组。

### 3.15 `GET /query_segment?segment=...`

- **成功体**：

```json
{
  "segment": "rank-0-hbm",
  "medium": "HBM",
  "total_bytes": 5368709120,
  "used_bytes": 368640,
  "remaining_bytes": 5368340480,
  "remaining_ratio": 0.9999313354
}
```

- **成功码**：`200`
- **失败码**：`400 Missing segment parameter`、`404 SEGMENT_NOT_FOUND`、`503`、`500`
- **Content-Type**：`application/json; charset=utf-8`
- **拍板结论**：直接采用 JSON，不再设计文本拼接格式。
- **实现要点**：通过 `GetAllSegmentInfo()` 枚举匹配。

### 3.16 `POST /api/v1/drain_jobs`

- **返回**：固定 `501`
- **响应体**：

```json
{"success": false, "error_code": -501, "error_message": "Not supported", "timestamp": 0}
```

- **拍板结论**：本轮不做壳子，不引入半成品子系统。

### 3.17 `GET /api/v1/drain_jobs/query?job_id=...`

- **返回**：固定 `501`
- **响应体**：

```json
{"success": false, "error_code": -501, "error_message": "Not supported", "timestamp": 0}
```

- **拍板结论**：同上。

### 3.18 `POST /api/v1/drain_jobs/cancel?job_id=...`

- **返回**：固定 `501`
- **响应体**：

```json
{"success": false, "error_code": -501, "error_message": "Not supported", "timestamp": 0}
```

- **拍板结论**：同上。

### 3.19 `GET /api/v1/segments/status?segment=...`

- **成功体**：

```json
{"success": true, "segment": "rank-0-hbm", "status": 1, "status_name": "OK", "error_code": 0, "error_message": ""}
```

- **成功码**：`200`
- **失败码**：`400 Missing segment parameter`、`404 SEGMENT_NOT_FOUND`、`503`、`500`
- **Content-Type**：`application/json; charset=utf-8`
- **拍板结论**：本轮只产出 `OK`；其余状态名作为保留枚举，不以 `200 + UNDEFINED` 伪装未找到。

### 3.20 `GET /api/v1/capacity/usage`

- **成功体**：

```json
{
  "timestamp": 0,
  "data_source_ready": true,
  "degraded": false,
  "gpu": {"total_bytes": 0, "used_bytes": 0, "free_bytes": 0, "usage_ratio": 0},
  "cpu": {"total_bytes": 0, "used_bytes": 0, "free_bytes": 0, "usage_ratio": 0}
}
```

- **拍板结论**：`HBM -> gpu`，`DRAM -> cpu`；无对应介质时返回 0，不报错。

### 3.21 `GET /api/v1/capacity/segment_remaining`

- **成功体**：

```json
{
  "timestamp": 0,
  "data_source_ready": true,
  "degraded": false,
  "segments": [
    {
      "segment_name": "rank-0-hbm",
      "medium": "HBM",
      "total_bytes": 0,
      "used_bytes": 0,
      "remaining_bytes": 0,
      "remaining_ratio": 0
    }
  ]
}
```

- **拍板结论**：`segment_name` 与 `segment_id` 规则保持一致。

### 3.22 `GET /api/v1/capacity/summary`

- **成功体**：聚合 `capacity/usage` 与 `capacity/segment_remaining`
- **拍板结论**：只复用子接口结果，不重复造数。

### 3.23 `GET /api/v1/efficiency/key_hit_rate`

- **成功体**：在数据源未就绪时返回：

```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "total_get_keys": 0, "hit_get_keys": 0, "hit_rate": 0}
```

- **拍板结论**：统计口径固定为 `hit_get_keys / total_get_keys`；batch get 按 key 数累计，不按请求数累计。

### 3.24 `GET /api/v1/efficiency/summary`

- **成功体**：聚合 `key_hit_rate`
- **拍板结论**：透传子接口 `data_source_ready/degraded` 状态。

### 3.25 `GET /api/v1/analysis/alloc_free_latency`

- **成功体**：未接入真实样本前返回降级 JSON：

```json
{
  "timestamp": 0,
  "data_source_ready": false,
  "degraded": true,
  "allocate": {"avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0},
  "free": {"avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0}
}
```

- **拍板结论**：结果必须来自 `/metrics/ptracer` 聚合，不允许单独旁路实现。

### 3.26 `GET /api/v1/analysis/swap_bandwidth`

- **成功体**：未接入真实样本前返回降级 JSON
- **拍板结论**：本轮先冻结 schema；swap 边界与 bytes 级打点接入后再切真实统计。

### 3.27 `GET /api/v1/analysis/transfer_latency`

- **成功体**：未接入真实样本前返回降级 JSON
- **拍板结论**：只允许从 `/metrics/ptracer` 聚合结果计算。

### 3.28 `GET /api/v1/analysis/summary`

- **成功体**：聚合三个 analysis 子接口
- **拍板结论**：严格复用子接口结果与状态。

### 3.29 `GET /api/v1/observability/summary`

- **成功体**：聚合 `capacity`、`efficiency`、`analysis` 三个 summary
- **拍板结论**：必须最后实现，不允许跳过前置子域直接先做总摘要。

### 3.30 推荐实施顺序

#### P1：先打通管理主链路

1. 扩展 `MmcHttpServer` 构造注入
2. readiness 与 HA snapshot 导出
3. `/metadata`、`/health`、`/role`、`/ha_status`、`/leader`
4. `/get_all_keys`、`/get_all_segments`、`/query_segment`
5. `/metrics`、`/metrics/summary`
6. `capacity/*`
7. `drain_jobs*` 固定 `501`

#### P2：完成查询对齐与 ptracer 聚合

1. 扩展 query 描述符模型
2. `/query_key`
3. `/batch_query_keys`
4. `/metrics/ptracer`
5. `/analysis/alloc_free_latency`

#### P3：完成扩展观测域

1. `/api/v1/segments/status`
2. `efficiency/*`
3. `analysis/swap_bandwidth`
4. `analysis/transfer_latency`
5. `analysis/summary`
6. `observability/summary`

### 3.31 最终验收口径

- API 文档与计划文档描述一致
- 相对 Mooncake 的明确偏离项已在文档中单独列清，且对外说明与实现保持一致
- 同路径已有接口已被直接改造，无近似替代接口
- 所有必填 query 参数缺失统一 `400`
- 未实现子系统固定 `501`
- 统计占位结果必须携带 `data_source_ready=false`、`degraded=true`
- `/query_key`、`/batch_query_keys` 需保持 Mooncake 风格结构；允许以 `partial alignment` 方式推进实现，但字段来源未闭环前不得对外宣称完成对齐
- `/metrics/summary` 必须为单行
- `/get_all_segments` 必须返回逐行 `segment_id`

# MemCache REST 接口对齐与扩展最终计划

## 1. 文档定位

本文档是当前 REST 工作的**最终冻结计划精简版**，只保留开发和验收需要的内容：

- 范围
- 全局冻结规则
- 关键技术决策
- 接口契约
- 开发顺序
- 验收口径

`doc/memcache_restful_api.md` 仍是对外接口文档；代码与两份文档必须同步收敛。

---

## 2. 范围

本轮覆盖三类接口：

1. Metadata 接口
2. Admin 管理接口
3. Extension 观测接口

当前保留的接口范围如下：

| 组 | 方法 | 路径 | 结论 | 阶段 |
|---|---|---|---|---|
| Metadata | GET | `/metadata?key=...` | 新增 | P1 |
| Metadata | PUT | `/metadata?key=...` | 新增 | P1 |
| Metadata | DELETE | `/metadata?key=...` | 新增 | P1 |
| Admin | GET | `/health` | JSON 健康接口 | P1 |
| Admin | GET | `/metrics` | MemCache Prometheus 契约 | P1 |
| Admin | GET | `/metrics/summary` | 单行文本摘要 | P1 |
| Extension | GET | `/metrics/ptracer` | 保持现状，不采集 local | P2 |
| Admin | GET | `/role` | 新增 | P1 |
| Admin | GET | `/ha_status` | 新增 | P1 |
| Admin | GET | `/leader` | 新增 | P1 |
| Admin | GET | `/query_key?key=...` | 半对齐实现 | P2 |
| Admin | GET | `/batch_query_keys?keys=...` | 半对齐实现 | P2 |
| Admin | GET | `/get_all_keys` | 保留 | P1 |
| Admin | GET | `/get_all_segments` | 改为逐行 `segment_id` | P1 |
| Admin | GET | `/query_segment?segment=...` | 新增 | P1 |
| Admin | POST | `/api/v1/drain_jobs` | 不实现，返回统一错误格式 | P1 |
| Admin | GET | `/api/v1/drain_jobs/query?job_id=...` | 不实现，返回统一错误格式 | P1 |
| Admin | POST | `/api/v1/drain_jobs/cancel?job_id=...` | 不实现，返回统一错误格式 | P1 |
| Admin | GET | `/api/v1/segments/status?segment=...` | 最小可用版 | P3 |
| Extension | GET | `/api/v1/capacity/usage` | 新增 | P1 |
| Extension | GET | `/api/v1/capacity/segment_remaining` | 新增 | P1 |
| Extension | GET | `/api/v1/analysis/alloc_free_latency` | 新增，先降级 | P2 |

---

## 3. 全局冻结规则

### 3.1 单端口

- 只保留一个 HTTP 端口
- 配置：`ock.mmc.meta_service.metrics_url`
- 默认值：`http://127.0.0.1:8000`

### 3.2 错误返回格式统一规则

所有接口在**任意错误场景**下：

- HTTP 状态码固定返回 `200`
- 错误返回 JSON 格式固定为：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

- `error_message` 必须返回实际错误原因，不是固定值
- `Not supported` 仅用于未实现接口等真实错误原因场景

### 3.3 成功返回规则

- **不统一成功体外层包装**
- 各接口保持各自成功体形态：文本、JSON、Prometheus 文本均可

### 3.4 降级与半对齐规则

- 统计类接口未接入真实数据源时，允许返回最终 schema 的 0 值结构，同时带：
  - `data_source_ready=false`
  - `degraded=true`
- `partial alignment`、`source pending` 仅作为**文档与验收口径声明**：
  - 不进入响应体
  - 不通过 Header 表达

### 3.5 Content-Type 规则

- Mooncake 风格文本成功体：`text/plain; version=0.0.4`
- 一般文本成功体：`text/plain; charset=utf-8`
- JSON 成功体：`application/json; charset=utf-8`
- Prometheus 指标成功体：`text/plain; version=0.0.4`
- 所有错误返回 `Content-Type`：`application/json; charset=utf-8`

### 3.6 通用字段与单位

- `timestamp` 仅用于 Extension 观测接口成功体及统一错误返回格式
- `segment_id` / `segment_name`：`rank-<rank>-<medium-lower>`
- 容量单位：`bytes`
- 延迟单位：`us`
- 带宽单位：`bytes_per_sec`
- 比例范围：`[0,1]`

---

## 4. 关键技术决策

### 4.1 HTTP 依赖注入

`MmcHttpServer` 不再只持有 `MmcMetaManagerPtr`，而是直接扩展构造参数，显式注入以下只读依赖：

- `MmcMetaManagerPtr`
- `ock::smem::StorePtr`
- Meta 配置快照（至少含 `haEnable`、`discoveryURL`、`httpURL`）
- HA 状态读取能力
- 服务就绪态读取能力

不新增独立 RuntimeContext 对象。

### 4.2 HA 快照

最少导出：

- `role`: `leader | standby | unknown`
- `ha_state`: `starting | standby | serving | unknown`
- `leader_address`
- `view_version`

规则：

- `LeaderElection` 主导导出 `role` 与 `ha_state`
- `LeaderElection` 未启用、不可用、或无法稳定映射时，统一回退 `unknown`
- `leader_address` 无稳定来源时固定 `unknown`
- `view_version` 无稳定来源时固定 `0`

### 4.3 service_ready

`service_ready` 由 **HTTP server 自身维护并导出**：

- `listen` 成功建立后置 `true`
- 启动失败、停止、或 `listen` 不成立时置 `false`
- HTTP 层只读该状态，不在请求路径中临时拼装

### 4.4 Query 描述符模型

内部目标字段最少包括：

- `size_`
- `buffer_address_`
- `protocol_`
- `transport_endpoint_`
- `ready_`
- `error_text_`

本轮冻结如下：

- `buffer_address_`：优先沿 `MmcMemBlobDesc.gva_` 链路打通
- `protocol_`：当前阶段固定返回 `0`
- `transport_endpoint_`：当前阶段固定返回空字符串 `""`
- `ready_`、`error_text_`：**仅内部模型字段**，不进入当前对外成功体

### 4.5 已知缺口与前置条件

当前仍然成立的前置缺口：

- HTTP 层尚不能直接访问 `confStore_`
- HTTP 层尚不能直接访问 HA 快照与就绪态
- `/query_key`、`/batch_query_keys` 当前源码链路只稳定提供 `size_ / prot_ / numBlobs_ / valid_ / blobRanks_ / blobTypes_`
- `MmcMemBlobDesc` 虽有 `gva_`，但尚未透出为 `buffer_address_`
- `/metrics/ptracer` 本轮保持现状，不采 local 数据
- alloc/free 真实统计链路未完成
- drain job 子系统不存在

完整对齐验收前必须完成：

- `MmcHttpServer` 构造注入扩展完成
- `StorePtr`、HA 快照、`service_ready` 可被 HTTP 层只读访问

在此之前，下列接口只能按 `partial alignment` / `source pending` 推进，不能宣称完成对齐：

- `/metadata`
- `/health`
- `/role`
- `/ha_status`
- `/leader`
- `/metrics/summary`
- `/query_key`
- `/batch_query_keys`

---

## 5. 接口契约

### 5.1 Metadata

#### `GET /metadata?key=...`

- 成功：原样返回 metadata value，不重组 JSON
- 成功 `Content-Type`：按 value 实际内容决定
  - value 是 JSON → `application/json; charset=utf-8`
  - 否则 → `text/plain; charset=utf-8`
- 错误：统一 `200 + JSON 错误格式`
- 要点：HTTP 层必须直接持有 `StorePtr`

#### `PUT /metadata?key=...`

- 成功体：`metadata updated`
- 成功 `Content-Type`：`text/plain; charset=utf-8`
- 错误：统一 `200 + JSON 错误格式`
- 要点：
  - 保留 `rpc_meta` substring 重复保护
  - 请求体按原始文本写入，不做 schema 校验

#### `DELETE /metadata?key=...`

- 成功体：`metadata deleted`
- 成功 `Content-Type`：`text/plain; charset=utf-8`
- 错误：统一 `200 + JSON 错误格式`

### 5.2 Admin 核心接口

#### `GET /health`

成功体示例：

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

- 成功体：JSON
- 错误：统一 `200 + JSON 错误格式`
- 要点：
  - `role`、`ha_state` 由 `LeaderElection` 主导
  - `service_ready` 由 `MmcHttpServer` 自身维护

#### `GET /metrics`

- 成功体：Prometheus 文本
- 错误：统一 `200 + JSON 错误格式`
- 指标族至少覆盖：

**第1批（直接迁移）**

- `memcache_alloc_operations_total`
- `memcache_remove_operations_total`
- `memcache_get_operations_total`
- `memcache_evict_operations_total`
- `memcache_stored_keys`
- `memcache_segment_capacity_bytes{segment="..."}`
- `memcache_segment_allocated_bytes{segment="..."}`
- `memcache_service_ready`

**第2批（适配迁移）**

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

未闭环字段允许 `0/false + degraded=true`。

#### `GET /metrics/summary`

- 成功体：固定单行文本
- 错误：统一 `200 + JSON 错误格式`
- 示例：

```text
role=leader state=serving service_ready=true degraded=true keys=2 hbm_used=368640/5368709120 dram_used=0/5368709120 alloc=68 get=68 remove=0 evict=0 query_key_req=12 query_key_fail=1 batch_query_req=3 batch_query_fail=0 get_all_keys_req=4 get_all_keys_fail=0 get_all_segments_req=2 get_all_segments_fail=0 query_segment_req=5 query_segment_fail=1
```

- 字段顺序固定：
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

#### `GET /metrics/ptracer`

- 成功体：保持当前 ptracer 文本输出
- 错误：统一 `200 + JSON 错误格式`
- 规则：
  - 不采集 local 数据
  - 路径与输出形态保持不变
  - analysis 接口只允许基于该输出计算
  - 可新增 alloc/free 打点，但不能新增 local 聚合链路

#### `GET /role`

- 成功体：`leader` / `standby` / `unknown`
- 错误：统一 `200 + JSON 错误格式`
- 映射：
  - `leader_warmup`、`serving` → `leader`
  - `starting`、`standby`、`candidate`、`recovering`、`catching_up` → `standby`
  - 其余 → `unknown`

#### `GET /ha_status`

- 成功体：`starting` / `standby` / `serving` / `unknown`
- 错误：统一 `200 + JSON 错误格式`
- 来源：`LeaderElection` 主导；无法稳定映射时返回 `unknown`

#### `GET /leader`

成功体示例：

```json
{"present": false}
```

或：

```json
{"present": true, "leader_address": "unknown", "view_version": 0}
```

- 成功体：JSON
- 错误：统一 `200 + JSON 错误格式`
- 约束：响应中不能出现 `role`

### 5.3 Query 与枚举类接口

#### `GET /query_key?key=...`

成功体示例：

```text
{"size_":100,"buffer_address_":4096,"protocol_":0,"transport_endpoint_":""}
{"size_":100,"buffer_address_":8192,"protocol_":0,"transport_endpoint_":""}
```

- 成功体：逐行 `buffer_descriptor` JSON
- 错误：统一 `200 + JSON 错误格式`
- 要点：
  - `size_` 当前可稳定由源码证明
  - `buffer_address_` 目标沿 `gva_` 打通；未闭环前按文档声明 `source pending`
  - `protocol_` 当前固定 `0`
  - `transport_endpoint_` 当前固定空字符串
  - `ready_`、`error_text_` 不进入当前成功体
  - 不得用 `rank/medium/prot/valid` 冒充目标字段已打通

#### `GET /batch_query_keys?keys=...`

成功体示例：

```json
{
  "success": true,
  "data": {
    "key_a": {
      "ok": true,
      "values": [
        {"size_": 100, "buffer_address_": 4096, "protocol_": 0, "transport_endpoint_": ""}
      ]
    },
    "key_b": {
      "ok": false,
      "error": "OBJECT_NOT_FOUND"
    }
  }
}
```

- 成功体：JSON
- 接口级错误：统一 `200 + JSON 错误格式`
- 要点：
  - 每个 key 只能二选一返回 `values` 或 `error`
  - per-key 错误至少区分：`OBJECT_NOT_FOUND`、`REPLICA_IS_NOT_READY`、`INTERNAL_ERROR`
  - `protocol_` 当前固定 `0`
  - `transport_endpoint_` 当前固定空字符串
  - `ready_`、`error_text_` 不进入当前成功体

#### `GET /get_all_keys`

- 成功体：逐行文本，每行一个 key
- 错误：统一 `200 + JSON 错误格式`

#### `GET /get_all_segments`

- 成功体：逐行文本，每行一个 `segment_id`
- 错误：统一 `200 + JSON 错误格式`
- 规则：不再返回完整 JSON 数组

#### `GET /query_segment?segment=...`

成功体示例：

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

- 成功体：JSON
- 错误：统一 `200 + JSON 错误格式`
- 要点：通过 `GetAllSegmentInfo()` 枚举匹配

### 5.4 不实现或最小实现接口

#### `POST /api/v1/drain_jobs`
#### `GET /api/v1/drain_jobs/query?job_id=...`
#### `POST /api/v1/drain_jobs/cancel?job_id=...`

- 统一返回错误格式；该未实现子系统的实际 `error_message` 为 `Not supported`：

```json
{"success": false, "error_message": "Not supported", "timestamp": 0}
```

#### `GET /api/v1/segments/status?segment=...`

成功体示例：

```json
{"success": true, "segment": "rank-0-hbm", "status": 1, "status_name": "OK"}
```

- 成功体：JSON
- 错误：统一 `200 + JSON 错误格式`
- 本轮只产出 `OK`

### 5.5 Extension 接口

#### `GET /api/v1/capacity/usage`

成功体示例：

```json
{
  "timestamp": 0,
  "data_source_ready": true,
  "degraded": false,
  "gpu": {"total_bytes": 0, "used_bytes": 0, "free_bytes": 0, "usage_ratio": 0},
  "cpu": {"total_bytes": 0, "used_bytes": 0, "free_bytes": 0, "usage_ratio": 0}
}
```

- 成功体：JSON
- 错误：统一 `200 + JSON 错误格式`
- 规则：`HBM -> gpu`，`DRAM -> cpu`；无对应介质时返回 0，不报错

#### `GET /api/v1/capacity/segment_remaining`

成功体示例：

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

- 成功体：JSON
- 错误：统一 `200 + JSON 错误格式`

#### `GET /api/v1/analysis/alloc_free_latency`

成功体示例（降级态）：

```json
{
  "timestamp": 0,
  "data_source_ready": false,
  "degraded": true,
  "allocate": {"avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0},
  "free": {"avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0}
}
```

- 成功体：JSON
- 错误：统一 `200 + JSON 错误格式`
- 开发路径固定为：
  1. 先补 alloc/free 所需 ptrace 打点
  2. 再查询 `/metrics/ptracer`
  3. 最后在该接口完成计算与聚合
  4. 不允许旁路读取其他统计源

---

## 6. 推荐开发顺序

### P1

1. 扩展 `MmcHttpServer` 构造注入
2. 导出 readiness 与 HA snapshot
3. 完成 `/metadata`、`/health`、`/role`、`/ha_status`、`/leader`
4. 完成 `/get_all_keys`、`/get_all_segments`、`/query_segment`
5. 完成 `/metrics`、`/metrics/summary`
6. 完成 `/api/v1/capacity/usage`、`/api/v1/capacity/segment_remaining`
7. `drain_jobs*` 返回统一错误格式

### P2

1. 扩展 query 描述符模型
2. 完成 `/query_key`
3. 完成 `/batch_query_keys`
4. 保持 `/metrics/ptracer` 现状并补 alloc/free 打点
5. 完成 `/api/v1/analysis/alloc_free_latency`

### P3

1. 完成 `/api/v1/segments/status`

---

## 7. 验收口径

- API 文档与计划文档描述一致
- 同路径已有接口必须直接改造，不新增近似替代接口
- 所有错误场景统一返回固定 JSON 错误格式，但 `error_message` 必须为实际错误原因
- 未实现子系统也返回同一错误格式；`error_message` 可为 `Not supported`
- 统计占位结果必须携带 `data_source_ready=false`、`degraded=true`
- `/query_key`、`/batch_query_keys` 允许按 `partial alignment` 推进，但相关声明只存在于文档与验收口径，不进入响应体
- `/metrics/summary` 必须为单行
- `/get_all_segments` 必须返回逐行 `segment_id`

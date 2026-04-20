# MemCache Hybrid RESTful API

本文档描述 **MemCache REST 冻结后的目标接口契约**。在计划评审通过、代码改造完成之前，现网实现可能尚未与本文档完全一致；开发与验收均以本文档和 `doc/memcache_restful_mooncake_alignment_plan.md` 为准。

## 1. 基础信息

- 协议：HTTP
- 默认监听地址：`http://127.0.0.1:8000`
- 监听配置：`ock.mmc.meta_service.metrics_url`
- 单端口：Metadata / Admin / Extension 接口共用一个 HTTP 端口

## 2. 通用约定

### 2.1 参数校验

- 所有必填 query 参数缺失或为空，统一返回 `400`

### 2.2 Content-Type

- 文本接口：`text/plain; charset=utf-8`
- Mooncake 风格文本接口：`text/plain; version=0.0.4`
- JSON 接口：`application/json; charset=utf-8`
- Prometheus 指标接口：`text/plain; version=0.0.4`

### 2.3 通用 JSON 错误体

```json
{
  "success": false,
  "error_code": 500,
  "error_message": "Internal server error",
  "timestamp": 0
}
```

### 2.4 通用字段

- `timestamp`：Unix epoch 毫秒；仅用于 Extension 观测接口（第 5 节）及 JSON 错误体，Metadata / Admin 接口（第 3-4 节）的成功体不含此字段
- `segment_id` / `segment_name`：`rank-<rank>-<medium-lower>`
- 容量单位：`bytes`
- 延迟单位：`us`
- 带宽单位：`bytes_per_sec`

## 3. Metadata 接口

### 3.1 `GET /metadata?key=...`

读取 metadata value，原样返回。

- 成功：`200`
- 失败：`400 Missing key parameter`、`404 metadata not found`、`500 Internal server error`
- Content-Type：`text/plain; charset=utf-8`

示例：

```bash
curl "http://127.0.0.1:8000/metadata?key=mooncake/rpc_meta/node01"
```

成功响应：

```text
{"ip_or_host_name":"node01","rpc_port":0}
```

### 3.2 `PUT /metadata?key=...`

写入或覆盖 metadata value。

- 成功：`200`，返回 `metadata updated`
- 失败：
  - `400 Missing key parameter`
  - `400 Duplicate rpc_meta key not allowed`
  - `500 Internal server error`
- Content-Type：`text/plain; charset=utf-8`

示例：

```bash
curl -X PUT "http://127.0.0.1:8000/metadata?key=mooncake/rpc_meta/node01" \
  -H "Content-Type: application/json" \
  --data-binary '{"ip_or_host_name":"node01","rpc_port":0}'
```

### 3.3 `DELETE /metadata?key=...`

按 key 删除 metadata。

- 成功：`200`，返回 `metadata deleted`
- 失败：`400 Missing key parameter`、`404 metadata not found`、`500 Internal server error`
- Content-Type：`text/plain; charset=utf-8`

## 4. Admin 接口

### 4.1 `GET /health`

统一健康检查接口。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

成功响应示例：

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

说明：

- `leader_address`、`view_version` 为可选字段
- 服务未就绪时也优先返回 `200`，通过 `service_ready=false` 表达

### 4.2 `GET /metrics`

Prometheus 指标导出接口。

- 成功：`200`
- 失败：`500`
- Content-Type：`text/plain; version=0.0.4`

最低必备指标族：

- `memcache_alloc_operations_total`
- `memcache_remove_operations_total`
- `memcache_get_operations_total`
- `memcache_evict_operations_total`
- `memcache_stored_keys`
- `memcache_segment_capacity_bytes{segment="..."}`
- `memcache_segment_allocated_bytes{segment="..."}`
- `memcache_service_ready`

示例：

```text
# HELP memcache_alloc_operations_total Total number of allocation operations
# TYPE memcache_alloc_operations_total counter
memcache_alloc_operations_total 68
# HELP memcache_segment_capacity_bytes Segment total capacity in bytes
# TYPE memcache_segment_capacity_bytes gauge
memcache_segment_capacity_bytes{segment="rank-0-hbm"} 5368709120
```

### 4.3 `GET /metrics/summary`

单行摘要接口。

- 成功：`200`
- 失败：`500`
- Content-Type：`text/plain; version=0.0.4`

示例：

```text
role=leader state=serving service_ready=true keys=2 hbm_used=368640/5368709120 dram_used=0/5368709120 alloc=68 get=68 remove=0 evict=0
```

### 4.4 `GET /role`

返回当前角色。

- 成功：`200`
- 失败：`500`
- Content-Type：`text/plain; charset=utf-8`

成功响应：

```text
leader
```

可能取值：`leader`、`standby`、`unknown`

### 4.5 `GET /ha_status`

返回当前 HA 状态。

- 成功：`200`
- 失败：`500`
- Content-Type：`text/plain; charset=utf-8`

可能取值：

- `starting`
- `standby`
- `candidate`
- `recovering`
- `catching_up`
- `leader_warmup`
- `serving`
- `unknown`

### 4.6 `GET /leader`

返回 leader 观测结果。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

成功响应示例：

```json
{"present": false}
```

或：

```json
{"present": true, "leader_address": "127.0.0.1:50051", "view_version": 1}
```

### 4.7 `GET /query_key?key=...`

查询单个 key，对齐 Mooncake 风格行式 `buffer_descriptor` 输出。

- 成功：`200`
- 失败：
  - `400 Missing key parameter`
  - `404 OBJECT_NOT_FOUND`
  - `404 REPLICA_IS_NOT_READY`
  - `503` JSON 错误体
  - `500` JSON 错误体
- Content-Type：
  - 成功与 `400/404`：`text/plain; version=0.0.4`
  - `503/500`：`application/json; charset=utf-8`

成功响应示例：

```text
{"size_":100,"buffer_address_":4096,"protocol_":"tcp","transport_endpoint_":"127.0.0.1:50051"}
{"size_":100,"buffer_address_":8192,"protocol_":"tcp","transport_endpoint_":"127.0.0.1:50052"}
```

### 4.8 `GET /batch_query_keys?keys=...`

批量查询多个 key。

- 成功：`200`
- 失败：`400 No keys provided`、`503`、`500`
- Content-Type：`application/json; charset=utf-8`

成功响应示例：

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

### 4.9 `GET /get_all_keys`

返回全部 key，逐行文本输出。

- 成功：`200`
- 失败：`503`、`500`
- Content-Type：
  - 成功：`text/plain; version=0.0.4`
  - 失败：`application/json; charset=utf-8`

成功响应示例：

```text
key_2
key_1
```

### 4.10 `GET /get_all_segments`

返回全部 segment，逐行 `segment_id` 输出。

- 成功：`200`
- 失败：`503`、`500`
- Content-Type：
  - 成功：`text/plain; version=0.0.4`
  - 失败：`application/json; charset=utf-8`

成功响应示例：

```text
rank-0-hbm
rank-1-hbm
rank-0-dram
rank-1-dram
```

### 4.11 `GET /query_segment?segment=...`

返回单个 segment 的容量信息。

- 成功：`200`
- 失败：`400 Missing segment parameter`、`404 SEGMENT_NOT_FOUND`、`503`、`500`
- Content-Type：`application/json; charset=utf-8`

成功响应示例：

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

### 4.12 `POST /api/v1/drain_jobs`

当前版本固定不支持。

- 状态码：`501`
- Content-Type：`application/json; charset=utf-8`

```json
{"success": false, "error_code": -501, "error_message": "Not supported", "timestamp": 0}
```

### 4.13 `GET /api/v1/drain_jobs/query?job_id=...`

当前版本固定不支持。

- 状态码：`501`
- Content-Type：`application/json; charset=utf-8`

### 4.14 `POST /api/v1/drain_jobs/cancel?job_id=...`

当前版本固定不支持。

- 状态码：`501`
- Content-Type：`application/json; charset=utf-8`

### 4.15 `GET /api/v1/segments/status?segment=...`

返回 segment 最小状态结果。

- 成功：`200`
- 失败：`400 Missing segment parameter`、`404 SEGMENT_NOT_FOUND`、`503`、`500`
- Content-Type：`application/json; charset=utf-8`

当前版本成功态最小示例：

```json
{"success": true, "segment": "rank-0-hbm", "status": 1, "status_name": "OK", "error_code": 0, "error_message": ""}
```

## 5. MemCache 扩展观测接口

### 5.1 `GET /metrics/ptracer`

导出 meta + local 聚合后的 ptracer 文本。

- 成功：`200`
- 失败：`500`
- Content-Type：`text/plain; charset=utf-8`

### 5.2 `GET /api/v1/capacity/usage`

容量使用统计。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

```json
{
  "timestamp": 0,
  "data_source_ready": true,
  "degraded": false,
  "gpu": {"total_bytes": 0, "used_bytes": 0, "free_bytes": 0, "usage_ratio": 0},
  "cpu": {"total_bytes": 0, "used_bytes": 0, "free_bytes": 0, "usage_ratio": 0}
}
```

### 5.3 `GET /api/v1/capacity/segment_remaining`

每个 segment 的剩余容量统计。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

成功响应示例：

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

### 5.4 `GET /api/v1/capacity/summary`

聚合 `capacity/usage` 与 `capacity/segment_remaining`。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

### 5.5 `GET /api/v1/efficiency/key_hit_rate`

key 命中率统计。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

数据源未接入时：

```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "total_get_keys": 0, "hit_get_keys": 0, "hit_rate": 0}
```

### 5.6 `GET /api/v1/efficiency/summary`

聚合 efficiency 域摘要。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

### 5.7 `GET /api/v1/analysis/alloc_free_latency`

alloc/free 延迟统计。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

数据源未接入时：

```json
{
  "timestamp": 0,
  "data_source_ready": false,
  "degraded": true,
  "allocate": {"avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0},
  "free": {"avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0}
}
```

### 5.8 `GET /api/v1/analysis/swap_bandwidth`

swap 带宽统计。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

数据源未接入时：

```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "swap_in_bytes_per_sec": 0, "swap_out_bytes_per_sec": 0, "peak_bytes_per_sec": 0}
```

### 5.9 `GET /api/v1/analysis/transfer_latency`

传输延迟统计。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

数据源未接入时：

```json
{"timestamp": 0, "data_source_ready": false, "degraded": true, "avg_us": 0, "p50_us": 0, "p95_us": 0, "p99_us": 0, "max_us": 0}
```

### 5.10 `GET /api/v1/analysis/summary`

聚合 analysis 域摘要。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

### 5.11 `GET /api/v1/observability/summary`

聚合 capacity / efficiency / analysis 三个域的总摘要。

- 成功：`200`
- 失败：`500`
- Content-Type：`application/json; charset=utf-8`

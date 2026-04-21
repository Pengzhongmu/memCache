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
- ratio 类字段范围：`[0,1]`，不使用百分比 `0~100`

### 2.5 推进口径

- 允许进入全量编码推进
- 但所有未闭环能力必须明确标注为 `partial alignment`、`degraded` 或 `source pending`
- 未闭环不等于已完成 Mooncake 对齐

### 2.6 相对 Mooncake 的明确偏离项

以下差异是当前文档明确冻结的**有意偏离**：

1. 单端口，不复制 Mooncake Metadata/Admin 双端口。
2. 只保留一个 JSON `/health`，不保留 Metadata 纯文本 `OK` 健康检查。
3. `/metrics` 与 `/metrics/summary` 采用 MemCache 原生契约，不克隆 Mooncake `master_*` 指标全集及其 summary 结构。
4. 所有必填 query 参数缺失或为空统一返回 `400`。
5. `/query_segment` 采用 JSON 成功体。
6. `drain_jobs` 三个接口固定 `501`。
7. `/api/v1/segments/status` 当前只交付最小可用版。

## 3. Metadata 接口

### 3.1 `GET /metadata?key=...`

读取 metadata value，原样返回。

- 成功：`200`
- 失败：`400 Missing key parameter`、`404 metadata not found`、`500 Internal server error`
- Content-Type：成功为 `application/json`；失败为 `text/plain; charset=utf-8`

说明：

- 成功路径保持与 Mooncake 一致：Header 为 `application/json`，但 Body 仍是写入时的原始 value，不做 JSON 重组
- 错误路径保持纯文本风格，不使用 JSON 错误体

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
  "leader_address": "unknown",
  "view_version": 0
}
```

说明：

- 服务未就绪时也优先返回 `200`，通过 `service_ready=false` 表达
- `leader_address` 无稳定来源时固定返回 `unknown`
- `view_version` 无稳定来源时固定返回 `0`

### 4.2 `GET /metrics`

Prometheus 指标导出接口。

- 成功：`200`
- 失败：`500`
- Content-Type：`text/plain; version=0.0.4`

本轮必须覆盖的指标族：

- 第1批（直接迁移）
- `memcache_alloc_operations_total`
- `memcache_remove_operations_total`
- `memcache_get_operations_total`
- `memcache_evict_operations_total`
- `memcache_stored_keys`
- `memcache_segment_capacity_bytes{segment="..."}`
- `memcache_segment_allocated_bytes{segment="..."}`
- `memcache_service_ready`
- 第2批（适配迁移）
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

说明：

- 指标命名保持 `memcache_*`
- 语义上对齐 Mooncake 的 key count / capacity / allocated / request / failure 能力
- 不直接引入 Mooncake `master_*`、`ha_*`、`file_storage_*` 原名族

示例：

```text
# HELP memcache_alloc_operations_total Total number of allocation operations
# TYPE memcache_alloc_operations_total counter
memcache_alloc_operations_total 68
# HELP memcache_segment_capacity_bytes Segment total capacity in bytes
# TYPE memcache_segment_capacity_bytes gauge
memcache_segment_capacity_bytes{segment="rank-0-hbm"} 5368709120
# HELP memcache_query_key_requests_total Total number of query_key requests
# TYPE memcache_query_key_requests_total counter
memcache_query_key_requests_total 12
```

### 4.3 `GET /metrics/summary`

单行摘要接口。

- 成功：`200`
- 失败：`500`
- Content-Type：`text/plain; version=0.0.4`

示例：

```text
role=leader state=serving service_ready=true degraded=true keys=2 hbm_used=368640/5368709120 dram_used=0/5368709120 alloc=68 get=68 remove=0 evict=0 query_key_req=12 query_key_fail=1 batch_query_req=3 batch_query_fail=0 get_all_keys_req=4 get_all_keys_fail=0 get_all_segments_req=2 get_all_segments_fail=0 query_segment_req=5 query_segment_fail=1
```

说明：

- 字段顺序固定
- 本轮同步纳入第1批 + 第2批摘要字段
- `hbm_used` / `dram_used` 固定为 `<used>/<total>`
- 若部分字段无真实来源，允许以 `0/false` 降级填充，并带 `degraded=true`
- 不引入 Mooncake 的 `master={...}` / `ha={...}` 嵌套摘要结构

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
{"present": true, "leader_address": "unknown", "view_version": 0}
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

说明：

- 文档保持 Mooncake 风格 `buffer_descriptor` 结构
- 字段来源以本项目源码为准
- 当前源码链路已稳定证明的字段主要是 `size_`，以及内部查询模型中的 `prot_ / numBlobs_ / valid_ / blobRanks_ / blobTypes_`
- `buffer_address_` 目标沿 `MmcMemBlobDesc.gva_` 链路打通；未闭环前标注 `source pending`
- `protocol_` 冻结映射为 `ock.mmc.local_service.protocol`
- `transport_endpoint_` 目标来自 `rpc_meta` 链路解析结果
- 当前允许先做 `partial alignment`，未闭环字段可阶段性缺失，但不能对外宣称 fully aligned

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

失败响应风格：保持 Mooncake `{"success": false, "error": "..."}`。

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

失败响应示例（缺少 keys）：

```json
{"success": false, "error": "No keys provided. Use ?keys=key1,key2,..."}
```

失败响应示例（service plane 未激活）：

```json
{"success": false, "error": "service plane is not active"}
```

说明：

- 文档保持 Mooncake 风格结构
- 字段来源以本项目源码为准
- `buffer_address_` 目标沿 `MmcMemBlobDesc.gva_` 链路打通；`protocol_` 冻结映射为 `ock.mmc.local_service.protocol`；`transport_endpoint_` 目标来自 `rpc_meta` 链路解析结果
- 允许先做 `partial alignment`；未闭环字段可阶段性缺失并标注 `source pending`
- per-key 错误至少区分 `OBJECT_NOT_FOUND`、`REPLICA_IS_NOT_READY`、`INTERNAL_ERROR`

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

```json
{"success": false, "error_code": -501, "error_message": "Not supported", "timestamp": 0}
```

### 4.14 `POST /api/v1/drain_jobs/cancel?job_id=...`

当前版本固定不支持。

- 状态码：`501`
- Content-Type：`application/json; charset=utf-8`

```json
{"success": false, "error_code": -501, "error_message": "Not supported", "timestamp": 0}
```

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

说明：

- 聚合未闭环时，允许 local-only 或 partial 聚合
- 此时必须在实现说明中标注 `degraded`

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

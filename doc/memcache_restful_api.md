# MemCache Hybrid RESTful API 文档

本文档对外说明 MemCache Hybrid 当前 REST 接口契约。

- 默认 HTTP 地址来自配置项 `ock.mmc.meta_service.metrics_url`
- 默认值：`http://127.0.0.1:8000`
- 以下接口顺序与 `doc/memcache_restful_mooncake_alignment_plan.md` 保持一致
- 所有接口在任意错误场景下均返回 `HTTP 200`
- 错误返回仅统一 JSON 格式，不统一 `error_message` 的具体内容
- `error_message` 返回实际错误原因；未实现接口等场景可返回 `Not supported`

### 1 `GET /metadata?key=...`

#### 作用  
按原样读取指定 metadata value；成功时不额外包装 JSON。该接口属于 plan 中 P1 范围，要求 HTTP 层直接持有 `StorePtr`。

#### curl

```bash
curl "http://127.0.0.1:8000/metadata?key=demo_key"
```

#### 请求参数

| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| `key` | String | 是 | 要读取的 metadata key |

#### 成功示例

`text/plain; charset=utf-8`：

```text
demo metadata value
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| 原样返回 value | 成功时直接返回 metadata value，不重组外层 JSON | `StorePtr` 中保存的原始 value |
| 成功 `Content-Type` | 若 value 本身是 JSON，则返回 `application/json; charset=utf-8`；否则返回 `text/plain; charset=utf-8` | 按 value 实际内容决定 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 2 `PUT /metadata?key=...`

#### 作用  
按原始文本写入指定 metadata value，不做 schema 校验；保留 `rpc_meta` substring 重复保护。该接口属于 plan 中 P1 范围。

#### curl

```bash
curl -X PUT "http://127.0.0.1:8000/metadata?key=demo_key" \
  --data '{"a":1}'
```

#### 请求参数

| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| `key` | String | 是 | 要写入的 metadata key |

#### 请求体

原始文本；HTTP 层按收到的 body 原样写入。

#### 成功示例

`text/plain; charset=utf-8`：

```text
metadata updated
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| `metadata updated` | metadata 写入成功后的固定文本 | 接口成功返回约定 |
| 原样写入 | 请求体不做 schema 校验 | plan 中 Metadata 写入规则 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 3 `DELETE /metadata?key=...`

#### 作用  
删除指定 metadata key。该接口属于 plan 中 P1 范围。

#### curl

```bash
curl -X DELETE "http://127.0.0.1:8000/metadata?key=demo_key"
```

#### 请求参数

| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| `key` | String | 是 | 要删除的 metadata key |

#### 成功示例

`text/plain; charset=utf-8`：

```text
metadata deleted
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| `metadata deleted` | metadata 删除成功后的固定文本 | 接口成功返回约定 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 4 `GET /health`

#### 作用  
返回 HTTP 服务健康状态、HA 状态和服务就绪态。该接口属于 plan 中 P1 范围；`role`、`ha_state` 由 `LeaderElection` 主导，`service_ready` 由 `MmcHttpServer` 自身维护。

#### curl

```bash
curl "http://127.0.0.1:8000/health"
```

#### 请求参数

无

#### 成功示例

`application/json; charset=utf-8`：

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

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `status` | 健康状态；成功时固定为 `ok` | 接口成功返回约定 |
| `role` | 当前角色，取值 `leader / standby / unknown` | `LeaderElection` 导出的 HA 快照 |
| `ha_state` | 当前 HA 状态，取值 `starting / standby / serving / unknown` | `LeaderElection` 导出的 HA 快照 |
| `service_ready` | HTTP 服务是否已成功建立监听 | `MmcHttpServer` 自维护只读状态 |
| `leader_address` | leader 地址；无稳定来源时固定 `unknown` | HA 快照 |
| `view_version` | 视图版本；无稳定来源时固定 `0` | HA 快照 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 5 `GET /metrics`

#### 作用  
以 Prometheus 文本格式导出 MemCache 监控指标。该接口属于 plan 中 P1 范围；未闭环字段允许以 `0/false` 占位值导出。

#### curl

```bash
curl "http://127.0.0.1:8000/metrics"
```

#### 请求参数

无

#### 成功示例

`text/plain; version=0.0.4`：

```text
# HELP memcache_alloc_operations_total Total number of allocation operations
# TYPE memcache_alloc_operations_total counter
memcache_alloc_operations_total 68
# HELP memcache_remove_operations_total Total number of remove operations
# TYPE memcache_remove_operations_total counter
memcache_remove_operations_total 0
# HELP memcache_service_ready HTTP service readiness
# TYPE memcache_service_ready gauge
memcache_service_ready 1
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| Prometheus 文本 | 成功时返回 Prometheus exposition 文本 | 接口成功返回约定 |
| 第 1 批指标族 | 至少覆盖 `memcache_alloc_operations_total`、`memcache_remove_operations_total`、`memcache_get_operations_total`、`memcache_evict_operations_total`、`memcache_stored_keys`、`memcache_segment_capacity_bytes{segment="..."}`、`memcache_segment_allocated_bytes{segment="..."}`、`memcache_service_ready` | plan 中直接迁移指标清单 |
| 第 2 批指标族 | 至少覆盖 `memcache_total_capacity_bytes{medium="hbm|dram"}`、`memcache_allocated_bytes{medium="hbm|dram"}`、`memcache_query_key_requests_total`、`memcache_query_key_failures_total`、`memcache_batch_query_keys_requests_total`、`memcache_batch_query_keys_failures_total`、`memcache_get_all_keys_requests_total`、`memcache_get_all_keys_failures_total`、`memcache_get_all_segments_requests_total`、`memcache_get_all_segments_failures_total`、`memcache_query_segment_requests_total`、`memcache_query_segment_failures_total` | plan 中适配迁移指标清单 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 6 `GET /metrics/summary`

#### 作用  
返回固定字段顺序的单行文本摘要。该接口属于 plan 中 P1 范围；属于统计汇总接口，允许按降级口径返回占位值。

#### curl

```bash
curl "http://127.0.0.1:8000/metrics/summary"
```

#### 请求参数

无

#### 成功示例

`text/plain; charset=utf-8`：

```text
role=leader state=serving service_ready=true degraded=true keys=2 hbm_used=368640/5368709120 dram_used=0/5368709120 alloc=68 get=68 remove=0 evict=0 query_key_req=12 query_key_fail=1 batch_query_req=3 batch_query_fail=0 get_all_keys_req=4 get_all_keys_fail=0 get_all_segments_req=2 get_all_segments_fail=0 query_segment_req=5 query_segment_fail=1
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| 单行文本 | 成功时必须为单行，不能换行拆分 | plan 验收口径 |
| 字段顺序固定 | 依次为 `role`、`state`、`service_ready`、`degraded`、`keys`、`hbm_used`、`dram_used`、`alloc`、`get`、`remove`、`evict`、`query_key_req`、`query_key_fail`、`batch_query_req`、`batch_query_fail`、`get_all_keys_req`、`get_all_keys_fail`、`get_all_segments_req`、`get_all_segments_fail`、`query_segment_req`、`query_segment_fail` | plan 中固定顺序要求 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 7 `GET /metrics/ptracer`

#### 作用  
导出当前 ptracer 文本输出。该接口属于 plan 中 P2 范围，本轮保持现状，不采集 local 数据；analysis 类接口只允许基于该输出计算。

#### curl

```bash
curl "http://127.0.0.1:8000/metrics/ptracer"
```

#### 请求参数

无

#### 成功示例

`text/plain; version=0.0.4`：

```text
TIME                   NAME                                    BEGIN          GOOD_END       BAD_END        ON_FLY         MIN(us)        MAX(us)        AVG(us)        TOTAL(us)
2026-01-05 14:57:03    TP_MMC_META_PUT                         8              8              0              0              31.880         131.870        59.379         475.030
2026-01-05 14:57:03    TP_MMC_META_GET                         8              8              0              0              14.820         62.020         31.398         251.180
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| ptracer 文本 | 成功时保持当前 ptracer 输出形态不变 | plan 中“保持现状”要求 |
| 不采集 local 数据 | 本轮不能新增 local 聚合链路 | plan 中冻结规则 |
| alloc/free 打点 | 可以补 alloc/free 打点，但仍需通过该接口暴露 | plan 中开发路径要求 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 8 `GET /role`

#### 作用  
返回当前角色文本。该接口属于 plan 中 P1 范围。

#### curl

```bash
curl "http://127.0.0.1:8000/role"
```

#### 请求参数

无

#### 成功示例

`text/plain; charset=utf-8`：

```text
leader
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| `leader` / `standby` / `unknown` | 当前角色文本 | `LeaderElection` 映射结果 |
| 映射规则 | `leader_warmup`、`serving` 映射为 `leader`；`starting`、`standby`、`candidate`、`recovering`、`catching_up` 映射为 `standby`；其余映射为 `unknown` | plan 中固定映射规则 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 9 `GET /ha_status`

#### 作用  
返回当前 HA 状态文本。该接口属于 plan 中 P1 范围；由 `LeaderElection` 主导，无法稳定映射时返回 `unknown`。

#### curl

```bash
curl "http://127.0.0.1:8000/ha_status"
```

#### 请求参数

无

#### 成功示例

`text/plain; charset=utf-8`：

```text
serving
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| `starting` / `standby` / `serving` / `unknown` | 当前 HA 状态文本 | `LeaderElection` 导出的 HA 快照 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 10 `GET /leader`

#### 作用  
返回 leader 是否存在及其地址/视图版本。该接口属于 plan 中 P1 范围；响应中不能出现 `role` 字段。

#### curl

```bash
curl "http://127.0.0.1:8000/leader"
```

#### 请求参数

无

#### 成功示例

`application/json; charset=utf-8`：

```json
{
  "present": true,
  "leader_address": "unknown",
  "view_version": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `present` | 当前是否能确认 leader 存在 | HA 快照导出结果 |
| `leader_address` | leader 地址；无稳定来源时固定 `unknown` | HA 快照 |
| `view_version` | 视图版本；无稳定来源时固定 `0` | HA 快照 |
| 另一种成功形态 | 当当前无法确认 leader 存在时，可返回 `{\"present\": false}` | plan 中接口契约 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 11 `GET /query_key?key=...`

#### 作用  
查询单个 key 的 buffer descriptor 列表。该接口属于 plan 中 P2 范围，当前按 partial alignment 推进；`buffer_address_` 的真实来源目标沿 `gva_` 打通，未闭环前属于 `source pending` 说明，但这些状态说明不进入响应体。

#### curl

```bash
curl "http://127.0.0.1:8000/query_key?key=key_a"
```

#### 请求参数

| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| `key` | String | 是 | 要查询的键名 |

#### 成功示例

`text/plain; charset=utf-8`：

```text
{"size_":100,"buffer_address_":4096,"protocol_":0,"transport_endpoint_":""}
{"size_":100,"buffer_address_":8192,"protocol_":0,"transport_endpoint_":""}
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| 每行一个 `buffer_descriptor` JSON | 成功时按逐行文本返回多个 descriptor | plan 中固定成功体形态 |
| `size_` | 对应对象大小 | 当前源码链路可稳定提供 |
| `buffer_address_` | 目标字段；最终沿 `MmcMemBlobDesc.gva_` 链路打通 | plan 中冻结决策 |
| `protocol_` | 当前阶段固定返回 `0` | plan 中冻结决策 |
| `transport_endpoint_` | 当前阶段固定返回空字符串 | plan 中冻结决策 |
| 不返回的字段 | `ready_`、`error_text_` 仅为内部模型字段，不进入当前成功体 | plan 中冻结决策 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 12 `GET /batch_query_keys?keys=...`

#### 作用  
批量查询多个 key 的 descriptor 信息。该接口属于 plan 中 P2 范围，当前按 partial alignment 推进；per-key 结果只能二选一返回 `values` 或 `error`。

#### curl

```bash
curl "http://127.0.0.1:8000/batch_query_keys?keys=key_a,key_b"
```

#### 请求参数

| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| `keys` | String | 是 | 逗号分隔的 key 列表 |

#### 成功示例

`application/json; charset=utf-8`：

```json
{
  "success": true,
  "data": {
    "key_a": {
      "ok": true,
      "values": [
        {
          "size_": 100,
          "buffer_address_": 4096,
          "protocol_": 0,
          "transport_endpoint_": ""
        }
      ]
    },
    "key_b": {
      "ok": false,
      "error": "OBJECT_NOT_FOUND"
    }
  }
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 接口级调用是否成功；成功示例中为 `true` | plan 中成功体契约 |
| `data` | 每个 key 对应一个查询结果对象 | plan 中成功体契约 |
| `ok` | 当前 key 是否查询成功 | per-key 查询结果 |
| `values` | 当前 key 成功时的 descriptor 列表 | 每个 key 只能在成功时返回 |
| `error` | 当前 key 失败时的错误码 | 每个 key 只能在失败时返回 |
| per-key 错误码 | 至少区分 `OBJECT_NOT_FOUND`、`REPLICA_IS_NOT_READY`、`INTERNAL_ERROR` | plan 中固定要求 |
| descriptor 固定字段 | `protocol_` 当前固定 `0`，`transport_endpoint_` 当前固定空字符串，`ready_` 与 `error_text_` 不进入成功体 | plan 中冻结决策 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 接口级请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 13 `GET /get_all_keys`

#### 作用  
列出全部对象 key。该接口属于 plan 中 P1 范围。

#### curl

```bash
curl "http://127.0.0.1:8000/get_all_keys"
```

#### 请求参数

无

#### 成功示例

`text/plain; charset=utf-8`：

```text
key_1
key_2
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| 每行一个 key | 返回 key 列表；逐行拼接，末尾可带换行；列表为空时 body 也可为空 | 接口成功返回约定 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 14 `GET /get_all_segments`

#### 作用  
列出全部 `segment_id`。该接口属于 plan 中 P1 范围；本轮不再返回完整 JSON 数组，而是改为逐行文本。

#### curl

```bash
curl "http://127.0.0.1:8000/get_all_segments"
```

#### 请求参数

无

#### 成功示例

`text/plain; charset=utf-8`：

```text
rank-0-hbm
rank-1-hbm
rank-0-dram
rank-1-dram
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| 每行一个 `segment_id` | 成功时逐行返回 `segment_id` 文本 | plan 中固定成功体形态 |
| `segment_id` 命名 | 命名格式为 `rank-<rank>-<medium-lower>` | 全局字段规则 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 15 `GET /query_segment?segment=...`

#### 作用  
查询指定 segment 的容量占用信息。该接口属于 plan 中 P1 范围，通过 `GetAllSegmentInfo()` 枚举匹配目标 segment。

#### curl

```bash
curl "http://127.0.0.1:8000/query_segment?segment=rank-0-hbm"
```

#### 请求参数

| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| `segment` | String | 是 | 目标 `segment_id` |

#### 成功示例

`application/json; charset=utf-8`：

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

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `segment` | 查询到的 `segment_id` | 接口成功返回约定 |
| `medium` | segment 介质类型，示例为 `HBM` 或 `DRAM` | `GetAllSegmentInfo()` 枚举结果 |
| `total_bytes` | segment 总容量，单位 `bytes` | segment 信息 |
| `used_bytes` | 已使用容量，单位 `bytes` | segment 信息 |
| `remaining_bytes` | 剩余容量，单位 `bytes` | 由总量与已用量计算 |
| `remaining_ratio` | 剩余比例，范围 `[0,1]` | 由容量计算 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 16 `POST /api/v1/drain_jobs`

#### 作用  
该接口属于 plan 中 P1 范围，但本轮不实现；返回统一错误格式，实际 `error_message` 为 `Not supported`。

#### curl

```bash
curl -X POST "http://127.0.0.1:8000/api/v1/drain_jobs"
```

#### 请求参数

无

#### 成功示例

无；该接口本轮不提供成功返回。

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "Not supported",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；该接口当前固定返回 `false` | plan 中“不实现，统一错误格式”要求 |
| `error_message` | 实际错误原因；该接口当前为 `Not supported` | plan 中未实现接口约定 |
| `timestamp` | 错误返回格式中的时间戳字段 | plan 中统一错误格式 |

### 17 `GET /api/v1/drain_jobs/query?job_id=...`

#### 作用  
该接口属于 plan 中 P1 范围，但本轮不实现；返回统一错误格式，实际 `error_message` 为 `Not supported`。

#### curl

```bash
curl "http://127.0.0.1:8000/api/v1/drain_jobs/query?job_id=job_1"
```

#### 请求参数

| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| `job_id` | String | 是 | drain job 标识 |

#### 成功示例

无；该接口本轮不提供成功返回。

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "Not supported",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；该接口当前固定返回 `false` | plan 中“不实现，统一错误格式”要求 |
| `error_message` | 实际错误原因；该接口当前为 `Not supported` | plan 中未实现接口约定 |
| `timestamp` | 错误返回格式中的时间戳字段 | plan 中统一错误格式 |

### 18 `POST /api/v1/drain_jobs/cancel?job_id=...`

#### 作用  
该接口属于 plan 中 P1 范围，但本轮不实现；返回统一错误格式，实际 `error_message` 为 `Not supported`。

#### curl

```bash
curl -X POST "http://127.0.0.1:8000/api/v1/drain_jobs/cancel?job_id=job_1"
```

#### 请求参数

| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| `job_id` | String | 是 | drain job 标识 |

#### 成功示例

无；该接口本轮不提供成功返回。

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "Not supported",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；该接口当前固定返回 `false` | plan 中“不实现，统一错误格式”要求 |
| `error_message` | 实际错误原因；该接口当前为 `Not supported` | plan 中未实现接口约定 |
| `timestamp` | 错误返回格式中的时间戳字段 | plan 中统一错误格式 |

### 19 `GET /api/v1/segments/status?segment=...`

#### 作用  
查询指定 segment 的状态。该接口属于 plan 中 P3 范围，本轮为最小可用版，当前只产出 `OK`。

#### curl

```bash
curl "http://127.0.0.1:8000/api/v1/segments/status?segment=rank-0-hbm"
```

#### 请求参数

| 参数名 | 类型 | 必填 | 描述 |
|---|---|---|---|
| `segment` | String | 是 | 目标 `segment_id` |

#### 成功示例

`application/json; charset=utf-8`：

```json
{
  "success": true,
  "segment": "rank-0-hbm",
  "status": 1,
  "status_name": "OK"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 接口调用成功标记；成功时为 `true` | plan 中成功体契约 |
| `segment` | 查询到的 `segment_id` | 请求参数回显 |
| `status` | 当前状态码；本轮最小实现固定为 `1` | plan 中最小可用版契约 |
| `status_name` | 当前状态名称；本轮固定为 `OK` | plan 中最小可用版契约 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 20 `GET /api/v1/capacity/usage`

#### 作用  
返回整体容量使用情况。该接口属于 plan 中 P1 范围；`HBM -> gpu`，`DRAM -> cpu`，无对应介质时返回 0，不报错。

#### curl

```bash
curl "http://127.0.0.1:8000/api/v1/capacity/usage"
```

#### 请求参数

无

#### 成功示例

`application/json; charset=utf-8`：

```json
{
  "timestamp": 0,
  "data_source_ready": true,
  "degraded": false,
  "gpu": {
    "total_bytes": 0,
    "used_bytes": 0,
    "free_bytes": 0,
    "usage_ratio": 0
  },
  "cpu": {
    "total_bytes": 0,
    "used_bytes": 0,
    "free_bytes": 0,
    "usage_ratio": 0
  }
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `timestamp` | 观测接口时间戳 | Extension 接口通用字段 |
| `data_source_ready` | 底层数据源是否已准备就绪 | 统计接口降级规则 |
| `degraded` | 当前是否为降级返回 | 统计接口降级规则 |
| `gpu` | HBM 维度容量统计 | `HBM -> gpu` 映射规则 |
| `cpu` | DRAM 维度容量统计 | `DRAM -> cpu` 映射规则 |
| `*_bytes` | 容量字段单位均为 `bytes` | 全局单位规则 |
| `usage_ratio` | 使用比例，范围 `[0,1]` | 全局单位规则 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 21 `GET /api/v1/capacity/segment_remaining`

#### 作用  
返回各 segment 的剩余容量情况。该接口属于 plan 中 P1 范围。

#### curl

```bash
curl "http://127.0.0.1:8000/api/v1/capacity/segment_remaining"
```

#### 请求参数

无

#### 成功示例

`application/json; charset=utf-8`：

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

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `timestamp` | 观测接口时间戳 | Extension 接口通用字段 |
| `data_source_ready` | 底层数据源是否已准备就绪 | 统计接口降级规则 |
| `degraded` | 当前是否为降级返回 | 统计接口降级规则 |
| `segments` | segment 剩余容量列表 | 接口成功返回约定 |
| `segment_name` | segment 名称，格式 `rank-<rank>-<medium-lower>` | 全局字段规则 |
| `total_bytes` / `used_bytes` / `remaining_bytes` | 容量字段单位均为 `bytes` | 全局单位规则 |
| `remaining_ratio` | 剩余比例，范围 `[0,1]` | 全局单位规则 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

### 22 `GET /api/v1/analysis/alloc_free_latency`

#### 作用  
返回 alloc/free 延迟分析结果。该接口属于 plan 中 P2 范围，当前允许先按降级态返回；开发路径固定为“先补 ptrace 打点，再查询 `/metrics/ptracer`，最后在本接口完成聚合计算”，不允许旁路读取其他统计源。

#### curl

```bash
curl "http://127.0.0.1:8000/api/v1/analysis/alloc_free_latency"
```

#### 请求参数

无

#### 成功示例

`application/json; charset=utf-8`：

```json
{
  "timestamp": 0,
  "data_source_ready": false,
  "degraded": true,
  "allocate": {
    "avg_us": 0,
    "p50_us": 0,
    "p95_us": 0,
    "p99_us": 0,
    "max_us": 0
  },
  "free": {
    "avg_us": 0,
    "p50_us": 0,
    "p95_us": 0,
    "p99_us": 0,
    "max_us": 0
  }
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `timestamp` | 观测接口时间戳 | Extension 接口通用字段 |
| `data_source_ready` | ptracer 统计源是否已准备完成 | 统计接口降级规则 |
| `degraded` | 当前是否为降级返回 | 统计接口降级规则 |
| `allocate` / `free` | 分别对应 alloc 与 free 的延迟统计 | 接口成功返回约定 |
| `avg_us` / `p50_us` / `p95_us` / `p99_us` / `max_us` | 延迟统计值，单位均为 `us` | 全局单位规则 |

#### 错误示例

`application/json; charset=utf-8`：

```json
{
  "success": false,
  "error_message": "actual error reason",
  "timestamp": 0
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；错误场景固定为 `false` | 全局统一错误返回规则 |
| `error_message` | 实际错误原因；此处仅为格式示例 | 全局错误返回格式规则 |
| `timestamp` | 错误返回格式中的时间戳字段 | 全局错误返回格式规则 |

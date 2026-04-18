# Mooncake vLLM + LMCache + Store 场景源码核对报告

## 1. 报告范围

这份报告只讨论一个场景：

> **vLLM 通过 LMCache 使用 Mooncake Store 作为远端缓存/存储后端。**

同时，这份报告**只依据仓库源码**整理，不依据外部文档，不补写源码里没有的命令、接口或返回字段。

因此本文有两个边界：

1. **只写 Mooncake 这一侧源码能够直接证明的事实**
2. **直连 MooncakeConnector 模式存在，但本文不讨论**

---

## 2. 一页结论

### 2.1 这套场景里，Mooncake 侧最核心的进程是 `mooncake_master`

按源码看，`mooncake_master` 可以同时提供三类能力：

1. **Master RPC 服务**
2. **Metadata HTTP 服务**（可选开启）
3. **Master Admin HTTP 服务**

它们可以出现在**同一个 `mooncake_master` 进程**里，但不是同一个监听器，也不是同一套接口。

默认端口分别是：

- **RPC**：`50051`
- **Metadata HTTP**：`8080`
- **Admin HTTP**：`9003`

### 2.2 Metadata 接口和 Master 管理接口，虽然常常同进程，但必须分开理解

原因很简单：

- **Metadata 接口**：只做底层元数据读写删
- **Master 管理接口**：做健康检查、指标、leader、segment、drain job 等管理和观测

所以更准确的说法是：

> **同一个进程里，放了两套不同职责的 HTTP 服务面。**

### 2.3 这份仓库源码不能直接证明 **LMCache 那条启动链**

按源码搜索结果，当前仓库里：

- 没有 LMCache 仓里的 `disagg_vllm_launcher.sh`
- 没有 LMCache 仓里的 `disagg_proxy_server.py`
- 没有 `mooncakestore://` 这类 URL 的配置解析实现

但需要特别说明：

- 仓内**存在另一条不同集成路线**，即 `MooncakeConnector` 路线
- 这条路线里可以找到 `vllm_v1_proxy_server.py` 等实现
- 只是它**不属于本文讨论的 LMCache + Mooncake Store 这条主路径**

因此，如果只按源码求真，能直接写清楚的，是 **Mooncake 侧如何提供服务**；
而 **LMCache 这条链路**里的 **Prefill vLLM / Decode vLLM / Proxy** 三类角色，在本文里仍按外部集成角色处理，本文不伪造它们的启动命令。

---

## 3. 这套场景里，实际该怎么看进程

从“部署角色”角度看，这个场景会涉及以下角色：

| 角色 | 是否属于本仓源码可直接证明 | 是否独立进程 | 说明 |
|---|---|---|---|
| `mooncake_master` | 是 | 是 | Mooncake 侧核心进程 |
| Metadata HTTP 服务 | 是 | 通常不是 | 通常内嵌在 `mooncake_master` 中 |
| Master Admin HTTP 服务 | 是 | 通常不是 | 同样由 `mooncake_master` 提供 |
| Prefill vLLM | 否 | 外部角色 | 属于集成方运行组件，不是本仓源码入口 |
| Decode vLLM | 否 | 外部角色 | 属于集成方运行组件，不是本仓源码入口 |
| Proxy | 否（就 LMCache 链路而言） | 外部角色 | 当前场景指 LMCache 提供的 proxy；本仓另有 `MooncakeConnector` 路线 proxy 实现，但不在本文范围 |

所以在你当前限定的这套模式里，如果只看 Mooncake 自己：

> **真正需要重点关注的是 `mooncake_master`，以及它对外暴露的两套 HTTP 接口面。**

补充一句：

> **本仓并不是完全没有其他 proxy / store / metadata 相关 HTTP 实现；只是本文明确只收敛到 `LMCache + Mooncake Store` 这条路径里，由 `mooncake_master` 直接承载的 C++ 接口面。**

---

## 4. `mooncake_master` 在这套模式里做什么

### 4.1 它承担的职责

按源码看，`mooncake_master` 负责：

- 管理 Store 的元数据
- 管理对象放置和 segment 状态
- 对外提供管理与观测接口
- 在开启开关时，顺带提供 HTTP metadata 服务

### 4.2 它的典型启动方式

按源码里的启动参数体系，推荐按下面方式理解：

```bash
mooncake_master \
  --rpc_port=50051 \
  --metrics_port=9003 \
  --enable_http_metadata_server=true \
  --http_metadata_server_port=8080
```

这条命令表达的是：

- RPC 服务监听 `50051`
- 管理 HTTP 监听 `9003`
- 内嵌 metadata HTTP 监听 `8080`

补充说明：

- 源码里确实存在 `--http_metadata_server_host` 这个配置项，默认值是 `0.0.0.0`
- 但按当前 C++ `HttpMetadataServer` 实现，创建 HTTP server 时源码里**显式传入的是 port**
- 因此，本文不把 `http_metadata_server_host` 的**实际 bind 行为**写成已经被源码直接证明的事实

### 4.3 为什么说是“一进程、两套 HTTP 服务面”

因为源码里是两个不同对象各自启动自己的 HTTP server：

- **Metadata HTTP**：`HttpMetadataServer`
- **Master Admin HTTP**：`MasterAdminServer`

所以它们虽然通常由同一个 `mooncake_master` 进程承载，但：

- 不是同一个类
- 不是同一个 server 对象
- 不是同一个端口
- 也不是同一类职责

这也是为什么文档里必须分开讲。

---

## 5. 领导视角下，为什么要分成两类接口

可以把它理解成：

> **同一个进程里有两个窗口，一个窗口负责底层元数据，一个窗口负责管理和观测。**

### 第一类：Metadata 接口

这类接口只做：

- `GET /metadata`
- `PUT /metadata`
- `DELETE /metadata`

本质上是一个很轻量的元数据 KV 服务。

它主要服务于：

- Transfer Engine
- Store 内部组件
- 客户端初始化与元数据查询流程

### 第二类：Master 管理接口

这类接口做的是：

- 健康检查
- 指标采集
- leader / HA 状态查看
- key / segment 查询
- drain job 管理

它主要服务于：

- 运维
- 监控系统
- 排障脚本
- 管理平台

一句话：

> **Metadata 接口是系统内部服务面，Master 管理接口是系统管理服务面。**

---

## 6. 本报告只保留哪些 REST 接口

在当前这个场景里，本文只保留两组和 Mooncake 直接相关、且源码可以明确核对的接口：

1. **Metadata HTTP 接口**
2. **Master Admin HTTP 接口**

需要额外说明的是，仓内还存在其他 HTTP / REST 实现，例如：

- Python metadata server：`mooncake_http_metadata_server`
- 独立 Store Service REST：`mc_store_rest_server`
- `MooncakeConnector` 路线的 `vllm_v1_proxy_server.py`

这些实现并不是不存在；只是**不属于本文选定的 C++ `mooncake_master` + metadata/admin 主路径**。

下面这些内容不写进最终接口表：

- 直连 MooncakeConnector 模式的接口
- 独立 Store Service REST 接口
- 独立 Client HTTP 接口
- 其他独立指标服务接口
- 外部 Proxy 自己的接口

原因不是它们不存在，而是：

> **它们不属于你当前限定的主路径，或者不属于本仓源码可直接确认的 vLLM + LMCache + Mooncake Store 主体接口面。**

---

## 7. Metadata HTTP 接口

### 7.0 这组接口属于哪个进程

先说明范围：

> **这里讨论的是 C++ `mooncake_master` 内嵌的 `HttpMetadataServer`，不包括仓内独立的 Python metadata server。**

在本文讨论的默认部署下：

> **这组接口通常由 `mooncake_master` 内嵌提供，不是单独进程。**

前提是启动时打开：

```bash
--enable_http_metadata_server=true
```

默认端口：

- `8080`

---

### 7.1 `GET /metadata?key=...`

**作用**  
按 key 读取一条元数据。

**请求方式**

- Method：`GET`
- Path：`/metadata`
- 参数：Query 参数 `key`

**curl**

```bash
curl "http://127.0.0.1:8080/metadata?key=mooncake/rpc_meta/node01"
```

**返回格式**

- 成功时：HTTP `200`
- 成功时 Header：`Content-Type: application/json`
- 成功时 Body：**直接返回存进去的原始值**
- 缺少 `key` 时：HTTP `400`，Body：`Missing key parameter`
- 未找到时：HTTP `404`，Body：`metadata not found`

注意：

- 这里的 `Content-Type: application/json` 是**成功读取时**的行为
- 服务端本身**不会重新组织 JSON 对象**，而是把原始 value 直接返回

**成功示例**

```json
{"ip_or_host_name":"node01","rpc_port":12345}
```

**失败示例**

```text
metadata not found
```

**常见状态码**

- `200`：成功
- `400`：缺少 `key`
- `404`：未找到

---

### 7.2 `PUT /metadata?key=...`

**作用**  
写入或覆盖一条元数据。

**请求方式**

- Method：`PUT`
- Path：`/metadata`
- 参数：Query 参数 `key`
- Body：**原始 body**，服务端按原样保存

**curl**

```bash
curl -X PUT \
  "http://127.0.0.1:8080/metadata?key=mooncake/rpc_meta/node01" \
  -H "Content-Type: application/json" \
  --data-binary '{"ip_or_host_name":"node01","rpc_port":12345}'
```

**返回格式**

- 成功时：HTTP `200`
- 成功时 Body：纯文本 `metadata updated`
- 缺少 `key` 时：HTTP `400`，Body：`Missing key parameter`
- 命中重复写入保护时：HTTP `400`，Body：`Duplicate rpc_meta key not allowed`

补充说明：

- 重复写入保护的触发条件，不是“必须匹配固定前缀”
- 按 C++ Metadata Server 源码，**只要 key 字符串中包含 `rpc_meta` 且该 key 已存在**，就会返回重复写入错误
- 服务端直接读取原始 body，不检查 `Content-Type` 是否一定是 `application/json`

**成功示例**

```text
metadata updated
```

**失败示例**

```text
Duplicate rpc_meta key not allowed
```

**常见状态码**

- `200`：成功
- `400`：缺少 `key`，或**key 中包含 `rpc_meta` 且重复写入**

---

### 7.3 `DELETE /metadata?key=...`

**作用**  
删除一条元数据。

**请求方式**

- Method：`DELETE`
- Path：`/metadata`
- 参数：Query 参数 `key`

**curl**

```bash
curl -X DELETE "http://127.0.0.1:8080/metadata?key=mooncake/rpc_meta/node01"
```

**返回格式**

- 成功时：HTTP `200`，Body：`metadata deleted`
- 缺少 `key` 时：HTTP `400`，Body：`Missing key parameter`
- 未找到时：HTTP `404`，Body：`metadata not found`

**成功示例**

```text
metadata deleted
```

**失败示例**

```text
metadata not found
```

**常见状态码**

- `200`：成功
- `400`：缺少 `key`
- `404`：未找到

---

### 7.4 `GET /health`

**作用**  
检查内嵌 Metadata HTTP 是否存活。

**请求方式**

- Method：`GET`
- Path：`/health`

**curl**

```bash
curl "http://127.0.0.1:8080/health"
```

**返回格式**

- HTTP 200
- Body：纯文本

**示例**

```text
OK
```

---

## 8. Master Admin HTTP 接口

### 8.0 这组接口属于哪个进程

这组接口由：

> **`mooncake_master` 内部的 `MasterAdminServer` 提供。**

默认端口：

- `9003`

这组接口才是 Mooncake 的管理面和观测面。

---

### 8.1 `GET /metrics`

**作用**  
输出完整 Prometheus 指标。

**curl**

```bash
curl "http://127.0.0.1:9003/metrics"
```

**返回格式**

- Method：`GET`
- Path：`/metrics`
- Status：`200`
- Response：`text/plain; version=0.0.4`
- Body：由 `MasterMetricManager` 与 `HAMetricManager` 序列化后拼接出的 Prometheus 文本

**示例**

```text
# HELP mooncake_requests_total Total requests
# TYPE mooncake_requests_total counter
mooncake_requests_total 1024
```

---

### 8.2 `GET /metrics/summary`

**作用**  
输出人可读的指标摘要。

**curl**

```bash
curl "http://127.0.0.1:9003/metrics/summary"
```

**返回格式**

- Response：`text/plain; version=0.0.4`
- Body：单行摘要文本

**示例**

```text
role=leader, state=serving, service_ready=true, master={...}, ha={...}, leader=127.0.0.1:50051, view_version=42
```

---

### 8.3 `GET /health`

**作用**  
返回 Master 当前健康状态、角色、HA 状态和服务是否 ready。

**curl**

```bash
curl "http://127.0.0.1:9003/health"
```

**返回格式**

- Status：`200`
- Response：`application/json; charset=utf-8`

**成功示例**

```json
{
  "status": "ok",
  "role": "leader",
  "ha_state": "serving",
  "service_ready": true,
  "leader_address": "127.0.0.1:50051",
  "view_version": 42
}
```

说明：

- `status` 在当前源码实现里固定写成 `ok`
- `service_ready` 才负责表达当前服务面是否 ready
- `leader_address` 和 `view_version` 是**可选字段**
- 只有当前进程已经观测到 leader 时才会出现

---

### 8.4 `GET /role`

**作用**  
返回当前 Master 的角色。

**curl**

```bash
curl "http://127.0.0.1:9003/role"
```

**返回格式**

- Response：`text/plain; charset=utf-8`
- Body：通常为 `leader` 或 `standby`

**示例**

```text
leader
```

或：

```text
standby
```

补充说明：

- 按当前源码主流程，常见返回值是 `leader` 或 `standby`
- 源码里还保留了极少数 fallback 字符串：`unknown`

---

### 8.5 `GET /ha_status`

**作用**  
返回当前高可用运行状态。

**curl**

```bash
curl "http://127.0.0.1:9003/ha_status"
```

**返回格式**

- Response：`text/plain; charset=utf-8`
- Body：当前 HA 状态字符串

**示例**

```text
serving
```

也可能是：

- `starting`
- `standby`
- `candidate`
- `recovering`
- `catching_up`
- `leader_warmup`

补充说明：

- 源码里还保留了 fallback 字符串：`unknown`

---

### 8.6 `GET /leader`

**作用**  
查看当前是否已经观测到 leader。

**curl**

```bash
curl "http://127.0.0.1:9003/leader"
```

**返回格式**

- Status：`200`
- Response：`application/json; charset=utf-8`
- Body：JSON

**未观测到 leader**

```json
{
  "present": false
}
```

**已观测到 leader**

```json
{
  "present": true,
  "leader_address": "127.0.0.1:50051",
  "view_version": 42
}
```

注意：这个接口**没有** `role` 字段。

---

### 8.7 `GET /query_key?key=...`

**作用**  
查询某个对象 key 当前有哪些 memory replica。

**curl**

```bash
curl "http://127.0.0.1:9003/query_key?key=test_key"
```

**返回格式**

- 当 service plane 已激活时：
  - Response：`text/plain; version=0.0.4`
  - 成功 Body：每行一个 `buffer_descriptor` JSON
  - 查询失败时：HTTP `404`，Body 直接返回底层错误枚举字符串，例如 `OBJECT_NOT_FOUND`、`REPLICA_IS_NOT_READY`
- 当 service plane 未激活时：
  - HTTP `503`
  - Response：`application/json; charset=utf-8`
  - Body：`{"success":false,"error_code":...,"error_message":"service plane is not active"}`

补充说明：

- handler 会先检查 service plane 是否激活，再读取 query 参数 `key`
- 当前 C++ Admin 源码里，**没有**对缺少 `key` 单独返回 `400`
- 处理逻辑是直接读取 query 参数 `key`，然后调用 `GetReplicaList(std::string(key))`
- 因此如果 `key` 缺失，实际行为是对空字符串做一次底层查询，而不是先在 HTTP 层做参数校验

**成功示例**

```text
{"size_":4096,"buffer_address_":140735241342976,"protocol_":"rdma","transport_endpoint_":"127.0.0.1:12345"}
{"size_":4096,"buffer_address_":140735241347072,"protocol_":"rdma","transport_endpoint_":"127.0.0.1:12346"}
```

**服务未就绪示例**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

**常见状态码**

- `200`：成功
- `404`：底层查询失败，直接返回错误字符串
- `503`：service plane 未激活

注意：源码里**没有**针对缺少 `key` 的固定 `400` 分支。

---

### 8.8 `GET /batch_query_keys?keys=key1,key2,...`

**作用**  
批量查询多个 key 的 memory replica。

**curl**

```bash
curl "http://127.0.0.1:9003/batch_query_keys?keys=key1,key2,key3"
```

**返回格式**

- Status：成功 `200` / 缺少 `keys` 时 `400` / service plane 未激活时 `503`
- Response：`application/json; charset=utf-8`
- `keys` 通过 query 传入，按逗号**直接 split**；当前源码里不会自动 trim 空格

**成功示例**

```json
{
  "success": true,
  "data": {
    "key1": {
      "ok": true,
      "values": [
        {
          "size_": 4096,
          "buffer_address_": 140735241342976,
          "protocol_": "rdma",
          "transport_endpoint_": "127.0.0.1:12345"
        }
      ]
    },
    "key2": {
      "ok": false,
      "error": "OBJECT_NOT_FOUND"
    },
    "key3": {
      "ok": true,
      "values": []
    }
  }
}
```

**未传 `keys` 示例**

```json
{
  "success": false,
  "error": "No keys provided. Use ?keys=key1,key2,..."
}
```

**service plane 未激活示例**

```json
{
  "success": false,
  "error": "service plane is not active"
}
```

---

### 8.9 `GET /get_all_keys`

**作用**  
列出全部对象 key。

**curl**

```bash
curl "http://127.0.0.1:9003/get_all_keys"
```

**返回格式**

- 成功时：HTTP `200`
- 成功时 Response：`text/plain; version=0.0.4`
- 成功时 Body：每行一个 key，末尾带换行
- service plane 未激活时：HTTP `503`，Response：`application/json; charset=utf-8`
- 后端查询失败时：HTTP `500`，Body：`Failed to get all keys`

**示例**

```text
key1
key2
key3
```

**service plane 未激活示例**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

---

### 8.10 `GET /get_all_segments`

**作用**  
列出全部已挂载 segment。

**curl**

```bash
curl "http://127.0.0.1:9003/get_all_segments"
```

**返回格式**

- 成功时：HTTP `200`
- 成功时 Response：`text/plain; version=0.0.4`
- 成功时 Body：每行一个 segment 名，末尾带换行
- service plane 未激活时：HTTP `503`，Response：`application/json; charset=utf-8`
- 后端查询失败时：HTTP `500`，Body：`Failed to get all segments`

**示例**

```text
segment-a
segment-b
segment-c
```

**service plane 未激活示例**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

---

### 8.11 `GET /query_segment?segment=...`

**作用**  
查询某个 segment 的已用容量和总容量。

**curl**

```bash
curl "http://127.0.0.1:9003/query_segment?segment=segment-a"
```

**返回格式**

- 成功时：HTTP `200`
- 成功时 Response：`text/plain; version=0.0.4`
- 成功时 Body：多行纯文本，最后一行后面带换行
- service plane 未激活时：HTTP `503`，Response：`application/json; charset=utf-8`
- 查询失败时：HTTP `500`，Body：`Failed to query segment`

补充说明：

- 当前 C++ Admin 源码里，**没有**对缺少 `segment` 单独返回 `400`
- 处理逻辑是直接读取 query 参数 `segment`，然后调用 `QuerySegmentForAdmin(std::string(segment))`
- 如果查询失败，当前 handler 返回的是 `500 Failed to query segment`

**示例**

```text
segment-a
Used(bytes): 1073741824
Capacity(bytes) : 4294967296
```

**常见状态码**

- `200`：成功
- `500`：查询失败
- `503`：service plane 未激活

**service plane 未激活示例**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

---

### 8.12 `POST /api/v1/drain_jobs`

**作用**  
创建一个 drain job，把指定 segment 上的数据迁移到目标 segment。

**请求格式**

- Method：`POST`
- Path：`/api/v1/drain_jobs`
- Body：JSON

请求字段：

- `segments`：源 segment 列表；按源码必须非空
- `target_segments`：目标 segment 列表；按源码可以为空，空时由系统自行选择候选 target
- `max_concurrency`：并发度，默认 `4`

**curl**

```bash
curl -X POST "http://127.0.0.1:9003/api/v1/drain_jobs" \
  -H "Content-Type: application/json" \
  -d '{
    "segments": ["segment-a"],
    "target_segments": ["segment-b"],
    "max_concurrency": 4
  }'
```

**成功示例**

```json
{
  "success": true,
  "job_id": "4ab1f0d8-7b9d-4d1f-9f49-1ddf0d2a3b7c",
  "status": "CREATED",
  "error_code": 0,
  "error_message": ""
}
```

**错误示例：JSON 不合法**

```json
{
  "success": false,
  "error_code": -600,
  "error_message": "Invalid JSON body: ..."
}
```

补充说明：

- handler 实际上是直接把原始 request body 解析成 JSON，并不依赖请求头里是否声明 `Content-Type: application/json`
- 响应统一是：`Content-Type: application/json; charset=utf-8`
- 常见状态码：`200` / `400` / `404` / `500` / `503`
- 失败时统一返回错误体：`{"success":false,"error_code":...,"error_message":...}`

---

### 8.13 `GET /api/v1/drain_jobs/query?job_id=...`

**作用**  
查询某个 drain job 的运行状态和统计信息。

**curl**

```bash
curl "http://127.0.0.1:9003/api/v1/drain_jobs/query?job_id=4ab1f0d8-7b9d-4d1f-9f49-1ddf0d2a3b7c"
```

**请求要求**

- `job_id` 必须存在
- `job_id` 必须能被解析成合法 UUID

**成功示例**

```json
{
  "success": true,
  "job_id": "4ab1f0d8-7b9d-4d1f-9f49-1ddf0d2a3b7c",
  "type": 0,
  "type_name": "DRAIN",
  "status": 2,
  "status_name": "RUNNING",
  "created_at_ms_epoch": 1710000000000,
  "last_updated_at_ms_epoch": 1710000001000,
  "segments": ["segment-a"],
  "succeeded_units": 0,
  "failed_units": 0,
  "blocked_units": 0,
  "active_units": 1,
  "migrated_bytes": 1048576,
  "message": "",
  "error_code": 0,
  "error_message": ""
}
```

补充说明：

- 响应统一是：`Content-Type: application/json; charset=utf-8`
- 常见状态码：`200` / `400` / `404` / `503`
- `400`：缺少 `job_id` 或 UUID 非法
- `404`：job 不存在
- `503`：service plane 未激活
- 失败时统一返回错误体：`{"success":false,"error_code":...,"error_message":...}`

---

### 8.14 `POST /api/v1/drain_jobs/cancel?job_id=...`

**作用**  
取消一个 drain job。

**curl**

```bash
curl -X POST "http://127.0.0.1:9003/api/v1/drain_jobs/cancel?job_id=4ab1f0d8-7b9d-4d1f-9f49-1ddf0d2a3b7c"
```

**请求要求**

- `job_id` 必须存在
- `job_id` 必须能被解析成合法 UUID

**成功示例**

```json
{
  "success": true,
  "job_id": "4ab1f0d8-7b9d-4d1f-9f49-1ddf0d2a3b7c",
  "status": "CANCELED",
  "error_code": 0,
  "error_message": ""
}
```

补充说明：

- 响应统一是：`Content-Type: application/json; charset=utf-8`
- 常见状态码：`200` / `400` / `404` / `500` / `503`
- `400`：缺少 `job_id` 或 UUID 非法
- `404`：job 不存在
- `500`：job 当前状态不允许取消
- `503`：service plane 未激活
- 失败时统一返回错误体：`{"success":false,"error_code":...,"error_message":...}`

---

### 8.15 `GET /api/v1/segments/status?segment=...`

**作用**  
查询某个 segment 当前状态。

**curl**

```bash
curl "http://127.0.0.1:9003/api/v1/segments/status?segment=segment-a"
```

**请求要求**

- Query 参数 `segment` 必须存在且非空

**成功示例**

```json
{
  "success": true,
  "segment": "segment-a",
  "status": 1,
  "status_name": "OK",
  "error_code": 0,
  "error_message": ""
}
```

`status_name` 的源码枚举值包括：

- `UNDEFINED`
- `OK`
- `DRAINING`
- `DRAINED`
- `UNMOUNTING`

补充说明：

- 响应统一是：`Content-Type: application/json; charset=utf-8`
- 常见状态码：`200` / `400` / `404` / `503`
- `400`：缺少 `segment`
- `404`：segment 不存在或未挂载
- `503`：service plane 未激活
- 失败时统一返回错误体：`{"success":false,"error_code":...,"error_message":...}`

---

## 9. 最容易写错的 8 个点

1. **把 Metadata HTTP 和 Admin HTTP 写成同一个 server**  
   错。源码里是两个不同对象、两个不同 HTTP server。

2. **把两组接口写成同一个端口**  
   错。默认端口不同：Metadata `8080`，Admin `9003`。

3. **把 `/metadata` 写成 path 参数形式**  
   错。源码是 `?key=...`，不是 `/metadata/<key>`。

4. **把 Metadata PUT 写成“必须是 JSON”，或把 `rpc_meta` 判重写成固定前缀规则**  
   错。源码保存的是原始 body；重复写保护的触发条件是 **key 字符串中包含 `rpc_meta`**，不是只匹配某个固定前缀。

5. **把 `/leader` 写成带 `role` 的 JSON**  
   错。源码只返回 `present`，以及可选的 `leader_address`、`view_version`。

6. **把 `/query_key` / `/query_segment` 想当然写成“缺参数就一定 400”**  
   错。当前 C++ Admin 源码里，这两个接口都没有单独的 HTTP 层缺参 `400` 校验。

7. **把 `/metrics/summary` 写成多行固定指标表**  
   错。源码返回的是一行摘要字符串。

8. **把 `enable_metric_reporting` 理解成“是否开启 Admin HTTP”**  
   错。它只控制周期性日志上报线程，不决定 HTTP server 是否启动。

---

## 10. 最终应如何向领导表述

如果只说一句话，最准确的表达应该是：

> **在 `vLLM + LMCache + Mooncake Store` 这套模式下，Mooncake 侧的核心是 `mooncake_master`。它通常在同一个进程里同时提供两套 HTTP 服务：一套负责底层元数据读写，另一套负责管理、观测和排障。两套接口默认分属不同端口，职责清晰、边界明确。**

如果再补一句：

> **这份报告里本文覆盖范围内的 C++ `mooncake_master` metadata/admin 接口，其路径、请求方式、请求格式和返回格式，均已按仓库源码逐项核对。**

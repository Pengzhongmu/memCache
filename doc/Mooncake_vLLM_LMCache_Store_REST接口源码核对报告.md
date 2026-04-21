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

---

## 3. 这套场景里，实际该怎么看进程

从“部署角色”角度看，这个场景会涉及以下角色：

| 角色 | 是否属于本仓源码可直接证明 | 是否独立进程 | 说明 |
|---|---|---|---|
| `mooncake_master` | 是 | 是 | Mooncake 侧核心进程 |
| Metadata HTTP 服务 | 是 | 通常不是 | 通常内嵌在 `mooncake_master` 中 |
| Master Admin HTTP 服务 | 是 | 通常不是 | 同样由 `mooncake_master` 提供 |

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
- `key` 缺失或为空时：HTTP `400`，Body：`Missing key parameter`
- 未找到时：HTTP `404`，Body：`metadata not found`

注意：

- 这里的 `Content-Type: application/json` 是**成功读取时**的行为
- 服务端本身**不会重新组织 JSON 对象**，而是把原始 value 直接返回

**成功示例**

```text
<此前写入该 key 的原始字符串值>
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| 原始字符串 value | 返回指定 key 对应的原始 metadata value；handler 只负责原样返回，不会解析、校验或重组字段 | `HttpMetadataServer` 从内存 KV 中取出 `store_[key]` 并直接写回响应 |

**错误示例（未找到）**

```text
metadata not found
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `metadata not found` | 指定 key 不存在 | `HttpMetadataServer` 固定返回文本 |

**错误示例（key 缺失或为空）**

```text
Missing key parameter
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `Missing key parameter` | `key` query 参数缺失，或值为空（如 `?key=`） | `HttpMetadataServer` 固定返回文本 |

**常见状态码**

- `200`：成功
- `400`：`key` 缺失或为空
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
  --data-binary '{"ip_or_host_name":"node01","rpc_port":0}'
```

**返回格式**

- 成功时：HTTP `200`
- 成功时 Body：纯文本 `metadata updated`
- `key` 缺失或为空时：HTTP `400`，Body：`Missing key parameter`
- 命中重复写入保护时：HTTP `400`，Body：`Duplicate rpc_meta key not allowed`

补充说明：

- 重复写入保护的触发条件，不是“必须匹配固定前缀”
- 按 C++ Metadata Server 源码，**只要 key 字符串中包含 `rpc_meta` 且该 key 已存在**，就会返回重复写入错误
- 服务端直接读取原始 body，不检查 `Content-Type` 是否一定是 `application/json`

**成功示例**

```text
metadata updated
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `metadata updated` | metadata 写入或覆盖成功 | `HttpMetadataServer` 固定返回文本 |

**错误示例（重复写入）**

```text
Duplicate rpc_meta key not allowed
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `Duplicate rpc_meta key not allowed` | 当 key 字符串包含 `rpc_meta` 且该 key 已存在时，拒绝重复写入 | `HttpMetadataServer` 固定返回文本 |

**错误示例（key 缺失或为空）**

```text
Missing key parameter
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `Missing key parameter` | `key` query 参数缺失，或值为空（如 `?key=`） | `HttpMetadataServer` 固定返回文本 |

**常见状态码**

- `200`：成功
- `400`：`key` 缺失或为空，或**key 中包含 `rpc_meta` 且重复写入**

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
- `key` 缺失或为空时：HTTP `400`，Body：`Missing key parameter`
- 未找到时：HTTP `404`，Body：`metadata not found`

**成功示例**

```text
metadata deleted
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `metadata deleted` | metadata 删除成功 | `HttpMetadataServer` 固定返回文本 |

**错误示例（未找到）**

```text
metadata not found
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `metadata not found` | 指定 key 不存在，无法删除 | `HttpMetadataServer` 固定返回文本 |

**错误示例（key 缺失或为空）**

```text
Missing key parameter
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `Missing key parameter` | `key` query 参数缺失，或值为空（如 `?key=`） | `HttpMetadataServer` 固定返回文本 |

**常见状态码**

- `200`：成功
- `400`：`key` 缺失或为空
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

**成功示例**

```text
OK
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `OK` | Metadata HTTP 服务存活 | `HttpMetadataServer` 固定返回文本 |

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

**指标清单示意（非逐字面默认返回）**

下面示例按**当前源码中已定义且会被 `/metrics` 暴露的真实指标名**展开，主要用于核对指标全集与 Prometheus 文本结构；它不是“未发生业务前”的逐字面默认返回体，示例里的数值仅作结构示意：

```text
# HELP master_allocated_bytes Total memory bytes currently allocated across all segments
# TYPE master_allocated_bytes gauge
master_allocated_bytes 0
# HELP master_total_capacity_bytes Total memory capacity across all mounted segments
# TYPE master_total_capacity_bytes gauge
master_total_capacity_bytes 0
# HELP segment_allocated_bytes Total memory bytes currently allocated of the segment
# TYPE segment_allocated_bytes gauge
segment_allocated_bytes{segment="<actual-segment-name>"} 0
# HELP segment_total_capacity_bytes Total memory capacity of the mounted segment
# TYPE segment_total_capacity_bytes gauge
segment_total_capacity_bytes{segment="<actual-segment-name>"} 0
# HELP master_allocated_file_size_bytes Total bytes currently allocated for file storage in 3fs/nfs
# TYPE master_allocated_file_size_bytes gauge
master_allocated_file_size_bytes 0
# HELP master_total_file_capacity_bytes Total capacity for file storage in 3fs/nfs
# TYPE master_total_file_capacity_bytes gauge
master_total_file_capacity_bytes 0
# HELP master_key_count Total number of keys managed by the master
# TYPE master_key_count gauge
master_key_count 0
# HELP master_soft_pin_key_count Total number of soft-pinned keys managed by the master
# TYPE master_soft_pin_key_count gauge
master_soft_pin_key_count 0
# HELP master_active_clients Total number of active clients
# TYPE master_active_clients gauge
master_active_clients 0
# HELP master_value_size_bytes Distribution of object value sizes
# TYPE master_value_size_bytes histogram
master_value_size_bytes_bucket{le="4096.000000"} 0
master_value_size_bytes_bucket{le="65536.000000"} 0
master_value_size_bytes_bucket{le="262144.000000"} 0
master_value_size_bytes_bucket{le="1048576.000000"} 0
master_value_size_bytes_bucket{le="4194304.000000"} 0
master_value_size_bytes_bucket{le="16777216.000000"} 0
master_value_size_bytes_bucket{le="67108864.000000"} 0
master_value_size_bytes_bucket{le="+Inf"} 0
master_value_size_bytes_sum 0
master_value_size_bytes_count 0
# HELP master_exist_key_requests_total Total number of ExistKey requests received
# TYPE master_exist_key_requests_total counter
master_exist_key_requests_total 0
# HELP master_exist_key_failures_total Total number of failed ExistKey requests
# TYPE master_exist_key_failures_total counter
master_exist_key_failures_total 0
# HELP master_put_start_requests_total Total number of PutStart requests received
# TYPE master_put_start_requests_total counter
master_put_start_requests_total 0
# HELP master_put_start_failures_total Total number of failed PutStart requests
# TYPE master_put_start_failures_total counter
master_put_start_failures_total 0
# HELP master_put_end_requests_total Total number of PutEnd requests received
# TYPE master_put_end_requests_total counter
master_put_end_requests_total 0
# HELP master_put_end_failures_total Total number of failed PutEnd requests
# TYPE master_put_end_failures_total counter
master_put_end_failures_total 0
# HELP master_put_revoke_requests_total Total number of PutRevoke requests received
# TYPE master_put_revoke_requests_total counter
master_put_revoke_requests_total 0
# HELP master_put_revoke_failures_total Total number of failed PutRevoke requests
# TYPE master_put_revoke_failures_total counter
master_put_revoke_failures_total 0
# HELP master_get_replica_list_requests_total Total number of GetReplicaList requests received
# TYPE master_get_replica_list_requests_total counter
master_get_replica_list_requests_total 0
# HELP master_get_replica_list_failures_total Total number of failed GetReplicaList requests
# TYPE master_get_replica_list_failures_total counter
master_get_replica_list_failures_total 0
# HELP master_get_replica_list_by_regex_requests_total Total number of GetReplicaListByRegex requests received
# TYPE master_get_replica_list_by_regex_requests_total counter
master_get_replica_list_by_regex_requests_total 0
# HELP master_get_replica_list_by_regex_failures_total Total number of failed GetReplicaListByRegex requests
# TYPE master_get_replica_list_by_regex_failures_total counter
master_get_replica_list_by_regex_failures_total 0
# HELP master_remove_requests_total Total number of Remove requests received
# TYPE master_remove_requests_total counter
master_remove_requests_total 0
# HELP master_remove_failures_total Total number of failed Remove requests
# TYPE master_remove_failures_total counter
master_remove_failures_total 0
# HELP master_remove_by_regex_requests_total Total number of RemoveByRegex requests received
# TYPE master_remove_by_regex_requests_total counter
master_remove_by_regex_requests_total 0
# HELP master_remove_by_regex_failures_total Total number of failed RemoveByRegex requests
# TYPE master_remove_by_regex_failures_total counter
master_remove_by_regex_failures_total 0
# HELP master_remove_all_requests_total Total number of Remove all requests received
# TYPE master_remove_all_requests_total counter
master_remove_all_requests_total 0
# HELP master_remove_all_failures_total Total number of failed Remove all requests
# TYPE master_remove_all_failures_total counter
master_remove_all_failures_total 0
# HELP master_mount_segment_requests_total Total number of MountSegment requests received
# TYPE master_mount_segment_requests_total counter
master_mount_segment_requests_total 0
# HELP master_mount_segment_failures_total Total number of failed MountSegment requests
# TYPE master_mount_segment_failures_total counter
master_mount_segment_failures_total 0
# HELP master_unmount_segment_requests_total Total number of UnmountSegment requests received
# TYPE master_unmount_segment_requests_total counter
master_unmount_segment_requests_total 0
# HELP master_unmount_segment_failures_total Total number of failed UnmountSegment requests
# TYPE master_unmount_segment_failures_total counter
master_unmount_segment_failures_total 0
# HELP master_remount_segment_requests_total Total number of RemountSegment requests received
# TYPE master_remount_segment_requests_total counter
master_remount_segment_requests_total 0
# HELP master_remount_segment_failures_total Total number of failed RemountSegment requests
# TYPE master_remount_segment_failures_total counter
master_remount_segment_failures_total 0
# HELP master_ping_requests_total Total number of ping requests received
# TYPE master_ping_requests_total counter
master_ping_requests_total 0
# HELP master_ping_failures_total Total number of failed ping requests
# TYPE master_ping_failures_total counter
master_ping_failures_total 0
# HELP master_copy_start_requests_total Total number of CopyStart requests received
# TYPE master_copy_start_requests_total counter
master_copy_start_requests_total 0
# HELP master_copy_start_failures_total Total number of failed CopyStart requests
# TYPE master_copy_start_failures_total counter
master_copy_start_failures_total 0
# HELP master_copy_end_requests_total Total number of CopyEnd requests received
# TYPE master_copy_end_requests_total counter
master_copy_end_requests_total 0
# HELP master_copy_end_failures_total Total number of failed CopyEnd requests
# TYPE master_copy_end_failures_total counter
master_copy_end_failures_total 0
# HELP master_copy_revoke_requests_total Total number of CopyRevoke requests received
# TYPE master_copy_revoke_requests_total counter
master_copy_revoke_requests_total 0
# HELP master_copy_revoke_failures_total Total number of failed CopyRevoke requests
# TYPE master_copy_revoke_failures_total counter
master_copy_revoke_failures_total 0
# HELP master_move_start_requests_total Total number of MoveStart requests received
# TYPE master_move_start_requests_total counter
master_move_start_requests_total 0
# HELP master_move_start_failures_total Total number of failed MoveStart requests
# TYPE master_move_start_failures_total counter
master_move_start_failures_total 0
# HELP master_move_end_requests_total Total number of MoveEnd requests received
# TYPE master_move_end_requests_total counter
master_move_end_requests_total 0
# HELP master_move_end_failures_total Total number of failed MoveEnd requests
# TYPE master_move_end_failures_total counter
master_move_end_failures_total 0
# HELP master_move_revoke_requests_total Total number of MoveRevoke requests received
# TYPE master_move_revoke_requests_total counter
master_move_revoke_requests_total 0
# HELP master_move_revoke_failures_total Total number of failed MoveRevoke requests
# TYPE master_move_revoke_failures_total counter
master_move_revoke_failures_total 0
# HELP master_evict_disk_replica_requests_total Total number of EvictDiskReplica requests received
# TYPE master_evict_disk_replica_requests_total counter
master_evict_disk_replica_requests_total 0
# HELP master_evict_disk_replica_failures_total Total number of failed EvictDiskReplica requests
# TYPE master_evict_disk_replica_failures_total counter
master_evict_disk_replica_failures_total 0
# HELP master_create_copy_task_requests_total Total number of Copy requests received
# TYPE master_create_copy_task_requests_total counter
master_create_copy_task_requests_total 0
# HELP master_create_copy_task_failures_total Total number of failed Copy requests
# TYPE master_create_copy_task_failures_total counter
master_create_copy_task_failures_total 0
# HELP master_create_move_task_requests_total Total number of Move requests received
# TYPE master_create_move_task_requests_total counter
master_create_move_task_requests_total 0
# HELP master_create_move_task_failures_total Total number of failed Move requests
# TYPE master_create_move_task_failures_total counter
master_create_move_task_failures_total 0
# HELP master_update_task_requests_total Total number of MarkTaskToComplete requests received
# TYPE master_update_task_requests_total counter
master_update_task_requests_total 0
# HELP master_update_task_failures_total Total number of failed MarkTaskToComplete requests
# TYPE master_update_task_failures_total counter
master_update_task_failures_total 0
# HELP master_query_task_requests_total Total number of QueryTask requests received
# TYPE master_query_task_requests_total counter
master_query_task_requests_total 0
# HELP master_query_task_failures_total Total number of failed QueryTask requests
# TYPE master_query_task_failures_total counter
master_query_task_failures_total 0
# HELP master_fetch_tasks_requests_total Total number of FetchTasks requests received
# TYPE master_fetch_tasks_requests_total counter
master_fetch_tasks_requests_total 0
# HELP master_fetch_tasks_failures_total Total number of failed FetchTasks requests
# TYPE master_fetch_tasks_failures_total counter
master_fetch_tasks_failures_total 0
# HELP master_batch_exist_key_requests_total Total number of BatchExistKey requests received
# TYPE master_batch_exist_key_requests_total counter
master_batch_exist_key_requests_total 0
# HELP master_batch_exist_key_failures_total Total number of failed BatchExistKey requests
# TYPE master_batch_exist_key_failures_total counter
master_batch_exist_key_failures_total 0
# HELP master_batch_query_ip_requests_total Total number of BatchQueryIp requests received
# TYPE master_batch_query_ip_requests_total counter
master_batch_query_ip_requests_total 0
# HELP master_batch_query_ip_failures_total Total number of failed BatchQueryIp requests
# TYPE master_batch_query_ip_failures_total counter
master_batch_query_ip_failures_total 0
# HELP master_batch_replica_clear_requests_total Total number of BatchReplicaClear requests received
# TYPE master_batch_replica_clear_requests_total counter
master_batch_replica_clear_requests_total 0
# HELP master_batch_replica_clear_failures_total Total number of failed BatchReplicaClear requests
# TYPE master_batch_replica_clear_failures_total counter
master_batch_replica_clear_failures_total 0
# HELP master_batch_get_replica_list_requests_total Total number of BatchGetReplicaList requests received
# TYPE master_batch_get_replica_list_requests_total counter
master_batch_get_replica_list_requests_total 0
# HELP master_batch_get_replica_list_failures_total Total number of failed BatchGetReplicaList requests
# TYPE master_batch_get_replica_list_failures_total counter
master_batch_get_replica_list_failures_total 0
# HELP master_batch_put_start_requests_total Total number of BatchPutStart requests received
# TYPE master_batch_put_start_requests_total counter
master_batch_put_start_requests_total 0
# HELP master_batch_put_start_failures_total Total number of failed BatchPutStart requests
# TYPE master_batch_put_start_failures_total counter
master_batch_put_start_failures_total 0
# HELP master_batch_put_end_requests_total Total number of BatchPutEnd requests received
# TYPE master_batch_put_end_requests_total counter
master_batch_put_end_requests_total 0
# HELP master_batch_put_end_failures_total Total number of failed BatchPutEnd requests
# TYPE master_batch_put_end_failures_total counter
master_batch_put_end_failures_total 0
# HELP master_batch_put_revoke_requests_total Total number of BatchPutRevoke requests received
# TYPE master_batch_put_revoke_requests_total counter
master_batch_put_revoke_requests_total 0
# HELP master_batch_put_revoke_failures_total Total number of failed BatchPutRevoke requests
# TYPE master_batch_put_revoke_failures_total counter
master_batch_put_revoke_failures_total 0
# HELP master_successful_evictions_total Total number of successful eviction operations
# TYPE master_successful_evictions_total counter
master_successful_evictions_total 0
# HELP master_attempted_evictions_total Total number of attempted eviction operations
# TYPE master_attempted_evictions_total counter
master_attempted_evictions_total 0
# HELP master_evicted_key_count Total number of keys evicted
# TYPE master_evicted_key_count counter
master_evicted_key_count 0
# HELP master_evicted_size_bytes Total bytes of evicted objects
# TYPE master_evicted_size_bytes counter
master_evicted_size_bytes 0
# HELP master_put_start_discard_cnt Total number of discarded PutStart operations
# TYPE master_put_start_discard_cnt counter
master_put_start_discard_cnt 0
# HELP master_put_start_release_cnt Total number of released PutStart operations
# TYPE master_put_start_release_cnt counter
master_put_start_release_cnt 0
# HELP master_put_start_discarded_staging_size Total size of memory replicas in discarded but not yet released PutStart operations
# TYPE master_put_start_discarded_staging_size gauge
master_put_start_discarded_staging_size 0
# HELP master_snapshot_duration_ms Distribution of snapshot operation durations in milliseconds
# TYPE master_snapshot_duration_ms histogram
master_snapshot_duration_ms_bucket{le="0.000000"} 0
master_snapshot_duration_ms_bucket{le="500.000000"} 0
master_snapshot_duration_ms_bucket{le="1000.000000"} 0
master_snapshot_duration_ms_bucket{le="5000.000000"} 0
master_snapshot_duration_ms_bucket{le="10000.000000"} 0
master_snapshot_duration_ms_bucket{le="30000.000000"} 0
master_snapshot_duration_ms_bucket{le="60000.000000"} 0
master_snapshot_duration_ms_bucket{le="120000.000000"} 0
master_snapshot_duration_ms_bucket{le="180000.000000"} 0
master_snapshot_duration_ms_bucket{le="240000.000000"} 0
master_snapshot_duration_ms_bucket{le="300000.000000"} 0
master_snapshot_duration_ms_bucket{le="+Inf"} 0
master_snapshot_duration_ms_sum 0
master_snapshot_duration_ms_count 0
# HELP master_snapshot_success Total number of successful snapshot operations
# TYPE master_snapshot_success counter
master_snapshot_success 0
# HELP master_snapshot_fail Total number of failed snapshot operations
# TYPE master_snapshot_fail counter
master_snapshot_fail 0
# HELP ha_oplog_last_sequence_id Latest OpLog sequence ID written by Primary
# TYPE ha_oplog_last_sequence_id gauge
ha_oplog_last_sequence_id 0
# HELP ha_oplog_applied_sequence_id Latest OpLog sequence ID applied by Standby
# TYPE ha_oplog_applied_sequence_id gauge
ha_oplog_applied_sequence_id 0
# HELP ha_oplog_standby_lag Number of OpLog entries Standby is behind Primary
# TYPE ha_oplog_standby_lag gauge
ha_oplog_standby_lag 0
# HELP ha_oplog_pending_entries Number of out-of-order entries waiting in OpLogApplier
# TYPE ha_oplog_pending_entries gauge
ha_oplog_pending_entries 0
# HELP ha_pending_mutation_queue_size Number of mutations pending etcd write retry
# TYPE ha_pending_mutation_queue_size gauge
ha_pending_mutation_queue_size 0
# HELP ha_standby_state Current state of the Standby service (0=STOPPED, 1=CONNECTING, 2=SYNCING, 3=WATCHING, 4=RECOVERING, 5=RECONNECTING, 6=PROMOTING, 7=PROMOTED, 8=FAILED)
# TYPE ha_standby_state gauge
ha_standby_state 0
# HELP ha_oplog_skipped_entries_total Total number of OpLog entries skipped due to timeout
# TYPE ha_oplog_skipped_entries_total counter
ha_oplog_skipped_entries_total 0
# HELP ha_oplog_checksum_failures_total Total number of OpLog entries with checksum verification failures
# TYPE ha_oplog_checksum_failures_total counter
ha_oplog_checksum_failures_total 0
# HELP ha_oplog_gap_resolve_attempts_total Total number of attempts to resolve missing OpLog entries
# TYPE ha_oplog_gap_resolve_attempts_total counter
ha_oplog_gap_resolve_attempts_total 0
# HELP ha_oplog_gap_resolve_success_total Total number of successfully resolved missing OpLog entries
# TYPE ha_oplog_gap_resolve_success_total counter
ha_oplog_gap_resolve_success_total 0
# HELP ha_oplog_etcd_write_failures_total Total number of failed etcd write operations
# TYPE ha_oplog_etcd_write_failures_total counter
ha_oplog_etcd_write_failures_total 0
# HELP ha_oplog_etcd_write_retries_total Total number of etcd write retry attempts
# TYPE ha_oplog_etcd_write_retries_total counter
ha_oplog_etcd_write_retries_total 0
# HELP ha_oplog_watch_disconnections_total Total number of OpLog watch disconnections
# TYPE ha_oplog_watch_disconnections_total counter
ha_oplog_watch_disconnections_total 0
# HELP ha_oplog_applied_entries_total Total number of OpLog entries successfully applied
# TYPE ha_oplog_applied_entries_total counter
ha_oplog_applied_entries_total 0
# HELP ha_state_transitions_total Total number of Standby state machine transitions
# TYPE ha_state_transitions_total counter
ha_state_transitions_total 0
# HELP ha_oplog_etcd_write_latency_us Latency of etcd write operations in microseconds
# TYPE ha_oplog_etcd_write_latency_us histogram
ha_oplog_etcd_write_latency_us_bucket{le="100.000000"} 0
ha_oplog_etcd_write_latency_us_bucket{le="500.000000"} 0
ha_oplog_etcd_write_latency_us_bucket{le="1000.000000"} 0
ha_oplog_etcd_write_latency_us_bucket{le="5000.000000"} 0
ha_oplog_etcd_write_latency_us_bucket{le="10000.000000"} 0
ha_oplog_etcd_write_latency_us_bucket{le="50000.000000"} 0
ha_oplog_etcd_write_latency_us_bucket{le="100000.000000"} 0
ha_oplog_etcd_write_latency_us_bucket{le="500000.000000"} 0
ha_oplog_etcd_write_latency_us_bucket{le="1000000.000000"} 0
ha_oplog_etcd_write_latency_us_bucket{le="5000000.000000"} 0
ha_oplog_etcd_write_latency_us_bucket{le="+Inf"} 0
ha_oplog_etcd_write_latency_us_sum 0
ha_oplog_etcd_write_latency_us_count 0
# HELP ha_oplog_apply_latency_us Latency of OpLog entry application in microseconds
# TYPE ha_oplog_apply_latency_us histogram
ha_oplog_apply_latency_us_bucket{le="10.000000"} 0
ha_oplog_apply_latency_us_bucket{le="50.000000"} 0
ha_oplog_apply_latency_us_bucket{le="100.000000"} 0
ha_oplog_apply_latency_us_bucket{le="500.000000"} 0
ha_oplog_apply_latency_us_bucket{le="1000.000000"} 0
ha_oplog_apply_latency_us_bucket{le="5000.000000"} 0
ha_oplog_apply_latency_us_bucket{le="10000.000000"} 0
ha_oplog_apply_latency_us_bucket{le="50000.000000"} 0
ha_oplog_apply_latency_us_bucket{le="100000.000000"} 0
ha_oplog_apply_latency_us_bucket{le="+Inf"} 0
ha_oplog_apply_latency_us_sum 0
ha_oplog_apply_latency_us_count 0
```

说明：

- 上面示例使用的都是**真实指标名**，没有引入任何源码里不存在的指标
- `segment_*` 是带动态 label 的指标；只有存在实际 segment 名时才会出现，对应 label 值也应以真实 segment 名为准
- 实际运行时，某些 counter / histogram 是否已经出现在 `/metrics` 返回体里，还取决于该指标是否已经被更新、`inc` 或 `observe`
- 这里为了便于核对指标全集，统一使用占位 label 和示意数值；例如 `master_value_size_bytes` 在源码初始化路径中已做过 `observe(0)`，因此真实初始返回体不应机械理解为“所有 histogram 一定全 0”

**解释（Master 指标）**

| 指标 | 类型 | 含义 | 来源 |
|---|---|---|---|
| `master_allocated_bytes` | gauge | 当前所有 segment 已分配的内存字节数 | `MasterMetricManager`；内存分配全局统计 |
| `master_total_capacity_bytes` | gauge | 当前所有已挂载 segment 的总内存容量字节数 | `MasterMetricManager`；segment 容量全局统计 |
| `segment_allocated_bytes{segment="..."}` | dynamic gauge | 指定 segment 当前已分配的内存字节数 | `MasterMetricManager`；按 segment 的内存分配统计 |
| `segment_total_capacity_bytes{segment="..."}` | dynamic gauge | 指定 segment 的总容量字节数 | `MasterMetricManager`；按 segment 的容量统计 |
| `master_allocated_file_size_bytes` | gauge | 当前文件存储（3fs/nfs）已分配的字节数 | `MasterMetricManager`；文件存储统计 |
| `master_total_file_capacity_bytes` | gauge | 当前文件存储（3fs/nfs）的总容量字节数 | `MasterMetricManager`；文件存储统计 |
| `master_key_count` | gauge | Master 当前管理的 key 总数 | `MasterMetricManager`；元数据/key 统计 |
| `master_soft_pin_key_count` | gauge | 当前 soft-pin 状态的 key 总数 | `MasterMetricManager`；soft pin 统计 |
| `master_active_clients` | gauge | 当前活跃 client 数量 | `MasterMetricManager`；client 活跃度统计 |
| `master_value_size_bytes` | histogram | 对象 value 大小分布；Prometheus 会展开为 `bucket/sum/count` | `MasterMetricManager`；对象大小分布统计 |
| `master_exist_key_requests_total` | counter | `ExistKey` 请求累计次数 | `MasterMetricManager`；`ExistKey` RPC 计数 |
| `master_exist_key_failures_total` | counter | `ExistKey` 失败累计次数 | `MasterMetricManager`；`ExistKey` RPC 失败计数 |
| `master_put_start_requests_total` | counter | `PutStart` 请求累计次数 | `MasterMetricManager`；`PutStart` RPC 计数 |
| `master_put_start_failures_total` | counter | `PutStart` 失败累计次数 | `MasterMetricManager`；`PutStart` RPC 失败计数 |
| `master_put_end_requests_total` | counter | `PutEnd` 请求累计次数 | `MasterMetricManager`；`PutEnd` RPC 计数 |
| `master_put_end_failures_total` | counter | `PutEnd` 失败累计次数 | `MasterMetricManager`；`PutEnd` RPC 失败计数 |
| `master_put_revoke_requests_total` | counter | `PutRevoke` 请求累计次数 | `MasterMetricManager`；`PutRevoke` RPC 计数 |
| `master_put_revoke_failures_total` | counter | `PutRevoke` 失败累计次数 | `MasterMetricManager`；`PutRevoke` RPC 失败计数 |
| `master_get_replica_list_requests_total` | counter | `GetReplicaList` 请求累计次数 | `MasterMetricManager`；`GetReplicaList` RPC 计数 |
| `master_get_replica_list_failures_total` | counter | `GetReplicaList` 失败累计次数 | `MasterMetricManager`；`GetReplicaList` RPC 失败计数 |
| `master_get_replica_list_by_regex_requests_total` | counter | `GetReplicaListByRegex` 请求累计次数 | `MasterMetricManager`；`GetReplicaListByRegex` RPC 计数 |
| `master_get_replica_list_by_regex_failures_total` | counter | `GetReplicaListByRegex` 失败累计次数 | `MasterMetricManager`；`GetReplicaListByRegex` RPC 失败计数 |
| `master_remove_requests_total` | counter | `Remove` 请求累计次数 | `MasterMetricManager`；`Remove` RPC 计数 |
| `master_remove_failures_total` | counter | `Remove` 失败累计次数 | `MasterMetricManager`；`Remove` RPC 失败计数 |
| `master_remove_by_regex_requests_total` | counter | `RemoveByRegex` 请求累计次数 | `MasterMetricManager`；`RemoveByRegex` RPC 计数 |
| `master_remove_by_regex_failures_total` | counter | `RemoveByRegex` 失败累计次数 | `MasterMetricManager`；`RemoveByRegex` RPC 失败计数 |
| `master_remove_all_requests_total` | counter | `RemoveAll` 请求累计次数 | `MasterMetricManager`；`RemoveAll` RPC 计数 |
| `master_remove_all_failures_total` | counter | `RemoveAll` 失败累计次数 | `MasterMetricManager`；`RemoveAll` RPC 失败计数 |
| `master_mount_segment_requests_total` | counter | `MountSegment` 请求累计次数 | `MasterMetricManager`；`MountSegment` RPC 计数 |
| `master_mount_segment_failures_total` | counter | `MountSegment` 失败累计次数 | `MasterMetricManager`；`MountSegment` RPC 失败计数 |
| `master_unmount_segment_requests_total` | counter | `UnmountSegment` 请求累计次数 | `MasterMetricManager`；`UnmountSegment` RPC 计数 |
| `master_unmount_segment_failures_total` | counter | `UnmountSegment` 失败累计次数 | `MasterMetricManager`；`UnmountSegment` RPC 失败计数 |
| `master_remount_segment_requests_total` | counter | `RemountSegment` 请求累计次数 | `MasterMetricManager`；`RemountSegment` RPC 计数 |
| `master_remount_segment_failures_total` | counter | `RemountSegment` 失败累计次数 | `MasterMetricManager`；`RemountSegment` RPC 失败计数 |
| `master_ping_requests_total` | counter | `ping` 请求累计次数 | `MasterMetricManager`；`ping` RPC 计数 |
| `master_ping_failures_total` | counter | `ping` 失败累计次数 | `MasterMetricManager`；`ping` RPC 失败计数 |
| `master_copy_start_requests_total` | counter | `CopyStart` 请求累计次数 | `MasterMetricManager`；`CopyStart` RPC 计数 |
| `master_copy_start_failures_total` | counter | `CopyStart` 失败累计次数 | `MasterMetricManager`；`CopyStart` RPC 失败计数 |
| `master_copy_end_requests_total` | counter | `CopyEnd` 请求累计次数 | `MasterMetricManager`；`CopyEnd` RPC 计数 |
| `master_copy_end_failures_total` | counter | `CopyEnd` 失败累计次数 | `MasterMetricManager`；`CopyEnd` RPC 失败计数 |
| `master_copy_revoke_requests_total` | counter | `CopyRevoke` 请求累计次数 | `MasterMetricManager`；`CopyRevoke` RPC 计数 |
| `master_copy_revoke_failures_total` | counter | `CopyRevoke` 失败累计次数 | `MasterMetricManager`；`CopyRevoke` RPC 失败计数 |
| `master_move_start_requests_total` | counter | `MoveStart` 请求累计次数 | `MasterMetricManager`；`MoveStart` RPC 计数 |
| `master_move_start_failures_total` | counter | `MoveStart` 失败累计次数 | `MasterMetricManager`；`MoveStart` RPC 失败计数 |
| `master_move_end_requests_total` | counter | `MoveEnd` 请求累计次数 | `MasterMetricManager`；`MoveEnd` RPC 计数 |
| `master_move_end_failures_total` | counter | `MoveEnd` 失败累计次数 | `MasterMetricManager`；`MoveEnd` RPC 失败计数 |
| `master_move_revoke_requests_total` | counter | `MoveRevoke` 请求累计次数 | `MasterMetricManager`；`MoveRevoke` RPC 计数 |
| `master_move_revoke_failures_total` | counter | `MoveRevoke` 失败累计次数 | `MasterMetricManager`；`MoveRevoke` RPC 失败计数 |
| `master_evict_disk_replica_requests_total` | counter | `EvictDiskReplica` 请求累计次数 | `MasterMetricManager`；`EvictDiskReplica` RPC 计数 |
| `master_evict_disk_replica_failures_total` | counter | `EvictDiskReplica` 失败累计次数 | `MasterMetricManager`；`EvictDiskReplica` RPC 失败计数 |
| `master_create_copy_task_requests_total` | counter | 创建 `Copy` 任务请求累计次数 | `MasterMetricManager`；`Copy task` 管理 RPC 计数 |
| `master_create_copy_task_failures_total` | counter | 创建 `Copy` 任务失败累计次数 | `MasterMetricManager`；`Copy task` 管理 RPC 失败计数 |
| `master_create_move_task_requests_total` | counter | 创建 `Move` 任务请求累计次数 | `MasterMetricManager`；`Move task` 管理 RPC 计数 |
| `master_create_move_task_failures_total` | counter | 创建 `Move` 任务失败累计次数 | `MasterMetricManager`；`Move task` 管理 RPC 失败计数 |
| `master_update_task_requests_total` | counter | `MarkTaskToComplete` 请求累计次数 | `MasterMetricManager`；任务状态更新 RPC 计数 |
| `master_update_task_failures_total` | counter | `MarkTaskToComplete` 失败累计次数 | `MasterMetricManager`；任务状态更新 RPC 失败计数 |
| `master_query_task_requests_total` | counter | `QueryTask` 请求累计次数 | `MasterMetricManager`；任务查询 RPC 计数 |
| `master_query_task_failures_total` | counter | `QueryTask` 失败累计次数 | `MasterMetricManager`；任务查询 RPC 失败计数 |
| `master_fetch_tasks_requests_total` | counter | `FetchTasks` 请求累计次数 | `MasterMetricManager`；任务拉取 RPC 计数 |
| `master_fetch_tasks_failures_total` | counter | `FetchTasks` 失败累计次数 | `MasterMetricManager`；任务拉取 RPC 失败计数 |
| `master_batch_exist_key_requests_total` | counter | `BatchExistKey` 请求累计次数 | `MasterMetricManager`；批量 `ExistKey` RPC 计数 |
| `master_batch_exist_key_failures_total` | counter | `BatchExistKey` 失败累计次数 | `MasterMetricManager`；批量 `ExistKey` RPC 失败计数 |
| `master_batch_query_ip_requests_total` | counter | `BatchQueryIp` 请求累计次数 | `MasterMetricManager`；批量 `QueryIp` RPC 计数 |
| `master_batch_query_ip_failures_total` | counter | `BatchQueryIp` 失败累计次数 | `MasterMetricManager`；批量 `QueryIp` RPC 失败计数 |
| `master_batch_replica_clear_requests_total` | counter | `BatchReplicaClear` 请求累计次数 | `MasterMetricManager`；批量 `ReplicaClear` RPC 计数 |
| `master_batch_replica_clear_failures_total` | counter | `BatchReplicaClear` 失败累计次数 | `MasterMetricManager`；批量 `ReplicaClear` RPC 失败计数 |
| `master_batch_get_replica_list_requests_total` | counter | `BatchGetReplicaList` 请求累计次数 | `MasterMetricManager`；批量 `GetReplicaList` RPC 计数 |
| `master_batch_get_replica_list_failures_total` | counter | `BatchGetReplicaList` 失败累计次数 | `MasterMetricManager`；批量 `GetReplicaList` RPC 失败计数 |
| `master_batch_put_start_requests_total` | counter | `BatchPutStart` 请求累计次数 | `MasterMetricManager`；批量 `PutStart` RPC 计数 |
| `master_batch_put_start_failures_total` | counter | `BatchPutStart` 失败累计次数 | `MasterMetricManager`；批量 `PutStart` RPC 失败计数 |
| `master_batch_put_end_requests_total` | counter | `BatchPutEnd` 请求累计次数 | `MasterMetricManager`；批量 `PutEnd` RPC 计数 |
| `master_batch_put_end_failures_total` | counter | `BatchPutEnd` 失败累计次数 | `MasterMetricManager`；批量 `PutEnd` RPC 失败计数 |
| `master_batch_put_revoke_requests_total` | counter | `BatchPutRevoke` 请求累计次数 | `MasterMetricManager`；批量 `PutRevoke` RPC 计数 |
| `master_batch_put_revoke_failures_total` | counter | `BatchPutRevoke` 失败累计次数 | `MasterMetricManager`；批量 `PutRevoke` RPC 失败计数 |
| `master_successful_evictions_total` | counter | 成功驱逐操作累计次数 | `MasterMetricManager`；驱逐统计 |
| `master_attempted_evictions_total` | counter | 尝试驱逐操作累计次数 | `MasterMetricManager`；驱逐统计 |
| `master_evicted_key_count` | counter | 累计被驱逐的 key 数量 | `MasterMetricManager`；驱逐统计 |
| `master_evicted_size_bytes` | counter | 累计被驱逐对象字节数 | `MasterMetricManager`；驱逐统计 |
| `master_put_start_discard_cnt` | counter | 被丢弃的 `PutStart` 累计次数 | `MasterMetricManager`；`PutStart` 丢弃统计 |
| `master_put_start_release_cnt` | counter | 已释放的 `PutStart` 累计次数 | `MasterMetricManager`；`PutStart` 丢弃回收统计 |
| `master_put_start_discarded_staging_size` | gauge | 已丢弃但尚未释放的内存副本总字节数 | `MasterMetricManager`；`PutStart` 丢弃暂存区统计 |
| `master_snapshot_duration_ms` | histogram | 快照操作时延分布（毫秒）；Prometheus 会展开为 `bucket/sum/count` | `MasterMetricManager`；快照线程统计 |
| `master_snapshot_success` | counter | 快照成功累计次数 | `MasterMetricManager`；快照线程统计 |
| `master_snapshot_fail` | counter | 快照失败累计次数 | `MasterMetricManager`；快照线程统计 |

**解释（HA 指标）**

| 指标 | 类型 | 含义 | 来源 |
|---|---|---|---|
| `ha_oplog_last_sequence_id` | gauge | Primary 已写入的最新 `OpLog sequence ID` | `HAMetricManager`；Primary `OpLog` 写入统计 |
| `ha_oplog_applied_sequence_id` | gauge | Standby 已应用的最新 `OpLog sequence ID` | `HAMetricManager`；Standby `OpLog` 应用统计 |
| `ha_oplog_standby_lag` | gauge | Standby 相对 Primary 落后的 `OpLog` 条目数 | `HAMetricManager`；主从复制 lag 统计 |
| `ha_oplog_pending_entries` | gauge | `OpLogApplier` 中等待按序应用的乱序条目数 | `HAMetricManager`；`OpLogApplier` 队列统计 |
| `ha_pending_mutation_queue_size` | gauge | 等待重试写入 etcd 的 mutation 数量 | `HAMetricManager`；etcd 写入重试队列统计 |
| `ha_standby_state` | gauge | `Standby` 状态机当前状态值；`0=STOPPED, 1=CONNECTING, 2=SYNCING, 3=WATCHING, 4=RECOVERING, 5=RECONNECTING, 6=PROMOTING, 7=PROMOTED, 8=FAILED` | `HAMetricManager`；`Standby` 状态机统计 |
| `ha_oplog_skipped_entries_total` | counter | 因超时被跳过的 `OpLog` 条目累计数 | `HAMetricManager`；`OpLog` 应用异常统计 |
| `ha_oplog_checksum_failures_total` | counter | `OpLog` 校验失败累计数 | `HAMetricManager`；`OpLog` 校验异常统计 |
| `ha_oplog_gap_resolve_attempts_total` | counter | 缺失 `OpLog` 条目补齐尝试累计次数 | `HAMetricManager`；`gap resolve` 统计 |
| `ha_oplog_gap_resolve_success_total` | counter | 缺失 `OpLog` 条目补齐成功累计次数 | `HAMetricManager`；`gap resolve` 统计 |
| `ha_oplog_etcd_write_failures_total` | counter | etcd 写入失败累计次数 | `HAMetricManager`；etcd 持久化统计 |
| `ha_oplog_etcd_write_retries_total` | counter | etcd 写入重试累计次数 | `HAMetricManager`；etcd 持久化统计 |
| `ha_oplog_watch_disconnections_total` | counter | `OpLog watch` 断连累计次数 | `HAMetricManager`；watch 通道稳定性统计 |
| `ha_oplog_applied_entries_total` | counter | 成功应用的 `OpLog` 条目累计数 | `HAMetricManager`；Standby 应用统计 |
| `ha_state_transitions_total` | counter | `Standby` 状态机状态迁移累计次数 | `HAMetricManager`；`Standby` 状态机统计 |
| `ha_oplog_etcd_write_latency_us` | histogram | etcd 写入时延分布（微秒）；Prometheus 会展开为 `bucket/sum/count` | `HAMetricManager`；etcd 持久化时延统计 |
| `ha_oplog_apply_latency_us` | histogram | `OpLog` 应用时延分布（微秒）；Prometheus 会展开为 `bucket/sum/count` | `HAMetricManager`；`OpLog` 应用时延统计 |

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

**成功示例**

```text
role=standby, state=starting, service_ready=false, master={Mem Storage: 0 B / 0 B | SSD Storage: 0 B / 0 B | Keys: 0 (soft-pinned: 0) | Clients: 0 | Requests (Success/Total): PutStart=0/0, PutEnd=0/0, PutRevoke=0/0, Get=0/0, Exist=0/0, Del=0/0, DelAll=0/0, Ping=0/0, CopyStart=0/0, CopyEnd=0/0, CopyRevoke=0/0, MoveStart=0/0, MoveEnd=0/0, MoveRevoke=0/0, EvictDiskReplica=0/0 | Batch Requests (Req=Success/PartialSuccess/Total, Item=Success/Total): PutStart:(Req=0/0/0, Item=0/0), PutEnd:(Req=0/0/0, Item=0/0), PutRevoke:(Req=0/0/0, Item=0/0), Get:(Req=0/0/0, Item=0/0), ExistKey:(Req=0/0/0, Item=0/0), QueryIp:(Req=0/0/0, Item=0/0), Clear:(Req=0/0/0, Item=0/0), CreateMoveTask:(Req=0/0), CreateCopyTask:(Req=0/0), QueryTask=(Req=0/0), FetchTasks=(Req=0/0), MarkTaskToComplete= (Req=0/0),  | Eviction: Success/Attempts=0/0, keys=0, size=0 B | Discard: Released/Total=0/0, StagingSize=0 B | Snapshots: Success=0, Fail=0}, ha={HA Metrics Summary: last_seq=0, applied_seq=0, lag=0, pending=0, mutation_queue=0, batch_commits=0, sync_commits=0, skipped=0, checksum_fail=0, etcd_fail=0, watch_disconn=0, state=0}
```

说明：

- 上面是按当前源码默认状态拼出来的零值示例：`role=standby`、`state=starting`、`service_ready=false`
- `leader` 与 `view_version` 是**可选尾字段**；只有当前进程已经观测到 leader 时才会附加到行尾
- `master={...}` 内部是 `MasterMetricManager::get_summary_string()` 的真实字符串格式
- `ha={...}` 内部是 `HAMetricManager::get_summary_string()` 的真实字符串格式

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `role` | 当前 Master 运行角色 | `MasterAdminServer`，来自 `MasterRuntimeRoleToString(snapshot.state)` |
| `state` | 当前 HA 运行状态 | `MasterAdminServer`，来自 `MasterRuntimeStateToString(snapshot.state)` |
| `service_ready` | 当前 service plane 是否已可用 | `MasterAdminServer`，来自 `snapshot.service_available` |
| `master={...}` | Master 侧人类可读摘要，包括内存/文件容量、key 数、client 数、普通请求 `Success/Total` 统计、批量请求 `Req=Success/PartialSuccess/Total` 与 `Item=Success/Total` 统计，以及驱逐、Discard、Snapshots 等 | `MasterMetricManager::get_summary_string()` |
| `ha={...}` | HA 侧人类可读摘要，包括 `OpLog` 序列号、lag、pending、mutation queue、batch commit、checksum 失败、watch 断连、状态值等 | `HAMetricManager::get_summary_string()` |
| `leader` | 当前已观测到的 leader 地址 | `snapshot.leader_view->leader_address`；仅在 leader 已观测到时出现 |
| `view_version` | 当前 leader 视图版本 | `snapshot.leader_view->view_version`；仅在 leader 已观测到时出现 |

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

**成功示例（未观测到 leader）**

```json
{
  "status": "ok",
  "role": "standby",
  "ha_state": "starting",
  "service_ready": false
}
```

**成功示例（已观测到 leader）**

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

- `status` 在当前源码实现里固定写成 `ok`
- `role`、`ha_state`、`service_ready` 都来自运行时 snapshot，不是固定常量
- `service_ready` 才负责表达当前服务面是否 ready
- `leader_address` 和 `view_version` 是**可选字段**
- 只有当前进程已经观测到 leader 时才会出现

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `status` | 健康检查状态；当前实现固定为 `ok` | `MasterAdminServer::BuildHealthJson()` 固定写入 |
| `role` | 当前 Master 运行角色 | `MasterRuntimeRoleToString(snapshot.state)` |
| `ha_state` | 当前 HA 运行状态 | `MasterRuntimeStateToString(snapshot.state)` |
| `service_ready` | 当前 service plane 是否已可用 | `snapshot.service_available` |
| `leader_address` | 当前已观测到的 leader 地址；可选字段 | `snapshot.leader_view->leader_address` |
| `view_version` | 当前 leader 视图版本；可选字段 | `snapshot.leader_view->view_version` |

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
- Body：`leader`、`standby` 或 `unknown`

**成功示例**

```text
standby
```

补充说明：

- 返回值直接来自 `MasterRuntimeRoleToString(snapshot.state)`
- 源码里的 fallback 字符串是 `unknown`

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `standby` | 当 `snapshot.state` 为 `kStarting`、`kStandby`、`kCandidate`、`kRecovering`、`kCatchingUp` 时返回 | `MasterRuntimeRoleToString(snapshot.state)` |
| `leader` | 当 `snapshot.state` 为 `kLeaderWarmup` 或 `kServing` 时返回 | `MasterRuntimeRoleToString(snapshot.state)` |
| `unknown` | fallback 返回值 | `MasterRuntimeRoleToString(snapshot.state)` fallback |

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

**成功示例**

```text
starting
```

也可能是：

- `starting`
- `standby`
- `candidate`
- `recovering`
- `catching_up`
- `leader_warmup`
- `serving`

补充说明：

- 源码里还保留了 fallback 字符串：`unknown`

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `starting` | 当前 HA 运行状态为 starting | `MasterRuntimeStateToString(snapshot.state)` |
| `standby` / `candidate` / `recovering` / `catching_up` / `leader_warmup` / `serving` | 其他可能的 HA 状态字符串 | `MasterRuntimeStateToString(snapshot.state)` |
| `unknown` | fallback 返回值 | `MasterRuntimeStateToString(snapshot.state)` fallback |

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

**成功示例（未观测到 leader）**

```json
{
  "present": false
}
```

**成功示例（已观测到 leader）**

```json
{
  "present": true,
  "leader_address": "127.0.0.1:50051",
  "view_version": 1
}
```

注意：这个接口**没有** `role` 字段。

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `present` | 是否已经观测到 leader | `MasterAdminServer::BuildLeaderJson()` |
| `leader_address` | 当前 leader 地址；仅 `present=true` 时出现 | `snapshot.leader_view->leader_address` |
| `view_version` | 当前 leader 视图版本；仅 `present=true` 时出现 | `snapshot.leader_view->view_version` |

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
- 仅凭当前 handler 源码，可以确认它不会先在 HTTP 层做缺参 `400` 校验；更具体的缺参表现取决于 `req.get_query_value("key")` 的返回结果

**成功示例**

```text
{"size_":<size>,"buffer_address_":<address>,"protocol_":"<protocol>","transport_endpoint_":"<transport_endpoint>"}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `size_` | 该 memory replica 的字节大小 | `AllocatedBuffer::Descriptor::size_` |
| `buffer_address_` | 该 memory replica 的缓冲区地址 | `AllocatedBuffer::Descriptor::buffer_address_` |
| `protocol_` | 访问该 replica 所使用的协议 | `AllocatedBuffer::Descriptor::protocol_` |
| `transport_endpoint_` | 访问该 replica 的传输端点 | `AllocatedBuffer::Descriptor::transport_endpoint_` |

说明：

- 成功时 Body 是**逐行文本**，每一行都是一个 memory replica 的 `buffer_descriptor` JSON，handler 会在每个 JSON 后追加换行符 `\n`
- 如果同一个 key 下存在多个 memory replica，就会返回多行

**错误示例（对象不存在）**

```text
OBJECT_NOT_FOUND
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `OBJECT_NOT_FOUND` | 底层对象不存在 | `toString(ErrorCode::OBJECT_NOT_FOUND)` |

**错误示例（service plane 未激活）**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `SetServiceUnavailable()` 统一错误结构 |
| `error_code` | 错误码；`-1011` 表示当前模式不可用 | `toInt(ErrorCode::UNAVAILABLE_IN_CURRENT_MODE)` |
| `error_message` | 错误消息；表示当前 service plane 未激活 | `SetServiceUnavailable()` 固定返回文本 |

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

- Status：成功 `200` / `keys` 未提供或解析后为空时 `400` / service plane 未激活时 `503`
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
          "size_": 0,
          "buffer_address_": 0,
          "protocol_": "<protocol>",
          "transport_endpoint_": "<transport_endpoint>"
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

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 整个批量查询请求是否在 HTTP handler 层处理成功 | `/batch_query_keys` handler 固定结构 |
| `data` | 以请求 key 为键的结果映射 | `/batch_query_keys` handler 逐个 key 拼接 |
| `data.<key>.ok` | 当前 key 是否查询成功 | `/batch_query_keys` handler 固定结构 |
| `data.<key>.values` | 当前 key 的 memory replica 描述符列表（仅包含 memory replica） | handler 遍历 `result.value().replicas`，跳过非 memory replica，并序列化 `buffer_descriptor` |
| `data.<key>.error` | 当前 key 查询失败时的错误字符串 | `toString(result.error())` |
| `values[].size_` | 该 memory replica 的字节大小 | `AllocatedBuffer::Descriptor::size_` |
| `values[].buffer_address_` | 该 memory replica 的缓冲区地址 | `AllocatedBuffer::Descriptor::buffer_address_` |
| `values[].protocol_` | 访问该 replica 所使用的协议 | `AllocatedBuffer::Descriptor::protocol_` |
| `values[].transport_endpoint_` | 访问该 replica 的传输端点 | `AllocatedBuffer::Descriptor::transport_endpoint_` |

**错误示例（缺少 keys）**

```json
{
  "success": false,
  "error": "No keys provided. Use ?keys=key1,key2,..."
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `/batch_query_keys` handler 固定结构 |
| `error` | 错误消息；表示 `keys` 为空（例如未传 `keys` 或传入 `?keys=`） | `/batch_query_keys` handler 固定返回文本 |

**错误示例（service plane 未激活）**

```json
{
  "success": false,
  "error": "service plane is not active"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `/batch_query_keys` handler 固定结构 |
| `error` | 错误消息；表示当前 service plane 未激活 | `/batch_query_keys` handler 固定返回文本 |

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

**成功示例**

```text
<key_1>
<key_2>
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| 每行一个 key | 返回 `GetAllKeysForAdmin()` 给出的 key 列表；每行一个，末尾带换行；如果列表为空则 body 也可能为空 | `GetAllKeysForAdmin()` 结果逐行拼接 |

**错误示例（service plane 未激活）**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `SetServiceUnavailable()` 统一错误结构 |
| `error_code` | 错误码；`-1011` 表示当前模式不可用 | `toInt(ErrorCode::UNAVAILABLE_IN_CURRENT_MODE)` |
| `error_message` | 错误消息；表示当前 service plane 未激活 | `SetServiceUnavailable()` 固定返回文本 |

**错误示例（后端查询失败）**

```text
Failed to get all keys
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `Failed to get all keys` | 后端获取 key 列表失败 | `/get_all_keys` handler 固定返回文本 |

---

### 8.10 `GET /get_all_segments`

**作用**  
列出当前已挂载且状态为 `SegmentStatus::OK` 的 segment。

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

**成功示例**

```text
<segment_name_1>
<segment_name_2>
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| 每行一个 segment 名 | 返回当前已挂载且 `SegmentStatus::OK` 的 segment 名；每行一个，末尾带换行；如果列表为空则 body 也可能为空 | `GetAllSegmentsForAdmin()` 结果逐行拼接 |

**错误示例（service plane 未激活）**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `SetServiceUnavailable()` 统一错误结构 |
| `error_code` | 错误码；`-1011` 表示当前模式不可用 | `toInt(ErrorCode::UNAVAILABLE_IN_CURRENT_MODE)` |
| `error_message` | 错误消息；表示当前 service plane 未激活 | `SetServiceUnavailable()` 固定返回文本 |

**错误示例（后端查询失败）**

```text
Failed to get all segments
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `Failed to get all segments` | 后端获取 segment 列表失败 | `/get_all_segments` handler 固定返回文本 |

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

**成功示例**

```text
segment-a
Used(bytes): <used>
Capacity(bytes) : <capacity>
```

**解释**

| 行内容 | 含义 | 来源 |
|---|---|---|
| 第 1 行 `segment-a` | 被查询的 segment 名 | 直接来自 query 参数 `segment` |
| 第 2 行 `Used(bytes): ...` | 当前已用容量（字节） | `QuerySegmentForAdmin()` 返回的 `used` |
| 第 3 行 `Capacity(bytes) : ...` | 当前总容量（字节） | `QuerySegmentForAdmin()` 返回的 `capacity` |

**常见状态码**

- `200`：成功
- `500`：查询失败
- `503`：service plane 未激活

**错误示例（service plane 未激活）**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `SetServiceUnavailable()` 统一错误结构 |
| `error_code` | 错误码；`-1011` 表示当前模式不可用 | `toInt(ErrorCode::UNAVAILABLE_IN_CURRENT_MODE)` |
| `error_message` | 错误消息；表示当前 service plane 未激活 | `SetServiceUnavailable()` 固定返回文本 |

**错误示例（查询失败）**

```text
Failed to query segment
```

**解释**

| 返回文本 | 含义 | 来源 |
|---|---|---|
| `Failed to query segment` | 后端查询 segment 使用量或容量失败 | `/query_segment` handler 固定返回文本 |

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
    "target_segments": [],
    "max_concurrency": 4
  }'
```

**成功示例**

```json
{
  "success": true,
  "job_id": "123456789-987654321",
  "status": "CREATED",
  "error_code": 0,
  "error_message": ""
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功 | `HttpCreateDrainJobResponse` |
| `job_id` | 新创建 drain job 的 `job_id` 字符串，格式由 `UuidToString(result.value())` 决定（形如 `<uint64>-<uint64>`） | `UuidToString(result.value())` |
| `status` | 新建 job 的状态字符串；成功时固定为 `CREATED` | `/api/v1/drain_jobs` handler 成功分支固定写入 |
| `error_code` | 错误码；成功时为 `0` | `HttpCreateDrainJobResponse` 默认值 / 错误响应统一结构 |
| `error_message` | 错误消息；成功时为空字符串 | `HttpCreateDrainJobResponse` 默认值 / 错误响应统一结构 |

**错误示例（service plane 未激活）**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `SetServiceUnavailable()` 统一错误结构 |
| `error_code` | 错误码；`-1011` 表示当前模式不可用 | `toInt(ErrorCode::UNAVAILABLE_IN_CURRENT_MODE)` |
| `error_message` | 错误消息；表示当前 service plane 未激活 | `SetServiceUnavailable()` 固定返回文本 |

**错误示例（JSON 不合法）**

```json
{
  "success": false,
  "error_code": -600,
  "error_message": "Invalid JSON body: <parser detail from e.what()>"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `HttpErrorResponse` |
| `error_code` | 错误码；`-600` 表示参数非法 | `toInt(ErrorCode::INVALID_PARAMS)` |
| `error_message` | 错误消息前缀；实际运行时会在后面拼接解析器返回的细节 | `"Invalid JSON body: " + e.what()` |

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
curl "http://127.0.0.1:9003/api/v1/drain_jobs/query?job_id=123456789-987654321"
```

**请求要求**

- `job_id` 必须存在
- `job_id` 必须是可被 `ParseJobId` / `StringToUuid` 解析的字符串（格式形如 `<uint64>-<uint64>`）

**成功示例**

```json
{
  "success": true,
  "job_id": "123456789-987654321",
  "type": 0,
  "type_name": "DRAIN",
  "status": 0,
  "status_name": "CREATED",
  "created_at_ms_epoch": 0,
  "last_updated_at_ms_epoch": 0,
  "segments": ["segment-a"],
  "succeeded_units": 0,
  "failed_units": 0,
  "blocked_units": 0,
  "active_units": 0,
  "migrated_bytes": 0,
  "message": "",
  "error_code": 0,
  "error_message": ""
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功 | `HttpQueryDrainJobResponse` |
| `job_id` | 被查询 drain job 的 `job_id` 字符串，格式由 `UuidToString(job.id)` 决定（形如 `<uint64>-<uint64>`） | `UuidToString(job.id)` |
| `type` | job 类型枚举数值；当前 drain job 为 `0` | `static_cast<int32_t>(job.type)` |
| `type_name` | job 类型枚举字符串；当前为 `DRAIN` | `EnumToString(job.type)` |
| `status` | job 状态枚举数值 | `static_cast<int32_t>(job.status)` |
| `status_name` | job 状态枚举字符串 | `EnumToString(job.status)` |
| `created_at_ms_epoch` | job 创建时间的毫秒级 Unix 时间戳 | `job.created_at_ms_epoch` |
| `last_updated_at_ms_epoch` | job 最近更新时间的毫秒级 Unix 时间戳 | `job.last_updated_at_ms_epoch` |
| `segments` | 当前 job 涉及的源 segment 列表 | `job.segments` |
| `succeeded_units` | 已成功完成的迁移单元数 | `job.succeeded_units` |
| `failed_units` | 已失败的迁移单元数 | `job.failed_units` |
| `blocked_units` | 当前被阻塞的迁移单元数 | `job.blocked_units` |
| `active_units` | 当前活跃中的迁移单元数 | `job.active_units` |
| `migrated_bytes` | 当前已迁移的总字节数 | `job.migrated_bytes` |
| `message` | job 当前附带的文本消息 | `job.message` |
| `error_code` | 错误码；成功时为 `0` | `HttpQueryDrainJobResponse` 默认值 / 错误响应统一结构 |
| `error_message` | 错误消息；成功时为空字符串 | `HttpQueryDrainJobResponse` 默认值 / 错误响应统一结构 |

**错误示例（缺少或非法 job_id）**

```json
{
  "success": false,
  "error_code": -600,
  "error_message": "Missing or invalid job_id"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `HttpErrorResponse` |
| `error_code` | 错误码；`-600` 表示参数非法 | `ParseJobId()` 失败后返回 `ErrorCode::INVALID_PARAMS` |
| `error_message` | 错误消息；表示 `job_id` 缺失或格式非法 | `/api/v1/drain_jobs/query` handler 固定返回文本 |

**错误示例（job 不存在）**

```json
{
  "success": false,
  "error_code": -1402,
  "error_message": "JOB_NOT_FOUND"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `HttpErrorResponse` |
| `error_code` | 错误码；`-1402` 表示 job 不存在 | `toInt(ErrorCode::JOB_NOT_FOUND)` |
| `error_message` | 错误消息；表示指定 job 未找到 | `toString(ErrorCode::JOB_NOT_FOUND)` |

**错误示例（service plane 未激活）**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `SetServiceUnavailable()` 统一错误结构 |
| `error_code` | 错误码；`-1011` 表示当前模式不可用 | `toInt(ErrorCode::UNAVAILABLE_IN_CURRENT_MODE)` |
| `error_message` | 错误消息；表示当前 service plane 未激活 | `SetServiceUnavailable()` 固定返回文本 |

补充说明：

- 响应统一是：`Content-Type: application/json; charset=utf-8`
- 常见状态码：`200` / `400` / `404` / `503`
- `400`：缺少 `job_id` 或 `job_id` 字符串非法
- `404`：job 不存在
- `503`：service plane 未激活
- 失败时统一返回错误体：`{"success":false,"error_code":...,"error_message":...}`

---

### 8.14 `POST /api/v1/drain_jobs/cancel?job_id=...`

**作用**  
取消一个 drain job。

**curl**

```bash
curl -X POST "http://127.0.0.1:9003/api/v1/drain_jobs/cancel?job_id=123456789-987654321"
```

**请求要求**

- `job_id` 必须存在
- `job_id` 必须是可被 `ParseJobId` / `StringToUuid` 解析的字符串（格式形如 `<uint64>-<uint64>`）

**成功示例**

```json
{
  "success": true,
  "job_id": "123456789-987654321",
  "status": "CANCELED",
  "error_code": 0,
  "error_message": ""
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功 | `HttpCancelDrainJobResponse` |
| `job_id` | 被取消 drain job 的 `job_id` 字符串，格式由 `UuidToString(job_id_result.value())` 决定（形如 `<uint64>-<uint64>`） | `UuidToString(job_id_result.value())` |
| `status` | 取消成功后的状态字符串；成功时固定为 `CANCELED` | `/api/v1/drain_jobs/cancel` handler 成功分支固定写入 |
| `error_code` | 错误码；成功时为 `0` | `HttpCancelDrainJobResponse` 默认值 / 错误响应统一结构 |
| `error_message` | 错误消息；成功时为空字符串 | `HttpCancelDrainJobResponse` 默认值 / 错误响应统一结构 |

**错误示例（缺少或非法 job_id）**

```json
{
  "success": false,
  "error_code": -600,
  "error_message": "Missing or invalid job_id"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `HttpErrorResponse` |
| `error_code` | 错误码；`-600` 表示参数非法 | `ParseJobId()` 失败后返回 `ErrorCode::INVALID_PARAMS` |
| `error_message` | 错误消息；表示 `job_id` 缺失或格式非法 | `/api/v1/drain_jobs/cancel` handler 固定返回文本 |

**错误示例（job 不存在）**

```json
{
  "success": false,
  "error_code": -1402,
  "error_message": "JOB_NOT_FOUND"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `HttpErrorResponse` |
| `error_code` | 错误码；`-1402` 表示 job 不存在 | `toInt(ErrorCode::JOB_NOT_FOUND)` |
| `error_message` | 错误消息；表示指定 job 未找到 | `toString(ErrorCode::JOB_NOT_FOUND)` |

**错误示例（当前状态不可取消）**

```json
{
  "success": false,
  "error_code": -1010,
  "error_message": "UNAVAILABLE_IN_CURRENT_STATUS"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `HttpErrorResponse` |
| `error_code` | 错误码；`-1010` 表示当前状态下不可执行取消 | `toInt(ErrorCode::UNAVAILABLE_IN_CURRENT_STATUS)` |
| `error_message` | 错误消息；表示 job 当前状态不允许取消 | `toString(ErrorCode::UNAVAILABLE_IN_CURRENT_STATUS)` |

**错误示例（service plane 未激活）**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `SetServiceUnavailable()` 统一错误结构 |
| `error_code` | 错误码；`-1011` 表示当前模式不可用 | `toInt(ErrorCode::UNAVAILABLE_IN_CURRENT_MODE)` |
| `error_message` | 错误消息；表示当前 service plane 未激活 | `SetServiceUnavailable()` 固定返回文本 |

补充说明：

- 响应统一是：`Content-Type: application/json; charset=utf-8`
- 常见状态码：`200` / `400` / `404` / `500` / `503`
- `400`：缺少 `job_id` 或 `job_id` 字符串非法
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

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；成功路径这里固定为 `true` | handler 中 `payload.success = true` |
| `segment` | 被查询的 segment 名 | query 参数 `segment` |
| `status` | segment 状态枚举数值 | `static_cast<int32_t>(result.value())` |
| `status_name` | segment 状态枚举字符串 | `EnumToString(result.value())` |
| `error_code` | 成功响应中的错误码；这里固定为 `0` | `HttpSegmentStatusResponse::error_code{0}` 默认值（handler 未覆盖） |
| `error_message` | 成功响应中的错误消息；这里为空字符串 | `HttpSegmentStatusResponse::error_message` 默认值（handler 未覆盖） |

**错误示例（缺少 segment）**

```json
{
  "success": false,
  "error_code": -600,
  "error_message": "Missing segment query parameter"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `HttpErrorResponse` |
| `error_code` | 错误码；`-600` 表示参数非法 | `toInt(ErrorCode::INVALID_PARAMS)` |
| `error_message` | 错误消息；表示缺少 `segment` query 参数 | `/api/v1/segments/status` handler 固定返回文本 |

**错误示例（segment 不存在）**

```json
{
  "success": false,
  "error_code": -101,
  "error_message": "SEGMENT_NOT_FOUND"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `HttpErrorResponse` |
| `error_code` | 错误码；`-101` 表示 segment 不存在 | `toInt(ErrorCode::SEGMENT_NOT_FOUND)` |
| `error_message` | 错误消息；表示指定 segment 未找到 | `toString(ErrorCode::SEGMENT_NOT_FOUND)` |

**错误示例（service plane 未激活）**

```json
{
  "success": false,
  "error_code": -1011,
  "error_message": "service plane is not active"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `SetServiceUnavailable()` 统一错误结构 |
| `error_code` | 错误码；`-1011` 表示当前模式不可用 | `toInt(ErrorCode::UNAVAILABLE_IN_CURRENT_MODE)` |
| `error_message` | 错误消息；表示当前 service plane 未激活 | `SetServiceUnavailable()` 固定返回文本 |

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

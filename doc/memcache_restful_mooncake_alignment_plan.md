# MemCache REST 接口对齐与扩展开发说明

## 1. 目的

本文档用于给开发人员和测试人员冻结本次 REST 接口工作的需求、边界、开发顺序和验收方式。

本次工作分两阶段：

1. **第一阶段：按已确认范围，对齐 Mooncake 现有 REST 接口。**
2. **第二阶段：在第一阶段基础上，补齐 MemCache 自己的管理与观测能力。**

本次工作面向初级开发人员，因此本文档不仅给出“要做什么”，还给出：

- 当前项目现状
- 哪些接口必须改、哪些必须新增
- 哪些接口当前缺少底层能力
- 哪些字段已经冻结到可编码程度
- 哪些问题必须放到“待讨论点”

---

## 2. 已冻结决策

以下决策已经冻结，开发和测试都必须按此执行，不再在开发过程中临时变更：

### 2.1 兼容级别

第一阶段采用：

> **接口级兼容**

即：

- 优先对齐接口路径、方法、调用参数、主要输出形态和主要状态码
- **不要求**完全复制 Mooncake 的双服务面、双端口部署方式
- 遇到当前项目架构与 Mooncake 冲突时，必须在本文档里显式写出偏离点

### 2.2 单端口实现

本项目第一阶段**仍然只保留一个 HTTP 端口**。

- 统一监听配置来自 `ock.mmc.meta_service.metrics_url`
- 默认值是 `http://127.0.0.1:8000`
- 不拆分 Metadata HTTP 端口和 Admin HTTP 端口

### 2.3 `GET /health` 统一返回 JSON

虽然 Mooncake 中 Metadata `/health` 是纯文本 `OK`，Admin `/health` 是 JSON，
但在本项目单端口方案下，冲突路径统一按以下规则冻结：

> **物理上只保留一个 `GET /health`，返回 JSON。**

因此：

- Mooncake Metadata `/health` 只保留在对标清单中，不再单独落地为纯文本接口
- Metadata 健康状态纳入统一 JSON `/health` 的 `service_ready` 语义中

### 2.4 仍按 Mooncake 两组接口组织文档

虽然物理实现只有一个端口，但文档仍按 Mooncake 的两组接口组织：

1. **Metadata HTTP 接口组**
2. **Master Admin HTTP 接口组**

这样做的目的不是拆两个 server，而是：

- 保留 Mooncake 对标关系
- 让测试人员知道每个接口原本属于哪一类
- 明确哪些偏离是因为本项目选择了单端口

### 2.5 启动与验收统一使用 `mmc_meta_service`

本次文档、开发和验收统一按 **`mmc_meta_service` 进程** 路径执行。

必须明确：

- **允许**用于验收的启动路径：`mmc_meta_service` / `MmcMetaServiceProcess`
- **不允许**用于 REST 验收的启动路径：`mmcs_meta_service_start()`

原因：`mmcs_meta_service_start()` 只启动 `MmcMetaService`，**不会启动 HTTP server**。

---

## 3. 当前项目事实基线（已按代码核对）

本节不是建议，是当前项目现状。开发人员必须先按这个现状理解，再改文档和代码。

### 3.1 Meta 服务启动入口

当前与本次工作相关的主要代码入口：

- 进程入口：`src/memcache/csrc/daemon/mmc_daemon.cpp`
- 进程流程：`src/memcache/csrc/meta_service/mmc_meta_service_process.cpp`
- Meta 服务：`src/memcache/csrc/meta_service/mmc_meta_service.cpp`
- HTTP 服务：`src/memcache/csrc/meta_service/mmc_http_server.cpp`

构建目标名：

- `mmc_meta_service`

对应 CMake 文件：

- `src/memcache/csrc/daemon/CMakeLists.txt`

### 3.2 当前 HTTP 服务是单 server、单端口

当前代码里只有一个 HTTP server：

- `MmcHttpServer`

监听配置：

- 结构体字段：`config.httpURL`
- 配置项：`ock.mmc.meta_service.metrics_url`
- 默认值：`http://127.0.0.1:8000`

当前代码没有第二个 Admin HTTP server，也没有第二个 Metadata HTTP server。

### 3.3 当前已经存在的 HTTP 路由

当前 `MmcHttpServer` 已注册的接口只有：

- `GET /health`
- `GET /get_all_keys`
- `GET /query_key`
- `GET /get_all_segments`
- `GET /metrics`
- `GET /metrics/summary`
- `GET /metrics/ptracer`

### 3.4 当前已经存在的底层可复用能力

虽然很多 Mooncake 路由还没有 REST 包装，但当前代码里已经有一些可复用能力：

- Config store 已启动：可用于 `/metadata` 包装
- Batch query RPC 已存在：可用于 `/batch_query_keys` 包装
- Segment 容量信息已存在：可用于 `/query_segment` 包装
- HA leader election 内部状态已存在：可用于 `/role` / `/ha_status` / `/leader` 包装
- Ptracer 已存在：可用于第二阶段部分时延指标实现

### 3.5 当前已经确认缺少的底层能力

以下能力当前代码里**没有现成完整实现**：

- drain job 子系统
- drain job 查询 / 取消
- Mooncake 风格的 segment 生命周期状态机
- prefix sharing 命中率数据源
- swap 带宽数据源
- query_key 所需的真实 `buffer_address_` / `transport_endpoint_`
- `view_version` 数据源

---

## 4. Mooncake vs MemCache 架构对比图

```text
Mooncake（源码调研结论）
┌───────────────────────────────┐
│ mooncake_master              │
│  ├─ Metadata HTTP : 8080     │ -> /metadata, /health(text)
│  ├─ Admin HTTP    : 9003     │ -> /metrics, /health(json), /leader ...
│  └─ RPC           : 50051    │
└───────────────────────────────┘

MemCache（本次冻结方案）
┌───────────────────────────────┐
│ mmc_meta_service             │
│  ├─ Unified HTTP : 8000      │ -> /metadata, /metrics, /health(json), ...
│  ├─ Meta RPC     : 5000      │
│  └─ Config store : 6000      │
└───────────────────────────────┘

说明：
1. 文档仍按 Metadata / Admin 两组接口组织
2. 物理上只保留一个 HTTP 端口
3. 同路径冲突按单端口规则统一处理，当前唯一冻结冲突点是 GET /health
```

---

## 5. 强制规则

### 5.1 先文档，后开发

必须先完善 `@doc/memcache_restful_api.md`，评审通过后才允许开始编码。

### 5.2 先做“现状差异表”和“能力映射/差距清单”

开发人员不允许上来直接改代码。

必须先把：

1. 现状差异表
2. 第一阶段能力映射/差距清单
3. 第二阶段数据来源表
4. 统计口径定义

写入文档并冻结。

### 5.3 同路径同方法但不兼容时，必须修改现有接口

如果当前项目已经存在与 Mooncake **相同的方法和路径**，但调用方式、状态码、输出格式或返回内容不兼容，那么必须直接修改现有接口。

不允许新增一个近似接口绕过兼容要求。

### 5.4 当前没有完全相同接口时，必须先判断底层能力是否存在

对于当前项目没有的 REST 接口，必须先分三类：

- **A 类**：当前已有同路径接口，但返回不兼容，直接修改
- **B 类**：当前无该 REST，但已有底层能力，可新增包装
- **C 类**：当前无该 REST，且底层能力也不完整，先列入待讨论，不允许初级开发直接写壳子接口冒充完成

### 5.5 第二阶段未冻结数据来源前，不允许开始编码

第二阶段接口只有在以下四项都写清楚后，才允许编码：

1. 统计口径
2. 数据来源
3. 埋点位置或聚合位置
4. 无数据 / 降级策略

### 5.6 第一阶段对标范围只以 Mooncake 调研报告冻结范围为准

第一阶段只对齐以下两组接口：

1. Metadata HTTP 接口组
2. Master Admin HTTP 接口组

不扩写 Mooncake 调研报告之外的外部 Proxy / vLLM / LMCache 自身接口。

### 5.7 REST 验收必须直接启动 `mmc_meta_service`

验收时必须直接启动 `mmc_meta_service`，再验证接口。

不允许：

- 只用单元测试替代 REST 验收
- 只用 `mmcs_meta_service_start()` 替代进程启动
- 不起服务就宣称接口通过

---

## 6. 第一阶段：现状差异表

### 6.1 当前接口现状与处理结论

| Mooncake 接口组 | 方法 | 路径 | 本项目现状 | 当前行为 | 处理分类 | 处理结论 |
|---|---|---|---|---|---|---|
| Metadata | GET | `/metadata?key=...` | 不存在 | 无 REST 包装；底层已有 config store | B | 新增 REST 包装 |
| Metadata | PUT | `/metadata?key=...` | 不存在 | 同上 | B | 新增 REST 包装 |
| Metadata | DELETE | `/metadata?key=...` | 不存在 | 同上 | B | 新增 REST 包装 |
| Metadata | GET | `/health` | 已存在冲突路径 | 当前返回纯文本 `OK\n` | A | 与 Admin `/health` 合并，统一改成 JSON |
| Admin | GET | `/metrics` | 已存在 | 返回 Prometheus 文本，但 header 仍是普通 `text/plain` | A | 修改 header 与指标集合说明 |
| Admin | GET | `/metrics/summary` | 已存在 | 当前为多行文本，只有 alloc/remove/get 三项 | A | 改成单行固定格式 |
| Admin | GET | `/health` | 已存在 | 当前返回纯文本 `OK\n` | A | 改成统一 JSON 健康接口 |
| Admin | GET | `/role` | 不存在 | 底层有 `haEnable` 和 `isLeader_` 状态 | B | 新增 REST 包装 |
| Admin | GET | `/ha_status` | 不存在 | 底层有 `haEnable` 和 `isLeader_` 状态 | B | 新增 REST 包装 |
| Admin | GET | `/leader` | 不存在 | 底层可知“自己是否 leader”，但缺少远端 leader 地址源 | B | 新增 REST，先按本项目最小可用语义实现 |
| Admin | GET | `/query_key?key=...` | 已存在 | 当前返回整块 JSON：`key/size/prot/numBlobs/blobs[{rank,medium}]` | A | 改成文本行式输出；字段细节见第 8 节 |
| Admin | GET | `/batch_query_keys?keys=...` | 不存在 | 内部已有 batch query RPC | B | 新增 REST 包装 |
| Admin | GET | `/get_all_keys` | 已存在 | 当前已是逐行文本 | A | 基本保留，补充错误口径 |
| Admin | GET | `/get_all_segments` | 已存在 | 当前返回 JSON 数组，元素是 `rank/medium/bmAddr/capacity/allocatedSize` | A | 改成逐行文本 segment_id |
| Admin | GET | `/query_segment?segment=...` | 不存在 | 底层已有 segment 容量信息 | B | 新增 REST 包装 |
| Admin | POST | `/api/v1/drain_jobs` | 不存在 | 当前无 drain job 子系统 | C | 列入待讨论，未评审前不编码 |
| Admin | GET | `/api/v1/drain_jobs/query?job_id=...` | 不存在 | 当前无 drain job 子系统 | C | 列入待讨论，未评审前不编码 |
| Admin | POST | `/api/v1/drain_jobs/cancel?job_id=...` | 不存在 | 当前无 drain job 子系统 | C | 列入待讨论，未评审前不编码 |
| Admin | GET | `/api/v1/segments/status?segment=...` | 不存在 | 当前无 Mooncake 式 segment 状态机，但可判断 segment 是否存在 | B | 新增 REST，先支持 `OK/UNDEFINED` |

### 6.2 本轮第一阶段建议交付边界

为了让初级开发可以落地，第一阶段交付边界按 A/B/C 分类冻结如下：

- **A 类：必须在本轮完成**
  - `/health`
  - `/metrics`
  - `/metrics/summary`
  - `/query_key`
  - `/get_all_keys`
  - `/get_all_segments`
- **B 类：本轮完成，但允许先补最小底层导出能力**
  - `/metadata` GET/PUT/DELETE
  - `/role`
  - `/ha_status`
  - `/leader`
  - `/batch_query_keys`
  - `/query_segment`
  - `/api/v1/segments/status`
- **C 类：当前无底层子系统，先列入待讨论，不允许初级开发直接进入编码**
  - `/api/v1/drain_jobs`
  - `/api/v1/drain_jobs/query`
  - `/api/v1/drain_jobs/cancel`

---

## 7. 第一阶段：能力映射/差距清单

本节用于说明“为什么某些接口可以直接做，为什么某些接口会卡住”。

| 接口 | 现有底层能力 | 当前代码依据 | 差距 | 处理方式 |
|---|---|---|---|---|
| `/metadata` | 有 | `MmcMetaService` 已启动 `confStore_` | 缺少 HTTP 包装 | 直接新增 REST 包装 |
| `/role` | 有一半 | `MmcMetaServiceLeaderElection` 内部有 `isLeader_` | 缺少外部 getter / 状态汇总 | 给 leader election 或 process 增加只读状态导出 |
| `/ha_status` | 有一半 | 有 `haEnable` + `isLeader_` | 没有 Mooncake 那种完整状态机 | 本期先冻结 `serving/standby` 两种 |
| `/leader` | 有一半 | 能判断“自己是不是 leader” | 缺少远端 leader 地址、缺少 `view_version` | 本期先支持“本节点为 leader”的可用语义；其他情况列待讨论 |
| `/query_key` | 有一半 | 只能拿到 `size/prot/numBlobs/rank/type` | 缺少真实 `buffer_address_` / `transport_endpoint_` | 本期只能冻结文本行式输出，字段映射见第 8 节；真实字段留待讨论 |
| `/batch_query_keys` | 有 | 内部已有 BatchQuery RPC | 输出字段依赖 `/query_key` 方案 | 与 `/query_key` 一起改 |
| `/get_all_segments` | 有 | 当前可得 `rank/medium/bmAddr/capacity/allocatedSize` | 没有 Mooncake 风格 segment 名字 | 本期定义 deterministic `segment_id` 规则 |
| `/query_segment` | 有 | 同上 | 依赖 `segment_id` 规则 | 按统一 `segment_id` 查询 |
| `/api/v1/segments/status` | 有一半 | 可判断 segment 是否存在 | 没有 drain/unmount 生命周期状态机 | 本期只支持 `OK/UNDEFINED` |
| `/api/v1/drain_jobs*` | 无 | 当前代码无 job registry / drain scheduler / segment migration API | 缺少完整子系统 | 列待讨论，不进入本轮编码 |

---

## 8. 第一阶段：逐接口兼容规格（已补充本项目现状）

### 8.0 第一阶段公共约束

1. 物理上统一走一个端口：`<host>:<port>`，端口来自 `ock.mmc.meta_service.metrics_url`
2. 文档里仍按 Metadata / Admin 两组接口写，但它们不是两个独立 listener
3. 所有 `curl` 示例中的 `<host>:<port>`，默认可理解为 `127.0.0.1:8000`
4. 发生同路径冲突时，以本节冻结规则为准，不允许开发人员自行发挥
5. 第一阶段所有接口中的 `leader_address`，统一使用 **`mmc_meta_service` 当前配置中的 `discoveryURL` 原始字符串**
6. `leader_address` 的格式不做二次转换，直接沿用配置原值，例如：`tcp://127.0.0.1:5000`
7. `/health`、`/leader`、`/metrics/summary` 中如果出现 `leader_address`，必须保持完全一致的字符串表示

### 8.1 Metadata HTTP 接口组

#### 8.1.1 `GET /metadata?key=...`

- **本项目现状**：当前无 REST；底层已有 config store
- **用途**：按 key 读取一条元数据
- **Method**：`GET`
- **Path**：`/metadata`
- **参数**：Query 参数 `key`
- **成功状态码**：`200`
- **失败状态码**：`400`、`404`
- **Content-Type**：`application/json`
- **开发要求**：
  - 直接调用 config store 的 `Get`
  - 成功时直接返回存进去的原始 value
  - 不重新组织 JSON 对象
- **调用示例**：`curl "http://<host>:<port>/metadata?key=mooncake/rpc_meta/node01"`
- **成功示例**：
  ```json
  {"ip_or_host_name":"node01","rpc_port":12345}
  ```
- **失败示例**：
  ```text
  metadata not found
  ```

#### 8.1.2 `PUT /metadata?key=...`

- **本项目现状**：当前无 REST；底层已有 config store
- **用途**：写入或覆盖一条元数据
- **Method**：`PUT`
- **Path**：`/metadata`
- **参数**：Query 参数 `key`
- **请求体**：原始 body，按原样保存
- **成功状态码**：`200`
- **失败状态码**：`400`
- **Content-Type**：`text/plain`
- **开发要求**：
  - 直接调用 config store 的 `Set`
  - 成功返回 `metadata updated`
  - 不在第一阶段自行发明业务字段校验
- **调用示例**：`curl -X PUT "http://<host>:<port>/metadata?key=mooncake/rpc_meta/node01" -H "Content-Type: application/json" --data-binary '{"ip_or_host_name":"node01","rpc_port":12345}'`
- **成功示例**：
  ```text
  metadata updated
  ```

#### 8.1.3 `DELETE /metadata?key=...`

- **本项目现状**：当前无 REST；底层已有 config store
- **用途**：删除一条元数据
- **Method**：`DELETE`
- **Path**：`/metadata`
- **参数**：Query 参数 `key`
- **成功状态码**：`200`
- **失败状态码**：`400`、`404`
- **Content-Type**：`text/plain`
- **开发要求**：
  - 直接调用 config store 的 `Remove`
  - 成功返回 `metadata deleted`
- **调用示例**：`curl -X DELETE "http://<host>:<port>/metadata?key=mooncake/rpc_meta/node01"`
- **成功示例**：
  ```text
  metadata deleted
  ```
- **失败示例**：
  ```text
  metadata not found
  ```

#### 8.1.4 `GET /health`

- **本项目现状**：当前已有 `/health`，但返回纯文本 `OK\n`
- **冻结结论**：由于单端口冲突，本项目**不再单独保留 Metadata 纯文本 `/health`**
- **实现方式**：统一复用 Admin `/health` JSON 版本
- **文档要求**：
  - 在 `@doc/memcache_restful_api.md` 中明确写出：Metadata `/health` 已被统一到 Admin `/health`
  - 测试人员按统一 JSON `/health` 验收，不再额外验收纯文本 `OK`

### 8.2 Master Admin HTTP 接口组

#### 8.2.1 `GET /metrics`

- **本项目现状**：已存在
- **当前输出**：Prometheus 文本，现有指标主要来自 `MmcMetaMetricManager`
- **用途**：输出完整 Prometheus 指标
- **Method**：`GET`
- **Path**：`/metrics`
- **成功状态码**：`200`
- **Content-Type**：`text/plain; version=0.0.4`
- **开发要求**：
  - 保留 Prometheus 文本格式
  - 第一阶段至少保证以下现有指标仍可输出：
    - `memcache_alloc_operations_total`
    - `memcache_remove_operations_total`
    - `memcache_get_operations_total`
    - `memcache_evict_operations_total`
    - `memcache_stored_keys`
- **调用示例**：`curl "http://<host>:<port>/metrics"`

#### 8.2.2 `GET /metrics/summary`

- **本项目现状**：已存在，但当前是多行文本
- **用途**：输出单行人可读摘要
- **Method**：`GET`
- **Path**：`/metrics/summary`
- **成功状态码**：`200`
- **Content-Type**：`text/plain; version=0.0.4`
- **冻结格式**：必须返回单行，固定按以下键顺序输出：
  ```text
  status=ok, role=<leader|standby>, ha_state=<serving|standby>, service_ready=<true|false>, alloc_operations=<n>, remove_operations=<n>, get_operations=<n>, evict_operations=<n>, stored_keys=<n>, leader_address=<discoveryURL|unknown>
  ```
- **开发要求**：
  - 不允许再返回多行表格
  - 不允许再使用 `master={...}` / `ha={...}` 这类占位符
  - `leader_address` 有值时必须直接使用 `discoveryURL` 原始字符串
  - `leader_address` 无法获取时填 `unknown`

#### 8.2.3 `GET /health`

- **本项目现状**：已存在，但当前返回纯文本 `OK\n`
- **用途**：统一输出 Meta 服务健康状态
- **Method**：`GET`
- **Path**：`/health`
- **成功状态码**：`200`
- **Content-Type**：`application/json; charset=utf-8`
- **冻结字段**：
  - `status`
  - `role`
  - `ha_state`
  - `service_ready`
  - `leader_address`（可选）
  - `view_version`（可选，当前允许省略）
- **冻结取值规则**：
  - `status`：服务正常时返回 `ok`
  - `service_ready`：仅在以下条件同时满足时返回 `true`
    1. `MmcMetaService::Start()` 返回成功
    2. `StartHttpServer()` 返回成功
    3. HTTP server 已进入监听态
  - `role`：
    - `haEnable=false` 时返回 `leader`
    - `haEnable=true` 且当前实例是 leader 时返回 `leader`
    - `haEnable=true` 且当前实例不是 leader 时返回 `standby`
  - `ha_state`：
    - `service_ready=true` 且 `role=leader` 时返回 `serving`
    - `service_ready=true` 且 `role=standby` 时返回 `standby`
  - `leader_address`：
    - 当 `role=leader` 时，直接使用 `discoveryURL` 原始字符串
    - 其他情况允许省略
  - `view_version`：当前项目无代码来源，第一阶段允许省略
- **成功示例**：
  ```json
  {
    "status": "ok",
    "role": "leader",
    "ha_state": "serving",
    "service_ready": true,
    "leader_address": "tcp://127.0.0.1:5000"
  }
  ```

#### 8.2.4 `GET /role`

- **本项目现状**：当前无 REST；底层有 `haEnable` 与 `isLeader_`
- **用途**：返回当前角色
- **Method**：`GET`
- **Path**：`/role`
- **成功状态码**：`200`
- **Content-Type**：`text/plain`
- **冻结规则**：
  - `haEnable=false` -> `leader`
  - `haEnable=true && isLeader=true` -> `leader`
  - `haEnable=true && isLeader=false` -> `standby`

#### 8.2.5 `GET /ha_status`

- **本项目现状**：当前无 REST；底层有 `haEnable` 与 `isLeader_`
- **用途**：返回当前高可用运行状态
- **Method**：`GET`
- **Path**：`/ha_status`
- **成功状态码**：`200`
- **Content-Type**：`text/plain`
- **第一阶段冻结状态范围**：
  - `serving`
  - `standby`
- **冻结规则**：
  - `haEnable=false` -> `serving`
  - `haEnable=true && isLeader=true` -> `serving`
  - `haEnable=true && isLeader=false` -> `standby`

#### 8.2.6 `GET /leader`

- **本项目现状**：当前无 REST；底层能判断本实例是否 leader，但没有远端 leader 地址源
- **用途**：返回当前 leader 是否可确认
- **Method**：`GET`
- **Path**：`/leader`
- **成功状态码**：`200`
- **Content-Type**：`application/json`
- **冻结规则**：
  - 当 `role=leader` 时返回：
    ```json
    {
      "present": true,
      "leader_address": "tcp://127.0.0.1:5000"
    }
    ```
  - 当 `role=standby` 且当前代码无法给出 leader 地址时返回：
    ```json
    {
      "present": false
    }
    ```
  - `leader_address` 有值时，必须直接使用 `discoveryURL` 原始字符串
  - 第一阶段不强制返回 `view_version`
  - **不能出现 `role` 字段**

#### 8.2.7 `GET /query_key?key=...`

- **本项目现状**：已存在，但当前返回整块 JSON 对象
- **用途**：查询某个 key 的副本信息
- **Method**：`GET`
- **Path**：`/query_key`
- **参数**：`key`
- **成功状态码**：`200`
- **失败状态码**：`400`、`404`
- **Content-Type**：`text/plain; version=0.0.4`
- **第一阶段冻结要求**：
  - 输出改为**每行一个 JSON**
  - 每行代表一个 blob / replica
  - 当前代码没有真实 `buffer_address_` / `transport_endpoint_` 数据源，因此第一阶段只冻结为 **MemCache 映射格式**：
    ```json
    {"size":100,"rank":0,"medium":"HBM","valid":true}
    ```
  - 也就是说：
    - 第一阶段对齐的是 **调用方式 + 行式文本输出形态**
    - 不承诺 Mooncake `buffer_descriptor` 的真实字段语义
  - 字段映射必须固定为：
    - `size <- mmc_data_info.size`
    - `rank <- mmc_data_info.ranks[i]`
    - `medium <- mmc_data_info.types[i]` 经过 `MediaType -> string` 转换
    - `valid <- mmc_data_info.valid`
  - 第一阶段明确**不输出**以下 Mooncake 字段：
    - `buffer_address_`
    - `protocol_`
    - `transport_endpoint_`
- **错误冻结规则**：
  - 缺少 `key`：`400` + `Missing 'key' parameter`
  - `key` 不存在：`404` + `Key not found`
  - 内部查询失败或服务未就绪：`500` + `Internal server error`

#### 8.2.8 `GET /batch_query_keys?keys=...`

- **本项目现状**：当前无 REST，但内部已有 batch query RPC
- **用途**：批量查询多个 key 的副本信息
- **Method**：`GET`
- **Path**：`/batch_query_keys`
- **参数**：`keys`，逗号分隔
- **成功状态码**：`200`
- **Content-Type**：`application/json`
- **第一阶段冻结要求**：
  - 返回结构保留：`success` + `data`
  - 每个 key 的 `values` 项，沿用 `/query_key` 的 **MemCache 映射格式**
  - 第一阶段约束：`key` 本身**不允许包含逗号**
- **错误冻结规则**：
  - 缺少 `keys`：
    ```json
    {
      "success": false,
      "error": "No keys provided. Use ?keys=key1,key2,..."
    }
    ```
  - 若任一 key 本身包含逗号：
    ```json
    {
      "success": false,
      "error": "Keys containing commas are not supported in phase 1"
    }
    ```
  - 底层 batch query 调用失败：
    ```json
    {
      "success": false,
      "error": "batch query failed"
    }
    ```
- **成功示例**：
  ```json
  {
    "success": true,
    "data": {
      "key1": {
        "ok": true,
        "values": [
          {"size": 100, "rank": 0, "medium": "HBM", "valid": true}
        ]
      },
      "key2": {
        "ok": false,
        "error": "OBJECT_NOT_FOUND"
      }
    }
  }
  ```

#### 8.2.9 `GET /get_all_keys`

- **本项目现状**：已存在，当前基本兼容
- **用途**：列出全部对象 key
- **Method**：`GET`
- **Path**：`/get_all_keys`
- **成功状态码**：`200`
- **Content-Type**：`text/plain`
- **成功输出要求**：每行一个 key

#### 8.2.10 `GET /get_all_segments`

- **本项目现状**：已存在，但当前返回 JSON 数组
- **用途**：列出全部 segment
- **Method**：`GET`
- **Path**：`/get_all_segments`
- **成功状态码**：`200`
- **Content-Type**：`text/plain`
- **第一阶段冻结规则**：
  - 由于当前代码没有 Mooncake 风格的 segment 名称，本项目定义统一 `segment_id`：
    ```text
    rank-<rank>-<medium-lower>
    ```
  - 例如：`rank-0-dram`、`rank-1-hbm`
  - 如果同一 `rank + medium` 在当前架构下只对应一个 allocator，则 `segment_id` 视为稳定标识
  - 输出时每行一个 `segment_id`

#### 8.2.11 `GET /query_segment?segment=...`

- **本项目现状**：当前无 REST，但已有 `capacity/allocatedSize` 数据源
- **用途**：查询某个 segment 的已用容量和总容量
- **Method**：`GET`
- **Path**：`/query_segment`
- **参数**：`segment`，取值使用上节冻结的 `segment_id`
- **成功状态码**：`200`
- **Content-Type**：`text/plain; version=0.0.4`
- **成功示例**：
  ```text
  rank-0-dram
  Used(bytes): 1073741824
  Capacity(bytes) : 4294967296
  ```

#### 8.2.12 `POST /api/v1/drain_jobs`

- **本项目现状**：当前无 REST，且无 drain job 子系统
- **冻结结论**：列入待讨论，不进入本轮初级开发编码

#### 8.2.13 `GET /api/v1/drain_jobs/query?job_id=...`

- **本项目现状**：当前无 REST，且无 drain job 子系统
- **冻结结论**：列入待讨论，不进入本轮初级开发编码

#### 8.2.14 `POST /api/v1/drain_jobs/cancel?job_id=...`

- **本项目现状**：当前无 REST，且无 drain job 子系统
- **冻结结论**：列入待讨论，不进入本轮初级开发编码

#### 8.2.15 `GET /api/v1/segments/status?segment=...`

- **本项目现状**：当前无 REST，但可以判断 segment 是否存在
- **用途**：查询某个 segment 当前状态
- **Method**：`GET`
- **Path**：`/api/v1/segments/status`
- **参数**：`segment`
- **成功状态码**：`200`
- **Content-Type**：`application/json`
- **第一阶段冻结规则**：
  - 本期只支持：
    - `OK`
    - `UNDEFINED`
  - JSON 响应结构固定为：
    - `success`
    - `segment`
    - `status`
    - `status_name`
    - `error_code`
    - `error_message`
  - 状态值固定为：
    - `UNDEFINED = 0`
    - `OK = 1`
  - 已存在的 `segment_id` 返回 `OK`
  - 不存在的 `segment_id` 返回 `UNDEFINED`
  - `DRAINING` / `DRAINED` / `UNMOUNTING` 预留给后续 drain 能力
  - 已存在 `segment_id` 的成功示例：
    ```json
    {
      "success": true,
      "segment": "rank-0-dram",
      "status": 1,
      "status_name": "OK",
      "error_code": 0,
      "error_message": ""
    }
    ```
  - 不存在 `segment_id` 的成功示例：
    ```json
    {
      "success": true,
      "segment": "rank-99-dram",
      "status": 0,
      "status_name": "UNDEFINED",
      "error_code": 0,
      "error_message": ""
    }
    ```

---

## 9. 第二阶段：统计口径定义

本节是第二阶段所有接口的公共统计口径，先冻结口径，再允许编码。

### 9.1 公共字段口径

1. `timestamp`
   - 类型：`int64`
   - 含义：Unix epoch 毫秒时间戳
   - 取值时点：接口响应生成时刻

2. `window_seconds`
   - 类型：`int`
   - 默认值：`60`
   - 含义：以当前请求时刻为结束点的滑动窗口长度

3. 比例类字段
   - 取值范围：`[0, 1]`
   - JSON 中使用数值类型，不使用百分号字符串

4. 单位
   - 容量：`bytes`
   - 延迟：`us`
   - 带宽：`bytes_per_sec`

### 9.2 Block 定义

第二阶段 `block_usage` 的 block 不是 Mooncake 概念，而是按 MemCache 当前 allocator 对齐规则定义。

冻结规则：

- `block_size_bytes = 4096`
- 依据：当前 `MmcBlobAllocator::AllocSizeAlignUp()` 采用 4KB 对齐

计算规则：

- `total_blocks = floor(total_bytes / 4096)`
- `used_blocks = floor(used_bytes / 4096)`
- `free_blocks = total_blocks - used_blocks`
- `usage_ratio = used_blocks / total_blocks`，当 `total_blocks=0` 时取 `0`

### 9.3 Pool / Segment 标识规则

为了让第二阶段容量类接口与第一阶段 segment 类接口口径一致，冻结：

> **`pool_name` 与 `segment_id` 使用同一规则：`rank-<rank>-<medium-lower>`**

例如：

- `rank-0-dram`
- `rank-1-hbm`

### 9.4 百分位口径

`p50` / `p95` / `p99` 统一采用：

- 在窗口内收集样本
- 使用 nearest-rank 方式计算
- 无样本时返回 `0`

### 9.5 碎片率口径

- `allocated_bytes`：窗口时刻所有活动对象的**对齐后**分配字节总和
- `payload_bytes`：窗口时刻所有活动对象的**原始请求字节**总和
- `fragmentation_bytes = max(allocated_bytes - payload_bytes, 0)`
- `fragmentation_ratio = fragmentation_bytes / allocated_bytes`，若 `allocated_bytes=0`，则取 `0`

### 9.6 前缀共享命中率口径

- `total_requests`：窗口内参与前缀共享判定的请求数
- `prefix_hits`：窗口内命中前缀共享的请求数
- `hit_rate = prefix_hits / total_requests`，若 `total_requests=0`，则取 `0`

### 9.7 带宽口径

- `swap_in_bytes_per_sec = window 内 swap_in 总字节数 / window_seconds`
- `swap_out_bytes_per_sec = window 内 swap_out 总字节数 / window_seconds`
- `peak_bytes_per_sec = window 内按 1 秒桶统计的最大带宽值`

---

## 10. 第二阶段：数据来源表

| 接口 | 数据来源 | 当前现状 | 本轮结论 |
|---|---|---|---|
| `/api/v1/capacity/block_usage` | `MmcGlobalAllocator::GetUsedInfo()` + allocator 4KB 对齐规则 | 当前可获得 total/used bytes | 可开发 |
| `/api/v1/capacity/pool_remaining` | `GetAllSegmentInfo()` / `GetFreeSpace()` | 当前可获得 per segment capacity / allocatedSize | 可开发 |
| `/api/v1/capacity/summary` | 聚合前两者 | 当前可开发 | 可开发 |
| `/api/v1/efficiency/prefix_sharing` | 需要上游 LMCache / vLLM 命中事件或本项目新增前缀命中埋点 | 当前无代码来源 | 待讨论 |
| `/api/v1/efficiency/internal_fragmentation` | allocator `allocatedSize_` + 活动对象 `payload_bytes` 总和 | 当前只有 `allocatedSize_`，缺 `payload_bytes` 总量 | 需新增统计 |
| `/api/v1/efficiency/summary` | 聚合前缀共享 + 碎片率 | 依赖上两项 | 依赖前置冻结 |
| `/api/v1/analysis/alloc_free_latency` | 需要在 `MmcBlobAllocator::Alloc/Release` 或等价路径新增统计 | 当前无专用指标，仅有零散 ptracer | 需新增埋点 |
| `/api/v1/analysis/swap_bandwidth` | 需要在 BM copy / UBS IO / tier 迁移路径统计字节数与方向 | 当前无明确数据源 | 待讨论 |
| `/api/v1/analysis/transfer_latency` | 可部分参考现有 ptracer：meta/local/UBS 路径 | 当前有 ptracer，但无统一 transfer 聚合 | 需新增聚合规则 |
| `/api/v1/analysis/summary` | 聚合上述分析项 | 依赖前述指标 | 依赖前置冻结 |
| `/api/v1/observability/summary` | 聚合容量/效能/分析三类摘要 | 依赖各 summary 接口 | 最后开发 |

---

## 11. 第二阶段：必须新增的本项目接口

### 11.1 容量侧接口

#### 11.1.1 `GET /api/v1/capacity/block_usage`

- **数据来源**：`MmcGlobalAllocator::GetUsedInfo()`
- **字段**：
  - `timestamp`
  - `block_size_bytes`（固定 `4096`）
  - `gpu.total_blocks`
  - `gpu.used_blocks`
  - `gpu.free_blocks`
  - `gpu.usage_ratio`
  - `cpu.total_blocks`
  - `cpu.used_blocks`
  - `cpu.free_blocks`
  - `cpu.usage_ratio`
- **映射规则**：
  - `gpu` 对应 `HBM`
  - `cpu` 对应 `DRAM`

#### 11.1.2 `GET /api/v1/capacity/pool_remaining`

- **数据来源**：`GetAllSegmentInfo()`
- **字段**：
  - `timestamp`
  - `pools[]`
  - `pools[].pool_name`
  - `pools[].medium`
  - `pools[].total_bytes`
  - `pools[].used_bytes`
  - `pools[].remaining_bytes`
  - `pools[].remaining_ratio`
- **冻结规则**：`pool_name = segment_id = rank-<rank>-<medium-lower>`

#### 11.1.3 `GET /api/v1/capacity/summary`

- **用途**：聚合输出 block 使用情况和 pool 剩余容量
- **字段要求**：至少包含 `timestamp`、`block_usage`、`pool_remaining`

### 11.2 效能侧接口

#### 11.2.1 `GET /api/v1/efficiency/prefix_sharing`

- **当前状态**：当前代码无数据源
- **字段**：
  - `timestamp`
  - `window_seconds`
  - `total_requests`
  - `prefix_hits`
  - `hit_rate`
- **开发前置**：必须先确定数据从 vLLM / LMCache 侧注入，还是由本项目自行埋点

#### 11.2.2 `GET /api/v1/efficiency/internal_fragmentation`

- **当前状态**：当前只掌握 `allocatedSize_`，还缺 `payload_bytes` 总和
- **字段**：
  - `timestamp`
  - `window_seconds`
  - `allocated_bytes`
  - `payload_bytes`
  - `fragmentation_bytes`
  - `fragmentation_ratio`

#### 11.2.3 `GET /api/v1/efficiency/summary`

- **用途**：聚合输出前缀共享命中率与内部碎片率

### 11.3 分析侧接口

#### 11.3.1 `GET /api/v1/analysis/alloc_free_latency`

- **当前状态**：当前无 dedicated alloc/free latency 指标
- **字段**：
  - `timestamp`
  - `window_seconds`
  - `allocate.avg_us`
  - `allocate.p50_us`
  - `allocate.p95_us`
  - `allocate.p99_us`
  - `allocate.max_us`
  - `free.avg_us`
  - `free.p50_us`
  - `free.p95_us`
  - `free.p99_us`
  - `free.max_us`

#### 11.3.2 `GET /api/v1/analysis/swap_bandwidth`

- **当前状态**：当前无明确数据源
- **字段**：
  - `timestamp`
  - `window_seconds`
  - `swap_in_bytes_per_sec`
  - `swap_out_bytes_per_sec`
  - `peak_bytes_per_sec`

#### 11.3.3 `GET /api/v1/analysis/transfer_latency`

- **当前状态**：可参考现有 `/metrics/ptracer`，但需新增统一聚合
- **字段**：
  - `timestamp`
  - `window_seconds`
  - `avg_us`
  - `p50_us`
  - `p95_us`
  - `p99_us`
  - `max_us`

#### 11.3.4 `GET /api/v1/analysis/summary`

- **用途**：聚合输出 alloc/free、swap、transfer 三类分析摘要

### 11.4 统一管理与观测接口

#### `GET /api/v1/observability/summary`

- **用途**：统一输出容量、效能、分析三类摘要
- **字段**：
  - `timestamp`
  - `capacity`
  - `efficiency`
  - `analysis`
- **开发顺序**：必须最后实现，不能先做

---

## 12. 第二阶段：统一错误响应规范与降级策略

### 12.1 统一错误响应规范

第二阶段新增接口，以及第一阶段中本项目自定义扩展失败场景，统一采用：

```json
{
  "success": false,
  "error_code": 1000,
  "error_message": "human readable error message",
  "timestamp": 1710000000000
}
```

HTTP 状态码建议：

- `400`：参数错误
- `404`：资源不存在
- `409`：状态冲突
- `501`：能力未接入 / 未实现
- `500`：内部错误

说明：

- 第一阶段 Mooncake 兼容接口，仍优先遵循其目标接口的原始输出口径
- 第二阶段新增接口，统一用本节规范

### 12.2 降级策略

1. **无 HBM / 无 GPU**
   - `gpu.* = 0`
   - 不报错

2. **无 DRAM / 无 CPU pool**
   - `cpu.* = 0`
   - 不报错

3. **窗口内无样本**
   - 保持同一响应结构
   - 数值字段填 `0`

4. **底层能力已接入但当前无数据**
   - 返回 `200`
   - 数值字段填 `0`

5. **底层能力尚未接入**
   - 返回统一错误响应
   - HTTP 状态码使用 `501`

---

## 13. `@doc/memcache_restful_api.md` 必须写清楚的内容

正式开发前，`@doc/memcache_restful_api.md` 至少要为每个接口写清楚以下内容：

1. 所属接口组（Metadata HTTP / Master Admin HTTP / 本项目新增接口）
2. 是否属于 A / B / C 类
3. 本项目现状
4. 方法
5. 路径
6. 参数
7. 请求体
8. 成功状态码
9. 失败状态码
10. `Content-Type`
11. 成功输出示例
12. 失败输出示例
13. 调用命令示例
14. 验证步骤
15. 数据来源（第二阶段必填）
16. 统计口径（第二阶段必填）
17. 降级策略
18. 与 Mooncake 的偏离点（如有）

---

## 14. 开发步骤

### 14.1 步骤 1：先改文档

先按本文档完成：

- `@doc/memcache_restful_api.md`
- 现状差异表
- 第一阶段能力映射/差距清单
- 第二阶段数据来源表
- 待讨论点

### 14.2 步骤 2：评审并冻结

评审时必须确认：

1. 单端口方案和 `/health` JSON 方案是否已写清楚
2. A/B/C 分类是否清楚
3. A 类接口改造范围是否清楚
4. B 类接口的底层能力是否真实存在
5. C 类接口是否已明确列入待讨论
6. 第二阶段数据来源是否冻结
7. 验收启动方式是否明确为 `mmc_meta_service`

### 14.3 步骤 3：先做第一阶段 A 类接口

建议顺序：

1. `/health`
2. `/metrics/summary`
3. `/metrics`
4. `/get_all_keys`
5. `/get_all_segments`
6. `/query_key`

### 14.4 步骤 4：再做第一阶段 B 类接口

建议顺序：

1. `/metadata` GET/PUT/DELETE
2. `/role`
3. `/ha_status`
4. `/leader`
5. `/query_segment`
6. `/api/v1/segments/status`
7. `/batch_query_keys`

### 14.5 步骤 5：第二阶段只在数据来源冻结后开始

第二阶段开发顺序固定为：

1. 容量侧明细接口
2. 容量侧 summary
3. 效能侧明细接口
4. 效能侧 summary
5. 分析侧明细接口
6. 分析侧 summary
7. `/api/v1/observability/summary`

---

## 15. 验证方法

### 15.1 验证前提

1. 已构建出 `mmc_meta_service`
2. 已准备配置文件，并设置环境变量：
   ```bash
   export MMC_META_CONFIG_PATH=/path/to/mmc-meta.conf
   ```
3. 配置文件中的 `ock.mmc.meta_service.metrics_url` 指向待验证端口
4. 使用 `mmc_meta_service` 直接启动服务：
   ```bash
   mmc_meta_service
   ```

补充说明：

- 若 `BUILD_PYTHON=ON` 且 `PYTHON_LIBRARY` 缺失，`mmc_meta_service` 目标可能不会生成，必须先解决构建问题
- 不允许用 `mmcs_meta_service_start()` 代替上述服务启动路径

### 15.2 验证顺序

1. 先验证统一 `/health`
2. 再验证第一阶段 A 类接口
3. 再验证第一阶段 B 类接口
4. C 类接口只记录为待讨论，不参与本轮通过判定
5. 第一阶段通过后，再验证第二阶段新增接口

### 15.3 第一阶段验证项

每个接口至少检查：

1. 方法是否正确
2. 路径是否正确
3. 参数是否正确
4. 状态码是否正确
5. `Content-Type` 是否正确
6. 成功输出形态是否与文档一致
7. 失败输出形态是否与文档一致
8. 是否符合单端口方案
9. 是否与 `@doc/memcache_restful_api.md` 一致

### 15.4 第二阶段验证项

对每个新增接口，逐项检查：

1. 字段是否完整
2. 单位是否清楚
3. 统计口径是否与本文档一致
4. 数据来源是否与本文档一致
5. 无数据和降级行为是否与本文档一致
6. 是否可用于运维、分析和排障

### 15.5 第一阶段通过标准

必须同时满足：

1. A 类接口全部完成
2. B 类接口全部完成
3. `@doc/memcache_restful_api.md` 已同步更新并评审通过
4. 通过 `mmc_meta_service` 启动后可逐项 REST 验收

### 15.6 第二阶段通过标准

必须同时满足：

1. 数据来源表已冻结
2. 统计口径已冻结
3. 文档已更新
4. 接口可按文档验收

---

## 16. 不允许出现的情况

开发过程中，以下情况一律不允许：

1. 明明是单端口方案，却又偷偷新增第二个 HTTP server 而不改文档
2. 同路径同方法接口不兼容，却新增近似接口绕过
3. 不做现状差异表就直接编码
4. C 类接口没有完成评审，就让初级开发直接写实现
5. 第二阶段只写字段名，不写统计口径和数据来源
6. 不启动 `mmc_meta_service` 就宣称 REST 验收通过

---

## 17. 待讨论点

以下问题当前代码中没有足够事实支撑，或虽能做接口壳，但底层语义尚未冻结，因此必须单独讨论，不允许初级开发自行拍板：

1. **`PUT /metadata` 是否要保留 Mooncake 的 `Duplicate rpc_meta key not allowed` 特殊规则**
   - 当前 MemCache config store 是通用 KV，代码里没有 `rpc_meta` 专用冲突语义

2. **`/query_key` 与 `/batch_query_keys` 是否要继续深化到 Mooncake `buffer_descriptor` 级别字段**
   - 当前现有查询链路只有 `size/prot/numBlobs/rank/type`
   - 缺少真实 `buffer_address_`、`protocol_`、`transport_endpoint_`

3. **`/leader` 在 standby 场景下是否必须返回远端 leader 地址**
   - 当前代码只能可靠判断“自己是不是 leader”
   - `view_version` 当前也没有数据源

4. **drain job 三个接口是否纳入本期**
   - 当前代码没有 drain scheduler / job registry / migration lifecycle
   - 若坚持纳入，必须先给出完整子系统设计，不适合初级开发独立完成

5. **`/api/v1/segments/status` 是否需要支持 `DRAINING/DRAINED/UNMOUNTING`**
   - 当前项目没有对应状态机
   - 本文档第一阶段仅冻结 `OK/UNDEFINED`

6. **`/api/v1/efficiency/prefix_sharing` 的数据来源到底来自哪里**
   - 当前仓内没有可直接证明的前缀共享命中统计
   - 需要确认是来自 vLLM / LMCache，还是由本项目新增埋点

7. **`/api/v1/analysis/swap_bandwidth` 的“swap”边界怎么定义**
   - 是只统计 BM copy？
   - 还是同时统计 UBS IO / 跨介质迁移？

8. **`/api/v1/analysis/transfer_latency` 的样本集合怎么定义**
   - 是只统计真实数据搬运
   - 还是把 meta RPC 也纳入 transfer

---

## 18. 执行摘要

本次开发按以下顺序执行：

1. 先按本文档冻结“单端口、接口级兼容、`/health` 返回 JSON”的方案
2. 先写 `@doc/memcache_restful_api.md`
3. 第一阶段先完成 A 类接口，再完成 B 类接口
4. C 类接口只记录待讨论，不允许初级开发越权拍板
5. 第二阶段必须先冻结数据来源和统计口径，再开发接口
6. 测试统一通过 `mmc_meta_service` 启动服务后进行 REST 验收

本文档是当前需求范围内给开发人员和测试人员使用的执行依据。

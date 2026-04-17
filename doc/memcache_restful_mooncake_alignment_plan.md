# MemCache REST 接口对齐 Mooncake 开发计划

## 1. 文档目的

本文用于指导 MemCache REST 接口分阶段对齐 Mooncake 现有管理/观测能力，并在对齐后补充 MemCache 自身的运维、分析与排障能力。

整体原则：

1. **先对齐**：第一阶段先对齐 Mooncake 已有 REST 能力。
2. **再增强**：第二阶段补充 MemCache 自有能力。
3. **再优化展示**：最后统一管理和观测展示效果，方便运维、分析和排障。

本项目部署约束：

- **不采用双端口，只使用一个端口对外提供 REST 服务。**

## 2. 输入依据与边界

### 2.1 输入依据

- 当前 MemCache 接口文档：`doc/memcache_restful_api.md`
- Mooncake 对标依据：`Mooncake_vLLM_LMCache_Store_REST接口源码核对报告.md`
- 当前 HTTP 服务实现：`src/memcache/csrc/meta_service/mmc_http_server.cpp`
- 当前 HTTP 启动流程：`src/memcache/csrc/meta_service/mmc_meta_service_process.cpp`
- 当前配置文档：`doc/memcache_config.md`

### 2.2 对标边界

本计划第一阶段只对齐 Mooncake 报告中**源码可核对**的两类 REST 面：

1. **Metadata HTTP 面**
2. **Master Admin HTTP 面**

以下内容不纳入本次第一阶段对齐范围：

- vLLM / LMCache / Proxy 外部角色启动方式
- Mooncake 其他非主路径接口
- UI 页面或管理平台实现

## 3. 开发前后硬门禁

### 3.1 Gate-0：先文档，后开发

**在开发工程中，必须先完善我们自己的项目 REST 文档，项目文档评审通过后，才开始开发。**

执行要求：

1. 先更新 MemCache 自己的 REST 文档，形成对外契约。
2. 文档中必须明确：
   - 对齐范围
   - 接口路径
   - 请求方法
   - Query / Body 传参方式
   - 状态码
   - Content-Type
   - 成功/失败样例
   - 输出格式
   - 兼容策略与废弃策略
3. 文档评审未通过前，不进入编码阶段。

### 3.2 Gate-1：开发完成后按我方文档验收

**开发完成后，必须用自己项目的 REST 文档来验证功能。**

执行要求：

1. 以评审通过后的 MemCache REST 文档作为唯一验收基准。
2. 逐项验证接口行为、调用方式、状态码、Content-Type 和输出格式。
3. 未在我方 REST 文档中定义清楚或未验证通过的接口，不得宣称交付完成。

## 4. 当前基线

### 4.1 当前 MemCache REST 基线

当前实现位于 `src/memcache/csrc/meta_service/mmc_http_server.cpp`，已提供：

- `GET /health`
- `GET /get_all_keys`
- `GET /query_key?key=...`
- `GET /get_all_segments`
- `GET /metrics`
- `GET /metrics/summary`
- `GET /metrics/ptracer`

当前特点：

1. 当前为**单 HTTP server、单端口**模型。
2. 当前端口配置来源为 `ock.mmc.meta_service.metrics_url`。
3. 当前输出格式为**文本和 JSON 混合**，但与 Mooncake 仍存在明显差异。

### 4.2 与 Mooncake 的关键差异

主要差异包括：

1. **服务面模型不同**
   - 当前：单服务面、单端口
   - Mooncake：Metadata HTTP 与 Admin HTTP 两套服务面，职责和端口分离
   - 本项目规划：保持**单端口统一入口**，在同一服务内完成兼容接口编排

2. **接口覆盖不完整**
   - 缺少 `/metadata`、`/role`、`/ha_status`、`/leader`、`/batch_query_keys`、`/query_segment`、drain job、segment status 等接口

3. **输出格式不一致**
   - `/query_key`：当前返回完整 JSON；Mooncake 为 `text/plain`，每行一个 JSON
   - `/get_all_segments`：当前返回 JSON 数组；Mooncake 为纯文本列表，并另有 `/query_segment`
   - `/metrics/summary`：当前为多行摘要；Mooncake 为单行摘要
   - `/health`：Mooncake Metadata 面与 Admin 面输出风格不同，当前未区分

4. **配置模型不足**
   - 当前配置适合单端口模型，但需要补充单端口下的接口编排、兼容策略和冲突接口说明

## 5. 对标清单（Phase 1 范围）

### 5.1 对标规则

Phase 1 对标时，不仅要对齐接口名称，还必须逐项对齐以下内容：

- 监听面（Metadata / Admin）
- 访问入口与单端口下的路由编排方式
- HTTP Method
- Path
- Query / Body 传参方式
- Content-Type
- HTTP 状态码
- 成功/失败输出格式
- curl 调用方式

### 5.2 Metadata HTTP 对标清单

| 类别 | Mooncake 接口 | Mooncake 方式/输出要求 | 当前状态 | Phase 1 动作 |
|---|---|---|---|---|
| Metadata | `GET /metadata?key=...` | `application/json`，返回原始 value | 缺失 | 新增兼容接口 |
| Metadata | `PUT /metadata?key=...` | 原始 body 写入，纯文本结果 | 缺失 | 新增兼容接口 |
| Metadata | `DELETE /metadata?key=...` | 纯文本结果 | 缺失 | 新增兼容接口 |
| Metadata | `GET /health` | 纯文本 `OK` | 部分存在 | 在 Metadata 面按 Mooncake 兼容 |

### 5.3 Admin HTTP 对标清单

| 类别 | Mooncake 接口 | Mooncake 方式/输出要求 | 当前状态 | Phase 1 动作 |
|---|---|---|---|---|
| Admin | `GET /metrics` | Prometheus 文本格式 | 已有 | 保持路径，补齐指标与语义对齐 |
| Admin | `GET /metrics/summary` | 单行摘要文本 | 部分存在 | 输出格式改为 Mooncake 兼容 |
| Admin | `GET /health` | JSON 健康状态 | 部分存在 | 在 Admin 面新增 Mooncake 兼容输出 |
| Admin | `GET /role` | 纯文本角色 | 缺失 | 新增 |
| Admin | `GET /ha_status` | 纯文本 HA 状态 | 缺失 | 新增 |
| Admin | `GET /leader` | JSON，`present` + 可选 leader 字段 | 缺失 | 新增 |
| Admin | `GET /query_key?key=...` | `text/plain`，每行一个 JSON | 部分存在 | 新接口按 Mooncake 兼容输出 |
| Admin | `GET /batch_query_keys?keys=...` | JSON | 缺失 | 新增 |
| Admin | `GET /get_all_keys` | 纯文本，每行一个 key | 已有 | 校准行为和异常输出 |
| Admin | `GET /get_all_segments` | 纯文本，每行一个 segment | 部分存在 | 改为 Mooncake 兼容输出 |
| Admin | `GET /query_segment?segment=...` | 纯文本 segment 容量详情 | 缺失 | 新增 |
| Admin | `POST /api/v1/drain_jobs` | JSON 请求/JSON 响应 | 缺失 | 新增 |
| Admin | `GET /api/v1/drain_jobs/query?job_id=...` | JSON | 缺失 | 新增 |
| Admin | `POST /api/v1/drain_jobs/cancel?job_id=...` | JSON | 缺失 | 新增 |
| Admin | `GET /api/v1/segments/status?segment=...` | JSON | 缺失 | 新增 |

### 5.4 对标输出要求说明

以下接口必须按 Mooncake 输出风格严格对齐，不能仅做到“字段类似”：

- `/health`
- `/metrics/summary`
- `/query_key`
- `/get_all_segments`
- `/metadata`

这些接口在验收时必须采用 **curl + 原始输出比对**，而不是只校验“接口可访问”。

## 6. 总体架构方案

### 6.1 推荐方案

推荐采用：**单端口统一入口设计，内部按路由分层组织兼容能力与扩展能力，共享数据源与核心服务逻辑**。

即：

1. **Mooncake 兼容接口集合**：在同一端口下对齐 Mooncake 现有接口行为
2. **MemCache 扩展接口集合**：在同一端口下承载第二阶段增强能力
3. **统一入口、分层治理**：部署上单端口，接口语义上区分兼容类与扩展类

### 6.2 实施原则

1. **进程不拆、端口不拆，接口集合逻辑分层**
   - 仍由 metaservice 进程承载
   - 通过路由分组区分 Mooncake 兼容接口与 MemCache 扩展接口

2. **兼容面与增强面分离**
   - Mooncake 兼容接口严格冻结
   - MemCache 自有增强能力放到独立扩展接口命名空间

3. **不在兼容接口中偷偷扩字段/改格式**
   - 兼容面只解决“对齐”
   - 扩展面解决“增强”

4. **单端口下先处理冲突接口**
   - 对 Mooncake 双服务面中“同路径但输出不同”的接口，必须在文档阶段先给出裁决方案
   - 典型冲突接口为 `/health`
   - 冲突接口的最终路径、语义和兼容策略，以 Gate-0 评审通过的我方文档为准

### 6.3 建议的配置演进

当前仅有：

- `ock.mmc.meta_service.metrics_url`

建议在文档评审阶段明确新的配置模型，至少要能表达：

- 单端口 REST 地址
- Mooncake 兼容接口集合的路由规划
- MemCache 扩展接口集合的路由规划
- 原有接口兼容/迁移策略

配置是否沿用旧 key、是否增加新 key、是否保留兼容映射，以评审通过后的项目文档为准。

## 7. 兼容与迁移策略

### 7.1 不建议的做法

不建议在现有接口上直接静默改输出格式，因为这会破坏现有脚本和调用方。

### 7.2 建议策略

1. 在**同一端口**内重新规划 Mooncake 兼容接口与 MemCache 扩展接口的路由布局。
2. 现有接口保留为**过渡兼容接口**，但不再继续扩展能力。
3. 在项目文档中给出“旧接口 -> 新接口”的迁移映射表。
4. 对旧接口增加废弃标记和迁移说明。
5. 对冲突接口单独给出裁决方案，避免同路径多语义造成歧义。
6. 观察若干版本后，再评估是否下线旧接口。

### 7.3 兼容期重点保护对象

以下接口因为输出格式与 Mooncake 存在明显冲突，必须重点保护兼容迁移：

- `/query_key`
- `/get_all_segments`
- `/metrics/summary`
- `/health`

## 8. 分阶段实施计划

### 8.1 M0：形成对标基线与差距矩阵

目标：先形成完整对标清单，明确范围和优先级。

输出物：

1. Mooncake 对标 checklist
2. Gap matrix（已对齐 / 待实现 / 不支持 / 延后）
3. 兼容策略说明
4. 文档改造清单

验收标准：

1. 每个接口都必须标注：路径、方法、参数、返回格式、状态码、当前状态、改造动作。
2. 对标项必须覆盖**调用方式和输出格式**，不能只列接口名。

### 8.2 Gate-0：先完成我方 REST 文档并评审通过

目标：把“开发计划”落实为“项目契约文档”。

需要完成：

1. 更新 `doc/memcache_restful_api.md`
2. 视配置变更情况更新 `doc/memcache_config.md`
3. 明确 Mooncake 兼容面、MemCache 扩展面、旧接口兼容面三者边界
4. 明确验收样例与 golden 输出

验收标准：

1. 评审通过后才进入编码。
2. 文档中必须包含成功/失败样例和 curl 示例。

### 8.3 Phase 1：对齐 Mooncake 已有 REST 能力

目标：先补齐 Mooncake 已有内容，并保证访问方式和输出格式对齐；在单端口约束下完成统一路由编排。

实施项：

#### A. 服务面与启动流程改造

- 保持单 HTTP server、单端口模型
- 梳理当前 `mmc_meta_service_process.cpp` 的单 HTTP server 启动模型
- 设计单端口下兼容接口与扩展接口的路由编排规则
- 明确冲突接口的处理策略和默认行为

#### B. 路由与输出适配

- 在 HTTP 层补齐缺失接口
- 对现有接口中与 Mooncake 不一致的部分做兼容化改造
- 严格校准 Content-Type、状态码和 body 形态

#### C. 数据提供层补齐

- 为 `/metadata` 补齐对应读/写/删能力
- 为 `/role`、`/ha_status`、`/leader` 暴露 HA/角色状态
- 为 `/query_segment`、`/segments/status` 暴露 segment 状态信息
- 评估并补齐 drain job 所需的状态、生命周期和查询能力

#### D. 测试与文档同步

- 启动 meta 服务后，按本项目 REST 文档逐项执行接口验证
- 增加 curl/golden 输出验证样例
- 对每个对齐接口补齐文档示例

Phase 1 验收标准：

1. 对标清单中的 Mooncake 范围接口全部有明确结论：已完成 / 明确不支持。
2. 已完成接口均通过 **curl + 原始输出比对**。
3. 状态码、Content-Type、Body 格式与我方评审通过文档一致。
4. 单端口下不存在未裁决的同路径冲突接口。

### 8.4 Phase 2：补齐 MemCache 自有观测能力

目标：在不破坏 Mooncake 兼容面的前提下，补充 MemCache 自身容量、效能和分析能力。

#### A. 容量侧能力

需要补齐：

1. GPU Block 占用率
2. CPU Block 占用率
3. 池化剩余容量追踪

建议输出：

- Prometheus gauge/counter 指标
- 面向管理/排障的聚合查询接口

#### B. 效能侧能力

需要补齐：

1. 前缀共享命中率
2. 内部碎片率统计

要求：

1. 先明确指标公式、分母、单位、采样窗口
2. 再进入编码实现

#### C. 分析侧能力

需要补齐：

1. Allocate 耗时
2. Free 耗时
3. Swap 带宽占用
4. 传输延迟打点

建议输出：

- Prometheus histogram / summary / gauge
- ptracer 扩展项
- 面向排障的结构化查询接口

#### D. 扩展接口建议

建议将 MemCache 自有增强能力放在独立命名空间，例如：

- `/api/v1/observability/capacity`
- `/api/v1/observability/efficiency`
- `/api/v1/observability/analysis`
- `/api/v1/observability/summary`

最终路径以 Gate-0 评审通过的项目文档为准。

Phase 2 验收标准：

1. 每个新增指标都有明确定义、单位、采样口径和示例输出。
2. `/metrics` 中可被 Prometheus 正常采集。
3. 扩展接口输出与我方文档完全一致。

### 8.5 Phase 3：统一展示与可用性优化

目标：在兼容和增强都完成后，统一运维与排障视图。

优化方向：

1. 为管理平台/脚本提供聚合摘要接口
2. 统一容量、效能、分析三类摘要视图
3. 优化文本摘要和结构化 JSON 摘要的分工
4. 优化错误信息、可读性和可定位性

说明：

- 统一展示不等于打破 Mooncake 兼容接口边界
- 协议层仍需保持兼容面与扩展面分离

## 9. 代码改造建议清单

以下文件/模块预计需要重点评估或改造：

### 9.1 HTTP 服务与启动流程

- `src/memcache/csrc/meta_service/mmc_http_server.cpp`
- `src/memcache/csrc/meta_service/mmc_http_server.h`
- `src/memcache/csrc/meta_service/mmc_meta_service_process.cpp`

### 9.2 指标与统计

- `src/memcache/csrc/meta_service/mmc_meta_metric_manager.h`
- `src/memcache/csrc/meta_service/mmc_meta_metric_manager.cpp`
- `src/memcache/csrc/meta_service/mmc_meta_manager.cpp`

### 9.3 容量/分配器信息来源

- `src/memcache/csrc/meta_service/mmc_blob_allocator.h`
- `src/memcache/csrc/meta_service/mmc_global_allocator.h`

### 9.4 配置面与对外配置文档

- `src/memcache/csrc/config/mmc_config_const.h`
- `src/memcache/csrc/config/mmc_configuration.h`
- `src/memcache/csrc/mmc.cpp`
- `src/memcache/csrc/python_wrapper/pymmc.cpp`
- `doc/memcache_config.md`

### 9.5 可能涉及的打点/链路分析模块

需要在详细设计阶段继续核实是否涉及以下模块：

- `src/memcache/csrc/meta_service/mmc_meta_net_server.cpp`
- `src/memcache/csrc/meta_service/mmc_meta_mgr_proxy.*`
- `src/memcache/csrc/meta_service/mmc_bm_proxy.*`
- `src/memcache/csrc/local_service/*`
- `src/memcache/csrc/*store*`

## 10. 测试与验证计划

### 10.1 验证原则

1. 验证必须以**评审通过后的 MemCache REST 文档**为准。
2. 验证方法为：**启动 meta 服务后，按照本项目 REST 文档逐项验证**。
3. 不只验证接口“可访问”，还要验证：
   - 路径
   - 方法
   - 参数
   - Content-Type
   - 状态码
   - 原始输出格式

### 10.2 建议验证分层

#### A. 接口逐项验证

- 按 REST 文档中的接口清单逐项验证
- 覆盖参数校验
- 覆盖状态码分支
- 覆盖关键输出格式

#### B. 启动后联调验证

- 启动 meta 服务
- 基于 curl 的接口逐项验证
- 基于 golden 输出的精确比对
- 按兼容接口集合与扩展接口集合分别验证

#### C. 指标验证

- `/metrics` Prometheus 抓取验证
- 新增指标的数值口径校验
- `/metrics/summary` 与扩展摘要接口的内容校验

#### D. 回归验证

- 旧接口兼容期验证
- 关键运维脚本兼容性验证

### 10.3 仓内验证入口

验证执行方式：

1. 启动 meta 服务。
2. 按评审通过后的 `doc/memcache_restful_api.md` 执行 curl 验证。
3. 对关键接口执行原始输出比对。
4. 对指标类接口执行抓取与口径校验。

开发完成后的验收结论，以“启动 meta 服务后的文档逐项验证结果”为准。

## 11. 里程碑与交付物

| 里程碑 | 交付物 | 验收重点 |
|---|---|---|
| M0 | 对标清单 + Gap matrix | 范围是否完整，是否覆盖调用方式和输出格式 |
| Gate-0 | 评审通过的 MemCache REST 文档 | 文档是否足以指导开发和验收 |
| M1 | Mooncake 兼容面实现 | 接口是否严格兼容 Mooncake 风格 |
| M2 | 旧接口迁移方案 | 是否可平滑迁移，不破坏现网脚本 |
| M3 | MemCache 增强观测接口与指标 | 指标口径是否清晰，输出是否稳定 |
| Gate-1 | 基于我方文档的验收报告 | 是否逐项按文档验证通过 |

## 12. 主要风险与控制措施

| 风险 | 影响 | 控制措施 |
|---|---|---|
| 单端口直接改老接口格式 | 破坏现有调用方 | 保留迁移期，先文档定义路由重编排和兼容策略 |
| 只对齐接口名、不对齐输出 | 对标结论失真 | 验收采用 curl + 原始输出比对 |
| 单端口下同路径多语义冲突 | `/health` 等接口无法同时完全复刻 Mooncake 双面行为 | 在 Gate-0 先冻结冲突接口裁决方案，再开发 |
| 增强指标口径不统一 | 指标不可信 | 先定义公式和口径，再开发 |
| Mooncake 兼容面被增强需求污染 | 兼容回退 | 兼容面与扩展面分离 |
| 文档滞后于实现 | 验收无基准 | 执行 Gate-0 / Gate-1，严格文档驱动 |
| drain job / HA 状态数据来源不足 | 实现复杂度上升 | 在详细设计阶段先核实现有数据源与内部状态机 |

## 13. 结论

本项目的 REST 接口改造应采用以下顺序推进：

1. **先形成对标清单和 Gap matrix**
2. **先完善并评审通过 MemCache 自己的 REST 文档**
3. **第一阶段先把 Mooncake 已有 REST 能力对齐到位，且对齐调用方式和输出格式**
4. **第二阶段补齐 MemCache 自有容量、效能、分析能力**
5. **最后再统一展示与运维体验**

其中最关键的执行纪律是：

> **必须先完善我方项目文档并评审通过，才开始开发；开发完成后，必须用我方项目的 REST 文档来验证功能。**

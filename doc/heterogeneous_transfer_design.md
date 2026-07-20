# MemCache HCCS + RoCE 异构传输适配设计

**关联 Issue：** [Ascend/memcache#31](https://gitcode.com/Ascend/memcache/issues/31)

---

## 1. 概述

### 1.1 背景

Atlas 800I A3 四节点组网包含两个 HCCS 超节点：两个 P 节点组成一个超节点，两个 D 节点组成另一个
超节点。超节点内通过 HCCS 直连，P、D 超节点之间通过 RoCE 参数面交换 KV Cache 数据。目标数据路径为：

- 同一超节点内使用 `DEVICE_SDMA`，复用 HCCS 的低时延、高带宽能力；
- 不同超节点之间使用 `DEVICE_RDMA`，通过 RoCE 跨超节点传输；
- MemCache 对业务继续提供统一的 KV、GVA 和 put/get/batch 接口，不让业务逐次指定传输协议。

MemFabric 当前代码已经以 `tag` 表达拓扑域、以 `tagOpInfo` 表达拓扑域间协议，并在
`smem_bm_copy`/`smem_bm_copy_batch` 内按源、目的 rank 选路。MemCache 的职责是把部署拓扑可靠地转换为
`smem_bm_create2` 参数，并保证配置映射、长度约束、依赖、可观测性和端到端测试完整；tag 和 route 的
语法及操作类型由 MemFabric 统一校验。

### 1.2 当前代码现状

本文按当前代码实现梳理适配边界：

| 模块 | 当前现状 | 适配结论 |
| --- | --- | --- |
| MemCache BM 创建 | 已调用 `smem_bm_create2`，并透传 `tag`、`tagOpInfo` | 创建接口与拓扑参数填充已完成 |
| MemCache C/C++ 配置链路 | 配置键、内外部结构、通用长度校验和逐层透传均已接通 | 可通过配置文件或 C/C++ `local_config` 使用 |
| MemCache Python 配置 | `LocalConfig` 尚未暴露 `tag`、`tag_op_info` | 这两个 Python 参数本阶段暂不更新，后续同步补齐 |
| MemFabric BM option | 已定义 `tag[32]`、`tagOpInfo[256]` | MemCache 按底层长度约束传参 |
| MemFabric copy 路由 | 已按源、目的 rank 的 tag 关系选择 operator | MemCache 继续复用现有 copy API，不在热路径重复选路 |

当前代码已完成 MemCache 配置文件、C/C++ 配置结构和 BM 创建链路。Python 入口待补的两个参数为
`tag` 与 `tag_op_info`；其中 `tag_op_info` 映射到底层 C/C++ 字段 `tagOpInfo`，将在后续 Python 绑定更新时
一并补充 API 文档和测试，不能把当前 Python 接口描述为已经支持异构拓扑配置。

### 1.3 核心调研结论

1. **MemCache 已经调用 `smem_bm_create2`。**
   `MmcBmProxy::InternalCreateBm` 已填充容量、`dataOpType`、56 位 GVA 和 flags，并通过动态加载层调用
   `smem_bm_create2`；本次不需要替换创建接口。
2. **拓扑字段清空的阻断点已经解除。**
   `src/memcache/csrc/local_service/mmc_bm_proxy.cpp` 按既有 option 填充方式把 `tag`、`tagOpInfo`
   复制到 `smem_bm_create_option_t`；空配置仍保持原单协议行为。
3. **现有数据通路可以保持不变。**
   单次 put/get、G2G 搬迁和批量接口最终都进入 `smem_bm_copy` 或 `smem_bm_copy_batch`。协议应由
   MemFabric 根据 GVA 对应的 rank 和 tag 选择，MemCache 不应新增逐次选路逻辑。
4. **需要新增两个配置量，而不是新增一个组合协议值。**
   `protocol=device_sdma` 表达同一 tag 的默认协议；当前 rank 的 tag 和跨 tag 的
   `DEVICE_RDMA` 路由分别通过新配置传入。把两种协议压成一个新枚举会丢失拓扑关系。
5. **Python 配置入口尚未同步。**
   当前 `pymmc.cpp` 暴露的 `LocalConfig` 没有 `tag`、`tag_op_info`；本阶段先完成 C/C++ 与内部配置链路，
   两个 Python 参数后续更新。
6. **目标验收场景是 HBM 的 `DEVICE_SDMA + DEVICE_RDMA`，代码不把 route 限死为 RDMA。**
   MemCache 原样透传 route；MemFabric 当前还支持 `DEVICE_URMA`、`DEVICE_UBOE` 等操作类型。具体硬件与
   依赖是否可用由部署环境和 MemFabric 决定。

### 1.4 目标与非目标

#### 目标

1. 在 MemCache 配置中表达当前 LocalService 所属超节点和全局 tag 路由。
2. 将配置无损传递到 `smem_bm_create_option_t.tag` 和 `tagOpInfo`。
3. 同一超节点的 KV 数据传输自动使用 SDMA，不同超节点自动使用 Device RDMA。
4. 保持现有 C/C++/Python KV API、GVA 管理、元数据和 copy 接口不变。
5. 空拓扑配置时保持现有纯 SDMA、纯 Device RDMA 和 Host 协议行为。
6. 配置入口拒绝超长字符串，MemFabric 在 BM 创建阶段校验 tag、route 语法和操作类型。
7. 提供依赖门禁、单元测试、四节点系统测试、性能和故障验收方案。

#### 非目标

1. 不在 MemCache 中实现 SDMA/RDMA operator、QP、MR、memory key 或 HBM import/map。
2. 不按每个 KV、每次 copy 或实时负载动态选择协议。
3. 不自动探测物理 HCCS/RoCE 拓扑，也不根据 rank 编号猜测超节点。
4. 不设计 RDMA 失败后自动降级到 Host、TCP 或其他协议。
5. P0 不承诺 DRAM 的异构映射、SSD 直达、GPU/NPU 混用或其他硬件型号。
6. 不支持运行中在线修改 tag 或路由；拓扑变化通过停止、销毁、重新创建和 join 生效。

---

## 2. 场景与需求

### 2.1 P0 拓扑模型

以下 rank 仅用于说明；实际一个节点可以运行多个 LocalService/rank，所有 rank 必须按其物理所在超节点
设置 tag，不能按业务角色或 rank 奇偶号推断。

| 逻辑域 | 节点/角色示例 | rank 示例 | tag | 同域协议 |
| --- | --- | --- | --- | --- |
| 超节点 0 | node0、node1，两个 P 实例 | rank0、rank1 | `SUPER_NODE_0` | `DEVICE_SDMA` |
| 超节点 1 | node2、node3，一个双节点 D 实例 | rank2、rank3 | `SUPER_NODE_1` | `DEVICE_SDMA` |

所有 rank 使用同一条跨域路由：

```text
SUPER_NODE_0:DEVICE_RDMA:SUPER_NODE_1
```

MemFabric 当前将 tag 对按无向关系查询，因此只配置一条即可覆盖两个方向。P0 禁止为同一个无向 tag 对
同时配置多个协议，避免实际选择受底层固定优先级影响。

### 2.2 路径矩阵

| 源与目的 | MemCache 路径 | copy 类型示例 | 预期协议 |
| --- | --- | --- | --- |
| 同一 rank | 本地 put/get | L2G、G2L、H2G、G2H | `DEVICE_SDMA` |
| 同一超节点不同 rank | 远端 put/get、迁移 | L2G、G2L、G2G | `DEVICE_SDMA` |
| 不同超节点 | P-D KV 交换、迁移 | L2G、G2L、G2G | `DEVICE_RDMA` |
| 混合 batch | 同一批包含同域和跨域地址 | batch copy | 按 rank 对分别选路 |

HBM 本地缓冲区和远端 GVA 的具体 copy 类型由现有 MemCache 逻辑决定。异构适配只改变底层 operator，
不改变 copy 的方向语义。跨域 G2G 只有在发起 copy 的 LocalService 是源 rank 或目的 rank 时才受 P0 支持；
Device RDMA 不支持由第三个 rank 代搬两个远端 GVA。

### 2.3 功能要求

| 编号 | 要求 | 优先级 |
| --- | --- | --- |
| MC-FR-1 | 配置当前 rank 的拓扑 tag | P0 |
| MC-FR-2 | 配置所有 rank 一致的 tag 间路由 | P0 |
| MC-FR-3 | 将 tag 与路由原样、带终止符地传给 `smem_bm_create2` | P0 |
| MC-FR-4 | 同 tag 由 `protocol=device_sdma` 生成默认 SDMA 路由 | P0 |
| MC-FR-5 | 不同 tag 由 `tagOpInfo` 选择 Device RDMA | P0 |
| MC-FR-6 | 单次、异步、G2G 和 batch 数据路径不新增业务选路 | P0 |
| MC-FR-7 | 配置入口拒绝超长字符串；非法 tag、route 和不支持的操作类型在 BM 创建阶段失败 | P0 |
| MC-FR-8 | 空拓扑配置完全兼容现有单协议行为 | P0 |
| MC-FR-9 | 日志可确认配置摘要、rank-tag 和实际 operator | P0 |
| MC-FR-10 | 后续扩展更多 tag 和协议时不修改 KV API | P1 |
| MC-FR-11 | 外部 NPU buffer 注册、copy 发起端和 batch 方向满足 Device RDMA 契约 | P0 |

### 2.4 性能与可靠性要求

- 不能在 MemCache 增加 Host staging copy，也不能拆成两个 BM 或两个 GVA 空间。
- Device RDMA 的 OneCopy 验收以本地 NPU buffer 已通过 `mmcc_register_buffer`/对应 Python API 注册为前提；
  参考 MemFabric 对未注册本地 buffer 可能使用 Host swap staging，不能把所有调用无条件描述为 OneCopy。
- 正常 copy 热路径不解析配置字符串，不访问 MetaService 或配置存储。
- 配置解析和长度校验只发生在启动阶段；MemFabric 在 BM 创建阶段解析 tag 路由。
- batch 中的同域任务不能因为存在一个跨域任务而全部退化为 Device RDMA。
- 同一个非 `AUTO` batch 内的本地介质和 copy 方向必须一致；底层目前依据首个元素确定方向。
- 初始化任一步失败必须沿用现有回滚路径销毁 BM、反初始化 BM/SMEM 并清理动态库。
- 配置或路由错误不得延迟到第一笔线上 KV 请求才暴露。
- P0 性能应分别对齐纯 SDMA 的域内基线和纯 Device RDMA 的域间基线；正式阈值由目标硬件基线确定。

---

## 3. MemCache 现状分析

### 3.1 配置链路

当前配置数据流如下：

```mermaid
flowchart LR
    FILE["mmc-local.conf"] --> CFG["Configuration"]
    API["C/C++ local_config"] --> CFG
    CFG --> INTERNAL["mmc_local_service_config_t"]
    INTERNAL --> LS["MmcLocalServiceDefault"]
    LS --> CREATE["mmc_bm_create_config_t"]
    CREATE --> PROXY["MmcBmProxy"]
    PROXY --> OPT["smem_bm_create_option_t"]
```

关键现状：

- `mmc_config_const.h` 已注册 `ock.mmc.local_service.tag` 和 `tag_op_info` 两个可选配置键；
- `Configuration::Setup` 和 `GetLocalServiceConfig` 已完成映射，`LoadDefault` 复用 `VStrLength` 做长度校验；
- `local_config`、`mmc_local_service_config_t`、`mmc_bm_create_config_t` 已增加 tag 和 route 成员；
- `MmcLocalServiceDefault::Start` 与其他字段一致，不增加 tag 专属校验，只在 `InitBm` 中继续透传；
- `MmcBmProxy::InternalCreateBm` 已把两个字段复制到 `smem_bm_create_option_t`，不重复实现 MemFabric 校验；
- Python `LocalConfig` 当前也没有 `tag`、`tag_op_info` 两个属性，后续更新 Python 绑定时再接入该链路；
- 配置文件和 `local_config` 经 `Configuration` 进入内部结构时受长度校验；直接 Local Service 入口使用公开
  定长数组，并在 BM 创建时由 MemFabric 校验内容。

### 3.2 BM 初始化链路

当前主要调用顺序为：

1. `mmc_setup`/配置文件加载并执行本地校验；
2. `mmc_init` 启动 LocalService；
3. `MmcLocalServiceDefault::InitBm` 生成 init/create 配置；
4. `MmcBmProxy::InitBm` 加载 SMEM 动态库，执行 `smem_init` 和 `smem_bm_init`；
5. `MmcBmProxy::InternalCreateBm` 调用 `smem_bm_create2`；
6. 调用 `smem_bm_join`，获取本 rank 的 HBM/DRAM GVA 和容量；
7. LocalService 向 MetaService 注册 rank、GVA、容量和介质。

该顺序说明 tag 必须在第 5 步前准备完成。MetaService 注册发生在 BM join 之后，不能依赖现有
`BmRegisterRequest` 在 join 前校验全局路由一致性。

### 3.3 数据通路

| MemCache 功能 | 当前实现 | 异构适配 |
| --- | --- | --- |
| 单次 put/get | `MmcBmProxy::Put/Get` -> `SmemBmCopy` | 不改 |
| 异步 put/get | `AsyncPut/AsyncGet` -> `SmemBmCopy` | 不改 |
| 批量 put/get | `BatchPut/BatchGet` -> `SmemBmCopyBatch` | 不改 |
| 数据批量搬迁 | `BatchDataPut/BatchDataGet` -> `SmemBmCopyBatch` | 不改 |
| HBM/DRAM G2G 搬迁 | `CopyBlob` -> `MmcBmProxy::Copy` -> `SmemBmCopy` | 不改 |
| SSD 搬迁 | UBS IO + GVA/VA 转换 | P0 不纳入异构承诺 |

因此，MemCache 不应读取 GVA 后自行计算源、目的 rank，也不应在 batch 前自行拆成 SDMA/RDMA 两批。
这些操作会重复 MemFabric 的地址解析与资源状态，并可能与底层路由不一致。

现有 `MmcBmProxy::RegisterBuffer`/`UnRegisterBuffer` 已经封装 `smem_bm_register_user_mem` 和 unregister。
异构适配无需新增注册接口，但 C/C++ 文档必须先明确：外部 NPU buffer 参与跨域 Device RDMA 且要求
OneCopy 时，调用方要在 copy 前注册、生命周期结束后注销。Python 接口更新时再同步相同约束和示例。

### 3.4 MemFabric 接口与能力现状

MemCache 在 `src/memcache/csrc/under_api/mf_smem/` 保存动态加载声明和 SMEM 结构定义。当前代码已经具备：

- `smem_bm_create2` 动态符号加载；
- `smem_bm_create_option_t.tag[32]` 和 `tagOpInfo[256]`；
- `DEVICE_SDMA` 和 `DEVICE_RDMA` 枚举映射；
- 捕获最近一次 create2 option 的 UT mock；
- MemFabric 对 rank-tag、tag 间路由、operator 聚合以及单次/batch copy 选路的实现。

SMEM 的公开 `SMEMB_DATA_OP_*` 与 HYBM 内部位值并不相同，MemCache 必须继续通过公开枚举和现有转换层
传参，不能在配置、元数据或日志协议中持久化 HYBM 内部位值。

启用异构模式前，必须围绕当前代码验证以下能力：

- tag 路由聚合后同时创建 SDMA 和 Device RDMA operator；
- 混合模式保留同域 HBM import/map；
- Device RDMA 只为需要的跨域 peer 准备连接和 memory key；
- 单次与 batch copy 都按 rank 对选路；
- join/leave、故障清理和纯单协议回归正常。

当前 MemFabric 代码中的关键行为是：只有“存在 Device 传输且完全没有 SDMA”时才关闭 HBM shared；
混合 `SDMA + DEVICE_RDMA` 必须保留 shared，再按 peer 的 SDMA 可达性决定 import/map。该行为需要作为
能力门禁持续回归；否则同 tag 路由即使选中了 SDMA，也可能因映射缺失触发 SMMU page error。

---

## 4. 适配方案

### 4.1 总体方案

```mermaid
flowchart TB
    DEPLOY["部署：每 rank 的 tag<br/>全局一致 tag_op_info"] --> VALIDATE["MemCache 通用长度校验与映射"]
    VALIDATE --> CONFIG["mmc_local_service_config_t"]
    CONFIG --> BMCONF["mmc_bm_create_config_t"]
    BMCONF --> CREATE2["smem_bm_create2"]
    CREATE2 --> MFVALIDATE["MemFabric tag/route 语义校验"]
    MFVALIDATE --> ROUTE["MemFabric rank-tag 路由"]
    ROUTE --> SDMA["同 tag：DEVICE_SDMA / HCCS"]
    ROUTE --> RDMA["跨 tag：DEVICE_RDMA / RoCE"]
    KV["现有 put/get/G2G/batch"] --> COPY["统一 GVA + copy API"]
    COPY --> ROUTE
```

设计原则：

1. `protocol` 在异构模式下解释为**同 tag 默认协议**，P0 固定 `device_sdma`；
2. 当前 rank 的物理拓扑域由 `tag` 表达；
3. 跨域路由由所有 rank 完全一致的 `tag_op_info` 表达；
4. MemCache 只在创建 BM 时传配置，copy 热路径保持不变；
5. 空 tag 和空 route 继续使用现有单协议模式。

### 4.2 配置模型

新增两个可选配置项：

| 配置项 | 类型 | 默认值 | 长度/格式 | P0 语义 |
| --- | --- | --- | --- | --- |
| `ock.mmc.local_service.tag` | string | 空 | 1～30 个 `[A-Za-z0-9_]` | 当前 LocalService 所属超节点 |
| `ock.mmc.local_service.tag_op_info` | string | 空 | 最多 255 字节；逗号分隔 `tag:OP_TYPE:tag` | tag 间 Device RDMA 路由 |

配置键已经位于 `ock.mmc.local_service` 命名空间，直接使用 `tag`、`tag_op_info` 即可明确其作用域；不再
增加额外的 `topology` 层。这样配置文件、C/C++ 结构、MemFabric option 和后续 Python 属性可以保持近似
同名映射，减少无意义的字段重命名。

既有配置：

| 配置项 | 异构模式取值 | 说明 |
| --- | --- | --- |
| `ock.mmc.local_service.protocol` | `device_sdma` | 同 tag 默认协议，不填写组合字符串 |
| `ock.mmc.local_service.hbm.size` | 大于 0 | P0 使用 HBM 池 |
| `ock.mmc.local_service.dram.size` | `0` | P0 不承诺 DRAM 混合路径 |
| `ock.mmc.local_service.max.hbm.size` | 所有 rank 一致 | GVA rank 步长 |
| `ock.mmc.local_service.world_size` | 所有 rank 一致 | BM rank 上限/规模配置 |

不新增组合协议值，也不把 `dataOpType` 手工设置成 SDMA/RDMA 位或。
MemFabric 会把同 tag 的 `dataOpType` 与显式跨 tag 路由聚合为所需 operator 集合。

### 4.3 配置状态与兼容语义

| tag | tag_op_info | 行为 |
| --- | --- | --- |
| 空 | 空 | 兼容现有单协议模式 |
| 非空 | 空 | 合法；显式单拓扑域，使用 `protocol` |
| 非空 | 非空 | MemCache 原样透传；MemFabric 解析 route 并建立 tag 间 operator |
| 空 | 非空 | MemCache 不做组合拦截；该配置不表达本 rank 所属域，不建议在异构部署中使用 |

配置文件示例（假设一节点一 rank，仅用于说明）：

```properties
ock.mmc.local_service.world_size = 4
ock.mmc.local_service.protocol = device_sdma
ock.mmc.local_service.dram.size = 0
ock.mmc.local_service.hbm.size = 16GB
ock.mmc.local_service.max.hbm.size = 16GB

# node0、node1
ock.mmc.local_service.tag = SUPER_NODE_0

# 每个 rank 完全相同
ock.mmc.local_service.tag_op_info = SUPER_NODE_0:DEVICE_RDMA:SUPER_NODE_1
```

node2、node3 只把 `tag` 改为 `SUPER_NODE_1`；路由字符串必须保持相同。

### 4.4 校验归属

当前代码按字段原有分层处理，不在 MemCache 新增一套 tag 专属语义校验：

1. `ClientConfig::LoadDefault()` 使用 `VStrLength` 检查配置入口的 `tag <= 30`、
   `tag_op_info <= 255`；这与 TLS 路径等字符串字段复用同一套配置校验器。
2. `protocol` 继续由原有 `VStrEnum` 校验；内存大小继续由原有解析、对齐和容量关系逻辑校验，二者不因
   `tag_op_info` 是否为空而改变规则。
3. `MmcLocalServiceDefault::Start()` 不调用 `ValidateLocalServiceConfig()`，也不单独调用 tag 校验；这与
   该直接入口处理其他配置字段的方式一致。
4. `MmcBmProxy` 只做结构转换和透传。tag 字符集、route 三段格式以及操作类型白名单由 MemFabric 的
   `HybmEntityTagInfo::TagInfoInit()` 统一校验。

MemFabric 当前的具体规则是：非空 tag 长度为 1～30 且仅含字母、数字、下划线；每个 route 项按
`tag:OP_TYPE:tag` 解析；操作类型包含 `DEVICE_SDMA`、`DEVICE_RDMA`、`DEVICE_URMA`、`DEVICE_UBOE`、
`HOST_RDMA`、`HOST_TCP`、`HOST_URMA`、`HOST_SHM`、`DEVICE_MTE` 和 `AIV_SDMA`。MemCache 不再额外禁止
同 tag route、重复 tag 对，也不要求当前 rank 的 tag 必须出现在 route 中。

配置文件或 `local_config` 中的超长值会在 `ValidateConf()` 阶段失败；内容非法则在
`smem_bm_create2` 初始化 tag manager 时失败，并经 BM 创建失败返回到 MemCache。这样不会把错误延迟到
第一笔 copy，同时避免两套 route 规则随 MemFabric 演进而漂移。

直接调用 `mmcs_local_service_start()` 不经过 `VStrLength`。调用方与其他字符数组字段一样，必须保证
`tag`、`tagOpInfo` 在各自定长数组内以 `\0` 终止；MemCache 不为这条入口新增 tag 专属读取函数。

目标 HCCS + RoCE 部署仍建议通过同一 ConfigMap/配置模板向所有 rank 下发一致的 route，只单独注入本地
tag，并使用 `protocol=device_sdma`、HBM 大于 0、DRAM 为 0。这里是目标场景的部署约束，不是 MemCache
针对 `tag_op_info` 强制执行的组合校验。

tag 不是物理可达性的替代品。MemFabric 是否执行 SDMA import/map 仍按实际 server、superPod 和 device
拓扑判断；同 tag 的 rank 必须真实 HCCS/SDMA 可达，否则路由会选中 SDMA，但所需映射并不存在。编排系统
必须让 tag 边界与物理 HCCS/superPod 边界严格一致。

同一个 tag 对配置多个 operator 时，实际候选聚合和选择顺序由 MemFabric 决定。目标场景每个 tag 对只配置
一个 `DEVICE_RDMA` operator，便于单次与 batch 行为验收；MemCache 不对其他合法组合做额外拦截。

### 4.5 数据结构与字段传递

建议字段映射如下：

| 层次 | tag 字段 | route 字段 |
| --- | --- | --- |
| 配置文件 | `tag` | `tag_op_info` |
| 公共 `local_config` | `tag[32]` | `tag_op_info[256]` |
| 内部 `mmc_local_service_config_t` | `tag[32]` | `tagOpInfo[256]` |
| `mmc_bm_create_config_t` | `std::string tag` | `std::string tagOpInfo` |
| MemFabric | `option.tag` | `option.tagOpInfo` |

传递路径：

```text
Configuration::GetLocalServiceConfig
  -> MmcLocalServiceDefault::InitBm
  -> MmcBmProxy::InternalCreateBm
  -> smem_bm_create2
```

`InternalCreateBm` 沿用同文件 `hcomUrl` 的有界复制方式，`option{}` 提供末尾终止符。配置路径已经受长度
校验，直接 LocalService 路径来自同尺寸的公开定长数组；Proxy 不再增加第二套长度或语义校验。日志不得
输出 TLS 私钥、密码或其他凭据。

#### 公共结构体 ABI 注意事项

直接扩大现有 `local_config` 会改变 C 结构体大小；旧二进制调用方若不重新编译，库读取新增尾部字段可能越界。
落地时必须二选一并在发布说明中明确：

1. 当前发布要求头文件与动态库配套升级，字段只追加在结构体末尾并要求调用方重新编译；或
2. 若项目承诺跨版本二进制兼容，引入带 `struct_size` 的版本化配置结构/新 setup API，旧 `mmc_setup`
   始终映射为空拓扑配置。

当前 Python `LocalConfig` 尚未增加 `tag`、`tag_op_info` 两个参数；后者对应底层 `tagOpInfo`。本阶段以
配置文件和 C/C++ 配置链路为准，不把 Python 入口列入已具备能力。后续更新 Python 绑定时，再补充两个属性、
默认值、长度校验、字符串化、wheel 打包、API 文档和测试；配置文件路径模式不受该更新影响。

### 4.6 BM 创建

目标逻辑示意：

```cpp
smem_bm_create_option_t option{};
option.maxDramSize = createConfig.localMaxDRAMSize;
option.maxHbmSize = createConfig.localMaxHBMSize;
option.localDRAMSize = createConfig.localDRAMSize;
option.localHBMSize = createConfig.localHBMSize;
option.dataOpType = MmcSmemBmHelper::TransSmemBmDataOpType(createConfig.dataOpType);
option.enable56BitsGva = /* 保持现有 32 TB 判断 */;
option.flags = createConfig.flags;
std::copy_n(createConfig.tag.c_str(),
            std::min(sizeof(option.tag) - 1, createConfig.tag.size()), option.tag);
std::copy_n(createConfig.tagOpInfo.c_str(),
            std::min(sizeof(option.tagOpInfo) - 1, createConfig.tagOpInfo.size()), option.tagOpInfo);

handle_ = MFSmemApi::SmemBmCreate2(createConfig.id, &option);
```

配置路径先通过 `VStrLength`；直接服务入口的源字段本身是同容量定长数组。复制方式与本文件现有
`hcomUrl` 一致，由目标容量限定复制长度，`option{}` 零初始化保证终止符。创建、join 失败继续复用现有
destroy/uninit 回滚顺序。

### 4.7 初始化与选路时序

```mermaid
sequenceDiagram
    participant D as Deployment
    participant C as MemCache Config
    participant L as LocalService
    participant B as MmcBmProxy
    participant M as MemFabric
    participant K as KV Data Path

    D->>C: 注入本 rank tag + 全局 route
    C->>C: 通用长度、protocol、容量校验与映射
    C->>L: mmc_local_service_config_t
    L->>B: init config + create config
    B->>M: smem_bm_init
    B->>M: smem_bm_create2(dataOpType=SDMA, tag, tagOpInfo)
    M->>M: 校验 tag、route 语法和 operator
    B->>M: smem_bm_join
    M-->>B: rankId、GVA、容量
    K->>B: put/get/G2G/batch
    B->>M: smem_bm_copy 或 smem_bm_copy_batch
    alt 源和目的同 tag
        M->>M: DEVICE_SDMA / HCCS
    else 源和目的不同 tag
        M->>M: DEVICE_RDMA / RoCE
    end
    M-->>K: 保持既有返回码和同步语义
```

### 4.8 MemFabric 能力与运行时依赖要求

MemCache 开启异构模式前，实际使用的 MemFabric 运行时必须满足以下能力：

1. 能解析 rank 的 `tag` 和全局 `tagOpInfo`，并聚合创建 SDMA、Device RDMA operator；
2. 混合模式保留 HBM shared，并按真实 SDMA 可达 peer 完成 import/map；
3. Device RDMA 只为跨 tag 的必要 peer 准备连接、memory key 和注册内存资源；
4. 单次与 batch copy 都按源、目的 rank 对选择协议；
5. create/join/leave/destroy、异常回滚和纯单协议模式保持正常；
6. MemCache 本地 `smem_bm_def.h` 与运行时导出 ABI 的结构体大小、字段顺序和枚举值一致。

当前 `src/memcache/python/setup.py` 允许 `memfabric_hybrid>=1.1.0`，该约束本身不能证明运行时具备上述
异构能力。正式交付时应设置经过验证的最低版本和兼容范围，并让启动日志输出可识别的版本/能力信息。
run 包和 wheel 两种交付方式都要确认最终加载的 `libmf_smem.so` 与构建、验收环境一致，不能只检查源码或
包管理器声明。

### 4.9 可观测性

当前 `local_config_to_string()` 已输出 `tag` 和 `tag_op_info`，MemFabric 在 tag manager 初始化和实际选路时
输出自身日志。若后续补充 MemCache 结构化启动日志，建议包含：

- BM id、rank id、world size、device id；
- 本 rank tag；
- route 的摘要或长度（不在 MemCache 重新解析 route）；
- 同域默认协议；
- HBM/DRAM 本地容量与最大步长；
- 是否启用 56 位 GVA。

实际 operator 选择由 MemFabric Debug 日志确认。默认 Info 级别不要为每次 KV copy 打印完整地址和 route，
避免高频日志影响性能。错误日志应包含源/目的 rank、operator、长度和错误码等可定位信息，但不输出敏感凭据。

### 4.10 copy、内存注册与生命周期契约

1. 外部 `aclrtMalloc` 等方式获得的本地 NPU buffer 在参与 Device RDMA 前调用现有 register API；
2. 注册区间必须覆盖完整 copy 范围，且 copy 未完成前不得 unregister 或释放；
3. 未注册 buffer 是否允许 staging 由验收后的 MemFabric 配置决定，不能作为 OneCopy 性能路径；
4. G2G 的发起 LocalService 必须是源 rank 或目的 rank，禁止第三 rank remote-to-remote；
5. 非 `AUTO` batch 内保持相同本地介质和 copy 方向，不能混合 HBM/DRAM 方向后依赖首元素推导；
6. 目标 rank 完成 join、rank-tag 和内存信息导入后才可访问其 GVA；
7. 拓扑改变或 rank leave/rejoin 时暂停相关 copy，资源重建完成后再恢复；
8. Device RDMA transport 初始化或建链失败会导致混合 BM create/join 失败，不会自动保留 SDMA-only 运行。

### 4.11 环境与部署前置条件

- Atlas 800I A3 四节点按目标方案组成两个 HCCS 超节点，跨域 RoCE 参数面可达；
- 各节点使用经验证且一致的 OS/kernel、driver、firmware、CANN、MemFabric 和 MemCache 版本；
- 正确设置 Ascend 运行环境，并能加载匹配的 `libmf_smem.so` 及所需 HCOM/HCCL、RA、TSD 等设备库；
- config store 和 `hcomUrl` 控制面可达，Device RDMA 设备网络、device 绑定和网卡配置正确；
- 所有 rank 使用同一 BM id、world size、max size、route 和 56 位 GVA 决策；
- K8s 验证环境中的 privileged/全设备挂载不能直接作为生产模板，生产部署按 rank/device 分配最小权限，
  并用节点/超节点标签生成本地 tag；
- TLS、证书、私钥、运行用户、配置文件权限和端口范围继续遵循 `doc/SECURITYNOTE.md`。

---

## 5. 代码与文档影响范围

### 5.1 P0 必改

| 文件/模块 | 变更 |
| --- | --- |
| `src/memcache/csrc/config/mmc_config_const.h` | 新增 tag、route 配置键和默认值 |
| `src/memcache/csrc/config/mmc_configuration.h/.cpp` | 注册、加载、通用长度校验和映射新配置 |
| `src/memcache/include/mmc_def.h` | 内部 LocalService 配置增加字段和长度常量 |
| `src/memcache/include/mmc.h` | 公共 `local_config` 追加 `tag`、`tag_op_info` |
| `src/memcache/csrc/mmc.cpp` | 默认值、字符串化与程序化 setup 映射 |
| `src/memcache/csrc/local_service/mmc_local_service_default.cpp` | 将字段传入 BM create config |
| `src/memcache/csrc/local_service/mmc_bm_proxy.h/.cpp` | create config 增加字段并填充 create2 option |
| `config/mmc-local.conf` | 增加注释、语法和 A3 示例 |
| `test/ut/testcase/memcache/csrc/config/` | 配置映射和长度测试 |
| `test/ut/testcase/memcache/csrc/common/test_local_config_utils.cpp` | 默认值和字符串化测试 |
| `test/ut/testcase/memcache/csrc/local_service/test_local_handler.cpp` | 复用现有 mock，断言 create2 收到准确 tag 和 route |
| `test/ut/testcase/memcache/csrc/meta_service/mock_smem_bm.cpp` | 复用现有 create2 option 捕获能力 |
| `doc/memcache_config.md` | 配置语义、约束、示例和排错 |
| `doc/memcache_c_api.md`、`doc/memcache_c++_api.md` | C/C++ 字段、ABI 和示例 |
| `doc/install_run.md`、`doc/install_whl.md` | MemFabric 能力要求、运行时版本和 A3 环境前置条件 |

### 5.2 P0 代码调用链与改造细节

当前代码从配置到 MemFabric 的实际调用路径为：

```text
mmc_setup(local_config) / mmc_init(config file)
  -> Configuration::Setup / LoadFromFile
  -> ClientConfig::GetLocalServiceConfig
  -> ClientConfig::ValidateLocalServiceConfig
  -> g_localServiceConfig (mmc_local_service_config_t)
  -> mmcs_local_service_start
  -> MmcLocalServiceDefault::Start
  -> MmcLocalServiceDefault::InitBm
  -> mmc_bm_create_config_t
  -> MmcBmProxy::InitBm
  -> MmcBmProxy::InternalCreateBm
  -> smem_bm_create_option_t
  -> MFSmemApi::SmemBmCreate2
  -> smem_bm_create2
```

改造只发生在这条配置与创建链路上；现有 copy 热路径继续把 GVA 和 copy 类型交给 MemFabric。

#### 5.2.1 长度常量和配置键

在 `src/memcache/include/mmc_def.h` 统一定义调用方可见的定长数组和有效长度：

```cpp
#define MMC_TAG_SIZE             32
#define MMC_TAG_MAX_LEN          30
#define MMC_TAG_OP_INFO_SIZE     256
#define MMC_TAG_OP_INFO_MAX_LEN  (MMC_TAG_OP_INFO_SIZE - 1)
```

`tag` 的数组容量虽然是 32，但 MemFabric 语法只允许 1～30 个字符，因此不能简单使用
`sizeof(tag) - 1` 作为语义上限。

在 `src/memcache/csrc/config/mmc_config_const.h` 增加两个空默认值配置：

```cpp
constexpr auto OKC_MMC_LOCAL_SERVICE_TAG =
    std::make_pair("ock.mmc.local_service.tag", "");
constexpr auto OKC_MMC_LOCAL_SERVICE_TAG_OP_INFO =
    std::make_pair("ock.mmc.local_service.tag_op_info", "");
```

在 `ClientConfig::LoadDefault()` 中注册为可选字符串：

```cpp
AddStrConf(OKC_MMC_LOCAL_SERVICE_TAG,
           VStrLength::Create(OKC_MMC_LOCAL_SERVICE_TAG.first, MMC_TAG_MAX_LEN), 0);
AddStrConf(OKC_MMC_LOCAL_SERVICE_TAG_OP_INFO,
           VStrLength::Create(OKC_MMC_LOCAL_SERVICE_TAG_OP_INFO.first, MMC_TAG_OP_INFO_MAX_LEN), 0);
```

`VStrLength` 只负责在字符串进入定长数组前拒绝超长输入；字符集、route 语法和操作类型由 MemFabric
统一校验。`ValidateLocalServiceConfig()` 继续只处理原有 protocol、容量、对齐和 TLS 等规则。

#### 5.2.2 三层配置结构

当前已在 `src/memcache/include/mmc.h` 的 `local_config` 末尾追加：

```cpp
char tag[MMC_TAG_SIZE];
char tag_op_info[MMC_TAG_OP_INFO_SIZE];
```

字段应追加在结构体末尾，避免改变已有成员偏移；结构体总大小仍会变化，调用方必须使用配套头文件重新编译。
若必须支持旧二进制，应新增带 `struct_size` 的版本化结构或新 setup API，不能直接让旧调用方访问新增尾部字段。

在 `src/memcache/include/mmc_def.h` 的 `mmc_local_service_config_t` 末尾已追加内部字段：

```cpp
char tag[MMC_TAG_SIZE];
char tagOpInfo[MMC_TAG_OP_INFO_SIZE];
```

在 `src/memcache/csrc/local_service/mmc_bm_proxy.h` 的 `mmc_bm_create_config_t` 已增加：

```cpp
std::string tag;
std::string tagOpInfo;
```

于是字段只发生一次命名风格转换：公共 C/Python 风格使用 `tag_op_info`，内部 C++ 和 MemFabric ABI 使用
`tagOpInfo`。

#### 5.2.3 程序化配置和配置文件汇合

`Configuration::Setup(const local_config *)` 沿用现有字符数组配置的处理方式，直接映射三个字段：

```cpp
res &= SetWithTypeAutoConvert(ConfConstant::OKC_MMC_LOCAL_SERVICE_PROTOCOL.first, config->protocol);
res &= SetWithTypeAutoConvert(ConfConstant::OKC_MMC_LOCAL_SERVICE_TAG.first, config->tag);
res &= SetWithTypeAutoConvert(ConfConstant::OKC_MMC_LOCAL_SERVICE_TAG_OP_INFO.first, config->tag_op_info);
```

在 `ClientConfig::GetLocalServiceConfig()` 中增加：

```cpp
SafeCopy(GetString(ConfConstant::OKC_MMC_LOCAL_SERVICE_TAG),
         config.tag, sizeof(config.tag));
SafeCopy(GetString(ConfConstant::OKC_MMC_LOCAL_SERVICE_TAG_OP_INFO),
         config.tagOpInfo, sizeof(config.tagOpInfo));
```

这样程序化 `local_config` 和 `mmc-local.conf` 都先进入 `Configuration`，再生成同一个
`mmc_local_service_config_t`，后续逻辑不需要区分配置来源。

`create_default_local_config()` 使用 `local_config cfg{}`，新增字符数组天然为空，不需要再单独调用 `SafeCopy`
写入空字符串。`local_config_to_string()` 输出 `tag`、`tag_op_info`，便于排障和默认值 UT：

```cpp
oss << "  tag: " << config.tag << "\n";
oss << "  tag_op_info: " << config.tag_op_info << "\n";
```

#### 5.2.4 校验层次

这两个新字段沿用现有分层：MemCache 配置层约束可写入定长结构的长度，MemFabric 负责理解字段语义。
MemCache 没有新增 `IsValidTag()`、`ValidateTagRoute()` 或 `ValidateTagConfig()`，也没有在
`MmcLocalServiceDefault::Start()` 中为这两个字段增加专属逻辑。

MemCache 的新增校验代码仅是 5.2.1 中的两个 `VStrLength`。MemFabric 的实际语义入口为：

```cpp
Result HybmEntityTagInfo::TagInfoInit(hybm_options option)
{
    auto ret = AddRankTag(option.rankId, option.tag);
    if (ret != BM_OK) {
        return ret;
    }
    return AddTagOpInfo(option.tagOpInfo);
}
```

`AddRankTag()` 调用 `NetValidator::IsValidTag()`；`AddTagOpInfo()` 拆分 route 后调用
`NetValidator::ParseTagOpInfo()` 和操作类型白名单。这样 URMA、UBOE 等底层已支持的 operator 不需要在
MemCache 再同步一份枚举。非法内容会使 `smem_bm_create2` 失败，Proxy 沿用现有创建失败路径返回错误。

#### 5.2.5 LocalService 到 BM create config

在 `MmcLocalServiceDefault::InitBm()` 构造 `mmc_bm_create_config_t` 时增加：

```cpp
mmc_bm_create_config_t createConfig = {
    .id = options_.createId,
    .memberSize = options_.worldSize,
    .dataOpType = options_.dataOpType,
    .tag = options_.tag,
    .tagOpInfo = options_.tagOpInfo,
    .localDRAMSize = options_.localDRAMSize,
    .localMaxDRAMSize = options_.localMaxDRAMSize,
    .localHBMSize = options_.localHBMSize,
    .localMaxHBMSize = options_.localMaxHBMSize,
    .flags = createFlags,
};
```

结构体声明和 designated initializer 的字段顺序必须一致。

#### 5.2.6 `smem_bm_create2` 参数填充

`MmcBmProxy::InternalCreateBm()` 使用 `smem_bm_create_option_t option{}` 保留零初始化。原先清空字段的逻辑：

```cpp
option.tag[0] = '\0';
option.tagOpInfo[0] = '\0';
```

当前沿用文件已有的 `<algorithm>` 和 `hcomUrl` 的有界复制模式：

```cpp
std::copy_n(createConfig.tag.c_str(),
            std::min(sizeof(option.tag) - 1, createConfig.tag.size()), option.tag);
std::copy_n(createConfig.tagOpInfo.c_str(),
            std::min(sizeof(option.tagOpInfo) - 1, createConfig.tagOpInfo.size()), option.tagOpInfo);
handle_ = MFSmemApi::SmemBmCreate2(createConfig.id, &option);
```

这里不新增 `mmc_functions.h` 依赖、tag 专属 `static_assert` 或 Proxy 二次长度校验/错误分支。`std::min` 只是
与文件中其他定长数组一致的内存安全复制。高层配置路径已经由 `VStrLength` 保证业务长度，直接服务入口来自
与目标 option 同容量的公开数组。动态加载声明、`SmemBmCreate2` 包装和 create/join 失败回滚顺序不需要修改。

#### 5.2.7 copy 热路径保持不变

以下现有函数继续调用统一的 MemFabric copy API，不增加 tag 判断：

- `MmcBmProxy::Put/Get/AsyncPut/AsyncGet/Copy` -> `SmemBmCopy`；
- `MmcBmProxy::BatchPut/BatchGet/BatchDataPut/BatchDataGet` -> `SmemBmCopyBatch`；
- `MmcLocalServiceDefault::CopyBlob/BatchCopyBlob` 继续复用 BM proxy。

MemFabric 从 GVA 解析源、目的 rank，通过 rank-tag 表查询 tag 对，再选择 SDMA 或 Device RDMA。如果在
MemCache 中再次计算 rank、比较 tag 或拆分协议批次，会重复底层状态并产生不一致。

### 5.3 C/C++ 公共 API 与 ABI

本期同步开放程序化配置，需要修改：

| 文件/模块 | 变更 |
| --- | --- |
| `src/memcache/include/mmc.h` | `local_config` 或版本化配置 API 增加 `tag`、`tag_op_info` |
| `src/memcache/csrc/mmc.cpp` | 默认值、字符串化与 setup 映射 |
| `doc/memcache_c_api.md` | C 配置字段和 ABI/重编译说明 |
| `doc/memcache_c++_api.md` | C++ 配置示例 |

### 5.4 Python 后续更新

当前 Python `LocalConfig` 的 `tag`、`tag_op_info` 两个参数尚未更新。本阶段不把 Python 程序化配置作为
P0 已实现入口；待 C/C++ 字段和 ABI 方案稳定后，再完成以下修改：

| 文件/模块 | 后续变更 |
| --- | --- |
| `src/memcache/csrc/python_wrapper/pymmc.cpp` | 暴露 `tag`、`tag_op_info` 属性并复用相同长度上限 |
| `src/memcache/python/setup.py` | 设置具备异构能力的运行时依赖范围 |
| `doc/memcache_python_api.md` | Python 属性、buffer 注册和示例 |
| Python UT | 覆盖默认空值、长度边界、超长值和配置透传 |

后续 Python setter 写入公共定长数组前必须拒绝超长值，不能先静默截断再交给 `Configuration::Setup()`；
它不解析 tag 字符集、route 结构或 operator。语法和操作类型继续交给 MemFabric，避免 C、C++、Python
各维护一套 route 规则。

### 5.5 明确不改

- `MmcClientDefault` 的 put/get/write_finish 行为；
- MetaService 的 KV 索引、淘汰、租约和副本选择；
- GVA 分配、blob 描述和 rank 字段语义；
- `MmcBmProxy` 的单次/异步/batch copy API；
- REST KV API。

如果实现过程中需要在这些模块增加协议判断，应重新评审边界，确认没有把 MemFabric 的选路职责上移。

### 5.6 P1 工程治理

- MemCache 私有复制了 `smem_bm_def.h`，后续应改为消费锁定依赖的公开头文件或增加编译期
  `sizeof`/offset 静态断言，降低 ABI 漂移风险；
- 逐步把 MemFabric 的全局 include/glob 改为 target 级 include/link；
- 核对 `3rdparty/CMakeLists.txt` 传给 MemFabric 的测试选项：当前使用 `BUILD_TESTS`，依赖实际选项为
  `BUILD_UT`，避免误以为依赖 UT 已启用；
- 增加运行时能力/版本查询接口，不再仅用易冲突的版本字符串判断异构能力；
- 增加 route 选择、连接数、注册内存和 staging 次数指标。

---

## 6. 测试与验收设计

### 6.1 MemCache 单元测试

| 编号 | 测试点 | 预期结果 |
| --- | --- | --- |
| MC-UT-1 | `create_default_local_config()` | `tag`、`tag_op_info` 默认都为空 |
| MC-UT-2 | `local_config_to_string()` | 输出两个新字段，便于排障 |
| MC-UT-3 | 程序化配置写入 tag 和 route | `Configuration` 与 `mmc_local_service_config_t` 中内容一致 |
| MC-UT-4 | 程序化 tag 超过 30 字节 | `ValidateConf()` 报配置错误 |
| MC-UT-5 | Proxy 透传 tag 和 route | create2 option 收到完整字符串和终止符 |
| MC-UT-6 | 空 tag 和 route 的既有初始化用例 | 不新增配置时旧行为不变 |
| MC-UT-7 | create2 或 join 失败 | 资源按现有顺序回滚 |

tag 字符集、route 语法、URMA/UBOE 等操作类型白名单属于 MemFabric，继续由 MemFabric 自身 UT 覆盖；
MemCache 不为下游语义复制一组测试。

现有 local-service 测试目标已经依赖 `mock_mf_smem`，并提供最后一次 `smem_bm_create2` option 的捕获函数。
透传断言直接放在 `test_local_handler.cpp`，无需新增公共 mock 头文件或修改 CMake：

```cpp
TEST_F(TestMmcBmProxy, InitBm_PassesTagConfig)
{
    MockSmemBmResetLastCreate2Option();
    createConfig.tag = "SUPER_NODE_0";
    createConfig.tagOpInfo = "SUPER_NODE_0:DEVICE_RDMA:SUPER_NODE_1";

    ASSERT_EQ(InitBmWithConfig(), MMC_OK);
    const auto *option = MockSmemBmGetLastCreate2Option();
    ASSERT_NE(option, nullptr);
    EXPECT_STREQ(option->tag, "SUPER_NODE_0");
    EXPECT_STREQ(option->tagOpInfo, "SUPER_NODE_0:DEVICE_RDMA:SUPER_NODE_1");
}
```

### 6.2 MemFabric 依赖门禁

在启用异构能力前至少通过：

- tag 语法、rank-tag 增删和无向 tag 对查询 UT；
- `SDMA | DEVICE_RDMA` operator 聚合 UT；
- 同域 SDMA、跨域 Device RDMA 的单次 copy 选择 UT；
- 混合 batch 的按 rank 对选择 UT；
- 混合模式 HBM `shared/import/map` 决策 UT；
- Compose transport 只为 Device RDMA peer 准备资源的 UT；
- create/join/leave/destroy 和失败回滚；
- 纯 SDMA、纯 Device RDMA、Host 协议及 56 位 GVA 回归。

### 6.3 四节点系统测试

在真实 Atlas 800I A3 两超节点环境执行：

1. 超节点 0 内任意两个 rank 双向传输，预期 SDMA；
2. 超节点 1 内任意两个 rank 双向传输，预期 SDMA；
3. 两个超节点间任意 rank 对双向传输，预期 Device RDMA；
4. 覆盖本地 HBM 到远端 GVA、远端 GVA 到本地 HBM、GVA 到 GVA；
5. 覆盖单次、异步和 batch；
6. batch 同时包含同域和跨域地址；
7. 覆盖 1 B、边界值、典型 KV block、1 MB、16 MB、64 MB 等长度；
8. 覆盖多线程并发 put/get、write_finish/batch_write_finish 和迁移；
9. 对本地 NPU buffer 先调用 register API，确认 Device RDMA 为直接路径；另测未注册 buffer 并明确其
   受支持行为与性能，不把 staging 结果计入 OneCopy 基线；
10. 重启单个 LocalService，确认重新 join 后路由和资源恢复；
11. 正常退出后检查 HBM 映射、QP、MR、memory key 和配置存储成员清理。
12. 跨域 G2G 分别由源、目的和第三 rank 发起；前两者按契约成功，第三 rank 明确失败且不损坏数据。

现有 pipeline 主要提供 A2 单/多节点用例和修复前问题分析；README 中的预期 PASS 输出不是实际
执行报告，不能替代本 Issue 所需的 A3 两超节点硬件验收。

### 6.4 故障测试

- 本地 tag 与物理超节点不一致；
- 不同 rank 使用不同 route 字符串；
- route 缺失跨域 tag 对；
- RoCE 网络不可达、Device RDMA QP 创建或 memory key 交换失败；
- HCCS/P2P 不可达或 SDMA import/map 失败；
- rank 在 create、join、传输和 leave 阶段异常退出；
- leave/rejoin 后 rank 使用新 tag，确认旧 rank-tag 不影响后续选路；
- batch 中单个地址越界、长度非法或部分任务失败；
- 运行时误加载旧版 MemFabric 动态库。

### 6.5 性能测试

| 路径 | 对照组 | 关注指标 |
| --- | --- | --- |
| 同超节点 | 纯 `device_sdma` | p50/p99 时延、单流/多流带宽、NPU 利用率 |
| 跨超节点 | 纯 `device_rdma` | p50/p99 时延、单流/多流带宽、RoCE 吞吐 |
| 混合 batch | 分别执行的单协议 batch | 吞吐、任务分组开销、长尾 |
| 初始化 | 单协议 create/join | 初始化时延、映射/QP/MR 数量、内存占用 |

验收阈值应在目标驱动、固件、CANN 和网络配置冻结后给出。测试报告必须同时保留数据正确性、实际 operator
日志和链路性能，不能只以 copy 返回 0 判断成功。

### 6.6 P0 成功标准

- 四节点所有方向数据校验正确；
- 同 tag 日志确认选择 `DEVICE_SDMA`，跨 tag 确认选择 `DEVICE_RDMA`；
- 混合 batch 中两类任务均走预期协议；
- 不出现 SMMU page error、地址越界、退出卡死或资源泄漏；
- 空拓扑配置的现有单协议 UT 和系统用例全部通过；
- run 包与 wheel 都实际加载验收过的 MemFabric 版本；
- 文档、默认配置和 API 示例与实现一致。

验收前还应执行仓库标准命令：

```bash
bash script/run_ut.sh
bash script/ci-pre-commit-pr.sh
bash script/build_and_pack_run.sh --build_mode RELEASE --build_test OFF
```

硬件相关用例未具备 A3/HCCS/RoCE 环境时必须明确标为未执行，不能用 mock UT 代替系统验收。

---

## 7. 开发阶段与交付顺序

### 阶段 0：MemFabric 能力确认

1. 确认 rank-tag、tag 路由、operator 聚合和混合 HBM shared/import/map 行为符合设计；
2. 完成 MemFabric UT、pipeline 和 A3 预验证；
3. 明确可由程序识别的运行时能力/版本及兼容范围。

此阶段未完成前，MemCache 只能开发配置透传和 mock UT，不能完成真实链路验收。

### 阶段 1：配置与透传（当前代码已完成）

1. 新增两个配置键、长度常量和内部字段；
2. 复用 `VStrLength` 实现配置长度校验，不新增 tag 语义解析；
3. 从 `Configuration` 传到 `MmcBmProxy`；
4. 将 `option.tag`/`tagOpInfo` 从清空改为完整透传；
5. 增加 create2 option 捕获断言。

### 阶段 2：C/C++ 公共 API 与文档（当前代码已完成）

1. 明确 `local_config` ABI 策略；
2. 同步 C/C++ 配置入口；
3. 更新配置、安装、API 和排错文档；
4. 给出两超节点部署模板。

### 阶段 3：系统与性能验收

1. 更新 MemFabric 运行时依赖和交付包；
2. 执行四节点功能、故障、重启和资源清理测试；
3. 建立纯 SDMA、纯 Device RDMA 与混合模式性能基线；
4. 固化支持矩阵和已知限制。

### 后续：Python 配置入口

在 C/C++ 字段和 ABI 稳定后，为 Python `LocalConfig` 增加 `tag`、`tag_op_info` 两个参数，并同步默认值、
校验、配置透传、API 文档和 UT。完成该项之前，Python 程序化配置不声明支持异构拓扑；Python 调用方可先
使用配置文件路径模式。

---

## 8. 风险与缓解措施

| 风险 | 影响 | 缓解措施 |
| --- | --- | --- |
| MemFabric 能力不同但版本号相同 | `>=` 依赖检查误判兼容 | 发布新版本/能力标识，并校验实际动态库 |
| 运行时加载旧动态库 | 配置看似生效但实际无异构能力 | 包内版本固定，启动日志打印版本/能力，安装测试检查依赖 |
| 配置入口 route 超过定长字段容量 | 无法无损传给 MemFabric | `VStrLength` 在生成内部定长结构前拒绝超长值 |
| rank 间 route 不一致 | 双向选路不同或资源准备不一致 | 同一配置模板下发；后续增加控制面一致性校验 |
| tag 按 rank 号硬编码 | 动态 rank 或调度后映射错误 | 由编排系统按物理超节点注入，不在代码中推断 |
| tag 与真实 HCCS 可达域不一致 | 选中 SDMA 但无映射，或选中不必要的 RDMA | 部署校验物理 superPod/HCCS 边界并做错配故障测试 |
| 混合模式缺少 SDMA 映射 | 域内 copy 触发 SMMU page error | 依赖门禁验证 mixed shared/import/map 修复 |
| batch 底层未按 rank 对路由 | 整批走错协议或失败 | MemFabric batch UT + 混合 batch 系统测试 |
| 未注册本地 buffer 触发 staging | 跨域路径不满足 OneCopy，性能偏离目标 | 文档要求注册，分别验收 direct 与 fallback 行为 |
| `local_config` 直接扩展破坏 ABI | 旧二进制调用方越界 | 配套重编译或引入版本化配置 API |
| `tagOpInfo[256]` 容量有限 | 多超节点全连接路由无法表达 | P0 只支持两个域；P1 评估结构化/动态配置 API |
| Device RDMA 故障无降级 | 跨域 KV 请求失败 | 明确错误和告警；自动降级另立方案 |
| DRAM/SSD 语义未经验证 | 混合介质场景行为不确定 | P0 限定 HBM，其他介质进入后续支持矩阵 |
| leave 后旧 rank-tag 状态残留 | rejoin 或 rank 复用时可能误选路 | 增加 leave/rejoin 测试，并推动 MemFabric 清理 rank-tag |

---

## 9. 遗留决策

以下事项不阻塞文档和 mock 适配，但必须在正式交付前关闭：

1. MemFabric 正式可识别的异构能力/版本标识，以及 MemCache 的最低兼容版本；
2. A3 目标环境的驱动、固件、CANN、RoCE 网卡/端口和 MemFabric 配套版本；
3. `local_config` 采用配套重编译还是版本化 API 的 ABI 策略；
4. 编排系统如何为每个进程注入物理超节点 tag，并保证 route 使用同一模板；
5. 域内、域间和混合 batch 的正式性能回退阈值；
6. 是否在 P1 增加 join 前的 route 摘要一致性校验；
7. DRAM、SSD rewarm、Device URMA/UBoE 与更多超节点的支持计划。

---

## 附录 A：推荐配置示例

### A.1 超节点 0

```properties
ock.mmc.local_service.protocol = device_sdma
ock.mmc.local_service.world_size = 4
ock.mmc.local_service.dram.size = 0
ock.mmc.local_service.hbm.size = 16GB
ock.mmc.local_service.max.hbm.size = 16GB
ock.mmc.local_service.tag = SUPER_NODE_0
ock.mmc.local_service.tag_op_info = SUPER_NODE_0:DEVICE_RDMA:SUPER_NODE_1
```

### A.2 超节点 1

```properties
ock.mmc.local_service.protocol = device_sdma
ock.mmc.local_service.world_size = 4
ock.mmc.local_service.dram.size = 0
ock.mmc.local_service.hbm.size = 16GB
ock.mmc.local_service.max.hbm.size = 16GB
ock.mmc.local_service.tag = SUPER_NODE_1
ock.mmc.local_service.tag_op_info = SUPER_NODE_0:DEVICE_RDMA:SUPER_NODE_1
```

生产配置还必须补齐真实 MetaService/config store URL、device id 绑定、RoCE/Device RDMA 前置配置和 TLS
参数。上述片段只展示异构传输相关字段。

## 附录 B：术语

| 术语 | 说明 |
| --- | --- |
| BM | Big Memory，MemFabric 的统一全局内存对象 |
| GVA | Global Virtual Address，全局虚拟地址 |
| HCCS | 昇腾设备高速互连，本场景承载超节点内通信 |
| SDMA | 设备 DMA，本场景作为同超节点数据 operator |
| RoCE | RDMA over Converged Ethernet，本场景承载跨超节点网络 |
| Device RDMA | 设备侧 RDMA 数据操作 |
| tag | rank 所属逻辑拓扑域/超节点标识 |
| `tagOpInfo` | tag 对之间允许的协议列表 |

## 附录 C：代码依据

- `src/memcache/csrc/local_service/mmc_bm_proxy.cpp`：BM create2、join 和 copy 封装；
- `src/memcache/csrc/local_service/mmc_local_service_default.cpp`：配置到 BM、G2G 搬迁和注册流程；
- `src/memcache/csrc/config/mmc_configuration.h/.cpp`：配置注册、加载、长度校验和映射；
- `src/memcache/include/mmc.h`、`mmc_def.h`：公共与内部配置结构；
- `src/memcache/csrc/under_api/mf_smem/`：SMEM 动态加载和 ABI 声明；
- `test/ut/testcase/memcache/csrc/meta_service/mock_smem_bm.cpp`：create2 option 捕获 mock；
- MemFabric `src/hybm/csrc/entity/hybm_entity_tag_info.*`：rank-tag 与 tag-route；
- MemFabric `src/hybm/csrc/data_operation/`：按 rank 对选择 data operator；
- MemFabric `src/hybm/csrc/mm/`、`transport/`：SDMA 映射和 Device RDMA 资源；
- MemFabric `hybm_data_op_device_rdma.cpp`：Device RDMA 端点限制、注册内存直达与未注册 staging；
- MemFabric `test/pipeline/TC_MF_A2_HETEROGENEOUS_*`：异构路径参考用例。

## 附录 D：参考资料

- [MemCache Issue #31：适配 Atlas 800I A3 跨超场景](https://gitcode.com/Ascend/memcache/issues/31)
- MemFabric `doc/heterogeneous_transfer_design.md`
- MemFabric `doc/API.md` 中 `smem_bm_create2` 与 `smem_bm_create_option_t`
- 本仓 `doc/memcache_config.md`
- 本仓 `doc/install_run.md`、`doc/install_whl.md`

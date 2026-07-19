# Atlas 800I A3 跨超节点传输功能设计

关联 Issue：[Ascend/memcache#31](https://gitcode.com/Ascend/memcache/issues/31)

## 1. 背景

Atlas 800I A3 四节点专家并行组网包含两个超节点：P 实例双机组成一个超节点，D 实例双机组成另一个超节点。超节点内通过 HCCS 通信，P、D 超节点之间通过 RoCE 交换 KV Cache。

当前 MemCache 仅按单一协议创建内存池，无法同时支持 HCCS 和 RoCE。MemFabric 已通过 `smem_bm_create2` 提供按拓扑标签选择传输协议的能力，本功能主要完成 MemCache 配置适配和参数透传。

## 2. 设计目标

- 同一超节点内使用 `DEVICE_SDMA`，通过 HCCS 传输。
- 不同超节点之间使用 `DEVICE_RDMA`，通过 RoCE 传输。
- 保持现有 put/get、异步和 batch 接口不变。
- 未配置拓扑信息时，保持原有单协议行为。

本期不支持自动探测物理拓扑、运行时修改拓扑、传输失败自动降级，以及 DRAM、SSD 等介质的异构传输。

## 3. 方案设计

### 3.1 配置项

LocalService 新增两个可选配置项：

| 配置项 | 说明 | 示例 |
| --- | --- | --- |
| `ock.mmc.local_service.tag` | 当前 LocalService 所属超节点 | `SUPER_NODE_0` |
| `ock.mmc.local_service.tag_op_info` | 超节点之间的传输协议 | `SUPER_NODE_0:DEVICE_RDMA:SUPER_NODE_1` |

异构模式下，原有 `ock.mmc.local_service.protocol` 设置为 `device_sdma`，表示同一超节点内默认使用 SDMA。

超节点 0 配置示例：

```properties
ock.mmc.local_service.protocol = device_sdma
ock.mmc.local_service.tag = SUPER_NODE_0
ock.mmc.local_service.tag_op_info = SUPER_NODE_0:DEVICE_RDMA:SUPER_NODE_1
```

超节点 1 使用相同的 `tag_op_info`，仅将 `tag` 修改为 `SUPER_NODE_1`。

### 3.2 配置校验

启动阶段进行以下校验：

- `tag_op_info` 非空时，`tag` 必须非空；
- 配置长度不得超过 MemFabric 对应字段上限；
- 路由格式为 `源tag:协议:目的tag`，多条路由使用逗号分隔；
- 首期跨超节点协议仅允许 `DEVICE_RDMA`；
- 异构模式下 `protocol` 必须为 `device_sdma`；
- 所有节点应使用相同的 `tag_op_info`。

校验失败时返回配置错误，不继续创建内存池。

### 3.3 配置透传

配置传递链路如下：

```text
mmc-local.conf / local_config
        -> Configuration
        -> LocalService 配置
        -> BM 创建配置
        -> smem_bm_create_option_t
        -> smem_bm_create2
```

MemCache 当前已经调用 `smem_bm_create2`，但创建时将 `option.tag` 和 `option.tagOpInfo` 置空。本次改造将新增配置沿上述链路传递，并分别写入：

- `tag` -> `smem_bm_create_option_t.tag`；
- `tag_op_info` -> `smem_bm_create_option_t.tagOpInfo`。

写入前检查字符串长度，避免配置被截断。

### 3.4 数据传输

现有数据接口继续调用 `smem_bm_copy` 或 `smem_bm_copy_batch`。MemFabric 根据源、目的 rank 的 tag 自动选择协议：

| 场景 | 协议 |
| --- | --- |
| 同一超节点 | `DEVICE_SDMA` |
| 不同超节点 | `DEVICE_RDMA` |

MemCache 不在 copy 热路径中增加协议判断，也不拆分多个内存池。

## 4. 主要改动

- 增加 `tag`、`tag_op_info` 配置项和默认值；
- 在公共及内部配置结构中增加对应字段；
- 增加配置读取、格式校验和透传逻辑；
- 在 `MmcBmProxy` 中填充 MemFabric 创建参数；
- 更新配置文档及相关 C/C++ API 文档。

若修改公共 `local_config` 结构，需要同步评估 C API ABI 兼容性。Python 程序化配置可在 C/C++ 接口稳定后补充。

## 5. 测试方案

单元测试覆盖：

- 空拓扑配置保持原有行为；
- 合法配置完整传递到 `smem_bm_create2`；
- 空 tag、非法格式、未知协议和超长配置启动失败；
- BM 创建或 join 失败时资源正常回收。

在 Atlas 800I A3 四节点环境进行系统测试：

- 两个超节点各自内部双向传输走 SDMA；
- 两个超节点之间双向传输走 Device RDMA；
- 单次、异步、batch 和并发传输数据正确；
- 节点重启并重新 join 后传输恢复；
- 原有纯 SDMA、纯 Device RDMA 场景无回归。

验收时应通过日志或指标确认实际选择的传输协议。

## 6. 风险与限制

- 各节点路由配置不一致可能导致选路异常，应使用统一配置模板下发。
- tag 与真实 HCCS 拓扑不一致会导致传输失败，MemCache 不负责自动发现拓扑。
- 运行环境必须使用支持 tag 路由能力的 MemFabric 版本。
- 首期仅支持 HBM 场景下的 `DEVICE_SDMA + DEVICE_RDMA` 组合。

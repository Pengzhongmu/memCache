# Atlas 800I A3 跨超节点传输

Atlas 800I A3 四节点专家并行组网包含两个超节点：P 实例双机组成一个超节点，D 实例双机组成另一个超节点。MemCache 支持在该场景中同时使用 HCCS 和 RoCE 传输 KV Cache。

- 同一超节点内使用 `DEVICE_SDMA`，通过 HCCS 传输；
- 不同超节点之间使用 `DEVICE_RDMA`，通过 RoCE 传输。

关联 Issue：[Ascend/memcache#31](https://gitcode.com/Ascend/memcache/issues/31)

## 工作原理

每个 MemCache LocalService 通过 `tag` 标识所在的超节点，并通过 `tag_op_info` 配置超节点之间的传输协议。

MemCache 创建内存池时将拓扑信息传递给 MemFabric。数据传输过程中，MemFabric 根据源、目的 rank 所属的 tag 自动选择协议，应用无需在每次 put/get 时指定 HCCS 或 RoCE。

```text
超节点 0（P 实例）                 超节点 1（D 实例）
  node0 ------ node1                node2 ------ node3
         HCCS                              HCCS
             \                            /
              +---------- RoCE ----------+
```



## 前提条件

- 使用 Atlas 800I A3，HCCS 和 RoCE 网络已经正确配置；
- 各节点能够正常访问同一个 MetaService；
- 已安装支持 tag 路由能力的 MemFabric Hybrid；
- MemCache LocalService 配置中的 rank、world size 和内存池容量符合实际部署；
- 当前仅支持 HBM 内存池的 `DEVICE_SDMA + DEVICE_RDMA` 组合。

MemCache 的安装和基础配置请参考 [安装 RUN 包](install_run.md)、[安装 wheel 包](install_whl.md) 和 [配置项说明](memcache_config.md)。

## 配置



### 关键参数


| 参数                                  | 默认值 | 说明                                  |
| ----------------------------------- | --- | ----------------------------------- |
| `ock.mmc.local_service.protocol`    | -   | 同一超节点内的传输协议，跨超节点场景设置为 `device_sdma` |
| `ock.mmc.local_service.tag`         | 空   | 当前 LocalService 所属的超节点标识            |
| `ock.mmc.local_service.tag_op_info` | 空   | 不同 tag 之间的传输协议，格式为 `源tag:协议:目的tag`  |


多条跨 tag 路由使用英文逗号分隔。所有参与节点应使用相同的 `tag_op_info`，但根据物理位置配置各自的 `tag`。

### 超节点 0

node0 和 node1 的 `mmc-local.conf` 增加：

```properties
ock.mmc.local_service.protocol = device_sdma
ock.mmc.local_service.tag = SUPER_NODE_0
ock.mmc.local_service.tag_op_info = SUPER_NODE_0:DEVICE_RDMA:SUPER_NODE_1
```



### 超节点 1

node2 和 node3 的 `mmc-local.conf` 增加：

```properties
ock.mmc.local_service.protocol = device_sdma
ock.mmc.local_service.tag = SUPER_NODE_1
ock.mmc.local_service.tag_op_info = SUPER_NODE_0:DEVICE_RDMA:SUPER_NODE_1
```

其他配置项，例如 MetaService 地址、device id、world size 和 HBM 容量，按实际部署填写。

## 使用场景



### 同一超节点传输

当源、目的 rank 的 tag 相同时，MemFabric 使用 `DEVICE_SDMA`。例如 node0 与 node1 之间、node2 与 node3 之间的 KV Cache 传输均通过 HCCS 完成。

### 跨超节点传输

当源、目的 rank 的 tag 不同时，MemFabric 根据 `tag_op_info` 使用 `DEVICE_RDMA`。例如 P 实例与 D 实例之间的 KV Cache 通过 RoCE 传输。

现有单次、异步和 batch put/get 接口无需修改，协议选择对上层业务透明。

## 验证

启动 MetaService 和各节点 LocalService 后，分别执行同超节点和跨超节点的 KV Cache 读写：

1. 在同一超节点的两个节点间执行 put/get，确认数据正确并使用 `DEVICE_SDMA`；
2. 在两个超节点之间执行 put/get，确认数据正确并使用 `DEVICE_RDMA`；
3. 检查 LocalService 和 MemFabric 日志，确认 rank 的 tag 及实际传输协议符合预期。

如果 LocalService 启动失败，应优先检查各节点的 tag、路由格式、MemFabric 版本以及 HCCS/RoCE 网络状态。

## 限制

- 当前仅支持 HBM 场景下的 `DEVICE_SDMA + DEVICE_RDMA` 组合；
- 不支持自动发现物理超节点，tag 必须与实际 HCCS 拓扑一致；
- 不支持运行过程中动态修改 tag 或路由；
- 不支持 Device RDMA 失败后自动降级为其他传输协议；
- DRAM、SSD 和更多异构协议组合暂不支持。


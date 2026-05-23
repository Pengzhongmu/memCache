## 简介

本项目提供了C++和Python的调用样例，请开发者根据实际情况参考对应实现。

## 先决条件

运行所有样例前，请确保满足以下条件：

1. **NPU 环境**：已安装 NPU 固件驱动和 CANN 包（[安装参考](https://www.hiascend.com/document/detail/zh/CANNCommunityEdition/81RC1alpha002/softwareinst/instg/instg_0000.html)）
2. **run 包**：已安装 `memfabric_hybrid` 和 `memcache_hybrid` 的 run 包，并执行 `source <安装路径>/set_env.sh`
3. **大页配置**（可选）：使用 device_rdma / host_rdma 协议时需要配置 2MB 大页
4. **Python 依赖**（仅 Python 样例）：`torch`、`torch_npu`、`acl` 等（详见各子目录 README）

## 目录说明

```
├── examples        
│   ├── benchmark        # memcache性能测试bench mark     
│   ├── cpp              # c++样例
│   ├── python           # python样例
```

## 开发样例

| **样例名称**                             | **样例介绍**          | **开发语言** |
|--------------------------------------|-------------------|----------|
| [benchmark](./benchmark/README.md)   | MemCache 性能测试benchmark    | bash/python      |
| [C++ example](./cpp/README.md)       | MemCache C++样例    | C++      |
| [python example](./python/README.md) | MemCache Python样例 | Python   |
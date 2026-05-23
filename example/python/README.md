## 代码实现介绍

本样例简单验证了`memcache_hybrid`相关`python`接口

本样例需要在npu环境下编译运行

目录说明：
- `test_mmc_meta_service.py`：仅启动元数据服务
- `test_mmc_start_meta_service_and_simple_test.py`：启动元数据服务并执行 put/get/remove 测试
- `test_mmc_demo.py`：单进程 put/get/remove 演示
- `test_mmc_batch.py`：批量 put/get/remove 演示
- `test_mmc_layers.py`：layer 层次结构数据（等距/非等距）put/get 演示
- `test_mmc_layers_batch.py`：批量 layer 数据的 put/get 演示
- `interactive_app.py`：交互式命令行工具，支持 put/get/remove 命令
- `hostShmExample/`：host 共享内存示例（可选），演示通过 host 侧共享内存在不同进程间传递数据的场景

### 如果编译选择CANN依赖

首先,请在环境上提前安装NPU固件驱动和CANN包([环境安装参考链接](https://www.hiascend.com/document/detail/zh/CANNCommunityEdition/81RC1alpha002/softwareinst/instg/instg_0000.html))

HDK固件驱动需要使用**25.0.RC1**
及以上版本([社区版HDK下载链接](https://www.hiascend.com/hardware/firmware-drivers/community))

安装完成后需要配置CANN环境变量
([参考安装Toolkit开发套件包的第三步配置环境变量](https://www.hiascend.com/document/detail/zh/CANNCommunityEdition/81RC1alpha002/softwareinst/instg/instg_0008.html))

### 编译安装与 Python 依赖

运行样例前请先编译安装以下 run 包：

1. 安装 [**memfabric_hybrid的run包**](https://gitcode.com/Ascend/memfabric_hybrid/blob/master/doc/installation.md)，默认安装路径为 /usr/local/
2. 安装 **memcache_hybrid 的 run 包**（同上参考），安装完成后执行 pip install 安装 Python 包：
   ```bash
   pip install memcache_hybrid   # 安装 memcache_hybrid Python 接口
   ```
3. 安装完成后 source 环境变量脚本：
   ```bash
   source /usr/local/memfabric_hybrid/set_env.sh
   source /usr/local/memcache_hybrid/set_env.sh
   ```

### Python 依赖说明

部分示例脚本（如 `test_mmc_layers.py`、`test_mmc_layers_batch.py`）需要额外安装以下 Python 包：

| 依赖包 | 用途 | 安装方式 |
|--------|------|----------|
| `torch` | Tensor 创建与操作 | `pip install torch` |
| `torch_npu` | NPU 设备 Tensor 支持 | `pip install torch_npu`（需匹配 CANN 版本） |
| `acl` | Ascend 计算语言运行时 | 随 CANN 包提供，或 `pip install acl` |
| `mooncake` | mooncake 后端（可选） | 按需安装，仅 `-e mooncake` 时使用 |

> **注意**：`acl`、`torch_npu` 等依赖需要匹配 CANN / 固件驱动版本，请参考 [昇思文档](https://www.hiascend.com/document) 获取正确的安装指南。

## 启动元数据服务

```shell
export MMC_META_CONFIG_PATH=/usr/local/memcache_hybrid/latest/config/mmc-meta.conf;
python3
>>> from memcache_hybrid import MetaService
>>> MetaService.main()

```

也可以直接在 Python 中配置启动参数（无需 MMC_META_CONFIG_PATH）：

```python
from memcache_hybrid import MetaConfig, MetaService

config = MetaConfig()
config.meta_service_url = "tcp://127.0.0.1:5000"     # 与 test_mmc_start_meta_service_and_simple_test.py 一致
config.config_store_url = "tcp://127.0.0.1:6000"
config.metrics_url = "http://127.0.0.1:8000"
config.ha_enable = False
config.log_level = "info"

MetaService.setup(config)
MetaService.main()
```

## 配置大页
注：仅device rdma/host rdma等protocol需要设置
```shell
 cat /proc/meminfo
 echo 2048 | sudo tee /sys/devices/system/node/node0/hugepages/hugepages-2048kB/nr_hugepages
```

## 执行脚本

选择脚本，直接执行，以test_mmc_start_meta_service_and_simple_test.py为例，会在一个进程里面启动meta服务和localService并且完成put，get等测试（不需要前面步骤单独的启动meta服务进程），如需修改参数，请调整MetaConfig、LocalConfig相关代码。

请在 `example/python/` 目录下执行：

```shell
python test_mmc_start_meta_service_and_simple_test.py
```

> 所有示例脚本同样在 `example/python/` 目录下执行，脚本路径为相对路径，无需额外 `cd`。

### 示例脚本列表

| 脚本 | 用途 |
|------|------|
| `test_mmc_meta_service.py` | 仅启动元数据服务（MetaService） |
| `test_mmc_start_meta_service_and_simple_test.py` | 启动 MetaService + put/get/remove 完整测试 |
| `test_mmc_demo.py` | 单进程 put/get/remove 基本操作演示 |
| `test_mmc_batch.py` | 批量 put、get、remove 操作演示 |
| `test_mmc_layers.py` | Layer 层次结构数据（等距/非等距）读写演示 |
| `test_mmc_layers_batch.py` | 批量 Layer 数据的读写演示 |
| `interactive_app.py` | 交互式命令行工具，可输入 put/get/remove/quit 命令 |
| `hostShmExample/` | Host 共享内存示例（可选），跨进程数据传递 |

# whl包安装及使用

介绍whl包的安装及使用方法，适用于需要使用Python接口的用户

## 软件安装

### 环境要求

- Python >= 3.8
- 已安装 MemFabric（MemCache 依赖 MemFabric，见下方说明）

### 安装 MemCache whl 包

whl包已发布到[pypi](https://pypi.org/project/memcache-hybrid/#files)，可以直接进行在线安装
```bash
# 安装最新版本
pip install memcache_hybrid
```

> 如果系统启用了 PEP 668 保护，安装时需添加 `--break-system-packages` 参数：
> ```bash
> pip install memcache_hybrid --break-system-packages
> ```

安装完成后，可通过以下命令验证安装：

```bash
# 查看版本及安装路径
pip show memcache_hybrid
```

```bash
# 验证 Python 接口可正常导入
python3 -c "import memcache_hybrid; print('MemCache version:', memcache_hybrid.__version__)"
```

### 安装依赖软件 MemFabric

MemCache 运行时需要依赖 MemFabric。

如果安装的 MemCache 是 1.1.x 及以上版本，则在安装 MemCache 时会自动安装配套依赖的 MemFabric，可以无需再手动安装。

如果安装的 MemCache 是 1.0.x 版本，可通过[版本配套](https://gitcode.com/Ascend/memcache/releases)查看与 MemCache 匹配的 MemFabric 版本：

```bash
# 此处以 1.0.8 版本为例
pip install memfabric_hybrid==1.0.8
```

```bash
# 查看已安装的 memfabric_hybrid 版本
pip show memfabric_hybrid
```

MemFabric 详细安装方法可参考 [MemFabric 使用指导](https://gitcode.com/Ascend/memfabric_hybrid/blob/master/doc/installation.md)

## 软件使用

### 运行软件

我们提供了两种方式来启动软件，两种方式的区别在于设置配置项的方式不同

方式一：通过Python接口直接设置配置项（推荐）

方式二：通过配置文件和环境变量设置配置项（兼容原有方式）

如果安装的MemCache是1.0.x版本，只能选择方式二，1.1.x及以上版本，您可以根据需要选择其中一种启动方式即可

#### 方式一：通过Python接口直接设置配置项（推荐）

**1. 启动MetaService**

MetaService作为独立进程运行，进入python控制台或者编写python脚本如下即可拉起进程：
```python
from memcache_hybrid import MetaService, MetaConfig

config = MetaConfig()
config.meta_service_url = "tcp://127.0.0.1:5000"
config.config_store_url = "tcp://127.0.0.1:6000"
config.metrics_url = "http://127.0.0.1:8000"
config.ha_enable = False
config.log_level = "info"

MetaService.setup(config)
MetaService.main()
```

**2. 启动LocalService**

LocalService作为客户端，以whl形式作为共享库提供API供应用进程调用加载，以下是通过Python接口设置配置项的一个简单示例

进入python控制台或者编写python脚本如下即可拉起示例进程：

```python
from memcache_hybrid import DistributedObjectStore, LocalConfig

config = LocalConfig()
config.protocol = "device_rdma"
config.dram_size = "10GB"
config.max_dram_size = "64GB"
print(config)

store = DistributedObjectStore()
assert store.setup(config) == 0, "setup local config failed"
```

具体配置项可以参考[配置项说明](./memcache_config.md)，配置项的值请根据实际运行环境和场景进行修改

 👆 NOTE：此种方式设置的配置项优先级高于方式二中通过配置文件设置的值，如果同时使用方式二配置了配置文件，实际运行时使用的是此方法设置的值

#### 方式二：通过配置文件和环境变量设置配置项（兼容原有方式）

**1. 设置配置文件**

pip安装完成后可通过以下命令查看具体安装位置
```bash
# 查看安装位置和版本
pip show memcache_hybrid
```

查询结果如下（以下为示例输出，实际版本号以安装为准）：
```text
Name: memcache_hybrid
Version: 1.2.0
Summary: python api for memcache_hybrid
Home-page: https://gitcode.com/Ascend/memcache
Author:
Author-email:
License: Mulan PSL v2
Location: /usr/local/lib/python3.11/site-packages
Requires:
Required-by:
```
安装位置可通过 `pip show memcache_hybrid` 输出中的 Location 字段查看，配置文件位于该 Location 路径下的 `memcache_hybrid/config` 目录中：

```bash
# 动态获取配置文件所在目录
CONFIG_DIR=$(pip show memcache_hybrid | grep Location | awk '{print $2}')/memcache_hybrid/config
echo "配置文件目录: $CONFIG_DIR"
ls $CONFIG_DIR/
```

 👆 NOTE：1.0.x版本安装目录下不带配置文件，需要从[代码仓](https://gitcode.com/Ascend/memcache/tree/v1.0.0/config)获取

软件运行时，两个配置文件mmc-meta.conf（用于设置MetaService参数）和 mmc-local.conf（用于设置LocalService参数）可以位于任意目录

**建议将这两个配置文件复制到其他目录（比如/usr/local）再进行修改，防止重新安装后被覆盖**

运行前可以根据 [配置项说明](./memcache_config.md) 对配置文件 mmc-meta.conf 和 mmc-local.conf 进行相关配置

**2. 设置环境变量**

通过环境变量来设置配置文件的路径，可使用以下命令动态获取配置目录：

```bash
# 动态获取配置文件路径（自动适配当前安装位置）
CONFIG_DIR=$(pip show memcache_hybrid | grep Location | awk '{print $2}')/memcache_hybrid/config
export MMC_META_CONFIG_PATH=${CONFIG_DIR}/mmc-meta.conf
export MMC_LOCAL_CONFIG_PATH=${CONFIG_DIR}/mmc-local.conf
```

> 配置文件可以放在任意路径，只需通过环境变量 `MMC_META_CONFIG_PATH` 和 `MMC_LOCAL_CONFIG_PATH` 指向对应的文件即可。
>
> run 包安装方式的配置文件路径方法，请参见 [run 包安装文档](./install_run.md#启动metaservice)。

**3. 启动MetaService**

进入python控制台或者编写python脚本如下即可拉起进程：

> **说明**：使用方式二时，`MetaService.setup(config)` 配置已通过环境变量和配置文件完成，因此可直接调用 `MetaService.main()` 启动。请确保在前一步中已正确设置 `MMC_META_CONFIG_PATH` 环境变量。

```python
from memcache_hybrid import MetaService
MetaService.main()
```

**4. 启动LocalService**

通过MemCache提供的[API](./memcache_python_api.md)初始化客户端并拉起LocalService，执行数据写入、查询、获取、删除等

下面的脚本[test_mmc_demo.py](../example/python/test_mmc_demo.py)是我们提供的一个示例：
```bash
python3 test_mmc_demo.py
```

> **⚠️ 注意**：运行示例脚本前，请确保 NPU/CANN 硬件环境已正确安装并配置。如果缺少 NPU 硬件或 CANN 软件包，相关功能可能无法正常运行。

## 软件卸载

```bash
pip uninstall memcache_hybrid
```

# whl包安装及使用

介绍whl包的安装及使用方法，适用于需要使用Python接口的用户

## 软件安装

1. 检查是否已安装memcache_hybrid
    ```
    pip show memcache_hybrid
    ```

2. whl包已发布到[pypi](https://pypi.org/project/memcache-hybrid/#files)，可以直接进行在线安装
    ```
    # 安装最新版本
    pip install memcache_hybrid
    
    # 安装指定版本 （以1.0.0为例）
    pip install memcache_hybrid==1.0.0
    ```

## 软件使用

### 安装依赖软件MemFabric

MemCache运行时依赖MemFabric，可通过[版本配套](https://gitcode.com/Ascend/memcache/releases)查看与MemCache匹配的MemFabric版本

    ```
    # 安装最新版本
    pip install memfabric_hybrid

    # 安装指定版本 （以1.0.0为例）
    pip install memfabric_hybrid==1.0.0
    ```

MemFabric详细安装方法可参考[MemFabric使用指导](https://gitcode.com/Ascend/memfabric_hybrid/blob/master/doc/installation.md)

### MetaService

MetaService作为独立进程运行，有以下两种启动方式

#### 启动方式一: 通过配置文件和环境变量设置配置项（兼容原有方式）

1. 修改配置文件

pip安装完成后可通过以下命令查看具体安装位置

    ```
    # 查看安装位置和版本
    pip show memcache_hybrid
    ```

查询结果如下，这里安装的位置在/usr/local/lib/python3.11/site-packages，则mmc-meta.conf配置文件位于/usr/local/lib/python3.11/site-packages/memcache_hybrid/config

    ```
    Name: memcache_hybrid
    Version: 1.0.0
    Summary: python api for memcache_hybrid
    Home-page: https://gitcode.com/Ascend/memcache
    Author:
    Author-email:
    License: Mulan PSL v2
    Location: /usr/local/lib/python3.11/site-packages
    Requires:
    Required-by:
    ```

运行前需要根据 [MetaService配置项](./memcache_config.md) 对配置文件 mmc-meta.conf 进行相关配置

2. 设置环境变量

```
# mmc-meta.conf可以放在任意路径，这里以默认安装路径为例，请修改为实际路径
export MMC_META_CONFIG_PATH=/usr/local/lib/python3.11/site-packages/memcache_hybrid/config/mmc-meta.conf
```

3. 启动MetaService

进入python控制台或者编写python脚本如下即可拉起进程：

```
from memcache_hybrid import MetaService
MetaService.main()
```

#### 启动方式二: Python直接设置配置项（推荐）

进入python控制台或者编写python脚本如下即可拉起进程：

```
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

具体配置项可以参考[MetaService配置项](./memcache_config.md)，配置项的值请根据实际运行环境和场景进行修改

 👆 NOTE：此种方式设置的配置项的值优先级高于方式一中通过配置文件配置的值，如果同时配置了配置文件，实际运行时使用的是此方法设置的值

### LocalService

LocalService作为客户端，以whl形式作为共享库被应用进程加载调用API

#### 启动方式一: 通过配置文件和环境变量设置配置项（兼容原有方式）

1.修改配置文件

通过pip show memcache_hybrid可以查看安装路径，配置文件在/usr/local/lib/python3.11/site-packages/memcache_hybrid/config/mmc-local.conf

运行前需要根据 [LocalService配置项](./memcache_config.md) 对配置文件 mmc-local.conf 进行相关配置

2. 设置环境变量

```
# mmc-local.conf可以放在任意路径，这里以默认安装路径为例，请修改为实际路径
export MMC_LOCAL_CONFIG_PATH=/usr/local/lib/python3.11/site-packages/memcache_hybrid/config/mmc-local.conf
```

3. 启动LocalService

通过MemCache提供的接口初始化客户端并拉起LocalService，执行数据写入、查询、获取、删除等，下面的脚本[test_mmc_demo.py](../example/python/test_mmc_demo.py)是我们提供的一个示例：

```
python3 test_mmc_demo.py
```

#### 启动方式二: Python入口直接指定mmc-local.conf配置文件路径（推荐）

```
from memcache_hybrid import DistributedObjectStore, LocalConfig

config = LocalConfig()
config.protocol = "device_rdma"
config.dram_size = "10GB"
config.max_dram_size = "64GB"
print(config)

store = DistributedObjectStore()
assert store.setup(config) == 0, "setup local config failed"
ret = store.setup("/usr/local/lib/python3.11/site-packages/memcache_hybrid/config/mmc-local.conf", device_id=0, init_bm=True)
print(ret)
```

具体配置项可以参考 [LocalService配置项](./memcache_config.md)，配置项的值请根据实际运行环境和场景进行修改

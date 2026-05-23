# run包编译、安装及使用
介绍run包的安装及使用方法，适用于需要使用C++接口的用户

run包没有发布二进制包，需要用户自行编译

## run包编译

### 环境准备

编译工具要求

- OS: Ubuntu 22.04 LTS+
- cmake: 最低 3.12.0（建议 3.20.x 及以上）
- gcc: 11.4+
- python >= 3.8
- pybind11
- make 或 ninja

### 安装编译依赖

编译前请确保已安装以下编译依赖：

- cmake（最低 3.12.0，建议 3.20.x 及以上）
- make 或 ninja
- gcc/g++ 11.4+
- python3 及 python3-dev
- pybind11

以 Ubuntu 22.04 为例，可通过以下命令安装：

```bash
# 安装编译工具链
apt-get install -y cmake build-essential ninja-build python3-dev

# 安装 pybind11
apt-get install -y pybind11-dev
```

### 编译

**1. 下载代码**

```bash
git clone https://gitcode.com/Ascend/memcache
cd memcache
git clean -xdf
git reset --hard
```

**2. 拉取第三方库**

```bash
# Initialize and update only the required submodules (excluding test dependencies)
git submodule update --init 3rdparty/

# Update memfabric_hybrid to the latest version of a specific branch (e.g., master)
# Replace 'master' with your target branch name
git -c submodule.3rdparty/memfabric_hybrid.branch=master submodule update --remote 3rdparty/memfabric_hybrid
```

**说明：**
- `--init 3rdparty` 只初始化并更新指定的子模块，避免拉取 test 目录等不必要的依赖
- 通过 `-c submodule.3rdparty/memfabric_hybrid.branch=<branch_name>` 参数可以指定拉取的目标分支
- 若需拉取所有子模块（包括测试依赖），可使用 `git submodule update --recursive --init`

**3. 编译**

执行如下命令进行编译

```bash
bash script/build_and_pack_run.sh --build_mode RELEASE --build_test OFF
```

- build_and_pack_run.sh支持2个命名参数：`--build_mode` 和 `--build_test`
- `--build_mode`: 编译类型，可填 RELEASE/DEBUG/ASAN，默认 RELEASE
- `--build_test`: 是否打包测试工具，可填 ON/OFF，默认 OFF

编译成功后，生成的run包在output目录下，生成的whl包在output/memcache/wheel目录下

## run包安装

### 安装MemFabric

MemCache依赖MemFabric，需要先安装MemFabric，详细安装方法可参考[MemFabric使用指导](https://gitcode.com/Ascend/memfabric_hybrid/blob/master/doc/installation.md)

### 安装MemCache

MemCache将所有特性集成到run包中供用户使用，run包格式为 ```memcache_hybrid-${version}_${os}_${arch}.run```

其中，version表示MemCache的版本；os表示操作系统，如linux；arch表示架构，如x86或aarch64

run包的默认安装根路径为 /usr/local/

参考安装命令如下：

```bash
cd output
bash memcache_hybrid-*_linux_*.run # 通配符自动匹配架构和文件名
```

如果想要自定义安装路径，可以添加--install-path参数

```bash
bash memcache_hybrid-*_linux_*.run --install-path=${your path}  # 通配符自动匹配架构和文件名
```

安装的run包可以通过如下命令查看版本及验证安装结果（此处以默认安装路径为例）

```bash
# 查看版本
cat /usr/local/memcache_hybrid/latest/version.info

# 查看安装目录结构
ls /usr/local/memcache_hybrid/latest/

# 查看各架构下的可执行文件和库
ls /usr/local/memcache_hybrid/latest/<arch>-<os>/bin/
ls /usr/local/memcache_hybrid/latest/<arch>-<os>/lib64/

# 验证环境变量脚本
source /usr/local/memcache_hybrid/latest/set_env.sh
env | grep MEMCACHE
```

## 软件使用

### 设置环境变量

```bash
# 这里使用的是默认安装路径，请根据 MemCache 和 MemFabric 的实际安装路径修改
source /usr/local/memcache_hybrid/set_env.sh
source /usr/local/memfabric_hybrid/set_env.sh
```

### 启动MetaService

MetaService作为独立进程运行，默认监听 5000（meta_service_url）、6000（config_store_url）、8000（metrics_url）端口，启动前请确认端口未被占用：

```bash
# 检查端口占用情况
ss -tlnp | grep -E '5000|6000|8000'
```

**1. 修改配置文件**

安装完成后配置文件位于安装目录下的memcache_hybrid/latest/config/mmc-meta.conf

**建议将配置文件复制到其他目录再进行修改，防止重新安装后被覆盖**

运行前需要根据 [MetaService配置项](./memcache_config.md) 对配置文件 mmc-meta.conf 进行相关配置

> 使用 whl 包的配置文件路径配置方法，请参见 [whl 包安装文档](./install_whl.md#方式二通过配置文件和环境变量设置配置项兼容原有方式)。

**2. 设置配置文件路径**

```bash
# 这里使用的是默认安装路径，请修改为实际路径
export MMC_META_CONFIG_PATH=/usr/local/memcache_hybrid/latest/config/mmc-meta.conf
```

**3. 启动MetaService**

```bash
# 请根据实际架构替换 <arch>-<os>，例如 aarch64-linux 或 x86_64-linux
/usr/local/memcache_hybrid/latest/<arch>-<os>/bin/mmc_meta_service
```

> 如需后台运行，可在命令末尾添加 `&` 或使用 `nohup`：
> ```bash
> nohup /usr/local/memcache_hybrid/latest/<arch>-<os>/bin/mmc_meta_service > /var/log/mmc_meta_service.log 2>&1 &
> ```

### LocalService

LocalService作为客户端，以共享库的形式提供API供应用进程调用加载

**1. 修改配置文件**

安装完成后配置文件位于安装目录下的memcache_hybrid/latest/config/mmc-local.conf

**建议将配置文件复制到其他目录再进行修改，防止重新安装后被覆盖**

运行前需要根据 [LocalService配置项](./memcache_config.md) 对配置文件 mmc-local.conf 进行相关配置

> 使用 whl 包的配置文件路径配置方法，请参见 [whl 包安装文档](./install_whl.md#方式二通过配置文件和环境变量设置配置项兼容原有方式)。

**2. 设置配置文件路径**

```bash
# 这里使用的是默认安装路径，请修改为实际路径
export MMC_LOCAL_CONFIG_PATH=/usr/local/memcache_hybrid/latest/config/mmc-local.conf
```

**3. 导入头文件**

```bash
#include "mmcache.h"
```

**4. 调用相关API**

通过调用MemCache提供的[API](./memcache_c++_api.md)初始化客户端，执行数据写入、查询、获取、删除等

可参考示例代码[memcache_cpp_test.cpp](../example/cpp/memcache_cpp_test.cpp)

## 软件卸载

卸载脚本是位于安装目录下的memcache_hybrid/latest/uninstall.sh，直接执行即可完成卸载

```bash
# 这里使用的是默认安装路径，请修改为实际路径
bash /usr/local/memcache_hybrid/latest/uninstall.sh
```

> **注意**：运行 uninstall.sh 会同时卸载 run 包安装的文件和通过 pip 安装的 whl 包。因此，使用 whl 包的用户也可通过 uninstall.sh 完成卸载。如需仅卸载 whl 包，请参见 [whl 包安装文档](./install_whl.md#软件卸载)。

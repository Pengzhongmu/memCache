# Repository Guidelines

## 0. 核心原则（最高优先级）
- 运行example，必须按`测试流程`顺序执行
- 修改业务代码后，必须跑example验证，除非用户明确不跑

## 项目结构与模块组织
核心源码位于 `src/memcache`：`csrc/` 为 C++17 实现，按 `client`、`local_service`、`meta_service`、`net`、`entities` 等子模块拆分；`include/` 与 `include/cpp/` 放公开头文件；`python/` 提供 `memcache_hybrid` 包与 `setup.py`。测试集中在 `test/ut`（GoogleTest/MockCpp 单测）和 `test/python`（Python 场景测试），示例代码在 `example/cpp`、`example/python`、`example/benchmark`。`config/` 存放 `mmc-meta.conf`、`mmc-local.conf` 模板，`script/` 存放构建、打包、UT、模糊测试脚本。`3rdparty/` 为子模块代码，除升级依赖外不要随意修改。

## 测试流程

- 要求运行example 的时候，要严格按下面步骤执行
### 可选：同步源码

```shell
# 仅在你明确需要同步最新 develop，且当前工作区没有未提交修改时执行
cd memcache/3rdparty/memfabric_hybrid
git checkout develop
git pull
git branch
cd ../../
git checkout develop
git pull
git branch
git config submodule."3rdparty/memfabric_hybrid".ignore all
git config submodule."test/3rdparty/mockcpp".ignore all
```

### 编译
适用于无加速卡硬件的开发环境，使用 TCP 协议进行数据传输。
```bash
# 1. cmake 配置
cmake -S . -B build -G Ninja -DXPU_TYPE=NONE  -DCMAKE_BUILD_TYPE=Debug -DBUILD_CPP_EXAMPLE=ON

# 2. 编译
cmake --build build -j

```

### 运行准备

```shell

# 3. 修改配置文件使用 host_tcp 协议（config/mmc-local.conf）
# 将 ock.mmc.local_service.protocol = host_rdma 改为 host_tcp
mkdir -p /tmp/config
cp config/mmc-local.conf /tmp/config/mmc-local.conf
cp config/mmc-meta.conf /tmp/config/mmc-meta.conf
sed -i 's/ock.mmc.local_service.protocol = host_rdma/ock.mmc.local_service.protocol = host_tcp/' /tmp/config/mmc-local.conf
sed -i 's/ock.mmc.local_service.dram.size = 1GB/ock.mmc.local_service.dram.size = 32MB/' /tmp/config/mmc-local.conf

# 4. 启动 Meta Service 后台服务(后台持续运行的进程)
pkill -9 -x mmc_meta_service 2>/dev/null || true
pkill -9 -x memcache_cpp_test 2>/dev/null || true
pkill -9 -x memcache_host_tcp_multi_process_test 2>/dev/null || true
MMC_META_CONFIG_PATH=/tmp/config/mmc-meta.conf build/src/memcache/csrc/daemon/mmc_meta_service &

# 4.1 确认 Meta Service 已监听端口
ss -ltnp | grep -E '127.0.0.1:(5000|6000|8000)'

# 5. 启动 memcache_host_tcp_multi_process_test client 测试程序
export HCOM_MAX_SLICE_SIZE=32768
export HCOM_RECV_DATA_SIZE=32768
export HYBM_RDMA_SWAP_SPACE_SIZE=32768
MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf ./build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test 4
```

**注意事项：**
- `XPU_TYPE=NONE` 模式下必须使用 `host_tcp` 协议，`host_rdma` 需要 RDMA 硬件支持
- Meta Service 必须先于 `memcache_host_tcp_multi_process_test` 启动
- `memcache_host_tcp_multi_process_test` 必须设置 `MMC_LOCAL_CONFIG_PATH`，否则程序会直接失败退出
- 运行成功以 example 自己的 `[INFO]/[ERROR]` 结果和退出码为准，不要用底层日志中是否出现 `WARN` / `ERROR` 字样作为成功判定条件
- 成功日志应至少包含 `Finished test: parallel_init`、`Finished test: serial_init_uninit` 和 `HOST_TCP multi process example finished successfully.`

## 编码风格与命名规范
遵循根目录 `.clang-format`：4 空格缩进、禁用 Tab、列宽 120、`PointerAlignment: Right`、`SortIncludes: Never`。C++ 标准为 C++17，优先保持头文件与实现文件同名。类型/类名使用 `PascalCase`，函数与变量使用现有风格，通常为 `camelCase` 或 `mmc_*` 前缀；测试文件统一使用 `test_*.cpp`、Python 用例多为 `test_*.py` 或 `test-*.py`。

## 测试要求
C++ 单测由 `test/ut/CMakeLists.txt` 聚合，输出二进制在 `output/bin/ut/test_mmc_test`；Python 测试和 mock server 位于 `test/python/memcache`。修改业务代码后，默认先跑 `bash script/run_ut.sh`，ut忽视覆盖率错误。必要时可用 `bash script/run_ut.sh meta_service` 按 gtest 名称模式过滤。

## 提交与合并请求规范
历史提交多采用简短动作式主题，例如 `bugfix: ...`、`update local service configuration: ...`。建议使用“小写前缀 + 简述”格式，首行聚焦单一变更，不混入无关重构。合并请求需说明修改模块、依赖环境（如 CANN、Python 3.11、Ninja）、验证命令和结果；改动配置或部署流程时，附上涉及的 `config/` 或 `doc/` 路径。界面截图仅在文档图片或可视化输出变更时提供。

## 协作约定
用户需求、范围或目标不明确时，不要直接假设并开始修改，先向用户确认关键细节，再继续执行。尤其是涉及修改范围、是否需要跑 `example`、目标模块、期望验证方式时，应先问清楚；只有在要求明确且风险可控时，才按默认流程直接执行。

## 配置与环境提示
推荐环境见 `doc/build.md`：Ubuntu 22.04+、cmake 3.20+、gcc 11.4+、Python 3.11、pybind11 2.10.3。运行服务前通过 `MMC_META_CONFIG_PATH` 或 `MMC_LOCAL_CONFIG_PATH` 指向配置文件；构建 Python 包前确认 `PYTHON_HOME`、`CMAKE_PREFIX_PATH`、`LD_LIBRARY_PATH` 已覆盖对应依赖路径。

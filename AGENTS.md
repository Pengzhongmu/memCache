# Repository Guidelines

## 项目结构与模块组织
核心源码位于 `src/memcache`：`csrc/` 为 C++17 实现，按 `client`、`local_service`、`meta_service`、`net`、`entities` 等子模块拆分；`include/` 与 `include/cpp/` 放公开头文件；`python/` 提供 `memcache_hybrid` 包与 `setup.py`。测试集中在 `test/ut`（GoogleTest/MockCpp 单测）和 `test/python`（Python 场景测试），示例代码在 `example/cpp`、`example/python`、`example/benchmark`。`config/` 存放 `mmc-meta.conf`、`mmc-local.conf` 模板，`script/` 存放构建、打包、UT、模糊测试脚本。`3rdparty/` 为子模块代码，除升级依赖外不要随意修改。

## 构建、测试与开发命令
先执行 `git submodule update --init --recursive` 拉齐依赖。常用命令：`bash script/build.sh DEBUG OFF OFF ON ON` 生成调试构建；`bash script/build_and_pack_run.sh --build_mode RELEASE` 产出 `output/` 下的 run 包与 wheel；`bash script/run_ut.sh` 编译并运行 C++ 单测，支持 `bash script/run_ut.sh meta_service` 按名称过滤；本地调试服务可用 `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_CPP_EXAMPLE=ON` 后执行 `cmake --build build -j`。

### XPU_TYPE=NONE 模式编译与联调（无 NPU/GPU 硬件环境）
适用于无加速卡硬件的开发环境，使用 TCP 协议进行数据传输。

```bash
# 1. cmake 配置（Release 模式，启用 C++ Example）
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DXPU_TYPE=NONE -DBUILD_CPP_EXAMPLE=ON

# 2. 编译
cmake --build build -j

# 3. 修改配置文件使用 host_tcp 协议（config/mmc-local.conf）
# 将 ock.mmc.local_service.protocol = host_rdma 改为 host_tcp
sed -i 's/ock.mmc.local_service.protocol = host_rdma/ock.mmc.local_service.protocol = host_tcp/' config/mmc-local.conf

# 4. 启动 Meta Service（终端 1）
MMC_META_CONFIG_PATH=config/mmc-meta.conf build/src/memcache/csrc/daemon/mmc_meta_service

# 5. 启动 memcache_cpp_test（终端 2）
MMC_LOCAL_CONFIG_PATH=config/mmc-local.conf build/example/cpp/memcache_cpp_test 1
```

**注意事项：**
- `XPU_TYPE=NONE` 模式下必须使用 `host_tcp` 协议，`host_rdma` 需要 RDMA 硬件支持
- Meta Service 必须先于 memcache_cpp_test 启动
- 默认端口：Meta Service `5000`，Config Store `6000`，HCOM `7000`

## 编码风格与命名规范
遵循根目录 `.clang-format`：4 空格缩进、禁用 Tab、列宽 120、`PointerAlignment: Right`、`SortIncludes: Never`。C++ 标准为 C++17，优先保持头文件与实现文件同名。类型/类名使用 `PascalCase`，函数与变量使用现有风格，通常为 `camelCase` 或 `mmc_*` 前缀；测试文件统一使用 `test_*.cpp`、Python 用例多为 `test_*.py` 或 `test-*.py`。

## 测试要求
C++ 单测由 `test/ut/CMakeLists.txt` 聚合，输出二进制在 `output/bin/ut/test_mmc_test`；Python 测试和 mock server 位于 `test/python/memcache`。修改业务代码后，默认先跑 `bash script/run_ut.sh`，必要时可用 `bash script/run_ut.sh meta_service` 按模块过滤。`run_ut.sh` 会生成 `output/coverage`，建议覆盖率参考线覆盖率不低于 70%、分支不低于 40%。

## Example 联调约定
`example` 目录下的联调用例与 `UT` 分开管理。除非用户明确要求，修改代码后不要默认执行 `example` 联调。需要联调时，按顺序执行两个用例：先启动元数据服务，再启动 client。推荐命令为：`cmake -DCMAKE_BUILD_TYPE=Debug -G Ninja -DBUILD_COMPILER=gcc -DBUILD_CPP_EXAMPLE=ON -DENABLE_PTRACER=ON -S . -B ./cmake-build-debug`，然后 `cmake --build ./cmake-build-debug -j`；先用 `MMC_META_CONFIG_PATH=config/mmc-meta.conf cmake-build-debug/src/memcache/csrc/daemon/mmc_meta_service` 拉起 MetaService，再在另一个终端执行 `MMC_LOCAL_CONFIG_PATH=config/mmc-local.conf cmake-build-debug/example/cpp/memcache_cpp_test 1` 验证本地服务。必要时先用 `ldd cmake-build-debug/src/memcache/csrc/daemon/mmc_meta_service` 和 `ldd cmake-build-debug/example/cpp/memcache_cpp_test` 检查动态库依赖。

## 提交与合并请求规范
历史提交多采用简短动作式主题，例如 `bugfix: ...`、`update local service configuration: ...`。建议使用“小写前缀 + 简述”格式，首行聚焦单一变更，不混入无关重构。合并请求需说明修改模块、依赖环境（如 CANN、Python 3.11、Ninja）、验证命令和结果；改动配置或部署流程时，附上涉及的 `config/` 或 `doc/` 路径。界面截图仅在文档图片或可视化输出变更时提供。

## 协作约定
用户需求、范围或目标不明确时，不要直接假设并开始修改，先向用户确认关键细节，再继续执行。尤其是涉及修改范围、是否需要跑 `example`、目标模块、期望验证方式时，应先问清楚；只有在要求明确且风险可控时，才按默认流程直接执行。

## 配置与环境提示
推荐环境见 `doc/build.md`：Ubuntu 22.04+、cmake 3.20+、gcc 11.4+、Python 3.11、pybind11 2.10.3。运行服务前通过 `MMC_META_CONFIG_PATH` 或 `MMC_LOCAL_CONFIG_PATH` 指向配置文件；构建 Python 包前确认 `PYTHON_HOME`、`CMAKE_PREFIX_PATH`、`LD_LIBRARY_PATH` 已覆盖对应依赖路径。

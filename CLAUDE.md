# MemCache Project

## Build & Test

```bash
# 构建 (Release)
bash script/build.sh

# 构建 (Debug, 带单测)
cmake -B build -DBUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j

# 构建 Python wheel
cmake -B build -DBUILD_PYTHON=ON
cmake --build build -j

# 运行单测
bash script/run_ut.sh

# 运行模糊测试
bash script/run_fuzz.sh

# 打包 run 包
bash script/build_and_pack_run.sh

# CI pre-commit 检查
bash script/ci-pre-commit-pr.sh
```

构建选项:
- `BUILD_TESTS=ON/OFF` — 单元测试和覆盖率
- `BUILD_PYTHON=ON/OFF` — Python pybind11 绑定
- `BUILD_CPP_EXAMPLE=ON/OFF` — C++ 示例
- `BUILD_OPEN_ABI=ON/OFF` — 控制 `_GLIBCXX_USE_CXX11_ABI`
- `ENABLE_ASAN=ON` — AddressSanitizer + UBSan
- `ENABLE_TRACE_LOG=ON` / `ENABLE_CPU_MONOTONIC=ON` / `ENABLE_PTRACER=ON`

## Architecture

MemCache 是华为 Ascend 为 LLM 推理场景设计的高性能分布式 KV-Cache 存储引擎。

### 两大组件

- **MetaService** (`src/memcache/csrc/meta_service/`, `daemon/`): 元数据 + 控制平面，管理集群内存池分配、节点加入/移除。独立进程 `mmc_meta_service`。支持单点和 K8s HA（Lease 选举）两种部署模式。
- **LocalService** (`src/memcache/csrc/local_service/`): 数据平面，作为 `.so`/`.whl` 加载到应用进程，托管实际 KV 数据的内存区域。

### 传输层 (MemFabric/ubs_io)

底层通过 `3rdparty/memfabric_hybrid` 实现多级内存/网络传输:
- `device_rdma` — Ascend A2 NPU-Direct RDMA
- `device_sdma` — Ascend A3 SDMA
- `host_rdma` / `host_urma` / `host_shm` / `host_tcp`

### 源文件结构

| 目录 | 职责 |
|---|---|
| `src/memcache/include/` | 公共 C/C++ API 头文件 |
| `src/memcache/csrc/client/` | 与 MetaService 的 TCP 通信 |
| `src/memcache/csrc/config/` | 配置解析 (`mmc-meta.conf` / `mmc-local.conf`) |
| `src/memcache/csrc/entities/` | 数据实体: blob、mem blob、对象元数据 |
| `src/memcache/csrc/meta_service/` | blob 分配、HTTP 服务、REST API、备份、指标 |
| `src/memcache/csrc/local_service/` | 本地内存提供者实现 |
| `src/memcache/csrc/ha/` | K8s Lease leader 选举 |
| `src/memcache/csrc/net/` | 网络传输引擎 |
| `src/memcache/csrc/proto/` | 自定义二进制有线协议 |
| `src/memcache/csrc/python_wrapper/` | pybind11 绑定 (`_pymmc.so`) |
| `src/memcache/csrc/under_api/` | MemFabric/ubs_io 适配层 |
| `src/memcache/python/` | Python 包分发 (`memcache-hybrid`) |

### 关键依赖 (git submodule)

- `3rdparty/memfabric_hybrid` — 核心网络传输后端
- `3rdparty/log/spdlog` — 日志 (v1.15.3)
- `3rdparty/cpp-httplib` — MetaService HTTP 服务
- `3rdparty/nlohmann/json` — JSON 解析
- `3rdparty/prometheus-cpp-lite` — 指标监控
- `test/3rdparty/googletest` — 单元测试 (v1.12.0)
- `test/3rdparty/mockcpp` — 模拟框架 (v2.7)

## Tech Stack

- **语言**: C++17, Python 3.8+, Shell
- **构建**: CMake 3.12+, Ninja (可选)
- **平台**: Ascend NPU (A2/A3), Kunpeng CPU (K5), x86/aarch64 Linux
- **容器**: Docker, Kubernetes (HA 部署清单在 `test/k8s_deploy/`)
- **代码格式**: Google 风格, 120 列, Allman 大括号 (`.clang-format`)

## Coding Conventions

- 编码规范: 见 `doc/c_cpp_naming.md`
- 类名: PascalCase (如 `MmcMetaManager`)
- 函数/变量: snake_case
- 成员变量: 以 `m_` 前缀或尾部 `_` 后缀
- 头文件保护: `#pragma once` 或 `_H` 后缀宏
- 日志: 通过 `src/memcache/csrc/log/` 中的 spdlog 包装器
- 格式化: 提交前运行 `clang-format` (pre-commit hook 已配置)

## Common Workflows

### 新增 API
1. 在 `src/memcache/include/` 中声明 C/C++ 接口
2. 在 `src/memcache/csrc/` 中实现
3. 如需暴露给 Python: 在 `src/memcache/csrc/python_wrapper/pymmc.cpp` 添加 pybind11 绑定

### 新增 MetaService RPC
1. 在 `src/memcache/csrc/proto/` 中定义消息格式
2. 在 `src/memcache/csrc/meta_service/` 中添加处理逻辑
3. 在 `src/memcache/csrc/client/` 中添加客户端调用

### 配置变更
- 默认值: `src/memcache/csrc/config/mmc_config_const.h`
- 解析逻辑: `src/memcache/csrc/config/mmc_configuration.h`
- 文档: `doc/memcache_config.md`
- 模板: `config/mmc-meta.conf`, `config/mmc-local.conf`

## Version

当前版本: 1.2.0 (`VERSION` 文件)

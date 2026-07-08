# MemCache 入职指南

> 高性能分布式 LLM 推理 KVCache 存储引擎  
> 华为昇腾团队 · 版本 1.2.0 · C++17 + Python 绑定

---

## 目录

1. [项目概述](#1-项目概述)
2. [架构层次](#2-架构层次)
3. [核心概念](#3-核心概念)
4. [引导式参观](#4-引导式参观)
5. [文件地图](#5-文件地图)
6. [复杂性热点](#6-复杂性热点)

---

## 1. 项目概述

| 属性 | 值 |
|------|-----|
| **名称** | MemCache |
| **描述** | 专为 LLM 推理/GR 推理场景设计的高性能分布式 KVCache 存储引擎 |
| **语言** | C++（核心）、Python（绑定与包）、CMake（构建）、Shell（脚本）、YAML（部署） |
| **框架** | CMake、pybind11、spdlog、cpp-httplib、nlohmann/json、prometheus-cpp-lite、Google Test |
| **许可证** | Mulan PSL v2 |
| **仓库** | https://gitcode.com/Ascend/memcache |

### 核心特性

- **基于对象的 API**：批量/非批量的 put/get/exist/remove 操作，支持 KV Block 的多层读写
- **多层缓存池**：HBM → DDR → SSD 三级缓存，通过淘汰与预取进行冷热数据交换
- **高带宽低时延**：借助 MemFabric，在昇腾硬件上实现 OneCopy 跨机跨介质直接访问（RDMA、SDMA、URMA、SHM）
- **弹性扩缩容**：LocalService 支持动态加入与移除
- **高可用**：基于 K8s Lease 的 MetaService 多活部署

### 应用场景

- 作为 vllm-ascend 的 KVCache 池后端，加速大模型推理
- 推理 PrefixCache 加速

---

## 2. 架构层次

本代码库包含 **14 个架构层次**，按职责划分为以下几类：

### 构建与配置（Build & Configuration）
CMake 构建系统文件、项目元数据、格式化与预提交配置。包含根目录 CMakeLists.txt 及所有子目录构建文件、3rdparty 依赖、VERSION、.clang-format 等。

### 公共 API（Public API）
公共 C/C++ API 头文件及其实现。用户在集成时看到的表层：
- `include/mmc.h`、`include/mmc_client.h`、`include/mmc_service.h` — C API
- `include/cpp/mmcache.h` — C++ ObjectStore 封装
- 实现文件：`csrc/mmc.cpp`、`csrc/mmcache_store.cpp`、`csrc/mmc_client.cpp`、`csrc/mmc_service.cpp`

### 公共基础设施（Common Infrastructure）
共享工具集，被所有其他模块引用：
- 线程与同步：`MmcThreadPool`、`Spinlock`、`ReadWriteLock`
- 内存管理：`MmcRef<T>` 引用计数、`MmcIntervalMap<V>` 区间映射
- 错误处理：`MmcLastError` 线程本地错误
- 日志：`SpdLogger`、`spdlogger4c` C 封装
- 配置：`Configuration`、`KVParser`、验证器/转换器
- 工具：`MmcPeriodicTask`、`UrlParser`、`IpAddressParserMgr`

### 数据模型（Data Model）
核心实体类型：
- `MmcMemBlobDesc` — 描述 blob 在媒体层级上的位置/状态
- `BlobStateMachine` — Blob 状态机管理
- `MmcMemObjMeta` — 引用计数的对象元数据
- `MmcMemBlob` — 带分布式状态的 Blob 描述符
- `MmcLookupMap` — 键→Blob 查找表
- `MmcMetaLeaseManager` — 并发读取的租约生命周期管理

### 高可用（High Availability）
基于 K8s Lease 的领导者选举、HA 状态管理、元数据恢复：
- `MmcMetaServiceLeaderElection` — C++ 通过 pybind11 的嵌入式 Python 调用 K8s API
- `meta_service_leader_election.py` — Python 端 Lease CRUD 逻辑

### 客户端层（Client Layer）
客户端 SDK 实现（whl/so 形式被应用加载）：
- `MmcClientDefault` — 中央客户端单例（Put/Get/Batch/Remove/Exist/Query）
- `MetaNetClient` — MetaService 网络客户端，带重试的 SyncCall
- `LocalGvaBlobTracker` — GVA Blob 生命周期追踪（空洞追踪、租约过期）
- `DlAclApi` — 昇腾 ACL API 动态加载

### 网络与协议（Network & Protocol）
网络传输层与协议消息定义：
- **传输**：`NetEngineAcc`（基于 ACC TCP）、`NetContextStore`、`NetLinkMap`、`NetWaitHandler`
- **协议**：`NetMsgPacker`/`NetMsgUnpacker` 序列化，`LOCAL_META_OPCODE_REQ/RESP` 操作码（Alloc、Get、Remove、Query、BlobCopy、BmRegister、Ping 等）

### 本地服务（Local Service）
节点级守护进程：
- `MmcBmProxy` — 缓冲区管理器（BM）代理（初始化/销毁/复制/put/get/注册/注销）
- `MmcLocalServiceDefault` — BM 初始化、元数据备份、blob 复制/删除、SSD UBS I/O 编排

### 元服务（Meta Service）
全局元数据管理（项目中最大的层）：
- `MmcMetaService` — 服务编排（启动/停止/资源清理）
- `MmcMetaManager` — 元数据 CRUD + 线程池调度（分配/获取/更新/删除/查询/批量操作）
- `MmcBlobAllocator` — 单段内类似 buddy 的分配器
- `MmcGlobalAllocator` — 跨段/跨层分配，多级驱逐（HBM→DRAM→SSD）
- `MmcLocalityStrategy` — 亲和性放置策略
- `MetaNetServer` — TCP 协议消息分发处理
- `MmcHttpServer` — 基于 cpp-httplib 的 REST API（指标、容量、HA 状态）
- `MmcRestApiFacade` — REST 业务逻辑
- `MmcMetaMetricManager` — Prometheus 指标（计数+延迟）
- `MmcMetaGvaIndex` — GVA 段注册 + 写追踪
- `MmcMetaServiceProcess` — 生命周期管理器（配置加载/日志/信号处理/HA 选举）

### 存储后端（Storage Backends）
通过 dlopen/dlsym 动态加载的低级库：
- `MFSmemApi` — `libmf_smem`（MemFabric 共享内存，BM 数据操作）
- `DlUbsioApi` / `MmcUbsIoProxy` — `libubsio_kvc`（SSD 本地存储）

### Python 绑定（Python Bindings）
pybind11 C++/Python 桥接：
- `pymmc.cpp` — 暴露 `DistributedObjectStore`、`MetaService`、`MetaConfig`、`LocalConfig`、`KeyInfo`、`ReplicateConfig`
- `memcache_hybrid/` — pip 可安装包；`setup.py` 构建包含 `.so` 的 wheel
- `meta_service_leader_election.py` — Python K8s Lease 领导者选举（被 C++ 调用）

### 测试基础设施（Test Infrastructure）
Google Test 架构：
- 模拟库：`acl_stub`（CANN）、`mf_stub`（MemFabric）、`meta_net_stub`、`http_server_stub`、`ubsio`、`mf_smem`
- 关键测试：`test_mmc_client`、`test_meta_manager`、`test_meta_service_process`、`test_three_tier_cache`、`test_rest_api_facade`、`test_mmc_meta_net`
- Python 集成测试：`test_mmc_malloc.py`
- 覆盖率要求：行覆盖率 70% / 分支覆盖率 40%

### 部署（Deployment）
K8s 配置与开发环境：
- `mmc-meta.conf` / `mmc-local.conf` — 运行时配置（URL、TLS、DRAM/HBM 大小、驱逐阈值）
- K8s 清单：StatefulSet、RBAC、ClusterIP Service、Lease 锁
- `.devcontainer/` — 可复现的构建环境

### 文档与脚本（Documentation & Scripts）
完整 API 参考（C、C++、Python、RESTful）、安装指南、安全声明、构建/CI/模糊测试/性能脚本。

---

## 3. 核心概念

### 3.1 双层服务架构

系统分为两个协作的服务：

- **MetaService**（全局）：管理整个集群的内存池空间。处理 LocalService 注册、对象元数据 CRUD、跨层驱逐/回暖、领导者选举。可独立进程运行（Python API 或 `mmc_meta_service` 二进制文件）。
- **LocalService**（每个节点）：作为应用加载的嵌入式库（whl/so）。既是**客户端**（暴露 API）又是**内存提供者**（贡献本地 HBM/DRAM/SSD 到全局池）。

### 3.2 Blob 状态机

每个 `MmcMemBlob` 遵循以下状态：
```
NONE → ALLOCATED → READABLE → REMOVING → NONE
```
- 租约防止在读取时过早回收
- 空洞追踪处理部分写入

### 3.3 多级缓存（HBM → DRAM → SSD）

数据从最快（HBM）流转到最慢（SSD）：
- `MmcGlobalAllocator` 在当前层级已满时触发驱逐到下一层
- `MmcLocalityStrategy` 放置 blob 时考虑亲和性（同一 rank、相同介质）
- `MmcMetaContainerLRU` 按介质维护 LRU 列表用于驱逐
- 回暖（通过 `MmcMetaManager.RewarmBlob`）将热数据从慢层迁回快层

### 3.4 网络协议

基于二进制 TCP 消息的自定义协议：
- 操作码：`ALLOC`、`BATCH_ALLOC`、`GET`、`BATCH_GET`、`UPDATE`、`REMOVE`、`QUERY`、`BM_REGISTER`、`BLOB_COPY`、`BLOB_DELETE`、`PING`
- 序列化：`NetMsgPacker`/`NetMsgUnpacker`
- 传输：ACC TCP 引擎，支持同步阻塞调用和异步发送

### 3.5 OneCopy 数据访问

借助 MemFabric 的 smem（共享内存）BM，MemCache 支持：
- **D2RH**（设备到远程主机）
- **RH2D**（远程主机到设备）
- **SHM**（同一节点共享内存）
- **SDMA**（A3 上的设备 DMA）
- **URMA**（A5/k 上的统一 RDMA）

无需 CPU 中转数据——直接硬件路径实现高带宽低延迟。

### 3.6 Python 领导者选举（HA）

C++ `MmcMetaServiceLeaderElection` 启动嵌入式 Python 解释器。Python 代码使用 `kubernetes` 客户端的 `CoordinationV1Api` 管理 Lease 对象，支持：
- 续租
- 领导者状态检查
- 多副本故障切换

---

## 4. 引导式参观

### 第 1 步：项目概览与架构
从 `doc/source/memcache_architecture.png` 的架构图和 `doc/install_run.md` / `doc/install_whl.md` 的安装指南开始。理解双层分割（MetaService ↔ LocalService）和多层缓存池。

### 第 2 步：构建系统（CMake）
查看 `CMakeLists.txt`（C++17、v1.2.0、编译标志、选项）。跟踪 `src/memcache/csrc/CMakeLists.txt` 的构建目标：`mmc_objects` → `mmc_static` / `mmc_shared` → `_pymmc`（模块）+ `mmc_meta_service`（可执行文件）。

### 第 3 步：公共 API 头文件
`include/` 目录定义公共接口。`mmc.h` + `mmc_def.h` = C API（setup/init/put/get/remove/exist/batch）。`mmc_client.h` = 客户端函数。`mmc_service.h` = 服务生命周期。`cpp/mmcache.h` = C++ ObjectStore 类。

### 第 4 步：客户端实现
`MmcClientDefault` 是主客户端单例。追踪控制流：分配 RPC → 数据传输 → 状态更新。`MetaNetClient::SyncCall` 处理网络重试。`LocalGvaBlobTracker` 管理 GVA blob 生命周期。

### 第 5 步：数据模型
`entities/` 目录定义内核数据结构。`MmcMemBlobDesc` + `BlobStateMachine` + `MmcMemBlob` + `MmcMemObjMeta` + `MmcLookupMap`。理解 blob 如何被分配、状态转换、租约管理和查找。

### 第 6 步：元服务与守护进程
`mmc_daemon.cpp`（入口点）→ `MmcMetaServiceProcess::MainForExecutable()`。`meta_service/` 包含完整编排：`MmcMetaManager`（CRUD）、`MmcBlobAllocator`（空间）、`MmcGlobalAllocator`（驱逐）。HTTP 服务器暴露 REST 端点。

### 第 7 步：网络与协议
`net/`：基于 ACC TCP 的 `NetEngineAcc`，含上下文存储、链路映射、等待句柄。`proto/`：用于所有 RPC 操作的消息序列化。追踪从客户端 SyncCall 到引擎调度到处理器分发的消息流。

### 第 8 步：Python 绑定与包
`pymmc.cpp` 通过 pybind11 将 C++ 暴露给 Python。包 `memcache_hybrid`（setup.py 构建 wheel）提供 `DistributedObjectStore`、`MetaService`、配置类型和领导者选举。这是 vllm-ascend 集成的接口。

### 第 9 步：测试基础设施
Google Test 框架，含模拟库（CANN、MemFabric、MetaNet、UBSIO、HTTP）。关键测试涵盖客户端操作、元数据管理、集成、REST API 和协议序列化。`run_ut.sh` 强制覆盖率 70%/40%。

### 第 10 步：部署与配置
运行时配置（`mmc-meta.conf`、`mmc-local.conf`）设置大小、阈值和通信参数。K8s 清单定义带 Lease 锁的活跃/备份 pod。Devcontainer 提供可复现的构建环境。

---

## 5. 文件地图

### 源码根目录
| 路径 | 用途 |
|------|------|
| `CMakeLists.txt` | 根构建定义（C++17、选项、子目录） |
| `VERSION` | `1.2.0` |
| `config/mmc-meta.conf` | MetaService 运行时配置 |
| `config/mmc-local.conf` | LocalService 运行时配置 |

### src/memcache/include/ — 公共 API
| 路径 | 用途 |
|------|------|
| `mmc.h` | 主 C API：setup、init、uninit、日志 |
| `mmc_client.h` | C 客户端 API：put、get、remove、exist、batch |
| `mmc_service.h` | C 服务 API：meta/local start、stop |
| `mmc_def.h` | 类型定义：配置结构体、枚举 |
| `cpp/mmcache.h` | C++ ObjectStore 抽象接口 |

### src/memcache/csrc/ — 核心实现
| 路径 | 用途 |
|------|------|
| `mmc.cpp` | C setup/init 实现 |
| `mmcache_store.cpp/h` | C++ ObjectStore 实现（MmcacheStore） |
| `mmc_client.cpp` | C 客户端 API 实现 |
| `mmc_service.cpp` | C 服务 API 实现 |

### client/ — 客户端
| 路径 | 用途 |
|------|------|
| `mmc_client_default.cpp/h` | 主客户端单例（1127 行） |
| `mmc_meta_net_client.cpp/h` | MetaService 网络客户端（1052 行） |
| `mmc_client_local_gva_blob_tracker.cpp/h` | GVA blob 生命周期追踪 |
| `dl_acl_api.cpp/h` | 昇腾 ACL API 动态加载 |

### meta_service/ — 元服务（最大模块）
| 路径 | 用途 |
|------|------|
| `mmc_meta_manager.cpp/h` | 元数据 CRUD + 线程池（1104 行） |
| `mmc_meta_net_server.cpp/h` | TCP 协议服务器（1262 行） |
| `mmc_blob_allocator.cpp/h` | 单段分配器（545 行） |
| `mmc_global_allocator.cpp/h` | 跨段分配 + 驱逐 |
| `mmc_meta_service.cpp/h` | 服务编排 |
| `mmc_meta_service_process.cpp/h` | 生命周期管理 |
| `mmc_http_server.cpp/h` | REST API 服务器（440 行） |
| `mmc_rest_api_facade.cpp/h` | REST 业务逻辑 |
| `mmc_meta_metric_manager.cpp/h` | Prometheus 指标 |
| `mmc_locality_strategy.cpp/h` | 放置策略 |
| `mmc_meta_gva_index.cpp/h` | GVA 段追踪 |
| `mmc_meta_container_lru.cpp` | 按介质 LRU 容器 |

### local_service/ — 节点守护进程
| 路径 | 用途 |
|------|------|
| `mmc_local_service_default.cpp/h` | BM 代理编排（631 行） |
| `mmc_bm_proxy.cpp/h` | 缓冲区管理器代理 |

### entities/ — 数据模型
| 路径 | 用途 |
|------|------|
| `mmc_mem_blob.cpp/h` | 内存 blob（211 行实现） |
| `mmc_mem_obj_meta.cpp/h` | 对象元数据 |
| `mmc_blob_state.cpp/h` | Blob 状态机 |
| `mmc_meta_lease_manager.cpp/h` | 读取租约管理 |
| `mmc_lookup_map.h` | 分片并发哈希映射 |

### net/ + proto/ — 网络与协议
| 路径 | 用途 |
|------|------|
| `mmc_net_engine.h` | 抽象网络引擎接口 |
| `acc_links_impl/mmc_net_engine_acc.cpp/h` | ACC TCP 引擎实现 |
| `mmc_msg_client_meta.cpp/h` | 所有 RPC 消息结构体 |
| `mmc_msg_packer.h` | 二进制序列化/反序列化 |

### under_api/ — 后端封装
| 路径 | 用途 |
|------|------|
| `mf_smem/smem_bm_api.cpp/h` | MemFabric 共享内存 BM 动态加载（1280 行） |
| `ubs_io/mmc_ubs_io_proxy.cpp/h` | SSD I/O 代理 |
| `ubs_io/dl_ubsio_api.cpp/h` | UBS I/O 库动态加载 |

### ha/ — 高可用
| 路径 | 用途 |
|------|------|
| `mmc_leader_election.cpp/h` | C++ K8s 领导者选举（通过 Python） |

### daemon/ — 入口点
| 路径 | 用途 |
|------|------|
| `mmc_daemon.cpp` | `main()` 函数 |

### python/ — Python 包
| 路径 | 用途 |
|------|------|
| `setup.py` | Wheel 构建 |
| `memcache_hybrid/__init__.py` | 包导入 + 加载 `.so` |
| `memcache_hybrid/meta_service_leader_election.py` | K8s Lease 领导者选举 |

### test/ — 测试
| 路径 | 用途 |
|------|------|
| `ut/mock/cann/acl_stub.cpp` | CANN ACL API 模拟（510 行） |
| `ut/mock/memfabric/mf_stub.cpp` | MemFabric 模拟 |
| `ut/mock/meta_net/meta_net_stub.cpp` | MetaNet 模拟 |
| `ut/testcase/.../test_mmc_meta_net.cpp` | MetaNet 测试（924 行） |
| `ut/testcase/.../test_mmc_client.cpp` | 客户端测试 |
| `ut/testcase/.../test_mmc_meta_manager.cpp` | 元管理器测试 |
| `ut/testcase/.../test_three_tier_cache.cpp` | 三级缓存集成测试 |

---

## 6. 复杂性热点

基于节点大小与代码复杂度，以下是新开发者应谨慎接近的区域：

| 文件 | 行数 | 区域 |
|------|------|------|
| `mmc_meta_net_server.cpp` | 1,262 | 协议分发、多消息处理、错误处理 |
| `smem_bm_api.cpp` | 1,280 | 动态库加载、函数指针包装、跨平台兼容 |
| `mmc_client_default.cpp` | 1,127 | 客户端 API 实现、分配器编排、批量操作 |
| `mmc_meta_manager.cpp` | 1,104 | 元数据 CRUD + 线程池 + 驱逐 + 回暖 |
| `mmc_meta_net_client.cpp` | 1,052 | 网络客户端重试、反向通道、链路中断处理 |
| `mmc_client_local_gva_blob_tracker.cpp` | 456 | Blob 生命周期、空洞追踪、租约管理 |
| `mmc_http_server.cpp` | 440 | REST 路由、JSON 序列化、Prometheus 格式化 |
| `mmc_msg_client_meta.cpp` | 477 | 全部 15+ 种消息类型的序列化 |

### 开发提示

1. **从测试开始**：查看每个组件的模拟库和测试。`test/ut/mock/` 展示如何在没有真实硬件的条件下使用模拟 CANN/MemFabric 环境。
2. **理解数据流**：跟踪 `Put`：客户端 → MetaNetClient（分配 RPC）→ MmcMetaManager（分配记录）→ MmcBmProxy（数据传输）→ LocalGvaBlobTracker（状态更新）。
3. **构建和运行**：使用 `script/build.sh` 或 CMake 构建。`BUILD_PYTHON=ON` 启用 Python 绑定。使用 `script/run_ut.sh` 运行单元测试。
4. **调试**：启用 `ENABLE_TRACE_LOG` 或使用 spdlog 进行跟踪级日志记录。使用 `ENABLE_ASAN` 检测内存问题。
5. **主要依赖**：熟悉 MemFabric 的共享内存 BM API（libmf_smem），因为它是所有数据传输的底层基础。

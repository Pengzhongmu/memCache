# MemFabric_Hybrid 代码调用逻辑分析

## 📋 项目概述

MemFabric_Hybrid 是一款开源内存池化软件，面向昇腾超节点和服务器，提供：
- **多节点异构设备内存池化**：将DRAM和显存(HBM)池化，提供全局统一的内存访问能力
- **高性能跨机跨介质直接访问**：支持D2RH、RH2D、RH2H等内存直接访问（OneCopy）
- **多种传输路径**：支持Device UB、Device RoCE、Host RoCE、Host UB等

## 🏗️ 架构分层

```
┌─────────────────────────────────────────────────────────────┐
│                    应用层 (Application)                      │
│  C API (smem_bm.h)  |  Python API (memfabric_hybrid)       │
└─────────────────────────────────────────────────────────────┘
                            │
                            ▼
┌─────────────────────────────────────────────────────────────┐
│              语义与接口层 (SMEM - Semantic Layer)            │
│  - smem_bm: Big Memory API                                  │
│  - smem_trans: Transfer API                                 │
│  - smem_shm: Share Memory API                               │
└─────────────────────────────────────────────────────────────┘
                            │
                            ▼
┌─────────────────────────────────────────────────────────────┐
│        内存管理与访问层 (HYBM - Hybrid Big Memory)          │
│  - Global Memory Management: GVA全局编排、页表映射          │
│  - Data Operation: xcopy实现，驱动xDMA/LD/ST               │
│  - Transport Management: 链接管理(QP、Jetty)                │
└─────────────────────────────────────────────────────────────┘
                            │
                            ▼
┌─────────────────────────────────────────────────────────────┐
│              内部通信层 (ACC_LINKS)                          │
│  - 进程间控制命令通信 (基于Host TCP)                        │
│  - Config Store: 配置存储服务                               │
└─────────────────────────────────────────────────────────────┘
                            │
                            ▼
┌─────────────────────────────────────────────────────────────┐
│                   硬件驱动层                                  │
│  - Device RDMA / Host RDMA                                  │
│  - SDMA / MTE                                               │
│  - Device UB / Host UB                                      │
└─────────────────────────────────────────────────────────────┘
```

## 🔄 核心调用流程

### 1. 初始化流程

#### Big Memory (BM) 初始化

```cpp
// 步骤1: 初始化运行环境
smem_init(0);

// 步骤2: 创建Config Store (可选，用于多进程协调)
smem_create_config_store("tcp://0.0.0.0:10005");

// 步骤3: 初始化Big Memory库
smem_bm_config_t config;
smem_bm_config_init(&config);
config.rankId = rankId;  // 指定rank ID，或使用autoRanking
smem_bm_init("tcp://0.0.0.0:10005", worldSize, deviceId, &config);

// 步骤4: 创建Big Memory对象
smem_bm_t handle = smem_bm_create(
    id,                    // Big Memory对象ID
    memberSize,           // 参与成员数
    SMEMB_DATA_OP_DEVICE_RDMA,  // 数据操作类型
    localDRAMSize,         // 本地DRAM大小
    localHBMSize,         // 本地HBM大小
    0                     // flags
);

// 步骤5: 加入全局内存空间
smem_bm_join(handle, 0);
```

**调用链：**
```
smem_bm_init()
  └─> smem_init()  // 初始化smem环境
      └─> hybm_init()  // 初始化hybm核心库
          └─> 初始化驱动、传输层等

smem_bm_create()
  └─> hybm_create_entity()  // 创建内存实体
      └─> MemEntityFactory::GetOrCreateEngine()
          └─> MemEntityDefault::Initialize()
              ├─> 初始化内存管理
              ├─> 初始化数据传输层
              └─> 初始化传输管理器

smem_bm_join()
  └─> hybm_reserve_mem_space()  // 预留虚拟内存空间
      └─> 建立与其他节点的连接
      └─> 交换内存映射信息
```

### 2. 数据拷贝流程

#### 基本数据拷贝

```cpp
// 获取GVA地址
void* local_host = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_HOST, rankId);
void* remote_host = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_HOST, peerRankId);
void* local_dev = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_DEVICE, rankId);

// 执行数据拷贝
smem_copy_params params = {
    .src = local_host,      // 源地址
    .dest = remote_host,    // 目标地址
    .dataSize = size        // 数据大小
};

// 拷贝类型：
// SMEMB_COPY_L2G: Local HBM -> Global Memory
// SMEMB_COPY_G2L: Global Memory -> Local HBM
// SMEMB_COPY_H2G: Local DRAM -> Global Memory
// SMEMB_COPY_G2H: Global Memory -> Local DRAM
// SMEMB_COPY_G2G: Global Memory -> Global Memory
smem_bm_copy(handle, &params, SMEMB_COPY_G2G, 0);
```

**调用链：**
```
smem_bm_copy()
  └─> SmemBmEntry::DataCopy()
      └─> TransToHybmDirection()  // 转换拷贝方向
          └─> hybm_data_copy()  // 调用hybm层
              └─> MemEntityDefault::CopyData()
                  ├─> 判断拷贝方向 (Local/Global, Device/Host)
                  ├─> 选择数据操作器 (SDMA/RDMA/MTE)
                  │   ├─> sdmaDataOperator_->DataCopy()  // SDMA路径
                  │   ├─> devRdmaDataOperator_->DataCopy()  // Device RDMA路径
                  │   └─> hostRdmaDataOperator_->DataCopy()  // Host RDMA路径
                  └─> 执行实际的数据传输
```

#### 批量数据拷贝

```cpp
smem_batch_copy_params batch_params = {
    .sources = srcArray,        // 源地址数组
    .destinations = dstArray,   // 目标地址数组
    .dataSizes = sizeArray,     // 大小数组
    .batchSize = count          // 批量数量
};
smem_bm_copy_batch(handle, &batch_params, SMEMB_COPY_G2G, 0);
```

### 3. 内存管理流程

#### 获取GVA地址

```cpp
// 获取指定rank的GVA地址
void* gva_ptr = smem_bm_ptr_by_mem_type(
    handle,
    SMEM_MEM_TYPE_HOST,    // 或 SMEM_MEM_TYPE_DEVICE
    peerRankId            // 目标rank ID
);
```

**GVA (Global Virtual Address) 特点：**
- 所有进程的GVA起始地址一致
- GVA按线性排布且一致
- 通过GVA可以直接访问远程内存

#### 内存注册

```cpp
// 注册用户内存（用于SDMA/RDMA）
smem_bm_register_user_mem(handle, addr, size);

// 取消注册
smem_bm_unregister_user_mem(handle, addr);
```

## 📁 核心文件结构

### SMEM层 (语义与接口层)

```
src/smem/
├── include/
│   └── host/
│       ├── smem.h              # 基础接口
│       ├── smem_bm.h           # Big Memory API
│       ├── smem_trans.h        # Transfer API
│       └── smem_shm.h          # Share Memory API
├── csrc/
│   ├── smem.cpp                # smem基础实现
│   ├── smem_bm/
│   │   ├── smem_bm_entry.cpp   # BM入口实现
│   │   └── smem_bm.cpp         # BM核心逻辑
│   ├── smem_trans/              # Transfer实现
│   └── smem_shm/                # SHM实现
└── python/
    └── memfabric_hybrid/        # Python API封装
```

### HYBM层 (内存管理与访问层)

```
src/hybm/
├── include/
│   ├── hybm.h                   # 基础接口
│   ├── hybm_big_mem.h          # Big Memory接口
│   └── hybm_data_op.h           # 数据操作接口
├── csrc/
│   ├── hybm_entry.cpp           # 入口实现
│   ├── entity/
│   │   └── hybm_entity_default.cpp  # 内存实体实现
│   ├── data_operation/           # 数据操作实现
│   │   ├── device/              # Device侧操作
│   │   └── host/                # Host侧操作
│   ├── transport/                # 传输层实现
│   │   ├── rdma/                # RDMA实现
│   │   └── ub/                  # UB实现
│   └── mm/                       # 内存管理
│       └── gva_manager.cpp      # GVA管理器
```

### ACC_LINKS层 (内部通信层)

```
src/acc_links/
├── include/
│   ├── acc_tcp_server.h         # TCP服务器
│   └── acc_tcp_link.h           # TCP链接
└── csrc/
    ├── acc_tcp_server.cpp       # 服务器实现
    ├── acc_tcp_listener.cpp     # 监听器
    └── acc_tcp_worker.cpp       # 工作线程
```

## 💡 使用示例

### C++ 示例：Big Memory基本使用

```cpp
#include "smem.h"
#include "smem_bm.h"
#include "acl/acl.h"

int main() {
    // 1. 初始化ACL环境
    aclInit(nullptr);
    aclrtSetDevice(0);
    
    // 2. 初始化MemFabric
    smem_init(0);
    
    smem_bm_config_t config;
    smem_bm_config_init(&config);
    config.rankId = 0;  // 当前rank ID
    config.autoRanking = false;
    
    // 初始化Big Memory (假设有2个节点)
    smem_bm_init("tcp://0.0.0.0:10005", 2, 0, &config);
    
    // 3. 创建Big Memory对象
    uint64_t dramSize = 4ULL * 1024 * 1024 * 1024;  // 4GB
    uint64_t hbmSize = 4ULL * 1024 * 1024 * 1024;    // 4GB
    
    smem_bm_t handle = smem_bm_create(
        0,                                    // id
        2,                                    // memberSize
        SMEMB_DATA_OP_DEVICE_RDMA,           // dataOpType
        dramSize,                             // localDRAMSize
        hbmSize,                              // localHBMSize
        0                                     // flags
    );
    
    // 4. 加入全局内存空间
    smem_bm_join(handle, 0);
    
    // 5. 获取GVA地址
    void* local_host = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_HOST, 0);
    void* remote_host = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_HOST, 1);
    void* local_dev = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_DEVICE, 0);
    
    // 6. 数据拷贝示例
    size_t dataSize = 1024 * 1024;  // 1MB
    
    // 示例1: 从本地DRAM拷贝到全局内存
    void* local_buffer = malloc(dataSize);
    memset(local_buffer, 0xAA, dataSize);
    
    smem_copy_params params1 = {
        .src = local_buffer,
        .dest = local_host,
        .dataSize = dataSize
    };
    smem_bm_copy(handle, &params1, SMEMB_COPY_H2G, 0);
    
    // 示例2: 从全局内存拷贝到远程节点
    smem_copy_params params2 = {
        .src = local_host,
        .dest = remote_host,
        .dataSize = dataSize
    };
    smem_bm_copy(handle, &params2, SMEMB_COPY_G2G, 0);
    
    // 示例3: 从全局内存拷贝到本地HBM
    void* hbm_buffer = nullptr;
    // ... 分配HBM内存 ...
    smem_copy_params params3 = {
        .src = remote_host,
        .dest = hbm_buffer,
        .dataSize = dataSize
    };
    smem_bm_copy(handle, &params3, SMEMB_COPY_G2L, 0);
    
    // 7. 清理
    smem_bm_leave(handle, 0);
    smem_bm_destroy(handle);
    smem_bm_uninit(0);
    smem_uninit();
    
    return 0;
}
```

### Python 示例

```python
import memfabric_hybrid as mf
import acl

# 1. 初始化ACL
acl.init()
acl.rt.set_device(0)

# 2. 初始化Big Memory
mf.initialize("tcp://0.0.0.0:10005", worldSize=2, deviceId=0)

# 3. 创建Big Memory对象
bm = mf.bm.create(
    id=0,
    localDRAMSize=4 * 1024 * 1024 * 1024,  # 4GB
    localHBMSize=4 * 1024 * 1024 * 1024,    # 4GB
    dataOpType=mf.bm.SMEMB_DATA_OP_DEVICE_RDMA
)

# 4. 加入全局内存空间
bm.join()

# 5. 获取GVA地址
local_host = bm.get_ptr_by_rank(rankId=0, memType=mf.bm.SMEM_MEM_TYPE_HOST)
remote_host = bm.get_ptr_by_rank(rankId=1, memType=mf.bm.SMEM_MEM_TYPE_HOST)

# 6. 数据拷贝
data = b"test data" * 1024
bm.copy_data(
    src=local_host,
    dest=remote_host,
    size=len(data),
    type=mf.bm.SMEMB_COPY_G2G
)

# 7. 清理
bm.leave()
mf.uninitialize()
```

## 🔗 与 MemCache 的交互关系

### 架构关系图

```
┌─────────────────────────────────────────────────────────────┐
│                    MemCache 应用层                           │
│  - mmcc_put(key, buf, options)                              │
│  - mmcc_get(key, buf)                                       │
│  - mmcc_remove(key)                                         │
└─────────────────────────────────────────────────────────────┘
                            │
                            ▼
┌─────────────────────────────────────────────────────────────┐
│              MemCache 客户端层 (MmcClientDefault)            │
│  - 元数据管理 (与MetaService通信)                           │
│  - 内存池代理 (MmcBmProxy)                                  │
└─────────────────────────────────────────────────────────────┘
                            │
        ┌───────────────────┴───────────────────┐
        │                                       │
        ▼                                       ▼
┌──────────────────────┐          ┌──────────────────────┐
│   MetaService        │          │   MmcBmProxy         │
│  (元数据管理)         │          │  (内存池代理)         │
│                      │          │                      │
│ - 内存空间分配        │          │ - 封装MemFabric API  │
│ - LocalService管理    │          │ - smem_bm_copy调用   │
└──────────────────────┘          └──────────────────────┘
                                          │
                                          ▼
                          ┌──────────────────────────┐
                          │   MemFabric_Hybrid      │
                          │   (底层传输引擎)         │
                          │                         │
                          │ - smem_bm_copy()        │
                          │ - hybm_data_copy()      │
                          │ - RDMA/SDMA/MTE         │
                          └──────────────────────────┘
```

### 关键交互点

#### 1. MemCache 如何使用 MemFabric

**在 `MmcBmProxy` 中的调用：**

```cpp
// 文件: src/memcache/csrc/local_service/mmc_bm_proxy.cpp

// Put操作：将数据写入内存池
Result MmcBmProxy::Put(const mmc_buffer* buf, uint64_t bmAddr, uint64_t size) {
    // 根据buffer类型选择拷贝方向
    smem_bm_copy_type type = buf->type == MEDIA_DRAM 
        ? SMEMB_COPY_H2G  // DRAM -> Global
        : SMEMB_COPY_L2G; // HBM -> Global
    
    smem_copy_params params = {
        (void*)(buf->addr + buf->offset),  // 源地址
        (void*)bmAddr,                     // 目标GVA地址
        buf->len                           // 数据大小
    };
    
    // 调用MemFabric进行数据传输
    return smem_bm_copy(handle_, &params, type, ASYNC_COPY_FLAG);
}

// Get操作：从内存池读取数据
Result MmcBmProxy::Get(const mmc_buffer* buf, uint64_t bmAddr, uint64_t size) {
    // 根据buffer类型选择拷贝方向
    smem_bm_copy_type type = buf->type == MEDIA_DRAM 
        ? SMEMB_COPY_G2H  // Global -> DRAM
        : SMEMB_COPY_G2L; // Global -> HBM
    
    smem_copy_params params = {
        (void*)bmAddr,                     // 源GVA地址
        (void*)(buf->addr + buf->offset),  // 目标地址
        buf->len                           // 数据大小
    };
    
    // 调用MemFabric进行数据传输
    return smem_bm_copy(handle_, &params, type, ASYNC_COPY_FLAG);
}
```

#### 2. 完整的数据流

**Put操作流程：**

```
用户调用 mmcc_put(key, buf, options)
  │
  ▼
MmcClientDefault::Put()
  │
  ├─> [步骤1] 向MetaService申请内存空间
  │   └─> metaNetClient_->SyncCall(AllocRequest)
  │       └─> MetaService返回blob位置信息 (rank, addr, size, mediaType)
  │
  ├─> [步骤2] 通过MemFabric写入数据
  │   └─> bmProxy_->BatchPut(bufArr, blob)
  │       └─> MmcBmProxy::Put()
  │           └─> smem_bm_copy(handle, &params, SMEMB_COPY_H2G/L2G, flags)
  │               └─> MemFabric传输层执行实际的数据传输
  │                   └─> 直接写入目标LocalService的内存池
  │
  └─> [步骤3] 更新MetaService写入状态
      └─> metaNetClient_->SyncCall(UpdateRequest)
```

**Get操作流程：**

```
用户调用 mmcc_get(key, buf)
  │
  ▼
MmcClientDefault::Get()
  │
  ├─> [步骤1] 向MetaService查询key信息
  │   └─> metaNetClient_->SyncCall(QueryRequest)
  │       └─> MetaService返回blob位置信息
  │
  └─> [步骤2] 通过MemFabric读取数据
      └─> bmProxy_->BatchGet(bufArr, blob)
          └─> MmcBmProxy::Get()
              └─> smem_bm_copy(handle, &params, SMEMB_COPY_G2H/G2L, flags)
                  └─> MemFabric传输层执行实际的数据传输
                      └─> 直接从目标LocalService的内存池读取
```

#### 3. 关键数据结构映射

**MemCache的buffer结构：**

```cpp
typedef struct {
    uint64_t addr;      // 内存地址
    uint32_t type;      // MEDIA_HBM 或 MEDIA_DRAM
    uint32_t offset;    // 偏移量
    uint64_t len;       // 长度
} mmc_buffer;
```

**MemFabric的拷贝参数：**

```cpp
typedef struct {
    void *src;          // 源地址
    void *dest;         // 目标地址
    uint64_t dataSize;  // 数据大小
} smem_copy_params;
```

**映射关系：**
- `mmc_buffer.addr + offset` → `smem_copy_params.src/dest`
- `mmc_buffer.type` → `smem_bm_copy_type` (MEDIA_DRAM→H2G/G2H, MEDIA_HBM→L2G/G2L)
- `mmc_buffer.len` → `smem_copy_params.dataSize`

#### 4. 初始化依赖关系

**MemCache初始化时对MemFabric的依赖：**

```cpp
// MemCache的LocalService启动流程
mmcs_local_service_start()
  │
  ├─> InitBm()  // 初始化内存池
  │   └─> smem_bm_init()  // 调用MemFabric初始化
  │       └─> smem_bm_create()  // 创建Big Memory对象
  │           └─> smem_bm_join()  // 加入全局内存空间
  │
  └─> RegisterBm()  // 注册到MetaService
      └─> 将MemFabric的rank信息注册到MetaService
```

#### 5. 数据传输路径选择

MemCache通过MemFabric可以使用的传输路径：

| 拷贝方向 | MemCache Buffer类型 | MemFabric Copy类型 | 传输路径 |
|---------|-------------------|-------------------|---------|
| 写入内存池 | MEDIA_DRAM | SMEMB_COPY_H2G | Host RDMA / Device RDMA |
| 写入内存池 | MEDIA_HBM | SMEMB_COPY_L2G | Device RDMA / SDMA |
| 从内存池读取 | MEDIA_DRAM | SMEMB_COPY_G2H | Host RDMA / Device RDMA |
| 从内存池读取 | MEDIA_HBM | SMEMB_COPY_G2L | Device RDMA / SDMA |

**MemFabric内部会根据以下因素选择最优路径：**
- 硬件支持情况（A2/A3/K5）
- 数据操作类型配置（SDMA/Device RDMA/Host RDMA）
- 源和目标位置（Local/Remote, Device/Host）

## 🎯 二次开发指南

### 1. 扩展新的传输路径

如果需要添加新的传输路径（如新的DMA引擎），需要：

**步骤1：实现数据操作器**

```cpp
// 在 src/hybm/csrc/data_operation/ 下创建新的操作器
class NewDataOperator : public DataOperator {
public:
    Result DataCopy(hybm_copy_params &params, 
                    hybm_data_copy_direction direction,
                    ExtOptions &options) override;
};
```

**步骤2：在实体中注册**

```cpp
// 在 hybm_entity_default.cpp 中
if (options_.bmDataOpType & HYBM_DOP_TYPE_NEW_OP) {
    newDataOperator_ = std::make_shared<NewDataOperator>();
    newDataOperator_->Initialize(...);
}
```

### 2. 添加新的API接口

**步骤1：在SMEM层添加接口**

```cpp
// 在 src/smem/include/host/smem_bm.h 中添加
int32_t smem_bm_new_feature(smem_bm_t handle, ...);
```

**步骤2：实现接口**

```cpp
// 在 src/smem/csrc/smem_bm/smem_bm.cpp 中实现
SMEM_API int32_t smem_bm_new_feature(smem_bm_t handle, ...) {
    // 实现逻辑
    return entry->NewFeature(...);
}
```

**步骤3：调用HYBM层**

```cpp
// 在 SmemBmEntry 中实现
Result SmemBmEntry::NewFeature(...) {
    return hybm_new_feature(entity_, ...);
}
```

### 3. 自定义内存分配策略

可以修改 `src/hybm/csrc/mm/gva_manager.cpp` 中的内存分配逻辑，实现自定义的分配策略。

### 4. 性能优化建议

1. **使用批量拷贝**：对于多个小数据块，使用 `smem_bm_copy_batch` 而不是多次调用 `smem_bm_copy`
2. **异步拷贝**：使用 `ASYNC_COPY_FLAG` 标志进行异步拷贝，提高并发性
3. **内存注册**：对于频繁访问的内存，使用 `smem_bm_register_user_mem` 提前注册
4. **选择合适的传输路径**：根据硬件特性选择SDMA/Device RDMA/Host RDMA

## 📊 关键设计模式

### 1. 工厂模式
- `MemEntityFactory`：管理内存实体的创建和生命周期
- `DataOperatorFactory`：管理数据操作器的创建

### 2. 策略模式
- 不同的数据操作器（SDMA/RDMA/MTE）实现相同的接口，可以动态选择

### 3. 代理模式
- `MmcBmProxy` 在MemCache中代理MemFabric的API调用

### 4. 单例模式
- `SmemBmEntryManager`：管理Big Memory对象的单例
- `MemEntityFactory`：内存实体工厂单例

## 🔍 调试技巧

### 1. 日志设置

```cpp
// 设置日志级别
smem_set_log_level(0);  // 0:debug, 1:info, 2:warn, 3:error

// 设置自定义日志函数
smem_set_extern_logger(custom_logger);
```

### 2. 错误处理

```cpp
int32_t ret = smem_bm_copy(handle, &params, type, flags);
if (ret != 0) {
    const char* err_msg = smem_get_last_err_msg();
    // 处理错误
}
```

### 3. 性能分析

可以使用 `smem_bm_wait()` 等待异步操作完成，并测量时间。

## 📚 参考资源

- [API文档](./doc/API.md)
- [Python API文档](./doc/pythonAPI.md)
- [特性介绍](./doc/feature.md)
- [示例代码](./example/examples.md)
- [MemCache调用流程分析](../memcache/CALL_FLOW.md)

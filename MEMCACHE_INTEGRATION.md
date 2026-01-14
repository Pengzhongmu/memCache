# MemFabric 与 MemCache 集成交互分析

## 🎯 概述

本文档详细分析 MemFabric_Hybrid 与 MemCache 两个项目的配合使用关系，帮助开发者理解它们如何协同工作。

## 📊 架构关系

### 整体架构图

```
┌─────────────────────────────────────────────────────────────┐
│                    应用层 (Application)                      │
│  例如：vLLM、大模型推理、KV Cache存储                        │
└─────────────────────────────────────────────────────────────┘
                            │
                            ▼
┌─────────────────────────────────────────────────────────────┐
│                  MemCache 层                                │
│  ┌──────────────────────────────────────────────────────┐  │
│  │  Client API                                           │  │
│  │  - mmcc_put(key, buf, options)                       │  │
│  │  - mmcc_get(key, buf)                                │  │
│  │  - mmcc_remove(key)                                  │  │
│  └──────────────────────────────────────────────────────┘  │
│  ┌──────────────────────────────────────────────────────┐  │
│  │  MmcClientDefault (客户端实现)                        │  │
│  │  - 元数据管理 (MetaService通信)                       │  │
│  │  - 内存池代理 (MmcBmProxy)                            │  │
│  └──────────────────────────────────────────────────────┘  │
│  ┌──────────────────────────────────────────────────────┐  │
│  │  MetaService (元数据服务)                             │  │
│  │  - 内存空间分配                                        │  │
│  │  - LocalService管理                                   │  │
│  │  - Key-Value元数据管理                                │  │
│  └──────────────────────────────────────────────────────┘  │
│  ┌──────────────────────────────────────────────────────┐  │
│  │  LocalService (本地服务)                              │  │
│  │  - 提供内存池空间                                      │  │
│  │  - MmcBmProxy (封装MemFabric)                         │  │
│  └──────────────────────────────────────────────────────┘  │
└─────────────────────────────────────────────────────────────┘
                            │
                            ▼
┌─────────────────────────────────────────────────────────────┐
│              MemFabric_Hybrid 层                           │
│  ┌──────────────────────────────────────────────────────┐  │
│  │  SMEM API (语义层)                                    │  │
│  │  - smem_bm_init/create/join                          │  │
│  │  - smem_bm_copy (核心数据传输接口)                    │  │
│  └──────────────────────────────────────────────────────┘  │
│  ┌──────────────────────────────────────────────────────┐  │
│  │  HYBM (内存管理与访问层)                              │  │
│  │  - Global Memory Management                          │  │
│  │  - Data Operation (xcopy)                            │  │
│  │  - Transport Management                              │  │
│  └──────────────────────────────────────────────────────┘  │
│  ┌──────────────────────────────────────────────────────┐  │
│  │  硬件传输层                                           │  │
│  │  - Device RDMA / Host RDMA                          │  │
│  │  - SDMA / MTE                                        │  │
│  │  - Device UB / Host UB                              │  │
│  └──────────────────────────────────────────────────────┘  │
└─────────────────────────────────────────────────────────────┘
```

## 🔑 关键交互点

### 1. 初始化阶段的交互

#### MemCache LocalService 启动流程

```cpp
// 文件位置: src/memcache/csrc/local_service/mmc_local_service_default.cpp

mmcs_local_service_start()
  │
  ├─> InitBm()  // 初始化Big Memory
  │   │
  │   ├─> smem_init(0)  // 初始化MemFabric环境
  │   │
  │   ├─> smem_create_config_store(configStoreUrl)  // 创建配置存储
  │   │
  │   ├─> smem_bm_config_init(&config)  // 初始化配置
  │   │   config.rankId = rankId;
  │   │   config.dataOpType = SMEMB_DATA_OP_DEVICE_RDMA;
  │   │
  │   ├─> smem_bm_init(storeUrl, worldSize, deviceId, &config)
  │   │   └─> 内部调用 hybm_init() 初始化HYBM层
  │   │
  │   ├─> smem_bm_create(id, memberSize, dataOpType, 
  │   │                  localDRAMSize, localHBMSize, flags)
  │   │   └─> 创建内存实体，分配本地内存
  │   │
  │   └─> smem_bm_join(handle, flags)
  │       └─> 加入全局内存空间，建立与其他节点的连接
  │
  └─> RegisterBm()  // 注册到MetaService
      └─> 将MemFabric的rank信息、内存大小等信息注册到MetaService
```

**关键点：**
- MemCache的LocalService负责启动和管理MemFabric的内存池
- MemFabric提供底层的内存池化和传输能力
- MetaService管理所有LocalService的元数据

### 2. Put操作的完整交互流程

#### 时序图

```
Client          MetaService        LocalService(rank0)  LocalService(rank1)  MemFabric
  │                 │                      │                    │                │
  │--AllocRequest-->│                      │                    │                │
  │  (key, size)     │                      │                    │                │
  │                 │--选择rank1--------->│                    │                │
  │                 │                      │                    │                │
  │<--AllocResponse-│                      │                    │                │
  │  (rank=1, addr,  │                      │                    │                │
  │   size, media)   │                      │                    │                │
  │                 │                      │                    │                │
  │--直接写入数据----┼----------------------┼------------------->│                │
  │  (通过GVA地址)   │                      │                    │                │
  │                 │                      │                    │--smem_bm_copy->│
  │                 │                      │                    │  (H2G/L2G)     │
  │                 │                      │                    │                │
  │                 │                      │                    │<--数据传输完成--│
  │                 │                      │                    │                │
  │--UpdateRequest-->│                      │                    │                │
  │  (写入完成)       │                      │                    │                │
  │<--UpdateResponse│                      │                    │                │
```

#### 代码调用链

```cpp
// === 用户调用 ===
mmcc_put("my_key", &buf, options, 0);

// === MemCache Client层 ===
// 文件: src/memcache/csrc/client/mmc_client_default.cpp
MmcClientDefault::Put(key, buf, options)
  │
  ├─> PrePutHandle()  // 准备分配请求
  │   ├─> 确定mediaType (HBM/DRAM)
  │   ├─> 构建AllocOptions
  │   └─> 设置副本数和偏好rank
  │
  ├─> metaNetClient_->SyncCall(AllocRequest)  // 向MetaService申请空间
  │   │
  │   └─> MetaService处理
  │       ├─> MmcMetaManager::Allocate()
  │       ├─> 选择LocalService (根据策略选择rank)
  │       ├─> 分配内存块 (blob)
  │       └─> 返回AllocResponse
  │           └─> 包含: rank=1, addr=0x1000, size=1024, mediaType=DRAM
  │
  ├─> bmProxy_->BatchPut(bufArr, blob)  // 写入数据到内存池
  │   │
  │   └─> MmcBmProxy::Put(buf, bmAddr, size)
  │       │
  │       └─> smem_bm_copy(handle_, &params, type, flags)
  │           │  // 文件: src/memcache/csrc/local_service/mmc_bm_proxy.cpp
  │           │  // type = (buf->type == MEDIA_DRAM) ? SMEMB_COPY_H2G : SMEMB_COPY_L2G
  │           │
  │           └─> MemFabric执行实际传输
  │               // 文件: src/smem/csrc/smem_bm/smem_bm_entry.cpp
  │               SmemBmEntry::DataCopy()
  │                 └─> hybm_data_copy(entity_, &copyParams, direction, stream, flags)
  │                     // 文件: src/hybm/csrc/entity/hybm_entity_default.cpp
  │                     MemEntityDefault::CopyData()
  │                       ├─> 判断拷贝方向
  │                       ├─> 选择数据操作器 (SDMA/RDMA)
  │                       └─> 执行数据传输 (OneCopy，零拷贝)
  │
  └─> metaNetClient_->SyncCall(UpdateRequest)  // 更新MetaService状态
      └─> MetaService更新blob状态为WRITE_OK
```

### 3. Get操作的完整交互流程

#### 时序图

```
Client          MetaService        LocalService(rank1)  MemFabric
  │                 │                      │                │
  │--QueryRequest-->│                      │                │
  │  (key)           │                      │                │
  │                 │--查找key------------>│                │
  │<--QueryResponse-│                      │                │
  │  (rank=1, addr,  │                      │                │
  │   size, media)   │                      │                │
  │                 │                      │                │
  │--直接读取数据----┼---------------------->│                │
  │  (通过GVA地址)   │                      │                │
  │                 │                      │--smem_bm_copy->│
  │                 │                      │  (G2H/G2L)     │
  │                 │                      │                │
  │<--数据返回--------┼----------------------│                │
  │                 │                      │<--数据传输完成--│
```

#### 代码调用链

```cpp
// === 用户调用 ===
mmcc_get("my_key", &buf, 0);

// === MemCache Client层 ===
MmcClientDefault::Get(key, buf, flags)
  │
  ├─> metaNetClient_->SyncCall(QueryRequest)  // 查询key信息
  │   │
  │   └─> MetaService处理
  │       ├─> MmcMetaManager::Query()
  │       ├─> 查找key对应的blobs
  │       └─> 返回QueryResponse
  │           └─> 包含: rank=1, addr=0x1000, size=1024, mediaType=DRAM
  │
  └─> bmProxy_->BatchGet(bufArr, blob)  // 从内存池读取数据
      │
      └─> MmcBmProxy::Get(buf, bmAddr, size)
          │
          └─> smem_bm_copy(handle_, &params, type, flags)
              │  // type = (buf->type == MEDIA_DRAM) ? SMEMB_COPY_G2H : SMEMB_COPY_G2L
              │
              └─> MemFabric执行实际传输
                  └─> 直接从rank1的内存池读取数据到本地buffer
```

## 🔍 关键数据结构映射

### MemCache的Buffer结构

```cpp
// 文件: src/memcache/include/mmc_client.h
typedef struct {
    uint64_t addr;      // 内存地址（本地HBM或DRAM）
    uint32_t type;      // MEDIA_HBM 或 MEDIA_DRAM
    uint32_t offset;    // 偏移量
    uint64_t len;       // 数据长度
} mmc_buffer;
```

### MemFabric的拷贝参数

```cpp
// 文件: src/smem/include/host/smem_bm_def.h
typedef struct {
    void *src;          // 源地址（GVA或本地地址）
    void *dest;          // 目标地址（GVA或本地地址）
    uint64_t dataSize;  // 数据大小
} smem_copy_params;
```

### 映射关系

```cpp
// MmcBmProxy::Put 中的映射
smem_copy_params params = {
    .src = (void*)(buf->addr + buf->offset),  // MemCache buffer地址
    .dest = (void*)bmAddr,                      // MemFabric GVA地址
    .dataSize = buf->len                        // 数据大小
};

// 拷贝类型映射
smem_bm_copy_type type = (buf->type == MEDIA_DRAM) 
    ? SMEMB_COPY_H2G  // DRAM -> Global
    : SMEMB_COPY_L2G; // HBM -> Global
```

## 📋 数据传输路径选择

### MemCache到MemFabric的路径映射

| MemCache操作 | Buffer类型 | MemFabric Copy类型 | 传输路径 | 说明 |
|------------|-----------|------------------|---------|------|
| Put | MEDIA_DRAM | SMEMB_COPY_H2G | Host RDMA / Device RDMA | 本地DRAM → 全局内存池 |
| Put | MEDIA_HBM | SMEMB_COPY_L2G | Device RDMA / SDMA | 本地HBM → 全局内存池 |
| Get | MEDIA_DRAM | SMEMB_COPY_G2H | Host RDMA / Device RDMA | 全局内存池 → 本地DRAM |
| Get | MEDIA_HBM | SMEMB_COPY_G2L | Device RDMA / SDMA | 全局内存池 → 本地HBM |

### MemFabric内部路径选择逻辑

```cpp
// 文件: src/hybm/csrc/entity/hybm_entity_default.cpp
MemEntityDefault::CopyData()
  │
  ├─> 判断拷贝方向 (Local/Global, Device/Host)
  │
  ├─> 根据配置选择数据操作器
  │   ├─> 如果配置了SDMA且支持 → sdmaDataOperator_->DataCopy()
  │   ├─> 如果配置了Device RDMA → devRdmaDataOperator_->DataCopy()
  │   └─> 如果配置了Host RDMA → hostRdmaDataOperator_->DataCopy()
  │
  └─> 执行实际的数据传输
```

**路径选择优先级：**
1. SDMA（如果支持且配置）
2. Device RDMA（如果支持且配置）
3. Host RDMA（如果支持且配置）

## 🔧 集成关键代码位置

### MemCache侧

1. **内存池初始化**
   - `src/memcache/csrc/local_service/mmc_local_service_default.cpp::InitBm()`
   - 调用 `smem_bm_init()` 和 `smem_bm_create()`

2. **数据传输封装**
   - `src/memcache/csrc/local_service/mmc_bm_proxy.cpp`
   - `MmcBmProxy::Put()` - 封装 `smem_bm_copy()` 写入数据
   - `MmcBmProxy::Get()` - 封装 `smem_bm_copy()` 读取数据

3. **GVA地址获取**
   - `src/memcache/csrc/local_service/mmc_bm_proxy.cpp::GetBmAddr()`
   - 调用 `smem_bm_ptr_by_mem_type()` 获取GVA地址

### MemFabric侧

1. **API入口**
   - `src/smem/include/host/smem_bm.h` - Big Memory API定义
   - `src/smem/csrc/smem_bm/smem_bm.cpp` - API实现

2. **核心传输逻辑**
   - `src/hybm/csrc/entity/hybm_entity_default.cpp::CopyData()` - 数据拷贝核心逻辑
   - `src/hybm/csrc/data_operation/` - 各种数据操作器实现

3. **传输层**
   - `src/hybm/csrc/transport/rdma/` - RDMA传输实现
   - `src/hybm/csrc/transport/ub/` - UB传输实现

## 💡 最佳实践

### 1. 初始化顺序

```cpp
// 正确的初始化顺序：
// 1. 先启动MetaService（独立进程或Python API）
// 2. 初始化MemCache Client（会启动LocalService）
//    - LocalService内部会初始化MemFabric
// 3. 使用MemCache API进行操作
```

### 2. 内存类型选择

```cpp
// 根据使用场景选择：
// - MEDIA_HBM: 高性能，适合频繁访问的KV Cache
// - MEDIA_DRAM: 容量大，适合大对象存储

mmc_put_options options = {
    .mediaType = MEDIA_HBM,  // 或 MEDIA_DRAM
    .replicaNum = 1
};
```

### 3. 批量操作优化

```cpp
// MemCache内部已经使用批量操作优化
// MmcBmProxy::BatchPut() 和 BatchGet() 内部调用
// smem_bm_copy_batch() 进行批量传输
```

### 4. 异步操作

```cpp
// MemCache内部使用异步拷贝提高性能
// MmcBmProxy::Put() 使用 ASYNC_COPY_FLAG
smem_bm_copy(handle_, &params, type, ASYNC_COPY_FLAG);
```

## 🐛 调试技巧

### 1. 查看MemFabric日志

```cpp
// 在MemCache初始化前设置
smem_set_log_level(0);  // 0:debug, 1:info, 2:warn, 3:error
```

### 2. 检查GVA地址

```cpp
// 在MmcBmProxy中添加日志
void* gva = smem_bm_ptr_by_mem_type(handle_, memType, rankId);
LOG_INFO("GVA address: " << gva << " for rank " << rankId);
```

### 3. 验证数据传输

```cpp
// 在smem_bm_copy前后添加日志
LOG_INFO("Copying " << size << " bytes from " << src << " to " << dest);
int ret = smem_bm_copy(handle_, &params, type, flags);
LOG_INFO("Copy result: " << ret);
```

## 📚 相关文档

- [MemFabric代码分析](./CODE_ANALYSIS.md)
- [MemFabric快速入门](./QUICK_START.md)
- [MemCache调用流程](../memcache/CALL_FLOW.md)
- [MemCache代码分析](../memcache/CODE_ANALYSIS.md)

## 🎯 总结

**MemFabric与MemCache的关系：**

1. **MemFabric是底层传输引擎**
   - 提供内存池化和高性能数据传输能力
   - 对上层应用透明，隐藏硬件复杂性

2. **MemCache是应用层框架**
   - 提供KV存储语义（put/get/remove）
   - 管理元数据和数据分布
   - 使用MemFabric进行实际的数据传输

3. **协同工作**
   - MemCache负责业务逻辑和元数据管理
   - MemFabric负责底层数据传输和内存池化
   - 两者通过 `smem_bm_copy()` 接口连接

4. **关键接口**
   - `smem_bm_init()` - 初始化
   - `smem_bm_create()` - 创建内存池
   - `smem_bm_join()` - 加入全局空间
   - `smem_bm_copy()` - 数据传输（核心接口）
   - `smem_bm_ptr_by_mem_type()` - 获取GVA地址

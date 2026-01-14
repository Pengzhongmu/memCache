# MemCache 代码框架与调用逻辑分析

## 📋 项目概述

MemCache 是一个针对LLM推理、GR推理场景设计的高性能分布式KVCache存储引擎，主要特性：
- 基于对象操作的API（put/get/exist/remove）
- 支持多副本
- 高带宽低时延（基于MemFabric）
- 支持动态扩缩容
- HA能力（MetaService多活）

## 🏗️ 架构组件

### 核心组件

```
┌─────────────────────────────────────────────────────────────┐
│                     应用层 (Application)                     │
│  C API (mmc.h)  |  C++ API (mmcache.h)  |  Python API     │
└─────────────────────────────────────────────────────────────┘
                            │
                            ▼
┌─────────────────────────────────────────────────────────────┐
│                   客户端层 (Client Layer)                    │
│              MmcClientDefault (mmc_client_default)          │
│  - 提供put/get/remove/exist等操作接口                       │
│  - 与MetaService通信进行元数据管理                           │
│  - 通过BmProxy进行实际数据读写                               │
└─────────────────────────────────────────────────────────────┘
                            │
        ┌───────────────────┴───────────────────┐
        │                                       │
        ▼                                       ▼
┌──────────────────────┐          ┌──────────────────────┐
│   MetaService        │          │   LocalService       │
│  (元数据服务)         │          │   (本地服务)          │
│                      │          │                      │
│ - 内存池空间分配      │◄────────►│ - 提供内存池空间      │
│ - LocalService管理    │          │ - 处理数据读写       │
│ - 元数据管理          │          │ - 注册到MetaService  │
│ - 支持HA模式          │          │ - BmProxy管理        │
└──────────────────────┘          └──────────────────────┘
        │                                       │
        └───────────────────┬───────────────────┘
                            ▼
                    ┌──────────────┐
                    │   MemFabric   │
                    │  (底层传输)   │
                    │ - RDMA/SDMA   │
                    │ - 跨机跨介质   │
                    └──────────────┘
```

## 🔄 调用流程分析

### 1. 初始化流程

#### C API初始化 (`mmc_init`)

```cpp
mmc_init(config)
  │
  ├─> 加载配置文件 (MMC_LOCAL_CONF_PATH)
  │   └─> ClientConfig::LoadFromFile()
  │
  ├─> 验证配置
  │   └─> ClientConfig::ValidateConf()
  │
  ├─> 启动LocalService (如果initBm=true)
  │   └─> mmcs_local_service_start()
  │       ├─> InitBm() - 初始化内存池
  │       ├─> 创建MetaNetClient - 连接MetaService
  │       └─> RegisterBm() - 注册到MetaService
  │
  └─> 初始化Client
      └─> mmcc_init()
          └─> MmcClientDefault::Start()
              ├─> 创建MetaNetClient
              ├─> 初始化BmProxy
              └─> 连接MetaService
```

#### C++ API初始化 (`ObjectStore::Init`)

```cpp
ObjectStore::CreateObjectStore()
  └─> new MmcacheStore()
      └─> mmc_init(config)
```

### 2. Put操作流程

#### 完整调用链

```
用户调用
  │
  ├─ C API: mmcc_put(key, buf, options, flags)
  │  └─> MmcClientDefault::Put()
  │
  ├─ C++ API: ObjectStore::PutFrom()
  │  └─> mmcc_put()
  │
  └─ Python API: DistributedObjectStore.put()
     └─> ObjectStore::PutFrom()
```

#### Put操作详细流程

```
MmcClientDefault::Put(key, buf, options)
  │
  ├─> PrePutHandle() - 准备分配请求
  │   ├─> 设置mediaType (HBM/DRAM)
  │   ├─> 构建AllocOptions
  │   └─> 设置副本数和偏好rank
  │
  ├─> 向MetaService发送AllocRequest
  │   └─> metaNetClient_->SyncCall(AllocRequest, AllocResponse)
  │       │
  │       └─> MetaService处理
  │           ├─> MmcMetaManager::Allocate()
  │           ├─> 选择LocalService和内存位置
  │           └─> 返回blob描述信息
  │
  ├─> 遍历返回的blobs，执行数据写入
  │   └─> bmProxy_->BatchPut(bufArr, blob)
  │       │
  │       └─> MmcBmProxy::Put()
  │           └─> smem_bm_copy() - 通过MemFabric写入
  │               ├─> SMEMB_COPY_L2G (HBM -> Global)
  │               └─> SMEMB_COPY_H2G (DRAM -> Global)
  │
  └─> 更新MetaService写入状态
      └─> metaNetClient_->SyncCall(UpdateRequest)
```

**关键数据结构：**

```cpp
// 分配请求
AllocRequest {
    string key;
    AllocOptions options;  // size, numBlobs, mediaType, preferredRank
    uint64_t operateId;
}

// 分配响应
AllocResponse {
    Result result_;
    vector<MmcMemBlobDesc> blobs_;  // blob位置信息
    uint32_t numBlobs_;
}

// Blob描述
MmcMemBlobDesc {
    uint32_t rank_;        // LocalService rank
    uint32_t mediaType_;   // HBM/DRAM
    uint64_t addr_;        // 内存地址
    uint64_t size_;        // 大小
}
```

### 3. Get操作流程

```
MmcClientDefault::Get(key, buf, flags)
  │
  ├─> 向MetaService查询key信息
  │   └─> metaNetClient_->SyncCall(QueryRequest)
  │       └─> MetaService返回blob位置信息
  │
  ├─> 根据blob信息读取数据
  │   └─> bmProxy_->BatchGet(bufArr, blob)
  │       └─> MmcBmProxy::Get()
  │           └─> smem_bm_copy() - 通过MemFabric读取
  │               ├─> SMEMB_COPY_G2L (Global -> HBM)
  │               └─> SMEMB_COPY_G2H (Global -> DRAM)
  │
  └─> 返回数据到用户buffer
```

### 4. Remove操作流程

```
MmcClientDefault::Remove(key, flags)
  │
  ├─> 向MetaService发送RemoveRequest
  │   └─> metaNetClient_->SyncCall(RemoveRequest)
  │       └─> MetaService处理
  │           ├─> 查找key对应的blobs
  │           ├─> 标记为删除
  │           └─> 释放内存空间
  │
  └─> 返回结果
```

## 📁 核心文件结构

### API层
- `src/memcache/include/mmc.h` - C API入口
- `src/memcache/include/mmc_client.h` - C客户端API
- `src/memcache/include/cpp/mmcache.h` - C++ API
- `src/memcache/python/memcache_hybrid/` - Python API

### 客户端实现
- `src/memcache/csrc/mmc.cpp` - C API实现
- `src/memcache/csrc/mmc_client.cpp` - C客户端API实现
- `src/memcache/csrc/client/mmc_client_default.cpp` - 客户端核心逻辑
- `src/memcache/csrc/mmcache_store.cpp` - C++ API实现

### 服务端实现
- `src/memcache/csrc/local_service/mmc_local_service_default.cpp` - LocalService实现
- `src/memcache/csrc/local_service/mmc_bm_proxy.cpp` - 内存池代理
- `src/memcache/csrc/meta_service/mmc_meta_service.cpp` - MetaService实现
- `src/memcache/csrc/meta_service/mmc_meta_manager.cpp` - 元数据管理
- `src/memcache/csrc/meta_service/mmc_meta_net_server.cpp` - MetaService网络服务

### 网络通信
- `src/memcache/csrc/client/mmc_meta_net_client.cpp` - 客户端到MetaService通信
- `src/memcache/csrc/net/` - 网络层实现

### 实体管理
- `src/memcache/csrc/entities/mmc_mem_blob.cpp` - Blob实体
- `src/memcache/csrc/entities/mmc_blob_state.cpp` - Blob状态管理

## 💡 使用示例

### C API示例

```c
#include "mmc.h"
#include "mmc_client.h"

int main() {
    // 1. 初始化
    mmc_init_config config = {
        .deviceId = 0,
        .initBm = true  // 启动LocalService
    };
    mmc_init(&config);
    
    // 2. Put操作
    char key[] = "test_key";
    char data[1024] = "test data";
    mmc_buffer buf = {
        .addr = (uint64_t)data,
        .type = MEDIA_DRAM,  // 或 MEDIA_HBM
        .offset = 0,
        .len = 1024
    };
    mmc_put_options options = {
        .replicaNum = 1,
        .mediaType = MEDIA_DRAM
    };
    mmcc_put(key, &buf, options, 0);
    
    // 3. Get操作
    char read_buf[1024];
    mmc_buffer read_buffer = {
        .addr = (uint64_t)read_buf,
        .type = MEDIA_DRAM,
        .offset = 0,
        .len = 1024
    };
    mmcc_get(key, &read_buffer, 0);
    
    // 4. 查询
    mmc_data_info info;
    mmcc_query(key, &info, 0);
    
    // 5. 删除
    mmcc_remove(key, 0);
    
    // 6. 清理
    mmc_uninit();
    return 0;
}
```

### C++ API示例

```cpp
#include "mmcache.h"
using namespace ock::mmc;

int main() {
    // 1. 创建ObjectStore
    auto store = ObjectStore::CreateObjectStore();
    
    // 2. 初始化
    store->Init(0, true);  // deviceId=0, initBm=true
    
    // 3. Put操作
    char data[1024] = "test data";
    ReplicateConfig repConfig;
    repConfig.replicaNum = 1;
    store->PutFrom("test_key", data, 1024, 3, repConfig);
    
    // 4. Get操作
    char read_buf[1024];
    store->GetInto("test_key", read_buf, 1024, 2);
    
    // 5. 查询信息
    KeyInfo info = store->GetKeyInfo("test_key");
    std::cout << info.ToString() << std::endl;
    
    // 6. 检查存在性
    int exist = store->IsExist("test_key");
    
    // 7. 删除
    store->Remove("test_key");
    
    // 8. 清理
    store->TearDown();
    return 0;
}
```

### Python API示例

```python
from memcache_hybrid import DistributedObjectStore
import acl

# 1. 初始化ACL
acl.init()
count, ret = acl.rt.get_device_count()
acl.rt.set_device(count - 1)

# 2. 创建并初始化ObjectStore
store = DistributedObjectStore()
store.init(count - 1)

# 3. Put操作
key = "test_key"
data = b"test data"
store.put(key, data)

# 4. Get操作
retrieved_data = store.get(key)

# 5. 查询信息
key_info = store.get_key_info(key)
print(key_info)

# 6. 检查存在性
exist = store.is_exist(key)

# 7. 删除
store.remove(key)

# 8. 清理
store.close()
```

## 🔍 关键设计点

### 1. 单例模式
- `MmcClientDefault` 使用单例模式，通过 `RegisterInstance()` 和 `GetInstance()` 管理
- `mmc_init` 中也有全局初始化标志 `mmcInit`

### 2. 内存管理
- 使用 `MmcBmProxy` 封装底层MemFabric的内存池操作
- 支持HBM和DRAM两种介质
- 通过 `smem_bm_copy` 实现零拷贝数据传输

### 3. 元数据管理
- MetaService负责全局元数据管理
- 支持多副本（通过 `replicaNum` 配置）
- 支持偏好rank（通过 `preferredLocalServiceIDs` 配置）

### 4. 网络通信
- 使用 `MetaNetClient` 进行客户端到MetaService的RPC通信
- 支持同步和异步调用
- 使用 `SyncCall` 进行同步RPC调用

### 5. 错误处理
- 统一的错误码定义（`MMC_OK`, `MMC_ERROR`, `MMC_INVALID_PARAM`等）
- 使用 `MMC_RETURN_ERROR` 宏进行错误检查和返回

## 📊 数据流图

### Put操作数据流

```
用户Buffer (HBM/DRAM)
    │
    ▼
MmcClientDefault::Put()
    │
    ├─> MetaService (AllocRequest) ──> 返回blob位置
    │
    └─> BmProxy::Put()
        │
        └─> MemFabric (smem_bm_copy)
            │
            └─> 目标LocalService的内存池
                │
                └─> 更新MetaService状态
```

### Get操作数据流

```
MetaService (QueryRequest)
    │
    └─> 返回blob位置信息
        │
        ▼
MmcClientDefault::Get()
    │
    └─> BmProxy::Get()
        │
        └─> MemFabric (smem_bm_copy)
            │
            └─> 从目标LocalService读取
                │
                └─> 用户Buffer (HBM/DRAM)
```

## 🎯 总结

MemCache的核心设计思路：
1. **分层架构**：API层 → 客户端层 → 服务层 → 传输层
2. **职责分离**：MetaService管理元数据，LocalService提供存储空间
3. **高性能**：基于MemFabric实现零拷贝跨机跨介质访问
4. **易用性**：提供C/C++/Python多语言API
5. **可扩展**：支持动态扩缩容和多副本

关键调用路径：
- **初始化**：`mmc_init` → `mmcs_local_service_start` + `mmcc_init`
- **Put**：`mmcc_put` → `MmcClientDefault::Put` → `MetaService::Allocate` → `BmProxy::Put`
- **Get**：`mmcc_get` → `MmcClientDefault::Get` → `MetaService::Query` → `BmProxy::Get`
- **Remove**：`mmcc_remove` → `MmcClientDefault::Remove` → `MetaService::Remove`

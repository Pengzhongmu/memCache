# MemCache 调用流程图

## 🚀 快速开始 - 调用流程概览

### 1. 初始化流程

```
应用启动
  │
  ├─> mmc_init(config)
  │   │
  │   ├─> 加载配置文件 (mmc-local.conf)
  │   │
  │   ├─> 启动LocalService (可选)
  │   │   └─> mmcs_local_service_start()
  │   │       ├─> InitBm() - 初始化内存池
  │   │       ├─> 创建MetaNetClient
  │   │       └─> RegisterBm() - 注册到MetaService
  │   │
  │   └─> 初始化Client
  │       └─> mmcc_init()
  │           └─> MmcClientDefault::Start()
  │               ├─> 创建MetaNetClient (连接MetaService)
  │               └─> 初始化BmProxy (内存池代理)
  │
  └─> 初始化完成，可以使用API
```

### 2. Put操作完整流程

```
用户调用: mmcc_put(key, buf, options)
  │
  ▼
MmcClientDefault::Put()
  │
  ├─> [步骤1] 准备分配请求
  │   └─> PrePutHandle()
  │       ├─> 确定mediaType (HBM/DRAM)
  │       ├─> 构建AllocOptions
  │       └─> 设置副本数和偏好rank
  │
  ├─> [步骤2] 向MetaService申请内存空间
  │   └─> metaNetClient_->SyncCall(AllocRequest)
  │       │
  │       └─> MetaService处理
  │           ├─> MmcMetaManager::Allocate()
  │           ├─> 选择LocalService (根据策略)
  │           ├─> 分配内存块 (blob)
  │           └─> 返回AllocResponse
  │               └─> 包含blob位置信息 (rank, addr, size, mediaType)
  │
  ├─> [步骤3] 写入数据到内存池
  │   └─> 遍历每个blob
  │       └─> bmProxy_->BatchPut(bufArr, blob)
  │           │
  │           └─> MmcBmProxy::Put()
  │               └─> smem_bm_copy()
  │                   ├─> 类型: SMEMB_COPY_L2G (HBM -> Global)
  │                   └─> 类型: SMEMB_COPY_H2G (DRAM -> Global)
  │                       │
  │                       └─> MemFabric传输层
  │                           └─> 直接写入目标LocalService内存
  │
  └─> [步骤4] 更新MetaService写入状态
      └─> metaNetClient_->SyncCall(UpdateRequest)
          └─> MetaService更新blob状态为WRITE_OK
```

**时序图：**
```
Client          MetaService        LocalService
  │                 │                  │
  │--AllocRequest--->│                  │
  │                 │--选择rank-------->│
  │                 │<--返回blob信息----│
  │<--AllocResponse--│                  │
  │                 │                  │
  │--直接写入数据----┼------------------>│
  │                 │                  │
  │--UpdateRequest-->│                  │
  │<--UpdateResponse│                  │
```

### 3. Get操作完整流程

```
用户调用: mmcc_get(key, buf)
  │
  ▼
MmcClientDefault::Get()
  │
  ├─> [步骤1] 查询key的元数据信息
  │   └─> metaNetClient_->SyncCall(QueryRequest)
  │       │
  │       └─> MetaService处理
  │           ├─> MmcMetaManager::Query()
  │           ├─> 查找key对应的blobs
  │           └─> 返回QueryResponse
  │               └─> 包含blob位置信息
  │
  ├─> [步骤2] 从内存池读取数据
  │   └─> bmProxy_->BatchGet(bufArr, blob)
  │       │
  │       └─> MmcBmProxy::Get()
  │           └─> smem_bm_copy()
  │               ├─> 类型: SMEMB_COPY_G2L (Global -> HBM)
  │               └─> 类型: SMEMB_COPY_G2H (Global -> DRAM)
  │                   │
  │                   └─> MemFabric传输层
  │                       └─> 直接从目标LocalService读取
  │
  └─> [步骤3] 返回数据到用户buffer
```

**时序图：**
```
Client          MetaService        LocalService
  │                 │                  │
  │--QueryRequest--->│                  │
  │                 │--查找key-------->│
  │<--QueryResponse--│                  │
  │                 │                  │
  │--直接读取数据----┼------------------>│
  │<--数据返回--------┼------------------│
```

### 4. Remove操作流程

```
用户调用: mmcc_remove(key)
  │
  ▼
MmcClientDefault::Remove()
  │
  └─> metaNetClient_->SyncCall(RemoveRequest)
      │
      └─> MetaService处理
          ├─> MmcMetaManager::Remove()
          ├─> 查找key对应的blobs
          ├─> 标记为删除
          └─> 释放内存空间
              └─> 返回RemoveResponse
```

## 🔑 关键组件交互

### Client ↔ MetaService 交互

```
┌─────────────┐                    ┌──────────────┐
│   Client    │                    │ MetaService  │
│             │                    │              │
│ - Put/Get   │◄──RPC通信─────────►│ - 元数据管理  │
│ - Remove    │                    │ - 空间分配    │
│ - Query     │                    │ - 副本管理    │
└─────────────┘                    └──────────────┘
```

**通信协议：**
- `AllocRequest/Response` - 分配请求/响应
- `QueryRequest/Response` - 查询请求/响应
- `RemoveRequest/Response` - 删除请求/响应
- `UpdateRequest/Response` - 更新请求/响应

### Client ↔ LocalService 交互

```
┌─────────────┐                    ┌──────────────┐
│   Client    │                    │ LocalService │
│             │                    │              │
│ - BmProxy   │◄──MemFabric───────►│ - 内存池     │
│             │   (零拷贝)         │ - 数据存储   │
└─────────────┘                    └──────────────┘
```

**传输类型：**
- `SMEMB_COPY_L2G` - HBM到全局内存
- `SMEMB_COPY_G2L` - 全局内存到HBM
- `SMEMB_COPY_H2G` - DRAM到全局内存
- `SMEMB_COPY_G2H` - 全局内存到DRAM

## 📝 代码调用链

### Put操作调用链

```
mmcc_put()
  └─> MmcClientDefault::Put(const char*, mmc_buffer*, ...)
      └─> MmcClientDefault::Put(string, MmcBufferArray, ...)
          ├─> PrePutHandle() - 准备请求
          ├─> metaNetClient_->SyncCall(AllocRequest) - 申请空间
          ├─> bmProxy_->BatchPut() - 写入数据
          │   └─> MmcBmProxy::Put()
          │       └─> smem_bm_copy() - MemFabric传输
          └─> metaNetClient_->SyncCall(UpdateRequest) - 更新状态
```

### Get操作调用链

```
mmcc_get()
  └─> MmcClientDefault::Get(const char*, mmc_buffer*, ...)
      └─> MmcClientDefault::Get(string, MmcBufferArray, ...)
          ├─> metaNetClient_->SyncCall(QueryRequest) - 查询元数据
          └─> bmProxy_->BatchGet() - 读取数据
              └─> MmcBmProxy::Get()
                  └─> smem_bm_copy() - MemFabric传输
```

## 🎯 关键数据结构

### mmc_buffer
```c
typedef struct {
    uint64_t addr;      // 内存地址
    uint32_t type;      // MEDIA_HBM 或 MEDIA_DRAM
    uint32_t offset;    // 偏移量
    uint64_t len;       // 长度
} mmc_buffer;
```

### mmc_put_options
```c
typedef struct {
    uint16_t replicaNum;                    // 副本数
    int32_t preferredLocalServiceIDs[8];   // 偏好rank
    uint32_t mediaType;                     // 介质类型
    affinity_policy policy;                 // 亲和性策略
} mmc_put_options;
```

### MmcMemBlobDesc (blob描述)
```cpp
struct MmcMemBlobDesc {
    uint32_t rank_;        // LocalService rank ID
    uint32_t mediaType_;   // HBM或DRAM
    uint64_t addr_;        // 内存地址
    uint64_t size_;        // 大小
    // ...
};
```

## 💡 使用建议

1. **初始化顺序**
   - 先启动MetaService（独立进程或Python API）
   - 再初始化Client（mmc_init）

2. **内存类型选择**
   - `MEDIA_HBM`: 高性能，适合频繁访问
   - `MEDIA_DRAM`: 容量大，适合大对象

3. **副本策略**
   - 单副本：`replicaNum = 1`（默认）
   - 多副本：`replicaNum > 1`（提高可用性）

4. **错误处理**
   - 检查返回值是否为 `MMC_OK`
   - 注意 `MMC_DUPLICATED_OBJECT` 表示key已存在

5. **性能优化**
   - 使用批量操作（batch_put/batch_get）
   - 注册buffer以支持零拷贝（register_buffer）

# MemFabric_Hybrid 快速入门指南

## 🎯 5分钟理解MemFabric

### 核心概念

**MemFabric是什么？**
- 一个内存池化软件，将多台机器的内存（DRAM + HBM显存）统一管理
- 提供全局统一的内存地址（GVA），可以像访问本地内存一样访问远程内存
- 支持高性能的跨机跨介质数据传输（OneCopy，零拷贝）

**核心能力：**
```
本地HBM ──┐
          ├──> 全局内存池 ──> 远程DRAM
本地DRAM ─┘
```

### 最简单的使用流程

```cpp
// 1. 初始化
smem_init(0);
smem_bm_init("tcp://0.0.0.0:10005", 2, 0, &config);

// 2. 创建内存池
smem_bm_t handle = smem_bm_create(0, 2, SMEMB_DATA_OP_DEVICE_RDMA, 
                                   4GB, 4GB, 0);
smem_bm_join(handle, 0);

// 3. 获取地址并拷贝数据
void* remote = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_HOST, 1);
smem_copy_params params = {local_buf, remote, size};
smem_bm_copy(handle, &params, SMEMB_COPY_H2G, 0);
```

## 📖 详细使用示例

### 示例1：基本的数据传输

```cpp
#include "smem.h"
#include "smem_bm.h"

int main() {
    // === 初始化阶段 ===
    smem_init(0);
    
    smem_bm_config_t config;
    smem_bm_config_init(&config);
    config.rankId = 0;  // 当前节点是rank 0
    
    // 初始化：2个节点，device 0
    smem_bm_init("tcp://0.0.0.0:10005", 2, 0, &config);
    
    // === 创建内存池 ===
    // 每个节点贡献4GB DRAM和4GB HBM
    smem_bm_t handle = smem_bm_create(
        0,                          // Big Memory对象ID
        2,                          // 2个节点参与
        SMEMB_DATA_OP_DEVICE_RDMA,  // 使用Device RDMA传输
        4ULL * 1024 * 1024 * 1024,  // 4GB DRAM
        4ULL * 1024 * 1024 * 1024,  // 4GB HBM
        0                           // flags
    );
    
    // 加入全局内存空间（这一步会建立与其他节点的连接）
    smem_bm_join(handle, 0);
    
    // === 使用内存池 ===
    
    // 获取各个节点的GVA地址
    void* my_dram = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_HOST, 0);
    void* peer_dram = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_HOST, 1);
    void* my_hbm = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_DEVICE, 0);
    
    // 场景1: 将本地数据写入到远程节点的DRAM
    char data[1024] = "Hello from rank 0!";
    smem_copy_params params1 = {
        .src = data,           // 本地数据
        .dest = peer_dram,      // 远程DRAM的GVA地址
        .dataSize = 1024        // 1KB
    };
    smem_bm_copy(handle, &params1, SMEMB_COPY_H2G, 0);
    
    // 场景2: 从远程节点读取数据到本地HBM
    char buffer[1024];
    smem_copy_params params2 = {
        .src = peer_dram,       // 远程DRAM的GVA地址
        .dest = buffer,         // 本地HBM缓冲区
        .dataSize = 1024
    };
    smem_bm_copy(handle, &params2, SMEMB_COPY_G2L, 0);
    
    // === 清理 ===
    smem_bm_leave(handle, 0);
    smem_bm_destroy(handle);
    smem_bm_uninit(0);
    smem_uninit();
    
    return 0;
}
```

### 示例2：理解拷贝类型

```cpp
// 拷贝类型说明：
// 
// SMEMB_COPY_L2G: Local HBM -> Global Memory
//   用途：将本地HBM的数据写入到全局内存池
//   示例：本地HBM -> 远程DRAM
//
// SMEMB_COPY_G2L: Global Memory -> Local HBM  
//   用途：从全局内存池读取数据到本地HBM
//   示例：远程DRAM -> 本地HBM
//
// SMEMB_COPY_H2G: Local DRAM -> Global Memory
//   用途：将本地DRAM的数据写入到全局内存池
//   示例：本地DRAM -> 远程HBM
//
// SMEMB_COPY_G2H: Global Memory -> Local DRAM
//   用途：从全局内存池读取数据到本地DRAM
//   示例：远程HBM -> 本地DRAM
//
// SMEMB_COPY_G2G: Global Memory -> Global Memory
//   用途：在全局内存池内部拷贝
//   示例：远程DRAM -> 远程HBM

void demonstrate_copy_types(smem_bm_t handle) {
    void* local_dram = malloc(1024);
    void* local_hbm = /* 分配HBM内存 */;
    void* remote_dram = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_HOST, 1);
    void* remote_hbm = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_DEVICE, 1);
    
    smem_copy_params params;
    
    // L2G: 本地HBM -> 全局内存（远程DRAM）
    params = {local_hbm, remote_dram, 1024};
    smem_bm_copy(handle, &params, SMEMB_COPY_L2G, 0);
    
    // G2L: 全局内存（远程DRAM）-> 本地HBM
    params = {remote_dram, local_hbm, 1024};
    smem_bm_copy(handle, &params, SMEMB_COPY_G2L, 0);
    
    // H2G: 本地DRAM -> 全局内存（远程HBM）
    params = {local_dram, remote_hbm, 1024};
    smem_bm_copy(handle, &params, SMEMB_COPY_H2G, 0);
    
    // G2H: 全局内存（远程HBM）-> 本地DRAM
    params = {remote_hbm, local_dram, 1024};
    smem_bm_copy(handle, &params, SMEMB_COPY_G2H, 0);
    
    // G2G: 全局内存内部拷贝（远程DRAM -> 远程HBM）
    params = {remote_dram, remote_hbm, 1024};
    smem_bm_copy(handle, &params, SMEMB_COPY_G2G, 0);
}
```

### 示例3：批量操作

```cpp
void batch_copy_example(smem_bm_t handle) {
    // 准备多个源地址和目标地址
    void* srcs[10];
    void* dsts[10];
    uint64_t sizes[10];
    
    // 填充数据...
    for (int i = 0; i < 10; i++) {
        srcs[i] = /* 源地址 */;
        dsts[i] = /* 目标地址 */;
        sizes[i] = 1024;
    }
    
    // 批量拷贝
    smem_batch_copy_params batch_params = {
        .sources = srcs,
        .destinations = dsts,
        .dataSizes = sizes,
        .batchSize = 10
    };
    
    smem_bm_copy_batch(handle, &batch_params, SMEMB_COPY_G2G, 0);
}
```

## 🔗 MemFabric与MemCache的关系

### 简单理解

**MemCache = 应用层 + MemFabric（底层传输）**

```
MemCache提供：
- put(key, data)  - 存储数据
- get(key)        - 读取数据
- remove(key)     - 删除数据

MemFabric提供：
- smem_bm_copy()  - 底层数据传输能力
```

### 交互流程

**当MemCache执行put操作时：**

```
1. MemCache客户端调用 mmcc_put(key, buf)
   │
2. MemCache向MetaService申请内存空间
   │  MetaService返回：rank=1, addr=0x1000, size=1024
   │
3. MemCache调用 MemFabric 写入数据
   │  smem_bm_copy(handle, 
   │    {buf->addr, gva_addr, buf->len}, 
   │    SMEMB_COPY_H2G, 0)
   │
4. MemFabric执行实际的数据传输
   │  (通过RDMA/SDMA等)
   │
5. 数据直接写入到rank 1的内存池
```

**关键代码位置：**

```cpp
// MemCache中的调用
// 文件: src/memcache/csrc/local_service/mmc_bm_proxy.cpp

Result MmcBmProxy::Put(const mmc_buffer* buf, uint64_t bmAddr, uint64_t size) {
    // 选择拷贝类型
    smem_bm_copy_type type = (buf->type == MEDIA_DRAM) 
        ? SMEMB_COPY_H2G  // DRAM -> Global
        : SMEMB_COPY_L2G; // HBM -> Global
    
    // 调用MemFabric
    smem_copy_params params = {
        (void*)(buf->addr + buf->offset),
        (void*)bmAddr,
        buf->len
    };
    return smem_bm_copy(handle_, &params, type, 0);
}
```

## 🛠️ 常见问题

### Q1: GVA地址是什么？

**A:** GVA (Global Virtual Address) 是全局虚拟地址，所有节点看到的地址空间是一致的。

```cpp
// 节点0和节点1都执行：
void* addr = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_HOST, 1);

// 两个节点得到的addr值是一样的！
// 这就是GVA的魅力：统一的地址空间
```

### Q2: 什么时候用L2G，什么时候用H2G？

**A:** 取决于你的数据源在哪里：

- **数据在HBM** → 用 `SMEMB_COPY_L2G` (Local to Global)
- **数据在DRAM** → 用 `SMEMB_COPY_H2G` (Host to Global)

### Q3: rank ID是什么？

**A:** rank是节点的标识符，从0开始编号。

```cpp
// 2个节点的场景：
// 节点0: rankId = 0
// 节点1: rankId = 1

// 获取节点1的DRAM地址：
void* peer_dram = smem_bm_ptr_by_mem_type(handle, SMEM_MEM_TYPE_HOST, 1);
//                                                                    ^
//                                                                 rank ID
```

### Q4: 如何选择传输类型？

**A:** 根据硬件支持选择：

```cpp
// A2服务器：使用Device RDMA
SMEMB_DATA_OP_DEVICE_RDMA

// A3超节点：可以使用SDMA（更快）或Device RDMA
SMEMB_DATA_OP_SDMA 或 SMEMB_DATA_OP_DEVICE_RDMA

// 鲲鹏服务器：使用Host RDMA
SMEMB_DATA_OP_HOST_RDMA
```

### Q5: 异步拷贝如何使用？

**A:** 使用 `ASYNC_COPY_FLAG` 标志：

```cpp
// 异步拷贝（不等待完成）
smem_bm_copy(handle, &params, SMEMB_COPY_G2G, ASYNC_COPY_FLAG);

// 执行其他操作...

// 等待所有异步操作完成
smem_bm_wait(handle);
```

## 📚 下一步学习

1. **阅读完整文档**：[CODE_ANALYSIS.md](./CODE_ANALYSIS.md)
2. **查看示例代码**：[example/bm/BmCpp/main.cpp](./example/bm/BmCpp/main.cpp)
3. **了解API详情**：[doc/API.md](./doc/API.md)
4. **学习MemCache集成**：[../memcache/CALL_FLOW.md](../memcache/CALL_FLOW.md)

## 💡 开发建议

1. **从简单开始**：先理解基本的init/create/join/copy流程
2. **理解GVA概念**：这是MemFabric的核心，理解了GVA就理解了整个系统
3. **查看示例代码**：`example/` 目录下有丰富的示例
4. **使用日志调试**：设置 `smem_set_log_level(0)` 查看详细日志
5. **参考MemCache**：MemCache是MemFabric的最佳实践示例

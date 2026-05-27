# MemCache 三级缓存（HBM→DRAM→SSD）技术方案

**对应 Spec**: `doc/spec_three_tier_cache.md` v1.1
**日期**: 2026-05-27
**版本**: 1.2.0

---

## 1. 目录结构

```
src/memcache/
├── include/
│   └── mmc_def.h                        # [改] mmc_local_service_config_t 新增 localSsdSize，删除 ubsIoEnable
├── csrc/
│   ├── config/
│   │   ├── mmc_config_const.h           # [改] 新增 OCK_MMC_LOCAL_SERVICE_SSD_SIZE，删除 OCK_MMC_UBS_IO_ENABLE
│   │   └── mmc_configuration.h          # [改] LoadDefault/GetLocalServiceConfig/ValidateLocalServiceConfig
│   ├── common/
│   │   └── mmc_types.h                  # [无] MoveDown/MoveUp/MEDIA_SSD 已存在，不改
│   ├── entities/
│   │   ├── mmc_blob_common.h            # [无] MmcMemBlobDesc 已兼容 SSD (GVA=UINT64_MAX 默认)
│   │   ├── mmc_mem_blob.h               # [无] 已兼容 SSD (gva_=0)
│   │   ├── mmc_mem_obj_meta.h           # [验证] FreeBlobs/MoveTo 不新增 SSD 分支
│   │   ├── mmc_mem_obj_meta.cpp         # [验证] 同上
│   │   └── mmc_blob_state.cpp           # [无] 状态转换表不变
│   ├── meta_service/
│   │   ├── mmc_blob_allocator.h         # [改] 新增 MmcSsdBlobAllocator 子类
│   │   ├── mmc_blob_allocator.cpp       # [验证] 基类逻辑不变
│   │   ├── mmc_global_allocator.h       # [改] Mount() 对 MEDIA_SSD 分流创建子类
│   │   ├── mmc_meta_manager.h           # [改] EvictCallBackFunction 签名 + 回温方法声明
│   │   ├── mmc_meta_manager.cpp         # [大改] 淘汰/回温/Remove/RebuildMeta 核心逻辑
│   │   ├── mmc_meta_mgr_proxy.h         # [改] Get() 增加 SSD 命中回温逻辑
│   │   ├── mmc_meta_container.h         # [验证] SSD key 在 LRU 中不参与内存淘汰
│   │   └── mmc_meta_container_lru.cpp   # [验证] 同上
│   ├── local_service/
│   │   └── mmc_local_service_default.cpp # [改] SSD 初始化 + CopyBlob SSD→BM + BlobDelete handler
│   ├── client/
│   │   └── mmc_client_default.cpp       # [验证] Client 侧无需感知 SSD
│   ├── under_api/
│   │   └── ubs_io/
│   │       └── mmc_ubs_io_proxy.h       # [无] Put/Get/Exist/Delete 接口已完整
│   └── proto/
│       └── mmc_msg_client_meta.h        # [改] 新增 BlobDeleteRequest 消息体
config/
└── mmc-local.conf                       # [改] 新增 ssd.size

doc/
├── spec_three_tier_cache.md             # 需求规格说明书
├── plan_three_tier_cache.md             # 本文件
└── review_opinion_three_tier_cache.md   # 评审意见
```

---

## 2. 核心数据模型

### 2.1 介质枚举（不变）

```cpp
// mmc_types.h — 已存在，不改
enum MediaType : uint8_t {
    MEDIA_HBM  = 0,
    MEDIA_DRAM = 1,
    MEDIA_SSD  = 2,   // ← 本次全面启用
    MEDIA_NONE = 3,
};

// MoveDown/MoveUp 宏已包含 MEDIA_SSD 分支 (mmc_types.h:84-108)
inline MediaType MoveDown(MediaType t) {
    switch (t) {
        case MEDIA_HBM:  return MEDIA_DRAM;
        case MEDIA_DRAM: return MEDIA_SSD;   // ← 已有
        case MEDIA_SSD:  return MEDIA_NONE;  // ← 已有
        default:         return MEDIA_NONE;
    }
}
```

### 2.2 MmcMemBlobDesc（不变）

```cpp
// mmc_blob_common.h — 已兼容，不改
struct MmcMemBlobDesc {
    uint64_t gva_       = UINT64_MAX;  // SSD 时 = 0
    uint32_t rank_      = 0;          // 实际 rank
    uint16_t mediaType_ = MEDIA_NONE; // MEDIA_SSD
    uint64_t size_      = 0;
    // ... 序列化已包含 mediaType_
};
```

### 2.3 mmc_local_service_config_t（改）

```cpp
// mmc_def.h
struct mmc_local_service_config_t {
    uint64_t localDramSize    = 0;     // 既有
    uint64_t localMaxDramSize = 0;     // 既有
    uint64_t localHbmSize     = 0;     // 既有
    uint64_t localMaxHbmSize  = 0;     // 既有
    uint64_t localSsdSize     = 0;     // [新增] 无 max 对应项
    // bool ubsIoEnable ...            // [删除]
};
```

### 2.4 MmcSsdBlobAllocator（新增）

```
MmcBlobAllocator                      ← 现有基类 (HBM/DRAM)
├── addressTree_  (IntervalTree)      ← SSD 不需要
├── sizeTree_     (SizeMap)           ← SSD 不需要
├── capacity_     (uint64_t)          ← 继承使用
├── allocatedSize_(uint64_t)          ← 继承使用
├── Alloc(size)        → 伙伴分配   ← SSD 覆写: 仅检查容量
├── Release(blob)      → 归还地址   ← SSD 覆写: 仅递减计数
├── CanAlloc(size)     → 查 sizeTree ← SSD 覆写: 查剩余容量
├── BuildFromBlobs()   → 重建两棵树 ← SSD 覆写: 累加计数
├── GetUsageInfo()     → 继承        ← 不改
├── Start/Stop()       → 继承        ← 不改
└── CanUnmount()       → 继承        ← 不改

MmcSsdBlobAllocator : public MmcBlobAllocator  ← [新增子类]
```

### 2.5 MmcGlobalAllocator 分配表（改）

```cpp
// mmc_global_allocator.h
// allocators_ keyed by MmcLocation{rank, mediaType}

// Mount() 分流逻辑:
if (loc.mediaType_ == MEDIA_SSD) {
    allocators_[loc] = MmcMakeRef<MmcSsdBlobAllocator>(
        loc.rank_, MEDIA_SSD, 0 /*bmAddr*/, capacity);
} else {
    allocators_[loc] = MmcMakeRef<MmcBlobAllocator>(
        loc.rank_, loc.mediaType_, bmAddr, capacity);
}
```

### 2.6 BlobCopyRequest（不变）

```cpp
// mmc_msg_client_meta.h — 已存在，不改
struct BlobCopyRequest {
    MmcMemBlobDesc srcBlob_;  // SSD→DRAM: src = SSD blob
    MmcMemBlobDesc dstBlob_;  // SSD→DRAM: dst = DRAM blob
    // 同 rank 场景够用，无需 midBlob_
};
```

### 2.7 BlobDeleteRequest（新增）

```cpp
// mmc_msg_client_meta.h — [新增]
struct BlobDeleteRequest {
    std::string key_;
    uint32_t    rank_;
    // MetaService → LocalService: 请求 ubsIoProxy_->Delete(key)
};

struct BlobDeleteResponse {
    int32_t ret_;
};
```

### 2.8 状态机（不变）

```
                    Alloc
    [不存在] ──────────────────▶ ALLOCATED    ← LeaseAdd 写保护
                                      │
                                      │ CopyBlob (RPC)
                                      ▼
                                WRITE_OK       ← 对外不可见
                                      │
                                      │ UpdateState(WRITE_OK)
                                      ▼
                                  READABLE      ← 对外可见
                                      │
                                      │ FreeBlobs
                                      ▼
                                  REMOVING      ← LeaseWait 等待读完成
                                      │
                                      ▼
                                  [释放]
```

### 2.9 EvictCallBackFunction 签名（改）

```cpp
// 改造前:
EvictResult EvictCallBackFunction(const std::string &key,
                                   const MmcMemObjMetaPtr &objMeta);

// 改造后:
EvictResult EvictCallBackFunction(const std::string &key,
                                   const MmcMemObjMetaPtr &objMeta,
                                   MediaType srcMediaType);  // [新增参数]
```

---

## 3. 接口定义

### 3.1 MetaService 内部接口

#### Alloc (GlobalAllocator 层)

```cpp
// mmc_global_allocator.h — 不改签名，Mount 时按 mediaType 分流
Result Mount(const MmcLocation &loc,
             const MmcLocalMemlInitInfo &localMemInitInfo,
             std::map<std::string, MmcMemBlobDesc> &blobMap);

// 调用方通过 AllocOptions.mediaType_ == MEDIA_SSD 区分
Result Alloc(const AllocOptions &allocOpt,
             std::vector<MmcMemBlobPtr> &blobs);
```

#### MmcSsdBlobAllocator

```cpp
// meta_service/mmc_blob_allocator.h — [新增]
class MmcSsdBlobAllocator : public MmcBlobAllocator {
public:
    MmcSsdBlobAllocator(uint32_t rank, MediaType type,
                        uint64_t bmAddr, uint64_t capacity);

    Result Alloc(uint64_t size, MmcMemBlobPtr &blob) override;
    Result Release(const MmcMemBlobPtr &blob) override;
    bool   CanAlloc(uint64_t size) const override;
    Result BuildFromBlobs(std::map<std::string, MmcMemBlobDesc> &blobMap) override;
    // GetUsageInfo/GetInfo/Start/Stop/CanUnmount — 继承
};
```

#### EvictCallBackFunction

```cpp
// meta_service/mmc_meta_manager.cpp — 签名改
EvictResult EvictCallBackFunction(const std::string &key,
                                   const MmcMemObjMetaPtr &objMeta,
                                   MediaType srcMediaType);
// 调用方: MultiLevelElimination(LRU, srcMediaType) 传入当前水线介质

// 内部逻辑:
//   dst = MoveDown(srcMediaType)
//   if (dst == MEDIA_SSD)  → DRAM→SSD 淘汰 (5.1)
//   if (dst == MEDIA_NONE) → 根据 src 判断是 HBM→DRAM 还是 SSD 淘汰 (5.2)
```

#### CopyBlob

```cpp
// meta_service/mmc_meta_manager.cpp — 逻辑改，签名不变
Result CopyBlob(const std::string &key,
                const MmcMemObjMetaPtr &objMeta,
                const MmcMemBlobDesc &srcBlob,
                const MmcLocation &dstLoc);
// 新增约束: dstLoc.mediaType_ == MEDIA_SSD 时，dstBlob 由 Alloc 提前分配
```

#### MoveBlob

```cpp
// meta_service/mmc_meta_manager.cpp — 逻辑改，签名不变
Result MoveBlob(const std::string &key,
                const MmcLocation &src,
                const MmcLocation &dst);
// 新增逻辑: dst.mediaType_ == MEDIA_SSD 时 InsertLru(key, MEDIA_SSD)，不 Erase
```

#### Remove

```cpp
// meta_service/mmc_meta_manager.cpp — 逻辑改，签名不变
Result Remove(const std::string &key);
// 新执行顺序: Erase → RPC Delete(若含SSD) → FreeBlobs → PushRemoveList
```

#### Rewarm (新增)

```cpp
// meta_service/mmc_meta_manager.h — [新增声明]
Result RewarmFromSSD(const std::string &key,
                      const MmcMemObjMetaPtr &objMeta,
                      const MmcMemBlobDesc &ssdBlob,
                      MmcMemMetaDesc &objMetaDesc);
// 内部:
//   1. Alloc DRAM blob (同 rank)
//   2. objMeta->AddBlob(dramBlob)  ← 立即加入，阻止并发重复回温
//   3. CopyBlob(SSD→DRAM)
//   4. UpdateState(DRAM, READABLE)
//   5. Promote(key) in LRU

// meta_service/mmc_meta_mgr_proxy.h — Get() 中调用
Result Get(const std::string &key, uint64_t operateId,
           MmcBlobFilterPtr filterPtr, MmcMemMetaDesc &objMeta);
// 新增: 命中 SSD blob → 去重检查 → 调用 RewarmFromSSD
```

#### RebuildMeta

```cpp
// meta_service/mmc_meta_manager.cpp — 逻辑改
Result RebuildMeta(std::map<std::string, MmcMemBlobDesc> &blobMap);

// 新增分流逻辑:
for (auto &[key, desc] : blobMap) {
    if (desc.mediaType_ == MEDIA_SSD) {
        ssdBlobs[key] = desc;       // 收集 SSD blob
    } else {
        hbmDramBlobs[key] = desc;   // 收集 HBM/DRAM blob
    }
}
MmcSsdBlobAllocator::BuildFromBlobs(ssdBlobs);   // 累加 allocatedSize_
MmcBlobAllocator::BuildFromBlobs(hbmDramBlobs);   // 重建 addressTree_
```

### 3.2 LocalService 接口

#### 初始化

```cpp
// local_service/mmc_local_service_default.cpp
Result Init() {
    // 新增: ssd.size > 0 → ubsIoProxy_->InitUbsIo(deviceId)
    // Mount 上报: {rank, MEDIA_SSD, bmAddr=0, capacity=ssd.size}
}
```

#### CopyBlob Handler

```cpp
// local_service/mmc_local_service_default.cpp — 逻辑改
Result HandleCopyBlob(const BlobCopyRequest &req) {
    if (dst.mediaType_ == MEDIA_SSD) {
        // BM → SSD: BM read → ubsIoProxy_->Put  (已有)
    } else if (src.mediaType_ == MEDIA_SSD) {
        // SSD → BM: ubsIoProxy_->Get → BM write  [新增]
    } else {
        // BM → BM: 原有逻辑
    }
}
```

#### BlobDelete Handler（新增）

```cpp
// local_service/mmc_local_service_default.cpp — [新增]
Result HandleBlobDelete(const BlobDeleteRequest &req) {
    return ubsIoProxy_->Delete(req.key_);
}
```

### 3.3 UBSIO Proxy 接口（不变）

```cpp
// under_api/ubs_io/mmc_ubs_io_proxy.h — 已有，不改
class MmcUbsIoProxy {
    Result InitUbsIo(uint32_t deviceId);
    Result Put(const std::string &key, void *buf, uint64_t size);
    Result Get(const std::string &key, void *buf, uint64_t size);
    Result Exist(const std::string &key);
    Result Delete(const std::string &key);
    // + Batch 变体
};
```

### 3.4 配置接口

```cpp
// config/mmc_config_const.h
#define OCK_MMC_LOCAL_SERVICE_SSD_SIZE  "ock.mmc.local_service.ssd.size"  // [新增]
// #define OCK_MMC_UBS_IO_ENABLE ...                                       // [删除]

// config/mmc_configuration.h
struct ClientConfig {
    // [删除] bool ubsIoEnable;
};

struct mmc_local_service_config_t {
    uint64_t localSsdSize;  // [新增]
    // [删除] bool ubsIoEnable;
};

// 自动启用逻辑: 所有 ubsIoEnable 判断替换为 localSsdSize > 0
```

### 3.5 Lease 并发优化接口（新增配置）

```cpp
// config/mmc_config_const.h
#define OCK_MMC_CLIENT_READ_LOCK_TIMEOUT_MS  "ock.mmc.client.read_lock_timeout_ms"  // [新增]

// 默认值 30000ms
```

### 3.6 SSD 元数据同步接口

```cpp
// meta_service/mmc_meta_manager.cpp

// 场景 A — Leader 切换 (10.1):
//   LocalService 重新 Mount 上报 → MetaService 重建 Allocator
//   LocalService 自主遍历 UBSIO key 与 MetaService 下发集合 diff

// 场景 B — Delete 失败回写 (10.2):
void RecoverOrphanSSDBlob(const std::string &key,
                           const MmcMemBlobDesc &ssdBlobDesc) {
    // 1. 查询 metaContainer_ 中是否已有该 key
    //    ├── 已有 → objMeta->AddBlob(ssdBlob)
    //    └── 无   → new MmcMemObjMeta()->AddBlob(ssdBlob) → Insert
    // 2. 标记"待重试删除"
    // 3. Backoff 重试 Delete (1s, 5s, 30s)
    // 4. 3 次全失败 → 保留元数据，等下次 SSD 水线淘汰
}
```

---

## 4. 实施阶段

### P1 — 配置 & 基础设施

**目标**: SSD 配置项就绪，`ubs_io_enable` 下线，替换为 `ssd.size > 0` 自动判断。

| 文件 | 改动 |
|------|------|
| `config/mmc_config_const.h` | `+OCK_MMC_LOCAL_SERVICE_SSD_SIZE`, `-OCK_MMC_UBS_IO_ENABLE` |
| `config/mmc_configuration.h` | `LoadDefault()` 删 ubsIoEnable; `GetLocalServiceConfig()` 读 ssd.size; `ValidateLocalServiceConfig()` 校验 |
| `include/mmc_def.h` | `+localSsdSize`, `-ubsIoEnable` |
| `config/mmc-local.conf` | `+ock.mmc.local_service.ssd.size = 0` |
| 约 15 个引用文件 | 全局 `ubsIoEnable` → `localSsdSize > 0` |

**验证**: 编译通过，配置解析正确，`ssd.size=0` 时行为与原 `ubs_io_enable=false` 一致。

---

### P2 — MmcSsdBlobAllocator 子类

**目标**: SSD 容量追踪通过子类多态实现，不影响 HBM/DRAM 热路径。

| 方法 | 覆写逻辑 |
|------|---------|
| `Alloc(size)` | `allocatedSize_ + size <= capacity_` → `allocatedSize_ += size` → 返回 Blob(gva=0, MEDIA_SSD) |
| `Release(blob)` | `allocatedSize_ -= blob->Size()` |
| `CanAlloc(size)` | `capacity_ - allocatedSize_ >= size` |
| `BuildFromBlobs(map)` | 遍历累加 `allocatedSize_` |
| `GetUsageInfo` | 继承 `{capacity_, allocatedSize_}` |

`MmcGlobalAllocator::Mount()`: `loc.mediaType_ == MEDIA_SSD` → `MmcMakeRef<MmcSsdBlobAllocator>(...)`。

**验证**: 单元测试覆盖 Alloc/Release/CanAlloc/BuildFromBlobs。

---

### P3 — DRAM→SSD 淘汰（含 C1 修复）

**目标**: DRAM 水线溢出时数据下沉至 SSD，key 保留在 metaContainer。

**改动** `mmc_meta_manager.cpp`:

1. **C1 修复**: `EvictCallBackFunction(key, objMeta, srcMediaType)` — 增加 `srcMediaType`，`dst = MoveDown(srcMediaType)`
2. **DRAM→SSD 路径** (`srcMediaType == MEDIA_DRAM`, `dst == MEDIA_SSD`):
   ```
   LeaseAdd(DRAM, READ_START)
   → Alloc SSD blob (ALLOC_FORCE_BY_RANK, MEDIA_SSD)
   → CopyBlob(DRAM→SSD)
   → FreeBlobs({rank, DRAM})
   → InsertLru(key, MEDIA_SSD)
   → 返回 MOVE_DOWN
   ```
3. **MoveBlob**: `dst.mediaType_ == MEDIA_SSD` 时不 Erase，改为 `InsertLru(key, MEDIA_SSD)`
4. **失败回滚**: Alloc 失败 → Remove key; CopyBlob 失败 → Free SSD + Remove key

**验证**: `entities/mmc_mem_obj_meta.cpp` — FreeBlobs/MoveTo 不新增 SSD 分支。

---

### P4 — SSD 淘汰 & Remove

**目标**: SSD 水线溢出删除最冷 key；Remove 含 SSD blob 的 key。

**SSD 淘汰流程** (`srcMediaType == MEDIA_SSD`, `dst == MEDIA_NONE`):
```
Erase metaContainer (Step 1)
→ RPC BlobDeleteRequest → LocalService (Step 2)
→ FreeBlobs({rank, SSD}) (Step 3)
→ 返回 REMOVE
```

**Remove 流程**:
```
Erase metaContainer (Step 1)
→ RPC BlobDeleteRequest (Step 2, 若含 SSD)
→ FreeBlobs(all) (Step 3)
→ PushRemoveList
```

**新增 proto 消息**: `BlobDeleteRequest{key, rank}` / `BlobDeleteResponse{ret}`。

**回滚**: Delete 失败 → 进入 P8 孤儿回收。

---

### P5 — SSD→DRAM 回温

**目标**: Get 命中 SSD 时透明回温至 DRAM。

**改动** `mmc_meta_mgr_proxy.h` + `mmc_meta_manager.cpp`:

```
Get(key):
  ├── objMeta 命中 SSD blob (READABLE)
  ├── Lease: READ_START → LeaseAdd(SSD)
  ├── 去重: objMeta 中有 ALLOCATED/WRITE_OK 的 DRAM blob?
  │     YES → 等待 READABLE, 不重复触发
  │     NO  → 继续
  ├── Alloc DRAM blob (同 rank) + AddBlob to objMeta  ← 立即加入
  ├── CopyBlob(SSD→DRAM) RPC
  │     ├── 成功 → UpdateState(READABLE)
  │     └── 失败 → RemoveBlob(DRAM) + Free + Lease 成对清理
  ├── Lease: READ_FINISH → LeaseRemove(SSD)
  └── 返回 DRAM blob desc
```

**去重机制**: `AddBlob(DRAM)` 在 Alloc 后立即执行（ALLOCATED 状态），后续并发 Get 的"去重检查"可感知。

**Lease 清理**: CopyBlob 失败 → RemoveBlob(DRAM) + LeaseRemove(DRAM) + LeaseRemove(SSD)，成对清理。

---

### P6 — LocalService 变更

**目标**: LocalService 支持 SSD 初始化、SSD→BM CopyBlob、BlobDelete。

| 改动点 | 说明 |
|--------|------|
| `Init()` | `ssd.size > 0` → `InitUbsIo(deviceId)` |
| `Mount` | 上报 `{rank, MEDIA_SSD, bmAddr=0, capacity=ssd.size}` |
| `CopyBlob` handler | 新增 `src.mediaType_ == MEDIA_SSD` 分支: `ubsIoProxy->Get → BM write` |
| `BlobDelete` handler | [新增] 接收 MetaService Delete RPC，执行 `ubsIoProxy_->Delete(key)` |

---

### P7 — Lease 并发优化 [P1 优先级，可独立并行]

**目标**: Get 在 blob 写入期间不返回 UNMATCHED_KEY，改为超时等待。

**改动** `mmc_meta_manager.cpp` 的 `Get()`:

```cpp
// 查到 blob 后:
if (state == ALLOCATED || state == WRITE_OK) {
    cond_wait(timeout_ms);   // 等待 UpdateState(READABLE) 后 notify_all
    if (timeout) return MMC_TIMEOUT;
}
// 写入方: UpdateState(READABLE) 后 notify_all
```

**新增配置**: `ock.mmc.client.read_lock_timeout_ms`，默认 30000ms。

**兼容性**: 不修改状态转换表，仅在 Get 查询路径加判断点。

---

### P8 — 错误处理 & SSD 元数据同步

**目标**: 异常路径补齐，Leader 切换和 Delete 失败场景的一致性保证。

#### 8.1 错误处理表

| 故障 | 处理 |
|------|------|
| DRAM→SSD Put 失败 | Remove key (Free DRAM + Erase) + WARN 日志 + mmc_evict_failed_count++ |
| SSD→DRAM Get 失败 | Free DRAM + Lease 成对清理 → 返回错误 |
| 回温 Alloc DRAM 失败 | LeaseRemove(SSD) → 返回 MMC_MALLOC_FAILED |
| SSD 淘汰 Delete 失败 | 孤儿回收 (8.2-B) |
| Remove Delete 失败 | 孤儿回收 (8.2-B) |
| MetaService 重启 | RebuildMeta 按 mediaType_ 分流 |

#### 8.2 RebuildMeta 分流

```cpp
// 遍历 blobMap:
if (blob.mediaType_ == MEDIA_SSD)
    MmcSsdBlobAllocator::BuildFromBlobs(ssdBlobMap);   // 累加容量
else
    MmcBlobAllocator::BuildFromBlobs(hbmDramBlobMap);   // 重建地址树
```

#### 8.3 场景 A — Leader 切换恢复

```
新 Leader 选举 →
  ├── Backup 恢复 MetaContainer (RebuildMeta 分流)
  ├── LocalService 重新 Mount 上报 SSD 容量
  └── LocalService 自主: 遍历 UBSIO key ↔ MetaService 下发集合 diff → 清理孤儿
```

#### 8.4 场景 B — Delete 失败回写

```
Delete 失败 →
  ├── 查 metaContainer_ 是否已有该 key
  │     ├── 有 → AddBlob(ssdBlob)
  │     └── 无 → new objMeta → Insert
  ├── 标记"待重试删除"
  ├── Backoff 重试 (1s, 5s, 30s)
  └── 3 次全失败 → 保留元数据 → 等下次 SSD 水线淘汰
```

---

### P9 — 集成测试

**覆盖**: Spec 12.1 功能测试 10 项 + 12.2 异常测试 7 项 + 12.3 并发测试 3 项 + 12.4 性能测试 3 项。

**关键并发用例**:
- Put 写入中并发 Get → 等待完成后返回
- 多个 Get 同时命中 SSD 同一 key → 仅触发一次回温
- 回温中并发 Get → 等待 READABLE 后返回

---

## 5. 阶段依赖与并行策略

```
P1 ──→ P2 ──→ P3 ──→ P5
               │
               ├──→ P4
               │
               └──→ P6

P7 独立并行
P8 依赖 P3/P4/P5
P9 在所有功能完成后
```

- **P1+P2** 可先合入，不改变现有运行时行为（ssd.size=0 等价于 ubs_io_enable=false）
- **P7** 独立于 SSD 功能，可随时并行开发
- **P3+P4+P5+P6** 是核心功能，合在一起构成完整的三级缓存
- **P8** 是异常路径补齐，不影响正常功能，可在核心功能稳定后再合

---

## 6. 待定项（本次不纳入）

| 事项 | 原因 |
|------|------|
| 跨 rank SSD 回温 | 需 midBlob 中转方案 |
| 按介质独立水线 | 先共用，线上验证后决定 |
| SSD 写入带宽限制 | 后续流控需求 |
| SSD 数据压缩 | 减少 IO 量 |
| SSD 预热 | 启动时预载 |
| BatchGet 批量回温 | 并行 vs 串行策略 |

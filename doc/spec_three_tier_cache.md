# MemCache 三级缓存（HBM→DRAM→SSD）需求规格说明书

## 版本信息

| 字段 | 内容 |
|------|------|
| 文档版本 | v1.1 |
| 创建日期 | 2026-05-26 |
| 修订日期 | 2026-05-27 |
| 对应版本 | MemCache 1.2.0 |
| 修订说明 | 合入评审意见（review_opinion_three_tier_cache.md）：C1 修复 MoveTo 介质误判、M1 全流程 Lease 标注、M2 回滚路径补充、M3 SSD 元数据同步章节、m1-m5 及 s1-s4 |

---

## 1. 概述

### 1.1 背景

MemCache 当前已实现 HBM + DRAM 两级内存池，并通过 UBSIO 组件对接 SSD，但 SSD 仅作为 DRAM 淘汰失败后的兜底路径，key 淘汰到 SSD 后元数据被删除。本次改造目标：将 SSD 纳入 MetaService 统一管理，形成 **HBM → DRAM → SSD** 三级缓存体系。

### 1.2 目标

- SSD 容量与 HBM/DRAM 一样由 MetaService 全局分配、水位管理
- DRAM 淘汰时数据下沉至 SSD，key 元数据保留，支持跨 rank 命中
- Get 命中 SSD 时自动回温至 DRAM，对调用方透明
- SSD 水位触发淘汰，删除最冷 key 的 SSD 数据
- 去掉 `ubs_io.enable` 开关，通过配置 SSD 容量自动启用
- **Lease 并发优化**：Get 请求在 Blob 处于写入状态（ALLOCATED/WRITE_OK）时以超时等待替代直接返回不存在，解决写入期间并发读不可见问题

### 1.3 约束

- SSD 为内部缓存层，**不对外暴露**
- SSD 数据仅从 DRAM 淘汰产生，Put 路径不产生 SSD 数据
- 回温分配失败直接返回错误，不降级透传
- **本次回温仅支持同一 rank 内 SSD→DRAM**，跨 rank 回温列入后续迭代

---

## 2. 架构变更

### 2.1 介质层级

```
MEDIA_HBM (0)  ←── MoveUp ──┐
     │                       │
     ▼ MoveDown              │
MEDIA_DRAM (1) ──────────────┘
     │
     ▼ MoveDown
MEDIA_SSD (2)  ← 本次全面启用
     │
     ▼ MoveDown
MEDIA_NONE (3) ← 触发删除
```

`MoveUp`/`MoveDown` 宏已在 `mmc_types.h:84-108` 定义，无需修改。

### 2.2 组件关系

```
┌──────────────────────────────────────────────────┐
│                   MetaService                     │
│  ┌────────────┐  ┌────────────┐  ┌─────────────┐ │
│  │ Container  │  │  Global    │  │  UbsIoProxy  │ │
│  │   (LRU)    │  │ Allocator  │  │  (Exist/Get) │ │
│  └────────────┘  └────────────┘  └─────────────┘ │
│                        │                          │
│    allocators_:        │                          │
│    {rank, HBM}  → BlobAllocator(bmAddr=GVA)       │
│    {rank, DRAM} → BlobAllocator(bmAddr=GVA)       │
│    {rank, SSD}  → BlobAllocator(bmAddr=0)  ← 新增 │
└──────────────────────────────────────────────────┘
         │                        │
         ▼                        ▼
┌─────────────────┐    ┌─────────────────┐
│  LocalService   │    │  LocalService   │
│   (rank 0)      │    │   (rank N)      │
│  ┌───────────┐  │    │  ┌───────────┐  │
│  │ BM Proxy  │  │    │  │ BM Proxy  │  │
│  │ UbsIoProxy│  │    │  │ UbsIoProxy│  │
│  └───────────┘  │    │  └───────────┘  │
└─────────────────┘    └─────────────────┘
```

### 2.3 关键数据结构不变

- `MmcMemBlobDesc` (`mmc_blob_common.h`): 现有字段足以承载 SSD（GVA=0, rank=实际 rank, mediaType=MEDIA_SSD）
- `MmcMemBlob`: `rank_`、`gva_`、`mediaType_` 构造时传入，SSD 时 GVA=0
- `MmcMemObjMeta`: `blobs_` 链表同时持有 HBM/DRAM/SSD 多种介质 Blob
- `MemObjQueryInfo`: `blobTypes_[]` 已支持 MEDIA_SSD

---

## 3. 配置变更

### 3.1 新增配置项

**LocalService 配置 (`mmc-local.conf`)**，与既有 DRAM/HBM 配置保持命名一致：

```ini
## DRAM 空间（既有）
ock.mmc.local_service.dram.size = 1GB
ock.mmc.local_service.max.dram.size = 64GB

## HBM 空间（既有）
ock.mmc.local_service.hbm.size = 0
ock.mmc.local_service.max.hbm.size = 0

## SSD 空间（新增），格式同上，支持 134217728, 2048KB, 200MB, 1TB 等
## 设置为 0 或留空表示不启用 SSD
## 注意：SSD 容量为固定大小，无 max/size 区分（与 DRAM/HBM 不同，无需预留弹性）
ock.mmc.local_service.ssd.size = 0
```

结构体侧对应字段 `localSsdSize`，与既有命名风格一致（lowerCamelCase）。不设 `localMaxSsdSize`。

### 3.2 移除配置项

- `ock.mmc.ubs_io.enable` — 删除，不再使用。通过 `ssd.size > 0` 自动判断是否启用 UBSIO。

### 3.3 自动启用逻辑

- **LocalService**: 解析配置后若 `ssd.size > 0`，初始化 `MmcUbsIoProxy`（`InitUbsIo`），并在 Mount 时上报 `{rank, MEDIA_SSD}` 的容量
- **MetaService**: 收到 SSD 类型的 Mount 时，自动创建 `MmcUbsIoProxy` 实例（若尚未创建）

### 3.4 水线配置

水线百分比对 **HBM/DRAM/SSD 三个介质统一适用**，各介质的实际触发阈值 = 百分比 × 该介质各自容量（例如 HBM 100GB 的 90% = 90GB，SSD 1TB 的 90% = 900GB）。

```ini
ock.mmc.evict_threshold_high = 90   # 高水位（开始淘汰），默认 90%
ock.mmc.evict_threshold_low  = 80   # 低水位（停止淘汰），默认 80%
```

`GetNeedEvictList` 遍历所有介质（已包含 MEDIA_SSD），对各介质独立按 `usedSize[i] * LEVEL_BASE > totalSize[i] * level` 判断水线，水位溢出则加入淘汰列表。

**设计动机**：当前为快速实现，复用既有 HBM/DRAM 的水线参数直接适用于 SSD，后续根据线上验证情况决定是否新增 SSD 独立水线配置（见第 12 节待定项）。

### 3.5 涉及文件

| 文件 | 改动 |
|------|------|
| `config/mmc-local.conf` | 新增 `ssd.size` |
| `config/mmc_config_const.h` | 新增 `OCK_MMC_LOCAL_SERVICE_SSD_SIZE`；删除 `OCK_MMC_UBS_IO_ENABLE` |
| `config/mmc_configuration.h` | `ClientConfig::LoadDefault()` 新增 SSD 配置项；`GetLocalServiceConfig()` 读取 SSD 字段；`ValidateLocalServiceConfig()` 增加 SSD 校验 |
| `mmc_def.h` 等结构体 | `mmc_local_service_config_t` 新增 `localSsdSize`；删除 `ubsIoEnable` |

---

## 4. SSD Blob 生命周期与状态机

### 4.1 状态机（与 HBM/DRAM 一致）

```
                    Alloc
    [不存在] ──────────────────▶ ALLOCATED
                                      │
                                      │ CopyBlob (RPC 写 SSD)
                                      ▼
                                WRITE_OK (对外不可见)
                                      │
                                      │ UpdateState(WRITE_OK)
                                      ▼
                                  READABLE ←── Get/Put 对外可见
                                      │
                                      │ FreeBlobs (淘汰/删除)
                                      ▼
                                  REMOVING
                                      │
                                      ▼
                                  [释放]
```

SSD Blob 的生命周期与 HBM/DRAM 完全一致：Alloc → ALLOCATED → CopyBlob 写入 → WRITE_OK → READABLE。ALLOCATED 和 WRITE_OK 状态下对外不可见，自然避免并发读未写完数据的问题。

### 4.2 SSD Blob 构造

```cpp
// SSD Blob: GVA=0, mediaType=MEDIA_SSD
auto ssdBlob = allocator->Alloc(blobSize);  // 走 Allocator，追踪容量
// allocator 返回的 Blob: rank=实际rank, gva=0, size=blobSize, mediaType=MEDIA_SSD, state=ALLOCATED
```

### 4.3 MmcBlobAllocator SSD 子类

`MmcBlobAllocator` 当前基于 `addressTree_` 和 `sizeTree_` 管理内存地址空间（伙伴分配）。SSD 没有实际内存地址，只需追踪容量（已用/总量），addressTree_ 和 sizeTree_ 在此场景不生效。因此需要抽取接口或直接派生子类覆写相关方法。

**方案：派生 `MmcSsdBlobAllocator` 子类**

```
MmcBlobAllocator                  ← 现有，HBM/DRAM 使用
  ├── addressTree_                ← 地址区间管理
  ├── sizeTree_                   ← 空闲块大小索引
  ├── Alloc()                     ← 伙伴分配
  ├── Release()                   ← 归还地址
  ├── CanAlloc()                  ← 检查可用空间
  └── BuildFromBlobs()            ← 从 blob map 重建

MmcSsdBlobAllocator : MmcBlobAllocator   ← 新增，SSD 使用
  (覆写)
  ├── Alloc()          → 仅检查 allocatedSize_ + size ≤ capacity_，是则 allocatedSize_ += size，返回 Blob
  ├── Release()        → allocatedSize_ -= size
  ├── CanAlloc()       → return (capacity_ - allocatedSize_) >= size
  └── BuildFromBlobs() → 遍历 blob map 累加 allocatedSize_

  (继承)
  ├── GetUsageInfo()   → {capacity_, allocatedSize_} — 无需覆写
  ├── GetInfo()        → 无需覆写
  ├── Start/Stop       → 无需覆写
  └── CanUnmount()     → 无需覆写
```

**覆写方法说明**：

| 方法 | HBM/DRAM 实现 | SSD 覆写 |
|------|-------------|---------|
| `Alloc(size)` | 在 addressTree_ 中找空闲区间，sizeTree_ 定位最优块，更新两棵树 | 检查剩余容量够不够，够了直接 `allocatedSize_ += size`，返回 `MmcMemBlob(rank, gva=0, size, MEDIA_SSD, ALLOCATED)` |
| `Release(blob)` | 将地址区间归还 addressTree_，合并相邻空闲块，更新 sizeTree_ | `allocatedSize_ -= blob->Size()` |
| `CanAlloc(size)` | 在 sizeTree_ 中查找 ≥size 的空闲块 | `capacity_ - allocatedSize_ >= size` |
| `BuildFromBlobs(blobMap)` | 将已有 blob 的地址加入占用，剩余区间标记为空闲 | 遍历 blob map，累加 `allocatedSize_` |

**为什么小子类而非修改原类加 if-else**：
- `Alloc` 和 `Release` 在热路径上，避免每层都做 `if (mediaType_ == MEDIA_SSD)` 分支
- SSD 未来可能有独立逻辑（如 SSD 特有指标、空间预警），子类易于扩展
- `MmcGlobalAllocator::Mount` 中通过 `mediaType_` 判断创建对应子类实例，调用方无感知

```cpp
// MmcGlobalAllocator::Mount 中的分支:
if (loc.mediaType_ == MEDIA_SSD) {
    allocators_[loc] = MmcMakeRef<MmcSsdBlobAllocator>(loc.rank_, loc.mediaType_, 
                                                        0 /*bmAddr*/, localMemInitInfo.capacity_);
} else {
    allocators_[loc] = MmcMakeRef<MmcBlobAllocator>(loc.rank_, loc.mediaType_,
                                                     localMemInitInfo.bmAddr_, localMemInitInfo.capacity_);
}
```

### 4.4 FreeBlobs 对 SSD 的处理

SSD Blob 的 FreeBlobs 流程与 HBM/DRAM **完全一致**，不做特殊分支：

1. `UpdateState(key, 0, 0, MMC_REMOVE_START)` → LeaseWait → REMOVING
2. `allocator->Free(blob)` → `MmcSsdBlobAllocator::Release()` 递减 `allocatedSize_`
3. 从 `blobs_` 列表移除

无需在 FreeBlobs 中加 `if (mediaType_ == MEDIA_SSD)` 判断，MmcSsdBlobAllocator 子类多态保证了 Release 行为的正确性。

### 4.5 MoveTo 介质指定（修复 C1）

**问题**：`MoveTo(true)` 遍历 `blobs_` 取第一个非空 blob 的 type 作为源介质。当 key 持有多种介质 blob 时（如 DRAM + SSD），`blobs_` 顺序取决于 `AddBlob` 历史调用顺序，行为不确定——取到 DRAM 则 `MoveDown=SSD`（正确），取到 SSD 则 `MoveDown=MEDIA_NONE`（进入 Remove 而非淘汰），导致介质误判。

**修复方案**：`EvictCallBackFunction` 已知触发淘汰的介质（即当前水线溢出的介质），在淘汰回调中**显式传入 `srcMediaType`** 直接计算 dst，不再依赖 `MoveTo` 的顺序行为。

```cpp
// 改造前:
MediaType dstMedium = objMeta->MoveTo(true);       // 依赖 blobs_ 顺序
MediaType srcMedium = MoveUp(dstMedium);            // 反推源介质

// 改造后:
// EvictCallBackFunction 签名为 (key, objMeta, srcMediaType)
// srcMediaType 由 MultiLevelElimination 传入——即当前触发水线的介质
MediaType dstMedium = MoveDown(srcMediaType);       // 直接基于源介质计算目标介质
```

**设计动机说明 — 多 SSD 副本**
本次改造**允许多 SSD 副本**。原因是 `mmc_put` 支持多副本内存策略（如 4 个 DRAM 副本分布在多个 rank），各 rank 独立判断本 rank 的 SSD 层是否有空间、是否已存在同 key 的 blob，满足条件则各自在 DRAM 淘汰时产生 SSD 副本。SSD 淘汰（删除）同理，各 rank 独立按本 rank 的 SSD 水线触发。

---

## 5. 核心数据流

### 5.1 DRAM → SSD 淘汰

`MultiLevelElimination` 遍历 LRU 时传入当前触发水线的 `srcMediaType`（此处为 `MEDIA_DRAM`），`EvictCallBackFunction` 基于此显式计算 `dstMedium = MoveDown(srcMediaType) = MEDIA_SSD`，不再依赖 `MoveTo` 的顺序行为（见 4.5 节 C1 修复）。

```
CheckAndEvict()
  │
  ├── GetNeedEvictList() → MEDIA_DRAM 水线溢出 → 加入淘汰列表
  │
  ├── MultiLevelElimination(LRU, srcMediaType=MEDIA_DRAM)
  │     │
  │     └── EvictCallBackFunction(key, objMeta, srcMediaType=MEDIA_DRAM)
  │           │
  │           ├── dst = MoveDown(MEDIA_DRAM) = MEDIA_SSD
  │           │
  │           ├── [Lease: READ_START → LeaseAdd] on src DRAM blob (淘汰中 DRAM 仍可读)
  │           │
  │           ├── Alloc SSD blob (ALLOC_FORCE_BY_RANK, MEDIA_SSD, rank=数据所在rank)
  │           │   [Lease: ALLOCATED_OK → LeaseAdd (写保护)]
  │           │   [失败: Alloc SSD 失败 → Free DRAM blob + Erase metaContainer，按正常流程删除该 key 释放 DRAM 空间，打 WARN 日志]
  │           │
  │           ├── MoveBlob(key, src={srcRank, DRAM}, dst={SSDrank, SSD})
  │           │     │
  │           │     ├── CopyBlob(key, objMeta, srcBlob(DRAM, READABLE), dstBlob(SSD, ALLOCATED))
  │           │     │     ├── RPC BlobCopyRequest → SSD 所在 rank 的 LocalService
  │           │     │     │     LocalService: BM read(src DRAM) → ubsIoProxy->Put(key, buf, size)
  │           │     │     ├── RPC 成功 →
  │           │     │     │     [Lease: WRITE_OK → LeaseRemove(SSD)]
  │           │     │     │     UpdateState(SSD blob, READABLE)
  │           │     │     │     AddBlob(SSD blob) to objMeta
  │           │     │     │
  │           │     │     └── RPC 失败 →
  │           │     │           [回滚] Free SSD blob (allocator->Release)
  │           │     │           [Lease: LeaseRemove(SSD) — 清理 ALLOCATED 的写保护]
  │           │     │           调用 Remove(key) → Erase metaContainer + Free DRAM blob
  │           │     │           [Lease: REMOVE_START → LeaseWait → REMOVING] on DRAM blob
  │           │     │           打 WARN 日志记录淘汰失败原因
  │           │     │           增加 Prometheus 指标: mmc_evict_failed_count++
  │           │     │
  │           │     ├── FreeBlobs(filter={srcRank, DRAM, NONE})
  │           │     │     [Lease: REMOVE_START → LeaseWait (等待读完成) → REMOVING]
  │           │     │     DRAM blob 在 SSD 写完前保持 READABLE，此时才释放
  │           │     │     [失败: FreeBlobs 失败 — 同一 key 的 DRAM 和 SSD blob 同时存在（淘汰已完成，DRAM 未释放），打 ERROR 日志并告警]
  │           │     │
  │           │     └── InsertLru(key, MEDIA_SSD)  ← 不 Erase! 保留 key
  │           │
  │           └── 返回 MOVE_DOWN
  │
  └── 异步线程池执行
```

**关键变更点**（相比当前代码）：
1. `EvictCallBackFunction` 接收 `srcMediaType` 参数，直接 `MoveDown(srcMediaType)` 计算 dst，不再调用 `MoveTo(true)`
2. `MoveBlob` 中 `dst.mediaType_ == MEDIA_SSD` 时不再 `metaContainer_->Erase(key)`，改为 `InsertLru(key, MEDIA_SSD)`
3. `CopyBlob` 中 SSD 目标也走 `globalAllocator_->Alloc`（追踪容量，走 `MmcSsdBlobAllocator`）
4. 先写 SSD 成功、再 Free DRAM，保证 DRAM 在 SSD 写完前可命中
5. 淘汰写 SSD 失败 → **不保留 DRAM 数据**，Remove 该 key（释放 DRAM 空间），打 WARN 日志并上报指标

### 5.2 SSD 淘汰（删除）

```
CheckAndEvict()
  │
  ├── GetNeedEvictList() → MEDIA_SSD 水线溢出 → 加入淘汰列表
  │
  ├── MultiLevelElimination(LRU, srcMediaType=MEDIA_SSD)
  │     │
  │     └── EvictCallBackFunction(key, objMeta, srcMediaType=MEDIA_SSD)
  │           │
  │           ├── dst = MoveDown(MEDIA_SSD) = MEDIA_NONE
  │           │     注：SSD 淘汰不涉及读租约，Get 读的是内存层 blob，SSD 删除不与读取互斥
  │           │
  │           ├── metaContainer_->Erase(key)
  │           │     Step 1: 先清理 MetaService 元数据
  │           │     [失败: Erase 失败 → 打 ERROR 日志，放弃本轮淘汰，等待下次水线触发]
  │           │
  │           ├── RPC BlobDeleteRequest → SSD 所在 rank 的 LocalService
  │           │     Step 2: RPC 到 LocalService 执行 ubsIoProxy_->Delete(key)
  │           │     [失败: RPC/Delete 失败 → 进入 SSD 孤儿数据回收流程，见 10 节]
  │           │     (重试由网络模块负责，上层业务不主动重试)
  │           │
  │           ├── FreeBlobs(filter={rank, SSD})
  │           │     Step 3: RPC 成功后清理本地 blob 元数据。走标准 FreeBlobs: UpdateState(REMOVE_START) → LeaseWait → allocator->Free() → MmcSsdBlobAllocator::Release()
  │           │     [失败: FreeBlobs 失败 → 打 ERROR 日志并告警，objMeta 状态不一致需人工排查]
  │           │
  │           └── 返回 REMOVE
```

**一致性保证**:
- 执行顺序: Erase metaContainer (Step 1) → RPC Delete UBSIO (Step 2) → FreeBlobs (Step 3)
- 若 Delete 失败，SSD 残留数据成为"孤儿"——流程见 10.2 节 SSD 孤儿数据回收

**回滚处理**:
```
Erase 成功 → RPC Delete 失败:
  元数据已删，UBSIO 数据残留 → 进入 10.2 孤儿回收，回写元数据 + 依赖网络层重试 Delete

Erase 成功 → RPC Delete 成功 → FreeBlobs 失败:
  objMeta 中 SSD blob 残留，但实际 UBSIO 数据已删除 → 打 ERROR 日志并告警，人工排查
```

### 5.3 Get 命中 SSD → 回温 DRAM

```
MmcMetaMgrProxy::Get(key)
  │
  ├── MetaManager::Get(key) → objMeta 中命中 SSD blob (READABLE)
  │
  ├── [Lease: READ_START → LeaseAdd(SSD)]  ← 读保护
  │
  ├── 去重检查: objMeta 中已存在 ALLOCATED 或 WRITE_OK 状态的 DRAM blob?
  │     YES → 说明已有请求在执行回温
  │           等待该 DRAM blob 转为 READABLE 后返回（超时等待，见 8 节）
  │           不重复触发回温
  │     NO  → 继续下面
  │
  ├── 触发回温:
  │     │
  │     ├── Alloc DRAM blob (ALLOC_FORCE_BY_RANK, MEDIA_DRAM, rank=SSD 所在 rank)
  │     │     [Lease: ALLOCATED_OK → LeaseAdd(DRAM) 写保护]
  │     │     AddBlob(DRAM blob) to objMeta  ← 立即加入，ALLOCATED 状态下阻塞后续并发的重复回温（见上方去重检查）
  │     │     [失败: Alloc 失败 → LeaseRemove(SSD) → 返回 MMC_MALLOC_FAILED 给调用方]
  │     │
  │     ├── CopyBlob(key, objMeta, srcBlob(SSD, READABLE), dstBlob(DRAM, ALLOCATED))
  │     │     ├── RPC BlobCopyRequest → SSD 所在 rank 的 LocalService
  │     │     │     LocalService: ubsIoProxy->Get(key, buf, size) → BM write(dst DRAM)
  │     │     ├── RPC 成功 →
  │     │     │     [Lease: WRITE_OK → LeaseRemove(DRAM)]
  │     │     │     UpdateState(DRAM blob, READABLE)
  │     │     │     (此时 key 的 blobs_ = [SSD blob, DRAM blob])
  │     │     │
  │     │     └── RPC 失败 →
  │     │           [回滚] RemoveBlob(DRAM) from objMeta  ← 回滚 AddBlob
  │     │           Free DRAM blob (allocator->Release)
  │     │           [Lease: 成对清理]
  │     │             - LeaseRemove(DRAM) — 清理 ALLOCATED 的写保护
  │     │             - LeaseRemove(SSD) — 清理 READ_START 的读保护
  │     │           [失败: Free 失败 → blob 保持 ALLOCATED 状态被 Lease 锁住，
  │     │            到 TTL 超时前（2s）其他操作无法对其进行 REMOVE_START，
  │     │            打 ERROR 日志并告警]
  │     │           返回错误给调用方
  │     │
  │     ├── [Lease: READ_FINISH → LeaseRemove(SSD)]  ← SSD 读完成
  │     │
  │     └── Promote(key) in LRU
  │
  └── 返回 DRAM blob desc 给 Client
        Client 走原有 BM 读取路径 (bmProxy_->BatchGet)
        [Lease: Client 侧 READ_START → LeaseAdd → 读取 → READ_FINISH → LeaseRemove]
```

**回温中的 Lease 成对清理规则**：
回温涉及两个 blob 的跨状态 Lease 锁定（SSD 的读锁 + DRAM 的写锁），失败时必须成对清理，避免残留 Lease 锁阻塞后续操作。

| 失败点 | 已持有 Lease | 清理动作 |
|--------|------------|---------|
| Alloc DRAM 失败 | SSD(READ_START) | LeaseRemove(SSD) × 1 |
| CopyBlob 失败 | SSD(READ_START) + DRAM(ALLOCATED) | LeaseRemove(DRAM) + LeaseRemove(SSD) |
| UpdateState 失败 | SSD(READ_START) + DRAM(ALLOCATED) | Free DRAM + LeaseRemove(DRAM) + LeaseRemove(SSD) |

**说明**：
- 回温是同步操作：DRAM 分配 + SSD→DRAM 拷贝完成才返回
- 回温后 key 的 blobs_ 中同时存在 SSD Blob 和 DRAM Blob
- RPC 复用现有 `BlobCopyRequest`：src=SSD blob desc, dst=DRAM blob desc，发送到 SSD 所在 rank

### 5.4 Put 流程（不变）

Put 仅写入 HBM/DRAM，不直接写 SSD。SSD 数据唯一来源是 DRAM 淘汰。

### 5.5 Remove 流程

```
Remove(key)
  │
  ├── metaContainer_->Erase(key)
  │     Step 1: 先清理 MetaService 元数据
  │     [失败: Erase 失败 → 返回错误，不继续后续步骤]
  │
  ├── 若 objMeta 含 SSD blob:
  │     └── RPC BlobDeleteRequest → SSD 所在 rank 的 LocalService
  │           Step 2: RPC 到 LocalService 执行 ubsIoProxy_->Delete(key)
  │           [失败: RPC/Delete 失败 → 进入 SSD 孤儿数据回收流程，见 10 节]
  │           (重试由网络模块负责，上层业务不主动重试)
  │
  ├── FreeBlobs(all blobs)
  │     Step 3: RPC 成功后清理 blob 元数据
  │     ├── HBM/DRAM blob → allocator->Free() + [Lease: REMOVE_START → LeaseWait → REMOVING]
  │     ├── SSD blob → 走标准 FreeBlobs: UpdateState(REMOVE_START) → LeaseWait → allocator->Free() → MmcSsdBlobAllocator::Release()
  │     └── [失败: FreeBlobs 失败 → 打 ERROR 日志并告警，人工排查]
  │
  └── PushRemoveList 释放 GVA 映射 (gva2updateMap_)
```

**回滚处理**：
```
Erase 成功 → RPC Delete 失败:
  元数据已删，UBSIO 数据残留 → 进入 10.2 孤儿回收，回写元数据 + 依赖网络层重试 Delete

Erase 成功 → RPC Delete 成功 → FreeBlobs 失败:
  objMeta 中 blob 残留，但实际 UBSIO 数据已删除 → 打 ERROR 日志并告警，人工排查
```

---

## 6. LocalService 变更

### 6.1 初始化流程

```
LocalService::Start()
  │
  ├── 解析配置
  │     ssd.size > 0 ?
  │     YES → ubsIoProxy_->InitUbsIo(deviceId)
  │
  ├── Mount 上报
  │     {rank, HBM}:  {bmAddr=实际GVA, capacity=hbm.size...}
  │     {rank, DRAM}: {bmAddr=实际GVA, capacity=dram.size...}
  │     {rank, SSD}:  {bmAddr=0, capacity=ssd.size...}  ← 新增
  │
  └── 注册 RPC Handler
```

### 6.2 BlobCopyRequest Handler 扩展

现有 `CopyBlob` handler 支持：
- BM → BM: 原有逻辑不变
- BM → SSD: 已有（`dst.mediaType_ == MEDIA_SSD` → `ubsIoProxy_->Put`）
- **SSD → BM（新增）**: `src.mediaType_ == MEDIA_SSD` → `ubsIoProxy_->Get` → `bmProxy_->Write`
  - 不申请临时 buffer 中转，直接将 DRAM blob 的 GVA 传给 UBSIO Get 接口，由 UBSIO 直接写入目标 BM，避免额外内存拷贝

```cpp
Result CopyBlob(const std::string& key, const MmcMemBlobDesc& src, const MmcMemBlobDesc& dst)
{
    if (dst.mediaType_ == MEDIA_SSD) {
        // BM → SSD: 读 BM，写 UBSIO
        void* buf = ...; // BM read
        return ubsIoProxy_->Put(key, buf, src.size_);
    } else if (src.mediaType_ == MEDIA_SSD) {
        // SSD → BM: UBSIO 直接写入 DRAM blob 的 GVA，无需临时 buffer
        return ubsIoProxy_->Get(key, dst.gva_, src.size_);
    } else {
        // BM → BM: 原有逻辑
        return bmProxy_->Copy(src, dst);
    }
}
```

> **注意**: SSD→BM 路径不申请临时 buffer，`ubsIoProxy_->Get` 直接将数据写入 `dst.gva_` 指向的 DRAM 内存。UBSIO 内部支持以 GVA 为目标地址的写入。

---

## 7. Client 侧变更

### 7.1 Get 流程

Client 侧 Get 流程不变——MetaService 在回温后返回 DRAM blob，Client 走原有 BM 读取路径。Client 无需感知 SSD。

### 7.2 BatchGet

同 Get，MetaService 对每个命中 SSD 的 key 执行回温，返回的均为内存层 Blob。

### 7.3 Exist / Query

Exist/Query 在阶段 A 改造后可直接在 metaContainer 中命中 SSD key，不需要 fallback 到 UBSIO。保留现有 UBSIO fallback 作为老版本兼容兜底。

---

## 8. ⚠️ Lease 机制并发优化 [标红]

### 8.1 问题

当前 lease 机制下，Blob 处于 ALLOCATED 或 WRITE_OK 状态时对外不可见。如果 Get 请求恰好命中正在进行中的 Put 写入或 SSD 回温写入的 Blob，会返回 `MMC_UNMATCHED_KEY`，导致调用方误判数据不存在。

### 8.2 影响场景

| 场景 | 写入方 | 读取方 | 问题 |
|------|--------|--------|------|
| Put 写入中 | Client Put → Alloc + Writing | 其他 Client Get | Get 找不到 ALLOCATED/WRITE_OK 状态的 Blob |
| SSD 回温中 | MetaService Rewarm → Alloc DRAM + CopyBlob | 其他 Client Get | 同上 |
| 淘汰写入中 | EvictCallBack → Alloc SSD + CopyBlob | 淘汰完成后 DRAM 被 Free | DRAM 在 SSD 写完前保持 READABLE，本场景无问题 |

### 8.3 优化方案

**Get 请求在 Blob 为 ALLOCATED 或 WRITE_OK 状态时，以超时读锁方式等待，直到写入完成（转为 READABLE），然后进行并发读取。**

```
Get(key)
  │
  ├── Query objMeta → 找到 Blob
  │     │
  │     ├── Blob state == READABLE → 正常返回，持有读锁
  │     │
  │     ├── Blob state == ALLOCATED / WRITE_OK
  │     │   → 等待（超时时间 2ms）
  │     │   → 写入完成 (READABLE) → 返回，持有读锁
  │     │   → 超时 → 返回错误 MMC_TIMEOUT
  │     │
  │     └── Blob state == REMOVING / NONE → 返回 MMC_UNMATCHED_KEY
```

### 8.4 实施要点

- 等待机制基于条件变量或读写锁，不影响其他 key 的正常访问
- 超时时间可配置（建议新增 `ock.mmc.client.read_lock_timeout_ms`，默认 2ms）
- 此优化适用于 **Put 写入** 和 **SSD 回温写入** 两种场景
- 需要修改 `MmcMemBlob::UpdateState` 中的 lease 等待逻辑，或新增读写锁机制

### 8.5 与现有状态转换表的兼容性

现有 `mmc_blob_state.cpp:58-66` 状态转换表覆盖了 ALLOCATED→READABLE 的写保护和 READABLE→REMOVING 的读保护。本次新增的"ALLOCATED/WRITE_OK 状态下的超时等待"机制，本质上是**在 Get 的查询路径上增加一个等待点**，而非扩展状态转换表：

- **不修改状态转换表**：ALLOCATED ↔ READABLE ↔ REMOVING 三态保持不变
- **在 `MmcMetaManager::Get()` 中增加状态判断**：查到 blob 后，若 state == ALLOCATED 或 WRITE_OK → 进入 cond_wait，等到 state == READABLE 后返回
- **ALLOCATED_OK 的 LeaseAdd 保持不变**：写入方不受影响，写完 UpdateState(WRITE_OK/READABLE) 后 notify_all 唤醒等待的读方
- **超时保护**：若写入方异常（如写入超时），等待方最多等 `read_lock_timeout_ms` 后返回 `MMC_TIMEOUT`，避免无限阻塞

---

## 9. 错误处理

| 故障场景 | 处理策略 |
|----------|----------|
| DRAM→SSD 淘汰时 `ubsIoProxy_->Put` 失败 | 直接删除该 key（Free DRAM blob + Erase metaContainer），不保留 |
| SSD→DRAM 回温时 `ubsIoProxy_->Get` 失败 | 异步 Free 已分配的 DRAM blob，返回错误给调用方 |
| SSD→DRAM 回温时 DRAM Alloc 失败 | 返回错误给调用方 `MMC_MALLOC_FAILED` |
| SSD 淘汰时 `ubsIoProxy_->Delete` 失败 | 元数据已删除，进入第 10 节"SSD 元数据同步"孤儿数据回收流程 |
| Remove 含 SSD blob 时 Delete 失败 | 同上 |
| MetaService 重启 | SSD Allocator 通过 Backup 恢复重建；SSD Blob 在 RebuildMeta 中按 `mediaType_` 分流恢复 |

### 9.1 RebuildMeta 按介质类型分流（m5）

MetaService 重启后，`RebuildMeta` 遍历 Backup 恢复的 `blobMap`，按 blob 的 `mediaType_` 字段分流：

```
RebuildMeta(blobMap)
  │
  ├── 遍历 blobMap 中每个 {key, MmcMemBlobDesc}
  │     │
  │     ├── mediaType_ == MEDIA_SSD ?
  │     │   YES → MmcSsdBlobAllocator::BuildFromBlobs(blobMap)
  │     │         累加 allocatedSize_（仅容量统计，不涉 addressTree_）
  │     │         构造 MmcMemBlob(rank, gva=0, size, MEDIA_SSD, READABLE)
  │     │
  │     └── NO  → MmcBlobAllocator::BuildFromBlobs(blobMap)
  │               重建 addressTree_+sizeTree_（原有逻辑）
  │
  └── metaContainer_->Insert(key, objMeta)
```

`MmcMemBlobDesc` 的序列化已包含 `mediaType_` 字段，无需格式变更。

---

## 10. SSD 元数据同步与一致性保证

SSD 不同于 HBM/DRAM——HBM/DRAM 的 blob 生命周期完全由 MetaService 控制，数据与元数据一致性强。但 SSD 淘汰、Remove、故障恢复等场景下，元数据（metaContainer）与实际数据（UBSIO）可能出现不一致。本章节系统描述同步机制。

### 10.1 场景 A — Leader 切换后的 SSD 元数据恢复

K8s HA 模式下，Leader 切换后新主从 Backup 恢复 MetaContainer。

**流程**:
```
新 Leader 选举成功
  │
  ├── Step 1: 从 Backup 加载 MetaContainer（blobMap）
  │     RebuildMeta 按 mediaType_ 分流（见 9.1 节）
  │     MEDIA_SSD blob → MmcSsdBlobAllocator::BuildFromBlobs
  │
  ├── Step 2: 各 LocalService 重新 Mount 上报
  │     LocalService 启动时自行恢复 UBSIO 状态，通过 Mount 上报
  │     本节点 SSD 容量信息，MetaService 据此重建 {rank, MEDIA_SSD} Allocator
  │
  ├── Step 3: LocalService 自主清理孤儿数据
  │     LocalService 遍历自身 UBSIO 现有 key，与 MetaService 下发的
  │     有效 key 集合做 diff，清理本节点孤儿数据
  │     (由 LocalService 驱动，不通过 MetaService 直接调用 UBSIO ListKeys)
  │
  └── Step 4: MetaService 侧 diff
        ├── 在 MetaContainer 但对应 LocalService 不在线 → 保留元数据等待
        └── 两边都在线且一致 → 正常，无需处理
```

### 10.2 场景 B — Delete 失败后的元数据回写

SSD 淘汰或 Remove 时，流程为"先 Erase metaContainer → 后 RPC Delete UBSIO（同步，在 FreeBlobs 之前）"。若 Delete 失败，元数据已删除，SSD 数据成为"孤儿"。

**回收流程**:
```
ubsIoProxy_->Delete(key) 失败
  │
  ├── Step 1: 构造该 key 的 MmcMemBlobDesc
  │     desc = {rank=当前rank, gva=0, size=原SSD blob.size, mediaType=MEDIA_SSD}
  │
  ├── Step 2: 将 SSD blob 写回 MetaContainer
  │     ├── 查询 metaContainer_ 中是否已有该 key
  │     │   ├── 已有 objMeta → AddBlob(ssdBlob) 到现有 objMeta
  │     │   └── 不存在    → new MmcMemObjMeta() → AddBlob(ssdBlob) → metaContainer_->Insert(key, objMeta)
  │     ├── 标记该 key 为 "待重试删除"（设置 flag 或 record）
  │     └── [失败: Insert/AddBlob 失败 → 打 ERROR 日志并告警，人工介入]
  │
  ├── Step 3: 异步重试 Delete
  │     通过 Backoff 机制重试（间隔: 1s, 5s, 30s）
  │     ├── 成功 → 再次 Erase metaContainer → 正常结束
  │     └── 全部失败 → 保留元数据（标记），等待下次 SSD 水线淘汰时重新触发
  │
  └── 告警: 连续 3 次 Delete 失败 → 上报告警 → 人工介入
```

**触发条件**: 仅在 SSD 淘汰（5.2 节）和 Remove（5.5 节）中 Delete 失败时触发。

### 10.3 一致性保证总结

| 场景 | 元数据状态 | 实际数据状态 | 恢复方式 | 触发条件 |
|------|-----------|-------------|---------|---------|
| Leader 切换 | 从 Backup 恢复 | UBSIO 可能有残留 | diff + 清理孤儿 (10.1) | Leader 选举后自动 |
| Delete 失败（淘汰） | 已 Erase | UBSIO 仍有数据 | 回写元数据 + 重试 Delete (10.2) | Delete 失败时自动 |
| Delete 失败（Remove） | 已 Erase | UBSIO 仍有数据 | 同 10.2 | Delete 失败时自动 |
| MetaService 崩溃 | 从 Backup 恢复 | UBSIO 可能有残留 | 同 10.1 | Leader 选举后自动 |

---

## 11. 改动文件清单

| 文件 | 改动类型 | 说明 |
|------|----------|------|
| `config/mmc-local.conf` | 改 | 新增 `ssd.size` |
| `config/mmc_config_const.h` | 改 | 新增 SSD 配置常量，删除 `UBS_IO_ENABLE` |
| `config/mmc_configuration.h` | 改 | 新增 SSD 配置加载与校验 |
| `include/mmc_def.h` 等 | 改 | `mmc_local_service_config_t` 新增 SSD 字段，删除 `ubsIoEnable` |
| `entities/mmc_mem_obj_meta.cpp` | **验证** | `FreeBlobs` 对 MEDIA_SSD 走标准流程（MmcSsdBlobAllocator::Release 多态）；`MoveTo` 逻辑不变 |
| `meta_service/mmc_meta_manager.cpp` | 改 | `CopyBlob`: SSD 目标走 Alloc；`MoveBlob`: 不 Erase，改为 InsertLru(MEDIA_SSD)；`EvictCallBackFunction`: 同 rank SSD 判断；新增 SSD→DRAM 回温逻辑 |
| `meta_service/mmc_meta_manager.h` | 改 | 新增回温相关方法声明 |
| `meta_service/mmc_meta_container_lru.cpp` | **验证** | 确认 SSD key 在 LRU 中不参与内存淘汰 |
| `meta_service/mmc_meta_mgr_proxy.h` | 改 | `Get` 中增加 SSD 命中回温逻辑 |
| `local_service/mmc_local_service_default.cpp` | 改 | 新增 SSD 初始化；`CopyBlob` handler 新增 SSD→BM 方向 |
| `client/mmc_client_default.cpp` | **验证** | Client 侧无需感知 SSD（MetaService 透明回温） |
| `under_api/ubs_io/mmc_ubs_io_proxy.h` | **无** | 接口已完整 |
| `entities/mmc_blob_state.h` | **无** | 状态枚举不变 |
| `entities/mmc_mem_blob.h` | **无** | 已兼容 SSD |
| `meta_service/mmc_blob_allocator.h` | 改 | 派生 `MmcSsdBlobAllocator` 子类，覆写 Alloc/Release/CanAlloc/BuildFromBlobs |
| `meta_service/mmc_global_allocator.h` | 改 | `Mount` 对 MEDIA_SSD 创建 MmcSsdBlobAllocator 实例 |
| `entities/mmc_blob_common.h` | **无** | 已兼容 SSD |

---

## 12. 测试要点

### 12.1 功能测试

- [ ] DRAM 水线触发 → 数据正确淘汰到 SSD → key 仍可 Exist/Get
- [ ] SSD 水线触发 → 最冷 key 的 SSD 数据被 Delete → key 不存在
- [ ] Get 命中 SSD → 自动回温到 DRAM → 数据正确返回
- [ ] Get 命中 SSD 但 DRAM 分配失败 → 返回错误
- [ ] 跨 rank Get 命中 SSD（数据在 rank A 的 SSD，rank B 发起 Get）→ 正确回温
- [ ] Remove 含 SSD blob 的 key → 元数据删除 + UBSIO Delete
- [ ] Put 多副本 → 不落 SSD
- [ ] 同 rank 已有 SSD blob 时 DRAM 淘汰 → 仅删 DRAM
- [ ] MetaService HA Leader 切换 → SSD Allocator + metaContainer 从 Backup 正确恢复
- [ ] 多个 DRAM 副本淘汰到不同 rank 的 SSD → 各自产生独立 SSD 副本

### 12.2 异常测试

- [ ] 淘汰写 SSD 时 UBSIO Put 失败 → key 被删除，WARN 日志记录
- [ ] 回温读 SSD 时 UBSIO Get 失败 → 返回错误，DRAM blob Lease 成对清理
- [ ] 回温 Alloc DRAM 失败 → LeaseRemove(SSD)，返回 MMC_MALLOC_FAILED
- [ ] SSD 淘汰 Erase metaContainer 成功但 Delete 失败 → 元数据回写 → 重试 Delete（10.2）
- [ ] Remove 含 SSD blob 但 Delete 失败 → 孤儿数据回收流程正常
- [ ] Leader 切换后 UBSIO 存在孤儿数据 → diff + 异步清理 (10.1)
- [ ] 回温 CopyBlob 失败 → LeaseRemove(DRAM) + LeaseRemove(SSD) 成对清理

### 12.3 并发测试 [标红]

- [ ] Put 写入中并发 Get 同一 key → Get 等待写入完成后正确返回
- [ ] SSD 回温中并发 Get 同一 key → Get 等待回温完成后正确返回
- [ ] 多个 Get 同时命中 SSD 同一 key → 仅触发一次回温，其余等待

### 12.4 性能测试

- [ ] SSD 淘汰对 DRAM 分配延迟的影响（异步，预期无影响）
- [ ] SSD 回温的首字节延迟（TTFT）
- [ ] 三级缓存下的整体命中率

---

## 13. 待定项

以下事项本次不纳入范围，标记为后续迭代：

| 事项 | 说明 |
|------|------|
| 跨 rank SSD 回温 | 当前仅支持同 rank 内 SSD→DRAM 回温。跨 rank 场景需 midBlob 中转方案（在读取端分配临时 DRAM buffer，通过两跳 RPC: SSD rank→读取 rank→读取方），列入后续迭代 |
| 按介质独立水线 | 当前 HBM/DRAM/SSD 共用一套水线参数。本次为快速实现参照既有配置，后续根据线上验证情况决定是否为 SSD 新增独立水线配置（如 `ock.mmc.evict_threshold_ssd_high/low`） |
| SSD 写入带宽限制 | 大量淘汰写入 SSD 时的流控，防止打满 SSD IO |
| SSD 预热 | 系统启动时将指定数据预载到 SSD |
| 回温失败同 rank 直通读 | 回温过程中若 Alloc DRAM Blob 失败或 CopyBlob（BM read）失败，且 Get 请求的目标 rank 与数据所在 SSD rank 为同一个，则跳过 DRAM 缓存层，直接从 SSD 读取数据到用户传入的 buffer 地址（直通读），避免回温失败导致请求整体失败 |
| 同节点跨 rank SSD 读取优化 | [待讨论] 当 Get 请求的目标 rank 与 SSD 数据所在 rank 不同但位于同一物理节点时，是否可以直接通过本地 SSD 读取数据返回给请求方，而不走跨 rank RPC 中转。优点是减少网络跳数和延迟，缺点是需要 LocalService 能感知跨 rank 的 SSD 数据分布、增加 LocalService 间的协调复杂度。具体方案待后续讨论确定 |

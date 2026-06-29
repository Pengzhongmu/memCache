# SSD 回温与淘汰优化方案

## 背景

当前开启 SSD 后遇到两类问题：
1. DRAM 容量不足时，回温操作与业务 put 抢内存，导致 put 和 get 都有失败
2. 内存充足时，带 SSD 的 TTFT 反而不如不带 SSD

优化目标：最大化命中率，提升淘汰和回温速率。

---

## 当前架构梳理

### Get 路径（回温发生在同步路径）

```
MmcMetaMgrProxy::Get
  → metaMangerPtr_->Get(key, operateId, filterPtr, objMeta)
    → metaContainer_->Get(key, memObj)          // LRU lookup
    → metaContainer_->Promote(key)              // LRU 提升
    → FillObjMetaWithRewarm(key, ...)            // 核心逻辑
      → 遍历 blobs，分类：
          selectedBlob (上层READABLE)
          pendingBlob  (上层ALLOCATED)
          lowerBlob    (底层READABLE，如SSD)
      → 情况1: selectedBlob 存在 → 直接返回
      → 情况2: pendingBlob + lowerBlob → 等待回温完成(100ms) → 返回
      → 情况3: 仅 lowerBlob(SSD) 存在 → RewarmBlob(分配DRAM → RPC CopyBlob SSD→DRAM)
      → 情况4: 仅 pendingBlob 存在 → 写入进行中，返回空
```

### 淘汰路径（异步）

```
CheckAndEvict(mediaType, wantAllocSize)
  → GetNeedEvictList()  // 按阈值判断哪些介质需要淘汰
  → MultiLevelElimination()
    → 对每个 key 调用 EvictCallBackFunction()
      → 无下层介质 → REMOVE
      → 有下层介质 → 异步 MoveBlob（单个 key 一个任务 → Enqueue）
```

### 回温发生时的问题

- `RewarmBlob` 直接调用 `globalAllocator_->Alloc`，没有预先 CheckAndEvict
- 如果 Alloc 失败，Get 直接返回 MMC_ERROR，不会 fallback 到 SSD 读
- 并发回温 + put 同时抢 DRAM，谁慢谁失败

---

## 特性一：回温内存水位控制

### 目标

约束回温可使用的 DRAM 内存上限，防止回温挤占业务 put 的内存空间。

### 方案

**新增配置项**：`ock.mmc.rewarm.dram_watermark`，默认值 90
- 语义：DRAM 使用率超过 watermak 时拒绝新回温
- 粒度：per-rank（数据只在同 rank 上下游动）
- 管理：通过 MetaService 全局配置

**实现流程**：

```
RewarmBlob 入口:
  1. 计算同 rank DRAM 使用率
  2. 如果 使用率 > watermark → 跳过回温，lowerBlob 作为 selectedBlob 返回
      （fallback: client 直接从 SSD 读取，不返回 ERROR）
  3. 否则 → 正常执行 RewarmBlob
```

---

## 特性二：回温失败时同步淘汰 + Blob 复用

### 目标

当 `RewarmBlob::Alloc` 因 DRAM 不足失败时，同步淘汰 LRU 尾部一个同 rank 的 DRAM key
到 SSD，被淘汰的 DRAM blob 直接复用到回温 key 下管理，避免 free→alloc 竞争窗口。

### Blob 复用可行性分析

- **结构层面**：`RemoveBlobs()` 仅从 objMeta 链表 erase，不调 free。`AddBlob()` 将 blob
  加入新 objMeta。物理转移可行。
- **状态机层面**：DRAM blob 的状态全程为 READABLE，无需变更。RPC CopyBlob(SSD→DRAM)
  只是覆盖写入数据，不改变 blob 状态。无状态机阻碍。
- **Size 约束**：`AddBlob` 校验 `size_ != blob->Size()`。淘汰候选需从 LRU 尾部找
  **同 rank + 非 READING + size 匹配** 的 DRAM blob。
- **GVA 映射**：回温路径 Alloc 不带 `GVA_MALLOC_MASK`，blob 不在 `gva2updateMap_` 中，
  无需更新映射。

**新增配置项**：`ock.mmc.rewarm.sync_evict_max_attempts`，默认值 1

**淘汰约束**：跳过状态为 READING 的 blob（正在被读的），防止踢到热数据。

**实现流程**：

```
RewarmBlob(key_A):
  持有 objMeta_A.lock
  → 1. 计算同 rank DRAM 使用率，超 watermark → SSD fallback
  → 2. Alloc(dstMedia=DRAM) → 成功 → 继续正常回温
                           → 失败 → 进入同步淘汰+复用

  同步淘汰+复用:
    a. 从 LRU 尾部找候选 key_B（同 rank DRAM，非 READING，blob size == key_A size）
       找不到 → objMeta_A.unlock → SSD fallback
    b. objMeta_A.unlock()
    c. Lock objMeta_B
    d. 为 key_B 分配 SSD blob
    e. RPC CopyBlob(key_B, DRAM→SSD)  // 保护 key_B 的数据到 SSD
    f. UpdateState(SSD blob, WRITE_OK) → READABLE
    g. RemoveBlobs: 从 objMeta_B 摘除 DRAM blob（不调 free）
    h. Unlock objMeta_B
    i. Lock objMeta_A
    j. 重新验证 objMeta_A 状态（可能已被其他线程改变）:
       - objMeta_A 已有 DRAM READABLE → 放弃（其他线程已完成回温）
       - objMeta_A 被删 → 释放复用的 DRAM blob，返回 MMC_ERROR
       - 状态未变 → 继续
    k. AddBlob: 将 DRAM blob 挂到 objMeta_A 下（size 已匹配）
    l. Unlock objMeta_A
    m. RPC CopyBlob(key_A, SSD→DRAM)  // DRAM blob 数据覆盖，状态仍 READABLE
    n. InsertLru(key_A, MEDIA_DRAM)
    o. 返回成功
```

---

## 特性三：批量淘汰（方案 A）

### 目标

同 rank 的 DRAM→SSD 淘汰合并为一次批量 RPC，减少消息数量和线程切换开销。

### 方案

**新增配置项**：`ock.mmc.evict_batch_max_size`，默认值 32
- 单次批量淘汰最多包含的 blob 数量
- 超过上限时拆分为多次批量 RPC

**新增消息类型**：`BatchBlobCopyRequest`/`BatchBlobCopyResponse`
- Request：携带多个 { key, srcBlobDesc, dstBlobDesc } 对
- Response：逐 key 返回结果，成功/失败的 key 都带回

**约束**：不攒不等待（空间诉求实时），达到 batch 上限即发，遍历结束不足上限也发。

**实现流程**：

```
CheckAndEvict → MultiLevelElimination:
  维护 std::map<uint32_t, std::vector<EvictCandidate>> rankBuffer

  对每个 key 调用 EvictCallBackFunction:
    - REMOVE: 直接 PushRemoveList（不变）
    - MOVE_DOWN(DRAM→SSD):
        → 收集到 rankBuffer[rank].push({key, objMeta, srcBlobDesc})
        → 当 rankBuffer[rank].size() >= batch_max_size:
            → Enqueue BatchMoveBlob(rank, candidates)
            → rankBuffer[rank].clear()

  遍历结束:
    → 每个非空 rankBuffer[rank] → Enqueue BatchMoveBlob
```

**BatchMoveBlob 异步任务内部**：

```
BatchMoveBlob(rank, candidates):
  1. Pre-alloc: 给每个 candidate 分配 SSD blob
     分配失败的 key 从 candidates 中剔除
  2. 组装 BatchBlobCopyRequest（多个 src→dst 对）
  3. 一次 RPC SyncCall 批量复制
  4. 根据 Response 逐 key 处理:
     成功:
       - UpdateState(SSD blob, WRITE_OK)
       - objMeta.AddBlob(SSD)
       - FreeBlobs(DRAM)
       - InsertLru(key, MEDIA_SSD)
     失败:
       - 释放该 key 的 SSD blob
       - 保留 DRAM blob（不移除 LRU）
       - 记录失败原因
  5. 部分成功部分失败 → 成功的已转移，失败的保留原状
```

---

## 特性四：TTFT 劣化问题定位

### 问题

开启 SSD 后，即使 DRAM 命中（不走回温），TTFT 也比纯 DRAM 场景差。

### 可能原因

1. `FillObjMetaWithRewarm` 中 blob 遍历开销（纯 DRAM 只有 1-2 个 blob，带 SSD 后多了 SSD blob）
2. LRU Promote 行为变化（SSD entry 参与 LRU 竞争）
3. 其他锁竞争（SSD 相关路径持有锁时间变化）

### 定位方案：分段打点

| 打点 | 位置 | 目的 |
|------|------|------|
| TP_MMC_META_GET_CONTAINER_LOOKUP | `metaContainer_->Get(key)` | LRU lookup 耗时 |
| TP_MMC_META_GET_LRU_PROMOTE | `metaContainer_->Promote(key)` | LRU promote 耗时 |
| TP_MMC_META_GET_FILL_META | `FillObjMetaWithRewarm()` 整体 | Core 指标 |
| TP_MMC_META_GET_FILL_META_BLOB_SCAN | for 循环遍历 blob | 遍历分类耗时 |
| TP_MMC_META_GET_FILL_META_FAST_PATH | DRAM READABLE 直接命中 | 快速路径耗时 |
| TP_MMC_META_GET_FILL_META_REWARM_PATH | 触发回温路径 | 回温路径耗时 |
| TP_MMC_META_GET_FILL_META_WAIT_REWARM | 等待回温完成 | 并发回温等待耗时 |

### 对比方案

- **A 组**：纯 DRAM（`ock.mmc.local_service.storage.size = 0`）
- **B 组**：DRAM + SSD（正常配置，有数据在 SSD 上）

两组跑相同 Get 请求（命中 DRAM），对比各分段耗时。

---

## 配置项汇总

| 配置项 | 默认值 | 说明 |
|--------|--------|------|
| `ock.mmc.rewarm.dram_watermark` | 90 | per-rank DRAM 使用率上限，超阈值拒绝回温 |
| `ock.mmc.rewarm.sync_evict_max_attempts` | 1 | 回温 Alloc 失败时同步淘汰最大尝试次数 |
| `ock.mmc.evict_batch_max_size` | 32 | 批量淘汰单次 RPC 最多携带的 blob 数量 |

---

## 已确认

1. `BatchBlobCopyRequest`/`BatchBlobCopyResponse` 消息格式按需求设计，LocalService 侧有现成接口
2. 同步淘汰单一尝试足够，默认值 1
3. 回温水线不区分介质，对 RewarmBlob 所有 dest 介质（HBM/DRAM）统一生效

# ubsio 接口语义分析

ubsio（`libubsio_kvc.so`）的真身是一个 SSD 上的 KV 存储引擎。上层把 key-value 发下来，它负责落到 SSD 上持久化；读的时候从 SSD 取回来。

**桩策略**: 用 `std::map<std::string, std::string>` + `std::mutex` 替代 SSD，纯内存 CRUD。

---

## 接口列表（13 个）

### 1. UbsioKvCacheInit

```c
int32_t UbsioKvCacheInit(int32_t deviceId);
```

**初始化 SSD KV 引擎。** 传入设备 ID，告诉它用哪块 SSD。内部可能做打开设备、初始化 B+ 树 / LSM 之类的元数据结构、预分配缓冲区。

**桩**: 直接返回 0。

### 2. UbsioKvCachePut

```c
int32_t UbsioKvCachePut(const char *key, void *buf, size_t length, uint32_t flags);
```

**写入一个 KV 对。** 把 `buf` 指向的 `length` 字节数据以 `key` 为键写入 SSD。`flags` 可能是压缩、覆盖策略等。

**桩**: key 转 string，value 按字节拷贝到 string，存入 `std::map`。返回 0 成功、-1 失败（key 或 buf 为 nullptr 时）。

### 3. UbsioKvCacheGet

```c
int32_t UbsioKvCacheGet(const char *key, void *buf, size_t length, uint32_t flags);
```

**读取一个 key 对应的 value。** 调用方提供 `buf` 和它能容纳的 `length`，ubsio 从 SSD 读到 buf 里。如果 value 的实际大小超过了 `length`，buf 放不下，返回 -1。

**桩**: 查 map，memcpy 到 buf。key 不存在或容量不足返回 -1。

### 4. UbsioKvCacheExist

```c
bool UbsioKvCacheExist(const char *key, uint32_t flags);
```

**检查 key 是否存在。** 只查元数据不读数据本身，比 Get 开销小。

**桩**: 查 map，返回 true/false。key 为 nullptr 返回 false。

### 5. UbsioKvCacheDelete

```c
int32_t UbsioKvCacheDelete(const char *key, uint32_t flags);
```

**删除 key。** 从 SSD 上释放该 key 占用的空间。如果 key 不存在返回 -1。

**桩**: map.erase，擦除成功返回 0，不存在返回 -1。

### 6. UbsioKvCacheGetLength

```c
int32_t UbsioKvCacheGetLength(const char *key, size_t *length, uint32_t flags);
```

**只查 value 长度，不取数据。** 类似 Exist 的增强版——不仅知道存在，还知道多大。调用方可以先用它拿到 size 再分配 buf 去 Get。

**桩**: 查 map 返回 `value.size()`。

### 7. UbsioKvCacheBatchPut

```c
int32_t UbsioKvCacheBatchPut(const char **keys, uint32_t keys_count, void **bufs,
                              size_t *lengths, int *results, uint32_t flags);
```

**批量写入。** 一次调用把多个 KV 对落盘，减少系统调用开销。每个 key 的操作结果独立写入 `results[i]`，某个失败不影响其他。

**桩**: 遍历 keys_count，逐个存进 map。某个 key 或 buf 为空时 `results[i] = -1`，其余正常。

### 8. UbsioKvCacheBatchGet

```c
int32_t UbsioKvCacheBatchGet(const char **keys, uint32_t keys_count, void **bufs,
                              size_t *lengths, int *results, uint32_t flags);
```

**批量读取，UBSIO 负责分配内存。** 和单条 Get 的关键区别——调用方只提供 key 数组，**不提供 bufs**。ubsio 内部 malloc 每个 value 的缓冲区，把指针填入 `bufs[i]`，长度填入 `lengths[i]`。调用方用完后必须调 `BatchFree` 释放这些内存。

**桩**: 查 map，对每个存在的 key 做 `malloc + memcpy`，设置 `bufs[i]`、`lengths[i]`。分配的内存记录到全局 `gAllocatedBuffers` 列表，供后续 `BatchFree` 释放。

### 9. UbsioKvCacheBatchGetDirect

```c
int32_t UbsioKvCacheBatchGetDirect(const char **keys, uint32_t keys_count, void ***bufs,
                                    size_t **lengths, uint32_t lengths_rows, uint32_t lengths_cols,
                                    int *results, uint32_t flags);
```

**批量读取 + HBM 直接传输。** 这是最高性能路径——数据直接写到 NPU 的 HBM 内存而不是主存 DRAM。`bufs` 和 `lengths` 都是二维的（rows×cols），ubsio 需要为它们也分配内存。

**桩**: 因为桩环境没有 NPU，这个语义无法模拟，简化处理，只标记全部 results 为成功（0）。

### 10. UbsioKvCacheBatchExist

```c
int32_t UbsioKvCacheBatchExist(const char **keys, uint32_t keys_count,
                                bool *results, uint32_t flags);
```

**批量检查存在性。** 遍历 key 数组，每个结果写 `results[i]`。

**桩**: 逐条查 map，key 为 nullptr 时 results[i] = false。

### 11. UbsioKvCacheBatchDelete

```c
int32_t UbsioKvCacheBatchDelete(const char **keys, uint32_t keys_count,
                                 int32_t *results, uint32_t flags);
```

**批量删除。** 遍历 key 数组，每个独立的删除结果写 `results[i]`。

**桩**: 逐条 erase，擦除成功 0，不存在 -1。

### 12. UbsioKvCacheBatchGetLength

```c
int32_t UbsioKvCacheBatchGetLength(const char **keys, uint32_t keys_count,
                                    size_t *lengths, int32_t *results, uint32_t flags);
```

**批量获取长度。** 遍历 key 数组，写入 `lengths[i]` 和操作结果 `results[i]`。

**桩**: 逐条查 map，key 不存在时 results[i] = -1。

### 13. UbsioKvCacheBatchFree

```c
int32_t UbsioKvCacheBatchFree(void **bufs, uint32_t keys_count);
```

**释放 BatchGet 分配的内存。** 把之前 BatchGet malloc 出来的所有 bufs[i] free 掉，同时从内部跟踪列表中移除。

**桩**: 遍历 bufs，逐个 free 并从 `gAllocatedBuffers` 中移除。

---

## 全局状态汇总

| 状态 | 类型 | mutex |
|------|------|-------|
| KV 存储本体 | `std::map<std::string, std::string>` | `gUbsioMutex` |
| BatchGet 分配跟踪 | `std::vector<void*>` | `gBufferMutex` |

## 与现有 UT mock 的关系

`test/ut/mock/ubsio/mock_ubsio_api.cpp` 已经实现了全部 13 个符号的进程内 mock，本桩可以基于它调整：
- 保持相同的全局状态结构和 mutex 保护模式
- 独立 cmake 构建，不放在 UT 目录下
- 产物作为独立 .so 通过 LD_PRELOAD 使用，而非链接进测试可执行文件

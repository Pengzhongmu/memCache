# ubsio Hook Stub 实现计划

## 1. 产物目标

一个独立的 CMake 项目，构建产物 `libubsio_kvc.so`，通过 `LD_PRELOAD` 加载后可完整替代真实 `libubsio_kvc.so`。

## 2. 目录与文件

```
test/e2e/hook/
├── CMakeLists.txt            # 独立 CMake 项目
├── hook_ubsio_api.cpp        # 13 个 UbsioKvCache* 符号实现（约 300 行）
└── README.md                 # 构建与使用说明
```

## 3. CMakeLists.txt

```cmake
cmake_minimum_required(VERSION 3.12)
project(hook_ubsio LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(hook_ubsio SHARED hook_ubsio_api.cpp)

# 产物名与真库一致: libubsio_kvc.so
set_target_properties(hook_ubsio PROPERTIES OUTPUT_NAME "ubsio_kvc")

# pthread 用于 std::mutex
target_link_libraries(hook_ubsio PRIVATE pthread)
```

说明：
- 不依赖 memcache 主构建系统，不 include 项目头文件
- 不需要 `mmc_types.h` / `mmc_functions.h` — 直接返回原始 int32_t/bool
- 不需要 `dlfcn.h` — 纯函数实现，不做 dlopen 转发

## 4. hook_ubsio_api.cpp 结构

### 4.1 文件整体布局

```
版权头 (Mulan PSL v2)
#include <cstring>      // memcpy
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include <algorithm>    // std::find

// === 全局状态 ===
static std::map<std::string, std::string> g_storage;
static std::mutex g_storage_mutex;

static std::vector<void *> g_allocated;   // BatchGet 分配跟踪
static std::mutex g_allocated_mutex;

// === 13 个 extern "C" 函数 ===
extern "C" int32_t UbsioKvCacheInit(int32_t deviceId, uint64_t ssdSize) { ... }
extern "C" int32_t UbsioKvCachePut(...) { ... }
// ... 其余 11 个
```

### 4.2 全局状态

| 变量 | 类型 | mutex | 说明 |
|------|------|-------|------|
| `g_storage` | `std::map<std::string, std::string>` | `g_storage_mutex` | KV 存储本体，key→value(bytes) |
| `g_allocated` | `std::vector<void*>` | `g_allocated_mutex` | BatchGet 分配的缓冲区指针列表 |

都用 `static` 限定文件作用域（非 `g_` 前缀全局符号，避免与链接的其他 .so 冲突）。

### 4.3 各函数实现细节

#### (1) UbsioKvCacheInit

```c
int32_t UbsioKvCacheInit(int32_t deviceId, uint64_t ssdSize)
```

- 签名依据: `dl_ubsio_api.h` 中 `ubsio_client_initFunc` = `int32_t (*)(int32_t, uint64_t)`
- **注意**：现有 UT mock (`mock_ubsio_api.cpp`) 只写了单参数版，那是 C 调用惯例下碰巧工作的 bug，本桩必须两参数
- 实现: `(void)deviceId; (void)ssdSize; return 0;`

#### (2) UbsioKvCachePut

```c
int32_t UbsioKvCachePut(const char *key, void *buf, size_t length, uint32_t flags)
```

- 入参校验: `key == nullptr || buf == nullptr` → `return -1`
- 忽略 `flags`
- `lock_guard(g_storage_mutex)` → `g_storage[key] = std::string(static_cast<char*>(buf), length)` → `return 0`

#### (3) UbsioKvCacheGet

```c
int32_t UbsioKvCacheGet(const char *key, void *buf, size_t length, uint32_t flags)
```

- 入参校验: `key == nullptr || buf == nullptr` → `return -1`
- `lock_guard` → `auto it = g_storage.find(key)` → 不存在 `return -1` → `it->second.size() > length` → `return -1` → `memcpy(buf, it->second.c_str(), it->second.size())` → `return 0`

#### (4) UbsioKvCacheExist

```c
bool UbsioKvCacheExist(const char *key, uint32_t flags)
```

- 入参校验: `key == nullptr` → `return false`
- `lock_guard` → `return g_storage.find(key) != g_storage.end()`

#### (5) UbsioKvCacheDelete

```c
int32_t UbsioKvCacheDelete(const char *key, uint32_t flags)
```

- 入参校验: `key == nullptr` → `return -1`
- `lock_guard` → `return g_storage.erase(key) > 0 ? 0 : -1`

#### (6) UbsioKvCacheGetLength

```c
int32_t UbsioKvCacheGetLength(const char *key, size_t *length, uint32_t flags)
```

- 入参校验: `key == nullptr || length == nullptr` → `return -1`
- `lock_guard` → 查找 → 不存在 `return -1` → `*length = it->second.size()` → `return 0`

#### (7) UbsioKvCacheBatchPut

```c
int32_t UbsioKvCacheBatchPut(const char **keys, uint32_t keys_count, void **bufs,
                              size_t *lengths, int *results, uint32_t flags)
```

- 外层入参校验: `keys && bufs && lengths && results` 任一为空 → `return -1`
- `lock_guard` → `for (i = 0; i < keys_count; i++)`
  - `keys[i] == nullptr || bufs[i] == nullptr` → `results[i] = -1; continue;`
  - `g_storage[keys[i]] = std::string(static_cast<char*>(bufs[i]), lengths[i]);`
  - `results[i] = 0;`
- `return 0`

#### (8) UbsioKvCacheBatchGet

```c
int32_t UbsioKvCacheBatchGet(const char **keys, uint32_t keys_count, void **bufs,
                              size_t *lengths, int *results, uint32_t flags)
```

- 外层入参校验同上 → `return -1`
- `lock_guard(g_storage_mutex)` → `for (i = 0; i < keys_count; i++)`
  - `keys[i] == nullptr` → `results[i] = -1; continue;`
  - 查找，不存在 → `results[i] = -1; continue;`
  - 存在 → `malloc(it->second.size() + 1)` → 失败则 `results[i] = -1; continue;`
  - `memcpy` → `bufs[i] = ptr; lengths[i] = size; results[i] = 0;`
  - `lock_guard(g_allocated_mutex)` → `g_allocated.push_back(ptr)`
- `return 0`

#### (9) UbsioKvCacheBatchGetDirect

```c
int32_t UbsioKvCacheBatchGetDirect(const char **keys, uint32_t keys_count, void ***bufs,
                                    size_t **lengths, uint32_t lengths_rows, uint32_t lengths_cols,
                                    int *results, uint32_t flags)
```

- 入参校验: `keys && results` 为空 → `return -1`
- 忽略 `bufs`, `lengths`, `lengths_rows`, `lengths_cols`（桩不分配 HBM）
- `for (i = 0; i < keys_count; i++)` → `results[i] = 0;`
- `return 0`

#### (10) UbsioKvCacheBatchExist

```c
int32_t UbsioKvCacheBatchExist(const char **keys, uint32_t keys_count,
                                bool *results, uint32_t flags)
```

- 外层校验 `keys && results` → `return -1`
- `lock_guard` → `for (i...)` → `results[i] = (keys[i] && g_storage.count(keys[i]));`
- `return 0`

#### (11) UbsioKvCacheBatchDelete

```c
int32_t UbsioKvCacheBatchDelete(const char **keys, uint32_t keys_count,
                                 int32_t *results, uint32_t flags)
```

- 外层校验 `keys && results` → `return -1`
- `lock_guard` → `for (i...)`
  - `keys[i] == nullptr` → `results[i] = -1; continue;`
  - `results[i] = g_storage.erase(keys[i]) > 0 ? 0 : -1;`
- `return 0`

#### (12) UbsioKvCacheBatchGetLength

```c
int32_t UbsioKvCacheBatchGetLength(const char **keys, uint32_t keys_count,
                                    size_t *lengths, int32_t *results, uint32_t flags)
```

- 外层校验 `keys && lengths && results` → `return -1`
- `lock_guard` → `for (i...)`
  - `keys[i] == nullptr` → `results[i] = -1; continue;`
  - 查找 → 不存在 `results[i] = -1; continue;`
  - `lengths[i] = it->second.size(); results[i] = 0;`
- `return 0`

#### (13) UbsioKvCacheBatchFree

```c
int32_t UbsioKvCacheBatchFree(void **bufs, uint32_t keys_count)
```

- 入参校验: `bufs == nullptr` → `return -1`
- `lock_guard(g_allocated_mutex)` → `for (i...)`
  - `if (bufs[i])` → `free(bufs[i]);`
  - `auto it = std::find(g_allocated.begin(), g_allocated.end(), bufs[i]);`
  - `if (it != g_allocated.end()) g_allocated.erase(it);`
- `return 0`

## 5. 符号名与签名对照表

与 `dl_ubsio_api.cpp` 中 `DL_LOAD_SYM` 加载的符号名严格一致，与 `dl_ubsio_api.h` 中函数指针类型签名匹配。

| 符号名 | 签名 | 返回 |
|--------|------|------|
| `UbsioKvCacheInit` | `(int32_t deviceId, uint64_t ssdSize)` | int32_t |
| `UbsioKvCachePut` | `(const char *key, void *buf, size_t length, uint32_t flags)` | int32_t |
| `UbsioKvCacheGet` | `(const char *key, void *buf, size_t length, uint32_t flags)` | int32_t |
| `UbsioKvCacheExist` | `(const char *key, uint32_t flags)` | bool |
| `UbsioKvCacheDelete` | `(const char *key, uint32_t flags)` | int32_t |
| `UbsioKvCacheGetLength` | `(const char *key, size_t *length, uint32_t flags)` | int32_t |
| `UbsioKvCacheBatchPut` | `(const char **keys, uint32_t keys_count, void **bufs, size_t *lengths, int *results, uint32_t flags)` | int32_t |
| `UbsioKvCacheBatchGet` | `(const char **keys, uint32_t keys_count, void **bufs, size_t *lengths, int *results, uint32_t flags)` | int32_t |
| `UbsioKvCacheBatchGetDirect` | `(const char **keys, uint32_t keys_count, void ***bufs, size_t **lengths, uint32_t lengths_rows, uint32_t lengths_cols, int *results, uint32_t flags)` | int32_t |
| `UbsioKvCacheBatchExist` | `(const char **keys, uint32_t keys_count, bool *results, uint32_t flags)` | int32_t |
| `UbsioKvCacheBatchDelete` | `(const char **keys, uint32_t keys_count, int32_t *results, uint32_t flags)` | int32_t |
| `UbsioKvCacheBatchGetLength` | `(const char **keys, uint32_t keys_count, size_t *lengths, int32_t *results, uint32_t flags)` | int32_t |
| `UbsioKvCacheBatchFree` | `(void **bufs, uint32_t keys_count)` | int32_t |

## 6. 并发安全分析

两个 mutex 各司其职：

```
g_storage_mutex       保护 g_storage (map 的读写遍历)
g_allocated_mutex     保护 g_allocated (vector 的 push/erase)
```

**锁的获取顺序**: 先在 `g_storage_mutex` 内完成数据操作，然后在 `g_allocated_mutex` 内记录分配。两个锁不存在交叉获取，无死锁风险。

**锁粒度**: BatchGet 函数在 `g_storage_mutex` 锁内做 malloc。malloc 可能阻塞（触发 brk/mmap），但这是可接受的——真实 ubsio 做 SSD I/O 时同样会阻塞。一写多读场景下写操作频率低，锁竞争不严重。

## 7. 关键决策

| # | 决策 | 原因 |
|---|------|------|
| 1 | 文件作用域 static 变量而非全局符号 | 避免污染链接空间，多个 .so 同时 LD_PRELOAD 时不冲突 |
| 2 | Init 两参数签名 | 与 `dl_ubsio_api.h` 函数指针类型一致，真库真实 ABI |
| 3 | 不 include 项目头文件 | 桩库独立构建，不依赖主项目 CMake |
| 4 | BatchGet 中 malloc 不预分配池 | 上百 key 级别，malloc 开销可忽略 |
| 5 | BatchGetDirect 不做真实分配 | 桩无 NPU HBM，简化返回成功即可 |
| 6 | 单文件 `hook_ubsio_api.cpp` | 13 个函数约 300 行，拆分过早 |

## 8. 与现有 UT mock 的差异

| 维度 | UT mock (`test/ut/mock/ubsio/`) | E2E hook (`test/e2e/hook/`) |
|------|-------------------------------|---------------------------|
| 构建方式 | memcache 主 CMake 的子目录 | 独立 CMake 项目 |
| Init 签名 | 单参数 (bug) | 双参数 (正确) |
| 全局变量 | 无 static 修饰，g_ 前缀 | static 文件作用域 |
| 使用方式 | 链接进 UT 可执行文件 | LD_PRELOAD 独立 .so |

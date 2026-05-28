# MemCache 三级缓存 — 原子任务列表

**Spec**: `doc/spec_three_tier_cache.md` v1.1
**Plan**: `doc/plan_three_tier_cache.md`
**日期**: 2026-05-27
**范围**: P1 配置 & 基础设施 + P2 MmcSsdBlobAllocator + P3 DRAM→SSD 淘汰

**规则**:
- 每个任务只改一个文件
- 奇数行 = 测试（改 test 文件），偶数行 = 实现（改 src 文件）
- 任务间有依赖的标注了 `depends on: Task-N`

---

## P1 — 配置 & 基础设施

### 1.1 配置常量

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 1 | TEST | `test/ut/testcase/memcache/csrc/config/test_mmc_configuration.cpp` | 新增用例: 解析 `ock.mmc.local_service.ssd.size` 值 "1TB" → 期望 `localSsdSize == 1TB`；解析 `ock.mmc.ubs_io.enable` 不存在 → 期望无 crash |
| 2 | IMPL | `src/memcache/csrc/config/mmc_config_const.h` | 新增 `OCK_MMC_LOCAL_SERVICE_SSD_SIZE`（`"ock.mmc.local_service.ssd.size"`, `"0"`）；删除 `OCK_MMC_UBS_IO_ENABLE`；新增 `MAX_SSD_SIZE` 常量（同 1TB） |

### 1.2 结构体字段

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 3 | TEST | `test/ut/testcase/memcache/csrc/config/test_mmc_configuration.cpp` | 新增用例: 验证 `mmc_local_service_config_t` 默认 `localSsdSize=0` |
| 4 | IMPL | `src/memcache/include/mmc_def.h` | `mmc_local_service_config_t` 末尾新增 `uint64_t localSsdSize = 0`；`ubsIoEnable` 暂保留，待 1.6 统一删除 |

### 1.3 配置加载与校验

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 5 | TEST | `test/ut/testcase/memcache/csrc/config/test_mmc_configuration.cpp` | 新增用例: `ValidateLocalServiceConfig` — `ssd.size=0` 合法; `ssd.size=1.5GB` 非法; `ssd.size=2TB` 超限; `GetLocalServiceConfig` 读取 `ssd.size=512MB` → 期望正确解析 |
| 6 | IMPL | `src/memcache/csrc/config/mmc_configuration.h` | `ClientConfig::LoadDefault()`：新增 `AddStrConf(OCK_MMC_LOCAL_SERVICE_SSD_SIZE, VNoCheck::Create(), 0)`；`GetLocalServiceConfig()`：新增 `config.localSsdSize = GetUInt64(OCK_MMC_LOCAL_SERVICE_SSD_SIZE.first, 0)`；`ValidateLocalServiceConfig()`：新增 SSD 校验（0 或合法容量）；`ubsIoEnable` 相关暂保留，待 1.6 统一删除 |

### 1.4 配置序列化

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 7 | TEST | `test/ut/testcase/memcache/csrc/common/test_local_config_utils.cpp` | 新增用例: `SetWithTypeAutoConvert` 将 `localSsdSize=1073741824` 写入 → 期望配置文件出现 `ock.mmc.local_service.ssd.size = 1GB` |
| 8 | IMPL | `src/memcache/csrc/config/mmc_configuration.cpp` | 新增一行: `res &= SetWithTypeAutoConvert(ConfConstant::OCK_MMC_LOCAL_SERVICE_SSD_SIZE.first, config->localSsdSize);`（参照 DRAM 写法）；删除旧的 `ubs_io_enable` Set 行（若存在） |

### 1.5 配置模板

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 9 | TEST | `test/ut/testcase/memcache/csrc/config/test_mmc_configuration.cpp` | 新增用例: 加载 `mmc-local.conf` 模板文件 → 验证 `ssd.size` 键存在且默认值为 0 |
| 10 | IMPL | `config/mmc-local.conf` | 在 `ock.mmc.local_service.max.hbm.size` 之后新增: `## SSD 空间（0 表示不启用）` + `ock.mmc.local_service.ssd.size = 0` |

---

### 1.6 统一替换 `ubsIoEnable` → `localSsdSize > 0`（前期 P1.1-P1.5 新增完成后，此处一次性替换并删除旧字段）

#### mmc_meta_manager

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 11 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: `localSsdSize=0` 时 `Start()` 不创建 `ubsIoProxy_`；`localSsdSize>0` 时 `Start()` 创建 `ubsIoProxy_` |
| 12 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.h` | 构造函数删除 `bool ubsIoEnable` 参数，改为接收 `uint64_t localSsdSize`；新增 `uint64_t localSsdSize_` 成员替代 `bool ubsIoEnable_`；`Start()` 和 `Stop()` 中 `ubsIoEnable_` → `localSsdSize_ > 0` |

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 13 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: `EvictCallBackFunction` 中 `localSsdSize>0` 时 `dstMedium==MEDIA_SSD` 走 SSD 分支；`localSsdSize==0` 时走 REMOVE |
| 14 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.cpp` | `ubsIoEnable_` → `localSsdSize_ > 0`（约 5 处: 行 544, 567, 633, 677, MoveBlob 逻辑）；构造函数调用参数更新 |

#### mmc_meta_mgr_proxy

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 15 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_service_interface.cpp` | 更新: `metaServiceConfig.ubsIoEnable = false` → `metaServiceConfig.localSsdSize = 0`（约 9 处）；`clientConfig.ubsIoEnable = false` → `clientConfig.localSsdSize = 0`（约 8 处） |
| 16 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_mgr_proxy.h` | `Start()` 签名: `bool ubsIoEnable` → `uint64_t localSsdSize`；成员 `bool ubsIoEnable_` → `uint64_t localSsdSize_`；所有 `ubsIoEnable_` 判断 → `localSsdSize_ > 0`（约 7 处）；传递 `localSsdSize_` 给 `MmcMetaManager` 构造 |

#### mmc_meta_service

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 17 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_ubs_io_enabled.cpp` | 全局替换: `config.ubsIoEnable = true` → `config.localSsdSize = 1 * GB_MEM_BYTES`（约 10 处）；`ubsIoEnable = false` → `localSsdSize = 0`（约 2 处） |
| 18 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_service.cpp` | `options.ubsIoEnable` → `options.localSsdSize > 0`（2 处: 行 59, 177）；传给 `MmcMetaMgrProxyDefault::Start()` 的参数从 `bool` 改为 `uint64_t` |

#### mmc_client_default

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 19 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_ubs_io_enabled.cpp` | 更新: `clientConfig.ubsIoEnable = true` → `clientConfig.localSsdSize = 1 * GB_MEM_BYTES` |
| 20 | IMPL | `src/memcache/csrc/client/mmc_client_default.h` | 成员 `bool ubsIoEnable_` → `uint64_t localSsdSize_` |

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 21 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_ubs_io_enabled.cpp` | 验证 `localSsdSize=0` 时 client 不发起 UBSIO fallback；`localSsdSize>0` 时发起 fallback |
| 22 | IMPL | `src/memcache/csrc/client/mmc_client_default.cpp` | `ubsIoEnable_` → `localSsdSize_ > 0`（约 5 处: 行 45-46, 320, 431, 473, 742） |

#### mmc_local_service_default

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 23 | TEST | `test/ut/testcase/memcache/csrc/local_service/test_mmcache_store.cpp` | 更新: `metaServiceConfig.ubsIoEnable = false` → `metaServiceConfig.localSsdSize = 0`（3 处） |
| 24 | IMPL | `src/memcache/csrc/local_service/mmc_local_service_default.cpp` | `options_.ubsIoEnable` → `options_.localSsdSize > 0`（2 处: 行 40, 253） |

#### mmc.cpp（全局入口）

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 25 | TEST | `test/ut/testcase/memcache/csrc/common/test_local_config_utils.cpp` | 新增用例: 打印 `localSsdSize=0` 时不输出 `ubs_io_enable: true/false` |
| 26 | IMPL | `src/memcache/csrc/mmc.cpp` | `config.ubsIoEnable = false` → `config.localSsdSize = 0`（2 处）；日志输出 `"ubs_io_enable:"` → `"local_ssd_size:"`（2 处） |

#### mmc.h（公共 C API）

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 27 | TEST | `test/ut/testcase/memcache/csrc/common/test_local_config_utils.cpp` | 新增用例: 设置 `local_config.ubs_io_enable` → `local_config.local_ssd_size`（验证旧字段不存在编译报错、新字段存在） |
| 28 | IMPL | `src/memcache/include/mmc.h` | `local_config` 和 `meta_config` 中: `bool ubs_io_enable` → `uint64_t local_ssd_size` |

#### pymmc.cpp（Python 绑定）

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 29 | TEST | `test/ut/testcase/memcache/csrc/config/test_mmc_configuration.cpp` | 新增用例: Python 侧 `config.local_ssd_size = 1073741824` → 期望与 C++ 侧等价 |
| 30 | IMPL | `src/memcache/csrc/python_wrapper/pymmc.cpp` | `def_readwrite("ubs_io_enable", ...)` → `def_readwrite("local_ssd_size", ...)`（2 处: local_config 和 meta_service_config）；更新 docstring |

#### 其余测试文件（零散替换）

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 31 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_service_net.cpp` | `metaServiceConfig.ubsIoEnable = false` → `metaServiceConfig.localSsdSize = 0`（5 处） |
| 32 | IMPL | — | （无对应实现文件，test-only 更新） |
| 33 | TEST | `test/ut/testcase/memcache/csrc/meta_service/meta_service_error.cpp` | `metaServiceConfig.ubsIoEnable = false` → `metaServiceConfig.localSsdSize = 0`（4 处）；`clientConfig.ubsIoEnable = false` → `clientConfig.localSsdSize = 0`（2 处） |
| 34 | IMPL | — | （无对应实现文件，test-only 更新） |
| 35 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_bm_init.cpp` | `metaServiceConfig.ubsIoEnable = false` → `metaServiceConfig.localSsdSize = 0` |
| 36 | IMPL | — | （无对应实现文件，test-only 更新） |
| 37 | TEST | `test/ut/testcase/memcache/csrc/meta_service/mmc_meta_service_http_test.cpp` | `metaServiceConfig_.ubsIoEnable = false` → `metaServiceConfig_.localSsdSize = 0` |
| 38 | IMPL | — | （无对应实现文件，test-only 更新） |
| 39 | TEST | `test/ut/testcase/memcache/csrc/common/test_meta_config_utils.cpp` | `config.ubsIoEnable = true` → `config.localSsdSize = 1 * GB_MEM_BYTES`（2 处）；EXPECT 更新 |
| 40 | IMPL | — | （无对应实现文件，test-only 更新） |

---

## P2 — MmcSsdBlobAllocator 子类

### 2.1 子类定义

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 41 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_global_allocator.cpp` | 新增 `MmcSsdBlobAllocator` 测试类: `Alloc` — 分配 1GB 后 `GetUsageInfo` 返回 `{capacity, 1GB}`；`Alloc 溢出` — 容量不足返回 nullptr；`Release` — 归还后确认容量恢复；`CanAlloc` — 剩余足够/不够；`BuildFromBlobs` — 传入 blob map 累加 allocatedSize_ |
| 42 | IMPL | `src/memcache/csrc/meta_service/mmc_blob_allocator.h` | 在 `MmcBlobAllocator` 类之后新增 `class MmcSsdBlobAllocator : public MmcBlobAllocator`，覆写: `MmcMemBlobPtr Alloc(uint64_t blobSize) override` → 检查 `allocatedSize_ + size <= capacity_`，是则累加并返回 `MmcMemBlob(rank, 0, size, MEDIA_SSD, ALLOCATED)`；`Result Release(const MmcMemBlobPtr &blob) override` → `allocatedSize_ -= blob->Size()`；`bool CanAlloc(uint64_t blobSize)` → `capacity_ - allocatedSize_ >= size`；`Result BuildFromBlobs(blobMap) override` → 遍历累加 `allocatedSize_` |

### 2.2 GlobalAllocator 分流

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 43 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_global_allocator.cpp` | 新增用例: `Mount({rank=0, MEDIA_SSD}, capacity=1TB)` → `allocators_` 内含 `MmcSsdBlobAllocator` 实例（可 `dynamic_cast` 验证）；`Mount({rank=0, MEDIA_DRAM}, ...)` → 仍为 `MmcBlobAllocator` 实例 |
| 44 | IMPL | `src/memcache/csrc/meta_service/mmc_global_allocator.h` | `Mount()`: `loc.mediaType_ == MEDIA_SSD` 时，`allocators_[loc] = MmcMakeRef<MmcSsdBlobAllocator>(loc.rank_, MEDIA_SSD, 0, capacity)`；否则走原 `MmcMakeRef<MmcBlobAllocator>(loc.rank_, loc.mediaType_, bmAddr, capacity)` |

---

## P3 — DRAM→SSD 淘汰（含 C1 修复）

### 3.1 EvictCallBackFunction 签名变更

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 45 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: 构造 key 持有 DRAM blob + HBM blob，调用 `EvictCallBackFunction(key, objMeta, MEDIA_DRAM)` → 期望 `dstMedium = MEDIA_SSD`；调用 `EvictCallBackFunction(key, objMeta, MEDIA_SSD)` → 期望 `dstMedium = MEDIA_NONE`；验证不依赖 `blobs_` 顺序 |
| 46 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.h` | `EvictCallBackFunction` 声明增加第 3 参数 `MediaType srcMediaType`；新增 `Result RewarmFromSSD(...)` 声明（P5 预留） |

### 3.2 核心淘汰逻辑

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 47 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: DRAM→SSD 淘汰 — mock `globalAllocator_->Alloc(MEDIA_SSD)` 成功 → 期望 `MoveBlob` 调用且 `metaContainer_->Erase` 不调用；mock `Alloc` 失败 → 期望 `Remove` 调用；mock `Alloc` 成功但 `CopyBlob` 失败 → 期望 `Free(SSD) + Remove` 调用 |
| 48 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.cpp` | `EvictCallBackFunction`: 用 `dstMedium = MoveDown(srcMediaType)` 替代 `objMeta->MoveTo(true) + MoveUp`；删除 `MoveTo` 依赖；`MoveBlob`: `dst.mediaType_ == MEDIA_SSD` 时改为 `InsertLru(key, MEDIA_SSD)` 而非 `Erase(key)`；DRAM→SSD 路径写入完整流程: Alloc SSD → CopyBlob(DRAM→SSD) → FreeBlobs(DRAM) → InsertLru；失败回滚: Alloc 失败 → Remove(key)；CopyBlob 失败 → Free SSD + Remove(key) |

### 3.3 SSD 逻辑从 MetaService 进程移除，收敛到 LocalService（架构重构）

**背景**: P1.6 机械替换后，MetaService 进程内 `MmcMetaService`、`MmcMetaManager`、`MmcMetaMgrProxy` 三层均持有 `ubsIoProxy_`/`localSsdSize_`，直接进行 SSD I/O。但 SSD 是本地存储介质，I/O 操作理应在 LocalService 进程中完成。

**架构原则**:
- **MetaService 进程**（MetaService/MetaMgrProxy/MetaManager）: 只负责元数据管理、blob 分配策略、淘汰决策。**不持有 `ubsIoProxy`，不做任何 SSD 直接 I/O**。
- **LocalService 进程**: 承接所有实际数据搬运（DRAM↔SSD 拷贝），持有 `ubsIoProxy`。MetaService 通过 RPC 委托 LocalService 执行 SSD 读写。

当前 SSD 相关代码分布:
```
MetaService 进程:
  mmc_meta_service.cpp:63-67    InitUbsIo() 调用        ← 需移除
  mmc_meta_service.cpp:185-187  DestroyUbsIo() 调用     ← 需移除
  mmc_meta_manager.cpp:544,567  CopyBlob 中 SSD 分支    ← 需移除
  mmc_meta_manager.cpp:633      MoveBlob 中 SSD 分支    ← 需移除
  mmc_meta_manager.cpp:677-678  EvictCallback SSD Exist  ← 需移除
  mmc_meta_mgr_proxy.cpp:287,300 BatchExist SSD 查询     ← 需移除

LocalService 进程:
  mmc_local_service_default.cpp:40-41  InitUbsIo()      ← 保留，已有
  mmc_local_service_default.cpp:252-258 CopyBlob SSD Put ← 保留，已有
```

**目标**:
- `MmcMetaService`: 移除 `ubsIoProxyPtr_`、`InitUbsIo`/`DestroyUbsIo` 调用，`localSsdSize` 仅透传给下层做分配策略判断（不用于 InitUbsIo）
- `MmcMetaManager`: 移除 `ubsIoProxy_` 成员；保留 `localSsdSize_` 仅用于分配/淘汰策略判断（决定是否走 SSD 路径）；SSD 实际 I/O（CopyBlob/MoveBlob/Exist）改为通过 RPC 委托 LocalService 执行
- `MmcMetaMgrProxy`: 移除 `ubsIoProxy_` 直连操作；BatchExist 中 SSD 查询改为委托 LocalService
- `MmcLocalServiceDefault`: 承接 evict/query 场景中 MetaService 委托的 SSD I/O 操作

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 49 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_service.cpp` | 新增用例: MetaService Start 时不再调用 `InitUbsIo`；Stop 时不再调用 `DestroyUbsIo`；`localSsdSize` 仅透传给 Proxy |
| 50 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_service.h` + `.cpp` | 移除 `ubsIoProxyPtr_` 成员；移除 Start 中的 `InitUbsIo()` 和 Stop 中的 `DestroyUbsIo()` |

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 51 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: MetaManager 不持有 `ubsIoProxy_`；CopyBlob/MoveBlob 涉及 SSD 目标时通过 RPC 委托 LocalService 而非直接调用 ubsIo；EvictCallback 中 Exist 查询通过 RPC 委托 LocalService |
| 52 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.h` + `.cpp` | 移除 `ubsIoProxy_` 成员；移除 CopyBlob 中 `ubsIoProxy_->Exist`/`ubsIoProxy_->Copy` 等直接 SSD I/O 调用（行 544, 567），改为通过 RPC 委托 LocalService；MoveBlob 中 SSD 直接 I/O（行 633）同理；EvictCallBackFunction 中 `ubsIoProxy_->Exist`（行 677-678）同理；保留 `localSsdSize_` 仅用于策略判断（是否走 SSD 淘汰路径） |

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 53 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_service_interface.cpp` | 新增用例: Proxy 不再直接持有 `ubsIoProxy_`；BatchExistKey 中 SSD 查询不再直接调 ubsIo |
| 54 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_mgr_proxy.h` + `.cpp` | 移除 `ubsIoProxy_` 直连操作（行 287, 300），改为通过 RPC 委托 LocalService 查询 SSD |

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 55 | TEST | `test/ut/testcase/memcache/csrc/local_service/test_mmcache_store.cpp` | 新增用例: LocalService 接收 MetaService 委托的 SSD evict 请求（DRAM→SSD 拷贝）；SSD Exist 查询；SSD Remove 操作 |
| 56 | IMPL | `src/memcache/csrc/local_service/mmc_local_service_default.h` + `.cpp` | 补全 SSD 相关 RPC handler：接收 MetaService 委托的 evict 场景 DRAM→SSD 拷贝、SSD Exist 查询、SSD Remove；已有 `InitUbsIo` 和 CopyBlob SSD Put 保留不变 |

---

## 任务摘要

| Phase | 任务数 | 文件数 |
|-------|--------|--------|
| P1.1 配置常量 | 2 | 2 |
| P1.2 结构体字段 | 2 | 2 |
| P1.3 配置加载 | 2 | 2 |
| P1.4 配置序列化 | 2 | 2 |
| P1.5 配置模板 | 2 | 2 |
| P1.6 ubsIoEnable 替换 | 30 | 19 |
| P2.1 子类定义 | 2 | 2 |
| P2.2 分流 | 2 | 2 |
| P3.1 签名变更 | 2 | 2 |
| P3.2 核心逻辑 | 2 | 2 |
| P3.3 SSD 收敛到 LocalService | 8 | 6 |
| **合计** | **56** | **43** |

### 执行顺序建议

```
Task 1-2  (配置常量)        ──┐
Task 3-4  (结构体字段)        ├── 可并行，无依赖
Task 5-6  (配置加载)          │
Task 7-8  (配置序列化)        │
Task 9-10 (配置模板)        ──┘
              │
              ▼
Task 11-40 (ubsIoEnable 替换，按文件顺序逐个执行)
              │
              ▼
Task 41-42 (MmcSsdBlobAllocator) ── 依赖 P1 全部完成
Task 43-44 (GlobalAllocator 分流)
              │
              ▼
Task 45-46 (EvictCallBackFunction 签名) ── 依赖 P2 完成
Task 47-48 (DRAM→SSD 淘汰核心逻辑)
              │
              ▼
Task 49-56 (SSD 逻辑从 MetaService 进程移除，收敛到 LocalService) ── 依赖 P3.1-P3.2 完成
```

**关键点**:
- P1.6 的 test-only 任务（31, 33, 35, 37, 39）无对应的 impl 任务，它们验证旧字段已被删除后编译通过
- Task 46 中的 `RewarmFromSSD` 声明是 P5 预留，本次仅声明空实现（`return MMC_ERROR`）
- Task 48 是 P3 的核心，改动量最大，建议确认 Task 45 测试通过后再动手

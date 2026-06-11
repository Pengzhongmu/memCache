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
- `MmcMetaService`: 移除 `ubsIoProxyPtr_` 成员、`InitUbsIo`/`DestroyUbsIo` 调用；`mmc_meta_service_config_t` 不再包含 `localSsdSize` 字段；MetaService 不感知 SSD，SSD 容量由 LocalService 通过 BmRegister/Mount 上报
- `MmcMetaManager`: 移除 `ubsIoProxy_` 成员；保留 `localSsdSize_` 仅用于分配/淘汰策略判断（决定是否走 SSD 路径）；SSD 实际 I/O（CopyBlob/MoveBlob/Exist）改为通过 RPC 委托 LocalService 执行
- `MmcMetaMgrProxy`: 移除 `ubsIoProxy_` 直连操作；BatchExist 中 SSD 查询改为委托 LocalService
- `MmcLocalServiceDefault`: 承接 evict/query 场景中 MetaService 委托的 SSD I/O 操作；`InitUbsIo(deviceId, ssdSize)` 将 `localSsdSize` 作为参数透传给底层 `UbsioClientInit`（底层函数签名新增 `uint64_t ssdSize` 入参）

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 49 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_service.cpp` | 新增用例: MetaService Start 不再调用 `InitUbsIo`；Stop 不再调用 `DestroyUbsIo`；`mmc_meta_service_config_t` 不再包含 `localSsdSize` 字段 |
| 50 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_service.h` + `.cpp` | 移除 `ubsIoProxyPtr_` 成员；移除 Start 中的 `InitUbsIo()` 和 Stop 中的 `DestroyUbsIo()`；从 `mmc_meta_service_config_t` 删除 `localSsdSize` 字段；SSD 容量由 LocalService BmRegister/Mount 上报 |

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
| 56 | IMPL | `src/memcache/csrc/local_service/mmc_local_service_default.h` + `.cpp` | 补全 SSD 相关 RPC handler：接收 MetaService 委托的 evict 场景 DRAM→SSD 拷贝、SSD Exist 查询、SSD Remove；`InitUbsIo` 新增 `uint64_t ssdSize` 参数，透传给底层 `UbsioClientInit(deviceId, ssdSize)`；CopyBlob SSD Put 保留不变 |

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

---

## P4 — SSD 淘汰 & Remove

### 4.1 BlobDeleteRequest Proto 消息

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 57 | TEST | `test/ut/testcase/memcache/csrc/proto/test_proto_msg.cpp` | 新增用例: 序列化/反序列化 `BlobDeleteRequest{key="test_key", rank=0}` → 验证字段完整；`BlobDeleteResponse{ret=0}` / `{ret=-1}` → 验证 |
| 58 | IMPL | `src/memcache/csrc/proto/mmc_msg_client_meta.h` | 新增 `BlobDeleteRequest{key_, rank_}` 和 `BlobDeleteResponse{ret_}` 结构体；新增 `LM_BLOB_DELETE_REQ` / `LM_BLOB_DELETE_RSP` 消息类型枚举；实现序列化/反序列化 |

### 4.2 MetaNetClient BlobDelete Handler 注册

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 59 | TEST | `test/ut/testcase/memcache/csrc/client/test_meta_net_client.cpp` | 新增用例: `LM_BLOB_DELETE_REQ` 注册到 `HandleBlobDelete` → 发送 BlobDeleteRequest → 期望 LocalService `ubsIoProxy_->Delete` 被调用 |
| 60 | IMPL | `src/memcache/csrc/client/mmc_meta_net_client.cpp` | `Start()`: 注册 `LM_BLOB_DELETE_REQ → HandleBlobDelete`；`HandleBlobDelete`: 解析 BlobDeleteRequest → 调用 `blobDeleteHandler_` → 返回 BlobDeleteResponse |

### 4.3 LocalService BlobDelete Handler

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 61 | TEST | `test/ut/testcase/memcache/csrc/local_service/test_mmcache_store.cpp` | 新增用例: `HandleBlobDelete` 收到 BlobDeleteRequest → 调用 `ubsIoProxy_->Delete(key)` 成功返回 0 / 失败返回 -1 |
| 62 | IMPL | `src/memcache/csrc/local_service/mmc_local_service_default.cpp` | 新增 `HandleBlobDelete(BlobDeleteRequest)` handler: 调用 `ubsIoProxyPtr_->Delete(req.key_)` 并返回 BlobDeleteResponse |

### 4.4 SSD 淘汰流程（EvictCallBackFunction: SSD→NONE）

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 63 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: `srcMediaType=MEDIA_SSD` 淘汰 — mock BlobDelete RPC 成功 → 期望 FreeBlobs(SSD) + PushRemoveList 调用；mock BlobDelete RPC 失败 → 期望 WARN 日志记录（列入后续支持）；key 仅含 SSD blob 时 Erase 后不残留 |
| 64 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.cpp` | `EvictCallBackFunction`: `srcMediaType == MEDIA_SSD` 分支 → Erase → RPC BlobDeleteRequest → FreeBlobs(SSD) → PushRemoveList；Delete 失败打 WARN 日志（列入后续支持） |

### 4.5 Remove 含 SSD Blob 的 Key

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 65 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: Remove key 含 HBM+SSD blob → 期望先 Erase → RPC Delete(SSD) → FreeBlobs(all) → PushRemoveList；Remove key 仅含 HBM blob → 期望不调用 Delete |
| 66 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.cpp` | `Remove()`: Erase → 遍历 blobs 找 MEDIA_SSD → 有则 RPC BlobDeleteRequest → FreeBlobs(all) → PushRemoveList；保证 Step 1/2/3/4 顺序 |

---

## P5 — SSD→DRAM 回温

### 5.1 RewarmFromSSD 实现

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 67 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: `RewarmFromSSD` — Alloc DRAM 成功 + CopyBlob(SSD→DRAM) 成功 → 期望 AddBlob(DRAM) + UpdateState(READABLE) + Promote(LRU)；Alloc DRAM 失败 → 返回 MMC_MALLOC_FAILED；CopyBlob 失败 → Free DRAM + RemoveBlob(DRAM) + 成对 Lease 清理 |
| 68 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.cpp` | `RewarmFromSSD`: 实现完整回温流程 — Alloc DRAM (ALLOC_FORCE_BY_RANK) → objMeta->AddBlob(dramBlob) → CopyBlob(SSD→DRAM) RPC → success: UpdateState(READABLE) + Promote；failure: RemoveBlob(DRAM) + Free(DRAM) + LeaseRemove(DRAM) + 返回错误 |

### 5.2 Get() 中 SSD 命中触发回温

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 69 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_service_interface.cpp` | 新增用例: `Get` 命中 SSD blob (READABLE) → 期望调用 RewarmFromSSD；`Get` 命中 DRAM blob → 不触发回温；`Get` 命中 HBM+SSD → DRAM 在 HBM 命中后不触发 SSD 回温 |
| 70 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_mgr_proxy.h` + `.cpp` | `Get()`: 遍历 filter 结果 → 找到 MEDIA_SSD 且 state==READABLE 的 blob → 检查是否有更高层介质 blob 已命中 → 无则调用 RewarmFromSSD；返回 DRAM blob desc（回温后）或原 SSD desc（回温前/失败） |

### 5.3 回温去重（并发保护）

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 71 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: 并发回温去重 — 第一个 Get 在 Alloc DRAM + AddBlob 后，第二个 Get 看到 ALLOCATED 状态 → 不重复触发回温，等待 READABLE 后返回；objMeta 中已有 READABLE DRAM → 不触发回温 |
| 72 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.cpp` | `RewarmFromSSD` 开头: 遍历 objMeta 的 blobs_ → 若已有 DRAM blob (ALLOCATED/WRITE_OK/READABLE) → 跳过 Alloc，等待 READABLE（或直接返回已有）；Alloc+AddBlob 之后其他并发调用可感知 |

---

## P6 — LocalService 变更

### 6.1 CopyBlob SSD→BM 分支

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 73 | TEST | `test/ut/testcase/memcache/csrc/local_service/test_mmcache_store.cpp` | 新增用例: CopyBlob src=SSD, dst=DRAM → 期望 `ubsIoProxy_->Get(key, dst.gva_, size)` 被调用，无临时 buffer；CopyBlob src=DRAM, dst=SSD → 仍走 Put（已有）；CopyBlob src=HBM, dst=DRAM → 仍走 bmProxy Copy（已有） |
| 74 | IMPL | `src/memcache/csrc/local_service/mmc_local_service_default.cpp` | `CopyBlob` handler: 新增 `src.mediaType_ == MEDIA_SSD` 分支 → `ubsIoProxyPtr_->Get(key, reinterpret_cast<void*>(dst.gva_), src.size_)` 直接写入 BM 目标地址 |

### 6.2 InitUbsIo 透传 ssdSize

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 75 | TEST | `test/ut/testcase/memcache/csrc/local_service/test_mmcache_store.cpp` | 新增用例: `localSsdSize=1GB` 时 `InitUbsIo(deviceId, ssdSize)` 调用底层 `UbsioClientInit(deviceId, 1GB)`；`localSsdSize=0` 时不调用 InitUbsIo |
| 76 | IMPL | `src/memcache/csrc/local_service/mmc_local_service_default.cpp` | `Init()`: `options_.localSsdSize > 0` → `ubsIoProxyPtr_->InitUbsIo(deviceId, options_.localSsdSize)`（透传 ssdSize 到 UbsioClientInit） |

### 6.3 LocalService Mount SSD 上报

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 77 | TEST | `test/ut/testcase/memcache/csrc/local_service/test_mmcache_store.cpp` | 新增用例: LocalService Init 后 Mount 上报 `{rank=0, MEDIA_SSD, bmAddr=0, capacity=ssdSize}`；ssdSize=0 时不上报 SSD Mount |
| 78 | IMPL | `src/memcache/csrc/local_service/mmc_local_service_default.cpp` | `Init()`: `options_.localSsdSize > 0` 时，Mount 上报 `MmcLocation{rank, MEDIA_SSD}` + `MmcLocalMemlInitInfo{bmAddr=0, capacity=ssdSize}` |

---

## P7 — Lease 并发优化

### 7.1 read_lock_timeout_ms 配置

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 79 | TEST | `test/ut/testcase/memcache/csrc/config/test_mmc_configuration.cpp` | 新增用例: 解析 `ock.mmc.client.read_lock_timeout_ms = 2` → 期望 `readLockTimeoutMs = 2`；默认值 → 期望 `2` |
| 80 | IMPL | `src/memcache/csrc/config/mmc_config_const.h` + `mmc_configuration.h` | 新增 `OCK_MMC_CLIENT_READ_LOCK_TIMEOUT_MS` (`"ock.mmc.client.read_lock_timeout_ms"`, `"2"`)；`mmc_client_config_t` 新增 `uint32_t readLockTimeoutMs = 2`；`ClientConfig::GetClientConfig()` 解析该字段 |

### 7.2 Get() cond_wait 等待

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 81 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: Get 查到 ALLOCATED 状态的 blob → 进入 cond_wait(timeout_ms) → UpdateState(READABLE) notify_all → Get 返回成功；cond_wait 超时 → 返回 MMC_TIMEOUT；WRITE_OK 状态同样等待 |
| 82 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.cpp` | `Get()`: 查 blob 后检查 state — `ALLOCATED || WRITE_OK` → `std::condition_variable::wait_for(lock, timeout_ms)` → 超时返回 MMC_TIMEOUT；`UpdateState(READABLE)` 后调用 `cv_.notify_all()` |

---

## P8 — 错误处理 & SSD 元数据同步

### 8.1 RebuildMeta 按 mediaType 分流

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 83 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: RebuildMeta 收到混合 blobMap（HBM + DRAM + SSD）→ 期望 SSD blob 走 `MmcSsdBlobAllocator::BuildFromBlobs`（累加 allocatedSize_），HBM/DRAM 走 `MmcBlobAllocator::BuildFromBlobs`（重建地址树）；纯 HBM/DRAM blobMap → 不分流，行为不变 |
| 84 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.cpp` | `RebuildMeta()`: 遍历 blobMap → `mediaType_ == MEDIA_SSD` 收集到 `ssdBlobs`，其余收集到 `hbmDramBlobs`；分别调用 `allocator->BuildFromBlobs(ssdBlobs)` 和 `allocator->BuildFromBlobs(hbmDramBlobs)` |

### 8.2 错误处理补齐

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 85 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增用例: DRAM→SSD Put 失败 → Remove key + WARN 日志 + `mmc_evict_failed_count` 递增；SSD→DRAM Get 失败 → Free DRAM + Lease 成对清理 + 返回错误；回温 Alloc DRAM 失败 → LeaseRemove(SSD) + 返回 MMC_MALLOC_FAILED |
| 86 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.cpp` | 补齐错误处理逻辑: CopyBlob 失败 → Free SSD + Remove key + WARN 日志 + 指标递增；RewarmFromSSD 失败 → RemoveBlob(DRAM) + Free DRAM + LeaseRemove(DRAM) + LeaseRemove(SSD)；Alloc 失败 → LeaseRemove(SSD) + 返回特定错误码 |

### 8.3 Leader 切换 SSD 恢复

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 87 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_ha.cpp` | 新增用例: Leader 切换后新 Leader 通过 Backup 恢复 MetaContainer → RebuildMeta 分流 SSD/HBM/DRAM；LocalService 重新 Mount 上报 SSD 容量；LocalService 遍历 UBSIO key 与 MetaService 下发集合 diff → 清理孤儿 key |
| 88 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.cpp` + `mmc_local_service_default.cpp` | MetaService: 新 Leader 选举后 RebuildMeta 分流恢复；LocalService: 重新 Mount 后提供 `DiffUbsIoKeys(metaKeySet)` 接口，遍历 UBSIO 现有 key，移除不在 metaKeySet 中的孤儿（调用 Delete） |

### 8.4 Query 命中 SSD 异步回温

**策略**: Query 末尾挂 `TriggerAsyncRewarm` 检测 + 线程池投递，Get 侧零改动。4 重门禁: SSD blob 存在 + 无 READABLE 高层 + 无 ALLOCATED DRAM 去重 + pending 计数 < 16。

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 89 | TEST | `test/ut/testcase/memcache/csrc/meta_service/test_meta_manager.cpp` | 新增 `QueryTriggerAsyncRewarm` 测试类。用例: (1) `Query` key 仅含 SSD blob → 期望 `threadPool_->Enqueue` 被调用一次，Query 立即返回 MMC_OK 且 `queryInfo` 含 SSD 信息; (2) `Query` key 含 SSD + READABLE DRAM → 不触发 Enqueue; (3) `Query` key 含 SSD + ALLOCATED DRAM（回温进行中）→ 不触发（去重）; (4) `pendingAsyncRewarmCount_` 设为 16 → `Query` 命中 SSD → Enqueue 不调用 + DEBUG 日志（流控）; (5) `BatchQuery` 3 个 key 均仅含 SSD → 期望 Enqueue 被调用 3 次，resp 中 batchQueryInfos_ 均含 SSD 类型; (6) 并发: 线程 A `Query` 触发异步回温（Enqueue 已调用），线程 B `Get` 同一 key → 期望 Get 检测到 ALLOCATED DRAM → WaitUntilReadable → 等待回温完成后返回 DRAM |
| 90 | IMPL | `src/memcache/csrc/meta_service/mmc_meta_manager.h` + `mmc_meta_manager.cpp` | `.h`: `MmcMetaManager` 新增 `static constexpr int MAX_PENDING_ASYNC_REWARM = 16`、`std::atomic<int> pendingAsyncRewarmCount_{0}`、`void TriggerAsyncRewarm(const std::string &key, const MmcMemObjMetaPtr &objMeta)` 声明。`.cpp`: `Query()` 末尾 `guard` 释放后调用 `TriggerAsyncRewarm(key, objMeta)`；`TriggerAsyncRewarm` 实现: atomic 检查上限 → 加锁 objMeta → GetBlobs() 检查触发条件（SSD 存在 + 无 READABLE 高层 + 无 ALLOCATED DRAM）→ 计数++ → `threadPool_->Enqueue([this, key, objMeta, ssdDesc] { ... Finally 递减计数; 加锁二次确认; RewarmFromSSD(...) })` |


---

## P9 — 集成测试

### 9.1 功能测试（Spec 12.1）

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 91 | TEST | `test/ut/testcase/memcache/csrc/integration/test_three_tier_cache.cpp` | 新增集成测试文件。用例: (1) Put→Get HBM 命中; (2) Put→DRAM 淘汰→Get 回温至 DRAM; (3) Put→DRAM 淘汰→SSD 淘汰→Get 回温至 DRAM; (4) Put 大量数据触发 DRAM→SSD→NONE 三级下沉; (5) Get 命中 SSD 回温至 DRAM 数据完整性验证 (CRC); (6) Remove key 含 SSD blob; (7) SSD 空间满时 Alloc 返回失败走 Remove; (8) 空集群 Get 返回 UNMATCHED_KEY; (9) 同 key 多次 Put 覆盖旧数据; (10) 多 rank 场景 SSD 分配与淘汰 |
| 92 | IMPL | — | （test-only，验证端到端行为正确性） |

### 9.2 异常测试（Spec 12.2）

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 93 | TEST | `test/ut/testcase/memcache/csrc/integration/test_three_tier_cache.cpp` | 新增用例: (1) SSD 写入失败 → Put 仍成功但 WARN 日志; (2) SSD 读取失败 → Get 返回错误; (3) MetaService 重启 → RebuildMeta 恢复一致性; (4) LocalService 重启 → 重新 Mount 恢复; (5) Leader 切换 → 新 Leader 接管; (6) SSD 满时写入 → 淘汰后重试; (7) 网络断开 → 超时错误 |
| 94 | IMPL | — | （test-only，验证异常路径） |

### 9.3 并发测试（Spec 12.3）

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 95 | TEST | `test/ut/testcase/memcache/csrc/integration/test_three_tier_cache.cpp` | 新增用例: (1) Put 写入中并发 Get → cond_wait 等待 READABLE 后返回; (2) 多个 Get 同时命中 SSD 同一 key → 仅触发一次回温; (3) 回温中并发 Get → 去重检查感知 ALLOCATED 状态，等待 READABLE 后返回 |
| 96 | IMPL | — | （test-only，验证并发安全性） |

### 9.4 性能测试（Spec 12.4）

| # | 类型 | 文件 | 内容 |
|---|------|------|------|
| 97 | TEST | `test/ut/testcase/memcache/csrc/integration/test_three_tier_cache.cpp` | 新增用例: (1) SSD 回温延迟 < 目标值（单 blob 10ms 内）; (2) SSD 淘汰吞吐 > 目标值; (3) 三级缓存全路径延迟回归测试 |
| 98 | IMPL | — | （test-only，性能基准） |

---

## 任务摘要

| Phase | 任务数 | 文件数 |
|-------|--------|--------|
| P1 配置 & 基础设施 | 40 | 19 |
| P2 MmcSsdBlobAllocator | 4 | 2 |
| P3 DRAM→SSD 淘汰 | 12 | 6 |
| P4 SSD 淘汰 & Remove | 10 | 5 |
| P5 SSD→DRAM 回温 | 6 | 3 |
| P6 LocalService 变更 | 6 | 2 |
| P7 Lease 并发优化 | 4 | 3 |
| P8 错误处理 & 元数据同步 | 6 | 3 |
| P9 集成测试 | 8 | 1 |
| **合计** | **96** | **44** |

### 执行顺序建议

```
P1 ──→ P2 ──→ P3 ──→ P4 ──→ P5
               │         │
               │         ├──→ P6
               │         │
               └─────────┴──→ P8
               
P7 独立并行 (依赖 P3.3 完成后的 LocalService 结构)
P9 在所有功能完成后

Task 57-58 (BlobDeleteRequest Proto) ── P4 基础
Task 59-60 (MetaNetClient 注册) ── 依赖 57-58
Task 61-62 (LocalService BlobDelete) ── 依赖 57-58
Task 63-64 (SSD 淘汰流程) ── 依赖 57-62
Task 65-66 (Remove 含 SSD) ── 依赖 57-62

Task 67-68 (RewarmFromSSD) ── 依赖 P3 完成
Task 69-70 (Get SSD 命中) ── 依赖 67-68
Task 71-72 (回温去重) ── 依赖 67-68

Task 73-74 (CopyBlob SSD→BM) ── 依赖 P3 完成
Task 75-76 (InitUbsIo ssdSize) ── 依赖 P3.3 完成
Task 77-78 (Mount SSD) ── 依赖 75-76

Task 79-80 (read_lock_timeout 配置) ── 独立
Task 81-82 (cond_wait) ── 依赖 79-80

Task 83-84 (RebuildMeta 分流) ── 依赖 P3/P4/P5
Task 85-86 (错误处理) ── 依赖 P4/P5
Task 87-88 (Leader 切换) ── 依赖 83-84

Task 91-98 (集成测试) ── 依赖所有功能完成
```

**关键点**:
- P4 的核心是 BlobDeleteRequest RPC 通道打通（Task 57-62），之后 SSD 淘汰和 Remove 才能调用
- P5 回温的关键并发保护: Alloc + AddBlob 必须在 CopyBlob 之前（Task 68），确保并发 Get 去重可见
- P6 中 CopyBlob SSD→BM 分支（Task 74）无需临时 buffer，ubsIoProxy_->Get 直接写入 dst.gva_
- P7 独立于 SSD 功能，可随时并行开发，但需要 P3.3 后的 LocalService 结构
- P8 依赖 P3/P4/P5 的核心逻辑完成后才能补齐异常路径
- P9 集成测试建议使用真实 UBSIO mock 或多线程模拟，覆盖端到端数据完整性

# UBSIO(三级缓存盘管理组件)

> 代码基线:memcache 项目 develop 分支
> 核心目录:`src/memcache/csrc/under_api/ubs_io/`

---

## 一、一句话概述

UBSIO 是 MemCache 三级内存池(HBM → DRAM → SSD)中**最底层 SSD 层的接入组件**。当 DRAM 装不下时,冷数据被自动淘汰落到 SSD;应用再次读取时,数据从 SSD 自动回读到 DRAM 返回。整个过程**对应用完全透明——业务代码一行都不用改,只需打开一个配置开关**。它通过一个代理层(`MmcUbsIoProxy`)+ 一个动态库加载层(`DlUbsioApi`)对接外部 KV 引擎 `libubsio_kvc.so`,把 SSD 读写、批量操作、以及"NPU 显存零拷贝直读"这些能力封装成和内存操作一模一样的接口。

---

## 二、功能全景

### 2.1 UBSIO 在整体架构中的位置

```
        ┌──────────────────────────────┐
        │         应用层 / 业务         │
        │        (MemCache API)         │   ← 应用只看到统一 API,无感知分层
        └───────────────┬──────────────┘
                        │
        ┌───────────────▼──────────────┐
        │       本地服务 LocalService    │
        │  (mmc_local_service_default)   │   ← 三级池的调度中枢:淘汰/回读/blob管理
        │   HBM ──▶ DRAM ──▶ (淘汰触发)  │
        └───────────────┬──────────────┘
                        │  storage.enabled=true 时才走这条线
        ┌───────────────▼──────────────┐
        │           UBSIO 层            │
        │ MmcUbsIoProxy→DlUbsioApi(dlopen)│  ← 代理校验/埋点 + 动态加载
        │  → libubsio_kvc.so + SSD 硬件 │     + 外部 KV 引擎,真正落盘
        └──────────────────────────────┘
```

### 2.2 核心数据流

**写入路径(冷数据落盘):**
```
应用 Put ──▶ 数据先进 DRAM ──▶ DRAM 水位满,触发淘汰
         ──▶ LocalService 选中冷数据 ──▶ MmcUbsIoProxy.BatchPut/Put
         ──▶ DlUbsioApi ──▶ libubsio_kvc.so ──▶ 写入 SSD
```

**读取路径(热数据回读,对应用透明):**
```
应用 Get ──▶ DRAM/HBM 命中? ──是──▶ 直接返回
                              └─否──▶ MmcUbsIoProxy.Get ──▶ SSD 读出
                                   ──▶ 异步写回 DRAM ──▶ 返回给应用
```
应用永远拿到数据,感知不到它来自内存还是 SSD。

### 2.3 对外配置项

与三级缓存/UBSIO 特性相关的对外配置(均在 `mmc_config_const.h`):

| 配置项 | 默认 | 作用 |
|--------|------|------|
| `ock.mmc.local_service.storage.enabled` | `false` | **SSD 总开关**,决定 UBSIO 走不走 |
| `ock.mmc.evict_threshold_high` | `90` | **淘汰高水线(%)**,DRAM 使用率超过它触发淘汰 |
| `ock.mmc.evict_threshold_low` | `80` | **淘汰低水线(%)**,淘汰下沉到这个水位就停 |
| `ock.mmc.rewarm.dram_watermark` | `95` | **淘汰临界水线(%)**,淘汰冷数据时若 DRAM 已超过它,直接丢弃(先 Backup)、跳过下沉 SSD |
| `ock.mmc.storage.prefetch.enabled` | `false` | 预取开关 |
| CMake `BUILD_UBSIO` | 默认不构建 | 编译期开关,决定是否构建出 `libubsio_kvc.so`(见 `cmake/config_ubsio.cmake`) |

> 配置项的详细说明可参考 [多级池化 wiki](https://gitcode.com/Ascend/memcache/wiki/%E5%A4%9A%E7%BA%A7%E6%B1%A0%E5%8C%96.md)。

### 2.4 水线调度逻辑(淘汰 / Get 回温 / 预取)

**① 淘汰:** DRAM 使用率 ≥ high(90%)触发,按 LRU 挑冷数据下沉,淘到 ≤ low(80%)停(`HandleEvictSsdBranch`)。

```
     Trigger    MetaMgr    GAlloc     SSD
     |          |          |          |
     |--------->|          |          |   触发淘汰(DRAM ≥ high 90%)
     |          |--------->|          |   查 DRAM 是否 > rewarm(95%)?
     |          |<---------|          |   返回判断结果
     |          |          |          |
     |          |-------------------->|   分支③:写入 SSD(下沉 MOVE_DOWN)
     |          |<--------------------|   写成功
     |<---------|          |          |   完成(淘到 ≤ low 80% 停)
```
**水线窗口:** DRAM 使用率 ≥ 高水线 `evict_threshold_high`(90%)才触发淘汰,之后边淘边降,直到 ≤ 低水线 `evict_threshold_low`(80%)停止。

**每条被淘汰冷数据的下沉判定:**
- SSD 可用 且 DRAM ≤ 临界水线 `rewarm.dram_watermark`(95%) → 写入 SSD(MOVE_DOWN,正常下沉);
- DRAM > 临界水线(95%) → 跳过写 SSD,直接删除(内存已到临界,连搬迁开销都省掉;若已有 SSD 副本则先 Backup);
- SSD 不可用 / 无下层介质 / 写 SSD 失败 → 直接删除源数据。

**② Get 命中在 SSD(回温 rewarm):** DRAM 没有、只在 SSD 有时,把数据搬回 DRAM 再返回(`TryRewarmForGet`)。

```
     Client     MetaMgr    SSD        DRAM
     |          |          |          |
     |--------->|          |          |   Get key
     |          |--------->|          |   读 SSD(RewarmBlob);DRAM 无,数据在 SSD
     |          |<---------|          |   返回数据
     |          |-------------------->|   写回 DRAM
     |          |<--------------------|   写回完成
     |<---------|          |          |   返回给应用(计 GetHitSsd)
```
注:同 key 已在回温(pendingBlob)时,后到的 Get 最多等 500ms。

**③ 预取(prefetch,开关 `ock.mmc.storage.prefetch.enabled`,默认关):** Exist 命中且数据只在 SSD 时,异步提前回温(`ExistKey` → `TriggerPrefetch`)。

```
     Client     MetaMgr    Pool       SSD        DRAM
     |          |          |          |          |
     |--------->|          |          |          |   Exist key
     |          |--------->|          |          |   数据只在 SSD → Enqueue 预取(异步)
     |<---------|          |          |          |   Exist 立即返回(不阻塞)
     |          |          |--------->|          |   CheckAndEvict 腾 DRAM;读 SSD
     |          |          |<---------|          |   返回数据
     |          |          |-------------------->|   写回 DRAM
     |          |          |          |          |
     |------------------------------------------>|   之后再 Get 该 key,直接命中 DRAM
```

---

## 三、元数据一致性(重建场景)

LocalService 重启后重建元数据(`RegisterBm`)时,对每个 SSD blob 会调 `ubsIoProxyPtr_->Exist(key)` 核对:
- **SSD 上已不存在** → 从重建列表剔除(清理脏元数据);
- **内存里没记 SSD 副本但 SSD 上确实有** → 补一条 `MEDIA_SSD` 描述符(恢复丢失的元数据)。

这保证了重建后 Meta 记录与 SSD 实际内容一致。

---

## 四、编译、安装与卸载

### 4.1 编译参数

SSD/UBSIO 默认不构建,需显式打开开关:

| 参数 | 取值 | 说明 |
|------|------|------|
| CMake `-DBUILD_UBSIO` | `ON` / `OFF`(默认) | 是否构建 UBSIO(SSD 后端) |
| `build.sh` 第 7 位参数 `BUILD_UBSIO` | `ON` / `OFF`(默认) | 底层由 `-DBUILD_UBSIO` 透传 |
| `build_and_pack_run.sh --build_ubsio` | `ON` / `OFF`(默认) | 打包脚本的 SSD 开关 |
| `--build_mode` | `RELEASE`(默认)/ `DEBUG` / `ASAN` | 构建模式 |

打开 `BUILD_UBSIO` 后,构建流程会自动从 `openeuler/ubs-io`(tag `openEuler-24.03-LTS-SP4`)拉取源码,执行 `build.sh -t release --cli --pkg` 产出 `libubsio_kvc.so`,并拷贝到 `output/3rdparty/ubsio/lib/`(见 `cmake/config_ubsio.cmake`)。

推荐用打包脚本一键编译并打 run 包:

```bash
bash script/build_and_pack_run.sh --build_mode RELEASE --build_ubsio ON
```

### 4.2 安装

run 包命名为 `memcache_hybrid-${version}_${os}_${arch}.run`,默认安装到 `/usr/local/`。MemCache 依赖 MemFabric,需先装 MemFabric。

```bash
# 默认路径安装
bash memcache_hybrid-*_linux_aarch64.run
# 自定义安装路径
bash memcache_hybrid-*_linux_aarch64.run --install-path=${your_path}
```

安装后需在配置文件中启用 SSD:`config/mmc-local.conf` 与 `config/mmc-meta.conf` 里设 `ock.mmc.local_service.storage.enabled = true`(两侧配置需一致)。

### 4.3 卸载

卸载脚本 `uninstall.sh` 在安装目录下,去对应安装目录执行即可(默认路径如下;自定义安装路径时把 `/usr/local` 换成实际路径):

```bash
bash /usr/local/memcache_hybrid/latest/uninstall.sh
```

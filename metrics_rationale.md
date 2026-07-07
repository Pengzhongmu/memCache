# MemFabric 三项观测指标选取依据与实现分析

> **版本**: v2.1 | **更新日期**: 2026-07-06 | **基于 ptracer 提交**: 1a775910

## 实现状态总览

| 模块 | 状态 | 说明 |
|------|------|------|
| ptracer 延迟打点基础设施 | ✅ 已实现 | `586ad37e` 引入，`cd2adbc5`/`1a775910` 精炼；代码位于 `memfabric_hybrid` 仓库 `p99` 分支，尚未合入 memcache 3rdparty |
| Meta/Client mmc 层指标上报 | ✅ 已实现 | 本文档第 2-5 节为设计方案（已落地，适配新版 ptracer P50/P99/P999/AVG/MAX 格式） |

---

## 〇、ptracer 输出格式变更（已实现，memfabric_hybrid p99 分支）

> **注**: 以下新版 ptracer 代码位于 `memfabric_hybrid` 仓库 `p99` 分支（commit `586ad37e`~`1a775910`），尚未合入 memcache 的 `3rdparty/memfabric_hybrid/`。本方案已适配新版格式。

ptracer 在 `586ad37e` 提交中重构了延迟打点底层，引入四个新模块：

| 新文件 | 行数 | 职责 |
|--------|------|------|
| `src/util/csrc/ptracer/tracers/latency_recorder.h` | 228 | 顶层 facade，编排 TLS 聚合器 + 窗口采样器 + 后台采样线程 |
| `src/util/csrc/ptracer/tracers/percentile.h` | 421 | Log2 分桶蓄水池采样，支持 P50/P80/P90/P99/P999/P9999 |
| `src/util/csrc/ptracer/tracers/tls_aggregator.h` | 350 | 无锁写路径 TLS 聚合器（avg/max/percentile），pthread_key 实现 |
| `src/util/csrc/ptracer/tracers/window_sampler.h` | 306 | 时间窗口快照存储 + 后台采样线程（~1s 间隔），10s 滑动窗口 |

**输出列**从旧版变为新版：

| | 旧版列 | 新版列 | 影响 |
|---|---|---|---|
| **延迟统计** | MIN, MAX, AVG, TOTAL | **P50, P99, P999, AVG, MAX** | 带宽上报不能依赖 TOTAL 列 |
| **统计窗口** | 全量累计 | 10s 滑动窗口 + 全量兜底 | 数据更具时效性 |
| **底层 API** | 无分位查询 | `Latency()` / `P50()` / `P80()` / `P90()` / `P99()` / `P999()` / `P9999()` / `Qps()` / `Count()` / `MaxLatency()` | 新增分位延迟面板 |

`FormatString` 输出格式（对应 `ptracer_get_all_tp_string()` 的每行数据）：
```
旧: NAME  BEGIN  GOOD_END  BAD_END  ON_FLY  MIN(us)  MAX(us)  AVG(us)  TOTAL(us)
新: NAME  BEGIN  GOOD_END  BAD_END  ON_FLY  P50(us)  P99(us)  P999(us)  AVG(us)  MAX(us)
```

Header 行格式（以 `TIME` 列起始，`ptracer_utils.h:172-181`）：
```
TIME  NAME  BEGIN  GOOD_END  BAD_END  ON_FLY  P50(us)  P99(us)  P999(us)  AVG(us)  MAX(us)
```

**列索引**（带 TIME 前缀，共 11 列）：
```
列:  0      1    2      3         4        5       6        7        8         9       10
    TIME  NAME  BEGIN  GOOD_END  BAD_END  ON_FLY  P50(us)  P99(us)  P999(us)  AVG(us)  MAX(us)
```

**对本方案的核心影响**：原先用 `TOTAL(us)` 列承载累计字节数的 hack 失效（`FormatString` 不再输出 TOTAL 列），带宽上报需改用**直接原子计数器**方案。

### LatencyRecorder API 速览

`LatencyRecorder` 是每个 Tracepoint 内部持有的延迟记录器，写路径无锁（TLS 聚合），读路径由后台采样线程执行：

```cpp
// 写路径（业务线程，lock-free）
*rec << static_cast<int64_t>(diffNs);  // operator<< 等价于 Record()
rec->Record(latencyUs);                 // 也支持直接调用

// 读路径（采样线程 / 查询线程，mutex 保护）
rec->Latency();    // 窗口内平均延迟(us)，无窗口数据时回退到累计平均
rec->MaxLatency(); // 窗口内最大延迟(us)
rec->P50();        // 中位数
rec->P99();        // 99 分位
rec->P999();       // 99.9 分位
rec->P9999();      // 99.99 分位
rec->Qps();        // 窗口内 QPS
rec->Count();      // 累计请求总数
```

新版的 `Latency()` 返回的是**均值**（由 TLS 聚合器的 sum/count 计算），而非旧版的累计值（TOTAL）。

---

## 一、为什么是这三项

| 观测项 | 关注的问题 | 操作范围 |
|---|---|---|
| **操作延时** | Get / Put(Alloc) / Exist 的处理耗时是否正常？ | 读、写、Exist |
| **Swap 带宽** | 数据进出内存池的吞吐量是否触及硬件上限？ | 写（Put 方向）、读（Get 方向） |
| **传输延时** | 纯数据搬运阶段耗时多少？ | 写（Put BM 拷贝）、读（Get BM 拷贝） |

---

## 二、Prometheus Counter 指标（已实现）

> **状态**: 已按设计落地实现。

### 2.1 暴露方式（已实现）

Meta HTTP Server（`mmc_http_server.cpp`）的 `/metrics` 端点，调用 `MmcRestApiFacade::BuildPrometheusMetrics()`（`mmc_rest_api_facade.cpp`），从 `MmcMetaMetricManager::GetSnapshot()` 取数据，通过 `AppendOperationMetrics()` 输出 Prometheus counter 格式。

### 2.2 Put/Get/Exist Counter（已实现）

| 操作 | Prometheus 指标 | Counter 递增位置 |
|---|---|---|
| **Put（写）** | `memcache_alloc_requests_total` / `_successes_total` / `_failures_total` | `MmcMetaMgrProxy::Alloc()` / `BatchAlloc()` |
| **Get（读）** | `memcache_get_requests_total` / `_successes_total` / `_failures_total` / `_not_found_total` | `MmcMetaMgrProxy::Get()` / `BatchGet()` |
| **Exist** | `memcache_exist_key_requests_total` / `_successes_total` / `_failures_total` / `_not_found_total` | `MmcMetaMgrProxy::CheckExist()` / `CheckBatchExist()` |

对应 Batch 版本同理（`memcache_batch_get_*` 等）。

### 2.3 递增逻辑（已实现）

全部在 Meta 侧 `MmcMetaMgrProxy` 中，通过 `IncrementResultCounter()` 统一分发（`mmc_meta_mgr_proxy.h`）：

```cpp
static void IncrementResultCounter(MmcMetaMetricManager &metricManager, RestMetricType type, Result ret) {
    if (ret == MMC_OK) { metricManager.IncrementSuccessCounter(type); return; }
    if (ret == MMC_UNMATCHED_KEY) { metricManager.IncrementNotFoundCounter(type); return; }
    metricManager.IncrementFailureCounter(type);
}
```

**Client 侧没有任何 counter。** 所有请求计数只在 Meta 服务端 RPC 处理路径上递增。

---

## 三、延时数据来源分析

### 3.1 Meta 侧操作延时（已实现）

Meta 侧通过 ptracer 打点采集操作延时，与 counter 在同一位置：

| 操作 | Meta 侧打点 | 测量内容 |
|---|---|---|
| **Put (Alloc)** | `TP_MMC_META_MGR_ALLOC` | 包裹 `metaMangerPtr_->Alloc()` |
| **Get** | `TP_MMC_META_GET` | 包裹整个 Get RPC handler |
| **Exist** | `TP_MMC_META_EXIST` | 包裹整个 Exist RPC handler |

> 注：以上 tracepoint ID 需在新增的 mmc ptracer 模块中通过 `PTRACER_ID(moduleId, traceId)` 定义，类似于现有的 `hybm_ptracer.h`（模块 0）。mmc 应使用新的模块 ID（如模块 1）。

### 3.2 Client 侧传输延时和带宽

**带宽**: 不再依赖 ptracer 的 `TOTAL` 列，改为在 BM 代理层维护直接的原子计数器：

```cpp
// MmcBmProxy 内部
std::atomic<int64_t> totalPutBytes_{0};
std::atomic<int64_t> totalGetBytes_{0};

// BatchDataPut 中:
uint64_t totalSize = std::accumulate(sizes.begin(), sizes.end(), 0ULL);
// ... SmemBmCopyBatch ...
totalPutBytes_.fetch_add(static_cast<int64_t>(totalSize), std::memory_order_relaxed);  // ← 直接累加
```

> ✅ 已实现：`mmc_bm_proxy.h` 中添加 `totalPutBytes_`/`totalGetBytes_` 原子计数器及 `GetTotalPutBytes()`/`GetTotalGetBytes()` getter。`BatchDataPut`/`BatchDataGet` 中已添加 `fetch_add`。

**设计理由**：字节计数是纯累加操作，不需要延迟打点的分位/窗口/采样能力。用 `std::atomic<int64_t>` 直接累加比走 ptracer 链路更直接，开销更小（~5ns vs ~80ns），且语义清晰。

**传输延时 — `SubmitPutTask` 和 `PutData2Blobs`**（`mmc_client_default.cpp`）：

```cpp
// SubmitPutTask: 第一个 batch 同步 BM 拷贝
TP_TRACE_BEGIN(TP_MMC_LOCAL_BATCH_PUT_SYNC);
auto ret = bmProxy_->BatchDataPut(copyDesc.srcs, copyDesc.dsts, copyDesc.sizes, mediaType);
TP_TRACE_END(TP_MMC_LOCAL_BATCH_PUT_SYNC, ret);

// PutData2Blobs 末尾: 等待所有异步 batch 完成
TP_TRACE_BEGIN(TP_MMC_LOCAL_PUT_WAIT_FUTURE);
WaitFeatures(futures, batchResult);
TP_TRACE_END(TP_MMC_LOCAL_PUT_WAIT_FUTURE, 0);
```

> ✅ 已实现：`SubmitPutTask()`、`SubmitGetTask()`、`PutData2Blobs()`、`BatchGet()` 中已存在对应的 TP_TRACE 调用。传输延时打点使用新版 ptracer，提供 P50/P99/P999/AVG/MAX 分位值，可输出到 Prometheus 面板。

### 3.3 当前代码中已有的 tracepoint（仅供参考）

目前仅定义了模块 0（HYBM）的 tracepoint，位于 `src/hybm/csrc/common/hybm_ptracer.h`，包含 SDMA/RDMA/URMA/Indirect 传输路径的打点。mmc 模块需要新建独立的 ptracer 头文件定义自己的 tracepoint。

---

## 四、Client 侧数据如何上报（不走文件读取）

Client 侧已有 `ptracer_get_all_tp_string()` 函数，它读取的是 ptracer **内存中的 Tracepoint 数组**（`DefaultTracer::GetInstance().GenerateAllTpString()`），**不是文件**。文件是后台 dump 线程（每 10s）异步写的，数据源头在内存。

流程（已实现）：

```
Client 进程（运行中）
  PeriodicTask (每 30s)
    │
    ├── ptracer_get_all_tp_string()    ← 读取 ptracer 内存数据，不走文件 IO
    │     └── 解析目标 tracepoint 的 FormatString 输出行:
    │           TP_MMC_LOCAL_BATCH_PUT_SYNC   → P50/P99/P999/AVG/MAX(us) = 同步 BM 拷贝延迟
    │           TP_MMC_LOCAL_PUT_WAIT_FUTURE  → P50/P99/P999/AVG/MAX(us) = 异步等待延迟
    │           TP_MMC_LOCAL_BATCH_GET_SYNC   → P50/P99/P999/AVG/MAX(us) = Get BM 拷贝延迟
    │           (Get 侧同理对应的 WAIT_FUTURE)
    │
    ├── 直接读取 MmcBmProxy 的原子计数器:
    │     totalPutBytes_  → 累计 Put 字节数
    │     totalGetBytes_  → 累计 Get 字节数
    │     (上报后做 diff，计算周期内带宽 = Δbytes / Δt)
    │
    └── SyncCall(ML_REPORT_METRICS_REQ) → 发到 Meta
```

**FormatString 解析要点**: `ptracer_get_all_tp_string()` 返回的文本每行格式为空白分隔的固定列（参考 `ptracer_utils.h:146-170`）：

```
NAME  BEGIN  GOOD_END  BAD_END  ON_FLY  P50(us)  P99(us)  P999(us)  AVG(us)  MAX(us)
```

按空格 split 后取对应列即可。注意：列顺序是新版格式（P50→P99→P999→AVG→MAX），与旧版（MIN→MAX→AVG→TOTAL）完全不同。

**Header 行格式**（`ptracer_utils.h:172-181`）：
```
TIME  NAME  BEGIN  GOOD_END  BAD_END  ON_FLY  P50(us)  P99(us)  P999(us)  AVG(us)  MAX(us)
```

输出时第一行为 Header，后续每行为一个活跃 tracepoint 的数据行。

**为什么不能从文件读：** 文件是 10s dump 一次的快照，可能有时延；而且多 Client 场景下文件路径管理复杂。`ptracer_get_all_tp_string()` 直接从内存取当前值，实时性更好，也不依赖文件系统。

### Meta 侧同样不走文件（计划）

Meta 自身 Alloc/Get/Exist 的延时同样从 `ptracer_get_all_tp_string()` 内存读取，解析对应 tracepoint 的 P50/P99/P999/AVG 列，在 `/metrics/ptracer_parsed` 端点输出。

### 带宽的增量计算（计划）

原子计数器是**累加值**，上报时需要做 diff：

```cpp
// PeriodicTask 中:
int64_t curPut = bmProxy_->totalPutBytes_.load(std::memory_order_relaxed);
int64_t curGet = bmProxy_->totalGetBytes_.load(std::memory_order_relaxed);
int64_t putBandwidthBps = (curPut - lastPutBytes_) * 8 / 30;  // 30s 周期, bps
int64_t getBandwidthBps = (curGet - lastGetBytes_) * 8 / 30;
lastPutBytes_ = curPut;
lastGetBytes_ = curGet;
```

---

## 五、完整数据流（已实现）

```
                          ┌─ Meta 进程 ──────────────────────────────────────┐
                          │                                                  │
  Meta 自身 ptracer ──────┤→ ptracer_get_all_tp_string()                     │
  (内存 Tracepoint 数组)   │   解析 TP_MMC_META_MGR_ALLOC / _GET / _EXIST    │
                          │   提取 P50 | P99 | P999 | AVG | MAX 列           │
                          │                                                  │
                          │  GET /metrics/ptracer_parsed                     │
                          │   输出 Prometheus gauge:                          │
                          │   memcache_alloc_latency_us{p50,p99,p999,avg,max}│
                          │   memcache_get_latency_us{p50,p99,avg}           │
                          │   memcache_exist_latency_us{p50,p99,avg}         │
                          │                                                  │
  Client RPC 上报 ────────┤→ HandleReportMetrics                              │
  (ML_REPORT_METRICS_REQ) │   存储 client_metrics_map[rankId]                 │
                          │   + 输出 bandwidth/transfer_latency gauge         │
                          └──────────────────────────────────────────────────┘
                                   │
                                   ▼
                            Prometheus scrape
                                   │
                                   ▼
                               Grafana
```

```
┌─ Client 进程 ─────────────────────────────────────────────────┐
│                                                               │
│  ptracer 内存数组 (TracepointCollection)                       │
│    TP_MMC_LOCAL_BATCH_PUT_SYNC   ← SubmitPutTask 写入         │
│    TP_MMC_LOCAL_PUT_WAIT_FUTURE  ← PutData2Blobs 写入         │
│    TP_MMC_LOCAL_BATCH_GET_SYNC   ← Get 侧同步 BM 拷贝         │
│    TP_MMC_LOCAL_GET_WAIT_FUTURE  ← Get 侧异步等待             │
│        → 提供延迟数据: P50/P99/P999/AVG/MAX                    │
│                                                               │
│  MmcBmProxy 原子计数器                                         │
│    totalPutBytes_  ← BatchDataPut 每次累加                    │
│    totalGetBytes_  ← BatchDataGet 每次累加                    │
│        → 提供带宽数据: 纯累加，不走 ptracer                      │
│                                                               │
│  PeriodicTask (每 30s)                                         │
│    ptracer_get_all_tp_string() → 解析延迟列 → ReportMetricsReq │
│    totalPutBytes_ diff         → 计算带宽   → ReportMetricsReq │
│    metaNetClient_->SyncCall() ─────────────────────────────────┼──→ Meta
│                                                               │
└───────────────────────────────────────────────────────────────┘
```

---

## 六、Grafana 面板设计

### 6.1 Put / Get / Exist 操作延时（Meta 侧）

| 面板 | 指标 | 类型 | 说明 |
|---|---|---|---|
| Alloc (Put) 延时 P50 | `memcache_alloc_latency_us_p50` | Timeseries, μs | 中位数，稳健中心趋势 |
| Alloc (Put) 延时 P99 | `memcache_alloc_latency_us_p99` | Timeseries, μs | SLA 边界，99% 请求在此内 |
| Alloc (Put) 延时 P999 | `memcache_alloc_latency_us_p999` | Timeseries, μs | 极端长尾检测 |
| Alloc (Put) 延时 avg | `memcache_alloc_latency_us_avg` | Timeseries, μs | 均值趋势 |
| Alloc (Put) 延时 max | `memcache_alloc_latency_us_max` | Timeseries, μs | 最坏情况 |
| Get 延时 P50/P99/avg | `memcache_get_latency_us_{p50,p99,avg}` | Timeseries, μs | 同上 |
| Exist 延时 P50/P99/avg | `memcache_exist_latency_us_{p50,p99,avg}` | Timeseries, μs | 同上 |

**面板布局建议**: 将 Alloc P50/P99/P999 叠在同一 Timeseries 面板（不同颜色/线型），直观显示分位曲线间距。间距变宽说明延迟抖动增大。

### 6.2 Swap 带宽 & 传输延时（Client 侧）

| 面板 | 指标 | 类型 | 说明 |
|---|---|---|---|
| Swap 带宽 Put | `memcache_swap_bandwidth_bps{direction="put"}` | Timeseries, bytes/s | Put 方向吞吐量 |
| Swap 带宽 Get | `memcache_swap_bandwidth_bps{direction="get"}` | Timeseries, bytes/s | Get 方向吞吐量 |
| 传输延时 Put P50 | `memcache_transfer_latency_us{operation="put",quantile="p50"}` | Timeseries, μs | BM 拷贝中位数 |
| 传输延时 Put P99 | `memcache_transfer_latency_us{operation="put",quantile="p99"}` | Timeseries, μs | BM 拷贝长尾 |
| 传输延时 Put avg | `memcache_transfer_latency_us{operation="put",quantile="avg"}` | Timeseries, μs | BM 拷贝均值 |
| 传输延时 Get xx | 同上 Get 方向 | Timeseries, μs | — |

### 6.3 与现有 Counter 面板联动

- 延时面板和 QPS 面板并列，时间窗口一致，可直接观察高 QPS 下延时是否恶化
- **分位间距监控**: 新增 `P99 - P50` 或 `P99 / P50` 衍生指标，当比值突增时说明出现长尾，触发告警
- **带宽 vs 延时联合分析**: 同一 dashboard 中带宽面板与传输延时面板上下对齐，判断吞吐量接近上限时延时的退化程度
- **P9999 极端尾延迟**: 新 ptracer 支持 P9999（99.99 分位），可用于检测极少数超长延迟请求

---

## 七、与 Mooncake 对比

| | Mooncake | Memcache |
|---|---|---|
| **Put/Get/Exist 延时** | Client 侧 `put_latency_us`/`get_latency_us` histogram + `rpc_latency` histogram | Meta ptracer (`_MGR_ALLOC`/`_GET`/`_EXIST`) + Client ptracer (`_SYNC`+`_WAIT_FUTURE`) |
| **分位统计** | Prometheus histogram (summary) → P50/P90/P99 | ptracer Log2 分桶蓄水池采样 → P50/P80/P90/P99/P999/P9999 |
| **带宽** | TransferEngine `total_read/write_bytes` | MmcBmProxy 原子计数器 `totalPutBytes_` / `totalGetBytes_` |
| **数据采集方式** | Client HTTP `/metrics` (独立) + Master HTTP `/metrics` (独立) | Client RPC 上报到 Meta → Meta HTTP `/metrics/ptracer_parsed` 统一暴露 |
| **是否读文件** | 不读，Prometheus 内存 counter/histogram | 不读，`ptracer_get_all_tp_string()` 读内存 Tracepoint 数组 |

---

## 八、修改清单

### 8.1 已完成

| 文件 | 改动 | 状态 |
|---|---|---|
| `src/util/csrc/ptracer/tracers/latency_recorder.h` | 新增 LatencyRecorder：P50/P80/P90/P99/P999/P9999 + Latency/Max/Qps/Count | ✅ 已实现 (memfabric_hybrid p99) |
| `src/util/csrc/ptracer/tracers/percentile.h` | 新增 Log2 分桶蓄水池采样 | ✅ 已实现 (memfabric_hybrid p99) |
| `src/util/csrc/ptracer/tracers/tls_aggregator.h` | 新增 TLS 无锁聚合器（avg/max/percentile） | ✅ 已实现 (memfabric_hybrid p99) |
| `src/util/csrc/ptracer/tracers/window_sampler.h` | 新增时间窗口快照 + 后台采样线程（~1s） | ✅ 已实现 (memfabric_hybrid p99) |
| `src/util/csrc/ptracer/tracers/ptracer_tracepoint.h` | 重构 Tracepoint 使用 LatencyRecorder，移除旧的 min/max/avg/total | ✅ 已实现 (memfabric_hybrid p99) |
| `src/util/csrc/ptracer/tracers/ptracer_utils.h` | 更新 FormatString 输出 P50/P99/P999/AVG/MAX | ✅ 已实现 (memfabric_hybrid p99) |
| `src/util/csrc/ptracer/tracers/ptracer_default.h/cpp` | 适配新版 Tracepoint 接口 | ✅ 已实现 (memfabric_hybrid p99) |
| `test/ut/testcase/utils/ptracer_percentile_test.cpp` | 新增 percentile UT | ✅ 已实现 (memfabric_hybrid p99) |
| `mmc_ptracer.h` | 已存在，Module 1 tracepoint 定义（含 Client/Meta 全部所需 tracepoint） | ✅ 已存在 |

### 8.2 Client 侧（已实现）

| 文件 | 改动 | 状态 |
|---|---|---|
| `mmc_bm_proxy.h` | 新增 `std::atomic<int64_t> totalPutBytes_{0}` 和 `totalGetBytes_{0}` 原子计数器；`BatchDataPut`/`BatchDataGet` 中 `fetch_add(totalSize)` | ✅ 已实现 |
| `mmc_client_default.cpp` | 注册 `client_metrics_report` 周期任务(30s)：读取 `ptracer_get_all_tp_string()` 解析延迟列 + 读取 `bmProxy_` 字节计数器做 diff → 填 `ReportMetricsRequest` → `SyncCall(ML_REPORT_METRICS_REQ)` | ✅ 已实现 |
| `mmc_client_metrics.h` (新增) | ptracer FormatString 解析器：按空格 split 取 P50/P99/P999/AVG/MAX 列；新版列顺序 `[TIME, NAME, BEGIN, GOOD_END, BAD_END, ON_FLY, P50, P99, P999, AVG, MAX]` | ✅ 已实现 |

### 8.3 协议 & Meta 侧（已实现）

| 文件 | 改动 | 状态 |
|---|---|---|
| `mmc_msg_base.h` | 新增 `ML_REPORT_METRICS_REQ = 21`，`ML_REPORT_METRICS_RESP = 12` | ✅ 已实现 |
| `mmc_msg_client_meta.h` | 新增 `ReportMetricsRequest`/`ReportMetricsResponse`：包含 bandwidth(Bps) 和 transfer latency(P50/P99/P999/AVG/MAX) 字段，按 rank 标识 | ✅ 已实现 |
| `mmc_meta_net_server.h/cpp` | 注册 `HandleReportMetrics`，`MmcMetaClientMetricsStore` 存储每 rank 指标；`HandleLinkBroken` 清理 | ✅ 已实现 |
| `mmc_meta_client_metrics.h` (新增) | PerClientMetrics 结构 + 线程安全 MmcMetaClientMetricsStore | ✅ 已实现 |
| `mmc_rest_api_facade.h/cpp` | 新增 `BuildPtracerParsedMetrics()`：解析 Meta ptracer P50/P99/P999/AVG/MAX → Prometheus gauge；输出 Client 上报的 bandwidth/transfer_latency gauge | ✅ 已实现 |
| `mmc_http_server.cpp` | 新增 `GET /metrics/ptracer_parsed` 端点 | ✅ 已实现 |
| `mmc_meta_service.h` | 新增 `GetMetaNetServer()` 公开访问器 | ✅ 已实现 |
| `mmc_rest_api_facade.h/cpp` | 新增 `BuildPtracerParsedMetrics()`：解析 Meta ptracer 的 P50/P99/P999/AVG/MAX → `memcache_{alloc,get,exist}_latency_us` gauge（带 `quantile` label）；输出 Client 上报的 bandwidth/transfer_latency gauge | ❌ 未开始 |
| `mmc_http_server.cpp` | 注册 `GET /metrics/ptracer_parsed` | ❌ 未开始 |

### 8.4 无需修改的部分

| 模块 | 原因 |
|---|---|
| ptracer 核心（`ptracer.h`、`ptracer_tracepoint.h` 等） | 已在 `586ad37e`~`1a775910` 中完成重构，新版自动提供 P50/P99/P999/AVG/MAX |
| `ptracer_get_all_tp_string()` | 返回值格式自动匹配新版 FormatString，解析器适配即可 |
| `smem_bm_copy_batch()` | 底层 BM 拷贝接口不变，MmcBmProxy 在其上层封装 |

### 8.5 新版 ptracer 输出列解析参考

`ptracer_get_all_tp_string()` 返回的每行数据按空格分隔（参考 `ptracer_utils.h:146-170`）：

```
列索引:  0      1      2         3        4       5        6        7         8       9
列名:   NAME  BEGIN  GOOD_END  BAD_END  ON_FLY  P50(us)  P99(us)  P999(us)  AVG(us)  MAX(us)
示例:   TP_XX  117    117       0        0       650.123  12800.45 15800.23  713.658  16193.22
输出前:  TIME(23字符宽度)
```

**与旧版的区别**: 旧版列 5-8 为 `MIN(us) | MAX(us) | AVG(us) | TOTAL(us)`，新版为 `P50 | P99 | P999 | AVG | MAX`。列 0-4 (NAME~ON_FLY) 不变。输出首行为 Header 行（以 `TIME` 列起始），后续为数据行。

**解析注意事项**：
- 数值列是 `std::ios::fixed` + `precision(3)` 格式的浮点数，解析时需处理小数点
- `NAME` 列固定宽度 40 字符，超长截断
- 每列宽度 15 字符（`DIGIT_WIDTH`），按空格分隔
- 第一行是 Header 行，需跳过

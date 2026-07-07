# MemFabric 三项观测指标 Grafana 展示指南

> **对应实现**: grafana_0706 分支 | **数据源**: Meta HTTP `/metrics/ptracer_parsed` 端点

## 一、快速安装 Prometheus + Grafana

### 方案 A: Docker Compose（推荐）

```bash
mkdir -p ~/memcache-monitoring && cd ~/memcache-monitoring

cat > docker-compose.yml << 'EOF'
version: '3'
services:
  prometheus:
    image: prom/prometheus:latest
    container_name: prometheus
    ports:
      - "9090:9090"
    volumes:
      - ./prometheus.yml:/etc/prometheus/prometheus.yml
    command:
      - '--config.file=/etc/prometheus/prometheus.yml'
    extra_hosts:
      - "host.docker.internal:host-gateway"

  grafana:
    image: grafana/grafana:latest
    container_name: grafana
    ports:
      - "3000:3000"
    environment:
      - GF_AUTH_ANONYMOUS_ENABLED=true
      - GF_SECURITY_ADMIN_PASSWORD=admin
EOF
```

### 方案 B: apt 直接安装

```bash
sudo apt update
sudo apt install -y prometheus grafana
```

## 二、配置 Prometheus 抓取

创建 `prometheus.yml`：

```yaml
global:
  scrape_interval: 15s
  evaluation_interval: 15s

scrape_configs:
  # Job 1: Meta 原有 counter 指标 (不变)
  - job_name: 'memcache-meta'
    static_configs:
      - targets: ['<META_HOST>:<META_PORT>']
    metrics_path: '/metrics'

  # Job 2: 新增延时 + 带宽 + 传输延时 gauge
  - job_name: 'memcache-meta-ptracer'
    static_configs:
      - targets: ['<META_HOST>:<META_PORT>']
    metrics_path: '/metrics/ptracer_parsed'
```

> **注意**: `<META_HOST>:<META_PORT>` 替换为实际 Meta HTTP Server 地址。
> Docker 方式下如果 Meta 在宿主机，使用 `host.docker.internal`。

## 三、启动

```bash
# === Docker ===
cd ~/memcache-monitoring
docker compose up -d

# === apt ===
sudo systemctl start prometheus grafana-server
```

验证服务状态：

```bash
# Prometheus
curl -s http://localhost:9090/api/v1/targets | jq '.data.activeTargets[] | {job, health}'

# Grafana
curl -s http://localhost:3000/api/health
```

## 四、导入 Dashboard 模板

### 4.1 访问 Grafana

浏览器打开 **`http://localhost:3000`**，首次登录 `admin` / `admin`。

### 4.2 配置数据源

```
左侧齿轮 ⚙ → Data Sources → Add data source → Prometheus
  Name: Prometheus
  URL:  http://localhost:9090
  → Save & test → 应显示 "Data source is working"
```

### 4.3 导入仓库自带模板

仓库 `example/metrics/` 目录下提供了两个 Dashboard JSON：

| 文件 | 说明 |
|------|------|
| `memcache_dashboard_graph.json` | vLLM MemCache 监控看板（时序图为主） |
| `memcache_dashboard_math.json` | Memcache Monitoring Dashboard（数字表格为主） |

导入步骤：

```
左侧 + → Import → Upload JSON file → 选择文件 → 数据源选 Prometheus → Import
```

现有面板包括：DRAM 使用率、缓存命中率、QPS、Key 数量趋势、错误率、Segment 使用率、驱逐次数 等。

## 五、新增面板 — 三项观测指标

现有模板缺少本次实现的延时/带宽/传输延时面板。以下是在 Grafana UI 中手动添加的操作步骤。

### 5.1 Alloc (Put) 操作延时 — P50/P99/P999 叠图

```
右上角 Add → Visualization
  Data source: Prometheus
  Panel title: Alloc (Put) Latency
  Panel type: Time series

  Queries (添加三条):
  ┌──────────────────────────────────────────────────────┐
  │ A: memcache_alloc_latency_us{quantile="p50"}         │
  │ B: memcache_alloc_latency_us{quantile="p99"}         │
  │ C: memcache_alloc_latency_us{quantile="p999"}        │
  └──────────────────────────────────────────────────────┘

  Legend: {{ quantile }}
  Unit: microseconds (μs)
  → Apply
```

同样方式创建：

| 面板名 | 指标 | quantile filter |
|--------|------|-----------------|
| Get Latency | `memcache_get_latency_us` | `p50`, `p99`, `avg` |
| Exist Latency | `memcache_exist_latency_us` | `p50`, `p99`, `avg` |

### 5.2 Swap 带宽

```
Add → Visualization → Time series
  Title: Swap Bandwidth (B/s)

  Query A: memcache_swap_bandwidth_bps{direction="put"}
  Query B: memcache_swap_bandwidth_bps{direction="get"}
  Legend: {{ direction }} @ rank={{ rank }}
  Unit: bytes/sec (SI)
```

### 5.3 传输延时 — Put Sync

```
Add → Visualization → Time series
  Title: Transfer Latency - Put Sync

  Query A: memcache_transfer_latency_us{operation="put",phase="sync",quantile="p50"}
  Query B: memcache_transfer_latency_us{operation="put",phase="sync",quantile="p99"}
  Legend: {{ quantile }}
  Unit: microseconds (μs)
```

同样方式再创建三个面板：

| 面板名 | operation | phase |
|--------|-----------|-------|
| Transfer Latency - Put Wait | `put` | `wait` |
| Transfer Latency - Get Sync | `get` | `sync` |
| Transfer Latency - Get Wait | `get` | `wait` |

### 5.4 分位间距告警（长尾检测）

```
Add → Visualization → Time series
  Title: P99/P50 Ratio (Tail Latency Alert)

  Query: memcache_alloc_latency_us{quantile="p99"}
         /
         memcache_alloc_latency_us{quantile="p50"}

  Thresholds: Add threshold
    - 3 → yellow  (P99 超过 P50 3倍 告警)
    - 5 → red     (P99 超过 P50 5倍 严重)
  Unit: none
```

## 六、面板布局建议

```
┌──────────────────────── Dashboard 顶部 ────────────────────────┐
│  Row 1: 总览                                                  │
│  ┌ Key Count ──┐ ┌ DRAM Usage ──┐ ┌ Cache Hit Rate ──┐       │
│  └─────────────┘ └──────────────┘ └──────────────────┘       │
├────────────────────────────────────────────────────────────────┤
│  Row 2: 操作延时 (本次新增)                                    │
│  ┌── Alloc Latency P50/P99/P999 ──┐ ┌── Get Latency ──┐      │
│  │  三条线叠在同一图，间距拉大=抖动 │  │  P50/P99/avg    │      │
│  └────────────────────────────────┘ └─────────────────┘      │
│  ┌── Exist Latency ──┐ ┌── P99/P50 Ratio (告警) ──┐         │
│  └───────────────────┘ └──────────────────────────┘         │
├────────────────────────────────────────────────────────────────┤
│  Row 3: 带宽 + 传输延时 (本次新增)                             │
│  ┌── Swap Bandwidth Put/Get ──┐ ┌── Transfer Lat Put Sync ─┐ │
│  │  按 rank 分线               │ │  P50/P99 叠图             │ │
│  └────────────────────────────┘ └──────────────────────────┘ │
│  ┌── Transfer Lat Put Wait ──┐ ┌── Transfer Lat Get Sync ──┐ │
│  └───────────────────────────┘ └───────────────────────────┘ │
├────────────────────────────────────────────────────────────────┤
│  Row 4: 原有面板 (QPS, 错误率, Segment 使用率)                 │
│  ┌ QPS ──┐ ┌ Error Rate ──┐ ┌ Segment Usage ──┐            │
│  └───────┘ └──────────────┘ └─────────────────┘            │
└────────────────────────────────────────────────────────────────┘
```

## 七、Prometheus 指标全集参考

### 原有指标 (`GET /metrics`)

| 类别 | 指标名 | 类型 | Label |
|------|--------|------|-------|
| 请求计数 | `memcache_{alloc,get,exist_key,...}_requests_total` | counter | — |
| 成功/失败 | `memcache_{alloc,get,exist_key,...}_successes_total` | counter | — |
| 未命中 | `memcache_{get,exist_key,...}_not_found_total` | counter | — |
| 驱逐 | `memcache_evict_operations_total` 等 | counter | — |
| Key 数量 | `memcache_stored_keys` | gauge | — |
| 容量 | `memcache_total_capacity_bytes` | gauge | `medium="hbm\|dram\|ssd"` |
| Segment | `memcache_segment_capacity_bytes` | gauge | `segment="rank-N-hbm\|..."` |

### 新增指标 (`GET /metrics/ptracer_parsed`)

#### Meta 操作延时 (来自 Meta 自身 ptracer)

| 指标 | Label | 类型 | 说明 |
|------|-------|------|------|
| `memcache_alloc_latency_us` | `quantile="p50\|p99\|p999\|avg\|max"` | gauge | Alloc(Put) 延时，μs |
| `memcache_get_latency_us` | `quantile="p50\|p99\|avg"` | gauge | Get 延时，μs |
| `memcache_exist_latency_us` | `quantile="p50\|p99\|avg"` | gauge | Exist 延时，μs |

**数据来源**: Meta 进程自身 ptracer，tracepoint `TP_MMC_META_PUT` / `TP_MMC_META_GET` / `TP_MMC_META_EXIST`

#### Client 上报 — 带宽

| 指标 | Label | 类型 | 说明 |
|------|-------|------|------|
| `memcache_swap_bandwidth_bps` | `direction="put\|get"`, `rank="<n>"` | gauge | 每 rank 的 Swap 带宽 (B/s) |

**数据来源**: `MmcBmProxy::totalPutBytes_` / `totalGetBytes_` 原子计数器，30s 周期 diff 计算后通过 RPC 上报。

#### Client 上报 — 传输延时

| 指标 | Label | 类型 | 说明 |
|------|-------|------|------|
| `memcache_transfer_latency_us` | `operation="put\|get"`, `phase="sync\|wait"`, `quantile="p50\|p99\|p999\|avg\|max"`, `rank="<n>"` | gauge | BM 拷贝延时，μs |

**数据来源**: Client ptracer，tracepoint `TP_MMC_LOCAL_BATCH_PUT_SYNC` / `TP_MMC_LOCAL_PUT_WAIT_FUTURE` / `TP_MMC_LOCAL_BATCH_GET_SYNC` / `TP_MMC_LOCAL_GET_WAIT_FUTURE`

**sync vs wait 语义**:
- `sync`: 首个 batch 的同步 BM 拷贝耗时 (`SubmitPutTask` / `SubmitGetTask` 同步路径)
- `wait`: 等待所有异步 batch 完成的耗时 (`PutData2Blobs` / `BatchGet` 中 `WaitFeatures`)

## 八、完整验证流程

```bash
# 1. 确保 Meta 已启动
curl http://<META_HOST>:<META_PORT>/metrics/ptracer_parsed
# 应输出 Prometheus 格式文本 (即使值为0)

# 2. 确保 Client 已启动并执行了读写操作
# 等待至少 30s (首次上报周期)

# 3. 检查 Prometheus targets
curl http://localhost:9090/api/v1/targets | jq '.data.activeTargets[] | {job, health}'
# 预期: "health": "up"

# 4. 查询指标数据
curl 'http://localhost:9090/api/v1/query?query=memcache_alloc_latency_us' | jq '.data.result'
# 应返回数据行

# 5. 浏览器访问 Grafana
# http://localhost:3000 → Dashboard → 数据应正常刷新
```

## 九、快速排障

| 现象 | 可能原因 | 解决 |
|------|---------|------|
| `/metrics/ptracer_parsed` 返回空 | ptracer 未初始化 | 确认启动时调用 `ptracer_init()` |
| 延时指标始终为 0 | ptracer 是旧版格式 (MIN/MAX 列) | 需合入 `memfabric_hybrid` p99 分支 |
| Client 指标 (带宽/传输延时) 始终为 0 | Client 未连上 Meta 或 RPC 失败 | 检查 Client 日志中的 WARN 行 |
| Grafana 面板 "No data" | 数据源配置或 PromQL 错误 | 在 Grafana Explore 中手动输入 PromQL 验证 |
| Docker 容器无法访问 Meta | 容器网络隔离 | 将 `localhost` 改为 `host.docker.internal` |
| P99/P50 间距突然变大 | 出现长尾延迟 | 检查 P999 面板 + 服务器负载 |

## 十、新版 ptracer (P50/P99/P999) vs 旧版 (MIN/MAX/AVG) 在 Grafana 的差异

| 旧版 MIN/MAX/AVG | 新版 P50/P99/P999/AVG/MAX | Grafana 表现 |
|---|---|---|
| MIN 对毛刺不敏感 | P50: 稳健中心趋势 | 曲线平稳，不受极端值影响 |
| MAX 极易被单次毛刺抬高 | P99: 反映 99% 用户 SLA | 设定 SLA 线，P99 超线即告警 |
| 无法检测长尾 | P999: 揭示 0.1% 极端延迟 | 单独面板，突增说明有极端请求 |
| AVG 掩盖分布形态 | P50/P99/P999 三条线间距 | 间距拉大 = 延迟抖动增大，直观可见 |
| 无窗口概念 | 10s 滑动窗口 + 全量兜底 | 数据更具时效性，毛刺迅速收敛 |

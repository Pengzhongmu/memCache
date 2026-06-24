# metrics

提供 MemCache 的 Grafana 监控面板样例，可直接导入 Grafana 使用。

## 文件说明

| 文件 | 说明 |
|------|------|
| `memcache_dashboard_graph.json` | vLLM MemCache 监控看板，侧重缓存命中率和 Segment 维度监控 |
| `memcache_dashboard_math.json` | MemCache 通用监控大盘，覆盖各操作的请求/成功/失败计数及内存分配 |

## 使用方式

1. 确保已配置 Prometheus 数据源
2. 在 Grafana 中通过 **Dashboards → New → Import** 导入对应的 JSON 文件
3. 导入后选择对应的 Prometheus 数据源即可

## 监控指标

### memcache_dashboard_graph.json

| 面板 | 类型 | 说明 |
|------|------|------|
| DRAM 使用率 | Gauge | `allocated_bytes / total_capacity_bytes`，阈值 70%/90% |
| GET 缓存命中率 | Gauge | `successes / (successes + not_found)`，阈值 50%/80% |
| ExistKey 命中率 | Gauge | ExistKey 的命中率，阈值同上 |
| GET 错误率 | Gauge | `failures / requests`，阈值 0.1%/1% |
| ExistKey 错误率 | Gauge | ExistKey 的错误率，阈值同上 |
| 驱逐总次数 | Stat | 时间窗口内 `evict_operations_total` 增量 |
| 分配失败总次数 | Stat | 时间窗口内 `alloc_failures_total` 增量 |
| 缓存命中率 | Timeseries | GET / ExistKey 命中率随时间变化趋势 |
| 主要操作 QPS | Timeseries | GET、ExistKey、UpdateState、Alloc 及对应 Batch 操作的每秒请求速率（堆叠面积图） |
| 已存储 Key 数量趋势 | Timeseries | `stored_keys` 变化趋势 |
| 异常事件速率 | Timeseries | 驱逐、分配失败、GET/ExistKey/BatchExistKey 失败的速率趋势 |
| 各 Segment 使用率 | BarGauge | 各 rank Segment 的 DRAM 使用率，阈值 80%/90% |

### memcache_dashboard_math.json

| 面板 | 类型 | 说明 |
|------|------|------|
| Stored Keys | Stat | 当前已存储的 Key 总数 |
| Request Counts | Timeseries | Alloc、Get、Remove、UpdateState 请求计数 |
| Success Counts | Timeseries | Alloc、Get、Remove、UpdateState 成功计数 |
| Failure Counts | Timeseries | Alloc、Get、Remove、UpdateState 失败计数 |
| ExistKey Operations | Timeseries | ExistKey 的请求、成功、未找到计数 |
| Batch Operations | Timeseries | BatchAlloc、BatchGet、BatchRemove 请求计数 |
| Memory Allocation | Timeseries | 各介质（DRAM/HBM）已分配字节数 |
| Memory Capacity | Timeseries | 各介质（DRAM/HBM）总容量 |
| Segment Allocation | Timeseries | 各 Segment 已分配字节数 |
| Segment Capacity | Timeseries | 各 Segment 容量 |
| Other Operations | Timeseries | Mount、Unmount、Evict 操作计数 |
| Query Operations | Timeseries | Query、GetAllKeys、RemoveAll 请求计数 |

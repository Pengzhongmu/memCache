# clusterResilienceExample

## 功能说明

这个样例用于验证多进程场景的 `Init`/`TearDown` 行为，测试动态集群加入、退出以及故障注入场景下的系统稳定性。

父进程按轮次执行，支持两种重启模式：
- **full 模式**：每轮启动 N 个子进程执行 `Init(deviceId)`，成功后等待指定时间，然后终止所有子进程并进入下一轮
- **reinit 模式**：一次性启动 N 个子进程，每轮在同一批进程中执行 `Init → sleep → TearDown` 循环，所有轮次完成后退出

程序结束时输出 Init/TearDown 耗时统计（avg/max/min/total）。

## 命令格式

```text
memcache_cluster_resilience_test <processCount> <deviceIdStart> <loopCount> <sleepSec> <restartMode> [tracePointConfigPath]
```

### 参数说明

| 参数 | 类型 | 说明 |
|------|------|------|
| `processCount` | 正整数 | 每轮启动的子进程数量 |
| `deviceIdStart` | 非负整数 | 设备 ID 起始值。第 i 个子进程使用 `deviceIdStart + i` |
| `loopCount` | 正整数 | 执行轮数 |
| `sleepSec` | 非负整数 | 每轮成功后的等待时间（秒） |
| `restartMode` | `full` 或 `reinit` | 子进程重启策略 |
| `tracePointConfigPath` | 可选 | 新 TracePoint 配置文件路径。若传入，则每轮只有第 0 个子进程会在 `Init(deviceId)` 前复制该配置到 `/tmp/mf_failpoints_<pid>.conf` |

### 参数校验

- 参数数量必须为 5 个或 6 个
- `processCount` 必须为正整数
- `deviceIdStart` 必须为非负整数
- `loopCount` 必须为正整数
- `sleepSec` 必须为非负整数
- `restartMode` 必须为 `full` 或 `reinit`
- `tracePointConfigPath` 若传入，必须是可读取的文件
- 参数缺失或非法时打印用法并返回非 0

### deviceId 分配规则

每轮中第 i 个子进程（i 从 0 开始）使用 `deviceIdStart + i` 作为 deviceId。每一轮都从同一个 deviceIdStart 重新开始，不跨轮递增。

## 两种模式详解

### full 模式（kill 后重新 fork）

每轮流程：
1. fork N 个子进程
2. 每个子进程执行 `Init(deviceId)` 并通过 pipe 报告结果
3. 父进程收集所有结果
4. 如果该轮全部成功，等待 `sleepSec` 秒
5. 向所有子进程发送 SIGTERM，等待 1 秒后对未退出进程补发 SIGKILL
6. 回收所有子进程，进入下一轮

子进程特点：
- 不执行 TearDown，由父进程通过信号终止
- 如果失败或超时，立即进入清理流程，不等待 `sleepSec`

### reinit 模式（子进程内 TearDown → Init 循环）

整体流程：
1. 一次性 fork N 个子进程
2. 每轮：
   - 父进程发送 INIT 命令给所有子进程
   - 子进程执行 `Init(deviceId)` 并报告结果
   - 如果全部成功，等待 `sleepSec` 秒
   - 父进程发送 TEARDOWN 命令给所有子进程
   - 子进程执行 `TearDown()` 并报告结果
   - 如果 INIT 阶段有任意子进程失败、超时或 pipe 异常，父进程立即终止整批子进程并重新 fork，再进入下一轮
   - 如果 TEARDOWN 阶段超时，父进程也会终止整批子进程并重新 fork，再进入下一轮
3. 所有轮次完成后，父进程发送 EXIT 命令，子进程退出

子进程特点：
- 成功轮次复用同一批进程
- 进入下一轮前如果上一轮失败，会销毁并重建整批进程
- 每轮在进程内执行 Init/TearDown 循环
- 适合测试 Init/TearDown 的重复调用稳定性

## 耗时统计

程序结束时输出统计信息：

```
========== Timing Statistics ==========
Init: count=10, avg=150.5ms, min=120.3ms, max=200.1ms, total=1505.0ms
TearDown: count=10, avg=50.2ms, min=40.1ms, max=80.5ms, total=502.0ms
========================================
```

- **Init 耗时**：两种模式都统计
- **TearDown 耗时**：仅 reinit 模式统计（full 模式子进程被 kill，不执行 TearDown）
- **数据来源**：父进程外部时间戳估算，包含 fork/pipe 通信开销

## 退出码规则

| 情况 | 退出码 |
|------|--------|
| 所有轮次全部成功 | 0 |
| 任意一轮出现失败 | 1 |
| 参数缺失或非法 | 1 |
| 配置校验失败 | 1 |

## 运行前提

1. 必须设置环境变量 `MMC_LOCAL_CONFIG_PATH`
2. `mmc_meta_service` 必须先启动，并监听 `127.0.0.1:5000`、`127.0.0.1:6000`、`127.0.0.1:8000`
3. `MMC_LOCAL_CONFIG_PATH` 指向的本地配置文件应与当前测试协议匹配

## 使用示例

```bash
# 启动 Meta Service (先手动终止旧进程)
MMC_META_CONFIG_PATH=/tmp/config/mmc-meta.conf build/src/memcache/csrc/daemon/mmc_meta_service &
sleep 2

# full 模式：4 个子进程，deviceId 从 0 开始，执行 3 轮，每轮成功后等待 10 秒
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/clusterResilienceExample/memcache_cluster_resilience_test 4 0 3 10 full

# reinit 模式：4 个子进程，deviceId 从 0 开始，执行 5 轮 Init/TearDown 循环，每轮成功后等待 5 秒
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/clusterResilienceExample/memcache_cluster_resilience_test 4 0 5 5 reinit

# 快速测试：1 个子进程，1 轮，0 秒等待
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/clusterResilienceExample/memcache_cluster_resilience_test 1 0 1 0 full
```

## 关于环境变量

| 环境变量 | 说明 |
|----------|------|
| `HYBM_RDMA_SWAP_SPACE_SIZE=32768` | 缩小每个进程的 swap 缓冲区，避免多进程场景下耗尽 hugepage |
| `HCOM_MAX_SLICE_SIZE=32768` | 可用于约束当前协议路径下的 HCOM 收发切片大小 |
| `HCOM_RECV_DATA_SIZE=32768` | 可用于约束当前协议路径下的 HCOM 接收数据大小 |

## Example Failpoint

这个 example 现在只使用新的 TracePoint 故障注入方式，不再支持旧环境变量。

如果传入 `tracePointConfigPath`，程序会：
1. 父进程启动前先读取这份配置文件
2. 每个子进程在 `Init(deviceId)` 前，把同一份内容复制到自己的 `/tmp/mf_failpoints_<pid>.conf`
3. `smem_bm_init()` 前部会调用 `TracePointRegistrar::Register()`；内置故障点注册完成后，如果该 pid 文件已存在，会立刻 `Reload()` 并激活
4. 之后只要该 pid 文件内容或存在状态发生变化，memfabric 会在后续进入 TracePoint 路径时自动 reload

因此，这个参数是“整次运行统一生效”的配置入口，同一份故障注入规则会作用到每个子进程。

### 配置格式

`tracePointConfigPath` 指向的文件内容必须是新的 TracePoint 配置格式：

```text
<trace_point_name> <type> <time_alive> [user_param]
```

- `trace_point_name`：TracePoint 名称，例如 `MMAP`、`ALLOC_LOCAL_MEMORY`
- `type`：`callback` / `pause` / `reset` / `abort`
- `time_alive`：还能触发多少次
- `user_param`：可选，按底层 TracePoint 语义解释；例如 `pause` 常用毫秒值

### 使用注意

- 故障注入依赖 `MF_ENABLE_TRACEPOINT`；请使用支持 TracePoint 的 debug/asan 构建做验证
- 第一轮激活依赖 `smem_bm_init()` 前部的 `TracePointRegistrar::Register()`；pid 配置文件必须在 `Init(deviceId)` 前准备好
- “第一个子进程”按子进程索引定义，即每轮的第 0 个子进程（对应 `deviceIdStart + 0`），不是按 PID 排序
- `full` 模式下每轮都会重新 fork 子进程，所以每轮都只有新的第 0 个子进程会在本轮 `Init` 前复制配置
- `reinit` 模式下每次 `Init(deviceId)` 前都会重新覆盖同一个 `/tmp/mf_failpoints_<pid>.conf`，但仍然只有第 0 个子进程会复制配置，其他子进程不会注入
- 当前实现已经不再使用 `SIGUSR1`；首次激活和后续更新都只依赖配置文件
- 运行日志会打印子进程 PID 和复制后的 `/tmp/mf_failpoints_<pid>.conf` 路径，便于排查
- 这个命令行参数默认只会让每轮的第 0 个子进程使用配置；其他子进程会显式不注入故障

### 配置文件示例

```bash
cat > /tmp/mmc_failpoints.conf <<'EOF'
MMAP callback 100
# ALLOC_LOCAL_MEMORY callback 100
EOF
```

### Fail `hybm_mmap`

```bash
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/clusterResilienceExample/memcache_cluster_resilience_test 4 0 3 10 full /tmp/mmc_failpoints.conf
```

### Pause `AllocLocalMemory`

```bash
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/clusterResilienceExample/memcache_cluster_resilience_test 4 0 3 10 full /tmp/mmc_failpoints.conf
```

### Abort `MMAP`

```bash
cat > /tmp/mmc_abort.conf <<'EOF'
MMAP abort 1
EOF
```

```bash
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/clusterResilienceExample/memcache_cluster_resilience_test 1 0 1 0 full /tmp/mmc_abort.conf
```

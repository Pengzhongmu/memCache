# multiProcessHostTcpExample

## 功能说明

这个样例用于验证 `HOST_TCP` 协议下多进程场景的 `Init`/`TearDown` 行为，测试动态集群加入退出的系统稳定性。

父进程按轮次执行，支持两种重启模式：
- **full 模式**：每轮启动 N 个子进程执行 `Init(deviceId)`，成功后等待指定时间，然后终止所有子进程并进入下一轮
- **reinit 模式**：一次性启动 N 个子进程，每轮在同一批进程中执行 `Init → sleep → TearDown` 循环，所有轮次完成后退出

程序结束时输出 Init/TearDown 耗时统计（avg/max/min/total）。

## 命令格式

```
memcache_host_tcp_multi_process_test <processCount> <deviceIdStart> <loopCount> <sleepSec> <restartMode>
```

### 参数说明

| 参数 | 类型 | 说明 |
|------|------|------|
| `processCount` | 正整数 | 每轮启动的子进程数量 |
| `deviceIdStart` | 非负整数 | 设备 ID 起始值。第 i 个子进程使用 `deviceIdStart + i` |
| `loopCount` | 正整数 | 执行轮数 |
| `sleepSec` | 非负整数 | 每轮成功后的等待时间（秒） |
| `restartMode` | `full` 或 `reinit` | 子进程重启策略 |

### 参数校验

- 参数数量必须为 5 个
- `processCount` 必须为正整数
- `deviceIdStart` 必须为非负整数
- `loopCount` 必须为正整数
- `sleepSec` 必须为非负整数
- `restartMode` 必须为 `full` 或 `reinit`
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
2. 配置文件中 `ock.mmc.local_service.protocol` 必须为 `host_tcp`
3. `mmc_meta_service` 必须先启动，并监听 `127.0.0.1:5000`、`127.0.0.1:6000`、`127.0.0.1:8000`

## 使用示例

```bash
# 启动 Meta Service (先手动终止旧进程)
MMC_META_CONFIG_PATH=/tmp/config/mmc-meta.conf build/src/memcache/csrc/daemon/mmc_meta_service &
sleep 2

# full 模式：4 个子进程，deviceId 从 0 开始，执行 3 轮，每轮成功后等待 10 秒
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test 4 0 3 10 full

# reinit 模式：4 个子进程，deviceId 从 0 开始，执行 5 轮 Init/TearDown 循环，每轮成功后等待 5 秒
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test 4 0 5 5 reinit

# 快速测试：1 个子进程，1 轮，0 秒等待
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test 1 0 1 0 full
```

## 关于环境变量

| 环境变量 | 说明 |
|----------|------|
| `HYBM_RDMA_SWAP_SPACE_SIZE=32768` | 缩小每个进程的 swap 缓冲区，避免多进程场景下耗尽 hugepage |
| `HCOM_MAX_SLICE_SIZE=32768` | 约束 host_tcp 路径下的 HCOM 收发切片大小 |
| `HCOM_RECV_DATA_SIZE=32768` | 约束 host_tcp 路径下的 HCOM 接收数据大小 |

## Example Failpoint

这个 example 支持运行时 failpoint，只对指定 `deviceId` 的子进程生效。

failpoint 通过环境变量 `MMC_FAIL_POINT` 设置，格式为 `NAME@DEVICE_ID=action(params)`：
- `NAME`：failpoint 名称（如 `MMAP`、`ALLOC_LOCAL_MEMORY`）
- `DEVICE_ID`：设备 ID 或 `*` 表示所有设备
- `action`：`fail(count=N)` 表示前 N 次调用失败，`sleep(ms=M,count=N)` 表示前 N 次调用睡眠 M 毫秒

**示例格式**：`MMAP@3=fail(count=2);ALLOC_LOCAL_MEMORY@*=sleep(ms=50,count=3);`

### Fail `hybm_mmap`

```bash
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  MMC_FAIL_POINT='MMAP@3=fail(count=2)' \
  build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test 4 0 3 10 full
```

### Fail `AllocLocalMemory`

```bash
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  MMC_FAIL_POINT='ALLOC_LOCAL_MEMORY@3=fail(count=2)' \
  build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test 4 0 3 10 full
```

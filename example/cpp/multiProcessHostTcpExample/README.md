# multiProcessHostTcpExample

## 功能说明

这个样例用于验证 `HOST_TCP` 协议下多进程场景的 `Init` 行为。

父进程按轮次执行：每轮启动 N 个子进程，每个子进程只执行 `Init(deviceId)`，然后通过 pipe 向父进程报告结果。父进程收集所有子进程的初始化结果后，如果该轮全部成功则额外保持 10 秒，再终止所有子进程并进入下一轮。

如果任一子进程失败或超时，立即进入清理流程，不等待这 10 秒,向所有子进程发送 SIGTERM，等待 1 秒后对未退出进程补发 SIGKILL

## 命令格式

```
memcache_host_tcp_multi_process_test <processCount> <deviceIdStart> <loopCount>
```

### 参数说明

| 参数 | 类型 | 说明 |
|------|------|------|
| `processCount` | 正整数 | 每轮启动的子进程数量 |
| `deviceIdStart` | 非负整数 | 设备 ID 起始值。第 i 个子进程使用 `deviceIdStart + i` |
| `loopCount` | 正整数 | 执行轮数 |

### 参数校验

- 参数数量必须为 3 个
- `processCount` 必须为正整数
- `deviceIdStart` 必须为非负整数
- `loopCount` 必须为正整数
- 参数缺失或非法时打印用法并返回非 0

### deviceId 分配规则

每轮中第 i 个子进程（i 从 0 开始）使用 `deviceIdStart + i` 作为 deviceId。每一轮都从同一个 deviceIdStart 重新开始，不跨轮递增。

## 执行流程

### 父进程

1. 解析并校验命令行参数
2. 校验 `MMC_LOCAL_CONFIG_PATH` 配置文件中的 `host_tcp` 协议
3. 对于每一轮：
   - 创建 N 个 pipe
   - fork N 个子进程
   - 使用 poll 等待所有子进程回报结果（超时 60 秒）
   - 收集结果，记录成功/失败
   - 如果该轮全部成功，额外等待 10 秒
   - 如果任一子进程失败或超时，立即进入清理流程，不等待这 10 秒
   - 向所有子进程发送 SIGTERM，等待 1 秒后对未退出进程补发 SIGKILL
   - 回收所有子进程
4. 打印汇总日志
5. 如果有任一轮失败，返回非 0；否则返回 0

### 子进程

1. 创建 ObjectStore
2. 调用 `Init(deviceId)`
3. 通过 pipe 向父进程报告结果
4. 如果失败，立即退出（exit 非 0）
5. 如果成功，最多额外保持存活 120 秒；父进程在该轮全部成功时通常会先等待 10 秒后终止子进程

**注意**：子进程不主动调用 TearDown，优先由父进程通过 SIGTERM/SIGKILL 进行进程级回收。只有该轮全部成功时父进程才会额外等待 10 秒；一旦有任一子进程失败，父进程会立即杀掉全部子进程并结束该轮。若父进程异常退出，子进程最多再存活 120 秒后会自行退出。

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

# 运行样例：4 个子进程，deviceId 从 0 开始，执行 2 轮
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test 4 0 2

# 运行样例：1 个子进程，deviceId 从 0 开始，执行 1 轮
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test 1 0 1
```

## 关于环境变量

| 环境变量 | 说明 |
|----------|------|
| `HYBM_RDMA_SWAP_SPACE_SIZE=32768` | 缩小每个进程的 swap 缓冲区，避免多进程场景下耗尽 hugepage |
| `HCOM_MAX_SLICE_SIZE=32768` | 约束 host_tcp 路径下的 HCOM 收发切片大小 |
| `HCOM_RECV_DATA_SIZE=32768` | 约束 host_tcp 路径下的 HCOM 接收数据大小 |

## Example Failpoint

这个 example 支持两个运行时 failpoint，只对指定 `deviceId` 的子进程生效：

| 环境变量 | 说明 |
|----------|------|
| `MMC_EXAMPLE_FAIL_POINT` | `alloc_local_memory` 或 `mmap` |
| `MMC_EXAMPLE_FAIL_DEVICE_ID` | 需要注入失败的子进程 `deviceId` |
| `MMC_EXAMPLE_FAIL_ONCE` | 设为 `1` 时，每个子进程只触发一次；未设置或设为 `0` 时始终触发 |

### Fail `AllocLocalMemory`

```bash
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  MMC_EXAMPLE_FAIL_POINT=alloc_local_memory \
  MMC_EXAMPLE_FAIL_DEVICE_ID=1 \
  MMC_EXAMPLE_FAIL_ONCE=1 \
  build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test 4 0 1
```

### Fail `hybm_mmap`

```bash
HCOM_MAX_SLICE_SIZE=32768 HCOM_RECV_DATA_SIZE=32768 HYBM_RDMA_SWAP_SPACE_SIZE=32768 \
  MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  MMC_EXAMPLE_FAIL_POINT=mmap \
  MMC_EXAMPLE_FAIL_DEVICE_ID=1 \
  MMC_EXAMPLE_FAIL_ONCE=1 \
  build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test 4 0 1
```

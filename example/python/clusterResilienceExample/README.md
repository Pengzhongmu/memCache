# clusterResilienceExample

## 功能说明

这个目录提供 Python 版集群韧性样例，用于验证多进程场景下 `DistributedObjectStore.init()` 的稳定性，以及动态集群加入、退出和故障注入场景下的行为。

当前样例不再只验证 `init()` 是否成功，还会校验基础读写能力：

- 每个子进程在 `init(deviceId)` 成功后立即执行一次 `remove(ignore error) -> put -> get`
- 后续在存活窗口内每隔 `5` 秒继续执行一次 `remove(ignore error) -> put -> get`
- 每次 `put` 使用包含子进程 `pid` 和 `deviceId` 的 key
- 任一子进程任一次 `init`、首次 `put/get`、周期性 `put/get` 或 `TearDown` 失败，都会导致当前 round 失败

当前推荐入口以脚本为准：

- 脚本：`example/python/clusterResilienceExample/run_python_clusterResilienceExample.sh`
- Python 主程序：`example/python/clusterResilienceExample/clusterResilienceExample.py`

脚本会自动完成以下准备工作：

- 在 `cmake-build-debug` 下执行增量构建
- 为 Python 扩展和依赖动态库创建软链接
- 从 `config/mmc-local.conf` 复制本地配置到 `/tmp/config/mmc-local.conf`
- 将本地配置中的协议从 `host_rdma` 改为 `host_tcp`
- 将 `ock.mmc.local_service.dram.size` 从 `1GB` 改为 `32MB`
- 设置 `PYTHONPATH`、`LD_LIBRARY_PATH`、`MMC_LOCAL_CONFIG_PATH`
- 默认生成 `/tmp/mmc_failpoints.conf` 并作为 TracePoint 配置传给样例

## 运行前提

### 1. 准备构建目录

脚本默认使用固定构建目录：

```bash
/root/memcache/cmake-build-debug
```

首次使用前需要先完成 CMake 配置。例如在无加速卡环境下可使用：

```bash
cd /root/memcache
cmake -S . -B cmake-build-debug -G Ninja -DXPU_TYPE=NONE -DCMAKE_BUILD_TYPE=Debug -DBUILD_PYTHON_EXAMPLE=ON
```

如果你的本地构建目录不是 `cmake-build-debug`，请先调整脚本里的 `BUILD_DIR`，否则脚本会直接报错退出。

### 2. 启动 Meta Service

该脚本不会自动启动 `mmc_meta_service`，需要提前在另一个终端手动启动：

```bash
mkdir -p /tmp/config
cp config/mmc-meta.conf /tmp/config/mmc-meta.conf

pkill -9 -x mmc_meta_service 2>/dev/null || true
MMC_META_CONFIG_PATH=/tmp/config/mmc-meta.conf build/src/memcache/csrc/daemon/mmc_meta_service &
```

可选检查：

```bash
ss -ltnp | grep -E '127.0.0.1:(5000|6000|8000)'
```

### 3. Python 运行环境

脚本内部会设置以下环境变量：

- `PYTHONPATH=/root/memcache/src/memcache/python:/root/memcache/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid`
- `LD_LIBRARY_PATH=/root/memcache/cmake-build-debug/...`
- `MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf`
- `HCOM_MAX_SLICE_SIZE=32768`
- `HCOM_RECV_DATA_SIZE=32768`
- `HYBM_RDMA_SWAP_SPACE_SIZE=32768`

默认还会执行一次 import 检查：

```bash
python3 -c "from memcache_hybrid import DistributedObjectStore; print('import ok')"
```

如果只想跳过 import 检查，可以在执行前设置：

```bash
IMPORT_CHECK=0
```

## 命令格式

### 推荐入口

```bash
cd /root/memcache
bash example/python/clusterResilienceExample/run_python_clusterResilienceExample.sh \
  [processCount] [deviceIdStart] [loopCount] [sleepSec] [restartMode]
```

### 脚本参数

| 参数 | 说明 | 默认值 |
|------|------|--------|
| `processCount` | 每轮子进程数量，正整数 | `4` |
| `deviceIdStart` | 起始 device ID，非负整数 | `0` |
| `loopCount` | 执行轮数，正整数 | `3` |
| `sleepSec` | 每轮成功后的等待秒数，非负整数 | `2` |
| `restartMode` | 重启模式，取值 `full` 或 `reinit` | `full` |

同样也可以通过环境变量覆盖默认值：

```bash
PROCESS_COUNT=2 LOOP_COUNT=5 RESTART_MODE=reinit \
bash example/python/clusterResilienceExample/run_python_clusterResilienceExample.sh
```

### Python 主程序命令格式

脚本最终调用的是：

```text
python3 example/python/clusterResilienceExample/clusterResilienceExample.py \
  <processCount> <deviceIdStart> <loopCount> <sleepSec> <restartMode> [tracePointConfigPath]
```

其中：

- 前 5 个位置参数和脚本参数含义一致
- 第 6 个参数 `tracePointConfigPath` 可选，指向 TracePoint 配置文件
- 脚本默认会把 `/tmp/mmc_failpoints.conf` 作为第 6 个参数传入

## 使用示例

```bash
cd /root/memcache

# full mode
bash example/python/clusterResilienceExample/run_python_clusterResilienceExample.sh 4 0 3 10 full

# reinit mode
bash example/python/clusterResilienceExample/run_python_clusterResilienceExample.sh 4 0 5 5 reinit

# use defaults
bash example/python/clusterResilienceExample/run_python_clusterResilienceExample.sh

# override defaults by env
PROCESS_COUNT=2 LOOP_COUNT=5 RESTART_MODE=reinit \
bash example/python/clusterResilienceExample/run_python_clusterResilienceExample.sh
```

## 两种模式说明

### full 模式

- 每轮 fork 一批新子进程
- 每个子进程执行一次 `init(deviceId)`
- `init` 成功后立即执行一次 `remove(ignore error) -> put -> get`
- 在本轮等待 `sleepSec` 秒期间，每隔 `5` 秒继续执行一次 `remove(ignore error) -> put -> get`
- 父进程随后终止所有子进程，再进入下一轮
- 该模式不会执行 `TearDown`

### reinit 模式

- 先创建一批子进程并长期保活
- 每轮对同一批子进程执行 `Init -> immediate remove/put/get -> periodic remove/put/get during sleep -> TearDown`
- 如果某轮失败，父进程会销毁并重建整批子进程
- 该模式会统计 `Init` 和 `TearDown` 两类耗时

## example 执行流程

### full 模式流程

1. 父进程 fork `processCount` 个子进程。
2. 每个子进程创建 `DistributedObjectStore` 并执行 `init(deviceId)`。
3. `init` 成功后，子进程立即执行一次首次 `remove(ignore error) -> put -> get` 校验。
4. 首次校验成功后，子进程继续驻留；驻留期间每隔 `5` 秒执行一次周期性 `remove(ignore error) -> put -> get`。
5. 父进程等待 `sleepSec` 秒；若期间发现任一子进程提前退出或探活失败，则当前 round 失败。
6. 父进程终止全部子进程，结束本轮并进入下一轮。

### reinit 模式流程

1. 父进程先创建一批长期保活的子进程。
2. 每轮开始时，父进程向所有子进程发送 `CMD_INIT`。
3. 子进程 `init` 成功后，立即执行一次首次 `remove(ignore error) -> put -> get`，成功后再向父进程回报本轮 `Init` 阶段成功。
4. 父进程在 `sleepSec` 窗口内每隔 `5` 秒向所有子进程发送一次 `CMD_PROBE`，驱动周期性 `remove(ignore error) -> put -> get`。
5. 如果窗口内所有周期性探活都成功，父进程再发送 `CMD_TEARDOWN`。
6. 若任一阶段失败，父进程销毁并重建整批子进程，再进入下一轮。

## 成功判定

- `full` 模式：所有子进程都必须成功完成 `Init + initial put/get`，并在 `sleepSec` 窗口内不出现周期性 `put/get` 失败或提前退出。
- `reinit` 模式：所有子进程都必须成功完成 `Init + initial put/get + periodic put/get + TearDown`。
- 样例最终以 Python 程序自己的 `Summary:` 和退出码为准。

## deviceId 规则

第 `i` 个子进程使用 `deviceIdStart + i` 作为 device ID。每一轮都会从同一个 `deviceIdStart` 重新开始，不跨轮递增。

## TracePoint 故障注入

脚本启动时会先生成默认配置文件：

```text
/tmp/mmc_failpoints.conf
```

默认内容为：

```text
MMAP callback 100
# ALLOC_LOCAL_MEMORY callback 100
```

随后脚本会把该文件路径作为可选第 6 个参数传给 Python 主程序。Python 主程序的行为是：

- 启动前读取整份 TracePoint 配置内容
- 仅对每轮的第 0 个子进程启用故障注入
- 在子进程 `Init` 前把配置复制到 `/tmp/mf_failpoints_<pid>.conf`
- 其他子进程会删除自己的 pid 配置，不启用故障注入

配置格式如下：

```text
<trace_point_name> <type> <time_alive> [user_param]
```

示例：

```text
MMAP callback 100
MMAP abort 1
ALLOC_LOCAL_MEMORY pause 1 5000
```

## 注意事项

- 该 README 以当前脚本 `example/python/clusterResilienceExample/run_python_clusterResilienceExample.sh` 为准
- 脚本当前写死了 `ROOT_DIR=/root/memcache`
- 脚本当前写死了 `BUILD_DIR=/root/memcache/cmake-build-debug`
- 脚本要求仓库内已有可执行的 `python3`
- `MMC_LOCAL_CONFIG_PATH` 由脚本设置为 `/tmp/config/mmc-local.conf`
- `XPU_TYPE=NONE` 环境下应使用 `host_tcp`，脚本已经自动修改配置
- 脚本不会自动启动 Meta Service，必须先手动启动
- 样例日志中的成功与失败以 Python 程序自身输出和退出码为准
- 成功日志会包含 `Init success`、`Initial put/get success`，以及在窗口足够长时的 `Periodic put/get success`

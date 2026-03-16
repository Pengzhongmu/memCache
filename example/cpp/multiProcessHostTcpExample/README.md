# multiProcessHostTcpExample

## 功能说明

这个样例只验证 `HOST_TCP` 协议下的多进程基本流程，支持通过参数 N 指定子进程数量（默认 N=4），使用 `Init(0)`，并且默认顺序执行 2 个大测试函数：

1. 并行 `init` 测试
2. 串行 `init/uninit` 测试

每个大测试函数都会完整循环 3 轮。任意一个子进程在任意阶段失败，程序都会直接返回非 0。

## 测试流程

### 测试 1：并行 init

每一轮都按下面顺序执行：

1. 父进程一次性拉起 N 个子进程。
2. N 个子进程并行执行 `init`。
3. 只有 N 个子进程全部 `init` 成功后，才进入下一阶段。
4. N 个子进程并行执行 `put`。
5. 只有 N 个子进程全部 `put` 成功后，才进入下一阶段。
6. N 个子进程并行执行 `get`，并逐个校验读回数据与写入数据一致。
7. 只有 N 个子进程全部 `get` 成功后，才进入下一阶段。
8. N 个子进程并行执行 `uninit`。
9. 当前轮全部成功后，进入下一轮；总共执行 3 轮。

### 测试 2：串行 init + 串行 uninit

每一轮都按下面顺序执行：

1. 父进程先启动第 1 个子进程。
2. 第 1 个子进程 `init` 成功后，父进程才启动第 2 个子进程。
3. 按同样方式串行拉起到第 N 个子进程，直到 N 个子进程全部 `init` 成功。
4. 然后按子进程序号顺序，串行执行每个子进程的 `put` 和 `get`。
5. 所有子进程都完成 `put/get` 后，再按子进程序号顺序串行执行 `uninit`。
6. 当前轮全部成功后，进入下一轮；总共执行 3 轮。

## 成功判定

- 程序退出码为 `0`
- 日志中两个大测试都出现每轮成功信息
- 日志中没有 `failed`、`GetInto data mismatch`、`Init failed` 等错误

## 使用方法

运行前需要保证：

- 如果设置了 `MMC_LOCAL_CONFIG_PATH`，其配置文件中的 `ock.mmc.local_service.protocol` 必须为 `host_tcp`
- `mmc_meta_service` 已经先启动

执行命令（N 为可选参数，指定子进程数量，默认为 4）：

```bash
# 使用默认 N=4
HYBM_RDMA_SWAP_SPACE_SIZE=32768 MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test

# 指定 N=4
HYBM_RDMA_SWAP_SPACE_SIZE=32768 MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf \
  build/example/cpp/multiProcessHostTcpExample/memcache_host_tcp_multi_process_test 4
```

如果你是按仓库根目录的标准流程构建，二进制默认就在上面的路径。

### 关于 `HYBM_RDMA_SWAP_SPACE_SIZE`

多进程场景下，每个子进程各自独立申请 RDMA swap 缓冲区（默认 4GB），加上 DRAM 分配，N 个进程同时运行会迅速耗尽系统的 hugepage 池（通常只有 8GB）。  
`HYBM_RDMA_SWAP_SPACE_SIZE=32768` 将每个进程的 swap 缓冲区缩小至 128MB，保证 N=8 时总 hugepage 占用远低于系统上限。该值也适用于 `/tmp/config/mmc-local.conf` 中 `ock.mmc.local_service.dram.size` 设为 `32MB` 或 `128MB` 的场景。

## 说明

- 这个样例不支持交互输入，也不切换协议。
- key 会自动带上测试编号、轮次编号、子进程序号，避免 3 轮测试之间互相覆盖。
- 如果设置了 `MMC_LOCAL_CONFIG_PATH`，程序会解析 `ock.mmc.local_service.protocol` 配置项，要求其值为 `host_tcp`，否则直接失败退出。
- 如果没有设置 `MMC_LOCAL_CONFIG_PATH`，程序会跳过配置文件校验，并假定当前环境已经按 `host_tcp` 配置。

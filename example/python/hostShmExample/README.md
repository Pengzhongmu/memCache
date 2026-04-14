# hostShmExample

## 场景说明

在单机环境中，如果没有 RDMA 或其他基于网络的传输协议，`host_shm` 可以提供一种基于共享内存的进程间通信方式。这个示例演示了如何使用 `DistributedObjectStore` 的 `host_shm` 协议，在同一台机器上的多个进程之间通信，而不依赖专用硬件。

`hostShmExample` 用于验证 `DistributedObjectStore` 在 `host_shm` 协议下的可用性。

## 默认模式

```bash
cd /root/memcache && bash example/python/hostShmExample/run_python_hostShmExample.sh
```

默认模式会：

- 构建 Python 示例
- 配置 `host_shm`
- 将 DRAM 大小设置为 `16MB`
- 启动进程 `0` 和 `1`
- 在两个进程中执行 PUT/GET 校验
- 成功后退出；如果任一进程失败则返回失败

## 交互模式

启动脚本默认是非交互的。如果需要交互式会话，请在启动器完成构建和运行环境准备后，传入 `--interactive`：

```bash
cd /root/memcache && bash example/python/hostShmExample/run_python_hostShmExample.sh --interactive
```

如果运行环境已经准备好，也可以直接手动启动 Python 脚本：

```bash
cd /root/memcache && python3 example/python/hostShmExample/hostShmExample.py --interactive
```

可用命令：

```text
list
start <id>
start <start> <end>
kill <start> <end>
restart <start> <end>
quit
```

交互模式会保持原有行为：在执行 `start` 之前，不会启动任何子进程。

## 子进程行为

每个子进程会：

1. 初始化 `DistributedObjectStore`
2. 使用 `put` 写入测试数据
3. 使用 `get` 读取同一个键
4. 校验数据是否正确
5. 在交互模式下等待清理；在默认模式下，等待父进程完成校验并开始清理

## 说明

- 有效进程 ID：`0-127`
- `host_shm` 不需要 RDMA 硬件

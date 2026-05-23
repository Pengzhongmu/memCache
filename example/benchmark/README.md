# benchmark
提供python benchmark，以方便测试memcache内存池put/get性能       
主要涉及如下步骤

## 依赖说明

- Python 3.8+
- `torch`、`torch_npu`（用于 NPU tensor 操作）
- `mooncake`（可选，仅 `-e mooncake` 后端时需要）
- 已安装 memcache_hybrid 和 memfabric_hybrid 的 run 包，并已 `source set_env.sh`

## 一、启动元数据服务

> **注意**：环境变量 `MMC_META_CONFIG_PATH` 在脚本 `bench_start_meta.sh` 中已被注释（第5行），使用前请取消注释或通过 `export` 手动设置。

```shell
export MMC_META_CONFIG_PATH=${your config path}/mmc-meta.conf;
bash bench_start_meta.sh
```

## 二、写数据测试

> **注意**：环境变量 `MMC_LOCAL_CONFIG_PATH` 和 `ASCEND_RT_VISIBLE_DEVICES` 在 `bench_start.sh` 中已被注释，使用前请取消注释或通过 `export` 手动设置。

```shell
export MMC_LOCAL_CONFIG_PATH=${your config path}/mmc-local.conf;
bash bench_start.sh -t write -p 1 -b 16 -s 1048576 -n 100 -d 1 -e memcache -l npu
```

## 三、读数据测试

```shell
export MMC_LOCAL_CONFIG_PATH=${your config path}/mmc-local.conf;
bash bench_start.sh -t read -p 1 -b 16 -s 1048576 -n 100 -d 1 -e memcache -l npu
```

## 四、清理进程

测试结束后，请执行以下命令清理残留的 Python 进程：

```shell
bash bench_kill_all.sh
```

## 入参说明

| **参数**        | **可选项**               | **说明** |
|----------------|--------------------------|----------|
| -t             | [read, write]            | 控制测试是写入数据还是读取数据      |
| -p             | [1, 32]                  | process count, 运行的进程数量；可选项 `[1, 32]` 为示例范围，实际最大值受 NPU 硬件数量限制，请根据 `npu-smi info` 查询到的 NPU 个数调整 |
| -b             | [1, ]                    | batch size, 单次IO key的个数      |
| -s             | [1, ]                    | block size, 单次IO key对应的value的大小，单位byte      |
| -n             | [10, ]                   | call count, 循环测试次数，受限于内存池总容量，会生成 batch_size * process_count * call_count个key   |
| -d             | [1, 2]                   | 测试连续tensor（1）还是离散tensor（2），离散tensor默认为61*128KB + 61*16KB，连续tensor大小为block size   |
| -e             | [memcache, mooncake]     | 内存池后端，默认支持memcache，mooncake须安装相关软件     |
| -l             | [npu, cpu]               | 测试数据tensor位于NPU还是CPU      |


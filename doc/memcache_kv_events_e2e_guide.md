# KV Cache 事件 E2E 联调与调试指南

本文档基于 2026-06-02 在本机（WSL2）实际跑通的步骤与踩坑记录，供后续 Phase 3 联调、回归与问题定位使用。设计背景见 [memcache_kv_events.md](./memcache_kv_events.md)。

---

## 1. 测试分层概览

| 层级 | 命令/入口 | 依赖 MetaService | 当前状态 |
|------|-----------|------------------|----------|
| **L0 单元测试** | `bash script/run_ut.sh --fast "*KvEvent*"` | 否 | C++ UT 设计 16/16（需 `MMC_ENABLE_KV_EVENTS=ON` 完整构建） |
| **L1 脚本自检** | `python3 test/python/memcache/kv_events/kv_events_e2e.py selftest` | 否 | **PASS** |
| **L2 订阅联调** | `kv_events_e2e.py subscribe` + 运行中的 MetaService | 是 | **FAIL**（见 §5.1） |
| **L3 业务负载** | mock server / `DistributedObjectStore` put/remove | 是 + Python whl | **阻塞**（见 §5.2） |

推荐顺序：**L1 → L2 → L3**。L1 通过说明 Python 解码/校验逻辑正确；L2 验证真实 ZMQ 发布链路；L3 验证 stored/removed 业务埋点。

---

## 2. 环境与依赖

### 2.1 系统依赖

KV Events 的 C++ 依赖（msgpack-c、libzmq）为 `3rdparty/` 子模块，与 memfabric_hybrid、nlohmann 相同，在 clone 后执行：

```bash
git submodule update --init 3rdparty/
```

即可，**无需额外脚本**。

### 2.2 Python 依赖（E2E 脚本）

```bash
pip install --user --break-system-packages pyzmq msgpack

# L3 mock server 额外需要（CPU 版即可）
pip install --user --break-system-packages torch --index-url https://download.pytorch.org/whl/cpu
```

### 2.3 编译 MetaService（开启 KV Events）

```bash
cd ~/code/cursor_code/memcache
git submodule update --recursive --init   # 或至少 --init 3rdparty/

cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=RELEASE \
  -DMMC_ENABLE_KV_EVENTS=ON \
  -DBUILD_PYTHON=ON

cmake --build build -j$(nproc)
# 或使用打包脚本：bash script/build_and_pack_run.sh ...
```

**关键 CMake 开关**：`MMC_ENABLE_KV_EVENTS` 默认 OFF；必须为 ON 才会编译 `src/memcache/csrc/kv_event/` 并在 `MmcMetaService::Start` 中创建 publisher。

产物路径（二选一，以本机实际为准）：

- `build/src/memcache/csrc/daemon/mmc_meta_service`
- `output/memcache/bin/mmc_meta_service`

动态库：

- `build/src/memcache/csrc/libmf_memcache.so`
- `output/memcache/lib64/libmf_memcache.so`

### 2.4 运行时环境变量

```bash
# MetaService 配置（见 §3）
export MMC_META_CONFIG_PATH=/tmp/mmc-meta-kv-events.conf

# 动态库（memcache + memfabric_hybrid）
export LD_LIBRARY_PATH=\
$HOME/code/cursor_code/memcache/build/src/memcache/csrc:\
$HOME/code/cursor_code/memcache/3rdparty/memfabric_hybrid/output/smem/lib64:\
$HOME/code/cursor_code/memcache/3rdparty/memfabric_hybrid/output/hybm/lib64:\
$LD_LIBRARY_PATH

# 本机若开了 HTTP 代理（如 127.0.0.1:7890），必须绕过 loopback
export NO_PROXY=127.0.0.1,localhost
export no_proxy=127.0.0.1,localhost
```

---

## 3. MetaService 测试配置

写入 `/tmp/mmc-meta-kv-events.conf`：

```ini
ock.mmc.meta_service_url = tcp://127.0.0.1:5000
ock.mmc.meta_service.config_store_url = tcp://127.0.0.1:6000
ock.mmc.meta_service.metrics_url = http://127.0.0.1:8000
ock.mmc.log_level = info
ock.mmc.log_path = /tmp/memcache_hybrid
# 单节点联调务必关闭 HA，否则 cleared 仅在成为 leader 后发布
ock.mmc.meta.ha.enable = false
ock.mmc.kv_events.enable = true
ock.mmc.kv_events.endpoint = tcp://0.0.0.0:5557
ock.mmc.kv_events.backend_id = npu-0
ock.mmc.kv_events.model_name = llama-test
ock.mmc.kv_events.block_size = 64
ock.mmc.kv_events.tenant_id = default
```

| 配置项 | 联调默认值 | 说明 |
|--------|------------|------|
| `kv_events.endpoint` | `tcp://0.0.0.0:5557` | PUB bind；订阅端用 `tcp://127.0.0.1:5557` |
| `kv_events.backend_id` | `npu-0` | 必填，空则 publisher 不创建 |
| `meta.ha.enable` | `false` | HA 开启时启动期 `active=false`，cleared 延迟到 leader 选举后 |
| HTTP metrics | `127.0.0.1:8000` | `GET /kv_events/status`、`GET /metrics` |

---

## 4. 标准测试流程

### 4.1 L1：脚本自检（无需 MetaService）

```bash
cd ~/code/cursor_code/memcache
python3 test/python/memcache/kv_events/kv_events_e2e.py selftest
```

**期望输出**：`结果: PASS`、`自检断言: PASS`；应看到 stored/removed/cleared 计数与 1 次 dram→hbm 降级。

**2026-06-02 实测**：PASS（7 事件 / 4 批次）。

### 4.2 L2：订阅真实 MetaService

> **ZMQ PUB/SUB 慢加入**：必须先启动订阅端，再启动 MetaService，否则可能丢失启动时的 `cleared` 事件。

**终端 A — 订阅（先启动）**

```bash
python3 test/python/memcache/kv_events/kv_events_e2e.py subscribe \
  --endpoint tcp://127.0.0.1:5557 \
  --status-url http://127.0.0.1:8000/kv_events/status \
  --duration 60 \
  --settle 3.0 \
  --expect-events 1 \
  --verbose
```

**终端 B — MetaService（后启动）**

```bash
rm -f /tmp/mmc_meta_service.lock   # 避免单实例锁残留
./output/memcache/bin/mmc_meta_service
# 或 build/.../daemon/mmc_meta_service
```

**期望**

- 订阅端至少收到 1 条 `cleared`（冷启动拓扑重置）
- `/kv_events/status` 中 `published_events >= 1`
- 校验报告 `结果: PASS` 且 `--expect-events` 满足

**2026-06-02 实测**：订阅 0 事件；`published_batches=0`、`published_events=0`（见 §5.1）。

### 4.3 快速健康检查（MetaService 已运行）

```bash
# 状态 JSON（脚本内 fetch_status 已绕过代理）
curl -s --noproxy '*' http://127.0.0.1:8000/kv_events/status | python3 -m json.tool

# Prometheus 计数
curl -s --noproxy '*' http://127.0.0.1:8000/metrics | grep memcache_kv_events

# 端口
ss -ltnp | grep -E '5000|5557|8000'

# 日志
grep -i kv_events /tmp/memcache_hybrid/logs/mmc-meta.log | tail -20
```

### 4.4 L3：业务负载（stored / removed）

**前提**：L2 发布链路正常 + `memcache_hybrid` Python 包可 import。

1. 启动 MetaService（§4.2 终端 B）
2. 启动 mock local service / 客户端，对 MetaService 执行 **纯 u64 字符串** object_key 的 put/remove（如 `"1000"`、`"1001"`）
3. 订阅端应看到 `stored` / `removed`，且每 `(backend_id, medium)` 流 `event_id` 连续

> **object_key 约束**：当前 `ParseSeqHashFromObjectKey` 仅接受整串 u64（十进制或 `0x` 十六进制）。vLLM composite key 会被跳过并计入 `skipped_unparsed_keys`（遗留项，见设计文档第九节）。

**2026-06-02 实测**：L3 未跑通，`import memcache_hybrid` 失败（§5.2）。

### 4.5 优雅退出（cleared 二次验证）

```bash
kill -TERM <meta_pid>   # 不要用 kill -9，否则跳过 Stop() 尾批 drain
```

`MmcMetaService::Stop()` 会在销毁 publisher 前再发一次 `cleared`。退出后 `/kv_events/status` 不可达属正常。

---

## 5. 已知问题与阻塞项

### 5.1 【P0】启动后 `published_events=0`，收不到 `cleared`

**现象**

- 日志有：`kv_events publisher bound on tcp://0.0.0.0:5557`、`kv_events publisher created, enabled=1 ha=0`
- `GET /kv_events/status`：`enabled=true`，但 `published_batches/events=0`
- ZMQ 5557 已 LISTEN，订阅端 20–25s 内 0 事件
- fake transport 的 C++ UT 设计为通过；**仅真实 ZMQ + 运行中 MetaService 复现**

**已排除**

- HA leader 门控（`ha=0`，单节点应 `SetActive(true)`）
- 订阅慢加入（已先 subscribe 后启动 Meta）
- HTTP 代理导致 status 误读（已设 `NO_PROXY` + `curl --noproxy`）
- `MMC_ENABLE_KV_EVENTS` 未编译（库中含 `KvEventPublisher` 符号，日志有 bind）

**建议排查步骤（开发侧）**

1. 在 `KvEventPublisher::PublishCleared`、`PublishBatch`、`ZmqPubTransport::Send` 加临时 INFO 日志，确认：
   - `IsAcceptingEvents()` 是否为 true
   - 队列是否入队、worker 是否调用 `PublishBatch`
   - `SerializeEventBatch` 是否抛异常（worker 线程未捕获会导致 `std::terminate`）
   - `zmq_msg_send` 返回值与 `zmq_strerror`
2. GDB 断点（需 `-g` 构建）：
   ```bash
   gdb -p <meta_pid>
   break ock::mmc::kv_event::KvEventPublisher::PublishBatch
   break ock::mmc::kv_event::ZmqPubTransport::Send
   continue
   ```
3. 对比 **fake transport UT** 与 **ZMQ 环回 UT**（`test_kv_event_publisher`）在同一构建树是否均通过
4. 检查 ZMQ socket 是否跨线程使用（main 创建、worker 发送）——按 ØMQ 规范需保证线程归属或迁移

**Workaround（临时）**：在确认修复前，L2/L3 无法作为发布端验收依据；可继续用 L1 `selftest` 验证消费端逻辑。

### 5.2 【P1】`memcache_hybrid` import 失败（L3 阻塞）

```
ImportError: arg(): could not convert default argument into a Python object
```

**原因**：已安装的 `memcache-hybrid` 1.2.0 whl 与当前源码中 `mmc_meta_service_config_t` 新增 `kv_events_*` 字段的 pybind 定义不同步。

**修复方向**

```bash
# 从当前源码重建 whl（需 BUILD_PYTHON=ON、MMC_ENABLE_KV_EVENTS 与线上一致）
cd ~/code/cursor_code/memcache
cmake --build build --target memcache_hybrid  # 或完整 packaging 脚本
pip install --user --force-reinstall dist/memcache_hybrid-*.whl
python3 -c "from memcache_hybrid import DistributedObjectStore; print('ok')"
```

### 5.3 单实例锁

路径：`/tmp/mmc_meta_service.lock`。重复启动失败时需 `rm -f /tmp/mmc_meta_service.lock`（确认旧进程已退出）。

### 5.4 日志目录权限

推荐 `ock.mmc.log_path = /tmp/memcache_hybrid`。若指向无写权限路径，MetaService 仍可能启动，但审计/滚动日志异常。

`ptracer` 初始化失败（`/var/log/memfabric_hybrid` errno 13）可忽略，不影响 KV Events。

### 5.5 HTTP 代理

环境变量 `http_proxy=127.0.0.1:7890` 会导致访问 `127.0.0.1:8000` 走代理返回 502。E2E 脚本 `fetch_status()` 已用 `ProxyHandler({})`；手工 `curl` 请加 `--noproxy '*'`。

---

## 6. 校验不变量（E2E 脚本）

`kv_events_e2e.py` 校验内容与 RFC #1527 / Phase 3 目标对齐：

1. **ZMQ 帧 seq**：8 字节大端 u64，单调递增，从 1 起
2. **event_id**：每个 `(backend_id, medium)` 流内连续、无空洞、无重复、无回退
3. **降级搬迁**：同一 `seq_hash` 存在 `removed(mediumA)` + `stored(mediumB)`（顺序无关）
4. **HTTP 交叉核对**：订阅计数不应长期大于 `published_events`（否则发布端统计异常）

线格式：

```
ZMQ 三帧: [空 topic] [8B seq BE] [msgpack payload]
payload:  [batch_timestamp_ms(u64), [event_map, ...], dp_rank(u32)]
```

---

## 7. 故障排查 Checklist

| 症状 | 检查项 | 处理 |
|------|--------|------|
| `enabled=false` | 配置 / 编译 | 确认 `kv_events.enable=true` 且 `MMC_ENABLE_KV_EVENTS=ON` 重编 |
| `enabled=true` 但 0 事件 | §5.1 | 开发侧查 publisher worker / ZMQ Send |
| 收不到启动 cleared | 订阅顺序 | 先 subscribe 后启动 Meta；`--settle >= 2` |
| HA 下无事件 | leader 角色 | 查 `/leader`；仅 leader 发布，follower→leader 时补发 cleared |
| 有 stored 但 skipped 增加 | object_key 格式 | 改用纯 u64 key；composite key 为遗留项 |
| curl 502 / timeout | 代理 | `NO_PROXY` + `--noproxy '*'` |
| 启动失败 address in use | 旧进程 / 锁 | `pgrep -f mmc_meta_service`；删 lock；换端口 |
| Python L3 失败 | whl 版本 | 从源码重装 memcache_hybrid（§5.2） |

---

## 8. 相关文件

| 文件 | 用途 |
|------|------|
| [doc/memcache_kv_events.md](./memcache_kv_events.md) | 设计与 Phase 进度 |
| [test/python/memcache/kv_events/kv_events_e2e.py](../test/python/memcache/kv_events/kv_events_e2e.py) | E2E 订阅/自检脚本 |
| `src/memcache/csrc/kv_event/` | Publisher / ZMQ / Codec |
| `src/memcache/csrc/meta_service/mmc_meta_service.cpp` | Start/Stop cleared、HA 门控 |
| `test/ut/.../test_mmc_meta_manager_kv_events.cpp` | 埋点 UT（fake sink） |
| `test/ut/.../test_mmc_kv_event_publisher.cpp` | Publisher UT（fake transport） |

---

## 9. 2026-06-02 测试结论摘要

| 项目 | 结果 |
|------|------|
| `selftest` | **PASS** |
| `subscribe` + MetaService 启动 cleared | **FAIL**（0 事件，`published_events=0`） |
| `/kv_events/status` | `enabled=true`，计数全 0 |
| `memcache_hybrid` import | **FAIL**（pybind 默认参数错误） |
| C++ UT（历史记录） | KvEvent + 埋点 16/16（需完整 UT 构建） |

**下一步建议**

1. 修复 §5.1 发布链路（优先）
2. 重建 Python whl，完成 L3 stored/removed 联调
3. L2 通过后，将 `--expect-events` 提高并覆盖降级 / Remove / 驱逐场景
4. composite `object_key` 解析与 connector 对齐（设计文档遗留项）

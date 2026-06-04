# KV Cache 事件 E2E 联调与调试指南

本文档供 Phase 3 联调、回归与问题定位使用。设计背景与代码地图见 [memcache_kv_events.md](./memcache_kv_events.md)（**第十六节：实现速查**）。

---

## 1. 测试分层概览

| 层级 | 命令/入口 | 依赖 MetaService | 说明 |
|------|-----------|------------------|------|
| **L0 单元测试** | `bash script/run_ut.sh --fast "*KvEvent*"` | 否 | 需 `MMC_ENABLE_KV_EVENTS=ON` 构建 |
| **L0+ 埋点 UT** | `bash script/run_ut.sh --fast "*MetaManager*KvEvents*"` | 否 | fake `IKvEventSink`，无 ZMQ |
| **L1 脚本自检** | `python3 test/python/memcache/kv_events/kv_events_e2e.py selftest` | 否 | 校验解码/不变量逻辑 |
| **L2 订阅联调** | `kv_events_e2e.py subscribe` + MetaService | 是 | 真实 ZMQ + cleared/stats |
| **L3 业务负载** | client put/remove 或 mock server | 是 + Python whl | stored/removed 业务埋点 |

推荐顺序：**L0 → L1 → L2 → L3**。

---

## 2. 环境与依赖

### 2.1 Submodule

```bash
git submodule update --init 3rdparty/
```

### 2.2 Python（E2E / L3）

```bash
pip install --user --break-system-packages pyzmq msgpack
# L3 可选：torch CPU 版
pip install --user --break-system-packages torch --index-url https://download.pytorch.org/whl/cpu
```

### 2.3 编译（开启 KV Events）

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=RELEASE \
  -DMMC_ENABLE_KV_EVENTS=ON \
  -DBUILD_PYTHON=ON
cmake --build build -j$(nproc)
```

- **编译** `MMC_ENABLE_KV_EVENTS=ON`：编进 `kv_event/` 与 ZMQ/msgpack。
- **运行** `ock.mmc.kv_events.enable=true`：真正创建 publisher（见设计文档第二节）。

产物：`build/.../mmc_meta_service` 或 `output/memcache/bin/mmc_meta_service`；库 `libmf_memcache.so`。

### 2.4 运行时环境

```bash
export MMC_META_CONFIG_PATH=/tmp/mmc-meta-kv-events.conf
export LD_LIBRARY_PATH=<memcache_build_dir>:<hybrid_smem/hybm lib64>:$LD_LIBRARY_PATH
export NO_PROXY=127.0.0.1,localhost
export no_proxy=127.0.0.1,localhost
```

---

## 3. MetaService 测试配置

最小示例（`/tmp/mmc-meta-kv-events.conf`）：

```ini
ock.mmc.meta_service_url = tcp://127.0.0.1:5000
ock.mmc.meta_service.config_store_url = tcp://127.0.0.1:6000
ock.mmc.meta_service.metrics_url = http://127.0.0.1:8000
ock.mmc.log_level = info
ock.mmc.log_path = /tmp/memcache_hybrid
ock.mmc.meta.ha.enable = false
ock.mmc.kv_events.enable = true
ock.mmc.kv_events.endpoint = tcp://0.0.0.0:5557
# backend_id 可省略，启动时 auto-resolve（env / IP / hostname）
# ock.mmc.kv_events.backend_id = npu-0
ock.mmc.kv_events.model_name = llama-test
ock.mmc.kv_events.block_size = 64
```

| 配置项 | 联调建议 | 说明 |
|--------|----------|------|
| `kv_events.enable` | `true` | 运行开关 |
| `kv_events.endpoint` | `tcp://0.0.0.0:5557` | 订阅用 `tcp://127.0.0.1:5557` |
| `kv_events.backend_id` | 可选 | 空则 auto-resolve；全空且解析失败 → publisher `enabled=0` |
| `meta.ha.enable` | `false`（单节点） | HA 下启动期 `active=false`，cleared 在成为 leader 后补发 |
| HTTP | `:8000` | `GET /kv_events/status`、`GET /metrics` |

可选环境变量：`export MMC_KV_EVENTS_BACKEND_ID=my-node-1`

---

## 4. 标准测试流程

### 4.1 L1：selftest（无需 MetaService）

```bash
python3 test/python/memcache/kv_events/kv_events_e2e.py selftest
```

期望：`结果: PASS`；含 stored/removed/cleared 与 dram→hbm 降级样例。

### 4.2 L2：订阅真实 MetaService

**ZMQ PUB/SUB 慢加入**：先启动 subscribe，再启动 MetaService。

**终端 A**

```bash
python3 test/python/memcache/kv_events/kv_events_e2e.py subscribe \
  --endpoint tcp://127.0.0.1:5557 \
  --status-url http://127.0.0.1:8000/kv_events/status \
  --duration 60 --settle 3.0 --expect-events 1 --verbose
```

**终端 B**

```bash
rm -f /tmp/mmc_meta_service.lock
./output/memcache/bin/mmc_meta_service
```

**期望（单节点、非 HA）**

- 日志：`kv_events publisher bound on ...`、`publisher created, enabled=1 ha=0`
- 至少 1 条 `cleared`；`/kv_events/status` 中 `published_events >= 1`

### 4.3 快速健康检查

```bash
curl -s --noproxy '*' http://127.0.0.1:8000/kv_events/status | python3 -m json.tool
curl -s --noproxy '*' http://127.0.0.1:8000/metrics | grep memcache_kv_events
ss -ltnp | grep -E '5000|5557|8000'
grep -i kv_events /tmp/memcache_hybrid/logs/mmc-meta.log | tail -20
```

### 4.4 L3：业务 stored / removed

前提：L2 正常 + `memcache_hybrid` whl 与源码 pybind 一致。

1. 启动 MetaService + subscribe
2. 对 MetaService 执行 put/remove

**object_key 格式**（当前实现 `ExtractBlockHashFromObjectKey`）：

- 取**最后一个 `@` 之后**的子串作为 block hash hex（去可选 `0x` 前缀）
- vLLM composite key 示例：`llama@tp_rank:0@...@deadbeef` → hash `deadbeef`
- 纯 hex / 纯 u64 整串也可（无 `@` 时整串即 hash）
- 末段非 hex → 跳过，计入 `skipped_unparsed_keys`

### 4.5 优雅退出

```bash
kill -TERM <meta_pid>   # 勿 kill -9，否则跳过 Stop() drain
```

`MmcMetaService::Stop` 会再发一次 `cleared`（publisher 仍存活时）。

### 4.6 一键诊断（curl + grep）

在仓库根目录执行（**Meta 未启动也会秒级返回**，不会长时间卡住）：

```bash
bash script/kv_events_diag.sh
```

可选环境变量：

| 变量 | 默认 | 说明 |
|------|------|------|
| `KV_DIAG_HTTP` | `http://127.0.0.1:8000` | metrics / status 基址 |
| `KV_DIAG_LOG` | `/tmp/memcache_hybrid/logs/mmc-meta.log` | 日志路径 |
| `KV_DIAG_ZMQ_PORT` | `5557` | grep 端口用 |
| `KV_DIAG_RPC_PORT` | `5000` | grep 端口用 |
| `KV_DIAG_CURL_CONNECT` | `2` | curl 连接超时（秒） |
| `KV_DIAG_CURL_MAX` | `5` | curl 总超时（秒） |

```bash
KV_DIAG_HTTP=http://127.0.0.1:9000 KV_DIAG_CURL_CONNECT=1 bash script/kv_events_diag.sh
```

脚本检查：进程 → 端口 → `/kv_events/status` → `/metrics` → `/leader` → 日志 → lock。

**如何读结果**

| 输出 | 含义 |
|------|------|
| `enabled=true` + `published_events>=1` | 发布端基本正常；L2 仍 0 事件则查 ZMQ 订阅顺序 |
| `enabled=false` | 未编译 kv_event 或未配 `enable=true` |
| `enabled=true` 但 `published_events=0` | 日志找 `enabled=0` / 无 `publisher bound`；HA follower |
| HTTP curl 失败 | Meta 未起、metrics 端口错、或需 `NO_PROXY`（脚本默认 2s 连接超时，不会长时间挂起） |

---

## 5. 故障排查

### 5.1 `enabled=false` 或 `published_events=0`

按顺序查：

| 检查 | 命令 / 日志 | 处理 |
|------|-------------|------|
| 未编译 kv_event | `enabled` 恒 false | `-DMMC_ENABLE_KV_EVENTS=ON` 重编 |
| 运行未开 | 配置 | `kv_events.enable=true` |
| transport 失败 | 日志无 `publisher bound` 或 `enabled=0` | 检查 `endpoint` 非空、端口未占用、`backend_id` 可解析 |
| HA follower | `ha=1` 且非 leader | 查 `/leader`；或联调时 `meta.ha.enable=false` |
| 未 active | HA / SetPublishActive | 单节点应 Start 时 `SetActive(true)` |
| 订阅太晚 | 0 事件 | 先 subscribe 后启动 Meta；`--settle >= 2` |

**日志关键字**

```
kv_events publisher bound on tcp://0.0.0.0:5557
kv_events backend_id auto-resolved to "192.168.x.x"
kv_events publisher created, enabled=1 ha=0
```

`enabled=0` 表示 `MakeZmqPubTransport` 返回 null 或 transport 未就绪，cleared 不会发出。

**开发侧深查**（仍无事件时）：

1. GDB：`-p <pid>`，断点 `KvEventPublisher::PublishCleared`、`PublishBatch`、`ZmqPubTransport::Send`
2. C++ UT：`bash script/run_ut.sh --fast "*KvEvent*"`（含 fake transport publisher）
3. 确认 worker 线程未因未捕获异常退出（msgpack 序列化错误等）

### 5.2 Python whl 与源码不同步（L3）

```
ImportError: arg(): could not convert default argument...
```

从当前源码重装 whl（`BUILD_PYTHON=ON`、与运行相同的 `MMC_ENABLE_KV_EVENTS`）：

```bash
cmake --build build --target memcache_hybrid
pip install --user --force-reinstall dist/memcache_hybrid-*.whl
```

### 5.3 其他

- **单实例锁**：`/tmp/mmc_meta_service.lock`
- **日志目录**：推荐 `ock.mmc.log_path=/tmp/memcache_hybrid`
- **HTTP 代理**：`curl` 加 `--noproxy '*'`

---

## 6. E2E 脚本不变量

`kv_events_e2e.py` 校验：

1. ZMQ seq：8B 大端 u64，从 1 单调递增
2. `event_id`：每个 `(backend_id, medium)` 流内连续
3. 降级：同一 `seq_hash` 的 `removed(A)` + `stored(B)` 可配对
4. HTTP：`published_events` 与订阅计数大致一致

线格式：

```
ZMQ: [空 topic] [8B seq BE] [msgpack]
payload: [batch_ts_u64, [event_map, ...], dp_rank_u32]
```

`event_map` 字段见脚本 docstring 与设计文档 4.2。

---

## 7. 代码路径（读实现）

```
MmcMetaService::Start
  └─ MmcMetaKvEvents::Start          # mmc_meta_kv_events.cpp
       ├─ BuildKvEventConfig         # backend_id auto-resolve
       ├─ MakeZmqPubTransport
       └─ MmcMetaManager::SetEventSink(publisher, backendIdBase)
  └─ PublishClearedEvent()           # Start 末尾

MmcMetaManager::UpdateState (WRITE_OK)
  └─ EmitStored → IKvEventSink::OnStored
       └─ KvEventPublisher::PublishStored → worker → PublishBatch
            └─ ExtractBlockHashFromObjectKey → SerializeEventBatch → ZMQ

MmcMetaService::Stop
  └─ kvEvents_.PublishCleared()      # RPC 仍存活
  └─ metaMgrProxy_/metaNetServer Stop
  └─ kvEvents_.Shutdown()            # 解绑 sink + publisher drain
```

完整文件表见 [memcache_kv_events.md §16](./memcache_kv_events.md#十六实现速查调试--读代码)。

---

## 8. 相关文件

| 文件 | 用途 |
|------|------|
| [doc/memcache_kv_events.md](./memcache_kv_events.md) | 设计、Phase 进度、§16 调试速查 |
| [test/python/memcache/kv_events/kv_events_e2e.py](../test/python/memcache/kv_events/kv_events_e2e.py) | E2E subscribe/selftest |
| [script/kv_events_diag.sh](../script/kv_events_diag.sh) | §4.6 一键 curl+grep 诊断 |
| `src/memcache/csrc/kv_event/` | Publisher / codec / ZMQ |
| `src/memcache/csrc/meta_service/mmc_meta_kv_events.{h,cpp}` | MetaService bridge |
| `src/memcache/csrc/meta_service/mmc_meta_service.cpp` | Start/Stop / cleared |
| `test/ut/.../test_mmc_meta_manager_kv_events.cpp` | 埋点 UT |
| `test/ut/.../test_mmc_kv_event*.cpp` | codec / publisher UT |

---

## 9. Checklist 速查

| 症状 | 处理 |
|------|------|
| `enabled=false` | 编译 ON + `enable=true` |
| `enabled=true`, 计数 0 | §5.1（endpoint/backend/active/订阅顺序） |
| 无启动 cleared | 先 subscribe；非 HA；看 `enabled=1` |
| HA 无事件 | 仅 leader 发布 |
| skipped 增加 | key 末段非 hex |
| curl 502 | `NO_PROXY` / `--noproxy '*'` |
| 快速总览 | §4.6 一键诊断脚本 |
| L3 import 失败 | 重装 whl §5.2 |

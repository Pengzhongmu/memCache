# MMC KV Event Learning Guide

本文面向 MMC kvevent 开发者，用来理解 vLLM、Mooncake/MemCache、Indexer 在推理链路中的分工，以及 `topic`、`backend`、`pod id` 这些标识到底在哪里发挥作用。

## 1. 先建立心智模型

一次带 KV cache 复用的推理系统，通常有两条链路：

```text
请求路由链路:
Client -> Router/Scheduler -> Indexer(score pods) -> vLLM Pod

KV 数据链路:
vLLM Pod -> KV Connector -> Mooncake/MemCache/remote store

索引更新链路:
vLLM Pod or storage-side publisher -> ZMQ KV events -> Indexer -> block_hash -> pod/source/tier index
```

关键点：

- **Mooncake/MemCache 存放或传输 KV 数据**，回答“KV block 在哪里能读到”。
- **Indexer 存放 KV locality 索引**，回答“哪个 pod/source 更可能命中这个 prompt 的 prefix cache”。
- **KV events 是索引更新流**，不是 KV 数据本身。
- **topic 表示事件来源身份**，业界示例是 `kv@pod-id@model`。
- **payload 里的 block hash 表示 KV block key**，Indexer 用它更新 `block_hash -> pod/source/tier`。
- **payload 不应该用 meta 节点的 backend_id 表示存储位置**，因为 meta 节点不是实际 KV 承载者。

## 2. vLLM 原生 KV Event 流程

vLLM 的 `ZmqEventPublisher` 会把事件打成三帧 ZMQ multipart：

```text
[topic][sequence_number_big_endian][msgpack(EventBatch)]
```

上游 vLLM 事件模型里，`BlockStored` 包含 `block_hashes`、`parent_block_hash`、`token_ids`、`block_size`、`medium`、`extra_keys`、`group_idx` 等字段；`BlockRemoved` 至少包含 `block_hashes`、`medium`、`group_idx`。`EventBatch` 还可以带 `data_parallel_rank`。

vLLM 配置里 `KVEventsConfig.topic` 的说明是“消费者可以订阅这个 topic 接收事件”。它不是 payload 字段，而是 ZMQ topic frame。

典型 vLLM 启动参数：

```bash
export POD_ID="decode-0"
export MODEL="Qwen/Qwen3-32B"

vllm serve "${MODEL}" \
  --kv-events-config '{
    "enable_kv_cache_events": true,
    "publisher": "zmq",
    "endpoint": "tcp://*:5557",
    "topic": "kv@decode-0@Qwen/Qwen3-32B"
  }'
```

在 data parallel 场景，vLLM 会给事件带上 `data_parallel_rank`，并且 endpoint port 可能按 DP rank 做偏移。Indexer 或 subscriber 需要把不同 DP rank 视为同一 pod 内不同 rank/source 的事件来源。

## 3. llm-d Indexer 如何使用 topic

llm-d 的 KV-Cache Indexer 维护全局 KV block locality，用于让 router/scheduler 给 pod 打分。它的 write path 是：

```text
vLLM Pod publishes ZMQ message
  -> subscriber receives topic + msgpack payload
  -> parse topic: kv@pod-id@model
  -> decode EventBatch
  -> BlockStored: Index.Add(block_keys, podEntry)
  -> BlockRemoved: Index.Evict(block_key, podEntry)
```

这里 `pod-id` 来自 topic，不来自 payload。llm-d 文档明确说明 subscriber 会从 topic 解析 pod id 和 model，worker 再解码 payload 并更新 `kvblock.Index`。

请求进入时，read path 是：

```text
Router/Scheduler
  -> Indexer.GetPodScores(prompt, model, candidate pods)
  -> tokenizer/token processor 把 prompt prefix 转成 vLLM 兼容 block keys
  -> index lookup: 哪些 pod 有这些 block keys
  -> scorer: 按最长连续 prefix 命中给 pod 打分
  -> router 选择高分 pod
```

因此，Indexer 需要两类信息：

- **从 topic 得到 locality owner**：pod/source/model。
- **从 payload 得到 block locality event**：block hash、medium、group/rank 等。

## 4. Mooncake / MemCache 在这个流程里的角色

MooncakeStoreConnector 是 vLLM 的 KV connector，使用 MooncakeDistributedStore 作为共享 KV cache pool。官方示例强调两件事：

- 支持 CPU/Disk offload，扩大有效 KV cache 容量。
- 支持多个 vLLM 实例通过 block hash 共享 KV blocks。

Mooncake/MemCache 解决的是“KV 数据怎么跨实例/跨层级存取”。Indexer 解决的是“请求应该路由到哪个实例，最可能复用已有 prefix”。

单节点 offload 示例：

```bash
mooncake_master --port 50063

cat > mooncake_config.json <<'JSON'
{
  "metadata_server": "http://127.0.0.1:8092/metadata",
  "master_server_address": "127.0.0.1:50063",
  "global_segment_size": "0",
  "local_buffer_size": "2147483648",
  "protocol": "rdma",
  "device_name": ""
}
JSON

MOONCAKE_CONFIG_PATH=mooncake_config.json \
vllm serve meta-llama/Llama-3.1-8B-Instruct \
  --kv-transfer-config '{"kv_connector":"MooncakeStoreConnector","kv_role":"kv_both"}'
```

分离式 prefill/decode 示例里，prefill 作为 `kv_producer`，decode 作为 `kv_consumer`，Mooncake/MemCache 负责数据生产和消费；KV events 则让 indexer 知道哪个 source/tier 拥有哪些 block。

## 5. 对 MMC 当前实现的正确映射

MMC 当前能可靠知道：

- object key：可解析出 block hash。
- blob rank：可作为 source/rank 维度。
- media type：HBM/DRAM/SSD，可作为 `medium`。
- stored/removed/cleared 时机：来自 meta manager 的状态变化。

MMC 当前不能可靠知道：

- vLLM 原始 `token_ids`。
- `parent_hash` 的完整链式关系。
- `extra_keys`、`group_idx`、cache salt、LoRA 等用于完整复现 vLLM block hash 的信息。

因此，MMC 第一版 kvevent 应定位为“block hash locality 更新流”：

```text
topic:  kv@<source-id>@<model>
payload:
  event_type: stored/removed/cleared
  seq_hashes/block_hashes: [block_hash_from_object_key]
  medium: hbm/dram/ssd
  dp_rank: mmc blob rank
  model_name/tenant_id/block_size: config tags
```

不要在 payload 里放 `backend_id`。如果需要表达发布源，放在 topic 里；如果需要表达 rank/tier，放在 payload 的 `dp_rank`/`medium` 里。

## 6. 推荐集成示例：vLLM + MMC/Mooncake + Indexer

### 场景 A：vLLM 原生事件，Mooncake/MemCache 只做 KV 数据层

```text
vLLM Pod A
  - MooncakeStoreConnector/MemCache connector stores KV blocks
  - vLLM ZmqEventPublisher publishes kv@pod-a@model

Indexer
  - subscribes to pod event endpoints
  - parses pod-a/model from topic
  - decodes BlockStored/BlockRemoved
  - updates block_hash -> pod-a

Router
  - asks Indexer for pod scores
  - routes repeated prefix to pod-a
```

这是最贴近 llm-d/vLLM 业界设计的路径。

### 场景 B：MMC 作为事件发布方，补齐存储侧 locality

```text
vLLM writes KV to MMC/Mooncake
  -> MMC meta observes block stored/removed
  -> MMC publishes kv@mmc-source-0@model
  -> Indexer records block_hash -> mmc-source-0 + rank + medium
```

这个模式适用于 indexer 能消费“storage-side source”而不只认 vLLM pod 的场景。router 的后续动作也要能理解这个 source：例如命中 `mmc-source-0` 后，选择一个可以从 MMC/Mooncake 拉取该 block 的 vLLM pod。

注意：如果 indexer 只支持 `pod-id` 作为直接路由目标，那么 MMC 不能随便填一个 meta 节点 id 当 pod id。需要做显式映射：

```text
topic source id -> routable pod/source
mmc rank        -> local service / worker / device
medium          -> storage tier
```

### 场景 C：混合事件源

```text
vLLM publishes pod-local GPU cache events
MMC publishes storage-tier HBM/DRAM/SSD events
Indexer merges both:
  block_hash -> pod-local GPU
  block_hash -> remote/shared storage tier
```

这个模式更强，但 indexer 需要区分 event source type，否则可能把“可远程拉取”误判成“本 pod 已在 GPU 上命中”。

## 7. topic/source 命名建议

推荐格式：

```text
kv@<source-id>@<model>
```

source-id 可选：

- vLLM pod 事件：`<pod-name>`、`<pod-ip>:<port>` 或调度系统里可路由的 endpoint id。
- MMC storage-side 事件：`mmc-<cluster>-rank-<rank>` 或 `mmc-<local-service-id>`。

不要使用：

- meta service IP/hostname，除非 indexer 和 router 明确知道它只是控制面 source，不是 KV 数据面。
- 模糊的 `backend_id` 字段名表示 payload 位置。

## 8. 开发检查清单

- topic 是否能被 indexer 解析出 source/model？
- source 是否是 router 能理解的实体？
- block hash 是否和 vLLM/Mooncake/MemCache 使用的 key 一致？
- `PYTHONHASHSEED` 是否固定，避免不同 vLLM 进程 hash 不一致？
- payload 是否没有伪造 `token_ids`/`parent_hash`？
- storage-side event 是否被 indexer 区分为 remote/shared tier，而不是 pod-local GPU hit？
- removed/cleared 是否不会误删其他 source 的 block locality？

## 9. 上游资料

- vLLM `ZmqEventPublisher`：ZMQ frame 为 topic、sequence、msgpack payload，payload 是 `EventBatch`。
  https://raw.githubusercontent.com/vllm-project/vllm/main/vllm/distributed/kv_events.py
- vLLM `KVEventsConfig`：`topic` 是消费者订阅事件的 topic。
  https://raw.githubusercontent.com/vllm-project/vllm/main/vllm/config/kv_events.py
- llm-d KV-Cache Indexer 架构：topic 格式 `kv@pod-id@model`，Indexer 维护 `KV-block -> pod location`。
  https://github.com/llm-d/llm-d-kv-cache-manager/blob/main/docs/architecture.md
- llm-d precise prefix cache aware routing 示例：通过 vLLM KV events 提升 prefix cache aware routing。
  https://github.com/llm-d/llm-d/blob/main/guides/precise-prefix-cache-aware/README.md
- MooncakeStoreConnector 指南：MooncakeDistributedStore 作为共享 KV cache pool，支持 hash-based prefix caching across instances。
  https://kvcache-ai.github.io/Mooncake/getting_started/examples/vllm-integration/vllm-mooncakestoreconnector.html

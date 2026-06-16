# MMC KV Event

MMC can publish KV event messages when `MMC_ENABLE_KV_EVENTS=ON` at build time and `ock.mmc.kv_events.enable=true` at runtime.

This Phase 1 implementation should be read as a MemCache storage locality event stream for the shared KV Pool used by vLLM-Ascend `AscendStoreConnector` / `Memcache` backend. It is not the same thing as a full worker-local vLLM prefix-cache event stream, and it is not the Mooncake P/D transfer path.

## Phase 1 Semantics

Events are emitted from MemCache `MetaService` / `MetaManager` state transitions. They describe whether a KV object replica in the shared MemCache pool is readable or removed, and where that replica lives.

Key fields:

- `object_keys`: MemCache object-store keys. This is the canonical key a MemCache-native consumer needs to load the object.
- `backend_id`: external backend identity for indexer-style consumers. It is resolved from the LocalService registered for the owning storage rank.
- `dp_rank`: compatibility field for vLLM-style consumers. For MemCache-originated events it currently mirrors the internal storage rank.
- `medium`: storage medium for the replica, such as `hbm`, `dram`, or `ssd`.
- `seq_hashes`: hash array carried on the wire for the readable object replica.

The internal LocalService/storage rank is used by MMC for placement lookup, batching, and `backend_id` resolution, but it is not emitted as an event field.

## Event Schema

Per-event fields currently include:

- `event_id`
- `timestamp`
- `event_type`
- `model_name`
- `tenant_id`
- `block_size`
- `additional_salt`
- `lora_name`
- `medium`
- `backend_id`
- `dp_rank`
- `object_keys`
- `seq_hashes`

`stored` and `removed` include `object_keys`. `cleared` is rank-scoped and does not carry per-object keys.

The batch envelope stays compatible with vLLM-style consumers:

```text
[timestamp_ms, [event_map, ...], dp_rank]
```

MMC groups batches by internal storage rank before publish, so the batch-level `dp_rank` is no longer pinned to `0`. For MemCache-originated events it is still a compatibility value, not compute rank. Consumers should prefer `backend_id`.

## Seq Hash Fallback

Phase 1 derives `seq_hashes` from the object key by taking the segment after the last `@` and parsing it as hex. This keeps the wire contract compatible with block-hash-based consumers without adding a separate alias field.

If `ock.mmc.kv_events.hash_as_int=true`, hashes are serialized as `uint64`. When the source hash is wider than 64 bits, MMC keeps only the low 64 bits. That is acceptable only for consumers that already expect a truncated integer hash; it is not recommended as the long-term default identifier.

If a key cannot be parsed into a hash, MMC still emits the native event with `object_keys` and `backend_id`, increments the `skipped_unparsed_keys` counter, and leaves `seq_hashes` empty.

## Queueing And Rebuild Semantics

- `stored` is best-effort and can be dropped when the soft queue is full.
- `removed` and `cleared` are treated as high-priority events.
- A hard queue limit is enforced to avoid unbounded growth under sustained high-priority pressure.
- If MMC has to degrade because of `cleared` or queue pressure, `snapshot_required=true` is exposed from `/kv_events/status` and Prometheus metrics.

Consumers should treat `snapshot_required=true` as a signal that they must rebuild their locality index from authoritative metadata instead of assuming the event stream is sufficient by itself.

## Current Limitations

MemCache metadata does not currently know vLLM request/token semantics such as:

- `token_ids`
- `parent_hash`
- `group_idx`
- LoRA namespace details
- extra multimodal/cache-salt keys
- producer-side vLLM DP/TP identity

MMC must not fabricate these values from object key, block index, or block size. In Phase 1 they remain `nil` / absent.

This means an external consumer can currently build:

```text
block_hash -> object_key -> backend_id / medium
```

but cannot independently reconstruct prefix-aware token routing from the MemCache event stream alone.

## Target State

The intended long-term direction is that vLLM-Ascend `AscendStoreConnector` / `KVPoolWorker` / `MemcacheBackend` passes explicit event metadata on put, for example through a future interface like `PutFromWithEventMeta(...)`.

That metadata should eventually include:

- `block_hash`
- `parent_hash`
- `token_ids`
- `block_size`
- `group_idx`
- `lora_name`
- `cache_namespace`
- `extra_keys`
- `producer_role`
- `producer_instance_id`
- `vllm_dp_rank`
- `vllm_tp_rank`

MemCache would then merge that writer metadata with its own authoritative storage placement metadata:

- `object_key`
- `backend_id`
- `medium`
- object size / readability state

and publish a complete event once the object is actually readable in the KV Pool.

## Architecture View

```mermaid
flowchart LR
    LS[LocalService / BM] --> MM[MmcMetaManager]
    MM -->|stored / removed callbacks| MS[MmcMetaService]
    MS --> RT[MmcKvEventRuntime]
    RT --> AD[KvEventMetaAdapter]
    AD --> PUB[KvEventPublisher]
    PUB --> ZMQ[ZMQ PUB topic + seq + payload]
    ZMQ --> VLLM[vLLM-Ascend consumer]

    MM --- META[(authoritative storage metadata)]
    PUB --- EVT[(kv_event payload)]
    VLLM --- IDX[(locality index / routing cache)]
```

The current implementation is a storage-locality event stream. It is not a writer-side semantic event stream, and it is not a complete prefix-cache protocol.

## Event Identity

The ZMQ topic is the publishing identity:

```text
kv[@<model_name>]
```

The topic is intentionally minimal: it only keeps the model tag when present.

## Actual Gaps

- The event stream does not carry writer-side metadata such as `token_ids`, `parent_hash`, `group_idx`, or producer-side DP/TP identity.
- `dp_rank` is currently only a compatibility mirror of MMC's internal storage rank; consumers must not treat it as compute rank.
- `object_keys` identifies the object, but it does not tell a consumer how the writer constructed that object.
- `seq_hashes` is a key-derived compatibility hash array. It is not a full writer-side lineage chain.
- `CLEARED` is rank-scoped. It is useful for rebuilding a locality index, but it is not enough to reconstruct full cache semantics.
- A single topic tag `kv@<model_name>` is enough for the current single-source MemCache event path, but it is intentionally weak as a multi-producer namespace.

## Practical Interpretation

For the current MemCache + vLLM-Ascend style integration, the consumer can reliably do:

- receive `object_keys`
- route by `backend_id`
- inspect `medium`
- rebuild or invalidate locality state on `removed` / `cleared`

It cannot yet do:

- infer writer-side block semantics from the event alone
- infer exact placement offset inside a shard
- infer prefix-cache lineage from a single event stream
- rely on `dp_rank` as a real compute rank

## Session Handoff

This section is a short resume point for the current review thread.

- `CollectRanks()` only matters for `CLEARED` fanout, not for normal `stored` / `removed` events.
- Final event `rank` is not derived from `object_keys`; it is passed down from storage placement metadata.
- `backend_id` is the external owner identity indexers should use.
- The internal storage rank is not emitted as `local_service_rank`.
- `dp_rank` currently mirrors the internal storage rank for compatibility.
- `object_keys[0]` is still the actual lookup key for consumers.
- `rank` routes to the correct shard or storage owner, but it does not encode the exact physical storage slot.

If this thread is resumed later, inspect:

- `src/memcache/csrc/meta_service/mmc_meta_service.cpp`
- `src/memcache/csrc/meta_service/mmc_meta_manager.cpp`
- `src/memcache/csrc/kv_event/mmc_kv_event.h`
- `src/memcache/csrc/kv_event/mmc_kv_event_meta_adapter.cpp`
- `src/memcache/csrc/kv_event/mmc_kv_event_publisher.cpp`

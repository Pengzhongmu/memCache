# MMC KV Event

MMC can publish KV event messages when `MMC_ENABLE_KV_EVENTS=ON` at build time and `ock.mmc.kv_events.enable=true` at runtime.

This Phase 1 implementation should be read as a MemCache storage locality event stream for the shared KV Pool used by vLLM-Ascend `AscendStoreConnector` / `Memcache` backend. It is not the same thing as a full worker-local vLLM prefix-cache event stream, and it is not the Mooncake P/D transfer path.

## Phase 1 Semantics

Events are emitted from MemCache `MetaService` / `MetaManager` state transitions. They describe whether a KV object replica in the shared MemCache pool is readable or removed, and where that replica lives.

Key fields:

- `object_keys`: MemCache object-store keys. This is the canonical key a MemCache-native consumer needs to load the object.
- `local_service_rank`: canonical MemCache placement rank. It identifies the LocalService / storage rank that owns the replica.
- `dp_rank`: compatibility field for vLLM-style consumers. For MemCache-originated events it currently mirrors `local_service_rank`.
- `medium`: storage medium for the replica, such as `hbm`, `dram`, or `ssd`.
- `block_hashes`: Phase 1 compatibility field for block-hash-based consumers.

`local_service_rank` is not the same as vLLM compute `dp_rank`, `tp_rank`, HCCL rank, NPU device id, or P/D instance id.

## Event Schema

Per-event fields currently include:

- `event_id`
- `timestamp`
- `event_type`
- legacy `type`
- `model_name`
- `tenant_id`
- `block_size`
- `additional_salt`
- `lora_name`
- `medium`
- `local_service_rank`
- `dp_rank`
- `object_keys`
- `seq_hashes`
- legacy `block_hashes`

`stored` and `removed` include `object_keys`. `cleared` is rank-scoped and does not carry per-object keys.

The batch envelope stays compatible with vLLM-style consumers:

```text
[timestamp_ms, [event_map, ...], dp_rank]
```

MMC groups batches by rank before publish, so the batch-level `dp_rank` is no longer pinned to `0`. For MemCache-originated events it still means storage rank compatibility, not compute rank.

## Block Hash Fallback

Phase 1 still derives `block_hashes` from the object key by taking the segment after the last `@` and parsing it as hex. This is a compatibility fallback, not the long-term protocol.

If `ock.mmc.kv_events.hash_as_int=true`, hashes are serialized as `uint64`. When the source hash is wider than 64 bits, MMC keeps only the low 64 bits. That is acceptable only for compatibility with consumers that already expect a truncated integer hash; it is not recommended as the long-term default identifier.

If a key cannot be parsed into a block hash, MMC still emits the native event with `object_keys` and `local_service_rank`, increments the `skipped_unparsed_keys` counter, and leaves `seq_hashes` / `block_hashes` empty.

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
- `parent_block_hash`
- `group_idx`
- LoRA namespace details
- extra multimodal/cache-salt keys
- producer-side vLLM DP/TP identity

MMC must not fabricate these values from object key, block index, or block size. In Phase 1 they remain `nil` / absent.

This means an external consumer can currently build:

```text
block_hash -> object_key -> local_service_rank / medium
```

but cannot independently reconstruct prefix-aware token routing from the MemCache event stream alone.

## Target State

The intended long-term direction is that vLLM-Ascend `AscendStoreConnector` / `KVPoolWorker` / `MemcacheBackend` passes explicit event metadata on put, for example through a future interface like `PutFromWithEventMeta(...)`.

That metadata should eventually include:

- `block_hash`
- `parent_block_hash`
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
- `local_service_rank`
- `medium`
- object size / readability state

and publish a complete event once the object is actually readable in the KV Pool.

## Event Identity

MMC does not emit a payload `backend_id`. The ZMQ topic is the publishing identity:

```text
kv[@<topic_source>][@<model_name>]
```

`topic_source` currently comes from the compatibility config field `ock.mmc.kv_events.backend_id`. Despite the old name, it is used only to shape the topic string.

## Session Handoff

This section is a short resume point for the current review thread.

- `CollectRanks()` only matters for `CLEARED` fanout, not for normal `stored` / `removed` events.
- Final event `rank` is not derived from `object_keys`; it is passed down from storage placement metadata.
- `local_service_rank` is the canonical MemCache placement rank.
- `dp_rank` currently mirrors `local_service_rank` for compatibility.
- `object_keys[0]` is still the actual lookup key for consumers.
- `rank` routes to the correct shard or storage owner, but it does not encode the exact physical storage slot.

If this thread is resumed later, inspect:

- `src/memcache/csrc/meta_service/mmc_meta_service.cpp`
- `src/memcache/csrc/meta_service/mmc_meta_manager.cpp`
- `src/memcache/csrc/kv_event/mmc_kv_event.h`
- `src/memcache/csrc/kv_event/mmc_kv_event_meta_adapter.cpp`
- `src/memcache/csrc/kv_event/mmc_kv_event_publisher.cpp`

# MMC KV Event

MMC can publish KV cache locality changes when `MMC_ENABLE_KV_EVENTS=ON` at build time and `ock.mmc.kv_events.enable=true` at runtime. The publisher is intended for vLLM/llm-d style indexers that maintain a block locality index.

## Event Identity

MMC does not emit a payload `backend_id`. The meta service is not the KV storage backend, so using the meta node IP or hostname as a backend would make the indexer point at the wrong place.

The ZMQ topic is the publishing identity. It is built as:

```text
kv[@<topic_source>][@<model_name>]
```

`topic_source` currently comes from the compatibility field `ock.mmc.kv_events.backend_id`. Despite the old config name, it is only a topic source id and is not serialized as `backend_id`.

## Payload Semantics

The event payload contains the block hash parsed from the MMC object key, the event type, model/tenant tags, `medium`, and `dp_rank`. `dp_rank` is populated from the MMC blob rank reported by the meta manager. The indexer should combine:

- ZMQ topic: publisher/pod/model identity
- payload block hash: KV block key
- payload medium: storage tier
- payload dp rank: MMC rank associated with the block

This supports a locality index shaped like `block_hash -> topic/source + rank + medium`.

## Current Limitations

MMC meta data currently does not contain vLLM `token_ids`, `parent_hash`, `group_idx`, or all other fields needed to reconstruct full vLLM block hashing semantics. The first version therefore publishes a minimum locality event for indexers that can already work from the block hash in the object key.

If an indexer requires full vLLM hash reconstruction, the write path must pass those fields into MMC explicitly; the meta manager should not infer or fabricate them.

# KV Event Quick-Start Guide

This guide walks you through enabling KV event publishing in MemCache and
receiving real-time `stored` / `removed` / `cleared` events over ZMQ.

## Prerequisites

- Ascend NPU environment with `acl` and `memfabric_hybrid` installed
- `pip install pyzmq msgpack` (for the subscriber script)

***

## Step 1 — Compile the Project

KV events are gated behind a CMake flag. Build with `MMC_ENABLE_KV_EVENTS=ON`:

```bash
cd /path/to/memcache
mkdir -p build && cd build
cmake .. -DMMC_ENABLE_KV_EVENTS=ON -DCMAKE_BUILD_TYPE=RELEASE
make -j$(nproc)
```

> If you install via `pip install memcache_hybrid`, check whether the
> distributed wheel was built with `MMC_ENABLE_KV_EVENTS=ON`. If not, you
> must build from source as shown above.

***

## Step 2 — Configure KV Events

### mmc-meta.conf

This is the MetaService config. Add the `kv_events.*` block:

```ini
## --- MetaService basics (defaults work for single-node) ---
ock.mmc.meta_service_url = tcp://127.0.0.1:5000
ock.mmc.meta_service.config_store_url = tcp://127.0.0.1:6000
ock.mmc.meta_service.metrics_url = http://127.0.0.1:8000
ock.mmc.log_level = info

## --- KV event publisher ---
ock.mmc.kv_events.enable = true
ock.mmc.kv_events.endpoint = tcp://0.0.0.0:5557
ock.mmc.kv_events.model_name =
ock.mmc.kv_events.tenant_id = default
ock.mmc.kv_events.block_size = 0
ock.mmc.kv_events.queue_capacity = 65536
ock.mmc.kv_events.hash_as_int = true
```

| Parameter                  | Default   | Description                                                                         |
| -------------------------- | --------- | ----------------------------------------------------------------------------------- |
| `kv_events.enable`         | `false`   | **Must be** **`true`** to publish events                                            |
| `kv_events.endpoint`       | `""`      | ZMQ PUB bind address, e.g. `tcp://0.0.0.0:5557`                                     |
| `kv_events.model_name`     | `""`      | Tag in every event; also forms ZMQ topic (`kv@model_name`). Empty → topic is `"kv"` |
| `kv_events.tenant_id`      | `default` | Multi-tenancy identifier                                                            |
| `kv_events.block_size`     | `0`       | KV block size hint (0 = omit from event)                                            |
| `kv_events.queue_capacity` | `65536`   | Internal async queue size; `stored` events are dropped when full                    |
| `kv_events.hash_as_int`    | `true`    | `true` = `seq_hashes` as uint64 array; `false` = hex string array                   |

### mmc-local.conf

No changes needed for KV events. The defaults work:

```ini
ock.mmc.meta_service_url = tcp://127.0.0.1:5000
ock.mmc.local_service.config_store_url = tcp://127.0.0.1:6000
ock.mmc.log_level = info
ock.mmc.local_service.world_size = 256
ock.mmc.local_service.protocol = host_rdma
ock.mmc.local_service.dram.size = 1GB
ock.mmc.local_service.storage.size = 0
```

Set the config path environment variables:

```bash
export MMC_META_CONFIG_PATH=/path/to/mmc-meta.conf
export MMC_LOCAL_CONFIG_PATH=/path/to/mmc-local.conf
```

***

## Step 3 — Start the ZMQ Subscriber

In a **separate terminal**, start the subscriber script that listens for
events and prints them as JSON:

```bash
pip install pyzmq msgpack
python3 /path/to/memcache/kv_event_sub.py --endpoint tcp://127.0.0.1:5557
```

You should see:

```
Subscribed to tcp://127.0.0.1:5557 (topic='kv')
Waiting for events...
```

***

## Step 4 — Start MetaService and Trigger Events

In another terminal, start the MetaService and run a simple put/remove/clear
script:

```python
#!/usr/bin/env python3
"""Trigger KV events: put → remove → remove_all (clear)."""

import time
from memcache_hybrid import DistributedObjectStore, LocalConfig, MetaService, MetaConfig

# ── Start MetaService (in-process, or run mmc_daemon separately) ──
meta_cfg = MetaConfig()
meta_cfg.meta_service_url = "tcp://127.0.0.1:5000"
meta_cfg.config_store_url = "tcp://127.0.0.1:6000"
meta_cfg.metrics_url = "http://127.0.0.1:8000"
meta_cfg.kv_events_enable = True
meta_cfg.kv_events_endpoint = "tcp://0.0.0.0:5557"
meta_cfg.kv_events_model_name = ""
meta_cfg.kv_events_tenant_id = "default"
meta_cfg.kv_events_hash_as_int = True
MetaService.setup(meta_cfg)

import multiprocessing
proc = multiprocessing.Process(target=MetaService.main)
proc.start()
time.sleep(3)

# ── Start LocalService ──
import acl
acl.init()
count, _ = acl.rt.get_device_count()
acl.rt.set_device(count - 1)

local_cfg = LocalConfig()
local_cfg.protocol = "host_rdma"
local_cfg.dram_size = "1GB"

store = DistributedObjectStore()
assert store.setup(local_cfg) == 0
assert store.init(count - 1) == 0

# ── PUT (triggers "stored" event) ──
data = b"hello kv events"
store.put("test_key_1", data)
print("[PUT] test_key_1")

time.sleep(1)

# ── REMOVE (triggers "removed" event) ──
store.remove("test_key_1")
print("[REMOVE] test_key_1")

time.sleep(1)

# ── PUT again, then REMOVE_ALL (triggers "cleared" event) ──
store.put("test_key_2", data)
store.put("test_key_3", data)
time.sleep(1)
store.remove_all()
print("[CLEAR] remove_all")

time.sleep(2)

# ── Cleanup ──
store.close()
proc.terminate()
proc.join()
```

> **Note:** If you prefer starting MetaService as a standalone binary, run:
>
> ```bash
> MMC_META_CONFIG_PATH=/path/to/mmc-meta.conf mmc_daemon
> ```

***

## Step 5 — See Events in the Subscriber

Back in the subscriber terminal, you will see JSON lines like:

```json
{
  "topic": "kv",
  "seq": 1,
  "batch": {
    "timestamp_ms": 1718600000000,
    "dp_rank": 0,
    "events": [
      {
        "event_id": 0,
        "timestamp": 1718600000123,
        "event_type": "stored",
        "model_name": null,
        "tenant_id": "default",
        "medium": "dram",
        "backend_id": "rank_0",
        "object_keys": ["test_key_1@0x3c1f"],
        "seq_hashes": [15359],
        "block_size": null,
        "dp_rank": null
      }
    ]
  }
}
```

```json
{
  "topic": "kv",
  "seq": 2,
  "batch": {
    "timestamp_ms": 1718600001000,
    "dp_rank": 0,
    "events": [
      {
        "event_id": 1,
        "timestamp": 1718600001123,
        "event_type": "removed",
        "medium": "dram",
        "backend_id": "rank_0",
        "object_keys": ["test_key_1@0x3c1f"],
        "seq_hashes": [15359]
      }
    ]
  }
}
```

```json
{
  "topic": "kv",
  "seq": 3,
  "batch": {
    "timestamp_ms": 1718600002000,
    "dp_rank": 0,
    "events": [
      {
        "event_id": 2,
        "timestamp": 1718600002123,
        "event_type": "cleared",
        "medium": null,
        "object_keys": null,
        "seq_hashes": null
      }
    ]
  }
}
```

Each `stored` / `removed` event includes `medium` (`hbm`, `dram`, or `ssd`)
and `object_keys`. The `cleared` event is rank-scoped and does not carry
per-object keys.

***

## Quick Reference

| What                       | Command                                                   |
| -------------------------- | --------------------------------------------------------- |
| Build with KV events       | `cmake .. -DMMC_ENABLE_KV_EVENTS=ON && make -j`           |
| Start subscriber           | `python3 kv_event_sub.py --endpoint tcp://127.0.0.1:5557` |
| Start MetaService (binary) | `MMC_META_CONFIG_PATH=mmc-meta.conf mmc_daemon`           |
| Start MetaService (Python) | `MetaService.setup(cfg); MetaService.main()`              |
| Check KV event status      | `curl http://127.0.0.1:8000/kv_events/status`             |

## Troubleshooting

| Symptom                                                                           | Fix                                                                                                                     |
| --------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------- |
| No events received                                                                | Verify `kv_events.enable = true` in mmc-meta.conf **and** `MMC_ENABLE_KV_EVENTS=ON` at build time                       |
| Connection refused on subscriber                                                  | Check `kv_events.endpoint` matches subscriber `--endpoint`; ensure MetaService is running                               |
| `stored` events missing under load                                                | `stored` is best-effort; increase `kv_events.queue_capacity` or check `snapshot_required` in `/kv_events/status`        |
| Build error: `MMC_ENABLE_KV_EVENTS=ON but 3rdparty kv_events deps not configured` | Ensure `3rdparty/msgpack-c` and `3rdparty/libzmq` submodules are checked out: `git submodule update --init --recursive` |





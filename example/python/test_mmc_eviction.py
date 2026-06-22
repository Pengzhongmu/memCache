#!/usr/bin/env python3
# coding=utf-8


"""
README:
1. If you did not start meta server, this script can start meta server itself, by turning on START_META flag.
2. This script uses default port: META_SERVICE_PORT, CONFIG_STORE_PORT, METRICS_PORT. If you 
    use alternative ports, please make change accordingly.
"""

import multiprocessing
import sys
import time

import acl
from memcache_hybrid import DistributedObjectStore, LocalConfig, MetaConfig, MetaService

START_META = True

META_HOST = "127.0.0.1"
META_SERVICE_PORT = 5000
CONFIG_STORE_PORT = 6000
METRICS_PORT = 8000

# The following specs should make 6 evictions.
# Please do not make change to following parameters, or eviction may not happen.
DRAM_SIZE = "64MB"
HBM_SIZE = "0MB"
EVICTION_HIGH_PCT = 80
EVICTION_LOW_PCT = 60
BLOCK_SIZE = 1024 * 1024  # 1MB per key
NUM_BLOCKS_BEFORE_EVICT = 100


def start_meta_service():
    config = MetaConfig()
    config.meta_service_url = f"tcp://{META_HOST}:{META_SERVICE_PORT}"
    config.config_store_url = f"tcp://{META_HOST}:{CONFIG_STORE_PORT}"
    config.metrics_url = f"http://{META_HOST}:{METRICS_PORT}"
    config.evict_threshold_high = EVICTION_HIGH_PCT
    config.evict_threshold_low = EVICTION_LOW_PCT
    try:
        assert MetaService.setup(config) == 0, "setup meta config failed"
        MetaService.main()
    except Exception as e:
        print(f"MetaService error: {e}")


def main():
    if START_META:
        proc = multiprocessing.Process(target=start_meta_service)
        proc.start()
        print(f"MetaService started, PID: {proc.pid}")
        time.sleep(3)

    acl.init()
    count, ret = acl.rt.get_device_count()
    print(f"Device count: {count}")
    ret = acl.rt.set_device(count - 1)
    print(f"set_device returned: {ret}")

    config = LocalConfig()
    config.meta_service_url = f"tcp://{META_HOST}:{META_SERVICE_PORT}"
    config.config_store_url = f"tcp://{META_HOST}:{CONFIG_STORE_PORT}"
    config.protocol = "host_tcp"
    config.dram_size = DRAM_SIZE
    config.hbm_size = HBM_SIZE
    config.max_dram_size = DRAM_SIZE
    config.max_hbm_size = HBM_SIZE
    print(f"LocalConfig: dram={DRAM_SIZE}, hbm={HBM_SIZE}")

    store = DistributedObjectStore()
    res = store.setup(config)
    if res != 0:
        print(f"setup failed: {res}")
        _cleanup(proc)
        return
    res = store.init(count - 1)
    if res != 0:
        print(f"init failed: {res}")
        _cleanup(proc)
        return
    print("LocalService initialized successfully")

    data = bytes(BLOCK_SIZE)
    put_count = 0
    evicted_keys = set()
    existing_keys = set()

    print(f"\nWriting {BLOCK_SIZE // (1024*1024)}MB blocks until eviction triggers...")
    print(f"Eviction thresholds: high={EVICTION_HIGH_PCT}%, low={EVICTION_LOW_PCT}%\n")

    try:
        for i in range(NUM_BLOCKS_BEFORE_EVICT):
            key = f"kv_block_{i:04d}"
            res = store.put(key, data)
            if res != 0:
                print(f"  [{i}] put '{key}' FAILED (res={res})")
                break
            put_count += 1
            existing_keys.add(key)

            if i % 5 == 0:
                print(f"  [{i}] put '{key}' OK  (total put: {put_count})")

            if i > 0 and i % 10 == 0:
                evicted = _check_eviction(store, existing_keys)
                if evicted:
                    evicted_keys.update(evicted)
                    existing_keys -= evicted
                    print(f"\n  *** EVICTION DETECTED at put #{i}! ***")
                    print(f"  *** Evicted {len(evicted)} key(s): {sorted(evicted)[:5]}... ***")
                    print(f"  *** Total evicted so far: {len(evicted_keys)} ***\n")
                    break

        print(f"\n{'='*60}")
        print(f"Summary:")
        print(f"  Total put attempts:  {put_count}")
        print(f"  Keys still existing: {len(existing_keys)}")
        print(f"  Keys evicted:        {len(evicted_keys)}")
        print(f"  DRAM pool size:      {DRAM_SIZE}")
        print(f"  Block size:          {BLOCK_SIZE} bytes")
        print(f"  Approx data written: {put_count * BLOCK_SIZE / (1024*1024):.1f} MB")
        print(f"{'='*60}")

    except KeyboardInterrupt:
        print("\nInterrupted by user")
    finally:
        store.close()
        print("LocalService closed")
        if START_META:
            _cleanup(proc)


def _check_eviction(store, keys):
    evicted = set()
    for key in keys:
        exists = store.is_exist(key)
        if exists == 0:
            evicted.add(key)
    return evicted


def _cleanup(proc):
    if proc.is_alive():
        print("Terminating MetaService...")
        proc.terminate()
        proc.join(timeout=3)
        if proc.is_alive():
            proc.kill()
            proc.join()
        print("MetaService terminated")


if __name__ == "__main__":
    main()

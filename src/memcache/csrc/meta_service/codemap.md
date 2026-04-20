# src/memcache/csrc/meta_service/

## Responsibility
Metadata/control-plane subsystem for MemCache_Hybrid. It owns key lifecycle management, blob placement, eviction, rebuild, HA backup, and service bootstrapping. The folder bridges client requests (network, HTTP, Python) to the metadata store and the underlying blob allocators.

## Design Patterns

- Singleton-style process entrypoint: `MmcMetaServiceProcess::getInstance()`.
- Service/facade split: `MmcMetaService` owns lifecycle and wiring, `MmcMetaMgrProxy` exposes request-oriented APIs, and `MmcMetaManager` holds the core metadata logic.
- Factory-based backends: `MMCMetaBackUpMgrFactory`, `MmcUbsIoProxyFactory`, and `MmcMetaContainer::Create(...)` hide concrete implementations.
- Strategy + LRU: `MmcLocalityStrategy` selects placement, while `MmcMetaContainerLRU` tracks per-media LRU lists and eviction order.
- RAII + reference-counted objects (`MmcRef` / `MmcReferable`) are used across managers, servers, and allocators.

## Data & Control Flow

1. `MmcMetaServiceProcess` loads/validates config, initializes logging/ptracer, optionally starts leader election, then starts `MmcMetaService` and the REST `MmcHttpServer`.
2. `MmcMetaService::Start()` brings up `MetaNetServer`, HA backup manager, optional UBS IO proxy, `MmcMetaMgrProxy`, and the config store client.
3. `MetaNetServer` binds request handlers for alloc/get/update/remove/exist/query and mount/unmount messages; it forwards each RPC to `MmcMetaMgrProxy`.
4. `MmcMetaMgrProxy` translates request structs into `MmcMetaManager` calls and applies UBS fallbacks for remove/exist/query when enabled.
5. `MmcMetaManager` performs the actual state transitions:
   - `Alloc()` → global allocator picks blobs, blobs enter `ALLOCATED`, object metadata is inserted into the LRU container.
   - `Get()` → metadata is promoted in LRU and returned blob(s) are marked `MMC_READ_START`.
   - `UpdateState()` → blob state advances on write/read completion; write failure removes the key.
   - `Remove()` / `RemoveAll()` → metadata is erased and blobs are released asynchronously through the thread pool.
   - `CheckAndEvict()` → global memory pressure triggers LRU eviction, which may move blobs down a tier or delete the key.
   - `Mount()` / `Unmount()` / `RebuildMeta()` → allocator state is rebuilt from persisted blob maps after BM registration.
6. `MmcBlobAllocator` manages free/used ranges per rank/media; `MmcGlobalAllocator` aggregates allocators and delegates placement to `MmcLocalityStrategy`.
7. `MMCMetaBackUpMgrDefault` batches metadata add/remove operations and replicates them back through `MetaNetServer::SyncCall()` for HA recovery.

## Integration Points

- **Entities / metadata model:** `MmcMemObjMeta`, `MmcMemBlob`, `MmcMemBlobDesc`, `MmcLocation`, `AllocOptions`, `MemObjQueryInfo`, and blob filters drive the stored object state.
- **Network/RPC:** `MetaNetServer` uses `NetEngine` message handlers; it also exposes `SyncCall()` for backup replication and blob-copy paths.
- **HA / failover:** `MmcMetaServiceProcess` can start leader election; `MMCMetaBackUpMgrDefault` replays metadata changes to the selected BM rank.
- **Config:** `MetaServiceConfig`/`mmc_meta_service_config_t` provide discovery URL, HTTP URL, TLS, log, eviction, HA, and UBS flags; config store access is initialized during service startup.
- **REST / Python:** `MmcHttpServer` exposes `/health`, `/get_all_keys`, `/query_key`, `/get_all_segments`, `/metrics`, `/metrics/summary`, and `/metrics/ptracer`; `MmcMetaServiceProcess::MainForPython()` runs under an embedded Python interpreter.
- **Storage / allocation:** `MmcGlobalAllocator` and `MmcBlobAllocator` manage rank/media capacity, rebuild from persisted blob maps, and enforce unmount safety when space is still in use.

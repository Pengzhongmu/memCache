# src/memcache/csrc/local_service/

## Responsibility

Local-service data plane for MemCache. It boots and tears down the local Big Memory (BM) runtime, optionally enables UBS I/O, and bridges local blob movement with the meta service so a rank can register its memory, rebuild state after restart, and execute blob copy/update callbacks.

## Design Patterns

- Interface + default implementation: `MmcLocalService` defines the service contract, while `MmcLocalServiceDefault` in `mmc_local_service_default.h/.cpp` provides the concrete startup/shutdown flow used by `mmcs_local_service_start()`.
- Proxy/factory wrappers around underlay APIs: `MmcBmProxy` / `MmcBmProxyFactory` wrap BM lifecycle and copy operations; `MmcUbsIoProxy` / `MmcUbsIoProxyFactory` wrap UBS object storage access.
- Singleton-style shared instances keyed by name (`"bmProxyDefault"`, `"ubsIoProxyDefault"`) let local service, meta service, and client code share the same underlying proxy objects.
- Guarded lifecycle/state flags (`started_`, mutexes, `pid_`) prevent double-start, unsafe teardown, and stale cross-process meta client access.

## Data & Control Flow

- `mmcs_local_service_start()` in `mmc_service.cpp` allocates `MmcLocalServiceDefault`, then `Start()` copies `mmc_local_service_config_t` into `options_`, configures logging, and initializes BM via `InitBm()`.
- `InitBm()` builds `mmc_bm_init_config_t` / `mmc_bm_create_config_t`, calls `MmcBmProxyFactory::GetInstance("bmProxyDefault")`, then `MmcBmProxy::InitBm()` to create/join the shared-memory segment and capture rank, GVA, and capacity.
- If `ubsIoEnable` is set, `InitUbsIo()` acquires `MmcUbsIoProxy` and initializes the DFC-backed UBS client.
- `Start()` creates the meta network client (`MetaNetClientFactory`) and registers retry handlers so the meta layer can re-register BM, replay backup updates, and copy blobs through this local service.
- `RegisterBm()` sends BM rank/capacity metadata plus batched `blobMap_` rebuild payloads to the meta service using `SyncCallMeta()`; `DestroyBm()` sends the unregister path before tearing down BM.
- `UpdateMetaBackup()` maintains an in-memory `blobMap_` of `MmcMemBlobDesc` entries using op codes (`0` add, `1` remove) for replay/recovery.
- `CopyBlob()` is the local transfer fast path: if the destination is `MEDIA_SSD`, it uses `MmcUbsIoProxy::Put()` to persist the source blob; otherwise it uses `MmcBmProxy::Copy()` for BM-to-BM transfer.

## Integration Points

- Under APIs: `src/memcache/csrc/under_api/mf_smem/*` provides the dynamically loaded BM symbols used by `MmcBmProxy`; `src/memcache/csrc/under_api/ubs_io/*` provides DFC-backed UBS I/O used by `MmcUbsIoProxy`.
- Entities: `MmcMemBlobDesc` (from `entities/`) is the common blob descriptor passed between local service, meta service, backup replay, and copy logic.
- Meta service: `MmcMetaNetClient` is used from `MmcLocalServiceDefault` to register BM and send replay/copy requests; `MmcMetaService`, `MmcMetaMgrProxy`, and `MmcMetaManager` consume the registration and rebuild callbacks.
- Higher-level entry points: `mmc_service.cpp` exposes `mmcs_local_service_start/stop`; `mmc_client_default.cpp` also instantiates the same BM/UBS proxies for client-side transfers, so this folder shares its infrastructure with client and meta paths.
- Configuration: `mmc_configuration.h` populates `mmc_local_service_config_t` (discovery URL, BM URLs, protocol, sizes, TLS, UBS I/O enable) that drives this service's startup behavior.

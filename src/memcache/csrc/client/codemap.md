# src/memcache/csrc/client/

## Responsibility

This folder implements the client-side runtime for MemCache_Hybrid. It turns the public C APIs in `src/memcache/csrc/mmc_client.cpp` (`mmcc_init`, `mmcc_put`, `mmcc_get`, `mmcc_batch_put`, `mmcc_batch_get`, `mmcc_query`, `mmcc_remove`, `mmcc_exist`, buffer register/unregister, and `mmcc_local_service_id`) into higher-level client behavior that talks to the meta service and local memory backends.

Key pieces:
- `MmcClientDefault` in `mmc_client_default.h/.cpp`: main client facade and singleton handler.
- `MetaNetClient` in `mmc_meta_net_client.h/.cpp`: meta-plane RPC client over `NetEngine`.
- `DlAclApi` in `dl_acl_api.h/.cpp`: late-bound ACL runtime symbols used when UBS IO is enabled.

## Design Patterns

- Singleton-ish client handler: `MmcClientDefault::RegisterInstance() / GetInstance() / UnregisterInstance()` manage the process-wide client object used by the C API.
- Factory/cache pattern: `MetaNetClientFactory::GetInstance()` reuses meta-network clients by `(serverUrl + inputName)`.
- Thin public API wrapper: `mmc_client.cpp` validates inputs and forwards to `MmcClientDefault`.
- RPC/request-response pattern: client methods build typed requests (`AllocRequest`, `GetRequest`, `BatchPutRequest`, `QueryRequest`, etc.) and send them via `MetaNetClient::SyncCall()`.
- Hybrid fast path/fallback: data movement is split between `MmcBmProxy` for BM-backed copies and `MmcUbsIoProxy` for UBS IO / HBM fallback.
- Async update offload: write completion state is updated through a thread pool (`AsyncUpdateState()` -> `SyncUpdateState()`).

## Data & Control Flow

1. `mmcc_init()` calls `MmcClientDefault::RegisterInstance()` then `MmcClientDefault::Start()`.
2. `Start()` resolves `MmcBmProxy` and `MmcUbsIoProxy` factories, optionally loads ACL symbols via `DlAclApi::LoadLibrary()` when `ubsIoEnable` is set, creates thread pools, and creates/starts a `MetaNetClient` with `MetaNetClientFactory::GetInstance()`.
3. Public ops flow through `MmcClientDefault`:
   - `Put()` / `BatchPut()` call `MetaNetClient::SyncCall()` to allocate blobs, then copy data with `MmcBmProxy::BatchPut()` / `BatchDataPut()`, then send `BatchUpdateRequest` back to meta via `SyncUpdateState()`.
   - `Get()` / `BatchGet()` call meta first to locate blobs. They then fetch from `MmcBmProxy::BatchGet()` / `BatchDataGet()`. If UBS IO is enabled and meta returns no blob, `Get()` can pull from `MmcUbsIoProxy::Get()`, re-store via `Put()`, and re-query meta.
   - `Remove()`, `BatchRemove()`, `RemoveAll()`, `IsExist()`, `BatchIsExist()`, `Query()`, `BatchQuery()` are meta-only requests sent through `MetaNetClient::SyncCall()`.
   - `RegisterBuffer()` / `UnRegisterBuffer()` delegate to `MmcBmProxy`.
4. `MetaNetClient` wraps `NetEngine` request handling: it registers client-side handlers for incoming meta messages (`LM_PING_REQ`, `LM_META_REPLICATE_REQ`, `LM_BLOB_COPY_REQ`) and answers link-break events by reconnecting to the index peer.
5. Batch data copy is chunked and optionally aggregated (`aggregateIO_`, `aggregateNum_`), then executed on read/write thread pools. `WaitFeatures()` folds per-chunk futures back into per-key batch results.

## Integration Points

- **Public API entry**: `src/memcache/include/mmc_client.h` -> `src/memcache/csrc/mmc_client.cpp` -> `MmcClientDefault`.
- **Configuration**: `mmc_configuration.h::GetClientConfig()` fills `mmc_client_config_t`, including `discoveryURL`, thread counts, retry timeout, `aggregateIO`, `ubsIoEnable`, and protocol string.
- **Meta network**: `MetaNetClient` uses `NetEngine`, `NetEngineOptions`, and typed request/response messages from `mmc_msg_client_meta.h`.
- **Local/BM data plane**: `MmcBmProxy` provides `BatchPut`, `BatchGet`, `BatchDataPut`, `BatchDataGet`, and buffer registration.
- **UBS IO fallback**: `MmcUbsIoProxy` provides `Get()` and `BatchGetWithHBM()` for alternate reads when BM/meta paths do not yield a blob.
- **Runtime ACL loading**: `DlAclApi::LoadLibrary()` loads `libascendcl.so` from `ASCEND_HOME_PATH/lib64` when UBS IO is enabled.
- **Local service coordination**: client-side startup assumes the local service side (`mmc_service.cpp` / `mmcs_local_service_start`) has created the BM environment the client attaches to.

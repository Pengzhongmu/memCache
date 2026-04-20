# src/memcache/csrc/under_api/

## Responsibility

This directory is the abstraction boundary above lower-level memory/I/O backends. It hides dynamic library loading and backend-specific C APIs behind stable C++ facades so upper layers can use memory and object-store operations without depending on vendor libraries directly.

Child folders:
- `mf_smem/`: wrapper around the shared-memory / Big Memory backend (`libmf_smem.so`).
- `ubs_io/`: wrapper around the UBS/DfC object I/O backend (`libdfc_client.so`).

## Design Patterns

- Dynamic library adapter: both submodules resolve symbols at runtime and cache function pointers.
- Facade: `MFSmemApi` and `DlDfcApi` expose narrow static interfaces to the rest of the codebase.
- Proxy/bridge: `MmcUbsIoProxy` converts higher-level key/value operations into backend DfC calls.
- Singleton-like factory: `MmcUbsIoProxyFactory` reuses named proxy instances guarded by a mutex.
- C-compatible boundary: `smem_bm_def.h` packages opaque handles, enums, and config structs for consumption from C and C++.

## Data & Control Flow

1. Higher layers call the C++ wrappers instead of backend libraries directly.
2. `MFSmemApi::LoadLibrary()` / `DlDfcApi::LoadLibrary()` open the shared objects, resolve symbols, and store them in static function pointers.
3. Calls such as `SmemBmInit`, `SmemBmCreate`, `DfcPut`, `DfcBatchGet`, etc. forward parameters through those pointers to the backend implementation.
4. `MmcUbsIoProxy` owns lifecycle state (`started_`) and serializes init/destroy with a mutex while translating batch arguments into pointer arrays and result buffers.
5. Error handling is mostly pass-through: wrappers validate initialization and parameters, then return backend `Result`/status codes.

## Integration Points

`mf_smem/` is consumed by `mmc_bm_proxy`, `mmcache_store`, `mmc_configuration`, `mmc_smem_bm_helper`, `python_wrapper/pymmc.cpp`, and higher-level client/local/meta services through the shared-memory API.

`ubs_io/` is consumed by `mmc_client_default`, `mmc_local_service_default`, `mmc_meta_service`, and related meta-manager/proxy layers to perform key-value storage I/O, including batch put/get/exist/delete and HBM-backed batch retrieval.

Both subfolders isolate upper modules from backend library names, symbol names, and lifecycle details, so higher layers only see stable C++ entry points.

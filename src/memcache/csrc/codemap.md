# src/memcache/csrc/

## Responsibility

Native C++ implementation root for MemCache_Hybrid. It provides the public process and client/service entrypoints, owns the object-store bridge used by Python, and wires together configuration, logging, transport, metadata, local BM runtime, HA, and backend adapters into one runtime.

## Design Patterns

- Layered facades over subsystems: `mmc.cpp`, `mmc_client.cpp`, `mmc_service.cpp`, and `mmcache_store.cpp` expose the top-level native APIs while delegating to client, service, and store internals.
- Singleton / process-global lifecycle guards are used for one-time setup, init, and teardown of shared runtime state.
- Factory and proxy style wrappers hide concrete implementations behind stable interfaces for client, local service, meta service, transport, and backend access.
- RPC/message based control flow: net/proto layers carry request-response traffic between client, meta service, and local service.
- Adapter/bridge layers isolate vendor or backend libraries (`under_api/`) from the higher-level MemCache logic.
- Resource cleanup is centralized so abnormal termination can unwind registered store/runtime instances safely.

## Data & Control Flow

1. Process bootstrap starts in `mmc.cpp` (`mmc_setup`, `mmc_init`, `mmc_uninit`), which loads configuration, sets logging, optionally starts the local service, and then starts the client runtime.
2. Client-facing calls enter through `mmc_client.cpp`; validation is done at the C API boundary and then operations are forwarded into the client singleton and its meta/network/data-plane helpers.
3. `mmc_service.cpp` exposes the native start/stop hooks for meta and local services, constructing the concrete service objects and handing their lifecycle back to the caller.
4. `mmcache_store.cpp` adapts the native APIs to the object-store abstraction used by Python and higher-level consumers, translating buffer/layout requests into `mmcc_*` calls and mapping results back to store semantics.
5. The surrounding subsystems split the work: `config/` normalizes startup configuration, `client/` handles request execution and blob movement, `local_service/` manages BM runtime setup and replication callbacks, `meta_service/` owns metadata and placement, `net/` and `proto/` provide RPC transport and wire messages, `entities/` model object/blob state, and `under_api/` connects to shared-memory and UBS backends.
6. Shutdown flows reverse startup: store and service wrappers tear down native runtimes, unregister resources, and stop the client/local service state in a coordinated order.

## Integration Points

- Top-level native entry files: `mmc.cpp`, `mmc_client.cpp`, `mmc_service.cpp`, and `mmcache_store.cpp`.
- Build wiring: `CMakeLists.txt` assembles this folder plus `common/`, `config/`, `client/`, `local_service/`, `entities/`, `ha/`, `meta_service/`, `net/`, `proto/`, `under_api/`, and `log/` into the native libraries.
- Service/runtime consumers: `daemon/` provides the executable entrypoint, while `python_wrapper/` binds `MmcacheStore` and service objects into the Python extension.
- Backend dependencies: `under_api/mf_smem/` supplies shared-memory/BM access and `under_api/ubs_io/` supplies UBS I/O integration.
- Cross-cutting support: `common/` provides shared types, logging, thread pool, and error helpers; `log/` handles process logging; `ha/` adds leader election for meta-service high availability.

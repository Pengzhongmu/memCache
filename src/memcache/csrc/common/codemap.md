# src/memcache/csrc/common/

## Responsibility
Shared support layer for the C++ core: logging, error propagation, reference counting, locks, thread pool, env/config bootstrap, type aliases/enums, monotonic time, URL/IP parsing, and small protocol/adaptor helpers. This is mostly utility/support code rather than a behavioral subsystem.

## Design Patterns

- Header-first utility library with a few small `.cpp` support files (`mmc_env.cpp`, `mmc_last_error.cpp`).
- Macro-based logging/error helpers in `mmc_define.h` and `mmc_logger.h` (`MMC_LOG_*`, `MMC_VALIDATE_*`, `MMC_ASSERT_*`).
- Thread-local last-error storage in `MmcLastError`.
- Lightweight intrusive reference counting via `MmcReferable`/`MmcRef`.
- RAII lock wrappers (`Lock`/`Locker`, `ReadLock`/`WriteLock`) around mutex/read-write primitives.
- Singleton-style service objects where needed (`MmcOutLogger::Instance()`, `IpAddressParserMgr::getInstance()`).

## Data & Control Flow

- `mmc_common_includes.h` aggregates the common primitives used by many higher-level headers.
- `mmc_define.h` centralizes error/logging macros; failures typically set `MmcLastError`, emit a log, and return an `MMC_*` code.
- `mmc_functions.h` provides filesystem/environment helpers (`Realpath`, `LibraryRealPath`, `ValidatePathNotSymlink`, `SafeGetEnv`) and is used by env/bootstrap code.
- `mmc_env.cpp` initializes exported config strings from environment variables (`SafeGetEnv` on `MMC_META_CONFIG_PATH`, `MMC_LOCAL_CONFIG_PATH`, `META_POD_NAME`, `META_NAMESPACE`, `META_LEASE_NAME`).
- `mmc_types.h` defines shared error codes, media types, operation-id helpers, buffer utilities, and `MmcBufferArray`; higher-level modules pass these values through client, meta, net, config, and entity layers.
- `mmc_thread_pool.h` owns worker lifecycle and task queuing; `MmcThreadPoolPtr` uses `MmcRef` for shared ownership.
- `mmc_ip_validator.h` parses URL/host/port strings, resolves sockaddr storage, and caches parsers per URL/port.
- `mmc_smem_bm_helper.h` translates MemFabric/SMEM config values into shared-memory backend enums/structs.
- `mmc_montotonic.h` exposes monotonic time helpers used by entity/lease logic.

## Integration Points

- Core consumers include `proto/mmc_msg_base.h`, `proto/mmc_msg_packer.h`, `net/*`, `local_service/*`, `meta_service/*`, `config/*`, `entities/*`, `client/*`, and `under_api/*` via `mmc_common_includes.h`, `mmc_types.h`, `mmc_logger.h`, `mmc_ref.h`, and lock headers.
- `mmc_thread_pool.h` is directly depended on by `net/acc_links_impl/mmc_net_engine_acc.h`, `meta_service/mmc_meta_manager.h`, and `client/mmc_client_default.h`.
- `mmc_spinlock.h` and `mmc_read_write_lock.h` are used by allocator/lookup/meta code for synchronization.
- `mmc_last_error.h` is paired with `mmc_define.h` and consumed by config and error-handling paths.
- `mmc_env.h/.cpp` provides process-level config wiring for modules that need deployment metadata.
- `mmc_ptracer.h` bridges production and UT tracing headers.
- `mmc_version.h` exposes build/version metadata for external API/build reporting.

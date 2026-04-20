# src/memcache/include/

## Responsibility

This directory defines the public MemCache_Hybrid API surface. It exposes the
core C entry points for process/service lifecycle, client operations, and
shared configuration/data types that callers use to initialize, connect, and
operate the cache system.

Key headers:
- `mmc_def.h`: shared structs, handles, buffer/layout types, constants, and
  batch/replication options used across all APIs.
- `mmc.h`: top-level setup/init/uninit entry points plus default-config and
  config-to-string helpers.
- `mmc_client.h`: client CRUD/batch/buffer-registration APIs.
- `mmc_service.h`: meta-service and local-service start/stop APIs.
- `cpp/mmcache.h`: C++ `ock::mmc::ObjectStore` abstraction and helper types
  for higher-level callers.

## Design Patterns

The public surface is layered:
- Plain C APIs wrapped in `extern "C"` for ABI-stable entry points.
- POD-style config structs for cross-language interoperability.
- Singleton-style process bootstrap for `mmc_setup()` / `mmc_init()` and the
  client service objects they activate.
- C++ adapter layer (`ObjectStore`) that maps a virtual interface to the same
  underlying C/runtime behavior.
- Default-config factory helpers for common bootstrap paths.

## Data & Control Flow

Callers typically enter through `mmc_setup()` and `mmc_init()` in `mmc.h`, or
directly through `mmcs_meta_service_start()` / `mmcs_local_service_start()` and
`mmcc_*` client calls when they need finer control. Configuration is assembled
in `local_config`, `mmc_client_config_t`, or `mmc_meta_service_config_t`, often
with `create_default_local_config()` / `create_default_meta_config()` as a base.

The public APIs validate inputs, normalize config, and hand off to the runtime
implemented under `csrc/`: `mmc.cpp` coordinates setup/init/uninit, `mmc_client.cpp`
dispatches object operations, and `mmc_service.cpp` creates/stops service
instances. Data operations then flow into `csrc/mmcache_store.cpp`, protocol
packing in `csrc/proto/`, config handling in `csrc/config/`, and the service
implementations under `csrc/meta_service/`, `csrc/local_service/`, `csrc/net/`,
`csrc/client/`, and `csrc/under_api/`.

## Integration Points

This folder is the boundary consumed by:
- C/C++ applications linking against the memcache library.
- The C++ wrapper in `csrc/mmcache_store.cpp` / `csrc/mmcache_store.h`.
- The Python bindings in `csrc/python_wrapper/pymmc.cpp`.

Downstream implementation areas in `csrc/` include:
- `csrc/mmc.cpp` for global bootstrap and default config helpers.
- `csrc/mmc_client.cpp` for client API dispatch.
- `csrc/mmc_service.cpp` for service lifecycle.
- `csrc/config/` for config parsing/validation/conversion.
- `csrc/common/`, `csrc/proto/`, `csrc/net/`, `csrc/client/`,
  `csrc/local_service/`, `csrc/meta_service/`, and `csrc/under_api/` for the
  runtime implementation behind the public API.

# src/memcache/

## Responsibility

This subtree contains the MemCache Hybrid product stack end to end: the public C/C++ API headers, the native runtime implementation, and the Python packaging/binding layer. It exposes the cache client/service interfaces, implements the backend storage and service logic, and packages the Python entrypoint that loads the native runtime and pybind11 extension.

## Design Patterns

- **Layered API surface**: `include/` defines the stable public contract, while `csrc/` holds the concrete runtime and `python/` assembles the installable distribution.
- **C ABI + C++ wrapper**: the C headers provide `extern "C"` entry points and POD config structs; `include/cpp/mmcache.h` adds the typed `ock::mmc::ObjectStore` wrapper for C++ callers.
- **Facade/bootstrap pattern**: `csrc/mmc.cpp` coordinates setup/init/uninit and default config generation, hiding the native service lifecycle behind a small entrypoint set.
- **Implementation split by concern**: client, local service, meta service, networking, protocol, config, and under-api adapters each live in dedicated `csrc/` subfolders.
- **Python thin-binding model**: `csrc/python_wrapper/` builds `_pymmc`, and `python/memcache_hybrid/` loads native `.so` artifacts, re-exports the binding surface, and packages runtime assets.

## Data & Control Flow

Callers start in `include/mmc.h`, `include/mmc_client.h`, `include/mmc_service.h`, or `include/cpp/mmcache.h`. Those APIs normalize config and dispatch into `csrc/mmc.cpp`, `csrc/mmc_client.cpp`, and `csrc/mmc_service.cpp`, which in turn drive the concrete client/store/service implementations under `csrc/common/`, `csrc/config/`, `csrc/entities/`, `csrc/net/`, `csrc/proto/`, `csrc/local_service/`, `csrc/ha/`, `csrc/client/`, and `csrc/under_api/`.

For data operations, the public client and wrapper layers convert caller buffers and options into native structs (`mmc_buffer`, `mmc_put_options`, `mmc_data_info`, `KeyInfo`, `ReplicateConfig`), then pass them into `MmcacheStore` and the client runtime. `mmc.cpp` also handles default config creation and global lifecycle state before enabling the client and optional local service.

Python flow is layered on top of the native stack: `csrc/python_wrapper/pymmc.cpp` exposes the C++/native types as `_pymmc`, and `python/memcache_hybrid/__init__.py` loads `libmf_memcache.so`, imports `_pymmc`, and re-exports the user-facing Python API. The `python/setup.py` packaging step copies those artifacts plus config/runtime files into the wheel.

## Integration Points

- **Public headers**: `include/mmc.h`, `include/mmc_client.h`, `include/mmc_service.h`, `include/mmc_def.h`, and `include/cpp/mmcache.h` are the external API surface installed for downstream C, C++, and Python consumers.
- **Native runtime**: `csrc/mmc.cpp`, `csrc/mmc_client.cpp`, `csrc/mmc_service.cpp`, `csrc/mmcache_store.cpp`, and the `csrc/*` submodules implement the actual cache client, service, protocol, configuration, logging, HA, and transport behavior.
- **Python binding bridge**: `csrc/python_wrapper/` produces `_pymmc`; `python/memcache_hybrid/` consumes it together with `libmf_memcache.so` and package data; `python/setup.py` packages the final distribution.
- **Subtree relationship**: `include/` defines what callers see, `csrc/` defines how the system works, and `python/` packages a Python-facing façade over the same native implementation.

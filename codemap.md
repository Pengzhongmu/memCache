# Repository Atlas: memcache

## Responsibility

MemCache is a high-performance distributed key-value cache for LLM and GR inference workloads. The repository builds a native C++ runtime around two core roles—`MetaService` for cluster metadata/control-plane management and `LocalService` for local memory/data-plane work—then exposes that runtime through public C/C++ headers and a Python package.

## System Entry Points

- `CMakeLists.txt`: root build entrypoint; sets project version/options, wires third-party dependencies, and includes `src/`.
- `VERSION`: semantic version source consumed by CMake and packaging.
- `config/mmc-meta.conf`: runtime template for `MetaService`.
- `config/mmc-local.conf`: runtime template for `LocalService` and client-side local runtime settings.
- `src/CMakeLists.txt`: source-tree handoff into `src/memcache/csrc`.
- `src/memcache/include/`: public C/C++ API surface used by applications.
- `src/memcache/csrc/daemon/mmc_daemon.cpp`: native daemon startup path for the meta-service process.
- `src/memcache/python/setup.py`: Python packaging entrypoint for `memcache_hybrid`.

## Repository Directory Map

| Directory | Responsibility Summary | Detailed Map |
|---|---|---|
| `config/` | Runtime config templates for MetaService and LocalService, covering startup, logging, HA, protocol, sizing, and TLS settings. | [View Map](config/codemap.md) |
| `src/` | Top-level build entrypoint that assembles the memcache library, daemon, and optional Python bindings. | [View Map](src/codemap.md) |
| `src/memcache/` | End-to-end MemCache product tree: public headers, native runtime, and Python packaging/bindings. | [View Map](src/memcache/codemap.md) |
| `src/memcache/include/` | Public C API surface for lifecycle, client ops, and shared config/data types. | [View Map](src/memcache/include/codemap.md) |
| `src/memcache/include/cpp/` | Public C++ wrapper layer exposing `ock::mmc::ObjectStore` and typed helpers. | [View Map](src/memcache/include/cpp/codemap.md) |
| `src/memcache/csrc/` | Native C++ runtime root wiring config, logging, transport, metadata, local BM runtime, HA, and backend adapters. | [View Map](src/memcache/csrc/codemap.md) |
| `src/memcache/csrc/client/` | Client-side runtime that turns public APIs into meta-service requests and local backend data movement. | [View Map](src/memcache/csrc/client/codemap.md) |
| `src/memcache/csrc/common/` | Shared utility layer for logging, errors, refcounting, locks, thread pools, env/bootstrap, and parsing helpers. | [View Map](src/memcache/csrc/common/codemap.md) |
| `src/memcache/csrc/config/` | Config ingestion layer that parses, validates, converts, and exports typed runtime configs. | [View Map](src/memcache/csrc/config/codemap.md) |
| `src/memcache/csrc/daemon/` | Thin executable wrapper for the meta-service daemon process and its lifecycle. | [View Map](src/memcache/csrc/daemon/codemap.md) |
| `src/memcache/csrc/entities/` | Metadata entity/state layer modeling blobs, object metadata, leases, and lookup maps. | [View Map](src/memcache/csrc/entities/codemap.md) |
| `src/memcache/csrc/ha/` | Meta-service high-availability layer for leader election and role transitions. | [View Map](src/memcache/csrc/ha/codemap.md) |
| `src/memcache/csrc/local_service/` | Local-service data plane that boots BM/UBS I/O, registers memory, and handles blob copy/rebuild callbacks. | [View Map](src/memcache/csrc/local_service/codemap.md) |
| `src/memcache/csrc/log/` | Logging facade that wraps `spdlog` behind C/C++ entrypoints and lifecycle helpers. | [View Map](src/memcache/csrc/log/codemap.md) |
| `src/memcache/csrc/meta_service/` | Metadata/control-plane subsystem for placement, eviction, rebuild, HA backup, and service bootstrapping. | [View Map](src/memcache/csrc/meta_service/codemap.md) |
| `src/memcache/csrc/net/` | Transport orchestration layer for RPC/IPC connections, request dispatch, and reply routing. | [View Map](src/memcache/csrc/net/codemap.md) |
| `src/memcache/csrc/net/acc_links_impl/` | Accelerator-backed concrete network engine, link, context, and wait/seq-no implementation. | [View Map](src/memcache/csrc/net/acc_links_impl/codemap.md) |
| `src/memcache/csrc/proto/` | Wire-format message layer for metadata traffic, request/response structs, and pack/unpack logic. | [View Map](src/memcache/csrc/proto/codemap.md) |
| `src/memcache/csrc/python_wrapper/` | pybind11 binding layer that builds `_pymmc` and exposes native APIs to Python. | [View Map](src/memcache/csrc/python_wrapper/codemap.md) |
| `src/memcache/csrc/under_api/` | Abstraction boundary over lower-level memory/I/O backends via stable C++ facades. | [View Map](src/memcache/csrc/under_api/codemap.md) |
| `src/memcache/csrc/under_api/mf_smem/` | Runtime-loaded shared-memory backend ABI and adapter for `libmf_smem.so`. | [View Map](src/memcache/csrc/under_api/mf_smem/codemap.md) |
| `src/memcache/csrc/under_api/ubs_io/` | Runtime-loaded UBS/DFC I/O adapter for SSD-backed storage operations. | [View Map](src/memcache/csrc/under_api/ubs_io/codemap.md) |
| `src/memcache/python/` | Python packaging entrypoint that bundles the native runtime into the `memcache_hybrid` distribution. | [View Map](src/memcache/python/codemap.md) |
| `src/memcache/python/memcache_hybrid/` | Python-facing runtime package that bootstraps native libs, re-exports the API, and includes leader-election helpers. | [View Map](src/memcache/python/memcache_hybrid/codemap.md) |

## Design

- Layered architecture: public headers in `src/memcache/include/` define the stable API boundary, `src/memcache/csrc/` implements the native runtime, and `src/memcache/python/` packages the same runtime for Python.
- Split control plane and data plane: `meta_service/` owns cluster metadata, placement, and HA-facing state transitions, while `local_service/` and `under_api/` own local memory pools and storage backends.
- Adapter-heavy integration: network transports, shared-memory backends, UBS/DFC I/O, logging, and Python bindings are all isolated behind façade or adapter layers so external dependencies do not leak into the public API.
- Build-time composition: the root `CMakeLists.txt` enables optional Python, tests, tracing, and packaging while always routing production implementation through `src/`.

## Flow

1. Operators or embedding applications start from `config/*.conf` and the public APIs in `src/memcache/include/`, or from the daemon/Python entrypoints.
2. Configuration is parsed and normalized by `src/memcache/csrc/config/`, then bootstrap paths in `src/memcache/csrc/mmc.cpp`, `mmc_service.cpp`, and `mmc_client.cpp` initialize process-wide runtime state.
3. `MetaService` startup flows through `src/memcache/csrc/daemon/`, `meta_service/`, and `ha/` to establish metadata management, placement, rebuild logic, and leader-election behavior.
4. Client operations enter through the public C/C++/Python APIs, pass through `client/`, are encoded by `proto/`, routed by `net/`, and resolved against metadata managed by `meta_service/`.
5. Data placement and object/blob movement rely on `local_service/`, `entities/`, and `under_api/`, with `mf_smem/` and `ubs_io/` providing concrete shared-memory and SSD/DFC backends.
6. Python consumers load `_pymmc` from `python_wrapper/`, which bridges the native runtime into `src/memcache/python/memcache_hybrid/` for packaging and import-time bootstrap.

## Integration

- External dependencies: MemFabric-based transport/memory infrastructure via `3rdparty/memfabric_hybrid`, `spdlog` for logging, `pybind11` for Python bindings, and Kubernetes lease primitives for HA-related leader election helpers.
- Build/package outputs: native library/runtime from `src/memcache/csrc/`, daemon executable from `src/memcache/csrc/daemon/`, and Python wheel content from `src/memcache/python/`.
- Cross-module chains worth reading first:
  - `config/` → `src/memcache/csrc/config/` → `src/memcache/csrc/mmc.cpp`
  - `src/memcache/include/` → `src/memcache/csrc/client/` / `meta_service/` / `local_service/`
  - `src/memcache/csrc/net/` → `src/memcache/csrc/net/acc_links_impl/`
  - `src/memcache/csrc/under_api/` → `mf_smem/` and `ubs_io/`
  - `src/memcache/csrc/python_wrapper/` → `src/memcache/python/memcache_hybrid/`

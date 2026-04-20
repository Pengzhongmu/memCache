# src/

## Responsibility

Build entrypoint for the MemCache_Hybrid source tree. `src/CMakeLists.txt` only delegates into `src/memcache/csrc`, so this folder exists to assemble the memcache library, daemon, and optional Python bindings into the overall project build.

`src/memcache/` holds the public headers and implementation tree for the memcache SDK/runtime. It is the main C++/C API surface consumed by tests, examples, and downstream users.

## Design Patterns

Layered packaging: `include/` exposes the stable API, while `csrc/` contains the implementation details. `src/memcache/csrc/CMakeLists.txt` collects sources by subsystem (`common`, `config`, `client`, `local_service`, `meta_service`, `net`, `proto`, `under_api`, etc.) into one object library, then reuses it to build both static and shared libraries (`mf_memcache`).

Factory/start-stop wrappers isolate service lifetime: `mmcs_meta_service_start/stop` and `mmcs_local_service_start/stop` hide concrete service classes behind opaque handles. Configuration helpers (`create_default_*`, `*_to_string`) centralize defaults and diagnostics.

## Data & Control Flow

Build flow starts at `src/CMakeLists.txt -> add_subdirectory(memcache/csrc)`, then `csrc` pulls in all subsystem sources and links them with shared dependencies such as `smem`, `pthread`, `acc_tcp_net_static`, and `spdlog`.

Runtime flow begins in `mmc_setup`/`mmc_init`: local configuration is loaded and validated, local-service settings are derived, the local service may be started when BM initialization is requested, and the client SDK is initialized afterward. Public API calls therefore drive both control-plane setup and data-plane access through the same initialized configuration state.

## Integration Points

This directory feeds the repository’s top-level build by producing `mf_memcache` and installing headers under the MemCache include path. It integrates with sibling subsystems in `src/memcache/csrc/*`, optional Python bindings (`BUILD_PYTHON`), and the daemon target under `src/memcache/csrc/daemon`.

At runtime it connects to the meta service, config store, network stack, logging, and shared-memory backend (`smem`/under_api) through the public API declared in `src/memcache/include/mmc.h`.

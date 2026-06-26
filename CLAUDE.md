# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Build & Test Commands

```bash
# Full build (RELEASE by default, outputs to output/memcache/)
bash script/build.sh [RELEASE|DEBUG|ASAN] [OFF|ON] [OFF|ON] [ON|OFF] [ON|OFF] [OFF|ON]
#                       mode            tests    abi     python   ptracer  incremental

# Build and create run package
bash script/build_and_pack_run.sh [--build_mode RELEASE|DEBUG|ASAN] [--build_test ON/OFF] [--incremental]

# Build and run unit tests (DEBUG mode with coverage)
bash script/run_ut.sh [gtest_filter]   # runs ./output/bin/ut/test_mmc_test --gtest_filter=<filter>

# Clean build with coverage from scratch
rm -rf build output && bash script/run_ut.sh "*"

# Python wheel build happens automatically if BUILD_PYTHON=ON (default)
```

CMake options: `BUILD_TESTS`, `BUILD_OPEN_ABI` (GLIBCXX_USE_CXX11_ABI), `BUILD_PYTHON`, `ENABLE_PTRACER`, `ENABLE_CPU_MONOTONIC`, `BUILD_GIT_COMMIT`.

## Architecture Overview

MemCache is a high-performance distributed KV cache engine for LLM inference, built on **MemFabric** (a pooled memory fabric). It provides object-based put/get/exist/remove with multi-replica support and one-copy cross-node/cross-media data access.

### Two Core Components

- **MetaService** (`src/memcache/csrc/meta_service/`) — Central memory pool manager. Runs as an independent process. Tracks all LocalService registrations, owns the global allocator (`MmcGlobalAllocator`), manages LRU eviction (`MmcMetaContainerLru`), exposes REST API + metrics via HTTP. Can run standalone or in HA mode (K8s-based multi-master with leader election in `src/memcache/csrc/ha/`).

- **LocalService** (`src/memcache/csrc/local_service/`) — Runs as a shared library loaded by application processes. Dual role: (1) client-side API for put/get operations, (2) memory provider contributing local DRAM/HBM/SSD to the global pool. Communicates with MetaService via TCP RPC.

### Key Source Layout

| Directory | Purpose |
|---|---|
| `csrc/client/` | Client-side code that talks to MetaService over the network (`MmcClientDefault`, `MmcMetaNetClient`) |
| `csrc/meta_service/` | MetaService internals: `MmcMetaService`, `MmcMetaManager` (core logic), `MmcMetaContainerLru` (LRU eviction), `MmcGlobalAllocator` (multi-rank allocation), `MmcBlobAllocator`, `MmcMetaNetServer`, `MmcHttpServer`/`MmcRestApiFacade`, `MmcMetaMetricManager` |
| `csrc/local_service/` | `MmcLocalServiceDefault` + `MmcBmProxy` (BM = buffer manager, the local memory management layer) |
| `csrc/proto/` | Wire protocol messages (`mmc_msg_client_meta.h`, `mmc_msg_base.h`, `mmc_msg_packer.h`). All RPC messages between client/local and meta. |
| `csrc/entities/` | Core data structures: `MmcMemBlob` (memory blob descriptor), `MmcBlobState`, `MmcMemObjMeta` (object metadata), `MmcMetaLeaseManager`, `MmcLookupMap` |
| `csrc/common/` | Shared utilities: error codes, lock primitives, thread pool, periodic task, logging (`MMC_LOG_*` macros), monotonic clock, types (`mmc_types.h`) |
| `csrc/ha/` | K8s leader election for MetaService HA |
| `csrc/net/` | Network abstraction layer wrapping `acc_links` transport |
| `csrc/under_api/` | Low-level wrappers for MemFabric (`mf_smem`) and UBS I/O |
| `csrc/python_wrapper/` | pybind11 C++/Python bindings |
| `include/` | Public C API headers: `mmc.h` (lifecycle), `mmc_client.h` (put/get/remove/exist), `mmc_service.h` (service start/stop), `mmc_def.h` (all struct definitions) |
| `mmcache_store.cpp` | Top-level store logic combining client + local service |

### Memory Tiering

Three media types (defined in `mmc_types.h`): **HBM** → **DRAM** → **SSD** (hierarchy from fastest/smallest to slowest/largest). Objects can be evicted downward (`MoveDown`) or promoted upward (`MoveUp`). The LRU container in `mmc_meta_container_lru.cpp` manages cross-tier eviction. SSD support is optional (`local_ssd_size = 0` disables it).

### Transport Protocols

Configured via `ock.mmc.local_service.protocol`. Options: `host_shm` (same-node shared memory), `host_rdma`/`host_urma` (cross-node RDMA), `host_tcp`, `device_rdma`/`device_urma`/`device_sdma` (NPU-direct). The `host_*` variants require the hcom library. Memory alignment varies by protocol (2MB for host, 1GB for device in A3).

### Configuration

Two config file templates in `config/`: `mmc-local.conf` (LocalService settings) and `mmc-meta.conf` (MetaService settings). Config keys use the `ock.mmc.*` namespace. Documentation at `doc/memcache_config.md`.

### Namespace & Naming

All internal C++ code lives under `namespace ock::mmc`. Public C API uses `mmc_*` / `mmcc_*` / `mmcs_*` prefixes (mmc = misc, mmcc = client, mmcs = service). Logging uses `MMC_LOG_*`, validation uses `MMC_VALIDATE_*`, error handling uses `MMC_RETURN_*` macros.

### Pre-commit

Uses clang-format (Google style with 4-space indent, 120-char column limit, Allman braces) via `.clang-format`. Python checks: ruff, pylint, bandit, codespell, typos. Configs in `pre-commit/` directory.

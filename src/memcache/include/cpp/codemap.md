# src/memcache/include/cpp/

## Responsibility

Public C++ wrapper layer for MemCache_Hybrid. `mmcache.h` exposes the user-facing API in namespace `ock::mmc`: `KeyInfo`, `ReplicateConfig`, and the abstract `ObjectStore` interface. This header is the C++ entry point for clients that want typed wrappers instead of the C API in `include/mmc.h` / `include/mmc_client.h`.

The API covers lifecycle (`Setup`, `Init`, `TearDown`), buffer registration, point and batch get/put/remove/existence operations, and key metadata queries.

## Design Patterns

* **Abstract interface + factory**: `ObjectStore` is pure virtual, and `ObjectStore::CreateObjectStore()` returns the concrete implementation (`MmcacheStore`) created in `csrc/mmcache_store.cpp`.
* **Value wrappers**: `KeyInfo` packages object metadata (`size`, `blobNum`, locations, media types) with helpers like `AddLoc`, `AddType`, and `ToString()`/`operator<<`.
* **Config DTO**: `ReplicateConfig` carries replica count and preferred local service IDs for placement policy.
* **Batch-oriented API**: the interface mirrors single-object calls with batch variants (`BatchGetInto`, `BatchPutFrom`, `BatchRemove`, `BatchIsExist`, `BatchGetKeyInfo`) to minimize round trips.

## Data & Control Flow

`ObjectStore` methods accept STL types (`std::string`, `std::vector`, `std::shared_ptr`) and raw buffer pointers, then the implementation in `csrc/mmcache_store.cpp` translates them into low-level runtime calls such as `mmc_setup`, `mmc_init`, `mmcc_register_buffer`, `mmcc_get`, `mmcc_put`, `mmcc_remove`, `mmcc_exist`, and their batch counterparts from `include/mmc_client.h`.

The `direct` parameter encodes source/target memory placement and is mapped in `MmcacheStore` to `SMEMB_COPY_*` / media types (`MEDIA_HBM`, `MEDIA_DRAM`). `ReplicateConfig` is converted to `mmc_put_options` before put operations, including validation of replica count and preferred service IDs.

`CreateObjectStore()` constructs `MmcacheStore`, which also registers itself with `ResourceTracker` in `csrc/mmcache_store.h/.cpp` so cleanup can run on signals or process exit.

## Integration Points

* `include/mmc.h`: setup/init/uninit and local configuration (`local_config`, `mmc_init_config`).
* `include/mmc_client.h`: client operations used by the implementation (`mmcc_*` APIs for get/put/remove/exist/batch and buffer registration).
* `csrc/mmcache_store.h` / `csrc/mmcache_store.cpp`: concrete `MmcacheStore` implementation behind the public wrapper.
* `csrc/python_wrapper/pymmc.h`: Python bindings reuse the same C++ wrapper types and methods.
* `example/cpp/memcache_cpp_test.cpp` and `test/ut/testcase/memcache/csrc/local_service/test_mmcache_store.cpp`: canonical consumers of this API.

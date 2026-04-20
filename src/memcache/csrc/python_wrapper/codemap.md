# src/memcache/csrc/python_wrapper/

## Responsibility

Provides the pybind11 C++ binding layer for MemCache Hybrid. This folder turns the native `mmc_shared` implementation into the `_pymmc` Python extension module, defines the Python-visible config/data objects, and exposes the object-store and meta-service entrypoints consumed by the higher-level `src/memcache/python/memcache_hybrid/` package.

## Design Patterns

`CMakeLists.txt` is the build entrypoint: it gathers the C++ sources, calls `pybind11_add_module(_pymmc ...)`, and links the extension against `mmc_shared`.

`pymmc.cpp` uses a single-module binding pattern with `PYBIND11_MODULE(_pymmc, m)`, then groups related bindings in `DefineMmcStructModule()`. It exposes thin wrappers around native types and methods, uses `py::gil_scoped_release` on blocking I/O-heavy calls, and maps Python buffers/integers to raw native pointers only at the binding edge.

`pymmc.h` centralizes the pybind11/native includes, while `mmc_helper.h` provides small conversion helpers (for example, log-level string/int translation) used by the binding code.

## Data & Control Flow

Build flow: CMake compiles the wrapper sources into `_pymmc`, which is then installed as a Python extension artifact.

Runtime flow: `src/memcache/python/memcache_hybrid/__init__.py` loads `libmf_memcache.so` with `ctypes`, imports `_pymmc`, and re-exports the public API. Inside `_pymmc`, Python config objects (`LocalConfig`, `MetaConfig`, `ReplicateConfig`) are converted into native structs/classes, then passed into `MetaService` and `DistributedObjectStore` methods. Data-heavy methods such as `put`, `get`, `batch_put_from_layers`, and `batch_get_into_layers` convert Python buffers or pointer lists into native buffers, release the GIL, call into `MmcacheStore`, and convert results back to Python bytes or plain values.

## Integration Points

* `_pymmc` is the extension module imported by `src/memcache/python/memcache_hybrid/__init__.py`.
* `DistributedObjectStore`, `MetaService`, `KeyInfo`, `LocalConfig`, `MetaConfig`, and `ReplicateConfig` are the exposed module/type bindings.
* The binding layer depends on `mmc_shared`, `mmc_meta_service_process`, `mmcache_store`, and related native headers from `src/memcache/csrc`.
* `src/memcache/python/setup.py` packages the built `_pymmc` binary together with `libmf_memcache.so` and the `memcache_hybrid` package, making this folder the C++ half of the Python distribution pipeline.

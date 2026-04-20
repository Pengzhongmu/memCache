# src/memcache/csrc/under_api/mf_smem/

## Responsibility
This folder defines the shared-memory backend ABI and the C++ adapter that loads it at runtime. `smem_bm_def.h` exposes the opaque handle `smem_bm_t`, copy/config enums, and `smem_bm_config_t` / copy payload structs used to talk to `libmf_smem.so`. `smem_bm_api.h/.cpp` wrap that ABI in `ock::mmc::MFSmemApi`, a thin dynamic-loading facade around `dlopen`/`dlsym`.

## Design Patterns

* Runtime plugin loading: `MFSmemApi::LoadLibrary()` resolves `libmf_smem.so` and populates function pointers such as `gSmemInit`, `gSmemBmInit`, `gSmemBmCreate`, and `gSmemBmCopy`.
* Thin forwarding layer: public static methods (`SmemInit`, `SmemBmInit`, `SmemBmCreate`, `SmemBmCopy`, etc.) forward directly to the loaded symbols.
* Opaque-handle C ABI: `smem_bm_t` keeps the backend internals hidden from MemCache, while `smem_bm_data_op_type` / `smem_bm_copy_type` encode transport and direction.
* Thread-safe one-time load: `gMutex` + `gLoaded` guard library initialization.

## Data & Control Flow

1. Callers prepare `smem_bm_config_t` or copy structs from `smem_bm_def.h`.
2. `MFSmemApi::LoadLibrary()` finds `libmf_smem.so`, opens it, and binds backend entry points.
3. Higher-level code initializes the runtime (`smem_init` / `smem_bm_init`), creates a `smem_bm_t`, joins the global space, then uses `smem_bm_ptr` and `smem_bm_copy` for address resolution and transfers.
4. Error reporting and logging are also delegated through the loaded backend (`smem_set_extern_logger`, `smem_set_log_level`, `smem_get_last_err_msg`).

## Integration Points

* `src/memcache/csrc/local_service/mmc_bm_proxy.cpp` uses the shared-memory backend APIs for init/create/join/copy/wait and translates MemCache create options into `smem_bm_create_option_t`.
* `src/memcache/csrc/common/mmc_smem_bm_helper.h` maps user-facing protocol strings like `host_shm` into `SMEMB_DATA_OP_HOST_SHM` and copies TLS config into `smem_tls_config`.
* `src/memcache/csrc/config/mmc_configuration.h` and `src/memcache/csrc/mmcache_store.cpp` both include `smem_bm_def.h` to validate/configure backend choices and memory sizing.
* `src/memcache/csrc/python_wrapper/pymmc.cpp` exposes the protocol list to Python bindings, including `host_shm`.
* `test/ut/testcase/memcache/csrc/under_api/mf_smem/mf_smem_api_test.cpp` exercises `MFSmemApi::LoadLibrary()` and startup behavior.
* The backend library itself is `libmf_smem.so`, provided by the `memfabric_hybrid` build under `3rdparty/memfabric_hybrid`.

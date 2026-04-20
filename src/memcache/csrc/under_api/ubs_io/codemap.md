# src/memcache/csrc/under_api/ubs_io/

## Responsibility

This folder implements the UBS/DFC I/O adapter layer for MemCache SSD-backed storage.
It hides the external `libdfc_client.so` dependency behind a small C++ API so the rest
of MemCache can use `put/get/exist/delete` and batch variants without linking against DFC
directly.

Concrete pieces:
- `mmc_ubs_io_proxy.h/cpp`: high-level adapter used by MemCache services and client code.
- `dl_dfc_api.h/cpp`: dynamic loader and function-pointer bridge for DFC symbols.

## Design Patterns

- **Adapter / facade**: `MmcUbsIoProxy` exposes MemCache-friendly methods and translates
  them into DFC calls.
- **Dynamic linking wrapper**: `DlDfcApi::LoadLibrary()` resolves DFC entry points at runtime,
  and the inline `Dfc*` methods guard against unloaded symbols.
- **Shared proxy instances**: `MmcUbsIoProxyFactory::GetInstance()` keeps named proxy objects
  in a static map guarded by a mutex.
- **Thread-safe one-time init/cleanup**: `MmcUbsIoProxy::InitUbsIo()` / `DestroyUbsIo()` and
  `DlDfcApi::LoadLibrary()` / `CleanupLibrary()` serialize state transitions with mutexes.
- **Tracing + validation**: proxy methods use `TP_TRACE_BEGIN/END` and `MMC_ASSERT_RETURN`
  before calling into DFC.

## Data & Control Flow

1. A caller obtains a proxy through `MmcUbsIoProxyFactory::GetInstance()`.
2. `MmcUbsIoProxy::InitUbsIo()` loads `libdfc_client.so` via `DlDfcApi::LoadLibrary()` and
   initializes the DFC client with `DlDfcApi::DfcClientInit(kv_worker_mode::KV_CONVERGENCE, deviceId)`.
3. CRUD methods (`Put`, `Get`, `Exist`, `Delete`, `GetLength`) validate inputs and forward to
   `DlDfcApi::DfcPut/DfcGet/DfcExist/DfcDelete/DfcGetLength`.
4. Batch paths convert `std::vector<std::string>` into `const char **` and pass result/output
   buffers to `DlDfcApi::DfcBatchPut/DfcBatchGet/DfcBatchExist/DfcBatchDelete/DfcBatchGetLength`.
5. `BatchGetWithHBM()` additionally reshapes a 2D buffer/length layout into `void***` and
   `size_t**` for `DlDfcApi::DfcBatchGetWithHBM()`, then `BatchGetFree()` releases returned
   addresses with `DlDfcApi::DfcBatchFreeAddress()`.
6. `DestroyUbsIo()` tears down the DFC library state and flips the proxy back to unstarted.

## Integration Points

Upstream consumers in this repo:
- `src/memcache/csrc/local_service/mmc_local_service_default.cpp:202-207`
  uses `MmcUbsIoProxyFactory::GetInstance("ubsIoProxyDefault")` during local service startup.
- `src/memcache/csrc/meta_service/mmc_meta_service.cpp:58-63`
  initializes UBS I/O when `options.ubsIoEnable` is set.
- `src/memcache/csrc/client/mmc_client_default.cpp:675-723`
  routes failed batch reads to `MmcUbsIoProxy::BatchGetWithHBM()`.
- `src/memcache/csrc/meta_service/mmc_meta_mgr_proxy.h`,
  `src/memcache/csrc/meta_service/mmc_meta_manager.h`
  keep proxy references for metadata-side coordination.

External integration:
- `libdfc_client.so` symbols are resolved in `dl_dfc_api.cpp`.
- `test/ut/mock/dfc/mock_dfc_api.cpp` mirrors the DFC ABI for unit tests.
- `test/ut/testcase/memcache/csrc/under_api/ubs_io/test_ubs_io_proxy.cpp`
  exercises the adapter directly.

# src/memcache/csrc/ha/

## Responsibility
This folder owns the meta-service high-availability layer: leader election, lease renewal, and leader/backup role transitions for the meta-service process. The C++ code is the runtime bridge between `MmcMetaServiceProcess` and an external coordinator (Kubernetes Lease + pod labels) implemented in Python.

## Design Patterns

`MmcMetaServiceLeaderElection` in `mmc_leader_election.h/.cpp` is a small stateful controller object. It uses:
- a two-thread model (`ElectionLoop()` + `RenewLoop()`) with `std::atomic<bool>` flags for lifecycle/state,
- pybind11 to import and call `memcache_hybrid.meta_service_leader_election.MetaServiceLeaderElection`,
- callback-style hooks (`OnStartLeading()` / `OnStopLeading()`) to isolate role-change side effects.

`mmc_leader.cpp` provides the `extern "C"` `mmc_logger(int, const char *)` bridge so the Python election helper can emit logs back into the native logging system.

## Data & Control Flow

`MmcMetaServiceProcess::MainForPython()` in `src/memcache/csrc/meta_service/mmc_meta_service_process.cpp` creates `MmcMetaServiceLeaderElection("leader_election", META_POD_NAME, META_NAMESPACE, META_LEASE_NAME)` when `config_.haEnable` is true, then calls `Start(config_)`.

`MmcMetaServiceLeaderElection::Start()` validates `META_POD_NAME`, `META_NAMESPACE`, and `META_LEASE_NAME`, imports the Python module, verifies the Python class exposes `update_lease`, `check_leader_status`, `update_pod_to_master`, and `update_pod_to_backup`, then starts two threads.

- `ElectionLoop()` periodically calls `CheckLeaderStatus()`.
- `CheckLeaderStatus()` reads the current leader from Python, compares it with `podName_`, and either:
  - marks this pod as leader and calls `OnStartLeading()`, or
  - marks it as backup and calls `OnStopLeading()`, or
  - tries `update_lease(false)` to compete for leadership.
- `RenewLoop()` only renews while `isLeader_` is true; it calls `update_lease(true)` and demotes the pod if renewal fails.

The Python coordinator (`src/memcache/python/memcache_hybrid/meta_service_leader_election.py`) performs the real Kubernetes API work against the Lease and Pod objects.

## Integration Points

* `src/memcache/csrc/meta_service/mmc_meta_service_process.cpp` starts/stops HA alongside `MmcMetaService`.
* `src/memcache/csrc/common/mmc_env.h` supplies `META_POD_NAME`, `META_NAMESPACE`, and `META_LEASE_NAME`.
* `src/memcache/python/memcache_hybrid/meta_service_leader_election.py` implements the Kubernetes-based leader election logic and calls back into `mmc_logger`.
* Kubernetes external coordination uses `CoordinationV1Api`/Lease for leader ownership and `CoreV1Api` for pod role-label updates (`master` / `backup`).

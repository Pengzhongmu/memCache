# src/memcache/python/memcache_hybrid/

## Responsibility
This package is the Python-facing entrypoint for the memcache_hybrid runtime. Its `__init__.py` bootstraps native libraries, loads the pybind11 extension, and re-exports the public API used by examples and tests. It also contains a standalone Kubernetes leader-election helper for meta-service pods.

## Design Patterns

`__init__.py` uses a thin façade pattern: it appends the package directory to `sys.path`, loads `lib/libmf_memcache.so` with `ctypes.CDLL`, then imports symbols from the `_pymmc` extension module. The exported surface is intentionally small and stable: `DistributedObjectStore`, `KeyInfo`, `LocalConfig`, `MetaConfig`, `MetaService`, and `ReplicateConfig`.

`meta_service_leader_election.py` is a self-contained utility module. It wraps Kubernetes coordination/core APIs, uses a background renewal thread, and models leader state with simple booleans and lease metadata. `MmcLogger` is a tiny ctypes bridge to the native `mmc_logger` symbol in `libmf_memcache.so`.

## Data & Control Flow

Importing `memcache_hybrid` first loads the native shared library, which ensures the `_pymmc` bindings can resolve their runtime dependencies. Application code then creates `DistributedObjectStore` / config objects directly from the package namespace.

In the leader-election helper, `MetaServiceLeaderElection.start_election()` starts a daemon renewal thread and enters a loop that repeatedly:
1. reads the Kubernetes Lease,
2. decides whether the current pod is leader,
3. tries to acquire or renew the Lease,
4. updates the pod label to `master` or `backup`.

The renewal path (`_renew_lease`) only runs while `is_leader` is true. Lease updates flow through `update_lease()` -> `_update_lease()` -> `_inner_update_lease()`, while status checks flow through `check_leader_status()`.

## Integration Points

* Native extension bindings: `_pymmc` provides the public classes imported by `__init__.py`.
* Native runtime library: `libmf_memcache.so` is loaded explicitly via `ctypes` and also provides `mmc_logger` for `MmcLogger`.
* Python packaging: `src/memcache/python/setup.py` packages `_pymmc.cpython*.so`, `lib/**`, `config/**`, and `VERSION` under the `memcache_hybrid` distribution.
* External dependency: `memfabric_hybrid` is imported by `__init__.py`, so the package expects that runtime stack to be installed.
* Kubernetes leader election: `meta_service_leader_election.py` uses `kubernetes.client`, `kubernetes.config`, `CoordinationV1Api`, `CoreV1Api`, `Lease`, and pod patching APIs for leader/backup coordination.

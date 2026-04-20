# src/memcache/python/

## Responsibility

Hosts the Python packaging entrypoint for MemCache Hybrid and the installable `memcache_hybrid` package. This folder defines how the Python distribution is built, bundled, and exposed to users, including the pybind11-based extension, runtime shared libraries, config payloads, and package metadata.

## Design Patterns

`setup.py` drives packaging with `setuptools`, `find_namespace_packages`, and a custom wheel builder that can post-process manylinux artifacts with `auditwheel`. The package is structured as a thin Python facade over native components: the `memcache_hybrid` package loads the native shared library, then re-exports `_pymmc` bindings. `package_data` keeps the binary extension, `lib/`, `config/`, and `VERSION` inside the wheel so the package remains self-contained.

## Data & Control Flow

Build flow: CMake produces `_pymmc`, the packaging scripts copy it and `libmf_memcache.so` into `src/memcache/python/memcache_hybrid/`, and `setup.py` packages that layout into the wheel. Runtime flow: importing `memcache_hybrid` appends its package directory to `sys.path`, loads `lib/libmf_memcache.so` via `ctypes.CDLL`, imports `memfabric_hybrid`, and finally exposes the classes/functions exported by `_pymmc`. The optional `meta_service_leader_election.py` helper uses Kubernetes leases and the C-side logger/library for meta-service leader election experiments and integration testing.

## Integration Points

Directly integrates with the C++ binding layer through `_pymmc` (pybind11 module) and the native `libmf_memcache.so` runtime library. It also depends on the external `memfabric_hybrid` Python package, the Kubernetes Python client for leader-election support, and the repository build/package scripts that populate `memcache_hybrid/lib`, `memcache_hybrid/config`, and the version file before wheel creation.

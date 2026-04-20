# config/
## Responsibility
Holds the runtime configuration templates for the two memcache hybrid processes: `mmc-meta.conf` for MetaService and `mmc-local.conf` for LocalService. They define startup endpoints, logging, HA mode, protocol selection, resource limits, eviction thresholds, thread pools, and optional security/transport settings.

## Design Patterns
Flat key-value property files with inline comments documenting each setting and its valid range or deployment note. The two files intentionally reuse related keys (`meta_service_url`, `config_store_url`, TLS blocks) so production and Kubernetes deployments can rewrite them consistently. Optional features are disabled by default via commented-out entries rather than separate variants.

## Data & Control Flow
At startup, deployment scripts or manifests point each process at one of these files, then the config loader maps the keys into MetaService/LocalService runtime structs. `mmc-meta.conf` drives meta URL, config-store URL, metrics HTTP port, HA flag, log path/rotation, eviction policy, and TLS for meta/config-store. `mmc-local.conf` drives meta URL, local config-store URL, log level, world size, data protocol (`host_rdma`/`host_urma`/`host_tcp`/`host_shm`/`device_rdma`/`device_sdma`), HCOM URL, DRAM/HBM sizing, memory pool mode, client retry/timeout, read/write thread pools, aggregation, UBS_IO, and TLS for meta/config-store/HCOM.

## Integration Points
Used by example launchers and deployment assets via `MMC_META_CONFIG_PATH` and `MMC_LOCAL_CONFIG_PATH`, plus the Kubernetes demo manifests that rewrite URLs for PodIP/ClusterIP scenarios. The files correspond to the config keys consumed by the C++ config loader and Python bindings in `src/memcache/csrc/config/` and `src/memcache/csrc/python_wrapper/`.

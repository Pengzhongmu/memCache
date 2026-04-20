# src/memcache/csrc/daemon/

## Responsibility
Provides the `mmc_meta_service` daemon executable entrypoint. This folder is the thin process wrapper that starts the meta-service runtime, loads or accepts configuration, and keeps the service alive until shutdown.

## Design Patterns

- Single-entry executable wrapper: `main()` immediately delegates to `MmcMetaServiceProcess::getInstance().MainForExecutable()`.
- Singleton process orchestrator: `MmcMetaServiceProcess` centralizes startup/shutdown state and ensures only one daemon process flow is active.
- Lazy setup + rollback: `Setup()` snapshots config, validates, and restores the previous state on failure.
- Stop-on-signal lifecycle: SIGINT/SIGTERM handlers set an exit flag that the main loop polls.

## Data & Control Flow

1. `mmc_meta_service` is built by `src/memcache/csrc/daemon/CMakeLists.txt` as the daemon target.
2. `main()` enters `MainForExecutable()`, which creates a Python embedded interpreter guard and then calls `MainForPython()`.
3. `MainForPython()` checks for an existing lock file/process, loads config from `MMC_META_CONF_PATH` (or defaults), installs signal handlers, initializes ptracer and logging, then boots downstream services in order:
   - optional `MmcMetaServiceLeaderElection` when `haEnable` is enabled
   - `MmcMetaService` core meta-service runtime
   - `MmcHttpServer` bound to the configured HTTP URL
4. After startup, the process blocks in a polling loop until SIGINT/SIGTERM sets the exit flag.
5. Shutdown calls `Exit()`, which stops HTTP, meta service, leader election, and ptracer.

## Integration Points

- Build/install: `CMakeLists.txt` links `mmc_shared`, `pthread`, and `acc_tcp_net_static`, with optional `pybind11::embed` when Python support is on.
- Config: consumes `mmc_meta_service_config_t` populated from `MetaServiceConfig`.
- Runtime services: integrates with `MmcMetaService`, `MmcMetaServiceLeaderElection`, and `MmcHttpServer`.
- Infrastructure: uses ptracer for tracing, spdlog/out logger for logging, and a file lock under `/tmp/mmc_meta_service.lock` to avoid duplicate daemon instances.
- HTTP endpoint exposure: the HTTP server is created from `config_.httpURL` and serves meta-manager APIs and health/metrics routes through the underlying server registration.

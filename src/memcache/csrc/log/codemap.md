# src/memcache/csrc/log/

## Responsibility

This folder is the logging adapter/facade for MemCache C/C++ code. It wraps `spdlog` behind a small C++ singleton and a C ABI so the rest of the service code can initialize logging, emit normal/audit logs, change levels, flush, and query the last error without depending on `spdlog` APIs directly.

## Design Patterns

- Singleton facade: `ock::mmc::log::SpdLogger::GetInstance()` and `GetAuditInstance()` expose process-wide loggers.
- C wrapper layer: `spdlogger4c.cpp` exports `SPDLOG_*` functions for code that only wants a stable C-style interface.
- Backend adapter: `SpdLogger` translates project log levels and lifecycle calls into `spdlog::rotating_logger_mt` plus `spdlog` level/flush controls.
- File lifecycle hooks: `before_open`/`after_open`/`after_close` callbacks adjust permissions with `chmod` on rotated log files.

## Data & Control Flow

1. Callers in `meta_service` include `spdlogger4c.h` and initialize logging through `SPDLOG_Init(...)` / `SPDLOG_AuditInit(...)`.
2. Those C functions forward into `ock::mmc::log::SpdLogger`, which validates parameters, creates the rotating file logger, sets patterns, enables periodic flush, and stores the last error message on failure.
3. Runtime log writes flow back through `SPDLOG_LogMessage(...)` / `SPDLOG_AuditLogMessage(...)` into `SpdLogger::LogMessage(...)` / `AuditLogMessage(...)`, which emit to the underlying `spdlog::logger`.
4. `SPDLOG_ResetLogLevel(...)` maps to `SpdLogger::SetLogMinLevel(...)`, and `SPDLOG_GetLastErrorMessage()` returns the thread-local error string maintained by the C++ layer.

## Integration Points

- `src/memcache/csrc/meta_service/mmc_meta_service_process.cpp` initializes both the normal and audit loggers, then registers `SPDLOG_LogMessage` / `SPDLOG_AuditLogMessage` into `MmcOutLogger` and `mf::OutLogger`.
- `src/memcache/csrc/meta_service/mmc_meta_service.cpp` assigns `SPDLOG_LogMessage` as the net stack log callback (`netOptions.logFunc`).
- `src/memcache/csrc/log/spdlogger.h` / `.cpp` contain the C++ implementation and own the `spdlog` dependency.
- `src/memcache/csrc/log/spdlogger4c.h` / `.cpp` provide the external entry points used by the rest of the codebase.
- `src/memcache/csrc/CMakeLists.txt` builds this folder into `mmc_objects`/`mmc_static`/`mmc_shared` and links against `spdlog`.

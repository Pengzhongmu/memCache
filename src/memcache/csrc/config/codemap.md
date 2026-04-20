# src/memcache/csrc/config/

## Responsibility

Own configuration ingestion and normalization for the memcache hybrid runtime. This folder defines the config key catalogue, parses `key=value` config files, converts raw strings into typed values, validates required/ranged/enum/path constraints, and exports typed C structs used by meta service, local service, and client startup paths.

Concrete files:
- `mmc_config_const.h`: canonical config keys, defaults, limits, and unit constants.
- `mmc_kv_parser.{h,cpp}`: file parser for flat config files.
- `mmc_configuration.{h,cpp}`: typed configuration container and conversion/validation/export logic.
- `mmc_config_validator.h`: validator hierarchy for enums, ranges, length, emptiness, etc.
- `mmc_config_convertor.h`: conversion hook abstraction.
- `mmc_functions.{h,cpp}`: shared string/number/path helpers.

## Design Patterns

- Key-driven registry: `Configuration::LoadDefault()` declares every supported key with default value, type, validator, and required flag.
- Type buckets: values are stored in separate maps by `ConfValueType` (`mIntItems`, `mStrItems`, `mBoolItems`, `mUInt64Items`, `mFloatItems`).
- Validation pipeline: validators are attached per key, then `ValidateConf()` dispatches to the correct overload based on the stored type.
- Parser/adapter split: `KVParser` only owns line parsing and duplicate detection; `Configuration` owns semantic interpretation.
- String-first ingestion: both file input and `local_config` fields are normalized through `SetWithTypeAutoConvert()` before entering typed storage.
- Path canonicalization: path-like config items are converted to absolute paths with `GetRealPath()`.

## Data & Control Flow

1. Entry point: `Configuration::Setup(const local_config *config)` in `mmc_configuration.cpp`.
2. If `config->config_path` is set, `LoadFromFile()` is used:
   - `KVParser::FromFile()` validates the path, rejects symlinks, enforces file size/line limits, then reads each line.
   - `KVParser::ParseLine()` trims whitespace, skips comments/blank lines, splits on `=`, and calls `SetItem()`.
   - `Configuration::LoadFromFile()` iterates parsed pairs and calls `SetWithTypeAutoConvert(key, value)`.
   - After loading, `KVParser::CheckSet(mMustKeys)` enforces required keys.
3. If no config file is provided, `LoadConfigurations()` calls the derived class `LoadDefault()` (for example `MetaServiceConfig`, `ClientConfig`) to register supported keys and validators, then `Setup()` populates them from `local_config` fields via `SetWithTypeAutoConvert()`.
4. `SetWithTypeAutoConvert()` routes values by type:
   - numeric/bool values are stringified and parsed with `OckStol`, `OckStoULL`, `OckStof`, `IsBool`
   - memory-size strings go through `ParseMemSize()` / `ParseMemUnit()` and store bytes in `mUInt64Items`
   - path keys are canonicalized with `GetRealPath()` before storing
5. `ValidateConf()` walks all registered validators and returns accumulated errors.
6. Typed exports are produced by helper methods such as `GetMetaServiceConfig()`, `GetLocalServiceConfig()`, and `GetClientConfig()`, which copy values into `mmc_meta_service_config_t`, `mmc_local_service_config_t`, `mmc_client_config_t`, and nested `mmc_tls_config` structs.
7. Additional checks happen in `ValidateLocalServiceConfig()`, `ValidateTLSConfig()`, and `ValidateLogPathConfig()` before startup proceeds.

## Integration Points

- `src/memcache/csrc/mmc.cpp`: loads user `local_config`, calls `g_clientConfig.Setup()`, validates, then materializes local/client configs for `mmcs_local_service_start()` and `mmcc_init()`.
- `src/memcache/csrc/meta_service/mmc_meta_service_process.cpp`: loads meta-service config file, validates, and consumes `MetaServiceConfig::GetMetaServiceConfig()` output.
- `src/memcache/csrc/common/mmc_types.h`: defines the typed config structs and error codes returned by validation helpers.
- `src/memcache/csrc/common/mmc_functions.h`: provides trimming, splitting, numeric conversion, bool parsing, and real-path helpers used throughout parsing and validation.
- `src/memcache/csrc/common/mmc_smem_bm_helper.h` and TLS consumers: rely on `mmc_tls_config` values produced here.
- `src/memcache/csrc/mmc.h` / `mmc_def.h` / logger and lock headers: provide the shared runtime types, logging, and synchronization used by this module.

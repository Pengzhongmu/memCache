# MetaService 日志输出目标配置项 — UML 图例

## 数据流：配置文件 → spdlog sink

```mermaid
flowchart TD
    subgraph ConfigFile["配置文件 config/mmc-meta.conf"]
        Conf["ock.mmc.log_output_target = screen / file / both<br/><i>字符串枚举, VStrEnum 校验</i>"]
    end

    subgraph ConfigLayer["配置层 mmc_configuration.h"]
        LoadDefault["MetaServiceConfig::LoadDefault<br/>AddStrConf(OCK_MMC_LOG_OUTPUT_TARGET,<br/>VStrEnum: screen||file||both, 默认 file)"]
        Convert["GetMetaServiceConfig<br/>StringToUpper → if/else<br/>SCREEN→0, FILE→1, BOTH→2"]
        Const["常量<br/>LOG_OUTPUT_TARGET_SCREEN=0<br/>LOG_OUTPUT_TARGET_FILE=1<br/>LOG_OUTPUT_TARGET_BOTH=2"]
        Const -.-> Convert
    end

    subgraph Struct["C 结构体 mmc_def.h"]
        Field["mmc_meta_service_config_t.logOutputTarget<br/><b>int32_t</b> &nbsp; 0=screen, 1=file, 2=both"]
    end

    subgraph Process["MetaService 启动 mmc_meta_service_process.cpp"]
        InitLogger["MmcMetaServiceProcess::InitLogger<br/>传 options.logOutputTarget (int32_t)"]
    end

    subgraph CAPI["C API spdlogger4c.h/.cpp"]
        SPDLOGInit["SPDLOG_Init(path, level, size, count,<br/><b>int32_t outputTarget</b>)"]
        SPDLOGAudit["SPDLOG_AuditInit(path, size, count,<br/><b>int32_t outputTarget</b>)"]
    end

    subgraph Logger["SpdLogger spdlogger.h/.cpp"]
        Enum["enum class LogOutputTarget<br/>{ SCREEN=0, FILE=1, BOTH=2 }"]
        Init["SpdLogger::Initialize(path, level, size, count,<br/><b>int32_t outputTarget</b>)"]
        Sinks["构建 sink 列表"]
        Stdout["stdout_color_sink_mt<br/><i>needStdout = target==0 || target==2</i>"]
        File["rotating_file_sink_mt<br/><i>needFile = target==1 || target==2</i>"]
        Logger_["spdlog::logger<br/>(多 sink 组合)"]
    end

    Conf --> LoadDefault
    LoadDefault --> Convert
    Convert -->|"int32_t"| Field
    Field -->|"options.logOutputTarget"| InitLogger
    InitLogger -->|"int32_t"| SPDLOGInit
    InitLogger -->|"int32_t"| SPDLOGAudit
    SPDLOGInit -->|"int32_t"| Init
    SPDLOGAudit -->|"int32_t"| Init
    Enum -.-> Init
    Init --> Sinks
    Sinks -->|"outputTarget==0 (screen)"| Stdout
    Sinks -->|"outputTarget==1 (file)"| File
    Sinks -->|"outputTarget==2 (both)"| Stdout
    Sinks -.->|"outputTarget==2 (both)"| File
    Stdout --> Logger_
    File --> Logger_

    style Conf fill:#e8f5e9,stroke:#2e7d32
    style Field fill:#fff3e0,stroke:#e65100
    style Stdout fill:#e3f2fd,stroke:#1565c0
    style File fill:#fce4ec,stroke:#c62828
    style Logger_ fill:#f3e5f5,stroke:#6a1b9a
```

## 类图：改动涉及的核心类

```mermaid
classDiagram
    class mmc_meta_service_config_t {
        +int32_t logLevel
        +char logPath[1024]
        +int32_t logRotationFileSize
        +int32_t logRotationFileCount
        <<new>> +int32_t logOutputTarget
    }

    class MetaServiceConfig {
        +LoadDefault()
        +GetMetaServiceConfig(config)
        -StringToUpper(str)
    }

    class SpdLogger {
        <<singleton>>
        +Initialize(path, level, size, count, outputTarget) int
        +LogMessage(level, msg)
        +Flush()
        -ValidateParams(...)
        -mSPDLogger shared_ptr~logger~
    }

    class SpdLogger4c {
        <<C API>>
        +SPDLOG_Init(path, level, size, count, outputTarget) int
        +SPDLOG_AuditInit(path, size, count, outputTarget) int
        +SPDLOG_LogMessage(level, msg)
    }

    class MmcMetaServiceProcess {
        +MainForExecutable()
        +MainForPython()
        -InitLogger(options) int
        -LoadConfig() int
    }

    class LogOutputTarget {
        <<enum class>>
        SCREEN = 0
        FILE = 1
        BOTH = 2
    }

    MmcMetaServiceProcess --> mmc_meta_service_config_t : reads
    MmcMetaServiceProcess ..> SpdLogger4c : calls SPDLOG_Init/AuditInit
    SpdLogger4c ..> SpdLogger : delegates Initialize
    SpdLogger ..> LogOutputTarget : compares
    MetaServiceConfig --> mmc_meta_service_config_t : fills
    note for mmc_meta_service_config_t "新增字段: int32_t logOutputTarget"
    note for SpdLogger "Initialize 新增 outputTarget 参数, 根据 int 值选 sink(s)"
    note for SpdLogger4c "签名新增 int32_t outputTarget 参数"
```

## sink 选择逻辑

```mermaid
flowchart LR
    Target["outputTarget (int32_t)"]

    subgraph Check
        Screen{"== 0 (SCREEN)?"}
        File{"== 1 (FILE)?"}
        Both{"== 2 (BOTH)?"}
    end

    Screen -->|"yes"| S1["stdout_color_sink_mt only"]
    Screen -->|"no"| File
    File -->|"yes"| S2["rotating_file_sink_mt only"]
    File -->|"no"| Both
    Both -->|"yes"| S3["stdout_color_sink_mt<br/>+<br/>rotating_file_sink_mt"]
    Both -->|"no"| Err["return -1, error"]

    style S1 fill:#e3f2fd,stroke:#1565c0
    style S2 fill:#fce4ec,stroke:#c62828
    style S3 fill:#f3e5f5,stroke:#6a1b9a
    style Err fill:#ffebee,stroke:#c62828
```

## 改动文件清单

| 文件 | 改动 |
|---|---|
| `mmc_def.h` | +`int32_t logOutputTarget` 字段 |
| `mmc_config_const.h` | +`OCK_MMC_LOG_OUTPUT_TARGET` 配置项常量 |
| `mmc_configuration.h` | +枚举常量 + 注册 `AddStrConf` + `GetMetaServiceConfig` 字符串→int 转换 |
| `spdlogger.h` | +`LogOutputTarget` 枚举 + `Initialize` 加 `int32_t outputTarget` 参数 |
| `spdlogger.cpp` | `Initialize` 按 target 值构建多 sink logger |
| `spdlogger4c.h` | `SPDLOG_Init`/`SPDLOG_AuditInit` 加 `int32_t outputTarget` 参数 |
| `spdlogger4c.cpp` | 透传 `outputTarget` |
| `mmc_meta_service_process.cpp` | `InitLogger` 传 `options.logOutputTarget` |
| `test_log.cpp` | 更新调用签名 |
| `doc/memcache_config.md` | +配置项文档 |
| `config/mmc-meta.conf` | +注释示例 |

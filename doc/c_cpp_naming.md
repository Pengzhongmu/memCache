# C/C++ 命名规范

## 文件命名

- 文件名使用 `snake_case`
- 只使用 `.h` 和 `.cpp` 两种文件后缀
- 当 C++ 文件主要承载单个类时，文件名应按该类命名，保持同一语义单元一致，不要求字符级完全相同

示例：

- `mmc_types.h`
- `mmc_configuration.cpp`
- `test_meta_manager.cpp`
- `mock_dfc_api.cpp`

## 头文件保护

- 头文件统一使用 include guard
- guard 宏名使用 `UPPER_SNAKE_CASE`
- guard 宏名应由模块路径和文件名组合而成
- 不使用保留标识符风格

示例：

```c
#ifndef MEM_FABRIC_MMC_TYPES_H
#define MEM_FABRIC_MMC_TYPES_H

/* declarations */

#endif
```

## namespace 命名

- namespace 使用全小写
- 多级 namespace 按模块层级组织
- namespace 名称使用简洁、稳定的业务词汇

示例：

- `ock`
- `ock::mmc`
- `ock::mf`
- `shm`

## 类型命名

- `class` 使用 `UpperCamelCase`
- `struct` 使用 `UpperCamelCase`
- `enum` 和 `enum class` 类型名使用 `UpperCamelCase`
- 类型别名使用 `UpperCamelCase`

示例：

- `Configuration`
- `MmcMetaManager`
- `MmcLocation`
- `EvictResult`
- `MmcUbsIoProxyPtr`

## 函数命名

### C++ 函数

- 成员函数使用 `UpperCamelCase`
- 普通自由函数使用 `UpperCamelCase`
- 静态函数使用 `UpperCamelCase`

示例：

- `Setup`
- `LoadFromFile`
- `Start`
- `Mount`
- `GenerateOperateId`
- `CreateLocalConfigWithCurrentDefaults`

### C 接口函数

- C 导出接口使用 `snake_case`
- C 风格工具函数使用 `snake_case`

示例：

- `mmc_setup`
- `mmc_init`
- `mmc_uninit`
- `smem_bm_config_init`
- `smem_init`

## 变量命名

### 参数

- 参数使用 `lowerCamelCase`

示例：

- `defaultTtl`
- `config`
- `filePath`
- `urlString`

### 局部变量

- 局部变量使用 `lowerCamelCase`
- 字符串优先使用 `std::string`，不使用 `char*` 表示字符串

示例：

- `tmpStr`
- `localTime`
- `tlsConfig`
- `buffer`

### 成员变量

- 成员变量使用 `lowerCamelCase_`
- 私有成员变量统一使用尾部下划线 `_`

示例：

- `rank_`
- `mediaType_`
- `started_`
- `defaultTtlMs_`

### 全局变量

- 全局变量使用 `g` 前缀
- 前缀后名称主体使用 `UpperCamelCase`
- 仅在确有必要时引入全局状态

示例：

- `gOneNumber`
- `gRequestIdGenerator`
- `gDefaultTimeoutMs`
- `gLogger`

### 函数内静态变量

- 函数内静态变量使用 `lowerCamelCase`
- 不使用 `g_` 前缀

示例：

- `localTime`
- `retryCount`
- `cacheReady`

## 常量与宏命名

### 非局部常量

- 非局部常量统一使用 `k` 前缀 + `UpperCamelCase`
- 包括全局常量、命名空间常量、类静态常量、跨函数复用常量

示例：

- `kConfMust`
- `kDramSizeAlignment`
- `kHbmSizeAlignment`
- `kReturnOk`
- `kHttpTestPortBase`
- `kHttpTestRetryCount`
- `kHttpTestRetryIntervalMs`
- `kLogRotationFileSize`
- `kEvictThresholdHigh`
- `kEvictThresholdLow`

### 局部常量

- 局部常量使用 `lowerCamelCase`
- 仅在兼容已有接口或协议时保留特殊命名

示例：

- `defaultTtl`
- `retryCount`

### 宏

- 宏名使用 `UPPER_SNAKE_CASE`
- 宏函数名使用 `UPPER_SNAKE_CASE`
- 宏名必须表达清晰语义

示例：

- `MMC_DATA_TTL_MS`
- `MMC_LOG_ERROR`
- `MMC_ASSERT`
- `TP_TRACE_BEGIN`
- `LOG_ERROR`

### 智能指针

- 使用 `std::make_unique` 创建 `std::unique_ptr`
- 避免直接使用 `new` 构造 `std::unique_ptr`

## 枚举命名

### 枚举类型

- 枚举类型名使用 `UpperCamelCase`

示例：

- `MmcErrorCode`
- `EvictResult`
- `MemUnit`
- `ConfValueType`

### 枚举值

- 枚举值使用 `UPPER_SNAKE_CASE`

示例：

- `MMC_OK`
- `MMC_ERROR`
- `MEDIA_HBM`
- `REMOVE`
- `MOVE_DOWN`
- `ACL_MEM_LOCATION_TYPE_HOST`

## 测试与 Mock 命名

### 测试文件

- 测试文件使用 `snake_case`
- 测试文件统一使用 `*_test.cpp`
- `*_test.cpp` 更符合主流 C/C++ 开源项目习惯

示例：

- `mf_file_util_test.cpp`
- `smem_last_error_test.cpp`
- `mmc_configuration_test.cpp`
- `meta_manager_test.cpp`

### Mock 文件

- Mock 实现文件使用 `mock_*.cpp`

示例：

- `mock_dfc_api.cpp`
- `mock_smem.cpp`
- `mock_smem_bm.cpp`

### 测试夹具类型

- 测试夹具类使用 `Test` + `UpperCamelCase`

示例：

- `TestMetaConfigUtils`
- `TestMmcConfiguration`
- `TestBmInit`
- `TestMmcMetaManager`

### 测试用例名

- 测试用例名使用具备行为语义的 `UpperCamelCase`
- 名称应直接表达前置条件、操作和预期结果

示例：

- `CreateDefaultMetaConfigReturnsExpectedDefaults`
- `ValidateTLSConfigTest`

### 魔鬼数字

- 除 `0` 和 `-1`（作为无效值/错误码的惯用法）外，代码中不允许出现其他直接数字字面量
- `1` 作为步长或倍率时允许使用，但语义不直观时仍应提取为命名常量
- 所有具有独立语义的数值都必须提取为命名常量或枚举值
- 测试代码同样适用，尤其是端口、重试次数、等待次数、超时时间、倍率和阈值

## 总则

- 同一语义在同一层级只使用一种命名风格
- 新增代码必须优先遵守本规范
- 命名应优先表达业务语义，避免无意义缩写
- 除兼容既有公共接口外，不引入新的混合命名风格

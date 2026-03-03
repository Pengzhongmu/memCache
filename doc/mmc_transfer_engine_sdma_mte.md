# MMC 设备侧传输引擎（SDMA / MTE）配置与流程说明

## 1. 改动背景

在接入 vLLM 等场景时，KV Cache 等大块数据需要通过 `memfabric_hybrid`/`smem_bm` 从全局大内存（Big Memory，BM）搬运到本地或反向写回。  
原实现中，MMC 在调用 `smem_bm_copy` / `smem_bm_copy_batch` 时统一将 `flags` 写死为 0 或 `ASYNC_COPY_FLAG`，等价于“**只用 SDMA，不启用 MTE**”：

- MMC 侧没有任何地方暴露 `COPY_EXTEND_FLAG` 的控制开关；
- 想要在 A3 等环境中启用 **MTE 拷贝**，必须手改 MMC 内部多处 C++ 代码，非常不方便且难以维护。

本次改动的目标是：

- **通过配置项** 控制底层拷贝使用 **SDMA 还是 MTE**；
- 默认行为保持不变（仍为 SDMA），不影响现有用户；
- vLLM 等调用方 **无需改 API**，只改配置即可切换传输引擎。

---

## 2. 新增配置项：`ock.mmc.local_service.transfer_engine`

### 2.1 配置项位置与含义

- 配置文件：`config/mmc-local.conf`
- 新增项：

```conf
ock.mmc.local_service.transfer_engine = sdma
```

- 取值枚举（在 C++ 中通过 `LOCAL_SERVER_TRANSFER_ENGINE_ENUM_STR` 定义）：
  - `sdma`：默认值，只使用 SDMA；
  - `mte`：在 **A3 超节点 + device_sdma 协议** 场景下，启用 MTE 拷贝（`COPY_EXTEND_FLAG`）。

### 2.2 C++ 默认值与校验

- 默认值在 `src/memcache/csrc/config/mmc_config_const.h` 中定义：

```c++
constexpr auto OCK_MMC_LOCAL_SERVICE_TRANSFER_ENGINE =
    std::make_pair("ock.mmc.local_service.transfer_engine", "sdma");
```

- 在 `ClientConfig::LoadDefault()` 中注册为 `string` 配置项，并限制枚举为 `sdma||mte`：

```c++
AddStrConf(OCK_MMC_LOCAL_SERVICE_TRANSFER_ENGINE,
           VStrEnum::Create(OCK_MMC_LOCAL_SERVICE_TRANSFER_ENGINE.first,
                            LOCAL_SERVER_TRANSFER_ENGINE_ENUM_STR),
           0);
```

这样可以保证：

- 用户只能配置 `sdma` / `mte`，否则加载配置时就会失败；
- 保证后续逻辑不会收到意外字符串。

---

## 3. 总体流程：从配置到实际拷贝调用

下面分两条线说明：

1. **配置加载线**：`mmc-local.conf -> ClientConfig -> mmc_local_service_config_t`；
2. **拷贝调用线**：`MmcBmProxy::* -> smem_bm_copy(_batch)`。

### 3.1 配置加载线

关键代码位置：

- `src/memcache/csrc/mmc.cpp`
- `src/memcache/csrc/config/mmc_configuration.h`
- `src/memcache/include/mmc_def.h`

#### 3.1.1 从配置文件读取

1. 用户设置环境变量 `MMC_LOCAL_CONFIG_PATH` 指向 `mmc-local.conf`；
2. `mmc_init()` 中通过 `ClientConfig configManager` 加载配置：

```c++
ClientConfig configManager{};
configManager.LoadFromFile(MMC_LOCAL_CONF_PATH);
```

3. `ClientConfig::LoadDefault()` 中注册了 `ock.mmc.local_service.transfer_engine`，并在 `GetLocalServiceConfig()` 中将其他字段填入 `mmc_local_service_config_t`（`transfer_engine` 保持在 `Configuration` 内部，之后单独读取）。

#### 3.1.2 初始化本地服务配置

在 `mmc_init()` 中：

```c++
mmc_local_service_config_t localServiceConfig{};
localServiceConfig.flags = 0;
localServiceConfig.deviceId = config->deviceId;
configManager.GetLocalServiceConfig(localServiceConfig);
MMC_VALIDATE_RETURN(configManager.ValidateLocalServiceConfig(localServiceConfig) == MMC_OK,
                    "Invalid local service config", MMC_INVALID_PARAM);
```

到这一步为止，`localServiceConfig.dataOpType` 已经从配置中的 `ock.mmc.local_service.protocol` 读取并校验完毕，例如：

- `device_sdma`
- `device_rdma`
- `host_rdma`
- ...

#### 3.1.3 配置传输引擎（核心入口）

仍在 `mmc_init()`，紧接着调用：

```c++
MmcCopyEngine::Instance().Configure(
    std::string(localServiceConfig.dataOpType),
    configManager.GetString(ConfConstant::OCK_MMC_LOCAL_SERVICE_TRANSFER_ENGINE));
```

这里做了两件事：

1. 读取当前 BM 协议：`localServiceConfig.dataOpType`（如 `device_sdma`）；
2. 读取传输引擎配置：`ock.mmc.local_service.transfer_engine`（`sdma` / `mte`）。

之后就完全由 `MmcCopyEngine` 负责计算“**额外拷贝 flag**”（是否带上 `COPY_EXTEND_FLAG`），并缓存为进程内的全局状态。

### 3.2 拷贝调用线

关键代码位置：

- `src/memcache/csrc/local_service/mmc_bm_proxy.cpp`
- `src/memcache/csrc/common/mmc_copy_engine.{h,cpp}`
- `3rdparty/memfabric_hybrid/src/smem/include/host/smem_bm.h`

#### 3.2.1 MmcCopyEngine：统一 flag 决策器

文件：`src/memcache/csrc/common/mmc_copy_engine.h/.cpp`

接口：

```c++
class MmcCopyEngine {
public:
    static MmcCopyEngine &Instance();

    void Configure(const std::string &protocol, const std::string &transferEngine);
    uint32_t Apply(uint32_t flags) const;
};
```

内部逻辑（伪代码）：

```c++
void MmcCopyEngine::Configure(protocol, engine) {
    proto = toLower(protocol);
    eng   = toLower(transferEngine);

    if (eng == "mte") {
        if (proto != "device_sdma") {
            // 非 device_sdma 协议时设置 mte 没有意义，打印告警并退回 sdma
            extraCopyFlags_ = 0;
            return;
        }
        // 设备 SDMA 协议 + mte 配置 => 启用 MTE 拷贝
        extraCopyFlags_ = COPY_EXTEND_FLAG;
        return;
    }

    // 其它情况一律当作 sdma 处理
    extraCopyFlags_ = 0;
}

uint32_t MmcCopyEngine::Apply(uint32_t flags) const {
    return flags | extraCopyFlags_;
}
```

这里的关键点：

- `extraCopyFlags_` 是一个原子变量，在 `mmc_init()` 时配置一次；
- 所有后续的 `smem_bm_copy*` 调用**只需要调用 `Apply()`** 即可自动带上 `COPY_EXTEND_FLAG`；
- 当 `transfer_engine` 非法或不匹配（例如 `host_rdma + mte`），不会中断初始化，只是打印 warn 并保持 SDMA 行为。

#### 3.2.2 MmcBmProxy：实际拷贝路径

所有与 BM 的读写最终都会走到 `MmcBmProxy`，它内部现在统一通过 `MmcCopyEngine::Apply()` 处理 flags。

典型调用点：

- 单次拷贝：

```c++
Result MmcBmProxy::Copy(uint64_t srcBmAddr, uint64_t dstBmAddr,
                        uint64_t size, smem_bm_copy_type type)
{
    smem_copy_params params = {(const void *)srcBmAddr, (void *)dstBmAddr, size};
    auto ret = smem_bm_copy(handle_, &params, type,
                            MmcCopyEngine::Instance().Apply(0));
    ...
}
```

- Host <-> BM Put/Get（异步 SDMA）：

```c++
Result MmcBmProxy::Put(const mmc_buffer *buf, uint64_t bmAddr, uint64_t size)
{
    ...
    smem_copy_params params = {(void *)(buf->addr + buf->offset),
                               (void *)bmAddr,
                               buf->len};
    auto ret = smem_bm_copy(handle_, &params, type,
                            MmcCopyEngine::Instance().Apply(ASYNC_COPY_FLAG));
    ...
}

Result MmcBmProxy::Get(const mmc_buffer *buf, uint64_t bmAddr, uint64_t size)
{
    ...
    smem_copy_params params = {(void *)bmAddr,
                               (void *)(buf->addr + buf->offset),
                               buf->len};
    auto ret = smem_bm_copy(handle_, &params, type,
                            MmcCopyEngine::Instance().Apply(ASYNC_COPY_FLAG));
    ...
}
```

- 批量拷贝（包括本地 BatchPut/BatchGet）：

```c++
smem_batch_copy_params batch_params = { ... };
return smem_bm_copy_batch(handle_, &batch_params, type,
                          MmcCopyEngine::Instance().Apply(0));
```

因此，**无论上层是单层 buffer 还是 `GetIntoLayers / BatchGetIntoLayers` 这种多层接口**，只要最终落到 `MmcBmProxy` 的批量搬运实现，都统一走 `MmcCopyEngine` 的 flag 决策。

#### 3.2.3 smem_bm 层对 flags 的解释

参考 `3rdparty/memfabric_hybrid/doc/API.md`：

```text
flags:
  - ASYNC_COPY_FLAG: 异步执行
  - COPY_EXTEND_FLAG: A3 超节点内使用 MTE 执行拷贝
```

以及 `hybm_data_op_sdma.cpp` 中的判断：

- 当 `flags & COPY_EXTEND_FLAG` 时，会走 **MTE** 扩展路径；
- 否则走默认 SDMA 路径。

因此：

- `transfer_engine = sdma`：MMC 只会传递 `0` 或 `ASYNC_COPY_FLAG`，等价于纯 SDMA；
- `transfer_engine = mte` 且 `protocol = device_sdma`：MMC 会在上述基础上自动 OR 上 `COPY_EXTEND_FLAG`，触发 MTE 数据通路。

---

## 4. 端到端流程示例

以 vLLM 通过 Python 调用 `batch_get_into_layers` 为例，分 SDMA / MTE 两种配置描述完整调用链。

### 4.1 共同前提

- Python 侧调用（示意）：

```python
store.batch_get_into_layers(
    keys, buffer_ptrs, sizes, direct=SMEMB_COPY_G2L  # or G2H / AUTO
)
```

### 4.2 SDMA 流程（默认）

1. 配置：

```conf
ock.mmc.local_service.protocol = device_sdma
ock.mmc.local_service.transfer_engine = sdma
```

2. `mmc_init()` 读取配置并调用：

```c++
MmcCopyEngine::Instance().Configure("device_sdma", "sdma");
// => extraCopyFlags_ = 0
```

3. Python → C++：`pymmc.cpp` 中的绑定将 Python 的 `batch_get_into_layers` 映射到：

```c++
MmcacheStore::BatchGetIntoLayers(keys, buffers, sizes, direct);
```

4. `MmcacheStore::BatchGetIntoLayers()` 会：

- 根据 `direct` 推导出 `MediaType`（HBM/DRAM）；
- 构造多个 `MmcBufferArray`；
- 调用 `MmcClientDefault::BatchGet()`（内部再调用 `MmcBmProxy::BatchDataGet` 等）。

5. 所有实际的 BM 拷贝最终在 `MmcBmProxy` 中调用：

```c++
smem_bm_copy_batch(handle_, &batch_params, type,
                   MmcCopyEngine::Instance().Apply(0));
// => flags = 0
```

6. `smem_bm` 看到 `flags = 0`，走默认 SDMA 数据通路。

### 4.3 MTE 流程（device_sdma + mte）

1. 配置：

```conf
ock.mmc.local_service.protocol = device_sdma
ock.mmc.local_service.transfer_engine = mte
```

2. `mmc_init()` 中：

```c++
MmcCopyEngine::Instance().Configure("device_sdma", "mte");
// => extraCopyFlags_ = COPY_EXTEND_FLAG
```

3. 之后所有 `smem_bm_copy*` 的 flags 都会被自动 OR 上 `COPY_EXTEND_FLAG`：

```c++
// 同步拷贝
flags = MmcCopyEngine::Instance().Apply(0);
// => flags = COPY_EXTEND_FLAG

// 异步拷贝
flags = MmcCopyEngine::Instance().Apply(ASYNC_COPY_FLAG);
// => flags = ASYNC_COPY_FLAG | COPY_EXTEND_FLAG
```

4. `smem_bm` 端检测到 `COPY_EXTEND_FLAG` 后，在 A3 超节点内自动切换到 MTE 拷贝路径，实现设备内 MTE 加速。

5. vLLM/调用方无需任何代码修改，只需调整配置，即可从 SDMA 切到 MTE。

---

## 5. UT 覆盖设计

### 5.1 新增/扩展的 UT 文件

1. **配置与对齐逻辑已有 UT**：
   - 文件：`test/ut/testcase/memcache/csrc/config/test_mmc_configuration.cpp`
   - 已覆盖：
     - `ClientConfig::ValidateLocalServiceConfig()` 在 `device_sdma / device_rdma` 场景下的 1GB 对齐逻辑；
     - host 侧协议的 2MB 对齐逻辑。

2. **BM Proxy 行为 UT（已有）**：
   - 文件：`test/ut/testcase/memcache/csrc/meta_service/test_bm_proxy.cpp`
   - 已覆盖：
     - `MmcBmProxy::InitBm` / `DestroyBm` / `Put` / `Get` / 并发访问等；
   - UT 中使用的是 `mock_smem_bm.cpp`，目前 `smem_bm_copy`/`smem_bm_copy_batch` 直接返回 0。

3. **建议新增 UT（可进一步补充）**：

   - 在 `mock_smem_bm.cpp` 中引入一个全局变量记录最后一次 `flags`：

     ```c++
     static uint32_t g_lastCopyFlags = 0;

     int32_t smem_bm_copy(smem_bm_t handle, smem_copy_params *params,
                          smem_bm_copy_type t, uint32_t flags)
     {
         g_lastCopyFlags = flags;
         return 0;
     }

     int32_t smem_bm_copy_batch(smem_bm_t handle, smem_batch_copy_params *params,
                                smem_bm_copy_type t, uint32_t flags)
     {
         g_lastCopyFlags = flags;
         return 0;
     }
     ```

   - 在一个新的 UT（例如 `test/ut/testcase/memcache/csrc/common/test_copy_engine.cpp`）中：

     1. 单测 `MmcCopyEngine::Configure()` 的纯逻辑：

        - `(protocol=device_sdma, engine=sdma) => Apply(0) == 0;`
        - `(protocol=device_sdma, engine=mte) => Apply(0) == COPY_EXTEND_FLAG;`
        - `(protocol=host_rdma, engine=mte) => Apply(ASYNC_COPY_FLAG) == ASYNC_COPY_FLAG;`

     2. 结合 `MmcBmProxy` 和 `mock_smem_bm`：

        - 手动构造一个 `mmc_bm_init_config_t` + `mmc_bm_create_config_t`，设置 `dataOpType = "device_sdma"`；
        - 调用 `MmcCopyEngine::Configure("device_sdma", "mte")`；
        - 通过 `MmcBmProxy::Put()` / `AsyncPut()` / `BatchDataPut()` 发起一次拷贝；
        - 校验 `g_lastCopyFlags` 是否包含 `COPY_EXTEND_FLAG`；
        - 再设置 `Configure("device_sdma", "sdma")`，重复调用并验证 `g_lastCopyFlags` 不再包含 `COPY_EXTEND_FLAG`。

   通过这些 UT，可以验证：

   - 配置枚举与默认值正确生效；
   - `MmcCopyEngine` 的协议/引擎组合逻辑正确；
   - `MmcBmProxy` 中所有 smem 拷贝调用点都统一走 `MmcCopyEngine::Apply()`，不会漏掉。

---

## 6. 总结

本次改动的核心点：

1. **新增配置项** `ock.mmc.local_service.transfer_engine`（`sdma`/`mte`），默认 `sdma`；
2. 引入 `MmcCopyEngine` 作为全局“拷贝 flags 决策器”，在 `mmc_init()` 中依据协议/配置计算 `COPY_EXTEND_FLAG`；
3. 所有 `MmcBmProxy` 内部 `smem_bm_copy` / `smem_bm_copy_batch` 调用统一通过 `Apply()` 注入附加 flags；
4. vLLM / 上层 Python/C++ API 无需修改，只靠配置即可在 A3 场景下从 SDMA 平滑切换到 MTE。

通过文档中的流程和建议的 UT，你可以：

- 快速理解从配置到底层拷贝的完整调用链；
- 在本地或 CI 中验证 SDMA / MTE 两种路径是否按预期生效；
- 方便后续扩展（例如未来支持更多传输引擎或更细粒度的策略控制）。


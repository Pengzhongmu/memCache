# Hook Stub 运行时打桩方案规格说明

## 1. 背景与目标

MemCache 的生产代码通过 `dlopen` 动态加载 ubsio（`libubsio_kvc.so`），这是一个基于 SSD 的本地 KV 存储引擎，强依赖 SSD 硬件。

**目标**: 构建 LD_PRELOAD 桩库 `libubsio_kvc.so`，用内存数据结构替代 SSD，使 memcache 进程可以在无 SSD 的 x86 开发机或 CI 环境中完整运行。

## 2. 范围

### 2.1 第一版范围（当前）

| 维度 | 范围 |
|------|------|
| 覆盖接口 | ubsio 全部 13 个 `UbsioKvCache*` 符号 |
| 存储模型 | `std::map<std::string, std::string>` + `std::mutex`，纯内存 KV |
| 行为 | 仅正常路径，不做故障注入 |
| 持久化 | 不持久化，进程重启从空状态开始 |
| 并发 | 支持一写多读，写后即可见 |
| 验证 | 单进程独立验证（Put → Get → Exist 闭环） |

### 2.2 后续迭代（不在本 spec 范围内）

- 环境变量控制的故障注入（返回错误码、模拟延迟）
- SSD 持久化模拟（写文件）
- 与 smem 联调验证完整三级缓存路径

## 3. 桩库设计

### 3.1 整体架构

```
LD_PRELOAD=./libubsio_kvc.so  ./mmc_local_service
```

单 `.so`，覆盖真库的全部 13 个 C ABI 符号，通过 LD_PRELOAD 优先于系统路径被 `dlopen` 加载。

### 3.2 并发模型

**一写多读**。写操作完成后数据立即对所有读可见。通过 `std::mutex` 保护共享的 map 和 buffer 列表。

### 3.3 存储模型

两个全局状态 + 两个 mutex：

| 状态 | 类型 | 用途 | mutex |
|------|------|------|-------|
| KV 存储 | `std::map<std::string, std::string>` | 替代 SSD 存储 key-value | gUbsioMutex |
| 分配跟踪 | `std::vector<void*>` | 跟踪 BatchGet 分配的缓冲区 | gBufferMutex |

### 3.4 接口实现策略

| 函数 | 桩策略 |
|------|--------|
| Init | 返回 0 |
| Put | key + value(bytes) 转 string 存入 map |
| Get | 查 map，memcpy 到 buf；key 不存在或 buf 容量不足返回 -1 |
| Exist | 查 map，返回 bool |
| Delete | map.erase，根据擦除数返回 0/-1 |
| GetLength | 查 map，写入 `*length` |
| BatchPut | 遍历 keys_count，逐个存 map，结果写入 results[i] |
| BatchGet | 遍历 key 查 map，对存在的逐条 malloc + memcpy，设置 bufs[i]/lengths[i]，记录分配 |
| BatchExist | 遍历 key 查 map，结果写入 results[i] |
| BatchDelete | 遍历 key 擦除，结果写入 results[i] |
| BatchGetLength | 遍历 key 查 map，写入 lengths[i] 和 results[i] |
| BatchFree | 遍历 bufs，free 并从跟踪列表移除 |
| BatchGetDirect | 简化实现，全部 results[i] = 0 |

### 3.5 约束

- key/value 长度不限制（map 自动扩展）
- key 数量不限制（上百个 key 绰绰有余）
- 不支持 TTL/过期
- nullptr 入参做防御性校验，返回 -1 或 false

## 4. 构建与使用

### 4.1 目录结构

```
test/e2e/hook/
├── CMakeLists.txt
├── hook_ubsio_api.cpp       # 13 个 UbsioKvCache* 符号
└── README.md
```

### 4.2 构建

```bash
cd test/e2e/hook
cmake -B build && cmake --build build
# 产物: build/libubsio_kvc.so
```

- 独立 cmake 项目，不依赖 memcache 主构建系统
- 需要 `-lpthread`
- OUTPUT_NAME 设为 `ubsio_kvc`，与真库同名

### 4.3 使用

```bash
LD_PRELOAD=./build/libubsio_kvc.so ./mmc_local_service
```

### 4.4 验证方式

单进程内：Init → Put → Get（验证读出与写入一致）→ Exist（验证存在）→ GetLength（验证长度）→ Delete → Exist（验证不存在）→ Batch 系列同理。

## 5. 关键决策记录

| # | 决策 | 依据 |
|---|------|------|
| 1 | 用内存替代 SSD | 绕过硬件依赖，内存 map 的 CRUD 语义等价于 SSD KV 存储 |
| 2 | 第一版不做故障注入 | 先覆盖正常路径，故障注入为后续特性 |
| 3 | 不持久化 | 绕过 SSD 依赖，进程重启清空即可 |
| 4 | 单进程独立验证 | 降低验证复杂度，聚焦 ubsio 接口行为正确性 |
| 5 | 不引入环境变量配置 | 接口本身无配置需求，行为由入参完全决定 |

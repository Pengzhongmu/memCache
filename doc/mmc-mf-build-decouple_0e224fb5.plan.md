---
name: mmc-mf-build-decouple
overview: 将 memcache 仓从对 memfabric_hybrid 的 "submodule + add_subdirectory 源码内嵌" 编译耦合，改为 "通过 MEMFABRIC_HYBRID_HOME_PATH 消费 mf release 安装产物" 的外部依赖；mf 公共头复用 mmc 仓内已预留的 src/memcache/csrc/under_api/mf_smem/ 位置 vendor 一份；mf 仓零改动；UT 黑盒化。
todos:
  - id: review-1-circulate
    content: "在组内传阅本文档, 收集对 mf release 包稳定性 / vendor 头同步流程 / UT 黑盒化分批的反馈"
    status: pending
  - id: review-2-decision
    content: "组内决策: (a) 是否接受 vendor 头由开发同步的纪律风险; (b) UT 黑盒化的优先级与拆分粒度; (c) 是否需要 mf 仓配合提供 ABI 稳定性承诺"
    status: pending
  - id: impl-1-vendor-sync
    content: "实施: 用最新 mf 公共头覆盖 src/memcache/csrc/under_api/mf_smem/, 补齐当前 mmc 实际引用的全部 mf 头, 新建 SYNC.md"
    status: pending
  - id: impl-2-find-cmake
    content: "实施: 新增 cmake/FindMemFabric.cmake, 提供 MemFabric::smem / MemFabric::hybm_core / MemFabric::acc_tcp_net_static IMPORTED target"
    status: pending
  - id: impl-3-cmake-rewire
    content: "实施: 改造 mmc 5 个 CMakeLists.txt (根/3rdparty/csrc/daemon/test+ut), 删除 mf 源码引用, 切换到 IMPORTED target"
    status: pending
  - id: impl-4-build-sh
    content: "实施: 改造 script/build.sh, 加 MEMFABRIC_HYBRID_HOME_PATH 校验, 移除 FABRIC_PROJ_DIR"
    status: pending
  - id: impl-5-rm-submodule
    content: "实施: git rm submodule, 清理 .gitmodules, 更新 doc/build.md / README"
    status: pending
  - id: impl-6-ut-blackbox
    content: "实施: UT 黑盒化, 删除 mf 源 GLOB, 评估 mock_smem 用例 (改 MOCKER_CPP 运行时打桩 / 迁回 mf 仓 / 删除)"
    status: pending
  - id: impl-7-ci
    content: "实施: 新增 CI job '安装 mf release 包后编译 mmc', 与原 submodule job 并行作为对照"
    status: pending
isProject: false
---

# mmc 与 mf 编译解耦 - 修改范围评审文档

> 用途: 组内评审"将 mmc 与 mf 的编译解耦"的可行性与改动影响面, 评审通过后再进入实施阶段。

## 1. 现状与问题

### 1.1 当前耦合方式

mmc 仓通过 `git submodule (3rdparty/memfabric_hybrid)` + CMake `add_subdirectory(memfabric_hybrid)` 把 mf 仓源码完整引入自身构建上下文, 共享同一份 CMake project 与编译选项:

- 入口: [memcache/3rdparty/CMakeLists.txt](memcache/3rdparty/CMakeLists.txt) `add_subdirectory(memfabric_hybrid)` + 设 `BUILD_FROM_MEMCACHE=ON`
- 头文件: 根 [CMakeLists.txt:209-222](memcache/CMakeLists.txt) 把 mf 整个 `src/` 下 `*.h` 递归 GLOB 加入 include path; mmc 各模块直接引用 mf CMake 变量 `PROJECT_SMEM_SRC_BASE / PROJECT_HYBM_SRC_BASE / PROJECT_UTIL_SRC_BASE / PROJECT_ACCLINKS_SRC_BASE`
- 链接: mmc 直接链 mf 内部 target `smem` / `smem_shared` / `acc_tcp_net_static`, 并通过 `$<TARGET_OBJECTS:ptracer_object>` / `$<TARGET_OBJECTS:config_store_object>` 拉对象文件 (见 [daemon/CMakeLists.txt:22](memcache/src/memcache/csrc/daemon/CMakeLists.txt))
- UT: [test/ut/CMakeLists.txt:1-9](memcache/test/ut/CMakeLists.txt) 直接 GLOB 编译 mf 的 `csrc/common/*` / `csrc/config_store/*` / `csrc/net/*` / `csrc/smem_bm/*` / `csrc/smem_shm/*` / `smem.cpp`

### 1.2 当前问题

mmc 仓 pin 的 mf submodule commit (`4679f3a5`) 与 mf 仓主线不断漂移, 任意一次 mf 内部重构 (重命名 / 移动文件 / 修改 OBJECT 库结构 / 改 CMake 变量名) 都可能导致 mmc 编译失败, 而双方在不同仓维护, 缺乏自动联动校验。

### 1.3 关键事实 (经代码核查)

- `under_api/mf_smem/smem_bm_def.h` 现有内容 (`typedef void *smem_bm_t;`、`smem_bm_config_t` 等) 是 mf 头的旧版本副本, 本就是预留的 vendor 位置; 因近期未引用所以未及时更新
- `libmf_smem.so` 已经把 `config_store_object` 静态嵌入 (见 [mf/src/smem/csrc/CMakeLists.txt:42-44](memcache/3rdparty/memfabric_hybrid/src/smem/csrc/CMakeLists.txt))
- `libmf_hybm_core.{a,so}` 已经把 `ptracer_object` 静态嵌入 (见 [mf/src/hybm/csrc/CMakeLists.txt:49,54](memcache/3rdparty/memfabric_hybrid/src/hybm/csrc/CMakeLists.txt))
- mf release 包 (`output/{smem,hybm,acc_links}/{include,lib64}`) 已含 mmc 全部所需运行时符号

**结论: mf 仓零改动即可支持解耦。**

## 2. 解耦方案概述

```mermaid
flowchart LR
    mmcSrc[mmc 业务/UT 源码] --> mmcCmake[mmc CMake]
    mmcCmake -->|include| vendor[under_api/mf_smem/]
    mmcCmake -->|link IMPORTED| mfLib["MEMFABRIC_HYBRID_HOME_PATH/*/lib64"]
    vendor -.开发同步.-> mfRepo[mf 仓 release 头]
    mfRepo --> mfLib
```

- mmc 仓**删除 mf submodule**
- 头文件: 复用现有 `src/memcache/csrc/under_api/mf_smem/` 目录 (本就是预留 vendor 位置), 用最新 mf 公共头覆盖 / 补齐, 由开发约定保证同步
- 链接: 通过环境变量 `MEMFABRIC_HYBRID_HOME_PATH` (与 [example/cpp/CMakeLists.txt:9-13](memcache/example/cpp/CMakeLists.txt) 已用约定一致) 找 mf release 包, 用 CMake `IMPORTED` target 引入 `libmf_smem.so` / `libmf_hybm_core.so` / `libacc_tcp_net.{a,so}`
- 版本对齐: mmc `VERSION` + setup.py `memfabric_hybrid>=1.1.0` + vendor 头 `SYNC.md` 三处约束

## 3. 修改范围清单

### 3.1 新增文件 (2 项)

| 路径 | 用途 |
|------|------|
| `cmake/FindMemFabric.cmake` | 校验 `MEMFABRIC_HYBRID_HOME_PATH`, 定义 `MemFabric::smem` / `MemFabric::hybm_core` / `MemFabric::acc_tcp_net_static` IMPORTED target, 含 ABI 一致性探测 |
| `src/memcache/csrc/under_api/mf_smem/SYNC.md` | 记录 vendor 头对应的 mf 版本 / commit / 同步日期 / 同步流程 |

### 3.2 vendor 头补齐 (单一目录)

目标目录: `src/memcache/csrc/under_api/mf_smem/` (已在 [csrc/CMakeLists.txt:30](memcache/src/memcache/csrc/CMakeLists.txt) include path 中, mmc 业务 / UT 的 `#include "smem.h"` 等无需改写)

mmc 当前实际引用的 mf 公共头 (经全仓 grep):

| 头文件 | mf 源位置 | mmc 引用方 |
|--------|-----------|------------|
| `smem.h` | `mf/src/smem/include/host/` | mmc 业务 + UT |
| `smem_bm.h` | `mf/src/smem/include/host/` | mmc 业务 + UT |
| `smem_bm_def.h` | `mf/src/smem/include/host/` | mmc 业务 (vendor 已存在但旧, 需覆盖) |
| `smem_def.h` | `mf/src/smem/include/host/` | mmc 业务 |
| `smem_shm.h` | `mf/src/smem/include/host/` | mmc UT |
| `smem_shm_def.h` | `mf/src/smem/include/host/` | mmc UT shmem_wrapper |
| `smem_trans.h` / `smem_trans_def.h` | `mf/src/smem/include/host/` | 间接依赖 |
| `ptracer.h` | `mf/src/util/csrc/ptracer/include/` | `mmc_ptracer.h`, `mmc_rest_api_facade.cpp` |
| `smem_config_store.h` | `mf/src/smem/csrc/config_store/` | `mmc_meta_service.h` |
| `smem_config_store_errno.h` | `mf/src/smem/csrc/config_store/` | `mmc_rest_api_facade.cpp` |
| `smem_store_factory.h` | `mf/src/smem/csrc/config_store/` | `mmc_meta_service.cpp`, UT |
| `smem_tcp_config_store.h` | `mf/src/smem/csrc/config_store/tcp_store/` | UT `store_test.cpp` |
| `smem_message_packer.h` | `mf/src/smem/csrc/config_store/tcp_store/` | UT `store_test.cpp` |
| `acc_def.h` / `acc_log.h` / `acc_ref.h` / `acc_tcp_link.h` / `acc_tcp_request_context.h` / `acc_tcp_server.h` / `acc_tcp_shared_buf.h` | `mf/src/acc_links/include/` | mmc `net/acc_links_impl/` |
| `hybm.h` / `hybm_big_mem.h` / `hybm_data_op.h` / `hybm_def.h` | `mf/include/hybm/` 或 `mf/src/hybm/include/` | 间接依赖 |

> 同步动作: 用最新 mf 仓对应文件覆盖 / 补齐到 `under_api/mf_smem/` 根目录, 注意保持 LICENSE 头与 mf 一致 (现有 `smem_bm_def.h` 误用 mmc LICENSE 头, 需要修正)。

### 3.3 修改文件清单 (按改动量排序)

#### 3.3.1 [memcache/CMakeLists.txt](memcache/CMakeLists.txt) (根)

- 删除 202-205 行 `include_directories(${PROJECT_SMEM_SRC_BASE}/include/host ${PROJECT_UTIL_SRC_BASE})` (这两个变量来自 mf, 解耦后不存在)
- 删除 209-222 行 `set(HYBRID_SRC ...) + file(GLOB_RECURSE ALL_HEADERS ...) + include_directories(${INCLUDE_DIRS})` (整段删除, 这是当前最不可控的"全量内部头暴露")
- 在 `add_subdirectory(3rdparty)` 之前新增 `include(cmake/FindMemFabric.cmake)`

#### 3.3.2 [memcache/3rdparty/CMakeLists.txt](memcache/3rdparty/CMakeLists.txt)

- 删除 6-14 行 (整个 mf 段, 包括 `BUILD_FROM_MEMCACHE` 设置)
- 仅保留 `add_subdirectory(log)`

#### 3.3.3 [memcache/src/memcache/csrc/CMakeLists.txt](memcache/src/memcache/csrc/CMakeLists.txt)

- include 块 (14-42 行): 删除依赖 mf CMake 变量的行 — `${PROJECT_SMEM_SRC_BASE}/include/host`、`${PROJECT_SMEM_SRC_BASE}/csrc/common`、`${PROJECT_SMEM_SRC_BASE}/csrc/config_store`、`${PROJECT_UTIL_SRC_BASE}/ptracer/include`、`${PROJECT_ACCLINKS_SRC_BASE}/include`
- 链接 (104-132 行):
  - `target_link_libraries(mmc_objects PUBLIC smem)` → `MemFabric::smem`
  - `mmc_static`: `acc_tcp_net_static` → `MemFabric::acc_tcp_net_static` (同时确认 `smem_static` 是否实际未用, 评估删除)
  - `mmc_shared`: `smem_shared` → `MemFabric::smem`, `acc_tcp_net_static` → `MemFabric::acc_tcp_net_static`

#### 3.3.4 [memcache/src/memcache/csrc/daemon/CMakeLists.txt](memcache/src/memcache/csrc/daemon/CMakeLists.txt)

- 22 行: 删除 `$<TARGET_OBJECTS:ptracer_object> $<TARGET_OBJECTS:config_store_object>`
- 28 行: `acc_tcp_net_static` → `MemFabric::acc_tcp_net_static`
- 增加 `MemFabric::hybm_core` 链接 (提供 ptracer 符号)

```cmake
add_executable(mmc_meta_service ${DAEMON_SRCS})
target_link_libraries(mmc_meta_service PUBLIC
    mmc_shared pthread
    MemFabric::hybm_core
    MemFabric::acc_tcp_net_static)
```

#### 3.3.5 [memcache/test/CMakeLists.txt](memcache/test/CMakeLists.txt)

- 14-22 行 include: `${PROJECT_SMEM_SRC_BASE}/include/host` / `${PROJECT_HYBM_SRC_BASE}/include` / `${PROJECT_ACCLINKS_SRC_BASE}/include` 删除 (由 IMPORTED target 自动提供)

#### 3.3.6 [memcache/test/ut/CMakeLists.txt](memcache/test/ut/CMakeLists.txt) (UT 黑盒化, 改动量大)

- 1-9 行 GLOB: 删除 `${PROJECT_SMEM_SRC_BASE}/csrc/common/*` / `csrc/config_store/*` / `csrc/net/*` / `csrc/smem_bm/*` / `csrc/smem_shm/*` / `smem.cpp` 全部 mf 源段
- 26-51 行 include: 删除 mf csrc 内部路径 (`${PROJECT_SMEM_SRC_BASE}/csrc`、`csrc/net`、`csrc/common`、`csrc/config_store`、`csrc/under_api/hybm_core`)
- 60-64 行 `target_link_directories`: `${PROJECT_OUTPUT_PATH}/smem/lib64` → `${MEMFABRIC_HYBRID_HOME_PATH}/smem/lib64`
- 94 行 `TEST_DEPEND_LIBS`: `acc_tcp_net_static` → `MemFabric::acc_tcp_net_static`, 新增 `MemFabric::smem MemFabric::hybm_core`

涉及 mock_smem 的 testcase (需逐个评估):

- [test/ut/testcase/memcache/csrc/meta_service/CMakeLists.txt](memcache/test/ut/testcase/memcache/csrc/meta_service/CMakeLists.txt) 中 7 处用例 link `mock_smem.cpp` / `mock_smem_bm.cpp`
- 黑盒化后这些 mock 与真实 `libmf_smem.so` 同时存在符号冲突, 处理方式 (按优先级):
  1. **首选**: 改用 mockcpp `MOCKER_CPP` 运行时打桩 (见 mf 自己的 [hybm_entry_test.cpp:55,61](memcache/3rdparty/memfabric_hybrid/test/ut/testcase/hybm/hybm_entry_test.cpp) 同款用法)
  2. 链接时不链 `MemFabric::smem`, 仅由 `mock_smem.cpp` 提供符号 (适合无需真实 mf 行为的纯逻辑用例)
  3. 用例必须依赖 mf 内部状态: 迁回 mf 仓 UT
  4. 删除冗余用例

#### 3.3.7 [memcache/script/build.sh](memcache/script/build.sh)

- 入口校验 `MEMFABRIC_HYBRID_HOME_PATH` 存在且指向有效安装目录 (`smem/lib64/libmf_smem.so` 存在); 缺失时给出明确提示 "请安装 memfabric_hybrid run 包并 source set_env.sh"
- 删除 104 行 `FABRIC_PROJ_DIR=${PROJ_DIR}/3rdparty/memfabric_hybrid`
- 117/118 行 `LD_LIBRARY_PATH` 拼接路径: `${FABRIC_PROJ_DIR}/output/{smem,hybm}/lib64` → `${MEMFABRIC_HYBRID_HOME_PATH}/{smem,hybm,acc_links}/lib64` (用于 `auditwheel repair` 找依赖 .so)

#### 3.3.8 [memcache/script/build_and_pack_run.sh](memcache/script/build_and_pack_run.sh)

- 检查是否需要传递 / 校验 `MEMFABRIC_HYBRID_HOME_PATH` (如果包内嵌 mf 路径)

#### 3.3.9 [memcache/script/performance_compare.sh](memcache/script/performance_compare.sh)

- 69-71 行 `$PROJECT_FULL_PATH/output/{smem,hybm}/{include,lib64}` 改为 mf 安装路径

#### 3.3.10 [memcache/.gitmodules](memcache/.gitmodules)

- 删除 9-12 行 `[submodule "3rdparty/memfabric_hybrid"]` 条目

#### 3.3.11 [memcache/doc/build.md](memcache/doc/build.md) / README.md / doc/SECURITYNOTE.md

- [doc/build.md:29](memcache/doc/build.md) 把 `git submodule update --remote 3rdparty/memfabric_hybrid` 改为 "先安装 mf run 包, 然后 source set_env.sh"
- README.md 中相关安装步骤同步更新
- doc/SECURITYNOTE.md 中 performance_compare.sh 的来源说明同步

### 3.4 删除项

- `3rdparty/memfabric_hybrid/` submodule (含 `.git/modules/3rdparty/memfabric_hybrid`)

## 4. 影响面分析

### 4.1 编译期影响

- **正向**: mmc 不再依赖 mf 内部源码与 CMake 变量, mf 任何内部重构 (只要不破对外 ABI / 不删 install 头) 不再影响 mmc 编译
- **风险**: vendor 头与实际 `libmf_smem.so` ABI 不一致时, 链接期或运行期才能发现 (链接期的 undefined symbol 比当前编译期错误更晚暴露)

### 4.2 链接期影响

- mmc 链接的 .so 数从 1 个 (`libmf_smem.so`) 增加到 2 个 (`libmf_smem.so` + `libmf_hybm_core.so`), 因为 ptracer 符号在 hybm_core 而非 smem
- `_GLIBCXX_USE_CXX11_ABI` 必须两仓一致: mmc release 默认 `BUILD_OPEN_ABI=OFF` → `_GLIBCXX_USE_CXX11_ABI=0`, mf release 包必须用相同 ABI 编译。`FindMemFabric.cmake` 加 `nm` 抽样探测

### 4.3 运行时影响

- 无新增运行时依赖, 因为 mmc daemon 现状下也是和 `libmf_smem.so` / `libmf_hybm_core.so` 同时加载
- `mmc_meta_service` 需要在启动前 source mf 的 `set_env.sh` 让 `LD_LIBRARY_PATH` 包含 mf 安装路径 (现状一致)

### 4.4 打包影响

- wheel 打包: `auditwheel repair` 当前从 `${FABRIC_PROJ_DIR}/output/{smem,hybm}/lib64` 找依赖, 改为 `${MEMFABRIC_HYBRID_HOME_PATH}/{smem,hybm,acc_links}/lib64`; 需验证 mf release 包目录布局与现 submodule build output 一致 (经核查: 一致, 都是 `output/{smem,hybm,acc_links}/{include,lib64}`)
- run 包: 不影响, mf run 包仍由 mf 仓自己产出, mmc 不打包 mf 库

### 4.5 CI 影响

- 必须新增 "安装 mf release 包后编译 mmc" 的 job
- 可保留原 submodule job 一段时间作为回归对照, 验证通过后切默认
- CI 必须新增"vendor 头 ABI 校验" job: 用 `nm libmf_smem.so` 与 vendor 头中声明的符号比对, 防止 vendor 头与运行时 .so 漂移过大

### 4.6 UT 影响 (最大改动面)

- 主代码 UT (config / common / log / entities 等): 影响小, 仅 CMake link 切换, 不影响用例代码
- meta_service / local_service / under_api UT: 7+ 处用例改动, 需逐个评估 mock_smem 处理方式 (改 MOCKER_CPP / 不链 mf / 迁回 mf / 删除)
- 估算工作量: 主代码 UT 1 天, meta_service UT 3-5 天 (按用例数评估)

### 4.7 文档影响

- doc/build.md / README.md / doc/SECURITYNOTE.md / example/cpp/README.md / example/python/README.md 中关于 "build mf submodule" 的步骤全部改为 "安装 mf release 包"

## 5. 风险与限制

| 风险 | 等级 | 缓解措施 |
|------|------|----------|
| vendor 头与 mf 安装库不同步 (头声明的结构体 / 函数签名与 .so 实际不一致) | 高 | (1) `SYNC.md` 流程约束开发; (2) CI 加 ABI 校验脚本 (`nm` 比对); (3) mf 升级 release 时 mmc 必须同步 vendor 头 |
| `_GLIBCXX_USE_CXX11_ABI` 不一致导致 undefined symbol | 中 | `FindMemFabric.cmake` 加探测 |
| mf release 节奏变慢 / 不稳定, 阻塞 mmc 开发 | 中 | mf 必须承诺至少每月一次 release; mmc 开发期可临时指向本地 mf build output |
| UT 黑盒化后部分用例覆盖率下降 | 中 | 不能黑盒的用例迁回 mf 仓 UT, 整体覆盖率不降 |
| mf 内部 ABI 不稳定 (struct 字段重排等) | 中 | 推动 mf 仓建立 ABI 稳定性纪律, 至少 patch 版本不破 ABI |
| mmc 开发者本地缺 `MEMFABRIC_HYBRID_HOME_PATH` 直接 fail | 低 | build.sh 给出明确提示 + 文档更新 |

## 6. 实施顺序与回滚

### 6.1 实施顺序

1. **PR-1 (vendor + IMPORTED 接入, 仍保留 submodule 兼容)**: 完成 §3.1、§3.2、§3.3.1～§3.3.5、§3.3.7, 验证 release 编译通过
2. **PR-2 (UT 黑盒化, 分批可选)**: 按 §3.3.6 逐模块改造
3. **PR-3 (删除 submodule)**: 完成 §3.3.10、§3.4 + 文档更新
4. **CI 切换**: 默认走 mf release 包 job

### 6.2 回滚策略

- 保留 `feature/decouple-mf` 分支与原 main 平行
- 三个 PR 均可独立回滚, 不会进入"半解耦"无效状态
- vendor 头出错时, 紧急回滚到当前 submodule 模式只需 revert PR-3

## 7. 决策点 (评审需要回答)

1. **vendor 头同步纪律是否可接受**: mf 公共头变更时 mmc 需手动同步 + CI 校验。是否有人愿意承担 owner 角色?
2. **UT 黑盒化的优先级**: 是与解耦同 PR 落地, 还是分阶段? 是否接受"暂时跳过部分用例"?
3. **是否要求 mf 仓配合**: 当前方案要求 mf 仓零改动, 但需 mf 团队承诺 patch 版本 ABI 稳定。是否需要正式约定?
4. **CI 资源**: 是否有资源新增 "用 mf release 包编译 mmc" 的 job?

## 8. 是否值得做

值得。核心收益:

- mmc 编译不再受 mf 内部 (非 ABI) 重构波及
- 版本对齐由 vendor 头同步流程 + ABI 校验显式管理, 比 git submodule commit hash 更易理解
- mf 仓零改动, 落地阻力最小
- UT 黑盒化后 mmc 测试代码与 mf 测试代码各司其职, 符合分仓边界

主要代价: vendor 头同步纪律 + CI 增加 ABI 校验 job + UT 一次性改造工作量。

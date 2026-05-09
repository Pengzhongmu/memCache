---
name: HYBM register/unregister fix
overview: 修复 memfabric_hybrid（HYBM）中用户 host 内存通过 HalHostRegister 注册后，释放路径与 ComposeTransport MR 注销键不一致导致的映射泄漏与二次 register 失败（host_rdma、device_sdma / GVA V4 VMM 路径等均受影响）。计划包含根因分析、涉及文件与具体改动，并在确认后可同步落地一篇独立分析 Markdown。
todos:
  - id: fix-conn-release
    content: "HybmConnBasedSegment::ReleaseSliceMemory: branch user-registered HOST (gva_==0) vs mmap alloc; correct RemoveOneVaInfo type; HalHostUnregisterEx(hostVa) always when HalHostRegister was used"
    status: completed
  - id: fix-vmm-va-remove
    content: "HybmVmmBasedSegment registerSlices_ release path: add HybmVaManager::RemoveOneVaInfo symmetric to RegisterMemCommon"
    status: completed
  - id: fix-entity-free-order
    content: "MemEntityDefault::FreeLocalMemory: MR UnregisterMemoryRegion before ReleaseSliceMemory; MR key = TransformVa to HVA for HOST else vAddress_"
    status: completed
  - id: verify-ut-manual
    content: Run targeted HYBM/SMEM UT + memcache mock batch_put_from_layers stress on host_rdma and device_sdma
    status: completed
  - id: write-analysis-md
    content: Add docs/analysis_hybm_user_memory_register_unregister.md with full analysis (Chinese), diagrams, verification checklist
    status: completed
isProject: false
---

# HYBM 用户内存 register/unregister 全链路修复计划

## 背景与现象

- Python `register_buffer` → `hybm_register_local_memory` → `MemEntityDefault::RegisterLocalMemory` → `segment->RegisterMemory` → [`RegisterMemCommon`](memfabric_hybrid/src/hybm/csrc/mm/hybm_mem_segment.cpp)（HOST + `ASCEND_NPU`）调用 **`HalHostRegister(hostPtr, …, &dva)`**，并在 [`HybmVaManager::AddVaInfo`](memfabric_hybrid/src/hybm/csrc/mm/hybm_va_manager.cpp) 中同时为 **`HVM_DVA` / `HVM_HVA`** 建立索引（`gva=0` 时跳过 `HVM_GVA`）。
- `MemSlice::vAddress_` 在注释中写的是 “hostVa or deviceVa”，但在上述 HOST 注册路径里实际写入的是 **`lva = dva`**（见 [`RegisterMemCommon`](memfabric_hybrid/src/hybm/csrc/mm/hybm_mem_segment.cpp) 中 `slice = … (…, lva, …)`，`lva` 在 NPU 上等于 `HalHostRegister` 返回的 device VA）。
- Transport 侧 [`MemEntityDefault::RegisterLocalMemory`](memfabric_hybrid/src/hybm/csrc/entity/hybm_entity_default.cpp) 对 MR 注册使用的是 **`mr.addr =` 原始用户指针 `addr`（host VA）**，见约 256–263 行注释与赋值。
- 注销时 [`MemEntityDefault::FreeLocalMemory`](memfabric_hybrid/src/hybm/csrc/entity/hybm_entity_default.cpp) 调用 **`transportManager_->UnregisterMemoryRegion(memSlice->vAddress_)`**（约 289–293 行），即用 **DVA** 去 [`ComposeTransportManager::UnregisterMemoryRegion`](memfabric_hybrid/src/hybm/csrc/transport/compose/compose_transport_manager.cpp) 查找 `mrs_`，而注册键是 **host VA** → 日志 **`input address not register!`**。
- DRAM **mmap 分配** slice（[`HybmConnBasedSegment::AllocLocalMemory`](memfabric_hybrid/src/hybm/csrc/mm/hybm_conn_based_segment.cpp)）的 `MemSlice` **`gva_ != 0`**，且 **`vAddress_ = mapped`（host VA）**；与用户 **`RegisterMemory` 路径（`gva_ == 0`，`vAddress_ = dva）** 混在同一 `slices_` 中，必须用字段区分两条释放语义。

```mermaid
flowchart LR
  subgraph reg [Register path]
    hostPtr[hostPtr]
    HalReg[HalHostRegister]
    dva[DVA in MemSlice.vAddress_]
    mrReg["Compose MR key = hostPtr"]
    hostPtr --> HalReg --> dva
    hostPtr --> mrReg
  end
  subgraph bug [Current buggy free path]
    relConn["Conn ReleaseSliceMemory"]
    wrongVa["RemoveOneVaInfo(DVA, HVM_HVA)"]
    skipUnreg["HalHostUnregisterEx only if DEVICE_RDMA"]
    freeMr["UnregisterMemoryRegion(DVA)"]
    relConn --> wrongVa
    relConn --> skipUnreg
    freeMr
  end
```

---

## 根因归纳（为何 host_rdma / device_sdma / A3 都会中招）

| 层级 | 问题 | 后果 |
|------|------|------|
| [`HybmConnBasedSegment::ReleaseSliceMemory`](memfabric_hybrid/src/hybm/csrc/mm/hybm_conn_based_segment.cpp) | 对用户注册的 HOST slice：`RemoveOneVaInfo(slice->vAddress_, HVM_HVA)`，但 `vAddress_` 实为 **DVA**，type 应为 **`HVM_DVA`** 或对 **HVA** 使用正确 VA | Va 表删不干净或删错 |
| 同上 | `HalHostUnregisterEx` 仅在 `HYBM_DOP_TYPE_DEVICE_RDMA` 分支调用，且传入 **`slice->vAddress_`（DVA）**；API 需要 **host 虚地址** | **host_rdma** 等场景下常常 **根本不调用** `HalHostUnregisterEx`，或传入错误指针 → **devmm 映射泄漏** |
| [`MemEntityDefault::FreeLocalMemory`](memfabric_hybrid/src/hybm/csrc/entity/hybm_entity_default.cpp) | MR 注销使用 **`vAddress_`（DVA）**，与注册键 **host VA** 不一致 | Compose 层 MR 泄漏 / 报错 |
| 调用顺序 | 先 `ReleaseSliceMemory`（删掉 VaManager 条目）再 `UnregisterMemoryRegion`，若依赖 Transform 查 HVA 会不稳定 | 应在释放 slice **前**完成 MR 注销或事先缓存 MR 键 |

症状与 Ascend DRV 日志一致：**第二次 `HalHostRegister` 同一 host 区域 → `Local memory has been mapped` / `Mem_remote_map … ret=8`**。

**为何不只 host_rdma：**  
ConnBasedSegment 用于多种 `dataOpType`；只要走 **`HalHostRegister` + Conn DRAM** 且命中上述释放逻辑，均可能泄漏。**A3 + device_sdma** 若在 **GVA V4 + 910C** 下选用 [`HybmVmmBasedSegment`](memfabric_hybrid/src/hybm/csrc/mm/hybm_vmm_based_segment.cpp) 注册用户内存，还存在下面独立问题。

---

## 次要问题：VMM 注册用户内存未清 VaManager

[`HybmVmmBasedSegment::ReleaseSliceMemory`](memfabric_hybrid/src/hybm/csrc/mm/hybm_vmm_based_segment.cpp) 在 **`registerSlices_`** 分支（373–387 行）对 **非 HBM** 调用 `HalHostUnregisterEx(realAddr)`（`realAddr` 为用户 host 指针，正确），但 **未调用 `HybmVaManager::RemoveOneVaInfo`**。  
`RegisterMemCommon` 已 `AddVaInfo`，残留条目可能导致 **重叠检测失败**、调试困难或与后续 Transform 行为不一致。应在该分支补充与 **DVA/HVA** 一致的 Remove（推荐 **`RemoveOneVaInfo(slice->vAddress_, HVM_DVA)`** 或在 unregister 成功后 **`RemoveOneVaInfo(realAddr, HVM_HVA)`**）。

---

## 修复策略（代码改动）

### 1. [`HybmConnBasedSegment::ReleaseSliceMemory`](memfabric_hybrid/src/hybm/csrc/mm/hybm_conn_based_segment.cpp)

- **区分两种 slice**（推荐用 **`slice->gva_ == 0 && slice->memType_ == HYBM_MEM_TYPE_HOST`** 标识 **`RegisterMemCommon` 注册的 HOST 用户内存**，与 `AllocLocalMemory` 的 **非零 gva + host VA** 区分）。
- **用户注册 HOST 分支（ASCEND_NPU）**：
  - 用 **`HybmVaManager::TransformVa(slice->vAddress_, HVM_DVA, HVM_HVA)`** 得到 **`hostVa`**（失败则日志并尽力用保守策略，避免误 free）。
  - **`HalHostUnregisterEx(reinterpret_cast<void *>(hostVa), …)`** — **不再**依赖 `HYBM_DOP_TYPE_DEVICE_RDMA` 门控（凡走过 `HalHostRegister` 的 user DRAM 都应配对 unregister）。
  - **`RemoveOneVaInfo(slice->vAddress_, HVM_DVA)`**（或 `RemoveOneVaInfo(hostVa, HVM_HVA)`，二选一保证与 `AddVaInfo` 对称）。
- **mmap 分配分支**：保持 **`RemoveOneVaInfo(slice->vAddress_, HVM_HVA)`**；保留原有 **`DEVICE_RDMA` 下 `HalHostUnregisterEx(slice->vAddress_)`** 语义（此处 `vAddress_` 为 host mmap VA）。

### 2. [`HybmVmmBasedSegment::ReleaseSliceMemory`](memfabric_hybrid/src/hybm/csrc/mm/hybm_vmm_based_segment.cpp)

- 在 **`registerSlices_`** 分支，`HalHostUnregisterEx` 之后 **`registerSlices_.erase` 之前**，增加 **`HybmVaManager::RemoveOneVaInfo`**（按 **DVA** 或 **用户 host VA `realAddr`** 与 `RegisterMemCommon`/`AddVaInfo` 一致）。

### 3. [`MemEntityDefault::FreeLocalMemory`](memfabric_hybrid/src/hybm/csrc/entity/hybm_entity_default.cpp)

- **调整顺序**：在 **`ReleaseSliceMemory` 之前**调用 **`transportManager_->UnregisterMemoryRegion`**（先卸 MR，再 `HalHostUnregister` / Va 清理更符合资源依赖）。
- **MR 地址键**：与 `RegisterLocalMemory` 对齐 —— 对 **`HYBM_MEM_TYPE_HOST`**，若 **`TransformVa(vAddress_, HVM_DVA, HVM_HVA) != 0`** 则使用该 **HVA** 作为注销键；否则回退 **`vAddress_`**（覆盖 HostShm 等 **vAddress_ 已是 HVA** 的路径）。
- **`HYBM_MEM_TYPE_DEVICE`**：继续使用 **`vAddress_`**（与注册时 `mr.addr` 为 device 指针一致）。

### 4. 回归与验证

- 重跑现有 UT：[`test/ut/testcase/smem/smem_bm_test.cpp`](memfabric_hybrid/test/ut/testcase/smem/smem_bm_test.cpp) 中与 `register_user_mem` 相关用例；[`test/ut/testcase/hybm/hybm_big_mem_entry_test.cpp`](memfabric_hybrid/test/ut/testcase/hybm/hybm_big_mem_entry_test.cpp) 中 register local memory 相关用例。
- 手工 / Python：`batch_put_from_layers` / `put_from_layers` **同一进程内多次 register → put → unregister**，host_rdma 与 device_sdma（A3）各跑一轮，确认不再出现 **`Local memory has been mapped`** 与 **`UnregisterMemoryRegion failed`**。

### 5. 文档交付（你要求的 MD）

- 在仓库内新增一篇 **`docs/analysis_hybm_user_memory_register_unregister.md`**（或你指定的路径），内容包含：
  - 数据流（RegisterMemCommon / VaManager / Compose MR / HalHostRegister）
  - Conn vs VMM vs DevLegacy 行为对照表
  - 本次补丁要点与验证步骤  
  （实现阶段再写入文件；本 Plan 正文已承载核心分析，可由其精炼迁移。）

---

## 风险与说明

- **`TransformVa` 失败**：应在注销 MR 前调用（Va 信息仍在）；若失败需明确日志，并评估是否扩展 `MemSlice` 长期存储 **userHostPtr**（本次优先最小改动）。
- **非 ASCEND 编译**：`RegisterMemCommon` 中 `vAddress_` 可能已是 HVA；`FreeLocalMemory` 中 Transform 返回 0 时回退 **`vAddress_`** 应保持行为正确。

---

## 主要涉及文件

- [`memfabric_hybrid/src/hybm/csrc/mm/hybm_conn_based_segment.cpp`](memfabric_hybrid/src/hybm/csrc/mm/hybm_conn_based_segment.cpp)
- [`memfabric_hybrid/src/hybm/csrc/mm/hybm_vmm_based_segment.cpp`](memfabric_hybrid/src/hybm/csrc/mm/hybm_vmm_based_segment.cpp)
- [`memfabric_hybrid/src/hybm/csrc/entity/hybm_entity_default.cpp`](memfabric_hybrid/src/hybm/csrc/entity/hybm_entity_default.cpp)
- （可选）[`memfabric_hybrid/docs/analysis_hybm_user_memory_register_unregister.md`](memfabric_hybrid/docs/analysis_hybm_user_memory_register_unregister.md) — 完整分析 MD

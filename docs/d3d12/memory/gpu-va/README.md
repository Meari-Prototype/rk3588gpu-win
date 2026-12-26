---
id: D12-MEM-GVA
title: GPU 地址
paths:
  - mesa:src/panfrost/d3d12/d3d12_resource_rules.h
  - mesa:src/panfrost/d3d12/d3d12_heap_rules.h
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_device.c
  - mesa:src/panfrost/vulkan/panvk_va_replay.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_memory.c
  - mesa:src/panfrost/d3d12/d3d12_va_map.c
  - mesa:src/panfrost/d3d12/d3d12_reserved.c
  - mesa:src/panfrost/lib/pan_va_range.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_copy.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_so.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_video_aux.c
  - mesa:src/panfrost/d3d12/tests/d3d12_va_map_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_resource_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_heap_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_va_replay_test.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_device.h
  - mesa:src/panfrost/vulkan/panvk_device.h
  - mesa:src/panfrost/vulkan/panvk_va_budget.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
  - mesa:src/panfrost/vulkan/tests/panvk_va_budget_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_heap_rules_test.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_vm.c
  - mesa/tests/d3d12probe/d3d12probe_gva.h
  - mesa/tests/d3d12probe/hlsl/gva_root_copy.hlsl
---
# GPU 地址

GPU 地址范围的规则：运行时交下的应用堆从数据窗取 GPU 地址，驱动自建的堆与打开的堆从首窗取，或按运行时给定的地址取；运行时要求预留的地址范围取整、合并后按首窗或按地址开的数据窗移进预留池；缓冲的地址等于堆的地址加放置偏移。

## 职责

- 负责：堆的 GPU 地址按分界判据取：带运行时堆句柄、不按给定地址建的应用堆从数据窗取（`panvk_as_alloc_data`，数据窗不可用或用尽时退回首窗），其余从首窗取（`panvk_as_alloc`），对齐按堆描述（4 MiB 或 64 KiB）；堆的大小与对齐放不进一个数据窗（应用堆）或首窗（其余）时回 `E_OUTOFMEMORY`；导入失败、`pfnAllocateCb` 失败与放不下三类失败行带原因与两个地址堆的水位、按 1～8 次与 2 的幂次限频，两个地址堆跨过 50/75/90/95% 各写一行；把运行时要求预留的 GPU 地址范围 `[起点, 终点)` 按 64 KiB 取整、按地址堆裁剪（能扩数据窗时交给 PanVK 按窗切段、首窗外按地址开数据窗）、排序并合并，合并后的每条范围在内部逻辑设备建成之后、任何内部分配之前从主地址堆移进预留池，丢弃与裁掉的部分写一行，有一条占不住就让建设备失败（`E_INVALIDARG`）；资源描述的 `CreateAtVirtualAddress` 非 0 时按这个地址取址：整段落在一条预留范围里从预留池取，整段不与预留范围相交从主地址堆取，跨过预留范围的边界时取不到；缓冲的 GPU 地址等于堆的地址加放置偏移；设备级的地址查找表（每个放缓冲的堆与每个保留缓冲建成时登记一条、拆除时注销，立即写入、流输出视图与输入装配视图经它由 GPU 地址找所在的 VkBuffer 与偏移，命中保留缓冲时另交出资源本身）。
- 不负责：堆的描述与地址堆的容纳判定规则，归[堆](../heaps/README.md)（`D12-MEM-HEAP`）；本模块把判定结果接到建堆的路径上。
- 不负责：缓冲描述的校验与放置偏移，归[缓冲资源](../buffers/README.md)（`D12-MEM-BUF`）。
- 不负责：分配、页表与驻留的内核处理，归 GPU 内核驱动。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/lib/pan_va_range.h` | 预留范围裁剪的实现（`pan_va_range_clip`，只包含 `<stdint.h>`）：前端的薄包装与 PanVK 适配层的预留都调它 |
| mesa 的 `src/panfrost/d3d12/d3d12_resource_rules.h` | 本模块的纯函数：运行时预留范围的裁剪（`d3d12_resource_clip_reserved_range`，`pan_va_range_clip` 的薄包装）与取整、裁剪、合并（`d3d12_resource_merge_reserved_ranges`）；同一头文件里还有[缓冲资源](../buffers/README.md)的规则与缓冲地址的算法 |
| mesa 的 `src/panfrost/d3d12/d3d12_heap_rules.h` | 堆的地址堆容纳判定（`d3d12_heap_fits_address_range`、应用堆的 `d3d12_heap_fits_app_range`），建堆前用它拒绝放不下的堆；地址堆的四档（`d3d12_heap_va_level_bits`）与失败行的限频（`d3d12_log_burst_wanted`） |
| mesa 的 `src/panfrost/d3d12/d3d12_heap.c` | 分界判据（应用堆交 `app_data`）、建堆前读地址堆区间与统计、判定容纳、放不下时写原因并回 `E_OUTOFMEMORY`；失败行、跨档行与建成行的 `GPU address heap=` |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | 后端主表的 `address_range`、`address_stats` 与 `memory_import_ex` |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_device.c` | `panvk_d3d12_internal_address_reserve`：按 4 GiB 窗切段，首窗那段裁到地址堆（`pan_va_range_clip`），别的窗按地址开数据窗，占住的一段移进预留池，丢弃与裁掉的部分写一行；`panvk_d3d12_internal_address_range`：读出地址堆区间；`panvk_d3d12_internal_address_stats`：两个地址堆的统计 |
| mesa 的 `src/panfrost/vulkan/panvk_va_replay.h` | 主地址堆与预留池两本账的纯函数：预留、按地址判定用哪本账、取址与释放 |
| mesa 的 `src/panfrost/vulkan/panvk_va_budget.h` | 数据窗的常量（窗长、窗顶 64 KiB 隔离段、单设备 4 个）、应用内存的取址次序（`panvk_va_alloc_app`）、释放的分账（`panvk_va_free_app`）与统计填法 |
| mesa 的 `src/panfrost/vulkan/panvk_device.h` | `struct panvk_device` 的 `as`（首窗、预留池、数据堆）与取址入口 `panvk_as_alloc`、`panvk_as_alloc_data`、`panvk_as_alloc_at`、`panvk_as_free`、`panvk_as_add_data_window_at` |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_memory.c` | `panvk_d3d12_internal_memory_import_ex`：按 `kind` 自选地址或按给定地址导入内存对象，交回地址来自哪本账与失败原因；`_import`、`_import_at` 是它的薄包装 |
| mesa 的 `src/panfrost/lib/kmod/pan_wddm_vm.c` | `pan_wddm_vm_add_va_window_at`：按给定起点向 VidMm 预留一个数据窗（回放用） |
| mesa 的 `src/panfrost/d3d12/d3d12_va_map.c`、`.h` | 地址查找表：红黑树加读写锁，`d3d12_heap.c` 与 `d3d12_reserved.c` 登记与注销，`d3d12_cmd_copy.c`、`d3d12_cmd_so.c`、`d3d12_cmd_draw.c` 与 `d3d12_video_aux.c` 查找 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_va_map_test.c` | 查找表的单测（`D12-MEM-GVA (va map)`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_resource_rules_test.c` | 本模块与缓冲资源模块的单测（`D12-MEM-BUF`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_heap_test.c` | 放不进地址堆的堆回 `E_OUTOFMEMORY` 的用例；按给定地址建堆的判定与经假后端取址的用例 |
| mesa 的 `src/panfrost/vulkan/tests/panvk_va_replay_test.c` | 主地址堆与预留池两本账的单测，含数据窗里的预留 |
| mesa 的 `src/panfrost/vulkan/tests/panvk_va_budget_test.c` | 数据窗、应用内存取址次序、释放分账、统计与多设备共用窗口池的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_heap_rules_test.c` | 应用堆容纳判定、四档与限频的单测（`case_app_range_levels_burst`） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_device.h` | 内部接口的"设备"与"着色器能力"两节（子头，只经伞头 `panvk_d3d12.h` 包含）：`panvk_d3d12_internal_address_range`、`panvk_d3d12_internal_address_reserve`、`panvk_d3d12_internal_address_stats` |
| `mesa/tests/d3d12probe/d3d12probe_gva.h`、`hlsl/gva_root_copy.hlsl` | 探针 `d3d12probe -gva` 的两项子测试（`gva_high`、`gva_frag`）与根 SRV/UAV 的计算着色器 |
| `docs/d3d12/memory/gpu-va/board-checks.psd1` | 切片 `D12-MEM-GVA:gva` 的判据 |

## 本目录的文件

- [design.md](design.md)：两个地址堆与分界判据、地址取用、回放时首窗外按地址开数据窗、七种裁剪情形、多台设备与窗口池、诊断、查找表与设计选择。
- [reference.md](reference.md)：纯函数与 PanVK、kmod 入口的接口，统计与导入结果的字段，失败行、跨档行与建成行的原文，返回空的语义与常量。
- [testing.md](testing.md)：单测的用例表与开发板切片 `D12-MEM-GVA:gva`。
- [board-checks.psd1](board-checks.psd1)：切片 `D12-MEM-GVA:gva` 的判据。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）、[纹理与格式](../../textures/README.md)（`D12-TEX`）、[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）
<!-- docs-tree:deps:end -->

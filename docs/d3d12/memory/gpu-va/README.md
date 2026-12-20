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
  - mesa:src/panfrost/d3d12/d3d12_cmd_copy.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_so.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_video_aux.c
  - mesa:src/panfrost/d3d12/tests/d3d12_va_map_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_resource_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_heap_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_va_replay_test.c
---
# GPU 地址

GPU 地址范围的规则：堆的 GPU 地址从逻辑设备的地址堆取，或按运行时给定的地址取；运行时要求预留的地址范围取整、按地址堆裁剪并合并后移进预留池；缓冲的地址等于堆的地址加放置偏移。

## 职责

- 负责：堆的 GPU 地址从逻辑设备的地址堆（`panvk_as_alloc`）取，对齐按堆描述（4 MiB 或 64 KiB）；堆的大小与对齐放不进地址堆时回 `E_OUTOFMEMORY`；把运行时要求预留的 GPU 地址范围 `[起点, 终点)` 按 64 KiB 取整、按地址堆裁剪、排序并合并，合并后的每条范围在内部逻辑设备建成之后、任何内部分配之前从主地址堆移进预留池，丢弃与裁掉的部分写一行，有一条占不住就让建设备失败（`E_INVALIDARG`）；资源描述的 `CreateAtVirtualAddress` 非 0 时按这个地址取址：整段落在一条预留范围里从预留池取，整段不与预留范围相交从主地址堆取，跨过预留范围的边界时取不到；缓冲的 GPU 地址等于堆的地址加放置偏移；设备级的地址查找表（每个放缓冲的堆与每个保留缓冲建成时登记一条、拆除时注销，立即写入、流输出视图与输入装配视图经它由 GPU 地址找所在的 VkBuffer 与偏移，命中保留缓冲时另交出资源本身）。
- 不负责：堆的描述与地址堆的容纳判定规则，归[堆](../heaps/README.md)（`D12-MEM-HEAP`）；本模块把判定结果接到建堆的路径上。
- 不负责：缓冲描述的校验与放置偏移，归[缓冲资源](../buffers/README.md)（`D12-MEM-BUF`）。
- 不负责：分配、页表与驻留的内核处理，归 GPU 内核驱动。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_resource_rules.h` | 本模块的纯函数：运行时预留范围的裁剪（`d3d12_resource_clip_reserved_range`）与取整、裁剪、合并（`d3d12_resource_merge_reserved_ranges`）；同一头文件里还有[缓冲资源](../buffers/README.md)的规则与缓冲地址的算法 |
| mesa 的 `src/panfrost/d3d12/d3d12_heap_rules.h` | 堆的地址堆容纳判定（`d3d12_heap_fits_address_range`），建堆前用它拒绝放不下的堆 |
| mesa 的 `src/panfrost/d3d12/d3d12_heap.c` | 建堆前读地址堆区间、判定容纳、放不下时写原因并回 `E_OUTOFMEMORY` |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_device.c` | `panvk_d3d12_internal_address_reserve`：按地址堆裁剪，在主地址堆里占住裁后的一段并移进预留池，裁掉的部分写一行；`panvk_d3d12_internal_address_range`：读出地址堆区间 |
| mesa 的 `src/panfrost/vulkan/panvk_va_replay.h` | 主地址堆与预留池两本账的纯函数：预留、按地址判定用哪本账、取址与释放 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_memory.c` | `panvk_d3d12_internal_memory_import_at`：按给定地址导入内存对象，经 `panvk_as_alloc_at` 从两本账之一取址 |
| mesa 的 `src/panfrost/d3d12/d3d12_va_map.c`、`.h` | 地址查找表：红黑树加读写锁，`d3d12_heap.c` 与 `d3d12_reserved.c` 登记与注销，`d3d12_cmd_copy.c`、`d3d12_cmd_so.c`、`d3d12_cmd_draw.c` 与 `d3d12_video_aux.c` 查找 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_va_map_test.c` | 查找表的单测（`D12-MEM-GVA (va map)`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_resource_rules_test.c` | 本模块与缓冲资源模块的单测（`D12-MEM-BUF`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_heap_test.c` | 放不进地址堆的堆回 `E_OUTOFMEMORY` 的用例；按给定地址建堆的判定与经假后端取址的用例 |
| mesa 的 `src/panfrost/vulkan/tests/panvk_va_replay_test.c` | 主地址堆与预留池两本账的单测 |

## 本目录的文件

- [design.md](design.md)：地址堆与整窗的取值、地址取用、七种裁剪情形、查找表与设计选择。
- [reference.md](reference.md)：纯函数与两个 PanVK 入口的接口、返回空的语义与常量。
- [testing.md](testing.md)：单测的用例表与开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）、[纹理与格式](../../textures/README.md)（`D12-TEX`）、[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）
<!-- docs-tree:deps:end -->

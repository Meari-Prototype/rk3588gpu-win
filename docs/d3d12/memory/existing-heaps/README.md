---
id: D12-MEM-EXIST
title: 从已有内存建堆
paths:
  - mesa:src/panfrost/d3d12/d3d12_shared_rules.h
  - mesa:src/panfrost/d3d12/d3d12_shared.c
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/d3d12/d3d12_memory_area.c
  - driver/stdalloc.h
  - driver/alloc.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shared_rules_test.c
---
# 从已有内存建堆

`OpenExistingHeapFromAddress` 与 `OpenExistingHeapFromFileMapping` 打开的堆：运行时与驱动的调用次序、打开出的堆、放置缓冲与驻留。

## 职责

- 负责：两种打开 API 的路径——运行时经 KMT 建 `EXISTINGHEAP` 标准分配，用户态驱动在 `pfnOpenHeapAndResource` 里认出跨适配器标准分配，还原成 L0、`WRITE_BACK`、只放缓冲的堆。
- 负责：在打开的堆上放置带 `ALLOW_CROSS_ADAPTER` 的缓冲，以及应用经自己的地址与经映射读回的结果。
- 负责：三种内存来源（`VirtualAlloc` 写回、`VirtualAlloc` 写合并、匿名文件映射）在开发板上的行为与缓存一致性的结论。
- 不负责：内核驱动受理标准分配、报 `Cached`、`CpuVisible`、`PermanentSysMem` 与私有数据，归[标准分配](../../../kmd/memory/standard-allocations/README.md)（`KMD-MEM-STD`）。
- 不负责：堆描述的校验与运行时建的堆的建删，归[堆](../heaps/README.md)（`D12-MEM-HEAP`）。
- 不负责：CPU 映射与缓存属性，归[CPU 映射与缓存属性](../cpu-access/README.md)（`D12-MEM-CPU`）。
- 不负责：保留（平铺）资源，归[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）；打开的堆只放缓冲。
- 不负责：DRED 面包屑的录制与取证，归[DRED](../../integration/dred/README.md)（`D12-INTG-DRED`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shared_rules.h` | `d3d12_shared_xa_heap_open`：跨适配器标准分配的判定与还原；`d3d12_shared_open_plan`：打开的计划 |
| mesa 的 `src/panfrost/d3d12/d3d12_shared.c` | `d3d12_shared_open`：`pfnOpenHeapAndResource` 的打开实现 |
| mesa 的 `src/panfrost/d3d12/d3d12_heap.c` | `d3d12_heap_open`（`pfnOpenHeapAndResource`）、`d3d12_heap_map`（打开的堆的映射） |
| mesa 的 `src/panfrost/d3d12/d3d12_memory_area.c` | memory 一区：打开入口与私有内存大小的入口 |
| 主仓库的 `driver/stdalloc.h`、`driver/alloc.c` | 内核一侧的标准分配受理与 `RKG_STD_ALLOC_PRIV` 的填写 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shared_rules_test.c` | 打开判定的单测（`D12-SHR-RES (create)`） |

## 本目录的文件

- [design.md](design.md)：七步调用次序、三种内存来源、打开出的堆描述、放置缓冲的标志、驻留归属与缓存一致性的结论。
- [reference.md](reference.md)：两个 DDI 入口、打开入参与私有数据、打开计划、日志行与探针字段。
- [testing.md](testing.md)：打开判定的单测与开发板上的检查。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）、[纹理与格式](../../textures/README.md)（`D12-TEX`）、[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）
<!-- docs-tree:deps:end -->

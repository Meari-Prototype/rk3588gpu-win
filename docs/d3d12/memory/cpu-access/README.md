---
id: D12-MEM-CPU
title: CPU 映射与缓存属性
paths:
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/d3d12/d3d12_heap.h
  - mesa:src/panfrost/d3d12/d3d12_memory_area.c
  - mesa:src/panfrost/d3d12/d3d12_heap_rules.h
  - mesa:src/panfrost/d3d12/tests/d3d12_heap_test.c
---
# CPU 映射与缓存属性

映射与解除映射：D3D12 堆的 `pfnMapHeap` 与 `pfnUnmapHeap`，同一个堆重复映射的计数，CPU 不可见的堆的拒绝，以及一律按写合并映射。

## 职责

- 负责：`pfnMapHeap` 与 `pfnUnmapHeap` 的入参核对；同一个堆重复映射的计数与 CPU 指针；CPU 不可见的堆的拒绝；`WRITE_BACK` 的堆按写合并映射并写一行说明；未映射时解除映射的处理。
- 不负责：堆描述与堆对象的建删，归[堆](../heaps/README.md)（`D12-MEM-HEAP`）；本模块只读写堆对象的映射状态。
- 不负责：把堆包成 PanVK 的内存对象，归[内存对象互通](../memory-interop/README.md)（`D12-MEM-INTOP`）；本模块只按后端表调用映射与解除映射。
- 不负责：BO 映射由 kmod 完成，内核驱动只负责页面的缓存属性。
- 未核实：内核驱动的缓存映射；回读堆的 CPU 读仍走写合并，结果正确但读慢。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_heap.c`、`d3d12_heap.h` | 映射计数、CPU 指针、`pfnMapHeap` 与 `pfnUnmapHeap` 的实现 |
| mesa 的 `src/panfrost/d3d12/d3d12_memory_area.c` | 填表的 memory 一区：两个映射入口 |
| mesa 的 `src/panfrost/d3d12/d3d12_heap_rules.h` | `d3d12_heap_cpu_visible`：堆能否映射 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_heap_test.c` | 映射与解除映射的单测（套件里的 `D12-MEM-HEAP (object)`） |

## 本目录的文件

- [design.md](design.md)：映射计数、后端调用次序、写合并与设计选择。
- [reference.md](reference.md)：两个 DDI 入口、堆对象的映射状态、日志行与接受的取值。
- [testing.md](testing.md)：单测的用例与开发板上的检查。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）、[纹理与格式](../../textures/README.md)（`D12-TEX`）、[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）
<!-- docs-tree:deps:end -->

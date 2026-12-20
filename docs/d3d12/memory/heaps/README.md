---
id: D12-MEM-HEAP
title: 堆
paths:
  - mesa:src/panfrost/d3d12/d3d12_heap_rules.h
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/d3d12/d3d12_heap.h
  - mesa:src/panfrost/d3d12/d3d12_memory_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_heap_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_heap_test.c
---
# 堆

堆：堆描述的规则与堆对象的建删——D3D12 堆描述的校验、64 KiB 取整、GPU 地址对齐、内存对象要的 Vulkan 属性位、分配私有数据的填法、地址堆的容纳判定，以及一个堆对应的运行时分配、PanVK 内存对象与销毁次序。

## 职责

- 负责：堆描述 `D3D12DDIARG_CREATEHEAP_0001` 的逐字段校验（`ByteSize`、`Alignment`、`MemoryPool`、`CPUPageProperty`、`Flags` 与两个节点掩码）；分配大小按 64 KiB 向上取整；GPU 地址的对齐（4 MiB 对齐的堆取 4 MiB，其余 64 KiB）；内存对象要的 Vulkan 属性位；`RKG_ALLOC_PRIV2` 分配私有数据的填法；堆能否放进给定的地址堆；一个堆的运行时分配、PanVK 内存对象、GPU 地址，放缓冲的堆在整块内存上的 VkBuffer 与它在地址查找表里的一条，以及建堆失败与销毁时的收尾。
- 不负责：CPU 映射与解除映射，归[CPU 映射与缓存属性](../cpu-access/README.md)（`D12-MEM-CPU`）。
- 不负责：GPU 地址的预留与映射，归[GPU 地址](../gpu-va/README.md)（`D12-MEM-GVA`）。
- 不负责：驻留、让出与收回，归[驻留](../residency/README.md)（`D12-MEM-RES`）与[让出与收回](../offer-reclaim/README.md)（`D12-MEM-OFFER`）。
- 不负责：把堆包成 PanVK 的内存对象，归[内存对象互通](../memory-interop/README.md)（`D12-MEM-INTOP`）；本模块只按后端表调用导入与释放。
- 不负责：在堆上建资源（提交缓冲与放置缓冲），归[缓冲区](../buffers/README.md)（`D12-MEM-BUF`）。
- 不负责：纹理资源的堆，归[纹理与格式](../../textures/README.md)（`D12-TEX`）。
- 不负责：分配、页表与驻留的内核处理，归 GPU 内核驱动。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_heap_rules.h` | 本模块的纯函数：堆描述的校验、64 KiB 取整、GPU 地址对齐、Vulkan 属性位、`RKG_ALLOC_PRIV2` 的填法与地址堆的容纳判定 |
| mesa 的 `src/panfrost/d3d12/d3d12_heap.c`、`d3d12_heap.h` | 堆对象：就地构造在运行时给的私有内存里，核心层分配、后端导入、失败收尾、销毁与映射（映射归 [CPU 映射与缓存属性](../cpu-access/README.md)） |
| mesa 的 `src/panfrost/d3d12/d3d12_memory_area.c` | 填表的 memory 一区：五个堆入口（建删三个与映射两个）；建堆经 `d3d12_heap_create_runtime`，资源一步交资源模块 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_heap_rules_test.c` | 纯函数的单测（`D12-MEM-HEAP`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_heap_test.c` | 堆对象的单测（`D12-MEM-HEAP (object)`） |

## 本目录的文件

- [design.md](design.md)：校验规则、大小与对齐、分配私有数据、属性位、地址堆的容纳判定、堆对象的建删与设计选择。
- [reference.md](reference.md)：纯函数与建删三个 DDI 入口的接口、堆对象的查询函数、接受的取值、拒绝的字段与原因短语、常量与日志行。
- [testing.md](testing.md)：单测的用例表与开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）、[纹理与格式](../../textures/README.md)（`D12-TEX`）、[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）
<!-- docs-tree:deps:end -->

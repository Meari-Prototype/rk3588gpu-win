---
id: D12-MEM-RES
title: 驻留
paths:
  - mesa:src/panfrost/d3d12/d3d12_residency.c
  - mesa:src/panfrost/d3d12/d3d12_memory_area.c
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/d3d12/d3d12_resource.c
  - mesa:src/panfrost/d3d12/tests/d3d12_residency_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_rt.c
---
# 驻留

应用级驻留与逐出：`pfnMakeResident` 与 `pfnEvict` 把 D3D12 对象换成核心层分配句柄并去重，直调运行时的分页回调；分页栅栏值按 `WaitMask` 交还运行时，驱动不另等。

## 职责

- 负责：`pfnMakeResident` 与 `pfnEvict` 两个设备核心表项，以及四个入口（含让出与收回）共用的对象类型表与一遍换算。把运行时给的堆、资源与着色器可见描述符堆换算成核心层分配句柄（堆取自身的分配，资源取所在堆的分配，着色器可见描述符堆取内嵌堆的分配），同一个分配只交一次；栅栏、查询堆、没有分配的描述符堆、命令分配器、管线状态与命令签名跳过；按 `NumAdapters`、对象类型与对象状态拒绝不合格的请求，并写出对象、类型与取值；直调 `pfnMakeResidentCb` 与 `pfnEvictCb`，把分页栅栏值与等待位交还运行时。
- 负责：每个分配的驻留归谁（运行时或 kmod）的规则，见 [design.md](design.md) 的"驻留归属"。运行时建与打开的堆、着色器可见描述符堆的内嵌堆归运行时，建 BO 时带 `PAN_KMOD_BO_FLAG_RUNTIME_RESIDENCY`。
- 不负责：让出与收回，归[让出与收回](../offer-reclaim/README.md)（`D12-MEM-OFFER`）。
- 不负责：分页队列对象的建立与销毁，归[队列与同步](../../queues/README.md)（`D12-QUE`）；本模块只使用运行时给的 `pRTPagingQueue[0]`。
- 不负责：kmod 自己的驻留与分页点。kmod 第一次映射内部 BO 时走设备回调表与它自建的内核分页队列，与应用的运行时分页队列不是同一个对象（[PanVK 后端接口](../../backend/README.md)、[内存对象互通](../memory-interop/README.md)）。
- 不负责：显存的分配、页表与内核驻留，归 GPU 内核驱动。
- 范围：0109 版设备核心表没有驻留优先级项（`D3D12DDI_DEVICE_FUNCS_CORE_0109` 中没有 `pfnSetResidencyPriority`），运行时也不给每个对象的优先级，因此 `D3DDDI_MAKERESIDENT.PriorityList` 一律为空。DXGI 表里的 `pfnSetResourcePriority`、`pfnQueryResourceResidency` 归呈现区（`D12-PRES`）。
- 范围：命令队列、命令列表与表外的类型写原因并回 `E_INVALIDARG`（与参考实现相同，见 [design.md](design.md)）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_residency.c`、`d3d12_residency.h` | 两个驻留入口：对象换算与去重、参数核对、核心层回调的调用与输出回填 |
| mesa 的 `src/panfrost/d3d12/d3d12_memory_area.c` | 填表的 memory 一区：把两个驻留入口装进设备核心表 |
| mesa 的 `src/panfrost/d3d12/d3d12_heap.c` | 堆对象与它的核心层分配句柄（`d3d12_heap_allocation`）；建 BO 时给出驻留归属 |
| mesa 的 `src/panfrost/lib/kmod/pan_wddm_kmod.c` | 第一次映射时按 `PAN_KMOD_BO_FLAG_RUNTIME_RESIDENCY` 决定是否驻留（`wddm_bo_first_map_resident`） |
| mesa 的 `src/panfrost/d3d12/d3d12_resource.c` | 缓冲对象与所在堆的分配句柄（`d3d12_resource_allocation`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_residency_test.c` | 两个入口的单测（`D12-MEM-RES (object)`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_rt.c`、`.h` | 假运行时的核心层驻留与逐出回调、调用记录与返回值预设 |

## 本目录的文件

- [design.md](design.md)：对象怎样换算成分配并去重、走哪一套分页队列、输出与失败的处理、范围与不支持项。
- [reference.md](reference.md)：两个 DDI 入口的接口、对象类型、接受的取值、拒绝的原因与日志行。
- [testing.md](testing.md)：单测的用例表与开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）、[纹理与格式](../../textures/README.md)（`D12-TEX`）、[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）
<!-- docs-tree:deps:end -->

---
id: D12-MEM-OFFER
title: 让出与收回
paths:
  - mesa:src/panfrost/d3d12/d3d12_residency.c
  - mesa:src/panfrost/d3d12/d3d12_memory_area.c
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/d3d12/d3d12_heap.h
  - mesa:src/panfrost/d3d12/d3d12_resource.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
  - mesa:src/panfrost/d3d12/d3d12_device_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_memory_panvk.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_memory.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_memory.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.h
  - mesa:src/panfrost/d3d12/tests/d3d12_residency_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_rt.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend.c
---
# 让出与收回

应用级让出与收回：`pfnOfferResources` 与 `pfnReclaimResources` 把 D3D12 对象换成核心层分配句柄并去重，直调运行时的核心层让出与收回回调；kmod 这一侧只更新 BO 的已让出状态，不再经传输调一次内核。

## 职责

- 负责：`pfnOfferResources` 与 `pfnReclaimResources` 两个设备核心表项。把运行时给的堆与缓冲资源句柄换算成核心层分配句柄（堆取自身的分配，资源取所在堆的分配），同一个分配只交一次；按 `Priority`、对象类型、对象状态与背后堆的映射计数拒绝不合格的请求，并写出对象、类型与取值。
- 负责：让出之前先把 BO 记为已让出（丢整块 BO 的 CPU 映射、置已让出位），再直调 `pfnOfferAllocationsCb`；核心层回调失败时把这次刚让出的 BO 恢复为未让出。
- 负责：收回直调 `pfnReclaimAllocations2Cb`（第二参 `pRTPagingQueue[0]`），逐对象回填 `pDiscarded`、把分页栅栏值写进 `pPagingFenceValue[0]` 并按 `WaitMask` 交还运行时；受理之后把 BO 记为未让出。
- 负责：已让出的堆在收回之前拒绝 `pfnMapHeap`（kmod 让出时丢掉了整块 BO 的 CPU 映射，应用手里的指针已经失效）。
- 不负责：应用级驻留与逐出，归[驻留](../residency/README.md)（`D12-MEM-RES`）。两者共用对象换算与去重，但经过不同的核心层回调。
- 不负责：分页队列对象的建立与销毁，归[队列与同步](../../queues/README.md)（`D12-QUE`）；本模块只使用运行时给的 `pRTPagingQueue[0]`。
- 不负责：kmod 自己的 BO 让出与收回流程（先丢映射再调传输层、把分页栅栏记进 VM 的分页点）与 BO 缓存的可驱逐钩子，归[显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md)（`D3D-RES-OFFER`）。本模块只用它的状态位。
- 不负责：显存的分配、页表与内核驻留，归 GPU 内核驱动。
- 范围：对象换算用[驻留](../residency/README.md)的同一张类型表。堆（`D3D12DDI_HT_HEAP`）与资源（`D3D12DDI_HT_0012_RESOURCE`）换成分配并去重。描述符堆不让出，栅栏、查询堆、命令分配器、管线状态与命令签名没有可交的核心层分配，都跳过，收回时 `pDiscarded` 写 `FALSE`（见 [design.md](design.md)）；命令队列、命令列表与表外的类型写原因并回 `E_INVALIDARG`。
- 范围：`Priority` 只收 `D3DDDI_OFFER_PRIORITY_LOW`～`_AUTO`（1～4）。`NONE`（0）表示不让出，与越界值一样回 `E_INVALIDARG`。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_residency.c`、`d3d12_residency.h` | 两个让出与收回入口：对象换算与去重、参数核对、核心层回调的调用、逐对象输出回填与失败回滚 |
| mesa 的 `src/panfrost/d3d12/d3d12_memory_area.c` | 填表的 memory 一区：把两个入口装进设备核心表 |
| mesa 的 `src/panfrost/d3d12/d3d12_heap.c`、`d3d12_heap.h` | 堆的映射计数与已让出标记；`pfnMapHeap` 对已让出的堆回 `E_INVALIDARG` |
| mesa 的 `src/panfrost/d3d12/d3d12_resource.c`、`d3d12_resource.h` | 缓冲对象与所在堆（`d3d12_resource_heap`） |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h`、`d3d12_device_panvk.c`、`d3d12_memory_panvk.c` | 后端表的让出与收回两项（主表，分节头 `d3d12_device_backend.h` 由 `d3d12_device.h` 在原位置包含）及其 PanVK 实现 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_memory.c`、`panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_memory.h`） | `panvk_d3d12_internal_memory_offer` 与 `..._reclaim`：把内存对象的 BO 状态转给 kmod |
| mesa 的 `src/panfrost/lib/kmod/pan_wddm_kmod.c`、`pan_wddm_kmod.h` | `pan_wddm_kmod_bo_mark_offered` 与 `pan_wddm_kmod_bo_mark_reclaimed`：只改 BO 状态，不调传输层 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_residency_test.c` | 两个入口的单测（`D12-MEM-RES (object)`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_rt.c`、`.h`、`d3d12_fake_backend.c`、`.h` | 假运行时的让出与收回回调、假后端的让出与收回记录 |

## 本目录的文件

- [design.md](design.md)：对象怎样换算、让出与收回的次序、两套分页队列、失败与回滚、已让出的堆。
- [reference.md](reference.md)：两个 DDI 入口的接口、接受取值、核心层结构、拒绝的原因与日志行、kmod 的两个入口。
- [testing.md](testing.md)：单测的用例表与开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）、[纹理与格式](../../textures/README.md)（`D12-TEX`）、[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）
<!-- docs-tree:deps:end -->

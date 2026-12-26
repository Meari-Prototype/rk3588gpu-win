---
id: D12-MEM-INTOP
title: 内存对象互通
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_memory.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_memory.h
  - mesa:src/panfrost/d3d12/d3d12_memory_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
  - mesa:src/panfrost/d3d12/tests/d3d12_panvk_api_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_panvk_api_test.cpp
---
# 内存对象互通

把 D3D12 堆包成 PanVK 的内存对象，并在它的偏移上建缓冲：导入运行时的分配、打开别的进程或另一种 API 的借来分配、按属性位选内存类型、从逻辑设备的地址堆取 GPU 地址并映射、建缓冲并按偏移绑定。

## 职责

- 负责：由运行时的堆分配建 PanVK 的内存对象。`hAllocation` 是 `pfnAllocateCb` 回的分配句柄，`hResource` 是同一次分配的运行时堆资源句柄；kmod 按 owned 方式导入 BO，PanVK 的内存对象持有它。
- 负责：打开别的进程或另一种 API 已经打开的分配。`memory_open` 只借用它的存储，所有权仍归创建方；BO 以 `owned=false` 导入，释放时只 `Unlock2`。本进程的这次打开由 D3D12 前端在放掉内存对象之后按 `hRTHeap` 关。
- 负责：按调用方给的对齐从逻辑设备的 GPU 地址分配器取地址，用 `pan_kmod_vm_bind` 建立映射，填内存对象的 `addr.dev`。追踪与转储模式（`PANVK_DEBUG` 含 `trace`、`dump` 或 `sync`）下把这段映射登记给解码器，释放时由 `panvk_FreeMemory` 解除。
- 负责：按调用方给的 Vulkan 属性位选内存类型。属性位由[堆](../heaps/README.md)（`D12-MEM-HEAP`）按 `CPUPageProperty` 计算。
- 负责：映射与解除映射、释放三个动作的转发：释放调 `panvk_FreeMemory`，映射与解除映射调 `panvk_MapMemory2KHR`、`panvk_UnmapMemory2KHR`。
- 负责：在内存对象的偏移上建缓冲：调 `panvk_CreateBuffer` 与 `panvk_BindBufferMemory2`，缓冲的 GPU 地址等于内存对象的地址加偏移；销毁调 `panvk_DestroyBuffer`。缓冲的用途位一次给全：存储、统一、索引、顶点、间接、两向传输与设备地址。
- 不负责：堆描述的校验、大小取整、GPU 地址对齐与属性位的取值，归[堆](../heaps/README.md)（`D12-MEM-HEAP`）。
- 不负责：缓冲描述的校验、大小取整与放置偏移的取值，归[缓冲资源](../buffers/README.md)（`D12-MEM-BUF`）。
- 不负责：CPU 映射计数的记账与未映射时的拒绝，归[CPU 映射与缓存属性](../cpu-access/README.md)（`D12-MEM-CPU`）。
- 不负责：GPU 地址的预留范围与地址堆本身，归[GPU 地址](../gpu-va/README.md)（`D12-MEM-GVA`）。
- 不负责：运行时分配的建立与拆除。成功路径由 kmod 在最后一次放 BO 时按 `hResource` 拆分配；BO 导入成功之后的失败也由 kmod 拆掉。BO 导入之前的失败由 D3D12 前端调 `pfnDeallocateCb` 收回，导入入口的 `out_allocation_owned` 回答属于哪一种。打开的分配（`memory_open`）始终归创建方，本模块不拆、也不回答管理权。
- 不负责：Vulkan 程序的 `VkDeviceMemory` 与 `VkBuffer`。本模块的入口只被 D3D12 驱动调用。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_memory.c` | 本模块的实现：导入、打开借来的分配、释放、映射、解除映射、建缓冲、拆缓冲、让出与收回九个入口 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_memory.h`） | 内部接口的内存一节：调用规则、所有权与九个入口的声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_memory_panvk.c` | 设备后端表的内存九项：把前端的不透明句柄经 `uintptr_t` 显式换成 PanVK 类型、折算返回码，随后调本模块的九个入口 |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | `struct d3d12_device_backend` 的定义与内存九项的函数指针（经 `d3d12_device.h` 包含） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_panvk_api_test.c`、`d3d12_panvk_api_test.cpp` | 头文件单独包含与内存一节七个入口的符号解析（C 与 C++ 各一份；让出与收回由各自的用例覆盖） |

## 本目录的文件

- [design.md](design.md)：内存对象的三方所有权与销毁次序、导入与打开的流程、内存类型的选择、映射、缓冲的建立与绑定、后端表的九项、失败收尾，以及设计选择。
- [reference.md](reference.md)：九个入口的参数取值、复用的 PanVK 入口、返回值与本模块的日志行。
- [testing.md](testing.md)：电脑上的检查、两条内部接口用例覆盖的项、借用分配的用例、解码器登记的验证与开发板上要核对的项。
- [troubleshooting.md](troubleshooting.md)：已知故障的现象、原因与处理。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）、[纹理与格式](../../textures/README.md)（`D12-TEX`）、[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）
<!-- docs-tree:deps:end -->

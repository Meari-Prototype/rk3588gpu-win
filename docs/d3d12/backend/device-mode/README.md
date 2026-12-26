---
id: D12-PVK-DEV
title: 内部设备
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_device.c
  - mesa:src/panfrost/vulkan/panvk_physical_device.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.h
  - mesa:src/panfrost/d3d12/d3d12_device_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_memory_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_queue_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - mesa:src/panfrost/d3d12/tests/d3d12_panvk_device_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend.c
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_device.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_backend.h
  - mesa:src/panfrost/d3d12/d3d12_shader_backend.h
  - mesa:src/panfrost/d3d12/d3d12_rt_backend.h
  - mesa:src/panfrost/d3d12/d3d12_sparse_backend.h
  - mesa:src/panfrost/d3d12/d3d12_present_backend.h
---
# 内部设备

由 D3D12 运行时句柄建 kmod 设备与内部的 PanVK 实例、物理设备与逻辑设备，不经 Vulkan 加载器。

## 职责

- 负责：D3D12 前端要用的 PanVK 内部实例。直接调 ICD 入口 `panvk_CreateInstance`，不经 Vulkan 加载器，也不经层与实例扩展的协商。实例上挂的适配器枚举钩子由本模块建出来但从不调用。
- 负责：由已有的 kmod 设备建 PanVK 物理设备。设备指针预设进 `device->kmod.dev`，`panvk_physical_device.c` 的 `create_kmod_dev` 见到非 NULL 就直接采用，不按 LUID 另开一个。
- 负责：预设与不预设两条路径的分叉判据、kmod 设备的所有权转移，以及内部实例与物理设备的销毁。物理设备的建立入口另经 `out_adopted` 回答 kmod 设备是否已经交出去，供调用方决定收尾时删不删它。
- 负责：内部逻辑设备。直接调 ICD 入口 `panvk_CreateDevice`，不启用实例扩展；设备扩展按物理设备的报告最多启用二十六个，没有窗口系统接口，名单见 [design.md](design.md) 的"逻辑设备"。特性按物理设备的报告取交集启用一百零六项，名单见 design 的"启用特性"。图形管线状态、纹理拷贝与建设备后的核对经后端表的 `gfx_caps` 一项读取，着色器能力经 `shader_caps` 一项读取。逻辑设备按 0 个队列建，只建一次；失败时写出返回值与启用的特性。
- 负责：运行时要求预留的 GPU 地址（`pReserveRanges`）在内部逻辑设备的地址分配器里预留，排在逻辑设备之后、零顶点缓冲与绑定布局之前；有一条占不住时写出原因并让建设备失败（`E_INVALIDARG`）。
- 负责：建成之后交出内核报的 GPU 参数（GPU 号、变体号、计算核心掩码、L2 切片数、GPU 地址位数），供设备的建成行写出。
- 负责：收尾的五条逆操作与它们的次序。任一步失败与正常销毁都调同一个拆除函数 `d3d12_device_teardown_panvk`，次序固定为内部绑定布局、逻辑设备、物理设备、实例、kmod 设备与传输上下文。
- 负责：设备后端表末尾的队列五项（`queue_create`、`queue_destroy`、`queue_submit`、`timestamp_info` 与 `device_lost`）。`queue_create` 在传输的按队列区段内建出内部逻辑设备上的一条 PanVK GPU 队列；`queue_destroy`、`queue_submit`、`timestamp_info` 与 `device_lost` 转给 PanVK 一侧。队列由前端建、由前端拆，逻辑设备的销毁路径看不到它们。
- 不负责：kmod 设备本身怎样建（运行时回调 → 传输 → 内核设备），归 [D3D12 回调传输](../transport/README.md)（`D12-PVK-XPORT`）。
- 不负责：`pfnCreateDevice` 什么时候调本模块，以及失败行的步号、步名与写这一行的时机（某一步失败即写，随后拆除），归[设备创建与销毁](../../loading/device/README.md)（`D12-LOAD-DEV`）。
- 不负责：物理设备报告的扩展、特性与能力，归 PanVK 自己的按架构文件；本模块只建对象，不改它的回答。

## 代码位置

| 内容 | 位置 |
|---|---|
| 内部实例、内部物理设备、内部逻辑设备的建立与销毁，预留地址范围，交出 GPU 参数 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_device.c` |
| 物理设备的接入点：`create_kmod_dev` 采用预设 kmod 设备的分支 | mesa 的 `src/panfrost/vulkan/panvk_physical_device.c` |
| kmod 设备的建立入口 `pan_wddm_kmod_dev_create_from_d3d12` 与取 LUID 的 `pan_wddm_kmod_dev_get_luid64` | mesa 的 `src/panfrost/lib/kmod/pan_wddm_kmod.h` |
| 设备后端表：六步与它们的逆操作、GPU 参数的读取、预留地址范围的转发（`d3d12_device_backend_panvk`） | mesa 的 `src/panfrost/d3d12/d3d12_device_panvk.c` |
| 设备后端表的内存八项（导入、释放、映射、解除映射、建缓冲、拆缓冲、让出、收回），见[内存对象互通](../../memory/memory-interop/README.md) | mesa 的 `src/panfrost/d3d12/d3d12_memory_panvk.c` |
| 设备后端表的队列五项（`queue_create`、`queue_destroy`、`queue_submit`、`timestamp_info`、`device_lost`）：建队列在传输的按队列区段内调 PanVK 一侧的入口 | mesa 的 `src/panfrost/d3d12/d3d12_queue_panvk.c` |
| 七步的次序（后端六步加预留地址范围）、失败收尾、GPU 参数与未释放计数的日志 | mesa 的 `src/panfrost/d3d12/d3d12_device.c` |
| 本模块的单测 | mesa 的 `src/panfrost/d3d12/tests/d3d12_panvk_device_test.c`；设备模块一侧用假后端表核对次序，见 `src/panfrost/d3d12/tests/d3d12_fake_backend.c` |
| 上面几个文件的编译登记（新文件单独编成一份静态库，不并进 `libpanvk`） | mesa 的 `src/panfrost/d3d12/meson.build` |
| 内部接口的"设备"与"着色器能力"两节（子头，只经伞头 `panvk_d3d12.h` 包含）：`panvk_d3d12_internal_address_reserve`、`panvk_d3d12_internal_enabled_features`、`panvk_d3d12_internal_gfx_caps`、`panvk_d3d12_internal_gpu_info`、`panvk_d3d12_internal_instance_create`、`panvk_d3d12_internal_instance_destroy`等 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_device.h` |
| 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `adapter_hw`、`address_reserve`、`binding_layouts_get`、`device_lost`、`gfx_caps`、`gpu_info`等 | mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` |
| 设备后端表的 cmd 子表 `struct d3d12_cmd_backend`：本模块的 `cmd_bind_heap_sets`、`cmd_dispatch_indirect`、`cmd_push_root` | mesa 的 `src/panfrost/d3d12/d3d12_cmd_backend.h` |
| 设备后端表的 shader 子表 `struct d3d12_shader_backend`：本模块的 `gfx_shader_compile`、`gfx_shader_pair_interface`、`pipeline_describe`、`shader_compile`、`shader_destroy` | mesa 的 `src/panfrost/d3d12/d3d12_shader_backend.h` |
| 设备后端表的 rt 子表 `struct d3d12_rt_backend` | mesa 的 `src/panfrost/d3d12/d3d12_rt_backend.h` |
| 设备后端表的 sparse 子表 `struct d3d12_sparse_backend` | mesa 的 `src/panfrost/d3d12/d3d12_sparse_backend.h` |
| 设备后端表的 present 子表 `struct d3d12_present_backend`：本模块的 `cmd_blit_image`、`cmd_present_order`、`display_adapter`、`present_blt_register`、`queue_present_handles` | mesa 的 `src/panfrost/d3d12/d3d12_present_backend.h` |

- 表中路径相对 mesa 源码树的根目录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与设备](../../loading/README.md)（`D12-LOAD`）、[Vulkan 设备与内存](../../../vulkan/device-memory/README.md)（`VK-DEV`）
被依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）、[队列与同步](../../queues/README.md)（`D12-QUE`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：内部实例与逻辑设备怎样建、物理设备的接入点在哪、预设与不预设两条路径怎样分叉、逻辑设备建不建队列、六步（含零顶点缓冲）的建拆次序与 kmod 设备的所有权、任一步失败时怎样收尾、建成行里的 GPU 参数取自哪里、五类未释放计数分别计什么，以及当前实现的限制。
- [testing.md](testing.md)：电脑上的检查与验证记录。

## 术语

| 术语 | 定义 |
|---|---|
| 内部实例 | 不经 Vulkan 加载器建出来的 `VkInstance`：加载器、层与实例扩展一律不参与，由 D3D12 前端直接持有。 |
| 内部物理设备 | 由预设的 kmod 设备建出来的 `VkPhysicalDevice`，不对应 `vkEnumeratePhysicalDevices` 的任何一项，也不登记进实例的物理设备链表。 |
| 预设 kmod 设备 | 调用方已经建好、经 `device->kmod.dev` 交给物理设备使用的内核设备。D3D12 前端的设备由运行时回调建，因此不能经内核接口再开一个。 |
| 按 LUID 建 | `pan_wddm_kmod_dev_create`：用适配器 LUID 经 D3DKMT 打开适配器并建设备，Vulkan 驱动那一档采用这条。 |
| 内部逻辑设备 | 不经 Vulkan 加载器建出来的 `VkDevice`，不对应应用创建的设备，只启用二十六个既定的设备扩展。 |
| 预留地址范围 | 运行时经 `pReserveRanges` 要求驱动避开的 GPU 地址范围，在内部逻辑设备的地址分配器里预留。 |
| 适配器枚举钩子 | 实例上为 Windows 注册的 `physical_devices.enumerate`：枚举 D3DKMT 适配器、按私有数据应答头识别本驱动的适配器并各建一个物理设备。内部实例不调它。 |

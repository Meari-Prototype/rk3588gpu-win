# 内部设备的设计

本文件写 D3D12 前端怎样建 PanVK 的内部实例、物理设备与逻辑设备：为什么不经加载器与适配器枚举、kmod 设备从哪来、预设与不预设两条路径怎样分叉、逻辑设备建不建队列、启用特性表怎样按物理设备的报告取交集、六步的建拆次序与所有权、命令队列与管线状态在整台设备建拆次序里的位置、任一步失败时怎样收尾、建成行里的 GPU 参数取自哪里、销毁时哪五类对象应有未释放计数、运行时要求预留的地址怎样落到地址分配器，以及当前实现受哪些限制。检查命令与验证记录见 [testing.md](testing.md)。

## 概述

PanVK 的 Vulkan 入口假定自己是被加载器装进进程的 ICD：实例由加载器创建，物理设备由枚举钩子按适配器逐个建出来，每个物理设备的 kmod 设备由它自己按适配器 LUID 打开。D3D12 前端两个前提都不成立：它无法获得加载器的入口表，也不能经内核接口另开设备——D3D12 设备的每一次内核调用都必须走运行时给的回调。因此本模块自己建这三级对象。逻辑设备同理：它不对应应用创建的 `VkDevice`，不进 PanVK 的对象表，只启用二十六个既定扩展，窗口系统接口不参与。逻辑设备上另建四套内部绑定布局，供内部着色器编译时使用，见"建拆次序与所有权"的第 6 步。

| 对象 | 建法 | 与 Vulkan 驱动那一档的差别 |
|---|---|---|
| 内部实例 | 直接调 ICD 入口 `panvk_CreateInstance` | 加载器、层与实例扩展不参与；改用应用自己给的版本与名字 |
| kmod 设备 | `pan_wddm_kmod_dev_create_from_d3d12`（运行时回调建的） | Vulkan 那一档是 `pan_wddm_kmod_dev_create`，经 D3DKMT 按 LUID 打开适配器 |
| 内部物理设备 | `panvk_physical_device_init`，`device->kmod.dev` 预设 | 不经枚举钩子；不与 `vkEnumeratePhysicalDevices` 的任何一项对应 |
| 内部逻辑设备 | 直接调 ICD 入口 `panvk_CreateDevice`，沿用内部物理设备的 kmod 设备 | 不经加载器；只启用二十六个扩展（没有窗口系统接口）；特性按物理设备的报告取交集启用，见"启用特性"；建时不建队列，D3D12 的队列在建成之后按需建在它上面 |
| 内部绑定布局 | `panvk_d3d12_internal_binding_layouts_create`，在内部逻辑设备上建四套描述符集布局 | Vulkan 那一档不建这组布局：它们只给 D3D12 的计算着色器用 |

## 内部实例

`panvk_d3d12_internal_instance_create` 填一个 `VkInstanceCreateInfo`（应用名与引擎名都是 `rk3588gpu_umd12`，`apiVersion` 取 1.4、补丁号 0，与 `panvk_EnumerateInstanceVersion` 在所有平台上报告的主次版本相同）后调 `panvk_CreateInstance`，返回值是 `struct panvk_instance *`。

- `panvk_CreateInstance` 是 ICD 入口，`panvk_instance.c` 里定义，PanVK 的头文件不给原型，本模块在 `panvk_d3d12_device.c` 里自行声明。直接调它等于跳过 `vk_icdGetInstanceProcAddr` 与加载器，其余步骤（选项读取、入口表、驱动的构建标识、kmod 分配器）与 Vulkan 那一档完全相同。
- 实例上仍会被填上 `physical_devices.enumerate`（Windows 的适配器枚举钩子）与 `physical_devices.destroy`。本模块从不调用枚举钩子，因此不会有任何 `vkEnumeratePhysicalDevices` 可见的设备由它建出来；销毁时实例的物理设备链表是空的。
- 销毁调 `panvk_DestroyInstance`：选项、入口表与结构本身由它收尾，本模块不再单独释放。

## 物理设备的接入点

物理设备的建立全部走 PanVK 已有的 `panvk_physical_device_init`，本模块只做两件事：分配 `struct panvk_physical_device`，以及把 kmod 设备预设进去。

```c
device->kmod.dev = preset_kmod_dev;
if (preset_kmod_dev != NULL)
   device->wddm_adapter_luid = pan_wddm_kmod_dev_get_luid64(preset_kmod_dev);

/* 着色器缓存走运行时的回调，内部物理设备不打开 mesa 的磁盘缓存 */
device->skip_disk_cache = true;

result = panvk_physical_device_init(device, instance, NULL);
```

接入点在 `panvk_physical_device.c` 的 `create_kmod_dev`：`device->kmod.dev` 非 NULL 时记一行日志并直接返回成功，不再调 `pan_wddm_kmod_dev_create`。

- 内部物理设备不打开 mesa 的磁盘缓存。D3D12 的着色器缓存走运行时的回调（扩展特性表，见 [D3D12 着色器缓存回调](../../cache/shader-cache/README.md)）；`skip_disk_cache` 使 `init_shader_caches` 照算 `pipelineCacheUUID` 与 `shaderBinaryUUID`，但不建缓存。驱动再建一份会出现两份缓存与两套失效规则，见[磁盘着色器缓存](../../../umd-common/shader-compiler/disk-cache/design.md)。

- 按 LUID 另开会怎样：同一适配器上多出第二个内核设备与第二套运行时上下文，分配、驻留与分页队列分成两份，运行时的驻留计数与 D3D12 前端看到的不再一致。因此预设存在时不能另建。
- LUID 仍要填：物理设备建完之后用它填 `deviceLUID`（`panvk_physical_device.c` 里按 `pan_wddm_kmod_dev_get_luid64` 再取一遍）。预设时从设备取，取值与运行时给该适配器的 LUID 相同。
- `PANVK_DEBUG=no_user_mmap_sync` 在预设路径不生效：`create_kmod_dev` 只把这一位加进按 LUID 建设备时的 `flags`。设备已经建好，没有地方再传这个开关。限制写在这里，不另加开关。

## 两条路径的分叉判据

物理设备与逻辑设备各有一处判据，两处看的是同一件事：kmod 设备是不是调用方预设的。

物理设备：进入 `create_kmod_dev` 时 `device->kmod.dev` 是否为空。

| 情形 | `device->kmod.dev` | `create_kmod_dev` 做什么 | kmod 设备最后由谁销毁 |
|---|---|---|---|
| D3D12 前端（预设） | 非 NULL，运行时回调建的设备 | 采用，记下 `kmod.preset`，写一行 `using the caller-supplied WDDM kmod device`，返回成功 | 物理设备 |
| Vulkan 驱动（不预设） | NULL | 按 `wddm_adapter_luid` 调 `pan_wddm_kmod_dev_create` | 物理设备 |
| 预设之后物理设备建不成 | 非 NULL | 采用成功，失败发生在后面的步骤 | `panvk_physical_device_init` 的失败路径 |

- 两条路径的判据在 `create_kmod_dev` 一处，Vulkan 那一档进来时 `device->kmod.dev` 恒为空（物理设备结构由 `vk_zalloc` 建，枚举钩子只填 LUID），因此 Vulkan 的行为不变。
- 预设路径的日志不写"按 LUID 建"那两行（`D3DKMTOpenAdapterFromLuid failed`、`cannot create WDDM kmod device for adapter`）：一条不出现，就说明没有走按 LUID 建设备的路。
- 不预设那一档只用于核对 Vulkan 驱动那一档与改动前等价，D3D12 前端不可用：它的每一次内核调用都要走运行时给的回调，无法经 D3DKMT 按 LUID 打开适配器。

逻辑设备：`panvk_vX_device.c` 的 `create_device` 看物理设备的 `kmod.preset` 记号。

| 情形 | `physical_device->kmod.preset` | `create_device` 给 `device->kmod.dev` 取什么 | 拆逻辑设备时销不销毁它 |
|---|---|---|---|
| D3D12 前端 | true | 同一个 `pan_kmod_dev`（`device->kmod.dev_owned` 为 false） | 不销毁；设备归物理设备，物理设备拆除时才销毁 |
| Vulkan 驱动 | false | 按 `wddm_adapter_luid` 调 `pan_wddm_kmod_dev_create` 另开的设备（`dev_owned` 为 true） | 销毁，与改动前相同 |

- 预设时逻辑设备的 VM 仍由它自己在这个设备上建（`pan_kmod_vm_create`）：VM 是 PanVK 侧的地址堆与分页队列载体，与内核设备的个数无关。堆在预设设备上导入，VM 在同一个设备上建，两者才对得上同一套运行时上下文。
- 记号只由 `create_kmod_dev` 的采用分支置位，逻辑设备只读它，不另设开关。Vulkan 那一档的物理设备由 `vk_zalloc` 清零，记号恒为 false。

## 逻辑设备

`panvk_d3d12_internal_logical_device_create` 填一个 `VkDeviceCreateInfo` 后调 ICD 入口 `panvk_CreateDevice`，返回值是 `struct panvk_device *`；销毁调 `panvk_DestroyDevice`。

- 只启用二十六个扩展，每个都在物理设备报告时才启用：`VK_KHR_robustness2`（`nullDescriptor`）、`VK_EXT_depth_clip_enable`（`depthClipEnable`）、`VK_KHR_line_rasterization`（`rectangularLines`、`bresenhamLines`）、`VK_KHR_vertex_attribute_divisor`（两项按实例步进率特性）、`VK_KHR_maintenance8`（`maintenance8`）、`VK_KHR_maintenance9`（`maintenance9`）、`VK_EXT_mutable_descriptor_type`（`mutableDescriptorType`）、`VK_EXT_conditional_rendering`（`conditionalRendering`）、`VK_EXT_extended_dynamic_state2`（`extendedDynamicState2PatchControlPoints`）、`VK_EXT_transform_feedback`（`transformFeedback` 与 `geometryStreams`）、`VK_KHR_maintenance5`（`maintenance5`）、`VK_EXT_extended_dynamic_state`（`extendedDynamicState`）、`VK_KHR_compute_shader_derivatives`（两个计算导数特性）、`VK_KHR_shader_maximal_reconvergence`（`shaderMaximalReconvergence`）、`VK_KHR_shader_quad_control`（`shaderQuadControl`）、`VK_EXT_shader_image_atomic_int64`（`shaderImageInt64Atomics`）、`VK_EXT_shader_long_vector`（`longVector`）、`VK_KHR_fragment_shader_barycentric`（`fragmentShaderBarycentric`）、`VK_EXT_mesh_shader`（`meshShader`、`taskShader`、`meshShaderQueries` 与 `multiviewMeshShader`）、`VK_KHR_acceleration_structure`（`accelerationStructure` 与 `descriptorBindingAccelerationStructureUpdateAfterBind`）、`VK_KHR_deferred_host_operations`（加速结构的依赖，没有特性）、`VK_KHR_ray_query`（`rayQuery`）、`VK_KHR_ray_tracing_pipeline`（光追管线）、`VK_KHR_pipeline_library`（光追管线的依赖）、`VK_KHR_ray_tracing_maintenance1`（`rayTracingMaintenance1`）与 `VK_EXT_shader_viewport_index_layer`（放行 `ShaderViewportIndexLayerEXT`），扩展名单按这一次序填写；`VK_EXT_extended_dynamic_state2` 同时带 `extendedDynamicState2`。最大重汇合排在四元组控制之前：四元组控制的扩展依赖里写着最大重汇合的扩展，最大重汇合没有报告或没有启用时，四元组控制一并收成假。光线追踪的扩展按依赖次序排在网格之后：加速结构、随属的主机操作、光线查询、光追管线、管线库、维护一；光线查询、光追管线与维护一都要求加速结构已启用，管线库要求光追管线已启用。带特性结构的扩展的特性只能连同扩展一起启用：`vk_device_init` 拒绝物理设备没有报告的扩展，扩展没有启用时链上的特性结构也不挂。视口与层扩展没有特性结构，但只在交集后的 `shaderOutputViewportIndex` 与 `shaderOutputLayer` 都为真时启用，满足它同 Vulkan 1.2 特性链一起使用时的附加条件。长向量的 `VK_EXT_shader_long_vector`（`longVector`）同样只在物理设备报告时启用，见下面"6.9 的维护扩展与长向量"一节；重心坐标见"6.1 的重心坐标"一节；光线追踪见"光线追踪的三项（第 97～99 项）"一节。窗口系统接口由另外的扩展引入，因此这台设备没有可用的窗口系统入口。`vk_device_init` 仍会把 `wsi_device_entrypoints` 填进分派表，而设备没有启用相应的扩展名，`vkGetDeviceProcAddr` 按调用时的扩展标志拒绝这些入口。
- 特性按交集启用：编译、绘制、图形管线状态与纹理拷贝所需的二十项，着色器所需的二十三项（第 21～38 项与第 89～93 项）与 6.9 所需的第 94 项 `maintenance9` 和第 95 项 `longVector`、重心坐标所需的第 96 项 `fragmentShaderBarycentric`、光线追踪所需的三项（第 97～99 项），查询三项，几何与多视口五项，描述符、地址与内存模型十九项，描述符布局九项，间接绘制、条件渲染、细分与变换反馈八项，动态深度偏移、多视图与动态渲染三项，以及绘制路径的三项，都与物理设备的报告取交集，经 `VkPhysicalDeviceFeatures2` 链交给建设备。表的内容与理由见下面"启用特性"一节。
- 建内部逻辑设备时 `queueCreateInfoCount` 为 0，只建一次：`vk_device_init` 不读 `pQueueCreateInfos`，PanVK 的 `create_device`（`panvk_vX_device.c`）只在 `queueCreateInfoCount` 的循环里逐项建队列，拆设备按各族的 `queue_count`（为 0）拆，因此一个队列也不建时能建出设备。D3D12 的队列由前端在设备建成之后按需建在这台逻辑设备上：一条 D3D12 命令队列对应一条 PanVK GPU 队列（`panvk_d3d12_internal_queue_create`），拆队列必须早于拆逻辑设备。
- 建设备失败时只写一行 `internal logical device (no queue, <个数> device extensions) failed: VkResult <值>` 与启用的特性，原因（特性不符、内存不足、地址堆、kmod 设备）由 PanVK 的建设备路径写出。没有改按一个队列重建的路径：0 个队列合法，同一原因的失败重建一次仍会失败。
- 逻辑设备建出来之后才有 `device->as` 的 GPU 地址分配器，运行时要求预留的地址在它建好之后才处理，见“运行时要求预留的 GPU 地址”。

逻辑设备沿用内部物理设备的 kmod 设备：`panvk_vX_device.c` 的 `create_device` 见到物理设备的 `kmod.preset` 记号就取同一个 `pan_kmod_dev`，不按适配器 LUID 经 D3DKMT 另开。同一适配器上因此只有一个内核设备、一套运行时上下文；`device->kmod.dev_owned` 为 false，拆逻辑设备时不销毁它（两处 `pan_kmod_dev_destroy` 按这一位判），设备由物理设备的拆除路径销毁一次。VM 仍由逻辑设备在这个设备上建。不预设时（Vulkan 驱动那一档）仍按 LUID 另开、由逻辑设备自己销毁，与改动前逐行相同。

## 启用特性

内部逻辑设备启用一百零六项特性，取法是"D3D12 编译、绘制、图形管线状态、纹理拷贝、着色器、查询、几何段、多视口、细分、描述符、地址、内存模型、描述符布局、间接绘制、条件渲染、变换反馈、动态深度偏移、多视图、动态渲染、绘制路径的动态状态与光线追踪所需的名单 ∩ 物理设备的报告"：名单里的每一项，报告为真才启用；第 1 项另要求 `VK_KHR_robustness2` 被物理设备报告，前二十项里的第 15～20 项另要求所在的扩展被物理设备报告，第 31 项另要求 `VK_EXT_shader_image_atomic_int64`，第 74 项另要求 `VK_EXT_mutable_descriptor_type`，第 78 项另要求 `VK_EXT_conditional_rendering`，第 80 项另要求 `VK_EXT_extended_dynamic_state2`，第 81～82 项另要求 `VK_EXT_transform_feedback`（第 79 项 `tessellationShader`、第 81～82 项与 `geometryShader` 由 PanVK 在同一批架构与开关下报告）。第 83～85 项不挂扩展，按核心版本启用。第 86～88 项依次另要求 `VK_KHR_maintenance5`、`VK_EXT_extended_dynamic_state`、`VK_EXT_extended_dynamic_state2`。第 89～92 项依次另要求 `VK_KHR_compute_shader_derivatives`（第 89、90 项）、`VK_KHR_shader_quad_control`（第 91 项）与 `VK_KHR_shader_maximal_reconvergence`（第 92 项），四元组控制还要求最大重汇合已启用；第 93 项 `shaderStorageImageMultisample` 在 `VkPhysicalDeviceFeatures` 里，不挂扩展；第 94 项 `maintenance9` 另要求 `VK_KHR_maintenance9` 被物理设备报告，第 95 项 `longVector` 另要求 `VK_EXT_shader_long_vector` 被物理设备报告，第 96 项 `fragmentShaderBarycentric` 另要求 `VK_KHR_fragment_shader_barycentric`；第 97、99 项另要求 `VK_KHR_acceleration_structure` 被物理设备报告，第 98 项另要求 `VK_KHR_ray_query`。`VK_EXT_shader_viewport_index_layer` 的启用条件见"逻辑设备"一节。

| # | 特性 | 在哪个结构里 | 编译与绘制用它做什么 |
|---|---|---|---|
| 1 | `nullDescriptor` | `VkPhysicalDeviceRobustness2FeaturesKHR` | 编译输入的 `robust_descriptors` 与描述符降低的空描述符语义（`panvk_vX_nir_lower_descriptors.c`） |
| 2 | `vertexPipelineStoresAndAtomics` | `VkPhysicalDeviceFeatures`（`VkPhysicalDeviceFeatures2.features`） | 写内存的顶点着色器收集 `writes_memory` 并多编软件变体；绘制时绑直通几何着色器（`panvk_vs_sidefx.h`） |
| 3 | `fragmentStoresAndAtomics` | 同上 | 像素着色器写存储资源 |
| 4 | `shaderClipDistance` | 同上 | 裁剪距离的两个固定槽（`CLIP_DIST0/1`）排进 varying 缓冲；片元段的"小于 0 就丢弃"检查 |
| 5 | `shaderCullDistance` | 同上 | 剔除距离的两个固定槽与两个"在内侧"插值量槽；片元段的剔除检查 |
| 6 | `sampleRateShading` | 同上 | 按采样执行的像素着色器 |
| 7 | `shaderStorageImageReadWithoutFormat` | 同上 | 无格式的存储图像读（`TYPED_UAV_READ_WITHOUT_FORMAT` 一类选项的前提） |
| 8 | `shaderStorageImageWriteWithoutFormat` | 同上 | 无格式的存储图像写 |
| 9 | `dualSrcBlend` | 同上 | 双源混合：混合因子用 `SRC1_COLOR`、`INV_SRC1_COLOR`、`SRC1_ALPHA`、`INV_SRC1_ALPHA`（D3D12 的 `D3D12_BLEND_SRC1_*`）时 Vulkan 要求启用这一项 [参考: ext-src\vulkan-docs\chapters\framebuffer.adoc:229-255]、[参考: ext-src\vulkan-docs\chapters\framebuffer.adoc:666-667]。PanVK 报告为真（`panvk_vX_physical_device.c`） |
| 10 | `fillModeNonSolid` | `VkPhysicalDeviceFeatures` | 光栅化描述的线框（`D3D12_FILL_MODE_WIREFRAME`）。PanVK 用多边形模式的几何着色器画线框，只在 v10 且几何着色器开关 `RK_VK_GS` 打开时报告 |
| 11 | `depthClamp` | 同上 | 深度钳制：按 D3D 的规则恒开 |
| 12 | `independentBlend` | 同上 | 独立混合的各附件取值不同 |
| 13 | `logicOp` | 同上 | 混合描述的逻辑运算 |
| 14 | `wideLines` | 同上 | `QUADRILATERAL_WIDE` 线的 1.4 像素线宽 |
| 15 | `depthClipEnable` | `VkPhysicalDeviceDepthClipEnableFeaturesEXT` | `DepthClipEnable` 与钳制分开表达（`VkPipelineRasterizationDepthClipStateCreateInfoEXT`） |
| 16 | `rectangularLines` | `VkPhysicalDeviceLineRasterizationFeatures` | `QUADRILATERAL_WIDE` 与 `QUADRILATERAL_NARROW` 两种线 |
| 17 | `bresenhamLines` | 同上 | 线光栅化结构的挂载条件之一 |
| 18 | `vertexAttributeInstanceRateDivisor` | `VkPhysicalDeviceVertexAttributeDivisorFeatures` | 按实例的元素步进率不是 1 |
| 19 | `vertexAttributeInstanceRateZeroDivisor` | 同上 | 按实例的元素步进率为 0 |
| 20 | `maintenance8` | `VkPhysicalDeviceMaintenance8FeaturesKHR` | 纹理拷贝在深度或模板平面与单分量颜色格式之间录 `vkCmdCopyImage2`：没有启用时两端 aspect 必须相同（VUID-vkCmdCopyImage2-srcImage-01551），启用后放宽到 [参考: ext-src\vulkan-docs\chapters\formats.adoc:1546-1573] 的相容名单。PanVK 在 Vulkan 1.1 起报告（`panvk_vX_physical_device.c`），本身不按这一项改变任何行为 |

### 着色器特性（第 21～38 项）

这十八项供着色器模型的判定与翻译选项，次序固定，接在前二十项之后。第 89～93 项也是着色器特性，见"计算导数、四元组控制与多重采样存储图像"一节。

| # | 特性 | 在哪个结构里 | 着色器用它做什么 |
|---|---|---|---|
| 21 | `shaderInt64` | `VkPhysicalDeviceFeatures` | 64 位整数的加、乘与移位；1004 的 `Int64Ops` |
| 22 | `shaderInt16` | 同上 | `min16int` 译成真正的 16 位整数；6.0 一级的条件 |
| 23 | `shaderFloat16` | `VkPhysicalDeviceVulkan12Features` | 原生 16 位类型的条件之一 |
| 24 | `shaderInt8` | 同上 | 8 位整数类型；6.6 一级的条件 |
| 25 | `storageBuffer16BitAccess` | `VkPhysicalDeviceVulkan11Features` | 16 位存储缓冲访问；原生 16 位的条件之一 |
| 26 | `uniformAndStorageBuffer16BitAccess` | 同上 | 统一缓冲与存储缓冲里的 16 位访问 |
| 27 | `storageBuffer8BitAccess` | `VkPhysicalDeviceVulkan12Features` | 8 位存储缓冲访问 |
| 28 | `uniformAndStorageBuffer8BitAccess` | 同上 | 统一缓冲与存储缓冲里的 8 位访问 |
| 29 | `shaderBufferInt64Atomics` | 同上 | 缓冲区上的 64 位原子；6.6 一级的条件 |
| 30 | `shaderSharedInt64Atomics` | 同上 | 组共享内存上的 64 位原子；这一特性仍启用，1004 的 `AtomicInt64OnGroupShared` 另受运行时最低档约束，最高档低于 6.6 时报假 |
| 31 | `shaderImageInt64Atomics` | `VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT`（`VK_EXT_shader_image_atomic_int64`） | 存储图像上的 64 位原子；PanVK 在架构 9 及以上报告扩展与这一项，只在物理设备报告这个扩展时启用。1004 的 `AtomicInt64OnTypedResource` 的条件之一，规则见[着色器模型报告的参考](../../sm6/sm-caps/reference.md) |
| 32 | `scalarBlockLayout` | `VkPhysicalDeviceVulkan12Features` | 紧凑的 cbuffer 布局；6.0 一级的条件之一 |
| 33 | `uniformBufferStandardLayout` | 同上 | 同一用途的另一条路径；6.0 一级的条件之一 |
| 34 | `shaderSubgroupExtendedTypes` | 同上 | 子组操作的类型扩展 |
| 35 | `subgroupSizeControl` | `VkPhysicalDeviceVulkan13Features` | 子组大小控制 |
| 36 | `computeFullSubgroups` | 同上 | 计算阶段的满子组 |
| 37 | `shaderIntegerDotProduct` | 同上 | 8 位点积；翻译选项 `SHADER_I8_DOT` 的条件 |
| 38 | `shaderDemoteToHelperInvocation` | 同上 | `discard` 译成 `OpDemoteToHelperInvocation` |

- 特性链上加三个核心版本结构：`VkPhysicalDeviceVulkan11Features` 携带第 25、26、53、84 项，`VkPhysicalDeviceVulkan12Features` 携带第 23、24、27～30、32～34、41、45、46、54～73、77 项，`VkPhysicalDeviceVulkan13Features` 携带第 35～38 与 85 项；第 21、22、39、40、42～44、47～52、75、76、79、83、93 项在 `VkPhysicalDeviceFeatures`，第 31 项在 `VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT`（同结构的 `sparseImageInt64Atomics` 恒为假），第 74 项在 `VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT`，第 78 项在 `VkPhysicalDeviceConditionalRenderingFeaturesEXT`，第 80 项在 `VkPhysicalDeviceExtendedDynamicState2FeaturesEXT`（同结构的另外两位恒为假），第 81、82 项在 `VkPhysicalDeviceTransformFeedbackFeaturesEXT`，第 89、90 项在 `VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR`，第 91 项在 `VkPhysicalDeviceShaderQuadControlFeaturesKHR`，第 92 项在 `VkPhysicalDeviceShaderMaximalReconvergenceFeaturesKHR`，第 94 项在 `VkPhysicalDeviceMaintenance9FeaturesKHR`，第 95 项在 `VkPhysicalDeviceShaderLongVectorFeaturesEXT`，第 96 项在 `VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR`，第 97、99 项在 `VkPhysicalDeviceAccelerationStructureFeaturesKHR`，第 98 项在 `VkPhysicalDeviceRayQueryFeaturesKHR`。三个核心版本结构总是挂进链：交集不请求没有报告的特性，挂上不会因此拒绝建设备；可变描述符、条件渲染、补丁控制点数、变换反馈、计算导数、四元组控制、最大重汇合、图像 64 位原子、维护扩展、长向量、重心坐标、加速结构与光线查询的结构只在各自的扩展报告时挂。
- 链上不能同时出现核心版本结构与它已并入的单独扩展结构（8 位存储、64 位原子、标量布局、子组扩展类型、子组大小控制、整数点积、舍弃到辅助调用各自的结构）。VUID-VkDeviceCreateInfo-pNext-02830 与 1.1、1.3 的对应规则（-02829、-06532）对此有规定 [参考: ext-src\vulkan-docs\chapters\devsandqueues.adoc:2491-2570]。本链没有这些单独的结构，把项直接填进三个核心版本结构。
- 这二十三项与 `maintenance9`、`longVector`、`fragmentShaderBarycentric` 缺一项时，着色器模型的判定停在对应的档位，翻译选项按能力不足处理；编译时不在这一项上拒绝。规则见[着色器模型报告](../../sm6/sm-caps/design.md)（`D12-SM6-CAPS`）与[着色器模型 6.9](../../sm6/sm69/design.md)。

### 查询特性（第 39～41 项）

这三项供 D3D12 的查询：遮挡查询、管线统计查询与主机一侧的查询池复位。次序固定，接在前三十八项之后。

| # | 特性 | 在哪个结构里 | 查询用它做什么 |
|---|---|---|---|
| 39 | `occlusionQueryPrecise` | `VkPhysicalDeviceFeatures` | 遮挡查询带 `VK_QUERY_CONTROL_PRECISE_BIT` 时按逐个样本计数（[遮挡查询的设计](../../queries-indirect/occlusion/design.md)） |
| 40 | `pipelineStatisticsQuery` | 同上 | 建管线统计查询池；启用之后 PanVK 在所有片元着色器里编进统计计数（[管线统计的设计](../../queries-indirect/pipeline-stats/design.md)） |
| 41 | `hostQueryReset` | `VkPhysicalDeviceVulkan12Features` | 主机一侧复位查询池的一段；命令池的虚拟遮挡查询池在主机上整池复位用它 |

- 第 39～41 项未启用时：遮挡查询的开始仍带精确位，PanVK 不核对启用位，因此这是无效用法、逐个样本计数不保证；建统计池的人写一行原因并回 `VK_ERROR_INITIALIZATION_FAILED`，前端折算成 `E_NOTIMPL`；虚拟遮挡查询池的整池复位仍调 `vkResetQueryPool`，违反 VUID-vkResetQueryPool-None-02665。规则见[查询解析的设计](../../queries-indirect/query-resolve/design.md)。

### 几何与多视口特性（第 42～46 项）

这五项供几何段与多视口，次序固定，接在查询三项之后。

| # | 特性 | 在哪个结构里 | 用途 |
|---|---|---|---|
| 42 | `geometryShader` | `VkPhysicalDeviceFeatures` | 几何段的编译与链接。未启用时图形编译入口拒绝几何段，图形管线状态按 `gfx_caps` 的 `geometry_shader` 拒绝带几何段的管线 |
| 43 | `shaderTessellationAndGeometryPointSize` | 同上 | 与 `geometryShader` 同时报告，是几何段写点大小的前提。本驱动不在翻译里写点大小 |
| 44 | `multiViewport` | 同上 | 一次绘制可用多个视口；编译按视口号排固定 varying 槽，图形能力按它取 `maxViewports`（未启用时为 1） |
| 45 | `shaderOutputViewportIndex` | `VkPhysicalDeviceVulkan12Features`（链上已有的结构） | 顶点段等非几何段的输出写 `SV_ViewportArrayIndex` 时，翻译库加 `ShaderViewportIndexLayerEXT` 能力，系统值检查要求这一项；几何段的输出不要求。1006 的能力位按它核对 |
| 46 | `shaderOutputLayer` | 同上 | 顶点段等非几何段的输出写 `SV_RenderTargetArrayIndex` 时，翻译库加 `ShaderViewportIndexLayerEXT` 能力，系统值检查要求这一项；几何段的输出不要求 |

- 五项只在架构 10 且几何着色器开关 `RK_VK_GS` 打开时由 PanVK 报告。其它架构或开关关闭时交集取假，与名单内的其余项一样照实报 0。
- 前三个填进 `VkPhysicalDeviceFeatures`，后两个填进链上已有的 `VkPhysicalDeviceVulkan12Features`，不另挂 `VK_EXT_shader_viewport_index_layer` 的扩展结构。
- 启用 `geometryShader` 与 `multiViewport` 之后，PanVK 编所有顶点与片元着色器时都按这两位判断：`panvk_vs_sw_variant_needed` 为邻接用途多编软件变体，`panvk_fixed_varying_mask` 与 `panvk_nir_lower_fs_viewport_scissor` 按 `multiViewport` 排视口号槽与裁剪。原先把"只有顶点与像素两段的管线编出的二进制逐字节不变"当作约束，该约束不再成立；原因与代价见[几何着色器的设计](../../gs-tess-so/geometry/design.md)。
- 名单之外的特性仍不参与交集：例如 `smoothLines` 与 `robustBufferAccess2` 报告为真也不启用。

### 描述符、地址与内存模型特性（第 47～65 项）

这十九项放行翻译库在当前选项下会声明的描述符索引、地址与内存模型能力，次序固定，接在几何与多视口五项之后。

| # | 特性 | 在哪个结构里 | 用途 |
|---|---|---|---|
| 47 | `shaderImageGatherExtended` | `VkPhysicalDeviceFeatures` | `Gather` 带非常量偏移时声明 `ImageGatherExtended` |
| 48 | `imageCubeArray` | 同上 | 立方体数组纹理与 `SampledCubeArray`；也允许建立方体数组图像视图 |
| 49 | `shaderUniformBufferArrayDynamicIndexing` | 同上 | 描述符堆中统一缓冲数组的动态索引 |
| 50 | `shaderSampledImageArrayDynamicIndexing` | 同上 | 采样图像数组的动态索引 |
| 51 | `shaderStorageBufferArrayDynamicIndexing` | 同上 | 存储缓冲数组的动态索引 |
| 52 | `shaderStorageImageArrayDynamicIndexing` | 同上 | 存储图像数组的动态索引 |
| 53 | `shaderDrawParameters` | `VkPhysicalDeviceVulkan11Features` | `SV_VertexID`、`SV_InstanceID` 减去基数所需的 `DrawParameters` |
| 54 | `runtimeDescriptorArray` | `VkPhysicalDeviceVulkan12Features` | 描述符堆的运行时数组 |
| 55 | `shaderUniformTexelBufferArrayDynamicIndexing` | 同上 | 类型化统一 texel 缓冲数组的动态索引 |
| 56 | `shaderStorageTexelBufferArrayDynamicIndexing` | 同上 | 类型化存储 texel 缓冲数组的动态索引 |
| 57 | `shaderUniformBufferArrayNonUniformIndexing` | 同上 | `NonUniformResourceIndex` 访问统一缓冲数组 |
| 58 | `shaderSampledImageArrayNonUniformIndexing` | 同上 | 同上，采样图像数组 |
| 59 | `shaderStorageBufferArrayNonUniformIndexing` | 同上 | 同上，存储缓冲数组 |
| 60 | `shaderStorageImageArrayNonUniformIndexing` | 同上 | 同上，存储图像数组 |
| 61 | `shaderUniformTexelBufferArrayNonUniformIndexing` | 同上 | 同上，统一 texel 缓冲数组 |
| 62 | `shaderStorageTexelBufferArrayNonUniformIndexing` | 同上 | 同上，存储 texel 缓冲数组 |
| 63 | `bufferDeviceAddress` | 同上 | 根描述符按物理存储缓冲地址访问 |
| 64 | `vulkanMemoryModel` | 同上 | DXBC 路径与不走旧结构化器的 DXIL 路径使用 Vulkan 内存模型 |
| 65 | `vulkanMemoryModelDeviceScope` | 同上 | 允许 Vulkan 内存模型下需要设备级可见性的 UAV 屏障使用 `Device` 作用域 |

- v10 的 PanVK 报告这十九项。物理设备不报告时对应项不启用、写一行原因，设备照建；声明对应 SPIR-V 能力的码流在编译接入被拒绝。`imageCubeArray` 还关系图像视图的有效用法：未启用时不得建立 `VK_IMAGE_VIEW_TYPE_CUBE_ARRAY` [参考: ext-src\vulkan-docs\chapters\resources.adoc:6737]。
- 最后两项一起启用。只启用 `vulkanMemoryModel` 而不启用设备作用域时，Vulkan 禁止着色器使用 `Device` 内存作用域 [参考: ext-src\vulkan-docs\appendices\spirvenv.adoc:1016-1020]；两种内存模型的着色器会在同一设备上编译，因此不能只按单个着色器切换特性。
- 第 53 项放在已有的 Vulkan 1.1 结构中，其余核心版本项放在已有的 Vulkan 1.2 结构中，不另挂描述符索引、缓冲地址或内存模型的扩展结构。

### 描述符布局特性（第 66～74 项）

这九项是四套绑定布局已经使用的标志与描述符类型在 Vulkan 有效用法上的前提，次序固定，接在上一组之后。

| # | 特性 | 在哪个结构里 | 布局中的用途 |
|---|---|---|---|
| 66 | `descriptorBindingUniformBufferUpdateAfterBind` | `VkPhysicalDeviceVulkan12Features` | 统一缓冲绑定的 `UPDATE_AFTER_BIND` |
| 67 | `descriptorBindingSampledImageUpdateAfterBind` | 同上 | 采样图像绑定的 `UPDATE_AFTER_BIND` |
| 68 | `descriptorBindingStorageImageUpdateAfterBind` | 同上 | 存储图像绑定的 `UPDATE_AFTER_BIND` |
| 69 | `descriptorBindingStorageBufferUpdateAfterBind` | 同上 | 存储缓冲绑定的 `UPDATE_AFTER_BIND` |
| 70 | `descriptorBindingUniformTexelBufferUpdateAfterBind` | 同上 | 统一 texel 缓冲绑定的 `UPDATE_AFTER_BIND` |
| 71 | `descriptorBindingStorageTexelBufferUpdateAfterBind` | 同上 | 存储 texel 缓冲绑定的 `UPDATE_AFTER_BIND` |
| 72 | `descriptorBindingPartiallyBound` | 同上 | 描述符堆只填实际使用的下标 |
| 73 | `descriptorBindingVariableDescriptorCount` | 同上 | 堆布局给最大个数，建集合时给实际个数 |
| 74 | `mutableDescriptorType` | `VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT` | CBV/SRV/UAV 堆使用 `VK_DESCRIPTOR_TYPE_MUTABLE_EXT` |

- 前八项对应布局的 `UPDATE_AFTER_BIND`、`PARTIALLY_BOUND` 与 `VARIABLE_DESCRIPTOR_COUNT`；`UPDATE_AFTER_BIND_POOL` 也依赖相应的更新后绑定特性。最后一项连同 `VK_EXT_mutable_descriptor_type` 启用，扩展未报告时特性不启用、结构不挂。
- v10 的 PanVK 报告这九项及可变描述符扩展。物理设备不报告时设备照建并写原因，但使用相应标志或可变类型的布局不再满足 Vulkan 的有效用法，支持查询或建布局可以失败；不能依赖 PanVK 当前未逐项核对启用值而继续把它们当作已启用。
- 这些项只补齐现有布局需要的启用状态，不改变布局的描述符类型、个数与标志。

### 间接绘制、条件渲染与细分特性（第 75～80 项）

这六项供 `ExecuteIndirect` 的绘制签名、D3D12 的谓词与外壳域两段的编译，次序固定，接在描述符布局九项之后：

| # | 特性 | 在哪个结构里 | 用途 |
|---|---|---|---|
| 75 | `multiDrawIndirect` | `VkPhysicalDeviceFeatures` | 间接绘制的条数大于 1：PanVK 在 GPU 上按 `cs_while` 循环，`vkCmdDrawIndirect` 的合法使用要求启用这一项 |
| 76 | `drawIndirectFirstInstance` | 同上 | 间接绘制的每条命令带非 0 的首实例 |
| 77 | `drawIndirectCount` | `VkPhysicalDeviceVulkan12Features` | 带计数缓冲的间接绘制（`vkCmdDrawIndirectCount` 与带索引版本） |
| 78 | `conditionalRendering` | `VkPhysicalDeviceConditionalRenderingFeaturesEXT` | D3D12 的谓词：设与清条件渲染状态，被预测的作业在命令流里跳过 |
| 79 | `tessellationShader` | `VkPhysicalDeviceFeatures` | 外壳与域两段的编译：编译入口在它未启用时拒绝这两段（归[外壳与域着色器](../../gs-tess-so/tessellation/README.md)） |
| 80 | `extendedDynamicState2PatchControlPoints` | `VkPhysicalDeviceExtendedDynamicState2FeaturesEXT` | 补丁控制点数是设图形状态的第十项动态状态（细分管线的绘制每次另设） |

- 前两项由 PanVK 在 v10 报告，`drawIndirectCount` 只在 v10 报告；`conditionalRendering` 连同 `VK_EXT_conditional_rendering` 启用，扩展未报告时特性不启用、结构不挂；`tessellationShader` 与 `geometryShader` 同一份架构与开关的报告（架构 10 且几何着色器开关打开）；`extendedDynamicState2PatchControlPoints` 连同 `VK_EXT_extended_dynamic_state2` 启用，扩展未报告时特性不启用并写一行原因。
- `inheritedConditionalRendering` 不启用：继承的条件渲染只给 Vulkan 的次级命令缓冲用，D3D12 的谓词只设在主命令缓冲上，Bundle 里的命令随调用方列表的谓词。
- 四项的用途与谓词侧的规则见[间接绘制的设计](../../queries-indirect/draw-indirect/design.md)与[预测的设计](../../queries-indirect/predication/design.md)。

### 变换反馈特性（第 81～82 项）

这两项供流输出：变换反馈缓冲的绑定、变换反馈的开始与结束，以及第 1～3 条流的声明。次序固定，接在间接绘制、条件渲染与细分六项之后：

| # | 特性 | 在哪个结构里 | 用途 |
|---|---|---|---|
| 81 | `transformFeedback` | `VkPhysicalDeviceTransformFeedbackFeaturesEXT` | 流输出缓冲的绑定与变换反馈的开始、结束。未启用时[流输出](../../gs-tess-so/stream-output/README.md)的管线状态按图形能力的 `transform_feedback` 拒绝带流输出的管线，PanVK 一侧的三个入口也拒绝调用 |
| 82 | `geometryStreams` | 同上 | 流输出的第 1～3 条流。未启用时只有流 0 可用，声明改用其余三条流时按能力不足回 `E_NOTIMPL` |

- 两项只在架构 10 且几何着色器开关 `RK_VK_GS` 打开时由 PanVK 报告，与 `geometryShader` 同一批报告；其它架构或开关关闭时交集取假，与名单内的其余项一样照实报 0。
- 两项连同 `VK_EXT_transform_feedback` 启用：扩展未报告时特性不启用、结构不挂，也不把扩展加进设备扩展清单。
- 与这两项一起带出的属性（`VkPhysicalDeviceTransformFeedbackPropertiesEXT` 的六项上限与三个布尔位）经图形能力交回，字段见下面"图形能力"的变换反馈一行。

### 动态深度偏移、多视图与动态渲染特性（第 83～85 项）

这三项供 12_x 的三个动态状态、视图实例化与动态渲染通道，次序固定，接在变换反馈两项之后。三项都不挂扩展，按核心版本启用：

| # | 特性 | 在哪个结构里 | 用途 |
|---|---|---|---|
| 83 | `depthBiasClamp` | `VkPhysicalDeviceFeatures` | 动态深度偏移的钳位：钳位非 0 时要求它已启用（VUID-vkCmdSetDepthBias-depthBiasClamp-00790），未启用时 PanVK 一侧把钳位按 0 设并写一次原因 |
| 84 | `multiview` | `VkPhysicalDeviceVulkan11Features` | 动态渲染通道的视图掩码（视图实例化）与编译时按视图的降低 |
| 85 | `dynamicRendering` | `VkPhysicalDeviceVulkan13Features` | 本驱动一直经 `vkCmdBeginRendering` 开通道，这一条要求它已启用（VUID-vkCmdBeginRendering-dynamicRendering-06446） |

三项由物理设备的报告取交集，与名单内的其余项相同；某一项取假时对应的功能不可用（动态深度偏移的钳位按 0、视图实例化在建管线状态时按 `multiview` 未启用回 `E_NOTIMPL`、动态渲染通道的入口在 PanVK 一侧拒绝）。三项的用途与规则见[其它 12_x 选项的设计](../../cmd-12x/options-12x/design.md)与[视图实例化的设计](../../cmd-12x/view-instancing/design.md)。

### 绘制路径的特性（第 86～88 项）

这三项供绘制路径设的动态状态与绑定，次序固定，接在上一组之后。每项随自己扩展的特性结构，只在物理设备报告该扩展时启用：

| # | 特性 | 在哪个结构里 | 用途 |
|---|---|---|---|
| 86 | `maintenance5` | `VkPhysicalDeviceMaintenance5FeaturesKHR`（`VK_KHR_maintenance5`） | 点图元在顶点段不写 `PointSize` 时按 1.0 画（D3D12 的着色器不写点大小），`vkCmdBindIndexBuffer2` 的索引范围 |
| 87 | `extendedDynamicState` | `VkPhysicalDeviceExtendedDynamicStateFeaturesEXT`（`VK_EXT_extended_dynamic_state`） | 拓扑、带个数的视口与裁剪框、顶点步长、深度写入几项动态状态 |
| 88 | `extendedDynamicState2` | `VkPhysicalDeviceExtendedDynamicState2FeaturesEXT`（`VK_EXT_extended_dynamic_state2`，与第 80 项同一个结构） | 条带切断与深度偏移开关两项动态状态 |

- `maintenance5` 已并入 Vulkan 1.4，特性链不挂 `VkPhysicalDeviceVulkan14Features`，因此随扩展结构交；后两项不在任何核心版本结构里。
- 实例与设备的版本都不低于 1.3 时规范不要求后两项（内部实例取 1.4，PanVK 在 v10 报 1.4）；启用之后这些用法不再依赖版本。`maintenance5` 没有这一豁免：没有启用时，点图元要求顶点段写 `PointSize`。
- `extendedDynamicState2LogicOp` 没有用到，不启用。`smoothLines` 不在名单：PanVK 不报，D3D12 的 `ALPHA_ANTIALIASED` 线由光栅化翻译退回缺省线。
- 逐项依据（规范条款、绘制路径用到的入口与 vkd3d-proton 的做法）见[动态状态的设计](../../draw/dynamic-state/design.md)的"内部设备要启用的特性"。PanVK 与 Vulkan 运行时都不按这三项分支，启用不改变绘制的结果。

### 计算导数、四元组控制与多重采样存储图像（第 89～93 项）

这五项供 6.6～6.7 的着色器与可写多重采样纹理，次序固定，接在绘制路径三项之后。前四项随各自的扩展特性结构，在物理设备报告该扩展时启用；最后一项在核心特性结构里：

| # | 特性 | 在哪个结构里 | 用途 |
|---|---|---|---|
| 89 | `computeDerivativeGroupLinear` | `VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR`（`VK_KHR_compute_shader_derivatives`） | 计算着色器的线性组导数，6.6 一级的条件；翻译选项 `COMPUTE_SHADER_DERIVATIVES` 的 `supports_khr` |
| 90 | `computeDerivativeGroupQuads` | 同上 | 四元组组导数；能力为真时加翻译选项 `COMPUTE_SHADER_DERIVATIVES_QUAD`，为假时翻译库把二维工作组重排成线性组 |
| 91 | `shaderQuadControl` | `VkPhysicalDeviceShaderQuadControlFeaturesKHR`（`VK_KHR_shader_quad_control`） | `QuadAny`、`QuadAll` 的原生表决，6.7 一级的条件；要求最大重汇合已启用 |
| 92 | `shaderMaximalReconvergence` | `VkPhysicalDeviceShaderMaximalReconvergenceFeaturesKHR`（`VK_KHR_shader_maximal_reconvergence`） | `[WaveOpsIncludeHelperLanes]` 的执行方式，6.7 一级的条件 |
| 93 | `shaderStorageImageMultisample` | `VkPhysicalDeviceFeatures`（`core`） | 多重采样纹理的 UAV；1079 的 `WriteableMSAATexturesSupported` 的条件之一 |

- 四项扩展特性只在物理设备报告扩展时启用：计算导数扩展随 `PAN_ARCH >= 10` 报告，最大重汇合随 Vulkan 1.1 报告，四元组控制随 Vulkan 1.2 报告。四元组控制依赖最大重汇合，后者没有启用时前者收成假并写一行原因。
- `shaderStorageImageMultisample` 在 `PAN_ARCH >= 10` 报告。存储图像采样数与彩色图像采样数由 PanVK 的属性表交回，见 [SM 6.7](../../sm6/sm67/design.md)。

### 6.9 的维护扩展与长向量

| # | 特性 | 在哪个结构里 | 用途 |
|---|---|---|---|
| 94 | `maintenance9` | `VkPhysicalDeviceMaintenance9FeaturesKHR`（`VK_KHR_maintenance9`） | 16 位与 64 位位运算的向量形式，6.9 一级的条件；能力入口把它带回 `d3d12_shader_caps`，供判定 |
| 95 | `longVector` | `VkPhysicalDeviceShaderLongVectorFeaturesEXT`（`VK_EXT_shader_long_vector`） | 5～1024 个分量的长向量，6.9 一级的条件；编译入口按它放行声明 `LongVectorEXT` 的 SPIR-V |

- 只在物理设备报告 `VK_KHR_maintenance9` 时启用；没有报告时写一行原因，着色器模型的判定停在 6.9 的 `maintenance9` 一条。PanVK 报告这一项（本前端覆盖的架构都报告，代码没有 `PAN_ARCH` 条件）。
- `longVector` 只在物理设备报告 `VK_EXT_shader_long_vector` 时启用，扩展随之进入扩展名单。PanVK 在所有架构报告这个扩展、`longVector` 与 `maxVectorComponents = 1024`。没有报告时写一行原因，扩展与特性都不启用，设备仍然建成；着色器模型的判定停在 6.9 的 `longVector` 一条，编译入口拒绝声明 `LongVectorEXT` 的 SPIR-V，见[着色器模型 6.9](../../sm6/sm69/design.md)。
- `maxVectorComponents` 是属性，不在特性结构里；能力入口从物理设备的属性表读。
- `maintenance9` 与 `longVector` 都没有并入任何核心版本，只随各自的扩展结构交，链上每种结构只挂一次。

### 6.1 的重心坐标（第 96 项）

| # | 特性 | 在哪个结构里 | 用途 |
|---|---|---|---|
| 96 | `fragmentShaderBarycentric` | `VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR`（`VK_KHR_fragment_shader_barycentric`） | 片元着色器读 `BaryCoordKHR`、`BaryCoordNoPerspKHR` 与带 `PerVertexKHR` 的输入；放行 SPIR-V 的 `FragmentBarycentricKHR` 能力；能力入口把它带回 `d3d12_shader_caps` |

- 只在物理设备报告 `VK_KHR_fragment_shader_barycentric` 时启用；没有报告时特性收成假并写一行原因，前端按系统值拒绝 `SV_Barycentrics` 并拒绝建管线。PanVK 在 `PAN_ARCH >= 10` 且几何着色器开关打开时报告这个扩展。
- 重心坐标在 Mali 上没有硬件来源，由几何链模拟，见[SM 6.1～6.4 其它](../../sm6/sm61-64/design.md)。代价：读重心坐标的绘制经过几何链，性能低于普通绘制。

### 光线追踪的三项（第 97～99 项）

| # | 特性 | 在哪个结构里 | 用途 |
|---|---|---|---|
| 97 | `accelerationStructure` | `VkPhysicalDeviceAccelerationStructureFeaturesKHR`（`VK_KHR_acceleration_structure`） | 加速结构的构建与拷贝（后端表"光线追踪"一节的五个入口调 PanVK 的四个入口） |
| 98 | `rayQuery` | `VkPhysicalDeviceRayQueryFeaturesKHR`（`VK_KHR_ray_query`） | 各阶段着色器里的内联光线查询；翻译库按它放行 `RayTraversalPrimitiveCullingKHR` 能力 |
| 99 | `descriptorBindingAccelerationStructureUpdateAfterBind` | `VkPhysicalDeviceAccelerationStructureFeaturesKHR` | 加速结构描述符的更新后绑定 |

- 三项都只在物理设备报告加速结构与光线查询扩展时启用；没有报告时特性收成假，不写原因（开关关闭是正常路径，PanVK 在架构 10 及以上随 `RK_VK_RT` 报告）。后端表的五个入口另在内部逻辑设备没有启用加速结构时写原因拒绝。
- 三项的取值与 PanVK 的扩展、特性表见[光线追踪的参考](../../advanced/raytracing/reference.md)的"Vulkan 一侧的取值"。
- 能力入口不把这三项带回 `d3d12_shader_caps`：D3D12 的 `RaytracingTier` 由测试开关回答，见[能力回答](../../loading/caps/design.md)的"1006 的光线追踪层级"。

第 10～19 项、几何段与多视口的第 42、44、45、46 项由图形管线状态与建设备后的核对经后端表的 `gfx_caps` 一项读取（见下面"图形能力"）；第 20 项由[纹理拷贝](../../draw/texture-copy/reference.md)经同一项读取；第 21～38 项与第 89～93 项由前端经后端表的 `shader_caps` 一项读取（见下面"着色器能力"）；第 43 项只随启用表进入设备，前端不读。第 39～41 项不在后端表里：遮挡查询、统计池的建立与主机复位各在用到时按设备的启用位判定，见[查询解析的设计](../../queries-indirect/query-resolve/design.md)。第 75～78 项由 PanVK 的间接绘制入口与 D3D12 的设谓词入口按设备的启用位判定；第 79、80 项由图形着色器的编译入口与绘制路径按设备的启用位判定（[外壳与域着色器](../../gs-tess-so/tessellation/reference.md)）。第 81～82 项由[流输出](../../gs-tess-so/stream-output/design.md)的管线状态与 PanVK 一侧的三个入口按启用位与图形能力判定。没有启用时，图形管线状态在用到这一项时拒绝（线框、逻辑运算、独立混合与双源混合返回 `E_NOTIMPL`；带流输出而 `transformFeedback` 未启用时同样回 `E_NOTIMPL`），或退回能表达的写法并写一行（深度钳制与裁剪、矩形线、宽线），规则见[光栅化](../../gfx-pipelines/rasterizer/design.md)与[混合](../../gfx-pipelines/blend/design.md)。

启用 `fillModeNonSolid` 对所有绘制有一项影响：PanVK 在这一特性启用时为多边形模式几何着色器的朝向输出多排一个固定 varying 槽（`VARYING_SLOT_FACE`），编译（`panvk_vX_shader.c`）与绘制（`csf/panvk_vX_cmd_draw.c` 的 `get_fixed_varying_mask`）两处按同一个启用位排槽，因此不画线框的管线也多占这一槽。

启用 `fillModeNonSolid` 之后，线框的管线状态还要为顶点段多编一份软件顶点着色器变体：绘制线框时多边形模式几何着色器的派发链从它开始。Vulkan 的多边形模式可以是动态状态，PanVK 的编译回调不知道绘制会不会把它设成线框，只按设备的启用位判定（`panvk_vX_shader.c` 调 `panvk_vs_sw_variant_needed`）。D3D12 的填充模式在管线状态里是静态的，每个管线状态各编一份顶点段：图形管线状态把 `FillMode=WIREFRAME` 经后端表 `gfx_shader_compile` 的 `wireframe` 一项交下去，PanVK 一侧的图形编译入口改调 `panvk_per_arch(compile_shaders_polygon_mode)`，只在线框时为多边形模式编这份变体，实心的管线状态不编。Vulkan 的编译回调仍按"可能非 FILL"编，Vulkan 驱动的行为不变。固定 varying 槽仍按启用位排（上一段）。

双源混合要用到的内部设备特性只有 `dualSrcBlend` 一项：

- 混合状态：Vulkan 的 `VUID-VkPipelineColorBlendAttachmentState-srcColorBlendFactor-00608` 至 `-dstAlphaBlendFactor-00611` 规定，`dualSrcBlend` 没有启用时四个混合因子都不得是 SRC1 系列 [参考: ext-src\vulkan-docs\chapters\framebuffer.adoc:229-255]。同一节写明"只有启用 `dualSrcBlend` 才支持双源混合"[参考: ext-src\vulkan-docs\chapters\framebuffer.adoc:666-667]。
- 着色器：翻译库在打开双源选项时给第二个输出加 `Index` 1 装饰（[像素着色器系统值](../../gfx-shaders/ps-sysvals/design.md)的"双源混合"），SPIR-V 不为此要求额外能力 [推断]；Mesa 的前端与 Mali 编译器按 `dual_source_blend_index` 处理，不读启用特性（`pan_nir_lower_fs_outputs.c`、`bifrost_compile.c`）。
- 限值 `maxFragmentDualSrcAttachments` 是物理设备的回答（PanVK 报告为颜色附件数），不是要启用的特性。
- Mesa 的运行时与 PanVK 都不按启用特性核对混合因子，没有启用时也能建出管线；启用这一项是让内部设备的用法符合 Vulkan 的有效用法规则。

- 交集由纯函数 `panvk_d3d12_internal_enabled_features`（`panvk_d3d12_device.c`）计算：输入是物理设备的特性报告（`vk_physical_device` 的 `supported_features`，PanVK 的按架构文件回答），输出是上面的表（`panvk_d3d12.h` 的子头 `panvk_d3d12_api_device.h` 里的 `struct panvk_d3d12_enabled_features`）。名单之外的特性（例如 `smoothLines`、`robustBufferAccess2`）不参与交集，即使报告为真也不启用；启用与否不由此模块改动 PanVK 的回答。
- 建设备时经 `VkPhysicalDeviceFeatures2` 链交：基本特性填 `features2.features`，`nullDescriptor` 填链上 `VkPhysicalDeviceRobustness2FeaturesKHR` 的 `nullDescriptor`；`pEnabledFeatures` 保持空（链里已有 `VkPhysicalDeviceFeatures2` 时两者只能给一个）。运行时的 `collect_enabled_features` 把链里的取值逐项并进 `device->vk.enabled_features`——编译路径传的 `&device->vk.enabled_features` 与绘制路径读的 `dev->vk.enabled_features` 从此是同一份。
- 需要特性结构的扩展按扩展是否报告把结构挂进链；物理设备没有报告扩展时，它的特性在交集之后再收成假。`VK_EXT_shader_viewport_index_layer` 没有特性结构，只按"逻辑设备"一节的条件加入扩展名单。
- 链上每个扩展结构都要求它的扩展已启用。Vulkan 规范 `fundamentals.adoc` 对 `pNext` 链的规定是："Each structure included in the pname:pNext chain must: be defined at runtime by either: a core version which is supported; an extension which is enabled; a supported device extension in the case of physical-device-level functionality added by the device extension"。`VkDeviceCreateInfo` 是设备一级的调用，第三种情况不适用；robustness2 没有并入任何核心版本，因此 `VkPhysicalDeviceRobustness2FeaturesKHR` 只在 `VK_KHR_robustness2` 启用时挂进链。Mesa 的运行时不拦截不带扩展的结构，这一条由本模块自己遵守。
- robustness2 取 `VK_KHR_robustness2`，不取 `VK_EXT_robustness2`：后者已提升为前者，两者的结构与特性名单相同，PanVK 在同一条件下报告两者；内部设备不经加载器与层，没有只认 EXT 名的组件。两个不同时启用，同一组特性只需一个扩展定义结构。
- 报告里没有的一项写一行（特性名与报告值）、不启用，设备照建。启用没有报告的特性会被 `vk_physical_device_check_device_features` 以 `VK_ERROR_FEATURE_NOT_PRESENT` 拒绝，建设备失败，因此先取交集再交链。
- 建成行写出启用的扩展，并逐项写出一百零六项的启用与否：`internal logical device ready: no queue, device extensions: VK_KHR_robustness2 VK_EXT_depth_clip_enable VK_KHR_line_rasterization VK_KHR_vertex_attribute_divisor VK_KHR_maintenance8 VK_KHR_maintenance9 VK_EXT_mutable_descriptor_type VK_EXT_conditional_rendering VK_EXT_extended_dynamic_state2 VK_EXT_transform_feedback VK_KHR_maintenance5 VK_EXT_extended_dynamic_state VK_KHR_compute_shader_derivatives VK_KHR_shader_maximal_reconvergence VK_KHR_shader_quad_control VK_EXT_shader_image_atomic_int64 VK_EXT_shader_long_vector VK_KHR_fragment_shader_barycentric VK_KHR_acceleration_structure VK_KHR_deferred_host_operations VK_KHR_ray_query VK_KHR_ray_tracing_maintenance1 VK_EXT_shader_viewport_index_layer (no window system interface), enabled features: nullDescriptor=1, vertexPipelineStoresAndAtomics=1, ...`（=1 启用、=0 报告里没有而没有启用）。上板时按这一行核对启用的名单。
- 单测：交集函数逐项（报告为真、为假、名单之外）、假 kmod 设备上建成设备后的 `enabled_features`、启用的扩展与图形能力在 `D12-PVK-DEV`（`tests/d3d12_panvk_device_test.c`）；裁剪与剔除距离的编译差分在 `D12-GSH-COMP`（`tests/d3d12_gfx_shader_compile_test.c`）。

## 图形能力

后端表的 `gfx_caps` 一项（`bool (*gfx_caps)(struct d3d12_device *, struct d3d12_gfx_caps *)`）交出图形管线状态的翻译与纹理拷贝要判的内部设备能力，结构 `struct d3d12_gfx_caps` 在前端头 `d3d12_gfx_caps.h`，不引 Vulkan 头。PanVK 一侧由 `panvk_d3d12_internal_gfx_caps`（`panvk_d3d12_device.c`）回答：

| 字段 | 取值 |
|---|---|
| `fill_mode_non_solid`、`depth_clamp`、`depth_clip_enable`、`logic_op`、`independent_blend`、`dual_src_blend`、`rectangular_lines`、`bresenham_lines`、`wide_lines` | 逻辑设备的启用特性（`device->vk.enabled_features`），即上表的交集 |
| `smooth_lines` | 恒为假：名单不含 `smoothLines`，PanVK 也不报告 |
| `maintenance8` | 逻辑设备的启用特性 `maintenance8`；[纹理拷贝](../../draw/texture-copy/reference.md)据此决定深度或模板平面与颜色之间的拷贝能否录，录纹理之间的拷贝时取一次 |
| `geometry_shader` | 启用特性 `geometryShader`；[几何着色器](../../gs-tess-so/geometry/README.md)的管线状态据此判断带几何段的管线能否建成 |
| `multi_viewport` | 启用特性 `multiViewport`；[动态状态](../../draw/dynamic-state/README.md)按它计算视口与裁剪框的有效上限，未启用时为 1 |
| `max_viewports` | 启用多视口时取物理设备的 `maxViewports`，否则为 1；有效上限再截到 16 |
| `shader_output_viewport_index`、`shader_output_layer` | 启用特性里 `VkPhysicalDeviceVulkan12Features` 的同名两项；几何段写视口号与层号时要求。建设备后的核对读这两项，与 1006 的回答比对，见[能力回答的设计](../../loading/caps/design.md)的"1006 的视口号与层号输出能力" |
| `vertex_input` | `max_bindings`、`max_attributes`、`max_binding_stride`、`max_divisor` 取物理设备的属性（`maxVertexInputBindings` 等），`zero_divisor` 取启用特性；没有启用 `vertexAttributeInstanceRateDivisor` 时 `max_divisor` 为 0 |
| `transform_feedback`、`geometry_streams` | 启用特性的 `transformFeedback` 与 `geometryStreams`；[流输出](../../gs-tess-so/stream-output/README.md)的管线状态据此校验声明，PanVK 一侧的三个入口据此判断能否绑缓冲与开始 |
| `xfb_queries`、`xfb_rasterization_stream_select`、`xfb_streams_lines_triangles`、`max_xfb_streams`、`max_xfb_buffers`、`max_xfb_buffer_size`、`max_xfb_stream_data_size`、`max_xfb_buffer_data_size`、`max_xfb_buffer_data_stride` | 物理设备的 `VkPhysicalDeviceTransformFeedbackPropertiesEXT`，与 `transformFeedback` 取与；`transformFeedback` 未启用时这九项与 `geometry_streams` 全为 0 |

逻辑设备不在、或输出为空时返回假并写一行，图形管线状态据此返回 `E_FAIL`，纹理拷贝按 `maintenance8` 未启用处理。

## 着色器能力

后端表的 `shader_caps` 一项（`bool (*shader_caps)(struct d3d12_device *, struct d3d12_shader_caps *)`）提供内部逻辑设备的着色器能力，结构 `struct d3d12_shader_caps` 在前端头 `d3d12_shader_caps.h`，不引 Vulkan 头。PanVK 一侧由 `panvk_d3d12_internal_shader_caps`（`panvk_d3d12_device.c`）回答：特性位取设备的启用特性表（`device->vk.enabled_features`），属性取物理设备的属性表（`device->vk.physical->properties`）。

| 字段组 | 取值 |
|---|---|
| 二十三项特性 | 第 21～38 项与第 89～93 项同名，取启用值；不在名单里的特性一律为假 |
| `maintenance9` | 取启用值（第 94 项）；架构 10 及以上为真 |
| `fragment_shader_barycentric` | 取启用值 `fragmentShaderBarycentric`（第 96 项）；架构 10 及以上且几何开关打开时为真 |
| `long_vector` | 取启用值 `longVector`（第 95 项）；PanVK 报告长向量时为真 |
| `max_vector_components` | `long_vector` 为真时取物理设备的 `maxVectorComponents`（1024），否则为 4 |
| 计算导数两项、`shader_draw_parameters`、`maintenance8` | 取启用值；架构 10 及以上为真 |
| 最大重汇合、四元组控制、多重采样存储图像 | 取启用值；架构 10 及以上为真 |
| 图像 64 位原子 | 取启用值 `shaderImageInt64Atomics`（第 31 项）；PanVK 在架构 9 及以上报告 `VK_EXT_shader_image_atomic_int64` 与这一项，内部设备随扩展启用，因此为真 |
| `storage_image_sample_counts`、`sampled_image_color_sample_counts` | 物理设备属性的两个采样数掩码；v10 上都是 1 倍与 4 倍 |
| `min_subgroup_size`、`max_subgroup_size` | 物理设备属性，PanVK 在架构 9 及以上都是 16 |
| `required_subgroup_size_in_compute` | `requiredSubgroupSizeStages` 是否含计算阶段 |
| `subgroup_supported_stages`、`subgroup_supported_operations` | 物理设备属性的位，用 `d3d12_sm_rules.h` 的常量比较 |
| `denorm_behavior_independence`、两项 FP32 反规格化 | 物理设备属性，前者取枚举的数值原值 |

建设备时在内部逻辑设备建成之后调一次：把能力换成判定输入，判定一次，最高一档、第一个不满足的条件名与能力结构都存进设备对象。建成行写 `pfnCreateDevice: shader model 6.9 (no condition unmet)`；判定停在某一条时写 `<x.y> (capped by <条件名>)`，例如内部设备没有启用 `longVector` 时为 `6.8 (capped by longVector)`。能力取不到时按 6.0 处理并写一行原因，建设备不失败。判定的规则与两处来源见[着色器模型报告](../../sm6/sm-caps/design.md)（`D12-SM6-CAPS`）与[着色器模型 6.9](../../sm6/sm69/design.md)。

逻辑设备不在、或输出为空时返回假并写一行原因，`out` 不改。

后端表的 `adapter_hw` 一项（`bool (*adapter_hw)(struct d3d12_device *, struct d3d12_caps_adapter_hw *)`）提供打开适配器时读到的硬件事实（GPU 号与着色核掩码的快照）。真后端经设备上的适配器指针调 `d3d12_adapter_hw`；单测的假后端返回可设置的取值，缺省是开发板实测的 GPU 号 `0xa8670005`。建设备时在 `shader_caps` 之后调一次，按 `d3d12_sm_rules_for_adapter` 计算适配器回答的着色器模型，与设备上的结果不同时写一行原因。用途：能力回答（`pfnGetCaps`）按这一份硬件事实回答，建设备时用同一份核对，两处不会因输入不同而不一致。

## 后端适配层的公共头

设备后端表 `d3d12_device_backend_panvk` 的各项分布在 `src/panfrost/d3d12/` 的九个 `*_panvk.c` 文件里（设备、内存、着色器、队列、绑定、命令、纹理、绘制、呈现）。它们共用一份头 `d3d12_panvk_backend.h`，只在 `libd3d12_panvk_dev` 这一份静态库里包含：

| 内容 | 名字 | 规则 |
|---|---|---|
| 后端各项的原型 | `d3d12_panvk_memory_import` 等，另有 `d3d12_panvk_draw_dsv_formats` 与 `d3d12_device_backend_panvk` 的声明 | 定义文件与填后端表的 `d3d12_device_panvk.c` 都包含本头。定义与原型的签名不一致时，定义所在的文件编译失败；后端表的成员类型与原型不一致时，`d3d12_device_panvk.c` 的初始化编译失败 |
| 返回码折算 | `static inline HRESULT d3d12_panvk_hr(VkResult)` | `VK_SUCCESS` 折成 `S_OK`；`VK_ERROR_OUT_OF_HOST_MEMORY`、`VK_ERROR_OUT_OF_DEVICE_MEMORY` 折成 `E_OUTOFMEMORY`；其余折成 `E_FAIL`。队列一节的 `queue_submit` 与 `queue_destroy` 两项另有两个码，见下面"后端表的队列五项" |
| 设备检查 | 宏 `D3D12_PANVK_HAS_DEVICE(dev)`，展开为 `d3d12_panvk_has_device(dev, __func__)` | 设备对象与内部逻辑设备都在时为真。为空时写一行 `<入口名>: cannot use the internal PanVK device: dev is <指针>, logical device is <指针>, return E_FAIL (0x80004005)`，调用方回 `E_FAIL`。去重的调用点取入口名，每个入口各写第一次 |
| 句柄换算 | 宏 `D3D12_PANVK_TO_VK(type, ptr)`、`D3D12_PANVK_FROM_VK(handle)` | 前端按 `void *` 存与传的 `VkDeviceMemory`、`VkBuffer`、`VkImage`、`VkImageView` 两个方向都经 `uintptr_t` 显式换算，见下文 |
| 格式换算 | `static inline VkFormat d3d12_panvk_vk_format(enum pipe_format)`；渲染目标另有 `d3d12_panvk_rtv_vk_format(uint32_t dxgi)` | 后端各项把 pipe 格式交给 PanVK 时都经前者，渲染目标先经 `d3d12_format_rtv_pipe` 再经前者，规则见[格式的设计](../../textures/formats/design.md)的"Vulkan 格式" |
| 采样数换算 | `static inline VkSampleCountFlagBits d3d12_panvk_sample_count(uint32_t)` | 1、2、4、8、16 换成对应的位，图形着色器编译与设图形状态两处共用 |
| 补丁描述换算 | `static inline struct panvk_d3d12_istat_desc d3d12_panvk_istat_desc(const struct d3d12_istat_desc *)` | 间接执行改状态的绘制与派发两项共用。补丁描述逐字段赋值，两份结构不要求布局相同。本头的同一小节另有补丁项结构与描述结构的编译期断言，见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md#补丁表的四种项) |

句柄换算的原因：32 位目标上 `VK_USE_64_BIT_PTR_DEFINES` 为 0，非分派句柄是 `uint64_t` [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:29-58]，而 `void *` 是 4 字节。指针与整数之间的隐式转换在 C 中违反约束，clang 的 `-Wint-conversion` 默认是错误。PanVK 的句柄由对象指针经 `uintptr_t` 转成（`vk_object.h` 的 `VK_DEFINE_NONDISP_HANDLE_CASTS`），换回 `void *` 不丢信息。句柄数组不能整块强转：绑顶点缓冲（`d3d12_panvk_cmd_bind_vertex_buffers`）把前端的 `void *` 数组逐个换算到 32 项的局部 `VkBuffer` 数组（D3D12 的顶点缓冲槽数 `D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT` [SDK: um/d3d12.h:1086]），个数超出时写原因回 `E_FAIL`。

## 后端表的组织

设备后端表分成一张主表与六张按域的子表。主表 `struct d3d12_device_backend` 在 `d3d12_device_backend.h`：它是 `d3d12_device.h` 的分节头，设备头在原位置包含它，它自己不含任何头，也不单独包含（设备头与它互相包含就成了一个两文件的包含环）。子表各有自己的头，头自成一体：包含 `d3d12_device.h` 取参数结构与 `struct d3d12_device`，有自己的包含保护与 `extern "C"`。

| 子表 | 头 | 收哪些项 | 指针可以为空 |
|---|---|---|---|
| `cmd`（54 项） | `d3d12_cmd_backend.h` | 命令池与命令缓冲、屏障、拷贝、查询的录制、派发、谓词、强制采样数、变换反馈、绑定一节的两项录制（`cmd_bind_heap_sets`、`cmd_push_root`），以及"绘制"一节的全部录制 | 否 |
| `shader`（10 项） | `d3d12_shader_backend.h` | 计算着色器与图形各段的编译与销毁、着色器缓存读回的两项摘要、`pipeline_describe`、`gfx_shader_pair_interface`、序列化两项 | 否 |
| `rt`（17 项） | `d3d12_rt_backend.h` | 加速结构与 OMM 数组的构建大小、构建、拷贝、构建后信息与驱动匹配标识，光追管线的建、取组句柄、取组栈大小与销毁，光追命令（绑管线、设栈大小、TraceRays、两种间接 TraceRays） | 否 |
| `sparse`（9 项） | `d3d12_sparse_backend.h` | 稀疏一节：稀疏缓冲与图像的建拆、布局、格式支持、特性、块绑定与整段重复映射 | 否 |
| `present`（5 项） | `d3d12_present_backend.h` | `queue_present_handles`、`present_blt_register`、`cmd_present_order`、`cmd_blit_image`、`display_adapter` | 否 |
| `video` | `d3d12_video_backend.h` | 视频单元的 32 位地址映射、上下文组与执行器各项（[视频资源的设计](../../../video/d3d12-video/resources/design.md)） | 是：为空表示后端没有视频能力 |

主表留 52 项：设备四步与它们的逆操作、零顶点缓冲、地址预留两项、`gpu_info`、内存与缓冲 11 项、内部绑定布局的建拆两项、`gfx_caps`、`shader_caps`、`adapter_hw`、队列 6 项与 `queue_point_done`、`queue_gpu_wait_queue`、`heap_set_create` 与 `heap_set_destroy`、查询池三项、图像与视图 7 项与 `image_explicit_usable`、`kmod_device_get`、`binding_layouts_get`、`vertex_input_translate`，另有六个子表指针。

- 实例：PanVK 的主表是 `d3d12_device_panvk.c` 的 `d3d12_device_backend_panvk`，五个子表是同一文件里的 `d3d12_panvk_<域>_backend`（不给 `extern`，经主表的指针取，例如 `d3d12_device_backend_panvk.shader->shader_serialize`），`video` 的实例是 `d3d12_video_res_panvk.c` 的 `d3d12_panvk_video_backend`。单测的假表见[单测框架](../../testing/unit-harness/README.md)。
- 调用写法 `dev->backend->cmd->cmd_draw(…)`。五个子表指针在每一份表里都非空，可以缺的是子表里的表项：调用方照旧只对表项判空（`dev->backend->cmd->cmd_draw != NULL`），不判子表指针。`video` 不同，用之前先判 `dev->backend->video` 是否为空。
- 调用方只包含自己用到的子表头；`d3d12_device.h`、`d3d12_device_backend.h` 与 `d3d12_panvk_backend.h` 都不包含子表头，装表的 `d3d12_device_panvk.c` 与假表各自显式包含全部五个。
- 表项只在结构末尾追加。表项挪进子表时名字、签名与注释都没有改；原表里同时说明主表项与子表项的一段注释（绑定一节、命令一节）留在主表，子表在相应位置写一行指回去。

为什么分：各域改各自的子表头，用到它的文件才重编，几路同时改不同域的表项也不会撞同一个文件；主表留设备级对象（查询池、堆集合）、能力查询与队列语义的两项（`queue_point_done`、`queue_gpu_wait_queue`，保留资源也用它们）。

## 后端表的队列五项

设备后端表的主表（`d3d12_device_backend.h`）有队列五项：`queue_create`、`queue_destroy`、`queue_submit`、`timestamp_info` 与 `device_lost`。实现在 `src/panfrost/d3d12/d3d12_queue_panvk.c`，前端经这张表调 PanVK 一侧的入口（模块文档 [队列与同步](../../queues/README.md)）。

- `queue_create` 先用这条队列的运行时命令队列句柄调 `pan_wddm_xport_d3d12_queue_begin`，再调 `panvk_d3d12_internal_queue_create`，最后调 `_end`。区段让核心层的建上下文回调取得这条队列的句柄：运行时只认经 `pfnCreateContextVirtualCb(hRTCommandQueue, …)` 建的上下文属于哪个队列（见[回调传输](../transport/design.md)）。
- `queue_destroy(dev, queue, skip_wait)` 调 `panvk_d3d12_internal_queue_destroy`：按 `skip_wait` 与 kmod 设备的移除标志决定要不要 CPU 等到最后一个提交点，再销毁查询池初始化用的命令池（建过时）、拆 GPU 队列与完成时间线；等待那一步的结果交回前端（`S_OK`、`DXGI_ERROR_WAIT_TIMEOUT` 或 `DXGI_ERROR_DEVICE_REMOVED`）。`queue_submit` 连同本批要初始化的时间戳查询池调 `panvk_d3d12_internal_queue_submit`。这两项的返回码按设备后端表的队列一节折算，后两个码说明设备已移除。
- `timestamp_info` 读 kmod 设备的频率与当前计数；`device_lost` 只读 kmod 设备上的移除标志，不进内核、不发 Escape，也不调 `vk_device_set_lost`（见[设备移除与恢复](../../integration/device-removed/design.md)）。
- 后端不做未释放计数：上下文与同步对象两类由前端的队列对象在建成与拆除时增减（见"五类未释放计数"）。队列必须在拆逻辑设备之前拆掉，PanVK 拆设备时看不到它们。

## 建拆次序与所有权

建设备按次序建六步，销毁时按相反次序拆开。

| 次序 | 建 | 建成之后的字段 | 拆除 |
|---|---|---|---|
| 1 | kmod 设备：`pan_wddm_kmod_dev_create_from_d3d12`（运行时的设备回调 → D3D12 回调传输 → 内核设备） | `kmod_device`、`xport_ctx` | 销毁 kmod 设备，再释放传输上下文 |
| 2 | 内部实例：`panvk_d3d12_internal_instance_create` | `instance` | `panvk_d3d12_internal_instance_destroy` |
| 3 | 内部物理设备：`panvk_d3d12_internal_physical_device_create_owned`，采用第 1 步的 kmod 设备 | `physical_device`，且 `kmod_device` 置空 | `panvk_d3d12_internal_physical_device_destroy`，连 kmod 设备一起销毁 |
| 4 | 内部逻辑设备：`panvk_d3d12_internal_logical_device_create`，沿用第 1 步的 kmod 设备（第 3 步交给物理设备的那一个） | `logical_device` | `panvk_d3d12_internal_logical_device_destroy`，不动 kmod 设备；它同时是第 5 步的逆操作（按 present kit → 零顶点缓冲 → 逻辑设备的次序拆） |
| 5 | 零顶点缓冲：`panvk_d3d12_internal_zero_vertex_buffer_create`，从第 4 步逻辑设备的地址分配器取一块 64 字节的全零缓冲 | `zero_vertex_buffer` | 没有单独的逆操作：随第 4 步的入口一起拆 |
| 6 | 内部绑定布局：`panvk_d3d12_internal_binding_layouts_create`，在第 4 步的逻辑设备上建四套描述符集布局（取值见[资源访问降低](../../shaders/resource-lowering/design.md)） | 不在设备对象里：四个句柄由 `d3d12_shader_panvk.c` 按设备对象保存 | `panvk_d3d12_internal_binding_layouts_destroy`，早于逻辑设备 |

- `pfnCreateDevice` 的步表在这六步之间另夹一项**预留地址范围**（排在内部逻辑设备之后、零顶点缓冲之前，见[设备对象](../../loading/device/design.md)的"建设备"）：零顶点缓冲从地址分配器取地址，排在预留之后它取到的地址才不会落进运行时要求留空的窗口。
- 拆除次序是 6、4、3、2、1：内部绑定布局最先（四个句柄是在那块逻辑设备上建的，逻辑设备先拆会留下悬空的句柄），逻辑设备次之（它那一项里先拆零顶点缓冲），物理设备再次，实例再次，kmod 设备与传输上下文最后。物理设备的结构由实例的分配器建，因此必须早于实例销毁；kmod 设备与传输上下文不依赖实例，放在最后是为了与建立的次序相反。
- 第 4 步销毁逻辑设备时只拆它自己的 VM、显存池与 `queue_families[]` 里的队列，不销毁共用的 kmod 设备：那个设备还在物理设备手里，物理设备拆除时才销毁。D3D12 前端建的队列不在 `queue_families[]` 里，必须在这之前拆掉。因此 kmod 设备的销毁次数在建拆一次设备时是 1。
- 第 3 步成功之后 `kmod_device` 置空：kmod 设备归物理设备，由物理设备的销毁路径删除。`out_adopted` 为假时（物理设备的结构没有建出来）它仍归本设备，第 1 步的逆操作要销毁它；为真时逆操作只释放传输上下文。
- 传输上下文始终归 D3D12 设备：`pan_wddm_xport_d3d12_ctx_free` 在 kmod 设备销毁之后调用，物理设备已经销毁 kmod 设备的那一档也一样。
- 第 5 步的零顶点缓冲没有单独的逆操作：它归第 4 步的逻辑设备所有，拆逻辑设备时先拆 present kit、再拆零顶点缓冲、最后拆逻辑设备，与建立的次序相反。缓冲没建过（那一步失败）或逻辑设备为空时，那一次销毁调用什么也不做，因此失败路径与正常销毁共用同一个入口。
- 第 6 步的四套布局不放进设备对象（`d3d12_device.h`）：那一份头要能被不带 PanVK 的构建包含（单测、不带 Vulkan 驱动的档），放 PanVK 的句柄就要引入 Vulkan 的头。布局因此由 `d3d12_shader_panvk.c` 按设备对象指针登记：建设备的第六步建出，拆设备的最前面收回，编译入口按同一指针取用。布局不占设备对象的私有内存；设备对象的私有内存只因 `live[]` 由三个计数器增至五个而多 8 字节（`sizeof(struct d3d12_device)` 按对齐计算；五个计数器见“五类未释放计数”）。
- 第 6 步建成后写一行：`pfnCreateDevice: internal binding layouts created on device <地址>: 4 descriptor set layouts (heap 1000000 variable descriptors, samplers 4080, offset buffer 1, static samplers 2032)`。编译入口是这组布局的唯一使用者：布局没有建出时它写一行原因并回 `E_FAIL`。
- 任一步失败时，已建成的步按同一相反次序拆掉，`pfnCreateDevice` 返回该步的结果。失败行的写法、拆除与计数的核对见"失败收尾"。

物理设备与实例的销毁：

1. `panvk_d3d12_internal_physical_device_destroy`：`panvk_physical_device_finish` → 同步类型对、磁盘缓存、窗口系统接口，最后 `destroy_kmod_dev` 销毁 kmod 设备。
2. `panvk_d3d12_internal_instance_destroy`：`panvk_DestroyInstance`。

- 物理设备先、实例后。内部物理设备不登记进 `instance->vk.physical_devices.list`：那张表由适配器枚举填充、由 `vkDestroyInstance` 按表销毁。登记进去会让实例在销毁时再销毁一次，而 D3D12 前端销毁设备时物理设备已经没了。
- 物理设备建不成时 `panvk_physical_device_init` 的失败路径已经销毁了 kmod 设备，本模块只回收结构本身（`vk_free`），与适配器枚举的失败处理相同。
- 结构分配失败（`vk_zalloc` 返回 NULL）：`panvk_physical_device_init` 尚未调用，预设的 kmod 设备没有被访问过，物理设备的建立入口返回 `VK_ERROR_OUT_OF_HOST_MEMORY`，管理权留在调用方。

## 设备的完整建拆次序

六步之外，设备建成之后运行时还在这台设备上建命令队列、栅栏、着色器对象与管线状态。命令队列建在第 4 步的逻辑设备上；管线状态在同一台逻辑设备上编译，编译时用第 6 步的四套布局。这两类因此必须早于第 6、4 步拆掉。整台设备从建到拆的次序：

1. `pfnCreateDevice`：第 1～6 步依次建 kmod 设备、内部实例、内部物理设备、内部逻辑设备（建时 0 个队列）、运行时要求预留的地址范围、零顶点缓冲与内部绑定布局；随后写 GPU 参数行，返回 `S_OK`。
2. 设备建成之后，运行时按需建子对象：
   - `pfnCreateCommandQueue`：经后端表的 `queue_create` 在第 4 步的逻辑设备上建一条 PanVK GPU 队列与它的完成时间线。内核上下文在传输的按队列区段内、用这条队列的运行时命令队列句柄建出（见"后端表的队列五项"）。`contexts` 与 `sync objects` 各加一。
   - `pfnCreateFence`：只保存运行时给的两个 GPU 地址与标志，不建内核对象；`sync objects` 加一。
   - `pfnCreateComputeShader`：只校验程序头并复制代码，不调 PanVK；`shaders` 加一。
   - `pfnCreatePipelineState`：把 DXIL 译成 SPIR-V，经后端表的 `shader_compile` 在第 4 步的逻辑设备上编成 Mali 二进制，编译用第 6 步的四套布局；管线状态持有编出的 PanVK 着色器对象；`pipeline states` 加一。
3. 拆子对象，都在 `pfnDestroyDevice` 之前：
   - `pfnDestroyPipelineState`：经后端表的 `shader_destroy` 交回 PanVK 着色器对象，`pipeline states` 减一。
   - `pfnDestroyShader`：代码副本在运行时给的私有内存里，驱动不另释放内存，只把 `shaders` 减一。
   - `pfnDestroyCommandQueue`：先读一次设备是否已移除，经后端表的 `queue_destroy` 传 `skip_wait`；已移除时不等，未移除时 CPU 等到最后一个提交点（最多 10 s），再拆 PanVK GPU 队列与完成时间线。后端交回移除码或等待超时时把设备置为已移除。`contexts` 与 `sync objects` 各减一。
   - `pfnDestroyFence`：`sync objects` 减一。
4. `pfnDestroyDevice`：依次拆第 6 步的绑定布局、第 4 步的逻辑设备（连同第 5 步的零顶点缓冲）、第 3 步的物理设备（连同 kmod 设备）、第 2 步的实例与第 1 步的传输上下文，然后写五类未释放计数行。

- 第 3 条的对象到 `pfnDestroyDevice` 时还没有拆，计数行里对应的一项不为 0。队列与管线状态两类不能留到拆设备时：PanVK 拆逻辑设备时看不到 D3D12 建的队列，管线状态持有的着色器对象也建在这台逻辑设备上。
- 运行时按"先拆子对象、后拆设备"的次序调用 [推断]：开发板实测，管线状态建不成时运行时先调 `pfnDestroyShader`，再拆根签名与设备。

## 失败收尾

任何一步失败时，`pfnCreateDevice` 返回该步的结果，并写一行写出失败的步骤与已建成的部分：

```
pfnCreateDevice: step 3 of 7 (internal physical device) failed (HRESULT 0x8007000e), tearing down the 2 built step(s) in reverse order: kmod device, internal PanVK instance
```

- 行内有三段：失败的步号与步名、该步的返回码、此前建成的步名。七步的名字依次是 `kmod device`、`internal PanVK instance`、`internal physical device`、`internal logical device`、`reserved GPU address ranges`、`internal zero vertex buffer`、`internal binding layouts`，取自 `d3d12_device.c` 的步表 `steps[]`。
- 一步也没有建成时，行末写 `none`。
- 随后调用五条逆操作，次序固定为内部绑定布局、逻辑设备（它同时拆零顶点缓冲）、物理设备、实例、kmod 设备与传输上下文。是否建成过不影响调用：逆操作在对应对象不存在时什么也不做（布局的逆操作按设备对象查，没建过时找不到）。因此失败路径与正常销毁共用同一个拆除函数。
- 第六步失败时 PanVK 一侧已写出原因（哪一套、类型与个数），`d3d12_shader_panvk.c` 另写设备对象与 `VkResult`，失败行只写步号、步名与折算后的返回码。
- 保留地址范围一条也不预留：七步没走完就返回。`pfnCreateDevice` 另把自己复制的保留地址范围副本释放掉，设备的私有内存由运行时收回。
- 五类未释放计数在收尾之后应为 0：建成的对象由各自的逆操作释放，没建成的对象不改计数。
- 步表 `steps[]`（`d3d12_device.c`）给出步名、建立次序与每步要调的后端入口。拆除次序不在表里：同一文件的 `d3d12_device_teardown_panvk` 按相反次序调五条逆操作。两张名单分在两处维护，增删一步要同时改两处。
- 步的结果是 `VkResult` 时，两处内存不足（`VK_ERROR_OUT_OF_HOST_MEMORY`、`VK_ERROR_OUT_OF_DEVICE_MEMORY`）折成 `E_OUTOFMEMORY`，其余折成 `E_FAIL`（`d3d12_panvk_hr`，见"后端适配层的公共头"）。原始的 `VkResult` 与对象由 PanVK 一侧的行写出，失败行只写步号、步名与折算后的返回码。第 6 步的登记项在内存不足时折成 `E_OUTOFMEMORY`。

## 建成之后的一行 GPU 参数

七步都建成之后写一行 GPU 参数：

```
pfnCreateDevice: GPU id 0xa8670005 variant 0x00000000, compute core mask 0x0000000000050005, L2 4 slice(s), 48-bit GPU addresses
```

| 字段 | 取自 | 含义 |
|---|---|---|
| `gpu id`、`variant` | kmod 设备的 `props.gpu_id` 与 `props.gpu_variant`（内核对 GPU_INFO 的应答） | GPU 号的 32 位原值与变体号，用来查型号表 |
| `compute core mask` | 物理设备的 `compute_core_mask` | 可用的计算核心，置位的位数即核心数 |
| `L2` | `props.mem_features` 的 `L2_SLICES` 字段，经 `pan_query_l2_slices` 换算 | L2 的切片数；硬件按切片报，不按字节 |
| `GPU addresses` | `props.mmu_features` 的 `VA_BITS` 字段 | GPU 虚拟地址的位数，GPU 地址空间大小为 2 的该数次方 |

- 取值由 `panvk_d3d12_internal_gpu_info` 从 kmod 设备与物理设备读出，这一行由 `pfnCreateDevice` 写。这一行共五个字段，GPU 号与变体号各一项。上表把二者写在同一行，表内因此共四行。
- 五个字段都只进日志：内部物理设备或它的 kmod 设备不在时写一行说明，设备照旧可用。
- 内部物理设备没有报出这五个字段时，日志里换成一行为 `the internal PanVK device did not report the GPU parameters` 的说明。
- 例中的 `gpu id`、`compute core mask`、`L2` 与地址位数是开发板实测值：`gpu_id` 为 `0xa8670005`，`shader_present` 为 `0x50005`，`GPU_MEM_FEATURES` 为 `0x301`（L2 4 切片），GPU 地址 48 位。`variant` 是 `props.gpu_variant` 的原值。型号表 G610 表项（`pan_model.c` 的 `VALHALL_MODEL`）的 `gpu_variant` 为 0，例中按该表项写 0，未单独实测。
- `gpu id` 与型号表里的产品号不是同一个量：型号表用掩掉 rev 之后的 16 位产品号，查表时按 `pan_model.c` 的 `VALHALL_MODEL` 取 `ARCH_MAJOR`、`ARCH_MINOR` 与 `PRODUCT_MAJOR` 三个位段（掩码 `0xFF0F0000`），G610 在表里写作 `0xa807`。开发板的 `0xa8670005` 掩掉 rev 得 `0xa8070000`，即型号表的 G610。核对型号按这个掩码与表项对数，不直接拿这一行的 32 位值与 16 位产品号比较。

## 五类未释放计数

`pfnDestroyDevice` 拆完内部绑定布局与 PanVK 一侧的四个对象之后写一行：

```
pfnDestroyDevice: device 0x000001D4B2E0C000 unreleased after teardown: allocations=0, contexts=0, sync objects=0, shaders=0, pipeline states=0
```

| 计数 | 计什么 | 由谁增减 |
|---|---|---|
| `allocations` | 显存与 GPU 地址的分配 | 堆与资源（模块文档 [内存与缓冲资源](../../memory/README.md)） |
| `contexts` | 命令队列的内核上下文，每个队列一个 | 队列与同步（模块文档 [队列与同步](../../queues/README.md)） |
| `sync objects` | 命令队列的完成时间线（每个队列一个）与栅栏对象（每个栅栏一个） | 同上 |
| `shaders` | 建出的着色器对象 | 着色器对象与管线状态（模块文档 [计算管线状态](../../shaders/compute-pso/README.md)） |
| `pipeline states` | 建出的管线状态 | 同上 |

- 五项都应为 0。非 0 表示有对象没被创建它的模块释放：此时对象的数量不随建拆次数配平，`d3d12probe -devloop` 的句柄数与私有字节数会随次数增长。
- 计数是设备对象里的五个 32 位计数器，由创建这类对象的模块经 `d3d12_device_live_add` 与 `d3d12_device_live_remove` 增减。加减走 `Interlocked`：运行时可能从多个线程建删设备，普通自加会丢计数。
- 减到负数时另写一行说明（同一个原因只写第一次），计数照减：负值是查找多减一次的依据，不掩盖。
- 五类都有调用方：堆建成时加一笔分配、销毁时减一笔；命令队列建成时加一个上下文与一个同步对象（完成时间线），拆除时减回；栅栏建成时加一个同步对象，销毁时减回；着色器对象与管线状态各在建成时加一、销毁时减一。后端建队列失败时队列对象不建成，计数不变。
- 行尾的 `shaders` 与 `pipeline states` 两项加在原有三项之后，前缀与前三个字段的写法不变：只按前缀匹配的旧判据照旧可用。

## 运行时要求预留的 GPU 地址

`D3D12DDIARG_CREATEDEVICE_0109` 的 `pReserveRanges` 是运行时要求驱动预留的 GPU 地址范围，用于 D3D12 按 GPU 地址回放。内部逻辑设备建好之后、零顶点缓冲与四套内部绑定布局之前（步表的第 5 项），`pfnCreateDevice` 把运行时交下的范围按 64 KiB 取整、按地址堆裁剪、排序并合并，再逐条交给 `panvk_d3d12_internal_address_reserve`，由它把这些地址从主地址堆移进预留池。有一条占不住时建设备失败并返回 `E_INVALIDARG`。

- 先合并再预留：运行时交下的范围可能不对齐、可能重叠，也可能落在地址堆之外 [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:185]。D3D12 前端用 `d3d12_resource_merge_reserved_ranges` 处理成一组互不重叠、按 64 KiB 对齐、落在地址堆（开发板实测 `[0x102000000, 0x200000000)`）里的范围，再对每条调后端的 `address_reserve`。后端能扩数据窗时（后端表的 `address_stats` 回真且 `data_window_size` 非 0）前端不再裁到首窗：按整个 64 位地址空间取整、排序与合并，写一行 `reserve ranges: <n> range(s) are rounded, sorted and merged over the whole GPU address space (data-window mode: …)`，裁剪交给 PanVK 按 4 GiB 窗切段、首窗外按地址开数据窗（[GPU 地址](../../memory/gpu-va/design.md)的"回放：首窗外按地址开数据窗"）。取整、裁剪与合并的规则见 [GPU 地址](../../memory/gpu-va/design.md)的"取整、裁剪与合并"。
- 移进预留池：内部逻辑设备的地址分配器有两本账。入口先在 `device->as.heap` 里占住这一段（数据窗里的段在按地址开的数据窗 `device->as.data_heap` 里占住），再把它移进 `device->as.pool` 并登记进 `device->as.replay`。此后 `panvk_as_alloc` 只从主地址堆取（这些范围已不在其中），按给定地址取址的 `panvk_as_alloc_at` 对落在这条范围里的地址从预留池取。设备销毁时两个堆的 `util_vma_heap_finish` 与预留范围表一并丢弃，不逐条释放。
- 建成行写三组条数：`pfnCreateDevice: reserve ranges: <输入条数> requested, <合并后条数> after merging, <预留成功条数> reserved`。丢弃的条数另写一行，第一条丢弃的原因带原范围写一次，此后只计数。
- 不能预留时写一行原因：裁后为空，或这一段在主地址堆里已被分配。日志写出范围与地址堆区间。数据窗口径下裁后为空与开不了数据窗的段只写一行、丢弃，不让建设备失败；只有占不住与预留范围表扩不出内存才回假。
- 预留排在内部逻辑设备之后、任何内部分配之前：步表里它在逻辑设备那一步之后，零顶点缓冲与四套内部绑定布局都在它之后（见"建拆次序与所有权"）。地址分配器在逻辑设备建成的同一步就要用它，晚一步这两步就会从分配器取走地址，预留必然撞上。
- 预留不成即建设备失败，返回 `E_INVALIDARG`：占不住说明这一段在主地址堆里已经被分出去（逻辑设备那一步分配的那些，或地址分配器的账目与内核不符），运行时要求的留空没有生效，照旧建成只会让之后按原地址回放的资源落进这段地址。返回码按"这段地址给不了"的性质取 `E_INVALIDARG`，与建堆取不到地址时同一取法；主机或设备内存不足不在这里（那是 `E_OUTOFMEMORY`）。规范只要求驱动立即预留、没有写预留不成时怎么回答，这一条是按"要求没生效就不报成功"取的。
- 预留结果只对 PanVK 自己的地址分配器有效。整窗由 GPU 内核驱动向 VidMm 预留，运行时不在整窗里另放分配，因此地址冲突只会发生在 PanVK 的两本账内部。

## 限制

- 内部逻辑设备与内部物理设备共用同一个 kmod 设备：逻辑设备必须先于物理设备销毁（拆除次序见"建拆次序与所有权"），内核报的设备移除对两者同时生效。
- 预留地址范围只对 PanVK 自己的分配器有效，见“运行时要求预留的 GPU 地址”。
- 应用堆的地址在数据窗里，回放进程按地址重新开这个数据窗（[GPU 地址](../../memory/gpu-va/design.md)的"回放：首窗外按地址开数据窗"）；这个窗在回放进程里已被占用（本进程别的设备的首窗或数据窗、别的驱动、窗口表或本设备的 4 个数据窗已满）时那一段丢弃，按这个地址建的对象回 `E_INVALIDARG`。地址在首窗里的对象（数据窗不可用时退回首窗的应用堆）按 GPU 地址回放仍要求抓帧进程与回放进程选中同一个首窗。首窗按进程里第一个 GPU 设备选定，从 4 GiB 起逐窗试，取第一个预留成功的窗（`pan_wddm_kmod.c` 的 `wddm_va_share_probe_window`）：两个进程里先于目标设备建立的其他 GPU 设备个数相同时选中同一个窗；同一进程里先释放第一台设备再建第二台时复用同一个窗。窗不同时，回放交下的地址不在本设备的地址堆里，建堆或建缓冲写原因回 `E_INVALIDARG`。
- 内部实例不带应用信息以外的任何东西：没有层、没有实例扩展、没有调试回调。需要 `VK_EXT_debug_utils` 的输出时按 `PANVK_DEBUG` 与 mesa 的日志级别看。
- 预设路径用不了 `PANVK_DEBUG=no_user_mmap_sync`，见"物理设备的接入点"。
- 内部实例、内部物理设备与内部逻辑设备都不是 Vulkan 程序可见的对象：它们不在 `vkEnumeratePhysicalDevices` 的答案里，也不进驱动的对象表。
- 内部绑定布局的四个句柄不在设备对象里，由 `d3d12_shader_panvk.c` 按设备对象登记：同一进程多台设备各登一项，登记表用一把 SRWLOCK 保护。登记项与布局一起在拆设备的最前面回收。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 直接调 ICD 入口 `panvk_CreateInstance` | 实例要的全部初始化（选项、入口表、构建标识、分配器）都在它里面，另写一份必然走偏 | 按 `vk_instance_init` 与选项读取自己拼一个实例 | `[推断]` |
| 物理设备仍走 `panvk_physical_device_init` | 型号、格式表、核心掩码、堆、同步类型、扩展与特性、`deviceLUID` 都在它里面；重写等于再实现一份 PanVK | 只建结构、按需懒填字段 | `[推断]` |
| kmod 设备经 `device->kmod.dev` 预设，不新增参数 | 判断只有一处，接口不变，Vulkan 那一档一行都不用改 | 给 `panvk_physical_device_init` 加一个参数 | `[推断]` |
| 采用预设设备时写一行日志 | 一条正常路径与一条失败路径在日志上要分得开，上板时按这条判断是否另开了设备 | 不写日志，靠返回码判断 | `[推断]` |
| 新文件单独编一份静态库 | 这一份文件只给 D3D12 前端用，并进 `libpanvk` 会让 Vulkan 驱动那一档多一个编译单元 | 加进 `libpanvk_files` 再按选项过滤 | `[推断]` |
| 内部物理设备不登记进实例的链表 | 登记之后实例销毁时会再销毁一次；两级对象的所有权分属两个调用点，混在一起就要额外计数 | 登记进链表，由实例统一销毁 | `[推断]` |
| 逻辑设备直接调 ICD 入口 `panvk_CreateDevice` | `vk_device_init`、按架构的 `create_device`、队列与 `device->as` 都在它里面；重写等于再实现一份 PanVK | 按 `vk_device_init` 自己拼一个逻辑设备 | `[推断]` |
| 按 0 个队列建，不重试 | D3D12 前端不用 `VkQueue`；`vk_device_init` 与 PanVK 的 `create_device` 都接受 0 个队列，失败只会来自别的原因，重建不能消除 | 先按 0 个建，失败再建一个计算队列 | `panvk_vX_device.c` 的 `create_device`、`vk_device.c` 的 `vk_device_init` |
| 设备后端表单独放在 `d3d12_device_panvk.c` | 设备模块与它链接的单测不引入 PanVK 与 kmod 的头；单测换一张假表就能核对次序、失败收尾与地址预留 | 设备模块直接调 PanVK 的函数 | `[推断]` |
| 预留地址范围排在内部逻辑设备之后、零顶点缓冲与绑定布局之前 | 地址分配器在逻辑设备那一步才存在，其后两步与运行时建的对象都从它取地址；预留晚于它们必然撞上已分出去的地址 | 全部步（含零顶点缓冲与绑定布局）建成之后再预留 | [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:185]（"must immediately reserve them"） |
| 预留不成即建设备失败（`E_INVALIDARG`） | 占不住说明要求没有生效；照旧建成会让之后按原地址回放的资源静默落进要求留空的窗口，错误落在具体的堆或缓冲上，重放工具只能看出对象建不成、看不出原因 | 预留不成只写日志、设备照旧可用（一段地址的问题不该使整次回放无法开始） | `[推断]` |
| 失败行同时写出已建成的步名 | 只看步号要回查步表才能知道拆掉了哪些对象；上板时按一行日志即可判断残留 | 只写步号与返回码 | `[推断]` |
| GPU 参数只写日志，不参与返回值 | 五个字段只用于对照内核、型号表与 Vulkan 驱动的取值，缺了不影响设备可用 | 取不到时让建设备失败 | `[推断]` |
| 五类未释放计数放在设备对象里 | 计数只进日志，而设备对象是 PanVK 两侧共同持有的唯一位置；放在创建对象的一侧就要跨模块取值 | 从 PanVK 的对象表里数 | `[推断]` |

## 术语

| 术语 | 定义 |
|---|---|
| 内部实例 | 不经 Vulkan 加载器建出来的 `VkInstance`。 |
| 内部物理设备 | 由预设的 kmod 设备建出来的 `VkPhysicalDevice`，不对应任何枚举结果。 |
| 预设 kmod 设备 | 调用方建好并交进来的内核设备，放在 `device->kmod.dev`，并由物理设备记下预设记号。内部逻辑设备沿用同一个设备，不另开。 |
| 按 LUID 建 | `pan_wddm_kmod_dev_create`：经 D3DKMT 按适配器 LUID 打开适配器并建设备。 |
| 适配器枚举钩子 | 实例上为 Windows 注册的 `physical_devices.enumerate`。 |
| kmod 设备 | `struct pan_kmod_dev`：PanVK 对内核设备的句柄，四个传输之一在它后面。 |
| 内部逻辑设备 | 不经加载器建出来的 `VkDevice`，不对应应用创建的设备，只启用二十六个既定扩展。 |
| GPU 地址分配器 | 内部逻辑设备的 `device->as`：一把锁、首窗（主地址堆）、数据堆与预留池三个 `util_vma_heap`、一张预留范围表与数据窗表。`panvk_as_alloc` 从首窗自选地址，`panvk_as_alloc_data` 给应用堆从数据窗自选地址（取不到退回首窗），`panvk_as_alloc_at` 按给定地址从对应的账取，`panvk_as_free` 按地址退回取址时的那本账（先判预留范围，再判数据窗，其余首窗）。 |
| 预留地址范围 | 运行时经 `pReserveRanges` 要求驱动避开的 GPU 地址范围。 |
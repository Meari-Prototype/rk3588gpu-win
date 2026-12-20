# 设备枚举的参考

本文件列枚举的返回码与失败处理、本模块上报的属性、Windows 上的扩展与特性开关，以及本模块写出的日志行。

## 失败的返回码

| 情形 | 行为 | 返回码 |
|---|---|---|
| 枚举时主机分配失败 | 分配物理设备、建 kmod 设备或物理设备初始化里的任一次主机分配失败；停止枚举，销毁这一次已经建好的物理设备 | `VK_ERROR_OUT_OF_HOST_MEMORY` |
| 适配器列表遍历失败 | 适配器枚举中途失败 | `VK_ERROR_INITIALIZATION_FAILED` |
| 一个适配器都没识别出 | 写一行 `no RK3588 WDDM adapter`，0 个设备 | `VK_SUCCESS` |
| 某个适配器的 DEV_QUERY 失败 | 该适配器按不可用处理，物理设备无法创建，同机其它适配器不受影响 | 该适配器被跳过 |
| 无法创建 kmod 设备，原因不是主机分配失败 | 物理设备初始化返回 `VK_ERROR_INCOMPATIBLE_DRIVER`，枚举跳过该适配器，同机其它 ICD 不受影响 | 该适配器被跳过 |
| 建逻辑设备时主机分配失败 | 释放已分配的对象 | `VK_ERROR_OUT_OF_HOST_MEMORY` |
| 建逻辑设备时内核驱动内存不足或内核对象的地址预留区用尽 | 建 tiler 堆或建组失败，写一行建参与 kmod 返回值 | `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| 建逻辑设备时内核设备已移除 | 逻辑设备无法创建，应用重新枚举后重建 | `VK_ERROR_DEVICE_LOST` |
| 建逻辑设备时建组、建 tiler 堆、提交初始化命令流的其它失败 | 写一行原因 | `VK_ERROR_INITIALIZATION_FAILED` |

0 个设备时返回成功的原因见 [design.md](design.md) 的"枚举钩子"；各返回值怎样得出见 [design.md](design.md) 的"失败时的返回值"。

## 报告的属性

设备名、`vendorID`、`deviceID`、`deviceType`、`deviceUUID` 的上游算法不变：`deviceName` 用上游按型号生成的名字，`deviceID` 取 GPU ID，`deviceUUID` 由厂商号加 GPU ID 组成。

本项目为 Windows 改动或明确置空的部分：

| 属性 | Windows 上的取值 | 说明 |
|---|---|---|
| `deviceLUID` | 适配器 LUID 的 8 字节按内存序原样拷入 | 加载器按适配器枚举物理设备时用它匹配 |
| `deviceNodeMask` | 恒 1 | 单节点 |
| `deviceLUIDValid` | true | 与 `deviceLUID` 一起填 |
| `driverUUID` | `driver_build_sha` 的前 16 字节。`driver_build_sha` 是 32 字节的摘要，输入是种子字符串 `panvk-win <Mesa 版本号> shader-format-<格式版本号>` 与五个架构的序列化布局快照 | Windows 的 PE 文件没有 ELF build-id，因此用种子字符串代替；非 Windows 用 ELF build-id 与同样的快照。同一版本增量构建或重新编译后不变；按原始字节序列化的结构的成员布局改变时随之改变。快照覆盖的结构与派生方法见 [design.md 的驱动版本标识](design.md#驱动版本标识) |
| `pipelineCacheUUID`、`shaderBinaryUUID` | `driver_build_sha`、GPU ID 与三个字节（最大着色核号、`RK_GS_XFB_TRACE`、`PANVK_DEBUG=polygon_mode_positions`）的摘要，取前 16 字节 | 上游只散列前两项。后三项改变编出的二进制，而规范保证同一 `shaderBinaryUUID` 的二进制能建出着色器，本驱动把它们也计入摘要，见 [design.md 的着色器缓存键中的编译环境](design.md#着色器缓存键中的编译环境)。序列化的次序、格式或成员含义改变而布局不变时，须手工递增 `PANVK_SHADER_BINARY_FORMAT_VERSION`。编译器、PanVK 的 NIR 降低或系统值结构的布局改变了生成代码时同样须递增；不递增时两者不变，应用持久化的管线缓存与着色器二进制沿用旧驱动生成的二进制，见 [design.md 的改变生成代码时的限制](design.md#改变生成代码时的限制) |
| `sparseAddressSpaceSize` | 用户 GPU 虚拟地址区间的大小，Windows 上是一个 4 GiB 窗 | 区间来源见 [显存与地址映射的设计](../memory/design.md#GPU%20地址由驱动自己管) |
| `VK_EXT_physical_device_drm` 的属性 | 不上报 | Windows 没有 DRM 设备号，`drmHasPrimary`、`drmRenderMajor` 等字段不填，扩展本身关闭 |
| 系统内存大小 | 用 Mesa 的 `os_get_total_physical_memory` 取代 `sysinfo()` | 折算规则同上游，结果用作显存堆大小，见 [显存与地址映射的参考](../memory/reference.md#内存堆与内存类型) |
| `render_rdev`、`primary_rdev` | 恒 0 | 设备接口路径不能 `stat`，也没有 DRM 设备号 |

## 扩展与特性

按 `panvk_vX_physical_device.c` 与 `panvk_instance.c` 的现状。队列、提交与同步相关的扩展归[同步对象](../sync/README.md)与[Vulkan 命令执行](../../commands/README.md)，此处不列。

| 扩展 | Windows 取值 | 说明 |
|---|---|---|
| `VK_KHR_win32_surface`（实例扩展） | 开 | 表面与交换链见 [窗口表面与交换链](../../wsi/swapchain/README.md) |
| `VK_EXT_physical_device_drm` | 关 | Windows 无 DRM 设备号 |
| `VK_KHR_external_memory` | 开 | 导入路径见 [显存与地址映射](../memory/README.md) |
| `VK_KHR_external_memory_fd` | 关 | fd 方式的导入导出一律拒绝 |
| `VK_KHR_external_memory_win32` | 开，要求设备报告 Vulkan 1.1 | NT 句柄导入 D3D11 共享纹理 |
| `VK_KHR_external_fence` | 开 | — |
| `VK_KHR_external_fence_fd` | 关 | — |
| `VK_KHR_external_semaphore` | 开 | — |
| `VK_KHR_external_semaphore_fd` | 关 | — |
| `VK_EXT_external_memory_dma_buf` | 关 | — |
| `VK_KHR_present_id2`、`VK_KHR_present_wait2` | 关 | — |

特性没有本模块专属的改动。稀疏绑定一类特性在 Windows 上关闭，原因见 [显存与地址映射](../memory/README.md)的"稀疏绑定"。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `no RK3588 WDDM adapter` | 一个适配器都没识别出 | 枚举结束，物理设备数为 0 |
| `PANTHOR_DEV_QUERY failed on the WDDM adapter (engine not running? run gpudiag bringup)` | 四类 DEV_QUERY 之一失败 | 物理设备初始化，引擎未运行或属性查询被拒 |
| `…KMTQAITYPE_ADAPTERTYPE type=0x… IndirectDisplayDevice=…` | 排除间接显示适配器的原因 | 枚举遇到间接显示适配器，同一句柄只写第一次 |
| `…by the 'QKGR' reply magic only` | 类型查询失败，退回只按应答头判定 | 适配器的类型查询返回非 0，同一句柄只写第一次 |
| `failed to allocate a pan_wddm_kmod_dev object (<字节数> bytes from the device allocator)` | kmod 设备的主机分配失败；`pan_wddm_kmod_vm`、`pan_wddm_kmod_bo` 两种对象的写法相同 | 应用的分配回调返回空指针 |
| `cannot create WDDM kmod device for adapter <LUID>: host allocation failed (VkResult -1)` | 物理设备的 kmod 设备因主机分配失败无法创建，枚举整次失败 | 同上一行，紧随其后 |
| `cannot create WDDM kmod device for adapter <LUID>: adapter not usable (VkResult -9)` | 物理设备的 kmod 设备因其它原因无法创建，枚举跳过该适配器 | 打开适配器、建 D3DKMT 设备或 DEV_QUERY 失败 |
| `panvk: physical device enumeration stopped at adapter <LUID>: host allocation failed in <步骤> (the instance VkAllocationCallbacks returned NULL); vkEnumeratePhysicalDevices returns VK_ERROR_OUT_OF_HOST_MEMORY; later occurrences of this reason are only counted` | 枚举因主机内存不足停止；`<步骤>` 是 `the panvk_physical_device allocation` 或 `panvk_physical_device_init` | 进程里第一次出现；之后每 64 次写一行 `panvk: physical device enumeration stopped by a host allocation failure <次数> times` |
| `Escape(TILER_HEAP_CREATE) inner status failed: the kernel driver is out of memory or of kernel object address space (nt=0x<状态码>)` | 内核驱动建 tiler 堆时内存不足或内核对象的地址预留区用尽；开发板实测状态码 `0xC000009A` | 建逻辑设备，进程里的逻辑设备占满预留区 |
| `panvk: tiler heap not created (chunk size <字节>, initial chunks <块数>, max chunks <块数>, kmod ret <返回值>); vkCreateDevice returns VkResult <值>; later occurrences of this reason are only counted` | 建 tiler 堆失败的建参、kmod 返回值与返回给应用的 `VkResult`（`-2` 是 `VK_ERROR_OUT_OF_DEVICE_MEMORY`） | 进程里第一次建堆失败；之后每 64 次写一行 `panvk: tiler heap creation failed <次数> times` |
| `Failed to create a tiler heap context (chunk size <字节>, initial chunks <块数>, max chunks <块数>, kmod ret <返回值>)` | 建 tiler 堆失败时 `vkCreateDevice` 的错误信息，交给应用用 `VK_EXT_debug_utils` 登记的回调；只有调试构建同时写到标准错误 | 每次建堆失败 |
| `Failed to create a scheduling group (priority 0x<优先级>, <条数> queues, ring <字节> bytes each, kmod ret <返回值>)` | 建组失败时 `vkCreateDevice` 的错误信息，去向同上一行；标准错误里的原因行由 kmod 写出，见 [任务提交的设计](../../../umd-common/kmod-win/submission/design.md) | 建逻辑设备，内核驱动拒绝建组 |

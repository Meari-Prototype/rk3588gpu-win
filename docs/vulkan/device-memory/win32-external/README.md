---
id: VK-DEV-W32X
title: Win32 外部内存与同步
paths:
  - mesa:src/panfrost/vulkan/panvk_ext_mem_win32.h
  - mesa:src/panfrost/vulkan/panvk_device_memory.c
  - mesa:src/panfrost/vulkan/panvk_image.c
  - mesa:src/panfrost/vulkan/panvk_keyed_mutex.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue_wddm.c
  - mesa:src/panfrost/vulkan/csf/panvk_gpu_queue_wddm.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue_win32.c
  - mesa:src/panfrost/vulkan/vk_wddm_sync.c
  - mesa:src/panfrost/vulkan/panvk_wddm_sync_glue.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/lib/pan_driver_uuid.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_kmt.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_rt_priv.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_rt_version.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_keyed_mutex_status.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_fence.c
  - mesa:src/vulkan/runtime/vk_fence.c
  - mesa:src/vulkan/runtime/vk_semaphore.c
  - mesa/tests/vkinterop/vkinterop_ext.h
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/panfrost/vulkan/panvk_instance.c
  - mesa:src/panfrost/vulkan/panvk_cache_uuid.h
---
# Win32 外部内存与同步

本模块把 Vulkan 的内存、信号量与栅栏接到 Win32 的共享句柄上。Vulkan 一侧导入 D3D11 与 D3D12 建的共享资源以及本驱动导出的分配，把本驱动的分配导出给另一进程或 D3D12；时间线信号量与栅栏按 Win32 句柄共享；`VK_KHR_win32_keyed_mutex` 在提交时对导入的 D3D11 纹理按键取得与释放键控互斥。

覆盖六种内存句柄的导入、`OPAQUE_WIN32` 与 `OPAQUE_WIN32_KMT` 的导出、导入纹理的布局重建、时间线信号量的 Win32 句柄与 D3D12 栅栏、栅栏的 Win32 句柄、键控互斥。

## 本目录的文件

- [design.md](design.md)：导入的来源判定、布局重建、导出、信号量与栅栏的编码、键控互斥的次序与设计选择。
- [reference.md](reference.md)：入口与返回码、拒绝原因原文、日志行、kmod 新函数与常量。
- [platform.md](platform.md)：句柄所有权、`D3DKMTShareObjects`、全局句柄、键控互斥与打开栅栏标志的系统规则，每条带依据。
- [testing.md](testing.md)：单测归属、探针 `vkinterop` 的扩展组与开发板验证记录。
- [troubleshooting.md](troubleshooting.md)：按现象列的已知故障、原因与处理。

## 职责

- 负责：`vkAllocateMemory` 按六种 Win32 内存句柄导入（`OPAQUE_WIN32`、`OPAQUE_WIN32_KMT`、`D3D11_TEXTURE`、`D3D11_TEXTURE_KMT`、`D3D12_HEAP`、`D3D12_RESOURCE`），NT 句柄可以按名字给出。
- 负责：按句柄类型与资源级私有数据判定来源，按来源还原宽度、高度、行距、格式、mip 级数、层数与修饰符，记在内存对象上。
- 负责：带纹理句柄的图像收 `OPTIMAL` 与 `LINEAR`；D3D 建的纹理与资源导入时大小取共享分配、不看 `allocationSize`；绑定时布局按导入描述用两个前端共用的布局函数重算，单级单层与多级 mip、多层同一条路。
- 负责：`VkExportMemoryAllocateInfo` 建可共享分配并写头部与描述块；`vkGetMemoryWin32HandleKHR` 交回 NT 句柄副本或全局共享句柄。
- 负责：时间线信号量的 `OPAQUE_WIN32` 与 `D3D12_FENCE` 导入导出；`VkFence` 的 `OPAQUE_WIN32` 导入导出。
- 负责：`VK_KHR_win32_keyed_mutex` 的取得、GPU 等待、GPU 信号与释放。
- 不负责：交换链图像的导入，沿用现有的 D3D11 NT 纹理导入，归[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）；本模块不改它的判定与结果。
- 不负责：D3D12 一侧共享堆与资源的创建和打开，归 [D3D12 › 共享堆与资源](../../../d3d12/sharing/shared-resources/README.md)（`D12-SHR-RES`）；D3D11 一侧共享资源的创建与打开，归 [D3D 用户态驱动 › 共享资源](../../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`）。本模块按两侧写出的私有数据读写，不改它们的代码。
- 不负责：`D3DKMT` 的打开、导出与键控互斥原语，归 [kmod Windows 后端 › 设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD`）；共享栅栏的建、打开与导出，归 [kmod Windows 后端 › 同步](../../../umd-common/kmod-win/sync/README.md)（`UMC-KMOD`）。
- 不负责：fd 与 dma_buf 方式的外部内存，Windows 没有对应物，相关入口防御性拒绝。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_ext_mem_win32.h` | 六种句柄的属性表、DXGI 与 pipe 格式族表、行距与大小的判定、来源判定 `panvk_ext_mem_win32_classify`、导入描述的读写、导出私有数据的打包 `panvk_ext_mem_win32_pack_export`、拒绝原因短语 |
| `src/panfrost/vulkan/panvk_device_memory.c`、`.h` | `vkAllocateMemory` 的导入与导出分支、`vkGetMemoryWin32HandleKHR`、`vkGetMemoryWin32HandlePropertiesKHR`、`vkFreeMemory` 的关闭、内存对象上的导入记录与键控互斥状态 |
| `src/panfrost/vulkan/panvk_image.c` | 外部内存图像的建图检查、绑定已导入分配时的核对与按描述重算布局、与共用布局函数的布局比较（导出与 D3D12 前端共用）、`VkMemoryDedicatedRequirements` |
| `src/panfrost/vulkan/panvk_keyed_mutex.c`、`.h` | `VkWin32KeyedMutexAcquireReleaseInfoKHR` 的解析、核对、取得、GPU 等待与信号、释放与失败收尾 |
| `src/panfrost/vulkan/csf/panvk_vX_gpu_queue_win32.c` | `panvk_per_arch(QueueSubmit2)` 与 `panvk_per_arch(QueueSubmit)` 的入口，把键控互斥的次序接到提交上 |
| `src/panfrost/vulkan/vk_wddm_sync.c`、`.h` | 时间线类型的三个 Win32 回调、栅栏类型、奇偶编码的纯函数 |
| `src/panfrost/vulkan/panvk_wddm_sync_glue.c` | 同步类型表：时间线、栅栏类型、二值包装的次序 |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | `KHR_external_memory_win32`、`KHR_external_semaphore_win32`、`KHR_external_fence_win32`、`KHR_win32_keyed_mutex` 的扩展表；`driverUUID` 的填法 |
| `src/panfrost/lib/pan_driver_uuid.h` | 驱动 UUID 的串与取法，Vulkan 一侧与 OpenCL 一侧共用一份 |
| `src/panfrost/lib/kmod/pan_wddm_kmod.c` | 共享资源的三种打开来源、可共享分配的建、NT 句柄导出、键控互斥的取得与释放 |
| `src/panfrost/lib/kmod/pan_wddm_xport.h`、`pan_wddm_xport_kmt.c` | 新增的传输入口：查询资源信息、打开全局句柄、按名字取 NT 句柄、共享对象、取得与释放键控互斥 |
| `src/panfrost/lib/kmod/pan_wddm_rt_priv.h`、`pan_wddm_rt_version.c`、`.h` | 运行时私有数据的打包与解析；运行时版本的三档判定（核实、同族修订号、表外）与比对规则（不比的双字、可比对象的分类、各类有意不同的双字）；读系统运行时与本进程装载的 `D3D12Core.dll` 的版本，记本进程的比对结论。样本库 `pan_wddm_rt_priv_samples.h` 只给单测用，不列在本表与文件头的 `paths` 里 |
| `src/panfrost/lib/kmod/pan_wddm_keyed_mutex_status.h` | 取得键控互斥的返回状态归类 |
| `src/panfrost/lib/kmod/pan_wddm_fence.c`、`.h` | 共享栅栏的打开（两种 `NoGPUAccess`）、按名字打开、带参数的导出、旧式栅栏的 GPU 等待与信号、硬件调度查询 |
| `src/vulkan/runtime/vk_fence.c`、`.h` | 栅栏的 Win32 查询、导入与导出入口（上游结构不改，补 Win32 一段）；选类型与入口判定的纯函数 |
| `src/vulkan/runtime/vk_semaphore.c`、`.h` | 信号量 Win32 导入与导出入口的判定与拒绝行；句柄类型与入口判定的纯函数 |
| `mesa/tests/vkinterop/vkinterop_ext.h` | 探针的 `-ext d3d11`、`-ext d3d12`、`-ext vk` 三组 |

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

### 驱动 UUID

`VkPhysicalDeviceProperties::driverUUID` 与 OpenCL 一侧的 `CL_DRIVER_UUID_KHR` 是同值：两侧同一串、同一取法，实现只有一份，在 `src/panfrost/lib/pan_driver_uuid.h`。

- 串只有两段，直接相接：`PACKAGE_VERSION` 与 `MESA_GIT_SHA1`（后者形如 `" (git-<10 位提交号>)"`，取不到提交号时为空串）。不含编译时刻、构建目录与驱动文件名。
- 取法：串的字节取摘要，取前 16 字节。本版 mesa 的 `SHA1Init` 一族算的是 BLAKE3（32 字节），因此这个值不等于外部工具算的 SHA-1；驱动 UUID 只要求同一棵树算出同一个值、源码变了才变。
- 填的地方是 `src/panfrost/vulkan/panvk_vX_physical_device.c` 的 `get_physical_device_properties`，调 `pan_driver_uuid(NULL, 0, PACKAGE_VERSION, MESA_GIT_SHA1, properties->driverUUID)`；OpenCL 一侧在 `src/gallium/drivers/panfrost/pan_screen.c` 的 `panfrost_get_driver_uuid` 调同一个函数。
- `pipelineCacheUUID`、`shaderBinaryUUID` 与 `optimalTilingLayoutUUID` 不受影响：它们仍由 `instance->driver_build_sha` 派生（`src/panfrost/vulkan/panvk_vX_physical_device.c` 与 `panvk_instance.c` 的 `panvk_CreateInstance`，种子与五个架构的着色器布局快照见 `panvk_cache_uuid.h`）。着色器布局一变这三项就变，驱动 UUID 不变。
- 取决于源码的提交号：同一棵树里 OpenCL 与 Vulkan 两个 DLL 编出的值相同，重新编同一个提交不改值，提交一变两侧一起变。一致性测试与 `clinterop` 的 `vkuuid` 项按这一条判。

## 内存句柄

属性表按缓冲与图像分开：`D3D11_TEXTURE` 与 `D3D11_TEXTURE_KMT` 的缓冲一侧不可导入，共享纹理仅能当图像用。

| 句柄类型 | 值 | 特性 | `exportFromImportedHandleTypes` | `compatibleHandleTypes` | 导入 | 导出 |
|---|---|---|---|---|---|---|
| `OPAQUE_WIN32` | 0x2 | 可导出、可导入 | 0 | 0x2 | 缓冲、图像 | 缓冲、图像 |
| `OPAQUE_WIN32_KMT` | 0x4 | 可导出、可导入 | 0 | 0x4 | 缓冲、图像 | 缓冲、图像 |
| `D3D11_TEXTURE` | 0x8 | 可导入、仅专用分配 | 0 | 0x8 | 图像 | 不支持 |
| `D3D11_TEXTURE_KMT` | 0x10 | 可导入、仅专用分配 | 0 | 0x10 | 图像 | 不支持 |
| `D3D12_HEAP` | 0x20 | 可导入 | 0 | 0x20 | 缓冲、图像 | 不支持 |
| `D3D12_RESOURCE` | 0x40 | 可导入、仅专用分配 | 0 | 0x40 | 缓冲、图像 | 不支持 |

不支持的项目与原因：

- 导入的分配不能再导出：`exportFromImportedHandleTypes` 为 0。本进程打开得到的资源句柄能否再经 `D3DKMTShareObjects` 共享，系统文档没有写，开发板上也没有验过。
- `OPAQUE_WIN32` 与 `OPAQUE_WIN32_KMT` 不能同时导出：一块分配在建时要么带 `NtSecuritySharing`（仅能出 NT 句柄），要么不带（仅能出全局共享句柄）。`VkExportMemoryAllocateInfo.handleTypes` 同时含两种时 `vkAllocateMemory` 返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE` 并写原因。
- `D3D11_TEXTURE*` 与 `D3D12_RESOURCE` 仅能用于专用分配：共用一块分配时两侧的布局、行距与修饰符无法同时满足。`VkMemoryDedicatedRequirements` 对带这三种句柄的图像报告 `requiresDedicatedAllocation = VK_TRUE`。
- fd 与 dma_buf 两种句柄本模块不支持：Windows 没有 fd 与 dma_buf 的对应物，相关入口防御性拒绝。
- 缓冲不能按 `D3D11_TEXTURE*` 导入：D3D 的共享纹理仅能当图像用。
- 深度格式不能按 `D3D11_TEXTURE*` 导入：D3D11.1 规定带 `D3D11_BIND_DEPTH_STENCIL` 的纹理不能共享，查询侧对深度格式不报这两种句柄的导入。
- D3D12 句柄不报可导出：本驱动导出的 `OPAQUE_WIN32` 句柄能被 D3D12 的 `OpenSharedHandle` 打开（导出时另写 D3D12 认得的运行时私有数据，见 [design.md](design.md#d3d12-怎样打开导出的分配)），但这份格式没有公开文档，能力表按 `OPAQUE_WIN32` 只与自身兼容报。

## 信号量句柄

| 句柄类型 | 值 | 导入 | 导出 | 对象 |
|---|---|---|---|---|
| `OPAQUE_WIN32` | 0x2 | 支持（含按名字） | 支持 | 时间线信号量 |
| `D3D12_FENCE`（`D3D11_FENCE` 是同一取值） | 0x8 | 支持 | 支持 | 时间线信号量 |
| `OPAQUE_WIN32_KMT` | 0x4 | 不支持 | 不支持 | 无 |
| 二值信号量的 Win32 句柄 | — | 不支持 | 不支持 | 无 |

- 二值信号量不提供 Win32 句柄：二值对象的"等待即复位"要在监视栅栏上另记下一个点；跨进程时等待方读不到对方已排队、未执行的信号，会提前放行。上游写明这种在时间线上模拟二值对象的做法不能支持共享接口。
- KMT 的监视栅栏无法创建：按 `Shared` 而不带 `NtSecuritySharing` 建栅栏时，图形内核返回 `STATUS_INVALID_PARAMETER`，全局句柄没有来源。
- 导入读到 `UINT64_MAX`（TDR 饱和值）时拒绝，返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`：导入入口的错误码不含 `VK_ERROR_DEVICE_LOST`。

## 栅栏句柄

| 句柄类型 | 值 | 导入 | 导出 | 说明 |
|---|---|---|---|---|
| `OPAQUE_WIN32` | 0x2 | 支持（含按名字、暂时导入） | 支持 | 载荷是可共享的监视栅栏，计数值奇数表示已发信号 |
| `OPAQUE_WIN32_KMT` | 0x4 | 不支持 | 不支持 | 全局句柄的监视栅栏无法创建，原因同信号量 |

栅栏的句柄类型只有 `OPAQUE_WIN32` 与 `OPAQUE_WIN32_KMT` 两种，`D3D12_FENCE` 不是栅栏的句柄类型。运行时按栅栏类型自己的两个 Win32 回调计算可导入与可导出的类型，结果仅有 `OPAQUE_WIN32`。

- 栅栏的 Win32 句柄仅支持 `OPAQUE_WIN32`：KMT 句柄是不持引用的全局句柄，本驱动的同步对象给不出。
- 编码与成立条件见[设计](design.md#栅栏的奇偶编码)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../../d3d12/backend/README.md)（`D12-PVK`）、[Linux 来宾](../../../virtualization/linux-guest/README.md)（`VRT-LNX`）、[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 定义 |
|---|---|
| NT 句柄 | 持有底层资源引用的 Win32 句柄；应用自己 `CloseHandle` |
| 全局共享句柄 | 不持引用的 32 位句柄，全部内存对象与 D3D 资源销毁后失效 |
| 资源级私有数据 | 内核与两个用户态前端都能读的一段字节：前 56 字节是 `RKG_SURF_PRIV` 头部，之后可接描述块 |
| 描述块 | `struct pan_wddm_shared_desc`，第 2 版 152 字节，记堆、资源与布局字段；内核不读它 |
| 键控互斥 | D3D11 资源上按"键"交接的互斥量，CPU 取得与释放，GPU 侧等它的同步对象 |
| 旧式栅栏 | `D3DDDI_FENCE` 一类同步对象，接受 GPU 等待与信号，不接受 CPU 等待，也没有 CPU 映射 |
| 专用分配 | 一块内存只给一张图像或一个缓冲用，`VkMemoryDedicatedAllocateInfo` 指定 |

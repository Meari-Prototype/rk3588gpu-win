---
id: VK-DEV
title: Vulkan 设备与内存
paths: []
---
# Vulkan 设备与内存

本模块管 Vulkan 驱动怎样找到 GPU、管显存与同步对象。五个小模块各管一段：[设备枚举](enumeration/README.md)（`VK-DEV-ENUM`）、[显存与地址映射](memory/README.md)（`VK-DEV-MEM`）、[同步对象](sync/README.md)（`VK-DEV-SYNC`）、缺省关闭的[原生栅栏的 GPU 侧等待与信号](native-sync/README.md)（`VK-DEV-NSYNC`），以及 [Win32 外部内存与同步](win32-external/README.md)。

本文件只写四个小模块之间的配合：设备从枚举到映射显存的全过程、同步对象在各环节的位置，以及三处共用的数据。

## 下级模块共用的数据

| 数据 | 谁写 | 谁读 | 生命周期 |
|---|---|---|---|
| 适配器 LUID | 设备枚举，识别出适配器时记进物理设备 | 建逻辑设备时按 LUID 另开 D3DKMT 设备 | 物理设备存在期间 |
| `pan_kmod_dev` | 物理设备初始化时按 LUID 建出 | 同步对象的每个内核调用、显存的每次分配与映射 | 到物理设备销毁 |
| GPU 地址堆的区间 | 显存与地址映射，建逻辑设备时从 VM 取得 | 缓冲、图像、命令缓冲、计算派发取显式地址 | 到逻辑设备销毁 |
| 分页点 | 显存与地址映射，每次映射与首次驻留取最大值 | 同步对象，提交前在 GPU 侧或 CPU 侧等 | 到 VM 销毁 |

## 设备从枚举到映射显存

| 序 | 入口 | 做什么 |
|---|---|---|
| 1 | `vkCreateInstance` | 不采用上游的 DRM 设备枚举，改挂 `physical_devices.enumerate` 钩子（`panvk_enumerate_physical_devices_win`） |
| 2 | `vkEnumeratePhysicalDevices` | 经 D3DKMT 枚举适配器，按适配器类型与私有数据的 `QKGR` 应答头识别本驱动适配器，逐个建 `VkPhysicalDevice`，适配器 LUID 记进物理设备 |
| 3 | 物理设备初始化 | 按 LUID 打开适配器、建 kmod 设备，四类 DEV_QUERY 取 GPU_INFO、CSIF、TIMESTAMP、GROUP_PRIORITIES |
| 4 | `vkCreateDevice` | 用同一 LUID 在适配器上另开一个 D3DKMT 设备；建队列时注册同步类型 |
| 5 | `vkAllocateMemory` | 建 WDDM 分配，从驱动的地址堆取显式地址，`MapGpuVirtualAddress` 按指定地址映射，首次映射时驻留 |
| 6 | `vkMapMemory` | `Lock2` 整个 BO 做 CPU 映射，恒写合并 |

贯穿全程的三条共用规则：

- GPU 虚拟地址由驱动自己管：后端把可用区间报告为 [1 GiB, 4 GiB)。逻辑设备建 VM 时把这段向 VidMm 预留。同进程同一适配器的多个逻辑设备共用一份预留，各分一块子区间。见[显存与地址映射的设计](memory/design.md#GPU%20地址由驱动自己管)。
- Windows 后端没有 fd：打开适配器、建设备都靠 LUID，`pan_kmod_dev` 的 `base.fd` 恒 -1。见[设备枚举的设计](enumeration/design.md#多设备)。
- fd 方式的外部内存（opaque fd、dma_buf）一律拒绝，相关入口防御性返回错误，见[显存与地址映射的设计](memory/design.md#导入与导出)。Win32 的六种句柄的导入与导出归 [Win32 外部内存与同步](win32-external/README.md)。

枚举不到适配器、DEV_QUERY 失败等情形的行为见[设备枚举的参考](enumeration/reference.md#失败的返回码)。

D3DKMT 的调用细节与内核侧应答归 [kmod Windows 后端](../../umd-common/kmod-win/README.md)（`UMC-KMOD`）：打开适配器、建分配、映射见[kmod Windows 后端的设备与显存](../../umd-common/kmod-win/device-memory/README.md)。

## 同步对象在各环节的位置

所有同步对象落在 dxgkrnl 的监视栅栏上：64 位单调计数器，CPU 与 GPU 都能推进和等待。

- 建逻辑设备时注册三种同步类型：时间线、它的二值包装，以及栅栏带 Win32 句柄时选用的共享栅栏。`VkFence`、二值 `VkSemaphore`、时间线信号量都由它们实现，见[同步对象的组成](sync/README.md#组成)。
- 映射与驻留各产生一个分页点，取最大值记在 VM 上。`vkFreeMemory` 不等它：CPU 直接返回，分页点由下一次提交在 GPU 侧等待，见[显存与地址映射的设计](memory/design.md#一次%20vkAllocateMemory%20的流程)。
- 一次队列提交按"GPU 等待 → 提交 → GPU 信号"进 D3DKMT，等待与信号的对象就是本模块的同步对象，见[同步对象的设计](sync/design.md#VK-DEV-SYNC-SUBM%20提交中的等待与信号顺序)。
- TDR 之后监视栅栏饱和成 `UINT64_MAX`，读到即按设备丢失返回 `VK_ERROR_DEVICE_LOST`，见[命令执行 › 设备丢失](../commands/device-lost/README.md#报告链)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 队列建立、提交、设备丢失 | [Vulkan 命令执行](../commands/README.md)（`VK-CMD`） |
| 表面与交换链 | [Vulkan 窗口显示](../wsi/README.md)（`VK-WSI`） |
| D3DKMT 枚举、分配、映射、监视栅栏原语的调用细节与内核侧 | [kmod Windows 后端](../../umd-common/kmod-win/README.md)（`UMC-KMOD`） |
| dxgkrnl 的适配器枚举、地址与分页、监视栅栏的系统行为 | [外部组件](../../external/README.md)（`EXT`） |

## 下级模块

<!-- docs-tree:begin -->
- [设备枚举](enumeration/README.md)（`VK-DEV-ENUM`）：经 WDDM 接口找到 GPU，报告 Mali-G610。
- [显存与地址映射](memory/README.md)（`VK-DEV-MEM`）：驱动自行管理 GPU 地址，按指定地址映射显存。
- [同步对象](sync/README.md)（`VK-DEV-SYNC`）：Vulkan 的同步对象：时间线与二值信号量、CPU 等待，以及提交时排进 D3DKMT 的 GPU 等待与信号。
- [原生栅栏的 GPU 侧等待与信号](native-sync/README.md)（`VK-DEV-NSYNC`）：命令流前导与收尾里的 GPU 侧等待与写值，缺省关。
- [Win32 外部内存与同步](win32-external/README.md)（`VK-DEV-W32X`）：Win32 外部内存（OPAQUE_WIN32 与 KMT、D3D11 与 D3D12 句柄、全部格式）、Win32 外部信号量（含 D3D12 栅栏）与栅栏、keyed mutex。
- [稀疏绑定与驻留](sparse/README.md)（`VK-DEV-SPARS`）：在 Windows 上打开稀疏绑定与缓冲、二维图像的稀疏驻留，绑定经 GPU 地址更新回调。
- [版本与档案核对](profiles/README.md)（`VK-DEV-PROF`）：按 Roadmap 2022、2024、2026 核对特性与限值，写明达到的档与差的项。
<!-- docs-tree:end -->

## 术语

| 术语 | 定义 |
|---|---|
| 适配器 | dxgkrnl 的显示适配器对象，Windows 上枚举 GPU 的单位 |
| LUID | 适配器的本地唯一标识 |
| 监视栅栏 | WDDM 的 64 位单调计数器对象，CPU 与 GPU 都能推进和等待 |
| 分页点 | 系统的换页操作在分页栅栏上推进到的取值 |
| GPU 地址堆 | 驱动自管的 GPU 虚拟地址区间 |

其余术语见各小模块的术语表。

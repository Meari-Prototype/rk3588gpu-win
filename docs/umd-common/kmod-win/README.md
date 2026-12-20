---
id: UMC-KMOD
title: kmod Windows 后端
paths: []
---
# kmod Windows 后端

上级：[用户态公共层](../README.md)。

本模块是上游 mesa `pan_kmod` 接口的 Windows 实现：把原本对接 panthor 内核驱动的接口接到 WDDM 上。三个小模块各管一段：[设备与显存](device-memory/README.md)（`UMC-KMOD-DEV`）管适配器、分配与 GPU 地址，[任务提交](submission/README.md)（`UMC-KMOD-SUB`）管组与命令流，[同步](sync/README.md)（`UMC-KMOD-SYNC`）管栅栏与等待。

## 一次 Vulkan 提交从 PanVK 到内核驱动的全过程

准备各做一次，提交随每批命令进行。

准备阶段：

1. 建设备：枚举适配器识别应答头魔数，`D3DKMTOpenAdapterFromLuid` 打开适配器，`D3DKMTCreateDevice` 建设备，执行四条 `0xC00` DEV_QUERY 取 GPU 属性。见[设备与显存 › 设备建立](device-memory/design.md#UMC-KMOD-DEV-DEV%20设备建立与属性)。
2. 建 VM：VM 对象建一条分页队列，地址空间本身归系统。见[设备与显存 › GPU 地址](device-memory/design.md#UMC-KMOD-DEV-VM%20VM%20与%20GPU%20地址)。
3. 建 BO 与映射：`D3DKMTCreateAllocation2` 建 WDDM 分配；MAP 采用 `MapGpuVirtualAddress`，首次映射时驻留，分页点记在 VM 上。见[设备与显存 › 分配与 CPU 映射](device-memory/design.md#UMC-KMOD-DEV-BO%20分配与%20CPU%20映射)与[分页 fence](device-memory/design.md#分页%20fence)。
4. 建组：组是一个 WDDM 上下文，私有数据 `RKG_CTX_PRIV` 填三类核掩码与队列参数。见[任务提交 › 组与提交](submission/design.md#UMC-KMOD-SUB-GROUP%20组与提交)。

一次提交（`vkQueueSubmit`）的顺序见 `panvk_vX_gpu_queue.c` 的 `panvk_per_arch(gpu_queue_submit)`：

1. GPU 侧等待：本批全部等待对象合并成一次 `WaitForSynchronizationObjectFromGpu`；待同步的分页点并进这次等待。原语在[同步](sync/README.md)，分页点的记账在[设备与显存](device-memory/README.md)。
2. 提交：`pan_wddm_kmod_group_submit` 一次 `D3DKMTSubmitCommand`，私有数据 `RKG_SUB_PRIV` 携带一到八条命令流，超过八条拆成多次调用。见[任务提交](submission/README.md)。
3. GPU 侧信号：提交之后逐个 `SignalSynchronizationObjectFromGpu`。顺序纪律是先发全部等待、再提交、后信号，见 `pan_wddm_fence.h`。
4. 应用等结果：CPU 等监视栅栏到点。BO 的空闲不由本后端记账：同一 VM 上有几个提交上下文时 VM 时间线到点不代表前序全部完成，gallium 按每个上下文的提交栅栏判，op 表的 `bo_wait` 返回失败。见[同步 › CPU 等待与超时](sync/design.md#cpu%20等待与超时)与[VM 时间线](sync/design.md#UMC-KMOD-SYNC-TL%20VM%20时间线)。

D3D 用户态驱动采用同一套路径，只有内核调用的通道不同：适配器与设备由 D3D 运行时代办，内核调用经运行时回调表而不是直调 `D3DKMT*`，提交由 Gallium 批次路径驱动。两种通道的逐项差别见[设备与显存 › 两种调用方式](device-memory/README.md#两种调用方式)与[任务提交 › 三种传输层](submission/README.md#三种传输层)。

## 三个小模块共用的数据结构与规则

| 共用项 | 内容 | 依据 |
|---|---|---|
| 传输层函数表 `struct pan_wddm_xport` | 本后端的全部内核调用收进一个函数表。KMT 传输直调 `D3DKMT*`，回调传输经 D3D 运行时。三个小模块都只经函数表调用，不直接访问内核接口 | `pan_wddm_xport.h` 的 `struct pan_wddm_xport` |
| 上下文句柄的中立化 | Escape、建组、拆组、提交、GPU 等、GPU 信号六个入口把句柄提成 `uint64_t`：KMT 侧截断到 32 位，回调侧原样传指针宽 `HANDLE` | `pan_wddm_xport.h` 的入口声明 |
| 返回码约定 | 内核通道回 `NTSTATUS`，统一折成 `0`、`-ENODEV`、`-EACCES`、`-ETIMEDOUT`、`-1`；回调传输先把 `HRESULT` 折成 `NTSTATUS` 再经同一张表 | `pan_wddm_kmod.h` 的返回码定义、`pan_wddm_fence.c` 的 `fence_nt_ret`、`pan_wddm_xport_d3dddi.c` 的 `rt_hr_to_nt` |
| 对象归属 | `pan_wddm_kmod_dev` 一个对应一个 D3DKMT 设备；`pan_wddm_kmod_bo` 一块对应一块 WDDM 分配；VM 只承载一条分页队列 | `pan_wddm_kmod_priv.h` 与 `pan_wddm_kmod.c` 的结构定义、`wddm_vm_create` |
| BO 让出与收回的接线 | 让出、收回与阈值在设备与显存；映射已让出的 BO 先收回；提交引用已让出的 BO 直接拒绝。两个小模块按这条规则接起来 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_offer`、`pan_wddm_kmod_bo_reclaim`；`pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_submit` |
| 拒绝日志的口径 | 拒绝与失败日志同一个原因只写第一次全文，之后只累加计数 | `pan_wddm_kmod.c` 的 `wddm_log_now` |

设备丢失贯穿三个小模块：组状态 Escape 报致命队列，监视栅栏读到 TDR 饱和值判丢失，提交失败折成 `-ENODEV` 上报。各侧的写法见[任务提交 › 失败处理](submission/design.md#UMC-KMOD-SUB-STATE%20组状态与失败处理)、[同步 › 错误分类](sync/design.md#错误分类)与 [dxgkrnl 的监视栅栏规则](sync/platform.md)。

## 下级模块

<!-- docs-tree:begin -->
- [设备与显存](device-memory/README.md)（`UMC-KMOD-DEV`）：打开适配器，创建分配，管理 GPU 地址。
- [任务提交](submission/README.md)（`UMC-KMOD-SUB`）：提交命令流：Vulkan 驱动直接调用 D3DKMT，D3D 用户态驱动经运行时回调。
- [同步](sync/README.md)（`UMC-KMOD-SYNC`）：用 WDDM 监视栅栏实现栅栏与等待。
- [硬件队列与原生栅栏](hwq-native/README.md)（`UMC-KMOD-HWQ`）：系统打开硬件调度时，D3D、Vulkan 与 OpenCL 两条路径建上下文都带硬件队列标志，经硬件队列提交与等待。原生栅栏属同步模块。
<!-- docs-tree:end -->

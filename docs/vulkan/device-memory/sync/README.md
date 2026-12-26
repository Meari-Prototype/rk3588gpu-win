---
id: VK-DEV-SYNC
title: 同步对象
paths:
  - mesa:src/panfrost/vulkan/vk_wddm_sync.c
  - mesa:src/panfrost/vulkan/panvk_wddm_sync_glue.c
  - mesa:src/panfrost/vulkan/panvk_physical_device.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue_wddm.c
  - mesa:src/panfrost/vulkan/csf/panvk_gpu_queue_wddm.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_bind_queue.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_fence.c
  - mesa:src/vulkan/runtime/vk_fence.c
  - mesa:src/vulkan/runtime/vk_sync_binary.c
---
# 同步对象

本模块把 Vulkan 的栅栏与信号量接到 WDDM 的监视栅栏上。模块注册同步类型，实现时间线与二值两种对象，实现 CPU 侧的等待与超时。一次队列提交里等待与信号的顺序也在这里排定。

监视栅栏（monitored fence）是 dxgkrnl 的 64 位单调计数器对象，CPU 与 GPU 都能推进和等待。对象类型、建法、出参与 TDR 饱和值是系统的规则，见 [dxgkrnl 的 monitored fence 对象](../../../external/dxgkrnl/scheduling.md#monitored%20fence%20对象)。

## 职责

- 负责：为逻辑设备注册三种同步类型（监视栅栏上的时间线、它的二值包装，以及栅栏带 Win32 句柄时选用的共享栅栏）；实现时间线与共享栅栏类型的 ops；把一次队列提交的等待排在提交之前、信号排在提交之后；把设备移除与 TDR 转成 `VK_ERROR_DEVICE_LOST`；时间线信号量与栅栏按 Win32 句柄导入导出。
- 不负责：监视栅栏原语的建毁、读值、CPU 与 GPU 等待，归 [kmod Windows 后端 › 同步](../../../umd-common/kmod-win/sync/README.md)（`UMC-KMOD`）；每 VM 分页栅栏的建立与记账同归该模块，本模块只调用它的查询与等待。
- 不负责：队列建立、提交流的组装与 TDR 判定，归 [Vulkan 命令执行 › 设备丢失](../../commands/device-lost/README.md)（`VK-CMD`）；交换链的呈现等待归 [窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 类型注册与胶水 | `VK-DEV-SYNC-GLUE` | 分配并持有三种同步类型，向同步对象提供逻辑设备的 `pan_kmod_dev`；Win32 的时间戳校准入口放在同一编译单元 | `panvk_wddm_sync_glue.c` 的 `panvk_wddm_sync_glue_create`、`panvk_wddm_sync_glue_destroy`、`panvk_wddm_sync_get_kmod_dev`、`panvk_GetPhysicalDeviceCalibrateableTimeDomainsKHR`、`panvk_GetCalibratedTimestampsKHR`；`vk_wddm_sync.h` 的 `vk_wddm_sync_get_type`；`panvk_physical_device.c` 的 `get_device_sync_types` |
| 时间线与二值 ops | `VK-DEV-SYNC-TLOP` | 时间线类型的特征与 ops、二值包装到时间线点的换算、对象的建毁与移动 | `vk_wddm_sync.c` 的 `vk_wddm_sync_get_type`、`vk_wddm_sync_init`、`vk_wddm_sync_finish`、`vk_wddm_sync_signal`、`vk_wddm_sync_signal_many`、`vk_wddm_sync_move`、`vk_wddm_sync_resolve` |
| CPU 等待与超时 | `VK-DEV-SYNC-WAIT` | CPU 等一组点、读当前值、原语返回值到 `VkResult` 的映射、TDR 饱和值按设备丢失上报 | `vk_wddm_sync.c` 的 `fence_st_to_vkresult`、`vk_wddm_sync_get_value`、`vk_wddm_sync_wait_many`、`vk_wddm_sync_gpu_wait`、`vk_wddm_sync_gpu_signal` |
| Win32 句柄与共享栅栏 | `VK-DEV-SYNC-W32` | 时间线类型的三个 Win32 回调（建时导出、导出交副本、导入替换载荷）；共享栅栏类型的特征、建法与奇偶编码的纯函数；栅栏的 Win32 入口 | `vk_wddm_sync.c` 的 `vk_wddm_sync_set_win32_export_params`、`vk_wddm_sync_export_win32_handle`、`vk_wddm_sync_import_win32_handle`、`vk_wddm_fence_get_type`、`vk_wddm_fence_init`、`vk_wddm_fence_gpu_signal`、`vk_wddm_fence_wait_many`；`vk_wddm_sync.h` 的 `vk_wddm_fence_parity_signal`、`vk_wddm_fence_parity_wait`、`vk_wddm_fence_parity_reset`；`vk_fence.c` 的 Win32 一段 |
| 提交中的等待与信号顺序 | `VK-DEV-SYNC-SUBM` | 一次提交按"GPU 等待 → 提交 → GPU 信号"排进 D3DKMT，分页点并进 GPU 等待，调试模式下先发内部点再 CPU 等 | `csf/panvk_vX_gpu_queue.c` 的 `panvk_queue_submit_init_waits`、`panvk_queue_submit_ioctl`、`panvk_queue_submit_process_signals`；`csf/panvk_vX_gpu_queue_wddm.c` 的 `panvk_gpu_queue_wait_paging` 与各 WDDM 提交钩子；`csf/panvk_vX_bind_queue.c` 的 `panvk_per_arch(bind_queue_submit)`、`panvk_bind_queue_wait_paging` |

## Vulkan 对象与底层对象

| Vulkan 对象 | 底层对象 | 谁推进 | 谁等待 |
|---|---|---|---|
| 时间线信号量 | 一个监视栅栏，值即提交点 | GPU：所在队列的上下文；CPU：`vkSignalSemaphore` | GPU：提交前；CPU：`vkWaitSemaphores`；带 Win32 句柄时与对方进程或 D3D 共享 |
| 二值信号量 | 时间线加 `vk_sync_binary` 包装 | 同上 | 同上 |
| `VkFence` | 同二值信号量；带 Win32 句柄时换成共享栅栏 | GPU：提交之后 | CPU：`vkWaitForFences`、`vkGetFenceStatus` |
| 共享栅栏 | 一个可共享的监视栅栏，计数值奇数表示已发信号、偶数表示未发信号 | GPU：提交之后；CPU：复位 | CPU：`vkWaitForFences`；带 Win32 句柄时与对方进程或 D3D 共享 |
| 队列内部时间线 | 每队列一个独立的监视栅栏 | GPU：提交之后 | CPU：建队列与调试时 |
| 每 VM 分页点 | 分页队列的监视栅栏，由系统的换页推进 | 系统 | GPU：提交前；绑定队列：CPU |
| utrace 时间戳缓冲 | 每队列一个时间线，值由提交收尾时发出 | GPU：提交之后 | CPU：取时间戳的回调 |

- 二值对象在时间线上只占一个点：信号落到 `next_point`，复位只把 `next_point` 加一，不进内核。因此 `vkResetFences` 不产生系统调用，只经过包装层的 `reset`。
- 时间线信号量使用原生时间线：类型声明 `VK_SYNC_FEATURE_WAIT_BEFORE_SIGNAL`，设备因此采用原生时间线模式与立即提交模式，没有提交线程 `[参考: src/vulkan/runtime/vk_device.c:195-201]`。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 监视栅栏的建毁、读值、CPU 等待与超时换算 | [kmod Windows 后端 › 同步](../../../umd-common/kmod-win/sync/README.md)（`UMC-KMOD`） |
| 分页栅栏的建立、记账与 VM 时间线 | 同上 |
| 提交流的组装、组状态查询与设备丢失判定 | [Vulkan 命令执行 › 设备丢失](../../commands/device-lost/README.md)（`VK-CMD`） |
| 交换链的呈现等待 | [窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`） |
| 内存的 Win32 句柄、键控互斥与内存导出 | [Win32 外部内存与同步](../win32-external/README.md) |
| 帧缓冲地址与显存映射 | [显存与地址映射](../memory/README.md)（`VK-DEV-MEM`） |

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/vk_wddm_sync.c`、`.h` | 时间线类型的 ops、二值换算、CPU 侧等待与返回值映射；类型工厂的声明与 `get_kmod_dev` 回调约定。本项目新增 |
| `src/panfrost/vulkan/panvk_wddm_sync_glue.c` | 类型对的存放与销毁、取 `pan_kmod_dev` 的回调、Win32 时间戳校准入口。本项目新增 |
| `src/panfrost/vulkan/panvk_physical_device.c`、`.h` | 同步类型的注册（`get_device_sync_types`）与类型对的存放字段。本项目改 |
| `src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c` | 提交里排等待与信号、分页点等待、队列内部时间线的建与用。本项目改 |
| `src/panfrost/vulkan/csf/panvk_vX_bind_queue.c` | 绑定队列的 CPU 侧等待与信号。本项目改 |
| `src/panfrost/lib/kmod/pan_wddm_fence.c`、`.h` | 监视栅栏原语，归 [kmod Windows 后端 › 同步](../../../umd-common/kmod-win/sync/README.md)，与 Gallium 共用 |
| `src/vulkan/runtime/vk_fence.c`、`vk_sync_binary.c` | `VkFence` 与二值包装的通用实现，上游代码；Win32 的查询、导入与导出入口在本项目补的一段 |

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
所属中模块依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../../d3d12/backend/README.md)（`D12-PVK`）、[Linux 来宾](../../../virtualization/linux-guest/README.md)（`VRT-LNX`）、[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）、[计算](../../commands/compute/README.md)（`VK-CMD-COMP`）、[设备丢失](../../commands/device-lost/README.md)（`VK-CMD-LOST`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：四个微模块的工作原理、并发规则与设计选择。
- [reference.md](reference.md)：时间线类型的 ops 表、返回值映射与日志行。
- [testing.md](testing.md)：主机单测的归属、开发板测试与验证记录。
- [troubleshooting.md](troubleshooting.md)：诊断日志、读法与现象处理。

## 术语

| 术语 | 定义 |
|---|---|
| 监视栅栏 | WDDM 的 64 位单调计数器对象，CPU 与 GPU 都能推进和等待 |
| 点 | 监视栅栏计数器的一个取值。"等第 `value` 点"即等到计数值不小于 `value` |
| 时间线 | 直接向应用与驱动提供点的同步对象，点单调递增 |
| 二值对象 | 只有已发信号与未发信号两态的对象，实现方式是在时间线上占一个点 |
| 分页点 | 系统的换页操作在分页栅栏上推进到的取值 |
| 共享栅栏 | 载荷是可共享监视栅栏的同步类型，计数值奇数表示已发信号、偶数表示未发信号 |
| TDR 饱和值 | `UINT64_MAX`。系统在 TDR 时把它置入被 TDR 上下文的监视栅栏，正常信号到不了该值 |

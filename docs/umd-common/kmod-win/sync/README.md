---
id: UMC-KMOD-SYNC
title: 同步
paths:
  - mesa:src/panfrost/lib/kmod/pan_wddm_fence.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_fence.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_kmt.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_vm_sync_test.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_paging_test.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_fence_share_test.c
  - mesa:meson.build
  - mesa:src/panfrost/lib/kmod/panthor_kmod.c
---
# 同步

上级：[kmod Windows 后端](../README.md)。

本模块用 WDDM 的监视栅栏（monitored fence）实现 pan_kmod 的栅栏与等待接口：同步原语、VM 时间线、分页栅栏、共享栅栏。D3D 用户态驱动与 Vulkan 驱动共用这一套。代码约 700 行，分成四个微模块。

## 职责

- 同步原语：建、毁、读当前值、CPU 信号、CPU 等待、GPU 等待、GPU 信号、上下文时间线屏障，见 `pan_wddm_fence.h`。
- VM 时间线：每 VM 一个懒建的监视栅栏加用户态侧点值记账，替代上游 panthor 后端的内核 syncobj 时间线，见 `pan_wddm_kmod.c` 的 `wddm_vm_sync_fence_ensure`。
- 不在 BO 上记读写点：同一 VM 上有几个提交上下文时 VM 时间线到点不代表前序全部完成，按它判 BO 空闲会提前放行。BO 的空闲由 gallium 按每个上下文的提交栅栏记账（`gallium/drivers/panfrost/pan_bo_sync.h`）；op 表的 `bo_wait` 返回失败并写原因，见 `pan_wddm_kmod.c` 的 `wddm_bo_wait`。
- 分页栅栏：记下 Map/MakeResident 回的最大分页点，供提交路径在 GPU 侧等待，见 `pan_wddm_kmod.c` 的 `wddm_vm_record_paging_fence`、`pan_wddm_kmod_vm_paging_point`。
- 共享栅栏：把监视栅栏建、开、导出成 NT 句柄，供进程之间与 D3D11、D3D12 一侧交换同步对象（OpenCL 的信号量与 Vulkan 的 Win32 外部信号量经过这条路）。只在 KMT 传输下可用，见 `pan_wddm_fence.h`。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 监视栅栏原语 | `UMC-KMOD-SYNC-FENCE` | 建、毁、读、CPU 信号、CPU 等待、GPU 等待、GPU 信号、上下文时间线屏障 | `pan_wddm_fence.c` 的 `pan_wddm_fence_create`、`pan_wddm_fence_destroy`、`pan_wddm_fence_read`、`pan_wddm_fence_signal_from_cpu`、`pan_wddm_fence_wait_from_cpu`、`pan_wddm_fence_wait_from_gpu`、`pan_wddm_fence_signal_from_gpu`、`pan_wddm_fence_context_barrier` |
| VM 时间线 | `UMC-KMOD-SYNC-TL` | 每 VM 一个懒建栅栏加用户态点值记账与快照 | `pan_wddm_kmod.c` 的 `wddm_vm_sync_fence_ensure`、`pan_wddm_kmod_vm_sync_snapshot`、`panthor_kmod_vm_sync_handle`、`panthor_kmod_vm_sync_lock`、`panthor_kmod_vm_sync_unlock` |
| 分页栅栏 | `UMC-KMOD-SYNC-PAGE` | 分页点取最大记在 VM 上，提交路径查询并进 GPU 等待 | `pan_wddm_kmod.c` 的 `wddm_vm_record_paging_fence`、`pan_wddm_kmod_vm_paging_point` |
| 共享栅栏 | `UMC-KMOD-SYNC-SHARE` | 建可导出的栅栏、按 NT 句柄打开、导出 NT 句柄；gallium 的四个回调 | `pan_wddm_fence.c` 的 `pan_wddm_fence_create_shared`、`pan_wddm_fence_open_shared`、`pan_wddm_fence_export_nt_handle`；`pan_fence.c` 的 `panfrost_semaphore_create`、`panfrost_create_fence_win32`、`panfrost_fence_get_win32_handle` |

## 边界

- Vulkan 的 vk_sync 面（binary 转换、返回值映射成 VkResult）归 [Vulkan 同步对象](../../../vulkan/device-memory/sync/README.md)。
- gallium 的 pipe_fence 与前端同步口 `panfrost_wddm_context_sync` 归 D3D 用户态驱动的 panfrost Windows 后端。
- 让出与收回本身的规则归[设备与显存](../device-memory/README.md)；本模块只接收回交来的分页点。
- 上游 panthor 私有导出里与同步无关的部分（`get_flush_id`、`get_csif_props`）归[设备与显存](../device-memory/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 监视栅栏原语与共享栅栏 | `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_fence.c`、`pan_wddm_fence.h`（本项目新增） |
| VM 时间线、分页栅栏记账 | `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_kmod.c`（本项目改） |
| 传输层的同步入口 | `pan_wddm_xport.h`、`pan_wddm_xport_kmt.c`、`pan_wddm_xport_d3dddi.c`（同目录） |
| 电脑单元测试 | `pan_wddm_kmod_vm_sync_test.c`、`pan_wddm_kmod_paging_test.c`、`pan_wddm_fence_share_test.c`（同目录），注册在 `meson.build` |

上游 mesa 的 panthor 后端用内核 syncobj 实现同一组接口，见上游文件 `src/panfrost/lib/kmod/panthor_kmod.c`；Windows 后端全部换成监视栅栏，接口形状保持一致，见 `pan_wddm_kmod.c` 的 `wddm_vm_sync_fence_ensure`。

## 两种传输层下的同步对象

原语不直接调系统接口，经传输表进内核。两种传输在建设备时选定，同步对象在两边的差别：

| 项 | D3D 用户态驱动（运行时回调） | Vulkan 驱动（D3DKMT） |
|---|---|---|
| 建设备的入口 | `pan_wddm_kmod_dev_create_from_rt` | `pan_wddm_kmod_dev_create` |
| 同步对象句柄 | 32 位 D3DKMT_HANDLE；回调侧 D3DDDICB 结构里的同步对象句柄同宽，无需中立化 | 32 位 D3DKMT_HANDLE |
| 设备句柄 | D3DDDICB 同步结构没有 hDevice 字段；回调首参的运行时设备句柄由传输层上下文提供 | 结构里填 kmod 设备的 hDevice |
| GPU 等/信号的上下文句柄 | 回调侧是指针宽 HANDLE | KMT 侧 32 位 |
| 上下文句柄的中立化 | 传输入口统一收 uint64：回调侧原样传 HANDLE，KMT 侧 32 位零扩展 | 同一套原语，无差别 |
| 共享栅栏的建、开、导出 | 不支持：运行时没有导出或打开同步对象的回调，调用被拒绝并写一行原因 | `D3DKMTShareObjects` / `D3DKMTOpenSyncObjectFromNtHandle2`，直调，不进传输表，见 `pan_wddm_fence.c` 的 `pan_wddm_fence_create_shared` |

依据：`pan_wddm_fence.h` 的建法约定。

GPU 等与信号排在哪个对象上按组的状态定：系统打开硬件调度、组有硬件队列记录且传输有队列入口时排在组的硬件队列上（队列句柄按 64 位传递，KMT 侧截断到 32 位），其余情况在上下文上。见[硬件队列的设计](../hwq-native/design.md#UMC-KMOD-HWQ-SYNC%20GPU%20侧等待与信号)与 `pan_wddm_fence.c` 的 `fence_hwq_rec`。

## 依赖

- 依赖[设备与显存](../device-memory/README.md)的传输层（所有内核调用经它进系统）。
- 依赖[任务提交](../submission/README.md)的组句柄作 GPU 等/信号的上下文。
- 被 [Vulkan 同步对象](../../../vulkan/device-memory/sync/README.md)与 panfrost Windows 后端依赖。

## 本目录文件

- [design.md](design.md)：四个微模块的工作原理与设计选择。
- [reference.md](reference.md)：原语与导出接口。
- [testing.md](testing.md)：单元测试与开发板验证。
- [platform.md](platform.md)：dxgkrnl 对监视栅栏的外部规则。

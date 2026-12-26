---
id: VK-CMD-LOST
title: 设备丢失
paths:
  - mesa:src/panfrost/vulkan/panvk_vX_device.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue_wddm.c
  - mesa:src/panfrost/vulkan/csf/panvk_gpu_queue_wddm.h
  - mesa:src/panfrost/vulkan/panvk_group_state.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_bind_queue.c
  - mesa:src/panfrost/vulkan/panvk_device.h
  - mesa:src/panfrost/vulkan/panvk_macros.h
  - mesa:src/panfrost/vulkan/panvk_mempool.c
  - mesa:src/panfrost/lib/kmod/pan_kmod.h
  - mesa:src/panfrost/vulkan/vk_wddm_sync.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_fence.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_submit.c
---
# 设备丢失

本模块写 GPU 复位（TDR）或设备移除怎样从内核驱动上报到应用，以及丢失之后驱动与应用各自的状态。

## 职责

- 负责：把 TDR 与设备移除从内核驱动上报到应用。
- 负责：说明哪些调用点检查状态，以及丢失之后驱动与应用的状态。
- 不负责：复位本身，归 GPU 内核驱动（`KMD-RCV-TDR`）与 dxgkrnl。
- 不负责：同步对象的类型与语义，归[同步对象](../../device-memory/sync/README.md)（`VK-DEV-SYNC`）。
- 不负责：提交失败后把队列标成设备丢失，由提交路径实现，见[报告链](#报告链)。

## 报告链

1. 系统侧：TDR 判定 GPU 停止响应后复位上下文。被复位上下文的 monitored fence 一律饱和成 `UINT64_MAX`，系统规则见 [dxgkrnl 的 monitored fence 对象](../../../external/dxgkrnl/scheduling.md)。此时提交与 Escape 返回 `STATUS_DEVICE_REMOVED`（`0xC00002B6`，判定见 `lib/kmod/pan_wddm_fence.h`）。系统的阶段与规则见 [dxgkrnl 的 TDR](../../../external/dxgkrnl/tdr.md)，内核驱动一侧见 [GPU 内核驱动 › TDR](../../../kmd/recovery/tdr/README.md)（`KMD-RCV-TDR`）。
2. kmod Windows 后端：把 `0xC00002B6` 转成 `-ENODEV`，并写一条 `device removed (TDR)` 错误日志（`lib/kmod/pan_wddm_kmod_submit.c`）。
3. PanVK：把 `-ENODEV` 与 fence 饱和值一律转成 `VK_ERROR_DEVICE_LOST` 上抛（`vk_wddm_sync.c` 的 fence 判定，`csf/panvk_vX_gpu_queue.c` 的 `vk_queue_set_lost` 调用点）。
4. PanVK 的建显存与映射：建 BO、导入、GPU 映射、CPU 映射的 kmod 接口只返回成败，不带原因。这些调用失败之后，PanVK 经 `pan_kmod_dev_query_removed` 查询内核设备是否已移除；已移除时把逻辑设备标成丢失（`vk_device_set_lost`）并返回 `VK_ERROR_DEVICE_LOST`，没有移除时返回原错误码。判定只有一份，见[建显存与映射失败时的错误码](#建显存与映射失败时的错误码)。
5. 组因页错误被杀：命令流读写未映射的 GPU 地址时，内核驱动杀掉这个调度组，组状态记 `FATAL_FAULT`，并向系统报 `DXGK_INTERRUPT_DMA_PAGE_FAULTED`；系统由 `VidSchiMarkDeviceAsError` 把肇事包所属的设备置错，此后这个设备的新提交被系统丢弃，不再交给驱动，规则见 [dxgkrnl 的页错误处理](../../../external/dxgkrnl/scheduling.md)。内核驱动一侧见 [GPU 内核驱动 › 页错误](../../../kmd/recovery/page-faults/design.md)。PanVK 在下一次状态检查（`panvk_device_check_status`）里经 Escape `GROUP_GET_STATE` 读到 `FATAL_FAULT`，按[组状态查询的判定](#组状态查询的判定)判丢，返回 `VK_ERROR_DEVICE_LOST`。
6. OpenGL（zink）：zink 收到 `VK_ERROR_DEVICE_LOST` 后置设备丢失（日志 `MESA: error: zink: DEVICE LOST!`），此后结束的批次不再提交。丢掉的批次仍标成已结束，映射它写过的缓冲（例如取查询结果）的等待随即返回，应用不会卡在等待上；读回的内容没有被 GPU 写过，不是有效数据。处置与原因见 [zink 转换的设计 › 设备丢失之后的批次](../../../opengl/zink/translation/design.md#设备丢失之后的批次)。

## 建显存与映射失败时的错误码

`panvk_device.h` 的两个宏供各调用点共用，调用点不各自判断：

| 宏 | 内核设备已移除 | 没有移除 |
|---|---|---|
| `panvk_kmod_error(dev, error)` | `vk_device_set_lost`，消息 `kernel device removed`，返回 `VK_ERROR_DEVICE_LOST` | 与 `panvk_error(dev, error)` 相同 |
| `panvk_kmod_errorf(dev, error, 格式, ...)` | `vk_device_set_lost`，消息是调用点给的格式串，返回 `VK_ERROR_DEVICE_LOST` | 与 `panvk_errorf` 相同 |

- 原因：设备移除后这些调用全部失败且不会恢复。照原错误码返回时，应用收到 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 一类的码，会按内存不足处理；一致性测试把这类用例记成失败，不记成设备丢失。
- 写成宏的原因：运行时的设备丢失日志带文件与行号，宏使日志指向失败的调用点。
- 设备已标成丢失时 `vk_device_set_lost` 不再写日志，只返回 `VK_ERROR_DEVICE_LOST`。
- 查询入口在设备没有移除时多发一次只读的 Escape，只在失败之后调用。查询入口的行为见 [kmod Windows 后端 › 设备移除之后的非释放调用](../../../umd-common/kmod-win/device-memory/design.md#设备移除之后的非释放调用)。

用到这两个宏的调用点：

| 调用点 | 失败的 kmod 调用 | 没有移除时的错误码 |
|---|---|---|
| `panvk_priv_bo.c` 的 `panvk_priv_bo_create_labeled`（驱动内部的全部 BO） | 建 BO、GPU 映射 | `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| 同上 | CPU 映射 | `VK_ERROR_OUT_OF_HOST_MEMORY` |
| `panvk_device_memory.c` 的 `panvk_AllocateMemory` | 建 BO、GPU 映射 | `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| 同上，以及 `panvk_GetMemoryWin32HandlePropertiesKHR` | 按 NT 句柄导入 | `VK_ERROR_INVALID_EXTERNAL_HANDLE` |
| `panvk_device_memory.c` 的 `panvk_MapMemory2KHR`；`panvk_host_copy.c` 的 `mmap_plane` | CPU 映射 | `VK_ERROR_MEMORY_MAP_FAILED` |
| `panvk_sparse.c` 的 `panvk_map_to_blackhole`（稀疏缓冲与稀疏图像建立时） | 建黑洞 BO、GPU 映射 | `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| `panvk_d3d12_memory.c` 的堆导入 | 按分配句柄导入、GPU 映射 | `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| `panvk_vX_device.c` 的 `panvk_per_arch(create_device)` | 建 VM | `VK_ERROR_OUT_OF_HOST_MEMORY` |

从内存池取内存的路径（描述符、着色器、命令流、查询池等）不直接得到错误码：池只返回空指针。池在建 BO 得到 `VK_ERROR_DEVICE_LOST` 时把 `errno` 置成 `-ENODEV`（`panvk_mempool.c` 的 `panvk_pool_alloc_backing`），调用方的 `panvk_error` 经 `panvk_catch_indirect_alloc_failure`（`panvk_macros.h`）把它换成 `VK_ERROR_DEVICE_LOST`。命令缓冲录制期间的池分配走同一个函数，错误记在命令缓冲上，由 `vkEndCommandBuffer` 返回。这条通道与主机内存不足（`-ENOMEM`）的通道是同一个。

黑洞 BO 在第一次用到时才建。建立失败时 `panvk_get_blackhole` 返回空指针：`panvk_map_to_blackhole` 按上表返回错误；绑定队列里的黑洞映射（`csf/panvk_vX_bind_queue.c` 的 Windows 分支）返回失败，队列被标成丢失。

## 哪些调用点检查

| 调用 | 检查内容 |
|---|---|
| `vkCreateDevice` | 建队列的初始化命令流：提交、GPU 信号、CPU 等待任一步失败时，`-ENODEV` 返回 `VK_ERROR_DEVICE_LOST`，其余返回 `VK_ERROR_INITIALIZATION_FAILED`；调度组创建遇到 `-ENODEV` 也返回 `VK_ERROR_DEVICE_LOST`（`csf/panvk_vX_gpu_queue.c` 的 `init_subqueue` 与 `csf/panvk_vX_gpu_queue_wddm.c` 的 `create_group`；提交钩子在 `csf/panvk_vX_gpu_queue_wddm.c`） |
| `vkQueueSubmit` | 提交前的 GPU 等待、分页点等待、组提交失败时 `vk_queue_set_lost` 判丢队列；队列判丢之后再次提交直接返回 `VK_ERROR_DEVICE_LOST`（同文件的 `panvk_queue_submit_ioctl` 与 `gpu_queue_submit`） |
| `vkGetFenceStatus`、`vkWaitSemaphores` 等 | 运行时先调驱动的 `panvk_device_check_status`，失败即把该结果返回应用（`src/vulkan/runtime/vk_fence.c`、`vk_semaphore.c`）[参考: src/vulkan/runtime/vk_fence.c:287-289、vk_semaphore.c:366-368] |
| 取信号量计数值 | 底层 fence 读到饱和值 `UINT64_MAX`，返回 `VK_ERROR_DEVICE_LOST`（`vk_wddm_sync.c`） |
| 建显存与映射（`vkAllocateMemory`、`vkMapMemory`、建稀疏资源，以及驱动内部建 BO 的全部入口） | kmod 调用失败之后查询内核设备是否已移除，见[建显存与映射失败时的错误码](#建显存与映射失败时的错误码) |

`panvk_device_check_status`（`panvk_vX_device.c`）逐队列、逐 VM 查三样：

- 各子队列上下文里的 CS 错误字段非零（读回显存，`CS_FAULT`），见 `csf/panvk_vX_gpu_queue.c` 的 `gpu_queue_check_status`（WDDM 钩子在 `csf/panvk_vX_gpu_queue_wddm.c`）。
- 调度组状态：Escape `GROUP_GET_STATE`（`0xC0A`，接口见 [GPU 内核驱动的渲染类 Escape](../../../kmd/uapi/render-escapes/README.md)）。判定见下文[组状态查询的判定](#组状态查询的判定)。
- GPU 地址空间状态不再是可用（由 kmod 层的 `pan_kmod_vm_query_state` 查询）。

绑定队列的同名检查恒返回成功，不查状态（`csf/panvk_vX_bind_queue.c`）。

### 组状态查询的判定

运行时的 `vk_device_check_status` 只接受驱动返回 `VK_SUCCESS` 或 `VK_ERROR_DEVICE_LOST`，并且返回 `VK_ERROR_DEVICE_LOST` 之前设备必须已标记丢失，否则调试构建在断言处中止 [参考: src/vulkan/runtime/vk_device.h 的 vk_device_check_status]。因此，判丢的分支一律经 `vk_queue_set_lost` 返回。查询本身失败时没有第三种返回值，驱动按下表在"判丢"与"按未丢失返回"之间选择。判定是 `panvk_group_state.h` 的纯函数 `panvk_group_state_judge`，`gpu_queue_check_status` 调用它。

| 查询的返回值 | 组状态 | 结果 | 日志 |
|---|---|---|---|
| 0 | 不含 TIMEDOUT 与 FATAL_FAULT | 未丢失 | 无 |
| 0 | 含 TIMEDOUT 或 FATAL_FAULT | 判丢 | `group state: hContext=…, err=0, state=…, fatal_queues=…` |
| `-ENODEV`（`STATUS_DEVICE_REMOVED`、`STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`） | 不读 | 判丢 | 同上，`err=-19` |
| `-ENOMEM`（内核驱动的内存或内核对象地址空间不足） | 不读 | 按未丢失返回，下一次检查重新查询 | 第一次写 `panvk: queue … (hContext=…): group state query failed with err=-12, nt=0x… (kernel driver out of memory or of kernel object address space) …`；此后只计数，销毁队列时次数大于 1 则写 `… failed with err=-ENOMEM <N> times in total` |
| 其余失败（`-EACCES`、`-1` 等） | 不读 | 判丢 | `group state: hContext=…, err=…, nt=0x…, state=0x0, fatal_queues=0x0` |

- `-ENOMEM` 不判丢的原因：判丢不可撤销，应用只能重建设备；内核驱动的内存不足会恢复。组若确已被停掉，查询恢复后即判丢。命令流错误另由子队列上下文的错误字段判断，不依赖这次查询。
- 其余失败判丢的原因：内核驱动拒绝了这次查询，例如找不到这个组，重试也不会成功。Linux 的上游实现对查询失败一律判丢，本驱动除 `-ENOMEM` 外与它相同。
- 查询入口是 kmod Windows 后端的 `pan_wddm_kmod_group_get_state_nt`，它在失败时交回原始的 NTSTATUS（上表日志中的 `nt=`）。`-ENOMEM` 由驱动按上表只在第一次写出，kmod 后端对它不写日志：内存不足持续时每次检查（`vkGetFenceStatus`、`vkGetSemaphoreCounterValue`、`vkGetQueryPoolResults` 等）都会重新查询并失败，逐次写日志会占满日志。其余失败由 kmod 后端另写一行 `Escape(GROUP_GET_STATE) failed …` 或 `Escape(GROUP_GET_STATE) inner status failed …`，带原始的 NTSTATUS。
- 主机单测 `panvk_group_state`（`src/panfrost/vulkan/tests/panvk_group_state_test.c`，仅在 x64 上运行）对上表每类返回值、`DRM_PANTHOR_GROUP_STATE_*` 的每个位与合法组合各输入一次。查询失败时另输入一个非 0 的状态，核对判定不读它。另对三个内存不足的 NTSTATUS（含开发板实测的 `STATUS_INSUFFICIENT_RESOURCES`，`0xC000009A`）各连续检查 8 次，捕获 stderr 核对只写一行且带 `nt=`。`gpu_queue_check_status` 本身要有建好的队列，没有主机单测。
- 主机单测 `pan_wddm_xport_d3dddi`（`src/panfrost/lib/kmod/pan_wddm_xport_d3dddi_test.c`）核对 kmod 一侧：`pan_wddm_kmod_group_get_state_nt` 连续 6 次得到 `-ENOMEM`（通道失败与信封内失败各 3 次）不写日志、交回 NTSTATUS；`-EACCES` 与 `-1` 仍各写一行。

## 丢失之后

- 判丢是终态：队列与设备判丢后不自动复位、不重建上下文，后续提交持续返回 `VK_ERROR_DEVICE_LOST`。
- 设备移除之后应用仍会销毁对象。解除 GPU 映射、销毁分配等释放类调用在已移除的设备上失败时，kmod Windows 后端按已完成处理并返回成功，PanVK 销毁路径上对返回值的断言因此不触发，规则见 [kmod Windows 后端 › 设备移除之后的释放](../../../umd-common/kmod-win/device-memory/design.md#设备移除之后的释放)。
- 销毁路径不再中止进程：tiler heap 销毁失败只记一条 debug 日志（`csf/panvk_vX_gpu_queue.c` 的 `cleanup_tiler`，WDDM 销毁钩子在 `csf/panvk_vX_gpu_queue_wddm.c`）；调试用的强制同步等待失败判丢队列，不触发断言（同文件的 `panvk_queue_submit_process_signals`）。
- 应用可恢复：销毁 `VkDevice` 后在同一物理设备上重建即可继续。开发板实测：TDR 窗口内 `vkCreateDevice` 返回 `VK_ERROR_DEVICE_LOST`，重建后计算三项测试全过。
- 不支持：设备内的自动复位与自动重建；绑定队列的状态检查；向应用通知丢失原因的查询接口。原因只在日志里：`vk_queue_set_lost` 的消息串与内核驱动的错误日志。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_vX_device.c` | 设备与队列的状态检查 `panvk_device_check_status`（上游结构，本项目改 Windows 分支） |
| `src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c` | 组状态检查、提交失败判丢、销毁路径不中止进程（本项目改） |
| `src/panfrost/vulkan/panvk_group_state.h` | 组状态查询结果的判定 `panvk_group_state_judge`（本项目新增，主机单测 `panvk_group_state`） |
| `src/panfrost/vulkan/csf/panvk_vX_bind_queue.c` | 绑定队列的状态检查（恒成功）；黑洞 BO 建立失败时绑定失败 |
| `src/panfrost/vulkan/panvk_device.h` | `panvk_kmod_error`、`panvk_kmod_errorf`（本项目新增） |
| `src/panfrost/vulkan/panvk_macros.h`、`panvk_mempool.c` | 内存池的设备丢失经 `errno` 带给调用方（上游的 `-ENOMEM` 通道，本项目加 `-ENODEV`） |
| `src/panfrost/lib/kmod/pan_kmod.h` | `pan_kmod_dev_query_removed`（本项目新增） |
| `src/panfrost/vulkan/vk_wddm_sync.c`、`src/panfrost/lib/kmod/pan_wddm_fence.c` | fence 饱和值判定（本项目新增） |
| `src/panfrost/lib/kmod/pan_wddm_kmod_submit.c` | 设备移除的 NTSTATUS 转换（本项目新增，见[任务提交](../../../umd-common/kmod-win/submission/README.md)） |

## 排障

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `vkCreateDevice` 返回 `VK_ERROR_DEVICE_LOST`（`-4`），日志有 `Escape(TILER_HEAP_DESTROY) failed: device removed (TDR)` | TDR 窗口内建设备 | 内核侧看 `rk3588gpu` 驱动日志的复位记录 | 等 TDR 结束后重试 |
| 提交后等待停止响应，之后返回 `VK_ERROR_DEVICE_LOST` | 组被内核判 TIMEDOUT 或 FATAL_FAULT | 运行一次读状态的操作触发检查；看内核驱动日志的复位记录 | 销毁 `VkDevice` 后重建；复位本身见 [dxgkrnl 的 TDR](../../../external/dxgkrnl/tdr.md) |

## 测试

1. 在 GPU 上制造一次挂起，让系统进入 TDR（例如运行一个无限循环的计算着色器）。

   结果：相关队列的提交返回 `VK_ERROR_DEVICE_LOST`；`vkWaitForFences`、`vkWaitSemaphores` 返回同一个结果；内核日志有 `device removed (TDR)`。

2. 在 TDR 窗口内调用 `vkCreateDevice`。

   结果：返回 `VK_ERROR_DEVICE_LOST`，日志有 `Escape(TILER_HEAP_DESTROY) failed: device removed (TDR)`。

3. 等 TDR 结束，销毁 `VkDevice` 并在同一物理设备上重建，再运行 `vkcompute`。

   结果：`RESULT pass=3`。

验证记录：

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-11 | 未记录 | TDR 窗口内 `vkCreateDevice` 返回 `VK_ERROR_DEVICE_LOST`；TDR 结束后重建 `VkDevice`，计算三项测试全过 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[同步对象](../../device-memory/sync/README.md)（`VK-DEV-SYNC`）、[TDR 复位与重启](../../../kmd/recovery/tdr/README.md)（`KMD-RCV-TDR`）
所属中模块依赖：[Vulkan 设备与内存](../../device-memory/README.md)（`VK-DEV`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[AI 推理验证](../../../compute/ai-inference/README.md)（`CMP-AI`）、[几何、细分与流输出](../../gs-tess-so/README.md)（`VK-GTS`）、[光栅化补齐](../../raster/README.md)（`VK-RAST`）、[Vulkan 窗口显示与应用验证](../../wsi/README.md)（`VK-WSI`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）、[桌面会话中的显示](../../wsi/session-display/README.md)（`VK-WSI-SESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

只有本文件。

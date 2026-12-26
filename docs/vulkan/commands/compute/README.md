---
id: VK-CMD-COMP
title: 计算
paths:
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c
  - mesa:src/panfrost/vulkan/panvk_dispatch_split.h
  - mesa:src/panfrost/vulkan/panvk_submit_batch.h
  - mesa:src/panfrost/vulkan/panvk_cmd_pool.c
  - mesa:src/panfrost/vulkan/panvk_cmd_pool.h
  - mesa:src/panfrost/vulkan/panvk_va_budget.h
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_meta.c
  - mesa:src/vulkan/runtime/vk_meta.c
  - mesa:src/panfrost/vulkan/csf/panvk_copy_mem_indirect.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_precomp.c
  - mesa:src/panfrost/libpan/libpan_copy.cl
  - mesa:src/panfrost/vulkan/panvk_host_copy.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue_wddm.c
  - mesa:src/panfrost/vulkan/csf/panvk_gpu_queue_wddm.h
  - mesa:src/panfrost/vulkan/vk_wddm_sync.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_submit.c
  - mesa/tests/vkcompute/vkcompute.c
---
# 计算

本模块写计算调度、缓冲填充与拷贝命令怎样落到 GPU 提交，以及计算派发的工作组共享内存与线程栈怎样分配。

## 职责

- 负责：录制计算调度。`vkCmdDispatch` 与 `vkCmdDispatchIndirect` 的实现在 `panvk_per_arch(CmdDispatchBase)`、`panvk_per_arch(CmdDispatchIndirect)`（`csf/panvk_vX_cmd_dispatch.c`），两者把派发录进计算子队列的命令流。间接派发先在 GPU 上读回组数，再按普通派发执行。
- 负责：录制填充、拷贝与清除。`vkCmdFillBuffer`、`vkCmdCopyBuffer2`、`vkCmdCopyBufferToImage2` 由 mesa 公共 meta 层实现：前两个按计算管线，第三个在目标是 AFBC 图像时按图形管线、其余按计算管线（见 [design.md](design.md) 的"缓冲到图像的拷贝"），入口是 `panvk_per_arch(CmdFillBuffer)`、`panvk_per_arch(CmdCopyBuffer2)`、`panvk_per_arch(CmdCopyBufferToImage2)`（`panvk_vX_cmd_meta.c`）[参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:294-302、:435-444]。
- 负责：间接内存拷贝（`VK_KHR_copy_memory_indirect` 的 `vkCmdCopyMemoryIndirectKHR`）。对每条命令从 GPU 内存里读 64 位大小、在计算子队列的命令流上算组数，再派发一次 libpan 的拷贝内核，组数在发作业前补写进内核的推常量；`vkCmdCopyMemoryToImageIndirectKHR` 留空，不报 `indirectMemoryToImageCopy`。组数、循环、阶段与缓存的取法见 [design.md](design.md) 的"间接内存拷贝"。
- 负责：整幅图像的主机拷贝在 CPU 上做，不经队列（`panvk_host_copy.c` 的 `panvk_CopyImageToMemory`、`panvk_CopyMemoryToImage`）。Windows 上解除映射改由 kmod 包装函数 `pan_kmod_bo_munmap` 完成（同文件的 `munmap_planes`）。
- 负责：计算派发用到的 WLS（工作组共享内存）与 TLS（线程栈）的分配。做法与原因见 [design.md](design.md)。
- 负责：把估计超过目标段长的计算派发拆成多片，并在段边界切段、每段单独一个提交包，使单个提交包的 GPU 时间短于系统的 2 秒超时。开关、日志行的字段与取值见 [reference.md](reference.md)；判据、缺省值的来历与设计选择见 [design.md](design.md) 的"长派发的分段提交"。
- 不负责：显存、GPU VA 堆与分配失败的诊断行，归[显存与地址映射](../../device-memory/memory/README.md)（`VK-DEV-MEM`）。
- 不负责：等待与信号的对象类型、超时与二值包装，归[同步对象](../../device-memory/sync/README.md)（`VK-DEV-SYNC`）。
- 不负责：提交失败之后设备是否判丢，归[设备丢失](../device-lost/README.md)（`VK-CMD-LOST`）。

## 一次提交在 Windows 上的形态

录好的命令流按子队列装进流数组提交（子队列号定义在 `csf/panvk_queue.h` 的 `panvk_subqueue_id`：0 = 顶点/曲面细分，1 = 片元，2 = 计算）。与 Linux 相比的差别：

| 项 | Windows 上的做法 |
|---|---|
| 提交包 | `pan_wddm_queue_stream` 数组（子队列号、流地址、字节数），没有 `latest_flush` 字段 |
| 等待与信号 | 不占流：提交前用一次 GPU 等待（`WaitForSynchronizationObjectFromGpu`）提交全部等待对象，提交后逐个 GPU 信号 |
| 流数上限 | 一次提交至多 8 条流，超过按顺序拆成多次 `D3DKMTSubmitCommand`；命令缓冲切过段时每段单独一个包，最后一段之后也换包 |
| 分页点 | 提交前在 GPU 侧等本批 BO 映射的分页点；没有待同步的映射时零内核调用 |
| 队列内部时间线 | 每队列一个 `vk_wddm_sync` monitored fence，代替 Linux 的内部 syncobj |

本表是与[图形](../graphics/README.md)共用的提交形态，中模块只指向这里。等待、提交与信号的调用顺序与内核驱动一侧做的事，见 [kmod Windows 后端 › 任务提交](../../../umd-common/kmod-win/submission/README.md)。同步对象的语义见 [同步对象](../../device-memory/sync/README.md)。utrace 的时间戳缓冲由提交收尾在 GPU 侧发点，取时间戳的回调在 CPU 侧等这个点。

## 队列建立

- 一个 GPU 队列对应一个 WDDM 调度组（上下文）。组参数含计算、片元与 tiler 核掩码（tiler 恒 1 个核），每子队列的环形缓冲 64 KiB（`csf/panvk_vX_gpu_queue_wddm.c` 的 `create_group`）。
- 应用要的全局优先级映射成 `PAN_KMOD_GROUP_ALLOW_PRIORITY_*` 单值位。当 HIGH 或 REALTIME 被内核驱动拒绝（`-EACCES`）时，降为 MEDIUM 重试一次，并写一条警告日志（同文件的 `get_group_priority` 与 `create_group`）。
- 建队列时逐子队列提交一条初始化命令流，并在 CPU 上等它完成，之后才建成（同文件的 `init_subqueue`）。

## 队列族与相关特性

| 项 | 现状 |
|---|---|
| GPU 队列族 | 图形 + 计算 + 传送，1 个队列，时间戳 64 位有效。几何与细分模拟使用的 poly heap 在设备上仅有一份，清零与分块只等本队列的计分板。当两个队列并发执行时，一个队列的分块会覆盖另一个队列仍在读取的块。因此仅报告 1 个队列。heap 的分块与等待规则见[几何着色器模拟的设计 › heap](../../gs-tess-so/geometry/design.md#heap) |
| 绑定队列族 | 稀疏绑定特性关闭，该族不上报 |
| 全局优先级 | 按内核驱动上报的掩码列出 LOW、MEDIUM、HIGH、REALTIME |
| `timelineSemaphore` | 支持 |
| `VK_EXT_conditional_rendering` | 支持（`PAN_ARCH >= 10` 报告；`conditionalRendering` 与 `inheritedConditionalRendering` 两项特性同条件报告。内部逻辑设备只启用 `conditionalRendering`，`inheritedConditionalRendering` 不启用：D3D12 的谓词只设在主命令缓冲上） |
| 稀疏绑定与稀疏驻留特性 | 不支持（Windows 上关闭） |
| `VK_KHR_external_memory_fd`、`VK_KHR_external_fence_fd`、`VK_KHR_external_semaphore_fd` | 不支持 |
| `VK_KHR_present_id2`、`VK_KHR_present_wait2` | 不支持 |
| `VK_EXT_external_memory_dma_buf`、`VK_EXT_physical_device_drm` | 不支持 |
| `VK_KHR_win32_surface`（实例级） | 支持 |

队列族的取值在 `panvk_physical_device.c`，特性的开关在 `panvk_vX_physical_device.c` 与 `panvk_instance.c`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c` | 派发命令的录制、WLS 选槽与拆片（本项目改：`cmd_dispatch_prepare_tls`、`cmd_dispatch_split`） |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c` | 命令池共用 TLS 的取用与 `emit_tls`；命令缓冲切段（本项目改：`get_shared_tls`、`cmd_split_cut`） |
| `src/panfrost/vulkan/panvk_dispatch_split.h` | 拆分的纯函数：六个开关、一轮并发、速率选择、计划、片与长方体（本项目新增） |
| `src/panfrost/vulkan/panvk_submit_batch.h` | 按段分包：给定每条流的"此后分包"标记、起点与每包上限，给出这一包的条数；按相邻命令缓冲结束时的累计段长之和判断要不要在它们之间分包（本项目新增） |
| `src/panfrost/vulkan/panvk_cmd_pool.c`、`panvk_cmd_pool.h` | 命令池上的共用 TLS 字段、重置与销毁时的释放（本项目改） |
| `src/panfrost/vulkan/panvk_va_budget.h` | WLS 复用环与分配失败诊断行的拼装（本项目新增） |
| `src/panfrost/vulkan/panvk_vX_cmd_meta.c`、`src/vulkan/runtime/vk_meta.c` | 填充、拷贝、清除、blit 的 meta 命令（上游）；间接内存拷贝在 `CmdCopyMemoryIndirectKHR`（本项目新增） |
| `src/panfrost/vulkan/csf/panvk_copy_mem_indirect.h` | 间接内存拷贝的组数计算，主机单测直接调它（本项目新增） |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_precomp.c`、`csf/panvk_precomp_num_wg.h` | 预编译内核的派发；动态组数时把 `JOB_SIZE_X`、`Y`、`Z` 补写进内核推常量里的组数（本项目改：`dispatch_precomp` 的动态组数一支；新增 `panvk_precomp_emit_dyn_num_workgroups`，主机单测直接调它） |
| `src/panfrost/libpan/libpan_copy.cl` | 间接内存拷贝内核：按命令里的源、目的与大小搬运（本项目新增） |
| `src/panfrost/vulkan/panvk_host_copy.c` | 主机拷贝；解除映射经 kmod 包装函数 `pan_kmod_bo_munmap`（本项目改一处） |
| `src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c` | 队列建立、调度组、提交与信号（本项目改） |
| `src/panfrost/vulkan/vk_wddm_sync.c` | WDDM 同步对象的时间线类型（本项目新增） |
| `src/panfrost/lib/kmod/pan_wddm_kmod_submit.c` | 内核驱动调用（见[任务提交](../../../umd-common/kmod-win/submission/README.md)） |
| `mesa/tests/vkcompute/vkcompute.c` | 开发板的三项计算测试 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[显存与地址映射](../../device-memory/memory/README.md)（`VK-DEV-MEM`）、[同步对象](../../device-memory/sync/README.md)（`VK-DEV-SYNC`）
所属中模块依赖：[Vulkan 设备与内存](../../device-memory/README.md)（`VK-DEV`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[AI 推理验证](../../../compute/ai-inference/README.md)（`CMP-AI`）、[几何、细分与流输出](../../gs-tess-so/README.md)（`VK-GTS`）、[光栅化补齐](../../raster/README.md)（`VK-RAST`）、[Vulkan 窗口显示与应用验证](../../wsi/README.md)（`VK-WSI`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）、[桌面会话中的显示](../../wsi/session-display/README.md)（`VK-WSI-SESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：WLS 与 TLS 的分配、复用环的安全条件、长派发的分段提交与判大拆派发、设计选择。
- [reference.md](reference.md)：长派发拆分的六个开关、日志行的字段与取值。
- [testing.md](testing.md)：主机单测、开发板测试与验证记录。
- [troubleshooting.md](troubleshooting.md)：结束命令缓冲时返回显存不足、计算慢的排查。

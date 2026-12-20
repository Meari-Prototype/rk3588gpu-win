---
id: VK-CMD
title: Vulkan 命令执行
paths: []
---
# Vulkan 命令执行

本模块管命令的录制与提交，下分[计算](compute/README.md)、[图形](graphics/README.md)、[设备丢失](device-lost/README.md)三个小模块。命令录制是上游 PanVK 的实现，主线上的录制路径本项目没有改；Windows 上改的是队列的建立与提交路径，以及计算派发的工作组共享内存与线程栈的分配。

## 三个小模块共用的两个事实

- 一次 `vkQueueSubmit` 在 Windows 上分三段：等待、提交、信号。提交前用一次 GPU 等待提交全部等待对象；录好的命令流按子队列装成至多 8 条流，经一次 `D3DKMTSubmitCommand` 提交；提交完成后逐个 GPU 信号。各段的字段与 Linux 的差别只在[计算 › 一次提交在 Windows 上的形态](compute/README.md#一次提交在%20Windows%20上的形态)写一次。
- 队列的建立与现状。一个 GPU 队列对应一个 WDDM 调度组（上下文），组参数含计算、片元与 tiler 核掩码。队列族的数量、时间戳位数、扩展的取舍只在[计算 › 队列建立](compute/README.md#队列建立)与[计算 › 队列族与相关特性](compute/README.md#队列族与相关特性)写一次。

两条规则贯穿三个小模块：

- 等待在信号之前发出时，系统接受这个等待，并把该上下文上的后续提交排在它之后。因此本模块没有提交线程。同步对象落在 dxgkrnl 的 monitored fence 上，对象的类型与语义见 [同步对象](../device-memory/sync/README.md)（`VK-DEV-SYNC`）。
- 队列判丢是终态：等待、提交、信号任一步失败即把队列标成设备丢失，后续提交持续返回 `VK_ERROR_DEVICE_LOST`。见[设备丢失](device-lost/README.md)（`VK-CMD-LOST`）。

内核驱动一侧的工作（组提交、门铃寄存器、fence 上报、设备移除转换）见 [kmod Windows 后端 › 任务提交](../../umd-common/kmod-win/submission/README.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 命令缓冲与命令池的分配 | 上游 PanVK；本项目只在命令池上加了一块共用的 TLS |
| 同步对象的类型与语义 | [Vulkan 设备与内存 › 同步对象](../device-memory/sync/README.md) |
| 呈现提交（含 blit 命令） | [窗口显示与应用验证](../wsi/README.md) |
| 显存、GPU VA 堆与分配失败的诊断行 | [Vulkan 设备与内存 › 显存与地址映射](../device-memory/memory/README.md) |

## 下级模块

<!-- docs-tree:begin -->
- [计算](compute/README.md)（`VK-CMD-COMP`）：计算调度、填充与拷贝。
- [图形](graphics/README.md)（`VK-CMD-GFX`）：图形管线的绘制。
- [设备丢失](device-lost/README.md)（`VK-CMD-LOST`）：GPU 复位后返回设备丢失错误。
- [条件渲染](conditional/README.md)（`VK-CMD-COND`）：VK_EXT_conditional_rendering：移植上游 PanVK 的条件渲染，D3D12 的预测也用它。
- [加速结构与光线查询](ray-query/README.md)（`VK-CMD-RAYQ`）：VK_KHR_acceleration_structure 与 VK_KHR_ray_query：在计算着色器里构建 BVH，着色器里软件遍历与求交，D3D12 光线追踪也用它。
- [SPIR-V 能力](spirv/README.md)（`VK-CMD-SPV`）：VK_KHR_workgroup_memory_explicit_layout 与 VK_KHR_shader_untyped_pointers：工作组内存按显式布局与别名排布、无类型指针；前端用上游的 SPIR-V 转换，驱动负责共享内存的布局与大小。
- [协作矩阵](cooperative-matrix/README.md)（`VK-CMD-CMAT`）：VK_KHR_cooperative_matrix：移植上游 PanVK 的 4×4 块降低；v10 没有 MMUL 指令，用子组洗牌加乘加模拟，缺省不报（RK_VK_CMAT=1 才报），v11 及以后用 MMUL、缺省报出。
<!-- docs-tree:end -->

# 命令缓冲接入的设计

本文件写命令缓冲接入的做法与原因：一个 D3D12 命令分配器怎样对应 PanVK 的命令池、命令缓冲怎样归属与复用、录制入口怎样把命令写进 PanVK 的命令缓冲。模块的范围与代码位置见 [README.md](README.md)，接口的声明与分节规则见 [内部接口的设计](../../backend/internal-api/design.md)。

## 概述

`panvk_d3d12.h`（子头 `panvk_d3d12_api_cmd.h`）的"命令"一节声明二十个入口（后端表的命令十九项，加上只由队列一节调用的查询池初始化 `panvk_d3d12_internal_cmd_init_query_pool`），实现在 `src/panfrost/vulkan/panvk_d3d12_cmd.c` 与 `src/panfrost/vulkan/panvk_d3d12_cmd_shader.c`。每个入口都经内部逻辑设备的分发表调用 PanVK 的对应入口（建池、复位池、销毁池、分配命令缓冲、开始录制、结束录制、屏障、缓冲拷贝、缓冲更新、缓冲填充、建查询池、销毁查询池、在主机上复位查询池的一段、查询池初始化、复位并写时间戳、开始与结束一次查询、复制查询结果、直接派发、间接派发），不调 PanVK 的内部函数，也不读写 PanVK 对象的字段；唯一例外是绑定计算着色器，它经设备的 `shader_ops`（见下面的"绑定计算着色器"）。命令缓冲的提交不在本模块：已结束录制的命令缓冲由调用方经队列一节交给 PanVK 队列。

## 命令池与命令缓冲的归属

- 一个 D3D12 命令分配器对应"命令"一节的一个命令池；命令缓冲属于池。D3D12 允许列表执行之后、GPU 完成之前立即复位，旧命令缓冲可能仍在执行，因此列表的复位与销毁都不交还命令缓冲。
- 池的复位与池的销毁是命令缓冲仅有的两个回收点。复位把池里的全部命令缓冲退回初始状态，CS 流块由 PanVK 命令池自带的内存池复用；销毁连带收回全部命令缓冲，调用方无需逐个交还。
- 复用句柄：取用入口的 `reuse` 参数非空时复用该句柄——先复位这一个命令缓冲再开始录制；为空时从池里分配一个新的。复用的记账（哪个句柄属于哪个池、它是否已结束录制或已随池复位）归调用方。
- 线程：同一个池的取用、结束与复位由调用方串行化（D3D12 的分配器与录制中的列表由应用外部同步）；不同的池之间没有共享状态，本节入口不加锁。

## 池的建立参数

- 命令池带 `VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT`。当复用句柄与池复位都要把单个命令缓冲退回初始状态时，没有这一位，复位单个命令缓冲不合 Vulkan 的用法。队列族取 PanVK 的 GPU 族；命令缓冲一律主级（`VK_COMMAND_BUFFER_LEVEL_PRIMARY`）。
- 开始录制的标志为 0：不设 `ONE_TIME_SUBMIT`，已关闭的 D3D12 列表可以多次执行；不设 `SIMULTANEOUS_USE`，D3D12 不允许同一张列表并发执行。

## 句柄与掩码的传递

- 池句柄是一个不透明对象（记录逻辑设备与 `VkCommandPool`），命令缓冲句柄就是 `VkCommandBuffer` 本身；两者都按 `void *` 传，调用方不读也不写字段。池句柄记下建池时用的逻辑设备，销毁池无需调用方再交一次设备。
- 屏障入口的四个掩码是 64 位值，取值等于 `VkPipelineStageFlagBits2` 与 `VkAccessFlagBits2` 的对应位。掩码按原样写进一条 `VkMemoryBarrier2`（作为 `VkDependencyInfo` 的唯一一条内存屏障）交给 `vkCmdPipelineBarrier2`，不经过换算。D3D12 前端的常量（`d3d12_cmd_rules.h` 的 `D3D12_CMD_STAGE_*` 与 `D3D12_CMD_ACCESS_*`）与 Vulkan 位的相等由编译期断言核对（`d3d12_cmd_panvk.c`）。
- 拷贝、更新与填充经 PanVK 对这三个命令的实现录制（vk_meta 的计算路径，录制期保存并恢复计算状态）：一次拷贝写成一组按对齐选块的计算派发，一次更新写成临时缓冲加一次拷贝，一次填充写成计算派发。因此目的与源缓冲须是绑定过内存的 `VkBuffer`（录制期读取缓冲的 GPU 地址），用途位包含传输用途（建缓冲的规则见[内存对象互通](../../memory/memory-interop/design.md)）。

## 时间戳与查询池

- D3D12 的查询堆按堆的类型经这一个建池入口建出三种 Vulkan 查询池：时间戳两类堆用 `VK_QUERY_TYPE_TIMESTAMP`，遮挡堆用 `VK_QUERY_TYPE_OCCLUSION`，两类管线统计堆用 `VK_QUERY_TYPE_PIPELINE_STATISTICS`（带统计位）。查询池包一层小对象（记下逻辑设备与查询类型），句柄按 `void *` 传，销毁无需调用方再交一次设备。各堆类型的建立规则见[查询解析的设计](../../queries-indirect/query-resolve/design.md)。
- 建查询池时不复位，查询池记下查询个数、查询类型与统计位。前端仅把两类管线统计堆的统计池交给初始化入口，时间戳池与遮挡池不交：时间戳池只复制 `EndQuery` 刚写过的下标，遮挡查询经命令池的遮挡查询池录制。统计池第一次被提交引用时，队列一节在那一批最前面调 `panvk_d3d12_internal_cmd_init_query_pool`。该入口仍按池的类型处理三种池：`vkCmdResetQueryPool(0, count)` 之后按池的类型逐下标写一次（时间戳池 `vkCmdWriteTimestamp2`，阶段取 TOP_OF_PIPE；遮挡与统计池空开空关一次）。阶段取 TOP_OF_PIPE 是照 vkd3d-proton 的 `d3d12_command_queue_init_query_heap`（参考的 NONE 在 PanVK 上断言失败）。规则见[时间戳查询](../timestamp-queries/design.md)的"查询池的初始化"与[内部接口的参考](../../backend/internal-api/reference.md)。
- 写时间戳的入口先复位这一个查询（`vkCmdResetQueryPool`，一个）再写（`vkCmdWriteTimestamp2`），阶段固定 ALL_COMMANDS：D3D12 的时间戳没有单独的复位命令，写在流里的时间戳要盖在之前的命令之后，照 vkd3d-proton 对 EndQuery（TIMESTAMP）的做法。
- 开始与结束查询的入口按原样录 `CmdBeginQuery` 与 `CmdEndQuery`；开始的复位参数为真时先复位这一个槽（统计查询在通道外开始）。主机的整池复位供命令池的遮挡查询池使用，要求逻辑设备启用 `hostQueryReset`。规则见[遮挡查询的设计](../../queries-indirect/occlusion/design.md)与[管线统计的设计](../../queries-indirect/pipeline-stats/design.md)。
- 复制结果按调用方给的步长、`VK_QUERY_RESULT_64_BIT` 与 `VK_QUERY_RESULT_WAIT_BIT` 交（`vkCmdCopyQueryPoolResults`；时间戳与遮挡的调用方传步长 8，统计按统计位的个数）：D3D12 的解析按 8 字节对齐的目的偏移取整项结果，照 vkd3d-proton 按等待录制。带等待复制要求每个下标都已初始化（VUID-vkCmdCopyQueryPoolResults-None-09402）：统计池由上面的整池初始化保证，时间戳池只复制同一次 `EndQuery` 刚写过的下标。越界（first 加 count 越过池、目的偏移加长度越过缓冲）由调用方按 64 位核算之后才调用。

## 绑定计算着色器

- 绑定经设备的 `shader_ops`（PanVK 的 `cmd_bind_shaders`）把着色器记进命令缓冲的计算状态，随后的直接派发与间接派发用它执行；这条路与 Vulkan 公共运行时 `vkCmdBindShadersEXT` 的公共实现最后调的那一段相同。本驱动不报 `VK_EXT_shader_object`，分发表里没有这个命令，因此直接调 `shader_ops`。
- 这个入口单独编成一份静态库（`d3d12_panvk_dev_shader`，`-DPAN_ARCH=10`）：把着色器交给 `shader_ops` 要取 `struct panvk_shader` 的 `vk` 成员，而 `panvk_shader.h` 不定义 `PAN_ARCH` 就报错。与着色器一节的编译入口同一份库、同一个理由（取 10 不影响读到的字段，见 `d3d12/meson.build` 的注释）。"命令"一节其余入口只用分发表，留在不定义 `PAN_ARCH` 的那份库里。
- 着色器对象来自"着色器"一节的编译入口，归它的调用方所有；绑定只记下指针，不增减引用。派发之后要不要重绑（换管线状态、内部计算着色器插队）归派发模块（`D12-CMD-DISP`）。

## 派发

- 直接派发（`vkCmdDispatch`）与间接派发（`vkCmdDispatchIndirect`）按原样转交分发表。分发表里的 `CmdDispatch` 由 Vulkan 公共运行的实现转 `CmdDispatchBase`（PanVK 按 v10 实现），`CmdDispatchIndirect` 是 PanVK 自己的入口；内部逻辑设备的分发表里两者都非空。
- 取值约束按 Vulkan 的前置条件写：直接派发的三维组数非 0（D3D12 一侧对 0 维按规则跳过，不调用本节）；间接派发的参数偏移按 4 字节对齐，参数缓冲须是绑定过内存的 `VkBuffer`（录制期读它的 GPU 地址）。

## 取值约束与拒绝

- 参数不合法（设备、池或命令缓冲为空，句柄或取值不合下面的约束）时返回 `VK_ERROR_INITIALIZATION_FAILED`，并写一行原因（对象、字段与取值）；同一原因仅写第一次，之后只计数，与内部接口的日志分工一致（见[内部接口的设计](../../backend/internal-api/design.md)的"日志的分工"）。
- 取值约束按 Vulkan 自身对这几个命令的前置条件写：更新的数据大小非 0、不大于 65536、按 4 字节对齐，偏移按 4 字节对齐；填充的大小非 0 且按 4 字节对齐，偏移按 4 字节对齐；拷贝的大小非 0（D3D12 一侧对长度为 0 的拷贝按规则跳过，不调用本节）；查询池的查询个数非 0、统计位与查询类型相符；结果复制的条数非 0、目的偏移按 8 字节对齐、步长是 8 的倍数且不小于该池一项结果的字节数。
- 偏移加大小越过缓冲不在这里核对：D3D12 前端按 64 位核算越界与溢出之后才调用（[缓冲拷贝与立即写入](../buffer-copy/README.md)的规则），不传越界参数是调用方的约束。

## 与队列一节的分工

- 本节不提交命令缓冲，也不建队列。提交归队列一节（`panvk_d3d12_queue.c`）：一次提交收一批已结束录制的 `VkCommandBuffer`，一次交给 PanVK 队列，完成时间线与等待也在那一节。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 一个 D3D12 分配器对应一个 `VkCommandPool`，命令缓冲属于池 | 列表执行之后可以立即复位，旧命令缓冲可能仍在执行；池复位是命令缓冲的整体回收点 | 每张列表自建一个池 | `[推断]` |
| 池带 `RESET_COMMAND_BUFFER_BIT`，复用句柄先复位再录制 | 复用与池复位都要把单个命令缓冲退回初始状态；无此标志时复位单个命令缓冲不合用法 | 不带标志，复用时另建新命令缓冲 | `[推断]` |
| 命令缓冲句柄直接用 `VkCommandBuffer`，池句柄包一层小对象 | 命令缓冲在 PanVK 与队列一节都以 `VkCommandBuffer` 流转，包一层要多一次换算；池的销毁要经设备分发表，句柄记下设备，销毁无需调用方再交一次 | 两类句柄都包结构 | `[推断]` |
| 拷贝、更新与填充经 PanVK 现有的 vk_meta 路径录制 | PanVK 对这三个命令的实现就是 vk_meta 的计算路径；另写命令流要进 `libpanvk` 的源文件 | 前端绕过本节直调 vk_meta | `[推断]` |
| 取值约束按 Vulkan 的前置条件写，不核对越界 | 分发表入口对取值有断言，先拒可以把原因写给调用方而不是触发断言；越界只有调用方知道缓冲大小，核对归 D3D12 前端 | 不做任何取值检查 | `[推断]` |
| 写时间戳先复位这一个查询再写，阶段固定 ALL_COMMANDS | D3D12 的时间戳没有单独的复位；ALL_COMMANDS 使时间戳盖在之前已录的全部命令之后 | 只写不复位（结果可能是上一次的旧值） | `[参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:17527]`、`[推断]` |
| 绑定计算着色器经 `shader_ops`，单独编一份 `-DPAN_ARCH=10` 的静态库 | 与 Vulkan 公共运行的绑定路径同段；取 `struct panvk_shader` 的 `vk` 成员要 `panvk_shader.h`，它要求定义 `PAN_ARCH` | 经分发表的 `CmdBindShadersEXT`（本驱动不报 `VK_EXT_shader_object`，表里没有这个命令）；在分发表一侧新加绑定命令（要改 `libpanvk`） | `[推断]` |
| 查询池包一层小对象，与命令池一致 | 销毁查询池要经设备分发表，句柄记下设备，销毁无需调用方再交一次设备 | 查询池句柄直接用 `VkQueryPool` | `[推断]` |

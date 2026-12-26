# 命令缓冲接入的参考

上级：[命令缓冲接入](README.md)。归属模型与取值约束见 [design.md](design.md)；PanVK 一侧二十个入口的声明与调用规则见[内部接口的参考](../../backend/internal-api/reference.md)。

## PanVK 一侧的二十个入口

十九个实现都在 mesa 的 `src/panfrost/vulkan/panvk_d3d12_cmd.c`，绑定计算着色器在 `src/panfrost/vulkan/panvk_d3d12_cmd_shader.c`；声明在 `src/panfrost/vulkan/panvk_d3d12.h`（子头 `panvk_d3d12_api_cmd.h`）的"命令"一节。这些入口都经内部逻辑设备的分发表调用 PanVK 自己的入口（建池、复位池、销毁池、分配与开始录制命令缓冲、结束录制、屏障、缓冲拷贝、缓冲更新、缓冲填充、建查询池、销毁查询池、在主机上复位查询池的一段、查询池初始化、复位并写时间戳、开始与结束一次查询、复制查询结果、直接派发、间接派发），不调 PanVK 的内部函数；绑定计算着色器经设备的 `shader_ops`（[design.md](design.md) 的"绑定计算着色器"）。

| 入口 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `panvk_d3d12_internal_cmd_pool_create` | 内部逻辑设备、输出池指针 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；其余失败回它的 `VkResult` | 建 `VkCommandPool`（带 `RESET_COMMAND_BUFFER_BIT`，GPU 队列族）与池对象；宿主内存不足时拆掉建出的池再回 `VK_ERROR_OUT_OF_HOST_MEMORY` |
| `panvk_d3d12_internal_cmd_pool_reset` | 内部逻辑设备、池 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；复位失败回它的 `VkResult` | `vkResetCommandPool` 的 flags 为 0，CS 流块由池自带的内存池复用 |
| `panvk_d3d12_internal_cmd_pool_destroy` | 内部逻辑设备、池 | 无 | 池为空时什么也不做；销毁用池对象记下的逻辑设备，连带收回池里的全部命令缓冲 |
| `panvk_d3d12_internal_cmdbuf_acquire` | 内部逻辑设备、池、复用句柄、输出命令缓冲指针 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；其余失败回它的 `VkResult` | `reuse` 非空时先 `vkResetCommandBuffer` 再开始录制并交回同一句柄；为空时从池里分配一张主级命令缓冲；开始标志为 0；新取的命令缓冲在开始失败时交回池 |
| `panvk_d3d12_internal_cmdbuf_end` | 内部逻辑设备、命令缓冲 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；结束失败回它的 `VkResult` | `vkEndCommandBuffer` |
| `panvk_d3d12_internal_cmd_barrier` | 内部逻辑设备、命令缓冲、源阶段、源访问、目的阶段、目的访问（各 64 位） | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 一条 `VkMemoryBarrier2`（`VkDependencyInfo` 的唯一一条内存屏障），掩码按原样交，不换算 |
| `panvk_d3d12_internal_cmd_copy_buffer` | 内部逻辑设备、命令缓冲、目的缓冲、目的偏移、源缓冲、源偏移、长度 | 成功 `VK_SUCCESS`；参数为空或长度 0 `VK_ERROR_INITIALIZATION_FAILED` | `vkCmdCopyBuffer2` 一次一段；经 PanVK 的 vk_meta 计算路径录制，录制期保存并恢复计算状态 |
| `panvk_d3d12_internal_cmd_update_buffer` | 内部逻辑设备、命令缓冲、缓冲、偏移、大小、CPU 数据 | 成功 `VK_SUCCESS`；参数为空、大小为 0 或大于 65536、偏移或大小不按 4 字节对齐 `VK_ERROR_INITIALIZATION_FAILED` | `vkCmdUpdateBuffer`；数据在返回之后即可释放 |
| `panvk_d3d12_internal_cmd_fill_buffer` | 内部逻辑设备、命令缓冲、缓冲、偏移、大小、四字节图案 | 成功 `VK_SUCCESS`；参数为空、大小为 0 或不按 4 字节对齐、偏移不按 4 字节对齐 `VK_ERROR_INITIALIZATION_FAILED` | `vkCmdFillBuffer` |

- 参数不合法的拒绝各写一行原因（对象、字段与取值），同一原因只写第一次，之后只计数。
- 偏移加长度越过缓冲不在这二十个入口核对：D3D12 前端按 64 位核算之后才调用。
- 池与命令缓冲的句柄按不透明指针传：命令缓冲就是 `VkCommandBuffer` 本身，池是一个记下逻辑设备的小对象。

## 设备后端表的命令十九项

表在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_backend.h` 的 `struct d3d12_cmd_backend`（命令池、命令缓冲与各项录制；查询池三项与"命令"一节的总说明在主表 `d3d12_device_backend.h`），实现是 `src/panfrost/d3d12/d3d12_cmd_panvk.c` 的十九个函数，原型与表项在 `src/panfrost/d3d12/d3d12_device_panvk.c`。前端（命令池、命令列表与查询、派发各命令的模块）经这张表调用，不直接引用 PanVK 的头。

| 表项 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `cmd_pool_create` | 设备、输出池指针 | 成功 `S_OK`；设备或内部逻辑设备为空 `E_FAIL`；其余按折算规则返回 | 调 `panvk_d3d12_internal_cmd_pool_create` |
| `cmd_pool_reset` | 设备、池 | 同上 | 调 `panvk_d3d12_internal_cmd_pool_reset` |
| `cmd_pool_destroy` | 设备、池 | 无 | 设备或内部逻辑设备为空时什么也不做；其余调 `panvk_d3d12_internal_cmd_pool_destroy` |
| `cmdbuf_acquire` | 设备、池、复用句柄、输出命令缓冲指针 | 同 `cmd_pool_create` | 调 `panvk_d3d12_internal_cmdbuf_acquire`；复用句柄原样交回 |
| `cmdbuf_end` | 设备、命令缓冲 | 同上 | 调 `panvk_d3d12_internal_cmdbuf_end` |
| `cmd_barrier` | 设备、命令缓冲、四个 64 位掩码 | 同上 | 调 `panvk_d3d12_internal_cmd_barrier`，掩码按原样转交 |
| `cmd_copy_buffer` | 设备、命令缓冲、目的缓冲、目的偏移、源缓冲、源偏移、长度 | 同上 | 缓冲句柄按不透明指针转成 `VkBuffer`；调 `panvk_d3d12_internal_cmd_copy_buffer` |
| `cmd_update_buffer` | 设备、命令缓冲、缓冲、偏移、大小、CPU 数据 | 同上 | 调 `panvk_d3d12_internal_cmd_update_buffer` |
| `cmd_fill_buffer` | 设备、命令缓冲、缓冲、偏移、大小、四字节图案 | 同上 | 调 `panvk_d3d12_internal_cmd_fill_buffer` |
| `query_pool_create` | 设备、查询类型、查询个数、统计位、输出池指针 | 同 `cmd_pool_create` | 调 `panvk_d3d12_internal_query_pool_create`；查询堆对象（`D12-QRY`）经它建 PanVK 查询池 |
| `query_pool_destroy` | 设备、查询池 | 无 | 设备或内部逻辑设备为空时什么也不做；其余调 `panvk_d3d12_internal_query_pool_destroy` |
| `query_pool_reset` | 设备、查询池、首下标、个数 | 同 `cmd_pool_create` | 调 `panvk_d3d12_internal_query_pool_reset`；命令池的遮挡查询池在主机上整池复位 |
| `cmd_write_timestamp` | 设备、命令缓冲、查询池、查询下标 | 同 `cmd_pool_create` | 调 `panvk_d3d12_internal_cmd_write_timestamp` |
| `cmd_begin_query` | 设备、命令缓冲、查询池、查询下标、精确位、复位位 | 同上 | 调 `panvk_d3d12_internal_cmd_begin_query` |
| `cmd_end_query` | 设备、命令缓冲、查询池、查询下标 | 同上 | 调 `panvk_d3d12_internal_cmd_end_query` |
| `cmd_copy_query_results` | 设备、命令缓冲、查询池、首查询、条数、目的缓冲、目的偏移、步长 | 同上 | 缓冲句柄按不透明指针转成 `VkBuffer`；调 `panvk_d3d12_internal_cmd_copy_query_results` |
| `cmd_bind_compute_shader` | 设备、命令缓冲、着色器 | 同上 | 调 `panvk_d3d12_internal_cmd_bind_compute_shader`；着色器句柄按不透明指针转回 `struct panvk_shader *` |
| `cmd_dispatch` | 设备、命令缓冲、三维组数 | 同上 | 调 `panvk_d3d12_internal_cmd_dispatch` |
| `cmd_dispatch_indirect` | 设备、命令缓冲、参数缓冲、偏移 | 同上 | 调 `panvk_d3d12_internal_cmd_dispatch_indirect` |

- 折算规则：`VK_ERROR_OUT_OF_HOST_MEMORY` 与 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 折算成 `E_OUTOFMEMORY`，其余失败折算成 `E_FAIL`。失败原因由 PanVK 一侧写出。
- 十九项在建设备之后、拆内部逻辑设备之前调用；拆池、取用与结束必须早于拆内部逻辑设备。
- 同一个池的取用、结束与复位由前端串行化（D3D12 的分配器与录制中的列表由应用外部同步）；十九项不加锁。

## 常量

阶段与访问常量在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_rules.h`（定义不引 Vulkan 头），取值与 Vulkan 的对应位逐个相等，相等由 `d3d12_cmd_panvk.c` 的编译期断言核对（`_Static_assert`，Vulkan 一侧改位时编译失败）。掩码按原样交给屏障入口，不经过换算。

| 名称 | 个数 | 取值 |
|---|---|---|
| `D3D12_CMD_STAGE_*` | 25 | `NONE` 0；`TOP_OF_PIPE`～`ALL_COMMANDS` 0x1～0x10000；`COPY`～`PRE_RASTERIZATION_SHADERS` 0x100000000～0x4000000000，与 `VkPipelineStageFlagBits2` 同名同值 |
| `D3D12_CMD_ACCESS_*` | 21 | `NONE` 0；`INDIRECT_COMMAND_READ`～`MEMORY_WRITE` 0x1～0x10000；`SHADER_SAMPLED_READ`～`SHADER_STORAGE_WRITE` 0x100000000～0x400000000，与 `VkAccessFlagBits2` 同名同值 |

视频、光线追踪等本驱动用不到的位没有定义。

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 后端表入口发现设备或内部逻辑设备不在 | `<入口名>: cannot use the internal PanVK device: dev is <指针>, logical device is <指针>, return E_FAIL (0x80004005)`；同一入口只写第一次，之后只计数 |
| 后端建池失败 | `pfnCreateCommandPool: cannot create the PanVK command pool (VkResult <值>, HRESULT 0x<值>)` |
| 后端复位池失败 | `pfnResetCommandPool: cannot reset the PanVK command pool <地址> (VkResult <值>, HRESULT 0x<值>)` |
| 后端取用失败 | `pfnResetCommandList: cannot acquire a command buffer from the PanVK command pool <地址> (VkResult <值>, HRESULT 0x<值>)` |
| 后端结束失败 | `pfnCloseCommandList: cannot end the command buffer <地址> (VkResult <值>, HRESULT 0x<值>)` |
| PanVK 一侧参数不合法 | `panvk_d3d12: <对象> <动作> rejected: <各字段取值>`；同一原因只写第一次 |
| PanVK 一侧 Vulkan 调用失败 | `panvk_d3d12: <对象>: <动作> failed (VkResult <值>)`；同一原因只写第一次 |

## PanVK 一侧的第二组十一项

| 入口 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `panvk_d3d12_internal_query_pool_create` | 内部逻辑设备、查询类型、查询个数、统计位、输出池指针 | 成功 `VK_SUCCESS`；参数为空或个数 0 `VK_ERROR_INITIALIZATION_FAILED`；其余失败回它的 `VkResult` | 按查询类型建三种 `VkQueryPool`（时间戳、遮挡、管线统计；规则见[内部接口的参考](../../backend/internal-api/reference.md)）与池对象；宿主内存不足时拆掉建出的池再回 `VK_ERROR_OUT_OF_HOST_MEMORY` |
| `panvk_d3d12_internal_query_pool_destroy` | 内部逻辑设备、查询池 | 无 | 池为空时什么也不做；销毁用池对象记下的逻辑设备 |
| `panvk_d3d12_internal_query_pool_reset` | 内部逻辑设备、查询池、首下标、个数 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 主机一侧的 `vkResetQueryPool`；要求逻辑设备启用 `hostQueryReset` |
| `panvk_d3d12_internal_cmd_init_query_pool` | 内部逻辑设备、命令缓冲、查询池 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | `vkCmdResetQueryPool(0, count)`，再按池的类型逐下标写一次（时间戳写时间戳，遮挡与统计空开空关）；不是后端表项，只由队列一节的提交入口在一批最前面调用 |
| `panvk_d3d12_internal_cmd_write_timestamp` | 内部逻辑设备、命令缓冲、查询池、查询下标 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 先 `vkCmdResetQueryPool` 复位这一个查询（一个），再 `vkCmdWriteTimestamp2`，阶段固定 ALL_COMMANDS |
| `panvk_d3d12_internal_cmd_begin_query` | 内部逻辑设备、命令缓冲、查询池、查询下标、精确位、复位位 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | `vkCmdBeginQuery`；精确位置 `VK_QUERY_CONTROL_PRECISE_BIT`，复位位为真时先复位这一个槽 |
| `panvk_d3d12_internal_cmd_end_query` | 内部逻辑设备、命令缓冲、查询池、查询下标 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | `vkCmdEndQuery` |
| `panvk_d3d12_internal_cmd_copy_query_results` | 内部逻辑设备、命令缓冲、查询池、首查询、条数、目的缓冲、目的偏移、步长 | 成功 `VK_SUCCESS`；参数为空、条数 0、偏移不按 8 字节对齐或步长不合约束 `VK_ERROR_INITIALIZATION_FAILED` | `vkCmdCopyQueryPoolResults`，步长按调用方给的、`VK_QUERY_RESULT_64_BIT` 与 `VK_QUERY_RESULT_WAIT_BIT`；越界由调用方按 64 位核算 |
| `panvk_d3d12_internal_cmd_bind_compute_shader` | 内部逻辑设备、命令缓冲、着色器 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 经设备的 `shader_ops` 把着色器记进命令缓冲的计算状态（实现在 `panvk_d3d12_cmd_shader.c`）；着色器归编译入口的调用方，只记下指针 |
| `panvk_d3d12_internal_cmd_dispatch` | 内部逻辑设备、命令缓冲、三维组数 | 成功 `VK_SUCCESS`；对象为空或某一维为 0 `VK_ERROR_INITIALIZATION_FAILED` | `vkCmdDispatch`（分发表的入口由 Vulkan 公共运行转 `CmdDispatchBase`）；0 维由 D3D12 一侧跳过，不调用本节 |
| `panvk_d3d12_internal_cmd_dispatch_indirect` | 内部逻辑设备、命令缓冲、参数缓冲、偏移 | 成功 `VK_SUCCESS`；参数为空或偏移不按 4 字节对齐 `VK_ERROR_INITIALIZATION_FAILED` | `vkCmdDispatchIndirect`；参数缓冲须是绑定过内存的 `VkBuffer`（录制期读它的 GPU 地址） |

- 后端表入口的日志按将要调它的 DDI 入口命名：建池归命令池的建立（`D12-CMD-ALLOC`），取用归命令列表的复位、结束归命令列表的关闭（`D12-CMD-LIST`）；这些入口在那些模块实现时接上。
- 屏障、拷贝、更新与填充成功时不写行：它们在一张列表里一录多次，逐条写行会把日志占满。

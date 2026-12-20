# CSF 条件与循环辅助的参考

上级：[CSF 条件与循环辅助](README.md)。判定与理由见 [design.md](design.md)。

## 包装的接口

`csf/panvk_cond_render.h` 只依赖命令流构造器，单测自己建一个构造器就能调：

| 接口 | 原型 | 说明 |
|---|---|---|
| 状态的开始 | `struct panvk_cond_render_ctx *panvk_cond_render_begin(struct cs_builder *b, const struct panvk_cond_render_state *state, struct panvk_cond_render_ctx *ctx, struct cs_index pred_val, struct cs_index pred_addr, struct cs_index inherit_flag, unsigned inherit_offset)` | 谓词开或继承时录载入与条件块，`ctx->active` 置真；都不开时什么也不录 |
| 状态的结束 | `void panvk_cond_render_end(struct cs_builder *b, struct panvk_cond_render_ctx *ctx)` | `active` 为真时闭合条件块 |
| 包装宏 | `panvk_cond_render_wrap(b, state, pred_val, pred_addr, inherit_flag, inherit_offset)` | 用 `for` 把被包住的语句夹在开始与结束之间 |
| 命令缓冲上的包装 | `panvk_cond_render(cmdbuf, b)`、`panvk_cond_render_regs(cmdbuf, b, val_sr, addr_sr)` | 取命令缓冲的状态与子队列上下文寄存器；后一个指定两个暂存寄存器 |
| 预编译内核的标志 | `bool panvk_cond_render_cover_precomp_begin(struct panvk_cmd_buffer *)`、`void panvk_cond_render_cover_precomp_end(struct panvk_cmd_buffer *, bool prev)` | 保存并置上、恢复"包住预编译内核"的标志 |
| 状态结构 | `struct panvk_cond_render_state` | `enabled`（自己设的谓词）、`inherited`（继承）、`addr`（谓词缓冲的 GPU 地址）、`exec_cond`（执行条件） |

命令缓冲的状态里另有 `cond_render_cover_meta` 与 `cond_render_cover_precomp` 两位，子队列上下文末尾是 `cond_render_flag`。

## 入口与只读查询

| 入口 | 原型 | 说明 |
|---|---|---|
| `CmdBeginConditionalRenderingEXT` | `void VKAPI_CALL panvk_per_arch(CmdBeginConditionalRenderingEXT)(VkCommandBuffer, const VkConditionalRenderingBeginInfoEXT *)` | 只改状态：地址、开、执行条件按反转位取 `EQUAL` 或 `NEQUAL`；不录指令 |
| `CmdEndConditionalRenderingEXT` | `void VKAPI_CALL panvk_per_arch(CmdEndConditionalRenderingEXT)(VkCommandBuffer)` | 只清 `enabled` |
| D3D12 的设与清 | `VkResult panvk_d3d12_internal_cmd_set_predicate(struct panvk_device *device, void *cmdbuf, VkBuffer buffer, uint64_t offset, bool cover_meta)` | 空缓冲清状态；非空要求启用了 `conditionalRendering`、偏移按 4 字节对齐、地址非 0；设执行条件 `NEQUAL` |
| D3D12 的读回（只供单测） | `bool panvk_d3d12_internal_cmd_predicate_for_test(VkCommandBuffer cmdbuf, bool *out_enabled, uint64_t *out_addr, bool *out_cover_meta)` | 交出是否开着（含继承）、地址与 `cover_meta` |
| 预编译内核的唯一出口 | `panvk_per_arch(dispatch_precomp)`（`csf/panvk_vX_cmd_precomp.c`） | 标志与条件渲染都开时包自己的 `RUN_COMPUTE` |

本仓库的 Vulkan 头与运行时只有原版 `VkConditionalRenderingBeginInfoEXT`（缓冲加偏移），没有 `vkCmdBeginConditionalRendering2EXT` 与转接，因此入口用原版结构。

## 日志行

条件渲染的开始与结束不写日志。设谓词一侧按原因键写一次全文（对象、字段与取值），之后只计数：

| 日志行（原文） | 含义 |
|---|---|
| `panvk_d3d12: set predicate rejected: logical device is <NULL\|valid>, command buffer is <NULL\|valid>, buffer is <NULL\|valid>, offset 0x<16 位>, cover_meta <0\|1>; the call needs a non-null logical device and a recording command buffer` | 设备或命令缓冲为空 |
| `panvk_d3d12: command buffer predicate state rejected: gpu_id 0x<号> is arch <号>; this file reads the v10 command buffer` | 运行中的设备不是 v10 |
| `panvk_d3d12: set predicate rejected: the internal logical device did not enable conditionalRendering (the physical device <does\|does not> report VK_EXT_conditional_rendering, the device extension is <enabled\|not enabled>, the feature is <enabled\|not enabled>); buffer is valid, offset 0x<16 位>, cover_meta <0\|1>` | 内部设备没有启用特性 |
| `panvk_d3d12: set predicate rejected: offset 0x<16 位> is not 4-byte aligned (the GPU loads a 32-bit predicate); buffer is valid, cover_meta <0\|1>` | 偏移不对齐 |
| `panvk_d3d12: set predicate rejected: the predicate buffer has no GPU address (offset 0x<16 位> of buffer <地址>, cover_meta <0\|1>); the GPU would load from address 0` | 缓冲没有 GPU 地址 |
| `panvk_d3d12: predicate readback rejected: command buffer is <NULL\|valid>, out_enabled is <NULL\|valid>, out_addr is <NULL\|valid>, out_cover_meta is <NULL\|valid>` | 读回参数为空 |
| `panvk: attachment loadOp <取值> is CLEAR while the predicate covers meta: the clear is executed as recorded and the skipped draws still load the destination; the graphics meta paths open the render pass with DONT_CARE` | meta 覆盖时遇到 `LOAD_OP_CLEAR` |

D3D12 前端一侧的日志（`pfnSetPredication`、区间的开始与结束）见[预测的参考](../predication/reference.md)。

## 扩展与特性

物理设备的报告（`panvk_vX_physical_device.c`）：

| 项 | 取值 | 含义 |
|---|---|---|
| `VK_EXT_conditional_rendering` | `PAN_ARCH >= 10` | 条件渲染的扩展 |
| `conditionalRendering` | `PAN_ARCH >= 10` | 设与清条件渲染状态 |
| `inheritedConditionalRendering` | `PAN_ARCH >= 10` | 次级命令缓冲继承调用方的谓词 |

内部逻辑设备启用 `VK_EXT_conditional_rendering` 与 `conditionalRendering`，不启用 `inheritedConditionalRendering`（D3D12 的谓词只在主命令缓冲上设）。扩展只在物理设备报告时启用，未报告时特性收成假、结构不挂进链，原因由建设备的入口写出。物理设备的报告与内部设备的启用表的对应见[设备模式的设计](../../backend/device-mode/design.md)的"启用特性"一节与"逻辑设备"一节。

## 阶段映射

`VK_PIPELINE_STAGE_2_CONDITIONAL_RENDERING_BIT_EXT` 在三条子队列的阶段里：顶点分块子队列（`panvk_vertex_tiler_stages`，`panvk_cmd_gs_params.h`）、片元子队列与计算子队列（`panvk_get_subqueue_stages`，`csf/panvk_cmd_buffer.h`）。谓词缓冲的读取与作业在同一子队列上执行。

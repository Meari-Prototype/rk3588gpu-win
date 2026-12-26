# 纹理屏障的参考

上级：[纹理屏障](README.md)。判定与理由见 [design.md](design.md)；入口、四类屏障项的判定与合成见[缓冲与全局屏障的参考](../../commands/buffer-barriers/reference.md)。

## 命令列表表的一项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_barrier.c`，判定与换算的纯函数在同目录 `d3d12_barrier_rules.h`（header-only，声明在 `d3d12_cmd_barrier.h`）；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 17。入口没有返回值：参数不合法写一行原因、跳过该项（`pBarriers` 为空时跳过整次调用），录制中后端失败进入出错态并经 `pfnSetCommandListErrorCb` 报告一次。

| 表项 | 入参 | 纹理相关的处理 |
|---|---|---|
| `pfnResourceBarrier`（_0022，下标 17） | 列表、`Count`、`D3D12DDIARG_RESOURCE_BARRIER_0022` 数组 | 转换的资源是纹理时按 `Subresource` 判定（全部子资源或小于子资源个数），其余三类屏障不看资源类型；全部完整屏障项合成一条全局屏障交后端表的 `cmd_barrier` |

## 纯函数与常量

声明在 `d3d12_barrier_rules.h`（static inline），实现与单测共用；阶段与访问掩码取 `d3d12_cmd_rules.h` 的 `D3D12_CMD_STAGE_*` 与 `D3D12_CMD_ACCESS_*`。

| 入口或常量 | 返回值或取值 | 说明 |
|---|---|---|
| `d3d12_barrier_subresource_plan(subresource, subresource_count, err)` | 1 收下 / 0 拒绝 | 纹理的转换屏障的子资源判定；拒绝时 `err` 带字段 `Subresource`、原取值、原因串与 `E_INVALIDARG` |
| `D3D12_BARRIER_ALL_SUBRESOURCES` | `0xFFFFFFFF` | 全部子资源的标记。DDI 头的同名常量在 `_D3D12DDI_CONSTANTS` 守卫之内，本前端为免重复符号整体关掉了那组常量，因此在这里写值 [SDK: um/d3d12umddi.h:19030] |
| `d3d12_barrier_states_convert(states, queue_flags, field, err, out_stages, out_access)` | 1 / 0（未知位） | 一组状态位换算成阶段与访问的并；`queue_flags` 是列表建立时收下的 `QueueFlags`；`COMMON`（0）按全部阶段与内存读写；换算表见 [design.md](design.md) |
| `d3d12_barrier_state_bit_convert(bit, queue_flags, out_stages, out_access)` | 无 | 单个状态位的换算（上一入口逐位调它）；与着色器有关的状态位取列表所属队列的着色器阶段 |
| `d3d12_barrier_queue_shader_stages(queue_flags)` | 阶段掩码 | 列表所属队列的着色器阶段：3D 是光栅化前的着色器、片元着色器与计算着色器，COMPUTE 是计算着色器，COPY 与没有类型位时为空 |
| `d3d12_barrier_uav_masks(queue_flags, out_src_stages, out_src_access, out_dst_stages, out_dst_access)` | 无 | UAV 屏障的源与目的：两侧都按 `UNORDERED_ACCESS` 换算 |
| `D3D12_BARRIER_STATES_KNOWN` | 22 个状态位的并 | 已知状态位全集；位在此之外时转换项写一行原因、跳过 |
| `D3D12_BARRIER_STATE_GENERIC_READ` | `0x1 \| 0x2 \| 0x40 \| 0x80 \| 0x200 \| 0x800` | 只读组合，SDK 头有同名宏、DDI 头没有 [SDK: um/d3d12.h:3161] |
| `D3D12_BARRIER_ALL_SRC_STAGES` / `D3D12_BARRIER_ALL_DST_STAGES` | `ALL_COMMANDS` | 别名与区间屏障的阶段 |
| `D3D12_BARRIER_ALL_SRC_ACCESS` / `D3D12_BARRIER_ALL_DST_ACCESS` | `MEMORY_WRITE` / `MEMORY_READ \| MEMORY_WRITE` | 别名与区间屏障的访问 |

## 换算表的取值

阶段与访问的取值与 Vulkan 的 `VkPipelineStageFlagBits2`、`VkAccessFlagBits2` 逐位相同，PanVK 一侧以编译期断言核对相等；掩码按原样交给后端，不经过换算。

| 状态位 | 阶段（名称与取值） | 访问（名称与取值） |
|---|---|---|
| `VERTEX_AND_CONSTANT_BUFFER`（`0x1`） | `VERTEX_ATTRIBUTE_INPUT`（`0x0000002000000000`）、`ALL_GRAPHICS`（`0x00008000`）、`COMPUTE_SHADER`（`0x00000800`） | `VERTEX_ATTRIBUTE_READ`（`0x4`）、`UNIFORM_READ`（`0x8`）、`SHADER_READ`（`0x20`） |
| `INDEX_BUFFER`（`0x2`） | `INDEX_INPUT`（`0x0000001000000000`） | `INDEX_READ`（`0x2`） |
| `RENDER_TARGET`（`0x4`） | `COLOR_ATTACHMENT_OUTPUT`（`0x400`） | `COLOR_ATTACHMENT_READ`（`0x80`）、`COLOR_ATTACHMENT_WRITE`（`0x100`） |
| `UNORDERED_ACCESS`（`0x8`） | `COMPUTE_SHADER`（`0x00000800`）、`CLEAR`（`0x0000000800000000`） | `SHADER_READ`（`0x20`）、`SHADER_WRITE`（`0x40`）、`TRANSFER_WRITE`（`0x1000`） |
| `DEPTH_WRITE`（`0x10`） | `EARLY_FRAGMENT_TESTS`（`0x100`）、`LATE_FRAGMENT_TESTS`（`0x200`） | `DEPTH_STENCIL_ATTACHMENT_READ`（`0x200`）、`DEPTH_STENCIL_ATTACHMENT_WRITE`（`0x400`） |
| `DEPTH_READ`（`0x20`） | `EARLY_FRAGMENT_TESTS`（`0x100`）、`LATE_FRAGMENT_TESTS`（`0x200`） | `DEPTH_STENCIL_ATTACHMENT_READ`（`0x200`） |
| `NON_PIXEL_SHADER_RESOURCE`（`0x40`） | `PRE_RASTERIZATION_SHADERS`（`0x0000004000000000`）、`COMPUTE_SHADER`（`0x00000800`） | `SHADER_READ`（`0x20`） |
| `PIXEL_SHADER_RESOURCE`（`0x80`） | `FRAGMENT_SHADER`（`0x80`） | `SHADER_READ`（`0x20`） |
| `INDIRECT_ARGUMENT`（`0x200`） | `DRAW_INDIRECT`（`0x2`）、`COMPUTE_SHADER`（`0x00000800`） | `INDIRECT_COMMAND_READ`（`0x1`）、`SHADER_READ`（`0x20`） |
| `COPY_DEST`（`0x400`） | `COPY`（`0x0000000100000000`） | `TRANSFER_WRITE`（`0x1000`） |
| `COPY_SOURCE`（`0x800`） | `COPY`（`0x0000000100000000`） | `TRANSFER_READ`（`0x800`） |
| `RESOLVE_DEST`（`0x1000`） | `RESOLVE`（`0x0000000200000000`）、`COLOR_ATTACHMENT_OUTPUT`（`0x400`） | `TRANSFER_WRITE`（`0x1000`）、`COLOR_ATTACHMENT_READ`（`0x80`）、`COLOR_ATTACHMENT_WRITE`（`0x100`） |
| `RESOLVE_SOURCE`（`0x2000`） | `RESOLVE`（`0x0000000200000000`） | `TRANSFER_READ`（`0x800`） |
| `COMMON`（`0`） | `ALL_COMMANDS`（`0x00010000`） | `MEMORY_READ`（`0x8000`）、`MEMORY_WRITE`（`0x10000`） |
| `STREAM_OUT`（`0x100`） | `DRAW_INDIRECT`（`0x2`）、`TRANSFORM_FEEDBACK`（`0x01000000`） | `TRANSFORM_FEEDBACK_WRITE`（`0x02000000`）、`TRANSFORM_FEEDBACK_COUNTER_READ`（`0x04000000`）、`TRANSFORM_FEEDBACK_COUNTER_WRITE`（`0x08000000`） |
| 视频解码 2 位、视频处理 2 位、视频编码 2 位、光线追踪 1 位、着色率 1 位 | `ALL_COMMANDS`（`0x00010000`） | `MEMORY_READ`（`0x8000`）、`MEMORY_WRITE`（`0x10000`） |

状态位的取值见 [SDK: um/d3d12umddi.h:406-432]。

## 与两方的接口

| 接口 | 所在 | 用途 |
|---|---|---|
| `d3d12_resource_is_created` | `d3d12_resource.c` | 转换的资源是否已经建出（缓冲看缓冲句柄，纹理看图像句柄） |
| `d3d12_resource_desc` | 同上 | 建立资源时收下的描述副本；转换按 `ResourceType` 分辨缓冲与纹理 |
| `d3d12_texture_rules_subresource_count` | `d3d12_texture_rules.h` | 子资源个数：mip 级数 × 数组层 × 平面，按 64 位计算；口径见[纹理资源的设计](../../textures/texture-resources/design.md)的"子资源个数" |
| 后端表 `cmd_barrier` | `d3d12_cmd_backend.h` | 录一条全局屏障（四个 64 位掩码），见[命令缓冲接入的参考](../../commands/cmdbuf-hook/reference.md) |

## 日志行与原因键

每一类拒绝有固定的原因键，第一次写全文（对象、字段与取值），之后仅计数；计数由 `CloseAdapter` 的汇总行写出。成功的录制只在详细开关下写一行。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnResourceBarrier: command list <地址>: pBarriers[<下标>] Subresource=0x<取值> is not 0xffffffff and not below the subresource count (<个数> subresource(s)), the transition is skipped` | 纹理的子资源下标既不是全部子资源、也不小于子资源个数 | 第一次；跳过该项 |
| `pfnResourceBarrier: command list <地址>: transition resource <地址> is not a created resource, the transition is not synthesized` | 转换的资源句柄为空或对象没有建出 | 每设备第一次写全文，之后仅详细行并计数 |
| `pfnResourceBarrier: command list <地址>: pBarriers[<下标>] StateBefore/StateAfter=0x<取值> has unknown state bits, the transition is skipped` | 状态位在已知全集之外 | 第一次；跳过该项 |
| `pfnResourceBarrier: command list <地址>: pBarriers[<下标>] Flags=0x<取值> has unknown bits, the barrier is skipped` / `... pBarriers[<下标>] Flags=0x<取值> combines BEGIN_ONLY and END_ONLY, the barrier is skipped` | 标志有未知位，或两位拆分标志同置 | 第一次；跳过该项 |
| `pfnResourceBarrier: command list <地址>: pBarriers[<下标>] Type=<取值> is not one of D3D12DDI_RESOURCE_BARRIER_TYPE (0..3), the barrier is skipped` | 屏障类型在 0～3 之外 | 第一次；跳过该项 |
| `pfnResourceBarrier: command list <地址>: invalid argument: pBarriers is NULL but Count=<条数>, the call is skipped` | 数组为空而条数非 0 | 第一次；跳过整次调用 |
| `pfnResourceBarrier: command list <地址>: this build has no command barrier backend, the global barrier is not recorded` | 后端缺失 | 第一次；进入出错态并报告一次 |
| `pfnResourceBarrier: command list <地址>: backend cmd_barrier returned HRESULT 0x<码> (<项数> item(s) combined, stages 0x<源>->0x<目的>, access 0x<源>->0x<目的>), the global barrier is not recorded` | 后端失败 | 第一次；进入出错态并报告一次 |
| 详细开关：`pfnResourceBarrier: command list <地址>: pBarriers[<下标>] transition flags 0x<取值> states 0x<前>->0x<后> converts to stages 0x<源>->0x<目的>, access 0x<源>->0x<目的> (resource <地址>, subresource 0x<取值>)` | 转换项的换算结果，含资源与子资源下标 | 每次详细开关下 |
| 详细开关：`pfnResourceBarrier: command list <地址>: <项数> item(s), <合成数> combined into one global barrier: stages 0x<源>->0x<目的>, access 0x<源>->0x<目的>` | 一次调用的合成结果 | 每次详细开关下 |
| 详细开关：`pfnResourceBarrier: command list <地址>: pBarriers[<下标>] is BEGIN_ONLY, nothing recorded` | 拆分的前半 | 每次详细开关下 |

原因键：`transition not a created resource`（计数入口名 `pfnResourceBarrier`）、`is not 0xffffffff and not below the subresource count`、`has unknown state bits`、`has unknown bits`、`combines BEGIN_ONLY and END_ONLY`、`resource barrier null array`、`resource barrier type`、`no command barrier backend`、`backend barrier failed`。

## 电脑上的检查

单测 `D12-CMD-BBAR`（mesa 的 `src/panfrost/d3d12/tests/d3d12_barrier_rules_test.c`，假后端与假运行时）：前半直接 include `d3d12_barrier_rules.h` 逐值核对换算表、拆分标志与子资源判定，后半经命令列表表调 `pfnResourceBarrier` 核对纹理的转换、拆分、别名与区间。覆盖的用例见 [testing.md](testing.md)。

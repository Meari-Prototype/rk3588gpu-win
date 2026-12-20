# 缓冲与全局屏障的设计

本文件写缓冲与全局屏障命令列表表项的判定与合成规则：`pfnResourceBarrier`（下标 17）的四类屏障项（转换、别名、UAV、区间）、拆分标志与语义标志的处理、资源状态位到阶段与访问掩码的换算、一次调用的合成与经后端表的录制。判定收在 mesa 的 `src/panfrost/d3d12/d3d12_barrier_rules.h`（纯函数）与 `d3d12_cmd_barrier.c`；参数结构 `D3D12DDIARG_RESOURCE_BARRIER_0022`（转换、区间、UAV 三类联合成员）与屏障类型、标志见 [SDK: um/d3d12umddi.h:4802-4813、:1477-1483、:1505-1513]，资源状态位见 [SDK: um/d3d12umddi.h:406-432]。驱动报告增强屏障能力之后，运行时把应用的传统屏障全部换算成增强屏障交给 `pfnBarrier`，本入口不再被调用 [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:547]；本文件的换算表与合成规则作为增强屏障的对照保留（两者按同一批状态表写成，见[增强屏障的设计](../../cmd-12x/enhanced-barriers/design.md)）。

录制态的核对、命令缓冲的归属与错误回报的口径见[命令列表的设计](../command-lists/design.md)；阶段与访问掩码常量的取值（与 Vulkan 逐位相同、有编译期核对）见[命令缓冲接入的设计](../cmdbuf-hook/design.md)。

## 入口与公共次序

`pfnResourceBarrier` 一次收 `Count` 个屏障项，公共次序固定：

1. 经 `d3d12_cmd_list_dispatch_target` 按转换表核对录制态并取列表、设备与当前命令缓冲（换算要列表建立时的 `QueueFlags`）。已建与已关闭写一行原因、跳过；出错态按"忽略"接受。
2. 逐项判定（见下面三节）。一个项被拒只跳过该项，其余项正常处理。
3. 合成条数非 0 时经设备后端表的 `cmd_barrier` 录一条全局屏障（四个 64 位掩码是全部完整屏障项的并）；为 0 时什么也不录。
4. 后端缺失或 `cmd_barrier` 失败按录制中的失败处理：进入出错态，并经 `pfnSetCommandListErrorCb` 每张列表每次录制报一次。

## 一次调用只合成一条全局屏障

一个屏障项给出的阶段与访问掩码按位或进同一次合成，一次调用最后只录一条全局屏障（后端一条 `VkMemoryBarrier2` 覆盖全部项）。理由：图像总在 `GENERAL` 布局、PanVK 的布局转换不做动作，屏障只做阶段与访问的等待与冲刷，按整机内存处理已经足够；逐项的子资源粒度与图像布局归增强屏障 `pfnBarrier`（`D12-X12-EBAR`），应用的传统屏障由运行时换算成增强屏障后也交给它。合成条数为 0（全部项是 BEGIN_ONLY 或被拒）时什么也不录。

## 状态换算（转换屏障）

转换屏障按前后两个状态换算源与目的的阶段与访问。换算按 vkd3d-proton 的 `vk_access_and_stage_flags_from_d3d12_resource_state` [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:6269-6446] 与 `vk_queue_shader_stages` [参考: 同文件:4593-4612] 写成：`COMMON`（0）按全部阶段与内存读写；组合状态逐位换算后取并；与着色器有关的三个状态位（`VERTEX_AND_CONSTANT_BUFFER`、`UNORDERED_ACCESS`、`NON_PIXEL_SHADER_RESOURCE`）的阶段取列表所属队列的着色器阶段（下表记作 Q）：

| 列表的队列类型（`QueueFlags` 的最高类型位） | 队列的着色器阶段 |
|---|---|
| 3D（直接列表，例如 0x1、0x7） | `PRE_RASTERIZATION_SHADERS \| FRAGMENT_SHADER \| COMPUTE_SHADER` |
| COMPUTE（计算列表，开发板实测 0x6） | `COMPUTE_SHADER` |
| COPY（复制列表，开发板实测 0x4） | 无 |

队列类型由 `d3d12_queue_flags_type` 按最高类型位给出（3D 高于 COMPUTE，COMPUTE 高于 COPY）；图形队列在 vkd3d-proton 里对应的队列族同时有图形与计算两位，因此含计算着色器。D3D12 的复制列表只用 `COMMON`、`COPY_DEST` 与 `COPY_SOURCE` 三种状态，复制列表上没有着色器阶段的换算结果只有访问位，与参考相同。

| 状态位 | 源阶段与访问 | 目的阶段与访问 |
|---|---|---|
| `COMMON`（0） | `ALL_COMMANDS`，`MEMORY_READ \| MEMORY_WRITE` | 同源 |
| `VERTEX_AND_CONSTANT_BUFFER` | Q，`UNIFORM_READ \| SHADER_READ`；图形列表另加 `VERTEX_ATTRIBUTE_INPUT` 与 `VERTEX_ATTRIBUTE_READ` | 同源 |
| `INDEX_BUFFER` | `INDEX_INPUT`，`INDEX_READ` | 同源 |
| `RENDER_TARGET` | `COLOR_ATTACHMENT_OUTPUT`，`COLOR_ATTACHMENT_READ \| COLOR_ATTACHMENT_WRITE` | 同源 |
| `UNORDERED_ACCESS` | Q `\| CLEAR`，`SHADER_READ \| SHADER_WRITE \| TRANSFER_WRITE` | 同源 |
| `DEPTH_WRITE` | `EARLY_FRAGMENT_TESTS \| LATE_FRAGMENT_TESTS`，`DEPTH_STENCIL_ATTACHMENT_READ \| DEPTH_STENCIL_ATTACHMENT_WRITE` | 同源 |
| `DEPTH_READ` | `EARLY_FRAGMENT_TESTS \| LATE_FRAGMENT_TESTS`，`DEPTH_STENCIL_ATTACHMENT_READ` | 同源 |
| `NON_PIXEL_SHADER_RESOURCE` | Q 去掉 `FRAGMENT_SHADER`，`SHADER_READ` | 同源 |
| `PIXEL_SHADER_RESOURCE` | `FRAGMENT_SHADER`，`SHADER_READ` | 同源 |
| `INDIRECT_ARGUMENT` | `DRAW_INDIRECT \| COMPUTE_SHADER`，`INDIRECT_COMMAND_READ \| SHADER_READ` | 同源 |
| `COPY_DEST` | `COPY`，`TRANSFER_WRITE` | 同源 |
| `COPY_SOURCE` | `COPY`，`TRANSFER_READ` | 同源 |
| `RESOLVE_DEST` | `RESOLVE \| COLOR_ATTACHMENT_OUTPUT`，`TRANSFER_WRITE \| COLOR_ATTACHMENT_READ \| COLOR_ATTACHMENT_WRITE` | 同源 |
| `RESOLVE_SOURCE` | `RESOLVE`，`TRANSFER_READ` | 同源 |
| `STREAM_OUT` | `DRAW_INDIRECT \| TRANSFORM_FEEDBACK`，`TRANSFORM_FEEDBACK_WRITE \| TRANSFORM_FEEDBACK_COUNTER_READ \| TRANSFORM_FEEDBACK_COUNTER_WRITE` | 同源 |
| 视频、着色率 | `ALL_COMMANDS`，`MEMORY_READ \| MEMORY_WRITE` | 同源 |
| `RAYTRACING_ACCELERATION_STRUCTURE` | 不产生阶段与访问 | 同源 |

与参考不同的几处，原因都是本驱动的内部逻辑设备没有对应的特性或用法：

- `STREAM_OUT` 按参考换成间接绘制与变换反馈两个阶段，以及写流输出缓冲、读计数缓冲、写计数缓冲三位访问（[流输出的设计](../../gs-tess-so/stream-output/design.md)）；视频与着色率源的状态位按全部阶段与内存读写：比精确换算宽的屏障只多等、多冲刷，不会漏同步。
- `RAYTRACING_ACCELERATION_STRUCTURE` 是加速结构缓冲的终身状态，缓冲建成之后不再转换，本驱动不为它产生阶段与访问。两侧都是这一状态的一项因此什么都不录；构建、拷贝与着色器读之间的同步改用 UAV 屏障，UAV 屏障的源与目的两侧另补加速结构的构建与拷贝阶段、加速结构的读与写访问，见[光线追踪的设计](../../advanced/raytracing/design.md)的"屏障"。
- `DEPTH_WRITE` 总带深度模板写，`COPY_DEST` 与 `COPY_SOURCE` 总带传输写与传输读，`RESOLVE_DEST` 总带颜色附件的读写：参考在这几处按图像布局与"是否走渲染通道解析"取舍；本驱动的图像总在 `GENERAL` 布局，解析走渲染通道末尾，对应参考里带上这些位的分支。
- `INDIRECT_ARGUMENT` 不带预处理的阶段与访问：设备不启用 `deviceGeneratedCommands`。
- `VERTEX_AND_CONSTANT_BUFFER` 的访问总带 `SHADER_READ`：根描述符与外部描述符集的常量缓冲按存储缓冲绑定，与参考在 CBV 按存储缓冲绑定时的分支相同。

只读组合 `GENERIC_READ`（`0x1 | 0x2 | 0x40 | 0x80 | 0x200 | 0x800`）不是 DDI 头的宏 [SDK: um/d3d12.h:3161]：驱动按它的六个组成位逐位换算取并，并集里没有全部阶段与内存读写。状态位在已知全集之外时该转换项写一行原因、跳过；`StateBefore` 与 `StateAfter` 的拒绝各用一个"只写第一次"的键，同一原因出现在两个字段上时各写一行。

转换屏障的子资源编号对缓冲不参与判定，对纹理按子资源判定（见"四类屏障项"）。区间屏障的 `Range` 字节区间不参与判定：全局屏障覆盖整段内存。

## 拆分标志与语义标志

`D3D12DDI_RESOURCE_BARRIER_FLAGS` 的判定对四类屏障一致，先于类型判定：

| Flags | 判定 |
|---|---|
| `NONE`（0） | 按完整屏障 |
| `BEGIN_ONLY`（1） | 什么也不做：不计入合成，不是错误，只写详细行 |
| `END_ONLY`（2） | 按完整屏障 |
| `BEGIN_ONLY \| END_ONLY`（3） | 写一行原因、跳过该项（两位的语义互相矛盾 [推断]） |
| `ATOMIC_COPY`（4）、`ALIASING`（8） | 记下（详细行），按完整屏障 |
| 其它位（含 0x10、0x80000000 等未定取值） | 写一行原因、跳过该项 |

## 四类屏障项

| Type | 判定 | 合成的掩码 |
|---|---|---|
| 转换（0） | 资源须是建出的缓冲或纹理；前后状态按上节换算；纹理另按子资源判定 | 换算出的源与目的 |
| 别名（1） | 不看资源（`_0022` 参数的联合里没有别名成员，别名屏障被区间屏障取代 [SDK: um/d3d12umddi.h:4802-4813、:1480、:1493]） | `ALL_COMMANDS` 与 `MEMORY_WRITE` → `ALL_COMMANDS` 与 `MEMORY_READ \| MEMORY_WRITE` |
| UAV（2） | 资源可为空，也不按它细分；两侧都按 `UNORDERED_ACCESS` 换算（参考的 UAVBarrier 同样把两侧都交给状态换算 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:14181-14217]） | Q `\| CLEAR` 与 `SHADER_READ \| SHADER_WRITE \| TRANSFER_WRITE` → 同左。图形列表上含片元着色器：像素着色器写 UAV 之后的 UAV 屏障等片元着色器 |
| 区间（3） | 不看资源与区间 | 与别名相同 |
| 其它（4 及以上） | 写一行原因、跳过该项 | — |

转换的资源可为缓冲或纹理。纹理的 `Subresource` 收 `0xFFFFFFFF`（全部子资源）与小于子资源个数的值，其余写一行原因、跳过该项；缓冲不看这一字段。纹理的转换与缓冲的转换合成到同一条全局屏障，子资源的判定与子资源个数见[纹理屏障的设计](../../render-targets/texture-barriers/design.md)。句柄为空或对象没有建出时写一次原因（之后只在详细开关下写，计数进汇总）、不计入合成。

## 拒绝与回报

| 判定 | 行为 | 写行 |
|---|---|---|
| 状态不是录制态（已建、已关闭） | 跳过 | 一行原因（入口名、列表地址、状态名） |
| `Count` 为 0 | 什么也不录 | 仅详细行 |
| `pBarriers` 为空而 `Count` 非 0 | 跳过整次调用 | 一行原因（入口名、`Count`） |
| 标志有未知位或两位拆分标志同置 | 跳过该项 | 一行原因（入口名、项下标、标志取值） |
| 状态位在已知全集之外 | 跳过该项 | 一行原因（入口名、项下标、`StateBefore`/`StateAfter`、取值） |
| 纹理的 `Subresource` 既不是 `0xFFFFFFFF` 也不小于子资源个数 | 跳过该项 | 一行原因（入口名、项下标、`Subresource`、取值、子资源个数） |
| 转换的资源句柄为空或对象没有建出 | 跳过该项 | 每设备第一次写一行原因，之后仅详细行 |
| `Type` 在 0～3 之外 | 跳过该项 | 一行原因（入口名、项下标、类型取值） |
| 后端缺失或 `cmd_barrier` 失败 | 进入出错态并报一次 | 一行原因（入口名、返回码、合成后的四个掩码） |

参数不合法只跳过该项（`pBarriers` 为空时跳过整次调用），不进入出错态；后端的失败进入出错态（[命令列表的设计](../command-lists/design.md)的"错误回报"）。每个拒绝写出对象、字段与取值，同一原因只在第一次出现时写出、之后计数。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 一次调用合成一条全局屏障 | 按整机内存的等待与冲刷足够；后端一条 `VkMemoryBarrier2` 的开销远小于逐项屏障 | 逐项录后端屏障（要为每项挑阶段与访问，收益只在有图像布局时出现） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:162-211]（全屏障的掩码同款） |
| `COMMON` 按全部阶段与内存读写 | 两次执行之间资源状态退回 `COMMON`，前一拍的写要全部可见 | 只冲刷已知的写访问 | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:6279-6283] |
| 状态按具体阶段与访问换算 | 不再无谓地等待全部阶段 | 按全部阶段与内存读写 | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:6269-6446] |
| 与着色器有关的状态取队列的着色器阶段 | 图形着色器能写 UAV（顶点与像素着色器）；只取计算阶段时片元着色器的写不被等待，PanVK 按源阶段决定等哪条子队列，后续读到旧数据 | 固定取计算着色器（只适用于只有计算命令的驱动） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:4593-4612、6314-6317] |
| 用不到的状态按全部阶段与内存读写 | 比精确换算宽的屏障只会多等、多冲刷，不会漏同步 | 逐状态精确换算（没有使用方，取值无法核对） | [推断] |
| 别名与区间按整机内存、不按资源细分 | `_0022` 的联合里没有别名成员；区间粒度要有图像布局才有意义 | 按区间裁剪掩码 | [SDK: um/d3d12umddi.h:4802-4813] |
| UAV 屏障不看资源 | 空资源的 UAV 屏障冲刷全部 UAV 写，非空也只是提示；一条全局屏障同样覆盖 | 按资源建立关联（要资源追踪，本驱动还没有） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:14181-14217] |
| BEGIN_ONLY 什么也不做 | 拆分屏障的前半只是声明，等待发生在 END_ONLY | BEGIN_ONLY 也录一次屏障（两次等待，白做一次） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:14016-14021]（BEGIN_ONLY 直接跳过、不录屏障） |
| 转换的资源句柄为空或没有建出时只写一次原因 | 这类项不会来自合法的应用路径；重复写会把日志占满 | 每项都写全行 | 本驱动日志去重口径：同一原因只在第一次出现时写出 |

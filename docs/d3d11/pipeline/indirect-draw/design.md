# 间接绘制的设计

本文写 `DrawInstancedIndirect` / `DrawIndexedInstancedIndirect` 两个 DDI 入口的原理与设计选择：参数怎么交给驱动、带索引时交哪一块索引缓冲、哪些输入整次不画。接口的取值与日志行见 [reference.md](reference.md)，测试记录见 [testing.md](testing.md)。

## D11-PIPE-INDIR-ENT 入口与函数表

两个入口在 FL 11_0 的设备函数表里（表序 106～107，`[SDK: um/d3d10umddi.h:2938-2939]`，签名 `[SDK: um/d3d10umddi.h:2295-2298]`），D3D10.1 的表里没有，10_1 等级的运行时不会调。实现是 `Draw.cpp` 的 `DrawIndirectArgs`（两个入口的公共主体，`indexed` 参数选参数结构与索引状态），`Device.cpp` 的 `FillDeviceFuncs11_1` 在填完 11.0 新增段的拒绝桩之后覆盖这两个槽。

带索引与否的差别只有两处：参数结构是四个字还是五个字（见下一节）；带索引时要交一块索引缓冲（见 D11-PIPE-INDIR-INDEX）。拓扑、顶点缓冲、着色器与渲染状态都按绑定的现状交给驱动，与直接绘制的 `DrawInstanced` / `DrawIndexedInstanced` 相同。

## D11-PIPE-INDIR-ARGS 参数结构、判定与拒绝

运行时在参数缓冲里写的结构，与 gallium 约定的间接参数排布逐字段相同，前端不用改排布：

| 入口 | 运行时写的结构 | 排布 | 字节 |
|---|---|---|---|
| `DrawInstancedIndirect` | `D3D11_DRAW_INSTANCED_INDIRECT_ARGS` | count、instance_count、start、start_instance | 16 |
| `DrawIndexedInstancedIndirect` | `D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS` | count、instance_count、start、index_bias（有符号）、start_instance | 20 |

`[SDK: um/d3d11.h:1149-1164]`；gallium 的排布见 `pipe_draw_indirect_info` 的注释（`src/gallium/include/pipe/p_state.h`）与 `util_draw_indirect` 的读法。

判定抽成纯逻辑头 `IndirectDrawPolicy.h`（`CheckArgsRange`），PC 单测逐值输入偏移与缓冲大小（`IndirectDrawPolicy_test.cpp`，测名 `d3d10umd_indir_draw`）。两条规则与先后次序：

1. 偏移不是 4 的倍数：拒绝。入口名里的 `AlignedByteOffsetForArgs` 与 gallium 的 `pipe_draw_indirect_info.offset` 同一要求。
2. 从偏移起到缓冲尾放不下整个参数结构：拒绝。按减法判（先比偏移再相减），偏移接近 0xFFFFFFFF 时相加会回绕。

对齐先于范围判：一个既不对齐又越界的偏移按对齐拒绝，日志给出的是最容易改的那条原因。

两条规则之外，`DrawIndirectArgs` 还在以下情形整次不画：

| 条件 | 原因 |
|---|---|
| 参数句柄不是缓冲资源（或缓冲为空） | 间接参数只能放在缓冲里；纹理句柄传进来多半是应用的绑定错误 |
| 补丁状态不对（补丁拓扑缺外壳或缺域、绑着外壳与域而拓扑不是补丁、外壳的输入控制点数与拓扑不等） | 与直接绘制同一判定（`TessDrawAllowed`），见[细分的 DDI](../../tessellation/ddi/design.md) |
| 前端为这一笔建的索引缓冲（全零缓冲或偏移之后的拷贝）创建失败 | 没有可交的索引缓冲 |

void 入口返回不了错误，所有拒绝只写日志，不给运行时回码。每个原因限频（前 3 次全写，之后每 1024 次一行），行首是入口名，带偏移、缓冲大小与句柄。

参数里的数值（顶点数、实例数、起始位置）前端不读、不核：读了就要让 CPU 等写参数的 GPU 工作完成。绘制的实例数没有上限要核：D3D 的 32 个实例的上限针对几何着色器的 `dcl_gs_instance_count` 声明，不针对绘制参数里的 `InstanceCount`（`[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:19570-19580]`），直接绘制同样不核。

## D11-PIPE-INDIR-EMIT 交给驱动

判定全过后，前端填三个结构调 `pipe->draw_vbo`，参数缓冲原样交给驱动：

| 结构 | 字段 | 取值 |
|---|---|---|
| `pipe_draw_info` | `mode` | 绑定的拓扑（`IaSetTopology` 记的） |
| | `index_size` / `index.resource` / `primitive_restart` / `restart_index` | 只在带索引时填，见 D11-PIPE-INDIR-INDEX |
| `pipe_draw_indirect_info` | `buffer` / `offset` | 参数缓冲与对齐后的偏移，原样 |
| | `stride` | 16（非索引）或 20（索引） |
| | `draw_count` | 1 |
| `pipe_draw_start_count_bias` | `start` | 0。起始位置在参数缓冲里，驱动读参数：gallium 的 CPU 模拟用参数值覆盖 `draw.start` 与 `info.start_instance`（`util_draw_indirect`），panfrost 的 GPU 路径把参数值装进 IDVS 寄存器（`csf_launch_draw_indirect_args`，对应关系见下） |

前端不按几何着色器、流输出、补丁拓扑、顶点阶段的 UAV 等绑定状态分流，也不映射参数缓冲。哪些形态在 GPU 上读参数、哪些退到 CPU 上读，由驱动按自身能力决定，判定只有驱动这一处：

- panfrost v10+：普通绘制在 GPU 上读参数（`pan_csf.c` 的 `csf_launch_draw_indirect_args`）；几何着色器、细分与顶点阶段写外部内存的形态由几何链与细分链按 GPU 上的参数接着做；管线统计的输入装配与顶点计数由统计内核在 GPU 上读同一份参数（`pan_cmdstream_gs.c` 的 `panfrost_ia_stats`），不影响选路；仍不能在 GPU 上读参数的形态在 `panfrost_draw_vbo` 开头（`pan_cmdstream_gs.c` 的 `panfrost_draw_indirect_fallback`）调 `util_draw_indirect`，读出参数后按直接绘制再进 `draw_vbo`，并限次写一行原因（`indirect draw ... read on the CPU: <原因>`）。这些形态是：v10 以下没有 GPU 间接绘制；笔数在 GPU 缓冲里；DrawAuto 的目标末尾越过 2^31 字节；几何着色器模拟关着（`RK_GS=0`）而顶点着色器带流输出声明并绑着目标（流输出由按 CPU 顶点数派发的硬件 XFB 程序写）。
- softpipe / llvmpipe（PC 软件档）：`draw_vbo` 里直接调 `util_draw_indirect`。

panfrost v10 的 GPU 一路在命令流里从参数缓冲逐字装 IDVS 寄存器，参数字与寄存器逐字对应，最后一字是起始实例：

| 参数字（非索引 / 索引） | IDVS 寄存器 | 语义 |
|---|---|---|
| 第 1 字 `VertexCountPerInstance` / `IndexCountPerInstance` | `INDEX_COUNT` | 顶点数或索引数 |
| 第 2 字 `InstanceCount` | `INSTANCE_COUNT` | 实例数 |
| 第 3 字 `StartVertexLocation` / `StartIndexLocation` | `VERTEX_OFFSET` / `INDEX_OFFSET` | 非索引装起始顶点；带索引装起始索引（`INDEX_OFFSET` 非索引恒 0） |
| 第 4 字 `BaseVertexLocation`（仅索引，有符号） | `VERTEX_OFFSET` | 基准顶点 |
| 第 4 / 5 字 `StartInstanceLocation` | `INSTANCE_OFFSET`（暂存） | 起始实例：命令流把它乘每实例属性的步长，加到本次绘制属性描述符的偏移上，再把 `INSTANCE_OFFSET` 清 0（非索引在第 4 字、索引在第 5 字，都是末字） |

参数为 0 的语义：count 或 instance_count 为 0 时不产生图元（驱动按 0 计数发命令）。

直接绘制的起始实例在 CPU 上已知：`pan_cmdstream.c` 的 `panfrost_emit_vertex_data` 打包属性描述符时就把它乘步长加在每实例属性的偏移上，`csf_launch_draw` 的 `INSTANCE_OFFSET` 写 0。间接绘制的乘法在命令流里按位累加（`pan_csf.c` 的 `csf_patch_instance_attribs`），改写的是 `panfrost_draw_indirect` 为这次绘制新发的一份描述符表。着色器读到的 `SV_InstanceID` 因此从 0 起，每实例元素号是"起始实例 + 实例号 / 步进率"，与 D3D11 功能规范 8.4.1 节的伪代码一致。

软件屏读计算着色器写下的参数时，读到的字与板上不同：有类型缓冲 UAV 的存储指令格式是 `PIPE_FORMAT_NONE`，softpipe 此时改用缓冲资源自己的格式（`DXGI_FORMAT_UNKNOWN` 的缓冲是 `R8_UINT`），每个元素只写 1 个字节；`util_draw_indirect` 按 32 位字读这些字节。细节与读数见 [testing.md](testing.md) 的"已知限制"。

## D11-PIPE-INDIR-INDEX 带索引时交哪一块索引缓冲

带索引的间接绘制按设备上的索引缓冲状态选一块交给驱动，判定在 `IndirectDrawPolicy.h` 的 `ChooseIndirectIndexSource`：

| 设备状态 | 交给驱动的索引缓冲 | 索引宽度与切断值 |
|---|---|---|
| 绑着索引缓冲，IA 字节偏移为 0 | 绑着的缓冲，原样 | `IaSetIndexBuffer` 记的值 |
| 绑着索引缓冲，IA 字节偏移小于缓冲字节数 | 新缓冲：绑着的缓冲从偏移起到尾的一段，经 `resource_copy_region` 拷入 | `IaSetIndexBuffer` 记的值 |
| 绑着索引缓冲，IA 字节偏移不小于缓冲字节数 | 全零索引缓冲 | 32 位，切断值 `0xFFFFFFFF` |
| 没绑索引缓冲 | 全零索引缓冲 | 32 位，切断值 `0xFFFFFFFF` |

### IA 字节偏移

当 `IaSetIndexBuffer` 给了非 0 字节偏移时，直接绘制把偏移按索引宽度换算后加到 `draw.start` 上。间接绘制的起始索引在参数缓冲里，gallium 的间接绘制没有地方放这个偏移：`pipe_draw_info` 的索引缓冲只有资源、没有字节偏移，`draw.start` 被参数覆盖（`util_draw_indirect` 用参数的第 3 字覆盖 `draw.start`，panfrost 的 GPU 路径把第 3 字装进 `INDEX_OFFSET`）。因此，前端把偏移之后的一段拷到一块新缓冲，再把新缓冲交给驱动：

- 拷贝经 `pipe->resource_copy_region` 排在绘制之前，前端不读参数，也不等 GPU。
- 新缓冲的字节数等于偏移之后剩下的字节数，驱动按它判越界，与原缓冲的越界边界相同。
- 偏移不必是索引宽度的倍数：拷贝按字节进行。
- 代价是每笔这样的绘制在 GPU 上多拷一次偏移之后的整段索引。

无参考：gallium 的其他前端没有"索引缓冲字节偏移加间接绘制"的组合（GL 的间接绘制没有这个偏移；Vulkan 在 `vkCmdBindIndexBuffer` 里带偏移）。做法依据上述 `util_draw_indirect` 与 `csf_launch_draw_indirect_args` 对 `draw.start` 的处理。

### 全零索引缓冲

当带索引的绘制没绑索引缓冲时，每个索引读作 0：功能规范第 8.19 节规定越界的索引读返回 0，没绑缓冲时每次读都越界。gallium 的带索引绘制要一块真实的索引缓冲，前端造一块全零的 32 位索引缓冲交给驱动。全部索引都是 0，结果与起始索引无关。

- 直接绘制（`DrawIndexed`、`DrawIndexedInstanced`，公共主体 `DrawIndexedDirect`）：按 `IndexCount` 分配，`draw.start` 取 0。字节数按 64 位算（`ZeroIndexBufferBytes`）：`IndexCount` 最大是 `0xFFFFFFFF`（`D3D11_REQ_DRAWINDEXED_INDEX_COUNT_2_TO_EXP` 为 32，`[SDK: um/d3d11.h:894]`），乘 4 在 32 位上会回绕。超过 128 MiB 时不分配，写原因后不画；128 MiB 是 `D3D11_REQ_RESOURCE_SIZE_IN_MEGABYTES_EXPRESSION_A_TERM`（`[SDK: um/d3d11.h:914]`），每个设备都必须能建的资源大小。
- 间接绘制：索引个数在参数缓冲里，前端不读，按固定的 4 KiB 分配。超出这块的索引读按第 8.19 节返回 0，与绑着的索引缓冲越界时同一条规则，由驱动按缓冲大小处理。缓冲只需非空，取多大都同样依赖这条越界规则。
- 驱动里取索引的各处都只读到缓冲末尾（`pan_index_range.h`）：v10 起的 IDVS 绘制按 `INDEX_BUFFER_SIZE` 限界，越界的索引由硬件读成 0（PanVK 对空索引缓冲依赖同一行为）；间接绘制装进缓冲的完整项字节数，直接绘制装进本次读的字节数夹到缓冲末尾；几何链与细分链的 GPU 取索引按可用项数限界，`poly_load_index` 对越界的索引读第 0 项以免越界访问，结果置 0；v9 及以前在 CPU 上算最小、最大索引时只读到缓冲末尾。驱动里没有别的在 CPU 上读索引的地方。

全零缓冲用 `pipe_buffer_create` 建、映射后整块写 0：新缓冲可能取自驱动的 BO 缓存，内容不保证为 0。不用 `pipe_buffer_create_with_data`，它不检查 `pipe_buffer_create` 的返回值，也要先在主机上申请同样大的一块内存。建缓冲或映射失败时写原因后不画。

`IaSetIndexBuffer` 解绑（句柄为空）时同时把 IA 字节偏移清零，绘制入口看到的状态与从未绑过索引缓冲时相同。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 所有间接绘制的参数缓冲原样交给 `draw_vbo`，前端不读参数、不按绑定状态分流 | 驱动知道自身哪些形态能在 GPU 上读参数；前端按绑定状态猜的条件与驱动的选路依据不同，漏判一条这笔绘制就丢；CPU 读参数要等写参数的 GPU 工作完成 | 前端在几何着色器、流输出、补丁拓扑、顶点阶段 UAV 在场时映射参数缓冲读出来，再走直接绘制 | gallium 的 `util_draw_indirect` 是为"驱动不能在 GPU 上读参数"准备的回退，由各驱动在自己的 `draw_vbo` 里按能力调用 |
| IA 字节偏移非 0 时在 GPU 上拷出偏移之后的一段 | gallium 的间接绘制带不上这个偏移；拷贝排在命令流里，不等 GPU，越界边界不变 | 在 CPU 上读出参数后改成直接绘制；把偏移折进 `draw.start` 交给驱动（被参数覆盖） | `util_draw_indirect` 与 `csf_launch_draw_indirect_args` 对 `draw.start` 的处理 |
| 没绑索引缓冲的间接绘制用固定 4 KiB 的全零缓冲 | 个数在参数缓冲里，前端不读；超出部分按越界读 0，与绑着的缓冲越界同一规则 | 整次不画；读出个数后按个数分配 | 功能规范第 8.19 节 |
| 直接绘制的全零缓冲按 64 位算字节数、上限 128 MiB | 32 位乘法在 `IndexCount` ≥ `0x40000000` 时回绕成很小的缓冲，驱动读越界；更大的缓冲多半分配失败 | 按 `StartIndexLocation + IndexCount` 个分配（32 位加法也会回绕，起点又不影响结果） | `D3D11_REQ_DRAWINDEXED_INDEX_COUNT_2_TO_EXP`、`D3D11_REQ_RESOURCE_SIZE_IN_MEGABYTES_EXPRESSION_A_TERM` |
| 判定抽成纯逻辑头，PC 单测逐值输入 | 偏移、缓冲大小、索引个数的边界（0、4、2、差 1 字节、回绕）不依赖设备就能核 | 只在实现里判，上板才见 | `IndirectDrawPolicy_test.cpp` |
| 对齐先于范围判 | 日志给出最容易改的那条原因 | 按代码书写顺序报第一个遇到的 | 同 `UavCounterPolicy.h` 的口径 |
| 起始实例乘步长加在每实例属性描述符的偏移上，`INSTANCE_OFFSET` 恒 0 | 硬件把 `INSTANCE_OFFSET` 加在实例号上、再按步进率相除，步进率大于 1 时元素号偏；着色器读到的实例号也要从 0 起 | 起始实例装进 `INSTANCE_OFFSET` | D3D11 功能规范 8.4.1 节；PanVK 的 `emit_vs_attrib` 与间接绘制的属性偏移改写 |

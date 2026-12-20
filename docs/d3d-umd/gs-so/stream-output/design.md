# 流输出的设计

本文件写流输出的工作原理、数据结构与设计选择。职责与绘制形态见 [README.md](README.md)。

## 概述

流输出声明从 D3D 运行时进来，挂在几何着色器对象上。驱动把它翻译成 gallium 的 `pipe_stream_output_info`，再翻译成 NIR 的 `xfb_info`。绘制前，D3D 用户态驱动按当时绑着的那一级另建一份状态：用顶点着色器的 TGSI 加这份声明建一个顶点着色器对象；绑着域着色器时改用域着色器自己的 TGSI 加这份声明建一份"域 + 流输出"几何着色器状态，绑进几何槽。执行时流输出一律经几何链：顶点着色器带声明时 panfrost 绑一份带同一声明的内部直通几何着色器（照 asahi 的 `agx_needs_passthrough_gs`），截断、偏移与计数都由几何链的 pre-GS 在 GPU 上推进，rast 段写缓冲。目标的偏移只有 GPU 上的偏移槽一份，`DrawAuto` 的顶点数由命令流读它算出，CPU 不读回。几何着色器模拟关着（`RK_GS=0`）时退回上游 panfrost 的硬件 XFB 程序。

## D3D-GSSO-SO-DECL 声明收下与翻译

### 触发条件

当应用调用 `CreateGeometryShaderWithStreamOutput` 时，D3D 运行时把字节码、输入输出签名与流输出声明一起交给驱动。

### 流程

1. `CreateGeometryShaderWithStreamOutput` 收下声明，翻成 `pipe_stream_output_info`：寄存器号换成 TGSI 输出号、分量与掩码、缓冲槽、步长。
2. `RegisterIndex` 为 `0xffffffff` 的条目不占输出，驱动跳过它，后面的条目依次前移。
3. 步长按槽的分量数之和换算成 dwords。全部条目都在 0 号槽时，用运行时给出的 `StreamOutputStrideInBytes`。
4. 建对象时按字节码的程序类型分三支，判定在 `TessShaderPolicy.h` 的 `CheckSoProgramType`：字节码为空或是顶点着色器字节码（`vs_5_0`）时，`so_only` 置真，不翻译、不创建几何着色器状态，只留声明；字节码是域着色器字节码（`ds_5_0`）时翻译成域的 TGSI、当成几何着色器状态交给驱动，`so_only` 不置真；`gs_5_0` 按应用给的几何着色器处理。`hs_5_0`、`cs_5_0`、`ps_5_0` 与保留值 `0xFFF0` 是运行时不该送到这个入口的程序类型：入口照字节码往下走，`0xFFF0` 停在翻译层并写出收到的类型值（`reason=unsupported shader program type 65520`），另外三种翻成外壳、计算、像素的程序后由 panfrost 的 `create_gs_state` 按阶段名拒绝（`panfrost: create_gs_state got a … shader`）。这四种都使建对象失败：用户态驱动写 `shader create failed … stage=geometry-so reason=…`，回 `E_OUTOFMEMORY`。
5. D3D 允许用顶点或域着色器的字节码建只做流输出的对象。D3D11 运行时对这两种对象都传空字节码（开发板实测：`vs_5_0` 建的对象日志是 `shader code: none`；`ds_5_0` 建的对象在 panfrost 一侧从未出现域建的几何状态，补丁绘制的几何槽为空），因此建对象时分不出来源。带 `vs_5_0` 或 `ds_5_0` 字节码的对象同样只保留声明，不按字节码另建程序。来源只在绘制前一处定：`ShaderResolveStreamOutVs` 按 `SoPassthroughFeed` 判，绑着域着色器时以域为来源，否则以顶点着色器为来源；两种来源都由 `CreateStreamOutVariant` 把声明里的 D3D 输出寄存器号按来源的输出映射换成 TGSI 输出号，域来源用域着色器自己的 TGSI 加这份声明建一份"域 + 流输出"状态、绑进几何槽（顶点槽绑普通的顶点着色器），顶点来源建"顶点着色器加流输出"变体绑进顶点槽。无法创建时（域不写声明里的寄存器，或驱动拒了声明）几何槽留空，这一笔没有写入口：驱动按功能规范 14.6 节忽略绑着的目标照常画。
6. 以域为来源建出的状态由 panfrost 收下：声明转成 `xfb_info`，第一次补丁绘制时按细分输出的图元编一份内部直通几何着色器（[几何着色器编译与直接绘制](../gs-compile/design.md)的 `D3D-GSSO-GS-CSO` 一节），写进缓冲的是域着色器写出的那组输出。运行时传入含 `ds_5_0` 字节码的对象时（第 4 条的第二支）交给驱动的是同一形状的状态。没有壳与域两个阶段的屏（软件档 softpipe）无法创建，创建失败并写原因。
7. `GsSetShader` 记下这个只写流输出的几何着色器对象，并解绑 gallium 的几何着色器阶段。
8. `ShaderSoInit` 初始化着色器对象上的流输出字段；`ShaderNextSoSerial` 给每个只写流输出的几何着色器分配一个全进程唯一的序号。

## D3D-GSSO-SO-VAR 绘制前的顶点着色器变体

### 触发条件

当绘制提交前解析状态时，`ResolveState` 调用 `ShaderResolveStreamOutVs`。没有绑定只写流输出的几何着色器、顶点着色器上也没绑过变体时，该函数第一句就返回。

这一节写以顶点着色器为来源的那一支。绑着域着色器时来源是域，声明不进顶点槽，见 `D3D-GSSO-SO-DECL` 的第 5 条。

### 流程

1. 取出当前绑定的顶点着色器与几何着色器。
2. 顶点着色器上缓存的序号与几何着色器的序号不同时，`ShaderSoVariant` 调用 `CreateStreamOutVariant` 建一份变体：用顶点着色器的 TGSI 加几何着色器的流输出声明。
3. 每个顶点着色器只缓存一份变体。缓存按几何着色器的全进程序号识别，不按对象地址：运行时地址会被复用。
4. 无法创建时改绑普通顶点着色器，这次绘制不写流输出。
5. 旧的变体还绑着时，先换上新的或普通顶点着色器，再删除旧的。
6. 解绑几何着色器后换回普通顶点着色器。`CreateVertexShader` 新建顶点着色器时，清空它缓存的"顶点着色器加流输出"变体。

### 声明里的寄存器号

几何着色器声明里的 `RegisterIndex` 是 D3D 的输出寄存器号。`CreateStreamOutVariant` 按来源阶段（顶点着色器或域着色器）的输出映射表把它换成 TGSI 输出号。找不到对应输出时，说明那一级没写那个寄存器，变体不创建，返回空。

### 光栅化的流

建出的变体都记下 `so_only` 对象的 `RasterizedStream`（`panfrost_gs_set_rasterized_stream`），顶点与域两种来源同一处理。来源阶段只有流 0，取值非 0（1～3 与 `D3D11_SO_NO_RASTERIZED_STREAM`）时没有顶点送去光栅化，由驱动执行；与 vkd3d-proton 在流输出带 `NO_RASTERIZED_STREAM` 时不看来源阶段、一律关掉光栅化的做法相同 `[参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:6066-6069]`。10.x 的建入口没有这个声明，记 0。

## D3D-GSSO-SO-XFB 声明转换与选路

### 触发条件

当 panfrost 收到带 `pipe_stream_output_info` 的顶点或几何着色器状态时，先把声明转成 NIR 的 `xfb_info`；绘制时按选路决定由谁写缓冲。

### 流程

1. `panfrost_xfb_from_decl`（`pan_gs.h`）把声明逐项写进 `nir_shader::xfb_info`，逐项检查；转不了的声明输出一行日志（条目号、字段与取值）并让建状态失败。顶点与几何着色器用同一份转换，步长上限 2048 字节（`PANFROST_XFB_MAX_STRIDE_DWORDS`，D3D11 的 `D3D11_SO_BUFFER_MAX_STRIDE_IN_BYTES`）。
2. 绘制时 `pan_draw_gs_route`（`pan_sidefx.h`）判：几何着色器模拟开着、没有应用几何着色器、顶点着色器带声明且绑着目标时，绑一份内部直通几何着色器。直通几何着色器由顶点着色器的输出生成，带同一份 `xfb_info`，之后与应用的几何着色器走同一条几何链（[几何着色器加流输出](../gs-with-so/design.md)）。
3. 写的是顶点着色器写出的裁剪空间原值：几何链第一步是顶点着色器的软件变体，它的源 NIR 在后处理（视口变换）之前克隆。
4. 几何着色器模拟关着时没有几何链：`panfrost_nir_clone_for_xfb` 克隆出上游 panfrost 的硬件 XFB 程序（`pan_nir_lower_xfb.c` 把 `store_output` 换成全局写），`panfrost_launch_xfb` 按（顶点数，实例数）派发，第 x 个线程写第 x 个顶点，偏移在 CPU 上（`panfrost_streamout_target::offset`）。这一路只有直接绘制：带流输出的间接绘制在 `draw_vbo` 开头回退成直接绘制（`panfrost_draw_indirect_fallback`）。

### 声明被拒

声明超出驱动能力时变体无法创建，条件与原因串见 [reference.md](reference.md)。

## D3D-GSSO-SO-TGT 目标、偏移与 `DrawAuto`

### 目标

1. `SoSetTargets` 按资源建流输出目标，`panfrost_create_stream_output_target` 创建对象并建一块 4 字节的偏移槽（`offset_buf`），`panfrost_set_stream_output_targets` 绑定。
2. 偏移按字节记，不按顶点记。D3D 的偏移是字节，多个缓冲的步长还不同。
3. gallium 的约定照 asahi 的 `agx_set_stream_output_targets`：显式偏移由 CPU 写进偏移槽；偏移为 `-1` 表示接着写，偏移槽保留原值。

### 偏移只有一份

几何着色器模拟开着时，全部流输出都经几何链，偏移只在 GPU 的偏移槽里：pre-GS 读它、按剩余空间截断、写回推进后的值，CPU 不读。几何着色器模拟关着时偏移只在 CPU 的 `offset` 里，由硬件 XFB 一路推进。两份不会同时使用。

### `DrawAuto`

`DrawAuto` 只用 0 号槽的目标。顶点数 = (目标已写到的字节 − 顶点缓冲 0 的偏移) / 顶点缓冲 0 的步长，先按目标末尾夹住，尾数丢掉（算式在 `pan_so_stats.h` 的 `pan_so_drawauto_vertices`）。

- 几何着色器模拟开着：`panfrost_indirect_command` 在本批内存池里分一条间接绘制命令，`csf_emit_drawauto_args` 由命令流读偏移槽、按上面的算式用移位减法算出顶点数写进去，之后与参数缓冲给的间接绘制同一条路。CPU 不等 GPU。目标末尾越过 2^31 字节时命令流的有符号比较不成立，这一笔在 `draw_vbo` 开头回退：读回一次偏移，按 CPU 算的顶点数直接绘制。
- 几何着色器模拟关着：偏移在 CPU 上，`panfrost_drawauto_cpu_count` 直接算，按直接绘制画。
- 补丁拓扑的 `DrawAuto` 用同一个顶点数，再由细分这一路按"顶点数 ÷ 每补丁控制点数"折算补丁数（余数丢掉），见[与几何着色器、流输出的组合](../../../d3d11/tessellation/tess-gs-so/design.md)。

### 写出数与需要数

`SO_STATISTICS` 的两个图元数与两个溢出谓词只有 GPU 一处来源：几何链的 pre-GS 在 GPU 上按流累加写出的图元数、生成的图元数、这条流截断过的次数、任一条流截断过的次数（`panfrost_so_counters`）。查询在 `Begin` 与 `End` 由命令流把计数拷进查询的结果缓冲，`GetData` 等结果缓冲写完后相减。换算是纯函数（`pan_so_stats.h` 的 `pan_so_stats_convert`、`pan_so_stats_any_overflow`，单测 `pan_so_stats_test.c`）：

- 两次查询之间只增不清：32 位累计按无符号回绕相减。
- 按流的溢出判据是写出数追不上需要量、或那条流截断过；任一流的谓词另看跨流的截断次数（`any_overflow`）——别的流截断不算这一条流溢出。

### 同一批次内的写后读

几何链各段派发后不等，只记 `xfb_unsynced`。同一批次的下一个作业（绘制、间接绘制、下一段计算、片元）之前由 `csf_xfb_barrier` 补一次等待与缓存失效。

- 等待等的是端点记分板槽 2 上全部未完成的作业；缓存失效只读缓存，同时清理 LSC。
- 补屏障的范围只限本批次发过这类作业的场合，没有的批次命令流不变。
- 跨批次不需要补：读取方会先把写入方的批次提交掉。

## 依赖的原因

- 依赖 D3D 运行时给出声明与目标（外部组件的文档见 [D3D 运行时](../../../external/d3d-runtime/README.md)，无文档号）：声明只能来自 `CreateGeometryShaderWithStreamOutput`，目标只能来自 `SoSetTargets`；缺了这两项，驱动没有可翻译的输入。
- 依赖 panfrost 的批内存池与命令流（`D3D-GAL-PANF`）：`DrawAuto` 的间接绘制命令放在批内存池里，由命令流写、由绘制读。
- 依赖 kmod 的提交与栅栏（提交 `UMC-KMOD-SUB`，栅栏 `UMC-KMOD-SYNC`）：流输出作业要随批次提交，`GetData` 读回前要让写者批次完成。
- 被[几何着色器加流输出](../gs-with-so/README.md)（`D3D-GSSO-GSSO`）依赖：几何链写本模块创建的目标与偏移槽。
- 被[带索引、实例化与 DrawAuto](../indexed-instanced/README.md)（`D3D-GSSO-INST`）依赖：`DrawAuto` 的顶点数取本模块的偏移槽。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只写流输出的几何着色器不进 gallium 的几何着色器阶段 | D3D 的语义是几何着色器直通，流输出写的是几何阶段之前最后一级的输出；没有绑定域着色器时那一级是顶点着色器，panfrost 本来就有顶点着色器流输出。因此把声明挂到顶点着色器上。 | 建一个空几何着色器再转发 | `Shader.cpp` 的 `CreateGeometryShaderWithStreamOutput` |
| 绑着域着色器时以域为来源，声明不进顶点槽 | 绑着域着色器时几何阶段之前最后一级是域：域写不出顶点着色器的输出，声明里的寄存器号也对不上顶点着色器的输出映射表。因此用域自己的 TGSI 加这份声明建一份状态绑进几何槽，由驱动按细分输出的图元编内部直通几何着色器。 | 仍把声明挂到顶点着色器上 | `TessShaderPolicy.h` 的 `SoPassthroughFeed`；`Shader.cpp` 的 `CreateStreamOutVariant` |
| "顶点着色器加流输出"变体在绘制前按需创建，每个顶点着色器缓存一份 | 运行时先绑几何着色器还是先绑顶点着色器不固定。缓存按全进程序号识别几何着色器，对象地址会被复用。 | 每次绘制重建 | `Shader.cpp` 的 `ShaderResolveStreamOutVs` |
| 流输出一律经几何链，没有几何着色器时绑内部直通几何着色器 | 照 asahi 的 `agx_needs_passthrough_gs`：截断、偏移与计数只有几何链一套实现，带索引、条带、图元重启与间接绘制都在 GPU 上处理，CPU 不读索引、不读回偏移。 | 顶点着色器路径另用 CPU 拆表与 CPU 偏移 | `pan_sidefx.h` 的 `pan_draw_gs_route` |
| 偏移只有 GPU 上的偏移槽一份 | 写多少只有 pre-GS 在 GPU 上知道；一份偏移不需要两路之间互相读回。 | CPU 与 GPU 两份 | `pan_context.h` 的 `panfrost_streamout_target` |
| 声明用到的缓冲槽没有绑定目标时按已满的缓冲处理 | D3D 对没绑的槽不写、照常光栅化；按满缓冲处理时 pre-GS 照记需要数，`SO_STATISTICS` 的 PrimitiveStorageNeeded 正确。 | 整次不写 | `pan_gs.c` 的 `panfrost_gs_plan_upload` |
| `DrawAuto` 的顶点数由命令流算，写成一条间接绘制命令 | 偏移在 GPU 上，命令流读它算出顶点数，CPU 不等 GPU。 | CPU 读回偏移再直接绘制 | `pan_csf.c` 的 `csf_emit_drawauto_args` |
| 屏障按"下一个作业"补，不按资源判断 | 按资源判断要靠描述符重发时记读，绑定不变时不会重发，会遗漏。因此下一个作业之前统一补一次，代价是这次绘制的光栅化也要等它的流输出作业。 | 按缓冲判断谁读了它 | `pan_csf.c` 的 `csf_xfb_barrier` |
| blitter 画之前存下当前流输出目标，画完按原偏移接着写 | 清屏采用 blitter。收尾时按"存了 0 个目标"恢复等于解绑流输出目标，随后的绘制一个字节也不写。 | 沿用存 0 个目标的收尾 | `pan_blit.c` 的流输出存取 |

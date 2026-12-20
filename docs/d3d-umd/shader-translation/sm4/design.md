# 着色器模型 4.0 与 4.1 的设计

本文件写着色器模型 4.0 与 4.1 翻译的工作原理、流程、并发规则与设计选择。

## 概述

D3D 的字节码不直接编成 Mali 指令，中间经 TGSI 与 NIR 两次换算。前端把 D3D 的寄存器、寻址和流控翻译成 TGSI；`tgsi_to_nir` 补上前端会发出而 mesa 上游没有的形式。

| 环节 | 输入 | 输出 | 失败时 |
|---|---|---|---|
| 前端翻译 | 字节码的 DWORD 数组 | TGSI 令牌 | 记下原因，返回空令牌 |
| `tgsi_to_nir` | TGSI 令牌 | NIR | 记下原因，返回空指针 |
| panfrost | NIR | Mali 指令 | pipe 着色器句柄为空 |

一次翻译共用三个结构：

- `struct Shader_parser`（`ShaderParse.c`）：字节码指针、当前游标、头部（阶段、主版本、次版本、总长）和第一条失败原因。
- `struct Shader_opcode`（`ShaderParse.h`）：一条指令的解析结果，含操作码编号、目的与源操作数、声明字段和 `unsupported` 标志。
- `struct Shader_xlate`（`ShaderTGSI_priv.h`）：一次翻译的状态，含 `ureg` 程序、临时寄存器表、可索引临时的数组起点表、输入与输出寄存器表、资源与采样器表、标号与调用表、几何着色器的顶点数和深度、覆盖输出。

各微模块的配合顺序：`FETCH` 定出每条指令的边界，`OPTAB` 按编号查表得到操作码的名字与操作数个数，`CTRL` 读控制位与声明字段，`PARSE` 拆出每个操作数；`DECL` 与 `REGS` 按声明建寄存器；`OPER` 把操作数换成 `ureg` 寄存器；`ALU`、`TEX` 与 `FLOW` 发出 TGSI；`ENTRY` 提供令牌并建 pipe 着色器；`NTEX`、`NINP` 与 `FLOW` 的 NIR 部分把 TGSI 落成 NIR；`FAIL` 在任一环节失败时记录原因并落盘。

依赖的原因：

- 依赖 `D3D-LOAD-DEV`：DDI 入口在设备与上下文创建之后才会被调用。没有上下文时翻译入口无法运行，也无法在开发板上验证。
- 依赖 `D3D-GAL-PANF`：`pipe->create_vs_state`、`create_fs_state` 和 `create_gs_state` 由 Gallium 后端提供。这三个钩子无法获得句柄时，翻译结果没有接收方，也无法在开发板上验证。
- 依赖 `UMC-CC-COMP`：NIR 之后要由 Mali 编译器编成指令。编译器没有完成时开发板画不出内容，翻译结果无法在开发板上验证。
- 依赖 `D3D-PIPE-STATE`：开发板上的判据是绘制结果。绑定输入布局与输出合并状态由它提供，缺它无法用绘制验证 4.x 的翻译。
- 依赖 `D3D-GSSO-GS`：`create_gs_state` 钩子只在几何着色器支持打开时才填。钩子为空时 `CreateGeometryShader` 直接返回错误，几何着色器的翻译无法在开发板上验证。

## D3D-SHD-SM4-FETCH 取指与长度

### 触发条件

前端每次翻译从 `Shader_parse_init` 读头部开始，之后每轮循环调用 `Shader_parse_opcode` 取一条指令。

### 流程

1. `Shader_parse_init` 从第一个 DWORD 解出阶段、主版本和次版本，从第二个 DWORD 解出以 DWORD 计的总长。`shader_stage_name` 把阶段换成日志里写的名字。
2. `Shader_parse_opcode` 解出操作码编号和这条指令的长度。长度为 0 或超过剩余长度时记下原因，把游标放到末尾。
3. 一条指令读完后，游标不等于这条指令的末尾时，说明操作数形状未读懂，记下 `instruction form not understood by the parser` 并返回错误。
4. 每条失败原因经 `shader_parse_error` 写入 `struct Shader_parser`，已有原因时直接返回：一次翻译只留第一条。

### 约束

- 对 4.0 与 4.1 的操作码，本项目把坏输入的处理从断言改为返回错误，已支持的操作码与字段没有变化 `[SDK: um/d3d11TokenizedProgramFormat.hpp:135-414]`。

## D3D-SHD-SM4-OPTAB 操作码表与查表

### 触发条件

`Shader_parse_opcode` 解出操作码编号之后，按编号查操作码表 `opcode_info`。

### 流程

1. 表按 `D3D10_SB_OPCODE_TYPE` 的下标列满 `D3D10_SB_NUM_OPCODES` 项，每项记录名字、目的个数、源个数、标志和错误原因。编译期用 `static_assert` 核对表长与 WDK 头里的操作码编号，表项与头文件不一致时编译失败。
2. 编号超出表尾、表项没有名字、目的超过 2 个或源超过 5 个时，记下包含操作码名字与编号的原因，游标按长度前进，这条不翻译。
3. 表项标了错误原因的直接返回错误并跳过。5.0、11.1 与 WDDM 1.3 的表项属于[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`）。

### 约束

- 保留项 `reserved0`（编号 107）在解析时只写原因、按长度跳过，不置 `unsupported`。翻译层随后按 `opcode_xlate` 表返回错误。

## D3D-SHD-SM4-CTRL 控制位与声明字段

### 触发条件

表项通过查表校验后，`Shader_parse_opcode` 按表项的标志与个数读这条指令剩下的字段。

### 流程

1. 按表项的标志读第一条指令第一个 DWORD 里的控制位：饱和、判零、`resinfo` 返回类型、指令返回类型或声明类的专用字段。
2. 没有标志的指令若 23:11 位非零，输出一行警告，仍然按表翻译。
3. 按表项的目的个数与源个数逐个填充目的与源操作数，再读扩展操作码记号与声明的尾部字段；每个操作数的拆法见 `D3D-SHD-SM4-PARSE`。

### 约束

- `samplepos` 的源是资源时，编译器在操作数之后多写一个值为 0 的 DWORD。`Shader_parse_opcode` 只在恰好多一个时消耗它，别的形状判为未读懂并返回错误。

## D3D-SHD-SM4-PARSE 操作数解析

### 触发条件

`Shader_parse_opcode` 每读到一条指令，按表里的目的个数与源个数逐个解析操作数。

### 流程

1. `parse_operand` 从操作数 token 解出类型、分量个数、4 分量选择方式、是否包含扩展记号和下标维数。
2. 下标维数 0、1、2 分别记下；3 维返回错误。
3. `parse_operand_index` 按每一维的下标表示取值。`parse_index` 支持立即数 32 位、相对、立即数加相对三种。
4. 64 位下标表示没有实现。它只在 4.x 的少数 64 位形式中出现，本项目的指令组不使用，遇到时返回错误。
5. `parse_relative_operand` 要求相对下标本身是"取一个分量"的 4 分量操作数，且索引表示是立即数；包含扩展记号、分量数不符、索引表示不符或类型是 `immediate32` 时返回错误。
6. `check_operand` 检查操作数类型编号不超过 `D3D11_SB_OPERAND_TYPE_CYCLE_COUNTER`，并检查每维的下标表示。
7. `operand_type_is_zero_component` 列出允许 0 分量的类型：资源、采样器、标号、光栅器等。其他类型使用 0 分量时是坏输入，返回错误。
8. 源操作数按选择方式填四个分量来源：swizzle 模式逐个取；select-1 模式四个同值；掩码为 0 且类型是立即数时按 x、y、z、w；1 分量按 x。
9. 类型是 `immediate32` 时按分量个数读 1 或 4 个 DWORD。读 1 个时四个分量取同一个值。
10. 包含扩展记号的操作数再读一个 DWORD，取最小精度和取负、取绝对值修饰。目的操作数上的取负或取绝对值不合规时输出一行警告，按原样继续。
11. `check_resource_dimension` 与 `check_resource_return_types` 校验声明里的维度与返回类型，保留值返回错误。
12. `Shader_opcode_free` 释放立即数常量缓冲声明复制出来的数据。

### 约束

- 每个操作数的解析失败都只写第一条原因：`shader_parse_error` 在已有原因时直接返回。
- 截断的立即数常量缓冲声明、无法识别的 customdata 类别和越过指令末尾的读取都返回错误，不越界读。

## D3D-SHD-SM4-REGS 寄存器与语义映射

### 触发条件

`DECL` 的声明分支调用这里的函数，把 D3D 的寄存器号和系统值名换成 `ureg` 的寄存器。

### 换算

| D3D 寄存器 | TGSI 里是什么 | 代码 |
|---|---|---|
| `v#`（顶点着色器输入） | `ureg_DECL_vs_input` 的输入寄存器 | `dcl_vs_input` |
| `v[vertex][#]`（几何着色器输入） | 一个二维输入寄存器：第二维是寄存器号，第一维是顶点号 | `dcl_gs_input` |
| `vPrim` | 系统值 `TGSI_SEMANTIC_PRIMID` | `dcl_gs_input` |
| `sgv`、`siv` 的系统值名 | 按 `translate_system_name` 换成 TGSI 语义 | `dcl_sgv_input`、`dcl_siv_input` |
| `o#`（非像素阶段） | `TGSI_SEMANTIC_GENERIC` 输出 | `dcl_base_output` |
| `o#`（像素阶段） | `TGSI_SEMANTIC_COLOR` 输出 | `dcl_base_output` |

### 流程

1. `dcl_base_input` 把寄存器按 D3D 寄存器号存进 `sx->inputs[]`，同时记下写掩码和系统值名。
2. 同一寄存器被声明两次时，先把前一份移进临时寄存器，再把新的一份按写掩码并进去，标记为合并。两个声明若直接覆盖，后一份会丢弃前一份的分量。
3. `swizzle_reg` 按写掩码提供分量来源；标量的系统值（顶点号、实例号、采样号等）固定取 `.x`。
4. 像素着色器的输入用 `ureg_DECL_fs_input_centroid` 声明，插值模式与插值位置分开提供。`translate_interpolation` 提供模式，`translate_interp_location` 提供位置：`centroid` 与 `sample` 是 4.1 的位置，缺省是像素中心。
5. `dcl_ps_sgv_input` 声明 `SV_Position` 时设置两个像素坐标约定：原点在左上、像素中心在半整数。
6. `dcl_ps_siv_input` 声明 `SV_Position` 时补一次倒数运算：D3D 约定第 4 分量是 1/w 的倒数，Gallium 只提供插值后的 1/w。声明 `SV_RenderTargetArrayIndex` 与 `SV_ViewportArrayIndex` 时把输入按 `.x` 广播：TGSI 的 `LAYER` 与 `VIEWPORT_INDEX` 输入只有 `.x` 有值，D3D 却可以把它们放在 `v#` 的任一分量（例如 `v1.z`）；寄存器没有别的分量先声明时，不广播就会读成 `IN[n].z`。顶点号、实例号、采样号与图元号是 TGSI 系统值，`tgsi_to_nir` 把值复制到四个分量，读哪个分量都对。
7. `dcl_ps_sgv_input` 声明 `SV_IsFrontFace` 时用一条比较把 Gallium 的正反面换成 D3D 的 0 与 −1。
8. `SV_SampleIndex` 在 TGSI 里是系统值 `TGSI_SEMANTIC_SAMPLEID`，不是像素输入。后端按用了采样号打开逐采样着色。
9. `dcl_ps_sgv_input` 声明 `SV_PrimitiveID` 时声明成系统值 `TGSI_SEMANTIC_PRIMID`，`tgsi_to_nir` 落成 `load_primitive_id`。panfrost 的片元着色器从 57 号预载寄存器取图元号，值由 tiler 装：没有前一段写号时是 tiler 自己的图元计数；曲面细分的域或几何着色器把号写进位置流时，tiler 改装写进的号。当声明成像素输入时，`tgsi_to_nir` 落成 `VARYING_SLOT_PRIMITIVE_ID` 的 varying 读，而位置流里的号不进 varying 缓冲，读到的是没有阶段写的槽：开发板实测曲面细分后补丁 1 的像素读到的图元号是 0。
10. 顶点、几何与域着色器输出的裁剪距离与消隐距离不按寄存器声明：声明只记进输出一侧的排布（`struct Shader_clip_cull`），写入按排布的合并编号换算；读距离的阶段把距离寄存器当普通的 `GENERIC[#]` 输入读。见下面的"裁剪距离与消隐距离"。
11. `is_depth_output_type` 与 `get_sample_mask` 供 `DECL` 的深度输出和覆盖输入使用。

### 裁剪距离与消隐距离

- D3D 的 `SV_ClipDistance` 与 `SV_CullDistance` 合计至多 8 个分量、占至多两个输出寄存器（`D3D11_CLIP_OR_CULL_DISTANCE_COUNT` 为 8，`D3D11_CLIP_OR_CULL_DISTANCE_ELEMENT_COUNT` 为 2）`[SDK: um/d3d11.h:366-368]`。一个寄存器可以分几条声明：`float2` 的 `SV_ClipDistance0`、`float` 的 `SV_ClipDistance1` 与 `SV_CullDistance0`，`fxc` 排成 `o2.xy`、`o2.z`、`o2.w` 三条 `dcl_output_siv`。
- 合并编号：gallium 要求裁剪距离在前、消隐距离接在后，TGSI 的 `CLIPDIST[0]`、`CLIPDIST[1]` 依次放合并编号 0～3、4～7，`TGSI_PROPERTY_NUM_CLIPDIST_ENABLED` 与 `TGSI_PROPERTY_NUM_CULLDIST_ENABLED` 是两者的分量个数。翻译器按（D3D 寄存器号，分量）的次序先给全部裁剪分量编号，再给全部消隐分量编号。D3D11.3 功能规范第 15.4.3 节只规定合计至多 8 个分量、2 个寄存器，没有规定两者在寄存器里的先后 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13381-13390]`，消隐距离排在裁剪距离之前（例如 `o1.x` 为 `SV_CullDistance0`、`o2.x` 为 `SV_ClipDistance0`，或同一寄存器 `.x` 消隐、`.y` 裁剪）时两个个数仍正确。dxbc-spirv 同样把裁剪、消隐分开编成两个数组，按签名定位 `[参考: ext-src/dxbc-spirv/dxbc/dxbc_io_map.cpp:943-1010]`；DDI 的签名条目没有语义下标，只有寄存器与分量 `[SDK: um/d3d10umddi.h:747-752]`，所以这里按寄存器与分量排。
- 排布只在输出一侧，只给光栅化器用，不跨阶段传。来源：有 DDI 签名时取签名——顶点、几何着色器的 `D3D10DDIARG_STAGE_IO_SIGNATURES` 的输出段（11.x 入口把 `D3D11_1DDIARG_SIGNATURE_ENTRY2` 转成 10.x 形状后走同一入口），域着色器的三段签名的输出段。签名可以包含当前字节码没声明的距离（`d3d10umddi.h` 的注释），`NUM_CLIPDIST_ENABLED` 与 `NUM_CULLDIST_ENABLED` 按签名的个数写。10.x 与 11.x 的顶点、几何（含带流输出的）、像素着色器入口都传签名。没有签名时（手写字节码的单测）取字节码的声明，第一次写距离时定下。
- 写：输出寄存器带距离分量时，这条指令的目的先写进临时寄存器，指令收尾时逐分量搬到 `CLIPDIST` 的合并编号上；寄存器里不是距离的分量搬到它自己的输出。`CLIPDIST` 输出在第一次写距离时（或翻译结束时）声明，同时写两个个数属性。
- 流输出：`CLIPDIST` 按合并编号跨寄存器压紧，它的分量不对应 D3D 寄存器的分量，因此不进输出映射表。顶点、几何与域着色器把距离寄存器另写一份到 `GENERIC[r]`（阶段之间按寄存器号对接的另写份），这份在声明距离时就声明并进输出映射表，保持 D3D 的寄存器布局；流输出按寄存器与分量取值时读的是它。例如 `o1.x` 剔除、`o2.x` 裁剪时合并数组是 `[o2.x, o1.x]`，流输出 `o2.x` 读 `GENERIC[2].x`。光栅化变体删去片段着色器不读的另写份，带流输出的变体（硬件 XFB、几何链与细分的软件变体）不删。
- 读（几何、外壳、域与像素着色器，同一条规则）：距离输入声明成普通输入 `GENERIC[#]`，读的是上游按寄存器号另写的那一份，不经合并编号，也不用读者自己的输入签名。几何着色器的 `dcl_input_siv v[n][#], clip_distance | cull_distance` 与不带名字的 `dcl_input v[n][#]` 同一处声明（`dcl_gs_generic_input`；fxc 编出的 `gs_5_0` 用后一种）；外壳与域的控制点输入按签名或 `dcl_input_siv` 的距离名字落成 `GENERIC[#]`（`ShaderTGSI_hs.c` 的 `hs_sig_semantic`）；像素着色器的 `dcl_input_ps_siv v#, clip_distance | cull_distance` 落成 `GENERIC[#]`，插值照声明。距离寄存器可以带相对下标读。理由：阶段之间按寄存器号直接对接，`o3` 写的值就是下一阶段 `v3` 读到的值，下一阶段可以只声明一部分元素与分量 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:1567-1580，4.4.3.2 节]`；像素着色器的输入签名可以只含上游距离寄存器中的一部分（例如只声明 `SV_ClipDistance1`），按它求的合并编号就与上游对不上。WARP 上的 `fl11probe -opt -only opt_clip_ps_partial` 与 `-only opt_clip_gs_read` 核过像素与几何着色器的这类签名都能建管线、读到上游同号寄存器的值（电脑实测；本机没有 D3D11 调试层，`d3d11_3SDKLayers.dll` 不在，调试层是否对这些签名报链接错误没有核）。上游的另写份在光栅化变体里按片段着色器读的 `GENERIC` 保留；接外壳与几何着色器的软件变体全部保留。
- 回错：输出一侧第三个寄存器出现时写 `output clip/cull distance in a third register (<n>, component mask 0x<m>)`；签名里没有的距离写 `... is not in the output layout (absent from the DDI signature)`；没有签名时在第一次写之后才声明的距离写 `... (declared after the first read or write)`；同一分量既是裁剪又是消隐时写原因。整条着色器作废。
- 外壳与域：外壳的控制点输入与控制点输出、域的控制点输入里的距离寄存器都是普通的 `GENERIC[#]`，外壳把它按寄存器号交给域，隐式直通按寄存器搬；合并编号的 `CLIPDIST` 只在域的输出一侧。fxc 的 `hs_5_0`、`ds_5_0` 只接受 `SV_ClipDistance0`（下标 1 报 `X4502: Legal indices are in [0,0]`，电脑实测），见[视口与渲染目标索引 › 测试](../../../d3d11/optional/vp-rt-index/testing.md)的 `opt_clip_tess_cp`。
- TGSI 转 NIR 由 `tgsi_to_nir` 直接做：`NUM_CLIPDIST_ENABLED` 与 `NUM_CULLDIST_ENABLED` 分别填 `clip_distance_array_size` 与 `cull_distance_array_size`，`CLIPDIST` 输出的写掩码按两者之和存下全部分量。不写剔除距离的着色器（属性缺省 0）转出的 NIR 与只认裁剪个数的旧实现逐字节相同。panfrost 不再改写 TGSI（早期"把裁剪个数换成两者之和再转、转完改回"的绕法已删）。
- 裁剪在 panfrost 的片段着色器里做：Mali 没有裁剪距离的硬件裁剪，片段着色器按插值后的裁剪距离丢弃小于 0 的片元（`nir_lower_clip_fs`）。D3D10/11 的光栅状态没有裁剪距离的打开位，`Rasterizer.cpp` 的 `clip_plane_enable` 填 0；光栅状态一位都没打开时，光栅化前的最后一个阶段写的裁剪距离全部生效（`pan_context.h` 的 `pan_fs_clip_plane_enable`，与 gallium draw 模块 `draw_cliptest_tmp.h` 的规则相同）。D3D9 的 `D3DRS_CLIPPLANEENABLE` 不为 0，照旧按打开位裁。片段着色器读了裁剪距离的固定槽，读普通 varying 改经描述符，与写裁剪距离的顶点程序槽号对齐，见[视口与渲染目标索引 › vary 缓冲的槽](../../../d3d11/optional/vp-rt-index/design.md)。
- 消隐距离的规则：某个消隐距离在图元的全部顶点上都小于 0 时整个图元丢掉；有一个顶点不小于 0 就照画，不按插值裁；NaN 按"在外"算。原文："Primitives will be completely discarded if the plane distance(s) for all of the vertices in the primitive are < 0. … If a vertex has a cull distance of NaN, that vertex counts as "out" (as if it is < 0)." `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13363-13379]`（第 15.4.2 节）；多个消隐距离时任一个把图元判掉就丢掉，消隐处理在裁剪距离之前 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13381-13391]`（第 15.4.3 节）。像素着色器可以读消隐距离，读到的是插值后的原值 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13392-13394]`。
- 消隐在 panfrost 的片段着色器里做（Mali 没有按距离剔除图元的硬件，片段着色器也读不到别的顶点的值）：光栅化的程序另写每个消隐距离的"在内"插值量（不小于 0 为 1.0，否则 0.0），片段着色器按"插值量为 0 且屏幕空间两个方向的导数都为 0"丢弃片元。插值量处处为 0 等价于全部顶点都在外；有正有负的图元只在边上为 0、那里导数不为 0。做法照 asahi 的 `agx_nir_lower_cull_distance.c` 与 PanVK 的 `panvk_clip_cull.c`。槽位与两侧对齐见[视口与渲染目标索引 › 剔除距离](../../../d3d11/optional/vp-rt-index/design.md)。选片段着色器而不选几何链的理由：几何链（poly 的计算程序）只在绑了几何着色器或细分接流输出时才走，为消隐距离给普通绘制换成几何链要多一趟计算派发与输出缓冲；片段着色器一侧只多两个固定槽与几条指令，每次绘制都在。

### 约束

- `translate_system_name` 只识别表内的系统值名，别的名字记下 `unsupported system-value name`，整条着色器作废。

## D3D-SHD-SM4-DECL 声明与输出映射

### 触发条件

`Shader_tgsi_translate` 的循环读到 `DCL_` 开头的操作码，或读到立即数常量缓冲声明（`customdata`）时，进入本节分支。

### 映射

| 声明 | 建出的 TGSI 寄存器 | 代码 |
|---|---|---|
| `dcl_temps` | 从 `sx->declared_temps` 起连续声明，起点记在 `sx->temp_offset`，个数记在 `sx->num_temps`；各次声明的累加超过 4096 时回错写两个数 | `Shader_tgsi_translate` 的 `DCL_TEMPS` 分支 |
| `dcl_indexable_temp` | 一个数组临时；数组的起点记在 `indexable_temp_offsets`、元素个数记在 `indexable_temp_counts`，每个元素的偏移记在 `temps` | `Shader_tgsi_translate` 的 `DCL_INDEXABLE_TEMP` 分支 |
| `dcl_cb cb#[n]` | 二维常量寄存器：第一维是槽，第二维是序号；`n` 为 0 时按 4096 个声明 | `Shader_tgsi_translate` 的 `DCL_CONSTANT_BUFFER` 分支 |
| `icb[n]` | 立即数块，经 `ureg_DECL_immediate_block_uint` 把整块立即数声明为 `TGSI_FILE_IMMEDIATE`；块超过 4096 个 vec4 时回错写大小 | `Shader_tgsi_translate` 的 `CUSTOMDATA` 分支 |
| `dcl_resource t#` | 采样视图 `ureg_DECL_sampler_view`，包含维度与四个分量的返回类型 | `Shader_tgsi_translate` 的 `DCL_RESOURCE` 分支 |
| `dcl_sampler s#` | `ureg_DECL_sampler` | `Shader_tgsi_translate` 的 `DCL_SAMPLER` 分支 |
| `oDepth` | `POSITION` 输出的 `.z` | `Shader_tgsi_translate` 的 `DCL_OUTPUT` 分支 |
| `oMask`（4.1） | `TGSI_SEMANTIC_SAMPLEMASK` 的 `.x` | `Shader_tgsi_translate` 的 `DCL_OUTPUT` 分支 |
| `oStencilRef`（5.0） | `TGSI_SEMANTIC_STENCIL` 的 `.y`（`tgsi_to_nir` 取这个输出的第 1 个分量） | `Shader_tgsi_translate` 的 `DCL_OUTPUT` 分支 |
| `rasterizer`（4.1） | 常量缓冲槽 15 的 `[0].x` | `raster_sample_count` |

### 流程

1. 资源声明的维度按 `translate_resource_dimension` 换成 TGSI 纹理目标，四个分量的返回类型按 `trans_dcl_ret_type` 换成 TGSI 返回类型。
2. 返回类型 `mixed` 在 TGSI 里没有对应项，按浮点计算并输出一行警告。
3. `dcl_index_range` 与 `dcl_global_flags` 在翻译表里标成不支持，但 `Shader_tgsi_translate` 有专门的分支。4.0 与 4.1 的字节码执行到这两个分支时不发出 TGSI 指令，因此这两条不返回错误。
4. `dcl_global_flags` 的 8 个位都在解析时拆出并存下，4.x 的翻译不使用它们。着色器模型 5.0 用其中的一项，见[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`）。
5. 像素阶段以外的输出声明填输出映射表：表里第 n 项记下这个 TGSI 输出对应的 D3D 输出寄存器号。流输出按它把 D3D 寄存器号换成 TGSI 输出号。
6. 几何着色器声明把图元信息作为 TGSI 属性传入后端：输入图元类型决定顶点数，取 1、2、3、4 或 6；输出图元拓扑和最大输出顶点数各写一条属性。
7. `declare_vertices_in` 核对第二次声明的顶点数与第一次相同。
8. 可索引临时的数组号超过 `ureg` 登记的上限时无法获得数组号，记下 `more than 256 indexable temp arrays` 并落盘，不让它静默通过。`ureg` 只登记前 256 个数组 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/tgsi_ureg.c:90]`。

### 约束

- 像素阶段以外的深度输出与覆盖掩码只声明一次；第二次声明深度输出时记下互斥的原因。
- 各声明的寄存器号（输入、输出、资源、采样器、常量缓冲槽、可索引临时的数组号）按容量核对，超出时写寄存器类型、下标与上限回错，不靠断言（发布构建里断言不生效）。
- 几何着色器的三条专用声明（输入图元、输出拓扑、最多输出顶点数）出现在别的阶段时回错；输入图元是补丁（SM5 的 `patch1`～`patch32`）或输出拓扑不认识时回错，原因写取值（例如 `geometry shader input primitive 10 is not translated (patch inputs are not supported)`）。运行时可以交来合法的补丁输入几何着色器，这几处若用断言会结束宿主进程，因此用回错。
- 常量缓冲的相对读 `cb#[r.c + n]` 的立即数部分 n 不小于 4096（`SHADER_MAX_CONSTS`）时回错，原因含 n。
- 着色器模型 5.0 的保守深度输出 `oDepthGE` 与 `oDepthLE` 和 `oDepth` 共用同一个 `.z`，三者互斥的检查见[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`）。
- 计算阶段的输入声明形式属于着色器模型 5.0，本模块不在像素、顶点和几何三个阶段之外放行别的阶段，见[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`）。

## D3D-SHD-SM4-OPER 操作数与寻址

### 触发条件

`ALU`、`TEX` 与 `FLOW` 每发一条 TGSI 指令前，调用 `translate_dst_operand` 与 `translate_src_operand` 换算操作数。

### 支持范围

| 寻址 | 支持的操作数 | 代码 |
|---|---|---|
| 立即数下标 | 全部操作数 | `translate_operand`、`translate_src_operand` |
| 相对下标 | 临时寄存器、可索引临时、输入 | `translate_relative_operand`、`translate_input_indirect` |
| 立即数加相对 | 相对下标的三类，另加输出寄存器 | `translate_operand`、`translate_src_operand` |

### 流程

1. `translate_operand` 按类型取目的寄存器：临时寄存器用 `temp_offset` 加序号；输出寄存器用声明时存下的那份；`vPrim` 用系统值。寄存器号在发布构建里核对：`r#` 要小于最近一条 `dcl_temps` 的个数，`x#` 的数组要已声明、立即数元素号要小于声明的个数，`o#`、`v#` 要小于 32；超出时写寄存器类型、下标与上限，改用一个临时寄存器让翻译走完，整条着色器作废。
2. 三个标量输出（`oDepth` 一族、`oMask`、`oStencilRef`）是 1 分量寄存器，任何算术指令都可以写它们，写入的是运算结果的 x 分量（fxc 对 `return a / b;` 直接发 `div oDepth, r.z, r.w`）。`translate_dst_operand` 把目的换成一个临时寄存器的 `.x`（带原指令的饱和），指令收尾时 `flush_pending_outputs` 把它搬到输出带写掩码的分量（`POSITION.z`、`SAMPLEMASK.x`、`STENCIL.y`）。4.x 的专门分支（`exp`、`sqrt`、`ftoi`、`ftou`、`sincos`、`udiv`、`imul`、`umul`）、按表翻的指令与 5.0 的分派都经这一处，没有按指令写的特例。对应的 `dcl_output` 没建立有效寄存器时记下原因并改用临时寄存器；原样返回空寄存器会在 `ureg` 的断言处终止进程。
3. `translate_dst_operand` 对可索引临时改用数组偏移，其余由 `translate_operand` 处理，最后写入写掩码与饱和位。
4. `translate_src_operand` 按类型取源寄存器：输入、可索引临时、立即数、采样器、资源、常量缓冲、立即数常量缓冲和 `vPrim`；其余类型先由 `translate_operand` 处理，再转成源。
5. 常量缓冲用二维寄存器：第一维是槽，第二维是序号；第二维可以是相对下标。
6. 立即数常量缓冲的相对读把偏移加在 `sx->imms` 的序号上，再挂相对寄存器。
7. `translate_indexable_temp` 的下标是二维的：第一维用立即数选数组，第二维可以是相对下标。
8. 输入按相对下标读时，`translate_input_indirect` 先检查 `base` 到最后一个已声明输入是否连续。TGSI 的输入号按声明顺序编，不连续会读到别的寄存器，因此不连续直接返回错误。
9. 几何着色器按 `v[vertex][#]` 读输入时，先检查该寄存器确实是逐顶点输入。未声明的输入在 TGSI 里是空寄存器，直接组装二维寄存器会在 `ureg` 的断言处终止进程。
10. 源操作数的 swizzle、取负和取绝对值在取到寄存器后逐个按原样写入。

### 约束

- `translate_relative_operand` 只接受临时寄存器、可索引临时和 `vPrim` 三种作为相对下标的寄存器。其余类型记下 `unsupported relative-address operand type`，整条着色器作废。
- 一个着色器最多 4096 个可索引临时项，数组个数受 `ureg` 的 256 个上限约束，见 `D3D-SHD-SM4-DECL`。

## D3D-SHD-SM4-ALU 指令分派与展开

### 触发条件

`Shader_tgsi_translate` 的循环按操作码编号查翻译表 `opcode_xlate`，再按编号分派。

### 表的分法

| 类别 | 条数 | 怎么翻译 |
|---|---|---|
| 一条对一条 | 57 | 查表直接发对应的 TGSI 指令，源与目的按表里的类型标记换算 |
| 展开 | 52 | 一个分支发多条 TGSI 指令，例如 `sincos` 发 8 条标量指令 |
| 返回错误 | 1 | `reserved0` 没有对应的翻译，整条着色器作废 |
| 忽略 | 2 | `dcl_index_range` 与 `dcl_global_flags` 的分支不发出 TGSI 指令 |

### 流程

1. 表里的 `TGSI_EXPAND` 与 `TGSI_LOG_UNSUPPORTED` 是表用的标记，不是 TGSI 操作码。
2. 一条对一条的指令经默认分支翻译：先换算全部目的与源操作数，再用 `ureg_insn` 发出表里那条 TGSI 指令。
3. `exp`、`sqrt`、`rsq` 和 `log` 用 `expand_unary_to_scalarf` 按分量展开成标量指令。
4. `imul` 与 `umul` 按两个目的分别发高位乘法和低 32 位乘法；`udiv` 发商与余数两条。
5. `sincos` 先把源存进临时寄存器，再对两个目的各发四条标量正弦或余弦。
6. 浮点转整数先把结果计算成 32 位，再夹到 D3D 要求的范围：`ftoi` 只夹上界，`ftou` 两头都夹，NaN 落 0。D3D 要求越界时取可表示的最值，TGSI 的 `f2i` 与 `f2u` 对越界值没有定义。
7. 写目的为深度输出或覆盖掩码的指令只对 `mov` 有效；其他操作码记一次警告，仍按表翻译。
8. 像素与顶点之外的阶段用 `dcl_output` 的序号换算目的寄存器，见 `D3D-SHD-SM4-DECL`。

### 约束

- `opcode_xlate` 表只填到 4.1，共 112 项，即编号 0 到 111 的操作码。编号更大的操作码不进这张表，由 5.0 的分派入口处理，见[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`）。

## D3D-SHD-SM4-TEX 采样与取数指令

### 触发条件

读到 `sample` 一族、`ld`、`ld_ms`、`resinfo` 和 4.1 的 `lod`、`gather4`、`sampleinfo`、`samplepos` 时进入本节分支。

### 流程

1. 采样视图与采样器是两个独立的操作数。资源的 swizzle 作用在结果上，不作用在坐标上。
2. `sample_ureg_emit` 发纹理指令。有 `aoffimmi` 时，把 u、v、w 偏移建成一个三分量立即数，作为纹理偏移一起发出。
3. `sample`、`sample_c`、`sample_c_lz`、`sample_l`、`sample_d` 和 `sample_b` 的坐标、视图、采样器之外，第 4 或第 5 个源提供偏移、比较值、层次或导数。
4. `ld` 与 `ld_ms` 用整数坐标取数；`ld_ms` 保留采样号，TGSI 用 `SAMPLE_I_MS`。采样号原先被丢弃，多重采样纹理的深度取数无法读到正确的采样。
5. `resinfo` 用 `SVIEWINFO` 取维度信息，再按返回类型选写法：整数原样、浮点做一次整数转浮点、倒数形式只对宽高深取倒数，数组层数与层次数不动。维度由 `texture_dim_from_tgsi_target` 提供：缓冲、1D 与 1D 数组 1，2D、多重采样 2D、2D 数组、多重采样 2D 数组、立方体与立方体数组 2，3D 3。倒数形式的资源槽号先按 128 个槽核对；目标没有维度（未声明或不认识）时回错，不取倒数。
6. 4.1 的 `lod` 用 `LOD`，结果是夹过的层次、未夹的层次、0、0。`gather4` 用 `GATHER4`，读哪个通道看采样器操作数的 `.x`；4.1 恒为红。
7. `sampleinfo` 的源是资源时发 `SAMPLE_INFO`；源是 `rasterizer` 时读常量缓冲槽 15 的 `[0].x`，填成（采样数、0、0、0），再按操作数的 swizzle 取。返回类型是整数时原样，否则做一次无符号整数转浮点。
8. `samplepos` 发 `SAMPLE_POS` 再减 0.5：TGSI 提供的是 0 到 1、0.5 为像素中心的位置，D3D 要求的是以像素为单位、以中心为原点的位置。
9. `raster_sample_count` 第一次用到槽 15 时在 `ureg` 里声明该常量缓冲。常量缓冲的声明与读法见 `D3D-SHD-SM4-DECL`。

### 约束

- `ST_DEBUG=oldtexops` 时纹理指令改用旧的 TGSI 形式：`tex`、`txl`、`txq` 和目标写在指令里。该形式下比较采样只支持 2D 目标，`resinfo` 不处理 swizzle 与返回类型。缺省不开。
- 采样器与资源的下标不接受相对寻址。
- 4.1 之外的 `samplepos` 与 `sampleinfo` 没有对应指令，编译 4.0 的程序不会产生它们。

## D3D-SHD-SM4-FLOW 流控与调用

### 触发条件

读到条件、循环、switch、标号、调用、几何着色器的发射与切断时进入本节分支；`tgsi_to_nir` 读到对应的 TGSI 指令时进入 NIR 一侧的分支。

### 前端

| D3D | TGSI | 代码 |
|---|---|---|
| `if`、`else`、`endif` | `UIF`、`ELSE`、`ENDIF`；判零时先发一条相等比较；`UIF` 与 `ELSE` 带标号 | `Shader_tgsi_translate` 的 `IF`、`ELSE`、`ENDIF` 分支 |
| `loop`、`endloop`、`break`、`continue` | `BGNLOOP`、`ENDLOOP`、`BRK`、`CONT` | `opcode_xlate` 表的一条对一条分派 |
| `breakc`、`continuec`、`retc`、`discard`、`callc` | 判零比较加 `UIF`，里面放 `BRK`、`CONT`、`RET`、`KILL` 或 `CAL`，再 `ENDIF` | `Shader_tgsi_translate` 的 `RETC` 一族分支 |
| `switch`、`case`、`default`、`endswitch` | 原样发 TGSI 的 `SWITCH` 一族 | `opcode_xlate` 表的一条对一条分派 |
| `label`、`call` | `BGNSUB`、`ENDSUB`、`CAL`，事后把标号对上 | `Shader_add_label`、`Shader_add_call` |
| `emit`、`cut`、`emitthencut` | `EMIT`、`ENDPRIM`，流号恒为 0 | `Shader_tgsi_translate` 的 `EMIT` 一族分支 |

1. 判零的条件先把测试源与 0 比较，结果放进临时寄存器，再发 `UIF`。D3D 的条件可以写成"等于 0"，TGSI 的条件只写成"不等于 0"。
2. 条件类的四条指令要求测试源是标量：`operand_is_scalar` 检查四个分量来源相同。
3. `label` 关闭上一个子程序体并开一个新的，记录 D3D 标号与 TGSI 指令号。`call` 记录 D3D 标号与 `CAL` 的令牌位置。
4. `ureg_END` 之后，`Shader_tgsi_translate` 把每个调用的令牌位置对上对应标号的指令号。
5. 标号表和调用表各按 64 项分配。表满时 `ASSERT` 拦下，超出 64 个标号的输入不在本模块的支持范围。
6. 条件块的 TGSI 标号：`if` 发出的 `UIF` 的标号指向同层的 `ELSE` 或 `ENDIF`，`else` 发出的 `ELSE` 的标号指向同层的 `ENDIF`；`breakc` 一族展开的 `UIF` 指向自己的 `ENDIF`。打开的 `if` 各留一个待修补的标号令牌，层数上限是 D3D 的流控嵌套上限 64（`D3D10_COMMONSHADER_FLOWCONTROL_NESTING_LIMIT`）。超过上限、`else` 或 `endif` 没有对应的 `if`、程序结束时还有没关闭的 `if`，都回错并写原因。
7. 当软件屏（softpipe）执行着色器时，`tgsi_exec` 直接解释前端发出的 TGSI：一个 2x2 像素组里没有像素走 `UIF` 或 `ELSE` 这一支时，跳到它的标号 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/tgsi_exec.c:5281]`。标号是 0 时会跳回指令 0，每次重新执行都把条件压一层栈，直到条件栈满后断言、进程结束。因此 `UIF` 与 `ELSE` 都带标号。`tgsi_to_nir` 按 `UIF`、`ELSE`、`ENDIF` 的结构建 `if`，不读这些标号，panfrost 的结果不受影响。

### NIR 一侧

1. NIR 没有 switch 结构。`ttn_scan_switch` 先收集 `SWITCH` 到 `ENDSWITCH` 之间的 `CASE` 值。
2. 一个 switch 翻译成一个只执行一次的循环。各分支按顺序展开成 `if`，TGSI 的直落天然成立：每个分支的条件是"已进入前面的分支"或"选择值等于本分支"。
3. `default` 分支的条件取所有 `case` 匹配值的或非，因此处在中间的 `default` 仍按 TGSI 的规定执行。
4. `break` 在 d3d10umd 已经展开成 `UIF` 加 `BRK`，到 NIR 就是普通的跳出循环。`endswitch` 无条件跳出这个循环。
5. 循环里的 `continue` 属于 switch 外面的循环：`ttn_cont_flag` 用一个记号把这个要求传到 `endswitch`，中间的各层 switch 先退出，再由最外层发出一次 `CONT`。
6. `BGNLOOP` 与 `ENDLOOP` 的帧和 switch 的帧共用一个栈，深度上限 64，与 D3D 的流控嵌套上限一致 `[SDK: um/d3d10umddi.h:8113]`。合法着色器不会触发"嵌套过深"的返回错误。
7. 子程序：每个 `BGNSUB` 到 `ENDSUB` 是一个子程序体，`tgsi_to_nir` 给它建一个 NIR 函数；`CAL` 发 `nir_call`，目标是 `CAL` 的 Label 所指的 `BGNSUB`。解析完先运行 `nir_lower_returns`，再 `nir_inline_functions` 内联，最后删掉子程序函数，只剩入口函数。子程序里的 `RET` 是返回调用者，不是着色器退出，因此不补输出存。过程与回错见[子程序](../../../d3d11/sm5/subroutines/README.md)（`D11-SM5-SUBR`）。

### 约束

- 子程序与主程序体共用 `r#`、`o#` 与 `aL`。NIR 的寄存器不能跨函数引用，因此有子程序时这三类寄存器改用着色器级变量，内联后再落回函数。没有子程序的着色器不受影响，翻译结果与改动前逐字节相同。
- D3D 不允许递归。调用图里有环时回错，原因写标号；`CAL` 的目标没有 `BGNSUB` 也回错。合法着色器的调用嵌套不超过 32 层（`D3D10_COMMONSHADER_SUBROUTINE_NESTING_LIMIT`）`[SDK: um/d3d10umddi.h:8129]`。
- 几何着色器 5.0 的多流发射与切断、5.0 的接口调用属于[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`）。本模块的 `emit` 与 `cut` 只处理流号 0。

## D3D-SHD-SM4-NTEX 采样在 NIR 的落地

### 触发条件

`ttn_emit_instruction` 读到前端发出的 D3D 风格纹理指令时进入本节。上游的纹理指令只服务 OpenGL 一类前端，采样视图这个寄存器文件它不读 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c:1639]`。

### 流程

1. `get_sview_var` 为每个视图号建一个独立的纹理变量，维度和是否数组取自声明里的纹理目标，取值类型取自声明的返回类型。纹理与采样器各有自己的变量，`nir_lower_samplers` 才能分别解出纹理号和采样器号。
2. `get_bare_sampler_var` 为每个采样器号建一个采样器变量，按是否含比较选类型。
3. `ttn_sample` 按指令提供纹理操作：`sample` 是取数、`sample_b` 多一个偏移源、`sample_c` 多一个比较源、`sample_c_lz` 是零层次加比较、`sample_l` 指定层次、`sample_d` 多两个导数源、`sample_i` 与 `sample_i_ms` 是整数坐标取数。
4. 视图操作数的 swizzle 作用在结果上；坐标不加 swizzle。
5. `ttn_sviewinfo` 把视图的维度、数组层数、层次数与采样数拼成一条结果，按源操作数的 swizzle 取分量。`resinfo` 的倒数形式由前端的整数转浮点完成。
6. `ttn_sample_info` 只对采样视图取采样数；源不是视图时由前端已经换成常量缓冲。
7. `ttn_sample_pos` 内置 1、2、4、8、16 个采样的 D3D 标准样式表，按（采样数减 1 加序号）选表项。采样数不是 2 的幂、大于 16 或序号越界时返回像素中心。
8. `LOD` 的结果是（夹过的层次、未夹的层次、0、0）；坐标不含数组层。
9. `GATHER4` 读哪个通道取采样器操作数的 `.x`。4.1 恒为红；着色器模型 5.0 用同一个位置选通道，见[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`）。

### 约束

- Mali-G610 的 1、2、4、8、16 采样位置与 D3D 标准样式逐点相同，见 [platform.md](platform.md)。
- 着色器模型 5.0 的内存、图像、原子与 `MEMBAR` 在 NIR 的落地属于[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`），本模块不写。

## D3D-SHD-SM4-NINP 输入与几何着色器在 NIR 的落地

### 触发条件

前端发出使用相对下标的输入、使用相对下标的立即数读取，或几何着色器的输入与发射指令时进入本节。

### 流程

1. 输入寄存器在 NIR 里是一个个独立变量，不成数组。`ttn_input_indirect` 对 `base` 之后的每个已声明输入生成一条选择，选择值是"相对寄存器等于 k 减 base"。地址越界时读 0，D3D 对这种读取没有定义结果。
2. 每个候选都经过普通的输入读取路径，因此正面、位置和像素坐标的特殊换算不丢。
3. 立即数在 NIR 里合成一个四分量数组。`ttn_imm_array` 按整块读出，供 `icb[r0.x + n]` 使用；原先丢弃偏移量时，读到的是块首。
4. 几何着色器的 `IN[vertex][index]` 在 NIR 里是一个按顶点展开的数组变量，读取时把顶点号作为下标。顶点号可以来自相对下标；越界时夹到最后一个顶点。
5. `emit` 之前先把输出写出去，再发 `emit_vertex`；`cut` 发 `end_primitive`。流号不在 0～3 时返回错误（SM4 只发 0 号流，SM5 的几何着色器可发 0～3）。
6. 声明里的输入与输出图元类型换成 NIR 几何着色器的属性；无法识别的值返回错误。

### 约束

- 断言换成返回错误的地方都在这一节和 `ttn_sample` 里：`assert(!indirect)` 一类的检查在原样输入坏寻址时会终止进程。驱动运行在 dwm 里，进程终止会让整个桌面停止。因此这些位置改为记下原因并返回空，见 `D3D-SHD-SM4-FAIL`。
- 计算着色器的线程组与共享内存属于着色器模型 5.0，见[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`）。

## D3D-SHD-SM4-ENTRY 建、绑与毁的入口

### 触发条件

运行时经 `pfnCreateVertexShader`、`pfnCreatePixelShader`、`pfnCreateGeometryShader` 和 `pfnCreateGeometryShaderWithStreamOutput` 交来字节码 `[SDK: um/d3d10umddi.h:1545-1551]`。

### 流程

1. `CalcPrivateShaderSize` 只返回 `sizeof(Shader)`，不做翻译。
2. 入口把阶段写进对象，把输出映射表填成不可能的寄存器号，再清零状态。表里只填已声明的输出，其余位置是运行时提供的私有内存里的旧值。
3. 入口调用 `Shader_tgsi_translate`（像素着色器走 `Shader_tgsi_translate_ps`，多收一份输入签名）得到 TGSI，存入 `pShader->state.tokens`。
4. 令牌不为空时调用 `pipe->create_vs_state`、`create_fs_state` 或 `create_gs_state` 建 pipe 着色器。
5. 句柄为空时调用 `ShaderCreateFailed`，见 `D3D-SHD-SM4-FAIL`。
6. 翻译元数据 `Shader_tgsi_info` 的 `uses_raster_cb`（着色器读 rasterizer 的采样数，要用常量缓冲槽 15）由 `ShaderStoreTranslationInfo` 记在对象上，入口不另扫令牌。
7. `VsSetShader`、`PsSetShader` 和 `GsSetShader` 绑定着色器。对象没有 TGSI 时，顶点与像素阶段绑设备上那份空着色器，几何阶段与绑 NULL 同路、几何槽绑空，因此建失败的着色器绑上去不会崩，前一个几何着色器也不留在管线上。
8. `RasterCbForShader` 只在用到的着色器第一次绑定该阶段时绑定槽 15 的常量缓冲。`RasterCbUpdate` 在渲染目标的采样数变化时，为已经绑定槽 15 的每个阶段重绑一次。panfrost 在绘制时才从 `user_buffer` 上传，因此重绑等于置脏。
9. `CreateGeometryShader` 先看 `pipe->create_gs_state` 是否为空。为空时不翻译，直接记原因并报告失败。
10. `CreateEmptyShader` 用一条空的 `ureg` 程序为顶点和像素阶段创建常驻的空着色器；几何阶段不建。
11. `DestroyShader` 删 pipe 着色器并释放 TGSI 令牌。
12. `ShaderLookupOutput` 按 D3D 输出寄存器号查表里的 TGSI 输出号；流输出声明读的寄存器查不到时，建入口拒绝并写原因。

### 约束

- 输入输出签名参数 `pSignatures` 交给 `Shader_tgsi_translate_sig`，只用来求裁剪与剔除距离的排布（见上面的"裁剪距离与消隐距离"），其余寄存器仍按字节码里的 `dcl_*` 建。签名可能比着色器实际用到的寄存器多，因为它是共用这份签名的各阶段寄存器的并集。
- 字节码按 `pCode[1]` 定边界，不越界读 `[SDK: um/d3d10umddi.h:1545-1551]`。
- 几何着色器的流输出声明和数据流归[几何着色器与流输出](../../gs-so/README.md)（`D3D-GSSO`）。本模块只翻译字节码并填输出映射表。
- DDI 由运行时在应用调用它的线程上执行。同一线程上的翻译不使用共享可变状态；失败原因与落盘上下文按线程存，见 `D3D-SHD-SM4-FAIL`。

## D3D-SHD-SM4-FAIL 失败与字节码落盘

### 触发条件

前端无法翻译某条指令、`tgsi_to_nir` 返回空、`create_*_state` 返回空，或几何着色器阶段不可用时进入本节。

### 流程

1. 翻译器每处失败调用 `Shader_tgsi_fatal`（宏 `SHADER_FATAL`、`SHADER_FATAL_FMT`）：已有原因时直接返回；否则按 printf 格式在栈上拼好原因，交 `dx10_shader_fatal`。
2. `dx10_shader_fatal` 把第一条原因的拷贝存在本线程，输出一行 `函数:行号 XXX 原因`，同时调用 `dx10_shader_dump_failure`。前端的其它失败点直接调 `dx10_shader_fatal`。
3. `Shader_tgsi_translate` 入口调用 `dx10_shader_fatal_reset` 清空本线程的原因。
4. 遇到无法翻译的指令后不立即返回：继续扫描剩下的指令。前端生成的 TGSI 若不完整，后端收下后画出的内容是错的，比不画更难查。因此只在结束时检查有没有原因，有就销毁 `ureg` 程序并返回空。`ureg` 在构造中途进入错误令牌（立即数超过 4096 个 vec4、输入输出或系统值超出容量、令牌缓冲分配失败）时，取令牌之前按 `ureg_has_error` 回错，不把静态的错误令牌交给建着色器入口。
5. `ShaderCreateFailed` 判失败发生在哪一处：已有令牌但句柄为空时取 `tgsi_to_nir_last_error`，否则取 `dx10_shader_fatal_reason`。
6. 它把对象的句柄置空，释放令牌，输出一行日志，含阶段、字节码哈希、长度和原因，然后经 `pfnSetErrorCb` 报告 `E_OUTOFMEMORY`。
7. 前 8 次失败每次都记，之后每 64 次记 1 次。
8. 转储开关（开关文件 `C:\rock5t\tmp\rk_umd_dump_shaders.txt`）打开时，`dx10_shader_dump_save` 把字节码写进 `C:\rock5t\tmp\shaders\<sha1>.dxbc`，文件名是字节码的 SHA1，同内容只落一次。开关缺省关：失败行照写（`dump=off`），不建目录、不写文件。开关、转储目录的路径只在 `ShaderDump.h` 定义一处。

### 并发与加锁

- 失败原因、落盘上下文和转换后的原因缓冲都按线程存（`thread_local`）。一次翻译只在调用它的线程上产生原因。
- 落盘前等待一个跨进程的命名互斥体，等 1 秒无法获得就记 `mutex-error` 并放弃写盘。多个进程同时建着色器时，同一目录下的计数与写入不能交叉。

### 约束

- 单个字节码超过 64 KiB 或本进程已新写 512 个文件时不写盘，分别记 `size-limit` 与 `count-limit`。上限的存在是为了在 dwm 里不占满临时目录；个数按本进程的原子计数算，写之前不枚举目录。
- 按十六进制打印字节码的 `dx10_shader_dump_binary` 用同一个 64 KiB 上限：字节码自报的 DWORD 个数（第二个 DWORD）超过上限时只打印上限内的部分，不按自报的长度读到缓冲之外。
- 转储缺省关：驱动发布在任何进程里加载，缺省路径上不写系统盘。失败转储、全部转储与 abort 钩子的转储经同一个开关。
- 落下来的文件就是运行时传入驱动的裸 token 流，可以直接输入离线普查工具重放，见 [testing.md](testing.md)。
- 对外只有一个结果：建着色器失败。运行时对建对象入口只接受 `E_OUTOFMEMORY` 与设备移除码，别的错误码会让运行时主动移除设备。真实原因写在日志里。共用事实见 [D3D 运行时 › 建对象入口的错误码](../../../external/d3d-runtime/README.md#建对象入口的错误码)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 经 TGSI 中转，不直接生成 NIR | 上游的 d3d10umd 本来就这么做；`ureg` 已经管好寄存器与标号，`tgsi_to_nir` 是现成的下游转换器。 | 在 d3d10umd 里直接生成 NIR | `ShaderTGSI.c` 的 `Shader_tgsi_translate` |
| 无法翻译就整条作废并返回错误 | 当前端只记下原因却提供不完整的 TGSI 时，后端会接收并画出错的画面，比不画更难查。返回错误能让运行时把失败上报到应用。 | 输出一行日志后继续，用占位寄存器拼出剩下的指令 | `Shader_tgsi_translate` 末尾的原因检查 |
| 失败一律经 `pfnSetErrorCb` 报告 `E_OUTOFMEMORY` | 当建对象入口报告别的错误码时，运行时会主动移除设备，dwm 用的就是这台设备，整个桌面停止。 | 按原因分别报告 `E_NOTIMPL` 等 | [D3D 运行时 › 建对象入口的错误码](../../../external/d3d-runtime/README.md#建对象入口的错误码)、[网页: learn PFND3D10DDI_CREATEVERTEXSHADER] |
| `tgsi_to_nir` 的断言改为返回错误 | 驱动运行在 dwm 里，进程终止会让 dwm 反复重启、桌面反复重建。返回错误只让这一条着色器失败。 | 保留断言，让坏输入终止进程 | 开发板实测 |
| 两个大表放堆上 | 当单帧 89,312 B 的翻译帧出现在 dwm 线程上时，栈探测会越过栈底，dwm 以 `c00000fd` 崩溃。改成堆分配后帧降到 7,328 B。 | 缩小临时寄存器上限 | 开发板实测、`Shader_tgsi_translate` 的分配位置 |
| 输入相对下标要求声明连续 | TGSI 的输入号按声明顺序编；D3D 的下标是寄存器号。声明有空洞或寄存器被合并进临时寄存器时，相对读会静默读到别的寄存器。 | 在前端用选择链绕开 | `translate_input_indirect` |
| `rasterizer` 的采样数采用常量缓冲槽 15 | 着色器里没有渲染目标对象，采样数只能由前端按渲染状态填进一个常量。D3D 的常量缓冲槽只到 13，运行时不会占用槽 15。 | 另发一条系统值 | `raster_sample_count`、`ShaderParse.h` 的 `D3D10UMD_RASTER_CB_SLOT` `[SDK: um/d3d10umddi.h:8105]` |
| 该槽按需绑定，采样数变了才重绑 | 当着色器没有用到 `rasterizer` 时多绑一次会让 dwm 的每个阶段多一个调用。只在用到的着色器绑上时接、值变时重绑，正常桌面路径一个调用都不增加。 | 每个阶段每次绑定都写一遍 | `RasterCbForShader`、`RasterCbUpdate` |
| switch 用"只执行一次的循环"合成 | NIR 没有 switch 结构；用一次循环能把 TGSI 的直落、`break` 和 `continue` 都对应到已有的构造。 | 为 NIR 增加一条 switch 指令 | `ttn_scan_switch`、`ttn_cont_flag`（`tgsi_to_nir.c`） |
| 浮点转整数在翻译时夹边界 | TGSI 的 `f2i` 与 `f2u` 对越界值和 NaN 没有定义；D3D 要求夹到可表示的最值、NaN 落 0。不夹时同一份字节码在两类后端上结果不同。 | 由后端处理 | `Shader_tgsi_translate` 的 `FTOI`、`FTOU` 分支 `[SDK: um/d3d10umddi.h:8174-8176]` |

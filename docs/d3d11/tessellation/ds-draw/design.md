# 域着色器绘制的设计：输出拓扑与绕向、图元编号、调用数统计

本文件写三件事。一是画什么：外壳声明的四种输出拓扑各落成哪种绘制图元，三角形朝哪一面、面朝向位怎么换算，以及点输出拓扑的点大小。二是图元编号在细分管线里的取值与落法：外壳着色器读的 `vPrim`、域着色器读的 `SV_PrimitiveID`、像素着色器读的 `SV_PrimitiveID` 各从哪里来，以及没有几何着色器时像素着色器一路的交付方式。三是管线统计的调用数：`HSInvocations`、`DSInvocations` 与补丁拓扑的 `IAPrimitives` 等五个字段各由谁累加、查询结果怎么换算。

- 文档号：`D11-TESS-DS`。

## 概述

D3D11 的三个图元编号在细分管线里都是补丁号，按实例从 0 起算（WARP 实测口径，见下文"约束"）：

| 读它的着色器 | 语义名 | 来源 | 落法 |
|---|---|---|---|
| 外壳（控制点、分叉与合并阶段） | `vPrim` | 本补丁在实例内的编号 | poly 的外壳改写（[外壳着色器](../../sm5/hull/design.md)的"整链"一节） |
| 域 | `SV_PrimitiveID` | 同上 | poly 的域改写（[域着色器](../../sm5/domain/design.md)的"整链"一节） |
| 像素着色器（没有几何着色器） | `SV_PrimitiveID` | 同上 | 域硬件变体的 flat 输出经 tiler 装进片段阶段（本文件） |

有几何着色器时像素着色器的 `SV_PrimitiveID` 由几何着色器自己写（不写时是系统生成的图元编号），走[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)的 rast 段；细分接几何着色器的链路见[细分接几何着色器与流输出](../tess-gs-so/README.md)。

## 输出拓扑与绕向

rast 段画哪种图元、哪一面算正面，由外壳声明的输出拓扑（`D3D11_SB_TESSELLATOR_OUTPUT_*` 的四种 `[SDK: um/d3d11TokenizedProgramFormat.hpp:1847-1853]`）、光栅化状态的 `FrontCounterClockwise` 与剔除方式共同决定。换算写成纯函数 `pan_tess_rast_state`（`pan_tess_chain.h`），驱动与主机单测共用一份；它接的是声明里的 `point_mode`、`ccw` 与域三个字段——四个输出拓扑到这三个字段的换算在[细分器的参数换算](../tessellator/design.md)，这里不再重算声明。

### 绘制图元

| 输出拓扑 | 声明落成的位 | 绘制图元 | 细分器写出的索引 |
|---|---|---|---|
| `POINT`(1) | `point_mode` 真 | `MESA_PRIM_POINTS` | 每个域点一个索引 |
| `LINE`(2) | 不发属性，两位都是假 | 等值线域 `MESA_PRIM_LINES`；三角与四边形域 `MESA_PRIM_TRIANGLES` | 等值线域出线段，三角与四边形域出三角形 |
| `TRIANGLE_CW`(3) | `ccw` 假 | `MESA_PRIM_TRIANGLES` | 三角形，后两个索引不换 |
| `TRIANGLE_CCW`(4) | `ccw` 真 | `MESA_PRIM_TRIANGLES` | 三角形，后两个索引该换而未换（见下一节） |

细分器只按域决定出点、出线还是出三角形（`src/poly/cl/tessellator.h` 的等值线域与三角、四边形域各一支，`p->points_mode` 与 `p->isolines` 两个字段）。参考细分器本身有三角与四边形域出线段的一支——`DumpAllPointsAsInOrderLineList`，注释写明“在三角或四边形补丁上要画线拓扑时走它”（`src/gallium/auxiliary/tessellator/tessellator.hpp`）；poly 的内核没接这一支，这两种域上没有“出线段”这一种输出。因此三角与四边形域上的 `LINE` 声明按三角形画。前端在外壳一路也把 `LINE` 落成“两个位都是假”（`ShaderTGSI_hs.c` 的 `hs_emit_tes_properties` 的 `default` 分支），到驱动这一层已与 `TRIANGLE_CW` 不可区分。等值线域不受这条限制：它本来就出线，`LINE` 与 `TRIANGLE_*` 声明都画线。

**限制**：三角与四边形域上声明 `LINE` 的程序按三角形绘制，画出的形状与 D3D 的线框输出不同。驱动一侧识别不到这一种声明：NIR 里没有承载输出拓扑的字段，`LINE` 与 `TRIANGLE_CW` 的两位相同。外壳翻译末尾按外壳自己的声明写一行日志说明这件事（`ShaderTGSI_hs.c` 的 `Shader_tgsi_hs_end`：阶段、输出拓扑的取值与域类型，同一原因限频输出）。

### 绕向

细分器总按它自己的顺时针次序写三角形：参考实现在输出拓扑是逆时针时把后两个索引换过来（`src/gallium/auxiliary/tessellator/tessellator.cpp` 的 `DefineClockwiseTriangle`），poly 只把这一步留给软件变体的 `poly_load_tes_index`（`src/poly/cl/tessellation.cl`）。硬件变体的 rast 段按索引直接绘制，一步都不换，硬件看到的三角形因此与声明的逆时针差一次换序。

换算落在一处，送出去的面朝向位取 `FrontCounterClockwise` 与“声明是逆时针三角”的异或：

| 声明的输出拓扑 | 送出的面朝向位 |
|---|---|
| 顺时针三角 | `FrontCounterClockwise` |
| 逆时针三角 | 取反的 `FrontCounterClockwise` |
| 点、线 | `FrontCounterClockwise`（这一位不读，见下一节） |

- 声明顺时针（D3D 与 fxc 的缺省）：面朝向位取光栅化状态的原值，与没有细分的绘制同一条路——细分器写出的次序就是声明的次序，硬件按它判正反面正是 D3D 要的结果。接了几何着色器时声明的次序同样保留：这一位只决定域软件变体换不换索引，几何着色器按行号取到的三个顶点就是声明次序的那三个（[细分接几何着色器](../tess-gs-so/design.md)的"几何着色器看到的输入"）。
- 声明逆时针：细分器写出的仍是顺时针面，把面朝向位取反一次等于把后两个索引换回来，剔除与两面模板的前后都跟着这一位走。不在 GPU 上改索引缓冲：索引在细分器写域点那一笔才写出来，回头再运行一遍换序要多一整段派发。

`FrontCounterClockwise` 的落法照前端：`state.front_ccw = FrontCounterClockwise ? 1 : 0`（`Rasterizer.cpp` 的 `CreateRasterizerState`）；`front_ccw` 为假时正面是顺时针（`D3D9StateConvert.h` 的 `CullModeToPipe` 的注释记的同一条口径）。

### 与剔除方式的组合

剔除方式不进换算。点与线不是多边形，D3D 不对它们剔除，硬件两位也由驱动按图元类型挡掉（`pan_csf.c` 的 `csf_emit_draw_state` 只在三角形上置 `cull_front_face` 与 `cull_back_face`）。三角形的八种组合（声明的绕向两种 × 剔除正面与背面 × `FrontCounterClockwise` 两值）按下表落：

| 声明的输出拓扑 | `FrontCounterClockwise` | 送出的面朝向位 | 剔除背面 | 剔除正面 |
|---|---|---|---|---|
| 顺时针 | 假 | 假 | 画 | 剔 |
| 顺时针 | 真 | 真 | 剔 | 画 |
| 逆时针 | 假 | 真 | 剔 | 画 |
| 逆时针 | 真 | 假 | 画 | 剔 |

判据是 D3D 的规则：声明的输出拓扑说三角形是哪一面，`FrontCounterClockwise` 说哪一面算正面，两者相同的那一面留在画面上。上表的期望值按这条规则推出，不是取自探针的读数：探针 `tess_winding` 在 WARP 上把八种组合各画进一个 8×8 区域，它只判“每区满色或全黑、至少一区满色、两边逐位一致”（[探针的测试](../../validation/probe-tess-gs/testing.md)的实测表），不打印哪几区满色，WARP 侧因此没有可原样输入的逐区读数。单测 `pan_tess_chain` 按上表逐组合核：由送出的面朝向位推出的硬件结果与 D3D 的规则逐项相同，八种组合里正好四种画。

### 点大小

点输出拓扑的点大小固定 1 像素见方（`pan_tess_chain.h` 的 `PAN_TESS_POINT_SIZE`）：D3D 的外壳与域都没有点大小的声明，光栅化状态里也没有这一项（前端建状态时固定填 1.0，`Rasterizer.cpp` 的 `CreateRasterizerState`）。落到硬件的两条路都是 1：

- 域硬件变体写点大小：点模式下 poly 补一条 `gl_PointSize` 的写（`poly_nir_lower_tess.c` 的 `poly_nir_lower_tes` 调 `nir_lower_default_point_size`，值是 1.0），编译产物的 `info.vs.writes_point_size` 置位，tiler 按 `PRIMITIVE_SIZE` 的大小数组取。
- 程序不写点大小时取光栅化状态的固定值：rast 段把换入的那份状态副本的 `point_size` 也置成 1（`pan_cmdstream_tess.c` 的 `panfrost_tess_single_draw`）。这一条在本路径不生效——点模式下第一条总成立（tiler 按 `cfg.size_array` 取），副本里的值读不到；两条路的值同为 1.0，它只作为程序不写点大小时的最后处理。

### 换入绘制状态的方式

面朝向位与点大小只在 rast 段这一笔生效：`panfrost_tess_single_draw` 在派发之前复制一份当前的光栅化状态，改这两个字段，把 `ctx->rasterizer` 临时指向副本，派发之后指回原状态。CSO 本身不动——同一份状态可能正被别的绘制用着，而 `csf_emit_draw_state` 从 `ctx->rasterizer` 取的字段不止这两个（`pan_csf.c` 同名函数还读深度钳位、多重采样、采样掩码与图元尺寸），其中面朝向位与图元尺寸两处与本张相关，副本因此只在这几处读之间有效。`csf_emit_draw_state` 本身没有为细分加参数或分支。

### 板上核对

八种组合里“哪几区满色”由 D3D 的规则定，本侧按同一条规则换算。探针在 WARP 上只判了“每区满色或全黑、至少一区满色、两边逐位一致”，既不打印哪几区满色，也没有写死绕向方向（[探针的设计](../../validation/probe-tess-gs/design.md)的判据一节），哪几区满色因此待开发板读数：运行 `fl11probe -tess` 时若 `tess_winding` 报两侧不一致，先看是哪几行错——四行全错是面朝向位取反的常数反了（细分器写出的次序与“顺时针”的假设相反），只有逆时针那两行错是声明的绕向没有取到外壳的 NIR。开发板实测（包 30.0.1106.355）：`tess_winding` 报 `dut vs ref px (8,0): got 0x00 want 0xff`。第 8 列起是第 1 区，即声明顺时针、`CullMode = BACK`、`FrontCounterClockwise = TRUE` 那一组——参照设备（WARP）画上，本侧整片剔掉；第 0 区（同一份外壳与域、`FrontCounterClockwise = FALSE`）两边相同。由这一对读数排除两条：

- 细分输出的屏幕绕向与"细分器产出顺时针"的假设**不是**整体反了：那样第 0 区也会反过来（本侧画、参照剔），而第 0 区两边相同；
- 声明没有传到驱动也不是原因：这一组与第 0 区用同一份外壳与域，只有光栅化状态的一个字段不同。

送这一位的链路本身是通的：`panfrost_tess_single_draw` 先把换过 `front_ccw` 与点大小的光栅化状态副本挂到 `ctx->rasterizer`，再调 `csf_launch_tess_rast`，后者调 `csf_emit_draw_state` 从 `ctx->rasterizer->base.front_ccw` 装 `DCD_FLAGS_0`（`pan_csf.c`）。剩下的候选是这一位的含义与剔除位的落法，都要在设备上区分 [推断]：一是 D3D 的 `FrontCounterClockwise` 与硬件 `front_face_ccw` 对"正面"的坐标朝向是否同向，二是 `cull_face` 到 `cull_front_face` 与 `cull_back_face` 的落法（`csf_emit_draw_state` 按 `u_reduced_prim(info->mode)` 判多边形，细分这一路的 `info` 是 rast 段的绘制参数）。判据是 `tess_winding` 的八区读数。其余六区同样判不出：探针在第一个不同的像素处停下。`tess_raster` 的 `uncovered pixel (0,0)` 可能是同一个原因——那一项先比对同侧的两幅（因子 4 与 8）再查覆盖，两幅都全黑时先一步通过，覆盖在整图全黑时第一个像素就报，整片被剔掉与整片没画在这一项上留下同样的痕迹。

点大小同样只能上板看：`tess_domain_so` 的三角与四边形域点模式两组不画点，点大小的读数要另起一笔把点画进目标，本次不做。

## 外壳与域的补丁号（poly 的改写）

两个值都由 `src/poly` 的改写落成，panfrost 一侧不另写计算：

- **外壳**：`poly_nir_lower_tcs` 把 `load_primitive_id` 落成工作组编号 x（`src/poly/nir/poly_nir_lower_tess.c` 的 `lower_tcs_impl`）。外壳的计算程序按（每实例补丁数，实例数）个工作组派发（[补丁派发链](../dispatch-chain/design.md)的"三段网格"），一个补丁占一个工作组；工作组编号 x 即补丁在实例内的编号，y 即实例号。
- **域**：`poly_nir_lower_tes` 把 `load_primitive_id` 落成 `poly_tes_patch_id`：细分器写的 u32 索引按 `补丁 × 8192 + 补丁内顶点号` 编码（`src/poly/geometry.h` 的 `POLY_TES_PATCH_ID_STRIDE`），除以 8192 再对每实例补丁数取余，得到补丁在实例内的编号。域的硬件变体按索引逐域点着色（[panfrost 的外壳与域阶段](../pan-stages/design.md)的 `D11-TESS-PAN-DS`），顶点编号就是索引值；软件变体（接几何链）同样经 `lower_tes` 落成补丁号。

两侧的取数都落在 tess 参数缓冲与工作组 / 索引寄存器上，没有要填的新参数。

## 像素着色器读到的 SV_PrimitiveID

### 硬件机制

片段着色器的 `SV_PrimitiveID` 在本前端声明成 TGSI 系统值（`d3d10umd` 的 `ShaderTGSI.c` 的 `dcl_ps_sgv_input`，`ureg_DECL_system_value`，`TGSI_SEMANTIC_PRIMID`；声明成片元输入时落成 `VARYING_SLOT_PRIMITIVE_ID` 的 varying 读，位置流里的补丁号不进 varying 缓冲，读到的是没有阶段写的槽），`tgsi_to_nir` 落成 `nir_load_primitive_id`，bifrost 编成 57 号预载寄存器（`bifrost_compile.c` 的 `load_primitive_id` 分支）。寄存器的值由 tiler 在绘制时装，`PRIMITIVE_FLAGS` 两位控制：

| 位 | 什么时候置 | 值 |
|---|---|---|
| `Primitive Index Enable` | 片段着色器读图元编号（`pan_shader_info::fs.reads_primitive_id`，由 `VARYING_BIT_PRIMITIVE_ID` 或 `SYSTEM_VALUE_PRIMITIVE_ID` 置位） | tiler 自己的图元编号：没有几何着色器的普通绘制是绘制内按图元顺序的编号（D3D10 语义），细分绘制按它取不到补丁号 |
| `Primitive Index Override` | 上面那条，且顶点着色器写了 `VARYING_SLOT_PRIMITIVE_ID`（`info.outputs_written`） | tiler 改取顶点着色器写进位置流的图元编号，不取自己的计数 |

两个位的打包在 `csf_emit_draw_state` 的 `PRIMITIVE_FLAGS`（pan_csf.c），判定与 Vulkan 侧 `set_tiler_idvs_flags` 同型。两个位与位置流格式都按着色器声明判定：两位不涉图元编号的绘制打包出的值与没有这条逻辑时相同；位置流格式对写图元编号或渲染目标数组索引（`SV_RenderTargetArrayIndex`）的绘制取扩展格式，不写这几项的绘制取值不变。

### 域硬件变体的 flat 输出

绑定的像素着色器读 `SV_PrimitiveID` 时，域的硬件变体多编一份（`panfrost_tes_compile` 收 `fs_reads_primid`，按（编译键，点模式，读图元编号）缓存）：`pan_nir_add_primitive_id_output`（`src/panfrost/compiler/pan_nir_poly.h`，与 Vulkan 驱动共用）在 `nir_lower_io` 之后、poly 改写之前补一条 `VARYING_SLOT_PRIMITIVE_ID` 的输出写，值为 `nir_load_primitive_id`——随后的 `poly_nir_lower_tes` 把它与应用自己读 vPrim 的那一条一起落成补丁号。写只留 .x 一个分量、源类型 uint32（bifrost 对这一槽的输出写有断言），槽号排在已有输出之后。bifrost 把这个写编进位置流（`VA_SHADER_OUTPUT_ATTRIB`，编译器对 `VARYING_SLOT_PRIMITIVE_ID` 的固定偏移），与点大小、渲染目标数组索引同类，IDVS 的位置段执行它。

rast 段派发时 `csf_emit_draw_state` 按（片段着色器读、域硬件变体写）置 Override 位，tiler 把位置流里的补丁号装进片段阶段读的 57 号寄存器；一个图元的各个顶点带着同一个补丁号，flat 语义下取到的就是本图元所属补丁的编号。像素着色器的编译一路不变，二进制与变体选择都不受影响。

### vary 槽的算式

`PRIMITIVE_ID` 的输出写落进位置流，不占 vary 缓冲的槽。固定槽掩码因此扣掉它（`pan_tess.h` 的 `pan_tess_varying_fixed_mask`，编译器的输入掩码、绘制侧的 varying 描述符索引与每顶点的 vary 缓冲步长同取这一处），否则带补丁号输出的域硬件变体（及几何链 rast 段透传几何着色器编号的程序）的普通 varying 写偏移会比片段着色器读的槽号多一槽。位置与点大小 `pan_get_fixed_varying_mask` 本来就扣（各有自己的缓冲）。

### 输出与像素输入按寄存器号对接

D3D 的阶段之间按**寄存器号**对接：上一阶段的输出寄存器 `o<r>` 进下一阶段的输入寄存器 `v<r>`，与两边签名里的名字无关 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:1537、1563-1565]。d3d10umd 把普通寄存器号落成 GENERIC 下标（`tgsi_to_nir` 再落成 `VARYING_SLOT_VAR0` 起的槽号），带系统值的寄存器落成 POSITION、CLIPDIST 一类的语义，后者不在 GENERIC 下标里。下一阶段把带系统值的寄存器当普通输入读时，按语义就对不上。

开发板实测（探针 `tess_raster`，参照设备 WARP）：域着色器把 `SV_Position` 写在 `o0`、`TU`/`TV`/`TW` 写在 `o1.xyz`，像素着色器把 `v0.xy` 当普通输入读；参照图在 `(0,0)` 读到 `R=0x00`、`G=0xfb`，即像素的 `v0` 读到的是域的位置。本机 WARP 的同一笔读数与它逐字节相同。

做法分两侧，各阶段对（顶点到像素、几何链到像素、域到像素，以及各阶段到外壳与几何着色器）共用：

1. **前端另写**：顶点、几何与域着色器里带系统值的输出分量（位置、裁剪与剔除距离、图元号、视口号、层号）在写系统值的同时另写一份到 `GENERIC[r]`（`ShaderTGSI.c` 的 `output_mirror_value`）。寄存器另有普通分量时两者合成同一个 `GENERIC[r]`。纯系统值的寄存器记进 `register_mirrors`（位 `r`）。panfrost 屏上建顶点、几何与域着色器的 CSO 时经私有入口 `panfrost_create_shader_state_mirrored` 带上这个掩码，驱动在预编之前记上；建着色器状态与流输出对象的变体两处用同一个入口与同一个判据（`Shader.cpp` 的 `ShaderCreatePipeState`：掩码非 0、阶段是顶点、几何或域、设备建在 panfrost 屏上）。软件屏照 gallium 的建状态入口建、不交掩码，也不调其它 panfrost 入口。外壳的控制点输出不另写：距离寄存器在外壳里本来就是普通的 `GENERIC[r]` 输出。像素着色器的输出不另写。
2. **驱动只留被读的**：片段着色器的 CSO 记下它读的通用输入（`generic_inputs_read`）。光栅化前最后一个阶段的编译键带 `mirror_strip`——另写份里片段着色器不读的那几份（`pan_context.h` 的 `panfrost_vs_key_mirror_strip`），编译光栅化变体时删去（`pan_tess.h` 的 `panfrost_nir_strip_register_mirrors`）。普通顶点着色器（`panfrost_build_vs_key`）、域的硬件变体（`panfrost_tes_compile`）与几何链的 rast 程序（`pan_gs.c` 的 `pan_gs_rast_variant`）都按这一个键删。不光栅化的软件变体（接外壳、几何着色器）全部留下，下一阶段按寄存器号读控制点输入。
3. 换绑片段着色器时编译键随之变化，按缓存重选变体。像素着色器不读这些寄存器时删后的程序与没有另写时相同。
4. 预编的键与绘制时相同：顶点着色器建 CSO 时的预编与几何着色器 rast 程序的预编都按 `panfrost_vs_key_mirror_strip(so, NULL)` 取 `mirror_strip`，即按片段着色器一份都不读（前端只给系统值所在的寄存器另写，像素着色器通常按系统值读它们）。片段着色器按通用输入读某个另写的寄存器时（例如位置在 o3、像素读 v3），绘制时另编一份留下这一项的变体。域着色器没有预编，变体都在绘制时按键编。

另写份不进前端的输出映射表，流输出按寄存器号找到的仍是系统值那一个输出。

### 位置流格式

图元编号的槽与点大小、渲染目标数组索引一样只在扩展格式的位置流里有。`csf_emit_draw_state` 的位置流格式在原有的点大小判据上补顶点着色器的 `info.vs.needs_extended_fifo`（编译产物按输出掩码置位，`PRIMITIVE_ID` 在其中）——不写这几项的绘制取值不变。

## 缓存

域的硬件变体按（编译键，点模式，像素着色器读图元编号）缓存（`panfrost_tess_programs::vs_hw` 是追加的表，见 `struct panfrost_tes_hw_variant`）：编译键与普通顶点着色器同一取法，含寄存器另写份的去留（`mirror_strip`）；点模式决定 poly 补不补点大小写；读图元编号决定多不多那条 flat 输出。不同像素着色器读的寄存器可以不同，固定几格会复用错变体。这些键都来自绘制状态（点模式取外壳声明的输出拓扑，其余取绑定的像素着色器），同一份域代码在不同管线下各取自己那一份。其余键（输出拓扑与绕向）不进编译产物，见[panfrost 的外壳与域阶段](../pan-stages/design.md)的 `D11-TESS-PAN-DS`。

## 调用数统计

管线统计查询（`D3D11_QUERY_DATA_PIPELINE_STATISTICS`）里与细分有关的五个字段都在 GPU 上累加，进同一个计数缓冲（`pan_tess_stats.h` 的 `struct panfrost_gs_stats`），查询的 `Begin`、`End` 由命令流拷快照：

| 字段 | 累加者 | 落法 |
|---|---|---|
| `HSInvocations` | GPU，输入装配统计内核 | 补丁绘制在进细分链之前派发 libpan 的 `panlib_increment_ia`（`pan_cmdstream_gs.c` 的 `panfrost_ia_stats`，路径 `PAN_IA_STATS_PATCHES`）：补丁数 × 实例数加进 `hs_invocations`。外壳每个补丁调用一次，与细分因子无关 |
| `IAPrimitives` | 同上 | 同一个数加进 `ia_primitives`：补丁拓扑按补丁数（顶点数 ÷ 每补丁控制点数）计图元 |
| `DSInvocations` | GPU，细分器 | `poly_tess_params::statistic` 指向 `ds_invocations`；细分器每分配一个域点原子加一（`src/poly/cl/tessellator.h` 的 `poly_heap_alloc_points`），一次域着色器调用对应一个域点 |
| `CInvocations`、`CPrimitives` | GPU，前缀和 | 前缀和内核的 `c_prims`、`c_invs` 两个参数指向同名两格，按细分输出的图元数累加（索引数 ÷ 每图元顶点数：点不除、线段除 2、三角形除 3） |

接线位置：

- 输入装配统计内核在 `panfrost_draw_vbo` 的补丁分流处派发，直接、间接补丁绘制与 `DrawAuto` 都在 GPU 上读这一笔的数量（直接绘制由 CPU 写三个字，间接绘制取参数缓冲）。地址由 `pan_ia_stats_addrs` 按路径给：补丁绘制的两格 C 不由它写（归前缀和或 pre-GS），图元数那一份写 `hs_invocations`。
- 细分链的三个地址在顶点与外壳两段的准备里填（`pan_tess.c` 的 `panfrost_tess_chain_vs_hull`）：查询进行中时取计数缓冲的三格并给缓冲记写访问、标脏，没有查询时三格都是 0。`statistic` 由参数填法抄进 `poly_tess_params`（`pan_tess_chain.h` 的 `pan_tess_chain_fill_params`），另两格随链传给前缀和的派发（`pan_csf.c` 的 `csf_launch_tess_tessellator`）。

查询结果的换算写成纯函数 `pan_pipeline_stats_convert`（`pan_tess_stats.h`）：每个字段是开始与结束两份 32 位快照之差，按无符号回绕相减（计数只增不清，跨多次查询迟早绕回去）。换算与地址分配由 `pan_tess_stats_test` 逐字段单测（真实输入取开发板实测的索引数与域点数，见[细分器的测试](../tessellator/testing.md)的"真实输入"一表）。`Query.cpp` 一侧只把 `hs_invocations` 与 `ds_invocations` 写进 11_0 的结果结构（D3D10 结构里没有这两项）。

### 口径与边界

- **只有补丁绘制进这五个字段**：非补丁绘制的五个字段与改动前逐项相同。没有绑定外壳与域的补丁绘制整笔不画，一个数都不加。
- **0 个补丁不凭空加数**：顶点数不足一个补丁或实例数为 0 时计划是 `NO_PATCHES`，整笔不画；细分器三段里连前缀和一起跳过（`csf_launch_tess_tessellator` 的入口），输入装配统计内核按 顶点数 ÷ 每补丁控制点数 算出 0 个补丁，不加数。每补丁控制点数为 0 的补丁绘制不派发这个内核。
- **一次外壳调用一个补丁，一次域着色器调用一个域点**：`HSInvocations` 因此等于补丁总数（与细分因子、输出控制点数都无关），`DSInvocations` 等于细分器写出的域点数（点模式下域点数与索引数同值）。
- **补丁拓扑的 `IAPrimitives` 按补丁数**，不按控制点数，也不按细分出来的三角形数；细分出来的图元数进 C 的两格。
- **细分因子为 0 或非法的补丁**没有域点，也就没有域着色器调用：它们照样算一次外壳调用与一个 IA 图元。
- **`IAVertices` 与 `VSInvocations`**：补丁绘制按顶点数 × 实例数记（顶点着色器每个控制点每个实例执行一次），由同一个输入装配统计内核在 GPU 上加；间接补丁绘制同样在 GPU 上读参数，不回退。
- **后面接几何着色器时 `increment_stats` 为 0**：那些图元由几何链的 pre-GS 在 GPU 上数，两处都加就把同一个图元数算两遍。填法与判据在 `panfrost_tess_chain_vs_hull`（按有没有绑定几何着色器取）。
- **线框画两遍时第二遍不计**：线框的捕获遍与光栅遍（`pan_sidefx.h` 的 `pan_wireframe_passes`）各走一次细分链，光栅遍摘下管线统计查询，三个地址取 0，计数只由捕获遍记。
- **细分 heap 用尽时域点数会多记一笔**：`poly_heap_alloc_points` 先按 `count` 加 `statistic` 再分配堆内存（`src/poly/cl/tessellator.h`），分配失败中止 GPU 一侧时那一个补丁的域点数已经加过，这一笔虽被丢弃仍计入 `DSInvocations`。只在 128 MiB 的细分 heap 用尽时才触发（`pan_tess.h` 的 `PANFROST_TESS_HEAP_SIZE`），是本字段的上界误差。
- **诊断与读回**：计数缓冲随上下文建一次、只增不清；查询在 `Begin`、`End` 由命令流把计数缓冲拷进查询的结果缓冲（`pan_context.c` 的 `panfrost_query_gpu_snapshot`，与流输出计数同一做法），CPU 不等。缓冲分配失败时整笔不画并写原因（对象、补丁数），不然这一笔的域着色器调用数会静默丢失。

## 约束

- 开关不开（架构低于 v10 或 `RK_GS=0`）或功能等级未到 11_0 时一条新路径都不到：外壳与域无法创建（前端拒绝），补丁绘制进不了派发链（[绘制接线](../dispatch-chain/design.md)的分流）。
- `Primitive Index Enable` 位对没有几何着色器的普通绘制也生效（片段着色器读图元编号即置位）：tiler 的图元编号正是 D3D10 的语义（绘制内按图元顺序从 0 计数）。这一条同时补齐普通绘制的一路——之前片段着色器读到的寄存器无人装值。
- 补丁号逐实例从 0 起算：外壳的工作组编号 x 与域的取余都按实例内的编号计。这是 WARP 的实测读数（`tess_primid` 与 `tess_inst` 两处一致，`docs/d3d11/validation/probe-tess-gs/` 的实测记录）；本板上与 WARP 复核后如不一致，改的是这里记的口径与探针判据，不是 poly 的算式（逐实例口径与细分器索引的编码一致，跨实例连续计数要改 `src/poly`）。
- 像素着色器读图元编号而管线没有细分、没有几何着色器时（普通绘制），`Override` 不置位：顶点着色器写不了 `VARYING_SLOT_PRIMITIVE_ID`（D3D 不允许，GL 的一路在本构建没有消费者）。
- 补丁号输出只在硬件变体里补：软件变体的输出进顶点输出缓冲交给几何链，图元编号随几何着色器那一路的语义走，不在这里替它写。
- 声明逆时针三角的绘制与没有细分的绘制不同：面朝向位取反一次（[绕向](#绕向)）。这一位同时管剔除与两面模板的前后，差别只在绕向算错时才显现；按声明的输出拓扑建状态的驱动应用看不出这一层。
- 三角与四边形域上声明 `LINE` 的程序按三角形画：NIR 没有承载线输出的字段，细分器也没有“三角域出线段”这一种输出。这一条是限制，不是本驱动选择的做法。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 绕向换算改面朝向位，不在 GPU 上改索引 | 索引在细分器写域点那一笔才写出来，回头再运行一遍换序要多一整段派发与一次等待；面朝向位是每笔绘制的状态位，改它等价于把后两个索引换回来（剔除与两面模板同一位） | 在细分器之后再加一段内核换索引：多一段派发、多一块 heap 与一次段间等待，只为换两个索引的位置 | 参考实现的换序只改后两个索引（`tessellator.cpp` 的 `DefineClockwiseTriangle`），硬件按索引次序判面 |
| 面朝向位与点大小临时换一份光栅化状态副本 | 两个值只在 rast 段生效，CSO 是共享对象、不能就地改；`csf_emit_draw_state` 直接从上下文取这两个值，换指针即够 | 给 `csf_emit_draw_state` 加细分专用的参数或分支：所有绘制都调这个函数，加分支就要逐项证明别的绘制不变 | 几何链 rast 段同样不改它，靠换 `ctx->prog[]` 与批次里的描述符 |
| 点大小在 rast 段显式置 1 | D3D 的细分输出点是 1 像素见方，外壳与域都没有点大小的声明；前端那一路固定填 1.0，驱动这一路写死同一值，前端以后放开这一项也不会画错 | 只靠光栅化状态里的值：域硬件变体不写点大小时取到的是前端填的数，换个前端就变 | `Rasterizer.cpp` 的 `CreateRasterizerState`；poly 的点大小写（`nir_lower_default_point_size`） |
| 补丁号经 tiler 的图元编号机制交付，不另走 varying | 片段着色器那一路的 `SV_PrimitiveID` 是系统值（57 号预载寄存器），改成 varying 读要动片段着色器的翻译与编译，且普通绘制（无细分无几何着色器）一路也要跟着改；tiler 的 Enable / Override 正是同一语义 | 片段着色器把 `load_primitive_id` 改写成 `VARYING_SLOT_PRIMITIVE_ID` 的 flat 读：片段着色器的变体选择要随管线状态变，普通绘制一路无着 | Vulkan 侧对 `VARYING_SLOT_PRIMITIVE_ID` 的 FS 读同样改写成 `nir_load_primitive_id`（panvk_vX_shader.c），tiler 位同型（panvk_vX_cmd_draw.c 的 `set_tiler_idvs_flags`） |
| 补丁号输出按读图元编号这一维缓存（与编译键、点模式一起进变体表的键），不为它另立别的键 | 输出集合只有两种（有无补丁号），点模式决定 poly 补的点大小写，两维组合即全集 | 始终输出补丁号：不读它的绘制多一个输出、多一份 vary 描述符带宽，且输出拓扑不是点的绘制也背这条写 | `panfrost_tess_programs::cs[]` 与 `vs_hw` 的缓存先例 |
| 固定槽掩码扣 `PRIMITIVE_ID`（`pan_tess_varying_fixed_mask` 一处定义，编译器输入、描述符索引与 vary 缓冲步长同取） | 输出写落进位置流，槽数变了普通 varying 与片段着色器读的槽就错开；三处同源才不会分叉 | 在三处各自写扣位：编译器输入与描述符索引、步长分开改，三处不同源，任何一处遗漏都是板上读错缓冲 | Vulkan 侧的固定槽掩码来自管线常量、不含 `PRIMITIVE_ID`（panvk_fixed_varying_mask），同一事实的两种写法 |
| 位置流格式按编译产物的 `needs_extended_fifo` 扩展 | 图元编号槽只在扩展格式里有，写它的程序必须扩展；不写的程序取值不变 | 只按点大小判：写了图元编号或渲染目标数组索引的绘制仍取基本格式，槽写不进 | Vulkan 侧同判据（`extended_fifo = writes_point_size \|\| needs_extended_fifo`） |
| 调用数分两处累加：CPU 算得出的（补丁总数、补丁拓扑的 IA 图元）在绘制时加，只有 GPU 知道的（域点数、细分输出的图元）由内核在 GPU 上加 | 补丁总数与 IA 图元在 CPU 上就是确定值（外壳每个补丁一次调用、与因子无关），让内核再数一遍要多一份计数缓冲与一段等待；域点数与细分输出的图元数只有细分器与前缀和知道 | 全部由 GPU 数：外壳调用数要么另加一个内核、要么在外壳程序里原子加（每个工作组一条原子写），多一次派发且与 CPU 的补丁数对不上时难查 | Vulkan 侧同样把域点数由细分器累加（`poly_heap_alloc_points` 的 `statistic`），外壳的调用数由命令流按网格算 |
| 细分链与几何链共用同一份 GPU 计数缓冲（`panfrost_gs_stats`），按格分开 | C 的两个字段两条路都要写（几何链的 pre-GS 与细分链的前缀和），同一份缓冲才不会漏算其中一条路；两种绘制的字段互不重叠，按格分开即可 | 给细分另建一份缓冲：查询读回要等两份、相加时还要按绘制类型分辨谁写过，多一处出错的机会 | 几何链的四个计数已按 `PIPE_STAT_QUERY_*` 的低 2 位分格（`pan_context.h` 的 `panfrost_gs_stats`），细分那一格排在其后不参与偏移换算 |

# 几何着色器的设计

上级：[几何着色器](README.md)。接口与日志行见 [reference.md](reference.md)。

本模块为图形管线增加几何段。几何段可空；空的几何段与没有几何着色器的管线经过同一条路径，行为不变。Mali-G610 没有几何着色器硬件单元，几何段经 PanVK 的计算模拟执行：D3D12 前端交出顶点、几何与片元各一份 SPIR-V（带外壳与域段时另有它们的各一份，见[外壳与域着色器](../tessellation/design.md)），PanVK 把它们编成计算作业并链接。

## 编译与链接

前端一侧按五步走：

1. 图形管线状态校验 `hGeometryShader`：句柄为空表示没有几何段；非空时须是建成的对象，种类为几何（2），根签名与管线状态的 `hRootSignature` 是同一个。
2. 取内部设备的图形能力。存在几何段而 `geometry_shader` 为假时返回 `E_NOTIMPL`，原因写几何句柄、程序散列、字段与取值，不翻译任何一段。PanVK 在 `geometryShader` 未启用时不认识几何阶段，编译也无法完成。
3. 阶段链接。`d3d12_shader_link_gfx_with_geometry` 分两段对位：顶点输出对几何输入、几何输出对像素输入；规则与没有几何段时的顶点到像素相同。
4. 各段各译一份 SPIR-V。顶点段必有，几何段与片元段只在有对应着色器时翻译；后一段失败时放掉前面已译出的结果。几何段与其余两段共用同一份图形翻译入口，DXBC 容器的几何程序同样可译（`dxil-spirv` 支持 DXBC 的几何阶段），语料里有一份 `gs_5_0`。
5. 调用后端表的 `gfx_shader_compile`，一次编译并链接。几何段为空时几何码流、大小与入口名三项都传空，后端交回的几何句柄也为空。

PanVK 一侧的编译入口 `panvk_d3d12_internal_gfx_shader_compile` 接受顶点段、成对的外壳与域段、可空的几何段与可空的片元段（五段编译，细分两段的约束见[外壳与域着色器](../tessellation/design.md)）：

- 参数核对先于翻译：设备、入口名、码流与大小、四套布局、状态与五个输出句柄齐全；几何段的三项同时为空或同时给出，片元段同样。几何段非空而内部设备没有启用 `geometryShader` 时，入口在译成 NIR 之前写原因、返回 `VK_ERROR_FEATURE_NOT_PRESENT`，PanVK 一次也不调。原因写入口名、物理设备的报告值与内部设备的启用值。
- 各段经共用的前半段译成 NIR：码流头检查、按自己的阶段取 SPIR-V 选项、`vk_spirv_to_nir` 与 `preprocess_nir`。入口名是 SPIR-V 模块里的 `main`。后一段失败时放掉前面已译出的 NIR。
- 按 Vulkan 的阶段次序填一至五份 `vk_shader_compile_info`：顶点、外壳、域、几何、片元。给出的每份都带 `VK_SHADER_CREATE_LINK_STAGE_BIT_EXT`，只有顶点一段时不带。每段的 `next_stage_mask` 指向实际给出的下一段，因此有几何段时顶点段指向几何、没有几何段而有片元段时指向片元。
- 一次 `compile_shaders_polygon_mode` 调用，着色器数 1 至 5。PanVK 的 `compile_shaders` 按阶段次序倒着遍历，先编片元段，再编几何、域、外壳各段，后编顶点段，把片元段的静态插值方式作为下一段的输入；链接在同一次调用里完成，没有单独的链接入口，也不建 Vulkan 管线对象。
- 每份编译信息各带一条推送常量范围，阶段各不同、偏移 0、长度由调用方给。编译状态只含渲染通道状态的视图掩码（D3D12 恒为 0）与多重采样状态的 `sample_shading_enable`（D3D12 恒为假，见[图形阶段编译](../../gfx-shaders/stage-compile/design.md)），其余子状态为空。
- 成功时取各段对象。顶点段取硬件变体 `variants[0]` 与 `info.vs.writes_point_size`；几何段对象同样交回；片元段的五项摘要取该段的 `pan_shader_info.fs`。
- 失败时按段数写一行：两段以上按链接失败写，只有顶点段按编译失败写，返回码原样交出。销毁入口按编译建出的次序收回，先片元段，再几何、域、外壳各段，后顶点段。

顶点段的软件变体：`panvk_vs_sw_variant_needed` 在下一阶段是几何着色器时判为需要，顶点段因此多编一份软件变体。实心管线的几何链只执行它，实际绘制的硬件变体仍是 `variants[0]`；摘要的二进制长度与"是否写点大小"取硬件变体。

## 几何段经 PanVK 的计算模拟

几何段由 PanVK 的 `panvk_nir_lower_gs.c` 降成计算作业：输入图元、最大输出顶点数与输出拓扑取自译出的 SPIR-V 执行模式，发射的图元写进作业自己的输出缓冲，绘制按几何输出继续光栅化。D3D12 前端不参与这一步，也不按几何输出另算顶点数或图元数。

限制：模拟本身的正确性只能在上板时看到。电脑上的单测只核对编译与链接是否成功、各段对象是否交回、摘要字段与签名对位的条数；计算作业的输出、覆盖范围与视口号要经探针读回。

## 启用特性的影响

启用 `geometryShader` 与 `multiViewport` 改变了所有顶点与片元着色器的编译，不止带几何段的管线：

- 启用 `multiViewport` 后，PanVK 的 `panvk_fixed_varying_mask` 与 `panvk_nir_lower_fs_viewport_scissor` 按 `enabled_features->multiViewport` 判断是否排视口号槽、是否按视口号裁剪片元。所有顶点与片元着色器的编译结果随之改变。
- 启用 `geometryShader` 后，`panvk_vs_sw_variant_needed` 在顶点段多判断一次邻接用途。邻接拓扑可能用到软件变体，所有顶点段因此编软件变体。

原先把"只有顶点与像素两段的管线编出的二进制逐字节不变"当作约束，该约束不再成立。理由与代价见下表"启用特性改变所有着色器的编译"一行；代价是上板时要用 `-draw` 组回归核对画面与计数。

两项特性都是设备级：Vulkan 没有按管线开关特性的入口，启用之后内部设备上的全部编译与绘制都按启用位走。vkd3d-proton 同样总是启用这两项，D3D12 在 11_0 级也要求 16 个视口与几何着色器。

## 几何段的语义

- 输入图元、输出拓扑与最大输出顶点数：由几何程序与译出的 SPIR-V 执行模式给出，DDI 参数里没有对应的字段，前端不按语义另算。
- 视口号与层号输出：几何段写 `SV_ViewportArrayIndex` 或 `SV_RenderTargetArrayIndex` 时，
  翻译库把输出译成 Vulkan 的 `ViewportIndex` 或 `Layer` 内建变量，并声明 `MultiViewport`
  或 `Geometry` 能力；输出且执行模型不是几何段时另加扩展
  `SPV_EXT_shader_viewport_index_layer` 与能力 `ShaderViewportIndexLayerEXT`，几何段的
  输出不加。系统值检查按这些能力与内部设备的 `multi_viewport`、`geometry_shader` 及
  `shader_output_viewport_index`、`shader_output_layer` 四项判定：几何段的输出只要求基础
  能力那一项，顶点段的输出还要输出视口号或层号的特性。要求的字段、判定次序与依据见
  [像素系统值](../../gfx-shaders/ps-sysvals/design.md)的"视口号与层号"。四项随几何着色器
  开关在架构 10 上报告；1006 的对应能力位与它的判据见[多视口与裁剪距离](../viewports-clip/design.md)。
- 几何输出比像素输入少一个分量：按[阶段链接与插值](../../gfx-shaders/linkage/design.md)的规则计为未写入并写一行，不拒绝。D3D 规定这类输入的取值未定义，驱动不补值。
- 流输出：几何段可以带流输出声明。带声明的几何程序由[流输出](../stream-output/README.md)的入口建成，声明在那里换算成流输出表，表按几何段的输出签名计算并加在几何段上；第 1～3 条流的声明要内部设备报几何流。带声明的顶点或域程序放在几何句柄里时不算几何段，由流输出的路由判定，本模块的几何判定按"种类 1 与 4 且带流输出"放行。
- 着色器缓存与管线库：有几何段的管线状态不查、不存运行时的着色器缓存（键按段拼，整条管线的流输出表不进键），管线库按条目换用：条目存顶点、几何与像素各段的键、序列化字节与一块链接块，链接块记拓扑类型与几何段输入补丁的控制点数等。原因行的原文是 `graphics pipeline state <管线状态>: geometry stage present (geometry shader hash <几何散列>): the shader cache is not used (the pipeline library stores these stages by entry), the vertex, geometry and pixel stages are translated and compiled together`，同一原因只写一次。命中时写 `pipeline library hit: stage composition <段组成>, topology type <拓扑类型>, stages <阶段名>`，字段与判定次序见[管线库的设计](../../cache/pipeline-library/design.md)的"建管线时取条目"。没有细分的补丁几何段在命中前按链接块的控制点数与本次的拓扑类型再核一次，与未命中路径翻译之后的核对同一口径。

## 带邻接的拓扑

四种带邻接的拓扑（`LINELIST_ADJ` 10、`LINESTRIP_ADJ` 11、`TRIANGLELIST_ADJ` 12、`TRIANGLESTRIP_ADJ` 13）正常绘制。换算、配对与拒绝都在绘制的规则头 `d3d12_draw_rules.h`，表见[绘制的设计](../../draw/draws/design.md)的"规则头"：

- 换算：照 vkd3d-proton 的 `vk_topology_from_d3d12_topology` [参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:4354-4361]，四种原样换成 Vulkan 的 `VK_PRIMITIVE_TOPOLOGY_*_WITH_ADJACENCY`（6～9），经后端表的 `cmd_set_topology` 交给 PanVK 的动态拓扑。四种各成一个拓扑类，不并成一类。
- 与管线状态拓扑类型的配对：D3D12 的拓扑类型没有单独的邻接类，带邻接的线列表与线带配 `LINE`，带邻接的三角形列表与三角形带配 `TRIANGLE`（vkd3d-proton 的 `vk_topology_from_d3d12_topology_type` 同一口径）。不符时照旧写原因跳过。配细分管线状态（`PATCH`）也按不符跳过：D3D11.3 功能规范 8.15 规定启用细分时不能用带邻接的拓扑 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:10636-10638]。
- 图元重启：带邻接的线带与三角形带同不带邻接的两种带一样可以按 `IBStripCutValue` 打开重启，两种带邻接的列表不打开（vkd3d-proton 的 `vk_primitive_topology_supports_restart` [参考: ext-src\vkd3d-proton\libs\vkd3d\vkd3d_private.h:2513-2526]）。
- 没有几何段：邻接顶点只供几何段读取 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:10615-10624]，光栅化只画图元自己的顶点。PanVK 绘制时在 `cmd_gs_bind_passthrough` 里按 `panvk_vs_passthrough_needed` 判：内部设备启用了 `geometryShader`、拓扑带邻接、又没有应用的几何着色器与细分时，绑内部直通几何着色器，它只取图元的顶点交给光栅化。D3D12 内部设备的这几项条件都成立：内部设备启用的 `geometryShader` 取 PanVK 报告的值（`panvk_d3d12_device.c` 的启用名单）；图形管线的编译把设备的启用特性表交给 PanVK（`panvk_d3d12_gfx_shader.c`），`panvk_vs_sw_variant_needed` 因此在启用 `geometryShader` 时为每个顶点段编软件变体，直通几何着色器的第一步要用它；绘制经 `CmdDraw` 等入口进入 `panvk_cmd_draw_body`，绑直通几何着色器的一步在那里。
- 有几何段：邻接顶点作几何段的输入。几何段声明的输入图元（`lineadj`、`triangleadj` 或不带邻接的类型）由 PanVK 按几何着色器的输入类型取每个图元的顶点数。驱动不在绘制时另核几何段的输入图元与拓扑是否相容：D3D12 调试层在建管线状态时核几何段输入与拓扑类型（`D3D12_MESSAGE_ID_CREATEGRAPHICSPIPELINESTATE_GS_INPUT_PRIMITIVE_MISMATCH` [参考: ext-src\ms-directx-headers\repo\include\directx\d3d12sdklayers.h:2702]）；绘制时邻接与否不相容，按 D3D11.3 功能规范 22.3.6 是应用的错误（"otherwise an error will result" [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:19543-19567]），vkd3d-proton 的绘制路径同样不核。
- 编译时的拓扑：建管线状态时交给 PanVK 编译入口的拓扑按拓扑类型取不带邻接的一种（`d3d12_shader_panvk.c` 的 `d3d12_panvk_gfx_topology`，与 vkd3d-proton 的 `vk_topology_from_d3d12_topology_type` 相同），配 `lineadj`、`triangleadj` 输入的几何段也一样。这与 `VUID-VkGraphicsPipelineCreateInfo-pStages-00738`（几何段的输入图元要与输入装配拓扑相容）不冲突：本驱动不建 `VkGraphicsPipelineCreateInfo`，PanVK 的 D3D12 编译入口只用这个值核对它在支持的范围内、补丁列表与外壳和域段成对（`panvk_d3d12_gfx_shader.c`），不进编译结果；绘制时的拓扑是动态状态（`cmd_set_topology` 交带邻接的四种 `*_WITH_ADJACENCY`），几何段每个图元取几个顶点按几何着色器自己声明的输入图元定。
- 仍跳过的子情形：内部设备的图形能力报 `geometryShader` 为假（例如 `RK_VK_GS=0`）或取不到图形能力时，带邻接的绘制写原因（入口、列表、拓扑原值、字段与取值）跳过。图形能力在每个命令列表的绘制状态上取一次（与视口上限共用一份），不在每次绘制时向后端取。Vulkan 只允许启用 `geometryShader` 的设备用带邻接的拓扑（`VUID-VkPipelineInputAssemblyStateCreateInfo-topology-00429` [参考: ext-src\vulkan-docs\chapters\drawing.adoc:113]），PanVK 这时不绑直通几何着色器，按去掉邻接的模式画会把邻接顶点画成图元的顶点。
- 已知差异：线框或点填充（`FillMode` 为 `WIREFRAME`）配带邻接的三角形、没有应用几何段时，PanVK 的多边形模式选路按 `PANVK_PM_SKIP_ADJACENCY` 改按填充画并写一行 `drawn filled: the topology has adjacency`（`panvk_vX_cmd_gs.c` 的 `cmd_gs_bind_polygon_mode`）。这一项在 PanVK 的几何模拟里，D3D12 前端仍然交出拓扑。

## 未细分的补丁作几何段输入

D3D11.3 功能规范 11.8.1 允许没有外壳与域段时用补丁拓扑，只要有几何段或流输出 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:12380]；11.8.1.1："patches arriving at the Geometry Shader cause the GS to be invoked once per patch. Each GS invocation sees all the Control Points of the patch as an array of input vertices" [参考: D3D11_3_FunctionalSpec.htm:12385-12390]。几何着色器以 `InputPatch<T, N>` 声明输入（DXIL 的 `ControlPointPatchN`，N 为 1～32）。

无参考：vkd3d-proton 不收这种管线状态（它只核外壳与域段要补丁拓扑 [参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:5868-5875]），SPIR-V 与 Vulkan 的几何段也没有补丁输入图元（`Geometry` 执行模型的输入图元执行模式只有点、线、带邻接的线、三角形与带邻接的三角形五种），因此没有可照搬的实现。本驱动的做法按 PanVK 几何模拟的取顶点方式推出：模拟里几何段的每个输入图元按"图元号 × 每图元顶点数 + 图元内顶点号"从软件顶点着色器写的顶点输出缓冲取顶点（`src/poly/nir/poly_nir_lower_gs.c` 的 `vertex_id_for_topology_class`，列表图元都是这个式子），补丁就是每图元 N 个顶点的列表，只要模拟知道 N。四处接起来：

1. 翻译库：dxil-spirv 原本对 `ControlPointPatchN` 报错，本项目给它打一个补丁（[dxil-spirv 接入](../../shaders/dxil-spirv/design.md)的"本项目对翻译库的补丁"）：补丁输入的几何段不写输入图元的执行模式，输入数组按 N 声明，`dxil_spv_converter_get_patch_vertex_count` 交出 N。DXIL 与 DXBC（`dcl_inputprimitive patchN`）两路都经过这个补丁。"没有输入图元执行模式"就是补丁输入的标记：五种真实图元都有执行模式，不会与它混淆。补丁在 `dxil_spirv_c.h` 定义 `DXIL_SPV_GPU_WIN_GS_INPUT_PATCH`；`d3d12_shader_dxil.c` 没有这个宏时以 `#error "dxil-spirv lacks packagefiles patch; run mesa/tools/d3d12-subprojects.ps1"` 停止编译，源码树 `subprojects` 里是没打补丁的旧拷贝时在编译期报错，不编出运行时拒绝补丁输入的驱动。
2. 前端翻译：几何段译完之后按 `d3d12_tess_geometry_input_from_spirv` 读输入图元，读不到时从翻译库取控制点数，记在翻译结果的 `geometry_patch_vertices`（`d3d12_shader_dxil.c`）。
3. 管线状态：没有外壳与域段时，拓扑类型是补丁当且仅当几何段以补丁为输入（`d3d12_tess_check_geometry_patch`），不符时回 `E_INVALIDARG` 并写拓扑类型与几何段的输入；控制点数随 `gfx_shader_compile` 交后端，也存进管线状态摘要的 `geometry_patch_vertices` 供绘制核对。编译状态的拓扑是补丁列表。
4. PanVK：D3D12 的编译入口（`panvk_d3d12_gfx_shader.c`）把几何段 NIR 的 `info.gs.input_primitive` 改成 `MESA_PRIM_PATCHES`、`vertices_in` 改成 N（`shader_info` 的 `vertices_in` 位宽因此从 3 位放宽到 6 位）；有执行模式却给了 N，或没有执行模式又没给 N 时按参数不合法拒绝。这一步依赖 `spirv_to_nir` 的宽松：SPIR-V 的有效性规则要求 `Geometry` 执行模型的入口恰好声明一种输入图元执行模式，`spirv-val` 对没有输入图元执行模式的几何段报 `Geometry execution model entry points must specify exactly one of InputPoints, InputLines, InputLinesAdjacency, Triangles or InputTrianglesAdjacency execution modes.`（Vulkan SDK 1.4.363 的 `spirv-val` 实测），而 `spirv_to_nir` 不核这一条、仍然译出 NIR（`vertices_in` 为 0）。单测 `d3d12_gfx_shader_compile_test` 的 `case_geometry_patch_input` 直接经 `panvk_d3d12_shader_spirv_to_nir` 译这份 SPIR-V，锁定这种宽松；上游 `spirv_to_nir` 改成拒绝时该用例先失败。几何模拟按 `MESA_PRIM_PATCHES` 取"图元号 × N + 顶点号"；直接绘制的输入图元数是 `顶点数 / 补丁控制点数`（`panvk_cmd_gs_params.h`，余下不足一个补丁的顶点不画），补丁控制点数取动态状态。PanVK 自己也核对动态的补丁控制点数与几何着色器编译时的输入补丁大小（`poly_gs_info::patch_vertices`）：不同时丢弃这次绘制并限次写 `the patch control point count (value) differs from the input patch size the geometry shader was compiled for`（值是绘制的控制点数），不按编译时的大小越界读顶点输出缓冲。

绘制：拓扑 33～64 配这种管线状态仍交补丁列表与补丁控制点数（绘制一侧设控制点数的那一段与细分管线共用）。拓扑的控制点数与几何段的输入补丁大小不同时跳过并写原因（`d3d12_draw_patch_fits_geometry`）：几何模拟按编译时的 N 取顶点，拓扑的 N 小于它时会越过本次绘制的顶点。

间接绘制（`ExecuteIndirect` 的 `DRAW` 与 `DRAW_INDEXED` 签名，含改列表状态的签名）与直接绘制走同一套绘制前核对，D3D12 前端不另做判定。PanVK 的间接绘制由 GPU 上的 setup 内核按"顶点数 / 补丁控制点数"算输入图元数，与直接绘制同一个函数，控制点数随内核入参交给内核（[Vulkan 几何着色器模拟](../../../vulkan/gs-tess-so/geometry/design.md)的补丁输入一节）。D3D12 的补丁拓扑不开图元重启。

仍不支持的子情形：

- 补丁拓扑配几何段而光栅化打开：电脑上 Windows 的 D3D12 运行时（WARP、调试层打开）在驱动之前以 `E_INVALIDARG`（0x80070057）拒绝这种管线状态。首次观察时的管线状态（探针 `gts_patch_gs` 的早期形态，`stage=setup` 行原文 `pso_hr=0x80070057 shader=gts_adj_vs,gts_patch_gs,gts_color_ps`）：顶点段 `gts_adj_vs`、几何段 `gts_patch_gs`（`InputPatch<,3>`）、像素段 `gts_color_ps`，拓扑类型 `PATCH`，深度与模板关（`DepthEnable=FALSE`、`DSVFormat=DXGI_FORMAT_UNKNOWN`），一个 `R8G8B8A8_UNORM` 渲染目标；当时的流输出声明与 `RasterizedStream` 没有留下记录。调试层原文：`ID3D12Device::CreateGraphicsPipelineState: Rasterization Unit is enabled (PixelShader is not NULL or Depth/Stencil test is enabled and RasterizedStream is not D3D12_SO_NO_RASTERIZED_STREAM) but the input topology type is patch. You need either a Hull Shader and Domain Shader, or a Geometry Shader.`（`D3D12_MESSAGE_SEVERITY_ERROR`、`D3D12_MESSAGE_CATEGORY_STATE_CREATION`，消息号 658）。原文后半句与"带着几何段也拒"字面矛盾，因此在同一份几何段上按配置分别再建一次（WARP、调试层打开）：有像素段而没有流输出、有像素段且 `RasterizedStream` 为 0、没有像素段而深度测试打开，三种都回 `E_INVALIDARG` 并报同一条；去掉像素段与深度（不论有没有流输出、`RasterizedStream` 取 0 还是 `D3D12_SO_NO_RASTERIZED_STREAM`），或有像素段而 `RasterizedStream` 为 `D3D12_SO_NO_RASTERIZED_STREAM`，都建成；同一几何段逻辑改三角形输入、带像素段的一份建成。结论：运行时按"光栅化单元打开且拓扑类型是补丁、没有外壳与域段"拒绝，几何段不改变结论，原文后半句的"or a Geometry Shader"不成立。补丁输入的几何段只能配流输出或不光栅化；光栅化形态的探针（按三个控制点画三角形、判颜色与位置）因此无法在 Windows 上建出，不加。驱动一侧不为光栅化另做拒绝，交到驱动时仍然绘制。
- 补丁输入的几何段配多边形模式：同上，运行时不交来光栅化的这类管线状态。
- 补丁输入的几何段配视图实例化：与其它几何段相同，走逐视图展开（[视图实例化](../../cmd-12x/view-instancing/design.md)），不另做处理；逐视图的每一份编译都带同一个控制点数（`d3d12_pipeline_gfx_test` 的 `case_untessellated_patch` 核对）。

## 边界说明

- 限制：`d3d12_pipeline.h` 里仍有一句注释称图形管线状态只做顶点与像素两段，与现状不符；该句不影响行为。
- 限制：`d3d12_vertex_input_vk.h` 含 Vulkan 头，与前端库不引 Vulkan 头的约定不同；该包含不是几何段引入的。
- 限制：网格与放大着色器的建着色器入口、管线状态句柄与翻译归[网格与放大着色器](../../advanced/mesh-shaders/README.md)，本模块的翻译入口也接受这两段。外壳与域两段的建着色器入口、管线状态句柄与翻译归[外壳与域着色器](../tessellation/README.md)；几何段与细分段的组合（细分输出作几何段输入）的判定也在该模块。未细分的补丁作几何段输入见上一节；补丁直送流输出归[流输出](../stream-output/design.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 三段在一次编译调用里链接，几何段可空 | 链接只在 PanVK 的这一次调用里完成；顶点输出与几何输入、几何输出与像素输入的对位要由同一次编译取得。空的几何段转交同一个入口，旧的两段路径行为不变 | 为几何段另开一个编译入口；分两次调用再另行链接 | PanVK 的 `compile_shaders` 按阶段次序倒着遍历并在调用内链接 |
| 启用 `geometryShader` 与 `multiViewport`，接受它们改变所有顶点与片元着色器的编译 | D3D12 在 11_0 级要求 16 个视口与几何着色器；启用特性是设备级，Vulkan 没有按管线切换的入口；vkd3d-proton 同样总是启用 | 只为带几何段的管线启用；按管线裁剪特性（设备级特性无法按管线切换）；不启用而按软件模拟另接一套 | `panvk_fixed_varying_mask` 与 `panvk_nir_lower_fs_viewport_scissor` 按 `enabled_features->multiViewport` 判断；`panvk_vs_sw_variant_needed` 在启用 `geometryShader` 时为邻接用途判为需要。代价：上板 `-draw` 组回归 |
| 几何段只交 SPIR-V，模拟归 PanVK | 几何段降成计算作业的实现已在上游编译路径里；前端再降一次会有两份实现与两套错误路径 | 前端自己把几何段降成计算作业 | `panvk_nir_lower_gs.c` 与 `compile_shaders` 的阶段次序 |
| 几何输出少一个分量按未写入计并写一行，不拒绝 | D3D 规定取值未定义；与顶点到像素的现有规则同一口径，流输出与后续阶段仍能建成 | 拒绝该管线；补常量 0 | D3D11.3 功能规范 4.4.3.2 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:1567-1568] |
| 存在几何段而内部设备没有 `geometryShader` 时返回 `E_NOTIMPL`，并写原因 | 特性未启用时 PanVK 不认识几何阶段，模拟路径编不出；拒绝比建成后绘制错乱更早暴露 | 照建，绘制时再失败 | PanVK 的编译入口在译成 NIR 之前按该特性拒绝 |
| 补丁输入的几何段：翻译库不写输入图元的执行模式，控制点数经 PanVK 的 D3D12 编译入口交给几何模拟（无参考） | SPIR-V 与 Vulkan 的几何段没有补丁输入图元；几何模拟取顶点的式子对每图元 N 个顶点的列表本来就成立，只差 N；N 在几何着色器里是编译时常量 | 写一个现有的输入图元执行模式再加数组长度（会被当成那种图元，取错个数）；把补丁按点列表画、几何段里自己算补丁号（静态形状下多出的调用会多画图元）；拒绝（vkd3d-proton 的做法） | D3D11.3 功能规范 11.8.1.1 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:12385-12390]；`src/poly/nir/poly_nir_lower_gs.c` 的 `vertex_id_for_topology_class` |
| 建成的管线状态记几何句柄与几何键摘要，销毁时与顶点、片元一起交回 | 运行时在管线状态建成之后立即销毁着色器对象；对象必须自己持有各段编译结果，直到绘制绑定取用 | 绘制时按着色器句柄重新取得几何段 | 开发板实测的建拆次序（[图形阶段编译](../../gfx-shaders/stage-compile/design.md)） |

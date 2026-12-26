# 像素系统值与输出选项的设计

上级：[像素着色器系统值](README.md)。

## 系统值表

图形管线状态在翻译之前，对每段着色器的输入、输出与补丁常量三组 DDI 签名条目（补丁常量一组只在外壳与域的签名里，方向随阶段：外壳是输出、域是输入）调 `d3d12_shader_dxil_check_gfx_sysvals`，并把 `pfnCreatePipelineState` 已取到的内部设备图形能力（`struct d3d12_gfx_caps`，见[设备模式](../../backend/device-mode/design.md)）一并交给它。判定只看条目的 `SystemValue`（`D3D10_SB_NAME` [SDK: um/d3d12TokenizedProgramFormat.hpp:2150-2177]）与四项能力，DXIL 与 DXBC 同一张表，不读着色器代码。23、24、25 三项无条件拒绝；4 与 5 按翻译库要声明的 SPIR-V 能力判定（见[视口号与层号](#视口号与层号)）；细分因子、`SV_DomainLocation`、`SV_OutputControlPointID` 与 `SV_PrimitiveID` 不在拒绝表里；其余取值放行，翻译库不支持的写法由转换失败报告。参考实现 vkd3d-proton 在翻译前不做系统值检查，直接安装回调并转换 [参考: ext-src\vkd3d-proton\libs\vkd3d-shader\dxil.c:1600-1630]；本驱动多这一步，是因为内部设备可能不启用这几项能力，建成之后也画不对。拒绝回 `E_NOTIMPL`，原因写出阶段、输入或输出、条目序号、寄存器、掩码、取值、名字，视口号与层号另写译出的能力、缺的字段与四项能力的实际取值。

放行项由翻译库直接发 SPIR-V 的内建变量，不经过位置号回调 [参考: mesa\src\mesa-26.0.8\subprojects\dxil-spirv\dxil_converter.cpp:5171-5250]：

| 系统值 | 方向 | SPIR-V | 说明 |
|---|---|---|---|
| `SV_Position` | 像素输入 | 内建 `FragCoord` | 像素的输入侧；顶点的输出是内建 `Position` |
| `SV_IsFrontFace` | 像素输入 | 内建 `FrontFacing` | |
| `SV_PrimitiveID` | 像素输入 | 内建 `PrimitiveId`，按平直插值 | |
| `SV_Target` | 像素输出 | 位置号＝语义索引（`start_row`） | 不是内建变量；双源时见下一节 |
| `SV_Depth` | 像素输出 | 内建 `FragDepth`，执行模式 `DepthReplacing` | |
| `SV_DepthGreaterEqual` | 像素输出 | 内建 `FragDepth`，执行模式 `DepthReplacing` 加 `DepthGreater` | |
| `SV_DepthLessEqual` | 像素输出 | 内建 `FragDepth`，执行模式 `DepthReplacing` 加 `DepthLess` | |
| `SV_Coverage` | 像素输入 | 内建 `SampleMask` | 输入经 `dx.op.coverage` 取（[不进签名的系统值](#不进签名的系统值)） |
| `SV_Coverage` | 像素输出 | 内建 `SampleMask` | |
| `SV_SampleIndex` | 像素输入 | 内建 `SampleId`，能力 `SampleRateShading`，按采样执行 | 输入经 `dx.op.sampleIndex` 取 |
| `SV_StencilRef` | 像素输出 | 内建 `FragStencilRefEXT`，执行模式 `StencilRefReplacingEXT`，能力 `StencilExportEXT`，扩展 `SPV_EXT_shader_stencil_export` | 驱动不把该能力报成已支持，模板输出仍然编进 Mali 二进制（[PanVK 一侧](#PanVK%20一侧)的"模板输出"）；1004 的回答归能力回答模块（`D12-LOAD-CAPS`），图形管线状态按同一回答决定能否建成 |

无条件拒绝的三项（输入与输出两侧都查，原因串不随能力取值改变）：

| `SystemValue` | 名字 | 原因后半句 |
|---|---|---|
| 23 | `SV_Barycentrics` | `barycentrics are not reported by this driver` |
| 24 | `SV_ShadingRate` | `variable rate shading is not reported by this driver` |
| 25 | `SV_CullPrimitive` | `mesh shaders are not reported by this driver` |

### 视口号与层号

翻译库按系统值、方向与执行模型声明 SPIR-V 能力：`RenderTargetArrayIndex`（4）与
`ViewportArrayIndex`（5）的输入与输出都要一项基础能力（4 要 `Geometry`、5 要
`MultiViewport`），输出且执行模型不是几何段时另加扩展 `SPV_EXT_shader_viewport_index_layer`
与能力 `ShaderViewportIndexLayerEXT`；输入按平直插值，不加别的能力 [参考:
mesa\src\mesa-26.0.8\subprojects\dxil-spirv\dxil_converter.cpp:5274-5309]。
打开这些能力的 Vulkan 项：`Geometry` ← `geometryShader`、`MultiViewport` ←
`multiViewport`、`ShaderViewportIndexLayerEXT` ← 扩展 `VK_EXT_shader_viewport_index_layer`
[参考: mesa\src\mesa-26.0.8\src\vulkan\registry\vk.xml:31452、31568、31625]。
内部设备启用前两项；扩展只在物理设备上报告，PanVK 把 `shaderOutputViewportIndex`、
`shaderOutputLayer` 与扩展按同一个判断一起报告或一起不报（`panvk_lvout.h` 文件头与
`panvk_lvout_caps`）。现有的 `OpCapability` 检查与 `vk_spirv_to_nir` 因此都放行。

| `SystemValue` | 方向与阶段 | 译出的能力 | 要求的字段 |
|---|---|---|
| 5 | 任何方向 | `MultiViewport` | `multi_viewport` |
| 5 | 输出且阶段不是几何段 | 另加 `ShaderViewportIndexLayerEXT` | `shader_output_viewport_index` |
| 4 | 任何方向 | `Geometry` | `geometry_shader` |
| 4 | 输出且阶段不是几何段 | 另加 `ShaderViewportIndexLayerEXT` | `shader_output_layer` |

判定次序：图形能力结构为空时拒绝，原因写 `graphics capabilities unavailable`；否则按上表
逐行取要求的字段，全部为真时放行，任一为假时拒绝。原因写出条目（阶段、方向、序号、
寄存器、掩码、`SystemValue` 与名字）、译出的能力、要求的字段、为假的字段（0 的那几项）
与四项能力的实际取值，例如
`…has SystemValue=4 (SV_RenderTargetArrayIndex); the translated SPIR-V declares Geometry
and ShaderViewportIndexLayerEXT; the fields it needs are geometryShader and
shaderOutputLayer, and these are 0: shaderOutputLayer; the internal device has
geometryShader=1 multiViewport=1 shaderOutputViewportIndex=1 shaderOutputLayer=0`。计数键
沿用 `sysval viewport array index` 与 `sysval render target array index`。

顶点段写视口号而管线带几何段时（顶点段的输出交给几何段，不进光栅化）按上表仍然判定：
顶点段的输出是非几何段的输出，要 `shader_output_viewport_index`。这样的输出不参与阶段
链接的位置号表（[阶段链接与插值的设计](../linkage/design.md)）。

像素输入的 `SV_ClipDistance` 与 `SV_CullDistance`（2、3）放行：D3D 允许像素着色器读它们，翻译库发片元阶段的 `ClipDistance`、`CullDistance` 输入。设备不报 `shaderClipDistance`、`shaderCullDistance` 时，SPIR-V 声明的 `ClipDistance`、`CullDistance` 能力不在设备的能力集里，由编译入口拒绝。

## 三个输出选项

三个选项只对像素阶段设置，顶点与计算不设，通用选项（八项）不变。单测核对未用到相应写法的语料编出的 SPIR-V 不变（计算语料的十二份编译用例与顶点语料仍按原样通过）。

### 降为辅助线程

D3D12 的 `discard` 语义是：该像素此后按辅助线程继续执行，输出被丢弃。翻译库把 `dx.op.discard` 发成 `OpDemoteToHelperInvocation`（有条件时条件作为操作数），并在模块里加扩展 `SPV_EXT_demote_to_helper_invocation` 与能力 `DemoteToHelperInvocation` [参考: mesa\src\mesa-26.0.8\subprojects\dxil-spirv\opcodes\dxil\dxil_pixel_ops.cpp:33-49]。Vulkan 1.3 起 `shaderDemoteToHelperInvocation` 是核心特性，内部逻辑设备所在的版本恒有。因此本驱动恒设 `SHADER_DEMOTE_TO_HELPER`（`supported` 为真）。参考实现同样恒设：vkd3d-proton 的 `vkd3d_init_shader_extensions` 无条件加 `SPV_EXT_DEMOTE_TO_HELPER_INVOCATION` 目标扩展 [参考: ext-src\vkd3d-proton\libs\vkd3d\device.c:10107-10108]，`dxil.c` 见到该扩展就设选项 [参考: ext-src\vkd3d-proton\libs\vkd3d-shader\dxil.c:1044-1053]。

`[earlydepthstencil]` 与该选项无关：程序标志的 `EARLY_DEPTH_STENCIL` 位让翻译库发执行模式 `EarlyFragmentTests` [参考: mesa\src\mesa-26.0.8\subprojects\dxil-spirv\dxil_converter.cpp:7018-7040]。带 `SV_Coverage` 输出等晚段敏感输出的着色器不自动发早段模式，按标志发。

### 双源混合

`DUAL_SOURCE_BLENDING` 在混合状态的目标 0 用了双源混合因子（`BlendEnable` 且写掩码非 0 且四个因子之一是 `SRC1_COLOR`、`INV_SRC1_COLOR`、`SRC1_ALPHA`、`INV_SRC1_ALPHA`）时设。翻译库设了该选项后，把 `SV_Target0` 与 `SV_Target1` 发成位置号 0 的 `Index` 0 与 1，并把位置号 2 以上的输出屏蔽 [参考: mesa\src\mesa-26.0.8\subprojects\dxil-spirv\dxil_converter.cpp:4901、5010-5019]。不用双源时不设该选项，`SV_Target` 按语义索引定位置号——与参考实现相同：vkd3d-proton 由混合状态计算 `is_dual_source_blending` [参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:4204-4216、5719]，为真才设选项 [参考: ext-src\vkd3d-proton\libs\vkd3d-shader\dxil.c:1348-1356]。

混合状态的判断归图形管线状态的组装（`D12-PSO`）：组装按混合状态填变体键的 `dual_source_blending`，随键与两个翻译参数一起交给翻译入口。键为空时（翻译入口直接调用）按不用双源翻译。

双源混合在内部设备上要启用 `dualSrcBlend` 一项特性：Vulkan 规定没有启用它时混合因子不得是 SRC1 系列。着色器一侧（`Index` 装饰、Mali 编译器的第二个颜色输出）不读启用特性。启用特性的名单与依据见[设备模式](../../backend/device-mode/design.md)的"启用特性"。

### 光栅器采样数

`RASTERIZER_SAMPLE_COUNT` 把光栅器的采样数交给翻译库：翻译库用这个数回答 `GetRenderTargetSampleCount`，并计算 `GetSamplePosition` 的非纹理侧 [参考: mesa\src\mesa-26.0.8\subprojects\dxil-spirv\opcodes\dxil\dxil_sampling.cpp:1941-1995]。本驱动按立即数设（`spec_constant` 为假）。参考实现把采样数作为立即数参数随管线传入：`state.c` 取采样描述的 `Count` 生成 `RASTERIZER_SAMPLE_COUNT` 参数 [参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:5485、5694-5697]，`dxil.c` 见到该参数就设选项 [参考: ext-src\vkd3d-proton\libs\vkd3d-shader\dxil.c:1372-1384]。

不设该选项时，翻译库把采样数按特化常量发出（`SpecId 0`）[参考: mesa\src\mesa-26.0.8\subprojects\dxil-spirv\opcodes\converter_impl.hpp:734-735]，着色器用到这两个操作时结果不对。因此管线组装填好之后（按 `SampleDesc.Count`）恒非 0、恒设；为 0（组装还没有填，或翻译入口直接调用）时不设该选项。

读 `SV_SampleIndex` 的像素着色器在单采样渲染目标（`SampleDesc.Count=1`）上照建。运行时交来的 DDI 条目的 `Register` 是 `0xffffffff`（开发板实测），阶段链接把它记作系统值、不给位置号（[阶段链接与插值的设计](../linkage/design.md)）。图形管线状态现在只收单采样，`SampleDesc.Count` 大于 1 的管线状态在组装时拒绝（开发板实测：`SampleDesc.Count=4 Quality=0 is not supported, only one sample (Count 1 or 0) is accepted`，回 `E_INVALIDARG`），与像素着色器读不读采样号无关；多重采样的管线状态归渲染目标与绘制一侧。

采样数与双源一样进变体键、由管线组装填（归 `D12-PSO`）。键的两个字段与翻译入口的两个参数取值一致；`d3d12_gfx_shader_key_equal` 逐项比较，两份键只差双源或采样数时不是同一个键。

## 不进签名的系统值

SM 6.0 的像素着色器里，部分系统值不写进签名，而由编译器换成 `dx.op.*` 操作码调用，DDI 条目里因此没有它们：

- `SV_Coverage` 的输入经 `dx.op.coverage` 取，不进输入签名；`SV_SampleIndex` 的输入经 `dx.op.sampleIndex` 取，在输入签名里有一项、不占寄存器（电脑上 dxc 按 `ps_6_0` 实测）。翻译库把两个操作码分别发成内建 `SampleMask` 与 `SampleId` [参考: mesa\src\mesa-26.0.8\subprojects\dxil-spirv\opcodes\dxil\dxil_pixel_ops.cpp:298-323]，两者的能力设备都报。
- `SV_InnerCoverage` 的输入经 `dx.op.innerCoverage` 取，翻译库发内建 `FullyCoveredEXT` 与能力 `FragmentFullyCoveredEXT`；`SV_ViewID` 同样经操作码取，声明多视图的能力。

这类系统值由 PanVK 编译入口的 SPIR-V 能力核对把关：码流里的 `OpCapability` 不在设备的能力集里时拒绝并写能力名（[编译接入](../../shaders/compile-hook/design.md)）。`FragmentFullyCoveredEXT` 要 `VK_EXT_conservative_rasterization`，PanVK 不报，因此读 `SV_InnerCoverage` 的像素着色器在这里被拒绝。

## PanVK 一侧

翻译出的 SPIR-V 由 PanVK 的图形编译入口编成 Mali 二进制（`src/panfrost/vulkan/panvk_d3d12_gfx_shader.c`，两段在一次调用里链接，见[图形阶段编译的设计](../stage-compile/design.md)）。本节写模板输出、按采样执行、片元段摘要与提前深度的取舍。

### 模板输出

`SV_StencilRef` 的 SPIR-V 带能力 `StencilExportEXT`，但驱动不在编译选项里打开它。`vk_spirv_to_nir` 把调用方给的 `spirv_to_nir_options` 复制一份后无条件把 `.capabilities` 换成设备报出的能力表 [参考: mesa\src\mesa-26.0.8\src\vulkan\runtime\vk_nir.c:118-146]，而 PanVK 不报 `VK_EXT_shader_stencil_export`（`src/panfrost/vulkan/` 下没有这个扩展名），`panvk_get_spirv_options` 也不填 `.capabilities`。因此在图形编译的选项副本里置这一位不生效；改 `panvk_get_spirv_options` 或让设备报出扩展会改变整个 Vulkan 驱动的能力口径，本模块不做。

功能不受阻，链路分三段：

- SPIR-V 前端的"已实现能力"表里 `StencilExportEXT` 为真；设备报出为假时只按不支持写一行警告，不失败（`vtn_fail_if` 只针对未实现的 capability）。编译入口在译成 NIR 之前按设备的能力集核对码流声明的能力，不报告的一律拒绝，唯独对 `StencilExportEXT` 放行（`panvk_d3d12_shader.c` 的能力核对），判定留给前端按 1004 做[参考: mesa\src\mesa-26.0.8\src\compiler\spirv\spirv_to_nir.c:183、:5324-5332]。
- `FragStencilRefEXT` 内建无条件映射为 `FRAG_RESULT_STENCIL`，执行模式 `StencilRefReplacingEXT` 只断言片元阶段 [参考: mesa\src\mesa-26.0.8\src\compiler\spirv\vtn_variables.c:1132-1135] [参考: mesa\src\mesa-26.0.8\src\compiler\spirv\spirv_to_nir.c:5683-5685]。
- Mali 编译器由 `FRAG_RESULT_STENCIL` 置 `info.fs.writes_stencil` [参考: mesa\src\mesa-26.0.8\src\panfrost\compiler\pan_compiler.c:203-208]，绘制一侧按这一位设 `stencil_from_shader` [参考: mesa\src\mesa-26.0.8\src\panfrost\vulkan\csf\panvk_vX_cmd_draw.c:2505]。

因此 `SV_StencilRef` 在 D3D12 的图形编译里可用，1004 的 `ShaderSpecifiedStencilRef` 由[能力回答](../../loading/caps/design.md)报真。图形管线状态读同一个查询：像素段写模板参考值而 1004 报假时回 `E_NOTIMPL` 并写原因，报真时建成（[接口](reference.md)的"能力回答与管线建成"）。

运行时另按驱动等级决定是否采用 1004 的这一位，规则见[运行时对能力的查询](../../loading/caps/platform.md)的"1004 的模板参考值与驱动等级"：

- 运行时只在驱动报的最高等级（1074 的回答）不低于 `11_1` 时，把 1004 的 `ShaderSpecifiedStencilRef` 交给公共 API 的 `PSSpecifiedStencilRefSupported` [SDK: um/d3d12.h:2527]。建图形管线状态时，像素段要求写模板参考值而这一项为假，运行时在调用驱动之前以 `E_INVALIDARG`（`0x80070057`）拒绝。依据：x64 版 `D3D12Core.dll` 10.0.26100.9549，电脑上反汇编。
- 开发板实测（`RK_D3D12_LEVEL=11_0`，1074 回答 `11_0`）：1004 的回答是 `DataSize=64`、`StencilRef=TRUE`，运行时报 `PSSpecifiedStencilRefSupported=0`。像素段写 `SV_Target0` 与 `SV_StencilRef` 的管线状态，带 `D24_UNORM_S8_UINT` 深度模板格式的一份与不带深度模板格式的一份都返回 `0x80070057`、设备不移除，驱动没有收到这两份的 `pfnCalcPrivatePipelineStateSize` 与 `pfnCreatePipelineState`；同一深度模板格式下写 `SV_Depth` 的一份建成。拒绝与深度模板格式无关。
- 电脑上 WARP（最高等级在 `12_0` 以上）报 `PSSpecifiedStencilRefSupported=1`，上面两份管线状态都建成。

因此在驱动等级为 `11_0` 的设备上，写 `SV_StencilRef` 的管线状态到不了本驱动；上面的编译链路与驱动一侧的建成判定，在驱动等级报到 `11_1` 及以上时才被走到。探针 `-gsh` 的 `stencilref` 一项按运行时报告的 `PSSpecifiedStencilRefSupported` 分两支（[探针：图形](../../testing/probe-graphics/README.md)的"`gsh_pssv` 各项的期望返回码"）。

### 按采样执行

`SV_SampleIndex` 发内建 `SampleId` [参考: mesa\src\mesa-26.0.8\src\compiler\spirv\vtn_variables.c:1009-1012]，按采样插值的输入带 `Sample` 修饰。SPIR-V 前端在片元阶段按这两个条件自己置 `uses_sample_shading`，不需要管线状态另有开关 [参考: mesa\src\mesa-26.0.8\src\compiler\spirv\spirv_to_nir.c:7625-7663]；PanVK 编片元段时只按管线状态的 `sample_shading_enable` 再置位一次、不覆盖 [参考: mesa\src\mesa-26.0.8\src\panfrost\vulkan\panvk_vX_shader.c:1967-1968]。

图形编译入口按零值构造多重采样状态：D3D12 没有 Vulkan 的 `sampleShadingEnable` 管线状态开关，这一位恒为假，按采样执行不因此丢失。编译结果是 `info.fs.sample_shading` [参考: mesa\src\mesa-26.0.8\src\panfrost\compiler\pan_compiler.c:212]；绘制一侧在采样数大于 1 时按它设 `evaluate_per_sample` [参考: mesa\src\mesa-26.0.8\src\panfrost\vulkan\csf\panvk_vX_cmd_draw.c:2752-2757]，采样数由图形管线状态按 `SampleDesc.Count` 填。

### 片元段摘要

图形编译入口经 `struct panvk_d3d12_gfx_shader_info`（`src/panfrost/vulkan/panvk_d3d12.h` 的子头 `panvk_d3d12_api_shader.h`）交出片元段的五项。五项都取该段硬件变体的 `pan_shader_info.fs`，没有片元段时全为假：

| 摘要项 | 取值 | 含义 |
|---|---|---|
| 写深度 `fragment_writes_depth` | `fs.writes_depth` | `SV_Depth`、`SV_DepthGreaterEqual`、`SV_DepthLessEqual` 三种写法都在内。编译结果只有这一位，不区分保守方向 |
| 写模板 `fragment_writes_stencil` | `fs.writes_stencil` | `SV_StencilRef`；绘制一侧据此设 `stencil_from_shader` |
| 写覆盖 `fragment_writes_coverage` | `fs.writes_coverage` | `SV_Coverage` 输出；绘制一侧据此设 `shader_modifies_coverage` [参考: mesa\src\mesa-26.0.8\src\panfrost\vulkan\csf\panvk_vX_cmd_draw.c:2759-2761] |
| 按采样执行 `fragment_sample_shading` | `fs.sample_shading` | 见"按采样执行" |
| 提前深度测试 `fragment_early_fragment_tests` | `fs.early_fragment_tests` | 只表示着色器显式要求提前深度（`[earlydepthstencil]`）。不取"不妨碍提前深度"的 `can_early_z`：后者只是可能性，实际结果还取决于深度模板状态、遮挡查询、alpha 转覆盖与 ZS tilebuf 读 |

### 提前深度的取舍

写深度、写模板、写内存的着色器在绘制时被强制延后，取值规则在编译时算成一张表、绘制时查表 [参考: mesa\src\mesa-26.0.8\src\panfrost\lib\pan_earlyzs.c:37-114]：

- 写深度或写模板：提前更新与提前剔除都推迟到着色器之后 [参考: mesa\src\mesa-26.0.8\src\panfrost\lib\pan_earlyzs.c:49-51]。
- 写内存：提前剔除推迟（副作用执行前不能被剔除），提前更新不受它影响 [参考: mesa\src\mesa-26.0.8\src\panfrost\lib\pan_earlyzs.c:78-81]；绘制一侧另按 `writes_global` 关闭"允许提前剔除" [参考: mesa\src\mesa-26.0.8\src\panfrost\vulkan\csf\panvk_vX_cmd_draw.c:2735]。
- 显式 `[earlydepthstencil]` 压过以上两条：提前更新与提前剔除都被强制，代价是深度与模板的写在 NIR 降低里被丢弃 [参考: mesa\src\mesa-26.0.8\src\panfrost\compiler\pan_nir_lower_fs_outputs.c:167-188]。这是按应用显式要求的取舍。

摘要的"提前深度测试"一位只报着色器显式要求的那一种，绘制一侧的实际取舍不折进摘要。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 深度、覆盖掩码、采样号、模板参考值放行 | 翻译库直接发内建变量与执行模式，Mali 编译器认 `FragDepth` 与 `FragStencilRefEXT`；这是 D3D12 像素着色器的常规写法 | 继续按"本段不做"拒绝 | `dxil_converter.cpp` 的内建变量发射；`docs/d3d11/optional/stencil-ref/README.md` 的同项能力 |
| PanVK 一侧不改设备报出的能力 | `FragStencilRefEXT` 到 Mali 二进制的链路完整，编译入口的 SPIR-V 能力核对对 `StencilExportEXT` 一项放行，写模板参考值的管线由前端按 1004 判定；改报出项会改变整个 Vulkan 驱动的能力口径 | 让内部设备报出 `VK_EXT_shader_stencil_export`；在编译入口另造能力表并直接调 `spirv_to_nir`（要自己补 `vk_spirv_to_nir` 之后的 NIR 处理） | `vk_nir.c` 的能力表覆盖；`spirv_to_nir.c` 的 `implemented_capabilities` |
| 按 DDI 的 `SystemValue` 一张表判定：23、24、25 三项无条件拒绝，4 与 5 按视口号与层号的能力判定，其余放行 | DDI 条目在两种字节码里相同，不必读代码；参考实现不做白名单 | 在反汇编文本里扫 `"SV_` 字符串对照白名单（不进签名的系统值扫不到，资源名一类字符串会误中，D3D 合法的像素输入裁剪距离被拒） | vkd3d-proton 的 `vkd3d_shader_compile_dxil`；[SDK: um/d3d12TokenizedProgramFormat.hpp:2150-2177] |
| 不进签名的系统值按 SPIR-V 能力判 | 它们在 DDI 条目里没有，只在译出的码流里留下能力声明 | 另立一张操作码表 | `spirv_to_nir.c` 对设备未报的能力只警告 |
| 拒绝原因写出条目、取值与缺的能力 | 上板测试串行进行，日志要能看出是哪一项、缺什么 | 只写"不支持" | 本驱动的拒绝日志口径 |
| 双源与采样数不设时不下发选项 | 翻译库的缺省与"不设"相同；与参考实现的设法一致 | 恒设两个选项 | `vkd3d-proton` 的 `state.c` 与 `dxil.c` |
| 采样数按立即数、不按特化常量 | 不设时翻译库按 `SpecId 0` 发特化常量，着色器用到时结果不对；管线组装填好后恒有确定值 | 交给管线在特化常量里填 | `converter_impl.hpp` 的缺省值 |
| 输入侧的系统值经操作码到达也放行 | 操作码与签名元数据是同两个系统值的两种写法；翻译库对两者发同一个内建变量 | 按操作码另立一张表 | `dxil_pixel_ops.cpp` 的 `emit_sample_index_instruction` 与 `emit_coverage_instruction` |

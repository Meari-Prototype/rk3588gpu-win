---
id: D12-GSH-PSSV
title: 像素着色器系统值
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.h
  - mesa:src/panfrost/d3d12/d3d12_gfx_shader_key.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_shader.h
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_gfx_shader_compile_test.c
---
# 像素着色器系统值

像素阶段的系统值表：放行的系统值与拒绝的系统值、拒绝原因的归属、翻译库为放行项发出的 SPIR-V 内建变量与执行模式，像素输出的三个翻译选项（降为辅助线程、双源混合、光栅器采样数），以及 PanVK 一侧的模板输出、按采样执行与片元段摘要。

- 代码在 mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c`（系统值表与三个输出选项的设置）与 `d3d12_shader_dxil.h`（图形翻译入口的声明），变体键在 `d3d12_gfx_shader_key.h`；PanVK 一侧的摘要与编译在 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` 与 `panvk_d3d12.h`。

系统值在 DDI 签名条目里是 `D3D10_SB_NAME` 的编号。图形管线状态在翻译之前对每段的 DDI 签名条目调 `d3d12_shader_dxil_check_gfx_sysvals`，按一张编号表拒绝本驱动未报的能力所需的系统值：23 `SV_Barycentrics`、24 `SV_ShadingRate`、25 `SV_CullPrimitive` 三项无条件拒绝，4 `SV_RenderTargetArrayIndex` 与 5 `SV_ViewportArrayIndex` 按视口号与层号的能力判定，其余放行（[设计](design.md)）。输入、输出与补丁常量三组都查（外壳与域的第三组是补丁常量，方向随阶段，归[外壳与域着色器](../../gs-tess-so/tessellation/README.md)），细分因子、`SV_DomainLocation`、`SV_OutputControlPointID` 与 `SV_PrimitiveID` 不在拒绝表里。放行项由翻译库直接发 SPIR-V 的内建变量；不进签名的系统值由 PanVK 编译入口按 SPIR-V 能力核对。两处拒绝都回 `E_NOTIMPL`。

`discard` 的 D3D12 语义与此相同：像素此后按辅助线程继续执行，输出被丢弃。翻译库把 `dx.op.discard` 发成 `OpDemoteToHelperInvocation`，像素阶段恒设降为辅助线程的选项（[设计](design.md)的"三个输出选项"）。

## 职责

- 负责：像素阶段的系统值表。放行十个：`SV_Position`、`SV_IsFrontFace`、`SV_PrimitiveID`、`SV_Target`、`SV_Depth`、`SV_DepthGreaterEqual`、`SV_DepthLessEqual`、`SV_Coverage`（输入与输出）、`SV_SampleIndex`、`SV_StencilRef`；每个放行项对应的 SPIR-V 内建变量与执行模式见[设计](design.md)的系统值表。按 DDI 的 `SystemValue` 拒绝 23 `SV_Barycentrics`、24 `SV_ShadingRate`、25 `SV_CullPrimitive` 三项；4 `SV_RenderTargetArrayIndex` 与 5 `SV_ViewportArrayIndex` 按翻译库要声明的 SPIR-V 能力与内部设备的四项能力判定（见[设计](design.md)的"视口号与层号"）：能力不足时拒绝，四项都为真时放行。输入、输出与补丁常量三组都查（补丁常量一组只在外壳与域的签名里，方向随阶段）；原因以 `graphics shader: ` 开头，写出条目与取值，视口号与层号另写译出的能力、缺的字段与四项能力的实际取值。其余取值（含像素输入的 `SV_ClipDistance`、`SV_CullDistance`）放行。
- 负责：像素阶段的三个输出选项：降为辅助线程恒设；双源混合在混合状态的目标 0 用双源因子时设；光栅器采样数非 0 时按立即数交给翻译库。双源与采样数进图形阶段的变体键（[设计](design.md)），由图形管线状态的组装填（归图形管线状态，`D12-PSO`）。
- 负责：`discard` 与 `[earlydepthstencil]` 的翻译结果：`dx.op.discard` 发 `OpDemoteToHelperInvocation`；`[earlydepthstencil]` 发 `EarlyFragmentTests` 执行模式。
- 负责：PanVK 一侧的模板输出（`StencilExportEXT` 的编译口径）、按采样执行（`SampleId` 与 `Sample` 修饰到 `sample_shading`）与片元段的五项摘要（写深度、写模板、写覆盖、按采样执行、提前深度测试），见[设计](design.md)的"PanVK 一侧"。五项经后端表复制到图形管线状态对象，并写进它的建成行（[接口](reference.md)的"片元段五项摘要"）。
- 不负责：通用翻译选项（八项，计算与图形共用）与编译入口的 SPIR-V 能力核对。归 [DXIL 转 NIR](../../shaders/dxil-to-nir/README.md) 与 [图形阶段编译](../stage-compile/README.md)。
- 不负责：编译入口本身的两段链接、启用特性与四套布局。归[编译接入](../../shaders/compile-hook/README.md)。
- 不负责：1004 的 `ShaderSpecifiedStencilRef` 能力回答归[能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）；管线状态的组装归[图形 PSO 组装](../../gfx-pipelines/graphics-pso/README.md)（`D12-PSO-GPSO`）。本模块只在管线状态按同一回答决定写模板参考值的管线能否建成时提供编译摘要里的写模板一位。
- 不进签名的系统值（`SV_Coverage` 的输入、`SV_InnerCoverage`、`SV_ViewID`）不在 DDI 条目里，本表查不到；它们在 SPIR-V 里声明的能力由 PanVK 编译入口核对（设备不报时拒绝并写能力名，[编译接入](../../shaders/compile-hook/design.md)），`SV_Coverage` 与 `SV_SampleIndex` 的能力设备都报，仍然放行（[设计](design.md)的"不进签名的系统值"）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | 系统值的拒绝表（三项无条件、视口号与层号按能力）、`d3d12_shader_dxil_check_gfx_sysvals`、三个输出选项的设置 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.h` | 图形翻译入口 `d3d12_shader_dxil_translate_gfx`（双源与采样数两个参数）与系统值表的测试入口 |
| mesa 的 `src/panfrost/d3d12/d3d12_gfx_shader_key.h` | 变体键的 `dual_source_blending` 与 `sample_count` 字段与比较函数 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` | 图形两段的编译入口：模板输出的编译口径、按采样执行、片元段五项摘要的填写 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_shader.h`） | `struct panvk_d3d12_gfx_shader_info` 的片元段五项摘要字段与编译入口的调用规则 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c` | 系统值与三个选项的单测（套件 `d3d12`，名称 `D12-DXIL-NIR`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_gfx_shader_compile_test.c` | 片元段五项摘要的单测（套件 `d3d12`，名称 `D12-GSH-COMP`） |
| mesa 的 `src/panfrost/d3d12/tests/dxil/` | 系统值语料的 HLSL（`gfx_ps_depth*`、`gfx_ps_coverage*`、`gfx_ps_sampleindex`、`gfx_ps_stencilref`、`gfx_ps_earlydepth`、`gfx_ps_dualsrc`、`gfx_ps_discard`、`gfx_ps_rtai`、`gfx_ps_vai`）与生成脚本 |

## 本目录的文件

- [design.md](design.md)：系统值表（三项无条件拒绝、视口号与层号按能力判定、放行项的 SPIR-V 内建）、三个输出选项的设法、不进签名的系统值、变体键，以及 PanVK 一侧（模板输出、按采样执行、片元段摘要、提前深度的取舍）。
- [reference.md](reference.md)：对照 DDI、系统值表、两个输出选项与变体键、片元段五项摘要、能力回答与管线建成的判定、建成行与日志行、单测钩子。
- [testing.md](testing.md)：四个套件的设备与假后端、系统值表与三个选项、片元段五项、能力回答与管线建成的用例、真实输入出处、改动编译单元的 0 警告与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
<!-- docs-tree:deps:end -->

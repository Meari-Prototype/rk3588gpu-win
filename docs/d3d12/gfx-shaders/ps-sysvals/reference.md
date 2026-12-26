# 像素着色器系统值的接口

上级：[像素着色器系统值](README.md)。步骤与理由见 [design.md](design.md)，单测见 [testing.md](testing.md)。

本模块没有自己的设备核心表项。像素系统值的表写在图形翻译入口里，两个输出选项写进图形阶段的变体键，片元段的五项摘要由 PanVK 的图形编译入口交出，最后由图形管线状态的组装填进对象与建成行。本文件写这四处之间的接口：翻译库收到的输入、变体键的两个字段、编译结果交回的摘要、能力回答与管线建成的判定。涉及的文件列在 [README.md](README.md) 的"代码位置"。

## 对照 DDI

- 系统值在 DDI 签名条目 `D3D12DDIARG_SIGNATURE_ENTRY_0012` 里只有系统值编号（`D3D10_SB_NAME`）、寄存器、掩码、流、分量类型与最小精度，没有语义名 [SDK: um/d3d12umddi.h:2069-2125]。系统值检查只看 `SystemValue`。
- 1004 的结构 `D3D12DDI_SHADER_CAPS_0003` 起有 `ShaderSpecifiedStencilRef` 一项，六版结构里位移不变 [SDK: um/d3d12umddi.h:2907-2914、:3515-3526]。公共 API 的 `D3D12_FEATURE_DATA_D3D12_OPTIONS` 有同名项 [SDK: um/d3d12.h:2519-2537]。
- 图形管线状态的参数 `D3D12DDIARG_CREATE_PIPELINE_STATE_0099` 里，本模块用到 `hBlendState` 的描述、`SampleDesc.Count` 与 `DSVFormat` [SDK: um/d3d12umddi.h:11952-11978]。

## 系统值表

入口在 mesa 的 `d3d12_shader_dxil.h`：

```c
const char *
d3d12_shader_dxil_check_gfx_sysvals(const struct d3d12_shader_info *info,
                                    const struct d3d12_gfx_caps *caps,
                                    char *reason, size_t reason_size,
                                    const char **key);
```

放行返回 NULL、`*key` 置空；拒绝时把原因写进 `reason` 并返回它，`*key` 是这一类拒绝的日志计数键。`caps` 是 `pfnCreatePipelineState` 已取到的内部设备图形能力，为空时视口号与层号按 `graphics capabilities unavailable` 拒绝。本函数不写日志；图形管线状态写一行并回 `E_NOTIMPL`：

```
pfnCreatePipelineState: graphics pipeline state <地址> rejected: graphics shader: geometry shader output signature entry 2 (register 2, mask 0x1) has SystemValue=5 (SV_ViewportArrayIndex); the translated SPIR-V declares MultiViewport; the fields it needs are multiViewport, and these are 0: multiViewport; the internal device has geometryShader=1 multiViewport=0 shaderOutputViewportIndex=1 shaderOutputLayer=1, geometry shader hash <32 位十六进制>, E_NOTIMPL (0x80004001) returned to the runtime; nothing is translated
```

23、24、25 三项无条件拒绝，原因后半句见 [design.md](design.md) 的"系统值表"；视口号与层号的判定与原因写法见同文的"视口号与层号"。放行项由翻译库直接发内建变量与执行模式。

- `SV_StencilRef` 的 SPIR-V 带 `StencilExportEXT` 能力。驱动不把该能力报成已支持，模板输出仍编进 Mali 二进制；1004 的回答与管线建成的判定见下一节。

## 两个输出选项与变体键

三个输出选项里，降为辅助线程由翻译入口恒设，与管线状态无关；其余两个由图形管线状态的组装填进像素阶段的变体键 `d3d12_gfx_shader_key`：

| 变体键字段 | 取值 | 填入位置 |
|---|---|---|
| `dual_source_blending` | 混合状态目标 0 用双源混合因子时为真 | `d3d12_pipeline_gfx.c` 的 `d3d12_pipeline_gfx_create` 取 `blend.dual_source` |
| `sample_count` | `SampleDesc.Count`，取 0 时按 1 | 同一处取 `checked.sample_count` |

两个值随键交给 `d3d12_shader_dxil_translate_gfx`：双源为真时设 `DUAL_SOURCE_BLENDING`，采样数非 0 时把 `RASTERIZER_SAMPLE_COUNT` 按立即数交给翻译库。顶点键不带这两项，保持键初始化时的 0。两个字段进 `d3d12_gfx_shader_key_equal` 的逐项比较；两份键只差其中一项时不是同一个键，整份键的 FNV-1a 摘要也随之不同（`d3d12_pipeline_gfx.c` 的 `gfx_key_digest`）。三个选项的设法与理由见 [design.md](design.md) 的"三个输出选项"。

## 片元段五项摘要

PanVK 的图形编译入口经 `struct panvk_d3d12_gfx_shader_info`（`src/panfrost/vulkan/panvk_d3d12.h` 的子头 `panvk_d3d12_api_shader.h`）交出片元段的五项。它们经后端表复制到 `struct d3d12_device_gfx_shader_info`（`d3d12_device.h` 的 `d3d12_shader_panvk.c` 里 `d3d12_panvk_gfx_shader_compile`），再由图形管线状态的组装写进 `struct d3d12_pipeline_gfx_info`（`d3d12_pipeline_gfx.h`）。四处字段名相同：

| 字段 | 取值 | 含义 |
|---|---|---|
| `fragment_writes_depth` | `fs.writes_depth` | `SV_Depth` 三种写法都在内，编译结果只有一位，不区分保守方向 |
| `fragment_writes_stencil` | `fs.writes_stencil` | `SV_StencilRef`；绘制一侧据此设 `stencil_from_shader` |
| `fragment_writes_coverage` | `fs.writes_coverage` | `SV_Coverage` 输出；绘制一侧据此设片元段的覆盖状态 |
| `fragment_sample_shading` | `fs.sample_shading` | `SV_SampleIndex` 与按采样插值；由 spirv_to_nir 自动置位 |
| `fragment_early_fragment_tests` | `fs.early_fragment_tests` | 只表示着色器显式要求提前深度（`[earlydepthstencil]`） |

没有像素着色器时五项全为假。取值的完整依据见 [design.md](design.md) 的"片元段摘要"与"提前深度的取舍"。

五项随图形管线状态的建成行写出，也留在对象里供绘制一侧查询；`d3d12_pipeline_gfx_get_info` 交出整份摘要副本。

## 能力回答与管线建成

1004 的 `ShaderSpecifiedStencilRef` 报真，由 `d3d12_caps.c` 的 `caps_shader` 写入，摘要串随之写 `StencilRef=TRUE`。图形管线状态按同一回答决定写模板参考值的管线能否建成，两处不各写一份判断：`d3d12_caps.h` 的 `d3d12_caps_shader_stencil_ref_supported` 是共用的查询，能力回答与管线组装都读它。

判定发生在两段编译成功之后、写对象之前，条件与结果如下：

| 条件 | 结果 |
|---|---|
| 像素着色器写 `SV_StencilRef`（`compiled.fragment_writes_stencil` 为真），且 1004 报假 | 回 `E_NOTIMPL`（0x80004001），写一行原因，两段编译结果成对交回后端表的 `gfx_shader_destroy`，设备上不留半个对象 |
| 同上，但 1004 报真（驱动缺省回答） | 管线建成，五项摘要里的写模板为 1 |
| 没有像素着色器，或像素段不写模板参考值 | 与 1004 的回答无关，仍然建成 |
| 像素着色器写 `SV_Depth`（`compiled.fragment_writes_depth` 为真），而 `DSVFormat` 是 `DXGI_FORMAT_UNKNOWN` | 照建：D3D12 允许没有深度附件时丢弃深度输出。建成行写 `depth none` 与 `fragment depth=1` |

拒绝的原因行写出对象（管线状态地址与像素着色器哈希）、字段（`fragment_writes_stencil=1` 与 `ShaderSpecifiedStencilRef=FALSE`）与取值（返回码），同一原因只写第一次，此后只计数（`d3d12_pipeline_gfx.c` 的 `d3d12_log_once`，原因键 `stencil ref unsupported`）。规则与理由见[图形 PSO 组装的设计](../../gfx-pipelines/graphics-pso/design.md)的"像素输出选项与片元段摘要"。

上表是驱动一侧的判定。运行时在它之前另有一道：驱动报的最高等级低于 `11_1` 时，运行时不采用 1004 的这一位，写 `SV_StencilRef` 的管线状态在调用驱动之前就以 `E_INVALIDARG` 被拒，驱动日志里没有这一份的任何行（[design.md](design.md)的"模板输出"）。

## 建成行与日志行

建成行在深度模板摘要之后、渲染目标之前多一段：

```
, fragment depth=<0 或 1> stencil=<0 或 1> coverage=<0 或 1> per-sample=<0 或 1> early-depth=<0 或 1>
```

混合摘要一段里的 `dual=<0 或 1>` 是目标 0 是否用双源混合因子；采样数另在 `samples <采样数>/<质量>` 里写原值。建成行全文见[图形 PSO 组装的接口](../../gfx-pipelines/graphics-pso/reference.md)的"建成行"。

1004 的回答行随 `DataSize` 分两种：

```
pfnGetCaps: Type=1004 DataSize=20 answer=MinPrecision=16_BIT StencilRef=TRUE TypedUAVLoad=TRUE
pfnGetCaps: Type=1004 DataSize=64 answer=MinPrecision=16_BIT StencilRef=TRUE TypedUAVLoad=TRUE WaveOps=TRUE Int64Ops=TRUE wave_min=16 wave_max=16 lanes=64
```

20 字节的 0003 版没有波宽字段，64 字节的 `_0084` 版带波宽与 64 位整数两项。两个摘要里的 `StencilRef` 都来自同一项能力。1004 与 1006 的逐字段回答见[能力回答的设计](../../loading/caps/design.md)。

写模板参考值而 1004 报假时的原因行：

```
pfnCreatePipelineState: graphics pipeline state <地址> rejected: pixel shader hash <哈希> writes SV_StencilRef (fragment_writes_stencil=1) but capability 1004 ShaderSpecifiedStencilRef=FALSE, E_NOTIMPL (0x80004001) returned to the runtime
```

后端没有 `gfx_shader_destroy` 时另写一行，说明两段编译结果留在该设备上；这类原因同样只写第一次。

## 单测钩子

`d3d12_caps.h` 的 `d3d12_caps_set_test_internal_flags(null_descriptor, stencil_ref)` 只供单测：把内部设备是否启用 `nullDescriptor`（决定 1006 的资源绑定层级）与 1004 是否报模板参考值换成给定值，两项各取 0 或 1，取负数恢复驱动自己的回答。驱动代码不调用它。单测借它覆盖 1004 报真与报假两态，核对上一节的两条管线建成结果；用例见 [testing.md](testing.md)。

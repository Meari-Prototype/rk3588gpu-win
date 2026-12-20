# 与目标无关的光栅化的接口与日志

本文写强制采样数在 DDI 上的字段、驱动的取值与日志行的原文。设计见 [design.md](design.md)，测试见 [testing.md](testing.md)。

## DDI 字段

| 项 | 内容 |
|---|---|
| 结构 | `D3D11_1_DDI_RASTERIZER_DESC` 末尾的 `ForcedSampleCount` `[SDK: um/d3d10umddi.h:2623-2636]` |
| 入口 | `pfnCalcPrivateRasterizerStateSize` 与 `pfnCreateRasterizerState`（11.1 表） `[SDK: um/d3d10umddi.h:2767、:2769]` |
| 取值 | 0、1、4、8、16（功能规范 3.5.6.1 节）；0 不强制，1、4、8、16 按该采样数的标准图样光栅化，与目标采样数无关 |
| 记在哪 | `RasterizerState::forced_sample_count`（`State.h`）；panfrost 屏上经私有入口 `panfrost_rasterizer_set_force_samples` 记到光栅 CSO |

- 驱动收下 0、1、4、8、16，2 与其余值拒绝；软件屏（`Device::screen_cookie` 为空）上大于 1 的取值拒绝。
- 强制采样数大于 1 或帧缓冲多重采样时绑 `multisample = 1` 的变体，应用的采样掩码进绘制描述符；1 配单采样目标与 0 相同。
- 不绑附件时的帧缓冲：该等级的最大渲染目标尺寸、1 层、采样数取强制采样数（0 按 1），见 [design.md](design.md) 的"无附件帧缓冲"一节。
- 取值落进帧缓冲描述符的路径见 [design.md](design.md) 的"驱动侧"一节。

## 未定义组合

`ForcedSampleCount` 不为 0 时绑了深度模板视图或开了深度测试，是 D3D11.1 规格未定义的组合。运行时不挡应用，驱动照画，只写日志：

| 判定 | 日志 |
|---|---|
| 与深度模板的组合 | `OutputMerger: ForcedSampleCount=%u with dsv=%s depth_test=%s (undefined combination in D3D11.1, drawing anyway) (logged once per process)` |

- `dsv` 写 `bound` 或 `none`，`depth_test` 写 `on` 或 `off`，`ForcedSampleCount` 写光栅状态上的原值。
- `depth_test` 按 D3D 深度模板状态判断（`DepthStencilState::test_enabled`）：开了深度测试或模板测试即为 `on`，分不出是哪一项。
- 每进程只写一行；在 `SetRasterizerState`、`SetDepthStencilState`、`SetRenderTargets` 之后的绑定里检查，应用先设哪一项都能发现。

## 日志行

| 行 | 含义 |
|---|---|
| `CreateRasterizerState11_1 #n: REJECT ForcedSampleCount=… (accepted values are 0, 1, 4, 8, 16)` | 取值不在功能规范的集合内（含 2）。前 3 次全写，之后限频 |
| `CreateRasterizerState11_1 #n: REJECT ForcedSampleCount=… (software screen: no panfrost force_samples entry, target-independent rasterization needs the Mali driver)` | 软件屏上大于 1。与上一行各用一个限频槽，前 3 次全写，之后限频 |
| `panfrost: line smoothing ignored for this batch, ForcedSampleCount=… takes precedence (logged once per process)` | 同一批里线平滑与强制采样数都要改光栅化采样数，以强制采样数为准。每进程一行 |
| `panfrost: ForcedSampleCount>1 with a render target: fragment coverage widened to all samples (logged once per process)` | 强制采样数大于 1 且绑了颜色渲染目标：片元变体在 `pan_nir_lower_fs_outputs` 里把写渲染目标用的默认覆盖掩码改成"非零则全 1"，单采样目标在任一采样被覆盖时也写入。着色器自己写覆盖（`oMask`）时不加宽。`SV_Coverage` 读到的值不变。每进程一行 |
| `panfrost: rasterizer state <光栅 CSO 地址> force_samples=… ignored, accepted values are 0, 1, 4, 8 and 16 (#n)` | 私有入口 `panfrost_rasterizer_set_force_samples` 收到集合外的取值（前端按同一集合收与拒，2 在前端就拒，这一行只在防御分支出现）：按 0 记。前 8 次全写，之后不再写 |
| `panfrost: framebuffer descriptor ForcedSampleCount batch=%u descriptor=%u fb_samples=%u attachments=%u (logged once per value)` | 发射帧缓冲描述符时写一行。`batch` 是批次记的强制采样数，`descriptor` 是写进描述符的 `force_samples`（1 配单采样目标已归 0，线平滑可能写成 16），`fb_samples` 是帧缓冲采样数，`attachments` 是绑了纹理的颜色附件个数加上深度模板（有才算）。每进程每种（`batch`，`descriptor`，`fb_samples`，`attachments`）记一行，含 0 |
| `SetRenderTargets #n: framebuffer samples=%u on a software screen (softpipe does not support sample_count>1, rendering is undefined)` | 软件屏上绑了采样数大于 1 的帧缓冲。建资源时 softpipe 通常已经回过 `0x8007000e`，这一行只在绑定入口再遇到时出现；绑定入口不报错。前 3 次全写，之后限频 |

- 未设强制采样数（0）时，上表除帧缓冲描述符那一行以外都不出现。描述符那一行在第一次发射时写出 `batch=0 descriptor=0`。
- 上表前两条的行首是建状态的入口名；`SetRenderTargets` 开头的是绑定入口；`panfrost:` 开头的是驱动侧日志。`OutputMerger:` 开头的一行见上一节。

## 代码位置

| 位置 | 内容 |
|---|---|
| `UmdPolicy.h` | `ForcedSampleCountVerdictFor`、`ForceSampleCountDepthConflictFor`、`RasterizerUsesMultisampleVariant`、`NoAttachmentSamplesFor`、`NoAttachmentFramebufferExtentFor`、`Is11PipelineLevel`、`SoftwareRasterRejectFor` |
| `Rasterizer.cpp` | `CreateRasterizerState11_1` 的收与拒、把取值记到光栅状态与 panfrost 的 CSO（panfrost 屏上大于 0 才记）；`BindRasterizerState`；`SetRasterizerState` |
| `OutputMerger.cpp` | `FramebufferApplyNoAttachmentShape`、`OutputMergerSyncNoAttachmentSamples`：无附件帧缓冲的形态；`OutputMergerNoteForceSamplesDepth` |
| `pan_job.c` | `panfrost_batch_to_fb_info` 填 `force_samples`、1 配单采样目标归 0 |
| `pan_cmdstream.c` | `emit_fbd` 按描述符的图样选采样位置表，并写上面的描述符日志行 |
| `pan_fs_coverage.h` | `pan_fs_force_any_sample_coverage`：强制采样数大于 1 且绑了颜色渲染目标时为真 |
| `pan_shader.c` | `panfrost_build_fs_key` 填变体键；`panfrost_shader_compile` 填 `pan_compile_inputs::widen_fs_coverage`、置 `writes_coverage`、写上面的日志行 |
| `pan_nir_lower_fs_outputs.c` | `pan_nir_lower_fs_outputs_widen` 在计算默认覆盖掩码后按 `widen_coverage` 加宽；`pan_nir_lower_fs_outputs` 是不加宽的包装 |
| `bifrost_compile.c` | `bifrost_compile_shader_nir` 把 `inputs->widen_fs_coverage` 传给 `pan_nir_lower_fs_outputs_widen` |
| `pan_context.c` | `panfrost_bind_rasterizer_state` / `panfrost_set_framebuffer_state` 在判定跨过边界时重选片元变体 |

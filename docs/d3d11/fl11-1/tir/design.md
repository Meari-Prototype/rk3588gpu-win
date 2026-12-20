# 与目标无关的光栅化的设计

本文说明强制采样数在 D3D 与 gallium 两侧怎么传、不绑附件时无附件帧缓冲取什么形态、它为什么不多做片元，以及 `[推断]` 第 3 条的核对。职责、代码位置与测试见 [README.md](README.md)。

## D3D 侧的语义

`D3D11_RASTERIZER_DESC1::ForcedSampleCount` 是"按几个采样光栅化"，与渲染目标的采样数无关。DDI 的对应字段在 `D3D11_1_DDI_RASTERIZER_DESC` 的末尾 `[SDK: um/d3d10umddi.h:2623-2636]`，入口是 `pfnCalcPrivateRasterizerStateSize` 与 `pfnCreateRasterizerState` `[SDK: um/d3d10umddi.h:2767、:2769]`。

功能规范第 3.5.6 节的规定 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:1192-1275]`：

- 合法值是 0、1、4、8、16，0 表示不强制（3.5.6.1 节）。微软的 API 文档把 2 也列为合法值 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11_1/ns-d3d11_1-d3d11_rasterizer_desc1]`，本驱动按规范拒绝 2；WARP 对 2 同样回 `0x80070057`（[probe-fl/reference.md](../../validation/probe-fl/reference.md)）。
- 大于 0 时，像素是否成为着色器的候选只看强制采样数的标准图样，与渲染目标的采样数无关；输出采样中有任一个在 SampleMask 里才调用着色器；着色器读到的输入覆盖是图元对强制采样数图样的覆盖（3.5.6.2 节）。
- 大于 1 时渲染目标只能单采样；等于 1 时渲染目标可以是任意采样数（3.5.6.2 节）。
- 不绑深度模板视图、关深度测试、着色器不输出深度；不做按采样频率执行的着色器（3.5.6.2 节）。
- 只绑可读写资源时，光栅化采样数取强制采样数，0 与 1 相同，都是单采样；SampleMask 不起作用（3.5.6.4 节）。

功能等级表把"与目标无关的光栅化"列为 11_1 必需能力；只绑可读写资源的多重采样光栅化在 11_0 就有，采样数上限 8，11_1 到 16。

## 前端：收与拒

`ForcedSampleCountVerdictFor`（`UmdPolicy.h`）是纯函数，输入取值与"是否软件屏"，给出下面三个判定之一。

| 取值 | panfrost 屏 | 软件屏 | 判定 |
|---|---|---|---|
| 0 | 收 | 收 | `FSC_ACCEPT`：不强制采样数，即 10.x 的行为 |
| 1 | 收 | 收 | `FSC_ACCEPT_FORCED` |
| 4、8、16 | 收 | 拒 | `FSC_ACCEPT_FORCED` / `FSC_REJECT` |
| 2 与其它值 | 拒 | 拒 | `FSC_REJECT` |

- 软件屏的判据是 `Device::screen_cookie` 为空（softpipe / llvmpipe）。软件屏没有 panfrost 的私有入口，也没有对应的采样图样，做不出与目标无关的光栅化，大于 1 的取值都拒绝。1 收下：软件屏不收多重采样资源，单采样目标与无附件帧缓冲上 1 与 0 结果相同。
- 拒绝走 `pfnSetErrorCb` 回 `E_OUTOFMEMORY`，符合 DDI 对建状态入口只认这个码的口径；日志写对象（`CreateRasterizerState11_1`）、字段（`ForcedSampleCount`）与取值，并写这两种原因之一：软件屏没有私有入口；取值不在 0、1、4、8、16 之内。两类原因各一个限频槽。
- 取值记在 `RasterizerState::forced_sample_count`（`State.h`）。10.x 的建状态入口记 0，11.x 的入口在转调之后覆盖成原值。panfrost 屏上大于 0 的取值原样交私有入口，见下一节。
- 绑哪一份光栅变体由 `RasterizerUsesMultisampleVariant`（`UmdPolicy.h`）决定：强制采样数大于 1 或帧缓冲多重采样时用 `multisample = 1` 的变体，否则用原来那一份。panfrost 的绘制描述符只在 `multisample` 为 1 时打开 `multisample_enable`、取应用的采样掩码（`pan_csf.c` 的绘制标志）。因此 1 配多重采样目标用多重采样变体，SampleMask 按 3.5.6.2 节生效；1 配单采样目标（dwm 送的就是这种）与 0 同判，命令流不变。
- 强制采样数不为 0 又绑了深度模板视图或开了深度测试是规格未定义的组合。运行时不挡应用，驱动照画，`OutputMergerNoteForceSamplesDepth`（`OutputMerger.cpp`）每进程写一行。判定是 `ForceSampleCountDepthConflictFor`（`UmdPolicy.h`）；"开了深度测试"按 `DepthStencilState::test_enabled` 判断（深度测试或模板测试开着），模板测试同样按采样执行，同属这个组合。

## 驱动侧：从光栅状态到帧缓冲描述符

gallium 的 `pipe_rasterizer_state` 没有强制采样数字段，取值经 panfrost 的私有入口写进 panfrost 自己的光栅 CSO：

1. 建完光栅 CSO 后，`CreateRasterizerState11_1`（`Rasterizer.cpp`）在 `D3D10UMD_HAVE_PANFROST_OFFER` 下、panfrost 屏上对单采样与多重采样两个变体各调一次 `panfrost_rasterizer_set_force_samples`，取值原样（1、4、8、16）。声明照 `Shader.cpp` 对 `panfrost_gs_set_rasterized_stream` 的做法写在调用方（panfrost 的 C 头没有 `extern "C"`）。0 不传。软件屏的 CSO 不是 panfrost 的结构，不调。
2. 入口（`pan_context.c`）把取值写进光栅 CSO 的 `force_samples`（`pan_cmdstream.h` 的 `struct panfrost_rasterizer` 紧跟 `base` 的成员；只编一次的 `pan_context.c` 经 `pan_context.h` 的 `struct panfrost_rasterizer_head` 读写，静态断言保证两者布局一致）。建 CSO 时为 0，随 CSO 一起释放。CSO 已经绑定时同时更新上下文上的那一份。
3. `panfrost_bind_rasterizer_state` 把绑定状态的取值放进 `panfrost_context::rasterizer_force_samples`。
4. 每次绘制前 `panfrost_compatible_batch_state`（`pan_cmdstream.c`）把取值记到批次上（`panfrost_batch::force_samples`）。帧缓冲描述符每批一份，光栅化采样数只能有一个值，同批遇到不同的取值就换批（与 `line_smoothing` 相同）。批次里还没有绘制或计算任务时，上一次被跳过的绘制留下的取值没有被任何任务消费，可以复位：换批可能仍返回同一个空批次。
5. 提交时 `panfrost_batch_to_fb_info`（`pan_job.c`）把它填进 `pan_fb_info::force_samples`，`pan_desc.c` 按 0、1、大于 1 三档使用：0 按目标采样数，1 按目标采样数存、按单采样图样光栅化，大于 1 只存一个采样、按 N 采样图样光栅化。值为 1 而帧缓冲是单采样（含只绑可读写资源的无附件帧缓冲）时归 0，描述符与不强制时逐条相同，线平滑的 16 也照旧生效。
6. 发射帧缓冲描述符时（`pan_cmdstream.c` 的 `emit_fbd`）按上一步将要写入的图样选择采样位置表，并每进程每种取值记一行。位置表必须和 `sample_pattern` 是同一种图样：仍按目标采样数取表时，大于 1 且目标是单采样会指到单采样表，1 且目标是多重采样会指到 N 采样表。
7. 片元变体的键里多一位"强制采样数大于 1 且绑了颜色渲染目标"（`pan_shader.c` 的 `panfrost_build_fs_key`）。为真时 `pan_shader.c` 把 `pan_compile_inputs::widen_fs_coverage` 置真，`pan_nir_lower_fs_outputs_widen` 在计算默认覆盖掩码后加宽，见"覆盖位数"一节的"写单采样渲染目标"；为假时编译的变体与改动前逐条相同。光栅状态或帧缓冲换了由 `panfrost_bind_rasterizer_state` / `panfrost_set_framebuffer_state` 重选变体。

- 前端不送 2（建状态时已拒）。
- 线平滑也要把光栅化采样数改成 16。两者同时出现时以强制采样数为准（应用显式的取值优先于 GL 的线平滑近似），每进程写一行说明。
- 未设强制采样数时 CSO 上是 0，批次取值恒为 0：线平滑仍是 16，其余仍是 0。
- 入口只认功能规范第 3.5.6.1 节的合法值 0、1、4、8、16 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:1203]。集合外的取值（含 2）按 0 记并限频写一行（写出 CSO 与取值），不静默丢掉。

## 覆盖位数

大于 1 时，帧缓冲描述符的 `sample_pattern` 是 N 采样图样，`sample_count` 为 1。绘制描述符另有 `multisample_enable`，取自光栅状态的 `multisample`。绑多重采样变体（`multisample = 1`）时这一位是 1，覆盖按图样逐点计算，再与应用的采样掩码（`ctx->sample_mask`）相与，片元着色器读到的覆盖位数等于强制采样数。

等于 1 配多重采样目标时同样绑多重采样变体：`multisample_enable` 为 1，应用的采样掩码进绘制描述符；帧缓冲描述符按目标采样数存、按单采样图样光栅化（`pan_desc.c` 的 1 档），像素是否成为候选只看单采样图样，片元着色器读到的覆盖是 1 位（功能规范 3.5.6.2 节）。按 SampleMask 写各输出采样、清除覆盖全部采样，由驱动在这一档上保证，开发板判据见 [testing.md](testing.md) 的 `fsc1_msaa`。等于 1 配单采样目标时绑原来那一份，`pan_job.c` 把 1 归 0，与不强制相同。

绘制描述符的 `sample_mask` 由 `pan_fs_coverage.h` 的 `pan_fs_dcd_sample_mask` 给出：光栅状态带强制采样数时 SampleMask 照样生效，取值 1 逐位作用在输出采样上，大于 1 时只看 0 号位（渲染目标只能是单采样），只绑可读写资源时取全 1（功能规范第 3.5.6.2、3.5.6.4 节）；不带强制采样数时多重采样变体取 SampleMask、单采样变体取全 1。

### 写单采样渲染目标

大于 1 配单采样渲染目标时，帧缓冲描述符的 `sample_count` 为 1、`sample_pattern` 为 N 采样图样（`pan_desc.c` 的强制采样数大于 1 一档）。这两个字段在 v10 的 `Framebuffer Parameters` 里是 `Sample Count`（3 位，11:0，按 log2 存，`src/panfrost/genxml/v10.xml:1674`）与 `Sample Pattern`（3 位，11:3，`v10.xml:1675`；枚举见 `v10.xml:1632-1638`）。渲染目标的 `Writeback MSAA`（1:12，`v10.xml:1804`）是 `Single`：`pan_desc.c` 的 `writeback_msaa` 取 `mali_sampling_mode`，单采样目标回 `Single`。光栅化仍按 N 个采样点算覆盖，片元着色器每个像素执行一次。

写渲染目标用的覆盖掩码是送进 `BLEND` 的那一份：`pan_nir_lower_fs_outputs.c` 默认取 `load_cumulative_coverage_pan`，即预加载的 `r60`；`BLEND` 的第二个源是采样覆盖，见 `src/panfrost/compiler/bifrost/valhall/ISA.xml` 的 `BLEND` 一条。片元着色器读 `SV_Coverage` 用的是另一个寄存器：`load_sample_mask_in` 取 `r61` 的低 16 位（`bifrost_compile.c`）。由开发板实测推断：单采样目标的 tile buffer 只有一个采样，硬件只看覆盖掩码的第 0 号采样位，第 0 号采样没有被覆盖时，即使别的采样被覆盖，这个像素也不写入。

开发板实测 `tir_cov` 的 4x、8x、16x 三档与"第 k 号采样被覆盖才写入"的模型逐项比对，只有 k 取 0 时与本驱动一侧相同。`uavonly_fsc` 不绑渲染目标、把覆盖位数写到可读写资源，逐纹素与参照相同，说明光栅化、覆盖掩码与片元着色器的执行都是对的，丢失只发生在写渲染目标这一步。加宽覆盖掩码之后，开发板上 `tir_cov` 的 4x、8x、16x 三档与参照逐像素相同，`uavonly_fsc` 的结果不变。

D3D 的要求是任一采样被覆盖就写这个像素。做法是：强制采样数大于 1 且绑了颜色渲染目标时，片元变体在 `pan_nir_lower_fs_outputs` 里把默认覆盖掩码改成"非零则全 1"（`pan_nir_lower_fs_outputs.c` 的 `pan_nir_lower_fs_outputs_widen`，参数 `widen_coverage`）。这一步在计算覆盖掩码之后、`ATEST` 之前，第 0 号采样位因此一定置上；覆盖掩码为零（`ATEST` 已经杀掉这个像素）时仍为零，不复活被丢弃的像素。片元着色器读 `SV_Coverage` 的路径不经过这里，读到的值不变。着色器自己写覆盖（`oMask`，`FRAG_RESULT_SAMPLE_MASK`）时走 `out.coverage` 那一支，不加宽，保留客户端的语义。

`widen_coverage` 来自 `pan_compile_inputs::widen_fs_coverage`：`pan_shader.c` 的 `panfrost_shader_compile` 按变体键填，`bifrost_compile.c` 的 `bifrost_compile_shader_nir` 把它传给 `pan_nir_lower_fs_outputs_widen`。变体键是 `pan_fs_coverage.h` 的纯函数 `pan_fs_force_any_sample_coverage`：强制采样数大于 1 且有颜色渲染目标。为假时编译的变体与没有这套机制时逐条相同；只绑可读写资源、不绑渲染目标（`uavonly_fsc`）时帧缓冲采样数是 1，片元着色器写的是可读写资源，不加宽。变体还把 `pan_shader_info::fs.writes_coverage` 置真。这一位在 `pan_shader.c` 编译完成之后才置上：`pan_compiler.c` 的 `can_early_z`、`can_fpk` 已按 NIR 的 `outputs_written` 算完，`force_early_z` 与 `pan_allow_forward_pixel_to_kill` 不因这一位改变。读到这一位的是绘制描述符的 `shader_modifies_coverage`（`pan_csf.c`、`pan_shader.h`）与 `pan_earlyzs.c` 的 `late_coverage`：前者按"着色器改写覆盖"处理，后者按覆盖掩码依赖着色器结果处理。

不改帧缓冲描述符：把 `sample_count` 改成 N 会让 tile buffer 与写回按 N 个采样处理单采样渲染目标的内存，布局不对；把 `sample_pattern` 改成单采样图样会改变 `SV_Coverage` 读到的覆盖位数。

## 软件屏上做不到的两项

软件屏（`screen_cookie` 为空，softpipe / llvmpipe）两处做不到：

- 不绑渲染目标与深度模板时，片元执行器不写覆盖系统值，`SV_Coverage` 读出来是 0。无附件帧缓冲仍然装上：顶点着色器写可读写资源的绘制经过同一条绑定。这一项由探针在软件屏上记 SKIP。
- 帧缓冲采样数大于 1：softpipe 的 `is_format_supported` 在 `sample_count` 大于 1 时返回 false，建资源回 `E_OUTOFMEMORY`（`0x8007000e`）。资源若已经在手上，`SetRenderTargets` 只写一行采样数，不调 `pfnSetErrorCb`：绑定入口属于不允许报错的一类，在其中报错会被运行时判为致命错误而丢设备 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/handling-errors.md:15-17、:36-41]`，而且帧缓冲已经交给驱动，报错也挡不住绘制。

两种结论都由 `SoftwareRasterRejectFor`（`UmdPolicy.h`）给出，只用于写日志。大于 1 的强制采样数在软件屏上仍是建光栅状态时拒绝。

## 无附件帧缓冲

不绑渲染目标与深度模板视图时，`util_framebuffer_min_size` 回 0×0（`src/gallium/auxiliary/util/u_framebuffer.c`），panfrost 的片元任务因此没有范围可画。panfrost 支持无附件的帧缓冲（`panfrost_init_screen_caps` 报 `framebuffer_no_attachment`，`pan_screen.c`），前端补宽高、层数与采样数（`OutputMerger.cpp` 的 `FramebufferApplyNoAttachmentShape`）。各等级是同一形态，驱动不另作 0×0 的特例：

| 等级 | 宽高 | 依据 |
|---|---|---|
| 11_0、11_1、12_0、12_1 | 16384×16384 | `D3D11_REQ_RENDER_TO_BUFFER_WINDOW_WIDTH` `[SDK: um/d3d11.h:912]` |
| 10_0、10_1 | 8192×8192 | `D3D10_REQ_RENDER_TO_BUFFER_WINDOW_WIDTH` `[SDK: um/d3d10.h:512]` |
| 9_1、9_2 | 2048×2048 | `D3D_FL9_1_REQ_TEXTURE2D_U_OR_V_DIMENSION` `[SDK: um/d3dcommon.h:112]` |
| 9_3 | 4096×4096 | `D3D_FL9_3_REQ_TEXTURE2D_U_OR_V_DIMENSION` `[SDK: um/d3dcommon.h:113]` |
| 表外值 | 8192×8192 | 建设备时不会给出表外等级 |

- 宽高由 `NoAttachmentFramebufferExtentFor`（`UmdPolicy.h`）按 `Device::pipeline_level` 逐值给出。10_x 上不绑附件的绘制（只做流输出或遮挡查询）同样要有片元任务，遮挡查询才按常规计数（没有渲染目标时这些计数仍然统计 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:18118]`）。
- 层数取 1。采样数取强制采样数，0 按 1（`NoAttachmentSamplesFor`，功能规范 3.5.6.4 节）；gallium 的 `pipe_framebuffer_state.samples` 就是无附件帧缓冲的光栅化采样数。
- 层数与采样数只在无附件时被读取（`util_framebuffer_get_num_layers` / `_get_num_samples` 在有附件时取表面的值），只在无附件时写。
- 换光栅状态时，无附件帧缓冲的采样数随强制采样数变；`SetRasterizerState` 调 `OutputMergerSyncNoAttachmentSamples`，采样数变了才重交帧缓冲并更新着色器读的光栅化采样数。
- 宽高只用来把视口截在这个范围内，不决定片元的数量，见下一节。

## 范围的计算与 `[推断]` 第 3 条的核对

`[推断]` 第 3 条是"无附件帧缓冲取该等级的最大渲染目标尺寸（11_x 为 16384×16384）不增加片元开销"。沿 v10 的代码路径逐段核对：

1. 前端把宽高与层数、采样数写进 `pipe_framebuffer_state`，`panfrost_set_framebuffer_state` 原样复制到 `ctx->pipe_framebuffer`，建批时 `panfrost_batch_init`（`pan_job.c`）复制成 `batch->key`。
2. 每次绘制时 `panfrost_batch_to_fb_info`（`pan_job.c`）把 `batch->key` 的宽高填进 `fb->width` / `fb->height`，把 `batch->minx/miny/maxx/maxy` 填进 `draw_extent`，`nr_samples` 取 `util_framebuffer_get_num_samples`。
3. `batch->minx` 等的来源是视口与剪刀：v10 走 `panfrost_emit_viewport` 的 `< 12` 分支，把视口矩形截到 `batch->key.width` / `batch->key.height`，与剪刀取交集后调 `panfrost_batch_union_scissor`（`pan_cmdstream.c`、`pan_job.c`）。视口在 (4000, 4000) 的 8×8 补丁得到 3996～4004 这一段，不是整张 16384²。
4. 发片元任务前 `emit_fragment_job`（`pan_cmdstream.c`）把 `batch->maxx/maxy` 再截到帧缓冲宽高。v10 的片元任务上限直接写 `batch->minx..maxx-1` / `batch->miny..maxy-1`（`csf_emit_fragment_job`，`pan_csf.c`），即上一步的范围。
5. 帧缓冲描述符与 tiler 描述符确实用到 16384 的宽高：FBD 的 `width` / `height` 与 `frame_bounding_box`（`pan_emit_fbd`，`src/panfrost/lib/pan_desc.c`），以及 tiler 的层次掩码（`csf_emit_tiler_desc`，`pan_csf.c`）。层次掩码按分箱指针的大小与 tiler 堆的预算裁掉过细的层级（`pan_select_tiler_hierarchy_mask`，`pan_desc.c`），内存占用有上限；tiler 本身由几何驱动，只走三角形覆盖到的分箱。

结论：片元任务的数量与范围由上一步的视口、剪刀决定，与帧缓冲宽高无关；16384×16384 只进入 FBD 的两个字段与 tiler 的层级选择，不增加片元开销。`[推断]` 第 3 条在 v10 的代码上成立，最终判据仍是开发板上 `uavonly_fsc` 的大偏移一项在看门狗内完成。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 收 0、1、4、8、16，拒 2 | 功能规范 3.5.6.1 节的合法值不含 2；WARP 对 2 回 `0x80070057` | 按 API 文档收 2 并按 4 光栅化（覆盖位数与应用设的值不同） | `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:1197-1199]`；[probe-fl/reference.md](../../validation/probe-fl/reference.md) |
| 软件屏上大于 1 拒绝并写原因 | 没有 panfrost 的私有入口与采样图样，收下也做不到规定的结果 | 收下后按 0 处理 | `Device::screen_cookie`；`Rasterizer.cpp` 的日志 |
| 无附件帧缓冲在各等级都取该等级的最大渲染目标尺寸 | 0×0 没有片元任务，像素着色器不运行、遮挡查询恒为 0；同一形态让驱动不必另作 0×0 的特例 | 10_x 保持 0×0，由驱动替换成 1×1 并剔除全部图元 | `panfrost_init_screen_caps`（`pan_screen.c`）；`panfrost_batch_to_fb_info`（`pan_job.c`）；SDK 常量见"无附件帧缓冲"一节 |
| 无附件帧缓冲的采样数取强制采样数 | gallium 的 `pipe_framebuffer_state.samples` 就是无附件时的光栅化采样数，3.5.6.4 节规定它来自强制采样数 | 恒为 1，另经私有入口补强制采样数 | `p_state.h` 的注释；`[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:1262-1273]` |
| 同批不同取值换批 | 帧缓冲描述符每批一份，采样图样与分块缓冲的存法按它决定，混在一批里改不了 | 每批用最后一个绘制的取值 | `pan_cmdstream.c` 的 `panfrost_compatible_batch_state`；`pan_job.c` 的 `panfrost_batch_to_fb_info` |
| 线平滑与强制采样数同时出现时以强制采样数为准 | 应用显式要的值优先于 GL 的线平滑近似 | 以线平滑为准（16） | `pan_job.c` 的 `panfrost_batch_to_fb_info`；`pan_cmdstream.c` 的 `panfrost_compatible_batch_state` |
| 1 记 `force_samples = 1`，配多重采样目标绑多重采样变体 | 3.5.6.2 节要求候选像素与输入覆盖按 1 采样图样、写入按 SampleMask；单采样变体把 `sample_mask` 填成 `0xFFFF`、按目标图样光栅化，两项都不符 | 不记 1、绑单采样变体（按像素中心光栅化、覆盖为满掩码） | `UmdPolicy.h` 的 `RasterizerUsesMultisampleVariant`；`pan_csf.c` 的绘制标志；`pan_desc.c` 的 1 档 |
| panfrost 入口不收 2 | 功能规范第 3.5.6.1 节的合法值是 0、1、4、8、16；按 4 光栅化时覆盖位数与应用设的值不同 | 2 按 4 光栅化 | D3D11 功能规范 3.5.6.1 节（`D3D11_3_FunctionalSpec.htm:1203`） |
| 强制采样数存进 panfrost 的光栅 CSO | `struct panfrost_rasterizer` 是 panfrost 自己的结构，加一个成员即可；按 CSO 指针另记一张表要在绑定时查找、销毁时同步 | 以 CSO 指针为键另存一张表 | `pan_cmdstream.h` 的 `struct panfrost_rasterizer`；`pan_context.h` 的 `struct panfrost_rasterizer_head` |
| 大于 1 绑多重采样变体 | 单采样变体的 `multisample` 为 0，v10 把 `sample_mask` 填成 `0xFFFF`，覆盖位数等于强制采样数 | 只改帧缓冲描述符的图样，绘制描述符仍关多重采样 | `UmdPolicy.h` 的 `RasterizerUsesMultisampleVariant`；`pan_csf.c` 的绘制标志 |
| 强制采样数下 SampleMask 进绘制描述符 | 功能规范 3.5.6.2 节：有输出采样在 SampleMask 里才调用像素着色器；改前强制采样数下 SampleMask 被丢成全 1 | 强制采样数下 `sample_mask` 恒全 1 | `pan_fs_coverage.h` 的 `pan_fs_dcd_sample_mask`；`D3D11_3_FunctionalSpec.htm:1232` |
| 采样位置表跟描述符的图样走 | 位置表与 `sample_pattern` 不一致时，大于 1 配单采样目标会指到单采样表 | 位置表始终按目标采样数取 | `pan_cmdstream.c` 的 `emit_fbd`；`pan_desc.c` 的三档（只读） |
| 大于 1 配单采样渲染目标时加宽写渲染目标的覆盖掩码 | 硬件写单采样目标只看第 0 号采样位（由开发板实测推断），D3D 要求任一采样被覆盖就写；改覆盖掩码不动 `SV_Coverage` 的寄存器 | 改帧缓冲描述符的 `sample_count`（tile buffer 与写回按 N 个采样处理单采样目标，布局不对）或 `sample_pattern`（`SV_Coverage` 的位数会变） | 开发板实测 `tir_cov` 与"第 0 号采样"模型；`ISA.xml` 的 `BLEND` 采样覆盖源；`bifrost_compile.c` 的 `r60` / `r61`；`pan_nir_lower_fs_outputs.c` 的 `widen_coverage` |
| 软件屏的多重采样目标在绑定入口只写日志 | softpipe 不支持 `sample_count` 大于 1，建资源已经失败；绑定入口不允许报错，报错会丢设备 | 在 `SetRenderTargets` 里调 `pfnSetErrorCb` | `UmdPolicy.h` 的 `SoftwareRasterRejectFor`；`windows-driver-docs-pr/display/handling-errors.md` |
| 未定义组合照画并记一行 | 建状态或绘制时拒绝会让应用停下，而这个组合应用已在用；日志给开发板判读 | 建状态时拒绝；静默照画 | `UmdPolicy.h` 的 `ForceSampleCountDepthConflictFor`；`OutputMerger.cpp` 的 `OutputMergerNoteForceSamplesDepth` |
| 拒绝只回 `E_OUTOFMEMORY` | 运行时只把这个码当资源不足，别的码会当致命错误丢设备 | 回 `E_INVALIDARG` 等 | 既有口径（`Rasterizer.cpp` 的同一段代码） |

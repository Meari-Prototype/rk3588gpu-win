# 多视口与裁剪距离的设计

上级：[多视口与裁剪距离](README.md)。接口、函数与日志行见 [reference.md](reference.md)。

本模块写两件事：视口与裁剪框的个数在实际绘制时收下多少，以及 1006 的视口号与层号输出能力位怎样回答。裁剪与剔除距离不在前端另写降低，而是随几何段的模拟路径生效。

## 视口与裁剪框的有效上限

D3D12 的一次绘制最多 16 个视口与 16 个裁剪框（`D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE`）。Vulkan 的一侧有两条约束：

- `multiViewport` 未启用时，绘制只接受一个视口。多传的视口会让运行时拒绝这次录制或按未定义的方式取用。
- 启用之后，上限是物理设备的 `maxViewports`，同时不超过运行时动态状态数组的容量 16。

因此有效上限由纯函数 `d3d12_draw_viewport_limit(caps, 16)` 计算：

| 输入 | 结果 |
|---|---|
| 图形能力为空，或 `multi_viewport` 为假 | 1 |
| `multi_viewport` 为真且 `max_viewports` 为 0 | 1（0 不是 Vulkan 接受的上限） |
| `multi_viewport` 为真 | `max_viewports` 与 16 中较小者 |

图形能力在命令列表里按需取得：绘制状态第一次用到上限时调用后端表的 `gfx_caps` 一次，结果计算的上限记进状态的 `viewport_limit`，之后同一列表按同一份判定。取不到能力（设备或后端表没有这一项，或该项返回假）时按 1 并写一次原因，绘制继续。

个数超过有效上限时：

- 视口与裁剪框各写一行原因，写出入口名、命令列表、请求的个数、有效上限与实际存下的个数；仅存前上限个。
- 多视口未启用时，第一次计算有效上限就写一行含 `multiViewport` 的原因，说明内部设备的 `gfx_caps` 没有启用这一项、上限为 1；它与请求个数无关，请求 1 个时也写。
- 多视口已启用而 `max_viewports` 计算 1 时，另写一行原因写出 `maxViewports` 的取值。

两个入口共用同一份上限；状态里的视口与裁剪框数组按 `D3D12_CMD_DRAW_MAX_VIEWPORTS`（16）定长，上限更大时截到 16，因此写入不越界。视口与裁剪框的换算、缺省、脏位与刷新归[动态状态](../../draw/dynamic-state/design.md)。

PanVK 一侧的两个入口只核对个数不超过运行时动态状态数组的容量（16），不按 `maxViewports` 拒绝：上限的完整规则在 D3D12 前端一处，两侧不各写一份。

## 1006 的视口号与层号输出能力位

1006 的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation` 表示：任意进入光栅化的着色器都能输出视口号与层号，不必用几何着色器模拟。D3D12 在 11_0 级要求这一位为真；以它为真的管线可以由几何段写 `SV_ViewportArrayIndex` 与 `SV_RenderTargetArrayIndex`，也可以由顶点段写、像素段读（`SV_ViewportArrayIndex` 从顶点段经光栅化进像素段，不经几何段的模拟）。这两路的管线状态都经过系统值检查，判定按翻译库要声明的 SPIR-V 能力与内部设备的四项能力，见[像素系统值](../../gfx-shaders/ps-sysvals/design.md)的"视口号与层号"。

这一位不取设备的图形能力：`pfnGetCaps` 在适配器上回答，回答时不一定建过设备，纯函数取不到设备对象。取值按适配器的硬件事实与 PanVK 的几何着色器开关，判定次序如下，只有第一个成立的依据：

| 次序 | 条件 | 结果 | 写出的原因（开头同一段） |
|---|---|---|---|
| 1 | 适配器私有信息里没有 GPU 号（`hw.valid=0`） | 假 | `the adapter private info carries no GPU id (hw.valid=0), …` |
| 2 | GPU 号换计算的架构号不是 10 | 假 | `GPU id 0x<号> is arch <号>, …` |
| 3 | 几何着色器开关 `RK_VK_GS` 为 `"0"` | 假 | `RK_VK_GS=0 turns off geometry shaders and the viewport and layer outputs in PanVK` |
| 4 | 以上都不成立：架构 10 且开关未关 | 真 | 不写这一位的原因 |

判据与 PanVK 报 `shaderOutputViewportIndex`、`shaderOutputLayer` 相同：`panvk_lvout_caps` 在架构 10 且几何着色器开关打开时置真。开关由 `panvk_gs_enabled_init` 读环境变量，只有 `"0"` 关闭；`panvk_sample_locations.c` 另读同一个开关，两边要同时改。

回答函数把这一位写进 1006 的结构，并在摘要串末尾追加 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation=TRUE` 或 `=FALSE`。报假时按上表的依据写一行原因，同一依据只写第一次。

建设备之后的核对：新静态函数 `d3d12_device_check_vp_rt_index` 紧接在解析着色器模型之后调用。它取适配器的硬件事实与同一个开关，用同一个纯函数计算适配器的回答，再取设备图形能力的 `shader_output_viewport_index` 与 `shader_output_layer`：

- 设备一侧两项都为真视为真，任一为假视为假。
- 两侧不同时写一行原因，写出设备的两项取值、适配器的回答与依据（`hw.valid=0`、`gpu_id=0x<号> is arch <号>`、`RK_VK_GS=0`、`gpu_id=0x<号> is arch 10 and RK_VK_GS is not 0`）。
- 两侧相同时不写。
- 后端没有 `gfx_caps` 一项或该项返回假时写一行原因，不做核对。
- 核对不改变 1006 已经向运行时报告的回答，也不让建设备失败；两侧不一致只作为日志中的事实。

1006 结构的其余字段与 `pfnGetCaps` 的分派见[能力回答的设计](../../loading/caps/design.md)。

## 裁剪与剔除距离

D3D 的 `SV_ClipDistance` 与 `SV_CullDistance` 由应用写在任意图形阶段；Mali 没有独立的裁剪单元，PanVK 把距离降成 varying 与片元段的检查：

- 距离的四个固定槽（`CLIP_DIST0`、`CLIP_DIST1`、`CULL_DIST0`、`CULL_DIST1`）由 `panvk_clip_cull.h` 的固定 varying 掩码排出，编译与绘制读同一份。
- 顶点段或几何段写出的距离经 `panvk_nir_lower_clip_cull_distance_to_vec4s` 降成 `vec4`；片元段按固定槽取回，裁剪距离有小于 0 的分量、或剔除距离有落在内侧的分量时丢弃片元。
- 这些降低在 PanVK 的几何模拟路径里执行：几何段存在时由几何段输出距离，没有几何段时由顶点段输出。

前提是内部设备启用了 `shaderClipDistance` 与 `shaderCullDistance`。PanVK 只在 v10 且几何着色器开关 `RK_VK_GS` 不为 `0` 时报告这两项，因此它们与几何段同一条开关。开关关闭时，声明 `ClipDistance` 或 `CullDistance` 能力的着色器在编译入口被拒绝（原因写能力名），D3D 11_0 对裁剪与剔除距离的要求因此不满足。

限制：本模块不另写降低，也不在前端按签名条目重算距离。距离是否按应用预期裁掉图元，只能在上板时用探针读回覆盖范围确认。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 有效上限由纯函数按图形能力计算，并截到 16 | D3D12 允许 16 个；`multiViewport` 未启用时 Vulkan 只收一个；截到 16 同时保证不越过运行时动态状态数组的容量 | 恒按 16；恒按 1；在 PanVK 一侧按 `maxViewports` 拒绝 | `D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE` 与运行时动态状态数组的容量；PanVK 入口的核对规则见[动态状态的设计](../../draw/dynamic-state/design.md) |
| 命令列表第一次用到上限时取一次图形能力并缓存 | 图形能力在设备一生内不变，每个列表取一次即可；取不到时按 1 并写一次原因，绘制不因此失败 | 每次设视口与裁剪框都取一次 | 后端表 `gfx_caps` 的取值来自设备的启用特性与物理设备属性 |
| 超过有效上限时仅存前上限个，并写一行原因 | 写入不越界；日志写出入口、个数与上限，上板时能区分应用的写法与硬件能力 | 不截断，交给 PanVK 拒绝；静默丢弃 | 本模块的命令列表入口与[动态状态的设计](../../draw/dynamic-state/design.md)的参数核对 |
| 1006 的这一位按适配器的硬件事实与开关回答，建设备时与设备的图形能力核对 | 能力回答是纯函数、取不到设备对象；判据与 PanVK 报告这两项相同，两侧同源；核对让不一致在日志里可见，而不改变回答或让建设备失败 | 取设备的图形能力回答；不报这一位 | 见[能力回答的设计](../../loading/caps/design.md)的"1006 的视口号与层号输出能力"一节 |
| 裁剪与剔除距离不另写降低 | PanVK 的几何模拟链已按启用特性降低距离；前端再写一份会有两套实现与两套错误路径，结果只在上板可见 | 前端按 `SV_ClipDistance` 自算剔除；在签名条目里补距离 | `panvk_clip_cull.h`、`panvk_nir_lower_clip_cull_distance_to_vec4s` 与 PanVK 的固定 varying 掩码 |

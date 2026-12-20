# 光栅化的设计

上级：[光栅化](README.md)。字段对照、映射表与原因串见 [reference.md](reference.md)。

本模块只有一个纯函数 `d3d12_rasterizer_vk_translate`。输入是光栅化状态对象里存的 `D3D12DDI_RASTERIZER_DESC_0102` 副本与深度附件的 DSV 格式，输出是逐字段对应 Vulkan 光栅化状态的结构。函数不建设备、不建 Vulkan 管线、不写日志、不分配内存，也没有返回值之外的状态。

## 为什么做成纯函数

运行时的次序是：建光栅化状态对象 → 建图形管线状态 → 建完之后立即销毁状态对象与着色器对象（[状态对象](../state-objects/design.md)）。光栅化描述要在建图形管线状态时翻译，那时运行时给的描述缓冲可能已经释放。因此状态对象里存整份描述副本，翻译从副本出发。

翻译结果只用于填 Vulkan 的光栅化状态。建 Vulkan 管线要设备、管线布局与渲染通道，这些归图形管线状态的建立入口。把它们放进本模块会让翻译依赖设备，单测也就不能只用一个描述结构运行。

深度偏移的单位取决于深度附件的格式，而格式只有图形管线状态知道：图形管线状态经 `d3d12_format_dsv`（[格式](../../textures/formats/design.md)）换算出单位，作为第二个输入参数交下。第三个输入是内部设备的图形能力（后端表的 `gfx_caps` 一项），本模块据此判线框、深度钳制与裁剪、矩形线与宽线。除这两项外，翻译只读描述。

## 输出结构

| 结构 | 字段 | 对应 Vulkan |
|---|---|---|
| `d3d12_vk_raster_state` | `polygon_mode` | `VkPipelineRasterizationStateCreateInfo` 的 `polygonMode` |
| 同上 | `cull_mode` | 同结构的 `cullMode`（`VK_CULL_MODE_*_BIT` 的组合） |
| 同上 | `front_face` | 同结构的 `frontFace` |
| 同上 | `depth_clamp_enable` | 同结构的 `depthClampEnable` |
| 同上 | `rasterizer_discard_enable` | 同结构的 `rasterizerDiscardEnable`。本函数恒置假，由图形管线状态按流输出的 `RasterizedStream` 置真（[流输出](../../gs-tess-so/stream-output/design.md)） |
| 同上 | `rasterization_stream` | `VkPipelineRasterizationStateStreamCreateInfoEXT` 的 `rasterizationStream`。本函数恒写 0，由图形管线状态按流输出的 `RasterizedStream` 填；不为 0 时挂这个结构 |
| 同上 | `depth_bias_enable`、`depth_bias_constant_factor`、`depth_bias_clamp`、`depth_bias_slope_factor` | 同结构的 `depthBiasEnable` 与三个偏移字段 |
| 同上 | `line_width` | 同结构的 `lineWidth` |
| 同上 | `depth_clip_enable` | `VkPipelineRasterizationDepthClipStateCreateInfoEXT` 的 `depthClipEnable` |
| 同上 | `line_rasterization_mode`、`line_rasterization_state` | `VkPipelineRasterizationLineStateCreateInfoEXT` 的 `lineRasterizationMode`；后者的标志说明要不要挂这个结构 |
| 同上 | `conservative_rasterization_mode` | `VkPipelineRasterizationConservativeStateCreateInfoEXT` 的 `conservativeRasterizationMode`；`NONE`（-1）表示不挂 |
| 同上 | `forced_sample_count` | 无。Vulkan 没有对应的字段，原样交出 |
| 同上 | `scissor_enable` | 无。Vulkan 的剪刀测试总是开着，留给绘制段 |
| 同上 | `depth_bias_unit` | 无。按 DSV 格式计算的最小可表示深度差，供建成行与核对 |
| 同上 | `summary` | 无。描述的原值，供建成行 |
| 同上 | `unsupported`、`reason` | 拒绝的类别与原因，不是 Vulkan 字段 |
| `d3d12_vk_raster_summary` | `fill_mode`、`cull_mode`、`front_counter_clockwise`、三个深度偏移项、`line_rasterization_mode`、`forced_sample_count` | 无。D3D12 描述的原值 |

`vulkan.h` 不包含在本模块里。头文件把 Vulkan 的枚举与位标志声明成 `D3D12_VK_*` 常量，除保守光栅化的 `NONE` 哨兵外数值与 Vulkan 相同，仅作描述：填充模式 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2494-2495]，剔除位 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:3165-3167]，正面朝向 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2467-2468]，线光栅化方式 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:8063-8075]，深度偏移表示 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:18251-18254]。这样单测与前端可以不链 Vulkan 头，也避免同一个枚举名在 C 里定义两次。

## 填充、剔除与正面

| D3D12 | 值 | Vulkan |
|---|---|---|
| `D3D12DDI_FILL_MODE_SOLID` | 3 | `VK_POLYGON_MODE_FILL`（0） |
| `D3D12DDI_FILL_MODE_WIREFRAME` | 2 | `VK_POLYGON_MODE_LINE`（1） |
| `D3D12DDI_CULL_MODE_NONE` | 1 | `VK_CULL_MODE_NONE`（0） |
| `D3D12DDI_CULL_MODE_FRONT` | 2 | `VK_CULL_MODE_FRONT_BIT`（1） |
| `D3D12DDI_CULL_MODE_BACK` | 3 | `VK_CULL_MODE_BACK_BIT`（2） |

枚举的取值见 [SDK: um/d3d12umddi.h:753-766]；映射与 vkd3d-proton 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3729-3757]。D3D12 的剔除是单选，输出只有一个位或零，没有 `FRONT_AND_BACK`。

正面朝向：`FrontCounterClockwise` 为真表示顶点在渲染目标上逆时针时为正面，输出 `VK_FRONT_FACE_COUNTER_CLOCKWISE`；为假输出 `VK_FRONT_FACE_CLOCKWISE` [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3767]。

线框填充要 Vulkan 的 `fillModeNonSolid` 特性，绘制还走几何着色器的多边形模式路径。PanVK 只在 v10 且几何着色器开关（`RK_VK_GS`）打开时报这个特性 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:396-404]。翻译不查这个能力：开关由 PanVK 在建设备时读，翻译是纯函数，无法知道；线框的管线状态能否建成，与其它用到几何着色器路径的状态一样，由开发板判定。代价：`RK_VK_GS=0` 时线框管线在建 Vulkan 管线时失败，图形管线状态按后端失败处理。

## 深度偏移的单位换算

D3D12 对每个片元算一个偏移值加到深度上 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d11/d3d10-graphics-programming-guide-output-merger-stage-depth-bias]：

```
UNORM 深度或没有深度附件：Bias = DepthBias * r + SlopeScaledDepthBias * MaxDepthSlope
浮点深度：                Bias = DepthBias * 2^(指数(图元最大深度) - 23)
                          + SlopeScaledDepthBias * MaxDepthSlope
DepthBiasClamp > 0：Bias = min(DepthBiasClamp, Bias)
DepthBiasClamp < 0：Bias = max(DepthBiasClamp, Bias)
只有 DepthBias != 0 或 SlopeScaledDepthBias != 0 时 z = z + Bias
```

`r` 是深度格式的最小可表示值：`D16_UNORM` 是 1/65535，`D24_UNORM_S8_UINT` 是 1/16777215，浮点格式是 2^(指数 - 23)，随图元深度变化。DDI 的 `DepthBias` 是 `FLOAT`，取值以 r 为单位，不是深度值 [SDK: um/d3d12umddi.h:12499-12501]；公开 API 的 `D3D12_RASTERIZER_DESC` 用 `INT`、`D3D12_RASTERIZER_DESC1` 与 `D3D12_RASTERIZER_DESC2` 用 `FLOAT` [SDK: um/d3d12.h:1698-1749]。

Vulkan 侧，`depthBiasConstantFactor`、`depthBiasSlopeFactor` 与 `depthBiasClamp` 的算式相同，`r` 由 `VkDepthBiasRepresentationInfoEXT` 的 `depthBiasRepresentation` 选择：

- `LEAST_REPRESENTABLE_VALUE_FORMAT_EXT`：r 是深度附件格式的最小可表示值，与 D3D12 的 r 相同；
- `LEAST_REPRESENTABLE_VALUE_FORCE_UNORM_EXT`：r 按 UNORM 计算，供浮点深度使用，本驱动不报这个能力；
- `FLOAT_EXT`：把偏移按浮点表示处理，本驱动不报这个能力。

`depthBiasExact` 为真时实现不得为了"至少挪动一个最小可表示值"再放大偏移。不挂这个结构时的缺省是 FORMAT 表示且 `depthBiasExact` 为假 [参考: mesa/src/mesa-26.0.8/src/vulkan/runtime/vk_graphics_state.c:3146-3152]。

PanVK 报出 `VK_EXT_depth_bias_control`，三个特性里只有 `depthBiasExact` 为真，`leastRepresentableValueForceUnormRepresentation` 与 `floatRepresentation` 为假 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:594-598]。因此本驱动只能用 FORMAT 表示；vkd3d-proton 在支持时会给 UNORM 深度改用 FORCE_UNORM，这里不能照搬 [参考: ext-src/vkd3d-proton/libs/vkd3d/vkd3d_private.h:6901-6915]。

按 DSV 格式的换算：

| DSV 格式 | D3D12 的 r | Vulkan 的表示 | 输出的 `depth_bias_unit` | 换算 |
|---|---|---|---|---|
| `D16_UNORM`（55） | 1/65535 | FORMAT | 1/65535 | `DepthBias` 原样作 `depthBiasConstantFactor`，乘 1 次不改变取值 |
| `D24_UNORM_S8_UINT`（45） | 1/16777215 | FORMAT | 1/16777215 | 同上 |
| `D32_FLOAT`（40）、`D32_FLOAT_S8X24_UINT`（20） | 2^(指数(图元最大深度) - 23) | FORMAT | 0（随图元变化，不是常数） | 同上；单位由硬件按格式与片元深度算 |
| 没有深度附件（`DXGI_FORMAT_UNKNOWN`） | 不起作用 | FORMAT | 0 | 同上；没有深度附件时偏移不参与合成 |

三种有深度的情形都原样交出，不做乘法：D3D12 与 Vulkan 的 r 是同一个量，同时 PanVK 把三个因子直接写进硬件的深度偏移字段 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:2527-2532]，格式相关的单位由硬件处理 [推断]。设图形状态不挂 `VkDepthBiasRepresentationInfoEXT`，深度偏移按 Vulkan 的缺省表示（按格式的最小可表示值）。

单位由 `d3d12_format_dsv` 按深度模板附件的格式给出：16 位深度（`D16_UNORM`、`R16_TYPELESS`、`R16_UNORM`）是 1/65535，24 位深度（R24G8 族）是 1/16777215，浮点深度（R32 与 R32G8X24 两族）与没有深度附件时是 0。不能作深度模板目标的格式按没有深度附件，单位 0；光栅化本身不因格式拒绝。

`DepthBiasClamp` 单独非零不开启偏移：D3D12 只在 `DepthBias` 或 `SlopeScaledDepthBias` 非零时把 Bias 加到深度，vkd3d-proton 的 `depthBiasEnable` 也这样算 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3770]。三个值都原样交出，非数（NaN）与无穷也照原样，与本驱动的 Vulkan 管线一致，不在这里校验。

## 深度裁剪与钳制

按 vkd3d-proton 的 `rs_depth_clip_info_from_d3d12` [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3796-3806]：`depth_clamp_enable` 恒为真，`depth_clip_enable` 取 `DepthClipEnable`。D3D 的深度在进入输出合并之前总是钳制到视口的 `[MinDepth, MaxDepth]`，包括像素着色器写出的深度 [参考: D3D11_3_FunctionalSpec.htm 的输出合并深度钳制一节]；裁剪是另一回事，由 `DepthClipEnable` 单独决定。

设图形状态总是挂 `VkPipelineRasterizationDepthClipStateCreateInfoEXT`（`depth_clip_state` 为真）：只开钳制而不挂这个结构时 Vulkan 把裁剪关掉 [参考: ext-src/vulkan-docs/chapters/vertexpostproc.adoc:950-958]。本驱动启用 `depthClamp` 与 `VK_EXT_depth_clip_enable` 的 `depthClipEnable`（[内部设备](../../backend/device-mode/design.md)的启用名单）。内部设备没有启用其中一项时退回能表达的写法并记 `note`：没有 `depthClamp` 时不钳制；没有 `depthClipEnable` 时不挂裁剪结构，裁剪改由钳制的开关表达（`depthClampEnable = !DepthClipEnable`）。

## 线光栅化

D3D12 的四种线光栅化方式 [SDK: um/d3d12umddi.h:12486-12492]：

| D3D12 | 值 | Vulkan 的 `lineRasterizationMode` | `lineWidth` | 是否需要线状态结构 |
|---|---|---|---|---|
| `ALIASED` | 0 | `DEFAULT`（0） | 1.0 | 否 |
| `ALPHA_ANTIALIASED` | 1 | 要 `RECTANGULAR_SMOOTH`（3），本驱动报 `smoothLines=false`，退回 `DEFAULT`（0） | 1.0 | 按拓扑 |
| `QUADRILATERAL_WIDE` | 2 | `RECTANGULAR`（1） | 1.4 | 按拓扑 |
| `QUADRILATERAL_NARROW` | 3 | `RECTANGULAR`（1） | 1.0 | 按拓扑 |

Vulkan 的线光栅化方式是缺省、矩形、Bresenham 与矩形平滑四种，没有"矩形 Bresenham"一项 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:8063-8075]。`ALIASED` 映射到 `DEFAULT`：两者都是不做抗锯齿的 1 像素线，缺省模式由实现选择，Mali 的缺省线规则就是单像素的 [推断]；vkd3d-proton 也把 `ALIASED` 留作 `DEFAULT` [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3836-3840]。驱动报 `bresenhamLines=true`，将来若要固定成 Bresenham 可以改这一项，本驱动目前不需要。

`QUADRILATERAL_WIDE` 是 1.4 像素宽的四边形线，映射到矩形线并用 `lineWidth=1.4` 表达，vkd3d-proton 取同一个值 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3846-3851]。驱动报 `wideLines=true`，线宽上限 7.9921875、粒度 1/128 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:404、:1010-1012]，1.4 落在范围里，硬件把它量化成 179/128（1.3984375）。

`ALPHA_ANTIALIASED` 要矩形平滑线，驱动报 `smoothLines=false` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:559-561]。按 vkd3d-proton 退回缺省线并记 `note`，不拒绝 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3842-3847]：开发板实测建管线状态被拒时设备被移除。矩形线缺 `rectangularLines`、宽线缺 `wideLines` 时同样按 vkd3d-proton 退回缺省线与 1 像素并记 `note`。

`line_rasterization_state` 为真表示要挂 `VkPipelineRasterizationLineStateCreateInfoEXT`。本模块恒置假，由图形管线状态按 vkd3d-proton 的条件填：画的是线（拓扑类型是线），或画三角形（拓扑类型是三角形或未指定）而填充模式是线框，且内部设备启用了线光栅化扩展 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5135-5143]。点与实心三角形不挂：非缺省的线光栅化方式会影响三角形的光栅化 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3869-3871]。

## 强制采样数

`ForcedSampleCount` 只收 D3D12 公开规范的 0、1、4、8、16 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_rasterizer_desc]，D3D12 的状态对象也按这五个取值校验（[状态对象](../state-objects/design.md)）。翻译原样交出这五个取值；其余取值按 vkd3d-proton 忽略（它对任何非 0 的取值都只写一行忽略 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3776-3777]），按 0 交出并在 `note` 写出原值，不拒绝：拒绝会使运行时移除设备。

Vulkan 没有"强制采样数"这个字段：光栅化的采样数来自多重采样状态的 `rasterizationSamples`，它与颜色附件、深度附件的采样数必须一致。D3D12 的强制采样数用于 UAV 渲染或单采样渲染目标上的高采样率光栅化，这类组合在 Vulkan 没有逐字段的对应。取值离开本模块之后由图形管线状态的计划使用（`d3d12_fsc_rules.h`），再由 PanVK 的帧缓冲描述符、采样位置表与绘制描述符实现：

- 有附件时按 0、1、大于 1 三档写帧缓冲描述符：0 按目标采样数，1 按目标采样数存而按单采样图样光栅化，大于 1 只存一个采样并按 N 采样图样光栅化。
- 取值 1 配单采样目标归 0；大于 1 且有颜色渲染目标时，片元段的覆盖掩码加宽到全部采样。
- 没有颜色渲染目标也没有深度模板附件时走无附件渲染，光栅化采样数取强制采样数与 `SampleDesc.Count` 中较大的一个。
- 取值大于 0 又与深度模板视图或深度、模板测试同用，或大于 1 配多重采样渲染目标，是规范未定义的组合，由计划写说明并照画或按 0 处理。

细节见[功能等级 11_1 的设计](../../loading/feature-level-11-1/design.md)的"强制采样数"。

## 保守光栅化

`ConservativeRasterizationMode` 取 `OFF` 时不挂 `VkPipelineRasterizationConservativeStateCreateInfoEXT`，输出 `NONE`（-1）；取 `ON` 时写原因并置 `unsupported`。Vulkan 的三个取值是 `DISABLED`（0）、`OVERESTIMATE`（1）与 `UNDERESTIMATE`（2）[参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:15166-15168]，本模块另加 `NONE`（-1）作哨兵，表示不挂这个结构，是镜像常量里唯一与 Vulkan 数值不同的项。PanVK 不报 `VK_EXT_conservative_rasterization`：在 `src/panfrost/vulkan/` 下搜 `conservative` 与 `Conservative`（扩展表、特性表与绘制一侧均没有命中，只有 `panvk_mempool.c` 的注释含该词），未查到保守光栅化的能力与结构。因此没有能填的取值。状态对象按取值域收下 `ON`，拒绝发生在建图形管线状态时，原因串写出 `ON` 与本驱动缺的扩展。

## 剪刀

`ScissorEnable` 不映射到 Vulkan 的光栅化状态：Vulkan 的剪刀测试总是开着，剪刀框来自动态状态或管线状态。翻译只交出 `scissor_enable`，图形管线状态与绘制段据此决定剪刀框是整张渲染目标（D3D12 的假）还是命令里给的范围（真）。把开关放在这里而不是丢弃，是因为它是描述的一部分，建成行要写出运行时的值。

## 拒绝与 `unsupported`

翻译入口成功时返回空指针，`reason` 为空串；失败时把原因写进 `reason`，返回它的指针。原因串写出对象、字段与原值，例：

```
rasterizer: ConservativeRasterizationMode=2 is not OFF (0) or ON (1)
rasterizer: FillMode=2 (WIREFRAME) needs the fillModeNonSolid feature; the internal device does not enable it (PanVK reports it only on v10 with the geometry shader switch RK_VK_GS on)
```

`unsupported` 区分两类拒绝：内部设备缺少能力时置 1，图形管线状态转成 `E_NOTIMPL`；参数不合法时置 0，转成 `E_INVALIDARG`。本模块的两处能力拒绝是线框（缺 `fillModeNonSolid`；PanVK 用多边形模式的几何着色器画线框，只在 v10 且几何着色器开关打开时报告）与保守光栅化，其余是保守光栅化的取值不在枚举范围。

填充、剔除、线光栅化与强制采样数四项的表外取值不拒绝，与 vkd3d-proton 相同：填充取实心、剔除取不剔除、线光栅化取缺省线与 1 像素、强制采样数按 0，`note` 写出字段与原值，由调用方写一行 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3729-3757、3836-3866]。

校验的次序固定：描述或能力为空 → 填充模式的退回与能力 → 剔除模式的退回 → 深度裁剪与钳制 → 线光栅化方式的退回 → 强制采样数的退回 → 保守光栅化的范围与能力。几项都退回时 `note` 只留最后一项。命中第一条即返回；失败时输出结构里只保留出错项之前已经写好的字段，调用方不得使用。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 纯函数，只收描述副本与 DSV 格式 | 运行时在建图形管线状态之前可能释放描述缓冲；单测可以不建设备 | 在翻译里查能力、建 Vulkan 对象 | [状态对象](../state-objects/design.md)的复制规则 |
| 输出普通结构，不输出 `VkPipeline` | Vulkan 管线要设备、管线布局与渲染通道，归图形管线状态 | 翻译里建管线 | 运行时的次序 |
| 深度偏移单位作为输入参数 | 单位按格式换算，渲染目标与深度格式只经 `d3d12_format_dsv` 一个函数 | 本模块自带一张格式名单 | 深度偏移的算式 |
| 偏移三项原样交出，表示恒为 FORMAT | 本驱动只报 FORMAT 表示与 `depthBiasExact`，D3D12 的 r 与 Vulkan 的 r 相同 | 按格式做乘法换算；给 UNORM 深度改用 FORCE_UNORM | [参考: ext-src/vkd3d-proton/libs/vkd3d/vkd3d_private.h:6901-6915] |
| `depthBiasExact` 恒为真 | 本驱动报 `depthBiasExact=true`；D3D12 的偏移不额外放大 | 交给调用方按设备特性填 | 同上 |
| `DepthBiasClamp` 单独非零不开启偏移 | D3D12 与 vkd3d-proton 都只在常数或斜率非零时加偏移 | 任一非零就开启 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3770] |
| 深度钳制恒开、裁剪单独表达 | D3D 的深度总是钳制，裁剪由 `DepthClipEnable` 决定 | 只在不裁剪时开钳制 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3796-3806] |
| `ALIASED` 用 `DEFAULT` | 两者都是单像素非抗锯齿线，缺省由实现选择 | 固定成 Bresenham | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3836-3840] |
| 宽线用矩形线加 1.4 线宽 | D3D12 的四边形宽线是 1.4 像素 | 用一个固定的线宽 1 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3846-3851] |
| 平滑线退回缺省线并写一行 | 拒绝会移除设备；vkd3d-proton 同样退回 | 拒绝 | 驱动报 `smoothLines=false` |
| 强制采样数原样交出 | Vulkan 没有对应字段；组合规则要采样描述与附件信息，这些都归图形管线状态的计划，生效在 PanVK 一侧 | 在这里拒绝或改采样数 | D3D12 公开规范；[功能等级 11_1 的设计](../../loading/feature-level-11-1/design.md) |
| 保守光栅化 `ON` 拒绝 | 本驱动不报这个扩展 | 照 `OVERESTIMATE` 输出 | 驱动报的扩展表 |
| 剪刀开关留给绘制段 | Vulkan 的剪刀测试总是开着 | 映射成 `VK_CULL_MODE` 之类的位 | Vulkan 的剪刀模型 |
| 填充、剔除、线光栅化与强制采样数的表外取值退回缺省值并记 `note` | 拒绝会使运行时移除设备；vkd3d-proton 同样退回 | 写原因拒绝 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3729-3757、3776-3777、3836-3866] |

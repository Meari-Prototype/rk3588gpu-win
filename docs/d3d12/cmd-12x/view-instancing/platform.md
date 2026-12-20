# 视图实例化的平台规则

本文件写视图实例化只属于系统与硬件的外部规则：D3D12 的层级与个数上限、`SV_ViewID` 在未启用时的取值、Vulkan 多视图通道的语义、多视图通道里查询的连续下标、PanVK 的能力报告与按掩码降低多视图、翻译库的选项。本驱动自己的判定见 [design.md](design.md)。

原文取自本机的规格、Vulkan 文档与 mesa 源码：

- D3D12 规格：`ext-src\DirectX-Specs\d3d\ViewInstancing.md`，引用写作 `[参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:<行号>]`。
- Vulkan 文档：`ext-src\vulkan-docs\chapters\`，引用写作 `[参考: ext-src/vulkan-docs/chapters/<文件>:<行号>]`。
- 参考实现：`ext-src\vkd3d-proton`，引用写作 `[参考: ext-src/vkd3d-proton/<路径>:<行号>]`。
- DDI 头文件：WDK 的 `um\d3d12umddi.h`，引用写作 `[SDK: um/d3d12umddi.h:<行号>]`。

## D3D12 一侧

个数上限是 4（`D3D12_MAX_VIEW_INSTANCE_COUNT`）[参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:156-163]。

`ViewInstanceCount` 为 0 等同 1：

> The absence of a view instancing declaration or ViewInstanceCount set to 0 in a PSO means view instancing is disabled. What disabled really means is rendering behaves the same as having ViewInstanceCount set to 1. Shaders that input SV_ViewID will only see the value 0

[参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:110-116]

因此不带视图实例化的管线状态与个数 0 的管线逐条相同，`SV_ViewID` 在着色器里是常量 0。翻译库按此实现：不开视图实例化选项时 `SV_ViewID` 译成常量 0（`dxil_geometry.cpp` 的 `build_view_instance_id`）。这使读 `SV_ViewID` 的着色器在 11_0 级就能编、不要求 `multiview`。

实例掩码的语义：

> Set a mask controlling which view instances are enabled for subsequent draws. If bit *i* starting from the LSB is set, view instance *i* is enabled.

> The view instance mask defaults to 0 (all views disabled).

[参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:168-187]

Bundle 的继承语义：

> Bundles do not inherit the view instance mask in from the caller, and the state starts at the default of 0. ... View instance mask state set by a bundle does leak back out to the caller after the bundle completes.

[参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:190-197]

层级 1 的含义：

> Tier 1 | View instancing supported by draw level looping only. The shader feeding the rasterizer cannot output viewport array index or render target array index. View instance locations come from the view instancing declaration in the PSO.

[参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:487]

本驱动报层级 1。层级 1 的最低要求不含"进入光栅化的着色器输出视口号与层号"，本驱动比它多一项：图形能力同时报 `shaderOutputViewportIndex` 与 `multiViewport` 时，`SV_ViewportArrayIndex` 由视口表换成 `ViewportIndex` 输出（探针的 `vinst_vp` 用到）。层号（`SV_RenderTargetArrayIndex`）不由着色器输出。

层级 1 要求着色器模型 6.1（6.1 才引入 `SV_ViewID`）：运行时的校验串是 `Drivers that support D3D12DDI_VIEW_INSTANCING_TIER_1 or greater must expose shader model 6.1.`，违反时以 `0x887A0020` 终止建设备，见[加载与设备的平台规则](../../loading/caps/platform.md)的层级与着色器模型对照表。

## Vulkan 一侧

### 多视图通道

`viewMask` 非 0 时 `layerCount` 不读，掩码的每一位是一个视图，图层号就是视图号（Vulkan 1.1 多视图）：

> pname:layerCount is the number of layers rendered to in each attachment when pname:viewMask is `0`.

> pname:viewMask is a bitfield of view indices describing which views are active during rendering, when it is not `0`.

[参考: ext-src/vulkan-docs/chapters/renderpass.adoc:168-171]

两条使用条件 [参考: ext-src/vulkan-docs/chapters/renderpass.adoc:816-820]：

- `multiview` 特性未启用时 `viewMask` 必须为 0（`VUID-VkRenderingInfo-multiview-06127`）；
- `viewMask` 的最高位小于 `maxMultiviewViewCount`（`VUID-VkRenderingInfo-viewMask-06128`）。

因此规则头把层号上限取 `min(maxMultiviewViewCount, 8)`，并在 PanVK 一侧复核一次（掩码的最高位）。掩码为 1 而 `maxMultiviewViewCount` 为 0 时 `1 << max` 在 32 位里回绕，PanVK 按"max 不小于 32"先分开判。

### 多视图通道里的查询

> If queries are used while executing a render pass instance that has multiview enabled, the query uses [eq]#N# consecutive query indices in the query pool (starting at pname:query) where [eq]#N# is the number of bits set in the view mask

[参考: ext-src/vulkan-docs/chapters/queries.adoc:749]

只占一个槽而视图有两个以上时，PanVK 会把结果写进相邻的槽、改坏别的查询。因此分段查询按通道视图掩码的位数取 N 个连续槽，见 [design.md](design.md) 的"分段查询的连续槽"。

## PanVK 一侧

物理设备在 v10 上的报告（`panvk_vX_physical_device.c`）：

| 项 | 取值 | 含义 |
|---|---|---|
| `multiview` | 真 | 多视图可用 |
| `multiviewGeometryShader` | 假 | 多视图通道里没有几何段 |
| `multiviewTessellationShader` | 假 | 多视图通道里没有外壳与域段 |
| `maxMultiviewViewCount` | 8 | 掩码最高位小于 8 |
| `shaderOutputViewportIndex` | 由 `RK_VK_GS` 与架构号决定 | 架构 10 且开关不为 `"0"` 时为真 |
| `shaderOutputLayer` | 同上 | 层号输出 |

v10 的 `apiVersion` 是 1.4，`vkCmdSetDepthBiasEnable` 与动态渲染都是核心功能，不必另启用扩展。

PanVK 在编译时按通道状态的视图掩码降低多视图：`panvk_d3d12_gfx_shader.c` 把掩码写进 `vk_render_pass_state.view_mask` 交给 `vk_spirv_to_nir`，PanVK 的按视图循环据此逐视图复制顶点处理、把 `SV_ViewID` 换成视图号。因此编译、通道与图形状态三处的掩码必须相同。

按视图循环由 `nir_lower_multiview` 完成：它把顶点着色器的函数体包进按视图的循环，每个视图各写一份输出 [参考: src/panfrost/compiler/nir/nir_lower_multiview.c:182-328]。Mali 没有视口结构，视口变换在顶点着色器里做：写了视口号的程序按视口号从驱动放在内存里的视口数组取一条记录，片元段按 varying 缓冲固定槽里的视口号取该视口的裁剪框。因此多视图里每个视图可以带自己的视口号，条件是每个视图的位置变换按"同一个视图写下的视口号"取记录（做法见 [design.md](design.md) 的"按视图选视口"）；片元段读的这个槽由顶点段每个视图各写一份。

顶点段写内存（`writes_memory`）而 `vertexPipelineStoresAndAtomics` 未启用时，PanVK 的多视图降低会走到断言；PanVK 一侧在带视图掩码的编译里先收集 `nir_shader_gather_info`，遇到这一支写原因拒绝（`nir->info.writes_memory` 只有收集之后才有效）。

## 翻译库一侧

`dxil-spirv` 的视图实例化选项是 `DXIL_SPV_OPTION_VIEW_INSTANCING`，选项结构只有在第一个头文件之前定义 `DXIL_SPV_ENABLE_EXPERIMENTAL_MULTIVIEW` 时才可见。选项的四个取值：

| 字段 | 本驱动的取值 |
|---|---|
| `enabled` | 恒真 |
| `last_pre_rasterization_stage` | 只在最后一个光栅化前的阶段为真；规则头已拒绝带几何与细分段的视图实例化，因此只有顶点段 |
| `view_index_to_view_instance_spec_id` | 号 1 |
| `view_instance_to_viewport_spec_id` | 视口表非 0 时为号 2，否则 `UINT32_MAX` |

翻译库按号 1 从 Vulkan 的 `ViewIndex` 反查 D3D12 的 `SV_ViewID`；按号 2 由最后一个光栅化前的阶段把视图的视口号写进 `ViewportIndex` 内建输出 [参考: subprojects/dxil-spirv/opcodes/dxil/dxil_geometry.cpp:276-351]。视口表为 0（号 2 是 `UINT32_MAX`）时不写 `ViewportIndex`，全部视图按 0 号视口变换位置。层号不由着色器写，PanVK 按通道的视图掩码逐视图给出（与 vkd3d-proton 相同，`state.c` 的视图实例化一段）。

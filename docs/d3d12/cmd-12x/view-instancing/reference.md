# 视图实例化的参考

上级：[视图实例化](README.md)。做法与理由见 [design.md](design.md)；外部规则见 [platform.md](platform.md)；测试见 [testing.md](testing.md)。

## 入口

`pfnSetViewInstanceMask` 是命令列表表的下标 57，原型 `PFND3D12DDI_SETVIEWINSTANCEMASK_0033`，返回 `VOID`：

| 参数 | 类型 | 说明 |
|---|---|---|
| `hCommandList` | `D3D12DDI_HCOMMANDLIST` | 正在录制的列表 |
| `Mask` | `UINT` | 视图实例掩码；位 i 为 1 表示视图 i 参与绘制 |

[SDK: um/d3d12umddi.h:6301]

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c`（`d3d12_cmd_list_set_view_instance_mask`），存进命令列表内嵌的绘制状态；Bundle 上录成命令包。掩码全部 32 位照存，取有效层掩码时只看低 `ViewInstanceCount` 位。

### 管线状态的输入

视图实例化描述是 `D3D12DDI_VIEW_INSTANCING_DESC`，随 `D3D12DDIARG_CREATE_PIPELINE_STATE_0033` 的 `ViewInstancingDesc` 交下来 [SDK: um/d3d12umddi.h:6276-6282]：

| 字段 | 类型 | 说明 |
|---|---|---|
| `ViewInstanceCount` | `UINT` | 视图个数；0 表示不启用（等同 1） |
| `pViewInstanceLocations` | `const D3D12DDI_VIEW_INSTANCE_LOCATION *` | 位置数组，个数与前面相同 |
| `Flags` | `D3D12DDI_VIEW_INSTANCING_FLAGS` | 0x0 或 0x1（`ENABLE_VIEW_INSTANCE_MASKING`） |

一个位置是 `D3D12DDI_VIEW_INSTANCE_LOCATION`：`ViewportArrayIndex` 与 `RenderTargetArrayIndex` [SDK: um/d3d12umddi.h:6256-6260]。应用侧的上限 `D3D12_MAX_VIEW_INSTANCE_COUNT` 是 4 [SDK: um/d3d12.h:1073]。

标志只有两位 [SDK: um/d3d12umddi.h:6263-6267]：`D3D12DDI_VIEW_INSTANCING_FLAG_NONE`（0）与 `D3D12DDI_VIEW_INSTANCING_FLAG_ENABLE_VIEW_INSTANCE_MASKING`（0x1）。

### 计划的结构

`struct d3d12_vinst_plan`（`d3d12_vinst_rules.h`）是规则头的输出：

| 字段 | 含义 |
|---|---|
| `state.view_count` | 视图个数；0 表示不启用 |
| `state.flags` | 标志原值 |
| `state.layer_mask` | 层掩码：各视图 `1 << RenderTargetArrayIndex` 之或 |
| `state.view_index_to_view_id` | 视图号表：第 i 个视图的编号写在 `RenderTargetArrayIndex × 2` 起的两位 |
| `state.view_id_to_viewport` | 视口表：第 i 个视图的视口号写在 `8 × i` 起的八位 |
| `state.mask_enabled` | `ENABLE_VIEW_INSTANCE_MASKING` 是否置位 |
| `state.viewport_output` | 视口表是否非 0（要写 `ViewportIndex`） |
| `state.variant_count` | 多视图路径是层掩码的非空子集个数（最多 15），逐视图展开是视图个数 |
| `state.per_view` | 走逐视图展开；为真时 `layer_mask` 与 `view_index_to_view_id` 为 0 |
| `state.view_layers[4]` | 各视图 `RenderTargetArrayIndex` 的原值（逐视图展开按它写层号） |
| `unknown_flags` | 0x1 之外的位，不算错 |
| `per_view_why` | 走逐视图展开的原因短语；多视图路径为空 |
| `reject.why`、`.field`、`.index`、`.value` | 第一条错误的原因短语、字段名、视图下标与取值 |
| `hr` | `S_OK`、`E_INVALIDARG` 或 `E_NOTIMPL` |

输入是 `struct d3d12_vinst_request`：描述的三项、几何段与细分段的存在标志，以及内部设备的多视图能力 `struct d3d12_vinst_caps`（`multiview`、`max_multiview_view_count`、`multiview_geometry_shader`、`multiview_tessellation_shader`、`shader_output_viewport_index`、`multi_viewport`、`shader_output_layer`）。

两个几何句柄的存在标志取着色器对象校验之后的取值：几何句柄只带流输出声明时 `has_geometry` 为假，按句柄判会把这种管线误拒成"带几何段的多视图"。

### 纯函数

| 函数 | 入参 | 返回 | 用途 |
|---|---|---|---|
| `d3d12_vinst_plan_make(request, plan)` | 输入、计划 | `HRESULT` | 按判定次序出计划 |
| `d3d12_vinst_variant_count(layer_mask)` | 层掩码 | `2^位数 - 1` | 变体份数 |
| `d3d12_vinst_variant_mask(layer_mask, variant)` | 层掩码、下标 | 该变体的视图掩码 | 展开（与下标互为反函数） |
| `d3d12_vinst_variant_index(layer_mask, mask)` | 层掩码、子集 | 变体下标（压紧值减 1） | 绘制时选变体 |
| `d3d12_vinst_view_at_layer(state, layer)` | 摘要、层号 | 该层的视图编号 | 有效掩码的换算 |
| `d3d12_vinst_effective_mask(state, instance_mask)` | 摘要、实例掩码 | 有效层掩码；0 表示不选任何视图 | 绘制前的换算 |
| `d3d12_vinst_compiled_variants(state)` | 摘要 | 实际编出的份数（多视图路径不带掩码标志时 1；逐视图展开是视图个数） | 建立一侧的循环上界 |
| `d3d12_vinst_variant_params(state, variant, out)` | 摘要、下标 | 这一份的视图掩码、号 1 与号 2 的取值、要不要写视口号、层号 | 建立一侧每一份的编译参数（两条路径共用） |
| `d3d12_vinst_loop_views(state, instance_mask)` | 摘要、实例掩码 | 逐视图展开时要画的视图（位 i 是视图 i） | 绘制前选视图 |

## 与后端的接法

前端不引 Vulkan 头：两处参数经设备后端表的"绘制"一节交下去。

| 后端项 | 视图实例化相关的参数 | 换算 |
|---|---|---|
| `gfx_shader_compile` | `const struct d3d12_gfx_view_instancing *vi` | 换成翻译库的 `VIEW_INSTANCING` 选项与两个特化常量；`vi` 为空或 `view_mask` 为 0 时不设选项 |
| `cmd_set_gfx_state` | `uint32_t view_mask` | 写进 `VkPipelineRenderingCreateInfo.viewMask` |
| `cmd_begin_rendering` | `struct d3d12_draw_render_params` 的 `view_mask` | 写进 `VkRenderingInfo.viewMask`；非 0 时层数由掩码决定 |
| `cmd_set_stencil_reference` | — | 与本模块无关，列在此处说明同一节的其他项不受影响 |

`struct d3d12_gfx_view_instancing` 的四个字段是 `view_mask`、`view_index_to_view_id`、`view_id_to_viewport` 与 `viewport_output`（`d3d12_draw_types.h`）。两个特化常量号定义在同一处：

| 宏 | 取值 | 用途 |
|---|---|---|
| `D3D12_VINST_SPEC_ID_VIEW_INDEX_TO_VIEW_ID` | 1 | 视图号表 |
| `D3D12_VINST_SPEC_ID_VIEW_ID_TO_VIEWPORT` | 2 | 视口表；视口表为 0 时写 `UINT32_MAX` |

翻译选项另设一个占位的 `DYNAMIC_VIEW_INSTANCING_OFFSETS` 元描述符：本驱动的动态路径不用它，不设时翻译库在动态视图实例化的检查处报错。

PanVK 编译顶点段时，设备的"按视图取视口号"一位（`struct panvk_device` 的 `per_view_viewport_index`）经 `panvk_nir_lower_viewport_index` 的第三个实参 `per_view` 交给编译器的 `pan_nir_lower_viewport_index`：为真时视口变换按视图取视口记录，为假时不认按视图的视口号写。只有 D3D12 的内部设备打开这一位，做法与理由见 [design.md](design.md) 的"按视图选视口"。

## 日志行

原因只写第一次、之后计数。入口名按调用点取 `pfnCreatePipelineState`、`pfnSetViewInstanceMask`、`pfnDrawInstanced`、`pfnDrawIndexedInstanced`、`pfnExecuteIndirect`、`pfnBeginQuery`、`pfnEndQuery` 之一。

### 建管线状态的拒绝

拒绝行由创建入口统一写，原因短语由规则头给出：

```text
pfnCreatePipelineState: graphics pipeline state <pso> rejected: ViewInstanceCount=<n> pViewInstanceLocations=<p> Flags=0x<f> locations [<v> vp=<n> rt=<n>, ...]: view <i> <字段>=<n>, <原因短语>, E_NOTIMPL (0x80004001), device <dev>, hVertexShader=<p>, hPixelShader=<p>, hRootSignature=<p>, return 0x80004001; nothing is translated and no count changes
```

原因短语：

| 原因短语 | 触发 | 字段名 |
|---|---|---|
| `the internal device does not enable multiview` | 内部设备没有启用 `multiview` | `multiview` |
| `the view is drawn per view and its layer is written by the vertex or domain stage, but the internal device does not report shaderOutputLayer` | 逐视图展开、没有几何段、层号非 0 而内部设备不报 `shaderOutputLayer` | `RenderTargetArrayIndex` |
| `the viewport table is not 0 but the internal device cannot write ViewportIndex (shaderOutputViewportIndex or multiViewport is off)` | 视口表非 0 而写不出视口号 | `ViewportArrayIndex` |
| `the view instance count exceeds D3D12_MAX_VIEW_INSTANCE_COUNT` | 个数大于 4（`E_INVALIDARG`） | `ViewInstanceCount` |
| `the location array is NULL while the count is not 0` | 数组为空（`E_INVALIDARG`） | `pViewInstanceLocations` |

未知标志位：

```text
pfnCreatePipelineState: graphics pipeline state <pso>: ViewInstancingDesc.Flags=0x<f> has bits outside ENABLE_VIEW_INSTANCE_MASKING (0x1), namely 0x<x>; the bits are ignored and the pipeline state is built
```

运行时着色器缓存不收、管线库按份存与换用：

```text
pfnCreatePipelineState: graphics pipeline state <pso>: view instancing present (<n> views, layer mask 0x<m>, view index table 0x<i>, viewport table 0x<t>, <c> variants): the shader cache is not used (the pipeline library stores these stages by entry and per variant), the stages are translated once and compiled per variant
```

逐视图展开（带几何段或外壳与域段、同一层号用两次、层号不小于 `min(maxMultiviewViewCount, 8)`）的管线状态在建成行之前另有一行，原因短语是 `a geometry stage is present and the physical device does not report multiviewGeometryShader`、`hull and domain stages are present and the physical device does not report multiviewTessellationShader`、`a render target array index is not below min(maxMultiviewViewCount, 8)` 或 `the same render target array index is used for two views`；建成行的 `mask=0x0 id=0x0`、`variants=` 是视图个数：

```text
pfnCreatePipelineState: graphics pipeline state <pso>: view instancing drawn per view (<n> draws per draw), layers <l0>/<l1>/<l2>/<l3>, <k> layer-0 fallback variant(s): <原因短语>
```

PanVK 编译入口写层号的一步（mesa 日志，各写第一次）：阶段不是顶点、域或几何段时 `panvk_d3d12: graphics shader compile rejected: layer <n> is to be written by the <阶段> shader; ...`；着色器自己已写 `Layer` 时 `panvk_d3d12: graphics shader compile: the <阶段> shader writes its own Layer output, view instancing tier 1 does not allow it; the location layer <n> is not added`。

视图实例化与流输出同时出现、任一阶段（顶点、外壳、域、几何、像素）是 DXBC 着色器时各有一条拒绝行（原因分别写 "the view instancing specification does not define stream output per view" 与 "with a DXBC <阶段> shader ... the DXBC translation entry takes no view instancing option"），做法与理由见[图形 PSO 组装的设计](../../gfx-pipelines/graphics-pso/design.md)。

翻译库改走动态路径的程序（声明了 `SV_RenderTargetArrayIndex` 输出，又读 `SV_ViewID` 或作为最后一个光栅化前的阶段写层号）由图形翻译入口拒绝，管线状态回 `E_NOTIMPL`（每类第一次写）：

```text
d3d12_shader_dxil_translate: graphics shader rejected: kind=<种类>, hash=<哈希>, reason=<阶段> shader with view instancing (<multiview|drawn per view>): it declares an SV_RenderTargetArrayIndex output (multiview compatible=<0|1>) and <reads SV_ViewID|reads SV_ViewID or writes that output as the last pre-rasterization stage>; the translation library then reads <SV_ViewID|SV_ViewID or the layer offset> from the dynamic view instancing offset buffer (descriptor set 65535), which this driver does not bind
```

### 绘制一侧

| 触发 | 原文 |
|---|---|
| 有效掩码选不出视图 | `<入口>: command list <列表>: view instance mask 0x<掩码> selects no view of pipeline state <pso>, the draw is skipped`（详细档） |
| 附件层数不够 | `<入口>: command list <列表>: view mask 0x<m> needs <n> layer(s) but <render target slot|depth stencil view> <槽> has <层数>, the draw is skipped` |
| 存掩码 | `pfnSetViewInstanceMask: command list <列表>: view instance mask stored: 0x<掩码>`（详细档） |
| 逐视图展开：一个视图的层号不小于通道层数，画进 0 号层 | `<入口>: command list <列表>: view <i> of pipeline state <pso> has RenderTargetArrayIndex <n> but the render pass has <层数> layer(s), this view is drawn into layer 0 (out of range array indices go to 0)`（每个入口第一次） |
| 换着色器失败（两条路径共用） | `<入口>: command list <列表>: backend cmd_bind_gfx_shaders returned HRESULT 0x<hr> (pipeline state <pso>, variant <k>, vertex shader <p>, hull shader <p>, domain shader <p>, geometry shader <p>, fragment shader <p>), the draw is not recorded` |
| 逐视图展开：换到下一份 | `<入口>: command list <列表>: variant <k> of pipeline state <pso> bound for the next per-view draw`（详细档） |

### 按视图取视口号的降低

PanVK 编译器的降低 `pan_nir_lower_viewport_index` 在 `per_view` 为真时走按视图的一段；这一段分不出某条视口读属于哪个视图的位置写时，这条读不改，按 0 号视口的系统值降。原因行由 PanVK 一侧写进 mesa 日志，不进前端的日志钩子；同一种原因只写前 8 次与第 64 的倍数次。

| 触发 | 原文 |
|---|---|
| 视口号的写里有不分视图的写，或有形态不认识的写 | `pan: vertex shader <名字> writes the viewport index for <n> view(s) in an unsupported form (<a> store(s) not per view, <b> unknown); all primitives use viewport 0 (#<次数>)` |
| 一条视口读走不到一条按视图的位置写，或那个视图的视口号取不到读之前（含那条 deref 链的下标不是常量、链里有变量与数组元素以外的形态） | `pan: vertex shader <名字>: a viewport scale/offset load does not reach exactly one per-view position store with its viewport index available before the load; that load keeps viewport 0 (#<次数>)` |

出现第一行时整个程序不改，各视图的位置都按 0 号视口变换；出现第二行时只有报到的那些读不改。

### 查询

| 触发 | 原文 |
|---|---|
| 命令池取不出 N 个连续槽 | `<入口>: command list <列表>: command pool could not serve <n> consecutive query slot(s) of kind <种类> for heap <堆> type=<类型> index=<下标>: HRESULT 0x<码>, the query is not started` |
| 列表没有命令池 | `<入口>: command list <列表>: the list has no command pool, the query of heap <堆> type=<类型> index=<下标> cannot take <n> consecutive query slot(s), report E_FAIL (0x80004005)` |

## 能力位

| 项 | 本驱动的回答 | 位置 |
|---|---|---|
| `ViewInstancingTier`（1006，0033 版起） | 架构号 10、`RK_VK_GS` 不为 `"0"` 且报出的最高着色器模型不低于 6.1 时为 1，否则 0 | `d3d12_caps_options.c` 的 `caps_d3d12_options` |
| 摘要串 | 含该字段的版本追加 ` ViewInstancingTier=<0|1>`（在 `RenderPassTier` 之后） | 同上 |
| 建设备之后的核对 | 按设备图形能力的 `multiview`、`shader_output_viewport_index`、`multi_viewport` 三项核对，不符时写一行 | `d3d12_device.c` 的 `d3d12_device_check_view_instancing` |

层级为 1 时第一次回答写一行：

```text
pfnGetCaps: Type=1006 ViewInstancingTier=1: GPU id 0x<号> is arch 10, RK_VK_GS is not "0" and the reported shader model is at least 6.1, the runtime may hand view instancing pipelines and multi-view render passes to this driver
```

层级为 0 时按不满足的条件写一行，四种条件各一句：适配器私有信息里没有 GPU 号（`hw.valid=0`）、架构号不是 10、`RK_VK_GS=0`、报出的着色器模型低于 6.1。

建设备之后三项核对不符时：

```text
pfnCreateDevice: the device reports multiview=<0|1> shaderOutputViewportIndex=<0|1> multiViewport=<0|1>, the adapter answered ViewInstancingTier=<0|1> (<条件>)
```

这一行不改 1006 已经报告给运行时的回答，也不让建设备失败。

## 开关

视图实例化没有独立的开关，跟着两个已有的开关走：

| 名称 | 与视图实例化的关系 | 生效时机 |
|---|---|---|
| `RK_VK_GS` | 为 `"0"` 时 PanVK 关掉几何着色器与视口号、层号输出，`ViewInstancingTier` 随之报 0 | 每次回答 1006 与建设备后的核对时读一次 |
| `RK_D3D12_SM_MAX` | 诊断开关，把报出的最高着色器模型向下截断；截断到 6.1 以下时层级报 0 | `OpenAdapter12` 放行之后读一次 |

两个开关的说明见[能力回答的参考](../../loading/caps/reference.md)的"开关"。

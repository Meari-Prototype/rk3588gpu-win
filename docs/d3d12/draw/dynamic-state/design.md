# 动态状态的设计

本文件写动态状态（`D12-DRAW-DYN`）的设计：视口、裁剪框、混合系数、模板参考值、深度范围测试的两个界限与只读深度模板下的写入怎样交给 PanVK。12_x 的三个动态状态（正反面参考值、深度偏移、条带切断）同在这份状态与同一个刷新入口里，规则见[其它 12_x 选项的设计](../../cmd-12x/options-12x/design.md)。PanVK 一侧的六个入口见下面的"PanVK 一侧"一节；命令列表一侧的状态、缺省与刷新见"命令列表一侧：状态、缺省与刷新"一节；视口与裁剪框的有效上限按图形能力截到 16，超过上限时仅存前上限个并写一行原因。

## 背景

D3D12 的视口、裁剪框、混合系数、模板参考值是每次绘制都可以改的状态，深度模板的写入在只读 DSV 下还要被压住。这些量在 Vulkan 运行时是[设图形状态入口要求的十二项动态状态](../draws/design.md)的一部分：静态状态不写它们，绘制路径在绘制前把命令列表一侧记下的当前值另设进命令缓冲，另设的落点就是本模块的入口。复位取缺省（视口与裁剪框个数 0、混合系数 1、1、1、1、模板参考值 0）与刷新的脏位记账都在前端，PanVK 一侧照收换算好的值。

Y 翻转在视口换算里完成：D3D12 与 Vulkan 的归一化坐标 Y 方向相反，前端把每个视口换算成 y 取 `TopLeftY + Height`、高度取 `-Height` 的负高视口，着色器不翻 Y，PanVK 一侧照收。

## PanVK 一侧

PanVK 一侧收六个入口（实现 mesa 的 `src/panfrost/vulkan/panvk_d3d12_draw.c`，声明与调用规则在 `src/panfrost/vulkan/panvk_d3d12.h`（子头 `panvk_d3d12_api_draw.h`）的"绘制"一节）。六个入口都只往命令一节取出的正在录制的命令缓冲里写动态状态，经设备分发表走 Vulkan 运行时的公共入口：

- `panvk_d3d12_internal_cmd_set_viewports`：设视口，经 `CmdSetViewportWithCount`。收前端 Y 翻转换算好的负高视口。核对：个数非 0、数组非空、个数不超过运行时动态状态数组的容量（16）。取值不核：翻转后的 y 与 y + height 就是 D3D12 的 `TopLeftY + Height` 与 `TopLeftY`，D3D12 允许 `TopLeftY` 取到 `D3D12_VIEWPORT_BOUNDS_MIN`（-32768）[SDK: um/d3d12.h:1420-1422]，落在 PanVK 报告的 `viewportBoundsRange`（`{INT16_MIN, INT16_MAX}`）之内，满足 VUID-VkViewport-y-01775 至 01777 [参考: ext-src\vulkan-docs\chapters\vertexpostproc.adoc:2005-2016]。视口个数上限的规则在前端：D3D12 允许 16 个；内部设备未启用 `multiViewport` 时前端截到 1，启用时按设备回答的 `maxViewports` 截到 16。
- `panvk_d3d12_internal_cmd_set_scissors`：设裁剪框，经 `CmdSetScissorWithCount`。D3D12 的 `RECT` 换成非负的偏移与宽高、再钳到视口与渲染区域之内都在前端（"缺省与刷新"一节）。核对：个数非 0、数组非空、个数不超过运行时动态状态数组的容量（16）。
- `panvk_d3d12_internal_cmd_set_blend_constants`：设混合系数，经 `CmdSetBlendConstants`。核对数组指针非空。
- `panvk_d3d12_internal_cmd_set_stencil_reference`：设模板参考值，经 `CmdSetStencilReference`。接收正反两面各一个值：两面相等时录一条 `VK_STENCIL_FACE_FRONT_AND_BACK`（`OMSetStencilRef` 的路径，与只有一个参考值时逐条相同），不等时正面与背面各录一条（`OMSetFrontAndBackStencilRef` 的路径）。无值核对（参考值是任意 32 位）。
- `panvk_d3d12_internal_cmd_set_depth_stencil_write`：设深度写入与模板写掩码，经 `CmdSetDepthWriteEnable` 与正反两面同值的 `CmdSetStencilWriteMask`。取值由前端按管线状态的深度模板描述与只读 DSV 计算出：深度只读时深度写关、模板只读时写掩码为 0，否则取管线状态的值——"只读 DSV 下的写入"由本入口在绘制时关掉。无值核对（写入开关是布尔、写掩码是任意 32 位）。
- `panvk_d3d12_internal_cmd_set_depth_bounds`：设深度范围测试的两个界限，经 `vk_common_CmdSetDepthBounds`。两个浮点原值交，不钳位也不换 NaN；无值核对。绘制准备在 `MESA_VK_DYNAMIC_DS_DEPTH_BOUNDS_TEST_BOUNDS` 变脏时把两个值填进图形系统值末尾的 `depth_bounds` 一项，片元序言按它判当前深度。界限的来路与没有深度模板视图时交 ±FLT_MAX 的规则见[深度范围测试的设计](../../advanced/depth-bounds/design.md)。

### 参数核对

分工：取值的换算与合法化在前端（照 vkd3d-proton，换算结果天然合法），PanVK 一侧只核会造成主机内存越界的几条——空指针与个数为 0 是每个数组入口共同的核对，另加容量；有一条不合就写原因、返回 `VK_ERROR_INITIALIZATION_FAILED`、不写状态：

| 入口 | 核对 | 合法的取值 | 原因 |
|---|---|---|---|
| 设视口 | 个数 | 不超过 16（运行时动态状态数组的容量） | 超出会写越界，录制前拦下；上限的完整规则（按图形能力的 `multiViewport` 与 `maxViewports` 截到 16）在前端 |
| 设裁剪框 | 个数 | 不超过 16（运行时动态状态数组的容量） | 超出会写越界，录制前拦下；偏移非负与偏移加宽高不越界由前端保证 |

每个原因只写第一次、之后只计数，写法见[内部接口的设计](../../backend/internal-api/design.md)的"日志的分工"；日志行的原文见[内部接口的参考](../../backend/internal-api/reference.md)的"日志行"。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 写入压住按绘制另设（`set_depth_stencil_write`），不进静态状态 | 深度写入与模板写掩码是十二项动态状态的两项，静态值会盖住绘制路径按只读 DSV 计算出的值；压住只对带写入的绘制生效 | 把只读 DSV 的压住折进管线状态的深度模板描述（换管线状态对象才生效，同一状态对象配只读与可写 DSV 两种绑定分不开） | `[推断]` |
| 模板写掩码正反两面取同一个值，模板参考值正反两面各一份 | D3D12 的模板写掩码只有一份；12_x 起参考值有正反两面两套（`OMSetFrontAndBackStencilRef`），写掩码没有对应的入口 | 写掩码也拆成两面（D3D12 没有入口，拆分值无处来源）；参考值仍取一份（`OMSetFrontAndBackStencilRef` 的另一面丢失） | `[推断]` |
| 个数上限只守运行时数组容量，不守 `maxViewports` | 上限是 D3D12 语义的规则：D3D12 允许 16 个，内部设备的多视口能力决定实际收几个，由前端按图形能力一处计算；容量超出会写越界，PanVK 一侧必须拦 | PanVK 一侧按 `maxViewports` 拒绝（启用特性一改，两侧要同步改，规则分叉） | `[推断]` |
| 深度范围测试的界限没有 DSV 时交 ±FLT_MAX | 规范要求没有深度缓冲时一律通过；列表里存的原值不变，绑定 DSV 后重发 | 交列表里的原值（没有深度时比较结果不确定） | [深度范围测试的设计](../../advanced/depth-bounds/design.md) |

### 内部设备要启用的特性

绘制路径经 PanVK 一侧设的动态状态与绑定，按 Vulkan 的有效性要求对应四项特性。内部逻辑设备（[设备模式的设计](../../backend/device-mode/design.md)的"启用特性"）按"用到且物理设备报告支持才启用"处理这四项，结论如下：

| 特性 | 绘制路径用到的地方 | 规范的要求 | PanVK 的报告 | 结论 |
|---|---|---|---|---|
| `maintenance5` | 点图元（`D3D_PRIMITIVE_TOPOLOGY_POINTLIST`）配不写 `PointSize` 的顶点段：D3D12 的着色器没有点大小输出，PanVK 按编译结果的 `writes_point_size` 为假补 1.0；绑索引缓冲经 `CmdBindIndexBuffer2`（`panvk_d3d12_internal_cmd_bind_index_buffer`） | 拓扑为点、没有细分与几何段、`maintenance5` 未启用时，顶点段必须静态写 `PointSize`（VUID-vkCmdDraw-primitiveTopology-10748）[参考: ext-src\vulkan-docs\chapters\commonvalidity\draw_vertex_binding.adoc:92-102]；不写时按 1.0 画是 `maintenance5` 启用后的行为 [参考: ext-src\vulkan-docs\chapters\primsrast.adoc:2575-2578]；`vkCmdBindIndexBuffer2` 由 `maintenance5` 引入 [参考: ext-src\vulkan-docs\chapters\features.adoc:7201-7245] | 报告 `maintenance5` 与 `VK_KHR_maintenance5` | 启用。vkd3d-proton 同样要求并启用它 [参考: ext-src\vkd3d-proton\libs\vkd3d\device.c:2667-2672] |
| `extendedDynamicState` | 设图形状态的动态状态里有拓扑、带个数的视口与裁剪框、顶点步长、深度写入；绘制时经 `CmdSetPrimitiveTopology`、`CmdSetViewportWithCount`、`CmdSetScissorWithCount`、`CmdSetDepthWriteEnable` 与带步长的 `CmdBindVertexBuffers2` 设入 | 命令要求该特性已启用，或实例的 `apiVersion` 不低于 1.3（VUID-vkCmdSetPrimitiveTopology-None-08971 等）[参考: ext-src\vulkan-docs\chapters\commonvalidity\dynamic_state_feature_common.adoc:7-19]；动态状态清单同样要求该特性或两方版本都不低于 1.3（VUID-VkGraphicsPipelineCreateInfo-pDynamicStates-03378）[参考: ext-src\vulkan-docs\chapters\pipelines.adoc:3408-3432] | 报告 `extendedDynamicState` 与 `VK_EXT_extended_dynamic_state` | 启用。内部实例取 1.4、PanVK 在 v10 报 1.4，不启用也合规；启用之后这些用法不再依赖版本 |
| `extendedDynamicState2` | 条带切断与深度偏移开关：绘制时经 `CmdSetPrimitiveRestartEnable`、`CmdSetDepthBiasEnable` 设入 | 同上一行的写法（VUID-vkCmdSetPrimitiveRestartEnable-None-08970）[参考: ext-src\vulkan-docs\chapters\commonvalidity\dynamic_state2_feature_common.adoc:7-19]；动态状态清单见 VUID-VkGraphicsPipelineCreateInfo-pDynamicStates-04868 [参考: ext-src\vulkan-docs\chapters\pipelines.adoc:3465-3480] | 报告 `extendedDynamicState2` 与 `VK_EXT_extended_dynamic_state2` | 启用，理由同上一行。同一结构里的 `extendedDynamicState2LogicOp` 没有用到（逻辑运算由混合描述静态给出），不启用 |
| `smoothLines` | 没有用到：`LineRasterizationMode` 为 `ALPHA_ANTIALIASED` 时，光栅化描述的翻译（`d3d12_rasterizer_vk.c`）退回缺省线并记一条，不交 `RECTANGULAR_SMOOTH` | `RECTANGULAR_SMOOTH` 要求该特性已启用（VUID-VkPipelineRasterizationLineStateCreateInfo-lineRasterizationMode-02770）[参考: ext-src\vulkan-docs\chapters\primsrast.adoc:2686-2689] | 不报（`smoothLines = false`） | 不启用。退回缺省线与 vkd3d-proton 在不支持时的做法相同 [参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:3842-3847] |

PanVK 的报告取自 `panvk_vX_physical_device.c` 的扩展表与特性表。三项启用的特性各随自己扩展的特性结构挂进建设备的特性链：`maintenance5` 已并入 Vulkan 1.4，内部设备的特性链不挂 `VkPhysicalDeviceVulkan14Features`，因此仍随 `VK_KHR_maintenance5` 的结构交；两项扩展动态状态不在任何核心版本结构里。PanVK 与 Vulkan 运行时都不按这三项分支，启用不改变绘制的结果。

平滑线（`ALPHA_ANTIALIASED`）要真正画出，需要 PanVK 先报告 `smoothLines`。上游有现成写法可循：gallium panfrost 在线平滑时给片元段加 `nir_lower_poly_line_smooth`（16 个采样）、帧缓冲强制 16 采样并打开多重采样光栅化；radv 用同一个 NIR 降低。PanVK 一侧要按线光栅化方式编片元段变体，并在渲染通道一级改强制采样数，属于 PanVK 光栅化的功能扩展，不在启用特性表的范围内。

## 命令列表一侧：状态、缺省与刷新

命令列表表的四个动态状态入口把参数存进命令列表内嵌的绘制状态（与输入装配的三个入口同一份状态，实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c`，状态与声明在同目录 `d3d12_cmd_draw.h`）：`pfnRsSetViewports`（下标 25）、`pfnRsSetScissorRects`（26）、`pfnOmSetBlendFactor`（27）与 `pfnOmSetStencilRef`（28）。另三个 12_x 入口（`pfnOmSetFrontAndBackStencilRef` 70、`pfnRSSetDepthBias` 71、`pfnIASetIndexBufferStripCutValue` 72）写同一份状态的另几个字段，规则见[其它 12_x 选项的设计](../../cmd-12x/options-12x/design.md)。`pfnOMSetDepthBounds`（52）把两个界限写进这份状态并置界限脏位。这些入口只存状态，不写命令缓冲、不经后端表：PanVK 一侧的对应入口按动态状态在绘制前另设（见上文的"PanVK 一侧"），命令列表一侧在绘制前按脏位刷新（`d3d12_cmd_draw_flush_dynamic`，见下文）。入口的先导与输入装配、设渲染目标相同（[命令列表](../../commands/command-lists/README.md)的 `d3d12_cmd_list_bind_target`，按转换表核对录制态，不经两个公共解析——存状态不影响当前命令缓冲与开着的渲染通道）；状态按需堆分配、复位清内容不释放、销毁释放，与输入装配同一份（理由见[绘制与输入装配的设计](../draws/design.md)的"置脏与生命周期"）。

### 存什么与怎么换算

状态里动态状态的部分（字段与取值的逐项表见 [reference.md](reference.md)）：

- 视口与裁剪框在入口里换算成后端表交下的形状：视口按[绘制与输入装配的规则头](../draws/design.md)换算（Y 翻转按负高度、宽度不大于 0 写 1×0、深度范围钳到 [0, 1]），裁剪框的 `RECT` 照 vkd3d-proton 折成非负的偏移与宽高（负的左上角钳到 0 并缩短宽高，倒置折 0）[参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:12916-12923]。视口原样交给后端表；裁剪框在刷新时再钳一次（下一节）。设视口同时置视口与裁剪框两个脏位：交给后端的裁剪框钳在视口之内（vkd3d-proton 的 `RSSetViewports` 同样置裁剪框脏位）。
- 视口与裁剪框的有效上限由图形能力计算（纯函数 `d3d12_draw_viewport_limit`）：多视口未启用时为 1，启用时为设备回答的 `maxViewports` 与 16 中较小者。状态第一次用到上限时向后端取一次图形能力并缓存，取不到按 1 并写一次原因。个数大于上限写一行原因（入口、个数、上限、实际存数），仅存前上限个；多视口未启用时在第一次取上限时写一行含 `multiViewport` 的原因，与请求个数无关（请求 1 个时也写）。状态里的数组按 `D3D12_CMD_DRAW_MAX_VIEWPORTS`（16）定长，上限更大时截到 16，写入不越界。
- 个数为 0 是合法的未设：状态已分配时把个数记 0，没有分配时无事可做（vkd3d-proton 的 `RSSetViewports` 同样把个数照存）；绘制不因此跳过，刷新时按下一节设占位视口与空裁剪框。
- 数组指针为空但个数大于 0 写一行原因、忽略（已存的值不动）；混合系数的指针为空同此。
- 混合系数的四个浮点照存（D3D12 不钳位，PanVK 一侧经 `CmdSetBlendConstants` 原样收）；模板参考值照存（无值核对）：`pfnOmSetStencilRef` 把同一个值写进正反两面，正反两面不同时由 `pfnOmSetFrontAndBackStencilRef` 写两份。
- 深度范围测试的两个界限照存，不钳位、不换 NaN，`Min > Max` 也原样保留；缺省 0 与 1。运行时已经把 NaN 换成 0。

### 缺省与刷新

复位写缺省（绘制一侧对"未设过"的列表按同一份缺省对待）：视口与裁剪框个数 0、模板参考值 0、混合系数 1、1、1、1（SDK 头 `d3d12.h` 的 `D3D12_DEFAULT_BLEND_FACTOR_*`）、深度范围测试的界限 0 与 1，并把全部脏位置上。混合系数的缺省要交进命令缓冲：Vulkan 的动态状态没有"缺省 1"的语义，不交时从未设过混合系数的绘制不按 D3D12 的缺省混合 `[推断]`。

刷新入口 `d3d12_cmd_draw_flush_dynamic`（实现在 `d3d12_cmd_draw.c`）按脏位把动态状态经后端表"绘制"一节设进当前命令缓冲，绘制一侧在录制绘制之前调：

- 每类状态一次后端调用，次序固定：视口（`cmd_set_viewports`）、裁剪框（`cmd_set_scissors`）、混合系数（`cmd_set_blend_constants`）、模板参考值（`cmd_set_stencil_reference`，交正反两面）、深度偏移（`cmd_set_depth_bias`，列表没设过时取管线状态的三值）、深度范围测试的界限（`cmd_set_depth_bounds`，管线状态打开测试且界限脏时交，没有深度模板视图时交 ±FLT_MAX）；一类发送成功清该类的脏位。深度模板视图的绑定有无变化时也重发界限。
- 视口个数为 0 时照 vkd3d-proton 设一个 1×1 的占位视口（x、y 为 0，宽高 1，深度 0～1）与一个空裁剪框（偏移 0、宽高 0）[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:8455-8466]：Vulkan 绘制时视口个数不得为 0，D3D12 的 0 个视口表示不光栅化；空裁剪框使光栅化不产生片元，顶点一侧仍然执行。裁剪框个数为 0 时按视口个数交空矩形（同上，再钳到视口之内）。
- 裁剪框照 vkd3d-proton 刷新动态状态时的写法 [参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:8407-8452]：交视口个数个（Vulkan 要求绘制时视口数与裁剪框数相等），第 i 个取存下的第 i 个裁剪框（没有存的按空矩形），经 `d3d12_draw_scissor_clamp` 钳到第 i 个视口与渲染区域之内。视口按负高度取上下两边；渲染区域与开通道的同一规则（`d3d12_cmd_pass_render_area`：非空附件该 mip 尺寸的最小值，没有附件时取帧缓冲上限）。结果的偏移加宽高不超过渲染区域，满足 VUID-vkCmdSetScissorWithCount-offset-03400。与 vkd3d-proton 的一处不同：宽高取两个矩形的交，vkd3d-proton 取 `min(裁剪框宽高, 右下角 - 左上角)`，视口推后左上角时会把裁剪框的右边界推出原值。
- 渲染区域随渲染目标的绑定变化：状态记下最近一次交裁剪框时的渲染区域，本次绘制的渲染区域不同时，按裁剪框有脏处理。
- 状态还没有分配（从未存过参数）按全脏与缺省对待：混合系数交 1、1、1、1、模板参考值两面各交 0、深度偏移按管线状态的三值或全 0、深度范围测试的界限按缺省 0 与 1，视口与裁剪框没有可设的——与输入装配的"全脏"同一选择。
- 后端失败写一行原因、按后端失败处理（命令列表进入出错态并报一次）、保持该类的脏位并回假，调用方不再往下走；全部成功回真。
- 刷新里深度偏移与深度范围测试的界限看管线状态（前者取三值，后者决定发不发这项）；视口与裁剪框、混合系数、模板参考值的取值不随管线状态变；附件只经渲染区域影响裁剪框；只读 DSV 下深度与模板写入的压住是后端表另两项的事（`cmd_set_depth_stencil_write`，绘制路径按管线状态与 DSV 只读标志计算，见"PanVK 一侧"），不在本刷新之内。

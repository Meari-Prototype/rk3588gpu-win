# 其它 12_x 选项的设计

本文件写三个动态状态的做法与理由：正反面分开的模板参考值、动态深度偏移、动态条带切断；以及它们与十二项动态状态、换管线状态时的恢复的关系。三个入口在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c`，刷新在 `d3d12_cmd_draw_flush_dynamic`，口径规则在 `d3d12_rasterizer_vk.c` 与 `d3d12_draw_rules.h`。

表项、结构、命令包布局与全部日志行见 [reference.md](reference.md)；Vulkan 与 D3D12 的外部规则见 [platform.md](platform.md)；命令列表一侧的刷新次序见[绘制与输入装配的设计](../../draw/draws/design.md)。

## 版本即能力

三个入口的能力由 DDI 版本决定，没有独立的能力位：

> Support for independent front-face and back-face reference and masks will be implied by, and must be supported on, drivers that report their DDI version to be `e_DDI_12_8_0095` or greater.

[参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:366]

> Support for dynamic depth bias and index buffer strip cut is implied by, and must be supported on, drivers that report their DDI version to be 0099 or greater.

[参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:598]

本驱动报 0110，三个入口因此都必须可用。应用侧的三项能力由运行时按协商到的 DDI 版本回答，驱动不另行回答：`D3D12_FEATURE_D3D12_OPTIONS14` 的 `IndependentFrontAndBackStencilRefMaskSupported`（版本 0095 起）、`OPTIONS15` 的 `DynamicIndexBufferStripCutSupported` 与 `OPTIONS16` 的 `DynamicDepthBiasSupported`（版本 0099 起）。这三项在探针的能力行里对应 `stencil_ref_mask`、`dynamic_strip_cut` 与 `dynamic_depth_bias`。因此驱动没有可以少报的一项能力位：代价是三个入口一旦接上就必须逐条正确，没有退回旧行为的开关。

## 正反面参考值

两个入口各带模板参考值：`OMSetStencilRef` 一个，`OMSetFrontAndBackStencilRef` 正面与背面各一个：

- 命令列表存两个值 `stencil_ref_front` 与 `stencil_ref_back`。`pfnOmSetStencilRef` 把同一个值写进两值，`pfnOmSetFrontAndBackStencilRef` 写两面的值。两值都不做取值核对（8 位掩码，D3D12 不钳位）。
- 刷新时经后端项 `cmd_set_stencil_reference` 交两个值。PanVK 一侧两值相等时录一条 `CmdSetStencilReference(VK_STENCIL_FACE_FRONT_AND_BACK, v)`，不等时正面录一条、背面录一条。
- 两值相同的情形因此不增加命令；不同的情形多一条命令。代价：两面不同时的模板通路多一次状态设置。

管线状态一侧的模板描述（正反面的读掩码、写掩码与比较）随管线状态交下来，见[深度模板状态](../../gfx-pipelines/depth-stencil/design.md)。

## 动态深度偏移

深度偏移的三个值（常数项、钳位、斜率项）一律作为动态状态，每次换管线状态后设一次：

- 命令列表存三个浮点与 `depth_bias_set`。`pfnRSSetDepthBias` 三个浮点原值照存（NaN 照交，与 vkd3d-proton 相同），`depth_bias_set` 立起，置深度偏移脏位。
- 刷新时取值：`depth_bias_set` 为真取列表的三值，否则取管线状态光栅化描述的三值。
- 开关由常数项或斜率项是否非 0 定，钳位单独非 0 不开。这一条与光栅化状态一侧的规则相同（`d3d12_rasterizer_vk.c`）。
- `pfnSetPipelineState` 清掉 `depth_bias_set` 并置脏，使下一次绘制按新管线状态的三值设一次。

管线状态自带的 `DYNAMIC_DEPTH_BIAS` 标志只影响管线状态的描述，不改变取值规则：

> For drivers, these flags are only _hints_ about whether or not state is allowed to be changed; it does not alter the behavior of calls to `pfnSetPipelineState`. When setting the pipeline state, the depth bias state and IB strip cut must still be set according to their descriptions in the pipeline state object, regardless of the presence of their corresponding dynamic flags.

[参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:536]

因此本驱动不按标志区分，一律动态；带标志与不带标志的管线状态采用同一条刷新路径。另一种做法是只在管线状态带 `DYNAMIC_DEPTH_BIAS` 时动态，设状态入口的"恰好十二项"核对要改成按管线状态变化，没有收益。

## 动态条带切断

条带切断同一规则：

- 命令列表存值 `strip_cut_value` 与 `strip_cut_set`。`pfnIASetIndexBufferStripCutValue` 的值照存（0 禁用、1 是 `0xFFFF`、2 是 `0xFFFFFFFF`；表外的取值照存并写一次原因），`strip_cut_set` 立起，置拓扑脏位。
- 刷新时有效值：`strip_cut_set` 为真取列表的值，否则取管线状态的 `IBStripCutValue`。之后照现有的相符判定：拓扑是线带或三角形带、值与索引格式相符（1 配 16 位、2 配 32 位）时打开图元重启，其余关闭。
- 表外的取值按"不重启、不符"处理：只在带索引绘制时写一次原因，写明值的来处（列表设过还是管线状态的）。
- `pfnSetPipelineState` 清掉 `strip_cut_set` 并置脏。

索引缓冲脏时也重算有效值：同一份管线状态先做非索引绘制、随后绑 16 位索引做带索引绘制是合法用法，只按拓扑脏刷新时重启开关会停在关。

## 换管线状态时的恢复

规范写明设状态入口的两个动态值不改变管线状态对象的描述：

> Calling these functions _does not_ change the pipeline state object's description. For example, if an application sets the pipeline state with depth bias state _**A**_, calls `RSSetDepthBias` with depth bias state _**B**_, and then sets the same pipeline state again, the depth bias state must then be _**A**_.

[参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:555]

落实：`pfnSetPipelineState` 在录制态、非 Bundle 时调 `d3d12_cmd_draw_pipeline_changed`，把 `depth_bias_set` 与 `strip_cut_set` 清为假。此后绘制一侧取管线状态的值，直到列表再调两个入口之一。因此"设 A、设 B 的值、再设 A"回到 A 的值，与规范一致。

Bundle 上这两个入口录成命令包，重放时落到调用方列表：

> `RSSetDepthBias` and `IASetIndexBufferStripCutValue` are both valid calls inside a bundle, and the respective state changes must be preserved upon exiting bundle execution.

[参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:556]

因此 Bundle 里设的值在 Bundle 执行之后留在调用方，调用方随后的绘制按 Bundle 的值；调用方再设一次管线状态则回到管线状态的值。

Bundle 不继承调用方的管线状态，图元拓扑在开始执行时置为未定义（规则与开发板实测见 [Bundle 的设计](../../draw/bundles/design.md) 的"继承规则"）。因此要在 Bundle 里用这两个入口，管线状态在 Bundle 里自己设，两个入口调在设管线状态之后。Bundle 之后的调用方要绘制，不再设管线状态；拓扑由 Bundle 里设过的带出，或由调用方重设。探针的 `opt_bundle` 就按这条判：Bundle 里设管线状态、拓扑、顶点缓冲与 `RSSetDepthBias(-1000, 0, 0)` 并画一次，调用方执行之后换一张目标、重清深度，不再设任何状态再画一次，两张目标都要整张画出。

## 十二项动态状态

设图形状态入口要求 `VkGraphicsPipelineCreateInfo` 的动态状态表恰好列出十二项，其中三项是本模块与 12_x 相关的：

| 序号 | Vulkan 动态状态 | 由谁每帧另设 |
|---|---|---|
| 1～10 | 视口与裁剪框（按个数）、混合系数、模板参考值、拓扑、图元重启、顶点步长、深度写入、模板写掩码、补丁控制点数 | 绘制与输入装配、动态状态 |
| 11 | `VK_DYNAMIC_STATE_DEPTH_BIAS` | 本模块的深度偏移（每次换管线状态后按管线状态的值设一次） |
| 12 | `VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE` | 同上，开关由常数项或斜率项是否非 0 算定 |

清单在 `panvk_d3d12.h`（子头 `panvk_d3d12_api_draw.h`）的 `PANVK_D3D12_GFX_DYNAMIC_STATES` 只写一次：前端按它拼动态状态表，设状态入口按它逐项核对，两侧不各写一份。

加这两项的理由：深度偏移若进静态状态，换管线状态后的"按管线状态设一次"与列表设过的值会互相盖住——静态值在设状态时写进命令缓冲，列表设过的值在之后的刷新里被覆盖，应用看到的深度偏移随刷新时机变化。深度偏移进动态状态之后，两个来源的次序由前端的取值规则定死：换管线状态取管线状态的值，列表设过取列表的值。

这套做法有代价：每次换管线状态后多一次 `cmd_set_depth_bias`（两次命令缓冲写入：`CmdSetDepthBiasEnable` 与 `CmdSetDepthBias`），即使新旧管线状态的深度偏移相同。所有绘制都经过这次调用，验收要求"没有用到新功能的绘制，交给后端的调用序列与旧管线状态相同"因此有一条明确的例外：唯一的增加是换管线状态后的这一次深度偏移设置。

## `pfnOmSetAlphaBlendFactor` 不实施

命令列表表的下标 69 是 `pfnOmSetAlphaBlendFactor`（`PFND3D12DDI_OM_SETALPHABLENDFACTOR_0092`）。规格写明它已经作废：

> *__Note:__ a previous version of this spec referred to `pfnOmSetAlphaBlendFactor` to assign the alpha blend factor. This function is no longer valid, but its entry has been retained and is marked as unused in D3D.*

[参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:332]

头文件在 0092 与 0095 版的命令列表表里也把它注为 `// unused` [SDK: um/d3d12umddi.h:11242]。混合的 alpha 系数改由 `OMSetBlendFactor` 的第四个分量提供（`D3D12DDI_BLEND_ALPHA_FACTOR` 与 `_INV_ALPHA_FACTOR` 两项混合方式取它），本驱动的混合模块按这一路实现。

因此这一项保持通用的桩：运行时不调用它，走到桩只写桩行并返回。它不在 Bundle 的允许清单里。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 深度偏移与开关、条带切断一律进动态状态，不按管线状态的 DYNAMIC 标志区分 | 标志只是提示，设状态入口仍要按管线状态的描述设值；本驱动不建 `VkPipeline`，没有打乱管线缓存的顾虑 | 只在带标志时动态（设状态入口的十二项核对要按管线状态变化） | [参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:536] |
| 换管线状态时清掉"设过"并置脏 | 规范要求"设 A、设 B、再设 A"回到 A 的值；清掉"设过"后按管线状态的值设一次即可 | 记住上一份管线状态的三个值、相同就不设（多存一份状态，且与列表设过的值难以区分） | [参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:555] |
| 深度偏移的开关只看常数项与斜率项 | 与光栅化状态一侧同一条规则；钳位单独非 0 时 Vulkan 的 `depthBiasEnable` 也开了没有作用 | 三项任一非 0 就开（钳位单独非 0 时的行为与静态路径不一致） | 本仓库光栅化状态的规则 |
| 正反两面参考值两值相同时录一条 `FRONT_AND_BACK` | 常见的 `OMSetStencilRef` 路径因此不增加命令；两面不同时才多一条 | 恒录两条（每次设置模板参考值都多一条命令） | [参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:366] |
| 三个入口都允许录进 Bundle | 规范写明两个动态入口在 Bundle 上有效、状态带出到调用方；`OMSetFrontAndBackStencilRef` 照 `OMSetStencilRef` 处理 | 只在直接列表上允许（与规范不符，Bundle 里设的状态丢失） | [参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:556] |
| `pfnOmSetAlphaBlendFactor` 保持桩 | 规格与头文件都写明它已作废；alpha 系数由 `OMSetBlendFactor` 提供 | 实现成设置混合常数（运行时不调用，白写一条路径） | [参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:332] |

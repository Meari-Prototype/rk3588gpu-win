# 其它 12_x 选项的平台规则

本文件写三个动态状态只属于系统与硬件的外部规则：D3D12 的版本带来的能力、深度偏移开关的语义、Vulkan 对深度偏移钳位的约束、正反面模板参考值在 Vulkan 的表达、条带切断与索引格式的对应。本驱动自己的判定见 [design.md](design.md)。

原文取自本机的规格、Vulkan 文档与 DDI 头文件：

- D3D12 规格：`ext-src\DirectX-Specs\d3d\VulkanOn12.md`，引用写作 `[参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:<行号>]`。
- Vulkan 文档：`ext-src\vulkan-docs\chapters\`，引用写作 `[参考: ext-src/vulkan-docs/chapters/<文件>:<行号>]`。
- DDI 头文件：WDK 的 `um\d3d12umddi.h`，引用写作 `[SDK: um/d3d12umddi.h:<行号>]`。

## 版本带来的能力

三项能力都由 DDI 版本带来，没有单独的"支持"查询：

| 能力 | 起始版本 | 规格原文 |
|---|---|---|
| 正反面分开的参考值与掩码 | 0095 | `e_DDI_12_8_0095` |
| 动态条带切断 | 0099 | 0099 |
| 动态深度偏移 | 0099 | 0099 |

规格的三句原文见 [design.md](design.md) 的"版本即能力"。运行时的做法：协商到的 DDI 版本不低于上表的起始版本时，应用侧的三项能力回答为真，对应入口必须实现。0095 版同时把深度模板描述拆成正面与背面两组掩码（`D3D12DDI_DEPTH_STENCIL_DESC_0095`），0099 版把光栅化描述的 `DepthBias` 从 `INT` 改为 `FLOAT`（计算方法不变，此前也是先转成 `FLOAT`）[参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:558-560]。

## 深度偏移的开关

D3D12 的静态深度偏移没有"开关"字段：三个值都非零或部分为零时，是否施加深度偏移由实现的判定决定。本驱动的规则与光栅化状态一侧相同：常数项或斜率项非 0 时打开，钳位单独非 0 时不打开。

Vulkan 把开关与三个值分成两个状态：`VkPipelineRasterizationStateCreateInfo` 的 `depthBiasEnable` 与 `vkCmdSetDepthBias` 的三个值。动态路径上两者各有一条命令（`vkCmdSetDepthBiasEnable` 与 `vkCmdSetDepthBias`），次序是开关在前、三个值在后。

钳位非 0 时要求启用 `depthBiasClamp` 特性：

> If the pname:depthBiasClamp feature is not enabled, pname:depthBiasClamp must: be `0.0`

[参考: ext-src/vulkan-docs/chapters/primsrast.adoc:3949]

本驱动的内部逻辑设备启用了 `depthBiasClamp`（PanVK 报真），钳位照原值设；未启用时 PanVK 一侧把钳位按 0 设并写一次原因，其余两项照设——整次拒绝会丢掉管线状态的深度偏移，而钳位只有 0 与管线状态的值两种来源。

## 正反面模板参考值

D3D12 的 `OMSetStencilRef` 只有一个值，`OMSetFrontAndBackStencilRef` 给两面各一个。Vulkan 的 `vkCmdSetStencilReference` 用 `VkStencilFaceFlags` 指定哪一面：

| 输入 | 录下的命令 |
|---|---|
| 两面相等 | 一条 `VK_STENCIL_FACE_FRONT_AND_BACK` |
| 两面不等 | 一条 `VK_STENCIL_FACE_FRONT_BIT` 加一条 `VK_STENCIL_FACE_BACK_BIT` |

模板参考值是 8 位掩码，两端都不做取值核对（D3D12 不钳位，Vulkan 取低 8 位）。

## 条带切断与索引格式

D3D12 的 `IBStripCutValue` 有三个取值：0 禁用、1 是 `0xFFFF`、2 是 `0xFFFFFFFF`。图元重启只在带索引的线带与三角形带上有效，且值与索引位宽要相符：

| 取值 | 索引位宽 | 图元重启 |
|---|---|---|
| 1（`0xFFFF`） | 16 位 | 打开 |
| 2（`0xFFFFFFFF`） | 32 位 | 打开 |
| 1 | 32 位 | 不符，关闭 |
| 2 | 16 位 | 不符，关闭 |
| 0 或表外取值 | 任意 | 关闭 |

Vulkan 的 `vkCmdSetPrimitiveRestartEnable` 是单独的开关，重启值由索引格式定（`VK_INDEX_TYPE_UINT16` 的重启值是 `0xFFFF`、`UINT32` 是 `0xFFFFFFFF`）。因此 D3D12 的值不落在上表的相符行时，本驱动关闭重启并写一次原因。

## 三个入口的 DDI 位置

| 入口 | 首次出现 | 命令列表表的位置 |
|---|---|---|
| `pfnOmSetAlphaBlendFactor` | 0092 | 69；头文件在 0092 与 0095 版注为 `// unused` |
| `pfnOmSetFrontAndBackStencilRef` | 0095 | 70 |
| `pfnRSSetDepthBias` | 0099 | 71 |
| `pfnIASetIndexBufferStripCutValue` | 0099 | 72 |

本驱动在 0108 版的命令列表表里填 70、71、72 三个实现，69 保持桩。版本与原型的出处见 [reference.md](reference.md)。

---
id: D12-PSO-RAST
title: 光栅化
paths:
  - mesa:src/panfrost/d3d12/d3d12_rasterizer_vk.h
  - mesa:src/panfrost/d3d12/d3d12_rasterizer_vk.c
  - mesa:src/panfrost/d3d12/tests/d3d12_rasterizer_vk_test.c
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
  - mesa:src/panfrost/d3d12/d3d12_state_objects.h
---
# 光栅化

填充与剔除、深度偏移与裁剪、线光栅化方式、强制采样数。

本模块把光栅化状态对象里存的描述副本翻成 Vulkan 的光栅化状态。输入是 `D3D12DDI_RASTERIZER_DESC_0102` 的副本（[状态对象](../state-objects/README.md)的查询函数交出）与深度附件的 DSV 格式，输出是逐字段对应 `VkPipelineRasterizationStateCreateInfo`、`VkPipelineRasterizationDepthClipStateCreateInfoEXT`、`VkPipelineRasterizationLineStateCreateInfoEXT` 与 `VkDepthBiasRepresentationInfoEXT` 的普通结构，不是 Vulkan 管线对象。翻译入口是纯函数：不写日志、不分配内存、不依赖设备。

规则覆盖填充模式、剔除模式、正面朝向、深度偏移三项与按深度格式换算的单位、深度裁剪与钳制、线光栅化的四种方式、强制采样数、保守光栅化与剪刀开关。翻不了的组合与缺能力的项写出原因（对象、字段与原值），由图形管线状态的建立入口转成对运行时的拒绝。

## 职责

- 负责：`d3d12_rasterizer_vk_translate` 把一份 `D3D12DDI_RASTERIZER_DESC_0102` 与 DSV 格式翻成 Vulkan 的光栅化状态：`polygonMode`、`cullMode`、`frontFace`、`depthClampEnable`、`depthClipEnable`、`rasterizerDiscardEnable`、`depthBiasEnable` 与深度偏移三项、`lineWidth`、线光栅化方式、`depthBiasRepresentation` 与 `depthBiasExact`。成功返回空指针，失败返回原因串。
- 负责：深度偏移的单位换算。D3D12 的 `DepthBias` 以深度格式的最小可表示值为单位，按 `D16_UNORM`、`D24_UNORM_S8_UINT`、`D32_FLOAT` 与没有深度附件四种情形给出单位与 Vulkan 的偏移表示。
- 负责：深度裁剪。`DepthClipEnable` 为假时翻成 Vulkan 的深度钳制（`depthClampEnable` 为真、`depthClipEnable` 为假）。
- 负责：线光栅化四种方式的映射与线宽：`ALIASED`、`QUADRILATERAL_NARROW`、`QUADRILATERAL_WIDE` 映射到 Vulkan 的缺省或矩形线，`ALPHA_ANTIALIASED` 要的平滑线本驱动不报，按 vkd3d-proton 退回缺省线并记 `note`。
- 负责：保守光栅化的拒绝。本驱动不报 `VK_EXT_conservative_rasterization`，取 `ON` 时写原因并置 `unsupported`。
- 负责：强制采样数的五个取值原样交出，其余取值按 vkd3d-proton 忽略（按 0 交出）并记 `note`。取值的效果由图形管线状态的计划与 PanVK 的帧缓冲描述符实现，见[功能等级 11_1](../../loading/feature-level-11-1/design.md)的"强制采样数"。
- 负责：填充、剔除与线光栅化三项的表外取值按 vkd3d-proton 退回实心、不剔除与缺省线并记 `note`，不拒绝。
- 不负责：图形管线状态的其余状态、渲染目标格式、采样描述、拓扑类型与管线对象。归[图形 PSO 组装](../graphics-pso/README.md)（`D12-PSO-GPSO`）。
- 不负责：强制采样数与采样描述、深度模板写入的组合判定。本模块只交出原值，组合规则由图形管线状态的计划判定（`d3d12_fsc_rules.h`），生效由 PanVK 的帧缓冲描述符、采样位置表与绘制描述符实现。
- 不负责：剪刀框的取值与绘制段的动态状态。本模块只交出 `scissor_enable`，Vulkan 的剪刀测试总是开着。
- 不负责：描述副本的建立、校验与销毁。归[状态对象](../state-objects/README.md)（`D12-PSO-STOBJ`）。
- 不负责：混合与深度模板状态。归[混合](../blend/README.md)（`D12-PSO-BLEND`）与[深度模板](../depth-stencil/README.md)（`D12-PSO-DS`）。
- 不负责：PanVK 管线对象的建立。本模块只交出描述用的普通结构，建 Vulkan 管线归图形管线状态。

步骤与理由见 [design.md](design.md)。字段对照、映射表与原因串见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_rasterizer_vk.h` | 输出的两个结构、Vulkan 枚举与位标志的镜像常量、翻译入口的声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_rasterizer_vk.c` | 校验、逐项映射、深度偏移的单位换算、线光栅化与拒绝原因 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_rasterizer_vk_test.c` | 单测 |
| mesa 的 `src/panfrost/d3d12/meson.build`、`src/panfrost/d3d12/tests/meson.build` | 源文件登记（父级）与单测登记（`tests/meson.build`） |
| mesa 的 `src/panfrost/d3d12/d3d12_state_objects.h` | 光栅化状态对象与描述查询函数的声明（只读） |

## 本目录的文件

- [design.md](design.md)：为什么做成纯函数、输出结构、填充与剔除的映射、深度偏移的单位换算、深度裁剪与钳制、线光栅化、强制采样数、保守光栅化的拒绝、`unsupported` 的约定、设计选择。
- [reference.md](reference.md)：输入结构、输出结构的逐字段对照、翻译入口的返回值、五张映射表、拒绝规则与原因串。
- [testing.md](testing.md)：单测的用例与期望映射表、构建与运行方法、改动的编译单元、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）
被依赖：[缓存与管线库](../../cache/README.md)（`D12-CACH`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 光栅化描述 | `D3D12DDI_RASTERIZER_DESC_0102`：填充、剔除、正面、三个深度偏移项、深度裁剪、剪刀、线光栅化方式、强制采样数、保守光栅化与库引用 |
| 深度偏移 | 加到片元深度上的偏移值，由 `DepthBias`、`SlopeScaledDepthBias` 与 `DepthBiasClamp` 三项计算 |
| 最小可表示深度差 | D3D12 的 `DepthBias` 的单位，记作 r：深度格式的最小正可表示值，`D16_UNORM` 是 1/65535，`D24_UNORM_S8_UINT` 是 1/16777215，浮点格式随图元深度变化 |
| 深度钳制 | `depthClampEnable`：片元深度超范围时钳到视口的深度范围，不裁剪 |
| 深度裁剪 | `depthClipEnable`：片元深度超出范围时丢弃。D3D12 的 `DepthClipEnable` 为假时两者一开一关 |
| 线光栅化方式 | D3D12 的四种：`ALIASED`、`ALPHA_ANTIALIASED`、`QUADRILATERAL_WIDE`、`QUADRILATERAL_NARROW` |
| 强制采样数 | `ForcedSampleCount`：光栅化按这个采样数进行，与渲染目标的采样数无关 |
| 保守光栅化 | 部分覆盖的像素也当作覆盖处理；D3D12 的 `ConservativeRasterizationMode` 开关 |
| `unsupported` | 本次拒绝的原因类别：本驱动缺少能力时为真，组合不合法时为假 |

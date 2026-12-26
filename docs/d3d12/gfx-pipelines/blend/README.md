---
id: D12-PSO-BLEND
title: 混合与逻辑运算
paths:
  - mesa:src/panfrost/d3d12/d3d12_blend_vk.h
  - mesa:src/panfrost/d3d12/d3d12_blend_vk.c
  - mesa:src/panfrost/d3d12/tests/d3d12_blend_vk_test.c
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
  - mesa:src/panfrost/d3d12/d3d12_state_objects.h
---
# 混合与逻辑运算

独立混合、双源、逻辑运算、alpha 转覆盖与写掩码。

本模块把混合状态对象里存的描述副本翻成 Vulkan 的颜色混合状态。输入是 `D3D12DDI_BLEND_DESC_0010` 的副本（[状态对象](../state-objects/README.md)的查询函数交出），输出是逐字段对应 `VkPipelineColorBlendStateCreateInfo` 与 `VkPipelineColorBlendAttachmentState` 的普通结构，不是 Vulkan 管线对象。翻译入口是纯函数：不写日志、不分配内存、不依赖设备。

规则覆盖八个渲染目标的独立与共用混合、19 个混合因子、5 个混合运算、16 个逻辑运算、双源混合的识别与限制、alpha 转覆盖与写掩码。翻不了的组合写出原因（对象、字段与原值），由图形管线状态的建立入口转成对运行时的拒绝。

## 职责

- 负责：`d3d12_blend_vk_translate` 把一份 `D3D12DDI_BLEND_DESC_0010` 翻成 Vulkan 的颜色混合状态：`logicOpEnable`、`logicOp`、附件个数、八个附件的 `blendEnable`、四个因子、两个运算与写掩码、`AlphaToCoverageEnable` 与 `IndependentBlendEnable` 两个布尔。成功返回空指针，失败返回原因串。
- 负责：`IndependentBlendEnable` 为假时八个附件都用 `RenderTarget[0]` 的翻译结果，`RenderTarget[1..7]` 的取值不读。
- 负责：双源混合的识别（`dual_source`）与限制：开着混合的渲染目标中只有 `RenderTarget[0]` 可以用 SRC1 系列因子，识别为双源时其余被使用的附件不得开混合。
- 负责：逻辑运算与混合互斥的拒绝，以及 `IndependentBlendEnable` 为真时开逻辑运算的拒绝。
- 负责：颜色运算与 alpha 运算各自映射，两路互不约束：一路用 MIN 或 MAX、另一路用别的运算的组合按原样交出。
- 负责：动态混合因子（`BLEND_FACTOR`、`ALPHA_FACTOR` 及其取反）映射到 Vulkan 的 CONSTANT 因子，并用 `uses_blend_factor` 记下需要动态状态。
- 不负责：图形管线状态的其余状态、渲染目标格式、采样描述与管线对象。归[图形 PSO 组装](../graphics-pso/README.md)（`D12-PSO-GPSO`）。
- 不负责：描述副本的建立、校验与销毁。归[状态对象](../state-objects/README.md)（`D12-PSO-STOBJ`）。
- 不负责：深度模板与光栅化状态。归[深度模板](../depth-stencil/README.md)（`D12-PSO-DS`）与[光栅化](../rasterizer/README.md)（`D12-PSO-RAST`）。
- 不负责：PanVK 管线对象的建立。本模块只交出描述用的普通结构，建 Vulkan 管线归图形管线状态。

步骤与理由见 [design.md](design.md)。字段对照、映射表与原因串见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_blend_vk.h` | 输出的两个结构、Vulkan 枚举与位标志的镜像常量、翻译入口的声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_blend_vk.c` | 校验、因子与运算的逐项映射、逻辑运算、双源识别、原因串 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_blend_vk_test.c` | 单测 |
| mesa 的 `src/panfrost/d3d12/meson.build`、`src/panfrost/d3d12/tests/meson.build` | 源文件登记（父级）与单测登记（`tests/meson.build`） |
| mesa 的 `src/panfrost/d3d12/d3d12_state_objects.h` | 混合状态对象与描述查询函数的声明（只读） |

## 本目录的文件

- [design.md](design.md)：为什么做成纯函数、独立与共用混合、因子与运算的映射、逻辑运算的互斥、双源的限制、颜色与 alpha 运算互不约束、alpha 转覆盖、写掩码为 0、动态混合因子、拒绝与 `unsupported` 的约定、设计选择。
- [reference.md](reference.md)：输入结构、输出结构的逐字段对照、翻译入口的返回值、三张映射表、拒绝规则与原因串。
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
| 混合描述 | `D3D12DDI_BLEND_DESC_0010`：`AlphaToCoverageEnable`、`IndependentBlendEnable` 与八个渲染目标的混合项 |
| 附件 | Vulkan 的一个颜色附件状态（`VkPipelineColorBlendAttachmentState`），对应 D3D12 的一个渲染目标槽 |
| 独立混合 | `IndependentBlendEnable` 为真，八个渲染目标各用自己那一项的因子与运算 |
| 共用混合 | `IndependentBlendEnable` 为假，八个渲染目标都用 `RenderTarget[0]` 的一项 |
| 双源混合 | 混合因子取自像素着色器的第二个输出 `o1`，即 SRC1 系列的四个因子 |
| 动态混合因子 | `BLEND_FACTOR` 与 `ALPHA_FACTOR` 及其取反，取值来自命令上的 blend constants |
| `unsupported` | 本次拒绝的原因类别：本驱动缺少能力时为真，组合不合法时为假 |

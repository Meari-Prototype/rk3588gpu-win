---
id: D12-PSO-DS
title: 深度模板
paths:
  - mesa:src/panfrost/d3d12/d3d12_depth_stencil_vk.h
  - mesa:src/panfrost/d3d12/d3d12_depth_stencil_vk.c
  - mesa:src/panfrost/d3d12/tests/d3d12_depth_stencil_vk_test.c
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
  - mesa:src/panfrost/d3d12/d3d12_state_objects.h
---
# 深度模板

深度比较与写入，正反面模板与读写掩码。

本模块把深度模板状态对象里存的描述副本翻成 Vulkan 的深度模板状态。输入是 `D3D12DDI_DEPTH_STENCIL_DESC_0095` 的副本（[状态对象](../state-objects/README.md)的查询函数交出），输出是逐字段对应 `VkPipelineDepthStencilStateCreateInfo` 的普通结构，不是 Vulkan 管线对象。翻译入口是纯函数：不写日志、不分配内存、不依赖设备。

规则覆盖深度测试与写掩码、八种深度比较、深度范围测试、模板测试的正反面四项运算与比较、读写掩码、按面关闭模板与动态参考值。翻不了的组合写出原因（对象、字段与原值），由图形管线状态的建立入口转成对运行时的拒绝。

## 职责

- 负责：`d3d12_depth_stencil_vk_translate` 把一份 `D3D12DDI_DEPTH_STENCIL_DESC_0095` 翻成 Vulkan 的深度模板状态：`depthTestEnable`、`depthWriteEnable`、`depthCompareOp`、`depthBoundsTestEnable`、两个深度界限、`stencilTestEnable`、正反面各三个运算与一项比较、两个掩码与参考值。成功返回空指针，失败返回原因串。
- 负责：`DepthEnable` 为假时深度测试与写入都关闭，比较输出 `NEVER`；为真时写掩码由 `DepthWriteMask` 决定。
- 负责：关着的功能的字段被忽略，不作为拒绝的理由：`DepthEnable=FALSE` 时 `DepthWriteMask` 取 `ZERO` 或 `ALL` 都接受，深度写入都关闭。取值越出枚举时照旧写原因拒绝。
- 负责：八种比较函数与八种模板运算的逐项映射，深度比较与模板比较共用一张表。
- 负责：正反面的读写掩码分别映射到 `compareMask` 与 `writeMask`；参考值输出 0，并用 `stencil_reference_dynamic` 记下它与 `OMSetStencilRef` 的关系。
- 负责：`FrontEnable` 或 `BackEnable` 为假的那一面用 KEEP 运算与 ALWAYS 比较表达"该面不写模板"，掩码仍然保留。
- 负责：`DepthBoundsTestEnable` 非 0 时启用深度范围测试；物理设备不报 `depthBounds`，由片元着色器序言读已存深度判定（见[深度范围测试](../../advanced/depth-bounds/README.md)）。
- 不负责：描述副本的建立、校验与销毁。归[状态对象](../state-objects/README.md)（`D12-PSO-STOBJ`）。
- 不负责：图形管线状态的其余状态、渲染目标与深度格式、采样描述与管线对象。归[图形 PSO 组装](../graphics-pso/README.md)（`D12-PSO-GPSO`）。
- 不负责：混合与光栅化状态。归[混合与逻辑运算](../blend/README.md)（`D12-PSO-BLEND`）与[光栅化](../rasterizer/README.md)（`D12-PSO-RAST`）。
- 不负责：PanVK 管线对象的建立。本模块只交出描述用的普通结构，建 Vulkan 管线归图形管线状态。

步骤与理由见 [design.md](design.md)。字段对照、映射表与原因串见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_depth_stencil_vk.h` | 输出的两个结构、Vulkan 枚举的镜像常量、翻译入口的声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_depth_stencil_vk.c` | 校验、比较函数与模板运算的逐项映射、按面关闭、深度范围测试与参考值的拒绝与标志 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_depth_stencil_vk_test.c` | 单测 |
| mesa 的 `src/panfrost/d3d12/meson.build`、`src/panfrost/d3d12/tests/meson.build` | 源文件登记（父级）与单测登记（`tests/meson.build`） |
| mesa 的 `src/panfrost/d3d12/d3d12_state_objects.h` | 深度模板状态对象与描述查询函数的声明（只读） |

## 本目录的文件

- [design.md](design.md)：为什么做成纯函数、深度测试与写掩码、关着的功能的字段、比较与模板运算的映射、按面关闭模板、动态参考值、深度范围测试、拒绝与 `unsupported` 的约定、设计选择。
- [reference.md](reference.md)：输入结构、输出结构的逐字段对照、翻译入口的返回值、两张映射表、拒绝规则与原因串。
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
| 深度模板描述 | `D3D12DDI_DEPTH_STENCIL_DESC_0095`：深度开关、写掩码、比较、模板开关、两面的开关、掩码与四项状态、深度范围测试开关 |
| 深度范围测试 | 片元深度落在 `[minDepthBounds, maxDepthBounds]` 之外时丢弃，D3D12 的 `DepthBoundsTestEnable` |
| 模板面 | 按图元的朝向分正面与背面，各有一套运算、比较、读写掩码与参考值 |
| 按面关闭 | `FrontEnable` 或 `BackEnable` 为假，D3D12 对这一面不做模板测试与写入 |
| `unsupported` | 本次拒绝的原因类别：本驱动缺少能力时为真，描述不合法时为假 |

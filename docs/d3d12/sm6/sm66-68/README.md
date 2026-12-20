---
id: D12-SM6-SM66
title: SM 6.6～6.8 其它
paths:
  - mesa:src/panfrost/d3d12/d3d12_sm_rules.h
  - mesa:src/panfrost/d3d12/d3d12_shader_caps.h
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_dxil_program.h
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa/tests/d3d12probe/d3d12probe_sm6.h
---
# SM 6.6～6.8 其它

本模块写 SM 6.6～6.8 各级中不属于波操作、64 位原子与动态资源的各项：计算着色器的导数与隐式 LOD、打包与解包、辅助线程判断、6.8 的扩展比较采样与绘制起点，以及 6.8 一级的条件。

## 职责

- 负责：PanVK 报告计算着色器导数扩展与两个导数特性的条件，四元组组与线性组的代码生成差异，计算着色器里隐式 LOD 的取值方式。
- 负责：打包与解包六个函数的翻译，以及 `IsHelperLane` 在计算与像素两个阶段的行为。
- 负责：6.8 一级的条件 `shaderDrawParameters`，以及起点顶点号与起点实例号译成 `BaseVertex` 与 `BaseInstance` 之后的放行条件。
- 负责：6.8 的扩展比较采样（`SampleCmpGrad`、`SampleCmpBias`）与绘制起点按能力位放行，以及 1091 的两项回答。`SampleCmpGradientAndBiasSupported` 以 1079 的高级纹理操作为前提，两项现都回答真；带 `Clamp` 参数的采样属平铺资源层级 2，不在本驱动的实现范围。那一项的规则归 [SM 6.7](../sm67/design.md)。
- 不负责：波操作与波大小核对，归[波操作扩展](../wave-ext/README.md)（`D12-SM6-WAVE`）；64 位整数与 64 位原子，归[16 位与 64 位运算](../int64-fp16/README.md)（`D12-SM6-I64`）；SM 6.6 的动态资源，归[绑定层级 3 与动态资源](../binding-tier3/README.md)（`D12-SM6-BT3`）。
- 不负责：`QuadAny`、`QuadAll`、`[WaveOpsIncludeHelperLanes]`、高级纹理操作与可写多重采样纹理，归 [SM 6.7](../sm67/README.md)；判定的条件与次序，归[着色器模型报告](../sm-caps/design.md)；DXIL 到 SPIR-V 的翻译流程，归 [DXIL 转 NIR](../../shaders/dxil-to-nir/README.md)（`D12-DXIL-NIR`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_sm_rules.h` | 6.8 一级的 `shaderDrawParameters` 条件；按架构号的表值 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_caps.h` | 能力结构里的计算导数两项、多重采样存储图像与 `shader_draw_parameters`，以及换成判定输入的转换 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | `add_common_options` 的两个计算导数选项；不设严格辅助线程选项 |
| mesa 的 `src/panfrost/d3d12/d3d12_dxil_program.h` | 程序头放行 6.0～6.9，6.10 及以上拒绝 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c` | 1091 的两项回答与原因行；1012 的列表 |
| mesa 的 `src/panfrost/vulkan/panvk_vX_physical_device.c` | 计算着色器导数扩展与两个特性的报告；`meshAndTaskShaderDerivatives` 随网格开关报出 |
| mesa 的 `src/panfrost/vulkan/panvk_vX_shader.c` | 四元组组打开 `shuffle_local_ids_for_quad_derivatives` |
| mesa 的 `tests/d3d12probe/d3d12probe_sm6.h` | 探针 `-sm6` 的 6.6、6.8 各项 |

## 本目录的文件

- [design.md](design.md)：6.8 一级的条件、PanVK 的两个导数组、隐式 LOD、翻译选项与不设严格辅助线程选项的理由。
- [reference.md](reference.md)：翻译选项、SPIR-V 能力与执行方式、相关的 1004 与 1091 字段、程序头与日志行。
- [testing.md](testing.md)：单测分组、探针各项与上板时要核对的项。
- [troubleshooting.md](troubleshooting.md)：开发板上出现过的故障的现象、原因与处理。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：无
<!-- docs-tree:deps:end -->

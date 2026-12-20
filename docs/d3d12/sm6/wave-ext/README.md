---
id: D12-SM6-WAVE
title: 波操作扩展
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.h
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/compiler/pan_compiler.h
---
# 波操作扩展

本模块写 SM 6.5 的波操作（`WaveMatch` 与多前缀）、四元组操作、子组大小的固定值与计算着色器的波大小核对，以及 1004 的波宽与总通道数。

## 职责

- 负责：翻译时子组属性选项的上下限（固定为 16），以及 `WaveMatch` 与多前缀的展开方式；波与四元组操作五种元素类型的能力覆盖。
- 负责：计算着色器编译之后的波大小核对：收 16 或含 16 的区间，其余拒绝并写原因。
- 负责：1004 的 `WaveOps`、`WaveLaneCountMin`、`WaveLaneCountMax` 与 `TotalLaneCount`，以及子组阶段的表值与 PanVK 报告的对应。
- 不负责：顶点、外壳、域、几何阶段里波操作的编译路径，归[着色器模型 6.x 的编译缺口](../../../umd-common/shader-compiler/sm6-gaps/README.md)（`UMC-CC-SM6`）。
- 不负责：判定的条件与次序，归[着色器模型报告](../sm-caps/design.md)（`D12-SM6-CAPS`）；SM 6.7 的 `QuadAny` 与 `QuadAll`（要 `shaderQuadControl`），归 [SM 6.6～6.8 其它](../sm66-68/README.md)（`D12-SM6-SM66`）；翻译流程的其余部分，归 [DXIL 转 NIR](../../shaders/dxil-to-nir/README.md)（`D12-DXIL-NIR`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | `add_common_options` 的子组属性选项；计算路径编译之后的波大小核对 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.h` | `D3D12_SHADER_DXIL_SUBGROUP_SIZE` |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c` | 1004 的波宽、总通道数与 `WaveOps` |
| mesa 的 `src/panfrost/compiler/pan_compiler.h` | `pan_subgroup_size`：架构 9 及以上返回 16 |

## 本目录的文件

- [design.md](design.md)：各阶段的波操作与子组阶段的表值、波操作的展开、子组大小的固定值、波大小核对的三种放行与拒绝、设计选择。
- [reference.md](reference.md)：翻译选项、波与四元组操作的五份 SPIR-V 能力清单、1004 的波宽四项、日志行与探针首行的字段。
- [testing.md](testing.md)：单测分组、探针各项与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：无
<!-- docs-tree:deps:end -->

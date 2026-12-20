---
id: D12-SM6-SM67
title: SM 6.7
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_sm_rules.h
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_texture.c
  - mesa:src/panfrost/d3d12/d3d12_texture_rules.h
  - mesa:src/panfrost/d3d12/d3d12_texture_view_rules.h
  - mesa:src/panfrost/d3d12/d3d12_texture_view.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_clear.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_vX_image_view.c
  - mesa/tests/d3d12probe/d3d12probe_sm6.h
---
# SM 6.7

本模块写 SM 6.7 的各项：四元组表决、含辅助线程的波操作、高级纹理操作、可写多重采样纹理，以及这些能力在 PanVK 与内部设备、翻译选项、纹理资源与视图上的落点。

## 职责

- 负责：四元组表决 `QuadAny` 与 `QuadAll` 的翻译，四元组控制与最大重汇合两个特性在内部设备上的启用，以及翻译选项 `QUAD_CONTROL_RECONVERGENCE` 的打开条件。
- 负责：`[WaveOpsIncludeHelperLanes]` 对像素着色器波操作的影响。
- 负责：1079 的两项回答：`AdvancedTextureOpsSupported`（高级纹理操作，以 1077 的可转换格式为前提）与 `WriteableMSAATexturesSupported`（可写多重采样纹理）。两项在可转换格式实现后都回答真。
- 负责：PanVK 报告多重采样存储图像的条件，以及存储图像采样数与彩色图像采样数的关系。
- 负责：多重采样纹理的 UAV：建资源时按带存储用途的格式核对采样数，UAV 视图按二维（数组）存储视图建出、`MipSlice` 必须为 0，整张清除清全部采样，带矩形的清除开一个与资源采样数相同的小通道清掉矩形内每个采样。
- 不负责：计算着色器导数、打包与解包、辅助线程判断、6.8 的扩展比较采样与绘制起点，归 [SM 6.6～6.8 其它](../sm66-68/README.md)（`D12-SM6-SM66`）；`WaveMatch`、多前缀与波大小核对，归[波操作扩展](../wave-ext/README.md)（`D12-SM6-WAVE`）；64 位整数与 64 位原子，归[16 位与 64 位运算](../int64-fp16/README.md)（`D12-SM6-I64`）。
- 不负责：可转换格式的列表，归[纹理与格式](../../textures/README.md)（`D12-TEX`）；1077 的 `RelaxedFormatCastingSupported` 与 1079 的前提共用一处判断；纹理视图的通用规则，归[纹理视图](../../textures/texture-views/README.md)（`D12-TEX-TVIEW`）；判定的条件与次序，归[着色器模型报告](../sm-caps/design.md)（`D12-SM6-CAPS`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | `add_common_options` 的四元组控制选项；四元组表决与含辅助线程的波操作由翻译库按能力编译 |
| mesa 的 `src/panfrost/d3d12/d3d12_sm_rules.h` | 6.7 一级的 `shaderMaximalReconvergence` 与 `shaderQuadControl` 条件 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c` | 1079 两项的回答与原因行，与 1004 自检共用一个取值函数 |
| mesa 的 `src/panfrost/d3d12/d3d12_texture.c` | 建资源时按带存储用途的格式核对多重采样纹理的采样数 |
| mesa 的 `src/panfrost/d3d12/d3d12_texture_rules.h` | 带 `ALLOW_UNORDERED_ACCESS` 的资源不得同时带 `ALLOW_DEPTH_STENCIL` |
| mesa 的 `src/panfrost/d3d12/d3d12_texture_view_rules.h` | 多重采样纹理的 UAV 仅收 `MipSlice` 0 |
| mesa 的 `src/panfrost/d3d12/d3d12_texture_view.c` | 多重采样 UAV 视图的详细日志行 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_clear.c` | 多重采样 UAV 的整张清除与矩形清除的处理 |
| mesa 的 `src/panfrost/vulkan/panvk_vX_physical_device.c` | `shaderStorageImageMultisample` 与存储图像采样数的报告 |
| mesa 的 `src/panfrost/vulkan/panvk_vX_image_view.c` | 存储图像视图的描述符带采样数（注释） |
| mesa 的 `tests/d3d12probe/d3d12probe_sm6.h` | 探针 `-sm6` 的 6.7 各项 |

## 本目录的文件

- [design.md](design.md)：四元组表决与含辅助线程的波操作的翻译、两个特性的启用与翻译选项、1079 两项的回答规则、PanVK 的多重采样存储图像、多重采样纹理的 UAV（含矩形清除）。
- [reference.md](reference.md)：1079 的字段与日志行、SPIR-V 能力与执行方式、UAV 视图的 DDI 映射与日志行、矩形清除的日志行、拒绝原因。
- [testing.md](testing.md)：单测分组、探针各项与上板时要核对的项。

## 依赖

依赖：无。所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）。被依赖：无。

---
id: D12-SM6-SM61
title: SM 6.1～6.4 其它
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_caps_rules.h
  - mesa:src/panfrost/vulkan/panvk_bary_route.h
  - mesa:src/panfrost/vulkan/panvk_nir_lower_fs_bary.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/d3d12/d3d12_sm_rules.h
---
# SM 6.1～6.4 其它

本模块写 SM 6.1～6.4 四级新增的内容在本驱动上的处理：视图号（由视图实例化模块回答）、重心坐标（按几何链模拟）、反规格化数模式、光线追踪库（不支持）、打包点积与变量速率着色（不支持）。

## 职责

- 负责：1006 的 `BarycentricsSupported`、`RaytracingTier` 与 `VariableShadingRateTier` 的回答。
- 负责：重心坐标在本驱动上的来源（几何链模拟）、报告条件、翻译选项与系统值拒绝表；硬件查证结论与代价。
- 负责：翻译选项 `DENORM_PRESERVE_SUPPORT` 与 `SHADER_I8_DOT` 的打开条件。
- 负责：6.1～6.4 四级为什么没有硬性要求，以及不支持的项写在哪一行。
- 不负责：1006 的 `ViewInstancingTier`，归[视图实例化](../../cmd-12x/view-instancing/README.md)（`D12-X12-VINST`）。
- 不负责：原生 16 位的 1004 字段与选项，归[16 位与 64 位运算](../int64-fp16/design.md)（`D12-SM6-I64`）；6.5 的波操作，归[波操作扩展](../wave-ext/design.md)（`D12-SM6-WAVE`）；逐级判定的次序，归[着色器模型报告](../sm-caps/design.md)（`D12-SM6-CAPS`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | `add_common_options` 的反规格化保留、8 位点积与 `DXIL_SPV_OPTION_BARYCENTRIC_KHR` 三个选项；系统值 23 的拒绝条件 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_options.c` | 1006 的 `BarycentricsSupported`（按架构、几何开关与着色器模型回答）与另外两个字段（清零得到） |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_rules.h` | `BarycentricsSupported` 的纯函数判定 |
| mesa 的 `src/panfrost/vulkan/panvk_bary_route.h`、`panvk_nir_lower_fs_bary.c` | 重心坐标的绘制选路与片元段降低（见 [Vulkan 几何模拟](../../../vulkan/gs-tess-so/README.md)） |
| mesa 的 `src/panfrost/vulkan/panvk_vX_physical_device.c` | `VK_KHR_fragment_shader_barycentric`、`fragmentShaderBarycentric` 与 `triStripVertexOrderIndependentOfProvokingVertex` 的报告 |
| mesa 的 `src/panfrost/d3d12/d3d12_sm_rules.h` | 6.2 一级的两项 FP32 反规格化条件 |

## 本目录的文件

- [design.md](design.md)：四级各自的条件与不支持的项、重心坐标的硬件查证与几何链模拟、两个翻译选项的条件、设计选择。
- [reference.md](reference.md)：翻译选项、1006 字段、日志行与单测。
- [testing.md](testing.md)：单测分组、探针五项与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：无
<!-- docs-tree:deps:end -->

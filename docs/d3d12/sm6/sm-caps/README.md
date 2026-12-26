---
id: D12-SM6-CAPS
title: 着色器模型报告
paths:
  - mesa:src/panfrost/d3d12/d3d12_sm_rules.h
  - mesa:src/panfrost/d3d12/d3d12_shader_caps.h
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/tests/d3d12_sm_rules_test.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_device.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
---
# 着色器模型报告

本模块写着色器模型的逐级判定，以及由判定得出的对外回答：适配器上 1012 的模型列表、1004 的着色器能力位、与着色器模型有关的 D3D12 选项字段，还有建设备时存进设备对象的最高一档。判定是一份纯函数，两处输入（适配器与设备）都用它。

## 职责

- 负责：逐级判定的条件与次序（`d3d12_sm_rules.h`），按 GPU 架构号查的表值（`d3d12_sm_inputs_for_arch`），以及适配器一侧的规则（`d3d12_sm_rules_for_adapter`，能力回答与建设备时的核对共用）。
- 负责：建设备时取内部逻辑设备的着色器能力、判一次、把最高一档与第一个不满足的条件名存在设备对象上；与适配器回答的结果不同时写一行原因。
- 负责：1012 的模型列表、1004 的各字段、与着色器模型有关的选项字段的回答。
- 不负责：内部逻辑设备的启用特性表，归[后端设备模式](../../backend/device-mode/README.md)（`D12-PVK-DEV`）；翻译选项，归[16 位与 64 位运算](../int64-fp16/README.md)、[波操作扩展](../wave-ext/README.md)与 [SM 6.1～6.4 其它](../sm61-64/README.md)；DXIL 的解析，归 [DXIL 容器](../../shaders/dxil-container/README.md)（`D12-DXIL-CONT`）。
- 不负责：1004 的模板参考值与类型化 UAV 的附加格式，它们不由着色器模型决定，见[能力回答的设计](../../loading/caps/design.md)；1004 的波操作与波宽，归[波操作扩展](../wave-ext/README.md)（`D12-SM6-WAVE`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_sm_rules.h` | 判定纯函数、列表函数、按架构号的表值、适配器一侧的规则 `d3d12_sm_rules_for_adapter`、两个型号名函数 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_caps.h` | 前端的能力结构 `struct d3d12_shader_caps` 与换成判定输入的转换函数 |
| mesa 的 `src/panfrost/d3d12/d3d12_device.c` | 建设备时取能力、判定、存结果、写建成行与不一致的原因行（`d3d12_device_resolve_shader_model`、`d3d12_device_adapter_shader_model`） |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c` | `caps_shader_model`、`caps_shader_models`（1012）、`caps_shader`（1004） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_sm_rules_test.c` | 判定与列表的单测 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_device.h` | 内部接口的"设备"与"着色器能力"两节（子头，只经伞头 `panvk_d3d12.h` 包含）：`panvk_d3d12_internal_shader_caps` |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `adapter_hw`、`shader_caps` |

## 本目录的文件

- [design.md](design.md)：逐级判定的条件与次序、两处输入来源与不一致时的处理、判定停在 6.8 的条件（6.9 一级的 `longVector` 不满足）与适配器按 DDI 构建号的截断、6.2 一级不检查 `denormBehaviorIndependence` 的理由与硬件事实、设计选择。
- [reference.md](reference.md)：1012 与 1004 的逐项取值、与着色器模型有关的选项字段表、日志行原文。
- [testing.md](testing.md)：单测的分组与覆盖范围、探针 `-sm6` 与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：无
<!-- docs-tree:deps:end -->

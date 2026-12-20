---
id: D12-SM6-I64
title: 16 位与 64 位运算
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_sm_rules.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_device.c
---
# 16 位与 64 位运算

本模块写原生 16 位类型、64 位整数与 64 位原子：1004 的五个布尔字段、翻译 DXIL 时按设备能力打开的原生 16 位选项，以及 6.6 一级的 64 位原子条件。

## 职责

- 负责：1004 的 `Int64Ops`、`Native16BitOps`、`AtomicInt64OnGroupShared`、`AtomicInt64OnTypedResource` 与 `AtomicInt64OnDescriptorHeapResource` 五项的回答。
- 负责：原生 16 位的翻译选项 `MIN_PRECISION_NATIVE_16BIT` 的打开条件。
- 负责：6.6 一级的 `shaderBufferInt64Atomics` 条件，以及 6.6 的 64 位原子程序在驱动一侧的处理路径。
- 不负责：判定的条件与次序，归[着色器模型报告](../sm-caps/design.md)（`D12-SM6-CAPS`）；内部逻辑设备启用哪二十三项着色器特性，归[后端设备模式](../../backend/device-mode/README.md)（`D12-PVK-DEV`）；翻译流程的其余部分，归 [DXIL 转 NIR](../../shaders/dxil-to-nir/README.md)（`D12-DXIL-NIR`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | `add_common_options` 里的原生 16 位选项；设备能力的取用 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c` | `caps_shader` 的五项 64 位与 16 位字段，取适配器一侧的表值与报出的最高档；组共享、类型化资源与描述符堆资源三项 64 位原子在最高档低于 6.6 时报假；本驱动判定到 6.9，三项都为真 |
| mesa 的 `src/panfrost/d3d12/d3d12_sm_rules.h` | 6.6 一级的 `shaderBufferInt64Atomics` 与 `shaderInt8` 条件；组共享与类型化资源两项 64 位原子的回答函数 `d3d12_sm_answer_group_shared_int64`、`d3d12_sm_answer_typed_int64` |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_device.c` | 二十三项着色器特性的启用，以及 `panvk_d3d12_internal_shader_caps` 返回的值 |

## 本目录的文件

- [design.md](design.md)：原生 16 位的三项条件、1004 各项的取值与理由、类型化资源与描述符堆资源两项 64 位原子的处理、设计选择。
- [reference.md](reference.md)：翻译选项、1004 字段、日志行与单测。
- [testing.md](testing.md)：单测分组、探针的三项与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：无
<!-- docs-tree:deps:end -->

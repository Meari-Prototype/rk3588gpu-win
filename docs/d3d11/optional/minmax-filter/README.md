---
id: D11-OPT-MMF
title: 最小值与最大值过滤
paths: []
state: 不实施
---
# 最小值与最大值过滤

采样器的最小值与最大值归约过滤。

## 职责

- 负责：说明本驱动为什么不报这项能力，以及应用的请求为什么到不了驱动。
- 不负责：采样器状态里的归约模式与 panfrost 的 Linux 侧实现。本驱动不接这条路径。
- 依赖：`D3D-PIPE-STATE`（管线状态）。最小、最大归约是采样器状态的一种过滤方式。

## 结论

本驱动不报告最小值与最大值过滤，应用看不到这项能力；驱动也不实现这条采样路径，与改动前相同。

- 运行时只在平铺资源 Tier 2 以上放行这项能力。应用侧的 `D3D11_FEATURE_DATA_D3D11_OPTIONS1::MinMaxFiltering` 由类型 136 的回答推出：回答的 `& 6` 不为 0（Tier 2 以上）才置 1，驱动没有单独的能力位。本驱动类型 136 回 0（Tier 0），该字段因此为 0。
- `CreateSamplerState` 的最小、最大过滤只在 Tier 2 以上通过运行时校验。`Filter` 取最小值归约的 `D3D11_FILTER_MINIMUM_MIN_MAG_MIP_POINT`（`0x100`）时，运行时的校验参数为假就计一处错误并回 `0x80070057`；最大归约的 `D3D11_FILTER_MAXIMUM_*` 与其余最小值归约值走同一张跳转表 `[推断]` `[SDK: um/d3d11.h:5936-5951]`。应用在 Tier 0 设备上送入这类过滤时由运行时拒绝，请求到不了驱动的 `CreateSamplerState`。
- 硬件本身有归约过滤：采样器描述符的 `Reduction mode`，PanVK 在 v10 上报 `filterMinmax*`；gallium 的 `pipe_sampler_state` 有 `reduction_mode`，panfrost 没有接。这些属于 Linux 侧的现状，D3D 一侧没有可上报的路径，见 `src/panfrost/genxml/v10.xml`、`src/panfrost/vulkan/panvk_vX_sampler.c` 与 `src/gallium/include/pipe/p_state.h`。
- 平铺资源接上、类型 136 改报 Tier 1 之后仍不报这项能力：Tier 1 不够，运行时照样不放行。只有报 Tier 2 才需要实现，而本驱动不做 Tier 2（见 [可选能力](../README.md) 的边界）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->

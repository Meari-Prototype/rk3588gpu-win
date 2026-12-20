---
id: DSP-PNL-BL
title: 背光与亮度接口
paths: []
state: 不实施
---
# 背光与亮度接口

PWM 背光与使能；实现亮度接口第 2、3 版，含平滑调光。

## 职责

- 不实施的原因：本板没有内置屏硬件，没有 PWM 背光与亮度接口。
- 影响：亮度接口的第 2、3 版与平滑调光无法实现。
- 替代：外接显示器的亮度由 DDC/CI 接口承担。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。

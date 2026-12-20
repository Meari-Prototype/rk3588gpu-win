---
id: DSP-HDR-DYN
title: HDR10+ 与 Dolby Vision
paths: []
state: 不实施
---
# HDR10+ 与 Dolby Vision

动态 HDR 元数据格式要付费授权。

## 职责

- 不实施的原因：HDR10+ 与 Dolby Vision 的动态元数据格式要付费授权，本项目要开源，无法获得许可。
- 影响：动态 HDR 元数据不发送，HDR10+ 与 Dolby Vision 的内容按静态 HDR10 或 SDR 显示。
- 替代：静态 HDR10 的元数据与信令由 HDR10 信令模块实现。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。

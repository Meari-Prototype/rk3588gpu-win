---
id: DSP-PNL-DSC
title: DSI 的显示流压缩
paths: []
state: 不实施
---
# DSI 的显示流压缩

VOP2 的 DSC 编码器接 DSI，供高分辨率屏。

## 职责

- 不实施的原因：本板没有内置屏硬件，DSC 没有可接的 DSI 屏。
- 影响：VOP2 的 DSC 编码器接 DSI 的路径无法在板上验证。
- 替代：不带压缩的输出由 HDMI 与 DP 承担。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。

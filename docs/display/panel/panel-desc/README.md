---
id: DSP-PNL-DESC
title: 内置屏描述与 DSI 接口
paths: []
state: 不实施
---
# 内置屏描述与 DSI 接口

子设备报内置屏；回答内置屏描述符两种查询；向屏驱动交出 DXGK_MIPI_DSI_INTERFACE。

## 职责

- 不实施的原因：本板没有内置屏硬件，不报内置屏子设备，也不交出 DSI 接口。
- 影响：内置屏描述符查询与 `DXGK_MIPI_DSI_INTERFACE` 不可用。
- 替代：子设备只报两个 HDMI 口与 DP 目标。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。

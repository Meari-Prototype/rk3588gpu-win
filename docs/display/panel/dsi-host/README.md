---
id: DSP-PNL-DSI
title: DSI 主机与 D-PHY
paths: []
state: 不实施
---
# DSI 主机与 D-PHY

DSI2 控制器与 D-PHY 发送端：通道数、链路时钟、视频模式时序与 DCS 命令收发。

## 职责

- 不实施的原因：本板没有内置屏硬件，DSI2 控制器与 D-PHY 没有可接的屏。
- 影响：DSI 的视频模式、DCS 命令与 D-PHY 发送端无法在板上验证。
- 替代：显示输出由 HDMI 与 DP 的控制器承担。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。

---
id: DSP-PNL
title: 内置屏
paths: []
---
# 内置屏

## 职责

- 不实施的原因：本板没有内置屏硬件，内置屏的下级模块都基于 DSI 或 eDP，没有可接的屏。
- 影响：内置屏、DSI 与 eDP 输出、背光与亮度接口都无法在板上验证。
- 替代：显示输出由两个 HDMI 口与 DP 输出承担；内置屏专用的路径不提供。

## 下级模块

<!-- docs-tree:begin -->
- [DSI 主机与 D-PHY](dsi-host/README.md)（`DSP-PNL-DSI`）：DSI2 控制器与 D-PHY 发送端：通道数、链路时钟、视频模式时序与 DCS 命令收发。本项目没有内置屏硬件，无法测试。
- [屏的上电与初始化](panel-init/README.md)（`DSP-PNL-INIT`）：屏的电源与复位脚、上下电时序与初始化命令序列；屏参由 ACPI 表给出。本项目没有内置屏硬件，无法测试。
- [背光与亮度接口](backlight/README.md)（`DSP-PNL-BL`）：PWM 背光与使能；实现亮度接口第 2、3 版，含平滑调光。本项目没有内置屏硬件，无法测试。
- [内置屏描述与 DSI 接口](panel-desc/README.md)（`DSP-PNL-DESC`）：子设备报内置屏；回答内置屏描述符两种查询；向屏驱动交出 DXGK_MIPI_DSI_INTERFACE。本项目没有内置屏硬件，无法测试。
- [第四个显示目标](target/README.md)（`DSP-PNL-TGT`）：内置屏接视频端口 2 或 3；与两个 HDMI 口、DP 口同时工作时的端口分配与模式过滤。本项目没有内置屏硬件，无法测试。
- [DSI 的显示流压缩](dsc/README.md)（`DSP-PNL-DSC`）：VOP2 的 DSC 编码器接 DSI，供高分辨率屏。本项目没有内置屏硬件，无法测试。
- [eDP 输出](edp/README.md)（`DSP-PNL-EDP`）：本板没有 eDP 座：HDMI 与 eDP 共用的两路组合 PHY 都接 HDMI 口。
<!-- docs-tree:end -->

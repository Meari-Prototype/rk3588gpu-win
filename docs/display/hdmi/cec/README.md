---
id: DSP-HDMI-CEC
title: HDMI CEC
paths: []
state: 不实施
---
# HDMI CEC

硬件能收发 CEC，Windows 没有标准接口，不自造私有接口。

## 职责

- 不实施的原因：硬件能收发 CEC，Windows 没有标准接口，不自造私有接口。
- 影响：CEC 的收发不可用，系统没有消费 CEC 消息的路径。
- 替代：HDMI 的控制与音频路径不受影响，仍按 HDMI 控制器与音频模块工作。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[显示器管理](../../monitors/README.md)（`DSP-MON`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。

---
id: DSP-HDMI-VRR
title: HDMI 2.1 可变刷新率与 ALLM
paths: []
state: 不实施
---
# HDMI 2.1 可变刷新率与 ALLM

HDMI 2.1 的可变刷新率与自动低延迟模式。TMDS 链路上也能做 [推断]，但 4K 高刷新率要 FRL，FRL 不实施；只做 TMDS 一段是半成品，维护者定不实施。

已知限制：Pixio 打开 FreeSync 后在 HDMI 口声明可变刷新率 48–160 Hz（HF-VSDB 与 AMD 厂商块），驱动不用这两项，HDMI 口按固定刷新率输出。

## 职责

- 不实施的原因：HDMI 2.1 的可变刷新率与自动低延迟模式在 TMDS 链路上只能做半成品：4K 高刷新率要 FRL，FRL 不实施，维护者定不实施。
- 影响：Pixio 在 HDMI 口声明的 48–160 Hz 可变刷新率与 ALLM 不被驱动使用，HDMI 口按固定刷新率输出。
- 替代：DP 口的可变刷新率由扫描与翻页模块的可变刷新率部分实现。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[显示器管理](../../monitors/README.md)（`DSP-MON`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。

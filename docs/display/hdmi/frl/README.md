---
id: DSP-HDMI-FRL
title: HDMI 2.1 FRL 链路
paths: []
state: 不实施
---
# HDMI 2.1 FRL 链路

本模块不实施。HDMI 输出只用 TMDS，字符率最高到 HDMI 2.0 的 600 MHz。

## 不实施的原因

- FRL（Fixed Rate Link）是 HDMI 2.1 的链路方式。字符率超过 600 MHz 的模式都要用它，要先和显示器经 SCDC 做链路训练：协商速率与均衡档位，失败时逐档回落。
- 链路训练的细节只写在 HDMI 2.1 规范里。规范只提供给签了保密协议的 HDMI 论坛成员与采用者。HDMI 论坛拒绝了 AMD 在开源 Linux 驱动里实现 HDMI 2.1 的申请。本项目要开源，无法获得许可。
- 能找到的公开实现只有瑞芯微厂商 Linux 内核里的一份，许可是 GPL-2.0，与本项目的 MIT 许可不合，不能照它实现。

## 影响

| 模式 | 字符率 | 能不能用 |
|---|---|---|
| 4K@60，8 位 RGB | 594 MHz | 能，采用 HDMI 2.0 的 TMDS 高码率（扰码与 SCDC） |
| 4K@60，10 位 RGB | 742.5 MHz | 不能；10 位只能用 YCbCr 4:2:0 或 4:2:2 |
| 4K@120、4K@144 | 超过 1 GHz | 不能 |
| 8K | 超过 1 GHz，还要 DSC 压缩 | 不能 |

## 开发板上的显示器

第二个口的 Pixio PX27U Wave 的 HDMI 2.1 能力块声明 `Max_FRL_Rate` = 6（12 Gbps 乘 4 条通道），并支持 DSC 1.2（开发板实测）。显示器这边支持，不做的原因只在许可。第一个口的 Linkr 最高 1080p@60，没有 HDMI 2.0 能力块（开发板实测）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[显示器管理](../../monitors/README.md)（`DSP-MON`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）
<!-- docs-tree:deps:end -->

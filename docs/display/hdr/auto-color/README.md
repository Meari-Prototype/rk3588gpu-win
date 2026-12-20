---
id: DSP-HDR-ACM
title: 自动颜色管理
paths:
  - driver/qai.c
  - driver/dispout_vidpn.c
  - driver/dispout_calc.c
  - driver/ddi.c
state: 不实施
---
# 自动颜色管理

Windows 11 的自动颜色管理（Auto Color Management，ACM）在 SDR 显示器上打开高级颜色。本目录记录它在 dxgkrnl 10.0.26100.9444 与本硬件上的判定条件、系统下发的接口，以及结论：本硬件做不到，依据与替代写在 [design.md](design.md)。

## 职责

- 记录 ACM 与广色域的判定链：驱动要报哪些能力位、监视器与系统要给哪些策略值、用户开关走哪个接口、打开之后系统调哪些 DDI。
- 记录本驱动的现状与差距：`ColorTransformCaps` 报 Gamma 两位与 `Transform_3x4Matrix`（`0x4`，开关 `ColorTransform` 缺省为 1），不报位 3（`0x8`），`MonitorLinkInfo.Capabilities` 位 1 在 `HdrCaps` 为 1（缺省）时按 EDID 报，`DxgkDdiSetTargetAdjustedColorimetry` 没有挂接。
- 给出结论与替代方案，供后续决定是否重开这项工作。

## 边界

- 3×4 与第 2 版色彩矩阵的合成、3D 查找表与 Gamma 表的写法归[色彩变换矩阵](../color-transform/README.md)（`DSP-HDR-CTM`）。
- 线路位深与抖动归[输出位深与抖动](../../color/deep-color/README.md)（`DSP-CLR-DEEP`）；10 位 SDR 输出不是 ACM。
- HDR 的线路色彩空间、信息帧与元数据归[HDR10 信令](../hdr10-signaling/README.md)（`DSP-HDR-HDR10`）。
- 类型 9/15 的两个读数怎样合成归 [dxgkrnl 的高级颜色与 HDR 判定](../../../external/dxgkrnl/advanced-color.md)。
- EDID 的能力位解析归[显示器的 EDID](../../monitors/edid/README.md)（`DSP-MON-EDID`）。

## 代码位置

| 文件 | 与 ACM 有关的部分 |
|---|---|
| `driver/qai.c` | 报 `GammaRampCaps` 与 `ColorTransformCaps`（同一个联合）；开关 `ColorTransform` 为 1（缺省）时加 `Transform_3x4Matrix`（`0x4`），由 CTM 接入实现 |
| `driver/dispout_vidpn.c` | `RkgDispUpdateMonitorLinkInfo` 报 `MonitorLinkInfo.Capabilities` 的位 1 与位 2 |
| `driver/dispout_calc.c` | 纯函数 `RkgDispCalcMonitorLinkCaps` 按 EDID 算位 1 与位 2 |
| `driver/ddi.c` | 显示 DDI 表；`DxgkDdiSetTargetAdjustedColorimetry` 未挂接 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [platform.md](platform.md)：广色域能力的三个条件与原因码、用户开关的路径、主表面格式与线路色彩空间、打开之后的 DDI、监视器组件的命名值、本驱动现状。
- [design.md](design.md)：结论（做不到）、缺的条件、能做的替代、设计选择、开发板要取的读数。

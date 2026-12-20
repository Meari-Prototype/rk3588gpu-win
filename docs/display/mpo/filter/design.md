# 叠加平面滤波的设计

本文件写一个轴的滤波按什么次序判定、两类窗口的滤波位与双三次系数怎么写，以及这几项取舍的理由。
硬件事实与开发板读数见 [platform.md](platform.md)。

## 概述

拉伸质量（`DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3.StretchQuality`）是系统给每个平面的滤波档位：
1（`BILINEAR`）"it should perform bilinear filtering"、2（`HIGH`）"it should perform the highest quality filtering
that it supports"
[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_multiplane_overlay_stretch_quality.md:55-61]。
本驱动在两种窗口的缩放器各用它的最高一档：

| 窗口 | 横向放大 | 竖向放大 | 缩小（两个轴） | 双三次系数 |
|---|---|---|---|---|
| Esmart（ESMART0～3） | 拉伸质量 2 时双三次，1 时双线性 | 双线性 | 双线性 | `SCL_CTRL` `[17:16]`、`[19:18]` 写 0 |
| Cluster（CLUSTER0～3） | 硬件固定双三次 | 双线性 | 双线性 | `WIN_CTRL1` `[3:2]` 写 0 |

写成：能力位报"高于双线性的滤波"，写表按平面的拉伸质量选滤波。两处共用同一个判定函数
（`RkgDispCalcMpoSclFilter`，`driver/dispout_mpo_calc.c`），核对试算与翻页排表因此对同一个平面给出同一张写表。

## 滤波选择

一个轴（亮度或色度的横向、竖向）的滤波码取 0～2：0 最近邻、1 双线性、2 双三次（放大档）或平均（缩小档）
[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15248-15410]。判定次序如下，第一条命中就停：

| 步 | 条件 | 滤波码 | 理由 |
|---|---|---|---|
| 1 | 这一轴不是放大（模式 0 不缩放、2 缩小） | 1 | 缩小一律双线性：两份参考实现的两个缩小都用双线性；缩小档的滤波 2 在硬件上是"平均"，不用。1:1 时与 EDK2 写的 `0x44` 相同 |
| 2 | 这一轴是竖向 | 1 | 两个参考实现在 RK3588 上所有窗口的竖向放大都用双线性；TRM 没有写竖向双三次的行缓冲与宽度约束 |
| 3 | 拉伸质量 2（`HIGH`） | 2 | `HIGH` 是"硬件支持的最高档滤波"，Esmart 的横向放大有双三次一档 |
| 4 | 其余（拉伸质量 1） | 1 | 拉伸质量 1 是双线性。核对时 0 在缩放下被拒；翻页给的 0 先换成 2（见"翻页时的拉伸质量"），到这一步不会再有 0。留这一步只为本函数对任意输入有定义 |

- 入参的"模式"取写表判出来的缩放模式（`RKG_DISP_SCALE_MODE_*`），与缩放因子同一来源；本函数不判倍率。
- 色度两个轴的模式按色度源宽高（亮度源宽高除以抽样倍数）另算，滤波按上表用同一个函数，因此 1:1 的 NV12 平面
  色度横向是放大（亮度 1920 宽对应 960 个色度样点、目标 1920），滤波码按第 3 步取 2。
- 每个轴的 4 位值 = 模式 | 滤波码 << 2；Esmart 的 `SCL_CTRL` 是亮度横向 `[3:0]`、亮度竖向 `[7:4]`、
  色度横向 `[11:8]`、色度竖向 `[15:12]`，两组双三次系数在 `[17:16]`、`[19:18]`。
- Cluster 的 `WIN_CTRL1` 只有两个缩放模式位（`[13:12]`、`[15:14]`）与三个 "Bilinear2" 模式位（bit16、bit18、bit19），
  横向放大没有滤波位：横向放大一律是双三次，竖向放大与缩小取双线性（三个 Bilinear2 位写 0）。

## 层 0 的 Esmart 桌面

层 0 的桌面窗口也由显示硬件缩放（虚拟模式下系统让平面 0 自己把桌面放大到源模式），因此拉伸质量对层 0 同样有意义：

- `RkgDispMpoLayer0Table` 的 Esmart 一支按层 0 的拉伸质量算横向滤波码，交给桌面写表的
  `RkgDispCalcLayerWindowWritesFilter`（`driver/dispout_calc.c`）。桌面写表只写 `SCL_CTRL` 的低 8 位，掩码是
  `RKG_DISP_LAYER_SCL_CTRL_MASK`（`0xFF`），`[19:16]` 的两个系数由固件留下的值决定。
- 其余调用方（复制第二个口的窗口、光标、整幅扫的桌面）用不带滤波参数的入口，横向滤波取双线性，与改动前逐笔相同。
  系统不给这几处拉伸质量。
- 翻页对带缩放的层 0 排表同样带横向滤波：`RkgDispCalcMpoLayer0Geom` 把层 0 平面的拉伸质量带进复合几何
  （`RKG_DISP_MPO_LAYER0_GEOM.StretchQuality`），`driver/dispout_vop2.c` 的 `RkgDispVop2WinTable` 的 Esmart 一支按它算
  滤波码，调同一个 `RkgDispCalcLayerWindowWritesFilter`。两处因此几何、滤波与其余各笔都相同（开发板实测的层 0 平面：
  源 1280×720 → 1920×1080，拉伸质量 2 时两处的 `SCL_CTRL` 都是 `0x59`，1 时都是 `0x55`）。
- 翻页一侧层 0 的拉伸质量与叠加层按同一条规则换算（下一节）：`driver/dispout_flip.c` 取层 0 平面的属性时经
  `RkgDispCalcMpoFlipQuality`，开发板实测的翻页值 0 因此按 2 写，带缩放的 Esmart 桌面横向放大是双三次（`0x59`）。

## 翻页时的拉伸质量

核对（`CheckMultiPlaneOverlaySupport3`）与翻页（`SetVidPnSourceAddressWithMultiPlaneOverlay3`）是两次调用，系统在两次里
给的拉伸质量不同。开发板实测：核对对同一平面一律给 2，翻页给的平面属性里拉伸质量一律是 0（叠加层与层 0 都是）。
驱动在翻页一侧把拉伸质量按下面的规则换算后再写表（`RkgDispCalcMpoFlipQuality`，`driver/dispout_mpo_calc.c`）：

| 翻页给的值 | 写表用的值 | 理由 |
|---|---|---|
| 1（`BILINEAR`） | 1 | 系统明确要双线性 |
| 2（`HIGH`） | 2 | 系统明确要最高档 |
| 其余（0 与 3 起） | 2 | 枚举只定义 1 与 2，0 没有定义 [SDK: d3dkmddi.h:374-378（WDK 28000）]；系统核对时对同一平面给 2，驱动在核对时按 2 放行，试算的写表是横向双三次；参考实现在 RK3588 上所有窗口的横向放大一律双三次 [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6035 起（`rk3588_vop_win_data` 的 `hsu_filter_mode`）] |

- 翻页一侧从 `DXGK_MULTIPLANE_OVERLAY_PLANE3.PlaneAttributes.StretchQuality` 取值 [SDK: d3dkmddi.h:6452-6470、:6623 起
  （WDK 28000）]。叠加层在 `RkgDispMpoFlipPrepare` 里经 `RkgDispMpoPlaneFromAttr` 搬进纯结构后换算，再经
  `RkgDispCalcMpoOverlayPath`（只改矩形）、`RkgDispCalcMpoPlaneWinIn` 带进写表入参，由 `RkgDispCalcMpoFlipTable` 交给
  Esmart 写表；层 0 在 `driver/dispout_flip.c` 取 `DeskStretchQuality` 时换算。
- 核对一侧不换算：`RkgDispMpoPlaneFromAttr` 搬原值，核对照旧拒绝"0 且缩放"的平面。翻页一侧不按拉伸质量拒绝，
  以免一次已经放行的平面在翻页时整帧被拒。
- 不按（源，层）缓存最近一次核对放行的值：核对放行的值在开发板上一律是 2，与按 2 换算的结果相同；缓存要在核对与
  翻页之间共享状态，还要处理核对之后平面换层、换源的情形，复杂度换不来不同的结果。
- Esmart 叠加窗口的 `SCL_CTRL` 只有这一个来源。其余写这个偏移的路径都不改叠加窗口的色度位与横向滤波：桌面写表与
  光标写表的掩码是 `0xFF`，而且只写本口的桌面窗口或光标窗口；快照表只列 ESMART2 的低 8 位；复位、恢复与关窗只写使能位。
- 翻页一侧的缩放行（[plane-flip › design.md](../plane-flip/design.md) 的"Esmart 叠加窗口的缩放行"）写出系统给的原值、
  写表用的值与写进 `SCL_CTRL` 的值（`StretchQuality 0->2 SCL_CTRL 0x00005959` 一类）。开发板读到的 `SCL_CTRL` 与这一行
  不一致时，才是别的写入覆盖了寄存器。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 竖向放大只用双线性，不用双三次 | 两份参考实现在 RK3588 上所有窗口的竖向放大都是双线性；TRM 没有写竖向双三次的行缓冲与宽度约束，写了也无从核对 | 竖向放大在拉伸质量 2 时也写双三次（TRM 给 Esmart 的 `[7:6]` 留了 2 这一档） | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15248-15410、:1429-1436]；[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6047-6050]；[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:552-648] |
| 双三次系数不做开关，一律写 0（PRECISE） | 系数四档（PRECISE、SPLINE、CATROM、MITCHELL）的差别在画质细节，没有判据的资源；厂商内核每次都写 0 | 按拉伸质量或全局开关在四档之间选 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15257-15275]；[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3759] |
| Cluster 窗口在拉伸质量 1 时横向放大仍是双三次 | 硬件没有横向放大的双线性档（滤波位 bit17 保留），滤波由硬件固定；拒掉拉伸质量 1 会把平面退回合成，画质不变好，而参考实现对 Cluster 也不分档 | 拉伸质量 1 时拒 Cluster 平面的横向放大；或用三个 Bilinear2 位凑一个近似的双线性 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13721-13795、:1302-1305]；[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6047-6050] |
| 能力位"高于双线性的滤波"连着双线性一起报 | DWM 的硬件要求：能缩放的平面必须两种滤波都支持。Esmart 有双三次一档、Cluster 的横向放大本来就是双三次，能做到 | 只报双线性、不报 `HighFilter`：系统把拉伸质量"最高"的平面按双线性要求，驱动也照做，能力与实际不符 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-hardware-requirements.md:23]；[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_multiplaneoverlaycaps.md:83-89] |
| 1:1 与缩小一律双线性 | 1:1 下滤波档位不影响像素（写 1 与改动前的 `0x44` 相同）；缩小档的滤波 2 是"平均"，两份参考实现都不用 | 1:1 时也写 2；缩小用"平均" | [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6047-6050] |
| 只用横向放大这一档差别，不改缩放因子与倍率判据 | 滤波位与因子本来是两个字段；因子按 `vop2_scale_factor` 的算式与滤波无关，改它会让拉伸质量 1 与 2 的写表在更多格上不同 | 双三次按另一种因子小数位写 | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3665-3760] |

# 隔行输出的平台事实

本文件写 CTA-861 与 Linux 的隔行规则、VOP2 的两场时序、行计数寄存器、HDMI 一侧的行为与开发板读数。

## CTA-861 与 Linux 的隔行规则

- CTA 视频数据块的隔行 VIC 给出整帧的有效宽高与总宽高、一场的像素时钟。1080i60（VIC 5）是 74 250 kHz、1920×1080、2200×1125；1080i50（VIC 20）总列 2640。数值逐档见 Linux 的 `edid_cea_modes_1` [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:786-1110]。
- `DRM_MODE_FLAG_DBLCLK` 的隔行项是像素重复格式（720(1440) 宽），本驱动不收录：模式结构没有重复标记。
- DTD 的隔行位是标志位 bit7；部分 HDTV 的详细时序按时场高编码。Linux `drm_mode_do_interlace_quirk` 的换算：有效宽高等于 CEA 隔行表某项的（宽，整帧高的一半）时纵向四值乘 2、总行数再或 1，否则不变。表有七项：1920×1080、720×480、1440×480、2880×480、720×576、1440×576、2880×576 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:3483-3514]。
- Linux 一律不收 DTD 的立体位："stereo modes are not supported" [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:3541]。
- 隔行模式的刷新率在 Linux 里乘 2：`drm_mode_vrefresh` 对 `DRM_MODE_FLAG_INTERLACE` 把帧率翻成场频。HDMI 控制器一侧没有隔行专用的寄存器，`dw-hdmi-qp` 只在刷新率算式里按隔行乘 2 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:930-945]。
- 瑞芯微 BSP 的 HDMI QP 驱动允许隔行（`interlace_allowed = 1`）[参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:4017]。

## VOP2 的两场时序

Linux 主线在设置模式时先按 `CRTC_INTERLACE_HALVE_V` 把纵向四值各除以 2（`drm_mode_set_crtcinfo`），再在 `vop2_crtc_atomic_enable` 里写两场 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1533-1540、1759-1890]：

| 寄存器 | 隔行的值（vdisplay/vsync_start/vsync_end/vtotal 已除 2） |
|---|---|
| `DSP_VS_ST_END_F1` | `vtotal << 16 \| (vtotal + vsync_len)` |
| `DSP_VACT_ST_END_F1` | 第一行 `vtotal + vact_st + 1` 到该场有效区末尾 |
| `DSP_VTOTAL_VS_END` | 总行数写 `vtotal + vtotal + 1` |
| `DSP_VACT_ST_END` | 第一场：`vact_st << 16 \| (vact_st + vdisplay)`，`vact_st = vtotal − vsync_start` |
| 后处理 `POST_DSP_VACT_INFO_F1` | 第二场的 `vact_st` 与有效区末尾 |
| `LINE_FLAG` | 第二场的有效结束行 |

1080i60 的期望值：`VTOTAL_VS_END` = `0x04650005`、`VS_ST_END_F1` = `0x02320237`、`VACT_ST_END_F1` = `0x02470463`、`POST_DSP_VACT_INFO` = `0x00140230`、`LINE_FLAG` = 1123。

`DSP_CTRL` 的三位（`dsp_interlace` bit7、`dsp_filed_pol` bit6、`dsp_p2i_en` bit5）由 Linux 的 `INTERLACE`、`FIELD_POL`、`P2I` 一起置上 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.h:650-653]；TRM 的位表见 `part2-ch07-vop.txt`（`dsp_interlace` bit7、`dsp_filed_pol` bit6、`dsp_p2i_en` bit5）[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:12955-12976]。

窗口的几何不变：P2I 把整帧逐行取数转成两场输出，窗口仍按整帧的有效高写。厂商内核按 `vdisplay` 而不是减半后的值核对窗口 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:7186]。

## 行计数寄存器

`SYS_CTRL_STATUS0`～`3` 的 `[28:16]` 是 `dsp_vcnt0`～`3`，读视频输出口的垂直计数器 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6063-6135]。VP 号决定用哪一个：`SYS_CTRL_STATUS0 + 4 × VP`。

- 隔行时它数整帧（两场合计），范围 0～`VTOTAL`−1；超过总行数只可能读在改写总行数的那一帧或刚换过模式，按总行数取模。
- 逐行的当前行寄存器没有查到；逐行仍按垂直同步之后的时间估算。

## HDMI 一侧

- 控制器没有隔行专用的配置：`dw-hdmi-qp` 的配置序列只按刷新率与像素时钟取档，隔行只在刷新率算式里乘 2。
- AVI 的 VIC 写点亮模式的 CTA VIC；隔行 DTD 没有 VIC 时写 0（AVI 的 VIC 0 表示"没有格式号"）。
- PHY 的锁相环按一场的像素时钟取档。21 档表里有 742 500 kHz（`mdiv` 124、`sdiv` 7），正好是 74 250 kHz 像素时钟的码率 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/PhyRockchipSamsungHdptxHdmi.c:662-705]。

## 开发板读数

| 读数 | 值 | 说明 |
|---|---|---|
| VP2 的时序（1080p60） | `0x0898002C`、`0x00C00840`、`0x04650005`、`0x00290461` | 逐行的四笔，与算式逐字相同 |
| VP2 的 `DSP_CTRL`（1080p60） | `0x0000000F` | 待机 0、非隔行、`OUT_MODE` = 0xF |
| `SYS_STATUS0` | `0x00001002` | 窗口电源域全开；`[28:16]` 的行计数随画面变化 |

隔行的寄存器读回与画面没有在开发板上取过，验证记录在 [testing.md](testing.md)。

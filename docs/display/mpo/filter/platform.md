# 叠加平面滤波的平台事实

本文件写两种窗口的滤波位与双三次系数字段、两份参考实现的选择，以及开发板上的寄存器现值。
窗口的其余寄存器与缩放因子见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)的
"位置、尺寸与缩放"一节；写表的其余各笔见[多平面翻页的设计](../plane-flip/design.md)。

## Esmart 窗口的 `SCL_CTRL`

块内偏移 `+0x30`，复位值 0，位定义 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15248-15410]：

| 位 | 字段 | 取值 |
|---|---|---|
| `[1:0]` | 亮度横向模式 | 0 不缩放、1 放大、2 缩小、3 同 0 |
| `[3:2]` | 亮度横向滤波 | 放大：0 最近邻、1 双线性、2 双三次；缩小：0 最近邻、1 双线性、2 平均 |
| `[5:4]` | 亮度竖向模式 | 同 `[1:0]` |
| `[7:6]` | 亮度竖向滤波 | 同 `[3:2]` |
| `[9:8]` | 色度横向模式 | 同 `[1:0]` |
| `[11:10]` | 色度横向滤波 | 同 `[3:2]` |
| `[13:12]` | 色度竖向模式 | 同 `[1:0]` |
| `[15:14]` | 色度竖向滤波 | 同 `[3:2]` |
| `[17:16]` | 横向双三次系数（`region0_xsu_bic_mode`） | 0 PRECISE、1 SPLINE、2 CATROM、3 MITCHELL |
| `[19:18]` | 竖向双三次系数（`region0_ysu_bic_mode`） | 同上 |

- 色度两个模式位只在色度放大（`cbcr_ysu_en`）或缩小（`cbcr_ysd_en`）时有效，其余情形按"不缩放"写。
- Esmart 的两个轴在硬件上都支持双三次（TRM 的 Scale 一节：横向与竖向算法都各有最近邻、双线性与双三次三档）
  [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1429-1436]。

## Cluster 窗口的 `WIN_CTRL1`

块内偏移 `+0x04`，复位值 0，位定义 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13721-13795]：

| 位 | 字段 | 取值 |
|---|---|---|
| `[13:12]` | 横向缩放模式（`win0_yrgb_hor_scl_mode`） | 0 不缩放、1 放大、2 缩小、3 不缩放 |
| `[15:14]` | 竖向缩放模式（`win0_yrgb_ver_scl_mode`） | 同上 |
| `[3:2]` | 横向放大的双三次系数（`win0_bic_coe_sel`） | 0 PRECISE、1 SPLINE、2 CATROM、3 MITCHELL |
| bit16 | 横向缩小的 "Bilinear2"（`win0_yrgb_hsd_mode`） | 0 Bilinear2 |
| bit17 | 保留 | — |
| bit18 | 竖向放大的 "Bilinear2"（`win0_yrgb_vsu_mode`） | 0 Bilinear2 |
| bit19 | 竖向缩小的 "Bilinear2"（`win0_yrgb_vsd_mode`） | 0 Bilinear2 |
| bit28 | 竖向隔 1 行取（`win0_yrgb_vsd_gt2`） | 竖向源高不小于目标高的 2 倍时置 1 |
| bit29 | 竖向隔 3 行取（`win0_yrgb_vsd_gt4`） | 竖向源高不小于目标高的 4 倍时置 1 |

- 横向放大没有滤波位：TRM 的 Scale 一节写 Cluster "In the horizontal direction: bilinear and bicubic / In the
  vertical direction: bilinear"，横向放大的双三次由硬件按 `[3:2]` 选的系数做，本驱动写 0
  [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1302-1305]。
- 三个 "Bilinear2" 位是放大/缩小的第二个双线性档，写 0 取双线性；本驱动不写这三个位里的任何值以外的取值。

## 两份参考实现的选择

| 参考 | 横向放大 | 竖向放大 | 缩小 | 双三次系数 |
|---|---|---|---|---|
| 主线（`linux-mainline-vop2`） | `VOP2_SCALE_UP_BIC` | `VOP2_SCALE_UP_BIL` | `VOP2_SCALE_DOWN_BIL` | Cluster 窗口跳过滤波位（硬件固定） |
| 厂商内核（`rockchip-kernel-vop2`） | RK3588 每个窗口 `hsu_filter_mode = VOP2_SCALE_UP_BIC` | `vsu_filter_mode = VOP2_SCALE_UP_BIL` | 两个缩小都是 `VOP2_SCALE_DOWN_BIL` | 每次写 `bic_coe_sel = 0` |

- 主线：`vop2_setup_scale` 里横向放大取 `VOP2_SCALE_UP_BIC`、竖向放大取 `VOP2_SCALE_UP_BIL`，其余取双线性
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:577-584]；窗口类别注释写
  "Cluster: bicubic for horizontal scale up, others use bilinear"
  [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:585-590]。
- 厂商内核：RK3588 的窗口表每个窗口都是横向放大双三次、竖向放大双线性、两个缩小双线性
  [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6047-6050]，写 `bic_coe_sel = 0`
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3665-3760]。
- 两份参考实现都不分拉伸质量：竖向放大在两边都是双线性，横向放大一直是双三次。本驱动只在拉伸质量 2 时用横向双三次，
  拉伸质量 1 时 Esmart 退回双线性（参考实现没有这一档，系统给叠加平面的取值见下）。

## 开发板现值

- 系统给叠加平面与层 0 的拉伸质量都是 2：`plane 0 layer 0 window CLUSTER2, field StretchQuality, value 2`
  （虚拟模式取证）；扩展模式两个源的桌面平面拉伸质量 2；第一个口叠加探针的层 1 在 CLUSTER3、1:1。
- 寄存器现值：ESMART0 块 `+0x30` = `0x00000000`（复位后没写过）；ESMART2 块 `+0x30` = `0x00000044`
  （固件写的：1:1、两个轴双线性）。两处的 `[19:16]` 都是 0。这两个读数说明本驱动的层 0 桌面写表只写低 8 位时，
  两个系数字段停在 0（PRECISE）。
- Cluster 的 `WIN_CTRL1` 没有开发板读数：`gpudiag vop2 -raw` 读到的 CLUSTER3 块在叠加探针运行时可核
  `[3:2]` 是否为 0（判据见 [testing.md](testing.md)）。

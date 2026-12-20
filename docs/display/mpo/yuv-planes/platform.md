# YUV 平面的平台事实

本文件写 Esmart 窗口读 YUV 的寄存器与位、四个 CSC 模式、色度抽样与地址的约束，以及 Windows 一侧的格式编号。
VOP2 的通用规则在[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)。

寄存器页号指 TRM 第二册第 7 章的 PDF 页，行号指本工作区的文字版
`ext-src/rk3588-trm/text/part2-ch07-vop.txt`。

## Esmart 窗口的 YUV 寄存器

Esmart 窗口的寄存器块内偏移与位（ESMART0 的块起点 `0x1800`）：

| 偏移 | 寄存器 | 本模块用到的位 | 复位值 |
|---|---|---|---|
| `+0x00` | `ESMART0_CTRL0` | 0 `yuv2rgb_en`、1 `rgb2yuv_en`、`[3:2]` `csc_mode`、4 `8bpp_lut_en`、31 `frm_resetn_en` | 0 |
| `+0x04` | `ESMART0_CTRL1` | 31 `ymir_en`、`[16:12]` `cbcr_rid`、`[8:4]` `yrgb_rid`、`[27:24]`、`[23:20]` 两路的 gather 数 | `0x0330B0AC` |
| `+0x08` | `ESMART0_AXI_CTRL` | 1 `axi_sel`（总线号）、2 `mmu_bypass` | 0 |
| `+0x10` | `ESMART0_REGION0_MST_CTL` | `[5:1]` `data_fmt`、14 `rb_swap`、16 `uv_swap`、17 `yuv_clip`、`[9:8]` `yrgb_gt2/gt4`、`[11:10]` `cbcr_gt2/gt4`、0 `mst_en` | 0 |
| `+0x14` | `ESMART0_REGION0_MST_YRGB` | 亮度平面扫描地址 | 0 |
| `+0x18` | `ESMART0_REGION0_MST_CBCR` | 色度平面扫描地址 | 0 |
| `+0x1C` | `ESMART0_REGION0_VIR` | `[15:0]` 亮度行距、`[31:16]` 色度行距，单位都是 32 位字 | 0 |
| `+0x20` | `ESMART0_REGION0_ACT_INFO` | `[28:16]` 源高减一、`[12:0]` 源宽减一 | 0 |
| `+0x24` | `ESMART0_REGION0_DSP_INFO` | `[28:16]` 目标高减一、`[12:0]` 目标宽减一 | 0 |
| `+0x28` | `ESMART0_REGION0_DSP_OFFSET` | `[28:16]` 竖偏移、`[12:0]` 横偏移 | 0 |
| `+0x30` | `ESMART0_REGION0_SCL_CTRL` | 见下面的缩放一节 | 0 |
| `+0x34` | `ESMART0_REGION0_SCL_FACTOR_YRGB` | `[15:0]` 横向因子、`[31:16]` 纵向因子 | `0x10001000` |
| `+0x38` | `ESMART0_REGION0_SCL_FACTOR_CBCR` | 同上，色度的一组 | `0x10001000` |
| `+0x3C` | `ESMART0_REGION0_SCL_OFFSET` | `[7:0]`、`[15:8]` 亮度横竖偏移；`[23:16]`、`[31:24]` 色度横竖偏移 | 0 |

- 各寄存器的位与复位值 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 954～960 页]。
  `CTRL0` 见 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:14891-14931]，`MST_CTL`、`MST_YRGB`、`MST_CBCR`、
  `VIR` 见 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15036-15194]，`SCL_CTRL`、两个因子与 `SCL_OFFSET` 见
  [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15249-15522]。
- 字段位置与主线的 Esmart 字段表逐项相同 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:349-391]。
- 开发板实测（`gpudiag vop2 -raw`，扩展模式静止段）：ESMART0 的块内 `0x00`～`0x3C` 依次为
  `0`、`0x0000B0A0`、`0`、`0`、`0`、`0`、`0`、`0`、`0`、`0`、`0`、`0`、`0`、`0x10001000`（`+0x34`）、
  `0x10001000`（`+0x38`）、`0`（`+0x3C`）。因此 `MST_CBCR`、`SCL_OFFSET` 的复位值都是 0，两个缩放因子的复位值是
  1.0（`0x1000` 一个轴）。ESMART2 是固件留下的 4K 帧缓冲窗口，`MST_YRGB` `0xE5D10000`、`ACT_INFO` 的源宽高
  `0x086F0EFF`（3840×2160），窗口关着。
- `CTRL1` 的开机值 `0x0000D0C0` 就是 ESMART2 的 `yrgb_rid` `0x0C`、`cbcr_rid` `0x0D`；ESMART0 的 `0x0000B0A0`
  是 `0x0A`/`0x0B`。
- ESMART0 的 `CTRL1` 读数 `0x0000B0A0` 与 TRM 的复位值 `0x0330B0AC` 的差在 `[3:2]` 两位与 `[27:20]` 的两路 gather 数，
  其余位相同。现有驱动不写 Esmart 窗口的 RGB 平面：第二个口的叠加窗口是 ESMART0，探针运行期间两次读数与静止时
  相同。这两处差异的来源未确认。

## CSC 模式

`CTRL0` 的 `[3:2]` 选矩阵，YUV 到 RGB 与 RGB 到 YUV 共用这四项：

| 值 | 模式 | 范围 |
|---|---|---|
| 0 | BT601_L | 限幅（16～235） |
| 1 | BT709_L | 限幅 |
| 2 | BT601_F | 全幅（0～255） |
| 3 | BT2020 | 只有限幅 |

- 手册写明 BT.2020 模式缺省为限幅、没有全幅选项
  [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1237-1243]，页脚为 PDF 第 804 页。
- RK3588 的窗口没有 13 位 CSC 与可编程系数：厂商内核在 10 位 CSC 下把 BT.709 全幅与 BT.2020 全幅退成 BT.601 全幅，
  只打一行调试 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3836-3876]；窗口表里既没有
  `WIN_FEATURE_Y2R_13BIT_DEPTH` 也没有 `csc_coeff_offset` [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6035-6400]。
- 一个窗口只有一个 `csc_mode` 字段，不能在两种 YUV 矩阵之间换算。主线按"输入 YUV、输出 RGB 做 Y2R，输入 RGB、输出 YCbCr
  做 R2Y，两边相同直通"选路径 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:669-733]。

## 格式码与 UV 交换

`MST_CTL` 的 `[5:1]` 是格式码。TRM 的取值表的 YUV 部分：`0x04` YUV420、`0x05` YUV422、`0x06` YUV444、`0x08` YVYU422、
`0x09` YVYU420、`0x0A` VYUY422、`0x0B` VYUY420、`0x14` YUV420_10B、`0x15` YUV422_10B、`0x16` YUV444_10B
[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15112-15147]（页脚 PDF 第 957 页）。

主线的换算：NV12 → `0x04`、NV16 → `0x05`、NV24 → `0x06`、`DRM_FORMAT_YUYV`（字节序 Y0 U Y1 V，即 DXGI 的 YUY2）→
`0x0A`，四者都置 UV 交换 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:172-219、:286-302]。TRM 的 Esmart
格式交换表（各格式的缺省交换）给 YUV 的 `uv_swap` 都是 1、`rb_swap` 都是 0
[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1391-1419]，页脚 PDF 第 807 页。

- bit17 `yuv_clip` 是在 YUV 转 RGB 之前把 Y 夹到 16～235、CbCr 夹到 16～239；主线写 0
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1194]。
- `[9:8]` 与 `[11:10]` 是亮度、色度的垂直隔行取样（源高不小于目标高 2 倍/4 倍时隔行取）。主线只给色度两档置位
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:617-646]；本驱动两组都写 0。

## 缩放

`SCL_CTRL` 的低 16 位每 4 位一组，格式相同：`[1:0]` 亮度横向模式、`[3:2]` 亮度横向滤波、`[5:4]` 亮度纵向模式、
`[7:6]` 亮度纵向滤波，`[9:8]`、`[11:10]`、`[13:12]`、`[15:14]` 是色度的同样四项
[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15249-15431]。模式 0 不缩放、1 放大、2 缩小；滤波 1 是双线性、2 是双三次。
1:1 时整字 `0x44`（两轴不缩放、双线性）。

- 两个因子都是 12 位或 16 位小数：放大 `((源 − 1) << 16) ÷ (目标 − 1)`，双线性缩小 `((源 − 1) << 12) ÷ (目标 − 1)`，
  1:1 写 0 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15433-15499]。
- 色度的一组按"色度源宽高 = 亮度源宽高 ÷ hsub、÷ vsub"另算模式与因子，目标宽高不变，滤波与亮度相同
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:617-646]。
- Esmart 的特征表写放大器是 1/8～8 倍 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1397]，与主线
  `vop2_setup_scale` 的倍率检查同口径；色度一组不另判倍率。
- Esmart 单窗口的最大输入与最大输出尺寸均为 4096×4320（厂商内核窗口表登记为 4096×7680，上下缩放上限均为 8 倍）
  [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:208]
  [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6291-6301、:6324-6334]；仅当输出宽度超过 4096 像素（8K 拼接）
  时才需要双窗口拼接 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1483-1498]。TRM 使用约束第 4 条（纵向缩放不超过
  2 倍）仅针对打包 `YUYV420`、`VYUY420` 格式，不适用于半平面 `NV12`（`YUV420` 格式码 `0x04`）
  [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1477-1478]。因此在 VP2 3840×2160@60 时序下，ESMART2 将 960×540
  的 NV12 平面放大 2 倍至 1920×1080（色度 480×270 放大 4 倍，总线 1 读通道 `0x0C`/`0x0D` 与 CLUSTER2 的 `0x02`/`0x03`
  互不冲突）满足硬件行缓冲、缩放倍率与时钟约束。

## 行距、色度地址与对齐

- `VIR` 的单位是 32 位字：`ceil(行距 ÷ 4)`。TRM 对 YUV 的亮度行距写 `ceil(vir_width ÷ 4)`，对打包格式同样
  [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15172-15194]。
- 色度地址照厂商内核 `vop2_plane_atomic_update`：色度起点加 `(源 x ÷ hsub) × 每样点字节数` 加
  `(源 y ÷ vsub) × 色度行距`；垂直翻转时再按 `色度行距 × (源高 − vsub) ÷ vsub` 移到要扫的最后一行
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:7865-7890]。打包格式没有色度平面，主线仍写 UV 的地址与行距，
  取值为分配首地址与 0。
- 对齐约束（Cluster 的约束表，第 11、12 条对线性 YUV 同样适用）：YUV420 的源 x、y 偏移要是 2 的倍数；YUV422 的源 x
  偏移要是 2 的倍数 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1357-1362]，页脚 PDF 第 806 页。
- 厂商内核在提交之前把 NV12 的源 x、y 与 NV16、YUYV 一类的源 x 向上取到 2 的倍数并打一行警告
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:7042-7130]；主线直接拒绝奇数源 x
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1134-1141]。

## 10 位

Esmart 收 `0x14`～`0x16` 三个紧凑 10 位格式（4 个样点占 5 字节），没有 16 位容器的格式
[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15142-15147]。Windows 的 10 位 YUV 是 16 位容器的 P010 与 P210，
窗口读不了，因此 P010 的平面拒绝。

## Windows 一侧的格式编号

| 名称 | 编号 | 用处 |
|---|---|---|
| `DXGI_FORMAT_NV12` | 103 | 分配用的 DXGI 格式；分配描述的四字符码是 `'NV12'`（`0x3231564E`） |
| `DXGI_FORMAT_YUY2` | 107 | 分配用的 DXGI 格式；`D3DDDIFMT_YUY2` 是 `0x32595559` [SDK: shared/d3dukmdt.h:836] |
| `DXGI_FORMAT_P010` | 104 | 只用于拒绝的原因；四字符码 `'P010'`（`0x30313050`） |
| AYUV | DXGI 100 | 没有分配描述，按"格式"一条拒 |

- 平面的颜色空间只有 `ColorSpaceType` 一个字段，第 3 版属性没有 YCbCr 标志 [SDK: shared/d3dukmdt.h:938-966]。
- YUV 的 YCbCr 标志在两处：1.2 的平面属性有 `YCbCrFlags`（限幅、BT.709、xvYCC），1.4 的呈现带 `ColorSpace`。
  两处都是用户态驱动的事，见 [D3D 用户态的叠加呈现](../../../d3d-umd/present/mpo-present/design.md)。

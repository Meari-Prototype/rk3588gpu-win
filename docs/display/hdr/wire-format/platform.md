# 线路格式输出的寄存器与外部事实

本文件写视频端口输出 YCbCr 时用到的寄存器字段，重点是 YCbCr 4:2:0：视频端口的输出模式与时钟分频、HDMI 控制器的
输入格式、PHY 的半速字符率，以及每一项在 Rockchip 厂商内核里的出处。物理含义与寄存器地址见
[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)、[HDMI 控制器](../../hdmi/controller/platform.md)与
[HDMI PHY 与锁相环](../../hdmi/phy-pll/platform.md)。

## 4:2:0 的写入序列

视频端口一次按 4:2:0 出图，要改的七处如下。RGB 与 YCbCr 4:4:4/4:2:2 的对应值见
[design.md › 规则](design.md#规则)的步骤表；切回 RGB 是同一张表写 RGB 的值。

表中的顺序是寄存器分组，不是写入的先后：编码或位深变化按换模式整次重做，点亮序列先按第 7 步锁 PHY，再写视频端口、
控制器（GRF 与 AVI）与链路计划，窗口随绑定写；写入顺序见 [design.md › 规则](design.md#规则)的步骤表。

| 顺序 | 位置 | 4:2:0 的值 | 依据 |
|---|---|---|---|
| 1 | 本 VP 的 `DSP_CTRL` `[3:0]` `OUT_MODE`、bit15 `POST_DSP_OUT_R2Y`、bit9/bit10 两位交换 | `OUT_MODE` = 0xE，R2Y = 1，两位交换 = 0 | EDK2 的 `ROCKCHIP_OUT_MODE_YUV420` = 14 `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/RockchipDisplayLib.h:71]`；`vop2_crtc_setup_output_mode` 把 YUV420 原样写进 `OUT_MODE` `[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:12182-12216]`；4:2:0 不做颜色顺序交换（`vop2_output_uv_swap` 只认 4:2:2 与 4:4:4 的 bus format）`[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:2964-3002]` |
| 2 | 本 VP 的 `DSP_CLK_CTRL`（VP 基址 + `0x0C`）`[1:0]` core 分频 | 1（log2(2)，core 分频 2）；RGB 是 2（log2(4)）。out 分频两档都是 0 | 4:2:0 时 `dclk = 像素时钟 ÷ 2`，core 仍是 `像素时钟 ÷ 4`，所以 core 分频由 4 变 2，最终写进寄存器的是 `ilog2(分频)` `[参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1588、:1653、:1700、:1791]`；厂商内核同一条分支 `[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:11441-11458]` |
| 3 | `DSP_IF_CTRL` 的本口 dclk/pixclk 分频 | 不变：端口 1 `[23:20]` = 0x6，端口 0 `[19:16]` 保持固件值 | 两个分频的比值与 dclk 的绝对频率无关，两档都写 dclk 分频 4、pixclk 分频 2（寄存器里是 `ilog2`：2 与 1）`[参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1598-1599]` |
| 4 | `OVL_CTRL`（`0x600`）的 bit(VP 号)、本 VP 的 `DSP_BG`、每个开着的窗口的 R2Y/CSC | 与 4:4:4/4:2:2 相同：OVL 位置 1、背景 `0x20010200`、窗口置 R2Y 与 CSC | [design.md › 规则](design.md#规则)第 2～4 笔 |
| 5 | VO GRF 的 `CON3`（端口 0）/ `CON6`（端口 1）`[3:0]` 与 `[7:4]` | `[3:0]` = 3；`[7:4]` = 0（8 位）或 6（10 位） | `rk3588_set_color_format`：`UYYVYY8_0_5X24`/`UYYVYY10_0_5X30` 写 `RK3588_YUV420` = 3，位深按 8/10 位写 0/6，端口 0 在 `CON3`、端口 1 在 `CON6`，hiword 写 `[参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2013-2053]` |
| 6 | AVI 数据字节 1 的 `[6:5]` `Y1:Y0` | 11（4:2:0），加 underscan 2 后整字节是 `0x62` | `hdmi_bus_fmt_is_yuv420` 为真时 `frame.colorspace = HDMI_COLORSPACE_YUV420` `[参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1572-1577]`；字节位置见[HDMI 控制器 › platform.md](../../hdmi/controller/platform.md) |
| 7 | 本口 PHY 的锁相环与 lane 相 | 按半速字符率取档：8 位 = 像素时钟 × 5、10 位 = 像素时钟 × 6.25（kHz 码率） | 厂商 glue 在 4:2:0 时把 `tmdsclk` 除以 2，`tmds_char_rate = tmdsclk × 1000`；`bpc` 在 10 位且不是 4:2:2 时写 10，其余写 8 `[参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2661-2663、:2694-2706]`；PHY 驱动用这个字符率查 TMDS 锁相环表（`rk_hdptx_tmds_ropll_cmn_config`）并按码率选 lane 相（`rk_hdptx_tmds_ropll_mode_config`）`[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1390-1459、:1483-1503、:1872-1884]` |

- 第 1 步的 0xE 与 EDK2 的 `ROCKCHIP_OUT_MODE_YUV420` = 14 同值；本项目只写 `[3:0]`，不与 standby、P2I、
  隔行与抖动位混在一笔里。
- 第 2 步的 core 分频是 4:2:0 唯一改动的 VOP2 分频。`dclk_vop` 的时钟源仍是 HDMI PHY 的像素时钟（端口 1 是
  `CLKSEL_CON112` 的 `[10:9]` = 2），所以 PHY 的锁相环按半速重新锁定后，dclk 自动减半，不改 CRU 的时钟源。
- 第 3 步不变的理由：分频字段只决定 dclk 与接口像素时钟的比值。4:2:0 的 dclk 与接口时钟一起减半，比值不变，
  两个字段的值与 RGB 相同。
- 第 7 步用的这几个码率都是锁相环表的表项：1080p60 4:2:0 8 位 = 742 500 kHz（`mdiv` 124、`sdiv` 7）、
  10 位 = 928 125 kHz（`mdiv` 155、`sdiv` 7）；4K60 4:2:0 8 位 = 2 970 000 kHz
  `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/PhyRockchipSamsungHdptxHdmi.c:662-705]`。
  半速不需要改这张表。
- 4:2:0 的锁相环表项只有 8 位与 10 位两档。目标记录里的 12 位 4:2:0 不输出：实际线路位深由输出位深策略
  （`DSP-CLR`）夹到 8 或 10，`RkgDispCalcWireY420PhyRateKhz` 对 12 位算出的 1 113 750 kHz 不在表里，也不会被调用。
- 诊断查询（`RkgDispLinkQuery`）的 `TmdsRateKhz` 先把字符率截成整数（10 位 1080p60 是 92 812 kHz）再乘 10，
  得 928 120 kHz；PHY 重锁定用先乘后除的 928 125 kHz（表项），两者差 5 kHz。查询值只作读数，不参与锁相环。
- HDMI 控制器的输入格式就是第 5 步的 VO GRF 字段：控制器按 `[3:0]` 的编码与 `[7:4]` 的位深接收视频端口的像素流。
  厂商 glue 另把 bus format 的宽度交给 PHY 的 `phy_set_bus_width`，但 PHY 驱动把它当 TMDS 字符率的旧接口用
  （`phy_get_bus_width` 乘 100 得到字符率），不另写寄存器 `[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1872-1884]`。
  本项目不经过那一路：字符率直接由第 7 步的码率给 PHY。
- 链路计划按 4:2:0 的字符率算：8 位 1080p60 是 74 250 kHz、4K60 是 297 000 kHz，都在 340 MHz 以下，不开扰码；
  10 位 4K60 是 371 250 kHz，要两端开扰码、lane 走 1/40 档。
- 切回 RGB 同样按换模式整次重做：第 1、5、6 步写 RGB 的值，第 2 步 core 分频回 2，第 7 步按全速字符率锁 PHY；
  第 3 步本来就没改，不用还原。读回的位置分四处：VP 级四笔（`dsp_ctrl`、`ovl_ctrl`、`dsp_bg`、`dsp_clk_ctrl`）由
  `RkgDispVpLightUp` 的读回行写出；GRF 编码与位深由控制器配置的日志带读回；AVI 由控制器配置的日志写出写进去的
  字节与校验和（AVI 寄存器不读回）；PHY 以 GRF STATUS 的
  `phy_clk_rdy` 与 `pll_lock_done` 锁定状态为准（`RkgDispHdptxPhyCmnInit` 与 `RkgDispHdptxPhyLaneInit` 的日志），
  不读 PHY 的寄存器。

## 访问范围与读挂死的偏移

- 本序列不增加任何 HDMI 控制器的偏移：编码与位深在 VO GRF 的 `CON3`/`CON6`，AVI 用已有的五个字。控制器窗里
  读取后会使总线停止响应的 `0x40`、`0x148`、`0x804` 一个都不读，端口 0 的白名单也不变。
  （见 [HDMI 控制器](../../hdmi/controller/README.md)）
- VOP2 侧用的 `DSP_CTRL`、`DSP_CLK_CTRL`、`OVL_CTRL`、`DSP_BG` 与窗口块都是点亮与线路格式切换已经访问的偏移；
  PHY 侧沿用现有的锁相环与 lane 计划，没有新偏移。
- 端口 0 的 VOP2 字段不在 hdmi0 的控制器白名单里：白名单只管控制器窗，VO GRF 与 VOP2 主窗按现有的读改写规则写。

## 依据来源

- 厂商内核对 4:2:0 的三处判断：输出模式与 bus format
  （`dw_hdmi_qp-rockchip.c` 的 `dw_hdmi_rockchip_select_output`，`:2467-2474`）、VO GRF 的颜色格式与位深
  （`rk3588_set_color_format`，`:2013-2053`）、PHY 的半速字符率与 bpc（`:2661-2663`、`:2694-2706`）。
- 视频端口与时钟分频：主线 `rockchip_vop2_reg.c` 的 `rk3588_calc_cru_cfg`（`:1566-1636`）与
  `rk3588_set_intf_mux`（`:1688-1793`），厂商 `rockchip_drm_vop2.c` 的 `vop2_set_clk_rate`（`:11441-11458`）
  与 `vop2_crtc_setup_output_mode`（`:12182-12216`）同序同值。
- PHY 侧：`phy-rockchip-samsung-hdptx.c` 的 `rk_hdptx_tmds_ropll_cmn_config`（`:1390-1459`，按字符率查
  TMDS 锁相环表）与 `rk_hdptx_tmds_ropll_mode_config`（`:1483-1503`，按码率选 lane 相），以及
  `rk_hdptx_phy_power_on` 的字符率回读（`:1872-1884`）；表项的数值来自 EDK2
  `PhyRockchipSamsungHdptxHdmi.c` 的 `ROPLL_TMDS_CONFIG` 表。
- 厂商内核是 GPL-2.0，只作事实依据；本项目的写清单是自己写的纯函数。

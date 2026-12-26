---
id: DPA-OUT-HDR
title: DP 线路格式与 HDR 信令
paths:
  - driver/dispout_dp.h
  - driver/dispout_dp.c
  - driver/dispout_dptgt.c
  - driver/dispout_vidpn.c
  - driver/dispout_state.h
  - test/hosttest_dp.c
  - test/hosttest_disp.c
  - test/hosttest_mpo.c
  - test/disp/mpo_cluster.c
  - test/dp_wire_ref.py
---
# DP 线路格式与 HDR 信令

YCbCr 4:4:4、4:2:2、4:2:0 与 10 位输出，VSC SDP 色度信息与 HDR 静态元数据 SDP。

- 文档状态：现状。

## 职责

- 负责：DP 输出的线路格式（编码与位深的取值、目标 2 的模式表按哪些条件报哪一种编码、视频端口的 dclk 与分频）、DP 控制器的视频参数与 MSA、VSC SDP（组 1），以及 HDR 输出时的色彩空间切换与 HDR 静态元数据 SDP（组 2）。
- 不负责：AUX 通道与链路训练（[DP 控制器与链路训练](../controller/README.md)）；模式表怎么报告给系统、换模式的七步与子设备的电源请求（[显示目标接入](../target/README.md)）；EDID 的位深与编码位（[EDID 读取与解析](../../../display/monitors/edid/README.md)）；时序提交的校验（[时序提交](../../../display/topology/set-timings/README.md)）；音频的 SDP（[DP 音频](../audio/README.md)）。

## 现状

1. DP 控制器按编码与位深写视频：`RkgDpCalcVideoFormat` 把编码与位深换成 `VSAMPLE_CTRL` 的映射号与每像素位数，`RkgDpCalcVideo` 按它算 MSA 的 MISC0、MISC1、每 TU 平均字节数、初始阈值与行消隐的链路符号数，`RkgDpVideoEnable` 依次写入并打开视频流。编码取 RGB、YCbCr 4:4:4、4:2:2、4:2:0，位深取 8 位与 10 位；其余组合在开视频流时拒绝并写出取值。
2. VSC SDP：`RkgDpCalcVscSdp` 计算 9 个字（头 `00 07 05 13`，DB16 是像素编码与色度，DB17 是每分量位数与动态范围位），`RkgDpVideoEnable` 在开视频流之后写组 1、只在竖消隐发；时序的 `Vsc` 为 0 时清组 1 在两个控制寄存器里的使能位。色度与动态范围按编码取（RGB 用缺省色度与 VESA，YCbCr 用 BT.709 与 CTA）；HDR 的 BT.2020 色度由时序的 `Colorimetry` 传入，点亮时按输出色彩空间填这一项。
3. 对端能力：`RkgDpDetect` 在 DPCD 版本不低于 1.3 时读 `0x2210` 的一字节，`RkgDpCalcVscOk` 按 bit3 定 `VscOk`；读失败按不支持处理并写一行。`Vsc` 为 1 而对端不支持时 `RkgDpVideoEnable` 按不发处理，MSA 的 VSC 位与组 1 一起不置，并写一行。
4. 带宽：`RkgDpLinkTrain` 按"像素时钟 × 每像素位数 ÷ 8"判，每像素位数取自编码与位深（RGB 8 位 24、4:2:2 8 位 16、4:2:0 8 位 12）。
5. 目标 2 的模式表按 DP 的规则报线路格式位（`RkgDispCalcDpWireFormat`：EDID 1.4 的编码集合与位深上限、4:2:0 的 VSC 与开关、链路带宽逐编码判，见 [显示目标接入](../target/design.md#DPA-OUT-TGT-MODE%20模式表)），不再借 HDMI 的 TMDS 字符率与 PHY 锁相环表。换模式、子设备 D0 与恢复都按系统选中的编码与位深调控制器（4:2:0 或 HDR 且对端支持 VSC 色度扩展时发 VSC SDP），视频端口也按同一编码输出。
6. 视频端口（VP0）按编码与位深输出四项：`DSP_CTRL` 整字（`OUT_MODE` 4:2:2 取 DP 的 S888_DUMMY `0xC`、4:2:0 取 `0xE`、4:4:4 与 RGB 取 `0xF`；R2Y 给三种 YCbCr；两位交换只给 4:4:4；预降位抖动只给 RGB 8 位）、`DSP_CLK_CTRL` 的 core 与 out 分频、`OVL_CTRL` 的本 VP 位与 `DSP_BG`（YCbCr 时背景写 `0x20010200`）。CLUSTER0 的窗口表按编码并入 `WIN_CTRL0` 的 R2Y（bit9）与 CSC（`[11:10]`：`G22_P709` 是 BT.709 limited、`G2084_P2020` 是 BT.2020，RGB 时两位清 0）：点亮在送过扫描地址时写一次，翻页每帧写同一张表时按目标 2 记录的编码与色彩空间再并一次（两处同一份规则），先提交模式、后送扫描地址时首帧翻页的这张表已经写对。同一条时序而编码或位深变了也按换模式处理。点亮时按记录的输出色彩空间定 VSC 与色度：色彩空间为 12 时必须发 VSC（对端不支持 VSC 色度扩展时按不发处理），色度按编码取 `BT2020_RGB` 或 `BT2020_YCC`。开流之后写组 2 的 HDR 静态元数据 SDP（9 个字，头 `00 87 1D 4C`）：帧取该源待写槽的元数据，没有时按缺省帧（EOTF 2、描述符类型 1、其余 0）；对端不支持 VSC 色度扩展时照样写这一帧，并另写一行说明 BT.2020 的色度没有告诉显示器。翻页送来的元数据变化只重写组 2：热插拔线程每一拍按待写序号判，序号为 0、与已写或已试的相同时不写；写失败记"已试"，同一序号不再每拍重试；控制器没上电时不写、不记"已试"，下一拍重试，守卫的 `W` 行按序号只写一次、之后的跳过只计数（写成时补一行 `I` 带次数）。色彩空间在 0 与 12 之间变了按换模式整次重做同一模式；色彩空间回 0 或目标 2 没点亮时停掉组 2，序号一并清 0。读控制器是否上电只取 `RkgDp.Lock`，不与 `Disp->Lock` 嵌套。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_dp.h` | `RkgDpCalcVideoFormat`（编码与位深换映射号与每像素位数）、`RkgDpCalcVideo`（MSA 的 MISC、每 TU 字节数、初始阈值、行消隐的链路符号数）、`RkgDpCalcVscSdp`、`RkgDpCalcVscColorimetry`、`RkgDpCalcVscCtaRange`、`RkgDpCalcVscOk`；`RKG_DP_TIMING` 的 `Encoding`、`Bpc`、`Vsc`、`Colorimetry` 四项与 `RkgDpCalcTimingFormatDefault`；HDR 的 `RkgDpCalcCsHdr`、`RkgDpCalcCsRedo`、`RkgDpCalcCsSwitched`、`RkgDpCalcHdrSdp` 与 `RKG_DP.HdrSdpOn` |
| `driver/dispout_dp.c` | `RkgDpDetect`（读 DPCD `0x2210`）、`RkgDpLinkTrain`（按每像素位数判带宽与降速）、`RkgDpVideoEnable`（写视频参数、组 1 的 VSC SDP）、`RkgDpHdrSdpSet` 与 `RkgDpHdrSdpOff`（组 2） |
| `driver/dispout_dptgt.c` | `RkgDispDpSetMode` 与 `RkgDispDpPowerRequest` 传给训练与开流的线路格式（取目标 2 记录的编码、位深与输出色彩空间，4:2:0 时按一半的 dclk 设 V0PLL）；`RkgDispDpTimingFormat`（VSC 与色度）、`RkgDispDpHdrSdpApply` 与 `RkgDispDpHdrTick`（组 2 的写与每一拍的重写） |
| `driver/dispout_vidpn.c` | 换模式比较里输出色彩空间的一支（`RkgDpCalcCsRedo`）与切换结论的日志（`RkgDispHdrCsNote` 对目标 2 写 `switched` 或 `deferred to the next lightup`） |
| `driver/dispout_state.h` | `RKG_DISP_DP_WIRE`（点亮时的编码、位深与输出色彩空间）与 `RKG_DISP_DP_HDR`（组 2 的已写与已试序号） |
| `test/hosttest_dp.c` | `DPA-OUT-HDR` 组：映射与 `VsampleCtrl` 八种、MSA 的 MISC 九种、每 TU 字节数与初始阈值八行、VSC SDP 六种、`RkgDpCalcVscOk` 与对端能力的每一版与每一位 |
| `test/hosttest_disp.c` | `DPA-OUT-HDR` 组：组 2 的三条真实帧与 SDP 载荷、色彩空间切换、元数据重写的四种序号；另一组是目标 2 的线路格式位与视频端口的 dclk |
| `test/hosttest_mpo.c`、`test/disp/mpo_cluster.c` | （程序 `hosttest_mpo` 的骨架与本模块那一节 `TestDpHdrDesk` 所在的文件）目标 2 的 CLUSTER0 桌面窗口表（按编码与输出色彩空间并入 R2Y 与 CSC）与两个 HDMI 口的写表 |
| `test/dp_wire_ref.py` | 上面各组的期望值的参考模型：映射、MISC、TU、VSC SDP、视频端口的 dclk 与 VP0 的 `DSP_CTRL`、`DSP_CLK_CTRL` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Type-C 与交替模式](../../typec/README.md)（`DPA-TC`）、[HDMI 输出通路](../../../display/hdmi/README.md)（`DSP-HDMI`）、[显示器管理](../../../display/monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [testing.md](testing.md)：本模块的源码范围与验证判据表。

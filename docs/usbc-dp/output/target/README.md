---
id: DPA-OUT-TGT
title: 显示目标接入
paths:
  - driver/dispout_dpconn.c
  - driver/dispout_dp.h
  - driver/dispout_dptgt.c
  - driver/dispout_core.c
  - driver/dispout_regs.h
  - driver/device.c
  - driver/dispout_vidpn.c
  - driver/dispout_child.c
  - driver/dispout_calc.c
  - driver/dispout.h
  - driver/dispout_hpd.c
  - driver/dispout_flip.c
  - driver/dispout_irq.c
  - driver/dispout_mpo.c
  - driver/dispout_cursor.c
  - driver/dispout_color.c
  - driver/dispout_post.c
  - driver/qai.c
---
# 显示目标接入

作为 GPU 内核驱动的第三个显示目标：视频端口绑定、按链路带宽过滤模式、热插拔上报、蓝屏画面与停机交回时的处理。

- 文档状态：已实现，开发板上通过缺省配置点亮、换模式、显示器关开与插拔时第二个口保持画面（开发板实测，见 [testing.md](testing.md) 的验证记录）；源连接目标 2 时的叠加层与复制尺寸、目标 2 进出已提交拓扑两项还没有上板记录。

## 职责

- 负责：目标 2（子设备 UID 2、`D3DKMDT_VOT_DISPLAYPORT_EXTERNAL`）与源 2 的报告；开关 `DpPort`。目标 2 可以单独由源 2 驱动，也可以进入复制路径（源 0 或源 1 同时接目标 2），推荐拓扑在它接着时把源 2 → 目标 2 排在两条 HDMI 路径之后。
- 负责：绑定连接器驱动的接口，接收 DP 事件，在热插拔线程里处置接上与拔出，向系统报告连接状态。
- 负责：目标 2 的模式表：按链路带宽、VP0 的尺寸、DP 的时序限制与像素时钟可得性过滤。
- 负责：VP0 的像素时钟（V0PLL 与 `dclk_vop0`）、时序、接口位（`DSP_IF_EN` 的 DP0 字段、`DSP_IF_POL`）、CLUSTER0 桌面窗口与 VP0 的混合槽；换模式与点亮的顺序。
- 负责：目标 2 在开机接管、蓝屏画面、停机交回与停止设备时的规则，以及与两个 HDMI 目标的共存规则。
- 不负责：DP 控制器、AUX、链路训练与视频参数，归 [DP 控制器与链路训练](../controller/README.md)（`DPA-OUT-CTRL`）。
- 不负责：EDID 的解析、模式表的排序与去重，沿用 [EDID 读取与解析](../../../display/monitors/edid/README.md)（`DSP-MON-EDID`）与 [VidPn 与模式枚举](../../../display/topology/vidpn/README.md)（`DSP-TOP-VIDPN`）的纯函数。
- 不负责：蓝屏画面的写入、停机交回的选口与第二段可扫描内存的容量，归各自的模块（见 [design.md](design.md#DPA-OUT-TGT-BOOT%20开机、蓝屏与停机交回)）。
- 不负责：两个 HDMI 口的槽区间与图层池的改动，归[图层池与槽位规划](../../../display/mpo/layer-pool/README.md)（`DSP-MPO-POOL`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 子设备与连接状态 | `DPA-OUT-TGT-CHILD` | UID 2 的三个子设备查询、子设备电源 | `driver/dispout_child.c` |
| 热插拔 | `DPA-OUT-TGT-HPD` | 接口绑定、事件、接上与拔出的处置、链路守护的触发 | `driver/dispout_dptgt.c`、`driver/dispout_hpd.c` |
| 模式表 | `DPA-OUT-TGT-MODE` | DP 的过滤条件与目标 2 的模式表 | `driver/dispout_vidpn.c`、`driver/dispout_calc.c` |
| 换模式与点亮 | `DPA-OUT-TGT-SET` | V0PLL、VP0、CLUSTER0、接口位、槽位与点亮顺序 | `driver/dispout_dptgt.c`、`driver/dispout_vop2.c` |
| 扫描与中断 | `DPA-OUT-TGT-SCAN` | 源 2 的翻页、VP0 的帧开始中断 | `driver/dispout_flip.c`、`driver/dispout_irq.c` |
| 开机、蓝屏与停机交回 | `DPA-OUT-TGT-BOOT` | 固件留下的 DP0 接口位、蓝屏与停机时目标 2 的处理 | `driver/dispout_post.c`、`driver/dispout_core.c` |

## 代码位置

本模块有一部分代码：三个显示源与三个目标、`PortMask` 的 bit2、开关 `DpPort`、子设备 UID 2 的三个查询、目标 2 在 VidPn 里的判定（断开时模式集为空、含它的路径不支持）已写成并编进 GPU 内核驱动，没有在开发板上运行过。`driver/dispout_dpconn.c` 与 `driver/dispout_dp.h` 的接口绑定已写成，调用方是 `driver/dispout_dptgt.c` 与 `driver/dispout_core.c` 的启动设备；`driver/dispout_regs.h`、`driver/device.c` 与 `driver/dispout_core.c` 已按基址识别并映射 DP0 的寄存器窗口，把它连同 CRU、PMU1 交给 DP 控制器（`RkgDpInit`、`RkgDpAttach`），`_CRS` 里没有这一块时启动日志写一行、目标 2 保持断开，两个 HDMI 口仍然正常。目标 2 的模式表已写成：V0PLL 选频（`RkgDispCalcV0pllPick`）与 DP 的判据（`RkgDispCalcDpModeOk`、`RkgDispCalcDpModes`）是纯函数，`RkgDispDpModeTable` 按 DPCD 与连接器给出通道数和速率建表（`driver/dispout_vidpn.c`）。目标 2 的热插拔处置已写成：热插拔线程每拍查一次连接器快照，接上时上电、读 DPCD 与 EDID、建模式表并报告连接，断开时关输出、清缓存并报告断开。目标 2 的换模式与点亮已写成：`driver/dispout_dptgt.c` 的 `RkgDispDpSetMode` 按七步关流、设时钟（`RkgDispDpSetClock`，V0PLL 与 `dclk_vop0`）、写 VP0 的时序与接口位、CLUSTER0 的窗口、提交、训练链路并打开视频流；写序列与"与当前相同时不重写"的判定是纯函数（`driver/dispout_regs.h` 的 `RkgDispCalcDpClkWrites`、`RkgDispCalcDpClkSame`）。链路守护也在热插拔线程里：每拍按纯函数 `RkgDispCalcDpWatchDue` 判要不要调 `RkgDpWatch`（训练通过后每 1 s、IRQ_HPD 立即）。UID 2 的子设备电源走 `RkgDispDpPowerRequest`（D3 关流与输出、VP0 待机；D0 重训并开流），停止设备与适配器离开 D0 由 `RkgDispDpOutputStop` 收尾（关输出并给控制器下电，不写 DPCD D3、不发 AUX；回到 D0 不自动重新点亮）。以下几项都没有在开发板上运行过。下表是设计确定的代码位置。

| 文件 | 内容 |
|---|---|
| `driver/dispout_dpconn.c`、`driver/dispout_dp.h` | 与连接器驱动的绑定：设备接口的到达通知、打开设备并取接口表、事件回调（置事件唤醒热插拔线程）、目标设备的移除通知与重新绑定、状态快照的查询 |
| `driver/dispout_dptgt.c` | 目标 2 的热插拔处置（接上、断开、重连、IRQ_HPD 的记录）、链路守护的触发与断开处置；换模式与点亮、子设备电源请求、停止设备的关输出 |
| `driver/dispout_core.c` | 开关 `DpPort` 的读取与启动日志、`PortMask` 的 bit2、源数（`RkgDispCounts` 经 `RkgDispCalcSourceCount`）、DP0 窗口的映射与交付 |
| `driver/dispout_child.c` | 子设备 UID 2 的三个查询与电源请求（D3 关输出、D0 重训开流，交 `RkgDispDpPowerRequest`）；`RkgDispChildName` |
| `driver/dispout_vidpn.c` | 目标 2 的 VidPn 判定：断开时模式集为空，含目标 2 的路径判不支持，原因行只写一次；推荐拓扑的第三条路径；复制里含目标 2 时两条目标模式的核对；提交、可见性与复制枚举按已报告源与目标范围执行 |
| `driver/dispout_calc.c` | 纯函数：已报告源区间（`RkgDispCalcSourceRange`）、DP 模式过滤、V0PLL 参数、槽位划分、推荐路径（`RkgDispCalcRecommendPaths`）与复制里含目标 2 时的目标模式核对（`RkgDispCalcCloneDpModeSame`） |
| `driver/dispout.h`、`driver/dispout_regs.h` | 源与目标数、已报告源数与目标有效性的内联查询（`RkgDispSourceCount`、`RkgDispTargetValid`）、`PortMask` bit2（常量 `RKG_DISP_TGT_BIT_DP` 在 `driver/dispout_calc.h`）、开关 `DpPort`、VP0 与 CLUSTER0 的偏移、`DSP_IF_EN` 的 DP0 字段；DP0 窗口的识别（`RkgDispCalcDpWinFromRes`）、DP 的状态与连接器绑定（`RKG_DP`、`RKG_DPCONN`） |
| `driver/dispout_child.c`、`dispout_hpd.c`、`dispout_flip.c`、`dispout_irq.c`、`dispout_mpo.c`、`dispout_cursor.c`、`dispout_color.c`、`dispout_post.c`、`dispout_core.c`、`dispout_vidpn.c`、`dispout_calc.c`、`qai.c` | 现有显示代码中接入目标 2 的分支与 `DpPort` 为 0 时的源/目标范围守卫；`dispout_core.c` 另有 DP0 窗口的映射与交付；`dispout_calc.c` 有子设备表、源数与目标 2 可用性的纯函数 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Type-C 与交替模式](../../typec/README.md)（`DPA-TC`）、[HDMI 输出通路](../../../display/hdmi/README.md)（`DSP-HDMI`）、[显示器管理](../../../display/monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：目标 2 的概况、子设备、热插拔、模式表、换模式顺序与槽位、扫描、开机与停机、共存规则、设计选择。
- [platform.md](platform.md)：可用的视频端口、接口位、像素时钟、窗口与混合槽、固件交给系统时的状态。
- [reference.md](reference.md)：驱动日志行、0xE03 末尾 DP 块的字段与 `gpudiag disp` 的读法、注册表开关。
- [testing.md](testing.md)：单元测试的测试程序、节、项数与覆盖，开发板测试的日志确认次序与验证记录。

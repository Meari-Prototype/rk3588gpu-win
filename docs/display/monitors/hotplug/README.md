---
id: DSP-MON-HPD
title: 热插拔
paths:
  - driver/dispout_hpd.c
  - driver/dispout_hpd.h
  - driver/dispout_calc.h
  - driver/dispout_calc_decls.h
  - driver/dispout_mode.c
  - driver/dispout_calc.c
  - driver/dispout_core.c
  - test/hosttest_disp.c
---
# 热插拔

本模块检测两个口的热插拔，把连接态报告给系统；第二个口在稳定态变化时点亮或关掉输出，第一个口只上报连接态并重读 EDID。同一条线程每秒守护一次显示器侧的 SCDC，并处理两个口相互独立的测试开关。`PortMask` 含 bit2（DP 目标）时，同一条线程每拍还查一次连接器驱动的状态快照，目标 2 的接上、断开与重连归[显示目标接入](../../../usbc-dp/output/target/README.md)（`DPA-OUT-TGT-HPD`），本模块只提供线程与节拍。

## 职责

- 负责：每 250 ms 读一次 `SYS_GRF` 的 HPD 位并去抖；第二个口接上、拔掉的硬件处置与 `DxgkCbIndicateChildStatus`；拔掉时清第二个口的 EDID 缓存；第一个口的采样、模拟拔掉、接上与拔掉的处置；每秒守护显示器 SCDC；0xE03 的连接掩码与序号；两个口的状态变化处置之前给登记了显示口变化用途的 CPU 事件置位一次（虚拟显示器的连接检测据此不等 2 s 轮询，见 [CPU 事件](../../../kmd/uapi/cpu-event/README.md)）；`HdmiTestMask` 与 `EdidTestPort1` 两个测试开关。
- 不负责：点亮、换模式与关输出的寄存器序列，归[模式设置](../../topology/mode-set/README.md)（`DSP-TOP-MODE`）与 [HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）；EDID 的读取与解析归 [EDID 读取与解析](../edid/README.md)（`DSP-MON-EDID`）；显示器 D3 时的停输出与恢复归[显示器电源](../monitor-power/README.md)（`DSP-MON-MPWR`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 轮询与去抖 | `DSP-MON-HPD-POLL` | 轮询线程、采样与去抖、第二个口稳定态变化时的接上与关输出、上报 | `driver/dispout_hpd.c` 的 `RkgDispHpdThread`、`RkgDispHpdChange`、`RkgDispHpdIndicate`；`driver/dispout_hpd.h` 的 `RkgDispHpdDebStepN`、`RkgDispCalcHpdPulseStep`；`driver/dispout_mode.c` 的 `RkgDispPort1Connect`、`RkgDispPort1EdidRead` |
| 第一个口的插拔 | `DSP-MON-HPD-PORT0` | 开机初值、端口 0 的计数去抖、模拟拔掉、翻转之后的处置 | `driver/dispout_hpd.c` 的 `RkgDispHpdChangePort0`、`RkgDispHpdStart`；`driver/dispout_mode.c` 的 `RkgDispPort0Hotplug`；`driver/dispout_calc.c` 的 `RkgDispCalcHpdPorts`、`RkgDispCalcPort0Reported`、`RkgDispCalcPort0Sample`、`RkgDispCalcPort0HpdSteps` |
| SCDC 守护 | `DSP-MON-HPD-WATCH` | 每 1 s 读显示器的 `0x20`、`0x21`、`0x40`，判健康，必要时重写显示器两位 | `driver/dispout_hpd.c` 的 `RkgDispHpdScdcWatch`；`driver/dispout_calc.c` 的 `RkgDispCalcScdcWatchStep`、`RkgDispCalcScdcWatchHealth`、`RkgDispCalcScdcGraceStart`、`RkgDispCalcScdcGraceActive` |
| 测试开关 | `DSP-MON-HPD-TEST` | `HdmiTestMask` 的 bit0、bit1、bit9、bit10、bit11 与 `EdidTestPort1` | `driver/dispout_hpd.c` 的 `RkgDispHpdRefreshTestMask`、`RkgDispHpdTestMask`、`RkgDispHpdTestClearSinkScdc`、`RkgDispHpdApplyEdidTest`；`driver/dispout_calc.c` 的 `RkgDispCalcHpdMasked`、`RkgDispCalcTestBitRising`、`RkgDispCalcEdidTestAccept` |
| 连接态查询 | `DSP-MON-HPD-CONN` | 0xE03 的连接掩码与序号、`HpdForceMask` | `driver/dispout_hpd.c` 的 `RkgDispHpdQueryConn`；`driver/dispout_calc.c` 的 `RkgDispCalcConnMask`、`RkgDispCalcConnStep`、`RkgDispCalcConnSeqOf` |
| 每口的结论行 | `DSP-MON-HPD` | 接上、提交、换模式、第二个口补绑与提交在 Apply 之前失败之后写一行就绪或停在的步骤；字段经 0xE0E 随时读回 | `driver/dispout_vidpn.c` 的 `RkgDispPortReadyNote`、`RkgDispPortsStateFill`；`driver/dispout_calc.c` 的 `RkgDispCalcReadyLine`、`RkgDispCalcReadyStepName`；`tools/gpudiag.ps1` 的 `ports` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_hpd.c` | 轮询线程（含目标 2 的唤醒事件与每拍一次的 DP 处置调用）、两个口的变化处置、SCDC 守护、测试开关、起停、0xE03 的连接态 |
| `driver/dispout_hpd.h` | 去抖状态机、计数去抖、守护与测试开关的结构与常量；纯函数的原型在生成的 `driver/dispout_calc_decls.h`（由 `driver/dispout_calc.h` 包含） |
| `driver/dispout_mode.c` | `RkgDispPort0Hotplug` 与第一个口的接上处置 |
| `driver/dispout_calc.c` | 第一个口与守护的纯函数、0xE03 掩码与序号、开关的掩码与上升沿 |
| `driver/dispout_core.c` | `RkgDispStart` 末尾起线程、`RkgDispDestroy` 开头停线程 |
| `test/hosttest_disp.c` | DSP-MON-HPD、DSP-MON-HPD、D62、D63、D64、D68、DSP-MON-HPD 各组 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[受保护内容](../../protected/README.md)（`DSP-PROT`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）、[虚拟显示器驱动](../../../virtual-display/driver/README.md)（`VDP-DRV`）
<!-- docs-tree:deps:end -->

## 排障

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 驱动重启或模拟拔线之后，第二个口每 5～13 s 循环一次：`hdmi1 status change: … -> connected 0`，接着 `-> connected 1`、`port 1 commit: requested 1920x1080` | 显示器的 SCDC `0x20` 停在“扰码开、1/40”：上一次关输出在撤回 VP1 之后才关链路，时钟守卫不放行，扰码没关成；新驱动按“关”起步，1080p60 点亮写 `scrambler state is already off: nothing written`，不清显示器。显示器按扰码解一个不扰码的 1080p60 信号，解不出就掉 HPD | 关输出那一拍之前有没有 `link off` 行、有没有 `cmu_status has clock off bits`；点亮那一拍的 `link set` 行写没写 `-> 0x00` | 关停表第一步关链路（撤回 VP1 之前）；第二个口从“未知”起步，接上之后的第一次点亮按缓存里的 EDID：显示器声明 SCDC 时链路设置关源端扰码并写 `0x20` = 0。临时办法：再请求一次 4K60，驱动按高码率重写 `0x20` 之后循环就停 |
| 拔掉两根线，0xE03 报 `connected mask 0x3 -> 0x2 … (port 0 hpd 0 …)`，第二个口有 `child 1 reported disconnected`，第一个口没有；Windows 的在场显示器仍有 Linkr，主屏留在第一个口 | 第一个口不做插拔检测，子设备 0 恒报告连接 | 日志有没有 `Port0Hotplug 1` 与 `poll thread started (… port 0 bit16 initial hpd 1 …)`；拔线 2 s 后有没有 `hdmi0 status change … -> connected 0` | `Port0Hotplug` = 1（缺省）：线程采第一个口，拔掉 2 s 后报告断开。开关被设成 0 时恢复的就是这个现象 |
| 线拔着重启：`port 0 snapshot … window 640x480`、`port 0 commit: 640x480 is not in the target 0 mode list`；插上 Linkr 后只有 0xE03 一行，桌面停在 640×480、分辨率改不了 | 子设备 0 恒报告连接，系统把主屏放在没接显示器的第一个口；插上之后不重读 EDID、不通知系统 | 启动日志有没有 `port 0 disconnected:` 与 `uid 0 connection = connected 0`；插上之后有没有 `hdmi0 status change … -> connected 1`、`port 0 connected: edid re-read …`；系统提交之后 `port 0 commit:` 那一行写到哪一步 | 开机没接时从第一次查询起报告断开；接上时重读 EDID、报告连接。换模式第 6 步还要一块够新窗口长的缓冲，640×480 的固件帧缓冲装不下 1080p，见 [design.md](design.md#DSP-MON-HPD-PORT0%20第一个口的插拔) |

## 本目录的文件

- [design.md](design.md)：线程与去抖、变化处置顺序、拔掉清缓存、第一个口的插拔、每秒守护、并发、0xE03 与生命周期。
- [platform.md](platform.md)：两个口的 HPD 寄存器位置与开发板实测延迟。
- [reference.md](reference.md)：入口、日志行、开关与测试开关。
- [testing.md](testing.md)：主机单测与开发板测试。
- [troubleshooting.md](troubleshooting.md)：故障现象、原因、检查与处理，含 Linkr 接第一个口时热插拔一直为低的读数与判定。

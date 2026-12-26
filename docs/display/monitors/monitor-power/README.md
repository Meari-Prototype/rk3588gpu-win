---
id: DSP-MON-MPWR
title: 显示器电源
paths:
  - driver/dispout_mode.c
  - driver/dispout_calc.c
  - driver/dispout_child.c
  - driver/dispout_vidpn.c
  - driver/dispout_resume.c
  - driver/dispout_color.c
  - driver/dispout_ctm.c
  - driver/dispout_core.c
  - driver/dispout_flip.c
  - driver/dispout_irq.c
  - driver/dispout_hpd.c
  - driver/dispout_cursor.c
  - driver/dispout_hdptx.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_mode_k.h
  - driver/dispout_regs.h
  - test/hosttest_disp.c
  - tools/board/monitor-power.ps1
  - driver/dispout_calc.h
---
# 显示器电源

本模块在系统关闭显示器时按端口停止 HDMI 输出，唤醒时按当前模式恢复；同时给出关闭期间翻页、热插拔、Commit、重写回、停止设备与光标各自怎么做的事件表。

缺省配置下两个口都跟着显示器关：第二个口撤回输出；第一个口置 PHY0 的三个复位，显示器收不到信号。唤醒时第二个口按生效模式重新点亮，第一个口重做换模式六步。注册表开关 `Port0PowerOff` 写 0 时，第一个口只记录电源请求、保持输出，见 [design.md 的“第一个口的开关门槛”](design.md#第一个口的开关门槛)。

系统关开显示器的请求有两个来源：没挂 `DxgkDdiSetTimingsFromVidPn` 时送子设备电源请求（D3 与 D0）；挂上之后（缺省）改在时序提交里把每条路径的 `Active` 位置 0 或 1。两个来源经同一个入口 `RkgDispPortPowerRequest` 执行同一套步骤，见 [design.md 的“调用方的流程”](design.md#调用方的流程)。

> 注意：显示器被显式关闭、第一个口停止输出期间发生蓝屏时，第一个口没有画面。蓝屏画面仍然写进扫描缓冲，但 PHY0 在复位里，显示器收不到信号；蓝屏路径不能重新点亮第一个口，原因见 [design.md 的“关闭期间的蓝屏”](design.md#关闭期间的蓝屏)。第二个口不受影响的条件与回退办法见同一节。

## 职责

- 负责：`RkgDispPortPowerOff` 与 `RkgDispPortPowerOn` 两个入口；两个口关停与恢复的步骤表；失败处置；关闭期间的事件表与第一个口的开关门槛；恢复时的扫描地址与图层几何。
- 负责：关停完成之后调 `RkgDispPwrRelease`，唤醒之前调 `RkgDispPwrEnsure`（`driver/dispout_pwr.c` 的显示控制器电源组件，`DSP-TOP-PWR`）。两个口与目标 2 都不需要硬件时放掉活跃引用；取引用并按需等 F0 在唤醒的寄存器动作之前完成。
- 不负责：活跃引用的配对、F 状态的执行与窗口电源域的关开，归[显示控制器电源组件](../../topology/display-power/README.md)（`DSP-TOP-PWR`）。本模块只在关停完成与唤醒之前各调一次入口。
- 不负责：什么时候关停、恢复，归[子设备与连接状态](../../topology/child-devices/README.md)（`DSP-TOP-CHILD`）分派的子设备电源请求与[时序提交新接口](../../topology/set-timings/README.md)（`DSP-TOP-STIM`）里路径的 `Active` 位；点亮、撤回与绑图层的寄存器序列归[模式设置](../../topology/mode-set/README.md)（`DSP-TOP-MODE`）、[视频端口与图层](../../hdmi/vp-layers/README.md)（`DSP-HDMI-VP`）与[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)（`DSP-HDMI-P0SW`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 步骤表与扫描地址 | `DSP-MON-MPWR-STEPS` | 按端口、方向与标志给出步骤表；某步失败后的处置；步骤名；恢复时重写桌面窗口与端口 0 的图层几何 | `driver/dispout_calc.c` 的 `RkgDispCalcPowerSteps`、`RkgDispCalcPowerFail`、`RkgDispCalcPowerStepName`、`RkgDispCalcPowerPort0Layer`；`driver/dispout_flip.c` 的 `RkgDispDeskRewrite` |
| 关停与恢复的执行 | `DSP-MON-MPWR-EXEC` | 逐步执行、每步的日志、端口 1 的点亮回落、端口 0 的换模式与按快照写回、扫描地址写入 | `driver/dispout_mode.c` 的 `RkgDispPortPower`、`RkgDispPowerStep`、`RkgDispPowerProgram`、`RkgDispPowerRestore0`、`RkgDispPowerScan`、`RkgDispPortPowerOff`、`RkgDispPortPowerOn` |
| 关闭期间的事件与门槛 | `DSP-MON-MPWR-EVENT` | 事件表、第一个口的开关门槛、两个来源的电源请求的处置（含恢复接管留下的待重试）、时序提交的 `Active` 位要不要提请求、关着目标的代报地址、关闭期间颜色表的处置、唤醒末尾颜色表的补做 | `driver/dispout_calc.c` 的 `RkgDispCalcPowerEvent`、`RkgDispCalcPowerPort0Gate`、`RkgDispCalcPowerGateName`、`RkgDispCalcChildPowerAction`、`RkgDispCalcSetTimingPower`、`RkgDispCalcOffTargetPa`、`RkgDispCalcColorPortState`、`RkgDispCalcPowerOnColor`；调用点在翻页、热插拔、Commit、光标、电源请求的共用入口、时序提交、颜色表与中断 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_mode.c` | 两个入口、每步的执行、失败处置、日志、端口 0 的写回与扫描地址 |
| `driver/dispout_calc.c` | 步骤表、失败处置、步骤名、扫描地址、端口 0 图层几何、事件表、开关门槛、代报地址（纯函数） |
| `driver/dispout_child.c` | 电源请求的共用入口 `RkgDispPortPowerRequest`：开关门槛的判法、恢复接管留下的待重试在下一次“开”的请求重做、唤醒失败报告断开、第一个口唤醒之后补唤醒第二个口；子设备电源请求 `RkgDispChildPower` 记电源态后调它 |
| `driver/dispout_vidpn.c` | `RkgDispSetTimingsFromVidPn` 在提交本体之后按路径的 `Active` 位调共用入口 |
| `driver/dispout_resume.c` | 恢复接管重做某个口失败时把它记回关着并置 `PortResumeRetry` |
| `driver/dispout_color.c`、`driver/dispout_ctm.c` | 第一个口关着时系统送来的 Gamma 表与 3D 表只缓存、记为待装；`RkgDispColorEventGamma` 与 `RkgDispCtmReinstall` 供唤醒末尾分别补做 |
| `driver/dispout_core.c` | 启动时读 `Port0PowerOff` 并写一行门槛的结论、初始化 `PowerReqLock` 与请求一侧的初值、停止设备时的计数汇总行 |
| `driver/dispout_flip.c`、`driver/dispout_irq.c` | 关闭期间翻页只记地址、代报完成 |
| `driver/dispout_hpd.c`、`driver/dispout_vidpn.c`、`driver/dispout_cursor.c` | 关闭期间插回只记连接态、Commit 只记模式、光标跳过与唤醒后补写 |
| `driver/dispout_hdptx.c` | `RkgDispHdptxPhyPowerOff`：PHY 三个复位置位 |
| `driver/dispout.h` | 开关名；`RkgDispChildPower` 等子设备入口的原型 |
| `driver/dispout_state.h` | 状态字段（`RKG_DISP` 的 `Mon` 子结构等）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_mode_k.h` | 端口电源的原型（`RkgDispPortPowerOn` 等，"显示器电源"一节）；只经 `driver/dispout.h` 包含；步骤码、事件码、处置码与标志在 `driver/dispout_calc.h` |
| `driver/dispout_regs.h` | 文件末尾“显示开关的缺省值”一块：`RKG_DISP_DEF_PORT0_POWER_OFF`、`RKG_DISP_DEF_FIRST_PORT_MODESET`；其后一块是电源请求的处置码与来源码、时序提交 `Active` 位的判定码与输入输出结构、重写回线程的判据码、颜色表的口状态与唤醒末尾补做的位 |
| `test/hosttest_disp.c` | `DSP-MON-MPWR power steps`、`DSP-MON-MPWR power events`、`DSP-MON-MPWR default`、`DSP-MON-MPWR resume retry`、`DSP-MON-MPWR set timings power`、`DSP-MON-MPWR retry thread`、`DSP-MON-MPWR color` 七组 |
| `tools/board/monitor-power.ps1` | 板上关闭与唤醒显示器 |

步骤码、事件码与处置码在纯头 `dispout_calc.h`，`dispout_regs.h` 里的那几组取值同样只有一份，驱动、纯函数与单测引用同一组常量。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[受保护内容](../../protected/README.md)（`DSP-PROT`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）、[虚拟显示器驱动](../../../virtual-display/driver/README.md)（`VDP-DRV`）
<!-- docs-tree:deps:end -->

## 排障

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 4K60 下关显示器（子设备 D3）：`E disp.hdmi: port 1 link: cmu_status has clock off bits, the controller is not touched (needs ipi/vidqp/linkqp all on) (pixel 594000 khz, …, state on; …)`，紧接 `port 1 off: layer closed, vp restored (wait hold 1), phy1 reset, tx_on restored`；之后 `gpudiag link` 端口 1 仍是 `scrambler on` | 关链路（关扰码、清显示器 SCDC）排在撤回 VP1 之后。撤回 VP1 关掉控制器的 ipi 与 vidqp 两路时钟（开发板实测 `cmu_status 0x25a`，off 位 `0x0a`），时钟守卫随后不放行 | 关停那一拍 `disp.power: port 1 off step 1/5` 是不是 `link off`；有没有 `cmu_status has clock off bits` | 端口 1 关停表的第一步关链路，再关图层、撤回 VP1、PHY1 复位、恢复 TX_ON；拔线、切复制、停设备采用同一张表 |
| 休眠恢复之后第一个口没有画面，翻页与换模式都只有 `recorded, no register written` 行；日志里有 `disp.resume: … port 0 re-takeover by the mode switch six steps (…) FAILED: … (PortPowerOff[0] 1, …)` | 恢复接管重做第一个口失败，把它记回关着等下一次“开”的请求重做 | 之后有没有 `disp.child: power: uid 0 -> D0 …` 或 `disp.mode: set timings: power: target 0 active … -> 1 …`，以及 `disp.power: port 0 on step …` 行；`Port0PowerOff` 写 0 时看有没有 `… but an earlier resume takeover failed and left it recorded off …: running the wake-up steps once to bring it back` | 关一次再开一次显示器，让系统再送一次“开”的请求；失败的那一步见 `disp.power: port 0 on step …: FAILED: …` |
| 关显示器之后画面仍在，日志里有 `disp.mode: set timings: … active 0 …` 而没有 `disp.power:` 行 | 时序提交的 `Active` 位没有接到电源请求上，或这条路径没被收下 | 聚合行之后有没有 `disp.mode: set timings: power: target N active 1 -> 0 …` 一行；有 `… not applied: …` 时看括号里的提交结果与色彩空间；第一个口另看启动日志的门槛行是不是 `port 0 stops with the display` | `… recorded, no hardware action (…)` 表示门槛为 0，把 `Port0PowerOff` 与 `FirstPortModeset` 改回缺省；`… NOT stopped: …` 的原因在同一行 |
| 显示器被显式关闭期间发生蓝屏，Linkr 上没有蓝屏画面 | 第一个口随显示器关停，PHY0 在复位里；蓝屏路径不能重新点亮它 | 蓝屏之前的日志里有 `disp.power: port 0 off done: all steps done (PortPowerOff 1, …)`，之后没有 `port 0 on` | 要在关显示器期间看到蓝屏画面时把 `Port0PowerOff` 写 0 并重启 GPU 设备，见 [design.md 的“关闭期间的蓝屏”](design.md#关闭期间的蓝屏) |

## 本目录的文件

- [design.md](design.md)：步骤表、事件表、开关门槛、调用方流程、状态、失败处置、并发与锁、设计选择。
- [reference.md](reference.md)：两个入口、纯函数与常数、日志行、计数。
- [testing.md](testing.md)：主机单测、板上脚本与开发板验证。

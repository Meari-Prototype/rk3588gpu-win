---
id: DSP-SCAN-VSYNC
title: 垂直同步中断
paths:
  - driver/dispout_irq.c
  - driver/dispout_calc.c
  - driver/dispout_mpo_calc.c
  - driver/dispout_regs.h
  - driver/dispout_vop2.c
  - driver/dispout_vidpn.c
  - driver/hw.c
  - driver/ddi.c
  - driver/dispout_core.c
  - driver/dispout.h
  - driver/dispout_state.h
---
# 垂直同步中断

接入显示控制器（VOP2）的垂直同步中断，向系统上报 `CRTC_VSYNC`，并实现 `ControlInterrupt`。

## 职责

- 建上下文后屏蔽并清 VP0～VP3 的中断位，先只开第一个口（VP2）的帧开始（场）位。
- 第二个口（VP1）点亮成功后单独开它的帧开始（场）位，进待机或关输出前关掉。目标 2（DP）的 VP0 同理，按目标 2
  是否在出帧开或关（`RkgDispIrqVp0OnDemand`）。
- 在 ISR 里三个 VP 各认自己的帧开始（场）：清源、计数、记 QPC、量一帧的长度（只第一个口）、排 DPC。
- 在 ISR 里按口确认翻页：本口扫描地址寄存器等于待确认的地址时移动编号；适配器上报了多平面叠加（`MpoCapsOn`）时，
  每个有记录的叠加平面再读回一次它的窗口 MST（关着的平面读 `WIN_EN`），相等才把编号移成已扫描。目标 2 按 VP0 的
  `CFG_DONE` 位确认。
- 在 DPC 里按 Commit 记下的目标位图，逐目标上报 `CRTC_VSYNC`，带上本源已确认的扫描地址。
  目标上的一帧来自带 PresentId 的翻页时改报 `CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2`，每个开着的平面一项。
- 关着的目标由任一还在出帧的口的这次 DPC 代报，地址取输入该目标的源的记录。挑选规则与"两个口都关着时没有完成
  上报"见[显示器电源 › 关闭期间的事件表](../../monitors/monitor-power/design.md#DSP-MON-MPWR-EVENT%20关闭期间的事件与门槛)。
  代报含目标 2：它没有 HDMI 口那种关停位，目标 2 不在出帧（`DpAppliedValid` 为 0）使就绪位图没有 bit2，按"在某个源
  的位图里而本目标没有就绪"进代报；整张适配器没有出帧的口时由合成 DPC 代报。
- 实现 `ControlInterrupt`，只处理 `CRTC_VSYNC` 的开与关，同时管 VP2、VP1 与目标 2 的 VP0。

## 边界

- GPU 三路中断的入口、`HwOn` 判断与 DPC 分派归[中断与 DPC](../../../kmd/hw-access/interrupts/README.md)。本模块只在
  入口处加一个显示分支。
- 写扫描地址、每帧翻页与模式切换的写归[翻页](../flip/README.md)。ISR 只读回状态核对。
- 改 VP2 时序归[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)。本模块只读总行数。
- 扫描行的换算与上报归[扫描行查询](../scanline/README.md)。本模块只提供同步时刻与帧长。
- VOP2 主窗的映射、端口表与地址约束归[第一个口接管](../port0-takeover/README.md)。
- 复制时第二个口由 VP2 带出（源 0 同时接目标 0、1），目标 1 的 VSYNC 由源 0 上报；进入与退出的硬件动作归
  [复制模式](../../hdmi/clone-mode/README.md)。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_irq.c` | 初始化 `RkgDispIrqInit`；恢复接管时的重设 `RkgDispIrqRearm`；ISR `RkgDispIsr`/`RkgDispIsrSource`/`RkgDispIsrVp0`；DPC `RkgDispDpc`/`RkgDispDpcReportSource`/`RkgDispDpcReportOff`；`RkgDispIrqPort1`；目标 2 的开关 `RkgDispIrqVp0OnDemand`；`RkgDispControlInterrupt` |
| `driver/dispout_calc.c` | 纯函数：中断写编码、VP 中断寄存器偏移、目标位图到目标号 `RkgDispCalcVsyncTargets`、初始化后的镜像 `RkgDispCalcIrqInitEnable`、写不写中断寄存器的判定 `RkgDispCalcIrqSetup`、恢复重设要开的 VP `RkgDispCalcIrqRearmPorts`、关着的目标的代报地址 `RkgDispCalcOffTargetPa` |
| `driver/dispout_mpo_calc.c` | 纯函数：一笔提交的记账 `RkgDispCalcMpoSetLatch`、通知的平面项 `RkgDispCalcMpoVsyncPlanes`（多平面叠加，见[多平面完成上报](../../mpo/plane-vsync/README.md)） |
| `driver/dispout_regs.h` | 中断寄存器偏移、中断位、写编码宏、镜像附加位 `RKG_DISP_IRQ_PORT1` |
| `driver/dispout_vop2.c` | VP1 点亮后开、待机前关第二个口的中断 |
| `driver/dispout_vidpn.c` | Commit 把每条路径的目标写进 `Src[i].TargetMask` |
| `driver/hw.c` | 唯一的中断入口与 DPC，各有一处显示分支 |
| `driver/ddi.c` | StartDevice 成功后初始化、StopDevice 先关中断、`ControlInterrupt` 挂表 |
| `driver/dispout_core.c` | 第 4 个中断资源只登记信息；销毁时关源、排空 ISR 与 DPC 再解除映射 |
| `driver/dispout.h` | 开关名 |
| `driver/dispout_state.h` | 源记录的目标位图 `TargetMask`、三个待报位、上下文计数（`RKG_DISP` 的 `Irq` 子结构）、VP0 的锁存序号 `Plane.MpoLatchDp`；只经 `driver/dispout.h` 包含 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）、[显存管理](../../../kmd/memory/README.md)（`KMD-MEM`）
被依赖：[开机与蓝屏画面](../../boot-bugcheck/README.md)（`DSP-BOOT`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[内核侧呈现](../../present/README.md)（`DSP-PRES`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 排障

"现象"一列按日志原文写。日志行的完整含义见 [reference.md](reference.md)。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 没有 `disp.irq:` 开头的行 | 两个开关都为 0，或 StartDevice 失败 | 找 `disp: context created` 与 `start device: OK` | 设 `Vop2Irq` 或 `GpuDisplay`；见 [reference.md](reference.md) |
| `W disp.irq: VOP2 not mapped: interrupts left disabled` | 有上下文，但 VOP2 主窗没映射 | 前面有没有 `disp: cannot map VOP2` | 显示功能降一级，GPU 其余部分正常；重启 GPU 设备，看能否复现 |
| `gpudiag disp` 的 `vsync` 与 `isr` 都停在 0 | 中断没使能，或 ISR 读到的状态位里没有帧开始（场） | 初始化行里的 `INT_EN 0x…` 与 `bits 0x…` | 对照 [platform.md](platform.md) 的位表与写编码；第一个口的 `isr` 与 `vsync` 由同一次判断一起加 |
| `isr` 的增量约为 `vsync` 的两倍 | 扩展拓扑下两个口各产生一次帧开始（场），`VsyncCount` 只量第一个口 | 有没有第二个口点亮后的 `VP1 FS_FIELD enabled` | 正常；只有一个口时两个数应相等 |
| `isr` 的增量超过 `vsync` 增量的两倍 | 电平线被别的源或没清的位反复拉高 | 一秒内两次 `gpudiag disp` 看两个数 | 查两个口的 `INT_EN` 是否只剩帧开始（场）位；屏蔽值写法见 [platform.md](platform.md) |
| 系统不翻转，但 `gpudiag disp` 的 `vsync` 在增长 | DPC 没有上报，因为扫描地址不可用 | `gpudiag disp` 的 `scan pa` 是否为 0 | 这是第一个口没接管的表现，见[第一个口接管](../port0-takeover/README.md) |
| 复制或仅目标 1 时每几秒一次 `0x117`，第 6 次 `0x116`；`fence submitted` 与 `completed` 相等 | DPC 报的 `VidPnTargetId` 与翻页项的目标号不符，目标 1 的翻页永不完成 | 找 `disp.irq: source N vsync target mask 0x…`；复制时应是 `source 0 … 0x3`，仅目标 1 时 `0x2` | 核对 Commit 行的 `target mask` 与拓扑是否一致；规则见[翻页与垂直同步](../../../external/dxgkrnl/flip-vsync.md#垂直同步的上报) |
| 第二个口断开又接上后，日志不再出现 `disp.irq: source 0 vsync target mask 0x2`，同时翻页停住、`scan pa` 不为 0 | 这行只在源的目标位图与上一次上报的不同时打。源 0 关掉期间没有口由它输入，DPC 不为它执行，记下的 `0x2` 没清；接回后位图仍是 `0x2`，因此不再打。源 0 的垂直同步仍然上报给目标 1 | `isr` 减 `vsync` 约等于第二个口点亮的秒数 × 60，说明 VP1 在报 | 不是垂直同步的问题。翻页停住见[翻页的排障](../flip/troubleshooting.md)里多平面叠加入口拒收源 1 那一行 |

> 注意：ISR 里不写日志、不分配、不拿锁。排查只能靠计数器与 DPC 之前的日志，不要往 ISR 加打印。

## 本目录的文件

- [design.md](design.md)：接入顺序、ISR 与 DPC 的分工、`ControlInterrupt`、并发与设计选择。
- [platform.md](platform.md)：VOP2 中断寄存器、中断号、电平语义、开发板实测值、系统对垂直同步的规则。
- [reference.md](reference.md)：注册表开关、`ControlInterrupt` 的行为、日志行与计数器。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。

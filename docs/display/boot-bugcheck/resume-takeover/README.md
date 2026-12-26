---
id: DSP-BOOT-RESM
title: 休眠恢复后的重新接管
paths:
  - driver/dispout_resume.c
  - driver/dispout_calc.c
  - driver/dispout.h
  - driver/dispout_diagout.h
  - driver/dispout_calc.h
  - driver/dispout_calc_decls.h
  - driver/device.c
  - driver/dispout_mode.c
  - driver/dispout_cursor.c
  - driver/dispout_irq.c
  - driver/dispout_hpd.c
---
# 休眠恢复后的重新接管

适配器回到 D0 时，固件已经显示过自己的画面。本模块读回第一个口的扫描地址与时序、第二个口的使能，判定固件改了什么，并按驱动记下的软件状态重新点亮两个口。

## 职责

- 负责：在适配器 D0 的 GPU 部分之后调 `RkgDispAdapterPowerUp`，与 GPU 是否成功无关（`driver/device.c`）。
- 负责：读回第一个口当前桌面窗口（ESMART2 或 CLUSTER2，按桌面记录）的扫描地址、VP2 的四个时序寄存器与 `DSP_CTRL` 的 standby 位，读回第二个口的 VP1（复制时 VP2）的 standby 位（`driver/dispout_resume.c`）。
- 负责：判定分三类：未变、固件改写了第一个口、第二个口丢失。后两类可以同时成立（`RkgDispCalcResumeClass`，`driver/dispout_calc.c`）。
- 负责：未变时不动硬件。第一个口被改写且时序不同或 VP2 在待机时，按换模式六步重做；时序相同且 VP2 不在待机时，只把扫描地址写回当前主表面。
- 负责：第二个口丢失时，按已应用的模式（复制时按复制时序）重新点亮。
- 负责：重新接管时调一次 `DxgkCbAcquirePostDisplayOwnership` 并记日志。回执只用于日志：开机回执在 `AcquireInfo` 里，停机交回要用，不能被覆盖。
- 负责：第一个口的寄存器被重写过时，按当前形状与位置重写一次光标窗口。
- 负责：按 `IrqEnable` 镜像重设垂直同步中断。写不写与设备启动时的中断初始化用同一个判定（`RkgDispCalcIrqSetup`）：有显示上下文且 VOP2 已映射就写，不看 `GpuDisplay` 与 `Vop2Irq` 各自的取值。`GpuDisplay` 为 0 而 `Vop2Irq` 非 0 时不做接管与热插拔，只重设中断。系统关着垂直同步中断时保持屏蔽。
- 负责：`GpuDisplay` 非 0 时，重设中断之后确保热插拔轮询在运行。
- 负责：适配器 D3 只记一行“适配器进过 D3”，不动显示寄存器（`driver/device.c`）。
- 负责：另有一个不依赖系统休眠的模拟入口 `RkgDispResumeSim`（诊断类 Escape `0x814`），见下节。

## 模拟固件接管的测试入口

开发板没有触发过休眠恢复（原因见[休眠平台前提](../../../kmd/hibernate/platform/README.md)（`KMD-HIB-PLAT`））。因此验收使用一个不依赖休眠的入口。Escape `0x814` 让驱动按接管时记下的状态模拟一次固件接管：

1. 判定模拟前的状态，记下两个口应当不应当出图。
2. 第一个口写回接管时记下的固件帧缓冲（`FwScanPa`）与固件时序（`Disp->Post.Timing` 的四个寄存器）。四个时序寄存器先进影子寄存器，由换扫描地址那一笔 `CFG_DONE` 与地址一起提交，因此这次模拟只提交一帧。
3. 第二个口进待机（`RkgDispVpStandby` 端口 1），使下一次判定能判出“第二个口丢失”。
4. 停 1 s，固定值，不做参数（`RkgDispCalcResumeHoldMs`，`driver/dispout_calc.c`）。停顿期间持 `Disp->Lock`，挡住 Commit 与热插拔线程。每帧翻页经过 `SetVidPnSourceAddress` 的 DIRQL 路径，不获取这把锁，可能在这 1 s 里把扫描地址写回主表面。停顿结束后、放锁前再读回核对一次；被抢回时记一条 `disp.resume: test: SIMULATE`，`Result.Step` 报告模拟失败，不报告完成。写回固件帧缓冲失败时不停留，直接接管。
5. 放锁，调 `RkgDispAdapterPowerUp` 接管回来，再按当前读回计算接管后的判定与两个口是否重新点亮。

画面：桌面切到开机画面（固件帧缓冲）约 1 s，再回桌面。整段只切换一次：不做循环、没有参数、不做红色与其它颜色的交替、不做整屏高对比。

回参是 `RK3588GPU_DISP_RESUME_OUT`：结果与停在哪一步、三段用时（写回、停留、接管）、三个判定类别（模拟前、模拟后、接管后）、两个口应当出图与实际点亮，以及模拟用的固件帧缓冲与四个时序寄存器原文。字段定义在 `driver/rk3588gpu_wddm.h` 的 `rkgpu_esc_disp_resume_out`，`RK3588GPU_DISP_RESUME_OUT` 是它的别名。

拒绝时一笔寄存器都不写，日志写出对象、字段与取值，同一原因只写第一次，之后计数：

| 原因 | 字段与取值 |
|---|---|
| 开关关 | `PowerCycleTest` 不是 1（缺省 0） |
| 没有显示上下文 | `Disp` 为 NULL，或 `GpuDisplay` 为 0，或 VOP2 没有映射 |
| 没有固件帧缓冲 | 接管时记下的 `FwScanPa` 不是可用扫描地址 |
| 没有固件时序 | `Timing.Valid` 为 0（不自行编写时序） |
| 第一个口不归驱动管 | `FirstPortModeset` 为 0 |
| 第一个口记着关 | `PortPowerOff[0]` 非 0（子设备关的，或上一次恢复接管重做失败后在等子设备 D0 重试） |

第二个口由自己的 VP1 出画面（复制与扩展都一样），要停就停 VP1：写它的待机位、读回回执，不影响第一个口。目标 1 没有画面要恢复时整步跳过并记一行 `disp.resume: ... port 1 is not wanted`。

当固件时序与已应用的模式不同时，停留的 1 s 里按固件时序出图，显示器可能短暂失锁。接管时判定为时序改变，经过换模式六步把 PHY 与 VP2 改回生效模式。两者相同时（开发板实测的接管回执是 1920x1080）只有扫描地址变，画面是一次干净的切换。

## 边界

- 不负责：第一个口的换模式步骤、失败时的快照写回与端口 0 的恢复表，归[显示器电源](../../monitors/monitor-power/README.md)（`DSP-MON-MPWR`）。本模块只按判定结果调它们的入口，不另写寄存器序列。
- 不负责：换模式每一步的寄存器值与快照项表，归[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)（`DSP-HDMI-P0SW`）。
- 不负责：开机接管的回执与回退取值，归[接管开机画面](../boot-takeover/README.md)（`DSP-BOOT-TAKE`）。本模块不把新回执写进 `AcquireInfo`。
- 不负责：子设备的 D0/D3 请求，归[显示器电源](../../monitors/monitor-power/README.md)的 `RkgDispChildPower`（`DSP-MON-MPWR`）。本模块先点亮，随后到达的子设备 D0 遇到已点亮的口不再写寄存器。
- 不负责：光标窗口的写入，归[硬件光标](../../scanout/cursor/README.md)（`DSP-SCAN-CURS`）。本模块只调唤醒后的补写入口。
- 不负责：热插拔的去抖与连接态上报，归显示器电源的热插拔一节（`DSP-MON-MPWR`）。本模块只确保轮询线程在运行，并按当前连接态记一行。
- 不负责：系统何时调 D0、`ActionType` 取什么值，归 dxgkrnl 的规则，见[适配器启动](../../../external/dxgkrnl/adapter-startup.md)。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_resume.c` | `RkgDispAdapterPowerUp` 的全部实现：读回、判定、两个口的恢复、光标、中断与热插拔；文件末尾是模拟入口 `RkgDispResumeSim` |
| `driver/dispout_calc.c` | 文件末尾：`RkgDispCalcResumeAcquireUsable`、`RkgDispCalcResumeClass`、`RkgDispCalcResumeName`、`RkgDispCalcResumeHoldMs`、`RkgDispCalcResumeTestAccept` |
| `driver/dispout_diagout.h` | 恢复入口的原型（`RkgDispAdapterPowerUp`、`RkgDispAdapterPowerUpBody`、`RkgDispAdapterPowerUpLate`、`RkgDispResumeSim`）与日志前缀 `disp.resume:`；只经 `driver/dispout.h` 包含 |
| `driver/dispout_calc.h`、`driver/dispout_calc_decls.h` | `RKG_DISP_RESUME_*` 与 `RKG_DISP_RESUME_SIM_HOLD_MS`（`dispout_calc.h`）；判定纯函数的五个原型（生成的 `dispout_calc_decls.h`） |
| `driver/device.c` | D0 分支放掉 `CtlLock` 之后调恢复入口；D3 分支只记一行 |
| `driver/dispout_mode.c` | `RkgDispPortPowerOn` 的端口 0 与端口 1 恢复表、`RkgDispPort0SetMode` 的换模式六步 |
| `driver/dispout_cursor.c` | `RkgDispCursorAfterPowerOn`：按当前形状与位置重写窗口 |
| `driver/dispout_irq.c` | `RkgDispIrqRearm`：按与 `RkgDispIrqInit` 相同的判定决定写不写；屏蔽并清 pending，再按 `IrqEnable` 镜像打开 `FS_FIELD`，镜像不改 |
| `driver/dispout_hpd.c` | `RkgDispHpdStart`：端口 1 在 `PortMask` 里时确保轮询线程在运行 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
被依赖：[驱动热更新](../../../install/hot-update/README.md)（`INS-HU`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：三类判定的依据、接管步骤与顺序、并发规则、设计选择。
- [reference.md](reference.md)：日志行、与子设备 D0 的幂等关系、计数器。
- [testing.md](testing.md)：主机单测与开发板判据。
- [troubleshooting.md](troubleshooting.md)：模拟恢复点不亮的问题与处理。

---
id: DSP-TOP-PWR
title: 显示控制器电源组件
paths:
  - driver/video_rtpm_calc.h
  - driver/rtpm_common.h
  - driver/qai.c
  - driver/rtpm_hub.c
  - driver/dispout_pwr.c
  - driver/dispout_calc.c
  - driver/dispout_mode.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_mode_k.h
  - driver/dispout_core.c
  - driver/dispout_regs.h
  - test/hosttest_core.c
  - test/hosttest_disp.c
  - driver/dispout_resume.c
---
# 显示控制器电源组件

开关 `DisplayRtpm` 为 1 时，驱动在视频的电源组件之后报告一个 `DXGK_POWER_COMPONENT_OTHER` 组件 `Display controller`。两个口与目标 2 都不需要硬件时驱动放掉活跃引用；`DisplayRtpm` 为 1、关停最后一个仍在出帧的口时，在写待机之前把窗口挂在该口视频端口上的 Cluster 电源域随该口的帧起点关掉（父域 Cluster0 另要求子域都关；本板缺省归属下 Cluster0 不关）；点亮之前与系统下发 F0 时按 CLUSTER0、1、2、3、ESMART 的次序打开。系统下发 F1 时只核对与记录，不写寄存器。`PD_ESMART` 始终打开。

- 文档状态：设计、接口与测试。

## 职责

- 负责：开关 `DisplayRtpm` 的读取与换算（`RkgDispReadRawSwitch`，`driver/dispout_core.c`）；只有 1 生效，其它值按 0 处理并在合表时写一行 `W`。
- 负责：组件表合表（纯函数 `RkgRtpmCompBuildAll`，`driver/video_rtpm_calc.h`）：`VideoRtpm = 1` 时在视频的组件之后接一个显示组件；`VideoRtpm` 为缺省 2 或 0（驱动自管）时保住视频按需上电表，不挂显示组件。
- 负责：显示组件的取值（纯函数 `RkgDispPwrComp`）：类型 `OTHER`、两个 F 状态、`DriverCompletesFStateTransition`、名字 `Display controller` 与固定的 GUID。
- 负责：两种查询与能力位：`RkgQaiNumPowerComponents` 回答合表后的组件数，`RkgQaiPowerComponentInfo` 按组件种类填映射；`SupportRuntimePowerManagement` = 报告的组件数不为 0。
- 负责：活跃引用。驱动记一个引用位 `PwrHeld`，每次 `DxgkCbSetPowerComponentActive` 配一次 `DxgkCbSetPowerComponentIdle`；每条会写 VOP2 寄存器的点亮路径先取引用并等"在 F0"。
- 负责："全部输出都关"的判定（纯函数 `RkgDispPwrAllOff`）：两个口与目标 2 都不需要硬件、没有复位在进行。
- 负责：F 状态请求的分派与执行：照视频的写法排工作项，在 `Disp->Lock` 里执行（F1 只读两个状态寄存器，F0 打开窗口电源域并轮询状态位），调用方线程不写寄存器。
- 负责：关停最后一个出帧的口时关窗口挂在该口上的 Cluster 域、点亮之前打开（显示器电源的关停与开启步骤调本模块的入口）。
- 负责：Cluster 域关着或正在关开时跳过窗口块的读写路径（叠加、翻页的窗口读回、光标、颜色表、显示状态诊断读法）。
- 不负责：两个口与 HDMI PHY 的关停与点亮，归[显示器电源](../../monitors/monitor-power/README.md)（`DSP-MON-MPWR`）。本模块在它的关停完成与点亮之前各调一次引用入口。
- 不负责：SoC 的 `PD_VOP`、`PD_VO0`、`PD_VO1` 三个电源域。本驱动现在只读不写；`PD_VOP` 断电会丢掉 VOP2 的全部寄存器与 IOMMU 状态，见"后续"。
- 不负责：视频节点的组件、F 状态与下电上电，归[运行时电源](../../../video/platform/runtime-power/README.md)（`VID-PLAT-RTPM`）。本模块只在它的组件表之后追加一项，并把显示组件序上的请求接过来。
- 不负责：整个 GPU（节点 0）的运行时断电与 P 状态，归[运行时电源组件](../../../kmd/power/runtime-pm/README.md)（`KMD-PWR-RTPM`）。

## 组成

| 微模块 | 文档号 | 职责 | 函数与代码 |
|---|---|---|---|
| 组件与合表 | `DSP-TOP-PWR-COMP` | 开关换算、显示组件的取值、合表、两种查询、能力位、启动日志 | `RkgDispPwrComp`（`driver/rtpm_common.h`）、`RkgRtpmCompBuildAll`（`driver/video_rtpm_calc.h`）；`RkgVidNodesSet`、`RkgQaiNumPowerComponents`、`RkgQaiPowerComponentInfo`（`driver/qai.c`）；`RkgDispReadRawSwitch`（`driver/dispout_core.c`） |
| 活跃引用 | `DSP-TOP-PWR-REF` | `PwrHeld` 与 `PwrLock` 的配对、STARTED/STOPPED、点亮前取引用并等 F0、关停与拔线后放、停设备与超时恢复的配对、"全部输出都关" | `RkgDispPwrEnsure`、`RkgDispPwrEnsureCtx`、`RkgDispPwrRelease`、`RkgDispPwrControl`、`RkgDispPwrStopDevice`（`driver/dispout_pwr.c`）；`RkgDispCalcPwrEnsureDecide`、`RkgDispPwrAllOff`（`driver/dispout_calc.c`）；调用点在 `dispout_child.c`、`dispout_vidpn.c`、`dispout_hpd.c`、`dispout_resume.c`、`dispout_dptgt.c`，超时恢复在 `dispout_core.c` 的 `RkgDispTdrReset` |
| 回 D0 的推迟点亮 | `DSP-TOP-PWR-D0` | 适配器回 D0 的电源 IRP 里不取引用，只记隐藏；恢复排给工作项，在 IRP 之外取引用、等 F0、恢复、放引用；停设备时等它退出 | `RkgDispPwrUpQueue`、工作项（`driver/dispout_pwr.c`）；`RkgDispAdapterPowerUp`、`RkgDispAdapterPowerUpLate`（`driver/dispout_resume.c`） |
| F 状态 | `DSP-TOP-PWR-FST` | F 状态请求的排队与合并、工作项；关停最后一个出帧的口时随帧关窗口挂在该口上的 Cluster 域、点亮之前与 F0 的开电；F1 只核对与记录；完成回调、轮询超时、域关着时窗口块的跳过、停设备时先开电 | `RkgDispPwrFState`、`RkgDispPwrWindowBlocked`、`RkgDispPwrClusterDown`、`RkgDispPwrPdOffBeforeStandby`、`RkgDispPwrPortOnLocked`、`RkgDispPwrDomainsOn`、工作项（`driver/dispout_pwr.c`）；调用点在 `driver/dispout_mode.c` 的显示器电源关停与开启；`RkgDispCalcPwrPdOffPlan`、`RkgDispCalcPwrPdOffName`、`RkgDispCalcPwrPdOnWrites`、`RkgDispCalcPwrF1Verdict`、`RkgDispCalcPwrF1VerdictName`、`RkgDispCalcClusterWinOfOff`（`driver/dispout_calc.c`） |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/rtpm_common.h` | 显示组件的名字编号、两个 F 状态的数值、组件种类与完整取值 `RkgDispPwrComp` |
| `driver/video_rtpm_calc.h` | 显示组件的 GUID、合表函数 `RkgRtpmCompBuildAll` |
| `driver/qai.c` | `RkgVidNodesSet` 取显示开关、经 `RkgRtpmHubBuild` 合表、把显示组件序写进 `PwrComp`；两种查询按种类填映射；能力位 |
| `driver/rtpm_hub.c` | `RkgRtpmHubBuild` 调合表、记下显示组件序（`RtpmHub.DispComp`）与启动日志；`RkgDxgkSetPowerComponentFState` 把显示组件序的请求经登记表交给 `RkgDispPwrFState`；`RkgDxgkPowerRuntimeControlRequest` 把 `STARTED`/`STOPPED` 经登记表交给 `RkgDispPwrControl` |
| `driver/dispout_pwr.c` | 本模块的执行层：引用、控制、F 状态入口与工作项、停设备的配对与计数、窗口块跳过 |
| `driver/dispout_calc.c` | `RkgDispCalcPwrEnsureDecide`、`RkgDispPwrAllOff`、`RkgDispCalcPwrPdOffPlan`、`RkgDispCalcPwrPdOffName`、`RkgDispCalcPwrPdOnWrites`、`RkgDispCalcPwrF1Verdict`、`RkgDispCalcPwrF1VerdictName` |
| `driver/dispout_mode.c` | 显示器电源关停的"停 VP"一步在写待机之前调 `RkgDispPwrPdOffBeforeStandby`；`RkgDispPortPowerOn` 开头调 `RkgDispPwrPortOnLocked` |
| `driver/dispout_state.h` | `Pwr*` 字段（`RKG_DISP` 的 `Pwr` 子结构）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_mode_k.h` | 原型与跳过路径的类别 `RKG_DISP_PWR_SKIP_*`（"显示控制器电源组件的执行入口"一节）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_core.c` | 读开关、初始化锁与事件、停止设备时调 `RkgDispPwrStopDevice` |
| `driver/dispout_regs.h` | `SYS_STATUS0` 的偏移与状态位；`SYS_PD_CTRL` 已有 |
| `test/hosttest_core.c` | `DSP-TOP-PWR comp`、`DSP-TOP-PWR hook` 两组 |
| `test/hosttest_disp.c` | `DSP-TOP-PWR`、`DSP-TOP-PWR refs`、`DSP-TOP-PWR ensure` 三组 |
| `driver/dispout_resume.c` | 适配器回 D0 的恢复入口：按上下文取引用，电源 IRP 里推迟时只记隐藏 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
<!-- docs-tree:deps:end -->

- 依赖[运行时电源](../../../video/platform/runtime-power/README.md)的组件表、F 状态 DDI 与三个控制 GUID。本模块不另登记 DDI。
- 依赖 dxgkrnl 的回调指针 `DxgkCbSetPowerComponentActive`、`DxgkCbSetPowerComponentIdle`、`DxgkCbCompleteFStateTransition`（`Dev->Iface`）。
- 被[显示器电源](../../monitors/monitor-power/README.md)、[模式设置](../mode-set/README.md)、[VidPn 与模式枚举](../vidpn/README.md)与[显示引擎复位](../display-reset/README.md)调用引用入口。

## 后续

SoC 的 `PD_VOP` 断电（更深的空闲）不在本模块的范围内。前提是补齐 VOP2 从上电复位起的整套初始化参考（瑞芯微内核的 `vop2_initial` 与 EDK2 的 VOP2 初始化），并在本驱动里写出"整套初始化"路径；VOP2 IOMMU 在断电后的重建由[扫描段](../../../kmd/memory/scanout-segment/README.md)给出。`PD_VO0`、`PD_VO1` 里是 HDMI 控制器、HPD 与 DDC，断电后收不到插拔，也不在本模块的范围内。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `DSP-TOP-PWR comp` / `hook` / `refs` / `ensure` | 合表、开关换算、电源域关开与取引用判定 | `pwsh -NoProfile -File test\run-core.ps1`、`pwsh -NoProfile -File test\run-disp.ps1` |
| L2 | `disp-pwr-state-machine` | F0/F1 进出及与 TDR、D0/D3 推迟、停设备交错 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_disp` |
| L1 | `DSP-TOP-PWR:default-on` | 开发板报告显示组件、关屏 60 s 与唤醒恢复（`DisplayRtpm=1` + `VideoRtpm=1`） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-TOP-PWR:default-on` |

详见 [testing.md](testing.md)。

## 排障

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 启动行 `not reported`，没有 `reported as component` | `DisplayRtpm` 不是 1、`VideoRtpm` 为缺省 2 或 0（驱动自管），或没有显示上下文 | 行里的 `DisplayRtpm`、`VideoRtpm` 与组件数 | 把 `DisplayRtpm` 与 `VideoRtpm` 均写成 1，重启 GPU 设备 |
| 关显示器后没有 `display controller idle` | 驱动仍持有引用：还有口需要硬件，或系统没有下发 F1 前引用没有放 | `disp.pwr` 的 `active` / `idle` 行与计数行；`PortPowerOff`、目标 2 的状态 | 等系统下发 F1；或检查是否有口仍在点亮 |
| `no cluster power domain is switched off before the standby: …` 或 `<域> is left on: …` | 关停的口不是最后一个出帧的口、本口已不出帧、域的窗口挂在另一个视频端口上、窗口开着，或父域的子域留着 | `I` 行的原因、归属的 `vp<n>` 与读回值 | 另一个口还在出帧时属正常，它关停时再关；本板缺省归属下 `cluster 0` 挂 VP0、一直不关属正常；其余先处理那一项 |
| `did not switch off within 50000 us after the port cfg_done` | 关电位写出并提交后，域没在一个帧起点内关掉 | `W` 行的 `SYS_STATUS0` 与 `OVL_PORT_SEL` | 请求留着，下一次开电先等它落定再写 0；按 `OVL_PORT_SEL` 核对各 Cluster 窗口所挂的端口 |
| F1 里写 `SYS_STATUS0 bit … did not become 1` 的 `E` 行，`SYS_PD_CTRL` 读回不变 | 全部端口已待机后再写关电位：没有帧起点，关电永远不生效 | `E` 行的读回值 | 关电挪到关停最后一个口写待机之前，F1 不写寄存器 |
| 两个口都关着时运行 `gpudiag vop2` 或 `disp` 后整机停止响应 | 读关着的 Cluster 块 | 只在 Cluster 域关着时发生 | 重新开机；两个口都关着时只读内核日志与 `disp.pwr` 行里的两个电源寄存器值 |
| `active (…) waited 2000 ms` 超时 | 系统没有在 2 s 内下发 F0，或 F1 的请求没有完成 | `E` 行里的 `PwrFApplied`；`disp.pwr: F… -> F… done` 行 | 点亮继续但窗口绑定会拒绝；查 F 状态请求与完成回调的日志 |
| 关显示器、适配器经过 D3 后唤醒时蓝屏 `DRIVER_POWER_STATE_FAILURE (9f)`，参数 1 为 3，栈里有 `DxgSetPowerComponentActiveCB` → `PopFxActivateComponent` | 在适配器回 D0 的电源 IRP 里调了 `DxgkCbSetPowerComponentActive`：设备回到 D0 之前组件激活不了，阻塞的激活与 D0 互相等待 | 转储的阻塞线程栈：`PopIrpWorker` → `DpiFdoSetAdapterPowerState` → `DxgkDdiSetPowerState` → 取引用 | 电源 IRP 里不取引用，回 D0 的点亮推到工作项（[design.md](design.md) 的 DSP-TOP-PWR-D0）；日志应有 `active (power D0): not called in the adapter power irp` 与随后的 `active (power D0) waited` |
| 停设备时 `the F state work item is still queued` | 工作项在 200 ms 内没有退出 | `W` 行的 `PwrQueued`；随后有没有 `disp: context kept: the display F state work item has not exited` | 工作项不释放；拆除时仍没退出则上下文故意不放，重启后恢复。查是否有长轮询停在 F 状态切换里 |

## 本目录的文件

- [design.md](design.md)：组件与合表、活跃引用、回 D0 的推迟点亮、F 状态、并发与加锁、设计选择。
- [reference.md](reference.md)：开关、组件取值与 GUID、日志行、计数器。
- [platform.md](platform.md)：WDDM 的运行时电源规则、窗口电源域的位、Linux 的做法、开发板读数。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
- [board-checks.psd1](board-checks.psd1)：开发板自动化切片判据（`DSP-TOP-PWR:default-on`）。

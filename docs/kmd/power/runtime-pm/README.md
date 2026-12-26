---
id: KMD-PWR-RTPM
title: 运行时电源组件
paths:
  - driver/gpu_rtpm_calc.h
  - driver/rtpm_common.h
  - driver/gpu_rtpm.c
  - driver/device.c
  - driver/engine.c
  - driver/escape.c
  - driver/qai.c
  - driver/rtpm_hub.c
  - driver/video_rtpm.c
  - driver/submit.c
  - driver/hwq.c
  - driver/ddi_tdr.c
  - driver/ddi_misc.c
  - driver/pwrsave.h
  - driver/pwrsave_calc.c
  - driver/rk3588gpu.h
  - driver/render.h
  - tools/gpudiag.ps1
  - tools/kmtsmoke.c
---
# 运行时电源组件

本模块管整个 GPU（组件 0、节点 0）的运行时电源：开关 `GpuRtpm` 打开时，组件 0 的 F1 是整个 GPU 温断电（组挂起保留，固件段、AS0 页表与内存池保留，`HwState` 为 `OFF_KEPT`），F0 是温重启。上下电只调用现有的温断电与温重启，本模块不写任何 PMU、CRU 或 GPU 寄存器位。视频节点的运行时电源由[视频运行时电源](../../../video/platform/runtime-power/README.md)（`VID-PLAT-RTPM`）实现，显示控制器的组件由[显示控制器电源组件](../../../display/topology/display-power/README.md)（`DSP-TOP-PWR`）实现。

## 职责

- 负责：整个 GPU（组件 0、节点 0）的运行时电源开关 `GpuRtpm`、组件 0 的 F0/F1 状态与切换工作项、驱动自管 200 ms 空闲温断电与按需温重启、活跃引用与断电期间入口放行、与整卡复位和停止设备的互斥及 `gpudiag state` 组件 0 读数。
- 不负责：温断电与温重启底层步骤（归[温断电与温重启](../../hibernate/warm-power/README.md)）、视频节点运行时电源（归[视频运行时电源](../../../video/platform/runtime-power/README.md)）与显示控制器组件（归[显示控制器电源组件](../../../display/topology/display-power/README.md)）。

## 现状

- 开关 `Parameters\GpuRtpm`：0（缺省）、1、2。为 0 时组件表、两种查询、能力位、两个运行时电源 DDI、温断电与温重启、D3 与 D0、提交与各入口的放行、硬件调度的四个 DDI、整卡复位与日志都与没有本模块时相同。
- 开关为 1（报告给系统）：组件 0 向系统报两个 F 状态（`StateCount` 2、`Flags` `0x6`），报告数至少为 1、能力位为真；系统下发 F1 时在工作项里温断电，下发 F0 时温重启，每一次请求恰好调一次完成回调；驱动的入口要硬件时经 `DxgkCbSetPowerComponentActive` / `Idle` 取放引用。组件表里组件 0 的表项仍是一个 F 状态、标志 0，视频与显示的代码不变。
- 开关为 2（驱动自管）：组件 0 对系统照旧只报 F0。全部提交退役、没有活跃引用、空闲 200 ms 后驱动自己温断电；F1 期间到达的作业（内核态提交与硬件队列提交两条路径）照旧入队，驱动温重启后由调度线程绑回再推；要硬件的入口取活跃引用时同样温重启。本板没有电源引擎插件，整个 GPU 真正省电靠这一档。
- 断电期间的入口按三类处置：只读缓存或只改内存的入口仍然放行（用户态驱动在 GPU 断电时仍然可以建设备、查询与提交）；要硬件且允许等待的入口（两条路的时间戳查询、`ENGINE_CTL`）唤醒并等 F0；不许等待的入口由现有保护挡住，需要时置"要打开"并按拒绝写原因。诊断读数类入口不唤醒。
- 整卡复位与切换用一对标志互斥，复位一侧至多等切换 3000 ms；整卡复位落在 F1 期间时不访问寄存器、不终止挂起保留的组，F1 期间到达的作业带错退役。硬件调度的四个 DDI 在 F1 期间不访问硬件、不唤醒、不改返回值。
- 运行时下电或上电失败时 GPU 回到可用状态、不冷拆除：第 1 步失败时硬件没动过；第 2～4 步失败时补做整卡断电再温重启；温重启失败时才收回保留的内存并冷 bringup。
- 进 D3、停止设备与电源循环测试之前，组件在 F1 时先同步温重启回 F0，再走原路径。
- `gpudiag state` 的运行时电源段在开关不为 0 时有组件 0 一行，F 状态与计数取自本模块；视频开关 `VideoRtpm` 为 0 时，组件 0 有切换或计数之后才打印这一行；读它不唤醒 GPU。板上负载 `kmtsmoke -idlegap <ms>` 每轮一个作业、再空闲给定的毫秒数。
- 查询 `POWERCOMPONENTPSTATEINFO` 始终落到缺省分支，返回 `STATUS_NOT_SUPPORTED`；MCDM 变体要求它不被支持。P 状态与调频不归本模块。
- 切片 `KMD-PWR-RTPM:default-on`（30.26.1212.2）、`idlegap-long`（128 轮，30.26.1213.2117）与 `hwsch-on`（硬件调度 `HwSch=1` + `GpuRtpm=2`，30.26.1217.1818）均已在开发板实测通过（见 [testing.md](testing.md) 验证记录）。开源版定为维持缺省 `GpuRtpm = 0`（固件着色器核心空闲关电与 DVFS 默认已开启；200 ms 整域温断电留作管理员按需手设 `2` 的可选省电开关）。

## 组成

| 微模块 | 文档号 | 职责 | 函数 | 代码 |
|---|---|---|---|---|
| 纯判定与取值 | `KMD-PWR-RTPM-CALC` | 开关的模式；F 状态的取值；组件 0 的应答；报告数的调整；请求入参；一次切换的动作判定；空闲判定；入口放行判定 | `RkgGpuRtpmFState`、`RkgGpuRtpmComp0`、`RkgGpuRtpmReport`、`RkgGpuRtpmCompMerge`、`RkgGpuRtpmRequestPlan`、`RkgGpuRtpmPlan`、`RkgGpuRtpmPlanName`、`RkgGpuRtpmIdleArm`、`RkgGpuRtpmEntryGate`、`RkgGpuRtpmEntryWaitSwitch` | `driver/gpu_rtpm_calc.h` |
| 整卡运行时下电与上电 | `KMD-PWR-RTPM-EXEC` | 经温断电与温重启下电、上电；失败处理；引擎挂起与恢复的"运行时电源"一支 | `GpuRtpmPowerOffLocked`、`GpuRtpmPowerOnLocked`；`RkgEngineSuspend`、`RkgEngineResume` 里的一支、`RkgEngineRtpmRundownOpen` | `driver/device.c`、`driver/engine.c` |
| 组件 0 的报告与系统请求 | `KMD-PWR-RTPM-FST` | 开关读取；报告数与组件 0 的应答；F 状态 DDI 的分派；切换工作项与完成协议；生命周期 | `RkgGpuRtpmSwitchRead`、`RkgGpuRtpmSysRequest`、`RkgGpuRtpmKick`、`RkgGpuRtpmInit`、`RkgGpuRtpmSuspend`、`RkgGpuRtpmResume`、`RkgGpuRtpmStopComplete`、`RkgGpuRtpmFree`；`RkgVidNodesSet` 的开关读取、`RkgRtpmHubBuild`、`RkgQaiPowerComponentInfo`、`RkgDxgkSetPowerComponentFState` 里的组件 0 一支 | `driver/gpu_rtpm.c`、`driver/qai.c`、`driver/rtpm_hub.c` |
| 活跃引用 | `KMD-PWR-RTPM-REF` | 驱动的入口要硬件时取放引用 | `RkgGpuRtpmHwRef`、`RkgGpuRtpmHwUnref` | `driver/gpu_rtpm.c` |
| 驱动自管的空闲下电 | `KMD-PWR-RTPM-IDLE` | 空闲计时器、空闲边沿与取消；F1 期间到达的提交 | `RkgGpuRtpmIdleEdge`、`RkgGpuRtpmIdleCancel`、`RkgGpuRtpmWantOn`、`RkgGpuRtpmSubmitInF1` | `driver/gpu_rtpm.c`、`driver/submit.c`、`driver/hwq.c` |
| 断电期间的入口与互斥 | `KMD-PWR-RTPM-GATE` | 入口的归类与放行；乙类入口取引用与复核；整卡复位与切换的互斥；F1 期间的整卡复位 | `RkgGpuRtpmHwEnter`、`RkgGpuRtpmHwLeave`、`RkgGpuRtpmEntryRefuse`、`RkgGpuRtpmTdrWait`、`RkgRtpmHubTdrQuiesce`、`RkgGpuRtpmTdrInF1` | `driver/gpu_rtpm.c`、`driver/rtpm_hub.c`、`driver/engine.c`、`driver/escape.c`、`driver/qai.c`、`driver/ddi_tdr.c`、`driver/ddi_misc.c` |

组件 0 的诊断读数与板上负载见 [design.md](design.md)"诊断"一节。

## 代码位置

本模块的代码在 `driver/`，板上读数与负载在 `tools/`。

| 文件 | 内容 |
|---|---|
| `driver/gpu_rtpm_calc.h` | 纯逻辑：模式、F 状态的取值、组件 0 的应答、报告数的调整、请求入参、九种动作与判定、空闲判定、入口放行判定、状态结构 `RKG_GPU_RTPM`。只计算、不访问硬件、不取锁，主机单测直接包含 |
| `driver/rtpm_common.h` | 与视频无关的运行时电源公共部分：模式 `RKG_RTPM_MODE_*`、状态序、组件标志 `RKG_RTPM_ENGINE_FLAGS`、组件项 `RKG_RTPM_COMP`、组件表 `RKG_RTPM_TAB` 与 F 状态的结构 `RKG_RTPM_FSTATE`；`gpu_rtpm_calc.h` 只依赖它与 `vid_ids.h` |
| `driver/gpu_rtpm.c` | 开关读取、"忙"的判据、切换工作项与完成协议、系统请求、生命周期、活跃引用、空闲计时器、乙类入口的取引用与复核、入口拒绝行、整卡复位一侧的等待与 F1 期间的处置；下电、上电的执行体经 `RKG_CORE_HOOKS` 的 `GpuPowerOff`/`GpuPowerOn` 调 |
| `driver/device.c` | 执行体 `GpuRtpmPowerOffLocked`、`GpuRtpmPowerOnLocked`；启动设备、D3、D0、停止设备、电源循环测试与拆除里的生命周期调用；AddDevice 登记三个域的执行端表（`RkgRtpmHubInit`）与 `RKG_CORE_HOOKS`（执行体交给 `gpu_rtpm.c` 的入口） |
| `driver/engine.c` | `RkgEngineSuspend`、`RkgEngineResume` 在 `Eng->RtpmOff` 为 1 时的一支；下电完成后重开 rundown；`RkgEngineQueryInfo` 的放行判定 |
| `driver/escape.c` | `RkgEscEngineEnter` 的放行判定与切换中的重判；Escape 的时间戳查询与 `ENGINE_CTL` 取引用 |
| `driver/qai.c` | `RkgVidNodesSet` 里读开关（调整报告数与启动行在 `RkgRtpmHubBuild`）；`RkgQaiPowerComponentInfo` 的组件 0 应答；QAI 的时间戳查询取引用 |
| `driver/rtpm_hub.c` | `RkgDxgkSetPowerComponentFState` 开头的组件 0 分派（经登记表 `RKG_RTPM_SINKS` 调 `RkgGpuRtpmSysRequest`）；`RkgRtpmHubBuild` 里调整报告数、写启动行；控制请求记下的电源管理状态 `RtpmHub.PmState`；整卡复位的静默期 `RkgRtpmHubTdrQuiesce`（组件 0 一段经登记表调 `RkgGpuRtpmTdrWait`） |
| `driver/video_rtpm.c` | 诊断出参运行时电源段的段 0（`RkgVidRtpmStateFill`） |
| `driver/submit.c`、`driver/hwq.c` | 两条提交路径的取消空闲与 F1 期间唤醒；调度线程退役推进之后的空闲边沿 |
| `driver/ddi_tdr.c`、`driver/ddi_misc.c` | 整卡复位在取 `HwGate` 独占之前调 `RkgRtpmHubTdrQuiesce`、F1 期间的整卡复位、`RestartFromTimeout` 末尾再排（`ddi_tdr.c`）；`CalibrateGpuClock` 在断电期间的唤醒与拒绝行（`ddi_misc.c`） |
| `driver/pwrsave.h`、`driver/pwrsave_calc.c` | 放行结果码 `RKG_PS_GATE_OK_RTPM_OFF` 与名字 |
| `driver/rk3588gpu.h` | `GPU_DEVICE` 的 `GpuRtpm`（状态与计数）与 `GpuRtpmK`（锁、工作项、"在 F0"事件、空闲计时器）；`RtpmHub`（组件表、两个 DDI 的计数、控制请求的状态、整卡复位的两个静默事件）与执行端登记表 `RKG_RTPM_SINKS`；"切换中"的写入 `RkgRtpmSwitchingSet` 与按事件的等待 `GpuWaitZeroEventUntil`；本模块的函数原型 |
| `driver/render.h` | 引擎结构的 `RtpmOff` |
| `tools/gpudiag.ps1` | `gpudiag state` 运行时电源段的组件 0 一行 |
| `tools/kmtsmoke.c` | `-idlegap <ms> [-Rounds <N>]` |

## 边界

| 不管什么 | 归谁管 |
|---|---|
| 固件层的着色器核心空闲关电 | [着色器核心空闲关电](../core-idle/README.md) |
| 视频节点的运行时电源与 F 状态切换 | [视频运行时电源](../../../video/platform/runtime-power/README.md) |
| 显示控制器的组件 | [显示控制器电源组件](../../../display/topology/display-power/README.md) |
| 温断电与温重启的步骤 | [温断电与温重启](../../hibernate/warm-power/README.md) |
| 组挂起保留与恢复 | [组挂起保留](../../hibernate/group-suspend/README.md) |
| D3 与 D0 的整卡拆除与重装 | [设备电源状态](../device-power-states/README.md) |
| 整卡复位的步骤 | [整卡复位](../../recovery/tdr/README.md) |
| 硬件调度的挂起、恢复与引擎复位 | [硬件调度的挂起与复位](../../hw-scheduling/suspend-reset/README.md) |
| 固定频率的选择 | [运行频率](../clock-rate/README.md) |
| 按负载换频率与电压 | [调频与调压](../dvfs/README.md) |
| 系统睡眠与休眠 | [系统睡眠与休眠](../../hibernate/platform/README.md) |
| 视频诊断出参的结构与其余各段 | [视频诊断](../../../video/platform/diagnostics/README.md) |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `KMD-PWR-RTPM calc` / `plan` / `comp` / `idle` / `gate` | F 状态取值、组件 0 应答、九种动作判定、空闲与入口放行判定 | `pwsh -NoProfile -File test\run-core.ps1` |
| L2 | `gpu-rtpm-state-machine` | 模式 2 空闲计时器、活跃引用/复位等待/TDR 拒绝与推迟、`TdrInF1`、`StopDevice` 挂起与完成回调 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched` |
| L1 | `KMD-PWR-RTPM:default-on` | 开发板 `GpuRtpm=2` 空闲进 F1、`kmtsmoke -idlegap 600 -rounds 10` 唤醒回 F0 与 `d3d12probe -compute` 回归 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module KMD-PWR-RTPM:default-on` |

详见 [testing.md](testing.md)。

## 本目录文件

- [design.md](design.md)：六个微模块的工作原理、失败处理、完成协议、活跃引用、空闲计时器、断电期间的入口归类表、与整卡复位和硬件调度的互斥、生命周期、诊断、状态与锁、设计选择。
- [reference.md](reference.md)：开关 `GpuRtpm`、常量与取值、组件 0 的取值、动作表、日志行与计数、`gpudiag state` 的组件 0 一行、`kmtsmoke -idlegap` 的输出。
- [platform.md](platform.md)：本模块用到的系统规则（附原文与出处）与本模块的结论。
- [testing.md](testing.md)：主机单测、工具自测、开发板判据与验证记录。
- [board-checks.psd1](board-checks.psd1)：开发板自动化切片判据（`KMD-PWR-RTPM:default-on`）。

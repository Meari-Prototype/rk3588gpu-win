# 运行时电源组件的测试

本文件写本模块的主机单测、工具自测、开发板判据与验证记录。日志行原文见 [reference.md](reference.md)，判定次序与锁见 [design.md](design.md)。

## 主机单测

`test/hosttest_core.c` 直接包含 `driver/gpu_rtpm_calc.h`，五节：

| 小节 | 测什么 |
|---|---|
| `KMD-PWR-RTPM calc` | F 状态的取值（F 取 0、1、2、`0xFFFFFFFF`）；F1 的 `TransitionLatency` 等于开发板实测最长温重启 155475 µs 的 2 倍向上取整到 1 ms，`ResidencyRequirement` 等于各 342 次那组实测的 64100 µs 与 76608 µs 之和向上取整到 1 ms；组件 0 的应答（模式取 0～3 与 `0xFFFFFFFF`）；开关的换算与 `VideoRtpm` 同一张表；公共头 `driver/rtpm_common.h` 的名字与视频头留下的旧名 `RKG_VID_RTPM_*` 同值、组件项与 F 状态的结构是同一个类型（组件 0 经 `RKG_RTPM_COMP` 补建进视频的组件表，视频 F1 的取值经 `RKG_RTPM_FSTATE` 填，显示组件的完整取值按公共状态序填） |
| `KMD-PWR-RTPM plan` | 一次切换的九种动作与判定次序；开发板实测的正常状态（引擎 `READY` 1、`HwState` `FW_RUNNING` 3）与断电状态（`HwState` 5、引擎 4）；表外的 `Cur` 与 `Want`；动作名 |
| `KMD-PWR-RTPM comp` | `GpuRtpm` 0～3 × `VideoRtpm` 0～2 × `DisplayRtpm` 0、1 的合表结果、报告数与能力位（节点表取开发板实测的那一份）；组件 0 的请求入参 |
| `KMD-PWR-RTPM idle` | 空闲判定的全组合；布置的相对时间、等 F0 的上限与整卡复位的等待上限 |
| `KMD-PWR-RTPM gate` | 入口放行判定（`RtpmOff` 为 0 时与 `RkgPsEntryGate` 逐值相同）；开发板实测的温循环序列；切换中的重判；建上下文的放行（引擎状态 0～5 × `RtpmOff` 0、1，含开发板实测的断电期间取值：引擎 4、`RtpmOff` 1） |

运行（在工作树根目录下，PowerShell）：

```text
pwsh -NoProfile -File test\run-core.ps1
```

通过：倒数第二行 `hosttest_core: <N> ok, 0 FAIL, exit 0 (...)`，末行 `SELFTEST-CORE: PASS`；日志里五节各一行 `KMD-PWR-RTPM <节> <n> passed, 0 failed`。

内核状态机单测（`test/kshim/test_kmd_sched_reset.c` 的 `gpu-rtpm-state-machine`）：覆盖 `GpuRtpm` 缺省（0）与模式 2 初始化、200 ms 空闲计时器布置/取消/到期排工作项、活跃引用拒绝 F1、`HwResetAwait`/`Done` 保护、与整卡复位（`Tdr.Active` 拒绝 F1 / 推迟 F0、`RkgGpuRtpmTdrInF1` 不触硬件丢弃待发作业、复位后 `Kick` 回 F0）以及与停止设备（`RkgGpuRtpmSuspend` 取消计时器并同步唤醒 F1、`RkgGpuRtpmStopComplete` 在 `STARTED`/`STOPPED` 下补调或丢弃完成回调、`RkgGpuRtpmFree` 释放工作项）的交错。

切换路径不在持 `CtlLock` 时同步写穿（同一文件末尾四条；写穿文件在主机上打不开，同步写穿每次都试开一次，按 `ZwCreateFile` 桩的计数核对）：

- `log-persist-deferred-for-this-thread`：推迟期内本线程的 `GpuLogPersist`、`GpuLogPersistIfOpen`、`GpuLogPersistStep` 都不试开；别的线程照常试开，也清不掉本线程的推迟；逐步落盘打开时期内照常试开；出期之后照常试开。
- `gpu-rtpm-switch-persist-deferred-runtime` 与 `gpu-rtpm-switch-persist-sync-on-stop`：同一个温断电之后的现场（寄存器模型摆成 `OFF_KEPT`、固件段按保留记），运行时 F1 → F0（工作项 → `gpuRtpmDo`）与 `stop` 的同步唤醒各走一次温重启，都过了 P4、在 P5 的寄存器核对失败转冷 bringup。持 `CtlLock` 的同步写穿：运行时比 `stop` 少温重启那一段的几处（主机上 6 对 10），失败分支之后仍有（≥ 1）；工作项返回之后本线程已出推迟期。
- `gpu-rtpm-switch-persist-sync-on-down-failure`：运行时 F0 → F1 在第 2 步（停 MCU）失败，失败分支先出推迟期，回退里的温重启照常同步写穿（不少于 `stop` 那一次）。

运行 `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched`，末行 `SELFTEST-KSHIM: PASS`。

## 工具行为与离线校验

本模块相关的 `gpudiag` 与 `kmtsmoke` 行为校验如下：

| 用例 | 输入 | 期望 |
|---|---|---|
| `gpudiag video_jobs` 的 `v7gpu` | 版本 7 的出参：`RtpmMode` 0、`RtpmComps` 0，段 0 为 F1、`to_f1` 3（开关 `GpuRtpm` 2、视频开关 0 时驱动的写法），耗时取开发板实测的温循环 | 头一行之后有 `video_rtpm        comp 0 node 0 F1 to_f1 3 ...` 一行 |
| 同上 | 同一出参把段 0 清零、`RtpmComps` 改为 2（只开 `DisplayRtpm`） | 只有头一行，与 `GpuRtpm` 为 0 时相同 |
| 同上 | 同一出参（段 0 全为 0、`RtpmComps` 2），另交 `GET_STATE` 的 `GpuRtpmMode` 2 | 头一行末尾为 `gpu_rtpm 2`，其后有各项为 0 的 `video_rtpm        comp 0 node 0 F0 ...` 一行 |
| 同上 | 同上，`GpuRtpmMode` 0 | 只有头一行，末尾为 `gpu_rtpm 0` |
| `gpudiag video_jobs` 的 `v7off` | 版本 7 的出参，视频开关 0，段 0 全为 0（`GpuRtpm` 0） | 只有头一行（与没有本模块时相同） |
| `kmtsmoke x64 -idlegap` | `1 -Rounds 3`、`10000`、`0`、`10001`、缺值、与 `-powercycle 1` 组合 | 1 与 10000 收下（没有本驱动时 `RESULT pass=0 fail=0 exit=0`）；其余退出码 2 并写出原因 |

在电脑上可用 `pwsh -NoProfile -File tools\check-abi.ps1` 核对 `gpudiag` 与共享头 ABI，用 `pwsh -NoProfile -File tools\build-kmtsmoke.ps1 -Arch x64` 构建 x64 版 `kmtsmoke` 验证参数解析。

## 开发板判据

全部离屏：只运行控制台程序，不开窗口；不插拔，不写 SPI，不刷固件。重启 GPU 设备使用 `pnputil /restart-device ACPI\RKCP3005\0`。"空闲 60 s"取自视频运行时电源的开发板判据，远大于空闲时长 200 ms 与实测最长温断电 64.1 ms 之和。

### 第一组：驱动自管，内核态提交（`GpuRtpm` = 2，`HwSch` 不设）

1. 不设 `GpuRtpm`，重启 GPU 设备：内核日志没有 `gpu rtpm:` 行；`gpudiag state` 的运行时电源段与没有本模块时相同（组件 0 没有一行）。
2. 设 `GpuRtpm` = 2，重启 GPU 设备：启动行 `gpu rtpm: start: mode 2 (GpuRtpm 2), component 0 reports F0 only, idle 200 ms`；`gpudiag state` 的 `video_rtpm` 头一行末尾为 `gpu_rtpm 2`，其后有组件 0 一行。
3. 先运行一次 `d3d12probe -compute`，记下末行；之后不动鼠标与键盘，空闲 60 s：内核日志有 `gpu rtpm: component 0 F0 -> F1: ok in <us> us (idle)`，其前有温断电 `step 1/4` 到 `step 4/4` 与 `HwState OFF_KEPT`；没有 `engine: stop`、`mem: pool reset`、`E gpu rtpm` 行。`gpudiag state` 有 `video_rtpm comp 0 node 0 F1 to_f1 <n>`（`n` ≥ 1），`HwState` 为 `OFF_KEPT`；运行 `gpudiag state` 前后组件 0 都在 F1（诊断不唤醒：两次读之间的日志里没有来源为 `ref`、`stop` 或 `system` 的 `F1 -> F0` 行；来源为 `submit` 的是桌面或系统的提交，硬件调度打开时常见，不算诊断唤醒）。`<us>` 只记读数（与实测温断电 20229 µs 对照记录）。
4. 再运行 `d3d12probe -compute`：末行与第 3 条记下的相同；内核日志有 `F1 -> F0: ok in <us> us (submit)` 或 `(ref …)`，随后 `engine: resumed for the runtime power on (SUSPENDED -> READY …)`。`<us>` 不大于 311000（组件 0 声明的 `TransitionLatency`；超过说明声明值偏小，记下读数）；本组全部 `F1 -> F0` 行的最大值与 `gpudiag state` 的 `max_up_us` 同样不大于 311000。耗时的构成见 [design.md](design.md)"温重启的耗时"：运行时切换沿途的 9 处日志写穿只叫醒落盘线程，按修前读数扣掉写穿，正常上电应只剩约 2 ms 的硬件步骤；`stop` 的同步唤醒与 D0 温重启仍同步写穿，耗时随存储的负载变化。之后再空闲 60 s，组件 0 回到 F1（`to_f1` 加 1）。这一条同时在本功能下再验"挂起保留的组跨 MCU 重启接着执行"。
5. `kmtsmoke-arm64.exe -idlegap 600 -rounds 10`：10 轮都 `PASS`、`errors=0`；日志里 `F0 -> F1 … (idle)` 与 `F1 -> F0 … (submit)` 各至少 9 次，`<k> group(s) kept` 不为 0。600 ms 的出处：空闲时长 200 ms 加实测最长温断电 64.1 ms，取 2 倍（528.2 ms）后向上取整到 100 ms，保证每轮空闲都够断电一次。
6. F1 期间的停止响应与整卡复位：开关 `EngineReset` 缺省开时挂起只引出单引擎复位，先按 TDR 测试的[造整卡复位](../../recovery/tdr/testing.md#造整卡复位)把 `EngineReset` 写 0 并重启 GPU 设备（启动行 `start device: engine reset 0 (EngineReset; …)`），再按第 3 条运行一次 `d3d12probe -compute`、空闲 60 s，组件 0 回到 F1。之后运行 `d3d12probe -hang`（两个适配器各挂起一次，各整卡复位一次）：日志依次有 `F1 -> F0 … (submit)`、`tdr: ResetFromTimeout done`、`tdr: RestartFromTimeout done`，后两行各两行；没有 `E gpu rtpm` 行；复位之后 `d3d12probe -compute` 末行与第 3 条相同；再空闲 60 s 组件 0 回到 F1。做完把 `EngineReset` 改回 1（`reg add … /v EngineReset /t REG_DWORD /d 1 /f`）：开关在设备启动时读，第 7 条的重启让它生效。
7. F1 期间重启 GPU 设备：组件 0 在 F1（第 3 条的状态）时运行 `pnputil /restart-device ACPI\RKCP3005\0`。停止设备的日志有且只有一行入口行 `gpu rtpm: stop device: component 0 …`，按"入口行的判读"判；停止设备的拆除正常收尾；重新启动的日志有 `fw: MCU booted after`、`start device: engine reset 1`、问题码 0，没有 `E fw:`、`BROKEN`；之后 `d3d12probe -compute` 末行与第 3 条相同。
8. 设 `PowerCycleTest` = 1、重启 GPU 设备，在 F1 状态下运行 `kmtsmoke-arm64.exe -powercycle 1`：每一轮在 `escape POWER_CYCLE done: mode warm …` 之前有一行入口行 `gpu rtpm: escape POWER_CYCLE: component 0 …`，按"入口行的判读"判；`TEST powercycle 1 PASS`。`kmtsmoke` 的提交线程每 50 ms 提交一次，Escape 到达时组件通常已被提交唤醒，入口行一般是"已在 F0"一支。做完删去 `PowerCycleTest`，重启 GPU 设备。

### 第 8a 条：用 `gpudiag powercycle` 覆盖 F1 同步唤醒

1. 设 `GpuRtpm` = 2、`PowerCycleTest` = 1，`HwSch` 不设，重启 GPU 设备。启动日志有 `gpu rtpm: start: mode 2 (GpuRtpm 2), component 0 reports F0 only, idle 200 ms` 与 `power cycle test 1`。
2. 运行一次 `d3d12probe -compute`，记下末行。不动鼠标与键盘，空闲至少 1 s。
3. 运行 `pwsh -NoProfile -File <包>\gpudiag.ps1 powercycle`。输出有 `component 0 F1 after <n> ms, sending escape 0x813` 和 `powercycle: OK`，退出 0。同一命令的内核日志区间须满足以下三项。
   - 恰有一行 `gpu rtpm: escape POWER_CYCLE: component 0 was in F1 at entry (HwState OFF_KEPT, RtpmOff 1, engine 4): woken synchronously before it, now F0 (HwState FW_RUNNING, engine 1), status 0x00000000 in <us> us`，同一区间没有 `escape POWER_CYCLE: component 0 already in F0` 一行。
   - 紧挨入口行的前一行以 `gpu rtpm: component 0 F1 -> F0: ok in <us> us (stop)` 开头，切换行的 `<us>` 不大于 311000（组件 0 声明的 F1 `TransitionLatency` 为 311 ms）。入口行末尾的 `<us>` 只记读数。见 [design.md](design.md)“温重启的耗时”及 [reference.md](reference.md)“常量与取值”。
   - 入口行之后有 `escape POWER_CYCLE begin: mode warm` 与 `escape POWER_CYCLE done: mode warm, ... (status 0x00000000) ... (status 0x00000000)`，同一区间没有 `E` 行。
4. 再运行一次 `d3d12probe -compute`，末行应与本条第 2 步相同。
5. 删去 `PowerCycleTest`，重启 GPU 设备。

等待超时（退出 3）时，记录命令输出的计数与最后一行 `F1 -> F0` 的来源。入口行是 `already in F0` 时，记录它之前最后一行 `F1 -> F0` 的来源。来源为 `submit` 表示读到 F1 之后有提交唤醒组件。把读数记下来。

### 入口行的判读（第 7、8、8a 条，第二组同）

进 D3、停止设备、关机与电源循环测试之前，`RkgGpuRtpmSuspend` 在模式不为 0 时每次写一行入口行（原文见 [reference.md](reference.md)"日志行"）。第 7、8 条接受两支，均记录这一次经过的分支。第 8a 条要求经过同步唤醒一支。

| 入口行 | 判读 | 通过的条件 |
|---|---|---|
| `gpu rtpm: <入口>: component 0 was in F1 at entry (HwState OFF_KEPT, RtpmOff 1, engine 4): woken synchronously before it, now F0 (HwState FW_RUNNING, engine 1), status 0x00000000 in <us> us` | 同步唤醒已执行 | 紧挨它的前面有 `gpu rtpm: component 0 F1 -> F0: ok in <us> us (stop)`；`now F0`、`FW_RUNNING`、`status 0x00000000`；`<us>` 不大于 311000 |
| `gpu rtpm: <入口>: component 0 already in F0 at entry (HwState FW_RUNNING, RtpmOff 0, engine 1): no wake needed` | 进入时组件已在 F0，同步唤醒一支本次没有执行 | 入口行之前的日志里最后一行 `F1 -> F0` 的来源记下（开发板实测：重启 GPU 设备时停止设备之前约 150 ms 有一次桌面提交，来源 `submit`）；记"同步唤醒一支未覆盖" |

- 重启 GPU 设备时桌面要重画，`kmtsmoke -powercycle` 自带提交线程。第 7、8 条都落在"已在 F0"一支时，记录读数，按第 8a 条用 `gpudiag powercycle` 单独验证 F1 同步唤醒。该命令只读诊断量并发一次电源循环测试 Escape，不提交作业。
- 没有入口行、或一个入口写了两行，判失败。

### 第二组：驱动自管，硬件调度打开（`GpuRtpm` = 2，`HwSch` = 2）

9. 设 `HwSch` = 2（一次性打开，见 [硬件调度的挂起与复位](../../hw-scheduling/suspend-reset/README.md)"开关 HwSch"），重启 GPU 设备：日志有 `ddi: hardware scheduling DDIs hooked`。按第 3～7 条再做一遍（第 6 条不写 `EngineReset`，保持缺省 1，改核单引擎复位：硬件调度下驱动判出作业超时后报 `GPU_ENGINE_TIMEOUT`，日志有 `gpu rtpm: GPU_ENGINE_TIMEOUT reported`（第一次）与 `tdr: ResetEngine node 0: done`，其间没有 `F0 -> F1`；没有 `ResetEngine node 0 engine 0 -> STATUS_UNSUCCESSFUL (engine state 4` 一行；两次单引擎复位之间不设最小间隔，两个适配器各一次的挂起都由单引擎复位处理，`tdr: ResetEngine node 0: done` 不少于两行，没有 `tdr: ResetFromTimeout`；没有 `ResetHwEngine` 一族的 `E` 行；第 7 条的重启会把硬件调度关回，重启之后的 `-compute` 照内核态提交判）。F1 期间系统调了 `SuspendContext` 或 `ResumeContext` 时，日志里它们的行不触发 `F1 -> F0`（不唤醒）。

### 第三组：报告给系统（`GpuRtpm` = 1）

10. 设 `GpuRtpm` = 1（`VideoRtpm`、`DisplayRtpm` 不设），重启 GPU 设备：启动行 `… mode 1 (GpuRtpm 1), component 0 reported with 2 F states …`；`ddi: QueryAdapterInfo` 的类型 6 回 1、类型 7 回组件 0（两个 F 状态）；有 `power management state 2`（`STARTED`）；`gpudiag state` 的 `video_rtpm` 头一行末尾为 `gpu_rtpm 1`。
11. 空闲 60 s，再运行一次 `d3d12probe -compute`：系统下发了 F1 时，日志有 `F0 -> F1 … (system)` 与之后的 `F1 -> F0 … (system)`，`-compute` 末行与第 3 条相同，每次请求恰好一次完成回调（日志计数一致）；系统没有下发 F1 时按下文"本板不能运行的两项与替代判据"判。
12. 同时设 `DisplayRtpm` = 1，重启 GPU 设备：`disp.pwr: display power component reported as component 1 (…)`；组件 0 的应答与第 10 条相同。做完删去 `GpuRtpm`、`DisplayRtpm`，重启 GPU 设备，回到第 1 条的状态。

### 本板不能运行的两项与替代判据

本板没有电源引擎插件（PEP），也不能进系统睡眠。下面两项在本板上不能按原意运行，按替代判据判。

**系统下发的 F1（第 11 条）。**

- 现象：开发板实测，`GpuRtpm` = 1 时空闲 60 s 系统没有给组件 0 下发 F1；视频的三个 `ENGINE` 组件（`VideoRtpm` = 1）与显示组件（`DisplayRtpm` = 1）同样从未收到 F1。
- 原因：F 状态由电源管理框架决定，框架选状态时要用平台给出的电源域与时钟域信息："PoFx obtains system-wide information about the power and clock domains to which the component belongs." `[参考: ext-src/ms-ddi-pofx-setpowerstate/overview-of-the-power-management-framework.md:34]`。本板固件的 FADT 没有置 S0 低电量待机位，也没有 SoC 的电源引擎插件（[休眠平台前提](../../hibernate/platform/README.md)）。没有 PEP 时框架是否下发、多久下发一次 F1，说明页没有写；三类组件都收不到 F1，推断本板上框架不让组件离开 F0 `[推断]`。驱动一侧无法补上：PEP 是平台组件，与固件的 FADT 一起由平台提供。
- 替代判据：
  1. 第 10 条照判：组件 0 报两个 F 状态，系统发 `STARTED`（`power management state 2`）。这说明系统收下了组件 0 的登记。
  2. 系统请求之后的执行（工作项、判定、温断电与温重启、完成回调之前的全部步骤）与驱动自管共用同一个切换工作项与执行体，由第一组第 3～8 条覆盖；系统请求的入参与一次切换的动作判定由主机单测 `KMD-PWR-RTPM comp`、`plan` 两节覆盖。完成回调（`DxgkCbCompleteFStateTransition`）与停止设备的补调只在系统下发 F 状态时执行，本板上没有覆盖，记"本板不能运行"。
  3. 第 11 条只记读数："系统在 60 s 内没有下发 F1"，不判失败。`d3d12probe -compute` 末行仍须与第 3 条相同（组件一直在 F0，作业正常执行）。
- 需要真正省电时用 `GpuRtpm` = 2。

**系统睡眠之前的唤醒（D3 入口的同步唤醒）。**

- 现象：本板 S1～S3 不可用（固件是硬件精简 ACPI，没有 `_Sx` 对象），S0 低电量待机不实施，休眠能写完映像但恢复不了，且开休眠要改系统设置（[休眠平台前提](../../hibernate/platform/README.md)）。`DxgkDdiSetPowerState` 进 D3（入口行 `power D3`）在本板上只在开了休眠时出现。
- 替代判据：
  1. 电源循环测试（Escape `0x813`）走与 `DxgkDdiSetPowerState` 进 D3 相同的 D3 编排（`GpuAdapterPowerDownLocked` 与 `GpuAdapterPowerUpLocked`），并在同一位置（取 `CtlLock` 之前、紧挨 `RkgVidRtpmSuspend`）调 `RkgGpuRtpmSuspend`，入口行为 `escape POWER_CYCLE`。按第 8 条与"入口行的判读"判。
  2. 停止设备（第 7 条）调同一个函数，入口行为 `stop device`；关机（`shutdown`）同样。三个入口执行同一段代码，任一个入口写出"同步唤醒已执行"一支即覆盖这段代码。
  3. 先在开发板上运行 `powercfg /a`，记下 S1～S3 与"待机（S0 低电量）"不可用的原文，作为本项不能运行的依据。
- 开休眠时（休眠前设一次性启动项，见[休眠平台前提](../../hibernate/platform/README.md)"要开休眠的前提"）：空闲 60 s 让组件 0 进 F1，再 `shutdown /h`。下次进 Windows 后从上一轮的内核日志（D3 一支在拆除之后落盘，并存进注册表）里找入口行 `gpu rtpm: power D3: …`，按"入口行的判读"判。

### 硬件调度下的一组（`GpuRtpm` = 2，`HwSch` = 1）

开关取发布缺省：`HwSch` 为 1（没有这个值或缺省值 1 时 `StartDevice` 问系统，系统允许即声明），与[注册表总表](../../diagnostics/registry/reference.md)的缺省一致。切片 `KMD-PWR-RTPM:hwsch-on` 不写 `HwSch`（写缺省值只会多一次重启，判据检查也拒绝），用 `Needs` 要求板上已读到 `Parameters\HwSch` = 1，不是时整片 `SKIP`；用 `Switches` 设 `GpuRtpm` = 2 并重启一次 GPU 设备，之后照第一组第 3～5 条跑同一组读数与判据，多判三条：

1. 设备启动的日志有 `hwsch: switch 1, os allows 1 (query ok 1)`：开关读到 1，系统允许硬件调度。
2. 同一份日志有 `hwsch: hardware scheduling declared on node 0 (ContextSchedulingSupported 1, …)`：节点 0 声明了硬件调度。
3. `kmtsmoke` 的 `SMOKE-49 INFO step=idlegap_begin` 一行写 `path=hwqueue api=SubmitCommandToHwQueue`：每轮作业经硬件队列提交、等该队列的进度栅栏。

其余判据与第一组第 3～5 条相同（空闲进 F1、提交回 F0 各至少 9 次、`fail` 不变、`max_up_us` 不大于 311000、两次 `d3d12probe -compute` 末行相同、内核日志无 E 行）。硬件调度生效时桌面与系统的提交也会唤醒组件，来源为 `submit` 的 `F1 -> F0` 行按第 3 条记的写法不算诊断唤醒。`HwSch` 为 1 而系统不允许时后两条判 `FAIL`：那是开发板上的环境事实，不按驱动缺陷记。

### 100 轮以上的一组（`GpuRtpm` = 2，`HwSch` 不设）

`kmtsmoke -idlegap` 的 `-Rounds` 上限是 32（`KS_VR_MAX_ROUNDS`，与 `-VaReuse` 同一上限，见[开发板测试 › kmt 工具](../../../testing/board/kmt-tools/README.md)的空闲间隔一节），一片跑不到 100 轮。切片 `KMD-PWR-RTPM:idlegap-long` 连跑四次 `kmtsmoke-arm64.exe -idlegap 600 -rounds 32`（共 128 轮），判据：

1. 四次都 `RESULT pass=32 fail=0 exit=0`，各轮 `errors=0`。
2. `to_f1` 与 `to_f0` 各至少加 127：每轮一次温断电与一次温重启。
3. `fail` 不变；`max_up_us` 不大于 311000；`d3d12probe -compute` 末行与第 3 条记下的相同；内核日志有 `F0 -> F1 (idle)`、`F1 -> F0 (submit|ref …)` 与 `resumed for the runtime power on`，无 E 行。

600 ms 的出处与第一组第 5 条相同。预算按实测单轮约 1.5 秒推（第一组 10 轮约 15 秒），128 轮约 192 秒，加上两次 `-compute`、两次 `gpudiag state` 与两份日志采集约 260 秒，切片写 `Seconds = 360`。

### SD 卡写负载下的一组（`GpuRtpm` = 2，`HwSch` 不设）

`KMD-PWR-RTPM:idlegap-sdload` 是运行时上电偶发约 2 秒这一问题的回归片。不加负载时慢上电很稀（20 次里 1 次、64 次里 1 次），上面三片修没修好都可能通过；只插 SD 卡的系统上加了写负载，修前 8 次上电里 7 次超过 311 ms、最长 4.92 s，过 2 s 的那次触发了真实的整卡复位（2026-12-24 开发板实测，见 [design.md](design.md)"温重启的耗时"）。切片在后台起一个写负载（另一个 `pwsh` 进程，16 MiB 一块、写穿、每块后刷盘，文件到 64 MiB 从头覆盖，放在 `C:\rock5t\tmp\idlegap-sdload\`，结束时删干净），同时每 100 ms 量一次 4 KiB 写加刷盘的用时，跑一次 `kmtsmoke-arm64.exe -idlegap 600 -rounds 32`，前后各读一次 `gpudiag state`。判据：

1. `RESULT pass=32 fail=0 exit=0`。
2. `GPU-SDLOAD` 一行 `lat_ok=1 idlegap_ok=1 ok=1`：`max_up_us` 不大于 311000，`to_f1` 与 `to_f0` 各至少加 31，`fail` 不变，前后都在 F1。
3. 写负载真跑了：`SDLOAD-STRESS bytes=` 不为 0。`C:` 剩余不足 1 GiB 时不起负载，切片判 `INVALID`（不判 `PASS`）。
4. 内核日志无 E 行、页错误与超时恢复。

`SDLOAD-STRESS`（写负载的字节数、刷盘次数、写与刷盘的最长与 p99）与 `SDLOAD-SDLAT`（4 KiB 写加刷盘的 p50、p99、最长与超过 100 ms、500 ms 的次数）只记读数。开关与上面三片相同，分进同一组共用一次重启；`Seconds = 400` 大于 `idlegap-long` 的 360，运行器把它排在同组最后：它若失败（含整卡复位），不拖累同组别的片读 `max_up_us`。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module KMD-PWR-RTPM:default-on`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。开源版维持 `GpuRtpm` 缺省为 `0`（不翻为 2），四片切片通过 `Switches` 临时设 `GpuRtpm = 2` 验证驱动自管整域断电路径。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/gpu_rtpm_calc.h`、`gpu-win:driver/gpu_rtpm.c` | — |
| `unit-core` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `unit-kshim` | L2 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `default-on` | 切片 | `KMD-PWR-RTPM:default-on` | — |
| `hwsch-on` | 切片 | `KMD-PWR-RTPM:hwsch-on` | — |
| `idlegap-long` | 切片 | `KMD-PWR-RTPM:idlegap-long` | — |
| `idlegap-sdload` | 切片 | `KMD-PWR-RTPM:idlegap-sdload`（运行时上电偶发约 2 秒的回归片：SD 卡写负载下 32 轮） | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-29 | 30.0.1129.1724 | 不通过。第 1、2、10～12 条通过。第一组第 3～8 条：用户态驱动建设备之后空闲 50 ms 即断电，随后的建上下文按"引擎不是 `READY`"被拒（`engine state 4 (not READY) -> STATUS_DEVICE_NOT_READY`），`d3d12probe -compute` 末行 `RESULT pass=2 fail=14`，`-idlegap`、`-hang`、`-powercycle` 都停在建上下文；已改为断电期间放行建上下文（"入口归类表"建上下文一行）。第二组第 6 条：杀组报 `GPU_ENGINE_TIMEOUT` 之后 95 ms 空闲断电，`ResetHwEngine` 看到引擎 4 失败，系统改走整卡复位；已改为上报之后到复位做完之前不断电（"上报引擎超时之后"）。第 4、5、7 条的切换行在第 64 次之后不再写出，判据找不到行；已改为每次都写。温断电 345 次 0～64100 µs，温重启 342 次 0～76608 µs（`max_up_us` 76608，大于声明的 63000，是否改 `TransitionLatency` 待定）。系统没有给组件 0 下发 F1（第 11 条记读数） |
| 2026-12-12 | 30.26.1212.2 | `KMD-PWR-RTPM:default-on` 通过（开发板实测）。 |
| 2026-12-13 | 30.26.1213.2117 | `KMD-PWR-RTPM:idlegap-long`（128 轮连开关）通过（开发板实测，122.5 s）。 |
| 2026-12-17 | 30.26.1217.1818 | `KMD-PWR-RTPM:hwsch-on`（`HwSch=1` + `GpuRtpm=2`）通过（开发板实测：`to_f1=5->18`、`to_f0=4->17`、`fail=0`、`max_up_us=83221`、`idlegap` 10 轮与两次 `d3d12probe -compute` 全 PASS，klog 无 E 行）。 |

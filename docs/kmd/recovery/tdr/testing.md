# TDR 复位与重启的测试

本文写 TDR 的主机自测、开发板测试、判据、验证记录与未覆盖项。

## 1. 主机自测

复位的硬件步骤依赖真实 GPU 与固件，只能在开发板上验证；复位与重启的状态机由下面的内核状态机测试在电脑上核对。引擎复位 DDI 的等待与上限（步骤表、判定次序）是纯函数，在调度的主机单测里：

```
pwsh -NoProfile -File test\run-sched.ps1
```

结果：末行 `RESULT: PASS`；`KMD-RCV-TDR engine reset DDI waits and limits` 一节全部通过。输入里有开发板实测的一次自行复位（取门 18 µs、硬件步骤 21643 µs、补进与作废各 46 µs），以及在它之后 `ResumeHwEngine` 的 `PING` 到 100 ms 不应答、取门 1000 ms 拿不到、硬件步骤失败、自行复位取门超时各一行，期望都是在那一步失败返回。

### 内核状态机测试

`test/kshim/test_kmd_sched.c` 与 `test/kshim/test_kmd_sched_*.c`（共用头 `test_kmd_sched.h`，TDR 用例在 `test_kmd_sched_tdr.c`）与 `driver/` 下的源文件、内核垫片 kshim 一起编译成 x64 用户态程序，在电脑上运行 `ResetFromTimeout`、`RestartFromTimeout`、复位前后处理与退役表的生产代码，缺省开 AddressSanitizer。主机上没有 MCU 固件：测试按 `StartDevice` 启动引擎之后的样子把引擎置 READY，硬件不在，复位只做簿记，`RestartFromTimeout` 把引擎置 LOST。在途的提交用退役表上的项表示。kshim 在运行中核对 IRQL 与锁序；每个用例结束时核对池、页与映射 0 泄漏，线程回到 `PASSIVE_LEVEL` 且不持锁。

```
pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_sched [-IncludeKnownDefects]
```

结果：程序一段末行 `RESULT: PASS`，脚本末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)`。下表的用例缺省全部运行（`-IncludeKnownDefects` 仍接受，当前没有需要它才运行的用例）。不带 `-Only` 时运行全部程序。

| 用例 | 条件 | 期望 |
|---|---|---|
| `tdr-after-ping-timeout` | 调度线程的看门狗 ping 超时把引擎判死（原因 1），之后分页线程的 AS 命令超时（原因 4）又到达；随后调 `ResetFromTimeout` 与 `RestartFromTimeout` | 判死原因保持为 1；`ResetFromTimeout` 按原因 1 做复位前处理（固件不应答，不发 `TERMINATE`），返回之前叫醒调度线程；`RestartFromTimeout` 之后引擎为 LOST，TDR 与判死标志清零，`HwGate` 没有线程持有 |
| `tdr-mid-submit-hwgate` | 分页包的栅栏 5 清 TLB 失败、扣到复位之后，已完成的栅栏 6 排在它后面；一条线程持 `HwGate` 共享（提交、页错误处理与分页线程的 AS 操作这样持），另一条线程调 `ResetFromTimeout` | `ResetFromTimeout` 在 300 ms 内不返回，共享方放手之后才取得独占并返回，`HwGate` 回到没有线程持有；`RestartFromTimeout` 上报一次 `DMA_COMPLETED`，栅栏号为最后提交的 6，退役表清空 |
| `tdr-manual-reset-pending` | 引擎 `READY` 时排一次手动慢复位（`ResetPending` 置 1），随后另一条线程调 `ResetFromTimeout` 开始整卡复位；第三条线程占着 `CtlLock`，主线程再调 `RkgResetRun` | `RkgResetRun` 在 300 ms 内返回（不在 `CtlLock` 上等），`ResetPending` 清 0，日志有 `manual reset dropped before taking CtlLock` 一行，`HwGate` 没有线程持有；`RestartFromTimeout` 之后引擎为 LOST、`Tdr.Active` 为 0；再把引擎置 `READY` 请求手动复位时照常排队、置 `RKG_WAKE_RESET` |
| `tdr-then-remove` | 同上两个退役表项；`ResetFromTimeout` 之后系统不调 `RestartFromTimeout`，改为 `StopDevice` 与 `RemoveDevice` | `StopDevice` 经 `RkgTdrAbandon` 收回 TDR 状态，日志有 `TDR state cleared before teardown` 一行；退役表在 `RkgTdrAbandon` 里清空（`RkgRetireTdrAbandon`，不补报完成），用例结束时 0 泄漏 |
| `tdr-softreset-fail-injected` | 软复位本身会成功；`TdrSoftResetFail` 为 1（`StartDevice` 之后的样子） | `ResetFromTimeout` 的 HardRetry 多一行 `reset: fault injection TdrSoftResetFail 1`，把软复位的结论改成超时；随后脉冲一次 `SRST_GPU`、以总线空闲为闸门断电再上电、再软复位与 L2 上电（`HardCycled` 为 1），然后才重载固件（主机上没有固件，⑥ 以 `INVALID_DEVICE_STATE` 失败） |
| `tdr-softreset-fail-off` | 同一个现场，`TdrSoftResetFail` 为 0（缺省） | 没有注入行、不脉冲复位线、不断电源域：软复位成功即继续（⑥ 照样因主机上没有固件而失败） |
| `tdr-softreset-fail-not-tdr` | 软复位会成功的现场，`TdrSoftResetFail` 为 1，但 `Eng->Tdr.Active` 为 0（硬件调度 `ResetHwEngine` 的调用现场） | 直接调 `RkgResetSteps(HardRetry = TRUE)`：不注入、不写 `reset: fault injection TdrSoftResetFail 1`、不脉冲复位线、不写电源门、不写 `MCU_CONTROL = AUTO`，`HwState` 留在 `FW_LOADED`（⑥ 照样因主机上没有固件而失败） |

- `tdr-after-ping-timeout` 防止的两处缺陷：后到的原因覆盖了判死的原因，`ResetFromTimeout` 按它分流，向无响应的固件发 `TERMINATE` 并等满应答时限；`ResetFromTimeout` 返回之前不叫醒调度线程，判死期间暂存在无组队列上的提交要等下一笔提交或睡满才处理，系统在清理期等它们的进度栅栏。
- `tdr-manual-reset-pending` 防止的缺陷：整卡复位期间调度线程取到的复位请求被丢掉而 `ResetPending` 不清，此后手动复位的 0→1 不再成立（请求排不进），看门狗也因它非 0 不再 ping。用例覆盖 `RkgResetRun` 的放弃路径；调度线程调用它的那一处（`submit.c` 的 `Tdr.Active` 一支）在主机上不起线程，由代码核对。开发板上没有出现过整卡复位与手动复位的这种先后，用例的输入是设想的先后。
- `tdr-then-remove` 防止的缺陷：超时恢复之后停止并移除设备时，退役表条目泄漏。扣到复位之后的栅栏只有 `RestartFromTimeout` 清表时才放，停用与拆除都不清；引擎上下文释放之后，表项留在非分页池里（kshim 报 `KSHIM-LEAK`）。现在 `RkgTdrAbandon` 在收回 TDR 状态之后调 `RkgRetireTdrAbandon` 清表（不补报完成，与 `RestartFromTimeout` 同口径），用例缺省运行。
- 宿主窄头 `RkgHostTdrActive`（`driver/host_tdr.h`，实现在 `driver/core_state.c`，互锁读 `Tdr.Active`）：显示一侧由 `test_kmd_dispext` 的 `dispext-reset-tdr-active` 核，`Tdr.Active` 为 1 时显示引擎复位 `RkgDispEngineReset` 按 `RKG_DISP_RST_TDR_ACTIVE` 拒绝、一步不做，拒绝行逐字核（`pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_dispext`）；视频运行时电源一侧的推迟与拒绝在 `test_kmd_video` 里。

## 2. 开发板测试

工具是包内的 `kmtsmoke` 与 `gpudiag`。

1. 装上带 TDR 驱动的包，重启设备。
2. 按下文[造整卡复位](#造整卡复位)第 1 步把开关 `EngineReset` 写 0 并重启 GPU 设备，再运行挂死用例，让队列超过 `TdrDelay` 没有进展。开关缺省开时，同一用例只引出单引擎复位（`W tdr: ResetEngine node <n>: done …`），不走本节要测的整卡复位。

   ```
   kmtsmoke -Hang -HoldMs 3000 -Timeout 10000
   ```

3. 查看内核日志里的 TDR 序列。

   结果：`CollectDbgInfo` → `W tdr: ResetEngine node <n> engine <n> -> STATUS_UNSUCCESSFUL (escalate to adapter reset)`（系统每调一次写一行）→ `tdr: ResetFromTimeout` → `tdr: RestartFromTimeout done` → 设备仍可用。

4. 多上下文用例按同样的方式跑（开关仍为 0）。`-Contexts 4` 时应有 3 条连带与 1 条主因。做完按[造整卡复位](#造整卡复位)第 3 步把开关改回 1。

   ```
   kmtsmoke -Hang -Contexts 4 -HoldMs 3000 -GroupState
   ```

5. 软件调度下运行 `d3d12probe -hang`（`RK_D3D12=1`）检验应用收到设备移除。挂起超时终止组时，驱动暂停完成与抢占上报。Windows 首先尝试单引擎复位，只有该复位失败才升级整卡。

6. 软件调度下（`HwSch` 为 0，开关 `EngineReset` 取缺省即可）用故障注入制造整卡复位的路径。硬件调度下这条注入不升级整卡复位，见[造整卡复位](#造整卡复位)的最后一条。

   ```
   gpudiag engine fault 1
   ```

   随后用 `kmtsmoke.exe -Timeout 10000` 提交作业。引擎置 `Faulted` 后拒绝单引擎复位，Windows 升级整卡复位，`pre-reset` 的原因带 `(no terminate: FW unresponsive)`。用这一条路径核对整卡复位停扫描。

7. 跑 TDR 回归脚本，核对日志判据。

   ```
   pwsh -NoProfile -File tools\run-stage2-t4b.ps1
   ```

   结果：`RESULT: PASS`，TDR 对账项通过。

8. 走 CRU 硬复位与电源域一段（切片 `KMD-RCV-TDR:softreset-fail-hard-reset`）：`TdrSoftResetFail` = 1 让 TDR 的软复位在完成后判超时，`EngineReset` = 0 让挂死升级整卡复位，`HwSch` = 0 强制软件调度（硬件调度的 `ResetHwEngine` 不读 `EngineReset`）；三值写好后重启 GPU 设备。

   ```
   reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v TdrSoftResetFail /t REG_DWORD /d 1 /f
   reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v EngineReset /t REG_DWORD /d 0 /f
   reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HwSch /t REG_DWORD /d 0 /f
   pnputil /restart-device ACPI\RKCP3005\0
   kmtsmoke -Hang -HoldMs 3000 -Timeout 10000
   kmtsmoke -Timeout 10000
   ```

   结果：启动行有 `start device: TDR soft reset failure injection 1 (Parameters\TdrSoftResetFail;`；日志依次有 `reset: fault injection TdrSoftResetFail 1`、`reset: MCU halt + soft reset failed … pulsing a CRU SRST_GPU hard reset and retrying once`、`cru: SRST_GPU hard reset pulsed`、`reset: hard reset: GPU power domain cycled (bus idle granted`、`fw: MCU booted after`；随后那次 `kmtsmoke` 末行 `RESULT PASS`（整卡回到可用）。整卡复位期间桌面黑一次（P0 允许的每次设备重启一次）。最后删去三个开关并重启 GPU 设备复原；若总线空闲闸门不过、进 `BROKEN`，这次开机不能再继续后续切片，先整板重启。完整的切片段落在 `board-checks.psd1`，运行器在组末自动恢复开关。

   前提：挂死期间节点 0 上没有别的上下文提交（桌面静止）。调度抢占的 `DMA_PREEMPTED` 推进节点进展，`TdrDelay` 的计时从那一刻重开，桌面每秒呈现时系统一直不判超时，最后是驱动 5 s 的作业超时先杀组（[抢占的设计](../../scheduling/preemption/design.md#11.%20系统侧的复位条件)，第 11 节的结论与最后一条实测）。切片在挂死一步之后由电脑侧的 `tools/host/tdr-quiet.ps1` 读这一步的内核日志，写一行 `TDR-QUIET tdr=<0|1> maxgap_ms=<n> preempts=<n> resubs=<n>`：窗口从挂死组首次提交到系统开始复位（`QueryDependentEngineGroup`、`tdr: ResetFromTimeout`，`tdr=1`）或该组作业超时杀组，`maxgap_ms` 是首次提交、该组每次重提交、每行 `ddi: preempt fence` 与窗口终点相邻两个时刻之差的最大值。`tdr=0` 且 `maxgap_ms` 小于 2000 时判 INVALID（调度抢占每不到 2 s 就推进一次节点进展，`TdrDelay` 前提不成立），其余照常判。读数：12-25 通过的一次 `tdr=1 maxgap_ms=2037`；12-26 判 FAIL 的一次（副屏每秒呈现 1～3 次）`tdr=0 maxgap_ms=968`，5 s 里 26 次重提交。

> 注意：TDR 之后复位前打开的设备句柄全部失效。测试脚本要在 TDR 结束后另开设备。

### 造整卡复位

开关 `EngineReset` 缺省开：挂起由单引擎复位处理，不升级整卡复位；两次单引擎复位之间不设最小间隔，接连的第二次挂起同样由单引擎复位处理。要测整卡复位（`ResetFromTimeout`、`RestartFromTimeout` 与其中的显示一段）时，先把开关写 0。开关的取值与生效时机见[单引擎复位的注册表开关](../engine-reset/reference.md#2.%20注册表开关)。

1. 写开关并重启 GPU 设备。

   ```
   reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v EngineReset /t REG_DWORD /d 0 /f
   pnputil /restart-device ACPI\RKCP3005\0
   ```

   结果：内核日志有 `I start device: engine reset 0 (EngineReset; 1 = terminate only the groups with outstanding work on a timeout, 0 = whole adapter reset)`。

2. 引出挂起：`d3d12probe -hang`（`RK_D3D12=1`），或 `kmtsmoke -Hang -HoldMs 3000 -Timeout 10000`。软件调度与硬件调度（`HwSch` = 1）都适用：两种调度的复位 DDI（`ResetEngine`、`ResetHwEngine`）共用复位核心 `RkgEngineResetRun`（`driver/engreset.c`），开关为 0 时它一进入就返回 `STATUS_UNSUCCESSFUL`，系统随即升级整卡复位。

   结果：每次挂起有 `W tdr: ResetEngine node <n> engine <n> -> STATUS_UNSUCCESSFUL (escalate to adapter reset)`（系统每调一次写一行），随后 `E tdr: ResetFromTimeout: …`、`W tdr: ResetFromTimeout done in …`、`W tdr: RestartFromTimeout done (…)` 各一行。`d3d12probe -hang` 在每个渲染适配器上各挂起一次（每个一行 `D12P-HANG a<n> step=hang_submit PASS …`），开发板上有两个，一次运行整卡复位两次，相隔数秒；`kmtsmoke -Hang` 只在识别到的本项目适配器上挂起一次，整卡复位一次。

3. 恢复：把开关改回缺省 1，重启 GPU 设备。

   ```
   reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v EngineReset /t REG_DWORD /d 1 /f
   pnputil /restart-device ACPI\RKCP3005\0
   ```

   结果：启动行为 `I start device: engine reset 1 (EngineReset; …)`。

- 次数：`TdrLimitTime`（60 s）内第 6 次整卡复位蓝屏 `0x117`（[TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)）。`d3d12probe -hang` 一次运行就是两次整卡复位，手工多轮时每轮之间隔至少 60 s。
- 画面：每次整卡复位整屏黑约 1～2 秒，随后恢复桌面；`d3d12probe -hang` 一次运行黑两次，相隔数秒。每次只有一次变黑与一次恢复，不闪烁。
- 硬件调度下的例外：引擎已被看门狗的 ping 超时判死（原因 1）、仍在 `READY` 且没有整卡 TDR 时，`ResetHwEngine` 在 DDI 内自行复位引擎，不看开关；复位成功时写 `W hwq: reset hw engine node 0: engine faulted (reason 1): the driver reset it inside the DDI in <us> us …` 并返回成功，不升级整卡复位。`gpudiag engine fault 1` 注入的正是这种判死，所以硬件调度下它造不出整卡复位（第 3 节最后一行的判据按这一结果写）。死循环作业与永不满足的等待不让固件停止应答 ping，不进这条例外。

## 3. 判据

| 项 | 判据 |
|---|---|
| 复位完成 | `ResetFromTimeout done` 与 `RestartFromTimeout done` 各一条 |
| 时间预算 | 两段相加远小于 `TdrDdiDelay` 5 s |
| 组失效 | `pre-reset` 的 `groups lost` 与用例提交的组数一致 |
| 主因判定 | 每个在槽组一行主因或连带，计数与用例的未完成作业一致 |
| fence 收尾 | Restart 后 `fence completed` 等于 `submitted` |
| 引擎恢复 | 复位后的正常提交成功，`reset_count` 增加 1 |
| 判死标志 | Restart 后 `engine fault flag cleared by RestartFromTimeout` |
| 整卡复位对显示的要求 | 复位那一段有 `disp.tdr: scanout stop (tdr reset): …`，扫描光圈段缓冲的窗口为 `closed`，末尾为 `latched`；`ResetFromTimeout -> 0x00000000` 之后没有 `vopmmu: grp[01] fault:` 与 `overlaps active scanout` |
| 复位之后重启 GPU 设备 | `fw: MCU booted after`，问题码 0；停止设备时没有 `active fault … cleared by force reset` |
| 硬件调度下的注入（`HwSch` = 2，`gpudiag engine fault 1`） | 110 s 内有 `ResumeHwEngine` 或 `tdr: RestartFromTimeout done`；Linkr 截图是桌面；没有恢复时，`hwq: engine reset round 1 step …` 的进度行指出停在哪一步，落盘日志里系统运行时间不回退（没有重启） |

## 4. 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-11 | 0.0.1011.9 | `-Hang` 不蓝屏，TDR 全程走完 |
| 2026-10-11 | 0.0.1011.35 | 三次真复位，Reset 4.6～8.0 ms，Restart 22.9～29.6 ms |
| 2026-10-11 | 0.0.1011.127 | 槽上组被 `TERMINATE`，`1 groups lost`，Reset 13～14 ms |
| 2026-10-11 | 0.0.1011.203 | 3 个连带 + 1 个主因，4 组失效；引擎判死注入路径 2.19 s 进入 TDR |
| 2026-10-11 | 0.0.1011.422 | 回归 60 步 0 FAIL，TDR 对账 4 项通过 |
| 2026-11-29 | 30.0.1129.801 | 失败：`ResetFromTimeout -> 0x00000000` 之后 0.4～1.0 ms 内三笔 `pg unmap_aperture` 撤下光圈段的分配（`0x40000000`、`0x40818000`、`0x41030000`，各 2072 页）；返回之后 3.4 ms，显示 IOMMU 组 0 越界读页错误（IOVA `0xa4f3e140`），没有 `overlaps active scanout` 行；停机交回时组 0 由强制复位清零，重启 GPU 设备时固件启动超时 |
| 2026-11-29 | 30.0.1129.954 | 通过。整卡复位 3 轮（`d3d12probe -hang`，`HwSch` 为 0）：每轮 `RESULT pass=16 fail=0`，`tdr: ResetFromTimeout done` 与 `RestartFromTimeout done` 各 1 行；复位那一段有 `disp.tdr: scanout stop (tdr reset): 1 window(s) closed … latched`（等待 15～26 ms）；`ResetFromTimeout -> 0x00000000` 之后 `vopmmu: grp[01] fault:` 与 `overlaps active scanout` 0 行；之后重启 GPU 设备三轮都 `MCU booted`、问题码 0，复位后 `-compute` 16/0 |

## 5. 未覆盖项

- CRU 硬复位加电源域一段在开发板上没有读数（板上的内核日志只有一次脉冲、电源域一段一次也没有）。注入切片 `KMD-RCV-TDR:softreset-fail-hard-reset` 覆盖这一段，本项的 `verify_tier` 因此是 L3。
- D3 睡眠分支的 `RkgTdrAbandon` 没有走到，缺睡眠场景的用例。
- `TdrLimitCount` 的 `0x117` 路径没有触发：三次 TDR 都在 12 s 内，不到 1 分钟 5 次。
- 判死后的路径下 dxgkrnl 没有调 `QueryEngineStatus`，该分支只有单测层面的把握。
- 手动慢复位的完整流程（`ENGINE_CTL` 的 `RESET` 拿到 `CtlLock`、做完 ②～⑦）没有专门用例：它只在排障时用过。整卡复位期间放弃这一次请求的判定由 `tdr-manual-reset-pending` 覆盖。

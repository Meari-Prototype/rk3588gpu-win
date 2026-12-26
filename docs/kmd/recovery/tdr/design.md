# TDR 复位与重启的设计

本文写整卡复位的三个微模块：Windows TDR 的两段、驱动内一条慢复位控制流。三者共用同一份硬件步骤，控制流不同。

## 概述

- 内部触发（看门狗 ping 失败、CSG ack 超时、清缓存超时、AS 超时、命令流不可恢复、MCU 页错误）不自己复位。驱动把引擎置为 `Faulted`，停止上报完成，等 Windows 的 TDR 接手（`RkgResetRequest`）。
- 原因是手动复位（`RKGPU_RESET_MANUAL`）时，仍排调度线程的慢复位 `RkgResetRun`，供诊断与故障注入后逃生。
- Windows 的 TDR 分两段，分工按 WDK：`ResetFromTimeout` 复位 GPU；它返回之后驱动的大部分函数可以再被调用，系统开始清理（驱动在清理期间尽量不访问 GPU）；清理结束之后系统调 `RestartFromTimeout`，通知驱动恢复渲染 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:19-38]。
- 因此 `ResetFromTimeout` 做完全部硬件工作（①～⑦），`RestartFromTimeout` 只恢复调度（⑧）与补报。两段之间驱动处于常态：`HwGate` 不被持有，引擎已复位、状态为 `RESETTING`，不调度 GPU 作业，系统清理期送来的分页记录仍在 CPU 上执行。
- 硬件步骤 ②～⑦ 只有一份（`driver/reset.c` 的 `RkgResetSteps`），照 panthor 在一个工作项里做完复位前、固件复位与复位后三步 [参考: linux/panthor/panthor_device.c:125-147]。TDR 与慢复位都调它。
- 复位后的固件重装与回到 D0 的冷、温两条路径不是一回事：⑥ 用原池与原页表重装全部段；回 D0 的冷路径用主机侧镜像副本重装池与页表，温路径复用同一段 `GpuFwReloadAndStart`。见[固件重载](../../firmware/reload/README.md)。

## 硬件调度下的差别

硬件调度（`HwSch` = 1）打开时，Windows 对引擎挂死先走引擎级恢复，整卡复位只在升级时才来；本文件的两段与硬件步骤本身不变：

- 引擎级恢复的入口是 `DxgkDdiResetHwEngine`，成功后系统重新打开引擎中断并调 `DxgkDdiResumeHwEngine`；驱动要在前者里对受复位影响的运行上下文调 `DxgkCbInvalidateHwContext`，系统把它们所在设备置成出错、不再提交 [SDK: nc-d3dkmddi-dxgkddi_resethwengine.md、nc-d3dkmddi-dxgkddi_resumehwengine.md]。见[上下文挂起恢复与引擎复位](../../hw-scheduling/suspend-reset/design.md#kmd-hws-susp-eng-引擎复位与恢复)。
- 作废由驱动做，系统不替驱动作废：说明页要求 `ResetHwEngine` 对"all running contexts that were affected by the GPU engine reset operation"调 `DxgkCbInvalidateHwContext`，"The OS will invalidate these context devices (set them in error) and won't perform future submissions" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resethwengine.md:65]；没被作废的上下文在 `ResumeHwEngine` 之后仍然参与调度（同一页第 67 行）。开发板实测印证后一条：被终止的组没有作废时，系统在 `ResumeHwEngine` 之后继续向它提交，应用取得的设备移除原因是 `S_OK`。
- 驱动的作废规则（`RkgHwqResetInvalidatePlan`）：被这一次复位终止的组与先前被作业超时杀掉、带"待作废"标记的组都作废，不论复位是系统先判超时直接调 `ResetHwEngine`（开发板实测：挂住约 2.3 秒，早于驱动的作业超时 5 秒），还是驱动的作业超时杀组之后报 `GPU_ENGINE_TIMEOUT` 再由系统调。回调的上下文句柄是系统交给 `DxgkDdiCreateContext`（或 `CreateHwContext`）的运行时句柄 [SDK: shared/d3dkmddi.h:8302-8309]，见[上下文挂起恢复与引擎复位 › 作废用的上下文句柄](../../hw-scheduling/suspend-reset/design.md#作废用的上下文句柄)。
- 作废之后的提交：系统不再向被作废的上下文提交（上一条原文），驱动不需要另行拒绝。作废之前已经到达、组已不能收活的提交仍带错完成并照序推进进度栅栏：系统按栅栏判引擎进展，不推进它会再判超时 `[推断]`；回 `STATUS_INVALID_PARAMETER` 拒绝同样会让系统把设备标成出错（dxgmms2 反汇编结论，见[硬件队列提交](../../hw-scheduling/hwq-submit/design.md#KMD-HWS-SUB-STAGE%20提交入队与作业交接)第 2 步），但那是提交入口的参数错误通道，引擎复位的约定是作废回调。
- 判死原因 1（固件 ping 超时）与原因 2（CSG 应答超时）的引擎由 `ResetHwEngine` 在本 DDI 内自行复位（与本文的 ②～⑦ 同一份 `RkgResetSteps`），不再返回失败、升级为整卡复位：升级后的清理期在硬件调度下无法完成、系统不调用 `RestartFromTimeout`，之后关机时停止响应（开发板实测两次注入：`ResetFromTimeout -> 0x00000000` 之后内核日志只剩 `load` 与 vsync 行，系统清理期的第一笔分页没有作为提交送到驱动；0x9F 子码 4 的一份转储里同一段表现为 `PurgeAllSegments` 等一条系统命令的进度栅栏、`RestartFromTimeout` 一直没来）。判读与依据见[上下文挂起恢复与引擎复位 › 硬件调度下的复位调用约定](../../hw-scheduling/suspend-reset/design.md#硬件调度下的复位调用约定)。
- 整卡复位仍然会发生（判死原因 2..6、引擎 `LOST` 升级等）：两段之间清理期里，系统已替它完成的暂存提交（复位前暂存、栅栏内存已到位）不再执行，其余正常执行，见[上下文挂起恢复与引擎复位 › 整卡复位的清理期](../../hw-scheduling/suspend-reset/design.md#整卡复位的清理期)。

## 硬件步骤 ②～⑦

调用者持 `HwGate` 独占、引擎已是 `RESETTING`、JOB 与 MMU 中断已屏蔽。

1. ②③ `RkgSchedPreReset(Eng, Reason)`：在槽组尽力 `TERMINATE`、解绑、正在执行与待发的作业带错完成、判主因与连带、逐组写日志。见[上下文与 fence](#上下文与%20fence)。
2. ④ `GpuFwResetHalt`：停 MCU、清缓存、软复位、L2 上电。TDR 路径上失败时先调 `GpuCruHardReset` 脉冲一次 `SRST_GPU`（置 `Tdr.HardReset`），再重试一次；慢复位不补硬复位。仍失败则记一行 `E`，复位失败。
3. ⑤ `RkgVmReleaseAllAs(Eng, FALSE)`：所有用户 AS 只改账面，视为释放。
4. ⑥ 未失败时 `GpuFwReloadAndStart`（AS0 重启、段重拷、MCU 启动）再 `RkgEngineMapIfaces`（重读 CSG/CS 接口）。失败记一行 `E`，复位失败。
5. ⑦ `RkgSchedPostReset(Eng, Failed)`：补做清空仍占着的槽并置 DEAD；未失败时唤醒调度线程。

`Tdr.Stage` 记最近完成的步骤号：不小于 4 表示软复位已完成，不小于 6 表示固件已重载。

## KMD-RCV-TDR-STOP 停止阶段

### 触发条件

- Windows 判定 GPU 节点停止响应后，调 `DxgkDdiResetFromTimeout`（`RkgDxgkResetFromTimeout`）。系统保证本 DDI 与其它 DDI 互斥，期间 ISR 与 DPC 仍会来。
- 入口先计数、记现场行、落盘，再对 `Tdr.Active` 做 0→1 的 `InterlockedCompareExchange`。已有 TDR 正在执行时记一行 `W` 并返回成功，不再动作。

### 流程

1. 显示，在 `HwGate` 独占与 GPU 复位之前，按以下次序。这一段收在 `driver/dispout_core.c` 的 `RkgDispTdrReset`（重启阶段的那段是 `RkgDispTdrRestart`），`ddi_tdr.c` 的两个 DDI 只各调一次门面：
   - 取 `Disp->Lock`，置复位期间的标记 `Disp->Reset.TdrDisplayHold`（`RkgDispTdrLockEnter`，写一行 `disp.tdr: display lock taken (tdr reset)`）。下面清队列、关叠加窗口、关扫描光圈的窗口与清帧长引擎四步都在锁里。原因与持有方见下面“显示一段持 `Disp->Lock`”一节。
   - 清硬件翻转队列（`RkgDispHwfqFlush`，丢弃、不写日志）。硬件调度打开时，帧开始中断按目标时刻回放队列里的项，回放写窗口表、扫描地址与 `CFG_DONE`，可以重开已关的窗口，也可以在下面两步读完窗口状态之后把窗口换到光圈地址。队列在中断同步里清空，之后中断没有可回放的项；本 DDI 与其它 DDI 互斥，执行期间系统不交新的翻页 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:21]`。
   - 关两个口上还开着的叠加窗口、清多平面记录（`RkgDispMpoPlanesReset`）。
   - 读窗口之前，先在出帧的口上等未锁存的提交自清（预算与关窗的等待相同）。窗口寄存器在本口 `CFG_DONE` 自清之前读回的是生效的旧值；清空之前已回放、未锁存的一笔，或上一步关叠加窗口发的一笔，要先生效，读回的才是返回时的状态。有在等的提交时写一行 `disp.tdr: scanout stop (…): cfg_done pending on vp mask … before the window read`，等不到时这一行为 `W`。出帧的口按纯函数 `RkgDispCalcVp2Scanning` 判：第一个口要有可用的固件扫描地址（已接管）、不在不出帧态（`PortPowerOff`、`Port0LeftOff`、`Port0VpStandby` 三项都为 0，与 `RkgDispCalcPort0NotScanning` 同一判据）、并且 VP2 的 `DSP_CTRL` 读回不带待机位 bit31；第二个口看点亮记录、关停与 VP1 的待机位。`Port0VpStandby` 是 PHY0 不出像素时钟的软件标记（接管时按 PHY0 的快照置，复位 PHY0 时置），此时 VP2 不在帧起点取影子寄存器，本口提交位不会自清：这一支判为不出帧，不等，也不写上面那一行——否则白等满等待预算，并在硬件没有缺陷时写出 `NOT latched`。页错误注入的选口、平面全关的口就绪与平面全关等不等本口 `CFG_DONE` 都调同一个纯函数。
   - 关掉扫描地址在光圈之内的窗口（桌面与叠加，含色度地址与 AFBC 的 `AFBCD_HDR_PTR`），在出帧的口上等 `CFG_DONE` 自清（`RkgDispTdrScanStop`）。本 DDI 返回时 GPU 不得再读写任何内存，系统在返回之后立即撤下光圈段的映射；窗口还在扫描时 AFBC 解码器会读哑页、拼出越界地址，显示 IOMMU 组 0 停在页错误态。经恒等窗口的固件画面与驱动自管区的光标照旧扫描。等不到锁存只写一行 `W`，返回值不变。判定与等待见[光圈段 › 关窗锁存先于撤下映射与 UNMAP 在扫核对](../../memory/scanout-segment/design.md#关窗锁存先于撤下映射与-unmap-在扫核对)。
   - 同一步在显示 IOMMU 就绪时给三个目标（两个 HDMI 口与目标 2）置整卡复位关窗标记（`Disp->Reset.TdrDeskHold`，按目标号每个目标一份，写一行 `disp.tdr: scanout stop (tdr reset): desktop windows held for the first flip after the reset (TdrDeskHold 1 on ports 0, 1 and target 2)`）。复位之后桌面窗口只由这个目标第一笔写本目标窗口的翻页在写新地址的同一笔里按可见状态打开；在那之前可见性打开、休眠恢复的重放（含推迟的点亮工作项）、口电源开的扫描一步、第二个口绑定与目标 2 提交时点亮 VP0 都不在旧地址上开窗。标记不由重启阶段清：重启时地址寄存器里仍是旧地址。规则见[翻页 › 整卡复位之后桌面窗口的重开](../../../display/scanout/flip/design.md#整卡复位之后桌面窗口的重开)。
   - 可变刷新率的帧长引擎清成名义模式（`RkgDispVrrReset`，保留时序）：超时恢复不改显示时序，下一次帧开始把拉长的帧长写回名义值。它经中断同步写状态，不取 `Disp->Lock`，在锁内调用。规则见[可变刷新率 › 拉长前肩的引擎](../../../display/scanout/vrr/design.md#dsp-scan-vrr-eng-拉长前肩的引擎)。
   - 放 `Disp->Lock`（`RkgDispTdrLockLeave`）。标记留着，到重启阶段才清。
   - 全部输出都关时放显示组件的引用（`RkgDispPwrRelease`）。它取 `PwrLock`、调 `DxgkCbSetPowerComponentIdle`；持 `Disp->Lock` 时不调系统回调，这一步排在放锁之后。
2. 清 `Tdr.Stage`、`Tdr.Failed`、`Tdr.HardReset` 与 `Tdr.Vm`。
3. 定原因：引擎已判死时取 `FaultReason`，否则取 `RKGPU_RESET_TDR`。原因决定 ②③ 发不发 `TERMINATE`。
4. 记 `Tdr.T0`，发 ETW 进入事件。等运行时电源正在进行的切换（`RkgRtpmHubTdrQuiesce`：组件 0 与视频两段，共用从 `Tdr.T0` 起算的 3000 ms，按事件醒）。引擎不在 `OFF` 时停看门狗（`RkgWatchdogStop`）。
5. ① 拿 `HwGate` 独占（`RkgHwGateExclusive`）。调度线程的内部复位若在途，它持门做完 ⑧ 才放，独占到手时引擎状态是它的终态。
6. ①' 把引擎状态从 `READY` 换成 `RESETTING`，换之前读到的值记进 `Tdr.SavedState`。只有它是 `READY` 才继续。
7. 硬件在 `FW_RUNNING` 时把 JOB 与 MMU 两个中断屏蔽写 0；不在运行态时记一行 `W`，硬件步骤按失败处理（只做簿记步骤）。
8. ②～⑦ 调 `RkgResetSteps`，结果写进 `Tdr.Failed`。
9. 写 `done` 行：耗时、停在哪一步、`failed`、`hard reset`，肇事组的虚拟机归属（宿主进程不加后缀）。
10. 复位视频单元（`RkgVidTdrReset`，只按引擎复位；视频的运行时电源切换已在第 4 步等过），放 `HwGate`，落盘，发 ETW 退出事件。

- 进入时引擎不是 `READY`（`OFF`、`LOST`）时跳过 ②～⑦，记一行 `W`。`Tdr.Active` 仍是 1，`RestartFromTimeout` 按 `SavedState` 跳过 ⑧ 并补报。
- 中断屏蔽、`READY` 与看门狗都留给 `RestartFromTimeout`：清理期间不调度 GPU 作业，也不需要固件事件。

### 返回之前对显示的要求

WDK 对本 DDI 的要求原文："The DxgkDdiResetFromTimeout function resets the graphics processing unit (GPU) after a hardware timeout occurs and guarantees that the GPU is not writing or reading any memory by the time that DxgkDdiResetFromTimeout returns." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resetfromtimeout.md:48]

返回之后系统立即开始清理。分页在光圈段的分配，由 `DxgkDdiBuildPagingBuffer` 的 `DXGK_OPERATION_UNMAP_APERTURE_SEGMENT` 撤下映射 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:26-32]。开发板实测：返回之后约 0.4 ms 起，三笔 `UNMAP` 撤下光圈段中各 2072 页的分配。

本驱动的可上屏缓冲放在光圈段，VOP2 经显示 IOMMU 读取这些缓冲。因此，VOP2 对光圈段的读取也计入这条要求：

- 当本 DDI 返回时 VOP2 仍在扫描光圈段的缓冲时，系统撤下映射，表项改指哑页。AFBC 窗口从哑页读超块头、拼出光圈之外的地址，显示 IOMMU 组 0 停在页错误态，每帧重复页错误。
- 组 0 停在这种状态、随后在停机交回时被强制复位之后，下一次重启 GPU 设备时固件启动超时（开发板实测三次失败三次）。判读见[MCU 启动的排障 › 固件启动超时且无故障位的前提](../../firmware/mcu-boot/troubleshooting.md#固件启动超时且无故障位的前提)。

因此，流程第 1 步在返回之前关掉扫描光圈段缓冲的窗口，并在出帧的口上等关窗锁存。关窗的判定、日志行与故障判读见[光圈段的排障](../../memory/scanout-segment/troubleshooting.md)中以"整卡复位（`ResetFromTimeout -> 0x00000000`）之后数毫秒内"开头的一行。

### 清理期（两段之间）

- `HwGate` 不被持有。页错误、提交、收尾与诊断路径的共享获取都只在 `ResetFromTimeout` 执行期间等门，等待有界。
- 调度线程看到 `Tdr.Active` 时，取到的页错误位与抢占请求属于复位前的现场，作废；加锁段因状态不是 `READY` 整段跳过，不绑槽、不推作业；无组队列（系统与 GDI 上下文）上的提交仍在 CPU 上执行，退役表仍正常推进。
- 同一次醒来里取到的复位请求（`RKG_WAKE_RESET`）交给慢复位的 `RkgResetRun`，它看到 `Tdr.Active` 非 0 就不取 `CtlLock` 地清掉 `ResetPending` 并写一行 `W`。这一段排着或到达的手动复位请求因此不会把 `ResetPending` 一直留着——留着的话此后手动复位的 0→1 不再成立（`RkgResetRequest` 只在它为 0 时排队），看门狗也因它非 0 不再 ping；放弃点提前到取锁之前，是为了不让清理期的提交在 `CtlLock` 上等（持有方可能是最多占 2 s 的诊断 Escape）。
- 系统在这一段建设备、建上下文、送分页记录并等它们的进度栅栏推进；栅栏不推进它就不调 `RestartFromTimeout`。见 [TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)。

### 并发与加锁

- IRQL：PASSIVE。dxgkrnl 的互斥与期间仍放行的 DDI 见 [TDR 与引擎复位 › 调用约束](../../../external/dxgkrnl/tdr.md#调用约束)与[期间仍会来的调用](../../../external/dxgkrnl/tdr.md#期间仍会来的调用)。
- 两个 TDR DDI 都不拿 `CtlLock`：慢复位持 `CtlLock` 再拿 `HwGate` 独占，TDR 已持 `HwGate` 时再拿 `CtlLock` 会反序。
- `HwGate` 独占只在 `ResetFromTimeout` 内持有，返回前放。
- ②③ 与 ⑦ 在 `SchedLock` 下改槽表与组状态，不拿 `CtlLock`。

### 显示一段持 `Disp->Lock`

本 DDI 与其它 DDI 互斥，这是系统对它自己发起的调用的保证 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:13-30]`；驱动自己建的线程与工作项仍然运行 [推断]。其中热插拔线程的链路重建持 `Disp->Lock` 关第二个口，它是最后一个出帧的口时随帧关 Cluster 域（`RkgDispPwrPdOffBeforeStandby`），再点亮、重开桌面窗口。关窗先核电源域、再读写窗口块，两步之间可被它插入。显示一段因此整段持 `Disp->Lock`，并置复位期间的标记：

- 标记 `Disp->Reset.TdrDisplayHold` 在 `ResetFromTimeout` 取锁之后置 1，在 `RestartFromTimeout` 的显示一段放锁之前清 0。系统在复位之后不调 `RestartFromTimeout`、直接停设备时，`RkgDispStop` 在停下热插拔线程之后清 0（写一行 `disp.tdr: TdrDisplayHold cleared by the device stop`）；`RkgDispStop` 是停设备 `RkgDispDestroy` 与停机交回两条路径的公共一步。
- 标记置着时，链路重建延后到标记清掉之后，不计入重建次数（规则见[热插拔 › 整卡复位期间延后链路重建](../../../display/monitors/hotplug/design.md#整卡复位期间延后链路重建)）。两次 DDI 之间系统撤下光圈映射、逐出主表面 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:26-33]`，那时重建的图层一步会在旧地址上重开第二个口的桌面窗口 [推断]。
- 取锁无限等待。前提是每个持有方在持锁期间都不等系统回调、GPU 或另一个 DDI，否则复位一直等待，直到系统判 DDI 超时。DDI 线程不在清单里：系统不在本 DDI 执行期间调它们。ISR 与 DPC 拿不了这把 `KMUTEX`。

持锁的驱动线程与工作项（核对方法：从每个入口沿调用链展开，列出 `Disp->Lock` 临界区里能走到的等待）：

| 持有方 | 持锁做什么 | 持锁期间的等待 | 结论 |
|---|---|---|---|
| 热插拔线程 `RkgDispHpdThread`（`dispout_hpd.c`） | SCDC 守护取输入、重写与链路重建；第二个口接上与关输出（`RkgDispPort1Connect`、`RkgDispPort1Off`）；EDID 重读；第一个口插拔的处置；DRM 信息帧重写；测试开关；目标 2 的接上、断开与 HDR；第一个口延迟断开的上报登记 | 本口 `DdcLock`（持它的路径不拿 `Disp->Lock`）；DDC、PHY 锁相、`CFG_DONE` 等有上限的寄存器轮询与 `KeDelayExecutionThread`；`DxgkCbSynchronizeExecution`（与 ISR 串行，不等系统的其它线程）；`vopmmu.c` 的写表互斥体（叶子锁，不拿别的锁）；日志落盘的文件互斥体与文件写入 | 不等系统回调、GPU 与 DDI。上报连接态（`DxgkCbIndicateChildStatus`、`DxgkCbIndicateConnectorChange`）与取放显示组件的引用（`PwrLock`、`DxgkCbSetPowerComponentActive`/`Idle`、等 F0）都在放锁之后 |
| 第一个口延迟断开的工作项 `RkgDispHpdPort0DiscWorkRoutine`（`dispout_hpd.c`） | 与热插拔线程同一个排空函数 | 同上一行 | 同上；上报在放锁之后 |
| 10 秒重写回线程 `RkgDispModePort0RetryThread`（`dispout_mode.c`） | 与取消事件一起等锁（`KeWaitForMultipleObjects`）；持锁按快照写回第一个口（`RkgDispModeRestoreBody`）、重绑光标、重装颜色表 | PHY 锁相与控制器时钟的有上限轮询；`DxgkCbSynchronizeExecution`；`vopmmu.c` 的写表互斥体；日志落盘 | 不等系统回调、GPU 与 DDI。不经电源步骤表，不开关 Cluster 域；写回的窗口地址是固件帧缓冲，经恒等窗口扫描，不在光圈之内 [推断] |
| 硬件翻转队列保持位的工作项 `RkgDispHwfqHoldWorker`（`dispout_irq.c`） | 改中断镜像与三个 VP 的 `INT_EN` | 无 | 不等 |
| F 状态的工作项 `RkgDispPwrWorkRoutine`（`dispout_pwr.c`） | `RkgDispPwrSwitch`：F1 只读核对，F0 打开 Cluster 域并轮询状态位 | 有上限的寄存器轮询 | 不等；`DxgkCbCompleteFStateTransition` 在放锁之后 |
| 推迟的点亮工作项 `RkgDispPwrUpRoutine`（`dispout_pwr.c`，走 `RkgDispResumeRun`） | 恢复判定与重放（两个口的恢复表、桌面窗口重写、显示 IOMMU 恢复） | 有上限的寄存器轮询；`DxgkCbSynchronizeExecution`；`vopmmu.c` 的写表互斥体；日志落盘 | 不等。取引用与等 F0、收掉重写回线程都在取锁之前；隐藏的源关平面（`VisLock`）与放引用在放锁之后 |
| 音频通知的工作项 `RkgDispAudioNotifyWorker`（`dispout_audio.c`） | 不取 `Disp->Lock` | — | — |

GPU 一侧的线程（调度线程、DVFS 线程、日志落盘线程、CPU 事件工作项、视频复位工作项）与看门狗定时器不调取这把锁的显示函数。

复位期间只延后链路重建。上表其余动作只与显示一段串行、不延后：第二个口拔掉的关输出与目标 2 的断开不开窗口；10 秒重写回把第一个口写回固件帧缓冲，地址经恒等窗口、不在光圈之内；推迟的点亮按记录重写桌面窗口，它在适配器回到 D0 之后排出，可能落在两次 DDI 之间或复位之后、第一笔翻页之前，这时记录若仍是复位前的地址（整卡复位关窗标记为 `OLD`），重写不做（见上面流程第 1 步）。

### 与整个 GPU 运行时电源切换的互斥

整个 GPU 的运行时电源（组件 0）在切换工作项里温断电与温重启，第 2～4 步与温重启不持 `HwGate`。`ResetFromTimeout` 在置 `Tdr.Active` 之后、停看门狗与取 `HwGate` 独占之前调 `driver/rtpm_hub.c` 的 `RkgRtpmHubTdrQuiesce`，一处等两段：先等组件 0 的切换（`RkgGpuRtpmTdrWait`），再等视频节点的切换（`RkgVidRtpmTdrWait`；视频的切换链不取 `HwGate`），两段共用从 `Tdr.T0` 起算的截止时刻（+ 3000 ms，`RKG_TDR_RTPM_QUIESCE_MS`：`TdrDdiDelay` 5 s 减去下面"时间预算"一节复位自身的约 1.6 s，向下取整到 1 s），各按本域的静默事件（`GPU_DEVICE.RtpmHub.Quiet[]`）醒，到时写一行 `E` 并继续：复位随后取 `HwGate` 独占，与切换中持 `HwGate` 独占的步骤串行，切换中不持 `HwGate` 的步骤期间引擎不是 `READY`，复位不访问硬件；切换工作项先写 `Switching`、后读 `Tdr.Active`，看到复位时拒绝下电、推迟上电，推迟的上电由 `RestartFromTimeout` 末尾的 `RkgGpuRtpmKick` 再排。整卡复位落在 GPU 断电期间（引擎 `SUSPENDED`、`RtpmOff` 为 1）时不访问寄存器，挂起保留的组不终止，只把断电期间到达的作业带错退役：先用 `RkgHwqDrainSubmitLocked` 把硬件队列待发表里的作业摘到各队列的待发链，再逐队列 `RkgQueueFailJobsLocked`（内核态提交的栅栏由 `RestartFromTimeout` 补报，硬件队列的进度栅栏当场推进）；组件仍在 F1。细节、组不终止的理由与切换全程超时的逐项求和（对照记录）见[运行时电源组件的设计](../../power/runtime-pm/design.md)的 `KMD-PWR-RTPM-GATE`。

## KMD-RCV-TDR-BOOT 重启阶段

### 触发条件

- 系统在清理结束之后调 `DxgkDdiRestartFromTimeout`（`RkgDxgkRestartFromTimeout`）。
- 入口先计数，读 `Tdr.Active`。为 0 时只记一行 `W`，跳过状态段，仍做 fence 补报。

### 流程

1. 记入口行：`Tdr.Stage`、`Tdr.Failed`、`Tdr.HardReset` 与硬件状态。显示一段同停止阶段的次序：取 `Disp->Lock`，先再清一遍硬件翻转队列，再关一遍叠加窗口、清多平面记录，再清一遍帧长引擎（`RkgDispVrrReset`，同停止阶段），清复位期间的标记（写一行 `disp.tdr: display lock released (tdr restart)`，带这段复位里延后的链路重建拍数），放锁。两个 DDI 之间没有互斥的保证：复位返回之后驱动的多数函数可以再被调用 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:26]`，文档没有写系统在这段时间不交翻页，这段时间入队的项由这一次清空收掉。
2. `Tdr.SavedState` 是 `READY` 时做 ⑧：未失败时恢复中断屏蔽（GPU、MMU 只开 AS0、JOB 全开）、`ResetCount++`；失败时把 JOB 与 MMU 屏蔽写 0。写 `LastResetReason`，把状态从 `RESETTING` 换成 `READY` 或 `LOST`，成功时重布看门狗。
3. `Tdr.SavedState` 不是 `READY` 时记一行 `W`，不做 ⑧。两条分支都把 `Tdr.Stage` 记到 8。
4. 清 `Faulted`：成功表示引擎全新，失败表示引擎已是 LOST。清 `Tdr.Active`。
5. 无条件补报：`RkgRetireTdrRestart` 在 `RetireLock` 下把节点 0 的 last completed 推进到 last submitted，清退役表，撤掉等待中与推迟中的抢占，清空保留的分页包。
6. 视频的第二条入口（`RkgVidTdrRestart`），唤醒调度线程，记 `done` 行后落盘。

- 状态只从 `RESETTING` 换出。清理期间被 `ENGINE_CTL` 置成 `OFF` 时保持 `OFF`，不覆盖、不重布看门狗，记一行 `W`。
- 补报与硬件是否真复位无关：系统只看 last completed 是否推进。

### 并发与加锁

- 补报与清表在 `RetireLock`（自旋锁）下做。`RkgRetireTdrRestart` 只持这一把锁。
- 拆除入口先调 `RkgTdrAbandon`：`Tdr.Active` 为 1 且 `SavedState` 是 `READY` 时把 `RESETTING` 收回成 LOST，清 `Faulted`、清 `Active`。StopDevice、RemoveDevice、D3 睡眠三处都调，函数幂等。
- LOST 时调度线程只在 `State == READY` 时处理事件，此后不再处理固件事件；JOB 与 MMU 屏蔽保持在 0。

## KMD-RCV-TDR-SLOW 手动慢复位

### 触发条件

- `ENGINE_CTL` 的 `RESET` 调 `RkgResetManual`，它先调 `RkgResetRequest(Eng, RKGPU_RESET_MANUAL)`。`ResetPending` 的 0→1 只成功一次；已有复位排着时并进那一次。
- 调度线程收到 `RKG_WAKE_RESET` 后调 `RkgResetRun`，不持 `SchedLock`。

### 流程

1. `ResetPending` 为 0 时直接返回。
2. 整卡复位已经开始（`Tdr.Active` 非 0）时记一行 `W`（写出 `Tdr.Active` 的取值与 `ResetPending` 从 1 清成 0），清 `ResetPending` 返回：硬件步骤与引擎的终态都由那一次整卡复位做，`RkgResetManual` 等的 `ResetCount` 由 `RestartFromTimeout` 加一。这一步不取 `CtlLock`、不取 `HwGate`，不动看门狗、状态与判死标志。原因：清理期调度线程要继续执行无组队列的提交，在 `CtlLock` 上等会拖住系统送来的分页记录。`Tdr.Active` 可能在这一步判过之后才置位，第 6 步取到独占之后再判一次。
3. 带超时循环拿 `CtlLock`（`RkgResetLockCtl`），每轮先看 `StopEvent`：引擎停止持 `CtlLock` 等调度线程退出，死等会互锁。无法获得且引擎已停时记一行 `W` 并返回，`ResetPending` 留着给下次 START 清零。
4. 获得 `CtlLock` 后引擎不是 `READY` 时记一行 `W`，清 `ResetPending`、放锁返回。
5. 记 `reset: begin` 行，落盘。
6. ① 拿 `HwGate` 独占。独占之内再判一次：整卡复位已经开始（`Tdr.Active` 非 0）或状态不是 `READY` 时记一行 `W`，清 `ResetPending`，放 `HwGate` 与 `CtlLock` 返回，硬件步骤与引擎的终态都交给那一次整卡复位。否则把状态从 `READY` 换成 `RESETTING`，停看门狗；硬件在 `FW_RUNNING` 时把 JOB 与 MMU 屏蔽写 0，否则按失败处理、不访问硬件。
7. ②～⑦ 调 `RkgResetSteps`（不补 CRU 硬复位），随后清 `ResetPending`：之后的请求重新排。
8. ⑧ 未失败时恢复屏蔽并 `ResetCount++`，失败时把 JOB 与 MMU 屏蔽写 0。写 `LastResetReason`，清 `Faulted`，把状态置 `READY` 或 `LOST`，放 `HwGate`，成功时重布看门狗。
9. 记 `reset: done` 或 `reset: FAILED` 行，落盘，复位视频单元，放 `CtlLock`。

`RkgResetManual` 在循环里轮询结果：引擎回 `READY` 且 `ResetCount` 变了就回 `STATUS_SUCCESS`；状态为 `LOST` 回 `STATUS_DEVICE_HARDWARE_ERROR`；为 `OFF` 回 `STATUS_INVALID_DEVICE_STATE`；到入参时限回 `STATUS_TIMEOUT`（复位仍会做完，`engine_state` 报 `RESETTING`）。每轮间隔 10 ms。

### 并发与加锁

- IRQL：PASSIVE，在调度线程里。
- 慢复位持 `CtlLock`（带超时循环、每轮查 `StopEvent`）与 `HwGate` 独占。状态切换 `READY` → `RESETTING` → `READY`/`LOST` 都在 `CtlLock` 与 `HwGate` 独占之内。原因：TDR 的两个 DDI 与硬件调度的引擎复位不拿 `CtlLock`，它们取得 `HwGate` 独占时按状态判断引擎是不是 `READY`；状态在独占之外改，它们会读到中途的 `RESETTING`。
- Escape 的引擎入口（`RkgEscEngineEnter`）与 `DEV_QUERY`（`RkgEngineQueryInfo`）在 `RESETTING` 时直接拒绝。
- 慢复位与 TDR 靠 `HwGate` 独占与 `RESETTING` 互斥。慢复位先取得独占时，TDR 等它放门后读到它的终态（`READY` 或 `LOST`），再做自己的一份复位。TDR 先开始时，慢复位在取 `CtlLock` 之前就看到 `Tdr.Active` 非 0 并放弃（流程第 2 步）；`Tdr.Active` 可能在那一刻之后才置位，因此取得 `HwGate` 独占之后再判一次（那时按 `Tdr.Active` 非 0 或状态不是 `READY` 放弃）。两条放弃路径都清 `ResetPending`：留着的话此后手动复位的 0→1 不再成立，看门狗也不再 ping。`RkgResetManual` 等的 `ResetCount` 由 `RestartFromTimeout` 加一。

## 上下文与 fence

- ② 的原因决定发不发 `TERMINATE`：`PING_TIMEOUT`、`CSG_ACK_TIMEOUT`、`MCU_FAULT` 三种表示固件可能已无响应，不发，只等（`RkgSchedPreReset` 的 `Responsive`）。
- 发 `TERMINATE` 走 CSG 批量请求（`RKG_CSG_UPD_CTX`）：一次给全部 ACTIVE 槽登记、写一次门铃寄存器、逐槽等 ack（尽力），未 ack 只记日志，由 ④ 的软复位收场（`RkgSchedTerminateAllLocked`）。
- 每个在槽组随后按同一份收尾处理（`RkgGroupTermSyncLocked`）：收残留事件、收已完成的作业，ACTIVE 的组复位 CS 槽后置 `TERMINATED`，再置 `DEAD`；正在执行与待发的作业带错完成。
- 主因判定与单引擎复位共用一条规则（`RkgErResetVerdict`）：复位前已置 `Timedout`、`Fatal` 或有 `FatalQueues` 的组是主因，保留原标记；这一批里有这样的组时，其余组按连带（`Innocent`），一个都没有时一律按主因。
- 第一个主因组的虚拟机归属存进 `Tdr.Vm`，供停止阶段的 `done` 行读（`RkgProcessVmAttr`）。
- 不在槽的 `CREATED`、`SUSPENDED` 组也置 DEAD，按同一规则判主因与连带；保留了提交的另标 `held-mid-packet` 或 `held-unstarted`。已完成的 fence 由补报收掉。
- 复位后所有组都是 DEAD，等系统 `DestroyContext`。Windows 侧把这些上下文都当丢失；旧设备句柄一律 `DEVICE_REMOVED`，用户态要重开设备。
- 补报是 Windows 的契约，见 [TDR 与引擎复位 › fence 契约](../../../external/dxgkrnl/tdr.md#fence%20契约)。
- 分页包不补报、也不重放：`RkgRetireTdrRestart` 把退役表与 `HeldPaging` 一起作废。系统认为被丢弃的分页包会升级成整卡复位。

## 失败路径

- ④ 软复位失败时 TDR 先补一次 CRU 硬复位再重试。仍失败或 ⑥ 失败才置 `Tdr.Failed`，`RestartFromTimeout` 把引擎置 LOST。
- 两个 DDI 一律回 `STATUS_SUCCESS`。返回失败即蓝屏，因此失败只在驱动内记状态。
- LOST 是终点：引擎不再处理固件事件，屏蔽保持 0。要恢复得关闭渲染程序，再停引擎、重新启动。
- 限制：CRU 硬复位位只写码，没有板上单测；走到这条路径要先批准。

## 时间预算

- 系统给驱动的上限是 `TdrDdiDelay` 5 s，超时蓝屏 `0x116`，见 [TDR 与引擎复位 › 调用约束](../../../external/dxgkrnl/tdr.md#调用约束)。
- `ResetFromTimeout` 的估算：② 的 `TERMINATE` 一批 ack 上限 100 ms，④ 软复位约 400 ms，⑥ 的 MCU 启动上限 1 s（开发板实测约 100 µs），合计不超过 1.6 s [推断]。
- 两段等运行时电源切换（组件 0 与视频，都在取 `HwGate` 独占之前，`RkgRtpmHubTdrQuiesce`）共用一个从 `Tdr.T0` 起算、按 `GpuNowUs` 计的截止时刻，按事件醒，合计不超过 `RKG_TDR_RTPM_QUIESCE_MS`（3000 ms）；复位自身的步骤加两段等待约 4.6 s，落在 5 s 之内。

## 引擎复位 DDI 里的等待与上限

硬件调度下，`ResetHwEngine` 与 `ResumeHwEngine` 里每一个可能等待的步骤列在一张表里（`driver/hwq_calc.c` 的 `RkgHwqRStepTab`），做完一步由纯函数 `RkgHwqResetStepPlan` 判去向。判定次序：步骤号不在表里 → 失败；结果是超时 → 失败；结果是出错 → 失败；用时超过上限 → 继续，只记超限；其余 → 继续。去向"失败"时 DDI 回 `STATUS_UNSUCCESSFUL`，系统改走整卡复位（本文件的两段）。

| 步骤 | 所在 DDI | 等的对象 | 上限 | 到上限或失败时 |
|---|---|---|---|---|
| 0 `self-reset gate` | `ResetHwEngine`（自行复位一支） | `HwGate` 独占：每 1 ms 试一次不等待的获取 | 1000 ms | 失败返回；此时还没有改任何状态 |
| 1 `hardware reset steps` | 同上 | 硬件步骤 ②～⑦（见下一张表） | 2000 ms（下表各项之和约 1.9 s） | 引擎进 LOST，失败返回 |
| 2 `engine reset core` | `ResetHwEngine`（其余情况） | 单引擎复位核心：`HwGate` 独占、固件 `PING`、`TERMINATE` 应答 | 1300 ms（观察） | 核心返回失败时本步返回失败；`HwGate` 独占在核心里不限时，只记用时 |
| 3 `killed-group scan` | `ResetHwEngine` | `SchedLock`（持有者只等固件应答，每次不超过 100 ms） | 100 ms（观察） | 只记超限 |
| 4 `invalidate hw contexts` | `ResetHwEngine` | `DxgkCbInvalidateHwContext`（系统回调） | 200 ms（观察） | 有回调失败时失败返回；超时只记超限 |
| 5 `open reset window` | `ResetHwEngine` | `DxgkCbSynchronizeExecution` | 10 ms（观察） | 只记超限 |
| 6 `close window and replay` | `ResumeHwEngine` | `DxgkCbSynchronizeExecution` 与每节点上报器 | 10 ms（观察） | 只记超限 |
| 7 `resume gate` | `ResumeHwEngine` | `HwGate` 独占（同步骤 0） | 1000 ms | 失败返回 |
| 8 `resume ping` | `ResumeHwEngine` | 固件 `GLB_PING` 应答 | 100 ms | 失败返回 |

步骤 1 里的等待都由 `driver/fw.c`、`driver/hw.c`、`driver/iface.c` 各自限时，超时写原因行并使这一步失败：

| 等待 | 上限 | 超时之后 |
|---|---|---|
| MCU `DISABLE`（判死后不发 `GLB_HALT`，不等 `HALT`） | 100 ms | 只记日志，照 panthor 接着软复位 |
| 清缓存 | 100 ms | 忽略，软复位丢弃 L2 内容 |
| 软复位 | 100 ms | 补一次 CRU 硬复位再做一遍停 MCU 与软复位；仍超时则进 `BROKEN`，这一步失败 |
| L2 上电 | 20 ms | 这一步失败 |
| AS0 启用 | 100 ms | 这一步失败 |
| 段重拷之前清缓存 | 100 ms | 这一步失败 |
| MCU 启动（`JOB_INT_GLOBAL_IF`） | 1000 ms | 写 `E fw: Failed to boot MCU …` 与现场，停 MCU，这一步失败 |
| 全局初始化的 `CFG` 应答 | 100 ms | 写 `E glb: CFG request NOT acked …` 与现场，这一步失败 |

- 进度行：每次加载的前 4 轮 `ResetHwEngine` 写一行进入行 `I hwq: engine reset round <n>: ResetHwEngine node … entered …`，之后每一步写一行 `I hwq: engine reset round <n> step <s> (<步骤名>): done in <us> us (limit <ms> ms)[, 读数]`，其后的 `ResumeHwEngine` 各步带同一个轮次。第 5 轮起只写失败与超限。失败与超限每一步只写第一次，之后只计数。
- 每写一行就叫醒落盘线程，不等文件（`GpuLogPersistAsync`）：写穿文件的用时没有上限（开发板实测每次约 5 ms）。DDI 返回之后随即蓝屏时，没落盘的行留在内存日志环里，从完整内核转储读出。
- 不计入表里任何一步、没有上限的等待：复位路径里原有的三次同步落盘（停 MCU 之前、MCU 启动之前、全局初始化之后，开发板实测每次约 5 ms，算在步骤 1 的用时里），与单引擎复位核心里的 `HwGate` 独占。
- 自行复位一支各步上限之和约 3.3 s，在 `TdrDdiDelay` 5 s 之内 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-registry-keys.md:64-72]。
- 开发板实测（硬件调度打开、注入引擎超时、自行复位）：取门不超过 18 µs，硬件步骤约 21.6 ms（MCU 启动 115 µs、`CFG` 应答约 4.9 ms），补进待作废组与作废回调合计 46 µs。

## `0x116` 蓝屏的现场判读

- 开发板实测（`HwSch` = 0）：引擎判死（`reset: CSG ack timeout: engine faulted …`）后约 2.25 s 蓝屏 `0x116`。判死到系统发起恢复的延迟同为 2.2 s 上下，蓝屏时刻就是恢复流程刚发起的时刻。
- 小转储里 `0x116` 的 Arg2（owner tag）按驱动符号核对，是 DDI 表登记的 `DxgkDdiCollectDbgInfo` 指针（`RkgLogCollectDbgInfo`，LTCG 内联后没有独立符号）。
- 驱动的 `ResetFromTimeout` 进入后第一件事就是把进入行写穿日志；蓝屏现场的落盘日志里没有这行，说明驱动的两个复位 DDI 都没有被调。Arg3（最近一次失败的 NTSTATUS）为 0，与两个 DDI 总回 `STATUS_SUCCESS` 一致。
- 结论 `[推断]`：这次 `0x116` 不是驱动的复位入口返回失败或超时，而是系统侧恢复流程在 `CollectDbgInfo` 之后、驱动复位 DDI 之前终止。确切的失败点在 dxgkrnl 内部，小转储没有系统符号，不可见。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `ResetFromTimeout` 做完全部硬件工作，`RestartFromTimeout` 只恢复调度 | WDK 规定 `ResetFromTimeout` 复位 GPU，返回后驱动的大部分函数可以再被调用、系统开始清理；panthor 在一个工作项里做完复位前、固件复位与复位后。两段之间驱动处于常态，不需要窗口专用的提交与栅栏路径 | 硬件步骤拆在两段、`HwGate` 独占跨两个 DDI 持有 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:19-38]`、`[参考: linux/panthor/panthor_device.c:125-147]` |
| 硬件步骤只留一份（`RkgResetSteps`） | TDR 与慢复位的 ②～⑦ 相同，两份写法会各自漂移 | 两条控制流各写一遍 | `driver/reset.c` |
| 不拿 `CtlLock` | dxgkrnl 已保证两 DDI 与其它 DDI 互斥；TDR 持 `HwGate` 后再拿 `CtlLock` 与慢复位反序 | 两个 DDI 各拿一次 `CtlLock` | 维护者决定 |
| 用 `RESETTING` 当并发门 | 调度线程的慢复位与 `ENGINE_CTL` 入口都认这个状态，不必新增专用锁 | 新增一把 TDR 专用锁 | 维护者决定 |
| ④ 失败补 CRU 硬复位再重试 | 返回失败就是蓝屏，硬复位是唯一的升级手段 | 直接接受蓝屏 | 维护者决定 |
| 失败只置 LOST，DDI 仍返回成功 | 返回失败触发 `0x116`、`0x117`，整机不可用；LOST 至少保留了诊断与重启设备的路 | 如实返回失败 | 维护者决定 |
| 按复位前已置的标记判主因与连带，无法识别时一律按主因 | VidSch 的 2 s 先于驱动 5 s 作业超时，复位时多数组没有标记；未完成的作业数区分不出哪个组拖住了节点（被挂起、被抢占的组同样有未完成的作业）。复位前由作业超时、页错误、CS 致命错误置下的标记是唯一可靠的依据，整卡复位与单引擎复位用同一条规则 | 按复位时是否仍有未完成的作业判 | `driver/engreset_calc.c` 的 `RkgErResetVerdict` |
| 复位收掉整个节点 | 单节点多 CSG 并发时，只杀一组会让其余包被重发后双重执行 | 只终止主因组 | 维护者决定 |
| `RestartFromTimeout` 无条件补报 fence | Windows 只看 last completed 是否推进，与硬件是否真复位无关 | 只在成功复位后补报 | 维护者决定 |
| 拆除入口先 `RkgTdrAbandon` | TDR 后 dxgkrnl 可能不调 `RestartFromTimeout` 直接停用适配器，引擎停在 `RESETTING`，要先收成 LOST 再拆 | 拆除时按 `RESETTING` 处理 | 维护者决定 |
| 返回之前关掉扫描光圈段缓冲的窗口并等锁存，不放到 `RestartFromTimeout` | 系统在两个 DDI 之间撤下光圈映射；窗口还在扫描时组 0 进入页错误态，之后固件启动超时 | 在 `RestartFromTimeout` 里关窗 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:26-32]`、开发板实测 |
| 显示一段整段持 `Disp->Lock`，并置复位期间的标记延后链路重建 | 驱动自己的线程不受第三级同步约束；链路重建会关 Cluster 域，复位期间还会在旧地址上重开桌面窗口。持锁的驱动线程都不等系统回调与 GPU，无限等待安全 | 不持锁（关窗与链路重建可交错）；只持锁不延后（两次 DDI 之间仍会重建）；带超时取锁（超时之后无路可走，返回值不能改） | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:13-30]`、代码 |
| 显示一段先清硬件翻转队列，再关窗；关窗读窗口之前先等未锁存的提交 | 回放在中断里写窗口，清空之后中断不再写；清空之前写进影子寄存器的一笔要先生效，读回才是返回时的状态 | 先关窗后清队列（回放可在两步之间重开窗口）；按读回的旧值判定 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:21]`、代码 |
| 关窗，不改为扫描固件帧缓冲 | 第二个口没有固件帧缓冲；第一个口改为扫描固件画面要另写一套窗口切换。复位期间屏幕本来就黑一下，关窗的代价最小；下一笔正常翻页重新打开桌面窗口 | 两个口都改为扫描固件帧缓冲 | 代码 |
| 关窗等不到锁存时只写一行 `W`，返回值不变 | 本 DDI 返回失败即蓝屏 | 等待失败时返回失败 | `driver/ddi_tdr.c` |
| 手动慢复位不补 CRU 硬复位 | 这条路径只用于诊断与故障注入后的逃生，固件不可信时应当走整卡复位 | 两条路径都补硬复位 | 代码 |

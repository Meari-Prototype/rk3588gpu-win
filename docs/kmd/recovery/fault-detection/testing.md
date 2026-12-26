# 故障检测的测试

本文写故障检测的主机自测、开发板测试、判据与验证记录。

## 1. 单元测试

- 主机自测覆盖作业超时的纯判定（`driver/jobtimeout.h`，KMD-RCV-DET）：离槽时计时停不停（`RkgJobTimeoutKeepsRunning`：阻塞且整组空闲时离槽照常计时）、离槽组到期（`RkgJobTimeoutOffSlotDue`）、状态刷新请求的五档（`RkgJobTimeoutStatusStep`：状态请求失败后不再对其余槽发请求）、在槽上的兜底截止时间（`RkgJobTimeoutNextDeadline`）、离槽保存的剩余时间（`RkgJobTimeoutSuspendRemain`）与回槽的下一份截止时间（`RkgJobTimeoutResumeDeadline`）。
- 用例取板上 group 4106 的取值与边界：单队列 `SYNC_WAIT`、两队列一可运行、两队列一空闲、全阻塞、组不能再运行、队列下标越界、`Deadline` 为 0 的新队列与已跑过的队列。离槽/回槽的用例取板上 group 4108 queue 2 的 seqno 1171（被 25 次调度抢占顶过作业超时的那一轮）：挂起前已等 0、一部分、超过上限，`Deadline` 为 0，两段挂起恢复累计，恢复后有进展，挂起期间有进展（离槽中的进展把剩余刷新为整份，回槽截止时间 = 回槽时刻 + 整份超时）。
- 挂起请求在途时长的三个判定（`RkgJobTimeoutAckCredit`、`RkgJobTimeoutCreditAckWait`、`RkgJobTimeoutRunnable`）22 条：取开发板实测的一个周期（组 5838 回槽后 487 µs 发出 SUSPEND，62296 µs 后确认；杀组行 `waited 5201 ms`、`suspends 80`），核对这次离槽的加回量（到期之后的部分不加回、累计不超过一份超时、不回绕）、加回后的剩余不超过整份超时；80 个这样的周期之后剩余只减少 80 × 487 µs（开发板上被杀的那一刻不再到期）；周期一直重复时在第 160 个周期、在槽两份超时处到期；不加回时 80 个周期后剩余为 0；在槽时间的拆分不下溢。
- 运行：

  ```
  pwsh -NoProfile -File test\run-core.ps1
  ```

  结果：`hosttest_core: … ok, 0 FAIL`，汇总里本组全通过。

- `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched` 覆盖软件调度的挂起超时。开发板实测输入为 `Ack 30000003`、`req 30000002`、`905334 us`、`limit 900000 us`，扣下的原栅栏为 5330 和 5331。测试模拟固件确认终止、随后响应复位的 PING。判据为槽已释放、复位前无完成或抢占中断、`LastAbortedFenceId` 覆盖 5330 和 5331、复位后的新栅栏正常上报。第二个用例在复位前再交一笔同步空包，检查其完成也等待复位。
- 同一组用例覆盖硬件调度的挂起超时（`hwsch-suspend-timeout-invalidate`、`hwsch-suspend-timeout-no-context`）：`HwSchActive` 为 1，系统挂起（发起方 `RKG_SUSP_OS`）在 CSG 7 上不确认，确认字与请求字取同一组开发板实测值，等待取固件上限 4100000 us 加 1 us。组带硬件上下文时，判据为组已终止离槽、置了待作废标记、持锁期间没有任何中断上报、日志有 `SUSPEND_CONTEXT_COMPLETED not reported: the group waits for ResetHwEngine`；随后调两次锁外补报 `RkgSchedTimeoutReportFlush`，恰好报出一次 `GPU_ENGINE_TIMEOUT`（节点 0、引擎 0），上报行写 `group killed by the driver (suspend timeout)`。组没有硬件上下文时不置标记，照旧报一次 `SUSPEND_CONTEXT_COMPLETED`（运行时句柄与挂起栅栏 77 原样），补报不报 `GPU_ENGINE_TIMEOUT`。`ResetHwEngine` 对带标记的组的作废判定由主机单测 `RkgHwqResetInvalidatePlan` 一组覆盖（来源取 `RKG_HWQ_RESET_SRC_JOB_TIMEOUT`）。
- 同一组用例覆盖固件进展计时器杀组之后的上报（`hwsch-progress-timer-kill-invalidate`、`progress-timer-kill-dma-fault`、`progress-timer-kill-next-submission`）：开发板实测的 CSG 5、组 4116，CSG 的确认字只差 `PROGRESS_TIMER_EVENT` 位（设想值，组在跑），调度线程的事件轮 `RkgSchedProcessEventsLocked` 认出 `Timedout` 后杀组。硬件调度、组带硬件上下文时，判据为组已终止离槽、置了待作废标记、杀组行 `cause firmware progress timer, report GPU_ENGINE_TIMEOUT`、持锁期间没有中断上报，两次锁外补报恰好一次 `GPU_ENGINE_TIMEOUT`（节点 0、引擎 0），上报行写 `group killed by the driver (firmware progress timer)`。软件调度时用 `RkgWddmSubmit` 交开发板实测的 fence 92111（另一次软件调度杀组的记录）：杀组前交的提交留在待发表上，杀组行 `report DMA_PAGE_FAULTED`，退役之后恰好一次 `DMA_PAGE_FAULTED`，`FaultedFenceId` 92111、地址 0、`PageFaultFlags` 0、`IsDeviceSpecificCode` 1、`DeviceSpecificCode` 2，不报 `GPU_ENGINE_TIMEOUT`，退役项与作业都已放掉；杀组时组上没有提交时，日志有 `with no submission left to carry the error`，之后交的 92111（组已不能收活）接过故障，按它报出同样的一次 `DMA_PAGE_FAULTED`。
- `pwsh -NoProfile -File test\run-sched.ps1` 的 `KMD-RCV-DET kill report plan` 一节覆盖上报判定 `RkgKillReportPlan`、事件轮认原因 `RkgKillCauseOfFlags` 与两个名字函数：开发板实测的三处杀组（硬件调度下进展计时器杀组 4116 → `GPU_ENGINE_TIMEOUT`；软件调度下作业超时杀组 4107（fence 92111 以 0xc00000b5 带错完成）→ `DMA_PAGE_FAULTED`；软件调度下 `CS_FATAL` 0x4a 杀组 4099（`fatal_queues 00000001`）→ `DMA_PAGE_FAULTED`），再逐个原因核对 8 种现场（硬件调度带与不带硬件上下文、软件调度 WDDM 与非 WDDM 组、挂起超时等 TDR、组已终止、引擎已判死、已带标记）。规则表的长度与 `RKG_KILL_CAUSE_COUNT` 不等时编译失败。结果：`hosttest_sched: … ok, 0 FAIL`，末行 `RESULT: PASS`。
- `pwsh -NoProfile -File test\run-sched.ps1` 的 `KMD-RCV-DET hwsch job timeout: group + probe` 一节覆盖硬件调度下作业超时到期的改判（[design.md](design.md) 第 3.7 节）：输入取开发板实测的组 5044（6 个队列，未完成 38、空闲 07、阻塞 18；CS 5 blocked reason 1、scoreboards `00000033`、`status_ep_cur 00000004`；CS 3 的截止时间 121615809470）与组 4850 等组 4860 占着的端点那一场（组 4850：未完成 38、空闲 07、阻塞 18、`executing 00`，CS 5 blocked reason 5、`req_resource 00000001`、scoreboards `00000000`；组 4860：`status_ep_cur 00000004`，它的 CS 5 blocked reason 1、scoreboards `000000c3`）。CS 3、CS 4 到期续期，软件调度下同一现场杀组；CS 5 自己到期发抢占探测，探测在途、位图不新、`STATUS_UPDATE` 未确认时等；探测在 802 ms 确认时不杀组、回槽后截止时间 = 回槽 + 5 s，约 30 s 的单个作业 6 次到期都不杀组；探测 1.7 s 不确认时升级终止、原因 `suspend timeout` 在硬件调度下报 `GPU_ENGINE_TIMEOUT`；组 4850 的 CS 5 在等另一个组占着的端点时续一份超时（`RKG_QUEUE.JtResRenews` 从 0 数到 6 都续期、连续第 7 次到期杀组），占着端点的那组还在不在动由纯判定 `RkgJobTimeoutOwnerProgress` 单独核对（三条判据各命中一条：未完成队列在最近一份超时之内有进展、执行位与未完成队列相交、最近一份超时之内续过作业超时；进展与续期都在两份超时之前的真挂死不算活着；执行位落在没有未完成作业的队列上不算；刚好一份超时算、多 1 个 100 ns 不算；时刻比现在新与为 0 都不算），占着端点的那组没有进展、`status_ep_cur` 为 0、没有别的组占端点、到期队列自己在等同步对象、本组自己也有 CS 在执行（走探测）、软件调度下同一现场都照旧杀组；整组阻塞、没有 CS 在执行、CS 5 做完而 CS 3 仍在等、挂起门不开都照旧杀组；软件调度下 64 种现场都杀组。结果：`hosttest_sched: … ok, 0 FAIL`，末行 `RESULT: PASS`。
- `test_kmd_sched` 的同一组用例覆盖 `ResetHwEngine` 结算暂扣的进度栅栏（`hwsch-reset-hold-invalidated`、`hwsch-reset-hold-invalidate-failed`、`hwsch-reset-hold-no-result`）：输入取开发板实测的组 4106 三条队列（栅栏 4、4、7，带错退役的作业 5、6，5、6，8、9）。作废成功时驱动不写，作废失败与没有作废结果时补写 6、6、9。驱动杀组之后的暂扣由 `hwsch-kill-hold-invalidated`、`hwsch-kill-hold-queue-destroyed`、`hwsch-kill-hold-adapter-reset` 覆盖：输入取开发板实测的组 4111（CSG 4、硬件上下文 FFFF888F3A4FEEB0，三条队列栅栏 4、4、7，六笔提交的 DMA 地址、长度与进度值 5、6，5、6，8、9），提交经 `RkgHwqSubmitToQueue` 进组，`RkgGroupKillLocked(G, RKG_KILL_JOB_TIMEOUT)` 之后栅栏不动、不报完成，放锁后恰好一次 `GPU_ENGINE_TIMEOUT`；作废成功之后丢弃、作废之前拆队列补写、整卡复位丢弃。去掉杀组的暂扣时第一条核对失败，日志与开发板相同（`5 written (was 4) after the job failed (0xc00000b5); MONITORED_FENCE_SIGNALED reported`）。暂扣的判定另由主机单测 `KMD-HWS-SUB-FENCE reset victim fence hold`、`KMD-HWS-SUB-FENCE killed group fence hold` 覆盖（`pwsh -NoProfile -File test\run-sched.ps1`），组名与输入见[硬件队列提交与进度栅栏的测试](../../hw-scheduling/hwq-submit/testing.md)。
- 同一组用例覆盖连续挂起（`hwsch-reset-again-3847ms`、`hwsch-reset-again-3813ms`、`hwsch-reset-again-4060ms`、`reset-again-2985ms`）：单引擎复位不设最小间隔。第一次挂起经单引擎复位收尾之后，虚拟时钟前进开发板实测的两次挂起间隔（硬件调度 3847 ms、3813 ms、4060 ms，软件调度 2985 ms），第二个组再挂起：硬件调度经 `RkgDxgkResetHwEngine`（成功后调 `RkgDxgkResumeHwEngine`）、软件调度经 `RkgDxgkResetEngine`，判据为复位返回成功、第二个组已收尾、最后完成推进到它的提交号、硬件调度下它的硬件上下文也被作废（应用收到 `device_hung`）。紧接着第三次挂起时固件不应答 PING：复位返回 `STATUS_UNSUCCESSFUL`（系统升级整卡复位），日志有 `firmware PING failed`，第三个组不动。

## 2. 开发板测试

1. 装入驱动包，确认 `gpudiag engine info` 显示 `engine_state 1 (READY)`。

   ```
   gpudiag engine info
   ```

2. 注入原因 1，模拟固件 ping 超时。

   ```
   gpudiag engine fault 1
   ```

   结果：驱动日志出现 `engine_ctl: FAULT_INJECT` 与 `reset: ping timeout: engine faulted, completions stopped`。

3. 提交一个有时限的作业，等 fence 不再推进。

   ```
   kmtsmoke.exe -Timeout 10000
   ```

   结果：约 2 s 后 VidSch 进 TDR；日志出现 `pre-reset (reason 1) … (no terminate: FW unresponsive)` 与 `engine fault flag cleared by RestartFromTimeout`。

4. 桌面有 GPU 活动时（任务管理器或浏览器在提交）跑挂死轮，确认驱动按作业超时杀组。

   ```
   kmtsmoke.exe -Timeout 10000 -Hang -HoldMs 3000
   ```

   结果：约 5 s 后 `SMOKE-18 PASS step=job_timeout_observed`；驱动日志有 `W sched: job timeout: group … queue … waited … ms, suspends …, deadline … (100 ns); killing the group`，没有 `tdr:` 行。`waited` 只算在槽上的等待，`suspends` 是自最近一次进展以来离槽的次数；挂死的作业 `suspends 0`。同一行里的 `reset_engine`、`reset_from_timeout`、`restart_from_timeout`、`collect_dbg_info` 与基线相同，`device_removed=1`：杀组已上报，系统把这台设备置错（fence 为 `UINT64_MAX`，软件调度下执行状态为 7）；设备没被置错时报 `FAIL step=job_timeout_unreported`。桌面静止时仍是约 2 s 的超时恢复，报 `hang_observed`。

5. 再运行一次正常链，确认设备可用。

   ```
   kmtsmoke.exe
   ```

   结果：`RESULT PASS`。

6. 跑整套回归。

   ```
   pwsh -NoProfile -File tools\run-stage2-t4b.ps1
   ```

   结果：故障注入与 TDR 日志两步判 PASS：`pre-reset (reason 1)` 与 `no terminate: FW unresponsive` 各出现一次。

7. 软件调度下以 `RK_D3D12=1` 运行 `d3d12probe -hang`，探针只执行离屏计算。切片 `hang-removed` 检查完成事件限时内到达（`fence_wait`）、设备移除之后栅栏饱和（`fence_after_removed`）、移除原因合法，以及探针能重建设备运行计算。探针的两个适配器背靠背各挂起一次，第二次挂起距第一次的单引擎复位约 3 s（开发板实测 2985 ms）。单引擎复位不设最小间隔，两次都由系统发起的单引擎复位收尾：内核日志要有至少 2 行 `tdr: ResetEngine node <n>: done in`，被扣的提交由复位的"最后中止的栅栏"交还系统；第二个适配器的 `fence_after_removed` 行是 `removed_hr=0x887a0006 name=device_hung`；两个适配器全部通过时末行 `RESULT pass=18 fail=0 exit=0`。复位返回失败（`tdr: ResetEngine node <n> engine <n> -> STATUS_UNSUCCESSFUL`）与整卡复位（`tdr: ResetFromTimeout: engine`）的行只记录，出现时说明复位核心的固件检查没有通过。`held submission(s) ... dropped: group terminated` 一行在系统发起的复位里同样会出现，只记录，不据此判定。

8. 硬件调度下（开关 `HwSch` = 2）运行同一个探针，切片 `hang-removed-hws`。挂死的组随后要被作废硬件上下文时，作业带错退役不写进度栅栏，暂扣到作废上下文的结果出来（做法与依据见[硬件队列提交与进度栅栏 › 要作废硬件上下文的组的进度栅栏](../../hw-scheduling/hwq-submit/design.md#要作废硬件上下文的组的进度栅栏)）。挂死的组由谁收掉不固定，两条路都暂扣：系统先判超时时由 `ResetHwEngine` 的复位核心终止（暂扣行首 `reset hw engine`）；驱动的作业超时（5000 ms）先到时由驱动杀组并报 `GPU_ENGINE_TIMEOUT`（暂扣行首 `group killed by the driver`），约 150 ms 之后系统调 `ResetHwEngine` 作废。判据：
   - 探针侧与第 7 步相同；第一个适配器 `step=fence_after_removed` 行的 `first=`（完成事件到达时读到的值）是 `0xffffffffffffffff`。
   - 第二个适配器的挂起距第一次的单引擎复位约 4 s（开发板实测 3847 ms、3813 ms），同样走单引擎复位：内核日志要有至少 2 行作废了硬件上下文的 `ResetHwEngine` 汇总行（`hwq: reset hw engine node 0: <n> group(s) terminated, <m> hw context(s) invalidated`，m 不小于 1）；第二个适配器的 `fence_after_removed` 行是 `removed_hr=0x887a0006 name=device_hung`，DRED 有节点（`breadcrumbs` PASS）；两个适配器全部通过时末行 `RESULT pass=18 fail=0 exit=0`。
   - 至少一条暂扣行（`progress fence at <p>: value <v> held, not written`）与结算行（`held value <v> (<n> job(s), fence memory <m1> when held, <m2> before settling) <discarded|written back|dropped>`）。暂扣行的行首（`holdsrc` 一条，只记录）写出这一次走的是哪条路。
   - 只记录：挂起不确认、升级为终止时的 `SUSPEND_CONTEXT_COMPLETED not reported: the group waits for ResetHwEngine` 一行；复位返回失败与整卡复位的行；不暂扣的原因行（`progress fences not held`）。

   暂扣与照写两种做法的开发板实测（各跑一次；只比第一个适配器，第二个适配器的读数取决于它走单引擎复位还是整卡复位）：

   | 第一个适配器的读数 | 退役时照写进度栅栏 | 暂扣到作废结果出来 |
   |---|---|---|
   | `step=fence_wait` | `completed=0x1 saturated=0` | `completed=0xffffffffffffffff saturated=1` |
   | `step=fence_after_removed` | PASS，`first=0x1` | PASS，`first=0xffffffffffffffff` |
   | `step=breadcrumbs`、`step=recover` | PASS | PASS |
   | 内核日志 `E` 行 | 2 行 | 2 行，没有不暂扣的原因行 |

   结论：照写时系统先按完成处理排在挂死提交之后的应用 `Signal`，完成事件到达时应用读到 1、随后才读到设备移除；暂扣时完成事件到达那一刻栅栏已是 `UINT64_MAX`。驱动只保留暂扣一种做法。

   上表两次都由复位核心收掉挂死的组。驱动包 30.0.1206.1404 上驱动的作业超时先到：组 4111 被杀组时当场写出栅栏 5、5、8 并报完成（`progress fence at <p>: 5 written (was 4) after the job failed (0xc00000b5); MONITORED_FENCE_SIGNALED reported`），约 151 ms 后 `ResetHwEngine` 才作废上下文，两个适配器都是 `completed=0x1`、`first=0x1`，暂扣行 0 条——当时杀组这条路没有暂扣。现在杀组同样暂扣，读数应与上表右列相同。

   读数不符时：`first` 不是 `0xffffffffffffffff` 而 `hold` 一条不成立，说明这一次没有走到暂扣——受害组不经复位核心（看有没有 `the driver reset it inside the DDI`），或看 `progress fences not held` 行的原因（组超出受害表容量、没有上下文句柄）；`job timeout: group <g> … killing the group` 之后紧跟 `<v> written (was <m>) after the job failed` 时，驱动杀组没有暂扣，看杀组行的 `report` 是不是 `GPU_ENGINE_TIMEOUT`。结算行为 `kept` 时这个组在这一次 `ResetHwEngine` 取受害表之后才被杀，要等下一次 `ResetHwEngine`，只记录。结算行为 `written back` 或 `dropped` 时这一次作废没有成功，看作废失败的 `E` 行与状态码。结算行的 `before settling` 等于暂扣的值（`held value`）说明系统在 `DxgkCbInvalidateHwContext` 返回之前已经了结这个上下文、写了进度栅栏，等于 `when held` 的值时了结在回调返回之后，只记录。第二个适配器是 `device_reset`、`breadcrumbs` 报 `nodes=0` 时它升级了整卡复位，看 `tdr: ResetEngine … -> STATUS_UNSUCCESSFUL (…)` 行括号里的条件。

> 注意：故障注入只接受 READY 引擎。注入后引擎仍是 READY，但不再报完成；不要把它当成设备挂死。

## 3. 判据

| 项 | 判据 |
|---|---|
| 判死 | 日志有 `engine faulted, completions stopped` 一行，其后没有完成上报 |
| 固化到 TDR | 提交后约 2 s 出现两条 `tdr:` 行，原因与注入的原因一致 |
| 判死标志清除 | `RestartFromTimeout` 之后有 `engine fault flag cleared by RestartFromTimeout` |
| 作业超时杀组 | `sched: job timeout` 行出现，同一组只有一行，其后没有 `tdr:` 行 |
| 杀组之后的上报 | 杀组行 `sched: group … killed (…) cause <原因>, report <判定>`：作业超时、挂起超时、固件进展计时器、`CS_FATAL`（`0x41` 除外）等原因在硬件调度下是 `GPU_ENGINE_TIMEOUT`（组带硬件上下文时；随后有 `GPU_ENGINE_TIMEOUT (node 0 engine 0): group killed by the driver (<原因>)` 与 `ResetHwEngine`），软件调度下是 `DMA_PAGE_FAULTED`（随后有 `killed: DMA_PAGE_FAULTED fence <n>`）；应用的设备移除原因不是 `S_OK` |
| 停滞门铃 | 同一队列在无进展期间重复出现 `sched: stall kick`，间隔不小于 `StallKickMs` |

## 4. 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-11 | 0.0.1011.9 | `-Hang` 下 `CollectDbgInfo` 两次、TDR 全程走完，后续正常链 PASS |
| 2026-10-11 | 0.0.1011.203 | 注入原因 1 → 判死 → 提交挂死作业 → 提交后约 2.19 s 进 TDR → 原因 1 的 pre-reset → `RestartFromTimeout` 清 `Faulted`；之后正常链 PASS |
| 2026-10-11 | 0.0.1011.203 | `-Hang -Contexts 4 -HoldMs 3000`：3 个连带、1 个主因，判据符合未完成作业 |
| 2026-10-21 | 0.0.1021.1139 | 注入与 TDR 日志判据 PASS，全程无 `0x116`、`0x117` |
| 2026-11-03 | 0.0.1103.1343 | 作业超时只算在槽时间：`kmtsmoke -LongMs 6000` 为 `SMOKE-41 PASS … exactly_once=1 … device_lost=0`；`kmtsmoke -Timeout 10000 -Hang` 为 `RESULT PASS`，挂死的作业仍由 TDR 复位；桌面保持合成时 `llama-bench -p 512 -n 128` 仍被杀组，原因行 `waited 5046 ms, suspends 31`（单个包在槽上运行超过 5 s）；整套回归 0 失败 |
| 2026-11-07 | 30.0.1107.353 | 作业超时按在槽时间杀组：`kmtsmoke -LongMs 12000` 的长包在槽累计 5001 ms 时 `W sched: job timeout: group 4107 ... killing the group`、`W retire: fence 92111 finished with error 0xc00000b5`，系统事件 4101、141 为 0，设备没有丢失 |

## 5. 未覆盖项

| 项 | 状态 |
|---|---|
| 真实的 ping 超时（不是注入） | 未触发 |
| CSG ack 超时 | 未触发 |
| 清缓存超时、AS 命令超时 | 未触发 |
| 固件进展计时器杀组之后的上报 | 没有确定的上板造法：计时器的值是编译期常量（`CSF_PROGRESS_TIMER_VALUE`，`driver/csffw.h`），没有开关，挂死的作业先被它收掉还是先到系统超时，取决于两者谁先到期。开发板上见过（硬件调度，CSG 5、组 4116，`d3d12probe -hang`）。由 `DSP-SCAN-HWFQ:tdr-flush` 带出：判据是出现 `sched: CSG <n> progress timeout` 时，随后的杀组行 `cause firmware progress timer` 的 `report` 不是 `none`，探针的 `removed_reason` 一步不是 `hr=0x00000000` |
| `CS_FATAL` 的 `0x41`（不可恢复） | 未触发；板上只见过 `0x48` |
| AS0 页错误 | 未触发 |
| 判死时引擎空闲、没有未完成 fence | 未专门验证；代码接受“等下一次提交才进 TDR” |
| 作业超时的诊断行（`job timeout diag`） | 没有上板。判据：出现 `sched: job timeout` 时，它之前有各在槽 CSG 的端点行、有未完成作业的 CS 行与超时队列的构成行；诊断不向固件发请求，日志里不应因此多出 `status update request timed out` |
| 挂起请求在途的时长不计入作业超时 | 没有上板。判据：四个进程并行运行 Vulkan 一致性测试的同步用例（12 条，每批 3 条）时没有 `sched: job timeout … blocked reason 5` 的杀组行；出现杀组行时看构成行，`in slot` 不超过两份 `JobTimeoutMs` |
| 等 CSG 请求确认改用高分辨率定时器 | 没有上板。判据：`sched: group … suspended: … ack <µs> us` 的取值不再集中在 15.6 ms 的整数倍附近；启动与复位路径的 `start`、`resume`、`terminate` 请求没有新的超时行 |
| 作业超时杀组后的应用侧错误码 | 日志有 `sched: job timeout`，未在应用侧核对 `STATUS_IO_TIMEOUT` |
| 硬件调度下作业超时到期的改判（第 3.7 节） | 没有上板。判据：`D12-ADV-RT:vkd3d-rt` 的 `test_raytracing_huge_dispatch` 在硬件调度下通过，内核日志有 `job timeout: … waits in SYNC_WAIT … deadline renewed`（或 `job timeout probe passed`），没有这个组的 `job timeout: … killing the group`；多进程同跑时有 `job timeout: … waits for an engine resource … resource renewal N of 6 … deadline renewed` 而没有该组的 `killing the group`，出现杀组行时同一组的构成行里 `while another group held the endpoint` 已数到 6；`KMD-RCV-DET:hang-removed-hws` 照旧通过（挂死的组由探测不确认、系统挂起超时或固件进展计时器收掉，应用收到设备移除）；`KMD-RCV-ENG:last-aborted` 照旧通过（软件调度不变） |
| 软件调度下杀组之后的设备移除 | 没有上板。判据：作业超时、`CS_FATAL`（`0x41` 除外）等杀组之后，内核日志有 `killed: DMA_PAGE_FAULTED fence <n>: the group was killed by the driver (<原因>)`，没有 `0x119` 蓝屏，应用一侧的设备移除原因不是 `S_OK`；置错是设备级的，同一设备上的其它上下文随之不能再提交 |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module KMD-RCV-DET[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

`README.md` 的代码位置表里另有 `driver/render.h`：它是调度、TDR 与完成上报共用的内核头，字段随那些模块的改动走，不写进本表。杀组上报判定的实体在 `driver/hwq_calc.c`，那个文件主要是硬件队列的纯计算，同样不写进本表，判定由 `unit-kill` 一行覆盖。其余文件是本模块检出与判死的实现，改动一次就要重跑本表的读数。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/reset.c`、`gpu-win:driver/iface.c`、`gpu-win:driver/group.c`、`gpu-win:driver/vm.c`、`gpu-win:driver/submit.c`、`gpu-win:driver/jobtimeout.h`、`gpu-win:driver/killplan.h`、`gpu-win:driver/ddi_tdr.c`、`gpu-win:driver/hw.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `unit-kill` | L2 | `pwsh -NoProfile -File test\run-sched.ps1` | `^RESULT: PASS$` |
| `unit-kshim` | L2 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched` | `^SELFTEST-KSHIM: PASS ` |
| `hang-removed` | 切片 | `KMD-RCV-DET:hang-removed` | — |
| `hang-removed-hws` | 切片 | `KMD-RCV-DET:hang-removed-hws` | — |

`开发板测试` 的第 1～6 步（故障注入、`kmtsmoke` 与整套回归）取读数、造条件或属于整套回归，判据文件里没有切片，不写进本表；第 7 步是 `hang-removed`，第 8 步是 `hang-removed-hws`。两个切片里的杀组行（`killed` 一条）只记录：探针的挂死先到系统超时还是先被驱动杀组不确定，被驱动杀掉时由探针的 `removed_reason` 一步判应用是否收到设备移除。

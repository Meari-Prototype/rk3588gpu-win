# 上下文挂起恢复与引擎复位的测试

本文件写本模块的单元测试、开发板测试与验证记录。

## 单元测试

命令：`pwsh -NoProfile -File test\run-core.ps1`。内核与主机编同一份 `driver/hwq_calc.c`。

命令：`pwsh -NoProfile -File test\run-sched.ps1`。结果为 `RESULT: PASS`；`KMD-HWS-SUSP-CTX deferred suspend` 执行
`driver/resvlink.h` 的 `RkgResvOsSuspendDeferPlan`，覆盖八种 `Active`、`Mapped`、`Resumed` 组合，以及“不是 `ACTIVE` 优先于已恢复、
已恢复优先于可达”的顺序。输入是设想值；开发板实测的脱链现场由 `KMD-SCH-SLOT-EVICT suspend gate` 回放。

| 组 | 覆盖什么 | 真实输入 |
|---|---|---|
| KMD-HWS-SUSP | `RkgHwqSuspendPlan` 的四种现场（在等 ack、已挂起、离槽、在槽）、离槽带冻结作业、两个标志同时为 1、动作名、两个 DDI 的名字与计数槽 | 开发板实测：没有组的上下文挂起返回成功（栅栏 1）；在槽组挂起打印 `CSG <u> suspend sent (in-flight 0, fence 1, rt <p>, ack deadline 100 ms)` |
| KMD-HWS-SUSP | 作废判定的两档、恢复判定的五档与判定顺序、TDR 类型与载荷判定 | 无组上下文与在槽组的返回值；恢复判不过时的六种原因取值 |
| H52 | 完成中断的句柄判定、`HwSch` 注册值的换算与写回 | 开发板实测的两个句柄：驱动句柄 FFFF898B16AC2340、运行时句柄 FFFF898B14C9A5D0；`HwSch` = 1、2、3 与非法值 |
| KMD-HWS-SUSP | 挂起确认后的重排跳过还在等 ack 的槽 | 开发板实测：两笔挂起在 85 与 52 µs 内确认，重排却对其中一个槽等满 100 ms（`sent 20 unacked 20`）。用例与取值见[优先级带的测试](../priority-bands/testing.md) |
| KMD-HWS-SUSP | `RkgHwqSysRunPlan`：调度线程执不执行无组队列（系统 / GDI 上下文）上的提交；整卡 TDR 的清理期（`Tdr.Active`）一律执行，其余要求 READY 且硬件可用 | 转储取值：窗口里 `Tdr.Active` = 1、`Eng->State` = `RESETTING`（2）、`Faulted` = 1。转储取的是 stage 4 之后的现场：`HwOk` 由 `RkgSchedHwOk` 推出（`HwOn`、`HwState` 不是 `BROKEN`、`IfaceReady` 三者相与），而 `IfaceReady` 到 stage ④ 的 `GpuFwResetHalt` → `GpuIfaceStop` 才清 0，故这一格 `HwOk` = 0 [推断]——必须执行，系统在 `PurgeSegments` 里等的就是它的栅栏；窗口 + `HwOk` = 1（stage 1～3 的现场）同样执行，窗口不看硬件可用；常态 `READY`（1）且硬件可用——照旧执行；判死未开窗、`LOST`（3）、`OFF`（0）、挂起（4）、`READY` 但硬件不可用——不执行 |

| KMD-HWS-SUSP | `RkgHwqReclaimPlan`：四种归属的判定（队列链表摘一次、本地批直接回收、待发表与已回收都拒绝、未知归属拒绝）；复位第一阶段与复位后排空走完后每个作业恰好回收一次；换回旧写法时排空那条作业摘两次链。另测 `RkgHwqDrainFirstPlan`：每轮复位以 `Tdr.T0` 为代号，第二轮复位（`Stage` 仍为 8）也写首行 | 开发板实测（包 30.0.1107.1908）：组 4103 CSG 3 CS 1 的硬件队列 `FFFFC20006632F30` 在 9461.096825 收下进度栅栏 2044 的提交（`1 staged`，没有 push 行），9463.470649 第一阶段写 `in-flight 0`（它只在待发表上），9463.508930 复位后的第一次排空处理它；另用离槽组 4097 的待完成作业、组 4103 在途作业的进度值 2043、无组队列的进度栅栏 4294968852。小转储 `0x139` 参数 3 的栈在 `RkgJobRetire`，作业的 `Link` 两个方向都指向调度线程栈 `ffffe80aa4c3e3f8`（排空的本地批） |
| `KMD-HWS-SUSP-ENG inject report and hw engine self reset`（`hosttest_sched`） | 注入的上报判定与看门狗共用一条"只报 ping 超时"的规则：硬件调度开、注入前没判死、原因 1 → 报；原因 2..6、硬件调度关、注入前已判死 → 不报。判死引擎的 `ResetHwEngine` 计划分两支：原因 1 且引擎 `READY`、无整卡 TDR → 自行复位；原因 2..6、引擎 `OFF` / `LOST`、整卡 TDR 进行中、没判死 → 按现有规则 | 开发板实测：`gpudiag engine fault 1` 注入后引擎 `READY`、判死原因 1（`HwSch` = 2，注入到系统判超时等了 29 s） |
| `KMD-HWS-SUB-SYS stale system submit drop`（`hosttest_sched`） | 复位窗口里暂存的系统上下文提交：复位前暂存且栅栏内存不小于提交值 → 丢弃（不执行分页记录、不写栅栏、不报中断）；栅栏落后于提交值 → 执行；清理期到达 → 照现行规则执行；栅栏已越过提交值 → 同样丢弃；值回绕按 64 位直比（与写入的 `RkgHwqProgressAdvance` 同一条，两条规则用同一对值核对） | 开发板实测：栅栏 `4294970797` 已到位、提交值 `4294970797`（系统在升级整卡复位前替它写完，丢弃）；`ResetHwEngine` 现场表读 `4294969267`、提交值 `4294969268`（栅栏落后于提交值，执行） |
| `KMD-HWS-SUSP invalidate terminated groups on ResetHwEngine`（`hosttest_sched`） | `RkgHwqInvalidateHandlePlan`：组没有句柄时记下运行时句柄；已有句柄、运行时句柄为空、等于驱动句柄 → 不记。`RkgHwqResetInvalidatePlan`：系统触发与作业超时触发、组被终止、有句柄 → 都作废（作业超时一支一律主因）；受牵连终止 → 作废带连带位；组未被终止 → 不作废；没有句柄 → 不作废；判定次序"终止 → 句柄 → 主因/连带"。`RkgHwqFailLogNote` / `RkgHwqFailLogForget`：两个栅栏交替写 4019 次 → 全行 2 条、累计行 15 条；拆队列清格回总数；表满按轮转顶掉；地址 0 与空表不进表 | 开发板实测：系统先判超时调 `ResetHwEngine`、组 4114 终止为主因、上下文运行时句柄 FFFF930486294E30（驱动句柄 FFFF930487573140，`CreateContext` Flags 0x14）→ 作废，计数 1；改动前现场（组没记句柄）→ 不作废；两个栅栏 FFFFF586FD6E0080 与 FFFFF586FD6E0180 的失败写栅栏 3479 与 540 次 |
| `KMD-HWS-SUSP-CTX suspend completions and hw queue page faults in the engine reset window`（`hosttest_sched`） | 引擎复位窗口里的挂起完成与硬件队列页错误：窗口里 `SUSPEND_CONTEXT_COMPLETED`（17）与 `HWQUEUE_PAGE_FAULTED`（12）→ 压住、新原因 `R_SYS_GATED`、两个计数各加 1；同一窗口里的第二笔页错误只计数；`SCHEDULING_LOG_INTERRUPT`（15）仍照常报；窗口没开时三者都照常报；只压住挂起完成时 `RkgHwqWinResume` → `REPLAY`；`RkgHwqWinSuspendReplayPlan` 的四档（没有待补报标记、补报、组已销毁、没有运行时句柄、句柄取错） | 开发板实测：没有组的上下文挂起与在槽组挂起的栅栏 `1`；组 4114 的运行时句柄 FFFF930486294E30、驱动句柄 FFFF930487573140；组 4103 CSG 3 CS 1 的硬件队列 FFFFC20006632F30 的进度栅栏 2044 |

收尾路径取 `HwGate` 共享（`RkgHwGateShared`）的等待没有主机单测：它调用内核的 `ExAcquireResourceSharedLite` 与临界区例程，只能在开发板上验。

## 开发板测试

### 两个组同时挂起后重排

1. `HwSch` 设为 2，重启 GPU 设备。
2. 运行会同时挂起多个组、又让它们有不同优先级的探针：`clprobe -loader` 的 ARM64 与 x86、`vkgfx` 三个架构、`vkcompute` 两个架构。
3. 查日志：
   - 每个挂起都有 `suspend sent` 与 `suspended (… acked 1, <微秒> us after the request)`，微秒数是两位数到三位数。
   - 重排行里没有还在等 ack 的槽；有跳过时行末写出槽号与原因。
   - 没有 `fw prio reorder ack timeout`、没有 `reset: CSG ack timeout`、没有 `tdr: ResetFromTimeout`。

### 系统挂起遇到预留区不可达

1. 将 `HwSch` 设为 2，重启 GPU 设备。
2. 在有未完成作业时结束进程：

   ```
   kmtsmoke -Kill 6 -Contexts 8 -Submits 16 -KillSharedCounters -Timeout 20000
   ```

3. 运行 ARM64 的加载器探针：

   ```
   clprobe -loader
   ```

4. 检查日志：每个 `suspend sent` 都有对应的 `suspended (… acked 1 …)`。出现 `suspend deferred` 时，其后必须有
   `suspend sent`、`deferred suspend completed by ResumeContext` 或组离开 `ACTIVE` 后的完成行之一。不得出现
   `reset: CSG ack timeout`、`tdr: ResetFromTimeout`、`0x119` 与新的小转储。

正常可达路径仍以 `suspend sent` 与确认行配对；推迟本身没有固件 ack，不得要求它凭空出现 `acked 1`。

### 复位之后进程能结束、设备能重启

1. 正常路径：探针全部通过，日志没有复位。进程与设备不受影响。
2. 复位路径（故障注入或重现）：在整卡复位之后结束用户进程、执行 `pnputil /restart-device`、关机。判据：
   - 进程能在 `Stop-Process -Force` 之后消失。
   - `pnputil /restart-device` 返回；设备重新启动后 `wddm27caps` 再次报告 `HwSchEnabled`。
   - 关机能走完，不需要断电。
   - 日志里 `tdr: ResetFromTimeout done in … us (stage 7, …)` 之后不出现 `vm: … without hardware access: gpu may still run` 一类的行（收尾路径在清理期照常拿到门、照常写硬件），也不应出现无限等待的现场（任何线程停在 `ExAcquireResourceSharedLite`）；随后进程能结束。

### 注入故障走引擎级恢复（不再升级整卡复位）

1. `HwSch` 设为 2，重启 GPU 设备。
2. `gpudiag engine fault 1`，随后提交一次作业（例如 `kmtsmoke -Timeout 10000`），等 10 秒。
3. 查日志与设备：
   - 注入后 3 s 内有 `hwq: GPU_ENGINE_TIMEOUT (node 0 engine 0): fault inject …` 一行（不再等系统的超时检测）。
   - 随后有 `reset hw engine node 0: engine faulted (reason 1): the driver reset it inside the DDI in … us … engine READY, the OS resumes with ResumeHwEngine`；组带硬件上下文时同一行的组数非 0，且作废段有 `hw context <p> (group <u>) invalidated` 行。
   - 随后系统调 `ResumeHwEngine`（`resume hw engine node 0: … scheduler woken …`）。
   - 没有 `tdr: ResetFromTimeout`、没有 `tdr: RestartFromTimeout`；桌面正常，`gpudiag disp` 的 `present id` 继续增长。
4. `bash tools/board/reboot-wait.sh reboot` 再 `wait 600`：回 `WINDOWS UP`，关机不卡住。

### 系统先判超时：被终止的组作废、应用收到设备移除

1. `HwSch` 设为 2，重启 GPU 设备。
2. 会话 1 运行 `d3d11probe -winhang`（第 61 帧排一次挂住的绘制）。
3. 判据：
   - 探针的 `win_hang result:` 一行是 `outcome=removed`，`GetDeviceRemovedReason` 不是 `S_OK`。
   - 内核日志在 `ResetHwEngine` 之前有 `hwq: context <c> (group <g>): hw context handle for DxgkCbInvalidateHwContext = runtime context handle <句柄> …`（该应用的上下文建硬件队列时写）。
   - 复位段有 `hwq: reset hw engine node 0: hw context <句柄> (group <g>, terminated by this ResetHwEngine) invalidated as the cause of the hang (collateral 0)` 与汇总 `reset hw engine node 0: 1 group(s) terminated, 1 hw context(s) invalidated, 0 failed`。
   - `after the job failed` 行不超过 8 行。
   - 之后桌面正常（Linkr 截图）。

### 引擎复位窗口里的挂起完成与硬件队列页错误（切片 `cleanup`）

切片 `KMD-HWS-SUSP:cleanup` 的读数 1、2、3（`board-checks.psd1`）。读数 1、2 只记录（`info`），读数 3 是判据；判据是没有 `0x119` 引起的意外重启（运行器的 `run.*` 行判 INVALID 时整切片 INVALID）、没有新的页错误与 `E` 级行。注入与复位本身写的 `E` 行不计：注入那一刻的 `reset: <原因>: engine faulted, completions stopped, waiting for the VidSch TDR`、作业超时上报的 `GPU_ENGINE_TIMEOUT`、整卡复位的 `tdr: ResetFromTimeout`；读数 1 另不计 `ResetHwEngine` 按设计失败、交系统升级整卡复位的 `engine reset round <n> step <m> … the OS escalates to an adapter reset`（读数 2 的引擎级复位应当成功，这一行在读数 2 里照样算）。

1. 切片用 `Switches` 写 `Parameters\HwSch` = 1 并重启 GPU 设备，运行器在切片结束时按原值恢复。不用一次性开关 2：驱动把一次性开关写回的 0 放在持久状态键，那个值只在参数键仍是 2 时作数（参数键不是 2 时驱动加载时删掉它、改读参数键），而用户态删不掉持久状态键里的值，再写 2 会一直被压成 0（开发板实测：内核日志报 `Parameters\HwSch 2 is held at 0 by the persistent state`，启用段没有硬件调度的声明行与设置行）。
2. 读数 1：用 `gpudiag.ps1 engine fault 2` 注入判死（判死原因不取 1，原因 1 现在由驱动在 `ResetHwEngine` 内自行复位），再提交一笔作业引出升级为整卡复位：查 `hwq: system context submit fence … dropped` 行、它之前的 `hwq: kernel fence #<n>: write` 行、之后的 `registry slot … never executed` 行与 `tdr: RestartFromTimeout` 行，以及 `ResetFromTimeout` 是否被调。
3. 读数 2：用 `gpudiag.ps1 engine fault 1` 注入并提交一笔作业引出引擎级复位，查 `SUSPEND_CONTEXT_COMPLETED … held`、`resume hw engine node 0: reset window closed` 与其后的补报行。复位窗口里有没有在途挂起随时序而定，不把“抓到 `held` 行”作为必过项。
4. 读数 3：停用再启用一次 GPU 设备（切片用 `pnputil` 的动作，等设备回到问题码 0、状态 OK）。停用再启用会卸载并重新载入驱动，重载时重读 `HwSch`：参数键仍是 1，重载后照样开硬件调度，系统重设缓冲。系统在适配器拆除时用条目数 0、CPU 指针为空解除调度日志缓冲，这一步早于 `DxgkDdiStopDevice`；启用之后系统对硬件调度节点重设缓冲。
   - 停用段有 `I hwq: scheduling log buffer released on adapter …`。
   - 停用段没有 `W hwq: set scheduling log buffer on adapter … entries 0, … -> STATUS_NOT_IMPLEMENTED`。
   - 启用段有 `hwsch: hardware scheduling declared on node 0`，并有新的 `hwq: scheduling log buffer set on adapter …`。
   - `engine: stop (…) from …` 一行只记录：运行器的判据按行判，表达不了两行的先后，解除行在它之前由人工看时间戳核对。
   - `D` 级日志里的 `hwq: scheduling log entry #…` 与 D3 → D0 一项要另开日志级别与另排操作，本切片不判。
5. 指标：不出现 `0x119` 引起的重启、不出现新的页错误与新的 `E` 级行（注入本身的 `GPU_ENGINE_TIMEOUT` 与 `tdr: ResetFromTimeout` 两类行不计）。

### 整卡复位的清理期要走完

1. `HwSch` 设为 1，重现整卡复位：判死原因 1 的注入现在走引擎级恢复（见上一节），这一节用其余触发，例如判死原因 2..6（挂起确认超时排复位）或引擎 `LOST` 后由系统升级；关闭硬件调度时的注入走老路，也可以作对照。
2. 查 `ResetFromTimeout` 与 `RestartFromTimeout` 之间的日志。判据：
   - 出现 `tdr: ResetFromTimeout done in … us (stage 7, …)` 与随后的 `tdr: RestartFromTimeout done`。
   - 两行之间系统送来的无组队列提交都执行并写了进度栅栏：系统分页队列的 `progress fence at … written` 值单调。
   - 不出现"复位窗口里执行分页记录、而栅栏已到位"的组合；复位前暂存、系统已完成的提交出现的是新写的丢弃行 `hwq: system context submit fence … dropped: the OS already completed it …`。
   - `tdr: RestartFromTimeout done` 之后没有每约 3 秒一次的 `ResetHwEngine`；桌面恢复。
   - 判不过 `RkgHwqSysRunPlan` 而队列上确有提交时写 `hwq: no-group context submissions left in the staged lists, not executed: …`，写明原因与取值；清理期里不应出现这一行。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-02 | 0.0.1102.1229 | 打开硬件调度 10 分钟不复位；挂起 8 次都报告了带运行时句柄的完成；开关写回 0 |
| 2026-11-03 | 0.0.1103.242 | 未通过：两个带硬件队列的组同时挂起后重排，20 个请求无一确认，随后整卡复位；之后进程结束不了、设备重启停止响应 |
| 2026-11-05 | 0.0.1105.1354 | 未通过：整卡复位窗口里两笔分页提交执行了，但值已在栅栏内存里、改动前不报 `MONITORED_FENCE_SIGNALED`，系统不再送下一笔分页包，两条系统线程（`PurgeSegments` 的 `WaitForFence` 与 `PurgePageTables` 的 `WaitForAllPagingEnginesIdle`）停在同一格上约 2 分钟后蓝屏取样。后来改为值到位也报、并按最后执行值收口；待开发板复验（见上一节） |
| 2026-11-06 | 0.0.1105.2337 | 未通过：收口档生效——窗口里两笔暂存提交执行并上报（skip #1/#2、report #10874/#10875，栅栏到 0x100001418）；之后系统建了六条退役前 `pg scanseg #3..#8` 分页记录但从未提交给驱动，VidMm 工作线程停等在分页引擎空闲判定上（目标 `0x10000141E`、内存 `0x100001418`，差六笔），复位线程停等在清空命令的完成栅栏上（目标 `0xFFFFEC7A`、内存 `0xFFFFEC79`），21 分钟不调 `RestartFromTimeout`（转储 20261106-e584）。后来加静默档：队列静默约 300 ms 且栅栏已收口时推进一个 SLACK 让系统通过；待开发板复验（见上一节） |
| 2026-11-06 | 30.0.1106.1358 | 未通过：静默档生效，无组队列的栅栏推进一次（`fence close-out #1`，到 `4296016665`）并上报，之后没有新提交，三条退役前 `pg scanseg` 记录没有执行，没有 `RestartFromTimeout`，桌面冻结约 90 分钟后蓝屏取样。关闭硬件调度时同样的注入通过。打开硬件调度时单个引擎的超时恢复（`kmtsmoke -Hang`）通过，`ResetHwEngine=2`、`ResumeHwEngine=2`，等待约 2100 ms |
| 2026-11-06 | 30.0.1106.1358 | 未通过（转储 20261106-e593）：静默档在系统睡进分页空闲判定之后 230 ms 才推进（3032.6658，`fence close-out #1`，到 4296016665，目标 4294968092，`MONITORED_FENCE_SIGNALED reported`），之后没有新提交、三条退役前 `pg scanseg #2..#4` 没有执行、没有 `RestartFromTimeout`，桌面冻结约 90 分钟后蓝屏取样。转储读出两个原因：分页引擎空闲判定读的是栅栏**内存**（`VidSchIsMonitoredFenceSignaled` 取同步对象 `+0x48`，内存已是 4296016665 ≥ 目标）但它是无限等待（`VidSchSubmitWaitFromCpu` 登记后 `KeWaitForSingleObject`），窗口里没有路径重新判它 [推断]——同步对象 `+0x60` 的记账值仍是推进前的 4294968089；复位线程停在同一张栅栏页 slot 0 的清空命令完成栅栏上（目标 `0xFFFFEC7A`、内存 `0xFFFFEC79`），它是工作线程的下游。后来改为窗口一打开就由复位线程在 `ResetFromTimeout` 里先执行暂存提交、再同步推进一次（`RkgHwqTdrPrimeFences`，不看轮数）；待开发板复验 |
| 2026-11-07 | 30.0.1107.353 | 打开硬件调度的整套回归（`-SkipFaultInject`）：只有已知的 `fl11probe -tess` 失败；关闭时同样只有这一项。打开时的整卡复位没有在这一次回归里单独测 |
| 2026-11-07 | 30.0.1107.1908 | 未通过：`HwSch` = 2、`gpudiag engine fault 1` 之后整卡复位的两个阶段都走完（`ResetFromTimeout done in 5032 us (stage 4, failed 0, hard reset 0)`，`RestartFromTimeout done (37757 us since reset)`）；随后 `kmtsmoke` 运行时蓝屏 `0x139`（参数 1 = 3，链表项重复摘除），栈为调度线程排空硬件队列时回收作业（`RkgSchedThreadMain` → `RkgHwqDrainSubmitLocked` → `RkgJobRetire`）。重启后硬件调度为关闭 |
| 2026-11-07 | 30.0.1107.1908（起点包，待复验） | 未通过（转储分析见上一条与[排障](troubleshooting.md)）：`RkgJobRetire` 在 `RemoveHeadList` 之后又 `RemoveEntryList` 一次，转储里作业的 `Link` 两个方向都指向排空的本地批。后来改为回收前必须先离开链表、同一作业只回收一次；待开发板复验（见上一节） |
| 2026-11-10 | 30.0.1110.148 | 通过（推进值换回真实值的两条判据）：`HwSch` = 2 重启 GPU 设备后 `HwSchEnabled=1`；`gpudiag engine fault 1` 加 `kmtsmoke -Timeout 10000`（作为触发，本身因设备移除 `SMOKE-09 FAIL … DEVICE_REMOVED`）：`ResetFromTimeout done` 1 次（2777 us）、`RestartFromTimeout done` 1 次，之后 60 秒没有 `ResetEngine`，`d3d11probe` `pass=8`，两张 Linkr 截图不同（时钟在走），没有重启。`HwSch` 改回 0：`pnputil /restart-device` 2 秒返回，`HwSchEnabled=0`，`d3d11probe` `pass=8`，`kmtsmoke -Timeout 10000 -Hang -HoldMs 3000` `SMOKE-18 PASS` |
| 2026-12-05 | 30.0.1205.343 | 通过（切片 `KMD-HWS-SUSP:cleanup`，`HwSch` = 2）：整卡复位 `RestartFromTimeout: stage 7, failed 0, hard reset 0`，系统上下文已由系统了结的提交丢弃不执行（3 行 `dropped: the OS already completed it`）；单引擎复位开窗口暂存本节点的完成上报，恢复时关窗口补报（`reset window closed: held 1 report(s)`）；停用再启用设备时释放调度日志缓冲，重新声明硬件调度并设置缓冲；三段都没有页错误与计外的 E 行，开关恢复为原值 |

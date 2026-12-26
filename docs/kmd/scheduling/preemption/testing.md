# 抢占的测试

## 单元测试

```
pwsh -NoProfile -File test\run-sched.ps1
```

结果：`RESULT: PASS`。`KMD-SCH-SLOT-EVICT suspend gate` 覆盖抢占原因在预留区可达与不可达时的结果，并复测换出原因的
开发板输入。测试执行 `driver/resvlink.h` 的纯判定，不模拟调度线程、分页线程与 DDI 的交错。

`suspend request record`（8 条）覆盖 `driver/suspack.h`：

- `RkgSuspInFlight`：六种发起方各自已发出与只置位、没有发起方、多个发起方并入；开发板实测组 5835 的抢占挂起已发出、等确认。
- 固件确认上限 4000 ms + 100 ms = 4100000 µs；开发板实测的确认时长 41226、80995、105883、111489、147442、255245 µs 都在上限内。

`suspend request rounds`（15 条）用 `driver/suspack.h` 的五个判定与 `driver/engreset_calc.c` 的 `RkgErSuspendPlan` 按轮次推进一个槽的模型（`group.c` 按同一组判定执行）：

- 换出、轮转、按 VM 换出（含 VM 忙时同时置轮转位）各一次：第 0 轮发出、第 1 轮没确认判 `WAIT`、第 2 轮确认（开发板实测 41226 µs）判 `OK` 并离槽，SUSPEND 只写一次。
- 抢占并入在途的轮转请求：不重发、发出时刻不变，等待计数只加一；确认后回 0。
- `FATAL`：没确认时终止、`TERMINATE` 确认后计数减一；挂起已确认又有致命事件时先解绑、再做终止簿记，计数只减一次。
- `ESCALATE`：带抢占位的请求在 900000 µs 升级、`TERMINATE` 不确认时记录与计数保留到复位解绑；轮转请求在 4100000 µs 升级。
- 硬件不可用判 `HOLD`、推迟的系统挂起判 `DEFER` 且不算在途，抢占来时发出；空槽判 `NONE`。
- 开发板实测的六个确认时长带抢占位都判 `OK`，计数回 0。

`preempt answer after the suspend`（12 条）覆盖 `driver/preemptplan.h` 的 `RkgPreemptSuspendWanted` 与 `RkgPreemptAnswerReady`：有被切下包的在槽组发 SUSPEND、确认离槽后才报 `DMA_PREEMPTED`，`LastCompletedFenceId` 是最后完成的编号（退役表取开发板实测的 1874707、1874774、1874775）；没有被切下的包仍在执行时当场应答。Blt 呈现记录在执行中收到抢占时（开发板实测：组 4231 的 fence 20154，`present blt record`，重提交 `flags 0x82`）与普通记录同样发 SUSPEND，判定不按记录类别区分。
- 测试不模拟调度线程的轮次。离槽保存剩余超时、加回量与离槽组到期的用例在 H16（`pwsh -NoProfile -File test\run-core.ps1`）。

`susp-ack-drop off` / `-softreset-only` / `-injected`（各 2 条，`test\kshim\test_kmd_sched_reset.c`，随 `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched` 运行）覆盖测试开关 `Parameters\TdrSoftResetFail` 的第二个值（缺省 0 = 关）：同一笔已被固件确认的中途抢占 SUSPEND（`req` 与 `ack` 的 CSG 状态位相同）在下表三种取值下各推一轮。

| 开关 | 第一轮 | 到上限（900000 µs）之后 |
|---|---|---|
| 0、没有这个值 | 确认到达、组 SUSPENDED 并离槽，`sched: group … suspended: CSG …` | — |
| 1 | 与 0 相同：值 1 只注入 TDR 的软复位失败，挂起路径不变 | — |
| 2 | 组仍 ACTIVE、留在槽上，写一行 `sched: fault injection TdrSoftResetFail 2 (Parameters\TdrSoftResetFail): … treated as not arrived`，没有 `escalated to terminate` | `sched: CSG … suspend request not acked … escalated to terminate this CSG`、`sched: CSG … suspend stuck (group …)`，组 TERMINATED、`Timedout` 置位、离槽 |

三种取值都断言 `RkgTdrSoftResetFailArmed`（1 与 2 为真、0 为假）——值 2 是值 1 的软复位失败与这一个挂起注入的合体。缺省路径（0）行为不变这一条在同一个用例里断言。

值 2 的那一次丢确认只在本次设备启动里用一次（`Dev->TdrSoftResetFailUsed`，`StartDevice` 每次清 0）：被丢的那一笔请求自己一直按没确认推进到升级，之后进来的挂起照常确认。`susp-ack-drop-injected` 在升级之后另推一轮另一个槽上的已确认请求，断言它照常离槽、没有第二行注入——一次注入只造一次挂死；一直丢的话每次抢占都让挂死重现，系统在 `TdrLimitTime`（60 s）里只给 5 次超时恢复，第 6 次直接蓝屏（转储与栈见下文切片的说明）。

`TdrSoftResetFail` 另有一条开机闸门（`test_kmd_reg.c` 的 `TdrSoftResetFail leftover ignored on the next boot`）：本次开机的第一次 `StartDevice` 读到不为 0 时按 0 处理、写一行 `W … left over from the previous boot: no injection on this boot's first start`，并把这次开机记进持久状态键 `TdrSoftResetFailBoot`。判据与写法同 `StartFailAt`（见[注册表参考](../../diagnostics/registry/reference.md)的“持久状态键”）：同一次开机内写值并重启 GPU 设备照常注入。

## 工具与步骤

- 工具：`kmtsmoke`，源码 `tools/kmtsmoke.c`，构建脚本 `tools/build-kmtsmoke.ps1`。
- 长任务模式：`kmtsmoke-arm64.exe -LongMs 3000`。取值范围 500～60000 ms。目标时长要大于系统的 2 s（`TdrDelay`），让长包跨过超时恢复的窗口；又要小于驱动的在槽作业超时 5 s（`JobTimeoutMs` 的缺省值），否则长包在运行完毕之前被作业超时杀掉，量不到中途抢占。
- 该模式用两个上下文：上下文 0 运行校准过的命令流循环，上下文 1 保持 4 个短包未完成，迫使 VidSch 抢占长包。开发板实测。
- 长包是纯命令流循环，不调用着色器。

## 判据

- 冒烟行：`SMOKE-41 PASS step=long_summary`，且 `long_done=1`、`exactly_once=1`、`job_timeout=0`、`short_submitted=short_done=short_counter`、`latency_ok=1`、`device_lost=0`。开发板实测。
- 校准：先取 3 份与长包同形（外 256 圈）的校准样本（预热包另计），取中位数折算速率。`step=long_submit` 的 `cal{ms=… min=… max=… runs=…}` 写出这三份样本与总运行次数；最大与最小相差过大时，`long_ms` 会离 `target_ms` 较远，重新运行一次再判。
- 作业超时与抢占失败分开判：长包被驱动的作业超时杀掉时，fence 仍然到达（驱动把被杀作业按完成上报），但结束计数 `[D+16]` 没写、外圈计数不到 `outer`，判据行是 `SMOKE-41 FAIL step=long_summary … exactly_once=0 job_timeout=1`，行尾的 `note=` 写明原因；内核日志同时有 `W sched: job timeout: group … killing the group` 与 `W retire: fence … error 0xc00000b5`。这时不是抢占丢了工作：驱动按在槽累计时间杀组，在槽约 5 s（`long_ms` 会更大，挂起时间不计入在槽）。`long_ms` 因此可能超过 `target_ms`（例如 `target_ms=6000`、`long_ms=6997`），判据由 `job_timeout=1` 兜住，不看这两个值的大小。
- 探针读不到作业超时的错误码：监视 fence 只带值，`0xC00000B5` 在驱动的 retire 行里；数据页的 status 字由 CS 自己写，包被杀时没有写。`job_timeout` 因此按"fence 到了但循环没有运行完毕"加"`long_ms` 不小于 5000 ms"认（在槽超过 5000 ms 才杀组，`long_ms` 不会比在槽时间小），最终以内核日志的 `job timeout` 行为准。
- 长包不触发 TDR：测试期间没有 `tdr:` 行。
- 挂起与恢复一一对应：`sched counts` 行里 `mid_suspend` 等于 `mid_resume`，`mid_abandon 0`。抢占挂起长包：每次 `preempt: request … 1 group(s) asked to suspend` 之后，长包的组有 `group … suspended: … origin 08`，随后才有 `preempt: DMA_PREEMPTED`；认领行写 `the group resumes where it was suspended`。
- 多进程不被抢占占满：四个进程并行运行 Vulkan 一致性测试的同步用例（下面"挂起在途时的作业超时"一节的清单与命令）时，`preempt: DMA_PREEMPTED` 行与它之前的 `ddi: preempt fence` 行相隔不到 1 ms；没有 `sched: job timeout … blocked reason 5` 的杀组行。
- 短包延迟：最大短包延迟乘 4 小于长包实测时长。开发板实测。
- 回归：`pwsh -File tools\run-stage2-t4b.ps1 -Package <包目录> -VulkanExpect gfx`，末行 `RESULT: PASS (0 failed step(s))`。
- 回归脚本的组丢失判据：`held-mid-packet` 与 `culprit` 之和等于肇事组数，`held-unstarted` 必须为 0。
- 挂起慢不判引擎死：几十到几百毫秒才确认的挂起，日志是 `group … suspended: … ack <µs> us`，不许伴随 `tdr:` 行或整卡复位；`sched counts` 的 `susp_escalate` 为 0。
- 挂起在途时的作业超时：多进程 Vulkan 一致性测试（下面"挂起在途时的作业超时"一节）的内核日志里没有 `status update not acked`、`escalate to adapter reset` 与 `ResetFromTimeout`；`W sched: job timeout: group <G> … killing the group` 只终止这个组。
- 等确认期间的新提交不上环：组还在等确认时，它队列的待发表不减少；确认或复位后才推入。
- 区分抢占的两个来源：`ddi: preempt fence N ...` 前后 1 ms 内有 `ddi: QueryDependentEngineGroup` 与 `ddi: CollectDbgInfo reason 0x141` 时，这次抢占是超时恢复的第一步，默认 `EngineReset = 1` 时随后必然出现 `tdr: ResetEngine`；`EngineReset` 为 0 时 `ResetEngine` 返回失败，系统升级为整卡复位。只有 `ddi: preempt fence` 与 `preempt: DMA_PREEMPTED` 时是调度抢占。`sched: stall kick` 行不是抢占请求。见[系统侧的复位条件](design.md#11.%20系统侧的复位条件)。
- 挂起在途时不发重排：抢占的挂起在途时，重排日志要么不出现、要么带 `CSG n not written: its suspend request is still waiting for the ack`；不许出现 `fw prio reorder ack timeout`（开发板实测的蓝屏现场是 `sent 1e unacked 10`，修复后该掩码里挂起在途的槽 0x10 不再发送）。主机侧的判定用例在 H57（用例 2c，槽掩码逐位断言）与 KMD-SCH-PRMT（同现场的挂起异步等待判定）。
- 引擎判死后的复位入口：单引擎复位的判定（`RkgErPlan`）对判死引擎（原因 2 = CSG ack timeout）回失败交整卡，原因值原样进失败日志；整卡两 DDI 总回成功。用例在 KMD-SCH-PRMT 第 2 条。

### 预留区挂起门与脱链交错

1. 连续运行 5 次长任务：

   ```
   kmtsmoke -LongMs 3000
   ```

   结果：每次 `SMOKE-41 PASS`、`RESULT PASS`。内核日志有 `preempt: request … (mid-packet` 行，没有抢占原因的
   `cannot be suspended: the reservation … is not linked` 行，证明预留区可达时的挂起行为不变。

2. 在有未完成作业时结束进程：

   ```
   kmtsmoke -Kill 6 -Contexts 8 -Submits 16 -KillSharedCounters -Timeout 20000
   ```

   结果：退出码 0，`SMOKE-29` 没有 `FAIL`。没有预留区范围内的 `pagefault:`、`suspend request failed`、`tdr:` 与新的小转储。
   出现抢占门控或脱链等待行时，同一组随后有 `DMA_PREEMPTED` 或 `suspended` 行。

开发板没有确定制造“脱链时仍有挂起待确认”的开关。不可达门控由主机纯判定覆盖，板上记录实际出现的门控与等待行。

### 挂起在途时的作业超时

触发条件是一个组的队列到作业超时的截止时间时，它的挂起正好在等确认。多进程运行时顶点/分块子队列在资源上阻塞 5 s 的 12 条同步用例能凑出这个条件，不保证每遍出现。

1. 用 `tools/cts/run-deqp-vk.ps1` 运行这 12 条用例的清单，`-Jobs 2 -BatchSize 6` 与 `-Jobs 4 -BatchSize 3` 各两遍。

   结果：内核日志没有 `status update not acked`、`escalate to adapter reset` 与 `ResetFromTimeout`；出现 `suspend not acked … waiting asynchronously` 时，后面是 `suspend acked after the async wait` 或 `suspend request failed`；测试结果没有 `Crash`。

## 开发板测试：挂起确认永远不来

停 GPU 设备时抢占刚从包中途恢复的组，CSG 挂起不应答、清缓存与软复位超时、固件挂死、整卡 BROKEN：这个现场 245 次上板没有自然复现，只出现在主动注入挂死的用例里。为造出这个现场，加了一个测试开关：`Parameters\TdrSoftResetFail` 取值 2 时，固件已经确认的 CSG 挂起也当作没确认（`driver/group.c` 的 `RkgSuspAckDropArmed`，判定只有这一处），请求到上限后升级成终止、写出现场判读，再走整卡复位的软复位失败、CRU 硬复位与电源域一段。取值 1 只有后一半（软复位判失败），值 2 把前一半也打开。

开关只对「设定之后的那一次设备启动」生效：本次开机的第一次 `StartDevice`（驱动随系统加载的那一次）读到不为 0 时按 0 处理，写一行 `start device: TdrSoftResetFail … left over from the previous boot: no injection on this boot's first start`，并把这次开机记进持久状态键 `TdrSoftResetFailBoot`；写开关之后重启 GPU 设备照常注入（`driver/device.c` 的 `GpuReadTdrSoftResetFailSwitch`）。依据：开关由脚本写进参数键，参数键按系统规定只读，开机时读到的值只能是上一次开机留下的——注入让开发板蓝屏时值就留在注册表里，此后每次开机约一分钟又蓝屏一次。值 2 的那一次丢确认同样只有一次：丢过之后，本次设备启动里后续的挂起照常确认（`Dev->TdrSoftResetFailUsed`）。

一直丢的话每次抢占都让挂死重现，而系统对每个适配器只给 `TdrLimitCount`（5 次）/`TdrLimitTime`（60 s）的超时恢复：转储（`cdb -z <dmp> -y 'srv*C:\symcache*https://msdl.microsoft.com/download/symbols;<驱动的 Release-ddi30 目录>'`，符号对上之后）的栈是 `dxgmms2!VidSchiSwitchFromSuspendedDevices → VidSchiCompletePreemption → VidSchWaitForCompletionEvent → VidSchiReportHwHang → dxgkrnl!TdrIsRecoveryRequired → TdrBugcheckOnTimeout`，参数 3 为 0（没有 DDI 返回失败）、参数 4 为 0xD；反汇编里 `0xD` 只有一处赋值，就在 `TdrHistoryIsLimitExhausted` 为真、`TdrDebugMode` 不为 3 的分支上。恢复上下文（参数 1）的类型字为 9（`ENGINE_TIMEOUT_PROMOTED`）：先走单引擎复位，驱动的 `DxgkDdiResetEngine` 因 `EngineReset = 0` 返回失败、升级整卡复位。那一次 `DxgkDdiResetFromTimeout` 与 `DxgkDdiRestartFromTimeout` 都没有被调用（驱动日志最后一行是 `reset: CSG ack timeout: engine faulted, completions stopped, waiting for the VidSch TDR`，没有 `tdr: ResetFromTimeout`），所以「软复位失败 → CRU 硬复位 → 电源域恢复」这一段的入口一次都没到；两个 DDI 本身恒返 `STATUS_SUCCESS`（返回失败即蓝屏），返回值不是失败点。

切片 `KMD-SCH-PRMT:susp-ack-drop`（`board-checks.psd1`）写三个开关并重启 GPU 设备：`TdrSoftResetFail = 2`、`EngineReset = 0`（让挂死升级整卡复位）、`HwSch = 0`（软件调度；硬件调度的 `ResetHwEngine` 不读 `EngineReset`）。组末由运行器恢复原值并重启，切片末尾另有一整板重启（升级或复位进 BROKEN 时把开发板交回干净状态）。

1. 前提：本次驱动加载读到注入。内核日志在最后一次驱动加载行之后有 `start device: TDR soft reset failure injection 2, CSG suspend ack dropped`；读不到时本片判 INVALID。

2. `kmtsmoke -LongMs 3000` 逼出 VidSch 对长包的抢占。确认被注入丢弃，组在 900 ms 升级成终止，扣着节点 0 的栅栏等 TDR，系统在 2 s 之后发整卡复位。

   这一步只负责造现场：注入是「设备启动之后第一次被确认的 CSG 挂起」，开关组的设备重启之后桌面在一秒内就抢占一次，把这一次丢确认用掉，轮不到这里的 `kmtsmoke`（包 30.26.1214.2028 的读数：九项判据在 `load:klog` 里一行都没有，整串在 `restart-on-klog.txt` 里）。所以判据不读这一步的内核日志。

   结果（判据按次序）：`sched: fault injection TdrSoftResetFail 2 (Parameters\TdrSoftResetFail): CSG … treated as not arrived` → `sched: CSG … suspend request not acked (group …, field Ack … req …): escalated to terminate this CSG` → `sched: CSG … suspend stuck (group …)`（三至四行现场）→ `reset: MCU halt + soft reset failed …: pulsing a CRU SRST_GPU hard reset and retrying once` → `cru: SRST_GPU hard reset pulsed` → `reset: hard reset: GPU power domain cycled (bus idle granted` → `fw: all sections reloaded` → `fw: MCU booted after … us` → `tdr: ResetFromTimeout done in … (stage 7, failed 0, hard reset 1)`。没有 `fw: Failed to boot MCU`，也没有 `start device: leftover GPU state not cleared`。

3. 读数窗口（`load-trace` 一步）：从最后一次驱动加载行读到内核日志末尾，跨代按 `.log.N` → 当前文件的次序接起来，合计最多 16 MiB，只把这一串有关的行写进这一步的输出（注入、升级、挂起现场、软复位判失败、脉冲、断电再上电、重载、MCU 启动、`ResetFromTimeout` 完成，以及启动一侧的注入与残留状态行）。九项判据与 `nobootfail`、`noleftover`、`readings` 都读它——链落在重启段（这次上板的样子）或落在 `load` 这一段（桌面没抢先时）都判得出。链断在中间时那几条判 FAIL 并写出缺的行；找不到驱动加载行时这一步只写一行 `KLOG-WINDOW missing: …`，由 `armed` 的前提先拦下本片（INVALID）。

4. 普通 `kmtsmoke -Timeout 10000`：末行 `RESULT PASS`，证明复位之后的新提交照常完成（TDR 之前打开的句柄已失效）。

注入只是判定：固件确实确认了挂起，硬件按真实序列停下，`OUT` 页上的确认位不被改写。恢复之后删掉 `TdrSoftResetFail` 并重启 GPU 设备（运行器的组末还原会做），缺省路径不变。

## 开发板测试：抢占与作业超时的负载切片

切片 `KMD-SCH-PRMT:preempt-load`（`board-checks.psd1`）把挂起与作业超时的四条判据在四种负载下一次跑完；其中"作业超时杀组时写出挂起在途与没计入超时的时长"那一条（`PL-DIAG`）在这一片的负载下没有作业超时杀组（`kills=0`），归切片 `preempt-mid` 判（软件调度下到期直接杀组），`preempt-load` 只记录那一行。

四种负载：

0. `vkcompute` 分两段跑，两段都带 `RK_VK_SPLIT=0`（另外三种负载打不出秒级作业，见下）。
   第一段：单独一个进程、`-long -long-wgs 1 -long-ms 900`。派发里只有一个工作组、也没有别的进程争这块 GPU，时间戳夹住的就是
   那个工作组自己的跨度，判据 `spin-solo` 判这一行（`PL-SPIN-SOLO long=ok wgs=1 wg_ms=<n>`）——它就是"单个工作组跑到 900 ms"
   的证据。900 ms 取在作业超时（2000 ms）之内，这一段不会被杀组。
   第二段：三个进程并发，都用第一段量到的迭代次数（`-long-iters <n>`：直接给迭代次数、跳过校准）；第 1 个用 8 倍
   迭代（约 7 s 才结束，跨过 2000 ms 的作业超时），另两个延后 1.5 s 起、各跑 900 ms 的两个派发，让节点一直有进展。驱动在第 1 个
   进程的组上到 2000 ms 发抢占探测（`sched: job timeout probe`，上限 1.7 s；`jobtimeout.h` 的 `RkgJobTimeoutExpiryPlan` 在
   组里有 CS 在执行时走这一支），VidSch 若同时发 `PreemptCommand`，同一笔请求并入中途抢占位、上限变成 900 ms。这一段的
   `TEST long` 行、`ERROR:` 行与退出码只记录：要的是现场。
1. `benchncnn 4 4 2 0 0`（GPU 档，35 个模型、每个 4 轮、只用大核、不冷却）连跑 3 次。本片只判内核行，应用退出码只记录。
2. 会话 1 的 `llama-bench -m <模型> -ngl 99 -p 512 -n 32 -r 1`：读提示词的单个计算包就是下面验证记录里 2026-11-03 两次读数的现场，dwm 同时在合成桌面。
3. 板上 CTS 包 `vk-default\synchronization.txt` 里的 `dEQP-VK.synchronization.*`，由 `run-deqp-vk.ps1 -Jobs 4` 四进程运行。整组太长，按固定步长抽到至多 400 条，条数与步长写进 `CTS-CASES` 行：这一片要的是四进程同时提交时的中途抢占与资源互等，不是一致性结论。

负载 1、2 用的是第三方程序与模型，不随仓库和驱动包提供，由测试者自备并放到开发板上；第 3 项的 CTS 包按 [Vulkan 一致性测试](../../../testing/conformance/cts/README.md)用 `tools\cts\build-deqp-vk.ps1` 构建：

| 负载 | 是什么 | 放在开发板上的位置 |
|---|---|---|
| `benchncnn` | ncnn 自带的基准程序，Vulkan 版 Windows ARM64 构建 | `C:\rock5t\ai-bench\<任意目录>\ncnn\benchncnn.exe`，同目录带它读的 `.param` 与 `.bin`；有多个目录时取最新的一个 |
| `llama-bench` | llama.cpp 自带的基准程序，Vulkan 版 Windows ARM64 构建 | `C:\rock5t\ai-bench\<任意目录>\llama\llama-bench.exe` |
| 模型 | `qwen2.5-1.5b-instruct-q4_0.gguf`（Qwen2.5 1.5B Instruct 的 Q4_0 量化 GGUF） | `C:\rock5t\ai-bench\models\` |
| Vulkan CTS | 带 `deqp-vk.exe` 与 `vk-default\synchronization.txt` 的 CTS 包 | `C:\cts\<目录>\`；`run-deqp-vk.ps1` 放在 `C:\cts\` 或包目录里 |

缺任一样时末步 `scan` 写 `PL-STAGE missing: <缺的项>`，本片记 SKIP，不判失败。

为什么要 `vkcompute` 这一项：

- 原问题的现场（2026-10-31 与 11-07 的验证记录）是 `benchncnn` 的 `vision_transformer`：一次提交里单个长派发，`RK_VK_SPLIT=0` 时整次提交 12.8 s，挂起确认 47 ms 之后 2.05 s 没有进展、系统发抢占复位；开着切分时同一模型的派发都被切成 500 ms 以下的片。原现场拿到的最长确认是 111 ms（`suspend request failed`，111489 µs），**一次也没有到 900 ms**——判据 `suspend-async` 要的“超过 900 ms 才升级”在原现场同样打不出来。
- 挂起请求的确认要等正在跑的工作组结束，工作组只有几十毫秒时确认就是几十毫秒（板上实测 41～255 ms），单个工作组必须跑到秒级才碰得到 900 ms 的回报期限。要让"一个工作组"这个量可量，派发里只能有一个工作组（`-long-wgs 1`），而且得在没有别的进程争 GPU 的那一轮里量——`gpu_ms` 是首尾两个时间戳夹住的整次派发，别的进程同时压这块 GPU 时它算进了别人的时间片，只会被拉长（三个进程同时校准时迭代次数相差可达 8400 倍）。`RK_VK_SPLIT=0` 保证这个派发不被切分：开着切分等于把作业又缩回毫秒级（`dispatch split … target_ms=500`）。
- 释放 900 ms 上限的 `RKG_SUSP_PREEMPT` 位只在系统调 `PreemptCommand` 时置（`submit.c` 的 `RkgSchedPreemptTake`），而这条 DDI 只对软件调度的上下文来（见[硬件调度](../../hw-scheduling/README.md)）；缺省声明硬件调度时 Vulkan 上下文走硬件队列，节点 0 上没有 `preempt: request`，腾槽的挂起（origin 01，`RKG_SUSP_SWAP`）挑的是空闲组、按定义很快确认。所以这一片让负载自己触发一类能到上限的挂起：2000 ms 的作业超时 + 跨过它的单个工作组 = 抢占探测（`RKG_SUSP_PROBE`，1.7 s）。`scan` 另打 `PL-PREEMPT requests=… ack_preempt=… ack_probe=… ack_room=…` 与 `PL-SUSP` 的 `max=`，先看这几项就知道 VidSch 有没有发 `PreemptCommand`、确认落在哪个量级。节点 0 的抢占请求那一族由切片 `preempt-mid` 判，见下一节。
- `benchncnn`、CTS 给多进程的短提交与资源互等，`llama-bench` 给原现场，退出码都只记录。

各步的 Vulkan 设备选择：`vkcompute`、`benchncnn` 与 CTS 三步设 `VK_LOADER_DRIVERS_SELECT='*panfrost*'` 只装本驱动的清单，并设 `VK_DISABLE_VKON12_DRIVER_SORTING='1'` 关掉兼容包的驱动排序隐式层（兼容包里的 Dozen 也在同一块适配器上列出一台设备，见 [GL/VK on 12 的平台说明](../../../d3d12/system-layers/gl-vk-on12/platform.md)）。会话 1 的 `llama-bench` 是 High 完整性进程，加载器变量不生效，改由 `GGML_VK_VISIBLE_DEVICES='0'` 只取第 0 个设备（PanVK）。`PL-SPIN-ENV` 与 `PL-LLAMA-ENV` 行把子进程实际看到的变量打出来，只记录。合批（`lc-agent-run.ps1 -Action batch`）这一路按同一份环境变量表把等价的 `step-<名>.ps1` 写进证据目录（只写不传），它记的是打算传什么，不是子进程收到的证据。

造出让路与诊断两支的办法：`Parameters\JobTimeoutMs` 从缺省 5000 缩到 2000 ms（切片的 `Switches`，`Restart = 'gpu-device'`），组末由运行器恢复原值并重启。作业超时因此在单个包跑完之前到期，走到[硬件调度下作业超时到期的改判](../../recovery/fault-detection/design.md#3.7%20硬件调度下作业超时到期的改判)：同组还有能运行的队列时续期（`deadline renewed by 2000 ms, renewal …`）、组里有 CS 在执行时发抢占探测（`job timeout probe`），到期仍判死时写诊断行。

四条判据都从内核日志里数出来：第一步 `mark` 记下内核日志此刻的长度与 NTFS 文件 ID（游标），之后每个负载步完成时立刻扫"上一步游标到当前末尾"的增量段并累加计数（跨轮转按文件 ID 找游标那一代，每段核验从头读到尾），末步 `scan` 补扫最后一段后汇总，打印 `PL-*` 行，判据判那几行。只在末步从 `mark` 读到现在不够：负载写出的日志超过 4×64 MiB 的轮转环时 `mark` 所在那一代会被删掉；也不按 `loaded (` 行切窗口：组末还原开关的那次设备重启会写最后一行加载行，负载的读数全在它之前。`preempt-mid` 有一份同样的 `scan`，`PL-DIAG` 那一族由它判。

| 判据 | 内核行 | 本片的判法 |
|---|---|---|
| `suspend-async` | `sched: CSG <n> suspend request not acked (…, <us> us, limit <limit> us): escalated to terminate this CSG` | 至少一次 `<us>` 不小于 900000，且没有一次在 `limit` 之前升级。带中途抢占位的请求 `limit` 就是 900 ms（`render.h` 的 `RKG_PREEMPT_ANSWER_LIMIT_US`），带抢占探测位的 1.7 s（`suspack.h` 的 `RKG_SUSP_PROBE_LIMIT_US`）；`limit` 取 900000 的条数只记录 |
| `suspend-inflight` | `sched: job timeout diag #<n>: group … in slot <ms> = runnable <ms> + suspend request in flight N ms (M ms of it not counted against the timeout)`（`submit.c` 的原文，`N` 两侧没有括号） | 有一次作业超时杀组写了诊断行，且那一行 `N` 与 `M` 都不为 0（`group.c` 的 `RkgCsSlotResetLocked` 加回、`jobtimeout.h` 的 `RkgJobTimeoutAckCredit`）。这一族由切片 `preempt-mid` 的 `preempt-diag` 判（软件调度下到期直接杀组才写得出这一行）；`preempt-load` 只记录 `PL-DIAG`：这一片的负载下没有作业超时杀组，把它当判据只会让这一片永远判红 |
| `jobtimeout-yield` | `sched: job timeout: group … waits in SYNC_WAIT … deadline renewed by <ms> ms, renewal <k> of this queue`；等资源的续期（`resource renewal … of 6`）；抢占探测（`sched: job timeout probe: …`） | 到期不杀组而改判的三种（同组还有能运行的队列时续期、等资源续期、先发抢占探测）至少出现一种；各自的条数与探测通过的次数只记录，杀组时写出的诊断行归 `preempt-mid` 的 `preempt-diag` |
| `scan-window`、`readings-work` | `PL-SCAN … window=mark incomplete=0`；`PL-READ <族> <原文>` | `scan` 从 `mark` 记的那一段读起且各段完整，且至少一条负载的原文样本（`PL-READ` 每次至少打一行，一条样本也没有时打 `PL-READ none`）；探针在板上没干活时这两条判红 |
| `ack-timer`、`ack-no-timeout` | `sched: group … suspended: … ack <us> us`；`sched: CSG … start/resume request timed out`、`sched: CSG … terminate request timed out`、`sched: CSG … status update not acked within` | 至少一次挂起确认在系统时钟节拍（15.6 ms）之内返回（`1～14999 µs`）：异步挂起由硬件 `JOB_IRQ` 亚毫秒级直接唤醒（实测空闲换出多在 150～1800 µs 内完成），而不是按系统时钟节拍睡到下一拍（>= 15.6 ms）才看到；同时启动、复位与终止的请求没有新的超时行 |

四条之外的行（`sched counts`、杀组行、升级与续期的原文）与各负载的应用退出码只记 INFO，不改变判定。

各负载都可能让组被杀、应用丢设备：`JobTimeoutMs` 缩到 2000 ms 之后，`vision_transformer` 这类单个长派发在 2 s 到期、发抢占探测，探测不确认就升级成终止，进程随之丢设备。这是本片要造的现场，退出码不作判据。

### 切片 `preempt-mid`：节点 0 的中途抢占

`DxgkDdiPreemptCommand` 只在软件调度的上下文上来（[硬件调度](../../hw-scheduling/README.md) 的提交路径一段），所以这一片把
`HwSch` 写成 0，`JobTimeoutMs` 同时缩到 2000 ms。两个开关都在驱动加载时读，`Restart = 'reboot'`：组首写值并整板重启一次，
组末运行器还原并再重启一次。

负载分三段，都用板上现成的开关（`vkcompute -long` 自带校准，不给 `-long-iters`，按校准行 `calibration attempt` 同步）：

0. 阶段 0（长度证据）：单跑一个单工作组长包（`vkcompute -long -long-wgs 1 -long-ms 900`，`RK_VK_SPLIT=0`，在 2000 ms 作业超时之内），正常跑完并打出 `TEST long … wg_ms=<n>` 供 `spin-long` 判据检查。
1. 阶段 A（给出 900 ms 的回报期限）：进程 1 交单工作组长包（`-long-wgs 1 -long-ms 4000`）；等它打完校准行再等 900 ms 才起**一轮**短提交（`kmtsmoke -Contexts 8 -Submits 16`）。
   这 900 ms 里节点 0 没有任何完成，进展标记不前进，系统在这之后发来的 `PreemptCommand` 因此落在
   `SentAt - Node0ProgressAt >= 800 ms` 的区间里、回报期限落到 900 ms（`render.h` 的 `RKG_PREEMPT_ANSWER_LIMIT_US`，
   `suspack.h` 的 `RkgSuspPreemptAnswerUs` 取"按请求算"与"按进展算"的晚者）；单个工作组不能在期限内停下，于是到 900 ms
   升级为终止（`PL-ESC` 的 `limit900`、`over900`）。
2. 阶段 B（可抢占那一侧 + 作业超时诊断）：进程 1 交多工作组长包（`-long-wgs 4096 -long-ms 4000`：4096 个工作组分约 64～128 波、每波仅数十 ms，固件能在几十 ms 内干净确认 `ack_preempt` 而不升级为挂起超时），等校准完再等 400 ms，只起**一轮**轻量短提交（`kmtsmoke -Contexts 2 -Submits 4`）把一次挂起在途确认记入该组并经 `DMA_PREEMPTED` 重置 OS 2 s TDR；随后不再起新短提交，长包无阻跑满 2000 ms 驱动作业超时，早于 OS TDR 触发软件调度到期即杀组并写出诊断行（`PL-DIAG` 四项均非零）。

判据：`preempt-requests`（`requests` 与 `ack_preempt` 都不为 0）、`preempt-esc`（`early=0`、`over900` 与 `limit900` 都不为 0）、
`preempt-diag`（`kills/diag/inflight/notcounted` 都不为 0）、`spin-long`（至少一次派发跑满 900 ms 的 0.75 倍）、`scan-window` 与
`readings-work`（同上）。

`PL-YIELD` 那一族留在 `preempt-load`：作业超时到期后的续期与抢占探测只在硬件调度下存在（`submit.c` 的
`RkgSchedTimeoutExpiryLocked` 在 `HwSchActive = 0` 时直接判杀组），两片因此各判一半，同一块板上一次跑完。

两片都在电脑上有回归自测：`pwsh -NoProfile -File tools\ci\test\test-prmt-preempt-load.ps1`（`tools/ci/host-ci.py` 的
`test-prmt-preempt-load` 项，约 3 秒）。它把两组样本读数（一组判红；一组三条判绿、诊断那一族仍红）交
判据判，把 `driver/submit.c` 的诊断行原文交 `PL-DIAG` 的正则判（核它匹配得上、两个捕获组就是挂起在途与没计入超时那两个
毫秒数；两片的那一条是同一份文本），另判 `preempt-mid` 有/没有抢占请求两种读数，最后解析两片的 `mark`、`scan` 与 `spin`
脚本。末行 `TEST-PRMT-PREEMPT-LOAD: PASS (60 checks)`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-17 | 0.0.1017.243 | 中途抢占成立；长包 9143 ms、`exactly_once=1`、`device_lost=0`。回归 1 步因日志判据未适配失败，与抢占本身无关。 |
| 2026-10-17 | 0.0.1017.314 | 回归 0 FAIL；长包 9029 ms、短包 34792 个全部完成、最长 157.2 ms。 |
| 2026-10-17 | 0.0.1017.243 | `MidPreempt = 0` 对照：约 2.3 s 触发 TDR。 |
| 2026-10-17 | 0.0.1017.243 | 12 上下文压力、Chrome、Edge、dwm 正常。 |
| 2026-10-27 | 0.0.1027.1835 | 偶发一次超时：ARM64 `d3d11probe -gs` 的 `gs_big` 在 tiler 堆连续扩到 44 块时被中途挂起，恢复后队列 2 秒没有进展，按超时重置引擎，探针后续各项都返回 `0x887a0005`。同包与 0.0.1027.1942 上再运行 12 次都不出现。日志有 `group 4124 suspended`、`stall kick #128`、`engine-reset group 4124 off slot (was suspended)` 三行。 |
| 2026-10-31 | 0.0.1031.815 | 着色器任务的挂起 ack 第一次超过 100 ms：benchncnn 的 `vision_transformer` 两次运行各一次 `suspend request failed`（111489 µs、105883 µs，`0xc00000b5 acked 00000000 state 1`，没有 CS 致命错误），引擎判死、整卡复位。同一程序成功的挂起 ack 41226 µs、47312 µs；llama-completion 的组 6 秒内挂起 36 次，27 次超过 10 ms，最长 73905 µs。异步等待与 900 ms 上限见[挂起等待与 CS 致命错误](design.md#8.%20挂起等待与%20CS%20致命错误)；这条规则没有上板验证。 |
| 2026-11-03 | 0.0.1103.36 | llama.cpp 读提示词的单个计算包（三条子队列，计算流 13376 字节）触发超时恢复。提交后 2.023 s 系统调 `QueryDependentEngineGroup`，84 µs 后调 `PreemptCommand`，398 µs 后调 `CollectDbgInfo`、原因 0x141；挂起确认 54811 µs，`DMA_PREEMPTED` 报 83 与 6898；109 ms 后系统调 `ResetEngine`，这个组按肇事组终止，保留的提交丢弃，应用收到设备丢失。这次抢占是超时恢复的第一步，不是调度抢占，抢占成功也照复位，见[系统侧的复位条件](design.md#11.%20系统侧的复位条件)。同一次运行的 benchncnn 一轮 `preempt` 从 83 增到 92，期间 9 次调度抢占都报完成、没有复位。对照：10-17 的命令流长包运行 9029 ms 不复位；另一轮 `long_ms=9143` 的测试里 `preempt 430`、`mid_suspend 292`，都是第二个上下文持续压节点、调度抢占不断推进进展标记。 |
| 2026-11-03 | 0.0.1103.707 | 同一 llama.cpp 命令复测三项。不开桌面合成：`QueryDependentEngineGroup`、`PreemptCommand`、`CollectDbgInfo` 原因 0x141 三行在同一毫秒内，随后 `ResetEngine`，与上一行的结论一致。会话 1 用每 250 ms 写一行的控制台窗口保持桌面合成：日志没有 `tdr:` 行，系统没有复位；但读提示词的包从推入到第 5.11 s 被驱动的作业超时终止（`job timeout … waited 5009 ms … killing the group`），其间这个组被调度抢占挂起 25 次，挂起的时间计入了作业超时。`-p 64` 运行完毕，没有超时。`kmtsmoke -LongMs 6000` 的长作业同样在约 5 s 时被作业超时终止，`device_lost=0`，与 10-31 相同。 |
| 2026-11-07 | 30.0.1107.353 | `-LongMs 6000` 10 次失败 1 次（`long_ms` 6997），`-LongMs 12000` 3 次失败 1 次（`long_ms` 7174），`20000` 失败（`long_ms` 7238）；失败都是 `exactly_once=0`，日志 `W sched: job timeout ... waited 5001 ms`，`device_lost=0`，没有超时恢复。探针的目标时长要调整 |
| 2026-11-07 | 30.0.1107.1147 | `kmtsmoke -LongMs 3000` 20 次全部 `PASS`，`job_timeout=0`，`long_ms` 4098～4595，内核日志没有 `job timeout` 与 E 行。另有一例符合"系统侧的复位条件"一节：`benchncnn` 设 `RK_VK_SPLIT=0` 时，`vision_transformer` 的一个提交被中途挂起（确认 47 ms）、恢复，恢复后 2.05 s 内没有完成；系统调 `QueryDependentEngineGroup`、`PreemptCommand`，0.5 ms 后调 `CollectDbgInfo`（原因 `0x141`），挂起确认 31 ms，之后 `ResetEngine` 终止该组。两轮都如此 |
| 2026-11-08 | 30.0.1108.452 | 短包按格写序号之后：`kmtsmoke -LongMs 3000` 20 次全部 `SMOKE-41 PASS`、`RESULT PASS`，`short_missing=0`，`long_ms` 3028～3410 |
| 2026-11-11 | 30.0.1111.1901 | 多进程 Vulkan 一致性测试的 12 条同步用例：`-Jobs 2 -BatchSize 6` 一遍与 `-Jobs 4 -BatchSize 3` 一遍各出现 1 次 `E sched: CSG 3 status update request timed out` 与 1 次整卡复位（`ResetFromTimeout done … groups terminated`）；`-Jobs 1` 一遍 0 次。原因是作业超时检查对挂起在途的槽发 `CSG_STATUS_UPDATE`，见[挂起在途时不向同一个槽发请求](design.md#7.%20锁、IRQL%20与执行线程)。让路规则没有上板验证。 |

## 未覆盖

- 挂起在途时的作业超时（不发等确认的请求）没有上板读数；判据见"挂起在途时的作业超时"一节，读数由切片 `KMD-SCH-PRMT:preempt-load` 取（见"开发板测试：抢占与作业超时的负载切片"）。
- 挂起在途时终止这个组（带在途作业的进程在挂起等确认期间退出）没有判据：固件是否确认 `TERMINATE` 没有开发板证据。

- 着色器任务的挂起没有专门判据，只经桌面、Edge、Chrome 日常负载覆盖。
- 单个包在槽上的累计运行时间没有判据；读提示词的长包在桌面保持合成时能否在作业超时内运行完毕，没有通过的板上证据。
- 分页包被抢占后的重提交路径没有被 `-LongMs` 覆盖，测试期间没有分页包。
- 同一组有多个已上环的保留项时，后续项提前执行的风险没有板上证据。
- 挂起时 tiler 堆正在扩块、恢复后不再前进的情形只在板上遇到过一次（见上表中 `d3d11probe -gs` 的 `gs_big` 一条），没有能稳定复现的判据。
- 着色器任务的挂起 ack 要几十毫秒，表中 `vision_transformer` 的两次超过 100 ms 后被判引擎死。没有能稳定复现的工具判据；用 benchncnn 的 `vision_transformer` 复现，见[板上基准与对照的测试](../../../compute/ai-inference/bench/testing.md)。
- 命令流循环的挂起 ack 最长 448 µs，那是 `kmtsmoke -LongMs` 的命令流循环，不运行着色器。着色器任务的 ack 是几十毫秒，两者不是一回事。
- 挂起请求一律异步、到上限升级为终止，与抢占在组离槽之后才应答，都没有上板验证过。判据只有主机单测 `mid-suspend-wait`、`suspend request record` 与 `preempt answer after the suspend`、`susp-ack-drop`，加上板上要运行的三条：benchncnn 连续运行 3 次、`kmtsmoke -LongMs 3000`、`kmtsmoke -Hang` 仍在约 2.0～2.2 s 内 TDR `[推断]`。升级这条路径由切片 `KMD-SCH-PRMT:susp-ack-drop` 的注入造出，见本文件“开发板测试：挂起确认永远不来”一节；自然负载下的异步等待与升级、挂起在途不计入作业超时、让路与诊断行、高精度定时器四条由切片 `KMD-SCH-PRMT:preempt-load` 一次判，见本文件“开发板测试：抢占与作业超时的负载切片”一节。两个切片都还没有上板读数。
- `-LongMs` 的目标时长要短于作业超时。驱动杀掉在槽累计超过 `JobTimeoutMs`（缺省 5000 ms）的作业；目标取 3000 ms 时，校准的偏差仍可能让长包接近 5 s。这时 `SMOKE-41 FAIL … job_timeout=1`，判据行写明原因，内核日志有 `W sched: job timeout … killing the group`；这次运行没有量到中途抢占，重新运行，不要读成抢占丢了工作。
- 同形校准样本取中位数之后的实际偏差没有开发板读数。判据仍按 `job_timeout=0`、`exactly_once=1` 与 `long_ms` 判；`long_ms` 离 `target_ms` 过远时先看 `cal{min max}` 的差值。
- 单个提交的 GPU 时间超过 `TdrDelay` 的情形没有驱动侧的通过判据：这种情形下系统必定复位节点，驱动无法改变 `[推断]`。`kmtsmoke -LongMs` 不被判超时不是长包获得豁免，而是第二个上下文持续压节点、调度抢占不断推进进展标记；测试工具没有只放一个长包的对照。
- 建上下文时置 `DisableGpuTimeout`（系统改调 `QueryEngineStatus` 判断进展 `[推断]`；`QueryEngineStatus` 返回无响应时系统仍会复位）的路径本板未验证。该位由 D3D 用户态驱动在 `CreateContext` 时传入；本项目的 Vulkan 用户态驱动建上下文时把 `Flags.Value` 置 0（`pan_wddm_kmod_group_create`，`mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_kmod_submit.c`），即不置这一位。

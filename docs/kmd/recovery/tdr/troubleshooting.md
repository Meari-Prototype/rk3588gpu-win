# TDR 复位与重启的故障排查

## 排查起点

先看内核日志里 `tdr:` 的五行：进入现场、`ResetFromTimeout done`、`RestartFromTimeout`、`post-reset`、`done`。缺哪一行就停在哪一步。

## 现象与处理

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `DRIVER_IRQL_NOT_LESS_OR_EQUAL (0xD1)`，栈里有 `RkgDxgkCollectDbgInfo` 与 `GpuLogRead` | 自旋锁下写了系统的分页 `pBuffer` | 看蓝屏栈与 `CollectDbgInfo` 的日志行 | 见[复位诊断信息的排障](../reset-diagnostics/troubleshooting.md) |
| 蓝屏码 `0x116` | 系统的恢复流程没有走完：驱动侧判死后约 2.2 s 才见系统发起恢复，若驱动两个复位 DDI 的进入行（写穿日志）都不在，说明流程停在系统侧（开发板现场：owner tag 是 `DxgkDdiCollectDbgInfo` 的登记指针，`ResetFromTimeout` 未被调） | 看 `0x116` Arg2 属于驱动哪个 DDI（`ln <Arg2>`）；看落盘日志里 `tdr: ResetFromTimeout: engine …` 与 `ddi: CollectDbgInfo reason …` 有没有出现；看蓝屏与最后一条判死日志的间隔是不是约 2.2 s | 驱动侧失败（有 `ResetFromTimeout` 进入行、2 s 后才蓝屏）→ 查 ② 的 `TERMINATE` 与 ④ 的软复位是否越过了 `TdrDdiDelay`；驱动 DDI 根本没被调 → 取完整转储分析 dxgkrnl 的恢复上下文，先修让引擎不判死的根因 |
| 蓝屏码 `0x117` | 1 分钟内第 6 次 TDR | 数日志里的 `ResetFromTimeout` 条数，看 `TdrLimitCount` | 先修根因；`TdrLimitCount` 只在开发期放大 |
| 用户态所有调用回 `0xC00002B6` | TDR 后旧设备句柄全部失效，这是系统语义 | 看是否刚发生过 TDR | 重开设备；D3D 用户态驱动按设备丢失处理 |
| `E tdr: MCU halt + soft reset failed … pulsing a CRU SRST_GPU hard reset and retrying once` | ④ 的软复位超时，已补一次硬复位 | 看后续有没有 `still failing` 与 `hard reset 1` | 若仍失败，引擎进入 LOST：关闭渲染程序，停引擎后再启动 |
| `W tdr: ResetFromTimeout: engine %ld (not READY): nothing to reset` | 进入时引擎已 `OFF` 或 LOST，没做硬件步骤 | 看前一条引擎停止或复位日志 | 没有可复位的状态；按引擎状态处理 |
| `W sched: pre-reset (reason 1): … (no terminate: FW unresponsive)` | 原因是 ping 超时、MCU 页错误，或原因 2 但没有按槽的账（固件回了坏状态之类），固件可能已无响应 | 看原因号与 `FaultReason` | 正常路径；`TERMINATE` 发了也会白等 |
| `W sched: pre-reset (reason 2): … (no terminate on CSG mask 0x..: CSG ack timeout, left to the reset)` | 原因 2：掩码里的槽没应答，只有它们不做终止；其余槽照常终止 | 看掩码是不是只有一位 | 正常路径；没应答的那个组留给复位收。掩码有多位说明多个槽同时不应答，按固件排障走 |
| 挂死用例复现了，但日志是 `0 groups lost` | 应用在 TDR 窗口内拆掉了上下文，组已先被回收 | 看有没有 `DestroyContext` 与 `group killed` 行 | 用带保持时间的用例（`-HoldMs`）再跑 |
| `E reset: firmware reload failed … the engine goes LOST` | ⑥ 的固件重载或接口重映射失败 | 看 `HwState` 与固件重载步骤号 | 引擎 LOST；查固件与 AS0 状态，排障后停引擎再启动 |
| `W tdr: RestartFromTimeout without an active ResetFromTimeout` | 系统在驱动没有活动 TDR 时调了重启 | 看是否有拆除或 `RkgTdrAbandon` 在前 | 只补报 fence；确认没有遗漏 `ResetFromTimeout` |
| `W tdr: engine marked LOST (was halted by ResetFromTimeout, never restarted)` | TDR 只做了 ①～④，系统直接停用适配器 | 看 `RkgTdrAbandon` 的调用来源 | 预期行为；下次启动引擎是全新状态 |
| `W reset: engine is stopping, reset dropped` / `reset: engine %ld, reset dropped` | 手动慢复位与引擎停止竞争 | 看是否紧跟 `engine: stop` | 停止流程正常收尾，无需处理 |
| `E reset: FAILED after … us: engine LOST` | 手动慢复位的 ④ 或 ⑥ 失败 | 看 `HwState` 与失败步骤 | 引擎 LOST：关闭渲染程序，停引擎后再启动 |
| 硬件调度下注入引擎超时之后，落盘日志停在 `I glb: init core_en_mask …`，Linkr 截图是固件开机画面 | 不是复位停住：`ResetHwEngine` 已做完并返回成功，随后蓝屏 `0x119` 子类型 `0x10`、开发板重启。经过见下一节 | 完整内核转储里的内存日志环；`C:\Windows\Minidump` 的 `.time` 与系统运行时间；落盘日志里有没有新一次开机的行 | 当前版本在复位窗口里压住完成类上报；再出现时按下一节判读 |
| `E hwq: engine reset round <n> step <s> (<步骤名>, waits on <等待对象>): <us> us, limit <ms> ms, <读数>: the bounded wait reached its limit: fail the DDI, …` 或 `… the step failed: fail the DDI, …` | 引擎复位 DDI 的一步超时或失败，DDI 回失败，系统改走整卡复位 | 步骤号对照[设计 › 引擎复位 DDI 里的等待与上限](design.md#引擎复位-ddi-里的等待与上限)；取 `HwGate` 超时时读数里有等门的线程数与调度线程停在哪一步（`scheduler phase`） | 按停住的那一步查持有者；之后应有 `tdr: ResetFromTimeout` 一组行 |
| `W hwq: engine reset round <n> step <s> …: done, but over the limit (the wait cannot be abandoned midway)` | 观察类的一步（`SchedLock`、系统回调、同步例程、单引擎复位核心）做完了但用时超过表里的上限 | 读数与用时 | 不改去向；用时接近 `TdrDdiDelay` 5 s 时查持有者 |
| 源下有不出图的目标时连续超时复位（`W disp.mpo: source <S> layer <L> present id <id> was handed over … ms ago and is not reported yet` 后紧跟 `E tdr: ResetFromTimeout: engine 1, … fence submitted N completed N`，连续达到 `TdrLimitCount` 后蓝屏 `0x116`） | GPU 栅栏已全部完成，超时来自显示翻页队列：该源的目标位图含处于 VP 待机或无像素时钟的目标，若就绪掩码误将该口视为正在扫描，锁存确认会一直等待不会到来的帧起点中断，或整卡无扫描端口时缺少完成通知 | 核对内核日志中 `disp.flip: source <S> flip confirm: targets … ready … off … confirm …`、`disp.irq: source <S> vsync provider:` 与 `disp.irq: target <T> flip completion reported via …` 各行，确认不出帧口的就绪位已清 0 且代报或合成 DPC 已发出 | 统一由 `RkgDispReadyMask`（含 `Port0VpStandby` 与 `Port0LeftOff`）判定实际扫描端口：复制下仅等待在出帧的口确认并代报不出帧目标，无扫描端口时由 `RkgDispQueueNoScanVsync` 锁存并排队合成 DPC 上报完成 |
| 整卡复位之后重启 GPU 设备，`E fw: Failed to boot MCU (status=enabled) within 1000 ms`，现场无页错误、无总线错误 | 整卡复位返回时 VOP2 仍在扫描光圈段的缓冲，系统随即撤下映射，显示 IOMMU 组 0 停在越界读的页错误态；停机交回时组 0 被强制复位之后，固件启动超时 | 按下一节的顺序查 | 整机重启开发板 |

## 整卡复位之后重启 GPU 设备失败的排查顺序

整卡复位本身成功（`tdr:` 五行齐全）、之后重启 GPU 设备时固件启动超时，按下面的顺序查：

1. 确认失败的类型：重启那一次的日志有 `E fw: Failed to boot MCU (status=enabled) within 1000 ms`，其后 `fault state … no page fault and no bus fault`。其他类型的失败按[MCU 启动的排障](../../firmware/mcu-boot/troubleshooting.md)的对应行查。
2. 查复位那一轮的关窗行 `disp.tdr: scanout stop (tdr reset): …`。桌面窗口应为 `closed`，末尾应为 `latched`。没有这一行、或写 `NOT latched`、或有 `W disp.tdr: … cfg_done did not self clear …` 时，关窗没有在返回之前生效。
3. 查 `ResetFromTimeout -> 0x00000000` 之后的几毫秒：`pg unmap_aperture #…` 之后是否紧跟 `W vopmmu: grp0 fault: … outside every mapped interval`，以及是否有 `pg unmap_aperture #… overlaps active scanout`。
4. 查停止设备时的交回行：`W vopmmu: grp0 active fault (status 0x0000020b) cleared by force reset during handback after stall timed out` 或 `E vopmmu: handback: paging off failed at grp0 …`。
5. 第 2～4 步有命中时，失败属于显示 IOMMU 组 0 的前提：整机重启开发板，按[光圈段的排障](../../memory/scanout-segment/troubleshooting.md)中以"整卡复位（`ResetFromTimeout -> 0x00000000`）之后数毫秒内"开头的一行查关窗路径。前提、已排除的方向与依据见[MCU 启动的排障 › 固件启动超时且无故障位的前提](../../firmware/mcu-boot/troubleshooting.md#固件启动超时且无故障位的前提)。
6. 第 2～4 步都没有命中时，固件启动超时的原因不在这一前提内：保留失败那次的 `fw: fault state`、`dump (mcu boot)`、`vopmmu:` 各行，以及失败之前 60 s 的显示日志，供分析。

> 注意：重启 GPU 设备与软复位都不能清除这种状态。确认属于这一前提之后，不再重启 GPU 设备，直接整机重启。

## 硬件调度下注入引擎超时之后的经过

开发板实测（`HwSch` = 2，`gpudiag engine fault 1`，引擎判死原因 1）。落盘日志在固件重载之后不再有行，内核日志环与转储说明的经过如下：

1. 500.142946 s 驱动报 `GPU_ENGINE_TIMEOUT`（节点 0、引擎 0）。
2. 之后约 36.5 s 里驱动没有收到与复位有关的 DDI，日志只有显示与诊断工具的行。536.649157 s 系统调 `CollectDbgInfo`（原因 `0x141`），536.815102 s 进入 `ResetHwEngine`。
3. `ResetHwEngine` 在本 DDI 内自行复位：停 MCU、软复位、重载固件、MCU 启动 115 µs、全局初始化的 `CFG` 应答约 4.9 ms，`sched: post-reset (ok)`，21772 µs 做完并返回成功。
4. 返回之后，调度线程执行暂存的系统上下文分页提交，536.837275 s 报出节点 0 的 `MONITORED_FENCE_SIGNALED`（进度值 4294970220）。此时系统已把该节点的复位状态置 2、还没有调 `ResumeHwEngine`，以 `0x119` 子类型 `0x10` 终止系统，开发板重启。小转储的 `.time` 是蓝屏时刻，系统运行时间 536.835 s，与日志环末行吻合。规则与当前的处理见[硬件队列提交 › 引擎复位窗口里的上报](../../hw-scheduling/hwq-submit/design.md#引擎复位窗口里的上报)：窗口里的完成类上报压到 `ResumeHwEngine` 进入时补报。

现象与原因的对应：

- 落盘日志停在 `I glb: init …`：这一行之后的 `GpuLogPersist` 是复位路径里最后一次同步落盘。之后约 5 ms 的行（`CFG` 应答到蓝屏前的上报）只在内存日志环里，没有等到落盘线程就蓝屏了。重启之后同一个日志文件接着写新一次开机的行（系统运行时间从约 29 s 重新开始），文件里两次开机的行首尾相接。读法：落盘日志里系统运行时间变小的地方就是一次重启。
- 第一个口是固件开机画面：截图里有固件的版本行、`Setup (ESC/F2)`、`Continue (Enter)` 一行菜单与进度条，是固件本身在运行，即开发板正在重启。复位路径没有调到显示一侧改扫描地址：`ResetHwEngine` 与 `ResumeHwEngine` 不调显示函数；整卡复位的 `ResetFromTimeout` 关掉叠加窗口（`RkgDispMpoPlanesReset`）与扫描光圈段缓冲的窗口（`RkgDispTdrScanStop`），不改任何窗口的扫描地址；`RestartFromTimeout` 再关一次叠加窗口并清硬件翻转队列。第一个口改为扫描固件帧缓冲只在显示一侧自己的路径上发生：停设备交还、拓扑里撤下第一个口、显示恢复与蓝屏画面。
- 36.5 s 的间隔在系统一侧：驱动在这段时间没有做复位的准备，也没有等待。WDK 没有写系统收到 `GPU_ENGINE_TIMEOUT` 之后多久调 `ResetHwEngine`：说明页只写这个中断"Raised when the GPU engine has timed out" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_interrupt_type.md:119-121]，`ResetHwEngine` 说明页只写"when a GPU engine reset is required" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resethwengine.md:47]；`TdrDelay`（缺省 2 s）是抢占请求的等待上限，`TdrDdiDelay`（缺省 5 s）是 DDI 的执行上限 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-registry-keys.md:53-72]，都不是这段间隔。系统在这段时间做什么，查不到。紧接 `ResetHwEngine` 之前的 `CollectDbgInfo` 原因 `0x141` 是 `VIDEO_ENGINE_TIMEOUT_DETECTED` 的实时转储收集 `[推断]`。
- 系统事件与重启：同一段证据的 `events.txt`（开发板时间 04:21:03 取，过去 90 分钟内的 `41`、`1001`、`6008` 等）共列出七条：03:14:35 的 `41` 与 03:14:42 的 `6008`、03:15:12 的 `41` 与 03:15:20 的 `6008`，记录的是本段测试之前两次开机的非正常结束；04:07:43 的 `41`、04:07:50 的 `6008` 与 04:08:17 的 `1001`。后三条属于打开硬件调度后的第一次开机：那一次开机蓝屏 `0x119`（`1001` 的参数是 `0x00000119 (0x10, …)`），系统自动重启，注入是在第二次开机里做的（第二次开机的内核从 04:07:04 起算：蓝屏时刻 04:16:00.824 减去运行时间 536.835 s）。注入之后的那一次蓝屏（04:16:00）没有对应的 `41`、`6008`、`1001`，原因查不到；它的重启由三份证据确定：转储的蓝屏时刻与运行时间、落盘日志末尾新一次开机的行、截图里正在运行的固件。

## 常用证据位置

| 内容 | 位置 |
|---|---|
| 驱动的环形日志与落盘文件 | 见[内核日志](../../diagnostics/kernel-log/README.md) |
| 复位相关的计数器 | Escape `0xE01` 的 `ddi[]`、`0xC80` 的 `reset_count` 与 `last_reset_reason` |
| TDR 序列样例 | 带 `-Hang` 的开发板日志窗口，按 `tdr:` 前缀检索 |

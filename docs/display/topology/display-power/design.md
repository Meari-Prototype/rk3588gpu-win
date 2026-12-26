# 显示控制器电源组件的设计

本文件写组件与合表、活跃引用、适配器回 D0 时推迟的点亮、F 状态的执行、并发规则和设计选择。

## DSP-TOP-PWR-COMP 组件与合表

组件表在启动设备时建一次（`RkgVidNodesSet`，`driver/qai.c`），读完两个开关再建。一次启动设备之内组件数不变，回到 D0 不重建。停止设备把组件序清成"没有这个组件"。

三种情形：

| `DisplayRtpm` | `VideoRtpm` | 表 | 显示组件序 | 报告的组件数 |
|---|---|---|---|---|
| 1 | 1 | 视频建的表（组件 0 是节点 0、只有 F0，其后每个视频节点一个）+ 显示组件 | 视频建出的组件数 | 表里的全部组件 |
| 1 | 0 或 2（缺省，生效模式为驱动自管） | 与视频建表的结果逐字段相同（保留视频按需上电表，不挂显示组件） | 不存在 | 0 |
| 不是 1 | 任意 | 与视频建表的结果逐字段相同 | 不存在 | 与没有显示组件时相同 |

（注：`RkgRtpmCompBuildAll` 若直接收到原始 `VideoMode = 0`（无生效模式转换的单测入参），仍走"组件 0 + 显示组件"分支；但驱动在 `RkgVidNodesSet` 里传入的是 `RkgVidRtpmModeEffective(VideoRtpm)`，因此 `VideoRtpm` 为 0 或缺省 2 时均走驱动自管分支、不挂显示组件。）

开关 `GpuRtpm`（[运行时电源组件](../../../kmd/power/runtime-pm/README.md)）不改显示组件序与显示组件的取值。

- 第二种情形照视频模块报组件 0 的理由：规则没有要求每个节点都有组件，报一个只有 F0 的组件不会让 3D 被下 F1。系统是否容许"有运行时电源而节点 0 没有组件"不确定，因此取与现有做法相同的一侧。
- 能力位 `DRIVERCAPS.SupportRuntimePowerManagement` = 报告的组件数不为 0。`DisplayRtpm` 不是 1 时与起点逐字相同。
- 组件项多一个"种类"字段（引擎 / 显示），引擎项的取值不变。显示项的 `Node` 写 `0xFFFFFFFF`（映射的联合体全 0，不用节点序）。
- 两种查询按种类填：显示组件填 `ComponentType = DXGK_POWER_COMPONENT_OTHER`、映射的联合体全 0；引擎组件照旧。`POWERCOMPONENTINFO` 的入参核对（组件序 0、报告数减 1、报告数、`0xFFFFFFFF`、长度 0 与 3）在合表之后仍按报告的组件数判。
- 开关取值不是 0 或 1 时按 0 处理，合表函数置 `Invalid`，调用方写一行 `W`（对象、取值）。
- 启动行：报告时写 `disp.pwr: display power component reported as component <k> (DisplayRtpm <v>, VideoRtpm <v>, components <n>)`；不报告时写 `… not reported (…)`。

显示组件的取值（纯函数 `RkgDispPwrComp`）：

| 项 | 值 |
|---|---|
| 类型 | `DXGK_POWER_COMPONENT_OTHER`（"idle state is managed entirely by the display miniport driver"） |
| 状态数 | 2 |
| F0 | `TransitionLatency` 0、`ResidencyRequirement` 0、`NominalPower` 200 000 µW |
| F1 | `TransitionLatency` 12 000 000（1.2 s）、`ResidencyRequirement` 10 000 000（1 s）、`NominalPower` 0 |
| 标志 | 只有 `DriverCompletesFStateTransition` |
| 名字 | `Display controller`，名字编号 `0x40` |
| GUID | `29c0d041-9f99-4620-bc91-343982996410` |
| `Providers` | 0 |

- F1 的两个时间取"一次完整唤醒的上限（第一个口换模式六步加第二个口点亮）的 2 倍"与"1 s"。限制：关闭与唤醒的时长没有开发板实测，两个时间按此取 1.2 s 与 1 s。
- 名字编号单列 `0x40`：视频节点的名字编号从 1 起，0 只属于节点 0；显示组件不在节点的名字序列里。
- GUID 是 `[guid]::NewGuid()` 生成的一次性值（版本 4）：生成一次后按内存字节序写进 `RkgRtpmGuidDisplay`（`driver/video_rtpm_calc.h`）。视频组件的 GUID 按 uuid5 规则生成，与此不同。

## DSP-TOP-PWR-REF 活跃引用

驱动自己记一个引用位 `PwrHeld`（0 或 1）。它的修改与 `DxgkCbSetPowerComponentActive` / `DxgkCbSetPowerComponentIdle` 的调用都在 `PwrLock` 里，因此取、放按同一把锁的次序配对。

- `PwrLock` 是 KMUTEX（PASSIVE），叶锁：持它时不拿 `Disp->Lock`，也不等事件。"全部输出都关"的取样在拿它之前借一次 `Disp->Lock` 完成。
- `STARTED`（PASSIVE）：先取一次引用，随后若"全部输出都关"就在同一把锁里立刻放掉。组件登记时的初始引用数没有文档，先取后放的配对在两种初始状态下都成立。
- `STARTED`（高于 PASSIVE）：`Active` 只允许在 PASSIVE 调，这里拿不了 `PwrLock` 也调不了回调，只记状态并写一行 `W`，引用留给下一次点亮路径取。
- `STOPPED`（PASSIVE）：仍持有引用时在 `PwrLock` 里当场配对，再记"已停"。此后的 `Ensure` 与 `Release` 直接返回，不再调任何运行时电源回调。
- `STOPPED`（高于 PASSIVE）：拿不了 KMUTEX，只记"已停"并写一行 `W`（对象、IRQL、`PwrHeld`、组件序），不配对、不调回调。已经进入锁的那一次取引用可能落在它之后，这一支此后不再有配对机会，`W` 行记下当时的 `PwrHeld`。
- 每条会写 VOP2 寄存器的点亮路径在第一笔之前调 `RkgDispPwrEnsure(Dev, Why)`：没有报告组件、没有收到 `STARTED`、已 `STOPPED` 或已经持有引用时直接返回；否则在锁里取引用，放锁之后等"在 F0"事件，最长 2 s。超时写一行 `E`（等了多久、当前 F 状态、`Why`）后继续：后面的窗口绑定核对会因电源域关着拒绝，不会悄悄写进关着的域。
- 取不取引用由纯函数 `RkgDispCalcPwrEnsureDecide` 判，次序：没有报告组件（开关为 0）→ 任何上下文都直接返回；调用方是回 D0 推迟点亮的工作项且适配器已离开 D0 → 放弃（不调回调、不点亮）；没有 `STARTED` 或已 `STOPPED` → 直接返回；已持有 → 直接点亮；调用方在适配器的电源 IRP 或 F 状态 DDI 里 → 推迟；其余 → 取引用并等 F0。上下文由调用方显式给出（`RkgDispPwrEnsureCtx` 的 `Ctx`）：这几处都在 PASSIVE，按 IRQL 区分不出。`RkgDispPwrEnsure` 是普通线程的写法。
- 等 2 s 的理由：一次完整唤醒在开发板上的上限约 1.2 s，留一次余量。调用点都在 `Disp->Lock` 之外，因为等事件要睡。
- 放引用 `RkgDispPwrRelease(Dev, Why)`：没有报告组件时返回；取"全部输出都关"的输入，不成立时返回；成立且持有引用时在 `PwrLock` 里配对并写一行 `idle`。
- "全部输出都关"（纯函数 `RkgDispPwrAllOff`）：第一个口与第二个口都是"关停"或"没接显示器且没有点亮"，目标 2 没有点亮，没有复位在进行。
- 调用点：

| 调用点 | 取 / 放 | 文件 |
|---|---|---|
| 显示器电源请求的"开" | 取（`"port power on"`） | `driver/dispout_child.c` |
| 关停完成之后 | 放（`"port power off"`） | `driver/dispout_child.c` |
| `CommitVidPn` 会点亮或换模式时 | 取（`"commit vidpn"`），提交收尾放 | `driver/dispout_vidpn.c` |
| 热插拔接上后重建链路 | 取（`"hpd link rebuild"`） | `driver/dispout_hpd.c` |
| 拔线处置完成 | 放（`"hpd unplug"`） | `driver/dispout_hpd.c` |
| 恢复接管与复位 | 取（`"display reset"` 等） | `driver/dispout_resume.c` |
| 适配器回 D0（电源 IRP） | 不取；没有持有时推迟到工作项，工作项取（`"power D0"`），恢复之后放 | `driver/dispout_resume.c`、`driver/dispout_pwr.c` |
| 目标 2 进 D3 | 放（`"dp target off"`） | `driver/dispout_dptgt.c` |
| 超时恢复清多平面之后 | 放（`"tdr reset"`） | `driver/dispout_core.c` 的 `RkgDispTdrReset` |

- 翻页、光标、颜色表与 HDR 信息帧不取引用：两个口都关着时它们已经按关闭期间的事件表只记录、不写寄存器。主机单测逐类核对过（`DSP-TOP-PWR refs`）。
- 停设备与超时恢复：设备的停止路径在收到过 `STOPPED` 时不重复配对；没有收到 `STOPPED` 而仍持有引用时配对一次。超时恢复之后系统的 F 状态由系统重建，不复用这里的引用 [推断]。
- 不在 ISR、DPC、设备中断级 DDI 里调任何一个引用入口：`PwrLock` 是 PASSIVE 互斥量。

## DSP-TOP-PWR-D0 适配器回 D0 时推迟的点亮

适配器回 D0 的电源 IRP 里不调 `DxgkCbSetPowerComponentActive`。组件级电源管理只在设备处于 D0 时进行，回 D0 的 IRP 返回之前设备还不在 D0；dxgkrnl 的这个回调以阻塞方式激活组件，组件要等设备在 D0，D0 要等本 IRP 返回，两边互相等待到电源看门狗超时（蓝屏 0x9F，参数 1 为 3）。规则原文见 `platform.md` 的"组件激活与设备 D 状态"。

做法（`RkgDispAdapterPowerUp` → `RkgDispResumeRun`，`driver/dispout_resume.c`）：

0. 入口先清 `PwrAdapterDown`（`RkgDispPwrAdapterUp`）：本 IRP 排出的工作项按这个标志判能不能取引用。
1. 电源 IRP 里 `PwrLock` 只试取、不等。试取到时取样：报告了显示组件、已 `STARTED`、未 `STOPPED`、没有持有引用时，取引用判为"推迟"，一条回调都不调，写一行 `I`（`active (power D0): not called in the adapter power irp …`，带 `PwrPdOff` 与组件序）。试取不到时不取样，同样按"推迟"处置，写一行 `I`（`PwrLock is held by another thread …`）：持锁的一方可能是上一次推迟的恢复，它在 `Active` 里等本次 D0，等它就互相等待。
2. 在 `Disp->Lock` 里按 WDK 记下"全部源不可见"（`RkgDispSourcesHideRecord`），并丢弃软件寄存器缓存（`RkgDispVop2CacheDrop`）：两步都只改软件状态，光标窗口的重写在 Cluster 域关着（`PwrPdOff` 为 1）时按窗口块关着跳过。缓存在 IRP 里丢：IRP 里系统不发翻页，丢弃之后任何一个写入方（子设备 D0、提交、工作项）的读改写都从硬件重新取值。
3. 取接管回执（`DxgkCbAcquirePostDisplayOwnership`）并写一行 `I`（`acquire (in the power irp, the light-up is deferred) …`）：它在 IRP 里取，工作项不取：文档只写了它可在 D0 的 `DxgkDdiSetPowerState` 里调，回执也只记日志。之后不写任何显示寄存器，IRP 返回。
4. `RkgDispPwrUpQueue` 分配一份工作项并排进系统的延迟工作队列。工作项以本驱动的驱动对象作 `IoObject`（`RkgDispDriverObject()`，`ExAllocatePool2` 加 `IoInitializeWorkItem`，排队用 `IoQueueWorkItemEx`）：工作项在排队或正在执行时系统为这个对象保持一份引用，例程返回之前本驱动映像不会被卸载。ACPI 的物理设备对象不行，它不是本驱动的对象。已经有一份排着时只记"再走一遍"，例程收尾时再走一次。
5. 例程（`RkgDispAdapterPowerUpLate`）在 IRP 之外按上下文 `RKG_DISP_PWR_CTX_UP_WORK` 取样：`PwrAdapterDown` 为 1（适配器已离开 D0）时判"放弃"，不调 `Active`、不写寄存器，写一行 `I` 后收尾，下一次回 D0 重新排；否则在调 `Active` 之前置 `PwrUpInActive`、返回之后清掉（两步与读 `PwrAdapterDown` 都在 `PwrWorkLock` 里），返回时适配器已离开 D0 就改判"放弃"（引用留着，写一行 `I`：`active (power D0) returned after the adapter left D0 …`），下一次回 D0 的 IRP 判"已持有"、在 IRP 里直接点亮；适配器仍在 D0 时等"在 F0"（沿用 2 s 上限），走与 IRP 内相同的恢复（读回判定、两个口的重新接管、窗口重放、中断与热插拔的重设），只是不再重记隐藏、不再丢缓存、不再取回执。
6. 恢复之后调 `RkgDispSourcesHideApply`：在 `VisLock` 里逐源重读记录，只关仍隐藏着的源的平面；系统已对某个源调过 `SetVidPnSourceVisibility(TRUE)` 时不关，写一行 `I`，平面归可见性 DDI 管。这一步不能省：判定为"未变"（读回与进 D3 之前相同）那一支不重放窗口，进 D3 之前打开的平面还开着。
7. 最后调 `RkgDispPwrRelease(Dev, "power D0")`：显示器仍关着（全部输出都关）时放掉引用，组件可以再进 F1，适配器可以再空闲；有口点亮着时引用留着，由之后的关停或提交收尾放。

- 整段推迟，不把"只写 VP 块与 HDMI 控制器的步骤"留在 IRP 里：窗口块的写入散在恢复的各支里（桌面窗口重写、叠加池、光标、隐藏的关平面），按支拆开会让同一份判定分在两个线程、两次取锁里做。推迟之后 IRP 只改记录，没有写寄存器的步骤。
- 已持有引用（组件在 F0）、没有报告组件或开关为 0 时，IRP 里照旧同步走完恢复，行为与没有本节时相同；`PwrLock` 试取不到时除外，按推迟处理（第 1 步）。
- 排不成（停设备进行中写 `W`，驱动对象没有登记写 `W`，工作项分配失败写 `E`）时本次 D0 不重新接管；之后的显示器电源请求与提交按各自的路径点亮。
- 停设备（`RkgDispPwrStopDevice`）先在 `PwrWorkLock` 里置"停止中"并清"再走一遍"，再每 1 ms 在同一把锁里读 `PwrUpQueued`，读到 0 才继续拆除；4 s 仍没退出时写一行 `W` 后接着等，不在例程仍可能使用显示上下文时拆除。例程把清 `PwrUpQueued` 放在锁内最后一步，放锁之后只释放自己的工作项。
- 适配器进 D3（`device.c` 的 D3 分支，睡眠与关机两支）在下电之前调 `RkgDispPwrAdapterDown`：在 `PwrWorkLock` 里置 `PwrAdapterDown` 并清"再走一遍"，此后取样的例程判"放弃"、不再进 `Active`。再每 1 ms 在同一把锁里读 `PwrUpQueued` 与 `PwrUpInActive`，等已经越过取样的那一次退出，计时按 `KeQueryInterruptTime`：
  - `PwrUpInActive` 为 1 的时间累计到 4 s 时写一行 `W`（`… has been in DxgkCbSetPowerComponentActive for <ms> ms …`）后继续 D3：例程在本次置位之前调了 `Active`，激活可能要等下一次 D0，无限等就与 D3 互相等待。例程在 `Active` 里没有写过寄存器；`Active` 返回时它再读 `PwrAdapterDown`，为 1 就判"放弃"：放行之后它不会在 D3 里写寄存器。下一次 D0 的 IRP 试取 `PwrLock` 不到时按推迟处置并合并成"再走一遍"，`Active` 在设备回 D0 之后返回，例程在 D0 里走完。
  - `PwrUpInActive` 为 0 时不放行，等到 `PwrUpQueued` 为 0：例程可能在等 F0、等 `Disp->Lock`、收重写回线程或写显示寄存器，写到一半下电可能挂住总线。不设上限，理由：置位之后例程不再进 `Active`，余下的每段等待都有上限（等 F0 2 s，收重写回线程 5 s；`DxgkDdiSetPowerState` 期间系统不发其他 DDI，`Disp->Lock` 只会被热插拔线程一类的其他线程短暂持有；放引用的 `DxgkCbSetPowerComponentIdle` 可在 DISPATCH_LEVEL 调，不阻塞 [推断，依据其说明页的 IRQL 一节]）。等满 4 s 时写一行 `W`（`… still running outside DxgkCbSetPowerComponentActive after <ms> ms …`，只写一次），例程退出时再写一行 `I` 带总耗时；例程若真的挂住，日志停在这一行 `W` 上，最终由系统的电源看门狗报 0x9F，而不是在写寄存器时下电。
  - D3 一侧不取 `PwrLock`：持锁的一方可能就停在 `Active` 里。
- 子设备（显示器）的 `DxgkDdiSetPowerState` 不按电源 IRP 处理：那是显示器 PDO 的请求，适配器已在 D0，`"port power on"` 照旧取引用 [推断]。推断的依据：父设备回 D0 先于子设备；开发板判据核对 `active (…) waited`。

## DSP-TOP-PWR-FST F 状态

系统请求显示组件进 F 状态时，`driver/rtpm_hub.c` 的 `RkgDxgkSetPowerComponentFState` 过完入参核对（组件序、状态号）后经登记表（`GPU_DEVICE.RtpmHub.Sinks`）交给 `RkgDispPwrFState`。组件只有 F0 与 F1；别的值写一行 `W` 并直接完成。

排队与合并：

- 请求只记下目标状态并把一笔请求计数加一（`PwrPending`），在 `PwrWorkLock`（叶级自旋锁，任意 IRQL）里决定"排工作项"还是"再排"（`PwrQueued`、`PwrRequeue`）。工作项同一时刻至多一个。
- 每笔请求恰好一次完成回调。排队期间合并进来的请求由工作项收尾各补一次；停设备打断时也补一次，都不写寄存器。
- 工作项预分配（`ExAllocatePool2` 加 `IoInitializeWorkItem`，`IoObject` 是本驱动的驱动对象；启动与 `STARTED` 两条 PASSIVE 路径各分配一次）；驱动对象没有登记、分配失败，或请求到达时还没有分配且不在 PASSIVE，就同步完成并写原因，不写寄存器。
- 停设备：在 `PwrWorkLock` 里置"停止中"并清"再排"，此后请求侧排不进新项（看到"停止中"就当场完成）；每 1 ms 读一次"已排队"，200 ms 内等到 0 才在锁内取走指针、锁外释放。等不到时不释放一个可能仍在队列里或仍在执行的对象，写一行 `W`。显示上下文随停设备释放，没有下一次启动可以复用这一份：拆除上下文时（`RkgDispDestroy`，清 `Dev->Disp`、排空中断与 DPC 之后）在同一把锁里再读一次"已排队"（`RkgDispPwrWorkRelease`），已是 0 就释放工作项；仍不是 0 时例程可能还在用它入口取到的上下文，整个上下文不解映射、不释放，写一行 `E`，与重写回线程没有退出时同一个处置。

窗口电源域的关与开：

- Cluster 域与 `PD_ESMART` 的关电位写 1 之后，要随 regdone（`CFG_DONE`）在下一个帧起点才生效，生效靠的是该域窗口所挂的视频端口的帧起点；那个视频端口不出帧时永远不生效。开电写 0 立即生效。读回的 `SYS_PD_CTRL` 是生效值，一笔未生效的关电请求读不出来。CLUSTER1～3 的父域是 CLUSTER0。规则与出处见 [platform.md](platform.md) 的"窗口电源域"。
- 关：只在报告了显示组件（`DisplayRtpm` 为 1）时做；开关为 0 时一笔不写、一行不写，与没有本功能时相同。只在关停最后一个仍在出帧的口时做，时机是显示器电源关停的"停 VP"一步里、写待机之前（窗口已在上一步关掉），入口 `RkgDispPwrPdOffBeforeStandby`。判定与次序由 `RkgDispCalcPwrPdOffPlan` 给出。整次的判定：
  1. 没有报告显示组件：不动。
  2. 本口已不出帧（读回在待机，或第一个口没有像素时钟）：没有帧起点，都不写。
  3. 另一个报告了的视频端口（另一个口、目标 2 的 VP0）读回不在待机：域关着时窗口块路径一律跳过，另一个口还要用，都不写，等它关停时再判。
- 逐域的判定（先 Cluster1～3，再父域 Cluster0；窗口归属取 `OVL_PORT_SEL` 最后写入的值，经 `RkgDispVop2OvlRead`）：
  1. 状态位已是 1：已关。
  2. 窗口挂在另一个视频端口上：本口的帧起点不会让它生效，不写。
  3. 窗口的 `WIN_EN` 读回为 1（只读状态位为 0 的域里的窗口）：不写。
  4. 父域 Cluster0 另要求三个子域都已关或在同一笔里关，否则不写。
  5. 否则这一域写。
- 有域要写时：`SYS_PD_CTRL` = 读回值 | 要关的位，`ESMART` 位清 0，其余位不变；这一笔与本口 `CFG_DONE` 经中断同步同一段发出（与翻页串行），再轮询这些位的状态为 1，最多 50 ms；然后调用方仍然写待机。
  - 整次的第 2、3 项各写一行 `I`；逐域留着的写一行 `I`（域名、原因、归属的视频端口、`OVL_PORT_SEL`），同一域同一原因只写第一次。
  - 写之前置 `PwrPdOff` = 1，并把要关的位记进 `PwrPdReq`：此后到开电全部到位之前，窗口块的读写路径都跳过。
  - 关电位与 `CFG_DONE` 没能发出（`RkgDispVop2Settle` 回 FALSE）：写一行 `W`，不轮询，`PwrPdOff`、`PwrPdReq` 还原为进门时的值。
  - 轮询超时：写一行 `W`（读回值、写入值、`OVL_PORT_SEL`；同一原因只写第一次，之后只计数），关电请求留着，待机仍然写；下一次开电先等它落定。
- 本板缺省归属下的结果：开发板实测 `OVL_PORT_SEL` = `0xa5a47738`，Cluster0 挂 VP0（目标 2）、Cluster1 挂 VP1（第二个口）、Cluster2 与 Cluster3 挂 VP2（第一个口）。第一个口最后关停时只关 Cluster2、3；第二个口最后关停时只关 Cluster1；Cluster0 挂在不出帧的 VP0 上，关不上，一直开着。
- 开：先等 `PwrPdReq` 里的域关电落定（状态位为 1，最多 50 ms；超时写一行 `W`，同一原因只写第一次，仍继续）；再按 `CLUSTER0`、`CLUSTER1`、`CLUSTER2`、`CLUSTER3`、`ESMART` 的次序逐位写 0（`RkgDispCalcPwrPdOnWrites`），不看读回、每一笔都写；每位轮询状态位为 0，最多 50 ms；最后等 5 µs（`PD_ESMART` 上电的延迟，瑞芯微内核注释"maybe have 4 us delay"）。全部到位清 `PwrPdOff`；某一位超时写一行 `E`（同一位只写第一次，之后只计数），`PwrPdOff` 置 1，继续下一位。开电不要 `CFG_DONE`。
  - 开的时机：点亮之前（`RkgDispPwrEnsure` 取引用之后；显示器电源开启步骤的开头 `RkgDispPwrPortOnLocked`），只在 `PwrPdOff` 为 1 时做；系统下发 F0 时一律做；停设备时（`PwrPdOff` 为 1 时）与 AXI 复位之后（`RkgDispPwrDomainsOn`）。开关为 0 时 `PwrPdOff` 恒为 0，这几处都不写（复位之后的开电与改动前相同）。
  - F0 的开电不依赖 F1 做过什么：F1 不写寄存器，域是否关着只由关停时的那一笔决定，开电五笔每次都写全。
- `PD_ESMART` 保持打开：关的那一笔清 `ESMART` 位，开电也写 0。
- 窗口寄存器不在开电里重写：之后的点亮路径会重绑桌面窗口、重写光标（`RkgDispPortPowerOn` 与 `RkgDispAdapterPowerUpBody` 都这样做）。
- 窗口块在 `PwrPdOff` 为 1 时不读也不写。开发板手册记录过读 VOP2 的 Cluster1～3 块会使整机停止响应。检查点是 `RkgDispPwrWindowBlocked`：光标（`dispout_cursor.c`）、颜色表（`dispout_color.c`）、显示状态诊断读法（`dispout_diag.c`）、多平面与翻页的窗口读回（`dispout_mpo.c`、`dispout_flip.c` 两处）；为 1 时调用方按"口关着"处置并保留记录。ISR 不读窗口块。VP 块、SYS_CTRL 块与中断寄存器不在窗口电源域里，不受影响。显示引擎复位在 `PwrPdOff` 为 1 时同样不动硬件。
- 停设备的写回与交回逐窗口判：停设备先开电，开电轮询超时之后 `PwrPdOff` 仍为 1，这时只有没开起来的域关着。第一个口的快照写回（Cluster2、Cluster3 各 10 项）、桌面换回 ESMART2（读 Cluster2 的扫描地址、关 Cluster2 的两个使能位、读回）与交回 vop_mmu 之前读 8 个窗口的使能位与扫描地址，访问每个 Cluster 块之前调 `RkgDispPwrClusterDown`：读一次 `SYS_STATUS0`，按 `RkgDispCalcMpoClusterPower` 判这个窗口的域与父域 Cluster0，关着时这一块不读不写、按"窗口已关"处置（写回计入跳过，换回只开 ESMART2、地址取固件帧缓冲，交回核对按使能位 0）；开着的域仍然访问。`PwrPdOff` 为 0 时不读 `SYS_STATUS0`，寄存器访问序列与没有这道门时相同。快照项落在哪个 Cluster 块由 `RkgDispCalcClusterWinOfOff` 按窗口表的块基址与块长 `0x200` 判。

F1（`RkgDispPwrSwitch`，只核对、只记录）：

1. 读回 `SYS_PD_CTRL` 与 `SYS_STATUS0`，按四个 Cluster 状态位判（`RkgDispCalcPwrF1Verdict`）：全为 1 是"已关"，全为 0 是"开着"，其余是"部分已关"。
2. 清"在 F0"事件，记"在 F1"，计数加一。已关时写一行 `I`；没关时写一行 `I`（判定与两个读回值，同一判定只写第一次）。一笔寄存器都不写：此时全部端口已在待机，没有帧起点，关电写了也不生效。
3. 切换完成，调完成回调。

F0：

1. 做一遍上面的"开"（五笔，不看读回）。
2. 记"在 F0"，置"在 F0"事件，调完成回调。轮询超时只计数并写 `E` 行，切换仍完成。

PoFx 的 F1 在本驱动的语义：组件空闲的标记，不对应额外的断电动作。窗口电源域在关停最后一个出帧的口时已经关掉（窗口挂在该口视频端口上的 Cluster 域；本板缺省归属下 Cluster0 不关），F1 只确认并记录；`PD_ESMART`、`PD_VOP`、`PD_VO0`、`PD_VO1` 都不断电。

- 设备停止时 `PwrPdOff` 为 1：停止路径随后要写回窗口块，先打开五个域（`RkgDispPwrDomainsOn`）；某一位超时则 `PwrPdOff` 置 1，按它跳过的路径继续跳过。组件停在 F1 时把记录改回 F0、置事件，不写寄存器、不调完成回调（系统已不再等）。
- 某一位轮询超时时切换仍完成。不完成会让系统等一个永远不来的回调（`DriverCompletesFStateTransition` 置位时的死锁提示）。
- 切换只在工作项里做，不在 DDI 的线程里写寄存器：DDI 不高于 DISPATCH，开电有轮询与 5 µs 的延时。工作项持 `Disp->Lock` 执行，不取 `PwrLock`：`Active` 只允许在 PASSIVE 调，持 `PwrLock` 的线程可能在回调里同步等到一次 F 状态请求，工作项再取它就会互相等待。

## 并发、IRQL 与加锁

| 单元 | IRQL | 锁 |
|---|---|---|
| 两种查询与启动建表 | 不高于 DISPATCH；建表在启动设备（PASSIVE） | 建表期间没有读者；写完之后只读 |
| `RkgDispPwrEnsure` / `Release` / `Control` | PASSIVE 上的取与放在 `PwrLock`；`Ensure` 的等待在锁外 | `PwrLock`（不套 `Disp->Lock`；`Ensure` 持它时再取叶级自旋锁 `PwrWorkLock`）；取样借一次 `Disp->Lock` |
| `RkgDispPwrFState` | 不高于 DISPATCH | `PwrWorkLock`（叶级自旋锁）；不取 `PwrLock`，不取 `Disp->Lock` |
| 工作项 | PASSIVE | `Disp->Lock`；完成回调在锁外；收尾在 `PwrWorkLock` |
| `RkgDispPwrStopDevice` | PASSIVE | `PwrWorkLock`、`PwrLock`，顺序执行 |
| 回 D0 推迟点亮的排队与例程 | PASSIVE | 排队与收尾在 `PwrWorkLock`；例程走恢复时按恢复的锁序（`PwrLock`、`Disp->Lock`），关平面在 `VisLock` |
| 适配器 D3 的 `RkgDispPwrAdapterDown` | PASSIVE | `PwrWorkLock`；不取 `PwrLock` |
| 窗口块跳过判定 | 任意 IRQL | 只读一个原子量 |

- `PwrLock` 与 `Disp->Lock` 的次序：先取样（`Disp->Lock`）再取 `PwrLock`；持 `PwrLock` 时不取 `Disp->Lock`。
- 工作项不取 `PwrLock`，`PwrWorkLock` 也不套 `PwrLock` 与 `Disp->Lock`（持 `PwrLock` 再取 `PwrWorkLock` 是唯一的嵌套方向）。三把锁没有环。
- 完成回调 `DxgkCbCompleteFStateTransition` 在锁外调，不高于 DISPATCH。
- 回 D0 的电源 IRP 对 `PwrLock` 只试取：别的线程持它调阻塞的 `Active` 时，激活可能正等本 IRP 让设备回 D0。适配器进 D3 时不取 `PwrLock`；对推迟的恢复，例程停在 `Active` 里时最多等 4 s，不在 `Active` 里时等到它退出（见 DSP-TOP-PWR-D0 一节的 D3 一条）。
- `VisLock`（KMUTEX）把可见性的"记录 + 关开平面"整段串行：可见性 DDI 从改 `SrcHidden` 到关开平面持它，`RkgDispSourcesHideApply` 从重读 `SrcHidden` 到关完平面持它。锁序：先 `VisLock`，后 `Disp->Lock`；持 `Disp->Lock` 时不拿它。

推迟的恢复在 IRP 之外运行，与系统的 DDI 不再串行。逐项核对过的并发：

| 与工作项并发的一方 | 会不会冲突 | 处置 |
|---|---|---|
| 每帧翻页（`SetVidPnSourceAddress`，DIRQL，不拿 `Disp->Lock`） | 不冲突 | Cluster 域关着（`PwrPdOff` 为 1）时翻页按 `RkgDispPwrWindowBlocked` 跳过窗口块；工作项的窗口写组经 `DxgkCbSynchronizeExecution` 在 DIRQL 里整组写入并提交，与翻页互斥（`driver/dispout_vop2.c` 的"PASSIVE 写组与翻页串行"）。软件寄存器缓存在 IRP 里已丢过，工作项不再丢，不会在翻页读改写的中途清空 |
| 时序提交（`CommitVidPn`） | 不冲突 | 判定与写入都在 `Disp->Lock` 里，与工作项的恢复段先后执行；后执行的一方按读回或软件状态重新判定 |
| 显示器的子设备 D0 | 次序可能与 IRP 内恢复时相反 | 子设备 D0 可能先于工作项取引用并点亮口（缓存已在 IRP 里丢过，读改写取的是硬件值）；工作项随后判"已持有"，恢复按读回分类，口已按原模式出图时只重写桌面窗口 |
| 可见性 DDI | 有冲突 | 由上一条的 `VisLock` 串行 |
| 适配器再进 D3 | 有冲突 | 由 `PwrAdapterDown` 与 DSP-TOP-PWR-D0 一节的 D3 一条处置 |

## 数据结构与归属

| 字段 | 内容 | 归属与访问 |
|---|---|---|
| `Disp->Pwr.Rtpm` | `DisplayRtpm` 的原值 | `RkgDispCreate` 读一次；建表与日志读 |
| `Disp->Pwr.PwrComp` | 合表定下的显示组件序（`RKG_RTPM_INDEX_NONE` = 没有） | 建表写、销毁清 |
| `Disp->Pwr.PwrHeld` | 是否持有一次活跃引用 | 只在 `PwrLock` 里改 |
| `Disp->Pwr.PwrStarted` / `PwrStopped` / `PwrStopping` | `STARTED` / `STOPPED` / 停设备中 | 原子写；`PwrStopping` 在 `PwrWorkLock` 里清 |
| `Disp->Pwr.PwrFState` / `PwrFApplied` | 目标 F 状态 / 已生效的 F 状态 | 原子写；日志与事件用 |
| `Disp->Pwr.PwrPdOff` | 有 Cluster 域已关或正在关开 | 关停的"停 VP"一步、开电与工作项都在 `Disp->Lock` 里改；窗口块路径只读 |
| `Disp->Pwr.PwrPdReq` | 本驱动写过关电位、还没有重新打开的 Cluster 域 | 在 `Disp->Lock` 里改；开电之前按它等关电落定 |
| `Disp->Pwr.PwrPdOffSeen` / `PwrPdDomSeen` / `PwrOnTimeoutSeen` / `PwrF1OnSeen` | 关域整次的原因与三类失败、逐域留着的原因、开电超时的位、F1 时域没关的判定是否已写过一行 | 按位置位（`InterlockedBitTestAndSet`），同一原因只写第一次 |
| `Disp->Pwr.PwrF0Event` | "在 F0"事件（手动重置，初始置位） | 工作项置/清；`Ensure` 等 |
| `Disp->Pwr.PwrQueued` / `PwrRequeue` / `PwrPending` / `PwrWork` | 工作项的排队、再排、待完成请求数与指针 | `PwrWorkLock` |
| `Disp->Pwr.PwrUpWork` / `PwrUpQueued` / `PwrUpAgain` | 回 D0 推迟点亮的工作项、排着或执行中、再走一遍 | `PwrWorkLock` |
| `Disp->Pwr.PwrAdapterDown` | 适配器已进 D3、还没有回 D0 | D3 分支在 `PwrWorkLock` 里置 1，回 D0 的入口清 0；例程持 `PwrLock` 时在 `PwrWorkLock` 里读 |
| `Disp->Pwr.PwrUpInActive` | 推迟的点亮正在 `Active` 里（还没有写寄存器） | 例程持 `PwrLock` 时在 `PwrWorkLock` 里置 1、清 0（置 1 与读 `PwrAdapterDown` 同段）；D3 在 `PwrWorkLock` 里读 |
| `Disp->VisLock` | 可见性记录与关开平面的串行锁 | 可见性 DDI 与 `RkgDispSourcesHideApply` |
| `Disp->Pwr.PwrActiveCount` 等六个计数 | 引用与切换的次数、两类超时 | 原子加；停设备汇总行读 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 一个 `DXGK_POWER_COMPONENT_OTHER` 组件 | `OTHER` 是"空闲完全由显示小端口驱动管"；显示控制器的空闲（两个口都关）只有驱动知道。`MONITOR_REFRESH` 要求显示器自刷新，本板的显示器不是 | 每个视频源一个 `MONITOR_REFRESH` 组件 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ne-d3dkmddi-_dxgk_power_component_type] |
| 缺省关（`DisplayRtpm` 0） | 与视频的 `VideoRtpm` 缺省 0 一致；能力位为真之后系统会查询并调用整组运行时电源 DDI，先用开关验证 | 缺省报告 | 代码：`RkgDispReadRawSwitch`（`driver/dispout_core.c`） |
| 接在视频的组件表之后，`VideoRtpm` 不是 1 时也报组件 0 | 同一套组件表与 DDI 只登记一次；组件 0 只有 F0，不影响 3D | 显示组件单独一套 DDI 与查询 | 代码：`RkgRtpmCompBuildAll`（`driver/video_rtpm_calc.h`） |
| 只关 VOP2 内部的 Cluster 域，`PD_VOP` 不断电 | `PD_VOP` 断电会丢掉 VOP2 全部寄存器与 IOMMU 状态，恢复要整套重新初始化，本驱动没有那条路径；`PD_VO0`、`PD_VO1` 里有 HDMI 控制器、HPD 与 DDC，断电后收不到插拔 | F1 同时关 `PD_VOP` | [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c]（`rk3588_vop_pd_data`）；`docs/external/vop2-hdmi/README.md` |
| `DriverCompletesFStateTransition` 置位，每次请求恰好一次完成回调 | 能力位为真时驱动必须完成；不完成会死锁 | 让系统等驱动完成 | [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkcb_completefstatetransition.md] |
| F 状态切换排工作项 | DDI 不高于 DISPATCH，转场里有轮询与延时；视频模块同一个写法 | 在 DDI 线程里写寄存器 | 代码：`RkgDispPwrFState`（`driver/dispout_pwr.c`） |
| 引用用 `PwrLock`、工作项用 `PwrWorkLock` | 两把叶锁各管一件事：引用要睡（KMUTEX），排队与收尾在任意 IRQL（自旋锁）。工作项取 `PwrLock` 会与持锁等 F 状态请求的线程互相等待 | 一把锁管到底 | 代码：`driver/dispout_state.h` 的字段注释（`RKG_DISP_PWR_ST`）、`driver/dispout_pwr.c` 文件头 |
| 回 D0 的电源 IRP 里不取引用，恢复整段推迟到工作项 | 设备回 D0 之前组件激活不了，阻塞的激活与 D0 互相等待；IRP 只改记录、不写寄存器，判定与写入仍在同一个线程、同一次取锁里 | 在 IRP 里取引用；只把需要 F0 的几步拆出去推迟 | `platform.md` 的"组件激活与设备 D 状态"；无参考实现（本机没有带运行时电源组件的显示小端口样例） |
| 取引用之后等"在 F0"再点亮 | F0 打开 Cluster 域；`PwrPdOff` 为 1 时写窗口会落在关着的域上 | 取了引用就点亮 | 代码：`RkgDispPwrEnsure` |
| 等 2 s 后超时仍继续点亮 | 绑定窗口时的电源域核对自己会拒绝，写不进关着的域；停在点亮路径上会让系统等更久 | 超时不点亮、返回失败 | 代码：`RkgDispPwrEnsure`、`RKG_DISP_PWR_F0_WAIT_MS` |
| `PwrPdOff` 为 1 期间窗口块一律跳过 | 开发板读关着的 Cluster 块会停止响应；此时全部端口已在待机，读回也没有可用信息 | 关电期间正常读窗口 | 开发板手册第 3.1 节的警告（用 `/dev/mem` 读 VOP2 的 Cluster 块会使整机停止响应）；代码：`RkgDispPwrWindowBlocked` |
| 停设备时域关着就先打开，F1 的记录改回 F0 | 停止路径随后写回窗口块，域关着时写不进去；重启后状态不能留在 F1 | 直接停，下一次启动再开 | 代码：`RkgDispPwrStopDevice` |
| 关 Cluster 域挪到最后一个出帧的口写待机之前，要关的位与该口 `CFG_DONE` 同一笔 | 关电位随 regdone 在下一个帧起点生效；域所挂的视频端口不出帧时永远不生效。瑞芯微内核在关窗的同一次提交里放电源域引用，只在域所挂的 VP 仍在出帧时关。开发板上在 F1（全部端口已待机）时关，五个域各轮询 1 ms 超时、`SYS_PD_CTRL` 读回不变 | 在 F1 里关（全部端口已待机，不生效）；F1 时暂时让一个 VP 退出待机出缺省时序、或临时改窗口归属再关（参考只在整个 VOP2 断电前这样做，本驱动不断 `PD_VOP`，且要写第一个口的 VP） | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5516-5580]；[参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c:2303-2316、2388-2446、2592-2597、5638-5779] |
| 逐域按窗口归属判，只关挂在本口视频端口上的域；父域 Cluster0 只在三个子域都已关或同一笔关时才关 | 照参考 `vop2_power_domain_can_off_by_vsync` 与父子引用：域的关电靠所挂 VP 的帧起点；子域在父域开着时可以单独关，父域在子域与自己的窗口都放掉之后才关。后果：本板缺省归属（`OVL_PORT_SEL` `0xa5a47738`）下 Cluster0 挂在不出帧的 VP0 上，关不上，一直开着；第一个口最后关停时只关 Cluster2、3，第二个口最后关停时只关 Cluster1 | 四位一笔都写（Cluster0 每次等不到帧起点，只能超时，开发板两次读数与此相符）；临时把 Cluster0 改挂到出帧的 VP | [参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c:2303-2316、2400-2446]；[参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:5864-5890]；开发板实测 `OVL_PORT_SEL` `0xa5a47738`、`SYS_STATUS0` `0x0000fe02` |
| `DisplayRtpm` 不是 1 时不关域 | 设计"缺省关，先用开关验证"：开关为 0 时行为与没有本功能时相同 | 开关为 0 也在关停时关域 | 代码：`RkgDispPwrPdOffBeforeStandby` 的入口判 `PwrComp` |
| 关电轮询超时时请求留着，下一次开电先等它落定 | 照参考 `vop2_power_domain_on`：开电之前先 `vop2_wait_power_domain_off`（上限 50 ms），再写 0、等上电 | 超时后当场重开 | [参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c:2347-2358、2372-2385] |
| `PD_ESMART` 不动态关，始终打开 | 瑞芯微内核对 rk3588 不动态开关 `PD_ESMART`：挂在 VP1/2/3 时会触发 `POST_BUF_EMPTY`，各 VP 帧起点不同会在错误的时刻关掉；桌面窗口缺省就在 Esmart 上 | 与 Cluster 一起关 | [参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c:2470-2494、5444-5462] |
| F1 只核对、只记录，不写寄存器 | 系统下发 F1 时全部端口已在待机，没有帧起点，写关电位也不会生效 | F1 里写关电位并轮询 | 同上一行的参考；开发板实测 `SYS_PD_CTRL` 读回 0x70 不变 |
| 开电不看读回，五笔逐位写 0，父域 `CLUSTER0` 最先 | 读回是生效值，按读回跳过会漏写；写 0 立即生效，不要 `CFG_DONE`；父域先于子域 | 按读回跳过已开的域 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5516-5580]；[参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c:2372-2385、2400-2413] |
| 轮询上限 50 ms | 关电要等一个帧起点（最低 24 Hz 约 42 ms）；取瑞芯微内核 `readx_poll_timeout_atomic` 的 50 ms | 每位 1 ms | [参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c:2347-2370] |
| 翻页、光标、颜色表、HDR 不取引用 | 两个口都关时它们已经按关闭期间的事件表只记录；不取引用就不会在关着的域上写 | 每一类都取一次引用 | 代码：`RkgDispCalcPowerEvent`；单测 `DSP-TOP-PWR refs` |

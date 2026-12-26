# 硬件翻转队列的设计

本文件写开关与能力声明、提交与入队、帧开始时的执行、翻页日志、完成上报与取消的规则。VOP2 只能深一级排队，队列由驱动维护，系统交来的未来帧由驱动在帧开始（场）中断里按目标时刻回放。

## 数据结构与归属

| 数据 | 内容 | 归属与访问 |
|---|---|---|
| `Disp->Hwfq.Src[源].Item[]` | 队列项摘要：目标时刻、涉及的层位图、复杂与否、各层编号 | 只在中断同步里改 |
| `Disp->Hwfq.Src[源].Snap[]` | 一次调用的快照，与摘要同下标 | 入队时写入，回放时只读 |
| `Disp->Hwfq.Src[源].Exec[]`、`ExecValid[]` | 每层最近一次执行（立即执行或回放）的配置；队列空时简单判定取它 | 只在中断同步里改 |
| `Disp->Hwfq.Layer[源][层].Ring` | 系统给的翻页日志环：缓冲指针、项数、下一条要写的下标 | 只在中断同步里换；条目在 ISR 里直接写 |
| `Disp->Hwfq.Layer[源][层].Target` | 这一层的中断目标编号（`UINT64_MAX` = 此后不要中断，0 = 每个垂直同步都要） | 只在中断同步里改 |
| `Disp->Hwfq.Clk[目标]` | 帧开始的 `KeQueryPerformanceCounter` 计数与相邻两次之差 | 只有 ISR 写 |
| `Disp->Hwfq.Src[源]` 的 `Target[]`、`FirstFs[]` | 每层在途一笔的目标时刻，与按写入时刻计算的下一次帧开始 | 写影子寄存器时写，生效记账取走之后清 0 |
| `Disp->Hwfq.Src[源]` 的 `Late[]`、`OsLate[]` | 每层驱动侧晚与系统交来晚的笔数 | 只在中断同步与 ISR 里改 |
| `Disp->Hwfq.QpcFreq` | `KeQueryPerformanceCounter` 的频率，名义帧长按它折算 | 第一次取到时写，任意处原子读 |
| `Disp->Hwfq.CancelLog[]` | 取消结果行与原因行的 8 格环 | 设备中断级写、DPC 读，序号交接 |
| `Disp->Hwfq.WorkItem` | 保持位的工作项，建上下文时分配 | 只有 DPC 排队，工作项执行时持锁 |

每源的项目池是 24 项（三层各 8 项），摘要 40 字节、快照 696 字节，三源约 53 KB 非分页内存。

## DSP-SCAN-HWFQ-CAP 能力与握手

### 触发条件

- `DriverEntry` 在 `DxgkInitialize` 之前读一次开关 `Parameters\HwFlipQueue`；改动开关要重载驱动。
- `StartDevice` 在硬件调度生效之后向系统查询一次 `DXGK_FEATURE_HWFLIPQUEUE`。
- 系统每次重算 `DRIVERCAPS` 时（`RkgQaiDriverCaps`）做一次声明判定。
- `DriverEntry` 按编译级别与开关决定挂不挂五个 DDI。

### 流程

1. 读开关（`RkgHwfqReadSwitch`）：没有这个值或为 0 时取 0，不写日志；为 1 时取 1，写一行 `I`；其它数值取 0 并写一行 `W` 说明取值。
2. 查询系统（`GpuHwfqHandshake`）：先把 `OsAllows`、`Declared` 清 0，原因置 `switch off`。开关不是 1 时不查询、不写日志。开关为 1 而硬件调度没有生效时写一行 `I`，不查询：系统的要求是基本硬件翻转队列只在打开硬件调度时可用。两者都成立时经现有特性入口查询，结果存 `Dev->Hwfq.OsAllows`。
3. 声明判定（纯函数 `RkgHwfqCalcDeclare`）：按级别、开关、硬件调度、系统放行、多平面叠加能力、显示上下文的次序取第一个不成立的原因；六项都成立且 `RKG_HWFQ_READY` 为 1 时返回 8，否则返回 0。
4. 报告：`Dev->Hwfq.Declared` 存判定结果，显示一侧（入口、ISR、DPC）只读它；`MaxHwQueuedFlips` 取其值，`HwQueuedFlipCaps.Value` 恒 0。开关为 1 且判定结果或原因与上一次不同时写一行声明行或不声明行。
5. 挂表：`RkgHwfqCalcHook(级别, 开关)` 为 1 时把 2.9 的四个槽位与 3.0 的 `CancelFlips` 换成实体，并写一行挂表行。这一段写在记录桩之后，覆盖同一批槽位。级别低于 3.0 时本模块整段不编：29 档的四个 2.9 槽位由记录桩回答，27 档没有这些槽位。

| 条件不成立 | 原因串 |
|---|---|
| 级别低于 3.0 | `level below 3.0` |
| 开关不是 1 | `switch off` |
| 硬件调度没有生效 | `hardware scheduling not active` |
| 系统不允许 `HWFLIPQUEUE` | `os does not allow HWFLIPQUEUE` |
| 适配器没有报多平面叠加 | `no multiplane overlay caps` |
| 没有显示上下文 | `no display context` |
| `RKG_HWFQ_READY` 为 0 | `not ready` |

### 并发

- 读开关与查询系统在 PASSIVE；判定读引擎的 `HwSchActive`、`Dev->Hwfq.OsAllows` 与 `Disp->Plane.MpoCapsOn`。
- 声明结果是一个 `ULONG`，只在上述两处写；入口、ISR 与 DPC 原子读，不需要锁。
- 开关只在加载时读一次，加载之后没有写方。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 声明还要求多平面叠加能力 | 队列按平面组织，完成只经类型 18 按平面上报，系统按多平面标志建翻页项 | 只要求开关与硬件调度 | [推断] |
| `RKG_HWFQ_READY` 参与判定 | 功能未齐的构建不向系统声明，系统因此不送带目标时刻的翻页 | 每个功能直接改判定 | 代码：`RkgHwfqCalcDeclare` |
| 深度取 8 | 60 Hz 下约 133 ms、24 fps 下约 333 ms 的排队余量；每源每层 8 项 | 报更大的值 | WDK 只要求大于 1，厂商取值没有公开 |
| `HwQueuedFlipCaps` 恒 0 | WDK 说这一项留给系统用，驱动不应使用 | 按需填位 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue] |
| 开关只认 0 与 1 | DDI 表与特性表都在加载时定；无意义的取值按关闭处理并写出取值 | 接受其它非 0 值 | 代码：`RkgHwfqCalcSwitch` |
| 声明行只在结果变化时写 | 系统会多次重算 `DRIVERCAPS`，逐次写会占满日志 | 每次重算都写 | 代码：`RkgQaiDriverCaps` |
| 开关为 1 而硬件调度未生效时不查询系统 | 系统不允许没有硬件调度的基本硬件翻转队列，查询没有意义 | 仍然查询并记回答 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue] |

## DSP-SCAN-HWFQ-SUB 提交与入队

### 触发条件

第 3 版设扫描地址 `DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3` 的每一次调用，且 `Dev->Hwfq.Declared` 非 0。

### 流程

1. 入口 `RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay3`（`driver/dispout_flip.c`）判声明。未声明时直接交本体 `RkgDispMpo3Run(..., FALSE, TRUE, NULL)`，判定、快照与队列都不访问，入口与起点逐字相同。
2. 已声明时调 `RkgDispHwfqSubmit`（`driver/dispout_hwfq.c`）：
   1. 按本体同样的空指针规则判平面表：源号越界、平面数超过 3、平面指针数组为空、某个平面为空、层号越界时返回 `PASS_THROUGH`，入口交本体，本体按起点返回 `STATUS_INVALID_PARAMETER`。
   2. 冻结时返回 `PASS_THROUGH`，不访问队列。
   3. 把调用拆进快照（`RkgDispHwfqSnapNote`）。装不进定长存储（平面数超过 3、HDR 元数据超过 64 字节）时返回 `PASS_THROUGH`，按复杂翻页立即执行。
   4. 进中断同步（`RkgDispHwfqSubmitSync`）取判定的输入：这一层最后收下的配置、简单与否、各层项数、现在、节拍口的帧长与到时。纯函数 `RkgHwfqCalcSubmit` 给处置。池满（24 项）时按该层已满处理。
   5. 处置与返回：`RETRY_BUSY` 写 `OutputFlags = 0x6` 并记一行原因；`RETRY_FULL` 写 `0x2` 并记一行原因；`IMMEDIATE` 与 `ENQUEUE` 写 0。入队时把快照与摘要放上队尾，若镜像的 `FS_FIELD` 与保持位都关着，置 `NeedDpc`。立即执行的一笔紧接着写进影子寄存器，这里同时记下它的目标时刻与按写入时刻计算的下一次帧开始（见 [DSP-SCAN-HWFQ-LATE](#DSP-SCAN-HWFQ-LATE%20已显示一笔晚在哪一侧)）。
   6. 入口按处置返回：入队返回 `STATUS_SUCCESS`；两种重试返回 `STATUS_RETRY`；其余交本体。立即执行成功且没有走拒绝路径时，记下这一层"最近一次执行的配置"（`RkgDispHwfqNoteExecuted`）。
3. 需要时（入队而两个中断开关都关着）入口调一次 `DxgkCbQueueDpc`。DPC 排保持位的工作项，由它打开帧开始（场）中断。

判定次序固定，先失败的先生效：

| 步 | 条件 | 处置 | `OutputFlags` |
|---|---|---|---|
| 0 | 未声明 | 交本体 | 不写 |
| 1 | 读不出平面表 | 交本体，按起点返回 | 不写 |
| 2 | 冻结（蓝屏之后） | 交本体，不入队 | 不写 |
| 3 | 复杂翻页且本源任一层的队列不空 | `STATUS_RETRY` | `0x6`（`HwFlipQueueDrainNeeded` 与 `HwFlipQueueDrainAllPlanes`） |
| 4 | 简单翻页且该层队列已有 8 项 | `STATUS_RETRY` | `0x2`（`HwFlipQueueDrainNeeded`） |
| 5 | 涉及的各层队列都空且到时 | 立即交本体 | 0 |
| 6 | 其余 | 入队 | 0 |

- 只有队列确实不空时才返回 `STATUS_RETRY`：第 3、4 步都要求队列里有项，不会出现"没有待处理的翻页却重试"的无效参数情形。
- `HwFlipQueueDrainAllSources` 恒为 0：两个口的图层池在启动时排好，换源不需要重分资源。

快照保存的字段：

| 快照部分 | 内容 |
|---|---|
| 调用 | `TargetFlipTime`、源号、`InputFlags`、平面数、`Duration`、有没有合成后参数、有没有 HDR 元数据 |
| 合成后参数 | 标志、源矩形、目标矩形、旋转 |
| HDR 元数据 | 类型、字节数、最多 64 字节的内容 |
| 每个平面 | 编号、层号、`InputFlags`、`OutputFlags`、`MaxImmediateFlipLine`、上下文数与有没有上下文、上下文的四个原值、属性（标志、三个矩形、旋转、混合、颜色空间、拉伸质量、SDR 白电平）、分配的形状（宽、高、行距、格式、布局）。脏矩形的两项不保存 |

回放时 `RkgHwfqCalcSnapBuild` 与 `RkgDispHwfqViewBuild` 按快照搭出一次调用：`ContextCount` 按本体的用法写 1 或 0，脏矩形的两项写 0，各指针指向视图自己的存储。平面私有数据不保存（本体不读）。

### 并发

- 判定与入队只在中断同步里做：设备中断级到达时本来就在里面，低于设备中断级时经 `RkgDispMpoRecSync` 进入。
- 取快照时只读系统结构与分配记录（`RkgAllocQueryFlip`），不拿锁、不分配；快照在调用方栈上，入队时拷进池。
- `KeQueryPerformanceCounter` 与节拍口的读数都是原子读。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 复杂翻页而队列不空时返回 `STATUS_RETRY` | 复杂翻页改平面配置，与在途的一笔合并会让系统看到另一次调用；系统按输出标志清空队列后再交 | 直接入队 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue] |
| 简单翻页满 8 项时才重试 | 只有队列确实不空才重试；没有待处理的翻页仍重试会被系统视为无效参数 | 无条件重试 | 同上 |
| 读不出平面表时交本体 | 返回值与写入都和未声明时逐字相同，行为差异只出现在判得出的一次调用上 | 在判定里自己返回 | 代码：`RkgDispHwfqSubmit` |
| 装不进快照的调用立即执行 | 丢字段再回放会让系统看到另一次调用 | 截断后入队 | 代码：`RkgHwfqCalcSnapTake` |
| 快照保存指针所指的内容 | 系统给的指针只在这次调用期间有效，回放发生在之后的帧开始中断里 | 保存系统指针，回放时解引用 | 代码：`RkgDispHwfqSnapNote` |
| 简单判定不比分配标识与地址 | 系统换一块形状相同的缓冲时，翻页仍是只换扫描地址的简单翻页 | 连地址一起比 | 代码：`RkgHwfqCalcSimple` |
| 同一个本体处理立即执行与回放 | 核对、写表、降级与拒绝只有一份，回放等于"系统在目标时刻提交" | 为回放另写一条只写地址的路径 | 代码：`RkgDispMpo3Run` |

## DSP-SCAN-HWFQ-EXEC 帧开始时的执行

### 触发条件

每次帧开始（场）中断，在各源的生效确认（`RkgDispIsrConfirm`）之后，由 `RkgDispHwfqIsr` 对每个源做一次。已声明且未冻结时才做事。

### 流程

1. 取这次中断的计数 `Disp->Hwfq.IsrNow`（没有时取一次 `KeQueryPerformanceCounter`）。队列为空的源跳过。
   这个计数是最后进中断的那个 VP 写的，只作没有节拍口时的退路：写入时刻与已显示时刻都经 `RkgHwfqCalcStamp`
   取本源节拍口记的那一次帧开始，见第 2、5 步与 `DSP-SCAN-HWFQ-LATE`。
2. 取本源的节拍口（`RkgHwfqCalcPacePort`）：按目标位图，按端口 0、端口 1、目标 2 的次序取第一个就绪且没关停的目标，读它记的帧开始计数与帧长。下一次帧起点由 `RkgHwfqCalcNextFs` 算：相加回绕或帧长未知时为未知，落在现在之前时按整帧往后推，最多推 16 帧。
3. 回放的界限取下一次帧起点；帧起点未知时取现在。`RkgHwfqCalcSelect` 给出每一项的处置：
   1. 冻结，或本源还有未生效的一笔（`MpoFlipTag` 非 0）：全部保留，本帧不回放。
   2. 队首是复杂项：复杂项只在全部队列空时入队，因此只可能在队首。它到时且涉及的每一层后面都有已到时的项时，整项记取消，继续第 3 步；到时而不满足前一个条件时，本帧只回放它；没到时本帧不回放任何项。
   3. 其余按层取已到时的项：每层取最后一项回放，同层更早的已到时项记取消；没到时的项保留。
4. 记取消的项：每层写一条已取消的翻页日志，计 `superseded`，从池里移除。
5. 回放的项：各层先记下这一笔的目标时刻，与按写入时刻（本源的节拍口这一次帧开始的计数，`RkgHwfqCalcStamp`）计算的下一次帧开始（`Queue->Target`、`FirstFs`，生效记账判晚用），再调 `RkgDispHwfqReplay`：由快照搭出 `RKG_DISP_HWFQ_VIEW`，调与入口同一个本体 `RkgDispMpo3Run(..., TRUE, FALSE, &Refused)`，计 `replayed`，成功时更新各层"最近一次执行的配置"。
6. 有回放时 `RkgDispMpoPublish` 发布一次写组：同一源的几项沿用同一个写组序号，全部回放完之后发布一次。
7. 整理队列（`RkgDispHwfqQueueCompact`）：摘要与快照一起前移，项数减掉移除的个数。

限制：复杂项到时、而它的某一层后面有已到时的简单项时，先单独显示一帧复杂项，简单项晚一帧。复杂项改了平面的配置，按提交次序显示配置的变化，不把半个复杂项拆开。

### 并发

- 在 DIRQL 运行：不写日志行、不拿锁、不分配内存，不调会睡眠的函数。
- 队列、快照与"最近一次执行的配置"只在中断同步里改；ISR 本来就在中断同步里。
- 写翻页日志时直接写系统给的缓冲并换下标，不经过日志环；原因行与取消行由 DPC 写出。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 回放走与入口同一个本体 | 核对、写表、降级与拒绝不另写一套，回放与"系统在目标时刻提交"一致 | 为回放另写只写地址的一支 | 代码：`RkgDispMpo3Run` |
| 同源几项合进一笔写组、只发布一次 | 每项各发布一次会让系统看到中间态，也与入口一次调用一组寄存器不符 | 每项发布一次 | 代码：`RkgDispHwfqIsr` |
| 每层取最后一项已到时的项，其余记取消 | 系统要的是最近入队的已到期项，其余按取消处理 | 逐项显示 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue] |
| 队首复杂项整组取消或单独一帧 | 复杂项改平面配置，不把半个复杂项拆开 | 与简单项同帧显示 | 代码：`RkgHwfqCalcSelect` |
| 回放不写原始参数行 | 入口已按系统交来的原值记过，回放是同一笔调用在目标时刻的执行 | 回放再写一次 | 代码：`RkgDispMpo3Run` |
| 帧长未知时按现在判到时 | 只知道目标时刻已过；写进影子寄存器的一笔在下一次帧开始生效 | 等帧长再判 | 代码：`RkgHwfqCalcDue` |
| 下一次帧起点最多推 16 帧 | 出帧停止后恢复时，旧的帧起点不会使队列一直等待 | 无限往后推 | 代码：`RkgHwfqCalcNextFs` |

## DSP-SCAN-HWFQ-LOG 翻页日志

### 触发条件

- 系统在某层第一次翻页之前调 `DxgkDdiSetFlipQueueLogBuffer` 给出缓冲；没有未完成的请求时可以释放，之后可以再给新的。
- 停显示时（重启 GPU 设备）系统交空指针释放每源层 0 的缓冲，最后一笔关平面的翻页或者在释放之后才交来，或者交来之后、生效之前就释放；两种次序之后系统都不再给缓冲，也不等这一笔的日志：新实例仍然载入，没有超时恢复（开发板实测）。
- 每一笔在生效（`RkgDispMpoLatch`）、覆盖（`RkgDispMpoPendSync`）与直接记账（`RkgDispMpoScanPut`、`RkgDispFlipRefuseMarkPlan`）时写。
- DPC 填类型 18 之前，或系统调 `DxgkDdiUpdateFlipQueueLog` 时读当前下标。

### 流程

1. 设缓冲（PASSIVE，`RkgDispHwfqSetFlipQueueLogBuffer`）：`RkgHwfqCalcLogBufferCheck` 判源号、层号、项数与空指针。指针为空时按释放处理并返回 `STATUS_SUCCESS`（WDK 要求此时必须成功）。指针非空而项数为 0、或源号层号越界时返回 `STATUS_INVALID_PARAMETER` 并写原因行。入参结构为空时也返回成功并写原因行。换缓冲时下标从 0 起 [推断]；释放时把旧缓冲的项数写进释放行。
2. 写一条（`RkgDispHwfqLogRetire`）：编号为 0、未声明或冻结时什么也不做。`RkgHwfqCalcLogPut` 取下一条下标，没有缓冲时按这一层给过没有回两种丢弃：
   - 本设备实例里从没给过可用的缓冲（指针非空、项数非 0）：计 `dropped`，置一条待写的 `W` 原因（系统没有先给缓冲）。
   - 给过、之后被释放（系统交空指针，或清空时丢弃一支清掉了指针）：计 `dropped`，另计释放之后丢弃的条数并记下编号，置一条待写的 `I` 行。
   - 有缓冲时先写 `{PresentId, PresentTimestamp}`，再把下标换成下一条（环形：等于项数时回 0）。时间戳为 0 计 `logged cancelled`，非 0 计 `shown`。
3. 何时写什么：

| 记什么 | 时机 | 时间戳 |
|---|---|---|
| 已显示 | 这一笔整笔生效的那次帧开始中断 | 这次中断取到的帧开始计数；复制时是最后一个确认的口的那一次 |
| 已取消 | 被同层更晚的已到时项取代 | 0 |
| 已取消 | 写进影子寄存器后、生效前被同层后一次提交盖掉 | 0 |
| 已取消 | 回放或立即执行时被拒、降级、口关着、源不可见而记成已扫 | 0 |
| 已取消 | 防御性清空（提交 VidPn 与第 1 版入口） | 0 |
| 已取消 | 需要确认的口为 0（这一笔在途时口关了） | 0 |
| 不写 | 同步取消的项（系统按 `PresentIdCancelled` 自己记） | — |
| 不写 | 超时恢复、停机交回、停设备时丢弃的项 | — |
| 不写 | 编号为 0 的项（第 1 版翻页与模式切换） | — |

4. `DxgkDdiUpdateFlipQueueLog`（设备中断级）：把当前"下一条要写的下标"交回。源号或层号越界时出参写 0；入参为空时只记原因。两者都返回成功。
5. `DxgkDdiSetInterruptTargetPresentId`（设备中断级）：把这一层的中断目标存进 `Hwfq.Layer[源][层].Target`。源号或层号越界、入参为空时只记原因并返回成功。
6. 没有显示上下文时，这些 DDI 都返回成功并写一行原因（第一次），调用不访问任何队列。

### 并发

- 写日志在 ISR 或中断同步里进行：不拿锁、不分配、不写日志行。条目先写字段再换下标，读到的下标总是对应已经写完的条目。
- 缓冲指针、项数与下标只在中断同步里换；读侧（DPC 的类型 18 与 `UpdateFlipQueueLog`）经同一段中断同步读，与 ISR 的写入互斥。
- 设备中断级写不出日志行：无缓冲的丢弃、越界与入参为空的原因都只置"待写"，由 DPC 的 `RkgDispHwfqLogDrain` 写出，并在写出时置"已经写过"的位。
- 同一原因只写一行：每源每层的两种丢弃各一行；两个 DDI 的两种原因各有自己的格与计数，一种原因在等不影响另一种。
- "给过"记在日志环里，由 `RkgHwfqCalcLogSet` 在中断同步里维护：给可用的缓冲时置位，释放时保留；显示上下文在启动设备时重建，因此按设备实例计。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 日志环的起始下标取 0 | 文档没有写起始下标，按"下一个空位是第 0 项"处理 | 从系统给的最后一个下标起 | [推断] |
| 编号为 0 的项不写 | 第 1 版翻页与模式切换没有翻页项，系统不会为它们等日志 | 写一条编号 0 的条目 | 代码：`RkgDispHwfqLogRetire` |
| 同步取消的项不写日志 | 系统按 `PresentIdCancelled` 自己把它们记成取消；日志里的已取消只用于驱动自己丢弃的项 | 每项写一条已取消 | [推断] |
| 清空时丢弃的项不写日志 | 系统在这些时刻重建自己的翻页状态，缓存的缓冲指针不能留到下一份 | 逐项写已取消 | [推断] |
| 没有缓冲时丢弃并计数 | 系统会在某一层第一次翻页之前给出缓冲；期间不能写坏内存 | 跳过写入也不计数 | 代码：`RkgHwfqCalcLogPut` |
| 释放之后的丢弃与从没给过分开写，前者用 `I` | 系统收回缓冲之后不再要这一层的日志，停显示时每次都有，不是系统违约；从没给过才是系统没有按约定先给缓冲。两种都计 `dropped`，统计行与合计行的含义不变 | 两种合用一行 `W`、原因串写系统没有先给缓冲 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:217]；开发板实测停显示的次序 |
| 先写条目再换下标 | 读侧看到新下标时两个字段已经可见 | 先换下标再写字段 | 代码：`RkgDispHwfqLogRetire` |
| 空指针按释放处理并返回成功 | WDK 要求系统销毁缓冲时这个 DDI 必须成功 | 回无效参数 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setflipqueuelogbuffer] |

## DSP-SCAN-HWFQ-LATE 已显示一笔晚在哪一侧

### 触发条件

- 每一笔记成已显示时（生效、覆盖与直接记账三处写翻页日志，时间戳非 0 的那些笔），判一次这一笔晚没晚、晚在哪一侧。
- 目的：判据只追究驱动侧的晚。系统交来时目标所在的那次帧开始已经过去的笔另计一项，只记录。

### 流程

1. 记写入时刻（`RkgDispHwfqNoteWrite`）：写影子寄存器的两处（立即执行与回放）各记一次，按这次调用涉及的层写这一笔的目标时刻 T，与按写入时刻（本源的节拍口这一次帧开始的计数，`RkgHwfqCalcStamp`；没有节拍口时取这一刻的 `KeQueryPerformanceCounter` 计数）用 `RkgHwfqCalcNextFs` 计算的下一次帧开始 FS1。FS1 是这一笔最早能显示的那次帧开始。
2. 判定（`RkgHwfqCalcLate`）：输入 T、FS1、确认时刻（生效确认时本源的节拍口记的那一次帧开始，经 `RkgHwfqCalcStamp` 取；两个口与目标 2 的帧起点不同相，取最后进中断的那个 VP 写的全局值会把别的口的帧开始当成自己的，窗口起点错一帧、驱动侧晚随之多计或漏计）、节拍口的帧长 F 与名义帧长。帧开始等距，相位由 FS1 给出：把 T 按整帧折到 FS1 的相位上，得到 T 之后的第一次帧开始 VT。两项各自成立，可以并存。
3. 计数：驱动侧晚计 `late`，系统交来晚计 `os late`。两项都进统计行、停设备时的合计行与 Escape 0xE0E 的合计。

| 结果 | 判据 | 含义 |
|---|---|---|
| 系统交来晚 `os late` | FS1 晚于 VT | 系统交来时目标所在的那次帧开始已经过去，这一笔最早只能在 FS1 显示 |
| 驱动侧晚 `late` | 确认时刻晚于 VT 与 FS1 中较晚的一次半帧以上 | 驱动没在可以显示的那一帧显示：生效确认晚，或硬件晚一帧锁存 |
| 都不记 | T 为 0 或 `UINT64_MAX`、FS1 或确认时刻为 0；F 为 0 或不在名义帧长的 ±1% 内；T 远得算不出帧开始 | 第 1 版翻页与模式切换没有目标时刻；帧长取错时折出的帧开始没有意义 |

- 名义帧长按节拍口正在扫的时序折算（总行数 × 行总像素 ÷ 像素时钟 × 每秒的计数）。
- 半帧的余量容下确认时刻与 FS1 的差：确认时刻是帧开始中断里取的计数，FS1 是按节拍口记的帧开始与帧长推出的，两者差中断延迟与帧长的误差。开发板实测确认时刻比 FS1 早 7 个计数到晚 42 个计数（[platform.md](platform.md) 的"开发板实测"）。

### 并发

- 写入时刻与两项计数都在中断同步或 ISR 里改：只写自己的记录，不拿锁、不分配、不写日志行。
- `KeQueryPerformanceCounter` 的频率第一次取到之后存下（`Disp->Hwfq.QpcFreq`），此后各处原子读；取不到时名义帧长按不可用处理，两项都不记。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 判据只追究驱动侧晚，系统交来晚另计一项 | 系统按自己推算的节拍给目标时刻，又在上一笔的完成上报之后才交下一笔；交来时目标所在的那次帧开始常常已经过去，驱动无从提前。开发板上这类笔占已显示的一到三成，而驱动侧晚为 0 | 两类合在一个 `late` 里按 5% 判 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:29、:307-311]；[系统何时交下一笔](../../../external/dxgkrnl/flip-vsync.md#垂直同步的上报)；[platform.md](platform.md) |
| 两项各自成立、可以并存 | 交来晚的一笔，驱动仍应在 FS1 显示；再晚就是驱动的错，不能被"系统交来晚"掩盖 | 每笔只记一类 | 代码：`RkgHwfqCalcLate` |
| 用写入时刻推出的帧开始，不用日志时刻 | 日志时间与 `KeQueryPerformanceCounter` 的零点不同，对齐不到目标时刻；FS1 与目标时刻是同一把尺子 | 按日志时间推到达时刻 | 代码：`RkgDispHwfqNoteWrite` |
| 帧长先核对名义值再用 | 帧长取错时折出的相位没有意义，按它判会把两项都记错 | 直接按取到的帧长判 | 代码：`RkgDispHwfqNominal` |
| 只留两项计数，不写逐笔行 | 成因已由一次上板读数判明（十六笔逐笔行都是系统交来晚，驱动侧晚为 0，见 [platform.md](platform.md)）；判据只读两项计数的增量 | 长期保留逐笔行与按七类细分的计数 | 开发板实测 |

## DSP-SCAN-HWFQ-RPT 完成上报与中断目标

### 触发条件

DPC 处理每个待报的目标时判一次类型（`RkgDispCalcVsyncKindEx`）；已声明且本源至少一层有日志缓冲、现在扫的这一帧带非 0 编号时报类型 18。

### 流程

1. 判类型：适配器报告了多平面叠加；等确认的不是普通翻页；现在扫的一帧有编号；本模块已声明；本源至少一层有日志缓冲。五条都成立时类型 18（`DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3`），否则按起点的类型 3 或 10。
2. 填通知（`RkgDispVsyncFill`）：本源有日志缓冲的每一层一项 `{LayerIndex, FirstFreeFlipQueueLogEntryIndex}`，下标经中断同步读。`VidPnTargetId` 与代报规则同起点；`PhysicalAdapterMask` 写 0（不置 `ValidPhysicalAdapterMask`）；`GpuFrequency` 与 `GpuClockCounter` 写 0，与第 2 版相同。缓冲在这一步之前被释放、一层都不剩时退回按地址报。
3. 是否上报（`RkgHwfqCalcNotify`）：镜像的 `FS_FIELD` 位开着，且三层中有一层的中断目标不是 `UINT64_MAX`，就每次帧开始都上报，中断目标编号未到的帧开始也报。三层都是 `UINT64_MAX`（系统按两段式关垂直同步）时不报。中断目标的初值为 0（每个垂直同步都上报），与起点的行为相同 [推断]。
4. 不上报时 ISR 仍然回放与写日志；DPC 写一次原因行，写出源、目标、`FS_FIELD`、三层的目标、三层的已生效编号与累计次数，此后只计数。
5. 上报的前 8 次各写一行 `I`，写出层数、三层下标、源的编号与第几次上报。

### 保持位

- `RKG_DISP_IRQ_HWFQ_HOLD` 取镜像的一位（`0x80`），只在镜像里用，不写进 `INT_EN`。`RkgDispCalcIrqRearmPorts` 把"`FS_FIELD` 或保持位"当作打开 VP 的条件。
- `ControlInterrupt` 关 `CRTC_VSYNC` 时队列不空：置保持位，帧开始（场）中断保持打开。系统重新打开时清掉保持位。
- 队列从不空变空、保持位开着、`FS_FIELD` 关着：DPC 的 `RkgDispHwfqHoldSettle` 排一次工作项。工作项在 PASSIVE 持 `Disp->Lock` 再判一次，清保持位，并按镜像重写三个 VP。
- 入队时 `FS_FIELD` 与保持位都关着：入口排一次 DPC，DPC 排工作项；工作项持锁置保持位并打开 VP。
- `KEEP_PHASE` 与 `NO_PHASE` 在 VOP2 上相同：关的只是中断位，时序不停。本驱动挂的是第 1 版 `ControlInterrupt`，不改。
- 工作项改变保持位时写一行 `I`：置位写出镜像与三个 VP 的 `INT_EN` 写值，撤位写出原因（队列空了，或设备正在停止）。

### 并发

- 镜像与三个 VP 的 `INT_EN` 只在 `Disp->Lock` 内改，沿用初始化、恢复重设、第二个口与 `ControlInterrupt` 的规则；DPC 只判"要不要排工作项"，不写寄存器。
- 工作项持锁复判队列与镜像，不信任排队时的判断。同一时刻至多一个工作项在排队或执行（`WorkPending`）；停设备时先排空 DPC，再等它退出后释放。
- 没有工作项（建上下文时分配失败）时只计数并写第一次原因：入队的翻页打不开帧开始（场）中断，直到下一次设备启动。
- 类型 18 的填写在 DPC（DISPATCH）；三层的中断目标与已生效编号都是原子读。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只在本源至少一层有缓冲时报类型 18 | 系统按日志下标等完成；没有缓冲的层不能凭空给一项 | 没有缓冲也报一张空表 | 代码：`RkgDispCalcVsyncKindEx` |
| 保持位取镜像的 `0x80`、不写进 `INT_EN` | `INT_EN` 里可写的只有帧开始（场）位；保持位只是打开 VP 的条件 | 新增一个 `INT_EN` 位 | 代码：`dispout_calc.h` |
| 工作项在锁内复判队列与镜像 | 排队时的判断可能已经过时；镜像只在锁内改 | 信任排队时的判断 | 代码：`RkgDispHwfqHoldWorker` |
| 系统重新打开 `CRTC_VSYNC` 时清保持位 | 类型 18 的上报已由 `FS_FIELD` 控制，保持位没有用，与镜像的其余位一起收敛 | 保留到队列空 | 代码：`RkgDispControlInterrupt` |
| `KEEP_PHASE` 与 `NO_PHASE` 同样处理 | VOP2 关的只是中断位，时序不停 | 按两版分别处理 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue] |
| 中断目标初值取 0 | 起点每个垂直同步都上报；系统在切换类型之前没有给过目标 | 初值取 `UINT64_MAX` | [推断] |
| 中断目标编号未到的帧开始也上报 | 系统每收一张上报给源的垂直同步计数加 1，少报的帧不补数，帧统计的刷新次数由它而来。只在目标到达的那一帧报时，间隔 2 的翻页在系统看来只隔一次刷新：开发板上队列按时回放 95 笔，应用的显示间隔核对只有 1/95 合格。目标为 `UINT64_MAX` 的语义不变：三层都是它时不报 | 按 WDK 的字面，只在扫描编号到达目标时上报 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:143-170]；[系统按上报次数数刷新](../../../external/dxgkrnl/flip-vsync.md#垂直同步的上报) |
| 500 ms 守护不看类型 18 的等待 | 类型 18 的完成按各层日志下标比对，不再按编号；日志行有自己的计数 | 按编号判"收下未报" | 代码：`RkgDispMpoVsyncWatch` |

## DSP-SCAN-HWFQ-CAN 取消与清空

### 触发条件

- 系统调 `DxgkDdiCancelFlips`（3.0）或 `DxgkDdiCancelQueuedFlips`（2.9），两者都在设备中断级。
- 提交 VidPn、第 1 版设扫描地址、第 1 版多平面入口、超时恢复、停机交回、停设备与蓝屏时清空或冻结。

### 流程

1. 取消范围（纯函数 `RkgHwfqCalcCancel`）：每层按请求的编号取队列里不小于它的一段，这一段必然连到该层最后提交的那一项。`PresentIdCancelled` 写这一段第一项的编号，没有时写 0。
2. 成组的复杂项：组内每一层都在请求里、且每层请求的编号都不大于组内该层的编号时，整组取消；否则整组保留，各层只取消组后面的项。保留的组是屏障：跨过它去取消前面的项会在取消范围里留下缺口。
3. `CancelQueuedFlips` 用同一个核心，单层（`PlaneCount` = 1、层号在 `Layers[0]`），返回 `STATUS_SUCCESS`。
4. `CancelFlips` 的参数异常（源号越界、层号越界、平面数为 0 或超过 3、平面指针数组为空、其中一项为空）时，各平面的 `PresentIdCancelled` 写 0，返回 `STATUS_SUCCESS`，写一行原因（每类原因第一次）。返回 `STATUS_NOT_IMPLEMENTED` 会让系统改调旧入口；返回无效参数会把可降级的情形变成超时恢复。
5. 已经写进影子寄存器、尚未生效的一笔（`MpoPendId`）不在队列里，取消取不走；它仍然生效、仍然记日志。取消的结果行写出它的各层编号，便于辨认。
6. 同步取消的项不写翻页日志，只按层计 `cancelled`。
7. 取消结果行经 8 格环由 DPC 写出：前 8 次逐条，此后每 256 次一行，次数按源计。写方超过一圈时更早的行被盖掉，只计一行丢失。

清空与冻结：

| 位点 | 做法 | 日志 |
|---|---|---|
| 提交 VidPn（每个源） | 清本源队列，每项记已取消 | 一行 `W`，原因 `commit vidpn` |
| 第 1 版设扫描地址 | 清本源队列，每项记已取消 | 一行 `W`，原因 `set scan address (version 1)` |
| 第 1 版多平面入口 | 清本源队列，每项记已取消 | 一行 `W`，原因 `multiplane overlay (version 1)` |
| 超时恢复的复位与重启 | 丢弃全部队列，不写日志，日志环指针一并清空 | 一行 `I`，原因 `tdr reset` 或 `tdr restart` |
| 停机交回 | 丢弃全部队列，不写日志，日志环指针一并清空 | 一行 `I`，原因 `stop handback` |
| 停设备 | 丢弃全部队列，不写日志，日志环指针一并清空 | 一行 `I`，原因 `destroy` |
| 蓝屏（`SystemDisplayEnable`） | 只置冻结位 | 无 |
| 显示器关停 | 不另处理 | 之后到达的翻页由现有"口关着"一支记成已扫，日志记已取消 |

- 每一处只在第一次真正清掉项时写一行；系统保证模式切换与电源变化之前队列已完成或取消，0 项的行只是噪声。
- 超时恢复的两处都是显示一段的第一步，排在关窗之前：
  - 复位（`DxgkDdiResetFromTimeout`）：先清队列，再关叠加窗口（`RkgDispMpoPlanesReset`），再关扫描地址在光圈之内的窗口（`RkgDispTdrScanStop`），再把可变刷新率的帧长引擎清成名义模式（`RkgDispVrrReset`），最后放显示组件的引用。理由：本模块的回放在帧开始中断里调翻页本体，写窗口表、扫描地址与 `CFG_DONE`，可以重开已关的窗口，也可以在关窗读完窗口状态之后把窗口换到光圈地址。队列在中断同步里清空，之后中断没有可回放的项；复位 DDI 与其它 DDI 互斥，执行期间系统不交新的翻页 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:21]`。
  - 清空之前已经回放、写进影子寄存器而未锁存的一笔不在队列里，清空管不到。关窗一步读窗口之前先在出帧的口上等这样的提交自清，读到的才是复位返回时的状态（[TDR 复位与重启的设计](../../../kmd/recovery/tdr/design.md#kmd-rcv-tdr-stop-停止阶段)）。
  - 重启（`DxgkDdiRestartFromTimeout`）：同样先清队列，再关叠加窗口。两次调用之间没有互斥的保证：复位返回之后驱动的多数函数可以再被调用 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:26]`，文档没有写系统在这段时间不交翻页；这段时间入队的项不能排除，由第二次清空收掉。
- 冻结之后 ISR 不选不回放，入口不入队，取消不取项；不拿锁、不分配、不写日志、不改队列。

### 并发

- 取消与清空都在中断同步里改队列：设备中断级到达时本来就在里面，低于设备中断级时经 `RkgDispMpoRecSync` 进入。
- 取消的日志行与原因行在中断级写不出，先记进 8 格环，由 DPC 的 `RkgDispHwfqLogDrain` 按序号写出；写方与读方不加锁，序号前后各读一次、两次相等才算完整。
- 冻结只用一个 `InterlockedExchange`，蓝屏路径可以在任意 IRQL。
- 取消之后各层"最后收下的配置"就是剩下的队尾；队列空时取最近一次执行的配置，没有单独的一份要改。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只取消还在队列里的项 | 已写进影子寄存器的一笔仍然生效，取消它会让硬件与日志不一致 | 连影子寄存器一起撤 | 代码：`RkgHwfqCalcCancel` |
| 成组复杂项整组取消或整组保留 | 同步取消的范围必须连续到该层最后提交的一项；跨过保留的组会留下缺口 | 按层各自取消 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue] |
| 参数异常返回 `STATUS_SUCCESS` | `STATUS_NOT_IMPLEMENTED` 会让系统改调旧入口；无效参数会把可降级的情形变成超时恢复 | 返回 `STATUS_INVALID_PARAMETER` | 代码：`RkgDispHwfqCancelFlips` |
| 同步取消的项不写翻页日志 | 系统按 `PresentIdCancelled` 自己把它们记成取消；日志里的已取消只用于驱动自己丢弃的项 | 每项写一条已取消 | [推断] |
| 取消结果行前 8 次逐条、此后每 256 次一行 | 系统取消时常是同一原因连发，逐条写会占满日志 | 每次都写 | 代码：`RkgHwfqCalcCancelLogDue` |
| 取消行经 8 格环由 DPC 写出 | `GpuLog` 在中断级直接返回，中断级写不出任何一行 | 在取消 DDI 里直接写日志 | 代码：`dispout_hwfq.c` 的开头注释 |
| 蓝屏只置冻结位 | 蓝屏路径可以在任意 IRQL，写不出日志、不能拿锁；系统随后重启并重建状态 | 在蓝屏路径清空队列 | 代码：`RkgDispHwfqFreeze` |
| 超时恢复时先清队列、后关窗 | 回放在中断里写窗口；清空之后中断不再写，关窗读到的状态就是返回时的状态。复位期间系统不交新项，不必另加复位标记挡住回放 | 先关窗后清队列（回放可在两步之间重开窗口）；在回放路径里加复位标记 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:21]` |
| 清空丢弃的项不写日志 | 系统在这些时刻重建自己的翻页状态，缓存的缓冲指针不能留到下一份 | 逐项写已取消 | [推断] |

## 依赖

- 依赖：服务键 `Parameters` 的开关 `HwFlipQueue` 与 `HwSch`，由 `DriverEntry` 调 `driver/feature.c` 的读取函数读一次。
- 依赖：系统对 `DXGK_FEATURE_HWFLIPQUEUE` 的回答，`StartDevice` 经现有特性入口取得。
- 依赖：适配器报的多平面叠加能力与 `MaxOverlayPlanes`，与 `DRIVERCAPS` 在同一处填。
- 依赖：VOP2 的帧开始（场）中断、`CFG_DONE` 与扫描地址的生效确认，归[垂直同步中断](../vsync/README.md)与[翻页](../flip/README.md)。
- 依赖：第 3 版翻页的本体与写组发布，归[多平面叠加](../../mpo/plane-flip/design.md)。
- 被依赖：[翻页](../flip/README.md)的返回值规则在声明之后按本模块的判定执行。
- 被依赖：[垂直同步中断](../vsync/README.md)的类型判定、保持位与 DPC 的日志下标。
- 被依赖：[多平面完成上报](../../mpo/plane-vsync/design.md)的类型 18、覆盖的编号与直接记账。

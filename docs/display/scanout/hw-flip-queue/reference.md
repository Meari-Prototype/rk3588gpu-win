# 硬件翻转队列的参考

本文件写开关、能力字段、五个 DDI 的契约、常量、日志行原文与计数器。做法与原因写在 [design.md](design.md)。

## 注册表开关

| 项 | 值 |
|---|---|
| 名称 | `HwFlipQueue` |
| 位置 | 服务键 `Parameters`，`REG_DWORD` |
| 取值 | 1 = 声明并挂五个 DDI；0 或不设 = 关闭 |
| 其它值 | 按 0 处理，写一行 `W` 说明取值 |
| 何时读 | `DriverEntry`，在 `DxgkInitialize` 之前 |
| 生效时机 | 驱动加载时；改动后要重载驱动 |
| 前提 | 级别不低于 3.0、开关 `HwSch` 为 1 且硬件调度生效、系统允许 `DXGK_FEATURE_HWFLIPQUEUE`、适配器报多平面叠加、有显示上下文 |

- 缺省不设或写 0 时：五个 DDI 不挂、不查询系统、`MaxHwQueuedFlips` 报 0，一句日志都不记。
- 开关为 1 时写一行 `I` 说明声明还要求硬件调度与系统放行。
- 开关 `HwSch` 的取值与生效时机见[硬件调度](../../../kmd/hw-scheduling/README.md)（本模块只在它生效之后查询系统）。

## 适配器能力与特性表

| 字段或特性 | 值 | 说明 |
|---|---|---|
| `MaxHwQueuedFlips` | 声明时 8，否则 0 | 每源每层的队列深度，也是 `DRIVERCAPS` 报出的值 |
| `HwQueuedFlipCaps.Value` | 恒 0 | WDK 说这一项留给系统用 |
| 特性表第 1 号 `HWFLIPQUEUE` | 开关为 1 且 `RKG_HWFQ_READY` 为 1 时报支持（版本 1～1） | 3.2 档由特性接口查询；不支持时原因写 `switch Parameters\HwFlipQueue is not 1 or the hardware flip queue is not ready` |

## DDI 的契约

| DDI | IRQL | 返回 | 失败或异常时 |
|---|---|---|---|
| `DxgkDdiSetFlipQueueLogBuffer` | PASSIVE | 接受、释放都返回 `STATUS_SUCCESS`；源号、层号越界或指针非空而项数为 0 时返回 `STATUS_INVALID_PARAMETER` | 源号、层号越界与指针非空而项数为 0 写原因行；入参为空返回成功并写原因行 |
| `DxgkDdiUpdateFlipQueueLog` | 设备中断级 | 总是 `STATUS_SUCCESS` | 出参写 0，记一条待写的原因行 |
| `DxgkDdiSetInterruptTargetPresentId` | 设备中断级 | 总是 `STATUS_SUCCESS` | 越界时目标不存，记一条待写的原因行 |
| `DxgkDdiCancelQueuedFlips` | 设备中断级 | 总是 `STATUS_SUCCESS` | 出参写 0，记一条待写的原因行 |
| `DxgkDdiCancelFlips` | 设备中断级 | 总是 `STATUS_SUCCESS` | 各平面出参写 0，记一条待写的原因行 |
| `DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3` | PASSIVE 或设备中断级 | 入队 `STATUS_SUCCESS`；队列忙或满 `STATUS_RETRY`；其余按本体 | 读不出平面表时按本体返回 `STATUS_INVALID_PARAMETER` |

- 中断目标：`UINT64_MAX` 表示此后不要中断，0 表示每个垂直同步都要，其它值表示扫描编号到达它时要上报。本驱动在帧开始中断开着、且有一层的目标不是 `UINT64_MAX` 时每个垂直同步都上报，目标编号未到的也报：系统按上报次数数刷新（原因见 [design.md](design.md) 的 `DSP-SCAN-HWFQ-RPT`）。
- `STATUS_RETRY` 只带三个输出标志值：0、`0x2`（`HwFlipQueueDrainNeeded`）、`0x6`（`HwFlipQueueDrainNeeded` 与 `HwFlipQueueDrainAllPlanes`）；`PrePresentNeeded` 与 `HwFlipQueueDrainAllSources` 恒 0。
- 五个 DDI 只在 3.0 档编入；级别低于 3.0 时 2.9 的四个槽位由记录桩回答，3.0 的 `CancelFlips` 没有这个槽位。

## 常量

| 常量 | 值 | 含义 |
|---|---|---|
| `RKG_HWFQ_READY` | 1 | 本模块已就绪；参与声明判定 |
| `RKG_HWFQ_DEPTH` | 8 | 每源每层的队列深度，也是 `MaxHwQueuedFlips` |
| `RKG_HWFQ_LAYERS` | 3 | 每源三层 |
| `RKG_HWFQ_SOURCES` | 3 | 两个 HDMI 源与目标 2 的源 |
| `RKG_HWFQ_POOL` | 24 | 每源的项目池：每层深度乘层数 |
| `RKG_HWFQ_MAX_PUSH` | 16 | 下一次帧起点落在现在之前时，最多按整帧往后推的帧数 |
| `RKG_HWFQ_HDR_MAX` | 64 | 快照保存的 HDR 元数据上限（字节） |
| `RKG_HWFQ_TIME_UNKNOWN` | 0 | 帧起点或帧长未知 |
| `RKG_HWFQ_TARGET_NONE` | `~(uint64_t)0` | 中断目标 `UINT64_MAX` |
| `RKG_HWFQ_FLAGS_NONE`、`FULL`、`BUSY` | `0x0`、`0x2`、`0x6` | 输出标志的三个取值 |
| `RKG_HWFQ_CANCEL_LOG_FIRST`、`EVERY` | 8、256 | 取消结果行的限频 |
| `RKG_DISP_HWFQ_CANCEL_LOG_RING` | 8 | 取消日志环的格数 |
| `RKG_DISP_HWFQ_STATS_100NS` | 10 秒 | 统计行的最小间隔 |
| `RKG_HWFQ_LATE_DRIVER`、`RKG_HWFQ_LATE_OS` | 1、2 | 已显示一笔的判定结果的两位：驱动侧晚、系统交来晚 |
| `RKG_HWFQ_PERIOD_TOLERANCE` | 100 | 名义帧长的容忍度取 1/100：允许 99%～101% |
| `RKG_HWFQ_QPC` | 只含一个 64 位计数 | 纯函数的时间参数类型，写明单位是 `KeQueryPerformanceCounter` 的计数 |
| `RKG_DISP_IRQ_HWFQ_HOLD` | `0x80` | 镜像里的保持位，只在镜像里用，不写进 `INT_EN` |
| `RKG_HWFQ_FLUSH_ALL` | `0xFFFFFFFF` | 清空全部源的源号 |

每源的项目池 24 项；队列项摘要 40 字节、快照 696 字节；三源约 53 KB 非分页内存。

- 两种时刻单位不能混用：系统的 `TargetFlipTime`、帧开始计数与帧长是 `KeQueryPerformanceCounter` 的计数（开发板上 24 MHz，1 个计数约 41.7 ns），垂直同步的时钟与扫描行估算用 100 ns 的中断时间（`PortVsync100ns`、`PortPeriod100ns`）。纯函数的时间参数一律取 `RKG_HWFQ_QPC`，把裸的 64 位值（例如 100 ns 的取值）直接传进去编译不过。

## 日志行

### 声明、开关与挂表

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.hwfq: switch 1 from Parameters\HwFlipQueue: the queue is declared only when hardware scheduling is active and the OS allows HWFLIPQUEUE (set Parameters\HwSch = 1; reload the driver after changing either switch)` | `I` | 开关为 1 |
| `disp.hwfq: switch <v> from Parameters\HwFlipQueue is not 0 or 1 -> treated as 0 (no queue DDI is hooked and no flip is queued; reload the driver after changing it)` | `W` | 开关值非法 |
| `disp.hwfq: switch 1 from Parameters\HwFlipQueue but hardware scheduling is not active (HwSch <set\|not set>, value <v>): the OS is not asked for HWFLIPQUEUE and the queue stays undeclared` | `I` | 开关为 1 而硬件调度没生效 |
| `disp.hwfq: hardware flip queue declared: MaxHwQueuedFlips 8 (HwFlipQueue <0\|1>, hardware scheduling <0\|1>, os allows <0\|1>, mpo caps <0\|1>, level <级别>)` | `I` | 已声明。判定或原因变化时写一次 |
| `disp.hwfq: hardware flip queue not declared: <原因> (HwFlipQueue <0\|1>, hardware scheduling <0\|1>, os allows <0\|1>, mpo caps <0\|1>, level <级别>)` | `I` | 未声明。原因串见下表 |
| `ddi: hardware flip queue DDIs hooked (HwFlipQueue=1: set flip queue log buffer, update flip queue log, cancel queued flips, set interrupt target present id, cancel flips; reload the driver after changing the switch)` | `I` | 五个 DDI 挂上实体 |

声明的原因串：`switch off`、`level below 3.0`、`hardware scheduling not active`、`os does not allow HWFLIPQUEUE`、`no multiplane overlay caps`、`no display context`、`not ready`。

### 日志缓冲与中断目标

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.hwfq: source <S> layer <L> log buffer <指针> entries <n>` | `I` | 这一次上下文里第一次给缓冲 |
| `disp.hwfq: source <S> layer <L> log buffer released (<n> entries were in use)` | `I` | 释放 |
| `disp.hwfq: SetFlipQueueLogBuffer refused: <原因> -> STATUS_SUCCESS (<n> refusals so far)` | `W` | 入参为空 |
| `disp.hwfq: SetFlipQueueLogBuffer refused: source <S> layer <L> entries <n> buffer <指针> -> STATUS_INVALID_PARAMETER (<原因>; sources 0-2, layers 0-2)` | `W` | 越界或指针非空而项数为 0 |
| `disp.hwfq: SetFlipQueueLogBuffer release with source <S> layer <L>: <原因> -> nothing to release, STATUS_SUCCESS (<n> refusals so far)` | `W` | 释放时源号或层号越界 |
| `disp.hwfq: SetFlipQueueLogBuffer refused: <原因> with no display context -> STATUS_SUCCESS (<n> such calls so far)` | `W` | 没有显示上下文而入参为空，拒绝；`<原因>` 固定为 `pArgs is NULL` |
| `disp.hwfq: SetFlipQueueLogBuffer source <S> layer <L> entries <n> buffer <指针>: there is no display context, the buffer is not used -> STATUS_SUCCESS (<n> such calls so far)` | `W` | 没有显示上下文，缓冲不使用；释放与设置都按忽略处理 |
| `disp.hwfq: UpdateFlipQueueLog refused: pArgs NULL -> STATUS_SUCCESS (<n> such calls so far)` | `W` | 入参为空 |
| `disp.hwfq: UpdateFlipQueueLog source <S> layer <L>: the source or layer is out of range -> index 0, STATUS_SUCCESS (<n> such calls so far)` | `W` | 越界 |
| `disp.hwfq: SetInterruptTargetPresentId refused: pArgs NULL -> STATUS_SUCCESS (<n> such calls so far)` | `W` | 入参为空 |
| `disp.hwfq: SetInterruptTargetPresentId source <S> layer <L> target <n>: the source or layer is out of range -> not stored, STATUS_SUCCESS (<n> such calls so far)` | `W` | 越界 |
| `disp.hwfq: source <S> layer <L> has no flip queue log buffer, the entry was dropped (<n> dropped so far; the system provides the buffer before the first flip of the layer)` | `W` | 每层第一次在本设备实例里从没给过缓冲时丢弃：系统没有在这一层的第一笔之前给缓冲 |
| `disp.hwfq: source <S> layer <L> log buffer was released, <n> retired entries dropped (last present id <id>)` | `I` | `<n>` 为 1 时写 `entry`。每层第一次在缓冲被释放之后丢弃（系统交来空指针，或清空时丢弃一支清掉了指针）。停显示时系统先释放缓冲、之后才生效的关平面一笔落在这里，每次重启 GPU 设备每源层 0 各一行（开发板实测）；`<n>` 是写这一行时这一层释放之后丢弃的累计条数 |
| `disp.hwfq: a flip queue DDI was called without a display context (last source <S> layer <L>, <n> such calls so far): the call was answered without touching a queue` | `W` | 没有显示上下文，第一次 |

- 最后一行由其余四个 DDI 写；`SetFlipQueueLogBuffer` 没有显示上下文时另写上面两条中的一条：入参为空写拒绝行，入参不为空写"缓冲不使用"行，释放与设置都按忽略处理。

### 提交与重试

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.hwfq: source <S> layer <L>: a complex flip (planes <n>, first present id <id>) arrived while the plane queue holds <n> item(s); target flip time <t> -> STATUS_RETRY with output flags 0x6 (HwFlipQueueDrainNeeded \| HwFlipQueueDrainAllPlanes), <n> such calls so far` | `I` | 复杂翻页而队列不空，每源第一次 |
| `disp.hwfq: source <S> layer <L>: a simple flip (planes <n>, first present id <id>) arrived while this layer's queue holds <n> item(s) (depth 8); target flip time <t> -> STATUS_RETRY with output flags 0x2 (HwFlipQueueDrainNeeded), <n> such calls so far` | `I` | 简单翻页而该层已满，每源第一次 |

### 统计

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.hwfq: source <S> layer <L>: immediate <n>, queued <n>, replayed <n>, superseded <n>, retry busy <n>, retry full <n>, cancelled <n>, shown <n>, logged cancelled <n>, late <n>, os late <n>, dropped <n>, flushed <n>` | `I` | 每源每层一行；DPC 每 10 秒至多检查一次，十三项有变化才写 |
| `disp hwfq counts: s<源>l<层> <immediate>/<queued>/<replayed>/<superseded>/<retry busy>/<retry full>/<cancelled>/<shown>/<logged cancelled>/<late>/<os late>/<dropped>/<flushed> … (<n> layer(s) omitted, see the periodic lines)` | `I` | 停设备时的合计行。从没用过的层不占位置；一行放不下时省略的层只计数 |

十三项的次序：`immediate`、`queued`、`replayed`、`superseded`、`retry busy`、`retry full`、`cancelled`、`shown`、`logged cancelled`、`late`、`os late`、`dropped`、`flushed`。

### 取消

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.hwfq: <CancelFlips\|CancelQueuedFlips> source <S> cancel #<n>: requested layer mask 0x<位图>, present ids <a>/<b>/<c>, cancelled from <a>/<b>/<c>, <n> item(s) removed, <n> left; latched present ids <a>/<b>/<c>` | `I` | 一次取消的结果行；前 8 次逐条，此后每 256 次一行 |
| `disp.hwfq: <DDI> refused: <原因> -> STATUS_SUCCESS, no present id cancelled (<n> such refusals so far)` | `W` | 入参为空，每类原因第一次 |
| `disp.hwfq: <DDI> source <S> plane count <n> layer <层\|-1> plane <下标\|-1> refused: <原因> -> STATUS_SUCCESS, no present id cancelled (<n> such refusals so far; sources 0-2, layers 0-2, 1-<n> planes)` | `W` | 参数异常，每类原因第一次 |
| `disp.hwfq: cancel log: <n> line(s) were overwritten before the DPC wrote them (<n> so far)` | `W` | 取消日志环被写方超过一圈 |

取消参数异常的原因串：`pArgs is NULL`、`the source id is out of range`、`the plane count is zero or above the plane limit`、`the plane pointer array or one of its entries is NULL`、`the layer index is out of range`。

### 清空

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.hwfq: source <S> queue flushed (<位点>): <n> entries dropped, <n> logged cancelled` | `W` 或 `I` | 清一个源。提交 VidPn 与两个第 1 版入口为 `W`，超时恢复、停机交回与停设备为 `I` |
| `disp.hwfq: source all queue flushed (<位点>): <n> entries dropped, <n> logged cancelled` | `W` 或 `I` | 清全部源 |

位点串：`commit vidpn`、`set scan address (version 1)`、`multiplane overlay (version 1)`、`tdr reset`、`tdr restart`、`stop handback`、`destroy`。

### 上报与保持位

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.irq: source <S> target <T> flip queue log: <n> layer(s) reported as CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3 (write index layer 0 <n>, layer 1 <n>, layer 2 <n>, source present id <id>; report #<n>)` | `I` | 类型 18 的前 8 次 |
| `disp.irq: source <S> target <T>: CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3 not reported (fs field <on\|off>; interrupt target layer 0 <n>, layer 1 <n>, layer 2 <n>, where 0x<64 位> is no target; present id layer 0 <id>, layer 1 <id>, layer 2 <id>); <n> not reported so far, this reason is logged once` | `I` | 帧开始中断关着，或三层的中断目标都是 `UINT64_MAX`，第一次不上报时写 |
| `disp.irq: hardware flip queue hold set: CRTC_VSYNC is off but the flip queue still holds item(s), the frame start (field) interrupts stay enabled until the queue runs empty (IrqEnable 0x<旧> -> 0x<新>, VP<v> INT_EN 0x<写值>, VP<v> INT_EN 0x<写值>, VP<v> INT_EN 0x<写值>)` | `I` | 置保持位 |
| `disp.irq: hardware flip queue hold cleared: <原因> (IrqEnable 0x<旧> -> 0x<新>, VP<v> INT_EN 0x<写值>, VP<v> INT_EN 0x<写值>, VP<v> INT_EN 0x<写值>)` | `I` | 撤保持位；原因为队列空了或设备正在停止 |
| `disp.irq: hardware flip queue hold <set\|cleared> (ControlInterrupt CRTC_VSYNC <enable\|disable>): IrqEnable 0x<旧> -> 0x<新>, <说明>` | `I` | `ControlInterrupt` 改变保持位 |
| `disp.irq: no work item for the hardware flip queue hold bit (allocation failed at device start): a queued flip cannot turn the frame start (field) interrupts on until the next device start; <n> such requests` | `W` | 工作项分配失败，第一次 |

## 计数器

每源每层十三项，次序与统计行相同：

| 计数 | 含义 |
|---|---|
| `immediate` | 立即交本体执行的笔数 |
| `queued` | 入队的笔数 |
| `replayed` | 帧开始时回放的笔数 |
| `superseded` | 被同层更晚的已到时项取代、记成已取消的笔数 |
| `retry busy` | 因本源某层队列不空而返回 `STATUS_RETRY` 的次数（记在那一层） |
| `retry full` | 因该层已满而返回 `STATUS_RETRY` 的次数 |
| `cancelled` | 取消 DDI 取走的笔数 |
| `shown` | 记成已显示的日志条数 |
| `logged cancelled` | 记成已取消的日志条数 |
| `late` | 驱动侧晚：确认的那次帧开始晚于最早可以显示的那一帧半帧以上的笔数。最早可以显示的那一帧取目标之后的第一次帧开始与写入之后的第一次帧开始中较晚的一次 |
| `os late` | 系统交来晚：写入之后的第一次帧开始晚于目标之后的第一次帧开始的笔数，即系统交来时目标所在的那次帧开始已经过去。只记录，不算驱动的错 |
| `dropped` | 没有日志缓冲而丢弃的条数：从没给过缓冲与缓冲已被释放两种合计 |
| `flushed` | 清空丢掉的笔数（含记成已取消的项） |

另有三类累计：取消 DDI 的参数异常按原因分别计数；清空按位点只写一次行、此后只计 `flushed`；取消日志环被盖掉的行数由 `cancel log: … overwritten` 一行给出。

- `late` 与 `os late` 各自成立，一笔可以两项都记：交来晚的一笔，驱动仍应在写入之后的第一次帧开始显示，再晚就是驱动侧晚。
- 两项都不记的已显示笔：没有目标时刻（第 1 版翻页与模式切换）、没有记下写入之后的第一次帧开始，或节拍口的帧长为 0、不在名义帧长的 ±1% 内（按它折出的帧开始没有意义）。

所有源所有层的七项合计（`queued`、`shown`、`late`、`cancelled`、`flushed`、`os late` 与有计数的层数）随时
可经 Escape 0xE0E 读回，`gpudiag ports` 打一行 `hwfq queued …, shown …, late …, cancelled …, flushed …, os late …, <n> layer(s) with counters`。
合计与停设备时的 `disp hwfq counts:` 行同源（同一份每层十三项计数），不读寄存器，因此不为读合计重启
设备；各项各自原子读，取到的不是同一瞬间的一份，只用于观察与判据的相对比较。字段见共享头 `rk3588gpu_wddm.h`。

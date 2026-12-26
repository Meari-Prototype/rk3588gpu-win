# 连接变化的设计

本文件写本驱动按 WDDM 2.2 的连接变化模型上报插拔的设计：开关与取值时机、队列的数据结构与编号规则、两个接口的实现、上报汇口怎样分两路、第一个口上电失败的上报、设置时序的输出怎样填、查询子设备状态保留到什么程度、日志前缀，以及本驱动的队列与系统自己的队列不同之处。系统侧的事实与地址见 [dxgkrnl 的连接变化模型](../../../external/dxgkrnl/connection-change.md)。

## 概述

驱动的连接变化队列取代"子设备状态"作为插拔的正式上报通道。三个目标都是静态目标，队列里只会出现显示器类（`MonitorStatusConnected`、`MonitorStatusDisconnected`）与链路配置类（`LinkConfigurationStarted`、`Failed`、`Succeeded`）两组状态；目标类（接上、加入）不由本驱动产生。

开关取值与 `SetTimings` 同一时机（`DriverEntry`），缺省挂。开关为 0 或 `SetTimings` 不挂时两个接口都不挂，全部上报回到 `DxgkCbIndicateChildStatus`，行为与改动前逐项相同。

## 开关与挂接条件

| 项 | 内容 |
|---|---|
| 注册表值 | `Parameters\ConnChange`，位置与 `SetTimings` 相同 |
| 取值时机 | `DriverEntry` 里与 `SetTimings` 同一次读注册表，由 `RkgDispConnChangeWantedAtLoad` 记进上下文；之后不再读 |
| 缺省 | 1（挂） |
| 挂接条件 | 取值为非 0，且 `SetTimings` 的挂接结论为挂 |
| `SetTimings` 不挂时 | `ConnChange` 按 0 处理，启动日志写一行说明原因 |
| 生效点 | DDI 表在 `DxgkInitialize` 之前定，两个槽位 `DxgkDdiQueryConnectionChange` 与 `DxgkDdiDisplayDetectControl` 一起填或一起留空 |

- 与 `SetTimings` 联动的理由：`TargetState` 只存在于 `DxgkDdiSetTimingsFromVidPn` 的输出里，没有 `SetTimings` 就没有设置时序这一路的上报；两个接口与 `SetTimings` 都在同一个 DDI 级别上，一起关省掉一种"只挂一半"的组合。
- 系统本身不要求这种联动：系统只要求两个连接变化槽位都非空，不检查 `DxgkDdiSetTimingsFromVidPn`，也不检查 WDDM 版本之外的任何条件（依据见[系统按哪一位改用驱动实现](../../../external/dxgkrnl/connection-change.md#系统按哪一位改用驱动实现)）。联动是本项目为了让"关掉一路就整块回到改动前"而加的约束。
- 缺省取 1 的理由：与 `SetTimings` 缺省挂同一做法，回退只需改一项注册表值。

## 队列

### 数据结构

| 项 | 内容 |
|---|---|
| 条目 | 一条 `DXGK_CONNECTION_CHANGE`：64 位编号、目标号（24 位）、状态（4 位）、保留（4 位）、接口类型（32 位）`[SDK: d3dkmddi.h:9012-9033]` |
| 纯函数段的结构 | `driver/dispout_calc.c`／`dispout_calc.h` 里不含内核头，用本项目自己的同形结构，字段与位宽照 SDK |
| 大小核对 | `C_ASSERT` 核对镜像结构的 16 字节大小、编号的偏移、接口类型的偏移与宽度（位域取不到偏移，用接口类型的偏移反过来核对那一个 32 位字），放在含内核头的一侧（`driver/dispout.h`）；SDK 的 `DXGK_CONNECTION_CHANGE` 本身 24 字节，不在断言之列 |
| 队列状态 | `driver/dispout_state.h` 里的队列结构（`RKG_DISP` 的 `ConnChg` 子结构）：容量 8 的数组、入队序号、待取计数 |
| 每目标记录 | 每个目标两项：最后给出的显示器状态与其编号、最后给出的链路状态与其编号 |

### 编号

- 每个适配器一个 64 位计数，从 1 起，每给出一条变化加 1；显示器类与链路配置类共用这一个计数。
- 系统不读也不校验编号：取变化时只读状态与目标号，没有与前一次比较的代码（依据见[系统怎样把队列取空](../../../external/dxgkrnl/connection-change.md#系统怎样把队列取空)）。"全适配器唯一、单调递增、按编号最小先给"三条都由驱动自己保证：本驱动的计数器保证唯一与单调，出队按编号最小保证顺序。
- 系统自己的队列用一个**全局**（跨适配器）计数器 `DxgkIncrementGlobalConnectionChangeId`；本驱动每适配器一个即可，因为系统不比对，不同适配器之间的编号重复不影响任何判断。

### 入队与合并

- 同一目标、同一类（显示器类或链路配置类）最多留一条待取条目：已有待取条目时删去旧的，新条目取新编号排到队尾。取走的条目不参与合并。
- 容量 8：三个目标两类共 6 条，留两条余量。
- 入队失败只在参数非法时出现：目标号越界、状态不在两类之内。回拒绝码并写一行原因（对象、字段与取值）。
- 理由：系统按编号最小取最老的一条，同一目标同一类只关心最新状态；不合并时快速插拔会让队列无界增长。系统自己的队列是不合并、无上限的尾插，本驱动在这两点上不同，见"与系统的队列不同之处"。

### 出队

- 取编号最小的待取条目并从队列删去；队列空时回"没有变化"。
- `DxgkDdiQueryConnectionChange` 在队列空时回 `STATUS_ALREADY_COMPLETE`，这是系统停止取队列的唯一正常返回码（依据见[系统怎样把队列取空](../../../external/dxgkrnl/connection-change.md#系统怎样把队列取空)）。

### 加锁与上下文

- 队列与每目标记录放在一把叶级自旋锁 `Disp->ConnChg.CchgLock` 下，锁内只做纯函数的入队与出队。
- 锁内不调系统回调、不取别的锁、不写日志；日志在放锁后写。
- 可以持 `Disp->Lock` 时取 `CchgLock`（叶级），持 `CchgLock` 时不得取 `Disp->Lock`。
- `DxgkCbIndicateConnectorChange` 只在放锁之后调用；它自己可以从 DISPATCH_LEVEL 调，也会把自己排到系统工作项上，查询总在 PASSIVE（依据见[通知回调](../../../external/dxgkrnl/connection-change.md#通知回调-dxgkcbindicateconnectorchange)）。

## 两个接口

### DxgkDdiQueryConnectionChange

- PASSIVE 级（`[SDK: d3dkmddi.h:9411-9418]`）。
- 参数为空回 `STATUS_INVALID_PARAMETER`。
- 出队一条，拷进 `pQueryConnectionChange->ConnectionChange`；`Usb4MonitorInfo` 清零。
- 每取出一条上报一行 `I disp.cchg: query: id <n> target <t> status <名称>(<值>) type <接口类型>; <剩余> left`。
- 队列空时写一行 `D`；同一次通知之后的连续空查询只写第一行，避免刷屏。
- 不比较编号、不做任何纠正：队列是唯一的真相。

### DxgkDdiDisplayDetectControl

PASSIVE 级（`[SDK: d3dkmddi.h:9389-9396]`）。判定次序：

| 顺序 | 条件 | 做法 |
|---|---|---|
| 1 | 参数为空，或 `Type` 不在 1～4 | 回 `STATUS_INVALID_PARAMETER`，写一行原因（类型值） |
| 2 | `ENABLEHPD` | 置"通知已开"；对 `RkgDispQueryChildRelations` 报过的每个目标，按当前连接态入队一条显示器状态：首次启用时每个目标都入队，之后的启用只入队与"最后给出的显示器状态"不同的目标；关闭期间记下的待报状态随待报位一起保存，该目标的待报位已置时用它补报（锁外采样可能落后于一次刚发生的翻转）；有入队就在返回前调 `DxgkCbIndicateConnectorChange`；回 `STATUS_SUCCESS` |
| 3 | `DISABLEHPD` | 清"通知已开"；队列不动，已入队的变化照样等下一次查询取走；回 `STATUS_SUCCESS` |
| 4 | `POLLONE`、`POLLALL` | 通知没开时回 `STATUS_INVALID_PARAMETER`；`POLLONE` 的目标号不是报过的目标时同样回 `STATUS_INVALID_PARAMETER`；否则置轮询请求、唤醒热插拔线程，不等结果，回 `STATUS_SUCCESS` |
| 5 | 每次调用 | 写一行 `I disp.cchg: detect control: type <名称>(<值>) target <t> non-destructive <0|1> -> 0x<状态>[, <n> change(s) queued]` |

- 首次启用时每个目标都入队：系统在这一步要求"固件点亮的显示器在返回前报出去"，而开机后第一次启用时队列是空的，不补报系统就不知道第一个口接着显示器（`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_displaydetectcontroltype.md:69]`）。
- 关闭期间的上报不入队：`DISABLEHPD` 期间 `RkgDispHpdIndicate` 只记"有待报"与该条的状态，下一次 `ENABLEHPD` 按上面的补齐；这与"关闭期间不发新通知、启用时补报"一致，也允许已经入队的变化被取走（`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_displaydetectcontroltype.md:73]`）。
- 关闭期间的状态随待报位一起记下，补报时优先于锁外的采样值：`ENABLEHPD` 在锁外读完连接态之后、取到 `CchgLock` 之前，热插拔线程可能正好完成一次翻转；那一路因为通知还关着只置了待报位，若启用时按翻转前的采样值处理，这次翻转就永远不上报。要报的状态由纯函数 `RkgDispCalcCchgEnablePick` 给出（待报位已置取待报状态，否则取采样值），处理完把该目标的待报位清掉。
- 轮询不等结果：唤醒热插拔线程立即采样一次（不等 250 ms），去抖照旧；`NonDestructiveOnly` 不改变做法，本驱动的采样只读 GRF 的 HPD 位，不破坏画面（`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_displaydetectcontrol.md:68-70]`）。
- 唤醒用新事件 `HpdPollEvent`，加进 `RkgDispHpdThread` 现有的等待数组，不另起线程。
- 被轮询唤醒的那一拍，三个来源（两个 HDMI 口与目标 2）都采完之后写一行核对 `poll: sampled on request`：采样后的连接态、最后给系统的显示器状态与两者不同的目标（纯函数 `RkgDispCalcCchgPollDiff`）。这一行只记录，不补报：去抖未满的翻转随后照常经上报汇口给出。显示设置里的"检测"按钮落到 `POLLALL`（见 [testing.md](testing.md#显示设置里的检测按钮)），开发板判据靠这一行确认请求走到了热插拔线程、驱动与系统看到的连接态一致。

## 上报汇口

`RkgDispHpdIndicate` 的签名不变，接口挂着时改为走队列：

| 顺序 | 内容 |
|---|---|
| 1 | 由子设备连接态与"已接上"字段组成显示器状态：状态翻转后为接上取 `MonitorStatusConnected`，为断开取 `MonitorStatusDisconnected`；接口类型取 `RkgDispQueryChildRelations` 上报给该目标 UID 的子设备类型 |
| 2 | "通知已开"为 0 时只记下"有待报"，不入队，回 `TRUE`；等下一次 `ENABLEHPD` 补报 |
| 3 | 与该目标"最后给出的显示器状态"相同时不入队 |
| 4 | 入队；放锁后调 `DxgkCbIndicateConnectorChange`；回调失败写 `W` 并回 `FALSE`，与现在一样计入 `HpdNotifies` |

- 接口没挂时走现有的 `DxgkCbIndicateChildStatus`，一行不改。
- 现有调用方一律不改：第一个口的插拔、第二个口的插拔、目标 2（DP）、子设备电源请求、第一个口上电失败的延迟上报。这几处都是"状态真的翻转"才上报，翻转后的状态与"最后给出的"必然不同，不需要额外的"必须重报"标记；`RkgDispHpdIndicate` 因此不增加参数，第 3 条的判据只看状态是否相同。
- 系统在驱动接管之后不再调 `DxgkDdiQueryChildStatus`（依据见[驱动接管之后还调不调查询子设备状态](../../../external/dxgkrnl/connection-change.md#驱动接管之后还调不调查询子设备状态)），上报汇口是唯一的入口，没有第二条路会把状态送给系统。

## 第一个口上电失败的上报

- 保留延迟上报：两次上电失败后不在 `DxgkDdiSetTimingsFromVidPn` 的调用栈里上报，由热插拔线程或延迟事件在 DDI 之外调 `RkgDispHpdIndicate`。
- 上报这一步经上报汇口进队列；接口没挂时仍走 `DxgkCbIndicateChildStatus`。
- 理由：这条路径已在开发板上通过；连接变化模型允许从任意 PASSIVE 上下文入队，改报"设置时序的输出里带一条连接变化"要改失败处置的时序与锁，收益只是早一次通知。系统侧也不需要在同一次设置时序调用里看到这条变化（依据见[设置时序输出里的 ConnectionStatusChanges](../../../external/dxgkrnl/connection-change.md#设置时序输出里的-connectionstatuschanges)）。

## 设置时序的目标状态

每条路径的链路状态仍按现有规则算（`RkgDispCalcSetTimingLinkStatus` 给 `0xE` 或 `0xD`）。接口挂着时：

| 项 | 内容 |
|---|---|
| `ConnectionChangeId` | 该目标"最后给出的链路状态"存在且状态相同：抄那一条的编号；否则用队列的同一个计数器取一个新编号，并记进"最后给出的链路状态" |
| `ConnectionStatus` | 本次计算出的 `0xE` 或 `0xD`，不改写别的值 |
| `ConnectionStatusChanges` | 恒 0 |
| 链路状态入队 | 不入队 |

- 这样填与系统对 `TargetState` 的校验一致：状态取自 `0xC`～`0xE`、编号非零、状态未变时编号与上一次相同（依据见 [vidpn-modes.md 的 TargetState 与 ConnectionChangeId](../../../external/dxgkrnl/vidpn-modes.md#targetstate-与-connectionchangeid)）。
- 不入队、`ConnectionStatusChanges` 恒 0 的理由：系统在整体结果里读到这一位为 1 时**不会**去取队列，唯一的动作是在驱动同时报 `0xD` 的情况下把这条路径改成不活动、`IgnoreConnectivity`，再调一次 `DxgkDdiSetTimingsFromVidPn`（依据见[设置时序输出里的 ConnectionStatusChanges](../../../external/dxgkrnl/connection-change.md#设置时序输出里的-connectionstatuschanges)）。置 1 没有收益，报 `0xD` 时还多一次链路动作，因此不用这一位；链路状态只体现在每条路径的输出里，由系统自己拿去更新路径状态。
- 队列里因此只有显示器类的条目，"链接配置类"这一组只在每目标记录里出现，供下一次同一路径复用编号。
- 接口没挂时照旧：编号是常量 1，`ConnectionStatusChanges` 清 0。

## 查询子设备状态

- 保留 `DxgkDdiQueryChildStatus`，回答口径不变（三个来源给出当前连接态）。
- 依据：系统在驱动实现连接变化接口之后不再调它，但在 `DxgkDdiQueryChildRelations` 建子设备表、以及本驱动回退到子设备状态模型之后仍要用；保留它不影响连接变化模型（依据见[驱动接管之后还调不调查询子设备状态](../../../external/dxgkrnl/connection-change.md#驱动接管之后还调不调查询子设备状态)）。
- 两张表的内容要一致：`RkgDispQueryChildRelations` 报的子设备类型就是队列里显示器状态的接口类型来源；报过的目标集合就是 `ENABLEHPD` 遍历的集合。

## 日志

| 行 | 级别 | 内容 |
|---|---|---|
| `disp.cchg: queued id <n> target <t> status <名称>(<值>) from <来源>; <n> pending` | `I` | 每次入队一行；来源写调用方（`hotplug`、`port0 power-on failure`、`port1 mode change failure`、`child power`、`dp target`、`enable hpd`） |
| `disp.cchg: query: id <n> target <t> status <名称>(<值>) type <接口类型>; <剩余> left` | `I` | 每次取走一行 |
| `disp.cchg: query: empty` | `D` | 队列空时一行，同一次通知后只写一次 |
| `disp.cchg: detect control: type <名称>(<值>) target <t> non-destructive <0|1> -> 0x<状态>[, <n> change(s) queued]` | `I` | 每次探测控制一行 |
| `disp.cchg: poll: sampled on request: ...; <n> target(s) differ (0x<位图>)` | `I` | 被轮询唤醒的那一拍采完之后一行；字段见 [reference.md](reference.md) |
| `disp.cchg: reject: ...` | `W` | 拒绝的参数与原因，同一原因只写第一次，之后计数 |
| `disp.cchg: notifications off: ...`、`... kept as pending ...`、`... is the same as the last queued display state ...` | `I`／`D` | 关通知、关闭期间的上报、与最后入队的状态相同而不报；全表见 [reference.md](reference.md) |

- 前缀 `disp.cchg:`，定义照现有 `RKG_DISP_LOG_HPD` 一类加在 `driver/dispout.h`。
- 启动时另有一行写取值、来源与挂没挂，照 `SetTimings` 那两行（取值、来源）的写法。
- 来源只有上表这六种：链路配置类不入队（只在每目标的记录里），没有 `set timings` 这一种来源。

## 与系统的队列不同之处

| 项 | 系统自己的队列（`DpiFdo*`） | 本驱动 | 理由 |
|---|---|---|---|
| 编号来源 | 一个全局（跨适配器）64 位计数器 | 每适配器一个 64 位计数器，从 1 起 | 系统不读编号，不需要全局唯一 |
| 同一目标多次变化 | 不合并，每次都尾插 | 同一目标同一类只留最新一条 | 同一目标只关心最新状态；不合并时快速插拔会让队列无界增长 |
| 容量 | 不限，按需分配 | 固定 8 条 | 目标与类别都固定，8 条足够；避免在插拔路径上分配内存 |
| 接口类型 | 固定写 `D3DKMDT_VOT_UNINITIALIZED` | 取 `RkgDispQueryChildRelations` 上报给该目标的子设备类型 | 驱动知道自己挂的是 HDMI 还是 DP；系统自己转换时不知道 |
| `ENABLEHPD` | 只把积压的条目通知出去，不查子设备状态 | 首次启用时把每个目标的当前状态入队并通知 | 系统只有收到过上报才有积压；驱动能直接读 HPD 位，按规范补报固件点亮的显示器 |
| 断开上报 | 子设备状态上报里只有"接上"一类被转成变化，断开由系统随后的子设备状态查询与 PnP 处理完成 | 断开也由驱动入队（`MonitorStatusDisconnected`） | 断开在连接变化模型里是正式的一条变化；系统不转换断开，驱动不入队就没有别的通道 |
| 链路配置类状态 | 只出现在设置时序的输出里，不入队 | 同样只在输出里，只借用编号 | 系统不按整体结果的这一位取队列 |
| 上报通道 | 子设备状态上报被系统转成变化 | 驱动自己入队，同时保留 `DxgkCbIndicateChildStatus` 作为开关关掉时的路 | 两条路同时活跃会让同一插拔出现两条变化；开关保证只有一条在用 |
| 查询中的通知 | 用系统上下文里一个标志字的两位协调"有待报/查询中" | 用"通知已开"加待取计数协调；入队后立即通知 | 本驱动不需要"查询期间到达的通知再走一轮"的语义，队列里待取的条目本身就是幂等的 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 队列做纯函数 | 入队、出队、合并都不引用内核头，放在 `dispout_calc.c`，主机单测能按真实输入运行最坏顺序 | 队列写在热插拔线程里，只能在板上验证 | `RkgDispCalcCchgPush` 等纯函数与 `DSP-MON connector change queue` 一组 |
| 只有显示器类入队 | 链路配置类在系统侧没有消费者，入队只会多出无人取走的条目 | 两类都入队 | 连接变化的消费者只取显示器类 |
| 不改现有调用方 | 上报汇口是唯一入口，五个调用方不需要知道走哪条路 | 每个调用方各判一次开关 | 上报汇口的现有签名 |
| 开关缺省挂、与 `SetTimings` 联动 | 回退只需改一项注册表值，回退后逐项等于改动前 | 只设独立开关，不与 `SetTimings` 联动 | `Parameters\ConnChange` 与 `SetTimings` |

## 实现

### 状态与锁

| 项 | 内容 |
|---|---|
| 队列 | `RKG_DISP` 的 `ConnChg.Cchg`（`RKG_DISP_CCHG_QUEUE`：条目数组、待取计数、下一个编号、每目标两类的最后状态与编号） |
| 锁 | `CchgLock`，叶级 `KSPIN_LOCK`，与 `Port0DiscLock` 同一写法在 `RkgDispCreate` 里初始化 |
| 开关 | `CchgHooked`（启动时由 `ddi.c` 的结论写进 `RKG_DISP`，之后只读）、`CchgHpdOn`（系统的通知开关）、`CchgPendingMask`（关闭期间有待报的目标位）、`CchgPendingStatus[]`（同号的待报状态，与待报位同在 `CchgLock` 下读写） |
| 轮询 | `CchgPollReq` 与事件 `HpdPollEvent`（`NotificationEvent`，`RkgDispCreate` 初始化、`RkgDispHpdStart` 清一次） |
| 停止 | `CchgStopped`：`RkgDispHpdStop` 置 1（早退之前，没起过线程也落），`RkgDispHpdStart` 清回 0 |
| 日志去重 | `CchgEmptyLogged`（空查询只写一次）、`CchgRejectSeen` 与 `CchgRejectCount[]`（同一原因只写第一次，之后只加计数；入队结果码与探测控制的原因各有槽位）、`CchgNoCbSeen`（回调为空只写一行 E）、`CchgIndicateFails` |

- 锁序：可以持 `Disp->Lock` 或 `PowerReqLock` 时取 `CchgLock`；持 `CchgLock` 时不取任何别的锁、不调系统回调、不写日志。入队、出队、每目标记录都在锁内，日志与 `DxgkCbIndicateConnectorChange` 都在放锁之后。
- 出队不改每目标记录：设置时序的输出回填时按它复用链路状态的编号。

### 两个接口

- 两个 DDI 的原型用 SDK 的 `DXGKDDI_QUERYCONNECTIONCHANGE` 与 `DXGKDDI_DISPLAYDETECTCONTROL`；`ddi.c` 在显示段里按一个结论同时填两个槽位。
- 队列条目与 SDK 的 `DXGK_CONNECTION_CHANGE` 的前 16 字节逐字段同偏移，`dispout.h` 用 `C_ASSERT` 核对大小、编号的偏移、接口类型的偏移与类型宽度。SDK 的枚举名只在 C++ 下展开，内核是 C，状态值按头文件的数值核对（`0x8`、`0xA`、`0xC`～`0xE`）。
- 出队在锁内完成，拷贝在锁外：`ConnectionChange` 整块清零之后逐字段填（编号、目标号、状态、接口类型），WDDM 3.0 起 `Usb4MonitorInfo` 也清零。
- 空查询的去重按"轮"算：每次入队成功清 `CchgEmptyLogged`，空查询时第一行之后置 1。
- 探测控制的补报在锁外读当前连接态（与 `DxgkDdiQueryChildStatus` 同一口径的三个来源：第一个口的 `RkgDispPort0Connected`、目标 1 与目标 2 的 `Tgt[].Connected`），再在锁内先按待报位取状态（待报位已置取关闭期间记下的待报状态，否则取采样值，`RkgDispCalcCchgEnablePick`）、按每目标的最后一条判断要不要入队与入队；入队过就调一次通知回调，不逐条调。
- 轮询请求只置位并唤醒线程：热插拔线程的等待数组从三个对象加到四个（停止、连接器唤醒、第一个口延迟断开、轮询），对象个数用 `RKG_DISP_HPD_WAIT_OBJECTS`（4）表示，`C_ASSERT` 核对它不超过 `MAXIMUM_WAIT_OBJECTS`（64，`KeWaitForMultipleObjects` 的上限）。等待对象超过 `THREAD_WAIT_OBJECTS`（3，每个线程内置的等待块数）时，调用者必须在最后一个参数 `WaitBlockArray` 给出自己的等待块数组，传 `NULL` 内核以 `MAXIMUM_WAIT_OBJECTS_EXCEEDED`（0xC）蓝屏（开发板实测：0xC，四个参数均为 0）[SDK: km/wdm.h:22718] [SDK: km/wdm.h:23576]。因此等待块数组 `HpdWaitBlocks[RKG_DISP_HPD_WAIT_OBJECTS]` 放在 `RKG_DISP`（非分页池）里，只给热插拔线程这一次等待使用，`C_ASSERT` 核对它与等待对象数组等长。线程被轮询唤醒时清事件与请求，这一拍仍然走完采样与处置，去抖不变；拍末（目标 2 的一段之后）写一行核对，连接态取 `ENABLEHPD` 补报用的同一个函数（`RkgDispHpdCchgConnectedMask`），比对在 `CchgLock` 下、日志在放锁之后。

### 上报汇口与调用方

- `RkgDispHpdIndicate` 在入口判 `CchgHooked`：挂着走 `RkgDispHpdIndicateCchg`，没挂时走原来的 `DxgkCbIndicateChildStatus` 那一段，一行不改。原来那一段多了一个 `Dev`／`Disp` 为空的防御返回，以及接口没挂时清掉来源提示的一行。
- 五个调用方都不持 `Disp->Lock`：第一个口的拔掉与上电失败（`RkgDispHpdReportPort0Disconnect`）、第二个口的翻转（`RkgDispHpdChange`）、被忽略的脉冲之后的 EDID 变化（`RkgDispHpdEdidRecheck`）、链路重建失败（`RkgDispHpdScdcWatch`）、第二个口换模式全部失败之后的待报断开（`RkgDispHpdPort1PendingDisc`）都在放锁之后调；目标 2 的接上与断开（`RkgDispDpConnect`、`RkgDispDpDisconnect`）与换模式失败（`RkgDispDpSetMode`）也在放锁之后调；子设备电源请求那一路（`RkgDispChildReportConnection`）在 `Disp->Lock` 之外调，但它所在的 `RkgDispPortPowerRequest` 整次请求持 `PowerReqLock`。
- `PowerReqLock` 是这一路唯一在调上报时还持有的驱动锁，与改动前调 `DxgkCbIndicateChildStatus` 时完全相同：进的是同一段 PASSIVE 代码，两把回调都只置位并排一个系统工作项，不等待、不回调驱动。因此"放锁后调回调"（放 `CchgLock`）在每一条路上都成立；`DxgkCbIndicateConnectorChange` 没有在持 `CchgLock` 或 `Disp->Lock` 时调过。
- 来源：汇口的签名不变，来源按调用处的上下文给。第一个口的拔掉与上电失败、第二个口换模式全部失败之后的待报断开在调用之前写下一个单指针提示（汇口取走并清掉，接口没挂时也清），子设备电源请求按 `PowerDdiInFlight` 非 0 认，目标 2 按子设备号认，其余算热插拔线程。

### 停止与回退

- `RkgDispHpdStop` 之后不再入队（`CchgStopped`），队列里没取走的条目随适配器一起丢弃；系统重启适配器时会再调 `ENABLEHPD`，按当前连接态补报。`RkgDispHpdStart` 把 `CchgStopped` 与轮询请求清回，同一次适配器重启之后队列仍然工作。
- 回退到改动前：`Parameters\ConnChange` 写 0（或 `SetTimings` 写 0）后重载驱动。两个槽位都回到 NULL，`RkgDispHpdIndicate` 走子设备状态回调，设置时序的输出与编号回到改动前的常量，队列一次都不用。

### 单测组

主机单测在 `test/hosttest_disp.c` 的 "DSP-MON connector change queue" 一组（21 条），输入按开发板实测的三个目标连接态、`PortMask` 0x7 与模拟拔掉的次序输入，见 [testing.md](testing.md)。

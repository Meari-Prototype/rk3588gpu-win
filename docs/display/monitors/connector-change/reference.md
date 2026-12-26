# 连接变化的参考

本文件写两个入口、开关、日志行全表与状态名表。设计与系统侧的事实见 [design.md](design.md) 与 [dxgkrnl 的连接变化模型](../../../external/dxgkrnl/connection-change.md)。

## 入口

| 入口 | 原型位置 | 说明 |
|---|---|---|
| `RkgDispQueryConnectionChange` | `driver/dispout.h` 的连接变化一节 | `DxgkDdiQueryConnectionChange`。把编号最小的待取条目拷进 `pQueryConnectionChange->ConnectionChange`，`Usb4MonitorInfo` 清零；队列空时回 `STATUS_ALREADY_COMPLETE`；参数为空回 `STATUS_INVALID_PARAMETER`。PASSIVE |
| `RkgDispDisplayDetectControl` | 同上 | `DxgkDdiDisplayDetectControl`。`ENABLEHPD` 打开通知并按当前连接态补报（关闭期间记下的待报状态优先于锁外采样值）、`DISABLEHPD` 关通知不动队列、`POLLONE` 与 `POLLALL` 置轮询请求并唤醒热插拔线程；类型不在 1～4、通知没开时的轮询、`POLLONE` 的目标不是报过的目标都回 `STATUS_INVALID_PARAMETER`。PASSIVE |
| `RkgDispHpdIndicate` | 同上 | 上报汇口，签名不变。接口挂着时走队列（组显示器状态、判"通知已开"与"状态是否相同"、入队、放锁后调 `DxgkCbIndicateConnectorChange`）；没挂时走 `DxgkCbIndicateChildStatus` |
| `RkgDispConnChangeWantedAtLoad` | `driver/dispout.h` 的连接变化一节 | `DriverEntry` 读 `Parameters\ConnChange`，取值记下并返回；PASSIVE，只读注册表 |
| `RkgDispConnChangeSetHooked` | 同上 | `ddi.c` 写下两个槽位挂不挂的结论（只写一次，之后只读） |
| `RkgDispConnChangeHooked` | 同上 | 挂不挂；`RkgDispCreate` 抄进 `RkgDispHpdIndicate` 判的那一格 |
| `RkgDispCalcConnChangeHook` | `driver/dispout_calc_decls.h` | 开关取值与 `SetTimings` 的挂接结论合成"挂不挂"：两个都非 0 才回 1；纯函数 |
| `RkgDispCalcCchgInit` | 同上 | 队列清零、编号从 1 起、每目标记录清成"没有入过队"；纯函数 |
| `RkgDispCalcCchgPush` | 同上 | 入队一条：校验目标与状态、合并同目标同类、给编号、写每目标记录；回结果码，`*OutId` 给编号；纯函数 |
| `RkgDispCalcCchgPop` | 同上 | 取编号最小的一条并删去；队列空回 0；纯函数 |
| `RkgDispCalcCchgLast` | 同上 | 某目标某一类最后入队的条目（出队不改它）；回 1 = 有记录；纯函数 |
| `RkgDispCalcCchgNeedsQueue` | 同上 | 这一条状态要不要入队：没报过的一律报，与最后一条相同的不报；纯函数 |
| `RkgDispCalcCchgMonStatus` | 同上 | 连接态换成显示器状态：非 0 是 `10`（接上），0 是 `8`（断开）；纯函数 |
| `RkgDispCalcCchgLinkType` | 同上 | 子设备 UID 换成接口类型：UID 0、1 是 `5`（HDMI），UID 2 是 `10`（DisplayPort 外部），越界回 0；纯函数 |
| `RkgDispCalcCchgDetect` | 同上 | 探测控制的判定次序与动作码、拒绝原因；回 0 = 成功，1 = 参数无效；纯函数 |
| `RkgDispCalcCchgIndicate` | 同上 | 上报汇口的动作：没挂、只记待报、状态相同、入队；纯函数 |
| `RkgDispCalcCchgEnablePick` | 同上 | `ENABLEHPD` 时一个目标要补报的状态：待报位已置取关闭期间记下的待报状态（比锁外采样新），否则取采样值；纯函数 |
| `RkgDispCalcCchgPollDiff` | 同上 | 系统要求轮询之后那一拍的核对：报过的目标里，采样后的连接态与最后给出的显示器状态不同（或从没给出过）的位；`*OutGivenOn` 写最后给出的是"接上"的位。只供日志；纯函数 |
| `RkgDispCalcCchgStatusName` | 同上 | 状态值的名字（见下面状态名表） |
| `RkgDispCalcCchgDetectTypeName` | 同上 | 探测控制类型的名字：`UNINITIALIZED`、`POLLONE`、`POLLALL`、`ENABLEHPD`、`DISABLEHPD`、`unknown` |
| `RkgDispCalcCchgDetectWhyName` | 同上 | 探测控制被拒的原因（一句英文说明） |

- 两个 DDI 的原型用 SDK 的 `DXGKDDI_QUERYCONNECTIONCHANGE` 与 `DXGKDDI_DISPLAYDETECTCONTROL` 声明；`driver/ddi.c` 在 `DxgkInitialize` 之前把两个槽位一起填或一起留空。
- 队列条目与 SDK 的 `DXGK_CONNECTION_CHANGE` 的前 16 字节逐字段同偏移，`driver/dispout.h` 用 `C_ASSERT` 核对（位域取不到偏移，用接口类型的偏移 12 反过来核对那一个 32 位字）。

## 开关

| 开关 | 取值 | 缺省 | 生效 | 影响 |
|---|---|---|---|---|
| `ConnChange` | 0 / 1（非 0 按 1） | 1 | 驱动加载时 | 1 且 `SetTimings` 挂着：`DxgkDdiQueryConnectionChange` 与 `DxgkDdiDisplayDetectControl` 两个槽位都挂；0 或 `SetTimings` 为 0：两个槽位都留空 |
| `SetTimings` | 0 / 1（非 0 按 1） | 1 | 驱动加载时 | 不挂时 `ConnChange` 按 0 处理，启动日志另写一行原因 |

- 位置：服务键的 `Parameters` 下，与其余显示开关同处。键打不开或类型不是 `REG_DWORD` 时取缺省并写一行 `W`。
- 改开关之后要重载驱动；运行期不再读注册表。
- 挂接条件的合成是纯函数 `RkgDispCalcConnChangeHook`，与 `SetTimings` 的挂接判定同处一行。

## 日志行 `disp.cchg:`

| 行 | 级别 | 内容 |
|---|---|---|
| `queued id <n> target <t> status <名称>(<值>) from <来源>; <n> pending` | `I` | 每入队一条一行。来源是 `hotplug`、`port0 power-on failure`、`port1 mode change failure`、`child power`、`dp target` 或 `enable hpd`（见下面"来源") |
| `query: id <n> target <t> status <名称>(<值>) type <接口类型>; <n> left` | `I` | 每出队一条一行，`<n> left` 是出队之后的待取条数 |
| `query: empty` | `D` | 队列空。同一次通知之后的连续空查询只写第一行（新的条目入队之后重新允许写） |
| `query: rejected: <原因>` | `W` | `pQueryConnectionChange` 为空，或显示上下文没建起来 |
| `detect control: type <名称>(<值>) target <t> non-destructive <0\|1> -> 0x<状态>[, <n> change(s) queued]` | `I` | 每次调用一行，`0x<状态>` 是回给系统的状态码；“没有轮询线程”时后面另加一句说明 |
| `notifications off: later reports are kept as pending until the next ENABLEHPD, the <n> queued change(s) still wait for a query` | `I` | `DISABLEHPD` |
| `poll: sampled on request: connected 0x<位图> of reported 0x<位图>, given to the system as connected 0x<位图>; <n> target(s) differ (0x<位图>)` | `I` | 热插拔线程被 `POLLONE`／`POLLALL` 唤醒的那一拍，三个来源都采完之后写一行：采样后接着的目标、报过的目标（`PortMask`）、最后给系统的是"接上"的目标，以及采样与最后给出的不同（或从没给出过）的目标。不同的目标不在这里补报：去抖未满时由上报汇口随后给出，通知关着时等下一次 `ENABLEHPD`。显示设置里的"检测"按钮走这一路（见 [testing.md](testing.md#显示设置里的检测按钮)） |
| `child <n> connected <v> from <来源> while the notifications are off: kept as pending (mask 0x<位图>), reported at the next ENABLEHPD` | `I` | 通知关着时的一次上报：只记下有待报 |
| `child <n> connected <v> is the same as the last queued display state (<名称>(<值>), id <n>): not queued` | `D` | 与最后入队的显示器状态相同：不入队 |
| `reject: <来源>: connection change target <t> status <名称>(<值>) is not queued (targets are 0 to 2, statuses are 0x8 to 0xA and 0xC to 0xE; <n> of this kind so far)` | `W` | 入队被拒。同一原因只写第一次，之后只加计数 |
| `detect control: reject: <原因>: type <名称>(<值>), target <t>, non-destructive <0\|1>, the reported targets 0x<位图>, notifications <were on\|were off> (<n> of this kind so far)` | `W` | 探测控制被拒。同一原因只写第一次，之后只加计数 |
| `DxgkCbIndicateConnectorChange(<批次>) failed 0x<状态> after a change was queued (<n> failure(s)): the change stays in the queue for the next query` | `W` | 通知回调失败；批次是 `child <n>` 或 `enable hpd` |
| `cannot report child <n> connected <v> from <来源>: DxgkCbIndicateConnectorChange is NULL, ...: the report is dropped` | `E` | 回调槽位或设备句柄为空（只写一次） |

- 启动日志用 `disp:` 前缀：`disp: Parameters\ConnChange <取值> (<registry|default>): DxgkDdiQueryConnectionChange and DxgkDdiDisplayDetectControl are hooked (...)` 或 `... are not hooked, plug reports go through DxgkCbIndicateChildStatus`；`ConnChange` 写了非 0 而 `SetTimings` 不挂时另写 `disp: Parameters\ConnChange <取值> is treated as 0: ...`。
- 来源的判定：汇口的签名不变、五个调用方一行不改，来源按调用处的上下文给——本模块自己的第一个口拔出与上电失败的上报、第二个口换模式全部失败之后的待报断开在调用之前写下提示，子设备电源请求那一路按 `PowerDdiInFlight` 非 0 认，目标 2 按子设备号认，其余是热插拔线程。链路配置类只在设置时序的输出里，不入队，因此没有 `set timings` 这一种。
- 入队的行在放锁之后写：`CchgLock` 里不写日志、不调系统回调。

## 状态名表

| 值 | 名字 | 本驱动会不会产生 |
|---|---|---|
| 0 | `ConnectionStatusUninitialized` | 不会（系统的停止码是 `STATUS_ALREADY_COMPLETE`，不会把空缓冲当成一条变化） |
| 4 | `TargetStatusDisconnected` | 不会 |
| 5 | `TargetStatusConnected` | 不会（入队时被拒） |
| 6 | `TargetStatusJoined` | 不会（入队时被拒） |
| 8 | `MonitorStatusDisconnected` | 会：显示器断开 |
| 9 | `MonitorStatusUnknown` | 不会（入队时合并为一类，但本驱动不产生这个值） |
| 10 | `MonitorStatusConnected` | 会：显示器接上 |
| 12 | `LinkConfigurationStarted` | 不入队，只出现在每目标的记录里，供设置时序的输出复用编号 |
| 13 | `LinkConfigurationFailed` | 同上 |
| 14 | `LinkConfigurationSucceeded` | 同上 |
| 其它 | `unknown` | 不会（入队时被拒） |

## 上报的对象

| 项 | 内容 |
|---|---|
| 目标号 | 子设备 UID（0、1 是两个 HDMI 口，2 是 DP），`DxgkDdiQueryChildRelations` 报过的目标；系统按它查子设备描述符 |
| 接口类型 | 与 `DxgkDdiQueryChildRelations` 报的子设备类型同源：两个 HDMI 口是 `5`，DP 目标是 `10` |
| 编号 | 每个适配器一个 64 位计数，从 1 起，显示器类与链路配置类共用；系统不读也不校验 |
| 容量 | 8 条；同一目标同一类只留最新一条，待取最多 6 条 |
| 空队列 | 回 `STATUS_ALREADY_COMPLETE`；回 `STATUS_SUCCESS` 而不填变化会让系统把清零后的缓冲当成一条状态 0 的变化 |

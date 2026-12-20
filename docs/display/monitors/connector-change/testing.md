# 连接变化的测试

## 单元测试

本模块的主机单测在 `test/disp/test_irq.c` 的 "DSP-MON connector change queue" 一组里（`test/hosttest_disp.c` 的 `main` 调它），随 `test/run-disp.ps1` 运行：

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果判据：末行 `SELFTEST-DISP: PASS`，`hosttest_disp: <N> ok, 0 FAIL`，本组 `0 failed`。本组共 21 条。

除设想值之外，输入按开发板实测取：`PortMask` 0x7（三个目标都报过），目标 0 接 Pixio、目标 1 接 Linkr、目标 2 没接（连接态 1、1、0）；模拟拔掉的次序是目标 0 断开、系统取走、约 19 s 后接上；`DXGK_DISPLAYDETECTCONTROLTYPE` 的未定义值与枚举外的值（0、5、0xF）各输入一遍。

| 用例 | 输入 | 期望 |
|---|---|---|
| 开关与挂接 | `RkgDispCalcConnChangeHook`：开关 0、1、`0xFFFFFFFF` × 设置时序挂、不挂 | 只有开关非 0 且设置时序挂时回 1 |
| 空队列入队 | 目标 1 接上（10）、目标 0 断开（8）、目标 2 接上（10） | 编号 1、2、3；出队依次 1、2、3；再出队回空 |
| 合并 | 目标 0 连续入队 8、10、8（都未取走），中间夹目标 1 的 10 | 待取 2 条：目标 1 的 10（编号 2）、目标 0 的 8（编号 4）；先取编号 2；目标 0 最后入队的显示器状态是 8、编号 4 |
| 两类分开 | 目标 0 入队显示器 10，再入队链路 14 | 两条都在；同类合并不跨类；两类各有自己的最后一条 |
| 最坏顺序 | 3 个目标 × 两类交替入队 100 次不取 | 待取不超过 6 条；从不回"满"；编号 1～100 单调 |
| 非法入队 | 目标 3、状态 0、状态 5、状态 15 | 都回拒绝码；队列与计数器不变；下一次合法入队获得同一个编号 |
| 探测控制的类型 | `Type` 0（未初始化）、5（枚举外）、0xF | 参数错，动作码为"什么都不做"，原因是类型 |
| 探测控制的动作 | `ENABLEHPD`；`DISABLEHPD`；通知关时 `POLLALL` 与 `POLLONE` 目标 1；通知开时 `POLLONE` 目标 1 与目标 3 | 开并补报；关；关时轮询都是参数错；通知开时目标 1 唤醒、目标 3 参数错 |
| 首次启用 | 三个目标按开发板实测的连接态（1、1、0） | 入队 3 条：10、10、8，编号 1～3，接口类型 HDMI、HDMI、DisplayPort；有一次通知要发 |
| 关闭期间的上报 | 通知关着时目标 1 断开再接上、目标 0 断开；再启用 | 关闭期间不入队（条目数不变），只回"记下待报"；启用时目标 1 与最后入队相同不报，目标 0 入队 8 并替掉它那条待取条目 |
| 补报状态的选择 | `RkgDispCalcCchgEnablePick`：待报位已置、待报状态 8、采样值 10；待报位未置、待报状态 8、采样值 10；`PendingSet` 传 2、待报状态 10、采样值 8 | 8；10；10（`PendingSet` 只看是否非 0） |
| 采样与取锁之间的翻转 | 目标 0 最后给出的显示器状态是 10（编号 1）；通知关着时断开（待报状态 8，采样仍是 10）；启用 | 按待报状态入队 8（编号 2），同一目标那条待取的 10 按合并规则被替掉，待取只剩 8 一条；该目标的待报位清掉 |
| 开发板实测的拔掉次序 | 目标 0 断开 → 系统取走 → 接上 | 两条：8（编号 1）与 10（编号 2）；每条取走之前队列里只有它一条 |
| 接口没挂 | 开关 0（或设置时序 0） | 汇口取子设备状态回调那一路；队列不变 |
| 接口类型 | UID 0、1、2、3 | 5、5、10、0 |
| 状态名 | 8、10、13、5、0、15 | `MonitorStatusDisconnected`、`MonitorStatusConnected`、`LinkConfigurationFailed`、`TargetStatusConnected`、`ConnectionStatusUninitialized`、`unknown` |
| 要不要入队 | 没报过 + 同状态；报过 + 同状态；报过 + 不同状态 | 入队；不入队；入队 |
| 出队不改记录 | 目标 0 入队链路 13 后取走 | 目标 0 的链路记录仍是 13、编号 1；目标 1 没有记录 |
| 轮询那一拍的核对（`RkgDispCalcCchgPollDiff`） | 开发板实测的首次启用（`PortMask` 0x7，连接态 1、1、0，入队 10、10、8 后都被取走）之后：采样 0x3；采样 0x2（目标 0 断开、尚未给出），目标 1 另有一条链路记录 0xE；报过的只有 0x3、采样 0x7 | 0 个不同，给出的"接上"是 0x3；只有目标 0 不同；链路记录不改判定；没报过的位不看 |
| 从没给出过的目标 | 空队列只有目标 0 的一条链路记录，报过 0x7、采样 0x3；队列为 NULL、报过 0x3；出参为 NULL | 0x7 全不同、给出的"接上"为 0；0x3 全不同、出参清 0；出参可以为 NULL |

公共自测里与本模块相关的两项：

```
pwsh -NoProfile -File test\run-disp.ps1
pwsh -NoProfile -File test\run-core.ps1
```

判据：`SELFTEST-DISP: PASS` 与 `SELFTEST-CORE: PASS`，两支都是 `0 FAIL`，条数不比引入本模块之前少（`hosttest_disp` 5384 条、`hosttest_core` 9411 条）。

### 设置时序的编号

设置时序的输出按队列的编号规则取 `TargetState.ConnectionChangeId` 这一段单测在 `test/hosttest_disp.c` 的 "DSP-MON set timings connection change id" 一组（10 条），随上一条命令运行。输入按开发板实测原样传入：扩展模式下的两条路径 `[0] target 1 update 0 active 1`、`[1] target 0 update 2 active 1`（两个口都 RGB 8 位、输出色彩空间 0），以及提交失败那一次两条路径都报 `0xd`（`DispTestCommitFail` = 32，bit5）。

| 用例 | 输入 | 期望 |
|---|---|---|
| 开发板实测的输入，两个目标此前没有链路状态 | 目标 1、目标 0 两条路径，都报 `0xE` | 按路径顺序取编号 1、2；一条都不入队，计数器到 3 |
| 同一输入再调一次 | 同上 | 两条路径抄 1、2，不取新号 |
| 提交失败那一次 | 两条路径都报 `0xD` | 状态都变了，各取新号 3、4；再调一次抄 3、4 |
| 第一个口上电两次失败那次调用 | 回填时两条都是 `0xE`（都抄上一次），端口 0 唤醒失败把该路径改成 `0xD` | 目标 0 的记录变成 `0xD` 与本路径这次用的编号，目标 1 保持 `0xE` 与它的编号；不写显示器类记录、不入队；下一次成功的调用里目标 0 因记录是 `0xD` 而取新号 |
| 路径被移除（更新类型 3） | 提交失败也报 `0xE`；与上一次相同 | 报 `0xE` 并抄编号 |
| 接口没挂 | 同一组输入，`0xE` 与 `0xD` | 编号恒为常量 1；不写记录、队列不动 |
| 与显示器类共用计数器 | 先入队一条显示器状态（编号 1），再取链路编号 | 链路状态取 2；队列里待取的仍是那条显示器状态 |
| 非法输入 | 目标号 3、显示器类状态、空队列、编号为 0 | 取号回 0 且计数器不动；记录同步什么都不写 |

`pResultsFlags` 的清 0 与指针判空在入口（`RkgDispSetTimingsFromVidPn`）里：主机单测不含内核头，这一项由代码检查，编号与队列的取值都不依赖这一位。

## 开发板测试

判据（首次启用、插拔、关闭期间的上报）：

1. 装驱动包、重启，开机日志有 `disp: Parameters\ConnChange 1 (<来源>): DxgkDdiQueryConnectionChange and DxgkDdiDisplayDetectControl are hooked`，以及 `disp.cchg: detect control: type ENABLEHPD ...` 与随后的三条 `queued ... from enable hpd`。判：三条的接口类型是 HDMI、HDMI、DisplayPort，编号 1、2、3，待取不超过 6 条。
2. 判：系统对这三次通知各取一次队列，日志有 `disp.cchg: query: id <n> ...; <n> left` 直到 `query: empty`；`query: empty` 只写一次。
3. 拔掉第一个口的线：约 2 s 内出现 `disp.hpd: hdmi0 status change: ... -> connected 0 (child 0)` 与一行 `disp.cchg: queued id <n> target 0 status MonitorStatusDisconnected(8) from hotplug`；系统把桌面移到其余显示器。插回：出现 `status MonitorStatusConnected(10)`，系统读描述符的顺序与引入本模块之前相同。
4. 第二个口的插拔按同一判据，`target 1`。目标 2（DP）的接上与断开各一条，来源是 `dp target`。
5. 系统关掉显示器再打开（`DISABLEHPD` 与 `ENABLEHPD`）：关着期间的上报只有 `child <n> ... while the notifications are off: kept as pending`，没有 `queued` 行；启用时只入队变了的那些目标。
6. 系统要求轮询（显示设置里的"检测"按钮或显示器唤醒）：日志有 `detect control: type POLLALL ... -> 0x00000000`，随后一个轮询周期内出现这一拍的核对行 `poll: sampled on request: ...`，不出现 250 ms 的等待（两行的时间戳之差）。"检测"按钮这一路已写成切片 `DSP-MON-CCHG:detect`，不需要人在场，见下一节。
7. 回退：`Parameters\ConnChange` 写 0 后重载驱动，两个槽位都不挂，启动日志写 `are not hooked, plug reports go through DxgkCbIndicateChildStatus`，插拔与引入本模块之前逐项相同（子设备状态上报的行都在）；`SetTimings` 写 0 而 `ConnChange` 留 1 时另有一行 `is treated as 0`。
8. 判：整段日志没有 `disp.cchg: reject:` 与 `DxgkCbIndicateConnectorChange(...) failed`；没有蓝屏。
9. 设置时序的编号：每条 `disp.mode: set timings:` 行的路径状态之后有 `id <n>`，编号非零；同一目标重复同样的提交（例如开关显示器的一次 `active 0` 与一次 `active 1`、分辨率不变）前后的 `id` 相同；状态由 `0xE` 变成 `0xD` 或反过来时该目标换成新的 `id`。这一行的字段见 [set-timings 的参考](../../topology/set-timings/reference.md#日志行)。接口没挂（`ConnChange` 写 0）时这一行没有 `id`，与引入本模块之前逐字相同。

### 显示设置里的检测按钮

Windows 设置里"屏幕"一页"多显示器"下的"检测"按钮由 `SettingsHandlers_PCDisplay.dll` 处理。下面的事实来自本机这个文件（10.0.26100，x64，没有符号）用 `cdb -z` 的反汇编，函数没有名字，按做的事写：

| 层 | 做什么 | 依据 |
|---|---|---|
| 设置页 | 整个文件只有一个函数取 `D3DKMTPollDisplayChildren`：`LoadLibraryW("gdi32.dll")` 加 `GetProcAddress`（导入表与延迟导入表里都没有它）。参数 `D3DKMT_POLLDISPLAYCHILDREN` 整体清零后标志字写成 `(x & ~5) \| 0x1A`：`hAdapter` 为 0，`SynchronousPolling`、`PollAllAdapters`、`PollInterruptible` 置位，`NonDestructiveOnly` 与 `DisableModeReset` 为 0 | 反汇编；位定义 `[SDK: shared/d3dkmthk.h:4573-4582]` |
| 设置页 | 这个函数只有一个调用者，是显示设置对象虚表里的一项：先置一个"正在检测"的标志，再调它，成功后把一个计数抄进对象（推测是检测之前的显示器个数，供遥测名 `newMonitorsDetected` 比较）。同一文件里有设置项 `SystemSettings_Display_Detect` 与遥测名 `DetectMonitorsResult`；设置项到这一项虚表的绑定没有逐条核到 | 反汇编；绑定与计数的含义 `[推断]` |
| 设置页 | 文件里另有两处 `SetDisplayConfig`：一处标志固定为 `0x282A0`（`SDC_APPLY`、`SDC_USE_SUPPLIED_DISPLAY_CONFIG`、`SDC_SAVE_TO_DATABASE`、`SDC_VIRTUAL_MODE_AWARE`、`SDC_VIRTUAL_REFRESH_RATE_AWARE`），不带 `SDC_FORCE_MODE_ENUMERATION`（`0x1000`）；另一处的标志由调用方传入，没有逐个核对。检测这一路不经它们 | 反汇编；`[SDK: um/wingdi.h:3341-3360]` |
| dxgkrnl | `D3DKMTPollDisplayChildren` 进 `DxgkPollDisplayChildren`，经 `PollDisplayChildrenForAdapter`、`DpiPollDisplayChildren` 到 `DpiFdoInvalidateChildRelations`，对驱动发 `DxgkDdiDisplayDetectControl`，类型 `POLLALL`、目标号 0；不经 `POLLONE`。驱动实现连接变化接口之后系统不再调 `DxgkDdiQueryChildStatus` | [dxgkrnl 的连接变化模型](../../../external/dxgkrnl/connection-change.md#启用热插拔与轮询) |
| 驱动 | `RkgDispDisplayDetectControl` 置轮询请求、唤醒热插拔线程、立即回 `STATUS_SUCCESS`，写 `detect control: type POLLALL(2) ...` 一行；线程被唤醒的那一拍采完三个来源，写一行 `poll: sampled on request: ...`（采样后的连接态、最后给系统的显示器状态、两者不同的目标）。连接态没变时不入队、不通知，系统没有显示器事件要处理 | `driver/dispout_hpd.c` 的 `RkgDispDisplayDetectControl`、`RkgDispHpdThread`、`RkgDispHpdCchgPollNote`；判定是 `driver/dispout_calc.c` 的 `RkgDispCalcCchgPollDiff` |

画面：连接态没变时检测不产生连接变化，系统不提交时序，画面不变（按上表的调用链推断，没有开发板读数 `[推断]`）。`DisableModeReset` 为 0 只在有显示器事件时才起作用。如果系统在检测之后仍重设一次模式，只会是同一个模式（切片核对模式与拓扑不变），画面最多黑一下再亮，是一次亮暗变化，低于每秒 3 次的上限；切片把这段时间里的 `disp.mode: set timings:` 行记为 INFO，读数里有它就说明重设过一次。

切片 `DSP-MON-CCHG:detect`（`board-checks.psd1`）：从缺省状态运行，不写开关、不重启，不需要人在场，不改接线。前提是至少一台显示器在出桌面（事实 `display.paths` 不小于 1）。

| 步骤 | 做什么 |
|---|---|
| `detect` | 控制台会话里运行 `display-topo.ps1 -Mode detect`，并取这段时间的内核日志：读一次 `QDC_ONLY_ACTIVE_PATHS`，照"检测"按钮调一次 `D3DKMTPollDisplayChildren`（`hAdapter` 0，标志 `0x1A`），6 s 后（与 `APPLY` 之后同一个等待）再读一次，按适配器 LUID 与目标号逐条比 |

| 判据 | 来源 | 内容 |
|---|---|---|
| `result` | 步骤输出 | 末行 `RESULT mode=detect validate=none apply=none verify=ok poll=0x00000000`：检测调用回 0；每条活动路径的源号、位置、源模式宽高、目标模式的有效大小与刷新率、旋转与缩放都与检测前相同，路径不多不少 |
| `pollall` | 内核日志 | `disp.cchg: detect control: type POLLALL(2) target 0 non-destructive <0\|1> -> 0x00000000`：请求经 dxgkrnl 到了驱动，驱动接受 |
| `sampled` | 内核日志 | `disp.cchg: poll: sampled on request: connected 0x<…> of reported 0x<…>, given to the system as connected 0x<…>; 0 target(s) differ (0x0)`：热插拔线程被唤醒、采完三个来源，采样与最后给系统的一致 |
| `detect-reject`、`queue-reject`、`notify-fail` | 内核日志 | 没有 `disp.cchg: detect control: reject:`、`disp.cchg: reject:` 与 `DxgkCbIndicateConnectorChange(...) failed` |
| `clean` | 内核日志 | 没有 `E` 级的行，也没有页错误与超时恢复事件 |
| `paths`、`queue`、`timings` | 两者 | INFO：检测前后的活动路径；这段时间里的 `queued` 与 `query:` 行（连接态没变时应当没有）；`disp.mode: set timings:` 行（应当没有） |

期望读数（两个 HDMI 口接着显示器、目标 2 没接时）：`sampled` 一行是 `connected 0x3 of reported 0x7, given to the system as connected 0x3; 0 target(s) differ (0x0)`，与 `pollall` 一行的时间戳相差不到一个轮询周期（250 ms）；没有 `queued`、`query:` 与 `set timings` 行。期望值由读数推出，判据不写死口数与模式。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-MON-CCHG[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列两处：连接变化队列、两个接口的判定次序与上报汇口的纯函数在 `driver/dispout_calc.c`，两个 DDI 与上报汇口的本体在 `driver/dispout_hpd.c`。这两个文件同时含别的显示模块（如热插拔）的代码，路径只能写到文件，它们的改动同样让本模块的读数变旧。设置时序输出回填所在的 `driver/dispout_vidpn.c`、读开关的 `driver/dispout_core.c` 与挂两个槽位的 `driver/ddi.c` 只有本模块的调用点，主体归别的模块；`dispout.h` 与 `dispout_calc.h` 是显示各模块共用的头，`test/` 下的单测，都不写进来。

同目录的 `board-checks.psd1` 只有一个切片 `detect`：显示设置里的"检测"按钮，见"显示设置里的检测按钮"一节。"开发板测试"一节其余的判据要插拔或改注册表，没有写成切片。`unit` 跑 "DSP-MON connector change queue" 与 "DSP-MON set timings connection change id" 两组，`unit-core` 是"单元测试"一节列出的公共自测里与本模块相关的另一项。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_calc.c`、`gpu-win:driver/dispout_hpd.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `unit-core` | L2 | `pwsh -NoProfile -File test/run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `detect` | 切片 | `DSP-MON-CCHG:detect` | — |

## 验证记录

尚未上板。

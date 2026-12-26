---
id: DSP-MON-CCHG
title: 连接变化
paths:
  - driver/dispout_calc.c
  - driver/dispout_calc.h
  - driver/dispout_hpd.c
  - driver/dispout_vidpn.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_core.c
  - driver/ddi.c
  - test/hosttest_disp.c
---
# 连接变化

本模块按 WDDM 2.2 起的连接变化模型上报插拔。驱动维护一个连接变化队列，入队之后调 `DxgkCbIndicateConnectorChange` 通知系统有新的条目；系统经 `DxgkDdiQueryConnectionChange` 一条一条取走，直到驱动回 `STATUS_ALREADY_COMPLETE`；系统经 `DxgkDdiDisplayDetectControl` 打开或关掉通知，并要求轮询。开关 `ConnChange` 为 0、或 `SetTimings` 为 0 时两个接口都不挂，上报回到子设备状态模型（`DxgkCbIndicateChildStatus` 加 `DxgkDdiQueryChildStatus`），行为与引入本模块之前逐项相同。

系统侧的事实（按哪一位选驱动实现、通知回调做什么、系统怎样把队列取空、驱动接管之后还调不调 `DxgkDdiQueryChildStatus`）见 [dxgkrnl 的连接变化模型](../../../external/dxgkrnl/connection-change.md)；设计见 [design.md](design.md)。

## 职责

- 负责：连接变化队列的入队、合并、编号与出队；`DxgkDdiQueryConnectionChange` 与 `DxgkDdiDisplayDetectControl` 两个接口；把五个现有上报点（第一个口的插拔、第二个口的插拔、目标 2 的接上与断开、子设备电源请求的断开、第一个口上电失败的延迟断开）接到队列上；开关 `ConnChange` 的取值与两个槽位的挂接。
- 不负责：插拔的检测与去抖、连接态的写入归[热插拔](../hotplug/README.md)；`DxgkDdiQueryChildRelations` 报的子设备表归[热插拔](../hotplug/README.md)的两个口与[显视目标接入](../../../usbc-dp/output/target/README.md)的目标 2；设置时序的输出里 `TargetState` 的字段填写归 [VidPn 时序提交](../../topology/set-timings/README.md)，其中 `ConnectionChangeId` 按本模块的编号规则给（见下表"设置时序的链路编号"）；EDID 的读取与解析归 [EDID 读取与解析](../edid/README.md)。

## 组成

| 组成 | 职责 | 代码 |
|---|---|---|
| 连接变化队列 | 一条变化是一个编号、一个目标号、一个状态与一个接口类型；同一目标同一类只留最新一条待取条目，取走的总是编号最小的一条；每个目标记下最后入队的显示器状态与链路状态 | `driver/dispout_calc.c` 的 `RkgDispCalcCchgInit`、`RkgDispCalcCchgPush`、`RkgDispCalcCchgPop`、`RkgDispCalcCchgLast`、`RkgDispCalcCchgNeedsQueue`；结构在 `driver/dispout_calc.h` |
| 两个接口 | 出队一条交给系统（空队列回 `STATUS_ALREADY_COMPLETE`）；开关通知、按当前连接态补报、接受轮询请求并唤醒热插拔线程 | `driver/dispout_hpd.c` 的 `RkgDispQueryConnectionChange`、`RkgDispDisplayDetectControl`；判定次序是 `driver/dispout_calc.c` 的 `RkgDispCalcCchgDetect` |
| 上报汇口 | 接口挂着时把子设备连接态变成一条显示器状态：通知关着只记待报，与最后入队的状态相同不报，其余入队并通知系统；接口没挂时走 `DxgkCbIndicateChildStatus` | `driver/dispout_hpd.c` 的 `RkgDispHpdIndicate`、`RkgDispHpdIndicateCchg`；判定是 `driver/dispout_calc.c` 的 `RkgDispCalcCchgIndicate`、`RkgDispCalcCchgMonStatus`、`RkgDispCalcCchgLinkType` |
| 设置时序的链路编号 | 设置时序的每条路径输出 `TargetState`：链路状态只借用队列的编号（同一目标状态相同抄编号、不同取新号并记进记录），不入队、`ConnectionStatusChanges` 恒 0；输出回填之后状态又改成 `0xD` 的两处把记录同步成实际给出的值 | `driver/dispout_vidpn.c` 的 `RkgDispSetTimingsFromVidPn`（输出回填与 `RkgDispSetTimingLinkNote`）；取号与记录同步是 `driver/dispout_calc.c` 的 `RkgDispCalcCchgLinkId`、`RkgDispCalcCchgLinkSet` |
| 开关与挂接 | 读 `ConnChange`，与 `SetTimings` 的挂接结论合成"两个槽位挂不挂"，写一行启动日志 | `driver/dispout_core.c` 的 `RkgDispConnChangeWantedAtLoad`、`RkgDispConnChangeSetHooked`；`driver/ddi.c` 的 `DriverEntry`；判定是 `driver/dispout_calc.c` 的 `RkgDispCalcConnChangeHook` |

## 开关

| 开关 | 取值 | 缺省 | 生效 | 影响 |
|---|---|---|---|---|
| `ConnChange` | 0 / 1（非 0 按 1） | 1 | 驱动加载时（`DriverEntry`） | 1 且 `SetTimings` 挂着时两个接口一起挂，插拔按连接变化队列上报；0 或 `SetTimings` 为 0 时两个槽位都留空，上报走子设备状态回调 |
| `SetTimings` | 0 / 1（非 0 按 1） | 1 | 驱动加载时（`DriverEntry`） | `ConnChange` 非 0 而它不挂时，`ConnChange` 按 0 处理并写一行原因 |

- 两路联动是本项目的约束：系统只要求两个连接变化槽位都非空，不检查 `DxgkDdiSetTimingsFromVidPn`。联动让"关掉一路就整块回到改动前"只需改一项开关，理由见 [design.md](design.md) 的"开关与挂接条件"。
- 改开关之后要重载驱动：DDI 表在 `DxgkInitialize` 之前定，运行期不再读注册表。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_calc.c` | 队列的入队、合并、出队与每目标记录，两个接口的判定次序，上报汇口的动作，设置时序输出的链路编号（`RkgDispCalcCchgLinkId`、`RkgDispCalcCchgLinkSet`），开关的挂接判定，状态名与类型名（纯函数） |
| `driver/dispout_calc.h` | 队列条目与队列结构、状态值与类别、接口类型、结果码与原因码、动作码 |
| `driver/dispout_hpd.c` | 两个 DDI、上报汇口、入队与拒绝的日志、热插拔线程的轮询唤醒、停止之后不再入队 |
| `driver/dispout_vidpn.c` | 设置时序的输出回填：接口挂着时按队列的编号规则填 `TargetState.ConnectionChangeId`，输出回填之后状态又改成 `0xD` 的两处把记录同步（`RkgDispSetTimingLinkNote`）；聚合日志行在这条路径的状态后写 `id <n>` |
| `driver/dispout.h` | 日志前缀、注册表名与缺省值、两个 DDI 的原型、与 SDK 结构的 `C_ASSERT`（连接变化一节） |
| `driver/dispout_state.h` | 显示上下文里的队列与锁、事件（`RKG_DISP` 的 `ConnChg` 子结构）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_core.c` | 读 `ConnChange`、记下挂接结论、`RkgDispCreate` 里初始化锁、事件与队列 |
| `driver/ddi.c` | `DriverEntry` 里读开关、按判定挂两个槽位、写启动日志 |
| `test/hosttest_disp.c` | "DSP-MON connector change queue"一组；"DSP-MON set timings connection change id"一组（设置时序的编号） |

## 排障

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 插拔之后系统没有任何反应，日志里没有 `disp.cchg:` 行，只有 `disp.hpd:` 的翻转行 | 两个槽位都没填，或者只填了一个：系统按两个槽位都非空选驱动实现，只挂一个时两个都走系统自己的队列 | 启动日志有没有 `disp: Parameters\ConnChange ...: DxgkDdiQueryConnectionChange and DxgkDdiDisplayDetectControl are hooked`；有没有 `is treated as 0` 那一行 | 查 `Parameters\ConnChange` 与 `Parameters\SetTimings` 的取值，改完重载驱动 |
| 有 `queued` 行，但没有 `query:` 行 | 入队之后的通知没送到：回调槽位为空或回调返回失败 | 有没有 `cannot report child` 或 `DxgkCbIndicateConnectorChange(...) failed` 的 E／W 行 | 前者说明 `DXGKRNL_INTERFACE` 里没有那个回调（系统版本不支持），后者看失败码；条目留在队列里，下一次查询仍能取到 |
| `query: empty` 之后系统反复查询 | 系统在取空之后的下一轮还会再查询一次；本模块只对同一轮写一行 | `query: empty` 的级别是 `D`，比 `I` 低 | 没有动作：这一行是正常的停止码 |
| 报一次插拔，队列里出现两条（一条 10／8、一条接口类型为 -2） | 驱动与系统的子设备状态转换同时在活跃 | `queued` 行的 `from` 与本驱动的 `disp.hpd: child n reported` 行是否成对出现 | 两个槽位没挂全，或者驱动在接口挂着时还调了 `DxgkCbIndicateChildStatus`：本模块在接口挂着时不采用那一路 |
| 第一次启用之后每个目标各入队一条，之后只入队变了的 | 正常：开机后第一次 `ENABLEHPD` 时每个目标的"最后入队的显示器状态"都还是空的 | `detect control: type ENABLEHPD ... , 3 change(s) queued` | 没有动作 |

## 本目录的文件

- [design.md](design.md)：开关与挂接条件、队列的数据结构与编号、两个接口、上报汇口、第一个口上电失败的上报、设置时序的目标状态、与系统的队列不同之处、实现。
- [reference.md](reference.md)：两个入口、开关、日志行全表、状态名表。
- [testing.md](testing.md)：主机单测与开发板判据、验证记录。

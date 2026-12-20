# 电源循环测试入口的测试

本文件写本模块的主机单测、开发板判据与验证记录。做法见 [design.md](design.md)。

- 文档号：`KMD-HIB-CYCLE`。

## 主机单测

开关与入参的判定是不含内核头的纯函数 `RkgPsPowerCycleCheck`，冷丢失标志与上报顺序是 `RkgPsColdLostMark` 与 `RkgPsRetireReportPlan`，三者都在 `driver/pwrsave_calc.c`，由驱动与主机单测共编。组名 `KMD-HIB-CYCLE pscycle` 与 `KMD-HIB-CYCLE coldlost`，用例在 `test/hosttest_core.c`。

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：`hosttest_core: 3827 ok, 0 FAIL`、`SELFTEST-CORE: PASS`，其中 `KMD-HIB-CYCLE pscycle` 31 条、`KMD-HIB-CYCLE coldlost` 30 条。

纯函数也要能过内核态编译：

```
pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\pwrsave_calc.c
```

结果：`RESULT: OK (1 file(s), /kernel ARM64 /W4 /WX)`。

### KMD-HIB-CYCLE pscycle

| 项 | 输入 | 期望 |
|---|---|---|
| `OffMs` | 0、500、501、`0xFFFFFFFF`，`Mode` 0，开关 1 | 0 与 500 接受；501 与 `0xFFFFFFFF` 回 `refused (OffMs out of range)` |
| `Mode` | 0、1、2、`0xFFFFFFFF`，`OffMs` 0，开关 1 | 0 与 1 接受；2 与 `0xFFFFFFFF` 回 `refused (Mode not 0 or 1)` |
| 开关 | 缺省 0、1、`0xFFFFFFFF` | 0 拒绝（`refused (PowerCycleTest 0)`）；1 与非 0 接受 |
| 判定顺序 | 开关 0 且参数越界；`OffMs` 501 且 `Mode` 2 | 先报开关原因，再报 `OffMs` 原因 |
| 状态（开发板实测） | `HwState` 3（`FW_RUNNING`）、引擎 1（`READY`）、开关 1 | 温模式 `OffMs` 0、冷模式 `OffMs` 500 都接受 |
| `HwState` | `OFF`、`ON`、`FW_LOADED`、`BROKEN`、`OFF_KEPT`、未知 9 | 全部回 `refused (HwState not FW_RUNNING)` |
| 引擎 | `OFF`、`RESETTING`、`LOST`、`SUSPENDED` | 全部回 `refused (engine not Ready)` |
| 原因名 | 五个原因码与未知值 | 与 [reference.md](reference.md) 的原因串逐字相同；未知回 `?` |

开发板实测的输入：

- `power: uid 0xffffffff -> D3 (action 3), from D0, HwState FW_RUNNING, engine 1`。按原样输入 `HwState 3` 与 `engine 1`，期望接受。
- 那一刻的 `ActionType` 3 不进纯函数：这个入口由用户态直接发 Escape，没有系统给的 `ActionType`，只借用同一套 `HwState` 与引擎状态。
- 开关的缺省 0 与 `0xFFFFFFFF` 是设想值：前者验证缺省拒绝，后者验证启动时归一后仍然打开。

### KMD-HIB-CYCLE coldlost

| 项 | 输入 | 期望 |
|---|---|---|
| 冷丢失标志 | 冷入口配 `TERMINATED`、`ACTIVE`、`CREATED`、`SUSPENDED`；温入口配同三种状态；已销毁的组；冷入口加 `DEAD` | 冷入口的四种状态都置；温入口与已销毁不置；`DEAD` 跳过 |
| 标志名 | 三个标志码与未知值 | `mark`、`keep (not a cold entry)`、`skip (dead group)`、`?` |
| 一批退役项（开发板实测） | fence 307687、307688 已报完成，307689 与 307690 是冷丢失 | 3 步：故障 307689、故障 307690，再报完成 307690（连续最大） |
| 空包（冷丢失） | 只有一条冷丢失项 | 2 步：先故障、后完成 |
| 温路径反例 | 同一批退役项，没有冷丢失项 | 1 步：只报完成 307689 |
| 全是普通完成 | 三个连续完成 | 只报最大 fence |
| 边界 | 0 项、超过一批上限、出参为空、入参为空 | 都不报 |

开发板实测的输入：冷拆除之后旧组保持 `state 2`（`TERMINATED`），fence 307689 被取消后又按完成报出；同一次冷循环里用户态看到 `submit=ok`、`completed=21736`、`data=21735`，差的一条就是被丢掉的作业。

## 开发板测试

`kmtsmoke -powercycle`、`kmtsmoke -coldcycle` 与 `kmtprobe` 的调用步骤在工具模块。本模块的判据：

1. 不设 `PowerCycleTest` 时 `start device:` 行有 `power cycle test 0`。发 `0x813` 回拒绝，日志有 `escape POWER_CYCLE refused: refused (PowerCycleTest 0) ...`，没有 `begin` 行。
2. 设 `PowerCycleTest` = 1，重启 GPU 设备，`start device:` 行有 `power cycle test 1`。
3. 发温模式 `OffMs` 500：日志有 `escape POWER_CYCLE begin: mode warm, OffMs 500 ...`，随后是温断电四步 `power cycle: step 1/4` 到 `step 4/4`（前缀是 `power cycle`，不是 D3 路径的 `power D3`，因为两者共用同一个函数、前缀取自调用者传入的 `Why`）；温重启成功有 `power cycle: warm resume: GPU up, firmware sections reloaded, MCU running (HwState FW_RUNNING)`，没有 D0 路径的 `power D0: warm resume OK`；结束行 `escape POWER_CYCLE done: mode warm, ... 0 terminated, HwState FW_RUNNING`，回参三段用时都非 0，`GroupsSuspended` 等于循环开始时在槽的组数。
4. 发冷模式 `OffMs` 0：日志有 `mode cold`、`engine: stop (power cycle)`、`sched: engine stop`、`quiesce`、`mem: pool reset`，结束行 `HwState FW_RUNNING`，`GroupsSuspended` 为 0、`GroupsTerminated` 等于在槽组数。冷拆除后 `HwState` 既不是 `OFF` 也不是 `OFF_KEPT` 时（包括 `BROKEN`），日志有 `power cycle: D3: HwState <name> (<n>) after the teardown, not OFF: reporting a hardware error`（`W`），结束行为 `escape POWER_CYCLE FAILED: ...`；`Result.Status` 为 `STATUS_DEVICE_HARDWARE_ERROR`、`Result.Step` 为 2、`SuspendStep` 为 1。
5. 循环期间 `kmtsmoke` 的提交不报错；温模式的同步对象序号单调、作业结果正确，dwm 不丢设备。`kmtsmoke -powercycle 3` 的每轮 `TEST powercycle <i> PASS` 与末行 `RESULT pass=3 fail=0 exit=0` 是这一条的判据，每轮还要 `hw=5/3`（断电后 `OFF_KEPT`、重启后 `FW_RUNNING`）且 `groups=<n>/0` 的 n 大于等于 1；字段见 [reference.md › 工具输出](reference.md#工具输出)；回归的 V15 按它与内核日志窗口自动判。每轮结束后的 GPU 信息查询也要成功：失败时那一轮判 FAIL、`note=dev_query_after_resume`。
6. 每轮的内核日志判据是三行原文：一行 `escape POWER_CYCLE done: mode warm`，其中两处 `status 0x00000000`、一处 `0 terminated`；一行 `power cycle: warm resume: GPU up`；窗口里没有 `E` 行、没有退回冷路径的行（`escape POWER_CYCLE done: mode cold`、`warm suspend FAILED`、`D3: warm path not taken`、`reclaiming the kept memory before the cold bringup`、`kept memory released`）。窗口里出现 `log bytes overwritten` 时这一项判失败，原因写 `kernel log ring overflowed`：日志环溢出时无法确定哪一轮的行被丢掉。
7. 参数拒绝：`OffMs` 501 回 `refused (OffMs out of range)`，`Mode` 2 回 `refused (Mode not 0 or 1)`；同一原因连发两次，第二次只有计数、不再写日志。
8. 冷模式的旧上下文：提交仍返回成功，用户态从故障通知看到 `DMA_PAGE_FAULTED`，之后的新建上下文提交正常。
9. 运行结束后删 `PowerCycleTest`，重启 GPU 设备，`start device:` 行回到 `power cycle test 0`。

异常路径（温断电某步失败、温重启某步失败、冷拆除失败、冷拆除后 `HwState` 不是 `OFF`）没有可重复的板上触发手段，只由代码审查与冷路径日志覆盖：失败时结束行为 `escape POWER_CYCLE FAILED: ...`，并出现 `power cycle: warm suspend FAILED: last step '<步骤名>' status 0x<hex> step <n>: falling back to the cold teardown, which frees the kept memory` 或 `warm resume FAILED at <步骤名>`；冷拆除没落到 `OFF` 时另有 `power cycle: D3: HwState <name> (<n>) after the teardown, not OFF: reporting a hardware error`（`W`），随后是收回与冷 bringup 的行。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | — | 主机单测 `KMD-HIB-CYCLE pscycle` 31 条、`KMD-HIB-CYCLE coldlost` 30 条全部通过，纯函数过内核态编译 |
| 2026-10-27 | — | 温模式在开发板上运行通过 3 轮：每轮 `hw=5/3`、`GroupsSuspended` 大于等于 1，末行 `RESULT pass=3 fail=0 exit=0` |
| 2026-10-27 | — | 冷模式在开发板上运行通过：`GroupsSuspended` 为 0、`GroupsTerminated` 大于等于 1，旧上下文的提交不执行、按故障上报 |

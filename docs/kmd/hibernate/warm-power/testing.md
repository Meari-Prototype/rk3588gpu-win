# 温断电与温重启的测试

本文件写本模块的主机单测、开发板判据与验证记录。做法见 [design.md](design.md)。

- 文档号：`KMD-HIB-WARM`。

## 主机单测

选路判定、温重启的步骤判定与引擎入口的放行判定是不含内核头的纯函数，在 `driver/pwrsave_calc.c`，由驱动与主机单测共编。组名 `KMD-HIB-WARM pswarm`（D3 选路）、`KMD-HIB-WARM pwresume`（D0 温重启）、`KMD-HIB-WARM psentry`（引擎入口的 rundown），用例在 `test/hosttest_core.c`。

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：`hosttest_core: 3827 ok, 0 FAIL`、`SELFTEST-CORE: PASS`，其中 `KMD-HIB-WARM pswarm` 33 条、`KMD-HIB-WARM pwresume` 42 条、`KMD-HIB-WARM psentry` 27 条。

纯函数也要能过内核态编译：

```
pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\pwrsave_calc.c
```

结果：`RESULT: OK (1 file(s), /kernel ARM64 /W4 /WX)`。

### KMD-HIB-WARM pswarm

| 项 | 输入 | 期望 |
|---|---|---|
| `ActionType` 0～8 全部取值 | 引擎 `READY`、`HwState` `FW_RUNNING`、开关 1 | 4、5、6 是关机系，回 `cold (shutdown action)`；其余回 `warm` |
| 判定顺序 | `ActionType` 4、开关 0 | 仍报关机系原因，不报开关原因 |
| 开关取值 | 键不存在（按 1 传入）、0、1、`0xFFFFFFFF` | 1 与 `0xFFFFFFFF` 回 `warm`；0 回 `cold (WarmPower 0)` |
| 引擎状态 | 可用、已挂起、已停、复位中、故障 | 可用与已挂起回 `warm`；其余回 `cold (engine not ready)` |
| `HwState` | `FW_RUNNING`、`OFF_KEPT`、`OFF`、`ON`、`FW_LOADED`、`BROKEN` | 前两个回 `warm`；其余回 `cold (hardware not running)` |
| 未知值 | 引擎状态 7、`HwState` 9、`ActionType` 9、原因 99 | 前两个采用冷路径；`ActionType` 9 按非关机系处理；原因 99 回 `?` |
| 原因名 | 五个原因码 | 与 [reference.md](reference.md) 的字符串表逐字相同 |

### KMD-HIB-WARM pwresume

| 项 | 输入 | 期望 |
|---|---|---|
| 温重启选路 | `HwState` 取 `OFF_KEPT`、`FW_RUNNING`、`OFF`、9；引擎取 `SUSPENDED`、`READY`、`OFF`、7；开关取 0、1、`0xFFFFFFFF` | 只有 `OFF_KEPT` 加 `SUSPENDED` 加非 0 回 `warm`；其余按开关、`HwState`、引擎状态的顺序返回对应的冷原因 |
| 温重启五步失败 | 上电、软复位、L2 上电、固件重装与启动、引擎恢复各一组，状态码取 `0xC00000B5`、`0xC000009A`、`0xC00000BB`、`0xC0000185`、`0xC000000D` | 每组 `Ok = 0`（退回冷 bringup），步骤码与状态码原样保留，步骤名与 [reference.md](reference.md) 的表逐字相同 |
| 温重启成功 | 保留组数 2、VM 数 3、状态码 0 与非负的 `0x103` | `Ok = 1`、步骤归一成 `DONE`，组数与 VM 数取自保留值；没有保留时写 0 |

### KMD-HIB-WARM psentry

| 项 | 输入 | 期望 |
|---|---|---|
| 引擎入口放行 | 引擎状态 `OFF`、`READY`、`RESETTING`、`LOST`、`SUSPENDED`、未知 5，各配 rundown 可用与已收掉 | 只有 `READY` 加 rundown 可用放行；`READY` 加已收掉回 `refused (rundown completed)`；其余状态回 `refused (engine not Ready)`，状态先于 rundown 判 |
| 三条序列 | 温断电后温重启、温断电后挂起失败回退、冷拆除后冷重装，逐步输入开发板实测值 | 每步的判定与序列一致：温重启与回退之后都放行，挂起与拆除期间都拒 |
| 入口原因名 | 三个原因码与 99 | 与 [reference.md](reference.md) 的表逐字相同；99 回 `?` |

开发板实测的输入：

- `power: uid 0xffffffff -> D3 (action 3), from D0, HwState FW_RUNNING, engine 1`。按原样输入 `action 3`、`engine 1`、`HwState 3`，期望温路径。
- 开关项在现有驱动包上从没设过，“键不存在”这一组按缺省 1 输入。
- `0xFFFFFFFF` 与 `0` 是设想值：前者验证“非 0 即开”，后者验证冷路径。
- 温循环的引擎状态：`engine: suspended (READY -> SUSPENDED)` 与 `engine: resumed (SUSPENDED -> READY, gen 1)`，按原样输入状态 4 与 1。
- 温重启之后查询失败的那一次：`D escape PANTHOR_DEV_QUERY -> 0xc0000184`，此时引擎状态是 `READY`、rundown 已收掉，按原样输入“`READY` 加已收掉”，期望 `refused (rundown completed)`。
- `0xFFFFFFFF` 当 rundown 标志也是设想值：验证“非 0 即已收掉”。

## 开发板测试

本模块随温断电路径上板，入口是[电源循环测试入口](../power-cycle-test/README.md)。判据：

1. 不设 `WarmPower` 时 `start device:` 行有 `warm power 1`。
2. 设 `PowerCycleTest` = 1，重启 GPU 设备，运行 `kmtsmoke -powercycle 1`。
3. 断电前日志依次有 `power: D3 (sleep/hibernate): warm path (WarmPower 1)...`、`power D3: warm suspend: ...`、`power D3: step 1/4` 到 `step 4/4`，末行 `HwState OFF_KEPT`。
4. 没有 `E power D3:`、没有 `engine: stop (power D3)`、没有 `mem: pool reset`。
5. 温重启日志有 `power D0: warm resume OK (<k> group(s) kept, <m> VM(s))`；组按 `RESUME` 绑回，`kmtsmoke` 的同步对象序号单调、作业结果正确，dwm 不丢设备。
6. 把 `WarmPower` 写成 0 再重启 GPU 设备：`start device:` 行有 `warm power 0`，D3 日志回到冷路径（`engine: stop`、`sched: engine stop`、`quiesce`、`mem: pool reset`），没有 `warm` 行；D0 仍只写 `bringup (power D0)`，没有 `warm resume` 行。
7. 温重启之后查询可用：`kmtsmoke -powercycle 5` 连跑三次，每次开始时 `SMOKE-03 PASS step=gpu_info ... esc_status=0x00000000`，且每轮 `TEST powercycle <i> PASS` 的 `note=` 里没有 `dev_query_after_resume`；三次的 `gpu_id`、`shader_present`、`tiler_present` 与温循环之前相同。
8. 温循环期间启动的 `vkswap -show` 能建出设备并运行完，日志里没有 `PANTHOR_DEV_QUERY failed on the WDDM adapter`。
9. 冷路径核对：`kmtsmoke -coldcycle 1` 之后紧接一次 `kmtsmoke`，`step=gpu_info` 是 `PASS`，冷重装的启动会重开 rundown。

温重启失败退回（第 7 条以外的异常路径）没有可重复的板上触发手段，只由代码审查与单测覆盖：日志应先有 `power D0: warm resume FAILED at <步骤名> status 0x…: reclaiming the kept memory before the cold bringup`，再有 `power D0: kept memory released ...`，最后是 `bringup (power D0)`，且 `mem: pool reset` 只出现一次。停 MCU 超时、L2 下电失败、下电序列失败同理由代码审查、单测与冷路径日志覆盖：D3 失败时看到 `warm suspend FAILED: last step`，随后是 `quiesce (power D3)`。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | — | 主机单测 `KMD-HIB-WARM pswarm` 33 条、`KMD-HIB-WARM pwresume` 42 条、`KMD-HIB-WARM psentry` 27 条全部通过，纯函数过内核态编译 |
| 2026-10-27 | — | 温模式的电源循环在开发板上运行通过：断电到 `HwState OFF_KEPT`，四个组保留、三个 AS 槽解绑，恢复后引擎回 `READY` |
| 2026-10-27 | — | 温重启之后 `PANTHOR_DEV_QUERY` 返回 `0xC0000184` 的原因是挂起收掉了 rundown、恢复没有重开；恢复与挂起失败回退都在置 `READY` 之前重开 `Eng->Rundown`，之后查询与建 D3D 设备正常 |

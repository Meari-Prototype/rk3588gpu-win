# 显示控制器电源组件的测试

本文件写主机单测、开发板判据与验证记录。

## 主机单测

命令：

```
pwsh -NoProfile -File test\run-core.ps1
pwsh -NoProfile -File test\run-disp.ps1
pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_disp
```

结果：`hosttest_core` 中合表与接入两组 23 条与 8 条通过，`hosttest_disp` 中组件、引用与取引用判定三组 41 条、13 条与 15 条通过，`test_kmd_disp` 的 `disp-pwr-state-machine` 覆盖 `DisplayRtpm` 缺省（0）及配缺省 `VideoRtpm=2` 不挂接、显式 `DisplayRtpm=1 + VideoRtpm=1` 的 F0↔F1 进出、与超时恢复（`ResetHold`、`ResetFromTimeout`）、适配器 D0/D3 推迟/放弃与 `StopDevice` 的交错；末行 `SELFTEST-CORE: PASS`、`SELFTEST-DISP: PASS`、`SELFTEST-KSHIM: PASS`。

覆盖：

| 组 | 输入 | 核对 |
|---|---|---|
| `DSP-TOP-PWR comp` | `VideoRtpm` ∈ {0, 1, 2} × `DisplayRtpm` ∈ {0, 1, 2, 不存在} | 组件数、报告的组件数、显示组件序、能力位；`DisplayRtpm` 不是 1 的六格与视频建表逐字段相同 |
| `DSP-TOP-PWR comp` | 开发板实测的节点表 | 组件 0 是节点 0、名字与状态数；显示组件的类型、状态数、F0 与 F1 四个数值、标志、名字、GUID、`Providers` |
| `DSP-TOP-PWR comp` | `POWERCOMPONENTINFO` 的入参：组件序 0、报告数减 1、报告数、`0xFFFFFFFF`，长度 0 与 3 | 前四个按报告的组件数判，长度不足返回 `STATUS_INVALID_PARAMETER` |
| `DSP-TOP-PWR hook` | `DisplayRtpm` 取 0、1、2、`0xFFFFFFFF`、不存在 | 只有 1 生效，其它值按 0，`Invalid` 置位 |
| `DSP-TOP-PWR hook` | 合表接入后经过建表的判定 | 报告数与能力位；显示组件序上的 F 状态请求过 `RkgFStateRequestPlan` 的核对 |
| `DSP-TOP-PWR` | 两个口与目标 2 的"全部输出都关"六格：都关停、一个关一个没接、一个关一个接着没点亮、目标 2 点亮、复位中、两个都点亮 | 前三种回 1，后三种回 0 |
| `DSP-TOP-PWR` | 对照组：四个 Cluster 窗口都挂在本口 VP2 上（`OVL_PORT_SEL` `0xa5aa7738`），开发板起点 `SYS_PD_CTRL` 0、`SYS_STATUS0` `0x1002`，本口出帧、别的口待机、Cluster 窗口都关 | 四位一笔 `0x0F`，等 `0x0F00`；次序是写 `SYS_PD_CTRL`、本口 `CFG_DONE`、轮询、写待机；四个域的归属都是 2、结论都是写 |
| `DSP-TOP-PWR` | 对照组下开发板实测的两组读数 `0x70`/`0x7002`、`0xFE`/`0xFE02`；读回 `0xF0`；Cluster2 的窗口开着；表外窗口位 | `0x70` 起写 `0x7F`；`0xFE02` 起只写父域 `0x01`（`0x7F`，等 `0x0100`）；`0xF0` 起写 `0x7F`（`ESMART` 位清 0）；Cluster2 窗口开着时只关 Cluster1、3（`0x7A`），父域留着；表外位不算 |
| `DSP-TOP-PWR` | 开发板实测 `OVL_PORT_SEL` `0xa5a47738`，本口分别是 VP2、VP1、VP0，起点 `0x70`/`0x7002` 与 `0xFE`/`0xFE02` | 归属解出 0、1、2、2；VP2 只写 Cluster2、3（`0x7C`，等 `0x0C00`），Cluster0、1 是"挂在另一个视频端口"；VP1 只写 Cluster1（`0x72`）；VP0 一笔不写（父域的子域留着）；`0xFE02` 起 VP0 写父域、VP2 一笔不写 |
| `DSP-TOP-PWR` | 整次的判定次序：状态 `0x7F02`、另一个口出帧、本口不出帧、没有报告组件、空入参 | 已关、另口出帧、无帧、未报告各不写；无帧先于另口出帧，未报告最先；空入参回 0；九个结论与表外值的名字 |
| `DSP-TOP-PWR` | 开电，起点 `0x8F` 与开发板实测的 `0x70`、`0xFE` | 各五笔，`CLUSTER0`、1、2、3、`ESMART`，状态位 `0x0100`、`0x0200`、`0x0400`、`0x0800`、`0x8000`；`0x8F` 起是 `0x8E`、`0x8C`、`0x88`、`0x80`、`0x00`；`0x70` 起五笔都是 `0x70`（读回已开也写）；`0xFE` 起是 `0xFE`、`0xFC`、`0xF8`、`0xF0`、`0x70`；空输出回 0 |
| `DSP-TOP-PWR` | F1 的判定：开发板实测 `SYS_STATUS0` `0x7002`、`0xFE02`，`0x0F00`、`0x8F02`、启动时的 `0x1002` | 开着、部分已关、已关、已关、开着；三个判定与表外值的名字 |
| `DSP-TOP-PWR` | 常量 | `0x8F`、`0x8F00`、`0x0F`、`0x0F00`、`0x80`、状态位起点 8、50 ms、5 µs |
| `DSP-TOP-PWR` | 停设备的写回逐项判 Cluster 块：快照写回顺序的全部项；偏移 `0x1000`、`0x11FC`、`0x1200`、`0x1410`、`0x1500`、`0x17FC` 与 `0x0FFC`、`0x1800`、`0x1C14`、`0x1E10`、`0x690`、`0x2400` | 43 个窗口块项里 Cluster2、Cluster3 各 10 项，其余不是 Cluster 块；前六个偏移分别落在 Cluster0、0、1、2、2、3，后六个不是 Cluster 块 |
| `DSP-MPO-AFBC cluster`（`hosttest_mpo`） | 停设备开电超时之后按窗口判电源域：开发板 F1 实测 `SYS_STATUS0` `0x0000FE02`、`0x00007002`，与 `0x00000F00` | `0xFE02` 时 Cluster1～3 关着、Cluster0 开着；`0x7002` 时全部开着；`0x0F00` 报父域 Cluster0 关着 |
| `DSP-TOP-PWR refs` | 两个口都关的输入（开发板实测的关停状态：口 0 `VP2` 待机、`PortPowerOff` 1；口 1 `VP1` 待机） | 翻页、叠加、光标、Gamma、3D、HDR 六类都只记录、不写 VOP2 寄存器，另有一条反向断言 |
| `DSP-TOP-PWR ensure` | 报告组件、`STARTED`、`STOPPED`、`PwrHeld`、上下文（普通线程、电源 IRP、F 状态 DDI、推迟点亮的工作项、表外值 4 与 `0xFFFFFFFF`）、适配器离开 D0；开发板实测 `F0 -> F1 done` 之后 `PwrHeld` 0、组件序 `0x1`、已 `STARTED`、回 D0 的电源 IRP | 开关为 0 时任何上下文都直接返回；电源 IRP 与 F 状态 DDI 没有持有时推迟、不调回调；普通线程取引用；已持有时直接点亮；已 `STOPPED` 或没有 `STARTED` 时直接返回（判在推迟之前）；工作项在适配器离开 D0 时一律放弃（只排在开关之后，已持有或已 `STOPPED` 也放弃；开关为 0 时工作项上下文同样直接返回），在 D0 时与普通线程相同；适配器离开 D0 的标志对其他上下文不起作用；表外值按普通线程；开发板实测的输入推迟 |

开发板实测的关停状态取自[显示器电源的测试](../../monitors/monitor-power/testing.md)。`SYS_PD_CTRL` 的起点用开发板实测的 0；两组 F1 读数取自显示器关闭后系统下发 F1 时的 `disp.pwr` 行（见 [platform.md](platform.md) 的"开发板读数"）。

主机单测只覆盖判定函数 `RkgDispCalcPwrEnsureDecide`。回 D0 推迟的点亮与适配器再进 D3 之间的交错（`PwrUpQueued`、`PwrUpAgain`、`PwrAdapterDown`、`PwrUpInActive` 在 `PwrWorkLock` 里的置清次序，D3 一侧按 `PwrUpInActive` 放行或等例程退出，回 D0 的电源 IRP 对 `PwrLock` 的零超时试取）只经代码推演，没有主机单测，开发板判据第 6 条是它的短复现。

## 开发板判据

设 `DisplayRtpm` 为 1 且 `VideoRtpm` 为 1（缺省 `VideoRtpm = 2` 驱动自管时 `RkgRtpmCompBuildAll` 保留视频按需上电表、不挂显示组件），重启 GPU 设备：

1. 启动行 `disp.pwr: display power component reported as component <k> (…)`；`components` 是 `Dev->RtpmHub.Tab.Count`：`VideoRtpm` 为 1 时等于视频节点数加 2，否则为 2。
2. 运行 `tools\board\monitor-power.ps1` 关闭显示器，等 60 s。最后一个口关停时有 `disp.pwr: port <n> power off: cluster power domains 0x<位> off before the standby in <us> us (…)`：按本板缺省归属，第一个口最后关停时位是 `0x0c`，行里的 `SYS_STATUS0 & 0x0C00` = `0x0C00`；第二个口最后关停时位是 `0x02`。另有 `cluster 0 is left on: the cluster window is attached to another video port …`（`vp0`）一行属正常。出现 `did not switch off within 50000 us` 的 `W` 行时记下整行（含 `OVL_PORT_SEL`）。日志应有 `disp.pwr: display controller idle (…)`；系统下发 F1 时有 `disp.pwr: F0 -> F1 done: only some cluster power domains are off (…), nothing is written`（Cluster0 开着）。F1 里没有 `SYS_STATUS0 bit … did not become` 的 `E` 行。
3. 唤醒显示器：没有蓝屏；日志有 `disp.pwr: active (…) waited <ms> ms` 与 `disp.pwr: F1 -> F0 done …`；两个口都按原模式点亮，Linkr 截图是桌面。适配器在关闭期间经过 D3 时，回 D0 的那一次有 `disp.pwr: active (power D0): not called in the adapter power irp …`（或 `PwrLock is held by another thread …`），随后有任一来由的 `disp.pwr: active (…) waited <ms> ms`：工作项自己取引用时来由是 `power D0`；显示器的子设备 D0 先取到引用时来由是 `port power on`，工作项随后判"已持有"，不再写 `waited` 行。`E` 行为 0。关闭与唤醒做两次。
4. 两个口都关着（Cluster 域已关）期间只取内核日志与 `SYS_PD_CTRL`、`SYS_STATUS0` 两个值（`disp.pwr` 行里已经写了），不运行会读窗口块的 `gpudiag` 子命令：读关着的 Cluster 块会使整机停止响应。
5. 系统在 60 s 内没有下发 F1 时记"系统没有下发 F1"（没有 PEP 的平台上的已知可能），不判失败，只核 `idle` 与 `active` 的配对。
6. 交错路径的短复现（开发板能让适配器连续两次经过 D3 与 D0 时做，例如两次睡眠唤醒，或第 2、3 步的关闭期间适配器经过 D3；本开发板的 S1～S3 被图形组件禁用）：两次之间不留间隔。通过：没有蓝屏 0x9F；`E` 行为 0。内核日志出现 `active (power D0): not called, the adapter left D0 …`、`active (power D0) returned after the adapter left D0 …` 或 `PwrLock is held by another thread …` 任一行，即说明走到了交错路径；出现 `power D3: … still running outside DxgkCbSetPowerComponentActive …` 而其后没有 `exited after` 行时，记例程挂住，取转储。都没有出现时记"没有走到交错路径"，不判失败。
7. 做完删去 `DisplayRtpm`，重启 GPU 设备。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-TOP-PWR:default-on`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。`DisplayRtpm` 暂不翻转缺省（仍为 0）：实测仅有一笔仅接第二个口的读数，缺少双口覆盖；且 `VideoRtpm` 缺省为 2（驱动自管）时合表为保留视频按需上电表不挂显示组件，先通过 `DSP-TOP-PWR:default-on` 切片（`Switches` 同设 `DisplayRtpm = 1`、`VideoRtpm = 1`）收集板上读数。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_pwr.c`、`gpu-win:driver/dispout_calc.c`、`gpu-win:driver/video_rtpm_calc.h` | — |
| `unit-core` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `unit-disp` | L2 | `pwsh -NoProfile -File test\run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `unit-kshim` | L2 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_disp` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `default-on` | 切片 | `DSP-TOP-PWR:default-on` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-29 | 30.0.1129.801 | 通过（仅第二个口接显示器）。`DisplayRtpm=1`，关显示器 60 秒再唤醒两次：`F1 -> F0 done in 0 us`，内核 E 行 0，唤醒后 Linkr 截图是桌面，没有 0x9F。另一个视频输出口仍在输出时不关簇电源域，写一行原因 `another video port is still outputting`。删去 `DisplayRtpm` 后 `port <n> power off` 0 行 |
| 2026-12-12 | 30.26.1212.2 | `DSP-TOP-PWR:default-on` 通过（开发板实测）。 |

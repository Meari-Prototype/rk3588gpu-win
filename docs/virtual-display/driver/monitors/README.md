---
id: VDP-DRV-MON
title: 显示器报告
paths:
  - idd/idd_vmon_policy.h
  - idd/rk3588idd.cpp
  - idd/ccd-topo.ps1
  - idd/vmon-log.ps1
  - idd/test/test-vmon-log.ps1
  - idd/test/idd_vmon_policy_test.cpp
  - idd/test/idd_edid_test.cpp
  - idd/test/test-vmon-identity.ps1
---
# 显示器报告

本模块用 IddCx 报告 1～4 台虚拟显示器：HDMI 类型，连接器号等于台号（0～3），每台带按设备硬件键 `Mode` 生成的 128 字节 EDID。三个模式回调都报同一张 28 项常用模式表，`Mode` 是首选模式（缺省 1920×1080@60）。报几台由 `Count` 决定。

## 职责

- 负责：4 个槽的显示器对象、连接器号、ContainerId、EDID 副本与显示器名；按台数到达与离开。
- 负责：三个模式回调把整张模式表报告给系统。
- 不负责：什么时候报告、报几台由哪个值决定，归[启用策略](../../config/policy/README.md)（`VDP-CFG-POL`）。
- 不负责：模式表与 EDID 的生成规则，归[模式配置](../../config/modes/README.md)（`VDP-CFG-MODE`）。
- 不负责：交换链的取帧、交还与拆除，归[交换链处理](../swapchain/README.md)（`VDP-DRV-SWAP`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 槽位与标识 | `VDP-DRV-MON-SLOT` | 4 个槽、连接器号、固定 ContainerId、每台的 EDID 副本与显示器名 | `idd/rk3588idd.cpp` 的 `kMonitorContainerIds`、`InitAdapter`、`CreateMonitor`、`ModeOfMonitor` |
| 到达与离开 | `VDP-DRV-MON-LIFE` | 按对账结果新建对象并报到达；先停取帧线程再报离开；到达失败只让该槽空着 | `idd/rk3588idd.cpp` 的 `ApplySlotPlan`、`CreateMonitor`、`DepartMonitor`；`idd/idd_vmon_policy.h` 的 `ReconcileSlots` |
| 模式回调与每台的副本 | `VDP-DRV-MON-MODES` | 解析监视器描述、缺省模式、目标模式三个回调；按两趟调用填整张表 | `idd/rk3588idd.cpp` 的 `IddParseMonitorDescription`、`IddMonitorGetDefaultModes`、`IddMonitorQueryModes`、`PlanModeListAndLog` |

## 槽位与标识

驱动有 4 个槽，每槽一个显示器句柄；槽号就是台号，也是 `IDDCX_MONITOR_INFO::ConnectorIndex`。`MaxMonitorsSupported` 固定报 4，实际报几台由 `Count` 决定，未报的槽就是"没接"。

| 台号 | 连接器号 | ContainerId 末字节 | EDID 序列号 | 显示器名 |
|---|---|---|---|---|
| 0 | 0 | 0x50 | 1 | `RK3588 VMon` |
| 1 | 1 | 0x51 | 2 | `RK3588 VMon 2` |
| 2 | 2 | 0x52 | 3 | `RK3588 VMon 3` |
| 3 | 3 | 0x53 | 4 | `RK3588 VMon 4` |

- ContainerId 前 15 字节各台相同，只有末字节按台号加 1。
- `idd/ccd-topo.ps1` 的 `$IddContainers` 按这 4 个 ContainerId 认台号，`-Mode query` 每行打印 `connector-<n>`；多条虚拟显示器路径在场时 `-Mode idd` 报错并提示用 `-IddLuid` + `-IddTargetId` 指定一条。
- Windows 按显示器集合恢复存过的拓扑，因此每台的标识必须固定：ContainerId 与 EDID 序列号都不随次数变化。

## 报告与离开的顺序

- 初始化、连接掩码变化、配置变化都经过同一处对账：纯函数按"要不要报、报几台、是否要重建、各槽现在有没有"给出每槽的动作。
- 先离开后到达。离开按台号从大到小，到达从小到大，台数变化时系统看到的位置不来回跳。
- `Count` 变大：新增的槽到达，已有的不动。`Count` 变小：多出来的槽离开。
- 重建（`Mode` 变了）：在场的槽全部离开，按新首选模式重新生成 EDID 后到达。
- `Presence` = 1 时整组到达、整组离开，不逐台判断。
- 某槽到达失败：该槽保持空，写一行 `MONITOR_CREATE slot=<i> failed` 或 `MONITOR_ARRIVE slot=<i> failed`，等下一次对账（掩码或配置变化）再试，不每 2 秒重试。

## 显示拓扑

- "只保留虚拟显示器"指：活动显示路径只有虚拟显示器一条，位于 (0,0)，为主屏。HDMI 显示驱动不在活动路径中。
- 此时 dwm 在 GPU 上合成整个桌面。本驱动只取帧后交还，不输出画面；HDMI 上没有画面。这条拓扑只用于旧路径排查。
- 此设置保存在 Windows 显示数据库中，重启和覆盖升级后保持。
- `install-resident.ps1` 建 / 升级本设备时不改显示拓扑：桌面的路径不变。新建的设备缺省启用，接着 HDMI 时按缺省策略（`Presence` = 1）不报告虚拟显示器，两个 HDMI 口与 Type-C 的 DP 输出都没接显示器时才出现。要切到这条拓扑，用下面的命令手动调 `ccd-topo.ps1`。

| `ccd-topo.ps1 -Mode` | 结果 |
|---|---|
| `query` | 只读：列出活动路径和数据库记录；对每条活动虚拟显示器路径另打印 target、monitorPath、ContainerId 与连接器号。 |
| `idd` | 只保留一台虚拟显示器，并存入数据库。 |
| `extend` | HDMI 显示驱动为主屏，虚拟显示器为扩展屏。 |
| `internal` | 应用数据库中的 internal 记录。只用于检查，不用于恢复。 |

加 `-DryRun` 时，脚本只验证，不应用。

> 注意：`SetDisplayConfig` 只在控制台会话（会话 1）中有效。通过 SSH（会话 0）直接运行 `ccd-topo.ps1` 会返回 5（`ERROR_ACCESS_DENIED`）。

切换到"只保留虚拟显示器"：在开发板的会话 1 里运行 `ccd-topo.ps1 -Mode idd -WaitSec 30`，日志里应有 `VERIFY ok` 与 `VERIFY-DB ok`。

## 日志

| 行 | 含义 |
|---|---|
| `ADAPTER_CAPS MaxMonitorsSupported=<n> slots=<n>` | 适配器初始化报的上限与槽位数（4）。 |
| `MONITOR_CREATE 0x… slot=<i> mode=<宽>x<高>@<刷新> edid=128B` | 新建一槽，带模式与 EDID 长度。 |
| `MONITOR_ARRIVE 0x… slot=<i> OsAdapterLuid=<LUID> OsTargetId=<n>` | 报到达。 |
| `MONITOR_STOP slot=<i>: waiting for the processing thread` | 离开前等在等取帧线程退出。 |
| `MONITOR_DEPART begin slot=<i>: processing thread stopped` | 线程已退出，调用 `IddCxMonitorDeparture` 之前。 |
| `MONITOR_DEPART 0x… slot=<i> (…)` | 离开完成，对象作废。 |
| `MONITOR_CLEANUP slot=<i> processing_thread=<0\|1> d0=<in-d0\|exiting\|exited>` | 显示器对象的清理回调：当时有没有取帧线程、设备处在 D0 退出的哪一步。 |
| `… slot=<i> failed` | 创建或到达失败：写返回码与该槽的去向。 |

## 代码位置

| 内容 | 位置 |
|---|---|
| 槽位数与标识：4 个槽、固定 ContainerId、连接器号 | `idd/idd_vmon_policy.h` 的 `kSlotCount`；`idd/rk3588idd.cpp` 的 `kMonitorContainerIds`、`CreateMonitor` |
| 到达与离开 | `idd/rk3588idd.cpp` 的 `ApplySlotPlan`、`CreateMonitor`、`DepartMonitor`、`IndirectMonitorContext::Retire`、`StopForDeparture` |
| 三个模式回调 | 同文件的 `IddParseMonitorDescription`、`IddMonitorGetDefaultModes`、`IddMonitorQueryModes`、`ModeOfMonitor` |
| 认台号（4 个 ContainerId 对连接器号） | `idd/ccd-topo.ps1` 的 `$IddContainers`、`Write-IddIdentity` |
| 开发板切片取驱动日志、按台汇总 | `idd/vmon-log.ps1`；自测 `idd/test/test-vmon-log.ps1` |
| 单元测试 | `idd/test/idd_vmon_policy_test.cpp`（`ReconcileSlots`）、`idd/test/idd_edid_test.cpp`（台号与模式表）；标识只取自常量表并与 `ccd-topo.ps1` 一致：`idd/test/test-vmon-identity.ps1` |

## 本目录的文件

- [design.md](design.md)：槽位与标识、到达与离开、每台的模式副本与设计选择。
- [testing.md](testing.md)：单元测试、开发板测试与验证记录。

## 边界

- EDID 的生成（纯函数）与时序来源见[模式配置](../../config/modes/README.md)；模式表、两趟调用与 `MODE_LIST` 日志见同一文档；什么时候报告见[启用策略](../../config/policy/README.md)。
- 交换链取帧在[交换链处理](../swapchain/README.md)。本驱动不跟随 HDMI 口报告第二台显示器。

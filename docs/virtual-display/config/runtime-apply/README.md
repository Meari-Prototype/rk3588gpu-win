---
id: VDP-CFG-APPLY
title: 运行时生效
paths:
  - idd/idd_vmon_policy.h
  - idd/rk3588idd.cpp
  - idd/test/idd_vmon_policy_test.cpp
  - idd/test/test-vmon-config.ps1
  - idd/test/run.ps1
  - idd/vmon-config.ps1
---
# 运行时生效

本模块让 `Presence`、`Count`、`Mode` 三个值在设备启用时改了就生效：驱动每 2 秒重读一次配置，按差异增减或重建虚拟显示器，不停用设备、不重启宿主进程、不报严重错误。

## 职责

- 负责：每 2 秒读一次设备硬件键里的三个值，与上一次生效的配置比较。
- 负责：有差异时增减槽位或重建在场的显示器，处理完写两行日志。
- 负责：读配置失败时保持当前配置，不因为一次读失败把虚拟屏撤掉。
- 负责：板上配置脚本 `vmon-config.ps1` 的写值与等待生效。
- 不负责：值怎么解析、缺省值是多少，归[启用策略](../policy/README.md)（`Presence`、`Count`）与[模式配置](../modes/README.md)（`Mode`）。
- 不负责：台号、连接器号、ContainerId 与每台的 EDID 副本，归[显示器报告](../../driver/monitors/README.md)（`VDP-DRV-MON`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 配置读取、差异与读失败 | `VDP-CFG-APPLY-DIFF` | 读三个值；与上一次生效的配置比较；读失败时保持当前配置并去重写原因；维护代数 | `idd/rk3588idd.cpp` 的 `ReadVmonConfig`、`LogVmonConfigRead`、`VmonConfigTick`；`idd/idd_vmon_policy.h` 的 `DiffConfig`、`ReadFailWatch`、`ConfigTickPlan`、`PlanConfigTick` |
| 定时器、对账与采样分工 | `VDP-CFG-APPLY-POLL` | 定时器只读配置；对账与 0xE03 采样各是一项线程池工作；一项阻塞不挡另一项；起停与日志；GPU 侧连接变化通知（CPU 事件）及 2 秒后备 | `idd/rk3588idd.cpp` 的 `StartVmonPoll`、`StopVmonPoll`、`VmonPollTick`、`VmonApplyWork`、`VmonSample`、`VmonTick`、`EnsureVmonNotify`、`ResetVmonNotify`、`VmonNotifyLoop`、`RequestVmonCycle`；`idd/idd_vmon_policy.h` 的 `PollWork`、`SampleHandoff`、`VmonNotify` |
| 板上配置脚本 | `VDP-CFG-APPLY-SCR` | 改三个值；等驱动写出取值匹配的 `VMON config applied` 行；区分生效、已保存、超时与拒绝 | `idd/vmon-config.ps1` |

## 配置项

三个值都在设备的硬件键（`HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>\Device Parameters`）下，改值不需要停用设备：

| 值 | 类型 | 缺省 | 运行时改它会发生什么 |
|---|---|---|---|
| `Presence` | REG_DWORD | 1 | 0 → 1：清掉已读到的连接序号，本周期紧接着按连接掩码决定整组去留；1 → 0：整组到达。 |
| `Count` | REG_DWORD | 1 | 变大：新增的槽到达，已在场的槽不动；变小：多出的槽离开（台号从大到小），其余不动。 |
| `Mode` | REG_SZ | `1920x1080@60` | 在场的槽全部离开，按新模式重新生成 EDID 后到达。 |

- 值不存在、类型不对、取值超范围时都按缺省生效（`Presence` 按 1、`Count` 按 1、`Mode` 按缺省）。初始化时另写一行原因；运行时写 `VMON config observed` 行（带每个值的来源与类型），值变成类型不对时另写一行与初始化同格式的原因，同一结果只写一次。
- 三个值分三次读，注册表读不是原子的。脚本连续写两个值时，一个周期可能读到一新一旧，对账按读到的组合做一次；下一个周期读到一致的值再对一次。驱动内存里的配置不会出现改了一半的状态。

## 生效时机与延迟

1. 适配器初始化完成时报一组（`Presence` = 0）或等第一次检测（`Presence` = 1），随后启动每 2 秒一次的定时器与连接变化通知线程。两种 `Presence` 下两者都起。
2. 定时器回调只读注册表里的三个值，再派出两项线程池工作：对账与 0xE03 采样。GPU 在显示口接上或拔掉时置位 CPU 事件，通知线程到达即派同一对工作，采样不必等到下一个 2 秒周期。
3. 同一项工作上一次没做完时，本周期不再派这一项；定时器仍然读配置。
4. 对账先处理配置，再等本周期的掩码，最多等 500 毫秒。等不到时掩码保持上一次判断，配置仍然生效。
5. 写注册表到屏上变化最长约 2 秒，加一次对账的时间。重建 4 台时每台一次 `IddCxMonitorCreate` 与 `IddCxMonitorArrival`。
6. 初始化读到的配置记为第 0 代；每次差异处理完代数加 1。代数只在配置变化时变，脚本凭它确认写入的值已经生效。
7. 连接变化通知不可用（系统没开 `KMD_SIGNAL_CPU_EVENT`、驱动版本旧、D3DKMT 调用失败）或 GPU 设备重启（LUID 变了）时退回每 2 秒的采样，注册失败每 30 秒重试一次。

| 状态 | 轮询的行为 |
|---|---|
| 渲染适配器已退到 WARP | 定时器与交换链无关，仍然读配置、派对账。WARP 上的取帧线程在每轮取帧前检查停止请求，连续有帧时离开也不等。 |
| 宿主进程刚重启 | 初始化读到的配置是比较的起点，第一个周期在定时器启动 2 秒后。之后写的值同样在两个周期内生效。 |

- 0xE03 的往返（打开 GPU 适配器、发 Escape）不返回时，对账不受影响。定时器在它超过两个周期后写一行 `VMON 0xE03 sample still running after <毫秒> ms`，返回时写 `finished after`。
- 显示器到达或离开不返回时（例如 `IddCxMonitorDeparture` 不返回），对账做不完，新配置要等它返回才生效。定时器仍然读配置：读到新值写一行 `VMON config observed … (reconcile busy: …)`，两个周期后写 `VMON reconcile still running after <毫秒> ms`。这时用 `vmon-config.ps1 -Restart` 重启设备。
- 离开一台时，日志在等线程退出前写 `MONITOR_STOP`，调用 `IddCxMonitorDeparture` 前写 `MONITOR_DEPART begin`。停住时最后一行说明停在哪一步。

## 板上脚本

`vmon-config.ps1` 随驱动包分发：`idd\build.ps1` 把它放在包根，`install-idd.ps1` 装包时拷到 `C:\rock5t\idd\`。它写三个值，等驱动写出取值匹配的 `VMON config applied` 行，全程不停用设备、不重启宿主进程。

| 参数 | 作用 |
|---|---|
| `-Show` | 不给参数时即此形态：打印三个值的原值与类型、设备状态、日志里最后一行 `applied`。只读，退出码 0。 |
| `-Presence 0\|1` | 写 `Presence`，REG_DWORD。 |
| `-Count 1..4` | 写 `Count`，REG_DWORD。 |
| `-Mode <宽>x<高>@<刷新>` | 写 `Mode`，REG_SZ。 |
| `-Reset` | 删掉三个值，驱动回缺省。不能与前三个参数合用。 |
| `-Restart` | 写完对在场的 `RK3588IDD` 设备运行 `pnputil /restart-device`。退路。 |
| `-WaitSec <秒>` | 等 `applied` 行的秒数，缺省 10。 |
| `-DryRun` | 只打印要做的事，不写注册表、不运行 `pnputil`。它没有写入时刻，等待时读整份最新日志，可能回 `RESULT: TIMEOUT`（退出码 1）。 |
| `-LogDir <目录>` | 驱动日志目录，缺省 `C:\rock5t\idd\logs`。 |
| `-AssumeDisabled` | 自测用：把设备当成停用，只与 `-DryRun` 合用。 |

- 写设备硬件键（`HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>\Device Parameters`）要管理员权限；`-Show` 与 `-DryRun` 不写注册表，不需要管理员权限。
- 脚本不拼注册表路径：用 `CM_Open_DevNode_Key`（`CM_REGISTRY_HARDWARE`）打开在场设备的硬件键，与驱动的 `WdfDeviceOpenRegistryKey`（`PLUGPLAY_REGKEY_DEVICE`）是同一个键 [参考: ext-src\windows-driver-docs-develop\driver-isolation.md:57-63]。首行 `=== vmon-config key=<路径>` 写所开键的内核路径（`\REGISTRY\MACHINE\SYSTEM\ControlSet001\Enum\<设备实例路径>\Device Parameters`）；没有设备时写 `none`，键打不开时写 `none (<原因>)`，原因带 `CONFIGRET` 名字与取值。
- 写值或删值之后从硬件键读回三个值，写一行 `readback presence=<值> count=<值> mode=<值>`，不在的值写 `-`。板上判据凭它核对写进去的确实在这个键里。
- 写之前按驱动的范围校验：`Presence` 0～1、`Count` 1～4；`Mode` 的格式、宽高 64～4095、刷新率 10～240 Hz 与驱动相同，见[模式配置](../modes/README.md)的"开关"表。像素时钟上限脚本不算：它取决于生成出来的详细时序，驱动算得准。驱动拒绝时脚本把日志里的 `Mode raw value … rejected` 一行原样打出。
- 只认写入时刻之后的行：脚本记下写入前最新那个 `rk3588idd-<pid>.log` 的字节数，只看之后追加的部分；宿主进程换了文件名时看新文件的全部。取值只比这次写了的字段。
- 设备停用、或设备在场但有问题码（驱动没在运行）时只写值，值在设备启用或启动后生效。
- 生效配置不变时，驱动不产生新行（配置没变就没有差异）。脚本不等日志，按以下条件直接报 `RESULT: applied … (unchanged)`，前一行写 `INFO: the effective config is unchanged`：
  - 写值：键里原有的值与这次要写的相同，且最新日志里最后一行 `applied` 的取值相符。
  - `-Reset`：键里原有的三个值按驱动规则都折算成缺省，且最后一行 `applied` 是 `presence=1 count=1 mode=1920x1080@60`。折算规则与驱动相同：值不存在、类型不对、取值超范围、`Mode` 解析失败或像素时钟超限，都按缺省。
  - 带 `-Restart` 时不采用这条，仍然重启设备并等新宿主的 `applied` 行。
- 原值折算后不是缺省，或最后一行 `applied` 与缺省不符时，`-Reset` 删值后等驱动写出取值为缺省的 `applied` 行。只认等待期间最后一行 `applied`。

| `RESULT` 行 | 含义 |
|---|---|
| `RESULT: applied gen=<g> presence=… count=… mode=… reported=<k>` | 驱动已按写入的值生效，各项取自驱动日志的那一行。 |
| `RESULT: saved (device disabled; applies when enabled)` | 设备停用，值已写进注册表。 |
| `RESULT: saved (device not running: problem <n>; applies when it starts)` | 设备在场但有问题码，驱动没在运行。值已写进注册表，设备启动后生效。 |
| `RESULT: TIMEOUT (no 'VMON config applied' within <s> s; rerun with -Restart)` | 等到超时。上一行 `last applied:` 是驱动最后报的取值。 |
| `RESULT: REJECTED (<原因>)` | 取值不合格（退出码 4），或驱动拒绝了 `Mode`（退出码 1，原因取自驱动日志）。 |

| 退出码 | 情况 |
|---|---|
| 0 | 生效、已保存或只查看。 |
| 1 | 超时；驱动报的值与写入不同；驱动拒绝了 `Mode`。 |
| 2 | 环境问题：不是管理员；写值时没有设备，或没有日志目录。 |
| 4 | 用法错误或校验不过。 |

- `-Restart` 是退路：设备重启后虚拟屏全部消失再出现，宿主进程也换一个，等于一条命令版的"停用再启用"。

## 日志

| 行 | 含义 |
|---|---|
| `VMON config gen=<g> presence=<p> count=<c> mode=<w>x<h>@<r> (changed: <字段>)` | 对账发现配置与上一次生效的不同。括号里是变了的字段，取自 `presence`、`count`、`mode`，按这个顺序用逗号分隔。 |
| `VMON config applied gen=<g> presence=<p> count=<c> mode=<w>x<h>@<r> reported=<k>` | 差异已处理完。`k` 是现在报着的台数，到达失败的槽不算。 |
| `VMON config observed presence=… count=… mode=… read_failed=… status=0x… source presence=<来源>/type <t> count=… mode=… (reconcile queued)` | 定时器读到的值与上一周期不同（生效值、读失败、或某个值的来源、类型、长度变了），已派出对账。 |
| `VMON config observed … (reconcile busy: …)` | 读到了新值，但上一次对账未做完；它做完后的下一个周期按新值对账。 |
| `VMON reconcile still running after <毫秒> ms (…)` | 一次对账超过两个周期未做完，每次对账最多一行。 |
| `VMON reconcile finished after <毫秒> ms` | 上面那次对账做完了。 |
| `VMON 0xE03 sample still running after <毫秒> ms (…)` | 一次 0xE03 往返超过两个周期未返回。配置仍然生效，掩码保持上一次判断。 |
| `VMON 0xE03 sample finished after <毫秒> ms` | 上面那次往返返回了。 |
| `VMON display change notification: CPU event registered on adapter <LUID> (kind 0x10); 0xE03 samples follow it, the <n> ms timer stays as fallback` | 连接变化通知已注册：GPU 在显示口接上或拔掉时置位这个 CPU 事件。 |
| `VMON display change: the GPU signaled the CPU event, sampling 0xE03 now` | 收到一次连接变化，立即采一次 0xE03 与对账。 |
| `VMON display change notification unavailable: <步> failed 0x<状态> on adapter <LUID>; 0xE03 samples stay on the <n> ms timer, the registration is retried after <n> ms` | 通知建不起来（系统没开特性、驱动旧、D3DKMT 调用失败）。同一个结果只写第一次；恢复时再写一行注册成功。 |
| `VMON config read failed (device hardware key: …): keeping the current config (…)` | 三个值里有"找不到"以外的读失败：写对象、字段、返回码与当前配置。 |

## 代码位置

| 内容 | 位置 |
|---|---|
| 纯函数：配置快照、差异、读失败记账、一次巡检的计划 | `idd/idd_vmon_policy.h` 的 `VmonConfig`、`DiffConfig`、`ReadFailWatch`、`ConfigTickPlan`、`PlanConfigTick` |
| 纯函数：工作是否在进行与超时、掩码读数的交接 | `idd/idd_vmon_policy.h` 的 `PollWork`、`SampleHandoff`、`kSampleWaitMs` |
| 驱动侧：定时器回调、对账工作、采样工作 | `idd/rk3588idd.cpp` 的 `StartVmonPoll`、`StopVmonPoll`、`VmonPollTick`、`VmonApplyWork`、`VmonTick`、`VmonSample` |
| 驱动侧：读配置（初始化与定时器共用）、差异对账、两行日志 | 同文件的 `ReadVmonConfig`、`LogVmonConfigRead`、`VmonConfigTick`、`LogConfigApplied`、`FinishInit` |
| 槽位对账与到达 / 离开的执行 | 同文件的 `ApplySlotPlan`、`CreateMonitor`、`DepartMonitor` |
| 单元测试 | `idd/test/idd_vmon_policy_test.cpp`（含 `TestPollHandoff`）与 `idd/test/test-vmon-config.ps1`（板上脚本），运行 `pwsh -NoProfile -File idd\test\run.ps1` |
| 板上配置脚本 | `idd/vmon-config.ps1`，随包分发，安装后位于 `C:\rock5t\idd\` |

## 本目录的文件

- [design.md](design.md)：配置差异、对账与采样的分工、读失败处理、脚本的等待逻辑与设计选择。
- [testing.md](testing.md)：单元测试、开发板测试与验证记录。

## 边界

- 值怎么解析、缺省值与范围，归[启用策略](../policy/README.md)与[模式配置](../modes/README.md)。
- 台号、连接器号、ContainerId 与每台的 EDID 副本，归[显示器报告](../../driver/monitors/README.md)。
- 0xE03 的掩码与序号来自 GPU 内核驱动的[热插拔](../../../display/monitors/hotplug/README.md)模块；本模块只读它的结果。
- 交换链的取帧与交还，归[交换链处理](../../driver/swapchain/README.md)。

---
id: VDP-CFG-POL
title: 启用策略
paths:
  - idd/idd_vmon_policy.h
  - idd/rk3588idd.cpp
  - idd/ccd-topo.ps1
  - idd/test/idd_vmon_policy_test.cpp
  - idd/test/run.ps1
---
# 启用策略

本模块决定虚拟显示器什么时候向系统报告、报告几台：两个 HDMI 口与 Type-C 的 DP 输出都没接显示器时报告（缺省），或设备启用后就报告；台数由 `Count` 决定（1～4）。设备停用后，虚拟显示器一定消失。判断这三处接没接要发 0xE03 查询，用的适配器在适配器初始化选定后确定，之后每个周期按需重新找；报告前要连续两次查到三处都没接，插拔时的短暂抖动不会让虚拟屏闪现。

## 职责

- 负责：解析 `Presence` 与 `Count`；按连接掩码与配置决定整组到达、离开；按台数对账槽位；发 0xE03 查询并维护它用的适配器 LUID。
- 不负责：`Mode` 的解析与 EDID，归[模式配置](../modes/README.md)（`VDP-CFG-MODE`）。
- 不负责：每 2 秒读配置、差异对账与采样分工，归[运行时生效](../runtime-apply/README.md)（`VDP-CFG-APPLY`）。
- 不负责：每台显示器的对象、标识与 EDID 副本，归[显示器报告](../../driver/monitors/README.md)（`VDP-DRV-MON`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 启用状态机与台数对账 | `VDP-CFG-POL-STATE` | 解析 `Presence`、`Count`；到达去抖与离开；按台数给出每槽的到达 / 离开动作 | `idd/idd_vmon_policy.h` 的 `ParsePresence`、`ParseCount`、`ReconcileSlots`、`VmonState`；`idd/rk3588idd.cpp` 的 `VmonTick` |
| 0xE03 查询与适配器账本 | `VDP-CFG-POL-ESC` | 打包与解析 0xE03 的请求和回包；在 GPU 重启或晚启动后重新找到 GPU 的适配器 | `idd/idd_vmon_policy.h` 的 `EscAdapter`、`EscAdapterFromInit`、`BuildDispStateRequest`、`ParseDispStateReply`；`idd/rk3588idd.cpp` 的 `ReadDispState`、`FindOurGpuLuid` |

## 开关

两个值都在设备的硬件键（`HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>\Device Parameters`）下，类型均为 REG_DWORD。

| 值 | 取值 | 行为 |
|---|---|---|
| `Presence` | 1（缺省） | 只在两个 HDMI 口与 Type-C 的 DP 输出都没接显示器时报告；任一处接上就撤掉，都拔掉再回来。连接掩码的位见[热插拔的连接态查询](../../../display/monitors/hotplug/design.md#dsp-mon-hpd-conn-连接态查询)：bit0、bit1 两个 HDMI 口，bit2 DP 输出。 |
| | 0 | 适配器初始化完成后就报告虚拟显示器。要常驻一台扩展屏时用这个值。 |
| `Count` | 1（缺省）～4 | 报告几台。台号 0 到台数减一，连接器号与 ContainerId 见[显示器报告](../../driver/monitors/README.md)。 |

- `Presence` 缺省 1 的理由：不接显示器的开发板装完就有桌面，远程桌面可直接连上；接着显示器的用户看不到多余的屏，窗口不会开在看不见的地方。设备管理器里停用仍是"一定没有"。
- `Count` 的上限是 4：远程桌面通常 1～2 台、多屏办公 3～4 台；4 台 1920×1080 的交换链约 100 MB（每台按 3 块缓冲估），接近 GPU 段 1 的 256 MiB 上限的一半，更多台或更高分辨率要先在开发板上量。WDDM 的上限是 16，不构成约束。
- 配置放设备硬件键：它按设备实例存放，宿主进程被 UMDF 换掉后仍在，与这个设备的其它配置在同一处。

## 旧位置的迁移与读取回退

旧版本把两个值与 `Mode` 放在机器级键 `HKLM\SOFTWARE\RK3588\VirtualMonitor`。升级后驱动把旧位置当作"设备硬件键里缺的值的来源"：每个值先读硬件键，硬件键里没有这个值时才读旧位置；硬件键里有值（合法或类型不对）就用新值。

- 硬件键能按读写打开、且迁移标记 `VmonConfigMigrated`（REG_DWORD，值 1）不在时，驱动按下面的次序搬一次：
  1. 打开旧位置的键读三个值；旧键不在时没有可搬的。
  2. 硬件键里已经有这个值的，保持新值：用 `idd\vmon-config.ps1` 或安装后手工写过的值优先。
  3. 硬件键里缺、旧位置里是合法值的，按原类型与原内容写进硬件键。
  4. 旧位置的值类型不对或读失败的不搬，写一行原因（对象、字段与返回码）。
  5. 三个值都处理完、且没有打开或写入失败时写标记 `VmonConfigMigrated` = 1。
- 只能按只读打开硬件键（读写打开失败）时不写标记，读路径每次都回退旧位置：硬件键里有值用新值，没有就按旧键的取值与类型处理；旧键也不在就按缺省。之后每次 2 秒重读都这样做，直到某次能按读写打开并完成迁移。
- 能写但打开旧键或写某个值失败时同样不写标记（只写原因日志），下一次 2 秒重读再试；本次读仍按上面的回退读，不因迁移失败回缺省。
- 旧位置的值不删：升级前的设置留作记录，由管理员自行清理；卸载脚本仍会删掉整个旧键。迁移写汇总日志 `VMON config migrated from …`，记搬了几项、已有几项、缺几项、坏几项与两个返回码；打开或写入失败另写一行，带对象（哪个键）、字段与返回码。

## 配置怎么读

- 生效时机：适配器初始化时读一次，之后由每 2 秒一次的定时器重读、按差异对账。改值不停用设备、不重启宿主进程，最多约 2 秒生效。做法见[运行时生效](../runtime-apply/README.md)。
- 读法：`WdfDeviceOpenRegistryKey` 以 `PLUGPLAY_REGKEY_DEVICE` 打开设备硬件键，先按读写打开（迁移要写值），没有写权限时退到只读。宿主进程 WUDFHost 的运行身份没有核实过，不假定它一定能写：只能只读打开时按上一节回退旧位置，迁移不写标记，留到能写的一次。
- 设备硬件键的路径是 `HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>\Device Parameters`，设备实例路径用 `Get-PnpDevice` 查。驱动用 `WdfDeviceOpenRegistryKey`（`PLUGPLAY_REGKEY_DEVICE`）打开它；用户态程序用 `CM_Open_DevNode_Key`（`CM_REGISTRY_HARDWARE`）打开同一个键，`idd\vmon-config.ps1` 即按这种方式定位在场设备的硬件键 [参考: ext-src\windows-driver-docs-develop\driver-isolation.md:57-63]。值写在设备实例键本身（不带 `Device Parameters`）上时驱动读不到：配置不生效，日志也没有 `VMON config observed` 行。
- 键或值不存在：按缺省（`Presence` = 1、`Count` = 1），来源记 missing，不写原因日志。视为不存在的返回码有三个：0xC000000F STATUS_NO_SUCH_FILE、0xC0000034 STATUS_OBJECT_NAME_NOT_FOUND、0xC000003A STATUS_OBJECT_PATH_NOT_FOUND。
- 值不存在时读值回 0xC0000034（开发板实测）。硬件键本身随设备存在，缺省安装即如此。
- 每个值用一块 256 字节的缓冲读（`WdfRegistryQueryValue`，同时取回类型与长度），再按返回值、类型与长度分为四类（`idd/idd_vmon_policy.h` 的 `ClassifyRegRead`）：

  | 类 | 条件 | 处理 | 日志的来源 |
  |---|---|---|---|
  | 有效 | 读成功，类型 REG_DWORD 且长度 4 字节 | 按取值处理 | value，或取值不合法时 bad-value |
  | 不存在 | 返回上面三个码之一 | 按缺省，不写原因 | missing |
  | 类型不对 | 读成功但类型或长度不符；或值比缓冲还长 | 按缺省，写一行原因（键、字段、类型、长度、返回码）：初始化时写；设备启用后每 2 秒的重读在某个值变成类型不对（或类型、长度又变了）时写，同一结果只写一次 | bad-type |
  | 读失败 | 其它返回码（路径被拒、拒绝访问等） | 见下一条 | read-error |

- 类型写错的短值（例如 REG_SZ "10"，6 字节）在 256 字节的缓冲里照样读成功，按类型判为"类型不对"，不算读失败。值比缓冲长时 WDF 返回哪个码，本机没有 WDF 文档；分类不依赖某一个码：回报的长度大于缓冲即判"类型不对"，0x80000005 STATUS_BUFFER_OVERFLOW 与 0xC0000023 STATUS_BUFFER_TOO_SMALL 两个码也判"类型不对"。
- 读失败：初始化时按缺省，另写一行原因日志，带打开与读取的返回码；设备启用后每 2 秒的重读遇到读失败则保持当前配置，同一个返回码只写第一次。只有这一类会让重读保持当前配置；类型不对的值按缺省，同一周期里改的其它值仍然生效。
- `Presence` 大于 1、`Count` 为 0 或大于 4：按缺省（`Presence` = 1、`Count` = 1），各写一行原因日志。
- 设备软件键里的四个 REG_DWORD 开关 `NoSetRenderAdapter`、`UseSystemBuffer`、`GpuInstancesPerHost`、`InjectWarpDeviceFailures`（失败注入，只用于测试）按同一套分类读：只有有效值才用，其余按缺省；类型不对与读失败各写一行 `REG_SWITCH <名字> …` 原因。

## 日志

| 行 | 含义 |
|---|---|
| `VMON presence=<n>` | 适配器初始化读到的策略值、打开与读取的返回码、类型、长度、原值与来源（value / missing / read-error / bad-type / bad-value）。 |
| `VMON presence=<n>: device hardware key Presence is type <t>, <n> bytes (read=0x…) …` | 值存在但不是 4 字节的 REG_DWORD，按缺省 1。`Count` 与 `Mode` 有同样的一行。初始化时写；设备启用后值变成类型不对时也写，同一结果只写一次。 |
| `VMON presence=1: cannot read Presence (open=0x… read=0x…)` | 读失败但不是"找不到"：两个返回码，按缺省 1。 |
| `VMON count=<n>` | 适配器初始化读到的台数、打开与读取的返回码、原值与来源。 |
| `VMON count=<n>: … using 1` | 读失败或取值不合法时的原因。 |
| `VMON config: the device hardware key cannot be opened for writing (object: device hardware key; field: open for KEY_READ\|KEY_WRITE; error=0x…) …` | 读写打开失败、退到只读：本次不写迁移标记，硬件键里缺的值每次读都回退旧位置。 |
| `VMON config: Presence/Count/Mode read from the old key … (legacy read fallback)` | 初始化时这次读有哪些值来自旧位置。 |
| `VMON config migration: cannot write … (object: device hardware key; field: …; error=0x…) …` | 迁移时写硬件键失败：不写标记，下一次读再试，本次读回退旧位置。 |
| `VMON config migrated from …` | 迁移汇总：搬了几项、已有几项、缺几项、坏几项、旧键打开与标记写入的返回码。 |
| `REG_SWITCH <名字> read=0x… type=<t> length=<n> source=<来源> value=<v>` | 设备软件键开关的读取结果；类型不对或读失败时另有一行原因。 |
| `VMON poll started` | 每 2 秒一次的定时器已启动（连接变化通知可用时它只作后备）。`VMON poll not started` 表示创建失败，配置要停用再启用设备才生效。 |
| `VMON display change notification: CPU event registered on adapter <LUID> (kind 0x10); 0xE03 samples follow it, the <n> ms timer stays as fallback` | GPU 侧连接变化通知已注册：驱动在显示口接上或拔掉时置位这个 CPU 事件，采样线程到达即查 0xE03。 |
| `VMON display change: the GPU signaled the CPU event, sampling 0xE03 now` | 收到一次连接变化。 |
| `VMON display change notification unavailable: <步> failed 0x<状态> on adapter <LUID> …` | 通知建不起来（系统没开 `KMD_SIGNAL_CPU_EVENT`、驱动旧、D3DKMT 调用失败），退回 2 秒定时器并按 30 秒重试；同一结果只写第一次。 |
| `VMON arrival (connected mask 0x…)` | 整组报告虚拟显示器（随后每台一行 `MONITOR_CREATE` / `MONITOR_ARRIVE`）。 |
| `VMON arrival pending (connected mask 0x00000000 seq <s>)` | 第一次看到三处都没接，等下一次检测确认。 |
| `VMON departure (connected mask 0x…)` | 整组撤掉虚拟显示器（随后每台一行 `MONITOR_DEPART`）。 |
| `VMON 0xE03 adapter <旧> -> <新> (<原因>)` | 发 0xE03 的适配器换了 LUID。原因写这次为什么重新枚举：上一次的通道返回码，或从未找到过。 |
| `VMON 0xE03 adapter not found (<原因>)` | 重新枚举一遍也没找到本 GPU。同一个结果只写第一次，之后只计数。 |
| `VMON render adapter found late: <LUID>; SetRenderAdapter <called\|skipped (…)>` | 初始化时没找到 GPU、轮询时找到，且没报过显示器：记为渲染适配器并换或跳过（`NoSetRenderAdapter=1`、回退 WARP）。 |
| `VMON 0xE03 read failed …` | 读失败的原因（通道与内核返回码），同一个结果只写第一次。 |
| `VMON 0xE03 readable again after <n> failed reads` | 连续失败后恢复。 |

## 代码位置

| 内容 | 位置 |
|---|---|
| 状态机（纯函数）：`Presence` 与 `Count` 解析、槽位对账、到达 / 离开判定（含到达去抖）、0xE03 适配器账本、失败去重；0xE03 请求打包与回包解析 | `idd/idd_vmon_policy.h` |
| 驱动侧：读 `Presence` 与 `Count`、轮询定时器、按对账结果逐槽到达 / 离开、按需重新枚举 0xE03 用的适配器 | `idd/rk3588idd.cpp` 的 `IddAdapterInitFinished`、`FinishInit`、`VmonTick`、`FindOurGpuLuid`、`ApplySlotPlan`、`CreateMonitor`、`DepartMonitor`、`ReadDispState` |
| 认台号（4 个 ContainerId 对连接器号） | `idd/ccd-topo.ps1` 的 `$IddContainers`、`Write-IddIdentity` |
| 单元测试 | `idd/test/idd_vmon_policy_test.cpp`，运行 `pwsh -NoProfile -File idd\test\run.ps1` |

## 本目录的文件

- [design.md](design.md)：工作原理、状态机、0xE03 适配器账本与设计选择。
- [testing.md](testing.md)：单元测试、开发板判据、真插拔与验证记录。

## 边界

- 不管分辨率与 EDID，归[模式配置](../modes/README.md)；不管装包与安装开关，归[安装选项](../install-options/README.md)。
- 台号与连接器号、ContainerId、每台的 EDID 副本归[显示器报告](../../driver/monitors/README.md)。
- 两个口连接态的判定与 `HpdForceMask` 属于 GPU 内核驱动的[热插拔](../../../display/monitors/hotplug/README.md)模块。本模块只读 0xE03 的结果。
- 交换链在报告到达后由系统分配，取帧与交还见[交换链处理](../../driver/swapchain/README.md)。

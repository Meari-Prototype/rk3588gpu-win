---
id: KMD-DIAG-REG
title: 注册表参数
paths:
  - driver/log.c
  - driver/device.c
  - driver/engine.c
  - driver/dispout_core.c
  - driver/dispout.h
  - driver/rk3588gpu.inf
  - driver/rk3588gpu-mcdm.inf
---
# 注册表参数

驱动从两处注册表键读取启动参数：服务键的 `Parameters` 子键（驱动包 INF 写入的只读缺省值）与服务的持久状态键（驱动运行时写回的值）。本模块是全部注册表开关的总表：只记名字、类型、缺省值、生效时机与所属模块；参数起什么作用写在使用它的模块里。

## 职责

- 负责：维护参数总表（名称、类型、缺省值、生效时机、所属模块的链接）；定义读取通道与两个读取时机；说明驱动写回的值（一次性开关写回的 0、`SavedLog`）在持久状态键。
- 不负责：参数的效果，归总表每行链接的模块；服务的注册与 INF 写的缺省值的形式，归[构建变体](../../lifecycle/build-variants/README.md)与[驱动加载与卸载](../../lifecycle/driver-entry/README.md)。

## 组成

本模块不划分微模块，按读取通道、时机与总表分节。总表见 [reference.md](reference.md)。

## 读取通道

两处键的位置都由系统按驱动对象给出（`IoOpenDriverRegistryKey` 的 `DriverRegKeyParameters` 与 `DriverRegKeyPersistentState`），驱动不拼路径。之后所有读取走同一组函数（`GpuRegOpenParameters`、`GpuRegOpenPersistentState`、`GpuRegQueryULongSwitch`、`GpuRegQueryULong`、`GpuRegQueryString`、`GpuRegQueryServiceString`，`driver/log.c`）。开关先读持久状态键、没有再读参数键。读 DWORD 只认 `REG_DWORD` 且长度 4；读字符串接受 `REG_SZ` 与 `REG_EXPAND_SZ`，原样取出、不展开环境变量、去掉结尾 NUL。不是 `PASSIVE_LEVEL` 时一律读不了。

## 两个读取时机

| 时机 | 读哪些 |
|---|---|
| 驱动加载（`DriverEntry`，PASSIVE） | `LiveLog`、`LogFileMaxMB`、`LogFilesKeep`、`GpuDisplay`、`SetTimings`、`ConnChange`、`PostComp`、`FlipTrace`、`HwSch`、`HwFlipQueue`、`Vrr`、`PeriodicFrame`、`DisplayEngineReset`、`NewDdiStubs`、`FeatureProbe`、启动项标记 `RKGPUDISPLAY`；完整清单见 [reference.md 的时机表](reference.md#时机) |
| 设备启动（`StartDevice`，PASSIVE，每次一次） | 其余全部，`StartFailAt` 最先读，其余在 `GpuReadStartParams` 与 `RkgEngineApplyParams` 里读 |

设备启动只读一次：从 D3 回到 D0 走“从内存重装”的路径，不再读注册表。改设备启动时读的开关要重启设备；改驱动加载时读的开关要重新加载驱动。键打不开时全部按缺省值走，并记一行警告。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/log.c` | 驱动对象与服务键路径副本、打开参数键与持久状态键、读 DWORD 与字符串、按"持久状态的撤销值只对参数键里的 2 作数、过期即删"读开关、写回持久状态键（`SavedLog` 与一次性开关的 0） |
| `driver/device.c` | `GpuReadStartParams` 读全部启动参数；`GpuReadStartFailAt` 读注入点；`GpuClockSelect` 取频率 |
| `driver/engine.c` | `RkgEngineApplyParams` 读 `JobTimeoutMs` 与 `BoQuotaMB` |
| `driver/dispout_core.c` | 驱动加载时读 `GpuDisplay`、`FlipTrace` 与启动项标记 |
| `driver/dispout.h` | 显示开关的名字与缺省值 |
| `driver/rk3588gpu.inf`、`driver/rk3588gpu-mcdm.inf` | 装机时写 `LiveLog` 与十个面向用户开关的缺省值；用 `DelReg` 删旧的 `FirmwarePath` 缺省值 |

## 依赖

- 依赖 `DriverEntry` 给的驱动对象与 `RegistryPath`：两处键的位置由系统按驱动对象给出，参数键存在且可读；持久状态键由系统在服务建立时给出。
- 被依赖：启动与撤销、运行频率、槽位调度、命令环、抢占、显存、显示、内核日志各模块都从这里取值。

## 测试

本模块的主机单测是本机内核垫片测试 `test_kmd_reg`（`test/kshim/test_kmd_reg.c`）：两个键都打不开、两边都有、只有一边、都没有时读到的值，写回只落持久状态键，以及一次性开关 `HwSch` 的来回（写 2、复位后仍是 0、参数键改回 0 时删掉写回的 0、再写 2 又打开、写 1 不被旧的 0 遮住）。运行时重读的开关另由 `test_kmd_diag`（`test/kshim/test_kmd_diag.c`）覆盖：`DiagPhysAccess` 每笔 0x811、0x812 判定之前、`VopMmuFaultTest` 每次尝试注入之前、`FlipRejectOnce` 由写入 Escape 0xE0F 设定后下一笔翻页立即按新值（同一个值再设一次再注入一次，命中一笔之后不再注入）、注册表重读只在注册表里的值变过时作后备，`GpuThermalTripC`/`GpuDvfs` 每 1 s。注册表 API 本身在主机上跑不了，以下判据看代码与工具。

| 判据 | 怎么看 |
|---|---|
| 驱动启动时回显了读到的值 | 启动日志有 `start device: firmware path …; fw prio reorder …; time slice … ms; stall kick … ms`、`start device: warm power …`、`start device: power cycle test …`、`start device: gpu-pv …` 各行 |
| 改一个 DWORD 后值生效 | `reg add` 写值，运行 `pnputil /restart-device ACPI\RKCP3005\0`，看上表对应那一行的日志变成新值 |
| 诊断与注入开关改后不重启 | `DiagPhysAccess` 在下一笔 0x811、0x812 即生效；`VopMmuFaultTest` 在下一次可见性打开即生效；`FlipRejectOnce` 下一次翻页即生效（`gpudiag flipreject <值>` 经 0xE0F 设定，或改注册表后 1 s 内由热插拔线程重读到）；`GpuThermalTripC`、`GpuDvfs` 在 1 s 内生效，日志各写一行值变化；切片 `KMD-DIAG-DESC:escape-policy` 与 `KMD-PWR-THERM:restore-level` 覆盖 |
| 类型不对时保留缺省值 | 用 `reg add /t REG_SZ` 写一个 DWORD 开关，重启设备后日志里的值仍是缺省值，并可能有 `not a REG_DWORD` 一类警告 |
| 删掉值后回到缺省 | `reg delete` 删值再重启设备，日志里的值回到缺省值 |
| `SavedLog` 写回 | 走一次停止设备（`pnputil /restart-device` 或 `disable-device`）后用 `gpudiag log -Saved` 读到内容；没有该值时它报 `no SavedLog` |
| 两个 INF 写缺省值 | `reg query HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 列出 `LiveLog` 与十个面向用户开关（`GpuDisplay` 为 1，其余为 0）。`LiveLog` 的 INF 值是 0（发行版的缺省：`driver/log.c` 的 `GpuLogInit` 读不到旧值时也按 0，发版不写日志文件；装包脚本在设备启动之前显式写 1）；判据切片 `inf-defaults` 一次核完十个面向用户开关 |
| 注入点的值与删除 | `tools/board/startfail.ps1` 写 `StartFailAt`、重启设备、收日志后删值；`summary.txt` 里每个注入点一行设备状态与预期状态码 |

- 上板的判据切片是 [board-checks.psd1](board-checks.psd1) 的 `inf-defaults`：从缺省状态读 `Parameters` 与本次开机的内核日志，不写开关、不重启。
- 显示开关的判据在[热插拔](../../../display/monitors/hotplug/testing.md)与[HDMI 2.0 高码率](../../../display/hdmi/hdmi20-tmds/testing.md)里，它们各自的日志行写出来源 `registry` 或 `default`。

## 本目录文件

| 文件 | 内容 |
|---|---|
| [reference.md](reference.md) | 全部注册表开关的总表、读取通道、读绝对路径的一处、驱动写入的值、与参数有关的日志行 |
| [board-checks.psd1](board-checks.psd1) | 判据切片 `inf-defaults`：INF 写的缺省值在 `Parameters` 里，驱动按它们走 |

## 术语

| 术语 | 指代 |
|---|---|
| 服务键 | `HKLM\SYSTEM\CurrentControlSet\Services\<服务名>`，普通变体是 `rk3588gpu`，计算变体是 `rk3588gpuc` |
| `Parameters` | 服务键下的参数子键，驱动包 INF 写缺省值，驱动只读 |
| 持久状态键 | `IoOpenDriverRegistryKey` 的 `DriverRegKeyPersistentState` 返回的子键，每个服务一份，驱动运行时写回的值在这里 |
| 读取时机 | 驱动加载（`DriverEntry`）或设备启动（`StartDevice`），两者都是 PASSIVE |
| 缺省值 | 值不存在、类型不对或键读不了时用的值 |

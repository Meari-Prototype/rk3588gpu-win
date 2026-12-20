---
id: VDP-CFG-MODE
title: 模式配置
paths:
  - idd/idd_edid.h
  - idd/rk3588idd.cpp
  - idd/test/idd_edid_test.cpp
  - idd/test/run.ps1
---
# 模式配置

本模块决定虚拟显示器的分辨率与刷新率：按注册表值 `Mode` 生成 128 字节 EDID，并给出 28 项常用模式表，`Mode` 是首选模式。

## 职责

- 负责：解析 `Mode`；生成 128 字节 EDID 1.4；给出 28 项常用模式表与首选下标；三个模式回调都报整张表。
- 不负责：什么时候报告、报几台，归[启用策略](../policy/README.md)（`VDP-CFG-POL`）。
- 不负责：改值怎么在运行中生效，归[运行时生效](../runtime-apply/README.md)（`VDP-CFG-APPLY`）。
- 不负责：每台显示器的对象与标识，归[显示器报告](../../driver/monitors/README.md)（`VDP-DRV-MON`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 取值解析、模式表与两趟填表 | `VDP-CFG-MODE-PLAN` | 解析 `<宽>x<高>@<刷新>`；按首选模式并入 28 项表；按输入个数给出只回个数、缓冲不够或填满 | `idd/idd_edid.h` 的 `ParseModeString`、`BuildModeList`、`PlanModeList`；`idd/rk3588idd.cpp` 的 `PlanModeListAndLog` |
| EDID 版面与详细时序 | `VDP-CFG-MODE-EDID` | 按模式取 DMT / CTA-861 标准时序或 CVT-RB 公式；生成 EDID 的建立时序、标准时序、详细时序描述符与校验和；从 EDID 解出首选模式 | `idd/idd_edid.h` 的 `BuildTiming`、`BuildRbTiming`、`FillDtd`、`BuildEdid`、`ParseEdidPreferredMode` |

## 开关

设备硬件键（`HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>\Device Parameters`）下的 `Mode`，类型 REG_SZ，形如 `1920x1080@60`：

| 项 | 值 |
|---|---|
| 缺省 | `1920x1080@60` |
| 作用 | 首选模式：EDID 的第一个详细时序、系统第一次见到这台显示器时用的模式 |
| 格式 | `<宽>x<高>@<刷新>`；允许首尾空白、`x` 大小写 |
| 宽、高范围 | 64～4095（EDID 详细时序描述符的 12 位字段宽度） |
| 刷新率范围 | 10～240 Hz |
| 像素时钟 | 上限 655.35 MHz（描述符的 16 位字段，10 kHz 单位） |

- 取值回缺省的三种情况：格式解析不了、宽 / 高 / 刷新率超出范围、CVT-RB 公式计算出的像素时钟超上限。每种写一行原因日志（原值与理由）。
- 键或值不存在（返回 0xC000000F、0xC0000034 或 0xC000003A）：按缺省，来源记 missing，不写原因。设备硬件键随设备存在，缺省安装时键在、`Mode` 不存在，读值回 0xC0000034（开发板实测）；整个键不存在时的 0xC000000F 只在旧位置的机器级键（回退来源）上出现。
- 其它读失败（路径被拒、值超过 128 字节回 STATUS_BUFFER_OVERFLOW 等）：初始化时按缺省，来源记 read-error，写一行原因，带打开与读取的返回码；设备启用后每 2 秒的重读遇到同样的失败则保持当前配置，同一个返回码只写第一次。类型不是 REG_SZ：按缺省，写一行原因。
- 生效时机：适配器初始化时读一次，之后由每 2 秒一次的定时器重读。改值不停用设备，最多约 2 秒生效；`Mode` 变了会把在场的虚拟显示器全部撤掉，按新模式重新生成 EDID 后到达，Windows 里这台显示器的位置与缩放因此重置一次（代码看不出这一点，未确认）。做法见[运行时生效](../runtime-apply/README.md)。
- 读法与 `Presence` 相同：`WdfDeviceOpenRegistryKey` 以 `PLUGPLAY_REGKEY_DEVICE` 打开设备硬件键，与 `Presence` 共用一次打开。旧版本放在 `HKLM\SOFTWARE\RK3588\VirtualMonitor`：能写时升级后搬到硬件键；只能只读打开硬件键时读到的是旧位置的值，每次读都按缺值的回退读（见 [启用策略](../policy/README.md)的"旧位置的迁移与读取回退"）。

## 模式表

模式表共 28 项：12 种分辨率，30 Hz 与 60 Hz；1920×1080 与 1280×720 另加 120 Hz、144 Hz。顺序按面积从大到小，同一分辨率按刷新率从高到低：

| 分辨率 | 刷新率（Hz） |
|---|---|
| 2560×1440 | 60、30 |
| 1920×1200 | 60、30 |
| 1920×1080 | 144、120、60、30 |
| 1680×1050 | 60、30 |
| 1600×900 | 60、30 |
| 1440×900 | 60、30 |
| 1366×768 | 60、30 |
| 1280×1024 | 60、30 |
| 1280×800 | 60、30 |
| 1280×720 | 144、120、60、30 |
| 1024×768 | 60、30 |
| 800×600 | 60、30 |

- 1280×1024 的面积（1,310,720）比 1440×900（1,296,000）大，表里按上面的顺序排列。
- 表里不放 3840×2160：一张 4K 的 32 位缓冲约 33 MB，多台会接近 GPU 系统内存段的 256 MiB 上限。要 4K 时把 `Mode` 设为 `3840x2160@60`，它作为首选并入表。
- `Mode` 已在表里时就是表里的那一项，首选下标指到它。`Mode` 不在表里时插到表头，共 29 项，首选下标为 0。
- 系统对模式回调调用两趟，先给容量 0 只要个数，再给缓冲（开发板实测，两趟给 0 和 1）。缓冲不够时回 `STATUS_BUFFER_TOO_SMALL`，一项不写。
- 解析监视器描述的回调没有显示器对象，取不到显示器上下文里的模式副本。它的首选模式从 EDID 的第一个详细时序解出，再按它生成整张表。
- 监视器模式与目标模式用同一对纯函数、同一种刷新率写法（整数与 `/1`），否则系统取交集时会漏项。

## 日志

| 行 | 含义 |
|---|---|
| `VMON mode=<宽>×<高>@<刷新>` | 适配器初始化读到的模式、打开与读取的返回码、原值与来源（value / missing / read-error / bad-form / bad-range）。 |
| `VMON mode=… default: cannot read Mode (open=0x… read=0x…)` | 读失败但不是"找不到"：两个返回码，回缺省。 |
| `VMON mode=… default: Mode raw value '…' rejected: <原因>` | 取值解析不了或超出范围：原值与理由，回缺省。 |
| `VMON mode=… default: Mode type <n> is not REG_SZ` | 值类型不对：回缺省。 |
| `MONITOR_CREATE … mode=<宽>×<高>@<刷新> edid=128B` | 报到达时用的模式与 EDID 长度。 |
| `PARSE_MONITOR_DESCRIPTION … mode=…` | 系统解析 EDID 后驱动用的首选模式；EDID 不认得时另有 `rejected: … why` 一行原因。 |
| `QUERY_TARGET_MODES … mode=…` | 目标模式表用的首选模式。 |
| `MODE_LIST count=<n> preferred=<下标> (<宽>x<高>@<刷新>)` | 这一趟回给系统的项数、首选下标与首选模式。只回个数的那趟与填满的那趟各写一行。 |
| `MODE_LIST buffer too small (in=<i>, need <n>)` | 输入个数不够整张表：回 `STATUS_BUFFER_TOO_SMALL`，一项不写。开发板上系统第二趟给 1，因此每次枚举都有这一行。 |

## 代码位置

| 内容 | 位置 |
|---|---|
| 纯函数：`Mode` 解析、模式表与首选模式并入、填表计划、DMT / CVT-RB 时序、EDID 生成与首选时序解析 | `idd/idd_edid.h` |
| 驱动侧：读 `Mode`、生成 EDID、把 EDID 附到 `MonitorDescription`、监视器与目标模式回调 | `idd/rk3588idd.cpp` 的 `IddAdapterInitFinished`、`CreateMonitor`、`ModeOfMonitor`、`IddParseMonitorDescription`、`IddMonitorGetDefaultModes`、`IddMonitorQueryModes` |
| 单元测试 | `idd/test/idd_edid_test.cpp`，运行 `pwsh -NoProfile -File idd\test\run.ps1` |

## 本目录的文件

- [design.md](design.md)：取值范围、模式表与两趟调用、EDID 版面、时序来源与设计选择。
- [testing.md](testing.md)：单元测试、开发板判据与验证记录。

## 边界

- 不管虚拟显示器什么时候报告（启用策略），归[启用策略](../policy/README.md)；不管装包与安装开关，归[安装选项](../install-options/README.md)。
- EDID 只影响 Windows 看到的显示器能力；画面输出不在本驱动（见[虚拟显示器驱动](../../driver/README.md)）。
- 开发板判据（设 `1280x720@60` 后拓扑查询报该模式）见[启用策略的测试](../policy/testing.md)的"开发板测试"。

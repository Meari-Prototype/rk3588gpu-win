# 11_1 上报的接口与日志

本文写类型 130 的取值、开关、日志行的原文与等级编码。设计见 [design.md](design.md)。

## GetCaps 类型 130

| 条件 | 值 | 说明 |
|---|---|---|
| 回退开关打开 | `0x0` | 只报 10.0 的行为 |
| 功能等级测试开关不设 | 缺省最高档：`0xF`、`0x7` 或 `0x3` | 硬件屏、没有关闭开关时是 11_1；退到 11_0 时是 `0x7`；预核只到 10_1 时是 `0x3` |
| 功能等级测试开关打开 | `0xF` | 10_0、10_1、11_0 与 11_1 |

- 编码是 `1 << 档位`：10_0 是 0、10_1 是 1、11_0 是 2、11_1 是 3 `[SDK: um/d3d10umddi.h:7297-7315]`。
- `DataSize` 小于 `sizeof(D3D11DDI_3DPIPELINESUPPORT_CAPS)` 时不写。
- 类型 129（`D3D11DDICAPS_SHADER`）在报告的最高档到 11_0 及以上时报计算位 `0x2`（测试开关与缺省模式都算）；只报 10_x 时全 0。11_0 与 11_1 的设备都要求这一位，缺它时运行时不接受 11_x 设备。

## 开关

| 名称 | 取值 | 缺省 | 什么时候读 |
|---|---|---|---|
| 环境变量 `RK_UMD_FL11` | 字符串恰好 `1` | 不设（关） | 每次 `GetCaps` 查询类型 130；每次 `CreateDevice` |

- 只认进程环境变量，没有文件与缺省打开的写法。dwm 的环境变量改不了，不受影响。
- 判定是 `UmdPolicy.h` 的 `Fl11SwitchIsOn`，三道前置按次序：回退开关（`RK_UMD_FL100` 或进程内退路）最优先；其后 D3D11.1 接口开关打开；最后环境变量恰为 `1`。
- 取值不是恰为 `1`（`0`、空串、`true`、` 1`、`11`）时按关处理。

## 日志行

| 行 | 含义 |
|---|---|
| `GetCaps: fl11 switch: on -> report FL 11_0 and 11_1 in 3DPIPELINESUPPORT (env RK_UMD_FL11=1)` | 开关打开。前 3 次全写，之后按采样口径；从关变开的那一次行尾带 ` [changed]` |
| `GetCaps: 3DPIPELINESUPPORT Caps=0xf` | 类型 130 的应答原值 |
| `GetCaps: flcheck precheck: highest FL 10_1; the test switch reports 11_1 anyway` | 预核低于 11_1，测试开关仍报 11_1。限频同上 |
| `CreateDevice: D3D11.1 DDI device (FL 11_1)` | 收下的接口家族与等级。等级取自 `Flags` |
| `CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source default)` | 等级行：等级名、数值、`Flags` 原值与来源（`default`、关闭开关的那一处或测试开关）。每次 `CreateDevice` 都写 |

开关不设时没有 `fl11 switch` 行，但档位行、等级行与自查行按原样写：硬件屏、没有关闭开关时类型 130 的行是 `Caps=0xf`，等级行的来源是 `default`，接口行的 FL 是实际等级。预核只到 10_1 时（软件屏、`RK_GS=0`、D3D11.1 接口关着）是 `Caps=0x3`。

## 等级编码

| 档 | `Flags` 的等级位 | 日志名 |
|---|---|---|
| 10_0 | `0x00` | `10_0` |
| 10_1 | `0x02` | `10_1` |
| 11_0 | `0x04` | `11_0` |
| 11_1 | `0x06` | `11_1` |
| 9_1、9_2、9_3 | `0x08`、`0x0A`、`0x0C` | `9_1`、`9_2`、`9_3` |
| 12_0、12_1 | `0x0E`、`0x40` | `12_0`、`12_1` |

- 等级是 5 位：低 3 位在 `0x0E`（移 1 位），高 2 位在 `0xC0`（移 3 位）`[SDK: um/d3d10umddi.h:7316-7324]`。
- 表外的取值写作 `?`，行里另带数值。

## 代码位置

| 位置 | 内容 |
|---|---|
| `common/UmdPolicy.h` | `PipelineSupportCaps`、`Extract3DPipelineLevel`、`Fl3DPipelineLevelName`、`Fl11SwitchIsOn` |
| `Adapter.cpp` | `GetCaps` 的类型 130 与 129 分支、预核说明行 |
| `common/X3Smoke.cpp` | `d3d10umd_fl11_enabled` 与开关行 |
| `Device.cpp` | `CreateDevice` 的等级取出、接口行与等级行 |

以上路径相对 mesa 源码根目录的 `src/gallium/frontends/d3d10umd/`。

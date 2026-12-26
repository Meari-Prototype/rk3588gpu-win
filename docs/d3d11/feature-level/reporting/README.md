---
id: D11-FL-REP
title: 功能等级上报
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/X3Smoke.cpp
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/FlLimitCheck_test.cpp
---
# 功能等级上报

决定驱动报告哪几档功能等级。

## 职责

- 负责：定报告哪几档；提供进程级测试开关 `RK_UMD_FL11`；缺省改档与两个关闭开关。
- 负责：11_0 的级别值是 2，`Caps` 按 `1 << 级别` 编码 `[SDK: um/d3d10umddi.h:7297、:7315]`。
- 驱动缺省上报 12 项 DDI 版本、`3DPIPELINESUPPORT` 报 `0xF`：硬件屏、D3D11.1 接口开、几何着色器开时功能等级为 11_1。最高档另由预核结论与两个关闭开关压住，见下。接口表与依据见[设备创建与功能等级](../../../d3d-umd/loading/device-creation/README.md)（`D3D-LOAD-DEV`）。
- 计算着色器、可读写资源与曲面细分的入口只在 D3D11.0 的函数表里；10_x 的表里没有这些入口，在 10_x 设备上不会被调到 `[推断]` `[SDK: um/d3d10umddi.h:2386-2387、:1855-1980]`。
- 本文件依据里的 `um/` 指 `if_re/packages/Microsoft.Windows.WDK.ARM64.10.0.26100.6584/c/Include/10.0.26100.0/um/`；`d3d10umd/` 指 `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/`。
- 依赖：无。

## 报的档与能力

- 接口版本表：缺省报 12 项（D3D10.0 与 D3D10.1 各 3 项，D3D11.1 1 项，WDDM 1.3、2.0、2.1、2.2、2.6 各 1 项）；接口档关闭（`RK_UMD_DDI=111` 或 `rk_umd_ddi111.txt`）时 7 项，D3D11.1 接口开关关着时 6 项，运行时按最高项走对应的 DDI。逐项的值与依据见[设备创建的接口、开关与日志](../../../d3d-umd/loading/device-creation/reference.md#报的接口版本)。
- `GetCaps(D3D11DDICAPS_3DPIPELINESUPPORT)`（类型 130）的值由纯函数 `PipelineSupportCaps` 算：10_0 档位 0、10_1 档位 1，编码 `1 << 档位` `[SDK: um/d3d10umddi.h:7297-7315]`。
- 报告的最高档 = min(11_1, 两个关闭开关给的上限, 预核结论)。预核结论由 `FlLimitCheck.h` 的 `PrecheckHighest` 给出，回退开关与 D3D11.1 接口关闭在里面最优先，见[必需能力自查 › 预核](../limits-check/design.md#预核)。关闭开关与测试开关的判定见下一节。
- 取值：硬件屏、没有关闭开关、预核通过时是 11_1，报 `0xF`；退到 11_0 的文件命中时是 11_0，报 `0x7`；退到 10_1 的文件命中、软件屏、`RK_GS=0` 或 D3D11.1 接口关着时是 10_1，报 `0x3`；回退开关开着时报 0。
- `D3D11DDICAPS_SHADER`（类型 129）：报告的最高档到 11_0 及以上时报计算位 `COMPUTE_PLUS_RAW_AND_STRUCTURED_BUFFERS_IN_SHADER_4_X`（0x2）；只报 10_x 时保持全 0（双精度不报，Mali 没有 FP64；10_x 档不暴露计算）。FL 11_0 的设备必须有计算支持，运行时在核 11_0 与 11_1 档时读 129 类、这一位不在就不建设备（电脑实测：129 全 0 时运行时查询完 128/129 就关适配器，`D3D11CreateDevice` 回 `0x887a0020`；报这一位后 11_0 设备建成），接法参照 virtio-win-mesa 的 `GetCaps`（MIT）。名字里的 "IN_SHADER_4_X" 是 10_x 带计算那档的旧语义，运行时对 11_0 档也拿它当计算在场的判据 `[SDK: um/d3d10umddi.h:7281]`。计算着色器的 DDI 入口见[计算着色器](../../compute/README.md)（`D11-CS`）。
- 其余能力应答（128、131、132、134）与函数表不受功能等级影响，见 [D3D11.1 接口](../../../d3d-umd/loading/d3d11-1/README.md)（`D3D-LOAD-D111`）。

## 档位：缺省、关闭开关与测试开关

| 名称 | 取值 | 缺省 | 作用 | 什么时候读 |
|---|---|---|---|---|
| （没有开关） | — | — | 最高档取 min(11_1, 预核结论) | `GetCaps` 类型 130、129 每次现读；`CreateDevice` 在本适配器第一个设备时读一次 |
| 环境变量 `RK_UMD_FL11` | 恰好 `0` 是关闭；恰好 `1` 是测试开关 | 不设 | `0` 退到 10_1；`1` 照报到 11_1，预核与整套核对只写日志、不拒 | 同上；其中测试开关每次 `CreateDevice` 现读 |
| 文件 `C:\rock5t\rk_umd_fl11_off.txt` | 存在且不是目录 | 不存在 | 退到 10_1 | 同上 |
| DLL 同目录的 `rk_umd_fl11_off.txt` | 存在且不是目录 | 不存在 | 退到 10_1 | 同上 |
| 环境变量 `RK_UMD_FL111` | 恰好 `0` 是关闭 | 不设 | 退到 11_0 | 同上 |
| 文件 `C:\rock5t\rk_umd_fl111_off.txt` | 存在且不是目录 | 不存在 | 退到 11_0 | 同上 |
| DLL 同目录的 `rk_umd_fl111_off.txt` | 存在且不是目录 | 不存在 | 退到 11_0 | 同上 |

- 环境变量的其它取值按不设处理（`00`、`true`、` 0`、`10` 都不算，与 D3D11.1 接口开关"恰好 `0` 才算关"的口径相同）。
- 同一开关内按 env → 固定路径 → DLL 同目录的次序取，前面的赢；两个开关同时在场时取更低的一档（退到 10_1 先判）。
- 测试开关只认进程环境变量，不认文件：dwm 的环境变量改不了，正好不受影响；开关只给探针这类能设环境变量的进程用。测试开关只免预核，关闭开关的上限仍压着它——恢复时写下的关闭文件不会被探针进程的测试开关绕过。
- 判定是 `UmdPolicy.h` 的纯函数 `FlLevelCapFor`（两个关闭开关）与 `Fl11SwitchIsOn`（测试开关），档位合流是 `FlLimitCheck.h` 的 `ModeFor` 与 `HighestReportedFor`。系统侧读值在 `X3Smoke.cpp` 的 `d3d10umd_fllevel_cap` 与 `d3d10umd_fl11_enabled`。
- 每次现读，进程内改环境变量或建删文件后下一次 `GetCaps` 就生效；`CreateDevice` 在本适配器第一个设备时读一次两个关闭开关，之后本适配器的设备都用记下的答案（dwm 要重启后重新建设备才生效）。测试开关只认进程环境变量，每次 `CreateDevice` 现读。

日志行（原文）：

```text
GetCaps: fl level: highest 11_1 (3) (source default, precheck 11_1, test switch off)
GetCaps: 3DPIPELINESUPPORT Caps=0xf
CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source default)
```

```text
GetCaps: fl level: highest 10_1 (1) (source env RK_UMD_FL11=0, precheck 11_1, test switch off)
CreateDevice: device pipeline level 10_1 (1, Flags=0x00000002, source env RK_UMD_FL11=0)
```

```text
GetCaps: fl11 switch: on -> report FL 11_0 and 11_1 in 3DPIPELINESUPPORT (env RK_UMD_FL11=1)
GetCaps: fl level: highest 11_1 (3) (source env RK_UMD_FL11=1 (test switch), precheck 10_1, test switch on)
CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source env RK_UMD_FL11=1 (test switch))
```

- 档位行（`fl level:`）写最高档的名字与数值、起作用的那一处、预核结论与测试开关的答案。前 3 次全写，之后按 `d3d10umd_log_slot` 采样；档位或来源变了必写，行尾带 ` [changed]`。
- 等级行（`device pipeline level`）每次 `CreateDevice` 都写，写运行时选中的档、`Flags` 原值与来源。来源是 `default`、`env RK_UMD_FL11=1 (test switch)` 或某个关闭文件/环境变量。
- `fl11 switch:` 行只在测试开关开着时写，保留旧前缀，回归按它判。

## 缺省档与设备创建

- 缺省建设备：运行时按 `3DPIPELINESUPPORT` 选 11_1（或关闭开关压到的 11_0）。`CreateDevice` 建屏后做整套核对；缺省模式下这一档不过时回 `E_FAIL`，日志写原因（对象、项名、要求值、实际值），见[必需能力自查 › 结论怎么用](../limits-check/design.md#结论怎么用)。测试开关开着时不拒。
- 整套核对过到的最高档记进本进程的缓存，之后的预核用它。同一进程在第一次被拒之后再建设备时，`GetCaps` 已降到通过的档；运行时是否自动改试应用数组里的低档：未查到（`[推断]` 不依赖）。
- 开机黑屏或 dwm 无法启动时按[设备创建的测试 › 开机黑屏的恢复](../../../d3d-umd/loading/device-creation/testing.md#开机黑屏的恢复)的次序恢复。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 接口版本表、D3D11.1 能力应答、11.x 接口的收与填表 | [D3D11.1 接口](../../../d3d-umd/loading/d3d11-1/README.md)（`D3D-LOAD-D111`） |
| 建设备流程、`CreateDevice` 的返回码 | [设备创建与功能等级](../../../d3d-umd/loading/device-creation/README.md)（`D3D-LOAD-DEV`） |
| 各档随带的格式位（BC6H、BC7 等） | [新格式](../formats/README.md)（`D11-FL-FMT`） |
| 打开适配器时按上限与必需格式核对档位 | [必需能力自查](../limits-check/README.md)（`D11-FL-LIMIT`） |

## 代码位置

| 项 | 文件与位置 |
|---|---|
| `3DPIPELINESUPPORT` 的值 | `d3d10umd/common/UmdPolicy.h` 的 `PipelineSupportCaps` |
| 两个关闭开关的判定 | `d3d10umd/common/UmdPolicy.h` 的 `FlLevelCapFor`、`FlLevelCapSourceName`；`d3d10umd/common/X3Smoke.cpp` 的 `d3d10umd_fllevel_cap` |
| 测试开关判定 | `d3d10umd/common/UmdPolicy.h` 的 `Fl11SwitchIsOn`；`d3d10umd/common/X3Smoke.cpp` 的 `d3d10umd_fl11_enabled` |
| 最高档与自查模式 | `d3d10umd/common/FlLimitCheck.h` 的 `ModeFor`、`HighestReportedFor`、`DecideLevels`（一处求值，结论 `LevelDecision`）；调用点 `Adapter.cpp` 的 `AdapterDecideLevels` |
| 等级取出与日志名（纯函数） | `d3d10umd/common/UmdPolicy.h` 的 `Extract3DPipelineLevel`、`Fl3DPipelineLevelName` |
| 129 的计算位 | `d3d10umd/common/UmdPolicy.h` 的 `D3D11CapsAnswer` 与 `CAPS_SHADER_COMPUTE_4X` |
| 能力应答 | `d3d10umd/Adapter.cpp` 的 `GetCaps`，类型 130 与 129 |
| 等级存设备与等级行 | `d3d10umd/Device.cpp` 的 `CreateDevice`；对齐 WDK 宏的 `static_assert` |
| 单元测试 | `d3d10umd/common/UmdPolicy_test.cpp`（测名 `d3d10umd_umd_policy`）、`d3d10umd/common/FlLimitCheck_test.cpp`（测名 `d3d10umd_fl_limit`） |

以上相对路径都在 `mesa/src/mesa-26.0.8/src/gallium/frontends/` 下。

## 测试

- 单测：`mesa\build\b-x64` 的 `meson test` 全过（`Ok: 118 / Fail: 0 / Skipped: 1`）。`d3d10umd_umd_policy` 覆盖开关取值不设、`1`、`0`、空串、` 1`、`00`、`true`、`110` 与环境变量、两处文件的组合及优先次序；`3DPIPELINESUPPORT` 的值；129 计算位的两种回答；`D3D11DDI_3DPIPELINELEVEL` 每个值（0～8）的存值与日志名。`d3d10umd_fl_limit` 覆盖 `ModeFor`、`HighestReportedFor`、`DecideLevels` 与 `BuildVerdictFor`。
- 电脑上的整链（x64 DLL，`fl11probe -swdll`，软件屏）：不设开关、`RK_UMD_FL11=0`、`RK_UMD_FL111=0` 三轮都报 `Caps=0x3`、`fl level: highest 10_1`（软件屏的预核只到 10_1），请求 11_1 的探针回 `TEST device_created FAIL dut hr=0x887a0004`；测试开关 `RK_UMD_FL11=1` 一轮报 `Caps=0xf`、`TEST device_created PASS`、`RESULT pass=4 fail=0 skip=0 exit=0 fl=11_1`，日志的档位行与等级行见上。开关的读取与四轮原文见[设备创建的测试](../../../d3d-umd/loading/device-creation/testing.md#电脑上的四轮)。
- 开发板判据（第二段）：缺省重启后 dwm 的等级行是 11_x、来源 `default`；`fl11probe` 不设开关时 `fl=11_1`；两个关闭文件分别把等级压到 10_1 与 11_0。见[设备创建的测试](../../../d3d-umd/loading/device-creation/testing.md#开发板判据第二段)。
- 开发板实测（第二段）：三条判据都通过。
  - 缺省两次开机都是桌面，dwm 的等级行是 `device pipeline level 11_1 (3, Flags=0x00000006, source default)`，档位行是 `highest 11_1 (3) (source default, precheck 11_1, test switch off)`，自查两档都是 `pass`。
  - 仅设 `RK_UMD_ALLOW=fl11probe.exe` 时，`fl11probe -rep -fmt -f111 -fl 11_1` 在 ARM64、x64、x86 都是 `RESULT pass=20 fail=0 skip=0 exit=0 fl=11_1`，等级行的来源都是 `default`。
  - `rk_umd_fl11_off.txt` 把等级行压到 10_1，`rk_umd_fl111_off.txt` 压到 11_0，`d3d11probe` 分别是 `fl=10_1`、`fl=11_0`；两个文件都删除后回到 11_1。三次都没有 `REJECT` 行。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[绘制与管线扩展](../../pipeline/README.md)（`D11-PIPE`）
被依赖：[功能等级 11_1](../../fl11-1/README.md)（`D11-F111`）、[可选能力](../../optional/README.md)（`D11-OPT`）
<!-- docs-tree:deps:end -->

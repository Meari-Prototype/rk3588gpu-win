---
id: D9-LOAD-ALLOW
title: 拒绝名单与退路
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/X3Smoke.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Open.h
---
# 拒绝名单与退路

D3D9 入口 `OpenAdapter` 与 D3D10/11 的两个入口共用同一道进程门：缺省放行所有进程，只有拒绝名单里的进程被拒。被拒的打开请求在分配适配器之前返回 `E_FAIL`。

## 职责

- 负责：`OpenAdapter` 打开请求的进程判定；被拒时返回 `E_FAIL`。
- 不负责：名单来源（环境变量 `RK_UMD_DENY`、DLL 同目录的 `rk_umd_deny.txt`、旧允许名单、总开关）、条目语法、判定次序、名单文件的生成与修改方法，归[拒绝名单](../../../d3d-umd/loading/allowlist/README.md)（`D3D-LOAD-ALLOW`）。
- 不负责：接口版本门与适配器分配，归[入口与接口版本](../open-adapter/README.md)（`D9-LOAD-OPEN`）。

## 判定经过

1. `OpenAdapter` 收到打开请求，先调 `d3d10umd_process_allowed`（`X3Smoke.cpp`）。D3D10/11 的 `OpenAdapter10`、`OpenAdapter10_2` 调同一入口。
2. 被拒时：共享入口输出 `REFUSE process <进程名> (deny: <来源>)`，本入口返回 `E_FAIL`，适配器未分配。
3. 放行时：共享入口按进程输出一次 `ACCEPT process <进程名> (default)`，本入口继续接口版本门，见[入口与接口版本](../open-adapter/README.md)（`D9-LOAD-OPEN`）。

判定次序（总开关、`*`、进程名、缺省放行）与名单语法不在本文重复，见[拒绝名单的判定次序](../../../d3d-umd/loading/allowlist/README.md#判定次序)。

## 被拒进程的退路

- `OpenAdapter` 对运行时试的每一档接口版本都返回 `E_FAIL`，该进程在本适配器上无法创建 D3D9 硬件设备；适配器仍能枚举到。
- `d3d9.dll` 在驱动入口取不到或被拒时不会改装别的用户态驱动。程序无法创建 HAL 设备后的行为在程序一侧：多数游戏直接退出，WPF 程序退回软件渲染 [推断]。
- 要让个别程序不用本驱动渲染，把该进程名写进拒绝名单；程序侧的软件适配器设置属于 D3D 运行时与程序的行为，不在本模块。

## 测试

单测两组（注册在 `src/panfrost/lib/kmod/meson.build`，x64 主机档运行）：

- `UmdPolicy_test.cpp` 的第 2～10 节（共享判定）：拒绝名单的两处来源与来源次序、`*`、进程名不分大小写、`!` 条目后的空白、注释行、名单外放行、总开关、开关文件属性、日志采样与大小上限；名单语法与次序的完整覆盖在这一份。
- `D3D9Open_test.cpp` 第 2 组：把真实的 `EvaluateDeny` 结果组合进 `DecideOpen`。放行组输入无名单与旧 `RK_UMD_ALLOW`（放行条目被忽略）；拒绝组输入拒绝名单点名、`*`、旧名单 `!*` 与总开关，判进程门在版本门之前拒绝。

开发板测试：探针由计划任务命令行上的 `set RK_UMD_ALLOW=d3d9probe.exe` 放行，当前名单是缺省放行、拒绝名单拦，探针按缺省通过，用户态日志有 `ACCEPT process … (default)`。拒绝路径按名单文件点名一个进程后运行 `d3d9probe -clear`，判 `OpenAdapter` 回 `E_FAIL`、日志有 `REFUSE process …`、没有 `panfrost screen ok`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/common/X3Smoke.cpp` | `d3d10umd_process_allowed`：名单读取、判定、`ACCEPT`/`REFUSE` 日志，D3D9 与 D3D10/11 共用 |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | 名单语法与判定次序的纯逻辑（`EvaluateDeny`） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp` | `OpenAdapter`：进程门调用点与被拒时的返回 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Open.h` | `DecideOpen`：进程门结果进入两道门判定 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[设备与状态](../../device/README.md)（`D9-DEV`）、[D3D9 测试与验证](../../testing/README.md)（`D9-TEST`）、[D3D9 视频](../../../video/dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：为什么与 D3D10/11 共用一道门、门的先后次序、被拒进程的退路。

## 术语

| 术语 | 定义 |
|---|---|
| 拒绝名单 | 进程名或 `*` 的列表；列表里的进程在本驱动的适配器上无法创建设备 |
| 总开关 | 拒绝所有进程的开关（环境变量 `RK_UMD_OFF`、停用文件），见[拒绝名单](../../../d3d-umd/loading/allowlist/README.md) |
| HAL 设备 | D3D9 用硬件驱动创建的设备 |

其余术语见[加载与适配器](../README.md#术语)。

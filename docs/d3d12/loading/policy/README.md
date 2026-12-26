---
id: D12-LOAD-POL
title: 开关与放行
paths:
  - mesa:src/panfrost/d3d12/d3d12_policy.h
  - mesa:src/panfrost/d3d12/d3d12_policy.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/panfrost/d3d12/d3d12_adapter.c
  - mesa:src/panfrost/d3d12/tests/d3d12_policy_test.c
---
# 开关与放行

本模块在每次 `OpenAdapter12` 时判定本进程能否使用 D3D12 用户态驱动：D3D12 缺省打开，可用三处关闭开关挡住；放行之后仍受 D3D 用户态驱动的总开关与拒绝名单约束。

## 职责

- 负责：D3D12 关闭开关与缺省放行；驱动内建拒绝名单表；按 D3D 用户态驱动的规则读总开关与共享拒绝名单；判定次序；放行与拒绝的日志。
- 不负责：拒绝名单的语法与判定函数，归[拒绝名单](../../../d3d-umd/loading/allowlist/README.md)（`D3D-LOAD-ALLOW`）。本模块只读包含它的纯逻辑头 `UmdPolicy.h`，不修改。
- 不负责：判定之后打开适配器，归[适配器入口](../adapter/README.md)（`D12-LOAD-ADPT`）。
- 不负责：功能等级上限（缺省 `11_0` 与两处等级关闭文件），归[能力回答](../caps/README.md)（`D12-LOAD-CAPS`）；缺省开放的背景与开关一览见[缺省开放与等级回退](../../integration/enablement/README.md)（`D12-INTG-ENBL`）。

## 判定次序

从上到下，第一个命中的条件决定结果。

| 次序 | 条件 | 结果 | 日志的原因 |
|---|---|---|---|
| 1 | D3D 用户态驱动的总开关打开 | 拒绝 | `deny: switch, <哪一处>` |
| 2 | 三处 D3D12 关闭开关有一处命中 | 拒绝 | `d3d12 off: <哪一处>` |
| 3 | 驱动内建拒绝名单表里有 `*` 或本进程名 | 拒绝 | `deny: table` |
| 4 | 共享拒绝名单里有 `*` 或本进程名 | 拒绝 | `deny: <来源>` |
| 5 | 都没命中 | 放行 | `d3d12 on: default` |

- 总开关与拒绝名单的来源、语法与来源串，与 D3D 用户态驱动相同，见[拒绝名单的开关与日志](../../../d3d-umd/loading/allowlist/reference.md)。
- 拒绝时 `OpenAdapter12` 返回 `E_FAIL`，不访问运行时的回调表。
- 每次 `OpenAdapter12` 重新读取开关与名单，进程内不缓存结果。改动开关后，重新启动该进程即可生效。

## D3D12 关闭开关

D3D12 缺省打开。下列三处任一处命中即关闭，次序环境变量 → 固定路径 → DLL 同目录，前面的赢，日志写第一个命中的那一处。

| 来源 | 关闭的条件 |
|---|---|
| 环境变量 `RK_D3D12` | 值恰好是 `0` |
| 文件 `C:\rock5t\rk_d3d12_off.txt` | 文件存在且不是目录 |
| DLL 同目录的 `rk_d3d12_off.txt` | 文件存在且不是目录 |

- 环境变量的其它取值（含 `1`）与旧打开文件 `C:\rock5t\rk_d3d12_on.txt` 都不改变结果。旧打开文件存在时写一行说明它已不再需要。
- 环境变量用于单个测试程序。固定路径的文件用于不能设置环境变量的进程，例如系统启动的 `dxgiadaptercache.exe` 与浏览器；DLL 同目录的一份随驱动安装，覆盖升级时跟着换目录。
- 关闭之后该进程的 `D3D12CreateDevice` 与没有本驱动时相同。改动开关后重新启动该进程即可生效。

## 驱动内建拒绝名单表

`d3d12_policy.cpp` 里有一张驱动内的进程名表（`d3d12_policy_deny_table`），初始为空。它排在关闭开关之后、共享拒绝名单之前，语法与 `UmdPolicy.h` 的名单条目相同：一行一项，名字不区分大小写，`;#` 之后写原因，`*` 拒绝一切。命中时日志的来源串写 `deny: table`。

- 加一项只需在表里加一行，随驱动一起发布；共享的四路名单（`RK_UMD_DENY`、`rk_umd_deny.txt` 与旧名单两路）仍照 D3D 用户态驱动的规则读，两处都生效。
- 项目不改系统注册表（见[拒绝名单的设计选择](../../../d3d-umd/loading/allowlist/design.md)的"设计选择"表）。"注册表与文件两处可加"里的"注册表"取这张驱动内名单表，文件取包里已有的 `rk_umd_deny.txt`（DLL 同目录）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| D3D12 缺省打开 | 注册第 4 项之后每个调用 `D3D12CreateDevice` 的进程都应得到本驱动；缺省 `11_0` 已能建出图形设备，不再要求测试开关 | 继续缺省关闭、用打开文件逐个放行 | [构建与装载的外部规则](../build-load/platform.md)、[能力回答](../caps/README.md) |
| 关闭开关三处、名字带 `off` | 与 D3D11.1 的关闭开关同一口径：环境变量恰好 `0`、固定路径与 DLL 同目录各一份文件；旧打开文件保留说明行，旧恢复脚本不失效 | 另设 `RK_D3D12=1` 才打开 | [D3D11 关闭开关](../../../d3d11/feature-level/reporting/README.md) |
| 拒绝名单加一张驱动内名单表 | 需要拒绝的进程不必等打包改文件；表随驱动发布，排在关闭开关之后、共享名单之前 | 只靠共享四路名单；改系统注册表 | 本包的拒绝名单设计、[拒绝名单的设计选择](../../../d3d-umd/loading/allowlist/design.md) |
| 总开关排在 D3D12 关闭开关之前 | 恢复用的总开关必须对所有用户态驱动生效，不依赖 D3D12 关闭开关的状态 | D3D12 只看自己的开关 | 拒绝名单模块的判定次序 |
| 复用 D3D 用户态驱动的拒绝名单 | 名单文件与驱动 DLL 同目录，写 `*` 即可同时停用 D3D 与 D3D12 两条路径；名单文件头写明适用于 `rk3588gpu_umd*.dll` | D3D12 另设名单文件 | `tools/build.ps1` 生成的 `rk_umd_deny.txt` 注释头 |
| C 前端经一个 C++ 文件调用 `UmdPolicy.h` | `UmdPolicy.h` 是 C++ 头（命名空间 `d3d10umd_policy`）；判定逻辑只写一份 | 用 C 重写判定 | mesa 的 `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` |

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_policy.h` | C 接口：判定输入与结果的结构、纯判定 `d3d12_policy_decide`、放行门 `d3d12_policy_gate` 与单测的输入钩子 |
| mesa 的 `src/panfrost/d3d12/d3d12_policy.cpp` | 读环境变量、三处关闭文件、旧打开文件与名单；驱动内名单表 `d3d12_policy_deny_table`；判定经 `UmdPolicy.h` 的 `EnvFlagIsZero`、`SwitchAttrsEnabled`、`ScanList` 与 `EvaluateDeny`；ACCEPT / REFUSE 行经日志模块的 `D3D12_LOG_ONCE` 写出 |
| mesa 的 `src/panfrost/d3d12/d3d12_adapter.c` | 调用点：`OpenAdapter12` 在参数校验之后调 `d3d12_policy_gate`，拒绝时返回 `E_FAIL` |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_policy_test.c` | 判定次序与日志行的单测（96 组总开关 × `RK_D3D12` 取值 × 两处关闭文件 × 名单、驱动内名单表、来源先后、放行门的行格式） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）、[测试与回归](../../testing/README.md)（`D12-TEST`）、[D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [reference.md](reference.md)：开关一览与日志行。

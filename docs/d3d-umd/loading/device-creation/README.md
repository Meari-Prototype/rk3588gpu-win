---
id: D3D-LOAD-DEV
title: 设备创建与功能等级
paths:
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdAdapter.h
  - mesa:src/gallium/frontends/d3d10umd/common/X3Smoke.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp
---
# 设备创建与功能等级

驱动缺省上报 12 项 DDI 版本（接口档缺省 26）：D3D10.0 与 D3D10.1 各三项，D3D11.1 一项，WDDM 1.3、2.0、2.1、2.2、2.6 各一项。D3D11 运行时据此把功能等级定到 11_1（最高档另由必需能力自查与两个关闭开关压住）。D3D11 的接口项由 [D3D11.1 接口](../d3d11-1/README.md)的开关控制，关掉后回到 10.x 的 6 项；接口档关闭时回到 11.1 的 7 项（10.x 六项加 11.1 一项）。建设备时每个 D3D 设备建一个 panfrost 屏和一个 gallium 上下文。

## 职责

- 负责：上报 DDI 版本与功能等级；收下运行时给的接口；每个设备建屏与拆屏。
- 不负责：11.x 能力的应答与 11.1 函数表，归 [D3D11.1 接口](../d3d11-1/README.md)；屏内部的资源、提交与栅栏，归 [panfrost Windows 后端](../../gallium/panfrost-win/README.md)。

| 项 | 做什么 | 代码 |
|---|---|---|
| 上报驱动接口版本 | 打开适配器时缺省上报 12 项 DDI 版本（接口档缺省 26）；D3D11.1 开关关着时 6 项；回退开关打开时只上报 D3D10.0 的 3 项；接口档开关 `RK_UMD_DDI` 为 `111` 或两处关闭文件命中时只报 7 项，为 `13` 及以上时在 11.1 之后按档追加 1.3～2.6。版本表是纯函数 | `Adapter.cpp` 的 `GetSupportedVersions`；`UmdPolicy.h` 的 `SupportedDDIVersions` |
| 上报 3D 管线支持 | `GetCaps` 的 `D3D11DDICAPS_3DPIPELINESUPPORT` 报 10_0～11_1：最高档 = min(11_1, 两个关闭开关的上限, 预核结论)；缺省硬件屏报 `0xF`，软件屏、回退开关与几何着色器关时仍报 10_x。判法与日志见[功能等级上报](../../../d3d11/feature-level/reporting/README.md)（`D11-FL-REP`） | `Adapter.cpp` 的 `GetCaps`；`UmdPolicy.h` 的 `PipelineSupportCaps`、`FlLevelCapFor` |
| 收下各档 DDI | `CreateDevice` 收 D3D10.0 的 3 项、（回退开关关着时的）D3D10.1 的 3 项、（D3D11.1 开关开着且回退开关关着时的）11.1 一项，以及（接口档上限不低于 `13` 时的）WDDM 1.3 一项、（上限分别不低于 `20` / `21` / `22` / `26` 时的）WDDM 2.0、2.1、2.2、2.6 各一项；2.x 另要核心层回调带 `pfnSetErrorCb`，其余返回 `E_FAIL` | `Device.cpp` 的 `CreateDevice` |
| 每设备建屏 | 屏在 `CreateDevice` 建、`DestroyDevice` 拆，`OpenAdapter` 不建屏 | `Device.cpp` 的 `CreateDevice`、`DestroyDevice`；`Adapter.cpp` 的 `OpenAdapterCommon` |
| 判必需能力 | 建屏后按屏能力核对选中的 11_x 档；缺省模式下不过时返回 `E_FAIL` 并写原因，测试开关下只写日志 | `Device.cpp` 的 `CreateDevice`；[必需能力自查](../../../d3d11/feature-level/limits-check/README.md)（`D11-FL-LIMIT`） |
| 换 10.1 函数表 | 10.1 设备换 5 个签名不同的入口，另填 `ResourceConvert` 两个；11.x 设备另按 11.1 表填；WDDM 1.3 设备在 11.1 表前部之上补 9 个新槽并换两个签名；WDDM 2.0 / 2.1 / 2.2 / 2.6 设备逐档在前一档表上补新槽并换签名（2.0 多 4 项、换 12 个签名，2.1 / 2.2 / 2.6 再各补 2 / 4 / 2 项） | `Device.cpp` 的 `CreateDevice`；`DeviceFuncsWddm.cpp` 的 `FillDeviceFuncsWddm1_3`、`FillDeviceFuncsWddm2_0`、`FillDeviceFuncsWddm2_1`、`FillDeviceFuncsWddm2_2`、`FillDeviceFuncsWddm2_6` |
| 判运行时是否接受 | 10.1 与 11.x 设备建第一个对象时记一行；一个对象都没建就被销毁时判为被拒，本进程此后只报 10.0 | `Device.cpp` 的 `DestroyDevice`；`X3Smoke.cpp` 的 `d3d10umd_fl101_note_rejected` |
| 选硬件屏还是软件屏 | 缺省 panfrost 屏；`RK_D3D10_SW=1` 时改用 softpipe 软件屏 | `d3d10_gdi.c` 的 `d3d10_create_device_screen` |

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 适配器打开与 DDI 上报 | `D3D-LOAD-DEV-ADP` | 判名单、判接口、记适配器；上报版本表与 3D 管线支持；关闭适配器时注销分配日志 | `Adapter.cpp` 的 `OpenAdapterCommon`、`OpenAdapter10`、`OpenAdapter10_2`、`GetSupportedVersions`、`GetCaps`、`CloseAdapter` |
| 建设备与建屏 | `D3D-LOAD-DEV-CRE` | 判接口、建 panfrost 屏或软件屏、建 gallium 与 CSO 上下文、填函数表与 DXGI 基表、按反序拆设备 | `Device.cpp` 的 `CalcPrivateDeviceSize`、`CreateDevice`、`DestroyDevice`；`d3d10_gdi.c` 的 `d3d10_create_device_screen`、`d3d10_panfrost.c` 的 `d3d10_panfrost_create_device_screen` |
| 功能等级与回退开关 | `D3D-LOAD-DEV-FL` | 10_0 / 10_1 / 11_0 / 11_1 四档的取值；四处回退开关（环境变量、适配器键、两处旧文件）；运行时拒过 10.1 后的进程内退路 | `UmdPolicy.h` 的 `PipelineSupportCaps`、`SupportedDDIVersions`、`SwitchAttrsEnabled`；`X3Smoke.cpp` 的 `x3_fl100_switch`、`x3_fl100_effective`、`d3d10umd_fl101_enabled`、`d3d10umd_fl101_note_rejected` |

## 两套 DDI 与功能等级

- 缺省上报 12 项（接口档缺省 26），逐项的值见 [reference.md](reference.md#报的接口版本)。
- D3D11.1 开关关着时上报 6 项：D3D10.0 的 3 项加 D3D10.1 的 3 项。
- 回退开关打开时只上报前 3 项，`GetCaps` 返回 0。
- 第二段起缺省不再只报 10_1：硬件屏、D3D11.1 接口开、几何着色器开且两个关闭开关都没有时，`3DPIPELINESUPPORT` 报 `0xF`，运行时给 11_1。最高档由[必需能力自查](../../../d3d11/feature-level/limits-check/README.md)的预核与两个关闭开关压住。
- 软件屏（`RK_D3D10_SW=1`）、`RK_GS=0` 与 D3D11.1 接口关着时预核只到 10_1，仍报 `0x3`，与缺省改档之前的值相同。
- 两个关闭开关：`rk_umd_fl11_off.txt`（或 `RK_UMD_FL11=0`）退到 10_1，`rk_umd_fl111_off.txt`（或 `RK_UMD_FL111=0`）退到 11_0。环境变量与两处文件的读法见[功能等级上报](../../../d3d11/feature-level/reporting/README.md#档位缺省关闭开关与测试开关)。
- 功能等级测试开关 `RK_UMD_FL11=1` 只给能设环境变量的进程（探针等）用：照报到 11_1，预核与整套核对只写日志、不拒；关闭开关的上限仍压着它。dwm 用不了环境变量，靠两处关闭文件。
- 10.1 的 DDI 编译进 DLL，上报与否由回退开关在运行时定（`State.h` 的 `SUPPORT_D3D10_1`）。
- 开发板实测（第二段之前）：缺省运行得到 `fl=10_1`；回退开关下得到 `fl=10_0`，只请求 10_1 时返回 `0x887a0004`。第二段之后的缺省判据见[测试](testing.md#开发板判据第二段)。

## 建设备时向 panfrost 要什么

- 一个 D3D 设备一个 panfrost 屏。前端经 `d3d10_create_device_screen` 按 `RK_D3D10_SW` 选屏。
- 向 panfrost 要四样运行时的东西：适配器句柄、适配器回调表、设备句柄、设备回调表（`d3d10_panfrost.c` 的 `d3d10_panfrost_create_device_screen`）。
- 设备回调表缺 19 个必备回调之一，kmod 层无法创建设备（`pan_wddm_kmod.h` 的 `pan_wddm_kmod_create_device`）。
- 建屏链：kmod 设备 → driconf → panfrost 屏 → debug 包装。
- 屏建成后前端再要一个 gallium 上下文、一个 CSO 上下文，并建一对空着色器（`Device.cpp` 的 `CreateDevice`）。
- 这三个对象任一项建不出时 `CreateDevice` 回 `E_OUTOFMEMORY`：前端按建的逆序拆到设备锁（空着色器 → CSO 上下文 → pipe → 屏 → 锁），原因行写是哪一项失败。建屏本身失败仍回 `E_FAIL`（下一条）。
- panfrost 建屏失败返回 `E_FAIL`，不回落软件屏；软件屏只在 `RK_D3D10_SW=1` 时用。
- 硬件屏建成时 `CreateDevice` 返回 `S_OK`，软件屏返回 `DXGI_STATUS_NO_REDIRECTION`。

## 功能等级 10_1 带来的差别

- 只有 10.1 设备上报多重采样能力，10.0 设备不报（`Device.cpp` 的 `CheckMultisampleQualityLevels`）。采样数与格式规则见[格式能力](../../resources/formats/README.md)、[多重采样](../../pipeline/msaa/README.md)。
- 只有 10.1 设备收 `CreateBlendState1`、`CreateShaderResourceView1`、`ResourceConvert`（`Device.cpp` 的 `CreateDevice` 的 10.1 分支）。
- 上报 10.1 之后，应用请求 10.0 也落到同一套 10.1 接口。开发板实测：只请求 10_0 的设备得到的同样是 10_1 级接口。
- 运行时的规则见 [platform.md](platform.md#D3D%20运行时)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 哪些进程能打开适配器 | [拒绝名单](../allowlist/README.md) |
| 哪个架构的进程加载哪份 DLL | [转发 DLL 与多架构](../forwarder/README.md) |
| 格式能力与多重采样的答案怎样计算 | [格式能力](../../resources/formats/README.md)、[多重采样](../../pipeline/msaa/README.md) |
| 屏内部的资源、提交与栅栏 | [panfrost Windows 后端](../../gallium/panfrost-win/README.md) |
| 打开适配器、建分配、管 GPU 地址 | [kmod Windows 后端 › 设备与显存](../../../umd-common/kmod-win/device-memory/README.md) |
| 呈现与交换链 | [呈现与 DXGI](../../present/README.md) |
| 分配日志的注册与注销 | 本模块只按适配器计数调它。要求见 [D3D 运行时的分配日志](../../../external/d3d-runtime/README.md#用户态驱动的分配日志) |

## 代码位置

| 层 | 文件与函数 |
|---|---|
| 适配器与 DDI 上报 | `Adapter.cpp` 的 `OpenAdapterCommon`、`OpenAdapter10`、`GetSupportedVersions`、`GetCaps`、`OpenAdapter10_2`、`CloseAdapter` |
| 设备创建 | `Device.cpp` 的 `CalcPrivateDeviceSize`、`CreateDevice`、`DestroyDevice`；收 11.x 接口与选 11.1 表见 [D3D11.1 接口](../d3d11-1/README.md) |
| 数据结构 | `State.h` 的 `Adapter`、`Device`（屏指针与 `fl101` / `d3d11` 字段） |
| 纯逻辑 | `UmdPolicy.h` 的 `PipelineSupportCaps`、`SupportedDDIVersions`、`SwitchAttrsEnabled` |
| 开关读取 | `X3Smoke.cpp` 的 `x3_fl100_switch`、`d3d10umd_fl101_enabled`、`d3d10umd_fl101_note_rejected`、`d3d10umd_fl11_enabled` |
| 建屏分派 | `targets/d3d10umd/d3d10_gdi.c` 的 `d3d10_create_device_screen` |
| panfrost 屏 | `targets/d3d10umd/d3d10_panfrost.c` 的 `d3d10_panfrost_create_device_screen`、`d3d10_panfrost_destroy_device_screen` |
| 编不编 panfrost | `targets/d3d10umd/meson.build` |
| 单元测试 | `UmdPolicy_test.cpp`（测名为 `d3d10umd_umd_policy`） |

以上不带目录的文件都在 `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/` 下：`UmdPolicy.h`、`X3Smoke.cpp`、`UmdPolicy_test.cpp` 在其中的 `common/`，其余在目录本身；`targets/d3d10umd/` 指 `mesa/src/mesa-26.0.8/src/gallium/targets/d3d10umd/`。

## 依赖与被依赖

- 依赖：D3D 运行时给的功能等级与 DDI 版本选择规则；panfrost 屏的建屏链；kmod 的回调传输。
- 被依赖：本大模块的其余中模块都从 `Device` 拿屏与上下文；[拒绝名单](../allowlist/README.md)的门在 `OpenAdapter` 里先运行。

## 排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 开机黑屏或 dwm 无法启动，日志有 `REJECT device pipeline level 11_1` | 缺省模式下整套核对不过，`CreateDevice` 回 `E_FAIL` | 同一份日志的 `flcheck: level 11_0/11_1 fail` 行；项名、要求值与实际值在拒绝行里 | 按[测试 › 开机黑屏的恢复](testing.md#开机黑屏的恢复)恢复，再提交问题并附日志原文 |
| 等级行是 10_1 或 11_0，不是 11_1 | 某个关闭开关命中 | `CreateDevice: device pipeline level … (… source …)` 行的来源；`GetCaps: fl level:` 行的 `precheck` 值 | 删掉对应的环境变量或关闭文件；`source default` 而 `precheck` 是 10_1 时查软件屏、`RK_GS` 与 D3D11.1 接口开关 |
| `D3D11CreateDevice` 返回 `0x887a0020`，dwm 反复崩溃、日志里 10.1 设备一台接一台被销毁 | 运行时建设备后逐族核格式问答，族内某档与 TYPELESS 母格式不等 | `DestroyDevice` 前的 `fl101 fallback: … last format query: …` 一行；关键行模式下 `CheckFormatSupport` 与 `CheckMultisampleQualityLevels` 的最后几行 | 修格式问答（见[格式能力](../../resources/formats/README.md)）；急用先开回退开关 |
| 写了回退开关，dwm 仍报 10.1 | 开关每次 `OpenAdapter` 读一次，已在用适配器的进程不再读 | 该进程日志里的 `fl101 switch:` 行还是改前的结论 | 重启设备或重开该进程 |
| 日志有 `CreateDevice: D3D10.1 DDI device (FL 10_1)`，应用却无法创建设备 | 这一行在运行时拒绝时也输出，不能当判据 | 找 `fl101: runtime accepted the FL 10_1 device` 那一行 | 没有那一行就是被拒了，按本表第一行处理 |
| 日志 `d3d10_create_device_screen failed`，`CreateDevice` 返回 `E_FAIL` | panfrost 建屏失败：设备回调缺项、escape 被拒、driconf 无法创建 | 同进程 kmod 层的 stderr；设 `RK_D3D10_SW=1` 换成软件屏对照 | 先查回调与 KMD 状态。软件屏能创建设备，说明问题在 panfrost 建屏链 |
| 日志有 `CreateDevice: cso_create_context failed` 或 `CreateDevice: CreateEmptyShader failed`，`CreateDevice` 返回 `E_OUTOFMEMORY` | 建 CSO 上下文或空着色器时内存不够；行里带 pipe、屏种类与两个空着色器的取值 | 同一进程的内存占用；软件屏（`RK_D3D10_SW=1`）能否建成 | 释放显存与系统内存后重试。行里写的是哪一项失败，不在这两项的失败不写这两行 |
| 10.0 设备的多重采样查询全是 0 档 | 设计如此：多重采样只对 10.1 设备上报 | 日志的 `fl101=` 值；`GetSupportedVersions` 报告了几项 | 要多重采样就关掉回退开关 |
| 开发板上有 `DXGI base table 1.0`，共享资源呈现不工作 | 运行时给的 `Version` 低于 1.1 的门槛，驱动没填 `pfnResolveSharedResource` | 日志的 `DXGI base table` 一行与 `Version=` 原值 | 属于运行时的版本门控，不是开关 |

## 本目录的文件

- [design.md](design.md)：一次打开适配器到建好设备的流程、数据结构归属、每设备一屏与回退开关的设计选择。
- [reference.md](reference.md)：DDI 逐项、上报的接口版本值、回退开关与测试开关、日志行的含义。
- [platform.md](platform.md)：D3D 运行时与 dwm 一侧的规则。
- [testing.md](testing.md)：电脑上的单测、开发板上的判据与验证记录。

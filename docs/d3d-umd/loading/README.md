---
id: D3D-LOAD
title: 加载与适配器
paths: []
---
# 加载与适配器

本模块决定哪个进程能用这份驱动、装载哪份 DLL、报哪些接口。四个小模块按先后各管一段：[转发 DLL 与多架构](forwarder/README.md)管装载哪份文件，[拒绝名单](allowlist/README.md)管放行哪些进程，[设备创建与功能等级](device-creation/README.md)管报接口与建设备，[D3D11.1 接口](d3d11-1/README.md)另报 D3D11.0、11.1 接口与 DXGI 1.2、1.3 的函数表。

## 从进程打开设备到建好 gallium 设备

1. 运行时按进程架构读软件键：64 位进程装转发垫片 `rk3588gpu_umd.dll`，32 位进程按 `UserModeDriverNameWow` 直接装 x86 驱动 `rk3588gpu_umd_x86.dll`。装载用 `LOAD_WITH_ALTERED_SEARCH_PATH`，再取 `OpenAdapter10_2`。见[三种架构](forwarder/README.md#三种架构)与[运行时怎样装载 UMD](forwarder/platform.md#运行时怎样装载%20UMD)。
2. 两个 `OpenAdapter` 入口先判拒绝名单。名单里的进程返回 `E_FAIL`，在这个适配器上无法创建 D3D 设备（`Adapter.cpp` 的 `OpenAdapter10`、`OpenAdapter10_2` 调 `d3d10umd_process_allowed`）。见[判定次序](allowlist/README.md#判定次序)。
3. 名单外的进程记一条适配器：只存运行时身份与 `fl101`，屏不在这里建（`Adapter.cpp` 的 `OpenAdapterCommon`）。
4. 驱动上报 DDI 版本：缺省 12 项（接口档缺省 26），即 D3D10.0 与 D3D10.1 各三项、D3D11.1 一项、WDDM 1.3 与 2.0 及 2.1 及 2.2 及 2.6 各一项；接口档关闭（`RK_UMD_DDI=111` 或 `rk_umd_ddi111.txt` 在场）时 7 项；环境变量 `RK_UMD_D3D11=0` 或关闭文件在场时 6 项；回退开关打开时只报 D3D10.0 的 3 项。功能等级不由接口项定，由 `GetCaps` 类型 130 定，缺省 11_1（见[功能等级上报](../../d3d11/feature-level/reporting/README.md)）。见[两套 DDI 与功能等级](device-creation/README.md#两套%20DDI%20与功能等级)与[接口版本与能力应答](d3d11-1/reference.md#接口版本与能力应答)。
5. 运行时调 `CreateDevice`，驱动按 `Interface` 收下 DDI，建一块 panfrost 屏、一个 gallium 上下文与一个 CSO 上下文；`RK_D3D10_SW=1` 时改用 softpipe 软件屏（`Device.cpp` 的 `CreateDevice`；`d3d10_gdi.c` 的 `d3d10_create_device_screen`）。见[建设备时向 panfrost 要什么](device-creation/README.md#建设备时向%20panfrost%20要什么)。
6. 硬件屏建成时 `CreateDevice` 返回 `S_OK`。10.1 设备被运行时判失败时，本进程此后只报 10.0，dwm 重开适配器就落到 10.0，不再进崩溃循环（`Device.cpp` 的 `DestroyDevice`、`X3Smoke.cpp` 的 `d3d10umd_fl101_note_rejected`）。全过程见[适配器打开与 DDI 上报](device-creation/design.md#D3D-LOAD-DEV-ADP%20适配器打开与%20DDI%20上报)与[建设备与建屏](device-creation/design.md#D3D-LOAD-DEV-CRE%20建设备与建屏)。
7. 设备建好之后，资源、状态与呈现分别交给[资源与格式](../resources/README.md)、[管线与绘制](../pipeline/README.md)与[呈现与 DXGI](../present/README.md)。

## 四个小模块共用的规则

| 共用项 | 内容 | 依据 |
|---|---|---|
| 开关与名单的来源 | 拒绝名单收两处（环境变量、DLL 同目录文件）；D3D11.1、功能等级两个关闭开关、接口档与每进程读一次的三个开关都先看环境变量，再看适配器键的 `REG_DWORD`（值名与同名环境变量一致，接口档的关闭值名是 `RK_UMD_DDI111`；恰为 1 即命中），最后看旧版本的固定路径文件与 DLL 同目录文件。总开关 `RK_UMD_OFF` 例外：它只在打开适配器时的放行门上判，那里适配器键查询回 `0x88760873`（`D3DDDIERR_INVALIDHANDLE`，值设了也读不到），实际仍以环境变量与两处文件为准。dwm 由 winlogon 启动，无法获得调用方设的环境变量，文件一路仍作恢复手段。见[来宾里的开关](../../virtualization/umd-guest/d3d/reference.md) | `UmdPolicy.h` 的 `EvaluateDeny`、`EvaluateD3D11Switch`；`X3Smoke.cpp` 的 `x3_kill_switch`、`x3_d3d11_switch` |
| 打开适配器时读一次 | 名单、总开关与文件开关每次 `OpenAdapter` 各读一次，进程内不缓存；适配器键的查询挂钩在 `OpenAdapter` 开头交出适配器句柄与回调。回退开关的注册表那一路在首次返回 `D3DDDIERR_INVALIDHANDLE`（值不存在或此时读不到）时，由 `GetSupportedVersions` 在打开返回后再读一次。已在用适配器的进程要重启进程或重建设备才生效 | `UmdPolicy.h` 的 `SwitchAttrsEnabled`；`Adapter.cpp` 的 `AdapterRereadFl100Registry` |
| 拒绝就返回失败码 | 名单里的进程返回 `E_FAIL`；panfrost 建屏失败返回 `E_FAIL`，不回落软件屏。运行时按一次失败的 `OpenAdapter` 或 `CreateDevice` 处理，不改用别的用户态驱动。开发板实测：被拒的进程用 `D3D11CreateDevice` 请求每个功能等级都返回 `0x887a0004` | `Adapter.cpp` 的 `OpenAdapter10`；`d3d10_gdi.c` 的 `d3d10_create_device_screen` |
| 同一份进程日志 | 名单、接口版本与设备创建的日志都写 `C:\rock5t\tmp\d3d10umd-<进程号>.log` | `Debug.cpp` 的 `DebugPrintf` |

- 让出与收回的 DXGI DDI 只在 DXGI 1.2 及以上的函数表里，驱动先报 D3D11.1 接口才有；现状见[显存让出与收回 › 现状](../resources/offer-reclaim/README.md#现状)。

## 下级模块

<!-- docs-tree:begin -->
- [转发 DLL 与多架构](forwarder/README.md)（`D3D-LOAD-FWD`）：按进程架构加载 ARM64、x64 或 x86 版驱动。
- [允许列表](allowlist/README.md)（`D3D-LOAD-ALLOW`）：所有进程缺省使用本驱动，只拒绝拒绝名单（`rk_umd_deny.txt`、`RK_UMD_DENY`）里的进程，被拒的退回 WARP；名单单独写 `*` 时连 dwm 一起拒，作停用开关。
- [设备创建与功能等级](device-creation/README.md)（`D3D-LOAD-DEV`）：报告 D3D 驱动接口与功能等级：缺省报 D3D11.1 接口与功能等级 11_1，回退开关可退到 11_0、10_1 与 10.0。
- [D3D11.1 接口](d3d11-1/README.md)（`D3D-LOAD-D111`）：报告 D3D11.0、11.1 驱动接口与 DXGI 函数表，缺省打开，放关闭文件可退回 10.1 接口。
<!-- docs-tree:end -->

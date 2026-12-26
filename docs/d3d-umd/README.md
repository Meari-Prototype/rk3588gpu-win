---
id: D3D
title: D3D 用户态驱动
paths: []
---
# D3D 用户态驱动

本大模块实现 D3D10 与 D3D11 的用户态驱动：mesa 的 d3d10umd 前端加 panfrost 后端，编成三个架构的 DLL，经转发 DLL 被 D3D 运行时装进应用进程。

驱动缺省放行所有进程，只拒绝拒绝名单里的进程：拒绝名单来自环境变量 `RK_UMD_DENY` 与 DLL 同目录的 `rk_umd_deny.txt`，条目是进程名或 `*`；旧允许名单只认其中的拒绝条目（`!进程名`、`!*`），放行条目不再起作用（`UmdPolicy.h` 的 `EvaluateDeny`、`X3Smoke.cpp` 的 `d3d10umd_process_allowed`）。功能等级缺省报 11_1，必需能力自查的预核与两个关闭开关可降到 11_0 或 10_1（`UmdPolicy.h` 的 `FlLevelCapFor`；见[功能等级上报](../d3d11/feature-level/reporting/README.md)）。接口上报缺省报 12 项 DDI：D3D10.0 与 D3D10.1 各三项，D3D11.1 一项，WDDM 1.3、2.0、2.1、2.2 与 2.6 各一项，运行时因此采用 WDDM 2.6 接口；D3D11.1 开关（缺省开）关闭时只报 D3D10.0 与 D3D10.1 的六项（`UmdPolicy.h` 的 `SupportedDDIVersions`、`Adapter.cpp` 的 `GetSupportedVersions`）。关闭开关是环境变量 `RK_UMD_D3D11` 恰为 `0`、`C:\rock5t\rk_umd_d3d11_off.txt` 或 DLL 同目录的 `rk_umd_d3d11_off.txt`；回退开关 `RK_UMD_FL100` 开着时只报 10.0。

## 组件总览

驱动包的 `wddm\` 目录里属于本大模块的文件有五件：

| 文件 | 是什么 |
|---|---|
| `rk3588gpu_umd.dll` | ARM64X 纯转发 DLL，不含代码：49 个导出逐条转发。原生 ARM64 进程转到 `rk3588gpu_umd_arm64.dll`，x64 模拟进程转到 `rk3588gpu_umd_x64.dll`。源码在主仓库 `umdfwd/` |
| `rk3588gpu_umd_arm64.dll`、`rk3588gpu_umd_x64.dll`、`rk3588gpu_umd_x86.dll` | 同一份 mesa 源码编出的三个架构版本，是真正的驱动本体。ARM64 版生成驱动包时改名；x86 版不经转发 DLL，由 32 位进程按 `UserModeDriverNameWow` 直装 |
| `rk_umd_deny.txt` | 拒绝名单文件，与 DLL 同目录。驱动每次打开适配器读一遍，名单里的进程回 `E_FAIL` |

两个软件键由 INF 写在适配器的软件键上：`UserModeDriverName` 指转发 DLL，`UserModeDriverNameWow` 指 x86 版（`driver/rk3588gpu.inf`）。三个架构各装载哪份文件见[转发 DLL 与多架构](loading/forwarder/README.md#三种架构)。

代码在 mesa 源码树 `mesa/src/mesa-26.0.8`（派生仓库 `rk3588gpu-mesa`）：驱动前端 `src/gallium/frontends/d3d10umd/`，DLL 入口与建屏 `src/gallium/targets/d3d10umd/`，提交、同步与几何着色器模拟在 `src/gallium/drivers/panfrost/`，TGSI→NIR 的补充翻译在 `src/gallium/auxiliary/nir/tgsi_to_nir.c`。驱动前端目录里，上游原有文件在目录根，我方新增文件按 `common/`（两侧共用：开关与策略、日志、共享资源、交帧拷贝程序、桩）、`d3d9/`、`d3d11/`（含着色器翻译）、`video/`（含 D3D9 视频）分目录，新文件照同样的分法放；单测跟被测文件放在一起，登记在该目录的 meson.build 与 hosttest/meson.build。各目录的改动量见 [mesa/README.md 第 7 节](../../mesa/README.md#7.%20主要改动区域)。`src/panfrost/lib/kmod/` 是 kmod 的 Windows 后端，不在本大模块：它归[用户态公共层](../umd-common/README.md)，Vulkan 驱动与本驱动共用。

| 中模块 | 管什么 |
|---|---|
| [加载与适配器](loading/README.md)（`D3D-LOAD`） | 哪个进程能用、装哪份 DLL、报哪些接口、怎么建设备 |
| [资源与格式](resources/README.md)（`D3D-RES`） | 资源从创建到销毁：分配、映射、上传、拷贝、跨进程共享与显存让出 |
| [管线与绘制](pipeline/README.md)（`D3D-PIPE`） | 状态对象、渲染目标、多重采样与查询接到 gallium |
| [着色器翻译](shader-translation/README.md)（`D3D-SHD`） | 着色器字节码经 TGSI 翻成 NIR，翻不了回错 |
| [几何着色器与流输出](gs-so/README.md)（`D3D-GSSO`） | 用计算派发模拟几何着色器与流输出 |
| [呈现与 DXGI](present/README.md)（`D3D-PRES`） | 一帧从 `Present` 交出去的六条呈现路线 |
| [Gallium 后端与同步](gallium/README.md)（`D3D-GAL`） | panfrost 接 kmod 后端：攒批、提交、等待与设备丢失 |
| [D3D11 功能等级 11_0 与 11_1](../d3d11/README.md)（`D11`，单独的大模块） | 曲面细分、计算着色器、可读写资源等 11_0 以上的功能，代码在同一个 DLL 里，已拆成单独的大模块 |

## 共用的数据与边界

一帧画面在各中模块之间传的是同一批对象：`Resource`（panfrost 的 `pipe_resource`、运行时的 `hRTResource`、KMT 分配句柄 `hAllocation`）、`Device`（panfrost 屏、gallium 上下文与 CSO 上下文、运行时回调表）、以及每个设备上的拷贝程序与设备表。

| 数据 | 谁建 | 谁接着用 | 边界 |
|---|---|---|---|
| `pipe_resource` 与 KMT 分配句柄 | [资源与格式](resources/README.md) | [管线与绘制](pipeline/README.md)绑视图与目标；[呈现与 DXGI](present/README.md)交帧与切换显示模式 | 分配怎么来归资源与格式，句柄交出去以后的事归呈现 |
| 渲染上下文与运行时回调表 | [加载与适配器](loading/README.md)建设备时取得 | [Gallium 后端与同步](gallium/README.md)提交；[呈现与 DXGI](present/README.md)填交帧结构 | 回调表的完整性由加载与适配器判 |
| 着色器 | [着色器翻译](shader-translation/README.md)翻成 NIR | Mali 编译归[用户态公共层](../umd-common/shader-compiler/README.md)；几何与流输出归[几何着色器与流输出](gs-so/README.md) | 前端只交 NIR，不修改 Mali 的编码 |
| 提交与栅栏 | [Gallium 后端与同步](gallium/README.md) | 呈现交帧前冲批；设备丢失上报给各模块的检查点 | 内核调用全部经 kmod Windows 后端，本大模块不直接调内核接口 |

## 一次绘制从应用到内核驱动

1. 装载：应用进程里第一次建 D3D 设备时，运行时按进程架构读软件键装载驱动 DLL：64 位进程装转发 DLL，32 位进程直装 x86 版。转发 DLL 把每个导出转到本架构那份驱动。
2. 放行：驱动的两个 `OpenAdapter` 入口先按拒绝名单判，名单里的进程回 `E_FAIL`，无法创建设备（`X3Smoke.cpp` 的 `d3d10umd_process_allowed`）。缺省放行所有进程。判定次序见[拒绝名单 › 判定次序](loading/allowlist/README.md#判定次序)。
3. 建设备：运行时调 `CreateDevice`；驱动建一个 panfrost 屏、一个 gallium 上下文与一个 CSO 上下文，`RK_D3D10_SW=1` 时换 softpipe 软件屏（`Device.cpp`、`d3d10_gdi.c`）。全过程见[设备创建与功能等级](loading/device-creation/README.md)。
4. 备内容：绘制要用的缓冲、纹理与视图由[资源与格式](resources/README.md)管；着色器在建着色器时翻成 NIR，NIR 之后的 Mali 编译归[用户态公共层 › Mali 着色器编译](../umd-common/shader-compiler/README.md)。翻译的路线见[着色器翻译](shader-translation/README.md)。
5. 绘制：应用调 `Draw*`，运行时调驱动的绘制 DDI；前端先把脏状态绑进 gallium，再调绘制入口（`Draw.cpp`）。每类状态对应 gallium 的哪个对象见[管线与绘制 › 一次绘制从状态到提交](pipeline/README.md#一次绘制从状态到提交)。
6. 分派：绘制进 panfrost 的绘制入口后分派：绑着几何着色器走四段计算程序的派发链；没有几何着色器的邻接图元在 CPU 上换成非邻接拓扑；其余按流输出声明决定是否先做计算写缓冲（`pan_cmdstream.c`）。见[几何着色器与流输出 › 一次绘制走哪条路](gs-so/README.md#一次绘制经过哪条路)。
7. 攒批：panfrost 把绘制记进当前批；批序号用满、换渲染目标或资源读写冲突时先交旧批（`pan_job.c`）。这是上游 panfrost 的做法。
8. 提交：应用调 `Flush`，或 `Present` 里的冲批触发提交。每批一次提交，顺序是取 VM 栅栏快照 → GPU 侧等 → 提交 → GPU 侧信号（`pan_csf.c`）。见[Gallium 后端与同步 › 一次绘制从 D3D 调用到提交给内核驱动](gallium/README.md#一次绘制从%20D3D%20调用到提交给内核驱动)。
9. 进内核：提交经 kmod Windows 后端。本驱动的内核调用全部经 D3D 运行时的回调表，一次提交携带一到八条命令流（`pan_wddm_kmod_submit.c`）；内核驱动把命令流变成 CSF 组里的作业执行，见[GPU 内核驱动 › 调度与提交](../kmd/scheduling/README.md)。
10. 呈现不走绘制这条路：`_Present` 先冲一次批，再按路线交帧。Flip 帧与合成帧把源资源的共享分配交给 `pfnPresentCb`，dwm 取走合成上屏（`DxgiFns.cpp` 的 `_Present`）。见[呈现与 DXGI › 一帧从 Present 到交给 dwm](present/README.md#一帧从%20Present%20到交给%20dwm)。

## 与其他大模块的接口

### GPU 内核驱动

- 本大模块不直接调内核接口：全部内核调用收进 kmod Windows 后端的传输层函数表，本驱动走其中的运行时回调传输（`pan_wddm_xport.h`）。
- 内核驱动只守私有接口共享头的布局（`driver/rk3588gpu_wddm.h`），用户态一侧的实现归 kmod Windows 后端。接口共四条路：类型 0 的适配器私有信息、上下文与提交私有数据、渲染类 Escape、诊断类 Escape，见[GPU 内核驱动 › 用户态接口](../kmd/uapi/README.md)。
- GPU 复位后的设备丢失报到本大模块：提交失败折成 `-ENODEV`，各检查点首次经 `pfnSetErrorCb` 报 `D3DDDIERR_DEVICEREMOVED`。见[设备丢失](gallium/device-lost/README.md)与[kmod Windows 后端 › 三个小模块共用的数据结构与规则](../umd-common/kmod-win/README.md#三个小模块共用的数据结构与规则)。

### kmod Windows 后端（用户态公共层）

- 建屏时用运行时给的适配器句柄、设备句柄与回调表建后端；设备回调缺 19 个必备项之一，无法创建设备（`d3d10_panfrost.c`、`pan_wddm_kmod.h`）。
- 显存分配、CPU 映射、GPU 地址、提交与栅栏全部经过这条回调通道。与 Vulkan 驱动的 KMT 直调通道的逐项差别见[设备与显存 › 两种调用方式](../umd-common/kmod-win/device-memory/README.md#两种调用方式)与[任务提交 › 三种传输层](../umd-common/kmod-win/submission/README.md#三种传输层)。

### 显示输出

- flip 帧与合成帧交给 dwm 合成；合成后的翻页上屏与主表面扫描归显示输出的内核侧，分工见[内核侧呈现](../display/present/README.md)。dwm 与应用一侧的行为见 [dwm 与应用](../external/apps-dwm/README.md)。
- 主表面的帧不经 `pfnPresentCb`，系统直接扫描主表面的分配；识别、标记与 `SetDisplayMode` 见[主表面与切换显示模式](present/primary-mode/README.md)。

### 安装与发布

- INF 把四份 DLL 与拒绝名单文件装进 `%13%`（驱动库的 FileRepository 目录），并写 `UserModeDriverName` 与 `UserModeDriverNameWow` 两个软件键；运行时按这两个值装载（`driver/rk3588gpu.inf`）。
- 驱动包的生成与签名、装包与恢复见[安装与发布](../install/README.md)；INF 与用户态驱动的注册见[驱动包 › INF 与用户态驱动注册](../install/package/inf/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [Gallium 后端与同步](gallium/README.md)（`D3D-GAL`）
- [几何着色器与流输出](gs-so/README.md)（`D3D-GSSO`）
- [加载与适配器](loading/README.md)（`D3D-LOAD`）
- [管线与绘制](pipeline/README.md)（`D3D-PIPE`）
- [呈现与 DXGI](present/README.md)（`D3D-PRES`）
- [资源与格式](resources/README.md)（`D3D-RES`）
- [着色器翻译](shader-translation/README.md)（`D3D-SHD`）
<!-- docs-tree:end -->

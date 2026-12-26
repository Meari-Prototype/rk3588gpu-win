---
id: D9-LOAD-OPEN
title: 入口与接口版本
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Open.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Private.h
  - mesa:src/gallium/targets/d3d10umd/d3d10.def.in
  - mesa:src/panfrost/lib/kmod/meson.build
---
# 入口与接口版本

D3D9 运行时装入本项目的用户态驱动 DLL 后，按导出名调用驱动入口 `OpenAdapter`。本模块判定一次打开请求成不成立：进程先过拒绝名单，再过接口版本档；两道都过时分配适配器、返回适配器函数表，`DriverVersion` 出参定运行时后续用哪一档的结构布局。

## 职责

- 负责：导出 `OpenAdapter`；在分配适配器之前判定两道门，任一道拒绝就返回 `E_FAIL`；收下时填写 `pfnGetCaps`、`pfnCreateDevice`、`pfnCloseAdapter` 三项适配器函数表，`DriverVersion` 出参按关闭开关写编译档 0x4002 或 Win7 档 0x2003（见"接口档与关闭开关"）。
- 不负责：拒绝名单的来源、条目语法与判定次序，归[拒绝名单](../../../d3d-umd/loading/allowlist/README.md)（`D3D-LOAD-ALLOW`）。本入口调用 D3D10/11 共用的判定入口 `d3d10umd_process_allowed`，共享机制的设计见[拒绝名单与退路](../allowlist/README.md)（`D9-LOAD-ALLOW`）。
- 不负责：适配器函数表各项的行为，归[能力与格式表](../caps/README.md)（`D9-LOAD-CAPS`）与[设备创建与函数表](../../../d3d9/device/create/README.md)（`D9-DEV-CREAT`）。
- 不负责：三份 DLL 的导出表怎样生成、转发 DLL 怎样转发本导出，归[转发 DLL 与多架构](../../../d3d-umd/loading/forwarder/README.md)（`D3D-LOAD-FWD`）。

## 运行时怎样调本入口

x64 `d3d9.dll`（10.0.26100.9549）反汇编查明的装载序列；开发板上的 ARM64X 版未核对：

1. `D3DKMTQueryAdapterInfo` 查询 `KMTQAITYPE_UMDRIVERNAME`，`Version` 取 `KMTUMDVERSION_DX9`，得到用户态驱动文件名。
2. `LoadLibraryExW` 装入该文件，`GetProcAddress("OpenAdapter")` 取入口。取不到入口时打开失败，运行时不会改装别的用户态驱动。
3. 从最高档开始调 `OpenAdapter`：`Interface` 为 9，`Version` 从 0x11000（WDDM 3.2 档）起，被拒换低一档，到 0x2003（Windows 7 档）为止 [SDK: shared/d3dukmdt.h:86、:143]。
4. 打开成立后，运行时按 `DriverVersion` 出参选择后续 DDI 的结构布局。

开发板实测（`DriverVersion` 恒写 0x2003 的包）：运行时送 `Version=0x11000`，本驱动收下并回 0x2003，probe 全过。运行时愿意给最高档，档的最终取舍在本驱动的 `DriverVersion` 出参。

9On12 模式的选择、按程序强制软件适配器的兼容性设置，属于 D3D 运行时的行为，本文不写。

## 入口参数

结构 `D3DDDIARG_OPENADAPTER` 的成员 [SDK: um/d3dumddi.h:4656-4666]：

| 成员 | 方向 | 本驱动的处理 |
|---|---|---|
| `hAdapter` | 出 | 本驱动分配的 `D3D9Adapter *`，后续适配器级 DDI 的句柄 |
| `Interface` | 入 | 接口号，D3D9 运行时送 9 |
| `Version` | 入 | 运行时传入的接口版本档，进第二道门 |
| `pAdapterCallbacks` | 入 | 运行时适配器回调表 3 项 [SDK: um/d3dumddi.h:4633-4640]，整表存进适配器 |
| `pAdapterFuncs` | 出 | 驱动填写的适配器函数表 3 项 [SDK: um/d3dumddi.h:4649-4654] |
| `DriverVersion` | 出 | 关闭开关不设写 0x4002（`D3D_UMD_INTERFACE_VERSION_WDDM1_3`，编译档），开关开着写 0x2003 [SDK: shared/d3dukmdt.h:91、:86] |

## 接口档与关闭开关

接受到 WDDM1_3 档（0x4002）：D3D9 文件（`D3D9Private.h` 起的全部 `D3D9*` 编译单元）按该档编 `d3dumddi.h`，设备函数表按该档布局 140 项（构成与处置见[设备创建与函数表](../../../d3d9/device/create/README.md)的"设备函数表"），`DriverVersion` 出参报同一档，运行时对后续 DDI 的参数结构按 WDDM1_3 布局解释，两边一致。定这一档的理由：D3D9 DDI 在 Win7 档之后的功能扩展到这里收口——WIN8 档加显存让出与收回（`pfnOfferResources`、`pfnReclaimResources`）与 `CreateResource2`，都已接；WDDM1_3 档加 `Present1` 与 `Flush1`，也已接；再往上的档只加驻留管理与跨进程同步入口（WDDM2_0 的 `pfnTrimResidencySet`、WDDM2_1_2 的 `pfnAcquireResource`/`pfnReleaseResource`），本驱动用不到。各档在 Win7 档之上加的设备函数逐项清单在[设备创建与函数表](../../../d3d9/device/create/README.md)。

不设新档时的旧行为用关闭开关留着：环境变量 `RK_UMD_D3D9_WIN7` 的值恰好是 `1` 时，`DriverVersion` 退回 0x2003，运行时对后续 DDI 按 Win7 档布局解释——函数表只认前 121 项，本驱动多填的 19 项不会被调，行为与只填 121 项的表逐项相同。取值与读法照 D3D10/11 前端的测试开关（`RK_UMD_FL11` 一节的做法）：只认进程环境变量、每次打开适配器现读、判定是纯函数（`D3D9Open.h` 的 `Win7SwitchOn`，"0"、空串、`true`、` 1`、`11` 都不算开）。

| 名称 | 取值 | 缺省 | 作用 | 什么时候读 |
|---|---|---|---|---|
| 环境变量 `RK_UMD_D3D9_WIN7` | 字符串恰好 `1` | 不设（新档 0x4002） | `DriverVersion` 退回 0x2003，整体回到 Win7 档行为（生成驱动包前的回退路径） | 每次 `OpenAdapter` 现读 |
| 环境变量 `RK_UMD_D3D9_CAPS_R1` | 逗号分隔的组名 `d3d9`、`format`、`query`、`gamma` | 不设 | 列出的 `GetCaps` 组按退回表应答，取值、分组与开关行见[能力与格式表](../caps/README.md#退回开关%20RK_UMD_D3D9_CAPS_R1) | 每次 `OpenAdapter` 现读，在分配适配器之后、建格式表之前 |

开发板实测：不设开关时 `ACCEPT` 行是 `Version=0x00011000 DriverVersion=0x00004002`，设 `RK_UMD_D3D9_WIN7=1` 后是 `DriverVersion=0x00002003`，两种接口档下运行时查询完能力的表现相同。运行时接受 0x4002 档的打开。

## 日志行

| 日志行（原文） | 出现条件 |
|---|---|
| `OpenAdapter: REJECT Version=0x<取值> (version out of range; accept 0x2003-0x11000) DriverVersion=0x<本次的档>` | 进程已过名单门、`Version` 在 0x2003～0x11000 之外 |
| `OpenAdapter: ACCEPT Interface=<接口号> Version=0x<接受的档> DriverVersion=0x<本次的档>` | 两道门都过；接口号、接受的档与报出的档成对记录，供板上对账 |
| `OpenAdapter: d3d9 win7 switch: on -> report the Win7 DDI 0x2003 (env RK_UMD_D3D9_WIN7=1)` | 关闭开关开着。前 3 次全打、之后按采样口径，从关变开的那一次行尾带 ` [changed]`；关着时一个字不打（ACCEPT 行的 `DriverVersion` 已写出这次用的档） |
| `OpenAdapter: REFUSE process <进程名> (deny: <来源>)` | 进程被拒绝名单或总开关拦下。这一行由共享判定入口输出，本入口不重复写 |
| `OpenAdapter: d3d9 caps r1 switch: groups=<组列表> unknown=<段数> (env RK_UMD_D3D9_CAPS_R1=<原值>) -> …` | 退回开关设了值，每次打开都写；行尾写四组的退回表与缺省应答差几项（全文见能力与格式表） |
| `WARNING: d3d9ddi: OpenAdapter: format table breaks a D3D9 runtime rule rule=<规则> row=<行号> format=<格式值> ops=0x<Operations> table=<default\|round-1> -> …` | 建好的格式表违反运行时的整表规则（运行时会停用 HAL），每进程一次 |

## 测试

单测 `D3D9Open_test.cpp`（注册在 `src/panfrost/lib/kmod/meson.build`，x64 主机档运行）四组输入：

| 组 | 输入 | 期望结果 |
|---|---|---|
| 档内版本 | SDK 头在 0x2003～0x11000 内定义的全部 33 个档位值，从高到低逐个输入 | `AcceptsVersion` 为真，`DecideOpen` 放行 |
| 档外版本 | 0（结构清零后的值）、0xC（VISTA 档）、区间两端外一格、假想的更高档、全 1 | 拒绝，原因记 `OPEN_REJECT_VERSION` |
| 名单组合 | 用真实的 `EvaluateDeny` 组合：无名单、旧允许名单的放行条目、拒绝名单点名、`*`、旧名单 `!*`、总开关 | 前两种放行，后四种在进程门被拒 |
| 开关与 DriverVersion | 开关取值逐个输入（恰好 `1`、`0`、空串、`true`、` 1`、`11`、NULL）；`DriverVersionFor` 按开关两态 × 编译档两态组合 | 恰为 `1` 才开；编译档 0x4002 时开=0x2003、关=0x4002；编译档 0x2003 时两态恒 0x2003 |

开发板实测：运行时送 0x11000，`DriverVersion` 恒写 0x2003 的包回 0x2003；新档与开关两态下，不设开关回 0x4002、`RK_UMD_D3D9_WIN7=1` 回 0x2003，运行时两档都收下。这两个实收值未回填进单测。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp` | `OpenAdapter`（门判定、适配器分配、函数表填写）、`D3D9DriverVersion`（开关读取与 DriverVersion 取值）、`D3D9Win7SwitchRead` |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Open.h` | 两道门的纯判定：`DecideOpen`、`AcceptsVersion`、档位区间与拒绝原因名；编译档常量、开关判定 `Win7SwitchOn`、`DriverVersionFor` |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Private.h` | D3D9 文件的编译档（`D3D_UMD_INTERFACE_VERSION` 定为 WDDM1_3） |
| `src/gallium/targets/d3d10umd/d3d10.def.in` | 导出表模板，`OpenAdapter@4`；三份架构 DLL 共用，转发 DLL 按名转发 |
| `src/panfrost/lib/kmod/meson.build` | 单测注册（x64 主机档） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[设备与状态](../../device/README.md)（`D9-DEV`）、[D3D9 测试与验证](../../testing/README.md)（`D9-TEST`）、[D3D9 视频](../../../video/dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：两道门的判定次序、区间比较的选择、定档 WDDM1_3 与关闭开关的理由。

## 术语

| 术语 | 定义 |
|---|---|
| 接口版本档 | `D3D_UMD_INTERFACE_VERSION` 的一个取值，决定 DDI 参数结构的布局 |
| 编译档 | D3D9 文件编 `d3dumddi.h` 用的档（`D3D9Private.h` 定为 WDDM1_3），决定本驱动看到的结构布局 |
| 适配器函数表 | `D3DDDI_ADAPTERFUNCS`：运行时打开适配器后调用的三个驱动入口 |
| 试档 | 运行时从高到低逐个接口版本档调用 `OpenAdapter`，直到某档被接受 |

其余术语见[加载与适配器](../README.md#术语)。

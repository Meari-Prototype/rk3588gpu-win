# 入口与接口版本的设计

本文件写 `OpenAdapter` 两道门的工作原理、判定规则与设计选择。

## 概述

一次打开请求由两道门决定成不成立：进程门与接口版本门。判定收在 `D3D9Open.h` 的纯函数 `DecideOpen` 里，不依赖 Windows 头文件与 gallium，电脑上的单测能覆盖全部组合；涉及系统调用的部分（名单读取、日志输出、函数表填写）在 `D3D9Adapter.cpp` 的 `OpenAdapter`。任一道门拒绝时返回 `E_FAIL`，此时适配器未分配。判定次序是先进程门、后版本门。

`D3D9Adapter.cpp` 用 `static_assert` 把 `D3D9Open.h` 里写死的区间端点与 SDK 头对齐，写死的值与头文件漂移时编译失败。

## 进程门

`OpenAdapter` 调 `d3d10umd_process_allowed`（`X3Smoke.cpp`），与 D3D10/11 的 `OpenAdapter10`、`OpenAdapter10_2` 用同一个入口。名单读取、判定次序与 `ACCEPT`/`REFUSE` 日志都在那个入口里，本入口不重复写。进程被拒时 `DecideOpen` 返回 `OPEN_REJECT_PROCESS`，`OpenAdapter` 直接返回 `E_FAIL`。共享机制本身见[拒绝名单与退路](../allowlist/design.md)。

## 接口版本门

`AcceptsVersion` 做区间比较：收 0x2003～0x11000，即 `D3D_UMD_INTERFACE_VERSION_WIN7` 到 `D3D_UMD_INTERFACE_VERSION_WDDM3_2_1` [SDK: shared/d3dukmdt.h:86、:143]。这个区间是运行时试档的范围：反汇编数到 x64 `d3d9.dll` 从 0x11000 起逐档下试，最低到 0x2003。档外的值返回 `E_FAIL` 并输出 `REJECT` 行，运行时换低一档再试；已在最低档仍被拒时，这次打开失败。

区间比较而不是逐档点名的原因：SDK 头在区间内定义了 33 个接口版本值，运行时只试其中 17 档；逐档点名覆盖不了未点名的值，每出一个新档还要改判定。代价：区间内 SDK 头没有定义的值也会被收下。

## DriverVersion 报编译档 WDDM1_3，关闭开关退回 Win7 档

本驱动的 D3D9 头按 `D3D_UMD_INTERFACE_VERSION_WDDM1_3` 编译（`D3D9Private.h`），`D3DDDI_DEVICEFUNCS` 与各入参结构都是 WDDM1_3 档布局；`DriverVersion` 出参报同一档（0x4002），运行时对后续 DDI 按 WDDM1_3 布局解释，两边一致。当 `DriverVersion` 出参写低于编译档的值时，运行时按低档布局解释参数—— Win7 档布局是 WDDM1_3 布局的前缀（各档的块按序追加，前 121 项成员与布局相同），运行时按 Win7 档不认识后面的成员也不会调，因此出参写 0x2003 与 0x4002 都自洽，方向是安全的；反过来（编译档低于出参档）才是参数解释错位。

编译档定 WDDM1_3 而不是更高的档：D3D9 DDI 在 Win7 档之后的功能扩展到这里收口——WIN8 档加让出与收回（`pfnOfferResources`、`pfnReclaimResources`）与 `CreateResource2`，都已接；WDDM1_3 档加 `Present1` 与 `Flush1`，也已接；WDDM2_0 及以后只加驻留管理与跨进程同步入口，本驱动用不到。定档的逐项依据（各档加了哪些设备函数）见[设备创建与函数表](../../../d3d9/device/create/README.md)。

旧行为（`DriverVersion` 恒 0x2003、运行时按 Win7 档交互）用关闭开关 `RK_UMD_D3D9_WIN7`（值恰好 `1`）留着，取值与读法照 D3D10/11 前端的测试开关：只认进程环境变量、每次打开适配器现读、开着才写日志。开关是接口档出问题时的回退路径。

两个板上事实支撑这个设计：

- 运行时愿意给最高档：开发板实测 `Version=0x11000`。
- 运行时的回调表不按 `DriverVersion` 裁剪：`DriverVersion=0x2003`（Win7 档的回调表只有 22 项）时，回调传输要读的 53 项前缀照样有值，panfrost 屏建成、probe 全过（开发板实测）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 进程门复用 D3D10/11 的判定入口 | 同一进程可能先调 D3D10/11 入口、再经 `d3d9.dll` 调本入口；名单与判定只有一份时，放行结果一致，日志每进程各写一次 | 本入口自己读名单：两处名单会判出不同结果，排障要对照两份配置 | `D3D9Adapter.cpp` 的 `OpenAdapter` |
| 版本门按区间比较 | SDK 头区间内定义 33 个值、运行时只试 17 档；区间比较对任何值都有确定结果，新档不用改代码 | 逐档点名 17 档：未点名的值没有确定结果，新档要改判定 | `D3D9Open.h` 的 `AcceptsVersion` |
| 判定在适配器分配之前 | 当适配器在判定之前分配时，每次拒绝都要释放它，少释放一次就泄漏内存；先判定后分配使拒绝路径没有对象需要释放 | 先分配再判定 | `D3D9Adapter.cpp` 的 `OpenAdapter` |
| 编译档定 WDDM1_3，`DriverVersion` 报同一档 | 覆盖让出、收回、CreateResource2、Present1、Flush1 全部新入口，又是 D3D9 DDI 功能扩展的最后一档；出参与编译档一致使结构布局两边同解 | 出参恒写 0x2003：新入口永远接不上，让出、收回、CreateResource2、Present1、Flush1 没有落点 | `D3D9Private.h`、`D3D9Open.h` 的 `VERSION_COMPILED` |
| 关闭开关 `RK_UMD_D3D9_WIN7` 退回 Win7 档 | 新档的结构变化板上没实收过，出问题要有一条不重编驱动包的回退路径；旧行为与 Win7 档逐项相同（Win7 布局是 WDDM1_3 布局的前缀） | 无开关：出问题时只能回退整包 | `D3D9Open.h` 的 `Win7SwitchOn`、`DriverVersionFor` |

## 未查到与未验证

- 9On12 模式（`D3D9_UMD_MODE`）在 WDDM 3.2 头文件里有定义；运行时按哪条规则选择 9On12 模式未查到 [SDK: um/d3dumddi.h:4671-4679]。
- 运行时对 `DriverVersion=0x4002` 的接受度：开发板实测运行时收下 0x4002 档的打开并接着查询 `GetCaps`；按 WDDM1_3 布局调设备 DDI、回调表是否仍给全量，还要等建成设备后核对。出问题用开关 `RK_UMD_D3D9_WIN7=1` 退回。
- 运行时按 Win7 档交互时会不会调函数表 121 项之后的成员：按档协商的语义不会调（`DriverVersion` 决定布局的 SDK 语义）[推断]，上板若有 `unsupported` 桩行且开关为关，带回日志。

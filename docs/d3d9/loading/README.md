---
id: D9-LOAD
title: 加载与适配器
paths: []
---
# 加载与适配器

上级：[D3D9 用户态驱动](../README.md)。

本模块实现 D3D9 驱动接口（DDI）的装载段：D3D9 运行时 `d3d9.dll` 按进程架构装入本项目的用户态驱动 DLL，调 `OpenAdapter` 打开适配器、查询能力，然后建设备。本模块负责从导出入口到能力应答这一段，让 D3D9 运行时能在本 GPU 上完成适配器级的打开与查询。

## 下级模块怎样配合

一次打开按下面的次序经过三个下级模块；打开完成后，运行时调 `pfnCreateDevice`，进入[设备与状态](../device/README.md)（`D9-DEV`）：

1. [拒绝名单与退路](allowlist/README.md)（`D9-LOAD-ALLOW`）：进程门。缺省放行；拒绝名单里的进程在第一道门返回失败。
2. [入口与接口版本](open-adapter/README.md)（`D9-LOAD-OPEN`）：接口版本门与适配器分配。打开时按 panfrost v10 支持裁剪格式表、计算适配器级采样位，存进适配器。
3. [能力与格式表](caps/README.md)（`D9-LOAD-CAPS`）：`pfnGetCaps` 按适配器里存好的格式表与写死的能力字段应答。

共用的数据与规则：

- 适配器对象 `D3D9Adapter`（`D3D9Private.h`）：运行时适配器句柄 `hRTAdapter`、适配器回调表、裁剪后的格式表（`caps_formats`、`caps_format_count`）与适配器级采样位（`ms_types`）。入口写入，能力查询读取。
- 纯判定头：不依赖 Windows 头与 gallium 的判定收在 `D3D9Open.h`、`D3D9Caps.h`、`D3D9FuncTable.h`，与 D3D10/11 前端共用的名单判定收在 `UmdPolicy.h`；涉及系统调用的部分在 `D3D9Adapter.cpp` 与 `X3Smoke.cpp`。单测统一注册在 `src/panfrost/lib/kmod/meson.build`（x64 主机档运行）。
- 结构布局：D3D9 侧的头按编译档 WDDM1_3（`D3D_UMD_INTERFACE_VERSION_WDDM1_3`）编译，`DriverVersion` 出参报 0x4002，关闭开关 `RK_UMD_D3D9_WIN7=1` 时退回 0x2003（见[入口与接口版本](open-adapter/README.md)）。

边界：

| 不管什么 | 归谁 |
|---|---|
| D3D10/11 驱动接口、转发 DLL、拒绝名单的机制 | [D3D 用户态驱动](../../d3d-umd/README.md)（`D3D`） |
| 内核分配、提交、翻页 | [GPU 内核驱动](../../kmd/README.md)（`KMD`） |
| D3D9 的 DXVA2 视频解码与视频处理 | [D3D9 视频](../../video/dxva2/README.md)（`VID-D9V`）；解码组、视频处理组与 DXVA-HD 组的能力类型已接上，扩展设备的 GUID 数为 0；解码的 7 个函数表成员有实现，视频处理与 DXVA-HD 的函数表成员是桩 |
| 经 D3D12 实现 D3D9（D3D9On12） | [D3D12](../../d3d12/README.md)（`D3D12`） |
| 建设备之后的设备行为 | [设备与状态](../device/README.md)（`D9-DEV`） |

## 多架构与转发

三份架构 DLL（ARM64、x64、x86）用同一份导出模板（`src/gallium/targets/d3d10umd/d3d10.def.in`），都导出 `OpenAdapter@4`；转发 DLL 按名转发。运行时按 `KMTUMDVERSION_DX9` 取哪份文件、转发 DLL 怎样工作的规则见[转发 DLL 与多架构](../../d3d-umd/loading/forwarder/README.md)（`D3D-LOAD-FWD`），本文不重复。

## 参考实现

D3D9 驱动接口的底子来自 `ref/virtio-win-mesa`（mesa 26.1.0 分叉，`https://github.com/arehnman/virtio-win-mesa`，MIT 许可）的 10 个 `D3D9*` 文件，按原样导入 mesa 源码树的 `src/gallium/frontends/d3d10umd/`，与 D3D10/11 前端编进同一份 DLL；来源提交与各文件原始 SHA-256 记在每个文件头。着色器翻译部分取自 mesa Nine 删除前的 `nine_shader.c`，输出 TGSI。

导入时参考实现面向虚拟 GPU 平台，日志、内核接口、Venus 查询各有自己的层。本项目侧的改动把平台层逐个换成对应模块的路径：

| 参考实现的层 | 换成 |
|---|---|
| 日志、调试开关、携带标签的 flush | `Debug.h` 的 `DebugPrintf`/`DebugPrintfV`、`debug_get_bool_option`、`pipe_context::flush` |
| 内核接口层的建设备、驻留与函数指针垫片 | 本项目建屏幕与上下文的路径（[设备创建与函数表](../device/create/README.md)） |
| Venus 查询的多重采样与各向异性 | panfrost v10 屏能力（[能力与格式表](caps/README.md)） |
| 分配私有数据与资源所有权垫片 | 本项目的两级私有数据结构（`D3D9Alloc.h`，见[资源与分配](../resources/alloc/README.md)） |
| Present 信息结构与 flush 呈现路径 | 运行时回调 `pfnPresentCb`（`D3D9Present.h` 判定，[窗口呈现](../present/windowed/README.md)） |

平台垫片 `D3D9Platform.h` 只剩 WDK 头的聚合。参考实现填的设备函数表只有 82 项，没有 `Present1`、`Flush1`、`CreateResource2`、显存让出与视频；本驱动的函数表按处置表填满 140 项（编译档 WDDM1_3 布局，关闭开关退回 Win7 档 121 项），现状见[设备创建与函数表](../device/create/README.md)。

## 依赖与被依赖

- 依赖：panfrost gallium 驱动的 v10 能力数据；D3D 用户态驱动的屏幕、内核回调、分配私有数据与拒绝名单；D3D9 运行时的装载规则（按名取入口、试档）。
- 被依赖：所有窗口落在本 GPU 显示器上的 D3D9 与 D3D9Ex 程序，包括 WPF 程序；[D3D9 视频](../../video/dxva2/README.md)（`VID-D9V`，依赖本模块的能力应答）；[D3D9 测试与验证](../testing/README.md)（`D9-TEST`）。

## 本目录的文件

只有本文件；下级模块见下面的目录。

## 下级模块

<!-- docs-tree:begin -->
- [入口与接口版本](open-adapter/README.md)（`D9-LOAD-OPEN`）：三个架构导出 OpenAdapter；接口档报告 WDDM1_3，开关 RK_UMD_D3D9_WIN7=1 时退回 Win7 档；转发 DLL 的必需导出。
- [拒绝名单与退路](allowlist/README.md)（`D9-LOAD-ALLOW`）：与 D3D 用户态驱动同一份名单；被拒进程返回失败；转给 WARP 的退路。
- [能力与格式表](caps/README.md)（`D9-LOAD-CAPS`）：GetCaps 按编进 DLL 的 panfrost v10 能力数据回答；格式表（含 FOURCC 格式）按 panfrost 裁剪，显示模式与 3D 加速两位按满配表成对报告；打开适配器时按运行时的整表规则自查。
<!-- docs-tree:end -->

## 术语

| 术语 | 定义 |
|---|---|
| DDI | 驱动接口：运行时调用用户态驱动的函数表 |
| 适配器 | 一块 GPU 在系统里的抽象；D3D9 运行时按适配器打开驱动 |
| WoW64 | 64 位 Windows 运行 32 位程序的子系统 |
| ARM64X、ARM64EC | ARM64 Windows 上同时含 ARM64 与 x64 兼容代码的映像格式 |

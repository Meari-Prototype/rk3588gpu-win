---
id: D9
title: D3D9 用户态驱动
paths: []
---
# D3D9 用户态驱动

上级：[文档总入口](../README.md)。

本大模块在 D3D 用户态驱动的同一个 DLL 里实现 D3D9 驱动接口（DDI），让 D3D9 与 D3D9Ex 程序（含 WPF）用上本 GPU。底子是移植的参考实现（`ref/virtio-win-mesa` 的 D3D9 前端，见[加载与适配器](loading/README.md)的"参考实现"），运行在 panfrost gallium 上；着色器翻译取自 mesa Nine 删除前的 `nine_shader.c`。十九个小模块都已实现并随驱动包发布。完整回归在开发板上没有失败项，覆盖 `d3d9probe` 十四个子命令三个架构、ARM64 的全屏独占 `-fs`、整卡复位后的设备移除 `-removed`、DXUT 示例、ILSpy、Unigine 两个基准与 TrackMania。Gamma 与光标由运行时与内核处理，驱动侧没有入口。设备丢失中由驱动先察觉的回调错误码一路在开发板上没有触发场景，见[设备丢失与移除](present/device-lost/README.md)。

## D3D9 运行时怎样找到本驱动

`d3d9.dll` 按程序窗口所在显示器的适配器，向 dxgkrnl 查 DX9 用户态驱动名，再取它的 `OpenAdapter`：

| 窗口所在显示器属于 | 用户态驱动名 | 结果 |
|---|---|---|
| 本 GPU（完整显示适配器） | `rk3588gpu_umd.dll`；32 位进程是 `rk3588gpu_umd_x86.dll` | 装载本项目的 D3D9 驱动，见[加载与适配器](loading/README.md)（`D9-LOAD`） |
| 虚拟显示器（旧路径）配对的渲染适配器 | 同上 | 同上（dxgkrnl 对配对适配器转发同一查询 [推断]） |
| HDMI 显示驱动（只显示的驱动） | `d3d10warp.dll` | WARP 的 CPU 渲染 |

第三行的依据是同一台机器上 DX11 项的开发板实测，DX9 项相同 [推断]。运行时侧还有两条：取不到 `OpenAdapter` 时，`d3d9.dll` 没有改装 WARP 或 D3D9On12 的分支（反汇编 x64 `d3d9.dll` 10.0.26100.9549）；`d3d9.dll` 枚举适配器不列软件适配器。这些行为归[D3D 运行时](../external/d3d-runtime/README.md)（`EXT-D3RT`）。

## 六个中模块怎样配合

1. [加载与适配器](loading/README.md)（`D9-LOAD`）：进程门、`OpenAdapter` 的接口版本门与适配器分配、`pfnGetCaps` 能力应答。打开适配器建出适配器对象。
2. [设备与状态](device/README.md)（`D9-DEV`）：`pfnCreateDevice` 建设备对象与 140 项函数表；渲染、采样与纹理阶段状态；固定功能着色器的识别与常量。
3. [资源与传输](resources/README.md)（`D9-RES`）：资源建毁与自建分配、Lock 与上传、位块传输与填充、共享与查询。
4. [着色器翻译](shaders/README.md)（`D9-SHD`）：D3D9 字节码翻译成 TGSI，经 `tgsi_to_nir` 交给 panfrost 编译；D3D9 专有语义与常量布局。
5. [呈现与全屏](present/README.md)（`D9-PRES`）：`pfnPresent` 经运行时回调交帧，交帧前登记 GPU 拷贝程序；全屏与设备丢失的两个下级模块。
6. [D3D9 测试与验证](testing/README.md)（`D9-TEST`）：`d3d9probe` 探针与回归中的 D3D9 步骤。

一次呈现的接力：装载与能力（`D9-LOAD`）→ 建设备（`D9-DEV`）→ 建资源与上传（`D9-RES`）→ 着色器翻译（`D9-SHD`）→ 状态与绘制（`D9-DEV`）→ 交帧（`D9-PRES`）。

## 共用的数据与规则

各中模块自己的共用数据写在各自 README，这里只写下级模块没有展开的部分：

- 三个核心对象都在 `D3D9Private.h`：适配器 `D3D9Adapter`（打开适配器时建）、设备 `D3D9Device`（建设备时建）、资源 `D3D9Resource` 与子资源 `D3D9SubResource`（建资源时建）。入口模块建出，其余模块读写。
- 纯判定头不依赖 Windows 头与 gallium：`D3D9Open.h`、`D3D9Caps.h`、`D3D9FuncTable.h`、`D3D9Lock.h`、`D3D9Alloc.h`、`D3D9Present.h`、`D3D9ShaderScan.h`、`D3D9Lost.h`、`D3D9Offer.h`。位值写死并注明 SDK 出处，实现文件用 `static_assert` 与 SDK 头对齐。单测统一注册在 `src/panfrost/lib/kmod/meson.build`（x64 主机档运行）。
- 结构布局按编译档（WDDM1_3 档，`D3D_UMD_INTERFACE_VERSION` 0x4002）编译；设备函数表按该档布局 140 项（108 有实现＋31 未实现桩＋1 保留槽），定档理由与关闭开关见[加载与适配器 › 入口与接口版本](loading/open-adapter/README.md)；未实现桩第一次被调输出成员名并返回 `E_NOTIMPL`。
- 与 D3D10/11 前端共用的部分：建屏幕与回调传输（[kmod Windows 后端](../umd-common/kmod-win/README.md)，`UMC-KMOD`）、拒绝名单（`UmdPolicy.h`）、GPU 拷贝程序（`PresentKit.cpp`，[blit 交换链](../d3d-umd/present/blt-swapchain/README.md)，`D3D-PRES-BLT`）；两个前端的停用标记与登记状态各管各的。
- 日志：拒绝与失败写对象、字段、取值与返回码，同一个原因只写第一次、之后只计数。

## 边界

| 不管什么 | 归谁 |
|---|---|
| D3D10/11 驱动接口、转发 DLL 与安装 | [D3D 用户态驱动](../d3d-umd/README.md)（`D3D`） |
| 内核分配、提交、翻页与故障恢复 | [GPU 内核驱动](../kmd/README.md)（`KMD`） |
| 经 D3D12 实现 D3D9（D3D9On12） | [D3D12](../d3d12/README.md)（`D3D12`） |
| D3D9 的 DXVA2 解码与视频处理 | [D3D9 视频](../video/dxva2/README.md)（`VID-D9V`）；解码组的能力类型已按 D3D11 一侧同一份 profile 表回答，解码的 7 个函数表成员已接上有实现（[解码设备与帧](../video/dxva2/decode/design.md)）；视频处理组的能力类型已按驱动级常量回答，扩展设备的 GUID 数为 0，DXVA-HD 的能力类型已按驱动级常量回答且 `Caps3` 置 `D3DCAPS3_DXVAHD`；视频处理的 6 个函数表成员与 DXVA-HD 的 7 个已接上有实现（[视频处理设备与绘制](../video/dxva2/video-process/design.md)） |
| DXVK（把 D3D9 翻成 Vulkan 的替换 DLL） | 不做：PanVK 缺 DXVK 必需的 Vulkan 特性（`geometryShader`、`fillModeNonSolid`、`multiViewport`、`shaderClipDistance`、`shaderCullDistance`），不改 Vulkan 驱动时任何版本的 DXVK 都建不了设备；32 位程序另需 x86 Vulkan 驱动（[32 位程序](../opengl/loading/x86/README.md)） |
| `d3d9.dll` 的装载、适配器枚举与兼容行为 | [D3D 运行时](../external/d3d-runtime/README.md)（`EXT-D3RT`） |

## D3D9On12 与 Nine

- D3D9On12 是系统组件（`d3d9on12.dll`），在适配器上建 D3D12 设备、把 D3D9 驱动接口翻成 D3D12 调用，失败时不退 WARP；要用它先有 D3D12 驱动。
- mesa 的 D3D9 API 前端 Nine 在 25.1 弃用、25.2 删除 `[参考: docs/relnotes/25.1.0.rst:2880][参考: docs/relnotes/25.2.0.rst:3766]`，本项目用的 mesa 里没有；它的着色器翻译已随参考实现移植进来，见[翻译出口](shaders/translate/README.md)（`D9-SHD-XLAT`）。

## 下级模块

<!-- docs-tree:begin -->
- [设备与状态](device/README.md)（`D9-DEV`）
- [加载与适配器](loading/README.md)（`D9-LOAD`）
- [呈现与全屏](present/README.md)（`D9-PRES`）
- [资源与传输](resources/README.md)（`D9-RES`）
- [着色器翻译](shaders/README.md)（`D9-SHD`）
- [D3D9 测试与验证](testing/README.md)（`D9-TEST`）
<!-- docs-tree:end -->

## 术语

| 术语 | 定义 |
|---|---|
| DDI | 驱动接口：运行时调用用户态驱动的函数表 |
| D3D9On12 | 系统组件，把 D3D9 驱动接口翻成 D3D12 调用 |
| DXVK | 把 D3D9～11 翻成 Vulkan 的开源 DLL，放在程序目录替换系统 DLL |
| HAL 设备 | D3D9 用硬件驱动建的设备 |
| WARP | 微软的 CPU 软件光栅化器，文件 `d3d10warp.dll` |
| Nine | mesa 曾有的 D3D9 API 前端，已删除；本项目的翻译器取自它 |

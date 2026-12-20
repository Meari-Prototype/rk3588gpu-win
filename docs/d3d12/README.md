---
id: D12
title: D3D12 驱动
paths: []
---
# D3D12 驱动

本大模块新写 D3D12 DDI 前端，静态链接 PanVK 并直接调用 PanVK 的内部对象；DXIL 经 dxil-spirv、DXBC 经 dxbc-spirv 翻成 SPIR-V。范围包括加载与设备、PanVK 后端接口、内存与缓冲资源、队列与同步、描述符与根签名、着色器与管线、命令与绘制、呈现、平铺与 12_x 能力，以及系统组件验证与测试。本文写现状、D3D12 在系统里的位置，以及 D3D12 可用之后哪些系统层能使用。

## 现状

| 情形 | 表现 | 依据 |
|---|---|---|
| 应用在本项目适配器上建 D3D12 设备 | 功能等级 11_0 建设备成功；运行时装入 `rk3588gpu_umd12.dll`，它再装入同目录的 `rk3588gpu_umd12_arm64.dll` | 开发板实测：`D3D12CreateDevice` 回 `0x00000000` |
| 报告的功能等级 | 缺省报 11_0；硬件没有可变速率着色、保守光栅化、光栅化有序视图与双精度，不报 12_2 | 见[功能等级与 Mali-G610 的缺口](loading/README.md#功能等级与%20Mali-G610%20的缺口) |
| 退回软件设备 | D3D12 不自动退回 WARP；只有自己枚举并选 Microsoft Basic Render 的程序能获得软件设备 | 开发板实测 |
| D3D12 用户态驱动的导出 | `OpenAdapter12` | `d3d12umd.def.in` 的导出表 |
| 运行时查询 D3D12 用户态驱动的文件名 | `KMTUMDVERSION_DX12` 一项返回 DriverStore 里 `rk3588gpu_umd12.dll` 的路径；D3D9、D3D10、D3D11 三项返回 D3D 用户态驱动的垫片 | 开发板实测 |

- INF 的 `UserModeDriverName` 写 4 项，第 4 项是 `rk3588gpu_umd12.dll`；32 位进程读 `UserModeDriverNameWow`，第 4 项是 `rk3588gpu_umd12_x86.dll`。运行时按第 4 项装载 D3D12 用户态驱动，依据见[构建与装载的外部规则](loading/build-load/platform.md)。
- 系统缓存程序 `dxgiadaptercache.exe` 在每个适配器上建一次 D3D12 设备，见[允许列表的平台规则](../d3d-umd/loading/allowlist/platform.md)。

## 两个下级模块的关系

- [D3D12 用户态驱动](loading/README.md)实现 D3D12 的 DDI，是本大模块要写代码的部分。
- [DirectML](system-layers/directml/README.md)是系统或程序自带的组件，本项目不写它的代码。D3D12 的计算队列可用后即可验证。
- DirectML 能在只有计算与复制队列的核心级设备上运行 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d12/core-feature-levels]`。因此 D3D12 用户态驱动做到计算子集后，DirectML 就有了前提 `[推断]`。

## 在系统里的位置

1. 应用调 `d3d12.dll` 与 `D3D12Core.dll`（D3D12 运行时）。系统的这两个文件是 ARM64X，x64 模拟进程也用原生运行时 `[网页: https://learn.microsoft.com/windows/arm/apps-on-arm-x86-emulation]`。
2. 运行时取 `UserModeDriverName` 的第 4 项（D3D9、D3D10、D3D11、D3D12 依次是第 1～4 项），装载该 DLL 并取导出 `OpenAdapter12` `[SDK: shared/d3dkmthk.h:1830-1839][网页: https://issuetracker.unity3d.com/issues/dx12-editor-crashes-on-openadapter12-when-exiting-play-mode]`。本项目的设计是在第 4 项注册单独的 ARM64X 垫片 `rk3588gpu_umd12.dll`，见[构建与装载](loading/build-load/README.md)。
3. D3D 用户态驱动经运行时回调访问 GPU 内核驱动：建分配、驻留、映射 GPU 地址、建上下文、提交、监视栅栏 `[SDK: um/d3d12umddi.h:2624-2650]`。
4. GPU 内核驱动按软件调度执行，与 D3D11 的提交路径相同，见[GPU 内核驱动 › 一次提交从用户态到完成通知](../kmd/README.md#一次提交从用户态到完成通知)。

## D3D12 可用之后能使用的系统层

| 层 | 怎样被用上 | 对 D3D12 的要求 | 依据 |
|---|---|---|---|
| D3D9On12 | 应用调 `Direct3DCreate9On12`；驱动经 `QueryDesiredMode` 回 `D3D9_UMD_MODE_SYSTEM9ON12` 时，运行时改装系统的 `d3d9on12.dll`。该定义在 WDDM 3.2 的宏下，导出名未确认 | 功能等级 11_0 图形 | `[SDK: um/d3dumddi.h:4671-4679][网页: https://github.com/microsoft/D3D9On12]` |
| D3D11On12 | 应用调 `D3D11On12CreateDevice`；驱动侧的 `D3D11_UMD_MODE_SYSTEM11ON12` 标注系统保留，且前提是有 D3D11 用户态驱动 | 同上 | `[SDK: um/d3d10umddi.h:7669-7678][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/ne-d3d10umddi-d3d11_umd_mode]` |
| OpenCLOn12 | Store 的兼容包；按 DXCore 的核心计算属性列适配器，以 `1_0_CORE` 建设备 | 核心计算级与 DXIL | `[SDK: um/dxcore_interface.h:234][网页: https://github.com/microsoft/OpenCLOn12]` |
| GLOn12（mesa 的 `d3d12` 驱动） | 兼容包；只在没有原生 OpenGL 驱动时用 | 核心级或 11_0；只发 DXIL | `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_screen.cpp:1572-1615]` |
| Dozen（Vulkan 建在 D3D12 上） | 兼容包 | 着色器模型 6.1 起 | `[参考: mesa/src/mesa-26.0.8/src/microsoft/vulkan/dzn_device.c:405-415]` |
| 浏览器 WebGPU | Chrome、Edge 在 Windows 上只用 D3D12；Firefox 也走 D3D12 | 11_0 加绑定层级 2；Chrome 另有厂商名单 | 见 [D3D12 用户态驱动](loading/README.md#价值相关的外部事实) |

- 兼容包：Store 包 9NQPSL29BFFF，有 ARM64；最低要求"DirectX 12、功能等级 11" `[网页: https://storeedgefd.dsx.mp.microsoft.com/v9.0/products/9NQPSL29BFFF?market=US&locale=en-us&deviceFamily=Windows.Desktop]`。
- 本项目已有 Vulkan 驱动与 zink 的 OpenGL，Dozen 与 GLOn12 不比现有路线好 `[推断]`。

## 术语

| 术语 | 定义 |
|---|---|
| D3D12 运行时 | 系统的 `d3d12.dll` 与 `D3D12Core.dll`。应用调它，它再调 D3D 用户态驱动的 DDI。 |
| 核心级（`1_0_CORE`） | 只计算设备的 D3D12 档：只有计算与复制队列、只有缓冲资源。 |
| 兼容包 | 微软在 Store 发的 OpenCL、OpenGL、Vulkan 映射层合集，建在 D3D12 上。 |
| 映射层 | 把一种图形接口翻成 D3D12 调用的系统组件，例如 D3D9On12。 |

## 下级模块

<!-- docs-tree:begin -->
- [高级能力与不支持项](advanced/README.md)（`D12-ADV`）
- [PanVK 后端接口](backend/README.md)（`D12-PVK`）
- [描述符与根签名](binding/README.md)（`D12-BIND`）
- [缓存与管线库](cache/README.md)（`D12-CACH`）
- [12_x 命令与状态扩展](cmd-12x/README.md)（`D12-X12`）
- [命令列表与计算命令](commands/README.md)（`D12-CMD`）
- [绘制、拷贝与 Bundle](draw/README.md)（`D12-DRAW`）
- [图形管线状态](gfx-pipelines/README.md)（`D12-PSO`）
- [图形着色器](gfx-shaders/README.md)（`D12-GSH`）
- [几何、细分与流输出接线](gs-tess-so/README.md)（`D12-GTS`）
- [系统集成与诊断](integration/README.md)（`D12-INTG`）
- [加载与设备](loading/README.md)（`D12-LOAD`）
- [内存与缓冲资源](memory/README.md)（`D12-MEM`）
- [呈现与 DXGI](present/README.md)（`D12-PRES`）
- [查询、预测与间接绘制](queries-indirect/README.md)（`D12-QRY`）
- [队列与同步](queues/README.md)（`D12-QUE`）
- [渲染目标与渲染通道](render-targets/README.md)（`D12-RT`）
- [DXIL 着色器与计算管线](shaders/README.md)（`D12-DXIL`）
- [资源共享与互操作](sharing/README.md)（`D12-SHR`）
- [绑定层级 3 与着色器模型 6.x](sm6/README.md)（`D12-SM6`）
- [系统组件验证](system-layers/README.md)（`D12-LAYR`）
- [测试与回归](testing/README.md)（`D12-TEST`）
- [纹理与格式](textures/README.md)（`D12-TEX`）
- [平铺与保留资源](tiled/README.md)（`D12-TILE`）
<!-- docs-tree:end -->

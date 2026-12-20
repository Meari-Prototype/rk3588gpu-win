# D3D11On12 与 D3D9On12 对驱动的要求

本文件写两个映射层怎样使用 D3D12、它们对驱动的要求与每项要求在本驱动上的现状，以及探针与脚本的设计选择。运行方法、结果行与验证记录见 [testing.md](testing.md)，组件介绍见 [README.md](README.md)。

## 概述

D3D11On12 与 D3D9On12 是 Windows 自带的映射层，在应用进程里把 D3D11 与 D3D9 的调用翻译成公开的 D3D12 接口。驱动看到的是普通的 D3D12 调用：建 11_0 设备、查询能力、建资源与描述符堆、记录与提交命令。映射层自身的实现在 `d3d11on12.dll`、`d3d9on12.dll` 与共用的 D3D12TranslationLayer 里，本项目不修改它。

两者都要求 11_0：D3D11On12 以 `D3D_FEATURE_LEVEL_11_0` 建底层设备 `[参考: ext-src\D3D11On12\src\adapter.cpp:48]`，D3D9On12 的最低功能等级同样是 11_0 `[参考: ext-src\ms-d3d9on12\D3D9On12\include\pch.h:182]`。建好之后 D3D11On12 查 `ARCHITECTURE1`、`D3D12_OPTIONS`、`FEATURE_LEVELS` 与 `SHADER_MODEL` `[参考: ext-src\D3D11On12\src\adapter.cpp:51-77]`，并由这些回答换算 D3D11 的管线等级；D3D9On12 必须查到 `OPTIONS3`，查不到即建设备失败 `[参考: ext-src\ms-d3d9on12\D3D9On12\src\9on12Adapter.cpp:272-282]`。

应用的 D3D11 着色器是 DXBC 时，运行时经 `dxilconv.dll` 把它转成 DXIL 再交给驱动。D3D9On12 打开共享资源只经 `OpenResource_Private` 一条路 `[参考: ext-src\ms-d3d9on12\D3D9On12\src\9on12Resource.cpp:295-330]`。

## 对驱动的要求

| 要求 | 来源 | 本驱动现在的回答 | 归属模块 |
|---|---|---|---|
| 以 `D3D_FEATURE_LEVEL_11_0` 建出底层 D3D12 设备 | `[参考: ext-src\D3D11On12\src\adapter.cpp:48]`、`[参考: ext-src\ms-d3d9on12\D3D9On12\include\pch.h:182]` | 不设 `RK_D3D12_LEVEL` 时按逐项判定报出最高等级（开发板上是 11_1），满足；设 `RK_D3D12_LEVEL=11_0` 时 1007 回答 11_0，也满足。开发板实测：`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0` 下 D3D9On12 建出设备 | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`） |
| 建设备之后能查 `ARCHITECTURE1`、`D3D12_OPTIONS`、`FEATURE_LEVELS`、`SHADER_MODEL` | `[参考: ext-src\D3D11On12\src\adapter.cpp:51-77]` | 这几类由运行时向驱动查询对应的能力（1006 的 `D3D12_OPTIONS`、1012 的着色器模型等）；开发板上 D3D9On12 的建设备成功，说明它查的 `OPTIONS3` 也成功 | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`） |
| D3D9On12 必须查到 `D3D12_OPTIONS3`，查不到即建设备失败 | `[参考: ext-src\ms-d3d9on12\D3D9On12\src\9on12Adapter.cpp:272-282]` | `OPTIONS3` 由运行时按驱动的回答组合；开发板实测查询成功 | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`） |
| 建一个 1,000,000 个描述符的着色器可见 CBV/SRV/UAV 堆；不用环形堆时一次建满 | `[参考: ext-src\D3D12TranslationLayer\src\ImmediateContext.cpp:172-183]` | 着色器可见堆的上限 1000000 与采样器堆的 4080 已实现；建成耗时与是否逐个初始化描述符未测 | [描述符堆](../../binding/descriptor-heaps/README.md)（`D12-BIND`） |
| 每个维度的留空描述符都能建 | `[参考: ext-src\D3D12TranslationLayer\src\ImmediateContext.cpp:212-330]` | 层级 2 的留空描述符由 `nullDescriptor` 保证；各维度是否都能建未测 | [视图与描述符](../../binding/README.md)（`D12-BIND`） |
| 建设备之后能查 `D3D12_OPTIONS13` | `[参考: ext-src\D3D12TranslationLayer\src\ImmediateContext.cpp:192]` | 由运行时按驱动回答组合；D3D11On12 一侧未上板，未验证 | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`） |
| 映射层建的共享资源经 `ID3D12CompatibilityDevice::CreateSharedResource` 建，不带深度、不是缓冲、单采样时加 `ALLOW_SIMULTANEOUS_ACCESS` | `[参考: ext-src\D3D12TranslationLayer\src\Resource.cpp:494-551]` | `-on12 -share` 在 WARP 上两个方向都通过；开发板上未验证 | [D3D11On12 与 D3D9On12 适配](../../sharing/on12-interop/README.md)（`D12-SHR-ON12`） |
| `pfnPresent` 接受映射层交来的源资源 | 开发板实测：`pfnPresent: unsupported: source resource … is not a displayable resource (field phSurfacesToPresent[0].hSurface)` | 拒绝；之后的绘制回 `0x88760827`，设备被移除 | [flip 呈现](../../present/flip-present/README.md)（`D12-PRES-FLIP`） |

## 建设备的次序

1. 应用经 `D3D11On12CreateDevice` 或 `Direct3DCreate9On12Ex` 建设备，映射层先用应用给的适配器建一台 11_0 的 D3D12 设备。
2. 映射层查 `ARCHITECTURE1`、`D3D12_OPTIONS`、`FEATURE_LEVELS`、`SHADER_MODEL`，按回答决定 D3D11 的管线等级（D3D9On12 查 `OPTIONS3`）。
3. 映射层建着色器可见的视图堆与采样器堆。不用环形堆时一次建满 1,000,000 个视图描述符与 4080 个采样器描述符。
4. 映射层为各维度各建一个留空描述符。
5. 映射层建命令列表与队列，之后的应用绘制与计算都经这些对象。

## D3D9On12 对三项渲染状态的转换

`9on12states` 的深度偏移、W 缓冲与双源混合三相，结果由 D3D9On12 的转换与 D3D12 运行时的核对决定，驱动只收到转换之后的管线状态。三项的规则如下。

| 渲染状态 | D3D9On12 的做法 | 驱动收到的内容 | 探针的判定 |
|---|---|---|---|
| `D3DRS_DEPTHBIAS` | 单位是归一化深度，按深度格式乘 2^24（D24、D24S8）、2^16（D16）或 2^23（D32F）后转成 `INT32`，作 D3D12 的 `DepthBias` `[参考: ext-src\ms-d3d9on12\D3D9On12\include\9on12PipelineStateStructures.h:322-336]`、`[参考: ext-src\ms-d3d9on12\D3D9On12\include\9on12Util.h:2240-2254]` | 取值在 [-1,1] 内时是对应的整数单位；越界值（例如 -1000）乘出来超出 `INT32`，开发板上收到 `DepthBias=-2.14748365e+09`（`INT_MIN`） | 深度偏移相取 -0.25：红三角在 z=0.5，绿三角偏到 z=0.25，读回绿。超大深度偏移相取 -1000（驱动收到 `INT_MIN`），期望同样是绿；读到底色的一档见 [testing.md](testing.md) 的"深度偏移相读回底色的原因"。D3D9 应用的取值与 Wine 的 D3D9 测试一致（±0.2、±0.4）`[参考: ext-src\wine-d3d9-visual\visual.c:21975-22003]` |
| `D3DRS_ZENABLE = D3DZB_USEW` | 能力里不报 `D3DPRASTERCAPS_WBUFFER` `[参考: ext-src\ms-d3d9on12\D3D9On12\include\9on12Caps.h:115]`；`ZENABLE` 存进 1 位宽的位段 `[参考: ext-src\ms-d3d9on12\D3D9On12\include\9on12PipelineStateStructures.h:132]`，`D3DZB_USEW`（2）存成 0，深度测试被关掉、深度模板视图不绑 `[参考: ext-src\ms-d3d9on12\D3D9On12\include\9on12PipelineStateStructures.h:454]` | 深度测试关、深度模板视图不绑（开发板实测：该相 `depth stencil=0`、`depth write 0`） | 设备不报 `D3DPRASTERCAPS_WBUFFER` 时记 `SKIP`，原因 `no-D3DPRASTERCAPS_WBUFFER`。D3D9 只在设备报告这个能力位时才允许 `D3DZB_USEW` |
| `D3DBLEND_SRCCOLOR2` | 能力里固定报 `D3DPBLENDCAPS_SRCCOLOR2` `[参考: ext-src\ms-d3d9on12\D3D9On12\include\9on12Caps.h:151,169]`，转成 `D3D12_BLEND_SRC1_COLOR` `[参考: ext-src\ms-d3d9on12\D3D9On12\include\9on12Util.h:862-863]`；混合描述开 `IndependentBlendEnable`，把 0 号渲染目标的混合设置原样抄给 1～7 号 `[参考: ext-src\ms-d3d9on12\D3D9On12\include\9on12PipelineStateStructures.h:394,427-432]` | 收不到：D3D12 运行时的混合状态核对（`D3D12Core!CCreateBlendStateValidator::Validate`，开发板的 `D3D12Core.dll` 与公开符号）对开混合且用 SRC1 系列因子的 1～7 号渲染目标报 "Dual-source color blending cannot be used when BlendEnable is set for a RenderTarget above 0"，建管线状态回 `E_INVALIDARG`，D3D9On12 留到 `Present` 报出。开发板实测：驱动建出该相的像素着色器后随即被销毁，没有 `pfnCreateBlendState` 与 `pfnCreatePipelineState` | 能力位没报时记 `SKIP`；`-9on12` 下 `Present` 回 `E_INVALIDARG` 时记 `SKIP`，原因 `d3d9on12-dual-source-rejected-by-d3d12-runtime` |

`INT_MIN` 是合法的 `DepthBias`：D3D11 功能规范 15.10 定义 `Bias = (float)DepthBias * r`，D24 下 r=2^-24，-1000 的偏移恰为 -128；17.10 规定输出合并之前深度总是钳制到视口的 `[MinDepth, MaxDepth]`，结果为 `MinDepth` `[参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm 15.10、17.10]`。本驱动把 `DepthBias` 原样交给 Vulkan 的 `depthBiasConstantFactor`（与 vkd3d-proton 相同 `[参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:3770-3773]`），钳制恒开。

驱动一侧的双源混合：D3D12 没有双源混合的能力项，功能等级 11_0 一律要求支持；本驱动建管线状态时按 Vulkan 的 `dualSrcBlend` 特性核对 SRC1 系列因子，PanVK 报该特性。D3D9On12 的这次拒绝发生在运行时，驱动没有收到调用，驱动不改。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 探针放进 `d3d12probe` 的 `-on12` 一组，不新程序 | D3D11On12 的输入是一台 D3D12 设备，判定方式与 `-share -d3d11` 相同；适配器选择、设备建立与结果行沿用同一套 | 另建一个 D3D11On12 探针程序 | 本模块的判定与 `-share -d3d11` 相同 |
| 入口经 `LoadLibraryA("d3d11.dll")` 与 `GetProcAddress` 取 | 探针的导入表保持只有系统 DLL，与起点相同 | 链接 `d3d11.lib` | 同一 `-share -d3d11` 的写法 |
| 不开窗口，不画到屏幕 | 判据是读回的像素与数值，不需要可见画面 | 开窗口显示三角形 | 测试画面的防闪烁规则 |
| 共享纹理的两个方向在同一进程里完成 | 两个方向的设备在同一 LUID 上，省掉子进程与环境门 | 起子进程 | `-share -d3d11` 在同一进程里比对 |
| D3D9On12 一侧不另写代码，只加开发板脚本 | `d3d9probe` 的 `-9on12` 路线已覆盖各项与 `-share` | 为 D3D9On12 另写探针 | `d3d9probe.c` 的 `-9on12` 路线 |
| 脚本在会话 1 运行 D3D9On12 的各项 | 开发板实测：会话 0 里 D3D9 的运行时初始化失败（`TEST runtime FAIL hr=0x8876086a adapters=0`），会话 1 能建出设备 | 在 ssh 的会话 0 里运行 | 开发板实测 |
| 可见画面的各项之间至少间隔 2 秒 | 每项的画面静止，间隔避免相邻两项的画面在 1 秒内连续切换 | 连续运行 | 测试画面的防闪烁规则 |

## 已知限制

- `pfnPresent` 不接受映射层交来的不可显示资源，要呈现的 D3D9On12 子测试在开发板上失败。这一项归 `D12-PRES-FLIP`，本模块的探针不为它改代码。
- D3D9On12 的共享句柄不是 D3DKMT 旧式句柄，原生 D3D11 两个方向都打不开。电脑上实测返回 `0x80070057`，探针记 `SKIP reason=d3d9on12-shared-handle-not-d3dkmt`；这是系统的行为。
- x86 只运行 `9on12` 与 `9on12share`：x86 没有 `d3d12probe` 的 `-on12` 判据。
- D3D9On12 报 `D3DPBLENDCAPS_SRCCOLOR2`，但它建出的混合描述总被 D3D12 运行时拒绝，经 D3D9On12 的 D3D9 应用用不了双源混合；这是系统组件的行为，`9on12states` 的双源混合相在 `-9on12` 下记 `SKIP`。
- D3D9On12 不支持 W 缓冲，`D3DZB_USEW` 等于关深度测试。
- 等级开关只有环境变量的形式。Edge 的 GPU 进程与 `pixtool` 启动的进程是否继承 `RK_D3D12_LEVEL` 未验证，等级的文件形式尚未实现，归[缺省开放与等级回退](../../integration/enablement/README.md)（`D12-INTG-ENBL`）。

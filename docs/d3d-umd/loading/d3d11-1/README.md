---
id: D3D-LOAD-D111
title: D3D11.1 接口
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/OutputMerger.cpp
  - mesa:src/gallium/frontends/d3d10umd/Rasterizer.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Compute.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Uav.cpp
  - mesa:src/gallium/frontends/d3d10umd/Draw.cpp
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.h
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/common/X3Smoke.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp
---
# D3D11.1 接口

本小模块让驱动在 D3D10.0 / 10.1 之外再上报 D3D11.0 与 D3D11.1 两套 DDI 接口，回答 D3D11.1 新增的能力问题，并收下 11.x 接口的建设备请求、填 11.1 函数表。缺省开，可以用关闭开关关掉（见[开关](reference.md#开关)）。关掉后，上报、应答与建设备同 [设备创建与功能等级](../device-creation/README.md)写的行为相同，日志只多一行关闭说明。功能等级不由本模块定：`D3D11DDICAPS_3DPIPELINESUPPORT` 缺省报 `0xF`（10_0～11_1），按预核与两个关闭开关降档（见[功能等级上报](../../../d3d11/feature-level/reporting/README.md)）。运行时按上报的最高接口版本选设备函数表，缺省最高项是 WDDM 2.6，选 2.6 的函数表；与功能等级无关。

## 职责

- 负责：追加 11.x 接口项；回答 11.1 新增的五类能力；收 11.x 接口并填 11.1 函数表与 DXGI 1.2 / 1.3 表；开关判定。
- 不负责：10.x 的六项上报、回退开关与每设备建屏，归[设备创建与功能等级](../device-creation/README.md)；11.0 新增段里曲面细分、类接口的绑定与延迟上下文的真实现（类接口的绑定入口见[接口与动态链接](../../../d3d11/sm5/interfaces/README.md)）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 接口版本表 | `D3D-LOAD-D111-VER` | 开关打开时在 10.x 六项之后追加 D3D11.1 一项（11.0 的两个接口不报）；接口档缺省 26，再追加 WDDM 1.3～2.6 五项（关闭开关命中时回到 7 项）；版本值与能力类型写死，用 `static_assert` 对齐 WDK 头 | `UmdPolicy.h` 的 `SupportedDDIVersions`；`Adapter.cpp` 的 `GetSupportedVersions` |
| 能力应答与格式能力位 | `D3D-LOAD-D111-CAP` | 回答 11.1 新增的五类能力；11.x 设备的 `CheckFormatSupport` 另带四位 | `UmdPolicy.h` 的 11.1 能力应答函数；`Adapter.cpp` 的 `GetCaps`；`Device.cpp` 的 `CheckFormatSupportCaps` |
| 设备函数表与 11.0 签名变化的入口 | `D3D-LOAD-D111-FUNC` | 11.0 与 11.1 接口都填 11.1 表；接 11.0 变签名的 7 项；接不了的输入按口径拒绝并记日志 | `Device.cpp` 的 `FillDeviceFuncs11_1`、`RelocateDeviceFuncs11_1`；`Resource.cpp` 的 `CreateResource11`、`CreateShaderResourceView11`；`OutputMerger.cpp` 的 `CreateDepthStencilView11`、`SetRenderTargets11`；`Shader.cpp` 的 `CreateShaderResourceView11` |
| 11.1 签名变化与状态着色器创建 | `D3D-LOAD-D111-SIG` | 常量缓冲窗口、拷贝与上传的标志、`Flush`；混合与光栅状态、各着色器创建的 11.1 入口；收下的中性取值 | `Shader.cpp` 的 `SetConstantBuffersRange`、`VsSetConstantBuffers11_1`、`CreateGeometryShaderWithStreamOutput11_1`；`Resource.cpp` 的 `ResourceCopyRegion11_1`、`ResourceUpdateSubResourceUP11_1`；`Device.cpp` 的 `Flush11_1`；`OutputMerger.cpp` 的 `CreateBlendState11_1`；`Rasterizer.cpp` 的 `CreateRasterizerState11_1`；`UmdPolicy.h` 的 `CbWindowFor`、`ForcedSampleCountVerdictFor` |
| 11.1 新增入口与直接翻转询问 | `D3D-LOAD-D111-NEW` | 表尾 5 项；丢弃与调试二进制收下不做；按矩形清视图；直接翻转按十二项条件回答 | `Device.cpp` 的 `Discard11_1`、`AssignDebugBinary11_1`；`OutputMerger.cpp` 的 `ClearView11_1`、`TranslateClearColor`；`Resource.cpp` 的 `CheckDirectFlipSupport11_1`、`DirectFlipSnapshot`；`UmdPolicy.h` 的 `CheckDirectFlipSupportFor`、`ResourceMiscFlagsForDirectFlip` |
| 11.0 新增段的拒绝桩 | `D3D-LOAD-D111-STUB` | 11.0 新增的 47 项里 13 个槽填拒绝桩；计算、可读写资源、间接派发、两种间接绘制、六个 `*SetShaderWithIfaces`、`SetResourceMinLOD` 与外壳 / 域的十一个槽用真实现 | `Device.cpp` 的 `StubLog`、`StubPrivateSize` 与 `CommandListExecute` 一组，`FillDeviceFuncs11_1` 填表；`Compute.cpp`、`Uav.cpp`、`Shader.cpp`、`Draw.cpp`、`Resource.cpp` 的真实现 |
| DXGI 基础函数表 | `D3D-LOAD-D111-DXGI` | 按 WDK 的版本宏填 1.0～1.3 四张表；1.2 起填 `Blt1`、让出与收回与多平面叠加四槽，1.3 再加 `Present1` 与呈现持续时间 | `UmdPolicy.h` 的 `DxgiTableFor`、`DxgiTableName`、`DxgiOfferReclaimReplyFor`、`DxgiReclaimDiscardedFor`；`DxgiFns.cpp`；`Device.cpp` 的 `CreateDevice` |
| 开关 | `D3D-LOAD-D111-FLAG` | 判定缺省开、三处关闭与回退到 10.0 的优先次序；系统侧读环境变量与两处关闭文件 | `UmdPolicy.h` 的 `EvaluateD3D11Switch`、`D3D11SwitchIsOn`；`X3Smoke.cpp` 的 `x3_d3d11_switch`、`d3d10umd_d3d11_enabled` |

## 11.x 接口的行为

- 接口版本表、11.1 能力应答与应用看到的选项由谁填，见 [reference.md](reference.md#接口版本与能力应答)与 [reference.md](reference.md#应用看到的%20D3D11%20选项由谁填)。
- 建设备与函数表：11.0 与 11.1 接口都填 11.1 表，共 157 项，其中 155 项有实现，两项 10.x 路径同样不填。填法与各签名变化的接法见 [design.md](design.md#D3D-LOAD-D111-FUNC%20设备函数表与%2011.0%20签名变化的入口)。
- 11.1 格式能力位：只在 11.x 接口建的设备上置 `VERTEX_BUFFER`、`BUFFER`、`SHADER_GATHER`、`OUTPUT_MERGER_LOGIC_OP` 四位，`UAV_WRITES` 不报。见 [design.md](design.md#D3D-LOAD-D111-CAP%20能力应答与格式能力位)。
- 11.0 新增段里计算着色器、派发、UAV 视图与绑定、清除与计数拷贝、六个 `*SetShaderWithIfaces`、两种间接绘制、`SetResourceMinLOD` 与外壳 / 域（建、私有区大小与绑定）接了真实现，其余是拒绝桩。见 [design.md](design.md#D3D-LOAD-D111-STUB%2011.0%20新增段的拒绝桩)。
- 直接翻转询问按十项条件回答，两份资源的描述满足时回 `TRUE`。见 [design.md](design.md#直接翻转询问)与 [reference.md](reference.md#日志行)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 10.0 / 10.1 的六项报什么、回退开关、每设备建屏 | [设备创建与功能等级](../device-creation/README.md) |
| 11.0 新增段里仍是拒绝桩的入口（延迟上下文与命令列表） | 不支持：这些入口是拒绝桩；外壳与域已换真实现，归[外壳与域着色器的接口](../../../d3d11/tessellation/ddi/README.md)；类接口（六个 `*SetShaderWithIfaces`）已换真实现，归[接口与动态链接](../../../d3d11/sm5/interfaces/README.md)；两种间接绘制归[间接绘制](../../../d3d11/pipeline/indirect-draw/README.md)；`SetResourceMinLOD` 已换真实现，归[资源最小细节级别](../../../d3d11/pipeline/min-lod/README.md) |
| 资源级的显存让出与收回（`pan_resource` 的钩子、丢弃后的内容判定） | 不支持：本模块的 DXGI 让出与收回入口收下并返回 `S_OK`、不丢弃，见[显存让出与收回 › 现状](../../resources/offer-reclaim/README.md#现状) |
| 哪些进程能打开适配器 | [拒绝名单](../allowlist/README.md) |
| 应用级让出、直接翻转的内核侧核对 | [直接翻转](../../../display/present/independent-flip/README.md) |

## 代码位置

| 层 | 文件与函数 |
|---|---|
| 纯逻辑 | `UmdPolicy.h`：`SupportedDDIVersions`、11.1 能力应答、`EvaluateD3D11Switch`、`CbWindowFor`、`ForcedSampleCountVerdictFor`、`CheckDirectFlipSupportFor`、`DxgiTableFor`、`DxgiOfferReclaimReplyFor`、`DxgiReclaimDiscardedFor`、`ResourceMiscFlagsForDirectFlip` |
| 适配器入口 | `Adapter.cpp`：`GetSupportedVersions`、`GetCaps`、对 WDK 头的 `static_assert` |
| 建设备与函数表 | `Device.cpp`：`FillDeviceFuncs11_1`、`Flush11_1`、`Discard11_1`、`AssignDebugBinary11_1`、`RelocateDeviceFuncs11_1`、`CheckFormatSupportCaps` |
| 11.0 签名变化的实现 | `Resource.cpp` 的 `CalcPrivateResourceSize11`、`CreateResource11`；`Shader.cpp` 的 `CalcPrivateShaderResourceViewSize11`、`CreateShaderResourceView11`；`OutputMerger.cpp` 的 `CalcPrivateDepthStencilViewSize11`、`CreateDepthStencilView11`、`SetRenderTargets11` |
| 11.1 签名变化的实现 | `Shader.cpp` 的 `SetConstantBuffersRange` 与 VS / PS / GS 三个 `*11_1` 入口；`Resource.cpp` 的 `ResourceCopyRegion11_1`、`ResourceUpdateSubResourceUP11_1`；`OutputMerger.cpp` 的 `CreateBlendStateFrom10_1`、`translateLogicOp`、`CreateBlendState11_1`；`Rasterizer.cpp` 的 `CreateRasterizerState11_1` |
| 11.0 新增段的拒绝桩 | `Device.cpp` 的 `CommandListExecute` 一组与 `FillDeviceFuncs11_1`；三十四项真实现在 `Compute.cpp`、`Uav.cpp`、`Shader.cpp`、`Draw.cpp`、`Resource.cpp` |
| DXGI 1.2 / 1.3 | `DxgiFns.cpp` 的 `_Blt1`、`_OfferResources`、`_ReclaimResources`、`_Present1`、`_CheckPresentDurationSupport`、多平面叠加四槽；`DxgiFns.h` |
| 数据结构 | `State.h` 的 `Adapter::d3d11`、`Device::d3d11` |
| 开关读取 | `X3Smoke.cpp` 的 `x3_d3d11_switch`、`d3d10umd_d3d11_enabled`、`d3d10umd_fl11_enabled` |
| 单元测试 | `UmdPolicy_test.cpp`（测名 `d3d10umd_umd_policy`） |

以上文件都在 `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/` 下：`UmdPolicy.h`、`X3Smoke.cpp`、`UmdPolicy_test.cpp` 在其中的 `common/`，`Compute.cpp`、`Uav.cpp` 在 `d3d11/`，其余在目录本身。

## 依赖与被依赖

- 依赖：D3D 运行时按上报的最高 DDI 定功能等级的规则（[设备创建的平台规则](../device-creation/platform.md#D3D%20运行时)）。
- 被依赖：11.1 函数表与 11.1 格式能力位都以本开关为门。

## 本目录的文件

- [design.md](design.md)：接口版本与能力、函数表与签名变化入口、拒绝桩、DXGI 基础函数表、开关的原理与设计选择。
- [reference.md](reference.md)：接口版本与能力应答的取值、应用选项的来源、开关、日志行。
- [testing.md](testing.md)：电脑上的单测与实测设置、开发板判据与验证记录。

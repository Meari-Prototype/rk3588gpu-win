---
id: D3D-RES-FMT
title: 格式能力
paths:
  - mesa:src/gallium/frontends/d3d10umd/Format.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/FormatCaps.h
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavFormatCaps.h
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/panfrost/lib/pan_format.c
---
# 格式能力

把 DXGI 格式翻成 pipe 格式，并按 D3D 的规则回答每种格式能做什么、每种采样数能不能用。

## 职责

- 负责：`FormatTranslate` 把 DXGI 格式翻成 `pipe_format`，深度格式看绑定位。
- 负责：`CheckFormatSupport` 返回渲染目标、混合、采样、多重采样等能力位。
- 负责：`CheckMultisampleQualityLevels` 返回某个格式在某个采样数下有几档质量。
- 负责：`FormatToName` 把格式翻成 `DXGI_FORMAT_*` 字符串，供日志用；表里没有的格式返回 `???`。
- 负责：压缩格式的纹理特性位判定，含 BC6H、BC7 两族。
- 不负责：BC6H、BC7 两族的六个格式映射与仿真屏的特性位补法，归[新格式](../../../d3d11/feature-level/formats/README.md)（`D11-FL-FMT`）；翻译与问答的入口仍在本模块。
- 不负责：可读写资源的格式位 `UAV_WRITES`（`0x200`）与 `UAV_READS`（`0x20000`），以及按 Mali 图像格式规则的判定，归[可读写资源的格式能力](../../../d3d11/uav/format-caps/README.md)（`D11-UAV-FMT`）；`CheckFormatSupport` 的入口仍在本模块。
- 不负责：建资源时怎样用这些答案，归[资源与上传](../resources-upload/README.md)（`D3D-RES-UPLD`）。
- 不负责：采样数的支持范围、解析与解析后的读回，归[多重采样](../../pipeline/msaa/README.md)（`D3D-PIPE-MSAA`）。
- 不负责：报哪个接口版本与功能等级，归[设备创建与功能等级](../../loading/device-creation/README.md)（`D3D-LOAD-DEV`）。

## 代码位置

| 层 | 文件与函数 |
|---|---|
| 格式翻译 | `src/gallium/frontends/d3d10umd/Format.cpp` 的 `FormatTranslate`、`FormatToName`；BC6H/BC7 的六个格式在 `FormatCaps.h` 的 `BptcPipeFormat` |
| 能力问答 | `src/gallium/frontends/d3d10umd/Device.cpp` 的 `CheckFormatSupport`、`CheckFormatSupportCaps`、`FormatReportedNotSupported`（不支持名单） |
| 可读写资源位 | 同文件调用；判定在 `src/gallium/frontends/d3d10umd/d3d11/UavFormatCaps.h` 的 `TypedUavStoreFormat`、`TypedUavLoadFormat`、`MaliImageFormatRule`、`UavFormatSupportBits`（`D11-UAV-FMT`） |
| 采样档 | 同文件的 `CheckMultisampleQualityLevels`、`CheckMultisampleQualityLevelsAnswer`、`MsaaLevelsRaw`、`FormatFamily`（格式族） |
| 日志限频 | 同文件的 `NoteFormatQuery`、`FormatLogFirst`、`SampleLogSlot` |
| 模拟屏 | 同文件的 `SimPan10Supported`、`CapsFormatSupported`、`IsDepthStencilBindable`、`IsDepthViewOnly`；压缩格式的位判定在 `FormatCaps.h` 的 `PanFormatRowSupported`、`Pan10KnownTexFeatMask` |
| 屏的判定 | `src/gallium/drivers/panfrost/pan_screen.c` 的 `panfrost_is_format_supported` 与采样上限的算法 |
| 格式表 | `src/panfrost/lib/pan_format.c`（按 GPU 代生成） |

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

## 日志行

| 日志行（原文） | 含义 | 限频 |
|---|---|---|
| `CheckFormatSupport: fmt=%u %s fl101=%d -> caps=0x%x` | 一次格式问答的答案 | 详细模式每次；缺省每个（设备档、格式）第一次 |
| `CheckMultisampleQualityLevels: fmt=%u %s samples=%u fl101=%d -> %u` | 一次采样档问答的答案 | 详细模式每次；缺省每个（格式、档）第一次，只打 10.1 设备的 2、4、8、16 四档 |
| `FormatTranslate: unsupported DXGI format %u (%s)` | 这个格式翻不成 pipe 格式。括号里是 `FormatToName` 的名字，名字表里没有的写 `unknown`；开头的数字是 DXGI 格式号 | 每次 |

- 限频用的是按（设备档、格式、采样档）的位图，一个进程最多几百行。
- 设备销毁时最后一条格式问答会写一行 `last format query: …`，用来查设备为什么没建成。

## 排障

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `D3D11CreateDevice` 返回 `0x887a0020` | 10.1 设备的格式问答族内不一致 | `DestroyDevice` 前的 `last format query` 一行，或详细模式的 `CheckFormatSupport` 与 `CheckMultisampleQualityLevels` | 见[设备创建与功能等级](../../loading/device-creation/README.md)（`D3D-LOAD-DEV`）的排障 |
| 建资源返回 `E_OUTOFMEMORY`，日志有 `unsupported format` | 该格式在 panfrost 上没有要的绑定或采样数 | 先看 `CheckFormatSupport` 对这个格式返回什么 | 应用要换格式 |
| 电脑上无法创建 10.1 设备，板上却能 | 电脑的软件屏格式面与 panfrost 不同 | 对比设与不设 `RK_D3D10_FAKE_SCREEN=pan10` 的结果 | 设这个变量按 Mali-G610 的表复现 |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 采样数的支持范围、解析、读回 | [多重采样](../../pipeline/msaa/README.md)（`D3D-PIPE-MSAA`） |
| 报哪个接口版本与功能等级 | [设备创建与功能等级](../../loading/device-creation/README.md)（`D3D-LOAD-DEV`） |
| 建资源时怎样用这些答案 | [资源与上传](../resources-upload/README.md)（`D3D-RES-UPLD`） |
| BC6H、BC7 两族的映射与仿真屏特性位 | [新格式](../../../d3d11/feature-level/formats/README.md)（`D11-FL-FMT`） |
| Mali 的 AFBC 与平铺布局 | [资源与上传的平台规则](../resources-upload/platform.md) |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../loading/README.md)（`D3D-LOAD`）
被依赖：[OpenCL 功能与互操作](../../../compute/opencl-features/README.md)（`CMP-FEAT`）、[管线与绘制](../../pipeline/README.md)（`D3D-PIPE`）、[呈现与 DXGI](../../present/README.md)（`D3D-PRES`）、[可读写资源](../../../d3d11/uav/README.md)（`D11-UAV`）、[资源共享与互操作](../../../d3d12/sharing/README.md)（`D12-SHR`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：格式翻译的规则、能力位与采样档的算法、从哪查询、设计选择。
- [platform.md](platform.md)：D3D 运行时对格式问答的约束，Mali-G610 的 tile buffer 与格式事实。
- [testing.md](testing.md)：板上用的两个探针与验证记录。

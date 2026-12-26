# 格式能力的设计

本文件写格式翻译、能力位、采样档的算法与设计选择。职责、代码位置与日志见 [README.md](README.md)。

## 概述

一条格式链服务三个调用方：能力问答（`CheckFormatSupport`、`CheckMultisampleQualityLevels`）、建资源时的格式闸（`Resource.cpp` 的 `CreateResource`）、视图创建。链上只有一个翻译点 `Format.cpp` 的 `FormatTranslate`，三方都用它的答案。翻译不查后端支持，支持与否由屏的 `is_format_supported` 回答。

## 格式翻译

### 规则

| 规则 | 例子 |
|---|---|
| 同名的直接对应 | `DXGI_FORMAT_R8G8B8A8_UNORM` → `PIPE_FORMAT_R8G8B8A8_UNORM` |
| 深度族映到 Z 格式 | `D32_FLOAT` → `Z32_FLOAT`，`D24_UNORM_S8_UINT` → `Z24_UNORM_S8_UINT`，`D16_UNORM` → `Z16_UNORM` |
| 两种深度 TYPELESS 看绑定位 | `R32_TYPELESS` 与 `R16_TYPELESS`：绑成深度模板时用 Z 格式，否则用颜色格式 |
| SRGB 映到 SRGB | `R8G8B8A8_UNORM_SRGB` → `R8G8B8A8_SRGB`，BC 族同理 |
| 压缩格式映到 DXT、RGTC 与 BPTC | BC1～BC3 → `DXT1`、`DXT3`、`DXT5`，BC4、BC5 → `RGTC1`、`RGTC2`，BC6H、BC7 → `BPTC_*` |
| TYPELESS 映到同宽度的有类型格式 | gallium 没有无类型格式，`R8G8B8A8_TYPELESS` → `R8G8B8A8_UNORM`；BC6H、BC7 的 TYPELESS 同口径 |
| 32 位四通道的 TYPELESS 映到 UINT | `R32G32B32A32_TYPELESS` → `R32G32B32A32_UINT`，`R32G32_TYPELESS` → `R32G32_UINT` |
| `XR_BIAS` 映到普通 10:10:10:2 | 后端没有 XR bias 的编码与显示路径 |
| 翻不出的返回 `PIPE_FORMAT_NONE` 并记一行 | `NV11`、`P016`、`Y210` 等 YUV 一族，以及四种视频格式 `NV12`、`P010`、`YUY2`、`AYUV`（见下面"视频格式"一节）；日志写 DXGI 格式号与名字，名字表里没有时写 `unknown` |

- `R32G32B32A32`、`R32G32B32`、`R32G32` 的 TYPELESS 映到 UINT，各有类型视图按位宽解释；`R32_TYPELESS` 不绑深度时映到 `R32_FLOAT`，绑深度时映到 `Z32_FLOAT`。
- 名字表 `FormatToName` 只服务日志，表里没有的格式返回 `???`。
- BC6H、BC7 的六个格式由[新格式](../../../d3d11/feature-level/formats/README.md)（`D11-FL-FMT`）负责，映射在 `FormatCaps.h` 的 `BptcPipeFormat`：`BC6H_TYPELESS`、`BC6H_UF16` → `BPTC_RGB_UFLOAT`，`BC6H_SF16` → `BPTC_RGB_FLOAT`，`BC7_TYPELESS`、`BC7_UNORM` → `BPTC_RGBA_UNORM`，`BC7_UNORM_SRGB` → `BPTC_SRGBA`。

### 与能力问答的关系

当 `CheckFormatSupport` 查询翻不出 pipe 格式的格式时，返回全 0 是不支持的正常答案，不是错误。日志里的格式号用来确认是哪一个。

## 能力位

### 流程

`CheckFormatSupport` 先按不支持名单判"完全不支持"，其余每一位都从屏的 `is_format_supported` 拿真实答案，不按 D3D 的规格表原样写。渲染目标、混合、过滤采样与 gather4 四位由 `FormatCaps.h` 的 `RenderSampleBits` 按"能不能当渲染目标""能不能当采样视图""是不是纯整数格式"三项给出，单测 `d3d10umd_format_caps` 逐组合核对。

| 位 | 值 | 什么条件下报 |
|---|---|---|
| `SHADER_SAMPLE` | 1 | 能当采样视图，且不是纯整数格式（`util_format_is_pure_integer`）。这一位的含义是"能用任意过滤采样" `[SDK: um/d3d10umddi.h:425]`，整数格式只能 `ld` 与点取 |
| `RENDERTARGET` | 2 | 能当渲染目标 |
| `BLENDABLE` | 4 | 能当渲染目标，且不是纯整数格式：D3D 的整数渲染目标不做混合 `[SDK: um/d3d10umddi.h:427]`。panfrost 可渲染的非整数格式混合要么经固定功能、要么经 blend shader 回退 |
| `MULTISAMPLE_RENDERTARGET` | 8 | 4 采样下能当渲染目标，或能绑成深度模板的格式在 4 采样下能当深度模板 |
| `MULTISAMPLE_LOAD` | 16 | 4 采样下能当采样视图（`ld2dms` 的源）。`ld2dms` 不过滤，整数格式同样报 |
| `VERTEX_BUFFER`、`BUFFER`、`SHADER_GATHER`、`OUTPUT_MERGER_LOGIC_OP` | `0x100`、`0x400`、`0x4000`、`0x2000` | 只在 11.x 接口建的设备上报，逐格式按屏能力查询；`UAV_WRITES`（`0x200`）不报——可读写资源是 FL 11_0 特性。四位的判法与电脑上的复现见 [D3D11.1 接口 › 11.1 格式能力位](../../loading/d3d11-1/README.md#11.x%20接口的行为) |
| `NOT_SUPPORTED` | `0x80000000` | 只在名单内，且只设这一位 `[SDK: um/d3d10umddi.h:425-455]` |

- `B5G6R5`、`B5G5R5A1`、`B4G4R4A4` 三种 16 位格式按功能等级去掉要求表标 No 的位（9_x 只报采样与 565 的渲染目标一类，10_x 不报 gather4 与 UAV），见[功能等级的格式](../../../d3d11/feature-level/formats/README.md#B4G4R4A4)。
- 两个多重采样位只对 10.1 设备报。10.0 设备的 4x、8x 多重采样都是可选能力，不报。
- 4 采样能不能做，直接取 `CheckMultisampleQualityLevels` 的答案，两个入口口径一致。
- 只能当采样视图的深度视图格式（`R24_UNORM_X8_TYPELESS`、`X24_TYPELESS_G8_UINT` 一类）不报多重采样渲染目标，采样档也返回 0。当这类格式报上这一位时，运行时在建设备后的核对里当场判驱动内部错误。
- 名单外翻不出 pipe 格式的格式返回全 0，不用 `NOT_SUPPORTED` 作为最后的处理：这一位对名单外的格式非法。

不支持名单是 DDI 允许报 `NOT_SUPPORTED` 的那一批：`A8P8`、`AI44`、`IA44`、`NV11`、`P016`、`P8`、`R10G10B10_XR_BIAS_A2_UNORM`、`Y210`、`Y216`、`Y410`、`Y416`。四种视频格式（`NV12`、`P010`、`YUY2`、`AYUV`）不在这一批里，由下面的"视频格式"一节按视频接口能力回答。

## 视频格式

四种视频格式（`NV12`、`P010`、`YUY2`、`AYUV`）不是普通的 RGBA 纹理，能力与翻译都按视频接口的口径给出，布局与判定只有一处公式（布局公式在 `VideoFormatLayout.h`，判定在 `VideoFormat.h`），资源、视图、映射、拷贝、解码、视频处理器与共享都从它取。

### 能力位

`CheckFormatSupport` 与 `CheckFormatSupportCaps` 对这四种格式不再向屏查 `is_format_supported`（屏只会按亮度别名格式给出与视频语义不符的 RGB 位），而是直接返回 `VideoFormat.h` 里每种格式的支持位，取自 `d3d10umddi.h` 的三条视频格式支持位：

| 位 | 值 | 哪种视频格式报 |
|---|---|---|
| `DECODER_OUTPUT` | `0x20` | `NV12`、`P010`：本设备至少报一个解码 profile 时报；`YUY2`：另要求本设备报出收 `YUY2` 的解码 profile（JPEG 4:2:2） |
| `VIDEO_PROCESSOR_OUTPUT` | `0x40` | `NV12`、`YUY2` |
| `VIDEO_PROCESSOR_INPUT` | `0x80` | 四种全报：视频处理器的输入格式清单含 `NV12`、`P010`、`YUY2`、`AYUV` |

- 于是 `NV12` 返回 `0xE0`（不报解码 profile 时 `0xC0`），`YUY2` 返回 `0xE0`（没有收 `YUY2` 的解码 profile 时 `0xC0`），`P010` 返回 `0xA0`（不报解码 profile 时 `0x80`），`AYUV` 返回 `0x80`。判定在 `VideoFormat.h` 的 `vfmtCheckFormatSupportForDeviceWithYuy2`。
- 11.x 设备、多平面叠加开关开时，这一支在返回前对 `NV12`、`YUY2` 另或上多平面叠加位 `D3D11_1DDI_FORMAT_SUPPORT_MULTIPLANE_OVERLAY`（`0x8000`）[SDK: um/d3d10umddi.h:441]，`NV12` 成为 `0x80E0`；`P010`、`AYUV` 不带。D3D11 运行时按这一位决定是否把 `BIND_DECODER` 纹理建成共享的，规则见[用户态叠加呈现 › 格式能力位](../../present/mpo-present/design.md#格式能力位)。
- 这一支在"完全不支持"名单判定之后、屏能力问答之前早退返回；`NV12`、`YUY2` 以前落到屏能力问答给出与视频不符的答案或全 0，`AYUV`、`P010` 以前在名单里报 `NOT_SUPPORTED`，现在都改由这一支按视频接口给出。
- 视频格式不报可显示位：`NV12`、`YUY2` 的可显示归 YUV 叠加层。

### 翻译

`FormatTranslate` 对四种视频格式返回 `PIPE_FORMAT_NONE`：它们是平面与打包格式，没有单一的 pipe 格式。建、打开、映射、拷贝与格式能力都先判视频格式或视频资源，走 `VideoResource.cpp` 与 `VideoFormat.h`，平面的 pipe 格式（`NV12` 亮度 `R8_UNORM`、`P010` 亮度 `R16_UNORM`、`YUY2` 与 `AYUV` 打包单平面 `R8G8B8A8_UNORM`）取自 `VideoFormat.h`。

- 建资源的公共实现 `CreateResourceWithLayout` 开头就把视频格式交给 `VideoResource.cpp`，10.x 与 11.x 入口都经过这一处；其余不经视频分流的入口（平铺资源、打开时的通用路径）按未映射格式拒，不会把 `NV12` 当成宽 × 高的 `R8_UNORM` 纹理建。
- `CheckMultisampleQualityLevels` 对视频格式回 0 档（视频纹理恒单采样，采样数 1 由契约固定回 1）。
- 映射按 `NV12` 的 DDI 约定给：`pData` 指层起点、`RowPitch` 取行距、色度在 `pData + RowPitch × 高`、`DepthPitch` 取层大小；子资源号即层号，平面不单独编号。拷贝框与上传框按平面拆：4:2:0 的 x、y、宽、高与 4:2:2 的 x、宽须为偶数，色度框减半，越界拒绝，判定同样在 `VideoFormat.h`。

## 采样档

`CheckMultisampleQualityLevels` 的答案按这几条定：

| 条件 | 返回什么 |
|---|---|
| `SampleCount == 1` | 1。与多重采样能力无关 |
| 0 或大于 32 | 0 |
| 不是 2 的幂 | 0 |
| 10.0 设备 | 0 |
| 名单内或只能当采样视图的深度视图格式 | 0 |
| 在同族里 | 全族能当渲染目标或深度模板的成员在这一档都行才返回 1，否则 0 |
| 不在任何族里 | 只看自己 |

- 返回 1 表示质量档 0 与 `D3D10_1_DDIARG_STANDARD_MULTISAMPLE_PATTERN` 都能用 `[SDK: um/d3d10umddi.h:1772-1780]`。
- 族的划分写在 `FormatFamily`，共 18 个连续区间的族加两个 BGRA 族。族内取交集的规则与板上证据见 [platform.md](platform.md)。

## 从哪查询

| 屏 | 什么时候 |
|---|---|
| 当前屏（panfrost 或 softpipe） | 缺省。查询 `is_format_supported`，按 2D 目标与给定采样数查询 |
| 模拟的 Mali-G610 表 | 设了 `RK_D3D10_FAKE_SCREEN=pan10`。电脑上复现板上的格式问答用 |

panfrost 的判定规则在 `pan_screen.c` 的 `panfrost_is_format_supported`：

| 规则 | 后果 |
|---|---|
| 采样数必须是 2 的幂，且不超过该格式的采样上限 | 超了返回不支持。上限由色 tile buffer 大小、色缓冲数与每像素字节数算 |
| v10 上不收 2 采样 | 2x 返回不支持 |
| 压缩格式要看 GPU 的纹理特性位 | 特性位没有的压缩格式返回不支持 |
| 格式的硬件索引非 0，且格式表给了这个绑定 | 否则返回不支持 |

- 采样上限的算法与 Mali-G610 的 tile buffer 大小见[多重采样](../../pipeline/msaa/README.md)与 [platform.md](platform.md)。
- 模拟表的规则与 panfrost 同源，但压缩格式只认板上确认过的纹理特性位：BC6H UF16、BC6H SF16、BC7 UNORM 是第 14、15、16 位，这三个格式位按支持答；其余压缩格式的特性位电脑上不知道，按不支持答。

## 依赖的原因

本模块无依赖。格式翻译查一张对照表；能力位与采样档在翻译之后向屏查询 `is_format_supported`，这个接口在软件屏与 panfrost 屏上都已实现，不算待完成的前置。当屏是软件屏、或设了 `RK_D3D10_FAKE_SCREEN=pan10` 的模拟表时，答案在电脑上就能核对。因此本模块可以单独实现，先在电脑上核对答案，再到开发板上核对。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 32 位四通道的 TYPELESS 映到 UINT 而不是 UNORM | 当这类格式映成 UNORM 时，v10 起 32 位 UNORM 只给顶点缓冲，当不了渲染目标与采样视图，无法创建资源，能力问答返回 0；同族的 FLOAT、UINT、SINT 都能当渲染目标与多重采样目标。D3D 运行时要求同族格式的采样档一致，于是 10.1 设备建到 `R32G32B32A32_FLOAT` 时判驱动内部错误。改成 UINT 后位宽不变，各有类型视图仍然按位宽解释。 | 映成 `*_UNORM`；把整族报成不支持 | 开发板实测，硬件事实见 [platform.md](platform.md) |
| 能力位逐格式向屏查询，不按 D3D 的规格表原样写 | 当按规格表原样写时，报出的位与 panfrost 实际支持的组合不一致，运行时建设备后的核对会当场判驱动内部错误。 | 按 11_0/10_1 的表硬编码 | `Device.cpp` 的 `CheckFormatSupportCaps` |
| 采样档在族内取交集，宁可全族少报一档 | 当族内某个成员这一档不行而别的行报行时，两个答案不一致，运行时判驱动内部错误；少报只是少一种用法。 | 各格式各答，不核对族 | 开发板实测 |
| 名单外翻不出的格式返回全 0，不用 `NOT_SUPPORTED` | 当格式不在名单内时，这一位对它是非法值，用了等于答错。 | 一律返回 `NOT_SUPPORTED` | `[SDK: um/d3d10umddi.h:455]`；learn 的名单比 WDK 头宽，见 [platform.md](platform.md) |
| 只能当采样视图的深度视图格式不报多重采样渲染目标 | 这类格式没有渲染目标路径，报上后运行时当场判驱动内部错误。 | 按同族其余成员的答案报 | `Device.cpp` 的 `IsDepthViewOnly` |
| 电脑上用 `RK_D3D10_FAKE_SCREEN=pan10` 模拟 Mali-G610 的格式表 | 当电脑用软件屏时，格式面与 panfrost 不同，无法创建 10.1 设备而板上能过，无法在电脑上复现。 | 只在板上复现格式问答 | `Device.cpp` 的 `SimPan10Supported` |
| 模拟表把压缩格式一律按不支持 | 电脑上不知道 GPU 的纹理特性位，按支持答会给出与板上不同的答案。 | 原样写一份特性位表 | `Device.cpp` 的 `SimPan10Supported` |
| 模拟表只补 BC6H、BC7 两族的特性位，其余压缩格式仍按不支持 | 这两族的三个特性位在板上确认过为 1，补上后 11_0 必需的格式在电脑上答得与板上一样；其余压缩格式的位没有板上证据，补了就是猜。 | 整份特性位掩码按板上寄存器写死 | 开发板实测，`FormatCaps.h` 的 `Pan10KnownTexFeatMask` |
| 格式问答的日志按（设备档、格式、采样档）位图限频 | dwm 与应用在设备创建期反复查询同一批格式，全写会淹掉别的行。位图一个进程最多几百行。 | 每次问答都写一行 | `Device.cpp` 的 `FormatLogFirst` |
| 四种视频格式的格式能力与平面格式取自一处公式，不向屏查询，`FormatTranslate` 对它们回 `PIPE_FORMAT_NONE` | 视频格式是平面与打包格式，屏的 `is_format_supported` 只会按亮度别名格式给出普通 RGB 位，与解码输出 / 视频处理器输入输出的语义不符；能力与判定统一放 `VideoFormat.h`，资源、视图、映射、拷贝、解码、视频处理器、共享都从它取，避免多处口径不一致。 | 用亮度别名格式向屏查询再取交集；每种格式在多处各写一遍位 | `VideoFormat.h` 的 `vfmtCheckFormatSupport`、`Device.cpp` 的 `CheckFormatSupportCaps` 视频早退 |

# 视频处理能力与格式

上级：[DXVA2 视频处理与 DXVA-HD](README.md)。

本文件写 D3D9 用户态驱动对九个视频处理能力类型（`D3DDDICAPS_GETVIDEOPROCESSORDEVICEGUIDCOUNT` ～ `D3DDDICAPS_FILTERPROPERTYRANGE`）、三个扩展设备类型（`D3DDDICAPS_GETEXTENSIONGUIDCOUNT` ～ `D3DDDICAPS_GETEXTENSIONCAPS`）与六个 DXVA-HD 类型（`D3DDDICAPS_DXVAHD_GETVPDEVCAPS` ～ `D3DDDICAPS_DXVAHD_GETVPFILTERRANGE`）的回答：每个类型的入参与出参、报出的设备 GUID、能力位、输出格式与子流格式、ProcAmp 与滤镜范围、DXVA-HD 的设备能力与处理器，这些取值的来源，以及拒绝时的原因。取值与 D3D11 一侧的视频处理器同一组：能力位取 `VideoProcessorState.h` 的格式表与能力取值，操作、ProcAmp 与缩放的范围由驱动自定并写在这里。

- 判定与布局：纯逻辑头 `D3D9VideoCaps.h` 第 6 节（视频处理与扩展设备，单测 `D3D9VideoCaps_test.cpp` 第 14～20 组）与第 7 节（DXVA-HD，第 21 组）。
- 接线：`D3D9Adapter.cpp` 的 `D3D9VideoProcessCapsQuery`（视频处理与扩展设备两组）与 `D3D9VideoHdCapsQuery`（DXVA-HD 一组）；`D3D9GetCaps` 的默认分支按 `D3D9VideoCaps.h` 的分流表分组交给它们。

## 1. 报告的条件

视频处理能力是驱动级的常量，不依赖视频节点与解码状态。绘制走设备的 3D pipe，做颜色空间换算与缩放，不占视频节点；视频不可用（`VideoEnable` = 0）时同样报告。这与解码组不同：解码的八个类型按 `0xE08 VIDEO_STATE` 与两个专利开关逐项判定，见[解码能力与格式](../decode/reference.md)第 1 节。

报告不按设备的 GPU 再算一份：同一个驱动在支持的平台上报告的能力相同。

## 2. 九个视频处理类型

类型值 `[SDK: um/d3dumddi.h:2110-2121]`；每个元素的大小由 `D3D9Adapter.cpp` 对 SDK 结构的 `static_assert` 锁住。

| 类型 | 值 | 入参（`pInfo`） | 出参（`pData`） | 项数 |
|---|---|---|---|---|
| `GETVIDEOPROCESSORDEVICEGUIDCOUNT` | 22 | `DXVADDI_VIDEODESC`（可空） | 一个 `UINT` | — |
| `GETVIDEOPROCESSORDEVICEGUIDS` | 23 | `DXVADDI_VIDEODESC`（可空） | `GUID` 数组 | 1 或 2（第 3 节） |
| `GETVIDEOPROCESSORRTFORMATCOUNT` | 24 | `DXVADDI_VIDEOPROCESSORINPUT` | 一个 `UINT` | — |
| `GETVIDEOPROCESSORRTFORMATS` | 25 | `DXVADDI_VIDEOPROCESSORINPUT` | `D3DDDIFORMAT` 数组（`UINT` 每个） | 6 |
| `GETVIDEOPROCESSORRTSUBSTREAMFORMATCOUNT` | 26 | `DXVADDI_VIDEOPROCESSORINPUT` | 一个 `UINT` | — |
| `GETVIDEOPROCESSORRTSUBSTREAMFORMATS` | 27 | `DXVADDI_VIDEOPROCESSORINPUT` | `D3DDDIFORMAT` 数组（`UINT` 每个） | 9 |
| `GETVIDEOPROCESSORCAPS` | 28 | `DXVADDI_VIDEOPROCESSORINPUT` | `DXVADDI_VIDEOPROCESSORCAPS`（36 字节） | 1 |
| `GETPROCAMPRANGE` | 29 | `DXVADDI_QUERYPROCAMPINPUT` | `DXVADDI_VALUERANGE`（16 字节） | 1 |
| `FILTERPROPERTYRANGE` | 30 | `DXVADDI_QUERYFILTERPROPERTYRANGEINPUT` | `DXVADDI_VALUERANGE`（16 字节） | 不写（拒绝） |

设备 GUID 的两类只带视频描述，运行时按主流格式查询有没有设备；其余七类带设备 GUID、视频描述与目标格式（两类另带 ProcAmp 位或滤镜序号）`[网页: providing-capabilities-for-video-processing.md 的各类型一段]`。`DXVADDI_VIDEODESC`、`DXVADDI_VIDEOPROCESSORINPUT`、`DXVADDI_QUERYPROCAMPINPUT` 与 `DXVADDI_QUERYFILTERPROPERTYRANGEINPUT` 的字段次序见 `[SDK: um/d3dumddi.h:1074-1086]`、`:2449-2455`、`:2458-2464`、`:2489-2495`。

出参写不出一项（`pData` 为空，或 `DataSize` 小于该类型需要值）时回 `E_INVALIDARG`；计数一类需要 4 字节，列表一类是项数乘元素字节数，能力与两种范围是结构的大小。

## 3. 设备 GUID

报告三个视频处理设备，前两个 GUID 取 SDK 的标准值 `[SDK: um/d3dumddi.h:2380-2381]`，第三个由驱动自定（DXVA2 允许设备用驱动自定的 GUID [网页: dxva-video-processing.md 的"other devices, which are identified by driver-specific GUIDs"]）：

| 序号 | 设备 | GUID | 何时报 |
|---|---|---|---|
| 0 | 逐行（`DXVADDI_VideoProcProgressiveDevice`） | `5a54a0c9-c7ec-4bd9-8ede-f3c75dc4393b` | 总是 |
| 1 | bob（`DXVADDI_VideoProcBobDevice`） | `335aa36e-7884-43a4-9c91-7f87faf3e37e` | 总是 |
| 2 | 自适应去隔行（本驱动自定） | `6b32540e-9374-4d2d-8282-b2131946187e` | IEP2 可用时 |

运行时把程序选中的设备 GUID 原样传回后续七类，驱动按 16 字节比对；IEP2 不可用时第三个 GUID 不在列表里，按它建的设备仍收下（绘制按 IEP2 不可用退回 bob）。

列表按质量从高到低给出，项数按视频描述的样本格式（`SampleFormat.Value` 的低 8 位）与 IEP2 的可用性定（`D3D9VideoCaps.h` 的 `VpDeviceListFor`）：逐行设备只用于全是逐行帧的内容 [参考: ext-src/ms-learn-dxva-api/nf-dxva2api-idirectxvideoprocessorservice-getvideoprocessordeviceguids.md 的 Remarks；ext-src/ms-learn-dxva-concepts/dxva-video-processing.md:64]。

| 样本格式 | IEP2 不可用 | IEP2 可用 |
|---|---|---|
| 0、1、2（未定、逐行帧） | 逐行、bob | 逐行、bob |
| 3～6（交错的帧与单场） | bob | 自适应、bob |

逐行的描述不列自适应设备：逐行内容不需要去隔行，列出只会让运行时多选一个不起作用的设备。视频描述为空时按逐行回两项。扩展格式的其余字段（色度子采样、标称范围、矩阵、光照、原色、传输特性）不影响回答。

## 4. 能力

出参 `DXVADDI_VIDEOPROCESSORCAPS` 的九个字段 `[SDK: um/d3dumddi.h:2389-2400]`：

| 字段 | 值 | 依据 |
|---|---|---|
| `InputPool` | `D3DDDIPOOL_VIDEOMEMORY`（2） | 视频格式资源一律按这个 Pool 建（`D3D9VideoResource.cpp` 建资源时写它） |
| `NumForwardRefSamples` | 逐行与 bob 设备 0；自适应设备（IEP2 可用时）1 | 绘制不用过去帧；自适应设备的三帧要用前一帧 |
| `NumBackwardRefSamples` | 逐行与 bob 设备 0；自适应设备 1 | 同上，用后一帧 |
| `OutputFormat` | 入参的 `RenderTargetFormat` 原值 | 运行时按目标格式查询这一档 |
| `DeinterlaceTechnology` | 逐行设备 0；bob 设备 `DXVADDI_DEINTERLACETECH_BOBVERTICALSTRETCH`（0x0002）；自适应设备 `PIXELADAPTIVE \| MOTIONVECTORSTEERED`（0x00C0） | 绘制层的 bob 按场取上下两行插值，是垂直拉伸；IEP2 逐像素做运动检测（MD 缓冲），I5O2 按运动矢量表做运动补偿 |
| `ProcAmpControlCaps` | 0x000F（亮度、对比度、色调、饱和度） | 第 6 节 |
| `VideoProcessorOperations` | 0x01FF（九个操作位） | 下表 |
| `NoiseFilterTechnology` | 0（`DXVADDI_NOISEFILTERTECH_UNSUPPORTED`） | 不报告降噪 |
| `DetailFilterTechnology` | 0（`DXVADDI_DETAILFILTERTECH_UNSUPPORTED`） | 不报告细节增强 |

操作位 `[SDK: um/d3dumddi.h:2419-2435]`：

| 位 | 值 | 本驱动 |
|---|---|---|
| `DXVADDI_VIDEOPROCESS_YUV2RGB` | 0x0001 | 报 |
| `DXVADDI_VIDEOPROCESS_STRETCHX` | 0x0002 | 报 |
| `DXVADDI_VIDEOPROCESS_STRETCHY` | 0x0004 | 报 |
| `DXVADDI_VIDEOPROCESS_ALPHABLEND` | 0x0008 | 报 |
| `DXVADDI_VIDEOPROCESS_SUBRECTS` | 0x0010 | 报 |
| `DXVADDI_VIDEOPROCESS_SUBSTREAMS` | 0x0020 | 报 |
| `DXVADDI_VIDEOPROCESS_SUBSTREAMSEXTENDED` | 0x0040 | 报 |
| `DXVADDI_VIDEOPROCESS_YUV2RGBEXTENDED` | 0x0080 | 报 |
| `DXVADDI_VIDEOPROCESS_ALPHABLENDEXTENDED` | 0x0100 | 报 |
| `CONSTRICTION` ～ `MAINTAINSORIGINALFIELDDATA` | 0x0200～0x8000 | 不报 |

九个操作位都对应绘制层已有的做法：YUV 到 RGB 的颜色矩阵、两向缩放、按流 alpha 混合、子矩形、子流与扩展的子流格式。不报的位没有实现：收缩、降噪、细节增强、平面 alpha、线性缩放、gamma 补偿、保持原始场数据。

渲染目标是 `NV12` 时同样报九位与九种子流格式：绘制层把各层先合成到 RGB 中间表面再写两个平面，多路与按流 alpha 混合在 NV12 目标上仍然生效（与 D3D11 视频处理器同一处置）。

逐行与 bob 设备的参考帧数为 0，与 D3D11 视频处理器的 bob 项（过去帧 0、将来帧 0）一致；自适应设备报过去 1、将来 1，与 D3D11 第 0 项的速率转换能力同值。IEP2 不可用时第三个设备不在列表里，按它的 GUID 查能力仍按 0 回答（不报做不到的参考帧数）。子流个数不在这两个结构里。建立核对与处理核对是两个值：建视频处理设备时收下 0～15 的 `MaxSubStreams`（DXVA2 一次处理最多主流一个加子流 15 个 [网页: dxva-video-processing.md]），大于 15 写 `CreateVideoProcessDevice REJECT … field=MaxSubStreams value=<n> reason=substreams limit=15` 回 `E_INVALIDARG`；每次处理时按能力上限核对，本次子流数（样本数减一）超过 7 拒绝这一次处理，写 `VideoProcessBlt REJECT … field=NumSrcSurfaces value=<n> substreams=<n> cap=7 reason=substreams` 回 `E_INVALIDARG`。能力上限 7 是驱动实际能合成的子流数（主流加子流共 8 路，与 D3D11 视频处理器的 8 路输入相同，DXVA-HD 能力的 `MaxInputStreams` 报同一上限）；应用声明的上限只是"最多可能送来多少个子流"，DXVA2 每次处理的子流数可以不同 [网页: dxva-video-processing.md]，不参与处理核对。

## 5. 输出格式与子流格式

`GETVIDEOPROCESSORRTFORMATS` 与 `GETVIDEOPROCESSORRTSUBSTREAMFORMATS` 出参是 `D3DDDIFORMAT` 值 `[网页: providing-capabilities-for-video-processing.md 的两个格式类型一段]`。两组由 `D3D9VideoCaps.h` 的配对表 `VP_FORMAT_PAIRS`（D3D9 格式值与 DXGI 格式值一一对应）与 D3D11 视频处理器的格式表（`VideoProcessorState.h` 的 `FormatTableAt`）生成，不另抄取值：输出一组取格式表里带输出位的项（`VpRtFormatAt`，按配对表的次序），子流一组取带输入位的项（`VpSubStreamFormatAt`，按格式表的次序）。现在的取值：

| 用途 | 格式 | `D3DDDIFORMAT` |
|---|---|---|
| 输出 | `A8R8G8B8` | 21 |
| 输出 | `X8R8G8B8` | 22 |
| 输出 | `A8B8G8R8` | 32 |
| 输出 | `A2B10G10R10` | 31 |
| 输出 | `A16B16G16R16F` | 113 |
| 输出 | `NV12` | `MAKEFOURCC('N','V','1','2')` |
| 子流 | `A16B16G16R16F` | 113 |
| 子流 | `A2B10G10R10` | 31 |
| 子流 | `A8B8G8R8` | 32 |
| 子流 | `A8R8G8B8` | 21 |
| 子流 | `X8R8G8B8` | 22 |
| 子流 | `AYUV` | `MAKEFOURCC('A','Y','U','V')` |
| 子流 | `NV12` | `MAKEFOURCC('N','V','1','2')` |
| 子流 | `P010` | `MAKEFOURCC('P','0','1','0')` |
| 子流 | `YUY2` | `MAKEFOURCC('Y','U','Y','2')` |

输出一组是 D3D11 视频处理器的六种输出格式（B8G8R8A8、B8G8R8X8、R8G8B8A8、R10G10B10A2、R16G16B16A16_FLOAT、NV12），换成 D3D9 的格式值，次序与 D3D11 一侧不同。子流一组是同一张输入表的九种格式（R16G16B16A16_FLOAT、R10G10B10A2、R8G8B8A8、B8G8R8A8、B8G8R8X8、AYUV、NV12、P010、YUY2），同一次序：子流是叠加的一层，绘制路径与主流相同，可用的输入格式就是这九种。

主流只收四种视频格式（NV12、P010、YUY2、AYUV），由 `DXVADDI_VIDEODESC::Format` 给出；RGB 输入只作子流。目标格式只收输出一组里的六种。设备 GUID 的两类在主流格式不是四种之一时回 0 项（计数 0、列表不写，返回值仍是 `S_OK`）；其余七类写原因回 `E_INVALIDARG`。

## 6. ProcAmp 范围

出参 `DXVADDI_VALUERANGE` 是四个 16.16 定点数（低 16 位小数、高 16 位有符号整数）`[SDK: um/d3dumddi.h:2466-2472]`。四项范围与 D3D11 视频处理器的四个滤镜范围同一组取值（`VideoProcessorState.h` 的 `GetFilterRange` 与滤镜乘数），换成 DXVA2 的定点表示：

| 项 | 位 | 最小 | 最大 | 缺省 | 步长 | 对应系数 |
|---|---|---|---|---|---|---|
| 亮度 | 0x0001 | -1.0 | 1.0 | 0 | 0.01 | -100～100，乘数 0.01 |
| 对比度 | 0x0002 | 0 | 2.0 | 1.0 | 0.01 | 0～200，乘数 0.01 |
| 色调 | 0x0004 | -180 | 180 | 0 | 1 | -180～180，乘数 1 度 |
| 饱和度 | 0x0008 | 0 | 2.0 | 1.0 | 0.01 | 0～200，乘数 0.01 |

0.01 的 16.16 表示取最近的整数 655。`ProcAmpCap` 是单个位：`DXVADDI_PROCAMP_NONE`（0）、多位与四项以外的位都写原因回 `E_INVALIDARG`。

## 7. 滤镜范围

`FILTERPROPERTYRANGE` 的 `FilterSetting` 取 12 个序号 `[SDK: um/d3dumddi.h:2476-2487]`：1～6 属降噪（亮度与色度的 level、threshold、radius），7～12 属细节增强。本驱动两项都不报告（能力里的 `NoiseFilterTechnology` 与 `DetailFilterTechnology` 都是 0，操作位里的 `NOISEFILTER` 与 `DETAILFILTER` 也不报），因此每一个序号都写原因回 `E_INVALIDARG`，不写出参：

| 原因 | 条件 |
|---|---|
| `filter-index` | `FilterSetting` 不在 1～12（含未定的 0 与 13 以上） |
| `filter-unsupported` | `FilterSetting` 在 1～12：降噪与细节增强不报告 |

## 8. 扩展设备

三个扩展设备类型按不支持处理：

| 类型 | 值 | 回答 |
|---|---|---|
| `GETEXTENSIONGUIDCOUNT` | 31 | 回一个 0（没有扩展 GUID），`S_OK` |
| `GETEXTENSIONGUIDS` | 32 | 写原因回 `E_INVALIDARG` |
| `GETEXTENSIONCAPS` | 33 | 写原因回 `E_INVALIDARG`，日志带扩展 GUID 与 `CapType` |

原因短词是 `no-extensions`：扩展 GUID 数为 0，DXVA2 的扩展设备没有实现。运行时只会先查询计数；查询到后两项说明计数与它不一致，因此按原因拒绝而非回空列表。解码的扩展执行同样不支持，见[解码能力与格式](../decode/reference.md)。

## 9. 入参的核对与原因

七个带设备 GUID 的类型按下面的次序取第一个不成立的项（`D3D9VideoCaps.h` 的 `VpInputVerdict`）：

| 原因 | 不成立的条件 | 日志里的值 |
|---|---|---|
| `no-info` | `pInfo` 为空 | 类型与 `DataSize` |
| `no-guid` | `pVideoProcGuid` 为空 | 同上 |
| `unknown-guid` | GUID 不是两个设备 GUID 之一 | GUID 的前三段与尾段前两字节 |
| `format` | `VideoDesc.Format` 不是四种视频格式之一 | GUID、格式值 |
| `rt-format` | `RenderTargetFormat` 不是六个输出格式之一（只核能力、ProcAmp、滤镜三类） | GUID、目标格式值 |
| `procamp` | `ProcAmpCap` 不是四项之一（只核 ProcAmp） | GUID、位的原值 |
| `filter-index` | `FilterSetting` 不在 1～12（只核滤镜） | GUID、序号 |
| `filter-unsupported` | `FilterSetting` 在 1～12 | GUID、序号与其名字 |

设备 GUID 的两类不用这张表：`pInfo` 为空时按两种格式都收回答；带格式时格式不是四种之一回 0 项（见第 5 节）。所有拒绝都回 `E_INVALIDARG`。

计数与列表两类还要核 `DataSize`：小于该类型的需要值（计数 4 字节；列表是项数乘元素字节数）时写原因（带需要值与项数）回 `E_INVALIDARG`。

## 10. 日志行

日志按（类型，原因）只写第一次：成功占 0 号位，每种拒绝原因各占一位（见[解码能力与格式](../decode/reference.md)第 7 节）。每个类型第一次被回答时写一行：

```
d3d9ddi: GetCaps video type=<n> (<NAME>) group=video-process guid=<g> device=<progressive|bob> format=<n> rt=<n> procamp=0x<n> filter=<n> (<name>) size=<n> -> hr=0x0 reason=ok (count=<n> written=<n>)
```

设备 GUID 的两类写 `group=video-process format=<n> sample-format=<n> size=<n> -> hr=0x0 reason=ok (count=<n>: progressive, bob)`（隔行的样本格式写 `count=1: bob`），格式不受理时写 `reason=format`。扩展设备的计数一类写 `group=extension ... -> hr=0x0 reason=ok (count=0, no extension modes)`。

拒绝按类型只写第一次，行里带 GUID、格式、目标格式、ProcAmp 位与滤镜序号的原值；`filter-unsupported` 另写一行，指出 `field=filter` 与序号名字。原因短词见第 9 节。

## 11. DXVA-HD 六个类型

类型值 `[SDK: um/d3dumddi.h:2124-2129]`；入参与出参 `[网页: dxva-hd-ddi.md 的各类型一段]`；结构 `[SDK: um/d3dumddi.h:2546-2606]`。`D3DCAPS3_DXVAHD`（`0x400`）置位之后运行时才调 `CreateVideoProcessor` 起的七个入口 `[网页: dxva-hd-ddi.md]`，因此这六个类型与 `Caps3` 的位一起上线（`D3D9Adapter.cpp` 的 `D3D9FillCaps` 与 `D3D9VideoHdCapsQuery`）。

| 类型 | 值 | 入参（`pInfo`） | 出参（`pData`） | 项数 |
|---|---|---|---|---|
| `DXVAHD_GETVPDEVCAPS` | 36 | `DXVAHDDDI_DEVICE_DESC`（可空） | `DXVAHDDDI_VPDEVCAPS`（44 字节） | 1 |
| `DXVAHD_GETVPOUTPUTFORMATS` | 37 | 同上 | `D3DDDIFORMAT` 数组（每个 4 字节） | 2 |
| `DXVAHD_GETVPINPUTFORMATS` | 38 | 同上 | `D3DDDIFORMAT` 数组 | 6 |
| `DXVAHD_GETVPCAPS` | 39 | 同上 | `DXVAHDDDI_VPCAPS` 数组（每个 36 字节） | 3（IEP2 可用时）/2（不可用时） |
| `DXVAHD_GETVPCUSTOMRATES` | 40 | 处理器 GUID | `DXVAHDDDI_CUSTOM_RATE_DATA` 数组（每个 20 字节） | 0 |
| `DXVAHD_GETVPFILTERRANGE` | 41 | `DXVAHDDDI_FILTER` 值 | `DXVAHDDDI_FILTER_RANGE_DATA`（16 字节） | 1 |

- 36～39 的入参不参与回答：内容描述只给帧格式、帧率与尺寸，本驱动按输入表面的实际尺寸绘制（与第 2 节视频处理能力同一口径）。40 的 GUID 是两个处理器 GUID 之一，41 的序号是 0～6。
- 六个类型不读 `0xE08 VIDEO_STATE`，回答不随 `VideoEnable` 变：DXVA-HD 的绘制走设备的 3D pipe，与 DXVA2 视频处理同一份实现，两组同一口径（视频处理九类同样不读）；`Caps3` 的 `D3DCAPS3_DXVAHD` 位因此无条件置位。

### 设备能力

`DXVAHDDDI_VPDEVCAPS` 的十一个字段 `[SDK: um/d3dumddi.h:2563-2576]`：

| 字段 | 值 | 依据 |
|---|---|---|
| `Reserved` | 0 | 保留字段 |
| `DeviceCaps` | 0x1C（`RGB_RANGE_CONVERSION`、`YCbCr_MATRIX_CONVERSION`、`NOMINAL_RANGE`） | 与 D3D11 视频处理器的 `device_caps` 同一组；绘制层的颜色矩阵按输入与输出的矩阵与范围取系数。线性空间与 xvYCC 不报：11.1 版颜色空间没有这两项 |
| `FeatureCaps` | 0x11（`ALPHA_FILL`、`ROTATION`） | 与 D3D11 视频处理器的 alpha 填充、流 alpha、旋转同一组能力；alpha 填充的四种模式（不透明、背景、目标、某一路流）在绘制层都有。镜像在 DXVA-HD 的枚举里没有对应位。`CONSTRICTION`、`LUMA_KEY`、`ALPHA_PALETTE` 不报：设状态时启用收缩、启用亮度键、调色板有 alpha 不是 0xFF 的项都回 `E_INVALIDARG`（见"状态"） |
| `FilterCaps` | 0x0F（亮度、对比度、色调、饱和度） | 与第 6 节同一组四项 |
| `InputFormatCaps` | 0 | RGB 输入的隔行、ProcAmp、亮度键与调色板都没有实现 |
| `InputPool` | `D3DDDIPOOL_VIDEOMEMORY`（2） | 与第 4 节视频处理能力同一个 Pool |
| `OutputFormatCount` | 6 | 见"输入与输出格式" |
| `InputFormatCount` | 6 | 同上 |
| `VideoProcessorCount` | 2 | 逐行与 bob，见"两个处理器" |
| `MaxInputStreams` | 8 | 主流加 7 个子流，与 D3D11 视频处理器的 8 路输入相同 |
| `MaxStreamStates` | 8 | 同上 |

- 应用层的 `DXVAHD_DEVICE_CAPS` 与 `DXVAHD_FEATURE_CAPS` 到 Windows 7 为止只有四位与四位 `[SDK: um/dxvahd.h:136-149]`：没有标称范围与旋转两位。DDI 报的这两位由运行时转给应用层，转不转由运行时决定；驱动侧的能力与 D3D11 一侧一致。

### 输入与输出格式

| 用途 | 格式 | `D3DDDIFORMAT` |
|---|---|---|
| 输入 | `NV12` | `MAKEFOURCC('N','V','1','2')` |
| 输入 | `P010` | `MAKEFOURCC('P','0','1','0')` |
| 输入 | `YUY2` | `MAKEFOURCC('Y','U','Y','2')` |
| 输入 | `AYUV` | `MAKEFOURCC('A','Y','U','V')` |
| 输入 | `A8R8G8B8` | 21 |
| 输入 | `X8R8G8B8` | 22 |
| 输出 | `A8R8G8B8` | 21 |
| 输出 | `X8R8G8B8` | 22 |
| 输出 | `A8B8G8R8` | 32 |
| 输出 | `A2B10G10R10` | 31 |
| 输出 | `A16B16G16R16F` | 113 |
| 输出 | `NV12` | `MAKEFOURCC('N','V','1','2')` |

- 输入是四种视频格式与两种 32 位 RGB：取自 D3D11 视频处理器的输入表，32 位 RGB 只取呈现路径（后备缓冲）能收的两档（那张表的 `B8G8R8A8`、`B8G8R8X8` 换成 `D3DDDIFORMAT` 是 21、22）；`R8G8B8A8`（32）不报，D3D9 的后备缓冲不收这一档。
- 输出是 D3D11 视频处理器输出表的六种，与 DXVA2 视频处理的渲染目标格式（第 4 节）同一组、同一次序（`HdOutputFormatAt` 取 `VpRtFormatAt`）：绘制层对这六种同一做法，NV12 输出先合成到 RGB 中间表面再写两个平面。输出表面要带 `VideoProcessRenderTarget` 或 `RenderTarget` 位（见[视频处理设备与绘制的设计](design.md)的"VideoProcessBltHD 的绘制"）。

### 三个处理器

`DXVAHDDDI_VPCAPS` 的六个字段 `[SDK: um/d3dumddi.h:2578-2586]`：

| 序号 | `VPGuid` | `PastFrames` | `FutureFrames` | `ProcessorCaps` | `ITelecineCaps` | `CustomRateCount` |
|---|---|---|---|---|---|---|
| 0 逐行 | `5a54a0c9-c7ec-4bd9-8ede-f3c75dc4393b` | 0 | 0 | 0 | 0 | 0 |
| 1 bob | `335aa36e-7884-43a4-9c91-7f87faf3e37e` | 0 | 0 | `DEINTERLACE_BOB`（0x2） | 0 | 0 |
| 2 自适应（IEP2 可用时） | `6b32540e-9374-4d2d-8282-b2131946187e` | 1 | 1 | `BOB \| DEINTERLACE_ADAPTIVE \| MOTION_COMPENSATION`（0xE） | 0 | 0 |

- 三个 GUID 与视频处理设备的三个 GUID 相同（第 3 节）：DXVA-HD 的处理器 GUID 由驱动自定，取同一组之后 `CreateVideoProcessor` 与 `GETVPCUSTOMRATES` 都按同一组 16 字节比对。处理器计数与 `GETVPCAPS` 的项数在 IEP2 可用时是 3、不可用时是 2（`HdProcessorCount`），`GETVPDEVCAPS` 的 `VideoProcessorCount` 同值。
- 逐行与 bob 处理器的过去帧与将来帧数为 0：绘制不用参考帧。自适应处理器的过去 1、将来 1：三帧交 IEP2。逆电视电影与自定帧率为 0：不报这两项，`GETVPCUSTOMRATES` 因此回 0 项。
- 逐行处理器的 `ProcessorCaps` 为 0（不去隔行），bob 处理器报按行垂直拉伸（0x2），自适应处理器报 bob、逐像素自适应与运动补偿三项（0xE：参考帧不够时用 bob）。帧率转换不报。

### 滤镜范围

`DXVAHDDDI_FILTER_RANGE_DATA` 是三个 INT 加一个 FLOAT 乘数 `[SDK: um/d3dumddi.h:2600-2606]`。DDI 文档要求乘数能按 2 的幂分数精确表示（0.25 可以，0.1 不可）[网页: dxva-hd-ddi-programming-considerations.md]，亮度、对比度、饱和度的乘数因此取 1/128；乘上乘数之后的实际取值与 D3D11 视频处理器的 `GetFilterRange` 同一组（亮度 -1.0～1.0、对比度与饱和度 0～2.0 缺省 1.0、色调 -180～180）：

| 序号 | 滤镜 | 最小 | 最大 | 缺省 | 乘数 |
|---|---|---|---|---|---|
| 0 | 亮度 | -128 | 128 | 0 | 1/128 |
| 1 | 对比度 | 0 | 256 | 128 | 1/128 |
| 2 | 色调 | -180 | 180 | 0 | 1.0 |
| 3 | 饱和度 | 0 | 256 | 128 | 1/128 |

- 4～6（降噪、边缘增强、变形缩放）不报：绘制层没有这三种处理，`GETVPFILTERRANGE` 按原因 `filter-unsupported` 回 `E_INVALIDARG`；7 以上（含未定义的更大值）按 `filter-index` 回 `E_INVALIDARG`。判定按 `FilterCaps` 的位（第 n 个滤镜对应第 n 位，`HdFilterVerdictOf`），与"The Filter parameter is invalid or the device does not support the specified filter"一致 [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/nf-dxvahd-idxvahd_device-getvideoprocessorfilterrange]。
- DXVA2 的 ProcAmp 用 16.16 定点（第 6 节），DXVA-HD 用整数加乘数：同一组范围换一种表示。
- 绘制层的级数按 0.01 一级（色调按 1 一级）：`VideoProcessBltHD` 把程序设的级数按两边的乘数换算成绘制层的级数（`D3D9VideoState.h` 的 `HdFilterLevelToDraw`，取最近的整数），例如亮度 64 级（0.5）换成 50、对比度的缺省 128 换成 100。

### 状态

七个入口里都接了：`SetVideoProcessBltState` 与 `SetVideoProcessStreamState` 收状态，两个 `*StatePrivate` 取私有状态，`VideoProcessBltHD` 按保存的状态绘制（见[视频处理设备与绘制的设计](design.md)的"VideoProcessBltHD 的绘制"）。状态值 `[SDK: um/d3dumddi.h:1586-1594]`（`DXVAHDDDI_BLT_STATE`）与 `:1612-1632`（`DXVAHDDDI_STREAM_STATE`），与应用层 `um/dxvahd.h` 的同名枚举同值；应用层多一个 `DXVAHD_STREAM_STATE_D3DFORMAT`（0），DDI 没有对应值，本驱动不接；DDI 多一个 `ROTATION`（10），应用层没有对应值，本驱动收。

| blt 状态 | 值 | 本驱动 |
|---|---|---|
| `TARGET_RECT` | 0 | 收，绘制时用 |
| `BACKGROUND_COLOR` | 1 | 收，绘制时用 |
| `OUTPUT_COLOR_SPACE` | 2 | 收，绘制时用 |
| `ALPHA_FILL` | 3 | 收，绘制时用 |
| `CONSTRICTION` | 4 | 不启用的收；启用的回 `E_INVALIDARG`（能力不报） |
| `PRIVATE` | 1000 | 回 `E_INVALIDARG` 并写 GUID |

| 流状态 | 值 | 本驱动 |
|---|---|---|
| `FRAME_FORMAT` | 1 | 收，绘制时用 |
| `INPUT_COLOR_SPACE` | 2 | 收，绘制时用 |
| `OUTPUT_RATE` | 3 | 收，不参与绘制（不报帧率转换） |
| `SOURCE_RECT` | 4 | 收，绘制时用 |
| `DESTINATION_RECT` | 5 | 收，绘制时用 |
| `ALPHA` | 6 | 收，绘制时用 |
| `PALETTE` | 7 | 各项 alpha 都是 0xFF 的收，不参与绘制；有一项不是的回 `E_INVALIDARG`（不报 `ALPHA_PALETTE`） |
| `LUMA_KEY` | 8 | 不启用的收；启用的回 `E_INVALIDARG`（不报亮度键） |
| `ASPECT_RATIO` | 9 | 收，不参与绘制（不做像素宽高比换算） |
| `ROTATION` | 10 | 收，绘制时用（能力报旋转） |
| `FILTER_BRIGHTNESS`～`FILTER_SATURATION` | 100～103 | 收，绘制时用（第 4 节的四个滤镜） |
| `FILTER_NOISE_REDUCTION`～`FILTER_ANAMORPHIC_SCALING` | 104～106 | 收，不参与绘制（`FilterCaps` 不报） |
| `PRIVATE` | 1000 | 回 `E_INVALIDARG` 并写 GUID |

- 每个状态的字段核对、`DataSize` 与原因短词见[视频处理设备与绘制的设计](design.md)的"DXVA-HD 的处理器与状态"。
- 能力不报的功能，原文写了"设状态失败"的按原文拒绝：亮度键、收缩、调色板的非不透明项 [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_stream_state_luma_key_data；ns-dxvahd-dxvahd_blt_state_constriction_data；ns-dxvahd-dxvahd_stream_state_palette_data]；不报 `ALPHA_FILL` 的设备只收 `OPAQUE` [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_blt_state_alpha_fill_data]。原文没有这样写的（三种不报的滤镜、输出速率、像素宽高比）与 D3D11 视频处理器同一处置：状态照收、绘制时不读，第一次写一行 `NOT-APPLIED`。
- 六个入口只回 `S_OK`、`E_INVALIDARG` 与 `E_OUTOFMEMORY`（第 11 节开头引的编程注意事项）。

### 拒绝与日志

| 原因 | 条件 |
|---|---|
| `bad-args` | `pData` 为空、`DataSize` 不足一个 `UINT`，或不足该类型的出参长度（36 是 44、37 是 8、38 是 24、39 是 72 或 IEP2 可用时 108、41 是 16） |
| `no-guid` | 40 的 `pInfo` 为空 |
| `unknown-guid` | 40 的 GUID 不是两个处理器 GUID 之一 |
| `no-info` | 41 的 `pInfo` 为空 |
| `filter-index` | 41 的序号在 0～6 以外 |
| `filter-unsupported` | 41 的序号是 4～6 |

每个类型第一次被回答时写一行：

```
d3d9ddi: GetCaps video type=<n> (<NAME>) group=dxvahd size=<n> pData=<p> -> hr=0x0 reason=ok (count=<n> written=<n>)
```

40 写 `(count=0, no custom rates)`；拒绝行带 `filter=<n> (<名字>)` 与原因短词，按（类型，原因）只写第一次（与第 10 节同一套原因位图）。

## 12. 取值来源

| 取值 | 来源 |
|---|---|
| 设备 GUID 与能力位、ProcAmp 位、去隔行技术、滤镜序号的数值 | `[SDK: um/d3dumddi.h:2380-2381]`、`:2389-2447`、`:2476-2487` |
| 能力集合（九个操作位、四项 ProcAmp、参考帧 0、不报降噪与细节增强） | D3D11 视频处理器已在开发板上通过的能力（`VideoProcessorState.h` 的 `GetCaps` 与 `GetRateConversionCaps`） |
| 输出与子流格式的九种、六种 | D3D11 视频处理器的输入与输出格式表（`VideoProcessorState.h` 的 `FindFormat`） |
| ProcAmp 四项范围 | `VideoProcessorState.h` 的 `GetFilterRange` 与 `FilterMultiplier` |
| `InputPool` 取 2 | 视频格式资源的建法（`D3D9VideoResource.cpp`） |
| `DeinterlaceTechnology` 取按行垂直拉伸 | 绘制层的按场取行（`video-processor/design.md` 的"按场取行"） |
| 扩展设备的回答 | D3D11 一侧的扩展设备同样不支持 |
| DXVA-HD 的类型值、设备能力与滤镜能力的位、处理器与滤镜范围的结构 | `[SDK: um/d3dumddi.h:1514-1584]`、`:2546-2606`；`Caps3` 的位 `[SDK: shared/d3d9caps.h:265]` |
| DXVA-HD 的设备能力、处理器与滤镜范围 | D3D11 视频处理器的 `GetCaps`、`GetRateConversionCaps` 与 `GetFilterRange` |
| DXVA-HD 的输入与输出格式 | D3D11 视频处理器的输入与输出格式表，换成 `D3DDDIFORMAT` |

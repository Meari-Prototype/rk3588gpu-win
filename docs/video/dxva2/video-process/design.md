# 视频处理设备与绘制的设计

D3D9 的 DXVA2 视频处理：设备函数表里 `pfnCreateVideoProcessDevice` 起的 6 个成员由 `D3D9VideoProcess.cpp` 实现。能力（报哪些设备 GUID、输出与子流格式、操作位、ProcAmp 与滤镜范围）见[视频处理能力与格式](reference.md)，本文写设备的建立与拆除、一帧的状态、DXVA2 入参到绘制状态的换算、绘制与拒绝原因。DXVA-HD 的七个入口（`pfnCreateVideoProcessor` 起）也在同一文件，见本文末尾的"DXVA-HD 的处理器与状态"。

## 概述

运行时的调用次序由 `IDirectXVideoProcessorService` 与 `IDirectXVideoProcessor` 折到 DDI 上，驱动侧只有下面这几项可用：

| 应用层的调用 | DDI 入口 | 本文的处置 |
|---|---|---|
| `CreateVideoProcessor`（`IDirectXVideoProcessorService`） | `CreateVideoProcessDevice` | 核对设备 GUID、主流格式、目标格式与子流数，建视频处理设备对象 |
| `IDirectXVideoProcessor::VideoProcessBeginFrame` | `VideoProcessBeginFrame` | 记帧打开 |
| `IDirectXVideoProcessor::VideoProcessEndFrame` | `VideoProcessEndFrame` | 记帧关闭 |
| 建渲染目标表面之后 | `SetVideoProcessRenderTarget` | 核对目标资源与子资源号，记下 |
| `IDirectXVideoProcessor::VideoProcessBlt` | `VideoProcessBlt` | 换算入参、调公共层绘制 |
| `IDirectXVideoProcessor::Release` | `DestroyVideoProcessDevice` | 放合成器与对象 |

运行时的规则：设目标只能在 `BeginFrame` 与 `EndFrame` 之外，处理帧只在这两者之间 [网页: processing-video-frames.md]。`VideoProcessEndFrame` 的 `pHandleComplete` 是 SDK 头标注的保留字段，驱动不写 [SDK: um/d3dumddi.h:1213-1217]。

绘制不在视频节点上做：视频处理走设备的 3D pipe，做颜色空间换算、缩放与叠层，与 D3D11 的视频处理器同一份实现（公共绘制层 `VideoCoreVp.h` 的 `VideoCoreVpPrepareLayer` 与 `VideoCoreVpBlt`）。因此视频处理不占视频单元，`VideoEnable` = 0 时能力照报（见[视频处理能力与格式](reference.md)第 1 节）。

## 视频处理设备的建立

`D3D9CreateVideoProcessDevice` 的核对与拒绝原因，次序固定，取第一个不成立的（`D3D9VideoState.h` 的 `VpDeviceVerdictOf`）：

| 次序 | 核对 | 拒绝的原因短词 | 日志里的值 |
|---|---|---|---|
| 1 | `pVideoProcGuid` 是三个设备 GUID 之一（`D3D9VideoCaps.h` 的 `VpGuidIndex`） | `unknown-guid` | GUID 的第一个分量 |
| 2 | `VideoDesc.Format` 是四种视频格式之一（`VpFormatAccepted`） | `format` | 格式值（十进制与十六进制） |
| 3 | `RenderTargetFormat` 是六种输出格式之一（`VpRtFormatIndex`） | `rt-format` | 格式值 |
| 4 | `MaxSubStreams` 在 0～15 之间（DXVA2 一次处理最多主流一个加子流 15 个 [网页: dxva-video-processing.md]） | `substreams` | 声明的上限与上限 15 |

`pVideoProcGuid` 为空时单独写一行（`field=pVideoProcGuid value=NULL`）。前两个设备 GUID 是 DXVA2 规定的逐行与 bob，第三个是驱动自定的自适应去隔行设备（GUID 见[视频处理能力与格式](reference.md)第 3 节，只在 IEP2 可用时列进设备 GUID 列表）；运行时把选中的 GUID 原样传回，驱动按 16 字节比对。`VideoDesc` 的尺寸不核，视频处理按主流表面的实际尺寸绘制。

通过之后建 `D3D9_OBJECT_VIDEO_PROCESS` 对象，私有区（`D3D9VideoProcessDevice`）记设备指针、设备 GUID 的序号（0 逐行、1 bob、2 自适应去隔行）、主流格式与样本宽高、目标格式、应用声明的子流上限（能力上限是驱动常量，见"子流"一节）、帧是否打开、目标资源与子资源号、绘制次数、一份"原因只写第一次"的位，以及各路输入的 IEP2 会话指针（按流号，见"去隔行与场序"的"自适应设备"一节）。句柄经 `data->hVideoProcess` 交回运行时。

合成器不在这里建：第一次交 GPU 画时建（见"绘制"一节），随本对象拆。一台 D3D9 设备上可以有多个视频处理设备，各持一份合成器，互不影响；这与 D3D11 一侧把合成器挂在 `VideoDevice` 上不同（D3D11 的设备只有一个视频处理器对象）。

## 视频处理设备的拆除

`D3D9DestroyVideoProcessDevice` 放合成器（`VideoCoreVpDestroyCompositor`：图层着色器、NV12 输出的中间表面与状态对象），再按流号拆本对象各路输入的 IEP2 会话（`VideoCoreDeintSessionDestroy`：先 CPU 等会话最后一个作业与最后一个读输出的作业，再解映射与释放四块缓冲），最后放对象。运行时保证视频处理设备先于 D3D9 设备销毁，因此 pipe 在这里仍然有效。

## 一帧的状态

视频处理设备上只有两个与帧有关的状态：帧是否打开（`frame_open`）与渲染目标（`target`、`target_sub`）。

- `VideoProcessBeginFrame`：设备句柄是本设备建的、上一帧已结束。上一帧未结束时又来 `BeginFrame` 说明调用次序坏了，写 `field=frame_open value=1` 回 `E_INVALIDARG`，不覆盖上一帧的记账。
- `VideoProcessEndFrame`：设备句柄是本类对象、帧是打开的。句柄不是本类对象时写 `field=hVideoProcess` 回 `E_INVALIDARG`；帧没打开时写 `field=frame_open value=0` 回 `E_INVALIDARG`。
- `SetVideoProcessRenderTarget` 核对六件事（`VpTargetVerdictOf`）：

| 次序 | 核对 | 原因短词 |
|---|---|---|
| 1 | `hVideoProcess` 是本类对象（设备存在） | `no-device` |
| 2 | 不在帧内（运行时的规则） | `frame-open` |
| 3 | `hRenderTarget` 非空 | `no-resource` |
| 4 | 格式是六种输出格式之一 | `rt-format` |
| 5 | 资源带 `VideoProcessRenderTarget` 或 `RenderTarget` 位 | `surface-usage` |
| 6 | `SubResourceIndex` 小于层数（视频格式表面是层数，其余是子资源数） | `SubResourceIndex` |

第 5 项来自驱动文档列出的三种可用输出表面：带 `VideoProcessRenderTarget` 的 RGB 或 YUV 表面、带 `RenderTarget` 的 RGB 表面、带 `RenderTarget` 与 `Texture` 的 RGB 纹理 [网页: creating-a-render-target-surface-for-video-processing.md]。带 `RenderTarget` 的 RGB 纹理同时带 `Texture` 位，因此这一项只判 `RenderTarget`。通过后记下资源句柄与子资源号。

## 一次绘制的换算

`VideoProcessBlt` 先核 `hVideoProcess` 是本设备的 DXVA2 视频处理设备（不是时写 `field=hVideoProcess`、原因 `no-device`，与设目标同一第一项），再核帧已开始、已设渲染目标与源样本（`VpBltVerdictOf`）。随后把 DXVA2 的入参换成绘制层的处理状态（`VideoProcessorState.h` 的 `OutputState`、`StreamState` 与几何换算），不另写一份判定。逐项对照：

| DXVA2 的字段 | 绘制层的状态 | 处置 |
|---|---|---|
| `NumSrcSurfaces`、`pSrcSurfaces` | — | 样本数为 0 拒绝（`NumSrcSurfaces`），超过 DXVA2 的 16 个样本上限拒绝（`NumSrcSurfaces`）；自适应设备的样本数组是"参考帧 + 当前帧 + 参考帧 + 子流"，子流数按主流之后的部分算，超过能力上限 7 拒绝（`substreams`）；应用声明的上限不参与——DXVA2 每次处理的子流数可以不同 [网页: dxva-video-processing.md]。主流的核对见本表下一行，子流的核对见"子流"一节 |
| `pSrcSurfaces[cur].SrcResource` | — | 当前帧的样本：逐行与 bob 设备是第 0 个，自适应设备是按 `TargetFrame` 选出的那一个（见"去隔行与场序"）。必须是视频格式表面（四种视频格式），否则拒绝（`source-surface`）；`SrcSubResourceIndex` 越界拒绝 |
| `SampleFormat.SampleFormat` | `StreamState.frame_format` | 主流：0（未定）与 2（逐行帧）收，3～6（隔行与单场）在 bob 设备上收、在逐行设备上拒绝（`interlaced`），7（子流）拒绝（`substream`），其余取值 `sample-format`；子流只有 7 收（`sample-format`） |
| `SampleFormat` 的矩阵与标称范围 | `StreamState.color_space` | 换成 11.1 版颜色空间字（`VpExtColorSpaceOf`）：矩阵 0（未定）与 2（BT.601）取 BT.601，1（BT.709）取 BT.709，3（SMPTE240M）拒绝（`matrix`）；范围 0（未定）与 2（16～235）取限范围，1（0～255）取全范围，3（48～208）拒绝（`range`） |
| `SampleFormat` 的原色、传输特性、光照、色度采样位置 | — | 记下但不参与换算：11.1 版的结构没有这四个字段，原色与传输特性由矩阵决定，采样位置按 11.1 版的"水平左、垂直居中" |
| `SampleFlags.SrcRectChanged`、`SrcRect` | `source_rect_enable`、`source_rect` | 一律取本次的字段，按输入表面的逻辑尺寸核对（空、反向、越界拒绝） |
| `SampleFlags.DstRectChanged`、`DstRect` | `dest_rect_enable`、`dest_rect` | 一律取本次的字段，按输出表面的逻辑尺寸核对 |
| `SampleFlags.PlanarAlphaChanged`、`PlanarAlpha` | `alpha_enable`、`alpha` | 一律取本次的字段；16.16 定点换成浮点，越界裁到 [0, 1] 并写一次原值。子流带 alpha 通道时混合系数是像素 alpha 乘 `PlanarAlpha`（见"子流"） |
| `ProcAmpValues` 四项 | `StreamState.filters` 四项 | 16.16 定点换成滤镜的整数取值（`VpProcAmpOf`）：亮度 -100～100、对比度 0～200、色调 -180～180、饱和度 0～200，越界裁到范围并写一次原值；中性取值（0、1.0、0、1.0）不启用滤镜 |
| `NoiseFilterLuma`、`NoiseFilterChroma`、`DetailFilterLuma`、`DetailFilterChroma` | — | 能力不报这两项，取值照收、不参与绘制，每个对象写一次 `NOT-APPLIED` |
| `DestFormat` | `OutputState.color_space` | 与源的扩展格式同一套换算；不受理的矩阵与范围同样拒绝 |
| `DestFlags.TargetRectChanged`、`TargetRect` | `target_rect_enable`、`target_rect` | 一律取本次的字段，裁到输出表面内，空或整块在外时不写 |
| `ConstrictionSize` | — | 不用：这是降噪与细节增强滤镜的约束区域，这两种滤镜不报能力（见本表 `NoiseFilterLuma` 一行） |
| `StreamingFlags` | — | 不用：SDK 头只给出字段、没有定义任何取值 [SDK: um/d3dumddi.h:1326] |
| `DestFlags.BackgroundChanged`、`BackgroundColor` | `background_valid`、`background_ycbcr`、`background_color` | 一律取本次的字段；`DXVADDI_AYUVSAMPLE16` 的四个分量按满量程 65535 归一化，按 YCbCr 背景交给绘制层换算 [推断]（SDK 头未写 8 位内容的放大方式） |
| `DestFlags.AlphaChanged`、`Alpha` | `alpha_fill_mode`、`background_color.a` | 一律取本次的字段；整个输出表面的平面 alpha：由背景层写进输出的 alpha 通道，按 alpha 填充的"取背景 alpha"一档表达 [推断]（DXVA2 没有 alpha 填充模式） |

`DXVADDI_VIDEOPROCESSBLTFLAGS` 与 `DXVADDI_VIDEOSAMPLEFLAGS` 的 `*Changed` 位只说明与上一次 blt 相比是否变化，不说明字段是否有效：DDI 结构 `D3DDDIARG_VIDEOPROCESSBLT` 与 `DXVADDI_VIDEOSAMPLE` 每次都带完整的 `TargetRect`、`BackgroundColor`、`Alpha`、`SrcRect`、`DstRect`、`PlanarAlpha` [SDK: um/d3dumddi.h:1278-1290、:1316-1334]，运行时由应用层每次给的全量取值填写（`DXVA2_VideoProcessBltParams` 与 `DXVA2_VideoSample` 没有 Changed 位）[SDK: um/dxva2api.h:495-506、:532-547]。驱动因此一律取本次的字段，不看 Changed 位，也不跨 blt 保存；换算是 `D3D9VideoState.h` 的两个纯函数 `VpOutputStateOf`（逐 blt 的字段到输出状态）与 `VpSampleStreamStateOf`（逐样本的字段到流状态），入口与单测都调它们。

16.16 定点是低 16 位小数、高 16 位有符号整数 [SDK: um/d3dumddi.h:1235-1244]；`DXVADDI_VIDEOSAMPLE`、`DXVADDI_PROCAMPVALUES`、`DXVADDI_VIDEOPROCESSBLTFLAGS`、`DXVADDI_VIDEOSAMPLEFLAGS` 的字段次序见 [SDK: um/d3dumddi.h:1278-1290]、`:1246-1252`、`:1303-1318`、`:1260-1276`。

## 子流

建立时收下 0～15 的 `MaxSubStreams`：声明的上限只是"最多可能送来多少个子流"（运行时按应用每次给多少转下来，DXVA2 每次处理的子流数可以不同 [网页: dxva-video-processing.md]），不是拒绝建立的条件；大于 15 写 `field=MaxSubStreams value=<n> limit=15` 拒绝。驱动实际能合成的子流数是能力上限 7：`NumSrcSurfaces` 是主流加子流的样本数，子流数（样本数减一）超过 7 时拒绝这一次处理，行里写本次子流数与能力上限。样本按数组次序叠放，主流在最下。

| 项 | 主流（`pSrcSurfaces[0]`） | 子流（`pSrcSurfaces[1]` 起） |
|---|---|---|
| 资源 | 视频格式表面（NV12、P010、YUY2、AYUV） | 能力表报的九种输入格式：四种视频格式与五种 RGB |
| 样本格式 | 0、2（逐行）与 3～6（隔行） | 只有 7（`DXVADDI_SampleSubStream`） |
| 源矩形 | 按主流表面的逻辑尺寸核 | 按这一路表面的逻辑尺寸核 |
| 目标矩形 | 按输出表面的逻辑尺寸核 | 同左 |
| 平面 alpha | 取主流样本的 `PlanarAlpha` | 取这一路样本的 `PlanarAlpha` |
| 像素 alpha | 不参与：主流的像素总是不透明 | 格式带 alpha 通道（`A8R8G8B8`、`A8B8G8R8`、`A2B10G10R10`、`A16B16G16R16F`、AYUV）时乘进混合系数 |
| ProcAmp 与滤镜 | 生效 | 不生效（取中性值） |
| 颜色空间 | 按扩展格式的矩阵与标称范围 | 视频格式同左；RGB 格式按标称范围折成 RGB 范围，矩阵位不参与 |

每一路取自己的三张分量视图（见"绘制"第 3 步）、经 `VideoCoreVpPrepareLayer` 算几何、去隔行、颜色管线与色度采样位置，再按样本次序交给公共层绘制。子流的资源为空、格式不受理、子资源号越界、样本格式不是 7 各写一行原因（带流号），同一原因每个对象写第一次。

子流的 alpha：概念页写"Pixels in the primary stream are always opaque, with no per-pixel alpha data"，"Substream pictures can contain per-pixel alpha data"，视频处理设备把子流与主流做 alpha 混合；alpha 的来源有子流的像素 alpha、每一路的 `PlanarAlpha` 与 blt 的 `Alpha` 三项 [网页: https://learn.microsoft.com/en-us/windows/win32/medfound/dxva-video-processing]。像素 alpha 与 `PlanarAlpha` 怎样组合，DXVA2 的页面没有写；驱动按 D3D11 与 DXVA-HD 的公式相乘：`Cd = Cs·(As·Ap) + Cd·(1 − As·Ap)` [推断]（公式取自 DXVA-HD 的 [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_stream_state_alpha_data]）。绘制做法见[视频处理器的设计](../../d3d11-video/video-processor/design.md)的"alpha 填充"。

输出是 NV12 时同样画多路：各路先合成到 RGB 中间表面，再写两个平面（与 D3D11 一侧同一处置）。

## 去隔行与场序

两个设备 GUID 的能力不同：逐行设备（`DXVADDI_VideoProcProgressiveDevice`）不做去隔行 [推断]，收到隔行的样本（3～6）按原因 `interlaced` 拒绝 [推断]；bob 设备（`DXVADDI_VideoProcBobDevice`）按场取行，一个输入帧产生一个输出帧。能力表的去隔行技术按设备报：逐行设备报 0，bob 设备报 `DXVADDI_DEINTERLACETECH_BOBVERTICALSTRETCH`（能力表见 [reference.md](reference.md) 的设备一节）。

设备 GUID 列表按视频描述回答"能用于这一格式的设备"：隔行的描述（样本格式 3～6，混合内容也按 3 报）只列 bob 设备，逐行的描述（0、2）列逐行与 bob 两个 [网页: https://learn.microsoft.com/en-us/windows/win32/medfound/dxva-video-processing，逐行设备"cannot be used for this kind of mixed video content, because a deinterlacing step is required"]。应用按列表选设备时不会把隔行样本交给逐行设备；逐行设备收到隔行样本时怎样处置原文没有写，按上一段拒绝。

场的选择（`D3D9VideoState.h` 的 `VpFieldOf`）：

| 样本格式 | 场 | 取哪一场 |
|---|---|---|
| 0、2 | 逐行 | 不取场 |
| 3（交错帧，偶数场在前） | 两场 | `TargetFrame` 早于样本的中点（`Start` 与 `End` 之间）取第一场（顶场），否则取第二场（底场） |
| 4（交错帧，奇数场在前） | 两场 | 同上；第一场是底场 |
| 5（单场，偶数场） | 顶场一场 | 顶场 |
| 6（单场，奇数场） | 底场一场 | 底场 |

选场取时间上最接近 `TargetFrame` 的一场 [推断]（SDK 头未写选场规则）。单场样本（5、6）的一场按原行位置（不紧凑存放）放在样本表面里，`content_rows` 取样本高 [推断]（SDK 头未写单场样本的行存放方式）。

选出的场号交给 `ResolveDeinterlace`（与 D3D11 一侧同一份规则）：顶场在前时 `OutputIndex` 0 是顶场、1 是底场，底场在前时相反。绘制层按 `BobRowsAt` 的算式逐像素在所选一场里取上下两行插值，见[视频处理器的设计](../../d3d11-video/video-processor/design.md)的"图层着色器、色度采样位置与按场取行"。

时刻与场序的核对：

- 交错的帧（3、4）时长不大于 0（`End` 不大于 `Start`）时取第一场，写一次 `NOT-APPLIED`（`field=Start/End`）。
- `SampleFlags.SampleData` 的高 16 位是场序提示 [SDK: um/d3dumddi.h:1260-1276]：`RFF_TFF_PRESENT`（0x0004）为 0 时 `RFF` 与 `TFF` 无效，不做这两项核对 [推断]（SDK 头只定义这三个常量，未写这条规则）；为 1 时 `RFF`（0x0001）要求重复第一场，本驱动一个输入帧产生一个输出帧、不重复，写一次 `NOT-APPLIED`；`TFF`（0x0002）与样本格式给出的场序不一致时以样本格式为准，写一次 `NOT-APPLIED`。
- 单场样本只有一场，不看时刻。

### 自适应设备（IEP2）

第三个设备是驱动自定的自适应去隔行设备（GUID `6b32540e-9374-4d2d-8282-b2131946187e`），只在 IEP2 可用时列进设备 GUID 列表；DXVA-HD 另有第三个处理器；不可用时设备列表、三份能力与 DXVA-HD 的处理器计数都与没有它时逐字段相同。

- 可用判定：0xE08 读数被认、节点映射里单元 8 有节点序、`VideoVpHw` 开关允许（公共层 `VideoCaps.h` 的 `Iep2Available`，与 D3D11 一侧同一份判定）。不要求 `VideoEnable` 与 `Running`：IEP2 的上电链有自己的开关。判定只在一处（`D3D9Video.h` 的 `D3D9VideoIep2Available`），设备 GUID 列表、两份能力答复、DXVA-HD 的处理器计数与两个绘制入口都取它。
- 设备列表：隔行的描述（样本格式 3～6）列自适应与 bob 两个（自适应在前，它按运动检测与运动补偿去隔行、参考帧不够时退回 bob）；逐行的描述（0、2）仍列逐行与 bob 两个——逐行内容不需要去隔行，列出只会让运行时多选一个不起作用的设备。
- 能力：过去帧 1、将来帧 1、去隔行技术 `0xC0`（`PIXELADAPTIVE | MOTIONVECTORSTEERED`），其余字段同 bob 设备（见[视频处理能力与格式](reference.md)第 4 节）。
- 场序与场号：自适应设备与 bob 设备一样按样本时刻选场（`VpFieldOf`，上一节），场序（顶场在前写 0、底场在前写 1）与输出帧号（0 取顶场帧、1 取底场帧）交给公共层的 `ResolveDeinterlaceHw`。

样本数组到三帧（`D3D9VideoState.h` 的 `D3D9PickRefSamples`）。DXVA2 的样本按时间次序排在数组前部，参考样本也要占位置，缺的标 `DXVADDI_SampleUnknown`（0） [参考: ext-src/ms-win32-medfound/desktop-src/medfound/dxva-video-processing.md:521-528]。自适应设备的数组因此是"参考帧、当前帧、参考帧、子流……"：

| 帧 | 取法 |
|---|---|
| 当前帧 | 主流样本（数组前部连续的非子流样本）里覆盖 `TargetFrame` 的那一个（`Start` ≤ `TargetFrame` < `End`，边界归后一个）；序列开头的 Unknown 样本覆盖不到时取起点不晚于 `TargetFrame` 的最后一个 |
| 过去帧 | 当前帧前一个主流样本；没有、越界或那一个是 Unknown 时缺（`past_frames` 0） |
| 将来帧 | 当前帧后一个主流样本；同上 |

参考帧不是图层：只有当前帧与子流按样本次序叠放，其它主流样本只进 IEP2 的三帧（DXVA2 的参考帧只取自主流）。

绘制：判定在公共层的 `ResolveDeinterlaceHw`（与 D3D11 一侧同一份）。逐行样本不处理；隔行的样本在参考帧不够（`refs-missing`）、IEP2 不可用（`hw-unavailable`）、输入不是 NV12（`format`）、尺寸超出 1920×1088（`size`）时退回 bob，每个对象每个原因写一行 `video: deint fallback`。判定为 IEP2 时把当前帧、过去帧与将来帧的输入读数（分量视图与 32 位地址）交给执行层（`VideoCoreDeintRun`，与 D3D11 一侧同一份，见[视频处理硬件的设计](../../d3d11-video/rga-iep/design.md)）：`DONE` 时这一路的输入换成 IEP2 输出的那一帧，按逐行、输出帧号 0 交给逐层准备；`BOB` 时按判定结果在 GPU 上画 bob；设备丢失照起点的失败处理回 `E_FAIL`。执行层内部的失败（上下文、缓冲、提交、两向等待）也只让这一帧退回 bob，不改变返回码。

会话与寿命：本对象按流号各持一份 IEP2 会话（MD、MV、ROI 三块缓冲与两帧输出），随本对象拆；执行状态（用户序号与计数）每台 D3D9 设备一份，按设备指针登记在进程级的链表里（设备结构在 `D3D9Private.h`，本模块不为它加字段）：建 D3D9 设备时登记，拆设备时（`D3D9DestroyDevice`，拆 pipe 与视频节点上下文之前）写合计行（`video: deint totals`）并释放条目，建设备的四条失败路径同样释放。同一个单元 8 上下文上的多路输入共用这一份的用户序号，0xE0C 按（上下文，用户序号）取结果。

结果读回：执行层的结果读回口接 Escape 0xE0C（闭包带单元 8 上下文的 `hcontext` 与它的 kmod 设备），`ReadOk` 为 0 或 Escape 失败时回"取不到"，执行层按上一份运动矢量表继续、不等待。

## 拒绝的次序

帧打开 → 设过目标 → 源样本数与 16 个样本的上限 → 主流的资源（自适应设备取按时刻选出的当前帧）→ 主流的子资源号 → 子流数 → 目标重取 → 主流格式换算 → 主流样本格式 → 主流场序 → 主流的扩展格式 → 目标的扩展格式 → 逐层（子流的资源与格式、子流的扩展格式、分量视图、几何、场选择、颜色空间）→ alpha 填充。

每一类写一行，同一类只写第一次；帧的开合与两个入口的句柄（`BeginFrame` 的嵌套、`EndFrame` 的未开帧、两个入口的句柄不是本类对象）、目标表面的重取、设备的 pipe 缺失、格式换算与 alpha 填充计划（`reason=alpha-fill`）各按自己的原因计一次，不与其他原因共用限频位。

## 绘制

绘制在设备的 pipe 上进行，入口持 `D3D9PipeLockGuard`（运行时有工作线程，见[设备与状态](../../../d3d9/device/README.md)的"pipe 访问锁与两条线程"）。第 1 步、一层的准备（第 3～4 步）与第 6 步在 `D3D9VideoProcess.cpp` 里各只写一份（`VpScreenGraphicsOk`、`VpPrepareLayer`、`VpEnsureCompositor`），`VideoProcessBlt` 与 `VideoProcessBltHD` 都调它们，日志的入口名、对象名与"原因只写第一次"的位由调用方给。步骤：

1. 屏的能力：屏没有图形能力时写原因拒绝（公共层的 `VideoCoreVpScreenOk`），与 D3D11 一侧同一处置。
2. 读解码表面之前等它的视频栅栏：`D3D9VideoWaitBefore3DRead`（与同步一侧同一入口，见[解码设备与帧的设计](../decode/design.md)的"同步与出错"）。源不是解码目标时什么都不做。
3. 分量视图：视频格式表面在第一次把某一层当输入时建这一层的三张分量视图（`D3D9VideoResourceChannels` 调公共层的 `VideoCoreVpChannelsCreate`），缓存在表面上，随表面放；YUY2 用建表面时建的全宽 `R8G8_R8B8_UNORM` 取样别名，三个分量的通道取法与 D3D11 一侧同一张表（开发板实测取样返回 x=Cr、y=Y、z=Cb，见[视频处理器参考](../../d3d11-video/video-processor/reference.md)的"输入分量的取法"）。RGB 表面在第一次把某个子资源当输入时建这个子资源的三张（`VpRgbChannels`），存在资源上（`D3D9Resource::vp_rgb_channels`），资源释放时放（`D3D9VideoRgbChannelsRelease`）。视图只取一层（`SrcSubResourceIndex`，视频格式表面的子资源号即层号）、一级；取样坐标的分母取第一个分量所在纹理的宽高：解码表面按 16 行对齐分配，纹理高度大于逻辑高度。
4. 一层的准备（`VideoCoreVpPrepareLayer`，与 D3D11 一侧同一份）：源矩形按这一路输入的逻辑尺寸核、目标矩形按输出表面的逻辑尺寸核（DXVA2 一侧不旋转），没有目标矩形的一路不画、不占一层；去隔行按流状态的帧格式与调用方给的输出场号；颜色管线按输入与输出的颜色空间建，并入滤镜。颜色空间的类型必须与所在侧的格式相符。
5. alpha 填充：`ResolveAlphaFill`。DXVA2 没有填充模式，按上面填的"取背景 alpha"或 `OPAQUE`。
6. 视频处理硬件：逐层准备与 alpha 填充之后先调执行层（公共层 `VideoCoreVpHwBlt`）。判定通过时这一次由 RGA3 写输出、入口回 `S_OK`，不建合成器、不在 GPU 上画；判定不通过、写表不通过或提交失败时照下面的 7～9 步在 GPU 上画。判定的次序、交 GPU 的原因与日志见本文"视频处理硬件（RGA3）的路径"一节。
7. 合成器第一次建（`VideoCoreVpEnsureCompositor`）：建对象不改绑定，不需要保存与还原。无法创建时回 `E_OUTOFMEMORY`，写一次原因。
8. 输出表面的渲染目标面：视频格式表面按层号、RGB 表面按 `D3D9PipeLayer` 取层；NV12 输出两个平面，其余一个。面按值填写（`pipe_resource_reference` 加格式、级、层），不经上下文的 `create_surface`，与 D3D11 一侧的输出视图同一做法。
9. `VideoCoreVpBlt`：保存 pipe 状态，先画背景，再按样本次序画启用的各路（主流与子流）；没有可画的一路时只画背景；画完还原 pipe 状态。NV12 输出先合成到中间表面，再画亮度、色度两趟。绘制次序、颜色管线、着色器与状态还原清单见[视频处理器的设计](../../d3d11-video/video-processor/design.md)的"颜色管线"与"绘制与状态还原"。

绘制之后放掉渲染目标面（面只放 `texture` 的引用）。

输出是 NV12 时没有 alpha 通道：要写小于 1 的 alpha 填充不生效，每个对象写一次 `NOT-APPLIED`（`field=AlphaFillMode`），与 D3D11 一侧同一处置。ProcAmp 与平面 alpha 在 NV12 输出上仍然生效。

日志：每次绘制由公共层写 `video: VideoProcessorBlt draw …` 行（与 D3D11 一侧同一行形），本文件的入口只写拒绝与未生效的行：

```
video: VideoProcessBlt REJECT object=video process device handle=<h> field=<字段> value=<取值> reason=<短词> -> E_INVALIDARG
video: VideoProcessBlt NOT-APPLIED object=video process device handle=<h> field=<字段> value=<取值> …
```

## 视频处理硬件（RGA3）的路径

分流对应用不可见：能力答复、格式表与拒绝规则都不变，只有这一次处理由 RGA3 还是由 GPU 完成。判定的次序、每一类交 GPU 的原因、写表与提交的次序、日志与合计行在[视频处理硬件的设计](../../d3d11-video/rga-iep/design.md)；本节写 D3D9 一侧接入的部分。

- 何时交 RGA3：适配器开关 `VideoVpHw` 允许（不设即允许）、本适配器的节点映射里有 RGA3（单元 7）、本对象没有因提交失败停用，且逐层准备、alpha 填充与判定全部通过时。状态换成中立描述用同一份 C++ 换算头，`alpha_fill` 取 `ResolveAlphaFill` 的结果（DXVA2 与 DXVA-HD 的取值与 D3D11 的 `D3D11_1DDI_VIDEO_PROCESSOR_ALPHA_FILL_MODE` 是同一组数）。两个入口（`VideoProcessBlt` 与 `VideoProcessBltHD`）都在逐层准备与 alpha 填充之后、建合成器之前调执行层。
- 上下文：单元 7 的上下文放在本设备按单元的节点表里（与解码设备同一组，`D3D9VideoVpHwCtx`），第一次用到时按节点映射建，拆设备时先 CPU 等它已提交的最后一个作业再拆。32 位映射选分页队列：有解码主上下文（VDPU381）时用它的，否则用 RGA3 自己的；节点映射里没有 RGA3 而有 IEP2 时建 IEP2 的上下文并用它的（次序与 D3D11 一侧同为 `VideoCaps.h` 的 `VpHwMapUnit`），否则去隔行的三帧输入没有 32 位地址。
- 表面：视频格式表面（NV12、YUY2 等）整份分配映射一次，地址取布局的平面偏移，与解码目标的映射共用同一份；RGB 表面（子流与 RGB 输出）按 panfrost 的布局取分配，输出侧第一次交 RGA3 时转成线性（输入侧要求已经是线性，否则这一次交 GPU）。
- 输出表面的跟踪：视频格式表面把 RGA3 的上下文与栅栏值记在表面自己的跟踪槽里；RGB 表面记在与资源指针对应的一份跟踪表里（资源释放时收尾）。执行层提交之后在 3D 上下文上排好对这一个作业的等待，`D3D9VideoWaitBefore3DRead` 读这块表面之前再按记下的值排一次（输出表面被另一个对象当输入、或等待之后又提交了新作业的路径）。
- 销毁与 Lock 之前的等待：资源销毁先 CPU 等跟踪的作业再解映射（作业未完成时解映射会造成视频 IOMMU 页错误）；`D3D9Lock` 在建立 CPU 映射之前同样先等（`DoNotWait` 的锁遇到未完成的作业回 `D3DDDIERR_WASSTILLDRAWING`），解码写的视频栅栏另在视频表面的锁路径里等。
- 提交失败：不是设备丢失时本对象停用 RGA3 路径（此后原因 `disabled`），这一次照起点在 GPU 上画；设备丢失按解码的同一路推进设备状态，DXVA2 入口回 `E_FAIL`，DXVA-HD 入口按它的三种返回码回 `E_INVALIDARG`。

## 与 D3D11 一侧的差别

| 项 | D3D11 | D3D9 |
|---|---|---|
| 状态 | `SetOutput*`、`SetStream*` 各入口把值记进处理器对象，绘制时读 | 没有状态入口：每次 `VideoProcessBlt` 的入参给全量取值，一律取本次的字段 |
| 视图 | 输入输出视图是对象，建一次用多次 | 没有视图对象：分量视图缓存在表面上（视频格式表面按层、RGB 表面按子资源），渲染目标面每次绘制现建 |
| 合成器 | 挂在 `VideoDevice` 上，一台设备一份 | 挂在视频处理设备对象上，一个对象一份 |
| 子流与去隔行 | 8 路输入、按场取行 | 8 路样本（主流加最多 7 个子流）；bob 设备按场取行、交错的帧按样本的时刻选一场；自适应设备的样本数组另带过去与将来各一帧，三帧交 IEP2，退回 bob 时按场取行；逐行设备拒绝隔行样本 |
| 背景色与 alpha | 应用层给浮点，缺省黑色不透明 | 应用层给 AYUV 的 16 位样本与 16.16 定点，换算见上一节 |
| 输出表面 | 输出视图按格式建 | 视频格式表面或带 `RenderTarget` 的 RGB 表面，两种都收 |

## DXVA-HD 的处理器与状态

`D3DCAPS3_DXVAHD` 置位之后运行时才调 `pfnCreateVideoProcessor` 起的七个入口 [网页: dxva-hd-ddi.md]。本文件接全部七项：建与拆处理器、两个设状态、两个取私有状态与 `VideoProcessBltHD`。状态由运行时保存，取状态只走两个 `Private` 入口；绘制按这里保存的 blt 状态与流状态换处理状态，与 DXVA2 一侧同一份公共层绘制（见"VideoProcessBltHD 的绘制"）。

### 处理器对象

`CreateVideoProcessor` 的入参只有处理器 GUID，没有视频描述与目标格式：`pVPGuid` 是三个设备 GUID 之一（`D3D9VideoCaps.h` 的 `VpGuidIndex`，与 `DXVAHD_GETVPCAPS` 报的同一组，见[视频处理能力与格式](reference.md)第 11 节），否则写 `field=pVPGuid value=<GUID 的第一段> reason=unknown-guid` 回 `E_INVALIDARG`。通过后建 `D3D9_OBJECT_DXVAHD_PROCESSOR` 对象，私有区是 `D3D9VideoProcess.cpp` 的 `D3D9VideoHdProcessor`：设备指针、处理器 GUID 的序号（0 逐行、1 bob、2 自适应去隔行）、两个设状态入口的调用计数、哪些状态设过的位、一份 blt 状态与 8 路流状态，以及 8 路输入的 IEP2 会话指针。流状态按缺省值初始化，与 D3D11 视频处理器的 `InitStreamState` 同一组缺省：逐行、正常速率、矩形与 alpha 不启用、四个滤镜取范围的缺省值。

处理器与 DXVA2 的视频处理设备是两个对象类别（`D3D9Private.h` 的 `D3D9_OBJECT_DXVAHD_PROCESSOR` 与 `D3D9_OBJECT_VIDEO_PROCESS`），入口按类别认句柄：句柄交给另一类入口时按"不是本类对象"拒绝，不会把两种私有区当成同一种读。

`DestroyVideoProcessor` 先放合成器（第一次交 GPU 画时建在设备的 pipe 上），再按流号拆 8 路输入的 IEP2 会话（先等会话最后一个作业与最后一个读输出的作业，再解映射与释放），最后放对象；运行时保证处理器先于 D3D9 设备销毁。句柄不是本设备的 DXVA-HD 处理器时写一次原因（`reason=no-device`，带对象类别）回 `S_OK`、不放，`DestroyVideoProcessDevice` 对不是 DXVA2 视频处理设备的句柄同样处理：放了会拆掉别的对象且遗漏它的合成器。

### 状态的两类

blt 状态七类、流状态十九类，归类在 `D3D9VideoState.h` 的 `HdBltStateClassOf` 与 `HdStreamStateClassOf`：五个与十七个枚举值、各自的 `Private`、枚举以外的值。字段核对在 `D3D9VideoState.h` 的 `Hd*VerdictOf`，`DataSize` 在 `D3D9VideoProcess.cpp` 的 `HdStateSizeOk`，本文件只写原因、存状态。`DataSize` 小于该状态的结构（或 `pData` 为空）写 `reason=bad-size` 回 `E_INVALIDARG`。

blt 状态：

| 状态 | 值 | 核对与处置 |
|---|---|---|
| `TARGET_RECT` | 0 | `Enable` 为 0 时收；为 1 时四个边非负、非空、不超过 16384（驱动报的 `MaxTextureWidth` 与 `MaxTextureHeight`，`D3D9Adapter.cpp` 的 `D3D9FillCaps`） |
| `BACKGROUND_COLOR` | 1 | `YCbCr` 为 0 或 1 时四个分量都在 0～1（YCbCr 的 Cb、Cr 中点 0.5，参考黑 (0.0625, 0.5, 0.5)，与 D3D11 一侧同一口径 [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_color_ycbcra]）。NaN 与无穷按越界 |
| `OUTPUT_COLOR_SPACE` | 2 | `YCbCr_xvYCC` 必须为 0（不报 xvYCC）、`Nominal_Range` 不为 3（保留值）、第 6 位起为 0 |
| `ALPHA_FILL` | 3 | `Mode` 0～3；取某一路流的 alpha 时 `StreamNumber` 小于 8。不报 `ALPHA_FILL` 的设备只收 `OPAQUE`（0）[网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_blt_state_alpha_fill_data]，本驱动报 `ALPHA_FILL`，四种都收 |
| `CONSTRICTION` | 4 | `Enable` 为 0 时收。不报收缩：`Enable` 为 1 时写 `field=Enable/Size … reason=not-reported` 回 `E_INVALIDARG`（"If the device does not support downsampling, the … SetVideoProcessBltState method fails for this state" [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_blt_state_constriction_data]） |
| `PRIVATE` | 1000 | 一律 `E_INVALIDARG`，写 GUID（见下一节） |

流状态：

| 状态 | 值 | 核对与处置 |
|---|---|---|
| `FRAME_FORMAT` | 1 | 0 逐行、1 隔行顶场在前、2 隔行底场在前 |
| `INPUT_COLOR_SPACE` | 2 | 与输出的颜色空间字同一套核对（第 0 位是 `Type`） |
| `OUTPUT_RATE` | 3 | 三档；自定时 `CustomRate` 的分子与分母都非 0。不报帧率转换，非正常速率或重复帧收下、不参与绘制，写一次 `NOT-APPLIED` |
| `SOURCE_RECT` | 4 | 与 blt 的目标矩形同一套核对 |
| `DESTINATION_RECT` | 5 | 同上 |
| `ALPHA` | 6 | 启用时在 0～1 |
| `PALETTE` | 7 | 项数不超过 256，非 0 时指针非空。不报 `ALPHA_PALETTE`：每一项的 alpha（`D3DCOLOR` 的高 8 位）都要是 0xFF，有一项不是就写 `field=pEntries[<i>] value=<项> reason=not-reported` 回 `E_INVALIDARG` [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_stream_state_palette_data]；全部不透明的调色板收下（调色板状态本身不要能力位），不参与绘制 |
| `LUMA_KEY` | 8 | `Enable` 为 0 时收。不报亮度键：`Enable` 为 1 时写 `field=Enable/Lower/Upper … reason=not-reported` 回 `E_INVALIDARG` [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_stream_state_luma_key_data] |
| `ASPECT_RATIO` | 9 | 启用时两个比式的分子与分母都非 0。不做像素宽高比换算，收下、不参与绘制 |
| `ROTATION` | 10 | 0、90、180、270 四档（能力报旋转） |
| `FILTER_BRIGHTNESS`～`FILTER_SATURATION` | 100～103 | 启用时取值在能力表报的范围之内：-128～128、0～256、-180～180、0～256（亮度、对比度、饱和度的乘数 1/128）；绘制时按两边的乘数换成绘制层的级数（`HdFilterLevelToDraw`） |
| `FILTER_NOISE_REDUCTION`～`FILTER_ANAMORPHIC_SCALING` | 104～106 | 不报这三种滤镜，取值照收、不参与绘制：原文没有写不支持的滤镜在设状态时要失败（要失败的只有查询范围的 `GetVideoProcessorFilterRange`，见[视频处理能力与格式](reference.md)第 11 节）[网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ne-dxvahd-dxvahd_stream_state] |
| `PRIVATE` | 1000 | 一律 `E_INVALIDARG`，写 GUID |

`StreamNumber` 不小于 8 时写 `field=StreamNumber value=<n> limit=8 reason=stream` 回 `E_INVALIDARG`；状态值不在枚举里时写 `field=State value=<n> reason=state`。

### 私有状态与返回码

运行时自己保存 blt 与流状态，取状态只走两个 `Private` 入口（应用层的 `GetVideoProcessBltState` 与 `GetVideoProcessStreamState` 折到这里 [网页: dxva-hd-ddi-programming-considerations.md]）。驱动没有自定的私有状态，两个取私有状态的入口与两个设状态入口里的 `Private` 一律回 `E_INVALIDARG`，行里写 `field=Guid value=<GUID 的前三段与尾段前两字节>` 与 `size`；`pData` 按 `DXVAHDDDI_BLT_STATE_PRIVATE_DATA` 读（DDI 头只写 `pData` 指向该状态的入参，未写结构的类型）[推断]。

六个入口只回 `S_OK`、`E_INVALIDARG` 与 `E_OUTOFMEMORY` [网页: dxva-hd-ddi-programming-considerations.md]：参数与状态核对不过回 `E_INVALIDARG`，处理器对象分配不出来回 `E_OUTOFMEMORY`。因此这几个入口不按 `D3D9_STATE_GATE` 回设备丢失码（DXVA2 的六个入口按它回 `D3DDDIERR_DEVICEREMOVED`）：设备丢失由 3D 入口上报。返回码的数值在 `D3D9VideoState.h` 的 `HdHrValue`，`D3D9VideoProcess.cpp` 用 `static_assert` 对齐 SDK 的三个值。

### VideoProcessBltHD 的绘制

`VideoProcessBltHD` 是 DXVA-HD 唯一的绘制入口，一次调用画一帧。入参是处理器句柄、输出表面（`DXVAHDDDI_SURFACE`）、输出帧号与最多 8 路流数据（`DXVAHDDDI_STREAM_DATA`）[SDK: um/d3dumddi.h:1818-1828、:1876-1883]。输出帧号不用：帧率转换不报能力。绘制与 DXVA2 一侧同一份公共绘制层（`VideoCoreVp.h` 的 `VideoCoreVpBlt`）；状态换成处理状态的换算在 `D3D9VideoState.h` 的 `HdOutputStateOf` 与 `HdStreamStateOf`，缺省值在 `HdInitBltState` 与 `HdInitStreamState`（与 D3D11 视频处理器的 `InitOutputState`、`InitStreamState` 同一组）。

入口的核对与拒绝原因，次序固定，取第一个不成立的（日志行 `video: VideoProcessBltHD REJECT object=dxvahd processor …`）：

| 次序 | 核对 | 原因短词 |
|---|---|---|
| 1 | `hVideoProcessor` 是本类对象 | `no-device` |
| 2 | 设备的 pipe 已建 | `no-pipe` |
| 3 | `OutputSurface.hResource` 非空 | `no-resource` |
| 4 | `OutputSurface.SubResourceIndex` 小于层数 | `SubResourceIndex` |
| 5 | 取得到平面读数 | `no-resource` |
| 6 | 输出格式是能力表报的六种之一（五种 RGB 与 NV12，与 DXVA2 的渲染目标格式同一组） | `output-format` |
| 7 | 输出资源是三种视频处理目标之一（带 `VideoProcessRenderTarget` 或 `RenderTarget` 位，与 DXVA2 一侧同一个 `VpOutputUsageOk`） | `surface-usage` |
| 8 | `StreamCount` 在 1～8 之间、`pStreams` 非空 | `streams` |
| 9 | 每一路启用的流：资源、子资源号、输入格式、采样视图、取样尺寸、矩形与旋转、去隔行（帧格式、场号与过去、将来帧） | `no-resource`、`SubResourceIndex`、`format`、`sampler view`、几何的 `status`、去隔行的 `status` 等 |
| 10 | alpha 填充计划成立 | `alpha-fill` |

第 7 项来自驱动文档：应用层的 `DXVAHD_SURFACE_TYPE_VIDEO_OUTPUT` 折到 `VideoProcessRenderTarget` 位 [网页: dxva-hd-ddi-programming-considerations.md]；后备缓冲与普通渲染目标带 `RenderTarget` 位，也是驱动文档列的合法视频处理目标 [网页: creating-a-render-target-surface-for-video-processing.md]。NV12 输出没有 alpha 通道：要写小于 1 的 alpha 填充不生效，每个对象写一次 `NOT-APPLIED`（`field=AlphaFillMode`），与 DXVA2 一侧同一判定。第 9 项里逐条：

- 资源非空、子资源号在层数之内：分别按 `no-resource`、`SubResourceIndex` 拒绝。子资源号的核对在取平面读数之前，越界时不会落进 `no-resource`。
- 输入格式是能力表报的六种（四种视频格式与 `A8R8G8B8`、`X8R8G8B8`），其余按 `format` 拒绝。
- 自适应处理器（第 2 个）报过去 1、将来 1，参考帧数组按时间次序排：过去取 `pPastSurfaces[PastFrames − 1]`、将来取 `pFutureSurfaces[0]`，多于一项时只取最近的各一帧、不拒绝；帧数不为 0 而数组为空按 `frames` 拒绝；帧数缺一个时按参考帧不够退回 bob。这一处理器把当前帧与过去、将来各一帧交 IEP2（判定、退回原因、输出的换法与 DXVA2 一侧的"自适应设备"一节相同），参考帧已交 IEP2，交公共层逐层准备的参考帧数为 0；退回 bob 时同样按 `OutputIndex` 取场。
- 源矩形按这一路输入的逻辑尺寸核、目标矩形按输出表面的逻辑尺寸核，旋转按流状态的启用位与档位（`PlanLayer`）。
- 逐行与 bob 处理器的去隔行交公共层的逐层准备（`VideoCoreVpPrepareLayer` 里的 `ResolveDeinterlace`），与 D3D11 视频处理器同一份判定：过去或将来帧数不为 0（能力报 0）说明调用方按多帧去隔行使用，本驱动不做，拒绝行写 `field=FrameFormat/OutputIndex/PastFrames/FutureFrames` 的四个取值、`status` 与 `reason=`（`frame-format`：帧格式不是逐行、顶场在前、底场在前之一；`output-index`：场号越过这一帧的场数；`ref-frames`：给了过去或将来的参考帧），DXVA2 与 DXVA-HD 两个入口同一行；过去与将来帧数先经公共层的 `DeinterlaceRefFrames` 换成"有没有"再交判定，两数直接相加在和为 2^32 时回绕成 0；逐行帧只收场号 0；隔行帧（顶场在前、底场在前）在逐行与 bob 两个处理器上都按 bob 取场，场号取流数据的 `OutputIndex`。
- 逐行处理器（`guid_index` 0，`ProcessorCaps` 为 0）收到隔行帧时不拒绝，同样按 bob 画，每个处理器对象写第一次 `NOT-APPLIED`（对象句柄、流号、帧格式、场号、`processor=progressive` 与 `ProcessorCaps`、取的是顶场还是底场）；判定是公共层的 `DeinterlaceBeyondCaps`（这一层按隔行取场、而处理器的能力里没有混合、bob、自适应、运动补偿任一种去隔行）。依据：DXVA-HD 的每一路都可以是逐行或隔行，原文 "Deinterlacing of multiple streams. Any stream can be either progressive or interlaced." [参考: ext-src/ms-learn-dxva-concepts/dxva-hd.md:25]；本机的 DXVA-HD 接口说明（`ms-learn-dxva-ddi`、`ms-learn-dxva-api`、`ms-learn-dxva-concepts`）没有写逐行处理器遇到隔行输入时要拒绝或怎样处理，按 bob 画是无参考的选择 [推断]：拒绝使应用的整帧失败，按 bob 画出的是可用的画面，且与 D3D11 一侧口径一致。DXVA2 的逐行设备不在此列：DXVA2 的设备 GUID 列表对隔行的描述只列 bob 设备（见"去隔行与场序"），逐行设备收到隔行样本仍按 `interlaced` 拒绝。D3D12 视频处理器在同样情形下按逐行画、不按场取行（该路描述的 `DeinterlaceMode` 没有 BOB 时），两者口径不同的原因：D3D12 的输入流描述由应用给出 `DeinterlaceMode`，原文 "specifying the deinterlace mode to use" [参考: ext-src/ms-sdk-api-d3d12video/sdk-api-src/content/d3d12video/ns-d3d12video-d3d12_video_process_input_stream_desc.md:97]，应用选了不去隔行，驱动照办；DXVA-HD 的流状态没有这样一项，选处理器 GUID 是应用唯一的选择，隔行帧格式按帧给出，驱动按帧格式取场。

状态的换算：

- blt 状态：目标矩形、背景色（YCbCr 与 RGB 的四个分量都按 0～1 原样交给绘制层；缺省黑色不透明）、输出颜色空间（与 11.1 版同布局，原样）、alpha 填充模式与流号（四种模式的输出 alpha 与 D3D11 一侧同一个绘制层，`SOURCE_STREAM` 取指定那一路的像素 alpha，三种情况见 [D3D11 视频处理器的设计](../../d3d11-video/video-processor/design.md) 的"alpha 填充"）、收缩（只存下不启用的一档）。绘制层按 0～1 解释色度，DXVA2 一侧的 AYUV 按满量程 65535 归一化到 0～1 [推断]，D3D11 一侧的 `VideoProcessor.cpp` 把 Cb、Cr 原样交给绘制层，三侧同一口径；DXVA-HD 与 D3D11 的 YCbCr 背景色范围有原文："Values have a nominal range of [0...1]" [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_color_ycbcra]。
- 流状态：帧格式、输入颜色空间、源与目标矩形、平面 alpha、四项滤镜与旋转。输入格式带 alpha 通道（`A8R8G8B8`、AYUV）且这一路启用了 `ALPHA` 时，像素 alpha 乘平面 alpha 作混合系数（`Cd = Cs·(As·Ap) + Cd·(1 − As·Ap)` [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_stream_state_alpha_data]），`ALPHA` 不启用时这一路直接覆盖。输出速率、调色板、亮度键与像素宽高比不参与绘制，不写进处理状态。

绘制：入口持 `D3D9PipeLockGuard`；读每一路输入表面之前等它的视频栅栏（`D3D9VideoWaitBefore3DRead`）；合成器在每个处理器对象第一次交 GPU 画时建，随 `DestroyVideoProcessor` 放；逐路的分量视图、几何、去隔行、颜色管线与 alpha 与 DXVA2 一侧同一套（见"绘制"一节），输出表面按层号取渲染目标面。自适应处理器在逐层准备之前把三帧交 IEP2：`DONE` 时这一路的输入换成输出的逐行帧、输出帧号取 0；`BOB` 时按判定在 GPU 上画 bob。绘制前后保存与还原 pipe 状态。

返回码：成功 `S_OK`；参数与状态核对不过、图层没画成 `E_INVALIDARG`；合成器与分量视图分配不出来 `E_OUTOFMEMORY`。

### 日志

```
video: CreateVideoProcessor REJECT object=dxvahd processor field=pVPGuid value=<g> reason=unknown-guid (expected the progressive, the bob or the adaptive processor guid) -> E_INVALIDARG
video: SetVideoProcessBltState REJECT object=dxvahd processor handle=<h> state=<n> (<name>) field=<字段> value=<取值> reason=<短词> -> E_INVALIDARG
video: SetVideoProcessStreamState REJECT object=dxvahd processor handle=<h> stream=<n> state=<n> (<name>) field=<字段> value=<取值> reason=<短词> -> E_INVALIDARG
video: SetVideoProcessStreamState NOT-APPLIED object=dxvahd processor handle=<h> stream=<n> state=<n> (<name>) field=<字段> value=<取值> …
```

原因短词是 `no-device`、`no-guid`、`unknown-guid`、`bad-size`、`value`、`private`、`state`、`stream`、`not-reported`（要用能力表不报的功能，行里带 `feature-caps`）。限频按状态类别各一个槽（成功行、取值拒绝行、未生效行各一套，共 26 类），入口一级的几项各一个槽：同一个状态同一个原因只写第一次。每个状态第一次设成功时写一行 `video: SetVideoProcessBltState object=dxvahd processor handle=<h> state=<n> (<name>) size=<n> value=0x<第一项>`（流状态另带 `stream=<n>`），供板上取回调用次序与入参。

## 单测

判定与换算全在 `D3D9VideoState.h`，单测 `D3D9VideoState_test.cpp` 第 25 组逐值核对：扩展格式的字段位置（按 SDK 的位域布局拼一个字再逐项取回）、颜色空间换算（含未定的矩阵与范围、没有对应一档的 SMPTE240M 与 48～208、RGB 子流的 RGB 范围）、换算出的字交给绘制层的同一份对照（`MapColorSpace11` 的矩阵与范围）、样本格式的核对、子流的样本格式与九种格式、子流样本数的 0、1、7、8 与上限加一、建设备声明的子流上限 0～15 收下与 16 拒绝（15 为开发板实测的增强型视频渲染器取值；处理时子流数只与能力上限比）、子流样本的四类拒绝、场序与按场取行的换算（逐行设备拒绝隔行样本、bob 设备按时刻选场、单场样本、时长不大于 0、表外值、`BobField` 与 `BobRowsAt` 的顶场与底场）、场序提示的 RFF 与 TFF、ProcAmp 的 16.16 到滤镜取值（含半格与越界）、alpha 的定点到浮点、RECT 与矩形核对（320×240 的源、640×480 的输出、越界与反向）、建设备的四类拒绝、设目标的六类拒绝、一次 blt 的七类拒绝、输出状态与流状态一律取本次的字段（`VpOutputStateOf` 与 `VpSampleStreamStateOf` 不收 Changed 位：目标矩形、背景色、alpha 与子流的两个矩形、平面 alpha 首次 blt 就生效，alpha 越界裁到 [0, 1]）、格式换算与能力表判据。

真实输入：扩展格式的字段位置与各枚举值取 SDK 头，含"未定"一类的取值；ProcAmp 与 alpha 的 16.16 取值按 `DXVADDI_FIXED32` 的定义取 0、±1.0、0.5、半格与越界值；格式值取 SDK 头的 `D3DDDIFORMAT` 原值。探针在开发板上运行时，用户态驱动日志里收到的入参原文补进单测作真实输入（[测试](testing.md)的"开发板测试"第 3 步）。

DXVA-HD 的状态在第 26 组：状态值取 SDK 头的 `DXVAHDDDI_BLT_STATE` 与 `DXVAHDDDI_STREAM_STATE` 原值，逐值核对归类（五个与十七个枚举值、`Private`、枚举以外的值）、两套类别名的唯一性、每个状态的合法值与越界值（矩形的四个边与 16384 的上限、背景色的 RGB 与 YCbCr 两组范围与 NaN、两个颜色空间字的 xvYCC 与保留值、alpha 填充的模式与流号、帧格式、输出速率的自定帧率、平面 alpha、调色板的 0 与 256 与 257 项、像素宽高比、旋转的四档、七个滤镜的范围与不报的三种）、按能力位的拒绝（本驱动的 `FeatureCaps` 下启用的收缩与亮度键回 `not-reported`、不启用的照收；调色板全部 0xFF 收、有一项 0x80 拒并给出项号；不报 `ALPHA_FILL` 时只收不透明；另在能力位已置的设定下核收缩的尺寸与亮度键的上下界）、`Private` 与枚举外值的原因短词，以及入口只许回的三种返回码（`HdHrValue` 的三个值与每个结论的映射）。

DXVA-HD 的绘制换算在第 27 组：blt 状态与一路流状态换成 `OutputState` 与 `StreamState`，与 DXVA2 一侧同一组参数得出的处理状态逐字段相同（目标矩形、背景色、颜色空间字、alpha 填充模式与流号、帧格式、两个矩形、平面 alpha、四项滤镜），YCbCr 背景（8 位视频黑在 16 位上的值）与 DXVA2 的 AYUV16 同一颜色逐字段相同，几何、去隔行与 alpha 填充的计划也相同；blt 状态缺省的背景色不透明（`background[3]` 为 1.0）；输入与输出格式的判据（六种输入、六种输出与其余不受理）。

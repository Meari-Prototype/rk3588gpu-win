# 硬件 MJPEG 解码 MFT 的系统规则、相机管线与厂商做法

本文件写 Media Foundation 对硬件解码 MFT 的规则、MJPEG 在相机管线里的位置、显卡厂商注册 MJPEG 解码 MFT 的做法，以及开发板上的读数。本驱动注册这些值时的取值与字节见 [reference.md](reference.md)。

- 依据来自四处：Win32 Media Foundation 文档（`ext-src\ms-win32-medfound\desktop-src\medfound\`）、Windows 驱动文档的相机页（`ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\`）、Intel 显卡 INF（`ext-src\vendor-gpu-inf\iigd_dch.inf`，版本见同目录 `SOURCE.md`）、Windows SDK 10.0.26100.0 的头文件。
- Media Foundation 不开源。各节的"判定"列取四个词之一：`原文`（资料直接写明）、`推断`（由几处原文或读数推出，同一格写推断链）、`查不到`（写明查过的文件与搜索词）、`实测`（开发板实测，取值见"开发板读数"一节）。
- 引用说明页时去掉了 Markdown 与 HTML 标记。

## 硬件解码 MFT 的规则

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 解码与编码分开 | 一个硬件 MFT 只做一件事；解码功能放在解码 MFT，编码功能放在编码 MFT。缩放与格式转换放在视频处理器类别的另一个 MFT。 | "A hardware MFT should never act as a multi-purpose "transcoder." Instead, put encoding functions into an encoder MFT and decoding functions into a decoder MFT." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\hardware-mfts.md:43] | `原文` |
| 异步处理 | 硬件 MFT 必须用异步处理模型。 | "Hardware MFTs must use the new asynchronous processing model" [参考: ext-src\ms-win32-medfound\desktop-src\medfound\hardware-mfts.md:44] | `原文` |
| 动态格式变化 | 硬件 MFT 必须支持动态格式变化。 | "Hardware MFTs must support dynamic format changes" [参考: ext-src\ms-win32-medfound\desktop-src\medfound\hardware-mfts.md:45] | `原文` |
| 创建时写在自身属性仓的三项 | `MF_TRANSFORM_ASYNC` 为 TRUE；`MFT_ENUM_HARDWARE_URL_Attribute` 存在（拓扑加载器用它判断该 MFT 代表硬件设备）；`MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE` 为 TRUE。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\hardware-mfts.md:55-63] | `原文` |
| 成对的硬件解码器与编码器 | 同一芯片上的解码器与编码器要成对选用时，两者都提供一种自定义媒体类型，并把它放在 `GetOutputAvailableType`、`GetInputAvailableType` 的第一项（`dwTypeIndex` = 0）；与软件组件配合时另给标准格式，排在自定义类型之后。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\hardware-mfts.md:123-132] | `原文` |
| 枚举缺省排除硬件 MFT | `MFTEnumEx` 缺省不列硬件 MFT，调用者要加 `MFT_ENUM_FLAG_HARDWARE`。 | "By default, some types of MFT are excluded from the enumeration, including asynchronous MFTs, hardware MFTs" [参考: ext-src\ms-win32-medfound\desktop-src\medfound\registering-and-enumerating-mfts.md:82] | `原文` |
| 硬件 MFT 注册时的标志 | 注册时同步、异步、硬件三个标志互斥；硬件 MFT 只写 `MFT_ENUM_FLAG_HARDWARE`。说明页在"注册异步 MFT"一节另写 `MFT_ENUM_FLAG_ASYNCMFT`，该节说的是软件异步 MFT。 | [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\ne-mfapi-_mft_enum_flag.md:127] 与 [参考: ext-src\ms-win32-medfound\desktop-src\medfound\asynchronous-mfts.md:222] | `原文`；三个标志互斥时以哪一条为准，取"注册时的标志"一条：电脑上带证书的硬件编码器都以 `0x4` 注册，`0x6` 也能被枚举（[硬件 MFT](../hmft/platform.md)的"系统枚举"一节有读数） |
| 需要输入事件的计数 | 未收到 `MFT_MESSAGE_NOTIFY_START_OF_STREAM` 之前不发 `METransformNeedInput`；在 `MFT_MESSAGE_NOTIFY_END_OF_STREAM` 之后不发。MFT 维护未应答的 `METransformNeedInput` 计数，不对应任何事件的 `ProcessInput` 返回 `MF_E_NOTACCEPTING`。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\asynchronous-mfts.md:91-98] | `原文` |
| 输出事件的对应 | 每有一个输出样本发一个 `METransformHaveOutput`；`ProcessOutput` 只在有该事件时调用，其他时候返回 `E_UNEXPECTED`。异步 MFT 不得从 `ProcessOutput` 返回 `MF_E_TRANSFORM_NEED_MORE_INPUT`。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\asynchronous-mfts.md:101-108] | `原文` |
| 排空、清空与标记 | 排空期间只发 `METransformHaveOutput`，最后发 `METransformDrainComplete`；排空完成后要等下一个 `START_OF_STREAM` 才发需要输入。清空丢弃持有的全部样本，同样要等 `START_OF_STREAM`。排空完成后下一个输出样本带 `MFSampleExtension_Discontinuity`；标记点之前仍发需要输入，标记之后不带不连续标记。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\asynchronous-mfts.md:110-148] | `原文` |
| 解锁前的方法限制 | 客户端未解锁时，除 `GetAttributes`、`GetInputAvailableType`、`GetOutputCurrentType`（仅编码器）、`SetOutputType`（仅编码器）、`GetStreamCount`、`GetStreamIDs` 外，`IMFTransform` 的方法都返回 `MF_E_TRANSFORM_ASYNC_LOCKED`。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\asynchronous-mfts.md:180-187] | `原文` |
| 关闭 | 异步 MFT 必须实现 `IMFShutdown`；`Shutdown` 关掉事件队列，`GetShutdownStatus` 在关闭后返回 `MFSHUTDOWN_COMPLETED`。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\asynchronous-mfts.md:210-216] | `原文` |
| 不连续 | MJPEG 只有帧内压缩，解码器可以忽略输入上的不连续标记。 | "Some encoding schemes use only intra-frame compression, such as DV and MJPEG. These decoders can safely ignore discontinuities." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\basic-mft-processing-model.md:161] | `原文` |
| 设备管理器与 `MF_SA_D3D11_AWARE` | 解码 MFT 在自身属性仓写 `MF_SA_D3D11_AWARE` = TRUE；拓扑加载器据此用 `MFT_MESSAGE_SET_D3D_MANAGER` 把 DXGI 设备管理器交给它，MFT 再用 `OpenDeviceHandle`、`GetVideoService` 取 `ID3D11VideoDevice` 与 `ID3D11VideoContext`，并对设备开多线程保护。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:46-60] | `原文` |
| 解码配置在 `SetInputType` 里找 | 先在设备上枚举解码 profile，找与输入格式相配的一个，再用 `CheckVideoDecoderFormat` 与 `GetVideoDecoderConfig` 找输出格式的配置；`GetOutputAvailableType` 按找到的渲染目标格式给出输出类型，`SetOutputType` 再核对一次。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:60-76] | `原文` |
| 找不到配置时返回的类型错误 | `SetInputType` 与 `SetOutputType` 都返回 `MF_E_UNSUPPORTED_D3D_TYPE`。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:81] | `原文` |
| 找不到配置后的退回 | 拓扑加载器收到 `MF_E_UNSUPPORTED_D3D_TYPE` 后用 NULL 再发一次 `MFT_MESSAGE_SET_D3D_MANAGER`，MFT 释放设备管理器，重新协商类型，此后可以软件解码。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:77-86] | `原文` |
| 输出纹理与样本 | 解码 MFT 自己建输出纹理数组，`BindFlags` 含 `D3D11_BIND_DECODER` 与输出流属性里的 `MF_SA_D3D11_BINDFLAGS`；每个面建一个输出视图与一个样本（`MFCreateDXGISurfaceBuffer`、`MFCreateVideoSampleFromSurface`）；`GetOutputStreamInfo` 置 `MFT_OUTPUT_STREAM_PROVIDES_SAMPLES`。输出纹理层数按 `MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT` 取，说明页给的合理范围是 3～32。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:88-106] | `原文` |
| 每帧的 `TestDevice` | 取到可用面之后，先 `QueryInterface` 取 `IMFTrackedSample`，`SetAllocator` 交一个回调以知道样本何时被释放；`DecoderBeginFrame`、`GetDecoderBuffer`、`SubmitDecoderBuffers`、`DecoderEndFrame` 依次调用。每帧用 `TestDevice` 查设备是否更换；更换时依次关设备句柄、释放旧设备的全部资源、开新句柄、重新协商配置、建新解码器。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:108-133] | `原文` |
| 解码缓冲只取一次 | 一对 `DecoderBeginFrame` 与 `SubmitDecoderBuffers` 之间，每类解码缓冲只取一次；同一类型取两次而不提交会覆盖缓冲里的数据。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:133] | `原文` |
| 系统自带的软件解码器 | Windows 7 起系统自带 `MJPEG Decoder`，用于 AVI 与 MJPEG 媒体类型。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supported-media-formats-in-media-foundation.md:63] | `原文` |
| Source Reader 缺省不用硬件 MFT | Source Reader 与 Sink Writer 缺省不用硬件编解码器，要应用设 `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` 为 TRUE；DXVA 的解码另由 `MF_SOURCE_READER_D3D_MANAGER` 打开。 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\mf-readwrite-enable-hardware-transforms.md:25-37] | `原文` |

对本项目的含义：

- 本 MFT 是异步硬件 MFT：注册写 `0x00000004`（注册值的属性仓另带优先级 0，见"按适配器枚举"一节），运行时的属性仓写 `MF_TRANSFORM_ASYNC`、`MFT_ENUM_HARDWARE_URL_Attribute`、`MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE` 三项，另写 `MF_SA_D3D11_AWARE` 让拓扑在激活前知道它收设备管理器。
- 输出类型只给标准格式 NV12 与 YUY2，不给自定义类型：本驱动没有与之成对的硬件编码 MFT，不自造私有格式，也不做转码专用解码器。
- 硬件不可用或找不到 D3D11 配置时本 MFT 拒收类型（`MF_E_UNSUPPORTED_D3D_TYPE`），不退回软件解码：系统自带的 `MJPEG Decoder` 就是软件解码器，拓扑在拒收后选它。
- 说明页建样本用 `MFCreateVideoSampleFromSurface`（evr.dll），本 MFT 改用 mfplat.dll 的 `MFCreateTrackedSample`：evr.dll 不在通用驱动允许调用的 API 集合里；两者建出的样本都实现 `IMFTrackedSample` [SDK: um\mfidl.h:17879] [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:121-122]，原因与建池步骤见 [design.md](design.md) 的"输出纹理池"一节。
- 解码在调用 `ProcessInput` 的线程上提交，不经 `ProcessOutput`：MJPEG 每帧独立，D3D11 的提交本身是异步的，下游取样本时由同一设备的次序保证完成。说明页写"解码放在 `ProcessOutput` 里"，本项目的做法与之不同，代价是 `ProcessOutput` 只做取样本，不提交解码。

## 按适配器枚举

应用按适配器找硬件解码器的写法是 `MFTEnum2` 带 `MFT_ENUM_ADAPTER_LUID`（说明页的 `FindHWDecoder` 示例 [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftenum2.md:323-345]）。说明页只写了带 LUID 时必须同时给 `MFT_ENUM_FLAG_HARDWARE`（同一文件第 79 行），没有写系统按什么条件把一个硬件 MFT 归到某个适配器、又按什么条件排除。下表的结论来自开发板读数与电脑上的离线实验。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 适配器软件键下的注册归哪个适配器 | 写在 GPU 适配器软件键 `<A>\MediaFoundation\Transforms` 下的硬件 MFT，归这个适配器的 LUID；Microsoft Basic Render Driver 的 LUID 上不列出。 | 开发板实测：同一个 `<A>` 下的两个编码 MFT，`MFTEnum2` 在本驱动的两个 LUID 上各列出两行，Basic Render Driver 上 `count=0`；[MFT 注册](../registration/platform.md)的"注册位置"一节另有测试 MFT 只写在 `<A>` 下的读数 | `实测` |
| 全局注册（`HKCR\MediaFoundation\Transforms`）归哪个适配器 | 按 `MFT_ENUM_HARDWARE_VENDOR_ID_Attribute` 与适配器的 PCI 厂商号对应：`VEN_10DE` 的 MFT 列在三个 NVIDIA 适配器上，不列在 Intel 与 Basic Render Driver 上；不写厂商号、或厂商号与所有适配器都不符时，任何 LUID 上都不列出。 | 电脑实测：NVIDIA 的 MJPEG 解码 MFT 只做全局注册 [参考: ext-src\vendor-gpu-inf\nv_dispig.inf:10131-10141]，`mjpgprobe list` 中它只出现在 NVIDIA 的三个 LUID 上；离线实验的变体见下一段 | `实测` |
| 解码器类别要求优先级属性 | 带 LUID 枚举 `MFT_CATEGORY_VIDEO_DECODER` 时，不列出注册值里没有 `MFT_CODEC_MERIT_Attribute` 的硬件 MFT；优先级取 0、1、8 都列出。编码器类别（`MFT_CATEGORY_VIDEO_ENCODER`）没有这一条：不带优先级的编码 MFT 仍然列出。不带 LUID 的 `MFTEnumEx` 也没有这一条。 | 电脑上的离线实验（见下一段）；开发板读数与之一致：同一个 `<A>` 下，不带优先级的两个编码 MFT 按 LUID 列出，不带优先级的本 MFT 在 `0x4` 与 `0x44` 两组都是 `count=0`，`MFTEnumEx` 两组都列出本 MFT | `实测` |
| 其余属性、类型与标志 | 不影响按适配器枚举：去掉 `MF_SA_D3D11_AWARE`、加 `MF_SA_D3D12_AWARE`、去掉 `MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE`、加友好名属性、`MFTFlags` 写 `0x6`，都不使没有优先级的解码 MFT 被列出；带优先级时，输入类型给 MJPG 或不给都列出。 | 电脑上的离线实验 | `实测` |
| `MFTEnum2` 是否把 `MFT_ENUM_ADAPTER_LUID` 写进返回的激活对象 | 不写。说明页只把它定义为 `MFTEnum2` 的输入，没有写返回的激活对象带这一项；按 LUID 枚举出的激活对象上读不到它。Chromium 因此在枚举之后自己往激活对象上写：按适配器枚举时写所枚举的 LUID，系统只有一个适配器时写那一个。 | "Use this attribute when calling MFTEnum2 to enumerate MFTs associated with a specific adapter." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\mft-enum-adapter-luid.md:11]；开发板实测：三个架构 `mjpgprobe list -activate` 各列出本 MFT 12 行，其中 `MFTEnum2` 10 行（本驱动两个适配器各五组），12 行都是 `luid=absent`；Chromium 的写法 [参考: ext-src\chromium-mf-encode\mf_video_encoder_util.cc:293-298]、[参考: ext-src\chromium-mf-encode\mf_video_encoder_util.cc:379-385] | `原文`、`实测` |
| 优先级 0 能否激活 | 能。注册值的优先级为 0 时 `ActivateObject` 返回 `S_OK`；为 1 或 8 时返回 `0x8000FFFF`（`E_UNEXPECTED`）：没有 OPM 证书的 MFT，`MFGetMFTMerit` 失败，系统按说明页拒绝激活。 | 电脑上的离线实验（本 MFT 的 x64 DLL，`MFGetMFTMerit` 对它返回 `0x8000FFFF`）；"If the value of the MFT_CODEC_MERIT_Attribute attribute does not match the merit value retrieved by MFGetMFTMerit, the IMFActivate::ActivateObject method fails" [参考: ext-src\ms-win32-medfound\desktop-src\medfound\mft-codec-merit-attribute.md:31] | `实测`；优先级 0 不走核验是 `推断`（电脑上 `MFGetMFTMerit` 失败而激活成功） |

离线实验的做法：实验程序用 `RegLoadAppKey` 在进程内装一个私有 hive 文件，在其中写若干个全局注册的解码 MFT 变体，再用 `RegOverridePredefKey` 把本进程的 `HKEY_CLASSES_ROOT` 指到这个 hive，然后对每个 DXGI 适配器运行 `MFTEnum2`。这样做不改本机注册表；本进程的 `HKCR` 被替换之后，NVIDIA 的全局注册消失、Intel 写在适配器软件键下的注册仍然列出，说明枚举确实读了这个 hive。激活一项用 `CoRegisterClassObject` 在进程内登记本 MFT 的类工厂（COM 的类查找不读被替换的 `HKCR`）。变体都以 `VEN_10DE` 为厂商号，让 NVIDIA 适配器按厂商号认领；只有带优先级的变体列在 NVIDIA 的 LUID 上。

对本项目的含义：

- 注册值的属性仓加 `MFT_CODEC_MERIT_Attribute` = 0，本 MFT 因此能被应用按适配器枚举到，并能激活。
- MFT 运行时的属性仓不写优先级：优先级只用于枚举时的筛选与排序，不需要出现在对象自身的属性仓里。
- 优先级 0 是有优先级的 MFT 中最低的一档：加 `MFT_ENUM_FLAG_SORTANDFILTER` 时，本 MFT 排在带证书的 MFT（优先级 7、8）之后，排在没有优先级的 MFT 之前。

待开发板确认的两项风险：

- "优先级 0 不走 OPM 核验"是电脑上读数的推断：电脑上 `MFGetMFTMerit` 对本 MFT 失败，而优先级 0 的注册仍能激活，由此推断系统对优先级 0 不做核验 [推断]。说明页没有写优先级 0 的处理。开发板上以判据第 1、2 步的 `activate hr=0x00000000` 与 `-enum` 的激活结果确认。
- 带优先级之后，按 `MFT_ENUM_FLAG_SORTANDFILTER` 枚举时本 MFT 排在不带优先级的解码器之前，其中包括系统自带的软件解码器 `MJPEG Decoder MFT`（枚举标志同时含软件一类时）[推断]。按排序取第一项的组件（例如相机管线在源处解码 MJPEG 时，见"相机管线"一节）可能因此默认选到本 MFT，而不是原来的软件解码器。开发板判据第 1 步记下 `MFTEnumEx` `0x44` 一组里各项的 `idx` 次序，第 5、6 步记下 Source Reader 与摄像头路径选中的解码器（`SOURCEREADER decoder=`、`CAMERA decoder=`），据此确认 [testing.md](testing.md)。

## 相机管线

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 系统在管线里解码 MJPEG | UVC 摄像头用 MJPEG 压缩传输；管线在源处（UVC 驱动之后、DMFT 链之前）解码，把 MJPEG 媒体类型替换为未压缩类型，其余组件看不到 MJPEG 类型。 | "This feature resolves these issues by handling decoding of MJPEG samples in the OS pipeline." [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\mjpeg-at-source-autodecode-for-uvc.md:10]；"the pipeline autodecodes MJPEG MediaTypes at source, which is after the UVC driver and before the DMFT chain"（同一文件第 16 行） | `原文` |
| 替换成哪两种类型 | 可选 NV12（4:2:0 半平面）或 YUY2（4:2:2 交错）；由相机 INF 或 MSOS 描述符的 `MJPGTranslationSubType` 选定。 | [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\mjpeg-at-source-autodecode-for-uvc.md:20-21]、第 86～88 行 | `原文` |
| 插入的解码组件是不是硬件 MFT | 说明页没有写系统插入的 MJPEG 解码 DMFT 是硬件 MFT 还是软件 MFT。 | 查过该页全文与 `hardware-mfts.md`、`mf-capture-engine-disable-hardware-transforms.md`；搜索词 `MJPGTranslationSubType`、`hardware MFT`、`DMFT` | `查不到` |
| 本 MFT 在相机管线里的位置 | 相机管线插入的是 DMFT；本 MFT 是进程内 COM 服务器，注册在 `MFT_CATEGORY_VIDEO_DECODER`，由 `MFTEnumEx` 或 `MFTEnum2` 枚举激活。它是否被相机管线选中，取于系统插入的组件怎样枚举解码器。 | 见上一行 | `推断`；开发板上没有 MJPEG 摄像头，无法实测 |

对本项目的含义：

- 相机管线用 UVC 的 MJPEG 流时，解码由系统插入的 DMFT 完成。本 MFT 的价值在两条路径：需要硬件解码时由应用的枚举选中它；相机管线插入的组件若按硬件 MFT 枚举，也能选中它。
- 开发板上没有 MJPEG 摄像头（见"开发板读数"一节），相机管线的实测留待应用验证。

## 厂商做法

Intel 显卡 INF 的 MJPEG 解码 MFT 写在 `[Mfx_mft_mjpgvd_64_AddReg]` 与 `[Mfx_mft_mjpgvd_32_AddReg]` 两节 [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1883-1921]。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 类别与类型 | 注册在 `MFT_CATEGORY_VIDEO_DECODER` 下；`InputTypes` 只有 MJPG（32 字节）；`OutputTypes` 依次是 YUY2、一个私有的 NV12 变体 `{3231564E-3961-42AE-BA67-FF47CCC13EED}`、NV12（96 字节）。 | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1908-1909] | `原文` |
| 注册标志 | `MFTFlags` 写 `0x00000006`（异步加硬件）。 | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1911] | `原文` |
| 属性仓 | 5 项：URL 是一个 GUID 字符串 `AA243E5D-2F73-48c7-97F7-F6FA17651651`、厂商号 `VEN_8086`、`MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE` = 1、`MFT_CODEC_MERIT_Attribute` = 7、`MF_TRANSFORM_ASYNC` = 1；序列化后 260 字节。 | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1910] | `原文` |
| 私有 NV12 变体的用途 | 是成对硬件 MFT 的私有连接格式：成对的解码器与编码器各自把它放在类型列表的第一项，与软件组件配合时另给标准格式。 | 见"成对的硬件解码器与编码器"一行 | `推断` |
| COM 类键写两遍 | `HKR` 一节写 `Classes\CLSID` 与 `MediaFoundation\Transforms`，`HKCR` 一节写 `CLSID` 与 `MediaFoundation\Transforms`；两节的 `InprocServer32` 缺省值依次用 `REG_SZ` 与 `REG_EXPAND_SZ`。 | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1904-1917] | `原文` |
| 32 位视图的写法 | 在 `HKR` 下写 `Classes\WOW6432Node\CLSID\…` 与 `WOW6432Node\MediaFoundation\Transforms\…`，在 `HKCR` 下写 `WOW6432Node\CLSID\…` 与 `WOW6432Node\MediaFoundation\Transforms\…`；注册名是 32 位实体 `mfx_mft_mjpgvd_32.dll`。 | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1884-1890] | `原文` |
| `CLSID` 键的缺省值 | 写成友好名（`HKR,Classes\CLSID\{…},,,"Intel® Hardware M-JPEG Decoder MFT"`）。 | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1904] | `原文`；本项目不写这个值，与两个编码 MFT 的片段相同：COM 类的激活只用到 `InprocServer32` 与 `ThreadingModel` [推断] |

对本项目的含义：

- 类别与输入类型照 Intel；输出类型按硬件能直接输出的范围改成 NV12、YUY2，不写私有变体，NV12 在前。
- 注册标志写 `0x00000004`，不写 `0x00000006`：注册时三个标志互斥。运行时的属性仓仍写 `MF_TRANSFORM_ASYNC` = 1。
- 注册值的优先级写 0，不照 Intel 写 7：没有 PVP-OPM 证书时写 0 以外的值会让 `ActivateObject` 失败（[硬件 MFT](../hmft/platform.md)的"激活与优先级核验"一节）；不写又会让按适配器的枚举排除本 MFT（见"按适配器枚举"一节）。另写 `MF_SA_D3D11_AWARE` = 1，Intel 的 MJPEG 解码 MFT 不写这一项。
- NVIDIA 的 MJPEG 解码 MFT 只做全局注册，属性仓 5 项：URL 与友好名都是 `NVIDIA MJPEG Video Decoder MFT`、厂商号 `VEN_10DE`、`MFT_CODEC_MERIT_Attribute` = 8、`MF_TRANSFORM_ASYNC` = 1；`MFTFlags` 写 `0x4` [参考: ext-src\vendor-gpu-inf\nv_dispig.inf:10131-10141]。两家都带优先级。
- 32 位视图的位置照 Intel；驱动包只用 `HKR` 两节，`HKCR` 两节只作对照。

## 开发板读数

开发板（ARM64）上的读数用 `vdecprobe.exe -d3d11mfjpeg` 取得，取内核开关 `VideoJpeg` 为 0 与 1 两种状态。

| 项 | 取值 |
|---|---|
| 设备报告的解码 profile | `VideoJpeg` = 0 时 0 个；= 1 时 6 个（`this device reports 6 of the 6 MJPEG/JPEG decoder profiles`） |
| 系统枚举到的解码 MFT | 1 个：`[0] "MJPEG Decoder MFT" hardware=0 flags=0x00000001 clsid={CB17E772-E1CC-4633-8450-5617AF577905}` |
| 系统解码器接受 D3D11 设备管理器 | `VideoJpeg` = 0 时拒收（`MFT_MESSAGE_SET_D3D_MANAGER hr=0x80004001`，`E_NOTIMPL`）；= 1 时接受（`mf_mjpeg_d3d11: ... d3d11aware=1 manager=accepted ... output=NV12 ... JpgDone 78->79 (delta 1)`） |
| 系统解码器是否用上 rkjpegd | `VideoJpeg` = 1 时 `JpgDone` 增量 1，程序另写一行 `system MJPEG decoder used rkjpegd (JpgDone delta 1)`；`VideoJpeg` = 0 时增量为 0 |
| 解码质量 | 系统解码器的输出与 WIC 比对：亮度 PSNR 66.40 dB、色度 70.50 dB |
| WIC 的解码计数 | `wic_jpeg` 为 `JpgDone delta 0`：WIC 在 CPU 上解码 |
| 结论行 | `RESULT pass=5 fail=0 exit=0`；`mf JpgDone delta=1, wic JpgDone delta=0` |
| 开发板上的相机 | `pnputil /enum-devices /class Camera` 只有 `ACPI\RKCP3008\0`（`ROCK 5T HDMI Input`）；`/class Image` 为 `No devices were found on the system.`。没有 UVC/MJPEG 摄像头 |

判读：

- `VideoJpeg` = 1 时系统自带的 MJPEG 解码器接受设备管理器，并经本驱动的 D3D11 解码 profile 用上了 rkjpegd；WIC 仍在 CPU 上解码。
- 因此本 MFT 的价值在硬件 MFT 的选择路径与相机管线，不在"系统解码器能不能用硬件"这一点上：系统解码器已经走了硬件路径，但它的枚举结果里 `hardware=0`。只带 `MFT_ENUM_FLAG_HARDWARE` 的枚举报不出 `hardware=0` 的变换，依据是"枚举缺省排除硬件 MFT"一行与读数 [推断]。
- 两种读数都不改变本 MFT 的设计：`VideoJpeg` = 0 时本 MFT 找不到解码配置，按规则返回 `MF_E_UNSUPPORTED_D3D_TYPE`，拓扑退回系统的软件解码器。

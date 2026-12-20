# Windows 视频采集与录音设备的接口

本文件记录 Windows 对视频采集设备与录音设备驱动的要求：AVStream 小端口驱动的结构与 DMA、设备接口类别与 INF、Frame Server 与相机应用、媒体类型、采集中的格式变化、OBS 的用法、录音端点的三种实现途径，以及 ARM64 内核中使用 NEON 的规则。

- 文档号：`EXT-WCAP`。
- 使用这些事实的模块：[Windows 采集接口](../../hdmi-rx/capture/avstream/README.md)（`HRX-CAP-AVS`）、[帧写入与缓冲](../../hdmi-rx/capture/frame-dma/README.md)（`HRX-CAP-FDMA`）、[输入音频](../../hdmi-rx/capture/audio/README.md)（`HRX-CAP-AUD`）。本项目的做法写在各模块的文档里，本文件不写。

## 依据的来源

下表的外部参考源码路径以工作区上级目录为根，全部只读。`[SDK: …]` 的行号对应 Windows SDK 10.0.26100.1 与 WDK 10.0.26100.6584，头文件在 WDK NuGet 包目录（`%RK3588GPU_NUGET_ROOT%`）下。

| 简称 | 内容 | 本地路径 | 版本 | 许可证 |
|---|---|---|---|---|
| 驱动示例 | `avstream/`（`avshws`、`avscamera`、`avssamp`）、`audio/simpleaudiosample`、`audio/sysvad`、`audio/Acx` | `ext-src/windows-driver-samples-stream/` | `microsoft/Windows-driver-samples` 主分支 | MS-PL |
| 驱动文档 | `windows-driver-docs-pr/` 下的 `stream`、`audio`、`install`、`kernel` | `ext-src/windows-driver-docs-stream/` | `MicrosoftDocs/windows-driver-docs` 主分支 | 文档 CC BY 4.0，代码 MIT |
| OBS 采集库 | `libdshowcapture` | `ext-src/libdshowcapture/` | 主分支 | LGPL-2.1 或更高版本，仅阅读 |
| OBS 插件 | `obs-studio` 的 `plugins/win-dshow` | `ext-src/obs-studio-win-dshow/` | 主分支 | GPL-2.0 或更高版本，仅阅读 |
| 社区音频驱动 | `csaudiork3x`、`pl330dma`、`rk3xi2sbus` | `audio/Rockchip-Windows-Drivers/` | 见 [Rockchip Windows 社区驱动与固件 ACPI](../rockchip-windows-drivers/README.md) | 见该文件 |

## AVStream 小端口驱动

### 结构

- AVStream：Windows 内核流（`ks.sys`）提供的小端口驱动框架。小端口驱动在 `DriverEntry` 中把 `KSDEVICE_DESCRIPTOR` 交给 `KsInitializeDriver` [SDK: shared/ks.h:5207][参考: ext-src/windows-driver-samples-stream/avstream/avshws/device.cpp:874-880]。
- `KSDEVICE_DESCRIPTOR` 含设备分派表（AddDevice、Start、Stop 等）与静态过滤器表 [SDK: shared/ks.h:3629-3651]。`avshws` 不用静态表，在 PnP Start 时持设备锁调用 `KsCreateFilterFactory` 建过滤器工厂，引用串为 `GLOBAL` [参考: ext-src/windows-driver-samples-stream/avstream/avshws/device.cpp:286-299]。
- 在 PostStart 之后才建过滤器工厂时，还要调用 `KsFilterFactorySetDeviceClassesState` 启用设备接口 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nf-ks-kscreatefilterfactory]。
- `KSFILTER_DESCRIPTOR` 含分派表、自动化表（属性、方法、事件）、引脚表、类别 GUID 表、节点与连接表 [SDK: shared/ks.h:3653-3684]。
- `KSPIN_DESCRIPTOR_EX` 含分派表、自动化表、数据范围、数据流方向、引脚类别与名称、标志、实例数、分配器帧描述、交集处理函数 [SDK: shared/ks.h:3726-3760]。
- `avshws` 的采集引脚：输出方向，类别 `PIN_CATEGORY_CAPTURE`，名称 `PINNAME_VIDEO_CAPTURE`，标志 `KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY`，实例数 1 [参考: ext-src/windows-driver-samples-stream/avstream/avshws/filter.cpp:129-157]。处理函数挂在引脚上，即"以引脚为中心"的处理方式 [参考: ext-src/windows-driver-samples-stream/avstream/avshws/filter.cpp:166-200][参考: ext-src/windows-driver-samples-stream/avstream/avshws/capture.cpp:1623-1635]。

### DMA 与帧缓冲

- 包式 DMA：引脚设 `KSPIN_FLAG_GENERATE_MAPPINGS`，启动时 `IoGetDmaAdapter` 后经 `KsDeviceRegisterAdapterObject` 注册适配器，AVStream 为每帧生成物理地址映射。该标志仅用于支持分散与聚集的总线主控设备 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/packet-based-dma-in-avstream.md:23-35]。64 位驱动改用 `IKsDeviceFunctions::RegisterAdapterObjectEx` [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/supporting-dma-in-64-bit-avstream-drivers.md:23-75]。
- 共享缓冲区 DMA：不设 `KSPIN_FLAG_GENERATE_MAPPINGS`，不向 AVStream 注册适配器，驱动自行实现缓冲与复制 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/common-buffer-dma-in-avstream.md:25]。流程：DPC 中调用 `KsPinAttemptProcessing`；处理函数取领先边沿（leading edge）的流指针，把帧复制到它的数据区，设标志与时间戳，再以弹出方式解锁 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/common-buffer-dma-in-avstream.md:31-58]。
- 帧缓冲由分配器分配，大小来自引脚的 `AllocatorFraming`。分配器由图管理器选择；用户态客户端（ksproxy、Frame Server）连接时，驱动无法指定使用自己的分配器 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/avstream-allocators.md:22-50]。
- `KSALLOCATOR_FRAMING_EX` 的需求标志中没有"物理连续"或"地址上限" [SDK: shared/ks.h:1663-1695]。因此客户端提供的帧缓冲不能保证物理连续，也不能保证在 4 GB 以下 [推断]。
- 64 位系统上 32 位寻址的设备，同时锁定的帧越多，越容易因低端内存的缓冲耗尽而锁定失败 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/supporting-dma-in-64-bit-avstream-drivers.md:79]。
- `avshws` 的现行代码不使用 `KSPIN_FLAG_GENERATE_MAPPINGS`，以定时器 DPC 模拟中断，在模拟的中断里按行复制并遵守客户端给出的行跨度 `KS_FRAME_INFO.lSurfacePitch` [参考: ext-src/windows-driver-samples-stream/avstream/avshws/hwsim.cpp:93-105][参考: ext-src/windows-driver-samples-stream/avstream/avshws/hwsim.cpp:664-686]。它的 README 中关于分散与聚集 DMA 的描述与代码不符 [参考: ext-src/windows-driver-samples-stream/avstream/avshws/README.md:51]。
- `avshws` 的帧描述：非分页内核内存，2 帧；引脚创建时把帧大小改为图像大小；流头大小为 `KSSTREAM_HEADER` 加 `KS_FRAME_INFO` [参考: ext-src/windows-driver-samples-stream/avstream/avshws/capture.cpp:171-226][参考: ext-src/windows-driver-samples-stream/avstream/avshws/capture.cpp:1643-1652]。
- 帧完成时释放克隆的流指针，再调用 `KsPinAttemptProcessing` [参考: ext-src/windows-driver-samples-stream/avstream/avshws/capture.cpp:1305-1445]。

### 示例

| 示例 | 内容 | 依据 |
|---|---|---|
| `avshws` | 模拟硬件的采集卡：一个采集引脚，RGB24 与 YUY2 两种 320×240 的数据范围 | [参考: ext-src/windows-driver-samples-stream/avstream/avshws/capture.cpp:1462-1620] |
| `avscamera` | 模拟相机：采集、预览、拍照三个引脚；NV12、YUY2、RGB24、RGB32；另含设备附带的媒体变换（DMFT）；README 写明装好后出现在相机应用中，支持 ARM | [参考: ext-src/windows-driver-samples-stream/avstream/avscamera/README.md:13-22][参考: ext-src/windows-driver-samples-stream/avstream/avscamera/sys/formats.h:25-100] |
| `avssamp` | 以过滤器为中心，带一个音频引脚 | [参考: ext-src/windows-driver-samples-stream/avstream/avssamp/Filter.cpp:754-755] |

- 帧率的写法：数据范围中 `MinFrameInterval`、`MaxFrameInterval` 与 `AvgTimePerFrame`，单位 100 ns [参考: ext-src/windows-driver-samples-stream/avstream/avshws/capture.cpp:1507-1521]。离散帧率表可经 `KSPROPERTY_VIDEOCONTROL_FRAME_RATES` 给出 [SDK: shared/ksmedia.h:7620-7668]。
- 社区实现：NXP i.MX 的 Windows 板级支持包有以 ACPI 枚举的 AVStream 相机驱动，许可证 MS-PL [网页: https://github.com/mpacuszka/nxp-bsp-1.5.1/tree/main/imx-windows-iot/driver/camera]。未下载，未逐文件核对。

## 设备接口类别与 INF

| 类别 | 用途 | 依据 |
|---|---|---|
| `KSCATEGORY_VIDEO_CAMERA` | Frame Server 与相机应用枚举彩色相机 | [SDK: shared/ks.h:799-802][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/frame-server-custom-media-source.md:84] |
| `KSCATEGORY_VIDEO` | DirectShow 应用枚举 | [SDK: shared/ksmedia.h:599-602][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/frame-server-custom-media-source.md:87] |
| `KSCATEGORY_CAPTURE` | 同上 | [SDK: shared/ks.h:794-797] |
| `KSCATEGORY_SENSOR_CAMERA` | 仅红外或深度的相机 | [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/uvc-camera-implementation-guide.md:28] |

- 同时注册前三个类别时，UWP 与非 UWP 应用都能发现该相机 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/frame-server-custom-media-source.md:216]。`avshws` 的过滤器注册这三个类别 [参考: ext-src/windows-driver-samples-stream/avstream/avshws/filter.cpp:117-121]。
- INF 的安装类：自 Windows 10 1709 起，通用相机驱动写 `Class=Camera`、`ClassGuid={ca3e7ab9-b4c3-4ae6-8251-579ef933890f}` [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/camera-driver-inf-file-class-setting.md:10-24]。`avshws` 与 `avscamera` 都这样写 [参考: ext-src/windows-driver-samples-stream/avstream/avshws/avshws.inx:22-23]。
- INF 的安装节包含 `ks.inf` 与 `kscaptur.inf`，`Needs=KS.Registration, KSCAPTUR.Registration.NT`；每个类别 `AddInterface` 一次，引用串与 `KsCreateFilterFactory` 的引用串一致；接口键写 ksproxy 的 `CLSID` `{17CCA71B-ECD7-11D0-B908-00A0C9223196}` 与 `FriendlyName` [参考: ext-src/windows-driver-samples-stream/avstream/avshws/avshws.inx:48-71][参考: ext-src/windows-driver-samples-stream/avstream/avshws/avshws.inx:93-96]。`avshws.inx` 为 UTF-16 编码。

## Frame Server 与相机应用

- 没有查到 Frame Server 强制要求的 KS 属性集。相机配置文件、设备附带的媒体变换、传感器组都可以不提供 [参考: ext-src/windows-driver-samples-stream/avstream/avscamera/sys/avscamera.inx:70-118][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/camera-profile-v2-sensor-group-generation.md:10]。
- 发布相机配置文件的设备必须在过滤器描述中设 `KSFILTER_FLAG_PRIORITIZE_REFERENCEGUID` [SDK: shared/ks.h:3666-3669]。
- "相机设置"页仅在驱动支持对应属性时显示亮度、对比度等调节项；都不支持时不显示该区 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/camera-settings-page.md:86-95]。
- 隐私属性 `KSPROPERTY_CAMERACONTROL_PRIVACY` 为可选 [SDK: shared/ksmedia.h:5812]。
- 自 Windows 10 1607 起，DirectShow 应用可以经 Frame Server 与其他应用共用同一台相机（DShow Bridge），开关为 `EnableDshowRedirection` [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/dshow-bridge-implementation-guidance-for-usb-video-class-devices.md:16-41]。文档仅写了 UVC 设备的设置方法。

## 媒体类型

| 格式 | Media Foundation | DirectShow | MF 视频处理器的输入 | OBS | 依据 |
|---|---|---|---|---|---|
| NV12 | 有 | 有 | 是 | 首选 | [SDK: um/mfapi.h:2180-2240][SDK: shared/uuids.h:395-396] |
| YUY2 | 有 | 有 | 是 | 次选 | [SDK: shared/uuids.h:152-153] |
| RGB32 | 有 | 有 | 是 | 末选 | [SDK: shared/uuids.h:245-250] |
| RGB24 | 有 | 有 | 是 | 经转换后使用 | 同上 |
| NV16 | 无 | 无 | 否 | 不可用 | `mfapi.h` 与 `uuids.h` 全文无 NV16 |
| NV24 | 无 | 有（`MEDIASUBTYPE_NV24`） | 否 | 不可用 | [SDK: shared/uuids.h:438-439] |

- MF 视频处理器的输入与输出格式表 [网页: https://learn.microsoft.com/en-us/windows/win32/medfound/video-processor-mft]。OBS 一列见下文"OBS"一节。
- 相机管线推荐输出 NV12，其次 YUY2，不推荐 MJPEG 与 RGB [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/dmft-design.md:152]。许多旧 DirectShow 应用假定设备有 YUY2 或 MJPG [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/frame-server-custom-media-source.md:221]。系统 UVC 驱动支持的未压缩格式是 YUY2 与 NV12 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/usb-video-class-driver-overview.md:63]。
- KS 头文件中没有 `KSDATAFORMAT_SUBTYPE_NV12` 等定义，`avscamera` 按 FOURCC GUID 自行定义 [参考: ext-src/windows-driver-samples-stream/avstream/avscamera/sys/CameraSimulatorCommon.h:56-77]。
- 方向：未压缩 RGB 的 `biHeight` 为正表示自下而上，为负表示自上而下；YUV 一律自上而下，`biHeight` 写正数 [网页: https://learn.microsoft.com/en-us/windows/win32/directshow/top-down-vs--bottom-up-dibs]。`MF_MT_DEFAULT_STRIDE` 为正表示自上而下 [网页: https://learn.microsoft.com/en-us/windows/win32/medfound/mf-mt-default-stride-attribute]。
- MediaCapture（相机应用使用）准备管线时加载所需的视频处理器 [网页: https://learn.microsoft.com/en-us/windows/win32/api/mfcaptureengine/nn-mfcaptureengine-imfcapturesink]。DirectShow 的颜色空间转换器仅在 RGB 格式之间转换 [网页: https://learn.microsoft.com/en-us/windows/win32/directshow/color-space-converter-filter]。

## 采集中的格式变化与信号状态

- `KSSTREAM_HEADER_OPTIONSF_TYPECHANGED`（`0x8`）：流头的数据区是新的 `KSDATAFORMAT`，仅对事先协商过动态格式变化的流有效 [SDK: shared/ks.h:2051][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/ns-ks-ksstream_header]。本地文档仅在 Stream Class 与 DVD 解码器的场景下描述它 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/stream-changes.md:34-38]。
- `KSEVENT_DYNAMIC_FORMAT_CHANGE` 用于 AVStream 硬件编解码器，由硬件 MFT 停止输出引脚、重新查询数据范围后再运行；无法处理格式变化的驱动应返回流错误 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/supporting-dynamic-format-changes-in-avstream-codecs.md:16-42]。
- Frame Server 与 ksproxy 是否支持采集引脚的动态格式变化：未查到。搜索过本地文档的 `TYPECHANGED`、`DynamicFormatChange` 与网页。
- 信号锁定状态的现成属性：`PROPSETID_VIDCAP_VIDEODECODER` 的 `KSPROPERTY_VIDEODECODER_STATUS` 与 `STATUS2`（字段 `SignalLocked`），能力位 `KS_VIDEODECODER_FLAGS_CAN_INDICATE_LOCKED`，变化事件 `KSEVENT_VIDEODECODER_CHANGED` [SDK: shared/ksmedia.h:5720-5773]。
- 商用采集卡无信号时显示"No Signal"画面或色条，厂商建议把采集软件的分辨率与色彩格式设为与输入一致 [网页: https://magewell.com/kb/gen-1?page=2]。厂商驱动处理格式变化的方式未查到公开资料。

## OBS

- "视频采集设备"源经 DirectShow 工作（`dshow_input`），不用 Media Foundation [参考: ext-src/obs-studio-win-dshow/plugins/win-dshow/win-dshow.cpp:2076-2093][参考: ext-src/libdshowcapture/CMakeLists.txt:85-88]。
- 枚举 `CLSID_VideoInputDeviceCategory`，读 `FriendlyName`（必需）与 `DevicePath`；设备须有 `MEDIATYPE_Video` 加 `PIN_CATEGORY_CAPTURE` 的输出引脚 [参考: ext-src/libdshowcapture/source/dshow-enum.cpp:444-486][参考: ext-src/libdshowcapture/source/dshowcapture.cpp:242-252]。
- 保存的设备标识为"友好名:设备路径"，重新打开时两者都须一致 [参考: ext-src/obs-studio-win-dshow/plugins/win-dshow/win-dshow.cpp:1555-1572]。
- 仅处理 `FORMAT_VideoInfo`，跳过 `FORMAT_VideoInfo2` [参考: ext-src/libdshowcapture/source/dshow-enum.cpp:196-201]。
- 格式评分（小者优先）：NV12、I420 一类为 0，YUY2 一类为 5，MJPEG 为 10，RGB 为 15 [参考: ext-src/libdshowcapture/source/dshow-enum.cpp:179-189]。RGB24 与 RGB32 都按 XRGB 处理，RGB24 经插入的转换器变成 RGB32；格式表中没有 NV16 与 NV24 [参考: ext-src/libdshowcapture/source/dshow-formats.cpp:206-330][参考: ext-src/libdshowcapture/source/device.cpp:349-351]。
- RGB 的方向按引脚媒体类型中 `biHeight` 的符号判断 [参考: ext-src/obs-studio-win-dshow/plugins/win-dshow/win-dshow.cpp:560-566]。行跨度按紧密排列计算，不读跨度字段 [参考: ext-src/obs-studio-win-dshow/plugins/win-dshow/win-dshow.cpp:568-612]。
- 媒体类型变化：接受子类型相同的分辨率变化，拒绝子类型变化；不处理 DirectShow 的事件，没有设备断开与重新出现的处理 [参考: ext-src/libdshowcapture/source/capture-filter.cpp:325-340][参考: ext-src/libdshowcapture/source/dshow-base.cpp:38-77][参考: ext-src/obs-studio-win-dshow/plugins/win-dshow/win-dshow.cpp:23-27]。
- 音频：OBS 先找同一视频过滤器上 `MEDIATYPE_Audio` 加 `PIN_CATEGORY_CAPTURE` 的引脚，有则自动使用 [参考: ext-src/libdshowcapture/source/dshowcapture.cpp:257-259]。没有时，仅对 USB VID 与 PCI VEN 白名单里的设备匹配独立的音频设备；ACPI 设备不在白名单内 [参考: ext-src/libdshowcapture/source/dshow-base.cpp:682-763]。OBS 缺省请求 16 位音频 [参考: ext-src/libdshowcapture/source/device.cpp:213-235]。

## 会议软件

- Teams 与 Zoom 选择相机格式与配对麦克风的规则：未查到公开资料。
- Chromium 优先用 Media Foundation 枚举相机，MF 设备没有格式时回退到 DirectShow [网页: https://chromium.googlesource.com/chromium/src.git/+/3772661191b045df5ed2df7aa6fde0a787967fae]。

## 录音端点的三种途径

- 系统"声音"设置与会议软件使用的录音设备由音频端点生成器（AudioEndpointBuilder）枚举，它仅监视 `KSCATEGORY_AUDIO` 的接口 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/audio-endpoint-builder-algorithm.md:18]。

| 途径 | 事实 | 依据 |
|---|---|---|
| PortCls 的 WaveRT 小端口驱动 | 社区 `csaudiork3x` 与示例 `simpleaudiosample`、`sysvad` 采用此途径 | [参考: ext-src/windows-driver-samples-stream/audio/simpleaudiosample/README.md:3-5] |
| AVStream 音频过滤器 | `usbaudio.sys` 是 AVStream 小端口驱动；微软说明写 AVStream 音频驱动比 PortCls 难，但适合音视频一体的设备 | [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/usb-audio-class-system-driver--usbaudio-sys-.md:10][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/custom-audio-drivers.md:23-27] |
| ACX（基于 KMDF 的音频类扩展） | ACX 1.1 的最低系统为 Windows 10 2004、KMDF 1.31；WDK 26100 带 ARM64 的 `acxstub.lib`；示例 `AudioCodec` 的录音电路用 `AcxRtStreamCreate` | [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/acx-version-overview.md:23-29][参考: ext-src/windows-driver-samples-stream/audio/Acx/Samples/Common/CaptureCircuit.cpp:736-754] |

- `avssamp` 的音视频过滤器只注册 `KSCATEGORY_VIDEO` 与 `KSCATEGORY_CAPTURE` [参考: ext-src/windows-driver-samples-stream/avstream/avssamp/Filter.cpp:754-755]。因此只放在视频过滤器上的音频引脚不会成为系统录音设备，仅 DirectShow 应用可见 [推断]。
- 容器 ID：音频端点生成器用自己的算法求端点的容器 ID [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/audio-endpoint-container-id.md:12-16]。板载的 ACPI 设备都归入计算机自身的容器，因此容器 ID 无法把视频与音频配成一对 [推断，依据 ext-src/windows-driver-docs-stream/windows-driver-docs-pr/install/using-acpi-for-device-container-grouping.md:21]。相机应用是否按容器自动选麦克风：未查到。

### 社区驱动用于 HDMI 输入音频时的限制

| 项 | 事实 | 依据 |
|---|---|---|
| 录音端点 | `csaudiork3x` 仅在拓扑为 `"i2s-jack"` 时安装录音端点（麦克风）；拓扑只有 `"i2s-jack"`、`"hdmi"`、`"dp"` 三种 | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Main/adapter.cpp:606-613][参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/hw.h:79-81] |
| 时钟主从 | 写死为主模式；从模式的位定义存在但未使用 | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/hw.cpp:167][参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/rk3x.h:90-93] |
| 采样率 | 仅 48 kHz | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Filters/micarraywavtable.h:21-58] |
| 接收数据通路 | 存在：用 `rockchip,rx` 的 DMA 请求号与 `I2S_RXDR` | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/hw.cpp:280-292] |
| DMA 缓冲 | 物理连续、4 GB 以下 | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Main/minwavertstream.cpp:312-318] |
| `pl330dma` 的通道号 | `GetChannel(Idx)` 仅在 `Idx` 小于控制器的通道数时返回通道，且以同一个编号作为外设请求号 | [参考: audio/Rockchip-Windows-Drivers/drivers/dma/pl330dma/threads.c:94-108][参考: audio/Rockchip-Windows-Drivers/drivers/dma/pl330dma/insn.c:287] |
| PL330 的通道数 | 最多 8 个通道、32 个外设请求 | [参考: audio/Rockchip-Windows-Drivers/drivers/dma/pl330dma/pl330.h:3-5] |

- 由最后两行：I2S7 的外设请求号是 21，`pl330dma` 现在无法为它分配通道 [推断]。
- `csaudiork3x` 的许可证未声明，见 [Rockchip Windows 社区驱动与固件 ACPI](../rockchip-windows-drivers/README.md#复用与许可证)。

## ARM64 内核中使用 NEON

- 微软文档写明：ARM64 与 AMD64 相同，内核驱动使用浮点之前无需先保存浮点状态；需要移植到 x86 的代码仍须保存 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/using-floating-point-or-mmx-in-a-wdm-driver.md:32]。
- WDK 的 ARM64 分支中，`KeSaveFloatingPointState` 与 `KeRestoreFloatingPointState` 是直接返回成功的内联函数 [SDK: km/wdm.h:22234-22264]。

## 术语

| 术语 | 定义 |
|---|---|
| AVStream | Windows 内核流（`ks.sys`）的小端口驱动框架，用于视频与音频的流设备 |
| 过滤器、引脚 | AVStream 的对象：过滤器代表一个设备功能，引脚是它的数据流端点 |
| 数据范围 | 引脚声明的可接受格式，例如 `KS_DATARANGE_VIDEO` |
| Frame Server | Windows 相机服务，Media Foundation 与相机应用经它访问相机 |
| ksproxy | DirectShow 与 AVStream 驱动之间的代理过滤器 |
| DMFT | 设备附带的媒体变换，在 Frame Server 中处理相机的帧 |
| WaveRT | PortCls 的循环缓冲区音频流模型 |
| ACX | 基于 KMDF 的音频类扩展 |
| 音频端点生成器 | Windows 服务 AudioEndpointBuilder，为音频驱动的接口生成播放与录音端点 |

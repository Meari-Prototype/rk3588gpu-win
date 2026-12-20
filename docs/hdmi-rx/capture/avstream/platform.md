# Windows 采集接口的系统规则

本文件汇总本模块用到的 AVStream、相机框架与应用的规则。完整的事实与出处在 [Windows 视频采集与录音设备的接口](../../../external/windows-capture/README.md)（`EXT-WCAP`），本文件只写结论并链接到出处；仅本模块用到的接口另标头文件行号。

## AVStream

| 规则 | 本模块的用法 | 出处 |
|---|---|---|
| 小端口驱动以 `KsInitializeDriver` 注册设备描述；`avshws` 在 PnP Start 时建过滤器工厂，引用串 `GLOBAL` | 骨架与生命周期 | [结构](../../../external/windows-capture/README.md#结构) |
| PostStart 之后建过滤器工厂时，要调用 `KsFilterFactorySetDeviceClassesState` 启用接口 | 过滤器工厂在 `Start` 中建立 | 同上 |
| 以引脚为中心的处理方式；采集引脚为输出、`PIN_CATEGORY_CAPTURE`、`PINNAME_VIDEO_CAPTURE` | 引脚描述 | 同上 |
| 共享缓冲区方式：DPC 调用 `KsPinAttemptProcessing`，处理函数复制到领先边沿 | 处理函数的流程 | [DMA 与帧缓冲](../../../external/windows-capture/README.md#DMA%20与帧缓冲) |
| `avshws` 按客户端给出的 `KS_FRAME_INFO.lSurfacePitch` 写入 | 输出行跨度 | 同上 |
| 帧率以 100 ns 为单位的 `MinFrameInterval`、`MaxFrameInterval`、`AvgTimePerFrame` 表示 | 数据范围 | [示例](../../../external/windows-capture/README.md#示例) |
| `KsCreateFilterFactory`、`KsFilterFactoryUpdateCacheData`、`KsFilterFactorySetDeviceClassesState` 的声明 | 建工厂与更新数据范围 | [SDK: shared/ks.h:5317-5365] |
| `IoAllocateWorkItem`、`IoQueueWorkItem` 的声明；系统在工作项回调运行前先把它出队，回调内可以 `IoFreeWorkItem` | 代号变化后更新缓存的工作项（排队、PASSIVE_LEVEL 执行、出口自释放前的计数核对） | [SDK: km/wdm.h:35830-35850][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-iofreeworkitem] |
| `KsPinAttemptProcessing`、`KsPinGetReferenceClockInterface`、`_KsEdit` 的声明 | 处理函数、时间戳、改写描述 | [SDK: shared/ks.h:5826][SDK: shared/ks.h:6216][SDK: shared/ks.h:6113] |
| 描述是静态的、同一工厂的实例共用；实例级的改写用 `_KsEdit`（`KsEdit`）把描述复制进对象包再改，内存随实例释放；`avscamera` 在引脚建立时这样改写引脚描述与分配器帧描述 | 过滤器实例创建时生成本实例的数据范围表，引脚建立时改帧描述 | [参考: ext-src/windows-driver-samples-stream/avstream/avscamera/sys/Capture.cpp:2255-2270] |
| 对象包按对象分属互斥体（过滤器的包用过滤器控制互斥体）；`KsAddItemToObjectBag` 与 `_KsEdit` 要求调用方已持有它，AVStream 在 Create 分派与 `SetDataFormat` 期间代为持有 | 实例创建与 `SetDataFormat` 里不再取锁 | [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/object-bags.md][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/filter-control-mutex-in-avstream.md] |
| 数据交集处理函数（`AVStrMiniIntersectHandlerEx`）收到调用方与描述各一个数据范围；调用方缓冲为 0 长是只查长度，返回所需长度与 `STATUS_BUFFER_OVERFLOW`；没有交集返回 `STATUS_NO_MATCH` | 交集处理 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nc-ks-pfnksintersecthandlerex][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/data-range-intersections-in-avstream.md] |
| 交集处理函数的第一个参数是 `KSFILTER` 的 `Context`；`avshws` 的同一处理函数按过滤器上下文取设备 | 交集处理不依赖过滤器上下文（只看两个数据范围），该参数不用 | [SDK: shared/ks.h:1178-1194] |
| 属性请求的输入缓冲是 `KSPROPERTY`（24 字节）后紧跟属性专属输入；`MinProperty` 是请求头的最小长度 | 诊断属性的入参读取 | [SDK: shared/ks.h:114-129][SDK: shared/ks.h:2670-2685] |
| 属性处理函数取得的是 `ks.sys` 核对后的请求与数据缓冲：`KsPropertyHandler` 承担属性请求的访问核对，`IOCTL_KS_PROPERTY` 的 `METHOD_NEITHER` 数据由 `ks.sys` 探测后交出 | 专属输入只核对长度，不做用户地址探测 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nf-ks-kspropertyhandler][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/ni-ks-ioctl_ks_property] [推断] |
| `KS_FRAME_INFO` 含 `PictureNumber`、`DropCount`、`lSurfacePitch` 等字段 | 流头之后的帧信息 | [SDK: shared/ksmedia.h:5168-5194] |

## 相机框架与类别

| 规则 | 本模块的用法 | 出处 |
|---|---|---|
| 相机应用与 Frame Server 枚举 `KSCATEGORY_VIDEO_CAMERA`；DirectShow 应用枚举 `KSCATEGORY_VIDEO` 与 `KSCATEGORY_CAPTURE` | 引脚完成后注册三个类别 | [设备接口类别与 INF](../../../external/windows-capture/README.md#设备接口类别与%20INF) |
| 通用相机驱动的 INF 写 `Class=Camera` | INF | 同上 |
| INF 包含 `ks.inf`、`kscaptur.inf`；接口键写 ksproxy 的 `CLSID` 与 `FriendlyName`；引用串与过滤器工厂一致 | INF | 同上 |
| Frame Server 没有强制的属性集；相机配置文件、DMFT、传感器组都可以不提供 | 不实现这些 | [Frame Server 与相机应用](../../../external/windows-capture/README.md#Frame%20Server%20与相机应用) |
| 信号锁定状态的标准属性 `KSPROPERTY_VIDEODECODER_STATUS`、`STATUS2`，能力位 `KS_VIDEODECODER_FLAGS_CAN_INDICATE_LOCKED` | 标准属性（属性集 GUID 与属性号、能力位、`CAPS`/`STATUS`/`STATUS2` 的出参结构） | [采集中的格式变化与信号状态](../../../external/windows-capture/README.md#采集中的格式变化与信号状态)[SDK: shared/ksmedia.h:5720-5759] |
| 丢帧计数的标准属性 `KSPROPERTY_DROPPEDFRAMES_CURRENT`，属性集 `PROPSETID_VIDCAP_DROPPEDFRAMES` | 标准属性（引脚的自动化表） | [SDK: shared/ksmedia.h:7671-7685] |

## 媒体类型与应用

| 规则 | 本模块的用法 | 出处 |
|---|---|---|
| 相机管线推荐 NV12，其次 YUY2；旧 DirectShow 应用常假定 YUY2 | 子类型顺序 NV12、YUY2、RGB32 | [媒体类型](../../../external/windows-capture/README.md#媒体类型) |
| 未压缩 RGB 的 `biHeight` 为正表示自下而上；YUV 的 `biHeight` 写正数 | `biHeight` 的写法 | 同上 |
| OBS 经 DirectShow 枚举，只处理 `FORMAT_VideoInfo`；格式评分 NV12 最优；行跨度按紧密排列 | 格式块用 `FORMAT_VideoInfo`；紧密排列为缺省行跨度 | [OBS](../../../external/windows-capture/README.md#OBS) |
| OBS 保存"友好名:设备路径"，两者都须一致才能重新打开 | `FriendlyName` 固定为 `ROCK 5T HDMI Input` | 同上 |
| OBS 拒绝子类型变化，不处理设备断开 | 运行期间不改变协商的格式 | 同上 |
| Frame Server 与 ksproxy 是否支持采集引脚的动态格式变化：未查到 | 不使用动态格式变化 | [采集中的格式变化与信号状态](../../../external/windows-capture/README.md#采集中的格式变化与信号状态) |
| Teams 与 Zoom 的格式选择规则未查到；Chromium 优先用 Media Foundation | 判据用相机应用、OBS 与 ffmpeg | [会议软件](../../../external/windows-capture/README.md#会议软件) |

## 资源与权限

| 规则 | 本模块的用法 | 出处 |
|---|---|---|
| GPIO 中断在资源表中是中断描述符，标志含 `CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT`（`0x10`） | 区分 `dma` 中断与 5V 的 GPIO 中断 | [SDK: km/wdm.h:11951-11955] |
| `SeCaptureSubjectContext`、`SeTokenIsAdmin` 判定请求者令牌是否属于管理员组 | 改变状态的诊断属性 | [SDK: km/ntifs.h:18774][SDK: km/ntifs.h:18984] |
| `MmMapIoSpaceEx` 映射任意物理地址 | 自映射 PMU、CRU、GRF、IOC、GPIO2 | [SDK: km/wdm.h:29906] |

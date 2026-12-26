# 函数表与子对象入口的设计

上级：[函数表与能力](README.md)。

## 概述

运行时在 `CreateDevice` 里给驱动一个 `ppfnRetrieveSubObject` 槽；驱动建设备时把子对象入口 `VideoRetrieveSubObject` 写进去（只给 panfrost 屏且接口 11.1 及以上的设备，见[设备创建的流程与设计](../../../d3d-umd/loading/device-creation/design.md)的子对象入口一节）。之后运行时按子对象号加对应版本的 `*_VIDEO_INPUT` 调这个入口，取回整张视频函数表；视频对象的私有区由运行时按 `CalcPrivate*Size` 建出，句柄经表里的入口回到驱动。取到入口即视为驱动支持 D3D11 视频；软件屏不写槽，运行时维持"驱动不支持"的现状。

## 表来源与五版对照

五张表、子对象号与 `VIDEO_INPUT` 结构都取自 WDK 头 `um\d3d10umddi.h`（`Microsoft.Windows.WDK.ARM64.10.0.26100.6584`）：

| 子对象号 | 表版本 | 项数 | 表结构 | 入参结构（表指针成员） | 头文件位置 |
|---|---|---|---|---|---|
| 2 | D3D11.1 | 81 | `D3D11_1DDI_VIDEODEVICEFUNCS` | `D3D11_1DDI_VIDEO_INPUT`（`p11VideoDeviceFuncs`） | `[SDK: um/d3d10umddi.h:3957-4046]` |
| 3 | WDDM 2.0 | 94 | `D3DWDDM2_0DDI_VIDEODEVICEFUNCS` | `D3DWDDM2_0DDI_VIDEO_INPUT`（`pWDDM2_0VideoDeviceFuncs`） | `[SDK: um/d3d10umddi.h:4297-4401]` |
| 5 | WDDM 2.1 | 96 | `D3DWDDM2_1DDI_VIDEODEVICEFUNCS` | `D3DWDDM2_1DDI_VIDEO_INPUT`（`pWDDM2_1VideoDeviceFuncs`） | `[SDK: um/d3d10umddi.h:4433-4541]` |
| 6 | WDDM 2.4 RS4_0 | 96 | `D3DWDDM2_4DDI_VIDEODEVICEFUNCS_RS4_0` | `D3DWDDM2_4DDI_VIDEO_INPUT_RS4_0`（`pWDDM2_4VideoDeviceFuncs`） | `[SDK: um/d3d10umddi.h:4633-4737]` |
| 7 | WDDM 2.4 | 97 | `D3DWDDM2_4DDI_VIDEODEVICEFUNCS` | `D3DWDDM2_4DDI_VIDEO_INPUT`（`pWDDM2_4VideoDeviceFuncs`） | `[SDK: um/d3d10umddi.h:4775-4882]` |

子对象号宏与入口原型：`PFND3D10DDI_RETRIEVESUBOBJECT` 与五个号定义 `[SDK: um/d3d10umddi.h:7097-7116]`；`D3D10DDIARG_CREATEDEVICE::ppfnRetrieveSubObject` `[SDK: um/d3d10umddi.h:7175]`。

运行时按哪个接口档要哪一版：11.1 → 号 2、2.0 → 号 3、2.1 → 号 5、2.4 及以上 → 号 7（号 6 是 2.4 早期构建的表）`[推断]`；板上第一次运行用子对象入口的判据行核对实际号与表版本。

## 五版差异

- 11.1 → 2.0：前 81 项同名同序，尾部加 13 项：`GetDataForNewHardwareKey`、`CheckCryptoSessionStatus`、`VideoDecoderSubmitBuffers1`、`QueryVideoCapabilities`、`CheckVideoProcessorFormatConversion`、`VideoDecoderEnableDownsampling`、`VideoDecoderUpdateDownsampling`、`VideoProcessorSetStreamMirror`、`VideoProcessorSetOutputColorSpace1`、`VideoProcessorSetStreamColorSpace1`、`VideoProcessorSetOutputShaderUsage`、`VideoProcessorGetBehaviorHints`、`GetCryptoSessionPrivateDataSize`。
- 2.0 → 2.1：前 94 项同名同序，加两个 HDR 元数据入口 `VideoProcessorSetOutputHDRMetaData`、`VideoProcessorSetStreamHDRMetaData`。
- 2.4 RS4_0：96 项，槽位与 2.1 表一一对应，但两处换签名——`VideoDecoderBeginFrame` 换成带直方图数组的 RS4_0 参数版 `[SDK: um/d3d10umddi.h:4600-4611]`，`VideoDecoderSubmitBuffers1` 的槽换成 `VideoDecoderSubmitBuffers2`（缓冲描述也换 `D3DWDDM2_4DDI_VIDEO_DECODER_BUFFER_DESC` 版，`[SDK: um/d3d10umddi.h:4613-4631]`）。
- 2.4：97 项，在 2.1 尾部追加 `NegotiateCryptoSessionKeyExchangeMT`；同时 `VideoDecoderBeginFrame` 与 `NegotiateCryptoSessionKeyExchange` 两槽换成 2.4 签名（前者带直方图，非 RS4_0 版）。

## 填写与重填

- 每版一个填表函数（`VideoFuncs.cpp`）：先把运行时给的表内存整张清零，再逐项登记实现或占位——交回时表里每一项非空。
- 每次请求都整表重填，与 `VIDEO_INPUT` 里的 `Relocate` 无关：入口填的是运行时给的表内存，重填与重定位等价，不必分支。
- 编译期核对：`*_VIDEO_INPUT` 的大小与表指针偏移、五版表的项数、同名段的偏移一致性，都是 `VideoFuncs.cpp` 里的 `static_assert` 组（写法同 `DeviceFuncsWddm.cpp` 的 1.3 表核对）。
- x86 的 DDI 回调是 `__stdcall`，被调方按签名清理堆栈：占位与实现函数的参数个数与类型必须逐项照 `typedef` 按原样写，不能省。

## 子对象入口的行为

`VideoRetrieveSubObject`（`VideoFuncs.cpp`）：

1. 设备上没有 `VideoDevice` 时回 `E_INVALIDARG` 并写一行原因（入口只随 panfrost 屏、接口 11.1 及以上的设备交出，走到预期外的设备说明运行时侧不一致）。
2. 号不在 2/3/5/6/7 里：回 `E_INVALIDARG`，写（号、`ParamSize`、期望号集）。
3. `ParamSize` 不等于该版 `*_VIDEO_INPUT` 的大小：回 `E_INVALIDARG`，写（号、`ParamSize`、期望值）。
4. `pParams` 为空、或结构里的表指针为空：回 `E_INVALIDARG`，写（号、`ParamSize`、为空的那项）。
5. 通过核对：每个号第一次被要时写一行判据 `video: RetrieveSubObject id=<n> table=<版本> entries=<项数>`，之后只重填表返回 `S_OK`。

## 占位与替换

入口先指向占位函数：由三个统一宏（VOID 只写日志 / HRESULT 回 `E_NOTIMPL` / `CalcPrivate*Size` 回一个合法小尺寸）按签名展开，原因行写入口名，限频口径同前端其它原因行（`d3d10umd_log_slot`：前 3 次全写，之后缺省每 1024 次一行、详细开关打开时每 60 次一行）。替换搜前缀 `VideoStub_`：一个槽换成真实现并删掉对应的占位展开。五个版本的表里当前没有占位入口。

## 开关读取与能力汇总

能力入口（`VideoCaps.cpp`）的读数都发生在本设备第一次查询 profile 时，一次读齐、记在 `VideoDevice` 的纯标量字段上，之后每次调用按这些读数现算计划（`BuildProfilePlan` 只过一遍定长 profile 表，成本远低于一次注册表查询或一次转义）：

- 专利开关：经运行时适配器回调 `pfnQueryAdapterInfoCb2` 发 `D3DDDI_QUERYREGISTRY_ADAPTERKEY` 的 `REG_DWORD` 查询，解析用 `UmdPolicy.h` 的 `ParseAdapterRegistrySwitch`（与打开适配器时读 `RK_UMD_FL100` 的现成段同一条路）。读取发生在 `CreateDevice` 之后，按"打开返回之后"的口径记因：仍回 `D3DDDIERR_INVALIDHANDLE` 按键里没这个值。类型不对、回调缺失、其它失败都按关处理并把原因短词记进汇总行（`VideoCaps.h` 的 `SwitchKind*`；读数到种类的换算在 `VideoCapsWire.h` 的 `SwitchKindFromRead`）。`Adapter.cpp` 不改。
- 视频节点：经 `pfnEscapeCb` 发一次 `0xE08 VIDEO_STATE`（公开级、只读、入参 0 字节，出参现行为第 6 版、392 字节，容量不够时内核回第 5 版的 264 字节前缀，见 [reference.md](reference.md) 第 6 节的"视频节点的读数"），信封按契约头（魔数、ABI 版本、码、`args_size` 的语义在 `rk3588gpu_wddm.h` 一处定义）；缓冲按契约头的当前大小给（`sizeof(rkgpu_video_state)`），通道失败、信封拒、回填少于 64 字节都算读不到，读数按全 0 进 `VideoCaps.h` 的门槛判定。门槛按格式的主上下文单元分两支判（`CodecNodeAvailable`：四种已上板格式的主上下文在 VDPU381——H.264、HEVC、VP9 的作业也在它上面，AV1 的作业在 VDPU981；VDPU121 的六行以本单元作主上下文，可用性只看本单元有节点，不看 `VideoEnable` 与 `Running`，主上下文单元由 `CodecHomeUnit` 给出），单元在哪个节点上取适配器的节点映射（下一条），条件见 [reference.md](reference.md) 第 6 节的"视频节点的读数"与"节点映射"。`0xE08` 只在前端读：本驱动的 kmod 不读它，读法与门槛在前端公共层（`src/rockchip/vcore/vcore_state.h` 的 `VideoCoreParseVideoState`，`VideoCore.h` 包含它；单测 `VideoCore_test.cpp`），D3D11 与 D3D9 共用。理由是前端在建设备与第一次能力查询时只握有 DDI 回调集（PresentKit 用的同一条 `pfnEscapeCb`），这时还没有 kmod 设备句柄。提交路径（建视频上下文、作业）经 kmod 传输表入口。
- 节点映射：内核把起来了的视频单元按 VDPU381、VDPU981、VEPU580、VDPU121、RKJPEGD 的次序从节点序 1 起连续编号，没起来的单元没有节点、后面的单元随之前移（例如 AV1 关、编码开时节点 2 是编码节点）；`0xE08` 的 `Nodes` 因此说明不了某个单元在哪个节点上。打开适配器时（`Adapter.cpp` 的半虚拟化识别一节），在认出本 GPU 渲染适配器的那一次枚举里、关它的句柄之前，按节点序 1、2、3…… 发 `KMTQAITYPE_NODEMETADATA`，按答复的 `FriendlyName` 与 `EngineType` 记下各单元的节点序，存在 `struct Adapter` 上（`AdapterPvQuery.h` 的 `AdapterPvQueryNodes`，D3D9 同一份）。查询入口从 gdi32 按名字取：运行时回调传输的 `query_adapter_info` 不搬查询类型，查不了节点元数据；本库自带的 `D3DKMT.cpp` 是同名导出的桩，静态引用会落到桩上。查询失败不回退到按 `Nodes` 判：判定只在一处，回退会让"AV1 关、编码开"的误报在查询失败时重新出现。内核的节点表在启动 GPU 设备时定下，GPU 设备重启时运行时会重新打开适配器，因此每次打开适配器查一次。
- 汇总行：每个设备第一次查询写一行 `video: caps summary`，带两个开关的读数与原因短词、`0xE08` 的读数（或 `read-failed` 与 NT / status）、节点映射（`node-map VDPU381=<n> … queried=<k> stop-nt=0x<…>`，没有查时 `node-map not-read (<原因>)`）、报出的 profile、没报出的行与逐行原因（库未就绪 / 10 位输出未就绪 / 视频节点不可用 / 开关关 / 只在 D3D11 一侧报出）。profile 表 18 行，没报出的一侧每行都写最长的原因短词时 629 字符，报出列表按 256 字节、未报出列表按 1,024 字节、整行按 1,600 字节给（D3D9 一侧同一口径）。汇总之外不为每行另写常态日志；入口被拒的取值按对象、字段与取值各写一行，同一原因在同一对象上只写第一次（`VideoCaps.cpp` 的 `Reject` 定长表按 (入口, 字段, profile 行) 去重，表满退化为采样）。
- 判定都在 `VideoCaps.h`（开关读数到种类的一步在 `VideoCapsWire.h`）：本文件只做读数、映射与填写，不重复算。能力计划不跨调用缓存，`ProfilePlan` 每次从 `VideoDevice` 上的读数现算：设备地址被新设备复用（`calloc` 复用同一块）也不会跳过重读、漏写新设备的汇总行；`DestroyVideoDevice` 只 `free`，不需要驱逐外部状态。

## 按格式的数据

各格式的不同之处都写成按格式取的数据，判定只写一份：

- profile 表 `PROFILE_TABLE`：GUID、输出格式、开关名、库就绪、输出就绪与"D3D9 一侧报不报"；`BuildProfilePlan` 只按前几列判定，`ProfilePlanForD3d9` 再按最后一列过滤。表尾六行是 rkjpegd 的 JPEG（`MJPEG_VLD_420/422/444`、`JPEG_VLD_420/422/444`），只在 D3D11 一侧报出：DXVA2 的缓冲类型止于"胶片颗粒"、D3DDDIFMT 的压缩缓冲止于 `D3DDDIFMT_FILMGRAINBUFFER`，JPEG 的霍夫曼表交不进 D3D9 的解码器，`dxva2api.h` 里也没有 MJPEG 与 JPEG 的 GUID，这六行的 `d3d9` 列因此为假、D3D9 一侧也不给出解码设备。
- 主上下文单元 `CodecHomeUnit`：解码器的映射、作业槽环与输出栅栏建在哪个单元的上下文上。VDPU121 的六行与 rkjpegd 的六行取本单元，其余取 VDPU381；与作业单元 `CodecUnit` 分开，因为 AV1 的作业在 VDPU981 而映射与输出栅栏经主上下文 VDPU381。
- 尺寸与像素率界 `LimitsForCodec`：H.264 一档（64～16384 且为偶数、8K30），HEVC 与 VP9 一档（64～8192 × 64～4352、8K60），AV1 一档（64～4096 × 64～2304、4K60），VDPU121 的六种旧格式一档（48～1920 × 48～1088、1088p60，常量与寄存器库布局层同值、单测锁定），rkjpegd 的六种一档（16～4096、不要求偶数、不设像素率界——没有吞吐数据，界内一律回答 0）；`DecoderSizeSupportedFor` 与 `DecoderCapsForProfile` 都取它，`CreateVideoDecoder` 也按它核描述的宽高。
- 缓冲信息 `DecoderBufferTypeAt` 与 `DecoderBufferSize`：每种格式交哪几类、各多大；`GetVideoDecoderBufferTypeCount` 与 `GetVideoDecoderBufferInfo` 都取它。旧格式的片控制与码流按 1920 × 1088 的上界给固定值，各值与解码器状态头的 `LegacyBufferSetRule` 逐项相等（单测锁定）。JPEG 四类是图像参数、量化矩阵、码流与霍夫曼表（没有片控制）：前三类与霍夫曼表取 `DXVA_PicParams_MJPEG`、`DXVA_QMatrix_MJPEG`、`DXVA_HuffmanTable_MJPEG` 的 `sizeof`（64、512、2,176），码流按 4096 × 4096 的上界给固定值。
- `ConfigBitstreamRawForCodec`：H.264 为 2，HEVC、VP9、AV1、VDPU121 的六种旧格式与 JPEG 为 1（JPEG 的码流从 SOI 起交整份文件，没有片控制）。

新格式接入时在这几处各加一项，入口不改。VDPU121 的六行（MPEG-2、MPEG-1、MPEG-2 与 1、MPEG-4 Part 2 两种、VP8）进 profile 表时的次序是：先把按格式的事实（主上下文单元、配置、缓冲信息、尺寸界）逐值写好并由能力单测核对，寄存器库与两个接口（D3D11 与 D3D9 的 DXVA2）的接线都就绪之后再把 `libReady` 一列翻真——只翻这一列、不改判定，报出的次序（按表序）与 D3D9 解码组的次序不变。报出与否随可用性判定走：VDPU121 的单元有节点时报出，没有节点时状态 `node-unavailable`、不报出（库未就绪就报出，会让该侧的应用选中、到建解码器时才失败）。

rkjpegd 的六行同样排在表尾、按表序报出，`libReady` 在 D3D11 一侧的接线就绪后翻真。它们的输出是 NV12，两个 422 行另收 YUY2（`outputFormatAlt`）：相机源端解码与 FrameServer 要 NV12 或 YUY2。`MJPEG_VLD_4444` 不报——硬件没有四分量输出。D3D9 一侧的解码组、配置项计数、压缩缓冲信息与建解码设备都取 `ProfilePlanForD3d9` 过滤后的计划，因此这六行既不进解码组，建解码设备时按 `d3d9-unsupported` 拒绝（DXVA2 没有霍夫曼表缓冲类型）。

## 代码位置

| 部分 | 位置 |
|---|---|
| 五版表登记与填表、占位展开、子对象入口、`VideoDevice` 建拆 | `VideoFuncs.cpp`、`Video.h` |
| 能力入口的接线：开关读取、`0xE08` 读数、能力计划与汇总行；`CheckFormatSupport` 的 `DECODER_OUTPUT` 位所依的"本设备是否报解码 profile"（`VideoCapsDecodeProfileReported`）与"本设备是否报出收 YUY2 的解码 profile"（`VideoCapsYuy2ProfileReported`） | `VideoCaps.cpp`；调用点在 `Device.cpp` 的 `CheckFormatSupportCaps` |
| 视频格式的 `CheckFormatSupport` 回答（按是否报解码 profile 清 NV12 与 P010 的 `DECODER_OUTPUT`，YUY2 的这一位另按是否报出收 YUY2 的 profile 清） | `VideoFormat.h` 的 `vfmtCheckFormatSupportForDeviceWithYuy2`（单测 `VideoCaps_test.cpp` 第 8 段与它的开发板实测段，取开发板实测的 `0xE08` 读数） |
| D3D11 一侧的 profile 计划 | `VideoCaps.h` 的 `BuildProfilePlan` |
| D3D9 一侧的 profile 计划（按 `d3d9` 列滤掉只在 D3D11 报出的行） | `VideoCaps.h` 的 `ProfilePlanForD3d9`；调用点 `D3D9VideoCaps.cpp` 的 `D3D9VideoProfilePlanOf`（能力组、配置项、压缩缓冲、建解码设备与汇总行都取它） |
| D3D12 的 C 外壳用的枚举与计划副本 | `vcore_c.h` 的 `VcoreCCodec`（18 项）、`vcore_c.cpp` 的 `static_assert` |
| 能力与开关的纯判定（profile 计划、配置、缓冲信息、尺寸、查询答复、接线映射） | `VideoCaps.h`（单测 `VideoCaps_test.cpp`）；开关读数到种类的换算在 d3d10umd 的 `VideoCapsWire.h`（单测 `D3D9VideoCaps_test.cpp` 第 22、26 组） |
| 建设备时建 `VideoDevice` 并写 `*ppfnRetrieveSubObject`；拆设备时释放 | `Device.cpp` 的 `CreateDevice`、`DestroyDevice` |
| `Device::video` 指针 | `State.h` 的 `Device` |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 五版表全量登记、缺实现用宏生成的占位 | 每一项非空是验收判据；手写约 400 个函数体不可维护 | 表尾留 NULL、运行时撞到再补 | 本文件"填写与重填"；`d3d10umddi.h` 五版表 |
| 整表重填、不看 `Relocate` | 填表与重填是同一动作，省一个分支 | 只在 `Relocate` 为真时重定位 | `[SDK: um/d3d10umddi.h:4042-4046]` |
| 软件屏不写入口 | 软件屏行为与现状一字不变（高风险点验收判据） | 软件屏也交表（表里全回错） | 本文件"概述"（入口只给 panfrost 屏且接口 11.1 及以上的设备） |
| 开关在每个设备第一次查 profile 时读，不改 `Adapter.cpp` | 建设备在打开适配器返回之后，读到的就是"打开之后"的口径；改开关之后新建的设备生效 | 打开适配器时读一次记在适配器上（改开关要重开适配器才生效，还要动 `Adapter.cpp`） | 本文件"开关读取与能力汇总" |
| 能力查询经前端 `pfnEscapeCb` 直读 `0xE08`，kmod 不读 | 建设备与第一次能力查询的时刻前端没有可传的 `struct pan_kmod_dev`（该句柄在 panfrost winsys 内部，第一次建视频上下文时才绑定）；读法只留前端一份，避免两份信封各自维护 | 前端也走 kmod 读法，就得给前端加一条透传 `pan_kmod_dev` 的通路（改动落在 winsys 与设备创建、适配器文件里） | 本文件"开关读取与能力汇总"；`src/rockchip/vcore/vcore_state.h` 的 `VideoCoreParseVideoState` |
| 能力计划不跨调用缓存、每次从 `VideoDevice` 上的读数现算 | 一次现算的成本远低于一次注册表查询或转义，且避免以设备指针作缓存键的销毁 / 地址复用错乱；"每设备一次读数、一次汇总"由 `caps_init_done`、`caps_summary_flag` 保证，与是否缓存无关 | 按 `VideoDevice` 指针缓存定长表（`DestroyVideoDevice` 不驱逐时，`calloc` 复用同一地址会跳过重读、漏写汇总，还按旧读数报 profile） | 本文件"开关读取与能力汇总" |
| VDPU121 六行的主上下文取本单元，可用性只看"读数被认、本单元有节点" | 解码器以 VDPU121 自己的上下文作主上下文：映射、作业槽环与输出栅栏在同一上下文上，不需要每帧接力栅栏，也没有跨节点的等待；内核随启动设备与 D0 为 VDPU121 上电，不要求 vdec0 在运行，`VideoEnable` 与 `Running` 描述 vdec0——照四种已上板格式的五条判，用户关掉 vdec0 时旧格式会跟着不可用，是功能缺口 | 照 AV1：主上下文仍是 VDPU381、作业经接力栅栏（改动少，代价是 vdec0 关闭时旧格式不可用、每帧多一次接力） | 本文件"按格式的数据"；`VideoCaps.h` 的 `CodecHomeUnit` 与 `CodecNodeAvailable` |
| 旧格式的缓冲类型与大小在能力表与解码器状态头各写一份、单测核两者相等 | 缓冲信息按 profile 报告给应用（`GetVideoDecoderBufferInfo`），一帧的缓冲集合核对在提交路径（`LegacyBufferSetRule`），两处口径必须一致；纯逻辑头互不包含（能力头不依赖解码器状态头），等值由单测 `static_assert` 与逐项比较锁住 | 一处引另一处的头（能力头要加寄存器库与解码器状态头的依赖，软件档编不了） | `VideoCaps_test.cpp` 的第 11 段；`VideoLegacyState.h` 的 `LegacyBufferSetRule` |
| 旧格式的片控制与码流大小按 1920 × 1088 的上界给固定值 | 缓冲信息只按 profile 查询，应用在建解码器之前就要按它分配；544 片已是 1088p 的上限，码流与已上板格式同一算式的同一上界 | 按解码器尺寸现算（报出的口径随建解码器变，应用分配的缓冲在改尺寸后不够） | 本文件"按格式的数据" |
| 旧格式的尺寸界常量在能力头写库常量的同值、单测锁定 | 能力头是纯逻辑头，包含它的源文件横跨 D3D11、D3D9、D3D12 与软件档，不引寄存器库的头（软件档编不了库的头目录）；同值由单测 `static_assert` 对 `VCODEC_VDPU121_MIN_DIM` 等锁住 | 直接包含 `vcodec_vdpu121.h`（软件档的 `VideoCaps.cpp` 没有库的包含目录，要改不在允许范围内的构建文件） | `VideoCaps.h` 的 `LEGACY_SIZE_*`；`VideoCaps_test.cpp` 的 `static_assert` |

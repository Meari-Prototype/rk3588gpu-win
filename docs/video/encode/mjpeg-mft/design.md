# 硬件 MJPEG 解码 MFT 的设计

本文件写硬件 MJPEG 解码 MFT 的分层、对象与接口、状态与锁、类型规则，以及设计选择。Media Foundation 对硬件解码 MFT 的规则、MJPEG 在相机管线里的位置与厂商做法见 [platform.md](platform.md)；注册值、类型与属性的逐项取值、日志与工具用法见 [reference.md](reference.md)。

## 分层

本 MFT 把 rkjpegd 的 MJPEG 解码能力接进 Media Foundation。它是 D3D11 视频接口的使用者，不与内核驱动直接通信：

```
应用（Source Reader、Media Foundation 的变换枚举、相机管线）
        │ 激活 MFT：COM 类工厂 → IMFTransform
        ▼
rk3588gpu_mjpgdec_<架构>.dll（mft/mjpgdec：COM 类、类型协商、异步处理、D3D11 解码引擎）
        │ ID3D11VideoContext 的解码调用（DecoderBeginFrame、SubmitDecoderBuffers、DecoderEndFrame）
        ▼
本驱动的 D3D11 用户态驱动（VID-D11V-JPEG）→ rkjpegd
```

- 上游 Media Foundation 前端只有编码 MFT，没有现成的硬件 MJPEG 解码实现可参照。本模块的代码在新目录 `mft/mjpgdec/`，构建脚本 `mft/build-mft.ps1`，不依赖 mesa 的 meson：MFT 不属于 mesa，也不是转发 DLL。
- 调用链用 Windows 的标准接口：Intel、NVIDIA 的 MJPEG 解码 MFT 同样是显卡驱动包里的用户态组件；下游组件收到的是同一个 D3D11 设备上的纹理。
- 文件划分见[本模块的 README](README.md)：`mjpglog.*` 是日志，`mjpgreg.h` 是注册值，`mjpgparse.h` 是 JPEG 头解析，`mjpgtypes.h` 是媒体类型的规则，`mjpgdev.*` 是 D3D11 解码引擎，`mjpgsys.c` 是没有设备管理器时的系统内存输出，`mjpgtool.c` 与 `mjpgtest_*.h` 是单测工具。

## 对象与接口

一个 DLL、一个 COM 类。类工厂对类 CLSID 回答 `IClassFactory`，其余 CLSID 返回 `CLASS_E_CLASSNOTAVAILABLE`；对象的引用数供 `DllCanUnloadNow` 判定，类工厂的 `LockServer` 另计一个锁数。

对象实现三个接口，`QueryInterface` 只认这三个与 `IUnknown`：

| 接口 | 内容 |
|---|---|
| `IMFTransform` | 属性仓、流信息、媒体类型的协商、`ProcessMessage` 的状态；`ProcessInput` 与 `ProcessOutput` 由异步处理实现 |
| `IMFMediaEventGenerator` | 四个方法转给 `MFCreateEventQueue` 建的标准事件队列 |
| `IMFShutdown` | `Shutdown` 关掉事件队列；`GetShutdownStatus` 在关闭之前回 `MF_E_INVALIDREQUEST`，关闭之后回答 `MFSHUTDOWN_COMPLETED` |

- 对象是异步硬件 MFT：创建时在自身属性仓写 `MF_TRANSFORM_ASYNC` = 1、`MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE` = 1、`MF_SA_D3D11_AWARE` = 1、`MFT_ENUM_HARDWARE_URL_Attribute`、`MFT_ENUM_HARDWARE_VENDOR_ID_Attribute`。客户端把 `MF_TRANSFORM_ASYNC_UNLOCK` 置 1 之前，除 `GetAttributes`、`GetInputAvailableType`、`GetStreamCount`、`GetStreamIDs` 外的 `IMFTransform` 方法返回 `MF_E_TRANSFORM_ASYNC_LOCKED` [参考: ext-src\ms-win32-medfound\desktop-src\medfound\asynchronous-mfts.md:180-187]。
- 输入流属性仓不用（`GetInputStreamAttributes` 返回 `E_NOTIMPL`）；输出流属性仓由客户端放样本池属性，解码引擎按它定输出纹理的份数。
- DLL 导出五个名字，与 `umdfwd/mftshim.c` 固定实现的五个相同（`DllGetClassObject`、`DllCanUnloadNow`、`DllGetActivationFactory`、`DllRegisterServer`、`DllUnregisterServer`），ARM64X 垫片（`build-umdfwd.ps1 -Kind mft`）因此能复用本 DLL 作 ARM64 与 x64 实体。`DllRegisterServer`、`DllUnregisterServer` 不注册任何东西：本 MFT 由驱动包的 INF 注册。
- 对象与输出纹理池之间有一个引用环：建池时引擎对样本回收回调按两次 `AddRef`（池的 `PoolOnRelease` 与分配器的 `Client`），回调的引用又转给本对象，池在时对象的引用数降不到 0。**客户必须调用 `Shutdown` 才能断开对象与池的这个环**（`Shutdown` 里的 `MjdClose` 关掉池、放掉回调的那两次引用）；客户只放引用、不 `Shutdown` 时对象与池互相持有、`DllCanUnloadNow` 在 `Shutdown` 前返回 `S_FALSE`，这是设计行为，不是泄漏。

## 状态与锁

一个 `CRITICAL_SECTION` 保护对象的全部状态。事件队列自带锁，事件生成器的四个方法不取对象锁：入队与取事件都在队列自己的锁里进行，异步处理在对象锁之外发事件。解码引擎另有一把锁（见"解码引擎"一节的"锁与回收"），两把锁的次序是对象锁在前、引擎锁在后。

| 状态 | 含义 |
|---|---|
| 解锁 | 客户端在属性仓上置 `MF_TRANSFORM_ASYNC_UNLOCK` = 1；每次调用都读属性，不缓存 |
| 输入类型、输出类型 | 各存一份媒体类型的副本；输入换了就清掉输出类型，等待重新协商 |
| 正在流化 | 收到 `NOTIFY_BEGIN_STREAMING` 或 `NOTIFY_START_OF_STREAM` 之后、`NOTIFY_END_STREAMING` 或 `NOTIFY_END_OF_STREAM` 之前 |
| 可要输入 | 收到 `NOTIFY_START_OF_STREAM` 之后为真；`NOTIFY_END_OF_STREAM`、`COMMAND_DRAIN`、`COMMAND_FLUSH` 清掉，直到下一个 `NOTIFY_START_OF_STREAM` |
| 需要输入的计数 | 已发未应答的 `METransformNeedInput` 个数，只有 0 与 1 两个值；`ProcessInput` 消耗它 |
| 正在排空 | 收到 `COMMAND_DRAIN` 之后；清空与流化的结束都把它清掉 |
| 待取的输出 | 已发 `METransformHaveOutput`、等待客户取走的个数（含一个"格式变化"的占位）；大于 0 时改类型返回 `MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING` |
| 关闭 | `Shutdown` 之后；除 `GetShutdownStatus` 外的方法返回 `MF_E_SHUTDOWN`。`GetShutdownStatus` 在关闭之前回 `MF_E_INVALIDREQUEST` 且不写 `*status`，关闭之后回 `S_OK` 与 `MFSHUTDOWN_COMPLETED`；汇总行只在第一次 `Shutdown` 时写 |

- `ProcessMessage` 只记状态，事件与丢帧由异步处理发：`SET_D3D_MANAGER` 存下设备管理器（`ulParam` 为空时释放；设备丢失、已发 `MEError`、已停止要输入之后交来另一份管理器时清掉已报过 `MEError` 的标记，客户重新设输入与输出类型、池重建之后恢复要输入）；`NOTIFY_START_OF_STREAM` 在输入或输出类型未设时返回 `MF_E_TRANSFORM_TYPE_NOT_SET`；`COMMAND_TICK`、`NOTIFY_RELEASE_RESOURCES`、`NOTIFY_REACQUIRE_RESOURCES` 返回 `S_OK` 不改状态。
- 每个拒绝写一行日志（`MjlKey`）：对象是方法名，另写字段与取值，同一原因只写第一次、其后计数。日志格式与目录见 [reference.md](reference.md)。

## 类型规则

- 输入只有一种：视频、`MFVideoFormat_MJPG`。判定次序共五步、第一处不符即返回：主类型与子类型、`MF_MT_FRAME_SIZE` 缺失、宽高在 16～4096、按场的隔行方式，前四步返回 `MF_E_INVALIDMEDIATYPE`；第五步是正在流化且还有未取出的输出，返回 `MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING`。
- 输出两种：第 0 项 NV12、第 1 项 YUY2。输出纹理的宽高是输入按 2 向上取整；宽或高为奇数时设显示孔径为输入的宽高。NV12 对所有采样都能由硬件直接输出，YUY2 只有 4:2:2 图能直接输出，因此 NV12 在前。
- 样本池份数 `N = clamp(m, 3, 32) + 2`：`m` 取输出流属性仓的 `MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT_PROGRESSIVE`，没有时取 `MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT`，都没有时取 4。多出的 2 份是本 MFT 自己的。
- 逐项取值、判定次序表与几何表见 [reference.md](reference.md) 的"类型与属性"一节；纯逻辑在 `mjpgtypes.h`，单测在 `mjpgtest_types.h`。

## 解码引擎

解码引擎在 `mft/mjpgdec/mjpgdev.h`、`mjpgdev.c`：从设备管理器取设备，在设备上读三个 MJPEG 解码 profile 与解码配置，按帧建解码器，建一个输出纹理池，每帧交四类缓冲。调用次序照 Media Foundation 的说明页 `[参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md]` 与 `mesa/tests/vdecprobe/vdecprobe_jpegd3d.h` 的 `Vpj3Decode`。对象类型 `MJD` 嵌在 MFT 对象里；`SET_D3D_MANAGER` 存下管理器并关掉旧的设备，下一次 `SetInputType` 时打开设备。

### 设备

1. `IMFDXGIDeviceManager::OpenDeviceHandle` 取句柄。
2. `GetVideoService` 两次，依次取 `ID3D11Device` 与 `ID3D11VideoDevice`。
3. `ID3D11Device::GetImmediateContext` 取立即上下文，对其 `QueryInterface` 取 `ID3D11VideoContext`。
4. 对 `ID3D11Device` 取 `ID3D10Multithread`，`SetMultithreadProtected(TRUE)`：说明页建议打开，避免 `GetDecoderBuffer`、`ReleaseDecoderBuffer` 的死锁。取不到这一接口时只记一行详细日志，不拦下打开。

`OpenDeviceHandle` 或 `GetVideoService` 失败时 `SetInputType` 返回 `MF_E_UNSUPPORTED_D3D_TYPE`，拓扑随后发空的设备管理器重新协商（说明页的"回退到软件解码"）。适配器 LUID 从 `IDXGIDevice` 取，写进打开行与能力行。

客户没有交设备管理器时设备是本 MFT 自己建的，适配器也由本 MFT 选（`mjs_open_own_device`）：逐个硬件 DXGI 适配器按 LUID 查 `KMTQAITYPE_ADAPTERTYPE`，排除间接显示设备（`IndirectDisplayDevice` 为 1）与不能渲染的适配器（`RenderSupported` 为 0）——被排除的适配器不建设备、不参与选择；客户在本 MFT 的属性仓里写了 `MFT_ENUM_ADAPTER_LUID` 时按客户的选择用那一个，类型不符只写一行原因、不改选。其余候选按 DXGI 次序取第一个报 MJPEG 4:2:0 且收 NV12 的。类型查询失败（例如 `gdi32.dll` 没有 `D3DKMTOpenAdapterFromLuid` 这个导出）时该适配器仍是候选，写一行状态码，打开行写 `type unknown`。这一条与项目的探针和工具同一条规则 [参考: mesa\tests\common\adapterpick.h:1-40]、[SDK: shared\d3dkmthk.h:1991、1998]。开发板实测的两个类型值：虚拟显示器的适配器是 `0x342`（`RenderSupported` 为 0、`IndirectDisplayDevice` 为 1），本 GPU 是 `0x10b`；两者都报 MJPEG 解码 profile，只看读数分不开，必须看类型。

### 能力

`SetInputType` 有设备管理器时读一次能力并留在引擎里：

- `GetVideoDecoderProfileCount` 与 `GetVideoDecoderProfile` 枚举设备报的 profile，认 `D3D11_DECODER_PROFILE_MJPEG_VLD_420`、`_422`、`_444` 三个。
- 对报出的每一个调 `CheckVideoDecoderFormat` 读 NV12，对 4:2:2 的再读 YUY2。
- 用 4:2:0 的 profile、输入类型的宽高与 NV12 调 `GetVideoDecoderConfigCount` 读配置数。

以下任一条成立时 `SetInputType` 返回 `MF_E_UNSUPPORTED_D3D_TYPE`（原因写字段与取值）：三个 profile 都不在、4:2:0 不在、4:2:0 不收 NV12、4:2:0 在本帧尺寸下没有配置。读数写一行：`luid=<高>-<低> mjpeg=<掩码> nv12=<掩码> yuy2=<0|1> configs=<数> size=<宽>x<高>`。

本驱动的 D3D11 用户态驱动只在适配器有 `RKJPEGD` 视频节点时报这三个 profile（判定在 mesa 树 `src/rockchip/vcore/VideoCaps.h` 的 `CodecNodeAvailable`）；内核驱动只在 rkjpegd 上电之后为它建节点，上电由开关 `Parameters\VideoJpeg` = 1 打开，缺省不上电。开关没有打开时本 MFT 读到 `mjpeg=0x0`，原因行写 `no-mjpeg-profile`，`SetInputType` 返回 `MF_E_UNSUPPORTED_D3D_TYPE`：这是能力如实为空时的规定结果，不是故障。D3D11 用户态驱动日志的 `video: caps summary` 一行写出节点映射与每个 profile 没有报出的原因，排查见 [testing.md](testing.md) 的"开发板判据"一节。

可用输出类型的 YUY2 一项按能力给：读过能力时只在 4:2:2 收 YUY2 时给，否则只有 NV12 一项。没有设备读数时（设备没打开，只在单测里出现）不预判，YUY2 一项照给；自建设备在读能力成功之后同样按读数给。`SetOutputType` 对设备不收的格式返回 `MF_E_UNSUPPORTED_D3D_TYPE`，另对 `MF_SA_D3D11_USAGE` 不是 `D3D11_USAGE_DEFAULT` 的请求拒收。

### 解码器

解码器按 `(profile, 宽, 高, 输出格式)` 建：`D3D11_VIDEO_DECODER_DESC` 填这三项，配置取 `GetVideoDecoderConfig` 的第 0 项，再 `CreateVideoDecoder`。四项中任一项与上一帧不同才重建：先放旧的，再建新的。profile 由每帧的采样定（`MJP_SAMP_420`、`_GRAY` 取 4:2:0，`_422`、`_444` 取同名），因此采样变化的帧会重建解码器。

### 输出纹理池

`SetOutputType` 成功后按输出类型的尺寸、格式与输出流属性仓建池：

| 项 | 取值 |
|---|---|
| 纹理 | 二维数组，`ArraySize = N`，`w2 × h2`，输出格式，`Usage = D3D11_USAGE_DEFAULT`，`MipLevels = 1` |
| `BindFlags` | `D3D11_BIND_DECODER` 或上 `MF_SA_D3D11_BINDFLAGS` 的值 |
| `MiscFlags` | `MF_SA_D3D11_SHARED_WITHOUT_MUTEX` 为真时 `D3D11_RESOURCE_MISC_SHARED`；否则 `MF_SA_D3D11_SHARED` 为真时 `D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX` |
| 每层 | 一个媒体缓冲：`MFCreateDXGISurfaceBuffer` 取该层。样本不在建池时建：每次交出时 `MFCreateTrackedSample` 新建（取其 `IMFSample` 接口），`AddBuffer` 装上该层的缓冲 |
| 份数 | `MjtPoolCount`（见上面"类型规则"一节） |

样本用 mfplat.dll 的 `MFCreateTrackedSample` 建，不用说明页给的 `MFCreateVideoSampleFromSurface`：后者由 evr.dll 导出，evr.dll 不在通用驱动允许调用的 API 集合里，`tools\build.ps1 -ApiValidate` 的 ApiValidator 对它报 unsupported API call。说明页要求对 `MFCreateVideoSampleFromSurface` 建的样本取 `IMFTrackedSample` 并 `SetAllocator` [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:121-122]；`MFCreateTrackedSample` 直接返回 `IMFTrackedSample`，函数清单页写它"tracks the reference counts on a video media sample" [参考: ext-src\ms-win32-medfound\desktop-src\medfound\media-foundation-functions.md:142] [SDK: um\mfidl.h:17879]；池靠 `IMFTrackedSample::SetAllocator` 的回调得知下游放掉了样本。`MFCreateSample` 建的是普通样本，说明页没有写它实现 `IMFTrackedSample` [推断]，因此不用它。

样本每帧新建、不复用：`IMFSample` 只有 `SetSampleTime`、`GetSampleTime`，没有清除时间的方法 [SDK: um\mfobjects.h]，复用的样本在输入不带时间或时长时会带着上一帧的值，下游写上的属性也会留下。新建的样本没有时间、时长与任何属性，解码路径只设这一帧有的项。新建的开销约 1 微秒一帧（电脑实测 mfplat：`MFCreateTrackedSample`、`AddBuffer`、`SetAllocator` 三步，2,000 次平均 0.90 微秒）。上游 mesa 的编码 MFT 同样每帧新建输出样本（`MFCreateSample`）[参考: ext-src\mesa-main\src\gallium\frontends\mediafoundation\mftransform.cpp:1876]；它另用每次新建的跟踪样本跟踪挂在输出样本上的缓冲何时放掉 [参考: ext-src\mesa-main\src\gallium\frontends\mediafoundation\stats_buffer_manager.cpp:352-406]。本池把这两件事合在一个样本上：交出的样本本身就是跟踪样本。

输出视图在解码时按解码 profile 建、第一次用到时建一个：同一层纹理可以有三种 profile 的输出视图（`DecodeProfile` 必须与解码器一致），池因此不必等采样确定之后再建。池在输出类型或尺寸变化时整体重建，旧池的纹理、视图与缓冲一起放掉（说明页要求同时销毁全部纹理）。

### 系统内存输出

客户没有交 `IMFDXGIDeviceManager` 时（`SET_D3D_MANAGER` 的 param 为空，或拓扑从没交过），本 MFT 自己建一个设备解码，再把结果拷进系统内存样本，对应 `mjpgsys.c`：

- 选适配器：客户在本 MFT 的属性仓里写了 `MFT_ENUM_ADAPTER_LUID` 时只用那个适配器。`MFTEnum2` 不往返回的激活对象上写这一项，要由客户自己写（Chromium 在枚举之后往激活对象上写所枚举的 LUID），依据见 [platform.md](platform.md) 的"按适配器枚举"一节；激活对象上写的这一项是否带进 MFT 自己的属性仓（`IMFTransform::GetAttributes` 返回的那一份），说明页没有写，未查到；客户直接往 MFT 的属性仓里写时本 MFT 照用；没有这一项时按 DXGI 次序取第一个报 MJPEG 4:2:0 profile 且收 NV12 的适配器。软件适配器（Microsoft Basic Render Driver）不参与。都选不到时 `SetInputType` 返回 `MF_E_INVALIDMEDIATYPE`，日志写 `no adapter reports an MJPEG decode profile` 与逐个适配器的读数；下游据此选系统自带的软件解码器，本 MFT 不退回软件解码。
- 自建设备：每个参与选择的适配器先建一个带 `D3D11_CREATE_DEVICE_VIDEO_SUPPORT` 的 D3D11 设备（功能等级先试 11_1，失败再试 11_0），打开引擎读能力，读出这一行的读数；选中的适配器再建一个同样的设备，`MFCreateDXGIDeviceManager` 加 `ResetDevice` 包住它，此后与有设备管理器的路径共用同一个引擎。管理器由本模块持有，`MjdClose` 时随设备一起放掉；`SET_D3D_MANAGER` 交来管理器时同样先放掉自建设备，再按有管理器的一路重开。
- 输出：池里的纹理只供解码，池的缓冲不交出（不建跟踪样本）。每帧解完 `CopySubresourceRegion` 到一份暂存纹理（`D3D11_USAGE_STAGING`、`CPU_ACCESS_READ`，与池同尺寸同格式，一份，按尺寸与格式复用），`Map` 之后逐行拷进 `MFCreate2DMediaBuffer` 建的缓冲，样本由本 MFT 建、经 `MFT_OUTPUT_STREAM_PROVIDES_SAMPLES` 交给下游。拷完当场归还池里的槽（不经下游回收），背压只剩需要输入的计数与待取输出队列。
- 逐行拷贝按几何的行距（`mjpgtypes.h` 的 `MJT_GEOM`）算每行的字节数：NV12 拷 h2 行亮度与 h2/2 行色度，YUY2 拷 h2 行；源面的行距（D3D11 映射的 `RowPitch`）里多出的填充不读。`MFCreate2DMediaBuffer` 把 NV12 的行距按 64 字节向上对齐（228 给 256；2,560 已是 64 的倍数），`GetContiguousLength` 仍是名义的 w2*h2*3/2，`GetMaxLength` 按对齐后的行距算；下游经 `IMF2DBuffer::Lock2D` 取实际行距。
- `mjpgtool devprobe -own` 采用这条路径并打印选中的 DXGI 适配器序号；电脑上没有适配器报 MJPEG 解码 profile，读到 `DEVPROBE own: none (no adapter reports an MJPEG decode profile)`。`mjpgtool selftest` 的 `sys` 套件用真实 `MFCreate2DMediaBuffer` 核对逐行拷贝，用一张模拟的适配器读数表核对选适配器。

### 锁与回收

两层锁，次序固定为 MFT 对象锁 → 引擎锁：

- 引擎锁保护槽位簿记、解码调用、输出纹理池与设备；`SetInputType`、`SetOutputType`、关闭与设备更换都在对象锁之下再取它。
- 没有第三把锁：跟踪样本的分配器与每槽的状态对象建池时定、之后不变，不需要锁。

样本的归还靠 `IMFTrackedSample` 的回调。`mfplat.dll` 的跟踪样本有四条行为决定了池的写法（电脑实测，Windows 10.0.26100 的 `MFCreateTrackedSample`）：

- 回调只在样本与它的缓冲都没有外部引用之后到达：有任何一份样本引用留着（例如池自己留一份），或另有一份缓冲引用留着（例如池为该层另持一份 `IMFMediaBuffer`），下游放掉样本也不回调。
- 跟踪是一次性的：回调之后样本不再被跟踪，回调里没有人取它的引用时样本即被删除；已装跟踪时再调 `SetAllocator` 返回 `MF_E_NOTACCEPTING`；`SetAllocator(NULL, NULL)` 返回 `E_POINTER`，解不掉已装的跟踪。
- `SetAllocator` 对回调对象与 state 各加一次引用，持有到回调结束。
- 回调在 Media Foundation 的工作队列线程上到达，不在放掉引用的线程上。

池按说明页"每帧取到可用面之后 `SetAllocator`，用回调记录哪些面可用"的次序 [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:118-122] 工作。说明页与 EVR 呈现器的写法是每个面建一次样本、回调里把样本放回可用队列复用 [参考: ext-src\ms-win32-medfound\desktop-src\medfound\how-to-write-an-evr-presenter.md:754-760]；本池不复用样本（理由见"输出纹理池"一节），可用队列里放的是缓冲：

1. 池里闲着的槽持有该层的缓冲；池销毁时直接放掉。
2. 每次交出时新建一个跟踪样本、装上该槽的缓冲、装跟踪（state 是每槽一个的小对象：槽号、池代号与引擎），然后槽放掉自己那一份缓冲引用、置空，缓冲只由样本持有（否则回调不到达，见上面第一条）。建样本、装缓冲或装跟踪失败时写 `MjdDecode create-sample`、`add-buffer` 或 `set-allocator` 一行，缓冲留在槽里，这一帧按丢帧处理。
3. 下游放掉样本与它此刻装着的缓冲的全部引用时分配器回调到达：经 `IMFAsyncResult::GetObject` 取到样本，取它的第 0 个缓冲，放掉样本（样本随即删除）。在引擎锁外对取回的缓冲取 `IMFDXGIBuffer`，读 `GetResource(IID_ID3D11Texture2D)`（加的引用当场放掉，只留地址比对）与 `GetSubresourceIndex`；在引擎锁里核对纹理是本池的纹理、层号等于槽号，相符才把缓冲放回该槽，然后标成空闲并计数，不调 D3D11。池重建过时（池代号不符）缓冲只放掉、不入新池。回调里再挂一个客户端通知（异步处理用它再发一次 `METransformNeedInput`）。
4. 下游在放掉样本之前改过缓冲表时，回调照样到达（电脑实测 mfplat）：`RemoveAllBuffers` 之后样本里没有缓冲；`RemoveAllBuffers` 再 `AddBuffer` 自己的缓冲之后，取回的是下游的缓冲（下游自己还留着那块缓冲时，回调等它放掉才到达）。没有取回缓冲时槽只标空闲；取回的不是本层的缓冲时放掉它、写一行 `MjdSampleGone foreign-buffer`（槽号、池代号、不符的一项与读到的值、应有的值），槽同样只标空闲。外来缓冲因此不会进槽：否则下一帧解进本层纹理，交出的却是外来缓冲。
5. 槽里没有缓冲时，下次取槽（`MjdPoolAcquire`，解码之前）按该层重建一个 DXGI 缓冲。重建失败时写 `MjdPoolAcquire create-surface-buffer`（`MFCreateDXGISurfaceBuffer` 返回失败，或返回 `S_OK` 而缓冲为空，同一原因只写第一次），该槽保持空闲，取槽接着试下一个空闲槽：某一层持续无法创建缓冲时其它层仍然可用，不会此后每帧都丢。空闲槽全都备不好缓冲时取槽返回第一次失败的 HRESULT，这一帧不解、按丢帧处理（`ProcessInput drop-slot-buffer`，解挂起帧时写 `SetOutputType suspended-slot-buffer`）。单测的测试池没有纹理可建，写 `MjdPoolAcquire no-buffer`；测试池核对取回的缓冲时比的是交出时记下的缓冲地址（不持引用），本池缓冲删除后外来缓冲恰好分到同一地址时无法识别，真实的池不用这一项。
6. 边界：下游用 `RemoveBufferByIndex` 取下本池的缓冲、自己留着，再放掉样本时，回调当即到达、样本里没有缓冲（电脑实测 mfplat），槽会为同一层重建缓冲；解码器随后可能写这一层，覆盖下游仍在读的内容。下游留用取下的缓冲超出了跟踪样本"放掉样本即归还"的用法，本池不防这种用法。
7. 已交出的样本在池销毁之后仍会回调，用到引擎：已交出的样本持有分配器，分配器持有客户端通知，客户端通知就是 MFT 对象（持有它的一份引用），MFT 对象与内嵌的引擎因此活到全部回调结束。单测自建的引擎没有这一层，单测在放掉引擎之前等回调结束。

`MFT_MESSAGE_COMMAND_FLUSH` 与 `Shutdown` 放掉待取队列里的样本时，槽同样经回调归还。

### 一帧

1. `IMFDXGIDeviceManager::TestDevice`：设备换了按"设备更换"一节的次序重建；池重建过时，这一帧从新池重新取槽（见"设备更换"一节）。
2. `MjdEnsureDecoder` 按本帧的采样、尺寸与输出格式建解码器，取该槽该 profile 的输出视图。
3. 图像参数填 `statusReportFeedbackNumber`：引擎从 1 起每帧加 1，回绕时跳过 0（`0xFFFFFFFF` 之后是 1）。
4. `ID3D11VideoContext::DecoderBeginFrame`。
5. 四类缓冲各取一次、填好、放回：图像参数 64 字节、量化矩阵 512 字节（有 DQT 时）、霍夫曼表 2,176 字节（有 DHT 时）、码流 `Bytes` 字节。同一类缓冲在一次提交之前只取一次；取到的缓冲小于需要的字节数时按失败返回。
6. `SubmitDecoderBuffers` 交全部描述（`BufferType` 与 `DataSize`）。
7. `DecoderEndFrame`。

失败处理：`DecoderBeginFrame` 之后的任一步失败都调用一次 `DecoderEndFrame` 收尾，这一帧按丢帧处理（异步处理只计数），槽位当场归还；每一步写一行原因（步骤名、缓冲名、大小或 HRESULT）。成功时 `MjdDecode` 交给调用方一个新建的样本（装着该槽的缓冲、已装跟踪），样本归还前槽一直占着。

### 设备更换

`TestDevice` 返回 `MF_E_DXGI_NEW_VIDEO_DEVICE` 时按说明页的次序重建：关设备句柄、放掉解码器（profile、宽、高、输出格式四项缓存一并清空）、纹理池与视图、重开句柄、重新读能力、按 `MjdPoolCreate` 时记下的 `PoolFormat`、`PoolWidth`、`PoolHeight` 复核当前输出类型、重建池，计数 `device_changes`。重开用的是同一个设备管理器（它的引用先扣住）；没有能力读数且尚未协商池时只重开；已有池参数时，即使上一次读数失效，也重新读能力、复核输出并恢复池与回收通知，没有池时用能力读数时的尺寸、只核能力。新设备读不出能力，或不再给出当前输出类型（NV12 看 4:2:0 的 NV12 位、YUY2 看 4:2:2 的 YUY2 项）时，`CapsValid` 作废、写一行原因并返回 `MF_E_UNSUPPORTED_D3D_TYPE`；池建不回来时也同样返回它。面向客户的 `MEError` 由 `ProcessInput` 上报（异步处理一节）。

重建发生在 `MjdDecode` 里时，这一帧进来时已取到旧池的一个槽；新池的槽都是空闲的，沿用旧槽号会让下一帧取到同一个槽、两帧写同一层纹理。因此 `MjdDecode` 发现池代号变了时从新池重新取一个槽、标成忙，并把调用方给的槽号改成新槽号（调用方按它拷贝系统内存与写日志），写一行 `MjdDecode ... the frame moves from slot <旧> of pool <旧代号> to slot <新> of pool <新代号>`；新池没有空槽时写 `MjdDecode device-change-no-slot` 并按丢帧处理。旧池的槽随旧池作废，旧池已交出的样本归还时按池代号只放掉缓冲。

### 设备丢失

`TestDevice` 报设备更换的前提是有人对设备管理器调用过 `ResetDevice`：客户换设备时由客户调（说明页的次序见上一节）。超时恢复（TDR）与整卡重启之后旧设备句柄上的调用一律回 `DXGI_ERROR_DEVICE_REMOVED` （开发板实测：见 `docs/external/dxgkrnl/tdr.md` 的"结束"一行），`TestDevice` 不会替谁换设备，因此需要另有一条判定：一帧失败时先看这一次失败是不是设备丢失，再决定这一帧怎么处理。

判定由纯函数 `MjdLostKind(hr, removedReason)` 给出：`hr` 是 `DXGI_ERROR_DEVICE_REMOVED`（0x887A0005）、`DXGI_ERROR_DEVICE_HUNG`（0x887A0006）、`DXGI_ERROR_DEVICE_RESET`（0x887A0007）或 `DXGI_ERROR_DRIVER_INTERNAL_ERROR`（0x887A0020）之一，或 `ID3D11Device::GetDeviceRemovedReason` 回失败码时判为设备丢失 [SDK: shared\winerror.h:59387、59396、59406、59444] [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\d3d11
f-d3d11-id3d11device-getdeviceremovedreason.md]；其余失败（`E_FAIL`、`E_INVALIDARG`、`E_OUTOFMEMORY`、`MF_E_INVALIDMEDIATYPE` 等）不是设备丢失，照旧按丢帧处理。`MjdLostDevice` 取一次当前设备的 `GetDeviceRemovedReason` 再问 `MjdLostKind`，并多一条：自建设备在上一次重开失败之后是关着的，此后每一帧的任何失败都按设备丢失处理，否则重开失败之后就再没有人去重开。

判定为设备丢失之后按两种情形处理，两种都丢弃这一帧并给下一个输出设不连续标记：

- 自建设备（`OwnDevice` 为 1，没有客户的设备管理器）：重开设备的一方就是本 MFT。`MjdReopenOwnDevice` 先放掉旧设备、解码器与池，再按 `MjsOpenOwnDevice` 的规则重新选适配器（`MjsReopenOwnDevice`：客户写了 `MFT_ENUM_ADAPTER_LUID` 而重启之后那个 LUID 已经不在了时，退回按 DXGI 次序取第一个报 MJPEG 4:2:0 且收 NV12 的适配器并写一行原因 [推断]），重新读能力、复核当前输出类型，按池建时记下的参数重建池，计数 `device_changes`。每次重开都新建 DXGI 工厂、重新枚举适配器：设备移除之后要重新枚举，旧工厂列出的适配器不再可信 [参考: ext-src\ms-dxgi-swapchain\d3d10-graphics-programming-guide-dxgi.md:67]。重开失败时不改 `RebuildHr`，引擎回到"设备关着、没有池"的一致状态（`Open` 为 0、`OwnDevice` 仍为 1、池参数与池的回收通知都留着），停止要输入，由对象的线程池定时器隔 1 秒（`MJD_REOPEN_INTERVAL_MS`）再试一次，直到设备回来；重开成功之后恢复要输入，下一帧照常解码，客户不必重新协商。失败的三条路（读不出 MJPEG 能力、不再给出当前输出、池建不回来）走同一条复位：不复位时 `Open` 停在 1 而 `Slots` 停在 0，前置重开不再进入、要输入的判定又因为"设备开着"而拦住，流就永久停住而且不发任何事件。池的回收通知也必须留下：失败时它随旧池一起被放掉，下一次重建成功的池若拿到空通知，下游归还样本之后就不再要输入。这一路不报 `MEError`：设备是本 MFT 自己换的，客户手上的样本与类型都没变。
- 客户的设备管理器（`MFT_MESSAGE_SET_D3D_MANAGER` 交来）：本 MFT 手里没有 `resetToken`，不能替客户换设备 [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfobjects
f-mfobjects-imfdxgidevicemanager-resetdevice.md:76-80]。因此发一次 `MEError` 并停止要输入，等客户换设备。事件状态总是四个 DXGI 设备失效码之一（纯函数 `MjdLostStatus`）：这一步的 HRESULT 是失效码时取它，否则取设备的 `GetDeviceRemovedReason`，移除原因是失效码以外的失败码（说明页列出 `DXGI_ERROR_INVALID_CALL`）时取 `DXGI_ERROR_DEVICE_REMOVED`。`MEError` 的说明页只规定状态是"失败那一步的错误码" [参考: ext-src\ms-win32-medfound\desktop-src\medfound\meerror.md:11]，而已移除设备上的调用按 DXGI 的规定读作 `DXGI_ERROR_DEVICE_REMOVED`、详情由 `GetDeviceRemovedReason` 给出 [SDK: shared\winerror.h:59387] [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\d3d11\nf-d3d11-id3d11device-getdeviceremovedreason.md:62-72]；开发板实测 GPU 设备重启时 `SubmitDecoderBuffers` 回的是 `E_FAIL`（0x80004005）、移除原因 0x887A0005，原样报 `E_FAIL` 时客户分不出这是设备丢失，不会去重建设备。客户换设备的动作是交来另一份设备管理器（`MFT_MESSAGE_SET_D3D_MANAGER`，指向另一份管理器：清掉已报过 `MEError` 的标记，客户重新设输入与输出类型之后——`SET_D3D_MANAGER` 已经把设备关掉，`SetInputType` 才会按新管理器重开设备，`SetOutputType` 这时才建得出池——池按新设备建好之后恢复要输入）或重新协商之后发 `NOTIFY_START_OF_STREAM`（同样清标记并恢复要输入），两处都要重新设输入与输出类型。恢复的位置不是 `TestDevice` 报 `MF_E_DXGI_NEW_VIDEO_DEVICE`：停止要输入之后不会再有帧，`ProcessInput` 不再进入，`TestDevice` 也就不会再被问到，那条路在这一状态下不可达 [推断]。逐帧静默丢帧时客户可能一直不换设备，所以必须让客户知道；说明页与六个接口页都没有写解码器自己发 `MEError` 的时机，这一条是按"客户只有知道设备丢失才会去换"推断的 [推断]。
- 自建设备还有一条：重开失败之后引擎是关着的、池也没有，这时要输入只会让客户送来一帧、本 MFT 再丢一帧——客户按需要输入送帧，一秒之内就把整段码流送完、全部丢掉，下一次重开又要等下一帧来触发。因此重试不靠帧触发：等设备回来期间（`WaitingDevice` 为 1）`mjd_maybe_need_input` 不要输入，客户硬送的帧回 `MF_E_NOTACCEPTING`、不触发重开；重试由对象创建时建好的线程池定时器（`CreateThreadpoolTimer`）执行，每次在对象锁里调一次 `MjdReopenOwnDevice`，成功时恢复要输入（有挂起的帧时先解它），失败时再排下一次。`FLUSH` 与 `NOTIFY_START_OF_STREAM` 不取消等待、也不当场重开；`SET_D3D_MANAGER` 交来客户的管理器时取消等待（设备从此归客户）。`Shutdown` 取消定时器并在锁外等正在执行的回调结束（`WaitForThreadpoolTimerCallbacks`），对象最终释放时同样等过再关定时器，回调因此不会用到已释放的对象 [SDK: um\threadpoolapiset.h:217、226、243、251]。

自建设备的重开失败了还要看它是哪一种失败，两类分开处理（纯函数 `MjsReopenKind`，输入是失败的一步、那一步的 HRESULT 与选适配器的各行读数）：

| 重开失败的一步 | 类别 | 处理 |
|---|---|---|
| DXGI 列不出能渲染、不是间接显示设备的硬件适配器 | 设备还没有回来 | 这一帧丢弃，停止要输入，定时器隔 1 秒再试，成功之后恢复要输入 |
| 候选适配器都建不出设备，或 `MjdOpen` 失败 | 设备还没有回来 | 同上 |
| 选中的适配器上建设备失败（`mjs_open_chosen`） | 设备还没有回来 | 同上 |
| 重开之后读能力失败，失败码按 `MjdLostKind` 判为设备丢失 | 设备还没有回来 | 同上 |
| 池建不回来 | 设备还没有回来 | 同上 |
| 至少一个候选适配器建出设备、读出能力，但都不报 MJPEG 4:2:0 且收 NV12 | 设备回来了，不再给出当前输出 | 与设备更换一路相同：发一次 `MEError`（`MF_E_UNSUPPORTED_D3D_TYPE`）、停止要输入，等客户重新协商 |
| 重开之后能力读数不含本尺寸的 MJPEG | 设备回来了，不再给出当前输出 | 同上 |
| 重开之后不再给出当前输出类型（`output-type-changed`） | 设备回来了，不再给出当前输出 | 同上 |

理由：设备丢失之后由本 MFT 自己重开，是因为"re-create the device and continue"的一方是本 MFT；设备还没有回来时客户无法处理，报 `MEError` 只会让管线停下，因此继续重试，原因行写出失败的一步与 HRESULT（`step=<select|open|caps|pool>`），同一个原因只写第一次、之后计数。设备回来之后不再给出当前输出，原因是配置变了（例如 `VideoJpeg` 被关、选到了别的适配器），重试不会改变结果；只有客户重新协商才能继续，这与设备更换一路的处境相同，因此按同一规则报 `MF_E_UNSUPPORTED_D3D_TYPE`，客户看到的行为一致。恢复的触发也与设备更换一路相同：重新设输入类型（按选适配器的规则重新自建设备）、重设输出类型（建池），再发 `NOTIFY_START_OF_STREAM`；`SetOutputType` 与 `NOTIFY_START_OF_STREAM` 两处都会清掉已报 `MEError` 的标记并恢复要输入。

池建不回来归入"设备还没有回来"，这是两条路唯一不同的一行：设备更换一路对它报 `MEError`，因为那份设备属于客户；自建设备由本 MFT 持有，重启刚结束时的分配失败可能是暂时的。

限制：GPU 设备停用之后不再回来时，自建设备一路每秒重试一次、一直不要输入，直到客户停流（`Shutdown` 时写一行 `the own device was not back after <毫秒> ms and <次数> reopen attempt(s)`）。DXGI 只要求设备移除之后重新枚举适配器，没有给出重试的间隔与上限 [参考: ext-src\ms-dxgi-swapchain\d3d10-graphics-programming-guide-dxgi.md:67]，因此 1 秒的间隔没有出处、不设总上限，只记录：重开成功的一行写出从丢失起等了多少毫秒、试了几次。开发板实测整卡重启之后约 0.7 秒本 GPU 带着新的 LUID 回到枚举里，期间 DXGI 一个硬件适配器都列不出来。

### 单测注入

`MjdSetTestCalls`、`MjdSetTestFactory`、`MjdSetTestDevice`、`MjdTestPool`、`MjdSetTestSystemCopy`、`MjdSetTestPoolResult`、`MjdSetTestRealReopen`、`MjdSetTestAdapters` 八个入口只给单测用：把解码调用面换成模拟的 `ID3D11VideoContext`、把建解码器换成模拟工厂、把设备更换与能力读数换成模拟设备（`MJD_TEST_DEVICE` 的 `Test`/`Open`/`Caps`）、建一个没有纹理的池。测试池的分配器、槽状态与客户端通知与真实的池是同一段代码（`mjd_pool_tracking`），每槽一块 `MFCreateMemoryBuffer` 建的内存缓冲代替纹理层，交出与归还因此与真实的池同一条路径；模拟设备报更换时测试池按原份数重建。`mjpgdec.c` 的 `MjdTestObjectPool` 在对象内嵌的引擎上建测试池并挂上对象的样本回收回调，异步单测取到的样本因此按真实的跟踪回调归还。`mjpgtest_dev.h` 的模拟对象按真实虚表布局填六个方法与 `IUnknown`，其余方法记一行并返回 `E_NOTIMPL`。`mjpgtool devprobe` 用真实路径：在每个硬件 DXGI 适配器上建设备与设备管理器，调用 `MjdOpen` 与 `MjdCaps(1280, 720)`，打印 `DEVPROBE adapter=<序号> vendor=<厂商号> mjpeg420=<0|1> mjpeg422=<0|1> mjpeg444=<0|1> yuy2=<0|1> hr=<HRESULT>`。电脑上没有显卡报 MJPEG 解码 profile 时三个全 0、`hr` 是 `MF_E_UNSUPPORTED_D3D_TYPE`，这是真实解码只能在开发板上运行的一次读数。`MjdSetTestSystemCopy` 把自建设备的系统内存拷贝（`MjsCopyToSystem`）换成模拟实现：电脑上没有纹理可拷，自建设备一路的交付与设备丢失的判定靠它走完。`MjdSetTestPoolResult` 让测试池按给定的 HRESULT 失败：重开设备之后池建不回来这一条失败路径只能靠注入，用它核对失败之后引擎的状态复位与池的回收通知。`MjdSetTestRealReopen` 让装了模拟设备时的重开整段走真实路径：`MjdOpen`、`MjdCaps` 与 `MjsReopenOwnDevice` 都调真实的实现（解码调用面与设备更换的模拟不变），因此单测走到"逐个适配器建设备、读能力、按类型选"那一段。电脑上的硬件适配器都建得出设备、都不报 MJPEG 4:2:0，真实重开因此失败在选适配器一步，按上面的表属于"设备回来了，不再给出当前输出"。`MjdSetTestAdapters` 把一轮的选适配器读数换成注入的 `MJD_ADAPTER` 行：`mjs_open_own_device` 因此不再枚举 DXGI、不查类型位、不逐个适配器建设备，而选适配器的判定、失败的一步与分类仍走真实的那一段代码；没有 MJPEG 解码 profile 的电脑上，"设备还没有回来"的两条路（没有候选、候选建不出设备）靠它走到，原因行因此写出 `step=select`。选中的一行在模拟设备上打开（`MjdOpen` 不带管理器，引擎的 LUID 记为那一行的），因此"缺席之后带着新的 LUID 回来、重开成功"这一路也在电脑上走到；定时器线程与测试线程都会读这张表，单测换表时持有引擎锁。`mjpgtool devprobe -own` 走没有设备管理器时的自建设备路径（`MjsOpenOwnDevice`），打印选中的适配器序号，没有适配器报 profile 时打印 `DEVPROBE own: none (no adapter reports an MJPEG decode profile)`。

编 `mjpgtool` 时（`MJD_TOOL`）对象里的 `SetInputType` 不建自建设备：电脑上没有报 MJPEG 解码 profile 的适配器，无法创建会让每个异步用例都在 `SetInputType` 上失败；自建设备路径由 `devprobe -own` 直接调用 `MjsOpenOwnDevice` 核对，DLL 在电脑上的拒收由 `mjpgprobe -manager none` 核对。


## 异步处理

`ProcessInput`、`ProcessOutput` 与 `ProcessMessage` 的各条消息按异步 MFT 的规则实现 [参考: ext-src\ms-win32-medfound\desktop-src\medfound\asynchronous-mfts.md:89-148]。对象一次只在途一帧：发一个 `METransformNeedInput` 之后，只有收到对应的 `ProcessInput` 才解码；输出未取走时不再要输入。背压因此有两层：需要输入的计数（0 或 1）与输出纹理池的空槽数。

### 需要输入

1. `NOTIFY_START_OF_STREAM` 之后，池里有空槽、没有未取出的输出、没有挂起等待格式变化的一帧、不在等自建设备回来（"设备丢失"一节）时，发一个 `METransformNeedInput`。事件数据是 `VT_EMPTY`，流号 0 写在必需的属性 `MF_EVENT_MFT_INPUT_STREAM_ID` 里 [参考: ext-src\ms-win32-medfound\desktop-src\medfound\metransformneedinput.md:21-33]；`METransformDrainComplete` 同样带这一项 [参考: ext-src\ms-win32-medfound\desktop-src\medfound\metransformdraincomplete.md:21-33]。
2. `ProcessInput` 消耗这个计数；没有对应的需要输入、或不在 `START_OF_STREAM` 之后、或正在排空时返回 `MF_E_NOTACCEPTING`。
3. `NOTIFY_END_OF_STREAM` 把计数清零，之后不再发需要输入；`COMMAND_DRAIN` 与 `COMMAND_FLUSH` 同样清零并停在"不可要输入"，直到下一个 `NOTIFY_START_OF_STREAM`。
4. 交出一个输出样本之后，若还有空槽就发下一个需要输入；下游放掉一个样本（样本回收回调）也再判定一次。没有空槽时不发，这就是客户端不归还样本时的背压。

### `ProcessInput`

1. 取样本的连续缓冲（`ConvertToContiguousBuffer`）并锁定，交给 `MjpParse`。
2. 每帧之前调一次解码引擎的 `MjdTestDevice`：设备换了由引擎按"设备更换"一节的次序重建；重建之后新设备不再给出当前输出类型时，向客户发 `MEError`，事件状态是 `MF_E_UNSUPPORTED_D3D_TYPE`，这一帧丢掉、不再要输入（引擎已经把 `device_changes` 计数加 1）。
3. 设备丢失（见"设备丢失"一节）的帧不按普通丢帧处理：自建设备由引擎当场重开一次，成功时照常要输入，设备还没有回来时这一帧丢弃、停止要输入，由定时器每秒再试、回来之后恢复要输入；用客户的设备管理器时发一次 `MEError`、停止要输入，等客户换设备（客户交来另一份设备管理器，或重新协商之后发 `NOTIFY_START_OF_STREAM` 时恢复要输入）。日志一行 `ProcessInput met a lost DXGI device`（原因 `device-lost`，同一轮只写一行），没有空槽或解码失败的行都不写。
4. 解析拒绝、没有空槽、提交失败的帧按丢帧处理：写一行原因（字段与取值或 HRESULT），`dropped` 加 1，下一个交给客户的输出样本设 `MFSampleExtension_Discontinuity`，`ProcessInput` 返回 `S_OK` 并立即再发一个需要输入。MJPEG 只有帧内压缩，丢一帧之后可以继续（[参考: ext-src\ms-win32-medfound\desktop-src\medfound\basic-mft-processing-model.md:161]）。
5. 成功时取一个空槽、`MjdDecode`，把引擎交出的样本放进待取队列，拷输入样本的时间与时长（输入没有的项不设、不臆造：样本是新建的，`GetSampleTime`、`GetSampleDuration` 回 `MF_E_NO_SAMPLE_TIMESTAMP`、`MF_E_NO_SAMPLE_DURATION`），只在不连续时写 `MFSampleExtension_Discontinuity` = 1（缺失即连续），发 `METransformHaveOutput`。
6. 样本的 EOI 之后紧接着又是 SOI 时只解第一张，写一行 `second-image` 原因并计数，不按丢帧算。

### `ProcessOutput`

- `pOutputSamples` 或 `pdwStatus` 为空时返回 `E_POINTER`，写一行 `ProcessOutput null-pointer`（写出哪个参数为空）。这一判定在加锁与改状态之前：已发的 `METransformHaveOutput` 已被客户消耗、待取的输出留在队列里，客户传好参数再调一次即可取到。依据：`pOutputSamples` 是 `[in, out]`（调用方分配的数组），`pdwStatus` 是 `[out]`，说明页都没有写可以为空 [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mftransform\nf-mftransform-imftransform-processoutput.md:66-72] [SDK: um\mftransform.h:358]；微软的示例传 `&dwStatus` [参考: ext-src\ms-win32-medfound\desktop-src\medfound\encoder-example-code.md:383]；上游 mesa 的编码 MFT 对空的 `pdwStatus` 回 `E_POINTER` [参考: ext-src\mesa-main\src\gallium\frontends\mediafoundation\mftransform.cpp:2776]。
- 只对应已发的一个 `METransformHaveOutput`：没有待取的输出时返回 `E_UNEXPECTED`；客户预先给了 `pSample` 时返回 `E_INVALIDARG`（本 MFT 用 `MFT_OUTPUT_STREAM_PROVIDES_SAMPLES`）。不返回 `MF_E_TRANSFORM_NEED_MORE_INPUT`。
- 交出样本之后发下一个需要输入；正在排空时，最后一个输出交出后发 `METransformDrainComplete`。

### 格式变化

- 一帧的 SOF 尺寸与当前输入类型不同时，更新输入类型的 `MF_MT_FRAME_SIZE` 与对象的宽高（可用输出类型随之改变），把这一帧的码流副本与时间挂起、不解码，发一个 `METransformHaveOutput`。客户的 `ProcessOutput` 得到 `MF_E_TRANSFORM_STREAM_CHANGE`，`dwStatus` 与 `pdwStatus` 都带 `MFT_OUTPUT_DATA_BUFFER_FORMAT_CHANGE`；客户 `SetOutputType` 之后，`SetOutputType` 解挂起的那一帧并仍然发 `METransformHaveOutput`。日志写一行 `formatchange old=<子类型> <宽>x<高> new=<子类型> <宽>x<高>`，计数 `format_changes`。
- 流结束后正式重设输入类型会取消尚未取走的格式变化通知，并释放挂起帧。若排空只在等待这项通知，此时发出 `METransformDrainComplete`。此后应答旧通知的 `ProcessOutput` 返回 `E_UNEXPECTED`。重新协商输出并启动流后正常请求输入。
- 挂起帧只在新输出类型协商成功后等待空槽。若此时池已满，下游归还样本后再解这帧并交付原时间戳。排空期间，客户取走该帧或重设输入取消它后才会收到 `METransformDrainComplete`。自建管理器重开后仍按系统内存方式交付。
- 当前输出是 YUY2 而这一帧不是 4:2:2 时按同一机制挂起，并把"只给 NV12"置上：此后可用输出类型只有 NV12 一项，再来 4:2:2 帧也不切回 YUY2（客户需要时可以重新协商输入类型）。输出是 NV12 时采样变化只让引擎换解码 profile，不报格式变化。

### 排空、清空与标记

- `COMMAND_DRAIN`：待取队列里的输出仍然发完；队列空且没有挂起帧时当场发 `METransformDrainComplete`，否则等最后一个输出交出时发；其间不发需要输入。排空完成后的下一个输出样本设不连续标记。说明页规定 `DrainComplete` 在最后一个 `METransformHaveOutput` 之后发 [参考: ext-src\ms-win32-medfound\desktop-src\medfound\asynchronous-mfts.md:110-118]：已发 `HaveOutput` 而客户没有取走（例如 `ProcessOutput` 因空指针被拒）时，本 MFT 不再补发 `HaveOutput`，排空一直等这个输出被取走；客户在排空期间对那个已收到的 `HaveOutput` 再调一次 `ProcessOutput` 即可完成排空。
- `COMMAND_FLUSH`：丢掉挂起的帧与待取队列（样本交还池），需要输入的计数清零，直到下一个 `NOTIFY_START_OF_STREAM`。
- `COMMAND_MARKER`：在已经入队的 `METransformHaveOutput` 之后发 `METransformMarker`，事件值是消息的 `ulParam`；标记期间仍然要输入。

### 锁与事件

对象锁保护全部状态与两个队列；事件只攒在调用方的局部列表里（`MJD_EVENTS`），出锁之后才入队。样本回收回调经池的客户端通知到达，只在对象锁里重新判定一次需要输入，出锁后再入队。`Shutdown` 同样只把状态在锁里置好（`GetShutdownStatus` 因此立即回答完成），`IMFMediaEventQueue::Shutdown` 与汇总行在出锁之后调。理由：事件队列与下游回调可能同步回调进本对象的方法，锁内入队会自锁。两把锁的次序仍是对象锁 → 引擎锁（见"锁与回收"一节）。

### 设备更换与 `MEError`

设备更换发生在帧前或解码内部时，重开、能力复核或建池失败都会发出 `MEError`，事件状态保留引擎返回的 HRESULT。挂起帧恢复解码时也遵守这一规则。客户端重新协商输入和输出类型、成功建池，再发 `NOTIFY_START_OF_STREAM`。恢复前启动流会检查已打开的管理器；它再次报告设备更换时，按已协商的池参数恢复。仍不可用时，启动流返回重建错误。

## 设计选择

| 选择 | 理由 | 依据 |
|---|---|---|
| 注册写 `MFTFlags` = `0x4`（只有硬件标志），运行时在属性仓写 `MF_TRANSFORM_ASYNC` = 1 | 说明页规定注册时同步、异步、硬件三个标志互斥，硬件 MFT 只写硬件标志；与本项目编码 MFT 的注册同一口径 | [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\ne-mfapi-_mft_enum_flag.md:127]；[硬件 MFT](../hmft/platform.md) 的"系统枚举"一节 |
| 输出类型是 NV12、YUY2 两种，NV12 在前，不写 Intel 的私有 NV12 变体 | 私有变体是成对硬件编码器与解码器之间的私有连接格式，本驱动没有与之成对的硬件组件，不自造私有格式；NV12 对所有采样都能直接输出 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\hardware-mfts.md:123-132]；[JPEG 解码](../../d3d11-video/jpeg/reference.md) 的"六个 profile 的采样与输出"一节 |
| 注册值的属性仓写 `MFT_CODEC_MERIT_Attribute` = 0，运行时的属性仓不写；两处都写 `MF_SA_D3D11_AWARE` = 1 | 带 `MFT_ENUM_ADAPTER_LUID` 枚举解码器时，系统不列出没有优先级属性的硬件 MFT；没有优先级证书时写 0 以外的值会让 `ActivateObject` 失败，写 0 能激活。`MF_SA_D3D11_AWARE` 让拓扑在激活前知道本 MFT 收 D3D11 设备管理器 | [platform.md](platform.md) 的"按适配器枚举"一节；[硬件 MFT](../hmft/platform.md) 的"激活与优先级核验"一节；[参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:46-60] |
| `MFT_ENUM_HARDWARE_URL_Attribute` 等于友好名 | 与上游编码 MFT 同一口径，本驱动的 MFT 都用同一个 URL 取值方式 | `mft/mjpgdec/mjpgreg.h` 的常量；[MFT 注册](../registration/reference.md) |
| 注册只写设备相对的 `HKR`，片段另生成 `HKCR` 两节备用 | 设备相对的键能通过 `infverif /w`；开发板已证实适配器软件键下的注册能被枚举与激活 | [MFT 注册](../registration/reference.md)；`driver/rk3588gpu-mjpgdec-addreg.inf` |
| 用 C 手写 COM 虚表，不用 C++ 与 WRL | 本项目的用户态代码（垫片、探针、测试 MFT）都用 C；JPEG 头解析可与 `vdecprobe` 的 C 解析逐字段对照；没有模板展开，日志与调用次序都直接可见 | `mesa/tests/hmftprobe/hmfttest.c` 的写法；[参考: mesa\src\mesa-26.0.8\src\gallium\frontends\mediafoundation\mftransform.cpp] |
| 找不到 D3D11 配置时拒收类型，不做软件解码 | 硬件 MFT 的职责是把解码交给硬件；系统自带的 `MJPEG Decoder MFT` 已经是软件解码器，拓扑在本 MFT 拒收后选它 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supported-media-formats-in-media-foundation.md:63]；[platform.md](platform.md) |
| 自建设备选适配器时排除间接显示设备与不能渲染的适配器 | 开发板上有两个说明与厂商号都一样的适配器（本 GPU 与虚拟显示器），两者都报 MJPEG 解码 profile，只看读数会选到虚拟显示器那一个；项目的探针与工具都按适配器类型排除，MFT 按同一规则另写一份（不包含测试头） | [参考: mesa\tests\common\adapterpick.h:1-40]；[SDK: shared\d3dkmthk.h:1991、1998]；开发板实测类型值 `0x342`（虚拟显示器）与 `0x10b`（本 GPU） |
| 自建设备的重开失败按两类处理：设备还没有回来就停止要输入、由定时器每秒重试，设备回来了而不给出当前输出就报一次 `MEError` | 设备由本 MFT 自己持有，回来之前的失败客户无法处理，报错只会让管线停下；等待期间要输入只会让客户把码流送来丢掉，而靠帧触发的重试在码流送完之后就再没有机会（开发板实测：一秒之内 2978 帧全部丢弃、再没有第二次尝试）；回来之后的失败（关掉了 `VideoJpeg`、换到了别的适配器）重试不会改变结果，只有客户重新协商才有的解，与设备更换一路的行为一致 | [design.md](design.md) 的"设备丢失"一节；说明页的"设备更换"次序 |
| 在 `ProcessInput` 的调用线程上提交解码，不在自己建的工作线程上 | MJPEG 每帧独立、没有参考帧，提交本身不等 GPU；D3D11 的提交是异步的，下游取样本时由同一设备的次序保证完成。少一个线程就少一组锁的交错 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\basic-mft-processing-model.md:161] |
| 输出视图每层每 profile 建一个、解码时第一次用到时建 | 解码 profile 由每帧的采样定，`SetOutputType` 时还不知道；三种 profile 共用同一层纹理，视图按需建就不用为组合预先建全 | 说明页的"分配未压缩缓冲"一节（每层一个输出视图，`DecodeProfile` 与解码器一致） |
| 池每槽只留媒体缓冲，每次交出时新建跟踪样本、把缓冲转进样本，回调里取回缓冲、放掉样本 | 复用样本会把上一帧的时间、时长与下游写的属性带到下一帧，`IMFSample` 清不掉时间；跟踪样本的回调要等样本与缓冲都没有外部引用才到达、且一次性（电脑实测，见"锁与回收"一节），槽在交出期间因此不能另持缓冲；取回的缓冲按纹理与层号核对，不是本层的不进槽 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:118-122]；mesa 每帧新建输出样本 [参考: ext-src\mesa-main\src\gallium\frontends\mediafoundation\mftransform.cpp:1876]，另用每次新建的跟踪样本跟踪缓冲何时放掉 [参考: ext-src\mesa-main\src\gallium\frontends\mediafoundation\stats_buffer_manager.cpp:352-406]；[SDK: um\mfobjects.h] |
| 引擎另用一把锁，样本回收回调里不调 D3D11 | 回调在任意线程上到达；只改槽位簿记的一小段临界区让回调不会挡住解码，也不会与对象锁形成环 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:120-133] |
| 一次只允许一帧在途：输出未取走时不发需要输入 | 需要输入的计数只有 0 与 1 两个值，状态机与队列都简单；背压由池的空槽数兜住，客户端不归还样本时也不再有需要输入 | [参考: ext-src\ms-win32-medfound\desktop-src\medfound\asynchronous-mfts.md:91-96] |
| 尺寸与采样变化先把这一帧挂起，等客户 `SetOutputType` 之后在 `SetOutputType` 里解 | 变化之后的这一帧不能按旧池与旧解码器解；挂起能保住帧与时间，客户按 `MF_E_TRANSFORM_STREAM_CHANGE` 重新协商之后仍然得到它 | 说明页的"格式变化"要求异步 MFT 支持动态格式变化；`MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE` 已写在属性仓 |

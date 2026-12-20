# 系统建 DXGI 解码交换链的条件

本文件写 `IDXGIFactoryMedia::CreateDecodeSwapChainForCompositionSurfaceHandle` 在 DXGI 与 D3D11 运行时里做哪些检查、各在什么条件下失败，以及每一条由显示驱动的哪个回答决定。结论来自开发板上同版本映像的反汇编与公开符号，以及开发板的 ETW 与用户态驱动日志。驱动怎样建解码纹理与叠加平面，见[解码交换链](../../d3d-umd/present/decode-swapchain/README.md)与[多平面叠加呈现](../../d3d-umd/present/mpo-present/README.md)。

- 文档号：`EXT-D3RT-DSWAP`。

## 映像与依据的写法

| 映像 | 版本 |
|---|---|
| `dxgi.dll` | 10.0.26100.9444，ARM64 |
| `d3d11.dll` | 10.0.26100.9457，ARM64 |
| `dxgkrnl.sys` | ARM64，版本见 [dxgkrnl](../dxgkrnl/README.md#映像版本) |

- 本文件的结论按上表版本得出，换版本要重新核对。函数名取自微软公共符号。依据列写二进制与函数名，例如 dxgi `CDXGISwapChain::BindToDwm`。
- 开发板上的探针是 ARM64 程序，走的是映像里的 ARM64 代码，不是 ARM64EC 副本（符号名带 `$$h` 的那一份）。
- 本文件的检查在调到 dcomp 之前就结束，dcomp 没有反汇编。
- 标 [推断] 的结论由调用关系、字段的写入点与日志的先后次序推出，没有逐条指令核对。
- 头文件路径：`um/d3d11.h`、`shared/d3dkmthk.h`、`shared/ntstatus.h` 在 `if_re/packages/Microsoft.Windows.SDK.CPP.10.0.26100.1/c/Include/10.0.26100.0/`；`um/d3d10umddi.h`、`km/wdm.h` 在 `if_re/packages/Microsoft.Windows.WDK.x64.10.0.26100.6584/c/Include/10.0.26100.0/`。

## 建交换链的检查

按调用次序列出。每一行失败时，`CreateDecodeSwapChainForCompositionSurfaceHandle` 返回该行写的返回码；后面的行不再执行。

| 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 设备与工厂 | `CDXGIFactory::ValidateSwapChainSource` 校验 `pDevice`，失败时原样返回 | 无 | dxgi `CDXGIFactory::CreateDecodeSwapChainForCompositionSurfaceHandle` |
| `pDesc` 为空 | 返回 `DXGI_ERROR_INVALID_CALL`（`0x887a0001`） | 无 | 同上 |
| 解码缓冲不是 2D 纹理 | 对 `pYuvDecodeBuffers` 查询 `ID3D11Texture2D`，失败时原样返回 | 无 | 同上 |
| 纹理带共享标志 | `MiscFlags & 0x902`（`SHARED`、`SHARED_KEYEDMUTEX`、`SHARED_NTHANDLE`）不为 0 时返回 `DXGI_ERROR_INVALID_CALL`。应用自己不能把解码纹理建成共享的 | 无 | 同上；位值 `[SDK: um/d3d11.h:1251、1257、1259]` |
| 交换链的描述 | 宽、高、格式取自纹理，缓冲个数取纹理的 `ArraySize`，内部描述标成解码交换链，转入 `CDXGIFactory::CreateSwapChainImpl`；`CreateSwapChainValidate` 不通过时抛出错误码 | 无 | 同上；dxgi `CDXGIFactory::CreateSwapChainImpl` |
| 叠加能力 | `CDXGISwapChain::InitDirectFlip`：缓冲多于 2 个时，适配器支持叠加（经设备接口查询）就取所在输出的 `GetMultiplaneOverlayCaps`，`MaxPlanes >= 2` 时把交换链的"可叠加"字节置 1 | GPU 内核驱动经 `D3DKMTGetMultiPlaneOverlayCaps` 报的 `MaxPlanes` 不小于 2 | dxgi `CDXGISwapChain::InitDirectFlip` |
| 纹理已绑在别的交换链上，或已让出 | `CDXGISwapChain::SetDecodeBuffer` 调纹理的 `SetSwapChainInternal`：纹理已属于一个交换链、处于让出（offer）状态、或用过解码扩展时返回 `E_INVALIDARG`（`0x80070057`），DXGI 抛出 | 无 | dxgi `CDXGISwapChain::SetDecodeBuffer`；d3d11 `CResource<ID3D11Texture2D1>::SetSwapChainInternal`、`NDXGI::CResource::SetSwapChainInternal`。"让出"取自 `CContext::OfferResources` 写同一个状态字，"解码扩展"取自 `CDecodeContext::DecodeExtension` 写同一个状态字 [推断] |
| 解码交换链却不可叠加 | `CDXGISwapChain::BindToDwm` 开头：解码交换链且"可叠加"字节为 0 时直接返回 `E_INVALIDARG` | 同"叠加能力"一行 | dxgi `CDXGISwapChain::BindToDwm` |
| 缓冲不能建 NT 共享句柄 | `BindToDwm` 对每个缓冲调 `CreateSharedHandleInternal(NULL, 0x10000000, NULL, …)`，把句柄交给 dwm。只有建纹理时带共享创建参数的资源才能建句柄，否则 D3D11 运行时返回 `E_INVALIDARG` | 解码纹理要在建的时候被 D3D11 运行时自动改成共享，条件见下一节 | dxgi `BindToDwm`；d3d11 `NDXGI::CResource::CreateSharedHandleInternal`：资源的"可共享"字节为 0 时返回 `E_INVALIDARG`；d3d11 `NDXGI::CResource::CResource` 先把这个字节清 0，只在构造参数带一个非空的参数块时按这个参数块写它；同一分支在 `MiscFlags` 带 `SHARED_NTHANDLE`（位 11）时另写一个字节。把这个参数块认作共享创建参数是 [推断] |
| 绑定合成表面 | `NtBindCompositionSurface` 把表面句柄与缓冲交给 dwm；失败时写一条 DXGI 日志事件 `JournalEntry`（"BindCompositionSurface"）后返回 | 无 | dxgi `BindToDwm`；`CModule::RecordJournalImpl` 写 `EventDXGIJournalEntry` |
| 建成 | 写 ETW 事件 `DXGIBindBackBuffersToDwm`；`FinalConstruct` 最后写交换链创建事件 | 无 | dxgi `BindToDwm`、`CDXGISwapChainApplicationClass::FinalConstruct` |

- 文档只写 `S_OK`、`E_OUTOFMEMORY`、`DXGI_ERROR_INVALID_CALL` 与"由设备类型决定的其它错误"，并要求每个子资源带 `D3D11_BIND_DECODER` `[参考: ext-src/ms-sdk-api-dxgi-yuv/nf-dxgi1_3-idxgifactorymedia-createdecodeswapchainforcompositionsurfacehandle.md:104-119]`。上表的 `E_INVALIDARG` 都来自 D3D11 运行时或 DXGI 内部的检查，文档没有写。

## D3D11 运行时自动把解码纹理建成共享的条件

`d3d11!CDevice::CreateTexture2D_Worker` 在校验通过之后、调用户态驱动建资源之前，对解码纹理逐条判断。全部成立时，它在描述里加 `MiscFlags |= 0x802`（`SHARED | SHARED_NTHANDLE`）与 `BindFlags |= 0x8`（`SHADER_RESOURCE`），再按共享资源的参数建：

| 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 纹理的描述 | 逐项判：绑定带 `DECODER`（`0x200`）、不带 `VIDEO_ENCODER`（`0x400`）；`MiscFlags` 不带 `0x902`；`CPUAccessFlags` 为 0；`ArraySize` 不大于 30；不是打开共享资源。有一项不成立就不改描述 | 无 | d3d11 `CDevice::CreateTexture2D_Worker`；位值 `[SDK: um/d3d11.h:1236]` |
| 适配器支持解码叠加 | 调 `NDXGI::CDevice::DriverSupportsDecodeMultiplaneOverlay`：发 `D3DKMTQueryAdapterInfo` 类型 35（`KMTQAITYPE_QUERY_MULTIPLANEOVERLAY_DECODE_SUPPORT`），回答 `Supported` 不为 0 才成立。查询失败时按不成立，并由 `CallAndLogImpl` 写一条 D3D11 日志事件 `JournalEntry`（`Message=QueryAdapterInfo`，`Code` 是 `D3DKMTQueryAdapterInfo` 的返回值）；查询成功而 `Supported` 为 0 时不写 | 这个查询没有对应的 DDI，dxgkrnl 自己回答：注册表 `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers` 的 `EnableDecodeMPO`（缺省 1）不为 0，且适配器的叠加支持字节不为 0 | d3d11 `CDevice::CreateTexture2D_Worker`、`NDXGI::CDevice::DriverSupportsDecodeMultiplaneOverlay`（类型 `0x23`），后者经 `CallAndLogImpl` 判返回值为负并调 `CModule::RecordJournal`；dxgkrnl `DxgkQueryAdapterInfoImpl` 类型 35 的分支读 `EnableDecodeMPO` 的缓存值；dxgkrnl `DXGADAPTER::ReadConfig` 查 `EnableDecodeMPO`，初值 1，写这份缓存；`[SDK: shared/d3dkmthk.h:2089、2398]`。那个字节是叠加支持一项是 [推断] |
| 主显示源有 YUV 叠加平面 | 取 `GetPrimaryVidPnSourceId`（不能是 -1），再调 `NDXGI::CDevice::GetMultiplaneOverlayCaps`，结果里的 `MaxYUVPlanes` 不为 0 才成立 | GPU 内核驱动对主显示源报的 `MaxYUVPlanes` 大于 0 | d3d11 `CDevice::CreateTexture2D_Worker`；`NDXGI::CDevice::GetMultiplaneOverlayCaps` 调 `D3DKMTGetMultiPlaneOverlayCaps`，把 `MaxYUVPlanes` 写进结果 |
| 格式支持叠加 | 取 `CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2)`，结果带 `D3D11_FORMAT_SUPPORT2_MULTIPLANE_OVERLAY`（`0x4000`）才成立。运行时只在用户态驱动的 `pfnCheckFormatSupport` 回答带 `D3D11_1DDI_FORMAT_SUPPORT_MULTIPLANE_OVERLAY`（`0x8000`）时给这一位 | 用户态驱动对 NV12 等解码格式的 `CheckFormatSupport` 报 `0x8000` | d3d11 `CDevice::CreateTexture2D_Worker`；d3d11 `CDevice::CheckFormatSupportImpl2` 调驱动，判位 15，置 `0x4000`；`[SDK: um/d3d10umddi.h:441；um/d3d11.h:6294]` |

- 前三条都成立、只缺第四条时，纹理仍然建成不共享的资源，`CreateTexture2D` 返回成功；失败要到建交换链时才出现，返回码是 `E_INVALIDARG`。
- 四条都成立时，用户态驱动的 `CreateResource` 收到的是 DDI 的值，不是上面的 API 值：`MiscFlags` 为 `0x2`（`D3D10_DDI_RESOURCE_MISC_SHARED`），`BindFlags` 为 `0x208`（`SHADER_RESOURCE | DECODER`）。`d3d11!APIMiscFlagsToDDIMiscFlags` 把 API 的 `SHARED`（`0x2`）与 `SHARED_KEYEDMUTEX`（`0x100`）都换成 DDI 的 `0x2`，不判 `SHARED_NTHANDLE`（`0x800`），这一位不传给驱动；DDI 的 `0x800` 是 `RESTRICTED_CONTENT`，与 API 的同值位无关 `[SDK: um/d3d10umddi.h:375、388]`。建 2D 纹理时 `CSafeDDIResource` 的构造调这个换算。两种 `BindFlags` 位 API 与 DDI 同值 `[SDK: um/d3d10umddi.h:337、348]`，运行时原样传 [推断]。

## `CheckOverlaySupport` 的回答从哪里来

`dxgi!CDXGIOutput::CheckOverlaySupport` 不调用户态驱动的叠加入口，按下表组合出标志：

| 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 输出的叠加能力 | 取输出的叠加能力（`D3DKMTGetMultiPlaneOverlayCaps`）；YUV 格式要求 `MaxYUVPlanes` 不为 0，RGB 格式要求 `MaxRGBPlanes` 不为 0，否则 `flags` 为 0 | GPU 内核驱动按显示源报平面数 | dxgi `CDXGIOutput::CheckOverlaySupport` |
| 格式的叠加位 | 对设备调 `ID3D11Device::CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2)`；不带 `0x4000` 时 `flags` 为 0 | 同上一节"格式支持叠加"一行 | 同上 |
| 两条都成立 | YUV 格式按叠加能力的 `0x200` 位置 `SCALING`（`0x2`）或 `DIRECT`（`0x1`）；RGB 格式按 `0x400` 位置 `SCALING` 或 `DIRECT` | 无 | 同上；标志值 `[参考: ext-src/ms-sdk-api-capture-dswap/ne-dxgi1_3-dxgi_overlay_support_flag.md:57-61]` |

- 浏览器只在 NV12 的 `CheckOverlaySupport` 报直接或缩放叠加时才建解码交换链 `[参考: ext-src/chromium-dcomp-swapchain/swap_chain_presenter.cc:776-779]`：它对每个输出取 NV12 等格式的 `CheckOverlaySupport`，NV12 的标志带 `DIRECT` 或 `SCALING` 时才把 NV12 定为叠加格式 `[参考: ext-src/chromium-dcomp-swapchain/direct_composition_support.cc:204-207、268-284]`。这一条与 D3D11 运行时的自动共享条件同取格式的叠加位。

## 开发板实测

- 开发板上的 `dxgi.dll`、`d3d11.dll`、`dxgkrnl.sys` 与上文反汇编的映像是同一版本的同一文件。
- `d3d11probe -dswap` 在开发板上建交换链失败，返回 `0x80070057`（探针输出 `TEST dswap SKIP hr=0x80070057 reason=CreateDecodeSwapChainForCompositionSurfaceHandle`）。
- 用户态驱动对 NV12 的回答是 `CheckFormatSupport: fmt=103 DXGI_FORMAT_NV12 fl101=1 -> caps=0xe0`，不带 `0x8000`。探针的 `CheckOverlaySupport(NV12)` 因此是 `flags=0x0`；同一输出的叠加能力是 `MaxPlanes=2 OverlayMaxRGBPlanes=2 OverlayMaxYUVPlanes=1`（DXGI 的 ETW 事件 `GetMultiplaneOverlayCaps`），不是 0。
- 解码纹理建成不共享的资源：用户态驱动日志 `video: CreateResource #1: fmt=103 960x540 array=4 decoder=1 … bind=0x200 misc=0x0`；D3D11 的 ETW 事件 `Texture2D` 的 `BindFlags=512 MiscFlags=0 UMResourceMiscFlags=0`。
- 建交换链的一段，DXGI 的 ETW 依次是：建交换链的 `Profile` 开始（事件号 2）、取适配器与输出的描述、`GetMultiplaneOverlayCaps`、交换链释放的 `Profile`（事件号 3）。没有 `DXGIBindBackBuffersToDwm`、交换链创建事件与 DXGI 的 `JournalEntry`；用户态驱动在两份纹理建成与销毁之间没有别的调用。失败落在上表"缓冲不能建 NT 共享句柄"一行 [推断]：失败发生在 `GetMultiplaneOverlayCaps` 之后、`DXGIBindBackBuffersToDwm` 之前；这一段里不写 ETW 的检查还有"纹理已绑在别的交换链上"与"解码交换链却不可叠加"两行，前者的三个条件对刚建的纹理都不成立，后者在 `MaxPlanes=2` 时不成立。
- 探针进程有 5 条 D3D11 的日志事件 `JournalEntry`（事件号 1820），原文都是 `Code=0xC0000034 Message=QueryAdapterInfo`，`Index` 依次为 63～59，时刻 15:30:34.6167、34.6810、35.02997、35.03000、35.03002。`0xC0000034` 是 `STATUS_OBJECT_NAME_NOT_FOUND` `[SDK: shared/ntstatus.h:2549]`。5 条都认作用户态驱动经 `pfnQueryAdapterInfoCb2` 读适配器键的 `REG_DWORD`、键里没有这个值：
  - 这条路径：`d3d11!NDXGI::CUMDAdapter::QueryAdapterInfoCB2` 把注册表查询换成 `KMTQAITYPE_QUERYREGISTRY`（48）经 `CallAndLogImpl` 发 `D3DKMTQueryAdapterInfo`，失败时写这条事件，再由 `CUMDAdapter::NTStatusToHResult` 把 `0xC0000034` 换成 `0x88760873`（`D3DDDIERR_INVALIDHANDLE`）交给驱动。dxgkrnl 的 `DxgkpQueryRegistry` 以标志 `0x114` 调 `RtlQueryRegistryValuesEx`，含 `RTL_QUERY_REGISTRY_REQUIRED`（"Fail if no match found" `[SDK: km/wdm.h:13975]`，WDK 包），失败码原样返回。
  - 对上驱动日志 [推断]：第 1 条在 `UMDOpenAdapter` 期间（34.586～34.645），是打开适配器时读 `RK_UMD_FL100`；第 2 条在其后、`KMDDeviceCreate` 之前，是 `GetSupportedVersions` 再读一次 `RK_UMD_FL100`；驱动日志这两处都写 `pfnQueryAdapterInfoCb2 returned 0x88760873`。后 3 条在 `IDXGIOutput_GetDesc` 之后、`CheckOverlayColorSpaceSupport` 之前，即探针取 `CheckOverlaySupport(NV12)` 时：DXGI 经 `CheckFeatureSupport` 第一次向驱动查询 NV12 的格式能力，驱动在这次回答里先读视频开关 `VideoDecodeH264`、`VideoDecodeHevc`、`VideoVpHw`（三次读），驱动日志在这一行 `CheckFormatSupport` 之前写视频能力汇总行，两个解码开关为 `missing`。次数、时刻与驱动日志的次序都对得上，没有剩下的条目归运行时自己的能力查询。
  - 运行时自己经 `CallAndLogImpl` 发 `QueryAdapterInfo` 的调用点及类型：`DriverSupportsDecodeMultiplaneOverlay` 35、`DriverSupportsOverlays` 20、`MPO3DDIsEnabled` 43、`PanelFitterEnabled` 40、`DriverSupportsIndependentFlip` 28、`IsXBOX` 27、`IsBadDriverVersionDisabledForHWProtection` 37、`CheckDirectFlipSupport` 19、`CContext::QueryEngineType` 25。这些调用失败时同样写 `Message=QueryAdapterInfo`。
  - 建解码纹理的一段（35.042 的 `CheckOverlayColorSpaceSupport` 到 35.048 解码纹理的 `Texture2D` 事件）没有 `JournalEntry`：上一节第二条（类型 35）与第三条里经 `CallAndLogImpl` 的查询都没有失败。这只排除"查询失败而不成立"；类型 35 回答的 `Supported` 值没有读到，第二条成立仍是推断，旁证是解码纹理建之前多出的一次 NV12 `CheckFormatSupport`（只有前三条成立时运行时才查询第四条）。
- 编译电脑（Windows 10.0.26100，x64 的 `dxgi.dll` 版本不同，只作旁证）的硬件适配器上同一探针：`CheckOverlaySupport(NV12)=0x00000000 flags=0x2`，交换链建成（`dswap swapchain 960x540 texture 960x540 slices=4 format=NV12 flags=FULLSCREEN_VIDEO restrict=none`）。

# 抓帧与回放的外部规则

本文件写抓帧与回放三项支持的外部规则：着色器注释在 DDI 表里的位置与参数、按 GPU 地址重建的接口与 DDI 版本门槛、应用特定驱动状态的 0113 入口、1094、建设备时取数据块与状态，以及本驱动的回答。本模块怎么做见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

每条按"系统的行为、对驱动的要求、依据、判定"写。判定分 `原文`、`推断`、`没有依据` 三档。

## 着色器注释

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 1 | 入口的位置 | 设备核心表从 0003 版起有 `pfnRetrieveShaderComment`，0109 版表里是第 83 项。运行时的调用方式与 PIX 一类抓帧工具有关。 | 装上真函数；不实现时由桩回答。 | `[SDK: um/d3d12umddi.h:2726-2727]` | 原文 |
| 2 | 参数 | 四个参数：设备、管线状态、文本缓冲、字符计数指针；计数是输入兼输出，包含结尾的 0，单位是 `WCHAR`。 | 第一次调用按空缓冲回答所需数；缓冲不够时写回所需数并回 `HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)`。 | 参数声明只有 SAL 标注 `_Out_writes_z_(*CharacterCountIncludingNullTerminator)` 与 `_Inout_`；说明页没有写两次调用的约定 | 没有依据（两次调用约定由 SAL 标注与 `pfnGetSupportedVersions` 的现有约定定下） |
| 3 | 文本的用途 | PIX 一类工具在抓帧文件里显示管线状态各段的说明，用途与显示 GPU 微码有关。 | 文本内容与格式由驱动定；运行时只按字符数取。 | 说明页只有参数名，没有写用途；PIX 的公开文档没有这一项的说明 | 没有依据 |

## 按 GPU 地址重建

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 4 | 取得对象的地址范围 | 抓帧工具经 `ID3D12PageableTools::GetAllocation` 从堆或资源取得 `D3D12_GPU_VIRTUAL_ADDRESS_RANGE`，记进抓帧文件。 | 驱动经 `pfnCheckExistingResourceAllocationInfo` 提供堆与资源的大小，系统按它填范围。 | "Existing DDI `CheckExistingResourceAllocation` will be used to retrieve heap and resource size during capture."（`[参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:39]`） | 原文 |
| 5 | 指定下一块分配的地址 | 回放工具经 `ID3D12DeviceTools::SetNextAllocationAddress` 指定下一次建堆或建资源用的地址；按线程生效，对象建出之后清除。 | 驱动按这个地址建分配；驱动看不到这个接口，它在运行时一侧。 | "Called right before creating a heap or resource ... will assign the VA for that object."；"The assignment is per-thread and is cleared after the object is created."（同文件第 155、166 行） | 原文 |
| 6 | 建设备时预留范围 | 回放工具经 `ID3D12DeviceFactory` 上的 `ID3D12Tools1::ReserveGPUVARangesAtCreate` 把范围追加进启动配置；`CreateDevice` 时这些范围经 `pfnCreateDevice` 交给驱动。范围可能不对齐、可能重叠。 | 驱动必须立即预留这些范围。本驱动按 64 KiB 取整、按地址堆裁剪并合并后逐条预留。 | "When calling `CreateDevice` ... these ranges will be passed into the driver during creation via `PFND3D12DDI_CREATEDEVICE_0109` which must immediately reserve them."；"Ranges ... are not processed in any way and may or may not be aligned ... and may or may not overlap"（同文件第 183、185 行） | 原文 |
| 7 | 非 0 的 `CreateAtVirtualAddress` | DDI 0109 给资源描述加上 `CreateAtVirtualAddress`；非 0 时只对堆与缓冲有效，放置资源的堆要在指定地址建出、资源的 GPU 地址必须等于给定值；无法建出时驱动要返回错误码，不能出错或触发 TDR。 | 收下非 0 地址并在该地址建出，或返回错误码。本驱动的能力 1087 报 1：堆与缓冲在给定地址建出，放置缓冲核对堆地址加偏移，纹理按资源类型拒绝。 | "A non-zero value for `CreateAtVirtualAddress` is only valid only for heaps and buffer resources."；"If the resource cannot be created at `CreateAtVirtualAddress`, then `CreateHeapAndResource_0107` *must* return an error code and not fault or trigger a TDR."（同文件第 44、48 行） | 原文 |
| 8 | DDI 版本门槛 | 功能锁在 DDI 0111：DDI 0109 只有字段，0111 才开放按地址重建。 | 本驱动报到 0118，门槛已过；运行时是否经过这条路径由能力 1087 决定，本驱动报 1。 | "While the DDI rev is on 109, RecreateAt functionality is gated behind DDI 0111."（同文件第 42 行） | 原文 |
| 9 | 工具接口的开发者模式 | 取设备工厂与建设备的样例注明要开发者模式。 | 回放工具一侧的条件；驱动不判断。 | "Get the device factory so that we can have access to Tools and create our own device, note needs developer mode"（同文件第 254 行） | 原文 |
| 10 | 只建堆时的地址 | 应用建 `ID3D12Heap` 时，运行时把堆描述与一份同宽的缓冲描述一起交下；堆描述本身没有地址字段。 | 地址只能经同一次调用交下的缓冲描述交下；只放纹理的堆上没有任何对象有 GPU 地址，按地址重建对它没有可观察的意义。 | `D3D12DDIARG_CREATEHEAP_0001` 没有地址字段 `[SDK: um/d3d12umddi.h:319-328]`，`TIER_1` 的注释只提资源描述 `[SDK: um/d3d12umddi.h:13397-13405]`；开发板实测运行时一起交下两份描述 | 推断 |

## 应用特定驱动状态

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 11 | 取状态的 API | `ID3D12DeviceTools::GetApplicationSpecificDriverState` 在抓帧时读出一段数据块；驱动不支持对应的 DDI 时回 `DXGI_ERROR_UNSUPPORTED`。这一项不受开发者模式限制。 | 驱动实现 0113 档的三项入口并在能力 1094 报真时才有数据块。本驱动报真。 | "The API will return DXGI_ERROR_UNSUPPORTED if the current driver doesn't support the corresponding DDI. The API is not restricted to developer mode."（`[参考: ext-src/DirectX-Specs/d3d/Application_Specific_Driver_State_v0_07.md:65]`） | 原文 |
| 12 | 交回状态的 API | `ID3D12Tools1::SetApplicationSpecificDriverState` 在回放时交回采集到的数据块；必须在进程里建任何设备之前调用，之后不能再改。 | 驱动在建设备时经回调取得数据块，并回答采用还是忽略。 | "must be called before any devices are created in the process. The blob cannot be changed once the device is created."（同文件第 82 行） | 原文 |
| 13 | 交回的开发者模式 | `SetApplicationSpecificDriverState` 只在 Windows 开发者模式下成功，否则返回失败码。 | 回放工具一侧的条件；驱动不判断。 | "can only succeed if Windows developer mode is enabled."（同文件第 86 行） | 原文 |
| 14 | DDI 入口与能力 | DDI 0113 在核心表尾追加取大小、取状态、查状态三项；能力 1094 的 `Supported` 回答驱动能否提供这段状态。报假时运行时不调用三项。 | 报真之前实现三项；报假时三项给确定答复，不能让设备被移除。 | "DDI rev 113 adds `pfnGetApplicationSpecificDriverStateBlobSize`, `pfnGetApplicationSpecificDriverState` and `pfnGetApplicationSpecificDriverBlobStatus`"（同文件第 121 行）；能力结构见 `[SDK: um/d3d12umddi.h:14351-14354]` | 原文 |
| 15 | 数据块与状态 | 数据块是匹配标识头（GUID 与版本）加驱动自定的不透明部分；状态枚举 `UNKNOWN` 1、`USED` 2、`IGNORED` 3、`NOT_SPECIFIED` 4。 | 报真时按这个结构写出数据块，并按交来的数据块回答状态。本驱动的数据块见 [design.md](design.md) 的"数据块"。 | "The outputted blob will be a `D3D12_SERIALIZED_DATA_DRIVER_MATCHING_IDENTIFIER` header followed by an driver-specific opaque blob"（同文件第 176 行）；枚举见同文件第 110～116 行 | 原文 |
| 16 | 建设备时取数据块 | 驱动经 `QueryAdapterInfoCB2` 以查询类型 `D3DDDI_QUERYADAPTERTYPE_APPLICATIONSPECIFICDRIVERBLOB` 取交回的数据块：旧运行时回 `E_INVALIDARG`；没有数据块回 `D3DDDIERR_NOTAVAILABLE`；有数据块回 `S_OK` 并写出数据块与大小；缓冲小于数据块时回 `E_NOT_SUFFICIENT_BUFFER` 并写回所需大小。 | 缓冲由驱动给足；按三种结果定下状态。 | "For existing runtimes, this returns `E_INVALIDARG`."；"For runtimes that don't have any application specific driver blob, this returns `D3DDDIERR_NOTAVAILABLE`."；"If the buffer size is less than the size of the application specific driver blob, then this function returns `E_NOT_SUFFICIENT_BUFFER`"（同文件第 169～173 行）；回调与结构见 `[SDK: um/d3dumddi.h:3407-3419]` | 原文 |
| 17 | 状态的三种取值 | 交回 `GetApplicationSpecificDriverState` 取出的数据块时驱动回 `USED`；交回随意的数据块时回 `IGNORED`；没有交回时回 `NOT_SPECIFIED`。 | 按此回答 `pfnGetApplicationSpecificDriverBlobStatus`。 | "If the test set `GetApplicationSpecificDriverState` returned "dummy" blob, the driver should return `BLOB_USED`."；"If the test set some random blob, the driver should return `BLOB_IGNORED`."；"If the test did not set blob, the driver should return `BLOB_NOT_SPECIFIED`."（同文件第 218～220 行） | 原文 |
| 18 | 匹配标识核对 | `D3D12_SERIALIZED_DATA_TYPE` 加取值 1（应用特定驱动状态），应用经 `ID3D12Device5::CheckDriverMatchingIdentifier` 核对数据块与当前驱动是否兼容。 | `pfnCheckDriverMatchingIdentifier` 对类型 1 按数据块的匹配标识回答。 | "This allows an application to call `ID3D12Device5::CheckDriverMatchingIdentifier()` to validate that a blob previously retrieved via `GetApplicationSpecificDriverState()` is compatible with the current device/driver."（同文件第 192 行）；类型取值见 `[SDK: um/d3d12umddi.h:8213]` | 原文 |
| 19 | 元命令形式 | 规范另定 `GUID_MetaCommand_GetApplicationSpecificDriverState` 与 HLK 用的 `GUID_MetaCommand_EnableDummyApplicationSpecificDriverStateBlob`。 | 两个 GUID 的取值没有公开出处；本驱动的元命令枚举报 0 个。 | 同文件第 194～201、222～226 行；本机 SDK、两版 WDK 头与 DirectX-Specs 都没有这两个 GUID 的取值 | 没有依据（GUID 取值） |

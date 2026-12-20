# 可选资源入口的日志与返回码

本文件只列四个入口的入参取值、日志行与返回码。判定次序与设计理由见 [design.md](design.md)。

## 开关

本模块没有开关：四个入口的行为不随环境变量或文件变化。D3D9Ex 的两个能力由格式表与 `TextureFilterCaps` 决定，不另设开关。

## 入参与取值

| 结构 | 字段 | 口径 |
|---|---|---|
| `D3DDDIARG_UPDATESUBRESOURCEUP` | `hResource`、`SubResourceIndex` | 资源句柄与子资源号；句柄不是本设备的资源、子资源号越界都回 `E_INVALIDARG` |
| 同上 | `DstBox`、`Flags.BoxValid` | `BoxValid` 为 0 时目的框是整个子资源，`DstBox` 的值不读；为 1 时按 `DstBox` 核次序、范围与块对齐 |
| 同上 | `pSysMemUP` | 源系统内存；为空回 `E_INVALIDARG` |
| 同上 | `RowPitch`、`DepthPitch` | 为 0 时按格式算；缓冲不看这两项 |
| `D3DDDIARG_COPYFLAGS` | 位值 | `NoOverwrite` 0x00000001、`Discard` 0x00000002、`BoxValid` 0x01000000 [SDK: um/d3dumddi.h:2829-2843]；其余是保留位 |
| `D3DDDIARG_DISCARD` | `hResource`、`FirstSubResource`、`NumSubResources` | 子资源范围的起点与个数；个数为 0 或范围越界回 `E_INVALIDARG` |
| 同上 | `pRects`、`NumRects` | 只记日志，不参与判定 [SDK: um/d3dumddi.h:2021-2030] |
| `D3DDDIARG_SETCONVOLUTIONKERNELMONO` | `Width`、`Height` | 1～7；超出回 `E_INVALIDARG` [SDK: um/d3dumddi.h:716-722] |
| 同上 | `pKernelRow`、`pKernelCol` | API 要求为 `NULL`；只记是否为空，不读内容 |
| `D3DDDIARG_COMPOSERECTS` | `hSrcResource`、`hDstResource` | 必须非空且不同；任一不合回 `E_INVALIDARG` [SDK: um/d3dumddi.h:733-745] |
| 同上 | `NumRects` | 不大于 `0xFFFF`（`D3DCOMPOSERECTS_MAXNUMRECTS`）[SDK: shared/d3d9types.h:2009] |
| 同上 | `Operation` | 1～4（复制、或、与、非）；`D3DDDICOMPOSERECTS_FORCE_UINT`（0x7FFFFFFF）不可用 |
| 同上 | `hSrcRectDescsVB`、`hDstRectDescsVB`、`XOffset`、`YOffset` | 只记日志；合成不实现，不读矩形描述表 |

## 日志行

| 行 | 字段 | 何时打 |
|---|---|---|
| `D3D9 UpdateSubresourceUP #n: resource=… sub=… destination=buffer_subdata\|texture_subdata\|system-memory box=… src_bytes=… row_pitch=… depth_pitch=… flags=0x…` | 资源、子资源、写入路线、目的框、源字节数、行距与层距、标志原值 | 上传成功时 |
| `UpdateSubresourceUP rejected owner=d3d9 reason=… resource=… sub=… [sub_count=…] [format=…] [size=…x…x…] box_valid=… box=… row_pitch=… depth_pitch=… flags=… -> E_INVALIDARG (miss #n)` | 原因（`missing-argument`、`resource-not-known`、`subresource-out-of-range`、`box-order`、`box-range`、`block-align`、`source-memory-is-NULL`）与相关取值 | 上传的每次拒绝，同一原因只写第一次 |
| `UpdateSubresourceUP unsupported owner=d3d9 reason=… resource=… sub=… … -> E_NOTIMPL (miss #n)` | 原因（`no-buffer_subdata`、`texture-subdata-refused`、`no-destination-storage`），前者带 `offset=` 与 `size=`，后两者带 `format=`、`pool=`、`box=`、`user_memory=` | 目的写不了时，同一原因只写第一次 |
| `D3D9 discard: resource=… first=… count=… sub_count=… rects=… pool=… -> S_OK (contents are undefined until written again, nothing has to be cleared)` | 资源、首子资源、个数、子资源总数、矩形数、池 | 丢弃收下时 |
| `Discard rejected owner=d3d9 reason=… resource=… first=… count=… [sub_count=…] [format=…] [pool=…] -> E_INVALIDARG (miss #n)` | 原因（`missing-argument`、`resource-not-known`、`subresource-range`）与相关取值 | 丢弃的每次拒绝，同一原因只写第一次 |
| `D3D9 convolution kernel mono: width=… height=… row_weights=given\|NULL col_weights=given\|NULL stored=…x… reason=the D3DPTFILTERCAPS_CONVOLUTIONMONO capability bit is not reported, the sampler does not apply this kernel -> S_OK` | 宽高、两个权重指针是否为空、记录的宽高与原因 | 卷积核收下时 |
| `SetConvolutionKernelMono rejected owner=d3d9 reason=… … -> E_INVALIDARG (miss #n)` | 原因（`missing-argument`、`kernel-size`）；后者带 `width=`、`height=`、`valid=1..7` | 卷积核的每次拒绝，同一原因只写第一次 |
| `ComposeRects rejected owner=d3d9 field=… hSrcResource=… SrcSubResourceIndex=… hDstResource=… DstSubResourceIndex=… NumRects=… Operation=… XOffset=… YOffset=… -> E_INVALIDARG (miss #n)` | 第一个不合的字段（`source-resource`、`destination-resource`、`same-resource`、`rect-count`、`operation`）与全部入参 | 合成的每次参数拒绝，同一字段只写第一次 |
| `ComposeRects unsupported owner=d3d9 src=… format=… pool=… sub=… dst=… format=… pool=… sub=… rects=… operation=… offset=…,… reason=D3DFMT_A1 is not reported, one-bit composition is not implemented -> E_NOTIMPL (miss #n)` | 两个资源的格式、池与子资源号，矩形数、操作、偏移与原因 | 参数合格、一位合成没有实现时 |
| `UpdateSubresourceUP data=… resource=… sub=… box_valid=… box=… sysmem=… row_pitch=… depth_pitch=… flags=0x…`、`Discard data=… resource=… first=… count=… rects=… pRects=…`、`SetConvolutionKernelMono data=… width=… height=… row=… col=…`、`ComposeRects data=… src=…/… dst=…/… num_rects=… operation=… offset=…,…` | 入口的入参原值 | 设 `D3D10UMD_D3D9_TRACE=1` 时每次调用 |

- 成功行走统一采样（`d3d10umd_log_slot`）：前 3 条全打，之后详细模式每 60 条一条、缺省每 1024 条一条。
- 拒绝行走 `RejectHit`：同一入口的同一原因只写第一次，之后只计数，行尾的 `miss #n` 是这一原因命中的次数。
- 拒绝行以 `D3D9Warnf` 写出，前面带警告前缀；成功行用 `DebugPrintf` 或 `D3D9Tracef`。
- 四个入口的拒绝行都写对象（资源句柄）、字段与取值；`resource=` 是运行时给的句柄，`allocation=` 一类的字段不在本模块。

## 返回码

| 入口 | 条件 | 返回 |
|---|---|---|
| `UpdateSubresourceUP` | `hDevice` 或 `data` 为空 | `E_INVALIDARG`（`0x80070057`） |
| `UpdateSubresourceUP` | 资源句柄不认识、子资源号越界、目的框不合、`pSysMemUP` 为空 | `E_INVALIDARG` |
| `UpdateSubresourceUP` | 设备已判丢失或移除 | `D3DDDIERR_DEVICEREMOVED`（`0x88760870`） |
| `UpdateSubresourceUP` | 没有 `buffer_subdata`、`texture_subdata` 拒绝写入、子资源没有目的存储 | `E_NOTIMPL`（`0x80004001`） |
| `UpdateSubresourceUP` | 其余 | `S_OK`，内容已写入 |
| `Discard` | `hDevice` 或 `data` 为空、资源句柄不认识、子资源范围越界 | `E_INVALIDARG` |
| `Discard` | 设备已判丢失或移除 | `D3DDDIERR_DEVICEREMOVED` |
| `Discard` | 其余 | `S_OK`，内容不动 |
| `SetConvolutionKernelMono` | `hDevice` 或 `data` 为空、宽高不在 1～7 | `E_INVALIDARG` |
| `SetConvolutionKernelMono` | 设备已判丢失或移除 | `D3DDDIERR_DEVICEREMOVED` |
| `SetConvolutionKernelMono` | 其余 | `S_OK`，宽高已记录 |
| `ComposeRects` | `hDevice` 或 `data` 为空、五个字段中任一不合 | `E_INVALIDARG` |
| `ComposeRects` | 设备已判丢失或移除 | `D3DDDIERR_DEVICEREMOVED` |
| `ComposeRects` | 参数合格 | `E_NOTIMPL`，写一行原因 |

- 设备入口的失败码会留成设备错误：下一次 `pfnPresent` 直接把这个码交给应用、不调驱动。正常使用会送来的输入因此返回成功，只有确实做不到的输入才返回失败码，见[窗口呈现](../../present/windowed/README.md)的"应用的 Present 没到驱动"。
- `D3DERR_INVALIDCALL` 与 `D3DERR_NOTAVAILABLE` 是应用层的返回码（`d3d9.dll` 在 API 层拒绝），不出现在这张表里；两者的区别见 [README.md](README.md) 的"一位格式与单色卷积为什么不做"。

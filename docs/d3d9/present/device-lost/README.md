---
id: D9-PRES-LOST
title: 设备丢失与移除
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Lost.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Lost_test.cpp
---
# 设备丢失与移除

D3D9 设备丢失与移除的判定与恢复：运行时回调回"设备已走"错误码、全屏翻页交帧失败、整卡复位三种进入方式；设备状态机；之后的入口怎样回；运行时 `Reset` 重建主表面后清除可恢复的丢失。D3D9Ex 的设备状态查询由运行时处理，驱动没有入口。

## 职责

- 负责：设备状态（ok / lost / removed）的判定与记录；回调失败码的分类；全屏翻页失败的丢失判定；整卡复位状态的轮询；之后的入口按 `D3DDDIERR_DEVICEREMOVED` 拒绝提交；运行时 `Reset` 重建主表面时清除可恢复的丢失。
- 不负责：交帧成败的判定与日志，归[窗口呈现](../windowed/README.md)（`D9-PRES-WIN`）；全屏翻页的归类与换模式，归[全屏独占与换模式](../fullscreen/README.md)（`D9-PRES-FULL`）；内核侧的复位与恢复，归[GPU 内核驱动](../../../kmd/README.md)（`KMD`）；`IDirect3DDevice9::Reset` 本身与资源回收，由运行时与[资源与传输](../../resources/README.md)（`D9-RES`）做。

## 三种进入方式

| 来源 | 条件 | 状态 | 依据 |
|---|---|---|---|
| 运行时回调失败 | 返回 `D3DDDIERR_DEVICEREMOVED`（`0x88760870`）或内核的 `STATUS_DEVICE_REMOVED`（`0xC00002B6`） | removed（终态） | `[SDK: um/d3dumddi.h:4716-4723]`；项目兼容头 `include/winddk/winddk_compat.h` 定义该码。依据 d3d9 的反汇编：运行时把 `0xC00002B6` 折成 `D3DERR_DEVICEREMOVED`（同一数值） |
| 运行时回调失败 | 返回 D3D9 运行时的丢失一族 `D3DERR_DEVICELOST`（`0x88760868`）、`D3DERR_DEVICENOTRESET`（`0x88760869`）、`D3DERR_DEVICEHUNG`（`0x88760874`）、`D3DERR_DRIVERINTERNALERROR`（`0x88760827`） | lost（可恢复） | `[SDK: shared/d3d9.h:1995-2018（MAKE_D3DHRESULT(2087/2152/2153/2164)）]`。DDI 回调正常只返回 `D3DDDIERR_*`，这四个码是防御路径 |
| 全屏翻页交帧失败 | 只带 Flip 一类标志的帧（`PresentModelFor` 判为翻页）交帧回调回其它失败码 | lost（可恢复） | `D3D9Resource.cpp` 的 `D3D9PresentToRuntime` 的交帧失败分支 |
| 整卡复位 | `pipe->get_device_reset_status()` 回非 `PIPE_NO_RESET` | removed（终态） | `[参考: src/gallium/drivers/panfrost/pan_csf.c:2046-2055]`；D3D10/11 前端的 `CheckDeviceLost` 同口径 |

- 回调分类只看错误码：成功（符号位为 0，含 `S_FALSE`）不改状态；`D3DDDIERR_OUTOFVIDEOMEMORY`、`D3DDDIERR_WASSTILLDRAWING`、`D3DDDIERR_INVALIDCALL` 等其它失败只让这一条入口失败，不改设备状态。
- 窗口化的 Blt 帧普通失败不改设备状态；回设备移除或丢失码时照判。
- `get_device_reset_status` 读一次就把 panfrost 的状态清零。前端把读到的非零状态粘成 removed，之后不再轮询。
- 三种来源都要在一个地方写原因：对象是设备，字段是来源、返回码与复位状态，同一状态只写第一次。

## 状态机

| 当前状态 | 收到 lost | 收到 removed | 主表面重建（运行时 `Reset`） |
|---|---|---|---|
| ok | lost | removed | ok |
| lost | lost | removed | ok（清除可恢复的丢失） |
| removed | removed | removed | removed（终态不清） |

- removed 优先，lost 次之；ok 不会把已有的 lost 或 removed 清掉。
- 运行时 `Reset` 在 DDI 层没有专门入口：运行时销毁旧资源、按新交换链参数重建，驱动看到的是 `CreateResource` 带 `Flags.Primary` 的新主表面。前端在这条路上清 lost。
- removed 下的 `Reset` 不恢复：`CreateResource` 仍回 `D3DDDIERR_DEVICEREMOVED`，运行时随后建的资源一个也无法创建来。

## 之后的入口怎样回

| 入口 | lost | removed |
|---|---|---|
| 资源创建：`CreateResource`、`CreateResource2`、`OpenResource` | 放行（运行时 `Reset` 的重建只经这几条路到达驱动） | 回 `D3DDDIERR_DEVICEREMOVED`，不建 |
| 换模式：`SetDisplayMode` | 放行（`Reset` 后运行时按新模式把扫描交给新主表面） | 回 `D3DDDIERR_DEVICEREMOVED`，不调回调 |
| 提交：四个 Draw、`Clear`、`Blt`、`VolBlt`、`BufBlt`、`TexBlt`、`ColorFill`、`DepthFill`、`Present`、`Present1`、`Flush`、`Flush1`、`GenerateMipSubLevels`、`IssueQuery`、`GetQueryData` | 回 `D3DDDIERR_DEVICEREMOVED`，不提交 | 同左 |
| 映射与共享：`Lock`、`Unlock`、`LockAsync`、`UnlockAsync`、`GetPitch`、`ResolveSharedResource`、`QueryResourceResidency`、`CaptureToSysMem`、`GetCaptureAllocationHandle`、`OfferResources`、`ReclaimResources` | 回 `D3DDDIERR_DEVICEREMOVED` | 同左 |
| 状态与对象：`SetRenderState` 一族、`SetTexture`、`SetRenderTarget`、`SetDepthStencil`、`SetStreamSource` 一族、常量入口、`CreatePixelShader`、`CreateVertexShaderFunc`、`CreateVertexShaderDecl`、`CreateQuery`、`SetDisplayMode` 以外的一切状态入口 | 回 `D3DDDIERR_DEVICEREMOVED` | 同左 |
| 销毁：`DestroyResource`、`DestroyQuery`、`DeleteShader`、`DestroyLight`、`DestroyDevice` | 照做 | 照做（清理不能因设备已走而停） |

- 两种状态都回 `D3DDDIERR_DEVICEREMOVED`（`0x88760870`）：D3D9 DDI 只有这一个"设备已走"错误码，运行时把它交给应用时是 `D3DERR_DEVICEREMOVED`（同一数值）。
- `DrawRectPatch` / `DrawTriPatch` 是未实现桩（正常时回 `E_NOTIMPL`），在 lost/removed 下也先过设备状态门、回设备已走码。
- 被挡下的入口只记第一次，之后只计数（`device_state_hits`），日志行见"日志行"一节。
- 判定是纯函数，在 `D3D9Lost.h`（`ClassifyCallbackHr`、`StateForCallback`、`StateAfterResetRebuild`、`EntryResultHr`、`PipeResetIsRemoval`），不依赖 Windows 头与 gallium；实现文件用 `static_assert` 与 SDK 头、`p_defines.h` 对齐。

## 设备已走后应用侧各调用的返回码

应用看到的返回码由 D3D9 运行时决定，与驱动入口的返回码不是一一对应，移除被应用看到之后多数调用根本不进驱动。开发板实测（整卡复位，探针 `-removed`，两次运行相同）：应用侧看到移除之前轮询的返回码一直是 `S_OK`（驱动入口的失败会被运行时折成应用可见的失败码，见本节末），驱动日志显示设备是运行时拆掉的——拆除前没有入口失败行，驱动第一次见到 `STATUS_DEVICE_REMOVED` 是在拆除的 `unlock2` 上（BO 缓存全量逐出、设备销毁统计与 `removed device destroyed: first STATUS_DEVICE_REMOVED from unlock2, 11 call(s) returned it`）——之后运行时按调用自行返回，不再把调用交给驱动：拆除后驱动侧的移除标志已置位，任何交给驱动的入口都会被门挡成 `D3DDDIERR_DEVICEREMOVED`（`0x88760870`），应用就不会收到下面这些值。实收的分组：

- 查询与读回一族 `ColorFill`、`Issue`、带 `D3DGETDATA_FLUSH` 的 `GetData`、`GetRenderTargetData`、`Reset`：`D3DERR_INVALIDCALL`（`0x8876086c`）[SDK: shared/d3d9.h:2004（`MAKE_D3DHRESULT(2156)`）]。
- `Present` 与 `CheckDeviceState`：`D3DERR_DEVICEHUNG`（`0x88760874`）[SDK: shared/d3d9.h:2018（`MAKE_D3DHRESULT(2164)`）]，按 OS 的复位原因分类（见下一节）。
- 状态与对象类 `SetRenderState`、`CreateTexture`、`GetRenderTarget`、`TestCooperativeLevel`、`BeginScene`、`Clear`、`EndScene`：`S_OK`（缓冲与缓存不进驱动）[推断]。

驱动先于运行时知道时（门的 `get_device_reset_status` 轮询先查到整卡复位），驱动入口回 `D3DDDIERR_DEVICEREMOVED` [SDK: um/d3dumddi.h:4723（`MAKE_D3DDDIHRESULT(2160)`）]，查询路径上运行时把它折成同值的应用码 `D3DERR_DEVICEREMOVED`（见"三种进入方式"一节的反汇编行）[推断]。

- D3D9Ex 设备不会丢失：`D3DERR_DEVICELOST` 只由 D3D9 设备返回，D3D9Ex 设备改报新的状态码 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/lost-devices]。
- `D3DERR_DEVICEHUNG`（`0x88760874`）：设备让 OS 复位了硬件适配器。应用应销毁设备并退出；必须继续时，销毁全部显存对象（表面、纹理、状态块等）后调用 `Reset`，之后照原样渲染会再次进入这个状态 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3derr]。
- `D3DERR_DEVICEREMOVED`（`0x88760870`）：硬件适配器已不在。应用必须销毁设备、重新枚举适配器、另建一个 Direct3D 设备 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3derr]。
- 两种状态按 OS 的复位原因分：硬件因挂起被复位时报 `D3DERR_DEVICEHUNG`，复位后可用 `ResetEx` 恢复；驱动停止后设备已走，必须重建 D3D9Ex 对象才能继续渲染，应用侧对应 `D3DERR_DEVICEREMOVED` [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/dx9lh] [推断]。
- 设备已走后渲染调用照样返回成功码：`D3DERR_DEVICEREMOVED` 的说明写明"应用不调 `Reset` 而继续渲染时，渲染调用会成功" [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3derr]；设备丢失一节写明渲染方法可能返回成功码而实际操作已经失败 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/lost-devices]。

| 调用 | 设备已走后应用侧应看到的返回码 | 依据 |
|---|---|---|
| `CheckDeviceState` | 设备已走一类，`D3DERR_DEVICEHUNG` 或 `D3DERR_DEVICEREMOVED` | 返回值里列出这两个码 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9ex-checkdevicestate] |
| `TestCooperativeLevel` | `S_OK`，D3D9Ex 下恒如此 | `CheckDeviceState` 的说明写明它替代的 `TestCooperativeLevel` 在 D3D9Ex 应用里恒回 `S_OK` [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9ex-checkdevicestate]；开发板实测整卡复位后为 `0x00000000` |
| `BeginScene` | `S_OK`；只有重复调用 `BeginScene` 这类用法错误回 `D3DERR_INVALIDCALL` | 返回值只有成功与 `D3DERR_INVALIDCALL` 两项 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-beginscene]；开发板实测 `0x00000000` |
| `EndScene` | `S_OK`；没有打开的场景或重复配对时回 `D3DERR_INVALIDCALL` | 返回值只有成功与 `D3DERR_INVALIDCALL` 两项，且是入队、不同步 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-endscene] |
| `Clear` | `S_OK`；用法错误回 `D3DERR_INVALIDCALL` | 返回值只有这两项 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-clear]；开发板实测 `0x00000000` |
| `ColorFill` | 缓冲期 `S_OK`；运行时认出移除后回 `D3DERR_INVALIDCALL`；用法错误回 `D3DERR_INVALIDCALL` | 返回值只有这两项 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-colorfill]；开发板实测移除窗口里提交期 `0x00000000`、运行时认出后 `0x8876086c` |
| `Present` | 可能回设备已走一类，也允许 `S_PRESENT_OCCLUDED`（隐藏窗口上常见），因此不作为必须报错的调用 | 返回值的清单里含 `D3DERR_DEVICEREMOVED`，措辞是"可能的返回值" [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-present]；`S_PRESENT_OCCLUDED` 是 9Ex 的呈现状态码 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/device-state-return-codes]；开发板实测整卡复位后 `0x88760874`（`D3DERR_DEVICEHUNG`，运行时按 OS 的复位原因自己返回） |
| `PresentEx` | 可能回设备已走一类，也允许 `S_PRESENT_OCCLUDED`，因此同样不判 | 返回值的清单里含 `D3DERR_DEVICEHUNG`、`D3DERR_DEVICEREMOVED` 与 `S_PRESENT_OCCLUDED` [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9ex-presentex] |
| `GetRenderTargetData` | 可能失败，不是必须：文档列 `D3DERR_DEVICELOST` 与 `D3DERR_DRIVERINTERNALERROR`，并说明"设备丢失时允许这类拷贝失败" | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-getrendertargetdata]、[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/lost-devices]；开发板实测整卡复位后 `0x8876086c`（运行时自己返回，不在文档列出的两码内，仍属"允许失败"一类） |
| `GetData`，带 `D3DGETDATA_FLUSH` | 必须失败，但不必是设备已走一类：运行时认出移除后不再把查询送进驱动，自己返回失败码；开发板实测整卡复位后是 `D3DERR_INVALIDCALL`（`0x8876086c`）。驱动先知道时门回 `D3DDDIERR_DEVICEREMOVED`，运行时折成同值的应用码 | 带 `FLUSH` 时返回错误码以表示查询永远不会回 `S_OK`（D3D9 设备的码是 `D3DERR_DEVICELOST`）[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/lost-devices]；查询在设备丢失时产生不可恢复的错误 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/queries]；码值 [SDK: shared/d3d9.h:2004（`MAKE_D3DHRESULT(2156)`）]、折算见本节首段 |
| `Reset` / `ResetEx` | 不一定要失败：挂起状态下 `ResetEx` 是恢复手段；整卡复位后本驱动的 removed 是终态，实测失败 | 硬件挂起后可以调 `ResetEx` 恢复 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/dx9lh]；`D3DERR_DEVICEHUNG` 的处置也写明销毁显存对象后调用 `Reset` [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3derr]；开发板实测整卡复位后 `0x8876086c` |
| `Issue`（事件查询）与状态、对象类 `SetRenderState`、`CreateTexture`、`GetRenderTarget` | `S_OK`：运行时缓冲或缓存，不再进驱动 | 开发板实测整卡复位后均为 `0x00000000` [推断]（运行时认出移除后自行返回，见本节首段） |

- `GetData` 一项的 `D3DERR_DEVICELOST` 是 D3D9 设备的码。D3D9Ex 不返回这个码：整卡复位开发板实测是运行时自己返回的 `D3DERR_INVALIDCALL`；驱动先知道时才可能是 `D3DERR_DEVICEHUNG` 或 `D3DERR_DEVICEREMOVED` [推断]。

## 哪些调用由运行时缓冲

- 状态设置与绘制、清除类调用进运行时的命令缓冲，调用返回时命令还没有交给驱动：`EndScene` 返回时场景只是入队，不是同步完成 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-endscene]；`GetData` 的两个取值分别是"不刷新已批处理的查询"与"刷新它们"，查询结果要等驱动收到刷新才成立 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3dquery9-getdata]。
- 把命令缓冲送到驱动的时机是缓冲填满、带 `D3DGETDATA_FLUSH` 的 `GetData`，以及交帧与读回这类要拿结果的调用 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/queries]。最后一项是运行时内部的实现细节，未查到逐条列出的文档 [推断]。
- 运行时认出设备已走后不再把这些命令交给驱动，缓冲里的清除与绘制只返回成功码 [推断]。开发板实测：整卡复位后探针的 `BeginScene`、`Clear`、`EndScene`、`TestCooperativeLevel`、`SetRenderState`、`CreateTexture`、`GetRenderTarget` 都是 `S_OK`；`ColorFill`、`Issue`、带 `FLUSH` 的 `GetData`、`GetRenderTargetData`、`Reset` 由运行时回 `D3DERR_INVALIDCALL`，`Present` 与 `CheckDeviceState` 回 `D3DERR_DEVICEHUNG`（分组见上一节）。
- `CheckDeviceState` 与 `TestCooperativeLevel` 由运行时处理、不产生 DDI 回调 [推断]：前者读运行时的设备状态，后者在 D3D9Ex 恒回 `S_OK` [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9ex-checkdevicestate]。运行时的设备状态从哪里来未查到文档依据；开发板实测等待期没有任何会到达驱动的调用时 `CheckDeviceState` 60 秒保持 `S_OK`，用户态驱动日志里也没有这两个入口的行。
- 运行时可以早于驱动的任何入口失败认出移除 [推断]：开发板实测拆除前没有任何入口失败行（轮询的应用侧返回码一直是 `S_OK`），驱动侧第一次见到 `STATUS_DEVICE_REMOVED` 是在拆除的 `unlock2` 上（`removed device destroyed: first STATUS_DEVICE_REMOVED from unlock2, 11 call(s) returned it`）——运行时从它自己的内核调用（查询完成等待一类）取得移除认知，不经本驱动的入口。等待期每轮的 `ColorFill` 与事件查询轮询在拆除后不再进驱动：拆除后驱动的移除标志已置位，交给驱动的入口会被门挡成 `D3DDDIERR_DEVICEREMOVED`，而实测仍是 `S_OK`。

## 运行时何时报 DEVICEHUNG、何时报 DEVICEREMOVED

| 情形 | 应用侧 | 恢复方式 | 依据 |
|---|---|---|---|
| 硬件挂起，OS 把适配器复位 | `D3DERR_DEVICEHUNG` | 销毁显存对象后 `Reset`/`ResetEx`，继续用同一个对象 | `D3DERR_DEVICEHUNG` 的说明是"设备让 OS 复位了硬件适配器" [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3derr]；硬件挂起后可调 `ResetEx` 恢复 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/dx9lh] |
| 适配器已移除、驱动已停止 | `D3DERR_DEVICEREMOVED` | 销毁设备、重新枚举适配器、另建 D3D9Ex 对象 | `D3DERR_DEVICEREMOVED` 的说明是"硬件适配器已不在" [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3derr]；驱动停止后必须重建对象 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/dx9lh] |

- 分界是适配器被 OS 复位还是已经不在了，不是哪个引擎被复位。开发板实测：一次引擎故障升级为整卡复位（内核日志 `tdr: ResetEngine node 0 engine 0 -> STATUS_UNSUCCESSFUL ... escalate to adapter reset`），应用侧 `CheckDeviceState` 报 `0x88760874`（`D3DERR_DEVICEHUNG`），不是 `D3DERR_DEVICEREMOVED`。应用侧的 `0x88760874` 不是本驱动回的（本驱动的"设备已走"码只有 `0x88760870`，见"设备已走后应用侧各调用的返回码"一节）：驱动侧与运行时侧的状态不是同一个。
- 运行时从哪里取得"复位"与"移除"的区别未查到文档 [推断]：驱动入口只回 `D3DDDIERR_DEVICEREMOVED` 一个码，运行时仍能报出 `D3DERR_DEVICEHUNG`，说明它另有来源，可能是内核的复位状态。
- 整卡复位后本驱动的 removed 是终态，`ResetEx` 走不通：运行时重建资源时驱动回 `D3DDDIERR_DEVICEREMOVED`（见"状态机"一节）。应用的可行做法是销毁设备并重建 D3D9Ex 对象。

## 全屏失去焦点与运行时 Reset

1. 全屏独占失去焦点时，运行时先把设备置成丢失（应用看到 `D3DERR_DEVICELOST`），丢失期间不再把呈现与绘制送到驱动。驱动侧不一定收到失败，收不到时不进任何状态。
2. 应用还原窗口并调 `Reset`。运行时销毁旧交换链与资源，再按原模式建新主表面；驱动看到 `DestroyResource` 与 `CreateResource`（带 `Flags.Primary`），不看到 `Reset` 本身。
3. 前端在新主表面建出时清 lost：之后的首帧 `Present` 仍然交帧；换模式记录作废（`scanout_valid` 清掉），下一次 `SetDisplayMode` 按新主表面记一次换模式。
4. 若全屏翻页的 `Present` 在失去焦点前后真的失败过一次，前端已进 lost：`Reset` 之前的一切提交入口回 `D3DDDIERR_DEVICEREMOVED`、不再交帧；`Reset` 的新主表面把 lost 清掉，恢复提交。

## 日志行

| 行 | 何时写 |
|---|---|
| `device removed owner=d3d9-lost source=… device=… previous=… hr=0x… detail=… -> every later entry returns D3DDDIERR_DEVICEREMOVED (0x88760870)` | 状态第一次进 removed。`source` 是 `present-callback`、`allocate-callback`、`deallocate-callback`、`set-display-mode-callback` 或 `kernel-reset-status`；`detail` 对整卡复位是 `reset_status` 原值，对回调是全屏标志 |
| `device lost owner=d3d9-lost source=… device=… previous=… hr=0x… detail=… -> submit entries return D3DDDIERR_DEVICEREMOVED until the runtime Reset rebuilds the primary surface` | 状态第一次进 lost |
| `device lost cleared owner=d3d9-lost source=reset-rebuild resource=… format=… size=…x… device=… rebuilds=… -> state=ok` | 主表面重建把 lost 清掉 |
| `entry refused owner=d3d9-lost state=… entry=… device=… allow_lost=… state_hr=0x… -> D3DDDIERR_DEVICEREMOVED (0x88760870); later refusals only counted (miss #1)` | 状态挡下第一条入口；之后只计数 |
| `primary rebuilt owner=d3d9-lost resource=… format=… size=…x… device=… state=… rebuilds=…` | 详细日志（`D3D10UMD_D3D9_TRACE=1`）里每次建带 `Flags.Primary` 的主表面 |

- 回调本身的失败行（`D3D9PresentCb FAILED`、`ERROR: D3D9 resource deallocation failed`、`SetDisplayMode failed`）仍由原入口写，设备状态行排在它们旁边，两者合起来能看出是哪个对象、哪个字段、哪个返回码触发了状态变化。

## 测试

`D3D9Lost_test.cpp`（注册在 `src/panfrost/lib/kmod/meson.build`，x64 主机档运行）：

| 组 | 覆盖 |
|---|---|
| 1 | SDK 码值：`d3dumddi.h` 的全部 17 个 `D3DDDIERR_*`（15 个 `MAKE_D3DDDIHRESULT` 码加两个内核图形错误码）、`STATUS_DEVICE_REMOVED`、D3D9 运行时的丢失一族、`PIPE_NO_RESET` |
| 2 | `ClassifyCallbackHr`：每个码各输入一遍；成功、设备移除、可恢复丢失、普通失败四类；枚举外值与 `0xffffffff` |
| 3 | `NextState`：ok / lost / removed 三态两两合并，removed 优先 |
| 4 | `StateForCallback`：三态 × 各返回码 × 全屏/窗口标志，窗口普通失败不改状态、全屏失败升级成 lost |
| 5 | `StateAfterResetRebuild`：只清 lost，不清 removed |
| 6 | `EntryResultHr`：lost 与 removed 都回 `0x88760870`；`allow_lost` 的入口在 lost 下回 `S_OK` |
| 7 | `PipeResetIsRemoval`：0 不算复位；gallium 的三个复位原因与枚举外值都按设备移除 |
| 8 | `DeviceStateName`：三个状态名非空且首字母为 o / l / r |
| 9 | 开发板实测的应用侧返回码（`D3DERR_INVALIDCALL` `0x8876086c`、`D3DERR_DEVICEHUNG` `0x88760874`、状态类 `S_OK`）逐值分类：INVALIDCALL 是普通失败、不改设备状态，HUNG 升成可恢复丢失，removed 不被降级 |

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <构建目录>
```

- 驱动侧的回调没有收到过丢失与移除返回码（运行时先认出移除，见"设备已走后应用侧各调用的返回码"一节），第 1～8 组按 SDK 与运行时错误码逐值输入；整卡复位的应用侧实收值进第 9 组。
- 上板判据见[D3D9 测试与验证](../../testing/d3d9probe/testing.md)：`-removed` 等到 `CheckDeviceState` 回设备已走一类后，判 `CheckDeviceState` 必须回设备已走一类、带 `D3DGETDATA_FLUSH` 的 `GetData` 必须失败（运行时认出移除后自己返回 `D3DERR_INVALIDCALL`，开发板实测；驱动先知道时经运行时折算回设备已走一类），其余入口的返回码照记（`TestCooperativeLevel` 在 D3D9Ex 恒为 `S_OK`）；`-fs` 最小化还原后 `Reset` 成功并重建读回。整卡复位的系统行为见 [TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)。

开发板的切片、读数行原文与没补的项见 [testing.md](testing.md)。

## 现状

| 项 | 现状 |
|---|---|
| 回调错误码与设备状态 | 代码完成，未上板：只覆盖 `pfnPresentCb`、`pfnAllocateCb`、`pfnDeallocateCb`、`pfnSetDisplayModeCb` 四个回调；PresentKit 的 `pfnEscapeCb` 注册失败不分类 |
| 之后的入口拒绝提交 | 代码完成，未上板：提交、映射、状态与对象入口在 lost/removed 下回 `D3DDDIERR_DEVICEREMOVED`，资源创建与换模式在 lost 下放行 |
| 全屏失去焦点后的 `Reset` 重建 | 代码完成；探针 `-fs` 的 `fs_reset`、`fs_rebuild` 在开发板上通过（最小化还原后 `TestCooperativeLevel` 到可重建状态，`ResetEx` 与重建成功）：`CreateResource` 的 `Flags.Primary` 作观察点，清 lost、作废扫描记录 |
| 整卡复位后的设备移除 | 代码完成；整卡复位那一次上板过，门没有被触发——运行时先于驱动的任何入口失败认出移除并拆除设备，之后的调用不再进驱动（见"设备已走后应用侧各调用的返回码"一节）；门路径要等驱动先知道移除的场景再验；`-removed` 在完整回归中 `pass=6` |
| D3D9Ex 的设备状态查询 | 驱动侧没有入口：`CheckDeviceState` / `TestCooperativeLevel` 由运行时处理，不看本前端的状态。`TestCooperativeLevel` 在 D3D9Ex 恒回 `S_OK`；`CheckDeviceState` 报设备已走一类，开发板实测整卡复位后是 `D3DERR_DEVICEHUNG`（`0x88760874`） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[资源与传输](../../resources/README.md)（`D9-RES`）、[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）
被依赖：无
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 定义 |
|---|---|
| 设备丢失 | 运行时可恢复的设备状态：全屏独占失去焦点后，应用需 `Reset` 并重建资源 |
| 设备移除 | 终态：适配器或设备已不在，之后的调用一律失败 |
| 主表面重建 | 运行时 `Reset` 后按新模式建的新主表面，在 DDI 层表现为 `CreateResource` 带 `Flags.Primary` |

其余术语见[呈现与全屏](../README.md#术语)。

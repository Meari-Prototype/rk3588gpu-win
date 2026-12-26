---
id: D9-PRES-FULL
title: 全屏独占与换模式
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Present.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9State.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Private.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Caps.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Present_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Caps_test.cpp
---
# 全屏独占与换模式

全屏独占交换链的翻页与换模式：主表面（`Flags.Primary`）的自建分配与扫描格式、只带 Flip 一类标志的帧经运行时回调交内核翻页、翻页间隔与立即翻页标志的照传、换模式时新主表面的核对与当前扫描主表面的记录。Gamma 表与光标由运行时与内核处理，驱动侧没有入口。

## 职责

- 负责：全屏翻转帧的判定（只带 Flip 一类标志、不含 Blt 与 ColorFill）、这类帧的交帧出口、主表面的扫描格式核对、翻页间隔与立即翻页标志的口径与日志、换模式入口 `pfnSetDisplayMode` 的入参核对与记录。
- 不负责：窗口化的 Blt 帧与 D3D9Ex 翻页模型的多源呈现，归[窗口呈现](../windowed/README.md)（`D9-PRES-WIN`）；GPU 拷贝程序与内核侧登记，归[blit 交换链](../../../d3d-umd/present/blt-swapchain/README.md)（`D3D-PRES-BLT`）；设备丢失与移除，归[设备丢失与移除](../device-lost/README.md)（`D9-PRES-LOST`）；内核的 flip 类 Present 与扫描地址写入口，归[flip 类 Present](../../../display/present/flip-present/README.md)（`DSP-PRES-FLIP`）与[翻页](../../../display/scanout/flip/README.md)；模式列表与 Gamma 斜坡的内核侧处理，归[显示输出 › 颜色与 Gamma](../../../display/color/README.md)（`DSP-CLR`）。

## 全屏翻页怎样走

1. 运行时按显示模式建主表面：`CreateResource` 带 `Flags.Primary`。前端按自建分配建它（`D3D9CreateOwnAllocResource`）——两级私有数据（资源级 `RKG_SURF_PRIV`、分配级 `RKG_ALLOC_PRIV2`）、`D3DDDI_ALLOCATIONINFO2.Flags.Primary` 与 `VidPnSourceId` 都按原样写；分配在显示开启（`GpuDisplay=1`）且 `vop_mmu` 就绪时放光圈段 1（`RKG_ALLOC_PRIV_F_SCANOUT`），未就绪走普通段 1 路径（内核的 `RkgDxgkCreateAllocation`）。
2. 应用 `Present`。只带 Flip 一类标志的帧归为翻页，交帧出口与窗口化相同：源子资源的 KMT 分配句柄、目的 0、渲染用的运行时上下文，经 `pfnPresentCb` 交给 dxgkrnl（`D3D9PresentToRuntime`）。这类帧不看 GPU 拷贝程序的登记（内核的 flip 分支返回成功、不写 DMA，见 `driver/ddi.c` 的 Present 分支）。
3. dxgkrnl 用它自己的呈现结构把这一帧送进内核的翻页路径。内核写扫描地址时核对提交模式与分配记录（宽、高、行距、格式）；不兼容时这一帧不写硬件、仍然报完成（`driver/dispout_flip.c` 的 `RkgDispFlipApply`、`driver/dispout_calc.c` 的 `RkgDispCalcFlipSpan`）。

## 换模式怎样走

1. 应用调用 `Reset` 或换分辨率。运行时按新模式建主表面：`CreateResource` 带 `Flags.Primary`，几何与格式按新模式。只有驱动被调 `SetDisplayMode` 时才把扫描交给这份新表面 `[网页: learn.microsoft.com/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_setdisplaymode]`。
2. 前端在 `D3D9CreateResource` 里按新几何与格式建自建分配（`D3D9CreateOwnAllocResource`）。扫描格式不是 21、22 时照建自建分配，并写一次原因。
3. 运行时调 `pfnSetDisplayMode`。入参只有资源与子资源号，没有宽高、格式与刷新率 `[SDK: um/d3dumddi.h:25-29]`。前端从资源取格式、从子资源取宽高，从资源的标志取 `Flags.Primary`，按下表处置。
4. 前端把子资源的分配句柄填进 `D3DDDICB_SETDISPLAYMODE.hPrimaryAllocation`，调 `pfnSetDisplayModeCb`；`PrivateDriverFormatAttribute` 先置 0，失败时读回调写的出参（`D3D9SetDisplayMode`；`[SDK: um/d3dumddi.h:3499-3505]`）。
5. 回调成功后记下当前扫描主表面：分配句柄、格式、宽高与资源句柄。分配或几何/格式与当前记录的取值不同时，详细日志记一次换模式，带上一份与这一份的取值。DDI 不带刷新率，只换刷新率且分配不变时这里看不出变化。
6. 驱动不改分辨率与刷新率。模式由内核的 VidPn 提交决定：源模式只接受 32 位像素的平面图形（`driver/dispout_vidpn.c` 的 `RkgDispCommitSourceModeValid`）。回调失败时返回码原样交回运行时。

| 条件 | 处置 | 日志 |
|---|---|---|
| 资源为空、子资源越界或子资源没有分配句柄 | 回 `E_INVALIDARG`，不调回调 | `SetDisplayMode rejected owner=d3d9 reason=missing-resource`、`reason=invalid-resource` 或 `reason=no-primary-allocation`，含资源、子资源号、格式、宽高与分配句柄 |
| 资源没带 `Flags.Primary` | 照交，由回调与内核裁决 | `reason=primary-flag-missing action=submit`，只写第一次 |
| 格式不是 21、22 | 照交，内核按"格式与提交模式不符"降级翻页 | `reason=format-not-scannable action=submit-kernel-downgrades-flip`，只写第一次 |
| 回调回 `D3DDDIERR_INCOMPATIBLEPRIVATEFORMAT`（0x8876087A） | 不重试，返回码原样交回 | `requested_private_format_attribute=…` 与 `reason=private-format-conversion-not-implemented`，只写第一次 |
| 回调回其它失败码 | 返回码原样交回 | `SetDisplayMode failed … hr=0x…`，每次 |

- 共享主表面（`Flags.Primary` 与 `SharedResource` 同时置位）走 `submit`：分配由共享路径建；回调可能失败，失败行是通用的 `SetDisplayMode failed`，不另记原因。
- 私有格式属性这一路没有实现。本前端的自建分配只有标准 DXGI 格式加线性修饰符，没有可换的私有格式属性；内核的 `DescribeAllocation`（`driver/alloc.c` 的 `RkgAllocDescribeAllocation`）又固定回 `PrivateDriverFormatAttribute = 0`，板上不会走到这个失败码。SDK 要求驱动转换格式后重调一次；本前端没有可换的格式，重试只会第二次得到同一个码，因此写一次原因后直接返回 `[网页: learn.microsoft.com/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_setdisplaymodecb]`。
- "按新模式重建主表面"由运行时完成：运行时先用 `CreateResource` 建新主表面，前端在那条路上按新几何与格式建自建分配。`SetDisplayMode` 不另建分配，只核对与记录，避免同一份主表面出现两个分配句柄。

## 模式与格式的应答

D3D9 的实际显示模式列表来自显示输出（GDI 与 VidPn），D3D9 DDI 没有模式枚举入口。UMD 与模式、格式有关的应答只有下表的几项。

| 应答 | 口径 | 依据 |
|---|---|---|
| `GETFORMATDATA` 的 `FORMATOP_DISPLAYMODE` 与 `FORMATOP_3DACCELERATION` | 两位按满配表成对报：只有 `X8R8G8B8`（22）与 `R5G6B5`（23）两位都有，其余格式两位都没有；`A8R8G8B8`（21）两位都不报。不能混色时 `TrimOperations` 两位一起清 | `D3D9Caps.h` 的 `TrimOperations`、`D3D9Adapter.cpp` 的 `D3D9BuildFormatTable`；内核接受的扫描格式见 `driver/dispout_vidpn.c` 的 `RkgDispCommitSourceModeValid`、`driver/dispout_calc.c` 的 `RkgDispCalcModeValid` |
| `D3DCAPS9.PresentationIntervals` | `0x8000000f`：`DEFAULT`、`ONE` 到 `FOUR` 与 `IMMEDIATE` | `[SDK: shared/d3d9caps.h；src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp 的 D3D9FillCaps]` |
| `D3DCAPS9.Caps2` | `0xe0020000`：`CANSHARERESOURCE`、`CANAUTOGENMIPMAP`、`DYNAMICTEXTURES`、`FULLSCREENGAMMA` | `[SDK: shared/d3d9caps.h:234-244]` |
| `D3DDDICAPS_DDRAW` | `Caps` 的 `ZBLTS`、`BLTDEPTHFILL`；`Caps2` 的 `DYNAMICTEXTURES`；不报 `FLIPINTERVAL` 与 `FLIPNOVSYNC` | `[SDK: um/d3dumddi.h:2154-2181]` |
| `D3DDDICAPS_DDRAW_MODE_SPECIFIC` | `Head`（入参）原样回；`Caps`、`CKeyCaps`、`FxCaps`、`MaxVisibleOverlays`、`MinOverlayStretch`、`MaxOverlayStretch` 全 0（没有叠加平面与颜色键）。这些能力按 SDK 可随显示模式变化，本驱动没有可变的项 | `[SDK: um/d3dumddi.h:2184-2203]`、`[网页: learn.microsoft.com/windows-hardware/drivers/ddi/d3dumddi/ns-d3dumddi-_ddraw_mode_specific_caps]` |
| `D3DDDICAPS_GETGAMMARAMPCAPS` | `GAMMA_CAP_RGB256x3x16`，与内核的 `RGB256x3x16` 斜坡换算同一档 | `[SDK: um/d3dumddi.h:2524；driver/dispout_calc.c:5269]` |
| `D3DCAPS9.CursorCaps` | `D3DCURSORCAPS_COLOR`（0x1） | `[SDK: shared/d3d9caps.h]` |

- `DDRAW_CAPS2_FLIPINTERVAL` 与 `FLIPNOVSYNC` 是 DirectDraw 时代的翻页标志。D3D9 用 `PresentationIntervals` 报翻页间隔，本前端两个入口的 `FlipInterval` 都原值收下、交运行时送内核。已核对的两处：x86 `d3d9.dll` 10.0.26100.9549 的模式表函数（命中 6 处）与显示模式查询函数（命中 2 处），决定模式项的刷新率与翻页间隔字段。全 `.text` 里立即数 `0x200000`/`0x400000` 共 87 处、分布在 52 个函数，其它结构也用同值立即数，没有逐处核对；呈现辅助函数里 0 处。因此"呈现路径不读这两位"与"全屏帧按 Blt 还是 Flip 与这两位无关"都是 [推断]，依据是已核对的两处与呈现辅助函数的扫描结果。
- 只有 `X8R8G8B8` 与 `R5G6B5` 报 `FORMATOP_DISPLAYMODE`；`A8R8G8B8`、16 位与 10 位格式不报。内核换模式只接受 32 位 RGB 两档（`A8R8G8B8`、`X8R8G8B8`），运行时按 `R5G6B5` 的模式建主表面时换模式入口判为不可扫描并写一次原因，内核按格式不符降级（见[能力与格式表](../../loading/caps/README.md)的"显示模式格式与 DDRAW 的应答"）。`D3DFMT_A2R10G10B10` 一类 10 位全屏模式不会被运行时当作本适配器的可用模式。

## 建设备参数的运行时校验

`CreateDeviceEx` 与 `ResetEx` 的参数先在运行时过一遍校验，全部通过才轮到驱动的建设备入口。窗口化的校验与应用参数相关，与驱动无关；全屏（`D3DPRESENT_PARAMETERS.Windowed=FALSE`）的规则读自电脑上 `d3d9.dll` 10.0.26100.9549 的校验代码（依据：全屏分支与各拒绝点的反汇编）：

| 规则 | 口径 | 依据 |
|---|---|---|
| `pFullscreenDisplayMode` 必须非空 | 全屏建设备与全屏 `ResetEx` 都要交一份 `D3DDISPLAYMODEEX`；传 NULL 直接回 `D3DERR_INVALIDCALL`（0x8876086c），不调驱动、不改显示模式。窗口化相反必须传 NULL | 校验串 `pFullscreenDisplayMode may not be NULL when not choosing Windowed mode. ValidatePresentParameters fails.`；`ResetEx` 文档写明 "must be provided for fullscreen applications, but can be NULL for windowed applications" `[网页: learn.microsoft.com/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9ex-resetex]` |
| 模式描述与 pp 一致 | `Width`、`Height`、`Format` 与 `BackBufferWidth/Height/Format` 相等，刷新率与 `FullScreen_RefreshRateInHz` 经运行时同一换算（29→30、59→60，其余原值）后相等 | `d3d9.dll` 反汇编：逐字段比较与刷新率换算 |
| `D3DDISPLAYMODEEX.Size` | 等于 `sizeof(D3DDISPLAYMODEEX)`（24），`Format` 非 0，`ScanLineOrdering` 取 0～2 | `d3d9.dll` 反汇编；`[SDK: shared/d3d9types.h:2032-2040]` |
| 刷新率与呈现间隔 | `FullScreen_RefreshRateInHz` 写模式的刷新率（0 是 `D3DPRESENT_RATE_DEFAULT`，`[SDK: shared/d3d9types.h:1533]`）；`PresentationInterval` 取 0（`DEFAULT`）、1（`ONE`）或 0x80000000（`IMMEDIATE`）直接放行，2/4/8 按能力表的 `PresentationIntervals` 位核对 | `d3d9.dll` 反汇编；`[SDK: shared/d3d9caps.h:272-277]` |
| `D3DSWAPEFFECT_COPY` 全屏可用 | COPY 只要求 `BackBufferCount` 不大于 1，全屏与窗口化同一条规则，Present 之后后备缓冲内容仍有定义 | `d3d9.dll` 反汇编；`[参考: ext-src/wine-d3d9/tests-device.c:12346]`（Windows 实测全屏 COPY、单后备缓冲回 `D3D_OK`） |

校验发生在取能力之后：全屏分支先取一次 `D3DCAPS9`（304 字节，用于核对 `PresentationInterval` 的能力位），然后才核对模式与 NULL。这就是板上"建设备被拒、用户态日志只有 `GetCaps`"的日志形态——拒绝在运行时内部，驱动的建设备入口没被调过（开发板实测，`-fs` 一轮：`CreateDeviceEx(HAL, fullscreen 1920x1080 fmt=0x00000016)` 回 0x8876086c，探针当时 `pFullscreenDisplayMode` 传了 NULL）。探针 `-fs` 因此按当前桌面模式交 `D3DDISPLAYMODEEX`（宽、高、格式、刷新率与 pp 一致），换模式的三个入口用 `ResetEx` 交同一份模式描述。

## Gamma 表与光标

| 项 | 走哪条路 | 驱动侧做什么 |
|---|---|---|
| Gamma 表 | 应用调 `IDirect3DDevice9::SetGammaRamp`，D3D9 运行时把 `D3DDP_D3D9_GAMMA_RAMP`（256×3×16）交给 dxgkrnl；内核的 `DxgkDdiSetTargetGamma` 把斜坡换算成 1024 项查找表 | 不做。D3D9 DDI 没有 Gamma 入口；UMD 只回答 `GETGAMMARAMPCAPS` 与 `D3DCAPS9.Caps2` 的 `FULLSCREENGAMMA`（告诉运行时能改 Gamma） |
| 光标 | 应用设系统光标；dxgkrnl 把指针位置与形状交给显示小端口 | 不做。D3D9 DDI 没有光标入口；UMD 只报 `D3DCAPS9.CursorCaps`。内核的指针 DDI 在 `HwCursor=1`（缺省）时写 ESMART3 光标图层 |

- 内核侧的依据：Gamma 与两个指针 DDI 都挂在显示路径上（`driver/ddi.c` 的 Gamma 与指针 DDI 入口）；Gamma 斜坡的换算与类型判据见[Gamma 斜坡接口](../../../display/color/gamma-ramp/README.md)；光标图层见[硬件光标](../../../display/scanout/cursor/README.md)。
- 探针 `-fs` 的"设一次 Gamma 再还原"走应用接口，不经过本前端；它验证的是运行时与内核这一条路。

## 主表面与扫描格式

| 项 | 口径 | 依据 |
|---|---|---|
| 自建分配 | `Flags.Primary` 在 `own_path` 里算呈现用的表面；单面、单 mip、无 MSAA、格式有 DXGI 对应值才走 | `D3D9Alloc.h` 的 `own_path` |
| 扫描格式 | 内核的翻页与模式核对只接受 32 位 RGB 两档：`A8R8G8B8`（21）与 `X8R8G8B8`（22） | `driver/dispout_vidpn.c` 的 `RkgDispCommitSourceModeValid`、`driver/dispout_calc.c` 的 `RkgDispCalcModeValid` |
| 私有数据里的格式 | `RKG_SURF_PRIV.Format` 写 DXGI 原值：21 → `B8G8R8A8_UNORM`（87）、22 → `B8G8R8X8_UNORM`（88）；内核换回 `D3DDDIFORMAT` 与提交模式比对 | `D3D9Alloc.h` 的 `format_to_dxgi`、`driver/surfdesc.h` 的 `RkgSurfDxgiToD3dddi` |
| 分配位 | 主表面置 `D3DDDI_ALLOCATIONINFO2.Flags.Primary` 与 `VidPnSourceId`；带 `SharedResource` 的主表面（D3D9Ex 全屏交换链）同样置，理由见"窗口建设备后 Reset 到全屏" | `D3D9Resource.cpp` 的 `D3D9CreateOwnAllocResource`、`D3D9Alloc.h` 的 `alloc_priv2_fill` |
| 不可扫描的格式 | 主表面的格式不是 21、22 时资源照建（Present 仍要有分配句柄），按原因记一次；内核会按"格式与提交模式不符"降级 | `D3D9Present.h` 的 `PrimaryScanoutFormatOk`、`D3D9Resource.cpp` 的 `D3D9CreateOwnAllocResource` |
| CPU 映射 | 主表面放光圈段（段 1），光圈段是系统内存、分配天然对 CPU 可见；用户态现有的不可映射处理不动，后备缓冲与前缓冲的读回（`StretchRect`、`GetRenderTargetData`、`GetFrontBufferData`）、Lock 与上传都由 GPU `blit` 经线性暂存纹理完成，见[位块传输与填充](../../resources/blt/README.md)的"CPU 映射不了的主表面"。旧显示路径时的板上实测 `Lock2` 被拒（0xC000000D） | `D3D9Alloc.h` 的 `alloc_cpu_invisible`、`copy_route` |

全屏的应用主表面由运行时按显示模式建，正常的全屏模式就是这两档。16 位色深的模式在内核的模式核对就会被拒，翻页路径不把它作为最后的处理。

## 只带 Flip 的帧

判定在 `D3D9Present.h` 的 `PresentModelFor`：带 Blt 或 ColorFill 的帧一律按 Blt 归类（就算同时带 Flip），其余带 Flip 的帧归翻页，两者都不带是其它呈现。内核的 flip 分支按同一口径按标志归类（`driver/ddi.c` 的 Present 分支）。

- 翻页帧的交帧面板与窗口化相同：`hSrcAllocation` 是源子资源的分配句柄，`hDstAllocation` 按运行时给的 `hDstResource` 为准（没给是 0，目的由内核定；全屏下是否恒为 0 未上板核对），`hContext` 是渲染用的运行时上下文（`D3D9PresentToRuntime`）。
- 交帧前照旧先 `pipe->flush` 把这一帧的渲染提交，呈现包排在已提交渲染之后。
- 翻页帧不建、不登记 GPU 拷贝程序；本设备的拷贝程序建/登记失败、或整进程已停用，都不拦翻页帧（`D3D9Present.h` 的 `DecideKitGate`；`D3D9Present_test.cpp` 的第 8 组）。

## 窗口建设备后 Reset 到全屏

应用先按窗口 640×480 建设备，再 `Reset` 到全屏 1920×1080。开发板上 TrackMania 经过这条路径（x86 程序，D3D9Ex 设备）。这一节写运行时在这条路径上的三个判定，以及本前端按实测做的改动。

| 项 | 实测 | 依据 |
|---|---|---|
| 新主表面的形态 | `CreateResource2` 带 `Flags=0x00018881`（`RenderTarget \| NotLockable \| SharedResource \| Primary \| Texture`）、`format=21`、1920×1080、`levels=1`，建两份、两份都带 `Primary`；两份都走自建分配 | 开发板实测（两份的分配句柄 `0x40001700`、`0x40001780`） |
| `pfnSetDisplayMode` | 整份日志没有 `SetDisplayMode`。运行时按 D3D9Ex 的共享主表面（DWM 合成）模型走：不改桌面模式，主表面交给 DWM 打开合成 | 开发板实测（日志逐入口记录，`trace=1`；内核日志里 DWM 进程打开这两份共享分配：`alloc … open … (pid 0000000000000688)`） |
| 这一帧的呈现标志 | `Present1` 带 `flags=0x00000001`（Blt）、`flip_interval=0`、`dst=0`；`D3D9PresentCb` 回 `hr=0` | 开发板实测 |
| 之后 | 窗口停在 640×480、没有标题栏、画面是白色；进程继续运行但不调驱动（约 3 分钟、CPU 约 0.16 核），或 `DestroyDevice` 后退出码 0。交出去的那一帧清的是黑色（`Clear ... color=0xff000000`），屏幕却是白色 | 开发板实测（`tm/r5-07.jpg`、`tm/r4-sheet.jpg`） |

- 运行时在这条路径上不调 `pfnSetDisplayMode`：它把全屏当成"共享主表面 + DWM 合成"处理，桌面模式不变。请求的模式（1920×1080）也与当时桌面模式相同，即使走独占全屏那条路也没有模式要换。
- 探针 `-fsreset` 用普通 D3D9 设备（`Direct3DCreate9` + `CreateDevice`，`OpenAdapter` 的 `Interface=9`）；开发板上游戏是 D3D9Ex 设备（`Interface=9`）。两者走同一条共享主表面路径（开发板实测）：探针在 `Reset` 后建的两个 1920×1080 主表面与游戏相同，建资源行都是 `flags=0x00018881`、`primary=1`、`vidpn=1`，都有 `carries the Primary allocation bit` 行。
- 这一帧带 Blt 而不是 Flip，与 `DDRAW_CAPS2_FLIPINTERVAL`、`FLIPNOVSYNC` 两位无关 [推断]：已核对的两处在模式表与显示模式（见"模式与格式的应答"），呈现路径的辅助函数（x86 `d3d9.dll` 10.0.26100.9549）默认置 Blt 位，Flip 是另一条分支。共享主表面模型下这一帧把应用面交给主表面，运行时按 Blt 交下来 [推断]。
- `TestCooperativeLevel` 的返回值**未完全查明**。已核对的是运行时把驱动的失败码映射成设备状态：x86 `d3d9.dll` 10.0.26100.9549 在呈现路径上比较 `0x88760868`（`D3DERR_DEVICELOST`）、`0x88760870`（`D3DERR_DEVICEREMOVED`）、`0x88760874`（`D3DERR_DEVICENOTRESET`），并用串 "Device Lost. Please call TestCooperativeLevel or Reset to try and recover." 记一次；`TestCooperativeLevel` 自己的函数体没有在反汇编里定位（设备对象的 COM 方法，没有公开符号）。已排除：驱动侧没有返回设备移除码（日志没有 `present-callback` 失败行、没有 `SetDisplayMode failed`）；不是 `Reset` 失败（`Reset` 之后应用继续以 1920×1080 渲染）。开发板读数：`-fsreset` 在 `Reset` 到全屏并呈现一帧之后，10 秒内 `TestCooperativeLevel` 一直是 `0x00000000`（`D3D_OK`）。以后出现 `0x88760868` 或 `0x88760874` 时，把同一时刻的 `D3D9PresentCb` 行与内核 `ddi: Present` 行带回。
- 本前端原来的处置：`alloc_scanout` 把 `SharedResource` 的主表面排除在扫描分配之外，分配因此不带 `D3DDDI_ALLOCATIONINFO2.Flags.Primary`、不带 `VidPnSourceId`、分配级私有数据不带 `RKG_ALLOC_PRIV_F_SCANOUT`。内核日志显示这两份 1920×1080 主表面建在段 1、`cpuvis 1`（`alloc ... (#1308): created ... seg 1 ... flags2 1 (cpuvis 1)`），内核没有可扫描的主表面。现在带 `Flags.Primary` 的资源都置这两位与 `F_SCANOUT`，就绪后放光圈段 1、驻留即获得光圈映射；共享分配带 `Primary` 位在 D3D9 这条路径上被系统接受。旧显示路径时的板上实测：`-fsreset` 的两份 1920×1080 主表面在内核日志里是 `seg 2`、`cpuvis 0`，并有 `scanout primary: segment 2 only, not cpu visible` 行；那一帧中灰占满整个屏幕。
- 判定与改动在 `D3D9Alloc.h` 的 `alloc_scanout` 与 `D3D9Resource.cpp` 的 `D3D9CreateOwnAllocResource`，单测见"单测"一节。探针 `-fsreset` 按同样的步骤复现（`Direct3DCreate9` + `CreateDevice` 窗口 640×480，`Reset` 到全屏 1920×1080，清一帧中灰并 `Present`，再轮询 `TestCooperativeLevel` 10 秒，写出返回码变化、窗口矩形与 `GetDeviceCaps`），是否同一条运行时路径由 `-fsreset` 的建资源行与游戏日志对照判定。

## 翻页间隔与立即翻页的标志

| 入口 | 入参 | 交帧回调有没有 | 驱动做什么 |
|---|---|---|---|
| `pfnPresent` | `D3DDDIARG_PRESENT.Flags` 与 `FlipInterval` | 没有；`D3DDDICB_PRESENT` 在 WDDM1_3 档没有 `SyncIntervalOverride`，WDDM2_2_2 起才有，本前端按 0x4002 档编译 | `Flags` 原值用于归类与日志，`FlipInterval` 原值写日志；都不改写、不据此拒绝 |
| `pfnPresent1` | `D3DDDIARG_PRESENT1.Flags` 与 `FlipInterval` | 同上；`D3DDDICB_PRESENT` 在 WDDM1_3 档没有 `SyncIntervalOverride`，WDDM2_2_2 起才有，本前端按 0x4002 档编译 | `FlipInterval` 原值写日志；0～4 之外只记一次原因，仍然交帧 |

- 翻页间隔与立即翻页标志由运行时送进内核的呈现结构 `D3DKMT_PRESENT`，驱动侧的交帧回调没有地方放它们 `[SDK: um/d3dumddi.h:3512-3536；shared/d3dkmthk.h:751-798]`。`pfnPresent` 与 `pfnPresent1` 的入参都带 `FlipInterval`（`D3DDDIARG_PRESENT` 的字段见 `[SDK: um/d3dumddi.h:48-56]`），驱动能做的就是原样收下：`BuildFlipPassThrough` 只解码立即位，不改写原值。
- 立即翻页有两条路：`Flags.AllowTearing` 位，或两个入口的 `FlipInterval` 为 0（`D3DDDI_FLIPINTERVAL_IMMEDIATE`）。两者都只进日志 `[SDK: um/d3dumddi.h:33-44；shared/d3dukmdt.h:1173-1185]`。
- `Present1` 的翻页间隔定义域与超范围处置见[窗口呈现](../windowed/README.md)的 `Present1` 一节。

## 日志行

| 行 | 何时写 |
|---|---|
| `SetDisplayMode resource=… sub=… allocation=0x… format=… size=…x… primary=… shared=… scannable=… decision=… mode_changed=…` | 详细日志（`D3D10UMD_D3D9_TRACE=1`）里每次进 `pfnSetDisplayMode`，调回调之前 |
| `d3d9 display mode switch #n resource=… allocation=0x… format=… size=…x… (previous valid=… allocation=0x… format=… size=…x…)` | 详细日志里每次换模式（分配或几何/格式变了）回调成功之后 |
| `d3d9 present flip flags=0x… immediate=… interval=… dst=0x… src_allocation=0x… -> pfnPresentCb (kernel flip; no copy program registration)` | 详细日志里每交一帧翻页帧；`interval` 是入口的 `FlipInterval` 原值 |
| `unsupported D3D9SetDisplayMode resource=… sub=… allocation=0x… format=… requested_private_format_attribute=… reason=private-format-conversion-not-implemented action=return-callback-hr` | 回调回 `D3DDDIERR_INCOMPATIBLEPRIVATEFORMAT`；只写第一次 |
| `SetDisplayMode rejected owner=d3d9 reason=missing-resource`、`reason=invalid-resource` 或 `reason=no-primary-allocation` | 入参不合格，回 `E_INVALIDARG`；只写第一次 |
| `SetDisplayMode resource=… reason=primary-flag-missing action=submit` | 资源没带 `Flags.Primary`；只写第一次 |
| `SetDisplayMode resource=… reason=format-not-scannable action=submit-kernel-downgrades-flip` | 换模式时格式不是 21、22；只写第一次 |
| `SetDisplayMode failed resource=… sub=… allocation=0x… format=… size=…x… hr=0x…` | 回调回其它失败码；每次 |
| `GetCaps DDRAW_MODE_SPECIFIC head=… caps=0 ckey=0 fx=0 overlays=0` | 详细日志里每次能力查询；`head` 是入参原值 |
| `unsupported D3D9 primary scanout resource=… format=… scanout_format=0 reason=format-not-scannable action=own-allocation-without-scanout` | 主表面的格式不是 21、22（建资源时）。只写第一次；`scanout_format` 为 0 表示没有可扫描的 DXGI 对应值 |

内核侧的翻页日志（`ddi: Present … (flip) … -> STATUS_SUCCESS`、`disp.flip` 的每帧行与停设备计数）见[flip 类 Present](../../../display/present/flip-present/README.md)与[翻页](../../../display/scanout/flip/README.md)。

## 现状

| 项 | 现状 |
|---|---|
| 主表面自建分配与扫描格式 | 代码完成；带 `SharedResource` 的主表面已上板（格式 22，见"窗口建设备后 Reset 到全屏"），独占全屏的主表面上板通过（探针 `-fs`，ARM64：`fs_window`、`fs_read1`）：`Flags.Primary` 走自建分配、`F_SCANOUT`、`Flags.Primary`/`VidPnSourceId`；扫描格式按 21、22 核对。带 `SharedResource` 的主表面（D3D9Ex 全屏交换链）同样置这两位与 `F_SCANOUT`，改动见"窗口建设备后 Reset 到全屏" |
| 只带 Flip 的帧交内核翻页 | 代码完成，未上板：交帧出口与窗口化同一主体，不看拷贝程序登记 |
| 窗口建设备后 Reset 到全屏 | 上板通过（探针 `-fsreset`，x86）：运行时按共享主表面 + DWM 合成走，不调 `pfnSetDisplayMode`、这一帧按 Blt 交下来；前端把共享主表面按主表面建分配（`Flags.Primary`、`VidPnSourceId`、`F_SCANOUT`）。旧显示路径时的板上实测：内核把它放进第 2 段扫描；就绪后对应路径为放光圈段 1。客户区 1920×1080，`TestCooperativeLevel` 一直是 `D3D_OK`。TrackMania 采用同一路径，在 D3D9 完整回归中通过 |
| 翻页间隔与立即翻页标志 | 代码完成，未上板：两个入口的 `FlipInterval` 原样收下写日志，值由运行时送内核 |
| 换模式 | 上板通过（探针 `-fs` 的 `fs_mode720`、`fs_modeback`：经 `ResetEx` 换到 1280×720 再换回，内核日志有 `flip: source 0 mode switch` 行）：新主表面由运行时的 `CreateResource` 按新模式重建（前端在那条路上建自建分配）；`pfnSetDisplayMode` 核对主表面标志、分配句柄与扫描格式，成功后记录当前扫描主表面并记换模式日志；私有格式属性的转换未实现，内核不会要求（`DescribeAllocation` 恒回 0） |
| 模式与格式的应答 | 代码完成，未上板：`FORMATOP_DISPLAYMODE` 与 `FORMATOP_3DACCELERATION` 按满配表成对报——`X8R8G8B8`、`R5G6B5` 两位都有，`A8R8G8B8` 两位都不报；`DDRAW_MODE_SPECIFIC` 的 `Head` 原样回；其余能力按 `D3DCAPS9` 与 `DDRAW_CAPS` 的现行值 |
| Gamma 表与光标 | 驱动侧不做事（已核清）：D3D9 DDI 没有这两个入口，Gamma 与指针分别由内核的 `DxgkDdiSetTargetGamma` 与两个指针 DDI 处理；UMD 只回答 `GETGAMMARAMPCAPS` 与 `CursorCaps` |
| `OpenResource` 的 `Flags.Fullscreen` | 没有专门分支：带 `RKG_SURF_PRIV` 的按自建表面还原，其余按 `hKMResource` 导入。运行时进入全屏时打开系统建的标准主表面走哪条，未上板核对 |

全屏的端到端判据在探针 `d3d9probe -fs`（进出全屏、换 1280×720 再换回、最小化还原后重建、Gamma 设与还原），要有人在场时运行。窗口建设备后 `Reset` 到全屏这条路径的判据在探针 `d3d9probe -fsreset`（`fr_rect`：客户区 1920×1080；`fr_coop`：10 秒内 `TestCooperativeLevel` 都是 `D3D_OK`）；它只画一帧恒定中灰，不闪烁，可以直接运行。运行步骤与验证记录见 [全屏呈现的测试](testing.md)。`fr_rect` 看客户区：全屏窗口去掉边框后窗口矩形与客户区相同，探针同时打印两者，边框还在时两者不同。

## 单测

`D3D9Present_test.cpp` 的第 8、9 组与 `D3D9Caps_test.cpp` 的第 5 组（注册在 `src/panfrost/lib/kmod/meson.build`，x64 档运行）：

- 呈现模型：5 个定义位全组合（32 组）与 Reserved 未定取值，只带 Flip 一类的是翻页。
- 翻页间隔与立即翻页标志照传：同 32 组 × 间隔 0～7 与全 1，`Present` 与 `Present1` 都带间隔字段；原值逐项带回，立即位按 `AllowTearing` 或间隔 0 解出。
- 主表面扫描格式：`D3DDDIFORMAT` 0～130 逐个输入，只有 21、22 能扫；DXGI 值与 `D3D9Alloc.h` 的 `format_to_dxgi` 一致。
- 全屏帧形态：`Present` 与 `Present1` 的 Flip 帧、间隔 0/1/超范围、拷贝程序停用时 Flip 帧照交。
- 换模式：`D3DDDIFORMAT` 0～130 逐个输入，只有 21、22 判 `submit`，其余判 `submit-degraded`；没带 `Flags.Primary` 判 `submit-not-primary`，没有分配判 `reject-no-allocation`；同一分配再交不算换模式，换到 1280×720、只换格式或只换分配都算。
- 私有格式失败码：`0x8876087A` 与 `MAKE_D3DDDIHRESULT(2170)` 一致；`S_OK`、`E_INVALIDARG`、`E_FAIL`、`D3DDDIERR_DEVICEREMOVED` 与相邻的 2171 都不算。
- 显示模式格式：格式表逐行裁剪后 `FORMATOP_DISPLAYMODE` 与 `FORMATOP_3DACCELERATION` 成对；只有 `X8R8G8B8` 与 `R5G6B5` 两位都有，不能混色时两位一起清，`A8R8G8B8` 两位都不报。
- 主表面分配位：`D3D9Alloc_test.cpp` 的 `alloc_scanout` 用例——带 `Flags.Primary` 的（含 `SharedResource` 的 D3D9Ex 全屏主表面）判扫描；共享但不是主表面的（D3D9Ex 共享纹理）不判扫描；空输入不判。
- 主表面的 CPU 映射与读回路线：`D3D9Alloc_test.cpp` 第 9 组与 `D3D9PipeLock_test.cpp` 第 3 组，用例见[位块传输与填充](../../resources/blt/README.md)的"测试"。

板上已经进过全屏（TrackMania 切全屏，见"窗口建设备后 Reset 到全屏"）：主表面形态 `0x00018881`、格式 21、1920×1080 已按原样进 `D3D9Alloc_test.cpp` 的用例。其余各项按 SDK 逐值输入；上板后把实收的模式、格式、分配句柄与回调失败码继续补进测试。

## 排障

| 现象 | 原因 | 处理 |
|---|---|---|
| 全屏 `CreateDeviceEx` 回 `D3DERR_INVALIDCALL`（0x8876086c），用户态日志只有 `OpenAdapter` 与 `GetCaps`、没有建设备 | 运行时的参数校验拒绝，没到驱动 | 查应用是否交了与 `D3DPRESENT_PARAMETERS` 一致的 `D3DDISPLAYMODEEX`（全屏必须交，窗口化必须传 NULL，见"建设备参数的运行时校验"）；探针 `-fs` 已按当前桌面模式交，再失败时把 `fs: CreateDeviceEx` 行与 `fs: display` 行带回对照 |
| 窗口建设备后 `Reset` 到全屏，日志没有 `SetDisplayMode`、只有一帧 `Present1 flags=0x1`（Blt），窗口停在原尺寸且是白色；那一帧 `Clear ... color=0xff000000`（黑），屏幕却是白色 | 运行时按 D3D9Ex 共享主表面 + DWM 合成走；主表面没有 `Flags.Primary` 与 `F_SCANOUT` 时内核没有可扫描的主表面，交出去的那一帧没有落到屏上 | 看建资源行 `flags=0x00018881` 与 `OwnAlloc … scanout=1` 之后有没有 `primary shared resource carries the Primary allocation bit`；内核日志看这两份分配的 `alloc … seg` 是不是 2、`cpuvis` 是不是 0。探针 `-fsreset` 的 `fr_rect` 与 `fr_coop` 按同样的步骤复现，是否同一条运行时路径由建资源行对照判定 |
| 应用进全屏后画面不动或黑，日志有 `d3d9 present flip … -> pfnPresentCb` 且 `D3D9PresentCb ok` | 帧交出去了，内核翻页没生效 | 看内核 `diag: stop device: disp present counts` 的 `flip_downgraded`、`downgrade_<key>`；`downgrade_format` 说明分配格式与提交模式不符，`downgrade_pitch` 说明行距不符。再核主表面是不是 21、22 与分配是否在段 2 |
| 换模式后画面不换，日志有 `d3d9 display mode switch #n` 与 `D3D9PresentCb ok` | 新主表面交给了扫描，内核没换模式 | 看内核的 `commit:` 行与 `RkgDispCommitSourceModeValid` 的拒绝行；模式只接受 32 位像素的平面图形 |
| 日志有 `reason=format-not-scannable` | 主表面用了 16 位或 10 位格式 | 应用改用 `X8R8G8B8`/`A8R8G8B8` 的全屏模式。运行时按能力表的 `FORMATOP_DISPLAYMODE` 选模式；`R5G6B5` 报告显示模式位，运行时可能列出 16 位模式，内核按格式不符降级 |
| `Present` 返回 `E_FAIL`，日志有 `present skipped … reason=no-source-allocation` | 源不是自建分配的表面 | 看建资源形态日志 `CreateResource shape` 的 `-> own-allocation` 与否 |
| `SetDisplayModeCb` 返回失败，日志有 `SetDisplayMode failed` | 主分配为空、运行时回调缺失、资源没带 `Flags.Primary` 或运行时拒了这个模式 | 先看同一 `hResource` 的建资源日志有没有分配句柄与 `primary=1`；有 `reason=primary-flag-missing` 说明运行时交来的不是主表面。模式本身的取舍看内核的 `commit:` 行 |
| 日志有 `reason=private-format-conversion-not-implemented` | 内核要求私有格式属性 | 本前端没有私有格式分配路径；把 `requested_private_format_attribute` 带回，查内核为何不按 0 处理 |
| 全屏时后备缓冲与前缓冲的读回全为 0（`d3d9probe -fsblack` 的 `fb_source`、`fb_front` 判黑），调用都返回成功，屏上画面正确；用户态日志有 `D3DKMTLock2 failed (nt=0xC000000D, …)` | 读回对主表面做了 CPU 拷贝，主表面不报 `CpuVisible` | 见[位块传输与填充](../../resources/blt/README.md)排障表的同一现象 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Present.h` | `PresentModelFor`、`FlipFrame`、`FlipImmediate`、`BuildFlipPassThrough`、`PrimaryScanoutFormatOk`、`PrimaryScanoutDxgi`、`FlipIntervalDefined`、`DisplayModePrimary`、`DisplayModeState`、`DisplayModeChanged`、`DecideModeSwitch`、`SetDisplayModeHrNeedsPrivateFormat` |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp` | `D3D9Present`、`D3D9Present1`（入口）、`D3D9PresentFrame`（共用交帧主体）、`D3D9PresentToRuntime`（出口与翻页日志）、`D3D9CreateOwnAllocResource`（主表面分配与扫描格式核对） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc.h` | `own_path`、`alloc_scanout`、`display_target`、`format_to_dxgi` |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9State.cpp` | `D3D9SetDisplayMode`（核对、交回调、记录当前扫描主表面） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Private.h` | `D3D9Device` 的 `scanout_*` 字段（换模式记录） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp` | `D3D9FillCaps`、`D3D9GetCaps` 的 `DDRAW`、`DDRAW_MODE_SPECIFIC` 与 `GETGAMMARAMPCAPS` 应答 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Caps.h` | `TrimOperations`、`RuntimeFormatRule`（显示模式格式位） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Present.h` | `DisplayModeFormatOk`（显示模式格式判定） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Present_test.cpp` | 第 8、9 组单测 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc_test.cpp` | 自建分配判定（`alloc_scanout` 的主表面与共享主表面） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Caps_test.cpp` | 第 5 组单测（显示模式格式位） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[资源与传输](../../resources/README.md)（`D9-RES`）、[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）
被依赖：无
<!-- docs-tree:deps:end -->

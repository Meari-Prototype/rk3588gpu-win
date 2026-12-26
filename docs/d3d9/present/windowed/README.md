---
id: D9-PRES-WIN
title: 窗口呈现
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Present.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9State.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Private.h
  - mesa:src/gallium/frontends/d3d10umd/common/PresentKit.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Present_test.cpp
  - mesa:src/panfrost/lib/kmod/meson.build
---
# 窗口呈现

D3D9 的 `Present` 在 `D3D9Resource.cpp` 的 `D3D9Present`，交帧主体是 `D3D9PresentToRuntime`。D3D9Ex 翻页模型走 `Present1`（`D3D9Present1`），与 `Present` 共用交帧主体 `D3D9PresentFrame`；`Flush1` 与 `Flush` 同走 `pipe->flush` 冲批。前端自己不做扫描输出：批次由 `pipe_context::flush` 提交，交帧经运行时回调 `pfnPresentCb`（`D3DDDI_DEVICECALLBACKS` 第 6 项），帧以 KMT 分配句柄的形式交给 dxgkrnl。出口判定在纯逻辑头 `D3D9Present.h`。交帧的源必须是前端自建分配的表面（见[资源与分配](../../resources/alloc/README.md)）。窗口化的 Blt 帧还要求交帧用的上下文已登记 GPU 拷贝程序，否则 GPU 内核驱动拒收，画面不上屏（见"交帧用的上下文与拷贝程序登记"一节）。

## 职责

- 负责：`pfnPresent` 与 `pfnPresent1` 的交帧出口判定（`D3D9Present.h` 的 `DecidePath`：回调、源分配、多采样、运行时上下文）、`D3DDDICB_PRESENT` 的字段口径、交帧前 GPU 拷贝程序的建与登记判定（`D3D9Present.h` 的 `DecideKitGate`）、交帧成败与拒绝的日志；`pfnFlush1` 的冲批与裁内存请求的处置。
- 不负责：呈现用表面的自建分配与分配句柄，归[资源与分配](../../resources/alloc/README.md)（`D9-RES-ALLOC`）；GPU 拷贝程序本体与内核侧登记，归[blit 交换链](../../../d3d-umd/present/blt-swapchain/README.md)（`D3D-PRES-BLT`）；全屏独占与换模式，归[全屏独占与换模式](../fullscreen/README.md)（`D9-PRES-FULL`）；设备丢失与移除，归[设备丢失与移除](../device-lost/README.md)（`D9-PRES-LOST`）。

## 帧怎么交出去

panfrost 屏不设 `flush_frontbuffer`，批次与交帧分三步：

1. 携带 Blt 位的帧先确认交帧用的上下文已登记 GPU 拷贝程序。第一次遇到时建拷贝程序并登记；登记不成就写原因、返回 `E_FAIL`，不继续。
2. 交帧前 `pipe->flush` 把本帧渲染提交（`D3D9Resource.cpp` 的 `D3D9FlushLabeled`，日志里有一行 `d3d9 flush label=D3D9 present pre-flush`）。
3. 调运行时 `pfnPresentCb(hRTDevice, &cb)`，`D3DDDICB_PRESENT` 的字段口径同 D3D10/11 前端 `DxgiFns.cpp` 的 `PresentCbSubmit`（Blt 路），结构与入口是 D3D9 DDI 的那套 `[SDK: um/d3dumddi.h:4315、:3512-3546]`：

| D3DDDICB_PRESENT 字段 | 取值 |
|---|---|
| `hSrcAllocation` | 源子资源的 KMT 分配句柄。呈现用的表面由前端自建分配（见[资源与分配](../../resources/alloc/README.md)），存在 `surfaces[].allocation` |
| `hDstAllocation` | 运行时给了目的资源时是它的分配句柄，否则 0（目的由内核定）`[SDK: um/d3dumddi.h:3515]` |
| `hContext` | 渲染所用的运行时上下文（panfrost 组经回调传输映射，`panfrost_wddm_context_runtime_hcontext`），呈现包排在已提交渲染之后 |
| `BroadcastContextCount` | 0（单上下文，不广播） |

- 窗口化 Present（`Flags.Blt`）与全屏翻页（`Flags.Flip`）经过同一条回调路：`D3DDDICB_PRESENT` 没有"呈现模型"字段，两者的区别只落在源分配（后备缓冲 / 主表面）与目的上。
- 成败各写一条限频日志 `D3D9PresentCb ok|FAILED #n: hr=… hSrcAllocation=… hDstAllocation=… hContext=…`（前 3 条全打，之后缺省每 1024 条一条，同 D3D10/11 前端 `PresentCbSubmit` 的口径）。

### 应用的 Present 没到驱动

驱动日志里一次 `Present` / `Present1` 都没有、程序每帧报 `can't present device 0x80004001` 时，原因通常不在交帧路径，而在本帧之前某个设备入口返回了 `E_NOTIMPL`：d3d9.dll 把它记成设备错误，下一次 `Present` 直接把该 HRESULT 交回应用并把错误清零，不调用驱动的 `pfnPresent` / `pfnPresent1`。反汇编与日志判读见[设备与状态](../../device/README.md#ddi-返回失败时运行时怎样处理)。开发板实测：Tropics 60 秒内驱动收到 217 次 `DrawIndexedPrimitive`、0 次 `Present`/`Present1`，程序的 204 次 `do_swap` 全部是这个码。

## 窗口交换链的后备缓冲

窗口化的 `D3DSWAPEFFECT_COPY` 交换链，运行时把后备缓冲建成普通渲染目标。`Flags.RenderTarget` 在，`Flags.Texture` 不在，`Flags.Primary` 与 `Flags.DiscardRenderTarget` 都不在。

开发板实测 `d3d9probe -clear` 的一份是 `D3DFMT_X8R8G8B8`（22）、256×256、单面、单 mip、无 MSAA。它的 pipe 格式是 282、bind 是 `0x100082`，即 `PIPE_BIND_RENDER_TARGET`、`PIPE_BIND_DISPLAY_TARGET`、`PIPE_BIND_SHARED`。

- 这类表面采用自建分配，`surfaces[].allocation` 有句柄，Present 交得出去。D3D10/11 前端的窗口后备缓冲同样按 `D3D10_DDI_BIND_PRESENT` 采用共享路径（`Resource.cpp` 的建资源分支）。
- 后备缓冲落在屏建时没有分配句柄，Present 取不到源分配。开发板实测三个架构的 `d3d9probe -clear` 都建成设备、读回全红，只有 Present 返回 `0x80004005`；日志是 `unsupported pipe resource has no D3DKMT allocation … format=282 bind=0x100082` 与 `present skipped owner=d3d9 reason=no-source-allocation … flags=0x00000001`。
- 渲染目标纹理（`Flags.Texture` 在）与 D3D9Ex flip 模型的后备缓冲仍落在屏建，没有分配句柄。它们当 Present 源时照样返回 `no-source-allocation`。
- 自建分配要运行时提供 `pfnAllocateCb`。运行时没有提供这一槽时这类表面落回屏建，日志写 `own allocation unavailable owner=d3d9-resource reason=missing-pfnAllocateCb`，Present 仍返回 `no-source-allocation`，资源本身照建得出来。

## Present1：D3D9Ex 翻页模型的多源呈现

`pfnPresent1` 的入参是 `D3DDDIARG_PRESENT1`：源资源数组与个数、目的资源与子资源号、呈现标志、翻页间隔、脏矩形数组与个数 [SDK: um/d3dumddi.h:2863-2883]。交帧回调 `D3DDDICB_PRESENT` 只有一个 `hSrcAllocation` [SDK: um/d3dumddi.h:3512-3546]，一次回调只能交一个源；`D3D9Present1` 只交第 0 个源并返回它的结果，第 1 个源起不交给交帧回调，只记日志（`UmdPolicy.h` 的 `SubmitPresent1Surfaces`，与 D3D10/11 前端的 `pfnPresent1` 共用）。依据是 D3D10/11 前端的开发板实测：同一次 `pfnPresent1` 里每个面调一次 `pfnPresentCb` 时，第二次回调每次返回 `E_INVALIDARG`（`0x80070057`），LogonUI 停在登录界面。D3D9 的 `pfnPresent1` 与 DXGI 的同为 WDDM 1.3 加入的呈现 DDI，入参形状相同，按同一结论处理 [推断]；开发板上没有 D3D9 多源的用例。第 0 个源走与 `pfnPresent` 相同的主体（`D3D9PresentFrame` 调 `D3D9PresentToRuntime`），出口判定与拷贝程序登记逐项相同。源数为 1 时，交这个源的过程与 `pfnPresent` 相同。窗口化的 Blt 帧照旧要求交帧上下文已登记 GPU 拷贝程序。

| 入参 | 处置 |
|---|---|
| `phSrcResources` / `SrcResources` | 只交第 0 个源，`Present1` 返回它的结果（失败码原样返回）。第 1 个源起不交，每源写一行 `not presented`。数组为空或个数为 0 时一个源都不交，回 `E_INVALIDARG`，写 `reason=no-surface-array` 或 `reason=zero-surfaces` |
| `hDstResource` / `DstSubResourceIndex` | 与 `Present` 相同：非零时它的分配句柄进 `hDstAllocation`，否则目的由内核定 |
| `Flags` | 与 `Present` 相同的 `D3DDDI_PRESENTFLAGS`，进同一条出口与登记判定 |
| `FlipInterval` | 不交给回调：驱动交帧回调的结构没有这个字段，同步间隔由运行时送进内核的呈现结构（见[呈现与交换链的 DDI 规则](../../../external/d3d-runtime/present-ddi.md)的"同步间隔的去向"）。只接受 0～4（5 的 `IMMEDIATE_ALLOW_TEARING` 只用于 PresentCb 的 `SyncIntervalOverride` 字段 [SDK: shared/d3dukmdt.h:1181-1184]），5 起算超出，写一次 `reason=flip-interval-out-of-sdk-range` 并仍然交帧 |
| `pDirtyRects` / `DirtyRects` | 脏矩形只核对、不交出：交帧回调没有脏矩形字段 [SDK: um/d3dumddi.h:3512-3546]，内核的 GPU 拷贝程序按整面拷。非零时写一次 `reason=dirty-rects-ignored`，仍然交帧。个数非零而数组为空是无效调用，一个源都不交，回 `E_INVALIDARG`，写 `reason=dirty-rects-without-array` |

- 源的分配要求与 `Present` 相同：只有自建分配的表面有分配句柄（判定见[资源与分配](../../resources/alloc/README.md)的 `own_path`），屏建资源回 `no-source-allocation`。
- 入参核对在交第 0 个源之前做完，与 D3D10/11 前端的 `pfnPresent1` 共用 `UmdPolicy.h` 的 `CheckPresent1Args`；次序是数组为空、个数为 0、脏矩形个数非零而数组为空。
- 源资源句柄为 0 时取当前渲染目标 0，与 `Present` 相同；这条规则只用在交出去的第 0 个源上。因此源句柄为 0 不算无效入参，核对函数不读源句柄。
- 源句柄解析不出子资源或源资源时，交帧主体写一次 `reason=invalid-source-resource` 行（对象是源句柄、字段是子资源号、返回码 `E_INVALIDARG`），两个入口共用，见"日志行"一节。
- 一次 `Present1` 是一帧：只有第 0 个源经过交帧主体，源待上传时的上传、拷贝程序的登记判定、交帧前的 flush、交帧回调、设备状态的记录与呈现计数（`D3D9Present count #n`）在一次调用里都只做一次。第 1 个源起不经过交帧主体，不上传、不计数。
- 每源的日志：前 3 次调用、源数与上一次调用不同、第 0 个源失败时，第 0 个源写一行 `D3D9Present1 #n: source …`，其余的源各写一行 `not presented`，再写一行汇总；其余按采样口径，见"日志行"一节。源数组的实收形态另在详细日志（`D3D10UMD_D3D9_TRACE=1`）的 `Present1 data=… srcs=… count=… flip_interval=… dirty_rects=…` 行里。
- 开发板实测：TrackMania 从窗口 `Reset` 到全屏的那一帧经 `Present1` 交出，`flags=0x00000001`（Blt）、`flip_interval=0`、`dst=0`，`D3D9PresentCb` 返回 `hr=0`；开发板上没有覆盖多源的用例。

## Flush1

`pfnFlush1` 的入参是 `D3DDDI_FLUSH_FLAGS` [SDK: um/d3dumddi.h:2810-2813]：0 是普通 flush，`TRIM_MEMORY`（0x2）要求驱动裁内存。驱动照 `pfnFlush` 冲批（`pipe->flush`，`PIPE_FLUSH_ASYNC`），回 `S_OK`。

- 本驱动没有驻留管理：`TRIM_MEMORY` 写一次 `reason=trim-memory-not-implemented`，只冲批。
- 未定义位：头文件未规定未定义位的处置，按保守口径照冲 [推断]，写一次 `reason=unknown-flush-flags`，记下原值与未知位。
- 两个原因各记第一次，之后只计数。

## 交帧用的上下文与拷贝程序登记

GPU 内核驱动只在登记过拷贝模板的普通上下文上受理 Blt 与 ColorFill 呈现。没登记时返回 `STATUS_NOT_SUPPORTED`（`0xc00000bb`），原因串是 `blt/fill on a non-null context without a present blt registration`。判定在 `RkgLogBltOnAppContext`（`driver/ddi_disp.c`）。只携带 Flip 一类标志的帧不看登记。内核怎样按登记写拷贝指令，见 [blit 与颜色填充类 Present 的参考](../../../display/present/blt-present/reference.md)。

### 交帧用的是哪个上下文

| 项 | 内容 |
|---|---|
| 交帧的 `hContext` | `panfrost_wddm_context_runtime_hcontext(device->pipe)`：设备 pipe 的 panfrost 组经回调传输映射成运行时上下文句柄（`D3D9Resource.cpp` 的 `D3D9PresentToRuntime`；`panfrost_wddm_context_runtime_hcontext` 在 `pan_context.c` [参考: src/gallium/drivers/panfrost/pan_context.c:1490-1501]） |
| 每台设备几个 | 一个。`CreateDevice` 只调一次 `context_create`，D3D9 前端没有别的 pipe（`D3D9Adapter.cpp`） |
| 何时建 | 建 pipe 时 panfrost 建组，组经 `pfnCreateContextVirtualCb` 建运行时上下文（`pan_csf.c` 的组创建 [参考: src/gallium/drivers/panfrost/pan_csf.c:2085-2109]；回调入口 `rt_create_context_virtual` 在 `pan_wddm_xport_d3dddi.c` [参考: src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c:872-904]） |
| 何时销毁 | `DestroyDevice` 拆 pipe（`D3D9State.cpp`）：先等上下文自己的作业，再销毁组，组经 `pfnDestroyContextCb` 销毁运行时上下文（`pan_csf.c` [参考: src/gallium/drivers/panfrost/pan_csf.c:2325-2381]；`pan_wddm_xport_d3dddi.c` [参考: src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c:906-921]） |
| 中途会不会换 | 组不可用时 `panfrost_context_reinit` 拆旧组、建新组，句柄随之改变；重建失败时句柄清零，取到 NULL（`pan_context.c` [参考: src/gallium/drivers/panfrost/pan_context.c:1561-1604]） |

- 一个进程可以有多台 D3D9 设备，每台各有自己的上下文。登记只在登记的那个上下文上有效。
- 开发板上的 WPF 进程打开了三次适配器（三行 `OpenAdapter: ACCEPT Interface=9`），只建了一台设备：只有一行 `panfrost screen ok`，三次 `D3D9PresentCb` 是同一个 `hRTDevice` 与 `hContext`（开发板实测）。

### 登记怎么做

做法与 D3D10/11 前端相同，用同一份拷贝程序代码（`PresentKit.cpp`），见 [blit 交换链的设计](../../../d3d-umd/present/blt-swapchain/design.md)的"登记给交帧用的上下文"一节。

1. 每台设备第一次交携带 Blt 位的帧时，`D3D9Resource.cpp` 的 `D3D9PresentKitPrepare` 调 `PresentKit_Create` 建拷贝程序。回调表传设备里收的运行时回调前缀副本（到 WDDM2_1_2 块，共 53 项）。
2. 调 `PresentKit_RegisterOwner`，以 `hRTAdapter` 为首参发 Escape `0xC41`。`hContext` 从同一个 pipe 用交帧的同一个函数取，因此登记落在交帧用的上下文上。
3. 成功后设备记下登记用的上下文句柄。之后每帧比对：相同就直接交帧；不同说明组重建过，旧上下文与它的登记已随之释放，在新上下文上再登记一次。
4. `DestroyDevice` 拆完 pipe 之后由 `D3D9PresentKitRelease` 收回拷贝程序（释放 GPU 地址、分配、分页队列），再拆屏。此时上下文已销毁，内核已释放登记，不会再有呈现去调用模板流。

- 拷贝程序与登记的状态记在设备里（`D3D9Private.h` 的 `D3D9Device`，`present_kit*` 字段），不另建表。
- 设备的回调表按编译档 WDDM1_3 声明，收不下拷贝程序要的 WDDM2 回调，因此传前缀副本。`PresentKit.cpp` 用编译期断言核对它读的 11 个回调都在这段前缀里。
- 登记用的适配器句柄在 `CreateDevice` 时从 `OpenAdapter` 存下的 `hRTAdapter` 取（`D3D9Adapter.cpp`）。

### 交帧前的判定

判定在 `D3D9Present.h` 的 `DecideKitGate`，只对 `DecidePath` 已判可交的帧做。次序如下，前一条成立就不看后面：

| 次序 | 条件 | 结果 |
|---|---|---|
| 1 | 没有 Blt 与 ColorFill 位（全屏 Flip 等） | 不看登记，仍然交帧 |
| 2 | 携带 ColorFill 位 | 不交：内核的 GPU 拷贝只做 Blt |
| 3 | 源格式不是 `A8R8G8B8`（21）、`X8R8G8B8`（22）、`A2B10G10R10`（31） | 不交：内核的 GPU 拷贝不接受 16 位与 8 位格式 |
| 4 | 这份 DLL 没编拷贝程序（软件档） | 不交 |
| 5 | 本设备已登记，上下文与这一帧相同 | 交帧 |
| 6 | 本设备已登记，上下文变了 | 在新上下文上再登记，成功后交帧 |
| 7 | 本设备建或登记失败过 | 不交 |
| 8 | 本设备未建，本进程别的设备失败过 | 不交 |
| 9 | 本设备未建 | 建并登记，成功后交帧 |

- 格式的依据：自建分配的分配记录写 DXGI 格式，内核经 `RkgSurfDxgiToD3dddi`（`driver/surfdesc.h`）换回 `D3DDDIFORMAT`，模板选择在 `RkgDispCalcPBltSwap`（`driver/dispout_calc.c`）：21、22 用普通模板，31 用 10 位转换模板。
- 已登记的设备不受本进程别的设备失败的影响：它的登记在自己的上下文上照样有效。

### 登记失败时怎么退

- 建或登记失败后，这台设备的 Blt 帧返回 `E_FAIL`，不调 `pfnPresentCb`。本进程此后新建的设备也不再建拷贝程序，Blt 帧同样返回 `E_FAIL`。
- 不退回 GDI 读回：D3D9 的 DDI 不把窗口句柄交给驱动，`D3DDDIARG_PRESENT` 与 `D3DDDICB_PRESENT` 都没有窗口字段，前端无处可画 `[SDK: um/d3dumddi.h:48-56、:3512-3537]`。
- 不照旧交帧：照旧交帧时运行时返回成功、内核拒收，应用以为帧已上屏，窗口却一直不变。返回错误至少让运行时与应用知道这一帧没有交出去。
- 失败一次就停用整个进程的建：失败原因（屏不是 panfrost、架构、编译、内核拒登记）对同进程的其它设备一样成立，重试只会重复同一串日志。D3D10/11 前端是同一口径，两个前端的停用标记各管各的。

### 日志行

| 行 | 何时写 |
|---|---|
| `present kit: registered with context=… device=… version=2 … src_fmt=21 owner=d3d9` | 内核收下登记（`PresentKit_RegisterOwner`）。`context` 与 `D3D9PresentCb` 行的 `hContext` 是同一个值 |
| `present kit: owner=d3d9 device=… hRTDevice=… ready and registered on context=… (first blt present\|after context change); …` | 本设备登记成功（`D3D9PresentKitPrepare`） |
| `present kit: owner=d3d9 device=… context changed … -> … (panfrost group rebuilt; …); registering the copy program again` | 交帧的上下文变了，再登记（`D3D9PresentKitPrepare`） |
| `present kit: owner=d3d9 device=… hRTDevice=… context=… has no copy program\|could not register the copy program (reason above); … return E_FAIL without pfnPresentCb …` | 建或登记失败。原因行在它上面，格式见 [blit 交换链的日志与开关](../../../d3d-umd/present/blt-swapchain/reference.md) |
| `WARNING: d3d9ddi: present skipped owner=d3d9 reason=… kit_state=… format=… <宽>x<高> flags=0x… device=… context=… resource=… sub=… src_allocation=0x… -> E_FAIL without pfnPresentCb (miss #n)` | 这一帧因登记不交（`D3D9PresentToRuntime`，字段格式在 `D3D9Present.h` 的 `FormatKitSkipFields`）。每种原因进程内只写第一次 |
| `present kit: owner=d3d9 device=… dropped with the device (state=…, copy program destroyed\|not held) gpu_copy=… reregistered=… skipped=…: <六个原因>=…` | 拆设备时的汇总（`D3D9PresentKitRelease`）。只交过 Flip 帧或没交过帧的设备不写 |
| `unsupported D3D9Present\|D3D9Present1 owner=d3d9 reason=invalid-source-resource src_handle=… sub=… -> E_INVALIDARG (miss #n)` | 交帧主体（`D3D9PresentFrame`）解析不出源的子资源或源资源，两个入口共用（`D3D9` 后面是入口名）。对象是源句柄，字段是子资源号，返回码 `E_INVALIDARG`。只写第一次 |
| `present1 rejected owner=d3d9 reason=<原因> phSrcResources=… SrcResources=… pDirtyRects=… DirtyRects=… flags=0x… -> E_INVALIDARG, no source presented (miss #n)` | `Present1` 的入参无效，一个源都不交。`reason` 是 `no-surface-array`（源数组为空）、`zero-surfaces`（个数为 0）、`dirty-rects-without-array`（`DirtyRects` 非零而 `pDirtyRects` 为空）。每种原因只写第一次 |
| `D3D9Present1 #n: source <源号>/<源数> hResource=… sub=… hr=0x…` | `Present1` 只交第 0 个源，交完写这一行：源号恒为 0，`hr` 是这个源的结果，`#n` 是 `Present1` 的调用序号。前 3 次调用、源数与上一次调用不同（按采样口径限次）、第 0 个源失败（按采样口径限次）时写，其余按采样口径（缺省每 1024 次调用一次，详细开关下每 60 次） |
| `D3D9Present1 #n: source <源号>/<源数> not presented: hResource=… sub=… reason=only source 0 goes to pfnPresentCb, one PresentCb per Present1 call (the DXGI runtime rejects a second one with E_INVALIDARG) (not presented #k)` | 源数大于 1 时，第 1 个源起每源一行：这个源不交给交帧回调。`#k` 是进程内不交的源的累计个数。写的时机同上一行；进程内第一个不交的源不在这些时机时也写一次 |
| `D3D9Present1 #n: SrcResources=… presented=… dst=…/… flags=0x… flip_interval=… DirtyRects=… hr=0x…` | 同一次调用的汇总行，写在各源的行之后：`presented` 是实际交出的源数，为 0 或 1（第 0 个源成功为 1，失败为 0），`hr` 是 `Present1` 的返回值，即第 0 个源的结果。写的时机同第 0 个源的行 |
| `present1 owner=d3d9 reason=dirty-rects-ignored DirtyRects=… pDirtyRects=… action=whole-surface-copy` | `Present1` 的脏矩形不交出（交帧回调没有这个字段，GPU 拷贝按整面拷）。只写第一次 |
| `present1 owner=d3d9 reason=flip-interval-out-of-sdk-range FlipInterval=… action=ignored` | 翻页间隔超出 SDK 的 0～4（5 是 PresentCb 的 `SyncIntervalOverride` 专用）。仍然交帧，只写第一次 |
| `flush1 owner=d3d9 reason=trim-memory-not-implemented D3DDDI_FLUSH_FLAGS=0x… action=flush-only` | `Flush1` 带 `TRIM_MEMORY`，本驱动只冲批。只写第一次 |
| `flush1 owner=d3d9 reason=unknown-flush-flags flags=0x… unknown=0x… known=0x… action=flush-only` | `Flush1` 带未定义位，仍然冲批。只写第一次 |

`reason=` 的取值：

| reason | 含义 |
|---|---|
| `colorfill-not-on-gpu-copy` | 帧携带 ColorFill 位 |
| `format-not-on-gpu-copy` | 源格式不是 21、22、31 |
| `no-copy-program-in-this-build` | DLL 没编拷贝程序 |
| `copy-program-build-failed` | 本设备建拷贝程序失败过 |
| `present-blt-register-failed` | 本设备登记失败过（含换上下文后再登记失败） |
| `copy-program-off-in-process` | 本设备未建，本进程别的设备已失败 |

## 拷贝完成后帧怎么到屏上

窗口化的 Blt 帧交出去以后，目的由 dxgkrnl 定。本板的 GPU 是只渲染的适配器，帧经过一块暂存表面到屏上：

1. 第一次交帧时，dxgkrnl 在应用的设备里建一块暂存表面：标准分配类型 3（`STAGINGSURFACE`），窗口客户区尺寸，`X8R8G8B8`，段 1 系统内存。之后每帧复用它（开发板实测）。
2. dxgkrnl 在应用的上下文上调 `DxgkDdiPresent`：源是后备缓冲，目的是这块暂存表面，标志只有 Blt（`0x1`）（开发板实测）。GPU 内核驱动写拷贝指令，GPU 在应用的队列上执行拷贝程序。
3. 这次提交完成（`DMA_COMPLETED`）后，系统按 CPU 读暂存表面，把内容交给 DWM 合成。这一步不经过内核驱动与用户态驱动：内核日志里此后只有 DWM 自己的合成提交，没有第二次呈现（开发板实测）[推断]。

- 暂存表面在 GPU 侧按回写缓存映射，在 CPU 侧是写合并映射（分配私有数据的缺省缓存属性见 `RKG_ALLOC_PRIV_F_UNCACHED`，`driver/rk3588gpu_wddm.h`；页表位在 `driver/paging.c` 的 `RkgPteFromDxgk`）。GPU 拷出的像素先进 GPU 的 L2，写回内存之后 CPU 才读得到。
- 环序言只在作业开头写回缓存，作业末尾不写回（`driver/jobseq.c` 的 `JsPrepare` 只在序言里写 `FLUSH_CACHE2`）。因此拷贝程序的模板流要在返回内核之前自己写回缓存，见 [blit 交换链的设计](../../../d3d-umd/present/blt-swapchain/design.md)的"模板流与登记"一节。
- D3D10/11 的 BitBlt 模型窗口帧经过同一条路：同样的类型 3 暂存表面、同样的拷贝程序（开发板实测）。
- 屏幕什么时候重新合成这个窗口，由系统定；驱动能保证的只是"报告完成时像素已在内存里"。模板流在执行完计算后要自己写回缓存才能保证这一条：不写回时只交一帧，屏上是上一帧，WPF 窗口一直黑；屏上别处一有变化（另开一个窗口），窗口立刻显示出交上去的那一帧（开发板实测）。WPF 那次只交过 1 帧，因此是系统重新读了暂存表面，那时像素已被后续作业写回内存 [推断]。

## 交不出去的原因

判定在 `D3D9Present.h` 的 `DecidePath`，顺序为回调、源分配、多采样、运行时上下文。四项都满足后再过上一节的登记判定。交不出去返回 `E_FAIL`，原因按对象与取值写一行（`present skipped owner=d3d9 reason=…`），同一原因只写第一次、之后只计数（`D3D9Lock.h` 的 `RejectSlot`）。`DecidePath` 的四种原因：

| reason | 条件 | 说明 |
|---|---|---|
| `no-pfnPresentCb` | 回调表里没有 `pfnPresentCb` | 防御路径；建设备已拒过低版本运行时（[设备与状态](../../device/create/README.md)的回调门槛） |
| `no-source-allocation` | 源子资源没有 KMT 分配句柄 | 屏建资源与纯 CPU 资源没有分配句柄：渲染目标纹理、D3D9Ex flip 模型的后备缓冲都落在这一条 |
| `msaa-source-unresolved` | 源是多采样面 | 多采样面不采用自建分配；携带分配句柄的多采样面（打开的共享面）交出去的是未解析内容，宁拒不交 |
| `no-runtime-hcontext` | 无法获得运行时上下文 | 组丢失（reinit 后组句柄清零）或软件屏 |

登记判定的六种原因见上一节的"日志行"。

参考实现（`ref/virtio-win-mesa`）把交帧放在 winsys 的 `flush_frontbuffer` 里做；本项目没有那一层，按上面的路径处理，参考实现的 Present 信息结构已从 `D3D9Platform.h` 删除。

## 全屏与窗口化的分工

| 形态 | 源 | 目的 | 现状 |
|---|---|---|---|
| 窗口化 Present | 交换链后备缓冲（自建分配） | 0（内核定：类型 3 暂存表面） | 后备缓冲采用自建分配；交帧前在交帧用的上下文上登记 GPU 拷贝程序，像素由拷贝程序在应用自己的队列上拷到目的。登记与上屏、模板流以写回结尾后只交一帧的取点都已上板验证，见[d3d9probe](../../testing/d3d9probe/README.md)的验证记录 |
| D3D9Ex 翻页模型（`Present1`） | 源数组的第 0 个源（自建分配） | 0 | 第 0 个源与窗口化 Present 同一条路；第 1 个源起不交、只记日志，脏矩形不交出，翻页间隔不交给回调。开发板实测：TrackMania 从窗口 `Reset` 到全屏的那一帧经 `Present1` 交出（Blt 帧，一个源，`D3D9PresentCb` 返回 `hr=0`）；开发板上没有覆盖多源与脏矩形的用例 |
| 全屏翻页 | 主表面（自建分配，`Flags.Primary`） | 0 | 同一条路；只携带 Flip 位，不看登记 |
| `SetDisplayMode` | 主分配 | — | 建设备已接 `pfnSetDisplayModeCb`（`D3D9State.cpp` 的 `D3D9SetDisplayMode`），归[全屏独占与换模式](../fullscreen/README.md) |

设备函数表的呈现成员按编译档 WDDM1_3 布局是 `pfnPresent`、`pfnPresent1`、`pfnFlush`、`pfnFlush1` 与 `pfnSetDisplayMode`（全部有实现），`pfnFlipOverlay`（未实现桩）。`pfnPresent1` 与 `pfnFlush1` 在 WDDM1_3 块里，旧档（Win7）编译时该块不编。

全屏独占、换分辨率与设备丢失见[全屏独占与换模式](../fullscreen/README.md)（`D9-PRES-FULL`）与[设备丢失与移除](../device-lost/README.md)（`D9-PRES-LOST`）。

## 测试

出口判定与分配字段进 PC 单测 `D3D9Present_test.cpp`（注册在 mesa `src/panfrost/lib/kmod/meson.build`，x64 档运行）：

- `D3DDDI_PRESENTFLAGS` 5 个定义位全组合（32 组）：呈现模型不改变出口判定与分配字段；Reserved 区 27 位按未定取值原样输入（0xFFFFFFFF 等 3 组），结论不变。
- 判定优先级 16 组布尔组合对照（回调、源分配、MSAA、运行时上下文）。
- D3D9 运行时实际会发的呈现形态各输入一遍：窗口化 Present、全屏 Flip、携带目的分配的 Blt、屏建资源、打开的 MSAA 共享面、组丢失与无回调。
- 开发板实测的取值：`Flags` 原值 `0x00000001`、源采样数 1 的窗口化 Present，源分配句柄非零、交得出去；同一帧没有分配句柄时返回 `no-source-allocation`；渲染到纹理的纹理当源时同样返回 `no-source-allocation`。
- 登记判定 `DecideKitGate`，按开发板原文输入：格式 `0x16`、256×256（`-clear`）与 504×201（WPF）、标志 `0x00000001`、用户态日志里的两个 `hContext`。第一帧建并登记，之后直接交帧（开发板实测）。
- 定义位全组合与 Reserved 区未定取值：只携带 Flip 的帧不看登记，携带 ColorFill 的不交。`D3DDDIFORMAT` 0～130 逐个输入，只有 21、22、31 能用 GPU 拷贝。
- 一个进程三次打开适配器：开发板实测的情形（仅建一台设备）；三台设备各自登记，别的设备的登记对这台设备无效；一台失败只拦未建的设备；设备重建；组重建换上下文后再登记，再登记失败。
- skip 行的帧字段按板上取值写出的样子，例如 `reason=present-blt-register-failed kit_state=register-failed format=22 256x256 flags=0x00000001`。
- `Present1` 的入参核对（`UmdPolicy.h` 的 `CheckPresent1Args`，按 D3D9 的数组形状输入）：开发板实测的一帧（1 个源、没有脏矩形）与同形态的 2、3 个源核对通过；0 个源；数组为空时个数取 0、1、2、3、4、8、255 与全 1；源句柄为 0 的单源与多源里夹一个（不算无效）；脏矩形个数 1 与 4 带数组、个数 3 与 1 不带数组；核对次序与 `reason=` 的名字。每源日志的节奏（`Present1LogDue`）：每次 1 个源只写前 3 次，源数变成 2 的那一次写。翻页间隔 0～4 逐个、5、6、7 与全 1。只交第 0 个源的规则（`SubmitPresent1Surfaces`）由 D3D10/11 前端的单测 `d3d10umd_umd_policy` 第 46 节覆盖，见 [flip 与合成交换链的测试](../../../d3d-umd/present/flip-swapchain/testing.md)。
- `Flush1` 的标志：0、2、1、3、4、0x10、0x80000000、0xFFFFFFFD 与全 1。`TRIM_MEMORY` 位与未知位分别检出、拼回原值；0x3 同时报两个原因。
- 翻页间隔与 `Flush1` 的标志按 SDK 逐值输入。开发板实测：TrackMania 从窗口 `Reset` 到全屏的那一帧经 `Present1` 交出（`flags=0x00000001`，`D3D9PresentCb` 返回 `hr=0`）；Unigine 的逐调用跟踪里驱动收到了 `Flush1`。开发板上没有覆盖多源与脏矩形的用例。

开发板测试：`d3d9probe -clear`、`-tri` 与 WPF 程序交帧后，判 `RESULT pass=… fail=0`、`-tri` 的六项屏上取点、用户态日志有 `present kit: registered … owner=d3d9`、内核有 `escape PRESENT_BLT_REG: context … registered` 且 `0xc00000bb` 为 0 行；判据与实收值见[d3d9probe 的测试](../../testing/d3d9probe/testing.md)。

## 排障

| 现象 | 原因 | 处理 |
|---|---|---|
| 应用 `Present` 返回 `E_FAIL`，日志有 `present skipped … no-source-allocation` | 呈现的源不是自建分配的表面 | 看建资源的形态日志 `CreateResource shape` 的 `-> screen-allocation reason=…`；源是渲染目标纹理时属预期，源是窗口后备缓冲时看 `D3D9Alloc.h` 的 `own_path` |
| 三个架构的 `d3d9probe -clear` 只有 Present 返回 `0x80004005`，读回正确；日志有 `unsupported pipe resource has no D3DKMT allocation … format=282 bind=0x100082` | 窗口交换链的后备缓冲落在屏建时没有 KMT 分配句柄 | 后备缓冲采用自建分配；看形态日志里这一形态是不是 `-> own-allocation` |
| `D3D9PresentCb FAILED` 行的 `hr` 非 0 | 运行时拒了交帧 | 按 hr 查 dxgkrnl 侧；同设备随后多次失败看设备是否已移除 |
| `D3D9PresentCb ok … hr=0x00000000`，画面却不上屏；内核日志有 `-> 0xc00000bb (blt/fill on a non-null context without a present blt registration)` 或 `app-context blt #n/8 … -> 0xc00000bb`，没有 `escape PRESENT_BLT_REG: context … registered` | 交帧用的上下文没登记 GPU 拷贝程序。内核只在登记过的普通上下文上受理 Blt 呈现，拒收发生在运行时返回成功之后，因此 `Present` 照样返回成功。窗口里看到的只是窗口类的底色画刷 | 用做了登记的用户态驱动。看用户态日志有没有 `registered with context=… owner=d3d9`，再核它的 `context` 与 `D3D9PresentCb` 行的 `hContext` 相同。判上屏要看屏上像素（`d3d9probe -tri` 的 `tri_scr_in`），不能只看 `Present` 的返回码与读回（开发板实测） |
| 应用 `Present` 返回 `E_FAIL`，日志有 `present skipped owner=d3d9 reason=copy-program-build-failed` 或 `present-blt-register-failed` | 本设备建拷贝程序或登记失败 | 看它上面的 `present kit:` 原因行，按 [blit 交换链的排障](../../../d3d-umd/present/blt-swapchain/troubleshooting.md) 的"GPU 拷贝程序"一节查。登记被内核拒时，再看内核的 `escape PRESENT_BLT_REG refused` 行 |
| 应用 `Present` 返回 `E_FAIL`，日志有 `reason=copy-program-off-in-process` | 本进程别的 D3D9 设备建或登记失败过，这台设备没有再建 | 找本进程第一条 `present kit: owner=d3d9 … has no copy program` 或 `could not register` 行，按它的原因查 |
| 应用 `Present` 返回 `E_FAIL`，日志有 `reason=format-not-on-gpu-copy` | 后备缓冲是 16 位或 8 位格式，内核的 GPU 拷贝不接 | 应用改用 `X8R8G8B8`、`A8R8G8B8` 或 `A2B10G10R10` 的后备缓冲 |
| `Present1` 返回 `E_INVALIDARG`，日志有 `present1 rejected … reason=no-surface-array` 或 `reason=zero-surfaces` | 源数组为空或 `SrcResources` 为 0 | 看日志里的 `phSrcResources=` 与 `SrcResources=`；这是运行时的无效调用，驱动没有可交的源 |
| `Present1` 返回 `E_INVALIDARG`，日志有 `present1 rejected … reason=dirty-rects-without-array` | `DirtyRects` 非零而 `pDirtyRects` 为空 | 看日志里的两个取值；交给运行时侧查调用方 |
| `Present1` 返回失败，日志的 `D3D9Present1 #n:` 汇总行里 `presented` 为 0 | 第 0 个源没有交出去 | 看同一个 `#n` 的 `source 0/<源数> … hr=0x…` 行，按它的 `hr` 查本表的 `present skipped` 与 `D3D9PresentCb FAILED` 各行。`presented` 为 1 而小于 `SrcResources` 是正常情形：第 1 个源起本来就不交 |
| 日志有 `flush1 … reason=trim-memory-not-implemented` | 运行时在 `Flush1` 里要求裁内存，本驱动没有驻留管理 | 属预期，冲批仍然完成；需要裁内存时看资源级让出与收回的实现 |
| 只交一帧时屏上是上一帧（`d3d9probe -tri` 的 `tri_scr_in2`、`tri_scr_in3` 取到上一组颜色），只交一帧的 WPF 窗口一直黑，另开一个窗口它立刻显示正确；日志都正常：`D3D9PresentCb ok`、内核 `disp.pblt: copy #n ok`、`DMA_COMPLETED` | 拷贝程序的模板流执行完计算就回到内核，像素还在 GPU 的 L2 里；系统在提交完成后按 CPU 读暂存表面，读到的是上一帧（见"拷贝完成后帧怎么到屏上"一节）。模板流在结尾不写回时读出的是上一帧 | 看用户态日志 `present kit: ready` 行：`template=…+120` 是结尾不写回的模板流，`…+144` 是以写回结尾的模板流；用后者时每组 Present 后 300 ms 的屏上取点全对（开发板实测） |
| 画面不出但无失败日志 | 帧交了但 IDD / DWM 侧没收 | 配合 [D3D9 测试与验证](../../testing/README.md)的探针读回与 IDD 日志查 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Present.h` | 纯判定：`DecidePath`、`DecideKitGate`、`KitStateAfter`、`KitFailureStopsProcess`、`FormatKitSkipFields`、`FlipIntervalDefined`、`Flush1TrimRequested`、`Flush1UnknownBits` |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | 与 D3D10/11 前端共用的纯判定：`CheckPresent1Args`（`Present1` 的入参核对）、`Present1ArgVerdictName`、`SubmitPresent1Surfaces`（多源时只交第 0 个源）、`Present1LogDue` 与 `Present1LogFailureDue`（每源日志的节奏） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp` | `D3D9Present`、`D3D9Present1`、`D3D9Flush1`（DDI 入口）、`D3D9PresentFrame`（两入口共用的交帧主体，一次交一个源）、`D3D9PresentToRuntime`、`D3D9PresentKitPrepare`、`D3D9PresentKitRelease`、`D3D9FlushLabeled` |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9State.cpp` | 设备拆除时调 `D3D9PresentKitRelease` |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Private.h` | 设备里的登记状态（`present_kit*` 字段） |
| `src/gallium/frontends/d3d10umd/common/PresentKit.cpp` | 与 D3D10/11 前端共用的拷贝程序与登记本体，归[blit 交换链](../../../d3d-umd/present/blt-swapchain/README.md)（`D3D-PRES-BLT`） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Present_test.cpp` | PC 单测，注册在 `src/panfrost/lib/kmod/meson.build`（x64 档） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[资源与传输](../../resources/README.md)（`D9-RES`）、[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

只有本文件。

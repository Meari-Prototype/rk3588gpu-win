# flip 与合成交换链的设计

本文件写 Flip 帧与合成交换链的帧怎样判路线、怎样交给运行时，交换链缓冲的身份怎样轮换，以及有关的设计选择。

## 概述

两个微模块共用一份资源结构：`Resource` 上有 panfrost 的 `pipe_resource`、运行时的 `hRTResource` 与 KMT 分配句柄 `hAllocation`。交帧只把分配句柄与渲染上下文交给运行时，不改资源内容；轮换只在槽之间挪这份身份，不拷贝像素。路线判定是纯函数，放在 `UmdPolicy.h`，两个微模块与 [blit 交换链](../blt-swapchain/design.md)共用。

## D3D-PRES-FLIP-ROUTE 呈现路线与交帧

### 触发条件

每次应用调 `Present`，运行时调驱动的 `_Present`（`DxgiFns.cpp`）时进入。设备已判丢失时直接回 `D3DDDIERR_DEVICEREMOVED`，不判路线。

### 流程

1. 先冲一次批，把这一帧的渲染交出去。
2. 把一帧不用调系统就有的事实收进 `PresentRouteInputs`，调纯函数 `DecidePresentRoute` 取路线与"没选 GPU 交帧时的第一个原因"。全部选路条件只在这个函数里判；要调系统的输入（窗口、客户区、修饰符、两个开关、拷贝程序）经 `PresentRouteProbe` 按判定次序查询，前面的条件已定出路线时不再查询后面的。
3. 按路线分支。`PresentRouteName` 给出日志里的 `path=` 串。

| 路线（`path=` 串） | 条件 | 做什么 |
|---|---|---|
| `sw_flush_frontbuffer` | 软件档（`screen_cookie` 为空） | `flush_frontbuffer`，与上游相同 |
| `gpu_blt` | 硬件档、`hDst` 非零 | GPU 拷到目的，不交帧 |
| `flip_present_cb` | 硬件档、`hDst=0`、`Flags.Flip` | 交 `pfnPresentCb`，回调的结果原样作为返回值；条件不具备退 GDI 读回 |
| `compose_present_cb` | 硬件档、`hDst=0`、非 Flip、源是 flip 模型缓冲、回退开关关 | 交 `pfnPresentCb`；交不出去按窗口与共享面处理 |
| `shared_present_cb` | 硬件档、`hDst=0`、非 Flip、源带 `MISC_SHARED` 且不是 flip 模型缓冲、`pDXGIContext` 不透明（1.4 起的表，或小于 `0x10000`） | 交 `pfnPresentCb`，窗口与合成由运行时与 dwm 负责；交不出去见下文"交不出去时" |
| `gpu_copy_present_cb` | 硬件档、`hDst=0`、源是 BitBlt 模型缓冲、七项条件全满足 | 交 `pfnPresentCb`，内核按上下文里的登记在应用队列上执行拷贝流 |
| `gdi_readback` | 其余 | GDI 读回，用 GDI 画到窗口 |

- 判定次序：软件档 → 有目的 → Flip → 合成交换链 → 不透明上下文的共享面 → 其余（Blt）。
- 后两条路线的机制归 [blit 交换链](../blt-swapchain/design.md)。本模块只写 Flip 与合成两条。
- 三条交 `pfnPresentCb` 的路线共用 `DxgiFns.cpp` 的 `PresentCbSubmit`，差别只在日志前缀（`PresentCb`、`PresentCb(blt)`、`PresentCb(comp)`）。回调回 `D3DDDIERR_DEVICEREMOVED` 时不退 GDI 读回，`_Present` 原样返回。
- 合成路线的回退开关只在源是 flip 模型缓冲的帧上读，每进程读一次（`DxgiFns.cpp` 的 `ReadProcessSwitch`，判定是 `UmdPolicy.h` 的 `NOCOMP_SWITCH`）。
- 软件档由 `screen_cookie` 是否为空区分，取值来自建设备时的 panfrost 屏。
- `pDXGIContext` 的形态由 `UmdPolicy.h` 的 `ClassifyPresentContext` 只按建设备时记下的 DXGI 表版本与取值判，不解引用。形态与各表下的取值见 [blit 交换链的设计](../blt-swapchain/design.md)的"窗口从哪里取"。

### 共享面的帧交给运行时

`pDXGIContext` 不透明时，共享面的 Blt 帧（dwm、开始菜单、LogonUI 与 DComp 表面，源 `0x2 / 0xa8`）走 `shared_present_cb`。

- 驱动无法获得窗口，GDI 读回没有落点，这一帧只能交给运行时。DDI 的约定是把 `pDXGIContext` 原样交给交帧回调 `[SDK: um/dxgiddi.h:91、:514、:838]`；目的分配为 0 时，目的由运行时与内核定 `[SDK: um/dxgiddi.h:837]`。
- 交帧字段与合成帧相同，共用 `PresentCbSubmit`：源分配句柄、目的分配 0、`pDXGIContext` 原样、渲染用的运行时上下文。
- 共享面不看 `BIND_PRESENT`：带 `MISC_SHARED` 就算。
- `pDXGIContext` 是内核呈现结构的地址（1.0～1.3 表）或为空时不采用这条路线，共享面照旧落 `gdi_readback`，没窗口回 `S_OK`。
- 合成路线的回退开关开着时，flip 模型缓冲（`0x20002 / 0xa8`）也不采用这条路线，照旧落 `gdi_readback`。

为什么两档不同：

| 档 | 共享面的帧不交回调时 | 依据 |
|---|---|---|
| 11.1 接口（1.2 表，`pDXGIContext` 是地址） | 屏幕正常：任务栏在，窗口程序上屏 | 开发板实测 |
| 2.6 接口（1.6.1 表，`pDXGIContext` 是序号 1、2、3） | 任务栏不出；`d3d9probe` 的窗口不上屏，相隔 8 秒的两张截图相同；读屏一步一直等待到超时 | 开发板实测 |

- 2.6 档下 dwm 的叠加呈现仍经过本驱动并交给运行时（`PresentMultiplaneOverlayCb ok`），内核的翻转序号仍在增长（探针运行的 30 秒内从 46 到 47），dwm 进程仍在响应（开发板实测）。屏幕不更新的原因是 dwm 收不到这些共享面的新内容，而不是翻转路断了 [推断]。
- 1.3 表起运行时多了 `pfnPresent1`，内核呈现结构多了合成模型 `D3DKMT_PM_REDIRECTED_COMPOSITION` 与合成令牌 `D3DKMT_COMPOSITION_PRESENTHISTORYTOKEN` `[SDK: um/dxgiddi.h:728；shared/d3dkmthk.h:443-457、:519-522、:731]`。微软文档把这三项列为 WDDM 1.3 的新呈现 DDI，用途是运行时更高效地处理内部交换缓冲 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/present-overhead-improvements]。合成令牌随交帧回调交给内核，驱动不交回调，dwm 就收不到这一帧 [推断]。

交帧的字段填法，三条路线相同（`PresentCbSubmit`，参考 [参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdDevice.cpp:690-744]）：

| 字段 | Flip 帧 | 合成帧 | GPU 拷贝帧 |
|---|---|---|---|
| `hSrcAllocation` | 源资源的 KMT 分配句柄 | 同左 | 同左 |
| `hDstAllocation` | 0 | 0 | 0，目的由内核定 |
| `pDXGIContext` | `_Present` 收到的值原样 | 同左 | 同左 |
| `hContext` | 渲染用的运行时上下文 | 同左 | 同左 |
| `BroadcastContextCount` | 0 | 0 | 0 |

- 条件不具备就不交：没有回调、源没有 KMT 分配句柄、子资源序号不是 0、取不到运行时上下文；原因写一行 `PresentCb… skipped #n:`。
- 系统打开硬件调度时先交 DXGI 回调表的硬件队列回调，失败或不可用时交 `pfnPresentCb`，见[硬件队列的设计](../../../umd-common/kmod-win/hwq-native/design.md#UMC-KMOD-HWQ-PRESENT%20呈现)。
- 交帧前的同步诊断行归 [跨进程共享资源](../../resources/shared-resources/README.md)。
- 运行时上下文只在 panfrost 构建里有；纯软件构建由 meson 编入前端的 `PanfrostStubs.c`，空实现回 NULL，软件档走不到这里。

#### 交不出去时

| 帧 | 结果 |
|---|---|
| Flip 帧，交帧回了错 | 回那个错，不退 GDI 读回 |
| Flip 帧，条件不具备 | 退 GDI 读回；回 `S_OK` |
| 合成帧，有窗口 | 退 GDI 读回 |
| 合成帧，没窗口 | 交帧回了错就回那个错，否则回 `DXGI_DDI_ERR_UNSUPPORTED` |
| 不透明上下文的共享面帧（`shared_present_cb`） | 交帧回了错就回那个错；条件不具备、没调到回调时回 `S_OK`，与不交回调时的结果相同；两种都写一行 `PresentMiss(shared) #n:` |
| Blt 帧，没窗口且是共享面（`pDXGIContext` 是地址或为空） | `S_OK`，内容由 dwm 经共享句柄读 |
| Blt 帧，没窗口且不是共享面 | `DXGI_DDI_ERR_UNSUPPORTED` |

### `pfnPresent1` 交多个面

- 1.3 表起运行时调 `pfnPresent1`。入参是面数组与个数、脏矩形数组与个数；目的、`pDXGIContext`、标志与翻页间隔整个调用只有一份 `[SDK: um/dxgiddi.h:507-528]`。开发板实测（2.6 接口）：dwm 每次带 1 个面，LogonUI 一次带 2 个或 3 个面。
- `_Present1` 只交第 0 个面：把它转成 `DXGI_DDI_ARG_PRESENT`，经 `PresentSurface`（与 `_Present` 共用的交面实现）交出，并返回它的结果，失败码原样返回。第 1 个面起不交给交帧回调，每面写一行 `Present1 #n: surface i/N not presented`。交哪个面由 `UmdPolicy.h` 的纯函数 `SubmitPresent1Surfaces` 决定，D3D9 前端的 `pfnPresent1` 共用。面数为 1 时，交这个面的过程与 `_Present` 相同。
- 开发板实测（2.6 接口）：每面调一次 `pfnPresentCb` 时，同一次 `pfnPresent1` 里第 0 个面的回调成功，第 1 个面的回调每次返回 `E_INVALIDARG`（`0x80070057`）；两次回调的字段只有 `hSrcAllocation` 不同。LogonUI 收到这个码后销毁设备并重建，开机停在登录界面，关机挂住。只交第 0 个面时自动登录进入桌面，重启能完成。
- 一次调用只有一份 `pDXGIContext`，交帧回调 `DXGIDDICB_PRESENT` 一次只带一个 `hSrcAllocation` `[SDK: um/dxgiddi.h:507-528、:834-860]`；内核的一次呈现只带一个源与一个呈现令牌 `[SDK: shared/d3dkmthk.h:703-735、:751-798]`。运行时把一次 `pfnPresent1` 当作一次呈现，第一次交帧回调就用掉了它；其余的面是这次呈现里一并更新的共享面，DWM 经共享句柄读取 [推断]。
- 微软的 render-only 样例驱动每面调一次 `pfnPresentCb` `[参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdDevice.cpp:819-882]`，但它只报 WDDM 1.3 接口 `[参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdDevice.cpp:88]`。那一档的 `pDXGIContext` 是运行时填好的 `D3DKMT_PRESENT` 的地址，与本驱动 2.6 接口下的序号不是同一种形态，它的做法不能用于 2.6 接口。

入参核对在交第 0 个面之前做完，每个面都核对，包括不交的面（`UmdPolicy.h` 的 `CheckPresent1Args`，D3D9 前端的 `pfnPresent1` 共用）。有一项无效时一个面都不交，返回 `E_INVALIDARG`，写一行 `Present1 rejected: reason=…`；同一原因只写第一次，之后只计数。核对次序如下：

| 次序 | 情形 | `reason=` |
|---|---|---|
| 1 | `phSurfacesToPresent` 为空 | `no-surface-array` |
| 2 | `SurfacesToPresent` 为 0 | `zero-surfaces` |
| 3 | 某个面的 `hSurface` 为空；行里的 `surface=` 是第一个空句柄的下标 | `null-surface` |
| 4 | `DirtyRects` 非零而 `pDirtyRects` 为空 | `dirty-rects-without-array` |

面数大于 1 时：

- 只有第 0 个面经过 `PresentSurface`。选路（`DecidePresentRoute`）按第 0 个面的源资源做；`PresentSurface` 里的动作在一次 `pfnPresent1` 里只做一次，`Present #n` 与 `PresentCb… #n` 行的序号每次调用最多加一。
- 第 1 个面起不选路、不交回调，也不进入上述序号；它们只出现在 `not presented` 行与汇总行的 `SurfacesToPresent` 里。
- 缓冲身份轮换不在 `_Present1` 里做，由运行时另调 `pfnRotateResourceIdentities`。

脏矩形只核对、不交给内核：

- `DXGIDDICB_PRESENT` 没有脏矩形字段 `[SDK: um/dxgiddi.h:834-860]`。
- 交帧回调带的私有数据到不了内核（开发板实测：内核收到的私有数据长度为 0）。
- 内核的两条 Blt 路线已按 dxgkrnl 给的子矩形拷贝（`driver/dispout_blt.c`、`driver/dispout_pblt.c`），不需要用户态驱动再传一份。

日志行见 [D3D11.1 接口的参考](../../loading/d3d11-1/reference.md)的 `Present1` 四行。

### 并发与加锁

- 驱动不持锁：路线判定、填交帧结构与调回调都在调用线程上依次完成。
- 交帧排在应用已提交的渲染之后：`hContext` 是 panfrost 渲染用的那个运行时上下文，`_Present` 顶部的 flush 已经把这一帧的批交出去。

## D3D-PRES-FLIP-ROT 缓冲身份轮换

### 触发条件

运行时在 `_Present` 之后调 `pfnRotateResourceIdentities`，要求每个槽拿走下一个槽的 kernel 句柄 [SDK: um/dxgiddi.h:97-102]。槽数小于 2 时直接返回成功。

### 流程

1. `RotateCheckSlots` 核对前提，任一条不满足就退回拷贝式（`RotateByCopy`，双平面视频资源同步拷贝亮度与色度两个平面），原因写进日志。
2. 先在新身份上建好所有 SRV（视频格式资源上的平面 SRV 按对应平面别名重建）。这是唯一可能失败的一步，失败时什么都没改。
3. 换身份：`resource`、`hAllocation`、`video`（视频格式资源的私有区指针，含亮度别名、色度别名与 YUY2 全宽取样别名；非视频资源为空）与 `vp_hw`（普通纹理为 RGA3 建的 32 位映射与作业跟踪，映射的是这块分配；没用过 RGA3 时为空）按方向一起前移（`RotateIdentity.h` 的 `ShiftIdentities`）。当 `video` 未随槽前移时，挂在槽 0 上的持久视频处理器输出视图与逐平面拷贝会始终写入出生时的首块缓冲，其余后备缓冲保持未写入的全零内容。
4. 按新槽重设分配日志的属主（含视频格式资源的附属平面别名），引用计数不变。共享槽另把每块分配的销毁句柄随运行时的前移改写（`Rotate.cpp` 的 `RotateFollowRuntime`，理由见下文"销毁句柄跟着运行时的轮换走"）。RGA3 的映射随身份前移，轮换时不等作业、不重新映射；拷贝式轮换不动身份，映射也不动。
5. RTV / DSV 的 `pipe_surface.texture` 重指到新身份（视频格式平面 RTV 重指到对应的平面别名）。
6. 设备上绑定的 SRV 指针换成新视图，受影响阶段重绑，之后才释放旧视图。
7. UAV 的图像模板（`pipe_image_view.resource`）重指到新身份（视频格式平面 UAV 同样按对应平面重指）；设备上绑着这些 UAV 的图像槽（`uav_views`）逐槽重新 `set_shader_images`。UAV 建成时登记到资源的视图链（`VIEW_UAV`），销毁时摘下。
8. 已绑定的帧缓冲跟着换，换过就重设一次帧缓冲状态。
9. 视频处理器输入、输出视图不在轮换时逐个重建。它们以 `VIEW_VIDEO` 登记稳定的资源槽，每次 `VideoProcessorBlt` 取当前平面身份；身份变化时先在新身份上建完采样视图或渲染目标面，再放掉旧对象。解码输出视图同样在 `DecoderBeginFrame` 取当前资源，不另存派生的 pipe 对象。资源已摘空或当前身份为空时写原因并拒绝本次使用，不能退回旧缓存绘制。

每次成功轮换在详细日志写一行 `Rotate identities slots=<n> rtv=<n> dsv=<n> srv=<n> uav=<n>`。视频派生对象因身份变化而重建的次数在第 1 次与每 1000 次写一行 `VideoProcessorViewRefresh rebuilt=<n>`。轮换前的失败原子性只涉及第 2 步的 SRV；视频视图是后续使用时懒刷新，刷新失败拒绝本次 Blt。

前提与日志里的原因（`RotateIdentity.h` 的 `RotateRefusal`）。不满足时退回拷贝式轮换，日志写 `Rotate #n: path=copy-fallback … reason="…"`；空句柄或 pipe 资源为空的槽例外：拷贝式同样拷不了，写一行 `Rotate FAILED #n:`（下标与句柄），回 `E_INVALIDARG`（`RotateRefusalAllowsCopy`）：

| 条件 | 日志里的原因 |
|---|---|
| 软件档 | `software screen` |
| 槽数超过 16 | `too many resources` |
| 空句柄或 pipe 资源为空（回错，不退回拷贝式）、重复句柄 | `null resource`、`duplicate resource handle` |
| 缓冲资源、流输出目标、有未解除的映射 | `buffer resource`、`stream-output target`、`subresource still mapped` |
| 各槽描述不一致 | `resource descriptions differ` |
| 借来的共享资源、共享记账不一致、共享与非共享混用 | `borrowed (opened) shared resource`、`inconsistent shared bookkeeping`、`mixed shared / non-shared resources` |

- 槽数上限 16，与 DXGI 的交换链缓冲上限一致（`Rotate.h`）。
- 描述比较包括 target、格式、尺寸、层数、级数、采样数、usage、bind 与 flags（`SameResourceDesc`）。
- 每个 `pipe_resource` 恒被一个槽持有一份引用，换身份不增减引用。
- 拷贝式回退（`RotateByCopy`）每一步经 `CopySubresourceForPresent` 整个子资源原样拷贝，与 DXGI `_Blt` 共用一份；AFBC 与 CPU 映射不了的分配由驱动的 `resource_copy_region` 处理。任一槽没有资源时一步也不拷，写一行 `RotateByCopy FAILED #n:`（下标与句柄），回 `E_INVALIDARG`。

### 销毁句柄跟着运行时的轮换走

- 共享 BO 最后一次放时按 BO 里记的运行时资源句柄发 `Deallocate2`，`hResource` 非空，运行时释放"该资源关联的分配" `[参考: ext-src/ms-ddi-deallocate/ns-d3dumddi-_d3dddicb_deallocate2.md:57]`。分配销毁时，它的全部 GPU 虚拟地址随之释放 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/per-process-gpu-virtual-address-spaces.md:16]`。
- 运行时每次调 `pfnRotateResourceIdentities` 都把每个运行时资源句柄关联的分配按同一方向前移（句柄 i 改关联原来句柄 i+1 关联的那块）。身份轮换路径是开发板实测；拷贝式路径是推断：运行时只见到这次 DDI 调用，不知道驱动换没换身份。开发板实测（D3D11 应用的 `FLIP_DISCARD` 交换链离开独占全屏）：运行时为每块全屏缓冲建一块线性临时缓冲、拷贝、与应用缓冲互换身份、再销毁临时缓冲；内核随临时缓冲的销毁关掉的是原来的全屏缓冲 `0x40000ec0`，新建的线性缓冲 `0x40001200` 一直活到应用缓冲在 `ResizeBuffers` 里销毁。
- 每次轮换之后，原来按句柄 i+1 销毁的 BO 改按句柄 i 销毁（`RotateIdentity.h` 的 `FollowRuntimeRotation`；读写经 `panfrost_resource_get_rt_resource` / `panfrost_resource_set_rt_resource` → kmod 的 `pan_wddm_kmod_bo_rt_resource` / `pan_wddm_kmod_bo_set_rt_resource`）。身份轮换（`RotateIdentitiesTry`）与拷贝式轮换（`RotateByCopy` 成功之后）共用这一处，改写只取决于运行时的前移。视频格式资源的各平面别名与 `resource` 是同一分配，kmod 按句柄去重为同一个 BO，改一次即可。
- 身份轮换时 BO 正好到了槽 i，销毁句柄就是所在槽的句柄。拷贝式轮换时驱动不换身份，BO 留在原槽，销毁句柄是前一个槽的句柄；那个槽先销毁时，见下一条。销毁句柄属于本组之外的槽时（拷贝式之后又在另一组槽之间轮换）不改，写 `RotateDestroyHandle FAILED`；销毁句柄已被忘掉（为空）的 BO 不改、不算失败。拷贝式只在形态不一致、有映射、SRV 重建失败等情形出现，交换链缓冲一般走身份轮换。超过 16 个槽的拷贝式轮换不改句柄，写一行 `RotateDestroyHandle FAILED #n: copy rotation of <n> slots (more than 16 …)`。
- 槽销毁时忘掉句柄：运行时在槽的 `DestroyResource` 返回后回收它的 `hRTResource`。句柄是运行时对象的指针，回收后可能交给新资源；拿回收后的句柄发 `Deallocate2`，轻则失败、分配泄漏，重则运行时解引用已释放的对象，或销毁新资源的分配。拷贝式轮换之后，或槽持有的 BO 还有别处引用、最后一次放晚于槽的销毁时，都会有 BO 在槽销毁之后仍以它的句柄为销毁句柄。为此，自有共享槽的 `DestroyResource` 在放掉本槽的身份之后、返回之前调 `panfrost_wddm_forget_rt_resource`（kmod 的 `pan_wddm_kmod_dev_forget_rt_resource`）：在设备的自有 BO 链表里找出仍以本槽句柄为销毁句柄的 BO，把句柄置空，每块写一行 `pan_wddm_kmod: runtime resource handle … is released while allocation handle=… still names it as its destroy handle`；这些 BO 最后一次放时按分配句柄表 `Deallocate2`（`hResource` 为空，`HandleList` 一项）。
- 按分配句柄表销毁一块随运行时资源建出的分配：DDI 写明 `hResource` 为空时运行时按 `HandleList` 释放分配 `[参考: ext-src/ms-ddi-deallocate/ns-d3dumddi-_d3dddicb_deallocate2.md:57、:61-67]`，内核接口"释放一个资源、一组分配或两者" `[参考: ext-src/ms-ddi-deallocate/nf-d3dkmthk-d3dkmtdestroyallocation2.md:49]`；微软的计算样例驱动随运行时堆对象建分配（`hResource = m_hRTHeap`），销毁时只按句柄表 `[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Heap.cpp:45、:113-117、:137-143]`。D3D11 运行时对按句柄表销毁一块已被别的运行时资源句柄关联的分配有没有额外要求，文档没有写，是推断；按句柄表销毁之后，这块分配原先随建的那个内核资源对象可能不随之释放，留到设备关闭（推断，没有参考）。上板核对见 `testing.md`。
- 设备拆除时链表上还有自有 BO（从没放掉）时写一行 `pan_wddm_kmod: device destroyed with <n> owned allocation(s) still named by a runtime resource handle (first allocation handle=0x…)`。
- 忘掉句柄与 BO 的最后一次放、轮换时的读写句柄可能在不同线程：BO 的销毁句柄与链表都由设备的 `rt_lock` 保护，最后一次放在同一把锁里读句柄、摘链并按句柄发 `Deallocate2`（忘掉句柄的线程要等这次调用发完，运行时不会在读句柄与发调用之间回收句柄；锁里只调传输层的销毁回调，不回到本驱动的入口），锁次序在 kmod 的 `handle_to_bo.lock` 之后。
- `DestroyResource` 放掉槽当前持有的身份，不换回轮换前的身份。换回会让存活的槽留下一块运行时已经销毁、GPU 地址已经解映射的分配：开发板实测的页错误就是这样产生的——应用离开全屏后对后备缓冲录 `ClearRenderTargetView`，作业写到旧全屏缓冲已解映射的地址 `0x10200f00`。
- 再进独占全屏时运行时用同样的做法（临时缓冲、拷贝、互换身份、销毁临时缓冲），换回同样让应用缓冲持有已销毁的分配。开发板实测（同一应用再进全屏、失去前台、离开全屏）：应用缓冲原来的 AFBC 分配在 `0x12260000`，销毁后地址解映射；之后的全屏帧只录清除、驱动没有收到呈现，3 秒内没有提交；离开全屏时运行时新建的线性临时缓冲映射到 `[0x12202000, +0x7e9000)`，盖住旧地址的前段；从应用缓冲拷贝之前驱动提交录下的清除，清除按旧 AFBC 布局写，第一个落在新映射之外的超级块起点就是出错地址 `0x129eb200`（访问类型为写）。内核日志里紧挨着出错的那条 21 页无效记录是这次映射把页表剩余的项置为无效，不是一块分配。销毁句柄跟着运行时的轮换走之后，应用缓冲持有的是运行时仍认为属于它的那块线性缓冲，这一序列不再引用已销毁的分配。
- 线性渲染目标不需要按瓦片对齐的行数分配：线性布局的行数就是图像高度，帧缓冲描述符的宽、高取渲染目标尺寸，硬件写回不超出这个范围 `[参考: mesa src/panfrost/lib/pan_mod.c 的 pan_mod_linear_init_slice_layout；src/panfrost/lib/pan_desc.c 帧缓冲描述符的 width、height]`。
- 放之前共享资源先 `flush`：引用这块分配的作业排在 `Deallocate2` 之前，按 `Flags` 0 由显存管理器推迟到这些作业执行完毕再销毁 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/allocation-usage-tracking.md:12]`。不使用 `AssumeNotInUse`。
- 改销毁句柄没改成（BO 不是带运行时资源句柄的自有导入，或句柄不属于本组）时只为没改成的槽写 `RotateDestroyHandle FAILED`，该 BO 仍按原句柄销毁。第一次走拷贝式时另写一行 `RotateDestroyHandle: copy rotation …`。
- 共享资源 `flush` 之后本槽仍不是 `pipe_resource` 的最后一个持有者（设备上还绑着的帧缓冲等）时写 `DestroyResource #n: shared resource … still has <n> reference(s) after the flush`：这块分配的最后一次放晚于本入口返回，随后的"忘掉句柄"把它改为按句柄表销毁。
- 资源先于视图销毁时把还挂着的图形与视频视图摘空，并记一行 `ResourceDetachViews`；视频视图之后使用时按空资源原因拒绝。

### 并发与加锁

- 轮换在 `_Present` 返回之后、调用线程上做，驱动不持锁。
- 有子资源还在映射中就不换身份，退回拷贝式；映射状态由 `Resource` 的子资源映射槽记录。

## 旋转

- `_Present` 的入参没有旋转字段 [SDK: um/dxgiddi.h:84-94]。交换链的旋转到不了本模块。
- 带旋转的 Blt 在 `_Blt` 里回 `DXGI_DDI_ERR_UNSUPPORTED`，见 [blit 交换链](../blt-swapchain/design.md)。
- 屏幕方向的旋转由系统合成完成，驱动不逐帧旋转、不改为扫描地址（`driver/ddi_disp.c` 的 `RkgDxgkPresentStub` 对 `Flags.Rotate` 回 `STATUS_NOT_SUPPORTED`）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 按后备缓冲的标志认 flip 模型与合成交换链 | 三类交换链在 `Flags` 与 `hDst` 上分不开，标志能分开（开发板实测三种缓冲的标志互不相同） | 按窗口句柄有无区分 | `UmdPolicy.h` 的 `IsFlipModelBuffer` |
| 不透明上下文的共享面帧交 `pfnPresentCb`，复用合成帧的交帧函数 | DDI 要求原样交回 `pDXGIContext`；不透明时驱动没有窗口可画，2.6 档下不交时任务栏不出、新窗口不上屏（开发板实测）。字段与合成帧完全相同 | 照旧回 `S_OK` 不交；把序号当地址读窗口（访问冲突） | `UmdPolicy.h` 的 `DecidePresentRoute`、`DxgiFns.cpp` 的 `_Present` |
| 地址形态与空值下的共享面不改 | 旧档在板上正常，改动只落在不透明上下文 | 一律改交回调 | `UmdPolicy.h` 的 `ClassifyPresentContext` |
| Flip、Blt、合成三条路线共用一个交帧函数，回调的结果原样返回 | 参考只有一种填法并原样返回回调结果；三份副本改一处时其余不跟着改（硬件队列在三处各写一遍）；日志计数按路线分开 | 三个函数分开写；回调回错时仍回 `S_OK` | `DxgiFns.cpp` 的 `PresentCbSubmit`；[参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdDevice.cpp:737-744] |
| 轮换换身份、不拷内容 | 拷内容每帧要整屏拷贝加一块临时资源 | 保持拷贝式 | `DxgiFns.cpp` 的 `RotateByCopy` |
| 先建 SRV 再提交 | 建视图是唯一会失败的一步，放在提交之前可以整体放弃 | 边换边建 | `Rotate.cpp` 的 `RotateIdentitiesTry` |
| 销毁句柄跟着运行时的前移改写（身份轮换与拷贝式共用），销毁时不换回 | 运行时按句柄销毁的是该句柄当前关联的分配，这份关联随轮换前移（身份轮换为开发板实测，拷贝式为推断）；换回会让存活的槽持有已销毁、已解映射的分配 | 销毁前与持有本槽出生身份的槽互换，按出生槽的句柄销毁 | `RotateIdentity.h` 的 `FollowRuntimeRotation`、`Rotate.cpp` 的 `RotateFollowRuntime` |
| 槽销毁返回前忘掉本槽句柄，余下的 BO 按分配句柄表销毁 | 句柄回收后可能被新资源复用，拿它发 `Deallocate2` 会销毁无关的分配或让运行时解引用已释放的对象；按句柄表销毁只动这块分配 | 拷贝式之后让 `Deallocate2` 打在已回收的句柄上、失败写原因 | kmod 的 `pan_wddm_kmod_dev_forget_rt_resource`、`Resource.cpp` 的 `DestroyResource` |
| RGA3 的映射随身份前移 | 映射属于分配；挂在槽上时轮换后要等作业、解映射再重新映射，每帧一次 | 轮换时丢弃映射 | `RotateIdentity.h` 的 `ShiftIdentities` |
| 条件不满足退回拷贝式 | 交换链缓冲的形态超出预期时，拷内容总是对的 | 报告或断言 | `Rotate.cpp` 的 `RotateCheckSlots` |
| `pfnPresent1` 只交第 0 个面、其余的面只记日志，与 `pfnPresent` 共用交面实现 | 每面交一次时，运行时对同一次调用里的第二次 `pfnPresentCb` 返回 `0x80070057`，LogonUI 停在登录界面（开发板实测）。共用一份实现，两个入口的选路与交帧不会各改各的 | 按数组次序每面交一次；为 `pfnPresent1` 另写一份交帧 | `UmdPolicy.h` 的 `SubmitPresent1Surfaces`、`DxgiFns.cpp` 的 `_Present1`、`PresentSurface` |
| `pfnPresent1` 的脏矩形只核对、不交给内核 | 交帧回调没有脏矩形字段；回调带的私有数据到不了内核（开发板实测）；内核的 Blt 路线已按 dxgkrnl 给的子矩形拷贝 | 给交帧回调定义带脏矩形的私有数据并改内核的 Blt 路线 | `UmdPolicy.h` 的 `CheckPresent1Args`、`[SDK: um/dxgiddi.h:834-860]` |
| 拷贝式轮换与 DXGI `_Blt` 共用一份子资源拷贝 | 三份拷贝各缺一部分特例（AFBC、CPU 映射不了的分配、解析）；拷贝交给驱动的 `resource_copy_region`，AFBC 与 CPU 映射不了的分配由驱动处理 | AFBC 时强制 GPU blit | `DxgiFns.cpp` 的 `CopySubresourceForPresent` |

## 没实现

| 项 | 现状 | 依据 |
|---|---|---|
| 多平面叠加 | 已实现，见[用户态叠加呈现](../mpo-present/README.md) | `DxgiFns.cpp` 的 `_PresentMultiplaneOverlay` |
| 撕裂与同步间隔覆盖 | 只读 `Flags.Flip`，其余标志不看；交帧结构的同步间隔覆盖字段全 0 | `DxgiFns.cpp` 的 `PresentCbSubmit` |
| 同步间隔本身 | 只写日志，不传给内核；回调结构没有这个字段 | `DxgiFns.cpp` 的 `PresentCbSubmit`、`[SDK: um/dxgiddi.h:834-860]` |
| 多采样的交换链缓冲 | 采样数大于 1 时不走分配路径，没有 KMT 分配句柄，交不出去 | `Resource.cpp` 的 `CreateSharedResource` |
| 带旋转的交换链 | 屏幕旋转由系统合成完成；驱动对带旋转的呈现返回不支持 | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |

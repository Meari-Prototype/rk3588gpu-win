# blit 交换链的设计

本文件写窗口 BitBlt 交换链的帧落在哪条路线、GDI 读回与 `_Blt` 的步骤、GPU 拷贝程序怎么建与登记，以及有关的设计选择。

## 概述

一帧进 `_Present` 后由纯函数 `DecidePresentRoute` 定路线。BitBlt 交换链的帧落在五条路上：有目的资源时 `gpu_blt`；源是 BitBlt 模型后备缓冲且六项条件全满足时 `gpu_copy_present_cb`；源是多重采样（`src_samples` 大于 1）又没有 KMT 分配句柄时 `resolve_present_cb`，先把源解析进驱动自己的线性中转分配再交那份分配；Flip 帧走 `flip_present_cb`；其余走 `gdi_readback`。GPU 拷贝程序由用户态预先编好、上载到一段设备分配，再经 Escape 登记给交帧用的运行时上下文；内核在每帧的 DMA 缓冲里写参数块与三条指令，`CALL` 登记过的模板流。六个微模块分别管选路、读回、`_Blt`、NIR 构造、编译与上载、模板流的登记。

## D3D-PRES-BLT-SEL GPU 交帧的选路

### 触发条件

每个 `_Present` 都判一次。只有硬件档、没有目的资源、不是 Flip、源是 BitBlt 模型后备缓冲的帧才继续看其余条件；窗口、尺寸、格式任一不满足就不读关闭开关，也不建拷贝程序。

### 流程

1. 填入 `PresentRouteInputs` 的十二项事实：硬件档、有无目的、`Flags.Flip`、源是不是 flip 模型缓冲、合成路线的回退开关、源是不是 BitBlt 模型缓冲、有无窗口、窗口是否不明、客户区尺寸、格式、关闭开关、拷贝程序状态。
2. `DecidePresentRoute` 按次序返回路线与第一个原因：软件档 → 有目的 → Flip → 合成交换链 → 其余（Blt）。
3. 其余里的帧再按下面六项判。任一项不满足就落 `gdi_readback`，原因写第一项不满足的。

| 次序 | 条件 | 怎么取 | 不满足时的路线 |
|---|---|---|---|
| 1 | 源是 BitBlt 模型后备缓冲：不共享、带 `BIND_PRESENT` | 源资源的 `MiscFlags` / `BindFlags`；板上应用窗口是 `0x8 / 0xa0` | GDI 读回 |
| 2 | `pDXGIContext` 里有有效窗口；窗口不明时跳过这一项 | `PresentContextWindow`，形态的判法见下文"窗口从哪里取" | GDI 读回 |
| 3 | 后备缓冲尺寸等于窗口客户区；窗口不明时跳过这一项 | `GetClientRect` 的宽高与源的 `width0` / `height0` | GDI 读回 |
| 4 | 格式在接的族里：`B8G8R8A8` / `R8G8B8A8` 两族与 `R10G10B10A2_UNORM` | 纯函数 `PresentBltGpuFormatOk`，格式号写死并与 gallium 枚举对齐（`DxgiFns.cpp` 的 `static_assert`），含 SRGB 变体 | GDI 读回 |
| 5 | 源是线性：AFBC 源不直接交（拷贝程序按线性内存读写）。窗口 BitBlt 交换链的后备缓冲在 AFBC 打开时也按线性建，满足这一项 | 纯函数 `PresentBltGpuSourceOk`，修饰符取自 `resource_get_param` | 走中转 `resolve_present_cb`（见"D3D-PRES-BLT-MSAA"一节），开关与拷贝程序两项照判 |
| 6 | 关闭开关没关 | 环境变量 → 固定路径 → DLL 同目录，任一处关即关 | GDI 读回 |
| 7 | 拷贝程序已建好并登记 | `d3d10umd_present_kit` 回非空；开关关着时不建也不登记。三个变体中任一建不成或登记被拒时整套回空，10 位帧照旧 GDI 读回，原因写在这一项 | GDI 读回 |

关闭开关有三处：环境变量 `RK_UMD_BLTGPU` 恰好为 `"0"`、固定路径 `C:\rock5t\rk_umd_bltgpu_off.txt`、DLL 同目录的 `rk_umd_bltgpu_off.txt`。缺省开；每进程第一次遇到满足前五项的帧时读一次（`DxgiFns.cpp` 的 `ReadProcessSwitch`，判定是 `UmdPolicy.h` 的 `EvaluateProcessSwitch` 与 `BLTGPU_SWITCH`）。

多重采样的窗口后备缓冲没有分配句柄，六项条件里的第四项（源布局）也不适用，走第五条路线 `PRESENT_ROUTE_RESOLVE_CB`：先解析进驱动自己的线性中转分配再交帧，判定次序、建法与生命周期见"D3D-PRES-BLT-MSAA 多重采样的后备缓冲"一节。

七项都在 `UmdPolicy.h` 的 `DecidePresentRoute` 里按上表次序判，要调系统的项（窗口、客户区、修饰符、开关、拷贝程序）经 `PresentRouteProbe` 按需查询：前面一项不满足时不再查询后面的，开关关着时不建拷贝程序。

### 窗口从哪里取

`pDXGIContext` 的形态随 DXGI 表版本变化，`UmdPolicy.h` 的 `ClassifyPresentContext` 按建设备时记下的表版本与取值把它分成三种：

| 形态 | 条件 | 处理 |
|---|---|---|
| 没给 | 取值为 0 | 没有窗口 |
| 内核呈现结构的地址 | 1.0～1.3 表，且取值不小于用户态最低地址 `0x10000` | 读 `hWindow`，再用 `IsWindow` 校验；校验不过就当没有窗口 |
| 不透明值 | 1.4 起的表（WDDM 2.0 起的接口），或取值小于 `0x10000` | 不解引用，窗口记为不明；按采样写一行 `PresentContext #n:` |

窗口不明时第 2、3 项跳过，其余五项照判：满足时走 `gpu_copy_present_cb`，尺寸改由内核核对，源与目的大小不同（要拉伸）时内核回 `STATUS_NOT_SUPPORTED`（见 [platform.md](platform.md)）。不满足、或内核拒绝时落 `gdi_readback`；读回没有落点，按"一帧交不出去"处理（`DecideGdiMiss`），回 `DXGI_DDI_ERR_UNSUPPORTED`。

共享面帧（源 `0x2 / 0xa8`）不是 BitBlt 模型帧，不进本模块的七项判定：

- 窗口不明（上下文不透明）时，选路在本模块之前就把它交给 `pfnPresentCb`（`shared_present_cb`），见 [flip 与合成交换链 › 共享面的帧交给运行时](../flip-swapchain/design.md#共享面的帧交给运行时)。
- 上下文是内核呈现结构的地址或为空时，它落 `gdi_readback`，没窗口回 `S_OK`。

### 交帧回调

`gpu_copy_present_cb` 的帧由 `DxgiFns.cpp` 的 `PresentCbSubmit` 交出（与 Flip、合成帧共用），目的分配为 0（由内核定），`pDXGIContext` 原样传。交给哪个回调取决于系统有没有为适配器打开硬件调度：

| 硬件调度 | 回调的次序 | 说明 |
|---|---|---|
| 没有打开（渲染所用的组没有硬件队列） | `pDXGIBaseCallbacks->pfnPresentCb`，`hContext` = 渲染所用的运行时上下文 | 内核在这个上下文上按登记的拷贝程序写这一帧 |
| 打开 | DXGI 回调表的 `pfnSubmitPresentToHwQueueCb` → DXGI 回调表的 `pfnSubmitPresentBltToHwQueueCb` → `pfnPresentCb` | 用 DXGI 表的两项，不用设备回调表的同名两项：只有 DXGI 表的结构带 `pDXGIContext` [SDK: um/dxgiddi.h:912-955]；队列取渲染所用组的第 0 条硬件队列。选中的回调失败时本帧改用 `pfnPresentCb`。交之前先写呈现前的同步诊断 |

打开硬件调度时直接交 `pfnPresentCb`，帧不上屏：应用的每次 `Present` 都返回 `DXGI_STATUS_OCCLUDED`（`0x087A0001`），内核驱动收不到这一帧的 Blt 类 `Present`，窗口一直是初始底色（开发板实测）。运行时为什么丢弃这一帧未查到；改用 DXGI 表的硬件队列回调能否出画面未上板验证 [推断]。选择规则、门槛与日志见[硬件队列的设计](../../../umd-common/kmod-win/hwq-native/design.md#UMC-KMOD-HWQ-PRESENT%20呈现)；每台设备第一次交 Blt 帧时写一行 `Present path blt:`，写明选中的回调、上下文与队列。

### 日志

- `pfnPresentCb` 回错时 GPU 交帧退 GDI 读回；回调回 `D3DDDIERR_DEVICEREMOVED` 时不退，`_Present` 原样返回这个错。
- 没选中时每种原因第一次写一行 `PresentGpu #n: not selected:`，带窗口、客户区与后备缓冲尺寸、格式、修饰符、开关与拷贝程序状态；之后只计数，设备销毁时打 `PresentGpu totals`。
- 源是 AFBC 时不再落 GDI 读回，改走中转（`PresentStage #n: AFBC source decompressed to linear`），原因 `source is AFBC, the copy program reads linear memory` 不再由选路给出，只留在总数行的格子里。窗口 BitBlt 交换链的后备缓冲（不共享、带 `BIND_PRESENT`、没有主表面描述、没有被记成主表面）按线性建，不出现这一行；判定见 [AFBC 主表面 › 窗口 BitBlt 交换链的后备缓冲](../afbc-primary/README.md#窗口-bitblt-交换链的后备缓冲)。

## D3D-PRES-BLT-GDI GDI 读回

### 触发条件

路线落在 `gdi_readback` 时进入（`PresentGdiBlt`）。Flip 与合成帧交不出去时也进入这一步。

### 流程

1. 取窗口：只有 `pDXGIContext` 判为内核呈现结构的地址时才读 `hWindow`，再用 `IsWindow` 校验；没给、不透明或校验不过都当没有（见上文"窗口从哪里取"）。
2. 判格式：接 `B8G8R8A8`、`R8G8B8A8` 两族与 `R10G10B10A2`。R 族逐像素交换红蓝；`R10G10B10A2` 逐像素把 10 位通道缩到 8 位，再排成 GDI 的 B,G,R,A 字节序（`UmdPolicy.h` 的 `Rgb10A2ToBgrx`）。
3. 有界等待：`flush` 出栅栏后最多等 1000 ms；到点没画完先查设备丢失，没丢就照旧读回。
4. 映射并重打包：映射出来的行距是驱动的对齐行距，DIB 要紧凑行距，逐行重排。
5. 画到窗口：目的取窗口客户区，后备缓冲与客户区尺寸不同时拉伸（BitBlt 模型交换链的缺省缩放是拉伸，`DXGI_SCALING_STRETCH` [SDK: shared/dxgi1_2.h:1252-1257]），取不到客户区时按 1:1；位图高度取负值表示自上而下，`StretchDIBits` 返回非 0 才算成功。
6. 计时并解除映射。

- 读回与 GDI 的一次性失败只记日志，不影响这一帧的返回值。
- `R10G10B10A2` 的转换：DXGI 的 32 位字里 R 在低 10 位、G 在 10～19 位、B 在 20～29 位、A 在最高 2 位。10 位缩 8 位用 `round(v × 255 ÷ 1023)`，A2 乘 85 扩成 A8；结果的低字节是蓝，正好是 32bpp `BI_RGB` 的内存序（`Rgb10A2ChannelTo8`）。板上 ANGLE 建的窗口交换链就是这个格式（1152×648，开发板实测）。
- 一帧交不出去时仍回 `DXGI_DDI_ERR_UNSUPPORTED`。板上 ANGLE 应用遇到这个返回值之后，运行时把设备标成 `DRIVER_INTERNAL_ERROR`（`0x887a0020`），同一进程后续建对象一律失败（开发板实测）。因此"某一帧的格式不支持"不只影响这一帧。

## D3D-PRES-BLT-BLIT `_Blt`

| 规则 | 内容 |
|---|---|
| 拒绝的输入 | 非恒等旋转、缓冲资源、目的多采样而源的采样数不同、两边多采样又要转换或拉伸 |
| 矩形 | 目的矩形与 `_Blt1` 的源矩形：全零表示整个子资源，其余截到子资源范围；`_Blt` 的源恒为整个源子资源；任一边为空时直接返回成功 |
| 拷贝路线 | 同格式、同采样数、不拉伸用 `resource_copy_region`（CPU 映射不了的分配、AFBC 与平铺资源由驱动处理）；异格式或拉伸用 `pipe->blit`；源多采样、目的单采样用 `pipe->blit` 解析（`Flags.Resolve` 置不置都一样）。判定是 `UmdPolicy.h` 的 `SubresourceCopyRouteFor`，日志的路径写 `copy_region`、`blit` 或 `blit(resolve)` |
| 拉伸 | `Flags.Stretch` 且两边矩形尺寸不同：源矩形缩放到目的矩形，线性滤波 |
| 不拉伸 | 两边按交集等大，最近邻 |
| 不支持的格式对 | 深度模板、块压缩、不能作采样视图或渲染目标的，回 `DXGI_DDI_ERR_UNSUPPORTED` |
| 失败码 | 资源为空回 `E_INVALIDARG`，设备已丢失回 `D3DDDIERR_DEVICEREMOVED` |

- 11.1 表的 `pfnBlt1` 由 `_Blt1` 接，与 `_Blt` 同一套处理，另带源矩形 `[SDK: um/dxgiddi.h:262-279]`。
- `_Blt`、`_Blt1`、拷贝式轮换与 hDst 呈现共用 `CopySubresourceForPresent`。hDst 呈现不拉伸，拷两边的交集，源多采样时解析；拷不了时这一帧回该错并写一行 `PresentMiss(dst) #n:`。
- 每次调用写一行 `Blt #n:` 或 `Blt1 #n:`（按采样口径），带路径、两边的子资源、矩形、分配、尺寸、采样数与格式；失败写 `Blt FAILED #n:` / `Blt1 FAILED #n:` 与原因。

## D3D-PRES-BLT-MSAA 多重采样的后备缓冲

多重采样的源（`PresentRouteInputs` 的 `src_samples` 大于 1）没有 KMT 分配句柄，也不能让内核的拷贝程序直接按线性读，因此走第五条路线 `PRESENT_ROUTE_RESOLVE_CB`（`path=resolve_present_cb`）：

| 次序 | 条件 | 怎么取 | 不满足时 |
|---|---|---|---|
| 1 | 采样数大于 1、源没有分配句柄（`src_samples`、`src_has_allocation`） | 源 `pipe_resource` 的采样数与 `Resource::hAllocation` | 照常规七项判，走 `gpu_copy_present_cb` |
| 2 | 格式在接的族里 | 与常规路线同一项 `FormatOk` | GDI 读回，原因写格式 |
| 3 | 关闭开关没关 | `GpuSwitchOn` | GDI 读回，原因写开关 |
| 4 | 拷贝程序已建好并登记 | `KitReady` | GDI 读回，原因写拷贝程序 |

- 采样数这一条排在格式之后、AFBC 之前：源不交给内核直接读，源是不是 AFBC 不必判。交给内核的是下面那份中转分配。

同一条中转路线另收两种单采样的源（`UmdPolicy.h` 的 `PresentStageCause`，原因按判定次序记在 `PresentRouteDecision.stage`）：

| 原因 | 条件 | 落点格式 |
|---|---|---|
| `PRESENT_STAGE_FORMAT` | 格式不在三族、但 `PresentStageFormatFor` 能换算：`R16G16B16A16_FLOAT` | `R10G10B10A2_UNORM`（DXGI 24）。内核的 Blt 只收 32 位一像素；10 位落点配 10 位目的按原字搬、配 8 位目的由转换变体缩位，8 位落点配 10 位目的内核回 BAD。换算是 GPU blit 的数值换算（截到 0～1），不做色彩空间换算 [推断] |
| `PRESENT_STAGE_MULTISAMPLE` | 上表第 1 项 | 源格式 |
| `PRESENT_STAGE_AFBC` | 常规七项的第 5 项不满足 | 源格式（blit 采样 AFBC、写线性） |

- 前一种成立时不再问后面的：换算的 blit 一并解析、解压。格式既不在三族、又换算不了时照旧落 GDI 读回，原因写格式。
- 触发它的是 dwm 的桌面复制交换链：源 `MiscFlags 0x0`、`BindFlags 0xa8`，Blt 帧、没有目的，1.6.1 表的不透明上下文。内核报告每个口的第一层叠加窗口都是 Cluster 窗口（`AFBC_OVL_SCANOUT`）时它按 AFBC 建；系统开着 HDR 时它是 FP16。改前这两种帧落 GDI 读回、没有窗口、回 `DXGI_DDI_ERR_UNSUPPORTED`，dwm 拆掉并重建 D3D 设备，两个源各黑一轮，桌面复制 `ACCESS_LOST`（开发板实测）。
- 每种原因第一次写一行 `PresentStage #n: <原因> (… format=… samples=… src=0x…/0x… window=unknown …)`；中转分配建成时 `PresentResolve #n: staging allocation (<原因>): … source format=… -> staging format=… dxgi=…`。

流程：

1. `PresentResolve` 按落点格式（`PresentStageFormatFor`）与第 0 层的宽高取中转分配（每台设备一份，尺寸或落点格式变了先 flush 再换一份）。建法是 `Resource.cpp` 的 `ResourceCreatePresentResolve`：`panfrost_wddm_shared_linear_layout` 算行距（256 字节对齐）与总大小，填 `RKG_SURF_PRIV`（单级单层单采样、线性，`MiscFlags` 与 `BindFlags` 为 0）与 `RKG_ALLOC_PRIV2`（普通 UMD 分配），经 `pfnAllocateCb` 建一段设备分配（`hResource` 为空，不属于任何运行时资源），再经 `resource_from_handle` 按 `WINSYS_HANDLE_TYPE_WDDM_ALLOCATION` 自有导入成二维纹理。
2. `pipe->blit` 把源解析进中转分配：源多采样、目的单采样，`u_blitter` 取各采样平均（[多重采样与解析](../../pipeline/msaa/design.md)）。
3. flush 之后交帧：`PresentCbSubmit` 用中转分配的句柄当 `hSrcAllocation`（`src_allocation` 一项），`pDXGIContext` 与目的都照常规路线。

- 内核一侧按分配的表面记录（`RKG_SURF_PRIV`）取宽高、行距与格式，读的是线性内存，与单采样的窗口后备缓冲同一条路。设备分配的私有数据带 `RKG_SURF_PRIV` 魔数时才会被记成表面，这是与 D3D12 用户态驱动的 Blt 呈现中转资源同一条口子（`driver/alloc.c` 的 `RkgAllocNoteSurf`）。
- 次序：解析是应用上下文上的绘制，内核的拷贝流排在应用队列上，两者按序执行；换中转分配之前先 flush，旧的那份最后一次交出去的呈现不会读到新内容。
- 生命周期：中转分配随设备，`DestroyDevice` 里放掉这份纹理，分配随它的 BO 按句柄表销毁。
- 不做的事：源不是第 0 层、源不是纹理、行距算不出来、`pfnAllocateCb` 或 `resource_from_handle` 失败时这一帧落 GDI 读回，`PresentResolve #n: not staged (<原因>):` 写原因（字段见 [reference.md](reference.md)）。

## D3D-PRES-BLT-NIR NIR 构造

传统窗口程序的帧要由 GPU 拷到窗口的重定向表面。内核只在呈现的 DMA 缓冲里写 `MOV`、`CALL` 与一块参数块，因此着色器由用户态预先写成 NIR，再编译成机器码。本节写三个变体的 NIR 怎么构造、参数块怎么读、边界怎么裁；编译、核对、排布与上载见下一节。被内核 `CALL` 的三段模板流与登记见"D3D-PRES-BLT-TPL 模板流与登记"一节。

- 变体编号、参数块读取助手与 NIR 构造函数在 `src/panfrost/present_kit/pan_present_kit_nir.h`；两个前端共用的 `pan_present_kit.c` 的 `pan_present_kit_compile` 取计算阶段的 NIR 选项后逐个变体调用 `PresentKitBuildNir`。
- 三个变体：普通拷贝；逐像素交换红蓝字节的拷贝（给内存序为 RGBA 的源缓冲用）；10 位色深缩 8 位的转换拷贝（给 `R10G10B10A2_UNORM` 的源缓冲用，按参数块偏移 48 的目的字节序写 BGRA 或 RGBA）。变体编号 0、1、2 与 `pan_present_kit_nir.h` 的 `PRESENT_KIT_VARIANT_*` 一致。

### 着色器怎么建

1. 三个变体都用 NIR 手写：只有全局加载与全局存储，没有采样、没有共享内存、没有栈（`pan_present_kit_nir.h`）。
2. 每个调用拷 4 个像素，即 16 字节。列号 = (组号 X × 64 + 组内号) × 4，行号 = 组号 Y。工作组大小固定 64 × 1 × 1。
3. 参数块当 UBO 0 读，并置 `first_ubo_is_default_ubo`。panfrost 因此把它的读取降成 FAU 的推入常量，模板流只要把一个指针装进 FAU_0。
4. 普通变体一次拷 16 字节，条件是矩形右边够宽、且两个运行地址都 16 字节对齐。判法是两个地址按位或的低 4 位为 0。不满足就逐像素拷，每个像素先按宽裁一次。
5. 红蓝交换变体逐像素对调 32 位字里的第 0 与第 2 个字节，其余两字节原样保留。
6. 转换变体逐像素读 32 位 10 位色深字，三个 10 位通道按 `(v × 255 + 511) ÷ 1023` 缩成 8 位（与 CPU 读回同一条式子，除法由编译器精确降级），A2 乘 85；按参数块偏移 48 的目的字节序拼出 BGRA 或 RGBA 写出。除宽、高之外它还读参数块的三个工作组数、每组调用数与字节序：组号照 `Height` 的做法再判一次，也让推入常量的字表盖到偏移 48，不留空档。

- NIR 选项取自 panfrost 的 `pan_get_nir_shader_compiler_options(arch)`。panfrost 屏的 `nir_options[MESA_SHADER_COMPUTE]` 就是这个函数交回的同一张表（`pan_screen.c`），D3D12 用户态驱动没有 gallium 屏，因此两个前端都直接调这个函数。

## D3D-PRES-BLT-KIT 编译与上载

本节写上一节的 NIR 怎样编译成机器码、核对参数块是否整块落进推入常量，三个变体与三段模板流怎样排进同一段设备分配，怎样上载、释放，以及哪几种情形放弃建。参数块契约与显存用量也在这里。

- 编译、排版与登记载荷在两个前端共用的 `src/panfrost/present_kit/pan_present_kit.c`（接口 `pan_present_kit.h`），D3D12 用户态驱动的 Blt 呈现用同一份（[D3D12 的 Blt 呈现](../../../d3d12/present/flip-present/design.md#blt-呈现)）。本前端一侧的设备分配、上载与登记在 `PresentKit.cpp`，接口在同目录的 `PresentKit.h`。
- 这两份文件只在 panfrost 档进 `libd3d10umd`。软件档（softpipe）不编它们，DLL 的组成与没有拷贝程序时相同。

### 编译

1. 编译采用 panfrost 的那一串步骤：预处理、纹理早期降级、后处理、纹理晚期降级、`pan_shader_compile`（`pan_present_kit.c` 的 `kit_compile`）。gallium panfrost 另有系统量与资源下标两步，对这三个变体不改任何指令：着色器不读系统量（工作组号与组内号是 Valhall 的预载寄存器），UBO 0 的资源句柄 `pan_res_handle(PAN_TABLE_UBO, 0)` 是 0。D3D12 用户态驱动不链 gallium panfrost，两个前端因此都不调这两步；主机单测 `PresentKitNir_test.c` 按同一串步骤编并核推入字数。
2. 编完核三件事：机器码不为空；参数块的读取全部降成 FAU 推入常量；`tls_size` 与 `wls_size` 都是 0。推入的字数按 `push.count × 4` 算，普通与交换变体要盖到偏移 28 的 `Height`（32 字节），转换变体要盖到偏移 48 的字节序字（52 字节）。哪条不成立都写原因并放弃。

- 推入的判据只能看 `push.count`，不能数 NIR 里的 `load_ubo`。panfrost 把 UBO 读换成读 FAU 发生在后端 IR，判据是那条指令落在 UBO 段；NIR 里那条 `load_ubo` 一直留着，数出来恒不为 0 [参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bi_opt_push_ubo.c:14-19]。
- 编译放在 C 文件 `pan_present_kit.c` 里：panfrost 的 C 头没有 `extern "C"` 保护，从 C++ 里直接调用时函数声明是 C++ 链接，符号名与 C 那份不同。头 `pan_present_kit.h` 自带 `extern "C"`，`PresentKit.cpp` 只经它调用。

### 上载与生命周期

1. 先编译：`pan_present_kit_compile` 核 GPU 架构（v10）与 CSIF 的两个寄存器数，编译三个变体。任一项不合格就写原因放弃，这时还没有建分页队列、没有申请分配，也没有驻留等待。
2. 申请一段 16 KiB（四页）的设备分配，私有数据是带请求尺寸的分配契约，映射出一段本进程的 GPU 地址，再驻留（`PresentKit.cpp` 的 `pk_upload_open`）。
3. 用 `pfnLock2Cb` 换出 CPU 地址，交给 `pan_present_kit_layout`：排版按代码、`SHADER_PROGRAM`、`LOCAL_STORAGE`、模板流四段各三份，逐项 64 字节对齐，放不下就放弃；写入三份机器码、三套描述符与三段模板流。编译结果随后释放。
4. 解锁。排版失败时同样先解锁，再按下面的释放顺序退回。
5. 每份分配、映射与驻留都等下分页队列的栅栏值，等到或超时都写日志。等待上限 10 秒。
6. 释放顺序是 GPU 地址、分配、分页队列。
7. 排版结果记在 `struct pan_present_kit`（`pan_present_kit.h`）：每个变体的代码地址、两个描述符地址、`WG_SIZE` 打包字、工作组大小、参数块字数、推入字数、每线程寄存器数、是不是红蓝交换那一套，与三段模板流的地址和长度。登记载荷由 `pan_present_kit_fill_reg` 按它填。

- 排版那一步同时填好建模板流要用的四项：工作组大小、参数块 64 位字数、红蓝交换标志、`WG_SIZE` 打包字。
- 这四项必须在建模板流之前填。拷贝程序的结构体是 `calloc` 出来的；留在上载块里填时，建模板流读到的还是 0，那几段流就成了 0 线程的工作组、FAU 字数 0，拷一帧什么也不复制。

### 参数块契约

参数块是内核每帧写给着色器的那 64 字节。它的字段定义在 GPU 内核驱动与用户态驱动共用的契约头 `driver/rk3588gpu_wddm.h` 的 `RKG_PRESENT_BLT_PARAMS`，逐字段的表在 [reference.md](reference.md) 的"参数块"一节。

| 项 | 约定 |
|---|---|
| 大小与对齐 | 64 字节；编译期断言核对总长与六个偏移，偏移是 `SrcVa` 0、`DstVa` 8、`SrcPitch` 16、`DstPitch` 20、`Width` 24、`Height` 28，另核偏移 48 的 `Reserved`（转换变体读它），着色器写死的偏移一改就编不过；64 字节折成 8 个 64 位字，正好填满 FAU 的计数字段 |
| 谁来写 | 内核在呈现的 DMA 缓冲里写；用户态不访问这块内存（[推断]） |
| 着色器怎么读 | 当 UBO 0 读。panfrost 把它降成 FAU 的推入常量，模板流只要把一个指针装进 FAU_0 |
| 着色器用到哪几项 | 普通与交换变体用源与目的地址、两个行距、矩形宽与高，以及自己的组号 Y 与组内号；转换变体另读三个工作组数、每组调用数与偏移 48 的目的字节序 |
| 工作组数 | 普通与交换变体不读它：内核按登记的每组调用数计算出三个计数，写进模板流的 `RUN_COMPUTE` 寄存器。转换变体把它再判一次（防硬件多起组）；字节序之外这也是它读偏移 32～44 的原因：让推入常量的字表不留空档 |
| 边界 | 右边按矩形宽裁；组号 Y 不小于 `Height` 时整组跳过，`GroupCountY = Height` 只是约定；最后一组不足 4 个像素时逐像素拷 |
| 16 字节快路径的对齐 | 行内地址 = 基址 + y × 行距 + x0 × 4。两个运行地址按位或的低 4 位不为 0 时不一次拷 16 字节（只有普通变体走快路径） |

- 参数块不在拷贝程序那段设备分配里。它在呈现的 DMA 缓冲里，每帧重写一次，因此三个变体共用同一份布局（[推断]）。

### 什么时候不建

| 条件 | 结果 |
|---|---|
| 屏的厂商标识不是 panfrost（软件档、别的驱动） | 回空，写厂商名；呈现路径保持 GDI 读回 |
| 调用方没给设备回调表，或屏是空指针、没有取厂商的函数 | 回空，写屏指针与该项有没有 |
| GPU 架构不是 v10 | 回空，写 `gpu_id` 与架构号 |
| 屏没给计算阶段的 NIR 选项 | 回空，写屏指针 |
| 取不到 CSIF 的属性，无法计算出参数指针所在的寄存器号 | 回空，写设备指针；呈现路径保持 GDI 读回 |
| 内核保留的寄存器少于 4 个，或保留后放不下参数指针那一对 | 回空，写 `cs_reg_count` 与 `unpreserved_cs_reg_count` 两个取值 |
| NIR 或 panfrost 编译失败、机器码为空、参数块没全推入 FAU、要用栈或共享内存 | 回空，写哪一步、哪些取值（转换变体的推入门槛是 52 字节） |
| 拷贝程序结构本身分配失败 | 回空，写申请字节数 |
| 分配、映射、驻留、加锁任一失败 | 回空，写 HRESULT 与尺寸；已申请的资源按释放顺序退回 |
| 模板流建不成，或长度超过契约上限 4096 字节 | 回空，写是哪一段（变体的日志名）、字节数与上限 |
| 转换模板流的排版地址与内核的派生式不一致 | 回空，写两边的地址；排版一变内核就找错段，在这里拦下 |
| 登记失败：没有 Escape 回调、取不到交帧的上下文、内核拒 | 收回已建的部分，置整进程标记，此后一律走 GDI 读回 |

- 建失败或登记失败只影响这条路：调用方退回 GDI 读回，不重试。

### 显存用量与对齐

1. 每个设备只建一套拷贝程序，用一段设备分配装下三段机器码、六个描述符与三段模板流（`PresentKit_Create`）。
2. 分配固定申请 16384 字节，即四页；三个变体约 6.3 KB，一页放不下。映射的页数与驻留按它算。
3. 排布顺序是：三个变体的机器码、三个 `SHADER_PROGRAM`、三个 `LOCAL_STORAGE`、三段模板流。每项起点按 64 字节对齐，长度向上取整到 64 的倍数。
4. 每项的地址是这段分配在本进程的 GPU 地址加段内偏移。模板流用的代码地址与两个描述符地址都从这组偏移来。
5. 排布超过分配时放弃建，日志写出需要的字节数与实有的字节数。
6. 这段分配之外不再申请缓冲：着色器不用栈，也不用工作组共享内存，`tls_size` 与 `wls_size` 都是 0。
7. 释放按 GPU 地址、分配、分页队列三步退回，与申请的顺序相反（`PresentKit_Destroy`）。

- 三个 `LOCAL_STORAGE` 描述符不是全 0：`WLS Instances` 按 panfrost 的"没有工作组共享内存"编码打，见 [reference.md](reference.md) 的"两个描述符"一节 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_desc.c:836-846]。
- 机器码长度随编译器版本变化，实际取值看建好那行日志的 `code=%u/%u/%u B`；显存占用与机器码长度无关，恒为四页。10 位转换变体带三条精确整数除法，机器码比另外两个长。

## D3D-PRES-BLT-TPL 模板流与登记

### 触发条件

内核在每帧的 DMA 缓冲里写参数块与指令区（参数块在前）。每个子矩形有四条指令，被 `CALL` 的那段 CSF 指令序列就是模板流。模板流由用户态驱动编好、上载到拷贝程序那段分配里，再经 Escape 登记给交帧用的上下文。内核写指令的做法见 [blit 与颜色填充类 Present](../../../display/present/blt-present/design.md) 的"呈现 GPU 拷贝（用户态编模板，内核填参数）"一节。

### 流程

1. 选端点记分板槽 2。同一条指令把装载槽一并设好。
2. 把参数块偏移 32 处的三个字载入 `JOB_SIZE_X`、`JOB_SIZE_Y`、`JOB_SIZE_Z`。
3. 等装载记分板槽 0，再读这三项。
4. 把参数块指针装进 `FAU_0`。
5. 装 `SPD_0`、`TSD_0`、工作组大小、`GLOBAL_ATTRIBUTE_OFFSET`、三个作业偏移与 `SRT_0`。
6. 起 `RUN_COMPUTE`：每个任务一个工作组、沿 X 轴。
7. 等端点记分板槽 2。
8. 把拷出的像素从 GPU 缓存写回内存：`JOB_SIZE_X` 写 0 当 `flush_id`（0 表示无条件），`FLUSH_CACHE2` 的 L2 与 LS 缓存都 `CLEAN`、其它缓存不动，在装载槽 0 上发信号；等槽 0，回到内核 `CALL` 之后。

- 指令序列放在 `src/panfrost/present_kit/pan_present_kit_cs.h`，`pan_present_kit.c` 的 `pan_present_kit_layout` 只填参数、调 `PresentKitCsBuild`，单测与两个前端用同一份代码。每段模板流 18 条指令、144 字节，三段只差 `SPD_0`、`TSD_0` 两条。

三段模板流各写什么：

| 段 | 装的机器码 | 用途 |
|---|---|---|
| 普通模板流 | 一次复制 16 字节的那一套 | 源缓冲内存序为 BGRA 的帧；10 位源配 10 位目的的帧也用它 |
| 红蓝交换模板流 | 逐像素对调红蓝字节的那一套 | 源缓冲内存序为 RGBA 的帧 |
| 10 位转换模板流 | 10 位缩 8 位的那一套 | 10 位源配 8 位目的的帧；地址不登记，内核按 `SwapVa + align64(SwapSize)` 派生，排版紧跟交换流之后并当场核一遍 |

顺序为什么这样：

- 工作组数只能来自参数块：每帧的子矩形不同，模板流里不能写立即数。
- 载入是异步的，读作业尺寸之前先等装载槽。
- `FAU_0` 的高 8 位是参数块的 64 位字数，低 56 位是它的地址。
- 结束的等待写在模板流里，内核 `CALL` 返回时这次计算已经做完。
- 返回前要写回缓存（第 8 步）：目的表面是段 1 系统内存里的暂存表面，GPU 侧按回写缓存映射（分配没带 `RKG_ALLOC_PRIV_F_UNCACHED`），CPU 侧是写合并映射。环序言只在作业开头写回并失效缓存，`CALL` 返回后直接 `SYNC_ADD64` 报完成，作业末尾不写回 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_csf.c:504-510]。不写回时拷出的像素还在 GPU 的 L2 里，系统随即从内存读暂存表面，读到上一帧留在内存里的内容：板上只交一帧时屏上落后一帧，WPF 窗口一直黑（开发板实测）。panfrost 与 panvk 都在每批末尾做同样的写回。
- 写回的 `flush_id` 借 `JOB_SIZE_X`：计算已做完，这个寄存器本来就由模板流写，不额外修改应用的寄存器。
- 三段流在排版之后、上载之前建：流里要装 `SPD_0`、`TSD_0` 的地址与 `WG_SIZE` 打包字，这三项在排版那一步才定下。
- 两个记分板槽与 panfrost 每批开始用的槽相同，才不影响应用自己的批次。
- 模板流不引用自己的地址，因此先在本地缓冲里编，之后再定 GPU 地址。
- 一段最多 64 条指令，即 512 字节；契约头给内核的上限是 4096 字节。

#### 参数块指针从哪来

- 参数块在这次呈现的 DMA 缓冲开头、指令区之前。内核用第一条 `MOV48` 把它的 GPU 地址写进参数寄存器对（`driver/dispout_pblt.c`）。
- 本板的参数寄存器对是 92:93，长度寄存器是 94。92 等于 `96 − 4`，94 等于 `92 + 2`，都取自队列上报的 CS 参数。
- 模板流只读 92:93，从不写它；模板流不访问 94，95 也保持不用。
- 第二条 `MOV48` 把模板流地址写进 16:17，`MOV32` 把长度写进 94，`CALL` 用 16:17 与 94。16:17 由 `RKG_PRESENT_BLT_CALL_ADDR_REG` 约定。
- 16:17 是 `COMPUTE.SPD_0`。模板进入后先用 `cs_move64_to` 覆写完整的一对，再由 `RUN_COMPUTE` 读取。内核借用这一对不会扩大模板原本修改的应用寄存器集合，也不要求改模板。
- 用户态不写死这一对：它调 `panthor_kmod_get_csif_props` 取 CSIF 的 `cs_reg_count` 与 `unpreserved_cs_reg_count`，用 `cs_reg_count − unpreserved_cs_reg_count` 算地址寄存器号，本板得 92（值寄存器号是 94）。内核的 `JsParamsFromCsif` 用同一对取值、同一个减法，因此两边的寄存器号必然一致。
- 三种情形写原因后放弃建拷贝程序：取不到 CSIF 的属性、`unpreserved_cs_reg_count < 4`、`cs_reg_count − unpreserved_cs_reg_count < 2`。
- 构造器的可用上界按"内核保留了寄存器文件顶部 `unpreserved_cs_reg_count` 个"填，即 `nr_kernel_registers = cs_reg_count − param_reg`，本板 4 个，可用 0～91。
- 92:93 在这个上界之上，用 `cs_reg_tuple` 取必然触发它的上界断言：断言要求 `reg + size ≤ cs_reg_count − nr_kernel_registers`，本板是 `92 + 2 ≤ 92`，不成立。因此这一对按 `struct cs_index` 直接构造，只读不写。
- 参数对 92:93 与长度寄存器 94 跟环序言同源，目标对 16:17 则是本模块的固定约定。环序言先调用内核流，内核流再调用模板流；模板流没有 `CALL` 或 `JUMP`，因此嵌套最多两层。

#### 登记给交帧用的上下文

- 时机是每台设备第一次要用拷贝程序时，不在建设备时。
- `CreateDevice` 只把设备记进一张小表，并留下 Escape 首参要用的适配器句柄。
- 载荷是信封 `rkgpu_esc_hdr` 32 字节加 `RKG_PRESENT_BLT_REG` 48 字节，共 80 字节。
- 码是 `RKGPU_FN_PRESENT_BLT_REG`，即 `0xC41`。
- 载荷给出普通与红蓝交换两段模板流的地址与长度、每组调用数 64、队序号 0、源格式 21、魔数与版本；版本写 2（`RKG_PRESENT_BLT_REG_VERSION_2`），第 3 段转换模板流只登长度（原 `Reserved` 字段），地址由内核按 `SwapVa + align64(SwapSize)` 派生。
- 老内核不认第 2 版时会拒这次 Escape：登记失败，整进程退回 GDI 读回。第 1 版登记只配 8 位两族，收不了 10 位源的帧。
- `hContext` 取自 `panfrost_wddm_context_runtime_hcontext`，与交帧回调填 `DXGIDDICB_PRESENT.hContext` 是同一个函数。
- 载荷由共用的 `pan_present_kit_fill_reg` 填，登记前本地先核三段地址非 0、长度在 1～4096，并核转换流的排版地址与派生式一致。不成立就不发 Escape。
- 只有普通上下文能登记，系统上下文与空上下文由内核拒。内核收下后把 48 字节副本存进这个上下文，随上下文销毁释放；规则见 [渲染类 Escape 的设计](../../../kmd/uapi/render-escapes/design.md) 的"呈现 BLT 的登记怎么走"一节。
- 两个前端都经 `PresentKit.h` 的 `PresentKit_RegisterOwner` 登记。`owner` 写进登记成功那一行的末尾（` owner=d3d10`、` owner=d3d9`）；`out_context` 写回登记用的上下文句柄。
- 每次交帧前比对登记时与这一帧交帧用的上下文（`PresentKitScreen.h` 的纯函数 `PresentKitStepFor`）：panfrost 的组重建后上下文换了，旧上下文连同它的登记一起没了，在新上下文上再登记一次，写一行 `present kit: owner=d3d10 device=… context changed … -> …`。D3D9 前端按同一规则处理（`D3D9Present.h` 的 `DecideKitGate`）。
- 设备表的读写与拷贝程序的建、登记都在一把进程级的锁（`SRWLOCK`）下；整进程的失败标记用互锁操作读写。两台设备在两个线程上同时交第一帧时不会重复建。
- D3D9 前端每台设备第一次交 Blt 帧时建一套拷贝程序，登记给这台设备交帧用的上下文。登记失败时 D3D9 的 Blt 帧回 `E_FAIL`、不交帧：D3D9 的 DDI 不给驱动窗口句柄，没有 GDI 读回可退。细节见 [D3D9 窗口呈现](../../../d3d9/present/windowed/README.md)的"交帧用的上下文与拷贝程序登记"一节。
- D3D9 前端按 WIN7 档编，`D3DDDI_DEVICECALLBACKS` 收不下 WDDM2 的回调，传给 `PresentKit_Create` 的是到 WDDM2_1_2 块（`pfnReclaimAllocations3Cb`）为止的 53 项前缀副本。`PresentKit.cpp` 用编译期断言核对它读的 11 个回调都在这段前缀里，以后加用前缀之外的回调就编不过。

#### 失败之后

- 每台设备一条记录，状态是"没建""已建并登记""失败"三者之一。
- 失败时先收回已建的部分，再置整进程标记；此后新建的设备也不建。换上下文后的再登记失败同样处理。
- 设备销毁时拆拷贝程序：先 `Deallocate2` 收回分配，再拆分页队列。GPU 地址不单独释放：分配销毁时它的全部虚拟地址随之释放 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/per-process-gpu-virtual-address-spaces.md:16]；单独释放会立即解除映射，而队列上可能还有此前交出、由内核 `CALL` 进这段地址的 Blt 呈现。
- 每种原因只写一次，之后不再写，也不另开计数行。全部登记相关的行与字段见 [reference.md](reference.md) 的"登记的日志行"一节。
- 唯一按采样写的是设备表满那一行：超过 8 台设备时按采样口径写，前 3 次全写。
- 登记成功写一行，形如 `present kit: registered with context=… device=… version=2 template=…/… swap=…/… conv=…/… group=64 src_fmt=21`，`conv=` 是转换模板流的派生地址与登记长度。
- 登记失败写一行，形如 `present kit: register FAILED: escape 0xc41 (device=… context=…) hr=…`，后面写整进程退回。
- 电脑上设 `RK_D3D10_FAKE_SCREEN=pan10` 后建一次设备，就能复现建失败与退回。步骤在 [testing.md](testing.md) 的"电脑上复现建与退回"一节。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 没有目的资源时只有合格的 BitBlt 模型帧采用 GPU 交帧 | 内核只在登记过的上下文上有拷贝流；条件不满足时交帧会丢帧或回错 | 所有 Blt 帧一律交帧 | `UmdPolicy.h` 的 `DecidePresentRoute` |
| 打开硬件调度时 GPU 交帧经 DXGI 回调表的硬件队列回调交出 | 交 `pfnPresentCb` 时运行时丢弃 BitBlt 帧（每帧 `DXGI_STATUS_OCCLUDED`，开发板实测）；DXGI 表的结构带 `pDXGIContext`，运行时据它认出交换链 [推断] | 继续交 `pfnPresentCb`；用设备回调表的同名两项（结构没有 `pDXGIContext`） | `[SDK: um/dxgiddi.h:912-955、989-1008]`；`PresentHwq.h` 的 `SelectPresentHwqCallback` |
| 关闭开关三处任一处关即整进程退回 | 出问题时不必逐帧判断，重开程序即恢复 | 每帧重读、按帧开关 | `DxgiFns.cpp` 的 `ReadProcessSwitch` |
| 有目的资源时拷完即止 | 内容已经到目的，dwm 从目的取 | 拷完再交帧 | `DxgiFns.cpp` 的 `_Present` |
| 同格式同采样数用 `resource_copy_region`，否则用 `pipe->blit` | 同格式不需要格式转换，panfrost 的 `resource_copy_region` 对纹理与缓冲都在 GPU 上拷（拷贝着色器，无法创建时退回 CPU 拷贝），软件屏走 util 回退；异格式要转换，只有 `blit` 做 | 一律用 `pipe->blit` | `DxgiFns.cpp` 的 `_Present`；panfrost 的 `panfrost_resource_copy_region` |
| 源是 AFBC 的 BitBlt 帧不采用 GPU 交帧 | 拷贝程序按线性内存读写，AFBC 源会读到压缩数据 | 在拷贝程序里解 AFBC | `UmdPolicy.h` 的 `PresentBltGpuSourceOk` |
| `_Blt` 的同格式直拷只调 `resource_copy_region`，不为 AFBC 与 CPU 映射不了的分配另选路 | 拷贝由驱动处理：panfrost 映射 AFBC 资源时先 blit 到线性暂存资源，结果正确；CPU 映射不了的分配带 `PIPE_RESOURCE_FLAG_UNMAPPABLE`，驱动经暂存资源或 GPU 拷贝处理 | AFBC 强制 GPU blit（同族格式之间会做格式转换）；前端经线性临时资源中转 | `DxgiFns.cpp` 的 `CopySubresourceForPresent`、`UmdPolicy.h` 的 `SubresourceCopyRouteFor` |
| 不支持的输入如实回错 | 假成功会让运行时与 dwm 读到旧内容 | 回 `S_OK` 不做事 | `DxgiFns.cpp` 的 `_Blt` |
| 拷贝程序由用户态预先编好，内核只写参数块与 `CALL` | 内核写 Mali 描述符等于在内核里再实现一遍编码器 | 内核编地址与调用以外的指令 | `PresentKit.h` |
| 各变体放在同一段分配里 | 少一次申请、映射与驻留，各变体的地址只差一个固定偏移 | 每个变体各申请一段 | `PresentKit.cpp` 的 `pk_upload_open` |
| 着色器不用栈、不用工作组共享内存 | 不必建 scratchpad 与共享内存缓冲，参数只有 64 字节 | 写一个通用拷贝着色器再加缓冲 | `pan_present_kit.c` 的 `kit_compile` |
| 参数块走缺省 UBO 的推入常量 | 模板流只要装一个指针，不必编 Mali 的 UBO 描述符 | 参数块当普通 UBO 读，另编描述符 | `pan_present_kit.c` 的 `kit_compile` |
| 参数块的总长与六个偏移用编译期断言守住 | 着色器按写死的偏移读，契约头一改必须当场编不过 | 只在注释与文档里写明偏移 | `pan_present_kit.c`、`driver/rk3588gpu_wddm.h` |
| 快路径按运行时的两个地址判 16 字节对齐 | 行距与矩形左边界由内核与调用方决定，不保证 16 字节对齐 | 假定地址天然对齐，不做判断 | `pan_present_kit_nir.h` |
| 编完核对参数块整块落进推入常量 | 模板流只装一个指针，推入的字数不够就读到零 | 不核对，等板上从画面看 | `pan_present_kit.c` 的 `kit_compile` |
| 行方向按参数块的 `Height` 再裁一次 | `GroupCountY = Height` 是内核起组的约定，不是硬件保证 | 只靠内核起的组数不越界 | `pan_present_kit_nir.h` |
| 模板流与着色器放在同一段分配里 | 同一段 GPU 地址空间，模板流引用描述符地址时不必另建映射 | 模板流各申请一段分配 | `PresentKit.cpp` 的 `pk_upload_open` |
| 登记用交帧回调那一个函数取 `hContext` | 两处取同一个上下文，登记才落在交帧会用的上下文上 | 登记时另取设备默认上下文 | `PresentKit.cpp` 的 `PresentKit_RegisterOwner` |
| 登记失败一次就整进程停用这条路线 | 失败原因在建或登记里，每帧重试只会重复同一串日志 | 每帧重试，失败后按帧回退 | `Device.cpp` |
| 每设备一条记录放在 `Device.cpp` 的小表里 | 拷贝程序要按设备存活，表的容量够一个进程用 | 改 `State.h` 的 `struct Device` 加字段 | `Device.cpp` |
| 建模板流要用的四项在排版那一步填 | 结构体是 `calloc` 出来的，建流在上载之前；晚填编出的流是 0 线程的工作组、FAU 字数 0 | 在上载块里填，建流之后再补 | `pan_present_kit.c` 的 `pan_present_kit_layout` |
| 参数指针的寄存器号从 CSIF 算，不写死 92 | 内核用 `cs_reg_count − unpreserved` 算同一个号，写死会在别的寄存器文件尺寸上错位 | 写死 92 | `pan_present_kit.c`、`driver/jobseq.c` |
| 参数指针那一对按 `struct cs_index` 直接构造 | 它在构造器的可用上界之上，用 `cs_reg_tuple` 取必触发上界断言；这一对只读不写，不需要构造器代管 | 用 `cs_reg_tuple` 取，再把 `nr_kernel_registers` 填小 | `pan_present_kit_cs.h`、`src/panfrost/genxml/cs_builder.h` |
| 10 位缩 8 位用 `(v × 255 + 511) ÷ 1023`，除法交给编译器精确降级 | 与 CPU 读回的 `Rgb10A2ChannelTo8` 同一条式子，nir 的整数除法降级是精确算法，两条路线逐像素相同 | 手写移位近似（如 `v >> 2`，边界值会差 1） | `pan_present_kit_nir.h`、`[参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bifrost_compile.c:6439-6441]` |
| 转换变体连参数块偏移 32～44 的工作组数字段一起读 | FAU 从参数块地址起整块载入，编译器只推读过的字；不读中间的字会留空档，偏移 48 映到错的 FAU 槽。组号同时再判一次，防硬件多起组 | 只读偏移 48 的字节序 | `pan_present_kit_nir.h` |
| 三个变体仍放同一段分配，一页扩成四页 | 三个变体的地址只差固定偏移；板上实测两段代码 1024+1152 B、转换变体 3328 B，加描述符与三段模板流约 6.3 KB，一页放不下 | 保持一页（放不下，整套建不成）；每个变体各申请一段 | `pan_present_kit.h` 的 `PAN_PRESENT_KIT_ALLOC_BYTES` |
| 登记用第 2 版，转换流只登长度 | 载荷钉在 48 字节，地址由内核按 `SwapVa + align64(SwapSize)` 派生，与用户态排版一致；老内核拒第 2 版时整进程退回，不出错画面 | 保持第 1 版（收不了 10 位源）；按源格式复用交换流字段（一个上下文服务不了两种窗口） | `pan_present_kit.c` 的 `pan_present_kit_fill_reg`、`driver/rk3588gpu_uapi.h` |
| 拷贝程序的编译、排版与登记载荷放在两个前端共用的 C 文件里 | D3D12 用户态驱动的 Blt 呈现要同一套程序；一份代码两处用，不各写一份；C 文件直接调 panfrost 的 C 接口，不必另声明符号 | 在 D3D12 一侧再写一份；保留 C++ 里的 asm 标签声明 | `src/panfrost/present_kit/pan_present_kit.c` |
| 模板流结尾写回 GPU 缓存再返回 | 目的是系统要用 CPU 读的暂存表面，内核报完成时像素必须已在内存里；写回放在用户态的模板流里，同 panfrost、panvk 每批末尾的做法，内核与登记格式不变 | 内核在 `CALL` 之后补一条写回（要改内核写的命令流）；环序言在每个作业末尾写回（所有作业多一次写回） | `pan_present_kit_cs.h`、`driver/jobseq.c` |

## 没实现

| 项 | 现状 | 依据 |
|---|---|---|
| 没登记的普通上下文上的 Blt | 回 `STATUS_NOT_SUPPORTED`，原因记为 `blt/fill on a non-null context`；已登记的上下文采用 GPU 拷贝，空上下文（开机与 GDI 路径）由 CPU 在之后的空提交里完成 | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |
| 10 位源走转换模板的板上验证 | 8 位两族已在板上通过（256 与 1080p 各 120 帧）；10 位源走转换模板的那条未上板 | `[推断]` |
| 多采样解析 | `_Blt` 对多采样的源或目的返回不支持。上游注释写着要解析，实现里没有 | `DxgiFns.cpp` 的 `_Blt` |
| 旋转 | 非恒等旋转返回不支持；屏幕旋转由系统合成完成 | `DxgiFns.cpp` 的 `_Blt`、`driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |
| 深度、模板与压缩格式的 blit | 返回不支持 | `DxgiFns.cpp` 的 `_Blt` |
| 没有窗口的 Blt 帧 | 没窗口又不是共享面时回 `DXGI_DDI_ERR_UNSUPPORTED`，帧不显示。上下文不透明、BitBlt 模型帧的 GPU 交帧条件不满足（关闭开关关着、格式不接、拷贝程序没建好）时同样回这个错，不改交 `pfnPresentCb`：没有登记的上下文上，内核对 Blt 类呈现回 `STATUS_NOT_SUPPORTED`。多重采样的后备缓冲不再落这里，改走解析路线（"D3D-PRES-BLT-MSAA 多重采样的后备缓冲"一节） | `UmdPolicy.h` 的 `DecideGdiMiss`、`driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |
| 有目的资源的帧交帧 | `hDst` 非零时 GPU 拷到目的后不交 `pfnPresentCb`，与上下文形态无关；2.6 档下 dwm 日志里的 `Present` 帧都是 `hDst=0`（开发板实测） | `DxgiFns.cpp` 的 `_Present` |
| 软件档的 GPU 拷贝 | 软件档不编拷贝程序，Blt 帧照旧由 CPU 读回后用 GDI 画 | `meson.build` |

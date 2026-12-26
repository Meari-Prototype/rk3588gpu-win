# 跨进程共享资源的设计

本文件写共享资源的建立、打开、校验、归属与跨进程同步的工作原理与设计选择。职责、组成与代码位置见 [README.md](README.md)，日志与开关见 [reference.md](reference.md)。

## 概述

一个共享资源在两个进程里各有一份资源对象，靠同一块 KMT 分配连起来：

| 数据 | 写的一方 | 读的一方 |
|---|---|---|
| 资源级私有数据 `RKG_SURF_PRIV` | 创建方，挂在 `D3DDDICB_ALLOCATE.pPrivateDriverData` | 打开方，从 `OpenResource` 的入参还原资源描述 |
| 分配级私有数据 `RKG_ALLOC_PRIV2` | 创建方，挂在 `D3DDDI_ALLOCATIONINFO2.pPrivateDriverData` | 打开方用它核分配大小，并按其中的私有标志判分配能否被 CPU 映射（`cpu_invisible`） |
| `winsys_handle` 的 `wddm_owned` | 创建方给 1，打开方给 0 | kmod 按它决定最后一次放做什么 |
| 上下文时间线的软件信号包 | 生产端提交渲染 | 消费端 CPU 访问前等它到点 |

两级私有数据的结构在 `driver/rk3588gpu_wddm.h`。

## D3D-RES-SHR-CREAT 建共享资源

### 触发条件

当 `MiscFlags` 带 `SHARED`、或 `BindFlags` 带 `BIND_PRESENT`、或带 `pPrimaryDesc`，且资源形状过得了 `UmdPolicy.h` 的 `SharedAllocShapeOk`（二维、单采样、mip 1..15、层数 1..2048），且分配与释放回调齐全，且是硬件档（`screen_cookie` 非空）时，`CreateResource` 调 `CreateSharedResource` 采用自建分配。条件不满足时退回设备分配，见[资源与上传 › 两条分配路线](../resources-upload/design.md#D3D-RES-UPLD-CREAT%20建资源)。分流判据不看绑定与格式：扩展资源共享（ExtendedResourceSharing）承诺的任意绑定组合（含只有渲染目标、没有绑定）与非 YUV 扩展格式都按这一条走自建共享分配。

AFBC 主表面缺省打开：这条路上可显示的二维资源在关闭开关没有关且资格成立时按 AFBC 建（资格、开关与布局见 [AFBC 主表面](../../present/afbc-primary/README.md)，`D3D-PRES-AFBC`）；其余资源仍按线性建。

退回的资源没有 KMT 分配句柄，呈现的 flip 路落回读回（`DxgiFns.cpp`）。

### 带共享标志的不可共享组合按 DDI 回错

带共享标志（`MiscFlags` 的 `SHARED`，或保留位 `SHARED_KEYEDMUTEX`）、但属于"即使 ExtendedResourceSharing = 1 也不能共享"或范围外的组合，`CreateResource` 经 `pfnSetErrorCb` 交 `E_OUTOFMEMORY`（`0x8007000E`），不退回设备分配，设备不被移除。

回码的依据：

- `CreateResource` 允许驱动交 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`；`DXGI_DDI_ERR_UNSUPPORTED` 也列在允许之列，但原文另指 `BltDXGI` 参考页的 Remarks 说明它的适用情形（"For more information about passing DXGI_DDI_ERR_UNSUPPORTED, see the Remarks section of the BltDXGI reference page"），运行时把其余错误当作致命错误 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3d11ddi_createresource.md:81]；10.x 的入口同一段 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3d10ddi_createresource.md:81]。
- 运行时遇到致命错误时记录错误并有意让设备丢失，效果与收到 `D3DDDIERR_DEVICEREMOVED` 相同 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/handling-errors.md:15-17]。开发板实测：交 `E_INVALIDARG` 时，`vkinterop -ext d3d11` 的 `fmt_d16_unorm` 一项之后每一次建资源都回 `0x887a0005`（`DXGI_ERROR_DEVICE_REMOVED`）。
- 开发板实测：交 `DXGI_DDI_ERR_UNSUPPORTED` 时，`vkinterop -ext d3d11` 的 `fmt_d16_unorm` 回 `create_hr=0x887a0005`（`DXGI_ERROR_DEVICE_REMOVED`），同进程的 Vulkan 设备随后读到 `UINT64_MAX` 的栅栏值。共享资源的拒绝不在运行时把这个码当作非致命的情形里，因此改交 `E_OUTOFMEMORY`：它是 `CreateResource` 无条件允许的拒绝码，应用收到建资源失败（"不能共享"被说成内存不足，原因行写明真实原因）。
- 运行时不替驱动拦这些组合：DDI 参考页说运行时按应用的参数校验、驱动不应收到无效组合 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3d11ddi_createresource.md:83]，但"即使 ExtendedResourceSharing = 1 也不能共享"一节只列能力，没有说运行时拒绝 [参考: ext-src/ms-win32-dxgi-formats-fl111/direct3d-11-1-features.md:246-252]。电脑上的 WARP（ExtendedResourceSharing = 1）对其中四种在建资源一步都不回错，开发板上深度模板一种到了驱动（`BindFlags=0x40`），可见运行时把它们交给驱动判定。

判定是 `UmdPolicy.h` 的 `SharedRejectFor`，回码是 `SharedRejectDdiError`（每一类拒绝都是同一个码），日志与回错在 `Resource.cpp` 的 `SharedRejectCheck`。`CreateResource` 与 `CreateResource11` 两个入口都过这一道；11.1 表先判这一道，`TEXTURECUBE`、`RESOURCE_CLAMP` 位不然会被 `CreateResource11` 的杂项位检查先按 `E_OUTOFMEMORY` 拒。拒绝的组合与命中的规则：

| 组合 | 规则 |
|---|---|
| `BindFlags` 带 `BIND_DEPTH_STENCIL` | 即使 ExtendedResourceSharing = 1 也不能共享 |
| `SampleDesc.Count` > 1（多重采样） | 同上 |
| `MiscFlags` 带 `RESOURCE_CLAMP` | 同上 |
| `Usage` 不是 `DEFAULT`（`IMMUTABLE`、`DYNAMIC`、`STAGING`） | 同上：可映射的用法 |
| `MiscFlags` 带 `TEXTURECUBE`，或维度是 TEXTURECUBE | 同上 |
| 格式是没有视频路径的六种 YUV（`Y410`、`Y416`、`P016`、`Y210`、`Y216`、`NV11`） | 范围外：本驱动无法创建这些格式的资源 |
| `MiscFlags` 带 `RESTRICTED_CONTENT`、`RESTRICT_SHARED_RESOURCE_DRIVER`、`HW_PROTECTED` 或 `CONTAINS_HW_PROTECTED` | 范围外：受保护内容 |

一个请求命中几条时，日志写排前面的规则（判定的次序就是上表的次序）。日志行在原因之后写出交给运行时的错误码：

```
CreateResource11: shared resource rejected: MiscFlags=0x2 BindFlags=0x40 Usage=0 SampleDesc.Count=1 Format=DXGI_FORMAT_D16_UNORM (55) hResource=<句柄>: BindFlags has DEPTH_STENCIL (not shareable even with ExtendedResourceSharing=1); return E_OUTOFMEMORY (0x8007000e)
```

其余不在两组清单里的 `MiscFlags` 位（`TILED`、`TILE_POOL` 一类）不在这里判，仍由 `CreateResource11` 的杂项位检查按 `E_OUTOFMEMORY` 拒。不带共享标志的资源不做这一判定，行为不变。

## YUV 共享表面

四种视频格式（`NV12`、`P010`、`YUY2`、`AYUV`）与带 `BIND_DECODER` 的资源不走上面的自建共享分配，由视频格式资源的建法建（`VideoResource.cpp`，一份分配、按平面导入别名，见[视频格式资源的设计](../../../video/d3d11-video/formats/design.md)的"建、毁、共享资源"），共享与打开同样经资源级私有数据 `RKG_SURF_PRIV` 往返。浏览器在 GPU 进程里跨设备、跨进程共享解码出的 NV12 帧（10 位视频是 P010 帧），读写两端必须对两个平面的位置给出同一个答案：

- 创建方写：格式、宽、高、行距（`VideoFormatLayout.h` 的 `vfmtComputeLayout`：align(宽 × 每像素字节, 256)）、层数、`BindFlags`（`BIND_DECODER` 位决定对齐高度）、修饰符线性。
- 打开方（任一台设备、任一进程）：按创建方写的行距与 `BindFlags` 排布局，色度起点 = 行距 × 对齐高度（`vfmtLayoutWithPitch`）；带 `BIND_DECODER` 的 P010 的紧凑区行距不变、接在新的色度平面之后；行距与自己重算的不同时写一行并照创建方的排，行距不合格时拒绝打开。
- 内核：单层、单 mip、线性的 NV12 与 P010 共享表面按同一条公式记下行距与色度起点（P010 解码表面的总长含紧凑区），`DescribeAllocation` 回宽、高与 `'NV12'` 或 `'P010'` 四字符码（[分配的设计](../../../kmd/memory/allocations/design.md)的"共享表面的描述"）。
- 两端的单测按同一张表（两种格式各七种尺寸）核对色度起点、行距、紧凑行距与总长（用户态 `VideoFormat_test.cpp`、内核 `test/hosttest_core.c`）。

扩展格式在打开方按原值还原：DDI 的格式原值经 `RKG_SURF_PRIV.Format` 往返，创建方与打开方对同一个值采用同一条翻译规则（`FormatTranslate`），TYPELESS 家族映成同族有类型的 gallium 格式，两侧一致。

### 可显示分配的格式分类与主表面的 NO_SCANOUT

内核在 `MiscCaps.DisplayableSupport` 报 1 后（内核侧见[适配器能力 › design.md](../../../kmd/lifecycle/adapter-caps/design.md)的"可显示分配"一节），共享路线的分类再收格式：

- 分类是 `UmdPolicy.h` 的纯函数 `SharedAllocPlanFor`，一次给出私有标志、`Flags.Primary`、`VidPnSourceId` 与 `NO_SCANOUT` 回写。私有标志按"是否共享 × 是否显示候选 × 格式能否扫描"一张表：不共享且带非间接主表面描述打 `F_SCANOUT`（0x8）；共享的显示候选（带可显示杂项位 0x20002，或带非间接主表面描述）且格式能扫描打 `F_DISPLAYABLE | F_NO_CPU_VISIBLE`（0x21）；其余 0，内核回段 1、集合 0x1 全光圈。能扫描的格式是六个 32 位 RGB：`B8G8R8A8_UNORM`、`B8G8R8X8_UNORM`、`R8G8B8A8_UNORM` 与三个 `_SRGB` 变体（DXGI 值 28、29、87、88、91、93，判定是 `FormatScanoutOkFor`）；`R10G10B10A2_UNORM`（24）按 AFBC 建时也能扫描（见 [AFBC 主表面](../../present/afbc-primary/README.md)）。
- 原因：内核对可显示候选的换算格式只保持 21（`A8R8G8B8`）、22（`X8R8G8B8`）、32（`A8B8G8R8`）的选段，其余降回普通共享的段（`driver/dispout_calc.c` 的 `RkgDispCalcAllocSegPlan`）。用户态先按同一口径分类，分配一次建成。视频格式资源（`VideoResource.cpp` 建的 NV12、P010、YUY2、AYUV）的分类是同一条规则的另一份格式表 `VideoAllocPlanFor`：NV12 与 YUY2 线性可扫描（与内核同集合），P010、AYUV 不收、按普通共享建并回 NO_SCANOUT。10 位按 AFBC 建时内核的换算格式是 31（`A2B10G10R10`），`RkgDispCalcAllocSegPlan` 同样当可扫描。
- 共享的显示候选不打 `F_SCANOUT`：共享分配在 dxgkrnl 里恒带 `Shareable` 内部位；`vop_mmu` 就绪后可上屏分配放光圈段 1、报 `CpuVisible = 1`，可扫描候选报 `AccessedPhysically`，共享可显示缓冲按 0x21 建（见 [直接翻转](../../../display/present/independent-flip/README.md)）。
- 主表面不看格式分档：dwm 的主表面（`MiscFlags` 0x20000，不共享）照旧按主表面建（`F_SCANOUT` + Primary 位）。
- 带主表面描述（`pPrimaryDesc`）且格式不能扫描的资源，`CreateResource` 在 `pPrimaryDesc->DriverFlags` 写入 `DXGI_DDI_PRIMARY_DRIVER_FLAG_NO_SCANOUT`（0x1）`[SDK: um/dxgiddi.h:213-218]`：运行时不再对这份主表面用翻页式呈现。只置位、不返回错误，资源仍正常创建。dwm 的主表面是 `B8G8R8A8_UNORM`（能扫描），不受影响。这一位由同一个 `SharedAllocPlanFor` 给出，退回设备分配的资源同样回写。

### 共享可显示分配必须带 Primary 位

运行库把带可显示杂项位（`MISC_SHARED` + `MISC_DISPLAYABLE_SURFACE`，0x20002）的资源交给 dxgkrnl 时，恒在 `D3DKMT_CREATEALLOCATIONFLAGS` 置 `SharedDisplayable`（位 21）——这一位取自资源的可显示杂项位，与分配私有标志、格式能不能扫描都无关。dxgkrnl 的 `DXGDEVICE::OpenResourceObject` 见到这一位就要求三项同时成立：`SwapChainBackBuffer`（位 10，由运行库置、驱动侧不可控，取值出自运行库内的可变条目 `[推断]`）、`NumAllocations` 非 0、`pAllocationInfo2[0].Flags.Primary`（位 0）。缺任一项时它记一条 triage 事件（消息原文 `Attempting to create shared displayable resource without expected flags`）并返回 `STATUS_INVALID_PARAMETER`，运行库翻译成 `0x80070057`。这一层在调用内核驱动的建分配之前，被拒的两次建分配因此不会到达内核驱动，开发板内核日志里没有它们的任何行。规则的逐条依据见 [可显示分配能力的系统处理](../../../external/dxgkrnl/displayable.md)。

本驱动侧唯一能控制的是第三项。`SharedAllocPlanFor` 按 rosumd 的规则置 `Flags.Primary`：带主表面描述且不是间接呈现就置，与是否共享、分类到哪一档、格式能不能扫描无关 `[参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdDevice.cpp:259-260]`；带可显示杂项位的资源都带主表面描述 [参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdResource.cpp:57-60]，合取检查因此满足。开发板实测是这同一条判据的两侧：同一次运行里 `B8G8R8A8_UNORM`（`alloc2 Flags=0x1`、私有标志 0x21）建得出，`R16G16B16A16_FLOAT` 与 `R10G10B10A2_UNORM` 在不置 `Primary`（`alloc2 Flags=0x0`、私有标志 0）时被这一层拒。

只置 `Primary` 位还不够，源号也要有效：dxgkrnl 的 `DXGDEVICE::CreateAllocation` 在调 `OpenResourceObject` 之前先把入参数组逐分配过一遍，带 `Flags.Primary` 的分配在这一遍就要求 `VidPnSourceId` 无符号小于设备对象记下的源数上限，不小于即回 `STATUS_INVALID_PARAMETER`，合取检查与内核驱动都收不到。开发板退步的那次会话正是这一条：运行库给的描述源号是它"适配器主源"查询的无效回答 `0xFFFFFFFF`（d3d11.dll 的 `CUMDAdapter::GetPrimaryVidPnSourceId` 查不到主源时返回这个值；开发板实测对照会话返回 0、退步会话三次都返回 0xFFFFFFFF），按原样写进分配后三种格式当场被拒。`SharedAllocPlanFor` 的源号换算：描述源号是 0xFFFFFFFF 时改填 0（0 是第一个源，任何设备都认，也是对照会话全链路通过的组合），有效值按原样写；主表面类经过同一份换算，有效值逐位不变。

间接呈现（`DXGI_DDI_PRIMARY_INDIRECT`）不经扫描，不置这一位；不带主表面描述的共享可显示缓冲（合成交换链的后备缓冲）没有 `VidPnSourceId` 可填，也不置。接口低于 2.0 时运行时不设可显示杂项位，带主表面描述的共享缓冲同样置 `Primary`，格式能扫描时进显示类（0x21）。

视频格式的共享可显示表面（NV12、YUY2）采用同一条规则：分类由 `VideoAllocPlanFor` 给出，带主表面描述时置 `Primary`，源号按同一份换算（有效值按原样写、`0xFFFFFFFF` 改填 0）。与 RGB 的差别只有两点：

- 视频表面的分配没有 CPU 映射（0x21 档），`VideoResource.cpp` 的平面别名按 `PIPE_RESOURCE_FLAG_UNMAPPABLE` 导入，初始数据经暂存资源写入。
- 要 CPU 访问的用法（`DYNAMIC`、`STAGING`、`MapFlags` 非 0）改按普通共享建，写一行原因；这类资源不能进可上屏分配的光圈档。

置了这一位之后，`Shareable` 内部位与主表面类内部位同时出现的组合在板上是通过的：`B8G8R8A8_UNORM` 的 0x21 档分配带 Primary 建得出（内核日志有它的 `created` 行）。dxgmms2 检查的那一条只核 `Primary` 内部位（旧模式设备才置这一位，非旧模式设备置 `ManagedPrimary`），另有一条要求 `Shareable` + `CpuVisible` 的分配段集合全为光圈段——按普通共享建的候选段集合是 0x1（只有光圈段），两条都不命中，见 [直接翻转](../../../display/present/independent-flip/README.md)。

### 候选降回普通共享时写出的字段

`CreateSharedResource` 在把分配交给 `pfnAllocateCb` 之前，为"带可显示位但按普通共享建"的资源写一行原因（同一原因只写第一次）：宽高、DXGI 格式原值、`MiscFlags`、`BindFlags`、私有标志、`alloc2` 的 `Primary` 与 `VidPnSourceId`、`pPrimaryDesc` 的 `Flags` 与 `DriverFlags`。被系统拒绝的正是后两组字段，因此它们要写在行里；板上核对这两种格式的分配落在段 1 也看这一行。建失败时另按原有两行写 `pfnAllocateCb` 的返回值与同一组字段。

描述源号被换掉时另有一行首次原因：`pPrimaryDesc VidPnSourceId=4294967295 is not a valid source id, allocation VidPnSourceId set to 0 …`——对象、字段与取值都在行里，板上分辨"描述源号无效"与"分配源号填错"看这一行。


### 格式能力报"可显示"位（建带 SHARED_DISPLAYABLE 的纹理的前提）

运行库在调本驱动的 `CreateResource` 之前，先按本驱动 `CheckFormatSupport` 应答里的 `D3DWDDM3_0DDI_FORMAT_SUPPORT_DISPLAYABLE`（0x00100000）`[SDK: um/d3d10umddi.h:450]` 判这个格式能不能带 `SHARED_DISPLAYABLE` 建。位没报的格式，这类请求在运行库的校验层按 `E_OUTOFMEMORY`（0x8007000e）拒，建分配的调用到不了本驱动，内核也收不到建分配——开发板实测 `R16G16B16A16_FLOAT` 与 `R10G10B10A2_UNORM` 的可显示纹理（64×64）正是这样失败的（同一探针里 `B8G8R8A8_UNORM` 能建：它是经典翻页格式，运行库对它不查这一位）。参照驱动（NVIDIA 与 Intel，功能等级 11_1 与 10_1 都测了）对规范列出的六个可显示格式都报 API 层的 `D3D11_FORMAT_SUPPORT2_DISPLAYABLE` 位。

本驱动报这一位的格式是规范"必须支持"清单里现在能建的六种：四种 RGB（`B8G8R8A8_UNORM`、`R8G8B8A8_UNORM`、`R16G16B16A16_FLOAT`、`R10G10B10A2_UNORM`）与两种视频格式（`NV12`、`YUY2`）（判定是 `UmdPolicy.h` 的 `DisplayableFormatOk`，`Device.cpp` 的 `CheckFormatSupportCaps` 置位）。后两个换算格式不能扫描，运行库放行后仍按普通共享建（上面的分类），主表面描述回 `NO_SCANOUT`，分配退回普通共享的段 1——与内核降回规则同一个设计。`P010` 与 `AYUV` 不报：`P010` 是 16 位样本、`AYUV` 是打包 4:4:4，内核的"格式可扫描"都不收；报告这一位后运行库放行，而本驱动无法创建可扫描的分配。能扫描但规范没列的 `B8G8R8X8` 与 `_SRGB` 三个同样不报，与参照驱动同口径；它们的可显示分类（能进可显示类）保留，规范外的格式等有应用再用。

### 流程

1. 算 pitch 与 size：AFBC 资源取 panfrost 的布局量（`panfrost_afbc_primary_layout`，见 [AFBC 主表面](../../present/afbc-primary/README.md)）：pitch 是 WSI 行距（超级块列数 × 16 × 每像素字节数；AFBC 主表面只用每像素 4 字节的格式，等于超级块列数 × 64），size 是总长。线性资源一律取 panfrost 的 `panfrost_wddm_shared_linear_layout`（`pan_resource_wddm.c`），调用点交行距对齐值 256：单 mip、单层的 pitch 是一行块的字节数（`util_format_get_stride`）向上取整到 256 B，size 是 pitch × 块行数（`util_format_get_nblocksy`），再作显式布局交 `pan_image_layout_init` 核对；非压缩格式一行块就是一行像素，块压缩格式一行块覆盖 4 个像素行。多 mip、多层取 panfrost 线性隐式布局的总大小，pitch 写第 0 级的行距（64 B 对齐），对齐值不参与。256 是内核显示路径核对扫描缓冲行距的对齐（`driver/dispout_calc.c` 的 `RkgDispCalcPrimaryPitch`）。主仓库与 mesa 共用的契约头 `driver/rk3588gpu_wddm.h` 不导出这个常量：内核的取值定义在 `driver/dispout_calc.c`（`RKG_DISP_PRIMARY_PITCH_ALIGN`）与 `driver/stdalloc.h`（标准分配的 `RKG_STD_PITCH_ALIGN`），mesa 不包含这两个文件；mesa 在两个前端共用的 `src/panfrost/win32_umd_common/pan_wddm_display.h` 定义一处（`PAN_WDDM_DISPLAY_PITCH_ALIGN`），D3D 用户态驱动（`Resource.cpp`）与 D3D12 用户态驱动（`d3d12_present_rules.h`）都引用它，取值与内核的两个常量相同，都是 256。隐式布局是纯函数（`pan_layout.c` / `pan_mod.c` 只看 arch、format、modifier 与尺寸），同一份驱动在两个进程对同一模板计算出的布局逐字节相同，因此打开方能按同一模板重算来核对。
2. 填资源级私有数据 `RKG_SURF_PRIV`（56 B），挂在 `D3DDDICB_ALLOCATE.pPrivateDriverData`：`Magic` 取 `'TKGR'`、`Version` 取 1；`Width`、`Height`、`Pitch` 取模板的宽、高与计算出的 pitch；`Format`、`BindFlags`、`MiscFlags` 取 DDI 原值；`MipLevels`、`ArraySize` 照实写（可以是多级、多层），`SampleCount` 恒 1（DDI 的 0 按单采样算）；`Modifier` 取线性，AFBC 资源取 `0x0800000000000051`。立体主表面在同一份 56 字节私有数据中只改三项：`Flags` bit0、`ArraySize = 2`、4 KiB 对齐的 `RightOffset`；`Resource::stereo_primary` 是建立/打开时写下的显式身份槽，不靠启发式。
3. 填分配级私有数据 `RKG_ALLOC_PRIV2`（48 B），挂在 `D3DDDI_ALLOCATIONINFO2.pPrivateDriverData`：`Size` 取计算出的 size（多 mip、多层与 AFBC = 布局总大小），`Alignment` 为 0（4 KiB）。主表面另置 `F_SCANOUT` 标志，KMD 据此只放可扫描内存段。
4. 调 `pfnAllocateCb` 建分配，`alloc.hResource` 取 `hRTResource.handle`，`alloc.NumAllocations` 为 1（一个资源一个分配）。
5. 把分配句柄经 `winsys_handle` 交给 `resource_from_handle` 导入。私有标志带 `F_NO_CPU_VISIBLE` 或 `F_SCANOUT`（CPU 映射不了，`D3DKMTLock2` 回 `0xC000000D`）时导入模板带 `PIPE_RESOURCE_FLAG_UNMAPPABLE`，驱动据此经暂存资源映射，初始数据、映射与 `UpdateSubresource` 都不在前端另走暂存；打开方按随打开的分配还回的私有标志同样处理。
6. 建好的分配句柄存进资源对象，呈现时当 `hSrcAllocation` 交出去。

### `winsys_handle` 的填法

| 字段 | 创建方 | 打开方 |
|---|---|---|
| `type` | `WINSYS_HANDLE_TYPE_WDDM_ALLOCATION` | 同左 |
| `handle` | `pfnAllocateCb` 返回的 `hAllocation` | 打开侧取得的 `hAllocation` |
| `stride`、`size` | pitch、pitch × 高；AFBC 是 WSI 行距与总长 | 资源级私有数据里的 pitch 与计算出的 size |
| `modifier` | 线性，AFBC 为 `0x0800000000000051` | 资源级私有数据里的值 |
| `wddm_owned` | 1 | 0 |
| `wddm_hrt_resource` | `hRTResource.handle` | `NULL` |

句柄类型与字段定义见 `src/gallium/include/frontend/winsys_handle.h`。

### 失败处理

| 失败点 | 做法 |
|---|---|
| `pfnAllocateCb` 失败或没返回句柄 | 记一行，建资源返回 `E_OUTOFMEMORY` |
| 导入失败 | 按资源发 `Deallocate2` 收掉刚建的分配，再返回 `E_OUTOFMEMORY`。运行时在 `CreateResource` 失败后不调 `DestroyResource`，失败路径要自己清干净 |

## D3D-RES-SHR-OPEN 打开共享资源与校验

### 触发条件

当应用经 `ID3D11Device::OpenSharedResource` 或 `ID3D11Device1::OpenSharedResource1` 打开时，运行时先在它自己进程里打开分配，再调 `OpenResource`，给的是本进程的分配句柄。资源级私有数据带合格描述块时走描述块一路（来源判定见下文"D3D12 建的资源经描述块打开"）；其余走现有的 `RKG_SURF_PRIV` 路径。软件档保持原来的桩行为，返回 `E_OUTOFMEMORY`。

### 流程

1. 核入参四条：`NumAllocations == 1`；`pOpenAllocationInfo2` 非空且 `[0].hAllocation` 非 0；`pPrivateDriverData` 非空；私有数据长度不小于 `sizeof(RKG_SURF_PRIV)`。任一条不成立就拒。
2. 把资源级私有数据按不可信输入核，见下面的表。魔数、版本、mip 与层数的边界、采样数、行距对齐、线性这些规则交给 kmod 的 D3D 打开档核（`pan_wddm_kmod_shared_priv_check_d3d_open`，与按 NT 句柄导入同一份规则的两种口径之一），每项不过 kmod 侧写一行原因；宽高与行距的 DDI 上限（16384、262144）留在前端。AFBC 开关打开时修饰符多收 AFBC 一种：kmod 那一档只认线性，前端把修饰符清零后交给它核其余字段，AFBC 的修饰符、行距与总长由前端自己核（见第 3 步与 [AFBC 主表面](../../present/afbc-primary/README.md)）。
3. 拿分配级 `RKG_ALLOC_PRIV2.Size` 再核一次：线性按 `Pitch × Height` 不得超过分配大小；AFBC 按布局总长（`panfrost_afbc_primary_layout` 重算）核，行距还要等于布局给出的 WSI 行距。这个 `Size` 是 KMD 建分配时核过、并按它定分配大小的。无法获得分配级私有数据时只记一行，不拒——但多 mip、多层的打开必须取得它（第 6 步模板路线的总大小核对要用），无法获得时拒绝。
4. 还原模板：恒 2D、单采样、`PIPE_USAGE_DEFAULT`，mip 与层数照私有数据还原（可以是多级、多层），格式经 `FormatTranslate`，绑定经 `translate_resource_flags`。
5. 格式翻不出来，或屏不支持该格式与绑定：拒。
6. 经 `resource_from_handle` 导入，`wddm_owned` 给 0。多 mip、多层走 panfrost 的模板路线（见"导入的布局"），单 mip、单层照旧走显式布局。`winsys_handle.size` 单 mip、单层给 `Pitch ×` 块行数（与创建方同口径），多 mip、多层给 `RKG_ALLOC_PRIV2.Size`，AFBC 给布局总长；模板路线用它核对"计算出的总大小不超过分配大小"，不符就拒并写对象、模板与两个大小。
7. 资源对象记 `shared = true`、`hRTResource = NULL`、`hAllocation` = 打开侧的句柄；`MipLevels` 与子资源数照私有数据还原。
8. 导入失败时不用额外清理：导入自身已清，kmod 失败不留表项。

以上失败一律返回 `E_OUTOFMEMORY`。

### D3D12 建的资源经描述块打开

来源判定（`SharedDesc.h` 的 `SourceOf`）：资源级私有数据长度不小于 208 字节（56 字节头部加 152 字节第 2 版描述块，描述块只收版本 2）且描述块的魔数是 `'D12S'` 时，描述块优先，头部有效与否都一样，头部只给内核核对分配。这与 D3D12 打开方取同一段：PanVK 导出的单级线性图像同时写有效头部与描述块，两个打开方都按描述块还原出同一个资源。例外是头部有效且标着呈现用途的表面（`BindFlags` 带 `PRESENT`、`MiscFlags` 带 `DISPLAYABLE_SURFACE`，或头部 `flags` 非 0 的立体主表面）：dwm 的交换链缓冲与 D3D12 建的交换链缓冲属于这一类，它们的呈现属性、立体右眼偏移与 AFBC 主表面的核对只记在头部，照旧按 `RKG_SURF_PRIV` 逐字节走原流程。长度不够、魔数不是 `'D12S'` 的私有数据（D3D11 建的共享资源只写 56 字节头部）同样走原流程。

描述块不合格而头部有效时退回头部一路（`SharedDesc.h` 的 `SourceOfOpen`）：`OpenResource` 取得了打开分配的 `RKG_ALLOC_PRIV2.Size`、头部魔数有效时，先按下面第 2～4 步（`PlanOf`）核一次描述块；不合格时写一行 `OpenResource #n: D3D12 shared description not usable: <字段>=<取值> (<原因>) …; the valid RKG_SURF_PRIV head is used`，按头部走原流程。D3D12 用户态驱动给线性与 AFBC 0x51 的颜色纹理写有效头部，`CROSS_API` 另按"布局与共用布局函数逐项相同"判，两者可以一个成立一个不成立；这类分配在描述块优先之前按头部打开，退回头部一路使它不因来源次序改变而变成拒绝。头部魔数无效、或无法获得分配 `Size` 时照旧走描述块一路，由那一路写拒绝原因。

描述块一路的核对次序固定：

1. 打开的分配带分配级 `RKG_ALLOC_PRIV2`；无法获得时拒。
2. 描述块按 `pan_wddm_shared_desc_check` 逐字段核，堆与图像都放得进 `RKG_ALLOC_PRIV2.Size`。布局类别 4（D3D12 之间按同一组建图参数重建的布局，收深度模板、一维、三维与多采样四类形状）在这一步按专门的原因拒绝：字段 `layout_class`、原值 4、原因 `is the D3D12 rebuild layout, only the D3D12 driver opens it`。它排在"修饰符不在可共享布局表内"之前，所以类别 4 的描述块（修饰符可以是表外的 AFBC 16x16 SPARSE、行距为 0）交回的原因说的是类别，不是修饰符。D3D11 本来就不共享这四类形状（见上文"带共享标志的不可共享组合按 DDI 回错"），这条拒绝不改本驱动的行为，只把原因说清楚。
3. D3D11 能不能按描述块打开（`pan_wddm_shared_desc.h` 的 `pan_wddm_shared_desc_d3d11_check`，PanVK 按 D3D11 纹理句柄导入带描述块的资源调同一个函数）：带资源（`HAS_RESOURCE`），资源是二维纹理、单采样、单平面（两平面视频格式走头部的视频路线）；`CROSS_API` 置位，没有这一位表示创建方计算的布局本驱动复现不了。`CROSS_API` 排在资源与形状之后：只有堆、或堆加覆盖整个堆的缓冲（Vulkan 导出的非专用内存）的描述块本来就不置这一位，原因行写"不带资源"或"不是二维纹理"，而不是"布局复现不了"；资源标志不带深度模板、跨适配器与受保护内容。
4. AFBC 一族且绑定带 UAV 时拒，因为 UAV 写进影子副本而打开方读原 BO。
5. 格式能由 `FormatTranslate` 翻译，屏收这个格式与按资源标志换算出的绑定。
6. 绑定与杂项标志按描述块换算；`winsys_handle` 带描述块的行距、大小与修饰符，并交出描述块本身（`wddm_shared_desc`）。

导入用借来的分配，`wddm_owned` 为 0，`hRTResource` 为空；布局由 panfrost 按两个前端共用的 `pan_wddm_shared_layout` 重算（显式行距取描述块的行距，AFBC 按 `strict` 口径落位），再交三个打开方共用的 `pan_wddm_shared_layout_check` 把描述块与重算的布局逐项核对：修饰符、平面数、行距、层距、平面 1 起点、按 4 KiB 取整后的总长（规则见 [D3D12 共享堆与资源的设计](../../../d3d12/sharing/shared-resources/design.md#打开方的核对)）。建成后按 `pan_wddm_shared_layout_compare` 核 panfrost 建出的布局与重算的布局逐级相同（偏移、级大小、行距、面距、层距与总长）。拒绝一律回 `E_OUTOFMEMORY`，写 `OpenResource #n: D3D12 shared description rejected: <字段>=<取值> (<原因>)`，同一"字段\|原因"只写第一次。

驻留分类：打开这一路取得的分配私有标志经 `AllocPrivScanoutOnly` 判定"只能放在光圈段"（可显示与不可 CPU 访问两位都带，或带主扫描位），结果经 `winsys_handle.wddm_scanout_only` 交到 kmod 的驻留管理；D3D11 与 D3D9 的现有打开路径同样填这一项，D3D12 的 `memory_open` 与 PanVK 的 NT 句柄导入没有这一信息，传假。规则见[设备与显存的驻留管理](../../../umd-common/kmod-win/device-memory/design.md)的"导入共享分配的驻留管理"。

### 资源级私有数据的校验

| 字段 | 要求 | 为什么 |
|---|---|---|
| `Magic`、`Version` | 对得上 | 分辨是不是本驱动写的 |
| `MipLevels`、`ArraySize` | 1..15、1..2048（`D3D11_REQ_MIP_LEVELS`、`D3D11_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION`）；NT 导入档（Vulkan、OpenCL）照旧只收 1/1 | 扩展资源共享允许多 mip、多层；上限取 D3D11 的能力值，私有数据是跨进程来的 |
| `SampleCount` | 等于 1 | 多重采样即使 ExtendedResourceSharing = 1 也不能共享 |
| `Width`、`Height` | 1 到 16384 | 宽或高为 0 会触发 `pan_image_layout_init` 的断言，驱动是 debugoptimized 构建，断言开着 |
| `Pitch` | 1 到 262144，且是 64 B 的倍数 | 上限按 16384 像素、16 B/像素算（`RKG_SURF_MAX_PITCH`）；创建方单 mip 给 256 B 对齐、多 mip 给隐式布局第 0 级行距、AFBC 给 WSI 行距（超级块列数 × 16 × 每像素字节数，主表面的每像素 4 字节格式即超级块列数 × 64），都是 64 的倍数 |
| `Modifier` | 线性（0）或 AFBC（`0x0800000000000051`） | 别的 modifier 会采用压缩布局，导入处不核 BO 尺寸；AFBC 的总长与行距由前端按 panfrost 布局重算后核，见 [AFBC 主表面](../../present/afbc-primary/README.md) |

- 单 mip 的 pitch 够不够宽、对齐对不对，线性显式布局还会在 `pan_mod.c` 里再核一次；多 mip、多层走隐式布局，行距不参与。

### 导入的布局

多 mip、多层的 WDDM 分配（`WINSYS_HANDLE_TYPE_WDDM_ALLOCATION`）在 `panfrost_resource_from_handle` 走"按模板算布局"：`nr_slices` 照模板、`array_size` 照模板、不给 `wsi_row_pitch`（隐式布局）。`pan_image_layout_init` 的线性隐式路线逐级算各 mip 的 offset 与 stride，`array_stride` 按 64 B 取整乘层数，总大小再按 4096 取整——这段代码只看 arch、format、modifier 与尺寸，不查硬件状态，因此同一份驱动在两个进程对同一模板计算出的布局逐字节相同。打开方按同一模板重算，核对"计算出的总大小不超过分配大小"，不信任私有数据里的任何一项。

创建方的分配大小也是这么算的（`panfrost_wddm_shared_linear_layout`），因此正常的一对创建、打开两边相等；私有数据被改大、或描述与分配对不上时在打开方拒。单 mip、单层仍走显式布局（行距来自 `winsys_handle`），行为逐位不变。按 NT 句柄导入（`WINSYS_HANDLE_TYPE_WIN32_HANDLE`）在 `pan_resource_ext_mem_win32_check_layers` 已拒多 mip、多层，不会到模板路线。

AFBC 是单 mip、单层，走显式布局：`winsys_handle.stride` 给 WSI 行距、`modifier` 给 AFBC 那一种，`pan_image_layout_init` 的 AFBC 路线按同一组尺寸计算出与创建方逐字节相同的布局；`winsys_handle.size` 给总长，导入处按它核 BO 尺寸。打开方在调导入之前已经用 `panfrost_afbc_primary_layout` 重算过一遍，行距与总长对不上就拒。

### 显式层距的导入

`WINSYS_HANDLE_TYPE_WDDM_ALLOCATION` 且 `winsys_handle.array_stride` 非 0 时，`panfrost_resource_from_handle` 走显式布局：行距、偏移、层距都取自 `winsys_handle`（`explicit_layout` 的 `wsi_row_pitch_B`、`offset_B`、`wsi_array_stride_B`），交给 `pan_image_layout_init` 按它落位。panfrost 的显式布局原本只接单 mip、单层；带显式层距时放开层数，让每层起点等于「偏移 + 层号 × 层距」，二维数组的各层因此在同一份分配里首尾相接。这一路线给视频格式的平面别名用：同一份分配上亮度、色度各导入一个二维或二维数组的 pipe 资源，数组视图要成立就得能指定层距，而不让 panfrost 按 64 B 自己算（层距口径由前端的视频布局决定，见[视频格式 › 设计](../../../video/d3d11-video/formats/design.md)）。

`pan_image_layout_init` 对显式层距做两项核对，任一不满足返回失败：

- 不小于自然层大小：自然层大小即不给层距时它自己按各 mip 逐级字节数求和、再向上取整到 64 B 得到的层距。显式层距小于它，相邻层会重叠。
- 满足层起点对齐：显式层距要向上取整关系落在 `pan_image_slice_align`（64 B）上。首层偏移已按行距要求核过对齐，层距再是 64 B 的倍数，才能保证第 1 层之后的每层起点都对齐。

总大小按「层距 ×（层数 − 1）+ 最后一层的大小」计算。层数为 0，或这个乘积加上最后一层超出 64 位时，`pan_image_layout_init` 返回失败并写一行原因（层数、层距、层大小）；否则回绕后的小总长会通过分配尺寸的核对。

布局库里所有按对齐要求取整的 64 位量（层距、各 mip 的偏移）都按 64 位掩码取整。对齐值是 32 位数时，取整宏的掩码只有低 32 位，4 GiB 及以上的偏移会丢掉高位。

总大小按「(层数 − 1) × 层距 + 最后一层的自然大小」算：最后一层只取它自己占的字节，不含它之后的尾部填充。`panfrost_resource_from_handle` 拿这个总大小核「偏移 + 总大小不超过分配大小」（`winsys_handle.size`，创建方记进 `RKG_ALLOC_PRIV2.Size` 的那份），超出按不可信输入拒，写对象、模板、行距、偏移、层距与两个大小。

`array_stride` 为 0 时不进本路线：单 mip、单层照旧走行距来自 `winsys_handle` 的显式布局，多 mip、多层走上一节的模板路线，两条都逐位不变。

现状：四种视频格式资源的建与打开都按本路线导入平面别名——一次分配、两侧同一布局、销毁的单次释放口径见[视频格式 › 设计](../../../video/d3d11-video/formats/design.md)的"建、毁、共享资源"一节。

## D3D-RES-SHR-SYNC 跨进程同步

### 触发条件

当硬件档、设备没丢、不是不覆盖写、涉及的资源里至少一个是跨进程共享的资源时（判定是 `SharedSync.h` 的 `SharedSyncNeeded`），CPU 访问入口在访问前做一次屏障：`ResourceMap` 与 `UpdateSubresource`，只有这两个入口调用 `SharedSyncBeforeCpuAccess`。`CopyResource`、`CopySubresourceRegion` 与 DXGI `_Blt` 交驱动的 `resource_copy_region` 或 GPU 拷贝，排在上下文时间线上，不做这道屏障。

资源是否跨进程共享由 `SharedSyncCrossProcess` 判，四个输入都取自资源本身：

| 输入 | 取自 | 结论 |
|---|---|---|
| 分配不是前端建或借来的 KMT 分配（`Resource::shared` 为假，含带共享标志而退回设备分配的资源） | `Resource::shared` | 不是：没有可共享的句柄 |
| 打开来的（`OpenResource` 借来） | `Resource::hRTResource` 为 NULL | 是 |
| 建时带 `MISC_SHARED`（0x2）或 `MISC_SHARED_KEYEDMUTEX`（0x100，DDI 枚举的保留位） | `Resource::MiscFlags` | 是 |
| 建时带 `BIND_PRESENT`（0x80，交换链缓冲）；带主表面描述的资源必带这一位 `[SDK: um/d3d10umddi.h:490]` | `Resource::BindFlags` | 是 |
| 其余：本进程自建、不带上述位 | — | 不是 |

不能只看 `Resource::shared`：它表示"分配是 KMT 分配，销毁前要先 flush"（见"释放与归属"一节）。非视频资源只在带共享位、呈现位、主表面描述或打开来时才建 KMT 分配，两种含义重合；视频格式资源一律经 `pfnAllocateCb` 建一份分配，`shared` 恒为真，本进程自建的暂存资源也在内。本进程自建的资源只有本进程的 GPU 工作写它，映射按资源各自的访问记录判忙（panfrost 的映射路径，`DONOTWAIT` 时为 `PIPE_MAP_DONTBLOCK`），不需要等整条上下文。

不做屏障的 KMT 分配资源在入口记一行限频的 `SharedSync skip`，写分配句柄与两组标志（见 [reference.md](reference.md)）。

### 为什么需要屏障

映射与上传是 CPU 访问，不排在上下文上。运行时把"生产者画完"的等待作为 GPU 等待排在消费端的上下文上。同一个上下文里，排在前面的等待没满足时，后面的东西不调度。CPU 路径绕过它，会读到没画完的帧。

### 流程

1. 在本上下文上排一个软件信号包，它排在运行时插入的那条 GPU 等待之后。
2. CPU 等这个点到点（`SharedSyncBeforeCpuAccess`）。信号到点，说明等待已满足，生产者画完并清了缓存。
3. 同步访问不设上限，等到点或设备移除为止：`d3d10umddi.h` 的映射标志只把 `DONOTWAIT` 定为不等待 `[SDK: um/d3d10umddi.h:418-421]`。CPU 等待按 100 ms 分段，每段查询一次设备，设备移除后约 0.1 s 返回 `-ENODEV`（`pan_wddm_fence.c` 的 `fence_wait_event`），停设备时不挂住。
4. 带 `DONOTWAIT` 的映射只等 1 ms。没到点就返回 `DXGI_DDI_ERR_WASSTILLDRAWING`，不给指针、不建 transfer（判定是 `SharedSyncNowaitBusy`）。
5. 能不能访问由 `SharedSyncAccessAllowed` 判：到点、没有上下文时间线（`-ENOSYS`）与屏障本身建不起来时访问；没到点与设备移除时不访问——设备移除交设备丢失检查上报 `D3DDDIERR_DEVICEREMOVED`，`ResourceMap` 不给指针、`UpdateSubresource` 不写。

生产端只做诊断：三个 `pfnPresentCb` 入口在交帧前各调一次 `PresentSyncBeforePresentCb`，抽样记一行"最后一次渲染提交还差几个点"（差值由 `PointsBehind` 算），不等待。

### 并发与加锁

- 屏障排在调用线程自己的上下文上，不加跨进程的锁。互斥由运行时与系统做：驱动不实现 keyed mutex，前端的 `D3DKMT*KeyedMutex` 入口是空实现，返回 `STATUS_NOT_IMPLEMENTED`（`D3DKMT.cpp`）。
- `DONOTWAIT` 排包状态与累计统计（次数、被挡、超时、错误、最长等待）每台设备一份（`State.h` 的 `Device::nowait`、`Device::sync_stats`），随 `CreateDevice` 整块清零、随设备销毁，同一设备上的访问由运行时串行，不加锁；各设备共用的只有日志的限频计数器，原子自增。

## D3D-RES-SHR-OWN 释放与归属

### 归属

共享资源的归属由导入时的 `wddm_owned` 决定：建共享资源的进程给 1，打开方给 0。重复导入同一个分配句柄以首次的归属为准，表项与引用计数在 `pan_kmod.c` 的 `pan_kmod_bo_import_wddm` 里管（持 `dev->handle_to_bo.lock`）。两种归属在最后一次放时各做什么，见[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`）。

kmod 的归属还有一层：同一进程打开自己建的共享资源时，运行时可能回同一个分配句柄，`pan_kmod_bo_import_wddm` 的去重按**首次**的归属把它当自有（销毁句柄是创建方的 `hRTResource`）。因此前端按分配句柄再记一份引用：建资源时登记创建方、打开时登记打开方、销毁时在放引用之前先判定（`SharedDesc.h` 的 `OwnHandles`、`OwnOfOpen`、`OwnReleaseOf`，判据见那里与 [reference.md](reference.md)）：

- 打开时 `OwnOfOpen` 认出"这个句柄是本进程建的"（`OWN_OPEN_SELF`），不把自家分配当成别人的借来分配；
- 销毁时 `OwnReleaseOf` 给出这一次引用怎么落：创建方且本进程再没有别的引用 → `OWN_RELEASE_OWNED`（照现状按 `hRTResource` 发 `Deallocate2`）；创建方但本进程还有打开来的别名活着 → `OWN_RELEASE_DISOWN`（交还归属，最后一次放只 `Unlock2`，不用即将被回收的 `hRTResource` 销毁）；打开来的那份 → `OWN_RELEASE_BORROWED`（只放引用）。

这组判据接在 `Resource.cpp` 的建 / 开 / 毁三处（`CreateSharedResource`、两处 `OpenResource`、`DestroyResource`，表与锁在同一文件）；真正的交接在 kmod：`pan_kmod.c` 每次导入记一次"自有 / 打开来的"（`pan_wddm_kmod_bo_note_import`），`DestroyResource` 末尾那次 `panfrost_wddm_forget_rt_resource` 走到 `pan_wddm_kmod_dev_forget_rt_resource` 时，对两侧都导入过的 BO 交还归属。

### 流程

1. 打开方只用 `Unlock2`，不发 `Deallocate2`：分配与 GPU 地址归运行时和创建方。
2. 销毁共享资源前先 `pipe->flush`：导入 BO 的最后一次放要在 `DestroyResource` 返回前发生，否则 `Deallocate2` 或 `Unlock2` 会打在运行时已回收的句柄上。
3. 借来 BO 的 GPU 地址随运行时关打开侧句柄回收，驱动不显式释放（`pan_wddm_kmod.c` 的 `wddm_bo_free`）。
4. 同一进程打开自己建的分配（运行时回同一个句柄）时，按上面的 `OwnReleaseOf` 落：创建方先销毁而打开来的别名还活着，就交还归属，最后一次放只 `Unlock2`。

## 已知限制

- 同一个进程打开自己建的共享资源、运行时返回同一个分配句柄时，kmod 按首次的归属把它当自有（销毁句柄是创建方的 `hRTResource`）。处置：kmod 每次导入记下"自有 / 打开来的"两侧计数，创建方销毁时 `DestroyResource` 末尾的 `panfrost_wddm_forget_rt_resource` 走到 `pan_wddm_kmod_dev_forget_rt_resource`，对两侧都导入过的 BO 交还归属（改为借来），最后一次放只 `Unlock2`、不发 `Deallocate2`；前端同一份引用表（`SharedDesc.h` 的 `OwnHandles`）在 `DestroyResource` 里给出这一档（`OWNED` / `DISOWN` / `BORROWED`）并写一行。打开方先销毁的次序不变：创建方那次放按 `hRTResource` 销毁恰好一次。两个次序的单测见 [testing.md](testing.md) 的 kmod 第 11 组。
- 带 `DONOTWAIT` 的映射在屏障没立即满足时返回"还在画"，但 panfrost 的映射本身不保证下一次轮询就能映出来。
- 跨进程共享资源的 `DONOTWAIT` 映射不是每次轮询都排新的信号包：没到点的包留着复用（`SharedSync.h` 的 `NowaitBarrier` / `NowaitPoll`，每台设备一份，状态是 `State.h` 的 `Device::nowait`）。包排进队列时落在当时在途的那几批之后，之后新交的作业排在它后面；本上下文的时间线栅栏走过排队时的提交点，就说明排在那次包之前的队列项（含运行时 / OS 为共享表面插的 GPU 等待）都已执行、包本身是纯信号，随即按"到点"放行，不再等本上下文的其余作业。没有未到点的包、或包排进 32 ms 后仍未到点（`SHARED_SYNC_NOWAIT_REISSUE_NS`，兜"包丢了 / 栅栏不走"）才补排一个，包数以重排窗口为界、不再随轮询次数增长。判据与取舍：到点按本上下文的时间线栅栏判（前端读不到屏障 fence 的值，`pan_wddm_sync.h` 的口只给 QUERY / BARRIER / WAIT_IDLE），栅栏走过排队时的提交点就说明排在这个包之前的队列项都执行了，队列走到这个包只剩一次纯信号；包之后新交的作业不在它的保证内——这正是与改前"每次排新包、永远等不到"的取舍（改前覆盖新交的作业，但上下文忙时一次也放不了行）。包到点的状态每台设备各存一份（`Device::nowait`，随设备建立与销毁，不跨设备共用），屏障本身就是设备上下文级的。同步映射（不带 `DONOTWAIT`）照旧等到点或设备移除。
- 退回设备分配的资源无法获得共享句柄，跨进程共享对这些组合不成立。带共享标志的不可共享组合直接交 `E_OUTOFMEMORY`，退回只剩非二维、形状越界、软件档与回调缺失。
- 多 mip、多层的共享资源换着版本的开：旧驱动（不收多 mip、多层的版本）按打开方会拒（要求 1/1/1），新建多开旧在打开一步 `E_OUTOFMEMORY`。两个进程用同一份驱动是正常形态。

## 依赖的原因

- 四个微模块围绕同一个分配与同一份资源级私有数据分工，彼此之间不算依赖。
- 打开方要从资源级私有数据还原一份可用的资源，格式经 `FormatTranslate`，翻不出格式或屏不支持该格式与绑定就拒绝打开。因此本模块依赖[格式能力](../formats/README.md)（`D3D-RES-FMT`）：打开方用它的 `FormatTranslate` 还原 `pipe_format`，用它的能力判定确认屏支持该格式与绑定。
- CPU 访问前的屏障要在本上下文上排一个软件信号包，再等它到点，`DONOTWAIT` 的 1 ms 判定与设备移除的返回都取这次等待的结果。因此本模块依赖[同步](../../../umd-common/kmod-win/sync/README.md)（`UMC-KMOD-SYNC`）：屏障使用它的上下文时间线屏障与监视栅栏的 CPU 等待。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 共享、呈现与主表面资源由前端自己 `pfnAllocateCb` 建分配 | 运行时要在 `hRTResource` 上取得 KMT 分配句柄；设备分配的资源没有句柄，呈现交不出去 | 交给运行时按设备分配建 | `Resource.cpp` 的 `CreateSharedResource` |
| 共享与主表面分配的分类只有一个纯函数、没有开关 | 系统的规则只有一条（带非间接主表面描述即置 `Primary`，私有标志按共享与格式查表），逐次上板加的建法档位与 `Primary` 开关只能复现已知被拒的建法 | 保留 `RK_UMD_SHARED_DISPLAYABLE` 的三档与 `RK_UMD_DISPLAYABLE_PRIMARY` | `UmdPolicy.h` 的 `SharedAllocPlanFor`；[参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdDevice.cpp:259-260] |
| 线性资源单 mip、单层的 pitch 是一行块的字节数按 256 B 对齐、行数按块行；可显示资源资格成立时按 AFBC 建 | 与 KMD 标准分配同口径，内核显示路径按这个对齐核对扫描缓冲的行距（`driver/dispout_calc.c` 的 `RkgDispCalcPrimaryPitch`）；块压缩格式按块行算，行距与行数不多算 4 倍；AFBC 的行距与总长取 panfrost 的布局函数 | 前端自己按"宽 × 块字节、乘像素高"算；让 panfrost 自己选布局（64 B 对齐，与扫描行距不符） | `pan_resource_wddm.c` 的 `panfrost_wddm_shared_linear_layout`、`pan_resource_layout.h` 的 `pan_wddm_shared_linear_pitch`；[AFBC 主表面](../../present/afbc-primary/README.md) |
| 两级私有数据：资源级给打开方还原描述，分配级给 KMD 核大小 | 当打开方只取得分配句柄时，它无法还原维度、格式与绑定；分配级那一份是 KMD 唯一接受的。因此资源级挂 `D3DDDICB_ALLOCATE`，分配级挂 `D3DDDI_ALLOCATIONINFO2`。 | 只挂分配级 | `driver/rk3588gpu_wddm.h` 的 `RKG_SURF_PRIV` 与 `RKG_ALLOC_PRIV2` |
| 条件不满足时退回设备分配 | 显式布局支持不了这些组合；退回保住资源本身可用 | 拒绝建资源 | `Resource.cpp` 的 `CreateResource` |
| 打开方把资源级私有数据当不可信输入，逐字段核 | 任何能建共享资源的进程都能写这份数据。只核魔数与版本时，越界的宽高与 pitch 会触发布局的断言或绕过 BO 尺寸检查 | 只核魔数与版本 | `Resource.cpp` 的 `OpenResource` |
| 只收线性与 AFBC 两种 modifier | 别的 modifier 会采用压缩布局，而导入处不核 BO 尺寸；AFBC 的总长与行距由前端按 panfrost 布局重算后核 | 收压缩布局再核尺寸 | `Resource.cpp` 的 `OpenResource`；[AFBC 主表面](../../present/afbc-primary/README.md) |
| AFBC 的修饰符与总长由前端核，kmod 的 D3D 打开档只核其余字段 | kmod 那一档只认线性修饰符，修饰符核对与 NT 导入档共用；前端已经有同一份 panfrost 布局函数，重算行距与总长后能核完 AFBC 特有的两项。因此前端把修饰符清零后交给 kmod，kmod 继续核魔数、版本、mip/层数、采样与行距对齐 | 改 kmod 的 D3D 打开档收 AFBC | `Resource.cpp` 的 `OpenResource`；`pan_wddm_kmod.c` 的 `wddm_shared_priv_check` |
| 借来的分配只 `Unlock2` | 分配与 GPU 地址归运行时和创建方；自己释放会让未完成的访问落到未映射页 | 自己 `Deallocate2` 或自己释放地址 | `pan_wddm_kmod.c` 的 `wddm_bo_free` |
| D3D12 建的资源按描述块打开 | 头部全 0 时 `RKG_SURF_PRIV` 还原不出多 mip、多层与 u-interleaved 布局；描述块记了堆、资源与布局，两个前端共用同一份布局函数 | 只按头部推断，或拒绝打开 | `SharedDesc.h` 的 `PlanOf`；[共享堆与资源](../../../d3d12/sharing/shared-resources/design.md) |
| "只能放在光圈段"按分配私有标志判定，不按 `NO_MMAP` 推断 | `NO_MMAP` 只表示 CPU 映射不了；单独带 `NO_CPU_VISIBLE` 的 D3D12 分配可放光圈段（段 1），应按显存压力取宽限期 | 按 `NO_MMAP` 推断 | `UmdPolicy.h` 的 `AllocPrivScanoutOnly`；[设备与显存的驻留管理](../../../umd-common/kmod-win/device-memory/design.md) |
| 销毁共享资源前先 `pipe->flush` | 运行时在 `DestroyResource` 返回后回收资源句柄；最后一次放必须在返回前发生 | 不 flush | `Resource.cpp` 的 `DestroyResource` |
| CPU 访问跨进程共享资源前做上下文时间线屏障 | 运行时的等待排在消费端上下文上；信号包排在它后面，到点即生产者的帧已画完 | 把拷贝改成 GPU blit；在生产端 CPU 等 | `SharedSync.h`；开发板实测 |
| 要不要屏障按资源实际的共享属性判（打开来的，或建时带 `MISC_SHARED`、`MISC_SHARED_KEYEDMUTEX`、`BIND_PRESENT`），不按 `Resource::shared` | `Resource::shared` 还表示"KMT 分配、销毁前要 flush"，视频格式资源恒为真；本进程自建的资源只有本进程的 GPU 工作写它，按资源的访问记录判忙即可。屏障要等整条上下文：开发板实测投屏宿主进程映射本进程建的 NV12 暂存资源（1920x1080、`BindFlags` 0、`MiscFlags` 0），上下文始终有 4 批在途，`DONOTWAIT` 的 1 ms 屏障 2048 次全部超时，投屏只出第一帧 | 按 `Resource::shared` 判（视频格式的暂存资源也做屏障）；视频格式资源的 `shared` 改为按共享位置（销毁前的 flush 会随之丢掉） | `SharedSync.h` 的 `SharedSyncCrossProcess`；`[SDK: um/d3d10umddi.h:375、384、490]`；开发板实测 |
| 屏障用上下文自己的 fence | 同进程别的上下文也在推 VM 时间线，借它的点会乱序 | 借 VM 时间线 | `SharedSync.cpp` 的 `SharedSyncBeforeCpuAccess` |
| 同步访问的屏障等到点或设备移除，不设超时 | 同步映射的语义是阻塞，直到可以访问或设备移除；固定超时后继续读写会读到生产者没画完的帧。CPU 等待分段查询设备，停设备时约 0.1 s 返回 | 250 ms 后继续读写（只计数） | `SharedSync.cpp` 的 `SharedSyncBeforeCpuAccess`；`[SDK: um/d3d10umddi.h:418-421]` |
| 生产端只记诊断 | 修法在消费端；生产端不插等待，交出后的同步由运行时排在消费端上下文上 | 在生产端 CPU 等本设备已提交的工作 | `SharedSync.cpp` 的 `PresentSyncBeforePresentCb` |
| `DONOTWAIT` 轮询复用未到点的信号包，不每次轮询都排新的 | 包排进队列时落在当时在途的那几批之后，之后新交的作业排在它后面；本上下文的时间线栅栏走过排队时的提交点就说明包之前的队列项都执行了。每次排新包则永远落在"当前"在途作业之后，上下文一直有作业在途时 1 ms 内轮不到（活锁） | 每次轮询排新包（改前）；只等运行时插的那条等待（前端拿不到那条等待的句柄，`pan_wddm_sync.h` 只有 QUERY / BARRIER / WAIT_IDLE） | `SharedSync.h` 的 `NowaitPoll`；单测 `SharedSync_test.cpp` 第 9 组（假 KMT 队列：每 0.5 ms 一批、每批 2 ms，改前 200 次轮询 200 个包 0 次放行，改后 1 个包、3 次轮询内放行） |
| 同一进程打开自己建的共享资源按分配句柄记引用、打开时认自有；归属交还由 kmod 按两侧导入计数做 | kmod 的去重以首次归属为准，打开自己建的分配会命中自有那一块 BO；创建方先销毁时最后一次放落在打开方手上，不能再拿即将回收的 `hRTResource` 发 `Deallocate2`。两侧计数只有 kmod 知道（命中加引用那一步在 `pan_kmod.c`），所以交还归属放在 kmod：前端那次 `forget` 里判"两侧都导入过"就改为借来 | 只看 `wddm_owned`（打开方一律 0）；改 kmod 的去重口径（同一句柄两种归属由调用方错，改它会把另一台进程的正常打开一起动到）；只在监听侧判断（借来那一档连创建方先销毁也覆盖不到） | `SharedDesc.h` 的 `OwnHandles` / `OwnOfOpen` / `OwnReleaseOf`；`pan_kmod.c` 的 `bo_import_wddm_locked` 与 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_note_import`、`pan_wddm_kmod_dev_forget_rt_resource`；单测 `SharedDesc_test.cpp` 的"同进程共享分配句柄"一组与 `pan_wddm_kmod_bo_import_test.c` 第 11 组 |
| 共享路径的日志全部限频 | dwm 两分钟建 / 毁约 5.1 万次 1920x1080 B8G8R8A8 共享面（`MiscFlags` 0x2、`BindFlags` 0xa8），全写会淹掉别的行 | 每次成功都写一行 | 开发板实测 |
| 多 mip、多层的布局由 panfrost 的线性隐式路线按模板算，创建方与打开方各算一遍、打开方核总大小 | `pan_layout.c` / `pan_mod.c` 的隐式路线是纯函数（只看 arch、format、modifier 与尺寸），两进程逐字节一致；显式布局只支持单 mip、单层 | 把模板布局的级别 offset 记进私有数据，打开方按原样使用（私有数据跨进程，不可信） | `pan_resource_wddm.c` 的 `panfrost_wddm_shared_linear_layout` 与 `pan_resource.c` 的 `panfrost_resource_from_handle`（WDDM 钩子在 `pan_resource_wddm.c`） |
| 单 mip 与多 mip 都调同一个布局函数，单 mip 的对齐值经参数交 | 一个模块只有一套布局算法；非压缩格式的 dwm、主表面、交换链缓冲的分配逐字节与 256 B 对齐 pitch × 高相同 | 前端单 mip 另写公式 | `Resource.cpp` 的 `CreateSharedResource`、`OpenResource` |
| kmod 的私有数据核对分 NT 导入与 D3D 打开两档：NT 导入照旧只收单 mip、单层 | Vulkan 与 OpenCL 的导入只支持单 mip、单层的线性二维纹理，多 mip 的描述在那边解不了 | 一套口径收到多 mip（导入方按单 mip 解释会读错位置） | `pan_wddm_kmod.c` 的 `wddm_shared_priv_check` 与 `pan_wddm_kmod_shared_priv_check_d3d_open` |
| 多 mip、多层的打开必须能取得分配级 `RKG_ALLOC_PRIV2`，取不到就拒绝 | 模板路线要用它核对总大小，无法核对时放行等于越过尺寸核对；板上 dwm 的打开都带这份数据 | 沿用单 mip 的"只记一行不拒"（多 mip 的总大小核对会整个落空） | `Resource.cpp` 的 `OpenResource` |
| 带共享标志的不可共享组合交 `E_OUTOFMEMORY`，不再退回设备分配（交 `DXGI_DDI_ERR_UNSUPPORTED` 时开发板上设备被移除） | 运行时允许这些组合建资源，退回就给应用"建成了、取不到句柄"的错位答复；回错并写出原因便于一轮日志直接定位根因 | 继续退回设备分配（探针 `-sharex` 的 `sharex_reject_*` 会整条链全通，分不出驱动做不做得到） | `UmdPolicy.h` 的 `SharedRejectFor`；`Resource.cpp` 的 `CreateResource`、`CreateResource11` |

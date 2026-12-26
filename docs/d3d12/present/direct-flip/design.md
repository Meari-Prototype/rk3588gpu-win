# 直接翻转与多平面能力的设计

本文件写多平面叠加的三个入口：查询哪个内核入口、适配器与显示源怎么取、平面数怎么折、取不到内核回答时怎么报、组能力与颜色空间核对回答什么；以及交换链缓冲的计划能不能作直接翻转的候选、候选的三项条件与三处规则的对应。dwm 的直接翻转询问与内核的段选择、翻页核对见 [platform.md](platform.md)。

## 概述

叠加窗口怎么排、每源能放几个平面都由内核决定（[多平面叠加](../../../display/mpo/README.md)）。本模块不做第二套答案：能力与颜色空间的回答都按内核的答案转，内核没有回答时报 0 个平面并在日志里写原因。三个入口占 DXGI 1.4 与 1.6.1 表的槽 11、12、19；`pfnCheckMultiplaneOverlaySupport` 只在 DXGI 1.2 表上，1.3 表起那一槽改成保留项，因此本驱动要填的两版表里没有逐平面核对这一项。

## 多平面能力

### 三个入口

| 入口 | 表槽 | 本模块的回答 |
|---|---|---|
| `pfnGetMultiplaneOverlayCaps` | 11 | 查询内核 `D3DKMTGetMultiPlaneOverlayCaps`，把两个平面数折成 `MaxPlanes` 与能力组数 |
| `pfnGetMultiplaneOverlayGroupCaps` | 12 | 与能力查询同一次内核查询，组 0 填平面数、两个倍率与换算后的能力位 |
| `pfnCheckMultiplaneOverlayColorSpaceSupport` | 19 | `Supported=FALSE` 并写原因 |

入参是 `hDevice`、`VidPnSourceId` 与一个出参结构（[SDK: um/dxgiddi.h:432-448]、[:541-548]）。能力与组能力从 `hDevice` 取设备对象，只用它的后端表找显示适配器；答案只与显示源、内核的开关与硬件有关。颜色空间核对不解引用设备对象。

### 适配器与显示源

D3D12 的适配器入口没有适配器 LUID：`D3D12DDIARG_OPENADAPTER` 只有运行时的适配器句柄、回调表与函数表（[SDK: um/d3d12umddi.h:2686-2692]），本驱动的适配器对象里记的也是这两样，没有 LUID，也没有 KMT 句柄。要查询的适配器由设备后端表的 `display_adapter` 一项给出，它转给 kmod 的 `pan_wddm_kmod_find_display_adapter`；D3D 用户态驱动的多平面入口用同一个（[用户态叠加呈现](../../../d3d-umd/present/mpo-present/design.md)）：

1. kmod 枚举适配器（`D3DKMTEnumAdapters3`，缺这个导出时 `D3DKMTEnumAdapters2`），逐台按 LUID 打开，先查 `KMTQAITYPE_ADAPTERTYPE`，再查私有应答头 `'QKGR'`，识别是不是本驱动的适配器。识别与 Vulkan 驱动认适配器是同一段（[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)）。
2. 取第一台识别为本驱动（渲染侧或显示适配器一侧）且 `NumOfSources` 大于 0 的适配器（[SDK: shared/d3dkmthk.h:2505-2511]）。虚拟显示器的宿主适配器（`IndirectDisplayDevice=1`）与基本显示适配器即使带显示源也不取：取了就会查询别的适配器的能力。来宾把一块 GPU 报成两条适配器时，显示源在显示适配器一侧。
3. 枚举给出的与按 LUID 打开的句柄在 kmod 返回前都已关闭；本模块再用 `D3DKMTOpenAdapterFromLuid` 按这个 LUID 开一次适配器，查询完立刻 `D3DKMTCloseAdapter`。不缓存句柄：适配器重启后旧句柄会失效。

- 源号先按这台适配器的 `NumOfSources` 核对：源号从 0 起，越界（含未初始化的 `D3DDDI_ID_UNINITIALIZED`）时直接报 0 个平面并写原因，不交给内核。内核按显示源找口，越界的源号只会回一个错码，写不出是哪个字段不对。
- 找不到本驱动带显示源的适配器时报 0 个平面并写原因；kmod 的日志写出每台适配器的识别结论。

### 内核入口的取法

打开、关闭适配器与能力查询三个 D3DKMT 入口按名字从 gdi32 取、不静态链接（`D3DKMTOpenAdapterFromLuid`、`D3DKMTCloseAdapter`、`D3DKMTGetMultiPlaneOverlayCaps`）。原因与 D3D 用户态驱动相同：没有这些导出的系统也要能退回"0 个平面"，静态引用会在缺导出时加载失败。进程内第一次需要时取一次，缺哪个导出就写哪个名字，此后不再取。

### 平面数怎么折

内核的 `D3DKMT_GET_MULTIPLANE_OVERLAY_CAPS` 有五个出参：`MaxPlanes`、`MaxRGBPlanes`、`MaxYUVPlanes`、`OverlayCaps` 与两个倍率（[SDK: shared/d3dkmthk.h:1358-1368]）。

| 条件 | `MaxPlanes` | `NumCapabilityGroups` |
|---|---|---|
| 内核调用未成功（NTSTATUS 非 0） | 0 | 0 |
| 内核返回的 `MaxPlanes` 或 `MaxRGBPlanes` 为 0 | 0 | 0 |
| 其余 | `min(MaxPlanes, MaxRGBPlanes)`，超过 8 截到 8 | 1 |

- 8 是内核的平面上限 `D3DKMT_MAX_MULTIPLANE_OVERLAY_PLANES`（[SDK: shared/d3dkmthk.h:976]）。
- 取两者的小值：内核的 `MaxPlanes` 含 YUV 平面，本驱动只做 RGB，照 `MaxPlanes` 原样报会让系统按做不了的 YUV 平面来查询。折算是与 D3D 用户态驱动共用的 `pan_wddm_mpo_caps_for`（mesa 的 `src/panfrost/win32_umd_common/pan_wddm_display.h`）。
- 能力组报 1 组（只有 RGB 一类），组 0 的回答见下一节。
- 开发板实测：注册表 `Parameters` 下没有 `Mpo`，即缺省 1，内核按每口的层池报告平面数，最多 3 个（含桌面）；`Mpo` 为 0 时每源 1 个平面。档位表见[多平面叠加 › 开关与档位](../../../display/mpo/README.md#开关与档位)。本模块照内核的答案转，不按开关另算。

### 组能力

组能力与能力查询经同一个函数做同一次内核查询（取适配器、核源号、打开、查询、关闭），再按共用的 `pan_wddm_mpo_group_caps_for` 填 `DXGI_DDI_MULTIPLANE_OVERLAY_GROUP_CAPS`（[SDK: um/dxgiddi.h:340-347]）：

| 字段 | 组 0 的取值 |
|---|---|
| `NumPlanes` | 与能力查询的 `MaxPlanes` 相同 |
| `MaxStretchFactor`、`MaxShrinkFactor` | 内核的原值 |
| `OverlayCaps` | 内核 `D3DKMT_MULTIPLANE_OVERLAY_CAPS` 的位逐个换成 `DXGI_DDI_MULTIPLANE_OVERLAY_FEATURE_CAPS` 的同义位，再加 `RGB`（0x20） |
| `StereoCaps` | 0：内核与本驱动都不做立体叠加 |

能力位的换算（[SDK: shared/d3dkmthk.h:1339-1361]、[SDK: um/dxgiddi.h:312-329]）：

| 内核的位 | DXGI 的位 |
|---|---|
| `Rotation`（0x1） | `ROTATION`（0x200） |
| `RotationWithoutIndependentFlip`（0x2） | `ROTATION_WITHOUT_INDEPENDENT_FLIP`（0x1） |
| `VerticalFlip`（0x4） | `VERTICAL_FLIP`（0x2） |
| `HorizontalFlip`（0x8） | `HORIZONTAL_FLIP`（0x4） |
| `BilinearFilter`（0x40） | `BILINEAR_FILTER`（0x80） |
| `HighFilter`（0x80） | `HIGH_FILTER`（0x100） |
| `Shared`（0x100） | `SHARED`（0x1000） |
| `Immediate`（0x200） | `IMMEDIATE`（0x2000） |
| `Plane0ForVirtualModeOnly`（0x400） | `PLANE0_FOR_VIRTUAL_MODE_ONLY`（0x4000） |
| `StretchRGB`（0x10）、`StretchYUV`（0x20）、`Version3DDISupport`（0x800） | 不进：DXGI 一侧能否拉伸由两个倍率表达，接口版本不是平面能力 |

内核按文档报 0x54（垂直翻转、拉伸 RGB、双线性滤波）时，组 0 的 `OverlayCaps` 是 0xA2。组号不是 0、或能力查询会报 0 个能力组（内核查询失败或平面数为 0）时，五个字段都写 0 并写一行原因。

### 取不到内核回答

任何一种取不到的情形都报 0 个平面与 0 个能力组、返回 `S_OK`（0 个平面也是成功的回答），并写一行原因：

| 情形 | 日志写出的字段 |
|---|---|
| gdi32 缺导出 | 缺的导出名、gdi32 是否加载、`VidPnSourceId`、`hDevice`；`nt=0x00000000, no kernel call` |
| 设备没有后端表的 `display_adapter` 一项 | `hDevice`、`VidPnSourceId`；`no kernel call` |
| 找不到本驱动带显示源的适配器 | `display_adapter` 的返回码、`VidPnSourceId`、`hDevice`；每台适配器的识别结论在 kmod 的日志行里 |
| 源号越界 | `VidPnSourceId` 的取值与范围、适配器的显示源个数、`hDevice`；`nt=0x00000000, no kernel call` |
| 打开适配器失败 | `D3DKMTOpenAdapterFromLuid`、NTSTATUS、LUID、`VidPnSourceId`、`hDevice` |
| 内核查询失败 | `D3DKMTGetMultiPlaneOverlayCaps`、NTSTATUS、适配器句柄、`VidPnSourceId`、`hDevice` |

能力与组能力两个入口各自的同一原因只写第一次，之后只计数。回答成功时前 8 次写出内核的出参与折出的字段。

### 颜色空间核对

1.4 表的槽 19。内核的叠加路径没有颜色空间查询，本驱动也没有颜色空间转换，因此 `Supported` 恒写 `FALSE`，入口返回 `S_OK`。原因行写出格式与颜色空间的取值、显示源与设备句柄：`DXGI_COLOR_SPACE_TYPE` 的每个取值（含保留值 4 与 `DXGI_COLOR_SPACE_CUSTOM`）都按不支持回答（[SDK: shared/dxgicommon.h:27-54]）。

### 格式能力位

`pfnCheckFormatSupport` 对 `B8G8R8A8`、`B8G8R8X8`、`R8G8B8A8` 三族的九个成员（`TYPELESS`、`UNORM` 与 `_SRGB`）报 `MULTIPLANE_OVERLAY`，与 D3D 用户态驱动共用 `pan_wddm_display.h` 的 `pan_wddm_mpo_overlay_format` 一张表。这一位与 `DISPLAY` 各自独立：`B8G8R8X8_UNORM` 报 `MULTIPLANE_OVERLAY` 而不报 `DISPLAY`，`R10G10B10A2_UNORM` 报 `DISPLAY` 而不报 `MULTIPLANE_OVERLAY`。这一位只说格式本身，能不能叠由能力与颜色空间核对的回答决定；YUV 平面暂缓，因此只报 RGB 三族。

## 直接翻转的候选

直接翻转指 dwm 不合成，直接把应用交换链的缓冲送交显示控制器扫描。能不能翻过去由三处决定：dwm 询问它的 D3D 用户态驱动（按打开缓冲时还原的私有数据回答）、内核按分配私有标志与格式选段、内核在翻页时按分配记录核对（[platform.md](platform.md)）。D3D12 一侧能保证的只有计划本身。纯函数 `d3d12_displayable_direct_flip_class` 回答"这份计划交给 dwm 的询问时能不能通过、内核会不会把它放进光圈段"，结论与不合格的第一项写进 `displayable resource:` 行。

询问与能扫描的格式只有一份规则，在 mesa 的 `src/panfrost/win32_umd_common/pan_wddm_display.h`：D3D 用户态驱动回答 dwm 的 `CheckDirectFlipSupportFor` 调 `pan_wddm_dflip_check`，D3D12 的候选判定也调它。能扫描的格式按内核显示一侧的段选择：可显示分配的换算格式是 `A8R8G8B8`（21）、`X8R8G8B8`（22）、`A8B8G8R8`（32）时线性与 AFBC 都放进光圈段，`A2B10G10R10`（31）只在 AFBC 时放进光圈段，其余降回普通共享段（`driver/dispout_calc.c` 的 `RkgDispSegFormatScannable`）。

### 三项条件

次序固定，第一条不合格的条件就是写出的原因。

| 次序 | 条件 | 判法 | 不合格的原因串 |
|---|---|---|---|
| 1 | 计划本身是可显示计划 | `plan->displayable` | `the plan is not a displayable plan` |
| 2 | dwm 的询问对这份缓冲回 `TRUE` | `pan_wddm_dflip_check`，两方都取 `d3d12_displayable_dflip_resource`（dwm 打开后看到的格式、宽高、行距与修饰符） | 询问的原因串，例如 `format is not scannable with this layout (10-bit needs AFBC)` |
| 3 | 分配私有标志是 0x21 | `F_DISPLAYABLE | F_NO_CPU_VISIBLE` 两位都在 | `the allocation private flags are not 0x21 (F_DISPLAYABLE | F_NO_CPU_VISIBLE)` |
| 4 | 表面描述过内核的校验 | `RkgSurfValidate(&plan->surface, plan->size, …)` | 它回的原因串，例如 `pitch is not Wb x 64 for AFBC` |

- 第 2 条用同一份缓冲作两方：dwm 自己的缓冲与应用的缓冲同尺寸、同格式、同布局时询问回 `TRUE`，这一条回答的是格式与布局本身够不够格。dwm 的缓冲布局不同（例如 dwm 线性、应用 AFBC）时，真实的询问在修饰符一项回 `FALSE`。为使两份同布局，计划的 AFBC 与否按内核对 AFBC 主表面的回答定，与 dwm 的 D3D 用户态驱动建主表面同一条规则：内核报某个口的桌面窗口不是 Cluster 窗口时两边都按线性建（[可显示资源](../displayable/design.md) 的"布局类别"）。
- 候选只说明计划够格。dwm 固定缓冲作直接翻转或叠加平面还要求分配带 `Flags.Primary`，缺省档置这一位，`seg2` 与 `plain` 档不置（[platform.md](platform.md) 的"查证结论"）。
- 四种可显示格式的结论：`B8G8R8A8` 族与 `R8G8B8A8` 族线性、AFBC 都是候选；`R10G10B10A2_UNORM` 按 AFBC 建时是候选，按线性建（`linear` 档、带 `UNORDERED_ACCESS`）时不是；`R16G16B16A16_FLOAT` 两种布局都不是。
- 第 3 条是内核选段的依据：0x21 时分配按可显示候选交光圈段（段 1），就绪后驻留即获得光圈映射，dwm 固定直接翻转缓冲时才有可扫描的位置。`plain` 档的私有标志是 0，停在这一条（退役前板上实测 0x20 单独写时 `pfnAllocateCb` 返回 `0x80070057`，见[可显示资源](../displayable/design.md)）。
- 第 4 条把修饰符与行距按内核核对分配的口径再核一遍：AFBC 的行距必须是 ⌈宽 ÷ 16⌉ × 64，线性必须装得下一行且放得进分配。计划得出时已核过一次，这里再用同一份函数复核，单测构造的计划也能被挡下。
- 10 位 AFBC 是候选，但翻页时内核还要它落在 Cluster 窗口上（AFBC 解码器只在 Cluster 窗口里），窗口由内核选；不在 Cluster 窗口时内核降级并写原因（[直接翻转的段选择](../../../display/present/independent-flip/design.md)）。

### 结论的写法

`displayable resource:` 行的末尾写 `direct flip=<类别>`，不合格时括号里写出第一项不合格的字段：

```
displayable resource: … mode=primary, direct flip=displayable allocation
displayable resource: … mode=plain, direct flip=other (the allocation private flags are not 0x21 (F_DISPLAYABLE | F_NO_CPU_VISIBLE))
```

类别的名字与内核的翻页分类相同（`RkgDispCalcFlipClassName`）：`displayable allocation` 是内核分类里的可显示分配，`other` 是其它分配。开发板判读 `-dflip` 有没有进入直接翻转时，先看这一行给出的候选，再看 dwm 的询问行与内核的段（[testing.md](testing.md)）。候选成立而 dwm 的询问回 `FALSE` 时，原因只能是两份缓冲不同（尺寸、修饰符、行距），不会是格式。

## 日志

| 入口 | 行 | 时机 |
|---|---|---|
| `pfnGetMultiplaneOverlayCaps` | `pfnGetMultiplaneOverlayCaps: kernel max_planes=<u> max_rgb=<u> max_yuv=<u> overlay_caps=0x<x> stretch=<g> shrink=<g> -> MaxPlanes=<u> NumCapabilityGroups=<u> adapter sources=<u> VidPnSourceId=<u> hDevice=<p> (nt=0x<x>)` | 前 8 次回答成功时 |
| `pfnGetMultiplaneOverlayCaps` | `pfnGetMultiplaneOverlayCaps: reporting 0 planes: <原因> (nt=0x<x> …)` | 每种取不到的情形每台进程第一次 |
| `pfnGetMultiplaneOverlayGroupCaps` | `pfnGetMultiplaneOverlayGroupCaps: kernel overlay_caps=0x<x> stretch=<g> shrink=<g> -> GroupIndex=<u> NumPlanes=<u> OverlayCaps=0x<x> StereoCaps=0x<x> VidPnSourceId=<u> hDevice=<p>` | 前 8 次回答成功时 |
| `pfnGetMultiplaneOverlayGroupCaps` | 内核查询的各种情形同能力查询（`reporting 0 planes: <原因>`）；另有 `0 planes: GroupIndex=<u> (field GroupIndex) is not below NumCapabilityGroups=1 …` 与 `0 planes: the kernel reports max_planes=<u> max_rgb=<u>, so there is no capability group …` | 每种原因每台进程第一次 |
| kmod | `pan_wddm_kmod: display adapter is adapter[<i>] of <n>, luid=<hi>:<lo> (<ours 或 display-only>), NumOfSources=<u>`；找不到时 `pan_wddm_kmod: no display adapter of this driver: none of <n> adapter(s) is ours (render side or display-only side) with NumOfSources > 0; seen: adapter[<i>] luid=<hi>:<lo> type=0x<x> <识别结论> NumOfSources=<u>; …`，`seen:` 之后逐台写看过的适配器 | 每台进程第一次 |
| `pfnCheckMultiplaneOverlayColorSpaceSupport` | `pfnCheckMultiplaneOverlayColorSpaceSupport: unsupported: Format=<u> ColorSpace=<u> (field ColorSpace): … Supported is written FALSE (VidPnSourceId=<u> hDevice=<p>)` | 每台进程第一次调用 |
| 可显示资源的建成行 | `displayable resource:` 行的末尾写 `direct flip=displayable allocation`，不合格时 `<类别>` 为 `other` 并在括号里写第一项不合格的条件 | 每建出一个可显示资源一次 |

候选的结论不另起一行：它与同一份计划的格式、布局、行距、私有标志与分配句柄写在同一行，开发板上看一行就能判这份缓冲能不能作候选。这一行的其余字段见[可显示资源](../displayable/reference.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 能力与颜色空间按内核回答 | 叠加窗口的布局与开关在内核，用户态不能另有一套答案 | 用户态按硬件猜一个数 | [多平面叠加](../../../display/mpo/README.md) |
| 取不到内核回答就报 0 个平面 | 拒绝要写原因；假报能力会让系统按不存在的平面翻页 | 退回"支持单平面" | [用户态叠加呈现](../../../d3d-umd/present/mpo-present/design.md) |
| 能力取 `min(MaxPlanes, MaxRGBPlanes)` | 只做 RGB；`MaxPlanes` 含 YUV 平面 | 照 `MaxPlanes` 报 | [SDK: shared/d3dkmthk.h:1358-1368] |
| 适配器由 kmod 按本驱动的识别取带显示源的那一台 | D3D12 的适配器入口与本驱动的适配器对象都没有 LUID；识别与 Vulkan 驱动、D3D 用户态驱动同一段，间接显示设备与别家的适配器带源也不取 | 取第一个带显示源的适配器（多适配器时会查询到虚拟显示器的宿主或基本显示适配器） | [SDK: um/d3d12umddi.h:2686-2692]、[SDK: shared/d3dkmthk.h:2505-2511] |
| 源号按适配器的显示源个数核对 | 内核按源找口，越界的源号只回一个错码；先挡下才能写出是哪个字段不对 | 原样交给内核，靠它拒绝 | [SDK: shared/d3dkmthk.h:2505-2511] |
| 组能力与能力共用一次内核查询、按 SDK 头换算填实 | 能力报 1 个能力组时组 0 必须有平面数与能力；两处用同一份内核回答才不会互相矛盾 | 组 0 报 0 个平面（与 1 个能力组矛盾），或能力组报 0 | [SDK: um/dxgiddi.h:312-347]、[SDK: shared/d3dkmthk.h:1339-1361] |
| 颜色空间恒回 `FALSE` | 内核没有颜色空间查询，驱动也没有转换 | 对 RGB 全范围的颜色空间回 `TRUE`（驱动做不了，系统会按它开叠加） | [SDK: um/dxgiddi.h:541-548] |
| 格式位只给三族九个成员 | 报告了的位要真能用；桌面与交换链都是这三个族 | 所有 RGB 格式都报 | [用户态叠加呈现](../../../d3d-umd/present/mpo-present/design.md) |
| 候选的第一项是 dwm 询问的同一个函数 | 候选与询问分开写时，`R8G8B8A8` 族与 10 位 AFBC 两处结论相反，上板判读会走错方向 | 候选另列一张格式表 | `pan_wddm_display.h` 的 `pan_wddm_dflip_check` |
| 能扫描的格式按内核的段选择 | 内核把 32 位 RGB 与 AFBC 下的 10 位放进光圈段；两处不一致时分配没获得光圈映射也翻不过去，或翻得过去却判成不是候选 | 只收换算成 21、22、32 的格式 | `driver/dispout_calc.c` 的 `RkgDispSegFormatScannable` |
| 候选只看计划 | D3D12 一侧能保证的是私有数据与分配；dwm 自己的缓冲与内核的窗口在此之外 | 把 dwm 与内核的答案合进一个布尔 | [platform.md](platform.md) |

## 未验证

- 运行时在 D3D12 下会不会调用这三个入口。开发板实测运行时到建交换链缓冲失败为止没有要 DXGI 表；上板打开详细日志后按上面的关键行核实，第一次调用时把 `hDevice` 与 `VidPnSourceId` 的取值记下来。
- 内核在 `Mpo` 缺省 1 时对两个显示源各报几个平面。开发板实测只取到注册值（`Mpo` 不存在即缺省 1）与适配器的两个输出；能力查询的实际回答在第一次上板时按 `kernel max_planes=` 行核对。
- kmod 取到的显示适配器是不是本设备所在的那一台：`pan_wddm_kmod: display adapter is adapter[…]` 行的 LUID 应与同一台机器上 kmod 认适配器的 `-> ours` 行相同。
- 运行时在 D3D12 下会不会调用组能力入口；调用时按 `pfnGetMultiplaneOverlayGroupCaps: kernel overlay_caps=` 行核对组 0 的回答。
- 本模块的候选与 dwm 的询问在 `-dflip` 上是否一一对上：两份缓冲同尺寸同布局时，候选成立的缓冲询问应回 `TRUE`。上板按 `displayable resource:` 行与 `CheckDirectFlipSupport11_1` 行逐份核对（[testing.md](testing.md)）。

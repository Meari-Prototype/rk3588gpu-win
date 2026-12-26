# 直接翻转的平台规则

上级：[直接翻转与多平面能力](README.md)。本文件写一帧应用画面经 dwm 直接翻到屏上时经过的三处规则：dwm 的直接翻转询问、D3D 用户态驱动的判定、内核的段选择与翻页核对；以及每处的条件与本模块的候选判定怎样对应。本驱动自己的做法见 [design.md](design.md)，字段与日志行见 [reference.md](reference.md)。

## 三处规则

| 处 | 谁判 | 判什么 | 本模块的对应 |
|---|---|---|---|
| dwm 的询问 | dwm 调 D3D 用户态驱动的 `pfnCheckDirectFlipSupport` | 应用的缓冲与 dwm 的缓冲能不能不拷贝直接翻页 | 交换链缓冲按 `RKG_SURF_PRIV` 被 dwm 的 D3D 用户态驱动打开，私有数据里的格式、宽高与行距就是询问的输入 |
| 段选择 | `RkgDxgkCreateAllocation` 按分配私有标志与表面描述选段 | 分配放光圈段（段 1）还是普通系统内存段、报不报 `CpuVisible` | 计划写进的 `RKG_ALLOC_PRIV_F_*` 与 `RKG_SURF_PRIV` 是这一处的输入 |
| 翻页核对 | `RkgDispFlipApply` 每帧按分配记录核对 | 提交模式与分配记录的宽高、行距、格式、旋转是否一致 | 计划的行距、格式与布局必须与内核按同一份 `RKG_SURF_PRIV` 记下的一致 |

本模块的候选成立只说明上表三处的输入够格；真正的回答与决定在 dwm 与内核。

## dwm 的直接翻转询问

dwm 在尝试直接翻转前、每次模式切换后与重建自己的交换链后，向 D3D 用户态驱动查询一次：`hResource1` 是应用的交换链缓冲，`hResource2` 是 dwm 的交换链缓冲，`pSupported` 回 `TRUE` 表示可以省掉拷贝（[D3D11.1 接口](../../../d3d-umd/loading/d3d11-1/design.md)）。

- D3D12 的交换链缓冲由 dwm 经 D3D 用户态驱动的 `OpenResource` 打开。宽高、格式、行距、`BindFlags` 与 `MiscFlags` 由资源级私有数据 `RKG_SURF_PRIV` 还原，内核在打开时核一遍这份不可信输入（`wddm_shared_priv_check`）。
- 判定是纯函数 `CheckDirectFlipSupportFor`，它调与 D3D12 用户态驱动共用的 `pan_wddm_dflip_check`（mesa 的 `src/panfrost/win32_umd_common/pan_wddm_display.h`）。条件按次序：两份资源的句柄与 KMT 分配都在、都是二维单级单层单采样、同宽同高、同格式、同修饰符、同行距（行距不为 0）、格式在这种布局下能扫描、查询不带 `D3D11_1DDI_CHECK_DIRECT_FLIP_IMMEDIATE`。条件按 rosumd 的 `CheckDirectFlipSupport`（[参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdDevice.cpp:888-914]），不判资源的主表面身份。
- 能扫描的格式按内核的段选择（下一节）：六个 32 位 RGB 格式线性与 AFBC 都能扫描，`R10G10B10A2_UNORM` 只在 AFBC 时能扫描。
- 行距取资源的行距：打开方按 `RKG_SURF_PRIV.Pitch` 还原，AFBC 是 ⌈宽 ÷ 16⌉ × 64，线性是 256 字节对齐的每行字节数。1920 宽的两种布局行距都是 7680，行距相同不代表布局相同，修饰符必须另比。
- 应用缓冲在开发板上的实测取值：`MiscFlags=0x20002`、`BindFlags=0xa8`、1920×1080、行距 7680；dwm 自己的缓冲是 `MiscFlags=0x0`、`BindFlags=0xa8`。

与本模块的对应：候选第 2 条就是这个询问本身，两方都取 dwm 打开这份缓冲后看到的字段。询问与候选是同一个函数，格式与布局够格时两处同时成立；真实的询问另比 dwm 自己那份缓冲的尺寸、修饰符与行距。

- 询问回 `FALSE` 时 dwm 仍然合成，画面仍然出来，只多一次拷贝。
- 询问回 `TRUE` 只是用户态认为兼容：是否真的进入直接翻转还看 dwm 的内部决定与内核固定缓冲时的核对。

## 内核的段选择

- `vop_mmu` 就绪后可上屏的分配都放光圈段 1、读/写集合 `0x1`；可显示候选按格式能不能扫描分流：换算格式是 `A8R8G8B8`（21）、`X8R8G8B8`（22）、`A8B8G8R8`（32），或 `A2B10G10R10`（31）的 AFBC 布局，取 HIGH；其余格式降回普通共享的段 1、读/写集合 `0x1`，并写一行降回原因（`RkgDispCalcAllocSegPlan`、`RkgDispSegFormatScannable`）。
- `F_NO_CPU_VISIBLE` 对内核不再改变段与可见性：光圈段是系统内存，分配天然对 CPU 可见。退役前板上实测的日志行是 `seg 2 sets r/w 2 e 0 flags2 0 (cpuvis 0) priv flags 21`，私有标志只写 0x20 时 `pfnAllocateCb` 返回 `0x80070057`（[直接翻转](../../../display/present/independent-flip/README.md)）；退役后这一拒绝组合不再出现。
- 光圈段在描述符上带 `DirectFlip`（0x400）标志；`vop_mmu` 就绪、光圈段可用时驱动才上报 `SupportDirectFlip`，未就绪时翻页与扫描分配拒绝。退役前按预留连续块容量判 200 MB 门槛、`ScanSegMB` 注册表开关与 256/128 MiB 预留档位均已删除；光圈固定 1 GiB，见[光圈段与 vop_mmu 映射](../../../kmd/memory/scanout-segment/platform.md)。
- 可显示分配的路径旋转不是 `IDENTITY` 时，翻页判不兼容。本驱动建交换链缓冲不转路径，计划的表面描述里也没有旋转字段。

与本模块的对应：候选第 2 条里"能扫描的格式"与这一处同一组（`pan_wddm_display_format_scannable` 照这一处写）；候选第 3 条的 0x21 是这一处把分配按可显示候选交给光圈段的条件。`R10G10B10A2` 按 AFBC 建时是候选，翻页时还要落在 Cluster 窗口上（下一节）；`R16G16B16A16_FLOAT` 一律降回段 1，不是候选。

## 内核的翻页核对

- 每次翻页先核提交模式：32 位 RGB、行距装得下一行、整面小于 4 GiB。
- 再按 `hAllocation` 的分配记录核宽、高、行距与格式。行距按布局算：AFBC 是 ⌈宽 ÷ 16⌉ × 64，与提交模式按 256 字节对齐的行距不是一回事，宽不是 64 的倍数时两者不同。
- 10 位 RGB（格式 31）只在 AFBC 且 Cluster 窗口上扫；窗口由内核按桌面分配选，用户态看不到这一项。
- 不兼容时不写硬件、把本次地址记成已扫、仍然报完成，并写一行降级原因；每帧不兼容不拒绝也不报失败（拒绝会让系统每帧重发同一帧，dwm 一直等待）。

与本模块的对应：候选第 4 条用 `RkgSurfValidate` 核的修饰符与行距，就是这一处比较的两个字段；计划写成 AFBC 时行距是 ⌈宽 ÷ 16⌉ × 64，因此 1366 宽的行距是 5504，而线性的同宽行距是 5632。两处按同一份 `RKG_SURF_PRIV` 得同一个数。

## dwm 固定缓冲的条件

询问回 `TRUE`、候选成立之后，dwm 还要经 dxgkrnl 固定应用的缓冲（`DxgkPinDirectFlipResources`），才会把它直接翻到层 0 或放上叠加层。dxgkrnl 固定时要求每个分配带"直接翻转主表面"内部位（分配内部标志 0x2000），这一位只在四个条件都满足时置位（[直接翻转 › 系统为什么拒绝共享分配带 Primary 位](../../../display/present/independent-flip/README.md)）：

| 条件 | 谁决定 | D3D12 交换链缓冲 |
|---|---|---|
| 用户态置 `D3DDDI_ALLOCATIONINFO2.Flags.Primary` | 用户态驱动 | 缺省档 `primary` 置；`seg2`、`plain`、`linear` 档不置 |
| 运行时建分配带 `CreateShared` 与 `SwapChainBackBuffer` | D3D 运行时 | 满足（开发板实测置 `Primary` 后固定成功，说明其余三个条件都满足 `[推断]`） |
| 设备不是旧模式 | dxgkrnl | 满足（同上） |
| 适配器保留 `SupportDirectFlip` | dxgkrnl；驱动在 `vop_mmu` 与光圈段就绪时上报（200 MB 门槛已随扫描段退役删除，光圈固定 1 GiB） | 满足：开发板实测类型 19 回 1 |

WDK 对这两项的说明只有一句：`VidPnSourceId` 是"VidPN source ID if this is a primary"，`Primary` 是位 0 [SDK: shared/d3dukmdt.h 的 _D3DDDI_ALLOCATIONINFO2]；D3D12 DDI 上对应 `D3D12DDI_ALLOCATION_INFO_0022` 的 `VidPnSourceId` 与 `Flags` 的 `D3D12DDI_ALLOCATION_INFO_FLAGS_0022_PRIMARY`（0x1）[SDK: um/d3d12umddi.h 的 D3D12DDI_ALLOCATION_INFO_0022]，文档只写"A zero-based ID of the video present source"与"A primary value" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ns-d3d12umddi-d3d12ddi_allocation_info_0022.md、ne-d3d12umddi-d3d12ddi_allocation_info_flags_0022.md]。WDK 没有写源号必须是表面实际呈现的源。D3D12 建交换链缓冲的 DDI 不带显示源号（`D3D12DDIARG_CREATEHEAP_0001` 与资源描述都没有这一项，源号只在呈现时的 `D3D12DDIARG_PRESENT_0001.VidPnSourceID` 出现 [SDK: um/d3d12umddi.h 的 D3D12DDIARG_PRESENT_0001]），驱动按"没有源号"写 0（[可显示资源](../displayable/design.md) 的"分配的 PRIMARY 标志与显示源号"）。

## 查证结论：缺省档不进入直接翻转也不上叠加平面

退役前在开发板上用 `d3d12probe -dflip` 对照过两档（无边框铺满 1920×1080、`FLIP_DISCARD`、3 缓冲、`B8G8R8A8_UNORM`，多平面叠加缺省打开）：不置 `Primary` 的 `seg2` 档没有 `Pinning_*` 事件、没有 `IndependentFlip` 与 `IndependentFlipTransition`，dxgkrnl 两次都记 `CheckMultiPlaneOverlayFail`，内核日志没有 `disp.mpo: check` 一行；置 `Primary` 的 `primary` 档有 `DxgkPinDirectFlipResources`（三个缓冲、`hr=0x0`）、`IndependentFlipTransition Entering=true … Plane=1` 与 `disp.mpo: flip3 … layer 1 … CLUSTER3`，之后 `IndependentFlip` 324 次、`PlaneIndex=1`。两档交给 `pfnAllocateCb` 的参数只差 `D3D12DDI_ALLOCATION_INFO_0022.Flags`：`d3d12_heap.c` 的 `d3d12_heap_allocate` 只按计划的 `allocation_primary` 写 `Flags`，`VidPnSourceId`、私有标志、`RKG_SURF_PRIV`、分配大小与对齐都不随档位变。

判法：dxgkrnl 固定缓冲要求的四个条件里缺的只有用户态的 `Flags.Primary`，所以本驱动的缺省档置这一位。dxgkrnl 的叠加核对在哪一步因缺这一位而失败没有反汇编核对 `[推断]`；多平面叠加打开时 dwm 对全屏交换链是先走叠加平面还是先问层 0 的直接翻转，查不到原文，两档 dwm 的 D3D 用户态驱动日志都没有 `CheckDirectFlipSupport11_1` 一行 `[推断]`。AFBC 与 dwm 主表面的布局不一致也核过：计划按内核对 AFBC 主表面的回答定 AFBC 与否（[可显示资源](../displayable/design.md) 的"布局类别"），这次叠加层落在 CLUSTER3，AFBC 能扫，没有挡住 `primary` 档。

判读要点：

- 应用缓冲进入叠加层时，层 0 仍是关着的 dwm 主表面位置，层 0 的翻页诊断里只看得到 dwm 的主表面；进入与否看 dxgkrnl 的 `IndependentFlipTransition Entering=true` 或 `ETWGUID_DIRECTFLIP_TRANSITIONEVENT`，以及内核 `disp.mpo: flip3` 行里应用缓冲所在的层与窗口。
- 第二个口桌面在 Esmart 窗口时内核报不允许 AFBC 主表面，交换链缓冲按线性建；叠加层若落在 Esmart 窗口上，线性缓冲也能扫。

## 对 D3D12 一侧的要求

- 计划里的格式、私有标志、修饰符与行距要在建之前定下，建成后再按子资源布局查询核一次（[可显示资源](../displayable/design.md)）：私有数据里的行距与图像不符时，询问与翻页核对都会拒绝。
- 候选的判定只用计划，不读设备状态：结论写进 `displayable resource:` 行，供上板判读。
- 交换链缓冲的分配置 `Flags.Primary`（缺省档），否则 dwm 不固定缓冲，直接翻转与叠加平面都进不去。
- AFBC 与线性按内核对 AFBC 主表面的回答选，与 dwm 主表面的布局一致。
- 不做"把 `RK_D3D12_DISPLAYABLE` 改档以求出直接翻转"的做法：`plain` 档私有标志为 0，分配不进光圈段，候选与直接翻转都不成立；`seg2` 档（退役前指段 2 的旧档名）不置 `Primary`，dwm 不固定缓冲。

## 开发板上还要取的读数

1. 层 0 的直接翻转：`Parameters\Mpo` 为 0 时运行 `d3d12probe -dflip`，dwm 的 D3D 用户态驱动日志里 `CheckDirectFlipSupport11_1 … pSupported=` 行两份资源的 `fmt`、`pitch`、`mod`、`misc` 与 `Flags`，逐份与 `displayable resource:` 行核对；转变表有没有 `dwm primary surface -> displayable allocation`。
2. 交换链在第二个显示源上全屏时，源号 0 的缓冲能不能固定与独立翻转。
3. `B8G8R8A8` 族以外格式的实测：`R8G8B8A8` 族的缓冲在询问里回 `TRUE`、内核翻页时按 `A8B8G8R8` 与提交模式比格式；10 位 AFBC 的缓冲在内核侧是否进入 Cluster 窗口。

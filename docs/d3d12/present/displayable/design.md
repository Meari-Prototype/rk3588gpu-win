# 可显示资源的判定与建法

本文件写交换链缓冲怎样判定为可显示资源、判定不过时写哪条原因，由判定决定的建法计划（布局类别、行距、最小分配大小、分配私有标志、两级私有数据与开关档位），以及计划怎样接到建堆与建图像两步上、建成之后核对什么。纯函数的接口、日志行与四个档位见 [reference.md](reference.md)。

## 概述

D3D12 的翻页模型交换链缓冲由运行时经 `pfnCreateHeapAndResource` 一次建出堆与资源，堆描述带 `D3D12DDI_HEAP_FLAG_PRIMARY`。这份分配由显示控制器扫描，也是 dwm 直接翻转时的一方：内核按资源级私有数据的前 56 字节 `RKG_SURF_PRIV` 记录表面并按私有标志选段，dwm 由 D3D 用户态驱动按同一份头部还原资源后合成；后 144 字节是共享描述块，供另一个进程的 D3D12 驱动或 D3D 用户态驱动还原堆与资源。因此驱动要在建之前把布局与各字段计算出来，让三处规则同时成立。

判定与计划都是纯函数，收在 `d3d12_present_rules.h`：只读入参计算结果，不写日志、不读模块状态，电脑上按 x64 档单测。表面描述的自核用主仓库 `driver/surfdesc.h` 的 `RkgSurfValidate`，与内核在 `CreateAllocation` 里核对分配的是同一份代码。

开发板实测，运行时建 256×256 的 `B8G8R8A8_UNORM` 缓冲时：堆描述 `Flags=0x36`（含 `PRIMARY`）、`ByteSize=327680`、`Alignment=65536`、`MemoryPool=0`、`CPUPageProperty=0`；资源描述 `ResourceType=3`、`Flags=0x11`、`Layout=1`；分配信息行 `texture format 28, 256x256x1, mips 1, samples 1`。

## 判定

判定收堆描述 `D3D12DDIARG_CREATEHEAP_0001` 与资源描述 `D3D12DDIARG_CREATERESOURCE_0109`，按固定次序判，第一条不满足的条件就是原因。次序固定使同一份错误的描述每次报同一条原因。

| 次序 | 字段 | 收下的取值 | 原因（拒绝时写进日志） |
|---|---|---|---|
| 1 | 堆描述 | 非空 | `the heap description is NULL` |
| 2 | 堆的 `Flags` | 含 `D3D12DDI_HEAP_FLAG_PRIMARY`（0x10） | `has no D3D12DDI_HEAP_FLAG_PRIMARY` |
| 3 | 资源描述 | 非空 | `a PRIMARY heap is created without a resource description` |
| 4 | `ResourceType` | 不等于 `D3D12DDI_RT_BUFFER`（1） | `is D3D12DDI_RT_BUFFER, a buffer cannot be a swap chain buffer` |
| 5 | `ResourceType` | `D3D12DDI_RT_TEXTURE2D`（3） | `is not D3D12DDI_RT_TEXTURE2D` |
| 6 | `Width`、`Height` | 1～16384 | `is zero or above 16384` |
| 7 | `MipLevels` | 1 | `is not 1` |
| 8 | `DepthOrArraySize` | 1 | `is not 1` |
| 9 | `SampleDesc.Count` | 1 | `is not 1` |
| 10 | `Layout` | `D3D12DDI_TL_UNDEFINED`（0）或 `D3D12DDI_TL_ROW_MAJOR`（1） | `is not D3D12DDI_TL_UNDEFINED or D3D12DDI_TL_ROW_MAJOR` |
| 11 | `Format` | 见下面的格式表 | `is not one of the four flip model swap chain formats or an _SRGB view of them` |

拒绝的 HRESULT 一律是 `E_INVALIDARG`。原因串是英文，日志行里的对象、字段名与字段取值由调用方拼在一行里写出。

堆标志只有 `PRIMARY` 一位参与判定：这一位表明堆放交换链缓冲，D3D12 的 SDK 侧对应 `D3D12_HEAP_FLAG_ALLOW_DISPLAY` [SDK: um/d3d12.h:2924]，在 DDI 上是 `D3D12DDI_HEAP_FLAG_PRIMARY` [SDK: um/d3d12umddi.h:313]。堆标志的其余各位由堆描述的校验处理，判定不看。

`PRIMARY` 堆按两种建法各写一条原因：只有堆、资源另建时资源描述为空，报 `heap-only PRIMARY` 那一条，建堆与资源入口据此回 `E_INVALIDARG`、堆不建；资源本身是缓冲时报缓冲那一条。两条分开是为了在日志里一眼看出运行时按哪种方式建。

`SampleDesc.Count` 只收 1：头文件里"未指定"的 0 与纹理规则同一口径拒绝（纹理规则对 0 回"不在格式的采样数掩码里"），分配信息与建立两处的回答因此一致。`RKG_SURF_PRIV.SampleCount` 恒写 1，与内核按 `SampleCount == 1` 核对的口径一致。

`Layout` 收"未指定"与行主序两种：本驱动只有行主序一种布局，运行时建的交换链缓冲交下的是行主序（开发板实测 `Layout=1`），未指定按行主序建。两种 64 KB 平铺与设备自选的布局都不能作交换链缓冲，写出原因。

宽高上限 16384 与内核的 `RKG_SURF_MAX_DIM` 相同：超过它的表面描述内核不认，判定先在用户态按同一上限拒绝，日志里给的是判定的原因而不是内核的原因。

### 可显示格式

| DXGI 格式 | 数值 | `_SRGB` 视图 | 数值 |
|---|---|---|---|
| `R16G16B16A16_FLOAT` | 10 | 无 | — |
| `R10G10B10A2_UNORM` | 24 | 无 | — |
| `R8G8B8A8_UNORM` | 28 | `R8G8B8A8_UNORM_SRGB` | 29 |
| `B8G8R8A8_UNORM` | 87 | `B8G8R8A8_UNORM_SRGB` | 91 |

这四个格式是 DXGI 翻页模型交换链的缓冲格式，`_SRGB` 视图能由它们转换得到 [推断]。开发板实测运行时对 28、87、24、10、29、91 六个格式各查一次格式能力，回答相同。

`B8G8R8X8_UNORM`（88）与 `B8G8R8X8_UNORM_SRGB`（93）不在表里：D3D 用户态驱动能按 AFBC 建这两个格式，但 D3D12 的翻页模型交换链没有它们作缓冲格式。`DXGI_FORMAT_UNKNOWN`（0）是格式枚举里"未指定"的取值，同样拒绝。

## 计划

计划由同一份堆描述、资源描述、开关档位与"内核是否允许 AFBC 主表面"计算。判定不过时计划为空，原因与字段由判定填。

### 布局类别

| 档位 | 五个可显示 32 位格式 | `R16G16B16A16_FLOAT` |
|---|---|---|
| `primary`（缺省）、`seg2`、`plain`，内核允许 AFBC | AFBC 16×16\|YTR\|SPARSE，修饰符 `0x0800000000000051` | 线性，修饰符 0 |
| `primary`、`seg2`、`plain`，内核不允许 AFBC 或读不到内核回答 | 线性，修饰符 0 | 线性，修饰符 0 |
| `linear` | 线性，修饰符 0 | 线性，修饰符 0 |

内核是否允许 AFBC 主表面，取数与规则和 D3D 用户态驱动相同。VOP2 只在 Cluster 窗口解 AFBC，Esmart 窗口没有 AFBC 解码器；内核在适配器私有信息的硬件事实里报告每个口的桌面窗口是否都是 Cluster 窗口（`hw.flags` 的 `AFBC_KNOWN` 与 `AFBC_SCANOUT` 两位）。有 `AFBC_KNOWN` 没有 `AFBC_SCANOUT` 时按线性建：这时 dwm 的主表面也是线性（开发板实测：第二个口桌面在 ESMART0 时，dwm 的 D3D 用户态驱动日志 `afbc primary: off (kernel hw flags 0x7: a port's desktop window is not a cluster window)`），交换链缓冲按 AFBC 建时与 dwm 的主表面布局不同，层 0 的直接翻转询问在修饰符一项回 `FALSE`。交换链缓冲还可能由 dwm 放到叠加平面，由口的池里第一层叠加窗口扫描，内核因此另报一组位：`OVL_KNOWN`（0x10）与 `OVL_SCANOUT`（0x20）= 每个有叠加池的口，第一层叠加窗口都是 Cluster 窗口；有 `OVL_KNOWN` 没有 `OVL_SCANOUT` 时也按线性建，原因串写出 `hw.flags` 里带的第一个不满足的口与窗口名（例：`DeskCluster` 缺省时第二个口的第一层叠加是 ESMART0，原因 `kernel: port 1 overlay window ESMART0 is not a cluster window`）。D3D12 没有 dwm 主表面，可显示资源都按两组位判；内核没有报告 `OVL_KNOWN`（旧内核）时只看前一组，与只有前一组时相同。判定是两个前端共用的 `pan_wddm_afbc_app_kernel_allows`（`src/panfrost/win32_umd_common/pan_wddm_display.h`），打包值的格式与各行的取值见 [reference.md](reference.md) 的"内核的 AFBC 回答"。

读不到内核回答（没人打开过适配器、回调失败或应答魔数不对）时按线性建，并写一行原因：线性缓冲在任何窗口上都能扫描，选它不会建出扫不出来的主表面。这一点与 D3D 用户态驱动不同，后者在应答不可用时按 AFBC 建。应答可用但内核是旧版本（载荷只有 152 字节，或 `hw.flags` 没有 `AFBC_KNOWN`）时与 D3D 用户态驱动一样按 AFBC 建。

答案在打开适配器时读一次，按进程记一份；重启 GPU 设备后运行时重开适配器，答案随桌面窗口更新。建立与分配信息两个入口各取一次，两处按同一个答案计划，布局类别因此相同。

AFBC 修饰符与内核的 `RKG_SURF_MOD_AFBC`、D3D 用户态驱动的 `MODIFIER_AFBC` 是同一个值。panfrost 自选修饰符时宽高不小于 128 会加平铺位，那样的分配不能交给显示控制器扫描。扫描用的分配因此显式给这一种修饰符。

`R16G16B16A16_FLOAT` 两种档位都按线性建：内核能扫描的格式只到六个 32 位 RGB 与按 AFBC 建的 `R10G10B10A2_UNORM`，这个格式的换算格式不能扫描，按 AFBC 建也不会被扫描，按线性建省下 AFBC 的头部。

资源标志带 `UNORDERED_ACCESS`（DDI 的 0x80；D3D12 的翻页模型交换链允许 `DXGI_USAGE_UNORDERED_ACCESS`）时各档都按线性建：这一位使建图像参数带 STORAGE 用途，PanVK 对存储图像不用 AFBC（`src/panfrost/vulkan/panvk_image.c` 的 `panvk_image_can_use_afbc`、`src/panfrost/lib/pan_mod.c` 的 `pan_mod_afbc_test_props`），按 AFBC 计划建会在前置判定失败。私有标志仍按格式与线性布局判定，`displayable resource:` 行的布局后写出这一原因。

### 行距与最小分配大小

- 线性：行距 = (宽 × 每像素字节 + 255) & ~255，256 字节对齐，与内核标准分配和 D3D 用户态驱动的共享资源同口径；最小分配大小 = 行距 × 高。每像素字节取自 `RkgSurfDxgiToD3dddi`，8 位与 10 位格式是 4，`R16G16B16A16_FLOAT` 是 8。
- AFBC：行距 = ⌈宽 ÷ 16⌉ × 64，是 WSI 行距，与 `RKG_SURF_PRIV.Pitch` 的定义相同；最小分配大小 = `RkgSurfAfbcSize` 的总长（头长向 128 字节对齐后加数据区），与内核核对的口径相同。

实际分配大小取最小分配大小与后端查询得到的大小中的大者，分配再按 4 KiB 取整。

| 宽 × 高 | 格式 | 线性行距 | AFBC 行距 | AFBC 最小分配大小 |
|---|---|---|---|---|
| 256 × 256 | `B8G8R8A8_UNORM` | 1024 | 1024 | 266240 |
| 1366 × 768 | `B8G8R8A8_UNORM` | 5632 | 5504 | — |
| 1920 × 1080 | `B8G8R8A8_UNORM` | 7680 | 7680 | 8486400 |
| 1920 × 1080 | `R16G16B16A16_FLOAT` | 15360 | — | — |

1920×1080 的 `B8G8R8A8_UNORM` 线性行距是 7680，与开发板实测应用缓冲的行距相同。

### 分配私有标志

| 档位 | 五个可显示 32 位格式 | `R16G16B16A16_FLOAT` |
|---|---|---|
| `primary`、`seg2`、`linear` | `F_DISPLAYABLE \| F_NO_CPU_VISIBLE`（0x21） | 计划位 0，实际 0x1 |
| `plain` | 计划位 0，实际 0x1 | 计划位 0，实际 0x1 |

表里的"计划位"是可显示计划叠加进分配私有数据的位；"实际"是交给内核的 `RKG_ALLOC_PRIV2.Base.Flags`。交换链缓冲的堆 `CPUPageProperty` 为 0（`NOT_AVAILABLE`，开发板实测），堆按 CPU 页属性已写入 `F_NO_CPU_VISIBLE`（0x1），计划位与它或起来；计划位为 0 的格式与档位实际交给内核的是 0x1。`displayable resource:` 行的 `priv flags=` 写实际值，与内核日志的 `priv flags` 逐值相同。

私有标志是分配私有数据 `RKG_ALLOC_PRIV2.Base.Flags` 的位。置 `F_DISPLAYABLE` 时运行库把分配按共享可显示交给内核；`F_NO_CPU_VISIBLE` 对内核不再改变段与可见性，光圈段是系统内存，分配天然对 CPU 可见（`CpuVisible = 1`）。退役前板上实测：私有标志 0x20 单独写时 `pfnAllocateCb` 返回 `0x80070057`。

按线性建的 `R10G10B10A2_UNORM`（`linear` 档，或内核不允许 AFBC 时的其余三档）是例外：它的换算格式不能扫描，计划位写 0（实际 0x1）。`R16G16B16A16_FLOAT` 两种布局的计划位都写 0（实际 0x1）。这与 D3D 用户态驱动按同一判定分档的做法相同：能扫描的格式才按可显示候选交光圈段，其余按普通共享建。

### 分配的 PRIMARY 标志与显示源号

缺省档 `primary` 置 `D3DDDI_ALLOCATIONINFO2.Flags.Primary`（D3D12 DDI 上是 `D3D12DDI_ALLOCATION_INFO_0022.Flags` 的 `D3D12DDI_ALLOCATION_INFO_FLAGS_0022_PRIMARY`，值 0x1 [SDK: um/d3d12umddi.h 的 D3D12DDI_ALLOCATION_INFO_FLAGS_0022]），`VidPnSourceId` 写 0；`seg2`、`plain`、`linear` 三档不置 `Primary`，`VidPnSourceId` 也是 0。

置这一位的理由：

- dxgkrnl 只给满足四个条件的分配置"直接翻转主表面"内部位（分配内部标志 0x2000）：用户态置了 `Flags.Primary`、运行时建分配带 `CreateShared` 与 `SwapChainBackBuffer`、设备不是旧模式、适配器保留 `SupportDirectFlip`。缺这一位时 dwm 固定直接翻转缓冲失败（[直接翻转 › 系统为什么拒绝共享分配带 Primary 位](../../../display/present/independent-flip/README.md)）。交换链缓冲只差第一个条件：开发板实测不置 `Primary` 时 dxgkrnl 在自己一层判叠加核对失败、dwm 不固定缓冲，置 `Primary` 时 dwm 固定了三个缓冲并把它们放上叠加层（[直接翻转的平台规则](../direct-flip/platform.md)）。
- D3D 用户态驱动对带主表面描述的共享可显示缓冲都置这一位（rosumd 同样按 `pPrimaryDesc` 置 [参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdDevice.cpp:259-260]）；dxgkrnl 对带 `SharedDisplayable` 的建分配要求它（[可显示分配能力的系统处理](../../../external/dxgkrnl/displayable.md)）。
- 置 `Primary` 的共享可显示分配（私有标志 0x21）系统接受：退役前板上实测 `primary` 档建出、内核日志 `seg 2 … priv flags 21`。

显示源号的取法：WDK 对 `VidPnSourceId` 的说明只有"VidPN source ID if this is a primary" [SDK: shared/d3dukmdt.h 的 _D3DDDI_ALLOCATIONINFO2] 与"A zero-based ID of the video present source" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ns-d3d12umddi-d3d12ddi_allocation_info_0022.md]，没有写它必须是这块表面实际呈现的源。D3D12 的建堆 DDI 不带主表面描述：`D3D12DDIARG_CREATEHEAP_0001` 与资源描述都没有显示源号，源号只在呈现时的 `D3D12DDIARG_PRESENT_0001.VidPnSourceID` 里出现 [SDK: um/d3d12umddi.h 的 D3D12DDIARG_PRESENT_0001]，建分配时驱动没有源号可取。dxgkrnl 对带 `Primary` 的分配要求源号小于设备的显示源个数，`D3DDDI_ID_UNINITIALIZED`（`0xFFFFFFFF` [SDK: shared/d3dukmdt.h:1111]）恒不满足，建分配回 `STATUS_INVALID_PARAMETER`、内核驱动收不到（D3D 用户态驱动开发板实测）。因此按两个前端共用的 `src/panfrost/win32_umd_common/pan_wddm_display.h` 的 `pan_wddm_display_primary_source_id` 取"没有源号"的值 0：0 是适配器的第一个显示源，任何设备都认；rosumd 恒填 0。开发板实测缓冲在源 0 上全屏时，`primary` 档的固定与叠加层翻页都成功。

- 交换链在第二个显示源上全屏时源号 0 是否挡住固定或独立翻转：查不到原文，开发板上也没有取过。已知的 dxgkrnl 建分配检查只核源号小于源个数（[可显示分配能力的系统处理](../../../external/dxgkrnl/displayable.md) 的 `VidPnSourceId` 一行），固定与翻页时是否另核源号未查明。

### 资源级私有数据

`RKG_SURF_PRIV` 是随建堆请求交给 dxgkrnl 的表面描述的前 56 字节，dwm 打开缓冲时由 D3D 用户态驱动按它还原资源；后 144 字节是共享描述块（`struct pan_wddm_shared_desc`），记堆描述、资源描述与布局，供另一个进程的 D3D12 驱动或 D3D 用户态驱动打开。两者合起来是 200 字节资源级私有数据。

| 字段 | 取值 |
|---|---|
| `Magic`、`Version` | `RKG_SURF_PRIV_MAGIC`、`RKG_SURF_PRIV_VERSION` |
| `Flags`、`Reserved` | 0 |
| `Width`、`Height` | 资源描述的宽高 |
| `Pitch` | 上面计算的行距 |
| `Format` | 资源描述的格式原值 |
| `BindFlags` | 见下 |
| `MiscFlags` | `SHARED \| DISPLAYABLE_SURFACE`（0x20002） |
| `MipLevels`、`ArraySize`、`SampleCount` | 1（`SampleDesc.Count` 为 0 也写 1） |
| `Modifier` | AFBC 档写 `RKG_SURF_MOD_AFBC`，线性写 `RKG_SURF_MOD_LINEAR` |

`BindFlags` 由资源标志换算成 D3D10 DDI 的绑定位：着色器资源位（0x8）与 `PRESENT` 位（0x80）恒置，资源标志带 `RENDER_TARGET`（0x1）时加渲染目标位（0x20），带 `UNORDERED_ACCESS`（0x80）时加 UAV 位（0x100）[SDK: um/d3d10umddi.h:337-343]。

`MiscFlags` 写 `SHARED`（0x2）与 `DISPLAYABLE_SURFACE`（0x20000）[SDK: um/d3d10umddi.h:375-398]：dwm 由 D3D 用户态驱动按这两位认出可显示的共享表面，走与 D3D 用户态驱动自己建的缓冲同样的打开路径。开发板实测应用的翻页模型缓冲为 `BindFlags=0xa8`、`MiscFlags=0x20002`；资源标志 0x11（渲染目标与着色器资源）换算出的正是 0xa8。

描述块接在上表的 56 字节之后，前 56 字节与加入共享描述之前逐字节相同：堆字段取堆描述原值，资源字段取资源描述原值，布局字段取计划的行距、修饰符与图像大小，`HEAD_VALID` 置位。是否可被 D3D 用户态驱动按描述块打开（`CROSS_API`）按形状与共用布局函数决定（[共享堆与资源](../../sharing/shared-resources/design.md) 的"布局协商"）。

### 自核

计划得出表面描述后，按最小分配大小过一次 `RkgSurfValidate`：魔数与版本、`Flags` 与 `Reserved` 为 0、宽高上限、单 mip 单层单采样、格式认得、行距与总长都按内核的口径核。不过时计划作废，原因串取它的回答。

分配按 4 KiB 取整后大小更大，同样合格：内核只要求不小于布局的总长。

### 开关档位

开关是环境变量 `RK_D3D12_DISPLAYABLE`，四个取值 `primary`、`seg2`、`plain`、`linear`。

- 未设置按 `primary`。
- 取值不认识时按 `primary`，并报一行原因：解析结果带"认识与否"一位，调用方据此写出取值原文。
- 第一次用到档位时写一行来源。
- `seg2` 只比缺省档少分配的 `PRIMARY` 位，是这一位的对照档。

档位只改建法，不改判定：四档的可显示格式与判定条件相同。

## 接线

判定与计划是纯函数，接线在同一次 `pfnCreateHeapAndResource` 里完成：`PRIMARY` 堆在建堆入口只记下描述，资源入口发现堆的分配尚未建出（`d3d12_heap_allocation_pending`），把堆描述与资源描述交给 `d3d12_displayable_create_committed`。这一段按下面的次序完成（第 1～4 步在 `d3d12_displayable.c`，第 5～7 步在建图像的入口里），任一步失败时留下的东西见"失败回收"。

1. 读开关档位与内核的 AFBC 回答（`d3d12_displayable_current_afbc`，答案变化时写一行），算计划。判定不过时写一行原因并回 `E_INVALIDARG`；堆上还没有分配。随后运行纹理模块的同一组描述校验（`d3d12_texture_desc_check`：描述本身、采样数与质量档、行主序布局），不合格时由纹理模块写原因并回它的 HRESULT，同样在建分配之前。
2. 按计划的布局类别换算建图像参数：AFBC 掩码或显式线性掩码；线性路线的行距填进 `row_pitch`。查询与建立共用这一份参数，两次的掩码与行距因此相同。
3. 经后端 `image_query` 查询图像大小、平面数与布局类别。查询失败时回它的 HRESULT；大小或平面数为 0、或布局类别与计划不符时写原因并回 `E_FAIL`。这一步在建分配之前，原因里写明分配尚未建出。
4. 建分配与内存对象（堆的两步建法的第二步）：资源级私有数据是计划的 `RKG_SURF_PRIV`，分配私有标志是计划的位，分配的 `PRIMARY` 位与显示源号按档位；分配大小取 64 KiB 取整后的 `ByteSize`、后端查询大小与计划最小分配大小中的最大者，再按 4 KiB 向上取整。
5. 以第 2 步的参数在堆的偏移 0 上建图像。
6. 建成后核对：查子资源 0 的布局，行距必须等于计划的行距（两种布局同一口径：线性是 256 字节对齐的每行字节数，AFBC 是 ⌈宽 ÷ 16⌉ × 64）；线性路线不得有 AFBC 头部；AFBC 路线的头部长度必须小于子资源长度。不符时写原因、拆掉刚建的图像并回 `E_FAIL`；子资源查询本身失败时回它的 HRESULT。
7. 纹理对象记下计划（`d3d12_texture_displayable_plan` 回答它）；写纹理建成行，随后写一行 `displayable resource:`。这一行末尾的 `direct flip=` 是[直接翻转](../direct-flip/design.md)的候选结论：计划能不能作直接翻转的候选，不合格时括号里写出第一项不合格的条件。

- 修饰符不单独核：PanVK 按掩码指定的修饰符建，查询交回的布局类别与计划不符时在第 3 步拒绝；内核按写进私有数据的同一份表面描述再核一次（`RkgSurfValidate`）。
- 纹理一侧的建立细节（放置校验、GPU 地址、行主序描述）见[提交资源的可显示分支](../../textures/texture-resources/design.md) 的"可显示资源"。
- 不能显示资源的纹理、缓冲与堆不经过这一段，建法一个字节也不变。
- Blt 呈现的源不要求可显示：映射层交来的 Blt 呈现（`Flags` 带 `Blt` 位）的源不是可显示资源时，`pfnPresent` 把它拷进按队列缓存的线性中转资源再交出（[翻页呈现 › Blt 呈现](../flip-present/design.md#blt-呈现)）；中转资源借本文件的线性计划算行距、大小与表面描述。翻页呈现的源仍须是可显示资源。

## 失败回收

| 失败的步骤 | 已建出的对象 | 收尾 |
|---|---|---|
| 判定不过、纹理描述校验不过、后端缺席 | 无 | 堆上没有分配；建堆与资源入口随后拆这个堆，只清"分配尚未建出"一位、不再写行，不改变分配计数 |
| 后端查询失败或回答不可用 | 无 | 同上 |
| 核心层分配失败 | 无 | 没有分配可收，回它的 HRESULT |
| 导入失败 | 核心层分配 | 导入在 BO 被 kmod 接管之前失败时由建分配的路径调 `pfnDeallocateCb` 收回；接管之后失败时由 kmod 随最后一次放 BO 拆掉 |
| 建图像失败、建成后核对不符 | 分配、内存对象 | 图像已拆，资源对象保持零值；`pfnCreateHeapAndResource` 用刚建的堆调拆除入口，分配随之收回 |

分配计数在建成时加一、拆堆时减一，失败路径上不留下计数。原因按"只写一次再计数"登记，同一原因在后续调用里只计数。

## 两级私有数据与三处读者

同一次建分配带两级私有数据（[堆](../../memory/heaps/design.md) 的"分配私有数据"），三个读者各取一份，三处规则必须同时成立：

| 层级 | 内容 | 谁读 | 用处 |
|---|---|---|---|
| 每条分配一级 | `RKG_ALLOC_PRIV2`：`Base.Flags` 是按 CPU 页属性写的 `F_NO_CPU_VISIBLE` 与计划的位或起来的结果（缺省档为 0x21），`Size` 是分配大小 | 内核建分配时逐条核（`RkgAllocParsePriv`），并按它选段 | 选段与 CPU 可见性：就绪后可上屏分配放光圈段 1、`CpuVisible = 1`；报 `CpuVisible` 而段集合不含光圈段时 dxgmms2 拒绝（[内核侧的段](../../../display/present/independent-flip/design.md)） |
| 资源一级 | 前 56 字节是 `RKG_SURF_PRIV`：宽高、行距、格式、`BindFlags`、`MiscFlags`、修饰符与单 mip 单层单采样；后 144 字节是共享描述块：堆描述、资源描述与布局 | 内核建分配时按 `RkgSurfValidate` 核前 56 字节并记录表面；dwm 经 D3D 用户态驱动打开缓冲时按头部还原资源描述；另一个进程的 D3D12 驱动或 D3D 用户态驱动（`CROSS_API` 置位时）按描述块还原堆与资源 | 内核翻页时核对段与布局；dwm 据 `MiscFlags` 的 `DISPLAYABLE_SURFACE` 走可显示共享表面的打开路径，并按 `BindFlags`、行距与修饰符还原资源后合成（[D3D 用户态驱动的共享资源](../../../d3d-umd/resources/shared-resources/design.md)）；描述块让跨 API 打开不必靠推断 |
| 分配信息 | `Flags` 的 `PRIMARY` 位与 `VidPnSourceId` | dxgkrnl | 标明这条分配是主表面，dxgkrnl 据此置"直接翻转主表面"内部位；缺省档的显示源号写 0（没有有效源号）。这两项不下传内核驱动 |

- 资源一级的私有数据随建分配请求交给 dxgkrnl，dxgkrnl 只透传。dwm 的 D3D 用户态驱动打开缓冲时同样核前 56 字节，核对不通过时打开被拒，写在它的日志里；kmod 在打开共享资源时也核一次（[共享资源的打开](../../../d3d-umd/resources/shared-resources/README.md)）。描述块的两个用户态读者各自按 `CROSS_API` 与来源选择路径。
- 分配的 `PRIMARY` 位缺省置位，理由见上面"分配的 PRIMARY 标志与显示源号"。

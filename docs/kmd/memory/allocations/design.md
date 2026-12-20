# 分配与共享的设计

本文件写分配对象、五个 DDI 的处理、段的选择、共享表面描述与驻留簿记。段本身的取值见[系统内存段](../system-segment/design.md)与[光圈段与 vop_mmu 映射](../scanout-segment/design.md)。

## 概述

| 对象 | 内容 | 归属 |
|---|---|---|
| `RKG_ALLOC` | 魔数、引用计数、所属适配器、尺寸、对齐、独占 VM 序号、标签、BO 标志、私有标志、首选段、段集合、最近驻留段与地址、驻留位、已毁位、序号、归属进程与它的 VM 引用、标准分配的表面描述、共享表面标记与布局 | 每个 WDDM 分配一个；`hAllocation` 就是它的指针 |
| `RKG_ALLOC_OPEN` | 魔数、`RKG_ALLOC` 指针、打开它的设备、dxgkrnl 的每设备句柄 | 每次 `OpenAllocation` 的每一项一个；`hDeviceSpecificAllocation` 是它的指针 |

- 资源句柄不另建对象。`Flags.Resource` 时，`hResource` 回写首个分配的 `RKG_ALLOC*`。
- 没有全局分配表。句柄就是对象指针，识别靠魔数、对齐与所属适配器。
- `RKG_ALLOC` 与 `RKG_ALLOC_OPEN` 都在非分页池，可在 DISPATCH 与 DIRQL 只读；除翻页的只读查询外，入口都只在 PASSIVE 调用。

## KMD-MEM-ALLOC-NEW 创建与私有数据

### 创建流程

1. 校验适配器与参数。`Flags.Resource`、零个分配且没有资源句柄时回 `STATUS_INVALID_PARAMETER`。
2. 逐个分配校验 `RKG_ALLOC_PRIV2`。魔数、版本、尺寸、对齐、保留字段任一不合格即拒绝。
3. 识别标准分配私有数据，定主表面；查分配上报表（见"分配上报表"）得到上报 VidMm 的七项与"段集合含光圈段"一位。
4. 从非分页池建 `RKG_ALLOC`，填创建引用和请求参数；记归属进程并取它的一个 VM 引用；标准分配另记表面描述，否则尝试记共享表面描述。
5. 填 `DXGK_ALLOCATIONINFO` 的出参：尺寸、对齐、首选段、读/写段集合、驱逐集合、句柄、初始优先级与 `FlagsWddm2`。
6. 计数并记日志。前 16 个分配用 `I`，之后用 `D`。
7. 任一步失败时，回滚本次已建的对象，把 `hAllocation` 清回 `NULL`，返回 `STATUS_NO_MEMORY` 或 `STATUS_INVALID_PARAMETER`。

### 分配上报表

一条分配上报 VidMm 的七项——首选段、读/写段集合、`CpuVisible`、`PermanentSysMem`、`AccessedPhysically`、`ExplicitResidencyNotification`、初始优先级——以及"段集合含光圈段"一位，由一个纯函数 `RkgDispCalcAllocSegPlan`（`driver/dispout_calc.c`）按一张表给出，驱动与主机单测用同一份。`RkgDxgkCreateAllocation` 只抄表的结果。表给的读集合存进分配的段集合，经 `RkgAllocQuery` 交给分页代码。做法对照 ROS：它在 `CreateAllocation` 一处填齐这些字段 [参考: ext-src/graphics-driver-samples/render-only-sample/roskmd/RosKmdAdapter.cpp:833-854]。

输入：扫描测试分配（`F_SCANOUT_TEST`）、主表面（`F_SCANOUT` 或标准分配类型 1）、私有标志是否带 `F_SCANOUT`、可显示候选、可显示候选带 `F_NO_CPU_VISIBLE`、`GpuDisplay`、`vop_mmu` 是否就绪、共享表面的换算格式与布局、`Flags.Resource`、编译级别。

`vop_mmu` 就绪时（光圈段承载全部可上屏的分配），表换成下面这张：全部放段 1、读/写集合 `0x1`、`CpuVisible` 恒 1；可显示候选按格式能不能扫描分流，能扫描的取 HIGH，不能扫描的仍放段 1 并记 `Demoted`；扫描测试分配也放段 1。

| 分配 | 段 / 集合 | `CpuVisible` | `PermanentSysMem` | `AccessedPhysically` | 优先级 |
|---|---|---|---|---|---|
| 普通分配 | 1 / `0x1` | 1 | 资源分配 0，其余 1 | 0 | NORMAL |
| 主表面 | 1 / `0x1` | 1 | 0 | 1 | HIGH |
| 可显示候选（格式可扫描） | 1 / `0x1` | 1 | 0 | 1 | HIGH |
| 可显示候选（格式不可扫描） | 1 / `0x1` | 1 | 资源分配 0，其余 1 | 0 | NORMAL，记 `Demoted` |
| `F_SCANOUT_TEST` | 1 / `0x1` | 1 | 1 | 1 | NORMAL |

`ExplicitResidencyNotification` 只有测试分配为 1。`F_NO_CPU_VISIBLE` 对内核不再改变段与可见性：光圈段是系统内存，分配天然对 CPU 可见；用户态现有的"不可映射"处理不动。

就绪时主表面与格式可扫描的可显示候选报 `AccessedPhysically`，理由是放段：GpuMmu 模型下，首选段是光圈段而不带这一位的分配换入时被 VidMm 改放隐式系统内存段，首选段与段的 `DirectFlip` 标志都不改变这一选择，翻页带回的段号与地址是 0 与 0，显示控制器无法获得可扫描的地址（开发板实测，见[系统规则](../../../external/dxgkrnl/paging-segments.md)）。带这一位的分配驻留期间占用光圈的一段，VidMm 发 `MAP_APERTURE_SEGMENT`，翻页带回段 1 与光圈内的地址；映射的时机与容量见[光圈段与 vop_mmu 映射](../scanout-segment/design.md#kmd-mem-scan-map-映射与撤下)。格式不可扫描的分配不会上屏，不占光圈，不置这一位。WDK 建议只在渲染引擎按物理地址访问时置位 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-segments.md:47-68]；本驱动的渲染引擎按 GPU 虚拟地址访问，这里为显示控制器置位，依据是上面两种情形都在开发板上观察到，不是通用做法。这一位与 `CpuVisible`、共享、`ManagedPrimary` 同置没有已知的拒绝条件：[系统规则](../../../external/dxgkrnl/paging-segments.md#分配)列出的拒绝只针对 `PermanentSysMem` 与 `CpuVisible`、共享位的组合，主表面报 `PermanentSysMem = 0`。渲染页表对光圈段分配的页表项另经光圈页表换算，见同一段文档的"渲染页表的页表项对光圈页的换算"。

未就绪时光圈段描述按基址 0、256 MiB 上报，段选择表与就绪时同一份。

`vop_mmu` 的页表没建（接管时跳过或失败）时，`RkgDxgkCreateAllocation` 在抄表之后把 `AccessedPhysically` 清 0，`ExplicitResidencyNotification` 一起清 0（WDK 规定后者只能与前者同置）。原因：没有页表时 `MAP_APERTURE_SEGMENT` 无处可写，渲染页表也无法把段 1 的页地址换成物理页，而 `DxgkDdiBuildPagingBuffer` 只能回"缓冲不够"一类的失败，VidMm 会认为映射已经生效。清掉这一位之后，VidMm 把主表面与可显示候选放进隐式系统内存段，渲染页表项是物理页号，渲染不受影响；这些分配不能上屏，翻页在光圈未就绪时本来就被拒绝。第一次写一行 `W`（分配序号、主表面与可显示标志、格式、私有标志、进程、就绪位），之后只计数。页表在而就绪为 0（显示引擎复位期间）不清：那时 `MAP` / `UNMAP` 仍然写表。扫描测试分配在未就绪时已被拒绝，不走到这一步。

### 段的选择

段选择的输入是主表面、可显示候选、可显示候选带 `F_NO_CPU_VISIBLE`、`GpuDisplay`、`vop_mmu` 是否就绪，以及共享表面的换算格式与布局。它是分配上报表的第一步。

`vop_mmu` 就绪后全部可上屏的分配都放段 1 / `0x1`、`CpuVisible` 恒 1，段选择表只有一行：

| 条件 | 段 | 读/写集合 | `CpuVisible` |
|---|---|---|---|
| 普通分配、主表面、可显示候选、`F_SCANOUT_TEST` | 1（光圈段） | `0x1` | 1 |

- 可显示候选按换算格式与布局分档：8 位三种格式（21、22、32）线性与 AFBC 都可扫描；10 位（`A2B10G10R10` = 31）只在 AFBC 布局时可扫描；NV12 与 YUY2（四字符码）只在线性时可扫描；其余格式（P010、AFBC 布局的 NV12 与 YUY2、没有描述的 0）一律降回普通共享并写 `Demoted`。布局取 `RKG_DISP_SEG_IN.Layout`（0 线性、1 AFBC）：建分配时把共享表面的真实布局填进这个字段，线性与没有描述都是 0，见"共享表面的描述"一节。线性 NV12、YUY2 能上屏是因为 VOP2 的 Esmart 窗口直接扫描这两个格式；P010 是 16 位容器，窗口只读 8 位与瑞芯微紧凑 10 位。
- 位号 = 段号 − 1。`PreferredSegment.SegmentId0` 用段号本身。
- 驱逐集合恒 0。光圈段本身就是系统内存段，没有驱逐传输通道。
- 测试分配放光圈段，驻留即映射；不再要求预留连续内存块。
- 不能扫描的格式照样放段 1，翻页时由分配核对拒绝或降级，`Demoted` 只影响优先级与日志。
- 3.0 起主表面的 `CpuVisible` 判定保留在 `RkgDdiLevelAllocCpuVisible`（`driver/ddilevel.h`）；`F_NO_CPU_VISIBLE` 不再改变段与可见性。

### 初始优先级

驱动建每个分配时都填 `DXGK_ALLOCATIONINFO.AllocationPriority`，只取两个值：`0x78000000`（NORMAL）与 `0xA0000000`（HIGH）`[SDK: d3dkmddi.h:3948、:3971]`。

| 分配 | 初始优先级 | 判断 |
|---|---|---|
| 主表面 | HIGH | 带 `F_SCANOUT`（`0x0008`），或标准分配类型 1（`SHAREDPRIMARYSURFACE`） |
| 能扫描的可显示分配 | HIGH | 带 `F_DISPLAYABLE`（`0x0020`），格式与布局可扫描（放在光圈段） |
| 其余分配 | NORMAL | 以上几条都不满足；只带 `F_SCANOUT_TEST` 的测试分配也取 NORMAL |

- 主表面在显示开关为 0 时仍是主表面，取 HIGH。
- 判定写成纯函数（`RkgpuAllocPriority`），驱动与主机单测用同一份；测试分配取 NORMAL。
- 原因：这两种分配被换出时，画面要等它换回，代价最大。显存紧张时系统按优先级决定换出顺序，取 HIGH 让它们优先留在显存里。
- 系统在 `CreateVidMmAllocations` 里查这个字段，为 0 时记一条诊断事件，文字是 `KMD should set a non-zero initial priority for allocations.`。系统只记事件，不改分配。
- 用户态驱动或应用之后改优先级不经这里，驱动不处理。

### 上报 VidMm 的标志

- 以下各项都取自分配上报表，跨适配器标准分配（GDI 子类型 7、8）的两项例外写在各条里。
- `FlagsWddm2.CpuVisible` 按段选择的 `CpuVisible` 列；测试分配恒 1；`vop_mmu` 就绪时全部为 1。
- `FlagsWddm2.Cached` 为 0，CPU 映射为写合并。例外：跨适配器堆（GDI 子类型 7、8，格式 `UNKNOWN`）报 1，后备是应用的可缓存内存。
- `FlagsWddm2.PermanentSysMem`：测试分配为 1；主表面与能扫描的可显示候选为 0；其余在资源分配为 0、其余为 1。例外：跨适配器标准分配恒 0，dxgmms2 要求跨适配器分配可共享，而可共享的分配不许带这一位。
- 两项例外的依据与跨适配器堆的整条路径见[标准分配的设计](../standard-allocations/design.md#跨适配器分配)。
- `FlagsWddm2.AccessedPhysically`：主表面、格式可扫描的可显示候选与 `F_SCANOUT_TEST` 置 1（驻留即映射进光圈）。`FlagsWddm2.ExplicitResidencyNotification` 只有 `F_SCANOUT_TEST` 置 1。
- 其余 `FlagsWddm2` 位为 0，包括 `ExistingSysMem`：内核驱动的入参里没有已有内存的地址。

## KMD-MEM-ALLOC-LIFE 打开、关闭、销毁与引用计数

### 打开

1. 从 `hDevice` 取设备对象，确认两个句柄回调可用。
2. 每个打开项用 `DxgkCbAcquireHandleData` 取回 dxgkrnl 存下的 `hAllocation`，`Type = DXGK_HANDLE_ALLOCATION`，`DeviceSpecific = 0`。
3. 认出 `RKG_ALLOC` 后先加一个设备侧引用，再当场 `DxgkCbReleaseHandleData` 还 dxgkrnl 的 rundown。
4. 建 `RKG_ALLOC_OPEN`，写回 `hDeviceSpecificAllocation`；取不到或内存不足时回滚本次已建的打开项。

取句柄只能用 `DxgkCbAcquireHandleData` 与 `DxgkCbReleaseHandleData`；`DxgkCbGetHandleData` 对 WDDM 2.0 及以上的适配器回 `NULL`，规则见 [paging-segments.md 的"分配"一节](../../../external/dxgkrnl/paging-segments.md#分配)。

### 关闭与销毁

- `CloseAllocation` 逐个释放 `RKG_ALLOC_OPEN`，放掉它持有的引用。不认识的句柄计 `bad_handle` 后跳过。
- `DestroyAllocation` 只放创建引用。`Destroyed` 用一次原子交换防止同一句柄重复销毁；`DestroyResource` 与 `hResource` 只记日志。
- 带 `RKG_ALLOC_PRIV_F_SHARE_KMD` 的分配（`KmdShared` 为 1）在放引用之前先从适配器的共享后备存储链上摘掉、清地址：持 `Dev->Bstor.Lock` 摘链、释放节点，之后取用函数找不到它。摘链在[共享后备存储](../shared-backing-store/design.md)的 `RkgBstorOnDestroy` 里。
- 引用归零时清魔数、放归属进程的 VM 引用、释放对象，计入 `freed`。

### 引用计数规则

| 事件 | 引用变化 |
|---|---|
| `CreateAllocation` 成功 | +1（创建引用） |
| `OpenAllocation` 每一项成功 | +1（设备侧引用） |
| `CloseAllocation` 每一项 | −1 |
| `DestroyAllocation` 每一项 | −1 |
| 归零 | 释放 `RKG_ALLOC` |

- 系统的正常顺序是 Create → Open（Create 型）→ … → Close → Destroy，见 [paging-segments.md 的"分配"一节](../../../external/dxgkrnl/paging-segments.md#分配) `[推断]`。驱动这边顺序反过来也安全，谁最后放引用谁释放。
- 标准分配的引用规则与 UMD 分配相同。

### 归属进程与计数

- 建分配时记下发起进程与它的 VM 引用。销毁时按这个归属进程计数，不按调用 `DestroyAllocation` 的当前进程；归属进程已销毁时不计，记一行 'W' 写明原因与两个进程号。
- 建、开、关按本次调用定位到的进程计数。
- 每个进程的计数在 `RKG_PROCESS` 里，全局计数在 `RKG_DIAG` 里。判定在共享头的 `RkgpuAllocAcctCharges`（纯逻辑），有主机单测。

## KMD-MEM-ALLOC-SURF 共享表面的描述

- 只在恰好一个分配时读 `DXGKARG_CREATEALLOCATION.pPrivateDriverData` 里的 `RKG_SURF_PRIV`。UMD 的共享资源是一资源一分配。
- `Flags.Resource` 置位时这一份是资源级私有数据，照下面的规则核对与记录。
- 设备分配（`Flags` 全 0，不属于任何资源 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_createallocation.md 的 Flags]）：只有私有数据以 `RKG_SURF_PRIV` 的魔数开头时才按同一规则核对与记录，其余照旧不看、不写日志。用途是 D3D12 用户态驱动的 Blt 呈现中转资源：它没有运行时资源，表面描述只能经设备分配的这一份私有数据交下，Blt 类呈现与 `DescribeAllocation` 都按它取宽高、行距与格式（[翻页呈现 › Blt 呈现](../../../d3d12/present/flip-present/design.md#blt-呈现)）。
- 先拷到栈上，再按魔数、版本、宽高、单 mip、单数组元素、无多重采样、格式、修饰符、行距与分配大小校验（`RkgSurfValidate`，`driver/surfdesc.h`）。两种布局都按不可信输入核。
- 合格时记 `Surf`（DXGI 原值）、宽、高、`D3DDDIFORMAT`、行距、布局（0 线性、1 AFBC）与两平面格式的色度起点（`ChromaOffset`）。
- NV12（DXGI 103）与 P010（DXGI 104）共享表面：只收线性修饰符、单层、单 mip；宽高为偶数；行距不小于亮度一行的字节数（NV12 为宽、P010 为宽 × 2）且不超过上限；总长不超过分配大小。布局纯函数 `RkgSurfYuvLayout`（`surfdesc.h`）：对齐高度在 `BindFlags` 带 `BIND_DECODER`（0x200）时为 align(高, 64)，否则 = 高；色度起点 = 行距 × 对齐高度；两平面总长 = 色度起点 + 行距 × 对齐高度 ÷ 2；带 `BIND_DECODER` 的 P010 另有紧凑区（解码单元写 RK 紧凑 10 位，用户态驱动每帧再转成 P010），紧凑行距 = align(⌈宽 × 10 ÷ 8⌉, 256)，紧凑区长 = 紧凑行距 × 对齐高度 × 3 ÷ 2，接在色度平面之后、计入总长。与 D3D 用户态驱动建视频格式资源的布局同一公式，两端单测按同一组十四种尺寸（两种格式各七种）核对（1920×1080 NV12 着色器资源 + 渲染目标、行距 2048：色度 2 211 840、总长 3 317 760；带 `BIND_DECODER`：对齐高 1088、色度 2 228 224、总长 3 342 336；1920×1080 P010 解码表面、行距 3840：色度 4 177 920、紧凑行距 2560、总长 10 444 800）。`D3DDDIFORMAT` 取四字符码 `MAKEFOURCC('N','V','1','2')` 与 `MAKEFOURCC('P','0','1','0')`（`D3DDDIFORMAT` 枚举里没有这两项，YUV 格式按四字符码写，同枚举里的 `D3DDDIFMT_YUY2`）。NV12、P010 的纹理数组与 AYUV 不描述。
- YUY2（DXGI 107）共享表面：打包 4:2:2、单平面，色度与亮度在同一个 32 位样本里交错。只收线性修饰符、单层、单 mip；宽为偶数（一个样本含一对像素）；行距不小于宽 × 2 且不超过上限；行距 × 高不超过分配大小。描述格式为 `MAKEFOURCC('Y','U','Y','2')`（与 `D3DDDIFMT_YUY2` 同值），色度起点为 0（没有独立的色度平面）。行距由创建方写进 `RKG_SURF_PRIV.Pitch`，内核不重算。
- `Modifier` = 0 的线性路径：不合格或没有私有数据时只记限频日志，创建仍然成功。原因：描述只影响 Present 前的 `DescribeAllocation`；拒建会破坏既有分配路径。
- `Modifier` 不为 0（AFBC）而核对不合格时拒绝建分配（`STATUS_INVALID_PARAMETER`）。日志写出分配、`Modifier`、格式、行距、分配大小与 `RkgSurfValidate` 的原因串：每种原因第一次写全（原因串变化时再写一行），之后只计数并每 64 次重报一行。理由：AFBC 是 UMD 显式声明的新布局，尺寸核错会让扫描越过分配读别的内存，不能按"只不描述"放行。
- `DescribeAllocation` 对标准分配与带共享表面描述的分配回宽、高、格式、无多重采样、刷新率、`PrivateDriverFormatAttribute = 0`、`Rotation = -1`；其余分配回 `STATUS_NOT_SUPPORTED`。NV12、YUY2 共享表面是视频帧、不作主表面，描述行按普通分配限频（前 16 次逐条，之后每 256 次一条），其余共享表面每一次都记。
- 共享表面的刷新率按分配的宽高从当前提交模式取；标准分配类型 1 用创建时记的值；显示开关都不设时回 0/0。
- `Rotation` 回 -1 表示不报：系统把这一格与显示模式记的旋转逐值比较，-1 时整体跳过。驱动在描述这一刻无法取得这次请求的角度，主表面在内存里也从不旋转。

### AFBC 布局的核对与去向

- 布局由 D3D 用户态驱动定：主表面与可显示资源显式给修饰符、按 panfrost 的 AFBC 布局算长度与行距，把 `RKG_SURF_PRIV.Modifier`、`Pitch` 与其余表面描述交给内核；内核只认一种修饰符并按同一个公式核对（`docs/display/mpo/cluster-afbc/`）。
- 只认 `RKG_SURF_MOD_AFBC` = `0x0800000000000051`（`16×16 | YTR | SPARSE`）与线性 `RKG_SURF_MOD_LINEAR` = 0，两个常量在 `rk3588gpu_wddm.h`。其余修饰符（带 `SPLIT`、`TILED`、32×8、`DRM_FORMAT_MOD_INVALID` 等）一律拒绝并写原因。VOP2 不支持 `TILED`、`SC` 与 32×8，扫描用的分配不能交给 panfrost 自选修饰符（见 `docs/display/mpo/cluster-afbc/`）。
- 尺寸纯函数 `RkgSurfAfbcSize`（`surfdesc.h`）：`Wb = ⌈宽 ÷ 16⌉`、`Hb = ⌈高 ÷ 16⌉`；头长 = `Wb × Hb × 16` B；头的行距 = `Wb × 16` B；数据区偏移 = 头长向 128 B 对齐；数据区长 = `Wb × Hb × 1024` B；总长 = 数据区偏移 + 数据区长；`Pitch` = `Wb × 64` B。全用 64 位乘法 `[参考: mesa src/panfrost/lib/pan_afbc.h、src/panfrost/lib/pan_mod.c]`。
- 核对口径：DXGI 格式是 `B8G8R8A8`（87）、`B8G8R8X8`（88）、`R8G8B8A8`（28）、三者的 `_SRGB`（91、93、29）或 `R10G10B10A2`（24）；单 mip、单层、单采样；`Pitch` 等于 `Wb × 64`；分配长度不小于总长（不要求相等，分配按 4 KiB 取整）。逐条不合格写清是哪一条：修饰符不认识、格式不能 AFBC、行距不等于 `Wb × 64`、分配短于总长。
- 七组算例（宽×高 → 行距 / 头长 / 总长）：1920×1080 → 7 680 / 130 560 / 8 486 400；3840×2160 → 15 360 / 518 400 / 33 696 000；2560×1440 → 10 240 / 230 400 / 14 976 000；1280×720 → 5 120 / 57 600 / 3 744 000；1366×768 → 5 504 / 66 048 / 4 293 120；17×17 → 128 / 64 / 4 224；16×16 → 64 / 16 / 1 152 `[推断：按上一条公式算出]`。内核与 mesa 的主机单测抄同一组数。
- 布局记进 `RKG_ALLOC.Layout`；`RkgAllocQueryFlip` 把它填进翻页快照 `RKG_DISP_FLIP_ALLOC.Layout`（原补齐字段 `Reserved` 改名），供后续翻页改动按布局选写表；建分配时同一份布局填进选段输入 `RKG_DISP_SEG_IN.Layout`（没有描述时为 0），`RkgDispCalcAllocSegPlan` 因此对格式 31 只在 AFBC 时当可扫描、对 NV12 与 YUY2 只在线性时当可扫描。这些字段的消费者（10 位主表面的选段、AFBC 写表）在显示输出模块；本模块提供布局、尺寸，并负责把布局填进选段输入。
- 多平面一次提交的写入上限是 `RKG_DISP_MPO_FLIP_WRITES` = 33（`dispout_mpo.h`），AFBC 写表的笔数按 33 核对。

## KMD-MEM-ALLOC-RES 驻留与查询

- `NOTIFY_RESIDENCY` 由 `BuildPagingBuffer` 生成记录时调用，只做簿记，没有硬件动作。
- 不是本驱动的句柄：计 `residency_foreign`，限频记日志，回 `FALSE`。
- 本驱动的分配：用原子交换更新 `Resident`；驻留时记 `ResSeg` 与 `ResAddr`。
- 段号取系统在驻留通知里给的 `PhysicalAddress.SegmentId` [SDK: shared/d3dkmddi.h:4754-4763]。段号不在本分配的段集合里时（不应发生）照记系统给的值，第一次写一行 'W'，之后只计数。
- `F_SCANOUT_TEST` 的分配另把段内地址和段号写进设备的 `TestAllocAddr` / `TestAllocSeg` 字段，先写地址后写段号。
- `RkgAllocQuery` 给分页引擎返回尺寸、独占 VM 序号、BO 标志、私有标志、驻留位与上报 VidMm 的段集合。它不拿锁、不记日志、不计数。
- `RkgAllocQueryFlip` 给翻页路径返回分配记录快照（是否为扫描主表面、私有标志、段集合、布局、色度起点等），可在 DIRQL 调用：不拿锁、不分配、不写日志。快照 72 字节：布局字段由原补齐字段 `Reserved` 改名而来，其后的 `ChromaOffset` 是两平面格式（NV12、P010）的色度平面在分配内的偏移（单平面格式与 YUY2 为 0）。快照的段集合由 `RkgDispCalcMpoAllocScannable` 判这份分配能不能按光圈地址上屏。

## 并发、IRQL 与加锁

| 入口 | IRQL | 说明 |
|---|---|---|
| 五个分配 DDI | PASSIVE | 头文件要求；实现不提升 IRQL `[SDK: d3dkmddi.h:4002-4011、:4215-4234、:4130-4139、:1274-1283、:1293-1302]` |
| `RkgAllocQuery`、`RkgAllocNoteResidency` | PASSIVE | 会解引用可能是外来内核指针的句柄 |
| `RkgAllocQueryFlip` | DISPATCH 至 DIRQL | 只读非分页池里的记录 |

- 不拿锁。`RKG_ALLOC` 的大多数字段创建后只读；`Ref`、`Resident`、`Destroyed` 用原子操作，`RKG_DIAG` 计数用 `InterlockedIncrement`。
- `ResSeg`、`ResAddr` 只在驻留路径写，且只在 `Resident = 1` 时写。发布次序：`RkgAllocNoteResidency` 先写这两项，最后用 `InterlockedExchange`（完整屏障）写 `Resident`；读方 `RkgAllocQueryOpen` 先以获取语义（`ReadAcquire`）读 `Resident`，再读这两项。读到 `Resident = 1` 时两项是同一次驻留的值。撤下时只清 `Resident`，两项保留"最近一次驻留"的值。
- 句柄识别先查池范围与 8 字节对齐，再解引用读魔数和所属适配器。读外来指针的魔数可能触碰分页池，因此除翻页查询外只能在 PASSIVE 调用。
- 分页记录在生成时查询分配属性，执行时不访问 `hAllocation`。

## 依赖

- 依赖 dxgkrnl 的句柄取回回调，见"打开"。
- 依赖 `vop_mmu` 的页表：页表建好时上屏分配置 `AccessedPhysically`、进光圈段；页表没建时不置，上屏分配只进隐式系统内存段。
- 依赖显示输出缓存 `GpuDisplay`，本模块只读开关结果。
- 被[GPU 页表与分页操作](../page-tables/README.md)依赖：生成页表记录时查分配属性与驻留通知。
- 被[扫描与翻页](../../../display/scanout/README.md)依赖：翻页时读分配记录快照。
- 与[标准分配](../standard-allocations/README.md)共用私有数据结构，见该模块。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只建簿记对象，不分配页、不记配额 | 后备页由 VidMm 管理，WDDM 分配的页生命周期不归内核驱动 | 驱动自建页池与配额 | 维护者决定 |
| `RKG_ALLOC` 与 `RKG_BO` 分开 | WDDM 分配与内核缓冲的创建者、生命周期和地址来源不同 | 复用 `RKG_BO` | 维护者决定 |
| 句柄用对象指针加魔数 | 无全局表、无锁，识别是 O(1) | 全局句柄表加锁查找 | 维护者决定 |
| 创建引用加每次打开引用 | 同一分配可被多个设备或进程打开 | 只在 Create/Close 计数 | 维护者决定 |
| `CpuVisible` 只在光圈段的分配上报 1 | 光圈段里 `CpuVisible = 0` 的分配被系统拒绝，见[系统规则](../../../external/dxgkrnl/paging-segments.md#分配) | 按 `F_NO_CPU_VISIBLE` 报 0 | 维护者决定 |
| 资源分配和主表面报 `PermanentSysMem = 0` | 与共享类内部位的组合被 VidMm 拒绝，见[系统规则](../../../external/dxgkrnl/paging-segments.md#分配) | 所有分配恒报 1 | 维护者决定 |
| 驱逐集合恒 0 | 光圈段自身就是系统内存段，没有驱逐传输通道 | 用读集合当驱逐集合 | 维护者决定 |
| `vop_mmu` 就绪后全部可上屏的分配放光圈段 | 光圈段映射的是散页，驻留时把页写进 IOMMU，不再需要连续内存与 CPU 拷贝；调整窗口时也不搬 | 就绪时仍把主表面钉在退役连续块上 | `docs/kmd/memory/scanout-segment/design.md` |
| 就绪时主表面与可扫描的可显示候选报 `AccessedPhysically` | GpuMmu 下 VidMm 只对带这一位的分配给光圈地址，不带时换入隐式系统内存段、翻页地址 0/0（开发板实测） | 沿用 WDK 的"主表面显示时映射" | 开发板实测；`docs/kmd/memory/scanout-segment/design.md` |
| 就绪时 `F_NO_CPU_VISIBLE` 不再改变段与可见性 | 光圈段是系统内存，分配天然对 CPU 可见；共享可显示缓冲放进光圈段也不再撞 dxgmms2 的集合检查 | 保留修正档的"只放退役段、报 0" | 代码 |
| 初始优先级按是否上屏分两档 | 主表面与光圈段里的可显示分配被换出时，画面要等它换回，代价最大；其余分配换出不直接影响画面 | 全部报同一个值，或按进程、按分配大小分档 | 维护者决定 |
| 线性修饰符（`Modifier` = 0）的共享表面描述不合格不拒建；AFBC 修饰符不为 0 而不合格时拒建 | 线性是既有分配路径，拒建会破坏它；AFBC 是 UMD 显式声明的新布局，尺寸核错会让扫描越过分配读别的内存 | 两种布局合用同一条规则（一律拒建，或一律不拒建） | 代码 |
| `DescribeAllocation` 只回标准分配和共享表面 | 只有这两类有可信的表面描述 | 给普通分配编一个描述 | 代码 |
| 共享表面回现算的刷新率、`Rotation` 回 -1 | 系统拿这两项核对显示模式；回 0/0 或具体角度会让模式设置失败 | 刷新率恒 0/0、旋转按最近一次提交回 | 维护者决定 |
| 驻留只簿记 | 分配常驻系统内存，换入换出由 VidMm 决定，无硬件动作 | 在通知里搬页或改页表 | 代码 |
| 销毁计数记到归属进程 | 系统在别的进程上下文里销毁分配，按当前进程记会记错 | 按 `DestroyAllocation` 的当前进程记 | 代码 |

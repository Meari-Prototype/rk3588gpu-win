# 标准分配的设计

## 私有数据结构

`RKG_STD_ALLOC_PRIV` 共 88 B，前 48 B 就是 `RKG_ALLOC_PRIV2`。

| 字段 | 内容 |
|---|---|
| `Priv2` | `RKG_ALLOC_PRIV2`：`Magic = 'AKGR'`、`Version = 2`、`Flags` 为 0（跨适配器堆为 `F_UNCACHED`）、`BoFlags = 0`、`ExclusiveVmSeq = 0`、`Label = 0`、`Size` 见"尺寸与格式规则"、`Alignment = 0`、`Reserved = 0` |
| `StdMagic` | `'RKGS'` = `0x53474B52`，`CreateAllocation` 用它认出标准分配 |
| `StdType` | `D3DKMDT_STANDARDALLOCATION_TYPE`，1～4 |
| `Width`、`Height` | 像素 |
| `Format` | `D3DDDIFORMAT` 数值。暂存表面固定 `X8R8G8B8` |
| `Pitch` | 字节行距，256 B 对齐 |
| `GdiType` | `D3DKMDT_GDISURFACETYPE`，只有类型 4 填 |
| `RefreshNumerator`、`RefreshDenominator` | `D3DDDI_RATIONAL` 的分子与分母，只有类型 1 填 |
| `Reserved` | 0，补齐到 88 B |

- 结构与 `RKG_STD_PRIV_MAGIC` 定义在 `driver/stdalloc.h`，字段宽度固定（`uint32_t`），不依赖 WDK 头。内核驱动、主机单测与 D3D12 用户态驱动包含同一份头文件：用户态驱动打开跨适配器堆时按这个布局读第一项分配的私有数据（见下文"之后的路径"）。
- 结构大小与字段偏移由编译期断言守住：`StdMagic` 在偏移 48，紧跟 48 B 的 `Priv2`；`GdiType` 在偏移 72；总大小 88 B。
- 把 `Priv2` 放在开头，是因为 dxgkrnl 把同一份数据交给 `CreateAllocation`，那边按普通分配的规则取尺寸与对齐。

## 调用流程

1. dxgkrnl 问私有数据：只问大小时 `pAllocationPrivateDriverData = NULL`，第二趟才带缓冲。两趟协议见 [paging-segments.md 的"分配"一节](../../../external/dxgkrnl/paging-segments.md#分配)。
2. 驱动按 `StandardAllocationType` 从联合体取出宽高、格式、刷新率或 GDI 子类型。
3. 按 `stdalloc.h` 的 `RkgStdPlan` 判定并算行距与大小（判定次序见"尺寸与格式规则"）。不受理时写一行原因，回 `STATUS_INVALID_PARAMETER` 或 `STATUS_NOT_SUPPORTED`。两趟用同一规则，结果相同。
4. 第一趟（缓冲为空）：只回 `AllocationPrivateDriverDataSize = 88` 与 `ResourcePrivateDriverDataSize = 0`，不改联合体里的入参结构。WDK 原文："the KMD shouldn't change the contents of the standard allocation structure in the union … to obtain the required sizes of the buffers" `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_getstandardallocationdriverdata.md:110]`。
5. 第二趟（缓冲非空）：先核对调用方给的 `AllocationPrivateDriverDataSize`。小于 88 B 时写一行原因（字段 `AllocationPrivateDriverDataSize`、取值、原因），回 `STATUS_INVALID_PARAMETER`，不写缓冲、不写行距、不改两个出参大小。够 88 B 时类型 2、3、4 把行距写回调用者的结构（类型 1 没有 `Pitch` 字段），填 `RKG_STD_ALLOC_PRIV` 并写进缓冲；缓冲大于 88 B 时只写前 88 B。
6. `CreateAllocation` 收到同一份数据，按 `StdMagic` 认出标准分配，核对之后把 `StdType`、宽、高、格式、行距、刷新率记进 `RKG_ALLOC`。核对见"建分配时核对私有数据"。
7. `CreateAllocation` 按 `Flags.Resource` 报 `PermanentSysMem = 0`，并报 `CpuVisible = 1`，不受 3.0 那条"段集合须含光圈段"的规则影响。跨适配器分配另有规则，见"跨适配器分配"。
8. `DescribeAllocation` 对 `StdType` 非 0 的分配回宽高格式；刷新率只有类型 1 非 0。

- 第二趟把 `AllocationPrivateDriverDataSize` 当入参读：系统在两趟之间把第一趟回的大小填回这一格。微软样例在第二趟断言它等于第一趟回的大小 `[参考: ext-src/graphics-driver-samples/render-only-sample/roskmd/RosKmdAdapter.cpp:1855-1857]`；WDK 说明页把这一格标为 `[out]`，没有写第二趟的入值 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_getstandardallocationdriverdata.md:88]`，dxgkrnl 一侧的反汇编未核实 `[推断]`。
- 拒绝行按原因分项：每种原因只在第一次写全对象、字段与取值，此后只计数；几种原因交替出现时各自仍只写第一次。第二趟缓冲过小是其中一种原因。

## 各类型

| `StandardAllocationType` | 值 | 输入结构 | 格式 | 行距出参 | 备注 |
|---|---|---|---|---|---|
| `SHAREDPRIMARYSURFACE` | 1 | `pCreateSharedPrimarySurfaceData` | 入参给的 `D3DDDIFORMAT` | 无此字段 | 记刷新率；显示开启且 `vop_mmu` 就绪时，`CreateAllocation` 把它当主表面放光圈段 |
| `SHADOWSURFACE` | 2 | `pCreateShadowSurfaceData` | 入参给的 `D3DDDIFORMAT` | 回填 | 开发板观察到的类型，dwm 的影子表面 |
| `STAGINGSURFACE` | 3 | `pCreateStagingSurfaceData` | 固定 `X8R8G8B8` | 回填 | 入参结构没有格式字段 |
| `GDISURFACE` | 4 | `pCreateGdiSurfaceData` | 入参给的 `D3DDDIFORMAT`；子类型 7、8 可为 `UNKNOWN` | 回填 | 记 GDI 子类型；`EXISTINGSYSMEM`（5）拒绝；`TEXTURE_CROSSADAPTER`（7）与系统保留的 `TEXTURE_CPUVISIBLE_CROSSADAPTER`（8）按跨适配器分配受理 |
| 其他值 | 1～4 以外的值（含 0） | 无 | 无 | 无 | 回 `STATUS_NOT_SUPPORTED` |

## 尺寸与格式规则

判定次序（`stdalloc.h` 的 `RkgStdPlan`）：

1. 类型不在 1～4 → `STATUS_NOT_SUPPORTED`；GDI 子类型 5（`EXISTINGSYSMEM`）→ `STATUS_NOT_SUPPORTED`。
2. GDI 子类型 7、8，格式 `UNKNOWN`（跨适配器堆）：高须为 1，宽须为非 0 的 4 KiB 整数倍，否则 `STATUS_INVALID_PARAMETER`。行距 = 宽，大小 = 宽，`Priv2.Flags = F_UNCACHED`。不受 16384 的上限约束。
3. GDI 子类型 7、8，有格式（跨适配器表面）：宽高非 0 且不超过 16384、格式在表内。行距 = `宽 × 每像素字节` 向上对齐到 128 B；大小 = 行距 × 高向上对齐到 4 行。
4. 其余（普通表面）：宽高非 0 且不超过 16384、格式在表内。行距 = `宽 × 每像素字节` 向上对齐到 256 B；大小 = 行距 × 高。

- 大小写进 `Priv2.Size`；`CreateAllocation` 再按 4 KiB 取整。
- 宽或高为 0、超过 16384，或格式不在表内时回 `STATUS_INVALID_PARAMETER`。
- 每像素字节数：4 B 为 A8R8G8B8、X8R8G8B8、A8B8G8R8、X8B8G8R8、A2R10G10B10、A2B10G10R10；2 B 为 R5G6B5、X1R5G5B5、A1R5G5B5；1 B 为 P8、L8、A8；8 B 为 A16B16G16R16F。
- 不认的格式回 0，调用者按 `STATUS_INVALID_PARAMETER` 处理。
- 最大行距 16384 × 8 = 128 KiB，不溢出 32 位；大小用 64 位乘法。

## 建分配时核对私有数据

`StdMagic` 是公开的常量。用户态建分配时可以自己构造 88 B 的私有数据，在偏移 48 处放上它；只认魔数时，驱动会按其中的宽、高、行距与类型建分配，而这些值可以与分配的实际大小无关。因此 `CreateAllocation` 认出魔数之后先把数据拷到本地，再调 `stdalloc.h` 的 `RkgStdPrivCheck`：

1. 用数据里的类型、宽、高、格式与 GDI 子类型重算一次 `RkgStdPlan`（与查询时同一规则）。规则不受理的，按同一原因拒绝。
2. `Pitch` 与重算的行距相同。
3. `Priv2.Size` 与重算的大小相同。
4. `Priv2.Flags` 的 `F_UNCACHED` 位与重算的结果相同（跨适配器堆为 1，其余为 0）。其余标志位不参与核对。

- 任何一条不满足，建分配回 `STATUS_INVALID_PARAMETER`。日志写出字段、取值与原因，以及类型、宽高、格式、行距、大小、标志与进程号；同一原因只写第一次，之后只计数。
- 本驱动在查询时写出的数据由同一规则算出，必然通过。自洽的数据（宽高、行距与大小相符）也通过：它描述的表面不超出分配。
- 不核对 `DXGK_CREATEALLOCATIONFLAGS` 里有没有"标准分配"一位：这个结构只有 `Resource` 等几位，没有这一位 [SDK: shared/d3dkmddi.h 的 DXGK_CREATEALLOCATIONFLAGS]。

## 跨适配器分配

### 系统怎样发来

- D3D12 的 `ID3D12Device3::OpenExistingHeapFromAddress` 与运行时的自动面包屑缓冲经 KMT 建一个 `D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP` 标准分配，KMT 一侧只带字节数 `[SDK: shared/d3dkmthk.h:1514-1524]`。
- dxgkrnl 把它转成 GDI 表面，向本 DDI 查询：子类型 7（`D3DKMDT_GDISURFACE_TEXTURE_CROSSADAPTER`）、宽 = 字节数、高 1、格式 `UNKNOWN`。开发板实测：`type 4 65536x1 fmt 0 gdi type 7`。
- 子类型的数值 `[SDK: shared/d3dkmdt.h:1380-1393]`；结构 `D3DKMDT_GDISURFACEDATA` 的 `Pitch` 是出参，"The driver must return pitch if allocation is CPU visible" `[SDK: shared/d3dkmdt.h:1395-1403]`。

### 约定

| 项 | 取值 | 依据 |
|---|---|---|
| 宽、高、格式的含义 | 格式 `UNKNOWN` 时是线性缓冲：宽 = 字节数，高 1 | 微软样例 `CosKmdAdapter.cpp` 的"DX12 cross-adapter heap"分支按 `Format == D3DDDIFMT_UNKNOWN` 认出，大小 = 宽、行距 = 宽 `[参考: ext-src/graphics-driver-samples/compute-only-sample/coskmd/CosKmdAdapter.cpp:2417-2459]` |
| 堆的行距 | `Pitch = Width` | 同上；宽是 4 KiB 的整数倍，也满足跨适配器 128 B 的行距对齐 |
| 有格式时的行距 | `宽 × 每像素字节` 向上对齐到 128 B（`D3DKMT_CROSS_ADAPTER_RESOURCE_PITCH_ALIGNMENT`） | `[SDK: shared/d3dukmdt.h:2088]`；`[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/using-cross-adapter-resources-in-a-hybrid-system.md:37-38]`；dxgkrnl 在第二趟之后核对这一条（见下） |
| 有格式时的高 | 向上对齐到 4 行（`D3DKMT_CROSS_ADAPTER_RESOURCE_HEIGHT_ALIGNMENT`） | `[SDK: shared/d3dukmdt.h:2092]`；同一篇文档第 39 行 |
| 堆的宽 | 非 0，4 KiB 的整数倍 | 已有系统内存作后备时"must be page aligned and must be a page multiple in size" `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_allocationinfoflags_wddm2_0.md:87]` |
| 堆的高 | 只收 1 | 系统只发高 1；高不为 1 时没有参考说明含义，不猜 `[推断]` |
| 第一趟回什么 | `AllocationPrivateDriverDataSize = 88`、`ResourcePrivateDriverDataSize = 0`，入参结构不改 | `ns-d3dkmddi-_dxgkarg_getstandardallocationdriverdata.md:88、:98、:110`；两个大小不能同为 0（同一文件第 112 行） |
| 第二趟回什么 | 88 B 的 `RKG_STD_ALLOC_PRIV`（`Priv2.Size = 宽`、`Pitch = 宽`、`GdiType = 7`、`Format = 0`、`Priv2.Flags = F_UNCACHED`），`Pitch` 出参 = 宽 | 同上；`CreateAllocation` 按这份数据建分配 |

dxgkrnl 一侧（开发板的 `dxgkrnl.sys` 10.0.26100.9444 反汇编，`DXGDEVICE::CreateStandardAllocation`）：

- 第一趟之后只读两个大小，两个都为 0 时拒绝（triage "Driver returned zero size for pAllocationPrivateDriverData and pResourcePrivateDriverData buffer"）。
- 第二趟之后，对跨适配器请求在格式的每像素字节数非 0 时核对 `Pitch == 宽 × 每像素字节向上对齐到 128`（triage "Driver returned invalid pitch … for the cross adapter allocation width"）；格式 `UNKNOWN` 不核行距。
- 建成之后，GDI 子类型 7 不要求分配报 `CpuVisible`（只对类型 1、2、3、6 与 GDI 子类型 2 要求）。

### 建分配时的标志

`CreateAllocation` 认出跨适配器标准分配（`stdalloc.h` 的 `RkgStdIsCrossAdapter`）之后，在分配上报表的结果上改两项：

| 标志 | 取值 | 理由 |
|---|---|---|
| `PermanentSysMem` | 恒 0，不随 `Flags.Resource` 变 | 开发板的 `dxgmms2.sys` 10.0.26100.9444 的 `VIDMM_GLOBAL::CreateOneAllocation` 要求跨适配器分配"must be shareable and support system memory only"，Shareable、`ExistingSysMem` 都不能与 `PermanentSysMem` 同置（该函数的 triage 串） |
| `Cached` | 跨适配器堆为 1，其余为 0 | 已有内存是应用的可缓存内存；WDK："If the existing memory was mapped cacheable but the driver fails to set the Cached member, the video memory manager cannot ensure data coherency" `[参考: ns-d3dkmddi-_dxgk_allocationinfoflags_wddm2_0.md:73、:89]`。本平台 GPU 与 CPU 缓存不一致，段 1 是非一致的光圈段，合 dxgmms2 "Cached allocations must only support aperture segments on adapters which do not have any cache coherent aperture segments" |
| `CpuVisible` | 1（上报表的结果） | 段 1 是光圈段；微软样例同样报 1 |
| `ExistingSysMem` | 0 | 已有内存的地址由运行时经 `D3DDDI_ALLOCATIONINFO2.pSystemMem` 交给 dxgkrnl `[SDK: shared/d3dukmdt.h:426]`，内核驱动的 `DXGK_ALLOCATIONINFO` 里没有这个地址；微软样例对同一组请求也只报 `CpuVisible` `[参考: CosKmdAdapter.cpp:1038-1043]`。dxgkrnl 怎样把地址交给 VidMm 未查到 `[推断]` |
| 段与段集合 | 段 1，集合 `0x1` | 上报表对非主表面、非可显示候选的结果；满足"support system memory only" |

- 私有数据的 `F_UNCACHED` 让分页引擎把这块分配的叶级页表项写成 GPU 不经缓存。理由：面包屑在设备移除之后由 CPU 读，移除时 GPU 缓存里的数据会丢；GPU 与 CPU 缓存不一致 `[推断]`。
- 建成后另写一行 `std alloc %p (#%ld): cross-adapter gdi type %u heap …`，写出 `flags2`、三个标志、私有标志与段集合。

### 之后的路径

- `OpenAllocation`、`CloseAllocation`、`DestroyAllocation` 与普通分配相同，不看子类型。`DescribeAllocation` 回宽（字节数）、高 1、格式 0。
- 分页：段 1 的分配由 VidMm 给页，分页引擎按 `F_UNCACHED` 写页表项，不区分后备来自哪里 `[推断]`。
- 运行时随后以用户态驱动的 `pfnOpenHeapAndResource` 打开这块分配：资源级私有数据 0 字节，第一项分配的私有数据是本模块写的 88 B `RKG_STD_ALLOC_PRIV`。D3D12 用户态驱动按 `StdMagic`、GDI 子类型 7 或 8、格式 0 认出跨适配器堆，按线性缓冲堆打开，规则见[共享堆与资源的设计](../../../d3d12/sharing/shared-resources/design.md#跨适配器堆)。改这个结构的布局要同时重编用户态驱动。
- 运行时打开之后的完整路径（两种打开 API、三种内存来源、打开出的堆描述、放置缓冲与驻留归属）见[从已有内存建堆](../../../d3d12/memory/existing-heaps/design.md)。

## 并发与 IRQL

- 入口是 PASSIVE `[SDK: d3dkmddi.h:4191-4200]`。
- 不拿锁、不建对象、不改全局状态，只有 DDI 计数加一。
- 同一个分配会被调两次（先问大小，再写数据），两次的输入相同，结果相同。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 表面线性，无 tile | 显示栈要锁表面并由 CPU 读写；私有数据里没有 tile 元数据 | 用 GPU 的 tiled 布局 | 维护者决定 |
| 行距 256 B 对齐 | 与 D3D 用户态驱动共享表面的约定一致；是跨适配器 128 B 约束的整数倍 | 紧行距，或只按 64 B 对齐 | 维护者决定 |
| 私有数据以 `RKG_ALLOC_PRIV2` 开头 | 复用 `CreateAllocation` 的尺寸与对齐规则 | 给标准分配另写一套解析 | `[推断]` 与代码 |
| 尺寸与行距由内核驱动计算 | dxgkrnl 只要求驱动给描述，尺寸必须与分配大小一致 | 信调用者给的尺寸 | 维护者决定 |
| 建分配时按同一规则重算并核对带魔数的私有数据 | 魔数是公开常量，用户态也能带上；不核对时宽高、行距可以与分配大小无关 | 只认魔数 | 代码：`RkgStdPrivCheck`（`driver/stdalloc.h`） |
| 暂存表面固定 `X8R8G8B8` | 该类型没有格式入参，WDK 规定用这个格式 | 从调用者的其他字段猜格式 | `[SDK: d3dkmdt.h:1357-1359]` |
| 拒绝 `EXISTINGSYSMEM` | 需要已有系统内存后备的路径，本驱动没有实现 | 接受后按普通分配处理 | 维护者决定 |
| GDI 子类型 7、8 单独成支，格式 `UNKNOWN` 按跨适配器堆受理 | 系统为 D3D12 的已有堆专门用这一组描述；按普通 GDI 表面核对会因宽上限与格式 0 拒绝 | 放宽普通表面的上限；继续拒绝 | 微软样例 `CosKmAdapter::GetStandardAllocationDriverData` 的跨适配器分支；开发板实测 |
| 第一趟不改入参结构 | WDK 明文规定 | 两趟都写 `Pitch` | `ns-d3dkmddi-_dxgkarg_getstandardallocationdriverdata.md:110` |
| 第二趟先核对缓冲长度，不足 88 B 时拒绝 | 系统把第一趟回的大小填回这一格，但它是调用方给的数，不核对时整块 88 B 会写到缓冲之外 | 不看长度直接写 | 微软样例在第二趟断言这一格等于第一趟回的大小；WDK 未把这一格写成入参，`[推断]` |
| 跨适配器堆报 `Cached`、GPU 侧不经缓存 | 后备是可缓存的应用内存，平台不一致；面包屑要在移除后可读 | 照微软样例不报 `Cached` | WDK `ExistingSysMem`、`Cached` 的说明；`[推断]` |
| 拒绝 1～4 以外的类型（含 0） | 不在已实现的范围 | 全部返回成功 | 维护者决定 |
| 宽高上限 16384 | 与 D3D 用户态驱动的 `RKG_SURF_MAX_DIM` 一致，避免乘法溢出 | 不设上限 | 维护者决定 |
| 不建对象、不取引用 | 生命周期从 `CreateAllocation` 开始，由那边建簿记 | 在 `GetStandardAllocationDriverData` 时预建 `RKG_ALLOC` | 维护者决定 |
| 资源级私有数据大小回 0 | 标准分配的全部信息都在分配级私有数据里 | 再复制一份资源级数据 | 维护者决定 |

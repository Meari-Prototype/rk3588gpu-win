# 缓冲资源的设计

本文件写缓冲描述、分配信息、放置偏移、缓冲地址、缓冲对象的建删规则与五个资源查询。纯函数的接口与拒绝的原因短语见 [reference.md](reference.md)。

## 概述

D3D12 运行时经 `pfnCreateHeapAndResource_0109` 传入 `D3D12DDIARG_CREATERESOURCE_0109`，字段依次是放置信息 `ReuseBufferGPUVA`、`ResourceType`、`Width`、`Height`、`DepthOrArraySize`、`MipLevels`、`Format`、`SampleDesc`、`Layout`、`Flags`、`InitialBarrierLayout`、行主序布局指针、采样器反馈区域、可转换格式表与 `CreateAtVirtualAddress` [SDK: um/d3d12umddi.h:13413-13436]。缓冲（`D3D12DDI_RT_BUFFER`，取值 1）[SDK: um/d3d12umddi.h:391-397]由本模块建立；纹理归纹理模块（[纹理资源](../../textures/texture-resources/README.md)），两种资源共用一个对象结构，入口按 `ResourceType` 分派。

`src/panfrost/d3d12/d3d12_resource_rules.h` 收下与设备无关的判定，调用方拿结果去建 PanVK 缓冲与回答查询。纯函数不建对象、不做系统调用、不写日志；拒绝时把字段名、该字段的原值与原因短语交给调用方。

## 校验规则

校验次序固定：`ResourceType`、`Width`、`Height`、`DepthOrArraySize`、`MipLevels`、`Format`、`SampleDesc`、`Layout`、`Flags`、可转换格式表。一处的拒绝不再看后面的字段。`CreateAtVirtualAddress` 不在这里校验：缓冲可以建在给定的 GPU 地址上，地址的判定见[缓冲对象](#缓冲对象)的建立次序。

| 字段 | 接受的取值 | 拒绝原因（`reason`） | 依据 |
|---|---|---|---|
| `ResourceType` | 1（`D3D12DDI_RT_BUFFER`） | `is not D3D12DDI_RT_BUFFER` | 本函数只校验缓冲；其余类型在入口分派到纹理模块 [SDK: um/d3d12umddi.h:391-397] |
| `Width` | 1～`0xFFFF0000` | `is not in 1..0xFFFF0000 (UINT32_MAX, the single VkBuffer limit, rounded down to 64 KiB)` | 缓冲的字节数；上限是单个 VkBuffer 的上限 `UINT32_MAX`（PanVK 的 `PANVK_MAX_BUFFER_SIZE`）向下取整到 64 KiB：缓冲按 64 KiB 取整后放进放缓冲的堆的一个 VkBuffer（[GPU 地址](../gpu-va/README.md)与[内存对象互通](../memory-interop/README.md)） |
| `Height` | 1 | `is not 1` | 缓冲没有第二维 [SDK: um/d3d12umddi.h:13418] |
| `DepthOrArraySize` | 1 | `is not 1` | 缓冲只有一层 [SDK: um/d3d12umddi.h:13419] |
| `MipLevels` | 1 | `is not 1` | 缓冲没有 mip [SDK: um/d3d12umddi.h:13420] |
| `Format` | `DXGI_FORMAT_UNKNOWN`（0） | `is not DXGI_FORMAT_UNKNOWN` | 缓冲不带格式；格式由视图给出 [推断] |
| `SampleDesc.Count` | 1 | `is not 1` | 缓冲不做多重采样 [推断] |
| `SampleDesc.Quality` | 0 | `is not 0` | 同上 |
| `Layout` | 1（`D3D12DDI_TL_ROW_MAJOR`） | `is not D3D12DDI_TL_ROW_MAJOR` | 缓冲按行主序；平铺布局归纹理 [SDK: um/d3d12umddi.h:190-196] |
| `Flags` | 0 与头文件里定义过的位的任意组合，采样器反馈位除外（这一位只对纹理），另收紧密对齐位 `D3D12DDI_RESOURCE_FLAG_0111_USE_TIGHT_ALIGNMENT`（0x8000） | `has unknown bits`；缓冲带 `SAMPLER_FEEDBACK` 位时另写原因 | 已知位见 [SDK: um/d3d12umddi.h:371-389]；头文件里没有的位可能表示本驱动没有实现的用途。紧密对齐位见[紧密放置对齐](../../textures/tight-alignment/design.md) |
| `CreateAtVirtualAddress` | 任意值，纯函数不校验 | 无 | 能力 1087 报 `RecreateAtTier=1`；非 0 地址的对齐与地址堆范围由建堆入口判，放置缓冲由资源入口核对"堆的地址加偏移等于给定地址"（[堆](../heaps/design.md)的"按给定地址建堆"） |

- 字段的原值按 `unsigned long long` 交给调用方；`Flags` 的原值是整份标志值，不只不合格的那一位。
- 缓冲不能带 `SAMPLER_FEEDBACK`（0x800）位：反馈图是本驱动按纹理建的私有编码图，缓冲没有这一支。带这一位的缓冲在 `Flags` 一项拒绝，原因写出整份标志值。
- `InitialBarrierLayout` 不参与校验：它不是 `D3D12DDI_BARRIER_LAYOUT_UNDEFINED`（0xFFFFFFFF）时只把取值交给调用方记一行，不拒绝 [SDK: um/d3d12umddi.h:10597]。
- 与堆一起建的缓冲不读 `ReuseBufferGPUVA`；放置缓冲在这一栏带基资源的句柄与偏移，堆怎样找到见[堆](../heaps/design.md) 的"放置资源怎样指明堆"，偏移的校验见"放置偏移"。

## 分配信息

`pfnCheckResourceAllocationInfo_0109` 的输出是 `D3D12DDI_RESOURCE_ALLOCATION_INFO_0022` [SDK: um/d3d12umddi.h:4769-4780]、[SDK: um/d3d12umddi.h:13447-13449]。缓冲的填法：

| 字段 | 取值 | 说明 |
|---|---|---|
| `ResourceDataSize` | 不收紧时 `Width` 按 64 KiB 向上取整；收紧时等于 `Width` | 不收紧时与堆的大小同一粒度，便于放进堆 [推断]；紧密对齐按实际大小回答 |
| `ResourceDataAlignment` | 不收紧时 65536；收紧时 `max(AlignmentRestriction, 256)` | 不收紧时 64 KiB [推断]；紧密对齐的放置缓冲对齐上限是 256 字节 |
| `AdditionalDataHeaderSize`、`AdditionalDataSize` | 0 | 缓冲没有附加数据 |
| `AdditionalDataHeaderAlignment`、`AdditionalDataAlignment` | 1 | 不能填 0，原因见"运行时怎样合成大小"；微软的示例驱动对缓冲同样填 1 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:1157-1163] |
| `Layout` | `D3D12DDI_TL_ROW_MAJOR` | 同描述的 `Layout` |
| `MipLevelSwizzleTransition[5]`、`PlaneSliceSwizzleTransition[2]` | 0 | 缓冲没有 mip 与平面 |

`VisibleNodeMask` 不改数据对齐：本驱动只有一个节点。`AlignmentRestriction` 只对带紧密对齐标志的缓冲起作用，见下文的"紧密对齐"；不带这一位的缓冲对齐一律 64 KiB。

所有写分配信息的位置都先调 `d3d12_resource_allocation_info_init`，再填各自的字段：缓冲的描述版与已建出版、纹理的描述版与已建出版（[布局与修饰符](../../textures/layouts/design.md)），以及无法给出的各个分支。初值是全部清零、两个附加数据对齐填 1。无法给出时由 `d3d12_resource_allocation_info_unsupported` 在初值之上只把 `ResourceDataSize` 写成 `UINT64_MAX`。

### 紧密对齐

带 `D3D12DDI_RESOURCE_FLAG_0111_USE_TIGHT_ALIGNMENT`、不带跨适配器标志、`Layout` 不是两种 64 KiB 平铺布局的缓冲按紧密对齐回答（`d3d12_resource_rules_tight`）：

- 分配信息的数据大小等于 `Width`，数据对齐取 `max(AlignmentRestriction, 256)`。
- 放置的分配大小是 `align(Width, 256)`，放置偏移按 256 字节对齐（`d3d12_resource_placement_size`、`d3d12_resource_placement_alignment`）。建立入口按这两个函数取分配大小与偏移对齐；不收紧时它们回 64 KiB 的取整与对齐。
- 已建资源的分配信息入口没有 `AlignmentRestriction` 入参：缓冲对象在建立时记下分配信息用的对齐（提交缓冲 4096、放置缓冲 256、不收紧 65536），该入口按记下的值回答，与建立时的分配信息相同。
- `AlignmentRestriction` 必须是 2 的幂。0 或非 2 的幂的取值算不出运行时合成大小所需的对齐，分配信息回答"无法给出"，原因行由调用方写。

三条判定条件、256 字节的取法与纹理一侧的对应规则见[紧密放置对齐](../../textures/tight-alignment/design.md)。

### 运行时怎样合成大小

运行时不直接使用 `ResourceDataSize`。它由整份分配信息合成出一个大小与一个对齐：应用经 `GetResourceAllocationInfo` 看到的 `SizeInBytes` 与 `Alignment` 取自这一结果，运行时建堆时交给驱动的 `ByteSize` 也取自这一结果（开发板实测：建堆的 `ByteSize` 与合成的结果在两个附加数据对齐为 0 时同为 `UINT64_MAX`）。

合成的规则如下（依据：x64 版 `D3D12Core.dll` 10.0.26100.9549，电脑上反汇编）。整数都按 64 位无符号计算，三个对齐先零扩展到 64 位；`m` 是调用方给的对齐下限。

1. `Alignment = max(AdditionalDataAlignment, m, AdditionalDataHeaderAlignment, ResourceDataAlignment)`。
2. `a = ResourceDataSize + AdditionalDataHeaderAlignment - 1`；`a` 小于 `ResourceDataSize` 时失败。`a` 按 `AdditionalDataHeaderAlignment` 向下取整，再加 `AdditionalDataHeaderSize`；加法回绕时失败。
3. `b = a + AdditionalDataAlignment - 1`；`b` 小于 `a` 时失败。`b` 按 `AdditionalDataAlignment` 向下取整，再加 `AdditionalDataSize`；加法回绕时失败。
4. `c = b + Alignment - 1`；`c` 小于 `b` 时失败。`SizeInBytes` 是 `c` 按 `Alignment` 向下取整。
5. 任一步失败时 `SizeInBytes` 是 `UINT64_MAX`，`Alignment` 仍取第 1 步的结果。

- 附加数据对齐为 0 时，第 2 步的"加对齐减 1"等于减 1，结果小于 `ResourceDataSize`，判为失败；只有 `ResourceDataSize` 也为 0 时不失败。两个附加数据对齐填 0 时，每个资源因此都合成出 `UINT64_MAX`，堆与提交资源都无法创建（开发板实测：三种宽度的缓冲得到相同的结果，建堆的 `ByteSize` 是 18446744073709551615）。
- 两个附加数据对齐填 1 时，第 2、3 步不改变数值，缓冲的 `SizeInBytes` 等于 `ResourceDataSize`，`Alignment` 取 `ResourceDataAlignment` 与 `m` 中较大的一个。
- 无法给出的回答（`ResourceDataSize` 为 `UINT64_MAX`）合成出的仍是 `UINT64_MAX`，运行时不会按它建资源。

纯函数 `d3d12_resource_allocation_info_api_size` 照这五步计算。缓冲的每次回答把它的结果写进答复行（[reference.md](reference.md) 的"日志行"），开发板上据此核对驱动的回答、应用看到的大小与建堆的 `ByteSize` 三者是否相同。

### 运行时建堆时附带的缓冲描述

开发板实测：应用调 `CreateHeap` 与调 `CreateCommittedResource` 时，运行时交给 `pfnCreateHeapAndResource` 的堆描述与资源描述都非空。`CreateHeap` 的资源描述是一个与堆同宽的缓冲（`Width` 等于堆的大小，`Flags=0x90`，`Layout=1`），资源句柄也非空。两种调用在驱动里经过同一条路径：建堆，再在偏移 0 上建一个覆盖整个堆的缓冲。

- 堆描述的 `ByteSize` 是运行时照这个缓冲的分配信息合成出的大小，因此等于缓冲的 `Width` 按 64 KiB 取整的结果，缓冲恰好放满堆。
- 放缓冲的堆在整块内存上建一个 VkBuffer，堆的分配大小不能超过单个 VkBuffer 的上限 `UINT32_MAX`（PanVK 的 `PANVK_MAX_BUFFER_SIZE`）。缓冲的 `Width` 上限因此是 `UINT32_MAX` 向下取整到 64 KiB，即 `0xFFFF0000`（代码里写成式子，并有编译期核对与堆的上限同一口径）。分配信息查询与建立入口按同一条描述校验拒绝更大的 `Width`：前者回答 `UINT64_MAX`，后者回 `E_INVALIDARG`，原因行写出 `Width` 与上限；运行时无法获得分配信息，不会再去建 4 GiB 的堆。两份参考都没有这条规则：vkd3d-proton 只对超过 `maxBufferSize` 的缓冲写一行 FIXME [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:277-281]，微软示例原样回答 `Width` [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:1159]；本驱动取查询与建立同一口径。

## 放置偏移

放置缓冲在已有堆上取一段，偏移取自 `ReuseBufferGPUVA.BaseAddress.UMD.Offset` [SDK: um/d3d12umddi.h:435-447]。校验三项，次序固定：

1. 偏移按放置对齐对齐。缓冲的放置对齐由 `d3d12_resource_placement_alignment` 回答：不收紧时 64 KiB，收紧时 256 字节；建立入口把它与分配大小一起交给 `d3d12_resource_placement_valid`。
2. 偏移加缓冲的分配大小不超过堆的大小（收紧时分配大小是 `align(Width, 256)`）。堆的大小取堆描述按 64 KiB 取整后的大小（[堆](../heaps/README.md)）。
3. 堆的 `Flags` 放缓冲：必须含 `D3D12DDI_HEAP_FLAG_BUFFERS`（0x4）[SDK: um/d3d12umddi.h:307-317]。只含 `D3D12DDI_HEAP_FLAG_NONE` 的堆放不了缓冲。堆里另有纹理类别位（`NON_RT_DS_TEXTURES` 0x2、`RT_DS_TEXTURES` 0x20）时照收：设备报资源堆层级 2，一个堆可以混放缓冲与两类纹理，缓冲只看 `BUFFERS` 一位（[放置与别名](../../textures/placed-aliasing/design.md) 的"堆层级 2"与"放置的类别判定"）。

`D3D12DDI_HEAP_FLAG_0041_DENY_L0_DEMOTION`、`COHERENT_SYSTEMWIDE` 与 `PRIMARY` 不影响放置判定：前两位由堆描述的校验收下，`PRIMARY` 由它拒绝（[堆](../heaps/README.md)）。

## 缓冲地址

缓冲的 GPU 地址等于堆的 GPU 地址加放置偏移。提交缓冲建在偏移 0，地址就是新堆的地址；放置缓冲的地址由已有堆的地址与给定偏移计算。偏移与大小已经过"放置偏移"的校验，加法不会跨出堆。

### 地址怎样交给运行时

驱动只经 `pfnCheckResourceVirtualAddress` 的返回值把缓冲的地址交给运行时 [SDK: um/d3d12umddi.h:2476]、[SDK: um/d3d12umddi.h:13549]。建立入口 `pfnCreateHeapAndResource` 的参数只有两份描述与三个句柄，没有写回地址的字段 [SDK: um/d3d12umddi.h:13438-13441]。驱动里地址只有一种算法（堆的地址加偏移），不分堆的种类，也不分提交缓冲与放置缓冲。

运行时在建资源时决定一次地址并存在资源对象里，应用调 `GetGPUVirtualAddress` 只读这个存值，不再调驱动（依据：x64 版 `D3D12Core.dll` 10.0.26100.9549，电脑上反汇编）。只有缓冲取地址，纹理不取。缓冲按下面的次序决定：

1. 设备的最高等级是 `D3D_FEATURE_LEVEL_1_0_CORE`、驱动对能力 1081（`D3D12DDICAPS_TYPE_OPTIONS_0101`）的 `ComputeOnlyCustomHeapSupported` 报假 [SDK: um/d3d12umddi.h:12464-12468]、缓冲又不在默认堆上时，运行时不调驱动，存 0。
2. 否则，缓冲放置在一块基资源上时，运行时取基资源的存值加放置偏移，不调驱动。反汇编里这一支读资源对象的一个字节标志：为 0 时不调驱动，从资源对象存的一个对象指针取出另一个资源，读那个资源存地址的同一个字段（`GetGPUVirtualAddress` 读的那一个），再加资源对象里存的一个 64 位偏移；不为 0 时走第 3 条。"标志为 0 即放置缓冲""那个对象是堆、取出的资源是堆连带的缓冲"是按用途判断的，字段没有逐个核对 [推断]。开发板实测与它相符的一点：运行时建放置缓冲时交给驱动的基资源（`ReuseBufferGPUVA.BaseAddress.UMD.hResource`）是建堆时连带建出的那块缓冲。
3. 其余情况调 `pfnCheckResourceVirtualAddress`，存它的返回值。

- 第 1 条的"不在默认堆上"包括上传堆、回读堆与自定义堆 [推断]：反汇编里比较的是资源对象中一个 4 位字段是否为 1；同一条件下运行时在建 SRV 与 UAV 时写出的校验信息是 `Devices with feature level D3D_FEATURE_LEVEL_CORE_1_0 only support creating shader resource views on resources created from default heaps.` 与 `Devices with feature level D3D_FEATURE_LEVEL_1_0_CORE/GENERIC only support creating unordered access views on resources created from default heaps.`。
- 开发板实测（1081 报假，设备最高等级 `0x1000`）：同一进程里上传堆的提交缓冲 `GetGPUVirtualAddress` 是 0，默认堆的提交缓冲是 `0x1fffd0000`；驱动的建成行里两块缓冲都有地址（`0x1fffe0000` 与 `0x1fffd0000`）。两块缓冲的描述相同，差别只在堆。
- 本驱动的堆不分种类，都是同一种导入的显存，CPU 能映射的堆同样有 GPU 地址，因此 1081 报真（[能力回答](../../loading/caps/design.md)的回答表）。报真后第 1 条不成立，上传堆与回读堆的缓冲按第 3 条取地址，建 SRV 与 UAV 的同一项限制也随之解除。
- 运行时只在驱动报的最高等级是核心级或普通级时查询 1081；等级 `11_0` 的设备不受第 1 条约束。
- 第 2 条要求放置缓冲的地址等于基缓冲的地址加偏移。运行时建 `ID3D12Heap` 时连带建一块覆盖整个堆、偏移 0 的缓冲（"运行时建堆时附带的缓冲描述"），它的地址就是堆的地址，驱动按堆的地址加偏移计算的放置缓冲地址与运行时计算的相同。驱动只收这种缓冲当基资源（[堆](../heaps/design.md) 的"放置资源怎样指明堆"）。1081 报假的核心级设备上，上传堆的基缓冲存值是 0，运行时计算的放置缓冲地址是 0 加偏移，与驱动的不同；1081 报真后两边相同。
- `pfnCheckResourceVirtualAddress` 每次回答写一行答复行（缓冲、堆、偏移、地址）：进程里第一次是关键行，之后只在详细开关打开时写（[reference.md](reference.md) 的"日志行"）。应用读到 0 而日志里没有这一行时，是运行时没有调驱动。

## 缓冲对象

一个缓冲是所在堆的 VkBuffer 里从放置偏移起的一段：运行时经 `pfnCreateHeapAndResource` 建的、`Flags` 含 `D3D12DDI_HEAP_FLAG_BUFFERS` 的堆在整块内存上建一个 VkBuffer（[堆](../heaps/design.md) 的"放缓冲的堆"），堆里的缓冲资源都引用它，不另建 VkBuffer。vkd3d-proton 的放置缓冲同样从堆的分配里切出一段 [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:4774-4786]。缓冲对象就地构造在运行时给的私有内存（`D3D12DDI_HRESOURCE` 的 `pDrvPrivate`）里，大小由 `pfnCalcPrivateHeapAndResourceSizes` 的资源部分回答；本模块自己不另行分配对象。

`pfnCreateHeapAndResource_0109` 有三种用法 [SDK: um/d3d12umddi.h:13413-13448]：

| 用法 | 堆描述 | 资源描述 | 本驱动的处理 |
|---|---|---|---|
| 堆与资源一起建（应用建提交缓冲，或建 `ID3D12Heap` 时运行时连带建一块覆盖整个堆的缓冲） | 非空 | 非空 | 先建堆，再在这个堆的偏移 0 上建缓冲；描述里的放置字段不起作用 |
| 只建堆 | 非空 | 空 | 建堆，由堆模块完成 |
| 在已有堆上放置（放置缓冲） | 空 | 非空 | 堆经 `hHeap` 或经基资源 `ReuseBufferGPUVA.BaseAddress.UMD.hResource` 指明（运行时用后一种，开发板实测），偏移取 `ReuseBufferGPUVA.BaseAddress.UMD.Offset` |

两种建法经同一个入口 `d3d12_resource_create`，差别只在第 2 步堆与偏移从哪里来。建立次序：

1. 入口（`d3d12_memory_area.c`）先把资源的私有内存清零，受保护资源会话非空时拒绝、回 `E_INVALIDARG`；这一条在建堆之前判，一个分配也不建。资源模块不查这两项。
2. 取堆与偏移（缓冲与纹理共用）：与堆一起建时是刚建出的堆、偏移 0；放置时按[堆](../heaps/design.md) 的"放置资源怎样指明堆"从 `hHeap` 或基资源解析。两种指法都没有、堆没有建出或基资源不是与堆一起建出的缓冲时回 `E_INVALIDARG`，拒绝行写出两个句柄、偏移、宽度与基资源的类型。
3. `ResourceType` 不是 `D3D12DDI_RT_BUFFER` 时带着解析出的堆与偏移分派到纹理模块（`d3d12_texture_create_at`），缓冲的校验与建立不再执行。
4. 缓冲描述按纯函数头逐字段校验。`CreateAtVirtualAddress` 不在纯函数里校验（能力 1087 报 `RecreateAtTier=1`）：非 0 时，与堆一起建的调用由建堆入口把堆建在这个地址上；放置缓冲在第 2 步解析出堆与偏移之后、第 3 步之前核对"堆的地址加偏移等于给定地址"，不等时写原因并回 `E_INVALIDARG`（[堆](../heaps/design.md)的"按给定地址建堆"）。
5. 放置校验按纯函数头：偏移按放置对齐（不收紧时 64 KiB，带紧密对齐标志时 256 字节）、偏移加分配大小不超过堆、堆的 `Flags` 放缓冲。拒绝行写出偏移、`Width`、堆与它的大小、两个句柄。
6. 取堆的 VkBuffer；堆没有它时（不经 `pfnCreateHeapAndResource` 建的内部堆，或分配留给可显示资源的 `PRIMARY` 堆）写出堆、`Flags`、大小、`Width` 与偏移，回 `E_INVALIDARG`。地址按堆的地址加偏移计算。
7. 资源挂到堆的资源链上。缓冲不另登记地址查找表：堆的那一条已经盖住它（[GPU 地址](../gpu-va/design.md) 的"查找表"）。
8. 建成后写一行关键行（缓冲、堆、偏移、大小、`Width`、`Flags`、是否紧密对齐、GPU 地址、堆的 `hAllocation` 与 `InitialBarrierLayout`）。

- 所有权：缓冲不持有分配，显存与 VkBuffer 归它所在的堆；销毁缓冲不放后端对象，堆的 VkBuffer 与分配由堆对象按自己的路径释放。缓冲对象存着堆的指针并挂在堆的资源链上；放置缓冲不引用基资源。堆先于缓冲被拆时，堆的拆除入口先把缓冲拆掉并置成零值，之后对它的拆除调用不动作（[堆](../heaps/design.md) 的"堆上的资源与拆除次序"）。
- 失败收尾：缓冲对象由入口先清零，失败时保持零值，运行时的拆除路径仍然调 `pfnDestroyHeapAndResource` 也不会重复动作。提交缓冲在资源一步失败时，由入口拆掉刚建的堆（连同它的 VkBuffer）；放置缓冲失败不改变已有的堆。
- 清除值：`pClearValues` 只对纹理有意义，缓冲忽略它，不校验、不写日志。
- 销毁：`pfnDestroyHeapAndResource` 的两个句柄都非空时先拆缓冲、再拆堆；只给其中一个时只拆那一个。拆缓冲时从堆的资源链上摘下、写一行销毁行、把对象清零。
- 命令录制取后端缓冲经 `d3d12_resource_backend_buffer(resource, &offset)`：交出堆的 VkBuffer 与缓冲在其中的起始偏移，交给后端的缓冲偏移一律是"缓冲内的偏移加这个起始偏移"；越界仍按缓冲自己的大小判。

### 分配日志的属主与放置记录

缓冲与纹理共用一个资源对象，分配日志的属主按下面几条定（细节见[ETW 与标记的设计](../../integration/etw-markers/design.md)）：

| 资源 | 属主 | 说明 |
|---|---|---|
| 提交资源（堆与资源一起建） | 资源的驱动句柄 | 同一块分配先前由建堆入口设成堆的句柄，资源建成之后改成资源；分配日志里只出现资源那一条 |
| 放置资源 | 资源对象里的一条 `Packed` 记录 | 记录写资源句柄、堆的分配句柄、堆内偏移与分配大小（取 `pfnCheckResourceAllocationInfo` 对同一描述的回答）；`Offset` 与 `Size` 是资源在堆那块分配里的范围 |
| 打开的缓冲与纹理 | 打开出的资源的驱动句柄 | 同一块分配先前由打开堆的入口设成堆的句柄，打开出资源之后改成资源 |
| 驱动自建的内嵌堆上的资源 | 0 | 内嵌堆的属主保持 0，用途按 kmod 的标签 |

- 记录在资源建成之后挂上，销毁的第一步解除；解除映射要传与建立时相同的参数。与堆一起建出的资源这条记录没有挂上，解除时不动作。
- 资源对象因此多一条记录，私有内存由 512 字节增至 576 字节，大小由 `d3d12_resource_private_size` 回答。
- 提交资源的属主由它所在的堆在销毁时清 0（堆在 `memory_free` 之前清）；放置资源的记录由本对象先解除，堆那块分配最后由 BO 释放时解除。
- 描述符堆与查询堆在本驱动里建在内嵌堆上，没有自己的运行时分配，因此不设属主。

## 资源查询

五个查询只读对象，不建、不删、不改：缓冲的回答由对象里记下的地址、描述副本与所在的堆计算；纹理与没建出的对象一律写一行原因，并回答一个运行时看得出的取值。入口经 `d3d12_memory_area.c` 装进设备核心表（`D3D12DDI_DEVICE_FUNCS_CORE_0109`，下标 74～77 与 84）[SDK: um/d3d12umddi.h:13549-13553]、[SDK: um/d3d12umddi.h:13563]。

| 入口 | 参数 | 缓冲的回答 | 纹理或没建出的对象 |
|---|---|---|---|
| `pfnCheckResourceVirtualAddress` | 设备、资源句柄 | 缓冲的 GPU 地址：堆的地址加放置偏移（[缓冲地址](#缓冲地址)）；运行时对哪些缓冲调这个入口见"地址怎样交给运行时" | 回 0 |
| `pfnCheckResourceAllocationInfo`（0109 版） | 设备、资源描述、`OptimizationFlags`、`AlignmentRestriction`、`VisibleNodeMask`、输出指针 | 按[分配信息](#分配信息)填 `D3D12DDI_RESOURCE_ALLOCATION_INFO_0022` | `ResourceDataSize` 写 `UINT64_MAX`（`0xFFFFFFFFFFFFFFFF`），其余为 0 |
| `pfnCheckExistingResourceAllocationInfo` | 设备、资源句柄、输出指针 | 从对象的描述副本与建立时记下的对齐按[分配信息](#分配信息)填同一结构，与建立时相同 | `ResourceDataSize` 写 `UINT64_MAX`，其余为 0 |
| `pfnCheckSubresourceInfo` | 设备、资源句柄、子资源编号、输出指针 | 缓冲只有子资源 0：`Offset`、`RowStride`、`DepthStride` 与三个预交换偏移都是 0 | 输出全 0 |
| `pfnCheckResourceAllocationHandle` | 设备、资源句柄（`D3D10DDI_HRESOURCE`，与 `D3D12DDI_HRESOURCE` 是同一个类型） | 缓冲所在堆的核心层分配句柄（`hAllocation`） | 回 0 |

- 分配信息的描述版先按缓冲描述的校验规则逐字段看一遍：不合格时只把第一个不合格的字段写进原因，`ResourceDataSize` 写 `UINT64_MAX`。已建出的对象里的描述副本在建立时已经校验过，不再重复校验。
- `OptimizationFlags` 与 `VisibleNodeMask` 不改数据对齐：本驱动只有一个节点。`AlignmentRestriction` 只对带紧密对齐标志的缓冲起作用（[分配信息](#分配信息)）；已建资源的入口没有这个入参，按建立时记下的对齐回答。
- 子资源编号不是 0 时输出全 0 并写原因（编号、对象）；运行时不会对缓冲查询别的子资源，这一条只防误用 [推断]。
- 纹理对象由纹理模块建立（[纹理资源](../../textures/texture-resources/README.md)），查询的纹理分支仍在本模块：四个按资源句柄查询的入口都判描述副本的类型，不是缓冲时写原因并回答 0 或 `UINT64_MAX`。判断次序固定：句柄的私有内存为空 → 对象没建出 → 描述不是缓冲。输出指针为空时只写一行原因，不写输出。
- 每个拒绝写对象、字段与取值，同一原因只写第一次（[reference.md](reference.md)的"日志行"）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `Width` 按 64 KiB 取整，不拒绝非倍数 | 运行时可能传任意字节数，取整后仍然是一个合法的分配 | 拒绝非 64 KiB 倍数（会把运行时的合法请求挡在外面） | [推断] |
| 不收紧时数据对齐 64 KiB，收紧时取 `max(AlignmentRestriction, 256)` | 不收紧时与堆的粒度一致，缓冲的地址由堆的地址加偏移得到；紧密对齐时规范要求对齐不小于限制，放置缓冲的上限是 256 字节 | 一律按 `AlignmentRestriction` 抬高（不带标志的缓冲没有这个要求） | [推断]；[参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:58-69] |
| 缓冲的堆放不放只看 `BUFFERS` 一位 | 设备报资源堆层级 2，一个堆可以同时带纹理类别位，混放是正常情形 | 拒绝带纹理类别位的堆（与所报的堆层级 2 矛盾） | [SDK: um/d3d12umddi.h:307-317]；层级 2 见[放置与别名](../../textures/placed-aliasing/design.md) |
| 非 0 的 `CreateAtVirtualAddress` 不在纯函数里校验，由建堆入口与资源入口判 | 1087 报 `RecreateAtTier=1`，缓冲可以建在给定的 GPU 地址上；纯函数只看描述自身的字段，地址的对齐、地址堆范围与"堆的地址加偏移"要有堆与设备的地址堆才判得出 | 在纯函数里拒绝非 0 地址（与所报的层级 1 矛盾，回放读不到原地址）；收下后忽略（运行时以为按给定地址创建完成） | [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:44-48] |
| `InitialBarrierLayout` 只记取值、不拒绝 | 它不是资源的内容，只是初始屏障布局；缓冲的初始状态由运行时另行设置 | 拒绝非 `UNDEFINED`（会把运行时的合法请求挡在外面） | [推断] |
| `Flags` 只收头文件里定义过的位 | 不静默丢弃运行时要求的行为，拒绝时写出整份标志值 | 忽略未知位 | 未知位可能表示本驱动没有实现的用途 |
| 能力 1081 报真，不在驱动里另找写回地址的办法 | 核心级设备上运行时只按 1081 决定默认堆以外的缓冲有没有 GPU 地址；驱动没有别的入口能把地址交给它 | 1081 报假（上传堆与回读堆的缓冲地址是 0，根 CBV 不能指向它们，也不能在它们上面建 SRV 与 UAV） | 电脑上反汇编 `D3D12Core.dll`；开发板实测报假时上传堆缓冲的地址是 0 |
| 提交缓冲的偏移固定为 0 | 堆与缓冲由同一个入口一起建出，运行时给的堆只装这一个资源 | 读描述里的放置字段（提交资源时该字段没有意义） | [推断] |
| 受保护资源会话非空时拒绝 | 本驱动没有实现受保护资源，收下会让运行时以为内容受保护 | 静默忽略（加密与内容保护没有生效） | 本期不做受保护资源 |
| 缓冲引用堆的 VkBuffer 加偏移，不各建 VkBuffer | 查找表每堆一条、查找判一次；缓冲的拆除与别的线程的查找之间没有竞争（VkBuffer 跟随堆）；输入装配视图可以跨过相邻的放置缓冲。`Width` 的上限（`D3D12_RESOURCE_MAX_WIDTH`，`0xFFFFFFFF`）与放缓冲的堆的 VkBuffer 上限（`D3D12_HEAP_MAX_BUFFER_SIZE`，同为 `0xFFFFFFFF`）是两种口径：`Width` 在 `0xFFFF0001`～`0xFFFFFFFF` 时描述校验通过、分配信息按 64 KiB 取整回答 4 GiB，按这个大小建放缓冲的堆时超过 VkBuffer 上限，回 `E_OUTOFMEMORY` 并写出取值。vkd3d-proton 对超过上限的缓冲同样只写警告、不拒绝描述 [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:277-281] | 每块缓冲在堆的内存上各建一个 VkBuffer 并各登记区间（同一堆内区间重叠，查找线性回走；销毁与查找竞争；视图上限截在放置缓冲末尾） | [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:4774-4786] |
| 清除值对缓冲忽略 | 缓冲没有纹理那样的初始内容，清除值不参与任何判定 | 按清除值的格式拒绝或写日志 | 清除值只对纹理有意义 |
| 纹理按类型分派到纹理模块 | 纹理与缓冲共用资源对象，但描述校验、放置与后端图像建立都是纹理模块的规则；入口只判类型再交给它 | 在本文件里建纹理（两套规则混在一个入口） | [推断] |
| 纹理的分配信息写 `UINT64_MAX` | 查询没有返回值，只能从输出让运行时看出这个资源无法创建；`UINT64_MAX` 算不出可用的堆，运行时不会按它建资源 | 写 0（运行时把资源当成 0 字节，可能继续建） | [推断] |
| 已建出的缓冲的分配信息取描述副本与建立时记下的对齐 | 对象里不另存分配信息；描述副本在建立时已校验，按"分配信息"重算与建缓冲时一致。已建资源的入口没有 `AlignmentRestriction`，记下的对齐（65536、256 或 4096）让它回答建立时的那一份 | 在对象里再存一份完整的分配信息（多一处要与描述同步的字段）；或在该入口回答"无法给出"（运行时把已有的紧密资源当成不可用） | [推断] |
| 查询的纹理分支保留 | 纹理对象已由纹理模块建出，查询的接线在纹理模块；在这之前按类型写原因，避免把纹理当作缓冲回答地址与大小 | 不判类型（纹理对象被当作缓冲回答地址与大小） | [推断] |

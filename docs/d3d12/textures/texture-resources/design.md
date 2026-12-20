# 纹理描述的校验与子资源个数

本文件写纹理描述（`D3D12DDIARG_CREATERESOURCE_0109`）的校验规则、子资源个数的算法、最细一级 mip 的字节数、图像大小的上限、纹理对象的建立与销毁，以及五个资源查询的纹理分支。前四组规则是纯函数，在 mesa 的 `src/panfrost/d3d12/d3d12_texture_rules.h`；对象与查询在 `d3d12_texture.c`，缓冲的同类规则在 `d3d12_resource_rules.h`。纯函数不分配内存，不写日志，不加锁；块的字节与几何取自 `d3d12_format.c` 的回答与 DXGI 规格，不使用 `libmesa_util` 的块查询（前端库不链接它）。

运行时给驱动收到的纹理描述还没有开发板实测，取值按 SDK 头文件的枚举边界输入（[testing.md](testing.md) 的"测试的真实输入"）。

## 校验

`d3d12_texture_rules_desc_valid(desc, err)` 收下回 1；拒绝回 0，并把第一个不合格字段的字段名、原值、原因短语与返回的 HRESULT 写进 `err`。原因短语是英文，调用方直接写进日志行：每个拒绝写对象、字段与取值，同一原因只在第一次写出，此后计数。除"大小上限"一节的取值外，HRESULT 都是 `E_INVALIDARG`。

校验次序固定，一项不合格即返回，后面的字段不再核对：

1. `ResourceType` 是三种纹理之一：`TEXTURE1D`、`TEXTURE2D`、`TEXTURE3D`。[SDK: um/d3d12umddi.h:393-396] 缓冲与其他取值拒绝。
2. `Width` 在 1..上限。一维与二维 16384，三维 2048。[SDK: um/d3d12.h:1215]、[SDK: um/d3d12.h:1219]、[SDK: um/d3d12.h:1221] 维度上限取 D3D12 的常量，不取 PanVK 报的 16383 与 512 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:807-808]。
3. `Height` 在 1..上限，一维只收 1。
4. `DepthOrArraySize` 在 1..2048：三维是深度，一维与二维是数组层数。[SDK: um/d3d12.h:1213]、[SDK: um/d3d12.h:1217]
5. `MipLevels` 为 0 按完整链收下 [推断]；给出的级数超过完整链拒绝。完整链是 floor(log2(最宽一边)) + 1，对 16384 的二维是 15 级（`D3D12_REQ_MIP_LEVELS` [SDK: um/d3d12.h:1194]），对 2048 的三维是 12 级。
6. `Layout` 收 `UNDEFINED` 与 `ROW_MAJOR`。[SDK: um/d3d12umddi.h:192-196] 两种 64 KiB 交错（2 与 3）与设备相关交错（`0x100`）写原因拒绝：本驱动的 `Supports64KStandardSwizzle` 回假。表外的数拒绝。
7. `Flags`：未知位拒绝。已知位是缓冲的已知位集合（0x3FFF [SDK: um/d3d12umddi.h:373-387]）另加两个查找表标志，共 0x17FFF：`D3D12DDI_RESOURCE_FLAG_0106_VIDEO_PROCESS_3DLUT_ONLY`（0x4000）与 `D3D12DDI_RESOURCE_FLAG_0106_VIDEO_PROCESS_1DLUT_ONLY`（0x10000）[SDK: um/d3d12umddi.h]。带 `1DLUT_ONLY` 的资源必须是 `TEXTURE1D`。带 `3DLUT_ONLY` 的资源必须是三边相等的 `TEXTURE3D`，边长取 17、33、45、65 之一，即 `D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION` 的四个取值 [SDK: um/d3d12video.h]。跨适配器（0x4）、视频（0x20 与 0x1000）、受保护内容（0x40）与加速结构（0x2000）写原因拒绝，原因串写出归属；这些资源的路径属于别的模块。采样器反馈位（0x800）与两种不透明格式交给[反馈图](#反馈图)一支。深度模板位不与渲染目标、UAV、`SIMULTANEOUS_ACCESS` 同用；带深度模板位的资源不许是三维。三维带渲染目标或 UAV 收下，建图像参数里换成 2D 数组兼容位（[布局](../layouts/design.md) 的"建图像参数"）。
8. `CreateAtVirtualAddress` 非 0 拒绝：只有堆与缓冲可以建在给定的 GPU 虚拟地址上 [SDK: um/d3d12umddi.h:13435]、[参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:44]。能力 1087 报 `RecreateAtTier=1`，缓冲的非 0 地址由建堆入口与资源入口判（[堆](../../memory/heaps/design.md)的"按给定地址建堆"）。

校验不核的字段：

| 字段 | 归属 |
|---|---|
| `Format` 与格式能力 | 格式的换算与能力（[格式](../formats/design.md) 的"资源格式"与"能力来源"）；无资源格式的取值在建资源入口经图像查询拒绝（[图像互通](../image-interop/design.md) 的"可建判定"） |
| `SampleDesc.Count` 与 `SampleDesc.Quality` | 多重采样规则（[多重采样](../msaa/design.md) 的"采样数与质量档"） |
| `NumCastableFormats`、`pCastableFormats` | 换成建图像参数（[布局](../layouts/design.md) 的"建图像参数"） |
| `pRowMajorLayout` | 行主序的行距与片距约束（[CPU 访问纹理](../texture-cpu-access/design.md) 的"行主序描述"） |
| `SamplerFeedbackMipRegion` | 反馈图的 mip 区域（见[反馈图](#反馈图)）；普通纹理不读这一项 |
| `InitialBarrierLayout` | 不校验，取值由调用方记一行（与缓冲同一口径） |

## 反馈图

两种不透明格式（189 MinMip、190 MipRegionUsed）以及带 `SAMPLER_FEEDBACK` 位的描述，整份交给 `d3d12_feedback_rules.h` 的纯函数核对：二维、单采样、布局 `UNKNOWN`、必须带 UAV 位且不得带 RT/DS 位、mip 区域每维是 2 的幂、不小于 4、不大于配对纹理 0 级的一半、深度不大于 1。普通格式误带这一位时在 `Format` 一项拒绝，不落到普通纹理路径。核对之后仍按其余标志的组合核对，跨适配器等别的模块的位照旧拒绝。

建图像参数改成驱动私有的编码图：`R32G32_UINT`、宽高是按区域对数对齐的填充尺寸、1 级 mip、层数取数组大小、用途为存储、采样、拷贝源与拷贝目的、不用 AFBC、建立标志与可转换格式为空。布局掩码只收 u-interleaved 与线性两类。

分配、放置与五个查询走与普通纹理相同的路径：分配大小是查询交回的大小按 64 KiB 对齐，`CheckResourceAllocationInfo` 与建立入口同一口径。D3D 一侧的资源描述保留原样（宽高、mip 数与数组大小取自配对纹理），子资源号按 `mip + 层 × mip 数` 编，映射到图像时一律落在 0 级、对应层。资源对象不新增字段：`d3d12_texture_is_feedback` 按格式判断，`d3d12_texture_feedback_info` 回答种类、区域与填充宽高。

反馈图不能是共享资源，也不能是保留资源。两种格式的 `pfnCheckFormatSupport` 回答 0（格式能力表没有二维纹理、mip 与采样器反馈三项），见[采样器反馈的设计](../../advanced/sampler-feedback/design.md)的"格式能力的缺口"。

## 子资源个数

`d3d12_texture_rules_subresource_count(desc)` 回答 mip 级数 × 数组层 × 平面，按 64 位算，不截断。`MipLevels` 为 0 按完整链；三维的层数为 1；平面数按 `d3d12_format_plane_count` 回答（formats/design.md 的"平面数"）：两个带模板的深度族为 2，平面视频格式为 0。

上限取值下的子资源个数：二维 16384 的完整链 15 级乘 2048 层是 30720，与 `D3D12_REQ_SUBRESOURCES` 相等 [SDK: um/d3d12.h:1211]。带模板的深度格式在同一取值下翻倍。本函数不核对子资源个数上限。

## 最细一级 mip 的字节数

`d3d12_texture_rules_mip0_bytes(format, depth_stencil, width, height)` 回答 mip 0 一个 slice 的字节数：把宽高按块向上取整后乘块字节。三维与数组不计入（slice 口径；vkd3d-proton 的同一估计写明 `DepthOrArraySize` 不计 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:3088-3091]）。

块的几何由 `d3d12_texture_rules_block_geometry` 回答：压缩族（BC1～BC7，含 TYPELESS 变体）块是 4×4；BC1 与 BC4 一个块 8 字节，BC2、BC3、BC5、BC6H 与 BC7 一个块 16 字节，即元素字节数表中各 BC 取值的字节数 [参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_format.c:81-100]，与对应 pipe 格式的块宽高一致 [参考: mesa/src/mesa-26.0.8/src/util/format/u_format.yaml:847-850]；其余格式块是 1×1。

块字节的取法与 formats/design.md 的"资源格式"一致：

| 取值 | 回答 |
|---|---|
| 无类型格式，两个深度模板族之外 | 族内成员中最大的元素字节数。族内位布局相同，TYPELESS 成员的表项是 0 |
| `R24G8` 族与 `R32G8X24` 族（四个深度 DXGI 格式除外） | 4 与 8 字节，与标志无关：两族只有深度代表 [参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_format.c:180-191] |
| 四个深度 DXGI 格式带深度模板标志 | 深度代表的字节数：`D16_UNORM` 2 字节、`D32_FLOAT` 4 字节、`D24_UNORM_S8_UINT` 4 字节、`D32_FLOAT_S8X24_UINT` 8 字节 [参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_format.c:203-208] |
| 四个深度 DXGI 格式不带标志 | 0：没有资源格式 |
| `B8G8R8X8` 三个取值 | 4 字节：元素字节数表没有它们，资源代表是同名 pipe 格式 [参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_format.c:176-177]、[参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_format.c:209-212] |
| 平面视频格式 | 0：平面数为 0 |
| `UNKNOWN`、`XR_BIAS`、表外的数 | 0：没有资源格式 |

字节数为 0 表示这个取值无法创建资源，建资源入口会先拒绝它；调用方不得把 0 当作"小于 64 KiB"的依据。打包视频格式（`AYUV`、`YUY2` 等）按元素字节数表回答（`AYUV` 是 1 字节，formats/design.md 的"换算"）；能否建资源由建资源入口经图像查询判定（[图像互通](../image-interop/design.md) 的"可建判定"）。

带 RT 或 DS 的纹理不做 4 KiB 小资源对齐（[布局](../layouts/design.md) 的"对齐与分配信息"），本函数的值对它们只作参考。

## 大小上限

v10 的纹理大小字段是 32 位，放不下更大的图像 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:797-801]。PanVK 一侧计算的图像字节数超过 `UINT32_MAX` 时，`d3d12_texture_rules_size_in_bounds` 回 0，HRESULT 是 `E_OUTOFMEMORY`，写出的原值就是字节数。16384² 的 `R32G32B32A32` 的 mip 0 恰好是 2^32 字节，超限拒绝。

## 纹理对象

纹理与缓冲共用一份资源对象 `struct d3d12_resource`：资源类型、描述副本、分配大小、放置偏移、GPU 地址与所在的堆对两类资源都适用，纹理特有的字段收在 `struct d3d12_texture_state`（`d3d12_texture.h`）。`pfnCreateHeapAndResource` 收到纹理描述后分派到 `d3d12_texture_create_at`，`pfnDestroyHeapAndResource` 按资源类型分派到 `d3d12_texture_destroy`；`d3d12_resource_is_created` 对缓冲看缓冲句柄，对纹理看图像句柄。

提交纹理在同一入口建堆之前先算一份共享描述（[共享堆与资源](../../sharing/shared-resources/design.md) 的"创建的判定与次序"）：按纹理入口同一套规则选布局掩码，经后端查询取修饰符、大小与"布局与共用函数逐项相同"；满足 D3D11 可共享形状且单 mip、单层、格式可 AFBC 时按 0x51 再查一次。计划得出 200 字节资源级私有数据与建图像要用的修饰符，私有数据随建堆交给运行时，建图像按同一修饰符建，建成后核修饰符、行距与大小。形状不可共享或布局与共用函数不同的纹理仍然建，只是描述块不置 `CROSS_API` 或头部全 0。

建立的次序：

1. 描述按[校验](#校验)一节逐字段核对；拒绝时回 rules 给出的 HRESULT。
2. 堆必须已经建出（提交纹理的堆由同一个入口先建出）。
3. 按放置方式与堆的 CPU 属性挑允许的布局类别（[布局](../layouts/design.md) 的"布局类别"），换算成建图像参数。
4. 后端查询大小、对齐、布局类别与平面数（[图像互通](../image-interop/README.md)）。大小超过 32 位字段时按[大小上限](#大小上限)回 `E_OUTOFMEMORY`。
5. 放置偏移与大小核对三项，次序固定：偏移按分配对齐的倍数、偏移加分配大小不超过堆、堆的类别位放这种纹理。分配对齐按[布局](../layouts/design.md)的"对齐与分配信息"规则取运行时两组答案中较小的一组（小资源那一组），运行时按哪一组放置都收；分配大小是查询交回的大小按该对齐向上取整。
6. 后端在堆的内存对象上建图像并绑定；GPU 地址等于堆的地址加偏移。后端交回的地址与计算值不同时写一行，仍以计算值为准。
7. 记下资源格式、平面数、子资源个数、大小、偏移、地址、图像句柄、所在堆、布局类别、采样数与质量档、`InitialBarrierLayout`，并写一行关键行。

堆的类别位：带 `RENDER_TARGET` 或 `DEPTH_STENCIL` 标志的纹理要 `D3D12DDI_HEAP_FLAG_RT_DS_TEXTURES`，其余的纹理要 `D3D12DDI_HEAP_FLAG_NON_RT_DS_TEXTURES` [SDK: um/d3d12umddi.h:307-317]。本驱动不接受只含 `BUFFERS` 的堆放纹理。堆层级 2 的三类混放与放置法则由[放置与别名](../placed-aliasing/README.md)的规则决定。

- 所有权：纹理不持有分配，显存归它所在的堆；销毁只放 PanVK 图像，堆的分配由堆对象按自己的路径释放。
- 失败收尾：资源对象先清零，失败时保持零值，运行时的拆除路径仍然调 `pfnDestroyHeapAndResource` 也不会重复动作。提交纹理在建图像这一步失败时，由入口拆掉刚建的堆；放置纹理失败不改变已有的堆。
- 销毁：`pfnDestroyHeapAndResource` 的两个句柄都非空时先拆纹理、再拆堆；只给其中一个时只拆那一个。

## 可显示资源

提交纹理的一种特例：堆描述带 `D3D12DDI_HEAP_FLAG_PRIMARY` 的交换链缓冲是可显示资源。这种堆在建堆入口只记下描述，分配留给同一次调用的资源入口（[堆](../../memory/heaps/design.md) 的"PRIMARY 堆的两步建法"）；判定与建法计划归可显示资源（[可显示资源的判定与建法](../../present/displayable/design.md)）。本模块负责的是把计划接到图像这一步。

分派：资源入口发现堆的分配尚未建出（`d3d12_heap_allocation_pending`）时，把两份描述交给 `d3d12_displayable_create_committed`，整段在那里完成；其余提交纹理与放置纹理仍按上面"纹理对象"的建立次序建立，`d3d12_texture_create_at` 的可显示参数为空，布局按[布局](../layouts/design.md)的"布局类别"挑。

可显示这一支经 `d3d12_texture_create_at` 的步骤：

1. 描述按[校验](#校验)核对，采样数与行主序描述同样核对。
2. 堆必须已经建出：分配已在可显示资源的入口里建出（偏移 0）。
3. 建图像参数按计划的布局类别换算：AFBC 掩码或显式线性掩码，线性的行距填进参数的 `row_pitch` 字段；`SampleDesc.Count` 为 0 时按单采样交。
4. 后端查询大小、对齐、布局类别与平面数；查询与建立用第 3 步的同一份参数。
5. 放置校验的三项照旧：偏移按分配对齐的倍数（可显示资源的偏移是 0）、偏移加大小不超过堆、堆的类别位放这种纹理。
6. 后端建图像并绑定，GPU 地址等于堆的地址加偏移。
7. 建成后核对：查子资源 0 的布局，行距必须等于计划的行距；线性路线不得有 AFBC 头部；AFBC 路线的头部长度必须小于子资源长度。不符时拆掉刚建的图像并回 `E_FAIL`，子资源查询本身失败时回它的 HRESULT（[可显示资源](../../present/displayable/design.md) 的"接线"）。
8. 纹理对象记下计划（`d3d12_texture_displayable_plan` 回答它，呈现、显示模式与直接翻转的查询按它取布局、行距、私有标志与表面描述），写纹理建成行，随后写一行 `displayable resource:`。

- 修饰符不单独核：PanVK 按掩码指定的修饰符建，查询交回的布局类别与计划不符时在可显示资源的入口就拒绝（[可显示资源](../../present/displayable/reference.md) 的"日志行"）。
- 失败收尾：图像拆掉，分配由同一次调用的堆拆除路径收回；资源对象保持零值。
- 不能显示资源的纹理与缓冲不经过这一段，建法一个字节也不变。

## 五个资源查询

五个查询在 `d3d12_resource.c`，由 memory 一区的填表装进设备核心表。各项按资源类型分派：缓冲的回答见缓冲模块；下面是纹理的分支。查询只读对象，不建、不改。

| 查询 | 纹理的回答 |
|---|---|
| `pfnCheckResourceVirtualAddress` | 回 0。D3D12 的纹理没有可用的 GPU 虚拟地址 [推断]，这不属于拒绝，不写原因；资源没建出时仍然回 0 并写原因（对象）。 |
| `pfnCheckResourceAllocationInfo` | 按布局模块的规则合成：描述先按[校验](#校验)核对；这一描述可能落到的每种放置方式（提交、放置、CPU 可见堆）各按对应掩码经后端查询一次，取最大者；对齐按运行时的 `AlignmentRestriction` 与 mip 0 的字节数回答（[布局](../layouts/design.md) 的"对齐与分配信息"）；大小按对齐向上取整，附加数据的两个大小与两组交错转换为 0、两个附加数据对齐为 1，布局按描述。无法给出时（描述不合格、后端缺席、查询失败、交回的量不可用、对齐大于放置规则、大小超过 32 位字段）把 `ResourceDataSize` 写成 `UINT64_MAX` 并写一行原因。优化标志与可见节点掩码不改回答（本驱动只有一个节点）。 |
| `pfnCheckExistingResourceAllocationInfo` | 按建立时记下的分配大小与对齐回答（对象里的 `size` 与 `allocation_alignment`），布局按描述。分配大小是 PanVK 交回的大小按对齐向上取整的结果，对齐是放置校验用过的那个，因此不小于建立时后端交回的大小，且与核对过的偏移一致。没建出时写 `UINT64_MAX` 与原因。 |
| `pfnCheckSubresourceInfo` | 下标按[子资源下标](../layouts/design.md#子资源下标)拆成平面、mip 与层；下标不在子资源个数之内时写原因（对象、下标与个数）并输出全 0。后端交回该子资源的布局：线性布局写偏移、行距与片距；u-interleaved 与 AFBC 的交错图案无法用行距与片距表达，只写偏移，两个步长写 0 [推断]。`Offset` 相对资源起点（即堆偏移之后），不含放置偏移。 |
| `pfnCheckResourceAllocationHandle` | 所在堆的核心层分配句柄，与缓冲同一路径：显存归堆，纹理不持有分配。 |

查询的日志：分配信息与已建资源的分配信息只在详细开关下写一行（格式、尺寸、`AlignmentRestriction`、大小与对齐）；子资源信息同样只在详细开关下写一行（下标拆出的三个量与偏移、两个步长）。拒绝行写对象、字段与取值，同一原因只写第一次。

## 与 vkd3d-proton 的对照

vkd3d-proton 判小资源对齐时先排除 RT、DS 与多重采样，再用 Width × Height × 块字节 ÷ 块面积估 slice 大小 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:3075-3092]。两处不同：本驱动的对齐规则把 RT、DS 与多重采样的排除放在对齐规则里（[布局](../layouts/design.md) 的"对齐与分配信息"），估大小改为按整块向上取整 [推断]。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 维度上限取 D3D12 的常量 | PanVK 在 v10 报 16383 与 512，D3D12 要求 16384 与 2048；超限的描述在校验拒绝，超限的大小在"大小上限"一节拒绝 | 取 PanVK 报的上限 | [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:797-808] |
| 块几何在本头文件回答，不调 `libmesa_util` 的块查询 | 前端库不链接 `libmesa_util`，格式数据只来自 `d3d12_format.c`，与缓冲视图用元素字节数的做法一致 | 调 `util_format_description` 取块宽高 | [参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/meson.build:125-127] |
| mip 0 按整块向上取整 | 子资源大小按整块向上取整；截除的除法在非整块边界上低估，会把超限的资源当成可放 4 KiB 对齐 | vkd3d-proton 的截除除法 | [推断] |
| 无类型格式按族内最大的元素字节数 | 族内位布局相同，可建成员的元素字节数一致；按 TYPELESS 成员回答会把可建资源当成没有资源格式 | 按取值本身的元素字节数（TYPELESS 是 0） | [参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_format.c:237-314] |
| 深度模板族与深度格式的字节写成四条常量 | 元素字节数表没有这些取值（族内成员全部缺表或仅带标志），字节数按 DXGI 规格的位宽回答，与资源代表的 pipe 格式一致 | 在 `d3d12_format.c` 的表里加块几何列 | [参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_format.c:178-208] |
| 放置偏移按两组分配对齐中较小的一组核对 | 建立入口不知道运行时查询分配信息时给的 `AlignmentRestriction`，按较小的一组核对不会拒绝运行时按另一组放下的合法偏移；运行时自己按分配信息的回答放置 | 只按缺省的 64 KiB 或 4 MiB 核对（会拒绝小资源的 4 KiB 放置） | [推断] |
| 反馈图按私有 `R32G32_UINT` 编码图建 | 编码、着色器写入与转码都按这张图的位定义；D3D 描述只用来算填充尺寸与层数 | 按普通纹理格式建（两种不透明格式没有 pipe 格式，无法取样） | [采样器反馈的设计](../../advanced/sampler-feedback/design.md) |

## 术语

| 术语 | 定义 |
|---|---|
| 描述 | `D3D12DDIARG_CREATERESOURCE_0109`，运行时建堆与资源时给的参数结构。 |
| 完整链 | mip 级数取到最细一级为 1×1：floor(log2(最宽一边)) + 1。 |
| 块 | 格式读写的最小矩形。压缩格式的块是 4×4 像素；非压缩格式是 1×1。 |
| slice | 一个平面在一级 mip 与一层上的字节数。三维与数组不计入。 |
| 资源代表 | 建资源使用的 pipe 格式。无类型格式与深度格式按族内代表回答（formats/design.md 的"资源格式"）。 |

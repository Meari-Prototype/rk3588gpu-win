# CPU 访问纹理的设计

本文件写 CPU 可见堆上的纹理怎样建、行主序描述的行距与片距怎样核对，以及设备能力 1000、1003 与 1060 行主序位的回答。布局类别的其余分支在 [纹理布局的设计](../layouts/design.md)；子资源的口径来自 PanVK 一侧，见 [图像互通的设计](../image-interop/design.md)；运行时的规则见 [platform.md](platform.md)。

## CPU 可见堆上的纹理

堆描述的 `CPUPageProperty` 不是 `D3D12DDI_CPU_PAGE_PROPERTY_NOT_AVAILABLE` 时，这个堆能被 CPU 映射（`d3d12_heap_cpu_visible`）[参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_heap_rules.h:168-175]。这类堆上的纹理只允许线性布局（[纹理布局的设计](../layouts/design.md) 的"布局类别"第 1 条）：`d3d12_layout_rules_layout_mask` 回答 `D3D12_IMAGE_LAYOUT_MASK_LINEAR_ONLY`，PanVK 按线性 tiling 建图像。

理由：线性布局的子资源信息就是 CPU 读写要的全部参数——偏移、行距与片距；u-interleaved 与 AFBC 的交错图案无法用行距与片距表达，要用交错图案向运行时描述，而运行时的 `WriteToSubresource` 与 `ReadFromSubresource` 只按行距、片距与偏移计算地址 [推断]。代价是这类纹理在 GPU 上采样较慢，CPU 读写路径正确比采样性能重要。

子资源信息（`pfnCheckSubresourceInfo`）的回答按布局类别分：

| 布局类别 | 偏移 | 行距 | 片距 |
|---|---|---|---|
| 线性 | 子资源在图像里的偏移（含层距） | PanVK 交回的线性行字节数 | PanVK 交回的表面字节数 |
| u-interleaved、AFBC | 同上 | 0 | 0 |

三个取值来自 PanVK 的子资源入口，口径与 `get_image_subresource_layout` 相同（[图像互通的设计](../image-interop/design.md) 的"子资源的口径"）：偏移是 slice 偏移加层数乘层距，行距是 `tiled_or_linear.row_stride_B`，片距是 `tiled_or_linear.surface_stride_B`。u-interleaved 与 AFBC 的行距与片距不是按行相加的结果，写出来会让运行时的地址计算错位，因此写 0 [推断]。

## 分配信息的布局

运行时的 `WriteToSubresource` 与 `ReadFromSubresource` 按纹理的交错图案换算地址，交错图案取自分配信息的 `Layout` [推断]（依据见 [platform.md](platform.md) 的"运行时怎样换算地址"）。本驱动的两个分配信息查询按下表回答。

描述版（`pfnCheckResourceAllocationInfo`，`d3d12_layout_rules_alloc_layout`）：

| 描述 | `Layout` | 理由 |
|---|---|---|
| `Layout` 为 `ROW_MAJOR` 的描述 | `D3D12DDI_TL_ROW_MAJOR` | 三种放置方式都按线性建 |
| 仅线性掩码的查询成功（PanVK 建得出它的线性图像），不是深度模板或多重采样；二维、一维、三维、多级 mip 与数组都一样 | `D3D12DDI_TL_ROW_MAJOR` | 这类描述在 CPU 可见堆上按线性建；行主序图案加每个子资源的偏移、行距与片距就是线性布局的地址 [推断]（见下面的"多子资源纹理"） |
| 其余（仅线性查询失败；深度模板、多重采样） | 描述的 `UNDEFINED` | 不能放进 CPU 可见堆 |

已建资源版（`pfnCheckExistingResourceAllocationInfo`）按资源实际的布局类别回答：线性时写 `D3D12DDI_TL_ROW_MAJOR`，不论形状；AFBC 与 u-interleaved 写 `UNDEFINED`。不写描述里的 `Layout`：运行时会把描述版回答的 `ROW_MAJOR` 填进建立入口的描述（下一段），描述里留着这个取值，按它回答会与图像实际的交错图案不符。

- 描述版查询的入参是描述、优化标志、对齐限制与节点掩码，没有堆的属性 [SDK: um/d3d12umddi.h:4782-4784]，只能回答"放在 CPU 可见堆上时的布局"。
- 运行时把这个回答的 `Layout` 填进建立入口的描述（开发板实测：探针建纹理时传 `UNKNOWN`，默认堆上的单采样颜色纹理到达建立入口时 `Layout=1`，深度模板与多重采样是 `Layout=0`）。它只填 `Layout`，不填 `pRowMajorLayout`：分配信息结构 `D3D12DDI_RESOURCE_ALLOCATION_INFO_0022` 只有 `Layout`，没有布局表的字段 [SDK: um/d3d12umddi.h:4769-4778]；布局表由运行时按应用的描述算，只有二维（`Dimension==TEXTURE2D`）、`Layout` 为 `ROW_MAJOR` 的公开描述才算（`CDevice::ComputeRowMajorLayout`：开发板上的 `D3D12Core.dll` 判出 `Layout==1` 且 `Dimension==3` 时才调用它，x86 的一份同样判；结果写进 DDI 描述偏移 `0x40`，否则写空）[参考: ext-src/ms-d3d12core-board/bin/system32/D3D12Core.dll（ARM64X 10.0.26100.9457）与 bin/syswow64/D3D12Core.dll（10.0.26100.9278）按公开符号反汇编，符号见同一目录的 sym/ 与 SOURCE.md]。应用没有显式要行主序时，建立入口收到的就是"`Layout=1`、`pRowMajorLayout` 为空"的描述。
- 建立入口按"`Layout` 为 `ROW_MAJOR` 且 `pRowMajorLayout` 非空"认应用显式要的行主序描述（[纹理布局的设计](../layouts/design.md) 的"布局类别"第 2 条）：只在这种情况下取仅线性掩码。运行时填回的 `ROW_MAJOR` 按普通描述选布局，默认堆上的单采样颜色纹理与渲染目标因此按 u-interleaved 或 AFBC 建。CPU 可见堆另按堆的属性只允许线性，CPU 读写路径不受这一条影响。
- 回答 `UNDEFINED` 时运行时没有交错图案可用：两个调用都返回 `S_OK`，读回的内容却与写入无关（开发板实测：256×256 的 `R8G8B8A8_UNORM` 读回 262144 字节中 261120 字节与写入不同）。
- 交错转换（`MipLevelSwizzleTransition`、`PlaneSliceSwizzleTransition`）填 0：行主序图案在每一级 mip 与每个平面上相同，没有转换。

### 多子资源纹理

多级 mip、数组、三维与一维纹理放在 CPU 可见堆上时按线性建，分配信息同样回答 `ROW_MAJOR`。PanVK 线性图像的子资源是一级 mip 的一层：

| 形状 | 子资源的偏移 | 行距 | 片距 |
|---|---|---|---|
| 多级 mip | 这一级 mip 在层里的起点（各级依次排列） | 这一级 mip 的行字节数，按 64 字节取整 | 行距乘这一级的行数 |
| 数组 | 加上层号乘层距（全部 mip 的总字节按对齐取整） | 同上 | 同上 |
| 三维 | 这一级 mip 的起点；一级 mip 含全部片 | 同上 | 相邻两片的距离 |
| 一维 | 同多级 mip；只有一行 | 一行的字节数 | 同行距 |

运行时对每次 `WriteToSubresource` 与 `ReadFromSubresource` 先查这个子资源的子资源信息，再按行主序图案换算元素的地址：映射指针加资源在堆里的偏移、子资源偏移、片号乘片距、行号乘行距与列字节 [推断]（[platform.md](platform.md) 的"运行时怎样换算地址"）。子资源信息交出的三个量来自 PanVK 的子资源入口（上面"CPU 可见堆上的纹理"一节），因此行主序图案对每个子资源都与 PanVK 的实际位置相同；子资源之间只差偏移，按图案换算不会越出这个子资源。

"`ROW_MAJOR` 只用于二维单子资源纹理"是 D3D12 对应用描述里 `Layout` 字段的规则（行主序描述按"行主序描述"一节校验）。分配信息的 `Layout` 是驱动告诉运行时每个子资源按哪种交错图案排列 [推断]，不受这一形状限制。这一结论由开发板上的 `tex_cpu_shapes` 核对（[testing.md](testing.md) 的"开发板上的检查"）。

## CPU 可见堆上的深度模板纹理与多重采样纹理

CPU 可见堆上的深度模板纹理与多重采样纹理按不支持的布局拒绝，返回 `E_NOTIMPL`。判定在 `d3d12_layout_rules_cpu_visible_unsupported`，建立入口的拒绝与描述版分配信息的 `Layout` 都用它：

- 深度模板：D3D12 的可映射堆上不建深度模板纹理，vkd3d-proton 对同一情形同样回 `E_NOTIMPL` [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:750-755]，PanVK 的显式线性布局也要求不是深度模板格式 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:308-330]。
- 多重采样：PanVK 对线性 tiling 只回答 1 采样，多重采样图像只能按最优 tiling 建（[多重采样的设计](../msaa/design.md) 的"可映射堆与分配信息的掩码组"）。

本驱动在建资源之前拒绝，不向后端查询。拒绝行写出堆、格式、尺寸、`SampleDesc.Count`、`Flags`、原因与堆的 `CPUPageProperty`，便于从日志看出运行时要建的是哪一类纹理、堆是能映射的。

分配信息的掩码组不先验地排除这两类描述：`d3d12_layout_rules_alloc_masks` 照列仅线性掩码，由后端回答建不建得出。仅线性掩码不是第一个掩码时，它的查询失败只说明这一描述不能放进 CPU 可见堆：分配信息跳过它，按其余放置方式回答大小，`Layout` 写 `UNDEFINED`，详细开关打开时写一行 `layout mask 0x1 (CPU-visible heap): … the texture cannot be placed in a CPU-visible heap`。行主序描述只有仅线性这一个掩码，它失败时整条描述写 `UINT64_MAX`。

## 行主序描述

`Layout` 为 `D3D12DDI_TL_ROW_MAJOR` 且带 `pRowMajorLayout` 的描述是应用显式要的行主序，按线性建，提交与放置一样（[纹理布局的设计](../layouts/design.md) 的"布局类别"第 2 条）；不带布局表的同一 `Layout` 值是运行时按分配信息回答填回的（上一节），按普通描述选布局。描述里的 `pRowMajorLayout` 是运行时计算出的行距与片距（`D3D12DDIARG_ROW_MAJOR_RESOURCE_LAYOUT` 的 `RowPitch` 与 `SlicePitch`）[SDK: um/d3d12umddi.h:400-404]，它只在建立入口里读，不存进纹理对象。

`pRowMajorLayout` 为空时不加约束：行距与片距由 PanVK 的缺省线性布局选。非空时 `d3d12_layout_rules_row_major_valid` 按下面的次序校验，拒绝时写字段、原值、原因与 `E_INVALIDARG`：

1. 布局字段与指针一致：指针非空而 `Layout` 不是 `ROW_MAJOR` 时拒绝。
2. 形状：只收二维、1 级 mip（`0` 按完整链解析后必须为 1）、1 层、单采样、不带 `DEPTH_STENCIL` 标志的描述。行主序布局的行距与片距是运行时就一个子资源计算的；PanVK 的显式线性布局也只支持非 mip、非数组、单采样的二维图像 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_layout.c:78-95]。
3. 资源格式：`Format` 要有资源格式（平面视频格式没有，`d3d12_texture_rules_block_geometry` 的块字节为 0 时拒绝）。
4. 行距：不小于最宽一行按块取整后的字节数（压缩格式按块列数），且是 `D3D12_LAYOUT_ROW_MAJOR_PITCH_ALIGNMENT`（64）的倍数。
5. 片距：不小于行距乘块行数（压缩格式按块行数），且是 `D3D12_LAYOUT_ROW_MAJOR_DEPTH_PITCH_ALIGNMENT`（64）的倍数。

校验通过之后，建立入口按线性布局建图像，建出后调后端的子资源入口取平面 0、mip 0、层 0 的行距与片距，与描述要求的两个值逐项相同才记下资源；不同时拆掉刚建的图像，写一行原因并返回 `E_NOTIMPL`。这一步是"布局只有一份"的收口：应用按自己的行距读写，图像的实际行距必须是同一个值，前端不重算、不覆盖 PanVK 的布局。

1003 的四项子能力使运行时的行距与片距与 PanVK 的缺省线性布局相同：

- `PitchAlignment` 为 64，等于 PanVK 线性图像的行距对齐；`DepthPitchAlignment` 为 64，等于它的片距对齐（`pan_linear_or_tiled_row_align_req` 对 v10 上本驱动支持的格式都是 64；平面 YUV 是 16、10 位平面格式是 1，本驱动不支持这类格式；片距按同一对齐取整）[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_layout.h:175-231]、[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_mod.c:617-691]。
- `BaseOffsetAlignment` 为 64，等于显式线性布局对子资源偏移的对齐要求。
- `MaxElementSize` 为 16，是资源格式的最大块字节（BC2、BC3、BC5、BC6H、BC7 的块是 16 字节，R32G32B32A32 的元素也是 16 字节）。
- `Flags` 为 `D3D12DDI_ROW_MAJOR_LAYOUT_FLAG_NONE`：片距只能是行距乘块行数再按 64 对齐的结果，本驱动不接受更大的片距。

这些取值同时用于校验与回答，两处引用同一组常量（`d3d12_layout_rules.h` 的 `D3D12_LAYOUT_ROW_MAJOR_*`）。

## 设备能力的 1000、1003 与 1060

| 能力 | 收的大小 | 回答 |
|---|---|---|
| 1000 | `D3D12DDI_TEXTURE_LAYOUT_CAPS` 12 字节、`_0001` 16 字节 | 全为 0：设备相关布局与交错个数 0、64KB 标准交错为假；`_0001` 的行主序位为假 |
| 1060 | `D3D12DDI_TEXTURE_LAYOUT_CAPS_0026` 20 字节 | 全为 0：与 1000 的 `_0001` 同一回答，另报不可索引的交错图案；18 个交错图案的数组形式全为 0 |
| 1003 | `D3D12DDI_ROW_MAJOR_LAYOUT_CAPS` 20 字节 | 两组 `SubCaps` 的 `MaxElementSize=16`、`BaseOffsetAlignment=64`、`PitchAlignment=64`、`DepthPitchAlignment=64`，`Flags=NONE` |

1000 的第一版（12 字节）没有 `SupportsRowMajorTexture` 字段，回答函数按 `DataSize` 清零，两版的摘要不同：`_0001` 版写 `row_major=FALSE`，第一版写"没有行主序字段"。1060 的 20 字节结构多一个 `IndexableSwizzlePatterns`，报假。

行主序位（`SupportsRowMajorTexture`）报假的原因：这一位为真时，运行时在建设备时要求内核驱动报跨适配器纹理（`DXGK_VIDMMCAPS` 的 `CrossAdapterResourceTexture`），本项目的内核驱动只报 `CrossAdapterResource`。报真时 11_0 等级的建设备以 `0x887A0020` 失败（开发板实测）；运行时的核对条件与校验串见[运行时对能力的查询](../../loading/caps/platform.md)的"行主序纹理与跨适配器纹理"。行主序纹理是跨适配器共享用的布局，没有跨适配器纹理时运行时不建行主序纹理 [推断]。

报假不改变本模块的其余部分：行主序描述的核对（`d3d12_layout_rules_row_major_valid`）、建立后的行距与片距核对、CPU 可见堆上的线性布局与 1003 的回答都保留。内核驱动报跨适配器纹理之后，把 1000 与 1060 的这一位改回真即可。

1003 的 `pInfo` 是 {布局, 功能单元} 两个 UINT：开发板实测 `DataSize=20`；`pInfo` 没有记进日志，布局位与功能单元按"日志里没有非法取值行"推定为 {`D3D12DDI_TL_ROW_MAJOR`, 0} [推断]（[platform.md](platform.md)）。本驱动把两个 `SubCaps` 填同一组取值 [推断]：线性布局在三个功能单元上相同，运行时按功能单元取哪一组都得到同一份回答；布局不是行主序或功能单元超出枚举时写一行取值，回答不变，与 1074 的非法输入同一种做法。

1001、1010 与 1061 的回答不变（设备相关交错仍为 0）：这三个类型的取值集合没有行主序一项，1000 与 1060 的行主序位才是这一能力的开关，现报假。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| CPU 可见堆只建线性布局 | 线性布局的子资源信息就是 CPU 读写要的全部参数；交错图案无法用行距与片距表达 | 报告一个设备相关交错，让 CPU 可见堆上的纹理按 u-interleaved 建 | [推断] |
| 仅线性查询成功的颜色描述在分配信息里回答 `ROW_MAJOR`，不论形状；已建资源按实际布局回答 | 运行时按分配信息的布局换算 CPU 读写的地址 [推断]；这类描述在 CPU 可见堆上是线性，每个子资源都是行主序，偏移、行距与片距由子资源信息交出；已建资源的回答对默认堆上的 AFBC、u-interleaved 纹理不写 `ROW_MAJOR` | 回答 `UNDEFINED`（运行时无图案可用，读写落空）；只对二维单子资源回答 `ROW_MAJOR`（多级 mip、数组、三维与一维的 CPU 读写落空）；在 CPU 可见堆上拒绝多子资源纹理（应用在 UMA 设备上不能用 CPU 读写这类纹理）；报告设备相关布局并用交错图案描述行主序（要改 1000、1060 的布局个数，图案仍是行主序） | 开发板实测（二维单子资源）；[推断] |
| 建立入口按 `pRowMajorLayout` 区分应用显式要的行主序与运行时填回的 `ROW_MAJOR` | 运行时只把分配信息回答的 `Layout` 填回建立入口的描述，不填布局表；布局表只有二维、应用声明 `ROW_MAJOR` 的描述才有 [参考: ext-src/ms-d3d12core-board/bin/system32/D3D12Core.dll（ARM64X 10.0.26100.9457）中 `CDevice::ComputeRowMajorLayout` 与其调用点的反汇编] | 见到 `Layout=ROW_MAJOR` 即按线性建（默认堆上的颜色纹理失去 AFBC 与 u-interleaved）；改分配信息回答 `UNDEFINED`（CPU 读写落空）；用注册表开关按两种回答并存（多一个要维护的开关，事实已经查清） | 开发板实测；[SDK: um/d3d12umddi.h:4769-4778] |
| CPU 可见堆上的多重采样纹理回 `E_NOTIMPL` | 线性图像只有 1 采样；与深度模板纹理同一条判定 | 在可映射堆上按最优 tiling 建（运行时按行主序图案读写，地址错位） | [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:1356-1364] |
| CPU 可见堆上的深度模板纹理回 `E_NOTIMPL` | D3D12 的可映射堆上不建深度模板纹理，vkd3d-proton 对同一情形同样不支持；在建资源之前拒绝，不浪费一次后端查询 | 回 `E_FAIL` 或按某一种交错建出（应用读不到正确布局） | [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:750-755] |
| 仅线性掩码照查，失败时只说明不能放进 CPU 可见堆 | 能否建出线性图像由后端回答，不在前端另写一份先验判定；跳过失败的仅线性掩码，分配信息按其余放置方式给出，不把整条描述写成 `UINT64_MAX` | 先验地按深度模板、多重采样不查仅线性（与后端的回答可能不一致）；三种掩码一律查且任一失败就拒绝（4、8、16 采样全部无法创建） | 开发板实测 |
| 行主序布局只收二维、1 级 mip、1 层、单采样 | 运行时只在这样的描述上计算一个子资源的行距与片距；PanVK 的显式线性布局也只支持这种图像 | 收下所有形状，按缺省线性布局建（应用要求的行距与片距得不到保证） | [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_layout.c:78-95] |
| 建立后按实际布局核对行距与片距 | 布局只有一份；应用按自己的行距读写，图像的实际行距必须是同一个值 | 只按描述建、不核对（对不上时应用的读写错位，日志看不出原因） | [推断] |
| 1003 的子能力取 PanVK 线性图像的对齐 | 运行时按这两个对齐算行距与片距，取同一组值才能与 PanVK 的缺省线性布局相同 | 取 4 KiB 或格式最大块字节作为行距对齐（运行时的行距与 PanVK 的布局不同，行主序纹理全部被拒） | [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_layout.h:175-231] |
| 1003 的 `Flags` 报 `NONE` | 片距是固定值（行距乘块行数），本驱动不接受更大的片距；报 `FLEXIBLE_DEPTH_PITCH` 与校验不一致 | 报 `FLEXIBLE_DEPTH_PITCH` 让运行时可给任意片距 | [推断] |
| 1000 与 1060 的行主序位报假 | 运行时把这一位与内核驱动的跨适配器纹理能力绑在一起核对，内核驱动不报时建设备失败 | 报真（11_0 等级无法创建设备）；在用户态驱动里按等级分别回答（同一能力两种回答，运行时的核对条件变化时再次失败） | 开发板实测；[SDK: shared/d3dkmthk.h:2340-2351] |
| 1000 与 1060 按 `DataSize` 认版本 | 12 字节的第一版没有行主序字段，按 16 字节的位置写会越过 `DataSize` | 不分版本一律写 | [SDK: um/d3d12umddi.h:170-176、:2699-2708、:5527-5539] |
| 1003 的非法 `pInfo` 仍按同一组子能力回答 | `pInfo` 是布局与功能单元的枚举，本驱动只有一种布局；真收到非法取值时回答同一份比回 0 更接近它的能力，与 1074 同一种做法 | 回 `E_INVALIDARG` 或回 0 | [推断] |

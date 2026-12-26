# 采样器反馈的设计

本文件写采样器反馈的编码、四种命令操作、着色器一侧的降低与前提、层级的判定（本适配器回答 0，路径按 0.9 实现），以及与 vkd3d-proton 的不同。DDI 入口、接受的取值与日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 概述

应用以两种不透明格式之一建二维纹理，宽高、mip 数与数组大小取自配对纹理，单采样，布局 `UNKNOWN`，带 `ALLOW_UNORDERED_ACCESS` 标志 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:225-246]。格式是 `DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE`（189）与 `DXGI_FORMAT_SAMPLER_FEEDBACK_MIP_REGION_USED_OPAQUE`（190）。建资源结构多一项 `SamplerFeedbackMipRegion`。

反馈图由格式识别。DDI 的资源标志另有一位 `D3D12DDI_RESOURCE_FLAG_0073_SAMPLER_FEEDBACK`（0x800）[SDK: d3d12umddi.h:380-394]，规范的资源属性与 DDI 一节都没有写运行时会给这一位 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:1007-1096]。开发板实测：系统自带的运行时对两种反馈图交下 `Flags=0x98`，即 `SIMULTANEOUS_ACCESS`（0x8）、`SHADER_RESOURCE`（0x10）与 `UNORDERED_ACCESS`（0x80），不带 0x800。因此本驱动对两种格式不要求 0x800，带不带都收，与 vkd3d-proton 只按格式判反馈图相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/vkd3d_private.h:6812-6816]；运行时另给的 `SIMULTANEOUS_ACCESS` 与 `SHADER_RESOURCE` 也收下。普通格式带 0x800 仍在 `Format` 一项拒绝，缓冲带 0x800 仍在缓冲的 `Flags` 一项拒绝。

反馈图不进共享描述。共享描述块按 D3D 格式记录布局，打开方按 D3D 格式重建图像；反馈图的图像是本驱动私有的 `R32G32_UINT` 编码图，两种不透明格式没有 Vulkan 对应格式，打开方无法创建同一张图。建堆与资源入口在建堆之前算共享描述，遇到反馈图时不做普通纹理的图像查询，写一行详细档说明（每个进程只写第一次，之后只计数），描述块只写堆一段（不带资源），资源仍然正常建立。

MinMip 解码成一层 `R8_UINT`，每个纹素是该区域请求过的最细 mip，没有请求是 0xFF [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:389-391]。MipRegionUsed 解码成与配对纹理同 mip 数的 `R8_UINT`，请求过是 0xFF、没有是 0 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:434-462]。MinMip 的数组大小为 1 时还可以与缓冲互相转码。

本驱动按 vkd3d-proton 的结构实现：反馈图是一张驱动私有的 `R32G32_UINT`、1 级 mip 的图像；反馈 UAV 是它的 2D 或 2D 数组存储视图；写入由应用的着色器按 64 位原子完成；转码由六份内部计算着色器完成；清除与丢弃是整张清零；拷贝按填充尺寸整张复制。

## 编码

私有图像的一个纹素是 64 位，即 `R32G32_UINT` 的两个 32 位字。位图如下：

| 位 | 含义 |
|---|---|
| 0～59 | 15 级 mip，每个 mip 占 4 位。第 4L～4L+3 位依次是自身、右邻、下邻、对角在该级被访问 |
| 60～63 | MinMip 的最小 mip 加 1。0 表示没有请求（解码为 0xFF） |

- MinMip 只用第 60～63 位：写入时把"该区域请求的最细 mip 加 1"放进这 4 位。值大于 14、或应用写 0xFF 时写 0。
- MipRegionUsed 只用第 0～59 位：第 L 级的 4 位分别是该区域在第 L 级的自身、右邻、下邻、对角是否被访问。第 60～63 位不使用。
- 解码 MinMip 时先看第 0 级的四位（自身或邻位）：任一置位，解码值就是 0；没有时以第 60～63 位的值减 1 作起点，再逐级扫描更粗的 mip，任一级有覆盖该区域的访问就把解码值改成那一级；一直没有请求是 0xFF [参考: ext-src/vkd3d-proton/libs/vkd3d/shaders/sampler_feedback_decode.h:44-107]。
- 解码 MipRegionUsed 的第 L 级时取第 4L～4L+3 位，任一位置位就是 0xFF，否则是 0。

写入由翻译库产生：HLSL 的 `FeedbackTexture2D<…>::WriteSamplerFeedback*` 在 DXIL 里是操作 174～177；翻译库把反馈纹理声明成 `R64ui` 的存储图像，每次写入计算 1～2 个整数 mip 与最多 2×2 个区域，做一次 64 位原子或 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:1146-1229]。四种写入是 `WriteSamplerFeedback`、`WriteSamplerFeedbackLevel`、`WriteSamplerFeedbackBias` 与 `WriteSamplerFeedbackGrad`；本驱动对前两种各有一份语料并已编译验证，后两种没有语料，未验证。像素着色器里按子组选一个车道写。

## 填充尺寸

私有图像的宽高不是配对纹理的尺寸，而是解码区域数按 16 对齐、低 4 位换成 mip 区域宽高的对数 [参考: ext-src/vkd3d-proton/libs/vkd3d/vkd3d_private.h:6840-6862]：

1. 第 0 级解码后的宽高等于配对纹理宽高各除以区域宽高，向上取整。
2. 两个数各清掉低 4 位，再或上区域宽高的以 2 为底的对数（4 得 2，8 得 3，16 得 4）。
3. 清位之后小于区域数时再加 16。

对齐之后，解码第 0 级时可以从纹素的低 4 位读回区域的对数，从而还原区域数。填充尺寸的例子：

| 配对与区域 | 解码尺寸 | 填充尺寸 |
|---|---|---|
| 256×256，8×8 | 32×32 | 35×35 |
| 100×100，8×8 | 13×13 | 19×19 |
| 100×100，4×4 | 25×25 | 34×34 |
| 64×16，8×4 | 8×4 | 19×18 |
| 8×8，4×4 | 2×2 | 2×2 |

mip 区域每一维是 2 的幂、不小于 4、不大于配对纹理 0 级的一半 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:215-223]；深度为 0 或 1。

## 四种操作

### 清除

`ClearUnorderedAccessViewUint` 对反馈图把整张私有图像清成 0，即"没有为任何 mip 写入反馈" [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:279-285]。范围固定为 0 级 mip、全部层；应用给的清除值与矩形不参与，第一次遇到时写一行说明（写出清除值与矩形个数）。清除值是 0 而不是 0xFF：解码时 0 同样表示没有请求。

### 拷贝

反馈图只能用 `CopyResource` 拷贝 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:497-500]。两端都必须是反馈图，且描述相同：格式、宽高、mip 数、数组大小、采样数与 mip 区域任一项不同，编码与填充尺寸就不同，不能按一张拷到另一张。拷贝范围是 0 级 mip、全部层、填充宽高。`CopyTextureRegion` 任一侧是反馈图时写原因跳过，不进入出错态。

### 丢弃

`DiscardResource` 对反馈图做整张清零，与清除同一个动作。规范要求放置的反馈图"can use a clear or discard command list API"变成已清除 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:285]。子资源范围与矩形不参与；本驱动开着的渲染通道先结束再录清零，因为 `vkCmdClearColorImage` 只能在渲染通道之外调用。

### 转码

转码经 `ResolveSubresourceRegion` 的方式 4（编码）与 5（解码）[参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:502-512]。方式 4 的反馈图是目的，方式 5 的反馈图是源；另一端是宽高不小于解码尺寸的 `R8_UINT` 纹理，或 MinMip 单层时的缓冲。矩形与目的坐标在解码坐标系里，子资源号 `UINT_MAX` 表示整个资源、且不能与矩形同时使用。

核对次序（`d3d12_feedback_transcode_valid`）：

1. 方式必须是 4 或 5。
2. 反馈图描述按建资源的规则核对。
3. 另一端是缓冲时：只有 MinMip、数组大小为 1、格式 `UNKNOWN`、单采样；缓冲字节数不小于解码纹素数。另一端是纹理时：二维、`R8_UINT`（解码目的也可以 `R8_TYPELESS`）、宽高不小于解码尺寸、数组大小与反馈图相同、mip 数等于 1（MinMip）或配对纹理的 mip 数（MipRegionUsed）。
4. 两端子资源必须都是单个或都是 `UINT_MAX`；`UINT_MAX` 时不能用矩形。
5. MinMip 的纹理转码两端子资源号是同一个层号。MipRegionUsed 的两端各给子资源号 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:509]，两端可以不同，各按 `mip + 层 × mip 数` 拆出自己的级与层；录制给反馈图建它那一层的视图，给 `R8_UINT` 一端建它自己那一级、那一层的视图。运行时的 `ValidateResolveSubresourceRegion` 不要求两端相同；vkd3d-proton 同样收下，注释称"it works on native drivers" [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:19580、19816]。
6. 矩形非空、坐标非负，只按源一端那一级限制：解码时不超过反馈图那一级的解码尺寸，编码时不超过转码纹理那一级的尺寸（缓冲取解码尺寸）。目的一端由目的坐标加矩形宽高的核对保证，规范定义源、目的矩形同样大小 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:505]。

每一趟覆盖的宽高（`d3d12_feedback_transcode_extent`）：反馈图那一级的解码尺寸，另一端是纹理时再取另一端那一级宽高中较小的一个；两端的级只在 MipRegionUsed 单个子资源两端不同时不同。规范只要求转码纹理 0 级不小于解码尺寸、mip 数取配对纹理的 mip 数 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:517-527]；宽高不是 2 的幂时，较细的级可以比该级的解码尺寸小。例：配对纹理 100×100、区域 8×8、7 级，各级解码宽 13、7、4、2、1、1、1；13×13、7 级的转码纹理各级宽 13、6、3、1、1、1、1，覆盖宽取较小者，超出的区域不转码。vkd3d-proton 同样只覆盖两者都有的部分（"Transcoded output doesn't have to cover everything. Cover minimum."）[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:19248、19688]。单个子资源的目的范围：本趟宽高取矩形，没有矩形时取覆盖尺寸；目的坐标加这一宽高，编码时不超过反馈图那一级的解码尺寸，解码到纹理时不超过纹理那一级的尺寸，解码到缓冲时不超过解码尺寸；超出时按 `DstX` 或 `DstY` 拒绝。

派发次数：MinMip 每一层一趟；MipRegionUsed 每一层的每一级一趟。`UINT_MAX` 时按层与级展开。每一趟派发六份着色器中的一份：编码两种（MinMip 的纹理源与缓冲源、MipRegionUsed），解码三种（MinMip 到纹理、MinMip 到缓冲、MipRegionUsed）。MipRegionUsed 逐级转码时，级与级之间插一次计算屏障，因为下一级要读上一级写的纹素。

### 转码着色器

六份着色器在 `src/panfrost/d3d12/internal_shaders/`，共用 `sfb_common.glsl`：

| 着色器 | 用途 |
|---|---|
| `sfb_encode_min_mip.comp` | 把 `R8_UINT` 纹理里的最小 mip 编码进 MinMip 图 |
| `sfb_encode_min_mip_buffer.comp` | 同上，源是一维字节缓冲 |
| `sfb_encode_mip_used.comp` | 把 `R8_UINT` 纹理的每一级编码进 MipRegionUsed 图 |
| `sfb_decode_min_mip.comp` | 把 MinMip 图解码到 `R8_UINT` 纹理 |
| `sfb_decode_min_mip_buffer.comp` | 同上，目的是字节缓冲 |
| `sfb_decode_mip_used.comp` | 把 MipRegionUsed 图的每一级解码到 `R8_UINT` 纹理 |

第 0 套 0 号绑定是一个 2 张图像的存储图像数组，下标 0 是源、1 是目的。工作组是 8×8×1，组数按解码宽高除以 8 向上取整，层号作 z。推常量给出源与目的坐标系里的偏移、宽高、源与目的 mip，以及缓冲一侧的 GPU 地址；编码与解码各一个结构体，单测按生成码流里的成员偏移核对。缓冲按字节编址：解码每纹素 1 字节，编码按字节读。

## 着色器一侧的降低与前提

反馈纹理在 DXIL 绑定里与同寄存器的 UAV 纹理经过同一条描述符表路径：第 0 套 0 号绑定的堆、`descriptor_type` 为 `IDENTITY`、辅助数组为空。根 UAV、根 SRV 与没有表覆盖的情形按普通纹理的同一原因拒绝。

写入是 64 位图像原子或。要让这一点在 Mali 上成立，需要以下几项：

- 翻译库在 `OpCapability Int64ImageEXT` 下把反馈纹理声明成 `R64ui` 的存储图像。
- PanVK 在 Mali 第 9 代起报 `VK_EXT_shader_image_atomic_int64` 与 `shaderImageInt64Atomics`，`vk_physical_device_get_spirv_capabilities` 因此回答 `Int64ImageEXT` [参考: ext-src/mesa-main/src/vulkan/registry/vk.xml:35159-35161]。
- `R64_UINT` 图像在 Mali 上别名成 `RG32UI`（8 字节步长），纹素地址降到 `nir_lea_tex_pan` 之后取前两个字拼成 64 位，bifrost 发射 `ATOM.i64` 或 `ATOM_RETURN.i64`。
- 翻译库的码流还声明 `Int64Atomics`、`GroupNonUniform`、`Ballot`、`GroupNonUniformArithmetic` 与 `ImageQuery`。前三项来自同一 64 位特性与 PanVK 的 `subgroupSupportedOperations`，图像大小查询用来读填充纹素的低 4 位区域对数与数组层数。

被否决的做法：D3D12 前端把反馈纹理从 `R64_UINT` 改写成 `R32G32_UINT`，用两次 32 位原子拼出 64 位。理由：改写的不是一张图而是所有 64 位图像指令，而 Mali 后端已经支持 `R64_UINT` 的别名与 64 位原子，这一层改写不再需要。

限制：反馈纹理只能是二维（可带数组）。反馈纹理的写入是一次 64 位原子或；R64 图像的加载与存储由 `pan_nir_lower_image_64bit` 降低，可以编译，含别的 64 位图像用法的码流不另拒绝。

## 层级的判定

能力 1070 与 1006 的 `SamplerFeedbackTier` 按下面的次序判定（`d3d12_caps_options.c` 的 `caps_sampler_feedback_from`，两处共用）：

1. 后端不报 `shaderInt64` 时回答 0，原因写"缺少 64 位整数着色器支持"。反馈纹理的写入是一次 64 位图像原子，缺这一项写不进。
2. 报出的最高着色器模型低于 6.5 时回答 0。D3D12 运行时要求层级高于 0 的驱动报 6.5，不满足时报非 0 会在建设备时移除设备。
3. 本适配器报的可编程采样位置层级低于 1 时回答 0，原因行写出这一层级的取值。层级取自 1006 的 `ProgrammableSamplePositionsTier` 那一项的同一个取值函数。
4. 三项都满足时回答 90（`TIER_0_9`）。

现状：本适配器的可编程采样位置层级是 0（Mali 光栅化不按采样位置表取点，见[能力回答的设计](../../loading/caps/design.md)的"1006 的可编程采样位置层级"），因此回答 0，本适配器上反馈图不可用：运行时按层级 0 不让应用建反馈图 [推断]，下面各节的建图、视图、着色器写入、清除、拷贝、丢弃与转码代码保留在驱动里、由单测覆盖，但在本适配器上不会被调用。层级变为 1 时，第 3 条不再成立，回答自动回到 90。

第 3 条的依据：

- 转码是应用读写反馈图的唯一途径："Feedback maps are transcoded to and from an application-usable format using the API ResolveSubresourceRegion with resolve modes D3D12_RESOLVE_MODE_ENCODE_SAMPLER_FEEDBACK and D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK." [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:500-503]。
- 运行时在可编程采样位置层级为 0 时拦下全部 `ResolveSubresourceRegion`：开发板上的 `D3D12Core.dll` 按公开符号反汇编，建设备时 `NDXGI::CDevice::OverrideDriverDDIs` 读设备对象里驱动在 1006 报的 `ProgrammableSamplePositionsTier`，为 0 时把 3D 命令列表表的下标 54（`pfnResourceResolveSubresourceRegion`）换成运行时的桩；桩调用 `RemoveCommandList`，以 `E_FAIL` 把命令列表置为出错，不调用驱动，也不区分解析方式。ARM64 与 ARM64EC 两份代码相同。
- 参数核对 `ValidateResolveSubresourceRegion` 本身不因这一层级拒绝方式 4、5：它只在层级为 0 时拒绝带 `ALLOW_DEPTH_STENCIL`、`VIDEO_DECODE_REFERENCE_ONLY` 或 `VIDEO_ENCODE_REFERENCE_ONLY` 标志的资源，核对失败回 `E_INVALIDARG`；开发板上 `Close` 回的是 `E_FAIL`，与桩一致。
- 报 0.9 而转码被拦下，等于报出应用用不了的能力。报可编程采样位置层级 1 来放行转码也不行：硬件做不到，应用设的采样位置会被忽略。

不回答 1.0 的理由：层级 1.0 要求采样器支持所有纹理寻址模式，并且反馈写入方法不受传入的着色器资源视图限制 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:83-99]。本驱动实现的是层级 0.9 的两种寻址模式（WRAP 与 CLAMP），写入方法按 0.9 的视图限制使用（`MostDetailedMip` 为 0、mip 覆盖资源的全部级、`PlaneSlice` 为 0、`ResourceMinLODClamp` 为 0；数组视图另要求 `FirstArraySlice` 为 0、`ArraySize` 覆盖全部元素）。1.0 的寻址模式与视图自由度尚未实现。

1070 的查询载荷是一个 4 字节的枚举，头文件没有给它结构 [推断]。1006 的 `SamplerFeedbackTier` 从 `D3D12DDI_D3D12_OPTIONS_DATA_0073` 起有这一字段（100 字节），`_0025` 等更早的版本没有，回答函数按 `DataSize` 决定写不写。

## 整条路径的审查

下表按规范、vkd3d-proton 与开发板上运行时的反汇编，把建图、视图与清除、着色器写入、转码、拷贝与命令列表记录逐项对照一次。这条路径在本适配器上走不到（见"层级的判定"），层级条件变化后会直接被用到。

| 项 | 参考位置 | 本驱动位置 | 结论 |
|---|---|---|---|
| 反馈图描述：两种格式、二维、单采样、布局 `UNKNOWN`、带 UAV 位、mip 区域规则 | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:215-246]；[参考: ext-src/vkd3d-proton/libs/vkd3d/vkd3d_private.h:6812-6816] | `d3d12_feedback_rules.h` 的 `d3d12_feedback_desc_valid` | 一致 |
| 私有图像的填充宽高与低 4 位区域对数 | [参考: ext-src/vkd3d-proton/libs/vkd3d/vkd3d_private.h:6840-6862] | `d3d12_feedback_padded_extent`、`d3d12_texture.c` | 一致 |
| 反馈 UAV：`R32G32_UINT`、0 级、全部层 | 本文件"编码"一节（与 vkd3d-proton 同一种私有图像） | `d3d12_texture_view.c` 的 `pfnCreateSamplerFeedbackUnorderedAccessView` | 一致 |
| 清除：整张清零，清除值与矩形不参与 | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:279-285]；[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:15876-15886] | `d3d12_cmd_clear.c` | 一致 |
| 丢弃：整张清零 | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:285] | `d3d12_cmd_rt.c` | 一致（vkd3d-proton 不做特殊处理，见上表） |
| 着色器写入：四种 `WriteSamplerFeedback*` 降低为一次 64 位图像原子或 | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:1146-1229] | 翻译库与 `d3d12_dxil_bindings.h`、PanVK 的 64 位图像原子 | 一致；`Bias`、`Grad` 两种没有语料，未验证 |
| 转码方式、另一端的维度、格式、0 级宽高、数组大小、mip 数、采样数 | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:513-527]；运行时 `ValidateResolveSubresourceRegion`（另一端格式只收 `R8_UINT` 与 `UNKNOWN`，MinMip 的另一端 1 级，MipRegionUsed 两端 mip 数相同，数组大小相同，另一端单采样） | `d3d12_feedback_transcode_valid` | 一致；解码目的另收 `R8_TYPELESS`，运行时在前面已拒绝，不影响 |
| 转码纹理较细的级比该级解码尺寸小 | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:517-527]；[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:19688] | `d3d12_feedback_transcode_extent`、`d3d12_resolve_feedback_plan_make`、`d3d12_cmd_resolve.c` | 按两者较小者覆盖，规范允许的 13×13、7 级能建出 |
| MipRegionUsed 两端子资源号不同 | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:509] | `d3d12_feedback_transcode_valid`、`d3d12_cmd_resolve.c` | 两端各按自己的级与层建视图，覆盖宽高与矩形上限取两端那一级的较小者 |
| `UINT_MAX` 与矩形不能同时使用；两端都给单个或都给 `UINT_MAX` | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:509-511] | `d3d12_feedback_transcode_valid` | 一致 |
| 缓冲一端：MinMip、单层、`UNKNOWN`、字节数不小于解码纹素数，数据从缓冲开头放起 | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:533-554] | `d3d12_feedback_transcode_valid`、`sfb_*_buffer.comp` | 一致 |
| 编码与解码的位定义 | [参考: ext-src/vkd3d-proton/libs/vkd3d/shaders/sampler_feedback_encode.h:1-34]；[参考: ext-src/vkd3d-proton/libs/vkd3d/shaders/sampler_feedback_decode.h:44-107] | `internal_shaders/sfb_*.comp` | 一致 |
| 转码另一端的资源标志由应用决定 | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:529-532] | `d3d12_resolve_feedback_plan_make` 要求 UAV 位 | 不符，已作为限制写在"转码两端要求 UAV 的限制"；补齐要另建采样图像读、颜色附件写的图形路径，不在本次修改 |
| 拷贝：只有 `CopyResource`，两端描述相同；`CopyTextureRegion` 任一侧是反馈图时跳过 | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:497-500] | `d3d12_cmd_copy.c`、`d3d12_cmd_tcopy.c` | 一致 |
| 状态与屏障：反馈图可带 `SIMULTANEOUS_ACCESS`，`RESOLVE_SOURCE`、`RESOLVE_DEST` 可由 `COMMON` 隐式提升 | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:495] | 增强屏障（运行时交下的反馈图布局保持 `COMMON`，`RESOLVE` 同步与访问并入全局屏障） | 一致；开发板实测：反馈图的屏障 `layouts 0x0->0x0`，转码纹理 `sync 0x1->0x400 access 0x0->0x1000 layouts 0x0->0xa` 由驱动收下 |
| 命令列表记录：MipRegionUsed 级与级之间的计算屏障 | 本文件"转码"一节 | `d3d12_cmd_resolve.c` 的 `resolve_feedback_record` | 一致 |
| 能力层级 | 运行时 `NDXGI::CDevice::OverrideDriverDDIs`（见"层级的判定"） | `d3d12_caps_options.c` | 按可编程采样位置层级回答 0；报 0.9 时转码被运行时拦下 |

## 与 vkd3d-proton 的不同

| 不同 | 本驱动 | vkd3d-proton |
|---|---|---|
| 解码到纹理用计算着色器写 `r8ui` 存储图像 | 本驱动的内部着色器只有计算一种 | 用片元着色器画到渲染目标 |
| 取四邻用四次纹素读取（`imageLoad`）加边缘钳位 | 不需要采样器状态与整数格式的 gather | `textureGather` 在两个整数坐标的交点取样 |
| `DiscardResource` 对反馈图整张清零 | 规范要求放置的图经清除或丢弃命令变成已清除 | 不做特殊处理 |
| MinMip 转码收矩形与目的坐标 | 规范对两种反馈图都定义了矩形语义 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:505-511] | MinMip 忽略源矩形与目的坐标（注释称各家驱动都忽略） [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:19620、19704] |
| 两端子资源号必须同为单个或同为 `UINT_MAX` | 规范要求两端同时给出单个子资源号，或同时给出 `UINT_MAX` [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:509] | 一端为 `UINT_MAX` 时改成另一端的号 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:19366-19371] |
| 没有矩形时，目的坐标加覆盖宽高超出目的一端那一级（编码是反馈图的解码尺寸，解码是纹理那一级的尺寸）就拒绝，写 `DstX` 或 `DstY` 的原因行 | 规范定义源矩形与目的矩形同样大小 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:505]；悄悄截短会让应用读到一块没有写的区域，而拒绝有原因行可查 | 从目的宽高减去目的坐标，再与源的解码尺寸取较小者，只在目的坐标本身越界时不录 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:19239-19245、19690-19697] |
| `ResolveSubresourceRegion` 的 `Format` 参数不参与转码核对 | 运行时只核对它是可识别的格式 | 不是 `R8_UINT` 时整条命令不录 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:19802-19830] |

## 转码两端要求 UAV 的限制

规范把转码另一端（`R8_UINT` 纹理）的 `flags` 交给应用决定 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:529-532]。vkd3d-proton 用采样图像读、用颜色附件写，不要求应用给这一端 UAV 位。本驱动的转码着色器以存储图像读写，两端都必须是存储图像：

- 反馈图本身由描述校验要求 `ALLOW_UNORDERED_ACCESS`。
- 另一端的 `R8_UINT` 纹理也必须带 `ALLOW_UNORDERED_ACCESS`，否则方式 4、5 按 `Flags` 一项拒绝并写原因。

代价：应用按规范建的不带 UAV 位的转码纹理在本驱动上被拒。支持不带 UAV 的一端（改用采样图像与渲染目标）记为后续可补项，当前不接受这种描述。

## 格式能力的缺口

`pfnCheckFormatSupport` 对格式 189、190 仍回答 0。原因：DDI 的格式能力是一张 20 位的表，没有"二维纹理""mip""`SAMPLER_FEEDBACK`"这三位；纹理格式模块也没有这两种不透明格式的换算。因此运行时在 `CheckFeatureSupport` 或 `CheckFormatSupport` 上会判两种格式不受支持，即使应用跳过这些查询直接建反馈图也能建成。补这一项要扩格式能力表与格式模块，属未完成缺口。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 反馈图按格式识别，`SAMPLER_FEEDBACK` 位可有可无 | 规范只按格式与 `ALLOW_UNORDERED_ACCESS` 定义反馈图；开发板实测运行时不给这一位，驱动不能要求运行时不给的位 | 要求带 0x800（开发板上两种反馈图都无法创建） | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:225-246]；开发板实测 `Flags=0x98` |
| 私有编码照 vkd3d-proton 的位图 | 编码、着色器写入与转码三处的位定义一致；与参考实现可逐项对照 | 另设一套编码 | [参考: ext-src/vkd3d-proton/libs/vkd3d/shaders/sampler_feedback_encode.h:1-34] |
| 解码用计算着色器 | 内部着色器只有计算一种，`R8_UINT` 的类型化 UAV 已支持 | 片元着色器画到渲染目标 | 本驱动的内部着色器清单 |
| 四邻用四次纹素读取（`imageLoad`）加钳位 | 不需要采样器状态，也不依赖整数格式的 gather | `textureGather` | [推断] |
| 清除与丢弃整张清零并忽略参数 | 规范的"已清除"只要求没有反馈；整张清零一次完成 | 按子资源与矩形逐段清（记录长度随参数增长） | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:279-285] |
| 拷贝要求两端描述相同 | 描述不同则编码与填充尺寸不同，按一张拷到另一张会写出错位的纹素 | 按目的描述裁剪源范围 | [推断] |
| 转码两端都用存储图像 | 内部着色器只有计算一种，读写都经存储图像 | 采样图像读、颜色附件写（要另建一条图形路径） | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:529-532] |
| 路径按 0.9 实现，不按 1.0 | 0.9 的两种寻址与写入路径已实现；1.0 的寻址模式与视图自由度没有 | 报 1.0（运行时按 1.0 的规则验收时会失败） | [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:83-99] |
| 可编程采样位置层级为 0 时层级回答 0 | 运行时拦下全部 `ResolveSubresourceRegion`，反馈图读不出也写不进应用可读的格式 | 照报 0.9（应用能建反馈图却无法转码，探针 18 项在关闭命令列表时失败）；报可编程采样位置层级 1（硬件做不到） | 开发板上 `D3D12Core.dll` 的反汇编（`NDXGI::CDevice::OverrideDriverDDIs`）；[参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:500-503] |

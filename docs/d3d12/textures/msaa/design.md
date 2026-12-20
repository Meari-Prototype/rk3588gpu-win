# 多重采样资源的规则

本文件写多重采样纹理的采样数与质量档怎样核对、采样样式怎样归类、标准采样位置与 D3D 标准样式的对照，以及放置对齐的取法。规则实现在 `src/panfrost/d3d12/d3d12_texture_rules.h` 与 `d3d12_layout_rules.h`（纯函数，不分配内存、不写日志、不加锁）；建立入口的接线在 `d3d12_texture.c`。

## 采样数与质量档

纹理描述的 `SampleDesc` 先由 `d3d12_texture_rules_sample_desc_valid(desc, sample_counts, err)` 核对。`sample_counts` 是资源格式的采样数掩码，取法与格式能力相同：后端表的 `format_features` 回答的二维最优图像采样数位（[格式](../formats/design.md)的"能力来源"），取值同 `VkSampleCountFlags`，位值就是采样数本身。

规则：

| 字段或条件 | 收下的取值 | 拒绝的取值与原因 |
|---|---|---|
| `SampleDesc.Count` 为 1 | 与格式无关，直接收下 | — |
| `SampleDesc.Count` 大于 1 | 2、4、8、16 且在掩码里 | 0、不是 2 的幂、大于 16 或掩码里没有：`is not in the format's sample-count mask` |
| 维度 | 二维，可带数组层 | 一维与三维：`a multisampled texture is 2D` |
| `MipLevels` | 解析成级数后为 1（0 表示完整链） | 大于 1 或完整链大于 1：`a multisampled texture has 1 mip level (0 means the full chain)` |
| `SampleDesc.Quality` | 0、`0xFFFFFFFF`、`0xFFFFFFFE` | 其余：`is not 0, 0xffffffff (standard) or 0xfffffffe (centered)` |

- 校验次序固定：先核采样数（维度、mip、掩码），再核质量档。一条描述只写出第一个不合格的字段。
- 掩码不含 2 采样时按拒绝写原因：PanVK 从 v12 起才回答 2 采样，v10 的掩码只有 1、4、8、16 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:986-1006]；架构值由调用点传入 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:753-754]。v10 的 1、4、8、16 与格式族的采样档由[格式](../formats/design.md)的"多重采样质量"回答。运行时先按质量查询拒绝这类描述，驱动按掩码拒绝是同一口径 [推断]。
- 质量档的三个取值与 D3D 10.1 DDI 的标准样式、中心样式取值相同 [SDK: um/d3d10umddi.h:1787-1791]；d3d12umddi.h 不定义这两个名字，运行时按 `SampleDesc.Quality` 原样传入描述（开发板上没有纹理入口的实收参数）[推断]。
- 建立入口与分配信息查询都核对采样数与质量档：前者在建图像之前，后者在查询后端之前。分配信息查询无法给出时写 `UINT64_MAX` 并写原因，与[纹理资源](../texture-resources/design.md)的其余拒绝同口径。

## 图形管线状态的采样数

图形管线状态的 `SampleDesc` 按另一套规则核对，规则在[图形 PSO 组装](../../gfx-pipelines/graphics-pso/design.md)：

- 采样数（取 0 时按 1）是 1，或是 2、4、8、16 且每个附件格式在这一采样数下的 `pfnCheckMultisampleQualityLevels` 回答不是 0；不满足时回 `E_NOTIMPL` 并写出格式与采样数。判定调用的就是格式模块的多重采样质量入口（[格式](../formats/design.md)的"多重采样质量"），因此 v10 上 2 采样的管线状态与 2 采样的纹理同样不收。没有附件时按 `R8G8B8A8_UNORM` 的回答判：PanVK 无附件渲染的采样档与颜色附件取自同一组硬件能力 [推断]。
- `SampleDesc.Quality` 不校验：Vulkan 管线没有质量档，标准样式与中心样式的取值同样照收，按 vkd3d-proton 的做法 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5485-5487]。多于 1 采样时写一行说明质量档被忽略。
- 采样数交给内部设备时经后端的 `d3d12_panvk_sample_count` 换成 `VkSampleCountFlagBits`，收 1、2、4、8、16。

## 采样样式

`d3d12_texture_rules_sample_style(quality)` 把质量档归成两类：

| 质量档 | 采样样式 | 含义 |
|---|---|---|
| 0 | `D3D12_TEXTURE_SAMPLE_STYLE_STANDARD` | 缺省档，由驱动选样式。本驱动按标准样式 |
| `0xFFFFFFFF` | `D3D12_TEXTURE_SAMPLE_STYLE_STANDARD` | 标准样式 |
| `0xFFFFFFFE` | `D3D12_TEXTURE_SAMPLE_STYLE_CENTERED` | 中心样式：全部采样落在像素中心 |

- 纹理对象记下原始的 `sample_quality` 与归出的 `sample_style`，供渲染通道设采样位置（[纹理资源](../texture-resources/reference.md)的"字段"）。单采样纹理同样记这两项，取值不影响结果。
- 质量档 0 与标准样式的行为相同：D3D 10.1 DDI 规定只有标准样式的驱动把两档实现成同一种行为，质量查询回答 1 [SDK: um/d3d10umddi.h:1772-1780]。同一颗 GPU 的 D3D 用户态驱动按这条规则建资源（[参考: docs/d3d-umd/resources/resources-upload/design.md:48]）。
- 中心样式在 Mali 上做不到：光栅化器不能把全部采样放在像素中心。同一颗 GPU 的 D3D 用户态驱动收到中心样式时照标准样式建资源并记一行（[参考: docs/d3d-umd/pipeline/msaa/design.md:60]）。本驱动只把样式记进纹理对象，采样位置由渲染通道模块设置；设置本身不在本模块。

## 标准采样位置

PanVK 在物理设备属性里回答 `standardSampleLocations = true` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:1000]，即各采样数使用 Vulkan 的标准采样位置。Vulkan 与 D3D 共用同一套标准位置 [参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_sample_positions.c:9-13]。

Mali 的图样表与标准位置表的对照：

| 采样数 | Mali 的图样（`pan_samples.c`） | 与 D3D 标准样式 |
|---|---|---|
| 1 | `MALI_SAMPLE_PATTERN_SINGLE_SAMPLED`，像素中心 | 相同 [参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_sample_positions.c:14-16] |
| 2 | `MALI_SAMPLE_PATTERN_ROTATED_2X_GRID`，`(0.75,0.75)`、`(0.25,0.25)` | 相同 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_samples.c:111-117]、[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_sample_positions.c:18-21] |
| 4 | `MALI_SAMPLE_PATTERN_ROTATED_4X_GRID`，四个 1/16 偏移 | 相同 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_samples.c:65-73]、[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_sample_positions.c:23-28] |
| 8 | `MALI_SAMPLE_PATTERN_D3D_8X_GRID`，八个 1/16 偏移 | 相同 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_samples.c:75-87]、[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_sample_positions.c:30-40] |
| 16 | `MALI_SAMPLE_PATTERN_D3D_16X_GRID`，十六个 1/16 偏移 | 相同 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_samples.c:89-108]、[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_sample_positions.c:42-60] |

- 4、8、16 采样的位置与 D3D 标准样式逐点相同，依据是同一颗 GPU 的 D3D 用户态驱动的结论（[参考: docs/d3d-umd/pipeline/msaa/README.md:21]）。开发板上的证据是 1、2、4、8、16 五个采样档的采样位置都能与 D3D 标准样式对上（[参考: docs/d3d-umd/shader-translation/sm4/platform.md:31]）。本驱动的 D3D12 纹理入口没有开发板实测，位置由 PanVK 的属性与同一 GPU 的证据推定。
- v10 的采样数掩码没有 2，2 采样的位置表在建资源时用不到；4、8、16 是 v10 上可用的多重采样档。

## 放置对齐

对齐的规则在[纹理布局](../layouts/design.md)的"对齐与分配信息"，本模块只说明多重采样分支的入口条件：

| 条件 | 对齐 |
|---|---|
| 采样数大于 1，`AlignmentRestriction` 为 64 KiB，最细一级 mip 不超过 4 MiB | 64 KiB |
| 采样数大于 1，其余条件（限制值不是 64 KiB，或最细一级 mip 超过 4 MiB） | 4 MiB |

- 两个对齐都是 D3D12 的放置对齐：4 MiB 是 `D3D12_DEFAULT_MSAA_RESOURCE_PLACEMENT_ALIGNMENT`，64 KiB 是 `D3D12_SMALL_MSAA_RESOURCE_PLACEMENT_ALIGNMENT` [SDK: um/d3d12.h:801]、[SDK: um/d3d12.h:1253]。后者的值与 `D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT` 同为 65536 [SDK: um/d3d12.h:805]。
- 采样数是否受格式支持不在对齐规则里核对：建立入口与分配信息查询先经本模块的校验，对齐只按采样数大于 1 判定。4 与 8 采样同口径。
- 最细一级 mip 的字节数是 slice 口径，由 `d3d12_texture_rules_mip0_bytes` 按资源代表的块几何计算（[纹理资源](../texture-resources/design.md)的"最细一级 mip 的字节数"）。
- 门槛的取法与 vkd3d-proton 的小资源判定相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:3075-3092]。

## 可映射堆与分配信息的掩码组

CPU 可见堆（`CPUPageProperty` 不是 `NOT_AVAILABLE`）只建线性布局（[CPU 访问纹理](../texture-cpu-access/design.md)），PanVK 对线性 tiling 只回答 1 采样 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:1205、:1356-1364]。因此多重采样纹理不能放在可映射堆上。

| 调用点 | 多重采样描述的做法 |
|---|---|
| 分配信息的掩码组（`d3d12_layout_rules_alloc_masks`） | 不先验排除：提交与放置的掩码之外照列仅线性掩码。仅线性的查询在 PanVK 上失败（线性图像只有 1 采样），分配信息跳过它，按其余放置方式回答，不写 `UINT64_MAX`。带 `RENDER_TARGET` 时提交与放置都是三类全允许，共查两次；不带时另查去 AFBC，共查三次 |
| 建立入口（`d3d12_texture_create_at`） | 堆可映射时按 `E_NOTIMPL` 拒绝，不调后端；拒绝行写格式、尺寸、`SampleDesc.Count`、`Flags`、原因与堆的 `CPUPageProperty` |
| 分配信息的 `Layout` | 写描述的布局（`UNDEFINED`），见[纹理布局](../layouts/design.md)的"对齐与分配信息" |

若仅线性掩码的查询失败使整条分配信息失败，分配信息写成 `UINT64_MAX`；运行时照这个大小建提交纹理的隐式堆，建堆因按 64 KiB 取整溢出而回 `E_OUTOFMEMORY`。4、8、16 采样的质量查询回答 1 个质量档，建立却失败，两个入口的回答互相矛盾（开发板实测）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 可映射堆上的多重采样纹理回 `E_NOTIMPL`，分配信息跳过失败的仅线性掩码 | 线性图像只有 1 采样；仅线性查询的失败只说明不能放进 CPU 可见堆，不能使可建在不可映射堆上的多重采样纹理也无法创建；能否建出由后端回答，前端不另写先验判定 | 三种掩码任一失败就拒绝（4、8、16 采样全部无法创建）；先验地不查仅线性（判定与后端可能不一致）；可映射堆上按最优 tiling 建（运行时的 CPU 读写按行主序图案换算，与最优布局对不上） | [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:1356-1364] |
| 采样数按资源格式的采样数掩码核对 | 每个格式能否在某一采样数下当渲染目标或深度模板由 PanVK 回答；按掩码核对与质量查询用同一个来源，两个入口的回答不会互相矛盾 | 按 D3D12 的五个固定采样档一律收下，由建图像失败后的原因行处理 | [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:986-1006] |
| 单采样不查询后端 | 单采样的描述与格式的采样数掩码无关，查询只增加一次后端调用 | 一律查询格式能力 | [推断] |
| 多重采样只允许二维与 1 级 mip | D3D12 的多重采样纹理只有二维（可带数组层）且只有一级 mip；三维与多级 mip 的多重采样在 PanVK 上也无法创建 | 把维度与 mip 交给建图像失败后的原因行 | [推断] |
| 质量档收 0、标准与中心三个取值 | 成功建立时这三个取值都能用：0 与标准样式是标准位置，中心样式记进对象供后续模块处理；其余取值没有定义 | 只收 0，其余拒绝（运行时按质量查询的回答传标准样式时会失败） | [SDK: um/d3d10umddi.h:1772-1791] |
| 中心样式记进纹理对象而不在建立时拒绝 | 同一 GPU 的 D3D 用户态驱动对中心样式照标准样式建资源；本驱动的采样位置由渲染通道设置，建立时用不到样式 | 拒绝中心样式，让应用失败 | [参考: docs/d3d-umd/pipeline/msaa/design.md:60] |
| 多重采样的对齐只看采样数大于 1 | 采样数已由本模块的校验核对；对齐规则不需要再区分 4 与 8 采样 | 对齐规则再查一次格式掩码 | [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:3075-3092] |

## 术语

| 术语 | 定义 |
|---|---|
| 采样数掩码 | 资源格式在二维最优图像上支持的采样数位，取值同 `VkSampleCountFlags`。位值就是采样数。 |
| 质量档 | `SampleDesc.Quality` 的原值。0 是缺省档，`0xFFFFFFFF` 是标准样式，`0xFFFFFFFE` 是中心样式。 |
| 采样样式 | 质量档归出的两类：标准样式与中心样式。 |
| 标准样式 | 采样位置为 Vulkan 与 D3D 共用的标准位置表。 |
| 中心样式 | 全部采样落在像素中心。Mali 的光栅化器做不到。 |
| 最细一级 mip | mip 0，按一个 plane 与一个数组层的字节数计。 |

# DXGI 格式的换算与格式族

本文件写 DXGI 格式怎样换成 pipe 格式、建资源时使用哪个 pipe 格式、作渲染目标与深度模板目标时使用哪个 pipe 格式、可互转格式族的划分、资源的平面数、一个元素占多少字节、格式能力的数据从哪里来，以及格式支持位与多重采样质量两个设备核心表入口的规则。

八个函数在 `d3d12_format.c`。`d3d12_format_to_pipe` 返回视图与缓冲用的 `enum pipe_format`。`d3d12_format_element_bytes` 返回字节数。`d3d12_format_vertex_pipe` 返回顶点取数用的 pipe 格式。`d3d12_format_resource_pipe` 返回建资源使用的 pipe 格式。`d3d12_format_rtv_pipe` 返回作渲染目标的 pipe 格式。`d3d12_format_dsv` 回答作深度模板目标的 pipe 格式、深度与模板两个面和深度偏移的单位。`d3d12_format_family` 回答格式族号与族内成员。`d3d12_format_plane_count` 返回资源的平面数。八个函数都不分配内存，不写日志，不加锁。

## 格式表

除格式族外，各函数只查一张以 DXGI 取值为下标的表 `d3d12_format_table`，写法按 vkd3d-proton 的 `vkd3d_formats` 与 `vkd3d_depth_stencil_formats` 两张表 [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:48-170]：一行写全一个 DXGI 格式的各项回答。

| 列 | 含义 | 由哪个函数交出 |
|---|---|---|
| `view` | 视图与缓冲用的 pipe 格式 | `d3d12_format_to_pipe` |
| `color`、`depth` | 建资源用的 pipe 格式，不带与带深度模板标志 | `d3d12_format_resource_pipe`；`color` 也是 `d3d12_format_rtv_pipe` 的回答 |
| `bytes` | 一个块的字节数 | `d3d12_format_element_bytes` |
| `planes` | 资源的平面数 | `d3d12_format_plane_count` |
| `dsv`、`dsv_aspects` | 作深度模板目标时的 pipe 格式与深度、模板两个面 | `d3d12_format_dsv` |
| `listed` | 这一取值在表内 | `d3d12_format_rtv_pipe` 与 `d3d12_format_dsv` 据此区分"不能作附件"与"不认识的取值" |

表长是 `DXGI_FORMAT_A4B4G4R4_UNORM + 1`（192），下标就是 DXGI 格式的取值。表里没有的取值，包括表长之外的数与 `DXGI_FORMAT_FORCE_UINT`，各列都是 `PIPE_FORMAT_NONE` 与 0，平面数回答 1。表内的取值是 109 个：有视图格式的 73 个（含 `NV12` 与 `P010`，两者的资源列是两个多平面 pipe 格式）、无法建出资源的平面视频 6 个、名字含 `TYPELESS` 的 26 个与四个深度 DXGI 格式。

## 视图格式

`view` 列按 gallium 的 `d3d12_format.c` 正向表反查。正向表按 pipe 格式的枚举值下标存放 DXGI 格式。

多个 pipe 格式映到同一个 DXGI 格式时，先取同名的一项。同名是 `PIPE_FORMAT_<名>` 对应 `DXGI_FORMAT_<名>`。没有同名项时，取枚举值最小的一项。`d3d12_get_pipe_format` 从下标 0 向上扫描，遇到的第一项是枚举值最小的 pipe 格式。同名项的枚举值更大时，本换算不采用这项。[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_format.c:140-141]、[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_format.c:367-376]

例外与补充：

- `BC1_UNORM` 与 `BC1_UNORM_SRGB` 取带 alpha 的 `DXT1_RGBA` 与 `DXT1_SRGBA`，不按反查规则取枚举值更小的 `DXT1_RGB`：D3D 的 BC1 带 1 位 alpha，vkd3d-proton 映到 `VK_FORMAT_BC1_RGBA_UNORM_BLOCK` 与 `_SRGB_BLOCK` [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:116-118]。
- `B8G8R8X8_UNORM`（88）、`B8G8R8X8_UNORM_SRGB`（93）与 `A4B4G4R4_UNORM`（191）在正向表里没有反查项（`PIPE_FORMAT_B8G8R8X8_UNORM` 映到的是 `B8G8R8A8_UNORM`），按同名 pipe 格式填。vkd3d-proton 把它们映到 `VK_FORMAT_B8G8R8A8_UNORM`、`_SRGB` 与 `VK_FORMAT_R4G4B4A4_UNORM_PACK16` [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:108-112, 138]；pipe 到 VkFormat 一步（见"Vulkan 格式"）给出同样的 VkFormat。
- `DXGI_FORMAT_B5G5R5A1_UNORM` 同时是 `PIPE_FORMAT_B5G5R5X1_UNORM` 与 `PIPE_FORMAT_B5G5R5A1_UNORM` 的目标。同名项是 A1，反查结果是这一项。

名字里含 `TYPELESS` 的 DXGI 格式没有视图格式，返回 `PIPE_FORMAT_NONE`，元素字节数返回 0：无类型格式不指定通道怎样解释。深度 pipe 格式在正向表里映到无类型 DXGI 格式（例如 `PIPE_FORMAT_Z32_FLOAT` 映到 `DXGI_FORMAT_R32_TYPELESS`），因此不把深度格式当作反查结果。四个深度 DXGI 格式（`D32_FLOAT`、`D16_UNORM`、`D24_UNORM_S8_UINT` 与 `D32_FLOAT_S8X24_UINT`）同样没有视图格式。

`DXGI_FORMAT_UNKNOWN` 的值是 0 [SDK: shared/dxgiformat.h:13]，各列都是 `PIPE_FORMAT_NONE`。`dxgiformat.h` 里没有名字的数值（116 到 129、133 到 188，以及大于 191 的值）不在表内。`DXGI_FORMAT_A4B4G4R4_UNORM` 是 191，是 `FORCE_UINT` 之前的最大取值；`DXGI_FORMAT_FORCE_UINT` 是 `0xffffffff` [SDK: shared/dxgiformat.h:138-141]。

压缩格式的字节数是一个压缩块。BC1 与 BC4 是 8 字节。BC2、BC3、BC5、BC6H 与 BC7 是 16 字节。

元素字节数是视图格式的块位数除以 8。块位数为 0 时，元素字节数为 0。`NV12` 与 `P010` 的块位数是 0。`util_format_get_blocksize` 在块位数为 0 时返回 1。本函数不采用那一条。平面格式没有单一的元素宽度。`AYUV` 的 pipe 格式块位数是 8，元素字节数是 1。没有视图格式时，元素字节数为 0。

## 资源格式

建资源与回答子资源信息时，资源要按一个具体的 pipe 格式创建。`d3d12_format_resource_pipe(format, depth_stencil)` 回答这一格式。参数 `depth_stencil` 为真表示资源携带深度模板用途。深度 DXGI 格式指 `D32_FLOAT`、`D16_UNORM`、`D24_UNORM_S8_UINT` 与 `D32_FLOAT_S8X24_UINT`。

回答规则如下：

| 输入 | 回答 |
|---|---|
| 无类型格式 | 族内代表，见下表 |
| `R32_TYPELESS`、`R16_TYPELESS`，参数为真 | 深度代表 `Z32_FLOAT`、`Z16_UNORM` |
| `R32_TYPELESS`、`R16_TYPELESS`，参数为假 | 颜色代表 `R32_FLOAT`、`R16_UNORM` |
| `R24G8_TYPELESS` 族与 `R32G8X24_TYPELESS` 族的取值 | 深度代表，参数不影响回答 |
| 深度 DXGI 格式，参数为真 | 对应的深度 pipe 格式：`Z32_FLOAT`、`Z16_UNORM`、`Z24_UNORM_S8_UINT`、`Z32_FLOAT_S8X24_UINT` |
| 深度 DXGI 格式，参数为假 | `PIPE_FORMAT_NONE`。深度格式只能用于携带深度模板用途的资源 |
| 两个两平面视频格式（`NV12`、`P010`） | 多平面 pipe 格式 `G8_B8R8_420_UNORM` 与 `P016`（vkd3d-proton 对这两个 DXGI 格式用的多平面 VkFormat），参数不影响回答；纹理的建法与布局见[视频资源](../../../video/d3d12-video/resources/design.md) |
| 其余取值 | 与 `d3d12_format_to_pipe` 相同 |

无类型格式的族内代表：

| 无类型取值 | 代表 |
|---|---|
| `R32G32B32A32_TYPELESS` | `R32G32B32A32_UINT` |
| `R32G32B32_TYPELESS` | `R32G32B32_UINT` |
| `R16G16B16A16_TYPELESS` | `R16G16B16A16_UNORM` |
| `R32G32_TYPELESS` | `R32G32_UINT` |
| `R8G8B8A8_TYPELESS` | `R8G8B8A8_UNORM` |
| `R16G16_TYPELESS` | `R16G16_UNORM` |
| `R8G8_TYPELESS` | `R8G8_UNORM` |
| `R8_TYPELESS` | `R8_UNORM` |
| `R10G10B10A2_TYPELESS` | `R10G10B10A2_UNORM` |
| `B8G8R8A8_TYPELESS` | `B8G8R8A8_UNORM` |
| `B8G8R8X8_TYPELESS` | `B8G8R8X8_UNORM` |
| `R24G8_TYPELESS` | `Z24_UNORM_S8_UINT` |
| `R24_UNORM_X8_TYPELESS` | `Z24_UNORM_S8_UINT` |
| `X24_TYPELESS_G8_UINT` | `Z24_UNORM_S8_UINT` |
| `R32G8X24_TYPELESS` | `Z32_FLOAT_S8X24_UINT` |
| `R32_FLOAT_X8X24_TYPELESS` | `Z32_FLOAT_S8X24_UINT` |
| `X32_TYPELESS_G8X24_UINT` | `Z32_FLOAT_S8X24_UINT` |
| `BC1_TYPELESS` | `DXT1_RGBA` |
| `BC2_TYPELESS` | `DXT3_RGBA` |
| `BC3_TYPELESS` | `DXT5_RGBA` |
| `BC4_TYPELESS` | `RGTC1_UNORM` |
| `BC5_TYPELESS` | `RGTC2_UNORM` |
| `BC6H_TYPELESS` | `BPTC_RGB_UFLOAT` |
| `BC7_TYPELESS` | `BPTC_RGBA_UNORM` |

代表与 D3D 用户态驱动 d3d10umd 前端的翻译函数 FormatTranslate（gallium/frontends/d3d10umd/Format.cpp）一致，除"设计选择"表里"只作视图的四个无类型取值回答族代表"一行外。vkd3d-proton 的两张格式表是核对来源，回答有三处不同：

- vkd3d-proton 把 `R32G32B32A32_TYPELESS` 映到 FLOAT [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:50]。本驱动映到 UINT，理由见"设计选择"。
- vkd3d-proton 把 `R32_TYPELESS` 与 `R16_TYPELESS` 的颜色代表映到 UINT [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:89]、[参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:94]。本驱动按 D3D 用户态驱动映到 `R32_FLOAT` 与 `R16_UNORM`。
- vkd3d-proton 把 `B8G8R8X8_TYPELESS` 映到 `B8G8R8A8_UNORM` [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:111]，原因是 Vulkan 没有对应的 X8 格式。本驱动的资源格式按族内同名回答 `PIPE_FORMAT_B8G8R8X8_UNORM`，交给 PanVK 时再换成 `B8G8R8A8`，见下面的"Vulkan 格式"。

深度代表与 vkd3d-proton 一致：两张表里的 `R32_TYPELESS` 与 `R16_TYPELESS` 分别映到 `D32_SFLOAT` 与 `D16_UNORM` [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:162]、[参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:168]。

## 渲染目标与深度模板目标

图形管线状态、着色器编译与绘制三处要把 `RTVFormats` 与 `DSVFormat` 换成附件格式，都经下面两个函数，因此三处得到同一个结果。

`d3d12_format_rtv_pipe(format, &listed)` 返回 `color` 列，与 vkd3d-proton 建管线状态时的 `vkd3d_get_format(device, format, false)` 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5549-5575]：

- 有类型的颜色格式回答视图格式。
- 无类型格式回答族内代表（`R8G8B8A8_TYPELESS` 回答 `R8G8B8A8_UNORM`）：vkd3d-proton 对无类型的渲染目标格式同样取族内的一个格式照建。
- 四个深度 DXGI 格式回答 `PIPE_FORMAT_NONE`；`R24G8_TYPELESS` 等回答深度代表，后端报的格式能力没有颜色附件位。两个两平面视频格式的颜色列是多平面 pipe 格式，渲染目标的合法格式是各平面的视图格式（`R8`、`R8G8` 一类，见[视频资源](../../../video/d3d12-video/resources/design.md)），不落在这一列。
- `listed` 交出这一取值在不在表内：图形管线状态对在表内而不能作颜色附件的格式按空附件处理，对表外的取值才拒绝。

`d3d12_format_dsv(format, &info)` 填 `struct d3d12_format_dsv_info`，与 vkd3d-proton 的 `vkd3d_get_format(device, format, true)` 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:156-170]：

| 输入 | `pipe` | `depth`、`stencil` |
|---|---|---|
| `D16_UNORM`、`R16_TYPELESS`、`R16_UNORM` | `Z16_UNORM` | 深度 |
| `D24_UNORM_S8_UINT`、`R24G8_TYPELESS` | `Z24_UNORM_S8_UINT` | 深度与模板 |
| `R24_UNORM_X8_TYPELESS` | `Z24_UNORM_S8_UINT` | 深度 |
| `X24_TYPELESS_G8_UINT` | `Z24_UNORM_S8_UINT` | 模板 |
| `D32_FLOAT`、`R32_TYPELESS`、`R32_FLOAT` | `Z32_FLOAT` | 深度 |
| `D32_FLOAT_S8X24_UINT`、`R32G8X24_TYPELESS` | `Z32_FLOAT_S8X24_UINT` | 深度与模板 |
| `R32_FLOAT_X8X24_TYPELESS` | `Z32_FLOAT_S8X24_UINT` | 深度 |
| `X32_TYPELESS_G8X24_UINT` | `Z32_FLOAT_S8X24_UINT` | 模板 |
| 其余在表内的取值与 `UNKNOWN` | `PIPE_FORMAT_NONE` | 都没有 |

`depth_bias_unit` 是 D3D12 深度偏移的单位（最小可表示深度差）：`Z16_UNORM` 是 1/65535，`Z24_UNORM_S8_UINT` 是 1/16777215；浮点深度的单位随图元的最大深度变化，不是常数，记 0；没有深度面时同样记 0。返回值为真表示 `UNKNOWN` 或在表内的取值，为假表示不认识的取值（图形管线状态据此拒绝）。

### 平面数

`d3d12_format_plane_count(format)` 回答资源的平面数：

| 输入 | 回答 |
|---|---|
| `R24G8` 族与 `R32G8X24` 族的取值 | 2。平面 0 是深度，平面 1 是模板 |
| `NV12` 与 `P010` | 2。平面 0 是亮度，平面 1 是色度；纹理建成两个平面的线性多平面图像（[视频资源](../../../video/d3d12-video/resources/design.md)） |
| `P016`、`420_OPAQUE`、`NV11`、`P208`、`V208`、`V408` | 0。本驱动的解码、编码与视频处理都不产出、不收这些格式 |
| 其余取值，包括 `DXGI_FORMAT_UNKNOWN`、表外的数与打包视频格式 | 1 |

调用方先按建资源的规则校验格式，再使用平面数。`AYUV`、`YUY2`、`Y410` 等打包视频格式只有一个平面。

## Vulkan 格式

后端各项把 pipe 格式交给 PanVK 时都经同一个函数 `d3d12_panvk_vk_format`（mesa 的 `src/panfrost/d3d12/d3d12_panvk_backend.h`）：建图像、可转换格式列表、格式能力查询、建视图、深度模板格式与顶点输入的元素格式。渲染目标格式经同一头文件的 `d3d12_panvk_rtv_vk_format`：先 `d3d12_format_rtv_pipe` 再 `d3d12_panvk_vk_format`，图形着色器编译与设图形状态两处共用。

| pipe 格式 | VkFormat |
|---|---|
| `PIPE_FORMAT_B8G8R8X8_UNORM` | `VK_FORMAT_B8G8R8A8_UNORM` |
| `PIPE_FORMAT_B8G8R8X8_SRGB` | `VK_FORMAT_B8G8R8A8_SRGB` |
| 其余 | mesa 的 `vk_format_from_pipe_format`，没有对应项时为 `VK_FORMAT_UNDEFINED` |

- 原因：Vulkan 没有 X8 的格式，`vk_format_from_pipe_format` 对两个 `B8G8R8X8` pipe 格式回 `VK_FORMAT_UNDEFINED`。vkd3d-proton 把 `DXGI_FORMAT_B8G8R8X8_UNORM`（88）与 `B8G8R8X8_UNORM_SRGB`（93）映到 `VK_FORMAT_B8G8R8A8_UNORM` 与 `_SRGB` [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:108]、[参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:112]。
- 结果：`B8G8R8X8` 族的纹理按 `B8G8R8A8` 建出，格式能力与 `B8G8R8A8` 相同。
- 这个函数只换格式，不处理 A 分量。D3D12 读 X8 格式时 A 为 1；视图按 `B8G8R8A8` 读出的 A 是内存里的字节，A 取 1 属于[纹理视图](../texture-views/design.md)的分量映射。

## 格式族

可互转格式族是位布局相同的一组 DXGI 格式：视图与拷贝可以把资源按族内另一成员解释。`d3d12_format_family(format, out)` 回答 `format` 所在的族号与族内成员。成员按无类型母格式在前的顺序排列。取值不在任何族里时，族号为 `D3D12_FORMAT_FAMILY_NONE`，成员表为空。

格式族用于两处：建无类型资源时，向运行时报告族内成员作为可转换格式表；回答格式能力时，在同族成员上取交集。

族的划分：

| 族号 | 成员 |
|---|---|
| `R32G32B32A32` | `R32G32B32A32_TYPELESS`、`R32G32B32A32_FLOAT`、`R32G32B32A32_UINT`、`R32G32B32A32_SINT` |
| `R32G32B32` | `R32G32B32_TYPELESS`、`R32G32B32_FLOAT`、`R32G32B32_UINT`、`R32G32B32_SINT` |
| `R16G16B16A16` | `R16G16B16A16_TYPELESS`、`R16G16B16A16_FLOAT`、`R16G16B16A16_UNORM`、`R16G16B16A16_UINT`、`R16G16B16A16_SNORM`、`R16G16B16A16_SINT` |
| `R32G32` | `R32G32_TYPELESS`、`R32G32_FLOAT`、`R32G32_UINT`、`R32G32_SINT` |
| `R32G8X24` | `R32G8X24_TYPELESS`、`D32_FLOAT_S8X24_UINT`、`R32_FLOAT_X8X24_TYPELESS`、`X32_TYPELESS_G8X24_UINT` |
| `R10G10B10A2` | `R10G10B10A2_TYPELESS`、`R10G10B10A2_UNORM`、`R10G10B10A2_UINT` |
| `R8G8B8A8` | `R8G8B8A8_TYPELESS`、`R8G8B8A8_UNORM`、`R8G8B8A8_UNORM_SRGB`、`R8G8B8A8_UINT`、`R8G8B8A8_SNORM`、`R8G8B8A8_SINT` |
| `R16G16` | `R16G16_TYPELESS`、`R16G16_FLOAT`、`R16G16_UNORM`、`R16G16_UINT`、`R16G16_SNORM`、`R16G16_SINT` |
| `R32` | `R32_TYPELESS`、`D32_FLOAT`、`R32_FLOAT`、`R32_UINT`、`R32_SINT` |
| `R24G8` | `R24G8_TYPELESS`、`D24_UNORM_S8_UINT`、`R24_UNORM_X8_TYPELESS`、`X24_TYPELESS_G8_UINT` |
| `R8G8` | `R8G8_TYPELESS`、`R8G8_UNORM`、`R8G8_UINT`、`R8G8_SNORM`、`R8G8_SINT` |
| `R16` | `R16_TYPELESS`、`R16_FLOAT`、`D16_UNORM`、`R16_UNORM`、`R16_UINT`、`R16_SNORM`、`R16_SINT` |
| `R8` | `R8_TYPELESS`、`R8_UNORM`、`R8_UINT`、`R8_SNORM`、`R8_SINT` |
| `BC1` | `BC1_TYPELESS`、`BC1_UNORM`、`BC1_UNORM_SRGB` |
| `BC2` | `BC2_TYPELESS`、`BC2_UNORM`、`BC2_UNORM_SRGB` |
| `BC3` | `BC3_TYPELESS`、`BC3_UNORM`、`BC3_UNORM_SRGB` |
| `BC4` | `BC4_TYPELESS`、`BC4_UNORM`、`BC4_SNORM` |
| `BC5` | `BC5_TYPELESS`、`BC5_UNORM`、`BC5_SNORM` |
| `BC6H` | `BC6H_TYPELESS`、`BC6H_UF16`、`BC6H_SF16` |
| `BC7` | `BC7_TYPELESS`、`BC7_UNORM`、`BC7_UNORM_SRGB` |
| `B8G8R8A8` | `B8G8R8A8_TYPELESS`、`B8G8R8A8_UNORM`、`B8G8R8A8_UNORM_SRGB` |
| `B8G8R8X8` | `B8G8R8X8_TYPELESS`、`B8G8R8X8_UNORM`、`B8G8R8X8_UNORM_SRGB` |

划分与 D3D 用户态驱动的族查询 FormatFamily（gallium/frontends/d3d10umd/Device.cpp）一致，共 22 个族：18 个族是连续的 DXGI 取值区间，`B8G8R8A8` 与 `B8G8R8X8` 两族逐个列出。`D32_FLOAT` 与 `D16_UNORM` 落在 `R32` 与 `R16` 两个区间的中间，是族内成员。`BC6H` 与 `BC7` 两族按 vkd3d-proton 的兼容表补充 [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:544-566]；D3D 用户态驱动的族查询按 10.1 设备的核对写，没有这两族，11_0 的 D3D12 设备可互转它们。

不在任何族里的取值：`A8_UNORM`、`R11G11B10_FLOAT`、`R9G9B9E5_SHAREDEXP`、`R10G10B10_XR_BIAS_A2_UNORM`、视频格式、sampler feedback 两个取值、调色板格式（`AI44`、`IA44`、`P8`、`A8P8`）与表外的数。这些取值只能按自身解释。

## 能力来源

格式能力不在这五个函数里算。一个格式的能力由 PanVK 回答，本驱动只把回答交给上层；前端不按 DXGI 格式自己编一套能力位。例外是逻辑运算位：格式能力入口从设备取 `gfx_caps.logic_op`，再由规则函数按格式类别置位，见"格式支持位"。一组能力是四组量：最优 tiling 与线性 tiling 的特性位（两组，取值同 `VkFormatFeatureFlags2`）、缓冲的特性位（同 `VkFormatFeatureFlags2`），以及二维最优图像的采样数掩码（取值同 `VkSampleCountFlags`，即 1、2、4、8、16 的位组合）。

数据经内部接口的一项取得：`panvk_d3d12_internal_format_features`（`src/panfrost/vulkan/panvk_d3d12_image.c`），它调两个 PanVK 物理设备查询：

| 量 | 来源 |
|---|---|
| 最优与线性 tiling 的特性位、缓冲的特性位 | `panvk_GetPhysicalDeviceFormatProperties2` 回答的 `VkFormatProperties3` 三组位 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:1056-1126] |
| 二维最优图像的采样数掩码 | `panvk_GetPhysicalDeviceImageFormatProperties2` 对"二维、最优 tiling、用途位与建立标志位为空"的描述回答的 `sampleCounts` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:1552-1556]、[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:1339-1348] |

读法：

- PanVK 对最优与线性 tiling 写同一份回答，两组位总相等。D3D12 的位换算在前端的格式能力入口另做，本驱动不按 PanVK 的 tiling 差别区分能力。
- 采样数掩码只对渲染目标与深度模板格式回答 4 以上：PanVK 只在格式带颜色附件位或深度模板附件位时并入多重采样档，其余格式的掩码只有 1 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:1339-1348]。
- 采样档由 GPU 与格式的块大小共同决定。v10 回答 1、4、8、16，没有 2 采样：2 采样从 v12 起才有 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:986-1006]。
- 格式在本机不受支持时三组特性位为 0，二维最优图像也建不了时采样数掩码为 0。压缩格式受不受支持取决于设备报的压缩格式名单：名单里没有这一位时，这种格式的四组量都是 0。
- 没有 Vulkan 对应项的格式（`PIPE_FORMAT_NONE`）四组量都为 0。能力为 0 就是"不支持"，不是失败，也不写日志：前端的格式能力入口据此回答不支持。

## 格式支持位

`pfnCheckFormatSupport` 的输入是 DXGI 格式，输出 `D3D12DDI_FORMAT_SUPPORT_*` 的按位或。入口没有返回值：输出指针为空时写一行原因，不写输出；设备对象或后端表不在时写原因并回答 0。位换算与族内交集在 `d3d12_format_support.c` 的纯函数，单测直接调用。

查询的资源格式：`d3d12_format_resource_pipe(format, false)` 给颜色资源格式；能绑成深度模板的格式再按 `(format, true)` 查一次深度资源格式。能绑成深度模板的八个取值是 `R32G8X24_TYPELESS`、`D32_FLOAT_S8X24_UINT`、`R32_TYPELESS`、`D32_FLOAT`、`R24G8_TYPELESS`、`D24_UNORM_S8_UINT`、`R16_TYPELESS` 与 `D16_UNORM`。两组资源格式相同时只查一次。两组都查不到时回答 0；例外是名单里的 `R10G10B10_XR_BIAS_A2_UNORM`，回答 `NOT_SUPPORTED` 且只设这一位。

颜色组与深度组是后端交回的最优 tiling 特性位，缓冲组是颜色资源格式的缓冲特性位。位换算是 `d3d12_format_support.c` 里的一张规则表 `d3d12_format_support_rules`，按 vkd3d-proton 的格式支持查询 `d3d12_device_get_format_support` 写 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4297-4444]。每条规则写明取哪一组特性、要哪几个特性位、哪几类格式不报；同一位有几条规则时任一条成立即报。

两个两平面视频格式的普通位另并进各平面视图格式的图像特性：多平面资源格式本身的特性之外，把两个平面的可转换视图格式的特性逐个并入颜色组（缓冲特性仍只看多平面格式本身，同 vkd3d-proton 的 `vk_format_features_castable`）；视频位不在本表，按三类判定单独回答，两处按位或，见[视频资源](../../../video/d3d12-video/resources/design.md)的"格式支持"。

格式类别：

| 类别 | 成员 |
|---|---|
| 无类型母格式 | 各可互转格式族的 `*_TYPELESS` 母格式，共 22 个，记在格式表的无类型一列（`d3d12_format_typeless`，与 vkd3d-proton 把这一类别记在格式表里的做法相同）。读一个分量的四个深度视图格式不在内 |
| 深度 DXGI 格式 | `D32_FLOAT_S8X24_UINT`、`D32_FLOAT`、`D24_UNORM_S8_UINT`、`D16_UNORM` |
| 只作采样视图的深度视图 | `R32_FLOAT_X8X24_TYPELESS`、`X32_TYPELESS_G8X24_UINT`、`R24_UNORM_X8_TYPELESS`、`X24_TYPELESS_G8_UINT` |
| 读模板分量的视图 | `X32_TYPELESS_G8X24_UINT`、`X24_TYPELESS_G8_UINT` |
| 整数格式 | `d3d12_format_to_pipe` 的回答是纯整数 pipe 格式（`_UINT` 与 `_SINT`） |
| 不能当存储图像 | Mali 的图像格式规则排除的格式（见下文） |

位表：

| DDI 位 | 报的条件 | 不报的类别 |
|---|---|---|
| `SHADER_SAMPLE` | 颜色组有 `SAMPLED_IMAGE` 与 `SAMPLED_IMAGE_FILTER_LINEAR` | 无类型母格式、深度 DXGI 格式、读模板分量的视图、整数格式 |
| `SHADER_GATHER` | 颜色组有 `SAMPLED_IMAGE` | 无类型母格式、深度 DXGI 格式 |
| `RENDERTARGET` | 颜色组有 `COLOR_ATTACHMENT`，或深度组有 `DEPTH_STENCIL_ATTACHMENT` | 无类型母格式、只作采样视图的深度视图 |
| `BLENDABLE` | 颜色组有 `COLOR_ATTACHMENT` 与 `COLOR_ATTACHMENT_BLEND` | 无类型母格式、只作采样视图的深度视图、整数格式 |
| `OUTPUT_MERGER_LOGIC_OP` | 设备的逻辑运算能力为真、格式是纯 UINT，且已报 `RENDERTARGET` | 纯 UINT 以外的格式、无类型母格式、只作采样视图的深度视图、深度 DXGI 格式 |
| `MULTISAMPLE_RENDERTARGET` | 4 采样的族内交集回答 1 | 无类型母格式、只作采样视图的深度视图 |
| `MULTISAMPLE_LOAD` | 同上，且颜色组有 `SAMPLED_IMAGE` | 同上，另加深度 DXGI 格式 |
| `VERTEX_BUFFER` | 顶点缓冲判定（见下文的专条） | 允许表以外的格式 |
| `BUFFER` | 缓冲组有 `UNIFORM_TEXEL_BUFFER` | 同上 |
| `UAV_WRITES`、`UAV_READS` | 颜色组有 `STORAGE_IMAGE` | 无类型母格式、只作采样视图的深度视图、深度 DXGI 格式、不能当存储图像 |
| `DISPLAY` | 只看格式：翻页模型交换链的六种缓冲格式（`d3d12_displayable_format_ok`） | — |
| `MULTIPLANE_OVERLAY` | 只看格式：`B8G8R8A8`、`B8G8R8X8` 与 `R8G8B8A8` 三族的九个成员 | — |
| `NOT_SUPPORTED` | 只有 `R10G10B10_XR_BIAS_A2_UNORM`，且只设这一位 | — |

- 无类型母格式只报 `DISPLAY` 与 `MULTIPLANE_OVERLAY` 这类与类型无关的位。vkd3d-proton 对无类型格式不报渲染与着色器用途 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4382-4384]，也不报缓冲位 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4345-4353]。入口对这类格式不为 4 采样按族查询。
- 深度 DXGI 格式不报着色器用途，同 vkd3d-proton "Do not report any shader usage flags for actual depth-stencil view formats" [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4392-4393]。它们没有颜色组：渲染目标由深度组回答，有两个多重采样位中的 `MULTISAMPLE_RENDERTARGET`，没有混合、缓冲与 UAV 位。
- `SHADER_SAMPLE` 的 DDI 定义是 "format can be sampled with any filter in shaders" [SDK: um/d3d12umddi.h:673]，因此要线性过滤位，同 vkd3d-proton [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4400-4401]。PanVK 对整数格式不报线性过滤位（`src/panfrost/vulkan/panvk_physical_device.c` 的 `get_image_plane_format_features`）；整数格式另按类别排除，不依赖后端少报。读模板分量的视图同 vkd3d-proton 不报（模板 aspect）。
- `BLENDABLE` 的"整数格式不报"一条不来自 vkd3d-proton：vkd3d-proton 只看混合位 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4423-4424]，而 PanVK 给所有能当渲染目标的格式都报混合位（同一函数 `get_image_plane_format_features`），整数格式因此会被报成可混合。依据是混合规则：Vulkan 规范写明 "Blending is only defined for floating-point, UNORM, SNORM, and sRGB formats" [参考: ext-src/vulkan-docs/chapters/framebuffer.adoc:44]；D3D11.3 功能规范 17.5 只对浮点与定点渲染目标规定混合运算，17.7 把整数（UINT）渲染目标交给逻辑运算 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:14715-14740]、[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:14800-14826]。DDI 另要求 `BLENDABLE` "can only be set if format can be renderTarget" [SDK: um/d3d12umddi.h:675]，因此同时要颜色附件位。
- 不报 `CAPTURE`：它归捕获。`TILED` 由入口在普通位与视频位之后另行补上，判法见下面的"TILED 位与平铺质量档"。逻辑运算位见位表的 `OUTPUT_MERGER_LOGIC_OP` 一行。视频的四个位（`DECODER_OUTPUT`、`VIDEO_PROCESSOR_OUTPUT`、`VIDEO_PROCESSOR_INPUT` 与 `VIDEO_ENCODER`）按本设备的三类判定报出，判法在[视频资源](../../../video/d3d12-video/resources/design.md)的"格式支持"（`d3d12_format_support_video_bits`）；普通位里不含视频位，两处按位或。
- 只作采样视图的深度视图不报渲染目标、混合、两个多重采样位、缓冲位与 UAV 两位：读深度分量的两个报 `SHADER_SAMPLE` 与 `SHADER_GATHER`，读模板分量的两个只报 `SHADER_GATHER`。这类格式报上多重采样渲染目标时，运行时在建设备后的核对里判驱动内部错误，规则见[格式能力的平台规则](../../../d3d-umd/resources/formats/platform.md)的"同族答案必须一致"。
- 两个多重采样位不照搬 vkd3d-proton（它按颜色附件位与采样数掩码报）：本驱动按 4 采样的族内交集回答，与多重采样质量入口同一口径。
- `B8G8R8X8_UNORM` 按资源格式 `PIPE_FORMAT_B8G8R8X8_UNORM` 交给后端查询，换算不另设规则：后端经 `d3d12_panvk_vk_format` 按 `VK_FORMAT_B8G8R8A8_UNORM` 查 PanVK（见"Vulkan 格式"），与 `B8G8R8A8_UNORM` 交回同一组特性，两者的支持位只差 `DISPLAY`。
- 报 `DISPLAY`：能不能交给显示控制器扫描由内核与显示控制器决定，后端特性位里没有这一项，本驱动因此按格式报。这六个取值就是[可显示资源](../../present/displayable/design.md)的判定收下的格式。开发板实测运行时建交换链缓冲时查的正是这六个格式号 28、87、24、10、29、91，当时的回答是 `0x2471f` 与 `0x2461f`（两个 `_SRGB` 视图不报顶点缓冲位），加入本模块的 `DISPLAY` 与 `MULTIPLANE_OVERLAY` 两位之后，28 与 87 是 `0x22c71f`、24 与 10 是 `0x22471f`、29 与 91 是 `0x22c61f`。
- `DISPLAY` 与 `MULTIPLANE_OVERLAY` 是两位独立的格式能力位：前者看格式能否作翻页模型交换链的缓冲，后者看格式能否作多平面叠加的平面，两者互不蕴含（`B8G8R8X8_UNORM` 只报后者，`R10G10B10A2_UNORM` 只报前者）。
- 报 `MULTIPLANE_OVERLAY`：与 D3D 用户态驱动 `MpoPresent.h` 的 `OverlayFormat` 同一张表（三族的九个成员，包括 `TYPELESS` 与 `_SRGB`）。这一位只说格式本身，能不能叠由内核的叠加能力与逐平面核对回答，见[直接翻转与多平面能力](../../present/direct-flip/design.md)的"多平面能力"。判法写成纯函数 `d3d12_present_mpo_overlay_format`（`d3d12_present_rules.h`）。
- 可读写资源的两位按 Mali 的图像格式规则排除压缩格式、`R24G8` 与 `R32G8X24` 两族、只作采样视图的深度视图、`A8_UNORM` 与无法建出资源的六个平面视频格式；NV12 与 P010 的两个平面各有可写的视图格式，不在排除之列，其余格式能不能当存储图像由后端交回的位回答，规则见[格式能力位](../../../d3d11/uav/format-caps/README.md)的"Mali 的图像格式规则"。
- `VERTEX_BUFFER` 不走规则表：由 `d3d12_format_vertex_buffer_supported`（`d3d12_format_support.c`）回答，`d3d12_format_support_bits` 在规则之后按调用方传入的参数置位。判定先经 `d3d12_format_vertex_pipe` 取顶点取数的 pipe 格式：允许表是微软格式支持表（FL11_0 与 FL12_0 两份一致）的 `Input Assembler Vertex Buffer` 一行，必需的 44 个加可选的 `B5G6R5_UNORM`、`B5G5R5A1_UNORM` 与 `B4G4R4A4_UNORM`，共 47 个取值；允许表以外的取值（无类型母格式、深度 DXGI 格式、sRGB 视图与表外的数都不在表里）回答 `PIPE_FORMAT_NONE`，不查后端、回答不支持、不写日志。取数格式在允许表里的，按该 pipe 格式的缓冲特性是否含 `VERTEX_BUFFER` 回答；后端缺项或查询失败回答不支持并写一次原因。`B8G8R8X8_UNORM`（88）在允许表里，顶点缓冲位按取数格式 `B8G8R8_UNORM` 查后端，不是资源格式。在 Mali Valhall（`PAN_ARCH >= 9`，含 v10）上，可选格式 `B5G6R5_UNORM`（85）与 `B5G5R5A1_UNORM`（86）含 `VERTEX_BUFFER` 缓冲特性；可选格式 `B4G4R4A4_UNORM`（115）对应的硬件 `RGBA4_UNORM` 不支持顶点属性取数（开发板实测顶点取数返回全 0，`src/panfrost/lib/pan_format.c` 对 `PAN_ARCH >= 9` 不设置 `PAN_BIND_VERTEX_BUFFER`），缓冲特性不含 `VERTEX_BUFFER`，因此能力查询自然回答无顶点缓冲支持（v10 上共 46 个格式报告该位）。逐个取值与取数格式见[顶点输入](../../gfx-shaders/input-layout/reference.md)的"顶点取数格式的允许表"。
- 同族一致：两个多重采样位取 4 采样的族内交集答案，同族成员因此相同。族里只作采样视图的深度视图与名单内格式不参与交集；不在任何族里的格式只看自己。
- 普通位记在设备的答复表里，见"设备入口的接线"。视频位不进表，入口每次按三类判定并上：同一设备上的视频位不会变（三类判定的输入是适配器上的视频事实与实验开关的取值，由 `d3d12_adapter_video_facts` 在适配器第一次被要时读一次，之后只读；三个"已实现"常量是编译期常量），不进表的理由是答复表的一行也可能由多重采样质量入口计算（建管线状态时核对采样数也经过这个入口），那条路径不应为视频位去读适配器的视频事实。每次判定只按已读的事实计算，不进内核、不写盘。

## 多重采样质量

`pfnCheckMultisampleQualityLevels` 的输入是 DXGI 格式、采样数、质量标志与输出指针。入口没有返回值：输出指针为空时写一行原因，不写输出。判定次序：

1. 采样数为 1：回答 1，与多重采样能力无关。
2. 采样数为 0、不是 2 的幂或大于 32：回答 0。
3. 带 `TILED_RESOURCE` 标志：按平铺资源的质量档回答（`d3d12_reserved_tiled_quality_levels`，见下面的"TILED 位与平铺质量档"）。
4. 名单内格式、只作采样视图的深度视图、没有资源格式的取值：回答 0。
5. v10 与 2 采样：回答 0，写一行原因。
6. 其余：按族内交集回答 1 或 0，答案取自设备的答复表（见"设备入口的接线"）。

第 1～5 条只看参数、格式与架构，在查表之前判定，不经表；第 4 条的三类格式在答复表里五档都记 0，与入口的回答一致。硬件不支持的采样数（例如 v10 的 2 采样）由第 5 条与采样数掩码直接回答 0。答复表的 2 采样一档记族内交集本身，不含第 5 条：v10 的采样数掩码不含 2 采样，这一档在开发板上本就是 0。

单个格式的答案：颜色组的采样数掩码含这一档且颜色组有 `COLOR_ATTACHMENT`，或深度组含这一档且深度组有 `DEPTH_STENCIL_ATTACHMENT`，回答 1。族内取交集时只比较不跳过的成员：族里只作采样视图的深度视图与名单内格式不参与，其余成员全部回答 1 时回答 1；不在族里的格式只看自己。这样同族每个成员的答案相同，运行时只容忍全族少报一档。

回答 1 表示质量档 0 与标准样式都能用；Mali 的采样样式就是 D3D 标准样式。

## TILED 位与平铺质量档

两项归平铺与保留资源模块，实现在 `d3d12_reserved.c`，格式支持入口与多重采样质量入口调用它们。两项都不进答复表：`TILED` 在取出答复表的一行之后另行判定，质量档在查表之前按标志分支回答。

`D3D12DDI_FORMAT_SUPPORT_TILED`（`d3d12_reserved_format_tiled`）照 vkd3d-proton 的格式支持查询判定：格式能作二维纹理、且后端对该格式的稀疏图像查询回答支持时报，层级为 0 时不报 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4446-4475]、[参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4155-4157]。判定次序：

1. 本设备的平铺层级不为 0。
2. 不是视频格式（`d3d12_tile_is_video_format`）。
3. 格式有二维标准块形状（`d3d12_tile_shape`）。带模板的深度格式（`R24G8` 与 `R32G8X24` 两族）在这一步不报：规范 5.9.2.5.1 不给它们标准块形状；vkd3d-proton 按 Vulkan 的 aspect 不止一位排除其中两平面的格式。
4. 取 pipe 格式：颜色一侧优先，取不到时再按深度一侧取，与 vkd3d-proton 先查颜色格式表、查不到再取深度模板表的次序相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4325-4328]。`R32_FLOAT`、`R16_UNORM` 与 `R32_TYPELESS`、`R16_TYPELESS` 按颜色格式查；`D32_FLOAT` 与 `D16_UNORM` 没有颜色一侧的格式，按深度格式本身（`Z32_FLOAT`、`Z16_UNORM`）查。
5. 后端的稀疏格式查询对单采样、传输与采样用途接受，块形状是标准形状且等于规则计算出的块尺寸。

- 无类型母格式照报：取本驱动映射到的族内代表去查（`R8G8B8A8_TYPELESS` 取 `R8G8B8A8_UNORM`），与 vkd3d-proton 取格式表里的 Vulkan 格式相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:77]。上面"无类型母格式只报 `DISPLAY` 与 `MULTIPLANE_OVERLAY`"一条的出处是 vkd3d-proton 对无类型格式不报渲染、着色器与缓冲用途，不涉及 `TILED`。
- 压缩格式的块形状：BC1 与 BC4 是 512×256，其余 BC 是 256×256；报不报看后端的回答。
- 与 vkd3d-proton 不同之处：本驱动另要求后端的稀疏块形状等于 D3D12 规则的块尺寸，块尺寸不同时块号空间与绑定都对不上；`DXGI_FORMAT_UNKNOWN` 与只能作缓冲的格式不报（建保留缓冲时不查这一位）；本驱动没有替换格式，不需要 vkd3d-proton 对模拟格式的排除。
- 运行时在层级不为 0 时自己也补上这一位（开发板实测：驱动不报时探针仍读到 `TILED` 为 1），驱动如实回答。

`D3D12DDI_MULTISAMPLE_QUALITY_LEVEL_FLAG_TILED_RESOURCE` 下的质量档（`d3d12_reserved_tiled_quality_levels`）按 PanVK 的 `sparseResidency4Samples` 回答：

| 采样数 | 回答 |
|---|---|
| 1 | 1（多重采样质量入口的第 1 条已回答） |
| 4 | 格式报 `TILED` 且 PanVK 报 `sparseResidency4Samples` 为真时为 1；否则 0，写一行原因 |
| 其余 | 0，写一行原因 |

PanVK 报 `sparseResidency4Samples` 为假，4 倍采样的稀疏图像无法创建，开发板上 4 倍平铺质量档因此为 0。运行时不因这一项为 0 而拒绝层级 1（开发板实测）。

## 设备入口的接线

两个入口在 `d3d12_format_support.c`，由 textures 区在 `d3d12_texture_area.c` 装进设备核心表：`d3d12_ddi_areas.h` 在 memory 区之后列出 `d3d12_ddi_area_textures`，`d3d12_ddi_tables.c` 按次序调用。两个文件都编进前端的 `libd3d12umd_fe`，meson 的源列表在 `d3d12/meson.build`。

资源入口仍在 memory 区，`pfnGetMipPacking` 由 textures 区实现（回答取自保留资源的块号空间，见[保留资源](../../tiled/reserved/README.md)）。`d3d12_ddi_stubs.cpp` 里 `pfnCheckFormatSupport` 的占位保留，供填桩函数的单测直接调用；设备上的表由 textures 区覆盖成实现。

两个入口按格式缓存答复：每台设备一张答复表，两个入口都从表里取答案。设备入口只调用 `d3d12_format_resource_pipe` 与 `d3d12_format_family`。

### 答复表

缓存的理由：运行时每建一台设备就把同一组格式与采样数查询一遍（开发板实测一个进程建两台设备、查询四轮，每轮 91 种格式 × 采样数 2～31），格式能力在设备存续期间不变。

- 表在设备对象里（`struct d3d12_device` 的 `format_answers`），以 DXGI 格式号为下标，共 192 行，覆盖 `dxgiformat.h` 的最大取值 `DXGI_FORMAT_A4B4G4R4_UNORM`（191）[SDK: shared/dxgiformat.h:138]。表随设备对象建立（`pfnCreateDevice` 的清零）与释放（设备对象所在的私有内存由运行时收回），不另行分配，因此没有分配失败的路径，`pfnDestroyDevice` 不需要另行释放。地址查找表也嵌在设备对象里，做法相同。
- 越出 191 的格式号不进表，每次照逐次计算回答。
- 一行在该格式第一次被任一入口查询时计算，内容是格式支持位的普通位（不含视频位，见"格式支持位"），以及 2、4、8、16、32 五档采样数的族内交集答案。族内每个参与比较的成员只查一次特性，五档都由这一次的特性求出。32 采样一档恒为 0（单个格式的答案只认 1、2、4、8、16），记在表里是为了与入口接受的采样数一一对应。
- 一行要查的后端项：格式自身的特性（能绑深度模板的另查深度资源格式，两平面视频格式另查各平面视图格式）；族内交集（第 4 条的三类格式不查，五档记 0）；顶点缓冲位的取数格式（取数格式为 `PIPE_FORMAT_NONE` 时不查）。
- 后端查询失败时这一行不记为已算，本次按逐次计算在同样失败时的规则回答（格式自身查不到时支持位与五档都回答 0，格式支持入口也不再按三类判定并视频位；族内交集查不到时五档回答 0、支持位不报两个多重采样位；取数格式查不到时不报 `VERTEX_BUFFER`），下次查询重算。失败原因按"同一原因只写第一次"写出。
- 做法与 vkd3d-proton 的异同：vkd3d-proton 在建设备时为每个 DXGI 格式缓存一份 Vulkan 特性与采样数掩码（`vkd3d_init_formats` 按 `VKD3D_MAX_DXGI_FORMAT + 1` 分配，逐个格式查 `vkGetPhysicalDeviceFormatProperties2` 与采样数）[参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:771-862]，建设备时调用 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:10649]，在设备销毁时释放 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:3924]、[参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:893-898]；两个能力查询每次从这份缓存现算 D3D12 的答案 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4160-4210]、[参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4340-4343]。本驱动同样按设备、按 DXGI 格式缓存，不同之处有两点：缓存的是 D3D12 的答案而不是后端特性，因为族内交集与平面视图的并入要查好几个成员，答案本身才是一次查询的全部代价；表在格式第一次被查询时才计算，不在建设备时算全表，建设备的时间因此不随格式数增加。

### 答复的日志

- 每个格式在本进程第一次计算出一行时写一行关键行：`format caps: format <号>: support 0x<位> (without video bits), quality levels 2:<档> 4:<档> 8:<档> 16:<档> 32:<档> (device <设备>, first asked by <入口>)`。视频位不在这一行里：它由三类判定决定，每台设备的三类判定写一行 `video: caps verdict device <设备>: …` 关键行，各格式的视频位按[视频资源](../../../video/d3d12-video/resources/design.md)的"格式支持"由这三类判定得出。行按日志模块的 `d3d12_log_first` 写，调用点名为 `format caps`、键为格式号：本进程同一格式只写一次关键行，别的设备再计算同一格式时只在详细开关下写详细行。
- 每次查询的答复行只在详细开关打开时写详细行（`d3d12_log_verbose`），不登记键：`pfnCheckFormatSupport: format <号> -> 0x<位>`、`pfnCheckMultisampleQualityLevels: format <号> samples <个数> flags 0x<标志> -> <档数>`。
- 拒绝与失败的原因行照旧按 `D3D12_LOG_ONCE` 写：输出指针为空、设备为空、后端表没有格式能力一项、v10 的 2 采样、后端查询失败。
- 理由：关键行写完立即写盘（[日志](../../loading/logging/README.md)），开发板实测每行约 4 毫秒；答复行不是拒绝原因，不需要逐条写盘。逐次答复写关键行时，第一台设备的一轮查询写 2800 余行关键行、约 10.8 秒，登记表另多出 2800 余个键，`CloseAdapter` 的汇总行逐键列出。现在一轮查询的关键行是每个格式一行加原因行，登记表每个格式一个键。
- 日志模块不改，也不加"写关键行但不写盘"的接口：关键行立即写盘是为整机蓝屏时不丢行而定的规则，新接口会让别的调用方也绕开它。

### 并发与加锁

同一设备的两个入口可以被多个线程同时调用（D3D12 设备的能力查询可以由多个线程同时发出）。答复表不用锁，每行一个状态字：

- 状态 0 表示未算，1 表示有一个线程正在写这一行，2 表示已算好。
- 查询方以 `InterlockedCompareExchange(&state, 0, 0)` 读状态（全屏障，包含获取语义）：读到 2 时再读这一行的内容。
- 没读到 2 的线程自己计算答案，再以 `InterlockedCompareExchange(&state, 1, 0)` 认领这一行：认领成功的线程写入内容，再以 `InterlockedExchange(&state, 2)`（全屏障，包含释放语义）置"已算"，然后写关键行；认领失败的线程（另一线程正在写或已写好）直接用自己计算的答案回答，不写这一行。
- 两个线程同时算同一行时都查后端、结果相同，允许重复计算；写入内容的只有认领成功的一个线程，读取方只在状态为 2 之后读，因此没有对同一内容的并发读写。
- 不用设备上的锁：答复表之外的状态（后端查询、日志）各自线程安全，锁只会把两个入口串行化。


## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 多个映射先取同名的 pipe 格式 | 同名是 `PIPE_FORMAT_<名>` 对应 `DXGI_FORMAT_<名>`。`B5G5R5A1_UNORM` 得到 A1 | 取枚举值最小的一项。X1 的枚举值更小，那样会得到 X1。这与 `d3d12_get_pipe_format` 从下标 0 扫描到的第一项相同 | [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_format.c:140-141]、[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_format.c:367-376] |
| 名字含 `TYPELESS` 时视图格式为 `PIPE_FORMAT_NONE` | 无类型格式不指定通道怎样解释。深度格式在正向表里写到这个名字上 | 按扫描结果返回 `Z32_FLOAT`。或按 `d3d12_get_default_pipe_format` 返回 `R32_FLOAT` | [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_format.c:378-415] |
| 块位数为 0 时字节数为 0 | 平面格式没有单一元素宽度。返回 1 会把这种格式当成 1 字节元素 | 采用 `util_format_get_blocksize` 在块位数为 0 时的返回值 1 | [参考: mesa/src/mesa-26.0.8/src/util/format/u_format.h:901-913] |
| 深度 DXGI 格式没有视图格式 | 正向表没有把任何 pipe 格式映到 `D32_FLOAT` 这些名字；作深度模板目标的格式另由 `dsv` 列回答 | 视图格式也回答 `Z32_FLOAT` | [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_format.c:417-436] |
| 四个 32 位通道族的无类型母格式映到 UINT | 当无类型格式映到 32 位 UNORM 时，panfrost 无法创建该资源。同族的 FLOAT、UINT、SINT 都能当渲染目标与采样视图。同一 GPU 的 D3D 用户态驱动按 UINT 回答，两个驱动保持同一口径 | 映到 UNORM；映到 FLOAT（vkd3d-proton 的回答） | [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:50] |
| `R32_TYPELESS` 与 `R16_TYPELESS` 的代表随深度模板标志切换 | 同一取值在颜色资源与深度模板资源上要建出不同的图像 | 恒回答颜色代表 | [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:162]、[参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:168] |
| 深度 DXGI 格式仅在携带深度模板标志时回答深度 pipe 格式 | 深度格式只能用于携带深度模板用途的资源；不携带时没有可建的资源，回答 `PIPE_FORMAT_NONE` 让调用方拒绝 | 恒回答深度格式（D3D 用户态驱动的翻译函数不分标志） | [推断] |
| BC1 三个取值映到带 alpha 的 `DXT1_RGBA`、`DXT1_SRGBA` | D3D 的 BC1 带 1 位 alpha；`DXT1_RGB` 把 alpha 读成 1 | 按反查规则取枚举值更小的 `DXT1_RGB` | [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:116-118] |
| 一张以 DXGI 取值为下标的表写全各项回答 | 视图、资源、附件、字节数与平面数在同一行，增一个格式只改一行；各函数不会对同一取值给出互相矛盾的回答 | 每个函数各写一张表或一段分支 | vkd3d-proton 的 `vkd3d_formats` |
| 无类型的渲染目标格式取族内代表照建 | 与 vkd3d-proton 相同；拒绝会使运行时移除设备 | 当空附件或拒绝 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5549-5575] |
| `R32_FLOAT` 与 `R16_UNORM` 可作深度模板目标 | vkd3d-proton 的深度模板表收这两个取值 | 只收深度格式与无类型母格式 | [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:163, 169] |
| 只作视图的四个无类型取值回答族代表 | 这四个取值描述同一个两平面资源；D3D12 不允许用它们创建资源 | 深度视图映到 `Z24X8_UNORM`（D3D 用户态驱动的回答） | [推断] |
| 多重采样质量与两个多重采样位取族内交集 | 运行时要同族成员的回答一致，多一档或少一档都判驱动内部错误；全族少报一档只是少一种用法 | 各格式各自回答 | [参考: docs/d3d-umd/resources/formats/platform.md] |
| `NOT_SUPPORTED` 只给 `R10G10B10_XR_BIAS_A2_UNORM` | WDK 头只允许这一个取值设这一位；名单外的格式用这一位作为最后的处理等于回答错误 | 把视频格式与调色板格式也写进名单 | [参考: docs/d3d-umd/resources/formats/design.md] |
| v10 的 2 采样回答 0 并写原因 | PanVK 从 v12 起才回答 2 采样；v10 的掩码也不含这一位。写一行原因让开发板上能看出是架构限制而不是格式限制 | 只按采样数掩码回答（掩码本就回答 0，但日志里分不出原因） | [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:986-1006] |
| 只作采样视图的深度视图不报渲染目标与多重采样位 | 这类格式没有渲染目标路径；报上后运行时当场判驱动内部错误，采样档也回 0 | 按同族其余成员的答案报 | [参考: docs/d3d-umd/resources/formats/design.md] |
| `OUTPUT_MERGER_LOGIC_OP` 按设备的逻辑运算能力、纯 UINT 与渲染目标位报 | 格式能力入口有设备对象，`gfx_caps.logic_op` 可取；功能等级 11_1 要求 11 种可渲染的 UINT 格式都报这一位。按"整数格式"判会把带符号整数格式也置位，而逻辑运算只用于无符号整数的渲染目标 | 向全部整数格式报告这一位；不报这一位 | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4415-4416]；D3D11.3 功能规范 17.7 |
| 位换算写成规则表 | 每一位的来源、所需特性位与排除的类别集中在一处，与 vkd3d-proton 的查询逐条对照 | 每一位各写一段条件 | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4297-4444] |
| 整数格式不报 `BLENDABLE` | PanVK 给所有渲染目标格式报混合位；混合只对浮点与定点格式定义 | 照 vkd3d-proton 只看混合位 | [参考: ext-src/vulkan-docs/chapters/framebuffer.adoc:44] |
| `B8G8R8X8_TYPELESS` 按无类型母格式回答 | 它是 `B8G8R8X8` 族的母格式，与其余 21 个母格式同一口径 | 照 vkd3d-proton 的格式表把它当有类型格式（那张表没有给它无类型标志） | [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:111] |
| 两个入口的答复按格式缓存在设备上，表嵌在设备对象里，格式第一次被查询时计算一行 | 运行时每建一台设备就把同一组格式与采样数查询一遍；格式能力在设备存续期间不变；嵌在设备对象里没有分配失败与释放的路径 | 每次查询都查询后端；建设备时计算全表（会拖慢建设备）；按进程缓存（不同设备的后端可以不同） | [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:771-862]（vkd3d-proton 按设备、按 DXGI 格式缓存特性） |
| 每次查询的答复只写详细行，每个格式第一次计算时写一行关键行 | 关键行立即写盘，逐次写关键行使第一轮查询多花约 10.8 秒；答复行不是拒绝原因 | 答复行写关键行；在日志模块加不写盘的关键行接口 | [日志](../../loading/logging/README.md) |
| 顶点缓冲位按取数格式的缓冲特性回答，与建管线的元素判定同源 | 两处调同一个函数 `d3d12_format_vertex_buffer_supported`，能力回答不报 IA 位的格式，建管线时被读取同样拒绝；允许表取微软格式支持表，D3D 的格式表把其余格式列为不允许 | 原样报后端的缓冲特性位（vkd3d-proton 的做法，`A8_UNORM`、`R9G9B9E5_SHAREDEXP` 一类会报出 IA 位） | 微软格式支持表的 `Input Assembler Vertex Buffer` 一行；逐项理由见[顶点输入](../../gfx-shaders/input-layout/design.md)的"顶点取数格式与格式判定" |

## 术语

| 术语 | 定义 |
|---|---|
| pipe 格式 | `enum pipe_format`。描述一个块的通道布局。`PIPE_FORMAT_NONE` 表示没有对应格式。 |
| 元素字节数 | 选中的 pipe 格式里，一个块有多少字节。没有对应格式时为 0。 |
| 无类型格式 | DXGI 名字里含 `TYPELESS` 的取值。它不指定通道的数值解释。 |
| 正向表 | gallium `d3d12_format.c` 里按 pipe 格式下标存放 DXGI 格式的数组 `formats`。 |
| 格式表 | 本驱动 `d3d12_format.c` 里以 DXGI 取值为下标的数组 `d3d12_format_table`，一行写全一个格式的各项回答。 |
| 空附件 | 渲染目标槽位不绑附件：格式为 `UNKNOWN`，或在表内而不能作颜色附件。Vulkan 一侧交 `VK_FORMAT_UNDEFINED`。 |
| 资源格式 | 建资源时使用的 pipe 格式。无类型格式与深度格式在资源上回答族内代表。 |
| 深度模板标志 | `d3d12_format_resource_pipe` 的参数，为真表示资源携带深度模板用途。 |
| 格式族 | 位布局相同、可互相解释的一组 DXGI 格式。成员以无类型母格式为首。 |
| 族内代表 | 无类型格式在资源上回答的 pipe 格式。取族内一个有类型成员。 |
| 格式支持位 | `pfnCheckFormatSupport` 回答的一组 `D3D12DDI_FORMAT_SUPPORT_*` 位。 |
| 族内交集 | 同族成员对同一档采样数的答案全部为 1 时才算支持。 |
| 能绑成深度模板 | 格式可以当深度模板目标。这类格式另按深度资源格式查一组特性。 |
| 只作采样视图的深度视图 | 只能当采样视图、不能当渲染目标或深度模板目标的深度视图格式。 |

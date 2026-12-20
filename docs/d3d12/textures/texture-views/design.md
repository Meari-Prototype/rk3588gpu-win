# 纹理视图的设计

纹理视图把 D3D12 的 SRV、UAV、RTV 与 DSV 落到 PanVK 的 `VkImageView` 与硬件描述上。本文档写三组内容：前端把四种 DDI 描述换算成视图参数并核对（"规则"），PanVK 一侧怎样建视图、交出哪些硬件描述（"编码"），纹理对象怎样按视图参数缓存这些视图（"视图缓存"）。SRV 与 UAV 的记录载荷、RTV 与 DSV 的 56 字节载荷由描述符写入规则承载：本模块的接口与载荷写入 `reference.md`，描述符写入规则见[描述符堆的设计](../../binding/descriptor-heaps/design.md)。

## 规则

前端的规则在 mesa 的 `src/panfrost/d3d12/d3d12_texture_view_rules.h`，全部是 static inline 的纯函数：不做系统调用、不读模块状态、不分配内存、不写日志，只依赖 DDI 头与格式的纯函数（[格式表的设计](../formats/design.md)的"格式族"与"平面数"），不引 Vulkan 头。四个入口是 `d3d12_texture_view_srv_params`、`_uav_params`、`_rtv_params` 与 `_dsv_params`；拒绝时经 `struct d3d12_texture_rules_error` 交出第一个不合格字段的字段名、原值与原因短语，`HRESULT` 固定为 `E_INVALIDARG`，输出结构不被写。调用方写出对象、字段与取值，同一原因只写第一次。

### 视图参数

一次换算的结果是 `struct d3d12_texture_view_params`。它同时是纹理对象里视图缓存的键：两条描述换算出的参数逐项相同，就命中同一个 PanVK 视图。

| 字段 | 内容 |
|---|---|
| `resource` | 资源对象的地址，取描述里的 `hDrvResource.pDrvPrivate`。同一纹理上的视图指向同一个资源 |
| `view_class` | `SRV`、`UAV`、`RTV`、`DSV` 四类 |
| `format` | 视图的 DXGI 格式，须在资源可用的视图格式里（"校验"第 6 条） |
| `dimension` | `D3D12DDI_RESOURCE_DIMENSION` 的纹理取值：`TEXTURE1D`、`TEXTURE2D`、`TEXTURE3D`、`TEXTURECUBE` [SDK: um/d3d12umddi.h:909-917]。一维与二维的单层视图和数组视图共用同一个维度，层数由 `layer_count` 区分 |
| `base_mip`、`mip_count` | SRV、UAV 的 mip 范围；RTV、DSV 只有一级，`base_mip` 是 `MipSlice`，`mip_count` 为 1 |
| `base_layer`、`layer_count` | 一维与二维的数组层范围、立方的面范围（每立方六个面）、三维的 z 片范围（UAV 与 RTV 的 `FirstW` + `WSize`；SRV 的三维视图没有 z 范围，记 0 与 1）。三维的 z 片在建视图时按类别换算（"视图维度、aspect、分量与用途"） |
| `plane` | 平面切片：0 是颜色或深度，1 是带模板深度格式的模板平面；两个两平面视频格式（NV12、P010）的平面 0 是亮度、平面 1 是色度，视图的 aspect 按它取平面 0、1 两位。一维、三维、立方与 DSV 没有这个字段，记 0（DSV 的视图格式决定它看哪些平面） |
| `component_mapping` | SRV 的 `Shader4ComponentMapping` 原值，其余类别为 0 |
| `dsv_flags` | DSV 的 `D3D12DDI_CREATE_DEPTH_STENCIL_VIEW_FLAGS` 原值，其余类别为 0 |
| `min_lod_fixed` | SRV 的最小 LOD：`ResourceMinLODClamp` 换成 24.8 定点，按资源的 mip 号计；不高于视图第一级时记 0（不钳制），其余类别为 0 |

`d3d12_texture_view_params_equal` 逐项比较全部字段（含 `min_lod_fixed`：最小 LOD 写在纹理描述里，不同的值是不同的 PanVK 视图），任一项不同即不相等；任一参数为空时回不相等（没有视图可命中）。

### 校验

次序固定，一项不合格即返回，后面的字段不再核对：

1. 描述的指针、输出指针与 `hDrvResource` 为空：写出对应的字段。空视图（`hDrvResource` 为空）由描述符入口直接写空描述，不经过本头文件。
2. 资源类型是三种纹理之一。缓冲与表外取值拒绝。
3. 视图维度是四个纹理维度之一，且与资源类型相容：一维看一维、二维看二维、三维看三维、立方看二维。UAV 没有立方视图（运行时不把 UAV 设成立方 [SDK: um/d3d12umddi.h:1174-1176]）；DSV 没有三维视图（DDI 的 DSV 联合体没有三维那一支 [SDK: um/d3d12umddi.h:1269-1282]）；缓冲维度不属于纹理视图。表外维度拒绝。
4. 立方的资源条件：`DepthOrArraySize` 不少于 6、`Width` 与 `Height` 相等、`SampleDesc.Count` 为 1 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:866-869]。立方视图可以从任一面起、跨 6 的倍数个面，面范围由下面的范围核对。与建图像时加 `CUBE_COMPATIBLE` 的条件相同（[布局](../layouts/design.md)的"建图像参数"）。
5. 资源标志：RTV 要 `ALLOW_RENDER_TARGET`、DSV 要 `ALLOW_DEPTH_STENCIL`、UAV 要 `ALLOW_UNORDERED_ACCESS`；SRV 不看标志。
6. 视图格式不是 `DXGI_FORMAT_UNKNOWN`，且在资源可用的视图格式里。颜色资源按 `d3d12_layout_rules_view_format_allowed`：资源格式本身、描述带的可转换格式表，或没有表时格式转换表的一行（[布局](../layouts/design.md)的"资源可用的视图格式"），与建图像的格式列表是同一个函数。带 `ALLOW_DEPTH_STENCIL` 的资源与 `R24G8`、`R32G8X24` 两个深度模板族的资源按格式族核对（深度模板图像不带格式列表）。两个两平面视频格式（NV12、P010）按公共层的视图兼容表 `vfmtFindView` 核对：格式须在表里，且这种视图类别那一列（`srv`、`rtv`、`uav`）为真，不在其中时按"不是该视频格式的平面格式"拒绝（描述里没有可转换格式表，格式转换表也没有这两行，通用的核对会把 R8、R8G8 一类的平面格式全部拒掉）。不在其中时按三种原因拒绝：带可转换格式表时"不在表里"；族外时"不在资源格式的族里"（资源格式不属于任何族时"只收同名格式"）；族内时"转换规则不允许"。
7. DSV 的资源格式是深度模板族（`R32`、`R16`、`R24G8`、`R32G8X24` 四族）。

DSV 的只读标志在范围之前核对：只收 `READ_ONLY_DEPTH`（0x1）、`READ_ONLY_STENCIL`（0x2）与两位同时置（0x3），其他位拒绝；`READ_ONLY_STENCIL` 只对带模板平面的资源收，只有深度平面的资源上它没有意义。

之后按类别核对范围。SRV 的 `MostDetailedMip` + `MipLevels`、UAV 与 RTV、DSV 的 `MipSlice` 都要落在资源的 mip 链里；一维与二维的 `FirstArraySlice` + `ArraySize`、立方的 `First2DArrayFace` + `NumCubes × 6` 都要落在数组层数里；UAV 与 RTV 的三维 z 范围以这一级 mip 的片数为上限（每级减半，最少 1）；二维的 `PlaneSlice` 小于资源的平面数，且 SRV 的 `PlaneSlice` 与视图格式看的平面一致：两个模板视图格式（`X24_TYPELESS_G8_UINT`、`X32_TYPELESS_G8X24_UINT`）只收平面 1，两个只看深度的视图格式（`R24_UNORM_X8_TYPELESS`、`R32_FLOAT_X8X24_TYPELESS`）只收平面 0；两个两平面视频格式的 `PlaneSlice` 须等于视图格式读的平面（`d3d12_format_video_plane`：亮度格式读平面 0、色度格式读平面 1），RTV 与 UAV 同判。`MipLevels`、`ArraySize` 与 `NumCubes` 按运行时的显式个数核对，0 与"取剩余"的写法都不收：运行时把 API 的 -1 解析成显式个数 [推断]。

压缩资源的非压缩视图另核一项：资源格式是压缩格式、视图格式不是时，视图只许一级 mip、一层（SRV 的 `MipLevels`、一维与二维数组的 `ArraySize`）。视图格式是资源格式本身或也是压缩格式时不受这一条限制；三维视图的第三维是深度不是数组层，只核 mip 一级。原因串是 `a view of a compressed resource with an uncompressed format must have one mip level and one array slice`。依据：Vulkan 规定按块压缩的资源建非压缩格式的视图时 `MipLevels` 与 `ArraySize` 都为 1 [参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:145]；PanVK 对这种视图按块换算宽高，并断言视图只有一级（`src/panfrost/lib/pan_texture.c`），单级由本规则保证。RTV 与 DSV 不支持压缩格式的资源，不核这一项。

分量映射只出现在 SRV：编码不带 13 位以上的位、带第 12 位的恒置位、四个 3 位字段各不超过 5（`FORCE_VALUE_1`）。强制 0 是 4、强制 1 是 5 [SDK: um/d3d12umddi.h:835-853]。

### 四种描述的换算

| 描述 | 联合体与取值 |
|---|---|
| SRV（`D3D12DDIARG_CREATE_SHADER_RESOURCE_VIEW_0002`） | 一维取 `Tex1D`（`MostDetailedMip`、`MipLevels`、`FirstArraySlice`、`ArraySize`、`ResourceMinLODClamp`）；二维取 `Tex2D`（多 `PlaneSlice`）；三维取 `Tex3D`（`MostDetailedMip`、`MipLevels`、`ResourceMinLODClamp`）；立方取 `TexCube`（`MostDetailedMip`、`MipLevels`、`First2DArrayFace`、`NumCubes`）[SDK: um/d3d12umddi.h:871-905] |
| UAV（`D3D12DDIARG_CREATE_UNORDERED_ACCESS_VIEW_0002`） | 一维、二维与三维各取 `Tex1D`、`Tex2D`、`Tex3D`；mip 只有 `MipSlice` 一级，三维的 z 范围是 `FirstW` + `WSize` [SDK: um/d3d12umddi.h:1150-1170] |
| RTV（`D3D12DDIARG_CREATE_RENDER_TARGET_VIEW_0002`） | `Tex1D`、`Tex2D`、`Tex3D`、`TexCube` 各一支；mip 只有 `MipSlice` [SDK: um/d3d12umddi.h:1189-1221] |
| DSV（`D3D12DDIARG_CREATE_DEPTH_STENCIL_VIEW`） | `Tex1D`、`Tex2D`、`TexCube` 各一支；mip 只有 `MipSlice`；平面固定 0 [SDK: um/d3d12umddi.h:1253-1282] |

分量映射与最小 LOD 只有 SRV 描述里有；DSV 的只读标志在描述的 `Flags` 里。

### 最小 LOD

最小 LOD 在视图上钳制，写进纹理描述的 Minimum LOD，不改着色器（vkd3d-proton 同样在视图上钳制 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:5786-5812]）：

- `ResourceMinLODClamp` 是资源的绝对 mip 号，不受 `MostDetailedMip` 影响。`d3d12_texture_view_min_lod_fixed` 把它换成 24.8 定点，四舍五入、远离 0 取整（与 vkd3d-proton 的 `vkd3d_float_to_fixed_24_8` 相同 [参考: ext-src/vkd3d-proton/include/private/vkd3d_common.h:300-305]）。NaN、负数与 0 换成 0；正无穷与很大的数换成上限，按高过最后一级处理。NaN 的取法参考没有给出（参考对 NaN 的取整结果未定义），这里与 D3D11 路径相同按"不钳制"处理：D3D 的 min/max 浮点规则遇 NaN 取另一个操作数 [推断]。
- 定点值高过视图最后一级（`MostDetailedMip + MipLevels - 1`）：这一视图只会取到视图范围外的级，参考写空描述；本层按拒绝处理（字段 `ResourceMinLODClamp`，取值为定点值），描述符入口写空描述并写一行原因。
- 定点值不高于视图第一级：钳制不起作用，记 0。
- 其余：定点值进视图参数与缓存的键，建视图时换回浮点交给 PanVK（"编码"的"最小 LOD 与 z 片"）。

记录辅助部分（0～31 字节之后那 24 字节）对纹理视图全为 0：着色器不读辅助字节。

### UAV 的计数器不在纹理维度上

DDI 的 `_0002` 结构把 `hDrvCounterResource` 放在缓冲那一支联合体的第一个字段，纹理三支的第一个 8 字节是 `MipSlice` 与 `FirstArraySlice`，两种字段共用同一段内存 [SDK: um/d3d12umddi.h:1140-1186]。因此纹理维度上看不到计数器：那几个字节是 mip 与层的起点，按指针读会把任何 `MipSlice` 或 `FirstArraySlice` 非 0 的合法视图当成带计数器。带计数器的 UAV 只可能是缓冲维度，由[缓冲视图](../../binding/buffer-views/design.md)的"UAV 计数器"处理；带计数器的纹理 UAV 由运行时在 DDI 调用之前拒绝。

## 编码

### 一条建视图的路

前端只经内部接口的纹理一节建视图（`panvk_d3d12_internal_image_view_create`），实现编译在 `src/panfrost/vulkan/panvk_d3d12_view.c`。建视图经设备分发表的 `CreateImageView`，销毁经 `DestroyImageView`：与 PanVK 自己建视图采用同一条路，视图由同一个 `vk_image_view_init` 与 PanVK 的 `prepare_tex_descs` 写成。前端不读写 PanVK 视图对象的字段；取描述靠建视图入口交出的两份 32 字节硬件描述。

- 视图用途是参数：前端按视图类别给一位（SRV 采样、UAV 存储、RTV 颜色附件、DSV 深度模板附件），入口挂 `VkImageViewUsageCreateInfo`（vkd3d-proton 对每类视图挂同一结构 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:5814-5816]）。用途须落在图像在所看 aspect 上的用途之内，否则写原因拒绝；用途为 0 时不挂这一结构，视图取图像的全部用途（PanVK 一侧的单测用）。
- 只有带存储用途的视图写存储描述：SRV 与 RTV 视图的存储描述为全 0，不再按图像的存储用途多写一份（非 AFBC 的可传输彩色图像由 `vk_meta` 补上存储用途，视图格式可以是 `_SRGB` 或 BC，Vulkan 的视图用途规则不允许这类视图带存储用途）。纹理描述对采样、附件与存储用途都写出：附件视图的那一份供预载逻辑用。
- 分量映射原样交给 Vulkan 的建视图入口；`IDENTITY` 由 Vulkan 运行时展开成 `RGBA`，PanVK 的换算不再见到它。

### 两份 32 字节描述

`struct panvk_d3d12_image_view_descs` 的两份描述都是 Valhall 的纹理描述（genxml 的 `Texture` 结构，32 字节），从视图自己的 `descs` 复制：`texture` 取 `descs.tex[0]`，`storage` 取 `descs.storage_tex[0]`。这两份就是 PanVK 绑定路径为同一个视图使用的字节，入口不重算、不改写。

- 描述里的 `Surfaces` 字段（genxml 的 `Texture` 结构，从第 4 个字起，64 位地址）指向视图自己描述表的 GPU 地址（`pan_sampled_texture_emit` 写 `payload->gpu`）。同一图像上的两个视图各有各的描述表，因此这个字段不同；其余 24 字节逐字节相同。把描述交给前端时这一字段保留视图自己的地址，前端按视图句柄与描述一起使用，视图在记录载荷被使用期间必须存活。
- `descs.tex[0]` 对深度模板图像也成立：深度平面与模板平面的视图各写自己的描述到同一位置，深度与模板不并存（D3D12 的平面切片一次看一个平面）。
- 头文件只装字节，不引 genxml 的类型；描述就是 32 字节的约束由实现文件的编译期断言核对。

### 最小 LOD 与 z 片

- SRV 的最小 LOD（`min_lod`，按图像的 mip 号计）大于 0 时，入口挂 `VkImageViewMinLodCreateInfoEXT`；`vk_image_view_init` 把它记进视图的 `min_lod`，PanVK 的建视图路径用 `pan_min_lod_view_space` 换成视图空间写进 `pan_image_view.min_lod`，`pan_sampled_texture_emit` 再写进纹理描述的 Minimum LOD（8 位小数定点，与 D3D11 路径同一字段）。入口核对 `min_lod` 是不小于 0 的数且不超过视图最后一级。
- 三维 UAV 的 z 片范围（`FirstWSlice`、`WSize`）个数非 0 时，入口挂 `VkImageViewSlicedCreateInfoEXT`；`vk_image_view_init` 把它记进 `storage.z_slice_offset/count`，PanVK 的存储描述从第 `z_slice_offset` 片起取面，描述的深度写 `z_slice_count`。着色器的 z=0 因此落在第 `FirstWSlice` 片，访问范围不越过 `WSize` 片。没有这一结构时范围是这一级的全部 z 片，描述不变。
- PanVK 不对应用报 `VK_EXT_image_view_min_lod` 与 `VK_EXT_image_sliced_view_of_3d`，两个结构只经本入口使用。

### 只编一个架构

`panvk_d3d12_view.c` 读 `struct panvk_image_view` 的 `descs`，那个头要求先定义 `PAN_ARCH`，因此编进带 `-DPAN_ARCH=10` 的那份静态库（`d3d12_panvk_dev_shader`，与绑定一节的 `panvk_d3d12_bind.c` 同一份）。只编 v10 一份的依据：genxml 的 v10、v12、v13 三个版本的 `Texture` 结构逐字段一致，`mali_texture_packed` 三个版本都是 32 字节，`panvk_image_view.h` 里 `descs` 的条件编译只分 `PAN_ARCH>=9` 与更早——v10、v12、v13 的视图描述与视图结构相同，假 kmod 设备与开发板又都是 v10。

### 深度模板图像的视图格式

带模板的深度格式在 v10 拆成两个平面，深度与模板族里有多个视图格式（`R32_TYPELESS` 资源可被 `R32_FLOAT`、`D32_SFLOAT` 等格式看）。颜色图像按资源可用的视图格式带格式列表（`VkImageFormatListCreateInfo`，[布局](../layouts/design.md)的"资源可用的视图格式"）；深度模板图像不带：D3D12 深度族的成员不能构成合法的格式列表。视图格式按这个现状处理：

- 调用方按格式族核对深度模板资源的视图格式（规则在前端，格式族见[格式表的设计](../formats/design.md)）。
- 平面切片的视图传图像自己的深度模板格式加单个 aspect；单平面格式由 PanVK 的建视图路径改写（深度视图改写成图像的深度格式，模板视图改写成模板格式），描述按改写后的格式编码。
- 入口核对视图格式带有所看 aspect，不做同族核对：同族是 D3D12 的规则，归前端的换算。

### 视频格式图像的视图格式

两个两平面视频格式的平面视图按视图格式建：图像的 pipe 格式取视图格式（`R8`、`R8G8` 或 `R16`、`R16G16` 一类，不是多平面的资源格式），aspect 按平面切片取平面 0、1 两位；建图像时的 `MUTABLE_FORMAT`、`EXTENDED_USAGE` 与可转换格式表使视图格式合法。视图格式与平面切片的核对在"规则"一节（公共层的视图兼容表）；NV12 的亮度平面各视图两种、色度平面两种，P010 的色度平面另可 `R32_UINT` 的 UAV。

### 维度与范围

视图维度与图像类型的相容、mip 与层的范围由建视图入口核对：一维看一维，二维看二维（三维图像带 `2D_ARRAY_COMPATIBLE` 位时也可看二维），立方看带 `CUBE_COMPATIBLE` 位的二维；mip 与层的范围不超出图像。三维视图的层范围是 0 与 1，z 片范围不超出这一级 mip 的深度；二维视图看三维图像时只有一级 mip，层按这一级的 z 片数核对（Vulkan 的 VUID-VkImageViewCreateInfo-image-02724）。参数不合法时写原因（对象、字段与取值）返回 `VK_ERROR_INITIALIZATION_FAILED`，同一原因只写第一次；建视图失败返回它的 `VkResult`，不留对象。

### 采样器反馈的 UAV

`pfnCreateSamplerFeedbackUnorderedAccessView` 把反馈图的存储视图写进 CBV/SRV/UAV 堆的一格，不经过应用给的视图描述：

- 视图键固定：格式 `R32G32_UINT`、0 级 mip、一级、层从 0 起、层数取反馈图的 `DepthOrArraySize`。单层出二维视图，多层出二维数组视图。配对资源的尺寸与 mip 数不进键。
- 描述符内容是这份视图的存储描述（32 字节）与全 0 的辅助 24 字节；视图参数的格式、mip 与层范围与键一致，类别是 `UAV_TEXTURE`。
- 配对资源为空时写空 UAV 描述符，不写原因（规范允许应用只建反馈图的 UAV）。反馈资源句柄为空、没有建出、格式不是反馈图时各写一行原因，同样写空描述符。
- 空描述符与普通纹理 UAV 的空描述符逐字节相同：硬件描述符是这条架构的 Null 描述符，辅助字节与视图参数全 0。

目的句柄不在 CBV/SRV/UAV 堆里或为空时不写记录，写一行原因。规则与示例见[采样器反馈的参考](../../advanced/sampler-feedback/reference.md)。

## 视图缓存

每个纹理对象内嵌一张视图表（`struct d3d12_texture_view_table`，mesa 的 `src/panfrost/d3d12/d3d12_texture_view.h`），表的条目是视图参数、PanVK 视图句柄与两份 32 字节描述（`struct d3d12_texture_view`）。SRV、UAV、RTV、DSV 的入口先把描述换算成视图参数，再带着同一组参数与建视图参数取视图：命中时直接交出缓存的句柄与描述，没有时经后端表的 `image_view_create` 建出、插入、再交出。纹理建立成功之后初始化这张表，销毁纹理时按"销毁次序与资源生命周期"一节收尾。

### 键

键就是"规则"一节的视图参数，逐项比较（`d3d12_texture_view_params_equal`）：资源地址、视图类别、DXGI 格式、维度、mip 与层的范围、平面、分量映射、DSV 只读标志与最小 LOD 的定点值。

### 锁

每个纹理一把 SRWLOCK（表结构里的 `lock`），查表、建视图、插入、扩容与拆视图都在锁内做。同一纹理上的视图建立与销毁因此串行：两个线程同时第一次取同一个视图时只有一个调后端，后到的线程读到前一个插入的条目。建视图在锁内做，代价是同一纹理上不同视图的第一次建立互相等待；视图建出之后都是命中，不再进后端。后端两项本身不加锁（"所有权与次序"一条）。

### 插入与失败

前端不自算视图参数，也不改后端交回的字节：`image_view_create` 交回的两份描述原样存进条目。

- 后端建视图失败：不插入、不留对象，条目数不变；取视图回假，交出的句柄为空、两份描述全零。同一参数之后重试会再调一次后端。
- 表扩容失败：刚建出的视图用 `image_view_destroy` 拆掉，同样不插入。条目数组按 16、32、64…的倍数扩，`unsigned` 与 `size_t` 的溢出在扩容之前拒绝。
- 键里的资源地址或建视图参数的图像不是这张纹理的：写原因、不建视图。一张纹理的视图表只装它自己的视图。

### 销毁次序与资源生命周期

视图的寿命跟随资源：纹理销毁时先拆表里的全部视图，再拆图像。视图的描述指向图像的平面，图像拆掉之后视图不可再用；描述符记录里引用的描述也只在资源存活期间有效。引用已销毁资源的描述符在 D3D12 里本身无效，因此这一层不需要引用计数或延迟销毁。表在纹理对象里随对象走（对象在运行时给的私有内存里），条目数组在纹理销毁时释放。

### 给四种视图的接口

取视图的入口是 `d3d12_texture_view_get`：入参是键与建视图参数，交出一个 `struct d3d12_texture_view`，里面有视图句柄、两份描述与键的副本。命中时副本里的键换成这次调用给的参数（与缓存的键逐项相等）。

键与资源换成建视图参数的换算在一处：`d3d12_texture_view_image_params`（同一文件的 `d3d12_texture_view.c`、`.h`），按下一节的视图类别 × 维度查。SRV、UAV、RTV、DSV 的入口都经这一处，不各写一份；两处换算不一致时，缓存会把错的视图挂在正确的键下。

### 视图维度、aspect、分量与用途

换算参考 vkd3d-proton 的四个建视图入口与 `vkd3d_setup_texture_view` [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:5570-5623、5700-5830、6949-7128、8846-8995]：

| 项 | 换算 |
|---|---|
| 一维、二维 | 单层与数组按层数分 `1D`/`1D_ARRAY`、`2D`/`2D_ARRAY` |
| 三维 SRV | `3D` 视图，层范围 0 与 1 |
| 三维 UAV | `3D` 视图，层范围 0 与 1；`FirstWSlice`、`WSize` 作 z 片范围交给存储描述 |
| 三维 RTV | `2D_ARRAY` 视图，层取 `FirstWSlice`、`WSize`（图像在三维带 RT 时有 `2D_ARRAY_COMPATIBLE`） |
| 立方 SRV | 面数大于 6 时 `CUBE_ARRAY`，否则 `CUBE` |
| 立方 RTV、DSV | 没有立方视图：面数大于 1 时 `2D_ARRAY`，否则 `2D`（`ArraySize` 不必是 6 的倍数） |
| aspect | 两个两平面视频格式（NV12、P010）：按平面切片取平面 0、1 两位，不看视图类别；Vulkan 的多平面图像只按平面位取单个平面的数据，采样、存储与颜色附件视图都一样。其余按类别与格式：RTV 看颜色；DSV 两平面格式看深度与模板、单平面格式看深度；SRV、UAV 在颜色资源上看颜色，在深度模板资源上由视图格式定（模板视图格式看模板、只看深度的格式看深度），两平面的格式（`D24_UNORM_S8_UINT` 一类）按平面切片取。"深度模板资源"指带 `ALLOW_DEPTH_STENCIL` 或资源格式属于 `R24G8`、`R32G8X24` 两族的资源（`d3d12_layout_rules_depth_stencil_resource`）：后两族在格式表里只有深度代表，不带标志也按深度模板格式建图像，建图像参数、视图规则与建视图参数三处用同一个判定 |
| 分量映射 | SRV 先取视图格式固有的重排，再按应用的 `Shader4ComponentMapping` 合成（应用取内存分量 c 时取固有重排的第 c 项，强制 0 与 1 原样）。两个模板视图格式的固有重排是 `{0, R, 0, 0}`（Vulkan 把模板值放在 R，D3D 在 G）；`B8G8R8X8_UNORM` 与 `_SRGB` 的图像按 `B8G8R8A8` 建，A 固定为 1。UAV、RTV、DSV 为恒等 |
| 用途 | SRV `SAMPLED`、UAV `STORAGE`、RTV `COLOR_ATTACHMENT`、DSV `DEPTH_STENCIL_ATTACHMENT` |

SRV 的记录载荷取 `descs.texture`，UAV 取 `descs.storage`；RTV、DSV 的 56 字节载荷按下一节的布局写。`d3d12_texture_view_count` 交回当前条目数，供单测与排障读。

### RTV、DSV 的记录载荷与入口

两个设备核心表项 `pfnCreateRenderTargetView`（`_0002`）与 `pfnCreateDepthStencilView` 在 `d3d12_texture_view.c`。它们与 SRV、UAV 共用同一张视图表与同一处建视图参数换算，只是最后写的是 56 字节的 `struct d3d12_texture_target_record`（`d3d12_texture_view.h`）。这两类描述符堆只在 CPU 侧使用，没有着色器可见的 GPU 内存，记录也不写 GPU 数组；命令一侧按 CPU 句柄读这份载荷。记录的第 56～63 字节仍是所属堆的地址，由建堆写入；载荷占第 0～55 字节，不再区分"硬件描述符"与"辅助 24 字节"。

载荷依次是视图句柄（8 字节）、DXGI 格式、`MipSlice`、层范围的起点、层数、二维的 `PlaneSlice` 与 DSV 的只读标志（各 4 字节）、所属资源对象的地址（8 字节）与该 mip 的宽、高（各 4 字节），第 48～55 字节保留为 0；字节位置见[本模块的参考](reference.md)的"渲染目标视图与深度模板视图的入口"。资源与尺寸由命令一侧的清除、丢弃、解析、屏障与渲染区域经 CPU 句柄取回（[渲染目标绑定](../../render-targets/rt-binding/README.md)与随后的消费方），前端不读 PanVK 视图的字段。宽高取资源描述里 mip 0 的虚拟尺寸逐级减半，最少 1；一维纹理的高是 1。两个两平面视频格式的宽高另按平面切片换成该平面的尺寸（色度平面按 4:2:0 半宽半高），命令一侧的区域因此落在平面自己的坐标系里。

载荷的字段与视图缓存的键同值。三维 RTV 的层范围是 z 片（`FirstWSlice`、`WSize`）。视图参数那 16 字节（记录区之后）在 RTV、DSV 堆上保持空视图：命令一侧读载荷，不读视图参数。

命令一侧按 CPU 句柄读整份载荷的入口是 `d3d12_texture_target_record_read`（同文件）：句柄先经描述符堆一方的 `d3d12_descriptor_heap_from_cpu_handle` 按期望类型核对，再整份复制进调用方的结构。输出为空、句柄为 0 或句柄不在期望类型的堆里时回假、不写输出，原因由调用方写。渲染目标绑定（`D12-RT-BIND`）的 `OMSetRenderTargets` 经它把 RTV、DSV 的记录复制进命令列表的绑定快照。

入口的次序：

1. 设备、描述与目的句柄。描述为空时写原因、不写记录；目的句柄为 0 或不在对应类型的堆里时写原因、不写记录（写进别的堆会破坏那条记录）。
2. 描述的资源为空：写 56 字节全零的空记录，不建视图。
3. 资源没有建出、是缓冲或不是三种纹理之一：写原因并写空记录。缓冲的 RTV 按元素窗口绑定，归渲染目标的绑定模块（`D12-RT-BIND`）；DSV 没有缓冲维度。
4. 用 `d3d12_texture_view_rtv_params` 或 `_dsv_params` 核对并换算视图参数；拒绝时把第一个不合格的字段、原值与原因写进日志，再写空记录。
5. 经 `d3d12_texture_view_image_params` 换算建视图参数，经 `d3d12_texture_view_get` 取视图（没有时建立并插入缓存）；任一步失败都写空记录，理由由那一步自己写出。
6. 把载荷经 `d3d12_descriptor_write` 写进记录。

视图参数的换算、视图的建立与缓存的失败行为与 SRV、UAV 相同（"规则"与"视图缓存"两节）。资源为空与拒绝都写成空记录，因此失败不会留下指向上一条视图的载荷。入口不调用 `pfnSetErrorCb`，同一原因只写第一次。


## 所有权与次序

- 建成的视图归调用方，用对应的销毁入口拆；视图引用图像的存储，销毁视图不改变图像。
- 拆视图先于拆它引用的图像：视图的描述指向图像的平面，图像拆掉之后视图不可再用。
- 入口不加锁：同一图像的视图建、拆由调用方串行化。前端的视图缓存按纹理加锁，同一纹理上的调用因此在锁内逐个进来（"视图缓存"的"锁"）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 经设备分发表建拆视图 | 与 PanVK 自己建视图同一条路，描述不重算、不改写 | 前端按架构直接调 `GENX(pan_texture_emit)` 自拼描述 | `[推断]` |
| 视图参数带用途位，按类别给一位 | Vulkan 的视图用途规则不允许 `_SRGB`、BC 一类视图带存储用途；只有 UAV 视图需要存储描述 | 用途取图像的全部用途，两份描述都写 | `[参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:5814-5816]` |
| 最小 LOD 写进纹理描述的 Minimum LOD | 硬件描述有这一字段，钳制的是计算得到的 LOD，带偏置与各向异性的取样不变 | 在着色器里把取样改成显式 LOD 再钳制（偏置算两次，各向异性退化） | `[参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:5786-5812]` |
| 描述用字节装，不引 genxml 的头 | 内部接口头保持自成一体，C 与 C++ 都能单独包含；32 字节的约束由实现文件断言 | 头文件包含 `struct mali_texture_packed` 的定义 | `[推断]` |
| 只编 v10 一份 | `descs` 与 `mali_texture_packed` 在 v10、v12、v13 相同；假 kmod 设备与开发板都是 v10 | 按 10、12、13 各编一份 | `[推断]` |
| 深度模板图像的视图不要求格式列表 | 建图像时没挂列表（深度族凑不出合法列表）；单平面格式由 PanVK 的建视图路径改写 | 建图像改挂深度族格式列表 | `[推断]` |

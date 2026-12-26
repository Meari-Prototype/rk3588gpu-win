# 视频资源的设计

本文件写 NV12 与 P010 在 D3D12 资源模型里的做法：哪些格式走视频路线、纹理描述的限制、布局公式、多平面图像的建法与建成后的核对、格式支持的视频位与普通位、两种只供参考的资源、堆的 32 位视频映射。日志行与期望布局表见 [reference.md](reference.md)；规则的原文与参考实现的做法见 [platform.md](platform.md)。

## 走视频路线的格式

四种视频格式走视频路线（`d3d12_format_is_video`，公共层 `vfmtGetInfo` 收的四种；两平面的另由 `d3d12_format_is_video_planar` 判定）：

- 每张纹理建成一个 PanVK 的线性图像：NV12 与 P010 是两平面图像，子资源按平面切片编号；YUY2 与 AYUV 是单平面图像（见"建图像"一节）。`MipLevels` 只收 1，宽高按子采样收偶数。
- YUY2（4:2:2，每 2 像素 4 字节）与 AYUV（4:4:4，每像素 4 字节）是单平面打包格式：建出的图像是平面 0 的取样别名，布局、分配大小与建成后的核对都走与两平面格式同一条视频路线；它们在格式支持里只有视频位（见"格式支持"一节）。
- 其余六个平面视频格式（P016、420_OPAQUE、NV11、P208、V208、V408）本驱动的解码、编码与视频处理都不产出、不收，纹理无法创建，格式支持照旧回答 0。

NV12 的资源格式是 `PIPE_FORMAT_G8_B8R8_420_UNORM`（`VK_FORMAT_G8_B8R8_2PLANE_420_UNORM`），P010 是 `PIPE_FORMAT_P016`（`VK_FORMAT_G16_B16R16_2PLANE_420_UNORM`）；YUY2 与 AYUV 的图像格式是 `PIPE_FORMAT_R8G8B8A8_UNORM`。取值依据见"设计选择"表。

## 描述限制

四种视频格式的描述限制在 `d3d12_texture_rules.h` 的 `d3d12_texture_rules_video_planar_valid`，放在格式与标志的校验之后、深度模板标志的组合之前。收下回 `S_OK`；某项不成立时写第一个不合格的字段与取值并回 `E_INVALIDARG`，次序固定：

| 次序 | 字段 | 收下的取值 | 拒绝的原因（英文短语） |
|---|---|---|---|
| 1 | `ResourceType` | 二维纹理 | `a video texture is 2D` |
| 2 | `MipLevels` | 1；0 按完整链解析后再判 | `a video texture has 1 mip level (0 means the full chain)` |
| 3 | `SampleDesc.Count` | 1 | `a video texture is single-sampled` |
| 4 | `Width` | 偶数（按子采样，见下） | `is odd: a video format has an even width` |
| 5 | `Height` | 偶数（按子采样，见下） | `is odd: a video format has an even height` |
| 6 | `Layout` | `UNDEFINED` 或 `ROW_MAJOR` | `is not UNDEFINED or ROW_MAJOR: a video texture is row-major (its layout is fixed by the driver)` |
| 7 | `Flags` | 不带 `ALLOW_DEPTH_STENCIL` | `a video texture has no depth-stencil flag` |

宽高的偶数约束取公共层的 `vfmtCheckSize`，按子采样分三档：4:2:0（NV12、P010）宽与高都须为偶数，4:2:2（YUY2）只约束宽，4:4:4（AYUV）不约束。`ALLOW_RENDER_TARGET` 与 `ALLOW_UNORDERED_ACCESS` 收下：平面视图可以作渲染目标与 UAV（公共层视图兼容表的 `rtv`、`uav` 两列），建图像时带 `MUTABLE_FORMAT` 与 `EXTENDED_USAGE`，用途由视图格式满足。

布局收两种取值。运行时给视频平面纹理交的是行主序：开发板实测 NV12 的描述是 `Layout=1`（`D3D12DDI_TL_ROW_MAJOR`），64×64、320×240 与 1920×1080 三张都写这一值；P010 由同一条视频路线处理，运行时按同一规则填这一字段，推断其描述同样是 `Layout=1`（P010 的描述未在开发板上观测到）[推断]。而应用给的描述是 `D3D12_TEXTURE_LAYOUT_UNKNOWN`（[SDK: um/d3d12umddi.h:190-197] 定义 `D3D12DDI_TL_UNDEFINED` 为 0、`D3D12DDI_TL_ROW_MAJOR` 为 1）。收下它的依据：平面视频格式的每个平面是一个子资源、按行排成行主序，运行时按平面逐行给出与显卡无关的拷贝足迹（[参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/subresources.md:54-78]），行主序与这一份布局一致；应用一侧的 `D3D12_TEXTURE_LAYOUT_ROW_MAJOR` 不收 YUV 格式（[参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_texture_layout.md:87]），因此这是运行时代应用选的取值，不是应用能自己给的。两种 64 KiB 平铺与设备自选布局仍拒绝（原因写原值）：平铺布局的平面内排法由标准图案或驱动定，与视频单元按行读写的布局不符。

行主序布局指针（`pRowMajorLayout`）只有一个平面的行距与片距，表达不了两个平面的偏移与层距，本驱动不按它建视频纹理：描述带这一指针时，两平面格式没有资源格式、由行主序规则（`d3d12_layout_rules_row_major_valid`）拒绝并写原因；单平面打包格式有资源格式，行距核对（`d3d12_texture_row_major_pitch_check`）对不上运行时给的行距时拒绝（`E_NOTIMPL`）。布局仍由公共层 `vfmtComputeD3d12Layout` 算（见"布局"一节），与描述给的布局取值无关。

## 布局

布局只有一处公式：公共层 `VideoFormatLayout.h` 的 `vfmtComputeD3d12Layout`（经 `vfmtFillLayout`，与 D3D11 的解码布局同一份）。

- 行距 = `align(平面宽 × 每像素字节, 256)`。各平面同一行距；打包格式的平面宽与每像素字节取平面 0 的宽除数与字节数（YUY2 是 `width ÷ 2 × 4`，AYUV 是 `width × 4`）。
- 对齐高度 = `align(Height, 64)`。
- 层 = 亮度平面（行距 × 对齐高度）加色度平面（行距 × 对齐高度 ÷ 2，色度行数是对齐高度的一半），向上取整 4096；打包格式只有亮度一块。
- 平面 1 偏移 = 亮度平面的字节数；打包格式没有平面 1，写 0。
- 层距 = 层大小；单层时为 0。总大小 = 层距 × 层数。
- 不带紧凑区：`vfmtComputeLayout` 对解码布局的 P010 带紧凑行距，D3D12 传 0；紧凑参考面按解码器堆的布局另排，不进这份布局。

一律按 64 行对齐的理由：D3D12 建纹理时没有解码输出的绑定标志，驱动看不出同一张纹理以后会不会作解码输出或参考帧，而视频单元要求色度起点按 64 行对齐。D3D11 为 `Map` 只交行距做的"按 Height 排"的例外在 D3D12 不出现：CPU 读写经驱动交出的子资源偏移（`pfnCheckSubresourceInfo`），拷贝按运行时的足迹逐平面进行。代价是每张纹理多至 63 行的空间。

各尺寸的期望值见 [reference.md](reference.md) 的"期望布局表"。

## 建图像

视频格式的建图像参数由 `d3d12_layout_rules_video_params` 换算，布局类别的掩码是 `D3D12_IMAGE_LAYOUT_MASK_VIDEO_LINEAR`（取值 `1u << 5`，与两个可显示掩码同属"整值比较的路线选择"，不是类别集合）：

- 显式修饰符（线性）描述格式的每一个平面：`VkImageDrmFormatModifierExplicitCreateInfoEXT` 的 `pPlaneLayouts` 各项，每项的 `offset` 是该平面在层内的起点、`rowPitch` 是各平面共用的行距、`arrayPitch` 是层距（层数为 1 时写 0）。三项都取 `vfmtComputeD3d12Layout`，不另算。
- 单平面打包格式（YUY2、AYUV）建成的图像是平面 0 的取样别名：pipe 格式与图像宽取公共层平面 0 的 `view_format` 与宽除数（两种都是 `R8G8B8A8_UNORM`，YUY2 的宽是像素宽的一半——一行 4 字节 × 半宽等于 2 字节 × 像素宽，与布局的行距一致）。资源格式本身的 pipe 格式（YUYV、AYUV）没有 Vulkan 对应项，照原样无法创建图像；这也是取样别名这一做法的来由，与 D3D11 侧的平面别名（`VideoResource.cpp` 的 `video_plane_format`）同一口径。
- 建立标志位加 `MUTABLE_FORMAT` 与 `EXTENDED_USAGE`（`VK_IMAGE_CREATE_EXTENDED_USAGE_BIT`）：多平面的资源格式只报采样特性，而 D3D12 要求同一张纹理的平面视图能作渲染目标与 UAV，带这一位时 Vulkan 的可建查询不按资源格式过滤用途位。可转换格式表取公共层 `vfmtFindView` 里该格式的全部视图格式（NV12 的 R8 与 R8G8 各两种、P010 的 R16 与 R16G16 各两种另加色度的 R32_UINT；YUY2 与 AYUV 的 R8G8B8A8 与 R32_UINT，YUY2 另有 R8G8_B8G8_UNORM——格式表没有这一行的 pipe 格式，建图像的格式列表换不成 VkFormat 时跳过）。
- 对齐一律 64 KiB（`D3D12_LAYOUT_ALIGNMENT_DEFAULT`）：布局按 64 行取齐排，色度起点与层距都是 64 KiB 的整数倍，4 KiB 的小资源对齐放不下这份布局；而且两平面格式的元素字节数是 0，打包格式的字节数与布局的每像素字节数不一致（YUY2 的表值 4 对每像素 2 字节、AYUV 相反），mip 0 的字节数按小资源的门槛会落错分支。
- 分配大小取布局总大小与后端交回的大小中的较大者，按对齐向上取整。布局的总大小按对齐高度算，后端按平面高度算，两者可以只差几十行；取大者保证分配装得下按布局寻址的每一个平面与层。
- 分配信息只查视频线性一个掩码：三种放置方式下建出的图像是同一份布局，大小与对齐也一样；`Layout` 写 `ROW_MAJOR`（布局是行主序）。

PanVK 一侧（`panvk_d3d12_image.c`）对视频线性掩码另做两项核对：显式修饰符存在、线性、平面数等于格式的平面数、多层时每个平面有层距（参数核对）；二维、单 mip、单采样、不带深度模板位的颜色格式（形状核对；单平面的颜色格式同样收）。可建按线性 tiling 判：它建的显式线性图像与线性 tiling 是同一份布局。显式层距经 `panvk_image.c` 的 `wsi_array_stride_B` 落位（见[图像互通](../../../d3d12/textures/image-interop/design.md)的"显式层距"）。

## 建成后核对

建成之后按平面取 PanVK 的子资源布局（后端表的 `image_subresource`），与公共层的布局逐项比：各平面在第 0 层的偏移与行距（两平面的格式比两个平面，YUY2 与 AYUV 只有平面 0）、层数大于 1 时每个平面的层距与第 1 层的偏移。不同时写一行（平面、字段与两边的值）、拆掉刚建的图像、回 `E_FAIL`。理由照可显示资源的同款核对：两侧布局不一致时视频单元会写到别处，这一错误在建资源时就要拦下；它是驱动内部的不一致，不是应用参数的错。

成功时把布局记进纹理对象（`struct d3d12_video_res_cache`，只存由布局计算得出、资源描述里没有的派生量；格式、宽高与层数取资源描述，不另存一份——资源对象的私有内存有 512 字节的上限），并写一行布局行（见 [reference.md](reference.md)）。

## 格式支持

`pfnCheckFormatSupport` 的回答是普通位与视频位的按位或。

- 视频位（`d3d12_format_support_video_bits`）按本设备的三类判定报告，判定经 `d3d12_video_caps_classes` 取得，与 `FEATURE_AREA`、VIDEO 扩展特性共用同一份判定：
  - `DECODER_OUTPUT`：经公共层 `vfmtIsDecoderOutputForDevice` 判定，两个实参取三类判定的 `decode_reported` 与 `decode_yuy2_reported`。NV12 与 P010 在本设备报出解码时置位。YUY2 另要 `decode_yuy2_reported`：本设备报出的解码 profile 里有没有收 YUY2 的行，仅 MJPEG 4:2:2 与 JPEG 4:2:2 两行（`VideoCaps.h` 的 profile 表）；两行都报不出时不置位。运行时在交出视频设备之前按每个报出 profile 的输出格式核对这一个位，回答不全时整个 D3D12 视频接口不可用；
  - `VIDEO_PROCESSOR_INPUT` 与 `VIDEO_PROCESSOR_OUTPUT`：本设备报告视频处理时，仅由公共层视频处理格式表（`vcore_c_vp_format_support_bits`，1 为输入、2 为输出）换算两位，不叠加 `VideoFormat.h` 的同义位；
  - `VIDEO_ENCODER`：本设备报告视频编码且格式为 NV12 时置位（编码库仅接受 NV12 输入）。
  - 未报告对应类别时不置相应视频位。不报告视频特性时视频位为 0。
- 普通位并进各平面视图格式的图像特性：多平面资源格式本身的特性之外，把两个平面的可转换视图格式（`vfmtFindView` 的候选表）的图像特性逐个并入颜色组，缓冲特性仍只看多平面格式本身。口径同 vkd3d-proton 的 `vk_format_features_castable`。YUY2 与 AYUV 的资源 pipe 格式（YUYV、AYUV）没有 Vulkan 对应项、特性全 0，普通位回答 0；建出的纹理上的视图按 D3D12 的可转换格式机制走（运行时在建资源时交可转换格式表，视图规则按表核对），不靠本格式自身的支持位。
- UAV 两位：NV12 与 P010 的两个平面各有可写的视图格式（公共层视图兼容表的 `uav` 列），按平面视图格式正常回答；无法建出资源的六个平面视频格式按没有资源格式的取值回答 0。

各格式在三类判定下的视频位取值见 [reference.md](reference.md) 的"视频位表"。

## 两种只供参考的资源

两个标志的校验在 `d3d12_texture_rules.h`：

- 解码只供参考（`D3D12DDI_RESOURCE_FLAG_0020_VIDEO_DECODE_REFERENCE_ONLY`）收 NV12 与 P010，布局与普通纹理相同。本驱动不置 `REFERENCE_ONLY_ALLOCATIONS_REQUIRED`：Tier 1 的参考资源由应用按普通纹理数组建（规则的原文见 [platform.md](platform.md)），驱动收不到"这是参考帧"的提示，一律按解码布局排。
- 编码只供参考（`D3D12DDI_RESOURCE_FLAG_0080_VIDEO_ENCODE_REFERENCE_ONLY`）只收 NV12：编码只收 NV12 输入，重建帧与输入帧同一格式与尺寸。每层另留重建帧区：层大小取公共层的层大小与重建帧字节数（`d3d12_video_enc_recon_slice_bytes`：H.264 profile 100 与 HEVC Main 两种库布局里"重建帧加缩略帧"的较大者，按 4 KiB 取整）的较大者，层距与总大小随层大小放大（`d3d12_video_res_layer_bytes` 是唯一公式，建立入口与建图像参数共用）。宽高在编码库的范围外时库回原因码，建立入口按原因码写拒绝行并回 `E_INVALIDARG`，不按未放大的布局偷建。
- 两种都不收 `ALLOW_RENDER_TARGET`、`ALLOW_UNORDERED_ACCESS` 与 `ALLOW_SIMULTANEOUS_ACCESS`：这类资源只用于视频命令。一张纹理不能同时是解码参考帧与编码重建帧。

重建帧在层内的排法（FBC 头、体与缩略帧的偏移）归编码模块；本模块只保证每层放得下。

## 32 位视频映射

视频单元只认 4 GiB 以下的地址。堆的分配经内核映射成一个 32 位视频地址（后端表视频子表的 `map32`，内核一侧是 `pan_wddm_kmod_video_core_map32`），资源的 32 位地址 = 所在堆的映射加自己在堆里的偏移（`d3d12_video_res_va32`）；提交资源的偏移是 0，缓冲与纹理都收。

- 映射按堆一份，记在堆对象里（`va32`、`va32_bytes` 与 `va32_mapped` 三项），第一次被要时在堆的 `va32_lock` 里建立：几个线程同时要同一个堆的地址时串行化；失败不缓存，三个字段保持原样，下一次调用重试；第一次失败写一行原因（堆、分配句柄、字节数与返回码）。写法照 `d3d12_heap_whole_buffer`。
- 映射要一条分页队列与它的同步对象：设备上按需建一块视频命令缓冲（`pan_wddm_kmod_video_cmdbuf_create`，设备对象存指针），只为映射的这一步，不用于提交；拆物理设备之前由后端释放（`d3d12_panvk_video_cmdbuf_destroy`），因为命令缓冲要用 kmod 设备，而 kmod 设备归物理设备。
- 拆堆时在释放内存对象之前解映射（`unmap32`，内核一侧是 `pan_wddm_kmod_video_unmap`）：视频作业按这段地址访问分配，内存对象放掉之后地址不再归这个堆。没有被要过 32 位地址的堆拆除时不调内核。调用前提由运行时保证：D3D12 规定应用在 GPU 用完（栅栏 signaling）之前不得拆堆。
- 资源的地址加偏移超过 32 位时回 `E_INVALIDARG`，一行写出两边的值：开发板上 32 位范围映射自选起点，这一拦截下界外的组合。

分配的驻留由 3D 一侧在建内存对象时完成，映射是 VidMm 在 32 位范围内自选起点的独立块，解映射整块放掉。32 位地址的用者是解码与编码的模块（码流、输出、参考与重建帧），映射的正确性由单测覆盖。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| NV12 与 P010 一律按解码布局排：对齐高度取 64 行，不带紧凑区 | D3D12 建纹理时没有解码输出的绑定标志，看不出同一张纹理以后会不会作解码输出或参考帧；视频单元要求色度起点按 64 行对齐。D3D11 的问题（`Map` 只交 `pData` 与 `RowPitch`）在 D3D12 不出现：CPU 读写走子资源偏移，拷贝按平面 | 按 `Height` 排，解码与编码模块在输出不满足对齐时退回"写进堆里的中间面再拷贝"，每帧多一次拷贝 | [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/subresources.md:54-72]；公共层 `vfmtComputeLayout` 的注释与 [视频格式参考](../../d3d11-video/formats/reference.md) |
| 建成一个 PanVK 多平面图像，平面偏移、行距与层距经显式修饰符交给 PanVK | vkd3d-proton 把 NV12、P010 建成一个多平面 Vulkan 图像，每个平面一个子资源，视图、拷贝与屏障走 Vulkan 的平面 aspect，前端已有的纹理路径都能用；Tier 1 的参考帧是纹理数组，视频单元按"每层亮度后接色度"取参考帧，PanVK 的自然布局把两个平面各自成段，不满足，因此布局由前端指定；panfrost 的布局库已经收显式层距（`wsi_array_stride_B`），PanVK 只是没有把 `arrayPitch` 转交 | 视频格式的纹理不建 PanVK 图像，视图与拷贝按平面、按层临时建单平面别名图像：前端的视图、拷贝、屏障、清除各加一支，改动面更大 | [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:140-143]；[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ne-d3d12umddi-d3d12ddi_video_decode_tier_0020.md] |
| P010 的资源格式取 `G16_B16R16_2PLANE_420_UNORM`（pipe `P016`），NV12 取 `G8_B8R8_420_UNORM` | 照 vkd3d-proton："P010 and P016 are functionally equivalent, there is no way to interpret data as R10X6 in D3D"；D3D12 对 P010 的平面视图是 R16、R16G16，与 16 位容器一致；`vk_format.c` 的换算只有这两条多平面对应 | `G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16`：平面格式是 `R10X6`，与 D3D12 的视图格式不一致，PanVK 能否采样未核 | [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:141-143] |
| YUY2 与 AYUV 建成平面 0 的取样别名图像（`R8G8B8A8_UNORM`，YUY2 半宽），按同一条视频线性路线建立 | 两种都是单平面打包格式，布局（每 2 像素 4 字节 / 每像素 4 字节、64 行对齐）由公共层同一份公式给出；资源格式本身的 pipe 格式（YUYV、AYUV）没有 Vulkan 对应项，无法创建图像，而 D3D11 侧对同样两种格式的现行做法就是按平面 0 的取样别名（`VideoResource.cpp` 的 `video_plane_format`：R8G8B8A8，YUY2 宽减半）建资源；视频处理读输入按地址与行距取整面，别名不改变字节排法 | 照现有纹理规则建（YUYV、AYUV 的 pipe 格式在后端"没有 Vulkan 对应项"，分配信息回答 `UINT64_MAX`、建资源失败——开发板 20261121 实测）；按 4:2:2 的 Vulkan 打包格式（`VK_FORMAT_G8B8G8R8_422_UNORM`）建：`vk_format.c` 没有从对应 pipe 格式到它的换算，PanVK 的支持也未核 | [参考: src/gallium/frontends/d3d10umd/video/VideoResource.cpp 的 `video_plane_format`]；[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm §5.3.11（YUY2、AYUV 的整面视图表）]；公共层 `VideoFormat.h` 的 `vfmtGetInfo`（YUY2 每平面 `{R8G8B8A8_UNORM, 4, 2, 1}`、AYUV `{R8G8B8A8_UNORM, 4, 1, 1}`） |
| 格式支持的视频位按三类报告判定置位；普通位并入可转换平面视图格式的特性 | 运行时在返回视频设备之前查询 NV12、P010 与 YUY2 的格式支持（见 [platform.md](platform.md)），回答缺解码输出位时销毁设备；解码输出位经公共层 `vfmtIsDecoderOutputForDevice` 判定，YUY2 的一位取"本设备报出了收 YUY2 的解码 profile"（`decode_yuy2_reported`，仅 MJPEG/JPEG 4:2:2 两行），与 D3D11 的 `vfmtCheckFormatSupportForDeviceWithYuy2` 共用同一处判定；三类报告判定仅在 `d3d12_video_rules.h` 一处定义 | 仅报告视频位而不并入平面视图特性：应用创建平面视图前查询格式支持时会看到不支持采样；或把 YUY2 固定按 D3D11 的同义位报出：解码单元没起来时应用会选中解不了的输出格式 | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4340-4400]；[参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:827-870] |
| 探针加 `-vres` 一组，不放进 `-vcaps` | `-vcaps` 只查能力、不建资源；本模块的判据要建 NV12、P010 的纹理、上传读回、建平面视图并在计算着色器里读，这一组不依赖视频队列，在电脑的独立显卡上就能运行通过 | 并进 `-vcaps`（那一组不建设备以外的对象，判据混不进能力核对） | [推断] |
| 布局由驱动按公共层定，经显式修饰符交给 PanVK | vkd3d-proton 让 Vulkan 驱动自选多平面图像的布局；本驱动的视频单元按固定的排法读写（"每层亮度后接色度"），布局只能由驱动定。vkd3d-proton 没有视频引擎，自选布局对它没有代价 | 照 vkd3d-proton 让 PanVK 自选布局 | [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:140-143] |
| 按三类判定分别报告解码输出、视频处理输入输出、编码输入位 | vkd3d-proton 不报告视频位；本驱动实现 D3D12 视频，解码输出、处理输入输出与编码输入分别由 `vfmtIsDecoderOutputForDevice`、`vcore_c_vp_format_support_bits` 与编码输入格式规则单一来源决定 | 照 vkd3d-proton 不报告视频位（运行时查询到 0 时销毁视频设备） | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4297-4444] |
| 编码的只供参考资源按重建帧布局放大每层 | vkd3d-proton 对只供参考的资源不另行处理；VEPU580 的重建帧是 FBC 头与体加缩略帧，布局只有本驱动的编码库认得，放不下时编码作业会写出层外 | 照 vkd3d-proton 按普通纹理建（编码作业越界写） | [参考: mesa/src/panfrost/d3d12/d3d12_video_enc_layout.h 的 `d3d12_video_enc_recon_slice_bytes`] |

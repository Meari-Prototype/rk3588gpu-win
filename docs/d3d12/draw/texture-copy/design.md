# 纹理拷贝的设计

本文件写 D3D12 纹理拷贝在 PanVK 一侧的录制：三项入口的判定与录制、图像布局的约定、区域参数的含义，以及为什么 PanVK 一侧不改写区域。前端一侧 `CopyTextureRegion` 三种组合的分派、足迹换算与按行拆段见 [reference.md](reference.md)。

## 职责划分

一次纹理拷贝从 D3D12 的入口走到 PanVK 的命令缓冲，分四层：

| 层 | 做什么 | 位置 |
|---|---|---|
| 前端 | 按两端的布局分派纹理到缓冲、缓冲到纹理、纹理到纹理三种组合；把 `D3D12DDIARG_PLACED_RESOURCE` 的三种布局解成格式、尺寸、行距、片距与起点，展开子资源，按块对齐方框，算缓冲偏移，行距不能整除时按行拆成多段，片距不能被行距整除时按片拆段，核对缓冲偏移的对齐与缓冲的区间；纹理之间按块换算两端偏移与大小，核对两端格式相容。缓冲足迹的格式只用来取块几何，与纹理格式不另核相容（vkd3d-proton 同样不核） | `src/panfrost/d3d12/d3d12_tcopy_rules.h` 与 `d3d12_cmd_tcopy.c` |
| 后端表 | 三项入口，参数是前端结构：缓冲、缓冲偏移、行距、图像高度、aspect、mip、层范围、图像偏移与尺寸 | `src/panfrost/d3d12/d3d12_cmd_backend.h` 的"绘制"一节 |
| 转接 | 把前端结构换成 `VkBufferImageCopy2` 与 `VkImageCopy2`，图像布局写 `VK_IMAGE_LAYOUT_GENERAL`，`VkResult` 折算成 `HRESULT` | `src/panfrost/d3d12/d3d12_draw_panvk.c` |
| PanVK 一侧 | 核对参数后经设备分发表录 `CmdCopyImageToBuffer2`、`CmdCopyBufferToImage2` 与 `CmdCopyImage2` | `src/panfrost/vulkan/panvk_d3d12_draw.c` |

前端不读写 PanVK 对象的字段，也不引 Vulkan 头；PanVK 一侧不改写前端算好的区域。

## 三项入口

三项与分发表的三个入口一一对应，日志行按入口名区分：

| 入口 | 分发表项 | 方向 |
|---|---|---|
| `cmd_copy_image_to_buffer` | `CmdCopyImageToBuffer2` | 一张图像的一个或多个区域拷进一条缓冲 |
| `cmd_copy_buffer_to_image` | `CmdCopyBufferToImage2` | 一条缓冲的一个或多个区域拷进一张图像 |
| `cmd_copy_image` | `CmdCopyImage2` | 一张图像的区域拷进另一张图像 |

三项的核对相同：设备、命令缓冲与信息结构非空；图像与缓冲句柄非空；区域个数非 0 且区域数组非空；图像布局是 `VK_IMAGE_LAYOUT_GENERAL`；每个区域的子资源 `aspectMask` 只有一位、层数非 0。图像之间的拷贝两端的布局与子资源各核一遍。

`aspectMask` 只收一位：Vulkan 的拷贝区域按一个子资源描述（`VkImageSubresourceLayers`）[参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:3862]，多平面格式一次拷一个平面。深度模板纹理因此按平面分开拷，平面 0 是深度、平面 1 是模板；两个两平面视频格式（NV12、P010）同样按平面分开拷，平面 0 是亮度、平面 1 是色度（Vulkan 的 `PLANE_0`、`PLANE_1` 两位），前端按子资源下标选 aspect，色度平面的区域尺寸按 4:2:0 半宽半高（见[视频资源](../../../video/d3d12-video/resources/design.md)）。

参数不合法时写原因并返回 `VK_ERROR_INITIALIZATION_FAILED`，同一原因只写第一次；原因写出对象、字段与取值。三项都不加锁，同一命令缓冲的调用由调用方串行化。

## 图像布局

三项的图像布局一律 `VK_IMAGE_LAYOUT_GENERAL`。D3D12 的拷贝不带布局，资源状态由屏障表达；PanVK 不按布局做转换，布局只供运行时的有效性核对。只读的深度模板布局只在渲染通道的附件上出现，拷贝不用。

## 区域参数的含义

- 行距（`bufferRowLength`）按纹素计、图像高度（`bufferImageHeight`）按行计，0 表示按图像的宽高紧凑排布，与 Vulkan 的语义相同。
- 12 字节纹素的格式（例如 `R32G32B32_SFLOAT`）一行 65 纹素是 780 字节，按 256 字节对齐后行距是 1024 字节，1024 不能被 12 整除（64 纹素时 768 字节已按 256 字节对齐、768/12 = 64 是整数，拆不出来）。前端按行拆成多段：每段一行、行距 0、缓冲偏移按对齐后的行距递增。PanVK 一侧收到的区域个数就是段数，转接处不合并也不拆分。
- 三维足迹的片步长由 `bufferImageHeight` 推出。前端把 `bufferImageHeight` 写成 `SlicePitch ÷ 行距 × 块高`，使推出的片步长等于 DDI 足迹的 `SlicePitch`；`SlicePitch` 不能被行距整除时按片拆成多段，每段一片。
- 图像偏移与尺寸按纹素计。纹理到缓冲取源方框，缓冲偏移含足迹起点与目的坐标；缓冲到纹理的图像偏移取目的坐标，缓冲偏移含足迹起点与源方框的起点；三维图像的深度取方框的第三维，二维与二维数组为 1。
- 缓冲只有一条，区域各自带偏移；图像之间的拷贝两端的子资源与偏移各自给出，尺寸共用，按源一侧的纹素计（块压缩与非压缩格式之间按块对应）。

## 缓冲一侧的对齐

`cmd_copy_image_to_buffer` 与 `cmd_copy_buffer_to_image` 在 PanVK 中只经 `CmdCopyImageToBuffer2` 与 `CmdCopyBufferToImage2`，即 vk_meta 的拷贝着色器（mesa `src/vulkan/runtime/vk_meta_copy_fill_update.c`）。着色器把 `bufferOffset` 直接加到缓冲地址上，图像到缓冲按分量宽度写每个纹素，缓冲到图像按块字节数的最低置位读（`build_image_to_buffer_shader`、`build_buffer_to_image_fs`、`build_buffer_to_image_cs`）。前端取两者中较严的一个：

- 缓冲偏移、按段递增的行距与片距是块字节数最低置位的倍数：2 的幂的块就是块字节数本身，12 字节的纹素（`R32G32B32_*`）是 4 字节。
- 深度与模板面至少 4 字节，与 Vulkan 的 VUID-07978 相同 [参考: ext-src/vulkan-docs/chapters/commonvalidity/copy_bufferimage_to_imagebuffer_buffer_alignment_common.adoc:27-29]。
- 资源在堆的 `VkBuffer` 里的起点也按同一对齐核对。

不满足时写原因跳过。12 字节纹素的偏移只按 4 字节对齐，不满足 Vulkan 的 VUID-07975（偏移是纹素块大小的倍数）[参考: ext-src/vulkan-docs/chapters/commonvalidity/copy_bufferimage_to_imagebuffer_buffer_alignment_common.adoc:12-17]；这一约定只在本入口只经 vk_meta 时成立。PanVK 的拷贝改走别的实现时，要按 VUID-07975 重新核对，或先拷进紧凑的临时缓冲再逐行拷到足迹。D3D12 的足迹起点按 512 字节、行距按 256 字节对齐，`DstX × 12` 是 4 的倍数，合法的足迹都满足这一对齐。

## 不做的事

- 不插屏障。D3D12 的资源状态转换由前端按 `ResourceBarrier` 录，拷贝本身只录传输。
- 不算足迹，也不判断格式相容。这两件事归前端，PanVK 一侧按交下来的区域录命令。
- 不建 `VkImage` 与 `VkBuffer`。图像与缓冲是纹理一节与内存一节建出的对象，本节只按不透明句柄使用。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| YUY2 的足迹、方框与坐标在前端入口一次换成别名纹素 | 图像按一对像素一个纹素建（取样别名），D3D12 一侧按像素描述；入口换一次，后面的足迹解析、方框、行距与偏移都在同一种单位里算，与其余格式共用一套规则 | 把 YUY2 的块几何改成 2×1、4 字节，再在交给后端前把行长与图像偏移除以 2：要改块几何的全部使用者，且图像一侧的尺寸仍是别名纹素，两种单位混在计划里 | 运行时的格式表 [参考: mesa/src/mesa-26.0.8/subprojects/DirectX-Headers-1.0/src/d3dx12_property_format_table.cpp:777]；开发板实测的足迹 `physical=1280x736x1 pitch=2560` |
| 区域原样交，不在转接处合并 | 拆行与足迹换算是前端的事；合并会把前端的规则复制一份，两处改动容易分叉 | 转接处按行距重新拼区域 | [推断] |
| 布局写死 `GENERAL` | D3D12 的拷贝不带布局，PanVK 不按布局做转换 | 按资源状态推一个布局 | [推断] |
| 三项各一个入口 | 与分发表的三项一一对应，日志行按入口名区分 | 一个入口带方向参数 | [推断] |
| 子资源的 aspect 与层数在 PanVK 一侧再核一遍 | 这两个取值不合时 Vulkan 判无效，录制前拦下比交给运行时便宜 | 只信前端 | [推断] |
| 足迹的 `PhysicalWidth`、`PhysicalHeight` 按纹素读，解析后 `physical[]` 存块数、`virtual[]` 存纹素 | 开发板实测运行时对 BC1 64×64 与 62×62 都交 `physical=64x64x1 pitch=256 slice=4096`，片距 4096 只与 16 个块行相符；下游计划函数沿用块数与纹素两个口径，不改 | 按 DDI 头注释 "Block dimensions" 当块数读（BC1 64×64 一行算成 512 字节，大于行距 256，拷贝被跳过） | 开发板实测；[SDK: um/d3d12umddi.h:1549-1551] |

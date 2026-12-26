# 平铺池与平铺资源 › 设计

本文写平铺资源 Tier 1 的布局：标准块形状、mip 与块坐标、打包 mip、块数、线性 CPU 布局，以及块在 Mali 布局里对应的 GPU 地址段。平铺池的建立、平铺资源的建立、映射表与能力上报分别写在其它小节；**页表的更新与次序不在本文**，见 [平铺资源的 GPU 地址更新](../tile-gpuva/README.md)（`D11-OPT-TGVA`）。

## 标准块形状

一个平铺块固定为 64 KiB，块内的像素布局由驱动自定，块内布局与块在资源里的映射位置无关 [规格 5.9.2.8]。每像素位宽决定一个块装多少像素，二维纹理的取值如下 [规格 5.9.2.8.2]：

| 每像素位宽 | 1 个采样的块（像素） |
|---|---|
| 8 | 256×256 |
| 16 | 256×128 |
| 32 | 128×128 |
| 64 | 128×64 |
| 128 | 64×64 |
| BC1、BC4 | 512×256 |
| BC2、BC3、BC5、BC6、BC7 | 256×256 |

- 4 个采样时宽高各除以 2，例如 32 位的块是 64×64、8 位的是 128×128。
- 128 位格式不支持 4 个采样；BC 格式没有多重采样版本。
- Tier 1 只支持二维纹理（含数组、立方）与缓冲 [规格 5.9.7.1]。96 位、视频格式、R1_UNORM 一类表外位宽、含模板的格式、一维与三维纹理都不支持。
- 缓冲按字节分块，一个块就是 64 KiB，最后一个块可以不满 [规格 5.9.2.8.4]。

表中的形状与 panfrost 的标准稀疏块形状一致：它按每像素字节数的对数取 256×256、256×128、128×128、128×64、64×64，再乘上格式的块尺寸（BC 是 4×4 像素）`[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:1004-1055]`。因此本驱动可以直接用屏的布局建资源。

## mip 与块坐标

- 一个 mip 的块数是两个方向的块数之积，每个方向向上取整。例如 300×200 的 32 位 mip 是 3×2 = 6 块。
- 像素坐标除以块尺寸得到块坐标；`PixelRectForTile` 给出一个块覆盖的像素矩形，并把右缘、下缘裁到 mip 尺寸。右缘不满一块的行距仍是整块宽，见下面的线性 CPU 布局。
- 子资源号按 D3D 的次序（`subresource = mip + 数组切片号 × mip 级数`）。整份资源的块按切片、再按 mip、再按块内 x 先 y 后排列。

## 打包 mip

Tier 1 只保证从最细的 mip 起、两个方向都是块尺寸整数倍的 mip 用标准块形状。第一个有任何一维不是块尺寸整数倍的 mip，与它之后更粗的所有 mip，一起打包；这些 mip 的块不按标准形状，打包部分整体映射，必须全部映射或全部不映射 [规格 5.9.7.1.1]。

- 打包按数组切片各算一份；有打包 mip 时数组大小不能大于 1，立方纹理的 6 个面同样受限。
- 打包部分的块数 N 由打包 mip 在 GPU 上连续的一段地址取整：建资源时的实际布局字节数向上取整到 64 KiB。`PackedTileCount` 只做这个取整，字节数由建资源时的 panfrost 布局给出。
- 打包部分从 64 KiB 对齐的地址开始连续映射。每个块仍可映到平铺池里任意不相邻的位置。
- `pfnGetMipPacking` 回答每切片的打包 mip 个数与打包块数 `[SDK: um/d3d10umddi.h:5014-5019]`；`GetResourceTiling` 把这些子资源的 `WidthInTiles`、`HeightInTiles`、`DepthInTiles` 填 0，`StartTileIndexInOverallResource` 填 `D3D11_PACKED_TILE`（0xffffffff），并把 `D3D11_PACKED_MIP_DESC` 的起始块填成该切片标准块的个数 [规格 5.9.3.2]。
- `CopyTiles`、`UpdateTiles` 不能访问打包 mip；给打包 mip 传数据要用通用的 `UpdateSubresource`、`CopySubresource` 或 `GenerateMips` [规格 5.9.3.3、5.9.3.3.1]。

打包 mip 在 CPU 暂存一侧的布局是本驱动自定的：按 mip 由细到粗逐级紧密相连，每级行距按该 mip 自身宽度（BC 按 4×4 块），采样按采样号交错。GPU 一侧的像素布局仍由 panfrost 的 U 形交错给出，两者不是一回事；上传与回读经暂存副本，逐块移动。

## 线性 CPU 布局

`CopyTiles`、`UpdateTiles` 与普通的上传路径用一份与实现无关的线性布局 [规格 5.9.3.3]：

- 每个块在缓冲里占满 64 KiB，块按 x 先、y 后的次序紧密排列。
- 块内按行主序，行距是整块宽度的字节数，不是 mip 宽度的字节数。右缘不满一块时，每行之间留下空洞。
- 多重采样按采样号交错：一个像素的所有采样在前，才轮到下一个像素。
- BC 格式的寻址单位是 4×4 像素块，一行是整块宽度除以 4 个块。
- 小于一个块的 mip 在 CPU 线性布局里不彼此打包，各自至少占一个块；本驱动对这类 mip 走打包路径，因此 `CopyTiles` 不会访问它们。

## Mali 的布局与地址段

平铺资源固定用 Mali 的 16×16 U 形交错，`row_align_B` 为 4096，数组步长按 64 KiB 对齐，不用 AFBC 与 CRC。一个 D3D 的 64 KiB 块在地址上不是一段连续内存，而是若干段：

| 格式 | 每行微块的字节数 × 行数 |
|---|---|
| 8 位 | 4 KiB × 16 |
| 32 位 | 8 KiB × 8 |
| 64 位 | 16 KiB × 4 |
| BC1 | 4 KiB × 16 |

标准块形状的段长都是 4 KiB 的整数倍；8 位格式 4 采样是不支持组合，按布局写出 2 KiB 段（见下面），段内按行映射即可保证"块内布局与映射位置无关"。打包 mip 的部分是连续的一段。

一个标准块在资源里的地址段按下面的口径算，偏移都相对整份资源的起点。层距、级起点与行距取自 panfrost 实际排出的布局（建立后经 `resource_get_param` 取得，`Tiled.cpp` 的 `TiledQueryImageLayout`），前端不复写 panfrost 的布局公式：

| 项 | 口径 |
|---|---|
| 切片起点 | 数组切片号 × `PIPE_RESOURCE_PARAM_LAYER_STRIDE` |
| mip 起点 | 切片起点 + 第 0 层该级的 `PIPE_RESOURCE_PARAM_OFFSET` |
| 行距 | 该级的 `PIPE_RESOURCE_PARAM_STRIDE` × 微块高（非压缩 16 行像素，BC 4 行块） |
| 采样平面 | 4 个采样时每个采样平面再加采样号 × 采样平面步长。gallium 的接口没有这一项，取 panfrost 的私有查询 `panfrost_resource_gpu_va_sample_stride` |
| 块在行内 | 块列号 × 块覆盖的微块列数 × 微块字节数 |
| 段 | 每个微块行一段：起点是 mip 起点 + 采样平面 + 微块行号 × 行距 + 块在行内的偏移，段长是块覆盖的微块列数 × 微块字节数 |

块号空间在建立之后按 panfrost 的实际布局定：打包块数取第一个打包 mip 的起点到最后一级末尾的字节数，向上取整到 64 KiB（`TileLayout.h` 的 `PackedBytesFromImageLayout`）；随后 `CheckTiledImageLayout` 逐级核对实际布局与块号空间，不一致时拒绝建立（核对项见 [平铺资源的 GPU 地址更新](../tile-gpuva/design.md) 的"块到地址段"）。前端不按公式估布局字节数。

例如 32 位的 512×512 mip 行距是 32 KiB，一个 128×128 的块是 8 段 8 KiB；8 位的 256×256 mip 行距是 4 KiB，一个 256×256 的块是 16 段 4 KiB；64 位的 128×64 mip 行距是 16 KiB，一个块是 4 段 16 KiB；BC1 的 512×256 mip 行距是 4 KiB，一个块是 16 段 4 KiB。

段长之和与地址跨度（布局占用）是两回事。受支持组合的一个资源块，段长之和是 64 KiB，与平铺池的一个块对应；地址跨度按 mip 的行距与采样平面算，块宽小于 mip 行宽时，块的行分段之间由同一行内的其它块填上，整级布局仍是 64 KiB 的整数倍。8 位格式 4 个采样是 32 段 × 2 KiB = 64 KiB 的段长和，段长不是 4 KiB 的整数倍，块的段不落在整页上；该组合按不支持拒绝，见本节末段。

打包部分的起点是第一个打包 mip 的实际起点。标准 mip 每块恰好 64 KiB，打包段起点是 64 KiB 的整数倍（建立时核对）；打包部分从这里连续排下去，每个打包块是一段 64 KiB 的线性地址。平铺缓冲没有 U 形布局，每个块就是一段 64 KiB 的线性地址。映射表按资源块号记"哪一块映到平铺池的哪一块"，地址段由本节的纯函数给出，页表更新由 [平铺资源的 GPU 地址更新](../tile-gpuva/README.md) 负责。

GPU 地址按 4 KiB 页映射，块的每一段都要是整页：段长 = 块覆盖的微块列数 × 微块字节数，同一微块行里第 x 个块的段从 x × 段长开始；段长是 4096 的整数倍时块的每一段才落在整页上（`TileLayout.h` 的 `TileBlockFitsPoolBlock`）。8 位格式的 4 个采样不在支持组合内：一个 D3D 块是 128×128 像素 × 4 个采样，段长是 8 个微块 × 256 字节 = 2 KiB，建立路径与采样数查询都按不支持拒绝。其余标准块形状（含 32、64、16 位的 4 个采样与 BC）的段长是 4～16 KiB。按资源预留的段长由 panfrost 按自己的布局定（布局字节数向上取整到 64 KiB），不按"块数 × 64 KiB"。

## 平铺池与平铺资源的建立

`Resource.cpp` 的 `CreateResource11WithTextureLayout` 在 `MiscFlags` 带 `MISC_TILED`（0x4000）或 `MISC_TILE_POOL`（0x8000）时转 `CreateTiledOrPoolResource`，不走普通资源、默认资源与杂项位检查。判定分两层：

- 对象级：`UmdPolicy.h` 的 `TiledResourceVerdictFor`、`TilePoolVerdictFor` 与 `TilePoolResizeVerdictFor` 判维度、用法、杂项位、绑定位、采样数、初始数据、池大小与池调整大小的对齐和上限。
- 布局级：建立之前 `TileLayout.h` 的 `CheckTexture2DTilingShape` 判格式、块形状、地址段是否整页、mip 级数、数组大小与打包 mip 配数组；建立之后 `Tiled.cpp` 的 `TiledResourceFinishCreate` 按实际布局算块号空间（`TiledTextureLayoutFor` → `DescribeTexture2DTiling`）。`pfnGetMipPacking` 只对建好的资源调用，`CalcPrivateResourceSize` 不需要块数：块数不必在建立之前定下。

平铺池是普通缓冲资源：`PIPE_BUFFER`、`R8_UINT`、`width0` 是字节数、无绑定、`DEFAULT`。建池时按初始大小建一块分配；0 字节的池合法，没有分配，等第一次增长才建。池的可用大小记在 `Resource::tile_pool_bytes`，池状态（`Tiled.cpp` 的 `TiledPoolState`）记分配表、每段的池内起点与块数、分配身份与引用计数。

## 平铺池的增长、缩小与引用计数

池在运行时可增长与缩小，分配对应用不可见 [规格 5.9.2.2.2、5.9.3.4]：

- 增长时先看现有段（含缩小时留下、仍有映射引用的段）是否已经覆盖到新大小：覆盖到的部分直接复用，不新建分配；不够的部分新建一块分配，接在最后一段之后。已有映射不动。
- 缩小只把可用大小降下来，新的映射不能落在新大小之外；已经落在新大小之外的映射仍然有效。整段都在新大小之外、且引用计数为 0 的分配放掉；仍有映射引用的段保留。
- 再增长时先复用还在的段，再按需要新建分配。
- 每段分配有一个引用计数：还有多少条映射指向它。改映射表成功后按旧表与新表调整（换池时旧表整张减、新表逐块加；同一个池只调整本次涉及的块），资源销毁时按它的映射表减一遍。引用计数降到 0 且整段在可用大小之外的分配在下一次调整时放掉。
- 建池时的那块分配由 `Resource::resource` 持有；它被放掉时把该字段清空，`DestroyResource` 随后对 NULL 做 unref 是空操作。增长时新加的分配由池状态自己放。

池的让出与收回按全部分配处理，平铺资源本身不让出，做法见 [平铺资源的 GPU 地址更新](../tile-gpuva/design.md) 的"让出与收回"。

平铺纹理走 panfrost 的私有入口：模板的格式、目标、尺寸、mip 级数、数组大小、采样数与绑定从 DDI 结构转成 gallium 的形式；`TiledCreateTextureResource` 把固定的 `row_align_B = 4096`、`array_align_B = 64 KiB` 传给 `panfrost_resource_create_gpu_va`，预留段长由 panfrost 按排出的布局定（`panfrost_wddm_tile_reservation_size` 回给前端）。成功后 `Resource` 记 `tiled`、`tiled_gpu_va`，`TiledResourceFinishCreate` 再记 `tiled_total_tiles`、`tiled_packed_mips`、`tiled_packed_tiles`。

平铺缓冲（`BUFFER` + `TILED`）按线性布局建立：一个 64 KiB 块是一段连续地址，没有 U 形交错、`row_align_B` 与数组步长。`TiledCreateBufferResource` 调同一个私有入口，入口按 `PIPE_BUFFER` 走线性布局，预留段长是字节数向上取整到 64 KiB（即块数 × 64 KiB）。成功后 `Resource` 除上面几个字段外还记 `tiled_buffer`，`buffer` 置真。`pfnGetMipPacking` 由 `Tiled.cpp` 的 `TiledGetMipPacking` 回答；平铺资源的 1 与 4 采样质量档由 `Device.cpp` 的 `CheckTiledMultisampleQualityLevels` 回答。

## 平铺数据的拷贝与更新

`CopyTiles`、`UpdateTiles` 经 CPU 做，按 64 KiB 块处理 [规格 5.9.3.3]：

- 线性缓冲一侧用 `buffer_map`。`CopyTiles` 的 `BufferStartOffsetInBytes` 必须是 64 KiB 的整数倍，块数不能越出缓冲。
- 平铺缓冲一侧直接映射平铺池的块：平铺缓冲的块在池里是线性布局，CPU 映射池分配的那一块即可读写。
- 平铺纹理一侧走 panfrost 的暂存拷贝路径：`panfrost_ptr_map` 对只有 GPU 地址的纹理一律建线性暂存资源，读时 blit 到暂存、写时在 unmap 时 blit 回纹理。规范的 CPU 线性布局按整块宽度的行距、多重采样按采样号交错；暂存资源是线性布局、多重采样按采样平面分开，两侧逐行（多重采样时逐像素）换算。
- 映射表判定 NULL：读 NULL 块得 0，写 NULL 块丢弃。`CopyTiles` 从平铺资源读到线性缓冲时把 NULL 块写成 0；写到平铺资源时跳过。
- `NO_OVERWRITE` 只承诺目的地址没有被尚未完成的 GPU 工作引用，目的侧映射按它决定等不等。源侧仍要同步：`TILED→LINEAR` 的源数据在平铺池的块里，池块不在批次 BO 表里，`panfrost_ptr_map` 的等待等不到写平铺缓冲的批次，这个方向一律先等 GPU 空闲（`panfrost_wddm_tile_wait_idle`）。不带 `NO_OVERWRITE` 时目的侧也先等 GPU 空闲，CPU 读写才看得到完整的旧内容。
- 打包 mip 不能经这两个入口访问 [规格 5.9.3.3]，遇到时拒绝并写原因。

## GPU 地址来自预留

平铺资源在建立时就把整段 GPU 地址向 VidMm 预留，之后所有块只在这段里映射，不再由 VidMm 自动选址：

- 预留用 `pfnReserveGpuVirtualAddressCb`（KMT 传输用 `D3DKMTReserveGpuVirtualAddress`）。`BaseAddress` 传 0 让 VidMm 选址，`ReservationType` 为 NO_ACCESS；回调传输的 `hAdapter` 也传 0，运行时按它为本次调用填内核句柄 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_reservegpuvirtualaddresscb]。段的长度是 panfrost 布局字节数向上取整到 64 KiB。
- 一段只属一个资源，不跨资源；起点按 64 KiB 对齐（开发板上预留起点要 64 KiB 对齐，4 KiB 对齐回 `0xC000000D`）。
- 资源有一个"身份分配"：一块不建 CPU 映射的 WDDM 分配，只承载这段地址。资源本身没有普通 BO（`panfrost_resource` 的 `bo` 为 NULL、`gpu_va_only` 为真），不在批次的 BO 表里；它不进 BO 缓存、不走让出与收回钩子，也不能 CPU 映射。资源建立时用一次重复映射把整个预留段映到 64 KiB 的占位分配（开发板实测：`kmtsmoke -UpdateVa` 的 `updva_repeat` 把 64 KiB 分配重复映到 512 KiB 地址，CS 对第 5 个 64 KiB 的写落回同一分配，分配首字由 `0x77` 变为 `0x78`、状态字为 0），未映射的块因此可访问、不产生页错误。销毁时先等空闲（提交、上下文栅栏、VM 时间线、分页队列），再放资源：先销毁分配，最后按预留起点整段 `Free`（段里漏下的映射一起放掉）。等待的次序见 [平铺资源的 GPU 地址更新](../tile-gpuva/design.md) 的"销毁时等空闲"。
- 布局固定为 16×16 U 形交错，`row_align_B` 为 4096，数组步长按 64 KiB 对齐，不用 AFBC 与 CRC。前端用 `TileLayout.h` 算整条 mip 链的 U 形布局字节数、向上取整到 64 KiB 后传给私有入口；panfrost 自己的布局向上取整到 64 KiB 不得超过这个数。

### 绘制与批次怎样看待只有 GPU 地址的资源

平铺资源可以建着色器资源视图、无序访问视图与渲染目标，也可以作存储缓冲绑定。panfrost 的发射路径与批次跟踪按两条规则处理它，判定是 `src/gallium/drivers/panfrost/pan_gpu_va_only.h` 的纯函数：

- 描述符的地址一律取 `plane.base`，不取 `bo->ptr.gpu`。平铺资源的 `plane.base` 是预留段的起点；普通资源的 `plane.base` 与 `bo->ptr.gpu` 相同（换 BO 时两者一起改），因此两类资源走同一行代码。纹理视图、缓冲视图、存储缓冲描述符与存储缓冲的系统值都按这条取地址。建视图时的断言改为 `pan_rsrc_view_address_ok`：有普通 BO，或只有 GPU 地址且段起点非 0。
- 批次的 BO 表里查不到它，`panfrost_batch_uses_resource` 按"每个批次都可能用到"回真（`pan_batch_may_use_rsrc`）：写它之前先提交其它批次，按资源刷新时提交全部批次。多提交几次只影响性能，不影响结果。写它的批次仍记在按资源索引的写者表里，读它之前仍然先提交写者。
- 块所在的平铺池分配与占位分配同样不在批次表里；CPU 读写平铺缓冲之前等 GPU 空闲，见上文"平铺数据的拷贝与更新"。

## 实现位置

| 内容 | 文件与函数 |
|---|---|
| 块形状、格式分类与采样数限制 | `src/gallium/frontends/d3d10umd/common/TileLayout.h` 的 `TileShapeFor`、`TileFormatForDxgi`、`TileFormatCompressed`、`TileFormatBitsPerPixel` |
| mip 尺寸、块数、块坐标与边缘矩形 | 同文件的 `MipDimension`、`MipLevelsFor`、`TileCountForMip`、`TileCoordForPixel`、`PixelRectForTile` |
| 打包 mip 的起点、打包块数与整份资源块序 | 同文件的 `FirstPackedMip`、`PackedBytesFromImageLayout`、`PackedTileCount`、`CheckTexture2DTilingShape`、`DescribeTexture2DTiling`、`SubresourceTilingFor` |
| 缓冲块数 | 同文件的 `BufferTileCount` |
| 线性 CPU 布局 | 同文件的 `LinearRowPitch`、`LinearTileOffset`、`LinearBlockOffsetInTile`、`LinearSubresourceBytes` |
| panfrost 实际布局的换算与核对 | 同文件的 `UinterleavedMicrotileFor`、`TiledMipLayoutFromParams`、`CheckTiledImageLayout`、`TileBlockFitsPoolBlock`；取值在 `Tiled.cpp` 的 `TiledQueryImageLayout` |
| 块到 GPU 地址段 | 同文件的 `TileAddressSegmentsForTextureTile`、`TileAddressSegmentsForBuffer`、`TileAddressSegmentsForPackedTile` |
| 板上格式族 | 同文件的 `TiledFormatPresentOnGpu`（v10 与 v12 的纹理特性位编号） |
| 单元测试 | `src/gallium/frontends/d3d10umd/common/TileLayout_test.cpp`，注册在 `src/panfrost/lib/kmod/meson.build` |
| 按资源预留 GPU 地址、建身份分配 | `src/panfrost/lib/kmod/pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_alloc_gpu_va` |
| 只有 GPU 地址的 panfrost BO | `src/gallium/drivers/panfrost/pan_bo_wddm.c` 的 `panfrost_bo_create_gpu_va` |
| 视图地址与批次跟踪的两条判定 | `src/gallium/drivers/panfrost/pan_gpu_va_only.h`；调用方是 `pan_cmdstream.c` 的 `panfrost_create_sampler_view_bo`、`panfrost_emit_ssbos`、`panfrost_upload_ssbo_sysval` 与 `pan_job.c` 的 `panfrost_batch_uses_resource`；单测 `pan_gpu_va_only_test.c` |
| 平铺资源的私有入口（固定布局、自定预留段长） | `src/gallium/drivers/panfrost/pan_resource_wddm.c` 的 `panfrost_resource_create_gpu_va`（纹理走 U 形布局，缓冲走线性布局）与采样平面步长的查询 `panfrost_resource_gpu_va_sample_stride` |
| 平铺池与平铺资源的建资源入口 | `src/gallium/frontends/d3d10umd/Resource.cpp` 的 `CreateTiledOrPoolResource` |
| 平铺纹理的块号空间 | `src/gallium/frontends/d3d10umd/d3d11/Tiled.cpp` 的 `TiledTextureLayoutFor` |
| 预留段长 | panfrost 按自己的布局定，`Tiled.cpp` 经 `panfrost_wddm_tile_reservation_size` 取回 |
| 平铺缓冲的块数与一维块号空间 | 同文件的 `TiledBufferLayoutFor` |
| 调 panfrost 私有入口 | 同文件的 `TiledCreateTextureResource`、`TiledCreateBufferResource` |
| `pfnCopyTiles`、`pfnUpdateTiles` | 同文件的 `TiledCopyTiles`、`TiledUpdateTiles`；`Resource.h` 的声明 |
| `pfnGetMipPacking` | 同文件的 `TiledGetMipPacking`；`Resource.h` 的声明 |
| 平铺资源的多重采样质量档 | `src/gallium/frontends/d3d10umd/Device.cpp` 的 `CheckTiledMultisampleQualityLevels` |
| `FORMAT_SUPPORT_TILED` 的判据 | `UmdPolicy.h` 的 `TiledFormatSupportBit`；`Device.cpp` 的 `CheckFormatSupportCaps` |
| 类型 136 的 Tier 1 应答 | `UmdPolicy.h` 的 `D3D11CapsAnswer`；`Adapter.cpp` 的 `GetCaps` |
| 参数限制的纯函数与单测 | `UmdPolicy.h` 的 `TiledResourceVerdictFor`、`TilePoolVerdictFor`；`UmdPolicyCaps_test.cpp` 第 42 节 |

## 已知限制

- 池的可用字节数记在 `Resource::tile_pool_bytes`（`UINT`）里，`ResizeTilePool` 的新大小不能超过 4 GiB − 1；更大的池按参数无效拒绝并写原因。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 平铺池的增长、缩小与再增长、分配的引用计数 | 本文的"平铺池的增长、缩小与引用计数"；入口在 `D11-OPT-TMAP` |
| 平铺数据的拷贝与更新（`CopyTiles`、`UpdateTiles`） | 本文的"平铺数据的拷贝与更新"；入口在 `D11-OPT-TMAP` |
| 平铺池的让出与收回 | [平铺资源的 GPU 地址更新](../tile-gpuva/README.md)（`D11-OPT-TGVA`） |
| `UpdateTileMappings` 的解析与映射表 | [平铺资源的映射更新](../tile-mapping/README.md)（`D11-OPT-TMAP`） |
| 块到页表的更新与次序 | [平铺资源的 GPU 地址更新](../tile-gpuva/README.md)（`D11-OPT-TGVA`；地址段由本文给出） |

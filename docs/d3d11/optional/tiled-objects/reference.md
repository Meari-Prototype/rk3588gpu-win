# 平铺池与平铺资源 › 接口

本文件写平铺池与平铺资源在用户态驱动侧的接口、`Resource` 上记的字段、参数限制的拒绝表、块到 GPU 地址段的纯函数，以及 `pfnGetMipPacking` 与平铺资源的多重采样查询。

## DDI 入口

| 入口 | 接法 |
|---|---|
| `pfnCreateResource`（1.3 起） | 11.x 与 2.0 起的表都走 `Resource.cpp` 的 `CreateResource11WithTextureLayout`。`MiscFlags` 带 `MISC_TILED`（0x4000）或 `MISC_TILE_POOL`（0x8000）时转 `CreateTiledOrPoolResource`，不再走普通资源、默认资源与杂项位检查。 |
| `pfnGetMipPacking`（1.3 起） | `DeviceFuncsWddm.cpp` 的 `GetMipPackingWddm1_3` → `Resource.h` 声明的 `TiledGetMipPacking`（实现在 `Tiled.cpp`）。每切片的打包 mip 个数与打包块数从 `Resource` 上取。 |
| `pfnCheckMultisampleQualityLevels`（1.3 起） | `Flags` 带 `D3DWDDM1_3DDI_CHECK_MULTISAMPLE_QUALITY_LEVELS_TILED_RESOURCE`（0x1）时转 `Device.cpp` 的 `CheckTiledMultisampleQualityLevels`；`Flags` 为 0 时转原来的 `CheckMultisampleQualityLevels`；其它位写原因后回 0 档。 |

`pfnUpdateTileMappings` 已接上：解析与映射表在 `TileMapping.h`，资源块号到段在 `TileMapping.h` 的 `ResourceTileAddressSegments`（它调 `TileLayout.h`），页表更新在 `pan_context.c`，接法与日志见 [平铺资源的 GPU 地址更新](../tile-gpuva/reference.md)。`pfnCopyTileMappings`、`pfnResizeTilePool`、`pfnCopyTiles`、`pfnUpdateTiles` 与 `pfnTiledResourceBarrier` 也已接上（`Tiled.cpp` 的 `TiledCopyTileMappings`、`TiledResizeTilePool`、`TiledCopyTiles`、`TiledUpdateTiles`、`TiledResourceBarrier`）。

## 内部函数

| 函数 | 文件 | 用途 |
|---|---|---|
| `CreateTiledOrPoolResource` | `Resource.cpp` | 平铺池与平铺资源的建资源入口：参数判定、日志、建缓冲或调 panfrost 的私有入口、填 `Resource`。 |
| `TiledTextureLayoutFor` | `Tiled.cpp` | 平铺纹理的块号空间：格式分类、块形状、打包 mip 的块数（打包字节数取自 panfrost 建立后的实际布局）、整份资源的块数。预留段长由 panfrost 定，经 `panfrost_wddm_tile_reservation_size` 取回。 |
| `TiledBufferLayoutFor` | `Tiled.cpp` | 平铺缓冲的块数与一维块号空间（块数按字节向上取整到 64 KiB）。 |
| `TiledCreateTextureResource` | `Tiled.cpp` | 调 panfrost 的 `panfrost_resource_create_gpu_va`，把固定 U 形布局落进按资源预留的段。 |
| `TiledCreateBufferResource` | `Tiled.cpp` | 调同一个私有入口建平铺缓冲，按线性布局落进预留段。 |
| `TiledCopyTiles`、`TiledUpdateTiles` | `Tiled.cpp` | `pfnCopyTiles`、`pfnUpdateTiles` 的实现：区域解析、NULL 判定、线性缓冲与平铺资源之间的 64 KiB 块拷贝。 |
| `TiledGetMipPacking` | `Tiled.cpp` | `pfnGetMipPacking` 的实现。 |
| `CheckTiledMultisampleQualityLevels` | `Device.cpp` | 平铺资源 1 与 4 个采样的质量档回答。 |
| `TiledResourceVerdictFor`、`TilePoolVerdictFor`、`TilePoolResizeVerdictFor` | `UmdPolicy.h` | 对象级参数限制与池调整大小的纯函数（单测第 42 节）。 |
| `TileFormatForDxgi` | `TileLayout.h` | DXGI 格式号 → 平铺格式档（单测第 13 节）。 |
| `CheckTexture2DTilingShape`、`PackedBytesFromImageLayout` | `TileLayout.h` | 建立之前的形状判定；建立之后按实际布局算打包段字节数（单测第 26 节）。 |
| `TiledMipLayoutFromParams`、`CheckTiledImageLayout`、`TiledLayoutFailureText` | `TileLayout.h` | `resource_get_param` 的 OFFSET、STRIDE 与 panfrost 给的采样平面步长换算成 `TiledImageLayout`；建立时逐级核对实际布局与块号空间（单测第 26、27 节）。 |
| `TiledQueryImageLayout` | `Tiled.cpp` | 经 `resource_get_param` 逐级取第 0 层的 OFFSET、STRIDE 与一次 LAYER_STRIDE。 |
| `TileAddressSegmentsForTextureTile`、`TileAddressSegmentsForBuffer`、`TileAddressSegmentsForPackedTile` | `TileLayout.h` | 块到 GPU 地址段，纹理按 `TiledImageLayout` 分段（单测第 17～24 节，期望值由 `TileLayoutModel_test.h` 的模型给出）。 |

## 块到 GPU 地址段

`TileAddressSegmentsForTextureTile`、`TileAddressSegmentsForBuffer` 与 `TileAddressSegmentsForPackedTile` 各填一个 `TileAddressSegments`：段数加最多 32 个 `TileAddressSegment`（相对整份资源起点的字节偏移与长度）。三个入口都不建映射表，也不写页表。

| 入口 | 收的块 | 段 |
|---|---|---|
| `TileAddressSegmentsForTextureTile` | 二维纹理、标准块形状的 mip，按数组切片号、mip 号与块坐标 | 每个微块行一段，4 个采样时先按采样平面分开；段长是块覆盖的微块列数 × 微块字节数 |
| `TileAddressSegmentsForBuffer` | 平铺缓冲的第几个块 | 一段 64 KiB 的线性地址 |
| `TileAddressSegmentsForPackedTile` | 打包部分的第几个块 | 一段 64 KiB，从 64 KiB 对齐的打包段起点连续排 |

- 段内按行映射，块内的字节布局与它映射到平铺池的哪一块无关。标准块形状的段长都是 4 KiB 的整数倍（32 位 8 KiB、8 位 4 KiB、64 位与 128 位 16 KiB、BC 4 KiB）；8 位格式 4 采样是不支持组合，按布局写出 2 KiB 段（不是整 4 KiB 页），这个组合仍按不支持拒绝。
- 三个入口都是纯布局函数，可为不支持的组合按布局写出（8 位格式 4 个采样即如此）；是否收下由建立路径与采样数查询决定，入口不重复 `TileBlockFitsPoolBlock` 的判定。
- 段起点由切片起点、mip 起点、采样平面、微块行号、行距与块在行内的偏移相加得出；层距、级起点与行距取自 `TiledImageLayout`，口径见 [设计](design.md) 的"Mali 的布局与地址段"一节。
- `TiledImageLayout` 的级数、层数或采样数与入口参数不同时返回 `TILE_ADDRESS_REJECT_LAYOUT`。
- 返回 `TILE_ADDRESS_REJECT_SHAPE`、`TILE_ADDRESS_REJECT_MIP`、`TILE_ADDRESS_REJECT_PACKED`、`TILE_ADDRESS_REJECT_ARRAY`、`TILE_ADDRESS_REJECT_TILE` 之一时，`count` 回 0，调用方写对象、字段与取值。打包 mip 传进纹理入口回 `TILE_ADDRESS_REJECT_PACKED`，须改调打包入口。

## `Resource` 上的字段

`State.h` 的 `Resource` 增加以下字段（只有平铺池与平铺资源非 0）：

| 字段 | 含义 |
|---|---|
| `tiled` | 平铺资源。为真时没有普通 BO，`resource` 是只有 GPU 地址的 panfrost 资源，`tiled_gpu_va` 是预留段起点。 |
| `tile_pool` | 平铺池。`resource` 是建池时的那块缓冲分配（可能为空），`tile_pool_bytes` 是当前可用字节数。池的其余分配与引用计数在 `Tiled.cpp` 的 `TiledPoolState` 里。 |
| `tiled_buffer` | 平铺缓冲的标记。为真时 `buffer` 也为真，`resource` 是按线性布局建的只有 GPU 地址的缓冲。 |
| `tiled_total_tiles` | 整份资源的 D3D 块数（标准块 + 打包块），也就是 `GetResourceTiling` 的 `pNumTilesForEntireResource`。 |
| `tiled_packed_mips`、`tiled_packed_tiles` | `pfnGetMipPacking` 的两个答案（每切片）。 |
| `cpu_invisible` | 平铺资源恒为真：没有 CPU 映射，映射与拷贝走暂存副本。 |

## 平铺池的分配表

池状态在 `Tiled.cpp`（`Resource::tiled_state` 指向它），不依赖 WDK：

```cpp
struct TiledPoolAllocation {
   struct pipe_resource *resource;
   uint64_t first_tile;   // 池内起始块号
   uint64_t tile_count;
   uint32_t allocation;   // 映射表里记的分配身份
   uint32_t refs;         // 还有多少条映射指向它
   bool owned;            // 真 = 增长时新加，由池状态放；假 = 建池时的分配
};

struct TiledPoolState {
   Resource *owner;
   TiledPoolAllocation *allocs;
   uint32_t count;
   uint32_t capacity;
   uint64_t total_tiles;  // 当前可用块数
   uint32_t pool_id;
   uint32_t next_allocation;
};
```

| 函数 | 用途 |
|---|---|
| `TiledPoolStateFor(pool)` | 第一次用到池时建状态，登记建池时的那块分配。 |
| `TiledPoolBuildSegments(state, segments, capacity, pool)` | 把分配表拷成 `TileMapping.h` 的段表。 |
| `TiledResizeTilePool(hDevice, hTilePool, NewSizeInBytes)` | `pfnResizeTilePool` 的实现：增长、缩小、再增长。 |
| `TiledPoolReleaseUnused(state)` | 放掉整段在可用大小之外、且引用计数为 0 的分配。 |
| `TiledPoolOffer(pipe, pool, priority)`、`TiledPoolReclaim(pool)` | 池的让出与收回，按全部分配处理。 |
| `TiledPoolAllocationCount(pool)` | 池的分配块数，只进日志。 |

## 平铺资源的参数限制

判定次序：维度、用法、杂项位、绑定位、采样数、初始数据，然后格式与块形状、mip 级数、数组大小、打包 mip。一个请求命中几条时，日志写排在前面的那条。

| 项 | 收下的取值 | 拒绝的取值 |
|---|---|---|
| 维度 | `TEXTURE2D`、`TEXTURECUBE`、`BUFFER` | `TEXTURE1D`、`TEXTURE3D`、表外值 |
| 用法 | `D3D11_USAGE_DEFAULT` | `IMMUTABLE`、`DYNAMIC`、`STAGING` |
| 杂项位 | `TILED`、`GENERATE_MIPS`、`TEXTURECUBE`、`DRAWINDIRECT_ARGS`、`BUFFER_ALLOW_RAW_VIEWS`、`BUFFER_STRUCTURED`、`RESOURCE_CLAMP` | `SHARED`、`DISCARD_ON_PRESENT`、`SHARED_KEYEDMUTEX`、`GDI_COMPATIBLE`、`REMOTE`、受保护内容、`CROSS_ADAPTER`、`TILE_POOL` 等，以及缺 `TILED` 位 |
| 绑定位 | SRV、RTV、DSV、UAV | 顶点、索引、常量、流输出、`PRESENT`、解码、视频编码、捕获 |
| 采样数 | 1、4 | 0、2、3、8、16 等 |
| 初始数据 | 无 | 带 `pInitialDataUP` |
| 格式 | 8、16、32、64、128 位与 BC1～BC7，不含模板 | 96 位（R32G32B32 一族）、视频、R1_UNORM（1 位）、表外格式、含模板的格式 |
| 4 个采样的格式 | 除 8 位、128 位与 BC 之外的格式 | 8 位、128 位、BC |
| mip 级数 | 1 到尺寸允许的链长 | 0、超过链长 |
| 数组大小 | 大于 0 | 0；有打包 mip 时大于 1 |

`R8G8_B8G8_UNORM`、`G8R8_G8B8_UNORM`（DXGI 格式 68、69）把两个像素打包在一个 32 位字里，不是 16 位可平铺格式：映射到 `TileFormat` 时归到视频档，按表外拒绝。`B4G4R4A4_UNORM`（115）是 16 位格式，收下。

## 平铺池的参数限制

| 项 | 收下的取值 | 拒绝的取值 |
|---|---|---|
| 维度 | `BUFFER` | 其它 |
| 用法 | `DEFAULT` | 其它 |
| 杂项位 | `TILE_POOL` | 缺这一位、`TILED` 与别的位；带共享位按"共享池未实现"拒 |
| 绑定位 | 0 | 任一位 |
| 大小 | 64 KiB 的整数倍，0 合法（没有分配） | 其它 |

## 拒绝的日志与返回码

建资源的两个入口都经 `pfnSetErrorCb` 回 `E_OUTOFMEMORY`（运行时把别的码当致命错误）。同一原因只写第一次，之后按采样口径计数。行格式：

```
CreateTiledResource #<n>: REJECT resource=<hResource> dim=<n> usage=<n> MiscFlags=0x<..> BindFlags=0x<..> fmt=<名字> samples=<n> mip=<n> array=<n> w=<n> h=<n>: <原因>
CreateTilePool #<n>: REJECT resource=<hResource> dim=<n> usage=<n> MiscFlags=0x<..> BindFlags=0x<..> fmt=<名字> samples=<n> mip=<n> array=<n> w=<n> h=<n>: <原因>
```

原因文本由 `TiledCreateVerdictText`、`TilePoolVerdictText`、`TileShapeVerdictText` 给出。panfrost 的私有入口自己还要拒绝目标、采样数、共享位、格式与布局放不下，写 `panfrost: tiled resource refused, ...` 并带上字段与取值；前端随后写一行 `REJECT`，原因里带块数与预留字节数。

平铺缓冲（`BUFFER` + `TILED`）按线性布局建立：块数按字节向上取整到 64 KiB，预留段长是块数 × 64 KiB，`row_align_B` 与数组步长不适用。panfrost 的私有入口按 `PIPE_BUFFER` 走线性布局，排不下时写原因拒绝。

## `pfnCopyTiles` 与 `pfnUpdateTiles`

两个入口都经 CPU 按 64 KiB 块拷贝 [规格 5.9.3.3]。区域用 `TileMapping.h` 的 `PlanRegion` 解析，`bUseBox` 为真时按 x 先、y 后、z 后展开，为假时从起点连续取块；缓冲的盒区域要求 Height 与 Depth 都为 1。打包 mip 不能访问，遇到时拒绝并写原因。

| 入口 | 方向 | 源与目的 |
|---|---|---|
| `pfnCopyTiles` | `LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE`（0x2） | 线性缓冲 → 平铺资源 |
| `pfnCopyTiles` | `SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER`（0x4） | 平铺资源 → 线性缓冲 |
| `pfnUpdateTiles` | 应用内存 → 平铺资源 | `pSourceTileData` 按规范线性块布局紧密排列 |

- `Flags` 只允许 `NO_OVERWRITE`（0x1）与一个方向位；`CopyTiles` 必须恰有一个方向位，`UpdateTiles` 只认 `NO_OVERWRITE` 与 `LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE`（0x2）——方向位按定义等价，代码也接受。
- `CopyTiles` 的 `BufferStartOffsetInBytes` 是 64 KiB 的整数倍，块数不能越出缓冲。
- 线性缓冲一侧用 `buffer_map`；平铺缓冲一侧直接映射平铺池的块；平铺纹理一侧用暂存副本与 blit。
- NULL 块读为 0、写丢弃：从平铺资源读时把 NULL 块写成 0，写到平铺资源时跳过。
- `NO_OVERWRITE` 时目的地址一侧的映射不等；不带时目的侧也先等 GPU 空闲。源侧仍要同步：`TILED→LINEAR` 的源数据在平铺池的块里，池块不在批次 BO 表里，这个方向一律先等 GPU 空闲。
- 拒绝经 `pfnSetErrorCb` 回 `E_OUTOFMEMORY`，日志写对象、字段与取值。行格式：

```
CopyTiles #<n>: REJECT resource=<hResource> field=<字段> value=<取值> limit=<上限>: <原因>
UpdateTiles #<n>: REJECT resource=<hResource> field=<字段> value=<取值> limit=<上限>: <原因>
```

## `pfnGetMipPacking`

- 出参是每个数组切片的打包 mip 个数与打包块数。整份资源都是标准块形状时两个出参都是 0。
- 有打包 mip 时，打包块数 = 打包段在 GPU 上的字节数向上取整到 64 KiB。字节数在建立之后取 panfrost 的实际布局（`PackedBytesFromImageLayout`：第一个打包 mip 的起点到最后一级末尾）。
- 运行时据此填 `D3D11_PACKED_MIP_DESC`：没有打包 mip 时 `StartTileIndexInOverallResource` 回 0（不用内部的 `packed_start_tile`）；有打包 mip 时填该切片的标准块数，回 0 表示整份资源都打包。
- 整份资源都打包（`NumPackedMips` 等于 mip 级数）时，运行时的 `D3D11_TILE_SHAPE` 各字段回 0；每个打包子资源的 `StartTileIndexInOverallResource` 是 `D3D11_PACKED_TILE`（0xffffffff），`WidthInTiles`、`HeightInTiles`、`DepthInTiles` 回 0 [规格 5.9.3.2]。
- 不是平铺资源的调用属于运行时违约：回 0、0 并写一行 `GetMipPacking ... is not a tiled resource`。

## 平铺资源的多重采样查询

`pfnCheckMultisampleQualityLevels` 带 `TILED_RESOURCE` 位时按格式与采样数回答：

| 条件 | 回答 |
|---|---|
| 采样数 1，格式有标准块形状（8/16/32/64/128 位、BC1～BC7，不含模板、96 位、视频、R1） | 1 档 |
| 采样数 4，且格式不是 8 位格式的 4 采样、不是 128 位、不是 BC、不含模板 | 1 档 |
| 其它采样数、表外格式、含模板、128 位配 4 采样、BC 配 4 采样、8 位 4 采样（块的地址段每段 2 KiB，不是整 4 KiB 页）、驱动不认识的格式 | 0 档，并写格式、采样数与原因 |

1 档的含义与 10.1 起的多重采样答案相同：D3D 标准样式（`D3D11_STANDARD_MULTISAMPLE_PATTERN` 与 quality 0）。软件屏不报 Tier 1，运行时不会查询这一项。

## 上报

平铺资源 Tier 1 只在平铺档上报：接口不低于 1.3、报告的最高档到 11_0 及以上（缺省 11_1；与类型 129 的计算位用同一个"11_0 报不报"的判定，见[功能等级上报](../../feature-level/reporting/README.md)）、不是软件屏（`RK_D3D10_SW=1`；PC 上的 `-swdll` 用 `RK_D3D10_FAKE_SCREEN=pan10` 模拟板上硬件时按硬件屏回答）。

| 项 | 口径 |
|---|---|
| 能力类型 136 | `TiledResourcesSupportFlags` 回 `D3DWDDM1_3DDI_TILED_RESOURCES_TIER_1_SUPPORTED`（0x1）；Tier 2 位（0x2）不报。软件屏与 FL 11_0 以下回 0。 |
| `CheckFormatSupport` 的 `FORMAT_SUPPORT_TILED`（0x10000） | 格式在 1 或 4 个采样下有标准块形状、块的地址段是整 4 KiB 页、屏能建这个格式时报。`TileBlockFitsPoolBlock` 已排除模板、96 位、视频、R1 与表外格式；8 位格式的 4 个采样每段 2 KiB，不报。 |
| `ClearViewAlsoSupportsDepthOnlyFormats` | 不由驱动填写。运行时按类型 136 的回答 `& 1` 推出；报 Tier 1 之后为 1。驱动已按 `viewType` 3 清深度（`OutputMerger.cpp` 的 `ClearView11_1`）。 |

- 类型 136 的应答在 `UmdPolicy.h` 的 `D3D11CapsAnswer`；`FORMAT_SUPPORT_TILED` 的判据在 `UmdPolicy.h` 的 `TiledFormatSupportBit`，`Device.cpp` 的 `CheckFormatSupportCaps` 调用。
- 运行时把类型 136 的回答 `& 6` 映射到 `MinMaxFiltering`：Tier 1 的回答是 0x1，`MinMaxFiltering` 仍为 0。最小与最大值过滤的取舍见 [最小值与最大值过滤](../minmax-filter/README.md)。
- 软件屏不报 Tier 1，运行时不查询平铺资源的采样数，也不把只含深度的 ClearView 送进驱动。

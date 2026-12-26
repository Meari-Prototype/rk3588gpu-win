# 平铺映射与拷贝 › 接口

本文件写 `UpdateTileMappings` 解析的纯逻辑接口：中性结构、函数、映射表字段、范围标志与拒绝原因，以及 `CopyTiles`、`UpdateTiles` 的区域换算与日志。接 DDI 的入口已接上，见"DDI 入口"一节。

## DDI 结构与中性结构

接线时逐字段拷贝，字段名保持 DDI 原名或一一对应：

| DDI | 中性结构 | 字段 |
|---|---|---|
| `D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE` | `RegionCoordinate` | `X` → `x`，`Y` → `y`，`Z` → `z`，`Subresource` → `subresource` |
| `D3DWDDM1_3DDI_TILE_REGION_SIZE` | `RegionSize` | `NumTiles` → `num_tiles`，`BOOL bUseBox` → `use_box`，`Width` → `width`，`UINT16 Height` → `height`，`UINT16 Depth` → `depth` |
| `pRangeFlags` 的元素 | `uint32_t` | `D3DWDDM1_3DDI_TILE_RANGE_NULL` 0x1、`SKIP` 0x2、`REUSE_SINGLE_TILE` 0x4；0 表示连续块 |
| `Flags` | `UpdateTileMappingsArgs::mapping_flags` | `D3DWDDM1_3DDI_TILE_MAPPING_NO_OVERWRITE` 0x1 |

结构定义见 WDK 头 `um/d3d10umddi.h` 的 `D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE`、`D3DWDDM1_3DDI_TILE_REGION_SIZE` 与 `D3DWDDM1_3DDI_TILE_RANGE_FLAG` `[SDK: um/d3d10umddi.h]`。

`UpdateTileMappingsArgs` 的各指针为空表示对应数组为空：

| 字段 | 为空时的含义 |
|---|---|
| `region_starts` | 只有一个区域时起点全 0；多个区域时拒绝。 |
| `region_sizes` | 每个区域一块（DDI 5.9.5.4）；API 层单区域双空时运行时先填好整资源大小。 |
| `range_flags` | 所有范围按连续块（标志 0）。 |
| `range_tile_counts` | 每个范围一块（DDI 5.9.5.4）；只有一个范围时取全部区域的总块数，这是 API 层默认，DDI 不会看到空计数。 |
| `pool_start_offsets` | 只有 NULL、SKIP 或块数为 0 的范围时允许为空。 |
| `pool` | 只有 NULL、SKIP 或块数为 0 的范围时允许为空；否则拒绝。 |

## 函数

都在 `src/gallium/frontends/d3d10umd/d3d11/TileMapping.h`，命名空间 `d3d10umd_tmap`。

| 函数 | 用途 |
|---|---|
| `InitTileMappingTable(table, entries, capacity, tile_count)` | 建立表：记录容量与资源块数，全部清成 NULL，没有池。 |
| `UpdateTileMappings(tiling, table, args, updates, updates_capacity, update_count, failure)` | 解析一次调用并写表。返回 `TileMappingVerdict`；成功时 `*update_count` 是块级结果的条数。 |
| `CopyTileMappings(args, updates, updates_capacity, update_count, failure)` | 解析一次拷贝并写目的表。源与目的区域都校验；换池时清目的表；打包段整体映射。 |
| `CheckPackedArea(tiling, table, clearing, updates, update_count, failure)` | 打包段整体映射的检查；`CopyTileMappings` 在写表前调用。 |
| `PlanTilePoolResize(segments, count, current_total, new_total, next_allocation)` | 池调整的纯计划：复用多少块、是否新建分配、缩小时能释放几段。 |
| `TilePoolAllocationRefs(table, allocation)` | 一张表里指向某次分配的映射条数。 |
| `PoolTileForOffset(pool, pool_tile, mapping)` | 池内块号 →（分配，分配内块号）。越界或落洞返回 false。 |
| `ResolveRegionSize(tiling, region_count, index)` | 大小为空的区域展开成一块。 |
| `PlanRegion(tiling, coord, size, plan, failure)` | 校验一个区域并计算块号范围。 |
| `MipTileCount`、`MipStartTile`、`MipTileExtentFor` | 标准 mip 的块数（打包 mip 回 0）、切片内起始块号、块尺寸。 |
| `RangeTileCount(args, index, region_tiles)` | 一个范围的块数（计数为空时每个范围一块）。 |

`UpdateTileMappings` 成功时不改调用方的区域与范围数组；拒绝时不改映射表。

## 映射表

```cpp
struct TileMapping {
   uint32_t allocation;   // 池里这次分配的身份
   uint32_t tile_index;   // 分配内块号，不是池内块号
   bool mapped;           // 假 = NULL 映射
};

struct TileMappingTable {
   TileMapping *entries;  // 按资源块号索引
   uint64_t capacity;     // entries 的条数，必须不小于资源块数
   uint64_t tile_count;   // 资源块数，必须与 TextureTiling::total_tiles 相等
   bool has_pool;         // 是否已经指定过池
   uint32_t pool_id;      // 当前池身份；0 表示没有
};
```

池的块空间：

```cpp
struct TilePoolSegment {
   uint32_t first_tile;   // 池内起始块号
   uint32_t tile_count;   // 这一段多少块
   uint32_t allocation;   // 这次分配的身份
   uint32_t refs;         // 还有多少条映射指向这次分配
};

struct TilePool {
   const TilePoolSegment *segments;
   uint32_t segment_count;
   uint64_t total_tiles;  // 当前可用块数
};
```

`pool_id` 由调用方保证同一个池每次传同一个非 0 值。换了 `pool_id` 就整表清空；池增长时同一个池的 `total_tiles` 与段表可以变大，`pool_id` 不变。

池调整的计划：

```cpp
struct TilePoolResizePlan {
   uint64_t total_tiles;          // 调整后的可用块数
   uint32_t new_allocation;       // 需要新建分配时的身份；0 = 不新建
   uint64_t new_allocation_tiles; // 新分配的块数
   uint64_t append_tile;          // 新分配接在哪一块之后
   uint32_t reused_tiles;         // 增长时复用的块数
   uint32_t freed_segments;       // 缩小时可释放的段数
};
```

`CopyTileMappings` 的参数：

```cpp
struct CopyTileMappingsArgs {
   const TextureTiling *dest_tiling;
   const TextureTiling *source_tiling;
   TileMappingTable *dest_table;
   const TileMappingTable *source_table;
   RegionCoordinate dest_coord;
   RegionCoordinate source_coord;
   RegionSize size;
   uint32_t mapping_flags;
};
```

`failure->region` 在 `CopyTileMappings` 里表示哪一侧：0 是源、1 是目的；与区域数组下标无关。

块级结果：

```cpp
struct TileMappingUpdate {
   uint64_t resource_tile;   // 资源内块号
   TileMapping mapping;      // 新映射
};
```

## 拒绝原因

每条拒绝都带对象、字段与取值。`TileMappingFailure` 的字段：

| 字段 | 含义 |
|---|---|
| `verdict` | 拒绝原因枚举。 |
| `region` | 区域数组下标；与区域无关时为 0xffffffff。 |
| `range` | 范围数组下标；与范围无关时为 0xffffffff。 |
| `subresource` | 区域起点的子资源号，或打包段的第一个打包 mip。 |
| `value` | 触发的取值。 |
| `limit` | 相关的上限或应有的值。 |

| 原因 | 对象 | 字段与取值 |
|---|---|---|
| `TMAP_REJECT_TILING` | 资源 | 布局不成立：`mip_levels` 或 `array_size` 为 0，打包 mip 配数组大于 1。value 是触发值，limit 是合法值 1。 |
| `TMAP_REJECT_TABLE` | 表、输出数组 | `entries` 可以为空；`value` 是现有容量或条数，`limit` 是资源块数或区域总块数。 |
| `TMAP_REJECT_REGIONS` | 区域数组 | 多个区域而 `pTiledResourceRegionStartCoordinates` 为空：`value` 是区域个数，`limit` 是 1。 |
| `TMAP_REJECT_REGION_BOX` | 区域 `region` | `NumTiles`（value）不等于 `Width × Height × Depth`（limit）。 |
| `TMAP_REJECT_REGION_FIT` | 区域 `region`、子资源 `subresource` | `X`、`Y`、`NumTiles` 或子资源号越界（value）与对应的上限（limit）。 |
| `TMAP_REJECT_REGION_PACKED` | 区域 `region`、子资源 `subresource` | 打包 mip 用了盒区域，或 Y/Z 不为 0、X 越出打包段；value/limit 是坐标或打包块数。 |
| `TMAP_REJECT_RANGE_FLAGS` | 范围 `range` | `RangeFlags`（value）不是 0 或三个单标志之一，`limit` 是允许的掩码 0x7。 |
| `TMAP_REJECT_RANGE_ARRAYS` | 范围 `range` | 缺 `pool_start_offsets`：value 是范围标志，limit 是范围个数。 |
| `TMAP_REJECT_RANGE_COUNT` | 范围与区域 | 范围覆盖的块数（value）与区域覆盖的块数（limit）不等。 |
| `TMAP_REJECT_POOL_MISSING` | 范围 `range` | 这段要映射到池（value 是块数）但没有 `hTilePool`。 |
| `TMAP_REJECT_POOL_RANGE` | 范围 `range` | 池内起始块号（value）越界，或连续范围越过池尾（value 是块数、limit 是剩余块数）。 |
| `TMAP_REJECT_PACKED_PARTIAL` | 打包段 `subresource` | 打包段映射了 value 块，合法值是 0 或 limit（打包块数）。 |
| `TMAP_REJECT_MAPPING_FLAGS` | 调用 | `Flags`（value）有 `NO_OVERWRITE`（limit 0x1）以外的位。 |

`TileMappingVerdictText` 给一句英文原因；`TileMappingFailureText` 把对象、字段、取值拼成一行。接 DDI 时每个拒绝写一行，格式：

```
UpdateTileMappings #<n>: REJECT resource=<hResource> pool=<hTilePool> regions=<n> ranges=<n> region=<i> range=<i> subresource=<n> value=<v> limit=<l>: <原因>
```

同一原因只写第一次，之后按采样口径计数。原因是程序输出，用英文。

## `CopyTiles` 与 `UpdateTiles`

两个入口复用 `PlanRegion` 做区域换算，不改变映射表。`Flags` 的取值：

| 入口 | 允许的位 | 方向 |
|---|---|---|
| `CopyTiles` | `NO_OVERWRITE`（0x1）与 `LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE`（0x2）或 `SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER`（0x4）之一 | 线性缓冲 → 平铺资源，或反向 |
| `UpdateTiles` | `NO_OVERWRITE`（0x1）与 `LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE`（0x2）；方向位按定义等价，代码也接受 | 应用内存 → 平铺资源 |

- `CopyTiles` 的 `BufferStartOffsetInBytes` 必须是 64 KiB 的整数倍，`NumTiles` 个块不能越出缓冲。
- 平铺资源必须是平铺资源；`CopyTiles` 的缓冲必须是普通线性缓冲（不是平铺池、不是平铺资源）。
- 打包 mip 不能访问；区域里出现打包块时拒绝。
- NULL 块读为 0、写丢弃。
- 拒绝写一行，格式：

```
CopyTiles #<n>: REJECT resource=<hResource> field=<字段> value=<取值> limit=<上限>: <原因>
UpdateTiles #<n>: REJECT resource=<hResource> field=<字段> value=<取值> limit=<上限>: <原因>
```

## DDI 入口

`Tiled.cpp` 的 `TiledUpdateTileMappings` 是 `pfnUpdateTileMappings` 的实现，做三件事：

- 按资源的格式与尺寸重算布局，取出 `Resource::tiled_state` 上的 `TileMappingTable`；第一次调用时按资源块数建表，资源销毁时释放。
- 把 `hTilePool` 的池段表与 `pool_id` 填进 `TilePool`。池状态里是若干段分配（增长时新加、缩小时留下仍有映射引用的段），池块号换成（分配、分配内块号）由 `PoolTileForOffset` 做，`pool_id` 不变。
- `Flags` 带 `NO_OVERWRITE` 时不先提交待执行批次；不带时按 `D11-OPT-TGVA` 的次序先提交、等监视栅栏后再更新页表。页表更新失败时把映射表恢复成调用前的样子。

`TiledCopyTileMappings` 是 `pfnCopyTileMappings` 的实现：重算源与目的两份布局，调 `CopyTileMappings` 写目的表，再按目的资源生成页表操作。源与目的可以重叠；换池时目的表清空；页表更新失败时恢复目的表。

`TiledResizeTilePool` 是 `pfnResizeTilePool` 的实现：增长时按 `PlanTilePoolResize` 复用现有段、不够时新建一块分配；缩小时只改可用大小并放掉没有引用的段；再增长先复用。

`TiledCopyTiles`、`TiledUpdateTiles` 是 `pfnCopyTiles`、`pfnUpdateTiles` 的实现：按资源类型算布局（缓冲是一维块号空间），用 `PlanRegion` 解析区域，逐块判定映射表与 NULL，再经 CPU 拷贝。平铺缓冲直接映射池块；平铺纹理经 panfrost 的暂存副本与 blit。

块级结果经 `ResourceTileAddressSegments` 换成地址段，再调 `panfrost_wddm_tile_update_va`。一次更新里指向不同池分配的块按分配分组提交。拒绝与失败经 `pfnSetErrorCb` 回 `E_OUTOFMEMORY`，日志写对象、字段与取值。

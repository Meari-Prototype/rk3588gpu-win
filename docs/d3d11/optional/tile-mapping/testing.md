# 平铺映射与拷贝 › 测试

本文件写映射解析与映射表的单测、真实输入与公共自测结果。接 DDI、拷贝与开发板判据见"接 DDI 与开发板"一节。

## 单测

目标 `d3d10umd_tile_mapping`，源是 `src/gallium/frontends/d3d10umd/d3d11/TileMapping_test.cpp`，注册在 `src/panfrost/lib/kmod/meson.build`。只包含 `TileMapping.h`，不依赖 WDK、D3D、gallium 与 meson 的其它目标；只在 x64 host 运行。

| 节 | 覆盖 |
|---|---|
| 1 | 开发板实测的 GPU 号与纹理特性寄存器；BC1～BC7 七个格式族都存在；`R8G8B8A8_UNORM` 归 32 位、不含模板。 |
| 2 | 区域起点与大小为空（单区域）按 DDI 口径是一块；单区域起点非空、大小为空也是一块；多个区域而大小为空时每个区域一块；多个区域而没有起点数组时拒绝；0 区域 0 范围不改表；0 区域而有范围时计数不等。 |
| 3 | `bUseBox` 为真：2×3 区域按 x 先、y 后；尺寸乘积与 `NumTiles` 不等；盒区域越出 mip 右缘；二维纹理 Z 必须为 0。`bUseBox` 为假：同样起点按线性次序，宽高深被忽略。 |
| 4 | 从 mip 0 的最后块起 10 块跨到 mip 1；子资源号越界；块数超过资源剩余；盒区域 Depth 跨两个数组切片；线性区域从切片 0 的最后块跨到切片 1；直接用切片 1 的子资源号。 |
| 5 | 300×200 的 32 位资源整份打包 5 块；两个打包 mip 的子资源号指向同一段；只映射一部分时拒绝且表不改；一次映射整段成功后再把 2 块改成 NULL，拒绝且表保持 5 块；打包 mip 不能用盒区域（含 0 块的盒区域）；X 越界与 Y 不为 0。 |
| 6 | `pRangeFlags` 为空按连续块、单范围且 `pRangeTileCounts` 为空取区域总块数；3 个单块范围而计数为空时每个范围一块；只有 NULL 与 SKIP 时不需要池与偏移数组；范围标志 3、5、6、7、0x80000000、0xffffffff 逐个拒绝；缺偏移数组；缺池；池块号越界与越过池尾；计数不等；映射标志 2 与 0xffffffff。 |
| 7 | 规格 5.9.3.1 的复杂例子原样重放：3 个盒区域共 22 块，8 个范围为连续 3 块、跳过 8 块、NULL 2 块、共享 5 块、四个单块；逐块核对池内块号与跳过后的 NULL。 |
| 8 | 换池时整表清空；同一个池只覆盖本次的块；不指定池只写 NULL 时保留池身份与其它映射；再指定回原池（即使只写 NULL）清空全部。 |
| 9 | 池的洞与两段分配；表容量小于资源块数；`entries` 为空；mip 级数为 0；输出数组容量不足；输出数组为空。拒绝字段逐项核对。 |
| 10 | 未定与越界取值：子资源号 0xffffffff、起点 X 0xffffffff、盒尺寸为 0 而 `NumTiles` 不为 0、0 块线性区域、0 块线性区域但 X 越界。 |
| 14 | `CopyTileMappings`：同一池的线性拷贝；源与目的重叠（结果等同先存临时）；跨 mip 进入打包段；跨数组切片；`bUseBox` 为真按 x 先 y 后；打包段只拷一部分时拒绝且目的表不改；换池时目的表清空；源没有池时目的表清空；非法映射标志；源与目的区域越界（`failure.region` 0/1）；输出数组容量不足。 |
| 15 | 池调整：缩小到 4 释放 2 段；缩小到 2 保留部分在可用范围内的段；只剩一段且仍有引用时缩到 0 不释放；再增长到 8 复用段 1 的前 4 块、不新建分配；再增长到 12 复用 6 块、新建 2 块；引用计数按表统计。 |
| 16 | 屏障计划：先提交待执行批次，再加内存屏障。 |
| 17 | 映射变化的逐块差与池的生存期：整份 16 块映射到池 A 后换池 B 只映射 1 块，16 块都在差里、A 的计数 16 → 0、B 0 → 1；同一池重复写同一映射没有差；不指定池把唯一映射改为 NULL 后调用后映射块数为 0；池释放后新建的池取新身份，解析按换池清空；`before` 为 NULL 与输出容量为 0；开发板 `fl11probe -tile` 的 `tile_mips` 纹理（22 块）换池只映射打包块，22 块都在差里。引用计数失衡：分配号 0 与 0xffffffff、段表为空、减到 0 以下、加到上限，失衡后钉住、不再加减、不能放掉。池存储的生存期：映射清空后销毁池、仍有映射时销毁池、两个资源映射同一池三种次序。接线层的记账（`ApplyTileMappingRefs`、`PlanTilePoolHolder` 与持有者的增减，与 `Tiled.cpp` 调用同一组函数）按换池、全部置 NULL 后销毁池、仍有映射时销毁池再在同址新建池、资源销毁四步逐步核对：每一步后段计数等于 `TilePoolAllocationRefs`，持有者与存储是否结束与规格 5.9.2.7 一致；持有者为 0 时放手、表里的分配不在池里（分配号 0 与 0xffffffff）按失衡计数。 |

缓冲的一维块号空间与 `bUseBox` 的盒/线性两路共用 `PlanRegion`：第 3、4 节覆盖 `bUseBox` 真假、跨 mip 与跨数组；第 6 节覆盖范围标志与计数。`CopyTiles`、`UpdateTiles` 的拷贝路径不经 `PlanTileGpuVa`：目的侧映射按 `NO_OVERWRITE` 决定等不等，`TILED→LINEAR` 方向先调 `panfrost_wddm_tile_wait_idle` 再读源。单测只覆盖区域换算与映射表，拷贝路径本身没有单测覆盖。NULL 块的读写语义由映射表的 NULL 记录与拷贝路径判定。

真实输入：

- 开发板实测的 Mali-G610：GPU 号 `0xa8670005`（架构 10）、纹理特性寄存器 `0xc1ffff9e`。
- 板上会建的形状：`R8G8B8A8_UNORM`（DXGI 28）的 1024×1024、11 级 mip。前 4 级是标准块（64 + 16 + 4 + 1 = 85 块），后 7 级打包成 1 块，整份 86 块。
- 整份打包例子：300×200 的 32 位纹理、1 级 mip，按模型的 `PackedMipBytesFor`（`TileLayoutModel_test.h`）与 `PackedTileCount` 得 5 块。
- 规格 5.9.3.1 的复杂例子：22 块与 8 个范围。

## 公共自测

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\a-x64
```

结果：`Ok: 123  Fail: 0  Skipped: 1`，`d3d10umd_tile_mapping` 是 OK。基线是 119 项（`Ok: 118  Fail: 0  Skipped: 1`），条数没有减少；第 14～16 节新增的检查都在 `d3d10umd_tile_mapping` 里。

日志按运行记录留存。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 尚未上板；开发板判据见"接 DDI 与开发板"一节 |

## 接 DDI 与开发板

`pfnUpdateTileMappings`、`pfnCopyTileMappings`、`pfnResizeTilePool` 与 `pfnTiledResourceBarrier` 已接上，块级结果经块到地址段生成页表更新；本文件的单测仍只覆盖纯逻辑，接 DDI 的路径由 `d3d10umd_tile_mapping` 第 11、14～16 节与探针判。

- `fl11probe -tile` 的 `tile_map_tex2d`、`tile_map_buf`、`tile_caps`、`tile_copy_mappings`、`tile_resize`、`tile_barrier` 会经过这条路径；开发板判据是 `RESULT … fail=0`，平铺用例期间内核日志没有页错误与超时恢复。
- 拒绝行按 [接口](reference.md) 的格式写对象、字段与取值；日志是英文。
- 探针与映射测试都不建窗口。

## 已知限制

- 平铺缓冲按线性布局建立，映射解析对缓冲使用一维块号空间（块宽 64 KiB、高 1）；`CopyTiles`、`UpdateTiles` 的区域换算复用 `PlanRegion`，缓冲的盒区域要求 Height 与 Depth 都为 1。
- 映射到 NULL 的块在 Tier 1 下读写未定义；本驱动在资源建立时用一次重复映射把整个预留段映到 64 KiB 的占位分配，之后把块改成 NULL 时按地址段映回占位块，映射表只记 NULL。
- `CopyTiles`、`UpdateTiles` 已接上，经 CPU 按 64 KiB 块拷贝；`CopyTileMappings`、池的增长与缩小、屏障与让出/收回也已接上。

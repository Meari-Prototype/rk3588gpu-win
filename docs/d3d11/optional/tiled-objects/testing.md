# 平铺池与平铺资源 › 测试

本文件写平铺池与平铺资源的单测、公共自测与开发板探针项，以及块形状与打包 mip 的实测口径。工具与探针都离屏运行，不建窗口。

## 单测

三个既有目标（都在 `src/panfrost/lib/kmod/meson.build` 里注册，只 x64 host）：

| 目标 | 新增内容 |
|---|---|
| `d3d10umd_tile_layout` | 第 13～16 节：DXGI 格式号逐档映射（8/16/32/64/128 位、BC1～BC7、96 位、视频、R1、表外）、映射后的块形状与非法组合；Mali U 形布局的标准块 64 KiB 与打包段字节数；1024×1024 32 位的打包起点与块数；平铺资源采样数查询的支持判定（含 8 位 4 采样按地址段不是整页拒绝）。第 17～24 节：U 形布局的 mip 偏移、数组步长与打包段起点；标准块逐行分段（32 位 8 KiB × 8 行、8 位 4 KiB × 16 行、64 位 16 KiB × 4 行、BC 4 KiB × 16 行），多块 mip 的段长和等于 `UinterleavedSliceBytes`；4 个采样按采样平面（8 位 4 采样是 32 段 × 2 KiB 的段长和、128 KiB 的地址跨度）；形状、mip、打包、数组与块坐标的拒绝及 `TileAddressVerdictText` 的每种判定文本；打包段与标准 mip 的边界；平铺缓冲一段 64 KiB；数组切片、mip 与块坐标的组合；开发板实测的 BC1、BC2 与 `R8G8B8A8_UNORM`。第 25 节：打包尾部逐级的起点与字节数，输入是开发板 `fl11probe -tile` 的 `tile_mips` 纹理（512×512 `R8G8B8A8_UNORM`、10 级，第 3～9 级打包）与 128×128 的 8 级链；每级落在打包段的一个 64 KiB 块内，`GetResourceTiling` 的五个值与预留段长同板上一致。第 17～25 节的期望值不变，块到地址段改由 `TileLayoutModel_test.h` 按 panfrost 的排布规则建出 `TiledImageLayout` 再分段。第 26 节：`resource_get_param` 的 OFFSET、STRIDE 与 panfrost 给的采样平面步长换算（32 位、BC1、打包尾部的 8×8，采样平面步长原样取；STRIDE 为 0、采样平面步长为 0、表外格式回 false），开发板 `tile_mips` 纹理的层距 0x160000，按实际布局得打包 1 块（`PackedBytesFromImageLayout`）；建立之前的形状判定 `CheckTexture2DTilingShape` 的五种结论；`TileBlockFitsPoolBlock` 的整页判定与模型逐格式、逐采样数相同；布局的级数、层数或采样数不符时分段返回 `TILE_ADDRESS_REJECT_LAYOUT`。第 27 节：`CheckTiledImageLayout` 对开发板 `tile_mips`、1024×1024 的 11 级、512×512 的 3 级 6 层、4 采样 128×128 判一致，对级数、起点对齐、行距、采样平面、级间重叠、打包段起止、层距与预留段长各一种不一致逐项拒绝并核对级号。 |
| `d3d10umd_tile_mapping` | 第 5 节另有板上 `tile_mips` 的映射：从块 0 起一个 22 块的线性区域映到池块 0～21；第 11 节另有同一纹理第 20 块（第 2 级，8 段 8 KiB，末段终点是打包段起点）与第 21 块（打包段，一段 64 KiB）的地址段。第 1～10 节：区域与范围空数组的 DDI 口径；`bUseBox` 的盒与线性两路；跨 mip、跨数组切片与打包 mip 的整体映射；范围标志 `NULL`、`SKIP`、`REUSE_SINGLE_TILE` 的合法与非法组合；缺池、池块号越界；换池清表与逐块映射表；池的洞与表容量不足；未定与越界取值。第 14～16 节：`CopyTileMappings` 的源/目的区域、重叠、跨 mip 与数组、打包段、换池、非法标志与容量；池的增长、缩小、再增长与引用计数；屏障计划。 |
| `d3d10umd_umd_policy` | 第 42 节：`TILED` / `TILE_POOL` 两个位逐位；允许与禁止的杂项位、绑定位；采样数 0/1/2/3/4/8；初始数据；判定次序；池大小的 64 KiB 对齐与共享池的拒绝；池调整大小的 64 KiB 对齐与 4 GiB - 1 上限（`TilePoolResizeVerdictFor`）；管线等级门槛；多重采样查询的 Flags 分类；原样输入板上 dwm 的 `MiscFlags=0x0`、`BindFlags=0xa8`（判 `REJECT_MISC`），以及加 `TILED` 后的同一组合（判 `REJECT_BIND`）。第 43 节：类型 136 的 Tier 1 应答（平铺档、软件屏、FL 11_0 以下）、`DataSize` 比结构小的边界、128～158 与 200 逐个输入；`FORMAT_SUPPORT_TILED` 的格式判据——每种位宽与采样数、8 位 4 采样、128 位 4 采样、BC 4 采样、96 位、含模板、视频、R1、一维与三维，真实输入用板上 GPU 号 `0xa8670005` 与纹理特性 `0xc1ffff9e`。 |

panfrost 一侧另有 `pan_gpu_va_only`（源 `src/gallium/drivers/panfrost/pan_gpu_va_only_test.c`，默认 x64 档注册在 `src/panfrost/lib/kmod/meson.build`，开 gallium panfrost 的档注册在 `src/gallium/drivers/panfrost/meson.build`）：建视图的地址判定对平铺资源（没有 BO、段起点非 0）收下，对普通资源一律收下，对段起点为 0 与"既没有 BO 也不是平铺资源"拒绝；批次跟踪对平铺资源恒回"可能用到"，对普通资源照访问位。输入取开发板 `fl11probe -tile` 的实测：纹理 22 块、预留段长 `0x160000`，缓冲 131072 字节、2 块，普通 BO 的地址 `0x130000`；预留段的起点日志里没有打印，测试用 64 KiB 对齐的 `0x2000000` [推断]。

平铺缓冲的块数与线性布局在 `d3d10umd_tile_layout` 里：`BufferTileCount` 对 0、1、64 KiB - 1、64 KiB、64 KiB + 1 的向上取整；`LinearRowPitch`、`LinearTileOffset`、`LinearBlockOffsetInTile` 的整块行距、采样交错与 BC 寻址单位。`CopyTiles`、`UpdateTiles` 的区域换算复用 `TileMapping.h` 的 `PlanRegion`（`bUseBox` 真假、跨块、跨 mip），在 `d3d10umd_tile_mapping` 里覆盖。拷贝路径不经 `PlanTileGpuVa`：目的侧按 `NO_OVERWRITE` 决定等不等，`TILED→LINEAR` 方向先等 GPU 空闲再读源；拷贝路径本身没有单测覆盖。NULL 块的读写语义由映射表的 NULL 记录与拷贝路径判定，探针 `tile_map_buf`、`tile_copy_tiles` 在开发板上判。

单测用到的真实输入：

- 开发板实测的 Mali-G610：GPU 号 `0xa8670005`（架构 10）、纹理特性寄存器 `0xc1ffff9e`。BC1～BC7 七个格式档逐个确认在板上存在。
- 板上 dwm 的建资源组合：`MiscFlags=0x0`、`BindFlags=0xa8`（共享交换链后备缓冲）。加上 `TILED` 位后 `0xa8` 里的 `PRESENT`（0x80）不在平铺允许集里，判拒绝。

块形状逐档核对的结果（1 个采样；4 个采样时宽高各除以 2）：

| 每像素位宽 | 1 个采样 | 4 个采样 |
|---|---|---|
| 8 | 256×256 | 128×128 |
| 16 | 256×128 | 128×64 |
| 32 | 128×128 | 64×64 |
| 64 | 128×64 | 64×32 |
| 128 | 64×64 | 不支持 |
| BC1、BC4 | 512×256 | 不支持 |
| BC2、BC3、BC5、BC6、BC7 | 256×256 | 不支持 |

非法组合逐个核对：96 位（DXGI 5～8）、R1_UNORM（66）、视频（100～114、130～132）、`R8G8_B8G8_UNORM` / `G8R8_G8B8_UNORM`（68、69）、含模板（19～22、44～47）、一维与三维、128 位配 4 采样、BC 配 4 采样。

打包 mip 的实测口径：

- 标准块形状的 mip 在 Mali U 形布局里恰好是 64 KiB（单测用 `TileLayoutModel_test.h` 的模型公式 `UinterleavedSliceBytes` 作对照，产品代码不用它）。8 位格式的 4 采样不在支持组合内：块的段长是 2 KiB，不是整 4 KiB 页，建立路径与采样数查询都按不支持拒绝；`TileBlockFitsPoolBlock` 的整页判定与模型"标准块恰好 64 KiB"逐格式、逐采样数相同。预留段长由 panfrost 按自己的布局定，不按"块数 × 64 KiB"。
- 打包段从第一个不是块尺寸整数倍的 mip 起算到最粗的 mip，建立之后按实际布局取字节数（`PackedBytesFromImageLayout`），再向上取整到 64 KiB 得到打包块数；单测里与模型的逐级求和（`PackedMipBytesFor`）相同，开发板 `tile_mips`（512×512、10 级）是打包起点 21 块、预留 22 块、打包 1 块。
- 例：1024×1024 的 `R8G8B8A8_UNORM`、11 级 mip。前 4 级是标准块（64 + 16 + 4 + 1 = 85 块），第 5～11 级打包，字节数 45056 → 1 块，整份 86 块。`pfnGetMipPacking` 回每切片 7 个打包 mip、1 个打包块；`D3D11_TILE_SHAPE` 是 128×128。
- 例：512×512 的 `R8G8B8A8_UNORM`、1 级 mip。4×4 = 16 块，没有打包 mip，`pfnGetMipPacking` 回 0、0。
- 例：512×512 的 `R8G8B8A8_UNORM`、10 级 mip（探针 `tile_mips` 的纹理）。前 3 级是标准块（16 + 4 + 1 = 21 块），第 3～9 级打包成 1 块，整份 22 块，打包段起点 21 × 64 KiB = 1376256。第 3 级起每级的行距都是 4096 字节（一行微块不满 4 KiB 时向上取整），第 3、4 级各 16 KiB、8 KiB，第 5～9 级各 4 KiB；在打包块内的起点依次是 0、16、24、28、32、36、40 KiB，尾部共 45056 字节，第 6 级（8×8）不越过这一块。开发板实测 `GetResourceTiling` 回 `tiles=22 packed_mips=7 packed_tiles=1 packed_start=21 standard_mips=3`，预留段长 `0x160000`，与上面一致；电脑上的 NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770 对同一纹理回同样的五个值。
- 单测第 25 节的逐级期望值取自 panfrost 的 `pan_image_layout_init` 在同一组参数（U 形交错、`row_align_B` = 4096、`array_align_B` = 64 KiB、架构 10）下排出的 `slices[].offset_B` 与 `slices[].size_B`，两者逐项相同。打包尾部的写入（`GenerateMips` 的渲染目标）与读取（着色器资源视图）都按 panfrost 的同一份布局取地址；`CopyTiles`、`UpdateTiles` 不访问打包 mip。
- 整份资源都打包时（例如 300×200 的 32 位纹理），`NumPackedMips` 等于 mip 级数，运行时把 `D3D11_TILE_SHAPE` 各字段回 0；打包子资源的 `StartTileIndexInOverallResource` 是 `D3D11_PACKED_TILE`。没有打包 mip 时 `D3D11_PACKED_MIP_DESC.StartTileIndexInOverallResource` 回 0。

## 公共自测

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\a-x64
```

结果：`Ok: 123  Fail: 0  Skipped: 1`，`d3d10umd_tile_layout`、`d3d10umd_tile_mapping` 与 `d3d10umd_umd_policy` 都是 OK。基线是 119 项（`Ok: 118  Fail: 0  Skipped: 1`），条数没有减少。

```
pwsh -NoProfile -File mesa\x4-panfrost.ps1 -D3d10umd -Arch arm64 -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\a-arm64
pwsh -NoProfile -File mesa\x4-panfrost.ps1 -D3d10umd -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\a-d3d-x64
pwsh -NoProfile -File mesa\x4-panfrost.ps1 -D3d10umd -Arch x86 -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\a-x86
```

三架构的退出码都是 0，`FAILED 行：共 0`，改动与新建文件 0 警告。

## 探针

平铺资源的探针项在 `fl11probe -tile` 里。参照设备（WARP 对 WARP）上的结果如下；开发板上的结果见本节末的记录：

| 子测试 | 参照设备上的结果 |
|---|---|
| `tile_caps` | 通过；块形状两边相同，打包 mip 的个数只打印 |
| `tile_map_tex2d`、`tile_map_buf` | 通过 |
| `tile_copy_tiles`、`tile_copy_mappings` | 通过 |
| `tile_alias`、`tile_resize` | 通过 |
| `tile_mips` | 通过（各 mip 与参照设备容差 1） |
| `tile_msaa4x`、`tile_rt_uav`、`tile_barrier` | 通过 |

`tile_mips` 逐级读回用 16×16 的线程组，读回着色器跳过 mip 之外的线程。宽小于 16 的 mip（第 6～9 级）里，mip 之外的线程计算的输出下标与下一行的像素重合，它的 `Load` 越界读回 0；不跳过时两个线程写同一个元素，留下哪一个取决于执行次序。WARP 按线程号顺序执行，总留下 mip 内的值；GPU 上可能留下 0。电脑上的 NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770 用不跳过的读回着色器各运行 3 次，都判 `mip 6 dut vs ref … got 0x00000000`；跳过之后 `-tile -fl 11_1` 都是 `pass=13 fail=0 skip=0`。

开发板上的判据：ARM64、x64、x86 各运行一次 `fl11probe -tile -fl 11_1`，判 `RESULT … fail=0 skip=0`；平铺用例期间内核日志没有页错误与超时恢复。

开发板上的记录：

| 日期 | 结果 |
|---|---|
| 2026-11-08 | 不通过：`tile_caps` 通过（`texture tiles=22 shape=128x128x1 packed_mips=7`、`buffer bytes=131072 tiles=2`），随后 `tile_map_tex2d` 给平铺纹理建 SRV 时 `Assertion failed: prsrc->bo, file ../../src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_cmdstream.c, line 1943`，`exit=-1073740791`。原因是 panfrost 的建视图断言要求普通 BO；之后改为[设计](design.md)"绘制与批次怎样看待只有 GPU 地址的资源"一节的两条规则 |
| 2026-11-09 | 驱动包 30.0.1109.957。不通过：三个架构 `pass=12 fail=1 skip=0`，唯一失败是 `tile_mips`，ARM64 与 x86 为 `mip 6 dut vs ref word 32: got 0x00000000 want 0x0000007f (tol 1)`，x64 为 `mip 6 dut vs ref word 65: got 0x00000000 want 0x00000082 (tol 1)`；`NOTE` 行为 `dut tiles=22 packed_mips=7 packed_tiles=1 packed_start=21 standard_mips=3`。原因在探针的读回着色器（本节"`tile_mips` 逐级读回"一段）：字 32 是第 6 级像素 (0,1) 的 R，字 65 是像素 (0,2) 的 G，x64 一次里同一像素的 R 对、G 为 0，只能是两个线程写同一个元素。驱动一侧的打包尾部布局与 panfrost 一致，见"打包 mip 的实测口径" |
| 2026-11-09 | 驱动包 30.0.1109.1106。通过：上一行 `tile_mips` 第 6 级读回为 0 是探针的问题（读回着色器没有越界判断，两个线程写同一元素），只改探针；三个架构 `-tile -fl 11_1` `RESULT pass=13 fail=0 skip=0`，内核 E 0、页错误 0、超时恢复 0 |

## 上报的实测

电脑上用公共自测 4 的 x64 DLL 运行 `fl11probe -swdll <DLL> -rep -fl 11_1`，设 `RK_UMD_FL11=1`、`RK_D3D10_FAKE_SCREEN=pan10`（探针会强制 `RK_D3D10_SW=1`，驱动把 `pan10` 仿真屏按硬件屏回答）：

| `RK_UMD_DDI` | 设备接口 | 应用侧 `D3D11_OPTIONS1` |
|---|---|---|
| 不设（111） | `Interface=0x000b000f`（9 项） | `TiledResourcesTier=0 MinMaxFiltering=0 ClearViewAlsoSupportsDepthOnlyFormats=0 MapOnDefaultBuffers=0` |
| `13` | `Interface=0x000b0010`（10 项），`WDDM1.3 DDI device (FL 11_1)` | `TiledResourcesTier=1 MinMaxFiltering=0 ClearViewAlsoSupportsDepthOnlyFormats=1 MapOnDefaultBuffers=1` |

`13` 档的用户态驱动日志有 `GetCaps: Type=136 DataSize=4` 与 `GetCaps: D3D11.1 caps type=136 words=1 w0=0x1 w1=0x0`。`26` 档在软件屏上无法创建设备（`device_created` 回 `0x80004005`，软件 KMT thunk 路径的已知限制），驱动日志里类型 136 仍回 `w0=0x1`。

`-warp -rep -fmt -f111 -fl 11_1` 与基线逐行相同：`RESULT pass=20 fail=0 skip=0 exit=0 fl=11_1`。

## 已知限制

- 平铺缓冲按线性布局建立，块数是字节数向上取整到 64 KiB；`CopyTiles`、`UpdateTiles` 经 CPU 在平铺资源与线性缓冲之间拷贝，平铺缓冲直接映射池块，平铺纹理走暂存副本与 blit。
- 平铺缓冲没有 CPU 映射：`ResourceMap`、`UpdateSubresource` 一类的直接映射路径不适用于平铺缓冲，数据经 `CopyTiles`、`UpdateTiles` 或映射到池块后访问。
- `UpdateTileMappings`、`CopyTileMappings`、`ResizeTilePool` 与页表更新已接上（见 [平铺资源的 GPU 地址更新](../tile-gpuva/testing.md)）；`CopyTiles`、`UpdateTiles` 也已接上。本文件的单测覆盖布局与建资源入口，池调整的纯逻辑在 `d3d10umd_tile_mapping`。

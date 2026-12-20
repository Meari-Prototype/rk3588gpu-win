# 三维平铺资源的设计

本文件写层级 3 的含义、不报的物理原因、段长表、上游的结论，以及驱动当前的回答。测试见 [testing.md](testing.md)。

## 层级 3 的含义

平铺资源层级 3 = 层级 2 加三维纹理 [参考: ext-src/DirectX-Specs/d3d/D3D12TiledResourceTier4.md:7-14]。层级 3 的三维纹理按标准三维块管理驻留，块形状由运行时按标准表计算；DDI 里只有 `pfnGetMipPacking`，没有块形状的查询 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/volume-tiled-resources.md:19-29]。

标准三维块的字节数固定为 64 KiB：

| 每纹素 | 标准三维块 |
|---|---|
| 1 字节（8 bpp） | 64×32×32 |
| 2 字节（16 bpp） | 32×32×32 |
| 4 字节（32 bpp） | 32×32×16 |
| 8 字节（64 bpp） | 32×16×16 |
| 16 字节（128 bpp） | 16×16×16 |

## 不报层级 3 的物理原因

一个 64 KiB 块必须能单独映射到堆里的一个 64 KiB 块。GPU 页表以 4 KiB 为一页，因此块在资源布局里的每一段都必须是整 4 KiB 页：段长不是 4 KiB 的整数倍、或不落在 4 KiB 边界上时，页表无法只映射这一块。

Mali 的两种布局都把纹理拆成 16×16 的小块：

- u-interleaved：一行 16×16 小块在行内连续排列，行距等于整行小块。一个三维块有多少个小块行，就有多少段。
- interleaved 64k：整个平面分成 64 KiB 的二维块，块内的小块线性排列 [参考: ext-src/fdo-panfrost-sparse3d/mr-38986.diff:5-21]；三维块的行只有在与硬件二维块的宽度重合时才连续。

两种布局的段长按同一个算式：段长 =（块宽 ÷ 16）× 16×16 × 每纹素字节数，段数 =（块高 ÷ 16）× 块深。计算得到的段长表：

| 每纹素 | 标准三维块 | u-interleaved | interleaved 64k |
|---|---|---|---|
| 1 字节 | 64×32×32 | 64 段 × 1 KiB，不落在页边界 | 64 段 × 1 KiB，不落在页边界 |
| 2 字节 | 32×32×32 | 64 段 × 1 KiB，不落在页边界 | 64 段 × 1 KiB，不落在页边界 |
| 4 字节 | 32×32×16 | 32 段 × 2 KiB，不落在页边界 | 32 段 × 2 KiB，不落在页边界 |
| 8 字节 | 32×16×16 | 16 段 × 4 KiB，落在页边界 | 16 段 × 4 KiB，落在页边界 |
| 16 字节 | 16×16×16 | 16 段 × 4 KiB，落在页边界 | 16 段 × 4 KiB，落在页边界 |

结论：表里 1、2、4 字节每纹素的格式在两种布局里每段只有 1 KiB 或 2 KiB，不到 4 KiB 页，无法按块映射；只有 8 与 16 字节每纹素的格式够 4 KiB。像素格式里 1、2、4 字节每纹素是常见格式（`R8_UNORM`、`R16_UNORM`、`R8G8B8A8_UNORM`、`R32_FLOAT` 等），因此按标准三维块形状无法覆盖全部格式。

## 上游的结论

PanVK 为三维稀疏图像提交过合并请求，结论是"无法实现标准的三维稀疏块形状"：三维稀疏块形状只能与二维相同，最小的稀疏块是 4 KiB 字节，但换成纹素块之后仍比标准三维块更宽 [参考: ext-src/fdo-panfrost-sparse3d/SOURCE.md:17]。这一结论与上面的段长表一致：Mali 的布局没有为三维标准块留下页对齐的段。

vkd3d-proton 对层级 3 的判定要求 `sparseResidencyImage3D` 与 `residencyStandard3DBlockShape` 两项都为真 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:8998-9000]。PanVK 只能报非标准块形状，因此第二项为假，层级到 2 为止。

## 驱动的回答与拒绝

目标：`TiledResourcesTier` 不超过 2，`SRVOnlyTiledResourceTier3` 为假；第一次回答时写一行原因；保留的三维纹理在建保留资源与块形状的规则里写原因拒绝。

原因行的内容：三维平铺资源需要标准的三维块形状，Mali v10 的布局把 32 bpp 的 32×32×16 块拆成 2 KiB 的段，不到 4 KiB 的 GPU 页。

`TiledResourcesTier` = min(平铺资源模块的判定, `RK_D3D12_TILED_TIER` 的上限, 2)。判定的规则见[层级 2 语义的设计](../../tiled/tier2/design.md)的"层级判定"。开关只向下截断：未设与 `"3"` 不截断，`"0"`、`"1"`、`"2"` 截到对应一档，表外的取值按 0 并写一行原因。当判定不小于 2 时，第一次回答另写一行原因（上面那句，行里另写判定的层级）。

开发板的 Mali-G610 上判定为 1，回答 1，不写三维原因行。层级 2 是已知限制：原始与结构化缓冲的带状态读映射成 SSBO 或缓冲设备地址，翻译库 dxil-spirv 对两者都没有稀疏反馈（[层级 2 语义的设计](../../tiled/tier2/design.md)的"已知限制"）。当判定达到 2 时，回答为 2，层级 3 仍不报。

`SRVOnlyTiledResourceTier3` 在含这一字段的版本（`_0052` 及以后）写假；`_0003` 没有这一字段。

三维保留资源由驱动侧两处拒绝：`d3d12_reserved.c` 的维度检查只收缓冲与二维纹理，其余（含三维）写原因 `only buffers and 2D textures can be reserved resources, and volume tiled resources need the standard 3D tile shapes; the 64 KiB interleaved layout of sparse resident images has WxHx1 3D tiles, which differ from the D3D12 standard 3D tile shapes`；`d3d12_tile_rules.h` 的块形状检查对三维写原因 `3D tiled textures require Tier 3 and are not supported`。运行时在层级小于 3 时通常先拒，驱动这两处属第二道检查。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 不报层级 3 | 三维标准块在 Mali 的两种布局里都拆成不到 4 KiB 的段，无法按块映射 | 报层级 3（块映射会写出错位的纹素） | 段长表；[参考: ext-src/fdo-panfrost-sparse3d/SOURCE.md:17] |
| `SRVOnlyTiledResourceTier3` 报假 | 这一位只在层级 3 时有意义 | 报真（运行时按层级 3 的规则验收，会失败） | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:8998-9000] |
| 第一次回答写一行原因 | 上板日志要能读到"驱动回答了哪一层级，以及判定达到 2 时为什么不是 3" | 不写（只能从层级数字猜原因） | 本项目的日志规则 |
| 三维保留纹理在驱动一侧再拒一次 | 运行时的拒绝依赖它自己的层级表；开关强制层级时两者可能分叉 | 只靠运行时拒绝 | [推断] |

---
id: D12-TILE
title: 平铺与保留资源
paths: []
---
# 平铺与保留资源

D3D12 的平铺资源：保留资源只占 GPU 地址，块映射把它的 64 KiB 块映射到一个或多个堆，块拷贝在保留资源与线性缓冲之间按块拷贝数据；页表更新经 PanVK 的稀疏绑定，排在 D3D12 队列的同步点之后。

## 总体结构

运行时经三类 DDI 把平铺交给驱动：

| DDI | 小模块 |
|---|---|
| `pfnCreateHeapAndResource`（堆描述、`hHeap` 与基资源都为空）、`pfnDestroyHeapAndResource`、`pfnGetMipPacking` | [保留资源与平铺布局](reserved/README.md) |
| 命令队列表的 `pfnUpdateTileMappings`、`pfnCopyTileMappings` | [块映射](tile-mappings/README.md) |
| 命令列表表的 `pfnCopyTiles` | [块拷贝](copy-tiles/README.md) |

`GetResourceTiling` 与 `GetCopyableFootprints` 没有 DDI 入口：运行时按标准块形状与 `pfnGetMipPacking` 的两个数自行计算。驱动的块号空间因此按标准块形状建立，与运行时逐块相同。

各小模块共用的约定：

- 保留资源是 PanVK 的稀疏缓冲或稀疏驻留二维图像；块映射是对它的稀疏绑定，绑定的内存是堆的 PanVK 内存对象与 64 KiB 偏移。前端不直接调 kmod，也不另写一份 Mali 的布局公式。
- 块号空间的标准级按标准块形状计算，打包级取自 PanVK 的 mip 尾；PanVK 的尾可以比规则的打包起点早，偏移与大小对得上时按规则的块号空间绑定。
- 映为 NULL 的块绑到每份保留资源自己的 64 KiB 零页。
- 每份保留资源另有一张驻留表（每块一个字节，已映射为 1、NULL 为 0），映射变化之后由改页表的那条队列在页表更新之后写入。
- 页表更新必须携带某条 D3D12 队列的同步点：建立保留资源时的整份绑定挂上设备的待做链表，由下一个进入队列入口的队列执行；块映射排在本队列最后一个信号点之后，完成点写回队列。
- 销毁保留资源前要等的点按后端队列分别记，逐项都等。拆稀疏对象时 PanVK 整段释放预留，销毁保留资源不先解除绑定。
- 堆被拆而仍有块映射到它时，这些块改成 NULL，堆的内存在拆堆入口当场放掉。能借到 3D、计算或复制队列时当场绑回零页；借不到或绑回出错时，资源挂回待做链表，由下一个队列入口按映射表整份重绑。

边界：普通纹理资源归[纹理与格式](../textures/README.md)，堆归[内存与缓冲资源](../memory/README.md)。

已知限度：kmod 的页表更新在返回前 CPU 等完成点。当队列上排着一个等 CPU 信号的 GPU 等待时，执行页表更新的队列入口会一直阻塞，直到那个栅栏被信号。

## 层级

`pfnGetCaps` 的 `TiledResourcesTier` 由[加载与设备的能力回答](../loading/caps/README.md)回答，取值是[层级 2 语义](tier2/README.md)的判定 `d3d12_tile_tier_verdict` 与开关 `RK_D3D12_TILED_TIER` 的较小者。开关只向下截断：未设与 `"3"` 不截断，`"0"`、`"1"`、`"2"` 截到对应一档。保留资源的各条路径（建资源、`TILED` 格式位、零页清零）用同一个判定。层级 3 不报告：三维标准块在 Mali 的布局里凑不成整 4 KiB 页，见[三维平铺资源](../advanced/tiled-3d/README.md)。

层级 1 的条件：四个块入口已装表，PanVK 报 `sparseBinding`、`sparseResidencyBuffer`、`sparseResidencyImage2D` 与 `residencyStandard2DBlockShape`。三项（保留资源、块映射、块拷贝）由上表三个小模块实现。

建立保留纹理时按当前层级校验数组限制：有打包级的纹理，数组大小不能大于 1。层级 1 的"打包级"指不是块尺寸整数倍的级 [参考: ext-src/ms-win32-d3d11-tiled/tier-1.md:25]，层级 2 指有一边小于块尺寸的级 [参考: ext-src/ms-win32-d3d11-tiled/tier-2.md:22]。做法见[保留资源的设计](reserved/design.md)的"打包 mip 的数组限制"。

层级 2 在着色器里模拟，做法见 [tier2/](tier2/README.md)：

- NULL 块读 0：每次 `pfnExecuteCommandLists` 之后，对带渲染目标、深度模板或无序访问标志且有 NULL 块的保留资源，在同一队列上把零页清回 0。
- 驻留表：每份保留资源一张，表头之后每块一个字节；SRV 与 UAV 的辅助数组记驻留表的地址与视图起点。
- `CheckAccessFullyMapped` 与逐采样的最小 LOD 钳制：着色器降级把带状态返回的读改写为普通读加上按驻留表计算出的状态，把钳制改写为偏置或显式 LOD。

在开发板的 Mali-G610 上判定为层级 1，设备回答 `TiledResourcesTier=1`。层级 2 不满足的条件：原始与结构化缓冲的带状态读无法翻译（翻译库对 SSBO 与缓冲设备地址没有稀疏反馈）；PanVK 现有布局的 mip 尾起点早于层级 2 的打包起点（300×200 `R8G8B8A8_UNORM` 的上界是第 0 级，层级 2 从第 1 级打包）；功能等级低于 11_1 时另有功能等级一条，运行时在 11_0 设备上把层级 2 读回为 1（开发板实测）。

## 本目录的文件

- [reserved/](reserved/README.md)：保留资源的建立与销毁、块号空间、零页、驻留表的建拆与写入时机、待做链表。
- [tile-mappings/](tile-mappings/README.md)：两个队列入口、映射表与差分、堆与映射的生命周期。
- [copy-tiles/](copy-tiles/README.md)：`CopyTiles` 的线性布局与每块拷贝。
- [tier2/](tier2/README.md)：零页清零、驻留表的格式与辅助数组里的取值、着色器降级、层级判定。

共用的规则头是 mesa 的 `src/panfrost/d3d12/d3d12_tile_rules.h`（纯函数，header-only）；六个单测都在 meson 的 `d3d12-tile` 套件里（构建目录没有 PanVK 开发库时没有着色器降级一项）。探针是 `d3d12probe -tile`（带 `-tier2` 时追加层级 2 的六项），见 [12_x 能力探针](../testing/probe-12x/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [保留资源与平铺布局](reserved/README.md)（`D12-TILE-RSVD`）：保留资源只占地址；64 KB 块形状与打包的小 mip。
- [块映射](tile-mappings/README.md)（`D12-TILE-MAP`）：队列的块映射更新与拷贝接 GPU 地址更新回调。
- [块拷贝](copy-tiles/README.md)（`D12-TILE-COPY`）：CopyTiles。
- [层级 2 语义](tier2/README.md)（`D12-TILE-TIER2`）：未映射块读 0、写丢弃；驻留反馈与细节级别钳制在着色器里模拟。
<!-- docs-tree:end -->

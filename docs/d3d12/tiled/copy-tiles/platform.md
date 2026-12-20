# 块拷贝的平台规则

本文件写 `CopyTiles` 只属于规范、API 与开发板的外部规则：线性布局、打包块的限制、`NO_HAZARD`、谓词，以及开发板上的入参。本驱动的做法见 [design.md](design.md)。

原文取自本机的规范与接口文档：

- D3D11 功能规范第 5.9.3.3 节：`ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm`。
- D3D12 接口文档：`ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\nf-d3d12-id3d12graphicscommandlist-copytiles.md`。
- DDI 头文件：WDK 的 `um\d3d12umddi.h`。`pfnCopyTiles` 在 `windows-driver-docs-ddi` 里没有参考页，以头文件为准 [SDK: um/d3d12umddi.h:1852-1873]。

## 线性布局

> The memory layout of the tiles in the non-tiled buffer resource side of the copy operation is linear in memory within 64 KB tiles, which the hardware and driver swizzle and de-swizzle per tile as appropriate when they transfer to and from a tiled resource. For multisample antialiasing (MSAA) surfaces, the hardware and driver traverse each pixel's samples in sample-index order before they move to the next pixel. For tiles that are partially filled on the right side (for a surface that has a width not a multiple of tile width in pixels), the pitch and stride to move down a row is the full size in bytes of the number pixels that would fit across the tile if the tile was full. So, there can be a gap between each row of pixels in memory. Mipmaps that are smaller than a tile are not packed together in the linear layout

[参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12graphicscommandlist-copytiles.md:114]

功能规范的同一段 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:5756-5760]。

由此得出本驱动的三条做法：

- 纹理一侧的缓冲区域行长取整块宽，右缘不满的块也留出整块宽（[design.md](design.md) 的"保留纹理"）。
- 多重采样的块按采样交错排列，后端拷贝没有这种排法，拒绝。
- 小于一块的 mip 不合并，每块的缓冲偏移恒为 `BufferStartOffsetInBytes + 65536 × i`。

## 打包块

> The tiles involved in the copy operation can't include tiles that contain packed mipmaps or results of the copy operation are undefined.

[参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12graphicscommandlist-copytiles.md:107-108]

规范把结果定为未定义；本驱动按参数不合格写原因并跳过，不录拷贝。

## NO_HAZARD 与写到 NULL 块

功能规范写 `CopyTiles` 允许调用方承诺"目的内存不被正在执行的 GPU 工作引用"时省去同步（D3D11 的 `D3D11_TILE_COPY_NO_OVERWRITE`，D3D12 对应 `NO_HAZARD`） [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:5737-5740]。

对 NULL 块：层级 1 的读写结果未定义，可以设备移除 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6796-6798]。本驱动的 NULL 块绑在本资源的零页上，拷贝正常进行，不使设备移除。

## 谓词

`CopyTiles` 在受 `SetPredication` 控制的操作名单里 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/predication.md:54]。

## 开发板上的入参

`pfnCopyTiles` 的入参：未取得。已取得的几次运行里保留资源都没有建成，`pfnCopyTiles: args:` 行为 0 行。要取的项：区域起点与区域大小是否为空、`BufferStartOffsetInBytes` 与 `flags=` 的取值（两个方向位是否原样传下、`NO_HAZARD` 是否传下）。

取法：`$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; $env:RK_D3D12_TILED_TIER='1'; .\d3d12probe.exe -tile`，详细日志打开，读 `pfnCopyTiles: args:` 行。

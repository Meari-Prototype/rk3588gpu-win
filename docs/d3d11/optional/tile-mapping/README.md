---
id: D11-OPT-TMAP
title: 平铺映射与拷贝
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Tiled.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/TileLayout.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/TileMapping.h
---
# 平铺映射与拷贝

实现平铺资源 Tier 1 的映射更新与拷贝：`UpdateTileMappings` / `CopyTileMappings` 的区域与范围解析、每资源一份用户态映射表、打包 mip 的整体映射、平铺池的增长与缩小。

- 不实现：块到 GPU 地址段的换算与页表更新。它在 [平铺资源的 GPU 地址更新](../tile-gpuva/README.md)（`D11-OPT-TGVA`）。
- 不实现：Tier 2。本驱动只报 Tier 1。

## 职责

- 负责：`pfnUpdateTileMappings` 参数的解析：区域数组（起点与大小）、范围数组（标志、池内起始块号、块数）、`bUseBox`、跨 mip 与跨数组。
- 负责：`pfnCopyTileMappings`：源与目的区域、源与目的可以重叠、换池时清空目的表、打包段整体映射；`REUSE_SINGLE_TILE` 的重复映射在拷贝时原样保留。
- 负责：每个平铺资源一张用户态映射表，一条记录是 NULL，或平铺池里某次分配的某一块。
- 负责：换池时清空整张表、同一个池只覆盖本次涉及的块、`NULL` / `SKIP` / `REUSE_SINGLE_TILE` 三种范围标志。
- 负责：打包 mip 的子资源按一段连续块号处理，映射结果保持"整段全映射或全不映射"。
- 负责：`pfnResizeTilePool` 的增长、缩小与再增长：增长先复用缩小时留下的段，不够再新建分配；缩小只改可用大小；分配在整段超出新大小且没有映射引用时释放。
- 负责：`pfnCopyTiles`、`pfnUpdateTiles` 的区域换算与 NULL 语义：`bUseBox` 真假、跨块、缓冲的一维块号空间；读 NULL 块为 0、写 NULL 块丢弃。
- 依赖：`D11-OPT-TILE`（平铺池与平铺资源）。先有池与资源的块布局，才有映射可更新。

## 怎么读

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 区域与范围的模型、资源的块号空间、`bUseBox` 的展开、打包 mip、映射表与换池语义 |
| [reference.md](reference.md) | 中性结构与 DDI 字段的对应、函数签名、映射表字段、范围标志、拒绝原因与日志字段 |
| [testing.md](testing.md) | 单测覆盖、开发板实测输入、公共自测结果、后续接 DDI 与上板的判据 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->

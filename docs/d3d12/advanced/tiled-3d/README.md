---
id: D12-ADV-TIL3D
title: 三维平铺资源
paths:
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_reserved.c
  - mesa:src/panfrost/d3d12/d3d12_tile_rules.h
  - mesa:src/panfrost/d3d12/tests/d3d12_caps_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_reserved_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_tile_rules_test.c
state: 不实施
---
# 三维平铺资源

三维平铺资源（volume tiled resources）：层级 3 的平铺资源允许三维纹理按标准三维块管理驻留。本驱动不报层级 3：三维标准块在 Mali 的两种纹理布局里都凑不成整 4 KiB 页，块无法单独映射到堆里的一个 64 KiB 块。

## 职责

- 负责：`TiledResourcesTier` 与 `SRVOnlyTiledResourceTier3` 的上限：层级不超过 2，`SRVOnlyTiledResourceTier3` 为假。
- 负责：不报层级 3 的物理原因（段长与页对齐），以及保留的三维纹理在驱动一侧的拒绝。
- 不负责：层级 1 与层级 2 的平铺语义、块映射与保留资源的实现，归[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）。
- 不负责：三维纹理本身的建立与布局，归[纹理与格式](../../textures/README.md)（`D12-TEX`）。
- 回答：`TiledResourcesTier` 取平铺判定、`RK_D3D12_TILED_TIER` 的上限与 2 三者的最小者；开发板的 Mali-G610 上判定为 1，回答 1（层级 2 的已知限制见[层级 2 语义的设计](../../tiled/tier2/design.md)的"已知限制"）。`SRVOnlyTiledResourceTier3` 在含该字段的版本（`_0052` 及以后）写假。
- 拒绝：三维保留纹理由 `d3d12_reserved.c` 的维度检查与 `d3d12_tile_rules.h` 的块形状检查两处拒绝，原因写出三维标准块形状与 4 KiB GPU 页。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_caps_options.c` | `TiledResourcesTier` 与 2 取小、`SRVOnlyTiledResourceTier3` 写假、三维原因行 |
| mesa 的 `src/panfrost/d3d12/d3d12_reserved.c` | 保留资源的维度检查（三维拒绝，原因含三维标准块形状一句） |
| mesa 的 `src/panfrost/d3d12/d3d12_tile_rules.h` | 三维纹理的块形状拒绝 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_caps_test.c` | 1006 的 `TiledResourcesTier`（含判定替换为 0～3 时回答不超过 2）、三版结构与 `SRVOnlyTiledResourceTier3` 的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_reserved_test.c`、`d3d12_tile_rules_test.c` | 三维保留资源的维度拒绝、二维保留资源不受影响、块形状拒绝与层级回答的单测 |

## 本目录的文件

- [design.md](design.md)：层级 3 的含义、不报的物理原因、段长表、上游的结论与驱动当前的回答。
- [testing.md](testing.md)：单测的用例、探针 `-adv` 的步骤与开发板上的检查。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->

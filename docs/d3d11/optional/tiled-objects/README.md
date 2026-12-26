---
id: D11-OPT-TILE
title: 平铺池与平铺资源
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Tiled.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/TileLayout.h
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/drivers/panfrost/pan_gpu_va_only.h
  - mesa:src/gallium/frontends/d3d10umd/common/TileLayout_test.cpp
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_tiled.c
  - mesa:src/gallium/drivers/panfrost/pan_bo.c
  - mesa:src/gallium/drivers/panfrost/pan_bo_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_bo_wddm.h
  - mesa:src/gallium/drivers/panfrost/pan_resource_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_job.c
  - mesa:src/gallium/drivers/panfrost/pan_gpu_va_only_test.c
---
# 平铺池与平铺资源

实现平铺资源 Tier 1 的平铺池、64 KiB 标准块布局与平铺资源的建立。

## 职责

- 负责：平铺资源 Tier 1 的平铺池与 64 KiB 标准块布局。
- 负责：平铺池的增长、缩小与再增长：增长新建分配、缩小只改可用大小、分配留到没有映射引用、再增长先复用；池分配的引用计数。
- 负责：平铺资源的建立与参数限制（规格 5.9.2.3）、打包 mip 个数与块数的回答、平铺资源的多重采样查询。
- 负责：平铺缓冲的建立与线性 GPU 地址入口：缓冲按线性布局，一个 64 KiB 块是一段连续地址，`row_align_B` 与数组步长不适用。
- 负责：`CopyTiles`、`UpdateTiles` 的 CPU 路径：线性缓冲一侧用 `buffer_map`，纹理一侧用暂存副本与 blit；NULL 块读为 0、写丢弃。
- 负责：平铺资源 Tier 1 的上报（能力类型 136）与格式的 `FORMAT_SUPPORT_TILED` 位。只在平铺档上报：接口 1.3 起、功能等级 11_0 及以上、不是软件屏。
- 不实现：Tier 2。硬件做不到。
- 不实现：标准 64 KiB 交错布局。Mali 的纹理布局里没有这种布局。
- 依赖：`D3D-RES-UPLD`（资源与上传）。平铺池与平铺资源在资源创建路径上建。

## 怎么读

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 块形状、mip 与块坐标、打包 mip、线性 CPU 布局、Mali 的地址段、GPU 地址来自预留、平铺池与平铺资源的建立路径 |
| [reference.md](reference.md) | 建资源的入口与内部函数、`Resource` 的字段、参数限制的拒绝表、块到 GPU 地址段的纯函数、`pfnGetMipPacking` 与采样数查询的接口 |
| [testing.md](testing.md) | 本段的单测与公共自测、已通过的探针项、块形状与打包 mip 的实测口径 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->

---
id: D11-OPT-TGVA
title: 平铺资源的 GPU 地址更新
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/TileLayout.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_abi_alloc.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/TileMapping.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Tiled.cpp
  - mesa:src/gallium/drivers/panfrost/pan_context.c
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/drivers/panfrost/pan_bo.c
  - mesa:src/gallium/drivers/panfrost/pan_bo_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_bo_wddm.h
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_csf_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_csf_wddm.h
---
# 平铺资源的 GPU 地址更新

经运行时回调或 KMT 入口更新平铺资源的 GPU 页表：`pfnUpdateTileMappings` 与 `pfnCopyTileMappings` 的块级结果经映射表与块到地址段接到这条路径；按段分组、每次不超过 128 项、监视栅栏排在渲染上下文之后；NULL 映射到占位分配；回调不可用时退回立即映射；资源销毁时先等空闲再放掉预留；屏障提交批次并加内存屏障；平铺池按全部分配让出与收回。

- 不实现：Tier 2 与三维平铺资源。本驱动只报 Tier 1。
- 内核驱动不改：本驱动是 `DXGK_PAGETABLEUPDATE_CPU_VIRTUAL`，`UpdatePageTable` 立即写 PTE，做法与依据见 `docs/kmd/memory/page-tables/design.md` 的 `KMD-MEM-PT-EMIT` 一节。

## 职责

- 负责：一次页表更新的操作形状：映射、映射并设保护、解除、拷贝；4 KiB 对齐、重复块、目的地址属于同一段预留。
- 负责：两路传输入口。回调路调 `pfnUpdateGpuVirtualAddressCb`，KMT 路调 `D3DKMTUpdateGpuVirtualAddress`；两路共用同一份字段转换。
- 负责：每次不超过 128 项，块与块之间等前一块完成后的栅栏点；返回已经处理到的栅栏点，下一批的 `FenceValue` 取这个点。
- 负责：回调为空或回错时的立即映射退路：先等 GPU 空闲，映射后等分页栅栏；`COPY` 与 `DoNotWait` 下的退路按原因拒绝。
- 负责：`pfnUpdateTileMappings` 与 `pfnCopyTileMappings` 的前端路径：把块级结果经块到地址段换成页表操作，按 `NO_OVERWRITE` 决定是否先提交待执行批次，失败时恢复映射表；一次更新里指向不同池分配的块按分配分组提交。
- 负责：NULL 映射的落点：每个渲染上下文一块 64 KiB 占位分配，资源建立时用一次重复映射覆盖整个预留段。
- 负责：资源销毁前等空闲（提交、上下文栅栏、VM 时间线、分页队列）后放掉预留。
- 负责：`pfnTiledResourceBarrier`：提交待执行批次并加内存屏障，不做逐块跟踪。
- 负责：`CopyTiles`、`UpdateTiles` 与尚未完成的 GPU 工作的次序：`TILED→LINEAR` 方向一律先等 GPU 空闲（源数据在池块里，池块不在批次 BO 表里），`LINEAR→TILED` 不带 `NO_OVERWRITE` 时目的侧先等 GPU 空闲；平铺缓冲直接映射池块，平铺纹理经暂存副本与 blit。
- 负责：平铺池的让出与收回：`pfnOfferResources` 对池按全部分配处理；平铺资源本身不让出。
- 依赖：`D11-OPT-TMAP`（平铺映射与拷贝）。映射表先计算每块的新归属，才有页表更新。
- 依赖：`D11-OPT-TILE`（平铺块布局）。块到地址段的换算给出每个块映射的地址与长度。

## 怎么读

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 操作模型、两路入口、128 项与栅栏次序、按段组、前端接法、NULL 与占位分配、销毁时的空闲等待、退路、内核驱动不改的依据 |
| [reference.md](reference.md) | 中性结构与 DDI 字段的对应、入口与传输签名、前端入口与占位分配、检查与拒绝、返回码、日志 |
| [testing.md](testing.md) | `kmtsmoke -UpdateVa` 的六项、单测覆盖、电脑与开发板的验证记录 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->

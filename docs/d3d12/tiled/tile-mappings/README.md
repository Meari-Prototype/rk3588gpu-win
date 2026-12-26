---
id: D12-TILE-MAP
title: 块映射
paths:
  - mesa:src/panfrost/d3d12/d3d12_tile_map.c
  - mesa:src/panfrost/d3d12/d3d12_queue_area.c
  - mesa:src/panfrost/d3d12/d3d12_tile_rules.h
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/d3d12/d3d12_queue.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_sparse.h
  - mesa:src/panfrost/d3d12/d3d12_sparse_backend.h
---
# 块映射

队列的 `UpdateTileMappings` 与 `CopyTileMappings`：把保留资源的块映射到一个或多个堆的 64 KiB 偏移、映为 NULL、跳过或重复映射，页表更新经 PanVK 的稀疏绑定排在本队列已提交的工作之后；堆被拆时让映射表与页表不再指向它。

## 本目录的文件

- [design.md](design.md)：解析与缺省规则、差分、队列次序与 `NO_HAZARD`、成功与失败、`CopyTileMappings`、堆与映射的生命周期、锁、已知限度。
- [reference.md](reference.md)：入口与函数、结构、标志、日志行。
- [platform.md](platform.md)：API 的区域与范围规则、多堆、`NO_HAZARD`、重叠拷贝、WDDM 收回 GPU 虚拟地址、开发板上的入参。
- [testing.md](testing.md)：单测的分组与末行、探针 `-tile` 的块映射子测试、开发板验证记录。

## 职责

- 负责：命令队列表下标 3 `pfnUpdateTileMappings` 与下标 4 `pfnCopyTileMappings`：入参行、解析与校验、目标表、差分、在本队列提交锁内交出绑定、写映射表、记驻留表待写并在本队列上写入、失败恢复与报告。
- 负责：堆的反向计数（被映射的块数与映射到它的保留资源），以及拆堆时把仍映射到它的块改成 NULL、当场绑回零页或挂回待做链表。
- 不负责：保留资源的建立与销毁、块号空间、零页、驻留表的写入过程与待做链表的执行，归[保留资源与平铺布局](../reserved/README.md)（`D12-TILE-RSVD`）。
- 不负责：`CopyTiles`，归[块拷贝](../copy-tiles/README.md)（`D12-TILE-COPY`）。
- 不负责：堆的建立与其余拆除步骤，归[堆](../../memory/heaps/README.md)（`D12-MEM-HEAP`）。
- 边界：页表更新只经后端表的 `sparse_bind`，不由前端直接调 kmod。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_tile_map.c`、`.h` | 两个队列入口的实现、共用的应用过程 `d3d12_tile_map_apply`、拆堆 `d3d12_tile_map_heap_destroy` |
| `d3d12_queue_area.c` | 两个入口的装表与入参行 |
| `d3d12_tile_rules.h` | 区域展开、范围解析与去重、打包段整体检查（纯函数） |
| `d3d12_heap.c`、`.h` | 反向计数，拆堆时调 `d3d12_tile_map_heap_destroy` |
| `d3d12_queue.c` | 拆堆时借队列（`d3d12_queue_borrow_any`）、最后一个信号点的读写 |
| `tests/d3d12_tile_map_test.c` | 本模块的单测（`D12-TILE-MAP (tile mappings)`） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_sparse.h` | 内部接口的"稀疏"一节（子头，只经伞头 `panvk_d3d12.h` 包含） |
| mesa 的 `src/panfrost/d3d12/d3d12_sparse_backend.h` | 设备后端表的 sparse 子表 `struct d3d12_sparse_backend`：本模块的 `sparse_bind` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：无
<!-- docs-tree:deps:end -->

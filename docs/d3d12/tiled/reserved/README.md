---
id: D12-TILE-RSVD
title: 保留资源与平铺布局
paths:
  - mesa:src/panfrost/d3d12/d3d12_reserved.c
  - mesa:src/panfrost/d3d12/d3d12_tile_rules.h
  - mesa:src/panfrost/d3d12/d3d12_tile_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_queue.c
  - mesa:src/panfrost/d3d12/d3d12_texture_area.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_sparse.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_sparse.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
  - mesa:src/panfrost/d3d12/d3d12_sparse_backend.h
---
# 保留资源与平铺布局

保留资源只占 GPU 地址，不带分配；本模块建立与销毁保留缓冲与保留二维纹理，按标准块形状与 PanVK 的 mip 尾给出块号空间，并为每份资源准备一块零页与一张驻留表。


## 本目录的文件

- [design.md](design.md)：判定次序与打包 mip 的数组限制、块号空间与 PanVK mip 尾的换算、每块的绑定目标、零页、驻留表、建立后的整份绑定与跨队列次序、销毁等待点、销毁与拆队列、拆设备的次序、已知限度。
- [reference.md](reference.md)：对外函数、结构字段、后端表的稀疏一节、开关、日志行与返回码。
- [platform.md](platform.md)：运行时在 DDI 上交下保留资源的方式（开发板实测）、规范的块形状、打包规则与数组限制、PanVK 的稀疏特性与布局。
- [testing.md](testing.md)：单测的分组与末行、探针 `-tile` 的建立类子测试、开发板验证记录。


## 职责

- 负责：`pfnCreateHeapAndResource` 的保留资源分支（堆描述、`hHeap` 与基资源都为空）：校验描述，经后端表建 PanVK 的稀疏缓冲或稀疏驻留二维图像，建块号空间、每块的绑定目标、映射表、零页与驻留表，把整份绑定挂上设备的待做链表。
- 负责：待做链表的执行（由队列入口调用）、初始化点的跨队列 GPU 等待、驻留表"待写"的记录与写入、层级 2 下零页的清零、拆队列时清掉指向它的记录、拆设备时摘下残留。
- 负责：`pfnDestroyHeapAndResource` 的保留资源分支：等各队列上销毁前要等的点、拆稀疏对象、给映射到的堆减计数、放驻留表与零页。
- 负责：`pfnGetMipPacking` 的两个数、`D3D12DDI_FORMAT_SUPPORT_TILED` 位的判定、`D3D12DDI_MULTISAMPLE_QUALITY_LEVEL_FLAG_TILED_RESOURCE` 下的质量档。
- 不负责：映射表的改写、堆被拆时的绑回，归[块映射](../tile-mappings/README.md)（`D12-TILE-MAP`）。
- 不负责：驻留表的表头格式、视图辅助数组里的编码与着色器模拟，归[层级 2 语义](../tier2/README.md)（`D12-TILE-TIER2`）。
- 不负责：`CopyTiles`，归[块拷贝](../copy-tiles/README.md)（`D12-TILE-COPY`）。
- 不负责：`TiledResourcesTier` 的回答，归[加载与设备的能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）；三维保留资源不报层级 3 的结论，归[三维平铺资源](../../advanced/tiled-3d/README.md)（`D12-ADV-TIL3D`）。
- 边界：保留资源建成后，稀疏对象放进资源对象的缓冲或图像字段（偏移 0），视图、拷贝、清除、屏障与丢弃都按普通资源处理；驻留、逐出、让出与收回跳过保留资源并写原因。


## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`，PanVK 一侧相对 `src/panfrost/vulkan/`。

| 文件 | 内容 |
|---|---|
| `d3d12_reserved.c`、`.h` | 判定与校验、稀疏对象、块号空间与绑定目标、零页、驻留表的写入与零页清零、待做链表、销毁、拆队列与拆设备、格式位与质量档 |
| `d3d12_tile_rules.h` | 纯函数（header-only）：标准块形状、按层级的打包起点、块号空间、区域展开、范围解析、打包段整体检查、`CopyTiles` 的每块计划 |
| `d3d12_tile_panvk.c` | 后端表的稀疏一节：把前端结构换成 PanVK 的结构，空队列写原因拒绝 |
| `d3d12_queue.c` | 队列一侧的包装：`d3d12_queue_run_reserved_pending_locked`、最后一个信号点的读写、驱动命令缓冲（`d3d12_queue_internal_*`）、提交之后的零页清零、拆队列时调 `d3d12_reserved_forget_queue` |
| `d3d12_texture_area.c` | `pfnGetMipPacking` |
| `panvk_d3d12_sparse.c` | PanVK 一侧的稀疏一节：建拆稀疏对象、取稀疏布局、格式属性与特性、排在队列同步点之后的绑定 |
| `tests/d3d12_reserved_test.c` | 本模块的单测（`D12-TILE-RSVD (reserved)`） |
| `tests/d3d12_tile_rules_test.c` | 规则头的单测（`d3d12_tile_rules_test`） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_sparse.h` | 内部接口的"稀疏"一节（子头，只经伞头 `panvk_d3d12.h` 包含）：`panvk_d3d12_internal_queue_note_sparse_done`、`panvk_d3d12_internal_sparse_bind`、`panvk_d3d12_internal_sparse_buffer_create`、`panvk_d3d12_internal_sparse_features`、`panvk_d3d12_internal_sparse_image_create` |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `queue_gpu_wait_queue`、`queue_submit` |
| mesa 的 `src/panfrost/d3d12/d3d12_sparse_backend.h` | 设备后端表的 sparse 子表 `struct d3d12_sparse_backend`：本模块的 `sparse_bind`、`sparse_bind_repeat`、`sparse_buffer_create`、`sparse_buffer_destroy`、`sparse_features`、`sparse_format_props`等 |


## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TILE-RSVD` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：无
<!-- docs-tree:deps:end -->

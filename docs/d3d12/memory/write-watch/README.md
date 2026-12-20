---
id: D12-MEM-WWAT
title: 写监视堆
paths:
  - mesa:src/panfrost/d3d12/d3d12_heap_rules.h
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/d3d12/tests/d3d12_heap_test.c
---
# 写监视堆

`ALLOW_WRITE_WATCH` 堆、手动写入跟踪标志与 `ComputeOnlyWriteWatch`：哪些堆能建、`GetWriteWatch` 报告什么，以及运行时与驱动各做什么。

## 职责

- 负责：带 `D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH` 的堆在运行时与驱动之间的分工、哪些堆类型与驱动等级能建、`GetWriteWatch` 报告的内容。
- 负责：手动写入跟踪标志（`D3D12_HEAP_FLAG_TOOLS_USE_MANUAL_WRITE_TRACKING`）在能力为假时由运行时拒绝的处理。
- 负责：`ComputeOnlyWriteWatchSupported` 与核心级设备上能否建写监视堆的关系。
- 不负责：堆描述的校验、堆对象的建删与映射，归[堆](../heaps/README.md)（`D12-MEM-HEAP`）与[CPU 映射与缓存属性](../cpu-access/README.md)（`D12-MEM-CPU`）。
- 不负责：写监视堆上的纹理布局与 `WriteToSubresource`，归[纹理与格式](../../textures/README.md)（`D12-TEX`）；本模块只覆盖缓冲。
- 驱动一侧没有自有代码：DDI 的堆标志里没有写监视位，写监视的后备由运行时一侧安排。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_heap_rules.h` | 堆标志的校验；头文件里没有的位一律拒绝 |
| mesa 的 `src/panfrost/d3d12/d3d12_heap.c` | 写监视堆与其他 CPU 可见堆走同一个建堆入口 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_heap_test.c` | 写监视堆建堆参数的单测（`D12-MEM-HEAP (object)` 的 `case_write_watch_heaps`） |

## 本目录的文件

- [design.md](design.md)：运行时的实际路径、哪些堆能建、`GetWriteWatch` 的实测、手动写入跟踪与 `ComputeOnlyWriteWatch` 的归属。
- [reference.md](reference.md)：堆标志、DDI 上看到的参数、能力查询与探针字段。
- [testing.md](testing.md)：单测用例与开发板上的检查。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）、[纹理与格式](../../textures/README.md)（`D12-TEX`）、[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）
<!-- docs-tree:deps:end -->

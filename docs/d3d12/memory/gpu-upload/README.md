---
id: D12-MEM-GUPL
title: GPU 上传堆
paths:
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/tests/d3d12_caps_test.c
---
# GPU 上传堆

GPU_UPLOAD 堆类型与 GPUUploadHeapSupported：能力 1080 的回答，以及这类堆在运行时与驱动之间的分工。

## 职责

- 负责：能力 `D3D12DDICAPS_TYPE_OPTIONS_0098`（1080）的回答 `L1MemoryFullyCpuAccessible=TRUE`，各驱动等级相同。
- 负责：写明 `D3D12_HEAP_TYPE_GPU_UPLOAD` 在本适配器上换算成哪组堆属性，以及运行时与驱动各做什么。
- 不负责：堆描述的校验、堆对象与核心层分配的建删、64 KiB 取整，归[堆](../heaps/README.md)（`D12-MEM-HEAP`）。
- 不负责：CPU 映射与解除映射、缓存属性，归[CPU 映射与缓存属性](../cpu-access/README.md)（`D12-MEM-CPU`）。
- 不负责：GPU 上传堆上的纹理资源与布局，归[纹理与格式](../../textures/README.md)（`D12-TEX`）。
- 本模块没有自有代码：GPU 上传堆上的缓冲与其他 CPU 可见堆上的缓冲经过同一条路径，建堆、放置、映射与 GPU 地址由上述模块完成。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c` | `caps_options_0098`：1080 的回答；能力表里 `D3D12DDICAPS_TYPE_OPTIONS_0098` 一行与大小表 `caps_sizes_options_0098` |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_caps_test.c` | 1080 的单测（`D12-LOAD-CAPS` 的 `case_options_0098`） |

## 本目录的文件

- [design.md](design.md)：换算表在本平台上的取值、DDI 上看到的参数、开发者模式与驱动不另建路径的理由。
- [reference.md](reference.md)：1080 的结构与回答行、探针两行的字段。
- [testing.md](testing.md)：1080 的单测与开发板上的检查。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）、[纹理与格式](../../textures/README.md)（`D12-TEX`）、[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）
<!-- docs-tree:deps:end -->

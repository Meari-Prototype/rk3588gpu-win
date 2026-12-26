---
id: D12-QUE-TS
title: 时间戳频率与校准
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_queue.c
  - mesa:src/panfrost/d3d12/d3d12_queue_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_queue.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_test.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_queue.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
---
# 时间戳频率与校准

时间戳频率与 CPU、GPU 时钟校准。驱动只读 kmod 设备报的频率与当前计数，供队列建成行使用；频率与校准值由运行时经内核取。

## 职责

- 负责：读内部逻辑设备所属 kmod 设备的 `props.timestamp_frequency` 与 `pan_kmod_query_timestamp` 的当前计数，经设备后端表的 `timestamp_info` 交给 D3D12 前端。
- 负责：队列建成行写出这两项，供开发板上与运行时取的频率对照。
- 不负责：时间戳频率的取得与时钟校准。运行时经 `D3DKMTQueryClockCalibration` 到内核取，驱动不填任何 DDI 项（DDI 没有取时间戳频率的入口）。
- 不负责：命令流里的时间戳查询与复制队列的时间戳能力，归[时间戳查询](../../commands/timestamp-queries/README.md)（`D12-CMD-TSQ`）。
- 不负责：栅栏的 GPU 信号、等待与 CPU 等待，归[栅栏](../fences/README.md)（`D12-QUE-FENCE`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_queue.c` | `panvk_d3d12_internal_timestamp_info`：读 kmod 的频率与当前计数 |
| mesa 的 `src/panfrost/d3d12/d3d12_queue_panvk.c` | 设备后端表的 `timestamp_info`：转给 PanVK 一侧 |
| mesa 的 `src/panfrost/d3d12/d3d12_queue.c` | 建队列时读这两项并写进建成行；取不到时写原因，队列仍然建成 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c` | 假 kmod 上的频率与计数用例 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_queue_test.c` | 前端建成行与取不到时的用例 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_queue.h` | 内部接口的"队列"一节（子头，只经伞头 `panvk_d3d12.h` 包含）：`panvk_d3d12_internal_timestamp_info` |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `timestamp_info` |

## 本目录的文件

- [design.md](design.md)：运行时与驱动的分工、时间基的来历、取不到时的处理。
- [reference.md](reference.md)：入口、后端表项、取值与日志行。
- [testing.md](testing.md)：单测的用例表与开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
<!-- docs-tree:deps:end -->

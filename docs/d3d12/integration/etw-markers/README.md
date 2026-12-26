---
id: D12-INTG-ETW
title: ETW 与 PIX 标记
paths:
  - mesa:src/panfrost/d3d12/d3d12_adapter.c
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/d3d12/d3d12_resource.c
  - mesa:src/panfrost/d3d12/d3d12_texture.c
  - mesa:src/panfrost/d3d12/d3d12_memory_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_device_panvk.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_memory.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_memory.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_queue.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_umdetw.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_umdetw.c
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
  - mesa:src/panfrost/d3d12/d3d12_marker.h
  - mesa:src/panfrost/d3d12/d3d12_marker.c
  - mesa:src/panfrost/d3d12/d3d12_queue.c
  - mesa:src/panfrost/d3d12/d3d12_queue_panvk.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_markers.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/d3d12/tests/d3d12_adapter_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_heap_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_resource_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shared_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_list_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_marker_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_caps_test.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_umdetw_test.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3d12_test.c
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
---
# ETW 与 PIX 标记

D3D12 进程的分配日志：provider 的注册与注销、属主规则、放置资源的记录；批量标记与 `pfnSetMarker` 的回答。

## 职责

- 负责：D3D12 进程注册系统的分配日志 provider。`OpenAdapter12` 的最后一步注册，适配器对象最后一个引用释放时注销；注册计数由 kmod 库的 `pan_wddm_umdetw` 按进程维护，前端不另设计数。
- 负责：每块运行时分配在分配日志里的属主。运行时堆是堆的驱动句柄，打开的堆是打开出的堆，提交资源是资源的驱动句柄，打开的缓冲与纹理是打开出的对象；驱动自建的内嵌堆保持 0。
- 负责：放置资源在这一块堆分配里的记录：资源对象里挂一条 `Packed` 记录，写资源句柄、堆的分配句柄、堆内偏移与分配大小；销毁的第一步解除这条记录。
- 负责：销毁时先清属主，再放内存对象。堆与提交资源在 `memory_free` 之前清 0；kmod 在 BO 最后一次释放时报解除。
- 负责：标记能力的回答。批量标记（`D3D12DDICAPS_TYPE_0073_SUPPORT_BATCHED_MARKERS`，1071）按开关 `RK_D3D12_MARKERS` 与内核历史缓冲能力位判定：打开且能力位在时报真，否则报假。报真时 `pfnSetMarker` 记序号并写时间戳，带 `ENABLE_MARKERS` 的列表建自己的历史缓冲，提交按批量标记模式交出历史缓冲与标记数据；报假时与改动前的路径逐字节相同。
- 不负责：登记表、三个事件与 rundown 的实现，归 GPU 内核驱动的模块（[诊断事件](../../../kmd/diagnostics/etw/README.md)）；本模块只调用 `pan_wddm_umdetw.h` 的接口。
- 不负责：GPU 时间标记的数据流与历史缓冲，归[性能数据](../../../kmd/diagnostics/perf-data/README.md)。历史缓冲的精度、格式化与分配由内核一侧提供，用户态驱动的标记一侧见 [design.md](design.md) 的"标记"。
- 不负责：设备移除的判定与提交处置，归[设备移除与恢复](../device-removed/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 注册、注销与关键行；适配器对象上的"已注册"一位 | mesa 的 `src/panfrost/d3d12/d3d12_adapter.c` |
| 堆对象设属主与清属主、`log_owned` 一位、销毁次序 | mesa 的 `src/panfrost/d3d12/d3d12_heap.c` |
| 提交资源改属主、放置资源的记录与解除、资源对象的 `log_rec` | mesa 的 `src/panfrost/d3d12/d3d12_resource.c` 与 `d3d12_resource.h` |
| 打开的纹理按资源设属主 | mesa 的 `src/panfrost/d3d12/d3d12_texture.c` |
| 后端表的 `memory_set_log_owner` 与 PanVK 一侧的转接 | mesa 的 `src/panfrost/d3d12/d3d12_memory_panvk.c`、`d3d12_device_panvk.c` |
| 取内存对象的 BO 调 `pan_wddm_kmod_bo_set_owner` | mesa 的 `src/panfrost/vulkan/panvk_d3d12_memory.c`、`panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_memory.h`、`panvk_d3d12_api_queue.h`） |
| provider 的注册计数、登记表、事件 1/2/3 与 rundown | mesa 的 `src/panfrost/lib/kmod/pan_wddm_umdetw.h`、`pan_wddm_umdetw.c` |
| 批量标记的回答（1071） | mesa 的 `src/panfrost/d3d12/d3d12_caps.c` |
| `pfnSetMarker` 的实现与装表 | mesa 的 `src/panfrost/d3d12/d3d12_cmd_list.c`、`d3d12_cmd_area.c` |
| 列表一侧的标记状态、历史缓冲的建拆与驻留 | mesa 的 `src/panfrost/d3d12/d3d12_marker.h`、`d3d12_marker.c` |
| 提交一侧收集标记数据、写历史缓冲头、调带标记的提交 | mesa 的 `src/panfrost/d3d12/d3d12_queue.c` |
| 后端表的 `queue_submit_markers` 与 PanVK 一侧的转接 | mesa 的 `src/panfrost/d3d12/d3d12_queue_panvk.c`、`d3d12_device_panvk.c` |
| 标记数据的结构与 kmod 的提交入口 | mesa 的 `src/panfrost/lib/kmod/pan_wddm_markers.h`、`pan_wddm_kmod.c`、`pan_wddm_xport_d3ddi.c` |
| 开发板判据切片 | `board-checks.psd1` |
| 单测 | mesa 的 `src/panfrost/d3d12/tests/d3d12_adapter_test.c`、`d3d12_heap_test.c`、`d3d12_resource_test.c`、`d3d12_shared_test.c`、`d3d12_cmd_list_test.c`、`d3d12_marker_test.c`、`d3d12_queue_test.c`、`d3d12_caps_test.c`；`src/panfrost/lib/kmod/pan_wddm_umdetw_test.c`、`pan_wddm_xport_d3d12_test.c` |
| 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `memory_free`、`memory_set_log_owner`、`queue_submit`、`queue_submit_markers` | mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` |

## 本目录的文件

- [design.md](design.md)：注册与注销、属主规则、放置资源的记录、销毁次序、标记的数据流与现状、设计选择。
- [reference.md](reference.md)：注册与属主的接口、后端表与 PanVK 一侧的签名、属主与用途的取值、1071 与 `pfnSetMarker` 的回答、日志行。
- [platform.md](platform.md)：分配日志的系统规则（负载、何时输出、解除参数）、D3D12 驱动句柄的口径、批量标记与历史缓冲的系统要求、驱动一侧要满足的条件。
- [testing.md](testing.md)：单测的组名、电脑上的探针自测、上板时要核对的项、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

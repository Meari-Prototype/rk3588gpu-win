---
id: D12-QUE-QUEUE
title: 命令队列
paths:
  - mesa:src/panfrost/d3d12/d3d12_queue_rules.h
  - mesa:src/panfrost/d3d12/d3d12_queue.h
  - mesa:src/panfrost/d3d12/d3d12_queue.c
  - mesa:src/panfrost/d3d12/d3d12_queue_area.c
  - mesa:src/panfrost/d3d12/d3d12_queue_panvk.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_queue.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_queue.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
---
# 命令队列

命令队列：建队列参数的校验、队列类型的日志名与命令列表能否交给队列的判定，以及一个队列对应的 PanVK GPU 队列与它的内核上下文。

## 职责

- 负责：`D3D12DDIARG_CREATECOMMANDQUEUE_0050` 的逐字段校验（`QueueFlags`、`NodeMask`、`QueueCreationFlags` 与 `SchedulingGroup`）；队列类型的日志名；命令列表能否交给给定队列的判定。
- 负责：前端队列对象与三个设备核心表项 `pfnCalcPrivateCommandQueueSize`、`pfnCreateCommandQueue` 与 `pfnDestroyCommandQueue`。队列对象就地构造在运行时给的私有内存里，记运行时命令队列句柄、类型、后端队列、提交锁、提交次数与最后一个信号点。
- 负责：设备后端表里的队列五项（`queue_create`、`queue_destroy`、`queue_submit`、`timestamp_info`、`device_lost`）中的建与拆。`queue_create` 在传输的按队列区段内建出内部逻辑设备上的一条 PanVK GPU 队列，`queue_destroy` 按相反次序拆掉它。
- 不负责：把命令列表交给队列的上下文，归[提交](../submission/README.md)（`D12-QUE-SUB`）。
- 不负责：队列优先级的映射（创建标志到优先级），归[队列优先级](../priority/README.md)（`D12-QUE-PRIO`）。
- 不负责：栅栏对象与 GPU 侧的信号、等待，归[栅栏](../fences/README.md)（`D12-QUE-FENCE`）。
- 与 PanVK 后端接口的分工：接口声明与规则归[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）；PanVK 一侧的队列实现归本模块（`D12-QUE-QUEUE`），本模块按后端表调用建拆与提交。
- 不负责：分页队列与视频队列，归内核的分页路径与视频模块。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_queue_rules.h` | 本模块的纯函数：建队列参数的校验、队列类型名、命令列表与队列的配对 |
| mesa 的 `src/panfrost/d3d12/d3d12_queue.h`、`d3d12_queue.c` | 前端队列对象与三个设备核心表项：算私有内存大小、建队列、拆队列 |
| mesa 的 `src/panfrost/d3d12/d3d12_queue_area.c` | queues 一区的按区填表：把三个设备核心表项与命令队列表的 `pfnExecuteCommandLists` 装进表 |
| mesa 的 `src/panfrost/d3d12/d3d12_queue_panvk.c` | 设备后端表的队列五项：`queue_create`、`queue_destroy`、`queue_submit`、`timestamp_info`、`device_lost`；建队列在传输的按队列区段内调 PanVK 一侧的入口 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_queue.c` | PanVK 一侧的队列：建一条 GPU 队列与完成时间线、提交、等待、拆 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_queue_rules_test.c` | 纯函数的单测（`D12-QUE-QUEUE`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_queue_test.c` | 前端队列对象的单测（`D12-QUE-QUEUE (object)`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c` | 经后端表建拆队列的用例（`D12-PVK-DEV`） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_queue.h` | 内部接口的"队列"一节（子头，只经伞头 `panvk_d3d12.h` 包含）：`panvk_d3d12_internal_queue_create`、`panvk_d3d12_internal_queue_destroy`、`panvk_d3d12_internal_queue_submit` |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `device_lost`、`queue_create`、`queue_destroy`、`queue_submit`、`timestamp_info` |

## 本目录的文件

- [design.md](design.md)：队列类型、校验规则、命令列表与队列的配对、设计选择。
- [reference.md](reference.md)：纯函数的接口、接受的取值、拒绝的字段与原因短语、常量与日志行。
- [testing.md](testing.md)：单测的用例表与开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
<!-- docs-tree:deps:end -->

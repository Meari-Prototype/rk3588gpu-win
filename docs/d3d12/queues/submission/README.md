---
id: D12-QUE-SUB
title: 提交
paths:
  - mesa:src/panfrost/d3d12/d3d12_queue.h
  - mesa:src/panfrost/d3d12/d3d12_queue.c
  - mesa:src/panfrost/d3d12/d3d12_queue_area.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_queue.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_queue.h
  - mesa:src/panfrost/d3d12/d3d12_queue_panvk.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
---
# 提交

提交：把一批 PanVK 命令缓冲一次交给队列的上下文，并在完成时间线上信号下一个点。

## 职责

- 负责：前端入口 `pfnExecuteCommandLists`。它收下 `D3D12DDI_HCOMMANDLIST` 数组，逐张校验可提交对象，把命令缓冲按列表次序拼成一批，在队列的锁内经设备后端表交给队列。
- 负责：可提交对象 `struct d3d12_queue_submittable` 的定义与校验规则。命令列表对象以它为首成员。
- 负责：PanVK 一侧的提交入口 `panvk_d3d12_internal_queue_submit`。它把一批命令缓冲经设备分发表的 `QueueSubmit2` 一次交给队列的内核上下文，信号队列的完成时间线。
- 负责：设备后端表的提交项 `queue_submit`。它把前端的队列、命令缓冲与条数转给 PanVK 一侧的入口，按设备后端表的规则折算返回码。
- 负责：提交点。每次提交信号完成时间线的下一个点，点从 1 起每次加 1；调用方据此等待与核对完成。
- 负责：校验失败与提交失败的错误回报。经 `pfnSetErrorCb` 只报运行时允许的 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`：内存不足报前者，校验失败、没有队列后端与其余提交失败报后者。
- 负责：设备已移除时的处置。移除之后整批丢弃、计数，每台设备至多报一次 `D3DDDIERR_DEVICEREMOVED`，之后的批不再报。移除的判定与标志归[设备移除与恢复](../../integration/device-removed/README.md)（`D12-INTG-RMVD`）。
- 不负责：命令缓冲的录制与命令列表对象的布局，归[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）。本模块只按可提交对象的约定读取。
- 不负责：栅栏对象与 GPU 侧的信号、等待，归[栅栏](../fences/README.md)（`D12-QUE-FENCE`）。
- 不负责：队列的建立与拆除，归[命令队列](../command-queues/README.md)（`D12-QUE-QUEUE`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_queue.h` | 可提交对象 `struct d3d12_queue_submittable` 与魔数；`pfnExecuteCommandLists` 的声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_queue.c` | `pfnExecuteCommandLists` 的实现：校验、拼接、队列锁、错误回报 |
| mesa 的 `src/panfrost/d3d12/d3d12_queue_area.c` | 把 `pfnExecuteCommandLists` 装进命令队列表 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_queue.c` | `panvk_d3d12_internal_queue_submit` 的实现（与建拆队列在同一个文件） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_queue.h`） | 入口的声明与调用规则（"队列"一节） |
| mesa 的 `src/panfrost/d3d12/d3d12_queue_panvk.c` | 设备后端表的提交项 `queue_submit`，转给 PanVK 一侧的入口 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_queue_test.c` | 前端提交的用例：一张、三张、0 张；拒绝；后端失败；同一队列两个线程各提交 50 次 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c` | PanVK 一侧的提交用例：0 个命令缓冲、一个空命令缓冲、提交失败；经后端表提交一次空批 |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `query_pool_create`、`queue_submit`、`queue_submit_markers` |

## 本目录的文件

- [design.md](design.md)：提交的流程、同步性与次序、失败时的行为、设计选择。
- [reference.md](reference.md)：入口的接口、提交点、日志行。
- [testing.md](testing.md)：单测的用例与开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
<!-- docs-tree:deps:end -->

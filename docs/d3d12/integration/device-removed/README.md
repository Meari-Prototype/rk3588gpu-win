---
id: D12-INTG-RMVD
title: 设备移除与恢复
paths:
  - mesa:src/panfrost/d3d12/d3d12_removed_rules.h
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - mesa:src/panfrost/d3d12/d3d12_queue.c
  - mesa:src/panfrost/d3d12/d3d12_queue_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/d3d12/d3d12_residency.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_queue.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_device.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_queue.h
  - mesa:src/panfrost/d3d12/tests/d3d12_removed_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_device_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_test.c
---
# 设备移除与恢复

GPU 复位之后报设备移除；移除之后提交、显存类回调与队列的处置。

## 职责

- 负责：判定哪些返回码表示设备已移除。五个码是 `D3DDDIERR_DEVICEREMOVED`、`DXGI_ERROR_DEVICE_REMOVED`、`DXGI_ERROR_DEVICE_HUNG`、`DXGI_ERROR_DEVICE_RESET` 与 `DXGI_ERROR_DRIVER_INTERNAL_ERROR`；判定是纯函数，在 `d3d12_removed_rules.h`。
- 负责：设备对象上的三个认领/状态标志（`removed`、`removed_reported`、`removed_drop_logged`）与两个计数（`removed_dropped`、`removed_suppressed`）；`removed_where` 与 `removed_hr` 是第一次置位的记录。以上字段在 `struct d3d12_device` 的末尾；标志只置不清。
- 负责：提交入口在设备已移除时整批丢弃并计数，每台设备经 `pfnSetErrorCb` 至多报告一次 `D3DDDIERR_DEVICEREMOVED`（`d3d12_queue.c` 的 `d3d12_queue_execute_command_lists`）。
- 负责：置位的来源。提交入口报出的移除码、七个显存类回调返回的移除码、后端 `device_lost` 查询为真、拆队列交回移除码或等待超时。
- 负责：PanVK 一侧每处 CPU 等待之前读 kmod 设备的移除标志。已移除时不等，返回 `VK_ERROR_DEVICE_LOST`；拆队列由前端传 `skip_wait`（`panvk_d3d12_queue.c`）。
- 负责：拆队列等待的结果折算成 `HRESULT`，以及拆设备时的一行汇总（第一次置位的地方、返回码、丢弃的批数、没再报的次数）。
- 不负责：复位的执行、引擎重启与 TDR 的阶段，归 [GPU 内核驱动](../../../kmd/recovery/README.md) 与 [TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)。
- 不负责：提交的流程、可提交对象与提交点，归[提交](../../queues/submission/README.md)（`D12-QUE-SUB`）。本模块只定移除之后这一段的行为。
- 不负责：队列的建立与拆除、PanVK GPU 队列本身，归[命令队列](../../queues/command-queues/README.md)（`D12-QUE-QUEUE`）。
- 不负责：显存类回调的调用条件与返回值处理，归[显存堆](../../memory/heaps/README.md)（`D12-MEM-HEAP`）与[驻留与逐出](../../memory/residency/README.md)（`D12-MEM-RES`）。
- 不负责：DRED 的自动面包屑与页错误信息，归 [DRED 与页错误信息](../dred/README.md)（`D12-INTG-DRED`）。

## 代码位置

| 内容 | 位置 |
|---|---|
| 五个移除码的判定、码到名字、提交与拆队列结果的折算、只做一次的认领 | mesa 的 `src/panfrost/d3d12/d3d12_removed_rules.h` |
| 设备上的标志、计数与置位、查询、认领的函数 | mesa 的 `src/panfrost/d3d12/d3d12_device.h` 与 `d3d12_device.c` |
| 提交入口的丢弃、报告与计数；拆队列的置位与 `skip_wait` | mesa 的 `src/panfrost/d3d12/d3d12_queue.c` |
| 后端表的 `queue_destroy` 与 `device_lost` | mesa 的 `src/panfrost/d3d12/d3d12_queue_panvk.c` |
| 显存类回调失败分支的置位 | mesa 的 `src/panfrost/d3d12/d3d12_heap.c`、`d3d12_residency.c` |
| CPU 等待之前的移除检查、拆队列的 `skip_wait` | mesa 的 `src/panfrost/vulkan/panvk_d3d12_queue.c` |
| 接口声明与调用规则 | mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_device.h`、`panvk_d3d12_api_queue.h`）的"队列"一节 |
| 单测 | mesa 的 `src/panfrost/d3d12/tests/d3d12_removed_rules_test.c`、`d3d12_device_test.c`、`d3d12_queue_test.c` |
| 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `device_lost`、`queue_destroy` | mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` |

## 本目录的文件

- [design.md](design.md)：置位的来源与判定次序、只报一次与丢弃、等待与 `skip_wait`、拆设备汇总、设计选择。
- [reference.md](reference.md)：五个移除码与名字、判定与折算的纯函数、设备上的字段与函数、后端表两项的签名与返回值、三行日志的原文。
- [platform.md](platform.md)：GPU 复位与设备移除之后的外部规则：复位条件与范围、旧设备与栅栏的状态、应用经 API 看到什么、回调与内核调用的返回码、错误报告的类别、硬件调度与软件调度的差别、与 D3D11 前端的对照。
- [testing.md](testing.md)：单测的组名与覆盖范围、电脑上的自测、上板时要核对的项、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

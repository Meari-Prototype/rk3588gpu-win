---
id: D12-INTG-DRED
title: DRED 与页错误信息
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_copy.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_panvk.c
  - mesa/tests/d3d12probe/d3d12probe_hang.h
---
# DRED 与页错误信息

自动面包屑依赖的立即写入；页错误时的分配信息。

## 职责

- 负责：驱动为自动面包屑提供的立即写入。`pfnWriteBufferImmediate` 经后端表录进命令缓冲，一次写 4 字节；模式 `MARKER_OUT` 先录一条全局屏障再写，使这一项之前的命令全部完成（`d3d12_cmd_copy.c` 的 `d3d12_cmd_list_write_buffer_immediate`）。
- 负责：说明面包屑的插入、计数与读回由运行时做：运行时为每张图形命令列表建一个 `D3D12_AUTO_BREADCRUMB_NODE`，设备移除被检出后把节点串成链表交给应用；驱动只保证自己写的标记按时序执行。
- 负责：页错误一侧的两种上报。硬件调度未声明时报 `DXGK_INTERRUPT_DMA_PAGE_FAULTED`（`RkgReportPageFaulted`，`driver/report.c`；调用点在 `driver/submit.c` 与 `driver/vid_reset.c`）。
- 负责：已声明硬件调度时报 `DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED`（`RkgHwqReportPageFaulted`，`driver/hwq.c`），肇事作业由 `RkgHwqFaultPlan` 选出。两种上报的规则见[页错误处理](../../../kmd/recovery/page-faults/README.md)（`KMD-RCV-PF`）。
- 不负责：页错误时的分配信息（`GetPageFaultAllocationOutput` 返回的分配、地址与历史）。它经运行时的 `ID3D12DeviceRemovedExtendedData` 交出，由设备 `QueryInterface` 取到；`driver/` 与 mesa 的 d3d12 侧都没有这项入口。
- 不负责：设备移除的判定、置位与提交处置，归[设备移除与恢复](../device-removed/README.md)（`D12-INTG-RMVD`）。
- 不负责：复位的执行与 TDR 的阶段，归 [GPU 内核驱动](../../../kmd/recovery/README.md) 与 [TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 立即写入与 `MARKER_OUT` 的屏障（`pfnWriteBufferImmediate` 的实现） | mesa 的 `src/panfrost/d3d12/d3d12_cmd_copy.c` 的 `d3d12_cmd_list_write_buffer_immediate` |
| 把入口装进命令列表表 | mesa 的 `src/panfrost/d3d12/d3d12_cmd_area.c` |
| 后端表的 `cmd_update_buffer` 与 `cmd_barrier`（写 4 字节与录屏障） | mesa 的 `src/panfrost/d3d12/d3d12_cmd_panvk.c` |
| 探针的 `-hang` 组与面包屑一步 | mesa 的 `tests/d3d12probe/d3d12probe_hang.h` |

## 限制

- 页错误的分配信息由运行时还是 dxgkrnl 填、驱动是否需补，仓库里没有依据（待核对）；本模块文档也没有这一节。

## 本目录的文件

- [design.md](design.md)：驱动只靠立即写入、面包屑由运行时插入与读回、探针怎样核对"最后完成的一项"、设计选择。
- [platform.md](platform.md)：自动面包屑的外部规则：运行时怎样插入、面包屑缓冲要满足什么条件、驱动一侧的两处入口、本驱动现状，以及查不到的四项。
- [testing.md](testing.md)：电脑上的自测、开发板上要核对的项、验证记录。
- [troubleshooting.md](troubleshooting.md)：自动面包屑读不出期望结果时的现象、原因、怎么查与处理。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

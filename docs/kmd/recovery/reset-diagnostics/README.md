---
id: KMD-RCV-DIAG
title: 复位诊断信息
paths:
  - driver/ddi.c
  - driver/ddi_tdr.c
  - driver/device.c
  - driver/rk3588gpu.h
  - driver/log.c
  - driver/hwq_calc.c
---
# 复位诊断信息

Windows 在 TDR 的第一阶段调 `DxgkDdiCollectDbgInfo`。驱动把内核日志环的尾部交给系统，并附上最近一次复位的原因码。

## 职责

- 实现 `DxgkDdiCollectDbgInfo`：把日志环尾部拷进系统给的缓冲（`RkgDxgkCollectDbgInfo`，本体是 `RkgCollectDbgInfoBody`）。
- 接口版本 3.2 起另挂第二版入口 `RkgDxgkCollectDbgInfo2`：在硬件调度下读系统的引擎超时载荷，记一行日志，把 `hContext` 填成 NULL。
- 在 `pExtension` 里填 `BucketingKey`（最近一次复位原因）与 `CurrentDmaBufferOffset`（恒 0）。
- 用 StartDevice 预分配的 16 KiB 非分页暂存区中转，避免在自旋锁下写系统的分页缓冲。
- 在 IRQL 高于 PASSIVE 时只填扩展、不拷日志，并记一行日志。
- 用忙标志防重入；抢不到时跳过拷贝。
- 记录本 DDI 的调用次数。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 日志环的结构、行格式、日志文件与轮转、注册表 `SavedLog` | [内核日志](../../diagnostics/kernel-log/README.md) |
| 复位 ①～⑧ 的步骤、`BucketingKey` 用的原因何时更新 | [TDR 复位与重启](../tdr/README.md) |
| 固件无应答、命令超时、队列无进展的检测 | [故障检测](../fault-detection/README.md) |
| DDI 计数表、故障注入、手动复位 | [诊断计数与故障注入](../../diagnostics/counters-fault-injection/README.md) |
| 页错误的解码与 `DMA_PAGE_FAULTED` | [页错误处理](../page-faults/README.md) |
| 蓝屏码与整卡复位的失败路径 | [TDR 复位与重启](../tdr/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/ddi_tdr.c`、`driver/ddi.c` | `RkgDxgkCollectDbgInfo` 与 `RkgDxgkCollectDbgInfo2` 两个入口、共用的本体 `RkgCollectDbgInfoBody`（`ddi_tdr.c`）；包装 `RkgLogCollectDbgInfo` 与 DDI 表项（`ddi.c`）。 |
| `driver/device.c` | 暂存区的分配与三处释放（StartDevice 失败、StopDevice、RemoveDevice）。 |
| `driver/rk3588gpu.h` | `GPU_DEVICE.DbgInfoStage` 字段。 |
| `driver/log.c` | `GpuLogRead`、`GpuLogTotal`：环尾读取与总长度。 |
| `driver/hwq_calc.c` | `RkgHwqTdrPlan`：第二版入口读载荷的判定。 |

## 依赖

- 依赖：`driver/log.c` 的环与自旋锁；`driver/device.c` 的暂存区；`driver/engine.c` 的 `LastResetReason`。
- 被依赖：dxgkrnl 的 TDR 第一阶段；排障时读日志的人。

## 本目录的文件

- [design.md](design.md)：一次调用的流程、IRQL 与分页内存规则、暂存区归属、快照语义、设计选择。
- [reference.md](reference.md)：DDI 契约、返回值的条件、日志行、计数器、与复位原因的接口。
- [platform.md](platform.md)：Windows 侧的调用时机与缓冲规则、板上实测值。
- [testing.md](testing.md)：开发板测试步骤、判据、验证记录、未覆盖项。
- [troubleshooting.md](troubleshooting.md)：现象、原因、查法、处理。

## 术语

| 术语 | 指代 |
|---|---|
| `CollectDbgInfo` | `DxgkDdiCollectDbgInfo`，系统取诊断信息的一次调用 |
| 暂存区 | `GPU_DEVICE.DbgInfoStage`，16 KiB 非分页缓冲 |
| 日志环 | `log.c` 的 2 MB 静态环 |
| 快照 | 一次调用拷进系统缓冲的那段环尾内容 |
| `pExtension` | `DXGKARG_COLLECTDBGINFO` 的可选出参结构 |
| `BucketingKey` | `pExtension` 的字段，系统用于归类的键 |
| 落盘 | 把环里未写进日志文件的内容追加到文件 |

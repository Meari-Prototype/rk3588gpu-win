---
id: KMD-DIAG-ETW
title: ETW 事件与诊断报告
paths:
  - driver/etw.c
  - driver/etw.h
  - driver/device.c
  - driver/diaginfo.h
  - driver/ddi.c
  - driver/ddi_misc.c
  - driver/rk3588gpu.vcxproj
---
# ETW 事件与诊断报告

本模块让 GPU 内核驱动向 ETW 输出事件，并处理 Windows 的诊断报告接口。内核驱动自己的 provider 输出复位、MMU 故障、固件停启、抢占、分页与翻页完成事件；启动失败的诊断数据（`CollectDiagnosticInfo`）已实现；诊断报告不做。D3D 用户态驱动按系统规定的 provider 报分配日志，代码在 mesa，本文只写它与内核侧的交接与工具。

## 职责

- 负责：注册与注销 TraceLogging provider；14 个事件的内容与挂点；`DxgkDdiControlEtwLogging` 的状态保存；启动失败时经 `DxgkDdiCollectDiagnosticInfo` 交日志环尾与两个字符串。
- 不负责：驱动自己的文本日志，归[内核日志](../kernel-log/README.md)（`KMD-DIAG-KLOG`）；计数器与故障注入，归[诊断计数与故障注入](../counters-fault-injection/README.md)（`KMD-DIAG-FINJ`）；诊断 Escape，归[诊断类 Escape](../diag-escapes/README.md)（`KMD-DIAG-DESC`）；用户态驱动的资源创建与映射本身，归[D3D 用户态驱动](../../../d3d-umd/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| provider 与事件 | `KMD-DIAG-ETW-EVENT` | provider 的注册注销、关键字、14 个事件的字段与 IRQL、`ControlEtwLogging` 的状态 | `driver/etw.c` 的 `RkgEtwInit`、`RkgEtwUninit`、`RkgEtwResetRequest`、`RkgEtwResetFromTimeout`、`RkgEtwRestartFromTimeout`、`RkgEtwResetEngine`、`RkgEtwMmuFault`、`RkgEtwFirmwareHalt`、`RkgEtwFirmwareReload`、`RkgEtwPreempt`、`RkgEtwPagingOp`、`RkgEtwFlipDone`、`RkgEtwControlLogging`；`driver/etw.h` |
| 启动失败的诊断数据 | `KMD-DIAG-ETW-DIAG` | 按 PDO 找设备、两个字符串的拼装、日志环尾数据块、截断与拒绝的日志行 | `driver/device.c` 的 `RkgDxgkCollectDiagnosticInfo`；`driver/diaginfo.h` 的 `RkgDiagBucket`、`RkgDiagDescription`、`RkgDiagStepToken`；`driver/ddi.c` 的挂表与包装 |

## 边界

| 不归本模块 | 归谁 |
|---|---|
| 驱动自己的文本日志（内存环、写穿文件、`SavedLog`） | [内核日志](../kernel-log/README.md) |
| 计数器与故障注入 | [诊断计数与故障注入](../counters-fault-injection/README.md) |
| 诊断 Escape 与诊断工具 | [诊断类 Escape](../diag-escapes/README.md) |
| 系统侧 ETW 会话怎么开、怎么过滤 | [dxgkrnl 的其它规则](../../../external/dxgkrnl/other.md#诊断与性能数据) |
| 用户态驱动的资源创建、映射与重命名本身，以及分配日志的语义映射 | [D3D 用户态驱动](../../../d3d-umd/README.md)；本模块只写 provider 契约与工具 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/etw.c` | 唯一包含 `TraceLoggingProvider.h` 的文件；provider 定义、注册注销、每个事件一次 `TraceLoggingWrite` |
| `driver/etw.h` | 关键字、事件级别、事件入口原型、抢占结果码 |
| `driver/device.c` | `RkgDxgkCollectDiagnosticInfo` 本体 |
| `driver/diaginfo.h` | 两个字符串的拼装与数据块长度，纯函数，主机单测与内核编同一份 |
| `driver/ddi.c`、`driver/ddi_misc.c` | `DxgkDdiCollectDiagnosticInfo` 的包装与初始化表挂点（`ddi.c`）；`RkgDxgkControlEtwLogging`（`ddi_misc.c`） |
| `driver/rk3588gpu.vcxproj` | 关闭 WPP 跟踪；事件走 `driver/etw.c` |

## 依赖

- 依赖内核的 ETW 导出（`EtwRegister`、`EtwWriteTransfer`）与 `TraceLoggingProvider.h` 生成的事件元数据。
- 依赖各挂点所在模块：复位（`driver/reset.c`、`driver/ddi_tdr.c`）、MMU 故障（`driver/hw.c`）、固件（`driver/fw.c`）、抢占（`driver/submit.c`）、分页（`driver/paging.c`）、翻页（`driver/dispout_irq.c`）。
- 被 WPA、GPUView 与 `tracerpt` 消费；分配日志的会话由 WPR 的 GPU 档或临时 `logman` 会话采集。

## 本目录文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | provider、事件、`ControlEtwLogging`、启动失败的诊断数据、开销与开关、设计选择 |
| [reference.md](reference.md) | provider 的名字与 GUID、关键字、事件与字段、日志行、开会话的命令 |
| [testing.md](testing.md) | 开发板上的采集步骤、电脑上的解码命令与判据、解码脚本的自测、验证记录 |

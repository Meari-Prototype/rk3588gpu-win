---
id: VID-ENG-RST
title: 超时与单引擎复位
paths:
  - driver/video_calc.h
  - driver/video_rst_calc.h
  - driver/vdec.c
  - driver/vid_reset.c
  - driver/video_hw.c
  - driver/video_venc_hw.c
  - driver/ddi.c
  - driver/ddi_tdr.c
  - driver/report.c
  - driver/reset.c
  - driver/video.h
---
# 超时与单引擎复位

每作业超时；视频节点的单引擎复位；整卡复位时清队列。

视频作业有可能不再完成：码流有错、寄存器写错、单元在总线侧停住。每作业有一个 1.2 秒的软件预算（严格早于 TDR 假设 2 s）；超时之后只报 Status=3、只复位视频单元，3D 节点的作业、状态与排队不受影响。系统要求单引擎复位时也采用同一条路径。

## 职责

- 每个作业启动时起一次超时计时，完成或失败时撤销。
- 超时后按软复位、硬复位的顺序尝试；硬复位之后重新打开两组 IOMMU 的分页。
- 应答节点 1 的 `ResetEngine` 与 `QueryEngineStatus`。
- 整卡复位时清空视频队列并复位视频单元。
- 把解码器的错误位写进日志。

## 边界

- 软复位与硬复位的步骤表归[复位](../../platform/reset/README.md)；本模块决定什么时候执行哪一种。
- 两组 IOMMU 的打开与关闭归[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)。
- 页错误引起的失败归[视频页错误](../../iommu/page-faults/README.md)。
- 3D 节点的整卡复位（TDR）归[故障与恢复](../../../kmd/recovery/README.md)；本模块只在它的步骤里加一处清视频队列。
- 完成上报归[作业执行与完成](../jobs/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 超时判定、复位计划、动作清单与"复位期间不收作业" | `driver/video_rst_calc.h`（经伞头 `driver/video_calc.h` 包含），纯函数 |
| 定时器、DPC 与工作项的初始化与释放 | `driver/vid_reset.c` 的 `RkgVidRstInit`、`RkgVidRstDone`；调用点在上电链的末步与下电链的第 1 步之前（`driver/video_hw.c`） |
| 复位的执行 | `driver/vid_reset.c` 的 `RkgVidRecoverEngine`、`RkgVidTdrReset`、`RkgVidTdrRestart`、`RkgVidSlowReset` |
| 编码核失败作业的同步软复位 | 判定 `driver/video_rst_calc.h` 的 `RkgVidFailSoftRst`，收尾动作 `RkgVidFailEnd`；调用 `driver/vdec.c` 的 `vidJobDpcRun`；入口 `driver/video_venc_hw.c` 的 `RkgVidVencFailSoftReset`、`RkgVidVenc1FailSoftReset`，残留状态位的丢弃 `RkgVidVencFailPendDrop`、`RkgVidVenc1FailPendDrop` |
| 复位之后补写两组的 `INT_MASK` | `driver/video_hw.c` 的 `RkgVidIrqMaskOn` |
| 页错误的上报 | `driver/vid_reset.c` 的 `vidPfReport`（载荷交给 `driver/report.c` 的每节点上报器 `RkgReportPageFaulted`） |
| `ResetEngine` 的分流 | `driver/ddi_tdr.c` 的 `RkgDxgkResetEngine`（`RkgErResetVideoNode`），加一处调用 |
| 整卡复位时清队列 | `driver/ddi.c` 的 `RkgDxgkResetFromTimeout`、`RkgDxgkRestartFromTimeout`；慢复位的 `driver/reset.c` 的 `RkgResetRun` |
| `QueryEngineStatus` 的回答 | `driver/ddi.c`，取值见[节点与上下文的接口](../nodes/reference.md) |
| 定时器、DPC、工作项与计数 | `GPU_VIDEO`（`driver/video.h`） |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 超时的计时与判定、复位路径的三种情况、复位之后的恢复、整卡复位、抢占与复位的顺序、并发与加锁、设计选择 |
| [reference.md](reference.md) | 判定函数的输入输出、`ResetEngine` 与 `QueryEngineStatus` 的行为、计数器、日志行 |
| [testing.md](testing.md) | 判定函数的单测（完成、错误位、超时、页错误各一例）与开发板判据 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）、[调度与提交](../../../kmd/scheduling/README.md)（`KMD-SCH`）
被依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[硬件编码与 MFT](../../encode/README.md)（`VID-ENC`）、[视频测试与验证](../../testing/README.md)（`VID-TEST`）
<!-- docs-tree:deps:end -->

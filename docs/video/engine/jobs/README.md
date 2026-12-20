---
id: VID-ENG-JOB
title: 作业执行与完成
paths:
  - driver/vdec.c
  - driver/ddi.c
  - driver/hw.c
  - driver/video_hw.c
  - driver/paging.c
  - driver/video.h
  - driver/video_calc.h
---
# 作业执行与完成

每引擎队列：切目录、清 TLB、写寄存器、启动；按节点报告完成。

视频单元没有命令处理器，作业由内核直接写寄存器启动。节点 1 的提交在 `driver/ddi.c` 的提交入口分流到 `driver/vdec.c`：校验通过后进队列，启动时切换本进程的影子页目录，写寄存器，写启动位，等待中断。ISR 读状态、清源、上报完成，DPC 启动下一个作业。

## 职责

- 接收节点 1 的提交，校验后拷进队列（写表一次拷完，之后不再访问用户态缓冲）。
- 启动作业：切换页目录、清除 TLB、写用户条目、写内核自管的寄存器、写启动位。
- 在 DPC 里判完成、经同步例程上报 `DMA_COMPLETED`（节点 1），再启动下一个作业。
- ISR 只搬读数：它不认识作业，也不因为作业在运行而多读一个寄存器。
- 节点 1 的抢占请求在作业结束时应答。
- 下电与进程销毁时清队列：按队列顺序补报完成，不把作业留在队列里（下电之后不会再有完成判定）。

## 边界

- 提交私有数据的格式与寄存器条目归[视频提交格式](../submit-format/README.md)；哪些寄存器允许用户态写归[作业校验](../validation/README.md)。
- 页目录的内容归[影子页表](../../iommu/shadow-tables/README.md)；本模块只把它的物理地址写进 `DTE_ADDR`。
- 两组 IOMMU 的寄存器与清除 TLB 的步骤归[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)。
- 视频中断的认领与屏蔽的先后归[中断分派](../../platform/interrupts/README.md)；本模块在它的 DPC 里加一处调用。
- 超时、复位与页错误归[超时与单引擎复位](../engine-reset/README.md)与[视频页错误](../../iommu/page-faults/README.md)。
- 3D 节点的提交、调度与抢占归[调度与提交](../../../kmd/scheduling/README.md)；本模块不修改它的代码，只在上报完成的函数上加一个节点序参数。

## 代码位置

| 内容 | 位置 |
|---|---|
| 提交分流、校验后的入队、启动作业、完成判定、抢占应答 | `driver/vdec.c` |
| 提交入口与抢占入口的分流点、视频节点的上报（每节点上报器，`vdec.c` 直接调用） | `driver/ddi.c` 的 `RkgDxgkSubmitCommandVirtual`、`RkgDxgkPreemptCommand`、`RkgReportCompleted`、`RkgReportPreempted`、`RkgReportPageFaulted` |
| DPC 里的一行调用 | `driver/hw.c` 的 `RkgDxgkDpcRoutine`（`RkgVidJobDpc`，排在 `RkgVidDpc` 之前） |
| ISR | `driver/video_hw.c` 的 `RkgVidIsr`（本模块不改） |
| 清队列的三处调用 | `driver/video_hw.c` 的 `RkgVidLifeDown`（下电链清标志之后）、`driver/paging.c` 的 `RkgDxgkDestroyProcess`（还影子页表之前）、`driver/vdec.c` 的 `RkgVidRstInit`（上电时清掉上一次下电之后才进来的作业） |
| 队列、标志与计数 | `driver/video.h` 的 `GPU_VIDEO` |
| 启动序列的逐笔生成、状态判定、启动前的五道判定 | `driver/video_calc.h` 的 `RkgVidJobStep`、`RkgVidJobJudge`、`RkgVidJobStartCheck` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 提交分流与队列、启动序列的九步、ISR 与 DPC 的分工、抢占、并发与加锁、设计选择 |
| [reference.md](reference.md) | 提交入口的受理条件、启动序列逐笔寄存器、ISR 与 DPC 的判定表、计数器、日志行 |
| [testing.md](testing.md) | 状态判定的单测（完成、错误位、超时、页错误各一例）与开发板判据 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）、[调度与提交](../../../kmd/scheduling/README.md)（`KMD-SCH`）
被依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[硬件编码与 MFT](../../encode/README.md)（`VID-ENC`）、[视频测试与验证](../../testing/README.md)（`VID-TEST`）
<!-- docs-tree:deps:end -->

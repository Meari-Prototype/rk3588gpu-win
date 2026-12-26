---
id: VID-MMU-PF
title: 视频页错误
paths:
  - driver/video_calc.h
  - driver/video_rst_calc.h
  - driver/video_life_calc.h
  - driver/vdec.c
  - driver/vid_reset.c
  - driver/vmmu.c
  - driver/video_hw.c
  - driver/video.h
---
# 视频页错误

故障地址对到进程与上下文；作业判失败，上报并复位视频引擎。

视频单元经自己的 IOMMU 访问内存，访问到没有映射的地址时两组 IOMMU 各有一路中断。中断进同一个 ISR，DPC 里解出故障地址、读写与归属，按 WDDM 上报页错误，然后复位视频引擎。3D 节点不受影响。

## 职责

- 解出故障的种类、读写与地址。
- 把故障归属到进程、上下文与作业栅栏号。
- 按 `DXGK_INTERRUPT_DMA_PAGE_FAULTED` 上报，节点序 1，带进程句柄。
- 上报之后复位视频引擎。

## 边界

- 故障寄存器的读取、清除顺序与命令归[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)。
- 中断的认领、`INT_MASK` 的开关归[中断分派](../../platform/interrupts/README.md)。
- 页表内容与映射范围归[影子页表](../shadow-tables/README.md)：本模块只用它判断这一段本应有没有映射。
- 复位归[超时与单引擎复位](../../engine/engine-reset/README.md)。
- 3D 节点的页错误、组终止与 `HWQUEUE_PAGE_FAULTED` 归[故障与恢复](../../../kmd/recovery/page-faults/README.md)；本模块沿用它的字段填法与单调性要求，不复用它的代码。

## 代码位置

| 内容 | 位置 |
|---|---|
| 故障解码与归属判定 | `driver/video_rst_calc.h`、`driver/video_life_calc.h`（经伞头 `driver/video_calc.h` 包含），纯函数 |
| 故障判定（DPC） | `driver/vdec.c` 的 `vidJobDpcRun` |
| 现场、上报、读回诊断与复位 | `driver/vid_reset.c` 的 `vidPfScene`、`vidPfReport`、`vidPfWalk`、`vidPfWalkVsi`、`vidRecoverRun`；`driver/vmmu.c` |
| 待处理位的传递 | `driver/video_hw.c` 的 `RkgVidIsr`、`RkgVidDpc` |
| 计数器与归属字段 | `driver/video.h` 的 `GPU_VIDEO` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 故障的产生与两次中断、归属的取法、载荷的填法、单调性、与复位和抢占的顺序、并发与加锁、设计选择 |
| [reference.md](reference.md) | 解码函数的输入输出、上报字段逐项、计数器、日志行 |
| [testing.md](testing.md) | 解码与归属的单测、开发板判据（页错误的现场由 `vdecprobe -badaddr` 制造） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频单元平台](../../platform/README.md)（`VID-PLAT`）
被依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
<!-- docs-tree:deps:end -->

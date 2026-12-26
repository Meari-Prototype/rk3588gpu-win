---
id: VID-MMU-RCB
title: SRAM 行缓冲
paths:
  - driver/video_rcb_calc.h
  - driver/vmmu.c
  - driver/video_calc.h
  - driver/video_shad_calc.h
  - driver/video_hw.c
  - driver/video.h
---
# SRAM 行缓冲

把片上 SRAM 映射进每进程预留的地址，作行缓冲。

视频单元的行缓冲是每一类行（宏块行、列、码流、滤波系数等）的临时数据区。片上 SRAM 由两个解码核各用一段，访问延迟低于系统内存。本模块按固定表算定每一类在本核 SRAM 里的位置与大小；放不进本核 SRAM 的类保留用户态给的地址。SRAM 经每进程的影子页表映射进最上面 2 MiB，单元按窗口内的地址读写。

## 职责

- 两个解码核各一个窗口：IOVA、物理地址与长度是驱动常量，映射进每进程第 2 版影子页表的目录项 1023。
- 九类行缓冲的固定放置表：寄存器、大小与放置次序。放置规则从块内偏移 0 起累加，放不下的类跳过。
- 开关 `VideoSramRcb`：为 0 时不映射窗口，影子页表的内容与没有本模块时相同。
- 影子同步的清除路径截在 `0xFFE00000`：窗口在影子的整个生命期内不变。
- 纯函数：放置（`RkgVidRcbPlace`）、一条行缓冲条目的新写值（`RkgVidRcbValue`）、按页写入影子（`RkgVidRcbShadMap`）。

## 边界

- 影子页表的形状、首次填充、叶级与上级同步、释放归[影子页表](../shadow-tables/README.md)；本模块只加两个窗口的页表项与一处清除上界。
- IOMMU 的寄存器、表项编码与打开分页归[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)。
- 作业的启动笔序、完成判定与页错误归属归[作业执行与完成](../../engine/jobs/README.md)与[视频页错误](../../iommu/page-faults/README.md)。
- 行缓冲块本身由用户态库分配与填写，本模块不改提交格式、作业校验与寄存器库。
- 硬件 CCU 的帧级协同与固定寄存器不在本模块：本驱动不经 CCU，两核调度一包按引擎分派作业。

## 代码位置

| 内容 | 位置 |
|---|---|
| 窗口常量、固定表与纯函数（放置、替换值、按页写入影子） | `driver/video_rcb_calc.h`，静态内联 |
| 建第 2 版影子时映射窗口、`RkgVidShadSramMapped` | `driver/vmmu.c` |
| 两个清除函数的 0xFFE00000 上界 | `driver/video_shad_calc.h`（经伞头 `driver/video_calc.h` 包含）的 `RkgVidShadClearSpan`、`RkgVidShadClearAll` |
| 开关的读取 | `driver/video_hw.c` 的 `RkgVidSwitchesRead`（`vidSramRcbSwitchRead`，经 `vidSwitchReadOne` 的通用开关读取） |
| 开关的结果与计数 | `driver/video.h` 的 `GPU_VIDEO`（`RcbOn`、`RcbMapFail`、`RcbSw*`） |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 两个窗口、固定表与放置规则、影子映射的时机、清除上界、并发与加锁、设计选择与限制 |
| [reference.md](reference.md) | 常量、结构、函数、开关、日志行 |
| [platform.md](platform.md) | 厂商内核与用户态库的做法、两份设备树与开发板实测 |
| [testing.md](testing.md) | 单测用例与开发板判据 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频单元平台](../../platform/README.md)（`VID-PLAT`）
被依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
<!-- docs-tree:deps:end -->

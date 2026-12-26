---
id: VID-ENG-MCORE
title: 多核调度
paths:
  - driver/video_mcore_calc.h
  - driver/video_calc.h
  - driver/video_node_calc.h
  - driver/video_rst_calc.h
  - driver/vid_ids.h
  - driver/vdec.c
  - driver/vid_mcore.c
  - driver/qai.c
  - test/core/test_vid_sched.c
  - test/hosttest_core.c
---
# 多核调度

两个解码核作同一节点的两个引擎；编码双核。打开硬件调度时视频节点照报、仍走驱动的软件调度（混合调度，见[节点](../nodes/README.md)），两核的分派不变。

第二个解码核（vdec1）与第二个编码核（编码核 1）作各自主引擎所在节点的第二个引擎：提交按上下文分派到节点内的一个引擎，完成按提交次序上报，故障与复位按引擎处理。`VideoDec1`、`VideoEnc1` 都为 0 时每个节点只有一个引擎，行为与单引擎逐笔相同。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/video_mcore_calc.h` | 分派、上报表、上下文绑定、抢占应答与节点计数的纯判定（内核与主机单测同一份） |
| `driver/vid_ids.h` | 引擎号、引擎数、主引擎数与引擎号上界（`RKG_VID_ENGINE_*`），节点序上限 `RKG_VID_NODE_MAX` |
| `driver/video_node_calc.h`、`driver/video_rst_calc.h`（经伞头 `driver/video_calc.h` 包含） | 主引擎表、节点表的引擎集合、节点复位的引擎与 `LastAbortedFenceId` 的取法 |
| `driver/vid_mcore.c` | 分派与登记（`vidMcSubmit`）、按序上报（`vidJobFinishMc`）、按节点应答抢占（`RkgVidPreempt`、`vidJobAnswerPreempt`） |
| `driver/vid_reset.c` | 节点复位（`RkgVidRecoverEngine`） |
| `driver/vdec.c` | 提交入口 `RkgVidSubmit` 调分派、推队列与完成时调按序上报 |
| `driver/video_hw.c` | 建节点表与节点的引擎集合一行（`RkgVidNodeTableBuild`、`RkgVidNodeTablePublish`，由 `qai.c` 的 `RkgVidNodesSet` 调） |
| `test/core/test_vid_sched.c` | `VID-ENG-MCORE` 一节（`TestVidMcore`），由 `test/hosttest_core.c` 调用 |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 引擎集合、分派规则、按提交次序上报、两核的故障与复位、状态表与节点计数 |
| [reference.md](reference.md) | 引擎号与上限常量、函数入口、诊断出参的位置、日志行 |
| [platform.md](platform.md) | 厂商内核与主线的两核做法、WDDM 对节点内引擎与完成次序的规定 |
| [testing.md](testing.md) | 单元测试、开发板判据与验证记录 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）、[调度与提交](../../../kmd/scheduling/README.md)（`KMD-SCH`）
被依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[硬件编码与 MFT](../../encode/README.md)（`VID-ENC`）、[视频测试与验证](../../testing/README.md)（`VID-TEST`）
<!-- docs-tree:deps:end -->

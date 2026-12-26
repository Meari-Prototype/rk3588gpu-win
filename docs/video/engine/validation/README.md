---
id: VID-ENG-VALID
title: 作业校验
paths:
  - driver/video_wtab.h
  - driver/video_valid_calc.h
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_wddm_video.h
  - driver/render.h
  - driver/vdec.c
  - driver/video.h
---
# 作业校验

按单元的可写寄存器表；地址字段在 4 GiB 以下且不在预留区；拒绝写原因。

用户态给的是一张寄存器写表。内核在写寄存器之前逐条核对：这个寄存器允不允许用户态写、有没有重复、标了地址的值落在哪里。核对全部通过才启动作业，任何一条不通过就整条提交失败，一条寄存器都不写。

## 职责

- 按提交所在节点的单元选表：头里的单元号必须等于节点的单元。
- 按单元的可写表（白名单）判断哪些偏移允许用户态写；内核自管的寄存器（启动、中断使能与软复位、中断状态、cache 的六个寄存器、工作计数与性能选择）与硬件写的状态字都不在表里。
- 拒绝重复的寄存器号。
- 按单元、按格式的地址表核对地址寄存器：标了地址的条目必须在地址表里；地址值在 4 GiB 以下、不在本进程的内核预留区、不在 `0xFFE00000` 以上。
- 每条拒绝写出对象、字段与取值；同一原因每个进程只写第一次，之后只计数。

## 边界

- 私有数据的布局与 magic、版本、条目数上限归[视频提交格式](../submit-format/README.md)。
- 校验通过的写表由[作业执行与完成](../jobs/README.md)写进寄存器并启动。
- 地址能否被视频单元访问，由[影子页表](../../iommu/shadow-tables/README.md)决定；本模块只核对地址的数值范围，不查映射是否存在。地址没有映射时作业会触发 IOMMU 页错误，见[视频页错误](../../iommu/page-faults/README.md)。
- 各寄存器的含义（宽度、码流地址、输出地址）归[解码寄存器库](../../decode-regs/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 三个单元的可写表、地址表、单元描述与唯一一份核对 `RkgVidValidSubmit` | `driver/video_wtab.h`，纯函数；只依赖 `driver/rk3588gpu_wddm.h`，用户态的写表库同样包含它 |
| 提交私有数据的长度、条目上限、长度判定与标了地址条数的纯函数（`RkgVidSubPrivSize`、`RkgVidSubMaxEntries`、`RkgVidSubPrivPlan`、`RkgVidValidIovaCount`） | `driver/video_valid_calc.h`（经伞头 `driver/video_calc.h` 包含），纯函数 |
| 预留区范围的取得 | `driver/render.h` 的 `RKG_RESV_SIZE` 与 `RKG_PROCESS` 的 `ResvStart`、`ResvSize` |
| 校验的调用点 | `driver/vdec.c` 的提交入口 |
| 计数器 | `driver/video.h` 的 `RKG_VID_JOB_ENG`（每个引擎一份） |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 可写寄存器表的依据与划分、地址范围的三个条件、重复与保留位的处理、拒绝原因的写法、并发与设计选择 |
| [reference.md](reference.md) | 允许与拒绝的寄存器偏移逐项列表、拒绝原因码与其日志原文、计数器、每条规则对应的单测输入 |
| [testing.md](testing.md) | 单测用例（合法写表一份、每条拒绝规则一例）与开发板判据 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）、[调度与提交](../../../kmd/scheduling/README.md)（`KMD-SCH`）
被依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[硬件编码与 MFT](../../encode/README.md)（`VID-ENC`）、[视频测试与验证](../../testing/README.md)（`VID-TEST`）
<!-- docs-tree:deps:end -->

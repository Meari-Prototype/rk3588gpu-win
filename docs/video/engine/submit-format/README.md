---
id: VID-ENG-SFMT
title: 视频提交格式
paths:
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_wddm_video.h
  - test/hosttest1.c
  - test/hosttest_core.c
---
# 视频提交格式

视频上下文私有数据、寄存器写表与地址标记，与用户态共用的头。

视频单元没有命令处理器：作业不是一段命令流，而是一张寄存器写表。用户态的寄存器库（mesa 的 `src/rockchip/vcodec/`）把 DXVA 结构换算成寄存器号与值的列表，内核按[作业校验](../validation/README.md)的白名单核对后逐条写寄存器，再写启动位。

两处私有数据定义在 `driver/rk3588gpu_wddm.h` 的 §21，与用户态驱动共用一个头：建视频上下文时用 `RKG_VID_CTX_PRIV`（16 字节），每次提交时用 `RKG_VID_SUB_PRIV`（3088 字节，含 384 条寄存器写表）或 `RKG_VID_SUB_ENC_PRIV`（16408 字节：2048 条的写表 `RKG_VID_SUB_PRIV_VEPU580` 之后接 8 字节的用户序号）。前者是解码节点（单元 1、2），后者是编码节点（单元 3）；两份写表的头逐字段相同，建上下文时按节点的单元号报告对应的 `DmaBufferPrivateDataSize`。

## 职责

- 规定两处私有数据的布局、magic、版本与字段取值范围：上下文一份 `RKG_VID_CTX_PRIV`，提交按单元分解码与编码两份。
- 规定寄存器条目的写法：寄存器号按字节偏移、值、以及"值是 GPU 虚拟地址"的标记。
- 规定每个单元的条目上限与私有数据的总大小，供系统切分提交。

## 边界

- 哪些寄存器允许用户态写、地址字段的取值限制归[作业校验](../validation/README.md)；本模块只定义格式，不判定合法性。
- 私有数据在提交后被拷入队列、写进寄存器，这一流程归[作业执行与完成](../jobs/README.md)。
- 3D 的上下文与提交私有数据（`RKG_CTX_PRIV`、`RKG_SUB_PRIV`）沿用现有定义，本模块不修改。
- 寄存器号的含义（哪一个寄存器是宽度、哪一个是码流地址）归[解码寄存器库](../../decode-regs/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 三个私有数据结构、magic、版本、条目上限、编码核的 core 时钟 | `driver/rk3588gpu_wddm.h` 的 §21（常量与结构在同一节，按 §21 的编号查找） |
| 布局的编译期断言 | 同上，`RKGPU_W_STATIC_ASSERT` 与 `RKGPU_W_OFFSETOF`（长度、偏移、两份写的头同址、单元号与格式号） |
| 布局与 magic 的核对用例 | `test/hosttest1.c` 的 `H64VideoSubmitFormat`（一组 37 条） |
| 按单元取长度、条目上限与副本长度的用例 | `test/hosttest_core.c` 的 `VID-ENG-SFMT` 一节（18 条） |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 两处私有数据的用途、magic 的分配、寄存器条目的编码、每个单元的条目上限与长度、版本演进、为什么不用 DMA 缓冲、并发与共用头的约束 |
| [reference.md](reference.md) | 三个结构的逐字段说明、标志位、版本与兼容规则、magic 表、日志行 |
| [testing.md](testing.md) | 布局核对用例、编译期断言、开发板上提交一次空写表的判据 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）、[调度与提交](../../../kmd/scheduling/README.md)（`KMD-SCH`）
被依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[硬件编码与 MFT](../../encode/README.md)（`VID-ENC`）、[视频测试与验证](../../testing/README.md)（`VID-TEST`）
<!-- docs-tree:deps:end -->

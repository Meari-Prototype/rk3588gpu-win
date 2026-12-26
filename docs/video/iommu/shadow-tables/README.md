---
id: VID-MMU-SHAD
title: 影子页表
paths:
  - driver/vmmu.c
  - driver/paging.c
  - driver/render.h
  - driver/video_calc.h
  - driver/video_shad_calc.h
  - driver/video.h
---
# 影子页表

每进程按视频节点最多两份目录（vdec0 的第 2 版与 AV1 的 VSI），同步 4 GiB 以下、预留区之外的映射。

视频单元经自己的瑞芯微 IOMMU 访问内存，看到的是本驱动写进它页目录的地址。这张页目录是进程 GPU 页表的影子：视频作业里的地址就是进程的 GPU 虚拟地址，内核不为它做任何换算，只维护一份内容相同的页表。

## 职责

- 每个用视频的进程按它用到的节点建影子页目录：节点 1 的第 2 版与节点 2 的 VSI 各一份，按需分配页表页。
- 同步 4 GiB 以下、内核预留区之外、`0xFFE00000` 以下的映射；两份影子由同一条分页记录同步。
- 上级表项置无效时清掉对应范围的影子表项；置有效时按 GPU 页表重建这一段。
- 清掉已经映射的表项时，对正在用这份影子执行作业的单元按 IOVA 清视频 IOMMU 的 TLB（AV1 的 VSI 没有按 IOVA 的寄存器，整表刷一次），在这一条分页记录返回之前完成。
- 需要时按物理地址读 VidMm 的 GPU 页表，读法照现有的只读走表查询。
- 进程销毁时释放它的两份影子页表。
- 范围计算写成纯函数。

## 边界

- IOMMU 的寄存器、表项编码、打开与关闭分页的步骤归[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)。
- 页错误的解读、归属与上报归[视频页错误](../../iommu/page-faults/README.md)。
- 作业开始时切换页目录、整表清 TLB 归[作业执行与完成](../../engine/jobs/README.md)；解除映射时按 IOVA 清 TLB 归本模块。
- GPU 页表本身的建立、预留区与叶表描述符归[GPU 页表与分页操作](../../../kmd/memory/page-tables/README.md)；本模块只在它的执行路径上加一个钩子，不改它的写入。
- 地址的数值范围在提交时已经核对过一次，见[作业校验](../../engine/validation/README.md)；本模块决定实际有哪些映射。

## 代码位置

| 内容 | 位置 |
|---|---|
| 影子页表的建立、同步、释放 | `driver/vmmu.c` |
| 三个入口：`UPDATE_PAGE_TABLE` 的钩子、`COPY_PAGE_TABLE_ENTRIES` 的钩子（两处都经 `RKG_PG_HOOKS.VidShadSync`，`driver/device.c` 登记）、进程销毁时的释放（持 `PagingLock`） | `driver/paging.c` 的 `RkgPgExecUpdate`、`RkgPgExecCopy`；释放由 `driver/ddi_misc.c` 的 `RkgDxgkDestroyProcess`（前半在 `driver/paging.c` 的 `RkgPgDestroyBegin`）调 |
| 每进程的两份影子指针、目录物理地址与 PTA 页物理地址 | `driver/render.h` 的 `RKG_PROCESS` 的四个字段 |
| 范围判定、槽号、同步计划与同步引擎（表页与读表经回调） | `driver/video_shad_calc.h`（经伞头 `driver/video_calc.h` 包含），静态内联 |
| 累计计数 | `driver/video.h` 的 `GPU_VIDEO`（`Shad*`） |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 影子页表的形状、首次填充、叶级与上级同步、缓存与可见性、释放、并发与加锁、设计选择与限制 |
| [reference.md](reference.md) | 纯函数的签名与输入输出、`RKG_PROCESS` 新增字段、计数器、日志行 |
| [testing.md](testing.md) | 单测用例（叶级、上级无效、上级有效、三个边界）与开发板判据 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频单元平台](../../platform/README.md)（`VID-PLAT`）
被依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
<!-- docs-tree:deps:end -->

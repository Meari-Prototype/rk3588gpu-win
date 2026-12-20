---
id: VID-MMU
title: 视频 IOMMU
paths: []
---
# 视频 IOMMU

视频单元有自己的 IOMMU：瑞芯微与 Verisilicon 两版。影子页表同步进程映射，视频页错误对回进程，SRAM 行缓冲映射进预留地址。共用数据：影子页表同步 4 GiB 以下、预留区之外的映射。它与 GPU 内核驱动的显存管理共用进程地址事实。页错误把作业判失败，交由[视频引擎与调度](../engine/README.md)复位视频引擎。边界：GPU 的 IOMMU 归 GPU 内核驱动。上述各部分已实现，开发板记录见各微模块的 testing.md；限制见各微模块的边界一节。

## 下级模块

<!-- docs-tree:begin -->
- [瑞芯微 IOMMU 第 2 版](rk-iommu/README.md)（`VID-MMU-RKMMU`）：表项编码、开关分页、清 TLB 与故障中断。
- [影子页表](shadow-tables/README.md)（`VID-MMU-SHAD`）：每进程一张目录，同步 4 GiB 以下、预留区之外的映射。
- [Verisilicon IOMMU 1.2](vsi-iommu/README.md)（`VID-MMU-VSI`）：AV1 解码器的 IOMMU，共用影子同步钩子。
- [视频页错误](page-faults/README.md)（`VID-MMU-PF`）：故障地址对到进程与上下文；作业判失败，上报并复位视频引擎。
- [SRAM 行缓冲](sram-rcb/README.md)（`VID-MMU-RCB`）：把两个解码核各自的片上 SRAM 映射进每个进程视频页表最上面的 2 MiB，作行缓冲。
<!-- docs-tree:end -->

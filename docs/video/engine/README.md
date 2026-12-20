---
id: VID-ENG
title: 视频引擎与调度
paths: []
---
# 视频引擎与调度

调度内核由节点与上下文、视频提交格式、作业校验、作业执行与完成构成。超时与单引擎复位、多核调度也归这里。视频单元报告成 GPU 适配器的视频节点，用户态把寄存器写表与地址交给节点。共用数据：视频提交格式是用户态与内核共用的头。作业校验按各单元的可写寄存器表判断。多核调度取决于硬件调度的结论。边界：上电、复位与中断归[视频单元平台](../platform/README.md)；地址翻译与页错误归[视频 IOMMU](../iommu/README.md)。上述各部分已实现，开发板记录见各微模块的 testing.md；限制见各微模块的边界一节。

## 下级模块

<!-- docs-tree:begin -->
- [节点与上下文](nodes/README.md)（`VID-ENG-NODE`）：视频解码与编码节点、视频上下文、依赖引擎组与按节点的性能数据。
- [视频提交格式](submit-format/README.md)（`VID-ENG-SFMT`）：视频上下文私有数据、寄存器写表与地址标记，与用户态共用的头。
- [作业校验](validation/README.md)（`VID-ENG-VALID`）：按单元的可写寄存器表；地址字段在 4 GiB 以下且不在预留区；拒绝写原因。
- [作业执行与完成](jobs/README.md)（`VID-ENG-JOB`）：每引擎队列：切目录、清 TLB、写寄存器、启动；按节点报完成。
- [超时与单引擎复位](engine-reset/README.md)（`VID-ENG-RST`）：每作业超时；视频节点的单引擎复位；整卡复位时清队列。
- [多核调度](multicore/README.md)（`VID-ENG-MCORE`）：两个解码核作同一节点的两个引擎；编码双核。
<!-- docs-tree:end -->

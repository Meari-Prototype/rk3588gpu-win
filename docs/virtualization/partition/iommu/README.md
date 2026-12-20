---
id: VRT-PART-IOMMU
title: IOMMU 隔离
paths: []
state: 不实施
---
# IOMMU 隔离

- 文档状态：占位。待写：职责、代码位置、验证。

上级：[GPU 分区](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

安全虚拟机要的 IOMMU 隔离，以及宿主机的 IOMMU 隔离与 DMA 重映射都做不到：GPU 不在系统 SMMU 后面。结论与依据见[GPU 分区](../README.md)的“下级模块”一节。

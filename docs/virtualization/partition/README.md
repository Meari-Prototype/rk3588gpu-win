---
id: VRT-PART
title: GPU 分区
paths: []
---
# GPU 分区

上级：[虚拟化](../README.md)。各模块总索引见[文档总入口](../../README.md)。

本中模块分清两条虚拟 GPU 路径。现有半虚拟化由系统直接管理。驱动分区接口属于另一条 GPUP 路径。两条路径不能混为一套软件配额接口。

## 两条路径

| 路径 | 系统怎样得到能力 | 本平台的结论 |
|---|---|---|
| PARAV 半虚拟化 | 驱动置 `ParavirtualizationSupported`。系统自己给出分区数与资源量，不询问驱动的分区接口 | 已能用。来宾只有用户态驱动，调用经 VMBus 到宿主内核驱动 |
| GPUP 分区 | 驱动交出完整 GPU 分区接口。虚拟设备还使用 SR-IOV、BAR/MMIO 与 MSI-X 语义 | 不实施。只交分区表不能形成可用设备，也不能控制 PARAV |

打开 `GpuPv` 后，系统列出一项 `GPUPARAV`，分区数缺省为 32。资源 profile 由 dxgkrnl 直接填常量。驱动不能通过 GPU 分区接口修改这些值。依据见[软件分区接口的系统行为](sw-partition/platform.md)。

因此，本平台没有由驱动设定每份资源上限的软件分区。现有 PARAV 仍提供来宾渲染，不能把它称为驱动实现的配额分区。

## 下级模块的边界

- [软件分区接口](sw-partition/README.md)：结论为不实施。文档说明 GPUP 与 PARAV 的选择条件、调用顺序和资源来源。
- [分区宿主机的热更新内存保存](hot-update-memory/README.md)：这对回调走 GPUP 热更新路径。当前 PARAV 不使用，不实施。
- 硬件分区与 IOMMU 隔离仍受硬件限制。这两个结论不变。

## 下级模块

<!-- docs-tree:begin -->
- [软件分区接口](sw-partition/README.md)（`VRT-PART-SWP`）：交出 GPU 分区接口（半虚拟化标志），按软件定分区数与每份显存上限。
- [分区宿主机的热更新内存保存](hot-update-memory/README.md)（`VRT-PART-HUMEM`）：Save/RestoreMemoryForHotUpdate：GPU 分区宿主机热更新驱动时保存与恢复分区内存。
- [硬件分区（SR-IOV）](sriov/README.md)（`VRT-PART-SRIOV`）：Mali-G610 没有硬件虚拟化，GPU 也不是 PCIe 设备。
- [IOMMU 隔离](iommu/README.md)（`VRT-PART-IOMMU`）：安全虚拟机要的 IOMMU 隔离，以及宿主机的 IOMMU 隔离与 DMA 重映射，都做不到：GPU 不在系统 SMMU 后面。
- [热迁移与脏位跟踪](live-migration/README.md)（`VRT-PART-LMIG`）：WDDM 3.2 的 GPU 分区热迁移与脏位跟踪：硬件没有 GPU 分区。
<!-- docs-tree:end -->

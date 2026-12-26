---
id: VRT-PART-SWP
title: 软件分区接口
paths: []
state: 不实施
---
# 软件分区接口

上级：[GPU 分区](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

本小模块评估 `DXGKDDI_GPU_PARTITION_INTERFACE`。目标是让当前半虚拟化来宾沿用 VMBus，同时由驱动决定分区数与每份资源上限。

## 结论

**做不到，不实施。** 这张接口控制 GPUP，不控制当前 PARAV。它不能把可配置配额加到现有半虚拟化路径上。

PARAV 的分区信息与资源 profile 由 dxgkrnl 自己生成。`DXGVIRTUALGPUMANAGER_PARAV::InitializeVirtualGpuManager` 不调用驱动。`ADAPTER_RENDER::GetVirtualGpuProfile` 的 PARAV 分支直接写常量。

GPUP 才调用 `ADAPTER_RENDER::DdiGetGpuPartitionInfo`、`DdiCreateVirtualGpu` 等分区 DDI。完整 GPUP 设备还会经过 SR-IOV 的 Vendor/Device、BAR 资源查询，以及虚拟化 MSI-X 写入。只交约 800 行的分区接口实现，不能得到可用设备。

GPUP 与 PARAV 的设备接口独立注册。成功启用 GPUP 后，分区列表应增加一项，原 `GPUPARAV` 仍保留 [推断]。项数与名称后缀未在开发板上确认。

这里的“做不到”指不能实现本小模块的既定目标。是否能用软件完整模拟 GPUP 的虚拟功能，未证实。GPUP 的来宾需要加载厂商虚拟功能内核驱动 [推断]。依据与未确认项见[系统行为](platform.md)。

## 当前系统已经提供的能力

| 项 | 当前 PARAV 的做法 | 驱动能否用分区接口修改 |
|---|---|---|
| 分区列表 | `GpuPv` = 1 时列出一项 `GPUPARAV`（开发板实测） | 不能；它来自系统 PARAV 路径 |
| 分区数 | dxgkrnl 缺省为 32；内部配置存在覆盖点，来源未查清 | 不能经这张接口设置 |
| 资源量 | 显存、解码、计算为 `1000000000`；编码为 `UINT64_MAX` | 不能；PARAV 分支使用常量 |
| 来宾渲染 | 来宾只有用户态驱动，D3D11 探针 8 项通过（开发板实测） | 不需要这张接口 |

这些数值是系统报告的能力描述，不是驱动强制执行的每虚拟机配额。当前没有证据表明它们能限制来宾实际用量。

## 当前驱动保持不变

`RkgDxgkQueryInterface`（`driver/ddi_misc.c`）对分区 GUID 返回 `STATUS_NOT_SUPPORTED`。开发板实测：系统仍继续启动适配器，并保留可用 PARAV 路径。

本小模块不新增开关与代码。完整 DDI 调用顺序、失败影响与未确认项见 [platform.md](platform.md)。结论为不实施，因此不写 `design.md`。

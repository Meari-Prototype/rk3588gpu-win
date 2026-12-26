---
id: VRT-KPV
title: 内核侧半虚拟化
paths: []
---
# 内核侧半虚拟化

本中模块管宿主 GPU 内核驱动里的半虚拟化部分。来宾的调用经 VMBus 到宿主之后，都要在这块驱动里过一遍。要过的是能力声明、进程身份、虚拟机数据、Escape 与提交、故障与清理。六个小模块各管一段，本文件写它们怎么接、共用哪些规则；每段的判定与日志原文见各自的文档。

## 六个小模块的分工

| 小模块 | 管哪一处 | 与系统打交道的入口 | 代码 |
|---|---|---|---|
| [能力声明与观测日志](caps/README.md)（`VRT-KPV-CAPS`） | 置半虚拟化能力位；记三处带虚拟机标志的调用 | 开关读取、`QueryAdapterInfo` 的驱动能力、`CreateProcess` | `driver/device.c` 的 `GpuReadStartParams`、`driver/qai.c` 的 `RkgQaiDriverCaps` 与 `RkgQaiLogVirtual`、`driver/paging.c` 的 `RkgDxgkCreateProcess` |
| [虚拟机进程的权限与优先级](vm-process/README.md)（`VRT-KPV-PROC`） | 虚拟机进程一律按非管理员；不按映像名提高优先级 | `CreateDevice`、`CreateContext` | `driver/ddi_ctx.c` 的 `RkgDxgkCreateDevice`、`RkgCreateUserContext` |
| [虚拟机数据与安全虚拟机](vm-data/README.md)（`VRT-KPV-DATA`） | 收下虚拟机工作者进程；安全虚拟机只放行已知 Escape | `SetVirtualMachineData` | `driver/ddi_misc.c` 的 `RkgDxgkSetVirtualMachineData`、`driver/paging.c` 的 `RkgProcessVmRecord` |
| [Escape 与诊断接口的限制](escape-policy/README.md)（`VRT-KPV-ESC`） | 虚拟机进程能发哪些 Escape | `Escape` | `driver/escape.c` 的 `RkgEscVmAllowed`、`RkgEscSecureKnownEscape` |
| [提交与私有数据](submit-private/README.md)（`VRT-KPV-SUB`） | 来宾提交的私有数据格式与长度上限 | `SubmitCommandVirtual` | `driver/ddi_submit.c` 的 `RkgPvNoteSubmit`、`driver/alloc.c` 的 `RkgAllocPvNote` |
| [故障归属与虚拟机退出清理](fault-cleanup/README.md)（`VRT-KPV-FAULT`） | 页错误与超时复位记到哪个虚拟机进程；虚拟机强关时整组清理 | 页错误上报、TDR、销毁进程 | `driver/paging.c` 的 `RkgProcessVmAttr`、`RkgPvVmGuestTeardown`、`RkgPvVmWorkerCleanup`、`driver/group.c` 的 `RkgGroupsOfVmTerminate` |

## 一次来宾调用的顺序

| 序 | 系统调进来 | 哪个小模块接 | 代码 |
|---|---|---|---|
| 1 | `CreateProcess`，带虚拟机标志与进程名 | 能力声明与观测日志把标志与进程名记进进程对象，作为后面判"是不是虚拟机进程"的唯一来源 | `driver/paging.c` 的 `RkgDxgkCreateProcess` |
| 2 | `CreateDevice`，`hKmdProcess` 指到那个进程对象 | 虚拟机进程的权限与优先级把管理员位判成假 | `driver/ddi_ctx.c` 的 `RkgDxgkCreateDevice` |
| 3 | `CreateContext` | 虚拟机进程的权限与优先级跳过按映像名的优先级映射 | `driver/ddi_ctx.c` 的 `RkgCreateUserContext` |
| 4 | `SetVirtualMachineData` | 虚拟机数据与安全虚拟机收下工作者进程，记下虚拟机 GUID 与安全、Linux 两个标志，返回成功 | `driver/ddi_misc.c` 的 `RkgDxgkSetVirtualMachineData` |
| 5 | `QueryAdapterInfo`、`SubmitCommandVirtual`，带虚拟机标志 | 能力声明与观测日志各记第一次；提交与私有数据管数据格式 | `driver/qai.c` 的 `RkgQaiLogVirtual`、`driver/ddi_submit.c` 的 `RkgPvNoteSubmit` |
| 6 | `Escape` | Escape 与诊断接口的限制按虚拟机进程收紧 | `driver/escape.c` 的 `RkgEscVmAllowed` |
| 7 | 页错误、超时复位、虚拟机强关 | 故障归属与虚拟机退出清理记到对应进程并整组清理 | `driver/paging.c` 的 `RkgProcessVmAttr`、`RkgPvVmGuestTeardown` |

第 1 步是整条链的地基。进程对象里的两个标志与进程名由它写下。第 2、3 步按这两个标志判定，第 6 步用第 2 步缓存的管理员位（`RKG_DEVICE.IsAdmin`，写入在 `driver/ddi_ctx.c` 的 `RkgDxgkCreateDevice`，读取在 `driver/escape.c` 的 `RkgDxgkEscape`：经 `driver/ddi_ctx.c` 的 `RkgDeviceLookup` 认出设备后读 `RKG_DEVICE.IsAdmin`）。

## 共用的规则

### 一个开关管全部

只有 `Parameters\GpuPv` 一个开关，缺省开（INF 写入 1，未设或非 0 为开，写 0 关闭）。开关关时能力位为 0，系统的调用不带虚拟机标志，后面几步的判定都走原路径（`driver/device.c` 的 `GpuReadGpuPvSwitch` 与 `driver/qai.c` 的 `RkgQaiDriverCaps`）。

### 判"是不是虚拟机进程"只看进程对象

系统在建进程时给两个标志：`VirtualMachineProcess` 与 `VirtualMachineWorkerProcess`。驱动把它们与工作者进程句柄、进程名一起存进进程对象 `[SDK: shared/d3dkmddi.h:5150-5194]`，写入在 `driver/paging.c` 的 `RkgDxgkCreateProcess`。后面的 DDI 只看这几个字段。

### 同一个原因只记第一次

同一种情况写一行日志，之后只把计数加一。做法是一个 32 位量的位图位加 `InterlockedOr`：置位前是 0 才写日志（`driver/vmpolicy.h` 的 `RkgPvFirstLog`）。这条规则与驱动里其它拒绝路径相同。

### 判定写成纯函数

所有"该不该"的判定集中在 `driver/vmpolicy.h`，全是 `static __inline`，不引用内核头。内核与主机单测编同一份，因此判定能在电脑上测。

### 只收紧，不放宽

本中模块的每一处判定都只让虚拟机进程少一点权限。非虚拟机进程的结果与没有这些判定时逐字相同（`driver/ddi_ctx.c` 的 `RkgDxgkCreateDevice`、`RkgCreateUserContext`）。

## 不归本中模块

| 不管什么 | 归谁 |
|---|---|
| 来宾里的用户态驱动、查询回调与日志位置 | [用户态的来宾适配](../umd-guest/README.md) |
| Linux 来宾与 `/dev/dxg` | [Linux 来宾](../linux-guest/README.md) |
| GPU 分区接口、SR-IOV、IOMMU 隔离 | [GPU 分区](../partition/README.md) |
| 补齐 WDDM 2.7～2.9 的新增必需项 | 模块注册表未登记这一项；生成驱动包时缺省出的驱动报 3.0，见 [virtualization/README.md](../README.md) |
| 每个进程一个 GPU 地址空间、AS 槽 | [进程地址空间](../../kmd/memory/process-vm/README.md) |
| 组的槽位、时间片与优先级怎么生效 | [槽位调度与优先级](../../kmd/scheduling/slot-scheduling/README.md) |

## 下级模块

<!-- docs-tree:begin -->
- [能力声明与观测日志](caps/README.md)（`VRT-KPV-CAPS`）：开关 GpuPv（缺省关）控制半虚拟化能力位；记录虚拟机相关的进程、查询与提交标志。
- [虚拟机进程的权限与优先级](vm-process/README.md)（`VRT-KPV-PROC`）：虚拟机进程一律按非管理员处理；不按映像名给高优先级。
- [虚拟机数据与安全虚拟机](vm-data/README.md)（`VRT-KPV-DATA`）：实现 SetVirtualMachineData；安全虚拟机只放行已知的 Escape。
- [Escape 与诊断接口的限制](escape-policy/README.md)（`VRT-KPV-ESC`）：虚拟机进程拒诊断类 Escape，只放行用户态驱动要的渲染类 Escape。
- [提交与私有数据](submit-private/README.md)（`VRT-KPV-SUB`）：处理来宾的提交标志；私有数据不含进程相关的值；单条消息不超过 128 KB。
- [故障归属与虚拟机退出清理](fault-cleanup/README.md)（`VRT-KPV-FAULT`）：页错误与超时复位记到对应的虚拟机进程；虚拟机强制关闭时整组清理。
<!-- docs-tree:end -->

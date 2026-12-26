---
id: VRT-KPV-CAPS
title: 能力声明与观测日志
paths:
  - driver/device.c
  - driver/qai.c
  - driver/paging.c
  - driver/ddi_submit.c
  - driver/vmpolicy.h
  - driver/render.h
---
# 能力声明与观测日志

本模块做两件事：按开关 `GpuPv` 声明半虚拟化能力位，以及把系统带虚拟化标志送来的调用记进日志。开关的取值、缺省值、生效时机、每一行日志的原文与计数器位置在 [reference.md](reference.md)。系统对这一块的接口与调用约束在 [platform.md](platform.md)。来宾的数据怎么收、来宾能发哪些 Escape、私有数据怎么摆、虚拟机退出怎么清理，都不归本模块。逐条见本文末的"边界"表。

## 职责

1. 声明能力位。开关打开时把 `DXGK_VIDMMCAPS.ParavirtualizationSupported` 置 1，系统据此把本适配器当成可半虚拟化的适配器 `[SDK: shared/d3dkmddi.h:2275]`；置位在 `driver/qai.c` 的 `RkgQaiDriverCaps`。
2. 记三处观测日志：建进程的虚拟机标志、适配器查询的虚拟机标志、虚拟机提交。同一个槽只写第一行，之后只计数。
3. 把判定写成纯函数，内核与主机单测编同一份：`driver/vmpolicy.h`。

## 能力位

| 项 | 内容 | 依据 |
|---|---|---|
| 位置 | `DXGK_DRIVERCAPS.MemoryManagementCaps.ParavirtualizationSupported`，WDDM 2.2 起可用 | `[SDK: shared/d3dkmddi.h:2275]` |
| 什么时候置 1 | `Parameters\GpuPv` 未设或非 0（缺省开；写 0 关闭），由 `driver/device.c` 的 `GpuReadGpuPvSwitch` 读入、`RkgQaiDriverCaps` 上报 | `[SDK: shared/d3dkmddi.h:2275]` |
| 缺省 | 1（INF 写入 1，不覆盖已有值；没有这个值、类型不是 `REG_DWORD`、键打不开都按 1；写 0 关闭时这一位为 0，其余位按驱动能力填） | `driver/device.c` 的 `GpuReadGpuPvSwitch`、`driver/vmpolicy.h` 的 `RkgPvParseSwitch` |
| 置 1 之后系统做什么 | 把本适配器当成可半虚拟化的适配器，来宾的调用经 VMBus 送到宿主的内核驱动；来宾里只留用户态驱动 | `[网页: learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization]` |

只置这一个位，别的都不声明。`MiscCaps.VirtualGpuOnly` 仍为 0；`GPUPCAPS`（`QueryAdapterInfo` 类型 30）仍落在 `RkgDxgkQueryAdapterInfo` 的 default 分支，返回 `STATUS_NOT_SUPPORTED`。分区接口与安全虚拟机不归本模块。`DxgkDdiSetVirtualMachineData` 归[虚拟机数据与安全虚拟机](../vm-data/README.md)。

## 三处观测日志

三处都只看系统给的标志。`GpuPv` 写 0 时系统不带这些标志（它不把本适配器当成可半虚拟化的），因此关闭时一行都不多 `[推断]`。例外是全局开关 `GpuVirtualizationFlags` 的位 0x1：设了它，系统对所有显示适配器强制置半虚拟化能力位 `[网页: learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization]`。这时本开关关着也可能带这些标志来，观测日志仍然出现 `[推断]`。

| 入口 | 记的条件 | 记什么 | 同类的第二次起 | 代码 |
|---|---|---|---|---|
| `DxgkDdiCreateProcess` | `Flags.VirtualMachineProcess` 或 `Flags.VirtualMachineWorkerProcess` 非 0 | 进程对象、两个标志、`hKmdVmWorkerProcess`、进程名（最多 64 个字符）、这是第几个同类进程 | 只计数 | `driver/paging.c` 的 `RkgDxgkCreateProcess` |
| `DxgkDdiQueryAdapterInfo` | `Flags.VirtualMachineData` 或 `Flags.SecureVirtualMachine` 非 0 | 查询类型、两个标志、输入与输出长度、这是第几个 | 每种查询类型只记第一次，之后只计数 | `driver/qai.c` 的 `RkgQaiLogVirtual` |
| `DxgkDdiSubmitCommandVirtual` | `Flags.VirtualMachineData` 非 0 | 上下文、fence、标志、DMA 长度与两段私有数据长度 | 只计数 | `driver/ddi_submit.c` 的 `RkgPvNoteSubmit` |

建进程时同时把两个标志与进程名存进进程对象（`RKG_PROCESS` 的 `VmProcess`、`VmWorkerProcess`、`VmNameChars`、`VmName`，见 `driver/render.h`）；来宾进程的 `hKmdVmWorkerProcess` 解析成工作者进程对象指针 `VmWorker`（规则见[虚拟机数据](../vm-data/design.md#生存期约束)）。[虚拟机进程的权限与优先级](../vm-process/README.md) 建设备时按这几个字段判"这个进程是虚拟机进程"，不再回头取系统结构。

进程名按字符数截到 64 个字符：`pProcessName` 可以为 NULL，`ProcessNameLength` 是字符数。系统没给名字时日志写 `(none)`。系统给的 `ProcessNameLength` 含结尾 NUL，存名字前去掉（`driver/vmpolicy.h` 的 `RkgPvNameCharsFrom`）：长度含 NUL 与不含 NUL 两种口径都能对上，名字正好 64 个字符时仍记 64。

## 纯函数

`driver/vmpolicy.h` 里全是 `static __inline` 判定，不引用 `ntddk.h` 与 `rk3588gpu.h`，内核（`driver/device.c`、`driver/qai.c`、`driver/paging.c`、`driver/ddi_submit.c`）与主机单测（`test/hosttest_core.c` 的 H41 组）编同一份。

| 函数 | 回答什么 |
|---|---|
| `RkgPvParseSwitch` | 查询结果与原值 → 0（关）或 1（开）。查询不成功一律按缺省 1，查询成功时 0 为关、非 0 为开 |
| `RkgPvProcessClass` | 两个进程标志 → 0（不是虚拟机进程）、1（只有 `VirtualMachineProcess`）、2（只有 `VirtualMachineWorkerProcess`）、3（两个都有） |
| `RkgPvNameChars` | 进程名截到几个字符（0～64） |
| `RkgPvNameCharsFrom` | 再按缓冲区末字符去掉结尾 NUL |
| `RkgPvQueryIsVirtual` | 适配器查询该不该记 |
| `RkgPvSubmitFlagsVirtual` | 提交该不该记（按整个 `Flags.Value` 看 `VirtualMachineData` 位） |
| `RkgPvQaiSlot` | 查询类型号 → 槽号（0～63 原样，64 及以上共用最后一个槽） |
| `RkgPvSeenWord`、`RkgPvSeenBit`、`RkgPvFirstLog` | "已记过"位图：字下标、字内掩码、这一位在置位前是不是 0（是就记第一次，不是就只计数） |

位图由调用方用 `InterlockedOr` 置位，再把置位前的旧值交给 `RkgPvFirstLog` 判断。这几个函数不置位、不访问锁对象、不读注册表。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 虚拟机进程的管理员判定、按映像名给高优先级 | [虚拟机进程的权限与优先级](../vm-process/README.md) |
| `DxgkDdiSetVirtualMachineData`、安全虚拟机放行哪些 Escape | [虚拟机数据与安全虚拟机](../vm-data/README.md) |
| 虚拟机进程能发哪些 Escape、旧的用户映射 | [Escape 与诊断接口的限制](../escape-policy/README.md) |
| 提交的私有数据格式与 128 KB 上限 | [提交与私有数据](../submit-private/README.md) |
| 页错误与超时复位记到哪个虚拟机进程 | [故障归属与虚拟机退出清理](../fault-cleanup/README.md) |
| GPU 分区接口、SR-IOV、IoMmu 隔离 | [GPU 分区](../../partition/README.md) |
| 每个进程一个 GPU 地址空间、AS 槽 | [进程地址空间](../../../kmd/memory/process-vm/README.md) |
| 段与分配 | [显存管理](../../../kmd/memory/README.md) |
| 组的槽位、时间片与优先级 | [槽位调度与优先级](../../../kmd/scheduling/slot-scheduling/README.md) |
| 三路中断的收发 | [中断与 DPC](../../../kmd/hw-access/interrupts/README.md) |
| 受保护内容的显示通路 | [受保护内容](../../../display/protected/README.md) |
| 哪个变体编进 `.sys` | [构建变体](../../../kmd/lifecycle/build-variants/README.md) |

硬件能不能真正分区（SR-IOV 式的虚拟功能、安全虚拟机的 IoMmu 隔离）也不归本模块：[GPU 分区](../../partition/README.md) 里写明这两条做不到，理由是本板 GPU 由 ACPI 枚举、DMA 走 Mali 自己的 MMU。

## 代码位置

| 位置 | 做什么 |
|---|---|
| `driver/device.c` 的 `GpuReadStartParams` | `StartDevice` 第五步读一次 `Parameters\GpuPv`，归一成 0/1 存进 `RKG_ENGINE.GpuPv`，记一行启动日志 |
| `driver/qai.c` 的 `RkgQaiDriverCaps` | 按 `RKG_ENGINE.GpuPv` 置半虚拟化能力位 |
| `driver/qai.c` 的 `RkgQaiLogVirtual` | 记适配器查询的观测行 |
| `driver/paging.c` 的 `RkgDxgkCreateProcess` | 进程对象的虚拟机字段与建进程的观测行 |
| `driver/ddi_submit.c` 的 `RkgPvNoteSubmit` | 虚拟机提交的计数与第一行 |
| `driver/vmpolicy.h` | 全部纯判定 |
| `driver/render.h` | `RKG_PROCESS` 的虚拟机字段、`RKG_PV_OBS` 计数结构、`RKG_ENGINE.GpuPv` 与 `RKG_ENGINE.Pv` |

## 依赖

- 依赖：[适配器能力报告](../../../kmd/lifecycle/adapter-caps/README.md) 负责 `QueryAdapterInfo` 的分发，能力位从那里回给系统；`driver/log.c` 的 `GpuRegQueryULong` 读开关。
- 被依赖：[虚拟机进程的权限与优先级](../vm-process/README.md) 用建进程时记下的两个标志与进程名。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [platform.md](platform.md) | 系统对这一块的接口、能力位与调用约束，每条标依据 |
| [reference.md](reference.md) | 开关的名称、取值、缺省值与生效时机；三处日志的原文与含义；三处计数器的位置 |
| [testing.md](testing.md) | 主机单测的组名与命令；上板看哪几行日志、判据是什么；验证记录 |

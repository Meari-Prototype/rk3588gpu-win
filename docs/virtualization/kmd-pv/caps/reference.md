# 半虚拟化开关与日志的参考

- 文档号：`VRT-KPV-CAPS`。

本文件列开关 `GpuPv` 的名称、取值、缺省值与生效时机，三处观测日志的原文与含义，以及计数器的位置。能力位与日志的用途见 [README.md](README.md)，系统侧的接口约束见 [platform.md](platform.md)。

## 开关

| 项 | 内容 |
|---|---|
| 位置 | `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\GpuPv`；计算变体的服务名是 `rk3588gpuc` |
| 类型 | `REG_DWORD`，由 `driver/log.c` 的 `GpuRegQueryULong` 读取 |
| 取值 | 0 = 关；没有这个值或非 0 = 开（1、2、0x80000000、0xFFFFFFFF 都按开），归一见 `driver/vmpolicy.h` 的 `RkgPvParseSwitch` |
| 缺省 | 1（开；INF 写入 1，不覆盖已有值）。类型不是 `REG_DWORD`、长度不是 4、键打不开也按缺省开 |
| 读的时机 | `StartDevice` 第五步，与 `JobTimeoutMs`、`EngineReset` 等同一处（`driver/device.c` 的 `GpuReadStartParams` 调 `GpuReadGpuPvSwitch`）；每次启动读一次 |
| 生效 | 改后要重启 GPU 设备（`pnputil /restart-device ACPI\RKCP3005\0`）。从 D3 回到 D0 不重读 |
| 存在哪里 | 归一后的 0/1 存 `RKG_ENGINE.GpuPv`。只有 `RkgQaiDriverCaps` 读 `GpuPv`；三处观测只读 `RKG_PV_OBS` 的计数 |
| 关着什么不变 | 能力位为 0，三处观测的计数不动、一行日志不写；DRIVERCAPS 里这一位为 0，其余位按驱动能力填 |

开关只控制能力位。观测日志的条件是系统给的标志，与开关无关；系统只在能力位为 1 时才带这些标志来，因此开关关着时观测日志也不会出现。

## 日志行

| 行 | 含义 |
|---|---|
| `start device: gpu-pv %lu (GpuPv; 1 = report MemoryManagementCaps.ParavirtualizationSupported and log the virtual machine process / query / submit flags, 0 = report and log nothing extra)` | 行首 `%lu` 是开关归一后的取值（0 或 1），括号里是同一取值的说明。0 = 不声明半虚拟化、不多记日志；1 = 声明并记三处观测。每次启动一行，值是 0 也写（`driver/device.c` 的 `GpuReadStartParams`） |
| `pg create_process %p: virtual machine process #%ld flags 0x%x (VirtualMachineProcess %u, VirtualMachineWorkerProcess %u), vm worker process %p, name %wZ (%u of %u chars recorded); later processes of this kind are only counted` | 建进程时带了虚拟机标志。`#%ld` 是这一类标志组合的第几个进程，`flags` 是 `DXGK_CREATEPROCESSFLAGS.Value` 原值（`0x4` = 只有 `VirtualMachineProcess`，`0x8` = 只有 `VirtualMachineWorkerProcess`，`0xC` = 两个都有），`vm worker process` 是 `hKmdVmWorkerProcess`，`name` 是系统给的进程名（最多 64 个字符，`(none)` = 系统没给），括号里是记了几个字符、系统给了几个字符（`driver/paging.c` 的 `RkgDxgkCreateProcess`） |
| `qai: type %u (%s) asked for a virtual machine #%ld (flags 0x%x: VirtualMachineData %u, SecureVirtualMachine %u), in %u out %u; later queries of this type are only counted` | 适配器查询带了虚拟机标志。`type` 与括号里是 `DXGKQAITYPE_*` 的号与名字，`#%ld` 是该类型带标志的第几次，`flags` 是 `DXGK_QUERYADAPTERINFOFLAGS.Value`（`0x1` = `VirtualMachineData`，`0x2` = `SecureVirtualMachine`，`0x3` = 两位都有），`in`/`out` 是输入与输出字节数（`driver/qai.c` 的 `RkgQaiLogVirtual`） |
| `ddi: virtual machine submission #%ld fence %u context %p flags 0x%x dma %u bytes (private %u, umd %u); later submissions with VirtualMachineData are only counted` | 虚拟机提交。`#%ld` 是带 `VirtualMachineData` 的第几次提交，`flags` 是 `DXGK_SUBMITCOMMANDFLAGS.Value`（这一位是 `0x100`，与分页包的 `0x1` 可以同时出现），`dma` 是 DMA 缓冲字节数，`private`/`umd` 是两段私有数据的字节数（`driver/ddi_submit.c` 的 `RkgPvNoteSubmit`） |

三条观测行都只写第一次，之后只计数：同一个标志组合、同一种查询类型、虚拟机提交各算一个"同一情况"。

## 计数器位置

三处计数在 `RKG_ENGINE.Pv`，类型是 `RKG_PV_OBS`（`driver/render.h`）。

| 字段 | 含义 |
|---|---|
| `QaiSeen[3]` | 位图，第 i 位 = 查询槽 i 已经记过一行。位图按 32 位一字摊开，第 3 个字只有第 0 位有用（槽 64 = 类型号 64 及以上） |
| `QaiCount[65]` | 每个查询槽带虚拟机标志的次数，含记过的那一次。下标 = `DXGKQAITYPE_*` 的号，0～63；下标 64 = 类型号 64 及以上的合计 |
| `ProcSeen` | 位图，第 c 位 = 进程标志分类 c 已经记过一行（c 见 `RkgPvProcessClass`：1、2、3） |
| `ProcCount[4]` | 每个分类的虚拟机进程个数，含记过的那一个。下标 0 不用（不是虚拟机进程） |
| `SubmitSeen` | 0/1，虚拟机提交已经记过一行 |
| `SubmitCount` | 带 `VirtualMachineData` 的提交次数，含记过的那一次 |

计数只进日志，不进 Escape 0xE01 的计数块。原因：0xE01 的数据源 `RKG_DIAG` 在 `driver/rk3588gpu.h`，那份头与用户态共用布局，加字段要把 ABI 版本加 1，而这三项只是从机上排障用的观测；`RKG_ENGINE` 里加字段不影响任何对外结构。

三个位图用 `InterlockedOr` 置位（先取旧值，再置位），判定交给 `driver/vmpolicy.h` 的 `RkgPvFirstLog`；计数用 `InterlockedIncrement`。都在 PASSIVE 路径上，不需要锁。

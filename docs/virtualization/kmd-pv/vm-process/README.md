---
id: VRT-KPV-PROC
title: 虚拟机进程的权限与优先级
paths:
  - driver/ddi_ctx.c
  - driver/escape.c
  - driver/paging.c
  - driver/vmpolicy.h
  - driver/render.h
  - test/hosttest_core.c
---
# 虚拟机进程的权限与优先级

本模块把虚拟机进程按非管理员处理，并让它跳过按映像名提高优先级的映射。两处都只收紧权限：非虚拟机进程的判定与不做这两处收紧时逐字相同。

## 职责

1. 建设备时判管理员位。进程是虚拟机进程时，管理员位一律为假。
2. 建上下文时判要不要按映像名提高优先级。进程是虚拟机进程时跳过这一步。
3. 两处判定写成纯函数，内核与主机单测编同一份：`driver/vmpolicy.h`。

两处各配一行日志。同一个原因只写第一次，之后只计数。

## 管理员判定

建设备时驱动先用 `hKmdProcess` 取进程对象（`driver/render.h` 的 `RkgProcessFromHandle`（内联））。进程对象带 `VirtualMachineProcess` 或 `VirtualMachineWorkerProcess` 标志时，管理员位一律为假。

| 是不是虚拟机进程 | 令牌判定 | `RKG_DEVICE.IsAdmin` |
|---|---|---|
| 否 | 不是管理员 | 0 |
| 否 | 是管理员 | 1 |
| 是 | 不是管理员 | 0 |
| 是 | 是管理员 | 0 |

令牌判定查询的是当前进程的主令牌：`SeTokenIsAdmin` 与 `TokenElevation.TokenIsElevated` 都为真才算管理员（`driver/ddi_ctx.c` 的 `RkgCallerIsElevatedAdmin`）。虚拟机进程不能按令牌判：来宾进程的调用在宿主的 `vmmem` 上下文里执行，主令牌是宿主的 `[推断]`。只按令牌判会把来宾进程当成管理员。

管理员位决定诊断类 Escape 放不放行：带 `RKGPU_ESCF_ADMIN` 的码在管理员位为假时返回 `STATUS_ACCESS_DENIED`（`driver/escape.c` 的 `RkgDxgkEscape` 权限段）。这一处要在打开半虚拟化之前堵上。

取不到进程对象时（`RkgProcessFromHandle` 回 NULL）按非虚拟机进程处理：管理员位等于令牌判定的结果。进程标志与进程名由建进程时记进进程对象（`driver/paging.c` 的 `RkgDxgkCreateProcess`），字段含义见[能力声明与观测日志](../caps/README.md)。

## 跳过按映像名的映射

建上下文时驱动本来要按调用进程的映像名决定优先级。命中内建的 `dwm.exe` 或 `Parameters\PriorityProcesses` 里的名字，组提到 HIGH（`driver/ddi_ctx.c` 的 `RkgImagePrioMap`）。虚拟机进程不经过这一步，组按上下文私有数据给的优先级运行（`driver/ddi_ctx.c` 的 `RkgCreateUserContext`）。

道理：来宾里的 `dwm` 在宿主看是 `vmmem`。映像名对不上内建项与 `Parameters\PriorityProcesses`，映射本来就不会命中，跳过还省掉一次映像名查询。

跳过只改优先级这一个入参。虚拟机进程的组仍然创建、仍然绑槽，其余参数不变。

## 两行日志

下面的原文按原样写，`%p`、`%u`、`%wZ`、`%ld` 是格式化占位。

| 原文 | 什么时候写第一次 |
|---|---|
| `ddi: create device %p: VM process, admin rights not granted (process %p, class %u, name %wZ, token admin %u, pid %p); later VM devices are only counted #%ld` | 带虚拟机进程标志的建设备（`driver/ddi_ctx.c` 的 `RkgDxgkCreateDevice`） |
| `ddi: create context on device %p: VM process, image-name priority map skipped (process %p, class %u, name %wZ); later VM contexts are only counted #%ld` | 虚拟机进程的普通上下文（`driver/ddi_ctx.c` 的 `RkgCreateUserContext`） |

两行都写明对象与取值。建设备那行有设备、进程对象、分类、进程名、令牌判定结果与 PID；建上下文那行有设备、进程对象、分类与进程名。`class` 取 `RkgPvProcessClass` 的值：1 = 只有 `VirtualMachineProcess`，2 = 只有 `VirtualMachineWorkerProcess`，3 = 两个都有（`driver/vmpolicy.h`）。

进程名取进程对象里的 `VmName`（系统在建进程时给的名字，最多 64 个字符）。系统没给名字时写 `(none)`（`driver/paging.c` 的 `RkgProcessVmName` 与 `driver/render.h` 的 `RKG_PROCESS`）。

只记第一次：两个原因各占一个模块级 32 位量的位 0。写日志前用 `InterlockedOr` 置位并取回旧值。旧值的这一位是 0 就写一行，已经是 1 就只把计数加 1（`driver/ddi_ctx.c` 的 `RkgVmAdminSeen` 等四个量与 `driver/vmpolicy.h` 的 `RkgPvFirstLog`）。计数值进日志行的 `#N`，不进适配器的诊断计数结构。

这两个 32 位量是 `driver/ddi_ctx.c` 的文件级 `static`：驱动卸载时随映像清零，`StartDevice` 与 `StopDevice` 都不清零。重启 GPU 设备后这两行日志不会再写第一次；本机只声明一块 GPU 设备，硬件 ID 是 `ACPI\RKCP3005`，不会有第二个适配器共用这两个量。开关 `GpuPv` 不这样：它存在适配器上（`RKG_ENGINE.GpuPv`），每次 `StartDevice` 重建，重启设备就重读注册表（`driver/device.c` 的 `GpuReadStartParams`）。

计数范围：建设备那行统计每一次带虚拟机标志的建设备；跳过映射那行统计每一个虚拟机进程的普通上下文。同一个原因只写第一次，计数值只在第一次那行以 `#1` 出现，不进 `RKG_DIAG`。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 能力位、开关 `GpuPv`、建进程时记的标志与进程名 | [能力声明与观测日志](../caps/README.md) |
| 诊断类 Escape 的具体码与拒绝日志 | [Escape 与诊断接口的限制](../escape-policy/README.md) |
| `DxgkDdiSetVirtualMachineData`、安全虚拟机 | [虚拟机数据与安全虚拟机](../vm-data/README.md) |
| 来宾提交的私有数据格式与长度上限 | [提交与私有数据](../submit-private/README.md) |
| 页错误与超时复位记到哪个虚拟机进程 | [故障归属与虚拟机退出清理](../fault-cleanup/README.md) |
| 组的槽位、时间片与优先级怎么生效 | [槽位调度与优先级](../../../kmd/scheduling/slot-scheduling/README.md) |
| 每个进程一个 GPU 地址空间、AS 槽 | [进程地址空间](../../../kmd/memory/process-vm/README.md) |

## 代码位置

| 位置 | 做什么 |
|---|---|
| `driver/ddi_ctx.c` 的 `RkgDxgkCreateDevice` | 取进程对象、判管理员位、记 `admin rights not granted` |
| `driver/ddi_ctx.c` 的 `RkgCallerIsElevatedAdmin` | 令牌判定，本模块不改 |
| `driver/escape.c` 的 `RkgDxgkEscape` | 经 `RkgDeviceLookup` 认出设备后读设备上缓存的管理员位 |
| `driver/paging.c` 的 `RkgProcessVmName` | 进程对象里的名字 → 日志的 `%wZ`；没名字给 `(none)`（各处共用这一个） |
| `driver/ddi_ctx.c` 的 `RkgCreateUserContext` | 虚拟机进程跳过 `RkgImagePrioMap`、记跳过日志、把 FALSE 传给 `RkgGroupCreateWddmEx` |
| `driver/ddi_ctx.c` 的 `RkgVmAdminSeen` 等四个量 | 两行日志的"已记过"与计数 |
| `driver/vmpolicy.h` 的 `RkgPvAdminGranted` | 进程分类 + 令牌判定 → 管理员位 |
| `driver/vmpolicy.h` 的 `RkgPvSkipImagePrioMap` | 进程分类 → 跳不跳过按映像名映射 |
| `driver/render.h` 的 `RKG_PROCESS` | 建进程时记下的 `VmProcess`、`VmWorkerProcess`、`VmNameChars`、`VmName` |
| `test/hosttest_core.c` 的 VRT-KPV-PROC vm-process | 判定的四种组合与两个标志组合的单元测试 |

## 依赖

- 依赖：[能力声明与观测日志](../caps/README.md) 在建进程时记下进程标志与进程名；`driver/log.c` 的 `GpuLog` 写日志；`driver/render.h` 的 `RkgProcessFromHandle`（内联） 由句柄取进程对象。
- 被依赖：[Escape 与诊断接口的限制](../escape-policy/README.md) 用 `RKG_DEVICE.IsAdmin` 放行或拒绝诊断类 Escape；[槽位调度与优先级](../../../kmd/scheduling/slot-scheduling/README.md) 收的是建上下文时给的优先级入参。

## 本目录的文件

- [testing.md](testing.md)：主机单测的组名与覆盖；上板看哪两行日志、判据是什么；验证记录。

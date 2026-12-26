---
id: KMD-UAPI-CPUEV
title: 内核态 CPU 事件
paths:
  - driver/cpuev.h
  - driver/cpuev_calc.c
  - driver/cpuev.c
  - driver/escape.c
  - driver/group.c
  - driver/vm.c
  - driver/reset.c
  - driver/ddilevel.h
  - driver/ddi.c
  - driver/device.c
  - tools/kmtprobe.c
---
# 内核态 CPU 事件

WDDM 3.0 的两个槽位：用户态建一个带 `SignalByKmd` 的同步对象时，系统要求内核驱动交出自己的一份对象；此后系统在销毁同步对象、进程退出、设备销毁与适配器停止时把它交回来销毁。本模块是这两个 DDI 的两侧：建对象、挂链、摘链、释放、停止设备时链上剩余对象的计数；已知 Escape `CPUEVENTUSAGE` 的用途判定；以及按用途置位——五个事件源把事件并进待报环，预分配的工作项调系统回调置位。CPU 事件只负责叫醒：不带数据回来，用户态被叫醒后自己取结果。

## 职责

- 负责：`DXGK_FEATURE_KMD_SIGNAL_CPU_EVENT` 在特性表里恒报支持；`StartDevice` 向系统查询一次允不允许打开，结果存适配器的 `CpuEv.OsEnabled`。2.7 档没有这两个槽位，不查询、恒关。
- 负责：应答 `CreateCpuEvent`：核参数、建 `RKG_CPUEV`、挂到适配器的链、把对象指针写回 `hKmdCpuEvent`。参数不合格回 `STATUS_INVALID_PARAMETER`，对象分不到回 `STATUS_NO_MEMORY`，特性开关为 0 回 `STATUS_NOT_SUPPORTED`；每种拒绝原因只在第一次写全行。
- 负责：应答 `DestroyCpuEvent`：按对象指针在链上找到对象、摘链、清 `Magic`、释放。不在链上的指针（为空、已销毁、属于别的适配器）回 `STATUS_INVALID_PARAMETER`。
- 负责：`StopDevice` 时链上还有对象就写一行计数。不释放：系统随后代为销毁。
- 负责：已知 Escape `CPUEVENTUSAGE`（类型 2）的用途判定：核私有数据的长度，按系统填入的 `hKmdCpuEvent` 认出设备与对象，核 `Usage[0]` 与保留项；收下时把 `Usage[0]` 写进对象的 `Kinds`、`Usage[1]` 写进 `GroupFilter`，每种拒绝原因只在第一次写全行。输入、判定与日志行见 [reference.md](reference.md)。
- 负责：置位。五个事件源各调一次 `RkgCpuEvPost`，把 `(种类, 目标, 组号)` 并进 32 项的待报环；同一时刻至多一个预分配的工作项在排队或执行，它在 `PASSIVE` 持链的互斥量逐对象匹配、调一次 `DxgkCbSignalEvent`（`CpuEventObject` = 1），同一对象在一轮里只置一次。事件源是组的 `CS_FATAL` 与 `CS_FAULT`、页错误、引擎复位与判死、诊断 Escape `CPUEV_FIRE`（`0x817`）、显示口接上或拔掉（`dispout_hpd.c`，虚拟显示器的连接变化通知用它）。路径与匹配规则见 [design.md](design.md)的"置位路径"。
- 负责：诊断 Escape `CPUEV_FIRE`（`0x817`）的参数判定：只接受 `RKG_CPUEV_KIND_DEBUG`，`Reserved` 必须为 0；接受后交给待报环，`Matched` 恒 0。见 [reference.md](reference.md#cpuev_fire0x817)。
- 不负责：系统里的那个对象、同步对象与 `KEVENT`，归系统（见 [platform.md](platform.md)）。
- 不负责：特性的三条查询路与特性表本身，归接口升级模块（`KMD-LC-UPG`）。本模块只消费 `StartDevice` 记下的结果。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/cpuev.h` | 原因码、`RkgCpuevCreateVerdict` / `RkgCpuEvUsageVerdict` / `RkgCpuEvRingMerge` / `RkgCpuEvMatch` / `RkgCpuEvObjectMatch` 等纯判定函数与 `RkgCpuevReasonName` 的声明、已知 Escape 的版面；内核侧的 `RKG_CPUEV`（对象）、`RKG_CPUEV_DEV`（进 `GPU_DEVICE` 尾部，含待报环）、两个 DDI、已知 Escape 的入口 `RkgCpuEvUsageEscape`、置位入口 `RkgCpuEvPost`、起停两个函数与计数函数的声明 |
| `driver/cpuev_calc.c` | 建对象参数判定、用途判定、待报环合并、匹配与原因名的纯函数，内核与主机单测编同一份；不含 `ntddk.h` |
| `driver/cpuev.c` | 两个 DDI 的实体、链、拒绝计数与日志；已知 Escape 的收口 `RkgCpuEvUsageEscape`；待报环与工作项（`RkgCpuEvPost`、`RkgCpuEvWorker`）、`RkgCpuevStartDev` / `RkgCpuevStopDev` |
| `driver/escape.c` | `RkgDxgkEscape` 在信封校验之前把已知 Escape 类型 2 交给 `RkgCpuEvUsageEscape`，安全虚拟机发来的也一样；诊断码 `0x817` 的分发点 `RkgEscCpuEvFire` |
| `driver/group.c` | 组的 `CS_FATAL` 与 `CS_FAULT` 在 `RkgCsProcessIrqLocked` 里按进程与组号调 `RkgCpuEvPost` |
| `driver/vm.c` | 页错误在 `RkgVmFaultsTake`（`AsLock` 循环，`driver/group.c` 的 `RkgSchedHandleMmuFaults` 调）里按进程调 `RkgCpuEvPost` |
| `driver/reset.c` | 引擎复位在 `RkgResetSteps` 的入口、判死在 `RkgResetRequest` 的 `Faulted` 0→1 分支各调一次 `RkgCpuEvPost` |
| `driver/ddilevel.h` | 新槽位表里两个槽位的"已实现"标记与挂表判定（级别够就恒挂） |
| `driver/ddi.c` | 3.0 档挂两个 DDI；原来这两个槽位的记录桩已删除 |
| `driver/device.c` | `StartDevice` 初始化链、互斥量、拒绝计数、待报环与工作项；`StopDevice` 等工作项返回、数链上剩余的对象 |
| `tools/kmtprobe.c` | 用户态验证入口 `cpuevent`（同步对象、已知 Escape 与 `0x817` 的实际发送） |

## 依赖

- 依赖 `StartDevice` 查询到的特性开关（`RKG_CPUEV_DEV.OsEnabled`）：系统没打开时两个 DDI 都返回不支持并写原因，事件源也没有对象可置位。
- 依赖设备的簿记对象（`driver/render.h` 的 `RKG_DEVICE`）：`CreateCpuEvent` 用 `RkgDeviceFromHandle` 认出 `hKmdDevice` 并核它属于本适配器；已知 Escape 用 `RkgDeviceLookup` 认出 `hDevice`；`CPUEV_FIRE` 按设备匹配对象。
- 依赖系统的事件回调 `DxgkCbSignalEvent`（`StartDevice` 时从接口表取）：`CpuEventObject` = 1 时系统直接 `KeSetEvent`，不查 IRQL，见 [platform.md](platform.md)的"置位一侧的现有事实"。
- 被系统依赖：驱动写给系统的 `hKmdCpuEvent` 就是对象指针，系统在销毁时只交回这个指针；系统自己的对象与同步对象见 [platform.md](platform.md)。

## 本目录的文件

- [design.md](design.md)：对象与生命周期、建对象的判定次序、用途码、链与锁、置位路径、停止设备时的处理、设计选择。
- [reference.md](reference.md)：用途码、已知 Escape `CPUEVENTUSAGE` 与诊断 Escape `CPUEV_FIRE` 的输入、判定与回码、日志行。
- [platform.md](platform.md)：系统侧的调用条件、实参、失败处理、销毁路径与锁、说明页原文。
- [testing.md](testing.md)：电脑上的自测组、`kmtprobe cpuevent` 的各步判据、开发板上的判据与验证记录。

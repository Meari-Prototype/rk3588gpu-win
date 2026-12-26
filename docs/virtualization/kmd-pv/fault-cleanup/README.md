---
id: VRT-KPV-FAULT
title: 故障归属与虚拟机退出清理
paths:
  - driver/vmpolicy.h
  - driver/render.h
  - driver/paging.c
  - driver/vm.c
  - driver/submit.c
  - driver/group.c
  - driver/ddi_tdr.c
  - test/hosttest_core.c
---
# 故障归属与虚拟机退出清理

本模块回答两个问题：来宾进程闯的祸记到哪台虚拟机头上；虚拟机被强制关闭时，这台虚拟机在宿主留下的组与地址空间怎么收干净。故障归属的规则与日志原文见本文与 [reference.md](reference.md)：四处日志行加归属后缀，每台虚拟机两个计数。虚拟机被强制关闭时，来宾进程销毁则它的组在有限时间内终止（不等 GPU 自己做完）、地址空间释放；工作者进程销毁后没有任何来宾进程对象再解引用它；每台虚拟机写一行清理汇总。设计与依据见 [design.md](design.md)，上板步骤与判据见 [testing.md](testing.md)。

## 职责

1. 页错误、作业超时作废组、整机超时恢复、引擎复位判出肇事组四处：肇事进程是虚拟机进程时，同一行加所属虚拟机的 GUID 与来宾进程名；所属虚拟机判不出时写 `vm unknown`。宿主进程的行与不加归属时逐字相同（`driver/submit.c` 的 `RkgSchedReportFaults` 与超时检查、`driver/group.c` 的 `RkgSchedTerminateVictimsLocked`、`driver/ddi_tdr.c` 的 `RkgDxgkResetFromTimeout`）。
2. 每台虚拟机计页错误与作业超时两个数，随归属后缀进日志。计数不进 `RKG_DIAG`（那份布局与用户态共用 0xE01，加字段要升 ABI）。
3. 上报给系统的内容与作废的范围不变：`FaultedProcessHandle` 仍然交肇事进程的 dxgk 句柄，页错误只作废肇事进程的组，与宿主进程相同（`driver/submit.c` 的 `RkgSchedReportFaults`）。
4. 虚拟机强制关闭时的整组清理：来宾进程销毁时它的组在有限时间内终止、地址空间释放，宿主不受影响（`driver/paging.c` 的 `RkgPvVmGuestTeardown`、`driver/group.c` 的 `RkgGroupsOfVmTerminate`）。工作者进程销毁后没有任何来宾进程对象再解引用它（`driver/paging.c` 的 `RkgPvVmWorkerCleanup`）。每台虚拟机一行清理汇总（`driver/paging.c` 的 `RkgProcessRelease`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 故障归属 | `VRT-KPV-FAULT-ATTR` | 判定肇事进程属于哪台虚拟机，把 GUID 与来宾进程名加到四处日志行上，并维护每虚拟机的两个计数 | `driver/vmpolicy.h` 的 `RkgPvFaultAttr`、`RkgPvErCulpritAttr`、`RkgPvNameCharsFrom`；`driver/paging.c` 的 `RkgProcessVmAttr`、`RkgProcessVmAttrFormat`；`driver/vmpolicy.h` 的 `RkgPvAttrText`；`driver/vm.c` 的 `RkgVmFaultsTake`；`driver/submit.c` 的 `RkgSchedReportFaults` 与超时检查；`driver/group.c` 的 `RkgSchedTerminateAllLocked`、`RkgSchedTerminateVictimsLocked`；`driver/ddi.c` 的 `RkgDxgkResetFromTimeout` |
| 虚拟机退出清理 | `VRT-KPV-FAULT-CLEAN` | 来宾进程销毁时终止它的组并释放地址空间；工作者进程销毁时收掉登记的来宾、清指针；每台虚拟机写一行清理汇总 | `driver/paging.c` 的 `RkgPvVmGuestTeardown`、`RkgPvVmWorkerCleanup`、`RkgProcessVmWorkerRegister`、`RkgProcessGet`、`RkgProcessPut`、`RkgProcessRelease`；`driver/group.c` 的 `RkgGroupsOfVmTerminate`、`RkgGroupKillLocked`；`driver/vmpolicy.h` 的 `RkgPvVmGroupAction`、`RkgPvVmCleanupSummaryEmit` |

## 故障归属

四处共用一个分类与一个取数入口：

- 分类是 `driver/vmpolicy.h` 的纯函数 `RkgPvFaultAttr`：返回 0 = 肇事进程不是虚拟机进程（含工作者进程自己），行与不加归属时逐字相同、不计数；返回 1 = 虚拟机进程但所属虚拟机判不出，写 `vm unknown`、不计数；返回 2 = 判出记录，写 GUID 与来宾进程名、计数自增。引擎复位肇事行另用 `RkgPvErCulpritAttr`：无辜组（`aborted`）返回 0。判"是不是虚拟机进程"只看进程对象的 `VirtualMachineProcess` 标志。
- 取数是 `driver/paging.c` 的 `RkgProcessVmAttr`：由来宾进程对象经虚拟机数据的共用入口 `RkgProcessVmRecord` 取所属虚拟机的 GUID，与进程名一起拷成值快照（`driver/render.h` 的 `RKG_VM_ATTR`）。只拷值、不存指针：填好快照到日志写出来之间，来宾与工作者进程都可能被销毁，指针活不到那时候。来宾没有登记到工作者进程或记录未收下时判不出，写 `vm unknown`；工作者进程已销毁时记录仍可读（来宾对象持工作者对象的引用）。

四处的取数位置与行：

| 处 | 取数位置 | 读快照的位置 |
|---|---|---|
| 页错误 | `driver/vm.c` 的 `RkgVmFaultsTake`（`driver/group.c` 的 `RkgSchedHandleMmuFaults` 调）填页错误现场时（AsLock 下），写进 `RKG_FAULT_INFO.Vm`；同时把这台虚拟机的页错误计数加一 | `driver/submit.c` 的页错误行（锁外） |
| 作业超时作废组 | `driver/submit.c` 的超时检查写杀组行时（SchedLock 下），同时把这台虚拟机的作业超时计数加一 | 同一行 |
| 整机超时恢复 | `driver/group.c` 的 `RkgSchedTerminateAllLocked`（`RkgSchedPreReset` 调用）采集第一个肇事（`Innocent` = 0）组的快照，写进 `RKG_TDR.Vm` | `driver/ddi_tdr.c` 的 `tdr: ResetFromTimeout done` 行 |
| 引擎复位判出肇事组 | `driver/group.c` 的 `RkgSchedTerminateVictimsLocked` 逐组收尾时 | 同一行（只有 `culprit` 加后缀，`aborted` 不加） |

整组的终止与作废机制不归本模块：AS 槽与组槽的簿记见[进程地址空间](../../../kmd/memory/process-vm/README.md)与[槽位调度与优先级](../../../kmd/scheduling/slot-scheduling/README.md)。作业超时行每组只写一次（超时守卫），因此每虚拟机的作业超时计数按组算。

## 虚拟机退出清理

虚拟机被强制关闭时，销毁路径按进程标志分流（判定是 `driver/vmpolicy.h` 的纯函数 `RkgPvProcessClass`）：

- 来宾进程销毁：先终止它的全部组——在槽的组发 TERMINATE 并等 ack（`RkgCsgWaitAcks` 约 100 ms 上限），ack 不了的留槽等复位；不在槽的组直接终止；在途作业带错完成。之后原有的 VM 收尾正常释放地址空间。清理不等 GPU 自己做完。
- 工作者进程销毁：把还登记在它 `VmGuestList` 上的来宾进程一并收掉（终止组、摘链、清来宾对象里的工作者指针），之后任何路径都不再解引用那个指针。
- 每台虚拟机一行清理汇总（GUID、销毁的来宾进程数、终止的组数、剩余未终止的组数、用时），写在工作者进程对象释放时；行原文见 [reference.md](reference.md)。

来宾进程在 `CreateProcess` 时登记到工作者进程对象并持有一个引用：工作者对象的内存由此活到最后一个登记的来宾销毁。系统在 `Stop-VM -TurnOff` 时按什么顺序调哪些 DDI 有两处未确认，驱动对两种顺序都成立，开发板上的核对方法与依据见 [design.md](design.md)。

## 每虚拟机的计数

两个计数在工作者进程对象（`RKG_PROCESS`）上：`VmFaults`（页错误）与 `VmTimeouts`（作业超时），`InterlockedIncrement` 自增，自增后的值随归属快照进对应的日志行。记录只写在工作者进程对象上，对象随虚拟机销毁而释放，计数不落注册表、不进 `RKG_DIAG`。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 能力位、开关 `GpuPv`、建进程时记的虚拟机标志与进程名 | [能力声明与观测日志](../caps/README.md) |
| 虚拟机记录（GUID、安全位）与 `SetVirtualMachineData` | [虚拟机数据与安全虚拟机](../vm-data/README.md) |
| 虚拟机进程能发哪些 Escape、拒绝的回法 | [Escape 与诊断接口的限制](../escape-policy/README.md) |
| 超时恢复的硬件序列（TERMINATE、软复位、AS 收回） | 复位路径（`driver/reset.c`、`driver/group.c` 的既有机制） |
| 组的槽位、终止与在途作业的机制 | [槽位调度与优先级](../../../kmd/scheduling/slot-scheduling/README.md) |

## 代码位置

| 位置 | 做什么 |
|---|---|
| `driver/vmpolicy.h` 的 `RkgPvFaultAttr` | 归属分类：0 = 宿主，1 = vm unknown，2 = 有虚拟机记录 |
| `driver/vmpolicy.h` 的 `RkgPvErCulpritAttr` | 引擎复位肇事行的归类：无辜组返回 0 |
| `driver/render.h` 的 `RKG_VM_ATTR` | 归属快照（值拷贝）：分类、计数值、GUID、来宾进程名 |
| `driver/render.h` 的 `RKG_PROCESS.VmFaults` / `VmTimeouts` | 每虚拟机的两个计数 |
| `driver/paging.c` 的 `RkgProcessVmAttr`、`RkgProcessVmAttrFormat` | 取归属快照；快照 → 日志行的归属后缀（文字由 `driver/vmpolicy.h` 的 `RkgPvAttrText` 生成） |
| `driver/vm.c` 的 `RkgVmFaultsTake` | 页错误现场填 `RKG_FAULT_INFO.Vm`，页错误计数自增 |
| `driver/submit.c` 的 `RkgSchedReportFaults` | 页错误行加归属后缀（宿主进程原样） |
| `driver/submit.c` 的作业超时行 | 杀组行加归属后缀，作业超时计数自增 |
| `driver/group.c` 的 `RkgSchedTerminateAllLocked` | 采集第一个肇事组的快照进 `RKG_TDR.Vm` |
| `driver/group.c` 的 `RkgSchedTerminateVictimsLocked` | 引擎复位肇事行加归属后缀 |
| `driver/ddi_tdr.c` 的 `RkgDxgkResetFromTimeout` | 入口清快照，`done` 行加归属后缀 |
| `driver/paging.c` 的 `RkgProcessGet` / `RkgProcessPut` | 进程对象引用计数：VM 一个 + 每个登记来宾一个；归零释放 |
| `driver/paging.c` 的 `RkgProcessVmWorkerRegister` | 来宾进程 `CreateProcess` 时登记到工作者进程对象 |
| `driver/paging.c` 的 `RkgPvVmGuestTeardown` | 来宾进程销毁：终止本进程的组、从工作者对象摘链计数 |
| `driver/paging.c` 的 `RkgPvVmWorkerCleanup` | 工作者进程销毁：收掉登记的来宾（终止组、摘链、清指针） |
| `driver/paging.c` 的 `RkgProcessRelease` | 每台虚拟机一行清理汇总（只写一次） |
| `driver/group.c` 的 `RkgGroupsOfVmTerminate` | 整组终止：在槽与否、有无在途作业都收，不等 GPU |
| `driver/group.c` 的 `RkgGroupKillLocked` | 组从活状态被终止时计入所属虚拟机的清理计数 |
| `driver/vmpolicy.h` 的 `RkgPvVmGroupAction`、`RkgPvVmCleanupSummaryEmit` | 清理"收不收"与汇总行"写不写"的纯判定 |
| `test/hosttest_core.c` 的 VRT-KPV-FAULT vm-cleanup | 清理判定的单测 |
| `test/hosttest_core.c` 的 VRT-KPV-FAULT fault-cleanup | 归属分类的单测 |
| `test/hosttest_core.c` 的 VRT-KPV-FAULT engine-reset-attr | 引擎复位肇事行归属的单测 |

## 依赖

- 依赖：[虚拟机数据与安全虚拟机](../vm-data/README.md) 的 `RkgProcessVmRecord` 取所属虚拟机的 GUID；[能力声明与观测日志](../caps/README.md) 在建进程时记下的虚拟机标志与进程名；`driver/group.c` 的组终止机制（TERMINATE、ack、作业带错完成）。
- 被依赖：无。虚拟机退出清理复用同一取数入口。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [reference.md](reference.md) | 四处归属日志行的原文、字段含义、计数器位置与清理汇总行的原文 |
| [design.md](design.md) | 两个微模块的工作原理、系统的销毁顺序（含未确认项）、对象生存期与引用、并发与锁序、计数语义 |
| [testing.md](testing.md) | 单测覆盖、上板步骤与判据、验证记录 |

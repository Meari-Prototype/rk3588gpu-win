# 故障归属与虚拟机退出清理的设计

- 文档号：`VRT-KPV-FAULT`。

本文件写两个微模块的工作原理、并发规则与设计选择：故障归属怎么把肇事进程对到虚拟机、把值带到日志行；虚拟机被强制关闭时驱动怎么在有限时间内收干净。接口与日志原文见 [README.md](README.md) 与 [reference.md](reference.md)；上板步骤与判据见 [testing.md](testing.md)。

## 概述

两个微模块共用一份数据：工作者进程对象（`RKG_PROCESS`）。虚拟机记录、每虚拟机的两个计数、登记链与清理计数都在它上面。

- `RKG_VM_ATTR` 是归属快照，值拷贝，含分类、计数值、GUID 与来宾进程名。填快照与写日志之间进程可能被销毁，因此快照只存值、不存指针。快照在三处落地：`RKG_FAULT_INFO.Vm`（页错误现场）、`RKG_TDR.Vm`（整机超时恢复），以及引擎复位逐组收尾时的局部变量。
- `RKG_PROCESS.VmFaults`、`VmTimeouts` 是每虚拟机的两个计数，归属后缀里的 `faults` / `timeouts` 取自它们。
- `RKG_PROCESS.VmGuestList`、`VmGuestCount` 登记这台虚拟机名下的来宾进程；`VmGuestsGone`、`VmGroupsTerm`、`VmGroupsLeft`、`VmCleanupT0`、`VmSummaryDone` 服务于清理汇总行。
- 来宾进程对象用 `VmWorker`（不可变指针，持工作者对象的一个引用）与 `VmWorkerLink`（挂在 `VmGuestList` 上）登记到工作者进程对象。

## VRT-KPV-FAULT-ATTR 故障归属

### 触发条件

当页错误上报、作业超时作废组、整机超时恢复、引擎复位判出肇事组这四处要写日志时，先把肇事进程对象交给 `RkgProcessVmAttr` 取快照，再按快照的分类决定这一行加不加后缀。

### 流程

1. 分类。`RkgPvFaultAttr` 读进程标志的分类与"记录取到了没有"两个输入：分类没有 `VirtualMachineProcess` 位（0 或 2，含工作者进程自己）返回 0；有这一位但记录判不出返回 1；返回 2 表示有记录。引擎复位用 `RkgPvErCulpritAttr`，`Innocent` 为 1 的无辜组直接返回 0。
2. 取数。`RkgProcessVmAttr` 先按 `RkgProcessVmRecord` 取 GUID 与安全位；判不出时把 `Attr` 置 1 就返回。判出时拷 GUID、拷 `VmNameChars` 与 `VmName` 到快照，再把工作者进程对象交给调用方。写日志时 `RkgProcessVmAttrFormat` 把快照转成后缀文字（`driver/vmpolicy.h` 的纯函数 `RkgPvAttrText`）；没有名字时写 `(none)`。
3. 计数。页错误在 `driver/vm.c` 的 `RkgVmHandleFaults`（AsLock 下）自增 `VmFaults`；作业超时与引擎复位在 `driver/submit.c` / `driver/group.c` 的写日志处自增 `VmTimeouts`；自增后的值写进快照。
4. 写行。五处日志行各只有一条 `GpuLog`，格式串在固定位置留一个 `%s` 接后缀：分类 0 为空串，行与不加归属时逐字相同；分类 1 为 `, vm unknown`；分类 2 为 `, vm <GUID> (<进程名>)`，页错误、作业超时与引擎复位肇事行再带计数。主机单测（`VRT-KPV-FAULT attr-text`）把五处的行按分类 0、1、2 三种形态各展开一次，三种形态逐字相同。

进程名在存进进程对象时就已处理过结尾 NUL：系统给的 `ProcessNameLength` 含 NUL（开发板实测：`\Device\HarddiskVolume3\Windows\System32\csrss.exe` 是 50 个字符，系统报 51），`RkgPvNameCharsFrom` 先按 `RKG_PV_NAME_CHARS` 截到 64 个字符，再看截断后的最后一个字符是不是 NUL，是就去掉。`UNICODE_STRING.Length` 不计 NUL；把 NUL 计入 Length 会让 `%wZ` 把 NUL 写进日志行，`GpuLog` 的 `RtlStringCbLengthA` 量到 NUL 就停，名字后的字段全部丢失。建设备、建上下文、Escape 拒绝、页错误、作业超时、整机超时恢复与建进程观测行都从这份存下的名字取值。

### 并发与加锁

- 四处取数都在锁内或锁外线程上做，只读内存、不拿新锁：页错误在 AsLock 下，作业超时在 SchedLock 下，整机超时恢复的快照在 `RkgSchedTerminateAllLocked` 逐组收尾时采集，引擎复位在 `RkgSchedTerminateVictimsLocked` 的既有锁内。
- 快照是值拷贝，日志在锁外或锁内写出都不依赖进程对象还在。
- 计数用 `InterlockedIncrement`，任意 IRQL 安全。
- `RkgProcessVmAttr` 不持有锁。`VmName` 在建进程时写一次之后不变；记录的三个字段按发布规则读（`ReadAcquire` 读到 `VmRecorded` 为 1 之后才读，见 [vm-data 的 design.md](../vm-data/design.md#并发与-irql)），记录收下之后不变。
- 交给调用方的工作者对象指针由肇事来宾对象的登记引用保活；调用方持肇事组的 VM 引用（VM 持来宾对象的引用），自增计数时工作者对象的内存一定有效。

## VRT-KPV-FAULT-CLEAN 虚拟机退出清理

### 触发条件

当 `DxgkDdiDestroyProcess` 被调用、且进程带虚拟机标志时进入清理路径：来宾进程（`VirtualMachineProcess` 置位）走来宾清理，工作者进程走工作者清理。宿主进程与开关 `GpuPv` 关时的调用不进入这条路径。

### 流程

1. 来宾进程销毁：`RkgPvVmGuestTeardown` 对登记过的来宾先把清理用时起点写一次（`VmCleanupT0`），然后终止本进程的全部组，最后在工作者对象的 `ProcessLock` 内从 `VmGuestList` 摘链：`VmGuestsGone` 加一、`VmGuestCount` 减一。登记引用不在这里放。之后原有的 VM 收尾释放地址空间。
2. 工作者进程对象的引用按"引用归持有者"：第 1 个由工作者自己的 VM 持有（`RkgVmCreateForProcess` 建），由 vm.c 的 `RkgVmRelease` 放（VM 最后一个引用）；之后每个登记的来宾对象各持一个（登记时取），只在来宾对象最终释放（`RkgProcessRelease`）时放。工作者对象因此活到最后一个来宾对象释放之后，来宾对象经 `VmWorker` 读它的内存恒有效。四种事件各做什么由 `driver/vmpolicy.h` 的 `RkgPvVmLifeAction` 规定：

| 事件 | 发生处 | 动作 |
|---|---|---|
| 来宾登记 | 来宾 `CreateProcess`，`RkgProcessVmWorkerRegister` | 工作者还活着时挂链、取一个引用、写 `VmWorker`；否则不登记 |
| 工作者清理 | 工作者 `DestroyProcess`，`RkgPvVmWorkerCleanup` | 对仍登记、未进入自己的销毁的来宾：取它 VM 的临时引用，终止它的组，放临时引用。不摘链、不改指针、不放登记引用 |
| 来宾销毁 | 来宾 `DestroyProcess`，`RkgPvVmGuestTeardown` | 终止自己的组；登记过的再摘链。不放登记引用 |
| 来宾最终释放 | 来宾对象最后一个引用归零，`RkgProcessRelease` | 登记过的放登记引用（可能是工作者对象的最后一个，工作者对象随即释放并写汇总行） |

3. 整组终止：`RkgGroupsOfVmTerminate` 持 `HwGate` 共享与 `SchedLock` 遍历 `WddmGroups`，按 `RkgPvVmGroupAction` 判定收不收。活状态（CREATED、ACTIVE、SUSPENDED）一律收，在槽与否、有无在途作业都不改变结论。在槽的 ACTIVE 组发 TERMINATE 并等 ack（`RkgCsgWaitAcks` 内先忙等约 2 ms、再按 1 ms 轮询到 100 ms 上限）；ack 不了的留槽等复位，计入 `VmGroupsLeft`；不在槽的组直接终止。待发与在途作业带错完成（`ECANCELED`），fence 仍然退役。组不从 `WddmGroups` 摘链（由 `DestroyContext` 的 `RkgGroupDestroyWddm` 摘，有 `IsListEmpty` 守卫），置 `Destroyed` 后调度线程不再给它绑槽、不再收新作业。
4. 地址空间的释放：组已终止解绑、`ActiveCnt` 归零时走正常的 AS 关闭（`RkgVmProcessDestroy` → `RkgVmDropAs` → `RkgAsDisable`，有界轮询）。只有 TERMINATE 未 ack 的组还占槽时，才走已有的最后处理——AS 当场关成 UNMAPPED，固件再访问按 AS 故障走现有杀组路径。正常路径下这条最后处理不触发。
5. 工作者进程销毁：`RkgPvVmWorkerCleanup` 在 `ProcessLock` 内给最多 16 个仍登记、还活着的来宾的 VM 各取一个临时引用（VM 持来宾对象的引用，两者在锁外都不会消失），放锁之后逐个终止组、放临时引用。来宾的链、指针与登记引用都不动。超过 16 个的来宾由它们自己的销毁路径收，另写一行 `'W'` 说明。
6. 清理汇总：工作者进程对象释放时（它自己的 VM 与全部登记来宾对象的引用归零）`RkgProcessRelease` 按 `RkgPvVmCleanupSummaryEmit` 写一行，每台虚拟机恰一行。这一刻晚于最后一个来宾对象释放，也就晚于这台虚拟机全部组的终止，四个计数已经落定。四个计数的时点与语义见下表。

| 计数 | 何时加 | 语义 |
|---|---|---|
| `VmGuestsGone` | 来宾在自己的销毁里从 `VmGuestList` 摘链时 | 销毁的来宾进程数 |
| `VmGroupsTerm` | 这台虚拟机的组从活状态被终止且解绑（`RkgGroupKillLocked` 调 `RkgProcessVmNoteGroupTerm`） | 终止的组数 |
| `VmGroupsLeft` | 这台虚拟机的组终止时 TERMINATE 未 ack、留在槽上 | 剩余未终止的组数 |
| `VmCleanupT0` | 第一个销毁路径事件（来宾或工作者进程销毁，先到者） | 用时的起点 |

`VmGroupsTerm` 含这台虚拟机的组从收下记录到清理收尾之间被终止的全部次数：正常销毁上下文（`DestroyContext` 路径的 `RkgGroupDestroyWddm`）与退出清理的终止都算；作业超时杀组也经 `RkgGroupKillLocked`，同样计入。整机复位与引擎停止的整批终止（`RkgSchedTerminateAllLocked`，不经过 `RkgGroupKillLocked`）不计入。

组终止的分类只在一处：`driver/paging.c` 的 `RkgProcessVmNoteGroupTerm`，分类规则是 `driver/vmpolicy.h` 的 `RkgPvVmGroupTermKind`（输入是杀组前的状态与杀组后是否仍在槽）。`RkgGroupsOfVmTerminate` 写的 `sched: vm N cleanup` 行里的两个本地数按同一分类函数得出，与工作者对象上的两个计数口径相同。组属于登记过的来宾时计数写到工作者对象上，工作者进程已销毁也同样写：来宾对象持工作者对象的引用，工作者对象释放（写汇总行）一定在这台虚拟机最后一组终止之后。快照超限的来宾（超过 16 个）不进工作者清理的快照，其组由自身销毁路径收，计数不受影响。

### 系统的销毁顺序（未确认）

虚拟机强制关闭（`Stop-VM -TurnOff`）时，系统销毁这台虚拟机在驱动里的对象：逐个来宾进程的上下文、设备与进程（`DestroyContext`、`DestroyDevice`、`DestroyProcess`），以及虚拟机工作者进程的 `DestroyProcess`。下列两点查不到确凿依据，标"未确认"，上板按下表核对：

| 问题 | 现状 | 开发板上的核对方法 |
|---|---|---|
| 来宾进程与工作者进程的 `DestroyProcess` 谁先来 | 未确认。板上事实只有建进程顺序：工作者先建、来宾后建（开发板实测）。验证记录中没有强制关闭时销毁行先后的记录；系统文档（`d3dkmddi.h` 的 `DXGKARG_CREATEPROCESS` 说明）也不写销毁顺序 | 内核日志里 `pg destroy_process %p (dxgk %p, pid %p, vm %u, …)` 各行的先后：工作者进程（它的建进程行带 `VirtualMachineWorkerProcess 1`）与来宾进程（`csrss.exe` 等）谁在前 |
| `DestroyProcess` 到来时上下文与设备是否已销毁（组是否已不在册） | 未确认。系统通常先拆子对象再销毁进程 `[推断]`；驱动不依赖这一点 | 同上，对照 `ddi: destroy context`、`ddi: destroy device` 行与 `pg destroy_process` 行的先后 |

驱动的设计对两种顺序都成立：来宾进程销毁时终止它自己的组；工作者进程销毁时把它名下还登记着的来宾进程一并收掉。谁先到，清理都完整。系统不会在工作者进程销毁之后再来宾进程 `CreateProcess` `[推断]`（虚拟机那时已不存在）；若日志出现这个顺序，登记路径看到工作者对象的 magic 已是 DEAD，不登记，`VmWorker` 留 NULL，该来宾按"判不出所属虚拟机"处理，不会出错。

主机单测（`test/hosttest_core.c` 的组 `VRT-KPV-FAULT vm-lifetime`）按规则函数的返回值模拟引用计数，运行四种次序：工作者先销毁、来宾先销毁、工作者清理时来宾正在销毁（magic 已是 DEAD、未摘链）、工作者在锁内取完来宾 VM 的临时引用之后，来宾走完销毁（临时引用成为最后一个，来宾对象与登记引用在工作者线程上放掉）；工作者清理按 `RkgPvVmWorkerCleanup` 分成锁内快照与锁外终止两步。每种都断言每个引用恰好放一次、工作者对象在最后一个来宾对象释放之后才释放、来宾 VM 的引用归零。

### 已知限制：虚拟机停止后再开机，来宾停在启动画面（系统一侧）

虚拟机停止后再开机，来宾可能停在 Hyper-V 标志与加载动画，10 分钟不变；删除 GPU 分区适配器再开机、之后加回适配器，来宾能开。三份 ETW 跟踪（Microsoft-Windows-DxgKrnl 全部关键字级别 5 加 Microsoft-Windows-Hyper-V-Worker，各从开机前到开机后 30～40 秒）的对比结论：停在这一步的是系统的虚拟 PCI 打开流程，本驱动在整个开机期间没有被调用过，与驱动的对象留存无关。

**停在哪一步。** 三份跟踪里 `vmwp.exe`（GPU 分区的工作者进程）的 vGPU 设置序列逐事件相同、全部成功：`DXGKVGPU_ESCAPE_TYPE_INITIALIZE`、`DpiSriovAttach`、`DxgkDdiGetVirtualGpuProfile`、`DxgkDdiSetVirtualGpuVmBus`、`DxgkDdiQueryProbedBars`、`DXGKVGPU_ESCAPE_TYPE_RESUME` 等。接着 Hyper-V-Worker 记"虚拟机已与 Channel 上的虚拟 PCI 协议版本 0x10005 成功协商"，同一个 `vmwp.exe` 线程发 3 次 `DXGKVGPU_ESCAPE_TYPE_READ_PCI_CONFIG`（offset 6、52、64，均成功）。能开的那一次在约 1.2 秒后走完打开：一次读配置空间失败（DxgKrnl 记 `Failed to read PCI config space`，状态 `0xC0000001`），vmwp 记 `vmvpci.dll configspaceemulator.cpp(202) Exception 80004005`（CallContext `Vpci::Core::VirtualBusMmioHandler::NotifyMmioRead`，Hyper-V-Worker 事件 1520），随后记"已在虚拟 PCI 设备上打开来宾操作系统"（事件 33107），来宾全量枚举配置空间（33107 之后 966 次 `READ_PCI_CONFIG`，整份跟踪共 1 033 次），之后本驱动第一次被调（`SetVirtualMachineData`，时刻按 DxgKrnl 事件 262 携带的 10 MHz 时戳换算），来宾 `csrss` 进程建到驱动，第一次来宾提交，来宾开机。没有走完打开的那两份跟踪里：3 次读取之后 `vmwp.exe` 再没有任何 vPCI 与 vGPU 事件直到跟踪结束（分别还有 28 秒与 38 秒），33107 从未出现。也就是说，来宾已发出打开虚拟 PCI 设备的请求，宿主的 vPCI 栈（vmwp 的 `vmvpci.dll`）没有走完打开，来宾在启动画面等设备打开完成。

**与 GPU 内核驱动无关的依据。** 虚拟 PCI 设备的配置空间由系统的 vGPU 栈仿真，本驱动没有实现任何一个 vGPU 配置空间 DDI（`driver/` 里没有 `GetVirtualGpuProfile`、`QueryProbedBars`、`ReadVirtualFunctionConfig`、`SetVirtualGpuVmBus` 等符号），打开流程在到达本驱动之前就停住了；停在启动画面的开机期间本驱动零调用（跟踪的 klog 没有 `SetVirtualMachineData`、带虚拟机标志的 `qai`、`create device`、`create_process`），宿主 `dwm` 呈现事件全程正常。

**与停止后对象留存对照。** 强制关闭、正常关机、停设备几种停止情况，之后的开机全部停在启动画面，驱动的对象留存不是决定因素（开发板实测）：

| 停止 | 驱动日志 | 驱动对象 |
|---|---|---|
| 强制关闭 | 8 个组 `killed`，无 `pg destroy_process`、无 `pg vm cleanup` | 工作者进程、来宾进程对象与组都留着，到停设备才收 |
| 强制关闭 | 3 秒内 6 行 `pg destroy_process` 加 `pg vm cleanup … destroyed 6, terminated 11, left 0` | 全部释放 |
| 正常关机 | 2 行 `pg destroy_process` 加 `pg vm cleanup … destroyed 2, terminated 2, left 0, 10709 us` | 全部释放 |
| 停设备 | 8 行 `pg destroy_process` 加 stop device 汇总 | 驱动整个重建，开机仍停在启动画面 |

**规避。** 板上能开的做法：强制关闭来宾，去掉 GPU 分区适配器，不带 GPU 开机（来宾常进修复界面，回车继续），正常关机，加回 GPU 分区适配器，再开机（开发板实测 18～32 秒能开）。`new-guest-vm.ps1 -Stage Recover` 按这个顺序自动执行（命令清单见[来宾虚拟机搭建](../../platform/guest-vm/reference.md)）。重启宿主 GPU 设备（`pnputil /restart-device`）只在部分场合有效，不作为规避做法。

### 并发与锁序

- 锁序按 `driver/wddmif.h` 第 10 节的层次（HwGate(L2) → ProcessLock(L4) → SchedLock(L5) → AsLock(L6)）。清理路径分段取锁：工作者对象的 `ProcessLock` 只护登记链的挂摘与快照，`HwGate` 共享 + `SchedLock` 护组终止，两段不同时持有——持 `ProcessLock` 时不取 HwGate 与 SchedLock。杀组路径在 `SchedLock` 下只以 `Interlocked` 写工作者对象的计数，不取 `ProcessLock`。
- `DestroyProcess` 在 PASSIVE 调用 `[SDK: shared/d3dkmddi.h:5216]`，进来时不持任何锁。TERMINATE 的 ack 等待有 100 ms 上限；AS 关闭的寄存器轮询有界（`GPU_TIMEOUT_AS_US`）；不新增无限等待 GPU 的路径。
- 工作者清理只在 `ProcessLock` 内看来宾的 magic 并取它 VM 的临时引用：在链上的来宾一定未走到自己的摘链，它的 VM 至少还有进程持的那个引用，取引用安全。来宾自己的销毁与本清理同时终止同一组时，由 `SchedLock` 串行、组的 `Destroyed` 守卫幂等。
- 工作者对象的内存由来宾对象的登记引用保活：来宾清理、杀组计数与归属取数都不需要另取引用，也不存在"读出指针之后、取引用之前对象被释放"的窗口。
- 同一个原因只写第一次的规则不适用于清理路径：汇总行每台虚拟机恰一行，组终止与清理扫描的日志行数以组数与残留为上界，不随提交量增长。
- 宿主进程不进清理路径（`RkgPvProcessClass` 为 0 时 `DestroyProcess` 的行为与不加清理时逐字相同）；开关 `GpuPv` 关时系统不带虚拟机标志，全部新路径不可达。

## 设计选择

| 选择 | 取什么 | 理由 |
|---|---|---|
| 归属做成值快照 | `RKG_VM_ATTR` 只存值 | 填快照到写日志之间来宾与工作者进程都可能销毁，存指针会读到已释放的内存 |
| 每虚拟机的计数放在工作者进程对象上 | `VmFaults` / `VmTimeouts` | 一台虚拟机一个工作者进程，不需要表；对象随虚拟机释放，计数自然消失 |
| 判不出所属虚拟机时不计数 | 只写 `vm unknown` | 计数没有落点；判不出说明来宾没有登记到工作者进程或没有记录 |
| 引擎复位的无辜组不加后缀 | `RkgPvErCulpritAttr` 返回 0 | 无辜组（`aborted`）不是肇事者，加后缀会把责任记错虚拟机 |
| 清理挂在 `DestroyProcess` 还是 `DestroyDevice` | `DestroyProcess` | 锚点是进程对象（虚拟机的归属全在进程上）；设备销毁收尾上下文的路径已有，进程销毁是系统保证会到的最后一步 |
| 组终止放来宾销毁路径还是调度线程 | 来宾销毁路径同步做 | 在槽组发 TERMINATE 等 ack 的等待有界（100 ms）；同步做让"销毁返回时组已不在槽"成为常态，AS 正常释放。调度线程异步做则销毁返回后组还占槽，地址空间只能走 UNMAPPED 的最后处理 |
| 工作者对象怎样保活 | 来宾对象持一个引用，只在来宾对象最终释放时放；指针不可变 | 同一个引用由一方取、同一方放，读方不需要另取引用；工作者销毁时清来宾的指针或替来宾放引用会让引用由两边放，读方读出指针与取引用之间留下释放后使用的窗口 |
| `VmGroupsTerm` 是否区分"正常销毁"与"强制清理" | 不区分 | 销毁顺序未确认，两种来源的组终止在系统侧无从区分；汇总行按"这台虚拟机的组被终止的总数"口径，上板判"大于 0"够用 |
| 来宾超过快照容量（16 个） | 超出的组由来宾自己的销毁路径收 | 一台虚拟机的来宾进程通常 1 个（`vmmem`，开发板实测）；16 是防御值，超限时记 `'W'`，计数缺失在本文件写明 |

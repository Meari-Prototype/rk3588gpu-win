# 故障归属与退出清理的日志与计数

- 文档号：`VRT-KPV-FAULT`。

本文件写五处归属日志行的原文、字段含义、每虚拟机计数器的位置与虚拟机退出清理汇总行的原文。分类与取数规则见 [README.md](README.md)，清理的设计见 [design.md](design.md)。

## 归属后缀

归属日志行（页错误、作业超时作废组、整机超时恢复、引擎复位判出肇事组的在槽与离槽两行，共五处）的后缀只有三种形态，按肇事进程区分：

- 宿主进程（含虚拟机工作者进程自己）：不加后缀，整行与不加归属时逐字相同。
- 虚拟机进程、所属虚拟机判不出（没有登记到工作者进程、没有记录等）：加 `, vm unknown`。
- 判出记录：加 `, vm <GUID> (<进程名>)`；页错误、作业超时与引擎复位肇事行再带这台虚拟机的计数（` faults <n>` / ` timeouts <n>`），整机超时恢复的行不带。

后缀的文字只在一处生成：`driver/vmpolicy.h` 的纯函数 `RkgPvAttrText`，经 `driver/paging.c` 的 `RkgProcessVmAttrFormat` 调用。带后缀的日志行（作业超时、三种页错误行、整机超时恢复、引擎复位在槽与离槽）各只有一条 `GpuLog`，格式串在固定位置留一个 `%s` 接后缀，宿主进程得到空串。GUID 写小写十六进制 `xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx`，与虚拟机数据、Escape 拒绝日志的 `%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x` 相同。进程名是系统建进程时给的名字前 64 个字符，ASCII 可打印字符原样写，其余字符写 `?`；没给名字时写 `(none)`。后缀最长 128 个字符，缓冲 `RKG_PV_ATTR_TEXT_MAX`（136 字节）放得下；缓冲不够时整个后缀写空串，不写半个。

## 页错误行

`pagefault: page fault AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) fence %u level %lu process %p%s: %s`

| 字段 | 含义 |
|---|---|
| `AS%lu`、`vm %lu` | 地址空间号与 VM 日志编号 |
| `process %p` | 肇事进程的 dxgk 句柄，`FaultedProcessHandle` 上报的同一个值 |
| 第一个 `%s` | 归属后缀：宿主进程为空；判不出为 `, vm unknown`；判出为 `, vm <GUID> (<进程名>) faults <n>`，`<n>` 是这台虚拟机的页错误计数，含本页错误的第几次 |
| 第二个 `%s` | 上报方式：挂在退役表项上、等更早的栅栏都完成之后上报，或找不到退役表项、当场上报 |

日志级别 `'W'`，写在 `driver/submit.c` 的 `RkgSchedReportFaults`。上报给系统的内容（`FaultedProcessHandle`、FENCE_INVALID 等）与归属无关。

另外两种页错误行带同一个后缀，都在 `process %p` 之后，计数词同为 `faults`：

- 硬件调度节点上的页错误（上报 `HWQUEUE_PAGE_FAULTED`）：`pagefault: HWQUEUE_PAGE_FAULTED AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) progress fence %llu rt hw queue %p hw context %p%s%s process %p%s`，同样写在 `RkgSchedReportFaults`。
- 软件调度下找不到肇事作业、没有上报的页错误：`pagefault: DMA_PAGE_FAULTED AS%lu vm %lu va %llx status %08x flags 0x%lx process %p%s not reported: no faulting job in flight (#%ld)`（第一次的那一行另写原因），写在 `driver/submit.c` 的 `RkgDmaFaultSkipLog`。

来宾运行在声明了硬件调度的节点上时，页错误写第一种行；这台虚拟机的页错误计数在三种行里同样递增。

## 作业超时作废组的行

`sched: job timeout: group %u %s queue %lu seqno %llu..%llu, extract %llx insert %llx, blocked reason %lu scoreboards %08lx, idle %02lx blocked %02lx, waited %llu ms, suspends %lu, deadline %llu (100 ns); killing the group%s`

| 字段 | 含义 |
|---|---|
| `group %u %s` | 组号与位置：`CSG <n>` 或 `off slot` |
| `queue`、`seqno`、`extract`、`insert` | 超时的队列、在途的 seqno 范围与环的读写位置 |
| `blocked reason`、`scoreboards`、`idle`、`blocked` | 在槽时读到的 CS 阻塞原因、记分板与组的空闲、阻塞队列位图 |
| `waited %llu ms` | 距最后一次进展的时长，不含停表的离槽时长 |
| `suspends %lu` | 这个队列被挂起离槽的次数 |
| `deadline %llu (100 ns)` | 超时时刻 |
| 末尾 `%s` | 归属后缀：判出时为 `, vm <GUID> (<进程名>) timeouts <n>`，`<n>` 是这台虚拟机的作业超时计数，含本组的第几次 |

日志级别 `'W'`，写在 `driver/submit.c` 的超时检查。同一个组只写一次（超时守卫），因此计数按组算：一个组超时一次计一。

## 整机超时恢复的行

`tdr: ResetFromTimeout done in %llu us (stage %u, failed %u, hard reset %u): groups terminated, in-flight work failed, GPU reset and firmware reloaded, scheduling waits for RestartFromTimeout%s`

| 字段 | 含义 |
|---|---|
| 前半行 | 耗时、走到的步骤、是否失败、是否补过硬复位 |
| 末尾 `%s` | 归属后缀：第一个肇事（`Innocent` = 0，含 fatal）组所属虚拟机的 GUID 与来宾进程名；恢复行不带计数 |

日志级别 `'W'`，写在 `driver/ddi_tdr.c` 的 `RkgDxgkResetFromTimeout`。归属快照在 `driver/group.c` 的 `RkgSchedTerminateAllLocked`（`RkgSchedPreReset` 调用）逐组收尾时采集，本 DDI 入口清一次：内部复位留下的值不会带进下一次恢复。引擎不在 READY 时进入的恢复没有肇事组，后缀为空。

## 引擎复位判出肇事组的行

单引擎复位（`ResetEngine` 路径，受害组逐个终止）里，判出肇事组（日志写 `culprit`）的那一行加归属后缀；无辜组（写 `aborted`）不是肇事者，后缀为空。在槽与不在槽两种行按同一规则：

`sched: engine-reset group %u CSG %ld: %s (in-flight %u, held %lu, terminate %u)%s`

`sched: engine-reset group %u off slot (was %s): %s (in-flight %u, held %lu, terminate 0)%s`

| 字段 | 含义 |
|---|---|
| 前半行 | 组号、槽号或原状态、`culprit` / `aborted`、在途与保留计数 |
| 末尾 `%s` | 归属后缀：判出时为 `, vm <GUID> (<进程名>) timeouts <n>`，`<n>` 是这台虚拟机的作业超时计数。作业超时与引擎复位两处都自增同一个计数 |

进程名的取法与截断规则：系统在建进程时给的 `DXGKARG_CREATEPROCESS.ProcessNameLength` 含结尾 NUL。开发板实测的名字 `\Device\HarddiskVolume3\Windows\System32\csrss.exe` 是 50 个字符，系统报 51；长度按含 NUL 处理时日志在名字后立刻断掉。`driver/paging.c` 的 `RkgDxgkCreateProcess` 用 `driver/vmpolicy.h` 的 `RkgPvNameCharsFrom` 存名字：先按 `RKG_PV_NAME_CHARS` 截到 64 个字符，再看截断后的最后一个字符是不是 NUL，是就去掉，不是就保留。长度含 NUL 与不含 NUL 两种口径都能对上，名字正好 64 个字符加 NUL（长度 65）仍记 64。建设备、建上下文、Escape 拒绝、页错误、作业超时、整机超时恢复与建进程观测行都从这份存下的名字取值：前几处经 `driver/paging.c` 的 `RkgProcessVmName` 转成 `%wZ`，五处归属后缀由 `RkgPvAttrText` 逐字符写出。`UNICODE_STRING.Length` 只算字符本身、不含 NUL；把 NUL 计入 Length，`%wZ` 会把 NUL 写进日志行，`GpuLog` 的 `RtlStringCbLengthA` 量到 NUL 就停，名字后的字段全部丢失。开发板实测：`(none)` 行用不含 NUL 的静态串，后缀完整；真实名字行在名字后断掉。同一份日志里最长的行有 510 个字符，名字行只有 239 个字符，不是行长上限。

日志级别 `'W'`，写在 `driver/group.c` 的 `RkgSchedTerminateVictimsLocked`（单引擎复位终止受害组）。加不加后缀的判定是 `driver/vmpolicy.h` 的纯函数 `RkgPvErCulpritAttr`：只有肇事行加，无辜组与宿主进程的行原样。开发板实测的现场：来宾 `kmtsmoke -Hang` 走引擎复位，组 4119 在挂起中被终止，那一行是 `sched: engine-reset group 4119 off slot (was suspended): culprit (in-flight 1, held 1, terminate 0)`，`culprit` 段与上表一致。

## 计数器位置

| 计数 | 位置 | 归零时机 |
|---|---|---|
| 每虚拟机的页错误数 | `RKG_PROCESS.VmFaults`（`driver/render.h`），只写在虚拟机工作者进程对象上 | 对象随虚拟机销毁释放；驱动卸载时随映像消失 |
| 每虚拟机的作业超时数 | `RKG_PROCESS.VmTimeouts`（同上） | 同上 |

计数只进日志行的 `faults %lu` / `timeouts %lu`，不进适配器的诊断计数结构 `RKG_DIAG`——0xE01 的布局与用户态共用，加字段要升 ABI。

## 虚拟机退出清理的汇总行

每台虚拟机一行，日志级别 `'I'`，写在 `driver/paging.c` 的 `RkgProcessRelease`——虚拟机工作者进程对象释放（VM 与全部登记来宾进程的引用归零）时写，每台只写一次。原文：

`pg vm cleanup: vm %08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x worker %p: guest processes destroyed %ld, groups terminated %ld, groups left %ld, %llu us`

| 字段 | 含义 |
|---|---|
| `vm %08x-…` | 虚拟机 GUID（`SetVirtualMachineData` 收下的，写法与归属后缀一致） |
| `worker %p` | 工作者进程对象（它的建进程行与销毁行用它对上） |
| `guest processes destroyed %ld` | 销毁的来宾进程数（从来宾进程的 `VmGuestList` 摘链处计） |
| `groups terminated %ld` | 终止的组数：这台虚拟机的组从活状态被终止且解绑的次数，含正常销毁上下文与退出清理的终止（依据见 [design.md](design.md) 的计数表） |
| `groups left %ld` | 剩余未终止的组数：TERMINATE 未 ack、留在槽上等复位的组；大于 0 时同分钟有 `sched: vm N cleanup: … left on slots` 行 |
| `%llu us` | 用时：从第一个销毁路径事件（来宾或工作者进程销毁，先到者）到本行 |

同一时刻附近的相关行：整组清理的逐 VM 汇总 `sched: vm %u cleanup: %lu group(s) terminated, %lu left on slots (terminate not acked, kept until reset)`（级别 `'W'` 仅在 `groups left` 大于 0 时，否则 `'I'`），与每个被终止组的 `sched: group %u killed (destroyed %u timedout %u fatal_queues %08x) cause %s, report %s`（整组清理时原因是 `virtual machine closed`，上报是 `none`）。工作者进程名下登记的来宾超过快照容量（16 个）时另有一行 `'W'`，说明超出的来宾由它们自己的销毁路径收。

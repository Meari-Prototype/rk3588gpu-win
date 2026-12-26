# 内核态 CPU 事件的设计

本文件写对象与生命周期、建对象的判定次序、用途码、链与锁、停止设备时的处理。系统侧的调用条件与说明页原文见 [platform.md](platform.md)。

## 概述

| 对象 | 内容 | 归属 |
|---|---|---|
| `RKG_CPUEV` | 一个系统 CPU 事件对象对应的驱动对象：`Magic`、`hDxgCpuEvent`、`Device`、`Process`、`Kinds`、`GroupFilter`、`Signals`、`Link` | 非分页池；`CreateCpuEvent` 成功时建并挂进适配器的链，`DestroyCpuEvent` 摘链后释放 |
| `RKG_CPUEV_DEV` | 特性开关、各拒绝原因的计数、链头、互斥量、待报环、工作项指针、停止中标志 | `GPU_DEVICE` 的尾部，`StartDevice` 重建 |
| `RKG_DEVICE`（`driver/render.h`） | 系统在 `CreateDevice` 里获得的设备簿记对象 | 设备对象的寿命；本模块只比较指针，不加引用 |
| `RKG_PROCESS`（`driver/render.h`） | 该设备的进程簿记对象（`RKG_DEVICE.hKmdProcess` 认出来的） | 进程对象的寿命；本模块只比较指针，不加引用 |

- 对象在非分页池：置位一侧会在设备中断级（`DISPATCH`）访问环与对象字段，分页内存不能在那里访问。
- `Kinds`（`Usage[0]`）为 0 表示没有收到用途，不置位；`GroupFilter`（`Usage[1]`）是组过滤器，0 表示不过滤。`CreateCpuEvent` 把两者清零，已知 Escape `CPUEVENTUSAGE` 写这两项（见下节的"用途码"）。
- `Device` 与 `Process` 只用来匹配事件源给的指针（组故障与页错误按进程，`CPUEV_FIRE` 按设备），不解引用、不加引用；引擎复位不按目标匹配，适配器上每个对象都算。
- `Signals` 是累计置位次数（工作项每成功置位一次加一，`DestroyCpuEvent` 的日志行把它写出来）。对象上没有"已经报过"的标记位：同一轮里一个对象只置一次的保证来自工作项的扫描方式（见"置位路径"）。

## 对象与生命周期

| 步骤 | 谁做 | 做什么 |
|---|---|---|
| 建对象 | 系统 | 用户态以 `D3DCREATE_SYNCOBJECT` 的 `SignalByKmd`（`Flags` 位 8）建 `D3DDDI_CPU_NOTIFICATION` 同步对象。对象属于某个设备（`hDevice`）时，系统在初始化的收尾调 `CreateCpuEvent` |
| 建驱动对象 | 驱动 | `RkgDxgkCreateCpuEvent` 核参数、建 `RKG_CPUEV`、挂链、写回 `hKmdCpuEvent` |
| 用对象 | 驱动 | 事件源经 `RkgCpuEvPost` 把事件并进待报环，预分配的工作项在 `PASSIVE` 毕业后持链的互斥量调 `DxgkCbSignalEvent`（`hEvent` 就是 `hDxgCpuEvent`，见"置位路径"） |
| 销毁 | 系统 | `DestroyCpuEvent` 只有 `DXGADAPTERSYNCOBJECT::Stop` 一个调用点，经用户销毁、进程退出、设备销毁时代为销毁、适配器停止四条路到达 |
| 摘链并释放 | 驱动 | `RkgDxgkDestroyCpuEvent` 持锁摘链、清 `Magic`、放锁后释放并把累计置位次数写进日志 |
| 停机 | 驱动 | `StopDevice` 先等正在执行或排队的工作项返回，再数一遍链上还剩几个对象；非 0 时写一行 `I`，不释放 |

对象不加设备引用。系统的说明页写"设备对象销毁时系统销毁全部关联的 KMD CPU 事件同步对象"，同时写"CPU 事件对象的寿命不依赖驱动的设备寿命"[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_createcpuevent.md:65、:69]（原文见 [platform.md](platform.md)）。两条合起来的含义是：系统保证在设备销毁与适配器停止时代为销毁对象，但对象与设备谁先消失不固定。因此：

- 对象的 `Device` 字段存 `CreateCpuEvent` 给的设备句柄，只用来与事件源给的设备指针比较，不解引用、不加引用计数。
- `DestroyDevice` 不遍历对象链：设备先消失时对象仍然有效，销毁由系统的 `DestroyCpuEvent` 完成。
- `DestroyCpuEvent` 按"对象在不在本适配器的链上"认句柄，不经过对象里的 `Device`，设备已经消失时它仍然安全。

## KMD-UAPI-CPUEV-CREATE 建对象的判定

`CreateCpuEvent` 在 3.0 起的初始化表里有槽位，3.0 及以上接口才拷这个字段 [SDK: km/dispmprt.h:2999-3000]。本驱动在 30、31、32 档恒挂 `RkgDxgkCreateCpuEvent`（不看开关 `NewDdiStubs`）；27、29 档没有这个槽位。

| 次序 | 条件 | 返回 | 原因码（日志里的名称） |
|---|---|---|---|
| 1 | 特性开关为 0（`CpuEv.OsEnabled` 为 0） | `STATUS_NOT_SUPPORTED` | `the OS did not enable KMD_SIGNAL_CPU_EVENT` |
| 2 | `pArgs` 为空 | `STATUS_INVALID_PARAMETER` | `the DDI arguments are NULL` |
| 3 | `Flags.Value` 不为 0 | `STATUS_INVALID_PARAMETER` | `the flags value is not 0 (the header defines only a reserved field)` |
| 4 | `hKmdDevice` 认不得，或不属于本适配器 | `STATUS_INVALID_PARAMETER` | `hKmdDevice is not a device of this adapter` |
| 5 | `hDxgCpuEvent` 为空 | `STATUS_INVALID_PARAMETER` | `hDxgCpuEvent is NULL` |
| 6 | 对象分不到 | `STATUS_NO_MEMORY` | `out of memory for the CPU event object` |
| — | 通过 | `STATUS_SUCCESS` | `accepted` |

- 第 2 至 5 项是纯函数 `RkgCpuevCreateVerdict`（`driver/cpuev_calc.c`），主机单测逐格核对；第 1、6 项与日志在 `driver/cpuev.c`。
- `Flags.Value` 只在头文件的 `DXGK_CREATECPUEVENTFLAGS` 里有一个 32 位保留位 [SDK: shared/d3dkmddi.h:948-958]，非 0 的值没有定义；系统当前恒传 0（见 [platform.md](platform.md)）。拒绝行里写出原值。
- `hKmdDevice` 的认法用设备句柄的两条规则之一：`RkgDeviceFromHandle` 按指针与 `Magic` 认出对象（任意 IRQL），再核它的 `Dev` 是本适配器（`driver/render.h`）。
- 成功时对象的字段一次填齐再挂链：`Magic`、`hDxgCpuEvent`、`Device`、`Kinds` = 0；`InsertTailList` 在 `Dev->CpuEv.Lock` 下；放锁之后才写 `hKmdCpuEvent` 并写一行 `I`（对象、设备句柄、`hDxgCpuEvent`）。

## KMD-UAPI-CPUEV-DESTROY 销毁

| 次序 | 条件 | 返回 | 原因码 |
|---|---|---|---|
| 1 | 特性开关为 0 | `STATUS_NOT_SUPPORTED` | `the OS did not enable KMD_SIGNAL_CPU_EVENT` |
| 2 | `hKmdCpuEvent` 不在本适配器的链上（为空、已销毁、属于别的适配器） | `STATUS_INVALID_PARAMETER` | `hKmdCpuEvent is not a CPU event object of this adapter` |
| — | 通过 | `STATUS_SUCCESS` | — |

- 认句柄的办法是持锁在 `Dev->CpuEv.List` 上按指针找对象，同时核 `Magic`。只看 `Magic` 不行：指针可能属于别的适配器，也可能已经被释放；在链上找不到时不摘任何东西。
- 摘链、取 `hDxgCpuEvent` 与 `Signals`、清 `Magic` 都在锁下；放锁之后写一行 `I` 再释放对象。销毁返回之后链上不再有它，置位一侧的路径（持同一把锁遍历）也看不到它。
- 系统只在 `hKmdCpuEvent` 非 0 时调本 DDI；驱动返回失败时系统不再重试，也不调第二次（见 [platform.md](platform.md)）。

## KMD-UAPI-CPUEV-USAGE 用途码

用户态在同步对象建好之后发一个已知 Escape（`D3DDDI_DRIVERESCAPETYPE_CPUEVENTUSAGE`，类型 2），告诉驱动这个对象的用途。私有数据是 48 字节的 `D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE` [SDK: shared/d3dukmdt.h:662-668]：

| 偏移 | 字段 | 谁填 | 驱动怎么用 |
|---|---|---|---|
| 0 | `EscapeType` | 用户态，值 2 | 分流用：`Flags.DriverKnownEscape` = 1 且为 2 才进本模块 |
| 4 | `hSyncObject` | 用户态 | 不看（系统按同步对象找到设备与对象） |
| 8 | `hKmdCpuEvent` | 系统（建对象时驱动写回的值） | 认对象 |
| 16 | `Usage[8]` | 用户态 | `[0]` 种类、`[1]` 组过滤、`[2]`～`[7]` 保留 |

- 结构在 32 位与 64 位进程下同为 48 字节：`D3DKMT_ALIGN64` 让 `hKmdCpuEvent` 在偏移 8 [SDK: shared/d3dukmdt.h:178-182]。`cpuev.h` 按这个版面定义 `RKG_CPUEV_USAGE_ESCAPE` 并用静态断言核 `sizeof` 与两个偏移（`hKmdCpuEvent` 8、`Usage` 16）；3.0 起的档上 `cpuev.c` 再与 SDK 的结构逐个偏移核对。
- 长度：系统只核私有数据不小于 `0x30`（见 [platform.md](platform.md)）；驱动侧按设计要求等于 48。

### 用途码

`Usage[0]` 是事件种类的位集（`RKG_CPUEV_KIND_*`，`driver/rk3588gpu_wddm.h`），`Usage[1]` 是组号过滤（0 = 本设备全部组），`Usage[2]`～`Usage[7]` 必须为 0。

| 位 | 名称 | 含义 |
|---|---|---|
| `0x1` | `RKG_CPUEV_KIND_GROUP_FAULT` | 本设备的组出现 `CS_FATAL` 或 `CS_FAULT`，按 `GroupFilter` 过滤 |
| `0x2` | `RKG_CPUEV_KIND_PAGE_FAULT` | 页错误 |
| `0x4` | `RKG_CPUEV_KIND_RESET` | 引擎复位 |
| `0x8` | `RKG_CPUEV_KIND_DEBUG` | `CPUEV_FIRE`（调试用途） |
| `0x10` | `RKG_CPUEV_KIND_DISPLAY_CHANGE` | 显示口接上或拔掉：`dispout_hpd.c` 的两个 HDMI 变化处置入口在处置之前置位；`dispout_dptgt.c` 的 DP 接上与断开、换模式失败清连接态时，在写好 `Tgt[2].Connected` 之后置位。目标全部（适配器上的每个对象都置位） |
| 其余 | 保留 | 必须为 0 |

判定是纯函数 `RkgCpuEvUsageVerdict`（`driver/cpuev_calc.c`）：

| 次序 | 条件 | 结果 | 原因码（日志里的名称） |
|---|---|---|---|
| 1 | `Usage[0]` 含保留位（`Usage[0] & ~RKG_CPUEV_KIND_ALL` 非 0） | 拒绝 | `Usage[0] has reserved kind bits set` |
| 2 | `Usage[2]`～`Usage[7]` 不全为 0 | 拒绝 | `Usage[2] to Usage[7] are not all 0` |
| 3 | 其余（含 `Usage[0]` 为 0） | 接受 | — |

`Usage[0]` 为 0 表示停用这个对象，不是错误；驱动把 0 存进 `Kinds`。

### 分流与判定次序

`RkgDxgkEscape` 在信封校验之前分出这类 Escape（`Flags.DriverKnownEscape` = 1 且私有数据开头的类型为 2），交给 `RkgCpuEvUsageEscape`。安全虚拟机发来的类型 2 也经过这里：说明页写已知 Escape 从安全虚拟机发来也交给宿主驱动（原文见 [platform.md](platform.md)）。其余已知 Escape（类型 0、1、3）的处理与之前相同。

| 次序 | 条件 | 返回 | 原因码（日志里的名称） |
|---|---|---|---|
| 1 | `PrivateDriverDataSize` 不等于 48 | `STATUS_INVALID_PARAMETER` | `PrivateDriverDataSize is not sizeof(D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE)` |
| 2 | `hDevice` 不是本适配器的设备 | `STATUS_INVALID_PARAMETER` | `hDevice is not a device of this adapter` |
| 3 | `hKmdCpuEvent` 不在适配器链上，或对象的设备与 `hDevice` 不同 | `STATUS_INVALID_PARAMETER` | `hKmdCpuEvent is not a CPU event object of this device` |
| 4 | 用途判定拒绝 | `STATUS_INVALID_PARAMETER` | 见上表 |
| — | 通过 | `STATUS_SUCCESS` | — |

- 认对象持 `Dev->CpuEv.Lock`：在链上按指针找、核 `Magic`，再核对象的 `Device` 是 `hDevice` 认出的同一个 `RKG_DEVICE`。收下时把 `Usage[0]` 写进 `Kinds`、`Usage[1]` 写进 `GroupFilter`；拒绝时对象保持原值。
- 四个拒绝各经 `RkgCpuevNoteRefusal` 计数，同一原因只写一行 `W`，写出对象（能取到时）、字段与取值；收下写一行 `I`（对象、设备、`Kinds`、`GroupFilter`）。字段与日志行的对照见 [reference.md](reference.md)。
- 这类 Escape 不进本驱动的信封与码表，也不进 0xE01 的分码与按段计数；DDI 调用次数仍然计入（`ddi[]` 的 `ESCAPE` 一格加 1）。

## 置位路径

五个事件源各调一次 `RkgCpuEvPost`（`driver/cpuev.c`）：

| 事件源 | 位置与上下文 | 调用 |
|---|---|---|
| 组的 `CS_FATAL` 与 `CS_FAULT` | `driver/group.c` 的 `RkgCsProcessIrqLocked`（调度线程与 DDI 路径，`PASSIVE`、持 `Eng->SchedLock`）；被推迟处理的那一次不置位 | `RkgCpuEvPost(Eng->Dev, G->Vm->Process, RKG_CPUEV_KIND_GROUP_FAULT, G->Handle)` |
| 页错误 | `driver/vm.c` 的 `RkgVmFaultsTake`（`driver/group.c` 的 `RkgSchedHandleMmuFaults` 调；调度线程，`PASSIVE`、持 `Eng->AsLock`），每个出错的 AS 一次 | `RkgCpuEvPost(Dev, Vm->Process, RKG_CPUEV_KIND_PAGE_FAULT, 0)` |
| 引擎复位与判死 | `driver/reset.c`：`RkgResetRequest` 的判死分支（`Faulted` 0→1，≤ `DISPATCH`）与 `RkgResetSteps` 的入口（全部复位路径唯一的硬件步骤，`PASSIVE`） | `RkgCpuEvPost(Eng->Dev, NULL, RKG_CPUEV_KIND_RESET, 0)` |
| `CPUEV_FIRE` | `driver/escape.c` 的 `RkgEscCpuEvFire`（`PASSIVE`） | `RkgCpuEvPost(Req->Dev, Req->Device, RKG_CPUEV_KIND_DEBUG, 0)` |
| 显示口接上或拔掉 | `driver/dispout_hpd.c` 的 `RkgDispHpdChangePort0` 与 `RkgDispHpdChange`（热插拔线程，`PASSIVE`），在处置之前 | `RkgCpuEvPost(Dev, NULL, RKG_CPUEV_KIND_DISPLAY_CHANGE, 0)`（目标全部：IDD 的连接变化通知经这一路） |
| DP 显示器接上、拔掉，或换模式失败清连接态 | `driver/dispout_dptgt.c` 的 `RkgDispDpConnect`（写好 `Tgt[2].Connected` = 1 之后、上报子设备之前）、`RkgDispDpDisconnect`（原先接着时）与 `RkgDispDpSetModeLocked` 的失败处置（连接态由 1 清 0 时）。DP 在写好连接态之后发：IDD 收到通知立即读 0xE03，此时掩码已含 DP 的新状态 | 同上 |

- 组故障的目标是组的进程：`RkgCsProcessIrqLocked` 只有引擎与组、没有 `PRKG_DEVICE` 可用，因此按进程匹配，组号用 `G->Handle` 过滤。`CS_FATAL` 与 `CS_FAULT` 归同一个种类。
- 页错误的置位点放在 `vm.c` 的 `RkgVmFaultsTake`，不放在上报的 `RkgSchedReportFaults`：后者手里只有进程的 dxgk 句柄（`RKG_FAULT_INFO.hDxgkProcess`），与对象里存的 `RKG_PROCESS` 指针不是同一个值；`RkgVmFaultsTake` 在 `AsLock` 下同时有 VM 与进程。页错误的处置次序上移到 `group.c` 的 `RkgSchedHandleMmuFaults` 之后，置位点仍留在这个 `AsLock` 循环里，不随之上移。
- 引擎复位与判死都置位，各在 0→1 的跳变上置一次：判死在 `RkgResetRequest` 的 `Faulted` 0→1 分支（原因 1～6；WDDM 下驱动不自己复位、等 VidSch 的 TDR）；复位在 `RkgResetSteps` 的入口（MANUAL 经 `RkgResetRun`、整卡 TDR 的 `ResetFromTimeout`、硬件调度的引擎复位都调它；步骤失败也算一次复位，置位在参数校验之后）。排复位的 `ResetPending` 0→1 时机不置位，已判死或已复位中又来的请求不重复置位（两个入口都先判跳变）。判死之后又做复位时两次都置位（两次都会通知对象，同一轮里同一对象只置一次）。
- `RkgCpuEvPost` 可在 `DISPATCH` 及以下调、可持任何锁调：不取链的互斥量、不分配内存、不在锁内写日志，只把 `(种类, 目标, 组号)` 并进环。系统没有打开特性时没有对象可置位，直接返回；非复位的种类没有目标（例如组没有所属进程）时也直接返回，不当作"全部"。
- 环是 32 项（`RKG_CPUEV_RING_ITEM`，16 字节：种类、组号、目标指针），由自旋锁 `Dev->CpuEv.RingLock` 保护（叶子锁，持它时不写日志、不取别的锁）。新项由纯函数 `RkgCpuEvRingMerge` 并进环，次序：
  1. 环里已有一项覆盖新项（种类位含新项的种类、目标相同或是全部、组号相同或是任意组）：不入环。工作项按那一项置位时，新项会置位的对象一个不少。同一进程的页错误风暴、反复的引擎复位因此只占一格。
  2. 未满：追加。
  3. 满了：整个环收缩为一项——环里全部项与新项的种类位的并集、全部目标、任意组（`RKG_CPUEV_GROUP_ANY`，`0xFFFFFFFF`）。工作项一次取空整个环，环里的项此刻都还没有交给工作项；收缩因此要保住每一种已经到达的事件：并集保住种类，全部目标与任意组保住每一个对象，带组过滤的对象也在内。
- 收缩的代价是多报：工作项按收缩项置位的那一次，别的进程、别的组，以及带组过滤而原本收不到页错误与复位的对象也被叫醒。CPU 事件只负责叫醒，用户态醒来后自己取结果，多叫醒一次只多一次查询；少报则让等待的一方一直睡下去。收缩只在工作项来不及取环、积下 32 项互不覆盖的事件时发生。同一对象在一轮里仍只置位一次。
- 组号是 `0x1000` 加递增序号，取到 `0xFFFFFFFF` 要先建四十多亿个组；任意组的取值因此不会与真实组号冲突。
- 工作项在 `StartDevice` 分配（`IoSizeofWorkItem` + `IoInitializeWorkItem(本驱动的驱动对象, ...)`），由 `IoQueueWorkItemEx` 排到 `DelayedWorkQueue`。驱动对象是 `DriverEntry` 经 `RkgDispSetDriverObject` 登记的那一个，取用经 `RkgDispDriverObject`。理由：`IoObject` 必须是调用者自己的驱动对象或自己的设备对象，系统为排队与执行中的工作项在它上面保持一份引用；显示小端口拿不到 dxgkrnl 建的功能设备对象，能交出的自己的对象只有驱动对象，因此只能经 `IoQueueWorkItemEx` 绑定它（交给 `IoQueueWorkItem` 的工作项必须是设备对象）。ACPI 的物理设备对象不作 `IoObject`：它不是本驱动的对象，引用保住的是 ACPI。`DriverEntry` 无条件登记，没有登记时不分配工作项，事件只计数。同一时刻至多一个在排队或执行（`Dev->CpuEv.Queued`，与环同一把自旋锁）：`RkgCpuEvPost` 见到 `Queued` 为 1 时只把项并进环，不再排第二个。

工作项的一次执行（`PASSIVE`）：

1. 持 `RingLock` 取空环（拷进栈上的 32 项、清项数），放锁。
2. 持 `Dev->CpuEv.Lock` 遍历对象链；对每个对象按"种类位 → 目标 → 组号"匹配（纯函数 `RkgCpuEvObjectMatch`：先把事件的目标按种类换成对象的 `Process` 或 `Device` 指针，再交给 `RkgCpuEvMatch`），匹配上就调一次 `DxgkCbSignalEvent`，参数照 `DXGKARGCB_SIGNALEVENT`：`hDxgkProcess` = 0、`hEvent` = 对象的 `hDxgCpuEvent`、`CpuEventObject` = 1、`Reserved` = 0（2.7、2.9 的头把这一位整体叫 `Reserved`，位 0 就是同一个位）。每个对象在一次执行里最多置一次：对象链只扫描一遍，内层在命中第一个环项时就停止比较，多个环项命中同一个对象也只调一次；不靠对象上的标记位。
3. 放锁之后写失败行（对象、设备、进程、事件对象、状态码；这四个值在持锁时抄好，放锁之后不再解引用对象），同一状态码只写第一次；成功时 `Signals` 加一。
4. 环在这期间又有新项时回到第 1 步接着做，不再排新的工作项；环空时清 `Queued`、置空闲事件 `Idle` 并返回。

匹配规则（`RkgCpuEvObjectMatch`，种类位与组号的判定转给 `RkgCpuEvMatch`）：

| 次序 | 条件 | 结果 |
|---|---|---|
| 1 | 对象的 `Kinds` 与事件的种类位没有共同的位（含 `Kinds` 为 0 = 停用） | 不置位 |
| 2 | 事件带目标（不是"全部"）而对象的 `Process`（组故障、页错误）或 `Device`（`CPUEV_FIRE`）不是那个指针 | 不置位 |
| 3 | `GroupFilter` 不为 0、事件的组号不是任意组且不等于它 | 不置位 |
| — | 其余 | 置位 |

- 事件的组号按种类写：组故障写 `G->Handle`，页错误、引擎复位、`CPUEV_FIRE` 写 0。`GroupFilter` 非 0 的对象只收同号组的事件；其余种类的组号是 0，对不上，不置位。环满收缩成的那一项例外：种类是几位的并集、目标是全部、组号是任意组，组过滤放过它。

IRQL：`RkgCpuEvPost` 的自旋锁可在 `DISPATCH` 取；`DxgkCbSignalEvent` 的头文件注记是 `PASSIVE_LEVEL` [SDK: shared/d3dkmddi.h:9801-9803]，`CpuEventObject` = 1 时它直接 `KeSetEvent`、不查 IRQL（见 [platform.md](platform.md)），本驱动仍只在工作项里、`PASSIVE`、持链的互斥量时调。

## 并发与锁

- `Dev->CpuEv.Lock` 是叶子锁：持它时不拿别的锁、不写日志、不等待。链的插入、摘除、遍历都在它下面（工作项遍历时就在它下面调 `DxgkCbSignalEvent`，失败行放锁之后写）。
- `Dev->CpuEv.RingLock` 是另一把叶子锁（`KSPIN_LOCK`）：护待报环、`RingCount`、`Queued`、`Stopping`、`StopPosts` 与 `NoWorkCount`。事件源可在 `DISPATCH` 与持任何锁时取它；持它时不写日志、不取别的锁。
- 建与拆都在 PASSIVE（两个 DDI 的 IRQL 注记为 `PASSIVE_LEVEL` [SDK: shared/d3dkmddi.h:976-994]），互斥量用 `KGUARDED_MUTEX`（`APC_LEVEL`），与共享后备存储的链一致。工作项也在 PASSIVE 取这把互斥量：销毁返回之后，工作项看不到那个对象。
- 对象分配与释放都在锁外：分配失败时不挂链，不会留下半截状态。
- `StopDevice` 先置 `Stopping`、等工作项返回（不持 `Dev->CpuEv.Lock`），之后才数链上的对象。

## 停止设备

- `StopDevice` 先调 `RkgCpuevStopDev`：置 `Stopping` = 1（之后 `RkgCpuEvPost` 只计 `StopPosts`、不排队），不设超时地等空闲事件 `Idle`（置位 = 没有工作项在排队或执行），再 `IoUninitializeWorkItem` 并释放工作项。环里剩下的项丢弃。等待不持 `Dev->CpuEv.Lock`（工作项要取它）。等到 `Idle` 即可释放，不必等例程返回：系统在调例程之前已把工作项出队，例程里也可以反初始化并释放它（说明页原文见 [platform.md](platform.md) 的"工作项"一节）。例程置 `Idle`、放 `RingLock` 之后不再碰工作项与 `GPU_DEVICE`，之后返回的几条指令在本驱动映像里，由工作项绑定的驱动对象引用保住。
- 之后数一遍链上的对象。非 0 写一行 `I`：`cpu event: <n> objects still registered at stop device (the OS destroys them afterwards)`，不释放。拒绝计数、停止中到达的置位次数也在 `RkgCpuevStopDev` 里写出。
- `RemoveDevice` 作为最后的处理也调 `RkgCpuevStopDev`（正常路径上是空操作）：没有经过 `StopDevice` 时也要等工作项返回，之后才能释放 `GPU_DEVICE`。
- 说明页写系统保证在适配器停止时调 `DestroyCpuEvent`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_destroycpuevent.md:67]，反汇编也列出 `ADAPTER_RENDER::Stop` 作为它的调用者之一（见 [platform.md](platform.md)）。系统调 `StopDevice` 与销毁同步对象谁先谁后没有查到，这一行按"可能还有对象"处理：不释放、只计数。若上板日志显示这一行从不出现，再改为 `W` 与"不应出现"的说明。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 参数判定做成纯函数 `RkgCpuevCreateVerdict` | 判定与主机单测编同一份，Flags × 设备 × 事件逐格核对 | 在 DDI 里写一串 `if` | 本模块 `KMD-UAPI-CPUEV` 组 |
| 对象不加设备引用 | 对象可能比设备活得久；系统保证代为销毁 | 建对象时引用设备、销毁时放引用 | [platform.md](platform.md) 的说明页原文 |
| 销毁按链成员认句柄，不看 `Magic` 一项 | 挡掉别的适配器的指针与已释放的指针，不会摘错链 | 只核 `Magic` 就摘链 | 本文件"销毁" |
| 已实现的两个槽位不看开关恒挂 | 真实现的 DDI 不应受记录桩开关控制；`H37` 按级别核对 | 与其余槽位一样受 `NewDdiStubs` 控制 | 接口升级模块的 `reference.md` |
| 停止设备只计数、不释放 | 系统随后代为销毁；驱动释放会留下悬空句柄 | 在 `StopDevice` 里遍历并释放对象 | [platform.md](platform.md) |
| 已知 Escape 类型 2 在信封校验之前分流 | 私有数据不是本驱动的信封，进不了码表；安全虚拟机发来的类型 2 也经过这里 | 交给 5g 的安全虚拟机分类（它返回不支持） | `driver/escape.c` 的 5h 一节；[platform.md](platform.md) |
| 置位经 32 项待报环 + 一个预分配工作项 | 事件源可在 `DISPATCH` 与持锁时调，不分配、不取链的锁；销毁与置位用同一把互斥量互斥 | 事件源直接遍历链并调 `DxgkCbSignalEvent` | 本文件"置位路径" |
| 工作项以本驱动的驱动对象作 `IoObject` | 系统为排队与执行中的工作项引用 `IoObject`，驱动对象的引用保住本驱动映像；小端口拿不到自己的设备对象 | 以 ACPI 的物理设备对象作 `IoObject`（引用保住的是 ACPI） | [platform.md](platform.md) 的"工作项"一节 |
| 环满时收缩为 {种类并集, 全部目标, 任意组}，入环前先去掉已被覆盖的项 | 收缩时环里的项都未交给工作项，收缩只能多报、不能丢事件；多报只多一次用户态查询，少报会让等待的一方一直睡 | 收缩为 {新项的种类, 全部目标, 组号 0}（丢掉环里别的种类，组过滤的对象收不到） | 本文件"置位路径" |
| 页错误的置位点放在 `RkgVmFaultsTake` | 那里同时有 VM 与进程指针；上报函数只有进程的 dxgk 句柄 | 在 `RkgSchedReportFaults` 里按句柄反查进程 | `driver/vm.c`、`driver/submit.c` |

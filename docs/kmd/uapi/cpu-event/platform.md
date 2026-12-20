# 内核态 CPU 事件的系统行为

本文件写 Windows 一侧对本模块的核对与调用条件：什么时候调 `CreateCpuEvent`、传什么、驱动返回失败时系统如何处理、`DestroyCpuEvent` 的调用点与锁。取自 26100 的 dxgkrnl 反汇编与 triage 串、说明页原文、WDK 头文件，每条注明来源。驱动侧的判定与流程见 [design.md](design.md)。

## 特性开关

- 3 号 `KMD_SIGNAL_CPU_EVENT` 在 26100 的内部支持判定里不改写，描述表的取值是 `min 1, max 1`、系统支持 = 1、默认启用 = 1，没有静态依赖。能否打开取决于驱动是否报支持（`SupportedByDriver` = 1、`SupportedOnCurrentConfig` = 1），版本区间含 1，不是实验特性。（反汇编查明）
- dxgkrnl 调 `CreateCpuEvent` 之前不核 3 号是否打开，唯一的门槛是初始化表里那个槽位非空。"先查询系统、打开才挂接"的次序要驱动自己守：`StartDevice` 查询一次，结果存 `Dev->CpuEv.OsEnabled`，为 0 时两个 DDI 都回 `STATUS_NOT_SUPPORTED` 并写原因。（反汇编查明）
- 3 号在特性表里必须恒报支持（版本 1～1），否则系统不为它查询驱动。特性表本身归接口升级模块。

## 建对象

- 用户态建同步对象时，`CreateSynchronizationObjectInternal` 在 `Flags` 位 8（`SignalByKmd`）为 1 时要求 `Type` = 4（`D3DDDI_CPU_NOTIFICATION`），并且 `Shared`（位 0）与 `CrossAdapter`（位 2）都为 0，否则回 `STATUS_INVALID_PARAMETER`（triage 原文 "SignalByKmd can only be set for D3DDDI_CPU_NOTIFICATION objects"、"SignalByKmd cannot be used with CrossAdapter or Shared"）。（反汇编查明）
- `DXGADAPTERSYNCOBJECT::InitializeAdapterObject` 在"标志位 8 为 1 且 `DXGDEVICE` 非空"时才调驱动。参数：

| 字段 | 系统的取值 |
|---|---|
| `hKmdDevice` | 设备对象里存的驱动设备句柄，即 `CreateDevice` 写回的那个 |
| `hDxgCpuEvent` | 系统新分配的 0x28 字节对象（`DXG_SIGNAL_GUEST_CPU_EVENT`）的指针 |
| `Flags.Value` | 0（头文件里这个结构只有保留位 [SDK: shared/d3dkmddi.h:948-958]） |
| `hKmdCpuEvent` | 驱动写回；成功时系统存进那个对象 |

- `hDevice` 为空时整段跳过，不调驱动，建对象照样成功。对象标志位 4 为 1 时也不调驱动；这一位的含义没有核实。（反汇编查明；位 4 与静默成功两点的把握为中）
- 槽位为空时包装函数直接回 `STATUS_NOT_SUPPORTED`（`0xC00000BB`），不调驱动。槽非空时先 `AcquireDdiSync(1)`，调用驱动前后各取一次 `KeGetCurrentIrql`，不一致时记日志。（反汇编查明）

## 驱动返回失败

- 驱动回负值时返回码原样上传，建对象失败，用户态获得这个码。驱动没有写回 `hKmdCpuEvent`，系统清理时不再调 `DestroyCpuEvent`。（反汇编查明）
- 因此 `DestroyCpuEvent` 只会见到 `CreateCpuEvent` 成功返回的对象指针。

## 已知 Escape 类型 2

- 系统只核 `PrivateDriverDataSize` 不小于 `0x30`（下限）：`DxgkEscape` 在 `Type` = 0、`Flags` 位 6（`DriverKnownEscape`）为 1、适配器非空时把内核里的私有数据副本交给 `DxgkpDriverKnownEscape`，后者先核大小，私有数据小于 4 字节或小于 `0x30` 字节时回 `STATUS_INVALID_PARAMETER`，不要求正好 48 字节。说明页写系统交给驱动时 `PrivateDriverDataSize` 是 `sizeof(D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE)` [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/signaling-cpu-event-from-kmd.md:81-83]，那是用户态该传的值；系统一侧的核对只有下限。（反汇编查明）
- 系统把 `CreateCpuEvent` 时驱动写回的 `hKmdCpuEvent` 填进私有数据 +8 再转给驱动：系统要求输入的 `hKmdCpuEvent` 为 0、`hSyncObject` 是本进程里类型 4 带 `SignalByKmd` 的同步对象，然后取该同步对象（`DXGADAPTERSYNCOBJECT`）建对象时存下的值，写进私有数据的 +8。这一段是宿主路径（适配器对象上的来宾标志为 0）的核对；来宾一侧只把 `hSyncObject` 换成宿主句柄，其余没有核到。（反汇编查明）结构说明页写这个字段是"Handle that KMD returned from DXGKDDI_CREATECPUEVENT" [参考: ext-src/ms-ddi-kmd-diag-wddm3/d3dukmdt/ns-d3dukmdt-d3dddi_driverescape_cpueventusage.md:58-60]；说明页的 Escape 一节只列了系统传入的三项（`hDevice`、私有数据指针、`PrivateDriverDataSize`），没写这个字段由谁填 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/signaling-cpu-event-from-kmd.md:79-83]。

## 销毁

- `DestroyCpuEvent` 只有 `DXGADAPTERSYNCOBJECT::Stop` 一个调用点，只在 `hKmdCpuEvent` 非 0 时调；调完系统释放那块 0x28 字节对象，`hEvent` 随之失效。（反汇编查明）
- `Stop` 的调用者给出四条路径：用户销毁同步对象、进程退出、设备销毁时代为销毁、适配器停止（`ADAPTER_RENDER::Stop`，由 `DXGADAPTER::Stop` 调用）。（反汇编查明）
- 用户销毁这一路持全局同步对象锁（`ERESOURCE` 独占）后调 `Destroy`，DDI 包装函数自己再取 `AcquireDdiSync(1)`，在 PASSIVE 调用驱动。适配器停止这一路持什么锁没有追。（反汇编查明；适配器停止一路的锁未查）
- 与驱动侧的关系：`DestroyCpuEvent` 可能在持有系统全局同步对象锁时被调，而驱动这一侧只取自己的 `Dev->CpuEv.Lock`，不回调系统。置位一侧（`DxgkCbSignalEvent` 的 `CpuEventObject` 分支）在系统里直接 `KeSetEvent`，不取这把全局锁，两把锁不构成环。

## 说明页原文

- 建对象：**"KMD CPU event sync objects are linked with a device object (hKmdDevice). When a device object is destroyed, Dxgkrnl will destroy all associated KMD CPU event sync objects by calling DXGKDDI_DESTROYCPUEVENT."** [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_createcpuevent.md:65]
- 寿命：**"The CPU event object lifetime does not depend on KMD's device lifetime; that is, the object could be destroyed after the device is destroyed. hKmdDevice is passed so the driver can associate the KMD process objects ... with the CPU event object."** [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_createcpuevent.md:69]
- 销毁：**"The Dxgkrnl CPU event object cannot be used after this DDI is called. The driver must synchronize destruction with all calls to DXGKCB_SIGNALEVENT."** [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_destroycpuevent.md:65]
- 销毁的到达路径：**"It is guaranteed that the OS will call this DDI to destroy KMD sync objects. Objects could be destroyed when a user-mode client destroys a sync object, when a process terminates, or when the adapter is stopped."** [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_destroycpuevent.md:67]
- 两个 DDI 的 IRQL 注记都是 `PASSIVE_LEVEL` [SDK: shared/d3dkmddi.h:976-994]。

## 工作项

驱动为待报环预分配一个系统工作项：`IoInitializeWorkItem` 初始化、`IoQueueWorkItemEx` 排到 `DelayedWorkQueue`。系统在这个工作项关联的对象（`IoObject`）上保持引用，这条引用决定工作项在排队与执行期间谁的驱动映像不能卸载。

- `IoObject` 的要求：**"Pointer to the caller's driver object or to one of the caller's device objects. If the caller will later pass the work item to IoQueueWorkItem, IoObject must point to a device object."** [参考: ext-src/ms-ddi-wdm-workitem/nf-wdm-ioinitializeworkitem.md:55]。交给 `IoQueueWorkItemEx` 的工作项因此可以绑驱动对象：两个例程的差别只在回调的类型 [参考: ext-src/ms-ddi-wdm-workitem/nf-wdm-ioqueueworkitemex.md:74]。
- 引用加在哪个对象上：**"If the driver called IoQueueWorkItem, it must ensure that the work item has completed. IoQueueWorkItem takes out a reference on the associated device object; the driver cannot be unloaded if any such references remain."** [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/releasing-driver-allocated-resources.md:23]。关联的对象就是 `IoObject`，引用阻止的是该对象所属驱动的卸载。说明页仅写设备对象，而 `IoObject` 也接受驱动对象，引用按同一个规则加在 `IoObject` 上 [推断]。
- 释放不必等例程返回：**"Only uninitialize a work item that is not currently queued. The system dequeues a work item before it runs the work item's callback routine, so IoUninitializeWorkItem can be called from within the WorkItem or WorkItemEx routine for the work item."** [参考: ext-src/ms-ddi-wdm-workitem/nf-wdm-iouninitializeworkitem.md:59]。`IoFreeWorkItem` 写同一句 [参考: ext-src/ms-ddi-wdm-workitem/nf-wdm-iofreeworkitem.md:59]，概念页同样 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/system-worker-threads.md:35]。系统调例程之后不再访问这块 `IO_WORKITEM`：若系统在例程返回之后还访问它，例程里释放就是释放后使用 [推断]。
- 本驱动的做法：`StartDevice` 取 `DriverEntry` 登记的本驱动对象作 `IoObject`（`RkgDispDriverObject`）。显示小端口拿不到 dxgkrnl 建的功能设备对象，能交出的自己的对象只有驱动对象。`StopDevice` 等到空闲事件之后再反初始化并释放工作项：例程置空闲、放自旋锁之后不再访问工作项与驱动上下文，返回之前的几条指令仍在已加载的驱动映像里，由工作项绑定的驱动对象引用保住（见 [design.md](design.md) 的"停止设备"）。没有登记驱动对象时不分配工作项，事件只计数，停止设备的计数行写出次数。

## 置位一侧的现有事实

本模块已置位，下面两条是置位一侧必须满足的约束。

- `DxgkCbSignalEvent` 的 `Flags` 不小于 2（`Reserved` 非 0）时回 `STATUS_INVALID_PARAMETER`；`CpuEventObject` = 1 时不核 `hEvent`、不查 IRQL，直接把 `hEvent` 当对象解引用并 `KeSetEvent`，可以在 `DISPATCH` 调用。（反汇编查明）
- 对象销毁之后再用 `hEvent` 属于释放后引用，系统会访问已释放的内存。说明页要求"No use after this DDI"[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_destroycpuevent.md:65]。

## 与代码事实不一致或未查明的地方

- "对象可能在设备销毁之后销毁"与"适配器停止时销毁全部对象"两条并存，而系统调 `StopDevice` 与销毁同步对象谁先谁后没有查到。驱动这一侧按"可能还有对象"处理：`StopDevice` 只数一遍并写一行 `I`，不释放（见 [design.md](design.md)）。
- 适配器停止路径持什么锁没有查；本版驱动只在自己的叶子锁下访问链，没有被回调，锁序上没有新风险。

## 要上板才能定的项

1. 3.0 与 3.2 档各运行一次 `kmtprobe features`，记 3 号一行（驱动报支持之后预计 `Enabled` = 1、`Version` = 1）。
2. 用 D3D 程序建一个带 `SignalByKmd` 的同步对象，`gpudiag log -All` 里应出现 `ddi: CreateCpuEvent object ...`；销毁或退出后应出现 `ddi: DestroyCpuEvent object ...`。
3. 记 `stop device` 之前有没有 `cpu event: <n> objects still registered at stop device ...` 那一行：从不出现说明系统在适配器停止之前已把对象全部销毁，这一行可以改为 `W` 并写明"不应出现"。

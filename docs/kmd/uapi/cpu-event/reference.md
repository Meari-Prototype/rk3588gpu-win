# 已知 Escape `CPUEVENTUSAGE` 与 `CPUEV_FIRE` 的接口

- 文档号：`KMD-UAPI-CPUEV`。

本文件写两个码的输入、结构布局、判定与回码、日志行：已知 Escape `D3DDDI_DRIVERESCAPETYPE_CPUEVENTUSAGE`（类型 2，告诉驱动对象的用途）与诊断 Escape `CPUEV_FIRE`（0x817，让驱动对调用者的设备置位一次调试用的 CPU 事件）。判定次序的理由与对象、置位一侧的流程见 [design.md](design.md)，系统侧的调用条件见 [platform.md](platform.md)。

## 调用方式

用户态先用带 `SignalByKmd` 的 `D3DDDI_CPU_NOTIFICATION` 同步对象建出 KMD CPU 事件对象，再发一个已知 Escape 告诉驱动这个对象的用途。系统说明页的写法：

- `D3DKMTEscape` 的 `Type` = `D3DKMT_ESCAPE_DRIVERPRIVATE`，`Flags.DriverKnownEscape` = 1。
- `Flags.NoAdapterSynchronization` 可以置 1（说明页的示例就置 1，用来避免把设备从 D3 唤醒）；本模块在适配器同步之前处理这个 Escape，不看这一位。
- `pPrivateDriverData` 指向一个 `D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE`，`PrivateDriverDataSize` 等于结构大小。说明页写系统交给驱动时 `PrivateDriverDataSize` 就是 `sizeof(D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE)` [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/signaling-cpu-event-from-kmd.md:81-83]。
- 系统的分工：`hDevice` 是建同步对象时用的那个设备 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/signaling-cpu-event-from-kmd.md:81]；`hKmdCpuEvent` 由系统填入建对象时驱动写回的对象指针（平台核对的结果见 [platform.md](platform.md) 的"建对象"一节：成功时系统把驱动写回的值存进对象，本模块以这一点为前提）。用户态只填 `EscapeType`、`hSyncObject` 与 `Usage[]`。

本驱动不把这类 Escape 当信封（私有数据里没有 `rkgpu_esc_hdr`）：它不进码表、不查 ABI，也不进 0xE01 的分码与按段计数（`EscapeBySeg`）；DDI 调用次数仍然计入（`ddi[]` 的 `ESCAPE` 一格加 1），这个计数在分路之前。安全虚拟机发来的这个 Escape 同样交给宿主驱动：说明页写"Known escapes are sent to the host even from secure virtual machines" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/signaling-cpu-event-from-kmd.md:58]。

## 结构

`D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE` 是 48 字节 [SDK: shared/d3dukmdt.h:662-668]：

| 偏移 | 字段 | 宽度 | 谁填 | 驱动怎么用 |
|---|---|---|---|---|
| 0 | `EscapeType` | 4 | 用户态，值 `D3DDDI_DRIVERESCAPETYPE_CPUEVENTUSAGE`（2） | 分流：`Flags.DriverKnownEscape` = 1 且为 2 才进本模块 |
| 4 | `hSyncObject` | 4 | 用户态，本进程里带 `SignalByKmd` 的同步对象 | 不看 |
| 8 | `hKmdCpuEvent` | 8 | 系统，建对象时驱动写回的对象指针 | 在适配器链上认对象 |
| 16 | `Usage[8]` | 32 | 用户态 | `[0]` 种类位集、`[1]` 组过滤、`[2]`～`[7]` 必须为 0 |

- `D3DKMT_ALIGN64` 让 `hKmdCpuEvent` 在 32 位与 64 位进程下都落在偏移 8 [SDK: shared/d3dukmdt.h:178-186]。`driver/cpuev.h` 的 `RKG_CPUEV_USAGE_ESCAPE` 按这个版面定义，静态断言核 `sizeof` = 48、`hKmdCpuEvent` 偏移 8、`Usage` 偏移 16。
- 3.0 起的档上 `driver/cpuev.c` 用编译期断言把 `RKG_CPUEV_USAGE_ESCAPE` 与 SDK 的结构逐项核对（总长、两个偏移）。2.7 与 2.9 档的头文件没有这个结构，靠本头自己的断言。
- 系统只核私有数据不小于 `0x30`（只核下限，见 [platform.md](platform.md)）；驱动按设计取"等于 48"。多出的字节没有定义，少于此数读不全 `Usage`。

## 用途码

`Usage[0]` 是事件种类的位集，常量在 `driver/rk3588gpu_wddm.h`（用户态与内核同源）：

| 位 | 常量 | 值 | 含义 |
|---|---|---|---|
| 0 | `RKG_CPUEV_KIND_GROUP_FAULT` | `0x1` | 本设备的组出现 `CS_FATAL` 或 `CS_FAULT`，按 `GroupFilter` 过滤 |
| 1 | `RKG_CPUEV_KIND_PAGE_FAULT` | `0x2` | 页错误 |
| 2 | `RKG_CPUEV_KIND_RESET` | `0x4` | 引擎复位 |
| 3 | `RKG_CPUEV_KIND_DEBUG` | `0x8` | `CPUEV_FIRE`（调试用途） |
| 4 | `RKG_CPUEV_KIND_DISPLAY_CHANGE` | `0x10` | 显示口接上或拔掉（HDMI 由热插拔线程在处置之前置位，DP 在写好目标 2 的连接态之后置位；不看目标，适配器上的全部对象） |
| 其余 | 保留 | — | 必须为 0 |

- `RKG_CPUEV_KIND_ALL` = `0x1F` 是五位种类位的合集；`Usage[0]` 里 `& ~RKG_CPUEV_KIND_ALL` 非 0 即含保留位。
- `Usage[1]` 是组号过滤，0 表示本设备的全部组。`Usage[2]`～`Usage[7]` 保留给后续版本，必须为 0。
- `Usage[0]` 为 0 表示停用这个对象（不置位），判定接受这个值。说明页的示例只置 `Usage[0]` = 1 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/signaling-cpu-event-from-kmd.md:66]。

## 判定与回码

| 次序 | 条件 | 返回 | 原因码（日志里的名称） |
|---|---|---|---|
| 1 | `PrivateDriverDataSize` 不等于 48 | `STATUS_INVALID_PARAMETER` | `PrivateDriverDataSize is not sizeof(D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE)` |
| 2 | `hDevice` 不是本适配器的设备 | `STATUS_INVALID_PARAMETER` | `hDevice is not a device of this adapter` |
| 3 | `hKmdCpuEvent` 不在适配器链上，或对象的设备与 `hDevice` 不同 | `STATUS_INVALID_PARAMETER` | `hKmdCpuEvent is not a CPU event object of this device` |
| 4 | `Usage[0]` 含保留位 | `STATUS_INVALID_PARAMETER` | `Usage[0] has reserved kind bits set` |
| 5 | `Usage[2]`～`Usage[7]` 不全为 0 | `STATUS_INVALID_PARAMETER` | `Usage[2] to Usage[7] are not all 0` |
| — | 通过 | `STATUS_SUCCESS` | — |

- 认对象持 `Dev->CpuEv.Lock`：在链上按指针找、核 `Magic`，再核对象的 `Device` 是 `hDevice` 识别出的那个 `RKG_DEVICE`。收下时 `Usage[0]` 进 `Kinds`、`Usage[1]` 进 `GroupFilter`；`Kinds` 用 `InterlockedExchange` 写。判定不通过时对象保持原值。
- 长度判定在前：长度不对时读不到完整的 `Usage`，拒绝行只写长度、要求的长度与 `hDevice`。
- 用途判定在对象与设备之后：句柄识别不出时先报句柄，不报用途。
- 每个拒绝原因各有一个计数（`RKG_CPUEV_DEV.Refused`），同一原因只写一行 `W`，之后只计数。拒绝行写出能取到的对象、字段与取值。

## CPUEV_FIRE（0x817）

调试用的诊断 Escape：对调用者的设备置位一次 `RKG_CPUEV_KIND_DEBUG` 事件，用来在没有真实事件源时核对置位路径。它是本驱动的诊断码（管理级 + Level 2，`RKGPU_ESCF_DIAG2`，属性与 0x815、0x816 相同），走普通信封（私有数据是 `rkgpu_esc_hdr`），分发点是 `driver/escape.c` 的 `RkgEscCpuEvFire`。

| 偏移 | 字段 | 宽度 | 谁填 | 驱动怎么用 |
|---|---|---|---|---|
| 32 | `Kind` | 4 | 用户态 | 只接受 `RKG_CPUEV_KIND_DEBUG`（0x8）；0 与其余种类都拒绝 |
| 36 | `Reserved` | 4 | 用户态，必须为 0 | 非 0 拒绝 |
| 32 | `Matched`（出参） | 4 | 驱动 | 恒写 0 |

- 入参 8 字节 `rkgpu_esc_cpuev_fire_in`、最小出参 4 字节 `rkgpu_esc_cpuev_fire_out`（`driver/rk3588gpu_wddm.h` §4，`sizeof` 有静态断言）。
- 判定次序：`hDevice` 识别不出（分发层已要求，这里是防御）→ `Kind` 不是 `DEBUG` → `Reserved` 非 0 → 其余接受。拒绝回 `STATUS_INVALID_PARAMETER`，原因行写出 `Kind`、`Reserved` 与 `hDevice`。
- 接受时只调一次 `RkgCpuEvPost(Dev, 设备, RKG_CPUEV_KIND_DEBUG, 0)`：事件进 32 项的待报环，预分配的工作项随后在 `PASSIVE` 置位。置位不在本次调用里完成，`Matched` 因此恒为 0——它不是"匹配到几个对象"的统计，调用方以自己等的事件是否被置位为准。
- 系统没有打开 `KMD_SIGNAL_CPU_EVENT`（`CpuEv.OsEnabled` 为 0）时没有对象可置位：信封仍成功，`Matched` = 0，事件不会被置位。
- 工具：用户态发送方是 `tools/kmtprobe.c` 的 `cpuevent` 子命令——只发 `Kind` = `RKG_CPUEV_KIND_DEBUG`、`Reserved` = 0，经 `D3DKMTEscape` 带 `hDevice`（管理级码由分发层核设备与管理员位）。它先建带 `SignalByKmd` 的 CPU 通知同步对象、发已知 Escape `CPUEVENTUSAGE` 报用途，再发这个码，之后以自己等的事件是否被置位一次为准。`tools/gpudiag.ps1` 的码表里有这一行（大小与属性供自检），`tools/kmtprobe.c` 的码表由共享头的 `RKGPU_ESC_ATTR_LIST` 生成。

## 日志行

| 情形 | 级别 | 内容 |
|---|---|---|
| 收下 | `I` | `escape: CPUEVENTUSAGE object <对象> (device <设备>, kinds 0x<Usage[0]>, group filter <Usage[1]>)` |
| 长度不对 | `W` | `escape: CPUEVENTUSAGE size <长度> (need 48), hDevice <句柄> -> STATUS_INVALID_PARAMETER (<原因>)` |
| 设备不对 | `W` | `escape: CPUEVENTUSAGE hDevice <句柄>, hKmdCpuEvent 0x<指针> -> STATUS_INVALID_PARAMETER (<原因>)` |
| 对象不对 | `W` | `escape: CPUEVENTUSAGE hKmdCpuEvent 0x<指针> (object device <设备>, hDevice <句柄>, on adapter list <0/1>) -> STATUS_INVALID_PARAMETER (<原因>)` |
| 保留位 | `W` | `escape: CPUEVENTUSAGE object <对象>, Usage[0] 0x<取值> (defined kinds 0x1f) -> STATUS_INVALID_PARAMETER (<原因>)` |
| 保留区 | `W` | `escape: CPUEVENTUSAGE object <对象>, Usage[2..7] <六个取值> -> STATUS_INVALID_PARAMETER (<原因>)` |
| `CPUEV_FIRE` 的参数不对 | `W` | `escape CPUEV_FIRE (0x817) refused at handler: hDevice <句柄> …` / `rkgpu_esc_cpuev_fire_in.Kind 0x<取值> …` / `.Reserved 0x<取值> …` |
| 置位失败 | `W` | `cpu event: object <对象> (device <设备>, process <进程>, dxg event <事件对象>): DxgkCbSignalEvent -> 0x<状态>; …` |
| 置位失败的状态码太多 | `W` | `cpu event: more than 8 distinct DxgkCbSignalEvent failure statuses (first extra 0x<状态>); …` |
| 停止设备时丢掉待报项 | `I` | `cpu event: stop device dropped <n> pending event(s); <n> post(s) arrived while stopping and <n> post(s) arrived without a work item, all only counted` |
| 停止设备时的拒绝计数 | `I` | `cpu event: refusal <原因>: <n> time(s)`（每个非零的拒绝原因一行） |
| 没有登记驱动对象，不分配工作项 | `W` | `cpu event: no driver object registered by DriverEntry (RkgDispDriverObject() = NULL): no work item, events are counted and dropped until the next start device` |
| 工作项分配失败 | `W` | `cpu event: cannot allocate the <n>-byte work item: events are counted and dropped until the next start device` |

- 四行拒绝的末尾都带 `later refusals of this reason are only counted`，表示同一种原因只在第一次写全行。
- 置位失败的行带 `later failures with this status are only counted`：同一状态码只写第一次，之后只计数（表在 `RKG_CPUEV_DEV`，工作项是唯一的写者）。

## 发送方与上板核对

这两个码的用户态发送方都是 `tools/kmtprobe.c` 的 `cpuevent` 子命令：它建一个自动复位的 Win32 事件与带 `SignalByKmd` 的 `D3DDDI_CPU_NOTIFICATION` 同步对象，用已知 Escape `CPUEVENTUSAGE` 把用途上报给驱动，再发一次 `CPUEV_FIRE` 让驱动置位一次。私有的 Mesa 与 D3D 用户态驱动都不发这两个码（全文搜不到 `D3DDDI_DRIVERESCAPETYPE_CPUEVENTUSAGE` 的发送方），板外没有其他消费者。上板时核对三件事：收下 `CPUEVENTUSAGE` 的那一行 `I` 出现；`hKmdCpuEvent` 是系统填入的对象指针（零值时对象识别不出，拒绝行会写出 `on adapter list 0`）；`CPUEV_FIRE` 之后事件被置位一次、`Signals` 加一（`DestroyCpuEvent` 那一行写出累计次数）。

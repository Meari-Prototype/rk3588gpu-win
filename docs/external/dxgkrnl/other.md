# 其它

- 文档号：`EXT-DXG-OTHER`。

本文件写不属于上面几类的系统规则：可选 DDI 与缺省桩、诊断与性能数据、进程与上下文拆除、适配器枚举、Escape、ACPI 方法求值。TDR 的规则见 [TDR 与引擎复位](tdr.md)。每条写条件、系统的行为、对驱动的要求和依据。缺省桩与诊断两节的事实除标注外来自 dxgkrnl 的反汇编，句中写明函数名；映像版本见 [README](README.md#映像版本)。

## 哪些 DDI 可以不实现

| 功能组 | DDI | 要求 | 依据 |
|---|---|---|---|
| 硬件光标 | `SetPointerPosition`、`SetPointerShape` | 可选 | 开发板实测 |
| 多平面叠加 | `CheckMultiPlaneOverlaySupport`、`SetVidPnSourceAddressWithMultiPlaneOverlay` 及其第 3 版 `…Overlay3` 等 | 名义可选；但系统有两条路不查能力位就调设扫描地址：dwm 退出与改拓扑用第 1 版（不挂蓝屏 `0xD1`），销毁平面上的分配用第 3 版（不挂蓝屏 `0x3B`）。两版都要挂，见 [flip-vsync.md](flip-vsync.md#关平面翻页) | 开发板实测 |
| 颜色与 HDR | `SetTargetGamma`、颜色空间相关 DDI | 可选。启动路径的检查不经过这几个 DDI | `—` |
| 诊断报告 | `ControlDiagnosticReporting`、`QueryDiagnosticTypesSupport` | 可选 | `[SDK: dispmprt.h:2948-2963]` |

- 可选的意思是系统不会因为没挂而拒绝启动。板上本驱动未实现 `SetPointerPosition`（日志只有占位行）时，适配器正常启动与运行。挂上之后返回失败，有的路径会把失败传回调用方，见下文的缺省桩表。

## 缺省桩与容忍性

系统为没挂的显示 DDI 准备了一组缺省桩。下表取自 dxgkrnl 的反汇编，函数名见表中：

| 桩 | 缺省的返回 | 系统在哪调 | 失败是否容忍 |
|---|---|---|---|
| `UpdateMonitorLinkInfo` | `0xC00000BB` | 启动时建监视器对象 | 不容忍。见 [adapter-startup.md](adapter-startup.md#建显示器对象要求%20UpdateMonitorLinkInfo) |
| `RecommendMonitorModes` | `STATUS_SUCCESS` | 启动时查推荐模式 | `—` |
| `ControlModeBehavior` | `0xC00000BB` | 启动时 `DXGADAPTER::Initialize`；翻页历史回调 `LogActivePathPresentHistoryCallback` | 容忍。前者返回 void，后者失败即跳过。本驱动已挂这一项，缺省桩不再被调（见下面两条） |
| `ControlDiagnosticReporting` | `0xC00000BB` | 启动时 `InitializeDriverDiagnosticReporting`；运行期 `UpdateDiagnosticReporting` 识别出缺省桩就不调（见"诊断与性能数据"） | 启动容忍；运行期不调，没有副作用 |
| `QueryDiagnosticTypesSupport` | `STATUS_SUCCESS` | 诊断上报初始化 | 缺省就成功，无影响 |
| `SetDisplayPrivateDriverFormat` | `0xC00000BB` | 未查到调用方。整个映像里没有引用这个桩的代码或表项 | 未查到。槽位只在挂接了函数时才会被调 `[推断]` |
| `SetTargetGamma` | `0xC00000BB` | VidPn 提交路径不调它；只有显式请求 gamma 时才调 | 显式请求把失败原样返回。见 [vidpn-modes.md](vidpn-modes.md) |
| `SetTargetContentType` | `0xC00000BB` | 视频参数：`DxgkHandleVideoParameters` → `DmmUpdateContentOnAllClientVidPnPathsFromSource` | 失败原样返回给发起视频参数请求的调用方 |
| `SetTargetAnalogCopyProtection` | `0xC00000BB` | OPM：`ADAPTER_DISPLAY::SetCopyProtection` → `DmmUpdateCopyProtectionOnAllClientVidPnPathsFromSource` | 失败原样返回给发起 OPM 请求的调用方 |

- 本驱动已挂 `ControlModeBehavior`，系统改调驱动挂的函数，缺省桩不再被调。
- `ControlDiagnosticReporting` 与 `SetDisplayPrivateDriverFormat` 两个桩有自己的 WPP 记录。
- 启动路径上剩 `ControlDiagnosticReporting` 与 `QueryDiagnosticTypesSupport` 两个缺省桩（`ControlModeBehavior` 本驱动已挂），都不影响启动。
- 本驱动挂的 `ControlModeBehavior` 按开关如实回答：`PrioritizeHDR` 在开关 `HdrCaps` 的有效值恰为 1（缺省；`SetTimings` 写 0 时按 0 处理）且显示上下文在时报满足，其余报不满足；`ColorimetricControl` 恒报不满足（系统下发校准色度的 `DxgkDdiSetTargetAdjustedColorimetry` 没挂）。判定与日志见 [HDR10 信令](../../display/hdr/hdr10-signaling/design.md)的"打开 HDR 时驱动侧的上报与系统的要求"。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 需要真实硬件行为的请求会失败 | 驱动没挂 `SetTargetGamma`、`SetTargetAnalogCopyProtection`（`SetTargetContentType` 已缺省挂接），而调用方显式请求 | 失败作为那次请求的错误码回到调用方，不会静默成功 | 要支持 gamma、颜色处理或 HDMI ACP，就得真实现 | `—` |
| 没被引用的桩不会被调 | `SetDisplayPrivateDriverFormat` 不挂 | 映像里没有代码或表项引用它的缺省桩 | 可以不实现 | `—` |

## 诊断与性能数据

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 24/25 运行期反复查询 | 适配器运行中 | 反复查询 24（节点性能数据）与 25（适配器性能数据），不是只查一次。时机见 [adapter-startup.md 的询问的时机](adapter-startup.md#询问的时机) | 可以不实现；这条轮询在任何显示适配器上都有，不是故障 | 开发板实测 |
| 24/25/26 失败被容忍 | 驱动返回 `STATUS_NOT_SUPPORTED` | 不返回错误、不拒载，之后仍然查询。板上 T4a 三类都返回 `STATUS_NOT_SUPPORTED`，系统正常运行 | 可以不实现 | 开发板实测 |
| 三个结构的布局 | 系统提供的输出缓冲 | 24/25/26 的输出是 44、53、28 字节；三个结构在 `d3dkmdt.h` 的 `#pragma pack(1)` 区里 | 按这些大小写满，不越过缓冲 | `[SDK: d3dkmdt.h:2038-2071]` |
| 输入只有 4 字节 | 24/25/26 | 三类都只传 4 字节输入，含义没有文档：24 按节点号理解，25/26 按物理适配器序号理解 | 按一个 `UINT` 读，不按更大的结构读 | 开发板实测 |
| `CalibrateGpuClock` 的 IRQL 上限 | 系统要校准 GPU 时钟 | 调 `DxgkDdiCalibrateGpuClock`，IRQL 不高于 DISPATCH | 只做寄存器读与原子操作，不等锁 | `[SDK: d3dkmddi.h:8807-8818]` |
| 时钟校准可以不实现 | 驱动没挂这个 DDI | 系统自己不调，日常运行的日志里没有调用记录 | 可不实现；挂接后就要按规则回答，用户态会来查询 | 开发板实测 |
| 时钟校准由用户态发起 | 用户态调 `D3DKMTQueryClockCalibration`（D3D12 取时钟校准经过这条） | 每次调一次 `DxgkDdiCalibrateGpuClock`，把三个读数原样交回；节点号越界时系统自己返回 `0xC000000D`，不到驱动 | 只校验节点号 0；`GpuFrequency` 填 GPU 计数器的时基 | 开发板实测、`[SDK: d3dkmthk.h:6043]` |
| 时钟校准结构是紧排的 | 用户态自己声明 `D3DKMT_QUERYCLOCKCALIBRATION` | 结构在 `d3dkmdt.h` 的 `#pragma pack(1)` 区里，`ClockData` 从偏移 12 开始，共 40 字节 | 测试程序按紧排声明，按自然对齐会读出乱数 | `[SDK: d3dkmdt.h:1493、2289-2295]`、开发板实测 |
| `FormatHistoryBuffer` 的 IRQL | 系统要写历史缓冲 | 头文件标 DISPATCH | 同样不能在这里等锁 | `[SDK: d3dkmddi.h:8789-8798]` |
| 历史缓冲精度可以返回 0 | 驱动返回 `HISTORYBUFFERPRECISION` 的 `PrecisionBits = 0` | 接受，启动仍继续 | 不采集 GPU 时间戳历史就返回 0 | 开发板实测 |
| 历史缓冲精度报 64 | 驱动返回 `HISTORYBUFFERPRECISION` 的 `PrecisionBits = 64` | 接受；报 64 后系统不调 `DxgkDdiFormatHistoryBuffer`，在 DMA 包完成时直接读原始计数写 ETW，33～64 档按 64 位时间戳解释 | 报 64，同时在 `rkgpu_version.caps` 置 `RKGPU_CAP_HISTORY_BUFFER`，用户态据此建历史缓冲 | `[SDK: shared/d3dkmddi.h:8751-8798][参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_historybufferprecision.md:59-68]` |
| 系统怎样读历史缓冲 | 提交里带历史缓冲句柄 | 核对分配的 `HistoryBuffer` 位（位 14，`0x4000`）与驻留计数不小于 2，不核 `CpuVisible`、`Cached` 与段号；DMA 包完成的 DPC 里经系统 MDL 取 CPU 地址直接读时间戳（必要时以 `MmCached` 映射），起点 `va + 0x10 + PrivateDataSize`，每块最多 `0xFC00` 字节写 ETW，只在 ETW 会话打开 `Microsoft-Windows-DxgKrnl` 关键字 `0x4000` 时读 | 分配的 `HistoryBuffer` 与 `CpuVisible` 都置；GPU 侧不缓存，用户态在最后一个时间戳之后不需要缓存清理 | dxgkrnl 与 dxgmms2 的反汇编（`DxgkSubmitCommandInternal`、`VidMmValidateHistoryBuffers`、`VidSchiProcessDpcCompletedPacket`） |
| `ControlEtwLogging` 的空槽 | 驱动没挂 | 唯一的调用点 `DpiControlEtwLogging` 先判空，空就跳过这个驱动。加载期是否另查空未查到。旧记录说缺失就拒载，出自 WDK 样例，板上没有试过不挂 | 继续挂着，不依赖"可以不挂" | `—` |
| `ControlEtwLogging` 返回 `VOID` | 任何情况 | 没有回码通道，也没有适配器上下文 | 只能忽略参数，或自己记在全局变量里 | `[SDK: dispmprt.h:2366-2374]` |
| `ControlEtwLogging` 何时来 | 有会话开关 `Microsoft-Windows-DxgKrnl` 的 `DriverEvents` 关键字（`0x400`） | dxgkrnl 的 ETW 回调 `DxgkEtwEnableCallback` 比较新旧关键字，只在 `0x400` 由关变开或由开变关时调一次。其它关键字变化、会话启停但 `0x400` 不变时都不调 | 不要把它当作"有人在采 GPU 跟踪"的通用信号 | `—` |
| 三个参数 | 同上 | `Enable` = `0x400` 的新状态；`Flags` = 会话关键字与 `0x3000`（`StablePower`、`DefaultOverride`）相与；`Level` = 会话的级别 | 读 `Enable` 与 `Level` 即可 | `—` |
| `Flags` 对 2.0 以上驱动恒为 0 | 驱动的接口版本 ≥ `0x5008` | `DpiControlEtwLogging` 调用驱动前把 `Flags` 的 `0x3000` 清掉。本驱动是 `0xB004`，收到的 `Flags` 恒为 0 | 不读 `Flags`。微软文档也写目前没有定义任何位 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_control_etw_logging]` |
| 按驱动调，不按适配器 | 同上 | 持 miniport 链表锁，逐个已注册的驱动调一次，IRQL 是 PASSIVE | 在这里不要回调系统、不要长时间等待 | `[SDK: dispmprt.h:2368]` |
| 内置的 WPR 档触发不了 | 用 `wpr -start GPU` 采集 | GPU 档开 DxgKrnl 关键字 `0x277`，不含 `0x400`，不会调 `ControlEtwLogging`；`NeuralProcessing` 档含 `0x90bfff`，会调 | 板上验证用 `logman` 直接开 `0x400` | `—` |
| 诊断报告两个 DDI 属于 WDDM 2.4 | 驱动按 2.4 及以上编译 | `DxgkDdiQueryDiagnosticTypesSupport`、`DxgkDdiControlDiagnosticReporting` 在初始化表的 WDDM2_4 段 | 本驱动按 2.6 编，槽位已在，接这两项不用抬接口版本 | `[SDK: dispmprt.h:2948-2963、2431-2470]` |
| 诊断类型只有两类 | 任何情况 | `Notifications`：面板自刷新的软件与硬件两种；`Progressions`（2.5 起）：同步锁的 `EnableSync` | 没有面板自刷新、没有同步锁的硬件没有可报告的类型 | `[SDK: dispmprt.h:1892-1970]` |
| 谁触发诊断报告 | 有会话开 TraceLogging provider `Microsoft.Windows.Graphics.DriverDiagnosticsNotifications` 或 `…Progressions` | 回调 `EnableDriverDiagnosticsTelemetryProviderImpl` 把关键字低位记成"请求的类型"，遍历适配器调 `UpdateDiagnosticReporting`；启动时只在全局已有请求时调（`InitializeDriverDiagnosticReporting`） | 这条路由 ETW 回调发起，结果不返回给用户态 | `—` |
| 不挂时系统不调缺省桩 | 驱动的 `ControlDiagnosticReporting` 槽是缺省桩 | `UpdateDiagnosticReporting` 比较槽位地址，等于缺省桩就不调 Query 也不调 Control，只在内部记状态；`Progressions` 在驱动能力的 WDDM 版本 ≥ `0x2300` 时由系统自记为支持 | 不挂没有副作用。本驱动的普通变体已挂接，报 0 种类型；只计算变体两个都不挂 | `—` |
| 两个诊断报告 DDI 必须同挂或同不挂 | 驱动能力的 WDDM 版本 ≥ `0x2400` | `DXGADAPTER::Initialize` 读初始化表的两个槽位：一个非空、另一个为空时记 triage「Driver cannot support only one of DdiQueryDiagnosticTypesSupport and DdiControlDiagnosticReporting.」并返回 `0xC000000D`；两个都为空时填两个缺省桩 | 要挂就两个都挂，不挂就两个都不挂 | `—` |
| 只计算适配器的初始化表里有诊断报告 DDI | `MiscCaps.ComputeOnly` 为 1，槽位不是缺省桩 | `CheckMcdmDdiOverall` 对两个槽位各记一条 triage「DxgkDdiControlDiagnosticReporting is not used.」「DxgkDdiQueryDiagnosticTypesSupport is not used.」，不计入错误数，适配器初始化继续 | 只计算变体不挂：微软文档把 Control 列为只计算驱动不得提供的 DDI，把 Query 列为只给 WDDM 1.x 驱动用的 DDI | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/mcdm-implementation-guidelines.md:216-286]` |
| 挂接后的调用顺序 | 驱动挂接了 Control | 先清零输出再调 Query，取支持的类型；"请求 ∩ 支持"变化时调 Control；Control 失败只记 WPP 与 triage | Query 报告 0 种类型时 Control 不会来 | `—` |
| `CollectDiagnosticInfo` 属于 WDDM 2.6 | 驱动按 2.6 编译 | 初始化表 WDDM2_6 段的 `DxgkDdiCollectDiagnosticInfo`，Windows 10 1903 起 | 本驱动已有槽位；2.7 起才要求支持黑屏类型 | `[SDK: dispmprt.h:2642-2683、2975-2981][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_collectdiagnosticinfo]` |
| `CollectDiagnosticInfo` 何时来 | `AddDevice` 或 `StartDevice` 失败；黑屏诊断 | 槽非空才调：分配参数、调 DDI（入参是 PDO，不是适配器上下文），成功后建含驱动数据块的 live dump（`DpiFdoStartAdapter`、`DpiAddDevice`、`AddDriverBlackboxInfo`） | 按 PDO 找自己的设备；只写不含用户隐私的数据，写不下时自己取舍 | `[SDK: dispmprt.h:2642-2683][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_collectdiagnosticinfo]` |

- 系统自己有一个 ETW provider，可以采到 dxgkrnl 的事件：`Microsoft-Windows-DxgKrnl`，GUID `802ec45a-1e99-4b83-9920-87c98277ba9d`，关键字 `0x4000000040000000`（`logman query providers` 可列出）（开发板实测）。
- 前两行的 WPR 档与关键字名、`logman query providers` 的输出来自编译电脑（Windows 10.0.26100，x64）；WPR 档与关键字名在开发板上没有核过。
- 本节 `dispmprt.h`、`d3dkmdt.h` 的行号取自 WDK 10.0.26100.6584 的头文件（编译电脑上安装的 NuGet 包），驱动工程用同一个包。
- ETW 回调的调用链：`McGenControlCallbackV2` 调 `DxgkEtwEnableCallback`（传控制码、级别与任意关键字），后者调 `DpiControlEtwLogging`；`DpiInitializeEx` 把初始化表的槽拷进驱动链表项。
- 诊断报告 provider 的 GUID 按 TraceLogging 元数据布局从映像读出，布局是推断：`…Notifications` 为 `8d8551e7-55df-4f9e-b8cc-c6ee1653f004`，`…Progressions` 为 `8d8551e8-55df-4f9e-b8cc-c6ee1653f004` `[推断]`。
- "缺省桩与容忍性"表的启动一条与"诊断与性能数据"的运行期一条出自不同函数。启动路径是否也先判缺省桩，未核实。两条的结论相同：不挂没有副作用。

新路径上用临时 ETW 会话采 50 秒、中间杀一次 dwm，事件 494 有三类 triage（开发板实测）：

| triage 文字 | 条数 | 说明 |
|---|---|---|
| `KMD should set a non-zero initial priority for allocations.` | 229 | 驱动已设置初始优先级（缺省 NORMAL，主表面与光圈段里的可显示分配 HIGH）。这 229 条是改动前的采集，持续出现，与杀 dwm 无关 |
| `Failed to find DXGPROCESS` | 10 | 都在杀 dwm 的那一刻，是被杀进程的残留调用 `[推断]` |
| `Failed to get preferred mode from monitor EDID or DisplayID on adapter …` | 2 | 新 dwm 启动时；第一个口不报告 EDID |

本驱动的 ETW 与诊断实现见 [ETW 事件与诊断报告](../../kmd/diagnostics/etw/README.md)，性能数据的应答见[性能数据](../../kmd/diagnostics/perf-data/README.md)。

## 进程、上下文与销毁

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 拆除顺序 | 用户进程退出 | VidMm 回收用户映射（含装预留项的 Level 1 表）早于最后几个 `DestroyContext`。`DestroyProcess` 到达时可能还有组在 CSG 槽上。板上：被杀进程的 `evict hook: vm 13 AS2 active 3` 打出时还有 3 个组在槽上 | 在 `DestroyProcess` 里把地址空间停止指向已回收的页表，不排复位。不要把"还有组在槽上"当异常 | 开发板实测 |
| 根表 DDI 会来 | 用户上下文 `CreateContext` | `SetRootPageTable` 在 `CreateContext` 返回后约 0.4 ms 到达，`NumEntries` 为 512。根表物理地址放在 `Address.SegmentOffset`，`SegmentId` 是页表段号（`SegmentId` 为 0 时即根表物理地址，按结构布局推断） | 记下根表物理地址与项数，绑槽时写进 `AS_TRANSTAB`。没有它就先不绑槽 | 开发板实测、`[推断]` |

- 拆除时 VidMm 用普通 UPDATE 逐级置无效，不发 `NotifyEviction`。板上日志里预留叶表脱链用的是普通页表更新（开发板实测）。
- 根表按 4 级页表为固定 4 KiB、512 项，本驱动的 `GetRootPageTableSize` 按 `NumberOfPte × 8` 回答（`driver/paging.c`）。
- 进程与页表的生命周期见[进程与地址空间](../../kmd/memory/process-vm/README.md)。

## Escape

| 项 | 内容 |
|---|---|
| 条件 | 用户态发 `D3DKMTEscape` |
| 系统的行为 | dxgkrnl 的 `DxgkEscape`（反汇编核过）：私有数据是内核副本，只在成功时拷回用户态；驱动的 `NTSTATUS` 原样返回给调用者 |
| 对驱动的要求 | 失败时系统不会传回部分输出；返回码就是调用方看到的码 |
| 硬件访问级 | `Flags.HardwareAccess = 1` 时按 Level 2 执行：同一适配器上的请求串行，且要求 GPU 空闲；不置这一位按 Level 0 执行，可重入 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/threading-and-synchronization-second-level]` |
| 已知 Escape 类型 2 | 用户态以 `D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE` 报 CPU 事件对象的用途（`Flags.DriverKnownEscape` = 1）。系统只核私有数据不小于 `0x30` 字节，核输入 `hKmdCpuEvent` 为 0、`hSyncObject` 是本进程里类型 4 带 `SignalByKmd` 的同步对象，然后把建对象时驱动写回的 `hKmdCpuEvent` 填进私有数据的 +8 再交给驱动。对驱动的要求：长度按 48 字节取，`hKmdCpuEvent` 只读不填。见"共享后备存储与内核通知 CPU 事件" |

- 显示侧的 Escape 在调用者进程上下文里运行，IRQL 可以是 0。板上 `kmtprobe escctx` 验证：进程、线程与调用者相同，IRQL 0（开发板实测）。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 入口在 PASSIVE | 任何一次 Escape | 调 `DxgkDdiEscape`，IRQL 是 PASSIVE | 这里可以等待、可以分配 | `[SDK: d3dkmddi.h:5811-5820]` |
| `hContext` 是驱动上下文句柄 | 请求里包含上下文 | 用户态填运行时上下文句柄，系统换算成 `DxgkDdiCreateContext` 返回给它的那个句柄；不填时驱动收到 NULL | 把它当不透明指针，自己校验有效性 | `[SDK: d3dkmddi.h:5803]` |
| 适配器句柄同理 | 任何一次 Escape | `hAdapter` 是系统交返回的适配器上下文，`hDevice` 是 `DxgkDdiCreateDevice` 回给系统的句柄 | 同上 | `[SDK: d3dkmddi.h:5811-5820]` |
| 不经适配器同步 | 驱动私有 Escape（`Type` 0），`HardwareAccess` 为 0，`NoAdapterSynchronization` 为 1，适配器报的 DDI 版本不低于 WDDM 2.0 | dxgkrnl 的 `DxgkEscape` 不取 `COREADAPTERACCESS` 的共享访问（不带这一位时取），只取 `DXGADAPTERSTOPRESETLOCKSHARED`，再核适配器状态；`HardwareAccess` 为 1 时取 `COREADAPTERACCESS` 的独占访问并清空调度器，不看这一位 | 不假定适配器在 D0；停止复位锁与 `SetPowerState` 的关系没有核到，按可能与电源切换并发处理 | dxgkrnl 的 `DxgkEscape`（反汇编） |

## 共享后备存储与内核通知 CPU 事件

WDDM 3.0 的两项特性：3 号 `KMD_SIGNAL_CPU_EVENT`（驱动可以置位用户态建出来的 CPU 事件）与 5 号 `SHARE_BACKING_STORE_WITH_KMD`（系统把一块分配的后备存储做成系统空间视图交给驱动）。驱动一侧的契约见[内核态 CPU 事件](../../kmd/uapi/cpu-event/README.md)与[与内核共享后备存储](../../kmd/memory/shared-backing-store/README.md)；本节写系统一侧的规则。除标注网页、板上或 `[推断]` 的以外，各条来自 dxgkrnl 与 dxgmms2 的反汇编（反汇编查明），不写反汇编细节。

### 两项特性本身

| 规则 | 条件 | 系统的行为 | 对驱动的要求 |
|---|---|---|---|
| 描述表 | 3、5 两号 | 两号的描述表都是 `min 1, max 1`、系统支持 = 1、默认启用 = 1，没有静态依赖，不是实验特性 | 特性表里恒报支持（版本区间 1～1），否则系统不为它查询驱动 |
| 能否打开 | 同上 | 取决于驱动报的支持：`SupportedByDriver` = 1、`SupportedOnCurrentConfig` = 1、版本区间含 1，且软件键没有 `Features\3\Enabled = 0` 或 `Features\5\Enabled = 0` | 先向系统查询、系统允许才置能力位（`RKGPU_CAP_KMD_CPU_EVENT`、`RKGPU_CAP_SHARE_BACKING_STORE`），之后才对外提供功能 |
| 系统不自己核这两号 | 调 `CreateCpuEvent`、`SetAllocationBackingStore` 之前 | dxgkrnl 不核这两号是否打开，只看初始化表里的槽位非空 | 次序由驱动自己守，见 [接口升级](../../kmd/lifecycle/ddi-upgrade/README.md) |

- 依据：dxgkrnl 的反汇编，映像版本见 [README](README.md#映像版本)。

### CPU 事件（3 号）

| 规则 | 条件 | 系统的行为 |
|---|---|---|
| 建对象的条件 | 用户态建同步对象，`Flags.SignalByKmd` = 1 | 要求 `Type` = 4（`D3DDDI_CPU_NOTIFICATION`），且 `Shared`、`CrossAdapter` 都为 0，否则回 `STATUS_INVALID_PARAMETER` |
| 什么时候调驱动 | 同上 | `hDevice` 非空才调 `CreateCpuEvent`（`Flags` = 0）；`hDevice` 为空时整段跳过，不调驱动，建对象照样成功 |
| 槽位为空 | 同上 | 包装函数直接回 `STATUS_NOT_SUPPORTED`，不调驱动 |
| 驱动返回失败 | 同上 | 回码原样上传，建对象失败；驱动没有写回 `hKmdCpuEvent`，系统清理时不再调 `DestroyCpuEvent` |
| 已知 Escape 类型 2 | 用户态发 `D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE` | 只核私有数据不小于 `0x30` 字节；核输入 `hKmdCpuEvent` 为 0、`hSyncObject` 是本进程里类型 4 带 `SignalByKmd` 的对象；然后把建对象时驱动写回的 `hKmdCpuEvent` 填进 +8 再交给驱动 |
| 销毁 | 任何一次销毁同步对象 | `DestroyCpuEvent` 只有 `DXGADAPTERSYNCOBJECT::Stop` 一个调用点，四条路到达：用户销毁同步对象、进程退出、设备销毁时代为销毁、适配器停止。用户销毁这一路在 PASSIVE、持全局同步对象锁 |
| 置位 | 驱动调 `DxgkCbSignalEvent`，`CpuEventObject` = 1 | 直接 `KeSetEvent`，不查 IRQL；之后再用 `hEvent` 属于释放后引用 |

- 系统侧的实参、失败处理与说明页原文见 [platform.md](../../kmd/uapi/cpu-event/platform.md)；驱动侧的判定与回码见 [reference.md](../../kmd/uapi/cpu-event/reference.md)。
- 依据：`[参考: docs/external/dxgkrnl/README.md]`；已知 Escape 的用法示例与"Known escapes are sent to the host even from secure virtual machines" `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/signaling-cpu-event-from-kmd.md]`。

### 共享后备存储（5 号）

| 规则 | 条件 | 系统的行为 |
|---|---|---|
| 建分配 | `Flags2.ShareBackingStoreWithKmd` = 1 | dxgmms2 要求段集合只含光圈段、且分配是共享分配，否则拒绝建分配 |
| 系统内存已经有内容的分配 | `ExistingSysMem` 非空 | 没有专门的拒绝：既不建节视图，也不调 DDI `[推断]` |
| `pBackingStore` 的性质 | 同上 | 是节对象经 `MmMapViewInSystemSpace` 得到的系统空间视图：可分页、没有 MDL 锁页，只能在 PASSIVE 访问 |
| 让出并丢弃提交 | 分配被让出、提交被丢弃 | 系统解除视图，不调 DDI |
| 收回 | Reclaim | 以新地址再调一次 `SetAllocationBackingStore`，驱动以最近一次给的地址为准 |
| 驱动返回失败 | DDI 返回失败 | 建分配失败；Reclaim 时这一次 Reclaim 失败 |

- 让出与收回的时机与判据见 [platform.md](../../kmd/memory/shared-backing-store/platform.md)与[测试](../../kmd/memory/shared-backing-store/testing.md)。
- 依据：`[参考: docs/external/dxgkrnl/README.md]`；两个字段名的出处同[共享后备存储 › reference.md](../../kmd/memory/shared-backing-store/reference.md)（`Flags2` 与 `ExistingSysMem` 见 `[SDK: shared/d3dkmddi.h:3850-3871、:3944-3954、:3808]`）。

## 适配器枚举与适配器私有信息

用户态枚举适配器与查适配器私有信息的两条规则。Vulkan 驱动与 kmod 的 Windows 后端共用。

| 规则 | 条件 | 系统的行为 | 对用户态的要求 | 依据 |
|---|---|---|---|---|
| 缺省枚举不含只计算、只显示适配器 | `D3DKMTEnumAdapters2` | ComputeOnly 与 DisplayOnly 适配器留在缺省枚举之外，头文件注明的理由是避免破坏应用。板上：MCDM 包上工具用 EnumAdapters2 选不到适配器 | 要枚举到本项目的 MCDM 适配器，不能只用 EnumAdapters2 | `[SDK: d3dkmthk.h:2544-2548]`、开发板实测 |
| 过滤位补枚举 | `D3DKMTEnumAdapters3`（WDDM 2.7 及以上的结构） | `D3DKMT_ENUMADAPTERS_FILTER` 的 `IncludeComputeOnly`、`IncludeDisplayOnly`、`IncludeVirtualGpuOnly` 位决定是否补入 | 枚举本项目的 compute-only 适配器要置 `IncludeComputeOnly` | `[SDK: d3dkmthk.h:2540-2566]` |
| `UMDRIVERPRIVATE` 是纯输出 | WDDM 2.6 适配器查 `KMTQAITYPE_UMDRIVERPRIVATE` | 交给 GPU 内核驱动的 `pInputData` 为 NULL、`InputDataSize` 为 0，输出是清零的内核缓冲；用户态放进私有缓冲的头到不了内核驱动 | 内核驱动的识别与查询走别的通道（本项目走 Escape 段 `0xC00`，见[诊断 Escape](../../kmd/diagnostics/diag-escapes/README.md)） | 开发板实测 |

## ACPI 方法求值

驱动请系统求值 ACPI 方法走回调 `DxgkCbEvalAcpiMethod`，不经 ACPI.sys 的 IOCTL。下表的事项在系统侧；本驱动的用法在 `driver/acpi.c`。

| 项 | 规则 | 依据 |
|---|---|---|
| 设备标识 | 回调按 `DeviceUid` 选设备。显示适配器用 `DISPLAY_ADAPTER_HW_ID`（`0xFFFFFFFF`） | `[SDK: video.h:950]` |
| 入参类型 | 入参是 `PACPI_EVAL_INPUT_BUFFER_COMPLEX`（`'CieA'` 签名、4 字符方法名、参数个数），不是 `…_EX` 格式 | `[SDK: dispmprt.h:1699-1703]` |
| 入参最小长度 | 头文件对这个参数加了范围断言，不能小于 `sizeof(ACPI_EVAL_INPUT_BUFFER_COMPLEX)` | `[SDK: dispmprt.h:1699-1703]` |
| 超时 | 回调没有超时参数 | `[SDK: dispmprt.h:1699-1703]` |
| 输出长度 | 回调不回"输出字节数"。成功时按输出头的 `Length` 解析，并夹到分配长度 | `—` |
| 缓冲不足 | 返回 `STATUS_BUFFER_OVERFLOW`，同时在输出头填所需长度；调用方按它重新分配再发一次 | `—` |
| 参数与返回值的编码 | 每个参数是 32 位 Integer 的 `ACPI_METHOD_ARGUMENT`；返回的 Integer 长度可能是 4 或 8，按 `DataLength` 取；`Package` 的元素平铺在输出缓冲里 | `—` |

- 回调表在 `StartDevice` 之前取得不到，那时调不了这个回调（`driver/acpi.c`）。
- 回调的 IRQL 注记在编译电脑的头文件里查不到。

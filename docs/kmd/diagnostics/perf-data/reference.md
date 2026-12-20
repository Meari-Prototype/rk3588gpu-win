# 性能数据与时钟校准的接口与日志

本文件写三个查询类型、两个 DDI 的输入输出与回码，以及本模块写的日志行。取值理由见 [design.md](design.md)。

## 三个查询类型

系统在适配器运行时反复问类型 24；返回不支持时每次留一条警告。三个结构的布局与大小（44、53、28 字节，在 `#pragma pack(1)` 区里）由系统头文件定，见[诊断与性能数据](../../../external/dxgkrnl/other.md#诊断与性能数据)；本模块按这些字节数写满，并用编译期断言钉住。

| 类型 | 名字 | 输入 |
|---|---|---|
| 24 | `NODEPERFDATA` | 4 字节，节点号 |
| 25 | `ADAPTERPERFDATA` | 4 字节，物理适配器序号 |
| 26 | `ADAPTERPERFDATA_CAPS` | 4 字节，物理适配器序号 |

三个类型通用的规则：

- 输入指针为空、不足 4 字节或数值非 0，返回 `STATUS_INVALID_PARAMETER`。单节点、单物理适配器，只有 0 合法。
- 输出缓冲小于结构，返回 `STATUS_BUFFER_TOO_SMALL`。
- 头文件没有写这三类的 `pInputData`，输入按 4 字节无符号整数读；这个读法由开发板实测的输入大小确认。

| 字段 | 类型 24 | 类型 25 | 类型 26 |
|---|---|---|---|
| `Frequency` | 所选档位频率，单位 Hz；`StartDevice` 之前是 0 | 0 | — |
| `MaxFrequency` | 与 `Frequency` 相同 | 0 | — |
| `PowerStateOverride` | — | 1，表示 GPU 已上电 | — |
| 其余字段 | 0：不报电压、温度、带宽、风扇 | 0 | 全部 0 |

频率来自[运行频率](../../power/clock-rate/README.md)选定的固定档位，驱动不调频。

## 历史缓冲精度（类型 10）

| 项 | 内容 |
|---|---|
| 输入 | `DXGK_QUERYHISTORYBUFFERPRECISIONIN`：物理适配器序号，4 字节。指针为空或长度不足返回 `STATUS_INVALID_PARAMETER` |
| 输出 | 每个节点一个 `DXGKARG_HISTORYBUFFERPRECISION`，其 `PrecisionBits` 报 64；一个节点占 4 字节 |
| 回码 | `OutSize` 小于 4 字节返回 `STATUS_BUFFER_TOO_SMALL`；其余情况返回 `STATUS_SUCCESS` |
| 放不下全部节点 | 写出的个数 = `OutSize / 4` 与节点数取小；只写这些节点，写一行 `I`（出参大小与节点数，只写第一次），不返回错误 |

系统在适配器启动时按物理适配器查询一次，出参是 4 × 节点数。精度只接受 0 与 32～64；报 1～31 或大于 64 会使适配器启动失败（`0xC0000182`）。报 64 之后系统不打开格式化路径，`DxgkDdiFormatHistoryBuffer` 只作最后的处理。依据见 [platform.md](platform.md)。

## `DxgkDdiFormatHistoryBuffer`

IRQL 上限是 `DISPATCH_LEVEL`，见 [platform.md](platform.md)。系统只在有节点报精度 0、且 ETW 会话打开 `Microsoft-Windows-DxgKrnl` 的 `0x4000` 关键字时才调它。内核不读头的 `Reserved` 字段：说明页只要求用户态把它置 0，本驱动对非 0 的 `Reserved` 仍然按时间戳个数拷贝，不拒绝。

| 输入 | 处理 |
|---|---|
| `hContext` | 识别不了返回 `STATUS_INVALID_PARAMETER` |
| `pFormatData` | 为空返回 `STATUS_INVALID_PARAMETER` |
| `pHistoryBuffer`、`HistoryBufferSize` | 头占 16 字节；`PrivateDataSize` 必须是 8 的倍数；`16 + PrivateDataSize + 8 × NumTimestamps` 不大于 `HistoryBufferSize` |
| `pFormattedBuffer`、`FormattedBufferSize` | 从 `Offset` 起按 8 字节项逐个拷贝，最多 `FormattedBufferSize / 8` 个 |
| `Offset` | 相对时间戳数组起点（头之后加 `PrivateDataSize`）的字节偏移；必须是 8 的倍数且不大于 `8 × NumTimestamps` |

| 输出字段 | 取值 |
|---|---|
| `NumTimestamps` | 本次拷出的个数 |
| `Precision` | `PrecisionBits` = 64 |
| `Offset` | 拷完时为 0；没拷完时为下一次的起点，即入参 `Offset` + 8 × 拷出的个数 |

| 回码 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 参数合格，拷 0 个或若干个时间戳 |
| `STATUS_INVALID_PARAMETER` | 上表任一条不满足 |

不改历史缓冲的内容。拒绝时写一行 `W`，写出原因、两个缓冲的地址与长度（`pHistoryBuffer`、`HistoryBufferSize`、`pFormattedBuffer`、`FormattedBufferSize`）、`PrivateDataSize`、`NumTimestamps` 与 `Offset`；同一原因只写第一次，之后只计数。返回非成功时日志包装还会记一行 `W ddi: FormatHistoryBuffer -> …`。

## 历史缓冲的布局与分配

D3D12 用户态驱动为每个带 `ENABLE_MARKERS` 的命令列表建一个历史缓冲。系统在提交时核对它，在 DMA 包完成的 DPC 里读时间戳写 ETW；驱动只提供分配与格式化。以下四类是内核与用户态要一致的部分。

| 项 | 内容 |
|---|---|
| 分配 | 用户态放在分配私有数据 `Base.Flags` 的 `RKG_ALLOC_PRIV_F_HISTORY_BUFFER`（`0x40`）；不能同时带 `F_SCANOUT`、`F_SCANOUT_TEST`、`F_DISPLAYABLE`、`F_NO_CPU_VISIBLE`，也不能建成资源或共享分配（`Flags.Resource` = 1 时内核拒绝，`CreateShared` 到达内核时只有这一位）。大小 = 16 + `PrivateDataSize` + 8 × 时间戳个数，向上取整到 4 KiB |
| 内核上报 | `FlagsWddm2` 只置 `HistoryBuffer`（`0x00004000`）与 `CpuVisible`（`0x00000001`，值 `0x00004001`），其余位为 0（`PermanentSysMem`、`Cached` 也在内）；读/写段集合只有第 1 段（`0x1`）；私有标志并入 `F_UNCACHED`，GPU 写时间戳之后不需要缓存清理。系统只核对 `HistoryBuffer` 位与驻留计数，不核 `CpuVisible`、`Cached` 与段号（见 [platform.md](platform.md)） |
| 布局 | 开头 16 字节 `DXGK_HISTORY_BUFFER_HEADER`，由用户态写：`RenderCbSequence` = 本次提交的 `RenderCBSequence`，`NumTimestamps` = 本缓冲里的时间戳总数，`PrivateDataSize` = 0（本项目不用私有数据），`Reserved` = 0。其后每个时间戳 8 字节：第 0 个是这次提交的开始时间，第 1 个是结束时间，第 2 个起是 `SetMarker` 的时间戳（按调用次序）。开始与结束两个时间戳不论 `ENABLE_FULLPIPELINE_MARKERS` 都要写 |
| 时间戳的值 | GPU 时间戳的原始计数（1 个计数 = 1 个 `CNTFRQ` 周期，本板 24 MHz），与 `D3DKMTQueryClockCalibration` 交回的 `GpuClockCounter` 同一时基；用户态不换算 |

- 能力位：`rkgpu_version.caps` 的 `RKGPU_CAP_HISTORY_BUFFER`（`1ull << 5`）在类型 10、格式化与分配三项都实做时恒置。用户态只在这位置位时建带时间标记的列表的历史缓冲；没有这一位的旧内核按改动前处理。
- 组合不合格时内核回 `STATUS_INVALID_PARAMETER`，写一行 `W`：私有标志、第一个不满足的条件；同一原因只写第一次，之后只计数。
- 硬件调度（`HwSch` = 1）时 D3D12 的提交走硬件队列，不用 `D3DDDICB_SUBMITCOMMAND`；历史缓冲改经 `pfnSubmitHistorySequenceCb`，这一路内核驱动不参与。
- 分配规则见[分配与共享的接口](../../memory/allocations/reference.md)的"上报给 VidMm 的字段"一节；历史缓冲的分配由 `kmtprobe histbuf` 在开发板上验证过（建分配、写入与读回都通过，见 [testing.md](testing.md#验证记录)），端到端的 GPU 时间标记由 D3D12 集成一侧验证。

## `DxgkDdiCalibrateGpuClock`

IRQL 上限是 `DISPATCH_LEVEL`，见[诊断与性能数据](../../../external/dxgkrnl/other.md#诊断与性能数据)；因此不能在实现里拿 `ERESOURCE`。

| 输入 | 处理 |
|---|---|
| `hAdapter` | 为空返回 `STATUS_INVALID_PARAMETER` |
| `NodeOrdinal` | 非 0 返回 `STATUS_INVALID_PARAMETER` |
| `EngineOrdinal` | 忽略 |
| `pClockCalibration` | 为空返回 `STATUS_INVALID_PARAMETER` |

| 输出字段 | 取值 |
|---|---|
| `GpuFrequency` | `Dev->GpuCntFrq`：GPU 一侧的时基，即系统计数器的频率；启动时读 `CNTFRQ_EL0` 取得 |
| `GpuClockCounter` | `GPU_TIMESTAMP` 的高-低-高读；寄存器与时基见 [platform.md](platform.md) |
| `CpuClockCounter` | `KeQueryPerformanceCounter`（QPC）的计数，原样交出；系统按 QPC 的频率换算 |

| 回码 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 三个字段都已填 |
| `STATUS_INVALID_PARAMETER` | 适配器、节点号或输出指针不合法 |
| `STATUS_DEVICE_NOT_READY` | 引擎未建、硬件没上电、正在拆除，或读到的计数为 0 |

`GpuFrequency` 是 GPU 计数器的时基，不是当前运行频率。开发板上这个值是 24 MHz。它不要求等于 QPC 的频率：虚拟机监控程序下 QPC 是 10 MHz（开发板实测），见 [platform.md](platform.md)。

## 日志行

| 日志行 | 级别 | 含义 |
|---|---|---|
| `qai: type <n> (<名字>) in <n> out <n> -> 0x…` | I | 每次 `QueryAdapterInfo` 的返回；成功时的 24、25、26 只记第 1 次与每第 256 次 |
| `qai: <名字> input <p> (<n> bytes) value 0x…` | I | 24、25、26 失败时补记输入的原始值 |
| `ddi: QueryAdapterInfo -> 0x… (type <n> <名字>, in <n> out <n>, started <n>)` | W | 任意类型失败 |
| `ddi: CalibrateGpuClock node <n> engine <n> -> 0x… (frequency <hz>)` | I | 每次调用，无论成败 |
| `cntfrq: QPC frequency <hz> Hz, CNTFRQ_EL0 <hz> Hz -> using <hz> Hz for the GPU timestamps and the firmware timers (<采用的来源>)` | `I` | 启动时选出 GPU 一侧的时基。来源是 `CsfTimebaseName` 给出的三种之一；QPC 的频率与采用值不等时，行尾另有一句 `QPC differs from the system counter (for example under a hypervisor); the GPU timestamps and the firmware timers use the system counter` |

系统自己不调 `DxgkDdiCalibrateGpuClock`：平常运行的日志里没有 `ddi: CalibrateGpuClock` 行。用户态调 `D3DKMTQueryClockCalibration` 时才来，每次一行。节点号越界时系统直接返回 `0xC000000D`，不到驱动（开发板实测）。

# 性能数据与时钟校准的平台事实

本文件写本模块用到的寄存器与计时器事实：GPU 时间戳（规则在外部文档，这里只留本模块要做的事），以及 Windows 与开发板上的计时器时基。

## GPU 时间戳

`GPU_TIMESTAMP` 的偏移 `0x98`、64 位宽度、计数器的读法与计数单位（1 个计数 = 1 个 `CNTFRQ` 周期）见[Mali-G610 寄存器的 64 位计数器的读法](../../../external/mali-g610/registers.md#64%20位计数器的读法)。本模块在此基础上定两件事：

| 项 | 内容 |
|---|---|
| 时基 | 系统计数器的频率（`CNTFRQ`），启动时读 `CNTFRQ_EL0` 取得，见下一节 |
| 硬件不可访问时 | 读回 0，调用者按“没上电”处理（`RkgEngineReadTimestamp`） |

## 历史缓冲

历史缓冲存放一次 DMA 缓冲执行期间的时间戳。系统在提交时读它，在 DMA 包完成的 DPC 里把时间戳写进 ETW；驱动只在需要格式化时接手，并且只有报精度 0 的节点才会走到格式化。

| 规则 | 内容 | 依据 |
|---|---|---|
| 头的字段 | `RenderCbSequence`、`NumTimestamps`、`PrivateDataSize`、`Reserved` 四个 32 位字段，共 16 字节；`Reserved` 必须为 0，置 0 由用户态负责，内核不读它，非 0 时仍然格式化、不拒绝 | `[SDK: shared/d3dkmddi.h:8760-8766]`、`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_history_buffer_header.md:67-83]` |
| 时间戳的起点 | 头之后加 `PrivateDataSize`。“You can calculate the address of the first time stamp in the history buffer by adding the value of DXGK_HISTORY_BUFFER_HEADER.PrivateDataSize to the address of DriverPrivateData”，时间戳起点按 64 位对齐 | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_history_buffer.md:65-67]` |
| `PrivateDataSize` | 必须是 8 的倍数：“This value should be a multiple of 8 bytes to ensure that time stamp data is aligned to a 64-bit boundary” | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_history_buffer_header.md:73]` |
| 时间戳的含义 | 第一个与最后一个分别是 DMA 缓冲的开始与结束时间，标记的时间排在结束时间之后：“The first and last time stamps … must be respectively the start and end times of the DMA buffer. Time stamps that are used to log marker times begin after this end time” | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_history_buffer.md:69]` |
| 精度 | 只有 0 与 32～64 合法：0 表示没有可用位，系统改调 `DxgkDdiFormatHistoryBuffer` 取有效数据；33～64 表示每项 64 位；1～31 与大于 64 无效（“Values between 0 and 32 are unsupported and invalid”） | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_historybufferprecision.md:59-68]` |
| 类型 10 的出参 | `sizeof(DXGKARG_HISTORYBUFFERPRECISION) * NbAsymetricProcessingNodes`，即 4 × 节点数；输入是物理适配器号 | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_historybufferprecision.md:74-77]`、`[SDK: shared/d3dkmddi.h:2108-2111]` |
| `Offset` 的单位 | 说明页只写“the offset to the first time stamp at which formatting should start”，没写单位与起点。本驱动按字节、相对时间戳数组起点解释 `[推断]` | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_formathistorybuffer.md:87-89]` |
| 其余输出字段 | `NumTimestamps` 写本次拷出的个数；`PrecisionBits` 不能为 0 | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_formathistorybuffer.md:75-83]` |
| 提交时的核对 | 句柄要能认出、分配属于上下文的设备，不满足返回 `0xC000000D`；分配的 `HistoryBuffer` 标志（位 14，`0x4000`）为 1、驻留计数不小于 2，不满足返回 `0xC0000001`（驻留不足时另把设备判错 `0x11`）。系统不核 `CpuVisible`、`Cached` 与段号；没有系统 MDL 时完成时静默跳过这一份 | dxgkrnl.sys 与 dxgmms2.sys 10.0.26100.9444 的 `DxgkSubmitCommandInternal`、`VidMmValidateHistoryBuffers` 反汇编 |
| 系统读时间戳的时刻与方式 | 交包时经系统 MDL 取 CPU 地址，必要时以 `MmCached` 映射；在 DMA 包完成的 DPC 里直接读，时间戳起点 = `va + 0x10 + PrivateDataSize`，两道越界检查后每块最多 `0xFC00` 字节写 ETW；只在 ETW 会话打开 `Microsoft-Windows-DxgKrnl` 的 `0x4000` 关键字时才读。`MmCached` 映射的读值是反汇编推断，开发板未验证 | `VidSchiSubmitRenderCommand`、`VidSchiProcessDpcCompletedPacket` 的反汇编（dxgkrnl.sys 与 dxgmms2.sys 10.0.26100.9444） |
| 何时调格式化、传什么 | 精度按 DMA 包所属节点取；为 0 时在 DPC 里持自旋锁调 `DxgkDdiFormatHistoryBuffer`，输出缓冲 `0xFC00` 字节、`Offset` 初值 0；驱动写回的 `Offset` 不为 0 就接着调，系统不解释它的单位；返回的精度必须正好是 32 或 64；失败只记 triage | `VidSchiProcessHistoryBuffer` 的反汇编（dxgkrnl.sys 与 dxgmms2.sys 10.0.26100.9444） |
| 硬件调度时的提交 | 硬件调度（`HwSch` = 1）时用户态经 `pfnSubmitHistorySequenceCb`（`D3DDDICB_SUBMITHISTORYSEQUENCE`）交历史缓冲：缓冲的 CPU 地址与大小、`PrecisionBits`（用户态给 64）、`TimestampArrayStride`，以及完成用的同步对象与值。这一路内核驱动不参与；这一版系统的两个映像里查不到对应的内核入口，推断由用户态运行时处理或这一版未实现，内核不核 `PrecisionBits`。把握低 | dxgkrnl.sys 与 dxgmms2.sys 10.0.26100.9444 反汇编 |
| 分配的标志 | 驱动置 `HistoryBuffer` 时必须同时置 `CpuVisible`；段支持缓存一致时还要置 `Cached`，其余标志为 0。“When the display miniport driver sets HistoryBuffer, it must also set the CpuVisible flag. If the driver supports cache-coherent aperture segments, it must also set Cached, and all other members must be set to zero” | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_allocationinfoflags.md:164]` |
| 建分配时系统对标志的核对 | `VIDMM_GLOBAL::CreateOneAllocation` 对带 `HistoryBuffer` 的分配要求 `CpuVisible`（否则 triage "History buffers must specify the CpuVisible flag."），并且位 1、3、4、5、6、8、9、18 都为 0（否则 "History buffer specifies invalid flag combination"）；`VerifySupportedSegmentSetAndAdjustFlags` 要求段集合全是光圈段（否则 "History buffer can only be allocated from an aperture segment."）。三项不满足时都回 `0xC000000D`。对齐、`EvictionSegmentSet`、`HintedBank` 与 `MaximumRenamingListLength` 没有针对历史缓冲的核对 | dxgmms2.sys 10.0.26100.9444 的反汇编：`CreateOneAllocation`、`VerifySupportedSegmentSetAndAdjustFlags` |
| 建分配时设备的开关 | 驱动的 `DxgkDdiCreateAllocation` 返回后，`DXGDEVICE::CreateVidMmAllocations` 对带 `HistoryBuffer` 的分配再核两项：设备上"允许建历史缓冲"的标志为 1，且分配所在的物理适配器有类型 10 填的精度数组。任一项不满足时 triage "Driver asking for history buffer, but device history buffer creation is disabled, or adapter does not have precision data"，回滚驱动已建的分配（驱动日志里同一毫秒内建、开、关、毁），返回 `0xC0000001` | dxgkrnl.sys 10.0.26100.9444 的反汇编：`CreateVidMmAllocations` |
| 设备开关怎样打开 | 全映像只有 `DxgkEscape` 写这个标志，入口是 `D3DKMTEscape` 的 `Type` = `D3DKMT_ESCAPE_HISTORY_BUFFER_STATUS`（21），要带 `hDevice`，私有数据是 8 字节的 `D3DKMT_HISTORY_BUFFER_STATUS`。系统在这一刻读 `Microsoft-Windows-DxgKrnl`（`{802EC45A-1E99-4B83-9920-87C98277BA9D}`）的关键字：`MatchAnyKeyword` 含 `0x4000` 且与 `0x461C8ED7` 有交集、`MatchAllKeyword` 不含 `0x461C8ED7` 以外的位，并且有一个物理适配器有精度数组时写 1，否则写 0；结果同时回给 `Enabled`。关键字之后关掉，已写的标志不变。建历史缓冲的一方因此要先有 ETW 会话打开这个关键字，再对自己的设备发这个 Escape | `[SDK: shared/d3dkmthk.h:2630、2775-2779]`；dxgkrnl.sys 10.0.26100.9444 的反汇编：`DxgkEscape` 分派表第 21 项的处理（写设备对象上“允许建历史缓冲”的标志），`DxgkControlGuid` 与 `DxgkControlGuid_Context` 两个公共符号 |

## 计时器时基

时钟校准给出两路计数，两路的频率不要求相同。

| 侧 | 计数 | 频率 | 谁换算 |
|---|---|---|---|
| GPU 一侧 | `GPU_TIMESTAMP` 计数器的计数 | 系统计数器的频率（`CNTFRQ`） | GPU 内核驱动，用 `Dev->GpuCntFrq` |
| CPU 一侧 | `KeQueryPerformanceCounter`（QPC）的计数 | QPC 的频率 | 系统，用 `QueryPerformanceFrequency` 的值 |

固件的 `poweroff_timer` 与 `idle_timer` 以系统计数器为时钟源，与 GPU 时间戳用同一个频率 `[参考: linux/panthor/panthor_fw.c:380-411]`。

- 没有虚拟机监控程序时，QPC 的频率与 `CNTFRQ` 相同。开发板实测两者都是 24 MHz。
- 虚拟机监控程序运行时，两者的频率不等。开发板实测 QPC 为 10 MHz，GPU 时间戳计数器为 24 MHz（依据见下一条）。监控程序下 `CNTFRQ_EL0` 的读数还没有取回；没有监控程序时是 24 MHz。Hyper-V 的文档未核对。
- 两者不等时，按 QPC 频率折算 GPU 计数会出错。开发板实测：GPU 计数走过 2411640 个的时段里，QPC 走过 1004853 个。GPU 计数按 10 MHz 折算得 241164 µs，QPC 折算得 100485 µs，前者是后者的 2.4 倍。按两个计数差的比值算，GPU 时间戳计数器是 24 MHz。
- 两者不等时，固件定时器同样出错。按换算公式推算，按 10 MHz 换算出的定时器值，实际时长是设定值的 0.42 倍 [推断]。定时器的实际时长未实测。

因此 GPU 一侧的时基由 `CsfTimebasePick`（`driver/csffw.h`）按下表的次序选出。

| 次序 | 条件 | 采用 |
|---|---|---|
| 1 | `CNTFRQ_EL0` 在 1 MHz～100 MHz 之间 | `CNTFRQ_EL0` |
| 2 | `CNTFRQ_EL0` 不在这个范围内，QPC 频率在这个范围内 | QPC 频率 |
| 3 | 两者都不在这个范围内 | 24 MHz |

- 第 2 次序成立的理由：没有虚拟机监控程序时 QPC 的频率就是 `CNTFRQ`。
- 第 3 次序的 24 MHz 是开发板的 `CNTFRQ`。
- 上游 panthor 也用 `arch_timer_get_cntfrq()` 作为时间戳频率与固件定时器的频率 `[参考: linux/panthor/panthor_drv.c:831-839]`、`[参考: linux/panthor/panthor_fw.c:380-411]`。
- 驱动不把 QPC 计数按 `CNTFRQ` 换算，也不把 GPU 计数按 QPC 频率换算。驱动里的超时与调度计时用 `KeQueryInterruptTimePrecise`，单位是 100 ns，与 QPC 的频率无关。
- 没有虚拟机监控程序时，GPU 时间戳与 QPC 走同一个时钟：两次采样间隔约 1 s，两路折成毫秒相同，漂移 0～0.3 ppm（开发板实测）。虚拟机监控程序下只有两次约 100 ms 的采样（两个适配器各一次），GPU 计数按 24 MHz 折算的时长与 QPC 折算的时长相同（开发板实测），长期漂移未验证。
- 两者零点不同：GPU 计数比 QPC 大约 13.87 s，同一次开机内不变，重启后略有不同（开发板实测，没有虚拟机监控程序）。校准接口同时给出两路读数，调用者自己算偏移，驱动不用补偿。

## dxgkrnl 的轮询

适配器在运行时系统反复查询 `QueryAdapterInfo` 的类型 24，见[诊断与性能数据](../../../external/dxgkrnl/other.md#诊断与性能数据)。

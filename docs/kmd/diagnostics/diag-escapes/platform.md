# 诊断类 Escape 依赖的外部规则

本文件写只属于本模块的外部事实：ACPI 回调的组包与输出格式、物理内存表与物理读的限制。dxgkrnl 的 Escape 准入见 [外部组件 › dxgkrnl › Escape](../../../external/dxgkrnl/other.md#Escape)，PMU1 与 CRU 两个常开窗口见[外部组件 › Mali-G610 › PMU、CRU 与电压](../../../external/mali-g610/power-clock.md)，Mali 寄存器见同目录的[GPU 寄存器](../../../external/mali-g610/registers.md)。

## ACPI 方法求值（0x810 用的传输层）

驱动的 ACPI 评估走 `DxgkCbEvalAcpiMethod` 回调。系统侧的事项——按 `DeviceUid` 选设备、入参必须是 `ACPI_EVAL_INPUT_BUFFER_COMPLEX` 及其最小长度、回调没有超时参数、成功时按输出头的 `Length` 解析、缓冲不足返回 `STATUS_BUFFER_OVERFLOW` 并在输出头填所需长度——见[ACPI 方法求值](../../../external/dxgkrnl/other.md#ACPI%20方法求值)。本模块自己的做法如下。

| 项 | 本模块的做法 |
|---|---|
| 方法名编码 | 回调按 4 字节整数看方法名，不足 4 字符补 NUL，因此 `\_SB.GPU0` 下的方法名都写 4 个字符 |
| 参数编码 | 每个参数取入参的低 32 位，包成 32 位 Integer 的 `ACPI_METHOD_ARGUMENT` |
| 缓冲不足 | 按输出头填的所需长度重分配重发一次，上限 64 KiB |
| 返回对象 | `Integer` 的 `DataLength` 可能是 4 或 8，按长度取；`Package` 的元素平铺在输出缓冲里 |
| IRQL | 非 PASSIVE 时自己拒（返回 `STATUS_INVALID_PARAMETER`） |

> 注意：回调在 `StartDevice` 之前无法获得（接口表为空），此时 0x810 返回 `STATUS_DEVICE_NOT_READY`。

## 物理内存表与按物理地址读

0xE02 走页表时按物理地址逐级读描述符，读之前先核对地址落在 Windows 管的物理内存里（`driver/vm.c` 的 `RkgVmPaIsRam`）。

| 项 | 规则 |
|---|---|
| 内存表 | `MmGetPhysicalMemoryRanges` 返回一张物理内存范围表，以全 0 项结尾 |
| 每次都取表 | 每次调用取一次，用完立刻释放 |
| 读的方法 | `MmCopyMemory` 用 `MM_COPY_MEMORY_PHYSICAL`，只接受 8 对齐、小于 2^40 的地址（`RkgVmReadPhys64`） |
| IRQL | `MmCopyMemory` 不高于 `APC_LEVEL`；本 DDI 在 `PASSIVE_LEVEL` 运行 |
| 不在表里就不读 | UEFI 保留区与 MMIO 不进这张表；读这些地址会外部中止。PTE 单位判错时表描述符里的地址也可能落在这里，因此每一级都先核对 `[推断]` |

## 与系统边界的其他约束

- 缓冲上限 1 MiB 是驱动自定的，OS 侧上限未知。
- dxgkrnl 只在 Escape 成功时把私有数据缓冲拷回用户态，失败时调用方无法获得部分输出；Level 2 的串行语义也来自 dxgkrnl，不由驱动实现。两条都见[外部组件 › dxgkrnl › Escape](../../../external/dxgkrnl/other.md#Escape)。

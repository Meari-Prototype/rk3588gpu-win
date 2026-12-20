# 内核缓冲与 tiler 堆的平台规则

本文件写本模块依赖的外部行为：固件的 tiler 堆协议、Windows 的预留区规则，以及本板实测值。Windows 的通用显存规则见 [dxgkrnl 的分页、段与 GPU 地址](../../../external/dxgkrnl/paging-segments.md)。

## 固件的 tiler 堆协议

堆由三层组成：池、堆、chunk。固件只认 context 地址和 chunk 链表。

| 项 | 规则 |
|---|---|
| heap context | 64 字节；驱动只负责清零，之后归固件使用。页表项缺省不共享（SH = 0），与 kbase 相同 |
| chunk 头 | 前 64 字节是 `{u64 next; u32 unknown[14]}`；驱动建 chunk 时清零，只在初始 chunk 里写 `next`：每个初始 chunk 的 `next` 指向下一个分配的初始 chunk，最后一个为 0（kbase 的链法） |
| chunk 大小 | 4 KiB 对齐，128 KiB～8 MiB |
| chunk 地址编码 | `(GPU VA & ~0xFFF) \| (chunk_size >> 12)` |
| 初始链表 | 每个新初始 chunk 的 `next` 指向上一个（尾插），返回的首 chunk 是最早分配的 |
| 增长 chunk | `next = 0` |

### 内存不足协议

堆用完时固件停下，并在 CS output 写四个值：

| 字段 | 含义 |
|---|---|
| `heap_address` | 堆的 context 地址，驱动据此反算 heap id |
| `heap_vt_start` | 固件写的起点游标 |
| `heap_vt_end` | 固件写的终点游标 |
| `heap_frag_end` | 片元终点游标 |

驱动算 `in_flight = vt_start - frag_end`、`pending = vt_end - frag_end`；`frag_end > vt_end` 或 `vt_end >= vt_start` 是固件给的游标不合理，照 kbase 按 `in_flight = pending = 1` 申请。开发板实测：堆第一次增长时 `vt_start 4 vt_end 3 frag_end 3`，即 `in_flight 1`、`pending 0`。

- 允许增长时，CS input 的 `heap_start` 和 `heap_end` 都写新 chunk 地址，再应答 tiler 内存不足、翻该 CS 的门铃请求标志、写 CSG 门铃寄存器。
- 拒绝增长时写 0，固件等片元作业完成，或调用用户态异常处理器做增量渲染。
- 固件在 heap context 里自己复用处理完的 chunk，驱动看不到归还，只在销毁堆或池时统一释放。

### 本板取值

| 项 | 值 |
|---|---|
| L2 行大小 | 见 [开发板实测值 › GPU 与 CS 能力](../../../external/mali-g610/board.md#GPU%20与%20CS%20能力) |
| context 步长 | 64 字节 |
| 池的 context BO | 8 KiB（128 × 64 B 取整到页） |
| 单 BO 物理地址上限 | 小于 2^40 |

## Windows 的预留区规则

命令环、同步对象和 tiler 堆都放在每个进程的内核对象预留区里。预留区只能在建进程时预留一次、大小按叶表覆盖的 2 MiB 对齐、用户态不可映射、预留项由 VidMm 置无效，这些系统规则见 [paging-segments.md 的"预留区"一节](../../../external/dxgkrnl/paging-segments.md#预留区)。下表是本驱动的取值与做法。

| 项 | 本驱动的做法 |
|---|---|
| 预留时机 | 在 `DxgkDdiCreateProcess` 内调 `DxgkCbReserveGpuVirtualAddressRange` |
| 基址 | 调用时 `BaseAddress = 0`；开发板实得 `0x200000` |
| 大小与对齐 | 预留 256 MiB，按 2 MiB 对齐；`AllowUserModeMapping = 0` |
| 上级表项 | 分页引擎识别落在预留区的 Level 1 更新，改成指向 KMD 叶表 |
| 叶表 | 预留区起点按 2 MiB 对齐、且不跨 1 GiB 时，一次分好 128 张叶表和 1 张自管 level-1 表，常驻，VidMm 不碰；跨 1 GiB 边界时不建 level-1 表，只记日志 |
| 驱逐 | VidMm 发 `NotifyEviction` 时，驱动只清预留区的链接位并记日志，不杀组；预留区上级表项被 VidMm 静默置无效、且无 KMD level-1 可接时才真正脱链，此时杀掉占 CSG 槽的组，未绑槽的组等重新链接 |
| 系统进程 | 系统进程没有内核对象，跳过预留 |

## 内存与缓存规则

- 后备页用 `MmAllocatePagesForMdlEx` 一次分配、常驻，缓存类型 `MmWriteCombined`，要求全量满足。
- 释放页用 `MmFreePagesFromMdl`。调用必须在 PASSIVE，该函数要求 IRQL 不高于 APC。
- 写合并内存在 ARM64 上是 Normal-NC；非缓存映射可能成为 Device 内存，非对齐访问与 DC ZVA 会触发对齐异常。CPU 只做对齐的 4/8 字节 volatile 读写，不能按字节或非对齐访问。
- 写合并内存不进 CPU 缓存，写完不需要 `KeFlushIoBuffers` 之类的清理。
- 内核 BO 的 GPU 属性：命令环、接口页、同步对象用非缓存；tiler 堆的 context 和 chunk 用可缓存；都不可执行。

## 用户态参数

Vulkan 驱动创建 tiler 堆的缺省参数是 2 MiB × 5 个初始 chunk，最多 64 个，目标正在执行数 65535。开发板上 `kmtprobe` 用的参数是 2 MiB × 2，最多 4 个，目标 1。

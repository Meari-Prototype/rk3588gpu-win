# 上下文与任务组依赖的外部规则

本文件只写本模块用到、而代码里看不出来的系统与硬件规则。Mali-G610 的寄存器与 CSF 接口见 [Mali-G610 与固件](../../../external/mali-g610/README.md)。

## Windows 的上下文规则

- `DxgkDdiCreateContext` 与 `DxgkDdiDestroyContext` 都在 PASSIVE 调用。`hContext` 入参是运行时句柄，驱动可以在出参里换成自己的句柄 `[SDK: d3dkmddi.h:1583-1605、1314-1322]`。
- `DXGK_CREATECONTEXTFLAGS` 的位：bit0 `SystemContext`、bit1 `GdiContext`、bit2 `VirtualAddressing`、bit3 `SystemProtectedContext`、bit4 `HwQueueSupported` `[SDK: d3dkmddi.h:1512-1544]`。
- 驱动回填的 `ContextInfo` 由 dxgkrnl 用来建 DMA 缓冲、校验分配列表和补丁列表 `[SDK: d3dkmddi.h:1567-1581]`。
- GDI 上下文的 `AllocationListSize` 必须是 `DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT`，值为 256 `[SDK: d3dkmddi.h:1546]`。
- 段集合的位号与段号的关系见[分配与共享的系统行为](../../memory/allocations/platform.md#段集合与首选段)。普通、空、视频与系统上下文的 DMA 缓冲段集合都是光圈段 1 的位 `0x1`（`1u << (RKG_SEG_APERTURE - 1u)`，`driver/ddi_ctx.c` 用 `C_ASSERT` 钉住）：`VidMmInitDmaPool` 要求段带 Aperture 标志，本适配器只有光圈段一个带该标志；就绪后上屏的主表面分配与光圈段自检都在这一段上完成。
- 本适配器只有一个节点。dxgkrnl 传 `NodeOrdinal = 0`；其他值驱动返回 `STATUS_INVALID_PARAMETER`。

### 本驱动看到的三种 flags

| 上下文 | `CreateContext.Flags` | 私有数据 |
|---|---|---|
| 普通上下文 | `0x4`（`VirtualAddressing`） | 104 B 的 `RKG_CTX_PRIV` |
| 空（GDI）上下文 | `0x6`（`GdiContext \| VirtualAddressing`） | 0 B |
| 系统上下文 | `0x5`（`SystemContext \| VirtualAddressing`） | 0 B |

- GDI 上下文建在 `GdiDevice` 设备上，设备 flags 为 `0x2`；上下文 flags 为 `0x6`，私有数据 0 B。开发板实测。
- 每次启动 dxgkrnl 只建一个系统上下文，建在第二个系统设备上，节点 0、affinity `0x1`。开发板实测。
- 系统上下文上的提交有两类：`Flags.Paging = 1` 的分页包，以及 `ContextSwitch = 1` 或 `DmaBufferSize = 0` 的空包。其他非分页提交驱动返回 `STATUS_NOT_SUPPORTED`（`RkgSubmitUser`）。
- 分页包是否只发给系统上下文：SDK 与 WDK 文档都没有写明（未查明，搜索过 `Flags.Paging`、`SystemContext`、`BuildPagingBuffer`）。驱动按约定执行，不看上下文种类；到达非系统上下文时每个上下文记一行 `W ddi: paging submission fence <n> on a non-system context <p> (kind <种类>, create flags <x>, …)`，句柄不是本适配器的上下文时只记第一次（`driver/ddi_submit.c` 的 `RkgPagingNoteContext`），不拒绝。上板确认这一行从不出现之后，再定是否改为拒绝。

### 句柄与生命周期

- `hContext` 对 dxgkrnl 不透明。驱动返回自己的指针后，dxgkrnl 在提交、销毁和 Escape 时原样传回；驱动必须自己校验有效性 `[SDK: d3dkmddi.h:1585]`。
- dxgkrnl 正常会先销毁上下文再销毁设备。驱动在 `DestroyDevice` 仍会把还挂在 `CtxList` 上的普通上下文和空上下文销毁，并记 `W` 日志。这条顺序是驱动的假设，未逐版本确认 `[推断]`。
- 系统上下文不在 `CtxList` 上，驱动不代它销毁；它的 `DestroyContext` 必须来自 dxgkrnl。

## Mali-G610 与 CSF 的组规则

- 本板 `csg_slot_count`、`cs_slot_count` 与每 CS 的工作寄存器、scoreboard 数见 [板上实测值 › GPU 与 CS 能力](../../../external/mali-g610/board.md#GPU%20与%20CS%20能力)。固件按 CSG 槽调度组，一个组占一个槽。
- 队列数、命令环大小与队列优先级的上限见 [CSF 固件格式与接口 › CS 接口与队列环](../../../external/mali-g610/firmware-csf.md#CS%20接口与队列环)；本驱动按 1..min(8, `cs_slot_count`)、环 4 KiB..64 KiB 的 2 的幂、优先级 0..15 校验（`RkgGroupCheckParams`）。
- 每个 CSG 槽的固件优先级建议互不相同：同优先级的不同组共用执行资源时可能死锁，固件不强制。驱动仍按组的优先级类别和槽号算唯一值，绑槽和离槽时重排；公式见[槽位调度与优先级](../slot-scheduling/README.md)。
- 组的 START、RESUME、TERMINATE 都是 CSG input 的状态请求，驱动最多等 100 ms ack；超时由复位处理。
- 组的挂起缓冲大小取自固件全局摘要；各内核缓冲的位置和大小见[内核缓冲与 tiler 堆](../../memory/kernel-buffers/design.md#地址来源)。
- 固件只认 CSG 槽和 CS，不认 dxgkrnl 的上下文对象。同一个组换槽后，队列门铃号改成"槽号 + 1"，挂起缓冲和接口页重新编程。

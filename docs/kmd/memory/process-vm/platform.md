# 进程地址空间的外部行为

## AS 与 MMU 寄存器

- 8 个地址空间槽、各寄存器偏移与 `AS_COMMAND` 的取值见 [GPU 寄存器 › MMU 与 AS 寄存器](../../../external/mali-g610/registers.md#MMU%20与%20AS%20寄存器)；AS0 固定给 MCU。
- `GPU_AS_PRESENT` 的期望值见 [开发板实测值 › GPU 与 CS 能力](../../../external/mali-g610/board.md#GPU%20与%20CS%20能力)；引擎启动时要求至少有一个用户 AS。
- 命令完成的轮询：前 2 ms 每 10 µs 一次，之后每 1 ms 一次；总超时 100 ms。
- 超时后驱动排复位，原因码 4（AS 命令超时）。
- 关闭 AS 时写 `TRANSTAB = 0`、`MEMATTR = 0`、`TRANSCFG = UNMAPPED(1)`，再 `UPDATE`。
- `AS_LOCKADDR` 的区间编码见 [GPU 页表格式 › AS 与 TLB](../../../external/mali-g610/paging.md#AS%20与%20TLB)；`driver/mcupt.c` 的 `McuPtLockRegion` 按它计算。

## MMU 中断

- MMU 中断的故障位与命令完成位见 [GPU 寄存器 › 三组中断寄存器](../../../external/mali-g610/registers.md#三组中断寄存器)。
- 故障状态字的位、访问类型与异常码见 [异常与故障码](../../../external/mali-g610/faults.md#MMU%20故障状态)。
- AS0 的故障表示 MCU 故障，驱动排整机复位（原因码 6），不按用户页错误上报。
- 用户 AS 的故障按 AS 号定位占用它的 VM。
- 处理一个 AS 故障前先清该位的中断清除位。

## MCU 窗口与 AS0

- MCU 内核窗口是 `[0x04200000, 0x08000000)`，共 31 个 2 MiB 块。
- AS0 的页表由 `mcupt.c` 建立，驱动私有。窗口里只放 MCU 的内核对象。
- 只有引擎 READY 或 RESETTING、AS0 已启用且硬件可用时，才改 AS0 的页表和寄存器。
- 引擎已停时拆 MCU 窗口映射要先拿控制锁，避免与固件卸载、重载并发。

## VidMm 与 dxgkrnl 的规则

- 用户进程页表与用户 GPU VA 归 VidMm，驱动只在 VidMm 给出的位置写 PTE，见[页表项与更新](../../../external/dxgkrnl/paging-segments.md#页表项与更新)。
- 预留区规则、页表更新模式和驱逐行为见[GPU 页表与分页操作的 platform.md](../page-tables/platform.md#vidmm-与-dxgkrnl-的规则)。
- 进程拆除时 VidMm 先回收用户映射（包括装预留项的 Level 1 表），再逐个 `DestroyContext`，最后 `DestroyProcess`，见[进程、上下文与销毁](../../../external/dxgkrnl/other.md#进程、上下文与销毁)。
- 因此 `DestroyProcess` 时可能仍有组在 CSG 槽上，AS 必须当场停止指向 VidMm 的页表。
- TDR 期间 dxgkrnl 仍会调 `CreateDevice`、`DestroyDevice`、`DestroyContext` 等 DDI，见[期间仍会来的调用](../../../external/dxgkrnl/tdr.md#期间仍会来的调用)。
- `SetRootPageTable` 对用户上下文会来，根表物理地址与项数随它给出，见[进程、上下文与销毁](../../../external/dxgkrnl/other.md#进程、上下文与销毁)。

## 开发板实测

| 项 | 值 |
|---|---|
| 用户 AS 总数 | 7（AS1～AS7） |
| 同时用到 AS7 | `bound: CSG 6 AS7`，根表来自 `SetRootPageTable` |
| AS 槽回收 | `AS1 recycled from vm 14 (seq 14) for vm 21 (seq 21)` |
| 用户 AS 页错误 | `AS1 fault ... addr=0x111000`，随后报 `DMA_PAGE_FAULTED` |
| AS0 页错误 | 未在开发板上触发过 |
| `AS_ACTIVE` 超时 | 未在开发板上触发过 |

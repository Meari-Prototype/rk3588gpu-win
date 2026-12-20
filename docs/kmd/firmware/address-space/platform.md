# 固件地址空间的外部规则

本文件写本模块的 AS0 用法与本板实测值。AS 寄存器与页表格式集中在 [GPU 页表格式](../../../external/mali-g610/paging.md) 和 [GPU 寄存器](../../../external/mali-g610/registers.md#MMU%20与%20AS%20寄存器)。

- 文档号：`KMD-FW-AS`。

## 地址空间寄存器

- 8 个地址空间槽、基址 `0x2400`、槽距 `0x40` 与各寄存器偏移见 [GPU 寄存器 › MMU 与 AS 寄存器](../../../external/mali-g610/registers.md#MMU%20与%20AS%20寄存器)；AS0 固定给 MCU。
- 本模块只操作 AS0。换根表与停用 AS 按 [MMU 与 AS 寄存器](../../../external/mali-g610/registers.md#MMU%20与%20AS%20寄存器)的 `UPDATE` 与 `AS_ACTIVE` 语义执行。
- 等待上限 100 ms；前 2 ms 每 10 µs 轮询一次，之后每 1 ms 一次。
- 64 位寄存器按 [GPU 寄存器 › 地址与访问](../../../external/mali-g610/registers.md#地址与访问)的方式访问。
- MMU 中断的完成与故障位见 [GPU 寄存器 › 三组中断寄存器](../../../external/mali-g610/registers.md#三组中断寄存器)。
- AS0 的页错误表示 MCU 出错，处理在[进程地址空间](../../memory/process-vm/platform.md)。

## 页表格式

- 格式、层数、索引位与描述符属性见 [GPU 页表格式 › 描述符格式](../../../external/mali-g610/paging.md#描述符格式)。
- 本板 `GPU_MMU_FEATURES` 的读数见 [板上实测值 › GPU 与 CS 能力](../../../external/mali-g610/board.md#GPU%20与%20CS%20能力)。

## `AS_MEMATTR`

- 值与按 MAIR 的换算见 [GPU 页表格式 › AS_MEMATTR](../../../external/mali-g610/paging.md#AS_MEMATTR)。
- 用户 AS 用同一个值。

## `AS_TRANSCFG`

- 值与字段见 [GPU 页表格式 › AS_TRANSCFG](../../../external/mali-g610/paging.md#AS_TRANSCFG)。

## 缓存一致性

- 本板不 coherent，页表遍历与缓存的处理见 [GPU 页表格式 › 缓存一致性](../../../external/mali-g610/paging.md#缓存一致性)；本驱动让池用 write-combine 或非缓存属性分配。
- 写 `AS_COMMAND` 之前做一次 `dsb`，见同节。

## MCU 地址空间

- MCU 地址空间与固件段的固定 VA 见 [GPU 页表格式 › MCU 地址空间](../../../external/mali-g610/paging.md#MCU%20地址空间)。
- shared 段（含全局接口）占 `[0x04000000, 0x04010000)`，其后为内核自动分配区，见 [GPU 页表格式 › MCU 地址空间](../../../external/mali-g610/paging.md#MCU%20地址空间)。
- 全局接口在 shared 段里的位置见 [板上实测值 › 固件与共享段](../../../external/mali-g610/board.md#固件与共享段)。
- 其后的 MCU 窗口范围见[进程地址空间 › platform.md](../../memory/process-vm/platform.md#MCU%20窗口与%20AS0)；窗口的分配与改表也归它。
- 本板固件需要装载 7 段，段跨度从 MCU VA 0 到 0x04010000；装载字节数见 [板上实测值 › 固件与共享段](../../../external/mali-g610/board.md#固件与共享段)。
- 池必须低于 4 GiB，因为 MCU 只寻址 4 GiB；描述符的输出地址另限 PA < 2^40。

## 本板实测

| 项 | 值 |
|---|---|
| 池 | `pa=0xefb31000`，4 MiB，`PAGE_WRITECOMBINE` |
| 表页 | 9 张（L0 1 张、L1 1 张、L2 1 张、L3 6 张），36 KiB |
| 页描述符 | 224 个 |
| 池用量 | 0xE9000 / 0x400000 |
| AS0 回读 | `transtab=0xefb31000 memattr=4c4c4c4c8c4c8f4c transcfg=00000000420001c6 status=0` |
| 段属性 | 代码段 `0x…0FC7`、数据段 `0x…0F47`、shared 段 `0x…0E43` |
| 建根表到 AS0 启用完成 | 约 4.7 ms；其中写三个寄存器到回读约 4.3 ms |

同一次上板的前两次装载为 11.7 ms、12.4 ms，第三次 11.9 ms；建根表到 AS0 回读占 7.5 与 7.6 ms，另一次上板为 4.7 ms。这些时间大半花在等 `AS_COMMAND UPDATE` 把 `AS_ACTIVE` 落回 0。

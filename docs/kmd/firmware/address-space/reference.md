# 固件地址空间的参考

本文件写这个模块实现的两个查询、池状态出现在哪些结构里，以及它产生的日志行。

- 文档号：`KMD-FW-AS`。

两个查询都是管理级加 Level 2：调用要带管理员进程创建的 `hDevice`，并置 `D3DKMT_ESCAPE.Flags.HardwareAccess`。否则返回 `STATUS_ACCESS_DENIED` 或 `STATUS_INVALID_PARAMETER`。

## `AS_DUMP`

读一个地址空间的 AS 寄存器，可选地在 CPU 侧走一遍驱动自己的 AS0 页表。

| 入口 | 值 |
|---|---|
| Escape | 0x80E |
| IOCTL | `IOCTL_RK3588GPU_AS_DUMP`（0x80E，`0x85882038`） |

入参 16 字节：

| 字段 | 含义 |
|---|---|
| `As` | 地址空间号 0～7，超出返回 `STATUS_INVALID_PARAMETER` |
| `Flags` | 只认 bit0 `RK3588GPU_AS_F_WALK`；其它位置位返回 `STATUS_INVALID_PARAMETER` |
| `Va` | 要走表的 GPU 或 MCU 虚拟地址 |

出参 120 字节：`AS_TRANSTAB`、`AS_MEMATTR`、`AS_LOCKADDR`、`AS_FAULTADDRESS`、`AS_TRANSCFG`、`AS_FAULTEXTRA`、`AS_FAULTSTATUS`、`AS_STATUS`、`MMU_INT_RAWSTAT`、`GPU_FAULT_STATUS`、`GPU_FAULT_ADDR`，以及走表得到的 `WalkPte[4]`、`WalkPhys`、`WalkLevels`。

- GPU 没由驱动上电时返回 `STATUS_DEVICE_NOT_READY`，寄存器不读。
- 走表只走 AS0 自己的表；`As` 取 1～7 时读的仍是用户 AS 的寄存器，但走表走 AS0。
- 未映射时 `WalkPhys` 为 0，`WalkLevels` 是停下前读过的级数。

## `MCU_READ`

按 MCU VA 读驱动为 MCU 映射的内存，走驱动自己的页表，不访问 GPU。

| 入口 | 值 |
|---|---|
| Escape | 0x80F |
| IOCTL | `IOCTL_RK3588GPU_MCU_READ`（0x80F，`0x8588203C`） |

入参与约束：

| 约束 | 违反时 |
|---|---|
| `HwState` 是 `FW_LOADED` 或 `FW_RUNNING` | `STATUS_DEVICE_NOT_READY` |
| `McuVa` 按 4 字节对齐 | `STATUS_INVALID_PARAMETER` |
| `Length` 为 4～65536 且是 4 的倍数 | `STATUS_INVALID_PARAMETER` |
| `McuVa + Length` 不超过 4 GiB | `STATUS_INVALID_PARAMETER` |
| 范围里每一页都已映射 | `STATUS_INVALID_ADDRESS` |

- 读之前先执行 `KeMemoryBarrier`，因为 GPU 写过这段内存。
- 每页查一次表，段与段之间物理上不连续。
- 逐 32 位 `volatile` 读，再拷进出参缓冲。

## 池状态出现在哪些结构里

| 结构 | 字段 |
|---|---|
| `GET_STATE`（Escape 0x800）的 Flags | bit0 表示池存在，bit4 表示池是 `PAGE_WRITECOMBINE` |
| `GET_STATE` 的 Flags | bit3 表示池因拆除失败被故意保留（`Leaked`），此后装载（`GpuOpFwLoad`）不再分池 |
| `GET_STATE` | `PoolPhys`、`PoolSize`、`PoolUsed`；`PtRootPhys` 是 AS0 根表，未建表时为 0。`PoolCpuVa` 恒为 0（池的内核虚拟地址只写在内核日志里） |
| 装载结果 `RK3588GPU_FW_LOAD_OUT`（`GpuOpFwLoad` 的出参） | `PtRootPhys`（AS0 根表，等于 `AS_TRANSTAB`）、`PoolUsed` |
| 装载结果的 `Section[i]` | `Phys` 为该段第一页物理地址 |

`GET_STATE` 的其余字段归[诊断类 Escape](../../diagnostics/diag-escapes/README.md)。

## 开关

本模块没有注册表开关。池的两档大小、地址上界与两档属性都是编译期常量。

## 日志行

| 级别 | 格式 | 含义 |
|---|---|---|
| `I` | `mem: pool cpu=%p pa=%016llx size=%08x attr=%s (contiguous, < 4 GiB)` | 池分到了；`attr` 是 `PAGE_WRITECOMBINE` 或 `PAGE_NOCACHE` |
| `W` | `mem: MmAllocateContiguousNodeMemory(%u KB, < 4 GiB, %s) returned NULL` | 这一档没分到 |
| `E` | `mem: pool pa=%016llx size=%x violates the 4 KiB / < 4 GiB contract; freed` | 池不满足对齐或地址上界，已释放 |
| `E` | `mem: no contiguous pool below 4 GiB (tried 4 MB and 2 MB, WC and NOCACHE)` | 四档都失败 |
| `W` | `mem: the previous pool was leaked after a failed teardown; not allocating another one (reboot)` | 更早的拆除失败，本次不再分池 |
| `D` | `mem: pool reset (0x%x bytes were in use)` | 池归零前还有用量 |
| `E` | `mem: %s: no room for %u pages (pool used 0x%x of 0x%x)` | 池剩余空间不够；`%s` 是 `pt` 或 `fw-secN` |
| `I` | `mem: %-8s cpu=%p pa=%016llx gva=%08x size=%08x` | 地址三元组；表页的 `gva` 打 `-` |
| `I` | `mem: free pool cpu=%p pa=%016llx` | 池已释放 |
| `W` | `mem: pool cpu=%p pa=%016llx deliberately NOT freed (teardown failed; the GPU may still write it)` | 拆除失败，池故意不释放 |
| `I` | `mmu: AS0 root (L0) pa=%016llx rc=%d` | 根表建好或失败 |
| `E` | `mmu: map va=%08x pa=%016llx size=%08x attr=%016llx failed rc=%d` | 写页描述符失败；`rc` 是 `MCUPT_E_*` |
| `E` | `vm: AS%u AS_ACTIVE bit stuck %s %s (AS_STATUS %08x after %u us; HwState %s, engine %ld, faulted %ld reason %u): the MMU is marked unresponsive and one reset is requested; later AS commands are skipped until the address spaces are rebuilt` | AS 命令前或命令后 100 ms 内 `AS_ACTIVE` 没归零；第一个 `%s` 是 `before`（命令前）或 `after`（命令后），第二个 `%s` 是命令名（`UPDATE`、`LOCK`、`UNLOCK`）。MMU 从此标记为无响应，直到全部 AS 重建 |
| `W` | `vm: AS%u %s skipped: the MMU has been unresponsive since AS%u got stuck %s %s (AS_STATUS %08x); nothing is written until the address spaces are rebuilt; later skipped AS commands are only counted` | MMU 已标记为无响应，这条 AS 命令没有等待、没有写寄存器，返回 `STATUS_IO_DEVICE_ERROR`（0xc0000185）；只写第一次 |
| `I` | `mmu: AS0 transtab=%016llx memattr=%016llx transcfg=%016llx, AS_COMMAND UPDATE` | 启用前写入的三个值，紧跟一次落盘 |
| `I` 或 `E` | `mmu: AS0 readback transtab=%016llx memattr=%016llx transcfg=%016llx status=%08x` | 启用后回读 |
| `I` 或 `E` | `mmu: AS0 -> UNMAPPED %s (status 0x%08x)` | 停用第一步（置 UNMAPPED 并 `UPDATE`）的结果；`%s` 是 `done` 或 `FAILED` |
| `I` | `mmu: AS0 disable: flush caches (GPU_CMD %08x) done, status %08x` | 停用第二步（UNMAPPED 之后清缓存）完成 |
| `E` | `mmu: AS0 disable: flush caches (GPU_CMD %08x) TIMEOUT after %u ms, rawstat %08x status %08x` | 停用第二步超时；AS0 已停用，缓存没有确认写回 |
| `I` | `fw: %u L3 pages mapped, %u table pages, pool used 0x%x of 0x%x (%s)` | 建表汇总；`%s` 是 `WC` 或 `NOCACHE` |

`mmu: AS0 ...` 与 `mem:` 两类行由本模块产生；两行 `vm: AS%u ...` 由 `driver/vm.c` 的 `GpuDevAsSendCmd` 写出，AS0 与用户 AS 的命令都经过它；`fw: secN ...` 由[固件读取与解析](../loading/README.md)产生。

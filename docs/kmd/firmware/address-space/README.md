---
id: KMD-FW-AS
title: 固件地址空间
paths:
  - driver/mcupt.c
  - driver/mcupt.h
  - driver/mmu.c
  - driver/mem.c
  - driver/fw.c
---
# 固件地址空间

本模块给 MCU 建它自己的地址空间 AS0：四级页表由驱动生成，固件段和页表页都放在同一块连续物理内存池里。

内核对象映进 MCU 窗口走的是同一套页表，但分配、加锁与回滚归 [进程地址空间](../../memory/process-vm/README.md)；AS0 的页错误也归它处理。本模块只管 AS0 的页表与固件段的连续池。

## 职责

- 负责：生成 AS0 的四级 4 KiB 页表，按需分配表页，写表描述符与页描述符。
- 负责：启用 AS0：写 `AS_TRANSTAB`、`AS_MEMATTR`、`AS_TRANSCFG`，发送 `AS_COMMAND UPDATE`，等待 `AS_ACTIVE` 归零。
- 负责：停用 AS0：清 `AS_TRANSTAB` 与 `AS_MEMATTR`，把 `AS_TRANSCFG` 置为 UNMAPPED，发送 UPDATE 并等完成，再清 GPU 缓存。
- 负责：管理连续物理内存池的分配、按 4 KiB 页顺序发页、清零、按物理地址反查 CPU 指针与释放。
- 负责：走表查询、把一页之内的 MCU VA 换算成 CPU 指针，以及 `AS_DUMP`、`MCU_READ` 两个只读查询。
- 不负责：固件文件的读取、各段的大小与标志，归 [固件读取与解析](../loading/README.md)。
- 不负责：内核对象映进 MCU 窗口时的窗口区间分配、`LOCK`/`UNLOCK`、失败回滚与 AS0 页错误，归 [进程地址空间](../../memory/process-vm/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 连续内存池 | `KMD-FW-AS-POOL` | 分配一块 4 KiB 对齐、低于 4 GiB 的连续内存，按 4 KiB 页顺序发页并清零，按物理地址反查 CPU 指针，整池释放 | `driver/mem.c` 的 `GpuPoolAlloc`、`GpuPoolAllocPages`、`GpuPoolReset`、`GpuPoolPaToVa`、`GpuPoolFree` |
| 页表与描述符 | `KMD-FW-AS-PT` | 四级页表的建表、逐页映射、属性模板、走表、核对映射、运行中改单个页描述符、故障位判读 | `driver/mcupt.c` 的 `McuPtInit`、`McuPtMap`、`McuPtAttr`、`McuPtWalk`、`McuPtVerify`、`McuPtFaultDecode`、`McuPtSetPte`、`McuPtClearPte`、`McuPtMemattrFromMair`、`McuPtTranscfg`、`McuPtLockRegion` |
| AS0 启停与查询 | `KMD-FW-AS-AS0` | 建根表并启用 AS0、置 UNMAPPED、MCU VA 换算、`AS_DUMP` 与 `MCU_READ` | `driver/mmu.c` 的 `GpuMmuInit`、`GpuAs0Enable`、`GpuAs0Disable`、`GpuMcuVaToCpu`、`GpuQueryAsDump`、`GpuQueryMcuRead` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/mcupt.c`、`driver/mcupt.h` | 页表纯逻辑：索引、表描述符、页描述符、四个属性模板、走表、`AS_MEMATTR` 与 `AS_TRANSCFG` 的换算 |
| `driver/mmu.c` | 表页来源（池）、建根表、AS0 启用与停用、MCU VA 换算、`AS_DUMP` 与 `MCU_READ` |
| `driver/mem.c` | 连续池的分配、发页、清零、物理地址反查、释放、归零 |
| `driver/fw.c` | 调用者：建表、逐段映射、启用 AS0；细节见[固件读取与解析](../loading/README.md)、[固件重载](../reload/README.md) |

`mcupt.c` 与驱动一起编进主机自测，因此不引用内核头文件；表页由回调提供。

## 依赖

- 被固件装载调用：分配池、建根表、逐段发页与映射、启用 AS0。
- 被固件卸载与拆除调用：把 AS0 置为 UNMAPPED 后清缓存，两步都成功才释放池。
- 被复位路径调用：AS0 未启用时重新启用；失败时置回 UNMAPPED 或进入 `BROKEN`。
- 被[进程地址空间](../../memory/process-vm/README.md)调用：`McuPtSetPte`、`McuPtClearPte` 修改 MCU 窗口的页。
- 被诊断入口调用：`AS_DUMP`（0x80E）、`MCU_READ`（0x80F），以及同名 IOCTL。
- 下层：连续内存来自 `MmAllocateContiguousNodeMemory`。
- 页表描述符常量被[GPU 页表与分页操作](../../memory/page-tables/README.md)复用。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 页表结构与属性、池的分配规则、建表与启停流程、失败处理、并发规则、设计选择 |
| [reference.md](reference.md) | `AS_DUMP` 与 `MCU_READ` 的参数与错误、池状态的对外字段、日志行 |
| [platform.md](platform.md) | 本模块的 AS0 用法、MCU 地址空间与窗口、本板实测值；AS 寄存器与页表格式见外部文档 |
| [testing.md](testing.md) | 主机自测、开发板判据、验证记录、未覆盖项 |
| [troubleshooting.md](troubleshooting.md) | 池与 AS0 的常见日志与处理 |

## 术语

| 术语 | 指代 |
|---|---|
| AS0 | 第 0 号地址空间，固定给 MCU 用 |
| MCU | GPU 上的固件处理器，本板是 Cortex-M7 |
| MCU VA | 固件看到的虚拟地址，范围 `[0, 4 GiB)` |
| 池 | 一块 4 KiB 对齐、物理地址连续且低于 4 GiB 的内存，固件段与表页都从这里按页发 |
| 表页 | 页表所在的一页 4 KiB；L0 是根表 |
| 表描述符 | 指向下一级表的描述符，低两位 `0b11` |
| 页描述符 | L3 里指向一页的末端描述符，低两位 `0b11` |
| `AS_TRANSTAB` | AS 的根表物理地址寄存器 |
| UNMAPPED | `AS_TRANSCFG` 的地址模式 0x1，表示这个 AS 不解码任何地址 |

# GPU 寄存器

本文件记 Mali-G610 的 GPU_CONTROL、JOB_CONTROL 与 MMU 寄存器，以及三组中断寄存器和复位对它们的影响。偏移按 panthor 的定义改写成绝对偏移，自 GPU 的 MMIO 窗口基址起计算。

- 文档号：`EXT-MALI-REG`。

## 地址与访问

- GPU 的 MMIO 窗口从 `0xFB000000` 起，长 `0x200000`。窗口声明在 `acpi/gpu0-ssdt.asl` 的 `_CRS`。
- 64 位寄存器分两次 32 位访问；写先低字后高字，读也分低字、高字两次；计数器类寄存器例外，见 [64 位计数器的读法](#64%20位计数器的读法)。
- 寄存器偏移收在 `driver/regs.h`，下表只列常用的。

## GPU_CONTROL

| 偏移 | 寄存器 | 含义 | 依据 |
|---|---|---|---|
| `0x000` | `GPU_ID` | 型号与版本 | — |
| `0x004` | `GPU_L2_FEATURES` | L2 能力，含切片与缓存行大小 | — |
| `0x014` | `GPU_MMU_FEATURES` | MMU 能力；低字节是 VA 位数，次低字节是 PA 位数 | — |
| `0x018` | `GPU_AS_PRESENT` | 存在的地址空间位图 | — |
| `0x020` | `GPU_INT_BASE` | GPU 中断组 | — |
| `0x030` | `GPU_CMD` | 命令寄存器，编码见下节 | — |
| `0x034` | `GPU_STATUS` | 引擎状态 | — |
| `0x03C` | `GPU_FAULT_STATUS` | GPU 故障状态 | — |
| `0x040` | `GPU_FAULT_ADDR` | GPU 故障地址，64 位 | — |
| `0x088` | `GPU_TIMESTAMP_OFFSET` | 时间戳计数器的偏移值，64 位 | `[参考: linux/panthor/panthor_gpu_regs.h:72]` |
| `0x090` | `GPU_CYCLE_COUNT` | GPU 的周期计数，64 位 | `[参考: linux/panthor/panthor_gpu_regs.h:73]` |
| `0x098` | `GPU_TIMESTAMP` | GPU 时间戳计数，64 位 | `[参考: linux/panthor/panthor_gpu_regs.h:74]` |
| `0x100` | `GPU_SHADER_PRESENT` | 存在的着色器核，64 位 | — |
| `0x140` | `GPU_SHADER_READY` | 着色器核就绪，64 位 | — |
| `0x160` | `GPU_L2_READY` | L2 就绪，bit0 = 1 表示已上电 | — |
| `0x1A0` | `GPU_L2_PWRON` | 写 1 的 L2 切片上电，64 位 | — |
| `0x1E0` | `GPU_L2_PWROFF` | 写 1 的 L2 切片下电，64 位 | — |
| `0x220` | `GPU_L2_PWRTRANS` | 正在转换的 L2 切片，64 位 | — |
| `0x304` | `GPU_COHERENCY_PROTOCOL` | 一致性协议；31 = 无一致性 | — |

## 64 位计数器的读法

- 计数器类寄存器要按高-低-高读：先读高字、再读低字、再读高字，两次高字读数不同则重新读取 `[参考: linux/panthor/panthor_device.h:670-679]`。
- 普通 64 位寄存器的两次读不够：低字在两次读之间进位时，拼出的值会相差 2^32。上游因此改用循环读法 `[推断]`。
- `GPU_TIMESTAMP` 的 1 个计数是 1 个 `CNTFRQ` 周期：上游 panthor 把 `arch_timer_get_cntfrq()` 的值作为这个计数器的频率报告给用户态 `[参考: linux/panthor/panthor_drv.c:832-840]`。本板 `CNTFRQ` 是 24 MHz，见 [board.md](board.md#固件与共享段)。

## GPU_CMD 的编码

命令写成 `类型 | 载荷 << 8`。

| 命令 | 值 | 含义 | 依据 |
|---|---|---|---|
| 软复位 | `0x101` | 复位 GPU 自身逻辑 | — |
| GPU 内部硬复位 | `0x201` | 同一条通路发出的复位 | — |
| 清缓存 | `0x00003304` | L2 与 LSC 做 clean+invalidate，其它缓存（只读的 L1 缓存）不动。载荷第 8～11 位是其它缓存的做法，取 `2` 时为 `0x00023304`（其它缓存只 invalidate），本驱动不用 | `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:651]` |

- 复位完成由 GPU 中断 bit8 报告，清缓存完成由 bit17 报告。
- 电源状态变化由 bit9、bit10 报告；L2 上电时硬件自动置起这两位 `[参考: linux/panthor/panthor_gpu_regs.h:37-38]`（开发板实测）。

## L2 与一致性

- L2 上电前必须先写 `GPU_COHERENCY_PROTOCOL`。本板没有 DMA 一致性，31 表示 NONE。
- L2 上电的顺序：先写协议，等 `L2_PWRTRANS` 清，再写 `L2_PWRON`，等 `L2_READY` bit0 置 1。
- 下电写 `L2_PWROFF`，等 `L2_PWRTRANS` 与 `L2_READY` 都变为 0。

## 三组中断寄存器

每组四个寄存器，步长 4 字节：

| 偏移 | 名称 | 行为 |
|---|---|---|
| `+0x0` | `INT_RAWSTAT` | 未屏蔽的原始状态，只读；可以软件置位 |
| `+0x4` | `INT_CLEAR` | 写 1 清对应的原始位 |
| `+0x8` | `INT_MASK` | 读写；1 = 该位可以拉高电平线 |
| `+0xC` | `INT_STAT` | 只读，等于 `RAWSTAT & MASK` |

| 组 | 基址 |
|---|---|
| GPU | `0x020` |
| JOB | `0x1000` |
| MMU | `0x2000` |

- 三条线是电平触发；写 `INT_CLEAR` 清源后线才落下。

GPU 路的位 `[参考: linux/panthor/panthor_gpu_regs.h:37-38]`：

| 位 | 名称 | 含义 |
|---|---|---|
| bit0 | `GPU_IRQ_FAULT` | GPU 故障 |
| bit1 | `GPU_IRQ_PROTM_FAULT` | 保护模式故障 |
| bit8 | `GPU_IRQ_RESET_COMPLETED` | 复位完成 |
| bit9 | `GPU_IRQ_POWER_CHANGED` | 电源状态变化 |
| bit10 | `GPU_IRQ_POWER_CHANGED_ALL` | 全部电源状态变化 |
| bit17 | `GPU_IRQ_CLEAN_CACHES_COMPLETED` | 清缓存完成 |

- JOB 路 bit31 是 `GLOBAL_IF`，表示全局接口的 req/ack 变化；启动完成信号见 [CSF 固件格式与接口 › MCU 控制与状态](firmware-csf.md#MCU%20控制与状态)。bit0～bit30 是 CSG 的事件位。
- MMU 路低 16 位是 AS n 的故障位，bit16～bit31 是命令完成。

## MMU 与 AS 寄存器

- 每个 AS 一组寄存器，基址 `0x2400`，槽间距 `0x40`；共 8 个 AS，AS0 固定分配给 MCU。

| 偏移 | 寄存器 | 说明 | 依据 |
|---|---|---|---|
| `+0x00` | `AS_TRANSTAB` | 根表物理地址，64 位 | — |
| `+0x08` | `AS_MEMATTR` | 内存属性，64 位 | — |
| `+0x10` | `AS_LOCKADDR` | 锁定的地址区间，64 位 | — |
| `+0x18` | `AS_COMMAND` | 0 NOP、1 UPDATE、2 LOCK、3 UNLOCK | — |
| `+0x1C` | `AS_FAULTSTATUS` | 故障状态，编码见 [faults.md](faults.md) | — |
| `+0x20` | `AS_FAULTADDRESS` | 出错的 GPU VA，64 位 | — |
| `+0x28` | `AS_STATUS` | bit0 = `AS_ACTIVE` | — |
| `+0x30` | `AS_TRANSCFG` | 地址转换配置，64 位 | — |
| `+0x38` | `AS_FAULTEXTRA` | 附加故障信息，64 位 | — |

- 换根表、停用 AS 都要发 `AS_COMMAND UPDATE`，并等 `AS_ACTIVE` 变为 0。

## 复位对寄存器的影响

- 复位清三组 `INT_MASK`。
- 复位清 AS0 的 `TRANSTAB` 与 `TRANSCFG`，页表内容本身还在 DRAM。
- 复位后 L2 掉电，MCU 取指前必须重新上电。

## 术语

| 术语 | 定义 |
|---|---|
| AS | GPU 的地址空间槽。AS0 分配 MCU，AS1～AS7 分配用户进程 |
| `GLOBAL_IF` | JOB 中断 bit31，固件事件位 |
| 门铃寄存器 | 主机通知固件取环或重新检查状态的寄存器，见 [firmware-csf.md](firmware-csf.md) |

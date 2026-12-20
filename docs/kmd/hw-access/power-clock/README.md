---
id: KMD-HW-PWR
title: 上电与时钟
paths:
  - driver/hw.c
  - driver/gpuclk.h
  - driver/regs.h
  - driver/acpi.c
---
# 上电与时钟

本模块经 PMU 与 CRU 把 GPU 从断电、门控状态带到能访问寄存器，并在每次上电前把运行频率写进 CRU。GPU 域在开机时是断电的，上电序列由驱动自己做。

## 职责

- 映射两个常开域：PMU `0xFD8D8000`、CRU `0xFD7C0000`，各 `0x1000` 字节，非缓存映射。
- 开机与每次上电前记一份只读快照：GPU 域状态、CRU 的分频、门控、复位位。
- 上电六步：写频率、开四个门控、PMU 上电、撤总线空闲、四项前置检查、第一次读 GPU 寄存器并核对五个特征值。
- 下电三步：请求总线空闲、断电、关四个门控。
- 第一次读 GPU 寄存器之前的四项前置检查。
- 设频率的纯逻辑：表项、PLL 解码、CPLL 核对、写入顺序、读回后计算出的实际频率。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 常开域与可访问性判定 | `KMD-HW-PWR-REG` | 两个常开域的映射与解除、只读快照、四项前置检查、PMU 与 CRU 的偏移与写值 | `driver/hw.c` 的 `GpuMapPhys`、`GpuMapAlwaysOn`、`GpuUnmapAll`、`GpuLogSnapshot`、`GpuSrcMhz`、`GpuPrecheck`；`driver/regs.h` 的 PMU1 与 CRU 两段 |
| 上电与下电序列 | `KMD-HW-PWR-SEQ` | P2～P5 的上电步骤、三步下电、轮询与超时回退、ACPI 路径分发 | `driver/hw.c` 的 `GpuPowerSeqOn`、`GpuPowerSeqOff`、`GpuPollReg`、`GpuPoll32`、`GpuSleepMs`；`driver/acpi.c` 的 `GpuOpPowerOn`、`GpuPowerDown` |
| 频率选择与写入 | `KMD-HW-PWR-CLK` | 五档频率表、PLL 解码、CPLL 核对、分频与选源的写入顺序、读回后的实际频率 | `driver/gpuclk.h` 的 `GpuClkTable`、`GpuClkFind`、`GpuClkPick`、`GpuClkPllKhz`、`GpuClkCpllOk`、`GpuClkDivFirst`；`driver/hw.c` 的 `GpuClockSelect`、`GpuClockLogActual` |

## 边界

| 不管什么 | 归谁管 |
|---|---|
| 选哪个频率、注册表 `GpuClockMHz` 怎么解释、表外值怎么处理 | [频率选择](../../power/clock-rate/README.md) |
| 频率与电压的配合、调频时机 | [动态电压频率调整](../../power/dvfs/README.md) |
| 软复位、CRU 硬复位、L2 上下电、清 GPU 缓存 | [复位与缓存维护](../reset-cache/README.md) |
| 三路中断的连接、ISR 与 DPC 的分派 | [中断与 DPC](../interrupts/README.md) |
| 何时上电、何时下电（启停与电源状态的 DDI 流程） | [启停与电源状态](../../lifecycle/start-stop/README.md) |
| GPU 寄存器（`0xFB000000` 起）的读写 | 各功能模块；本模块只保证它们能访问 |
| MCU 启动、固件段映射 | [MCU 启动](../../firmware/mcu-boot/README.md) |

芯片电压不由本模块改。电压由 UEFI 设定后不再改，见 [外部文档的电压一节](../../../external/mali-g610/power-clock.md#电压)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/hw.c` | 常开域映射、快照、前置检查、上电与下电序列、轮询、选频入口、实际频率日志 |
| `driver/gpuclk.h` | 选频表、`GpuClkPick`、PLL 解码、CPLL 核对、分频与源的写入顺序（纯逻辑，主机可编） |
| `driver/regs.h` | PMU 与 CRU 的偏移、写值与掩码 |
| `driver/acpi.c` | 上电入口 `GpuOpPowerOn` 与下电入口 `GpuPowerDown`，含 ACPI 对照路径 |

## 依赖

- 被 `GpuBringupLocked` 调用：bringup 的第一步是上电，每次 D0 都重做。
- 被 `GpuQuiesce` 调用：GPU 停下、缓存写回、AS0 停用、L2 下电之后才下电。
- 被 `GpuHwUpLocked` 调用：温重启先上电，再软复位、L2 上电、重拷段。
- 依赖 ACPI 只给 GPU 的 MMIO 与中断资源：PMU 与 CRU 不在 `_CRS` 里，由驱动按固定地址自己映射。

## 本目录文件

- `design.md`：三个微模块的步骤、判定与超时、失败回退、调用时机与 IRQL、设计选择。
- `platform.md`：本模块的用法与开机状态；PMU/CRU 的寄存器、开机读数与电压见外部文档。
- `reference.md`：日志行的含义、诊断入口。
- `testing.md`：主机自测与开发板判据、验证记录。

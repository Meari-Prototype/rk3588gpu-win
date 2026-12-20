# 中断与 DPC 的硬件与系统事实

本文件留三根中断线的资源映射、本模块的用法与开发板实测值。三组中断寄存器、位定义与屏蔽语义见 [GPU 寄存器](../../../external/mali-g610/registers.md#三组中断寄存器)；向量与屏蔽值的实测见 [板上实测值](../../../external/mali-g610/board.md#中断)。

VOP2 的第 4 根中断线见[垂直同步中断的 platform.md](../../../display/scanout/vsync/platform.md)，用户 AS 的 MMU 故障位含义见[进程地址空间的 MMU 中断](../../memory/process-vm/platform.md#MMU%20中断)，本文件不复述。

## 中断线与资源

- GPU 占三条独立的线：job、mmu、gpu。
- GSIV 依次是 124、125、126，等于 GIC SPI 92、93、94 加 32。
- 三条都是 `Level`、`ActiveHigh`、`Exclusive`。
- `_CRS` 的顺序就是驱动认中断的索引顺序：job 0、mmu 1、gpu 2。
- `_CRS` 里还有第 4 条 GSIV 188（SPI 156），给 VOP2。它不进 `Irq[]`，只登记资源信息。
- GPU 的 MMIO 窗口是 `0xFB000000`，长 `0x200000`；三组中断寄存器都在这个窗口里。
- 中断由 dxgkrnl 连接，驱动不建中断对象；驱动只提供两个回调。
- 驱动得到的是翻译后的资源表，记下的是翻译后的向量与 IRQL，不是 ACPI 里的 GSIV。

## 本模块的用法

ISR 与 DPC 的原型、IRQL、能调用的例程与中断资源的来源见 [中断与 DPC 的系统规则](../../../external/dxgkrnl/README.md#中断与%20DPC%20的系统规则)。下面只写本模块的用法。

- GPU 路只开 `FAULT`、`PROTM_FAULT`、`RESET_COMPLETED`、`CLEAN_CACHES_COMPLETED`，掩码 `0x00020103`；JOB 路全开；MMU 路只开 AS0 故障，用户 AS 在 VM 启用时加位。
- ISR 读到 `INT_STAT` 非 0 后写 `INT_CLEAR`。电平触发与清源的原因见 [GPU 寄存器 › 三组中断寄存器](../../../external/mali-g610/registers.md#三组中断寄存器)。
- IRQ_TEST 用软件置位 `INT_RAWSTAT` 测中断通路（job 路 bit0，mmu 路 bit16），可软件置位的位见 [GPU 寄存器 › 三组中断寄存器](../../../external/mali-g610/registers.md#三组中断寄存器)。
- 复位后三组 `INT_MASK` 需要重写，见[复位与缓存维护](../reset-cache/platform.md)。
- ISR 只读 `INT_STAT`、清位、记位并排 DPC。与 ISR 共享的 `HwOn` 等标志在 `DxgkCbSynchronizeExecution` 的同步例程里改。
- DPC 末尾调 `DxgkCbNotifyDpc`。

## 引擎启动后的屏蔽值

引擎启动后三组 `INT_MASK` 的数值见 [板上实测值 › 中断](../../../external/mali-g610/board.md#中断)。

## 开发板实测值

翻译后的向量、IRQL、三路触发延迟与引擎启动后的屏蔽值见 [板上实测值 › 中断](../../../external/mali-g610/board.md#中断)。本模块自己的观察：

| 项目 | 值 |
|---|---|
| 与 GSIV 的关系 | 三个翻译后的向量都不等于 ACPI 的 GSIV，登记时各记一行 `W`，功能不受影响 |
| 适配器级 `NotOurs` | 三路触发之后增量为 0 |
| 启动后未经触发 | job 已认领 1 次（具体位未记），mmu 与 gpu 都是 0，DPC 1 次 |
| 引擎运行时的 MMU 路触发 | 触发 bit16 可以置位，日志为 `trigger bit 00010000 … fired=1` |
| 固件装载之后的 MMU `INT_RAWSTAT` | 写 AS0 的 `AS_COMMAND UPDATE` 之后 bit16 置上并一直保持；同时 `AS_STATUS`、`AS0 FAULTSTATUS`、`GPU_FAULTSTATUS` 都为 0，MCU 启动与 PING 正常 |

## MMU 中断的第 16～31 位

- `MMU_INT` 的第 0～15 位是 AS n 的页错误，第 16～31 位是 AS n 的命令完成（`REQ_COMPLETE`），不是故障，也不是总线错误 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:655-659 panthor_mmu_fault_mask() 的原文注释 "Bits 16 to 31 mean REQ_COMPLETE."]。上表最后一项的开发板实测与此一致。
- CSF GPU 的总线错误由 `GPU_FAULTSTATUS` 报告 [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/device/backend/mali_kbase_device_hw_csf.c:62-84]。kbase 的 `MMU_BUS_ERROR(n)` 只在非 CSF 的 GPU 上使用 [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mmu/mali_kbase_mmu_hw_direct.c:632-635]。
- 驱动按 `AS_STATUS` 轮询等 AS 命令完成，不使用第 16～31 位；DPC 与调度线程只取第 0～15 位。
- IRQ_TEST 的 MMU 路因此用 bit16（AS0 的命令完成位）触发，引擎运行时同样可以执行，触发不会被当成故障。上表"引擎运行时的 MMU 路触发"一项是同一触发位的实测，行为见 [reference.md 的 IRQ_TEST 一节](reference.md#Escape%200x808%20IRQ_TEST)。

---
id: KMD-HW-RST
title: 复位与缓存维护
paths:
  - driver/hw.c
  - driver/reset.c
  - driver/fw.c
  - driver/regs.h
  - driver/rk3588gpu.h
---
# 复位与缓存维护

本模块把 GPU 的复位和缓存维护做成四条可以单独调用的硬件序列：GPU 命令复位、CRU 复位线硬复位、L2 上电与下电、清 GPU 缓存。上层的复位流程按需要组合它们。

## 职责

- 发 GPU 命令 `0x101`（软复位），等复位完成位。`GPU_CMD = 0x201`（GPU 内部硬复位）由同一个函数支持，当前没有调用者。
- 经 CRU 常开域脉冲 `SRST_GPU`，走不依赖 GPU 命令通路的硬复位。
- 给 L2 切片上电、下电，等 `L2_READY` 与 `L2_PWRTRANS`。
- 发清缓存命令 `0x00003304`，等清缓存完成位。
- 收拾复位带来的副作用：重写被复位清掉的中断屏蔽、把 AS0 记成未启用、改 `HwState`。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 复位何时触发、TDR 的两个 DDI 与状态机 | [TDR 复位与重启](../../recovery/tdr/README.md) |
| 复位后重装固件、重新启动 MCU | [固件重载](../../firmware/reload/README.md) |
| 中断屏蔽各位的含义、ISR 与 DPC | [中断与 DPC](../interrupts/README.md) |
| PMU 与 CRU 的上电、门控、频率 | [上电与时钟](../power-clock/README.md) |
| 用户地址空间的关闭、页表失效与刷新 | [进程地址空间](../../memory/process-vm/README.md) |
| 拆除与下电顺序、`HwState` 的完整状态机 | [设备生命周期](../../lifecycle/README.md) |
| 失败现场的完整寄存器清单与计数器 | [诊断计数与故障注入](../../diagnostics/counters-fault-injection/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/hw.c` | `GpuGpuReset`、`GpuCruHardReset`、`GpuL2Power`、`GpuFlushCaches`；清缓存的设备级实现 `GpuDevFlushCaches`、`GpuDevFlushCachesLocked`；`GpuOpL2Power` 包装；`GpuDumpState` 的失败现场 |
| `driver/reset.c` | 调度线程的慢复位：改状态、屏蔽、调用本模块序列、按成败复位屏蔽 |
| `driver/fw.c` | `GpuFwResetHalt` 组合清缓存、软复位与 L2 上电三条序列；`GpuOpReset` 包装（第 0 段操作，上电 bringup 时调） |
| `driver/regs.h`、`driver/rk3588gpu.h` | 寄存器偏移、命令字、超时、64 位读写助手 |

## 依赖

- 依赖 `driver/hw.c` 自己的 `GpuWaitIrq`、`GpuArmWait`、`GpuPoll32`；`GpuSetHwOn` 与 `GpuReprogramMasks` 处理 `HwOn` 和三组屏蔽。
- 依赖驱动共用的日志与现场导出 `GpuLog`、`GpuLogPersist`、`GpuDumpState`。
- 被依赖：`driver/fw.c` 的 `GpuFwResetHalt` 依次调本模块的清缓存、软复位与 L2 上电三条序列；停接口与停 MCU 由 `driver/fw.c` 自己做。`GpuOpFwStart` 另调清缓存。序列的步骤见[固件重载](../../firmware/reload/design.md)。
- 被依赖：`driver/ddi_tdr.c` 的 TDR 两段在独占窗口里调 `GpuFwResetHalt`，软复位超时后补一次 CRU 硬复位。TDR 流程本身不在本模块。
- 被依赖：`driver/device.c` 的上电 bringup 与拆除；`driver/reset.c` 的慢复位；`driver/vm.c` 的 AS 刷新用的是同一套寄存器动作。

## 限制

- Escape 0x806 `RESET` 与 0x807 `L2_POWER` 恒返回不支持：这两个码在码表层就拦掉，`gpudiag reset` 与 `gpudiag l2` 走 Escape 时得到该结果。
- `GPU_CMD = 0x201` 没有执行路径：`GpuOpReset` 只在 `Type` 为 `RK3588GPU_RESET_HARD` 时发它，而唯一能传这个参数的 Escape 码恒返回不支持。
- CRU 硬复位只在 TDR 的软复位超时之后执行一次，板上没有触发过。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 四条序列的步骤、顺序理由、调用者的状态与加锁约定、设计选择。 |
| [reference.md](reference.md) | 导出函数、前提状态、返回值、日志行。 |
| [platform.md](platform.md) | 本模块的命令与超时处理、CRU 复位线用法、开发板实测值；寄存器编码见外部文档。 |
| [testing.md](testing.md) | 开发板测试方法与验证记录。 |
| [troubleshooting.md](troubleshooting.md) | 现象、原因、检查方法、处理。 |

## 术语

| 术语 | 指代 |
|---|---|
| 软复位 | `GPU_CMD = 0x101`，只复位 GPU 自身逻辑，不动 CRU 与电源 |
| GPU 内部硬复位 | `GPU_CMD = 0x201`，同一命令通路发出的复位 |
| CRU 硬复位 | 脉冲 CRU 的 `SRST_GPU` 复位线，范围比软复位大，不需要 GPU 命令通路 |
| L2 | Mali 的二级缓存切片；MCU 取指和页表遍历都要经过它 |
| 清缓存 | `GPU_CMD = 0x00003304`：L2 与 LSC 做 clean+invalidate，其它缓存（只读的 L1 缓存）不动，与 panthor 的地址空间停用、改页表后解锁区域相同 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:651] |
| 慢复位 | 调度线程里执行的整段复位流程，固件要重装并重启 MCU |

# 复位与缓存维护的平台规则

本文件留本模块的复位顺序、超时处理与开发板实测值。GPU_CMD 的编码与 L2 寄存器见 [GPU 寄存器](../../../external/mali-g610/registers.md)；超时的来源见下节。

## GPU 命令

- 命令写在 `GPU_CMD`（GPU 控制区 +0x030）。本模块发三种：软复位 `0x101`、GPU 内部硬复位 `0x201`、清缓存 `0x00003304`。
- 完成由 GPU 中断报告：bit8 是复位完成，bit17 是清缓存完成。
- 复位会把三组 `INT_MASK` 清零，复位之后必须按记录重写。

## L2 与一致性

- L2 的寄存器与上下电顺序见 [GPU 寄存器 › L2 与一致性](../../../external/mali-g610/registers.md#L2%20与一致性)。
- 本板没有 DMA 一致性，协议固定写 31。
- 64 位寄存器先写低字后写高字，读也按低字、高字两笔。
- 就绪判定只看 bit0。上游 panthor 用 `(mask & val) == val`，本驱动不用。
- 失败取证的寄存器：`GPU_STATUS`（`0x034`）、`GPU_SHADER_READY`（`0x140`）。

## CRU 的复位线

- 寄存器 `CRU_SOFTRST_CON66`，偏移 `0xB08`；bit4 = `SRST_GPU`，1 表示复位。
- 置位写法 `0x00100010`：高 16 位写使能加 bit4。
- 清位写法 `0x00100000`，脉冲宽度 10 µs。
- 同寄存器的其它位是 bit5 `SYS_GPU`、bit8～12 `NIU`、bit14 `P_GPU_NIU`，驱动不访问。只有 bit4 核实过，其余是假设 [推断]。

CRU 与 PMU 都在常开域，GPU 电源域关着也能读写。驱动在 `StartDevice` 把这两个窗口映射好，一直用到拆除。

## 超时来源

| 项 | 值 | 来源 |
|---|---|---|
| 软复位与 GPU 内部硬复位 | 100 ms | panthor 的 `panthor_gpu_soft_reset` |
| 清缓存 | 100 ms | panthor 的 `panthor_gpu_flush_caches` |
| L2 上电与下电 | 20 ms | panthor 的 `panthor_gpu_l2_power_on`、`panthor_gpu_l2_power_off` |

超时后一律判失败，不重试；只有 TDR 路径在软复位超时后补一次 CRU 硬复位。

## 本板实测

以下都在开发板上实测。软复位与 L2 上电的硬件耗时见 [板上实测值 › 耗时](../../../external/mali-g610/board.md#耗时)。

| 项 | 实测值 |
|---|---|
| L2 下电 | `l2: power off done: L2_READY 00000000 L2_PWRTRANS 00000000 SHADER_READY 00000000` |
| 清缓存 | 引擎态清缓存时常见 `irq gpu 0x00020000`，属于正常现象 |
| 整段慢复位 | 22581～47163 µs，五次手动复位全部成功，没有 `BROKEN` |
| TDR 复位 | 4827 µs 与 9634 µs，日志为 `hard reset 0` |
| 开机时 `SOFTRST_CON66` | `0`，固件已放开所有复位位 |
| CRU 硬复位 | 没有在板上执行过 |

## dxgkrnl 的规则

本模块不直接面向 dxgkrnl。复位由谁发起、时限多少，归 TDR 流程，见 [TDR 复位与重启](../../recovery/tdr/README.md)。

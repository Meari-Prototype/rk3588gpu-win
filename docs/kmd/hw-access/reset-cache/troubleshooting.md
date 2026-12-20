# 复位与缓存维护的排障

本文件按日志行和寄存器读值排查复位与缓存维护的问题。"现象"一列按原样写日志或工具输出。

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `E l2: power on TIMEOUT: L2_READY 00000000 L2_PWRTRANS 00000001 SHADER_READY …` | 转换位一直不清：核心组或 stacks 的时钟、供电没到位 | 读 `GATE_CON66` 的 bit6、bit7 与 `CLKSEL_CON159`；对照上电序列的开门步骤 | 先修上电与时钟，再重试 L2 上电 |
| `E l2: L2_PWRTRANS … stuck before power on: …` | 上一次电源转换没有结束 | 同上；看上一次是上电还是下电 | 复位一次再试 |
| `E gpu: soft reset (GPU_CMD 101) TIMEOUT, by poll, rawstat … status …` | GPU 命令通路停止响应，完成位不来 | 看同一时刻 `dump (…)` 行的 `GPU_STATUS`、三组 `RAWSTAT`、`AS0 fault` | 调度线程路径进 `BROKEN`，要重启；TDR 路径补一次 CRU 硬复位 |
| `E reset: FAILED … engine LOST, HwState …, close all render programs …` | 慢复位中途失败，引擎不再处理固件事件 | 看前一行停在哪一步：软复位、L2 上电、固件重载 | 停引擎后重新上电；再失败就重启 |
| `E BROKEN: … Pool kept …, GPU registers no longer touched, power left as is: reboot required` | 复位或停机超时，硬件状态未知 | 看超时那一步的日志与 `dump (…)` | 重启。内存故意不释放，驱动不再访问寄存器 |
| 复位之后三路中断都不来 | 复位把 `INT_MASK` 清零，调用者没有重写 | 读三组 `INT_MASK`，应是上电后的值 | 查调用者是否在复位结束时重写屏蔽 |
| `E gpu: flush caches (GPU_CMD 00003304) TIMEOUT, by …, rawstat … status …` | 等不到清缓存完成位 | 看 `RAWSTAT` 的 bit17 与 `GPU_STATUS` | 释放固件段之前失败即 `BROKEN`；拆除路径补一次软复位 |
| `E vm: flush caches (GPU_CMD 00003304) TIMEOUT, rawstat … status …, reset scheduled` | 引擎态清缓存超时，已排复位 | 同上 | 等 TDR；反复出现时查 L2 状态与运行频率 |
| `E cru: hard reset refused: CRU not mapped …` | 常开域没映射，硬复位没执行 | 看启动时的映射行与 `HwState` | 驱动缺陷：保留磁盘日志后重启 |
| `W cru: SRST_GPU hard reset pulsed: softrst66 … -> … (bit4 0) …` 之后仍失败 | 硬复位没能把 GPU 拉回来 | 看读回的 bit4、`gate66`、`sel158`，以及重试的软复位行 | 重启。这条路径没有在板上验证过 |
| `GPU_INT_RAWSTAT` 里留着 `0x00000600` | L2 上电置上的 bit9、bit10，不在任何屏蔽里，见 [platform.md](platform.md) | 看是否刚做过 L2 上电 | 不用处理 |
| 软复位日志里 `by poll` | 中断没连上，或该路屏蔽为 0，只能轮询 | 看 `irq gpu: … level` 行与屏蔽值 | 轮询是合法路径；只有超时才算失败 |

日志行的完整清单见 [reference.md](reference.md)，寄存器与超时见 [platform.md](platform.md)。

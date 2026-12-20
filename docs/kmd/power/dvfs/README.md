---
id: KMD-PWR-DVFS
title: 调频与调压
paths:
  - driver/hw.c
  - driver/device.c
  - driver/gpudvfs.h
  - driver/gpuclk.h
  - driver/gpuload.h
  - driver/gputhermal.h
  - driver/iface.c
  - driver/rk3588gpu.h
  - driver/submit.c
  - driver/qai.c
---
# 调频与调压

限制：按负载选档已实现，缺省上限档 594 MHz；`GpuDvfs` 写 0 时回到注册表选定的固定档；温控降频由选档线程给出的温度上限档夹取，见[温控降频](../thermal/README.md)。电压由 UEFI 设为 750 mV 后没有软件修改，选定的方案也不调压。

## 现状

- 频率归[运行频率](../clock-rate/README.md)：按注册表选一个档，启动与每次上电按它写 CRU。
- 运行中切换频率已实现：`driver/hw.c` 的 `GpuClockSetRuntime` 按"运行中切换频率"一节的 6 步改源与分频，不关门控，读回核对不一致时写回原值。诊断入口 Escape 0xE06（`kmtprobe clock`）调用它。
- 负载统计已实现：调度线程写队列门铃时记忙、`GLB_IDLE` 事件到达时记闲，按 QPC 累计；取样与每 60 s 一行 `I` 级汇总由选档线程做。
- 按负载选档已实现：`driver/device.c` 的选档线程每 50 ms 按 `driver/gpudvfs.h` 的纯函数选档，换档经同一个 `GpuClockSetRuntime`；稳定功耗状态固定为 `GpuClockMHz` 指定的档。
- P 状态 DDI 没有挂载。
- 节点性能数据填当前档、上限档与最大换档延迟（历次成功换档中的最大实测耗时），电压字段留 0。

## 边界

| 不管什么 | 归谁管 |
|---|---|
| 可选档、缺省档、注册表 `GpuClockMHz` | [运行频率](../clock-rate/README.md) |
| 写 CRU 与 PLL 的步骤、上电序列 | [上电与时钟](../../hw-access/power-clock/README.md) |
| 空闲时关电 | [运行时电源组件](../runtime-pm/README.md)、[着色器核心空闲关电](../core-idle/README.md) |
| 系统睡眠与休眠 | [系统睡眠与休眠](../../hibernate/platform/README.md) |

## 结论

- 选定的方案：电压保持 750 mV，在 198～750 MHz 的固定档之间按负载切换，缺省上限 594 MHz；驱动自己按负载选档，不挂载 P 状态 DDI；温控降频给出温度上限档。比较与理由见 [design.md](design.md)。
- 750 mV 满足 800 MHz 及以下各档的电压要求。调压的两条路径（改固件开机电压、Windows 下经 SPI2 写 RK806）收益有限或风险高，暂不实施，见 [design.md](design.md#电压路径的比较)。
- 电压与频率的对应关系、时钟源与电压控制路径的事实见 [platform.md](platform.md)。

## 本目录文件

- `platform.md`：硬件与系统事实：频率电压表、时钟源、供电与固件的现状、P 状态规则。
- `design.md`：方案的比较与选择、运行中切换频率的步骤、负载统计与选档策略、与温控降频的配合。
- `testing.md`：负载统计与选档的主机自测、阶段 1 与阶段 2 的开发板判据。

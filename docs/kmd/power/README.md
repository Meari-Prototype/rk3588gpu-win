---
id: KMD-PWR
title: GPU 电源管理
paths: []
---
# GPU 电源管理

本中模块管 GPU 自己的频率与电源：运行在哪个固定档、整卡什么时候上下电、着色器核心空闲后关不关电。本文件写这三件事怎样配合：谁执行、谁依赖谁、谁限制谁。

## 三件事与各自的负责部分

| 事项 | 谁执行 | 什么时候 | 代码 |
|---|---|---|---|
| 选频率 | 驱动读注册表 `GpuClockMHz`，每次上电把选定的档写进 CRU | `StartDevice` 选一次，之后每次上电写一次 | `GpuClockSelect`（`driver/hw.c`）、`GpuPowerSeqOn` 的频率段 |
| 核心空闲关电 | CSF 固件；核心连续空闲 10 ms 后关核心电 | 引擎启动后一直有效 | `GpuIfaceGlobalInit`（`driver/iface.c`） |
| 整卡断电 | 驱动写 PMU 与 CRU | D3、关机、停止设备；开关 `GpuRtpm` 不为 0 时另有运行时电源的 F1 | `GpuPowerSuspendLocked`、`GpuTeardownLocked`（`driver/device.c`）；运行时一侧 `GpuRtpmPowerOffLocked` 只调用前者 |
| 电压 | 没有软件修改；UEFI 开机定成 750 mV，见[外部文档的电压一节](../../external/mali-g610/power-clock.md#电压) | 开机一次 | — |

- 三件事的作用范围不同：核心空闲关电只关着色器核心，MCU、L2、共享段与上下文都保持原样。
- 整卡断电分两条路径。温断电保留固件段、AS0 页表、内存池与主机侧镜像副本，组挂起保留；冷断电收回这些内存，全部组终止。
- 温断电的代价仍比核心关电大：要停 MCU，回到 D0 才能恢复，恢复之前到达的提交只能入队。

## 从上电到第一笔提交的电与频率

| 序 | 做什么 | 归哪个模块 |
|---|---|---|
| 1 | `StartDevice` 读一次 `GpuClockMHz`，只记选择，不写 CRU | [运行频率](clock-rate/README.md) |
| 2 | bringup 第一步上电，按选定档写频率：750 档先核 CPLL，再关门、按先后写分频与源、开门 | [上电与时钟](../hw-access/power-clock/README.md) |
| 3 | 上电后按读回的 `CLKSEL_CON158` 与 PLL 寄存器计算实际频率，与选定值不符时记一行 `W` | [运行频率](clock-rate/README.md) |
| 4 | 固件启动的全局初始化写核心空闲参数 | [着色器核心空闲关电](core-idle/README.md) |
| 5 | 引擎启动，适配器接受提交，此后空闲判据生效 | [调度与提交](../scheduling/README.md) |
| 6 | 频率不再变，直到下一次整卡上电 | [运行频率](clock-rate/README.md) |

- `Dev->GpuClockMhz` 为 0 表示没有选过档，上电时按表的第一项 198 MHz 写。
- 750 档每次上电都核 CPLL；不通过就改 `Dev->GpuClockMhz`，之后的 D0 与查询都按 594 MHz。
- 两个滞回值的计时单位来自 GPU 一侧的时基 `Dev->GpuCntFrq`：系统计数器的频率，`StartDevice` 时读 `CNTFRQ_EL0` 选定一次。它不取 QPC 的频率，理由见[性能数据与时钟校准的平台事实](../diagnostics/perf-data/platform.md)。
- 这组参数每次启动固件都要重写：共享段由固件重建。
- 固件是否真的在空闲后关核心，没有寄存器能直接确认。读法是桌面静止时读 `GPU_SHADER_READY`（偏移 `0x140`，64 位），期望值为 0。

## 各种情形下三件事怎样配合

| 情形 | 运行频率 | 核心空闲关电 | 整卡电源 |
|---|---|---|---|
| 空闲，没有提交 | 不变 | 连续空闲 10 ms 后固件关核心 | 仍在 D0，驱动不拆 |
| 同上，`GpuRtpm` 为 2 | 不变；断电期间选档线程不换档 | 随 MCU 停机消失 | 全部提交退役、空闲 200 ms 后温断电，`HwState` 为 `OFF_KEPT`；作业到达时温重启，组按 `RESUME` 绑回，见[运行时电源组件](runtime-pm/README.md) |
| 有提交 | 不变 | 固件按 `core_en_mask` 开核心 | 同上 |
| D3 睡眠或休眠，温路径 | 不变，`Dev->GpuClockMhz` 保留 | 随 MCU 停机消失 | 停 MCU、L2 下电、整卡断电；内存全部保留，`HwState` 为 `OFF_KEPT` |
| 同上，温路径不可用或失败 | 不变 | 同上 | 退回冷路径：强停引擎、拆电、收回固件段与页表，保留三处映射与镜像副本 |
| D3 关机 | 同上 | 同上 | 冷路径，等锁上限 5 s |
| 回到 D0，温重启 | 按保留的 `Dev->GpuClockMhz` 重写 | 固件重装后重写空闲参数 | 重启硬件，组按 `RESUME` 绑回槽 |
| 回到 D0，冷 bringup | 同上 | 同上 | 从主机侧镜像副本重装固件，不读文件 |
| TDR 复位与重启 | 复位路径不写时钟 | 固件重载经过同一条全局初始化 | 不复位电源 |
| 电源循环测试 | 同上 | 同上 | 经诊断类 Escape 做一次温或冷断电再上电，见[电源循环测试入口](../hibernate/power-cycle-test/README.md) |
| 系统睡眠与休眠 | 同上，采用 D3 与 D0 | 同上 | 按设备电源通知处理，见[休眠平台前提](../hibernate/platform/README.md) |

- D3 保留 MMIO、PMU、CRU 三处映射与主机侧固件副本。回到 D0 不重新映射、不读文件，只重写寄存器与共享段。
- 冷路径 D3 之后组、用户地址空间、调度线程全部失效，与 TDR 之后相同；温路径保留组与地址空间，恢复后接着执行。
- 子设备的电源请求不经过这条链：`DeviceUid` 不是显示适配器时转给显示侧，见[显示器电源](../../display/monitors/monitor-power/README.md)。

## 按负载调频与运行时断电的现状

- 按负载调频与温控降档已实现：电压保持 750 mV，只在固定档之间按负载调频；温控只读 TSADC 的 GPU 通道 5，按温度给出温度上限档，选档与固定档都不超过它。驱动还接入了 Windows 的 GPU 温控区 `\_TZ.TZG0`：系统的降频请求与 GPU 通道的温度各给出一个上限，选档取较低者（开发板实测，见[温控降频的验证记录](thermal/testing.md#验证记录)）。电压不变时每帧能耗基本不变，收益是轻负载时降低动态功耗，以及过热时降频，见[调频与调压的设计](dvfs/design.md)与[温控降频](thermal/README.md)。
- 整个 GPU 的运行时断电由[运行时电源组件](runtime-pm/README.md)实现，开关 `GpuRtpm` 缺省 0（不做），行为与没有这项功能时相同。
  - `GpuRtpm` 为 2（驱动自管）：全部提交退役、空闲 200 ms 后驱动自己温断电（组挂起保留，`HwState` 为 `OFF_KEPT`），作业到达或入口需要硬件时温重启，不经过 D3 与 D0。本板没有电源引擎插件，真正省电靠这一档。
  - `GpuRtpm` 为 1：组件 0 向系统报两个 F 状态，F1 由系统下发；本板系统是否下发、多久下发，开发板上还没有测过。
  - 运行时下电或上电失败时 GPU 回到可用状态，不冷拆除、不终止组。
- 开关为 0 时空闲省电只有固件层的核心关电，估计 0.05～0.2 W，没有板上实测 [推断]。运行时断电省下多少功耗也还没有板上实测。
- 整域冷断电让全部组失效，不能当作空闲断电用；运行时断电走的是温断电，代价（一次温断电约 20 ms、温重启约 31 ms，开发板实测）大于核心关电，因此只在空闲 200 ms 之后做。
- 750 MHz 档的稳定性、固定频率的现状与各档实测见[750 MHz 档的第一嫌疑](clock-rate/platform.md#750%20MHz%20档的第一嫌疑)、[固定频率](clock-rate/design.md#固定频率与按负载调频)与[各档实测结果](clock-rate/testing.md)。

## 尚未实现的部分

[运行时电源组件](runtime-pm/README.md)的开关缺省关闭；在 `GpuRtpm` 为 2 时运行的开发板切片已通过，缺省还没有翻转。P 状态（`POWERCOMPONENTPSTATEINFO`）不支持。调频的选档、换档、温控降档与接入 Windows 温控区已有代码并在开发板上通过，按负载调压尚未实现，见[调频与调压](dvfs/README.md)与[温控降频](thermal/README.md)。休眠相关的平台前提不归本中模块，见[休眠平台前提](../hibernate/platform/README.md)。

## 不归本模块

| 不管什么 | 归谁 |
|---|---|
| 写 CRU 与 PLL 的寄存器步骤、上下电序列与超时 | [上电与时钟](../hw-access/power-clock/README.md) |
| 软复位、L2 上下电、清缓存 | [复位与缓存维护](../hw-access/reset-cache/README.md) |
| 启动、停止与 D3 拆除的编排与撤销 | [启动、停止与撤销](../lifecycle/start-stop/README.md) |
| 从镜像副本重装固件 | [固件与 MCU](../firmware/README.md) |
| 查询里报电源组件数、报节点频率 | [适配器能力报告](../lifecycle/adapter-caps/README.md)、[性能数据与时钟校准](../diagnostics/perf-data/README.md) |
| 显示控制器的电源域、时钟与显示器上下电 | [显示输出](../../display/README.md) |

归属划分以各模块文档的职责与代码位置为准。

## 术语

| 术语 | 指代 |
|---|---|
| 档 | 频率表里的一项，由一个 PLL 的整数分频得来 |
| 温断电 | 整卡断电但保留固件段、页表与内存池，`HwState` 记 `OFF_KEPT` |
| 冷断电 | 整卡断电并收回固件段与页表，全部组失效 |
| 核心空闲关电 | 固件关着色器核心的电，MCU、L2 与共享段保持上电 |
| 滞回 | 判定核心已空闲前的等待时间，本模块为 800 µs 与 10 ms |
| D0、D3 | 设备的电源状态；本驱动把 D1、D2 也按 D3 处理 |

## 下级模块

<!-- docs-tree:begin -->
- [着色器核心空闲关电](core-idle/README.md)（`KMD-PWR-IDLE`）：配置固件在着色器核心空闲 10 ms 后自动关电。
- [运行频率](clock-rate/README.md)（`KMD-PWR-CLK`）：按注册表选择固定的 GPU 频率，缺省 594 MHz。
- [设备电源状态](device-power-states/README.md)（`KMD-PWR-DPWR`）：处理 D0 与 D3 之间的切换。
- [运行时电源组件](runtime-pm/README.md)（`KMD-PWR-RTPM`）：向 Windows 报告电源组件，空闲时整个 GPU 断电。
- [调频与调压](dvfs/README.md)（`KMD-PWR-DVFS`）：按负载切换频率和电压；电压经电源管理芯片 RK806，由驱动控制还是改固件，先查证。
- [温控降频](thermal/README.md)（`KMD-PWR-THERM`）：读 GPU 温度，过热时降频；接入 Windows 的温控区。
- [工作负载功率等级](tracked-workload/README.md)（`KMD-PWR-TWL`）：SetTrackedWorkloadPowerLevel：系统已移除这项实现。
<!-- docs-tree:end -->

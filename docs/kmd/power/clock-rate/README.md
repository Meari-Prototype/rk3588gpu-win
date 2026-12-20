---
id: KMD-PWR-CLK
title: 运行频率
paths:
  - driver/gpuclk.h
  - driver/hw.c
  - driver/device.c
  - driver/qai.c
  - driver/rk3588gpu.h
---
# 运行频率

本模块按注册表参数选出 GPU 频率的档：`GpuDvfs` 为 0 时是一个固定档，为 1 时是上限档；驱动每次上电把当前档写进 CRU。运行中切换频率与按负载选档归[调频与调压](../dvfs/README.md)；电压由固件在开机时定成 750 mV，驱动不改。

## 职责

- 在 `StartDevice` 读一次注册表 `GpuClockMHz`，选出本次加载的档。
- 维护可选频率表与缺省值，规定表外值与类型不对时的落点。
- 校验 750 MHz 档的前提：CPLL 必须在 PLL 模式、没有掉电、整数模式、输出 1500 MHz。
- 决定改频率时先写分频还是先写源，使第一笔写之后的中间频率不超过新旧两端；运行中切换沿用同一判据。
- 上电后按读回的 CRU 与 PLL 寄存器计算实际频率，与选定值不符时记一行 `W`。
- 向 dxgkrnl 报告当前档与上限档：`Frequency` 是当前档，`MaxFrequency` 是 `GpuClockMHz` 选出的档。

写 CRU 的寄存器步骤、门控开关与上下电序列不属于本模块，见 [上电与时钟](../../hw-access/power-clock/README.md)。

## 边界

| 不管什么 | 归谁管 |
|---|---|
| 写 `CLKSEL_CON158` 与四个门控的具体步骤、失败回退 | [上电与时钟](../../hw-access/power-clock/design.md#KMD-HW-PWR-CLK%20频率选择与写入) |
| 电压、频率与电压的配合 | [调频与调压](../dvfs/README.md) |
| 按负载换档、WDDM 的 P 状态与电源组件 | [调频与调压](../dvfs/README.md)、[运行时电源组件](../runtime-pm/README.md) |
| 设备电源状态 D0 与 D3 | [设备电源状态](../device-power-states/README.md) |
| 软复位与 CRU 硬复位 | [复位与缓存维护](../../hw-access/reset-cache/README.md)：复位路径不碰时钟 |
| 核心空闲关电 | [着色器核心空闲关电](../core-idle/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/gpuclk.h` | 频率表、`GpuClkFind`、`GpuClkPick`、PLL 解码、CPLL 核对、选频判据，以及运行中切换的状态闸门、读回核对与写回原值；纯逻辑，主机可编 |
| `driver/hw.c` | `GpuClockSelect` 记录选择结果、`GpuClockLogActual` 记录实际频率、上电时按选定档写 CRU，`GpuClockSetRuntime` 运行中切换 |
| `driver/device.c` | 读注册表、调选频、启动与 D0 成功后各记一行频率 |
| `driver/qai.c` | `NODEPERFDATA` 报告节点频率 |
| `driver/rk3588gpu.h` | `GpuClockMhz`、`GpuClockReq`、`GpuClockHave` 三个字段 |

## 依赖

- 被 `StartDevice` 调用：参数在 bringup 之前读，`GpuClockSelect` 只记结果、不写 CRU。
- 被上电序列依赖：频率段按 `Dev->GpuClockMhz` 选档，没有选过时按表的第一项 198 MHz 写。
- CPLL 核对不通过时改 `Dev->GpuClockMhz`，之后的 D0 与查询都按 594 MHz。
- 依赖 CRU 与 PLL 寄存器可读：两者在常开域，GPU 域断电时也能读。

## 本目录文件

- `design.md`：可选档、缺省档、选频规则、选频判据、750 MHz 档的取舍与设计选择。
- `platform.md`：频率与电压的对应、本板的供电、750 MHz 档的第一嫌疑。
- `reference.md`：注册表参数、日志行、诊断入口、系统看到的频率。
- `testing.md`：主机自测、开发板步骤、各档实测结果与验证记录。

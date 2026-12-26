---
id: KMD-PWR-THERM
title: 温控降频
paths:
  - driver/gputhermal.h
  - driver/regs.h
  - driver/hw.c
  - driver/device.c
  - driver/ddi.c
  - driver/ddi_misc.c
  - driver/qiname.h
  - driver/qai.c
---
# 温控降频

读 GPU 温度并接受 Windows 的降频请求，按两者较低的上限限制 GPU 频率；把温度报告给系统。

限制：Windows 温控区依赖固件的 `\_SB.TADC` 与 `rk3588tsadc` 驱动提供越限通知。缺少传感器时，该区不要求降频；GPU 通道的驱动内部温控仍有效。选档线程取两者较低的上限，固定档同样受此限制。

## 职责

- 读 TSADC 的 GPU 通道（通道 5），换算为温度。
- 按温度给出温度上限档，交给[调频与调压](../dvfs/README.md)：选档结果不超过它。
- 经 `DXGK_ADAPTER_PERFDATA` 向系统报告 GPU 温度。
- 经被动散热接口接受 Windows 性能百分比，换算为 Windows 上限档。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 档位、运行中切换频率的步骤、按负载选档 | [调频与调压](../dvfs/README.md) |
| 启动 TSADC、120 °C 的硬件复位 | 开发板固件，见 [platform.md](platform.md#固件对%20TSADC%20的设置) |
| 115 °C 的紧急关机、风扇档 | Windows 的温控区 TZ00 与温度传感器驱动 `rk3588tsadc`，见 [platform.md](platform.md#开发板上的温控区与温度传感器驱动) |
| 封装温度的越限通知与被动散热计算 | GPU 温控区 `\_TZ.TZG0` 与共享传感器 `\_SB.TADC`，见 [platform.md](platform.md#GPU%20温控区%20TZG0) |

## 方案

### 温度来源

- GPU 内核驱动按固定地址映射 TSADC（`0xFEC00000`），只读 `DATA(5)`（`0xFEC00040`）。不写 TSADC 的寄存器，与温度传感器驱动不冲突。映射是只读的（`PAGE_READONLY`），写 TSADC 的代码在第一次写时会失败。
- 启动设备时核对两项：`AUTO_CON` bit0 为 1，`AUTO_SRC_CON` bit5 为 1。任一项不成立时，本次加载不读温度、不降频，写一行 `W`，并解除映射。
- 码值不在 215～395 之间时视为无效读数：本周期不调整上限档，计数，并在第一次出现时写一行 `W`，此后每 1000 次写一行 `D`。无效读数期间 `DXGK_ADAPTER_PERFDATA.Temperature` 报 0。
- 换算表与 Linux 相同，见 [platform.md](platform.md#TSADC%20的寄存器与通道)。

### 降频与恢复

温度每 50 ms 随选档读一次，上限档每 1 s 调整一次。温度上限档的初值是注册表的上限档（`GpuClockMHz` 选出的档，缺省 594 MHz），即没有温控限制；第一次调整在选档线程启动 50 ms 之后。

| 温度 | 动作 |
|---|---|
| 不低于 85 °C | 温度上限档降低一档，最低到 198 MHz |
| 83 °C 到 85 °C 之间 | 保持 |
| 低于 83 °C | 温度上限档升高一档，最高到注册表的上限档 |

- 85 °C 与 2 °C 回差与 Linux 主线的 GPU 温控区相同。
- 当每秒调整一档时，从 594 MHz 降到 198 MHz 需要 3 s。8 核满载、风扇不转时，封装温度每秒上升约 0.2 °C（开发板实测），因此每秒一档足以跟上升温。
- 温度上限档在固定档模式（`GpuDvfs` 为 0）与稳定功耗状态下同样生效：这两种模式只跳过按负载选档，温度上限档仍夹取结果。固定档模式只在温度上限档低于上限档时换档，工具经 0xE06 设定的档不被覆盖；温控降档之后恢复到的也是那一档（没有设定时是上限档），不会换到上限档。
- 降档与恢复各写一行 `I`，内容为温度、旧档与新档，格式见 [design.md](design.md#降频日志)。
- D3 期间选档线程不读温度也不调档；恢复后到期即调整一次。
- 无效读数的那一次不调档，1 s 的到期时刻仍然前进，下一次调整在一秒后。

### 测试开关

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `GpuThermalTripC` | 50～85（°C） | 85 | 启动设备时读一次作初始值；此后选档线程每 1 s 重读一次，改后不重启 GPU 设备，1 s 内生效。仅用于测试：降低降频温度，使测试在较低温度下触发降频与恢复 |

- 值超出 50～85 时取最近的边界（小于 50 取 50，大于 85 取 85），写一行 `W` 并写出取值。类型不是 `REG_DWORD` 时按缺省 85 处理，同样写一行 `W`。运行时重读按同一份判据，只在值变了时写一行 `I`（写出原始值与是否夹取）。
- 固定档开关 `GpuDvfs` 与 `GpuThermalTripC` 同一节拍重读（1 s），值变了写一行 `I`；参数键打不开时保持当前值，一次读失败不把测试中的门限改回缺省。
- 回差固定为 2 °C：升档从降频温度减 2 °C 开始。

### 向系统报告

- `DXGK_ADAPTER_PERFDATA.Temperature`：GPU 通道的温度，单位 0.1 °C。值取自选档线程最近一次读数。
- `DXGK_ADAPTER_PERFDATACAPS`：`TemperatureWarning` 为降频温度（`GpuThermalTripC`，缺省 85 °C），`TemperatureMax` 为 115 °C。两项都是 0.1 °C，即 850 与 1150。
- 读温度失败时，`Temperature` 报 0。没有映射、启动核对不通过、码值越界都算读温度失败。有效读数低于 0 °C 时同样按 0 报告：字段无符号。

### 接受 Windows 的降频请求

- `DxgkDdiQueryInterface` 收到 `GUID_THERMAL_COOLING_INTERFACE` 时提供版本 1 的被动散热接口。开发板实测的查询为版本 1、大小 56 字节。
- `PassiveCooling` 记录性能百分比。100 表示没有限制，0 表示完全节流；大于 100 的值夹到 100，并首次写一行 `W`。[参考: ../ext-src/ms-learn/thermal-design-guide.html:1316-1317]
- Windows 上限档按“有效上限档 × 百分比 ÷ 100”向下取档，最低到 198 MHz。有效上限档包含 CPLL 核对失败时的 594 MHz 限制。
- 选档线程每 50 ms 取 Windows 上限档与温度上限档中的较低者。按负载选档、固定档与稳定功耗状态使用同一限制。
- 百分比从 AddDevice 起有效。D3 或停止期间收到的限制保留，选档线程恢复后第一轮生效。
- `ActiveCooling` 不控制风扇；收到请求时首次写一行 `W`，此后仅计数。
- 上限档变化写 `I`，百分比变化但档不变写 `D`。百分比前后均为 100 时，有效硬件上限变化不新增 Windows 温控日志。

### 接入 Windows 温控区

- 固件温控区 TZ00 不向 GPU 发降频请求。本项目的两张 ACPI 表均含 GPU 温控区 `\_TZ.TZG0`，其 `_TZD` 列出 `\_SB.GPU0`。
- `TZG0` 与固件 TZ00 共用封装中心通道 0 的传感器 `\_SB.TADC`。正常触发温度为 85 °C，传感器驱动完成带阈值的读请求以通知越限，Windows 每 1 s 计算性能百分比。
- 固件没有 `\_SB.TADC` 时，`_DEP` 返回空包，`_DSM` 不报告传感器功能；表仍能加载，但本区没有越限通知。
- `_TMP` 只读 TSADC 通道 0，供温控区与 WMI 使用；没有传感器驱动时不以轮询 `_TMP` 代替越限通知。对象与测试表用法见 [ACPI 表](../../../install/acpi/README.md#GPU%20温控区)。
- 系统经 `DxgkDdiQueryInterface` 查询散热接口，驱动提供被动散热回调。开发板实测查询在 AddDevice 之后、StartDevice 之前到达；接口版本为 1，大小为 56 字节。
- 驱动内部的降频不依赖温控区。Windows 请求与 GPU 通道的温度分别给出上限，选档线程取较低者。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/gputhermal.h` | 纯函数：码值换算与有效性、降频温度夹取、温度上限档升降、Windows 百分比夹取与换档、散热接口核对。不依赖 WDK 头，主机单测编同一份 |
| `driver/regs.h` | TSADC 的寄存器偏移与位定义 |
| `driver/hw.c` | `GpuThermalProbe` 映射 TSADC 并核对自动采样，`GpuThermalReadCode` 读 `DATA(5)`；`GpuUnmapAll` 解映射 |
| `driver/device.c` | `GpuThermalProvideInterface` 提供散热接口，两个回调记录请求；`GpuDvfsThreadMain` 每 50 ms 读温度与 Windows 百分比、每 1 s 调温度上限档，把两个上限的较低者传给两个选档函数 |
| `driver/ddi_misc.c`、`driver/ddi.c`、`driver/qiname.h` | 散热接口的 GUID 分派（`ddi_misc.c`）、查询日志（`ddi.c`）与接口名称 |
| `driver/qai.c` | `RkgQaiAdapterPerfData` 报温度，`RkgQaiAdapterPerfDataCaps` 报两项温度上限 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[调频与调压](../dvfs/README.md)（`KMD-PWR-DVFS`）
所属中模块依赖：[固件与 MCU](../../firmware/README.md)（`KMD-FW`）
被依赖：[休眠与恢复](../../hibernate/README.md)（`KMD-HIB`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块的职责、边界与方案。
- [design.md](design.md)：温度上限档的归属、每 50 ms 与每 1 s 的流程、并发规则、日志与设计选择。
- [platform.md](platform.md)：温度来源、开发板上的温控区与传感器驱动、Windows 温控框架、厂商与主线的温控参数、风扇。
- [testing.md](testing.md)：主机自测与开发板的温控测试步骤、判据。

---
id: KMD-PWR-IDLE
title: 着色器核心空闲关电
paths:
  - driver/iface.c
  - driver/csffw.h
  - driver/csffw.c
  - driver/device.c
  - driver/acpi.c
---
# 着色器核心空闲关电

本模块让 CSF 固件在着色器核心空闲后自己关掉核心电源。驱动只交出参数并应答固件的空闲事件，MCU 与 L2 保持上电。

## 职责

- 全局初始化时把核集合 `core_en_mask` 写成板上实际存在的核心，由固件决定关哪些。
- 写两个滞回值：`poweroff_timer` 对应 10 ms，`idle_timer` 对应 800 µs。
- 置 `GLB_IDLE_EN`，并把 `GLB_CFG_POWEROFF_TIMER` 按 ack 取反，让固件接受这组参数。
- 收到 `GLB_IDLE` 事件时只把 ack 的那一位抄回 req，不做别的动作。

参数名、字段偏移、计时单位换算与板上取值写在 [MCU 启动](../../firmware/mcu-boot/design.md) 的"全局初始化写什么"和 [CSF 固件接口](../../../external/mali-g610/firmware-csf.md) 的"定时器字段"，这里不重复。

## 边界

| 不管什么 | 归谁管 |
|---|---|
| 固件什么时候关、关哪几个核心 | CSF 固件。驱动只提供参数 [推断]，接口见 [MCU 启动](../../firmware/mcu-boot/design.md) |
| 整个 GPU 域的断电与上电 | [上电与时钟](../../hw-access/power-clock/README.md) |
| 设备电源状态 D0 与 D3 | [设备电源状态](../device-power-states/README.md) |
| 让 dxgkrnl 看到空闲、整机断电 | [运行时电源组件](../runtime-pm/README.md) |
| 按负载换频率与电压 | [调频与调压](../dvfs/README.md) |
| 全局接口的请求位、CFG 应答、门铃寄存器与 PING | [MCU 启动](../../firmware/mcu-boot/README.md) |
| 空闲判定用的计时频率 | GPU 一侧的时基 `Dev->GpuCntFrq`，由 `StartDevice` 读 `CNTFRQ_EL0` 选定；取值规则见[性能数据与时钟校准](../../diagnostics/perf-data/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/iface.c` | `GpuIfaceGlobalInit` 写五个字段与 `req`；`GpuIfaceGlbEvents` 应答 `GLB_IDLE` |
| `driver/csffw.h` | 请求位与事件位、两个滞回值、input 结构字段偏移；`CsfTimebasePick` 选出计时用的频率 |
| `driver/csffw.c` | `CsfConvTimeout` 把微秒换成固件的计时单位；`CsfUpdateReqs` 与 `CsfToggleReqs` 修改请求位 |
| `driver/device.c` | `StartDevice` 调 `CsfTimebasePick` 选出计时频率 `Dev->GpuCntFrq` |
| `driver/acpi.c` | 上电时读 `SHADER_PRESENT`，写进 `Dev->ShaderPresent` |

## 依赖

- 被 MCU 启动调用：每次启动固件都在全局初始化里重写这组参数。
- 被固件重载复用：TDR 后的固件重启经过同一条全局初始化，不另写一份。
- 依赖上电时读到的 `SHADER_PRESENT`：全局初始化把它当核集合写进 `core_en_mask`。
- 计时单位依赖 GPU 一侧的时基 `Dev->GpuCntFrq`。它取自 `CNTFRQ_EL0`，开发板为 24 MHz；不取 QPC 的频率，取值的次序与依据见[性能数据与时钟校准的平台事实](../../diagnostics/perf-data/platform.md)。
- 被依赖：无。其他模块不读本模块写的参数。

## 测试

本模块的参数换算与请求位是纯逻辑，主机自测覆盖；固件是否真的关核心只能上板观察。

| 项 | 内容 |
|---|---|
| 覆盖 | `CsfConvTimeout` 的换算与上限、`CsfUpdateReqs` 与 `CsfToggleReqs` 的请求位、`CSF_GLB_INPUT` 的字段偏移 |
| 命令 | `pwsh -NoProfile -File test\run.ps1`（`hosttest` 的 `interface constants` 一节） |
| 判据 | 该节 `0 failed`，末行 `RESULT: PASS`，编译 0 警告 |

- 换算用例按 24 MHz 核对：10 ms 得 `0xEB`，800 µs 得 `0x13`；计时频率为 0 时得 `0xFFFFFFFF`，即最大值加 GPU 计数器源。
- 请求位用例核对 ack 为 0 时全局初始化的 `req` 为 `0x48E`，以及 `GLB_IDLE` 事件把 ack 的 bit26 抄回 req。
- 字段偏移用编译期断言核对：`PoweroffTimer` 在 0x14、`CoreEnMask` 在 0x18、`IdleTimer` 在 0x80。
- 计时频率怎样选由 `test\run-core.ps1` 的 `KMD-DIAG-PERF timebase` 一节覆盖，用例见[性能数据与时钟校准的测试](../../diagnostics/perf-data/testing.md)。
- 板上判据：`glb: init core_en_mask … poweroff_timer 0xeb … idle_timer 0x13 … (cntfrq 24000000)` 之后出现 `glb: CFG request acked`；空闲时另有 `glb: events 04000000 …, GLB_IDLE acked`（首次与每 1024 次一行，行尾 `(idle ack #n)`）。
- 开发板实测：全局初始化的取值与主机自测一致，`core_en_mask` 为 `0000000000050005`，`poweroff_timer` 为 `0xeb`，`idle_timer` 为 `0x13`，`cntfrq` 为 24000000；开机后出现过 `GLB_IDLE acked`。

## 本目录文件

- `design.md`：这组参数怎样起作用、与整域断电的区别、设计选择、未验证的地方。

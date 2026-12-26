---
id: KMD-DIAG-PERF
title: 性能数据与时钟校准
paths:
  - driver/qai.c
  - driver/ddi.c
  - driver/ddi_misc.c
  - driver/engine.c
  - driver/csffw.h
  - driver/device.c
  - driver/render.h
---
# 性能数据与时钟校准

本模块回答系统对性能数据的查询，并提供 GPU 时钟与 CPU 时钟的对齐读数。三个性能数据查询都可选，现在都有实现；时钟校准也实现了。

## 职责

- 负责：回答 `QueryAdapterInfo` 类型 24（节点性能数据）、25（适配器性能数据）、26（适配器性能数据能力）；回答类型 10（历史缓冲精度）报每个节点 64；实现 `DxgkDdiCalibrateGpuClock`；实现 `DxgkDdiFormatHistoryBuffer` 的格式化拷贝，只在系统改报精度 0 时作为最后的处理路径。
- 负责说明：GPU 一侧的时基（系统计数器的频率）取自哪里、为什么不取 QPC 的频率。GPU 时间戳与固件定时器共用这个时基，规则见 [platform.md](platform.md)。
- 不负责：选哪一档频率、注册表 `GpuClockMHz`、各档实测结果，归[运行频率](../../power/clock-rate/README.md)（`KMD-PWR-CLK`）；内存段与页表格式，归[显存管理](../../memory/README.md)；用户态驱动私有信息，归[用户态接口](../../uapi/README.md)。

## 组成

本模块不划分微模块，按三个查询类型、两个 DDI 分节，详见 [design.md](design.md)。

## 边界

| 不归本模块 | 归谁 |
|---|---|
| 选哪一档频率、注册表 `GpuClockMHz`、各档实测结果 | [运行频率](../../power/clock-rate/README.md) |
| 内存段、页表格式、GPU 地址空间能力 | [显存管理](../../memory/README.md) |
| 用户态驱动私有信息的格式 | [用户态接口 › 适配器私有信息](../../uapi/adapter-private-info/README.md) |
| 计数器的累计与读取、诊断 Escape | [诊断计数与故障注入](../counters-fault-injection/README.md)、[诊断类 Escape](../diag-escapes/README.md) |
| 其他 `QueryAdapterInfo` 类型 | 各对应模块，总表的类型名见 [reference.md](reference.md) |
| CPU 一侧的时钟：QPC 的计数与频率 | 驱动不换算。时钟校准原样交出 QPC 计数，由系统按 QPC 的频率换算 |
| 固件的 `poweroff_timer` 与 `idle_timer` 的字段与参数 | [着色器核心空闲关电](../../power/core-idle/README.md)；两个定时器与本模块共用 GPU 一侧的时基 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/qai.c` | 类型 24、25、26 与类型 10 的处理函数，以及类型分派 |
| `driver/ddi.c`、`driver/ddi_misc.c` | `RkgDxgkCalibrateGpuClock`、`RkgDxgkFormatHistoryBuffer`（`ddi_misc.c`）与日志包装（`ddi.c`） |
| `driver/engine.c` | 读 GPU 时间戳的入口 `RkgEngineReadTimestamp` |
| `driver/csffw.h` | `CsfTimebasePick`：GPU 一侧的时基在 `CNTFRQ_EL0`、QPC 频率与 24 MHz 三者之间的取值次序 |
| `driver/device.c` | GPU 一侧的时基 `GpuCntFrq` 的取值：启动时由 `CsfTimebasePick` 选出 |
| `driver/render.h` | `RKG_GPU_TIMESTAMP` 的偏移与读法 |

## 依赖

- 依赖硬件访问：时钟校准读 GPU 时间戳，要硬件上电且寄存器可访问。
- 依赖 GPU 电源管理的频率选择：节点性能数据报的是选定档位的频率。
- 被系统反复轮询：适配器在运行时会反复问类型 24，见[诊断与性能数据](../../../external/dxgkrnl/other.md#诊断与性能数据)。
- 被用户态调用：`D3DKMTQueryClockCalibration` 经系统调到 `DxgkDdiCalibrateGpuClock`；系统自己不调。

## 本目录文件

| 文件 | 内容 |
|---|---|
| [reference.md](reference.md) | 三个查询类型的字段与取值、两个 DDI 的输入输出与回码、日志行 |
| [design.md](design.md) | 为什么这样填、时钟校准用哪两路计数、并发与 IRQL、设计选择 |
| [platform.md](platform.md) | GPU 时间戳寄存器与 Windows 计时器时基两个外部事实 |
| [testing.md](testing.md) | 开发板上的探针、判据与验证记录 |

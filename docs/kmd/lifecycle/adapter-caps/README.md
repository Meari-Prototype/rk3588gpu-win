---
id: KMD-LC-CAPS
title: 适配器能力报告
paths:
  - driver/qai.c
  - driver/ddilevel.h
  - driver/rk3588gpu_wddm.h
  - driver/wddmif.h
  - driver/dispout.h
  - driver/pwrsave.h
  - driver/pwrsave_calc.c
---
# 适配器能力报告

本模块应答 `DxgkDdiQueryAdapterInfo`。系统按类型号查询适配器，驱动逐类型回一份能力描述。代码全在 `driver/qai.c`。

## 职责

- 分发查询类型。16 种类型逐字段应答；2.9～3.2 新增的 34～46 按功能有没有握手回答（34、35 成功，36～46 返回不支持并写原因）；其余返回 `STATUS_NOT_SUPPORTED`，并把类型号计入未知类型表。
- 检查缓冲长度。输入不足返回 `STATUS_INVALID_PARAMETER`，输出不足返回 `STATUS_BUFFER_TOO_SMALL`。
- 报驱动能力：`DRIVERCAPS`、`WDDMDEVICECAPS`、`PHYSICALADAPTERCAPS`、`GPUMMUCAPS`、`PAGETABLELEVELDESC`。
- 报 WDDM 2.4 起要求的无上下文呈现能力位 `MiscCaps.SupportContextlessPresent`（只在实现了 `DxgkDdiPresent` 的变体上报），见 [design.md](design.md#无上下文呈现supportcontextlesspresent)。
- 报 WDDM 1.3 起有效的跨适配器资源能力位 `MemoryManagementCaps.CrossAdapterResource`（HLK 的 `WDDM2.4 Mandatory Caps` 在无上下文呈现之后检查它），见 [design.md](design.md#跨适配器资源crossadapterresource)。
- 3.2 档起报光标不做与多平面叠加的异或混色这一位 `MiscCaps.CursorDoesNotSupportXorBlendWithMultiPlaneOverlay`（报告硬件光标时为 1），见 [design.md](design.md#光标不做与多平面叠加的异或混色cursordoesnotsupportxorblendwithmultiplaneoverlay)。
- 报电源组件：开关 `VideoRtpm` 为 1 且至少有一个视频节点时，`NUMPOWERCOMPONENTS` 回答 1（节点 0）加视频节点数，`POWERCOMPONENTINFO` 按组件序逐个回答，`DRIVERCAPS.SupportRuntimePowerManagement` 为真；开关不设、为 0 或为 2，或没有视频节点时组件数为 0、能力位为假，`POWERCOMPONENTINFO` 落到未知类型。取值见[运行时电源的参考](../../../video/platform/runtime-power/reference.md)。
- 报两个固定值：`HISTORYBUFFERPRECISION` 为 0，`GPUVERSION` 两段名字。
- 报性能数据：节点频率取所选 GPU 时钟，适配器电源状态覆盖报 1，其余为 0。
- 显示打开时另答两项：显示能力扩展、DisplayID 描述符。
- `UMDRIVERPRIVATE` 回 20 字节标识头加版本载荷。
- 每次调用记日志，性能数据三类限频，见 [reference.md](reference.md)；类型号也计入诊断计数。

每种类型回什么、取值依据和错误码见 [reference.md](reference.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| `QUERYSEGMENT4` 报几个段、段描述符各字段的取值 | [系统内存段](../../memory/system-segment/README.md)、[可扫描内存段](../../memory/scanout-segment/README.md) |
| 页表格式、页表段号、分页缓冲三项的用途 | [GPU 页表与分页操作](../../memory/page-tables/README.md) |
| 调度能力位与抢占粒度的含义 | [抢占](../../scheduling/preemption/README.md) |
| 私有信息的字段含义、谁填谁读 | [适配器私有信息](../../uapi/adapter-private-info/README.md) |
| 24/25/26 三个性能数据被谁读取 | [性能数据](../../diagnostics/perf-data/README.md) |
| 查询计数、未知类型表、日志的落地方式 | [计数器与故障注入](../../diagnostics/counters-fault-injection/README.md)、[内核日志](../../diagnostics/kernel-log/README.md) |
| 两个构建变体的 INF、设备类 | [构建变体](../build-variants/README.md) |
| 接口级别与 `WDDMVersion` 的对照 | [接口版本升级与特性接口](../ddi-upgrade/README.md) |
| 查询在启动序列里的位置 | [启动、停止与撤销](../start-stop/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/qai.c` | 全部：逐类型应答、类型名字表、入口日志、诊断计数调用 |
| `driver/ddilevel.h` | `RkgDdiLevelWddmVersion`：两处 `WDDMVersion` 的取值；`RkgDdiLevelContextlessPresent`：无上下文呈现能力位按级别与变体的取值；`RkgDdiLevelCrossAdapterResource`：跨适配器资源能力位按级别的取值；2.9～3.2 新类型的回答方式 `RkgQaiAnswerInfo`（纯函数，与主机单测共用） |
| `driver/rk3588gpu_wddm.h` | `RKG_QAI_PRIV_HDR`（20 字节头）、三个子类型常量、载荷偏移 20 |
| `driver/wddmif.h` | `RkgDiagCountQai`、`RkgDiagNoteUnknownQai` 两个内联实现 |
| `driver/dispout.h` | `RKG_DISP` 的 `GpuDisplay`、`PortMask`；开关名 `GpuDisplay` |
| `driver/pwrsave.h`、`driver/pwrsave_calc.c` | `RkgPsSegPreserve`：段保留标志的组合判定 |

## 依赖

- 依赖 `DXGKARG_QUERYADAPTERINFO` 给的入出指针与长度；`GPU_DEVICE` 的 `DxgkDeviceHandle`、`Started`、`GpuClockMhz`、`Eng`、`Disp`、`ScanSeg`。
- 依赖[显存管理](../../memory/README.md)：`QUERYSEGMENT4` 报的段数与段描述符来自段模块。
- 被 VidMm 依赖：初始化时读 `PHYSICALADAPTERCAPS`、`QUERYSEGMENT4`、`GPUMMUCAPS`、`PAGETABLELEVELDESC`。
- 被 dxgkrnl 周期依赖：节点与适配器性能数据，见[性能数据](../../diagnostics/perf-data/README.md)。
- 被 `kmtprobe` 依赖：`open`、`counters` 两步用它判适配器身份与查询覆盖面。
- 被诊断 Escape `0xE01` 依赖：查询计数表由本模块填充，读法见[计数器与故障注入](../../diagnostics/counters-fault-injection/README.md)。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [reference.md](reference.md) | 每种查询类型的输入输出与应答、`DRIVERCAPS` 各字段、错误码、日志行、计数器 |
| [design.md](design.md) | 分发与缓冲规则、两个变体的分支、`UMDRIVERPRIVATE` 的处理顺序、设计选择 |
| [platform.md](platform.md) | 询问时机与被容忍的失败的链接、板上实测的字段大小、应答取值依赖的平台数值 |
| [testing.md](testing.md) | 主机单测、开发板测试步骤、判据、验证记录 |
| [troubleshooting.md](troubleshooting.md) | 现象、原因、检查方法、处理 |

## 术语

| 术语 | 指代 |
|---|---|
| QAI | `DxgkDdiQueryAdapterInfo` 与它收到的查询类型 |
| dxgkrnl | Windows 图形内核，负责调用 GPU 内核驱动的 DDI |
| VidMm | dxgkrnl 中的显存管理组件 |
| 只计算变体 | `ComputeOnly = 1` 的构建产物，设备类为 ComputeAccelerator |
| 显示变体 | `ComputeOnly = 0` 的构建产物，可开显示 |
| `GpuDisplay` | 显示开关，`StartDevice` 读一次，结果缓存在 `RKG_DISP` |

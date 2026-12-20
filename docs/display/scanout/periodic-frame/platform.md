# 周期帧通知的硬件与系统事实

本文件写系统对周期帧通知的规则、VOP2 的行标志与中断位，以及两台 HDMI 显示器上的判读。

VOP2 的寄存器偏移与写读语义见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)与[垂直同步中断的硬件事实](../vsync/platform.md)。

## 系统的规则

| 规则 | 原文或头文件 | 出处 |
|---|---|---|
| 两个 DDI | `DxgkDdiCreatePeriodicFrameNotification`、`DxgkDdiDestroyPeriodicFrameNotification`，都在 PASSIVE 调用 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_createperiodicframenotification]`；`[SDK: km/dispmprt.h:2919-2920]` |
| `Time` 的含义 | "Represents an offset before the VSync. The Time value may not be longer than a VSync interval while in VSync mode. In units of 100ns." | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_createperiodicframenotification]` |
| 编号 | `NotificationID`："used to track which interrupt has fired"，上报时原样交回 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_createperiodicframenotification]` |
| 句柄 | `hNotification` 由驱动给出，毁通知时原样交回 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_createperiodicframenotification]` |
| 返回码 | `STATUS_SUCCESS`、`STATUS_NO_MEMORY`、`STATUS_INVALID_PARAMETER`、`STATUS_UNSUCCESSFUL` | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_createperiodicframenotification]` |
| 上报的类型 | `DXGK_INTERRUPT_PERIODIC_MONITORED_FENCE_SIGNALED` = 14，数据是 `PeriodicMonitoredFenceSignaled { VidPnTargetId, NotificationID }` | `[SDK: shared/d3dkmddi.h:716]`、`[SDK: shared/d3dkmddi.h:1134-1138]` |
| 应用一侧的对象 | `D3DDDI_PERIODIC_MONITORED_FENCE` = 6：`hAdapter`、`VidPnTargetId`、`Time`（100 ns），出参是栅栏值的两个只读地址 | `[SDK: shared/d3dukmdt.h:1398]`、`[SDK: shared/d3dukmdt.h:1875-1888]` |
| 只计算变体 | 两个 DDI 在"must not be provided in an MCDM driver"之列 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/mcdm-implementation-guidelines.md:215-233]` |
| 挂表的位置 | `DRIVER_INITIALIZATION_DATA` 的两个槽位，WDDM 2.2 起 | `[参考: ext-src/windows-driver-docs-ddi-dispmprt/wdk-ddi-src/content/dispmprt/ns-dispmprt-_driver_initialization_data.md:532-538]` |

- `Time` 不长于一帧。超过一帧的请求由驱动拒绝（`STATUS_INVALID_PARAMETER`），见 [reference.md](reference.md#建与毁的返回码)。
- 上报之后必须排 DPC；这条与垂直同步上报相同，见[上报必须配 DPC](../../../external/dxgkrnl/flip-vsync.md#垂直同步的上报)。
- 系统侧的栅栏值是内存里的一个 64 位计数，本驱动只上报"到时刻了"，不写栅栏值 `[推断]`。

## VOP2 的事实

| 事实 | 字段与含义 | 位置 |
|---|---|---|
| 行标志的比较值 | `dsp_line_flag_num_1` `[28:16]`、`dsp_line_flag_num_0` `[12:0]`：标志中断触发时的显示行号，取值范围 0～`DSP_VTOTAL`−1 | `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6185-6289]` |
| 行标志中断 | 端口 0 的行计数等于设置的行标志值时触发 | `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:990-1010]` |
| 中断使能位 | `intr_en_line_flag1` 是 bit3，`intr_en_line_flag0` 是 bit2 | `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6609-6615]` |
| 帧开始（场） | `intr_en_fs_field`、`intr_status_fs_field`：场开始中断的使能与状态位 | `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6597-6732]` |

- `NUM0` 由模式设置的时序写组写成场有效结束行；本模块只用 `NUM1`，不动 `NUM0`。
- `LINE_FLAG` 是影子寄存器：写后读回仍是旧值，随本口的 `CFG_DONE` 在下一帧生效，见[第一个口接管的设计](../port0-takeover/design.md#写第一个口的寄存器)。
- TRM 没有写帧开始（场）中断在一帧的第几行触发。驱动在 ISR 里读一次 `dsp_vcnt` 记作帧开始行，比较行从它往前推。
- 同一个视频端口只有一条 `NUM1`，因此同一目标上的通知必须共用一行。

## 帧开始中断所在的行

- 本口点亮之后，第一帧的帧开始中断到达时 `dsp_vcnt` 的读数就是帧开始行。驱动记下第一次读数并写一行日志，之后变化时再写。
- 还没有读到过时按 0 计算：比较行等于总行数减换算出的行数，落在帧首之前的同一行 [推断]。
- 开发板实测的 `dsp_vcnt` 在 1080p60 上于 49～1097 之间变化（见[可变刷新率的硬件事实](../vrr/platform.md#开发板实测值)）；帧开始行本身的读数要在[测试](testing.md#第一组：不改任何口的刷新率)里取回。

## 两台 HDMI 显示器的判读

| 显示器 | 时序 | `NUM1` 的范围 | 说明 |
|---|---|---|---|
| Pixio PX27U Wave | 3840×2160@60 | 0～2249 | 总行数 2250；通知在请求时刻之前 `Time` 的位置触发 |
| Linkr 1080P60 | 1920×1080@60 | 0～1124 | 总行数 1125；`Time` = 20000（2 ms）约合 135 行 |

- 两台显示器都与行标志无关：行标志由 VOP2 的扫描计数器触发，显示器只接收画面。
- 两台都不声明可变刷新率（判读见[可变刷新率的硬件事实](../vrr/platform.md#两台%20HDMI%20显示器的判读)），因此本模块的帧开始行按名义时序取，不涉及拉长的那一段。
- 目标 2（DP）只有接上显示器并且点亮之后才有行标志与帧开始中断。

## 开发板实测值

| 项目 | 值 |
|---|---|
| 1080p60 的总行数 | 1125（`vtotal_vs_end 0x04650005`） |
| 2160p60 的总行数 | 2250（Pixio 的首选时序） |
| 帧开始行 | 未取回；判据见 [testing.md](testing.md#第一组：不改任何口的刷新率) |
| `kmtprobe pfn` 的提前量 | 未取回；判据同上 |

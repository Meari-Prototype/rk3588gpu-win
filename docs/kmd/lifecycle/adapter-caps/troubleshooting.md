# 适配器能力报告的排障

- 文档号：`KMD-LC-CAPS`。

本文件列查询相关的现象与处理。系统的检查顺序与原因码见[适配器启动与显示能力查询](../../../external/dxgkrnl/adapter-startup.md)。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 蓝屏 `0x7E`（`0xC0000005`），落在 dxgmms2 的 VidMm 初始化 | `PHYSICALADAPTERCAPS` 的 `DxgkPhysicalAdapterHandle` 为 0，系统拿空句柄读 PnP 键名 | 看启动日志有没有 `I qai: type 15 (PHYSICALADAPTERCAPS) in 4 out 24 -> 0x00000000`，以及转储的调用栈 | 回 `StartDevice` 存下的 `DeviceHandle`；`StartDevice` 之前返回 `STATUS_DEVICE_NOT_READY` |
| 事件 549，`W ddi: QueryAdapterInfo -> 0xc000000d (type 1 DRIVERCAPS, …)` | 显示变体的 `FlipCaps.FlipOnVSyncMmIo` 为 0 | 看同一轮的 `I qai: DRIVERCAPS preemption granularity … presentation caps 0x… flip caps 0x…` 的 flip caps 值 | 显示变体置这一位；只计算变体不用 |
| 事件 549，`I qai: type 16 (DISPLAY_DRIVERCAPS_EXTENSION) in 0 out 4 -> 0xc00000bb` | 显示没开（`GpuDisplay = 0`），或显示上下文没建起来 | 查启动日志的 `GpuDisplay`、`disp` 行与注册表值 | 要么开显示重跑，要么按只计算变体的判据运行 |
| 事件 549，`I qai: type 20 (DISPLAYID_DESCRIPTOR) … -> 0xc000000d` | `TargetId` 不是本驱动上报的子设备号 | 对照 `PortMask` 与目标号；UID 0 恒有，UID 1 只在第 2 口存在时有效 | 驱动按子设备判；调用方按上报的子设备数量查 |
| `W qai:   UMDRIVERPRIVATE: bad header magic 0x00000000 version 0 type 0` | 系统没把用户态的头传进来，或工具没填头 | 看同一行的 `from In/Out` 与字节数 | 无头时按 `VERSION` 回答；按子类型的查询经 Escape |
| `W qai: QUERYSEGMENT4 second pass: 1 descriptor slots for 2 segments; reporting 1` | 系统给的描述符槽位少于要报的段数 | 看同一行的槽位数与首趟回的段数 | 驱动只写放得下的条数；确认第二趟的 `NbSegment` 入参 |
| `W ddi: QueryAdapterInfo -> 0xc0000023 (type 11 QUERYSEGMENT4, …)` | 输出缓冲小于一个 `DXGK_QUERYSEGMENTOUT4` | 看同一行的 `in`、`out` 字节数 | 驱动返回缓冲不足；调用方按结构大小重发 |
| `W ddi: QueryAdapterInfo -> 0xc000000d (type 13 GPUMMUCAPS, …)` | 适配器序号非 0，或输入不足一个索引结构 | 看 `in` 字节数 | 只接受适配器 0 |
| `0xE01` 输出里出现 `unknown_qai type=NN` | 系统查询了本驱动不实现的类型 | 对照 [reference.md 第 1 节](reference.md#1.%20应答的类型) 的类型号 | 可容忍的类型不动；出现在启动关键路径上时按系统要求补实现 |
| 内核日志每秒出现 `W ddi: QueryAdapterInfo -> 0xc00000bb (type 24/25/26 …)` | 性能数据三类返回不支持 | 看类型号与频率 | 本驱动报 0 并降噪日志，见 [design.md](design.md#为什么性能数据报%200%20而不返回不支持) |

> 注意：计数随设备加载清零，读到的是本次加载以来的累计。判某个类型"系统问过没有"时，先重启设备再读。

# 时间戳频率与校准的设计

本文件写运行时与驱动在时间戳频率与时钟校准上的分工、时间基的来历，以及取不到频率与计数时的处理。接口与日志行见 [reference.md](reference.md)。

## 运行时与驱动的分工

D3D12 的时间戳频率与时钟校准由运行时经内核取，驱动不填任何 DDI 项：DDI 里没有取时间戳频率或校准值的入口 [SDK: um/d3d12umddi.h:18339-18350]。运行时调 `D3DKMTQueryClockCalibration`，内核的 `RkgDxgkCalibrateGpuClock` 回三个值 [参考: driver\ddi.c:2781-2820]：

- `GpuFrequency`：内核的 `Dev->GpuCntFrq`，单位 Hz。它是 GPU 一侧的时基：系统计数器的频率，启动时读 `CNTFRQ_EL0` 取得。开发板上是 24 MHz。
- `GpuClockCounter`：读 GPU 的 `GPU_TIMESTAMP`。
- `CpuClockCounter`：读 QPC。它是 CPU 一侧的计数，由系统按 QPC 的频率折算。

用户态驱动这一侧的时间基来自 kmod 设备：`props.timestamp_frequency` 是内核经 DEV_QUERY 的 TIMESTAMP_INFO 报的频率，`pan_kmod_query_timestamp` 读同一个 TIMESTAMP_INFO 的当前计数 [参考: mesa\src\mesa-26.0.8\src\panfrost\lib\kmod\pan_wddm_kmod.c:3577-3587]。驱动因此做两件事：

- 建队列时读这两项，写进建成行，供开发板上与运行时取的频率对照。
- 取不到时写一行原因，队列仍然建成。

驱动不建时间戳对象，不改内核的时间基，也不参与运行时的校准计算。

## 时间基的来历

三个值同一个来源：

- 内核的 `GpuCntFrq` 与 `GPU_TIMESTAMP` 是同一个时钟：`GpuFrequency` 就是 `GpuCntFrq`，`GpuClockCounter` 就是 `GPU_TIMESTAMP` 的当前值。
- kmod 的 `props.timestamp_frequency` 由内核经 DEV_QUERY 报出，与 `GpuFrequency` 是同一个频率；`pan_kmod_query_timestamp` 读的当前计数与 `GpuClockCounter` 是同一个计数器。
- 因此 GPU 写进命令流的时间戳、驱动建成行里的频率与计数、运行时的校准值，三者是同一个时间基。GPU 写的时间戳按建成行的频率折算成纳秒，与运行时按校准值折算的结果一致。

GPU 一侧与 CPU 一侧的频率不要求相同。`GpuFrequency` 是系统计数器的频率；`CpuClockCounter` 是 QPC 的计数，按 `QueryPerformanceFrequency` 的值折算。虚拟机监控程序运行时两者不等：开发板实测 QPC 为 10 MHz，GPU 时间戳为 24 MHz。内核不把 QPC 的频率当作 GPU 时间戳的频率，取值的次序与依据见[性能数据与时钟校准的平台事实](../../../kmd/diagnostics/perf-data/platform.md)。用户态驱动只用这个频率换算 GPU 时间戳，不用它换算 QPC 计数。

开发板上核对时，`d3d12probe -queue` 的 `que_ts` 取 `GetTimestampFrequency`，与建成行的 `timestamp frequency` 比对；同一队列两次 `GetClockCalibration` 的 GPU 计数差按频率折算，与 CPU 计数差按 QPC 频率折算，两者相差不超过 1%。

## 取不到时的处理

`panvk_d3d12_internal_timestamp_info` 在下列情况返回假：

- 逻辑设备或它的 kmod 设备为空。
- 两个输出之一为空。
- kmod 报的频率为 0（没有可用的时间基）。

返回假时两个输出写 0，PanVK 一侧写一行原因（对象、字段与取值）。前端仍把队列建出来，建成行的两项写 0，并另写一行"时间戳频率与计数取不到"；这一行写出后端项是 NULL（本档没有这一项）还是返回假。取不到只影响这一行日志，不影响队列、提交与栅栏。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 不填任何 DDI 项 | DDI 没有取时间戳频率或校准值的入口；运行时自己经内核取 | 在设备核心表里加一个驱动自定的项 | [SDK: um/d3d12umddi.h:18339-18350] |
| 频率与计数取自 kmod 设备 | 与内核报告给运行时的 `GpuFrequency`、`GpuClockCounter` 相同 | 驱动自己读 GPU 寄存器或自己算频率 | [参考: driver\ddi.c:2781-2820] |
| 建成行写频率与计数 | 开发板上能直接与 `GetTimestampFrequency` 对照，排查时间基不一致 | 只在详细日志里写 | [推断] |
| 取不到时队列仍然建成 | 时间戳只进日志，不参与队列是否可用 | 取不到就拒绝建队列 | [推断] |
| 频率为 0 视为取不到 | 频率为 0 时无法把计数折算成时间，建成行写 0 比写一个无意义的频率清楚 | 按原样写 0 频率并当成功 | [推断] |

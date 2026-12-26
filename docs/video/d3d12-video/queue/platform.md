# 视频队列与执行的平台事实

本文件写 D3D12 对视频队列与视频命令列表的规则原文、运行时的信号与等待落在哪个上下文、视频节点的时钟校准，以及本模块第一次上板要取回的读数。本模块自己的设计见 [design.md](design.md)。

## 规则原文

视频解码与视频处理共用一份 DDI 表定义，但每类各取一份表实例；两类队列是独立的队列实例，驱动不得在解码与视频处理队列之间做隐式同步 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ne-d3d12umddi-d3d12ddi_command_queue_flags.md:87-89]：

> There are separate queue types for video decode and video processing. The video decode command queue only supports submitting video decode command lists and the video process command queue only supports submitting video process command lists. Both video decode and video process share the same DDI table definition, but separate table instances are retrieved from the driver for each type, see **D3D12DDI_TABLE_TYPE**.

> Because video decode and video processing are separate queue types, they are necessarily separate queue instances. Applications are required to synchronize between separate queue instances; therefore, drivers must not implicitly synchronize between decode and video process queues.

本模块的含义：三张视频命令列表表各有一份实例，建列表时按队列类型选表；一张视频列表上的作业在同一个视频上下文上按录制次序执行，跨队列的先后由应用的栅栏表达。两种屏障入口因此只核对位与布局，不录命令。

建命令列表时要保存这张表的运行时表句柄，建列表时经 `PFND3D12DDI_SETCOMMANDLISTDDITABLE_CB` 选表 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ns-d3d12umddi-d3d12ddi_command_list_funcs_video_decode_0032.md:102]：

> When PFND3D12DDI_FILLDDITTABLE is called for this table type, the *D3D12DDI_HRTTABLE* object must be stored to later call PFND3D12DDI_SETCOMMANDLISTDDITABLE_CB during command list creation.

受保护会话的调用规则 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_ProtectedResourceSupport.md:25]：

> Before recording one ore more operations that writes to a protected resource, PFND3D12DDI_SETPROTECTEDRESOURCESESSION_0030 must be called with a non-NULL protected resource session. Calling PFND3D12DDI_SETPROTECTEDRESOURCESESSION_0030 with NULL is required before recording one or more operations that write to non-protected resources.

本驱动不报内容保护特性。空句柄的调用进到列表公共项时接受且不写日志；非空句柄置列表错误 `E_NOTIMPL` 并写出句柄值，能力仍报"不支持"。

运行时先启用 VIDEO 扩展特性、填七张视频表、查能力，再查 NV12 与 P010 的格式支持；都通过之后才交出视频设备，应用此后才能建视频队列与视频命令列表。次序与依据见[视频接口的平台事实](../ddi/platform.md)的"运行时交出视频设备的条件"。

## 运行时的信号与等待落在哪个上下文

一条运行时队列对应多个内核上下文时，运行时的 GPU 信号与等待落在哪一个上下文，D3D12 的文档没有写出原文。在 `ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/`、`ext-src/ms-win32-direct3d12/desktop-src/direct3d12/` 与 `ext-src/DirectX-Specs/d3d/` 中按 `Signal`、`Wait`、`context`、`queue` 查过，未见原文。

本模块按"全部次序经主上下文"安排：主上下文排在计划的第一个；从属上下文与伴随队列的每一段都先 GPU 等主上下文上信号出的段起点 P。运行时若按队列的第一个上下文、或按登记在该队列下的全部上下文发信号与等待，两种做法都成立；前一种只需要主上下文的段起点，后一种的其余上下文也已经排在 P 之后。

这一点由第一次上板读回的 B3 确认：在 `-vaux` 运行期间取一次 dxgkrnl 的 ETW，读解码队列的 `Signal` 与 `Wait` 落在哪个上下文句柄，再与驱动日志的组建成行逐项对照。落在主上下文之外的次序与上面的安排不符时，需要改上下文组的次序或把从属上下文的最后一段接回运行时信号的上下文。

## 视频节点的时钟校准

D3D12 的时间戳频率与时钟校准由运行时经内核取，DDI 没有取时间戳频率或校准值的入口 [SDK: um/d3d12umddi.h:18339-18350]。用户态调 `D3DKMTQueryClockCalibration` 时，内核的 `RkgDxgkCalibrateGpuClock` 对视频节点返回 `STATUS_NOT_SUPPORTED`：视频单元没有按节点的时钟计数器，频率与节点 0 相同，按节点标定没有单独的意义（`driver/ddi_misc.c` 的 `RkgDxgkCalibrateGpuClock`）。原因行只写第一次，之后只计数，原文见[视频引擎节点的参考](../../engine/nodes/reference.md)的"`CalibrateGpuClock`"：

```
W ddi: CalibrateGpuClock on device <设备>: node 1 engine 0 -> 0xc00000bb (STATUS_NOT_SUPPORTED): the video unit has no per-node clock counter, its frequency is the GPU one; the same reason is only counted after this (n=1)
```

本模块的含义：解码与编码队列的建成行写出后端交回的时间戳频率与当前计数；两者取不到时建成行写 0 并写一行原因。视频队列的时间戳是否与节点 0 相同由 B5 读回，时间戳查询的做法归辅助命令模块。

## 上板取回的读数

下列读数在开发板上由 `-vaux` 运行期间取回，写进本表与 [testing.md](testing.md) 的验证记录。日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`，探针用同一分支编出的 `d3d12probe.exe`。

| 编号 | 事实 | 读哪一行 | 结论 |
|---|---|---|---|
| B2 | 运行时建三类视频队列时传给驱动的 `QueueFlags` 原值；处理队列落在节点 0 是否被接受 | 建成行的 `queue flags 0x%x` 与 `type %s` | 未验证 |
| B3 | 一条运行时队列带多个上下文时，`Signal` 与 `Wait` 落在哪个上下文 | dxgkrnl 的 ETW 中的上下文句柄，与组建成行的 `context %p` 对照 | 未验证 |
| B4 | 视频节点上下文 GPU 等一条由 CPU 信号的监视栅栏是否可用、延迟多少 | 诊断开关打开后的 `video segment probe` 行的 `companion_us` 与 `deferred_signal_to_gpu_us`；后者是 CPU 信号 X 到主上下文在"等 X"之后的下一包完成的时间，字段含义见 [reference.md](reference.md) 的"诊断行" | 未验证 |
| B5 | 视频队列的 `GetTimestampFrequency` 与节点 0 是否相同 | 建成行的 `timestamp frequency %llu` 与 `-vaux` 明细行的 `type=<类> … timestamp_frequency=<Hz> freq_hr=0x…` | 三类视频队列都是 24000000 Hz，与节点 0 相同（读数见[辅助命令的平台事实](../aux-commands/platform.md)的"开发板读数"） |
| B8 | 一个进程在一个视频节点上能建几个上下文、建一个要多久 | 组建成行的 `create %llu ns` 与 `contexts=%u` | 未验证 |

B4 的延迟只在诊断开关打开时写出。B3、B5 与 B8 的读数同时用来核对本模块的上下文次序与频率来源；读数与安排不符时，按"运行时的信号与等待落在哪个上下文"一节的两种做法之一修改。

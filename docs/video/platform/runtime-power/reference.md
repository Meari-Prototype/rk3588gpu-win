# 运行时电源的参考

本文件写开关 `VideoRtpm` 的取值、F 状态与组件的常量、组件表的规则与组合、组件的名字与 GUID、`POWERCOMPONENTINFO` 的字段、日志行与计数。规则的设计理由见 [design.md](design.md)，外部规则见 [platform.md](platform.md)。

## 开关 `VideoRtpm`

`REG_DWORD`，在服务键的 `Parameters` 子键下，启动设备时读一次（`driver/video_hw.c` 的 `RkgVidRtpmSwitchRead`）。

| 取值 | 含义 |
|---|---|
| 0 | 驱动自管、不报组件且 0xE08 回填 mode 0（`gpudiag state` 不打印逐组件行）；单元仍按需上电、空闲 100 ms 由驱动下电 |
| 1 | 报 WDDM 电源组件：系统判空闲并下发 F 状态请求，驱动按请求关断与打开节点（本板无 PEP，系统不下发 F1，不作缺省） |
| 2（缺省） | 驱动自管：组件表照建但不报告，单元首次使用或作业到达按需上电、空闲 100 ms 由驱动下电；0xE08 回填 mode 2，`gpudiag state` 打印逐组件行 |

- 其它取值按缺省 2 处理并写一行 `W`；值存在但不是 `REG_DWORD`（含长度超过 4 字节）按缺省 2 处理并写一行 `W`；值或 `Parameters` 键不存在按缺省 2 处理、不写日志。两个拒绝原因各只写第一次。
- 取值 2 不是一次性的取值，不写回注册表。
- 回到 D0 不重读：组件数在一次启动设备之内不能变。

## 常量与取值

| 常量 | 值 | 说明 |
|---|---|---|
| `RKG_VID_RTPM_COMP_MAX` | 16 | 组件表的容量：节点 0、现在的十一个视频节点（含四个 `VEPU121-<n>`、`RGA3` 与 `IEP2`）共 12 个，加一个显示控制器的组件，留出余量 |
| `RKG_VID_RTPM_IDLE_MS` | 100 | 驱动自管的空闲时长（毫秒） |
| `RKG_VID_RTPM_IDLE_DUE` | −1000000 | 同一时长的相对到期时间（`KeSetTimer` 以 100 ns 计） |
| `RKG_VID_RTPM_VIDEO_FLAGS` | `0x6` | `DriverCompletesFStateTransition`（`0x2`）与 `TransitionTo_F0_OnDx`（`0x4`） |
| `RKG_VID_RTPM_PC_IN_SIZE` | 4 | `POWERCOMPONENTINFO` 的入参长度：一个 `UINT` 组件序 |

F 状态的取值（`RkgVidRtpmFState`）：

| 状态 | `TransitionLatency`（100 ns） | `ResidencyRequirement`（100 ns） | `NominalPower`（µW） |
|---|---|---|---|
| F0 | 0 | 0 | 100000 |
| F1 | 1980000（198 ms） | 1000000（100 ms） | 0 |

- F1 的 `TransitionLatency` 取开发板实测 vdec0 上电链最长耗时 98.713 ms 的 2 倍，向上取整到 1 ms。同包的另两次为 96.332 ms、98.146 ms；AV1 的上电链 51.364 ms；vdec0 的下电链 74.787～80.157 ms。
- 100 ms 的 `ResidencyRequirement` 与驱动自管的空闲时长取主线 rkvdec 的自动挂起延时。30 帧每秒的播放两帧之间约 33 ms，不会在播放中反复下电。没有 PEP 时这几个值只供系统参考 [推断]。

一次切换的动作（`RkgVidRtpmPlan` 的返回值）：

| 动作 | 什么时候 |
|---|---|
| 无事 | 已在目标状态 |
| 下电 | 要 F1，且整卡复位未进行、复位未待处理、队列为空且没有作业在执行 |
| 上电 | 要 F0，且整卡复位未进行 |
| 忙拒绝 | 要 F1，但队列不空或有作业在执行 |
| 复位拒绝 | 要 F1，但复位待处理 |
| TDR 拒绝 | 要 F1，但整卡复位进行中 |
| TDR 推迟 | 要 F0，但整卡复位进行中：留着请求，复位之后再做 |
| 停止跳过 | 设备正在停止 |

判定次序：停止中 → 已在目标 → 要 F1 时依次看整卡复位、复位待处理、忙 → 要 F0 时整卡复位推迟。

驱动自管的空闲判定 `RkgVidRtpmIdleArm`：开关为 2、组件在 F0、队列为空且没有作业在执行时返回 1；其余为 0。

## 组件表

规则（`RkgVidRtpmCompBuild`）：

- 开关不是 1、2，或节点表没有视频节点（只有节点 0、没有表）时，一个组件都不建，报告的组件数为 0。
- 否则组件 0 是节点 0（`StateCount` 1、`Flags` 0、没有引擎），其后每个视频节点一个组件（`StateCount` 2、`Flags` `0x6`），组件 k 的节点序是 k，主引擎与名字取自节点表第 k 项。
- 开关为 2 时表照建，报告的组件数为 0。

开关 `Parameters\DisplayRtpm` 为 1 时，`RkgRtpmCompBuildAll` 在视频的组件表之后追加一个显示控制器的组件（类型 `DXGK_POWER_COMPONENT_OTHER`），显示组件序等于视频建出的组件数；`VideoRtpm` 不是 1 时表里只有组件 0（节点 0、只有 F0）与这个显示组件（组件数 2、报告的组件数 2）。`DisplayRtpm` 不是 1 时合表的结果与上表逐字段相同。显示组件的取值、两个 F 状态与 GUID 见[显示控制器电源组件的参考](../../../display/topology/display-power/reference.md)（`DSP-TOP-PWR`）。下表是只有视频组件时的取值；`VideoRtpm` 为 1 且显示组件报告时组件数与报告的组件数各加一。

开关与节点组合的取值（节点表按主引擎的在运行标志计算；报告的组件数是 `NUMPOWERCOMPONENTS` 的回答，也是能力位为真的条件，`RkgVidRtpmCapsOn` 按它给 `DRIVERCAPS.SupportRuntimePowerManagement`）：

| 开关 | 视频节点 | 组件数 | 报告的组件数 | 组件（序 = 节点序，名字，状态数） |
|---|---|---|---|---|
| 0 | 三个 | 0 | 0 | — |
| 1 | 没有 | 0 | 0 | — |
| 1 | 1 | 2 | 2 | 0 = 节点 0 `GPU CSF`（1）、1 = `VDPU381`（2） |
| 1 | 1、2 | 3 | 3 | 再加 2 = `VDPU981`（2） |
| 1 | 1、2、3 | 4 | 4 | 再加 3 = `VEPU580`（2） |
| 1 | 1、2、3、4、5 | 6 | 6 | 再加 4 = `VDPU121`（2）、5 = `RKJPEGD`（2） |
| 1 | 1～5 加 6、7 | 7 | 7 | 再加 6 = `VEPU121-0`（2）、7 = `VEPU121-1`（2） |
| 1 | 1～9（九个视频节点） | 10 | 10 | 再加 8 = `VEPU121-2`（2）、9 = `VEPU121-3`（2） |
| 1 | 1～10（十个视频节点） | 11 | 11 | 再加 10 = `RGA3`（2） |
| 1 | 1～11（十一个视频节点） | 12 | 12 | 再加 11 = `IEP2`（2）；全部视频节点已报告 |
| 1 | 只有 10 | 2 | 2 | 0 = 节点 0（1）、1 = `RGA3`（2） |
| 1 | 只有 11 | 2 | 2 | 0 = 节点 0（1）、1 = `IEP2`（2）；IEP2 不依赖 vdec0 |
| 1 | 只有 6～9 | 5 | 5 | 0 = 节点 0（1）、1～4 = `VEPU121-0`～`VEPU121-3`（2） |
| 1 | 只有 3 | 2 | 2 | 0 = 节点 0（1）、1 = `VEPU580`（2） |
| 1 | 1、5 | 3 | 3 | 0 = 节点 0（1）、1 = `VDPU381`（2）、2 = `RKJPEGD`（2） |
| 2 | 三个 | 4 | 0 | 同开关 1 的三个节点 |
| 3（非法） | 三个 | 0 | 0 | — |

"1、2"这一行是开发板实测的节点组合：vdec0 与 AV1 上电时写 `vdec: jobs: nodes 2`。

## 组件的名字与 GUID

组件的名字是 ASCII，不长于 39 字节，写进 `DXGK_POWER_RUNTIME_COMPONENT.ComponentName`（40 字节，以 0 结尾）。GUID 由下面这条规则生成，十二个值固定写在 `driver/video_rtpm_calc.h`；以后新加节点照同一规则生成后补一行：

```
uuid5(NAMESPACE_URL, "rk3588gpu/power-component/" + 节点名)
```

节点 0 的节点名取 `GPU CSF`（`RkgDxgkGetNodeMetadata` 给节点 0 的名字）。节点 0 的 GUID 是按改名前的节点名 `Mali-G610 CSF` 生成的，改名后沿用原值，组件的身份不随显示名变化。

| 组件 | GUID | 内存里的 16 字节（前三段小端） |
|---|---|---|
| `GPU CSF` | `a4ba68b9-52f1-530a-ae1f-c6cfe5c7c82d` | `b9 68 ba a4 f1 52 0a 53 ae 1f c6 cf e5 c7 c8 2d` |
| `VDPU381` | `104853f9-fafb-50f1-a66a-c9eecc1d9e68` | `f9 53 48 10 fb fa f1 50 a6 6a c9 ee cc 1d 9e 68` |
| `VDPU981` | `9c4fe286-74be-5e16-9d9a-ec102a69c0fc` | `86 e2 4f 9c be 74 16 5e 9d 9a ec 10 2a 69 c0 fc` |
| `VEPU580` | `c69692dc-5ea9-53cd-b459-9cb632fb29d6` | `dc 92 96 c6 a9 5e cd 53 b4 59 9c b6 32 fb 29 d6` |
| `VDPU121` | `1a963e44-43b3-51d6-803f-12e234629b90` | `44 3e 96 1a b3 43 d6 51 80 3f 12 e2 34 62 9b 90` |
| `RKJPEGD` | `f3645942-1684-51c3-abd3-085a0b8b5d1c` | `42 59 64 f3 84 16 c3 51 ab d3 08 5a 0b 8b 5d 1c` |
| `VEPU121-0` | `732725fd-b203-5859-9c03-3566b0a3748c` | `fd 25 27 73 03 b2 59 58 9c 03 35 66 b0 a3 74 8c` |
| `VEPU121-1` | `f6712699-f141-5a7e-9da4-e8ff5f3182af` | `99 26 71 f6 41 f1 5a 7e 9d a4 e8 ff 5f 31 82 af` |
| `VEPU121-2` | `2d9d2f02-318f-5059-b1cf-b3e962a6d7f2` | `02 2f 9d 2d 8f 31 59 50 b1 cf b3 e9 62 a6 d7 f2` |
| `VEPU121-3` | `589b645d-9113-5bc0-be6c-49f14f41c519` | `5d 64 9b 58 13 91 c0 5b be 6c 49 f1 4f 41 c5 19` |
| `RGA3` | `67a3b3f6-aebc-528e-82fc-5e8ea264ea47` | `f6 b3 a3 67 bc ae 8e 52 82 fc 5e 8e a2 64 ea 47` |
| `IEP2` | `2eb914c4-57e3-5094-81e9-977cb0dff317` | `c4 14 b9 2e e3 57 94 50 81 e9 97 7c b0 df f3 17` |

两引擎节点的两个单元按 `RkgVidRtpmNodeOrder` 排的次序切换：下电第二引擎的单元在前（`RGA3` 节点是核 1 先、核 0 后），上电反过来。

## `POWERCOMPONENTINFO` 的应答

入参是组件序（`UINT`，`DXGKARG_QUERYADAPTERINFO.pInputData`）；出参是 `DXGK_POWER_RUNTIME_COMPONENT`。

| 字段 | 偏移 | 取值 |
|---|---|---|
| `StateCount` | 0 | 1（节点 0）或 2（视频节点） |
| `States` | 8 | 每个 24 字节，按 F0、F1 的顺序填 `TransitionLatency`、`ResidencyRequirement`、`NominalPower` |
| `ComponentMapping.ComponentType` | 200 | `DXGK_POWER_COMPONENT_ENGINE` |
| `ComponentMapping.EngineDesc.NodeIndex` | 204 | 组件对应的节点序 |
| `Flags` | 208 | 0（节点 0）或 `0x6`（视频组件） |
| `ComponentGuid` | 212 | 见上一节 |
| `ComponentName` | 228 | ASCII 组件名，以 0 结尾，其余为零 |
| `ProviderCount` | 268 | 0 |
| `Providers` | 272 | 全 0 |

结构的长度是 336 字节，上述偏移与 `DXGK_MAX_F_STATES`（8）、`DXGK_POWER_COMPONENT_NAME_SIZE`（40）、`DXGK_MAX_POWER_COMPONENT_PROVIDERS`（16）由 `driver/qai.c` 的编译期断言固定。

| 情况 | 返回 | 日志 |
|---|---|---|
| 入参不足 4 字节 | `STATUS_INVALID_PARAMETER` | 一行 `W`：入参长度、报告的组件数 |
| 组件序不小于报告的组件数（含 `0xFFFFFFFF`） | `STATUS_INVALID_PARAMETER` | 一行 `W`：组件序、入参长度、报告的组件数 |
| 出参不足 336 字节 | `STATUS_BUFFER_TOO_SMALL` | 无 |
| 报告的组件数为 0 | `STATUS_NOT_SUPPORTED`，类型号进未知类型表 | 按未知类型的既有规则 |

两种拒绝各只写第一次，之后只计数（`GPU_DEVICE.RtpmHub` 的 `PcRefused` 与 `PcShown`）。

## 日志行

启动设备一次（开关为 1、2 时）：

```
I video: rtpm: mode 1 (Parameters\VideoRtpm), 3 component(s): 0 = node 0 GPU CSF (F0), 1 = node 1 VDPU381 (F0/F1), 2 = node 2 VDPU981 (F0/F1); reported 3
```

开关的拒绝（各只写第一次）：

```
W video: rtpm: Parameters\VideoRtpm value 3 is not 0, 1 or 2: using default mode 2 (driver managed)
W video: rtpm: Parameters\VideoRtpm is not a readable REG_DWORD (0xc0000024): using default mode 2 (driver managed)
```

`POWERCOMPONENTINFO` 的拒绝（各只写第一次）：

```
W qai: POWERCOMPONENTINFO on device <指针>: component 3 refused: the adapter reports 3 component(s), so only the indices below that exist (input <指针>, 4 bytes) -> STATUS_INVALID_PARAMETER; the same reason is only counted after this (n=1)
W qai: POWERCOMPONENTINFO on device <指针>: input 3 bytes is too short (needs 4): no component index (the adapter reports 3 component(s)) -> STATUS_INVALID_PARAMETER; the same reason is only counted after this (n=1)
```

切换工作项（各只写第一次）：

```
W video: rtpm: no driver object registered by DriverEntry (RkgDispDriverObject() = NULL): no runtime power work item, the system requests complete without touching the hardware and the driver's own requests wait for the next start device (the same reason is only counted after this)
W video: rtpm: the runtime power work item could not be allocated (driver object <指针>): the system requests complete without touching the hardware and the driver's own requests wait for the next start device (the same reason is only counted after this)
```

工作项以本驱动的驱动对象作 `IoObject`（`RkgDispDriverObject()`）：工作项在排队或正在执行时系统为这个对象保持一份引用，例程返回之前本驱动映像不会被卸载。生产代码里 `DriverEntry` 无条件登记，第一行只有主机单测走到。

开关为 0 时以上都不写，启动日志与没有运行时电源时逐笔相同。

## 计数

| 计数 | 含义 |
|---|---|
| `GPU_VIDEO.RtpmSwShown` | 两个开关拒绝原因的去重位 |
| `GPU_DEVICE.RtpmHub.PcRefused` | `POWERCOMPONENTINFO` 的入参拒绝次数 |
| `GPU_DEVICE.RtpmHub.PcShown` | 两个入参拒绝原因的去重位 |

## 诊断出参

每条组件的状态与计数进 Escape `0xE08` 的 `VIDEO_STATE`（`driver/rk3588gpu_wddm.h` 的 §16e，第 7 版 1048 字节），`gpudiag state` 打印为 `video_rtpm` 各行。取数在 `driver/video_rtpm.c` 的 `RkgVidRtpmStateFill` 里于运行时电源的自旋锁下取一份，`driver/video_hw.c` 的 `RkgVidDiagFill` 把这份填进出参（`driver/escape.c` 的 `RkgEscVideoState` 转交）。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 392 | `RtpmMode` | 开关 `VideoRtpm` 的取值：0 不做、1 WDDM 电源组件、2 驱动自管 |
| 396 | `RtpmComps` | 建出的组件数（含组件 0 的节点 0）；开关为 0 时 0 |
| 400 | `RtpmPmState` | 控制请求记下的电源管理状态：0 未收到、1 准备启动、2 已启动、3 已停止 |
| 404 | `RtpmIdleMs` | 驱动自管的空闲时长：开关为 2 时 100，否则 0 |
| 408 + 40k | `RtpmSeg[k]` | 组件 k 的一段，段序等于组件序；没有的组件整段为 0 |

一段的十个字段：[段内偏移 0] `Node`（节点序）、[4] `FState`（0 = F0、1 = F1）、[8] `ToF1`、[12] `ToF0`、[16] `Refused`、[20] `ArrivedInF1`、[24] `Fail`、[28] `LastDownUs`、[32] `LastUpUs`、[36] `MaxUpUs`。计数由节点切换与空闲计时器的路径按组件累加，出参只给调用时的值。`MaxUpUs` 用来核对 F1 的 `TransitionLatency`：超过 99,000 µs 时把该常量改大。

`gpudiag state` 在 `video_jobs` 各行之后打一行头，开关非 0 时每个组件再一行：

```
video_rtpm        mode 1 comps 2 pm 2 idle_ms 0
video_rtpm        comp 0 node 0 F0 to_f1 0 to_f0 0 refused 0 arrived 0 fail 0 down_us 0 up_us 0 max_up_us 0
video_rtpm        comp 1 node 1 F0 to_f1 2 to_f0 1 refused 1 arrived 3 fail 0 down_us 80157 up_us 98713 max_up_us 98713
```

组件的 `F` 后是 `FState`，其余八个数依次是 `ToF1`、`ToF0`、`Refused`、`ArrivedInF1`、`Fail`、`LastDownUs`、`LastUpUs`、`MaxUpUs`。开关为 0 时只打头一行（组件数为 0）；旧驱动回版本 1～6 时打一行 `video_rtpm not reported (version <版本>)`。

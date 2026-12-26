---
id: DSP-TOP-STIM
title: 时序提交新接口
paths:
  - driver/ddi.c
  - driver/dispout_core.c
  - driver/dispout_regs.h
  - driver/dispout_vidpn.c
  - driver/dispout_calc.c
  - driver/dispout_child.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_diagout.h
  - driver/dispout_diag.c
  - driver/dispout_hdmiqp.c
  - test/disp/test_path.c
  - test/disp/test_irq.c
  - test/disp/test_color.c
---
# 时序提交新接口

本模块把系统经 `DxgkDdiSetTimingsFromVidPn` 送来的每条路径（目标、活动、更新类型、线路格式、输出色彩空间）校验后换成提交计划的输入，再交给 `CommitVidPn` 的代码执行。接口要求 WDDM 2.2；缺省挂它，注册表把开关 `SetTimings` 写成 0 时不挂，时序提交走 `DxgkDdiCommitVidPn`。

- 文档状态：设计、接口与测试。

## 职责

- 负责：路径信息的解码与校验。`RkgDispCalcSetTimingPaths` 把每条路径换成提交计划的输入，给出拒绝的路径序号、字段与原值；纯函数，不访问硬件、不写日志。
- 负责：新接口的挂接与输出回填。`RkgDispSetTimingsFromVidPn` 在开关的取值非 0（缺省）时挂进 DDI 表；它把整张功能 VidPn 交给 `CommitVidPn` 的本体，并按系统约定回填每条路径的输出。
- 负责：按目标记下线路格式与输出色彩空间（`Tgt[].SetTiming*`），供后续按目标输出使用。
- 负责：输出色彩空间在 0（`G22_P709`）与 12（`G2084_P2020`）之间切换后的动作。提交本体成功之后，对该口重写 AVI（带 BT.2020 色度）并开或停 DRM 静态元数据信息帧（`RkgDispModeHdrSwitch`，归 [HDR10 信令](../../hdr/hdr10-signaling/README.md)）；复制模式与第一个口在 `FirstPortModeset` = 0 时按"色彩空间不支持"回 `0xD`，判定在纯函数里。
- 负责：内容类型。`RkgDispSetTargetContentType` 把系统给的内容类型记进目标，并按记录写 AVI 信息帧的 IT 内容位与 CN 字段；只在第二个口与 `FirstPortModeset` 非 0 的第一个口发。
- 不负责：AVI 信息帧的字节布局与实际写入，归 [HDMI 控制器](../../hdmi/controller/platform.md)（`DSP-HDMI-CTRL`）的 `RkgDispHdmiQpAvi*`；色彩空间切换后的 AVI 重写与信息帧开关动作归 [HDR10 信令](../../hdr/hdr10-signaling/README.md)（`DSP-HDR-HDR10`），本模块只判"什么时候切"与"能不能切"。
- 不负责：换模式本身与拓扑校验，归 [VidPn 与模式枚举](../vidpn/README.md)（`DSP-TOP-VIDPN`）与 [模式设置](../mode-set/README.md)（`DSP-TOP-MODE`）；新入口直接复用它们的代码。
- 不负责：YCbCr 的实际输出与线路位深，归 [线路格式](../../hdr/wire-format/README.md)（`DSP-HDR-WIRE`）。

## 开关与挂接

| 项 | 行为 |
|---|---|
| `Parameters\SetTimings` | `REG_DWORD`，缺省 1（常量 `RKG_DISP_DEF_SET_TIMINGS`，在 `driver/dispout_regs.h`）。与 `GpuDisplay` 同处读（`DriverEntry`，`DxgkInitialize` 之前）；非 0 值都记为 1 |
| 不写或非 0 | 显示 DDI 已挂时挂新接口，显示 DDI 共 27 项；系统在下面五条判定条件都成立时只调它，显示对象的旧接口标志为 1 时仍调 `DxgkDdiCommitVidPn`。目标模式集另报 YCbCr 4:2:0 的位，只支持 4:2:0 的模式进模式表 |
| 0 | `DxgkDdiSetTimingsFromVidPn` 这一项槽位保持 `NULL`，显示 DDI 共 24 项，时序提交走 `DxgkDdiCommitVidPn`；4:2:0 的位不报，只支持 4:2:0 的模式不进模式表；系统无法切到 HDR 色彩空间（输出色彩空间仅经新接口给出），驱动因此把开关 `HdrCaps` 按 0 处理、不报 HDR 能力，启动日志写一行 `disp: HdrCaps 1 (…) ignored, treated as 0: …` |
| 读取失败 | 键打不开或类型不是 `REG_DWORD` 时写一行 `W`，按缺省 1 处理 |
| 取值的使用 | `DriverEntry` 定下的值记在 `dispout_core.c`，挂接、模式表、目标模式集与类型 19 的应答都经 `RkgDispSetTimingsAtLoad` 取它，不再读注册表 |
| `DxgkDdiSetTargetContentType` | 不新增开关：显示 DDI 已挂时一律挂（与 `DisplayDdi` 同处判断） |
| 改后生效 | 要重载驱动 |

- 新接口的拓扑校验、换模式与记录全部走 `RkgDispCommitVidPn` 的本体（`RkgDispCommitVidPnBody`），不另写一套。
- 目标号的范围取已向系统报告的目标：入口按 `RkgDispTargetValid` 计算目标位图（与 `QueryChildRelations` 同源）交给纯函数 `RkgDispCalcSetTimingPaths`，目标号要在位图里，路径数不超过位图里的目标数。开关 `DpPort` = 1（缺省）时位图是 `0x7`，含目标 2 的路径收下，目标 2 的线路格式再按 DP 的模式表核对（`RkgDispSetTimingDpWireOk`）后进提交本体；`DpPort` = 0 时位图是 `0x3`，目标 2 回 `target`、三条路径回 `path-count`，与没有第三个目标时逐项相同。见 [reference.md 的目标号的范围](reference.md#目标号的范围)。
- 相对旧接口新增的输入是线路格式、输出色彩空间、更新类型、活动位与 `IgnoreConnectivity`。功能 VidPn 仍是整张提交，所以 `AffectedVidPnSourceId` 取 `D3DDDI_ID_ALL`；任一路径要求 `IgnoreConnectivity` 时按 `D3DKMDT_MCC_IGNORE` 提交，否则按 `D3DKMDT_MCC_ENFORCE`。
- 连接变化接口按开关挂（[连接变化](../../monitors/connector-change/README.md)）：没挂时 `TargetState.ConnectionChangeId` 是驱动给的非零常量 `1`，同一会话里保持不变；挂着时按连接变化队列的编号规则给——同一目标"最后给出的链路状态"相同就抄那一条的编号，不同就取新号并记进记录，链路状态只体现在输出里、不入队（见 [design.md](design.md#输出回填)）。

## 系统要求

系统把所有时序提交收进 `VIDPN_MGR::SetTimingsFromVidPn`，再按下面的条件选新接口或 `DxgkDdiCommitVidPn`。反汇编依据与地址见[时序提交的两个 DDI](../../../external/dxgkrnl/vidpn-modes.md#时序提交的两个%20DDI)。

| 项 | 条件 |
|---|---|
| WDDM 版本 | 适配器报的版本不低于 2.2（`DXGKDDI_WDDMv2_2`） |
| 驱动接口版本 | 初始化数据里的接口版本不低于 `0x7007` |
| 新接口 | DDI 表里的 `DxgkDdiSetTimingsFromVidPn` 非空 |
| 多平面地址接口 | 有渲染核时，`DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3` 也要非空 |
| 显示对象标志 | `ADAPTER_DISPLAY` 里的旧接口标志为 0（见 [vidpn-modes.md](../../../external/dxgkrnl/vidpn-modes.md#时序提交的两个%20DDI)） |

- 只挂 `DxgkDdiSetTimingsFromVidPn`、保留 `DxgkDdiCommitVidPn` 也可以。上面五条都成立时，同一次提交只调新接口，不再调 `CommitVidPn`；有任一条不成立时（含显示对象的旧接口标志为 1）走 `CommitVidPnOnAdapter` → `CommitVidPn` → `DdiCommitVidPn`。
- 不要求同时挂 `DxgkDdiQueryConnectionChange` 一类连接变化接口。驱动没挂该接口时，`TargetState` 的 `ConnectionChangeId` 由驱动自己给一个非零值并保持不变；挂着时由驱动按队列的编号规则给（两种模型都只要求编号非零、状态未变时与上一次相同）。
- 驱动返回失败时系统自己把每条路径改成 `ConnectionStatus` = `0xD`、`RecheckMPO` = 1，驱动不用填。
- 板上 dxgkrnl 与本节依据的映像版本相同（10.0.26100.9444）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/ddi.c` | `DriverEntry` 里读开关、挂 `DxgkDdiSetTimingsFromVidPn` 与 `DxgkDdiSetTargetContentType` |
| `driver/dispout_core.c` | `RkgDispSetTimingsWantedAtLoad`：读 `Parameters\SetTimings` 并记下取值；`RkgDispSetTimingsAtLoad`：取记下的值 |
| `driver/dispout_regs.h` | 缺省值常量 `RKG_DISP_DEF_SET_TIMINGS` |
| `driver/dispout_vidpn.c` | `RkgDispSetTimingsFromVidPn`：入口、输出回填、日志与目标记录；复制目标位图（`RkgDispSetTimingCopyMask`）；色彩空间切换的"已切换"一行（`RkgDispHdrCsNote`）；`RkgDispCommitVidPnBody` 是两个提交入口共用的本体；入口末尾按路径的 `Active` 位向显示器电源的共用入口提请求（判定是 `driver/dispout_calc.c` 的 `RkgDispCalcSetTimingPower`，共用入口是 `driver/dispout_child.c` 的 `RkgDispPortPowerRequest`）；`RkgDispSetTargetContentType`：内容类型入口、目标记录与日志 |
| `driver/dispout_calc.c` | `RkgDispCalcSetTimingPaths`、结果码与字段名的名称函数、编码名表、回填状态与挂接判定；输出编号的取法与记录同步（`RkgDispCalcCchgLinkId`、`RkgDispCalcCchgLinkSet`，连接变化队列的纯函数段）；输出色彩空间 12 的两条拓扑门槛；内容类型的映射、名称与适用范围（`RkgDispCalcTargetContent`、`RkgDispCalcContent*`） |
| `driver/dispout.h` | 原型（`RkgDispSetTimingsFromVidPn`、`RkgDispSetTargetContentType` 等）与开关名 |
| `driver/dispout_state.h` | 目标记录（`RKG_DISP_TARGET`）里 `Tgt[]` 的记录字段与内容类型记录、`RKG_DISP` 的 `SetTiming` 子结构、0xE03 的 wire 块结构 `RKG_DISP_WIRE_STATE`；只经 `driver/dispout.h` 包含 |
| `driver/dispout_calc.h` | 输入/输出/拒绝结构、线路编码 `RKG_DISP_WIRE_*`、色彩空间常量、结果码与字段码 |
| `driver/dispout_diagout.h`、`driver/dispout_diag.c` | wire 块的填充 `RkgDispWireStateFill`（原型与实现；`driver/escape.c` 的块表只转调） |
| `driver/dispout_hdmiqp.c` | `RkgDispHdmiQpAviContentSet`：按目标记录只重写 AVI 的 IT 位与 CN 字节；控制器配置与 AVI 重写也按记录填这两处 |
| `test/disp/test_path.c`、`test/disp/test_irq.c`、`test/disp/test_color.c` | `hosttest_disp` 的单元测试：`DSP-TOP-STIM set timing paths`、`DSP-TOP-STIM set timing paths: target 2 (dp)`、`DSP-TOP-STIM set timings output`、`DSP-TOP-STIM default` 在 `test_path.c`；`DSP-MON set timings connection change id` 在 `test_irq.c`；`DSP-TOP-STIM target content type` 在 `test_color.c` |

## 日志

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.mode: set timings: <n> path(s); [i] target <t> update <u> active <a> <编码> <位深>-bit cs <c> status 0x<s> [id <n>] … -> status 0x<n> (commit 0x<n>)` | `I`；提交本体失败为 `W` | 每次调用一行：路径数与每条路径的目标、更新类型、活动位、线路编码、位深、输出色彩空间与回填状态，最后是新接口的返回码与提交本体的返回码。`id <n>` 是这条路径 `TargetState.ConnectionChangeId` 的取值，只在连接变化接口挂着、整次调用走到输出回填时写；接口没挂时这一行与引入连接变化之前逐字相同 |
| `disp.mode: set timings: power: target <t> active <a> -> <b> stopped\|woken\|NOT stopped\|NOT woken\|recorded, no hardware action …` | `I`；没做成为 `W` | 聚合行之后：这条路径的 `Active` 位向显示器电源提了请求（关或开）及其结果。前面是 `disp.power: port <t> off\|on step …` 各步。规则见 [design.md 的“路径的 Active 位与显示器电源”](design.md#路径的%20Active%20位与显示器电源)，全部行见[显示器电源的参考](../../monitors/monitor-power/reference.md) |
| `disp.mode: set timings: path <i> target <t> port <t> field <字段> value 0x<值> -> <结果码>: request rejected (<n> so far)` | `W` | 路径级拒绝。同一（结果码，字段）只在第一次写出完整原因，之后只计数。结果码是 `target` 时 `rejected` 之后另写 `: the target is not one of the reported targets (reported target mask 0x<位图>)` |
| `disp.mode: set timings: call field <字段> value 0x<值> -> <结果码>: request rejected (<n> so far)` | `W` | 整次调用的拒绝（指针、路径数等），去重口径同上。结果码是 `path-count` 时 `rejected` 之后另写 `: more paths than reported targets (reported target mask 0x<位图>)` |
| `disp.vidpn: set timings: target <t> output color space <旧> -> <新> (<G2084_P2020\|G22_P709>): <switched\|deferred to the next lightup\|deferred to the wake-up (the display is off)\|NOT switched>; avi … (colorimetry <0\|1>), drm infoframe … (pkt_en <0\|1>, seq <n>), wire <编码> <位深>-bit` | `I`；失败为 `W` | 提交本体成功之后，某目标的输出色彩空间在 0 与 12 之间变了时一行；端口没点亮或显示器关着时不写硬件，记录留给点亮或唤醒；动作与读回见 [HDR10 信令](../../hdr/hdr10-signaling/README.md) 的日志行表 |
| `disp: Parameters\SetTimings 1 (<default\|registry>): DxgkDdiSetTimingsFromVidPn is hooked (…)` | `I` | 启动日志：开关的取值为 1 且显示 DDI 已挂，新接口已挂；括号里是来源，`default` 表示注册表没写。显示 DDI 没挂时没有这一行 |
| `disp: Parameters\SetTimings 0 (registry): DxgkDdiSetTimingsFromVidPn is not hooked, timing commits use DxgkDdiCommitVidPn` | `I` | 启动日志：注册表把开关写成 0，新接口没挂。显示 DDI 没挂时没有这一行 |
| `disp: Parameters\SetTimings read failed (0x…): using the default 1` | `W` | 开关读不出来，按缺省 1 处理 |
| `disp.mode: set timings: <n> path(s), path array <NULL\|present> -> <path-count\|bad-arg>: parameter error, no commit` | `W` | 路径数超过 3（目标数，`path-count`）或路径数组为空（`bad-arg`），路径没有抄进来，未调提交本体。路径数恰为 3 时路径抄得进来：已报告三个目标（位图 `0x7`）时仍然逐条校验，只报告两个（`DpPort` = 0，位图 `0x3`）时由纯函数回 `path-count`，写的是上面"整次调用的拒绝"一行 |
| `disp.vidpn: target content: target <t> content <原值> (<系统值名> -> <内容类型名>), avi itc <0/1> cn <0..3> (cn byte 0x<字节>): <结果>` | `I`；要发而没写成时为 `W` | 每次 `DxgkDdiSetTargetContentType` 一行：目标、系统给的内容类型原值与名称、映射到的内容类型、AVI 的 ITC 与 CN 字节（`0x00`/`0x10`/`0x20`/`0x30`）与结果（`avi rewritten` / `not sent (…)` / `avi not rewritten, kept for the next avi write (…)`） |
| `disp.vidpn: target content: target <t> content <原值> (<系统值名>) -> the target is not one of the reported targets (PortMask 0x<位图>): request rejected (<n> so far)` | `W` | 目标号不小于 3，或是没有报告的目标（`DpPort` = 0 时的目标 2）；同一原因只写第一次，之后只计数。目标 2 是报告了的目标时收下并记录，结果写 `not sent (…)`：DP 不发 AVI |
| `disp.vidpn: target content: target <t> content <原值> (<系统值名>) -> the display context is absent (GpuDisplay <值>): request rejected (<n> so far)` | `W` | 没有显示上下文；去重口径同上 |

坏参数与参数错时，聚合行的级别为 `W`；其中未解码的路径写 `[i] target <t> update <u> active <a> wire 0x<SelectedWireFormat 原值，8 位十六进制> cs <OutputWireColorSpace 原值> status -`，逐路径状态为 `0x0`（未填）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：路径信息的解码、校验规则、新入口的挂接与输出回填、设计选择。
- [reference.md](reference.md)：DDI 入口、纯函数的接口、结构、结果码、字段码、开关与日志行。
- [testing.md](testing.md)：单元测试与验证记录。

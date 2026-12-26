# 显示诊断的接口与快照来源

本文件写系统的显示诊断接口与两个读法收到的元素，以及驱动取一份快照时每一项的来源。每个输出字段怎样判定见 [design.md](design.md)；取数的代码在 `driver/dispout_diag.c`，判定的纯函数在 `driver/dispout_diag_calc.c`。

## 接口与两个读法

系统按适配器查询一次接口 `GUID_DXGK_DISPLAY_DIAGNOSTICS_INTERFACE`（`{962639F3-E9DC-42AB-94EB-06516DECA126}`）。接口由 `QueryInterface` 交出，版本 1、结构 48 字节，块头之后依次是 `Context`、`InterfaceReference`、`InterfaceDereference` 与两个读法（WDK 头 `km/dispmprt.h` 的 `DXGK_DISPLAY_DIAGNOSTICS_INTERFACE`）。

两个读法的入参形状相同：目标个数、元素大小、指向元素指针的数组。系统把每个目标的 `VidPnTargetId` 预填在元素的第一个字段，驱动只写其余字段。

| 读法 | 元素大小 | 元素里由驱动写的字段 |
|---|---|---|
| `DxgkDdiGetDisplayStateNonIntrusive` | 28 字节（`DXGK_DISPLAYSTATE_NONINTRUSIVE`） | 连接态、盖子、拓扑、链路、模式设置、子状态 |
| `DxgkDdiGetDisplayStateIntrusive` | 264 字节（`DXGK_DISPLAYSTATE_INTRUSIVE`） | 显示器就绪、扫描状态、采样伽马与颜色矩阵、扫描缓冲内容、硬件错误、带宽、子状态 |

没接显示器的目标只写连接态（非侵入）或子状态 `MONITOR_NOT_CONNECTED`（侵入），其余字段保留系统预置的值。目标号不小于 3 时只写子状态 `VIDPNTARGETID_NOT_FOUND`。原因：系统的说明页要求没接显示器时只填连接态，其余字段由系统忽略。

## 接口的交出

```c
NTSTATUS RkgDispDiagProvideInterface(PGPU_DEVICE Dev, PQUERY_INTERFACE QueryInterface);
```

`RkgDxgkQueryInterface`（`driver/ddi_misc.c`）按 GUID 找到这一支后整段转给上面这个函数。判定次序就是下表行的次序：`Dev` 为空时 `RkgDispDiagProvideInterface` 当场返回，其余各行在 `driver/dispdiag.h` 的 `RkgDispDiagIfaceVerdict`，四项输入是"有没有显示上下文、系统给的版本、系统给的大小、接口缓冲是否为空"：

| 次序 | 条件 | 回码 | 日志 |
|---|---|---|---|
| 1 | 适配器上下文为空（`Dev` 为空） | `STATUS_NOT_SUPPORTED` | 直接返回，不写日志、不计数：没有对象可写，系统也不会以空的适配器上下文查询 |
| 2 | `Dev->Disp` 为空（仅渲染档、MCDM 档） | `STATUS_NOT_SUPPORTED` | 第一次写一行 `W`，写明版本、大小与适配器指针 |
| 3 | `Version` 不是 1 | `STATUS_NOT_SUPPORTED` | 第一次写一行 `W`，写明请求的版本与大小、本驱动回答的版本与大小 |
| 4 | `Interface` 为空或 `Size` 小于 48 | `STATUS_INVALID_PARAMETER` | 第一次写一行 `W`，写明缓冲指针与要求的大小 |
| 5 | 其余 | `STATUS_SUCCESS` | 每次写一行 `I`，写明版本、写回的字节数、上下文与目标数 |

交出时填的字段（偏移与 `km/dispmprt.h` 的 `DXGK_DISPLAY_DIAGNOSTICS_INTERFACE` 由 `C_ASSERT` 逐项钉住）：

| 偏移 | 字段 | 写入 |
|---|---|---|
| 0 | `Size` | 48（`sizeof` 结构本身）。系统核这个值必须正好是 48，"不小于"不行 |
| 2 | `Version` | 1（`DXGK_DISPLAY_DIAGNOSTICS_INTERFACE_VERSION_1`） |
| 8 | `Context` | 适配器上下文（`PGPU_DEVICE`）。每个适配器一份，不用驱动全局 |
| 16 | `InterfaceReference` | `RkgDispDiagInterfaceReference`，只把 `Dev->DispDiag.Refs` 加 1 |
| 24 | `InterfaceDereference` | `RkgDispDiagInterfaceDereference`，只把 `Refs` 减 1。系统丢弃接口前会调它，不能为空 |
| 32 | `DxgkDdiGetDisplayStateNonIntrusive` | `RkgDispDiagGetNonIntrusive` |
| 40 | `DxgkDdiGetDisplayStateIntrusive` | `RkgDispDiagGetIntrusive` |

两个引用函数不决定接口的生命周期：接口是驱动里的静态函数表，没有要分配或释放的东西，计数只供停止设备时的计数行。

## 两个读法的入参与回码

两个读法的入参形状相同，指向的元素大小不同：

| 读法 | 入参类型 | 元素大小 | 元素指针数组的类型 |
|---|---|---|---|
| `DxgkDdiGetDisplayStateNonIntrusive` | `DXGKARG_GETDISPLAYSTATENONINTRUSIVE` | 28 字节 | `DXGK_DISPLAYSTATE_NONINTRUSIVE **` |
| `DxgkDdiGetDisplayStateIntrusive` | `DXGKARG_GETDISPLAYSTATEINTRUSIVE` | 264 字节 | `DXGK_DISPLAYSTATE_INTRUSIVE **` |

判定次序：

| 次序 | 条件 | 处理 |
|---|---|---|
| 1 | `Context` 或 `pArgs` 为空 | 回 `STATUS_INVALID_PARAMETER`，第一次写一行 `W` |
| 2 | 元素大小不等于 28（侵入 264） | 回 `STATUS_INVALID_PARAMETER`，第一次写一行 `W`，写出给的大小与要求的大小 |
| 3 | `NumOfTargets` 为 0 | 回 `STATUS_SUCCESS`，不访问数组 |
| 4 | 元素指针数组本身为空 | 按逐项失败计目标数那么多次，回 `STATUS_DEVICE_HARDWARE_ERROR` |
| 5 | 适配器不在 D0 | 回 `STATUS_DEVICE_POWERED_OFF`，第一次写一行 `W`，写出电源状态 |
| 6 | 没有显示上下文 | 回 `STATUS_DRIVER_INTERNAL_ERROR`，第一次写一行 `W`（接口不交出时系统不会调，这一格理论上到不了） |
| 7 | 逐项 | 元素指针为空：跳过这一项，计一次 `item_null`；取快照失败：该项子状态加 `ERROR_DRIVER`，计一次 `item_fail`；否则调映射函数把结果写进系统给的元素 |

| 回码 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 逐项做完；个别目标失败仍然成功（失败写在那一项的子状态里） |
| `STATUS_INVALID_PARAMETER` | 上下文、入参或元素大小不合法 |
| `STATUS_DEVICE_POWERED_OFF` | 适配器不在 D0，一个寄存器都没读 |
| `STATUS_DRIVER_INTERNAL_ERROR` | 句柄与适配器不一致（没有显示上下文） |
| `STATUS_DEVICE_HARDWARE_ERROR` | 全部目标都做不出结果（元素指针为空或取快照失败） |

映射函数直接写系统给的元素，不经过中间缓冲：镜像结构与系统结构逐字段对齐，系统预填的 `VidPnTargetId`（侵入的元素还预置了一些字段）原样留着。没接显示器的目标只写连接态或子状态，越界的目标号只写子状态。

## 适配器状态与计数

`Dev->DispDiag`（`driver/rk3588gpu.h` 的 `RKG_DISP_DIAG_DEV`）：

| 字段 | 含义 |
|---|---|
| `QueryCalls` | 本 GUID 的 `QueryInterface` 被调次数，含被拒绝的调用 |
| `Refs` | `InterfaceReference` 加、`InterfaceDereference` 减之后的计数 |
| `NonIntrCalls`、`IntrCalls` | 两个读法各被调多少次，含被拒绝的调用 |
| `CauseSeen[9]` | 九个原因各是否已写过详情行 |
| `CauseCount[9]` | 九个原因的累计次数，含写详情的那一次 |

原因的下标依次是：0 `qi_no_display`、1 `qi_version`、2 `qi_buffer`、3 `args`、4 `size`、5 `power`、6 `no_display`、7 `item_null`、8 `item_fail`。这些计数只进日志，不进 0xE01 的计数块（那张 DDI 计数表已满 64 项）。

## 日志行

| 日志行 | 级别 | 含义 |
|---|---|---|
| `ddi: QueryInterface display diagnostics version 1 (48 bytes) handed out: context <指针>, targets 3` | I | 每次交出一行；系统在每次启动适配器时查一次 |
| `ddi: QueryInterface display diagnostics version <版本> size <大小>: adapter <指针> has no display context (render-only or MCDM), the interface is not provided -> 0xc00000bb; …` | W | 没有显示上下文的第一次 |
| `ddi: QueryInterface display diagnostics version <版本> size <大小>: this driver answers version 1 (48 bytes) only -> 0xc00000bb; …` | W | 版本不符的第一次 |
| `ddi: QueryInterface display diagnostics version <版本> size <大小>: buffer <指针> is null or smaller than 48 -> 0xc000000d; …` | W | 缓冲不合法（`0xc000000d` 为 `STATUS_INVALID_PARAMETER`）的第一次 |
| `display diag: <nonintrusive\|intrusive> call <n>, <目标数> target(s), <出结论的项数> mapped, <微秒> us: <逐项目标>` | I | 每种读法的第 1 次与每第 256 次调用。逐项目标写作 `t<目标号> c<连接态> s<子状态>`；侵入读法没有连接态，写作 `t<目标号> m<显示器就绪> s<子状态>`；元素指针为空写作 `#<下标> null`，取快照失败写作 `t<目标号> fail` |
| `display diag: <读法> rejected: element size <大小>, this driver answers <要求> bytes per element -> 0xc000000d; …` | W | 元素大小不符的第一次 |
| `display diag: <读法> rejected: context <指针> args <指针> is null -> 0xc000000d; …` | W | 上下文或入参为空的第一次 |
| `display diag: <读法> rejected: adapter <指针> power state D<状态>, the display state is read only in D0 -> 0x8000000f; …` | W | 不在 D0 的第一次（`0x8000000f` 为 `STATUS_DEVICE_POWERED_OFF`） |
| `display diag: <读法> rejected: adapter <指针> has no display context -> 0xc0000183; …` | W | 没有显示上下文的第一次（`0xc0000183` 为 `STATUS_DRIVER_INTERNAL_ERROR`） |
| `display diag: <读法>: the element array is null with <目标数> target(s), every item is skipped; …` | W | 元素指针数组为空的第一次（整体回 `STATUS_DEVICE_HARDWARE_ERROR`） |
| `display diag: <读法> target #<下标>: the element pointer is null, the item is skipped; …` | W | 单个元素指针为空的第一次 |
| `display diag: <读法> target <目标号>: the snapshot failed 0x<回码>, the item reports ERROR_DRIVER; …` | W | 取快照失败的第一次 |
| `diag: stop device: display diagnostics counts: query=<n> refs=<n> nonintrusive=<n> intrusive=<n> qi_no_display=<n> qi_version=<n> qi_buffer=<n> args=<n> size=<n> power=<n> no_display=<n> item_null=<n> item_fail=<n>` | I | 停止设备时打出；本 GUID 没被查询、读法没被调、接口也没被引用过时没有这一行 |

- 同一原因的重复出现只累加 `CauseCount`，不再写 `W` 行；`W` 行的值是该原因第一次出现时的对象与取值。
- `QueryInterface` 的 `I` 行由 `RkgLogQueryInterface` 另写，接口名取 `driver/qiname.h`；显示诊断接口交出时不写原因，名表这一行的原因为空。

## 快照的字段来源

快照 `RKG_DISP_DIAG_SNAP` 每个目标一份，只装原始量，不含任何判定结果。目标号就是端口号：目标 0 是第一个 HDMI 口（VP2），目标 1 是第二个 HDMI 口（VP1），目标 2 是 DP（VP0，`dispout_regs.h` 的端口表与 `dispout_vop2.c` 的 VP0 用法）。

| 快照字段 | 来源 | 取值条件 |
|---|---|---|
| `Target` | 调用参数 | 始终写 |
| `InPortMask` | `Disp->PortMask` 与这个目标那一位（目标 2 是 bit2） | 存掩码值本身，不是 0/1 |
| `Connected` | `Disp->Tgt[目标].Connected` | 热插拔去抖后的连接态 |
| `EdidValid` | `Disp->Tgt[目标].EdidValid` | DP 目标由接上处置写 |
| `LinkKind` | 目标 0、1 填 TMDS，目标 2 填 DP | 本驱动未实施 HDMI 的 FRL |
| `FrlTrained`、`FrlOk` | 恒 0 | FRL 未实施，映射函数按链路种类不用它们 |
| `DpCapsValid` | `Disp->DpTgt.Dp.CapsValid` | 能力区读到并解析成功 |
| `DpDownstreamPort` | `Disp->DpTgt.Dp.Caps.IsBranch`（DPCD 0x005 的 bit0） | 只在能力有效时取 |
| `DpTrained`、`DpLanes`、`DpRateKhz` | `Disp->DpTgt.Dp.Trained`、`.Lanes`、`.Rate` | 当前链路参数 |
| `DpClockKhz` | `Disp->DpTgt.Dp.Timing.ClockKhz` | 最近一次打开的视频时序 |
| `DpBitsPerPixel` | 恒 24 | 每像素位数（8 位 RGB 三个分量）。与 `RkgDpCalcBandwidthOk` 训练时的口径相同，填位深会把码率少算三倍 |
| `DpStreamOn` | `Disp->DpTgt.Dp.StreamOn` | 目标 2 的视频流是否打开 |
| `DpLinkStatus[6]` | `Disp->DpTgt.Dp.LinkStatus` | 最近一次读到的 DPCD 0x202～0x207 |
| `SetTimingValid`、`SetTimingActive` | `Disp->Tgt[目标].SetTimingValid`、`.SetTimingActive` | 最近一次 `SetTimingsFromVidPn` 的路径 |
| `PortPowerOff` | `Disp->Mon.PortPowerOff[目标]` | 只对目标 0、1 取，目标 2 为 0 |
| `VpLit` | `RkgDispLinkQuery(Disp, &Link, FALSE)` 的 `Lit[口]`：端口掩码含这一位、这一口没有按显示器电源关停，目标 1 另要求 `RkgDispVpLit(Disp, 1)` | 与 0xE04 的 `Lit` 同一个函数、同一个值。端口 0 由固件点亮时没有点亮记录，0xE04 也不看它。目标 2 为 0 |
| `EnabledLayers` | 归属本口 VP 的窗口里使能位为 1 的个数 | 归属取 `OVL_PORT_SEL` 的 2 位字段（序号见窗口表），使能位是 Esmart 的 `REGION0_CTRL`、Cluster 的 `WIN_CTRL0` 的 bit0 |
| `IntRaw` | 本口 VP 的 `INT_RAW`（目标 0 是 VP2、目标 1 是 VP1、目标 2 是 VP0） | 只读不清，bit4 是 `POST_BUF_EMPTY` |
| `RegsRead` | 1 表示上面两项读到了 | VOP2 窗口没映射时为 0 |
| `CharRateKhz`、`LinkMaxKhz`、`LinkWhy` | `RkgDispLinkQuery(Disp, &Link, FALSE)` 的两个口记录 | 与 0xE04 同一个函数、同一套软件记录 |
| `DpcdSetPowerValid`、`DpcdSetPower` | `RkgDpDpcdRead(&Disp->DpTgt.Dp, RKG_DP_DPCD_SET_POWER, …)`，1 字节 | 只在侵入读法、目标 2 已接、硬件可读时现读。0xE04 第 2 版块那一趟（`NoAux = TRUE`）不发 AUX：有效位置 1，值是 DP 视频流已开时的 D0（1）或未开时的 D3（3） |
| `GammaValid`、`Gamma[1024]` | `Disp->Color.TgtGammaCount[目标]` 非 0 时为 1，LUT 取 `Disp->Color.TgtGamma[目标]` | 只在侵入读法拷 |
| `CtmValid`、`Ctm[3][4]` | `Disp->Color.Ctm.Port[口].On` 与 `.Valid` 都为 1 时取 `.Matrix` | 只在侵入读法拷；目标 2 没有 3D 表路径，保持 0 |

两个 HDMI 目标的快照与 0xE04 的字段对照：

- `VpLit`、`CharRateKhz`、`LinkMaxKhz`、`LinkWhy` 与 `gpudiag link` 的第 1 版各行同源，链路记录由同一个 `RkgDispLinkQuery` 算。
- `PortPowerOff` 与 `INT_RAW` 是 0xE04 另两个字段的同一读数：`PortPowerOff` 决定扫描输出是否 `DISABLED`，`INT_RAW` 的 bit4 决定硬件错误是否为 `SCANOUT_UNDERFLOW`。

## 取数的次序与失败处理

`RkgDispDiagCollect` 分三段取数，锁的边界与各段的读数见 [design.md](design.md) 的"持锁与 IRQL"：

1. `Disp->Lock` 里一次拷完软件状态与伽马表、颜色矩阵。
2. 放锁后取 0xE04 的链路记录，`Regs = FALSE` 时它不读寄存器、不发 SCDC 事务。
3. 侵入读法读 `INT_RAW`、数使能的图层；目标 2 已接时现读 DPCD 0x600，或（0xE04 第 2 版块那一趟，`NoAux = TRUE`）按 DP 视频流推算电源态、不读。

失败与不读的处理：

| 情形 | 快照与回码 |
|---|---|
| `Snap` 为空 | 回 `STATUS_INVALID_PARAMETER`，不写任何东西 |
| 没有显示上下文（`Disp` 为空） | 回 `STATUS_DRIVER_INTERNAL_ERROR`，快照只有 `Target` |
| 目标号不小于 3 | 返回成功，快照只有 `Target`；映射函数写子状态 `VIDPNTARGETID_NOT_FOUND` |
| 目标不在端口掩码里或没接显示器 | 连接态为 0，映射函数只写没接的结论 |
| 适配器不在 D0 | 调用方不调本函数，两个读法整体回 `STATUS_DEVICE_POWERED_OFF` |
| VOP2 窗口没映射 | `RegsRead` 为 0，寄存器项按 0 处理 |
| DPCD 0x600 读失败 | `DpcdSetPowerValid` 为 0，不重试；原因由 DP 模块的 AUX 失败行写一次。0xE04 第 2 版块那一趟不读 DPCD，两个字段由 DP 视频流推算、有效位为 1，不经过这一行 |

VOP2 窗口映射不上时显示上下文建不起来（`Dev->Disp` 为 NULL，调用方在取快照之前就回 `STATUS_DRIVER_INTERNAL_ERROR`）。这一格只为快照自身的完整性。

## 与 0xE04 的关系

0xE04（`DISP_LINK`）的第 2 版出参在原有 272 字节之后按目标附三个 40 字节的诊断段，段里的字段由同一个 `RkgDispDiagCollect` 的快照与同一组映射函数得出：前四项取非侵入读法的结果，后五项取侵入读法的结果，子状态取两者的按位或。因此 `gpudiag link` 与系统两个读法的结论不会各自漂移。那一趟不发 AUX（目标 2 的显示器就绪由 DP 视频流推算），硬件不能读时只填前四项与子状态。第 2 版的分段布局与出参容量的选择见 `docs/kmd/diagnostics/diag-escapes/reference.md`。

## 编译期对齐

镜像结构与系统的结构逐字段对齐由 `driver/dispout_diag.c` 的 `C_ASSERT` 保证：

- 两个读法的元素：大小、每个字段的偏移与 `DXGK_DISPLAYSTATE_NONINTRUSIVE`、`DXGK_DISPLAYSTATE_INTRUSIVE` 相同（28、264 字节）。
- 采样伽马与扫描缓冲内容：大小、`Red`／`Green`／`Blue`／`ColorMatrix` 与两个像素值的偏移与系统结构相同。
- 映射函数用到的枚举取值（连接态、拓扑、链路、模式设置、盖子、显示器就绪、扫描状态、校验值、错误、带宽与子状态各位）逐个与系统头同值。

快照结构由 `driver/dispdiag.h` 定义，大小 4268 字节，另有编译期断言钉住它与伽马表的 1024 项；本驱动只填不判，判定全部在纯函数里。

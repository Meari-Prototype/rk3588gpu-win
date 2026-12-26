# VidPn 与模式枚举的设计

- 文档号：`DSP-TOP-VIDPN`。

本文件写拓扑校验、两个口的模式表、模式集的时序字段、模式枚举、缺省拓扑推荐与提交记账。

## 概述

两个显示源与两个目标都可以配对：源 0 或源 1 接目标 0 或目标 1。目标 t 由本口（VPt 或 ESMART）的扫描地址扫描接到它的那个源的缓冲，源号只决定用哪块缓冲。复制只指一个源接两个目标；两条路径可以用不同的有效区，每个口的桌面窗口按各自路径的缩放计划把源缩放到目标有效区。

共用数据在 `RKG_DISP` 中：`Src[].Mode` 记源模式，`Tgt[].Mode` 记目标模式，`Port0Modes` 与 `Port1Modes` 存两个口的完整时序，`Src[].TargetMask` 记每个源接到的目标，`Tgt[].Feed` 记每个目标由哪个源提供像素。

## DSP-TOP-VIDPN-SIG 模式集的时序字段

每条目标模式与监视器源模式都带完整时序：有效区、总尺寸、像素时钟、有理数刷新率、行频与扫描顺序。

- 有 EDID 模式表的目标（目标 1；开关非 0 且表非空时的目标 0）按去重列表报告：`RkgDispTargetModeTable` 给出与模式表一一对齐的去重列表，每条的时序由 `RkgDispCalcSignalFromMode` 计算。刷新率 `VSyncFreq` 是有理数：分子是像素时钟（Hz），分母是总列 × 总行，不约分、不取整，与微软样例相同（1080p60 报 148500000 / 2475000）[参考: ext-src/graphics-driver-samples/render-only-sample/roskmd/Vc4Display.cpp:507-512]；行频取整数（分母 1）。同一宽高的 60 Hz（148 500 kHz）与 59.94 Hz（148 352 kHz）因此是两组不同的值，系统能分别列出、分别提交。
- 目标模式集与监视器源模式集经同一个函数（`RkgDispModeSignalAt`）取每条的时序，两边报的是同一组值。
- 目标 0 退回接管模式时（开关为 0，或 EDID 没读到）经 `RkgDispModeSignal` 换算：取 VP2 读回的固件时序与实测帧长的整数刷新率（分母 1）；读回时序装不下这条模式时改用 CEA 的消隐量与 60/1，免得报告出总尺寸小于有效区。去重列表里某条的时序不可用时，同样经它换算。
- `DescribeAllocation` 的刷新率（`RkgDispCommitRefreshRate`）：按分配的宽高认出源，且这个源记下了提交时主路径目标 pin 的目标模式的 `VSyncFreq` 原值（`Src[s].RefreshNum`/`RefreshDen`）时回它；识别不出源（dxgkrnl 在这次 Commit 之前就描述新尺寸的主表面）时，在这个源提供像素的目标、再在它能接的目标里，取报告给系统的模式表里同宽高的第一条；接管模式的目标按读回时序换算；都没有时回 60/1。这一步只在锁里读现有的模式表，不重建、不读 EDID。

为什么不能报告 0/0：`DXGDEVICE::SetDisplayMode` 读到 `VSyncFreq.Denominator` 为 0 时记 triage `0x1BF7`、返回 `0xC000000D`，CDD 的模式设不上，主表面不交给扫描。刷新率 triage 的停用条件见 [dxgkrnl 的翻页与垂直同步](../../../external/dxgkrnl/flip-vsync.md#停用条件)。

## DSP-TOP-VIDPN-TBL 模式集的构建

立体 3D 的源模式复制、配对门禁、提交类型与目标 pin 过滤也在模式集构建路径内，见[立体 3D](../stereo/design.md)。

按目标模式表建模式集：`RkgDispTargetModeTable` 取本口的目标模式表；`RkgDispAddSourceModes` 建源模式集，`RkgDispAddTargetModes` 建目标模式集。

- 源模式的 `PrimSurfSize`、`VisibleRegionSize` 与 `Stride` 都取目标模式的值，四种旋转都一样。
- 目标模式表里的行距（上报系统的 `Stride`）是系统给这一宽度的主表面分配的行距：宽 × 4 按 256 字节向上取整（`RkgDispCalcPrimaryPitch`），与 KMD 的标准分配和 UMD 的共享表面同一规则。宽是 64 的整数倍时等于宽 × 4；720 宽报 3072、1360 与 1366 宽报 5632。提交回来的 `Stride` 因此与分配记录的行距相同：翻页的"分配与提交模式行距不同"核对不再降级，换模式与第二个口的绑定按它写窗口的 VIR。接管模式（目标 0 的表为空）同样报分配的行距，不报固件帧缓冲自己的行距。
- 只有第一条模式标 `D3DKMDT_MP_PREFERRED`；多条都标会让 DMM 选不出模式。源模式已 pin 时，目标模式集的第一条是与源同尺寸的时序（见"源模式已 pin 时的目标模式首选"一节）。
- 去重按（宽高、有理数刷新率）：`RkgDispCalcRefreshSame` 交叉相乘比较两个有理数。`RkgDispCalcModeSame` 比较两条模式的像素时钟、有效宽高与总宽高，目标 0 把固件模式排第一与提交时判模式变没变按它。

## DSP-TOP-VIDPN-PORT1 目标 1 的模式表

| 项 | 内容 |
|---|---|
| 来源 | 写 EDID 缓存时解析好的模式列表 `Tgt[1].EdidModes`（`EdidInfoValid` 为 0 时为空），由接上入口读进缓存 |
| 过滤规则 | EDID 给出的模式与锁相环有参数（查 21 档表或按算式，锁相环到 600 MHz）；有效宽高为 0 的模式丢弃。两个口的模式列表都在写缓存时按 `RkgDispEdidLimitsFor` 一处构造的上限解析一次：像素时钟上限是 min(回退开关 `HdmiMaxPixelKhz`、源端的 600 MHz、这台显示器 EDID 计算的链路上限)，宽高不超过 4096×2304；建表时不再解析 |
| 顺序 | 保持 EDID 解析顺序：首选在前，其余按面积与刷新率降序；枚举出来的第一条标 `preferred` |
| 报告方式 | 每条目标模式与监视器源模式按 `Port1Modes` 里对应那条自己的时序与有理数刷新率报告，报告给系统前按宽高与有理数刷新率去重：同宽高、同刷新率只留第一条 |
| 取不到 | 回落到 1080p60（VIC 16）一条，第二个口仍有一个可用模式 |
| 存处 | `RKG_DISP.Port1.Port1Modes` 存完整时序，`Tgt[1].Mode` 存宽高、行距（`RkgDispCalcPrimaryPitch`，宽 × 4 按 256 字节取整）与 A8R8G8B8 |

- 每次枚举都按缓存重建模式表；接上时或换显示器后 EDID 变了，模式表跟着变。
- 复制里的目标 1 也报这张表（复制不再借用目标 0 的表）：目标模式集、监视器源模式集与换模式都按它，两个口可以各用自己的刷新率。
- 去重的例子：Pixio 的首选 4K60 详细时序与 VIC 97 并成一条，1080p60 详细时序与 VIC 16 并成一条。
- 两个 HDMI 口的表由同一个函数 `RkgDispPortModeTable(Disp, Port)` 建，日志也同一种：每次重建写 `disp.vidpn: target <t> mode list: … reported <去重后> after dedup …` 一行，内容（条数、可用条数、第一条、链路上限、首条是不是固件模式或是不是回落）的签名与上一次相同时降为 `D`，变了（含第一次、换了显示器）时是 `I`，并紧跟去重后每条模式一行。目标 1 回落时第一条的说明写 `no usable edid mode, 1080p60 fallback`。目标 2（DP）用自己的建表函数，见[目标 2（DP）的模式表](#DSP-TOP-VIDPN-DP%20目标%202%20的模式表)。
- 去重与认模式都是纯函数：`RkgDispCalcPort1ReportModes` 去重，`RkgDispCalcModeMatch` 按系统 pin 的整组时序在表里精确认那一条。目标 0 共用这两个函数。主机单测 `D60 port1 pick` 用 Pixio 经新入口（600 000 kHz）与旧入口两份真实模式表核对表的内容与去重，`D136 refresh rational` 核对有理数刷新率与精确认模式。

## DSP-TOP-VIDPN-PORT0 目标 0 的模式表

目标 0 的模式表与目标 1 用同一条规则，只多两条第一个口特有的规定：固件模式排第一，取不到时不回落 1080p60。

| 项 | 内容 |
|---|---|
| 什么时候有 | 换模式的开关 `FirstPortModeset` 非 0 才建；为 0 时没有这张表，目标 0 只报告接管模式一条 |
| 来源 | `Tgt[0].Edid`。EDID 每次接上只读一次（`RkgDispPort0EdidReadOnce`，`Port0EdidTried`）：主要由子设备 0 的描述符查询读，描述符没查过时由重建入口补读，两处的规则是同一个函数 |
| 过滤规则 | 与目标 1 相同：EDID 给出的模式与锁相环有参数取交集，有效宽高为 0 的模式丢弃（`RkgDispCalcPort0Table` 直接调用 `RkgDispCalcPort1Modes`）。像素时钟上限 min(`HdmiMaxPixelKhz`, 600 000 kHz, 这台显示器的链路上限)，宽高不超过 4096×2304。表不按固件帧缓冲的长度过滤：换模式选不出够长的扫描地址时关掉图层、等翻页送来够长的缓冲 |
| 顺序 | 固件点的模式（快照时钟加 VP2 读回的时序）在表里时排第一，其余保持 EDID 解析顺序；不在表里时顺序不变，首选是 EDID 的首选 |
| 报告方式 | 与目标 1 相同：报告给系统前按宽高与有理数刷新率去重（`RkgDispCalcPort1ReportModes`），每条按自己的时序与有理数刷新率报告 |
| 取不到 | 表为空，目标 0 退回接管模式，与开关为 0 时相同；不回落 1080p60 |
| 存处 | `RKG_DISP.Port0.Port0Modes` 存完整时序，`Tgt[0].Mode` 存宽高、行距（`RkgDispCalcPrimaryPitch`，宽 × 4 按 256 字节取整）与 A8R8G8B8。容量与目标 1 相同，是 EDID 解析的模式上限 `RKG_DISP_EDID_MAX_MODES`（32 条）；模式集带的目标 0 时序副本（`RKG_DISP_SIGNAL.Modes`）同一容量 |

按开发板实测的两份 EDID 原文计算（主机单测 `D77 port0 edid table`）：

| 第一个口接的显示器 | 模式表 | 去重后报告 | 第一条 |
|---|---|---|---|
| Linkr（256 字节，不声明 SCDC，链路上限 340 000 kHz） | 11 条 | 10 条 | 1920×1080@60，148 500 kHz |
| Pixio PX27U Wave（384 字节，声明 SCDC，链路上限 600 000 kHz），固件 4K60 | 12 条 | 10 条 | 3840×2160@60，594 000 kHz |
| Pixio，`HdmiMaxPixelKhz` = 297 000 | 8 条 | 7 条 | 1920×1080@60；没有 3840×2160 |

- 两张表与同一台显示器接第二个口时的表按宽高与有理数刷新率逐条相同。差别只在固件模式不是 EDID 首选时：例如 Pixio 接在固件点成 1080p60 的口上，1080p60 挪到第一条，3840×2160@60 排第二。
- Linkr 的表含 1920×1080@30、1280×720@30、1024×768@30、720×576@50、720×480@60、640×480@60，以及开发板上验过的 1080p60、720p60、1360×768@60、1600×1200@30。

开发板实测：Pixio 接第一个口时，切到 3840×2160@60 与切回 1080p60 都出画面；没接显示器开机（固件点成 640×480）之后再接上 Linkr，首选是 1080p60，系统看得到 1080p60，第一个口能换过去，不必重启开发板。

首选就是表的第一条：`RecommendMonitorModes` 的监视器源模式集与 `EnumVidPnCofuncModality` 的目标模式集都只把第一条标 `D3DKMDT_MP_PREFERRED`，`RecommendFunctionalVidPn` pin 的也是第一条。源模式已 pin 时，目标模式集里与源同尺寸的时序挪到第一条再标首选，见"源模式已 pin 时的目标模式首选"一节。开发板日志里没有出现过 `recommend functional`，系统开机时恢复保存的拓扑；保存的模式不是首选时，第一次提交就是一次换模式。规则与理由见[第一个口的模式切换 › 目标 0 的模式表](../../hdmi/port0-mode-switch/design.md#DSP-HDMI-P0SW-MTBL%20目标%200%20的模式表)。

每次重建都写 `disp.vidpn: target 0 mode list: N mode(s) from edid (M pll-usable), reported R after dedup, first WxH clk K khz (F), link max L khz (WHY)` 一行，与目标 1 同一种写法，`F` 写第一条是不是固件模式（`the firmware mode, the first commit keeps it`）。内容与上一次相同时降为 `D`；表变了（含第一次）时是 `I`，并紧跟去重后每条模式一行 `disp.vidpn: target 0 mode I: WxH reported as total …`。

## DSP-TOP-VIDPN-DP 目标 2 的模式表

目标 2（DP）的表由 `RkgDispPortModeTable` 的同级函数 `RkgDispDpModeTable` 建；`RkgDispTargetModeTable` 在目标 2 已连接时改调它，之后报告给系统前的去重、几何与报时序三个目标的路径相同。

| 项 | 内容 |
|---|---|
| 什么时候有 | `PortMask` 含 bit2 且 `Tgt[2].Connected` 非 0（`RkgDispCalcDpTargetState` 回可用）；否则目标 2 的模式集为空，原因行见"拓扑校验"一节 |
| 来源 | `Tgt[2].EdidModes`：接上处置读 EDID 之后按写缓存那一处的上限解析出的模式（与两个 HDMI 口同一份解析、排序） |
| 过滤规则 | EDID 给出的模式与 DP 的判据取交集，逐条判 `RkgDispCalcDpModeOk`（纯函数 `RkgDispCalcDpModes` 按 EDID 顺序过滤）：隔行、有效区超过 4096×2304、行前肩为奇数、行同步小于 9、行后肩小于 16、链路带宽装不下、V0PLL 给不出像素时钟。判据与取舍见[显示目标接入 › 模式表](../../../usbc-dp/output/target/design.md#DPA-OUT-TGT-MODE%20模式表) |
| 链路上限 | 通道数与速率取 `RKG_DP.MaxLanes`、`RKG_DP.MaxRate`：连接器 `DpLanes` 与 DPCD `MAX_LANE_COUNT` 的较小值、HBR3 与 DPCD `MAX_LINK_RATE` 的较小值。DPCD 的上限读不到（两个都是 0）时任何模式都不通过 |
| 取不到 | 表为空，不回落 1080p60；接上处置据"模式表非空"才报告连接 |
| 存处 | 完整时序只在本函数与调用方之间的缓冲里传，`RKG_DISP` 不设按目标定长的数组（目标 2 不是口）；几何写进 `Tgt[2].Mode`（宽高、行距、A8R8G8B8），与两个 HDMI 目标同一个约定 |
| 报告方式 | 与两个 HDMI 目标相同：按宽高与有理数刷新率去重（`RkgDispCalcPort1ReportModes`），每条按自己的时序与有理数刷新率报告 |

- 日志：`disp.vidpn: target 2 mode list: …`，字段与两个 HDMI 目标的同类行相同，另加通道数与最高速率；内容与上一次相同时降为 `D`，变了时是 `I`，并另按原因写丢掉的条数（同一原因一行）。行文见[显示目标接入 › 日志行](../../../usbc-dp/output/target/reference.md#日志行)。
- 主机单测 `DPA-OUT-TGT-MODE` 用 Pixio PX27U Wave、SAMZHE 与 Linkr 三份真实 EDID：4 通道 HBR2 下 Pixio 的 12 条全保留，2 通道 HBR2 下剩 8 条（4K60 的详细时序与 VIC 97、4K50 的 VIC 96、2560×1440@120 的四条超带宽）；SAMZHE 的 14 条与 Linkr 的 11 条在 4 通道 HBR2 下全保留。

## DSP-TOP-VIDPN-TOP 拓扑校验

`DxgkDdiIsSupportedVidPn` 逐条路径检查：

| 项 | 规则 |
|---|---|
| 路径数 | 0 条（全部输出关）按支持；超过两条，或逐条取到的路径数与 `pfnGetNumPaths` 报的数不一致时按不支持（拒因 `path count`）。逐条取到的每条路径都经 `pfnReleasePathInfo` 放掉，包括取满两条之后系统还给出的那一条 |
| 路径字段 | 旋转、缩放、Gamma 类型与颜色基准的取值；三个 VidPn DDI 共用 `RkgDispVidpnPathFieldsValid` 与纯函数 `RkgDispCalcPathFieldCheck`。拒绝码：旋转、缩放与颜色基准 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED`，Gamma `STATUS_GRAPHICS_GAMMA_RAMP_NOT_SUPPORTED`；纯函数给出这里不认识的拒因时单列为 `unknown path field reason`，写出拒因码 |
| 源与目标 | 源 0、源 1 与目标 0、目标 1、目标 2 的任意配对都允许（源接目标 2 是复制）；源 2 只能连目标 2（两者都是 DP），源 2 接 HDMI 口拒绝；越界 id 拒绝（`RkgDispCalcPathAllowed`） |
| 目标 2 的连接态 | 含目标 2 的路径，在目标 2 没报出来（`DpPort` = 0，`PortMask` 不含 bit2）或连接器没有报告接上时按不支持拒绝，写路径与原因（`RkgDispCalcDpTargetState` 回原因码，`RkgDispCalcDpTargetStateName` 写文字）；同一原因只写第一次，之后计数 |
| 目标唯一 | 每个目标至多一条路径；同一个目标出现两次拒绝（`RkgDispCalcTopologyValid`） |
| 复制的目标模式 | 两条路径可以用不同的有效区：逐条路径用路径缩放核对源与目标，见"缩放的可行性"一条。目标 2 在其中时例外：两条路径的目标模式必须相同，见下一行 |
| 目标 2 的复制 | VP0 按同一模式扫描复制源的缓冲，不共用另一个口（VP2 或 VP1）的时序。该源的翻页在写完两个 HDMI 口之后也写 CLUSTER0 的窗口与混合级（与源 2 的翻页同一张表），缓冲描述记进点亮用的记录。同一源的两条路径里有一条接目标 2 时，两条已 pin 的目标模式要是同一组时序，不同按不支持拒绝（`RkgDispCalcCloneDpModeSame`），写两条路径、各自的宽高与有理数刷新率；同一原因只写第一次，之后计数 |
| 缩放的可行性 | 源与目标都已 pin 时，逐条路径用 `RkgDispCalcPathScale` 核对，判据与模式枚举相同（见"路径约束"）。不可行时按不支持拒绝，写路径、缩放、源与目标尺寸与拒因；同一原因只写第一次 |
| 复制的旋转 | 复制的两条路径都已 pin 内容旋转时两者必须相同（`RkgDispCalcCloneRotCheck`，逐对同源的路径核对）：两个目标共用一块主表面，旋转由系统合成进主表面。不同就按不支持拒绝，写两条路径与各自的旋转取值；同一原因只写第一次，之后计数 |
| 已 pin 的模式 | 已 pin 的目标模式要是该目标报告给系统的模式之一，按有效区、总尺寸、像素时钟与有理数刷新率精确对上（`RkgDispVidpnPinnedTargetMode`、`RkgDispCalcModeMatch`）；模式表已按显示器的链路上限与锁相环参数过滤，在表里就是链路与锁相环都做得到。没有 EDID 模式表的目标（目标 0 接管模式）按宽高核对。已 pin 的源模式与提交同一处核对（`RkgDispCommitSourceModeValid`：像素格式在当前开关下收不收、行距装不装得下一行）。对不上按不支持拒绝，写目标号、pin 住的整组时序与列表条数，同一目标只写第一次。源模式的五类拒绝（`Type`、`ColorBasis`、`PixelValueAccessMode`、像素格式、宽高与行距）各写一行，含场合（`is supported` 或 `commit`）、源号、字段、原值与状态码，同一类只写第一次 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-cofunctional-vidpn-source-and-target-modes.md:36] |

- 不要求候选路径已经 pin 模式。系统挑拓扑时会送来 `path 0->0 … tgt 0x0` 的候选路径，这是没有 pin 目标模式，不是驱动把模式报告成 0×0。
- 目标 2 断开时的两项：`disp.vidpn: target 2 mode list is empty: target 2 (displayport) is reported but not connected (Tgt[2].Connected 0, PortMask 0x7; later ones of this reason are not logged)`（枚举目标模式集时，每个原因只写一次）与 `disp.vidpn: is supported: path 2->2 rejected: target 2 (displayport) is reported but not connected (PortMask 0x7); status 0xc01e0306 (later ones of this reason are only counted)`。`PortMask` 不含 bit2 时原因是 `target 2 (displayport) is not reported (DpPort 0)`。
- 拒因只写第一次，之后只计数；次数挂在 `is supported` 的结束行上（`rejects:` 之后按"字段名 次数"列出，已 pin 的源模式与目标模式的拒绝也计入）。
- `UpdateActiveVidPnPresentPath` 与 `CommitVidPn` 共用同一处字段校验，`CommitVidPn` 还核对源宽高、目标有效区与路径缩放（带缩放的路径按目标矩形核对）。

## DSP-TOP-VIDPN-PAIR 路径约束

模式枚举、`IsSupportedVidPn` 与提交对"一对（源尺寸，目标尺寸）在这条路径上做不做得到"用同一个判据 `RkgDispCalcPathPairOk`（提交与绑定经 `RkgDispCalcPathScale` 调同一份规则）。输入是这条路径的窗口类别、路径缩放原值与两侧尺寸：

| 路径缩放 | 规则 |
|---|---|
| 已 pin：IDENTITY、CENTERED、STRETCHED、ASPECTRATIOCENTEREDMAX（1～4） | 只按 pin 住的那一种判。IDENTITY 要求两侧尺寸相等，尺寸不等就不可行，不改成别的缩放执行 [SDK: d3dkmdt.h:873-876] |
| 未定：UNINITIALIZED、UNPINNED、NOTSPECIFIED（0、254、255） | 同尺寸按 IDENTITY；尺寸不同时依次试 ASPECTRATIOCENTEREDMAX、STRETCHED、CENTERED，第一种可行的就是驱动执行的缩放；都不可行时回 ASPECTRATIOCENTEREDMAX 的拒因 |
| CUSTOM（5）与其它取值 | 不可行（参数不全）；路径字段核对已先拒绝这些值 |
| 窗口类别 NONE（`FirstPortModeset` 为 0 时的目标 0，不经缩放器） | 只接受同尺寸，缩放须是 IDENTITY 或未定 |

每一种缩放是否可行由缩放计划 `RkgDispCalcScalePlan` 判（倍率上限 Esmart 8 倍、Cluster 4 倍，源宽不超过 4096，Esmart 横向缩小要偶数宽）。

## DSP-TOP-VIDPN-ENUM 模式枚举

`DxgkDdiEnumVidPnCofuncModality` 先读出每条路径两侧已 pin 的模式（pivot 一侧同样读），再逐条路径做三件事。没 pin 的模式集都调成与约束（另一侧 pin 住的模式、路径已 pin 的缩放、窗口类别）同时成立的最大集合，每一对按"路径约束"一节的判据核对 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-cofunctional-vidpn-source-and-target-modes.md:46、:88]：

1. 源模式集：已 pin 或 pivot 时不动。单路径时取目标模式表里的尺寸，每个尺寸作源对目标侧（目标已 pin 时是 pin 住的有效区，没 pin 时是整张目标表）可行才留下（`RkgDispCalcPathFilter`）。源模式的 `PrimSurfSize`、`VisibleRegionSize` 与 `Stride` 都取目标模式的值，四种旋转都一样。一个源有两条路径（复制）时，源模式集在第一条路径处理时一次建好，第二条路径不再重建（`RkgDispEnumCloneSrcModes`）：候选是两张目标模式表的并集，每个尺寸要不超过共同上限（两张表各自的最大宽、高逐维取小，`RkgDispCalcCloneSrcBound`；系统提交复制时不选超过它的源模式），并对两条路径各按自己的缩放核一次（`RkgDispCalcCloneSrcModesPinned`）；同宽高只留一条，1920×1080 排第一。一条都不收时取目标 0 的整张表并写一行 `W`，写出共同上限、两张表的条数与两个窗口类别。
2. 目标模式集：已 pin 或 pivot 时不动。没 pin 时取目标模式表里对源侧（源已 pin 时是 pin 住的尺寸，没 pin 时是这条路径的源模式集）可行的条目，每条带自己的完整时序。与模式表对齐的 EDID 时序只在两者条数相等时按原下标同步搬，否则不传、按读回时序报告。源已 pin（含源是 pivot）时，先去掉与同尺寸时序刷新率冲突的其它尺寸时序（`RkgDispCalcTargetDropForSource`，规则见"源模式已 pin 时去掉刷新率冲突的目标时序"一节），再把与源同尺寸的时序挪到第一条、标首选（`RkgDispCalcTargetOrderForSource`，规则见"源模式已 pin 时的目标模式首选"一节）。一条都对不上时目标模式集原样留着并写一行 `W`（写出 pin 住的源、路径缩放与窗口类别）。
3. 路径变换支持：缩放与旋转只在没 pin（取值不是 1～4）且 pivot 不在这条路径上时更新，0、254、255 都按没 pin [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-cofunctional-vidpn-source-and-target-modes.md:110、:116]。缩放支持位按"当前已 pin 的模式"报告 [SDK: d3dkmdt.h:1046]（`RkgDispCalcScaleSupportSets`）：源与目标都 pin 住时只报这一对可行的几种（同宽高只有 Identity）；一侧没 pin 时按那一侧报告给系统的模式集逐对求并。目标 1 的窗口类别取第二个口当前的桌面窗口，目标 0 的取第一个口的桌面窗口（`FirstPortModeset` 为 0 时只报 Identity）。CUSTOM 恒不报。宽高比相同、尺寸不同（例：源 1280×720、目标 1920×1080）时，WDK 要求只报 Stretched 与 Centered："If the current pinned target and source modes have the same aspect ratio but are different sizes, the display miniport driver should set only the **Stretched** and **Centered** members. In this case DMM will clear any nonzero value of the **AspectRatioCenteredMax** member." [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/using-aspect-ratio-and-custom-scaling-modes.md:43]。源与目标都 pin 住、宽高比相同（交叉相乘相等）、尺寸不同时 `RkgDispCalcScaleSupport` 只报做得到的 Centered 与 Stretched（源 1280×720、目标 1920×1080 为 0x06；缩小时 Centered 做不到，只报 Stretched）；宽高比不同时仍然报做得到的几种（源 1280×720、目标 1360×768 为 0x0e）。WDK 原文写明这时 DMM 会清掉 AspectRatioCenteredMax，开发板上 DMM 没有清：驱动报 0x0e 时，Pixio 的源 1920×1080、目标 3840×2160 一对被 pin 成缩放 4（开发板实测）。因此驱动自己按原文报。有一侧没 pin 时按模式集逐对求并，这时宽高比相同的一对仍按做得到的报 AspectRatioCenteredMax：原文针对"当前 pin 住的源与目标模式"，没 pin 的一侧仍报旧的并集，是为了让两个口原生分辨率的源 pin 住、目标没 pin 时的回答（Linkr 0x0d、Pixio 0x0d）保持不变；开发板实测：源 1280×720 时 1920×1080 与 1360×768 两个目标都返回 `scaling support 0x0e`。旋转报告 Identity 与 Rotate90/180/270，`Offset0` = 1，其余偏移位为 0；复制的另一条路径的内容旋转已 pin 时只报同一个角度。只改本地副本再一次更新。

- pivot 是这条路径的源或目标时不动对应的一侧的模式集，但照样读出那一侧 pin 住的宽高，用来过滤另一侧和算缩放支持位：pivot 只说明这一侧的模式集保持不变 [SDK: d3dkmdt.h:1232-1236]，它 pin 住的模式仍是约束。复制的第二条路径同样读出 pin 住的源。
- 复制源的源模式集取两张目标模式表的并集里不超过共同上限的尺寸；每条对两个目标都可行（已 pin 的目标按 pin 住的有效区），同宽高只留一条，1920×1080 排第一。规则与日志见[复制模式 › 模式枚举](../../hdmi/clone-mode/design.md#模式枚举)。
- 每条路径写一行 `disp.vidpn: enum: path <s>-><t> rot <值> (<角度> deg): src … tgt … desktop <W>x<H>, scaling support 0x<位>, rotation support 0x<位>`。`desktop` 是目标有效区按角度对换后的值，用户看到的分辨率；两个支持位是本次报告给系统的值，各字段的写法见[复制模式 › 日志](../../hdmi/clone-mode/reference.md#日志)。源已 pin 而本次建了目标模式集时，`tgt added <n> mode(s) first <W>x<H>` 之后带 `(source size)`（第一条是与源同尺寸的时序）或 `(no source-size mode)`（表里没有同尺寸的时序，次序不动，系统要缩放）；去掉了刷新率冲突的时序时再接 `, <k> left out (refresh clash with the source size)`。
- `DxgkDdiRecommendMonitorModes` 每个目标（含复制里的目标 1）都按自己那张目标模式表建监视器源模式集，复制时不再借用目标 0 的表；只有第一条标 `preferred`。
- `DxgkDdiUpdateMonitorLinkInfo` 应答系统的链路信息查询，数据来自 EDID 与链路记录。

### 源模式已 pin 时的目标模式首选

只改桌面分辨率（`ChangeDisplaySettingsEx` 不带目标模式，或设置页选分辨率）时，系统先 pin 源模式，再以源为 pivot 调 `EnumVidPnCofuncModality` 取目标模式集，从中挑一条目标模式。

系统的规则与查证结果：

- 目标模式的 `Preference` 是驱动按这条路径源上 pin 住的模式判定的："Predicate specifying whether this mode is preferred by the adapter given the mode pinned on the source of the respective present path" [SDK: d3dkmdt.h:631-632]。WDDM 2.2 起这一项放进 `WireFormatAndPreference` 的低 2 位，含义不变 [SDK: d3dkmdt.h:593-607]。监视器源模式的 `Preference` 是另一回事，表示显示器自己的首选 [SDK: d3dkmdt.h:796-797]，不随源变。
- 缩放是"意图"：源与目标分辨率不同时才用调用方给的缩放，相同时一律 Identity；`DMDFO_DEFAULT` 或不设 `DM_DISPLAYFIXEDOUTPUT` 且数据库里没有记录时用适配器缺省缩放，支持 Windows 7 特性的驱动缺省是 `DC_ASPECTRATIOCENTEREDMAX` [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/scaling-the-desktop-image.md:48、:62、:95、:99]。这几条只规定"源与目标定下之后用哪种缩放"，不规定目标模式怎么挑。
- 源已 pin、目标没 pin 时系统按什么挑目标模式：WDK 文档里查不到。查过的文档：`scaling-the-desktop-image.md`、`enumerating-cofunctional-vidpn-source-and-target-modes.md`、`using-aspect-ratio-and-custom-scaling-modes.md`，以及 `DxgkDdiEnumVidPnCofuncModality`、`DxgkDdiRecommendMonitorModes`、`pfnAddMode`（监视器源模式集）的参考页。规则由 dxgkrnl.sys（26100）的反汇编查出，见下一小节"系统挑目标模式与缩放的规则"。
- 开发板实测：驱动在源 pivot 的枚举里按模式表原顺序报目标模式、第一条标首选。第一个口（Linkr）源 pin 为 1280×720 时第一条是 1920×1080，系统选了 1360×768 的信号、缩放 4（`ASPECTRATIOCENTEREDMAX`），Linkr 收到 1360×768；第二个口（Pixio）源 pin 为 1920×1080 时第一条是 3840×2160，系统选了 3840×2160、缩放 4。两次表里都有与源同尺寸的时序（1280×720@60、1920×1080@60），用 `SetDisplayConfig` 显式指定 1280×720 目标模式时可以提交，缩放 1。

驱动的做法（`RkgDispCalcTargetOrderForSource`，在 `RkgDispEnumOnePathModality` 的目标侧调用）：

1. 源已 pin（含源是 pivot）而目标没 pin 时，在过滤后的目标模式表里找与源同宽高的条目。这些条目都来自显示器的 EDID 并过了锁相环与链路上限的过滤，是显示器支持、不用缩放的时序。
2. 找到时挑一条挪到第一位，`RkgDispAddTargetModes` 把第一条标 `D3DKMDT_MP_PREFERRED`；其余条目保持原顺序，与模式表对齐的 EDID 时序同步挪。同宽高有几种刷新率时取与目标模式表第一条（显示器或固件的首选模式）刷新率最接近的一条，距离相同取靠前的；没有 EDID 时序（目标 0 接管模式）时按表的顺序取第一条。
3. 找不到同尺寸的时序时次序不动，首选仍是表的第一条，系统照旧选一条目标模式并缩放。
4. 源没 pin 时不调整，首选是表的第一条。

两个开发板组合的结果：Linkr 源 1280×720 时首选 1280×720@60（不是 1280×720@30）；Pixio 源 1920×1080 时首选 1920×1080@60（表里还有 120 Hz 与 50 Hz）；Pixio 源 1024×768 时表里没有这个尺寸，首选仍是 3840×2160@60。

这一做法本身不改变系统的选择：系统挑目标模式时不看驱动目标模式的次序与首选标记（见下一小节第 4 条）。开发板实测：做法生效后（枚举日志带 `first 1280x720 (source size)`），Linkr 源 1280×720 时系统仍选 1360×768、缩放 4。原因是系统先按刷新率约束滤掉了 1280×720 与 1920×1080（下一小节），驱动的对策是"源模式已 pin 时去掉刷新率冲突的目标时序"一节；这一节的次序与首选只符合 SDK 对 `Preference` 的定义，保留。

### 系统挑目标模式与缩放的规则

只改桌面分辨率（`ChangeDisplaySettingsEx` 只给源模式）时，系统挑目标模式与缩放的已查明规则。

本节与下一节标 `dxgkrnl.sys（26100）反汇编` 的依据，都是本机 x64 的 `C:\Windows\System32\drivers\dxgkrnl.sys`（10.0.26100.9711）的反汇编；开发板是 ARM64，它的 `dxgkrnl.sys` 是 10.0.26100.9444，主版本号同为 26100，两者没有逐函数对照 [推断]。开发板上的 `BML_PACKET` 与这里的规则相符。

1. CDS 只带源。`CDS_JOURNAL::_FillPathDescriptor` 从 DEVMODE 填源宽高、刷新率（偏好，不强制）与缩放意图：有 `DM_DISPLAYFIXEDOUTPUT` 时取 `dmDisplayFixedOutput`，否则取适配器缺省（`DmmGetDefaultScaling`），再经 `EnforceDriverModelScalingPolicy`。路径描述里不填目标区域 [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `CDS_JOURNAL::_FillPathDescriptor`]。
2. 先 pin 目标，后 pin 缩放。`BmlPinNextBestTargetMode` 调 `BmlGetNextBestTargetMode` 选定目标并 pin，然后才调 `BmlPinPathContentScaling`。源与目标同尺寸时只 pin Identity；尺寸不同时先试缩放意图（2～5），不支持时依次退到适配器缺省、Stretched、AspectRatioCenteredMax、Centered。缩放 pin 失败不会让系统换目标 [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `BmlPinNextBestTargetMode`、`BmlPinPathContentScaling`、`BmlInternalTryPinningScaling`]。因此"系统按缩放偏好 4 在支持 4 的目标里挑"不成立：缩放不参与挑目标。
3. 目标的筛选与排序。系统遍历驱动报的协同目标模式集，先用 `BmlDoesTargetModeObeyConstraint` 过滤（目标模式须被显示器模式集支持，`BmlIsSupportedByMonitorTargetMode`；路径描述带刷新率约束时，目标的场频须与约束相同，见下面"刷新率约束"），再用 `BmlCompareTargetModes` 两两比较，严格更好的才替换当前最佳，平分时保留先遇到的一条 [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `BmlGetNextBestTargetMode`、`BmlCompareTargetModes`]。比较的先后：
   1. 与 CDS 刷新率的差，按整数赫兹比（`DmmMapVSyncFromRationalToInteger`），60.015 Hz 与 60 Hz 同为 60，不分胜负；30 Hz 的排后 [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `BmlCompareTargetModesWithConstraint`、`BmlCompareTargetModeWithVirtualRefreshRate`]。
   2. 显示器偏好：取显示器源模式集里同宽高、同频率的各条模式的最高分 [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `BmlGetTargetModePreferenceOnMonitor`、`BmlGetMonitorModePreference`]。打分按模式的来源与时序类型 [SDK: d3dkmdt.h:752-757、:765-771]：来自 EDID（`D3DKMDT_MCO_MONITORDESCRIPTOR`）的详细时序 8 分，已建立、标准、扩展标准时序 6 分；注册表覆盖 9～10 分；来自驱动（`D3DKMDT_MCO_DRIVER`）的模式在 HDMI 这类有 EDID 的输出上按刷新率打分，60 Hz 为 3 分。例外：显示器模式集里恰有一条来自驱动、标 `D3DKMDT_MP_PREFERRED` 的模式，且存在 8 分的模式时，与那一条同尺寸的目标得 0xB（最高）。驱动经 `RecommendMonitorModes` 加进的模式来源一律记为 DRIVER（`DxgMonitor::MonitorModes::_InsertMonitorSourceMode`），判重只比 Id。
   3. 面积与"显示器首选模式"尺寸之差，差小的胜；面积差相同时比宽高比。显示器首选模式由 `BmlFillPreferredMonitorMode` 取显示器模式集里分数最高的第一条（上面的 0xB 例外同样适用；最高分低于 8 时取 1024×768）[参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `BmlFillPreferredMonitorMode`、`BmlCompareRegionsWithPivot`]。
   4. 之后依次比虚拟刷新率、显示器区域、线路格式。
4. 驱动目标模式的次序与 `Preference` 不参与比较。次序只在各项完全平分时起作用（先遇到的保留）。每条源 × 目标组合的结果里记着目标模式的 `Preference`（`_BmlGetPathModeListForPathTargetModes`），但上面的比较链不读它 [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `BmlCompareTargetModes`、`_BmlGetPathModeListForPathTargetModes`]。

刷新率约束（只改桌面分辨率时滤掉同尺寸与首选时序的那一步）：

1. CDS 的路径描述可以带一个有理数刷新率约束：`CDS_JOURNAL::_FillPathDescriptor` 把这条 CDS 记录里的有理数刷新率写进路径描述的刷新率约束，置约束位 24，倍数记 1 [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `CDS_JOURNAL::_FillPathDescriptor`]。应用的 DEVMODE 不带 `DM_DISPLAYFREQUENCY`（0x400000）时约束照样置位：开发板实测 `USER_CDS` 与 `DRV_CDS` 包里的 `dmFields` 是 0x00180000（只有 `DM_PELSWIDTH` 与 `DM_PELSHEIGHT`），同一次的 `BML_PACKET` 约束位与已给出位的第 24 位都置位、约束是 85500000/1424640。这两个包里 DEVMODE 各字段的偏移按 `DEVMODEW` 的布局对出，没有反汇编核对 [推断]。约束置位的条件因此不是"DEVMODE 带 `DM_DISPLAYFREQUENCY`"，具体条件没有查到。
2. `BmlDoesTargetModeObeyConstraint` 在约束位与已给出位的第 24 位都置位时调 `DMMVIDPNTARGETMODE::SupportVirtualRefreshRate`：目标模式不支持虚拟刷新率、倍数为 1 时，要求 `IsFreqWithinToleranceRange(约束, 目标场频, 0)`，即两者的"分子 × 100000 / 分母"向下取整后相等（按 0.00001 Hz 比）；60.01516 Hz 与 60.00000 Hz 不同 [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `BmlDoesTargetModeObeyConstraint`、`DMMVIDPNTARGETMODE::SupportVirtualRefreshRate`、`DMMVIDEOSIGNALMODE::IsFreqWithinToleranceRange`]。
3. 约束的来源是系统的显示模式列表 [推断]。应用只给了宽高（开发板实测：`USER_CDS` 与 `DRV_CDS` 包里的 DEVMODE `dmFields` = 0x00180000、1280×720、频率 60），带进路径描述的有理数刷新率是 85500000/1424640，即驱动上报的 1360×768 那条时序的值；同一包的路径描述里目标时序也是 1360×768 的整条时序（像素时钟 85500000、总尺寸 1792×795，开发板实测 `BML_PACKET` 第 9 号包）。下面两点没有在反汇编里逐步跟到，是推断：
   - 显示模式列表那一项的值怎么进到路径描述：CDS 按（宽、高、整数赫兹、缩放）找到列表里那一项，把这一项记着的整条目标时序与有理数刷新率带进路径描述 [推断]。依据：第 9 号包路径描述里的目标时序与约束都是 1360×768 那一条，而应用只给了 1280×720 与 60。
   - 建列表时源已 pin、再枚举协同目标模式集：`OBTAIN_MODES_ON_SOURCE::operator()` 对每个源模式先 pin 住这个源模式，再取这条路径的目标模式集逐条加进列表 [推断]。依据：该函数里取源模式集、取目标模式集之前各有一次第三个参数为 1（`r8b` = 1）的间接调用（`guard_dispatch_icall`），之后经间接调用逐条取目标模式 [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `OBTAIN_MODES_ON_SOURCE::operator()`]；驱动这时收到的是源已 pin 的协同枚举，`RkgDispCalcTargetDropForSource` 正是在这一步起作用。

   显示模式列表（`OBTAIN_MODES_ON_SOURCE`）对每个源模式逐条遍历目标模式集，按（宽、高、格式、整数赫兹、扫描次序、缩放、方向）合成一项（`MODE_UNION_LIST::AddUniqueMode`，键里没有有理数刷新率），一项只带一条目标时序的有理数刷新率；先放进去的保留，只有"由 59.94 Hz 进位成 60 Hz 的别名项"会被之后加入的真 60 Hz 项替换 [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `OBTAIN_MODES_ON_SOURCE::operator()`、`OBTAIN_MODES_ON_SOURCE::_AddMode`、`MODE_UNION_LIST::AddUniqueMode`]。整数赫兹由 `DmmMapVSyncFromRationalToInteger` 算：四舍五入；落在 N × 1000/1001（N = 120、72、60、48、30、24）的 ±0.05% 之内时向下取整（59.94 Hz 归 59）[参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `DmmMapVSyncFromRationalToInteger` 与其常量表]。"1280×720、60 Hz、缩放"这一项取到的是 1360×768 的值，而不是同样可行的 1920×1080@60 的值；目标模式集的遍历次序（`DXGDMM_VIDPNTARGETMODESET_INTERFACE_V1_IMPL::AcquireFirstModeInfo`/`AcquireNextModeInfo`）没有查到，按开发板两个口的结果反推是驱动加入次序里后加的一条进了这一项（Linkr 1360×768 排在 1920×1080@60 之后；Pixio 源 1920×1080 时 60 Hz 里最后可行的是 1280×720@60.000，系统选了 4K 加缩放）[推断]。

开发板实测的 `BML_PACKET`（只用第一个口，Linkr；桌面 1920×1080 → 1280×720 → 1920×1080）：

| 包号 | 场合 | 路径描述：约束位 / 已给出位 | 刷新率约束 | 源模式（过约束 / 总数） | 目标模式（过约束 / 总数） | 结果 |
|---|---|---|---|---|---|---|
| 9 | 改 1280×720（CDS），第一次 | 0x800cf40001010f84 / 0x0000200001000384，位 24 两边都置 | 85500000/1424640（60.01516 Hz） | 1 / 8 | 1 / 10 | 1360×768，缩放 4 |
| 10 | 同一次，第二次 | 0x810cf40001010f8f / 0x000020000100038d | 同上 | 1 / 8 | 1 / 10 | 1360×768，缩放 4 |
| 11 | 改回 1920×1080（`-Native`，`SetDisplayConfig`） | 0x800cf40001010f87 / 0 | 148500000/2475000，已给出位没有位 24、不生效 | 8 / 8 | 10 / 10 | 1920×1080，缩放 1 |
| 12 | 同一次，第二次 | 同上 | 同上 | 8 / 8 | 10 / 10 | 1920×1080，缩放 1 |

四个包里显示器模式集的最大宽高都是 1920×1200（1920×1080 的宽与 1600×1200 的高），首选显示器模式都是 1920×1080（`BmlFillPreferredMonitorMode`）。第 9 号包里 10 条目标模式只有 1 条过了约束：1280×720@60 与 1920×1080@60 都在约束这一步被滤掉，比较链（整数赫兹、显示器偏好、与首选的面积差）只比了 1360×768 一条；系统因此"直接 pin 了 1360×768"。显示器偏好与首选标记不是原因：改回 1920×1080 的包里同一个显示器模式集 10 条都过了约束。

`BML_PACKET`（Version 8，`Data` 472 字节）的布局由 `_BmlLogDiagnosticsPacket`（`_BmlGetPathModalityForAdapter` 在 `BmlFunctionalizeVidPn` 之后调用）写出，`WriteDxgDiagnosticsEvent_BML_PACKET` 只加 `Version` = 8 与 `PacketId` [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `_BmlLogDiagnosticsPacket`、`WriteDxgDiagnosticsEvent_BML_PACKET`、`_BmlGetPathModalityForAdapter`]：

| 偏移 | 内容 |
|---|---|
| 0x00～0x3F | 包头：0x00 类型 0x32，0x04 总长，0x28 包号，0x30 路径数，0x34、0x38 调用者给的两个值 |
| 每条路径 0x198 字节，自 0x40 起；下面写路径内偏移 | |
| 0x000、0x008 | 路径描述的约束位、已给出位（各 64 位） |
| 0x010、0x018、0x01C | 适配器 LUID、源号、目标号 |
| 0x020～0x04F | 目标时序：0x020 像素时钟，0x028 总尺寸，0x030 有效区，0x038 场频，0x040 行频（有理数），0x048 视频标准，0x04C 扫描次序 |
| 0x058、0x060 | 源主表面与可见区宽高 |
| 0x078、0x07C、0x080 | 旋转、缩放、缩放意图 |
| 0x08C、0x09C | 刷新率约束（有理数）与倍数 |
| 0x0A0～0x13F | 从 VidPn 读回的结果（同一种路径描述格式，`_BmlFillOnePathModalityFromVidPn`） |
| 0x14C、0x154、0x15C | 区域、显示器模式集的最大宽高、首选显示器模式宽高 |
| 0x184、0x188 | 源模式集条数、过了约束的源模式条数（`BmlGetNextBestSourceMode` 计数） |
| 0x18C、0x190 | 目标模式集条数、过了约束的目标模式条数（`BmlGetNextBestTargetMode` 计数） |

驱动经 `RecommendMonitorModes` 加进显示器模式集的模式：每个目标按自己的去重表加，Linkr 10 条、Pixio 10 条，`Origin` 都是 `D3DKMDT_MCO_DRIVER`，只有第一条（Linkr 1920×1080@60、Pixio 3840×2160@60）标 `D3DKMDT_MP_PREFERRED`。系统自己从 EDID 列出的只有基础块的模式（开发板实测 `WmiMonitorListedSupportedSourceModes`：Linkr 9 条、首选 1920×1080@60，没有 1360×768；Pixio 21 条、首选 3840×2160@60），1360×768 与其余 CTA 扩展块的时序只经驱动加进来。对挑选的影响：1360×768 因此过得了"须被显示器模式集支持"这一条；但 1280×720 与 1920×1080 两种来源都有，它们是被刷新率约束滤掉的，不是被显示器支持这一条滤掉。

改法（选定的一种与理由）：

- 选定：源模式已 pin 时，目标模式集里去掉"整数赫兹与同尺寸时序相同、按系统的比较值刷新率不同"的其它尺寸时序，显示器首选的那条时序不去掉（"源模式已 pin 时去掉刷新率冲突的目标时序"一节）。这样每一项"源尺寸、整数赫兹"能取到的有理数刷新率只能是同尺寸时序或首选时序的值：取到同尺寸的值时约束留下同尺寸时序与同刷新率的其它时序，取到与同尺寸时序不同的首选值时只留下首选时序；Linkr 源 1280×720 时留下 1280×720@60 与 1920×1080@60，比较链选显示器首选的 1920×1080，缩放按 0x06 退到 Stretched（与源同宽高比，画面不变形）。
- 没选的三种：`RecommendMonitorModes` 少加或不加模式——系统自己只列基础块的模式，Pixio 的 2560×1440、4K@50、1080p120 等 CTA 时序会过不了"须被显示器模式集支持"，第二个口的回答会变；"目标模式集只报显示器模式集里有的时序"——驱动加进去的就是这张表，条件已经成立，改不了结果；"去掉显示器模式集里没有的目标模式"——同样会去掉 Pixio 的 CTA 时序。WDK 对驱动往显示器模式集里加什么只写"inspects the monitor source mode set … and possibly adds modes to the set" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_recommendmonitormodes.md:48]，三种都不违反原文，但都解决不了刷新率约束这一步。

### 源模式已 pin 时去掉刷新率冲突的目标时序

驱动的做法（`RkgDispCalcTargetDropForSource`，在 `RkgDispEnumOnePathModality` 的目标侧、`RkgDispCalcTargetOrderForSource` 之前调用）：

1. 只在源已 pin（含源是 pivot）、目标没 pin、目标表带逐条 EDID 时序时做。源宽高等于目标模式表第一条（显示器或固件的首选模式）的宽高时不做：系统对首选尺寸另走首选显示器模式这一路，开发板上原生分辨率选得对，两个口原生分辨率的回答保持不变。
2. 过滤后的目标表里有与源同宽高、时序可用的条目时，其它尺寸的条目若整数赫兹（`RkgDispCalcRefreshInt`，照 `DmmMapVSyncFromRationalToInteger`）与某条同尺寸时序相同，而比较值（`RkgDispCalcRefreshKey`：分子 × 100000 / 分母向下取整，照容差为 0 的 `IsFreqWithinToleranceRange`）与所有同整数赫兹的同尺寸时序都不同，就不报。与目标模式表第一条是同一条时序（`RkgDispCalcModeSame`：像素时钟、有效宽高、总宽高相同）的条目不去掉。其余条目保持次序，EDID 时序同步前移。
3. 首选时序不去掉的理由：留下它，那一项的约束只能取到首选时序或同尺寸时序的值。取到首选的值、而它与同尺寸时序不同时，与首选同值的其它尺寸时序已按第 2 条去掉，过约束的只有首选那一条；取到同尺寸的值时，同尺寸时序过约束。两种情形系统都在"同尺寸或首选"之间选，结果与连首选一起去掉相同，去掉的条目少一条。
4. 表里没有同尺寸的时序时不动（系统只能缩放，约束取到哪条都有同尺寸以外的目标过得去）。时序不可用的条目不去掉。
5. 只影响这一次协同枚举上报的目标模式集；模式表、显示器模式集、`IsSupportedVidPn` 与提交认模式用的表都不变。因此用 `SetDisplayConfig` 显式指定被去掉的时序应当仍能提交 [推断]：没有验证，列为上板验证项（`testing.md` 的开发板检查）。
6. 规则之外：其它尺寸的时序与同尺寸时序比较值完全相同时不去掉，两者都过约束，比较链按"与首选模式的面积差"选。Pixio 源 1920×1080、120 Hz 时 2560×1440@120 与 1920×1080@120 同为 120.00000 Hz，按规则模拟系统选 2560×1440@120 加缩放；这与改前相同，不是本节的改动带来的。

两个开发板组合的结果（主机单测 `D149 target refresh clash for source`）：

| 显示器、源 | 去掉的时序 | 系统的挑法（按上一小节的规则模拟） |
|---|---|---|
| Linkr，1280×720 | 1360×768@60.01516、1024×768@30.00192（与 1280×720@60、@30 冲突），留 8 条 | 不论显示模式列表那一项取哪条 60 Hz 时序，约束都是 60.00000 Hz，1280×720@60 与 1920×1080@60 过约束，选 1920×1080（显示器首选），缩放 Stretched |
| Linkr，1920×1080（原生） | 不做（首选尺寸），10 条与以前相同 | 与以前相同：1920×1080，缩放 1 |
| Linkr，1360×768 | 1280×720@60（与 1360×768@60.01516 冲突），留 9 条；首选 1920×1080@60 留下 | 约束取 1360×768 的值时选 1360×768、缩放 1；取 1920×1080 的值时只有 1920×1080 过约束，选它加缩放 |
| Linkr，1024×768 | 1920×1080@30、1600×1200@30、1280×720@30（与 1024×768@30.00192 冲突），留 7 条；首选 1920×1080@60 是 60 Hz，不在冲突之列 | 30 Hz 那一项只有 1024×768 过约束，选 1024×768；60 Hz 那一项没有同尺寸时序，不在本规则之内 |
| Linkr，640×480 | 720×480@59.94006（与 640×480@59.94048 同归 59 Hz、比较值不同） | 640×480 |
| Pixio，1920×1080 | 2560×1440@60.0002（与 1920×1080@60.000 冲突），留 9 条；首选 3840×2160@60 与 1920×1080@60 比较值相同，本来就不在冲突之列 | 3840×2160@60 加缩放，与以前相同；这一对的缩放支持位是 0x06，缩放从 4 退到 Stretched |
| Pixio，2560×1440 | 1920×1080@60、1280×720@60（与 2560×1440@60.0002 冲突），留 8 条；首选 3840×2160@60 留下 | 约束取 2560×1440 的值时选 2560×1440、缩放 1；取 3840×2160 的值时只有 3840×2160@60 过约束，选它加缩放 |
| Pixio，3840×2160（原生） | 不做（首选尺寸），10 条与以前相同 | 与以前相同：3840×2160，缩放 1 |
| Pixio，1024×768 | 不做（表里没有 1024×768） | 与以前相同 |

表里的条数按单测的输入（开发板上报给系统的整张表）算；驱动里去掉之前先按源与目标的路径缩放过滤，源能否缩放到某个目标由 `RkgDispCalcPathFilter` 决定，实际报的条数可能更少。

复制模式（开发板平时两个口复制同一个源）同样受影响：

- 第一个口（Linkr）那条路径：源 1920×1080 是 Linkr 的首选尺寸，不做，与以前相同。
- 第二个口（Pixio）那条路径：源 pin 在 1920×1080，不是 Pixio 的首选尺寸，按上表去掉 2560×1440@60.0002（首选 3840×2160@60 与 1920×1080@60 比较值相同，留下）。
- 两侧都 pin 住、源 1920×1080、目标 3840×2160 时，缩放支持位由 0x0e 变为 0x06（宽高比相同，按 WDK 不报 AspectRatioCenteredMax）。系统的缩放意图是 4 时 pin 不上，按"先 pin 目标，后 pin 缩放"一条依次退到适配器缺省与 Stretched，提交的缩放可能从 4 变成 2；两者画面相同（宽高比相同，整幅铺满）。上板检查见 `testing.md`。

日志：这一行的 `tgt added …` 之后接 `, <k> left out (refresh clash with the source size)`。

## DSP-TOP-VIDPN-REC 缺省拓扑推荐

适配器初始化时 `RecommendFunctionalVidPn` 收到一张空 VidPn。功能 VidPn 要满足两条：至少一条路径；拓扑里每个源与目标都有 pin 住的模式 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_recommendfunctionalvidpn]。

- `PortMask` 含端口 1 且目标 1 接着时推荐扩展桌面：源 0 → 目标 0、源 1 → 目标 1 各一条路径，模式各取自己目标模式表的第一条。
- 目标 2（DP）报出来且接着时，在这两条之后再加源 2 → 目标 2 一条路径，重要性 `D3DKMDT_VPPI_TERTIARY`；两条 HDMI 目标没都接着时不推荐目标 2 单独一张，与只有一个 HDMI 口接着时相同，由系统按单口拓扑自己拼。
- 路径 0 → 0 的重要性是 `D3DKMDT_VPPI_PRIMARY`，路径 1 → 1 是 `SECONDARY`。系统按主路径决定桌面位置，第一个口因此在原点；驱动没有写桌面坐标的接口。
- 目标 1 没接、`Hdmi1Port` = 0 或目标 0 的模式取不到时返回 `STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN`，由系统按单口拓扑自己拼。目标 1 或目标 2 的模式表为空时只推荐取得到的那几条（写一行 `W`）。
- 推荐哪些路径由纯函数 `RkgDispCalcRecommendPaths` 定：入参是 `PortMask` 与三个目标的连接态位图，输出按路径序给出源、目标与重要性。
- 推荐成功写一行 `disp.vidpn: recommend functional: <n> path(s) …`，`priority` 里的 4294967295 表示系统没给这一项。
- 取接口或 pin 模式失败时写一行 `W`，写明对象、字段与 `Status`；pin 失败的行带 `source 0`、`target 0`、`source 1` 或 `target 1`。

系统不一定会调这个 DDI：开机时它可以直接恢复已保存的拓扑。开发板日志里没有任何 `disp.vidpn: recommend functional` 行，第一次提交是一条 `0->1` 路径。

## DSP-TOP-VIDPN-CMT 提交记账

`CommitVidPn` 按路径记账，再决定硬件动作：

1. 逐条路径取源模式与目标有效区，记源模式、行距、格式、旋转与可见性；目标模式没 pin 时宽高记 0。每条路径另记钉住目标模式的整组时序、实际执行的缩放与缩放计划（`Plan.TgtKey[]`、`Plan.TgtW[]`、`Plan.TgtH[]`、`Plan.TgtScaling[]`、`Plan.TgtPlan[]`），判据见"路径约束"；钉住的目标模式在该目标报告给系统的模式表里精确对上的那一条记在 `Plan.TgtMode[]`（与 `IsSupportedVidPn` 同一个函数）。缩放不可行或目标模式对不上时整源拒绝，返回 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED`，写对象、字段与取值，一笔硬件都不写。主路径目标的 `VSyncFreq` 原值记进 `Src[s].RefreshNum`/`RefreshDen`。
   显示器关着时换模式，系统只调一次提交，参数与开着时相同、只多 `PathPoweredOff` = 1 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/seamless-state-transitions-in-wddm-1-2-and-later.md:92]：仍然记账，两个口的换模式入口按各口的电源状态（`RkgDispCalcPowerEvent`，`PortPowerOff` 置位的口只记录、唤醒时点亮）决定。`PathPoweredOff` 本身不作为判定的输入：参考只说这一位表示显示器关着，没有规定它与子设备进 D3 的先后；只有确实关着的口在唤醒时有一遍点亮步骤去套用记下的模式，没关的口（第一个口的 `Port0PowerOff` 或 `FirstPortModeset` 为 0、关停失败）唤醒请求的步骤表为空，按这一位只记录会让这次换模式一直不生效。这样的口现在就换。
2. 取每条路径的目标，写 `Src[].TargetMask`；按位图重建每个目标的 `Tgt[].Feed` 与复制源（`RkgDispCalcMaskFeeds`）。位图的 bit2 是目标 2：源 0/1 接目标 2 时该源的翻页也写 CLUSTER0，见[翻页的设计 › 目标 2（DP）的翻页](../../scanout/flip/design.md#目标%202（DP）的翻页)。
3. 取某个源的路径数。返回 `STATUS_GRAPHICS_SOURCE_NOT_IN_TOPOLOGY`（`0xC01E0339`）时按关源处理并返回成功；返回成功且 0 条同样处理。其余失败码与警告码判整次提交失败，记录不动，写一行 `path count failed`。判定在纯函数 `RkgDispCalcCommitSource`。
4. 关源不加硬件动作。去掉的是提供像素给目标 1 的源时，目标 1 没有提供像素的源，关第二个口的输出；目标 1 仍由别的源提供像素时两个口都不动。
5. 目标 1 的已生效模式记在 `RKG_DISP.Port1.Port1Applied`。按 `Tgt[1].Feed` 找到提供像素的源，用本次提交路径钉住的目标有效区（`Plan.TgtW[1]`/`TgtH[1]`）与 `Port1Applied` 比较，不同才调[模式设置](../mode-set/README.md)的换模式入口。要换的模式就是记账时精确对上的 `Plan.TgtMode[1]`；目标 1 的目标模式没 pin 时第二个口的模式不动。生效时序不变而窗口几何（源宽高、行距、目标矩形或缩放）变了时只解绑并重新绑窗口，PHY 与时序都不写（`RkgDispPort1Bind` 按 `Disp->Port1.Port1Geom` 比对）。
6. 目标 0 有源时按目标 0 的模式表换第一个口的时序：要设的就是记账时精确对上的 `Plan.TgtMode[0]`；目标 0 没有 EDID 模式表（接管模式）或目标模式没 pin 时第一个口的模式不动。生效时序与窗口几何（源宽高、行距、目标矩形与缩放）分开比：都相同一笔不写；时序相同而窗口不同只做第 6 步；时序不同做六步。目标 0 由有源变为没有源时，把第一个口的扫描地址换成固件帧缓冲，时序、开关与接口选择都不动。
7. 硬件动作的顺序：记录与 `Feed`，第二个口的复制进出与换模式，第一个口的换模式，最后是目标 0 离开拓扑时第一个口改为扫描固件帧缓冲。最后一步要在复制退出之后，复制时 VP2 还在给 `hdmi1` 提供像素。

- 提交时每个接目标的源写一行 `I`：源宽高，以及每条路径的目标模式、缩放、目标矩形与两轴因子。
- 换模式失败判提交失败：已换过的口换回提交前的模式，源记录退回提交前，返回 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED`，规则见[模式设置 › 提交失败](../mode-set/design.md#提交失败)。可预知的失败（模式不在表里、源模式不可提交、缩放不可行）已在 `IsSupportedVidPn` 判不支持，提交只剩锁相超时一类硬件失败。
- 目标 1 离开拓扑或提交失败换回"没有自己的输出"时，关第二个口的输出而保留连接态（`RkgDispPort1OffKeepConnected`：在关输出的那把锁里先读后写回 `Tgt[1].Connected`，热插拔线程的结果不被锁外的旧值盖掉）。
- 复制拓扑与其它拓扑走同一套换模式入口：源接两个目标时按 `Tgt[1].Feed` 换第二个口、按 `Tgt[0].Feed` 换第一个口，没有专门的进入与退出。开机时若上一拍留着别的拓扑（例如重启 GPU 设备之前），第一次提交与其它拓扑一样按当前记录点亮两个口。
- 主路径：一个源的主路径是 `ImportanceOrdinal` 最小的路径，相同时取目标号小的；目标号取 0～2（含目标 2，源只接目标 2 时主路径目标是 2）。`RkgDispCommitPlanSource` 收集每条路径的（`ImportanceOrdinal`，目标号）后调纯函数 `RkgDispCalcPrimaryTarget`，记在 `Src[s].PrimaryTgt`。`DescribeAllocation` 的刷新率（`RkgDispCommitRefreshRate`）认出源之后按主路径目标的生效模式报（目标 1 取 `Port1Applied`，目标 0 取 `Port0Applied`）；主路径没记下或没有生效模式时退回按 Feed 与宽高查表的原路。
- 目标 0 一直没有源的提交写一行 `disp.vidpn: commit: target 0 still has no source; port 0 scan address 0x… (the firmware framebuffer), not written`，用来核对换第二个口的模式时第一个口没被动过。其余日志行见[第一个口接管的日志行](../../scanout/port0-takeover/reference.md#日志行)。
- 第一个口换模式失败时写 `disp.mode: port 0 commit: WxH was not applied (<原因>); commit continues …`。写没写回由换模式入口自己的日志说明。
- DPC 按 `TargetMask` 逐目标报告 `CRTC_VSYNC`，翻页与 ISR 按 `Feed` 选口。恒报告目标 0 会让目标 1 的翻页队列超时。

开发板实测：开机恢复保存的拓扑时，31 秒附近的 `2 path(s)` 是候选拓扑校验，不是提交；最终提交是 `1 path(s)`，只记源 0。恢复的仍是“仅目标 1”：目标 1 用 Pixio 的 EDID 模式表与自己的时序，图层绑源 0 的扫描地址；目标 0 不在拓扑里，第一个口扫描固件帧缓冲。

## 源可见性

`SetVidPnSourceVisibility` 按源开关硬件平面。规则来自 WDK：`Visible` 为 FALSE 时这个源的全部硬件平面关掉，包括主表面所在的层；为 TRUE 时只开主表面的层，其余平面保持关闭 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-vidpn-presentation.md:20]。平面关着时口仍输出时序，VOP2 只出背景色（黑）。

- 记录：只有一份，`RKG_DISP.SrcHidden[s]` 为 1 表示这个源不可见（系统调了 `Visible` = FALSE，或驱动在设备启动、回到 D0 时自己置的）；提交不改它。一个口是否不可见按提供像素给它的源判（`RkgDispPortHidden`：`Tgt[口].Feed` 的 `SrcHidden`）。
- 置为不可见（`RkgDispVisibilityApply`，`driver/dispout_vidpn.c`）：先在 `Disp->Lock` 内改记录，并按新记录重写这个源接着的口的光标窗口（门判把不可见的源当作隐藏，`RkgDispCursorSourceRefresh`）；再在中断同步里关掉这个源的叠加窗口（`RkgDispMpoSourceClose`），最后清每个口桌面窗口的使能位（`RkgDispDeskClose`，不等提交位）。
- 不可见期间：翻页与第二个口的绑定仍把整张窗口表与地址写进影子寄存器，只把桌面窗口的使能位写 0（`RkgDispCalcWinTableHide`，`driver/dispout_calc.c`，寄存器与位取关窗口的同一组）；叠加平面不写寄存器，编号直接记成已扫（`RkgDispMpoRecordScanned`，`driver/dispout_flip.c`）；光标窗口不开。翻页的完成仍在下一个垂直同步报告。
- 置回可见：只把桌面窗口的使能位写 1（`RkgDispDeskOpen`），窗口里已是最近一帧的表与地址。两种情形不在这里打开：第一个口的待写描述未写成（换模式第 6 步关了窗口、新几何未经翻页写进去，打开会按旧几何扫新缓冲），由下一笔翻页写整张表时打开；第二个口未绑桌面窗口时按原做法补绑（`RkgDispPort1Bind`），绑定时打开。叠加窗口等下一次多平面翻页，光标窗口按当前形状与位置重写。第一个口没接管（固件扫描地址不可用）时不动它。
- 目标 2 的 CLUSTER0 使能写与翻页共用 `DpFlipGate`：中断同步回调进入门后再核目标输入源、`DpAppliedValid` 与 `ResetHold`；置可见的一支还在门内重读 `YRGB_MST`，地址为 0 时不开窗。拆除或复位先清有效位、关门并排干，可见性写因此不会穿过关窗、待机、接口位收尾或整卡复位，也不会落进换模式后由别的源输入或尚未写扫描地址的目标 2。
- 每个口写一行 `disp.vidpn: visibility: source <s> port <p> window <w>: <结果>`，结果是 `desktop window closed`、`desktop window opened`、`desktop window stays closed until the next flip writes the window description`、`port 1 bind (the bind opens the desktop window)` 或 `not touched: port 0 was not taken over`；关或开没做成时为 `W` 并带原因。
- 设备启动与回到 D0：驱动自己把全部源置为不可见，口保持时序、只出黑色，系统渲染出第一帧之后调 `SetVidPnSourceVisibility(TRUE)` 打开 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/plug-and-play--pnp--start-and-stop-cases.md:61]。开发板实测首次激活的顺序是 Commit、`SetVidPnSourceAddress`、visibility（[模式设置的参考](../mode-set/reference.md)）。做法：在 `Disp->Lock` 内置 `SrcHidden` 并重写光标窗口（`RkgDispSourcesHideRecord`；回到 D0 时在恢复重放写窗口表之前做，重放按隐藏写使能位），放锁之后按上面"置为不可见"关每个源接着的口的平面（`RkgDispSourcesHideApply`），写一行 `disp.vidpn: visibility (<场合>): every source set to not visible by the driver …`。设备启动时还没有提交、没有源接着的口，这一步不写寄存器：固件画面保持到系统第一笔翻页，那一笔按隐藏写表。两个测试入口不置隐藏：电源循环测试（Escape `0x813`，`RkgPowerCycleTest`，温冷两种模式）与恢复的模拟入口（Escape `0x814`）经 `RkgDispAdapterPowerUpBody` 传 `Hide` = FALSE，因为那两次系统不知道发生过恢复，不会再调可见性，置隐藏会一直黑屏。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 源与目标任意配对 | 当源号与目标号不同时，目标仍由本口的扫描地址扫描接到它的那个源的缓冲。因此四种配对都允许，源号只决定用哪块缓冲。 | 只允许源号等于目标号 | `driver/dispout_calc.c` 的 `RkgDispCalcPathAllowed` |
| 单路径 `源 → 目标 1` 不当复制 | 当只有目标 1 有路径时，它有自己的 EDID 模式表与自己的时序。因此按普通单路径处理，不进复制。 | 把 `0->1` 当复制，两个目标共用目标 0 的模式 | `driver/dispout_vidpn.c` 的 `RkgDispCommitVidPn` |
| 复制的两条路径可以用不同的有效区，由缩放计划核对 | 两个目标各用自己的时序时，源只在一条路径上是 1:1，另一条由桌面窗口缩放；逐条路径按 `RkgDispCalcPathScale` 判可行，系统就不会提交驱动做不到的组合。 | 要求两条路径的有效区相同 | `driver/dispout_calc.c` 的 `RkgDispCalcPathScale`、`driver/dispout_vidpn.c` 的 `RkgDispIsSupportedVidPn` |
| 枚举、IsSupportedVidPn 与提交共用一个路径约束判据，已 pin 的缩放照原样核对 | 系统按模式集与支持位挑组合；只报与约束同时成立的模式，提交才不会收到驱动做不到的组合。IDENTITY 的定义是两侧分辨率相等，改成别的缩放执行会让系统记下的缩放与实际不同。 | Identity 而尺寸不等时按 Aspect 执行；单路径与复制各写一套过滤 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-cofunctional-vidpn-source-and-target-modes.md:46、:88]；[SDK: d3dkmdt.h:873-876]；`driver/dispout_calc.c` 的 `RkgDispCalcPathPairOk` |
| 复制的两条路径旋转必须相同 | 两个目标共用一块主表面，旋转由系统合成进主表面；两条转的角度不同时同一块缓冲装不下两个方向。因此都已 pin 且不同时按不支持拒绝，写两条路径与取值。 | 各转各的：主表面只有一个方向，做不到 | `driver/dispout_calc.c` 的 `RkgDispCalcCloneRotCheck` |
| 复制里含目标 2 时两条路径的目标模式必须相同 | VP0 用自己的时序扫描复制源的缓冲（不共用 VP2 或 VP1 的时序），两条路径按同一组倍率与刷新率出帧时同一块缓冲才对得上；不同就按不支持拒绝，让系统换一组模式。 | 目标 2 按自己的模式独立缩放（同一块缓冲要在两个时序下分别取，翻页的完成判定与主表面的刷新率会对不上） | `driver/dispout_calc.c` 的 `RkgDispCalcCloneDpModeSame` |
| 目标 2 接上时在推荐拓扑里占第三条路径 | DP 可以作为第三个扩展桌面与两个 HDMI 口同时点亮；两条 HDMI 目标都接着时它是第三条，重要性 TERTIARY，位置由系统按主路径排在两个 HDMI 之后。 | 目标 2 只接自己的源时也推荐（只有 DP 接着时，两个 HDMI 口没接，系统按单口拓扑自己拼更稳） | `driver/dispout_calc.c` 的 `RkgDispCalcRecommendPaths` |
| 复制源的源模式集取两张目标模式表的并集里不超过共同上限的尺寸，已 pin 的目标按 pin 住的有效区核对 | 桌面可以取两台显示器的任一个分辨率，只要不超过较小那台的最大宽、高，另一台由自己的口缩放；每条源模式要两个目标都能做到才进源模式集，系统不会选驱动做不到的组合。超过共同上限的尺寸系统提交复制时不选，列出来设置页会出现选了必失败的分辨率。1920×1080 排第一，两台显示器通常都支持它。 | 不加共同上限：设置页列出系统不会提交的分辨率；取目标 0 的整张表：第二台只能用目标 1 也做得到的尺寸；取两张表的交集：桌面不能用只有一台有、又在上限之内的分辨率 | `driver/dispout_calc.c` 的 `RkgDispCalcCloneSrcModesPinned` |
| 缩放支持位按已 pin 的模式算，没 pin 的一侧按模式集逐对求并（宽高比的例外见下面另一行） | 字段的定义就是"按当前已 pin 的模式"；系统按这几位判断每一对源与目标模式能否同时用。拿第一条模式代替整个模式集会遗漏可行的缩放，把 pivot 的一侧当成 0 会多报告系统 pin 不上的缩放 | 没 pin 时用本次加进去的第一条源模式与目标模式算 | [SDK: d3dkmdt.h:1046]；`driver/dispout_calc.c` 的 `RkgDispCalcScaleSupportSets` |
| 复制源的刷新率按主路径目标的生效模式报 | `DescribeAllocation` 的刷新率要与目标模式集报告的同组，dxgkrnl 按容差比较；复制时两个口刷新率可以不同，按"哪个目标的模式生效"取值才对得上。主路径是 `ImportanceOrdinal` 最小的路径，相同时目标号小。 | 按宽高在两张表里找：两个口刷新率不同时挑到哪张表是任意的 | `driver/dispout_calc.c` 的 `RkgDispCalcPrimaryTarget`；`driver/dispout_vidpn.c` 的 `RkgDispCommitRefreshRate` |
| 目标 1 的每条模式按自己的时序与刷新率报告 | 当每条都按 CEA 1080p60 的消隐量与 60 Hz 报告时，同一宽高的多条会重成一条，系统也选不出刷新率。因此按 `Port1Modes` 里那条自己的总尺寸、像素时钟与有理数刷新率（`VSyncNum`/`VSyncDen`）报告。 | 每条都按 CEA 1080p60 配一组消隐量、统一报告 60 Hz | `driver/dispout_vidpn.c` 的 `RkgDispPortModeTable`；`driver/dispout_calc.c` 的 `RkgDispCalcSignalFromMode` |
| 报告给系统前按宽高与有理数刷新率去重 | 当详细时序与 VIC 描述同一条模式时，系统会收到两条重复模式。因此同宽高、同刷新率只留第一条；60 Hz 与 59.94 Hz 刷新率不同，两条都报。 | 按整数刷新率去重：59.94 Hz 与 60 Hz 并成一条，59.94 Hz 无法报告也无法提交 | `driver/dispout_calc.c` 的 `RkgDispCalcPort1ReportModes`、`RkgDispCalcRefreshSame` |
| 提交按系统 pin 的整组时序精确认模式，对不上就拒绝 | 系统只能 pin 驱动报告过的模式，pin 回来的 `VideoSignalInfo` 就是驱动报告的那一组；对不上说明模式表在 pin 之后变了或系统恢复了旧配置，近似挑一条会让硬件与系统记下的刷新率不同。 | 按宽高与整数刷新率 ±1 Hz 挑，挑不到或不精确仍返回成功 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-cofunctional-vidpn-source-and-target-modes.md:36]；`driver/dispout_calc.c` 的 `RkgDispCalcModeMatch` |
| 目标 0 的模式表与目标 1 同一条规则 | 当第一个口只报告开发板验过的几种模式时，接别的显示器就缺它支持的分辨率，两个口的能力也不一致；换模式六步已按任意时序设计。因此两个口用同一个过滤、去重与挑选的纯函数，第一个口只多固件模式排第一与不回落两条。 | 只报告开发板验过的几种模式（最多 5 条） | `driver/dispout_calc.c` 的 `RkgDispCalcPort0Table` |
| 有 EDID 模式表的目标按对齐的去重列表报告 | 当同一宽高有几种刷新率时，按宽高查表只能找到第一条，其余几条会按它的时序报告、被系统当成重复模式。因此两个目标都由 `RkgDispTargetModeTable` 给出与模式一一对齐的完整时序。 | 目标 0 仍按宽高在 `RKG_DISP_SIGNAL` 里查表 | `driver/dispout_vidpn.c` 的 `RkgDispTargetModeTable`、`RkgDispAddTargetModes` |
| 只有第一条模式标 `preferred` | 当多条都标 `preferred` 时，DMM 选不出模式。因此只有表的第一条标。 | 每条都标 `preferred` | `driver/dispout_vidpn.c` 的 `RkgDispAddTargetModes` |
| 源模式已 pin 时，与源同尺寸的目标时序排第一、标 `preferred` | 目标模式的首选按源上 pin 住的模式判定；按模式表原顺序报时，只改桌面分辨率后系统选了别的信号再由 GPU 缩放（Linkr 1280×720 桌面配 1360×768 信号，Pixio 1920×1080 桌面配 3840×2160 信号）。同尺寸有几种刷新率时取与显示器首选最接近的一条，系统缺省得到常用的刷新率。没有同尺寸的时序时次序不动，照旧缩放。这一项只符合 SDK 对 `Preference` 的定义，不影响系统的选择：系统挑目标模式时不读驱动目标模式的次序与首选标记（见"系统挑目标模式与缩放的规则"）。 | 源已 pin 时仍按模式表原顺序报、第一条标首选；只报同尺寸的时序（系统就选不到缩放的组合） | [SDK: d3dkmdt.h:631-632]；`driver/dispout_calc.c` 的 `RkgDispCalcTargetOrderForSource` |
| 源模式已 pin 时去掉整数赫兹与同尺寸时序相同、刷新率不同的其它尺寸时序；首选时序本身不去掉；源是首选尺寸时不做 | 只改桌面分辨率时系统以显示模式列表那一项的有理数刷新率为约束，按 0.00001 Hz 滤目标；那一项取到一条与同尺寸时序刷新率不同的时序时，同尺寸与首选时序都被滤掉（开发板上 Linkr 1280×720 桌面配了 1360×768 信号）。去掉这样的时序后约束只能是同尺寸时序或首选时序的值，系统在同尺寸与首选之间选；留下首选时序少去掉一条，副作用更小。首选尺寸不做，两个口原生分辨率的回答不变 | `RecommendMonitorModes` 少加或不加模式、只报系统自己从 EDID 列出的时序（两者都会去掉第二个口的 CTA 时序）；把同尺寸时序排第一（系统不读次序）；首选时序也去掉（结果同为"同尺寸或首选"，却多去掉一条：Linkr 源 1360×768 时连 1920×1080@60 一起去掉） | [参考: C:\Windows\System32\drivers\dxgkrnl.sys（26100）反汇编 `CDS_JOURNAL::_FillPathDescriptor`、`BmlDoesTargetModeObeyConstraint`、`MODE_UNION_LIST::AddUniqueMode`]；`driver/dispout_calc.c` 的 `RkgDispCalcTargetDropForSource` |
| 两侧都 pin 住、宽高比相同、尺寸不同时缩放支持位只报 Centered 与 Stretched；有一侧没 pin 时仍然求并 | WDK 原文这样要求，并写明 DMM 会清掉这时的 AspectRatioCenteredMax；开发板上 DMM 没有清（报 0x0e 时 Pixio 的 1920×1080 → 3840×2160 一对被 pin 成缩放 4），因此驱动自己按原文报。原文针对当前 pin 住的一对，没 pin 的一侧仍报旧的并集，两个口原生分辨率源 pin 住时的回答不变 | 任何宽高比都报 AspectRatioCenteredMax（与原文不符）；没 pin 的模式集里也去掉（Pixio 源 3840×2160 时并集由 0x0d 变 0x05） | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/using-aspect-ratio-and-custom-scaling-modes.md:43]；`driver/dispout_calc.c` 的 `RkgDispCalcScaleSupport`、`RkgDispCalcScaleSupportSets` |
| 每条模式都带完整时序，刷新率分母不为 0 | 当刷新率分母为 0 时，系统记 triage `0x1BF7` 并返回 `0xC000000D`，主表面不交给扫描。因此每条模式都填总尺寸、像素时钟与有理数刷新率（接管模式与 CEA 缺省时序的分母为 1）。 | 只填宽高，刷新率留 0/0 | `driver/dispout_vidpn.c` 的 `RkgDispModeSignal`、`RkgDispModeSignalAt` |
| 新拓扑里没有的源按关源记、返回成功 | 当系统切拓扑时，会先单独提交“去掉一个源”。把 `SOURCE_NOT_IN_TOPOLOGY` 当失败等于拒绝切拓扑。因此按关源记并返回成功。 | 把 `SOURCE_NOT_IN_TOPOLOGY` 当失败回给系统 | `driver/dispout_calc.c` 的 `RkgDispCalcCommitSource` |
| 关源不另加硬件动作，第二个口按重建后的提供像素的源决定 | 当去掉的源不给目标 1 提供像素时，两个口都不该动。去掉的源正在给目标 1 提供像素时，不关输出就会扫描已撤掉的缓冲。因此只按重建后的 `Feed` 决定。 | 关源时一律不动硬件，等下一次提交 | `driver/dispout_vidpn.c` 的 `RkgDispCommitVidPn` |
| 推荐失败返回 `NO_RECOMMENDED_FUNCTIONAL_VIDPN` | 当目标 1 没接、开关为 0 或模式取不到时，驱动拼不出一张满足条件的 VidPn。因此返回这个状态，让系统按单口拓扑自己拼。 | 硬拼一张只有源 0 → 目标 0 的 VidPn | `driver/dispout_vidpn.c` 的 `RkgDispRecommendFunctionalVidPn` |

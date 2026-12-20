# 复制模式的工作原理

本文件写复制模式的做法、模式枚举的差别、翻页与垂直同步、热插拔与失败回退，以及系统与硬件的规则和设计选择。现状是"两个口各用自己的视频端口与时序、各按自己的路径缩放"：翻页逐口确认与垂直同步逐目标上报、提交按每个目标的路径处理、替换前的做法（`hdmi1` 改由 VP2 驱动）已删除。两台显示器可以用不同的分辨率与刷新率：桌面的宽与高不超过较小那台显示器的最大宽与最大高（系统的选源规则，见"复制源的共同上限"），较大的那台由自己的桌面窗口放大。

## 做法

复制不是一种专用状态。`CommitVidPn` 按每个目标的路径分别处理：`Tgt[1].Feed` 有源时按目标 1 的模式表换第二个口的模式（`Plan.TgtMode[1]` 是在目标 1 报告过的模式里精确对上的那一条），`Tgt[0].Feed` 有源时按目标 0 的模式表换第一个口的模式；目标离开拓扑时关掉本口的输出或改为扫描固件帧缓冲。两个目标接同一个源只体现在记录里：`Src[s].TargetMask` = `0x3`、`Tgt[0].Feed` = `Tgt[1].Feed` = s。两个口的桌面窗口扫描同一个源的扫描缓冲，每个口用自己的 VP 时序出图。

- 两条路径 pin 的目标有效区可以不同：桌面的分辨率在共同上限之内，与桌面不同宽高的那台由本口的桌面窗口缩放（两个口都已接线）。刷新率也可以不同，各按自己模式表里的那条。缩放不可行时 `IsSupportedVidPn` 与 `CommitVidPn` 按同一纯函数判不支持/拒绝，见"缩放"一节。
- 复制没有进入与退出函数：开机时若上一拍留着别的拓扑（例如重启 GPU 设备之前），第一次提交与其它拓扑一样按当前记录点亮两个口。

## 硬件状态

复制期间两个口按扩展模式的方式点亮。差别只在两个桌面窗口扫描同一个源：

| 项 | 第一个口 | 第二个口 |
|---|---|---|
| 视频端口与时序 | VP2，目标 0 的路径 pin 的目标模式 | VP1，目标 1 的路径 pin 的目标模式 |
| `DSP_IF_EN` 里本口的 VP 选择 | `[17:16]`，保持固件写的值，不改 | `[19:18]` = 1（VP1），点亮序列写的固定值 |
| 桌面窗口取数 | 源的宽、高与行距 | 同左 |
| 桌面窗口显示 | 目标 0 的有效区（由缩放计划放大/缩小，目标矩形居中） | 目标 1 的有效区（由缩放计划放大/缩小，目标矩形居中） |
| 扫描地址 | 源的扫描地址 | 同左 |
| 帧开始（场）中断 | 开 | 开 |

- 复制没有专用状态。`CommitVidPn` 按每个目标的路径分别处理；两个目标接同一个源，只体现在 `Src[s].TargetMask` = `0x3`、`Tgt[0].Feed` = `Tgt[1].Feed` = s。
- 两个窗口每帧各读一遍源缓冲。按 60 Hz 计，读 3840×2160 的 ARGB 缓冲约 2.0 GB/s，读 1920×1080 的约 0.5 GB/s [推断]。
- 两个桌面窗口与扩展模式下相同，分在两条 AXI 总线上：ESMART0、CLUSTER1 在总线 0，ESMART2、CLUSTER2 在总线 1。总线与读通道号的规则见[显示控制器 VOP2 与 HDMI › AXI 总线与读通道号](../../../external/vop2-hdmi/README.md#AXI%20总线与读通道号)。
- VP1 出自己的时序，帧开始（场）中断开着：目标 1 的垂直同步由本口的 DPC 上报，见"垂直同步上报"。

## 模式枚举

- 每条路径按自己目标的模式表建目标模式集（目标 1 的 EDID 表、目标 0 的 EDID 表或接管模式），只列对源侧（pin 住的源模式，或复制源的源模式集）在这条路径的缩放下可行的条目（`RkgDispCalcPathFilter`，判据 `RkgDispCalcPathPairOk`，见 [VidPn › 路径约束](../../topology/vidpn/design.md#DSP-TOP-VIDPN-PAIR%20路径约束)），窗口类别取各自口当前的桌面窗口（第一个口的开关为 0 时只认同尺寸）。一条都对不上时目标模式集原样留着并写一行 `W`。
- 一个源有两条路径（复制）时，源模式集在第一条路径处理时一次建好，第二条路径不再重建（`RkgDispEnumCloneSrcModes`、`RkgDispCalcCloneSrcModesPinned`）：候选是两张目标模式表的并集，每个尺寸要同时满足两条：
  1. 不超过共同上限（`RkgDispCalcCloneSrcBound`）：宽不超过两张表各自最大宽中较小的一个，高不超过两张表各自最大高中较小的一个。两维分开取，Linkr（1920×1080、1600×1200 等）与 Pixio（最大 3840×2160）的上限是 1920×1200。
  2. 对两条路径都可行，各按自己的路径缩放核一次（`RkgDispCalcPathSideFits`）。目标已 pin 时按 pin 住的有效区核对，没 pin 时按该目标的整张表核对；路径缩放已 pin 时只按那一种判（Identity 要同宽高），未定时同宽高、或 Aspect、Stretched、Centered 之一的缩放计划可行即可。
- 同宽高只留一条，1920×1080 排第一。一条都不收时取目标 0 的整张表并写一行 `W`，写出共同上限、两张表的条数与两个窗口类别。只有一台显示器时走单路径，源模式集就是那张表。
- 超过共同上限的尺寸不列，是因为系统提交复制时不选它们（见"复制源的共同上限"），列出来设置页就会出现选了必失败的分辨率。系统给复制源列分辨率的流程不按这条筛，这些尺寸由驱动在源模式集里去掉。
- 源模式集的内容变了时写一行 `I`：收了哪些尺寸，两个目标的表条数、窗口类别与 pin 住的有效区，共同上限，没收的尺寸是超过共同上限、还是哪个目标不可行及为什么不可行。写法见 [reference.md › 日志](reference.md#日志)。
- pivot 只表示那一侧的模式集这次不能改 [SDK: d3dkmdt.h:1232-1236]，那一侧 pin 住的模式仍然约束另一侧。源是 pivot、或这是复制的第二条路径（源模式集已由第一条路径建好）时，不动源模式集，但照样读出 pin 住的源宽高，用来过滤目标模式集和算缩放支持位；目标是 pivot 时同样读出 pin 住的有效区。
- 缩放支持位按"当前已 pin 的模式"算（`RkgDispCalcScaleSupportSets`），这是 `ScalingSupport` 字段的定义 [SDK: d3dkmdt.h:1046]：源与目标都 pin 住时只报这一对可行的几种，同宽高只有 Identity，不同宽高只有非 Identity 的几种；一侧没 pin 时按那一侧报告给系统的模式集逐对求并，模式集里有可行组合的缩放都报告。复制的第二条路径没 pin 源时按复制源的源模式集求并。
- 复制的两条路径共用一块主表面：另一条路径的内容旋转已 pin 时，这条路径的旋转支持位只报同一个角度（`RkgDispCalcCloneRotSupport`），与 `IsSupportedVidPn` 的"两条都 pin 住时必须相同"一致；另一条没 pin 时四个角度都报。
- `RecommendMonitorModes` 每个目标（含复制里的目标 1）都报自己显示器模式表的监视器源模式集，"目标 1 在复制时报目标 0 的表"的分支已删。
- `IsSupportedVidPn` 不要求复制的两条路径已 pin 的目标有效区相同，逐条路径用缩放计划核对（与提交同一个纯函数 `RkgDispCalcPathScale`，规则见 VidPn 的"路径约束"）：Identity 而尺寸不等不可行。另有"两条路径都已 pin 内容旋转时两者必须相同"（两个目标共用一块主表面，旋转由系统合成进主表面），不同时按不支持拒绝，写两条路径与各自的旋转取值，同一原因只写第一次、之后计数（`RkgDispCalcCloneRotCheck`）。
- 主路径：一个源的主路径是 `ImportanceOrdinal` 最小的路径，相同时取目标号小的（Commit 调纯函数 `RkgDispCalcPrimaryTarget`），记在 `Src[s].PrimaryTgt`。`DescribeAllocation` 的刷新率按主路径目标的生效模式报（目标 1 取 `Port1Applied`，目标 0 取 `Port0Applied`）；没有生效模式时退回按 Feed 与宽高查表的原路。
- 次路径的旋转支持仍报 Identity、Rotate90/180/270 与 Offset0；扫描不按角度转，旋转由系统合成。

## 翻页

翻页（`DSP-SCAN-FLIP`）按下列规则写与确认：

1. 写哪些口：源的 `TargetMask` 里已就绪的口。端口 0 已接管、端口 1 已点亮即为就绪。位图里有口而一个都没有就绪时，按现行做法拒绝；至少一个就绪时，只写就绪的口，不拒绝。
2. 每个口按本口桌面窗口的描述写整张窗口表，与地址同一笔本口 `CFG_DONE`（见[翻页](../../scanout/flip/design.md#桌面窗口：一份描述、一个写点)）；`Port0Win` 与 `Port1Win` 记的是两个口描述的几何，也就是源的宽、高与行距。窗口不归本驱动描述的口只写 `YRGB_MST` 与本口的 `CFG_DONE`。
3. 确认：每个口的帧起点中断在本口 `CFG_DONE` 位已自清时，把读到的待确认地址记成该口已生效的地址（每口一项）。源的待确认地址 `PendingPa`，只在"需要确认的口"都记到这个地址时，才写进 `ScanPa` 并清掉。需要确认的口是 `TargetMask` 里已就绪、且没有关停（`PortPowerOff` 为 0）的口。
4. 新翻页在两个口都确认之前送来时，`PendingPa` 换成新地址，两个口按新地址重新确认。每口记的是已生效的地址，翻页不需要清它。

- 每口记已生效的地址、不记确认位：翻页与中断之间不需要额外的同步。
- 驱动没有设置 `DXGK_DRIVERCAPS.MaxQueuedFlipOnVSync`，值为 0 [SDK: d3dkmddi.h:2426]。系统在上一张翻页完成之前是否再送下一张：未查到。第 4 条使规则不依赖它。

## 垂直同步上报

垂直同步中断（`DSP-SCAN-VSYNC`）按目标上报，不再按源上报：

1. 端口 p 的帧开始（场）置目标 p 的待报位。
2. DPC 对每个待报的目标 t：提供像素的源是 `Tgt[t].Feed`。源的 `TargetMask` 含 t 时上报一张 `CRTC_VSYNC`，`VidPnTargetId` = t，地址是源的 `ScanPa`。
3. 关着的目标沿用现行的代报，在任一口的这次垂直同步里上报。"关着"包括两种：`PortPowerOff` 非 0；在拓扑里而口没有就绪（拔线到系统重新提交之间、点亮失败）。

- 两个目标都报源的 `ScanPa`，也就是两个口都确认过的地址。当上报的地址等于翻页的地址时，系统认为这张翻页已上屏、前一块缓冲可以重新绘制 [推断]。只按先换过去的口上报时，另一个口最多再扫描一帧前一块缓冲，dwm 可能已在往里画。因此两个目标都等两个口确认。
- 代价：翻页完成以较慢的口为准，最多晚该口一帧。两个口刷新率不同时，桌面的翻页频率不超过较低的刷新率。
- 扩展与单路径时每个源只接一个目标，按目标上报与现行的按源上报结果相同。
- 两个口各量自己的帧长（`PortVsync100ns[口]`、`PortPeriod100ns[口]`），复制时与扩展时的做法相同。

## 热插拔与单个口断开

| 情形 | 驱动的处置 | 系统随后 |
|---|---|---|
| 拔下第二个口的显示器（含 `HdmiTestMask` bit1 模拟） | 热插拔线程关第二个口的输出、上报断开。目标 1 在系统重新提交之前仍在拓扑里：翻页只写第一个口，目标 1 由关着的目标代报。 | 提交只含目标 0 的拓扑 |
| 接上第二个口的显示器 | 读 EDID、上报接上 | 按保存的拓扑提交；恢复复制时，第二个口按目标 1 的路径点亮 |
| 拔下第一个口的显示器 | 第一个口不关输出，翻页仍然写这个口 | 提交只含目标 1 的拓扑；目标 0 离开时，第一个口扫描固件帧缓冲 |
| 第二个口的显示器关停（显示器电源） | 第二个口进待机，目标 1 由关着的目标代报 | 无 |

## 失败时的回退

| 失败 | 处置 |
|---|---|
| 缩放不可行 | `DxgkDdiIsSupportedVidPn` 判不支持；`DxgkDdiCommitVidPn` 返回 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED`，一笔硬件都不写 |
| 第二个口点亮失败 | 按 1080p60 重做一次，再失败时关输出、上报断开。第一个口不受影响，目标 1 由关着的目标代报 |
| 第二个口的窗口绑定失败 | 写一行 `W`，窗口留给解绑；第二个口出背景色 |
| 第一个口换模式或只做第 6 步失败 | 按快照写回固件的 1:1 窗口、扫描固件帧缓冲，排 10 秒重写回（第一个口的模式切换的现行做法） |
| 硬件动作失败 | 不使提交失败，记录与系统提交的一致（现行做法） |

## 光标、多平面叠加与颜色

- 硬件光标：只有第一个口有光标图层（ESMART3）。源的目标位图含目标 1 时，形状设置被拒，系统改用软件光标，两个口都看得到（`RkgDispCalcCursorSource` 的现行规则）。
- 多平面叠加：VP2 扫目标 0、VP1 扫目标 1，两个桌面窗口都取数并各按自己的路径缩放。池按源所在的口算；源接两个目标
  （`Src[s].TargetMask` = `0x3`）时，第一个口仍报本口的池，第二个口只报桌面一个平面，原因码
  `RKG_DISP_MPO_R_DUAL_TARGET`。现行 MPO 写清单只有一个 `Port`，完成记录按源每层也只有一份，不能只在第一个口开叠加：
  含层 1 或层 2 的复制源核对以 `clone: targets 0 and 1` 拒绝，由 DWM 为两个目标合成；仅桌面翻页与关窗不受影响。
  判据见[多平面叠加的能力与核对 › 每源的能力](../../mpo/caps-check/design.md#DSP-MPO-CHECK-CAPS%20能力与档位)。
- Gamma 与颜色：每个目标按自己的口装表，与扩展模式相同，复制没有特例；10 位色深同样按每个口自己的 EDID 与开关判，复制时两个口可以不同。

## 系统规则

| 规则 | 内容 | 依据 |
|---|---|---|
| 复制的两个目标可以用不同的分辨率与刷新率 | 一个源可以接多个目标。驱动用两个 CRTC 实现复制时，两个输出可以有不同的分辨率与刷新率。 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/introduction-to-video-present-networks] |
| 目标模式集按各自的显示器报告 | 目标接着显示器时，只把这台显示器也支持的模式列进该目标的模式集。复制时同样如此。 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/enumerating-cofunctional-vidpn-source-and-target-modes] |
| 源模式与目标模式不同时由路径缩放表达 | `D3DKMDT_VPPS_IDENTITY` 只在源模式与目标模式的空间分辨率相同时可用。`CENTERED`、`STRETCHED`、`ASPECTRATIOCENTEREDMAX` 用于两者不同。 | [SDK: d3dkmdt.h:869-902][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmdt/ne-d3dkmdt-_d3dkmdt_vidpn_present_path_scaling] |
| 驱动用缩放支持位报告能做的缩放 | `DxgkDdiEnumVidPnCofuncModality` 对缩放没 pin 的路径，按约束调整 `ContentTransformation.ScalingSupport` 的五位：`Identity`、`Centered`、`Stretched`、`AspectRatioCenteredMax`、`Custom`。 | [SDK: d3dkmdt.h:1010-1054][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/enumerating-cofunctional-vidpn-source-and-target-modes] |
| 做不到的缩放在提交时拒绝 | 驱动做不到路径要求的缩放时，`DxgkDdiCommitVidPn` 返回 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED`。支持 `ASPECTRATIOCENTEREDMAX` 的驱动不设 `NOTSPECIFIED`。 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmdt/ns-d3dkmdt-_d3dkmdt_vidpn_present_path_transformation] |
| 系统的缺省缩放 | 源与目标分辨率不同时，`SetDisplayConfig` 用调用方给的缩放，驱动不支持时用适配器缺省。带 Windows 7 功能的 WDDM 驱动，缺省是 `ASPECTRATIOCENTEREDMAX`。 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/scaling-the-desktop-image] |
| 复制源的分辨率列表 | 系统给复制源列模式时，源尺寸等于某条路径的目标有效区，要求该路径报 `Identity`；不等时要求报任一非 `Identity` 的缩放。驱动只报 `Identity` 时，系统不会给两条路径配不同的有效区。 | dxgkrnl 的模式列表函数（`OBTAIN_MODES_ON_SOURCE` 一段），反汇编 |
| 缩放支持位的含义 | `ScalingSupport` 是"按当前已 pin 的模式"能做的缩放。一侧没 pin 时，拿那一侧的某一条模式代替整个模式集会遗漏可行的缩放：系统按这几位逐对判断，代替的那一对之外的组合都被当成不可用。 | [SDK: d3dkmdt.h:1046]；dxgkrnl 的 `OBTAIN_MODES_ON_SOURCE`，反汇编 |
| 系统列模式时 pin 缩放的顺序 | 系统列模式时，对一对已 pin 的源与目标模式，按 Identity、AspectRatioCenteredMax、Stretched、Centered、Custom 的顺序，pin 支持位里有的缩放。 | dxgkrnl 的 `OBTAIN_MODES_ON_SOURCE`，反汇编 |
| 报告为支持却 pin 不上的缩放与旋转 | 系统 pin 缩放或旋转时先按路径的支持位核对，再调 `IsSupportedVidPn`；源与目标同宽高时只接受 Identity 与 Custom。列模式过程中 pin 一种已报为支持的缩放或旋转失败时，系统记 "Failed to pin the reported-as-supported … mode on the path" 或 "Unable to set scaling on the path"，这个源的整张模式列表都作废。 | dxgkrnl 的 `DMMVIDPNPRESENTPATH::PinContentScaling`、`IsValidContentScaling`、`PinContentRotation` 与 `OBTAIN_MODES_ON_SOURCE`，反汇编 |
| 复制组不比较模式 | dxgkrnl 的 `IsValidCloneGroup` 只比较同组路径的适配器与源号，不比较源模式、目标模式与缩放。 | dxgkrnl 的 `IsValidCloneGroup`，反汇编 |
| 只用硬件复制 | DWM 复制指每条路径各用一个源，由 dwm 把同一桌面画进每个源。系统只在驱动声明 `DXGK_DISPLAY_DRIVERCAPS_EXTENSION.VirtualModeSupport` 时用它。本驱动不声明，系统只用"一个源接两个目标"。驱动判不支持时，系统换下一个候选目标，没有候选时整次失败，不改用 DWM 复制。 | [SDK: d3dkmddi.h:2790-2799]；dxgkrnl 的 `BTL_TOPOLOGY_CONSTRUCTOR::_ConstructClone`，反汇编 |
| 缺省缩放的取值 | dxgkrnl 的 `GetAdapterDefaultScaling` 对 WDDM 1.1 及以上的驱动返回 4（`ASPECTRATIOCENTEREDMAX`）。`IsValidContentScaling` 在源与目标尺寸相同时只接受 `IDENTITY` 与 `CUSTOM`；尺寸不同而缩放是 `IDENTITY` 时只记日志，仍判合法。 | dxgkrnl 的两个同名函数，反汇编 |
| 复制源不超过共同上限 | 系统提交复制（`SetDisplayConfig`、设置页）时，复制源的宽与高不超过复制组里各台显示器最大宽、最大高中较小的那个；源模式集里超过的源模式不选。DDI 本身不禁止一条路径的源大于目标。 | 见下一节 |

- 反汇编的映像版本见 [dxgkrnl 与 dxgmms2 › 映像版本](../../../external/dxgkrnl/README.md#映像版本)。
- 系统设置对复制组只给一个"显示器分辨率"列表，列出复制源的源模式。缩放方式不在设置中提供，系统按缺省的 `ASPECTRATIOCENTEREDMAX` 提交 [推断]。设置界面的行为未查到公开文档。列表来自系统列模式的流程，不按共同上限筛；选了超过共同上限的分辨率时，系统选源时跳过它，设置页提示无法保存（开发板实测）。
- 源模式已定、目标模式没 pin 时，系统给每条路径选哪一条目标模式：未查到。本文件的设计对任一种选择都成立。
- 复制源的翻页项带哪一个目标号：未查到。"垂直同步上报"一节的规则对两个目标号都成立。

## 复制源的共同上限

结论：WDDM 的 DDI 允许一条路径的源模式大于目标模式（缩小），但系统给复制源选源模式时有一个上限，桌面不能大于较小那台显示器的最大模式。Linkr（最大 1920×1080，另有 1600×1200）与 Pixio（3840×2160）复制时，桌面最大 1920×1080，不能是 3840×2160 或 2560×1440。

DDI 不限制缩放的方向：

- `D3DKMDT_VPPS_CENTERED`、`STRETCHED`、`ASPECTRATIOCENTEREDMAX` 只要求源与目标的空间分辨率不同，没有规定哪一侧大 [SDK: d3dkmdt.h:873-887]。`ScalingSupport` 是"按当前已 pin 的模式"能做的缩放 [SDK: d3dkmdt.h:1046]。
- WDK 文档说明 `SetDisplayConfig` 在桌面与显示器分辨率不同时按缩放显示，同样不分方向 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/scaling-the-desktop-image.md:25-48]。
- dxgkrnl 的 `CalculateScaling` 按缩放算桌面在显示器上的矩形：`CENTERED` 而源的任一维大于目标时改按保持宽高比算，`STRETCHED` 与保持宽高比两种对两个方向都算。
- 开发板实测：扩展时系统列模式，对源 0 → 目标 1（Pixio）pin 了源 3840×2160、目标 1920×1080 与缩放 4，并调 `IsSupportedVidPn` 核对。

系统选复制源的上限（dxgkrnl 的最佳模式逻辑，反汇编）：

1. `BmlPreparePathOrderAndVidPn` 对每条路径取这条路径显示器的监视器源模式（它调用的一个函数用 `MonitorGetNextMonitorSourceMode` 逐条遍历），两维分开取最大有效区，并且不小于首选模式的有效区。
2. 同一函数对复制组的次路径取组内各路径这个值的逐维最小，作为源模式的上限。
3. `BmlFunctionalizeVidPn` 选源模式时，`PrimSurfSize` 的宽或高超过上限的源模式记一个诊断码后跳过，不 pin。有三个标志位可跳过这一步（路径顺序的两个标志与路径描述的一个标志），它们的含义：未查到。
4. 头文件里的模式裁剪原因 `D3DKMDT_MPR_CLONE_PATH_PRUNED` 写明，复制组里的模式会因为其它路径的显示器而被裁掉 [SDK: d3dkmthk.h:290]。

开发板实测与这一规则一致：

- 扩展下 Pixio 为 3840×2160 时，用 `SetDisplayConfig`（`VALIDATE` 标志 `0x460`、`APPLY` 标志 `0x6A0`）提交源 3840×2160 的复制，并保留两个目标模式。每一次两路径的协商都是：没有 pivot 的枚举之后，系统直接 pin 源 1920×1080（源模式集的第一条），没有一次 pin 源 3840×2160；最后提交源 1920×1080，目标 1 为 3840×2160、缩放 4，目标 0 为 1920×1080、缩放 1。
- 设置页在复制时选 3840×2160：协商同上，没有提交，设置页提示"无法保存这些设置"。
- 同一状态下 `EnumDisplaySettings` 列出了 3840×2160 与 2560×1440。系统给复制源列分辨率时只 pin 主路径（目标 1）的目标模式，次路径（目标 0）的目标模式始终没 pin，这一上限不参与列模式。

驱动的做法：复制源的源模式集按两张目标模式表算共同上限（`RkgDispCalcCloneSrcBound`），超过的尺寸不列，日志写 `over the common bound`。系统按监视器源模式取最大值，监视器源模式集含本驱动按模式表推荐的模式；按模式表计算的上限因此不大于系统的上限，列出的尺寸系统都能选 [推断]。

## 硬件事实

| 项 | 内容 | 依据 |
|---|---|---|
| 视频端口与窗口 | VP1、VP2 各有自己的时序寄存器、提交位与帧开始（场）中断。每个窗口都可以归任一 VP，归属写在 `OVL_PORT_SEL` 的窗口字段里。扩展模式下两个口各用自己的 VP，各自出 3840×2160@60。 | [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data 的 possible_vp_mask）]；开发板实测 |
| 两个窗口扫描同一块缓冲 | 窗口只记扫描地址。Linux 的窗口核对不检查别的窗口是否用同一块缓冲。 | [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_check）][推断] |
| 两个口的生效时刻 | 提交寄存器每个 VP 一个端口位，带写使能位。各 VP 在自己的帧开始取走影子寄存器。没有让两个 VP 在同一帧生效的机制；拼接（splice）只把 VP0 与 VP1 合成宽度超过 4096 的一路输出。 | [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（rk3588_vop2_cfg_done、vop2_pending_done_bits）] |
| 视频端口的后处理缩放 | 后处理缩放只用于把整幅画面缩进四边留白，`POST_SCL_CTRL` 只有横、竖两个缩小使能位。合成按时序的有效区进行，不能把与时序尺寸不同的源缩放到有效区。 | [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_post_config）] |
| 窗口延迟 | 窗口延迟（`SMART_DLY_NUM`、`CLUSTER_DLY_NUM`）只随 HDR 模式取值，不随缩放变。 | [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_setup_dly_for_window）] |

窗口的缩放能力、因子算式、隔行取与偶数宽的规则移到了[显示控制器 VOP2 与 HDMI › 位置、尺寸与缩放](../../../external/vop2-hdmi/README.md#位置、尺寸与缩放)，要点：Esmart 类窗口放大与缩小上限 8 倍、Cluster 4 倍、源宽上限 4096；因子照 Linux 的 `vop2_scale_factor`（放大 16 位小数、双线性缩小 12 位小数、逐次减 1 校准）；竖向源高不小于目标高 2 倍时隔 1 行取、4 倍时隔 3 行取；Esmart 横向缩小时源宽与目标宽都要是偶数。
- 两个口的桌面窗口：第一个口是 ESMART2（`DeskCluster` bit0 = 1 时 CLUSTER2），第二个口是 ESMART0（bit1 = 1 时 CLUSTER1）。1080p 与 4K 之间是 2 倍，在两类窗口的上限之内。
- 多平面叠加的窗口写表（`driver/dispout_mpo_calc.c` 的两个因子函数）用同一个因子算式（`RkgDispCalcScaleFactor`），放大与缩小的因子都按 `vop2_scale_factor`；叠加窗口不隔行取。

## 缩放

缩放计划、缩放支持位与带缩放的窗口写表用纯函数 `RkgDispCalcScalePlan`、`RkgDispCalcScaleSupport`、`RkgDispCalcScaleFactor` 与带缩放的 `RkgDispCalcLayerWindowWrites`、CLUSTER2 桌面写表。两个口都接到这些纯函数：提交时逐条路径解析缩放并核对，两个口都按自己路径的缩放出图，目标 0 的窗口类别取第一个口的桌面窗口（ESMART2 或 CLUSTER2）。路径缩放的解析与核对是 `RkgDispCalcPathScale`：两个目标同一口径，未定的缩放（0/254/255）同尺寸取 Identity，尺寸不同依次取 Aspect、Stretched、Centered 中第一种可行的；明确写了 Identity 而尺寸不等时不可行。提交时每条路径的目标模式、缩放、目标矩形与两轴因子写进一行 `I`。

源宽高为 Sw×Sh，目标有效区为 Tw×Th：

| 缩放 | 目标矩形（左, 上, 宽, 高） | 何时报告支持 |
|---|---|---|
| `IDENTITY` | (0, 0, Sw, Sh) | Sw = Tw 且 Sh = Th |
| `CENTERED` | ((Tw − Sw) / 2, (Th − Sh) / 2, Sw, Sh) | 尺寸不等，Sw ≤ Tw 且 Sh ≤ Th |
| `STRETCHED` | (0, 0, Tw, Th) | 尺寸不等，两轴倍率都可行 |
| `ASPECTRATIOCENTEREDMAX` | 按源的宽高比放进有效区的最大矩形，居中，宽高取偶数 | 尺寸不等，两轴倍率都可行 |

- 倍率可行的条件：两轴倍率都不超过窗口类别的上限（Esmart 8 倍，Cluster 4 倍，放大与缩小相同）；源宽不超过 4096；Esmart 窗口横向缩小时源宽与目标宽是偶数。
- 目标矩形以外是视频端口的背景色。两个口的背景色都写黑（`DSP_BG` = 0）。
- 一个纯函数给出缩放计划（`RkgDispCalcScalePlan`）。输入：窗口类别、缩放、源宽高、目标有效区。输出：目标矩形、两个因子、两个模式、隔行取档位与拒因。VidPn 的缩放支持位（`RkgDispCalcScaleSupport`，与计划同一个函数判定）、提交核对与两个口的窗口写表都用它。多平面叠加的两个因子函数用同一个算式（`RkgDispCalcScaleFactor`）。
- 窗口写表：`ACT_INFO` = 源宽高，`VIR` = 源行距 ÷ 4，`DSP_INFO` = 目标矩形的宽高，`DSP_ST` = 目标矩形的左上角，再加缩放因子、模式与隔行取位。滤波取双线性：Esmart 的 `SCL_CTRL` 每轴不缩放写 `0x4`、放大写 `0x5`、缩小写 `0x6`。缩放为 1:1 时，写表与现行写表逐笔相同。
- 代价：竖向倍率不小于 2 时按隔行取，细线与小字可能缺失一行像素 [推断]。
- 复制时桌面不超过共同上限，4K 源缩到 1080p 的组合在复制里不出现。缩小只在源的某一维大于这条路径 pin 住的目标模式时出现，例如源 1600×1200 到 Linkr 的 1920×1080（竖向 1200 到 1080），或目标 pin 在比显示器最大模式小的模式上。缩放计划与提交核对仍按两个方向实现。
- 4K 源在 1080p60 时序上缩小时，窗口每输出一个像素要处理两个源像素。VOP2 在 148.5 MHz 像素时钟下能否持续取数：未确认。

## 进入、退出与模式变化

`CommitVidPn` 记账之后逐个目标处理。顺序与现行做法相同：先第二个口，再第一个口，最后是目标 0 离开拓扑时第一个口改为扫描固件帧缓冲。目标模式变了走各自口的换模式入口；下表的"窗口几何"各格属于缩放。

| 目标的变化 | 第二个口 | 第一个口 |
|---|---|---|
| 目标模式变了 | 换模式（点亮序列），再按新的窗口几何绑定窗口 | 换模式六步，第 6 步按新的窗口几何写 |
| 目标模式不变，窗口几何或提供像素的源变了 | 提交只记下新几何的描述，已绑时由翻页把新地址与新几何写进同一张窗口表，不先解绑 | 提交只记下新几何，翻页带来新主表面的地址时地址与几何同一笔写 |
| 都不变 | 不写 | 不写 |
| 目标离开拓扑 | 关输出 | 改为扫描固件帧缓冲 |

- 窗口几何指源宽高、行距、目标矩形与缩放。比较生效时序用完整的模式结构，比较窗口用窗口几何。
- 扩展与复制来回切换时，目标模式不变的口只换窗口所扫描的源，PHY 与时序都不重写，显示器不断信号。
- 第二个口与第一个口同一个做法：提交时按新几何记下窗口描述（`RkgDispPort1DeskWant`，几何与所属提交号），窗口仍按旧几何扫旧缓冲；翻页送来这次提交、宽高等于新描述的缓冲时，整张窗口表与地址写进同一笔 `CFG_DONE`，不先解绑。解绑那一笔会把窗口关掉一帧，Pixio 上就是一次闪黑。槽、port mux 与混合器在绑定时已经写好，只换窗口时不动它们。细节见[翻页 › 第二个口的描述与绑定](../../scanout/flip/design.md#第二个口的描述与绑定)。
- 第一个口时序不变、只换窗口时，提交只记下新几何；随后的换模式翻页带来新主表面的地址时，地址与几何写进同一笔 `CFG_DONE`。细节见 [第一个口的模式切换 › 时序不变、只换窗口时的地址与几何](../port0-mode-switch/design.md#DSP-HDMI-P0SW-BUF%20桌面窗口的待写描述)。
- 窗口绑定仍等源有了与最新一次提交同号的扫描地址。提供像素的源换了而新源尚无地址时，窗口留在原来的缓冲上，第一张翻页送来后补绑。

## 依赖

- 依赖 [模式设置](../../topology/mode-set/README.md)的点亮、换模式与关输出入口，以及第二个口的上电前提核对。
- 依赖 [VidPn 与模式枚举](../../topology/vidpn/README.md)的两张目标模式表、去重与精确认模式（`RkgDispCalcPort1ReportModes`、`RkgDispCalcModeMatch`），以及复制源的共同上限、源模式集、缩放支持位、主路径与复制旋转的纯函数（`RkgDispCalcCloneSrcBound`、`RkgDispCalcCloneSrcModesPinned`、`RkgDispCalcScaleSupportSets`、`RkgDispCalcPrimaryTarget`、`RkgDispCalcCloneRotCheck`、`RkgDispCalcCloneRotSupport`）。
- 依赖 [视频端口与图层](../vp-layers/README.md)的 `RkgDispVpLightUp`、`RkgDispVpRestore`、`RkgDispVpStandby`；`DSP_IF_EN` 的字段事实见 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)。
- 复制由 `CommitVidPn` 按每个目标的路径处理，没有进入与退出调用。
- 热插拔线程拔掉第二个口时走关输出入口，目标 1 的连接态照旧值写回；停止与移除设备时 `RkgDispDestroy` 在停热插拔线程之后调关输出入口。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两个口各用自己的视频端口与时序 | 替换前的做法只有一个时序源，两台显示器只能同一时序。各用自己的 VP 时，每个目标可以用自己的分辨率与刷新率，复制也不再需要专用状态：两个口按扩展模式点亮，颜色、光标、显示器电源与唤醒沿用逐口路径；多平面叠加按单端口实现以 `clone` 回退。扩展与复制来回切换时，模式不变的口不重写时序。代价：两个窗口各读一遍源缓冲；两个口不在同一帧换图，翻页完成以较慢的口为准 | 保留接口复用，两台模式完全相同时仍用它：省一个窗口的读带宽，却留两条做法与两套状态；只保留接口复用：做不到不同分辨率 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/introduction-to-video-present-networks] |
| 只用硬件复制，不声明 `VirtualModeSupport` | 硬件复制不占 GPU：两个口直接扫描同一块主表面 | 声明 `VirtualModeSupport`，由 dwm 给每个目标各画一份桌面：GPU 每帧多合成一遍，光圈段多一组主表面；这一能力位还改变单屏的模式行为 | [SDK: d3dkmddi.h:2790-2799]；dxgkrnl 的 `BTL_TOPOLOGY_CONSTRUCTOR::_ConstructClone`，反汇编 |
| 缩放由目标口的桌面窗口完成 | 视频端口的后处理缩放只能缩小，合成按时序的有效区进行 | 用后处理缩放：源与时序尺寸不同时做不到 | [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_post_config、vop2_setup_scale）] |
| 报告 `IDENTITY`、`CENTERED`、`STRETCHED`、`ASPECTRATIOCENTEREDMAX`，不报 `CUSTOM` | 系统的缺省缩放是 `ASPECTRATIOCENTEREDMAX`，驱动必须能做；只报 `IDENTITY` 时系统不给两个目标配不同的有效区 | 只报 `IDENTITY`：复制只能同分辨率；报 `CUSTOM`：没有可描述的自定义缩放 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/scaling-the-desktop-image] |
| 复制源的源模式集取两张目标模式表的并集里不超过共同上限的尺寸，目标已 pin 时按 pin 住的有效区收窄 | 桌面可以取两台显示器的任一个分辨率，只要不超过共同上限；与桌面不同宽高的那台用自己的模式、由窗口缩放。每条源模式要两个目标都能做到才进源模式集，系统不会提交驱动做不到的组合。超过共同上限的尺寸系统提交时不选，列出来设置页会出现选了必失败的分辨率。目标已 pin（例如保留两个目标模式转复制）时，源模式集只列与 pin 住的目标模式能同时用的尺寸。1920×1080 排第一，两台显示器通常都支持。 | 不加共同上限：设置页列出 3840×2160 与 2560×1440，选后提示无法保存，`SetDisplayConfig` 带 `SDC_ALLOW_CHANGES` 时改用 1920×1080；取目标 0 的整张表：第二台只能用目标 1 也做得到的尺寸；取两张表的交集：桌面不能用 1600×1200 这类只有一台有、又在上限之内的分辨率；目标已 pin 时仍按整张表核对：列出 pin 住的目标模式做不到的尺寸，系统 pin 上去之后才被拒绝 | `driver/dispout_calc.c` 的 `RkgDispCalcCloneSrcBound`、`RkgDispCalcCloneSrcModesPinned`；dxgkrnl 的 `BmlPreparePathOrderAndVidPn`、`BmlFunctionalizeVidPn`，反汇编 |
| 接受系统的上限：复制时桌面不大于较小的显示器 | 系统的上限按每台显示器的监视器源模式算，驱动能改的只有上报的模式；绕过上限的两种做法都要上报不真实的能力 | 给 Linkr 推荐 3840×2160 的监视器源模式以抬高上限：系统把这条当作 Linkr 支持的模式，会给它 pin 4K 的目标模式 [推断]；声明 `VirtualModeSupport`：复制改由 dwm 给每个目标各画一份桌面，并改变单屏的模式行为（见"只用硬件复制"一条） | [SDK: d3dkmddi.h:2790-2799]；dxgkrnl 的 `BmlPreparePathOrderAndVidPn`，反汇编 |
| 缩放支持位按已 pin 的模式算，没 pin 的一侧按模式集逐对求并 | 系统按这几位判断每一对源与目标模式能否同时用，也按这几位挑要 pin 的缩放；报少了，系统认为可用的组合不可用（不选 3840×2160 的源），报多了，系统 pin 上去被拒绝，列模式整张作废 | 拿本次加进去的第一条源模式与第一条目标模式代替整个模式集：复制源的并集第一条是 1920×1080、Pixio 第一条是 3840×2160，这一对的支持位没有 Identity；pivot 时把那一侧当成 0：同宽高的一对也报 Centered、Stretched、Aspect | [SDK: d3dkmdt.h:1046]；dxgkrnl 的 `OBTAIN_MODES_ON_SOURCE`、`DMMVIDPNPRESENTPATH::IsValidContentScaling`，反汇编 |
| 翻页以两个口都确认新地址生效为完成，两个目标都报这个地址 | 系统按上报的地址认定翻页上屏、前一块缓冲可以重画；另一个口还在扫描前一块时报完成，会让它显示正在画的缓冲 | 每个目标报自己口读回的地址：先换的口一到就报完成 | [推断] |
| 每个目标在自己口的帧开始上报 | 系统按目标号匹配垂直同步；两个口的刷新率可以不同 | 按源上报：任一口的帧开始给源的全部目标各报一张，较慢的口被报成较快的频率 | dxgmms2 的 `VidSchiIsExpectedVSyncCookie`，见[dxgkrnl 的翻页与垂直同步](../../../external/dxgkrnl/flip-vsync.md#垂直同步的上报) |
| 拓扑里有、口没有就绪的目标按关着的目标代报 | 拔线到系统重新提交之间，送给这个源的翻页仍要完成 | 不报：翻页队列等不到垂直同步，超时恢复 | `driver/dispout_irq.c` 的 `RkgDispDpcReportOff` |
| 复制源含叠加层时核对以 `clone` 拒绝，由 DWM 为两个目标合成 | 两个 VP 各扫各的目标，但现行 MPO 写清单只有一个 `Port`，完成记录按源每层一份；只在第一个口开叠加会让第二个口的透明洞变黑 | 把第一个口的叠加写表原样用于第二个口：两个目标的有效区与缩放可以不同，完成记录会互相覆盖；认为 VP1 不取数：与逐口翻页和绑定代码不符 | `RkgDispCalcMpoCloneReject`、`RkgDispMpoCheck3Body`、`RkgDispMpoFlipPrepare` |
| 时序不变、只换窗口时两个口都不在旧缓冲上先套新几何 | 提交与新主表面的翻页相隔约一帧；先写几何会让窗口按新行距读旧缓冲，整屏斜条纹（开发板实测）。第二个口还多一次解绑，窗口关掉一帧会闪黑。等新地址到了把地址与几何写进同一笔 `CFG_DONE`，两个口的窗口与缓冲始终配套 | 提交里先写新几何；第二个口先解绑再绑定 | `RkgDispPort0DeskWant`、`RkgDispPort1DeskWant`、`RkgDispCalcDeskFlipPlan` |

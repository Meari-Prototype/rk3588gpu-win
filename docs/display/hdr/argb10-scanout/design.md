# 10 位主表面扫描的设计

本文件写 10 位 RGB 主表面在翻页、第 3 版核对与选段三处的判据，以及打开 HDR 时源模式集另报 10 位格式的条件与依据。
AFBC 的布局与 Cluster 写表见[Cluster 窗口与 AFBC](../../mpo/cluster-afbc/design.md)；
每帧翻页的其余判据见[翻页与扫描地址](../../scanout/flip/design.md)。

## 格式与布局

- 10 位主表面的 DXGI 格式是 `R10G10B10A2_UNORM`（24）；`RkgSurfDxgiToD3dddi` 把它转成
  `D3DDDIFMT_A2B10G10R10` = 31（`driver/surfdesc.h`）。
- 格式 35（`D3DDDIFMT_A2R10G10B10`）只会来自内核自建的线性标准分配，用户态的可显示资源不用它。
- 本驱动只认一种 AFBC 修饰符 `0x0800000000000051`（16×16 | YTR | SPARSE）。10 位 AFBC 的
  `WIN_CTRL0` 格式码是 XRGB101010、`AFBCD_CTRL` 的 AFBC 格式码是 ARGB2101010，
  红蓝交换按内核格式 31 置 1（`RkgDispCalcMpoClusterAfbcWrites`，`driver/dispout_mpo_calc.c`）。
- VOP2 的 AFBC 解码器只在 Cluster 窗口里；Esmart 窗口没有这一级。因此 10 位 AFBC 只能上 Cluster 桌面或
  Cluster 叠加窗口。

## 每帧翻页

`RkgDispCalcDirectFlipAlloc` 在宽、高、行距之后判格式（`driver/dispout_calc.c`）：

| 分配格式 | 布局 | 提交模式 | 窗口 | 结果 |
|---|---|---|---|---|
| 31 | AFBC | 21 或 22 | Cluster | 放行 |
| 31 | AFBC | 21 或 22 | 不是 Cluster 或未知 | 降级，`10-bit afbc needs a cluster window` |
| 31 | 线性 | 21 或 22 | 任意 | 降级，`10-bit linear cannot be scanned` |
| 35 | 线性 | 21 或 22 | 任意 | 降级，`10-bit linear cannot be scanned` |
| 其它 | 任意 | 任意 | 任意 | 按原来的"格式与提交模式不同"降级 |

- 提交模式只决定几何与行距：10 位 AFBC 表的格式码按分配格式配；分配格式 31 可以与提交模式的
  8 位格式 21、22 不同。分配的行距仍按 AFBC 的 Wb × 64 核（`RkgDispCalcFlipAllocPitch`）。
- 桌面窗口取本帧要写的口：`RkgDispFlipApply` 在调用核对之前遍历 `WriteMask`，只有每个要写的口的
  `Disp->Desk.DeskWin[Port]` 都是 CLUSTER1 或 CLUSTER2 时才把窗口交给核对；有一个不是（含记录未知）就按
  非 Cluster 处理。复制模式下一个源接两个口时，任一口不是 Cluster 就整笔降级，与布局切换计划的
  "任一口判降级就整笔不写"同一口径。
- 降级沿用现有路径：不写硬件、把地址记成已扫、仍然报完成，画面停在上一帧。原因码
  `RKG_DISP_DFLIP_R_10BIT_LINEAR` = 7、`RKG_DISP_DFLIP_R_10BIT_WINDOW` = 8；计数格后缀是
  `10bit_linear` 与 `10bit_window`，`gpudiag` 的 `downgrade_*` 行按原因各一格（`driver/ddi.c`）。
- 叠加平面的翻页核对也用同一个函数：`DfMode.Format` 取分配格式，因此格式相等这一条直接通过；
  10 位叠加平面的窗口与整幅限制由第 3 版核对与叠加窗口写表判（见下一节与
  [多平面翻页](../../mpo/plane-flip/design.md)）。

## 第 3 版核对

`RkgDispCalcMpoCheck3` 的平面入参增加三项：分配布局 `Layout`、分配宽 `AllocWidth`、分配高
`AllocHeight`。第 3 版核对入口从 `RkgAllocQueryFlip` 的快照原样移入（`RkgDispMpoCheck3Body`，
`driver/dispout_mpo.c`）。判据按下面的顺序，任一条不成立就停在该平面：

1. 布局只认 0（线性）与 1（AFBC）。别的值拒，字段 `allocation layout`，取值是布局值。
2. 格式：
   - 21、22、32 照旧放行。
   - 31 只在布局是 AFBC 且窗口是 Cluster 时放行。线性 31 拒，字段 `Format`、取值 31，原因
     `10-bit linear cannot be scanned`；AFBC 但窗口不是 Cluster 也拒，字段 `Format`、取值 31，原因
     `10-bit afbc needs a cluster window`。
   - 35 拒，字段 `Format`、取值 35，原因 `10-bit linear cannot be scanned`。
   - 其它格式拒，字段 `Format`，取值原样。
3. AFBC 平面（布局是 1）另判一条：窗口不是 Cluster 时拒，字段 `window for the layer`、原因串 `an afbc plane needs a cluster window`。源矩形只要求在分配之内：起点不必是 (0,0)，宽高也不必等于分配；裁剪起点与有效尺寸由 Cluster 写表的 `pic_offset`、`pic_size` 与 `transform_offset` 表达（见 [Cluster 窗口与 AFBC](../../mpo/cluster-afbc/design.md)）。

- 窗口类别按平面自己的 `Window` 算，不依赖池：`Mpo` = 0 时核对入参没有池，10 位 AFBC 桌面仍要能判。
  同一个 `Cl` 也用于缩放上限与翻转位：窗口是 Cluster 时按 4 倍、禁翻转，`Mpo` 0 或探测档（`Mpo` 2）只要
  平面窗口是 Cluster 也照此判。这是有意的——限制来自窗口硬件，不是池；`Mpo` 0 的缺省桌面回 Esmart，
  `Cl` 为 0，旧行为不变；探测档多平面仍先按 `probe mode` 拒。
- 理由：AFBC 写表按分配宽高算超块网格，源矩形只要求落在分配之内；裁剪起点用 `TRANSFORM_OFFSET` 表达。核对的判据与
  叠加窗口写表、桌面布局切换计划是同一口径，核对放行的组合翻页不会再拒。
- 拒绝写平面序号、层号、窗口、字段与取值；纯函数把原因串放在结果的 `Why` 里，调用方接在拒绝行尾
  （`RkgDispMpoLogReject`）。字段码 `RKG_DISP_MPO_F_LAYOUT` = 24、`_ALLOC_WIDTH` = 25、
  `_ALLOC_HEIGHT` = 26，`RKG_DISP_MPO_F_LAST` 跟着改成 26（仍小于归属行的槽 29）。

## 选段

`RkgDispCalcAllocSegPlan` 的可扫描格式表里，31 只在布局是 AFBC 时算可扫描；线性 31 与其它不能扫描的
格式一样降回普通共享段，`Demoted` 记 1（`driver/dispout_calc.c`）。8 位三种格式（21、22、32）线性与
AFBC 都可扫描。这样声明可显示能力的分配一定能被扫描，扫不了的格式交给 dwm 合成。

## 源模式

结论：开关 `HdrCaps` 的有效值为 1、`SetTimings` 非 0（两个开关都缺省为 1）、路径的目标上报链路能力位 2
（`HighColorSpace`）、且该口的桌面窗口是 Cluster 窗口时，源模式集的每条模式另报一份同尺寸、同行距、像素格式为
`D3DDDIFMT_A2B10G10R10`（31）的源模式，最大的尺寸（Pixio 的 3840×2160）也在内；其余情形只报 8 位格式（21）。
`SetTimings` 写 0 时 `HdrCaps` 的有效值按 0 处理
（[HDR10 信令的设计](../hdr10-signaling/design.md)的"开关的有效值"），两个条件一起不成立。

### 为什么要报

- 系统打开 HDR 时先按输出色彩空间定一种 HDR 主表面像素格式（dxgkrnl 的
  `ADAPTER_DISPLAY::DetermineHdrPixelFormatFromColorSpace`），再由最佳模式逻辑的
  `BmlPixelFormatMatchHdrPixelFormat` 用它核对 `D3DDDIFORMAT`：FP16 一档只认 113，10 位一档只认 31 或 35
  （反汇编事实见[自动颜色管理的平台事实](../auto-color/platform.md)的"主表面像素格式与线路"）。核对的对象是源模式的
  像素格式，没有对得上的源模式时系统保持 SDR [推断]。
- 本驱动只声明 10 位 ARGB 扫描（`HdrARGB10ScanoutSupport`），`HdrFP16ScanoutSupport` 恒 0，因此 HDR 一档是 10 位。
- 开发板实测与这条推断一致：源模式集只有 21 时，`advcolor.ps1 -Set on` 之后 `hdrUserEnabled=1`、
  `activeColorMode=SDR(0)`；其后约 3 秒的内核日志只有一轮 `IsSupportedVidPn` 与 `EnumVidPnCofuncModality`，没有
  `CommitVidPn`、`SetTimingsFromVidPn`，随后 `SetTargetGamma … type 2 … identity ramp`。系统重新套用配置得出的
  VidPn 与当前相同，因此不调驱动。
- 类型 9/15 的读数（`hdrSupported` 等）不经过源模式，这与上一条不矛盾：能力判定与打开之后的模式选择是两段
  （[高级颜色与 HDR 的判定](../../../external/dxgkrnl/advanced-color.md)）。

### 报哪一种、在什么条件下报

| 项 | 取值 | 理由 |
|---|---|---|
| 格式 | 31（`A2B10G10R10`），不报 35 | DXGI 的 `R10G10B10A2_UNORM` 在内核里就是 31，dwm 的 10 位主表面与扫描路径的 10 位 AFBC 表都按 31 |
| `HdrCaps` | 有效值恰为 1（缺省） | 与类型 16 的扩展位、链路能力位同一口径 |
| `SetTimings` | 非 0 | 走 `CommitVidPn` 时驱动收不到 `G2084_P2020`；此时上报 10 位源模式，系统也只会扫出没有 HDR 信令的 ST2084 画面 |
| 目标 | 报链路能力位 2（与 `UpdateMonitorLinkInfo` 同一份：按该目标 EDID 算，第一个口归固件时目标 0 不报） | 系统只在 HDR 能力为 1 的目标上打开 HDR；Linkr 没有 HDR 静态元数据块，源模式集不变 |
| 桌面窗口 | 该口的桌面窗口（`DeskWin[口]`）是 CLUSTER1、CLUSTER2 或 CLUSTER3 | 10 位 RGB 只能经 Cluster 的 AFBC 解码器扫，与"每帧翻页"的放行条件是同一个判定。桌面在 Esmart 窗口上时不上报，系统打开 HDR 后保持 SDR，桌面不会停在上一帧 |
| 模式的尺寸 | 宽高不为 0，宽不超过 4096、高不超过 4320 | Cluster 的 AFBC 写表核对源宽高用的上限；现有模式都在上限之内 |
| 行距、尺寸、`ColorBasis` | 与同一条 8 位源模式相同（31 也是每像素 32 位） | 扫描路径按每像素 32 位算行距 |

判定是纯函数 `RkgDispCalcHdrSourceModeFormat`（`driver/dispout_calc.c`），对每条模式判一次并给出原因码；枚举时由
`RkgDispVidpnHdrSourceCtx` 取该路径目标的 EDID 能力、开关与桌面窗口，`RkgDispAddSourceModes`
（`driver/dispout_vidpn.c`）按结果多加一份。条件、原因码与硬件依据的全表见
[HDR10 信令的设计](../hdr10-signaling/design.md)的"哪些源模式报 10 位格式"。推荐的功能 VidPn 仍只 pin 一条 8 位
源模式。

### 提交与扫描

- 提交时 `RkgDispCommitSourceModeValid` 按 `RkgDispCalcCommitSourceFormatOk` 判：21、22 恒收；31 只在上表的两个
  开关下收；其余不收。31 在开关不满足时被拒的那一行写出两个开关的取值。
- 收下的 31 在提交记录（`Src[].Mode.Format`）里记成 21（`RkgDispCalcCommitScanFormat`）。提交模式在扫描路径上只给
  几何与行距，像素格式取每帧的分配记录：dwm 的 10 位 AFBC 主表面按"每帧翻页"一节的表放行，Cluster 窗口按分配
  格式 31 配 10 位 AFBC 表；线性 31（含系统自建的 31 共享主表面）按 `10-bit linear cannot be scanned` 降级。记成 21
  之后翻页核对、蓝屏画面与绑定都沿用 8 位源模式已有的路径，不另加一套 31 的提交模式分支。
- 读不到分配记录的翻页按提交模式的 21 线性配窗口；这条路径上若扫的是 10 位缓冲，颜色不对（记录读不到本身已写一行原因）。

### 日志

- 枚举的每条路径行在另外上报 31 时写 `src added <n> mode(s) first <宽>x<高> (<m> size(s) also in fmt 31 for hdr,
  up to <宽>x<高>)`：`n` 条里每个尺寸有 8 位与 10 位两份，`m` 是 31 的条数，也就是尺寸数；`up to` 是其中最大的尺寸。
  开关不满足或目标不报 HDR 时没有括号这一段。
- 路径走 HDR 而有模式因桌面窗口或尺寸没有上报 31 时，另写一行 `W disp.vidpn: enum: path <s>-><t>: <n> source mode(s)
  not reported in fmt 31 for hdr, the first is <宽>x<高>: <原因> (desktop window <窗口号>, source size limit
  4096x4320; …)`，同一目标同一原因只写第一次。
- 读数 `desktop window 8`（ESMART2）或用户态 `afbc primary` 行的 `kernel hw flags` 不带 `0x8`（`AFBC_SCANOUT`）说明
  第一个口的桌面不在 Cluster 窗口上，源模式集里没有 31，系统打开 HDR 后留在 SDR（开发板实测：`desktop window 8`、
  `kernel hw flags 0x257` 时 `activeColorMode=SDR(0)`；桌面在 CLUSTER2、`0x25f` 时同一操作得到 `HDR(2)`）。桌面怎样到
  CLUSTER2 见下一节"桌面窗口的来源"。

## 桌面窗口的来源

第一个口的桌面记录（`DeskWin[0]`）在接管（启动 GPU 设备）时从 ESMART2 换到 CLUSTER2。前置：开关 `DeskCluster` bit0 为 1、
接管成功（`FwScanPa` 可用）、第一个口快照与其中 Cluster 和混合器项完整、CLUSTER2 的电源域开着。按接管时屏幕上有没有
桌面窗口的画面分两条路（`RkgDispCalcPort0DeskTakeoverHow`）：

| 接管时的状态 | 做法 | 函数 |
|---|---|---|
| VP2 在出帧，ESMART2 正在扫描固件帧缓冲 | 按同一地址与几何打开 CLUSTER2、关 ESMART2、对调层序，一笔 `CFG_DONE`，读回一致才改记录 | `RkgDispPort0DeskSwitchTo`、`RkgDispCalcPort0DeskFwdPlan` |
| VP2 不出帧（`DSP_CTRL` 带待机位；快照判 PHY0 没出像素时钟；或 PHY0 没读全、只发一次 `CFG_DONE` 等满 100 ms 不自清），或桌面窗口已为分页关掉（固件帧缓冲不能恒等映射） | 屏幕上没有桌面窗口的画面：关 CLUSTER2 与 ESMART2、把层序写成 CLUSTER2 桌面，改记录；不打开任何窗口 | `RkgDispPort0DeskToClusterClosed`、`RkgDispCalcPort0DeskClosedPlan` |

- 第二条路的理由：冷启动时固件常不让 PHY0 出像素时钟（快照行 `phy0 is not driving a pixel clock (pll_en 0 …)`，
  `dsp_ctrl` 不带待机位），端口 0 按不出帧处理，由系统的第一次提交按六步点亮。用户态驱动只在打开适配器时读一次硬件
  标志（见下文"dwm 何时读到标志"），而开发板日志里第一次读标志早于第一次提交的第 6 步约 0.2～0.4 秒（开发板实测）。
  记录若等到点亮时才换，dwm 读到的是没有 `0x8` 的值，主表面按线性建，打开 HDR 后留在 SDR。在接管时定下记录，硬件标志
  （`RkgDispCalcAfbcScanout`）与枚举的 10 位源模式从启动 GPU 设备起就按 Cluster 窗口报，不取决于提交与打开适配器的先后。
- 出帧与否的判定（`RkgDispCalcPort0TakeoverStandby`）：`DSP_CTRL` 带待机位，或快照的 PHY0 结论是 DARK、NOCLOCK，判不出帧；
  结论是 EXACT、RATE、FOREIGN 判出帧。结论是 UNREAD（PHY0 的 12 项没取全，不知道在不在出时钟）而 `DSP_CTRL` 不带待机位时，
  先只发一次 VP2 的 `CFG_DONE` 并等它自清（`RkgDispCalcPort0TakeoverProbe`，等待预算 100 ms）：自清说明 VP2 在取影子寄存器、
  在出帧，接管当场换窗、保留固件画面；等不到才判不出帧。直接按不出帧处理会在 PHY0 实际出时钟时不等提交就关掉
  ESMART2，固件画面黑到系统第一次翻页。这一步在驱动写 VP2 的任何影子寄存器之前，这一笔提交不带新值。判定依据写进
  `disp: port 0 takeover scan state:` 一行。
- 写组：CLUSTER2 的两个使能位与 ESMART2 的 `WIN_EN` 清 0，层序把 CLUSTER2 放到桌面槽并写桌面混合器
  （`RkgDispPort0OrderAppend`，与当场换窗同一份），一笔 `CFG_DONE`。ESMART2 必须在这一笔里关掉：此后关窗口与开窗口都只按
  记录动 CLUSTER2，层序又把 ESMART2 降成叠加平面的第二层，它若还开着，VP2 出帧之后会在桌面下面扫描固件帧缓冲。
- VP2 不出帧时提交位不会自清：写组只进影子寄存器、不等，直接改记录，影子值随六步点亮里的第一笔 `CFG_DONE` 生效，与停止
  设备时不出帧的反向换窗同一做法。VP2 在出帧（桌面窗口为分页关掉）时等提交位自清，确认才改记录；没确认时层序按 ESMART2
  写回，记录留在 ESMART2。
- 层序寄存器 `OVL_LAYER_SEL` 两个口共用，随 OVL_CTRL `[31:30]` 选定的那个 VP 的帧同步生效。VP2 出帧之前第二个口若要改
  层序，不等这一笔（`RkgDispVop2OvlApply` 按 `RkgDispPort0NotScanning` 把 VP2 从要等的 VP 里去掉，`RkgDispCalcOvlWaitVps`）：
  VP2 的提交位不会自清，等只会持 `Disp->Lock` 忙等满 50 ms。新层序以最后写入的值为底、已含这一笔，生效端口改为 VP1，随
  第二个口的帧同步一并生效，日志行写 `written over`，不写 W。VP2 在出帧时照旧等。第二个口只改槽 0～3，这一笔只改槽 4～7，
  开发板实测第二个口的桌面绑定不改层序。
- 点亮：六步的关窗口按记录取 CLUSTER2 的两个使能位，两位都是 0，不出帧时一笔不写；第 6 步关 CLUSTER2、见记录已是
  CLUSTER2，不再移动；之后翻页按新主表面把 CLUSTER2 的整张表与地址写进一笔 `CFG_DONE`。
- 缩放：接管时还不知道系统会提交的缩放。枚举、`IsSupportedVidPn` 与提交都按当时的记录取窗口类别
  （`RkgDispVidpnPathWinClass`），记录是 CLUSTER2 之后按 Cluster 类（倍率上限 4）报缩放支持位、核对与接受路径；Cluster
  做不了的缩放（例如 768×432 拉伸到 3840×2160，倍率 5）不报、提交被拒，不回落 ESMART2。这与接管时当场换窗成功的情形
  一致，规则只有一条：窗口类别跟记录走。
- 整组写回（`port 0 restore (commit-fail)`、`port 0 restore (retry)`、唤醒写回）把记录移回 ESMART2 之后，下一次换模式的
  第 6 步在桌面窗口关掉之后按同一判定、同一写组移回 CLUSTER2（`RkgDispModePort0Layer` 调 `RkgDispPort0DeskToClusterClosed`）。
  这时枚举已随记录按 Esmart 类（倍率上限 8）报过，第 6 步收到的窗口几何是第 0 步按 ESMART2 算的，移之前按 Cluster 类再核
  一次（`RkgDispCalcScaleGeomFits`：按这份几何的源宽高与目标矩形重算缩放计划，可行且与原计划逐字段相同才算通过），不通过
  时不移，桌面照这份计划留在 ESMART2（结果码 `SCALE`）。只核矩形就够：计划的数值只由源宽高与目标矩形决定，窗口类别只
  决定收不收。
- 第 6 步在 `CommitVidPn`、`SetTimingsFromVidPn` 与 `SetPowerState` 里走：WDDM 在这几个调用期间不调别的 DDI（同步级别
  二与三 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-second-level.md:10-23]），
  与每帧翻页互斥。接管在 StartDevice 里，此时系统不调显示 DDI。
- `DeskState[0]`（窗口上一次按哪种布局与格式打开）在只移记录时不改：这一笔没有按任何布局打开窗口；记录在 ESMART2 时它
  只会是线性 ARGB8888 或 0（未记录）。之后打开 CLUSTER2 的只有翻页的整张表，由它按送来的缓冲写 `DeskState`。当场换窗要改
  它，是因为那一步当场按线性或 AFBC 表打开了 CLUSTER2。
- 停止设备、交回固件与整组写回不变：桌面在 CLUSTER2 时先换回 ESMART2（端口 0 不出帧时只写影子寄存器），再按快照写回。
- 日志：
  - 接管只移记录：`I disp.vop2: port 0 desktop record moved to cluster2 (takeover): port 0 is not scanning (PortPowerOff …,
    Port0LeftOff …, Port0VpStandby …), <n> write(s) … written to shadow without waiting for cfg_done …`（为分页关掉窗口而 VP2
    在出帧时写 `… esmart2 and cluster2 are both closed, cfg_done confirmed …`），随后 `I disp: port 0 desktop window 6 at the
    takeover: vp2 is not scanning out, …`。写组逐笔写 `desktop to cluster2 (takeover): <名字> @<偏移>: …`。
  - 第 6 步移成：`I disp.vop2: port 0 desktop record moved to cluster2 (mode set): …`。
  - 前置不满足：`W disp.vop2: port 0 desktop stays on esmart2 (<takeover|mode set>): <原因> (DeskCluster …, firmware scan
    address …, snapshot valid … cluster items …, cluster2 power …, window <源宽>x<源高> -> rect <宽>x<高> on cluster: <缩放
    核对结论，接管时为 no geometry yet>); …`（开关没设时不写）；提交没确认时写 `W … desktop record stays on esmart2 (…):
    cfg_done not confirmed …`。同一结果码只在第一次写 W 行，之后只计数：次数是 0xE03 尾块正向换窗的 `FwdTries` 与
    `FwdOk` 之差，最近一次的结果码与原因名是 `LastResult` 与 `LastWhy`。

### dwm 何时读到标志

- 用户态驱动在打开适配器（`OpenAdapter`）时经适配器私有信息（`UMDRIVERPRIVATE`）读一次 `hw flags`，存进进程内的状态，
  dwm 主表面按它决定建 AFBC 还是线性。内核每次回答都按当时的 `DeskWin` 现算，不缓存。
- 本驱动没有通知用户态重读的机制：WDDM 没有"适配器私有信息变了"的回调，驱动里已有的系统回调只有连接态上报
  （`DxgkCbIndicateChildStatus`）与中断通知，都不让用户态驱动重读这份信息。dwm 只在再次打开适配器时读到新值，例如重启
  GPU 设备之后。
- 因此记录在接管时定下：之后第一次 `UMDRIVERPRIVATE` 回答（`qai: afbc scanout 1: …`）一定在接管之后，不论 dwm 何时打开
  适配器。整组写回之后到第 6 步移回之间打开适配器的进程读到没有 `0x8` 的值，按线性建主表面；线性主表面在 Cluster 窗口上
  正常扫描。
- 系统 pin 了 31 的源模式时，`is supported:` 行与 `enum:` 行里 pin 住的源尺寸后面多写 ` fmt 31`
  （`src 3840x2160 fmt 31`、`src pinned 3840x2160 fmt 31`）；pin 的是 8 位源模式时这两行不变。
- 系统 pin 了 31 时，提交行写 `commit: source <s> #<序号> <宽>x<高> stride <行距> fmt 21 (pinned fmt 31, the 10-bit hdr
  source mode; the scan path takes the pixel format from each allocation) …`；pin 的是 21、22 时提交行与改动前相同。

## 日志与计数

- 翻页降级按原因码计数，第一次写完整一行：源、原因、分类、提交模式与分配的宽高/行距/格式/布局、
  窗口、句柄、段集合、驻留段、属主进程（`RkgDispFlipApply`，`driver/dispout_flip.c`）。同一原因之后只计数。
  `window` 取 `DfWindow`，0 写 `none`，表示不是 Cluster 或未知。
- 第 3 版拒绝按（源，字段码）去重，第一次写源、平面序号、层号、窗口、字段与取值，行尾接原因串；
  一次调用跨源时同一次调用里的其它源另写归属行（`RkgDispMpoLogReject`、`RkgDispMpoRejectOthers`）。
- 新增两个降级计数 `downgrade_10bit_linear`、`downgrade_10bit_window`，不新增命令/读数入口；
  翻页降级与第 3 版拒绝都进内核日志，上板按日志判。

## 并发与加锁

三个判据都是纯函数：入参是值，输出是一份表或原因码，不访问硬件、不改驱动状态、不分配内存，
可在任意 IRQL 调用。翻页路径在 DIRQL 只读分配快照；第 3 版核对在 PASSIVE 读分配记录。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 10 位只在 Cluster 加 AFBC 上扫 | VOP2 的 AFBC 解码器只在 Cluster 窗口里；线性窗口没有 10 位格式的扫描路径 | 线性 31 也放行：窗口按 32 位配，扫出来错色或错行距 | `RkgDispCalcDirectFlipAlloc`、`RkgDispCalcMpoCheck3` |
| 提交模式 21、22 可以与分配格式 31 不同 | 10 位 AFBC 表的格式码按分配格式配，提交模式只决定几何与行距；系统 pin 31 源模式时提交记录也是 21（见"源模式"） | 要求提交模式也是 31：提交记录里不会出现 31，10 位主表面永远扫不上 | `RkgDispCalcDirectFlipAlloc`、`RkgDispCalcCommitScanFormat` |
| 翻页核对收本帧要写的口的窗口 | 复制模式下一个源接两个口，任一口不是 Cluster 就整笔降级，与布局切换计划同一口径 | 只按源号取一个口：另一个口的窗口类别不同时判错 | `RkgDispFlipApply` |
| 第 3 版核对按平面自己的窗口判类别 | `Mpo` = 0 时核对没有池，10 位 AFBC 桌面仍要能判；Cluster 的 4 倍与禁翻转也随窗口判，限制来自硬件窗口 | 只在池非空时判窗口：Mpo 0 下 10 位桌面被误拒，Cluster 窗口的倍率/翻转限制也会漏判 | `RkgDispCalcMpoCheck3` |
| AFBC 平面要求源矩形落在分配之内 | 写表按分配宽高算超块网格，裁剪起点用 `TRANSFORM_OFFSET` 表达 | 允许源矩形越出分配：头表地址与行距脱离原分配，画面错位 | `RkgDispCalcMpoCheck3`、`RkgDispCalcMpoClusterAfbcWrites` |
| HDR 能用的目标另报一份 31 的源模式，三个条件同时成立才报 | 系统打开 HDR 时用 HDR 主表面像素格式核对源模式，只有 21 时找不到 10 位源模式、保持 SDR | 源模式集只报 8 位：开发板实测打开 HDR 后没有提交，`activeColorMode` 停在 0 | `BmlPixelFormatMatchHdrPixelFormat`（[auto-color/platform.md](../auto-color/platform.md)）、[推断]、开发板实测 |
| 提交收 31 后按 21 记 | 提交模式在扫描路径上只给几何与行距，像素格式取分配记录；按 21 记时翻页、蓝屏画面与绑定不必另加分支 | 记 31 并在翻页核对里放行 31 的提交模式：读不到分配记录时窗口会按 31 线性配，而线性 31 扫不了 | `RkgDispCalcDirectFlipAlloc`、`RkgDispCalcCommitScanFormat` |

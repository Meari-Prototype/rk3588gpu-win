---
id: DSP-TOP-VIDPN
title: VidPn 与模式枚举
paths:
  - driver/dispout_vidpn.c
  - driver/dispout_calc.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_regs.h
---
# VidPn 与模式枚举

本模块应答系统对 VidPn 的查询与提交：拓扑校验、源模式集与目标模式集、监视器源模式集、缺省拓扑推荐，以及提交时的记账。三个显示源的路径按拓扑规则配对：源 0、1 与目标 0、1 可以任意配对，也可以复制到目标 2（DP）；源 2 只能连目标 2。目标 2 断开时它的模式集为空、含它的路径判不支持；复制里含目标 2 时两条路径的目标模式必须相同。两个 HDMI 口的模式表都按显示器的 EDID 建，每条模式按自己的时序、刷新率与各编码的位深报告。

## 职责

- 负责：`DxgkDdiIsSupportedVidPn` 的拓扑校验。检查路径字段、源与目标配对（源 0、1 可以接任意目标，源 2 只能连目标 2，见"拓扑校验"）、每个目标至多一条路径、复制路径的两条路径旋转相同；含目标 2 时两条目标模式也须相同。含目标 2 的路径在目标 2 断开时判不支持。
- 负责：`DxgkDdiEnumVidPnCofuncModality` 的源模式集与目标模式集，`DxgkDdiRecommendMonitorModes` 的监视器源模式集，`DxgkDdiRecommendFunctionalVidPn` 的缺省拓扑推荐。
- 负责：`DxgkDdiCommitVidPn` 的记账：每条路径的源模式、行距、格式、旋转与可见性，每个源接到的目标位图，每个目标由哪个源提供像素。新拓扑里没有的源按关源记并返回成功。
- 负责：`DxgkDdiSetVidPnSourceVisibility`、`DxgkDdiUpdateActiveVidPnPresentPath`、`DxgkDdiQueryVidPnHWCapability`、`DxgkDdiUpdateMonitorLinkInfo`。
- 负责：两个口的模式表。两张表都按同一条规则从 EDID 建（EDID 给出的模式 ∩ 锁相环有参数，同一像素时钟上限、宽高上限与去重规则），目标 0 另把固件模式排第一；报告给系统的每条目标模式与监视器源模式都带自己的完整时序。
- 负责：目标模式集的 `WireFormatAndPreference`。RGB 8 位恒报、10 位取[输出位深策略](../../color/deep-color/README.md)；YCbCr 4:4:4 的 8/10 位与 4:2:2 的 8/10/12 位按 EDID 的 YCbCr 位与链路上限报；开关 `SetTimings` 非 0 时，Y420CMDB 里的模式另加 4:2:0 的 8/10/12 位、Y420VDB 里只支持 4:2:0 的模式只报 4:2:0 的位；`Preference` 仍只标模式本身。开关 `WireFormat` 让系统一次只见到一种 YCbCr 编码（测试用，0 自动、1 只报 4:4:4、2 只报 4:2:2、3 只报 4:2:0）。规则与字段位置见[YCbCr 线路格式](../../hdr/wire-format/design.md)。
- 负责：目标 2 的模式集来源。目标 2（DP）报出来并且连接器报告接上之前，模式集为空（`RkgDispTargetModeTable` 返回 0 条并写一行原因）；接上之后按目标 2 的模式表走与两个 HDMI 目标相同的报告路径。目标 2 的模式表本身按链路带宽过滤，归[显示目标接入](../../../usbc-dp/output/target/README.md)（`DPA-OUT-TGT-MODE`）。
- 不负责：把选中的模式写到硬件（点亮第二个口、换模式、关输出），归[模式设置](../mode-set/README.md)（`DSP-TOP-MODE`）。
- 不负责：旋转与缩放的取值语义与平台规则，归[屏幕旋转](../rotation/README.md)（`DSP-TOP-ROT`）；本模块只调用共用的路径字段校验。
- 不负责：子设备关系、连接状态与描述符，归[子设备与连接状态](../child-devices/README.md)（`DSP-TOP-CHILD`）；EDID 的读取与解析归 [EDID 读取与解析](../../monitors/edid/README.md)。
- 不负责：复制模式的硬件进入与退出，归[复制模式](../../hdmi/clone-mode/README.md)；扫描地址与翻页归[翻页](../../scanout/flip/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 模式集的时序字段 | `DSP-TOP-VIDPN-SIG` | 给每条模式配完整时序：总尺寸、像素时钟、有理数刷新率（像素时钟 / 总列 × 总行）、行频、扫描顺序；DescribeAllocation 的刷新率 | `driver/dispout_vidpn.c` 的 `RkgDispGetSignal`、`RkgDispModeSignal`、`RkgDispModeSignalAt`、`RkgDispTargetReported`、`RkgDispCommitRefreshRate`；`driver/dispout_calc.c` 的 `RkgDispCalcSignalFromMode`、`RkgDispCalcRefreshSame`、`RkgDispCalcSignalSame` |
| 模式集的构建 | `DSP-TOP-VIDPN-TBL` | 按目标模式表建源模式集与目标模式集；只有第一条标 `preferred`；两条模式是否相同的共用比较 | `driver/dispout_vidpn.c` 的 `RkgDispTargetModeTable`、`RkgDispAddSourceModes`、`RkgDispAddTargetModes`；`driver/dispout_calc.c` 的 `RkgDispCalcModeSame`、`RkgDispCalcModeHz`（约 291 行） |
| 目标 1 的模式表 | `DSP-TOP-VIDPN-PORT1` | 从 EDID 建目标 1 的模式表；报告前按同宽高同刷新率去重；按系统 pin 的整组时序精确认模式；过滤、去重与认模式的纯函数目标 0 共用 | `driver/dispout_vidpn.c` 的 `RkgDispPortModeTable`；`driver/dispout_calc.c` 的 `RkgDispCalcPort1Modes`、`RkgDispCalcModeMatch`、`RkgDispCalcPort1ReportModes` |
| 目标 0 的模式表 | `DSP-TOP-VIDPN-PORT0` | 按与目标 1 相同的规则从 EDID 建目标 0 的模式表，固件模式在表里时排第一，取不到时退回接管模式 | `driver/dispout_vidpn.c` 的 `RkgDispPortModeTable`；`driver/dispout_child.c` 的 `RkgDispPort0EdidReadOnce`；`driver/dispout_calc.c` 的 `RkgDispCalcPort0Table`、`RkgDispCalcPort0TableSig`、`RkgDispCalcPort0FwMode`、`RkgDispCalcPort0KeepFw`（约 250 行） |
| 拓扑校验 | `DSP-TOP-VIDPN-TOP` | 校验路径字段、源与目标配对、目标唯一、缩放可行、已 pin 的目标模式在报告过的模式里、已 pin 的源模式可提交；判来源与目标的连接态；目标 2 断开时含它的路径不支持；复制的旋转逐对相同，复制里含目标 2 时两条目标模式相同 | `driver/dispout_vidpn.c` 的 `RkgDispVidpnPathFieldsValid`、`RkgDispPinnedSourceSize`、`RkgDispPinnedSourceValid`、`RkgDispVidpnPinnedTargetMode`、`RkgDispIsSupportedVidPn`、`RkgDispUpdateActiveVidPnPresentPath`、`RkgDispQueryVidPnHWCapability`、`RkgDispCommitTargetConnected`、`RkgDispCommitSourceModeValid`；`driver/dispout_calc.c` 的 `RkgDispCalcPathAllowed`、`RkgDispCalcTopologyValid`、`RkgDispCalcDpTargetState`、`RkgDispCalcCloneRotCheck`、`RkgDispCalcCloneDpModeSame` |
| 路径约束 | `DSP-TOP-VIDPN-PAIR` | 一对（源尺寸，目标尺寸）在路径缩放与窗口类别下是否可行；枚举、IsSupportedVidPn 与提交共用 | `driver/dispout_calc.c` 的 `RkgDispCalcScalingPinned`、`RkgDispCalcPathPairOk`、`RkgDispCalcPathSideFits`、`RkgDispCalcPathFilter`、`RkgDispCalcPathScale` |
| 模式枚举 | `DSP-TOP-VIDPN-ENUM` | 应答 CoFunctional 枚举：建源模式集与目标模式集，更新路径变换支持；应答监视器源模式集与链路信息 | `driver/dispout_vidpn.c` 的 `RkgDispEnumOnePathModality`、`RkgDispEnumVidPnCofuncModality`、`RkgDispRecommendMonitorModes`、`RkgDispUpdateMonitorLinkInfo` |
| 缺省拓扑推荐 | `DSP-TOP-VIDPN-REC` | 收到空 VidPn 时给出扩展桌面：源 0 → 目标 0 为主路径，源 1 → 目标 1 为次路径，各自 pin 自己的模式；目标 2（DP）接着时在两条之后加源 2 → 目标 2（TERTIARY） | `driver/dispout_vidpn.c` 的 `RkgDispRecommendFunctionalVidPn`、`RkgDispRecommendAddPath`、`RkgDispRecommendPinSourceMode`、`RkgDispRecommendPinTargetMode`；`driver/dispout_calc.c` 的 `RkgDispCalcRecommendPaths` |
| 提交记账 | `DSP-TOP-VIDPN-CMT` | 记录每条路径的源模式、目标位图、提供像素的源与可见性；新拓扑里没有的源按关源记；按位图重建每个目标的提供像素的源与复制源 | `driver/dispout_vidpn.c` 的 `RkgDispCommitVidPn`、`RkgDispCommitPlanSource`、`RkgDispCommitTargetActiveSize`；`driver/dispout_calc.c` 的 `RkgDispCalcCommitSource`、`RkgDispCalcMaskFeeds`、`RkgDispCalcPrimaryTarget` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_vidpn.c` | 全部 VidPn DDI、两个口的模式表、模式集的时序字段、提交记账 |
| `driver/dispout_calc.c` | 拓扑判定、模式表与去重、挑选、提交源处理、提供像素的源重建、目标模式的线路格式位（`RkgDispCalcWireFormat`）等纯函数 |
| `driver/dispout.h` | 各入口的原型与 `RKG_DISP` 中与本模块有关的直属字段（`Src[]`、`Tgt[]`） |
| `driver/dispout_state.h` | 源与目标记录的类型（`RKG_DISP_SOURCE`、`RKG_DISP_TARGET`）与 `RKG_DISP` 各子结构里与本模块有关的字段；只经 `driver/dispout.h` 包含 |
| `driver/dispout_regs.h` | 模式表与提交记录用的常量与结构 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：拓扑校验、模式表、时序字段、枚举、推荐与提交记账的做法，以及设计选择。
- [testing.md](testing.md)：单元测试、开发板测试与验证记录。

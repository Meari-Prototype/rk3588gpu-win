---
id: DSP-HDMI-VP
title: 视频端口与图层
paths:
  - driver/dispout_vop2.c
  - driver/dispout_calc.c
  - driver/dispout_regs.h
  - driver/dispout_edid.h
  - driver/rk3588gpu.h
---
# 视频端口与图层

第二个口的画面由 VOP2 的视频端口 VP1 扫出：本模块按模式计算这一路的时序、写时序寄存器、让端口进出待机与提交生效，并把扫描缓冲绑到本口的桌面图层窗口。桌面窗口默认是 ESMART0；开关 `DeskCluster` 的 bit1 = 1 时换成 CLUSTER1（写法见 [Cluster 窗口与 AFBC](../../mpo/cluster-afbc/README.md)）。第一个口用同一套代码按端口取自己的寄存器（VP2 与 ESMART2）。按机制分成五个微模块。

## 职责

- 负责：按 EDID 模式计算时序、背景延迟、pre-scan 与后处理区，产出"寄存器偏移 + 整字"的写表。见 [design.md › DSP-HDMI-VP-TIME](design.md#DSP-HDMI-VP-TIME%20时序与提交)。
- 负责：写影子寄存器、发本口 `CFG_DONE` 并等提交位自清；让端口进出待机，需要回执时等 `DSP_HOLD_VALID`。见 [design.md › DSP-HDMI-VP-TIME](design.md#DSP-HDMI-VP-TIME%20时序与提交)。
- 负责：第二个口的点亮与撤回序列。点亮按 CRU、接口位、VP、提交的顺序写；撤回按相反顺序写回进入前值。见 [design.md › DSP-HDMI-VP-LIT](design.md#DSP-HDMI-VP-LIT%20点亮与撤回)。
- 负责：按（窗口, 端口）计算绑定计划：槽区间、port mux、归属字段、共享寄存器的整字与窗口的几何。见 [design.md › DSP-HDMI-VP-PLAN](design.md#DSP-HDMI-VP-PLAN%20图层绑定计划)。
- 负责：按计划写窗口寄存器组、共享寄存器与 `BG_MIX_CTRL`，提交并读回；撤回时只关窗口。见 [design.md › DSP-HDMI-VP-BIND](design.md#DSP-HDMI-VP-BIND%20图层绑定执行)。
- 负责：目标 2（DP）报出来时的混合槽划分：VP0 槽 0、VP1 槽 1～3、VP2 槽 4～7，在显示上下文建立时写一次。见 [design.md](design.md) 的混合槽划分一节。
- 负责：换基址与读回扫描地址；按每口"当前桌面窗口"的记录取 MST 偏移。见 [design.md › DSP-HDMI-VP-BASE](design.md#DSP-HDMI-VP-BASE%20换基址与桌面窗口)。
- 不负责：HDMI 控制器的配置与 AVI 信息帧，归 [HDMI 控制器](../controller/README.md)（`DSP-HDMI-CTRL`）。
- 不负责：PHY 的初始化与锁相环参数，归 [HDMI PHY 与锁相环](../phy-pll/README.md)（`DSP-HDMI-PHY`）。
- 不负责：哪些模式该报、模式从哪来。模式表在 [VidPn 与模式枚举](../../topology/vidpn/README.md)（`DSP-TOP-VIDPN`）；本模块按调用方给的模式计算时序。
- 不负责：扫描缓冲的分配、挑选与释放前的等待，归显存管理 › 可扫描内存段与内核侧呈现。
- 不负责：第一个口的桌面图层。端口 0 的绑定请求转给[扫描输出与光标](../../scanout/cursor/README.md)（`DSP-SCAN-CURS`），第一个口只把 ESMART3 作硬件光标；桌面图层写窗口只服务端口 1。
- 不负责：第一个口要不要换模式。改写第一个口的时序由[第一个口的模式切换](../port0-mode-switch/README.md)（`DSP-HDMI-P0SW`）决定，本模块只按端口计算时序与写寄存器。
- 不负责：什么时候点亮第二个口、失败怎么回落，归[模式设置](../../topology/mode-set/README.md)（`DSP-TOP-MODE`）。
- 不负责：第一个口关掉的图层由翻页重新打开，归[第一个口的模式切换](../port0-mode-switch/README.md)与[翻页](../../scanout/flip/README.md)。本模块只提供按端口取寄存器的写点。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 时序与提交 | `DSP-HDMI-VP-TIME` | 按模式计算四个时序寄存器、背景延迟、pre-scan、后处理区与 `LINE_FLAG`；提交、轮询与待机 | `driver/dispout_calc.c` 的 `RkgDispCalcVpTiming`、`RkgDispCalcBgOvlDly`、`RkgDispCalcBgDly`、`RkgDispCalcPreScanHtiming`、`RkgDispCalcPostRegion`、`RkgDispCalcLineFlag`；`driver/dispout_vop2.c` 的 `RkgDispVpPollCfgDone`、`RkgDispVpStandby` |
| 点亮与撤回 | `DSP-HDMI-VP-LIT` | 第二个口的点亮序列与逆序撤回；映射 CRU 与两个 GRF 页、按掩码写共享寄存器 | `driver/dispout_mode_k.h` 的内联 `RkgDispVpLit`；`driver/dispout_vop2.c` 的 `RkgDispVpMapPage`、`RkgDispVpUnmapPage`、`RkgDispVpHiWordWrite`、`RkgDispVpReadPortMux`、`RkgDispVpLightUp`、`RkgDispVpRestore` |
| 图层绑定计划 | `DSP-HDMI-VP-PLAN` | 窗口参数查表、槽区间与 port mux、归属字段、几何与窗口写表、`BG_MIX_CTRL` 的整字 | `driver/dispout_calc.c` 的 `RkgDispCalcLayerWindow`、`RkgDispCalcLayerPortMux`、`RkgDispCalcLayerSlotRange`、`RkgDispCalcLayerFindSlot`、`RkgDispCalcLayerOwner`、`RkgDispCalcLayerNextPort`、`RkgDispCalcLayerPlan`、`RkgDispCalcLayerGeom`、`RkgDispCalcLayerWindowWrites`、`RkgDispCalcLayerBgMix`、`RkgDispCalcBindWindow` |
| 图层绑定执行 | `DSP-HDMI-VP-BIND` | 绑定的前置核对、按计划写窗口与共享寄存器、提交与读回；撤回时只关窗口 | `driver/dispout_vop2.c` 的 `RkgDispVop2WinIsCluster`、`RkgDispVop2WinWrite`、`RkgDispLayerBindGeom`、`RkgDispLayerBindCommon`、`RkgDispLayerUnbind` |
| 换基址与桌面窗口 | `DSP-HDMI-VP-BASE` | 每口当前桌面窗口的记录与 MST 偏移、换基址的写表与读回 | `driver/dispout_vop2.c` 的 `RkgDispVop2DeskWin`、`RkgDispIssueBaseLayout`、`RkgDispIssueDeskTable`、`RkgDispReadBase`、`RkgDispSwitchScanBase`；`driver/dispout_calc.c` 的 `RkgDispCalcDeskMstOff`、`RkgDispCalcBaseWriteTable`、`RkgDispCalcBaseRead` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_vop2.c` | 换基址的硬件层（唯一写点）、`CFG_DONE` 轮询、进待机、点亮与撤回序列、图层绑定与撤回、`DSP_IF_EN` 的读改写 |
| `driver/dispout_calc.c` | 时序、背景延迟与 pre-scan、后处理区、图层绑定的槽与归属字段、几何、窗口写表与 MST 偏移的纯函数 |
| `driver/dispout_regs.h` | VP 块基址、`DSP_CTRL` 的 standby 位与提交值、端口描述表、点亮用的共享寄存器字段与写入值、八个窗口的参数表与窗口写入值 |
| `driver/dispout_edid.h` | 时序的输入结构 `RKG_DISP_EDID_MODE` |

纯函数文件不包含 `rk3588gpu.h` 与 `ntddk.h`，因此时序能在电脑上单测：`driver/dispout_calc.c` 只依赖 `dispout_regs.h` 与 `dispout_edid.h`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[显示器管理](../../monitors/README.md)（`DSP-MON`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 五个微模块的触发条件、流程、并发规则、依赖与设计选择 |
| [platform.md](platform.md) | 寄存器偏移与字段、八个窗口的参数表、每 VP 的常量、开发板实测值 |
| [testing.md](testing.md) | 主机单测的组名、覆盖范围与命令 |

## 术语

| 术语 | 定义 |
|---|---|
| VP | 视频端口。时序、待机与提交位按 VP 分组 |
| ESMART | VOP2 的图层窗口类型。每个口一个，本口的扫描缓冲绑在它的 `REGION0` |
| 窗口 | VOP2 的八个图层窗口之一（CLUSTER0～3、ESMART0～3），按编号寻址。参数表见 [platform.md](platform.md) |
| MST | `REGION0_YRGB_MST`，图层的扫描起始物理地址 |
| `CFG_DONE` | 提交寄存器。写本口的端口位后，影子寄存器在该位被取走时生效 |
| 影子寄存器 | 写入后不立即生效的寄存器。要等本口的提交位被取走才更新 |
| `bg_dly` | 背景相对图层延迟几个像素，写在 `BG_MIX_CTRL` 的 `[31:24]` |
| pre-scan | 有效区之前先送出的行时序，写在 `PRE_SCAN_HTIMING` |
| port mux | 混合器把某个混合槽分给哪个 VP。`OVL_PORT_SEL` 里每个 VP 占 4 位 |
| 混合槽 | `OVL_LAYER_SEL` 里每 4 位一个槽，一个槽放一个窗口。槽号小的在下 |
| 归属字段 | `OVL_PORT_SEL` 里每个窗口 2 位，记这个窗口归哪个 VP |

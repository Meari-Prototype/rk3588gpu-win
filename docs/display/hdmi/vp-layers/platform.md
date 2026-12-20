# 视频端口与图层：硬件与系统行为

本文件记视频端口与图层用到的寄存器、共享页、每 VP 的常量与开发板实测值。

## 寄存器

VP 块的基址等于 `0xC00` 加 VP 号乘 `0x100`（VP1 在 `0xD00`，VP2 在 `0xE00`）。

- 块内各寄存器的偏移与字段布局见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#寄存器与提交值)与同一文件的"视频端口时序与 `DSP_CTRL`"一节。
- 五个 VP 块内偏移（`PRE_SCAN_HTIMING` `0x30`、`HTOTAL` `0x48`、`HACT` `0x4C`、`VTOTAL` `0x50`、`VACT` `0x54`）只在 `driver/dispout_regs.h` 一处，写成 `RKG_DISP_VOP2_VP_*(VP 号)`；`dispout_vop2.c` 与 `dispout_calc.c` 都从这里取，不各写一份。
- 提交位等于 `1 << VP 号`，提交值见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#寄存器与提交值)。

## 共享寄存器与 CRU 页

点亮序列要写三个不属 VOP2 主窗的页：`CRU`（`0xFD7C0000`）、`VOP_GRF`（`0xFD5A4000`）与本口的 `VO` GRF（端口描述表给，第二个口是 `0xFD5A8000`）。三页都是单页，长 `0x1000`。映射与解映射共用 `RKG_DISP_GRF_WIN_LEN`，`CRU` 不另设页长常量，页用完即解。

每个寄存器里 hdmi1 占哪几位、写什么值，记在[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#共享寄存器里的%20hdmi1%20字段)。本模块只用这几位：`CLKSEL_CON112` 的 `[10:9]`、`VOP_CON2` 的 bit4、`VO1_CON0` 的 `[8:7]`、`DSP_IF_EN` 的 bit5 与 `[19:18]`、`DSP_IF_CTRL` 的 `[23:20]`；`OVL_PORT_SEL` 只写混合槽划分用的四个 port mux 与 CLUSTER0 的归属（`RkgDispVpSlotsSplitApply`），图层绑定另按掩码写本口与本窗口的字段。

## 每个 VP 的常量

| 项目 | 值 | 说明 |
|---|---|---|
| 混合槽总数 | 7 | 只影响 `bg_ovl_dly` 的算式 |
| VP1 的 `pre_scan_max_dly` | 54 | 无 HDR 取 sdr2sdr |
| 第二个口的 port mux | 3 | 开发板实测 `OVL_PORT_SEL` = `0xA5A47738`，`[7:4]` 是 VP1 的 port mux。目标 2 报出来时另写两个口：VP0 的 `[3:0]` 为 0、VP2 的 `[11:8]` 与 VP3 的 `[15:12]` 为 7 |
| `CLK_CTRL` 的写入值 | `2` | core 分频 2、out 分频 0；297 MHz 及以下不变 |
| `DSP_CTRL` 的置位与清零 | 置 `0x8000000F`、清 `0x000300A0` | 配置期间 standby 与 `OUT_MODE` = `0xF`，同时清两个 dither 位；场极性、P2I 与隔行三位在逐行时清，隔行时置 1（`0xE0`） |
| 后处理 1:1 | 有效区两字同值、`0x10001000`、`0` | 缩放因子 4096 与 4096，缩放模式 0 |
| `LINE_FLAG` 的比较值 | `[12:0]` | 写场有效结束行，高位保留；逐行 1080p60 为 `0x461` = 1121，隔行 1080i60 取第二场为 1123 |
| 时序写表的容量 | 7 | 逐行 5 笔（四个时序寄存器加 `PRE_SCAN_HTIMING`），隔行 7 笔（加 `VS_ST_END_F1` 与 `VACT_ST_END_F1`）；装不下时算式返回 0、一个字都不写 |
| 背景延迟与 pre-scan 的算式 | 见[外部组件文档](../../../external/vop2-hdmi/README.md#背景延迟与混合槽) | `bg_ovl_dly`、`bg_dly`、`pre_scan_htiming` |

- VP2 的 `pre_scan_max_dly` 未查到。第二个口是唯一改写时序的口，第一个口只沿用固件设的时序。
- port mux 在点亮序列里从 `OVL_PORT_SEL` 现读（`RkgDispVpReadPortMux`），点亮序列只读、一个位都不写；算式侧只收结果。写它的是两处：图层绑定按掩码写本口与本窗口的字段，混合槽划分（`RkgDispVpSlotsSplitApply`）在显示上下文建立时写四个 port mux 与 CLUSTER0 的归属。

## 图层窗口与共享寄存器

八个窗口的编号、`WinOffset`、`LayerSelWinID`、`WinSelPortOffset` 与各口的分配见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#窗口、编号与各口的分配)。本模块把这张表按原样放进 `driver/dispout_regs.h`，按编号查（编号 4、5 在 RK3588 上没有窗口）。

| 项目 | 值 |
|---|---|
| 窗口块内的寄存器偏移 | `CTRL0` `0x00`、`CTRL1` `0x04`、`AXI_CTRL` `0x08`、`REGION0_CTRL` `0x10`、`YRGB_MST` `0x14`、`VIR` `0x1C`、`ACT_INFO` `0x20`、`DSP_INFO` `0x24`、`DSP_ST` `0x28`、`SCL_CTRL` `0x30`、`SCL_FACTOR` `0x34` |
| 绑定的几何与格式 | 宽、高按 EDID 模式取，行距取要扫描的缓冲的行距（系统给主表面分配的行距 = 宽 × 4 按 256 字节向上取整）；ARGB8888。1080p60 的参照值：1920×1080、行距 7680、`VIR` = 1920、`ACT_INFO` = `DSP_INFO` = `0x0437077F`；2560×1440@60 为 `VIR` 2560、`ACT/DSP` `0x059F09FF`；720×480@60 的行距是 3072、`VIR` = 768（开发板实测分配行距 3072，宽 × 4 是 2880） |
| `VIR` 的取值范围 | `[15:0]` 是行距的 32 位字数，行距最大 `0xFFFF` × 4 = 262 140 字节；行距要是 4 的倍数。换基址补写 VIR 时整字写，`[31:16]` 写 0（与绑定写表相同） |
| 一个 Esmart 窗口绑一次的笔数 | 11，顺序照 EDK2 的 `Vop2SetSmartWin` |
| 混合槽 | `OVL_LAYER_SEL`（`0x604`）每 4 位一个槽，值等于窗口的 `LayerSelWinID` |
| 槽号的范围 | 0～7 共八个。开发板实测 `OVL_LAYER_SEL` = `0x76543210`，VP2 的 mux 是 7、槽 4～7 都在用 |
| port mux 与归属字段 | `OVL_PORT_SEL`（`0x608`）的 `[3:0]`/`[7:4]`/`[11:8]` 是 VP0/VP1/VP2 的 mux；`[31:16]` 每窗口 2 位归属，字段 = bit `16 + 2 × WinSelPortOffset` |
| 第二个口的读值 | `OVL_PORT_SEL` = `0xA5A47738`（VP0 mux 8、VP1 mux 3、VP2 mux 7，ESMART0 归属 1）；`OVL_LAYER_SEL` = `0x76543210`（ESMART0 在槽 2）。开发板实测 |
| 目标 2 报出来时的划分 | 两个寄存器改成 VP0 槽 0、VP1 槽 1～3、VP2 槽 4～7：`OVL_PORT_SEL` 从 `0xA5A47738` 写成 `0xA5A47730`（port mux 0、3、7、7），`OVL_LAYER_SEL` 不变（CLUSTER0 已在槽 0）。值由 `RkgDispCalcMpoSlotSplit` 计算 |

## 桌面窗口与 MST 偏移

翻页的写点与中断读回按每口"当前桌面窗口"的记录取 MST 偏移（`driver/dispout_calc.c` 的 `RkgDispCalcDeskMstOff`），换算表见 [design.md › DSP-HDMI-VP-BASE](design.md#DSP-HDMI-VP-BASE%20换基址与桌面窗口)。

- 记录在显示上下文建立时按 `DeskCluster` 定值（位定义见[注册表参数的参考](../../../kmd/diagnostics/registry/reference.md)），只在端口没出图的上下文里改。开关为 0 时记录就是缺省桌面，换算结果与端口表常量逐项相同。
- 端口 0（VP2）只受理光标窗口 ESMART3（转给[扫描输出与光标](../../scanout/cursor/README.md)），其它窗口一律拒绝：第一个口多一层要改它自己的 port mux 与合成时序。
- 绑定前端口要先点亮：第二个口没点亮时写窗口是往一个没有时序的口写图层，入口拒绝。
- `BG_MIX_CTRL` 的 `[31:24]` 是 `bg_dly`，其余位属别的功能；绑定只读改写这一组。
- 混合槽总数 7 只用于 `bg_ovl_dly` 的算式，不是槽数：算式的出处见[外部组件文档](../../../external/vop2-hdmi/README.md#背景延迟与混合槽)。

## 同步极性

`VO1_CON0` 的 `[8:7]` 是 hdmi1 的同步极性，写 0 对应 1080p60 的行场双正；位序与负极性未上板核对 [推断]。这条寄存器事实记在[外部组件文档](../../../external/vop2-hdmi/README.md#同步极性)。

点亮时这两个位由时序算式给：`RkgDispCalcVpTiming` 按模式的 `HSyncPositive`/`VSyncPositive` 返回一个极性值，点亮序列把它写进 `VO1_CON0` 的 `[8:7]`。

## 开发板实测值

| 项目 | 值 |
|---|---|
| VP2 时序读回（1080p60） | `0x0898002C`、`0x00C00840`、`0x04650005`、`0x00290461` |
| VP2 `DSP_CTRL` 读回 | `0x0000000F`（待机 0、非隔行、`OUT_MODE` = 0xF） |

- 第一个口固件设的就是 1080p60，因此按模式计算得到的四个字与读回逐字相同。
- `OUT_MODE` 读回 `0xF` 表示逐行 RGB888 输出，`standby` 为 0 表示端口在出图。

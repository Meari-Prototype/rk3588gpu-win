# 模式设置的设计

- 文档号：`DSP-TOP-MODE`。

本文件写第二个口的上电前提核对、点亮、换模式、关输出与图层绑定的顺序与判据。

## 概述

第二个口有三个入口：`RkgDispPort1Connect` 接上（只读 EDID），`RkgDispPort1SetMode` 点亮与换模式，`RkgDispPort1Off` 关输出。三个入口都在 PASSIVE 进入后持 `Disp->Lock`，硬件序列不能交错。

点亮前先调 `RkgDispPort1Preflight` 只读核对上电前提；点亮与换模式之前再调一次，不满足就不写寄存器。接上只读 EDID 进 `Tgt[1]`、记连接态，不点亮；点亮与换模式都由提交按系统选中的模式做同一个硬件序列。换模式先解绑 ESMART0，新扫描地址属于最新一次提交后由 `RkgDispPort1Bind` 重新绑定。

## DSP-TOP-MODE-PRE 上电前提的只读核对

### 触发条件

`RkgDispStart` 调一次，不管 `Hdmi1Port`。点亮、换模式与关输出之前再调一次。

### 流程

1. 映射 CRU 第 0 页，读 `GATE_CON59`、`GATE_CON61`、`GATE_CON72`、`GATE_CON73` 四个门寄存器，读完解映射。
2. 读 PMU1 的 `+0x150` 与 `+0x290`（`PD_VO1` 的请求位与完成位）。
3. 映射 PMU1CRU，读 `GATE_CON5`（`PCLK_GPIO0`）与 `SOFTRST_CON03`、`SOFTRST_CON04`（PHY1 的三个复位），读完解映射。
4. 读 SYS_GRF 的 `SOC_STATUS1`（HPD）与 VOP_GRF 的 `VOP_CON2`。
5. 读 VOP2 主窗里已有的映射：`DSP_IF_EN`、`DSP_IF_CTRL`、`SYS_STATUS0`。
6. 逐项判满足，写一行 `disp.mode: port 1 preflight:`，返回“全部满足”或“缺哪几项”。

### 判据

| 项 | 满足条件 |
|---|---|
| `pd_vo1` | `+0x150` bit3 = 0 且 `+0x290` bit18 = 1 |
| `clk_vo1` | `GATE_CON59` bit2/4/9 = 0 |
| `clk_hdmitx1` | `GATE_CON61` bit2 = 0 且 bit7 = 0 |
| `clk_hdmihdp1` | `GATE_CON73` bit13 = 0 |
| `clk_hdptx1` | `GATE_CON72` bit6 = 0 |
| `clk_vo1grf` | `GATE_CON59` bit12 = 0 |
| `clk_gpio0` | `GATE_CON5` bit5 = 0 |
| `phy1_rst` | PMU1CRU 读到了（只记现值） |
| `hpd` | `SOC_STATUS1` bit24 = 1 |
| `hdmi1_free` | `DSP_IF_EN` bit5 = 0；换模式忽略本项（本口已点亮，bit5 为 1） |
| `esmart_pd` | `SYS_STATUS0` bit15 = 0 |

- 每一项的判据都先看这一页读到了没有：映射失败时全 0，不能当成读到 0 就是门开，按不满足记。
- 时钟门与 GPIO0 门按 GFLAGS 语义判（bit = 0 是开）；寄存器事实见 [platform.md](platform.md)。
- `phy1_rst` 只记现值、读到就判满足：点亮序列开始时先把三个复位全部置位再按序放开，任何进入状态都可接受。
- 返回值 `TRUE` 表示全部满足；`FALSE` 时日志结尾列出缺哪几项。

### 并发与加锁

- IRQL：PASSIVE。
- 持有的锁：不持锁；只读寄存器，每页读完立即解映射。

## DSP-TOP-MODE-LIT 点亮与关输出

### 触发条件

`RkgDispStart` 在 `PortMask` 含端口 1 且前提核对满足时调 `RkgDispPort1Connect`；热插拔线程在稳定态 0 到 1 时调同一个入口。它只读 EDID、记连接态（[热插拔 › 接上只读 EDID](../../monitors/hotplug/design.md#接上只读%20EDID)）。点亮由 Commit 经 `RkgDispPort1SetMode` 按选中的模式做：口没在出图时，下面的序列就是点亮。`RkgDispPort1Off` 由热插拔线程、失败收口与 `RkgDispDestroy` 调。

### 流程

1. 前提核对；不满足时一笔都不写。
2. 模式取提交选中的模式；这一次失败时依次换回提交前的模式、1080p60（见 [DSP-TOP-MODE-SW](#DSP-TOP-MODE-SW%20换模式与失败回退)）。
3. 取位深：开关 `DeepColor` 非 0 且缓存没有有效 EDID 时先按 8 位缺省；其余按策略取并写一行结论。一次性准备：GRF 复用（`VO1_CON6`/`CON9`、`SYS_GRF SOC_CON7`）与 TX_ON（`GPIO0_PB7`）输出高。
4. PHY1 锁相环：三个复位置位，按这个模式与位深的码率写锁相环，放复位，等 `PHY_CLK_RDY`。
5. VP1 时序：CRU 像素时钟源、hdmi1 接口位、VP1 时序、后处理、背景黑、清 standby。这一步之后控制器的三路内部时钟全开，DDC 可读。
6. 第 3 步按 8 位缺省配的（开关非 0、缓存无效）：读一次 EDID 进 `Tgt[1]`，按策略定一次位深并写结论行；位深变了把 PHY1 锁相环按新码率重锁一次。读失败按 8 位点亮，结论行写 `edid read failed`，不重试。
7. HDMI 控制器配置：AVI 参数在这里按第 6 步之后的 EDID 缓存算（VIC、Q 与 HDMI 2.0 判定）；GRF 的位深字段按定下的位深写。CMU 守卫等不到三路时钟时判失败。
8. 扰码与显示器 SCDC（按链路计划），PHY1 lane，清 avmute，音频包与 DRM 信息帧。

- 点亮时不绑图层，背景写黑；桌面由下一次 Commit 绑定的 ESMART0 图层覆盖。
- 第 4～8 步是两个口共用的点亮序列 `RkgDispModeProgram`（第一个口的换模式同样经它，见 [第一个口的模式切换 › 换模式](../../hdmi/port0-mode-switch/design.md)）。
- 点亮失败按已完成的步骤反序撤回（纯函数 `RkgDispCalcModeUndo`）：VP 已点亮之后任何一步失败都撤回 VP，再置 PHY1 复位，本次做过一次性准备时再恢复 TX_ON。
- 接上时 EDID 读失败只记日志，连接照记；目标 1 的模式表回落到 1080p60。序列内的读失败按 8 位点亮，不重试。

关输出的顺序与点亮相反：关图层，撤回 VP1（等待机回执），PHY1 复位，恢复 TX_ON；最后 `Tgt[1].Connected` = 0。

- 可重复调：没点亮、没绑图层、没改过 TX_ON 时每一步都是空操作。
- 停止与移除设备时由 `RkgDispDestroy` 在停热插拔线程之后调本入口（`WaitHold = TRUE`），之后才交还第一个口、解映射、放上下文。

### 并发与加锁

- IRQL：PASSIVE。
- 持有的锁：进入后持 `Disp->Lock`，点亮、换模式、关输出与 Commit、HPD 串行。
- EDID 读取：开关为 0 时在锁外读；开关非 0 且缓存无效时在序列内读，序列本就持锁，KMUTEX 可重入。

## DSP-TOP-MODE-SW 换模式与失败回退

### 触发条件

`CommitVidPn` 比较目标 1 选中的模式与 `RKG_DISP.Port1.Port1Applied`，不同才调 `RkgDispPort1SetMode`。

### 流程

| 步 | 动作 |
|---|---|
| 校验 | `RkgDispModeUsable`（两个口同一个入口）：按这一次的编码与位深（与点亮序列同一份）查锁相环参数、VP 时序与链路判定（像素时钟上限取 `HdmiMaxPixelKhz`、PHY 的 600 MHz 与显示器 EDID 的链路上限）；不通过时一笔硬件都不写 |
| 1 | 关 ESMART0 图层，撤回 VP1（等待机回执 `DSP_HOLD_VALID`） |
| 2 | PHY1：三个复位置位，按新码率写锁相环，等锁定 |
| 3 | VP1：时序、后处理 1:1、`bg_dly`、`pre_scan`、`LINE_FLAG`、极性按新模式计算 |
| 4 | HDMI 控制器：AVI 的 VIC 按规则的纯函数从模式的 VIC 计算（见 [AVI 的 VIC 规则](#AVI%20的%20VIC%20规则)），多数模式写模式自己的 VIC |
| 5 | 扰码与显示器 SCDC，PHY1 lane，清 avmute，音频包与 DRM 信息帧 |

- 先关图层再撤回：VOP2 可能还在读旧缓冲，图层与 VP 都要停。
- 任一硬件步失败：按相反顺序撤回，先换回提交前的模式（Commit 传入的 `Port1Applied`）；换回也失败时按 1080p60 重做一次；仍失败关输出、`Tgt[1].Connected` = 0，并登记一次待报断开。入口在提交的调用栈里，不同步上报；断开由恢复的拔掉一支或热插拔线程在 DDI 之外上报，见下面“提交失败之后的恢复”第 7 条。
- 几次尝试由 `RkgDispPort1TryLocked` 在锁内依次做（显示器唤醒用同一个函数，见 [显示器电源](../../monitors/monitor-power/design.md)），先后由纯函数 `RkgDispCalcPort1NextTry` 定：请求的模式 → 提交前的模式 → 1080p60。提交前第二个口没有自己的输出（`Port1AppliedValid` = 0）或提交前的模式与请求的模式是同一条时序时，跳过换回；提交前的模式就是 1080p60 时，换回不成功就不再重做 1080p60。
- 失败行写出哪一次（请求的模式、换回提交前的模式、1080p60）的哪个模式（宽高、像素时钟、VIC）在哪一步失败，以及下一次试哪一条；那一步的寄存器取值由 PHY、VP、控制器各自在上一行写出。
- 生效模式是点亮了的那一次的模式，都失败记全 0。入口在锁内把它写进 `Port1Applied` 并置 `Port1AppliedValid`，`Applied` 给同一个值。
- 返回 `TRUE` 只表示请求的模式生效。`FALSE` 时 `*Why` 是请求模式失败的那一步，`*Result` 由 `RkgDispCalcPort1TryResult` 给：换回了提交前的模式是 `RKG_DISP_MODESET_BACK`，停在 1080p60 或已关输出是 `_LOST`。
- 校验失败与前提核对失败不动硬件：输出留在当前模式，返回 `FALSE`、`*Result` = `RKG_DISP_MODESET_REFUSED` 并写原因。
- 测试开关 `DispTestCommitFail` 的 bit1 置位时，请求的模式在第 5 步（PHY1 lane）按失败处理，走与 lane 真失败同一条撤回路径；换回提交前的模式与 1080p60 那两次不受影响。开关的读法见 [DSP-TOP-MODE-CMT](#DSP-TOP-MODE-CMT%20提交时的硬件动作与图层绑定)。

### 挑选中详细时序时点亮同一时序的 CTA 项

Commit 要点亮的是系统 pin 的那一条（在目标 1 报告给系统的模式表里按整组时序精确对上，`RkgDispCalcModeMatch`）：同一条时序可能由显示器的首选详细时序（DTD，没有 VIC）与 CTA 视频数据块的 VIC 项各来一份，DTD 常排在前。点亮 DTD 时 AVI 没有格式号可写，显示器也收不到与它声明一致的模式号。因此 Commit 在锁内再用纯函数 `RkgDispCalcModeCtaTwin` 找同一条时序的 CTA 项：挑中的项自带 CTA VIC 时用它自己；否则在九项时序（像素时钟、有效宽高、前后沿与总数）相同、两个同步极性可以不同的项里找第一条带 CTA VIC 的。找到就点亮那一项，写一行（同一时序只在挑中详细时序时有）：

```
I disp.mode: port 1 commit: 3840x2160 at 594000000/9900000 hz: entry 0 is an edid detailed timing (vic 0); lighting entry 1 with the same timing and cta vic 97 (sync +/+)
```

对比模式有没有变用 `RkgDispCalcModeSame`（五项时序，不含极性），换成 CTA 项不会多换一次模式。开发板实测：Pixio 的首选 4K60 DTD 与 VIC 97、1080p60 DTD 与 VIC 16 各是同一条时序；点亮 CTA 项后 4K60 的两个同步极性都为正（VP 极性 `0x100` 变为 `0x000`），AVI 写 VIC 97。Linux 与 EDK2 按完整时序（含极性）匹配 VIC，都不给这样的 DTD 配 VIC，点亮 CTA 项与两家一致。

限制：第一个口的提交（`RkgDispCommitPort0Mode`）点亮精确对上的那一条，不找 CTA 项。挑中详细时序时，该口的 AVI 仍没有格式号可写。

### AVI 的 VIC 规则

换模式第 4 步的 AVI VIC 与点亮的模式一起算，第二个口按纯函数 `RkgDispHdmiQpAviVic`（`driver/dispout_hdmiqp.h`）判，判序从上到下，回原因码；AVI 实际写的 VIC 随原因给出。输入是模式的 CTA VIC（`ModeVic`）、是否发厂商信息帧（`VsiSent`，本驱动不发，恒传 0）、显示器是否 HDMI 2.0（`SinkHdmi20`）、这个 VIC 是否来自显示器 EDID（`VicFromEdid`）：

| 判序 | 条件 | AVI 写 | 原因码 |
|---|---|---|---|
| 1 | `ModeVic` 为 0（详细时序、CVT） | 0 | `NONE` |
| 2 | `ModeVic` 大于 127 | 0 | `OVER127` |
| 3 | `HdmiVic`（95→1、94→2、93→3、98→4）非 0，且发了厂商信息帧 | 0 | `HDMI_VSI` |
| 3 | `HdmiVic` 非 0、不发厂商信息帧、VIC 不来自显示器 EDID | 0 | `HDMI_ONLY` |
| 3 | `HdmiVic` 非 0、不发厂商信息帧、VIC 来自显示器 EDID | `ModeVic` | `HDMI_NO_VSI` |
| 4 | `ModeVic` 大于 64、不是 HDMI 2.0 显示器、VIC 不来自它的 EDID | 0 | `HDMI14` |
| 5 | 其余 | `ModeVic` | `MODE` |

依据：AVI 第 2 版的 VIC 字段只有 7 位，大于 127 要第 3 版的帧 `[参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:58-66、:163]`；HDMI 1.4b 的四档 4K（CTA VIC 95、94、93、98 = HDMI VIC 1～4）该由厂商信息帧带 HDMI VIC；不是 HDMI 2.0 的显示器不收 VIC 大于 64 的 AVI，EDID 的视频数据块列了这个 VIC 时除外 `[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:7373-7405]`。

`SinkHdmi20` 按 Linux 的 `is_hdmi2_sink` 同一口径：HDMI 论坛能力块声明 SCDC，或 EDID 列了 4:2:0（Y420VDB 或 Y420CMDB 有任一 VIC）。`VicFromEdid` 取"缓存有有效 EDID"：第二个口模式表里带 VIC 的模式都来自这台显示器的 EDID；没有 EDID 时表里只有回落的 1080p60（VIC 16），仍判 `MODE`。

原因不是 `MODE`、`NONE` 时写一行（同一端口同一原因只写第一次，之后计数）：

```
I disp.hdmi: port 1 avi vic: mode vic 97 -> avi vic 97, hdmi vic 0 (mode vic; vendor infoframe sent 0, sink hdmi 2.0 1: scdc 1 y420 1, vic from the edid 1)
```

现状与限制：

- 本驱动不发厂商信息帧（HDMI VSDB 里的 HDMI VIC 列表也不解析），控制器配置的第 5/6 步只清 `VSI_TX_EN`。`HDMI_VSI` 与 `HDMI_ONLY` 两支因此写 0：前者由（将来的）厂商信息帧带出，后者本驱动没有渠道带出格式号。发厂商信息帧是另一张单的范围。
- 第一个口不按这份规则：AVI 一直写模式的 VIC（写表与取值与改前相同）。
- 量化范围的影响：RGB 量化范围不可选（EDID 视频能力块 QS = 0）的显示器，模式的 VIC 由 0 变为非 0 后，CE 格式按现有规则由缺省范围（Q = 0）改为有限范围（Q = 1），查找表同时压到 10 位的 64～940。这是 CTA-861 对 CE 格式的缺省；规则本身不变，触发的模式变多。

### 换模式后的图层绑定

换模式先解绑 ESMART0。Commit 不在模式刚变时绑：那时源的扫描地址还属于上一次提交。新地址由 `SetVidPnSourceAddress` 送来后，翻页慢路径（`mode switch`）或目标 1 变可见（`visibility`）调 `RkgDispPort1Bind` 补绑。绑之前 `RkgDispCalcPort1BindCheckScale` 依次核对：

1. `Port1Applied` 宽高非 0；为 0 判 `NO_MODE`，不绑。
2. 路径缩放对提交的源模式与生效模式的有效区可行（`RkgDispCalcPathScale`，与模式枚举、`IsSupportedVidPn` 同一判据）；不可行判 `SIZE`（例如路径是 Identity 而第二个口停在 1080p60、换模式没生效），等下一次 Commit。
3. 提交模式的整面（`RkgDispCalcFlipSpan`，与翻页核对同一份）装得下按源行距算的窗口；装不下判 `SPAN`。

三种不绑各写一行，写出 `Port1Applied` 的宽高与像素时钟、源号与提交模式。

提交失败、第二个口回到了提交前的模式时，Commit 在源记录退回之后按提交前提供像素的源补绑一次（`commit-back`）：提交前送来的扫描地址按提交前的模式分配，正好配回到的模式，不必等下一次翻页。

### 并发与加锁

- IRQL：PASSIVE。
- 持有的锁：进入后持 `Disp->Lock`；生效模式在同一把锁里写进 `Port1Applied`。
- 换回提交前的模式与 1080p60 重做也在同一次持锁里完成，翻页线程的补绑看不到半组状态。
- 提交失败时的换回与记录退回在 Commit 的 PASSIVE 路径上做：换模式入口自己持锁；记录退回另取一次 `Disp->Lock`。

## DSP-TOP-MODE-CMT 提交时的硬件动作与图层绑定

`CommitVidPn` 在记账之后调本模块：

1. 按 `Tgt[1].Feed` 找到提供像素给目标 1 的源，用它本次提交的模式（`Plan[Feed]`）与 `Port1Applied` 比较，不同才换模式。
2. 要换的模式是记账时在目标 1 报告给系统的模式表里按钉住目标模式的整组时序（有效区、总尺寸、像素时钟、有理数刷新率）精确对上的那一条（`Plan[Feed].TgtMode[1]`，纯函数 `RkgDispCalcModeMatch`）。对不上时记账一步已按不支持拒绝整次提交，一笔硬件都不写；目标 1 的目标模式没 pin 时第二个口的模式不动。精确对上的项没有 CTA VIC、同一时序有 CTA 项时，点亮 CTA 项，见 [挑选中详细时序时点亮同一时序的 CTA 项](#挑选中详细时序时点亮同一时序的%20CTA%20项)。
3. 显示器关着（`PortPowerOff[1]` 置位）时只记模式，唤醒时按记下的模式点亮；系统在显示器关着时提交带 `PathPoweredOff` = 1，记账仍然进行（见 [VidPn › 提交记账](../vidpn/design.md#DSP-TOP-VIDPN-CMT%20提交记账)）。
4. 换模式失败时 `Port1Applied` 是硬件真正停着的模式（提交前的模式、1080p60 或全 0），Commit 判失败，见下面"提交失败"。
5. 换模式成功后由 `RkgDispPort1Bind` 按生效模式与提供像素给目标 1 的源的扫描地址绑 ESMART0；地址要属于最新一次提交（`ScanSeq`/`PendingSeq` = `CommitSeq`）。没有地址时图层留空（背景黑），翻页确认地址或下一次可见性时补绑。
6. 复制拓扑不走换模式入口：`hdmi1` 由 VP2 驱动，目标 1 的模式就是复制源的模式；进入与退出复制由[复制模式](../../hdmi/clone-mode/README.md)负责。

- 复制失败不判 Commit 失败，只写一行 `W` 并继续。
- 目标 2（DP）的换模式不属于本模块：`RkgDispCommitVidPnBody` 在第二个口的动作之后、第一个口之前调 `RkgDispCommitDpMode`（`dispout_vidpn.c`），按 [显示目标接入 › 换模式与点亮](../../../usbc-dp/output/target/design.md#DPA-OUT-TGT-SET%20换模式与点亮) 执行。它失败只关目标 2 的输出并报告断开，结果码留 `SAME`，不参与本模块的提交失败与恢复。
- Commit 的硬件动作按这个顺序：记录与 `Feed`，第二个口的复制进出与换模式，目标 2（DP）的换模式，第一个口的换模式（目标 0 有源时），目标 0 离开拓扑时第一个口改为扫描固件帧缓冲。最后一步要在复制退出之后：复制时 VP2 还在给 `hdmi1` 提供像素。
- 新拓扑里没有的源按关源记、返回成功；判定与记录见 [VidPn 与模式枚举的提交记账](../vidpn/design.md#DSP-TOP-VIDPN-CMT%20提交记账)。

### 第一个口不写寄存器的条件

第一个口的提交（`dispout_vidpn.c` 的 `RkgDispCommitPort0Mode`）按纯函数 `RkgDispCalcPort0Change`（`dispout_calc.c`）决定做什么，判定次序：

1. 生效时序不同：做六步换模式。生效时序按像素时钟、时序各值与线路格式比较（`RkgDispCalcModeSame`、`RkgDispModeWireSame`）。
2. 源号变了：只重写桌面窗口（`RKG_DISP_P0CHG_LAYER`）。源号是提交前与提交后为目标 0 提供像素的源（`Tgt[0].Feed`）；提交前没有源（`RKG_DISP_FEED_NONE`，例如目标 0 刚回到拓扑）也算变了。
3. 窗口几何（源宽高、行距、有效区与缩放计划，`RkgDispCalcPort0GeomSame` 逐字段比较）不同，或提交前没有几何记录：只重写桌面窗口。
4. 时序、源号与窗口几何都相同：不写寄存器，写一行 `port 0 commit: … are both unchanged (source <源> …): no register written`。

第 2～4 条之前先看桌面记录：显示器开着、桌面记录因整组写回落在 ESMART2 而开关要它在 CLUSTER2 时，先把桌面搬回 CLUSTER2（见下面“写回快照之后第一个口的桌面窗口”）；搬成之后不论第 2～4 条怎样判，都按只重写桌面窗口处理，原因写 `the desktop window record moved back to cluster2`。沿用固件时序的那一档同样先搬、再记窗口的待写描述。

只重写桌面窗口时不写寄存器，只按新源重新记下窗口的待写描述（`RkgDispPort0DeskWant`，描述带新源的提交号）；新源下一次翻页送来属于这次提交的主表面时，扫描地址、行距、格式与 AFBC 位按这块主表面与窗口表一起写进同一笔 `CFG_DONE`（`dispout_flip.c` 的 `RkgDispCalcDeskFlipPlan`）。

源号要参与判定的原因：翻页按"缓冲的提交号不早于描述的提交号"核对，提交号是每个源各自的计数。为第一个口提供像素的源换了而时序与几何都没变时，若不重新记下描述，描述仍带原来那个源的提交号，新源的提交号可能更小，新源的翻页就一直写不进窗口，第一个口继续扫原来那个源的缓冲。开发板实测：两台显示器先后接上后，系统把源 0 改给第二个口（3840×2160）、源 1 改给第一个口，第一个口的提交是 1920×1080 clk 148500 kHz、窗口几何不变；源号不参与判定时这次提交不写寄存器，第一个口继续扫源 0 的 4K 画面（左上角放大、带细横纹）。

源号变了时先写一行原因，再写只重写窗口的那一行：

```
disp.mode: port 0 commit: source changed <旧源或 none> -> <新源>: the timing and the window geometry are unchanged, but the window description belongs to the previous source; the window is recorded again for source <新源> and its next flip writes the scan address, pitch, format and afbc bits
disp.mode: port 0 commit: <宽>x<高> clk <kHz> khz is already the active timing; the source changed (source <新源> …): layer only
```

窗口几何不同时第二行的原因是 `the window geometry changed`。

### 提交失败

系统的规定：`AffectedVidPnSourceId` = `D3DDDI_ID_ALL` 时整张 VidPn 是单事务，新 VidPn 整张生效或当前 VidPn 整张保持生效；驱动返回失败时 dxgkrnl 不把新 VidPn 记成已提交。原文与出处见 [dxgkrnl › VidPN 与模式校验 › 提交失败](../../../external/dxgkrnl/vidpn-modes.md#提交失败)。本模块据此处理"硬件设不上请求的模式"：

1. 每个口的换模式给出一个结果码 `RKG_DISP_MODESET_*`：没换（`SAME`，含模式没变、只记录、不归这次提交管）、换到了请求的模式（`OK`）、没写硬件就拒绝（`REFUSED`：校验、前提核对、快照时钟为 0、第 0 步、重写回线程没退出）、失败后回到了提交前的模式（`BACK`）、失败后没回到（`LOST`）。
2. 第二个口做完之后、第一个口做完之后各合成一次（纯函数 `RkgDispCalcCommitResult`）：任一个口不是 `SAME`、`OK` 就判提交失败。第二个口失败时第一个口不再换模式，目标 0 离开拓扑那一步与装 Gamma 也不做。
3. 提交失败时，本次已换到请求模式的口换回提交前的模式。第一个口排在最后，实际只有"第一个口失败、第二个口已换过"这一种：第二个口经换模式入口换回提交前的 `Port1Applied`（不再试别的提交前模式，换不回时按 1080p60 重做）；这次提交把第二个口的输出关掉了（目标 1 离开拓扑）时按提交前的模式重新点亮；提交前第二个口没有自己的输出时关掉这一次点亮的输出、保留连接态。
4. 源的提交模式、可见、目标位图、主路径目标、主路径目标模式的刷新率（DescribeAllocation 报它）、两条路径实际执行的缩放，以及每个目标由哪个源提供像素（`Feed`），退回提交前；这一份在记账的那把锁里先取下（`RKG_DISP_COMMIT_PREV`）。`CommitSeq` 不回退，编号只增不减；提交前送来的扫描地址（`ScanSeq`、`PendingSeq` 等于提交前的号）改记成新号，第二个口回到提交前的模式时据此补绑。
5. 口的生效模式（`Port0Applied`、`Port1Applied`）与窗口记录（`Port0Win`、`Port1Win`）跟着硬件走：回到提交前的模式时就是提交前的值；没回到时记的是硬件真正停着的模式，下一次提交同一模式时会重新换。
6. 记下请求的模式没有生效的口（`RKG_DISP.Recover.CommitFailMask`，纯函数 `RkgDispCalcCommitFailMask`：换回之后结果是 `REFUSED`、`BACK`、`LOST` 的口），写一行 `W`（两个口各自的结果、这个位图、记录已退回、返回码），`CommitVidPn` 返回 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED`（`0xC01E0306`）。
7. 给本次提交涉及的口排恢复，见下面“提交失败之后的恢复”。

系统走 `DxgkDdiSetTimingsFromVidPn` 时（缺省），入口返回成功，结果按路径报（[时序提交 › 提交的复用](../set-timings/design.md#提交的复用)）。提交本体失败时每条路径报什么由纯函数 `RkgDispCalcSetTimingPathOk` 定，判定次序：

1. 被移除的路径：`0xE`（系统只接受这个值）。
2. 色彩空间不支持的路径：`0xD`。
3. 本体没有给出失败的口（位图为 0，例如拓扑校验失败）：其余路径都报 `0xD`。
4. 路径没有变化（更新类型 0）且它的目标不在失败的口里：`0xE`。
5. 其余：`0xD`。

- 第 4 条的原因：dxgkrnl 对报告了 `0xD` 的每条路径不看更新类型，把它的源置为不活动、设为不可见并删掉这个源的路径（[dxgkrnl › 时序提交里一条路径报链路配置失败之后](../../../external/dxgkrnl/vidpn-modes.md#时序提交里一条路径报链路配置失败之后)）。没有变化的路径仍然出图，报 `0xD` 时它的显示器也没有画面。
- 第 5 条的原因：有变化的路径在本体失败时没有按请求生效，记录已退回提交前；报 `0xE` 时系统记下的是请求的状态，与驱动的记录不一致。
- 每次失败的提交写一行 `I`：失败的口的位图、仍然报 `0xE` 的目标的位图。

### 写回快照之后第一个口的桌面窗口

快照是接管固件时取的，那时第一个口的桌面在 ESMART2。接管之后桌面换到 CLUSTER2（[图层池 › 层序计划](../../mpo/layer-pool/design.md#层序计划)），系统据此把桌面主表面建成 AFBC 缓冲；只有 Cluster 窗口能扫描 AFBC 与 10 位格式。按快照整组写回时，快照的项把 ESMART2 打开、两个 Cluster 关掉，桌面记录随之回到 ESMART2。

写回之后要把桌面搬回 CLUSTER2，否则翻页送来的 AFBC 缓冲写不进 ESMART2，第一个口没有画面。搬回都经同一个本体（关两个窗口、写 CLUSTER2 桌面的层序、改记录并计数，窗口由随后的翻页按主表面整张表打开）：提交里的三处经 `RkgDispPort0DeskToClusterClosed`，10 秒重写回线程经与翻页并发的版本 `RkgDispPort0DeskToClusterLive`。四处调用，先命中的为准：

1. 换回提交前的模式要走六步时（提交前的模式不是固件时序）：第 6 步关掉桌面窗口之后搬。
2. 提交前的模式就是写回之后的固件时序、只记回生效模式时，以及提交前没有生效模式时：`RkgDispCommitPort0Back` 经 `RkgDispCommitPort0DeskReclaim` 搬，几何取提交前的窗口；搬成之后按提交前的几何重新记窗口的待写描述。
3. 之后时序不变的提交（生效时序相同，或沿用固件时序）：`RkgDispCommitPort0Mode` 经同一个函数搬，搬成之后这次提交按“只重写桌面窗口”处理。
4. 10 秒重写回按快照一档再写回一次、两笔 `CFG_DONE` 都已自清时：线程在同一把锁里经 `RkgDispPort0DeskToClusterLive` 搬，几何不变（翻页按写回记下的待写描述判）。线程与每帧翻页并发：写组、`CFG_DONE`、作废层 0 几何记录与改记录在同一个中断同步例程里做，翻页看不到"窗口已关、记录还是 ESMART2"的中间态。写回没确认、或落在保持当前模式与关闭两档时不搬，由之后的提交按第 3 条搬。

- 搬回的前置与接管时相同：开关 `DeskCluster` 的 bit0、已接管、快照与其中的 Cluster 项完整、CLUSTER2 的电源域开着、窗口几何在 Cluster 窗口的缩放范围内（纯函数 `RkgDispCalcPort0DeskClosedPlan`）。不满足时记录留在 ESMART2，原因由该入口写（同一原因只写第一次）。
- 显示器关着时不搬：那时提交只记录模式，唤醒重做六步，由第 6 步搬。
- 搬回之后到下一次翻页之间桌面窗口关着，第一个口出背景色。
- 前三处搬回在提交的调用里做，持 `Disp->Lock`；系统在提交期间不调翻页。第 4 处同样持 `Disp->Lock`（与提交互斥），与翻页的互斥靠中断同步。
- 停止设备的整组写回不搬：桌面要留在 ESMART2 交还固件。

- 不用 `STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY` 与 `STATUS_GRAPHICS_MONITOR_NOT_CONNECTED`：dxgkrnl 收到这两个码时可能改成 `MCC_IGNORE` 拿同一张 VidPn 再提交一次，最终失败时还会让系统重新枚举子设备；两种处理都不换回提交前的 VidPn。
- 目标模式在模式表里找不到（`not in the target … mode list`）仍只写一行、不动硬件、不判失败：目标 0 的表为空时系统提交的就是接管模式，这一格是正常路径。
- 测试开关 `DispTestCommitFail`（`REG_DWORD`，缺省 0）每次提交在记账之后读一次，值变了写一行 `I`（旧值与新值）。bit0 让第一个口、bit1 让第二个口请求的模式按失败处理（纯函数 `RkgDispCalcTestCommitFail`），换回提交前模式的那一次不受影响。bit2 与 bit0 一起用、bit3 与 bit1 一起用：恢复接回之后系统重新套用配置的那一次也按失败处理，用来在板上复现“失败持续”的情形（[参考](reference.md#注册表开关)）。读不到时按 0 处理：没有这个值不记日志，其余失败同一个状态码只写第一次 `W`，之后只计数，写法同 `HdmiTestMask`（[热插拔 › 错误处理](../../monitors/hotplug/design.md)）。

### 保持一档重新点亮之后的窗口描述

当前这台显示器收不下快照的时序时，整组写回落在保持一档（[整组写回与停止顺序](../../hdmi/port0-mode-switch/design.md#DSP-HDMI-P0SW-REV%20整组写回与停止顺序)）：它按进写回之前的生效模式重新点亮，窗口记录与待写描述都不动。这一档之后的两处保证描述与重新点亮的模式相配，不需要在重新点亮的成功出口再补一次第 6 步：

- 请求的模式在第 0 步失败时一笔不写；在第 1～5 步失败时第 6 步没有执行，失败的请求不写窗口的几何记录与待写描述（`RkgDispPort0DeskWant` 只在 `RkgDispModePort0Layer` 关掉窗口之后调用）。描述仍是提交前那个模式在第 6 步记下的那一份。
- 提交失败回到提交前的模式时，`RkgDispCommitPort0Back` 按 `RkgDispCalcPort0Back` 判 `SETMODE`：重新点亮按写回用的时钟重走 PHY0，`Port0PhyTouched` 因此非 0，`RkgDispCalcPort0KeepFw` 回 0。换回走第 0～6 步，第 6 步按提交前的 `Port0Geom` 重记描述；换回在第 0 步被拒绝时不换模式，硬件仍是重新点亮的那个模式，描述与它相配。只记回生效模式的一格（提交前的模式就是固件时序）里，提交前的窗口带缩放、或桌面记录刚从 ESMART2 搬回 CLUSTER2 时，由 `RkgDispPort0LayerOnly` 重记。

10 秒重写回不重记描述：它按同一个生效模式再点亮一次，描述没有随写回改变，与硬件仍相配。

重新点亮之前关掉的桌面窗口由下一笔翻页重开：`RkgDispDeskClose` 作废层 0 的几何记录，翻页按描述与缓冲相配判整张表（`RkgDispCalcDeskFlipPlan`），层 0 的写法因记录作废判 `RKG_DISP_MPO_L0_RECORD`，使能位随整张表写回。`Port0WantDone` 只表示描述有没有被写进窗口，用于 2 秒守护与可见性判断两处，不决定翻页写地址还是写整张表。

### 提交失败之后的恢复

dxgkrnl 对一个源的提交失败只重试一次：先撤掉这个源的全部路径提交一次（驱动收到 0 条路径的 VidPn），再提交同一个模式一次。再失败时 dxgkrnl 让这个源留在没有路径的状态，不换回提交前的 VidPn，也不再提交。结果是目标离开拓扑，`ChangeDisplaySettingsEx` 返回失败，此后对这台显示器的换模式请求到不了驱动。返回码改变不了这个结果；系统重新套用保存的配置的现成路径是显示器的拔掉与接上。原文与出处见 [dxgkrnl › 提交失败](../../../external/dxgkrnl/vidpn-modes.md#提交失败)。本模块据此让失败的口模拟一次拔掉与接上：

系统走 `DxgkDdiSetTimingsFromVidPn` 时没有这一次重试：报告了 `0xD` 的路径，dxgkrnl 把它的源设为不可见、在自己的记录里删掉这个源的路径，不再调驱动。应用用 `SetDisplayConfig` 套用自己给的配置时，系统不换回先前的配置，之后也没有提交；系统自己按保存的配置套用时（显示器接上之后）会换拓扑重试。驱动一侧，记录按单事务退回了提交前，目标仍记着源号，只有那一次不可见反映出系统已经撤掉这个目标。因此恢复判“目标有没有源”时按“有源号并且源可见”判（纯函数 `RkgDispCalcRecoverFed`）：系统把目标放回拓扑时会把源设回可见。

1. 0 条路径的那一次提交仍然接受：目标离开拓扑，第一个口改为扫描固件帧缓冲，返回成功。随后同一个模式的那一次提交仍然经过换模式与失败处理，再返回失败。
2. Commit 判失败时，纯函数 `RkgDispCalcRecoverArm` 定哪些口排恢复：本次提交涉及的口（新拓扑里由本次提交的源提供像素的目标），去掉热插拔线程不采的口（`HpdPorts` 里没有，例如 `Port0Hotplug` = 0）与已挂起的口。排上的口记下请求与这一次失败的时刻；第二次失败重新记时刻。线程不采的口写一行 `W`，系统那边的目标留在拓扑之外，直到再套用一次拓扑。
3. 热插拔线程每一拍（250 ms）对有请求的口调纯函数 `RkgDispCalcRecoverStart`，判定次序：距最后一次失败不满 `RKG_DISP_RECOVER_DELAY_MS`（1 s）时等；目标有源号并且源可见（系统已把它放回拓扑）时撤掉请求；口已按拔掉报着时撤掉请求；其余（目标没有源号，或它的源仍不可见，口接着）开始恢复。开发板实测：按 `DxgkDdiCommitVidPn` 提交时第一次失败之后 72 ms 收到 0 条路径的提交、214 ms 第二次失败；按 `DxgkDdiSetTimingsFromVidPn` 提交时驱动返回之后 15 ms 内两次不可见都已送到。1 s 盖得住两种情形。
4. 开始恢复时，这个口按拔掉读 `RKG_DISP_RECOVER_UNPLUG_MS`（5 s，20 拍），之后回到真实电平。去抖、报告断开与连接走真拔线的同一条路：第一个口拔掉要 8 个采样、接上要 2 个采样，系统看到 3.5 s 的断开；断开期间第一个口仍然出图，不写寄存器（[热插拔](../../monitors/hotplug/design.md)）。第二个口报出断开时关输出，接回时只读 EDID、报告连接，系统随后按保存的配置提交并点亮。从第一次失败到系统重新提交约 6.5～7 s。
5. 开始恢复时置这个口的“重新套用”位（`RKG_DISP.Recover.RecoverReapply`）。之后第一次给这个口的目标模式的提交用掉这一位（纯函数 `RkgDispCalcRecoverSwitch`）：测试开关对这一次不起作用，这个口的 KEEP 位（bit2、bit3）置位时除外，见上文测试开关一段；它与换回提交前的模式一样不是用户请求的模式。0 条路径的提交不给模式，不用掉这一位。
6. 那一次提交也失败时，这个口从那一次起“恢复挂起”（`RKG_DISP.Recover.RecoverHold`，`RkgDispCalcRecoverArm` 的 `GiveUp`）：写一行 `W`，并清掉它可能还留着的请求。挂起期间这个口的提交失败不再排恢复，只计数（每次挂起只写第一行）。解除只有两条，都表示系统重新要这个口、条件可能已经变了：
   - 一次成功的提交给这个口套上了模式（`ModeMask`，`RkgDispCommitClearHold` 的 `Put`）。系统回退到只用另一个目标的那次成功提交不含这个口，挂起留着。
   - 这个口真的拔掉一次。第一个口的判断是 `RkgDispHpdChangePort0` 的按低不是恢复造成的；第二个口是那一拍 `FakeLeft1` 为 0。恢复自己造成的拔掉不算。

   解除时写一行 `I`，写出解除原因与挂起期间的失败数。两个条件都由 `RkgDispCalcRecoverHold` 算，挂起位与失败计数只经 `Interlocked` 读写。
7. 第二个口换模式全部失败（请求的模式、提交前的模式与 1080p60 都点不亮）时，`RkgDispPort1SetMode` 关输出、清 `Tgt[1].Connected`，并登记一次待报断开（`RKG_DISP.Port1.Port1DiscPending` 与登记时刻）。系统要收到断开才会把目标 1 移出拓扑；而换模式入口在提交的调用栈里，不同步上报，理由与第一个口上电失败的延迟上报相同（[显示器电源 › 第一个口唤醒失败之后的状态](../../monitors/monitor-power/design.md)）。谁来上报：
   - 第 2 条排上恢复的口：由恢复的拔掉一支上报断开，那次上报清掉登记。
   - 第 6 条挂起的口，以及挂起期间又失败的口：没有别的路径会上报。热插拔线程在登记满 1 s、DDI 已返回、这个口没有恢复请求也没有在按拔掉读、去抖后接着时上报子设备 1 断开。
   - 登记之后第二个口又点亮了（`Tgt[1].Connected` 回到 1）：清掉登记，不上报。

   判定是纯函数 `RkgDispCalcPort1DiscAct`，处置在热插拔线程（[热插拔 › 换模式全部失败之后的待报断开](../../monitors/hotplug/design.md#换模式全部失败之后的待报断开)）。登记放在换模式入口，不放在提交本体判失败之后：提交本体与时序提交入口共用，换模式入口一处就覆盖请求的提交与提交失败之后的换回两条路径。

- 系统接回时套用的是保存在显示配置数据库里的配置。`ChangeDisplaySettingsEx` 不带 `CDS_UPDATEREGISTRY` 换的模式不进数据库；恢复之后生效的是数据库里的模式，不是失败前那个动态换上的模式。
- 恢复是异步的：`ChangeDisplaySettingsEx` 先返回失败，系统重新提交之前查询到的目标不在拓扑里。
- 源不可见也算没有源，带来一种误判：提交失败之后 1 s 的那一拍，系统恰好因为别的原因（例如关显示器）让这个源不可见时，这个口也会模拟一次拔插。只恢复一次的规则不变，后果限于一次拓扑重排。
- 没有变化的路径报 `0xE` 之后，它的源一直可见，这个口到点时撤掉请求，画面不中断。
- 请求、时刻、“重新套用”位与挂起位都只经 `Interlocked` 读写，Commit 与热插拔线程之间不加锁。线程读时刻到清请求之间又有一次失败时，线程把请求放回，下一拍按新的时刻判。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只读核对，不开门、不上电 | 当驱动没有时钟与电源框架时，自己写 CRU 与 PMU 会与固件或别的驱动争同一组寄存器。因此只读核对，前提由固件或别的驱动满足。 | 自己写 CRU 与 PMU 开门上电 | `driver/dispout_mode.c` 的 `RkgDispPort1Preflight` |
| 每页按需映射、读完立刻解映射 | 当只读核对只需要五页的现值时，长期映射会占住窗口并增加解映射遗漏的风险。因此每页按需映射、读完立刻解映射。 | 把 CRU 与 PMU 页存进 `RKG_DISP` 常驻 | `driver/dispout_mode.c` 的 `RkgDispPort1PreflightEx` |
| 映射失败按不满足记 | 当映射失败时，寄存器读回全 0；全 0 会被误判成门开。因此按不满足记，与真正读到的 0 分开。 | 只看寄存器值 | `driver/dispout_mode.c` 的 `RkgDispPort1PreflightEx` |
| PHY1 复位只记现值 | 当点亮序列进入时，三个 PHY1 复位可能处于任一状态，序列自己会置位与放开。因此只记现值，不把已出复位作为点亮前提。 | 把已出复位当点亮前提 | `driver/dispout_hdptx.c` 的 PHY 初始化 |
| 三个入口都持 `Disp->Lock` | 当点亮、换模式、关输出与 Commit、HPD 并发时，两组硬件序列会交错。因此三个入口都持 `Disp->Lock`。 | 由调用者保证互斥 | `driver/dispout_mode.c` 的 `RkgDispPort1Connect`、`RkgDispPort1SetMode`、`RkgDispPort1Off` |
| EDID 读取：接上时经 `RkgDispPort1EdidRead`，开关 `DeepColor` 非 0 且缓存无效时另在序列内读一次 | 口关着时链路时钟没开，DDC 读会触发 SError：接上入口先让 PHY1 锁相、读完撤回；点亮序列在 VP1 出时序之后读。两处都持 `Disp->Lock`，挡住提交在读到一半时关 PHY；序列本就持锁，KMUTEX 可重入。 | 点亮之前在 PHY1 复位中读 EDID；接上时先点亮再读 | `driver/dispout_mode.c` 的 `RkgDispPort1EdidRead`、`RkgDispModeProgram` |
| 接上只读 EDID，点亮由提交按选中的模式做 | 主线 `dw-hdmi-qp` 检测时只读 DDC，点亮由提交决定；先按固定模式点亮再换模式要多换一次 | 接上时先按 1080p60 点亮再读 EDID | `driver/dispout_mode.c` 的 `RkgDispPort1Connect` |
| 点亮不绑图层 | 当点亮时尚无属于本次提交的扫描地址时，绑定图层会扫到旧缓冲。因此点亮不绑图层、背景写黑，由下一次 Commit 绑定。 | 在点亮里分配缓冲并绑 ESMART0 | `driver/dispout_mode.c` 的 `RkgDispPort1SetMode`、`RkgDispModeProgram` |
| 换模式先关图层再撤回 VP | 当换模式改时序时，VOP2 可能还在读旧缓冲。因此先关图层再撤回 VP1。 | 直接改时序 | `driver/dispout_mode.c` 的 `RkgDispPort1SetMode` |
| 校验失败不动硬件 | 当锁相环没参数或时序算不出来时，写到一半的时序比不写更糟。因此校验失败时一笔硬件都不写。 | 边写边判，失败再撤回 | `driver/dispout_mode.c` 的 `RkgDispPort1SetMode` |
| 换模式失败先换回提交前的模式，再失败按 1080p60 重做 | 当新模式点亮失败时，系统仍以提交前的 VidPn 为准，硬件要回到提交前的模式；提交前的模式刚刚出过图，换回最可能成功。1080p60 是验证过的值，换回也失败时再按它重做一次，仍失败才关输出。 | 只按 1080p60 重做一次（提交前不是 1080p60 时硬件与系统的记录对不上）；一次失败就关输出 | `driver/dispout_mode.c` 的 `RkgDispPort1SetMode`；`driver/dispout_calc.c` 的 `RkgDispCalcPort1NextTry` |
| 生效模式在换模式入口的锁内记，尝试的先后交给纯函数 | 当硬件与记录不在同一把锁里改时，翻页线程的补绑会看到半组状态。因此生效模式在入口的锁内写，先后与结果交给纯函数；纯函数能在电脑上输入开发板上的换模式序列。 | Commit 在入口返回后按出参写 `Port1Applied` | `driver/dispout_mode.c` 的 `RkgDispPort1SetMode`；`driver/dispout_calc.c` 的 `RkgDispCalcPort1NextTry`、`RkgDispCalcPort1TryResult` |
| 硬件设不上请求的模式时 Commit 返回失败 | 当 Commit 返回成功时，dxgkrnl 把新 VidPn 记成已提交，系统查到的模式与硬件对不上；WDK 要求整张 VidPn 要么生效、要么保持当前的。因此任一个口设不上（含没写硬件就拒绝）都返回失败，已换过的口换回提交前的模式。 | 返回成功、只写失败行 | `driver/dispout_vidpn.c` 的 `RkgDispCommitHwCheck`；`driver/dispout_calc.c` 的 `RkgDispCalcCommitResult` |
| 返回 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED` | 当驱动做不到路径要求的取值时，learn 给的是这一个码；`INVALID_VIDPN_TOPOLOGY` 与 `MONITOR_NOT_CONNECTED` 会让 dxgkrnl 换成 `MCC_IGNORE` 再提交一次同一张 VidPn。 | `STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY`；`STATUS_UNSUCCESSFUL` | [dxgkrnl › 提交失败](../../../external/dxgkrnl/vidpn-modes.md#提交失败) |
| 源记录退回提交前，`CommitSeq` 不回退 | 当编号回退时，失败期间送来的地址会与以后某次提交同号，被当成那次提交的缓冲去配时序。因此编号只增，只把提交前送来的地址改记成新号。 | 连 `CommitSeq` 一起退回 | `driver/dispout_vidpn.c` 的 `RkgDispCommitPrevRestore` |
| 提交失败之后让失败的口模拟一次拔掉与接上 | 当 Commit 返回失败时，dxgkrnl 重试一次之后让这个源留在没有路径的状态，不换回上一张 VidPn，换哪个返回码都一样；系统重新套用保存的配置的现成路径是显示器的拔掉与接上。因此热插拔线程在系统撤掉目标之后让这个口按拔掉读 5 s 再接回，`ChangeDisplaySettingsEx` 仍返回失败。 | 换返回码（只有 `0xC01E0300`、`0xC01E0338` 另有处理：`MCC_IGNORE` 重提交与子设备重新枚举，都不换回）；返回 `STATUS_SUCCESS` 并保持提交前的模式（系统把请求的模式记成已提交，查询结果与硬件对不上，请求方也收到成功）；实现 `DxgkDdiSetTimingsFromVidPn` 走它的失败通知（改动大，最终同样是系统重新套用配置）；只再报一次“已连接”（连接态没变，系统不重新套用配置） | [dxgkrnl › 提交失败](../../../external/dxgkrnl/vidpn-modes.md#提交失败)；`driver/dispout_vidpn.c` 的 `RkgDispCommitArmRecover`；`driver/dispout_hpd.c` 的 `RkgDispHpdRecoverPort` |
| 等最后一次失败 1 s 之后、核对目标确实没有源再开始恢复 | 当系统还在重试时，0 条路径的那一次提交也让目标没有源；按它开始会在系统第二次提交之前就报出拔掉。因此等 1 s，目标已有源或口已按拔掉报着时不做。 | 失败时立即按拔掉读；在 0 条路径的提交里判 | `driver/dispout_calc.c` 的 `RkgDispCalcRecoverStart` |
| 接回之后的第一次提交默认不受测试开关影响 | 当测试开关仍置位时，系统按保存的配置提交的那一次也会被判失败，形成拔掉、接回、再失败的结果；硬件真设不上保存的模式时同理。因此第一次给这个口模式的提交用掉“重新套用”位：开关对它不起作用（测试用的 KEEP 位可以取消这条规则，见上文）。 | 恢复次数不限；恢复期间整个停用测试开关 | `driver/dispout_calc.c` 的 `RkgDispCalcRecoverSwitch`、`RkgDispCalcRecoverArm` |
| 每个口只恢复一次，挂起持续到“套上模式”或“真拔掉” | 当失败持续时（例如第一个口的快照时钟为 0，换模式每次都拒绝），再排一次恢复就是每 7 s 左右一次模拟拔插、画面反复中断；按次数或时长恢复仍是周期性中断。两种解除条件都表示系统重新要这个口、条件可能已经变了。 | 每口每 N 分钟恢复一次（时长无依据，仍周期中断）；恢复次数上限（同上） | `driver/dispout_calc.c` 的 `RkgDispCalcRecoverHold`、`RkgDispCalcRecoverArm`；`driver/dispout_vidpn.c` 的 `RkgDispCommitClearHold` |
| 时序提交失败时只给没有生效的路径报 `0xD` | dxgkrnl 把报告了 `0xD` 的每条路径的源置为不活动并删掉路径，不看路径有没有变化；整批报 `0xD` 时没有失败的显示器也没有画面。有变化的路径仍报 `0xD`：记录已退回提交前，报成功会让系统记下没有生效的状态。 | 整批报 `0xD`（开发板实测：第二个口的路径没有变化，两台显示器都没有桌面 145 s）；只给失败的口报 `0xD`、其余都报 `0xE`（有变化而被退回的路径与系统的记录不一致） | [dxgkrnl › 时序提交里一条路径报链路配置失败之后](../../../external/dxgkrnl/vidpn-modes.md#时序提交里一条路径报链路配置失败之后)；`driver/dispout_calc.c` 的 `RkgDispCalcSetTimingPathOk`、`RkgDispCalcCommitFailMask` |
| 恢复判“目标有没有源”时把源不可见视为没有源 | 时序提交报 `0xD` 之后系统只送一次不可见，不送撤路径的提交；驱动的记录按单事务退回了提交前，目标仍记着源号。可见性是系统经标准接口告诉驱动的事实，系统把目标放回拓扑时会设回可见。 | 失败时把报告了 `0xD` 的目标的源号清掉（目标离开拓扑的整套处理要在没有系统调用的情况下做，系统随后的重试提交又按“目标刚回到拓扑”处理，改动面大）；失败后立即模拟拔插（系统自己按数据库套用时会换拓扑重试，立即拔插会打断它）；周期性检查并重试（周期性的画面中断） | 同上；`driver/dispout_calc.c` 的 `RkgDispCalcRecoverFed`；`driver/dispout_hpd.c` 的 `RkgDispHpdRecoverPort` |
| 写回快照之后经现有的入口把桌面搬回 CLUSTER2，窗口先关着 | 桌面主表面是 AFBC 缓冲，ESMART2 不能扫描；写回之后不经六步的提交没有第 6 步去搬。经 `RkgDispPort0DeskToClusterClosed` 搬，记录、层序、计数与换模式第 6 步是同一份。窗口先关着：写回之后 ESMART2 扫的是固件帧缓冲，内容与桌面无关，新主表面要等翻页才到。 | 写回时不动窗口归属（快照的项逐项写回，Cluster 的项要另立一套“写回但保留”的规则，停止设备又必须写回）；写回之后按接管时的做法当场把 CLUSTER2 按固件帧缓冲打开（多一组写入，换来的只是固件画面多显示几帧）；只在提交失败的那一处搬（10 秒重写回之后的提交仍会停在 ESMART2） | `driver/dispout_vidpn.c` 的 `RkgDispCommitPort0DeskReclaim`；`driver/dispout_vop2.c` 的 `RkgDispPort0DeskToClusterClosed` |
| 关输出可重复调 | 当拔线、失败收口与停止设备都调关输出时，重复调用会重复撤回。因此每一步都做成空操作，可重复调。 | 只在点亮过时才执行 | `driver/dispout_mode.c` 的 `RkgDispPort1Off` |
| 后处理区与 `LINE_FLAG` 做成纯函数 | 当后处理区与 `LINE_FLAG` 与时序字同源时，在点亮序列里现算无法在电脑上核对。因此做成纯函数，用 1080p60 等于旧常量来核对。 | 在点亮序列里现算 | `driver/dispout_calc.c` 的 `RkgDispCalcPostRegion`、`RkgDispCalcLineFlag` |

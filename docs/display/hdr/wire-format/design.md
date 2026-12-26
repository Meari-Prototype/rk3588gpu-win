# 线路格式位的设计

本文件写目标模式怎样把显示器的 YCbCr 能力、链路上限与输出位深策略换成 `WireFormatAndPreference` 的各组位，以及开关 `WireFormat` 的作用。

## 字段位置

`D3DKMDT_WIRE_FORMAT_AND_PREFERENCE` 是 32 位联合体：`Preference` 占 `[1:0]`，`Rgb`、`YCbCr444`、`YCbCr422`、`YCbCr420`、`Intensity` 各占 6 位，依次在 `[7:2]`、`[13:8]`、`[19:14]`、`[25:20]`、`[31:26]`。每组的一位表示一档位深：8 位 = `0x02`、10 位 = `0x04`、12 位 = `0x08`。目标模式集里这几组表示显示器能收哪些编码与位深；系统在 `SetTimingsFromVidPn` 的 `SelectedWireFormat` 里只置一位，表示这一次选中的编码与位深。

## 规则

`RkgDispCalcWireFormat(DeepColor, WireFormat, Port, Info, PixelKhz, Vic, SetTimings)` 按厂商驱动的模式能力（`mode_color_caps_init` 与 `dw_hdmi_rockchip_get_mode_color_caps`）[参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:3228-3311] 填 RGB、两种 YCbCr 与 4:2:0 编码：

| 编码 | 报什么 | 条件 |
|---|---|---|
| RGB | 8 位恒报；10 位另报 | 10 位取 `RkgDispCalcDeepColor` 的结论：开关 `DeepColor` 非 0、显示器声明 `DC_30BIT`、10 位字符率不超过 min(链路上限, 600 MHz)，按 `Port` 自己的 EDID 判 |
| YCbCr 4:4:4 | 8 位；10 位 | EDID 的 CTA 头声明 4:4:4（`CtaYcbcr444`）且 8 位字符率不超过链路上限时报 8 位；10 位另要 VSDB 的 `DC_Y444` 与 `DC_30BIT`，字符率条件与 RGB 10 位相同 |
| YCbCr 4:2:2 | 8、10、12 位一起报 | EDID 的 CTA 头声明 4:2:2（`CtaYcbcr422`）；像素时钟不超过链路上限。4:2:2 的各位深在 TMDS 上是同一种格式、同一个字符率（"yuv422 8bit and 10bit are the same format"，同文件 :3242-3246） |
| YCbCr 4:2:0 | 8 位；10 位 | 开关 `SetTimings` 非 0；模式的 VIC 在 Y420CMDB 里（在 RGB/444/422 之外另加这组）或 Y420VDB 里（只报这组）；8 位的字符率不超过链路上限时报，10 位另要论坛块的 `DC_30bit_420` |

- 12 位的 RGB、4:4:4 与 4:2:0 不报：PHY 的位深只配 8 或 10（同文件 :2700-2705），厂商的能力表也没有这三档。
- 模式的 VIC 在 Y420CMDB 里、RGB 8 位的字符率（像素时钟）超过链路上限而 4:2:0 8 位放得下时，与 Y420VDB 一样只报 4:2:0 一组（同文件 :3303-3311 的"only support YUV420"）。
- 字符率见"字符率与位深"一节。链路上限取 EDID 解析给出的 `LinkMaxKhz`（不超过 600 MHz）。没有 EDID 时只报 RGB 8 位。Intensity 一组不报告。
- 目标模式集与建表日志另经 `RkgDispVidpnWireFormat` 按锁相环表去掉没有参数的位深：某一编码某一位深的 PHY 码率（字符率 × 10）在锁相环表里没有参数时不报这一档：上报的位深系统可能选中，提交时才发现无法点亮。

模式表收进 Y420CMDB 的模式时先按 RGB 判、RGB 超出链路上限再按 4:2:0 判（见 [EDID 读取与解析 › 能力块与链路上限](../../monitors/edid/design.md#DSP-MON-EDID-CAP%20能力块与链路上限)）。表里因此可能有 RGB 8 位超出链路上限、只有 4:2:0 放得下的模式；上表的 RGB 一行对这类模式仍报 8 位。链路上限 `LinkMaxKhz` 只看显示器的能力块，与 `SetTimings` 无关。

`Vic` 是这一条模式的 CTA VIC（来自 DTD 的模式为 0），`SetTimings` 是开关 `SetTimings` 的取值。4:2:0 的位只在 `SetTimings` 非 0 时报：旧入口不传线路格式，驱动只能出 RGB，报出来也选不了。只支持 4:2:0 的模式（VIC 在 Y420VDB 里）在 `SetTimings` 为 0 时连模式表都不进（EDID 解析阶段已过滤），纯函数对这类输入返回 0 只是防御。

`Preference` 不属于编码：它标的是模式本身，第一条模式 preferred，其余 not preferred。驱动没有“偏好某种编码”的字段，开关 `WireFormat` 用报出哪些编码来表达：0 自动，两种 YCbCr 编码都按上表报；1、2、3 只报所选的一种（1 = 4:4:4、2 = 4:2:2、3 = 4:2:0）：凡报告所选编码的模式，把 RGB、其余 YCbCr 编码与 4:2:0 全部置 0，只留所选的一组，系统只能选它；没有所选编码的模式照旧报 RGB，桌面仍能点亮。系统在有 RGB 时总选 RGB；留着 RGB 时上板验不到所选编码的输出，因此只留一组。这个开关让系统在一次上板里只见到一种 YCbCr 编码，用于验证 YCbCr 输出；缺省 0 不变。

## HDR 时的线路格式

开关 `HdrCaps` 不改 `WireFormat`，`RkgDispCalcWireFormat` 也不按 `HdrCaps` 截位：各编码的位深都按 EDID 与链路上限报，线路位深由系统在 `SelectedWireFormat` 里选定，点亮按系统选的位深与编码配 PHY 与控制器（见"字符率与位深"），4:2:2 与 4:2:0 的 10/12 位与系统记下的值一致。目标模式集、模式表日志与类型 19 的 `FormatBitDepths` 走同一个函数，三处看到同一组位。

Pixio 的两条目标模式按上面的规则报：

| 目标模式（Pixio） | 上报 | 10 位以上能选的 |
|---|---|---|
| 3840×2160@60（594 000 kHz） | `rgb 0x02 yuv444 0x02 yuv422 0x0e yuv420 0x00` | 4:2:2 10/12 位（字符率 594 000 kHz，PHY 码率 5 940 000 kHz）；RGB 10 位的字符率 742 500 kHz 超过 600 MHz，不报 |
| 1920×1080@60（148 500 kHz） | `rgb 0x06 yuv444 0x06 yuv422 0x0e yuv420 0x06`（`DeepColor` 为 1 时） | RGB、4:4:4 与 4:2:0 的 10 位，4:2:2 的 10/12 位 |

- 系统打开 HDR 时对线路位深的要求在本地资料里没有原文。微软的高级颜色文档写 HDMI 与 DisplayPort 上的 HDR 信令"主要用每通道 10 位或以上" [网页: https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range]；`DXGK_MONITORLINKINFO` 另有 `DitheringSupport` 一项，按编码列出驱动能抖动到的位深 [SDK: d3dkmddi.h:8899]。由此推断：系统打开 HDR 时选 10 位以上的线路，或驱动声明了抖动的 8 位线路 [推断]。
- 系统在 SDR 下总选 8 位线路（开发板实测：Pixio 1080p60 报 `rgb 0x06` 时系统仍选 `rgb 8-bit`）。

抖动：设模式时按线路格式写 VOP2 的预降位抖动（`DSP_CTRL` bit16），RGB 8 位线路置 1，10 位线路与 YCbCr 线路清 0，与厂商内核相同，见[输出位深与抖动](../../color/deep-color/design.md)。HDR 下 4K60 选 RGB 8 位线路时，10 位 AFBC 主表面在 8 位线路上按抖动输出；1080p60 的 HDR 是 RGB 10 位线路，不置。开发板上看 `DSP_CTRL`（`0xFDD90D00`）的 `[20:16]`。

## 字符率与位深

TMDS 字符率只有一个函数 `RkgDispCalcWireCharKhz`，模式表、位深策略、链路计划（`RkgDispCalcLinkPlanWire`）、音频 ACR、PHY 码率与 `0xE03` 诊断都按它：

| 编码 | 字符率 | PHY 码率（`RkgDispCalcWirePhyRateKhz`，字符率 × 10） |
|---|---|---|
| RGB、YCbCr 4:4:4 | 像素时钟 × 位深 ÷ 8（10 位是像素时钟的 1.25 倍） | 像素时钟 × 位深 × 10 ÷ 8（10 位 1080p60 是 1 856 250 kHz） |
| YCbCr 4:2:2 | 像素时钟，与位深无关（1080p60 的 8、10、12 位都是 148 500 kHz） | 像素时钟 × 10；PHY 位深（`0x218` 的 `PLL_PCG_CLK_SEL`）与 VO GRF 的位深字段都按 8 配（`RkgDispCalcWirePhyBpc`），线路记录与 AVI 仍记系统选的位深 |
| YCbCr 4:2:0 | 像素时钟 × 位深 ÷ 16（8 位是像素时钟的一半，4K60 是 297 MHz） | 像素时钟 × 位深 × 10 ÷ 16，先乘后除（10 位 1080p60 是表项 928 125 kHz） |

依据：控制器 `hdmi_get_tmdsclock` 只对非 4:2:2 乘位深 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2551-2572]；厂商胶层 4:2:2 或 8 位时 `tmdsclock = pixclock`、4:2:0 再除以 2 [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2434-2440]，配 PHY 时 4:2:2 一律 `bpc = 8`、`tmds_char_rate` 为像素时钟 [参考: 同文件 :2693-2705]，GRF 位深在 8 位或 `YUYV10_1X20`（4:2:2 10 位）时写 8BPC [参考: 同文件 :2045-2048]。12 位与 10 位同样按 8 配：三档在 TMDS 上是同一种 24 位格式。视频端口出 4:2:2 时一拍只出一个 16 位像素，`CLKSEL_CON112` 的 `[10:9] = 2` 让 `dclk_vop1` 取 PHY1 的像素时钟，dclk 等于像素时钟，视频端口按同一份时序寄存器出正确的帧率。

线路位深只有一个来源（`RkgDispCalcWireBits`，经 `dispout_mode.c` 的 `RkgDispModeDeepPickEx`）：点亮、换模式、显示器电源恢复与模式可用性判定（`RkgDispModeUsable`）都取同一份位深与 PHY 码率：

- 经新接口提交、线路格式记录有效（`Tgt[].SetTimingValid`）时取系统选定的位深 `Tgt[].SetTimingBits`，所有编码都一样：系统在 `SelectedWireFormat` 里只置一位作为选定的编码与位深 [SDK: shared/d3dkmdt.h:586-590]，厂商同样按所选总线格式取位深 [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2659-2661]。
- 旧入口（没有线路格式记录，只出 RGB）取位深策略 `RkgDispCalcDeepColor`；策略给 10 位而锁相环表对 10 位码率没有参数时回 8 位，不点亮到一半才失败。
- `SetTimingsFromVidPn` 收到驱动没有报的位深（RGB、4:4:4、4:2:0 的 12 位）时按线路格式参数错拒绝（`RkgDispCalcSetTimingPaths`），写出路径、字段与取值。

## 输出

系统在 `SetTimingsFromVidPn` 里选中的线路格式由提交入口记在目标记录（`Tgt[].SetTimingEncoding`、`SetTimingBits`、`SetTimingColorSpace`、`SetTimingValid`）。记录分两步写：入口在提交本体之前把本次请求写成 pending（`Disp->SetTiming.SetTimingRec` 与 `SetTimingPending`），本体在 `RkgDispCommitPrevSave` 之后、两个口的硬件动作之前把它搬进 `Tgt[]`。因此同一次提交的换模式（含第一个口）读到的就是本次的编码；提交失败时本体用 `RKG_DISP_COMMIT_PREV` 里保存的提交前记录把 `Tgt[]` 退回，入口再把 pending 清掉。

出什么编码由纯函数 `RkgDispCalcYuvEncoding(Port, FirstPortModeset, SetTimingValid, Encoding)` 决定：

| 条件 | 输出 |
|---|---|
| 记录未生效（路径被移除、色彩空间不支持或提交失败） | RGB |
| 第一个口且 `FirstPortModeset` = 0 | RGB（归固件） |
| 记录是 4:4:4、4:2:2 或 4:2:0 | 同一个编码 |
| 记录是 RGB | RGB |

编码或位深与本口实际在出的不同时，提交按换模式处理（同一个模式也整次重做，见下面[编码与位深变化按换模式处理](#编码与位深变化按换模式处理)）。点亮序列按下面这几笔写，每一笔都是读改写、只动本口的位：

| 顺序 | 位置 | 位 | YUV 时的值 | RGB 时 |
|---|---|---|---|---|
| 1 | 本 VP 的 `DSP_CTRL` | 整字（`RkgDispCalcVpDspCtrl`）：bit15 `POST_DSP_OUT_R2Y`、`[3:0]` `OUT_MODE`、bit9/bit10 `RB_SWAP`/`RG_SWAP`、bit16 预降位抖动、standby；其余位取现值 | 4:2:2：R2Y = 1、`OUT_MODE` = 9、两位交换 0；4:4:4：R2Y = 1、`OUT_MODE` = 0xF、两位交换都 1；4:2:0：R2Y = 1、`OUT_MODE` = 0xE、两位交换 0；抖动 0 | R2Y = 0、`OUT_MODE` = 0xF、两位交换 0；8 位时抖动 1，10 位以上 0 |
| 2 | `OVL_CTRL`（`0x600`） | bit(VP 号) | 1 | 0 |
| 3 | 本 VP 的 `DSP_BG` | 整字 | `0x20010200`（10 位分量：Y = 64、Cb = Cr = 512；8 位等效值是 16 与 128） | 0 |
| 4 | 本口的窗口：每次按整张写表打开或重写时 | Esmart `CTRL0` bit1 与 `[3:2]`；Cluster `WIN_CTRL0` bit9 与 `[11:10]` | R2Y = 1，CSC = 1（BT709L）或 3（BT2020） | R2Y = 0；Esmart 的 CSC 取写表的 BT709L，Cluster 的 CSC 清 0 |
| 5 | 本 VP 的 `DSP_CLK_CTRL`（VP 基址 + `0x0C`） | `[1:0]` core 分频 | 4:2:0：1（log2(2)，dclk 是像素时钟的一半）；4:4:4 与 4:2:2：2（与 RGB 相同） | 2 |
| 6 | VO GRF 的 `CON3`（端口 0）/ `CON6`（端口 1） | `[3:0]` 编码 | 1（4:2:2）、2（4:4:4）或 3（4:2:0） | 0 |
| 7 | AVI 数据字节 1 | `[6:5]` Y1:Y0 | 01（4:2:2）、10（4:4:4）或 11（4:2:0） | 00 |

- 第 1～3 与第 5 笔随 VP 时序一起写、同一笔 `CFG_DONE` 提交，`DSP_CTRL` 只写一笔整字（两个口都在 `RkgDispVpLightUp`）。点亮序列里读 EDID 改了位深时由 `RkgDispVpYuvVpSet` 补写：`DSP_CTRL` 与第 2、3、5 笔（`RkgDispCalcYuvVpWrites`）都按软件寄存器缓存里最后写入的值比较，相同的不写；四笔都没变时连 `CFG_DONE` 也不发。
- 第 4 笔由 `RkgDispCalcYuvWinWrite` 给出，由 `RkgDispCalcWinTableYuv` 并进窗口自己整张写表的 `CTRL0`（Cluster 是 `WIN_CTRL0` 的最后一笔）：第一个口的桌面整张表（每帧翻页写）、第二个口的桌面绑定、两个口的光标绑定与叠加窗口的写表都这样写。整张表连转换位一笔定下，编码取 `Wire.Port[]`，不记进入前值：编码一变就走换模式，窗口随之按整张表重开。
- 第 6、7 笔随控制器配置 `RkgDispHdmiQpCtrlConfig` 写：GRF 的 `[3:0]` 编码与 `[7:4]` 位深（按 `RkgDispCalcWirePhyBpc`，4:2:2 恒为 8），AVI 的 Y 字段。控制器配置写成之后，本口实际出的编码与位深记进 `Disp->Output.Wire.Port[]`——这是唯一的一份记录，提交比较、诊断查询、第一个口的音频与只换内容类型时的 AVI 重建都读它。
- PHY 码率与链路计划按这一次的编码与位深算（`RkgDispCalcWirePhyRateKhz`、`RkgDispCalcLinkPlanWire`）：8 位 4:2:0 的字符率是一半，4K60 的 297 MHz 不开扰码；10 位 4K60 是 371.25 MHz，要扰码。
- CSC 模式取输出色彩空间：`G22_P709` 用 BT709L（1），`G2084_P2020` 用 BT2020（3）。`RkgDispCalcYuvCsc` 给这个映射。
- 同一次提交已经通过 pending 记录读到本次编码，换模式序列直接按它写。
- 窗口的 R2Y/CSC 写入在读回里比对：窗口绑定与光标绑定按写组逐笔读回，`CTRL0` 那一笔的预期值就是并入转换位之后的整字。
- 撤回第二个口时第 1、2、3、5 笔不写回：下一次点亮按当时的编码整字写这四项（4:2:0 把 core 分频改成 1 之后，下一次 RGB 点亮写回 2）。第一个口按接管快照写回（见下一节）。窗口的转换位不写回：关着的窗口不参与合成，下一次打开时整张写表连转换位一起写。
- 实际线路位深按"字符率与位深"一节取：记录有效时就是 `Tgt[].SetTimingBits`，换模式时按它写 PHY 码率与 GRF 的 `[7:4]`。

## 编码与位深变化按换模式处理

Linux 把输出格式、位深与量化范围的变化都当作模式变化，走整次停用与启用 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/display/drm_hdmi_state_helper.c:917-927]。本驱动同样处理：

- 提交比较时序之外，再比"这一次要出的编码与位深"（目标记录与位深策略，`RkgDispModeWireSame`，与点亮序列同一份口径）与 `Disp->Output.Wire.Port[]`。不同就当作时序不同，经换模式入口按同一个模式整次重做；第一个口"沿用固件时序"那一档同样要线路格式相同（固件只出 RGB 8 位）。日志写一行 `the wire format changes (… -> …)`。
- 同一模式内不再现场切换线路格式：没有半组状态，也没有要自带的回滚、记录与读回探测。
- 目标 2（DP0）的换模式比较与视频端口按编码输出的取值见 [DP 线路格式与 HDR 信令](../../../usbc-dp/output/wire-hdr/README.md)。

## 第一个口的写回

第一个口的快照项表含 VO1_GRF `CON3 [7:0]`（编码与位深，`RKG_DISP_VO_GRF_CON3_OFF`），停止设备、换模式失败写回、10 秒重写回与唤醒写回（`RkgDispModeRestoreBody` 的四个调用方）按快照值无条件写回，与 VP2、AVI 同一次写回回到固件的 RGB 8 位，不按编码记录判断（记录在控制器配置写过 GRF 之后失败时可能没有更新）。写回快照之后 `Disp->Output.Wire.Port[0]` 记成"本驱动没写过"（读的一侧按 RGB 8 位取）。开发板实测：把第一个口切到 yuv422 之后 `vo_con 0x0c` 读回 `0x00002e01`（`[3:0]` = 1）；写回按快照值 `0x00002e00` 还原。

- 写回快照时序那一档另清本 VP 的 `OVL_CTRL` 位（只在它开着时写），与项表同一笔 `CFG_DONE` 提交。
- 保持当前模式那一档（当前显示器承受不了快照时序）不写项表、不动 `OVL_CTRL`：按进写回之前的生效模式重走点亮序列，编码、位深、`OVL_CTRL` 本 VP 位、链路与音频都由点亮序列按那一组写。
- 写回快照那一档之后的链路设置由 `RkgDispCalcPort0WbLinkPlan`（内部是 `RkgDispCalcLinkPlanWire`）按快照时钟与 8 位 RGB 算，写回判定只决定 SCDC 声明；音频按同一份字符率配置。固件时序保持不动的那一支（没有生效模式且 PHY0 没被写过）取当前的编码与位深，没有生效时钟时不设链路。

## 离开 YCbCr 之后的还原

第二个口的 VP 级四项（`DSP_CTRL`、`OVL_CTRL` 的本 VP 位、`DSP_BG`、`DSP_CLK_CTRL` 的 core 分频）不记进入前值。上一会话把口留在 YCbCr 上（驱动重启没有经过停止写回，或停止时端口已在待机）之后，硬件上的残留值是 `dsp_ctrl` `0x8000800e`（4:2:0：standby、R2Y 置起、`OUT_MODE` = 0xE）、`0x80008009`（4:2:2）或 `0x0000860f`（4:4:4：R2Y 与两位交换置起），`ovl_ctrl` 的本 VP 位与 `dsp_bg` 的 `0x20010200`（开发板实测）。下一次点亮按这一次的编码整字写这四项，残留被直接盖掉，不另判残留、不写回进入前值。

残留没被盖掉时的现象是显示器约每 18 秒断开重连一次（记录、控制器与 AVI 都是 RGB，而视频端口还按 YCbCr 合成与采样输出，显示器按 AVI 的 RGB 解不出画面，拉低 HPD 让源端重新初始化链路；间隔是显示器固件自己的重试周期）。厂商内核每次换模式整组写 `DSP_CTRL` 的 `out_mode` 与合成位，不存在"进入前值" `[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:12194-12216、:11226-11240]`；主线同样在启用时从 0 拼出 `DSP_CTRL`、停用只写 standby `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1033-1044、1846-1856、1945-1947]`。

## 日志

两个口的模式表各在每条模式后加一段 `wire rgb 0x.. yuv444 0x.. yuv422 0x.. yuv420 0x..`，数值是这一组里置位的位深标志（已按锁相环表去掉没有参数的位深）。两个口的逐条日志都在表变化时（含第一次、换了显示器）写。

点亮、换模式与显示器电源恢复各写一行 `disp.mode: port <p> wire depth: <b> bit (<来源>: <原因>), encoding <e>, char <c> khz, tmds <t> khz`；第一个口沿用固件时序的那一次提交（启动后第一次提交，或换模式失败写回之后）不经点亮，也补写同一格式的一行，取值是正在出的线路格式。来源是 `selected by the os`（`SetTimingBits`）或 `deep color policy`（策略的原因名，锁相环没有 10 位参数时写 `no pll parameters for the 10-bit rate, 8 bit`）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 能力按厂商驱动的模式能力：4:4:4 10 位要 `DC_Y444` 与 `DC_30BIT`，4:2:2 各位深一起报，12 位的 RGB、4:4:4、4:2:0 不报 | 同一控制器的厂商驱动就是这样报的；4:2:2 的各位深是同一个字符率；PHY 的位深只配 8 或 10 | 4:4:4 10 位只看链路上限；4:2:2 按 2/3 的规范字符率逐档判 | [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2700-2705、3228-3311] |
| 开关按“只报一种 YCbCr”实现 | 联合体没有编码偏好字段，减少报出的编码是驱动能影响系统选择的唯一手段 | 另立字段表达偏好（SDK 没有这个字段） | `[SDK: d3dkmdt.h:593-607]` |
| 4:2:0 的位只在 `SetTimings` 非 0 时报 | 旧入口不传线路格式，驱动只能出 RGB；报出来只会让系统选一个出不来的编码 | 两种入口都报 4:2:0 | 维护者决定 |
| 开关 `WireFormat` = 1、2、3 时，上报所选编码的模式把 RGB、其余 YCbCr 编码与 4:2:0 置 0，只留所选的一组 | 联合体没有编码偏好字段，系统在有 RGB 时总选 RGB，留着 RGB 上板验不到所选编码的输出；没有所选编码的模式照旧报 RGB，桌面仍能点亮；这个开关只用于测试，缺省 0 不变 | 只置 0 其余 YCbCr 编码，保留 RGB | `[SDK: d3dkmdt.h:593-607]`、维护者决定 |
| Y420CMDB 的模式在 RGB/444/422 之外加 4:2:0；Y420VDB 的模式只报 4:2:0 | 前者也能用 RGB 出图，后者按标准只能用 4:2:0 | 两种都只报 4:2:0 | CTA-861 与 `[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5308-5351]` |
| 逐条日志只在表的内容变了时写 | 系统开机后短时间内会枚举多次，内容不变时不重复写入；换了显示器时要再写一次 | 每次枚举都写；只在第一次建表时写 | 维护者决定 |
| 4:2:0 改 `OUT_MODE` 与 `DSP_CLK_CTRL` 的 core 分频，PHY 重锁半速 | 4:2:0 的 dclk 是像素时钟的一半，只改 `OUT_MODE` 会让时序与时钟对不上；PHY 的锁相环在半速码率上有现成表项，不改表 | 改 CRU 的 dclk 时钟源或分频；改 PHY 的锁相环表 | [platform.md › 4:2:0 的写入序列](platform.md#4:2:0%20的写入序列) |
| 字符率只有一个函数，4:2:2 恒等于像素时钟 | 控制器与厂商胶层对 4:2:2 不乘位深；模式表、链路计划、PHY、音频与诊断用两套口径时会互相对不上（开发板实测 99 000 与 148 500 并存） | 模式表按 2/3 的规范值、链路按像素时钟两套口径 | `[参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2551-2572]`、`[参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2434-2440]`、开发板实测 |
| 新接口的线路位深取系统选定的值，所有编码都一样 | 系统只选一位作为编码与位深，点亮按别的口径取位深会与系统记下的不一致 | 只对 4:2:0 取系统的位深，其余编码按驱动的策略 | [SDK: shared/d3dkmdt.h:586-590]、[参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2659-2661] |
| VP 级四项每次点亮按编码整字写，撤回不写回 | 参考按状态整字算；记进入前值的做法在驱动重载后会把硬件残留当成进入前值，两边一直对不上 | 记进入前值、判残留、撤回写回 | 开发板实测（`dsp_ctrl` `0x8000800e` / `ovl_ctrl` bit1 残留）、`[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:11226-11240]` |
| 编码或位深变化按换模式整次重做，编码与位深只记 `Disp->Output.Wire.Port[]` 一份 | 参考把输出格式与位深的变化当作模式变化；现场切换要自带回滚、记录与读回探测，错误路径留下半组状态（PHY 已在新码率而 VP、GRF 还是旧编码） | 同一模式内现场切换（PHY → VP → 窗口 → GRF → AVI），另记“最近写进硬件的编码”并在驱动重启后读回 GRF 核对 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/display/drm_hdmi_state_helper.c:917-927] |
| 第一个口的 VO1_GRF `CON3 [7:0]` 进快照项表，按快照值写回 | 控制器配置写过 GRF 之后失败时编码记录没有更新，按记录判断会漏写；位深 `[7:4]` 也要回到固件的值 | 按编码记录判断，只写回 `[3:0]` | 开发板实测 `vo_con 0x0c` 读回 `0x00002e01` |
| 4:2:0 与其余编码共用同一份窗口写表 | 窗口只做 RGB 转 YUV 与 CSC，4:2:0 的色度抽样在视频端口出口完成 | 给 4:2:0 另写一套窗口位 | [platform.md](platform.md) |

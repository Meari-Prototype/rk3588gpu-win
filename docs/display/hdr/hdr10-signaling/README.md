---
id: DSP-HDR-HDR10
title: HDR10 信令
paths:
  - driver/dispout_regs.h
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_mode_k.h
  - driver/dispout_calc.h
  - driver/dispout_calc_decls.h
  - driver/dispout_calc.c
  - driver/dispout_core.c
  - driver/dispout_flip.c
  - driver/dispout_hdmiqp.c
  - driver/dispout_mode.c
  - driver/qai.c
  - driver/dispout_vidpn.c
  - driver/dispout_edid.c
  - driver/dispout_edid.h
  - tools/board/advcolor.ps1
  - test/hosttest_disp.c
  - test/edid_test.c
---
# HDR10 信令

发 HDR 静态元数据信息帧，线路色彩空间用 BT.2020 与 ST2084。开关 `HdrCaps` 缺省为 1，注册表写 0 关闭。开关为 1 时驱动向系统声明 10 位 ARGB 扫描能力，并按 EDID 报 `MonitorLinkInfo` 的链路能力位（位 1 广色域、位 2 HDR），供 Windows 判定显示器能否启用 HDR。时序提交收到输出色彩空间 `G2084_P2020`（12）时在提交成功后重写 AVI（带 BT.2020 色度）并发 DRM 静态元数据信息帧，色彩空间回到 0 时停发；点亮、换模式与显示器电源恢复也按目标记录带色度并重发信息帧。开关不改 `WireFormat`：各编码的位深按 EDID 与链路上限报，线路位深由系统选定；HDR 能用的目标的源模式集另报一份 31 的源模式，供系统打开 HDR 时选中 10 位源模式。

目标 2（USB-C 的 DP 输出）的 HDR 信令经 DP 的 VSC SDP 与 HDR 静态元数据 SDP（组 2）发出，见 [DP 线路格式与 HDR 信令](../../../usbc-dp/output/wire-hdr/README.md)。

HDR10 输出另有三个前提：

- `DxgkDdiSetTimingsFromVidPn` 挂着（开关 `SetTimings`，缺省 1）。系统只经这个入口下发 `G2084_P2020`；`SetTimings` 写 0 时驱动把 `HdrCaps` 按 0 处理，启动日志写出原因。
- 桌面按 AFBC 扫描（[AFBC 主表面](../../../d3d-umd/present/afbc-primary/README.md)，缺省打开）。内核驱动读不到 D3D 用户态驱动的关闭开关：关闭 AFBC 时要同时把 `HdrCaps` 写为 0，否则系统能打开 HDR，而 10 位桌面扫描不出来。
- 显示器的 EDID 有 HDR 静态元数据块。没有这个块的显示器（开发板上的 Linkr 采集器）链路能力位 2 为 0，系统不显示 HDR 开关。

## 职责

- 读开关 `HdrCaps`（`Parameters\HdrCaps`，`REG_DWORD`，缺省 1）：显示上下文建立时与其它显示开关一起读一次，按原值读、不归一，只有 1 打开。读到的值经纯函数 `RkgDispCalcHdrCapsEffective` 定有效值：开关为 1 而 `DxgkDdiSetTimingsFromVidPn` 没挂（`SetTimings` 写 0）或 `GpuDisplay` 为 0 时按 0 处理。上下文里记有效值，下面各项都读它。启动日志写取值、来源、要报的位与结论，见"日志行"。
- 显示能力扩展结构（查询类型 16，`DXGK_DISPLAY_DRIVERCAPS_EXTENSION`）：有效值为 1 时置 `HdrARGB10ScanoutSupport`（2.5 段，位值 `0x8`）；接口级别 2.7 及以上另置 `Hdr10MetadataSupport`（2.7 段，位值 `0x10`）。有效值不为 1 时整块全 0。`HdrFP16ScanoutSupport` 恒为 0：硬件扫不了 FP16。
- 记录并执行系统送来的输出色彩空间：`DxgkDdiSetTimingsFromVidPn` 收到 `G2084_P2020`（12）且提交本体成功之后，若该目标的色彩空间在 0 与 12 之间变了，就在 `Disp->Lock` 下对该口重写 AVI（带 BT.2020 色度）并开信息帧（用该源待写槽里的元数据，没有时发缺省帧）；回到 0 时清 AVI 的 C 与 EC 并停信息帧。复制模式与第一个口在 `FirstPortModeset` = 0 时按"色彩空间不支持"回 `0xD`，不写硬件。点亮、换模式与显示器电源恢复按目标记录带色度，HDR 开着时重发信息帧。
- 色彩空间切换时这个口没点亮或显示器关着（`PortPowerOff` 非 0，含恢复接管重做失败后等重试）：只记录，不写硬件。第一个口关着时 PHY0 在复位里、没有像素时钟，第二个口已撤回；唤醒的换模式或点亮按记录写 AVI 的色度并发信息帧。能不能现在写由纯函数 `RkgDispCalcHdrSwitchGate` 判，热插拔线程每一拍重写信息帧（`RkgDispHdmiQpDrmTick`）用同一个判定。AVI 的重写被控制器时钟守卫跳过时按没有切换报（`NOT switched`）。
- 开关 `HdrCaps` 的有效值为 1 时，`UpdateMonitorLinkInfo` 按该目标 EDID 里的色度数据块与 HDR 静态元数据块报 `MonitorLinkInfo.Capabilities` 的位 1（`WideColorSpace`）与位 2（`HighColorSpace`），判定见 [design](design.md)；有效值不为 1 时整字段报 0。
- 开关 `HdrCaps` 的有效值为 1 时另应答 `QueryAdapterInfo` 类型 19（`DXGKQAITYPE_QUERYCOLORIMETRYOVERRIDES`）：按目标 EDID 报 `DXGK_COLORIMETRY` 的原色、三档亮度、线路位深与 BT.2020/ST2084 位。系统在生成模式表之前就来查询这个类型；应答只按缓存里的 EDID 字节解析（与建模式表同一个纯函数），不要求解析结果已经写进目标。字段来源与拒绝规则见 [design](design.md) 的"类型 19 的应答"。有效值不为 1 时这个类型按未知类型拒绝（`STATUS_NOT_SUPPORTED`）。
- 只读核对：`tools/board/advcolor.ps1` 逐目标读 Windows 的高级颜色状态（`GET_ADVANCED_COLOR_INFO`，Windows 11 另读 `GET_ADVANCED_COLOR_INFO_2`），据此判断系统是否接受这台显示器支持 HDR。

## 边界

- 能力位只声明扫描能力，不等于驱动能发 HDR10 信令。类型 16 的扩展位不进入系统对高级颜色与 HDR 的判定；改变 `advcolor.ps1` 读数的是链路能力位（开关 1 时，见下面的"系统要求"）。
- `UpdateMonitorLinkInfo` 的链路能力位只在开关 `HdrCaps` 的有效值恰为 1 时按 EDID 报（`driver/dispout_vidpn.c` 的 `RkgDispUpdateMonitorLinkInfo`）；写 0（含 2 等其它值）时 `MonitorLinkInfo.Capabilities` 整字段清零，`DitheringSupport` 任何开关取值下都按现状报。系统判定读的正是这两个字段，见"系统要求"。
- 链路能力位的判定只读 EDID 解析出的色度数据块与 HDR 静态元数据块字段（`RKG_DISP_EDID_INFO`，补读见 `driver/dispout_edid.c`）；块的完整解析口径（VIC、深色位、链路上限）归 [EDID 读取与解析](../../monitors/edid/README.md)。
- 目标模式集随 `HdrCaps` 变化一处：HDR 能用的目标的源模式集另报一份 31 的源模式（归 [10 位主表面扫描](../argb10-scanout/README.md)）。目标模式的线路格式不随它变（归 [YCbCr 线路格式](../wire-format/README.md)）。有效值不为 1 时模式表由 `DeepColor`、`WireFormat`、EDID 与链路上限定。
- `HdrCaps` 不改变输出位深开关 `DeepColor`。RGB 10 位报不报由 [输出位深](../../color/deep-color/README.md)的策略定：`DeepColor` 为缺省值 1 时，显示器声明 `DC_30BIT` 且码率不超限的模式报 RGB 10 位，HDR 输出走 10 位线路；`DeepColor` 写 0 时不报，HDR 输出保持 8 位线路，10 位扫描经抖动降到 8 位（与码率容不下 10 位的 4K60 同一条路），启动日志另写一行说明。
- 对不报 HDR 的显示器（EDID 没有 HDR 静态元数据块），`HdrCaps` 为 1 与为 0 的差别只有两处，输出都不变：链路能力位的日志行换成带两个块判定的那一种（能力位仍是 0）；类型 19 返回成功、整份 0（系统约定全 0 表示不覆盖），不再按未知类型拒绝。
- 输出色彩空间的接收与校验归[时序提交新接口](../../topology/set-timings/README.md)（`DSP-TOP-STIM`）；本模块写收到 `G2084_P2020` 时的切换动作与"已切换"一行，不改变校验结果。复制模式与第一个口归固件的拒绝由时序提交的纯函数判（`RkgDispCalcSetTimingPaths` 的 `Copy` 与 `FirstPortModeset` 输入）。
- 静态元数据信息帧的写入口是 `RkgDispHdmiQpDrmFrameSet`，时序提交与点亮、换模式、显示器电源恢复都已接到它；第 3 版设扫描地址带来的 `pHDRMetaData` 由翻页路径拷进源待写槽并加序号，热插拔线程每一拍按序号重写信息帧（`RkgDispHdmiQpDrmTick`，只持 `Disp->Lock`，不拿 `DdcLock`）。写失败记"已试"、同一序号不再每拍重试；控制器时钟守卫跳过时不记"已试"，下一拍重发，守卫的 `W` 行按（口，序号）只写一次。EDID 的读取与解析归 [EDID 读取与解析](../../monitors/edid/README.md)。

## 系统要求

系统对 `GET_ADVANCED_COLOR_INFO`（类型 9）与 Windows 11 另读的 `GET_ADVANCED_COLOR_INFO_2`（类型 15）的判定，读的是 `DxgkDdiUpdateMonitorLinkInfo` 报的 `MonitorLinkInfo`，不是本模块置的显示能力扩展位。函数、地址与每个条件的数据来源见 [EXT-DXG 的高级颜色与 HDR 的判定](../../../external/dxgkrnl/advanced-color.md)。条件逐条如下：

| 条件 | 数据来源 | 本驱动现在满足与否 |
|---|---|---|
| `MonitorLinkInfo.Capabilities` 位 2（`HighColorSpace`，`0x4`） | `UpdateMonitorLinkInfo` | 开关 `HdrCaps` 为 1（缺省）时按 EDID 报：HDR 静态元数据块声明 ST2084 或 HDR 传统 gamma 就置位（Pixio 置、Linkr 不置）；开关写 0 时 `RkgDispUpdateMonitorLinkInfo` 把 `Capabilities.Value` 整体清零（`driver/dispout_vidpn.c`），板上报 `link info: target N caps 0` |
| `MonitorLinkInfo.Capabilities` 位 1（`WideColorSpace`，`0x2`） | 同上 | 同上：开关 1 时色度数据块声明 BT.2020 或 xvYCC 就置位（Pixio 置、Linkr 不置）；开关写 0 时清零 |
| 显示器描述符声明广色域原色（x,vY/BT.2020） | 系统按 EDID 自行解析 | Pixio 满足：EDID 基本块的原色坐标不是 sRGB 标准值（按 EDID 1.4 的编码解出红 0.673/0.314、绿 0.270/0.641、蓝 0.147/0.035，约 DCI-P3，白点 ≈ D65；开发板实测的 EDID 字节，解析是纯算术），CTA 色度数据块又声明三种 BT.2020——两种读法都置位。Linkr 不满足（基本块近 sRGB，CTA 没有色度块） |
| 描述符声明 HDR 传递特性（ST2084 或 HDR 静态元数据） | 同上 | Pixio 满足，Linkr 不满足 |
| 系统侧驱动色彩对象的标志（[EXT-DXG](../../../external/dxgkrnl/advanced-color.md) 的广色域第三个条件） | 系统对驱动色彩能力登记的对象，来源未核实；驱动可见的对应项是 `QueryAdapterInfo` 类型 19（`DXGKQAITYPE_QUERYCOLORIMETRYOVERRIDES`，入参只有目标号，应答 `DXGK_COLORIMETRY`：原色坐标、三档亮度、各线路格式的位深与 BT.2020/ST2084 标准色度位 [SDK: d3dkmddi.h:1828、2873-2891、2935]） | 已应答：`HdrCaps` 为 1 时按目标 EDID 填 `DXGK_COLORIMETRY`（`driver/qai.c`，字段由 [design](design.md) 的"类型 19 的应答"一节的纯函数算）；开关写 0 时按未知类型回 `STATUS_NOT_SUPPORTED`（开发板实测开关为 0 时 `qai unknown types: QUERYCOLORIMETRYOVERRIDES(19)=2`）。这一条满足后 `wideColorSupported` 仍为 0，原因在另一条门槛，见表下第三条 |
| 目标独占一个源（复制模式的从目标不满足） | 系统的客户端 VidPn 拓扑 | 扩展模式下满足 |
| 策略允许此目标开 HDR | 系统的全局开关与拓扑检查 | 满足（板上读数 `limitedByPolicy=0`） |
| 目标模式的线路格式位深照实报 | 模式集 | 已报，归 [YCbCr 线路格式](../wire-format/README.md)；板上 `bitsPerColorChannel=8`、`colorEncoding=RGB(0)` 与系统选中的模式一致 |

- 类型 16（`DISPLAY_DRIVERCAPS_EXTENSION`）的 `HdrARGB10ScanoutSupport` 与 `Hdr10MetadataSupport` 两位本身不在判定链里：改变 `advcolor.ps1` 读数的是同一开关接的另一条线——`MonitorLinkInfo.Capabilities` 位 1/位 2（见上表）。板上对照（开发板实测，2026-11-03，只置扩展位、未接链路能力位时）：扩展位报 `0x18`，两个类型的读数仍是全 0。
- 驱动侧已补上 `MonitorLinkInfo.Capabilities` 两位：`driver/dispout_vidpn.c` 的 `RkgDispUpdateMonitorLinkInfo` 在开关 1 时按 EDID 置位——色度数据块声明广色域原色（BT.2020 或 xvYCC）报位 1，HDR 静态元数据块声明 ST2084 或 HDR gamma 报位 2，都没有不报；`DitheringSupport` 维持现状。
- 开发板实测（`HdrCaps` 为 1，`advcolor.ps1` 逐目标读数）：Pixio `supported=1`、`hdrSupported=1`、`wideColorSupported=0`、`hdrUserEnabled=0`；Linkr 三个读数全 0。`hdrSupported=1` 说明位 2（报 `0x6`，位 1 与位 2 都在）已送达、描述符已就绪且解析出 ST2084。`wideColorSupported` 为 0 的原因已查明：广色域的三条门槛中，系统还要求 `ColorTransformCaps` 的位 3，本硬件报不了这一位，见[自动颜色管理的平台事实](../auto-color/platform.md)。它不影响 HDR10：打开 HDR 只看 `hdrSupported`。
- 系统在生成模式表之前就查询类型 19：DDC 写缓存的同一处已解析一次，存下能力与模式列表，类型 19 只读这一份，不再解析字节（见 [design](design.md) 的"类型 19 的应答"）。

## 开关与能力位

| `HdrCaps` | 接口 2.5～2.6 | 接口 2.7 及以上 | `MonitorLinkInfo` 能力位 |
|---|---|---|---|
| 0（注册表写 0） | `0x0` | `0x0` | `0x0` |
| 1（没写时的缺省） | `0x8`（只有 `HdrARGB10ScanoutSupport`） | `0x18`（另加 `Hdr10MetadataSupport`） | 按 EDID 报：位 1（色度块声明 BT.2020 或 xvYCC）与位 2（HDR 静态元数据块声明 ST2084 或 HDR gamma）；两台开发板显示器实测 Pixio 报 `0x6`、Linkr 报 `0x0` |
| 其它值 | 按 0 | 按 0 | `0x0`（按原值读，只有 1 生效） |

- 开关按原值读，不做归一：只有 1 报位，其它值（包括 2）一位都不报，与上表的“其它值”一致。改后要重启 GPU 设备。
- 表里的 `HdrCaps` 是有效值。开关与另两个开关的关系由 `RkgDispCreate` 定：

  | 情形 | 处理 | 理由 |
  |---|---|---|
  | `HdrCaps` 为 1，`SetTimings` 写 0（`DxgkDdiSetTimingsFromVidPn` 没挂） | 有效值按 0：上表各项都不报，`WireFormat` 不改；启动日志写一行 `W` | 系统只经新入口下发 `G2084_P2020`。没挂时仍报 HDR 能力，系统会显示一个打不开的 HDR 开关 |
  | `HdrCaps` 为 1，`GpuDisplay` 为 0 | 有效值按 0，不写日志 | 显示 DDI 没挂，开关没读注册表 |
  | `HdrCaps` 为 1，`WireFormat` 为任意值 | `WireFormat` 不改，各编码的位深按 EDID 与链路上限报 | 线路位深由系统在 `SelectedWireFormat` 里选定，见 [YCbCr 线路格式的设计](../wire-format/design.md) |
  | `HdrCaps` 为 1，`DeepColor` 写 0 | `DeepColor` 不改，仍是 0；启动日志另写一行 | `DeepColor` 写 0 是 10 位输出的回退手段，`HdrCaps` 缺省为 1 之后若把它改回 1，这个回退就失效 |

- 回退一项功能时要一起写的开关：回退时序提交新接口（`SetTimings` = 0）时 `HdrCaps` 由驱动按 0 处理，不用另写；关闭 AFBC 主表面时要同时写 `HdrCaps` = 0。
- 驱动现在的编译级别是 2.7、2.9、3.0、3.1、3.2，实际只会落到第三列；第二列（接口 2.5～2.6）只用于单测，因为低级别的头文件里没有 `Hdr10MetadataSupport` 这个字段。
- 判定的纯函数是 `RkgDispCalcHdrCapsEffective`（有效值）与 `RkgDispCalcHdrCaps`（类型 16 的两位），都在 `driver/dispout_calc.c`；应答与启动日志取同一份结果。缺省值常量 `RKG_DISP_DEF_HDR_CAPS` 在 `driver/dispout_regs.h`，驱动与主机单测引用同一个。

## 日志行

| 行 | 含义 |
|---|---|
| `disp: HdrCaps <值> (<来源>): display driver caps extension bits 0x… (HdrARGB10ScanoutSupport <0\|1>, Hdr10MetadataSupport <0\|1>); the hdr10 output path is on: output color space 12 rewrites the avi with bt2020 and sends the drm metadata info frame` | 显示上下文建立时一行（有效值为 1）：开关值、来源（`default` 或 `registry`）、按编译级别要报的位与两位的名称。`GpuDisplay` 为 0 时不写。 |
| `disp: HdrCaps <值> (<来源>): display driver caps extension bits 0x00000000 (HdrARGB10ScanoutSupport 0, Hdr10MetadataSupport 0); the hdr10 output path (metadata info frame, bt2020/st2084) stays off` | 开关不为 1（注册表写 0 或其它值）时的同一行：写明关掉的是 HDR10 的输出通路。 |
| `disp: HdrCaps 1 (<来源>) ignored, treated as 0: DxgkDdiSetTimingsFromVidPn is not hooked (SetTimings 0), so the system cannot set the hdr color space; display driver caps extension bits 0x00000000, the hdr10 output path (metadata info frame, bt2020/st2084) stays off` | `W`。开关为 1 而新入口没挂时代替上面两行：开关原值与来源、有效值、`SetTimings` 的取值、要报的位与结论。 |
| `disp: DeepColor 0 (registry) with HdrCaps 1: hdr output keeps an 8-bit wire, a 10-bit scan is dithered` | `HdrCaps` 的有效值为 1 而 `DeepColor` 由注册表写 0 时，在 `disp: DeepColor 0 (registry): …` 之后另写的一行。 |
| `disp.vidpn: link info: target <n> caps 0x…, wide color <yes\|no> (colorimetry block <0\|1>: bt2020 <0\|1> xvycc <0\|1>), hdr <yes\|no> (hdr static metadata block <0\|1>: st2084 <0\|1> hdr gamma <0\|1>), dithering rgb 8bpc <supported\|no> (<次数> so far)` | 开关 `HdrCaps` = 1 时 `UpdateMonitorLinkInfo` 一行：目标、色度块与 HDR 静态元数据块各自的判定与最终能力位。同一目标同一结果只写全一次，之后只计数，结果变化时再写全。接口 2.4 以下的分支没有 dithering 尾巴。 |
| `disp.vidpn: link info: target <n> caps 0, dithering rgb 8bpc <supported\|no>` | 开关不为 1 时的同一 DDI 的一行，与没有这个开关时逐字节相同（接口 2.4 以下是 `link info: target <n> caps 0`）。 |
| `disp.vidpn: set timings: target <n> output color space <旧> -> <新> (<G2084_P2020\|G22_P709>): <switched\|deferred to the next lightup\|deferred to the wake-up (the display is off)\|NOT switched>; avi <rewritten\|rewrite skipped (controller clocks off)\|rewrite failed\|port not lit, deferred to the next lightup\|display off, deferred to the wake-up mode set> (colorimetry <0\|1>), drm infoframe <on\|off\|deferred\|write failed\|not attempted> (pkt_en <0\|1>, seq <n>), wire <编码> <位深>-bit` | 提交本体成功之后，某目标的输出色彩空间在 0 与 12 之间变了时一行：目标、方向、AVI 的结果与最后写成的色度、信息帧的在发与否与序号、线路编码与位深。端口没点亮时写 `deferred to the next lightup`，显示器关着时写 `deferred to the wake-up (the display is off)`，两种都不写硬件，记录留给点亮或唤醒。AVI 没有写成（失败，或被控制器时钟守卫跳过）时是 `NOT switched`，级别 `W`。 |
| `disp.flip: source <n> hdr metadata refused: type <t> size <s> (<原因>), <次数> so far` | 第 3 版设扫描地址带来的 `pHDRMetaData` 收不下时一行：源、`Type`、`Size`、原因名（`RkgDispHdmiQpHdrMetaName`）与这一原因的累计次数。同一源同一原因只写第一次，之后只计数。 |
| `disp.hdmi port <n> drm infoframe guard: controller clocks off; the pending metadata seq <seq> is retried every tick until the clocks are on (this seq is logged once, later skips are counted)` | `W`。热插拔线程重写信息帧时被控制器时钟守卫跳过：这一序号不记"已试"，下一拍按同一序号重试；同一（口，序号）只写一次，之后的跳过只计数。`RkgDispHdmiQpDrmFrameSet` 自己的守卫行（`… cmu_status 0x… , clocks off …`）在热插拔线程这条路上降为 `D`。 |
| `disp.hdmi port <n> drm infoframe: metadata seq <seq> written after <k> guard skip(s)` | `I`。同一口在前面若干拍被守卫跳过后写成了：序号与累计跳过次数，写后计数清零。 |
| `qai: type 19 (QUERYCOLORIMETRYOVERRIDES) in 4 out 52 -> 0x00000000` | `HdrCaps` = 1 时类型 19 的应答行（每次一行，与其它查询类型同一格式）：入参 4 字节（目标号）、出参 52 字节（`DXGK_COLORIMETRY`）。没有可报的覆盖时出参全 0，状态仍是成功。 |
| `qai:   QUERYCOLORIMETRYOVERRIDES: target <n> refused (in <a> out <b> bytes, need 4/52, Tgt[].EdidValid <v> EdidLen <l>): <原因>; the same target and reason is only counted after this line` | 类型 19 拒绝时的一行：目标号、入参/出参长度、需要的长度、缓存的两个判定字段与原因（没有显示上下文、入参不足、出参不足、目标号越界、该目标的 EDID 缓存为空或长度不符）。只有缓存那一条写 `Tgt[].EdidValid` 与 `EdidLen`；其余原因的行在 `52)` 之后直接是原因。同一目标同一原因只写第一次，之后只由 `Diag.Qai` 的计数体现。 |
| `qai:   QUERYCOLORIMETRYOVERRIDES: target <n> nothing to report (in <a> out <b> bytes, need 4/52): the edid has no hdr static metadata block, …; …` | EDID 有效但报不出覆盖（第一个口的 Linkr）时的一行：应答仍是成功、整份 0。同一目标同一原因只写第一次。 |

- 能力位只在类型 16 的应答里变化；查询日志沿用 `qai: type 16 (DISPLAY_DRIVERCAPS_EXTENSION) …`。类型 19 是另一个查询（每个活动目标一次），只登记色度覆盖，不改变类型 16 的位、不打开 HDR 输出，日志沿用 `qai: type 19 (QUERYCOLORIMETRYOVERRIDES) …`。
- `advcolor.ps1` 读到的开关状态由系统给，驱动不写；读数与驱动的日志对照着判。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_regs.h` | 开关的缺省值 `RKG_DISP_DEF_HDR_CAPS`、有效值的原因码 `RKG_DISP_HDR_EFF_*`、色彩空间切换的结果码 `RKG_DISP_HDR_SWITCH_*` |
| `driver/dispout.h` | 开关名；纯函数的原型在生成的 `driver/dispout_calc_decls.h`（由 `driver/dispout_calc.h` 包含） |
| `driver/dispout_state.h` | 上下文的 `HdrCaps` 字段（有效值，`RKG_DISP` 的 `Output.HdrCaps`）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_mode_k.h` | 类型 16 两位的位值 `RKG_DISP_HDR_CAP_*`、链路能力位（位 1/位 2）的位值 `RKG_DISP_MLINK_CAP_*`；只经 `driver/dispout.h` 包含 |
| `driver/dispout_calc.c` | 纯函数 `RkgDispCalcHdrCapsEffective`：开关原值、`GpuDisplay` 与新入口挂没挂定有效值；`RkgDispCalcHdrCaps`：按编译级别与有效值算类型 16 要报的位；`RkgDispCalcMonitorLinkCaps`：按 EDID 的两个块算链路能力位；`RkgDispCalcHdrSwitchGate`：色彩空间切换后这个口能不能现在写硬件 |
| `driver/dispout_core.c` | `RkgDispCreate` 读开关一次，定有效值，写启动日志 |
| `driver/dispout_flip.c` | 第 3 版设扫描地址的 DDI 入口在翻页本体之前处理 `pHDRMetaData`（`RkgDispHdrMetaNote`）：纯函数收取、28 字节拷贝、`InterlockedIncrement` 加序号；不收时每源每原因只写第一行原因 |
| `driver/dispout_hdmiqp.c` | `RkgDispHdmiQpDrmFrameSet` 写或停信息帧；`RkgDispHdmiQpDrmTick` 是热插拔线程每一拍的入口：HDR 开着、待写序号变了的口持 `Disp->Lock` 重写信息帧 |
| `driver/dispout_mode.c` | `RkgDispModeAviCfg` 按目标记录填 AVI 的色度；`RkgDispModeHdrInfo` 按记录开、停或重发信息帧；`RkgDispModeHdrSwitch` 在时序提交的色彩空间切换后重写 AVI 并开或停信息帧；点亮、换模式与显示器电源恢复的收尾都调 `RkgDispModeHdrInfo` |
| `driver/qai.c` | `RkgQaiDisplayDriverCapsExtension`：类型 16 的应答按 `RkgDispCalcHdrCaps` 置位；`RkgQaiColorimetryOverrides`：类型 19 的适配（DDI 的指针与长度核对、持锁拷缓存与开关、调纯函数、按结果映射 `NTSTATUS`、写日志与拷贝 52 字节应答） |
| `driver/dispout_vidpn.c` | 收到 `G2084_P2020` 时在提交成功后调 `RkgDispModeHdrSwitch` 并写"已切换"一行（`RkgDispHdrCsNote`）；`UpdateMonitorLinkInfo` 在开关 1 时按 EDID 报链路能力位并写日志（同一目标同一结果去重），目标 0 在 `FirstPortModeset` = 0 时不报位 1、位 2 并写原因 |
| `driver/dispout_edid.c`、`driver/dispout_edid.h` | 补读 CTA 的色度数据块（扩展标签 0x05）与 HDR 静态元数据块（扩展标签 0x06），字段进 `RKG_DISP_EDID_INFO`；纯函数 `RkgDispEdidColorimetryOf` 按解析结果算 `RKG_DISP_COLORIMETRY`（类型 19 的值）；`RkgDispEdidColorimetryQuery` 是类型 19 的整套判定与 52 字节应答（读写缓存时解析一次存下的能力与模式列表，门槛是 `EdidInfoValid`） |
| `tools/board/advcolor.ps1` | 只读的高级颜色读数：逐目标读类型 9，Windows 11 另读类型 15 |
| `test/hosttest_disp.c` | `DSP-HDR-HDR10 default` 组：缺省值常量经读法、有效值判定接到各处判定，见 [testing](testing.md)；`DSP-HDR-HDR10` 组：开关 0/1 × 接口 2.6/2.7 的两位逐位核对，另核对非 1 值（含 2）不报位；`DSP-HDR-HDR10` 组：链路能力位纯函数（两台开发板 EDID 与构造输入）；`DSP-HDR-HDR10` 组：类型 19 的填值（两台真实 EDID 与按 `RkgDispCalcWireFormat` 计算的线路位深）；`DSP-HDR-HDR10` 组：在开发板次序中类型 19 的时点（EDID 已读进缓存、模式表尚未生成）调用 `RkgDispEdidColorimetryQuery`，与建模式表一侧现算的 52 字节逐字段比对；次序里的描述符查询在驱动侧，主机单测不调用它；`DSP-HDR-HDR10` 组：信息帧、写序列与元数据交接 |
| `test/edid_test.c` | 两个新字段的解析核对（两台开发板 EDID 逐字段 + 构造输入各一例）；`TestColorimetry`：先解析再调 `RkgDispEdidColorimetryOf` 的逐字段核对（Pixio、第一个口的 Linkr、SAMZHE、解析不成功的输入与两个构造变体）；`TestColorimetryQuery`：类型 19 的 52 字节与缓存门槛（两台真实 EDID、`EdidInfoValid` 置 0 与 1 结果相同、空缓存与三种长度不符：128 字节、383 字节、声明 3 块而缓存只有 256 字节） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- `README.md`：本文件。能力探测、开关、日志与测试的口径都在这一节里。
- `design.md`：链路能力位的判定与开关（两位规则、块的字节位与依据、开关恰为 1 才报、日志去重口径）；类型 19 的应答（字段来源与单位、整份填或整份清零、拒绝与日志）。
- `testing.md`：电脑单测一行与开发板判据的分工。

# HDR10 信令的设计：链路能力位的判定与开关

`MonitorLinkInfo.Capabilities` 的位 1（`WideColorSpace`，`0x2`）与位 2（`HighColorSpace`，`0x4`）怎样按 EDID 判、`HdrCaps` 开关怎么接线、日志怎么去重。判定链与系统侧条件见 [EXT-DXG 的高级颜色与 HDR 的判定](../../../external/dxgkrnl/advanced-color.md)；模块的职责边界、开关表与日志行见 [README](README.md)。

- 文档号：`DSP-HDR-HDR10`。

## 判定链的衔接

系统对 `GET_ADVANCED_COLOR_INFO`（类型 9）与类型 15 的判定以 `MonitorLinkInfo.Capabilities` 位 2 为 HDR 的驱动侧门槛、位 1 为广色域的驱动侧门槛，再各与系统自解显示器描述符的声明相与（`advanced-color.md` 的"HDR 能力怎样从 MonitorLinkInfo 得出"）。本驱动的口是外部 HDMI，没有 DisplayID 描述符，系统退用 EDID 解析；EDID 侧的声明口径因此与驱动自己补读的两个块一致：

- 广色域声明 = CTA-861 色度数据块（Colorimetry Data Block，扩展标签 0x05）声明 BT.2020 或 xvYCC；
- HDR 声明 = CTA-861 HDR 静态元数据块（扩展标签 0x06）声明 ST2084 或 HDR 一档的传统 gamma。

`DitheringSupport` 不在判定链里（`advanced-color.md` 文末），维持输出位深模块的现状（RGB 编码报 8 bpc 一档，见 [YCbCr 线路格式](../wire-format/README.md) 与 [输出位深](../../color/deep-color/README.md)）。

## 两个块的字节位与依据

解析在 `driver/dispout_edid.c` 的扩展数据块扫描（`RkgDispEdidNoteExtBlock`），字段进 `RKG_DISP_EDID_INFO`（`driver/dispout_edid.h`）。载荷字节从扩展标签那一字节起数，"字节 1"指扩展标签之后的第一个字节：

| 字段 | 字节位 | 依据 |
|---|---|---|
| `HasCtaColorimetry` | 块存在（扩展标签 0x05） | CTA-861-H 的扩展标签表；edid-decode 同名块 |
| `CtaXvYcc` | 字节 1 的 `[1:0]`（xvYCC601、xvYCC709）任一 | edid-decode 的 `colorimetry_map` 位序（bit0～bit7 = xvYCC601、xvYCC709、sYCC601、opYCC601、opRGB、BT2020cYCC、BT2020YCC、BT2020RGB） |
| `CtaBt2020` | 字节 1 的 `[7:5]`（BT2020cYCC、BT2020YCC、BT2020RGB）任一 | 同上 |
| `HasCtaHdrStatic` | 块存在（扩展标签 0x06） | 同上 |
| `CtaHdrSt2084` | 字节 1 bit2 | Linux `drm_edid.c` 的 `eotf_supported`（bit0～bit3 = SDR gamma、HDR gamma、ST2084、HLG）[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5474-5481] |
| `CtaHdrGamma` | 字节 1 bit1 | 同上 |

载荷只有扩展标签（长度 1）时没有声明字节，只记块存在。两块都没有时六个字段全 0（解析入口把 `Info` 整块清零的既有口径）。

板上实测的两台对照：Pixio 的色度块载荷 `0xE0 0x01`（字节 1 = 0xE0，三种 BT.2020 全声明）、HDR 块载荷 `0x07 0x01 0x74 0x72 0x25`（字节 1 = 0x07，SDR gamma、HDR gamma 与 ST2084 全置）→ 位 1 与位 2 都报（`0x6`）；Linkr 两块都没有 → 报 `0x0`。开发板实测取值（2026-10-17 的 EDID 与 edid-decode 输出）。

## 纯函数与开关

`RkgDispCalcMonitorLinkCaps`（`driver/dispout_calc.c`，声明在 `driver/dispout_calc_decls.h`）：

- `CtaBt2020` 或 `CtaXvYcc` 任一为 1 → 位 1（`0x2`）；
- `HasCtaHdrStatic` = 1 且 `CtaHdrSt2084` 或 `CtaHdrGamma` 为 1 → 位 2（`0x4`）；
- 都不成立回 `0x0`；`Info` 为空（没有 EDID）回 `0x0`。

DDI 接线（`driver/dispout_vidpn.c` 的 `RkgDispUpdateMonitorLinkInfo`）：

- 开关 `HdrCaps` 的有效值**恰为 1** 才按纯函数报位。开关缺省为 1，按原值读、不做归一，2 与其它值都不报——与类型 16 扩展位的口径一致。有效值由 `RkgDispCreate` 定，见下一节。
- 该目标 `Tgt[Target].EdidInfoValid` = 1 时才有解析结果：持 `Disp->Lock` 只拷一份 `EdidInfo`（本文件"持锁只拷字段"的惯例），判定位与日志都在锁外。无 EDID 或有效值不为 1 时 `Capabilities.Value` 保持清零。
- 有效值不为 1 时写的是另一条日志（接口 2.4 以上的 `link info: target <n> caps 0, dithering rgb 8bpc …` 与以下的 `link info: target <n> caps 0`）；`DitheringSupport`、`UsageHints` 与返回值不受开关影响。

## 开关的有效值

`RkgDispCreate` 读到开关的原值之后，经纯函数 `RkgDispCalcHdrCapsEffective(HdrCaps, GpuDisplay, SetTimingsHooked, *Why)` 定有效值，记进上下文的 `HdrCaps` 字段。类型 16 与类型 19 的应答、链路能力位、格式 31 的源模式、模式行为请求与 `WireFormat` 的连带都读这个字段，一处按 0 处理，各处一致。

| 开关原值 | `GpuDisplay` | `DxgkDdiSetTimingsFromVidPn` | 有效值 | 原因码 |
|---|---|---|---|---|
| 不为 1（0、2、其它值） | 任意 | 任意 | 原值 | `RKG_DISP_HDR_EFF_SWITCH` |
| 1 | 0 | 任意 | 0 | `RKG_DISP_HDR_EFF_NO_DISPLAY` |
| 1 | 非 0 | 没挂 | 0 | `RKG_DISP_HDR_EFF_NO_SET_TIMINGS` |
| 1 | 非 0 | 挂着 | 1 | `RKG_DISP_HDR_EFF_ON` |

- 新入口挂没挂取驱动加载时定下的 `SetTimings`（`RkgDispSetTimingsAtLoad`）经 `RkgDispCalcSetTimingHook` 的结果，与显示 DDI 表用的是同一个值。
- 新入口没挂时按 0 处理的理由：系统只经 `DxgkDdiSetTimingsFromVidPn` 下发 `G2084_P2020`。没挂时仍报 HDR 能力，系统会显示一个打不开的 HDR 开关。启动日志写一行 `W`，写出开关原值、来源、有效值与 `SetTimings` 的取值。
- 开关不为 1 时回原值而不是 0：各处判定只认 1，原值留给启动日志，日志能写出实际写进注册表的值。
- `GpuDisplay` 为 0 时开关没读注册表、取缺省值 1，显示 DDI 没挂，按 0 处理，不写日志。
- 内核驱动读不到 D3D 用户态驱动的 AFBC 关闭开关，没有对应的连带：关闭 AFBC 时要同时把 `HdrCaps` 写为 0。

## 日志去重

开关为 1 时每个目标写一行全量日志（目标、两个块各自的判定、最终位值）。同一目标同一结果只写全一次，之后只计数；结果变化（如换显示器）时再写全一次。去重状态是文件内静态的"已写过"位图、写全时的能力位与计数三个数组，写法照 `mgDispStimWire0Seen` 一类（`driver/dispout_vidpn.c`）：跨 DDI 调用保留，显示上下文新建时（GPU 设备启动）由 `RkgDispVidpnLogOnceReset` 清零，重启设备后每个目标再写一次全行。

## 广色域能力位由哪几项决定（wideColorSupported 为 0 的原因）

结论：`HdrCaps` 为 1 时 Pixio 的 `wideColorSupported` 为 0，是因为系统对广色域另要求 `ColorTransformCaps` 的位 3，本硬件报不了这一位。三条门槛与每条的依据见[自动颜色管理的平台事实](../auto-color/platform.md)。它属于自动颜色管理的限制，不影响 HDR10：打开 HDR 只看 `hdrSupported`，Pixio 为 1。

本模块管的三项都已满足（开发板实测）：

| 条件 | 本驱动的现状（开发板实测） |
|---|---|
| 驱动经 `UpdateMonitorLinkInfo` 报 `Capabilities` 位 1 | 满足：`HdrCaps` 为 1 时 Pixio 报 `0x6`（色度块声明三种 BT.2020 → 位 1；HDR 静态元数据块声明 ST2084 → 位 2）；`hdrSupported=1` 证明位 2 已送达系统 |
| 描述符的广色域原色标志（系统自解 EDID） | 满足：Pixio 的 EDID 基本块原色坐标不是 sRGB 标准值（按 EDID 1.4 的 10 位编码解出红 0.673/0.314、绿 0.270/0.641、蓝 0.147/0.035，约 DCI-P3，白点 ≈ D65；开发板实测的 EDID 字节，解析是纯算术），CTA 色度数据块又声明三种 BT.2020——无论系统按基本块坐标还是按 CTA 色度块置这个标志，Pixio 都满足 |
| 驱动声明的显示器色度（`QueryAdapterInfo` 类型 19，`DXGKQAITYPE_QUERYCOLORIMETRYOVERRIDES`） | 已应答：`HdrCaps` 为 1 时按目标 EDID 应答，系统在每个活动目标上查一次、把驱动声明的色度登记进监视器的色彩状态。开关写 0 时按未知类型回 `STATUS_NOT_SUPPORTED`（开发板实测开关为 0 时 `qai unknown types: QUERYCOLORIMETRYOVERRIDES(19)=2`）。类型 19 对两个目标都应答成功之后，Pixio 的 `wideColorSupported` 仍为 0：缺的是上面说的 `ColorTransformCaps` 位 3，不是这一项 |

## 类型 19 的应答

类型 19 的入参是目标号，出参是 `DXGK_COLORIMETRY`：入 `DXGK_QAITARGETIN`（4 字节，只有一个 `TargetId`），出 52 字节，结构定义见 [SDK: d3dkmddi.h:1828、2873-2891、2935]。

### 读写缓存时解析一次的结果，不看模式表是否已生成

系统在生成目标模式表之前就来查询这个类型。开发板实测的次序（`HdrCaps` = 1）：DDC 读完 EDID（`read: 256 byte(s) into target 0 cache, edid valid`）紧接着是类型 20 与类型 19，模式表日志（`mode list: … from edid`）在其后。DDC 把字节写进缓存的同一处按模式表同一组上限解析一次，把能力 `Tgt[].EdidInfo`（含基本块字节 25～34 的色度坐标 `Chroma`）、模式列表 `Tgt[].EdidModes`/`EdidModeCount` 与 `EdidInfoValid` = 1 一起写进目标缓存（[EDID 的设计](../../monitors/edid/design.md)）；查询类型 19 时这几项已经在缓存里。判定与应答只读它们，不再解析字节：

- **判定与应答是一个纯函数**：`RkgDispEdidColorimetryQuery`（`driver/dispout_edid.c`，声明在 `driver/dispout_edid.h`）。输入是目标缓存解析一次的结果（`EdidInfoValid`、`EdidInfo` 指针、模式列表与条数）与显示上下文的只读取值（目标号与目标个数、`DeepColor`/`WireFormat`/`SetTimings`、线路位深函数的入口、并集取样模式数的回传指针）；当前生效模式的像素时钟与 VIC 原样传入，不参与判定。输出是结果码与 52 字节应答（`RKG_DISP_COLORIMETRY_ANSWER`，逐字段与 `DXGK_COLORIMETRY` 同宽同序）。`driver/qai.c` 只做 DDI 的指针与长度核对、持锁拷字段、调这个纯函数、按结果映射 `NTSTATUS`、写日志与拷贝应答。这条判定因此在主机单测里直接可调。
- `FormatBitDepths` 按并集算：缓存里的每条模式按它自己的像素时钟与 VIC 过一遍 `RkgDispCalcWireFormat`（入口由调用方传入，驱动传 `RkgDispVidpnWireFormat`、主机单测传 `RkgDispCalcWireFormat`），四组位深逐位或起来，`Preference` 与 `Intensity` 不进；没有模式时按 8 位 RGB 报。
- 模式列表与随后上报给系统的目标模式表同源（同一个解析入口、同一组上限）。`test/hosttest_disp.c` 的 `D107` 按开发板次序先按写缓存那一处的做法解析，再调纯函数，与按 `dispout_vidpn.c` 两个建表函数的上限与入口现算的一份 52 字节逐字段比对；`SetTimings` 取 0 与 1 各一遍。`D107` 另按建表一侧的同一条流水线（逐条锁相环、端口过滤、去重）现算上报给系统的那 10 条，逐条取位深再或起来，与应答的并集逐位比对。
- 门槛是写缓存时那一次校验与解析都成功（`EdidInfoValid`）。缓存为空、不足一块、不是整块、不足基本块字节 126 声明的扩展块数的字节在写缓存时就校验不过，不进缓存，`EdidInfoValid` 为 0，这里拒绝。色度覆盖由存下的能力生成：`RkgDispEdidParseEx` 的那一遍 CTA 扫描（唯一的数据块迭代）把 HDR 静态元数据块的传递特性、元数据类型、三个亮度码与色度块的声明字节记进 `RKG_DISP_EDID_INFO`，基本块的色度坐标记进同一份的 `Chroma`。内容不成立（原色有 0、没有 HDR 静态元数据块或亮度码不足三个）时按"有 EDID 但没有可报的覆盖"返回成功、整份 0，不拒绝。
- 上限里的 `SetTimings` 与建模式表取同一个值：两处都经 `RkgDispVidpnSetTimings`（`driver/dispout_vidpn.c`）取驱动加载时定下的值，不读注册表。系统在建模式表之前就查类型 19，开机第一次应答因此与模式表一致，4:2:0 一档不会被遗漏。原色、三档亮度与三个标准色度位不受这个开关影响。

### 字段来源

| 字段 | 来源 | 依据 |
|---|---|---|
| `RedPoint` / `GreenPoint` / `BluePoint` / `WhitePoint` 的 x、y | 目标 EDID 基本块字节 25～34 的 10 位编码，按原样写入（值 = 坐标 × 1024） | EDID 1.4 第 3.7 节；系统口径是"每个维度 10 位、存在低位、只收 1～1023、0 表示不覆盖" [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_colorimetry] |
| `MinLuminance` / `MaxLuminance` / `MaxFullFrameLuminance` | CTA-861 HDR 静态元数据块（扩展标签 0x06）载荷字节 3/4/5 的三个码：`MaxLuminance` 取最大亮度码、`MaxFullFrameLuminance` 取最大帧平均亮度码、`MinLuminance` 取最小亮度码。块不声明静态元数据类型 1（载荷字节 2 的 bit0）或码不足三个时三档亮度不可报，整份覆盖为 0（Linux 同样只在类型 1 时算亮度 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5440]）。多条 HDR 静态元数据块时取最后一条。亮度码为 0 按公式算，CTA-861.3 对码 0 的规定本地没有原文 | 亮度 = 50 × 2^(码/32) nit，单位换成 1/10000 nit；最小亮度 = 最大亮度 × (码/255)² / 100。算法与 32 项前置表照 Linux `drm_edid.c` 的 `drm_calculate_luminance_range` [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5428-5472] |
| `FormatBitDepths` | 显示器能力：全部可报模式的并集。解析出的每条模式按它自己的像素时钟与 VIC 过一遍 `RkgDispCalcWireFormat`（开关 `DeepColor`、`WireFormat`、`SetTimings`），四组位深逐位或起来；与当前生效模式无关 | 字段注释 `Supported bit depths by wire format` [SDK: d3dkmddi.h:2873-2891、d3dkmdt.h:580-607]；系统只在显示器登记时查一次、换模式后没有重查的通知手段（开发板实测：开机与热插拔重建各查一次）。位序与目标模式集上报给系统的 `WireFormatAndPreference` 相同（`driver/dispout_vidpn.c` 的 `RkgDispAddTargetModes`） |
| `StandardColorimetryFlags.BT2020RGB` / `BT2020YCC` / `ST2084` | 色度数据块（扩展标签 0x05）载荷字节 1 的 bit7 / bit6 与 bit5（`BT2020YCC` 与 `BT2020cYCC` 都归 YCC；多条色度块的声明按位或）；HDR 静态元数据块载荷字节 1 的 bit2 | 与"两个块的字节位与依据"一节同一份位序 [SDK: d3dkmddi.h:2861-2871] |

填写口径：

- **整份填或整份清零**：系统的约定是驱动要么整份填满、要么整份清零，不合并两处来源。没有 HDR 静态元数据块（亮度填不出来）或基本块任一坐标编码为 0（系统判不合法）时，回 `STATUS_SUCCESS` 并把整份结构清零——零值就是"不覆盖"，在系统侧的效果与按未知类型拒绝相同。第一个口的 Linkr 属于这一档（没有 HDR 静态元数据块），`wideColorSupported` 仍为 0。
- `FormatBitDepths` 至少要有一位：并集为 0（解析不出模式，或线路位深函数的入口为空）时按 8 位 RGB 报。
- **开关**：分发处要求 `HdrCaps` 的有效值恰为 1、显示上下文在（`GpuDisplay` 非 0）。其余情形类型 19 走未知类型分支：回 `STATUS_NOT_SUPPORTED`，类型号进 Diag 未知表。
- **拒绝**：没有显示上下文、入参不足 4 字节、出参不足 52 字节、目标号越界、该目标的 EDID 缓存为空或没有校验与解析成功时依次回 `STATUS_NOT_SUPPORTED`、`STATUS_INVALID_PARAMETER`、`STATUS_BUFFER_TOO_SMALL`、`STATUS_INVALID_PARAMETER`、`STATUS_NOT_SUPPORTED`。最后一条的判定字段是 `Tgt[].EdidInfoValid`（缓存为空时 `EdidValid` 也为 0）。第一次遇到的（目标，原因）写一行 W，同一目标同一原因之后只由 `Diag.Qai` 的计数体现；这一条的日志另写 `Tgt[].EdidValid` 与 `EdidLen` 的取值。
- 目标 EDID、`EdidValid` 与当前生效模式都在 `Disp->Lock` 里只拷字段（本模块"持锁只拷字段"的惯例），解析、判定与填充在锁外。

Pixio（第二个口）的取值：原色 `689/322`、`277/656`、`151/36`、白点 `318/316`；亮度 `6160000`、`5920000`、`1297`（1/10000 nit）；三个标准色度位全 1。`FormatBitDepths` 是全部可报模式的并集，随三个开关取值：`DeepColor` 0、`WireFormat` 0、`SetTimings` 0 时为 `0x38608`（RGB 8 位、YCbCr 4:4:4 8/10 位、4:2:2 8/10/12 位）；这个值只出现在单测的输入里，因为类型 19 只在 `HdrCaps` 的有效值为 1 时应答，而 `SetTimings` 写 0 时有效值按 0 处理。缺省档（`DeepColor` 1、`WireFormat` 0、`SetTimings` 1）为 `0x638618`（RGB 8/10 位、YCbCr 4:4:4 8/10 位、4:2:2 8/10/12 位、4:2:0 8/10 位）：RGB 10 位来自 1080p60 等字符率装得下 10 位的模式，4:2:0 的位来自 `Y420CMDB` 在解析出的 VIC 里声明的 16 与 31（论坛块声明了 10 位的 4:2:0，12 位不报）；与目标模式集的逐条位（`target 1 mode … wire rgb …`）由同一个函数计算。建表一侧的锁相环过滤与去重不在并集的判定里：去重合并的是同一条时序的详细时序项与 CTA 项，位深不变；开发板实测 Pixio 的 12 条全部过锁相环，两类过滤都不改变并集。

## 纯函数：信息帧、元数据收取与 AVI 的色度

四个纯函数都在 `driver/dispout_hdmiqp.h` 与 `driver/dispout_calc.c`，不访问寄存器、不认端口，任意 IRQL 可调；主机单测在 `test/hosttest_disp.c` 的 `D115`、`D116` 与 `D117`。

### DRM 静态元数据信息帧

`RkgDispHdmiQpDrmFrame`：输入 `RKG_DISP_HDR10_METADATA`（可为空），输出 30 字节。结构逐字段与 `D3DDDI_HDR_METADATA_HDR10` 同宽同序（28 字节），驱动把系统给的指针原样传进来，不另做转换。

- 头：类型 `0x87`、版本 1、长度 26；校验和 = 30 字节之和取负（模 256）。
- PB1 = EOTF 2（ST2084）；PB2 = 描述符类型 0（类型 1）。
- PB3～PB14 按红、绿、蓝写三个原色的 x、y，每个 16 位低字节在前；PB15～PB18 白点；PB19～PB20 最大母版亮度；PB21～PB22 最小母版亮度；PB23～PB24 MaxCLL；PB25～PB26 MaxFALL。
- 两个 `UINT32` 亮度字段超过 `0xFFFF` 时截到 `0xFFFF`；16 位字段原样写入。
- 输入为空时发缺省帧：EOTF = 2、描述符类型 1、描述字段全 0。

Pixio 的 EDID 换成信息帧的算例（单测 `D115` 的基准）：原色 10 位编码 `689/322`、`277/656`、`151/36`、白点 `318/316`，按 `坐标 × 50000 = 编码 × 50000 ÷ 1024` 四舍五入换成 `33643/15723`、`13525/32031`、`7373/1758`、`15527/15430`；最大母版亮度 617、最小 1297；30 字节的校验和是 `0x6E`。

### 元数据收取

`RkgDispHdmiQpHdrMetaTake`：输入 `Type`、`Size` 与指针，输出 28 字节元数据与结果码。

| 输入 | 结果码 | 输出 |
|---|---|---|
| `Type` = 1、`Size` = 28、指针非空 | `RKG_DISP_HDR_META_OK` | 原样拷贝 28 字节 |
| `Type` = 0 | `RKG_DISP_HDR_META_DEFAULT` | 清零（清回缺省帧） |
| 其它 `Type`（2 = HDR10+、3 与 `0xFFFFFFFF` 等未定义值） | `RKG_DISP_HDR_META_BAD_TYPE` | 不写 |
| `Type` = 1、`Size` ≠ 28 | `RKG_DISP_HDR_META_BAD_SIZE` | 不写 |
| `Type` = 1、`Size` = 28、指针为空 | `RKG_DISP_HDR_META_BAD_DATA` | 不写 |
| 输出缓冲为空 | `RKG_DISP_HDR_META_BAD_ARG` | — |

- 判序是类型 → 长度 → 指针：`Type` = 2 且长度不对时回 `BAD_TYPE`。
- 不收时输出缓冲一个字节都不写，调用方保留上一份元数据；`Type` = 0 是唯一的"清回缺省"。
- 每个结果码都有英文名（`RkgDispHdmiQpHdrMetaName`），日志直接用。

### AVI 的色度

`RkgDispHdmiQpAviFrameEx` 增加 `Colorimetry` 参数：0 = 不写，1 = BT.2020。BT.2020 时写数据字节 2 的 C（`[7:6]` = 3）与数据字节 3 的 EC（`[6:4]` = 6）；其余值按 0 算。`RkgDispModeAviCfg` 按目标记录填它：`SetTimingValid` = 1 且 `SetTimingColorSpace` = 12 时传 1，其余传 0；`HdrCaps` 的有效值不为 1 或系统没有提交过 HDR 的色彩空间时记录是 0，帧不带色度。`RkgDispHdmiQpAviFrame` 是它的"无色度、无内容类型"包装。

VIC 16、Q 缺省、RGB 的帧加 BT.2020 后：数据字节 2 从 `0x00` 变成 `0xC0`、数据字节 3 从 `0x00` 变成 `0x60`，校验和从 `0x5D` 变成 `0x3D`；Q = 2、ITC = 1 时数据字节 3 是 `0xE8`，校验和 `0xB5`。C 与 EC 与 Q（`[3:2]`）、ITC（bit7）、CN（数据字节 5）各占自己的位。

`RKG_DISP_HDMIQP_AVI_CFG` 的 `Colorimetry` 字段随 AVI 一起记进 `Disp->InfoFrame.AviLast[Port]`：控制器配置与 AVI 重写按它造帧，只换内容类型时 `RkgDispHdmiQpAviContentSet` 按 `AviLast` 重建同一帧，色度不会丢。现有调用都填 0，帧与改动前逐字节相同。

### 信息帧的写序列

`RkgDispCalcDrmWriteTable`（`dispout_calc.c`）把 30 字节帧按 dw-hdmi-qp 的打包排成八个字：第一个字是版本与长度（`版本 << 8 | 长度 << 16`，类型 `0x87` 由硬件固定，不写），之后从校验和起每 4 字节一个字，最后一字只放 3 个字节、高字节为 0。`RkgDispCalcDrmPktEn` 只置或清 `PKTSCHED_PKT_EN` 的 `DRMI_TX_EN`（bit17），其余位原样保留。

执行入口 `RkgDispHdmiQpDrmFrameSet`（`dispout_hdmiqp.c`）在 PASSIVE、持 `Disp->Lock` 时调用：给帧时清使能 → 写八个字 → 清 `DRMI_FIELDRATE` → 置 `DRMI_TX_EN` → 读回八个字与使能位比对；给空时只清使能并读回。每口的状态在 `Disp->InfoFrame.Drm[Port]`（在发与否、当前帧、已写序号、同一帧重写次数）。换帧写一行日志（端口、EOTF、最大母版亮度、MaxCLL、校验和、读回结果），同一帧重写只加计数。时序提交、点亮、换模式与显示器电源恢复的接线见下一节。

### 翻页路径的元数据交接与热插拔线程的重写

第 3 版设扫描地址的 DDI 入口（`dispout_flip.c` 的 `RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay3`）在调用翻页本体之前处理 `pHDRMetaData`：非空时用 `RkgDispHdmiQpHdrMetaTake` 判，收下（`RKG_DISP_HDR_META_OK` 或 `RKG_DISP_HDR_META_DEFAULT`）就按序号锁写进待写槽：先用 `InterlockedIncrement` 把 `Src[].HdrMetaSeq` 加 1（奇数表示正在写），再把 `RkgDispHdmiQpHdrMetaSlot` 取出的 28 字节拷进 `Src[].HdrMeta`，再加 1（偶数表示完整）。这一段不拿锁、不访问控制器，翻页路径在 DIRQL 也能走。读侧只有一个函数 `RkgDispHdmiQpHdrMetaRead`，时序提交一侧的 `RkgDispModeHdrInfo` 与热插拔线程的 `RkgDispHdmiQpDrmTick` 都调它：拷之前与拷之后各取一次序号，两次相同且是偶数才用这份元数据（`RkgDispHdmiQpHdrMetaSeqOk`），否则重读，至多 4 次；4 次都在写时这一拍放弃——热插拔线程下一拍再读，时序提交一侧按缺省帧发、序号记 0，由热插拔线程按稳定的序号重发。前提是同一个源的写侧不并发（系统对同一个源的设扫描地址调用依次进行）。不收时每源每原因只写第一行原因（源、`Type`、`Size`、原因名与次数），之后只加 `Src[].HdrMetaRejectCount[]`。

热插拔线程每一拍调 `RkgDispHdmiQpDrmTick`（`dispout_hdmiqp.c`）：对 HDR 开着（`Tgt[].SetTimingValid` = 1 且 `SetTimingColorSpace` = 12）、向本口送像素的源 `HdrMetaSeq` 非 0 且与本口 `Drm[Port].Seq`、`Drm[Port].Attempt` 都不同的口，持 `Disp->Lock` 按待写槽的 28 字节造帧并调 `RkgDispHdmiQpDrmFrameSet` 重写。写之前取 `Drm[Port].Attempt` 为上一值，写完之后按结果（纯函数 `RkgDispHdmiQpDrmAttemptNext`）记：写成记这次的序号；写失败也记，同一个序号不再每拍重试；被控制器时钟守卫跳过（三路时钟没全开，硬件一笔没写）时保持上一值，下一拍按同一序号重发。守卫跳过另按（口，序号）写一行 `W` 限流（`RkgDispHdmiQpDrmDeferLog`：同一序号只写一次，之后只计数），写成时若此前有跳过，补一行 `I` 带累计次数；这条路上 `RkgDispHdmiQpDrmFrameSet` 的守卫行降为 `D`，`Disp->InfoFrame.Drm[Port].Attempt` 以外的分支与日志与原来逐字相同。锁序只拿 `Disp->Lock`，不拿 `DdcLock`（写信息帧不访问显示器一侧的 I2C）。显示器关着的口（`PortPowerOff` 非 0）这一拍不写，也不记尝试序号：判定与色彩空间切换同一个纯函数 `RkgDispCalcHdrSwitchGate`，唤醒的换模式或点亮按当时的待写序号发帧，没发成时下一拍再试。序号 0 表示没有收到过元数据，开信息帧时已经发过缺省帧，这一拍不重写。热插拔线程没起时（没有要采的口），元数据在下一次时序提交、点亮或换模式时生效。

## 输出色彩空间的切换与重发

时序提交入口（`dispout_vidpn.c` 的 `RkgDispSetTimingsFromVidPn`）在提交本体成功之后，对每条未移除、未被判为色彩空间不支持的路径比较提交前记录的 `Tgt[].SetTimingColorSpace` 与本次的 `Out[].ColorSpace`：

- 开（新的色彩空间是 12，旧记录不是生效的 12）：`RkgDispModeHdrSwitch` 按目标记录重写 AVI（`RkgDispModeAviCfg` 填 `Colorimetry` = 1，数据字节 2 的 C = 3、数据字节 3 的 EC = 6），再用该源待写槽里的 28 字节元数据造 30 字节帧并调 `RkgDispHdmiQpDrmFrameSet`。待写槽的序号（`Src[].HdrMetaSeq`）为 0 表示未收到元数据，按缺省帧发（EOTF = 2、描述字段全 0）。
- 关（旧记录是生效的 12，新的回到 0）：同一入口重写 AVI（`Colorimetry` = 0，C 与 EC 回到 0）并调 `RkgDispHdmiQpDrmFrameSet` 传空帧，只清 `DRMI_TX_EN`。
- 端口没点亮时没有 AVI 可重写：记录已生效，切换动作返回"deferred to the next lightup"，下一次点亮按同一份记录带色度并发帧。
- 显示器关着时（`PortPowerOff` 非 0：系统关了显示器，或恢复接管重做这个口失败后等重试）同样不写硬件，返回"deferred to the wake-up (the display is off)"。第一个口这时 PHY0 在复位里、没有像素时钟，第二个口已撤回；唤醒时第一个口重做换模式、第二个口重新点亮，两条路都按记录写 AVI 的色度并调 `RkgDispModeHdrInfo`，不用另记一份待办。
- 两种"留给以后"由纯函数 `RkgDispCalcHdrSwitchGate(Lit, PowerOff)` 判：`Lit` 为 0 回没点亮，`PowerOff` 非 0 回显示器关着，否则现在写。结果码 `RKG_DISP_HDR_SWITCH_*` 在 `driver/dispout_regs.h`。
- AVI 的重写被控制器时钟守卫跳过（三路时钟没全开）时，色度没有换过来，按失败报（`NOT switched`，`W`），不再试信息帧；下一次换模式或点亮按记录重写。
- 日志是 `RkgDispHdrCsNote` 的一行：目标、方向、AVI 的结果与最后写成的色度、信息帧的在发与否与序号、线路编码与位深。

点亮、换模式与显示器电源恢复：`RkgDispModeAviCfg` 按目标记录填色度，因此两处 `RkgDispHdmiQpCtrlConfig`（第二个口的 `RkgDispModeProgram`、第一个口的 `RkgDispPort0SetMode`）写出的 AVI 都带色度；收尾调 `RkgDispModeHdrInfo`，记录是生效的 12 时发帧（元数据槽或缺省帧），否则本口在发就停掉，本口未在发时不写。

两条拓扑门槛在时序提交的纯函数里判（`RkgDispCalcSetTimingPaths`）：`In[].Copy` = 1（复制模式，系统要求 HDR 目标独占一个源）或目标 0 且 `In[].FirstPortModeset` = 0（第一个口归固件，驱动不访问它的控制器）时，`G2084_P2020` 按 `color-unsupported` 回，调用方把该路径报 `0xD` 并在拒绝行里写出具体原因。入口按功能 VidPn 的拓扑算 `Copy`（取不到拓扑时按提交前记录的目标位图），`FirstPortModeset` 取显示上下文的开关值。

`HdrCaps` 不改 `WireFormat`：各编码的位深按 EDID 与链路上限报，线路位深由系统在 `SelectedWireFormat` 里选定，见 [YCbCr 线路格式的设计](../wire-format/design.md)的"HDR 时的线路格式"。

`HdrCaps` 不改 `DeepColor`。`DeepColor` 缺省为 1，显示器声明 `DC_30BIT` 且码率不超限的模式报 RGB 10 位，HDR 输出走 10 位线路。`DeepColor` 由注册表写 0 时目标模式不报 RGB 10 位，系统打开 HDR 时选 RGB 8 位，10 位扫描经抖动降到 8 位，与码率容不下 10 位的 4K60 同一条路；启动日志另写 `DeepColor 0 (registry) with HdrCaps 1: hdr output keeps an 8-bit wire, a 10-bit scan is dithered`。不把它改回 1 的理由：`DeepColor` 写 0 是 10 位输出的回退手段，`HdrCaps` 缺省为 1 之后若改回 1，这个回退就失效。抖动位在设模式时按线路格式写（RGB 8 位线路置预降位抖动），见[输出位深与抖动](../../color/deep-color/design.md)。

## 打开 HDR 时驱动侧的上报与系统的要求

用户打开 HDR（`SET_HDR_STATE`）后，系统记下用户开关，再按最佳模式逻辑重新套用显示配置；新配置的输出色彩空间是
`G2084_P2020` 时才调 `DxgkDdiSetTimingsFromVidPn`（[高级颜色与 HDR 的判定](../../../external/dxgkrnl/advanced-color.md)的
"打开 HDR 时系统的调用"）。下表逐项列驱动上报的值与系统要求的值。"上报"一列是开发板实测（`HdrCaps` 与
`SetTimings` 都为 1，Pixio 在第二个口、目标 3840×2160@60）；4K60 与源模式两行写现行规则下的值。

| 项 | 驱动上报 | 要求 | 依据 | 结论 |
|---|---|---|---|---|
| 显示能力扩展（查询类型 16） | `0x18`：`HdrARGB10ScanoutSupport` 1、`Hdr10MetadataSupport` 1，`HdrFP16ScanoutSupport` 0 | 声明至少一种 HDR 主表面的扫描能力 | 字段 [SDK: d3dkmddi.h:2804-2807]；扫描能力决定 HDR 主表面的像素格式 [推断] | 满足 |
| `MonitorLinkInfo.Capabilities` | `0x6`：位 1 `WideColorSpace`、位 2 `HighColorSpace` | 位 2 是 HDR 的驱动侧门槛 | [SDK: d3dkmdt.h:2395-2396]；读数 `hdrSupported=1` | 满足 |
| `Capabilities` 位 3～5（`DynamicColorSpace`、`DynamicBitsPerColorChannel`、`DynamicColorEncodingFormat`） | 0 | 未报时系统按完整的时序提交切换色彩空间与位深 | 字段 [SDK: d3dkmdt.h:2399-2401]；系统的处理 [推断] | 不是阻断项 |
| `MonitorLinkInfo.DitheringSupport` | `Rgb` = `0x02`（8 bpc）；YCbCr 为 0 | 8 位线路上打开 HDR 要声明该编码 8 bpc 的抖动 | 字段 [SDK: d3dkmddi.h:8899]；要求 [推断] | 满足 RGB 8 位 |
| 目标模式 `WireFormatAndPreference`（4K60） | `rgb 0x02 yuv444 0x02 yuv422 0x0e yuv420 0x00`（见 [YCbCr 线路格式的设计](../wire-format/design.md)的"HDR 时的线路格式"） | 10 位以上的线路，或驱动声明了抖动的 8 位线路 | 字段 [SDK: d3dkmdt.h:585-607]；HDR 信令"主要用每通道 10 位或以上" [网页: https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range]；其余 [推断] | 4:2:2 的 10/12 位与带抖动的 RGB 8 位都在该模式的可报线路里，不缺；系统在 10 位以上线路与带抖动的 8 位线路之间选哪一种没有文档，见 [YCbCr 线路格式](../wire-format/design.md)的"HDR 时的线路格式" |
| 类型 19（`QUERYCOLORIMETRYOVERRIDES`） | 原色、三档亮度、`FormatBitDepths`、BT.2020 与 ST2084 三位已填 | 登记显示器色度；不在 HDR 能力与模式选择的链上 | 本文件"类型 19 的应答"；`advanced-color.md` 的判定链 | 不是阻断项 |
| `DxgkDdiSetTimingsFromVidPn` | 已挂；启动时系统经它提交（`set timings: 2 path(s); [0] target 1 … rgb 8-bit cs 0 status 0xe`） | 系统判"驱动支持新接口"的四条 | [VidPN 与模式校验](../../../external/dxgkrnl/vidpn-modes.md)的"驱动支持判定" | 满足；打开 HDR 后系统没有调用它 |
| 源模式的像素格式 | HDR 能用的目标另报一份格式 31 的源模式（`HdrCaps` = 1、`SetTimings` 非 0、该目标报链路能力位 2、该口的桌面窗口是 Cluster；每个尺寸一份，同尺寸同行距，3840×2160 在内），提交收下后按 21 记（`RkgDispCalcHdrSourceModeFormat`，`driver/dispout_calc.c`；见"哪些源模式报 10 位格式"） | HDR 主表面的像素格式要在源模式里找得到：只声明 10 位 ARGB 扫描时是 31 或 35 | dxgkrnl 的 `BmlPixelFormatMatchHdrPixelFormat`（[自动颜色管理的平台事实](../auto-color/platform.md)）；它用于打开 HDR 时选源模式 [推断] | 满足；条件与提交记账见 [10 位主表面扫描的设计](../argb10-scanout/design.md)的"源模式" |
| `DxgkDdiControlModeBehavior`（`PrioritizeHDR`） | 已挂（两级构建都登记，槽位在 WDDM 2.1 的块里）。`HdrCaps` 恰为 1 且显示上下文在时报满足——这一档下 HDR 能用的目标另报格式 31 的源模式、类型 16 报 `0x18`；其余报不满足。`ColorimetricControl` 恒报不满足（系统下发校准色度的 `DxgkDdiSetTargetAdjustedColorimetry` 没挂） | 系统请求"枚举与设置模式时优先 HDR" | 结构 [SDK: d3dkmddi.h:8853-8871]；调用点 `DXGADAPTER::Initialize` 与翻页历史回调（[EXT-DXG](../../../external/dxgkrnl/other.md) 的缺省桩表）。满足时系统的模式选择会不会因此变化未查到（learn 没有这个 DDI 的页面），本驱动只按开关如实回答 | 满足 |

`HdrCaps` 与 `SetTimings` 都为缺省值 1 时，`advcolor.ps1 -Set on -Target 1` 之后读数 `activeColorMode=HDR(2)`，dwm 建
10 位分配：`D surf alloc … created: 1920x1080 dxgi fmt 24 -> d3dddi fmt 31 pitch 7680 size 818000 (from
RKG_SURF_PRIV, resource priv 56 bytes)`（开发板实测）。改前源模式集只有 21 时，系统重新套用配置没有对得上的
源模式，得出的 VidPn 与当前相同，一次提交也不发（背景与现象的完整记录见
[10 位主表面扫描的设计](../argb10-scanout/design.md)的"为什么要报"）。

改法在源模式一处，线路格式不用改：

- 源模式：HDR 能用的目标另报一份 31 的源模式，提交收下后按 21 记，见 [10 位主表面扫描的设计](../argb10-scanout/design.md)的"源模式"。
- 线路格式：不随 `HdrCaps` 变，4K60 能选带抖动的 RGB 8 位或 4:2:2 的 10/12 位，1080p60 能选 RGB 10 位，
  见 [YCbCr 线路格式的设计](../wire-format/design.md)的"HDR 时的线路格式"。

打开 HDR 之后的下发（AVI 的 C 与 EC、DRM 信息帧）不变，接在本文件"输出色彩空间的切换与重发"一节已有的入口上。
上板核对的日志行：

| 步骤 | 日志行或读数 | 说明 |
|---|---|---|
| 枚举 | `enum: path 0->1 … src added <n> mode(s) first … (<m> size(s) also in fmt 31 for hdr, up to <宽>x<高>)` | 目标 1 上报了 31 源模式：`n` 条里每个尺寸有 8 位与 10 位两份，`m` 是尺寸数（`n` 的一半），`up to` 是其中最大的尺寸（Pixio 为 `3840x2160`）；目标 0 的路径行不带括号这一段 |
| 打开 HDR | `is supported: path 0->1 … src <宽>x<高> fmt 31 tgt …` | 系统 pin 了这个尺寸的 10 位源模式；pin 的是 8 位源模式时没有 `fmt 31` |
| 打开 HDR | `commit: source 0 … fmt 21 (pinned fmt 31, the 10-bit hdr source mode; …)` | 系统选了 10 位源模式 |
| 打开 HDR | `set timings: … [0] target 1 … rgb 8-bit cs 12 …`（4K60）或 `rgb 10-bit cs 12`（1080p60） | 系统选的线路与色彩空间 |
| 打开 HDR | `set timings: target 1 output color space 0 -> 12 (G2084_P2020): switched; avi rewritten (colorimetry 1), drm infoframe on …` | "输出色彩空间的切换与重发"一节的切换行 |
| 打开 HDR | `advcolor.ps1` 读数 `activeColorMode=HDR(2)`；`gpudiag rphys` CLUSTER1 `WIN_CTRL0` 的 `[5:1]` = 3、`AFBCD_CTRL` = `0xC8` | 系统与主表面都到了 10 位 HDR |

## 哪些源模式报 10 位格式

结论：路径走 HDR、该口的桌面窗口是 Cluster 窗口时，源模式集里每个尺寸都另报一份格式 31 的源模式，3840×2160 与
1920×1080 同样报；没有按尺寸或刷新率排除的源模式。Pixio 在第二个口时源模式集是 12 条：6 个尺寸各有 8 位（21）与
10 位（31）两份，3840×2160 排第一（开发板实测的枚举行，尺寸数由主机单测按板上 EDID 现算核对）。

判定是纯函数 `RkgDispCalcHdrSourceModeFormat`（`driver/dispout_calc.c`），源模式枚举对每条模式调用一次。五个条件按
顺序判，第一条不成立的就是原因码（`RKG_DISP_HDR_SRC_*`，`driver/dispout_regs.h`）：

| 顺序 | 条件 | 不成立时的原因码 | 枚举的日志 |
|---|---|---|---|
| 1 | `HdrCaps` 的有效值恰为 1 | `SWITCH` | 不写：路径不走 HDR |
| 2 | `SetTimings` 非 0 | `SET_TIMINGS` | 不写 |
| 3 | 路径的目标报链路能力位 2（`HighColorSpace`） | `LINK` | 不写 |
| 4 | 该口的桌面窗口（`DeskWin[口]`）是 CLUSTER1、CLUSTER2 或 CLUSTER3 | `WINDOW` | 写一行 `W` |
| 5 | 模式的宽高不为 0，宽不超过 4096、高不超过 4320 | `SIZE` | 写一行 `W` |

硬件依据：

- RK3588 的 VOP2 只按 AFBC 扫 10 位 RGB [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:392-397]；AFBC 解码器
  只在 Cluster 窗口里，Esmart 窗口的修饰符表只有线性 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1128、1203]。
  桌面在 Esmart 窗口上时（`DeskCluster` 对应的位为 0，或第一个口没有换到 CLUSTER2），dwm 的 10 位 AFBC 主表面每帧
  都被翻页核对降级（`10-bit afbc needs a cluster window`），画面停在上一帧。此时不报 10 位源模式，系统打开 HDR 后
  保持 SDR，桌面正常显示。
- 窗口的输入上限是 4096×4320 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2565]。目标模式表的上限是
  4096×2304，现有模式都在上限之内。
- 3840×2160 没有额外限制。10 位与 8 位的 AFBC 主表面都是每像素 32 位，走同一张 Cluster 写表，只有 `WIN_CTRL0` 的
  格式码与 `AFBCD_CTRL` 的 AFBC 格式码不同。Cluster 的行缓冲在输入宽 2048～4096 时按半行模式工作
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:503-511]。
- 线路位深与源模式无关：3840×2160@60 的码率容不下 10 位，线路是 RGB 8 位，10 位扫描经抖动降到 8 位；桌面是
  1920×1080 还是 3840×2160 不改变这一点。

10 位源模式在后续各环的处理与 8 位的相同，没有按尺寸拒绝的地方：

| 环节 | 对格式 31 的处理 |
|---|---|
| `IsSupportedVidPn` | 不看像素格式；只核路径字段、拓扑与缩放计划 |
| `CommitVidPn` 的源模式校验 | `RkgDispCalcCommitSourceFormatOk`：两个开关成立时收 31；行距只要求不小于宽 × 4 |
| 时序提交 | 只看目标模式与输出色彩空间，不看源模式 |
| 主表面分配与选段 | AFBC 的 31 进光圈段；D3D 用户态驱动按 AFBC 建 10 位主表面的条件里没有尺寸上限 |
| 每帧翻页 | 31 加 AFBC 在 Cluster 窗口上放行，与枚举的第 4 条是同一个判定（`dispout_calc.c` 的 `RkgDispCalcWinScans10Bit`） |
| Cluster 的 AFBC 写表 | 源宽高不超过 4096×4320，与枚举的第 5 条同值 |

被排除时的原因行：`W disp.vidpn: enum: path <s>-><t>: <n> source mode(s) not reported in fmt 31 for hdr, the first is
<宽>x<高>: <原因> (desktop window <窗口号>, source size limit 4096x4320; …)`。同一目标同一原因只写第一次，之后只计数。

### 打开 HDR 时系统选哪个桌面尺寸

打开 HDR 时系统按保存的显示配置重新套用，源模式的尺寸取保存的桌面分辨率，不取当前生效的分辨率 [推断]。依据是
开发板实测的调用次序：桌面以不保存的方式换成 3840×2160（`ChangeDisplaySettingsEx` 的标志为 0，只在当次生效
[网页: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsexw]）之后打开
HDR，系统在没有 pivot 的枚举（驱动上报 12 条，含 3840×2160 的 31）之后第一步就 pin 源 1920×1080，全程没有就
3840×2160 的源模式调用 `IsSupportedVidPn`，驱动也没有拒绝行；关闭 HDR 之后桌面仍是 1920×1080。保存的桌面分辨率
是 1920×1080 时，结果与桌面原来就是 1920×1080 时相同。

因此在 3840×2160 桌面上核对 HDR 之前，要用会保存的方式换分辨率：在"设置 › 系统 › 屏幕"里选分辨率并保留更改，或
调用 `ChangeDisplaySettingsEx` 时带 `CDS_UPDATEREGISTRY`。`is supported:` 行的 `fmt 31` 写出系统 pin 的 10 位源模式是
哪个尺寸。

## 测试的分工

电脑单测覆盖解析字段与纯函数：`test/edid_test.c` 的 `TestColorimetry`（两台真实 EDID 逐字段、构造输入与坏输入）、`TestColorimetryQuery`（`RkgDispEdidColorimetryQuery` 的 52 字节与门槛：两台真实 EDID、`EdidInfoValid` 置 1 与 0 结果相同、空缓存与三种长度不符（128 字节、383 字节、声明 3 块而缓存只有 256 字节）、没有上下文与目标号越界）与 `hosttest_disp` 的以下各节（`D100` 在 `test/disp/test_path.c`，其余在 `test/disp/test_color.c`）：`D105`（链路能力位）、`D106`（类型 19 的填值，含线路位深取自 `RkgDispCalcWireFormat` 的那一步）、`D107`（在开发板次序中类型 19 的时点——EDID 已读进缓存、模式表尚未生成——直接调纯函数，类型 19 的 52 字节与建模式表一侧现算的逐字段相同，`SetTimings` 取 0 与 1 各一遍；次序里的描述符查询（类型 20）在驱动侧，不改变缓存与 `EdidInfoValid`，主机单测不调用它）、`D115`（DRM 信息帧的 30 字节与校验和、元数据收取的六种结果、AVI 的 BT.2020 色度）、`D116`（信息帧的八个字按 dw-hdmi-qp 打包、`PKT_EN` 的 bit17、第一个口白名单恰好放行这八个字、快照 `PKT_EN` 掩码含 bit17）、`D117`（元数据交接：收下的两类落进待写槽、不收的一个字节都不写、热插拔线程按 HDR 开着与序号变化才重写）、`D100`（时序提交的色彩空间 0、4、12、30、31 与复制模式、`FirstPortModeset` = 0 的两条拓扑门槛）。DDI 层的开关判定（恰为 1 才应答、不设时逐项不变、目标与原因的去重）与色彩空间切换的硬件动作不进电脑单测，归开发板判据——不设开关时 `advcolor.ps1` 读数与内核日志必须和改动前逐字相同（含 `qai unknown types: QUERYCOLORIMETRYOVERRIDES(19)=2`），设 1 时 Pixio 应为 `supported=1`、`hdrSupported=1`、`wideColorSupported=0`、`hdrUserEnabled=0`，Linkr 三个读数仍为 0；删开关后回到不设的读数。见 [testing](testing.md)。

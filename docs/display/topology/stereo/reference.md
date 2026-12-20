# 立体 3D 的参考

本文件登记接口常量、私有数据字段、日志行与计数。日志格式串从生产代码逐字摘录；程序输出英文。

## EDID 与能力常量

| 项 | 值/含义 | 位置 |
|---|---|---|
| `HDMI_3D_STRUCTURE_FRAME_PACKING` | 0；唯一输出的 3D 结构 | `driver/dispout_s3d.h` |
| `HDMI_3D_STRUCTURE_TOP_AND_BOTTOM` / `SIDE_BY_SIDE_HALF` | 6 / 8；EDID 解析认得，显示输出不实施 | 同上 |
| `RKG_S3D_SOURCE_MAX_KHZ` | 600000 kHz，源端字符率上限 | 同上 |
| `RKG_S3D_SVD_NONE` | 0xFFFFFFFF；非 SVD 模式没有序号 | 同上 |
| `RKG_S3D_CAPS` | `Present`、`Multi`、`Mandatory`、`FpSvdMask`、`Reason`；`FpSvdMask` bit i 对视频数据块第 i 个 SVD，必备三条不进位图 | 同上 |
| VSDB 原因码 | `NONE`、`BAD_ARG`、`TRUNCATED`、`SHORT`、`NO_VIDEO`、`SHORT_CAPS`、`PAST_END`、`SHORT_MULTI`；`NONE` 只表示块能读完，不表示声明 3D | `driver/dispout_s3d.h` |
| `Fp3d` | 模式可帧封装；模式收集时按必备、SVD/逐条列表、逐行与链路上限确定，重复模式按或合并 | `driver/dispout_edid.h` |
| `Stereo3d` | `3D_Present` 且收下的模式表至少一条 `Fp3d`；进入 `MonitorLinkInfo.Capabilities.Stereo` | 同上 |

## 模式与 HDMI 信息帧常量

| 项 | 值/含义 |
|---|---|
| 帧封装时序 | `clock × 2`；`VDisplay/VSyncStart/VSyncEnd` 各加一个二维 `VTotal`；`VTotal × 2` |
| `RightLine` | 二维 `VTotal`，右视图在有效区中的起始行 |
| `GapLines` | 二维 `VTotal - VDisplay`，两个视图之间的有效空白行数 |
| 3D VSI 字节 | `81 01 05 2A 03 0C 00 40 00` |
| 3D VSI 内容字 | `0x00050181`、`0x000C032A`、`0x00000040` |
| 2D 尾随 VSI 字节 | `81 01 04 6B 03 0C 00 00` |
| 2D 尾随 VSI 内容字 | `0x00040181`、`0x000C036B`、`0x00000000` |
| `RKG_DISP_VSI_STATE_*` | `OFF`、`3D`、`2D_TRAILER`、`UNKNOWN`；只有读回确认才记录前三者 |
| `RKG_DISP_HDMIQP_VSI_TX_EN` / `VSI_FIELDRATE` | 厂商信息帧使能位与 field-rate 位 |
| `PortAppliedStereo` / `PortOutClockKhz` | 每口点亮成的立体状态与真正输出时钟；帧封装时是加倍值 |

## VSI 状态结果

| 路径 | 状态结果 |
|---|---|
| 写 3D/2D 帧 | 内容、field-rate 与使能位都读回无误才记请求的状态；开始写硬件后访问被拒或读回不匹配记 `UNKNOWN`；打包前提、入口前提/映射或时钟守卫问题发生在写硬件前，状态保持 |
| 明确关闭 | 访问被拒记 `UNKNOWN`；`VSI_TX_EN` 读回已清记 `OFF`；读回确认 `VSI_TX_EN` 仍置位表示硬件确定还在发原帧，状态保持；时钟守卫跳过表示一笔未写，状态保持 |
| 快照 SNAP 写回 | 输出时钟与立体记账归零；写回前不是 `OFF` 就记 `UNKNOWN` |

## `RKG_SURF_PRIV` 立体字段

`Magic = 'TKGR'`、`Version = 1`、结构 56 字节不变。与本模块有关的字段偏移：

| 字段 | 偏移 | 立体取值 |
|---|---:|---|
| `Flags` | 6 | bit0 = 立体，其余位为 0 |
| `ArraySize` | 36 | 2 |
| `RightOffset` | 44 | 右视图相对分配起点的字节偏移，4 KiB 对齐 |
| `Modifier` | 48 | `RKG_SURF_MOD_LINEAR`（0） |

`RightOffset` 与旧名 `Reserved` 是同一格；非立体表面 `Flags` 与 `RightOffset` 仍为 0。UMD 建立体主表面时生产布局取 `allocation_size = 2 × RightOffset`。内核与打开方验收的是下限：`RightOffset + pitch × height ≤ allocation_size`；它们不强制生产布局必须等于 `2 × RightOffset`。

内核核对次序：魔数/版本、未知 Flags 与非立体时偏移非 0、宽高、单 mip/单采样/层数、格式、普通线性行距；立体再按未知 Flags、非线性修饰符、层数不是 2、偏移未 4 KiB 对齐、偏移小于一个视图、两个视图超过分配核对。拒绝原因串见 `driver/surfdesc.h` 与 `driver/dispout_s3d_calc.c`。

## 内核日志行

下表保留格式串里的占位符；同一行跨行的字符串在这里接成一行。

| 日志格式串 | 级别 | 含义 |
|---|---|---|
| `disp.edid: port %u 3d: present %u multi %u, frame packing modes %u (%s)` | `I` | 两个 HDMI 口成功解析后各一行，列出尺寸@刷新率 |
| `disp.vidpn: source %u stereo source modes %lu for target %u` | `I` | 一条源/目标路径新增立体源模式数；同一签名只写一次 |
| `disp.vidpn: %s: path %lu->%lu stereo pair rejected: source type %lu (%s) %lux%lu, target %lux%lu fp3d %lu interlaced %lu: %s (status 0x%08x; later ones of this reason are only counted)` | `W` | 配对拒绝的完整字段 |
| `disp.vidpn: enum: path %u->%u: pinned stereo source %lux%lu has no frame-packing progressive target mode of the same size (the target mode set is left alone; later ones for this target are only counted)` | `W` | pin 立体源后无同尺寸逐行帧封装目标模式 |
| `disp.vidpn: link info: target %lu caps 0x%x, stereo %s (stereo3d %u), wide color %s (colorimetry block %u: bt2020 %u xvycc %u), hdr %s (hdr static metadata block %u: st2084 %u hdr gamma %u), dithering rgb 8bpc %s%s%s (%lu so far)` | `I` | `MonitorLinkInfo` 能力一次一签名的完整行 |
| `disp.vidpn: commit: source %lu stereo source has %Iu targets (field Type = %lu, stereo sources are limited to one target): rejected (status 0x%08x; later ones of this reason are only counted)` | `W` | 立体源复制拓扑拒绝 |
| `disp.mode: stereo: source %lu has no hdmi target for the right-view window (target mask 0x%lx): commit failed before recording it` | `W` | 右窗找不到 HDMI 口，硬件未动前提交失败 |
| `disp.mode: stereo: source %lu cannot borrow the first overlay window for the right view (target mask 0x%lx, port %lu): commit failed before recording it` | `W` | 第一个叠加窗口借不到，硬件未动前提交失败 |
| `disp.mode: stereo: source %lu %s stereo (type %lu, target mask 0x%lx): overlay and hardware cursor %s` | `I` | 提交成功后 `%s` 分别为 `entered`/`left`；尾部分别为 `yield to the os compositor and software cursor`/`are usable again` |
| `disp.mode: port %lu frame packing %ux%u@%u: clock %u khz, vtotal %u, right view at line %u` | `I` | 帧封装输出时序；时钟与 vtotal 是加倍后的值 |
| `disp.hdmi: port %u vsi %s: state %s -> %s, mode %ux%u clock %u khz, readback ok (contents 0x%08x 0x%08x 0x%08x, pkt_en 0x%08x, repeats %u)` | `I` | 3D/2D 尾随帧读回确认；同状态重写只计数，每 16 次补一行 |
| `disp.hdmi: port %u vsi unknown: state %s -> unknown during %s (%s); the hardware is not confirmed off` | `W` | 写帧的访问拒绝/读回不匹配，或关闭时访问被拒；硬件不能写成已停 |
| `disp.hdmi: port %u vsi off: state %s -> off, pkt_en 0x%08x` | `I` | 使能位读回已清 |
| `disp.hdmi: port %lu vsi off: dvi sink, no 3d/2d vendor infoframe is written` | `I` | DVI 接收端不写 3D/2D VSI，只清软件记着的旧状态 |
| `disp.mode: port %lu vsi %s failed for %ux%u clock %u khz (%s%s); treating the mode program as failed` | `E` | 完整点亮中写帧失败或时钟守卫跳过，整次模式编程失败 |
| `disp.mode: port %lu vsi off failed during %s (%s); shutdown continues, vsi state %lu` | `W` | 关停时关闭失败但其余关停继续 |
| `disp.mode: port %lu vsi off skipped during %s: controller clocks were already off, state %lu unchanged (not confirmed off)` | `I` | 关停时控制器时钟已关，状态保持、不能确认已停 |
| `disp.mpo: stereo source %lu port %lu: right view borrows overlay %s (slot %lu, vp %lu); overlay planes yield while stereo is active` | `I` | 借用窗口、槽与 VP |
| `disp.mpo: stereo source %lu port %lu: right view overlay %s closed and returned` | `I` | 关窗读回确认后归还 |
| `disp.mpo: stereo source %lu port %lu: right view overlay %s close is not confirmed; the borrow and the possibly-open hardware state are kept together, the pool window is not reused` | `W` | 关闭未确认且窗口可能开着，借用保留 |
| `disp.mpo: stereo source %lu port %lu: right view overlay %s close is not confirmed, but no stereo right-view table had been issued; only the reservation record is returned` | `W` | 关闭未确认但从未发出右表，只清预约 |
| `disp.mpo: caps source %lu: Src[%lu].Stereo = 1, target mask 0x%lx: overlay planes are not supported while this stereo source is active; 0 planes returned (reason logged once, later ones counted)` | `W` | 叠加能力让出 |
| `disp.mpo: caps source %lu: Src[%lu].Stereo = 0 after stereo yield: overlay plane capabilities are restored` | `I` | 离开立体后的第一次能力查询恢复 |
| `disp.cursor: SetPointerShape declined: source %lu flags 0x%lx %lux%lu pitch %lu hot (%lu,%lu): Src[%lu].Stereo = 1, target mask 0x%lx; hardware cursor yields while this stereo source is active; STATUS_UNSUCCESSFUL, the system draws this pointer in software (reason logged once, later ones counted)` | `W` | 硬件光标让出 |
| `disp.cursor: shape: source %lu Src[%lu].Stereo = 0 after stereo yield: hardware cursor shapes are usable again` | `I` | 离开立体后的第一次形状入口恢复 |
| `disp.flip: source %lu stereo: %s (first verdict %u, alloc stereo %u, right offset 0x%llx, flags 0x%x)` | 首见 `I`/`W` | 五种翻页结论；`temporary mono unexpected` 用 `W` |
| `disp.flip: stereo rewrite port %lu source %lu failed before any write: %s (right pa 0x%016llx, borrowed window %lu, main pa 0x%016llx)` | `W` | 恢复重写排不出右窗表，左窗也不写 |
| `disp.flip: port %lu stereo mode switch: the synchronized desktop/right-view write group cannot be built (desktop writes %u, right writes %u); nothing written` | `W` | 慢路径合组写表排不出，一笔不写 |
| `disp.vop2: stereo switch port %lu 0x%08x -> 0x%08x %s: %s %lu write(s) in one synchronized group (right view %s), polls %lu %lu ms, readback 0x%08x cfg_done 0x%08x` | `I`/`W` | 慢路径合组写与读回结果 |

计数：`StereoRightReject[port]` 记借还失败；`MpoStereoYielded/Rejects` 记叠加让出与拒绝；`CursorStereoRejects` 记光标让出；`FlipDowngrade` 与各原因计数覆盖立体整笔不写；VSI 重复重写只加 `VsiRepeat`。

## UMD 日志

- `CreateSharedResource #%u: stereo primary layout rejected %ux%u pitch %u: %s`
- `CreateResource #%u: stereo primary rejected: ArraySize=%u is not 2: hResource=%p %ux%u format=%u MipLevels=%u samples=%u pPrimaryDesc Flags=0x%x`
- `CreateResource #%u: stereo primary layout unsupported: hResource=%p %ux%u format=%u ArraySize=%u MipLevels=%u samples=%u pPrimaryDesc Flags=0x%x: %s`
- `CreateResource #%u: stereo primary rejected: format %s (%u) is not scanout-capable with the required linear layout: hResource=%p %ux%u ArraySize=%u BindFlags=0x%x pPrimaryDesc Flags=0x%x`
- `OpenResource #%u: stereo surface rejected: %s (hAllocation=0x%x %ux%u pitch %u mod 0x%llx mip %u array %u samples %u Flags=0x%x RightOffset=%u allocation %llu)`
- `PresentCb%s skipped #%u: %s (hSurface=%p hAllocation=0x%x hDst=%p dstAllocation=0x%x srcSub=%u dstSub=%u Flags=0x%x stereo=%u/%u MiscFlags=0x%x)`；立体 Flip 的源子资源不能表示整个两视图分配时原因是 `stereo flip input cannot express the whole two-view allocation`。

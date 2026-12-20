# 隔行输出的设计

本文件写 EDID 与模式、VOP2 时序、VidPN 与扫描行的规则，以及并发与设计选择。

## DSP-TOP-ILACE-EDID EDID 与模式

`RKG_DISP_EDID_MODE` 在 `Vic` 之后加 `Interlaced`（1 = 隔行）。纵向四值一律存整帧的值，与 Linux `drm_display_mode` 的口径相同：1080i60 存 1080/1084/1094/1125。

### DTD

EDID 对隔行的编码有两种口径：一部分 HDTV 的详细时序按时场高编码（1080i60 的场高 540），其余按整帧高编码。解析照 Linux `drm_mode_do_interlace_quirk`：

- 标志位 bit7 置位时标记隔行。
- 有效宽高等于 CEA 隔行表某项的（宽，整帧高的一半）时，纵向四值乘 2、总行数再或 1。表有七项：1920×1080、720×480、1440×480、2880×480、720×576、1440×576、2880×576。
- 不满足换算条件时纵向值不变，只记隔行（1600×540 这类非 CEA 尺寸）。
- 立体位（bits 6:5）仍拒绝。Linux 同样不收 DTD 的立体位。

### VIC

CTA 视频数据块里的 VIC 按 `edid_cea_modes_1` 收录。隔行的九项是 5、10、11、20、25、26、39、40、46；每项在表里写整帧的四值，末列标记隔行。1080i60（VIC 5）是 74 250 kHz、1920/2008/2052/2200、1080/1084/1094/1125，1080i50（VIC 20）总列 2640。

- 带像素重复（`DRM_MODE_FLAG_DBLCLK`）的隔行 VIC 6、7、21、22、44、45、50、51、54、55、58、59 不收录。
- 表里的 10、11、25、26 是 2880 宽的像素重复格式（逻辑宽 1440），列出它们是为了让 SVD 能换出 VIC；查表之后按"隔行的 1440 或 2880 宽"过滤掉，不建模式。理由：模式结构没有重复标记，输出原样会让 VOP2 按 2880 个像素取数。
- 其余过滤照旧：像素时钟不超过链路上限（隔行时时钟就是一场的像素时钟，不翻倍）、有效宽高不超过端口上限。

### 模式比较与场频

- `RkgDispCalcModeSame` 比较像素时钟、有效宽高、总宽高与隔行位。1080i60 与 1080p30 的五项时间参数完全相同，只有隔行位不同；不比较它会把两者当成一条。
- 去重键同样含隔行位：隔行 DTD 与同尺寸、同帧频的逐行 CTA 项不合并，也不会被换成逐行的 CTA 项。
- `RkgDispCalcModeHz` 与 `RkgDispCalcModeMilliHz` 对隔行按场频算：时钟 × 2 ÷ 总像素数。1080i60 是 60 Hz，1080i50 是 50 Hz。VOP2 每场一次帧开始中断，本驱动按中断间隔测出的刷新率也是场频，两处口径一致。

### 目标 2

`RkgDispDpModeTable` 在进 DP 判据之前原地去掉隔行项，丢掉几条单独计数，第一次写一行 `I`（个数、端口、原因 "interlaced modes are not offered on the dp target"）。理由：DP 输出通路不在本模块，DP 控制器的隔行没有验证过。DP 判据本身也会回"隔行"这一原因，前置过滤让日志汇总成一条，而不是混进按原因去重的 `D` 行。

## DSP-TOP-ILACE-TIME VOP2 时序

隔行时先按 Linux `drm_mode_set_crtcinfo` 的 `CRTC_INTERLACE_HALVE_V` 把纵向四值各除以 2，再按 `vop2_crtc_atomic_enable` 写两场：

- 第一场：`VACT_ST_END` 取半场的有效区，`vact_st = vtotal − vsync_start`。
- 第二场：`VS_ST_END_F1` = `vtotal << 16 | (vtotal + vsync_len)`；`VACT_ST_END_F1` 的第一行是 `vtotal + vact_st + 1`，到该场有效区末尾。
- `VTOTAL_VS_END` 的总行数写 `vtotal + vtotal + 1`。
- `LINE_FLAG` 取第二场的有效结束行（1080i60 是 1123）；逐行取第一场（1080p60 是 1121）。
- 后处理区多写一笔 `POST_DSP_VACT_INFO_F1`（1080i60 是 `0x02470463`）；`POST_DSP_VACT_INFO` 取第一场（`0x00140230`）。
- `DSP_CTRL` 置 P2I、场极性与隔行三位（`0xE0`）。逐行时这三位恒 0。

写表的笔数按模式定：

| 模式 | 时序字 | 后处理 |
|---|---|---|
| 逐行 | 5 笔：`HTOTAL_HS_END`、`HACT_ST_END`、`VTOTAL_VS_END`、`VACT_ST_END`、`PRE_SCAN_HTIMING` | 2 笔 |
| 隔行 | 7 笔：前四个之后加 `VS_ST_END_F1`、`VACT_ST_END_F1`，`PRE_SCAN_HTIMING` 最后 | 3 笔 |

- `RkgDispCalcVpTiming` 回实际笔数，调用方按返回值写。写表缓冲按最大 7 笔开（`RKG_DISP_VP_TIMING_WRITES` = 7），常量 `RKG_DISP_VP_WRITE_COUNT` = 5、`RKG_DISP_VP_WRITE_MAX` = 7，静态断言钉住 `RKG_DISP_VP_TIMING_WRITES` 等于 `RKG_DISP_VP_WRITE_MAX`。缓冲装不下整组时回 0、一个字都不写。
- 逐行模式的五笔与起点逐笔相同；单测钉住 1080p60 的四个字。
- 第一个口的换模式六步与固件时序比较经过同一组函数，没有另写一套。固件读回是隔行时仍按现行规则不当作"固件模式"，换到隔行时走六步。
- 复制模式：两个口各用自己的时序，复制的两个口都可以是隔行；隔行与逐行混合也按各自时序写。目标 2 的 `RkgDispCalcDpVpTiming` 对隔行回 0、一笔不写。
- 窗口的几何在隔行时不变：P2I 把整帧逐行取数转成两场输出，窗口仍按整帧的 1080 行写（厂商内核按 `vdisplay` 而不是减半后的值核对窗口）。

## DSP-TOP-ILACE-VIDPN VidPN 与扫描行

报告给系统的整组值（`RkgDispCalcReportSignal`）：

| 项 | 隔行的取值 | 1080i60 的例子 |
|---|---|---|
| `ActiveSize` | 整帧的有效宽高 | 1920×1080 |
| `TotalSize` | 整帧的总宽高 | 2200×1125 |
| `VSyncFreq` | 场频，毫赫作分子、1000 作分母 | 60000/1000 |
| `HSyncFreq` | 像素时钟 ÷ 总列数，分母 1 | 33 750/1 |
| `PixelRate` | 一场的像素时钟 | 74 250 000 |
| `ScanLineOrdering` | `D3DDDI_VSSLO_INTERLACED_UPPERFIELDFIRST`（2） | 2 |

- 逐行的取值与起点相同：`VSyncFreq` 仍是像素时钟 ÷ 总像素数，扫描顺序 1。
- 目标模式集与监视器源模式集经同一个函数取值，两边报的是同一组值；两边对不上时系统会认为目标模式没有可用的监视器模式。
- 提交时扫描顺序从系统 pin 回的目标模式的 `ScanLineOrdering` 取出，按目标记进提交计划（`TgtScan[]`），再传给匹配函数。
- `RKG_DISP_SIGNAL_KEY` 不加扫描顺序字段。理由：这个结构是报告值与 pin 值之间的换算结果，系统 pin 回的目标模式里扫描顺序是 `D3DDDI_VSSLO_*` 的独立字段，不在那几项时序里；把它写入键会让同一个值有两处来源。扫描顺序另作匹配函数的一个参数，与键一起决定选哪一条。
- 匹配：`RkgDispCalcModeMatch` 先按扫描顺序筛掉不同类的条目。逐行照原样比较（与没有隔行之前逐字节相同）；隔行比四项时序（有效宽高、总宽高、像素时钟）与场频的毫赫值。1080i60 与 1080p60 的宽高、总尺寸与场频都相同，只有扫描顺序不同。
- 扫描顺序只收逐行（1）与隔行上场优先（2）。隔行下场优先（3）、未初始化（0）与 OTHER（255）写一行原因（对象：源与目标；字段：`ScanLineOrdering`；取值：原值）并拒绝。理由：VOP2 的 `INTERLACE` 位不带场序，下场优先没有对应的时序。
- 日志：报告值写一行 `disp.vidpn: target <t> timing (…): … interlaced\|progressive`（每进程第一次）；DP 目标的过滤写一行 `I`；扫描顺序与模式对不上写一行 `W`。

HDMI 一侧：

- AVI 的 VIC 取点亮模式的 CTA VIC；隔行 DTD 没有 VIC 时写 0（AVI 写 0 表示"没有格式号"）。
- PHY 的锁相环按一场的像素时钟取档。1080i60 的 74 250 kHz 对应码率 742 500 kHz，在 21 档表里，不需要改表。
- HDMI 控制器一侧没有隔行专用的寄存器；参考只在刷新率算式里按隔行乘 2。

扫描行（`RkgDispGetScanLine`）：

- 隔行时读 VOP2 的行计数 `dsp_vcnt`（`SYS_CTRL_STATUS0`～`3` 的 `[28:16]`，按 VP 号隔 4 字节）。它数的是整帧，即两场合计、范围 0～`VTOTAL`−1；按整帧总行数取模。
- 行计数的 0 是帧首（场同步脉冲的起点），不是第一个有效行：第一场的有效区从 `DSP_VACT_ST_END` 的高半字起，第二场从 `DSP_VACT_ST_END_F1` 的高半字起（VOP2 自己写的是半帧总行数 + 起始行 + 1）；行号 = 计数 − 该场起点，两场之外算消隐并报最后一有效行。相位依据与换算见 [扫描行](../../scanout/scanline/design.md)。
- 为什么不用时间估算：一场只有整帧的一半时间，估算会把行号算快一倍。
- 逐行按时间估算（VOP2 的逐行当前行寄存器没有查到），估出来的是同一个行计数口径，再减 `DSP_VACT_ST_END` 的高半字；相位依据与换算见 [扫描行](../../scanout/scanline/design.md)。
- 有效行数取本口 VP 的 `DSP_VACT_ST_END`：隔行时这个字只描述一场，整帧的有效行数是结束行减起始行的两倍。寄存器里还没有时序（有效行为 0）或总行数不合理时算不出来，写一行 `W` 并回 `STATUS_DEVICE_NOT_READY`。

板上脚本 `tools/board/display-mode.ps1`：

- `-Interlaced` 只与 `-Native` 合用。目标模式的 `scanLineOrdering`（偏移 60）写 2，刷新率按场频；逐行请求显式写 1，避免从隔行换回逐行时沿用隔行的值。
- 标准时序表加 `1920x1080i@60` =（2200、1125、74 250 000）与 `1920x1080i@50` =（2640、1125、74 250 000）。
- `-ListModes` 的键在宽高之后写 `i`（`1920x1080i@30`），与同宽高、同帧频的逐行（`1920x1080@30`）分开；键里的刷新率取 DEVMODE 的 `dmDisplayFrequency`，隔行模式报帧频（1080i60 列成 `1920x1080i@30`）；`i` 来自 DEVMODE 的 `dmDisplayFlags` 的 `DM_INTERLACED`（`0x2`）。
- `-Native -Interlaced` 的预检查查带 `i` 的键，`-Hz` 那个场频折半成帧频再比：模式表里只有同宽高、同帧频的逐行时，不做改动。
- 不给 `-Hz` 时目标的刷新率取当前模式的 `dmDisplayFrequency`，脚本不折算：当前已经是 1080i 时那是帧频 30，`-Native -Interlaced` 交成 1080i30；要 1080i60 就显式给 `-Hz 60`。

## 并发、IRQL 与加锁

- 所有纯函数不读寄存器、不取锁，任意 IRQL 可调。
- EDID 解析与模式表在写缓存那一次完成，读侧持 `Disp->Lock` 取快照；隔行位随模式结构一起拷贝，没有单独的共享状态。
- 时序字与 `DSP_CTRL` 在点亮与换模式的路径里写，调用方已持 `Disp->Lock`（与逐行相同）。
- `GetScanLine` 不拿锁、不分配、不写日志（失败时限流），可在 DISPATCH / DIRQL 调；隔行分支多读一个 `SYS_CTRL_STATUS`，同样是只读。
- 提交时的扫描顺序与匹配在 `Disp->Lock` 之外算（模式表先取快照），与逐行相同。

## 数据结构与归属

| 字段 | 内容 | 归属与访问 |
|---|---|---|
| `RKG_DISP_EDID_MODE.Interlaced` | 1 = 隔行，纵向四值是整帧值 | EDID 解析写；模式表、时序、报告只读 |
| `RKG_DISP_EDID_MODE.Vic` | CTA VIC，0 = 仅来自 DTD | 同上；AVI 与线路格式按它取 |
| `RKG_DISP_SIGNAL_KEY` | 报告给系统的时序（宽高、总尺寸、像素时钟、有理数刷新率、行频） | 报告与 pin 之间换算；不含扫描顺序 |
| 提交计划的 `TgtScan[]` | 每个目标 pin 住的扫描顺序（`D3DDDI_VSSLO_*`） | 提交入口写；匹配与换模式读 |
| `RKG_DISP_SCAN_DESC` | 扫描行的输入：VP 的行计数、总行数、有效行数与逐行的帧长 | `GetScanLine` 填；纯函数只读 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 纵向四值存整帧值 | 与 Linux `drm_display_mode` 同一口径；窗口几何、时序换算与报告都以整帧为基准，只有写两场时临时除 2 | 存一场的值，用时再乘 2 | 代码：`RkgDispEdidModeInterlaceQuirk`；[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1533-1540] |
| DTD 按 CEA 表换算，七项 | 与 Linux `drm_mode_do_interlace_quirk` 相同；CEA 的隔行 DTD 有的按场高编码，有的按整帧 | 一律乘 2；一律不乘 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:3483-3514] |
| 收九项隔行 VIC，像素重复的丢掉 | 收的是 Linux 表里带 `INTERLACE`、不带 `DBLCLK` 的各项；模式结构没有重复标记，2880 宽原样输出会让 VOP2 按 2880 个像素取数 | 只收 5 与 20；收像素重复档并另加重复标记 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:786-1110] |
| 隔行位进入模式比较与去重键 | 1080i60 与 1080p30 的五项时间参数相同，不比较会把两者当成一条 | 只比时间参数 | 代码：`RkgDispCalcModeSame` |
| 场频 = 时钟 × 2 ÷ 总像素数 | VOP2 每场一次帧开始中断，驱动测出的刷新率与系统看到的中断节拍都是场频 | 报帧频（30 Hz），与中断节拍不一致 | 代码：`RkgDispCalcModeHz`；[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:930-945] |
| 时序按 Linux 的两场算式写七笔 | VOP2 的 F1 两个寄存器只在隔行时用；总行数写 `2vtotal+1`、`LINE_FLAG` 取第二场都是参考的做法 | 只写逐行的五笔，靠 P2I 自行分场 | [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1759-1890] |
| `DSP_CTRL` 加一个"隔行"入参 | 整字由纯函数给出，三位只在隔行时置；逐行的整字与起点逐位相同 | 调用方另置三位 | 代码：`RkgDispCalcVpDspCtrl`；[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.h:650-653] |
| 报告场频与隔行上场优先 | 系统按 `VSyncFreq` 原值把 pin 住的目标模式带回，提交按同一个数比较 | 报帧频 30 Hz | [SDK: shared/d3dkmdt.h:525-565]、[SDK: shared/d3dukmdt.h:1164-1168] |
| `RKG_DISP_SIGNAL_KEY` 不加扫描顺序 | 扫描顺序是系统 pin 值里的独立字段，不在那几项时序里；加字段会让同一个值有两处来源 | 键里加 `Interlaced`，匹配时不再传参 | 代码：`RkgDispCalcModeMatch`、`RkgDispVidpnPinnedTargetMode` |
| 目标 2 的 DP 表滤掉隔行 | DP 控制器的隔行没有验证过，输出通路不在本模块 | 在 DP 上也输出隔行 | 代码：`RkgDispDpModeTable` |
| 扫描行读 `dsp_vcnt` 取模 | 隔行时寄存器数的是整帧，按时间估算会把行号算快一倍；超过总行数只可能读在改写总行数的那一帧 | 隔行也按时间估算 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6063-6078] |
| 板上脚本的 `i` 键与扫描顺序 2 | 1080i60 与 1080p60 的宽高、刷新率相同，不交扫描顺序系统会挑到逐行那条 | 只按宽高与刷新率请求 | 代码：`tools/board/display-mode.ps1` |

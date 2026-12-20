# 隔行输出的参考

本文件写模式字段、收录的 VIC、常量、日志行、板上脚本的参数与计数器。

## 模式字段

| 字段 | 隔行的取值 | 说明 |
|---|---|---|
| `Interlaced` | 1 | 0 = 逐行。纵向四值是整帧值 |
| `Vic` | CTA VIC；0 = 仅来自 DTD | 1080i DTD 通常没有 VIC，AVI 写 0 |
| `ClockKhz` | 一场的像素时钟 | 1080i60 是 74 250，不翻倍 |
| `HDisplay`/`HSyncStart`/`HSyncEnd`/`HTotal` | 整帧的行参数 | 1080i60：1920/2008/2052/2200 |
| `VDisplay`/`VSyncStart`/`VSyncEnd`/`VTotal` | 整帧的场参数 | 1080i60：1080/1084/1094/1125 |

## 收录的隔行 VIC

| VIC | 时钟（kHz） | 有效宽高 | 总宽高 | 说明 |
|---|---|---|---|---|
| 5 | 74 250 | 1920×1080 | 2200×1125 | 1080i60，正极性 |
| 10 | 54 000 | 2880×480 | 3432×525 | 2880×480i60 4:3，像素重复，不建模式 |
| 11 | 54 000 | 2880×480 | 3432×525 | 2880×480i60 16:9，像素重复，不建模式 |
| 20 | 74 250 | 1920×1080 | 2640×1125 | 1080i50，正极性 |
| 25 | 54 000 | 2880×576 | 3456×625 | 2880×576i50 4:3，像素重复，不建模式 |
| 26 | 54 000 | 2880×576 | 3456×625 | 2880×576i50 16:9，像素重复，不建模式 |
| 39 | 72 000 | 1920×1080 | 2304×1250 | 1080i50（72 MHz，场同步负极性） |
| 40 | 148 500 | 1920×1080 | 2640×1125 | 1080i100 |
| 46 | 148 500 | 1920×1080 | 2200×1125 | 1080i120 |

表里逐行 91 档与隔行 9 档共用一张表，末列 1 = 隔行。带 `DRM_MODE_FLAG_DBLCLK` 的隔行 VIC（6、7、21、22、44、45、50、51、54、55、58、59）不收录。

## 常量

| 名字 | 值 | 含义 |
|---|---|---|
| `RKG_DISP_SCAN_PROGRESSIVE` | 1 | `D3DDDI_VSSLO_PROGRESSIVE` |
| `RKG_DISP_SCAN_ILACE_UPPER` | 2 | `D3DDDI_VSSLO_INTERLACED_UPPERFIELDFIRST` |
| `RKG_DISP_VP_WRITE_COUNT` | 5 | 逐行的时序笔数 |
| `RKG_DISP_VP_WRITE_MAX` | 7 | 隔行的时序笔数，也是缓冲容量 |
| `RKG_DISP_VP_TIMING_WRITES` | 7 | 写表缓冲的笔数 |
| `RKG_DISP_VOP2_VP_DSP_CTRL_P2I` | `0x20` | `dsp_p2i_en`（bit5） |
| `RKG_DISP_VOP2_VP_DSP_CTRL_FIELD_POL` | `0x40` | 场极性（bit6） |
| `RKG_DISP_VOP2_VP_DSP_CTRL_INTERLACE` | `0x80` | 隔行（bit7）；三位合起来 `0xE0` |
| `RKG_DISP_SCAN_VCNT_SHIFT` / `_MASK` | 16 / `0x1FFF` | `SYS_CTRL_STATUS` 的 `[28:16]` |
| `POST_DSP_VACT_INFO_F1` | VP 基址 + `0x44` | 第二场的后处理区；1080i60 写 `0x02470463` |
| `DSP_VS_ST_END_F1` / `DSP_VACT_ST_END_F1` | VP 基址 + `0x58` / `0x5C` | 1080i60 写 `0x02320237` / `0x02470463` |

逐行的写表与 `DSP_CTRL` 整字见[视频端口与图层的平台事实](../../hdmi/vp-layers/platform.md)与[线路格式的测试](../../hdr/wire-format/testing.md)。

## 日志

| 日志行 | 级别 | 含义 |
|---|---|---|
| `disp.vidpn: target <t> timing (<VP2 readback\|CEA fallback>): total <宽>x<高> active <宽>x<高>, <分子>/<分母> Hz, hsync <Hz> Hz, pixel <Hz> Hz, <interlaced\|progressive>` | I | 每次启动第一次报告目标时序时一行。隔行模式的刷新率是场频，末词是 `interlaced` |
| `disp.vidpn: target 2 mode list: <n> mode(s) dropped: interlaced modes are not offered on the dp target` | I | DP 目标的模式表滤掉隔行项。只写第一次，之后只计数 |
| `disp.vidpn: <DDI>: pinned target scan ordering = <值> rejected (status 0x<状态>; later ones of this reason are only counted)` | W | 扫描顺序不是 1 或 2。`<DDI>` 是 `is supported`、`commit` 等；同一原因只写第一次 |
| `disp.vop2: port <p> vp timing write group (<n> timing regs, <w> writes with the interface): dsp_ctrl 0x<值> (one write), bg_mix_ctrl 0x<值> -> 0x<值>, line_flag 0x<值> -> 0x<值>, post 1:1 0x<值> / 0x<值>, field 2 0x<值>` | I | 点亮与换模式的写表。隔行时 `<n>` 是 7、`field 2` 是第二场的后处理值（1080i60 为 `0x02470463`）；逐行时 `<n>` 是 5、`field 2` 为 0 |
| `disp.flip: scanline not available (#<n>): target <t> vp <vp> interlaced vcnt <值> total lines <值> active lines <值>` | W（前若干次）/ D | 隔行的行计数算不出行：模式没提交（有效行为 0）或总行数不合理。回 `STATUS_DEVICE_NOT_READY` |
| `disp.vidpn: <DDI>: target <t> pinned mode <宽>x<高> total … is not one of the <n> mode(s) reported for this target (…): rejected (…)` | W | pin 住的模式（含场频与扫描顺序）在报告过的列表里找不到。同一目标只写第一次 |

## 板上脚本

`tools/board/display-mode.ps1` 的相关参数：

| 参数 | 用法 |
|---|---|
| `-ListModes` | 只读。模式表的键在宽高之后写 `i` 表示隔行：`1920x1080i@30` 与 `1920x1080@30` 是两条。键里的刷新率取 DEVMODE 的 `dmDisplayFrequency`，隔行模式报的是帧频（1080i60 列成 `1920x1080i@30`），不是场频 |
| `-Native -Interlaced` | 目标模式按场频换，`scanLineOrdering` 写 2；时序表的刷新率就是场频。不给 `-Hz` 时把当前模式的 `dmDisplayFrequency` 当场频用，见下 |
| `-Native`（不带 `-Interlaced`） | 目标模式显式写逐行（1）；当前是隔行时不写会沿用隔行的值 |
| `-Interlaced` 单独使用 | 用法错误，退出码见脚本说明 |

标准时序表的两行：

| 键 | 总列 | 总行 | 像素时钟（Hz） |
|---|---|---|---|
| `1920x1080i@60` | 2200 | 1125 | 74 250 000 |
| `1920x1080i@50` | 2640 | 1125 | 74 250 000 |

`i` 键来自 DEVMODE 的 `dmDisplayFlags` 的 `DM_INTERLACED`（`um\wingdi.h` 的 `0x2`）。`-Native -Interlaced` 的预检查查带 `i` 的键，刷新率按帧频比：`-Hz` 是场频，脚本用 `Get-InterlacedFrameHz` 折半再比（60 折成 30）；不给 `-Hz` 时只看模式表里有没有同宽高、带 `i` 的键。模式表里只有同宽高、同帧频的逐行（`1920x1080@30`）时，不做改动。

两处的键不同名：标准时序表按场频（`1920x1080i@60`），`-ListModes` 的模式键按帧频（`1920x1080i@30`）。按场频查时序表，按帧频核模式表。

不给 `-Hz` 时目标的刷新率取当前模式的 `dmDisplayFrequency`，脚本不折算：当前是逐行的 1080p60 时读到 60，交成 1080i60；当前已经是 1080i 时读到的是帧频 30，交成 1080i30。要 1080i60 就显式写 `-Hz 60`。

## 计数器

| 计数器 | 含义 |
|---|---|
| `mgDispDpIlaceSeen` | DP 表滤掉隔行的日志是否写过第一次 |
| `RkgDispSignalLogSeq` | 报告时序日志是否写过第一次 |
| `RkgDispScanFailSeq` | `GetScanLine` 的失败序号；前若干次写 `W`，之后写 `D` |
| `RkgDispPinnedModeMissCount[目标]` | 每个目标 pin 住的模式对不上的次数；第一次写完整原因 |

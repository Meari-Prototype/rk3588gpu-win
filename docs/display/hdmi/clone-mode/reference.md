# 复制模式的日志与状态

## 入口

复制没有专用入口：`CommitVidPn` 按每个目标的路径分别处理。替换前做法的进入与退出函数已删除，`DSP_IF_EN` 的 `[19:18]` 只由点亮序列写 1（VP1）、撤回时写回进入前值。

## 状态字段

| 字段 | 含义 |
|---|---|
| `RKG_DISP.Src[i].TargetMask` | 源 `i` 接到的目标位图：复制 `0x3`、单路径 `0x1`/`0x2`；DPC 按它逐目标报 `CRTC_VSYNC`，翻页按它写口 |
| `RKG_DISP.Tgt[t].Feed` | 提供给目标 `t` 的源；`RKG_DISP_FEED_NONE` = 没有路径。翻页写哪个口的地址、ISR 确认哪个源都按它 |
| `RKG_DISP.Src[i].PrimaryTgt` | 源 `i` 的主路径目标：`ImportanceOrdinal` 最小的路径，相同时目标号小；`RKG_DISP_FEED_NONE` = 没有路径。`DescribeAllocation` 的刷新率按它的生效模式报 |
| `RKG_DISP.Src[i].Port1Scaling` | 源 `i` 接到目标 1 的路径实际执行的缩放：1～4；0 = 没有目标 1 的路径或那条路径没 pin 目标模式。第二个口补绑窗口时按它算几何 |
| `RKG_DISP.Src[i].Port0Scaling` | 源 `i` 接到目标 0 的路径实际执行的缩放：1～4；0 = 没有目标 0 的路径或那条路径没 pin 目标模式。第一个口唤醒重做六步时按它重算窗口几何 |
| `RKG_DISP.Port0.Port0Geom`、`Port0GeomValid` | 第一个口上一次写成功的窗口几何（源宽高、源行距、本口有效区与缩放计划）。提交时生效时序不变而窗口几何变了，按它判要不要只做第 6 步；按快照写回时清 `Port0GeomValid` |
| `RKG_DISP.Port1.Port1Geom`、`Port1GeomValid` | 第二个口上一次绑定成功的窗口几何（源宽高、源行距、本口有效区与缩放计划）。生效时序不变而几何变了时，`RkgDispPort1Bind` 按它判断要重新绑定 |

`TargetMask`、`Feed`、`PrimaryTgt` 由 Commit 写、DPC/ISR/翻页读，都是单个对齐的 `ULONG`。

## 日志

| 日志 | 含义 |
|---|---|
| `disp.vidpn: is supported: clone paths <a>-><t0> rotation <r0> and <a>-><t1> rotation <r1> differ (status 0x…; later ones of this reason are only counted)` | 复制的两条路径都已 pin 内容旋转且角度不同，按不支持拒绝；同一原因只写第一次，之后计数（挂 `is supported` 的结束行） |
| `disp.vidpn: is supported: path <s>-><t> scaling <v> source <w>x<h> target <w>x<h> rejected: <原因> (status 0xC01E0337; later ones of this reason are only counted)` | 路径的缩放与源、目标尺寸不配；写路径、缩放、两侧尺寸与拒因，同一原因只写第一次 | 
| `disp.vidpn: commit: source <s> <w>x<h> target <t> mode <w>x<h> scaling <v> (<名>) rect (<x>,<y>,<w>,<h>) factors 0x<…>/0x<…>` | 每个接目标的源一行 `I`：源宽高与每条路径的目标模式、缩放、目标矩形与两轴因子 |
| `disp.vidpn: commit: source <s> <w>x<h> -> target <t> scaling <v> target <w>x<h> rejected: <原因> (status 0xC01E0337), nothing recorded and no register written` | 提交时缩放不可行：返回 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED`，一笔硬件都不写 |
| `disp.vidpn: enum: clone source <s>: no size in the two tables is within the common bound <W>x<H> and fits both targets (<n> target 0 mode(s) with window class <c0>, <m> target 1 mode(s) with window class <c1>); the source mode set takes the whole target 0 table (<k> mode(s))` | 两张表的并集一条都不收：退回整张目标 0 表并写 `W`，写出共同上限、两张表的条数与窗口类别；只写第一次 |
| `disp.vidpn: enum: clone source <s> source mode set <k> size(s) <W>x<H> …; target 0 table <n>, window class <c0>, pinned <W>x<H>｜not pinned; target 1 table <m>, window class <c1>, …; common bound <W>x<H>; left out <d>: <W>x<H> (over the common bound, target <t>)｜<W>x<H> (target <t> pinned <W>x<H>: <原因>), …` | 复制源的源模式集：收进来的尺寸（前 10 条，其余写 `+<个数>`）、两个目标的表条数、窗口类别与 pin 住的有效区，共同上限（两张表各自最大宽、高逐维取小），没收的尺寸（前 3 条）。`over the common bound, target <t>`：尺寸的宽或高超过共同上限，系统提交复制时不选，`<t>` 是限住超出那一维的目标。其余写哪个目标不可行、为什么：`scale ratio over the window limit`（倍率超过 Esmart 8 倍或 Cluster 4 倍）、`source width over 4096`、`odd width on an esmart downscale`、`identity only`（第一个口开关为 0，只收同宽高）、`no target mode`。内容变了才写 |
| `disp.vidpn: enum: path <s>-><t> rot <值> (<角度> deg): src <源>, tgt <目标>, desktop <W>x<H>, scaling support 0x<位>, rotation support 0x<位>` | 每次枚举每条路径一行。`<源>`：`added <n> mode(s) first <W>x<H>`（本次建了源模式集）、`pinned <W>x<H>`、`pivot`／`pivot, pinned <W>x<H>`（源是 pivot）、`shared (<n> mode(s))`／`shared, pinned <W>x<H>`（复制的第二条路径，源模式集由第一条路径建）。`<目标>` 同样写 `added`、`pinned`、`pivot`。缩放支持位：`0x01` Identity、`0x02` Centered、`0x04` Stretched、`0x08` Aspect；旋转支持位：`0x01` Identity、`0x02`/`0x04`/`0x08` 转 90/180/270、`0x10` Offset0。这一项没更新时写 `scaling <值> pinned`、`scaling <值> pivot` 或 `… kept` |
| `disp.mode: port 1 bind (<位置>): desktop bound to vp1 at 0x…, source <w>x<h> pitch <p> target <w>x<h> scaling <v> rect (…, …, …, …) span <n> (len from the source)` | 第二个口按窗口几何绑定成功；只重绑时同样写这一行 |
| `disp.mode: port 1 bind (<位置>): applied <w>x<h> clk <k> khz, source <s> committed <w>x<h>, scaling <v> (window class <c>) is not feasible (<原因>); desktop stays unbound` | 第二个口的缩放几何不可行：不绑，写对象、字段与取值 |
| `disp.vidpn: enum: path <s>-><t>: none of the <n> target mode(s) matches the pinned source <w>x<h>, target mode set left alone` | 源已 pin 而这台显示器的表里没有同宽高的模式：目标模式集不动 |
| `disp.irq: target 0 vsync from port 0 source 0 target mask 0x3`、`… target 1 vsync from port 1 source 0 …` | 复制拓扑下每个目标的第一次上报：两个口各在自己的帧开始置待报位，各报自己那个目标 |
| `disp.irq: source 0 vsync target mask 0x2` | 仅目标 1 的单路径：源 0 只报目标 1 |
| `disp.flip: source <s> flip confirm: targets 0x3 ready 0x3 off 0x0 confirm 0x3` | 复制时一个源的两个目标各写各的扫描地址，两个口都读回后翻页才生效（集合变化时写一行） |

## Commit 的判定

- Commit 不再有"进入复制"分支：源接两个目标与其它拓扑一样，`Tgt[1].Feed` 有源时按目标 1 路径钉住、在报告过的模式里精确对上的 `Plan.TgtMode[1]` 换第二个口的模式，`Tgt[0].Feed` 有源时按 `Plan.TgtMode[0]` 换第一个口的模式；目标离开拓扑时关输出或改为扫描固件帧缓冲。生效时序不变而窗口几何（源宽高、行距、目标矩形或缩放）变了时，第二个口只解绑并重绑窗口，第一个口只做第 6 步（一笔 `CFG_DONE`），PHY 与时序都不写。
- 单路径源到目标 1（位图只有 bit1）从来不是复制：目标 1 用自己的模式表与扫描地址。
- 换模式失败不判 Commit 失败：记录已经按系统要求提交，判失败会连带撤掉第一个口的拓扑。失败只写 `W` 行并继续。

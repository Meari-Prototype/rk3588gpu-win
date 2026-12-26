# SRAM 行缓冲的接口

本文件写常量、结构、纯函数的签名与输入输出、开关、日志行与对外的接口。规则与理由见 [design.md](design.md)。

## 1. 常量

常量与纯函数全部放在 `driver/video_rcb_calc.h`（静态内联），主机单测直接包含。两个窗口的取值：

| 常量 | 值 | 内容 |
|---|---|---|
| `RKG_VID_RCB_VDEC0_IOVA` | `0xFFF00000` | vdec0 窗口的 IOVA |
| `RKG_VID_RCB_VDEC0_PA` | `0xFF001000` | vdec0 的 SRAM 物理地址 |
| `RKG_VID_RCB_VDEC0_SIZE` | `0x78000`（491520） | vdec0 的 SRAM 长度 |
| `RKG_VID_RCB_VDEC1_IOVA` | `0xFFE00000` | vdec1 窗口的 IOVA |
| `RKG_VID_RCB_VDEC1_PA` | `0xFF079000` | vdec1 的 SRAM 物理地址 |
| `RKG_VID_RCB_VDEC1_SIZE` | `0x77000`（487424） | vdec1 的 SRAM 长度 |
| `RKG_VID_RCB_WIN_SPAN` | `0x100000` | 每个窗口占用的 IOVA 跨度，只用于页错误归属 |
| `RKG_VID_RCB_SLOTS` | `9` | 固定表的项数 |
| `RKG_VID_RCB_DIM_W` | `0` | 作用维度：随帧宽（行类） |
| `RKG_VID_RCB_DIM_H` | `1` | 作用维度：随帧高（列类） |
| `RKG_VID_RCB_MAX_W` | `8192` | 固定表按这个宽度算定行类，也是这张表覆盖的最大宽度 |
| `RKG_VID_RCB_MAX_H` | `4352` | 固定表按这个高度算定列类，也是这张表覆盖的最大高度 |
| `RKG_VID_RCB_FMTS` | `3` | 格式尺寸上界表的项数（HEVC、H.264、VP9） |
| `RKG_VID_JOB_F_RCB`（`driver/vdec.c`） | `0x8` | 作业的行缓冲地址要换到本核的 SRAM 窗口（提交时定，见 [design.md](design.md) 的"提交与启动的替换"） |

头文件里的编译期核对：两个窗口不小于 `RKG_VID_SHAD_TOP`、跨度不越过 4 GiB、按页对齐、长度不超过跨度、互不重叠、两段物理地址相邻。

## 2. 结构与字段

```c
/* 一个窗口：映射进影子的 IOVA 与物理地址、长度（字节）与日志里的名字 */
typedef struct _RKG_VID_RCB_WIN {
  uint64_t    Iova;
  uint64_t    Pa;
  uint64_t    Size;
  const char *Name;
} RKG_VID_RCB_WIN;

/* 固定表的一项：单元内偏移、系数与作用维度、这一类放进 SRAM 占的字节数 */
typedef struct _RKG_VID_RCB_SLOT {
  uint32_t Reg;
  uint32_t Coef;     /* 大小 = ALIGN(Coef × 维度, 64) */
  uint32_t Dim;      /* RKG_VID_RCB_DIM_W 或 RKG_VID_RCB_DIM_H */
  uint32_t Size;     /* 按 RKG_VID_RCB_MAX_W / RKG_VID_RCB_MAX_H 算得的字节数 */
} RKG_VID_RCB_SLOT;

/* 一个格式能受理的最大帧（提交时据此判能不能用 SRAM 行缓冲） */
typedef struct _RKG_VID_RCB_FMT {
  uint32_t    Fmt;      /* RKG_VID_SUB_FMT_* */
  uint32_t    MaxW;
  uint32_t    MaxH;
  const char *Name;     /* 日志行里的写法：HEVC、H.264、VP9 */
} RKG_VID_RCB_FMT;
```

两个窗口的常量实例是 `RkgVidRcbWinVdec0` 与 `RkgVidRcbWinVdec1`，固定表是 `RkgVidRcbSlots[RKG_VID_RCB_SLOTS]`，格式上界表是 `RkgVidRcbFmts[RKG_VID_RCB_FMTS]`（HEVC 8192×4352、H.264 16384×16384、VP9 8192×4352）。

驱动侧的字段：

| 位置 | 字段 | 内容 |
|---|---|---|
| `RKG_VID_SHAD_VM`（`driver/vmmu.c`） | `SramMapped` | 1 = 两个窗口都已完整写进这份影子；只有第 2 版的影子会置 |
| `GPU_VIDEO`（`driver/video.h`） | `RcbOn` | 1 = 开关 `VideoSramRcb` 读成 1 |
| `GPU_VIDEO` | `RcbMapFail` | 窗口映射没有完整写入的次数 |
| `GPU_VIDEO` | `RcbSwRefused`、`RcbSwReason`、`RcbSwValue` | 开关拒绝的次数与上一次写拒绝行时的原因、取值 |
| `GPU_VIDEO` | `RcbNoWin`、`RcbNoWinShown` | 进程影子没有窗口、因此没有置替换标志的提交数，与那一行日志是否已写过 |
| `GPU_VIDEO` | `RcbNoFmt`、`RcbNoFmtShown` | 格式能受理的最大帧超出固定表（H.264）、因此没有置替换标志的提交数，与那一行日志是否已写过 |
| `RKG_VID_JOB_ENG`（`driver/video.h`） | `RcbReplaced` | 换成窗口地址的笔数（本引擎累计，启动设备时清零） |
| `RKG_VID_JOB_ENG` | `RcbReadback` | 1 = 本引擎已经写过一次读回行（启动设备与队列初始化时清零） |
| `RKG_VID_ENG_DESC`（`driver/video_eng.h`） | `Rcb` | 本引擎的窗口：vdec0 是 `RkgVidRcbWinVdec0`、vdec1 是 `RkgVidRcbWinVdec1`，其余引擎为 `NULL` |

## 3. 函数

```c
/* 一类行缓冲在本核 SRAM 里的块内偏移：1 = 在表里且放得下，*Off 是偏移；0 = 不在表里或放不下 */
uint32_t RkgVidRcbPlace(const RKG_VID_RCB_WIN *W, uint32_t Reg, uint64_t *Off);

/* 一类行缓冲在给定维度下需要的字节数：ALIGN(Coef × Dim, 64) */
uint64_t RkgVidRcbNeed(uint32_t Coef, uint32_t Dim);

/* 固定表能不能装下 W×H 的一帧要用的行缓冲：1 = 能，0 = 不能（行类看宽、列类看高，九项任一超出即 0） */
uint32_t RkgVidRcbFrameFits(uint32_t W, uint32_t H);

/* 格式号对应的上界项；表里没有这个格式号时返回 NULL */
const RKG_VID_RCB_FMT *RkgVidRcbFmtOf(uint32_t Fmt);

/* 这个格式的作业能不能用 SRAM 行缓冲：1 = 能（最大帧在固定表之内），0 = 不能（表里没有，或最大帧超出） */
uint32_t RkgVidRcbFmtFits(uint32_t Fmt);

/* 格式名（日志用）；表里没有这个格式号时返回 NULL */
const char *RkgVidRcbFmtName(uint32_t Fmt);

/* 一条行缓冲条目的新写值：1 = 替换，*Val 是窗口 IOVA 加这一类块内偏移；0 = 不替换，*Val 不变 */
uint32_t RkgVidRcbValue(const RKG_VID_RCB_WIN *W, const RKG_VID_REG_ENTRY *Entry, uint32_t *Val);

/* 把一个窗口按页写进影子：返回页数；任一页失败返回 0 */
uint32_t RkgVidRcbShadMap(RKG_VID_SHAD *S, const RKG_VID_RCB_WIN *W, RKG_VID_SHAD_RES *Res);

/* 一笔启动步骤要不要换成窗口里的地址：1 = 已替换（St->Val 是窗口 IOVA 加块内偏移），0 = 不替换（St 不变） */
uint32_t RkgVidRcbStep(const RKG_VID_JOB_DESC *D, const RKG_VID_RCB_WIN *W, uint32_t Index,
                       const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_JOB_STEP *St);

/* 故障地址是否落在窗口的 1 MiB 跨度里：1 = 在窗口里，0 = 不在（W 为 NULL 时也是 0） */
uint32_t RkgVidRcbInWin(const RKG_VID_RCB_WIN *W, uint64_t Iova);
```

- `RkgVidRcbPlace` 的入参 `W` 可以为同一个窗口换一个长度（单测按假想窗口核对放置规则）。不在表里的寄存器（含 INTER_ROW 的 `0x224`）返回 0，`*Off` 不变。它只看本核 SRAM 的长度，不看帧尺寸——帧尺寸那一档由 `RkgVidRcbFrameFits` 与 `RkgVidRcbFmtFits` 判。
- `RkgVidRcbFrameFits` 是放置的安全条件：`RkgVidRcbNeed(Coef, 维度) > Size` 的类会被硬件的写入越过段尾。8192×4352 装得下；宽 8193 起（INTRA_ROW 要 49216，段长 49152）、高 4353 起（INTER_COL 要 13120，段长 13056）装不下。
- `RkgVidRcbFmtFits` 只用在这三处：提交时定 `RKG_VID_JOB_F_RCB`（`driver/vdec.c` 的提交路径）。它返回 0 时那一笔作业一个行缓冲地址都不换，整帧留在系统内存。
- `RkgVidRcbValue` 的条件依次是：条目带 `RKG_VID_REG_F_IOVA`、寄存器在固定表里、这一类在本核窗口里放得下。用户态给的原值不参与计算。
- `RkgVidRcbShadMap` 第 i 页把 `W->Iova + i × 4 KiB` 映到 `W->Pa + i × 4 KiB`，表项由 `RkgVidShadEnt` 编码。失败的页由 `RkgVidShadPut` 记进 `RKG_VID_SHAD_RES`（`PageFail`、`PageFailVa`、`PageFailSt`）。
- `RkgVidRcbStep` 只改用户条目一段里 `RKG_VID_JOB_ST_WRITE` 的笔：固定笔、地址高半、屏障、启动位与跳过笔都不动，笔数、笔序与偏移不变。判据与 `RkgVidRcbValue` 相同（同时要求条目带地址标志）。
- `RkgVidRcbInWin` 按跨度判而不按映射的长度：行缓冲越过 SRAM 末尾之后的地址仍算在本核窗口里。

影子一侧：

```c
/* 本进程第 2 版影子是否已映射两个窗口：1 = 已完整映射，0 = 没有影子或没有窗口 */
uint32_t RkgVidShadSramMapped(struct _RKG_PROCESS *P);
```

`driver/vmmu.c` 的 `RkgVidShadCreateOne` 在建第 2 版影子、开关为 1 时映射两个窗口；`driver/video_shad_calc.h` 的两个清除函数截在 `0xFFE00000`（`RkgVidShadClearSpan`、`RkgVidShadClearAll`）。

## 4. 开关

`VideoSramRcb`，`REG_DWORD`，缺省为 0。取值与其余视频开关同一套换算（`RkgVidSwitchPlan`）：0 不映射窗口、1 映射、2 一次性的 1（先把值写回持久状态键里的 0 并刷新，两步都成功才按 1 处理）；其余取值按 0 处理。开关先读持久状态键、再读服务键的 `Parameters` 子键；写回只动持久状态键。

- 在 `RkgVidSwitchesRead` 开头读入（`vidSramRcbSwitchRead`），结果写 `GPU_VIDEO.RcbOn`：启动设备与每次回到 D0 都读。
- 回到 D0 读到 0 时，此后建立的影子不再映射窗口；已映射的窗口留在影子里。
- 没有这个值时一句日志都不记，影子页表的内容与没有本模块时相同。

## 5. 日志行

| 级别 | 行文 | 时机 |
|---|---|---|
| `I` | `video: switch <取值> from Parameters\VideoSramRcb: mapping the SRAM row buffer for this start device or D0` | 开关为 1 |
| `I` | `video: switch 2 from Parameters\VideoSramRcb: value written back to 0 and flushed (set 0x<状态>, flush 0x<状态>): mapping the SRAM row buffer once` | 开关为 2，写回与刷新都成功 |
| `I` | `vdec: shadow table for pid <进程号> (process <进程对象>): SRAM row buffer windows mapped: vdec0 iova <IOVA> -> pa <物理地址> (<页数> pages), vdec1 iova <IOVA> -> pa <物理地址> (<页数> pages) (dir <目录物理地址>)` | 第 2 版影子建立、两个窗口都写完 |
| `W` | `vdec: shadow table for pid <进程号> (process <进程对象>): SRAM row buffer windows (vdec0 iova <IOVA> -> pa <物理地址>, vdec1 iova <IOVA> -> pa <物理地址>) could not all be mapped: <写完的页数> of <总页数> pages written, page table allocation failed at gpu va <GPU VA>, status 0x<返回码>; the jobs of this process do not use the SRAM row buffer (n=<次数>, dir <目录物理地址>)` | 窗口映射没有完整写入 |
| `W` | `video: switch ... refused: ...` 与其余视频开关同一组拒绝行（写回 0 失败、刷新失败、值读不出来、取值不是 0、1、2） | 开关被拒绝 |
| `W` | `vdec: submit <栅栏号>: format <格式号> (<格式名>) accepts frames up to <上界宽>x<上界高> but the SRAM row buffer table is built for <表宽>x<表高> and the kernel has no frame width, so a wider or taller frame would write past its class; the job keeps the user row buffer addresses (the same reason is only counted after this)` | 有窗口的引擎收到最大帧超出固定表的格式（H.264；本设备只写第一次） |
| `D` | `vdec: submit <栅栏号>: pid <进程号> has no SRAM row buffer window in its shadow table (built before Parameters\VideoSramRcb was turned on, or the window could not be mapped: <失败次数> failure(s) on this device); the job keeps the user row buffer addresses (the same reason is only counted after this)` | 作业的进程影子没有窗口（本设备只写第一次） |
| `I` | `vdec: engine <引擎号> (node <节点序>): job <栅栏号> SRAM row buffer read-back: 0x214 w <写值> r <读回值>, ... 0x238 w <写值> r <读回值>; all match` 或末尾为 `; first mismatch at 0x<偏移>` | 每个解码核在每次启动设备之后第一个替换过行缓冲地址的作业完成（没有条目的寄存器写 `w none`） |
| `I` | `vdec: job <栅栏号>: <替换笔数> of its <总笔数> step(s) were written with <窗口名> SRAM row buffer addresses (window iova <IOVA>, pa <物理地址>, <长度> bytes; <累计笔数> step(s) replaced on this engine since the start device)` | 失败作业补写写表之后（带替换标志的作业） |
| `W` | `vdec: job <栅栏号>: page fault addr <地址> is in the <窗口名> SRAM row buffer window (iova <IOVA>, <长度> bytes, ends at <末尾地址>): at or above the end of this core's SRAM the row buffer ran past it, below it a window page is not mapped; reported as a page fault` | 窗口内的页错误（本应没有映射的那一档） |

开关的拒绝行与单元开关共用一段实现（`driver/video_hw.c` 的 `vidSwitchReadOne`）：同一原因只在第一次写行，之后只计数，原因或取值变化时重写一行。窗口映射行每个影子最多一行；读回行每个引擎在每次启动设备之后最多一行；窗口内的页错误行与起点的 `PfRange` 行共用同一份"只写第一次"的计数。

## 6. 与其他模块的接口

| 模块 | 接口 |
|---|---|
| [影子页表](../shadow-tables/reference.md) | `RkgVidShadCreateOne` 在发布之前调 `RkgVidRcbShadMap`；两个清除函数的上界改为 `RKG_VID_SHAD_TOP` |
| [作业校验](../../engine/validation/reference.md) | 不变：地址上限仍是 `0xFFE00000`，用户态的原值先校验 |
| [视频引擎与调度](../../engine/jobs/reference.md) | 引擎描述按窗口取 `RkgVidRcbWinVdec0` 或 `RkgVidRcbWinVdec1`；提交时按开关、影子的 `SramMapped` 与 `RkgVidRcbFmtFits` 置 `RKG_VID_JOB_F_RCB`，启动时（`vidJobStart`）按 `RkgVidRcbStep` 替换用户条目 |
| [作业](../../engine/jobs/reference.md) | 读回行由 DPC 在每个引擎的第一个替换过的作业之后写；失败作业补写写表之后另写一行替换的笔数与窗口 |
| [视频页错误](../page-faults/reference.md) | 窗口跨度内的故障改写成窗口名、地址与末尾地址的那一行，上报与复位不变 |
| [电源域与时钟](../../platform/power-clock/README.md) | 开关在同一次 `RkgVidSwitchesRead` 里读 |

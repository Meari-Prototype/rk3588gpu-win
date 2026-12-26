# 影子页表的接口

本文件写纯函数的签名与输入输出、`RKG_PROCESS` 的新增字段、钩子、计数器与日志行。规则与理由见 [design.md](design.md)。

## 1. 纯函数

接口全部放在 `driver/video_shad_calc.h`（经伞头 `driver/video_calc.h` 包含；静态内联），主机单测直接包含。分两层：判定与计划只算数，同步引擎经三个回调访问表页与 GPU 页表。

### 1.1 范围判定、槽号与计划

```c
/* 一个 GPU VA 在影子页表里的位置：目录下标与页表下标 */
typedef struct _RKG_VID_SHAD_SLOT {
  uint32_t Dir;     /* (Va >> 22) & 0x3FF */
  uint32_t Pte;     /* (Va >> 12) & 0x3FF */
  uint32_t Ok;      /* 1 = Va 落在 4 GiB 以下，槽号有效 */
} RKG_VID_SHAD_SLOT;

/* 一段写入里要同步的两段：预留区之前、预留区之后。两段各自连续 */
#define RKG_VID_SHAD_PARTS  2u
typedef struct _RKG_VID_SHAD_PART {
  uint32_t Index;   /* 相对于本次写入首项的项号 */
  uint32_t Count;   /* 连续的页数 */
} RKG_VID_SHAD_PART;

typedef struct _RKG_VID_SHAD_PLAN {
  uint32_t         Parts;    /* 0～2 */
  RKG_VID_SHAD_PART Part[RKG_VID_SHAD_PARTS];
  uint32_t         Clipped;  /* 1 = 原范围越过 0xFFE00000 或 4 GiB，已截断 */
} RKG_VID_SHAD_PLAN;

/* 小于 0xFFE00000：1 = 满足 */
uint32_t RkgVidShadTopOk(uint64_t Va);

/* 不在预留区：1 = 满足（ResvSize 为 0 时任何地址都满足） */
uint32_t RkgVidShadResvOk(uint64_t Va, uint64_t ResvStart, uint64_t ResvSize);

/* 三条范围条件全满足：1 = 这个 GPU VA 进影子页表 */
uint32_t RkgVidShadAllow(uint64_t Va, uint64_t ResvStart, uint64_t ResvSize);

/* 一个地址在影子页表里的位置 */
RKG_VID_SHAD_SLOT RkgVidShadSlot(uint64_t Va);

/* 一段叶级写入要同步哪几段 */
uint32_t RkgVidShadPlan(uint64_t FirstVa, uint32_t Count,
                        uint64_t ResvStart, uint64_t ResvSize, RKG_VID_SHAD_PLAN *Plan);

/* 记录的首项地址与该级表内的起始下标是否自洽：(Va >> (12 + 9 x Level)) & 0x1FF == StartIndex */
uint32_t RkgVidShadIdxOk(uint64_t FirstVa, uint32_t Level, uint32_t StartIndex);
```

`RkgVidShadPlan` 的返回值是 `Plan->Parts`。这一层的函数都不访问硬件、不分配内存、不写日志。

三条范围条件由 `RkgVidShadAllow` 一次判完，与[作业校验](../../engine/validation/reference.md)核对地址字段时调的是同一对判定（`RkgVidShadTopOk`、`RkgVidShadResvOk`）：

| 条件 | 判定 |
|---|---|
| 4 GiB 以下 | `Va < 0x1_0000_0000` |
| 不在预留区 | 不在 `[ResvStart, ResvStart + ResvSize)` 之内 |
| `0xFFE00000` 以下 | `Va < 0xFFE00000` |

### 1.2 同步引擎

```c
/* 一次同步的数字：调用者据此写日志并累加 GPU_VIDEO 的 Shad* 计数 */
typedef struct _RKG_VID_SHAD_RES {
  uint32_t Pages;       /* 写进影子的有效页数 */
  uint32_t Cleared;     /* 清成 0 的项数 */
  uint32_t Walked;      /* 重走处理过的页数（含按不映射处理的） */
  uint32_t ReadFail;    /* 按物理地址读表失败的次数 */
  uint32_t PageFail;    /* 页表页分配失败的次数 */
  uint32_t PageHigh;    /* 页表页 ≥ 4 GiB、编不进目录项的次数（只有 VSI 格式会出现） */
  uint32_t Mismatch;    /* 1 = 首项地址与起始下标不一致，整条跳过 */
  uint32_t Clipped;     /* 1 = 范围被截断 */
  uint32_t NoRoot;      /* 1 = 根表物理地址未知，首次填充跳过 */
  uint64_t ReadFailPa;  /* 第一次读失败的表页物理地址 */
  uint64_t PageFailVa;  /* 第一次分配失败时正在写的 GPU VA */
  int32_t  PageFailSt;  /* 第一次分配失败的返回码 */
  uint64_t PageHighPa;  /* 第一次编不进目录项的页表页物理地址 */
  uint64_t PageHighVa;  /* 第一次编不进目录项时正在写的 GPU VA */
} RKG_VID_SHAD_RES;

/* 三个回调：表页分配（带出返回码）、表页释放、按物理地址读一张 4 KiB 的 GPU 页表 */
typedef struct _RKG_VID_SHAD_OPS {
  void     *Ctx;
  uint32_t (*PageAlloc)(void *Ctx, volatile uint32_t **Cpu, uint64_t *Pa, int32_t *Status);  /* 1 = 成功 */
  void     (*PageFree)(void *Ctx, volatile uint32_t *Cpu, uint64_t Pa);
  uint32_t (*TableRead)(void *Ctx, uint64_t Pa, void *Buf);                                  /* 1 = 读到整张表 */
} RKG_VID_SHAD_OPS;

/* 每进程的引擎状态：目录页、页表页、每级一张 4 KiB 走表缓冲、回调、表格式与已分配的页表页数 */
typedef struct _RKG_VID_SHAD {
  volatile uint32_t *Dir;                                   /* 目录页（1024 项） */
  uint64_t           DirPa;                                 /* 目录的物理地址 */
  volatile uint32_t *Pt[RKG_VID_SHAD_DIR_ENTRIES];          /* 页表页，NULL = 还没分配 */
  uint64_t           PtPa[RKG_VID_SHAD_DIR_ENTRIES];
  uint64_t           Buf[RKG_VID_SHAD_GPU_LEVELS][RKG_VID_SHAD_GPU_ENTRIES];
  RKG_VID_SHAD_OPS   Ops;
  uint32_t           Fmt;                                   /* RKG_VID_SHAD_FMT_V2 / _VSI */
  uint32_t           PtCount;                               /* 已分配的页表页数 */
} RKG_VID_SHAD;

void     RkgVidShadInit(RKG_VID_SHAD *S, volatile uint32_t *Dir, uint64_t DirPa,
                        const RKG_VID_SHAD_OPS *Ops);
uint32_t RkgVidShadFill(RKG_VID_SHAD *S, uint64_t RootPa, uint64_t ResvStart, uint64_t ResvSize,
                        RKG_VID_SHAD_RES *Res);
uint32_t RkgVidShadLeaf(RKG_VID_SHAD *S, uint64_t FirstVa, uint32_t StartIndex, uint32_t Count,
                        const volatile uint64_t *Tab, uint64_t ResvStart, uint64_t ResvSize,
                        RKG_VID_SHAD_RES *Res);
uint32_t RkgVidShadUpper(RKG_VID_SHAD *S, uint64_t FirstVa, uint32_t StartIndex, uint32_t Count,
                         uint32_t Level, const volatile uint64_t *Tab, uint64_t ResvStart,
                         uint64_t ResvSize, RKG_VID_SHAD_RES *Res);
void     RkgVidShadWalk(RKG_VID_SHAD *S, uint32_t Lvl, uint64_t TabPa, uint64_t BaseVa,
                        uint64_t ResvStart, uint64_t ResvSize, RKG_VID_SHAD_RES *Res);
uint32_t RkgVidShadPut(RKG_VID_SHAD *S, uint64_t Va, uint32_t Ent, RKG_VID_SHAD_RES *Res);
uint32_t RkgVidShadClearSpan(RKG_VID_SHAD *S, uint64_t Va, uint64_t Span, RKG_VID_SHAD_RES *Res);
uint32_t RkgVidShadClearAll(RKG_VID_SHAD *S, RKG_VID_SHAD_RES *Res);

/* 一个进程最多两份影子（第 2 版与 VSI）：钩子与释放按这份计划逐份处理，次序固定（第 2 版在前、VSI 在后） */
#define RKG_VID_SHAD_SET_V2    0u
#define RKG_VID_SHAD_SET_VSI   1u
#define RKG_VID_SHAD_SETS      2u
typedef struct _RKG_VID_SHAD_SET_PLAN {
  uint32_t Count;                        /* 0～2：这次要处理的份数 */
  uint32_t Set[RKG_VID_SHAD_SETS];       /* 按处理次序的份（RKG_VID_SHAD_SET_*） */
} RKG_VID_SHAD_SET_PLAN;
RKG_VID_SHAD_SET_PLAN RkgVidShadSetPlan(uint32_t HaveV2, uint32_t HaveVsi);

/* 释放一份影子的步骤：先逐张还页表页，再还目录；VSI 的影子最后还 PTA 页。vmmu.c 按这张次序表逐步还页 */
#define RKG_VID_SHAD_STEP_PT   0u
#define RKG_VID_SHAD_STEP_DIR  1u
#define RKG_VID_SHAD_STEP_PTA  2u
#define RKG_VID_SHAD_STEPS     3u
typedef struct _RKG_VID_SHAD_REL_PLAN {
  uint32_t Count;                                         /* 0、2、3 或 5：要执行的步数 */
  uint32_t Set[RKG_VID_SHAD_SETS * RKG_VID_SHAD_STEPS];    /* 每一步的份（RKG_VID_SHAD_SET_*） */
  uint32_t Stage[RKG_VID_SHAD_SETS * RKG_VID_SHAD_STEPS];  /* 每一步的动作（RKG_VID_SHAD_STEP_*） */
} RKG_VID_SHAD_REL_PLAN;
RKG_VID_SHAD_REL_PLAN RkgVidShadRelPlan(uint32_t HaveV2, uint32_t HaveVsi);
void RkgVidShadFreeStep(RKG_VID_SHAD *S, volatile uint32_t **Pta, uint64_t PtaPa, uint32_t Stage,
                        uint32_t *Freed);

/* 表项的编码按 Fmt 选：第 2 版的 RkgVidMmuEnt，或 video_vsi_calc.h 的 RkgVidVsiPte / RkgVidVsiDte */
uint32_t RkgVidShadEnt(const RKG_VID_SHAD *S, uint64_t Pa);
uint32_t RkgVidShadDirEnt(const RKG_VID_SHAD *S, uint64_t Pa, uint32_t *Ent);
```

| 函数 | 输入 | 输出 |
|---|---|---|
| `RkgVidShadInit` | 目录页（调用者分配并清零）、目录物理地址、三个回调 | 引擎状态，`Fmt` 缺省为 `RKG_VID_SHAD_FMT_V2` |
| `RkgVidShadFill` | 根表物理地址、预留区 | 1 = 走过表，0 = 没有根表（`NoRoot`） |
| `RkgVidShadLeaf` | 首项 VA、起始下标、项数、叶表（按 `StartIndex + i` 取项）、预留区 | 1 = 已同步，0 = 首项地址与起始下标不一致或入参无效 |
| `RkgVidShadUpper` | 同上，另加 `Level`（1～3） | 同上 |
| `RkgVidShadWalk` | 起始级、表页物理地址、该表首项覆盖的 VA | 无（写影子并累加 `Res`） |
| `RkgVidShadPut` | VA、一项的编码 | 1 = 已处理（含 4 GiB 以上跳过），0 = 页表页分配失败或目录项编不出 |
| `RkgVidShadClearSpan` | VA 与长度 | 清掉的项数（页表页保留） |
| `RkgVidShadClearAll` | — | 清掉的项数（只清页表项） |
| `RkgVidShadSetPlan` | 两份影子各自的标志（0/1） | 份数（0～2）与固定次序的份（第 2 版在前、VSI 在后） |
| `RkgVidShadRelPlan` | 两份影子各自的标志（0/1） | 步数（0、2、3 或 5）与固定次序的步骤（份 + 先页表页、再目录，VSI 最后 PTA 页） |
| `RkgVidShadFreeStep` | 一份引擎、PTA 页字段的地址、PTA 页物理地址、一步、页表页计数 | 按这一步还页（页表页逐张、目录、PTA 页），清掉对应的指针 |
| `RkgVidShadEnt` | 表格式与一个物理页 | 该格式的页表项（V2 有效 + 可读 + 可写；VSI 有效 + 可写） |
| `RkgVidShadDirEnt` | 表格式与页表页物理地址 | 1 = 目录项已写；0 = VSI 且页表页 ≥ 4 GiB（`*Ent` 不写） |

- 目录与页表页是表页缓存给的写合并映射，指针是 `volatile uint32_t *`，只用对齐的 32 位 `volatile` 写；整片清零也是逐项写，不交给 `memset`。
- `RkgVidShadLeaf` 在起始下标与项数相加超过叶表的 512 项时按 512 截断并置 `Clipped`；把 `StartIndex` 换成 `Va >> (12 + 9 x Level)` 核对的是同一件事（`RkgVidShadIdxOk`）。
- 分配失败时 `PageAlloc` 把返回码写进 `*Status`，由 `Res->PageFailSt` 带出到日志。
- 表格式两种：`RKG_VID_SHAD_FMT_V2`（第 2 版，vdec0 用）与 `RKG_VID_SHAD_FMT_VSI`（VSI 1.2，AV1 用）。建 VSI 影子时调用者把 `Fmt` 改成 `_VSI`，页表页的 `PageAlloc` 换成 `gem.c` 的 4 GiB 以下入口（`RkgTablePageAllocBelow4G`）。`video_calc.h` 与 `video_vsi_calc.h` 互相 include，两个头里编码一节与步骤表一节的位置不能互换（注释写在两处）。
- VSI 的页表页 ≥ 4 GiB 时目录项编不出：`RkgVidShadPut` 把那一页还回去（调用 `PageFree`），`Res->PageHigh` 加一，第一次记下 `PageHighPa` 与 `PageHighVa`；目录项与页表项都不写。调用者据此写一行 `E`（对象、页表页物理地址、GPU VA、次数），同一原因只写第一次，之后只计数。第 2 版没有这一条。
- 累计计数不在引擎里：调用者按 `Res` 累加 `GPU_VIDEO` 的 `Shad*`（第 4 节）。

### 1.3 清项之后清 TLB 的判定、攒批与写序

同步引擎每把一项写成 0 都会通知调用者（`RKG_VID_SHAD` 的 `Zap` 与 `ZapCtx`，`RkgVidShadInit` 置 NULL，由 `driver/vmmu.c` 在一条记录之内挂上、收尾时摘掉）。下面四个函数与上面同一层：只算，不写寄存器、不取锁、不分配。

```c
/* 清掉一项时的通知：在把表项写成 0 之后调用，Va 是那一页的首地址 */
void RkgVidShadZapNotify(RKG_VID_SHAD *S, uint64_t Va);

/* 要不要清、为什么不清：Busy 非 0 且 HeadShadPa == Key、Running、HaveWin 四条都成立才清 */
uint32_t RkgVidShadZapPick(uint32_t Busy, uint64_t HeadShadPa, uint64_t Key, uint32_t Running, uint32_t HaveWin);

/* 攒一批：返回 1 = 这一批满了（RKG_VID_SHAD_ZAP_MAX 个），调用者现在清这一批 */
typedef struct _RKG_VID_SHAD_ZAP_RUN {
  uint32_t Iova[RKG_VID_SHAD_ZAP_MAX];   /* 本批的 IOVA（页首地址，32 位） */
  uint32_t Count;                        /* 本批已收下的个数 */
} RKG_VID_SHAD_ZAP_RUN;
uint32_t RkgVidShadZapPush(RKG_VID_SHAD_ZAP_RUN *R, uint64_t Va);

/* 一批 IOVA 的第 N 笔写：组优先、组内按 IOVA 先后，共 Bank->Groups x Count 笔 */
typedef struct _RKG_VID_SHAD_ZAP_WR {
  uint32_t Off;    /* 窗口内偏移：组基址 + RKG_VID_SHAD_ZAP_LINE */
  uint32_t Iova;   /* 写进去的 IOVA */
} RKG_VID_SHAD_ZAP_WR;
RKG_VID_SHAD_ZAP_WR RkgVidShadZapWrite(const RKG_VID_MMU_BANK *Bank, const uint32_t *Iova,
                                      uint32_t Count, uint32_t N);
```

判定按固定的次序取第一条成立的，结果的取值就是 `ShadZapPick` 的下标：

| 次序 | 条件 | 结果 | 含义 |
|---|---|---|---|
| 1 | `Key == 0` | `RKG_VID_SHAD_ZAP_OTHER` | 这份影子没有物理地址，不清 |
| 2 | `Busy == 0` | `RKG_VID_SHAD_ZAP_IDLE` | 没有在执行的作业（下一次作业开始时整表清） |
| 3 | `HeadShadPa != Key` | `RKG_VID_SHAD_ZAP_OTHER` | 在执行的作业用的不是这份影子 |
| 4 | `Running == 0` | `RKG_VID_SHAD_ZAP_OFF` | 单元不在运行 |
| 5 | `HaveWin == 0` | `RKG_VID_SHAD_ZAP_NOWIN` | 组窗口没有映射 |
| 6 | 其余 | `RKG_VID_SHAD_ZAP_YES` | 清这一批 IOVA |

- `Key` 与作业入队时记下的 `ShadPa` 同一口径：第 2 版的引擎是影子目录的物理地址（`RKG_VID_SHAD.DirPa`），AV1 是 PTA 页的物理地址（`PTA` 页的 `PtaPa`）。
- `RKG_VID_SHAD_ZAP_MAX` 是 64：一次持锁最多清这么多 IOVA。`RkgVidShadZapPush` 把地址按 4 KiB 对齐后存 32 位（影子的 IOVA 都在 4 GiB 以下）。
- `RKG_VID_SHAD_ZAP_LINE` 是 0x10：组内偏移，写一个 IOVA 清它那一行 [参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:37]。
- `RkgVidShadZapWrite` 的 `N` 越界（`N >= Groups x Count`）时两个出参都为 0；调用者按 `Groups x Count` 决定写几笔。
- 第 2 版的影子由 vdec0、vdec1、两个编码核、VDPU121、rkjpegd、四个 JPEG 编码核、两个 RGA3 核与 IEP2 共用，每台在用它的引擎各判一次、各写一次；AV1 的 VSI 用 `RkgVidVsiFlushTable` 的两笔写整表刷一次。清 TLB 之前 `driver/vmmu.c` 先做一次 `dsb sy`。

## 2. `RKG_PROCESS` 的新增字段

| 字段 | 类型 | 内容 |
|---|---|---|
| `VidShad` | `PVOID` | 第 2 版的影子页表对象（目录的 CPU 地址、页表页的数组、已分配的页表页数）；NULL 表示没有 |
| `VidShadPa` | `ULONG64` | 它的目录物理地址，按第 2 版编码写进 `DTE_ADDR` |
| `VidShadVsi` | `PVOID` | VSI 的影子页表对象（同一外壳类型，`Fmt` 为 `RKG_VID_SHAD_FMT_VSI`，另带 PTA 页的 CPU 地址）；NULL 表示没有 |
| `VidShadVsiPta` | `ULONG64` | VSI 的 PTA 页物理地址，节点 2 的作业写进 `0x38C`；`PTA[0]` 指向目录；0 表示没有 |

两份互相独立：节点 1 的第一个视频上下文建第 2 版（`RkgVidShadCreate`），节点 2 的第一个视频上下文建 VSI（`RkgVidShadCreateVsi`），进程销毁时一次释放两份（`RkgVidShadRelease`）。不加其它每进程字段：重走所需的子表地址来自本次写入的项，回填所需的映射内容来自 GPU 页表本身。

## 3. 钩子

三个入口都在 `driver/paging.c`：

| 入口 | 位置 | 时机 | `Op` |
|---|---|---|---|
| `RkgVidShadHook`（经 `RKG_PG_HOOKS.VidShadSync`） | `RkgPgExecUpdate` 末尾 | 每条 `UPDATE_PAGE_TABLE` 记录执行完之后（表已写、`dsb` 与 DC 清理也做过） | `RKG_POP_UPDATE_PAGE_TABLE` |
| `RkgVidShadHook`（经 `RKG_PG_HOOKS.VidShadSync`） | `RkgPgExecCopy` 返回之前 | 每条 `COPY_PAGE_TABLE_ENTRIES` 记录执行完之后 | `RKG_POP_COPY_PAGE_TABLE_ENTRIES` |
| `RkgVidShadRelease` | `driver/ddi_misc.c` 的 `RkgDxgkDestroyProcess`（前半在 `driver/paging.c` 的 `RkgPgDestroyBegin`） | 进程标记失效、清掉本进程的视频作业之后，`RkgVmProcessDestroy` 之前，持 `PagingLock`；被扣留的那一份交给扣留项 | — |

钩子只有一个入口。两个入口的原型只有一份，在 `driver/vmmu.h`：实现 `driver/vmmu.c`、登记方 `driver/device.c`（`RKG_PG_HOOKS.VidShadSync`）、`driver/ddi_misc.c`（进程销毁的编排调 `RkgVidShadRelease`）与主机单测 `test/kshim/test_kmd_video.c`、`test/kshim/test_kmd_mem.c` 都包含它，形参只改一处时编译报错；`driver/paging.c` 经表调钩子，不点名调用 `RkgVidShadHook`，也不再包含它。

```c
VOID RkgVidShadHook(PGPU_DEVICE Dev, PRKG_PROCESS P, UINT32 Op, ULONG64 FirstVa, UINT32 Count, UINT32 Level,
                    const volatile ULONG64 *Tab, UINT32 StartIndex, const VOID *Src, const VOID *Dst);
```

| 形参 | 内容 |
|---|---|
| `FirstVa` | 该批项覆盖的首 GPU VA（`Hdr->FirstPteVirtualAddress`） |
| `Count`、`Level` | 记录的项数与级（`Hdr->Num`、`Hdr->Level`；叶 = 0、上级 = 1～3） |
| `Tab` | 目标表的 CPU 地址（`Hdr->CpuVirtual`）；钩子按 `StartIndex + i` 读刚写进去的原值 |
| `StartIndex` | 起始下标（`Hdr->StartIndex`） |
| `Src`、`Dst` | 复制页表项那一路的源表与目标表地址，只进日志；其余记录 `Src` 为 NULL |

| `Op` 与 `Level` | 动作 |
|---|---|
| `UPDATE_PAGE_TABLE`，`Level` = 0 | 按叶级同步：用 `Tab` 与 `StartIndex` 定位，逐页写或清 |
| `UPDATE_PAGE_TABLE`，`Level` = 1～3 | 置无效的项清掉覆盖范围；置有效的项从该项指向的子表起重走 |
| `COPY_PAGE_TABLE_ENTRIES` | 清空 4 GiB 以下的整张影子，计 `ShadClear`，写一行 `W`（进程、项数、源表与目标表地址）；不读 GPU 页表。理由见设计文档的"复制页表项"一节 |

三种记录清掉已映射的表项时，钩子在同一条记录之内按 IOVA 清正在用这份影子的单元的 TLB（第 1.3 节），清在这一条记录返回之前完成；写有效项不清。

钩子对进程存在的每一份影子各做一次，次序由 `RkgVidShadSetPlan` 给出（第 2 版在前、VSI 在后）：两份是同一份 GPU 页表的影子，同一条记录都要同步；上级同步的物理内存表只取一次、两份共用。只有一份时行为与那一份单独存在时相同。`Process->VidShad` 与 `Process->VidShadVsi` 都为 NULL 时直接返回，不处理任何分页记录：第 2 版在节点 1 的第一个视频上下文建立时创建（`RkgVidShadCreate`，调用点归节点与上下文那一步），VSI 在节点 2 的第一个视频上下文建立时创建（`RkgVidShadCreateVsi`），那一刻之前该进程不可能有对应节点的视频作业。

建立入口两个，实现在 `driver/vmmu.c`：

| 入口 | 时机 | 表页来源 |
|---|---|---|
| `RkgVidShadCreate(PGPU_DEVICE Dev, PRKG_PROCESS P)` | 节点 1 的第一个视频上下文（`PASSIVE`，持 `CtlLock`） | 表页缓存（`RkgTablePageAlloc`），目录可以落在 4 GiB 以上 |
| `RkgVidShadCreateVsi(PGPU_DEVICE Dev, PRKG_PROCESS P)` | 节点 2 的第一个视频上下文（`PASSIVE`，持 `CtlLock`） | 4 GiB 以下（`RkgTablePageAllocBelow4G`）：PTA 页、目录与页表页 |

两个入口都已建过时直接返回成功；目录或 PTA 页分配失败、`PTA[0]` 编不出时回 `STATUS_INSUFFICIENT_RESOURCES`，原因行由调用点写。

## 4. 计数器

累计计数在 `GPU_VIDEO`（`driver/video.h`），由 `driver/vmmu.c` 的建立、钩子与释放按 `RKG_VID_SHAD_RES` 累加；影子对象本身只留已分配的页表页数。

| 计数器 | 何时加 | 含义 |
|---|---|---|
| `ShadCreate` | 建影子页表 | 建立的次数 |
| `ShadSync` | 叶级同步与首次填充 | 处理过的页数（写进去的与清成 0 的都算） |
| `ShadClear` | 上级项置无效、复制页表项的清空、叶级同步里写 0 的项 | 清成 0 的项数 |
| `ShadWalk` | 上级项置有效与首次填充 | 走表处理过的页数 |
| `ShadReadFail` | 按物理地址读表失败 | 失败的次数 |
| `ShadPageFail` | 页表页分配失败 | 失败的次数 |
| `ShadPageHigh` | VSI 的页表页 ≥ 4 GiB、编不进目录项 | 跳过的次数（第 2 版没有这一条） |
| `ShadMismatch` | 首项地址与起始下标不一致 | 整条跳过的记录数 |
| `ShadClipped` | 范围越过 0xFFE00000、4 GiB 或叶表的 512 项 | 截断的记录数 |
| `ShadNoRoot` | 首次填充时根表物理地址未知 | 跳过的次数 |
| `ShadRelease` | 释放影子页表 | 释放的次数（两份各计一次） |
| `ShadZapIova` | 清掉已映射的表项、并且至少在一台引擎上清了 TLB | 清过 TLB 的 IOVA 个数；VSI 的整表刷新按通知过来的 IOVA 个数计 |
| `ShadZapLines` | 同上 | 写进寄存器的笔数（每个 IOVA、每组一笔）；VSI 的整表刷新按它的两笔计 |
| `ShadZapBatch` | 同上 | 清过的批数（一批最多 `RKG_VID_SHAD_ZAP_MAX` 个 IOVA，一台引擎取一次 `VidJobLock`） |
| `ShadZapPick[5]` | 每次判定（一台引擎、一批一格） | 五种结果各出现几次，下标是 `RKG_VID_SHAD_ZAP_*` |
| `ShadZapShown` | 汇总行写出来时 | 已经写过的结果（`1 << RKG_VID_SHAD_ZAP_*`），同一结果只写第一次 |

两份影子同时存在时，`ShadSync`、`ShadClear`、`ShadWalk`、`ShadReadFail`、`ShadPageFail`、`ShadPageHigh`、`ShadMismatch`、`ShadClipped` 按两份各自的一次同步累加；`ShadCreate` 与 `ShadRelease` 按份计数。

## 5. 日志行

| 时机 | 级别 | 内容 |
|---|---|---|
| 建立影子页表 | `I` | 进程号、目录的物理地址、页表页张数、填充的页数、走表的页数、读失败的次数；VSI 的行另写 PTA 页的物理地址，并带 `av1` 前缀（`vdec: av1 shadow table ...`） |
| 首次填充跳过 | `W` | 进程指针、进程号、目录的物理地址，并写明根表物理地址未知；带 `ShadNoRoot` 的值 |
| 按物理地址读失败 | `E` | 进程指针、进程号、表页物理地址、级、起始 VA；只写第一次，之后计数 |
| 页表页分配失败 | `E` | 进程指针、进程号、GPU VA、**返回码**、级；只写第一次，之后计数 |
| 页表页 ≥ 4 GiB（VSI 格式） | `E` | 进程指针、进程号、页表页物理地址、GPU VA、级、`ShadPageHigh` 的累计次数；只写第一次，之后计数。由调用者按 `PageHigh`、`PageHighPa`、`PageHighVa` 写（`driver/vmmu.c` 的建立与钩子两处） |
| 首项地址与起始下标不一致 | `W` | 进程指针、进程号、记录给的首项 VA、起始下标、级、项数；只写第一次，之后计数 |
| 范围被截断 | `W`（前 32 次）、之后 `D` | 进程指针、起始 VA、项数；限频口径与分页执行路径相同 |
| 上级项重走 | `D` | 进程指针、级、起始 VA、项数、写入的页数、清掉的项数、走表的页数、读失败的次数 |
| 复制页表项清空影子 | `W` | 进程指针、进程号、项数、源表地址、目标表地址、清掉的项数、累计清掉的项数、目录的物理地址 |
| 释放 | `I` | 进程号、目录的物理地址、还回去的页表页数、累计的建立与同步数字；VSI 的行另写 PTA 页的物理地址，并带 `av1` 前缀 |
| 清项之后清 TLB | `I`（每种判定结果只写第一次） | `vdec: <对象> table of process <进程指针> (pid <进程号>): cleared <n> iova(s) of the TLB on <n> engine(s), <n> register write(s) in <n> batch(es) (dir <目录物理地址>); zap <n>, idle <n>, other job <n>, unit off <n>, no window <n>`。分号之前是这一次清 TLB 的数字：清过 TLB 的 IOVA 个数、清过 TLB 的引擎台数、寄存器写的笔数、攒批次数与影子目录的物理地址。分号之后是累计的判定次数：`zap`、`idle`、`other job`、`unit off`、`no window` 五项各自从开机以来的累计值，与这一次的数字无关（判定次序见第 1.3 节）。 |
| 登记扣留（`driver/vid_reset.c` 清队列之后） | `W` | `vdec: <原因>: the shadow page table of pid <进程号> is held on engine <引擎> (node <节点>, fence <栅栏号>): the unit may still read it; it is returned after this engine is reset or powered off (<链上项数> held now, n=<累计登记数>)` |
| 登记扣留时分配失败 | `E` | 原因、进程号、引擎、栅栏号、累计失败次数（`VidShadHoldFail`）；这一份没有登记 |
| 进程销毁时交给扣留项 | `W` | `vdec: process <进程指针> (pid <进程号>) destroyed: its shadow|av1 shadow table (dir <目录物理地址>) is held for engine <引擎> instead of being returned ...` |
| 扣留的那一份归还 | `I` | `vdec: the held shadow table is returned after the reset: pid <进程号>, engine <引擎>, fence <栅栏号>, dir <目录物理地址>, <n> page table(s) (n=<累计释放数>)`；复位后这一行的条数应等于登记且交出的份数 |
| 扣留项撤销（进程尚未交出） | `D` | 进程号、引擎、栅栏号；进程销毁时正常归还 |
| 清队列时的扣留状态 | `W` | `vdec: <原因>: the shadow page tables held on engine <引擎> are returned to the table page cache ...`（单元已停）或 `... stay held ...`（单元可能还在用） |
| 页错误的读回诊断（`driver/vid_reset.c`） | `E`（前 16 次），之后只计数 | 见下 |

叶级同步正常完成时不写行。

页错误的读回诊断一行（判定次序见 [design.md](design.md) 的"出错时的读回诊断"）：

```text
E vdec: job <栅栏号> page fault walk: group <组> addr 0x<故障地址> read|write; dte wrote 0x<写值> read 0x<组 0 读回>/0x<组 1 读回>; shadow dir <目录物理地址>[<目录下标>] 0x<目录项> -> pt <页表页物理地址>[<页表项下标>] 0x<页表项> -> pa <影子物理地址> flags 0x<页表项低 4 位>; gpu root <根表物理地址> levels <读到的级数> leaf <叶描述符> -> pa <GPU 物理地址>; same page <0|1>[, a table was unreadable]; layer: <判定名> (n=<累计次数>)
```

- 目录项无效时页表项写 0、`pa` 写 0；GPU 页表没有走到有效的叶时 `leaf` 与 `pa` 写 0。
- `flags` 的 bit0 有效、bit1 可读、bit2 可写、bit3 安全位。
- 行里不含 `vdec: page fault group ` 与 ` failed (`：探针按这两段找失败原因行，这一行与 `E vdec: page fault group ...` 一行并存，不替代它。

日志行的文字风格与其它模块相同：级别、模块名、对象、字段、取值。程序输出使用英文。

## 6. 与其它模块的接口

| 使用方 | 用到的内容 |
|---|---|
| [作业执行与完成](../../engine/jobs/README.md) | 节点 1 从进程对象取 `VidShadPa`，编码后写进两组的 `DTE_ADDR`；节点 2 取 `VidShadVsiPta` 写进 VSI 的 `0x38C` |
| [作业校验](../../engine/validation/README.md) | 与 `RkgVidShadAllow` 相同的范围条件 |
| [视频页错误](../page-faults/README.md) | 故障地址属于本进程时，由影子页表的内容判断这一段本应有映射还是本就不该有 |
| [节点与上下文](../../engine/nodes/README.md) | 节点 1 的第一个视频上下文建第 2 版（`RkgVidShadCreate`），节点 2 的第一个视频上下文建 VSI（`RkgVidShadCreateVsi`），进程销毁时一次释放两份 |
| GPU 页表与分页操作 | 只读走表：按物理地址读 VidMm 的表页，读法照只读走表查询 |

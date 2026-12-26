// rga3_oracle.c：RGA3 与 IEP2 的离线寄存器对照台。把本仓库驱动的写表描述（driver/video_wtab.h 的可写表、地址表与
//   RkgVidValidSubmit，video_rga3_calc.h、video_iep2_calc.h 的作业描述与常量，rk_iommu_v2.h 的第 2 版表项编码与 video_calc.h 的影子页表）
//   与 Linux 厂商内核、MPP 用户态、librga 的同一件事逐项比较。参照代码在运行时从 ext-src 抽取并编译（ref_*.c），
//   本文件只经 ref_api.h 取它们的结果。
//   五组用例：
//   1 rga3.const：系统段偏移、中断位、作业常量、命令段范围、地址表与厂商宏一一对应。
//   2 rga3.<任务>：拷贝、格式转换（含 YUV）、缩放、旋转与镜像等典型任务，每个任务由厂商路径生成 48 个命令值与从模式
//     写序，再核对 (a) 随 IOVA 变化的寄存器都在驱动的地址表里、地址表里非 0 的寄存器都随 IOVA 变化；(b) 驱动的
//     RkgVidValidSubmit 收这张表；(c) 驱动 RkgVidJobStep 的笔序与厂商从模式的写序逐笔相同；(d) 影子页表按厂商的
//     两级下标与反解走一遍，每个地址都落到期望的物理页，表项等于厂商编码；(e) 字段取值等于本仓库文档
//     docs/external/rk3588-video/rga3.md 写下的格式四元组、朝向、缩放系数、色彩转换与行距公式。拷贝任务另与探针
//     mesa/tests/vdecprobe/vdecprobe_rga3.h 的 VpRga3CopyTable 逐个比较 48 个值。
//   3 iep2.const、4 iep2.<任务>：同样的 (a)～(d)，(e) 对照 docs/video/d3d11-video/rga-iep/reference.md 的写表取值，
//     64×64 的两个模式另与探针 vdecprobe_iep2.h 的 VpIep2Table 逐个比较 60 个值。
//   5 mmu：寄存器偏移、命令码、DTE_ADDR 的读回掩码、强制复位的写值、一组物理地址的编码与反解、一组 IOVA 的两级下标，
//     含开发板实测的读写值。
//   输出：每项一行 "ok   <用例>: ..." 或 "FAIL <用例>: ..."。已知与参照不一致而驱动未改的用例（用例表的 Known 一格）
//   缺省不比对，只打一行 "SKIP <用例>: known driver difference <简述>"；加 --known-diff --findings <文件> 时照常比对，
//   逐项结果写进该文件、不计入 RESULT，标准输出每个用例只打一行 "KNOWN <用例>: ..."（见 KnownBegin），
//   RESULT 之前另打一行 "known-diff: <k> case(s) compared, details in <文件>"。
//   末行 "RESULT: PASS|FAIL (<n> ok, <f> FAIL, <s> SKIP)"，有 FAIL 时退出码 1；参数错误时打印用法，退出码 2。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "video_wtab.h"        // 单元 7、8 的可写表、地址表与 RkgVidValidSubmit
#include "video_calc.h"        // RkgVidMmuEnt、RkgVidShad*、RkgVidJobStep 与 IOMMU 第 2 版的偏移与位
#include "video_rga3_calc.h"   // RGA3 的系统段偏移、中断位、作业描述 RkgVidJobRga3 与中断开关表
#include "video_iep2_calc.h"   // IEP2 的偏移、中断位、作业描述 RkgVidJobIep2

// 探针的纯逻辑：一张拷贝表与两张 IEP2 表的写值、条目标志与私有数据的填写。头里另有本程序不调用的 static 函数，
//   对它们的"未引用"告警只在这两个头的范围内关闭
#pragma warning(push)
#pragma warning(disable : 4505)
#define VDECPROBE_RGA3_PURE
#include "../../mesa/tests/vdecprobe/vdecprobe_rga3.h"
#define VDECPROBE_IEP2_PURE
#include "../../mesa/tests/vdecprobe/vdecprobe_iep2.h"
#pragma warning(pop)

#include "ref_api.h"

// ---- 输出与计数 ----------------------------------------------------------------------------------------------------
static uint32_t    g_ok;
static uint32_t    g_fail;
static uint32_t    g_skip;
static int         g_knownDiff;      // --known-diff：已知差异的用例照常比对
static FILE       *g_findings;       // --findings <文件>：已知差异用例的逐项结果
static const char *g_findingsPath;
static const char *g_knownCase;      // 正在比对的已知差异用例；NULL = 不在这类用例里
static uint32_t    g_knownOk0;       // 进入该用例时的 g_ok、g_fail，KnownEnd 据此算出本用例的条数并还原
static uint32_t    g_knownFail0;
static uint32_t    g_knownRun;       // --known-diff 时比对过的已知差异用例数

// 逐项结果平时写标准输出，比对已知差异的用例时写 --findings 的文件
static void
Emit (const char *Tag, const char *Case, const char *Fmt, va_list Ap)
{
  FILE *F = (g_knownCase != NULL) ? g_findings : stdout;

  fprintf(F, "%s %s: ", Tag, Case);
  vfprintf(F, Fmt, Ap);
  fprintf(F, "\n");
}

static void
Ok (const char *Case, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  Emit("ok  ", Case, Fmt, Ap);
  va_end(Ap);
  g_ok++;
}

static void
Fail (const char *Case, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  Emit("FAIL", Case, Fmt, Ap);
  va_end(Ap);
  g_fail++;
}

// 两个取值相等记 ok，否则记 FAIL 并写出两边的名字与取值
static int
Same (const char *Case, const char *What, const char *NameA, uint64_t A, const char *NameB, uint64_t B)
{
  if (A == B) {
    Ok(Case, "%s = 0x%llX (%s, %s)", What, (unsigned long long)A, NameA, NameB);
    return 1;
  }
  Fail(Case, "%s: %s 0x%llX, %s 0x%llX", What, NameA, (unsigned long long)A, NameB, (unsigned long long)B);
  return 0;
}

// 已知的驱动差异：与参照不一致、驱动暂不修改的用例，在用例表的 Known 一格写一句简述（NULL = 照常比对的用例）。
//   用法：if (KnownBegin(用例, 简述)) { 比对; KnownEnd(); }
//   缺省：不比对，打一行 SKIP，计入 SKIP，返回 0。
//   --known-diff：返回 1，调用者照常比对；这个用例的逐项 ok/FAIL 写进 --findings 的文件，不计入 RESULT 的 ok 与 FAIL
//   （差异是已知的，比对它不让整轮失败），KnownEnd 在标准输出打一行 "KNOWN <用例>: ..." 写出本用例的条数与文件名。
static int
KnownBegin (const char *Case, const char *Brief)
{
  if (Brief == NULL) {
    return 1;
  }
  if (!g_knownDiff) {
    printf("SKIP %s: known driver difference %s\n", Case, Brief);
    g_skip++;
    return 0;
  }
  fprintf(g_findings, "[%s] known driver difference %s\n", Case, Brief);
  g_knownCase = Case;
  g_knownOk0 = g_ok;
  g_knownFail0 = g_fail;
  return 1;
}

static void
KnownEnd (void)
{
  if (g_knownCase == NULL) {
    return;
  }
  printf("KNOWN %s: compared with --known-diff, %u ok, %u FAIL (not counted in RESULT), details in %s\n", g_knownCase,
         (unsigned)(g_ok - g_knownOk0), (unsigned)(g_fail - g_knownFail0), g_findingsPath);
  fprintf(g_findings, "\n");
  g_ok = g_knownOk0;
  g_fail = g_knownFail0;
  g_knownCase = NULL;
  g_knownRun++;
}

// ---- 影子页表：主机内存里的目录与页表页，按厂商的走表方式反查 ---------------------------------------------------
// 页表页从这个池里取；物理地址取一组在 4 GiB 以上与跨 4 GiB 的值，编码的高 8 位都会用到。目录的物理地址取开发板
//   实测的 0x4_4BF1_D000（写 DTE_ADDR 0x4BF1D401、读回 0x4BF1D400）
#define SHAD_POOL    64u
#define SHAD_DIR_PA  0x44BF1D000ull

typedef struct _SHAD_PAGE {
  uint32_t W[1024];
} SHAD_PAGE;

static SHAD_PAGE    g_shadPool[SHAD_POOL];
static uint64_t     g_shadPa[SHAD_POOL];
static uint32_t     g_shadUsed;
static SHAD_PAGE    g_shadDir;
static RKG_VID_SHAD g_shad;

// 页表页的物理地址：前几张取开发板实测过的目录地址与 40 位边界附近的值，其余顺排在 0x3_0000_0000 起
static const uint64_t k_shadTabPa[] = {
  0x108E67000ull, 0x14E8CC000ull, 0xFFFFF000ull, 0x100000000ull, 0xFFFFFFF000ull, 0x4F85A6000ull,
};

static uint32_t
ShadAlloc (void *Ctx, volatile uint32_t **Cpu, uint64_t *Pa, int32_t *Status)
{
  uint32_t N = (uint32_t)(sizeof(k_shadTabPa) / sizeof(k_shadTabPa[0]));

  (void)Ctx;
  if (g_shadUsed >= SHAD_POOL) {
    *Status = -1;
    return 0u;
  }
  memset(&g_shadPool[g_shadUsed], 0, sizeof(g_shadPool[0]));
  *Cpu = g_shadPool[g_shadUsed].W;
  *Pa = (g_shadUsed < N) ? k_shadTabPa[g_shadUsed] : 0x300000000ull + (uint64_t)g_shadUsed * 0x1000ull;
  g_shadPa[g_shadUsed] = *Pa;
  g_shadUsed++;
  return 1u;
}

static void
ShadFree (void *Ctx, volatile uint32_t *Cpu, uint64_t Pa)
{
  (void)Ctx;
  (void)Cpu;
  (void)Pa;
}

static uint32_t
ShadRead (void *Ctx, uint64_t Pa, void *Buf)
{
  (void)Ctx;
  (void)Pa;
  (void)Buf;
  return 0u;   // 叶级同步不读表；上级同步不在本对照台的范围
}

static void
ShadReset (void)
{
  RKG_VID_SHAD_OPS Ops;

  Ops.Ctx = NULL;
  Ops.PageAlloc = ShadAlloc;
  Ops.PageFree = ShadFree;
  Ops.TableRead = ShadRead;
  g_shadUsed = 0u;
  memset(&g_shadDir, 0, sizeof(g_shadDir));
  RkgVidShadInit(&g_shad, g_shadDir.W, SHAD_DIR_PA, &Ops);
}

// 一块缓冲按页同步进影子页表：GPU 叶表的描述符是 物理地址 | 3（与 GPU 页表的页描述符相同），每 2 MiB 一张叶表
static int
ShadMap (const char *Case, uint32_t Iova, uint32_t Bytes, uint64_t BasePa)
{
  static uint64_t Tab[RKG_VID_SHAD_GPU_ENTRIES];
  uint32_t        First = Iova & ~0xFFFu;
  uint32_t        End = (Iova + Bytes + 0xFFFu) & ~0xFFFu;
  uint32_t        Va = First;

  while (Va < End) {
    RKG_VID_SHAD_RES Res;
    uint32_t         Start = (Va >> 12) & (RKG_VID_SHAD_GPU_ENTRIES - 1u);
    uint32_t         Count = RKG_VID_SHAD_GPU_ENTRIES - Start;
    uint32_t         I;

    if (Count > (End - Va) >> 12) {
      Count = (End - Va) >> 12;
    }
    memset(Tab, 0, sizeof(Tab));
    for (I = 0u; I < Count; I++) {
      uint64_t Pa = BasePa + (uint64_t)(Va - First) + (uint64_t)I * 0x1000ull;
      Tab[Start + I] = (Pa & RKG_VID_SHAD_DESC_PA) | RKG_VID_SHAD_DESC_TYPE;
    }
    memset(&Res, 0, sizeof(Res));
    if (RkgVidShadLeaf(&g_shad, Va, Start, Count, Tab, 0ull, 0ull, &Res) != 1u || Res.Pages != Count ||
        Res.PageFail != 0u || Res.Mismatch != 0u || Res.Clipped != 0u) {
      Fail(Case, "RkgVidShadLeaf va 0x%08X start %u count %u: pages %u pagefail %u mismatch %u clipped %u",
           (unsigned)Va, (unsigned)Start, (unsigned)Count, (unsigned)Res.Pages, (unsigned)Res.PageFail,
           (unsigned)Res.Mismatch, (unsigned)Res.Clipped);
      return 0;
    }
    Va += Count * 0x1000u;
  }
  return 1;
}

// 厂商 rk_iommu_iova_to_phys 的走法：目录项 = 目录[rk_iova_dte_index]，页表页 = rk_dte_pt_address_v2(目录项)，
//   页表项 = 页表页[rk_iova_pte_index]，物理地址 = rk_dte_pt_address_v2(页表项) + 页内偏移。页表页按物理地址在池里找
static int
ShadWalk (uint32_t Iova, uint64_t *Pa, uint32_t *Dte, uint32_t *Pte, uint64_t *PtPa)
{
  uint32_t I;

  *Dte = g_shadDir.W[RefRkIovaDteIndex(Iova)];
  if ((*Dte & 1u) == 0u) {
    return 0;
  }
  *PtPa = RefRkDtePtAddressV2(*Dte);
  for (I = 0u; I < g_shadUsed; I++) {
    if (g_shadPa[I] == *PtPa) {
      *Pte = g_shadPool[I].W[RefRkIovaPteIndex(Iova)];
      if ((*Pte & 1u) == 0u) {
        return 0;
      }
      *Pa = RefRkDtePtAddressV2(*Pte) + (Iova & 0xFFFu);
      return 1;
    }
  }
  return 0;
}

// 一块缓冲的每一页按厂商走法反查：物理地址等于同步进去的值，页表项等于 rk_mk_pte_v2(R|W)，目录项等于
//   rk_mk_dte_v2(页表页)。返回核对的页数，有不符时写 FAIL 并返回 0
static uint32_t
ShadCheckBuf (const char *Case, uint32_t Iova, uint32_t Bytes, uint64_t BasePa)
{
  uint32_t First = Iova & ~0xFFFu;
  uint32_t End = (Iova + Bytes + 0xFFFu) & ~0xFFFu;
  uint32_t Va;
  uint32_t N = 0u;

  for (Va = First; Va < End; Va += 0x1000u) {
    uint64_t Want = BasePa + (uint64_t)(Va - First);
    uint64_t Pa = 0ull;
    uint64_t PtPa = 0ull;
    uint32_t Dte = 0u;
    uint32_t Pte = 0u;

    if (ShadWalk(Va, &Pa, &Dte, &Pte, &PtPa) == 0) {
      Fail(Case, "shadow walk of iova 0x%08X found no valid entry (dte 0x%08X)", (unsigned)Va, (unsigned)Dte);
      return 0u;
    }
    if (Pa != Want || Pte != RefRkMkPteV2(Want, 1u, 1u) || Dte != RefRkMkDteV2(PtPa)) {
      Fail(Case, "iova 0x%08X: pa 0x%llX want 0x%llX, pte 0x%08X want 0x%08X, dte 0x%08X want 0x%08X", (unsigned)Va,
           (unsigned long long)Pa, (unsigned long long)Want, (unsigned)Pte, (unsigned)RefRkMkPteV2(Want, 1u, 1u),
           (unsigned)Dte, (unsigned)RefRkMkDteV2(PtPa));
      return 0u;
    }
    N++;
  }
  return N;
}

// ---- 一个作业的缓冲 ------------------------------------------------------------------------------------------------
#define BUF_MAX 12u

typedef struct _TASK_BUF {
  uint32_t Iova;
  uint32_t Bytes;
  uint64_t Pa;
} TASK_BUF;

typedef struct _TASK_BUFS {
  uint32_t N;
  TASK_BUF B[BUF_MAX];
} TASK_BUFS;

// 缓冲的物理地址：轮流取 4 GiB 以上、跨 4 GiB 与 40 位上沿附近的起点（RGA3 核 0 与 IEP2 的目录地址取自开发板实测）
static const uint64_t k_bufPa[] = {
  0x4F85A4000ull, 0xFFFF0000ull, 0x8000000000ull, 0x1F0000000ull, 0xFF00000000ull, 0x2A0000000ull,
};

// 依次排布缓冲：从 Base 起，每块按 1 MiB 对齐，块间空 1 MiB（地址扰动 1 MiB 时仍互不重叠）
static uint32_t
BufAdd (TASK_BUFS *T, uint32_t *Next, uint32_t Bytes)
{
  uint32_t Iova = *Next;

  if (T->N < BUF_MAX) {
    T->B[T->N].Iova = Iova;
    T->B[T->N].Bytes = Bytes;
    T->B[T->N].Pa = k_bufPa[T->N % (sizeof(k_bufPa) / sizeof(k_bufPa[0]))];
    T->N++;
  }
  *Next = Iova + ((Bytes + 0xFFFFFu) & ~0xFFFFFu) + 0x100000u;
  return Iova;
}

// 地址值落在哪块缓冲里，换算成物理地址；不在任何缓冲里返回 0
static int
BufPa (const TASK_BUFS *T, uint32_t Va, uint64_t *Pa)
{
  uint32_t I;

  for (I = 0u; I < T->N; I++) {
    if (Va >= T->B[I].Iova && Va - T->B[I].Iova < T->B[I].Bytes) {
      *Pa = T->B[I].Pa + (uint64_t)(Va - T->B[I].Iova);
      return 1;
    }
  }
  return 0;
}

// (d)：缓冲全部同步进影子页表并逐页反查；再把每个地址寄存器的取值按厂商走法反查到物理地址
static void
CheckShadow (const char *Case, const TASK_BUFS *T, const RKG_VID_REG_ENTRY *Ent, uint32_t Count)
{
  uint32_t Pages = 0u;
  uint32_t Addrs = 0u;
  uint32_t I;

  ShadReset();
  for (I = 0u; I < T->N; I++) {
    if (ShadMap(Case, T->B[I].Iova, T->B[I].Bytes, T->B[I].Pa) == 0) {
      return;
    }
  }
  for (I = 0u; I < T->N; I++) {
    uint32_t N = ShadCheckBuf(Case, T->B[I].Iova, T->B[I].Bytes, T->B[I].Pa);

    if (N == 0u) {
      return;
    }
    Pages += N;
  }
  for (I = 0u; I < Count; I++) {
    uint64_t Want = 0ull;
    uint64_t Pa = 0ull;
    uint64_t PtPa = 0ull;
    uint32_t Dte = 0u;
    uint32_t Pte = 0u;

    if ((Ent[I].Flags & RKG_VID_REG_F_IOVA) == 0u) {
      continue;
    }
    if (BufPa(T, Ent[I].Value, &Want) == 0) {
      Fail(Case, "reg 0x%03X address 0x%08X lies outside every task buffer", (unsigned)Ent[I].Reg,
           (unsigned)Ent[I].Value);
      return;
    }
    if (ShadWalk(Ent[I].Value, &Pa, &Dte, &Pte, &PtPa) == 0 || Pa != Want) {
      Fail(Case, "reg 0x%03X address 0x%08X walks to pa 0x%llX, want 0x%llX", (unsigned)Ent[I].Reg,
           (unsigned)Ent[I].Value, (unsigned long long)Pa, (unsigned long long)Want);
      return;
    }
    Addrs++;
  }
  Ok(Case, "shadow table: %u pages and %u address registers resolve through rk_iova_*_index/rk_dte_pt_address_v2, "
     "entries equal rk_mk_pte_v2(R|W)/rk_mk_dte_v2 (%u table pages)", (unsigned)Pages, (unsigned)Addrs,
     (unsigned)g_shadUsed);
}

// (c)：驱动的作业步骤与参照的写日志逐笔比较。参照的写去掉屏障与刷 TLB 两类记号，再去掉 Skip 指定的前几笔（调用者
//   已单独核对过的内核自管写）；驱动的步骤只取写笔。两边的写笔数、偏移与取值逐笔相同，且两边的启动笔都是最后一笔、
//   之前有屏障（驱动是显式的屏障笔，参照是 writel 的顺序保证或 wmb）
static void
CheckJobOrder (const char *Case, const RKG_VID_JOB_DESC *D, const RKG_VID_REG_ENTRY *Ent, uint32_t Count,
               const REF_JRNL *J, uint32_t Skip)
{
  RKG_VID_JOB_STEP S;
  uint32_t         Steps = RkgVidJobSteps(D, Count);
  uint32_t         Ref[REF_JRNL_MAX];
  uint32_t         NRef = 0u;
  uint32_t         I;
  uint32_t         K = 0u;

  for (I = 0u; I < J->N; I++) {
    if (J->E[I].Kind == REF_J_WRITE || J->E[I].Kind == REF_J_RELAXED) {
      if (Skip != 0u) {
        Skip--;
        continue;
      }
      Ref[NRef++] = I;
    }
  }
  for (I = 0u; I < Steps; I++) {
    if (RkgVidJobStep(D, I, Ent, Count, &S) == 0u) {
      Fail(Case, "RkgVidJobStep %u of %u returned no step", (unsigned)I, (unsigned)Steps);
      return;
    }
    if (S.Kind == RKG_VID_JOB_ST_BARRIER) {
      if (I + 2u != Steps) {
        Fail(Case, "driver barrier at step %u is not right before the start write (steps %u)", (unsigned)I,
             (unsigned)Steps);
        return;
      }
      continue;
    }
    if (S.Kind != RKG_VID_JOB_ST_WRITE) {
      Fail(Case, "driver step %u kind %u is neither a write nor a barrier", (unsigned)I, (unsigned)S.Kind);
      return;
    }
    if (K >= NRef) {
      Fail(Case, "driver writes more than the reference (%u): extra 0x%03X <- 0x%08X", (unsigned)NRef, (unsigned)S.Off,
           (unsigned)S.Val);
      return;
    }
    if (S.Off != J->E[Ref[K]].Off || S.Val != J->E[Ref[K]].Val) {
      Fail(Case, "write %u: driver 0x%03X <- 0x%08X, reference 0x%03X <- 0x%08X", (unsigned)K, (unsigned)S.Off,
           (unsigned)S.Val, (unsigned)J->E[Ref[K]].Off, (unsigned)J->E[Ref[K]].Val);
      return;
    }
    K++;
  }
  if (K != NRef) {
    Fail(Case, "driver writes %u, reference writes %u", (unsigned)K, (unsigned)NRef);
    return;
  }
  I = Ref[NRef - 1u];
  if (I + 1u != J->N || (J->E[I].Kind != REF_J_WRITE && (I == 0u || J->E[I - 1u].Kind != REF_J_BARRIER))) {
    Fail(Case, "reference start write is not the last ordered write");
    return;
  }
  Ok(Case, "job order: %u writes equal in offset, value and order; start write last behind a barrier",
     (unsigned)K);
}

// 作业开始时的页目录切换（RkgVidMmuSwitchTable）：写进 DTE_ADDR 的值等于厂商 rk_iommu_enable 写的
//   rk_mk_dte_v2(目录物理地址)，之后清整个 TLB（厂商 iep2_run 在每个作业启动前 mpp_iommu_flush_tlb，本驱动在切换
//   页目录时做同一件事）。Base 是这组 IOMMU 在单元窗口里的偏移
static void
CheckSwitchDir (const char *Case, const RKG_VID_MMU_BANK *Bank, uint32_t Base)
{
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_SW_STEPS];
  uint32_t         Dte = RkgVidMmuEnt(SHAD_DIR_PA, RKG_VID_MMU_ENT_VALID);
  uint32_t         DteAt = RKG_VID_MMU_SW_STEPS;
  uint32_t         ZapAt = RKG_VID_MMU_SW_STEPS;
  uint32_t         I;

  memset(T, 0, sizeof(T));
  RkgVidMmuSwitchTable(Bank, 0u, Dte, T);
  for (I = 0u; I < RKG_VID_MMU_SW_STEPS; I++) {
    if (T[I].Op != RKG_VID_SEQ_WRITE) {
      continue;
    }
    if (T[I].Off == Base + RKG_VID_MMU_DTE_ADDR && T[I].Val == RefRkMkDteV2(SHAD_DIR_PA)) {
      DteAt = I;
    }
    if (T[I].Off == Base + RKG_VID_MMU_COMMAND && T[I].Val == RKG_VID_MMU_CMD_ZAP && DteAt < I) {
      ZapAt = I;
    }
  }
  if (DteAt < RKG_VID_MMU_SW_STEPS && ZapAt < RKG_VID_MMU_SW_STEPS) {
    Ok(Case, "page-directory switch (space %u, group base 0x%03X) writes DTE_ADDR = rk_mk_dte_v2(0x%llX) = 0x%08X, then zaps the TLB",
       (unsigned)Bank->Space, (unsigned)Base, (unsigned long long)SHAD_DIR_PA, (unsigned)Dte);
  } else {
    Fail(Case, "page-directory switch at 0x%03X: DTE_ADDR write with 0x%08X at step %u, TLB zap after it at step %u",
         (unsigned)Base, (unsigned)RefRkMkDteV2(SHAD_DIR_PA), (unsigned)DteAt, (unsigned)ZapAt);
  }
}

// (a)：两次生成（IOVA 整体平移 1 MiB）之间变化的寄存器都在驱动的地址表里；驱动地址表里取值非 0 的寄存器都随之变化
typedef uint32_t (*ADDR_FN)(uint32_t Format, uint32_t Reg);

static void
CheckAddrSet (const char *Case, ADDR_FN Addr, uint32_t Format, const RKG_VID_REG_ENTRY *A, const RKG_VID_REG_ENTRY *B,
              uint32_t Count)
{
  uint32_t Moved = 0u;
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    uint32_t InTab = Addr(Format, A[I].Reg);
    uint32_t Diff = (A[I].Value != B[I].Value) ? 1u : 0u;

    if (A[I].Reg != B[I].Reg) {
      Fail(Case, "entry %u reg 0x%03X vs 0x%03X between the two builds", (unsigned)I, (unsigned)A[I].Reg,
           (unsigned)B[I].Reg);
      return;
    }
    if (Diff != 0u && InTab == 0u) {
      Fail(Case, "reg 0x%03X follows the IOVA (0x%08X -> 0x%08X) but is not in the driver address table",
           (unsigned)A[I].Reg, (unsigned)A[I].Value, (unsigned)B[I].Value);
      return;
    }
    if (InTab != 0u && A[I].Value != 0u && Diff == 0u) {
      Fail(Case, "reg 0x%03X is in the driver address table, holds 0x%08X, and does not follow the IOVA",
           (unsigned)A[I].Reg, (unsigned)A[I].Value);
      return;
    }
    Moved += Diff;
  }
  Ok(Case, "address registers: %u follow the IOVA, all in the driver address table", (unsigned)Moved);
}

// ---- RGA3 ---------------------------------------------------------------------------------------------------------
// 命令段的寄存器偏移与厂商宏名（docs/external/rk3588-video/rga3.md 的"48 个命令寄存器"表）
typedef struct _DOC_REG {
  const char *Vendor;
  uint32_t    Off;
} DOC_REG;

static const DOC_REG k_docRga3Regs[] = {
  { "RGA3_WIN0_RD_CTRL_OFFSET", 0x100u },     { "RGA3_WIN0_Y_BASE_OFFSET", 0x110u },
  { "RGA3_WIN0_U_BASE_OFFSET", 0x114u },      { "RGA3_WIN0_V_BASE_OFFSET", 0x118u },
  { "RGA3_WIN0_VIR_STRIDE_OFFSET", 0x11Cu },  { "RGA3_WIN0_FBC_OFF_OFFSET", 0x120u },
  { "RGA3_WIN0_SRC_SIZE_OFFSET", 0x124u },    { "RGA3_WIN0_ACT_OFF_OFFSET", 0x128u },
  { "RGA3_WIN0_ACT_SIZE_OFFSET", 0x12Cu },    { "RGA3_WIN0_DST_SIZE_OFFSET", 0x130u },
  { "RGA3_WIN0_SCL_FAC_OFFSET", 0x134u },     { "RGA3_WIN0_UV_VIR_STRIDE_OFFSET", 0x138u },
  { "RGA3_WIN1_RD_CTRL_OFFSET", 0x140u },     { "RGA3_WIN1_Y_BASE_OFFSET", 0x150u },
  { "RGA3_WIN1_U_BASE_OFFSET", 0x154u },      { "RGA3_WIN1_V_BASE_OFFSET", 0x158u },
  { "RGA3_WIN1_VIR_STRIDE_OFFSET", 0x15Cu },  { "RGA3_WIN1_FBC_OFF_OFFSET", 0x160u },
  { "RGA3_WIN1_SRC_SIZE_OFFSET", 0x164u },    { "RGA3_WIN1_ACT_OFF_OFFSET", 0x168u },
  { "RGA3_WIN1_ACT_SIZE_OFFSET", 0x16Cu },    { "RGA3_WIN1_DST_SIZE_OFFSET", 0x170u },
  { "RGA3_WIN1_SCL_FAC_OFFSET", 0x174u },     { "RGA3_WIN1_UV_VIR_STRIDE_OFFSET", 0x178u },
  { "RGA3_OVLP_CTRL_OFFSET", 0x180u },        { "RGA3_OVLP_OFF_OFFSET", 0x184u },
  { "RGA3_OVLP_TOP_KEY_MIN_OFFSET", 0x188u }, { "RGA3_OVLP_TOP_KEY_MAX_OFFSET", 0x18Cu },
  { "RGA3_OVLP_TOP_CTRL_OFFSET", 0x190u },    { "RGA3_OVLP_BOT_CTRL_OFFSET", 0x194u },
  { "RGA3_OVLP_TOP_ALPHA_OFFSET", 0x198u },   { "RGA3_OVLP_BOT_ALPHA_OFFSET", 0x19Cu },
  { "RGA3_WR_CTRL_OFFSET", 0x1A0u },          { "RGA3_WR_FBCE_CTRL_OFFSET", 0x1A4u },
  { "RGA3_WR_VIR_STRIDE_OFFSET", 0x1A8u },    { "RGA3_WR_PL_VIR_STRIDE_OFFSET", 0x1ACu },
  { "RGA3_WR_Y_BASE_OFFSET", 0x1B0u },        { "RGA3_WR_U_BASE_OFFSET", 0x1B4u },
  { "RGA3_WR_V_BASE_OFFSET", 0x1B8u },
};
#define DOC_RGA3_REGS ((uint32_t)(sizeof(k_docRga3Regs) / sizeof(k_docRga3Regs[0])))

// 命令字的下标（偏移 0x100 起每 4 字节一个）
#define W_IDX(off)        (((off) - 0x100u) / 4u)
#define W_WIN0_RD_CTRL    W_IDX(0x100u)
#define W_WIN0_Y_BASE     W_IDX(0x110u)
#define W_WIN0_VIR_STRIDE W_IDX(0x11Cu)
#define W_WIN0_SRC_SIZE   W_IDX(0x124u)
#define W_WIN0_ACT_OFF    W_IDX(0x128u)
#define W_WIN0_ACT_SIZE   W_IDX(0x12Cu)
#define W_WIN0_DST_SIZE   W_IDX(0x130u)
#define W_WIN0_SCL_FAC    W_IDX(0x134u)
#define W_WIN0_UV_STRIDE  W_IDX(0x138u)
#define W_OVLP_CTRL       W_IDX(0x180u)
#define W_OVLP_OFF        W_IDX(0x184u)
#define W_WR_CTRL         W_IDX(0x1A0u)
#define W_WR_VIR_STRIDE   W_IDX(0x1A8u)
#define W_WR_PL_STRIDE    W_IDX(0x1ACu)
#define W_WR_Y_BASE       W_IDX(0x1B0u)
#define W_RESERVED_1BC    W_IDX(0x1BCu)

static void
CheckRga3Consts (void)
{
  static const char *const C3 = "rga3.const";
  REF_RGA3_CONSTS          C;
  uint32_t                 N = RefRga3OffsetCount();
  uint32_t                 AddrNames = 0u;
  uint32_t                 MaxOff = 0u;
  uint32_t                 I;
  uint32_t                 K;

  RefRga3Consts(&C);
  // 系统段偏移
  Same(C3, "SYS_CTRL offset", "driver", RKG_VID_RGA3_SYS_CTRL, "RGA3_SYS_CTRL", C.SysCtrl);
  Same(C3, "CMD_CTRL offset", "driver", RKG_VID_RGA3_CMD_CTRL, "RGA3_CMD_CTRL", C.CmdCtrl);
  Same(C3, "CMD_ADDR offset", "driver", RKG_VID_RGA3_CMD_ADDR, "RGA3_CMD_ADDR", C.CmdAddr);
  Same(C3, "VERSION offset", "driver", RKG_VID_RGA3_VERSION, "RGA3_VERSION_NUM", C.VersionNum);
  Same(C3, "INT_EN offset", "driver", RKG_VID_RGA3_INT_EN, "RGA3_INT_EN", C.IntEn);
  Same(C3, "INT_RAW offset", "driver", RKG_VID_RGA3_INT_RAW, "RGA3_INT_RAW", C.IntRaw);
  Same(C3, "INT_MSK offset", "driver", RKG_VID_RGA3_INT_MSK, "RGA3_INT_MSK", C.IntMsk);
  Same(C3, "INT_CLR offset", "driver", RKG_VID_RGA3_INT_CLR, "RGA3_INT_CLR", C.IntClr);
  Same(C3, "RO_SRST offset", "driver", RKG_VID_RGA3_RO_SRST, "RGA3_RO_SRST", C.RoSrst);
  Same(C3, "STATUS0 offset", "driver", RKG_VID_RGA3_STATUS0, "RGA3_STATUS0", C.Status0);
  Same(C3, "CMD_STATE offset", "driver", RKG_VID_RGA3_CMD_STATE, "RGA3_CMD_STATE", C.CmdState);
  Same(C3, "IOMMU group base", "driver", RKG_VID_RGA3_MMU_BASE, "RGA3_IOMMU_REG_BASE", C.IommuRegBase);
  // 中断位与作业常量
  Same(C3, "INT_ALL", "driver", RKG_VID_RGA3_INT_ALL, "FRM_DONE|CMD_LINE_FINISH|ERROR_MASK",
       C.IntFrmDone | C.IntCmdLineFinish | C.IntErrorMask);
  Same(C3, "INT_MMU", "driver", RKG_VID_RGA3_INT_MMU, "m_RGA3_INT_RGA_MMU_INTR", C.IntMmu);
  Same(C3, "job error mask", "driver", RKG_VID_RGA3_JOB_ERR_MASK, "m_RGA3_INT_ERROR_MASK", C.IntErrorMask);
  Same(C3, "job done bits", "driver", RKG_VID_RGA3_JOB_DONE, "FRM_DONE|CMD_LINE_FINISH",
       C.IntFrmDone | C.IntCmdLineFinish);
  Same(C3, "job SYS_CTRL (slave mode)", "driver", RKG_VID_RGA3_JOB_SYS_CTRL, "LGC_CLK_ON|FRMEND_AUTO_RSTN_EN",
       C.SysLgcClkOn | C.SysFrmendAutoRst);
  Same(C3, "job SYS_CTRL command-mode bit", "driver", RKG_VID_RGA3_JOB_SYS_CTRL & C.SysCmdMode1, "slave mode", 0u);
  Same(C3, "job start value", "driver", RKG_VID_RGA3_JOB_START, "sys_ctrl|RGA_SART",
       C.SysLgcClkOn | C.SysFrmendAutoRst | C.SysStart);
  Same(C3, "soft reset request", "driver", RKG_VID_RGA3_SRST_REQ, "CCLK_SRESET(1)|ACLK_SRESET(1)", C.SysSrstReq);
  Same(C3, "soft reset done mask", "driver", RKG_VID_RGA3_SRST_DONE, "m_RGA3_RO_SRST_RO_RST_DONE", C.RoSrstDone);
  Same(C3, "rga3_data.mmu is RGA_IOMMU (single task runs in slave mode)", "driver slave-only", 1u, "vendor",
       C.MmuIsIommu);
  // 中断使能：厂商每个作业写一次，本驱动在上电链与复位入口写同一个值（作业描述的说明）。核对两边的值相同
  Same(C3, "INT_EN value of the power-up IRQ table", "driver RkgVidRga30SeqIrqOn[1]", RkgVidRga30SeqIrqOn[1].Val,
       "rga3_set_reg slave int_en", C.IntFrmDone | C.IntCmdLineFinish | C.IntErrorMask);
  Same(C3, "IRQ table writes INT_EN", "driver", RkgVidRga30SeqIrqOn[1].Off, "RGA3_INT_EN", C.IntEn);
  Same(C3, "core 1 IRQ table INT_EN value", "driver RkgVidRga31SeqIrqOn[1]", RkgVidRga31SeqIrqOn[1].Val,
       "rga3_set_reg slave int_en", C.IntFrmDone | C.IntCmdLineFinish | C.IntErrorMask);
  CheckSwitchDir(C3, &RkgVidMmuBankRga30, C.IommuRegBase);
  CheckSwitchDir(C3, &RkgVidMmuBankRga31, C.IommuRegBase);
  // 命令段的范围与个数
  Same(C3, "command segment first", "driver", RKG_VID_VALID_RGA3_REG_FIRST, "RGA3_CMD_REG_BASE", C.CmdRegBase);
  Same(C3, "command register count", "driver", RKG_VID_VALID_RGA3_WRITABLE_COUNT, "rga3_data.cmd_reg_size",
       C.CmdRegSize);
  Same(C3, "command register count macro", "driver", RKG_VID_VALID_RGA3_WRITABLE_COUNT, "RGA3_CMD_REG_SIZE",
       C.CmdRegSizeMacro);
  Same(C3, "command segment last", "driver", RKG_VID_VALID_RGA3_REG_LAST, "base + 4 * (cmd_reg_size - 1)",
       C.CmdRegBase + 4u * (C.CmdRegSize - 1u));
  // 厂商的每个命令段偏移宏：在驱动范围里、与文档的偏移表一致；名字是 Y/U/V 基址的正好是驱动的地址表
  Same(C3, "named command offsets", "vendor *_OFFSET macros", N, "docs rga3.md table", DOC_RGA3_REGS);
  for (I = 0u; I < N; I++) {
    const char *Name = NULL;
    uint32_t    Off = 0u;
    uint32_t    Abs;
    uint32_t    IsAddr;
    uint32_t    Kind = 0u;
    size_t      L;

    (void)RefRga3OffsetAt(I, &Name, &Off);
    Abs = C.CmdRegBase + Off;
    L = strlen(Name);
    IsAddr = (L > 14u && strcmp(Name + L - 14u, "_Y_BASE_OFFSET") == 0) ||
             (L > 14u && strcmp(Name + L - 14u, "_U_BASE_OFFSET") == 0) ||
             (L > 14u && strcmp(Name + L - 14u, "_V_BASE_OFFSET") == 0) ? 1u : 0u;
    AddrNames += IsAddr;
    if (Abs > MaxOff) {
      MaxOff = Abs;
    }
    if (RkgVidValidWrRga3(RKG_VID_SUB_FMT_RGA3, Abs, &Kind) == 0u) {
      Fail(C3, "%s = 0x%03X is not writable for the driver", Name, (unsigned)Abs);
      continue;
    }
    if (RkgVidValidAddrRga3(RKG_VID_SUB_FMT_RGA3, Abs) != IsAddr) {
      Fail(C3, "%s = 0x%03X: driver address table says %u, vendor name says %u", Name, (unsigned)Abs,
           (unsigned)RkgVidValidAddrRga3(RKG_VID_SUB_FMT_RGA3, Abs), (unsigned)IsAddr);
      continue;
    }
    for (K = 0u; K < DOC_RGA3_REGS; K++) {
      if (strcmp(k_docRga3Regs[K].Vendor, Name) == 0) {
        break;
      }
    }
    if (K == DOC_RGA3_REGS || k_docRga3Regs[K].Off != Abs) {
      Fail(C3, "%s = 0x%03X does not match docs rga3.md (%s)", Name, (unsigned)Abs,
           (K == DOC_RGA3_REGS) ? "name missing" : "offset differs");
      continue;
    }
    Ok(C3, "%s = 0x%03X writable, address=%u in driver and vendor", Name, (unsigned)Abs, (unsigned)IsAddr);
  }
  Same(C3, "address registers", "driver RKG_VID_VALID_RGA3_ADDRESS_COUNT", RKG_VID_VALID_RGA3_ADDRESS_COUNT,
       "vendor *_{Y,U,V}_BASE_OFFSET", AddrNames);
  // 0x1BC：厂商写循环覆盖它（cmd_reg_size = 48），但没有任何宏给它命名，驱动只收 0
  Same(C3, "reserved 0x1BC is past the last named offset", "driver RKG_VID_VALID_RGA3_REG_RESERVED",
       RKG_VID_VALID_RGA3_REG_RESERVED, "last named offset + 4", MaxOff + 4u);
}

// 文档的格式四元组（docs/external/rk3588-video/rga3.md "格式与字节序"一节的表）：像素格式、存放方式、像素交换、
//   YC 交换，另有每像素字节（Y 或 RGB 平面）与是否 YUV。写侧不收 YUYV，Pic 记 0xFF
typedef struct _DOC_FMT {
  uint32_t Pic;
  uint32_t Layout;
  uint32_t PixSwap;
  uint32_t YcSwap;
  uint32_t Bpp;
  uint32_t Yuv;
} DOC_FMT;

static const DOC_FMT k_docRd[REF_FMT_COUNT] = {
  { 8u, 2u, 0u, 0u, 4u, 0u },   // REF_FMT_RGBA8888：R8G8B8A8 读侧 8/2/0/0
  { 6u, 2u, 0u, 0u, 4u, 0u },   // REF_FMT_BGRA8888：B8G8R8A8 6/2/0/0
  { 6u, 2u, 0u, 0u, 4u, 0u },   // REF_FMT_BGRX8888：B8G8R8X8 6/2/0/0
  { 0u, 1u, 0u, 0u, 1u, 1u },   // REF_FMT_NV12：0/1/0/0
  { 1u, 2u, 0u, 1u, 2u, 1u },   // REF_FMT_YUYV：YUY2 1/2/0/1
};

static const DOC_FMT k_docWr[REF_FMT_COUNT] = {
  { 6u, 2u, 1u, 0u, 4u, 0u },      // R8G8B8A8 写侧 6/2/1/0
  { 6u, 2u, 0u, 0u, 4u, 0u },      // B8G8R8A8 6/2/0/0
  { 6u, 2u, 0u, 0u, 4u, 0u },      // B8G8R8X8 6/2/0/0
  { 0u, 1u, 0u, 0u, 1u, 1u },      // NV12 0/1/0/0
  { 0xFFu, 0u, 0u, 0u, 2u, 1u },   // YUY2 写侧不收
};

// 整个表面的字节数（Y 或 RGB 平面加色度平面）
static uint32_t
SurfBytes (const REF_RGA3_SURF *S)
{
  uint32_t Y = S->VirW * S->VirH * k_docRd[S->Fmt].Bpp;

  return (S->Fmt == REF_FMT_NV12) ? Y + Y / 2u : Y;
}

// 文档"缩放"一节的系数：相等为 0；缩小 int(65536 × (d - 1) / (s - 1)) + 1；放大 int(65536 × (s - 1) / (d - 1))，整除时减 1
static uint32_t
DocScale (uint32_t S, uint32_t D)
{
  uint64_t Num;

  if (S == D) {
    return 0u;
  }
  if (S > D) {
    return (uint32_t)((65536ull * (D - 1u)) / (S - 1u)) + 1u;
  }
  Num = 65536ull * (S - 1u);
  return (uint32_t)(Num / (D - 1u)) - (((Num % (D - 1u)) == 0u) ? 1u : 0u);
}

// 文档"色彩转换"一节：librga 的编号到硬件模式。Y2R 的编号 1、2、3 取模式 0、2、1；R2Y 的编号 2、1、3 取模式 0、2、1
static uint32_t
DocCscMode (uint32_t Csc, uint32_t Y2r)
{
  uint32_t C = Y2r ? (Csc & 3u) : ((Csc >> 2) & 3u);

  if (Y2r) {
    return (C == 2u) ? 2u : (C == 3u) ? 1u : 0u;
  }
  return (C == 1u) ? 2u : (C == 3u) ? 1u : 0u;
}

static uint32_t
Bits (uint32_t V, uint32_t Hi, uint32_t Lo)
{
  return (V >> Lo) & ((Hi - Lo == 31u) ? 0xFFFFFFFFu : ((1u << (Hi - Lo + 1u)) - 1u));
}

static uint32_t
Align16 (uint32_t V)
{
  return (V + 15u) & ~15u;
}

// (e)：单窗口任务（源进 win0、目的经写出，目的矩形起点为 0）的字段与文档逐项比较
static void
CheckRga3Doc (const char *Case, const REF_RGA3_TASK *T, const uint32_t *W)
{
  const DOC_FMT *Rd = &k_docRd[T->Src.Fmt];
  const DOC_FMT *Wr = &k_docWr[T->Dst.Fmt];
  uint32_t       Steps = T->Rot / 90u;
  uint32_t       Rot = Steps & 1u;
  uint32_t       Hf = (T->Flip == 1u) ? 1u : 0u;
  uint32_t       Vf = (T->Flip == 2u) ? 1u : 0u;
  uint32_t       Xm = Hf ^ ((Steps >= 2u) ? 1u : 0u);
  uint32_t       Ym = Vf ^ ((Steps >= 2u) ? 1u : 0u);
  uint32_t       Sh = Rot ? T->Src.H : T->Src.W;    // 旋转之后的源宽、源高
  uint32_t       Sv = Rot ? T->Src.W : T->Src.H;
  uint32_t       Y2r = (Rd->Yuv != 0u && Wr->Yuv == 0u) ? 1u : 0u;
  uint32_t       R2y = (Rd->Yuv == 0u && Wr->Yuv != 0u) ? 1u : 0u;
  uint32_t       Csc = T->Csc;
  uint32_t       Ctrl = W[W_WIN0_RD_CTRL];
  uint32_t       WrCtrl = W[W_WR_CTRL];

  if (Csc == 0u) {
    Csc = (Y2r ? 0x1u : 0u) | ((R2y || Wr->Yuv) ? (0x2u << 2) : 0u);   // librga 的缺省编号（文档"色彩转换"一节）
  }
  Same(Case, "WIN0_RD_CTRL enable", "vendor", Bits(Ctrl, 0u, 0u), "doc", 1u);
  Same(Case, "WIN0_RD_CTRL rd_mode", "vendor", Bits(Ctrl, 2u, 1u), "doc raster", 0u);
  Same(Case, "WIN0_RD_CTRL pic_format", "vendor", Bits(Ctrl, 7u, 4u), "doc", Rd->Pic);
  Same(Case, "WIN0_RD_CTRL rd_format", "vendor", Bits(Ctrl, 9u, 8u), "doc", Rd->Layout);
  Same(Case, "WIN0_RD_CTRL pix_swap", "vendor", Bits(Ctrl, 12u, 12u), "doc", Rd->PixSwap);
  Same(Case, "WIN0_RD_CTRL yc_swap", "vendor", Bits(Ctrl, 13u, 13u), "doc", Rd->YcSwap);
  Same(Case, "WIN0_RD_CTRL rot", "vendor", Bits(Ctrl, 16u, 16u), "doc rotation & 1", Rot);
  Same(Case, "WIN0_RD_CTRL xmirror", "vendor", Bits(Ctrl, 17u, 17u), "doc hflip ^ (rotation >= 2)", Xm);
  Same(Case, "WIN0_RD_CTRL ymirror", "vendor", Bits(Ctrl, 18u, 18u), "doc vflip ^ (rotation >= 2)", Ym);
  Same(Case, "WIN0_RD_CTRL hor_by", "vendor", Bits(Ctrl, 20u, 20u), "doc", (Sh == T->Dst.W) ? 1u : 0u);
  Same(Case, "WIN0_RD_CTRL hor_up", "vendor", Bits(Ctrl, 21u, 21u), "doc", (Sh < T->Dst.W) ? 1u : 0u);
  Same(Case, "WIN0_RD_CTRL ver_by", "vendor", Bits(Ctrl, 22u, 22u), "doc", (Sv == T->Dst.H) ? 1u : 0u);
  Same(Case, "WIN0_RD_CTRL ver_up", "vendor", Bits(Ctrl, 23u, 23u), "doc", (Sv < T->Dst.H) ? 1u : 0u);
  Same(Case, "WIN0_RD_CTRL y2r", "vendor", Bits(Ctrl, 24u, 24u), "doc", Y2r);
  Same(Case, "WIN0_RD_CTRL r2y", "vendor", Bits(Ctrl, 25u, 25u), "doc", R2y);
  Same(Case, "WIN0_RD_CTRL csc_mode", "vendor", Bits(Ctrl, 27u, 26u), "doc",
       (Y2r || R2y) ? DocCscMode(Csc, Y2r) : 0u);
  Same(Case, "WIN0_SCL_FAC horizontal", "vendor", W[W_WIN0_SCL_FAC] & 0xFFFFu, "doc", DocScale(Sh, T->Dst.W));
  Same(Case, "WIN0_SCL_FAC vertical", "vendor", W[W_WIN0_SCL_FAC] >> 16, "doc", DocScale(Sv, T->Dst.H));
  Same(Case, "WIN0_ACT_SIZE", "vendor", W[W_WIN0_ACT_SIZE], "doc source w|h<<16", T->Src.W | (T->Src.H << 16));
  Same(Case, "WIN0_DST_SIZE", "vendor", W[W_WIN0_DST_SIZE], "doc output w|h<<16", T->Dst.W | (T->Dst.H << 16));
  Same(Case, "WIN0_ACT_OFF", "vendor", W[W_WIN0_ACT_OFF], "doc x|y<<16", T->Src.X | (T->Src.Y << 16));
  Same(Case, "WIN0_SRC_SIZE", "vendor", W[W_WIN0_SRC_SIZE], "doc align16(x+w)|align16(y+h)<<16",
       Align16(T->Src.X + T->Src.W) | (Align16(T->Src.Y + T->Src.H) << 16));
  Same(Case, "WIN0_VIR_STRIDE", "vendor", W[W_WIN0_VIR_STRIDE], "doc align16(vir_w*bpp)>>2",
       Align16(T->Src.VirW * Rd->Bpp) >> 2);
  Same(Case, "WIN0_UV_VIR_STRIDE", "vendor", W[W_WIN0_UV_STRIDE], "doc",
       (T->Src.Fmt == REF_FMT_NV12) ? (Align16(T->Src.VirW) >> 2) : (Align16(T->Src.VirW * Rd->Bpp) >> 2));
  Same(Case, "WIN0_Y_BASE", "vendor", W[W_WIN0_Y_BASE], "doc surface start", T->Src.Iova);
  Same(Case, "OVLP_CTRL overlay domain (bit2)", "vendor", Bits(W[W_OVLP_CTRL], 2u, 2u), "doc output is YUV", Wr->Yuv);
  Same(Case, "WR_CTRL wr_mode", "vendor", Bits(WrCtrl, 1u, 0u), "doc raster", 0u);
  Same(Case, "WR_CTRL fbce_sparse", "vendor", Bits(WrCtrl, 2u, 2u), "doc vendor constant", 1u);
  Same(Case, "WR_CTRL pic_format", "vendor", Bits(WrCtrl, 7u, 4u), "doc", Wr->Pic);
  Same(Case, "WR_CTRL wr_format", "vendor", Bits(WrCtrl, 9u, 8u), "doc", Wr->Layout);
  Same(Case, "WR_CTRL 10b compact", "vendor", Bits(WrCtrl, 10u, 10u), "doc vendor constant", 1u);
  Same(Case, "WR_CTRL pix_swap", "vendor", Bits(WrCtrl, 12u, 12u), "doc", Wr->PixSwap);
  Same(Case, "WR_CTRL outstanding_max", "vendor", Bits(WrCtrl, 18u, 13u), "doc vendor constant", 0xFu);
  Same(Case, "WR_CTRL yc_swap", "vendor", Bits(WrCtrl, 20u, 20u), "doc", Wr->YcSwap);
  Same(Case, "WR_VIR_STRIDE", "vendor", W[W_WR_VIR_STRIDE], "doc align16(vir_w*bpp)>>2",
       Align16(T->Dst.VirW * Wr->Bpp) >> 2);
  Same(Case, "WR_PL_VIR_STRIDE", "vendor", W[W_WR_PL_STRIDE], "doc align16(vir_w)>>2", Align16(T->Dst.VirW) >> 2);
  Same(Case, "WR_Y_BASE", "vendor", W[W_WR_Y_BASE], "doc surface start", T->Dst.Iova);
}

// 一张 48 条的提交私有数据（探针的 VpRga3PrivInit：条目按偏移升序、地址表里非 0 的值置 IOVA 标志）
static void
Rga3Priv (RKG_VID_SUB_PRIV *Sp, const uint32_t *Cmd)
{
  VpRga3PrivInit(Sp, Cmd);
}

typedef struct _RGA3_CASE {
  const char   *Name;
  REF_RGA3_TASK T;
  int           Doc;    // 1 = 单窗口任务，按文档核对字段
  int           Probe;  // 1 = 与探针的 VpRga3CopyTable 比较
  const char   *Known;  // 已知差异的简述（见 KnownBegin）；NULL = 照常比对
} RGA3_CASE;

#define SURF(fmt, vw, vh, x, y, w, h) { (fmt), 0u, (vw), (vh), (x), (y), (w), (h) }

static const RGA3_CASE k_rga3Cases[] = {
  // 拷贝：与探针 -rga3 组的 1280×720 表同形
  { "rga3.copy_rgba_1280x720", { SURF(REF_FMT_RGBA8888, 1280u, 720u, 0u, 0u, 1280u, 720u),
    SURF(REF_FMT_RGBA8888, 1280u, 720u, 0u, 0u, 1280u, 720u), 0u, 0u, 0u }, 1, 1 },
  { "rga3.copy_bgra_crop", { SURF(REF_FMT_BGRA8888, 640u, 360u, 32u, 16u, 256u, 128u),
    SURF(REF_FMT_BGRA8888, 256u, 128u, 0u, 0u, 256u, 128u), 0u, 0u, 0u }, 1, 0 },
  // 格式转换：YUV → RGB（缺省 BT.601 有限、BT.709）、RGB → YUV、YUYV → RGB、RGBA → BGRX
  { "rga3.nv12_to_bgra", { SURF(REF_FMT_NV12, 640u, 360u, 0u, 0u, 640u, 360u),
    SURF(REF_FMT_BGRA8888, 640u, 360u, 0u, 0u, 640u, 360u), 0u, 0u, 0u }, 1, 0 },
  { "rga3.nv12_to_bgra_bt709", { SURF(REF_FMT_NV12, 640u, 360u, 0u, 0u, 640u, 360u),
    SURF(REF_FMT_BGRA8888, 640u, 360u, 0u, 0u, 640u, 360u), 0u, 0u, 3u }, 1, 0 },
  { "rga3.rgba_to_nv12", { SURF(REF_FMT_RGBA8888, 640u, 360u, 0u, 0u, 640u, 360u),
    SURF(REF_FMT_NV12, 640u, 360u, 0u, 0u, 640u, 360u), 0u, 0u, 0u }, 1, 0 },
  { "rga3.yuyv_to_bgra", { SURF(REF_FMT_YUYV, 320u, 240u, 0u, 0u, 320u, 240u),
    SURF(REF_FMT_BGRA8888, 320u, 240u, 0u, 0u, 320u, 240u), 0u, 0u, 0u }, 1, 0 },
  { "rga3.rgba_to_bgrx", { SURF(REF_FMT_RGBA8888, 320u, 240u, 0u, 0u, 320u, 240u),
    SURF(REF_FMT_BGRX8888, 320u, 240u, 0u, 0u, 320u, 240u), 0u, 0u, 0u }, 1, 0 },
  { "rga3.nv12_copy", { SURF(REF_FMT_NV12, 640u, 360u, 0u, 0u, 640u, 360u),
    SURF(REF_FMT_NV12, 640u, 360u, 0u, 0u, 640u, 360u), 0u, 0u, 0u }, 1, 0 },
  // 缩放：缩小、放大（含整除时减 1 的 4 倍）、两轴一放一缩、YUV 缩放
  { "rga3.scale_down_bgra", { SURF(REF_FMT_BGRA8888, 1280u, 720u, 0u, 0u, 1280u, 720u),
    SURF(REF_FMT_BGRA8888, 640u, 360u, 0u, 0u, 640u, 360u), 0u, 0u, 0u }, 1, 0 },
  { "rga3.scale_up_bgra", { SURF(REF_FMT_BGRA8888, 320u, 180u, 0u, 0u, 320u, 180u),
    SURF(REF_FMT_BGRA8888, 1280u, 720u, 0u, 0u, 1280u, 720u), 0u, 0u, 0u }, 1, 0 },
  { "rga3.scale_up_exact", { SURF(REF_FMT_BGRA8888, 128u, 129u, 0u, 0u, 128u, 129u),
    SURF(REF_FMT_BGRA8888, 128u, 257u, 0u, 0u, 128u, 257u), 0u, 0u, 0u }, 1, 0 },
  { "rga3.scale_mixed_bgra", { SURF(REF_FMT_BGRA8888, 640u, 480u, 0u, 0u, 640u, 480u),
    SURF(REF_FMT_BGRA8888, 800u, 300u, 0u, 0u, 800u, 300u), 0u, 0u, 0u }, 1, 0 },
  { "rga3.nv12_scale_to_bgra", { SURF(REF_FMT_NV12, 1920u, 1088u, 0u, 0u, 1920u, 1080u),
    SURF(REF_FMT_BGRA8888, 1280u, 720u, 0u, 0u, 1280u, 720u), 0u, 0u, 0u }, 1, 0 },
  // 旋转与镜像
  { "rga3.rot90_bgra", { SURF(REF_FMT_BGRA8888, 256u, 128u, 0u, 0u, 256u, 128u),
    SURF(REF_FMT_BGRA8888, 128u, 256u, 0u, 0u, 128u, 256u), 90u, 0u, 0u }, 1, 0 },
  { "rga3.rot180_bgra", { SURF(REF_FMT_BGRA8888, 256u, 128u, 0u, 0u, 256u, 128u),
    SURF(REF_FMT_BGRA8888, 256u, 128u, 0u, 0u, 256u, 128u), 180u, 0u, 0u }, 1, 0 },
  { "rga3.rot270_bgra", { SURF(REF_FMT_BGRA8888, 256u, 128u, 0u, 0u, 256u, 128u),
    SURF(REF_FMT_BGRA8888, 128u, 256u, 0u, 0u, 128u, 256u), 270u, 0u, 0u }, 1, 0 },
  { "rga3.flip_h_bgra", { SURF(REF_FMT_BGRA8888, 256u, 128u, 0u, 0u, 256u, 128u),
    SURF(REF_FMT_BGRA8888, 256u, 128u, 0u, 0u, 256u, 128u), 0u, 1u, 0u }, 1, 0 },
  { "rga3.flip_v_bgra", { SURF(REF_FMT_BGRA8888, 256u, 128u, 0u, 0u, 256u, 128u),
    SURF(REF_FMT_BGRA8888, 256u, 128u, 0u, 0u, 256u, 128u), 0u, 2u, 0u }, 1, 0 },
  { "rga3.rot90_nv12_scale", { SURF(REF_FMT_NV12, 640u, 360u, 0u, 0u, 640u, 360u),
    SURF(REF_FMT_BGRA8888, 180u, 320u, 0u, 0u, 180u, 320u), 90u, 0u, 0u }, 1, 0 },
  // 写到目的的子矩形：厂商改走两窗口路径（源进 win1、目的进 win0 与写出），win1 的三个地址寄存器因此被用到
  { "rga3.copy_into_dst_rect", { SURF(REF_FMT_BGRA8888, 256u, 128u, 0u, 0u, 256u, 128u),
    SURF(REF_FMT_BGRA8888, 640u, 360u, 64u, 32u, 256u, 128u), 0u, 0u, 0u }, 0, 0 },
};

static void
RunRga3Case (const RGA3_CASE *Rc)
{
  static RKG_VID_SUB_PRIV Sp;
  static RKG_VID_SUB_PRIV Sp2;
  static REF_JRNL         J;
  static REF_JRNL         J2;
  REF_RGA3_TASK           T = Rc->T;
  REF_RGA3_TASK           T2;
  TASK_BUFS               Bufs;
  RKG_VID_VALID_RES       Res;
  uint32_t                Cmd[REF_RGA3_CMD_MAX];
  uint32_t                Cmd2[REF_RGA3_CMD_MAX];
  uint32_t                Next = 0x10200000u;   // vdec0 第一个解码分配的映射地址（开发板实测），本对照台作排布起点
  char                    Why[160];
  uint32_t                I;

  memset(&Bufs, 0, sizeof(Bufs));
  T.Src.Iova = BufAdd(&Bufs, &Next, SurfBytes(&T.Src));
  T.Dst.Iova = BufAdd(&Bufs, &Next, SurfBytes(&T.Dst));
  if (RefRga3Build(&T, Cmd, REF_RGA3_CMD_MAX, &J, Why, sizeof(Why)) == 0) {
    Fail(Rc->Name, "reference build: %s", Why);
    return;
  }
  if (J.Overflow != 0u) {
    Fail(Rc->Name, "reference journal overflow (%u)", (unsigned)J.Overflow);
    return;
  }
  T2 = T;
  T2.Src.Iova += 0x100000u;
  T2.Dst.Iova += 0x100000u;
  if (RefRga3Build(&T2, Cmd2, REF_RGA3_CMD_MAX, &J2, Why, sizeof(Why)) == 0) {
    Fail(Rc->Name, "reference build (shifted): %s", Why);
    return;
  }
  Rga3Priv(&Sp, Cmd);
  Rga3Priv(&Sp2, Cmd2);

  // (a) 地址寄存器
  CheckAddrSet(Rc->Name, RkgVidValidAddrRga3, RKG_VID_SUB_FMT_RGA3, Sp.Entry, Sp2.Entry, Sp.Count);

  // (b) 驱动的整条核对
  if (RkgVidValidSubmit(&Sp, Sp.Entry, (uint32_t)(sizeof(Sp.Entry) / sizeof(Sp.Entry[0])), RKG_VID_SUB_UNIT_RGA3,
                        0ull, 0ull, &Res) == RKG_VID_VALID_OK) {
    Ok(Rc->Name, "RkgVidValidSubmit accepts the %u-entry table", (unsigned)Sp.Count);
  } else {
    Fail(Rc->Name, "RkgVidValidSubmit rejects: code %u entry %u reg 0x%03X value 0x%08X field %s", (unsigned)Res.Code,
         (unsigned)Res.Entry, (unsigned)Res.Reg, (unsigned)Res.Value, Res.Field ? Res.Field : "-");
  }

  // (c) 作业写序：厂商从模式先写 INT_EN（本驱动在上电时写同一个值，rga3.const 已核对），比较时跳过这一笔
  if (J.N == 0u || J.E[0].Off != RKG_VID_RGA3_INT_EN) {
    Fail(Rc->Name, "reference does not start with INT_EN (first write 0x%03X)", J.N ? (unsigned)J.E[0].Off : 0u);
  } else {
    Same(Rc->Name, "per-job INT_EN of the reference equals the power-up value", "rga3_set_reg", J.E[0].Val,
         "driver RKG_VID_RGA3_INT_ALL", RKG_VID_RGA3_INT_ALL);
    CheckJobOrder(Rc->Name, &RkgVidJobRga3, Sp.Entry, Sp.Count, &J, 1u);
  }

  // (d) 影子页表
  CheckShadow(Rc->Name, &Bufs, Sp.Entry, Sp.Count);

  // (e) 字段与文档；两窗口任务另核对叠加偏移
  Same(Rc->Name, "reserved 0x1BC", "vendor", Cmd[W_RESERVED_1BC], "driver accepts only", 0u);
  if (Rc->Doc) {
    CheckRga3Doc(Rc->Name, &T, Cmd);
  } else {
    Same(Rc->Name, "OVLP_OFF", "vendor", Cmd[W_OVLP_OFF], "doc dst x|y<<16", T.Dst.X | (T.Dst.Y << 16));
  }

  // 探针的拷贝表
  if (Rc->Probe) {
    uint32_t P[VP_RGA3_REG_COUNT];
    uint32_t Bad = 0u;

    if (VpRga3CopyTable(T.Src.W, T.Src.H, T.Src.VirW * 4u, T.Src.Iova, T.Dst.Iova, P) == 0) {
      Fail(Rc->Name, "VpRga3CopyTable refused %ux%u", (unsigned)T.Src.W, (unsigned)T.Src.H);
      return;
    }
    for (I = 0u; I < VP_RGA3_REG_COUNT; I++) {
      if (P[I] != Cmd[I]) {
        Fail(Rc->Name, "probe VpRga3CopyTable reg 0x%03X = 0x%08X, vendor 0x%08X", (unsigned)(0x100u + 4u * I),
             (unsigned)P[I], (unsigned)Cmd[I]);
        Bad++;
      }
    }
    if (Bad == 0u) {
      Ok(Rc->Name, "probe VpRga3CopyTable equals the vendor table in all %u registers", (unsigned)VP_RGA3_REG_COUNT);
    }
  }
}

// ---- IEP2 ---------------------------------------------------------------------------------------------------------
static void
CheckIep2Consts (void)
{
  static const char *const C8 = "iep2.const";
  REF_IEP2_CONSTS          C;
  uint32_t                 I;
  uint32_t                 Bad = 0u;

  RefIep2Consts(&C);
  Same(C8, "FRM_START offset", "driver", RKG_VID_IEP2_FRM_START, "IEP2_REG_FRM_START", C.FrmStart);
  Same(C8, "IEP_CONFIG0 offset", "driver", RKG_VID_IEP2_CONFIG0, "IEP2_REG_IEP_CONFIG0", C.IepConfig0);
  Same(C8, "WORK_MODE offset", "driver", RKG_VID_IEP2_WORK_MODE, "IEP2_REG_WORK_MODE", C.WorkMode);
  Same(C8, "INT_EN offset", "driver", RKG_VID_IEP2_INT_EN_REG, "IEP2_REG_INT_EN", C.IntEn);
  Same(C8, "TIMEOUT_CFG offset", "driver", RKG_VID_IEP2_TIMEOUT_CFG, "IEP2_REG_TIMEOUT_CFG", C.TimeoutCfg);
  Same(C8, "CONFIG0 reset and protect bits", "driver RKG_VID_VALID_IEP2_CONFIG0_RESET", RKG_VID_VALID_IEP2_CONFIG0_RESET,
       "CCLK_SRESET_P|ACLK_SRESET_P|HANDSAVE_P|RST_PROTECT_EN", C.ResetBits);
  Same(C8, "soft reset bit", "driver", RKG_VID_IEP2_SOFT_RST_BIT, "IEP2_REG_ACLK_SRESET_P", C.AclkSreset);
  Same(C8, "soft reset done bit", "driver", RKG_VID_IEP2_STATUS_DONE, "IEP2_REG_ARST_FINISH_DONE", C.ArstFinishDone);
  Same(C8, "valid interrupt bits", "driver RKG_VID_IEP2_INT_VALID", RKG_VID_IEP2_INT_VALID, "RO_VALID_INT_STS",
       C.ValidIntSts);
  Same(C8, "job end mask", "driver", RKG_VID_IEP2_JOB_END_MASK, "RO_VALID_INT_STS", C.ValidIntSts);
  Same(C8, "job done bit", "driver", RKG_VID_IEP2_JOB_DONE_BIT, "RO_FRM_DONE_STS", C.FrmDoneSts);
  Same(C8, "job timeout bit", "driver", RKG_VID_IEP2_JOB_TIMEOUT_BIT, "RO_TIMEOUT_STS", C.TimeoutSts);
  Same(C8, "job error mask", "driver", RKG_VID_IEP2_JOB_ERR_MASK, "RO_VALID_INT_STS & ~RO_FRM_DONE_STS",
       C.ValidIntSts & ~C.FrmDoneSts);
  Same(C8, "I1O1T mode: MPP user value", "MPP IEP2_DIL_MODE_I1O1T", C.ModeI1O1T, "kernel ROCKCHIP_IEP2_DIL_MODE_I1O1T",
       C.KModeI1O1T);
  Same(C8, "I1O1T mode: probe value", "probe VP_IEP2_MODE_I1O1T", VP_IEP2_MODE_I1O1T, "MPP", C.ModeI1O1T);
  Same(C8, "BYPASS mode: MPP user value", "MPP IEP2_DIL_MODE_BYPASS", C.ModeBypass,
       "kernel ROCKCHIP_IEP2_DIL_MODE_BYPASS", C.KModeBypass);
  Same(C8, "BYPASS mode: probe value", "probe VP_IEP2_MODE_BYPASS", VP_IEP2_MODE_BYPASS, "MPP", C.ModeBypass);
  for (I = 0u; I < 16u; I++) {
    if (C.KMtnTab[I] != C.UMtnTab[I] || C.UMtnTab[I] != k_vpIep2MtnTab[I]) {
      Fail(C8, "motion table word %u: kernel 0x%08X, MPP 0x%08X, probe 0x%08X", (unsigned)I, (unsigned)C.KMtnTab[I],
           (unsigned)C.UMtnTab[I], (unsigned)k_vpIep2MtnTab[I]);
      Bad++;
    }
  }
  if (Bad == 0u) {
    Ok(C8, "default motion table: kernel, MPP and probe agree in all 16 words");
  }
  // 中断使能：上电表与作业固定笔写同一个值（厂商每个作业写一次，见 iep2.<任务> 的写序核对）
  Same(C8, "IRQ-on table writes INT_EN", "driver RkgVidIep2SeqIrqOn", RkgVidIep2SeqIrqOn[1].Off, "IEP2_REG_INT_EN",
       C.IntEn);
  // IEP2 的 IOMMU 组基址 0x800 取自设备树（厂商源码里没有这个常量），这里只核对切换页目录的写值与清 TLB
  CheckSwitchDir(C8, &RkgVidMmuBankIep2, RKG_VID_IEP2_MMU_BASE);
}

// IEP2 一个任务的缓冲：三帧源、两场输出、MD、MV、ROI。MD、MV、ROI 的字节数取探针的分配（vdecprobe_iep2.h）
static void
Iep2Layout (REF_IEP2_TASK *T, TASK_BUFS *B, uint32_t Base)
{
  uint32_t Next = Base;
  uint32_t SrcBytes = T->SrcStride * T->H * 3u / 2u;
  uint32_t DstBytes = T->DstStride * T->H * 3u / 2u;
  uint32_t I;

  memset(B, 0, sizeof(*B));
  for (I = 0u; I < 3u; I++) {
    T->SrcY[I] = BufAdd(B, &Next, SrcBytes);
    T->SrcUv[I] = T->SrcY[I] + T->SrcStride * T->H;
    T->SrcV[I] = 0u;    // 半平面没有 V 平面：写 0、不标地址（rga-iep reference.md 13.2）
  }
  for (I = 0u; I < 2u; I++) {
    T->DstY[I] = BufAdd(B, &Next, DstBytes);
    T->DstC[I] = T->DstY[I] + T->DstStride * T->H;
  }
  T->Md = BufAdd(B, &Next, VP_IEP2_MD_BYTES);
  T->Mv = BufAdd(B, &Next, VP_IEP2_MV_BYTES);
  T->Roi = BufAdd(B, &Next, VP_IEP2_ROI_BYTES);
}

// 写日志里 FRM_START 之前的全部写换成寄存器镜像；同一偏移写两次判失败
#define IEP2_IMG_WORDS (0x200u / 4u)

static int
Iep2Image (const char *Case, const REF_JRNL *J, uint32_t *Img, uint8_t *Set)
{
  uint32_t I;

  memset(Img, 0, IEP2_IMG_WORDS * sizeof(uint32_t));
  memset(Set, 0, IEP2_IMG_WORDS);
  if (J->Overflow != 0u || J->N < 2u) {
    Fail(Case, "reference journal empty or overflowed (%u, overflow %u)", (unsigned)J->N, (unsigned)J->Overflow);
    return 0;
  }
  for (I = 0u; I + 1u < J->N; I++) {
    uint32_t Off = J->E[I].Off;

    if (J->E[I].Kind != REF_J_WRITE && J->E[I].Kind != REF_J_RELAXED) {
      continue;
    }
    if (Off >= 0x200u || (Off & 3u) != 0u || Set[Off / 4u] != 0u || Off == RKG_VID_IEP2_FRM_START) {
      Fail(Case, "reference write %u to 0x%03X is out of range, unaligned, repeated or an early start", (unsigned)I,
           (unsigned)Off);
      return 0;
    }
    Img[Off / 4u] = J->E[I].Val;
    Set[Off / 4u] = 1u;
  }
  return 1;
}

typedef struct _IEP2_DOC {
  uint32_t Off;
  uint32_t Val;
  const char *Name;
} IEP2_DOC;

typedef struct _IEP2_CASE {
  const char     *Name;
  uint32_t        Mode;
  uint32_t        Bff;
  uint32_t        W;
  uint32_t        H;
  uint32_t        SrcStride;
  uint32_t        DstStride;
  const IEP2_DOC *Doc;       // 文档 rga-iep reference.md 13.2 的取值；NULL = 无
  uint32_t        DocCount;
  int             Probe;     // 1 = 与探针 VpIep2Table 比较
  const char     *Known;     // 已知差异的简述（见 KnownBegin）；NULL = 照常比对
} IEP2_CASE;

// docs/video/d3d11-video/rga-iep/reference.md 13.2 节：720 × 480（源行距 768、输出行距 720）与 1920 × 1080 两例
static const IEP2_DOC k_doc720Tff[] = {
  { 0x004u, 0x00010303u, "IEP_CONFIG0" },     { 0x038u, 0x01DF02CFu, "SRC_IMG_SIZE" },
  { 0x030u, 0x00C000C0u, "VIR_SRC_IMG_WIDTH" }, { 0x034u, 0x000000B4u, "VIR_DST_IMG_WIDTH" },
  { 0x040u, 0x0002FF01u, "DIL_CONFIG0 (TFF)" }, { 0x0E0u, 0x00000164u, "MD_CONFIG0" },
  { 0x0E4u, 0x3C3C001Eu, "DECT_CONFIG0" },     { 0x0F0u, 0u, "OSD_LIMIT_CONFIG" },
  { 0x0F4u, 0u, "OSD_LIMIT_AREA(0)" },         { 0x0F8u, 0u, "OSD_LIMIT_AREA(1)" },
  { 0x0FCu, 0x00020092u, "OSD_CONFIG0" },      { 0x120u, 0x001444A5u, "ME_CONFIG0" },
  { 0x124u, 0x00001B24u, "ME_LIMIT_CONFIG" },  { 0x130u, 0x0000000Cu, "EEDI_CONFIG0" },
  { 0x134u, 0x00000001u, "BLE_CONFIG0" },      { 0x138u, 0x001004FFu, "COMB_CONFIG0" },
  { 0x070u, 0u, "SRC_ADDR_CURV" },             { 0x078u, 0u, "SRC_ADDR_NXTV" },
  { 0x080u, 0u, "SRC_ADDR_PREV" },
};
static const IEP2_DOC k_doc720Bff[] = {
  { 0x040u, 0x0002FF21u, "DIL_CONFIG0 (BFF)" },
};
static const IEP2_DOC k_doc1080[] = {
  { 0x038u, 0x0437077Fu, "SRC_IMG_SIZE" },     { 0x030u, 0x01E001E0u, "VIR_SRC_IMG_WIDTH" },
  { 0x034u, 0x000001E0u, "VIR_DST_IMG_WIDTH" }, { 0x0FCu, 0x00020186u, "OSD_CONFIG0" },
  { 0x040u, 0x0002FF01u, "DIL_CONFIG0 (TFF)" },
};

#define DOCN(a) (a), (uint32_t)(sizeof(a) / sizeof((a)[0]))

static const IEP2_CASE k_iep2Cases[] = {
  { "iep2.i5o2_720x480_tff", REF_IEP2_I5O2, 0u, 720u, 480u, 768u, 720u, DOCN(k_doc720Tff), 0 },
  { "iep2.i5o2_720x480_bff", REF_IEP2_I5O2, 1u, 720u, 480u, 768u, 720u, DOCN(k_doc720Bff), 0 },
  { "iep2.i5o2_1920x1080", REF_IEP2_I5O2, 0u, 1920u, 1080u, 1920u, 1920u, DOCN(k_doc1080), 0 },
  { "iep2.i1o1t_64x64", REF_IEP2_I1O1T, 0u, 64u, 64u, 64u, 64u, NULL, 0u, 1 },
  { "iep2.bypass_64x64", REF_IEP2_BYPASS, 0u, 64u, 64u, 64u, 64u, NULL, 0u, 1 },
};

static void
RunIep2Case (const IEP2_CASE *Ic)
{
  static RKG_VID_SUB_ENC_PRIV Ep;
  static RKG_VID_SUB_ENC_PRIV Ep2;
  static REF_JRNL             J;
  static REF_JRNL             J2;
  static REF_JRNL             Drv;
  REF_IEP2_TASK               T;
  REF_IEP2_TASK               T2;
  TASK_BUFS                   Bufs;
  TASK_BUFS                   Bufs2;
  RKG_VID_VALID_RES           Res;
  RKG_VID_JOB_STEP            S;
  uint32_t                    Img[IEP2_IMG_WORDS];
  uint32_t                    Img2[IEP2_IMG_WORDS];
  uint32_t                    DImg[IEP2_IMG_WORDS];
  uint8_t                     Set[IEP2_IMG_WORDS];
  uint8_t                     Set2[IEP2_IMG_WORDS];
  uint32_t                    Table[VP_IEP2_REG_COUNT];
  uint32_t                    Table2[VP_IEP2_REG_COUNT];
  uint32_t                    User = 0u;
  uint32_t                    Steps;
  uint32_t                    Bad = 0u;
  char                        Why[160];
  uint32_t                    I;

  memset(&T, 0, sizeof(T));
  T.Mode = Ic->Mode;
  T.Bff = Ic->Bff;
  T.W = Ic->W;
  T.H = Ic->H;
  T.SrcStride = Ic->SrcStride;
  T.DstStride = Ic->DstStride;
  Iep2Layout(&T, &Bufs, 0x20000000u);
  T2 = T;
  Iep2Layout(&T2, &Bufs2, 0x20100000u);
  if (RefIep2Run(&T, &J, Why, sizeof(Why)) == 0 || RefIep2Run(&T2, &J2, Why, sizeof(Why)) == 0) {
    Fail(Ic->Name, "reference run: %s", Why);
    return;
  }
  if (Iep2Image(Ic->Name, &J, Img, Set) == 0 || Iep2Image(Ic->Name, &J2, Img2, Set2) == 0) {
    return;
  }

  // 启动：最后一笔是带顺序保证的 FRM_START ← 1，紧前是屏障
  if (J.N < 3u || J.E[J.N - 1u].Kind != REF_J_WRITE || J.E[J.N - 1u].Off != RKG_VID_IEP2_FRM_START ||
      J.E[J.N - 2u].Kind != REF_J_BARRIER) {
    Fail(Ic->Name, "reference does not end with barrier + FRM_START");
    return;
  }
  Same(Ic->Name, "start value", "vendor iep2_run", J.E[J.N - 1u].Val, "driver RKG_VID_IEP2_JOB_START_VAL",
       RKG_VID_IEP2_JOB_START_VAL);
  // 厂商在屏障之前刷一次 TLB；本驱动在作业开始切换页目录时清 TLB（iep2.const 的切换页目录一项）
  Same(Ic->Name, "TLB flush right before the barrier", "vendor iep2_run", J.E[J.N - 3u].Kind, "REF_J_TLB", REF_J_TLB);
  // 内核自管的三笔：厂商在配置函数里写，本驱动由作业描述的固定笔写，取值相同
  for (I = 0u; I < RKG_VID_IEP2_JOB_FIXED_COUNT; I++) {
    uint32_t Off = RkgVidIep2JobFixed[I].Off;

    if (Set[Off / 4u] == 0u) {
      Fail(Ic->Name, "reference never writes kernel register 0x%03X", (unsigned)Off);
      return;
    }
    Same(Ic->Name, "kernel-owned register value", "driver fixed step", RkgVidIep2JobFixed[I].Val, "vendor iep2_run",
         Img[Off / 4u]);
  }
  // 用户写的集合：厂商写的其余偏移都在驱动的可写表里，个数等于 60
  for (I = 0u; I < IEP2_IMG_WORDS; I++) {
    uint32_t Off = I * 4u;
    uint32_t Kind = 0u;
    uint32_t Fixed = (Off == RKG_VID_IEP2_WORK_MODE || Off == RKG_VID_IEP2_TIMEOUT_CFG ||
                      Off == RKG_VID_IEP2_INT_EN_REG) ? 1u : 0u;

    if (Set[I] == 0u || Fixed) {
      continue;
    }
    if (RkgVidValidWrIep2(RKG_VID_SUB_FMT_IEP2, Off, &Kind) == 0u) {
      Fail(Ic->Name, "vendor writes 0x%03X, not in the driver writable table", (unsigned)Off);
      Bad++;
    }
    User++;
  }
  if (Bad != 0u) {
    return;
  }
  Same(Ic->Name, "user-written registers", "vendor", User, "driver RKG_VID_VALID_IEP2_WRITABLE_COUNT",
       RKG_VID_VALID_IEP2_WRITABLE_COUNT);
  if (User != RKG_VID_VALID_IEP2_WRITABLE_COUNT) {
    return;
  }
  for (I = 0u; I < VP_IEP2_REG_COUNT; I++) {
    Table[I] = Img[k_vpIep2Regs[I] / 4u];
    Table2[I] = Img2[k_vpIep2Regs[I] / 4u];
  }
  VpIep2PrivInit(&Ep, Table, 1u);
  VpIep2PrivInit(&Ep2, Table2, 1u);

  // (a) 地址寄存器
  CheckAddrSet(Ic->Name, RkgVidValidAddrIep2, RKG_VID_SUB_FMT_IEP2, Ep.Table.Entry, Ep2.Table.Entry, Ep.Table.Count);

  // (b) 驱动的整条核对
  if (RkgVidValidSubmit((const RKG_VID_SUB_PRIV *)&Ep.Table, Ep.Table.Entry,
                        (uint32_t)(sizeof(Ep.Table.Entry) / sizeof(Ep.Table.Entry[0])), RKG_VID_SUB_UNIT_IEP2, 0ull,
                        0ull, &Res) == RKG_VID_VALID_OK) {
    Ok(Ic->Name, "RkgVidValidSubmit accepts the %u-entry table", (unsigned)Ep.Table.Count);
  } else {
    Fail(Ic->Name, "RkgVidValidSubmit rejects: code %u entry %u reg 0x%03X value 0x%08X field %s", (unsigned)Res.Code,
         (unsigned)Res.Entry, (unsigned)Res.Reg, (unsigned)Res.Value, Res.Field ? Res.Field : "-");
  }

  // (c) 作业：厂商在配置函数里穿插写内核自管的三笔，本驱动先写固定笔再写用户条目；启动笔之前的写没有副作用，
  //   因此比较启动时刻的寄存器镜像，再核对两边都以屏障与启动笔收尾
  memset(&Drv, 0, sizeof(Drv));
  Steps = RkgVidJobSteps(&RkgVidJobIep2, Ep.Table.Count);
  for (I = 0u; I < Steps; I++) {
    if (RkgVidJobStep(&RkgVidJobIep2, I, Ep.Table.Entry, Ep.Table.Count, &S) == 0u) {
      Fail(Ic->Name, "RkgVidJobStep %u of %u returned no step", (unsigned)I, (unsigned)Steps);
      return;
    }
    RefJrnlAdd(&Drv, (S.Kind == RKG_VID_JOB_ST_BARRIER) ? REF_J_BARRIER : REF_J_WRITE, S.Off, S.Val);
  }
  if (Iep2Image(Ic->Name, &Drv, DImg, Set2) == 0) {
    return;
  }
  if (Drv.E[Drv.N - 1u].Off != RKG_VID_IEP2_FRM_START || Drv.E[Drv.N - 2u].Kind != REF_J_BARRIER) {
    Fail(Ic->Name, "driver job does not end with barrier + FRM_START");
    return;
  }
  for (I = 0u; I < IEP2_IMG_WORDS; I++) {
    if (Set[I] != Set2[I] || Img[I] != DImg[I]) {
      Fail(Ic->Name, "register image at start, 0x%03X: driver %s0x%08X, vendor %s0x%08X", (unsigned)(I * 4u),
           Set2[I] ? "" : "(unwritten) ", (unsigned)DImg[I], Set[I] ? "" : "(unwritten) ", (unsigned)Img[I]);
      Bad++;
    }
  }
  if (Bad == 0u) {
    Ok(Ic->Name, "register image at start equals the vendor's (%u writes each), both end with barrier + FRM_START",
       (unsigned)(Drv.N - 2u));
  }

  // (d) 影子页表
  CheckShadow(Ic->Name, &Bufs, Ep.Table.Entry, Ep.Table.Count);

  // (e) 文档的取值
  for (I = 0u; I < Ic->DocCount; I++) {
    Same(Ic->Name, Ic->Doc[I].Name, "vendor", Img[Ic->Doc[I].Off / 4u], "docs rga-iep reference.md 13.2",
         Ic->Doc[I].Val);
  }

  // 探针的 64 × 64 表：18 个地址按 VP_IEP2_A_* 的角色给（与厂商宏名一一对应：A_SRC_CURY 是 SRC_ADDR_CURY，依此类推）
  if (Ic->Probe) {
    uint32_t A[VP_IEP2_ADDR_COUNT];
    uint32_t P[VP_IEP2_REG_COUNT];

    A[VP_IEP2_A_SRC_CURY] = T.SrcY[0];
    A[VP_IEP2_A_SRC_NXTY] = T.SrcY[1];
    A[VP_IEP2_A_SRC_PREY] = T.SrcY[2];
    A[VP_IEP2_A_SRC_CURUV] = T.SrcUv[0];
    A[VP_IEP2_A_SRC_CURV] = T.SrcV[0];
    A[VP_IEP2_A_SRC_NXTUV] = T.SrcUv[1];
    A[VP_IEP2_A_SRC_NXTV] = T.SrcV[1];
    A[VP_IEP2_A_SRC_PREUV] = T.SrcUv[2];
    A[VP_IEP2_A_SRC_PREV] = T.SrcV[2];
    A[VP_IEP2_A_SRC_MD] = T.Md;
    A[VP_IEP2_A_SRC_MV] = T.Mv;
    A[VP_IEP2_A_ROI] = T.Roi;
    A[VP_IEP2_A_DST_TOPY] = T.DstY[0];
    A[VP_IEP2_A_DST_BOTY] = T.DstY[1];
    A[VP_IEP2_A_DST_TOPC] = T.DstC[0];
    A[VP_IEP2_A_DST_BOTC] = T.DstC[1];
    A[VP_IEP2_A_DST_MD] = T.Md;
    A[VP_IEP2_A_DST_MV] = T.Mv;
    if (VpIep2Table((Ic->Mode == REF_IEP2_I1O1T) ? VP_IEP2_MODE_I1O1T : VP_IEP2_MODE_BYPASS, Ic->W, Ic->H, A, P) == 0) {
      Fail(Ic->Name, "VpIep2Table refused %ux%u", (unsigned)Ic->W, (unsigned)Ic->H);
      return;
    }
    Bad = 0u;
    for (I = 0u; I < VP_IEP2_REG_COUNT; I++) {
      if (P[I] != Table[I]) {
        Fail(Ic->Name, "probe VpIep2Table reg 0x%03X = 0x%08X, vendor 0x%08X", (unsigned)k_vpIep2Regs[I],
             (unsigned)P[I], (unsigned)Table[I]);
        Bad++;
      }
    }
    if (Bad == 0u) {
      Ok(Ic->Name, "probe VpIep2Table equals the vendor table in all %u registers", (unsigned)VP_IEP2_REG_COUNT);
    }
  }
}

// ---- IOMMU 第 2 版 -------------------------------------------------------------------------------------------------
static void
CheckMmu (void)
{
  static const char *const CM = "mmu";
  // 物理地址：4 GiB 内外、40 位上沿、开发板实测的四个目录地址（DTE_ADDR 写值 0x4BF1D401、0x08E67101、
  //   RGA3 核 0 的 0xF85A4401、IEP2 的 0xF85A6401 对应的物理地址）
  static const uint64_t Pas[] = {
    0x0ull, 0x1000ull, 0xFFFFF000ull, 0x100000000ull, 0x44BF1D000ull, 0x108E67000ull, 0x4F85A4000ull,
    0x4F85A6000ull, 0x8000001000ull, 0xFFFFFFF000ull, 0x123456789000ull & 0xFFFFFFF000ull,
  };
  static const struct { uint64_t Pa; uint32_t Written; uint32_t Read; } Board[] = {
    { 0x44BF1D000ull, 0x4BF1D401u, 0x4BF1D400u },
    { 0x108E67000ull, 0x08E67101u, 0x08E67100u },
    { 0x4F85A4000ull, 0xF85A4401u, 0xF85A4400u },
    { 0x4F85A6000ull, 0xF85A6401u, 0xF85A6400u },
  };
  static const uint32_t Iovas[] = {
    0x00000000u, 0x00001000u, 0x003FF000u, 0x00400000u, 0x10200000u, 0x10200FFCu, 0x7FFFFFFFu, 0xFFDFF000u,
    0xFFE00000u, 0xFFFFFFFFu,
  };
  REF_IOMMU_CONSTS C;
  uint32_t         I;
  uint32_t         Bad = 0u;

  RefIommuConsts(&C);
  Same(CM, "DTE_ADDR offset", "driver", RKG_VID_MMU_DTE_ADDR, "RK_MMU_DTE_ADDR", C.DteAddr);
  Same(CM, "STATUS offset", "driver", RKG_VID_MMU_STATUS, "RK_MMU_STATUS", C.Status);
  Same(CM, "COMMAND offset", "driver", RKG_VID_MMU_COMMAND, "RK_MMU_COMMAND", C.Command);
  Same(CM, "PAGE_FAULT_ADDR offset", "driver", RKG_VID_MMU_PAGE_FAULT, "RK_MMU_PAGE_FAULT_ADDR", C.PageFaultAddr);
  Same(CM, "INT_RAWSTAT offset", "driver", RKG_VID_MMU_INT_RAWSTAT, "RK_MMU_INT_RAWSTAT", C.IntRawstat);
  Same(CM, "INT_CLEAR offset", "driver", RKG_VID_MMU_INT_CLEAR, "RK_MMU_INT_CLEAR", C.IntClear);
  Same(CM, "INT_MASK offset", "driver", RKG_VID_MMU_INT_MASK, "RK_MMU_INT_MASK", C.IntMask);
  Same(CM, "INT_STATUS offset", "driver", RKG_VID_MMU_INT_STATUS, "RK_MMU_INT_STATUS", C.IntStatus);
  Same(CM, "AUTO_GATING offset", "driver", RKG_VID_MMU_AUTO_GATING, "RK_MMU_AUTO_GATING", C.AutoGating);
  Same(CM, "command ENABLE_PAGING", "driver", RKG_VID_MMU_CMD_ON, "RK_MMU_CMD_ENABLE_PAGING", C.CmdEnablePaging);
  Same(CM, "command DISABLE_PAGING", "driver", RKG_VID_MMU_CMD_OFF, "RK_MMU_CMD_DISABLE_PAGING", C.CmdDisablePaging);
  Same(CM, "command ENABLE_STALL", "driver", RKG_VID_MMU_CMD_STALL, "RK_MMU_CMD_ENABLE_STALL", C.CmdEnableStall);
  Same(CM, "command DISABLE_STALL", "driver", RKG_VID_MMU_CMD_UNSTALL, "RK_MMU_CMD_DISABLE_STALL", C.CmdDisableStall);
  Same(CM, "command ZAP_CACHE", "driver", RKG_VID_MMU_CMD_ZAP, "RK_MMU_CMD_ZAP_CACHE", C.CmdZapCache);
  Same(CM, "command PAGE_FAULT_DONE", "driver", RKG_VID_MMU_CMD_FLT_DONE, "RK_MMU_CMD_PAGE_FAULT_DONE",
       C.CmdPageFaultDone);
  Same(CM, "command FORCE_RESET", "driver", RKG_VID_MMU_CMD_FORCE_RST, "RK_MMU_CMD_FORCE_RESET", C.CmdForceReset);
  Same(CM, "interrupt PAGE_FAULT", "driver", RKG_VID_MMU_INT_PAGE, "RK_MMU_IRQ_PAGE_FAULT", C.IrqPageFault);
  Same(CM, "interrupt BUS_ERROR", "driver", RKG_VID_MMU_INT_BUS, "RK_MMU_IRQ_BUS_ERROR", C.IrqBusError);
  Same(CM, "DTE_ADDR read-back mask", "driver RKG_VID_MMU_DTE_RD_MASK", RKG_VID_MMU_DTE_RD_MASK,
       "(u32)RK_DTE_PT_ADDRESS_MASK_V2", C.DteAddrMaskV2);
  Same(CM, "force-reset DTE_ADDR value", "driver RKG_VID_MMU_FR_DUMMY", RKG_VID_MMU_FR_DUMMY,
       "(u32)rk_dte_pt_address_v2(DTE_ADDR_DUMMY)", C.DummyWritten);
  Same(CM, "entry valid bit", "driver", RKG_VID_MMU_ENT_VALID, "RK_PTE_PAGE_VALID", C.PteValid);
  Same(CM, "entry read bit", "driver", RKG_VID_MMU_ENT_READ, "RK_PTE_PAGE_READABLE", C.PteReadable);
  Same(CM, "entry write bit", "driver", RKG_VID_MMU_ENT_WRITE, "RK_PTE_PAGE_WRITABLE", C.PteWritable);

  // 编码与反解：驱动的页表项（有效、可读、可写）、目录项（有效）与 RkgVidMmuEntPa 对照厂商的三个函数
  for (I = 0u; I < sizeof(Pas) / sizeof(Pas[0]); I++) {
    uint32_t Pte = RkgVidMmuEnt(Pas[I], RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE);
    uint32_t Dte = RkgVidMmuEnt(Pas[I], RKG_VID_MMU_ENT_VALID);

    if (Pte != RefRkMkPteV2(Pas[I], 1u, 1u) || Dte != RefRkMkDteV2(Pas[I]) ||
        RkgVidMmuEntPa(Dte) != RefRkDtePtAddressV2(Dte) || RkgVidMmuEntPa(Pte) != RefRkDtePtAddressV2(Pte) ||
        RkgVidMmuEntPa(Pte) != Pas[I]) {
      Fail(CM, "pa 0x%llX: driver pte 0x%08X dte 0x%08X, vendor pte 0x%08X dte 0x%08X, decoded 0x%llX/0x%llX",
           (unsigned long long)Pas[I], (unsigned)Pte, (unsigned)Dte, (unsigned)RefRkMkPteV2(Pas[I], 1u, 1u),
           (unsigned)RefRkMkDteV2(Pas[I]), (unsigned long long)RkgVidMmuEntPa(Pte),
           (unsigned long long)RefRkDtePtAddressV2(Pte));
      Bad++;
    }
  }
  if (Bad == 0u) {
    Ok(CM, "%u physical addresses: driver RkgVidMmuEnt/RkgVidMmuEntPa equal rk_mk_pte_v2(R|W), rk_mk_dte_v2 and "
       "rk_dte_pt_address_v2", (unsigned)(sizeof(Pas) / sizeof(Pas[0])));
  }
  // 开发板实测的写值与读回
  for (I = 0u; I < sizeof(Board) / sizeof(Board[0]); I++) {
    Same(CM, "board DTE_ADDR write value", "driver RkgVidMmuEnt(pa, VALID)", RkgVidMmuEnt(Board[I].Pa,
         RKG_VID_MMU_ENT_VALID), "board", Board[I].Written);
    Same(CM, "board DTE_ADDR write value", "vendor rk_mk_dte_v2", RefRkMkDteV2(Board[I].Pa), "board", Board[I].Written);
    Same(CM, "board DTE_ADDR read-back", "written & RK_DTE_PT_ADDRESS_MASK_V2", Board[I].Written & C.DteAddrMaskV2,
         "board", Board[I].Read);
    Same(CM, "board DTE_ADDR read-back accepted", "driver RkgVidMmuDteSame", RkgVidMmuDteSame(Board[I].Written,
         Board[I].Read), "expected", 1u);
  }
  // IOVA 的两级下标
  Bad = 0u;
  for (I = 0u; I < sizeof(Iovas) / sizeof(Iovas[0]); I++) {
    RKG_VID_SHAD_SLOT S = RkgVidShadSlot(Iovas[I]);

    if (S.Ok != 1u || S.Dir != RefRkIovaDteIndex(Iovas[I]) || S.Pte != RefRkIovaPteIndex(Iovas[I])) {
      Fail(CM, "iova 0x%08X: driver slot %u/%u ok %u, vendor %u/%u", (unsigned)Iovas[I], (unsigned)S.Dir,
           (unsigned)S.Pte, (unsigned)S.Ok, (unsigned)RefRkIovaDteIndex(Iovas[I]),
           (unsigned)RefRkIovaPteIndex(Iovas[I]));
      Bad++;
    }
  }
  if (Bad == 0u) {
    Ok(CM, "%u IOVAs: driver RkgVidShadSlot equals rk_iova_dte_index/rk_iova_pte_index",
       (unsigned)(sizeof(Iovas) / sizeof(Iovas[0])));
  }
}

int
main (int Argc, char **Argv)
{
  int I;

  for (I = 1; I < Argc; I++) {
    if (strcmp(Argv[I], "--known-diff") == 0) {
      g_knownDiff = 1;
    } else if (strcmp(Argv[I], "--findings") == 0 && I + 1 < Argc) {
      g_findingsPath = Argv[++I];
    } else {
      printf("usage: rga3_oracle [--known-diff --findings <file>]\n");
      return 2;
    }
  }
  // 已知差异用例的逐项结果只写进 --findings 的文件：两个参数缺一个时没有地方写或没有内容可写，按用法错误退出
  if (g_knownDiff != (g_findingsPath != NULL)) {
    printf("usage: rga3_oracle [--known-diff --findings <file>]: --known-diff and --findings go together\n");
    return 2;
  }
  if (g_findingsPath != NULL) {
    g_findings = fopen(g_findingsPath, "w");
    if (g_findings == NULL) {
      printf("FAIL args: cannot open findings file %s\n", g_findingsPath);
      return 2;
    }
  }

  CheckRga3Consts();
  for (I = 0; I < (int)(sizeof(k_rga3Cases) / sizeof(k_rga3Cases[0])); I++) {
    if (KnownBegin(k_rga3Cases[I].Name, k_rga3Cases[I].Known)) {
      RunRga3Case(&k_rga3Cases[I]);
      KnownEnd();
    }
  }
  CheckIep2Consts();
  for (I = 0; I < (int)(sizeof(k_iep2Cases) / sizeof(k_iep2Cases[0])); I++) {
    if (KnownBegin(k_iep2Cases[I].Name, k_iep2Cases[I].Known)) {
      RunIep2Case(&k_iep2Cases[I]);
      KnownEnd();
    }
  }
  CheckMmu();

  if (g_findings != NULL) {
    fclose(g_findings);
    printf("known-diff: %u case(s) compared, details in %s\n", (unsigned)g_knownRun, g_findingsPath);
  }
  printf("RESULT: %s (%u ok, %u FAIL, %u SKIP)\n", (g_fail == 0u) ? "PASS" : "FAIL", (unsigned)g_ok, (unsigned)g_fail,
         (unsigned)g_skip);
  return (g_fail == 0u) ? 0 : 1;
}

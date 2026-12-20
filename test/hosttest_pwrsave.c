// hosttest_pwrsave.c：断电前挂起全部在槽组时预留区挂起门的主机自测。
// 文档：KMD-HIB-GSUSP-SLOT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 被测的纯函数与内核用同一份：
// - driver/resvlink.h 的 RkgResvGroupDecide（判定）：原因 RKG_RG_CAUSE_PWRSUSP 只看预留区可不可达。group.c 的
//   RkgGroupSuspendGate 取链接位后调它，换出与断电前挂起共用。
// - driver/pwrsave_calc.c 的 RkgPsSlotRequestResv 与 RkgPsPlan（分流）：可达 → SUSPEND；不可达 → TERMINATE，确认后记
//   "预留区不可达"，按终止的组收尾，恢复后不 RESUME。
//
// 单测组（组名用文档号加微模块码）：
// - KMD-HIB-GSUSP-SLOT gate：判定。开发板实测的输入取进程退出时脱链那一刻的现场：vm 22（进程
//   FFFFC50F1F154600，pid 0x1F40，AS6）有 6 个空闲组在槽，组 4132、4127、4126、4129、4128、4131 依次在 CSG 1、3、4、5、
//   6、7（ACTIVE、能运行、WDDM、没有在途作业）。脱链处理先清链接位、再挂起这些组、最后写无效项，所以在清位之后、
//   挂起之前链接位已不全（Mapped = 0），清位之前全置（Mapped = 1）。断电恰在这一刻发生是设想的时刻。
//   有在途作业、系统挂起在等确认、非 WDDM 组、不是 ACTIVE、不能运行这几组输入是设想值。
// - KMD-HIB-GSUSP-SLOT plan：分流。开发板实测的输入有两组：D3 那一刻 2 个能运行的组在 CSG 1、2、全部确认；上面那次
//   脱链时 8 个槽的占用（CSG 0、2 是别的进程的组，其余 6 槽是 vm 22 的组）。CSG 0、2 两个组的状态取 ACTIVE、能运行，
//   是设想值；哪个槽的预留区不可达、ack 到没到、清缓存失败、硬件不可用都是设想值。
//
// 用法：hosttest_pwrsave.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；退出码 = 失败条数。
// 编译（MSVC x64，见 test\run-pwrsave.ps1）：cl /W4 /WX /utf-8 /I ..\driver hosttest_pwrsave.c ..\driver\pwrsave_calc.c
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "resvlink.h"
#include "pwrsave.h"

// ---- 检查与分节小计 -------------------------------------------------------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
static char        gSummary[8][96];
static int         gSecCount;

static void
Check (int Ok, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, Ap);
  printf("\n");
  va_end(Ap);
  if (Ok) {
    gSecPass++;
  } else {
    gSecFail++;
    gFail++;
  }
}

static void
Section (const char *Name)
{
  if (gSecName != NULL && gSecCount < (int)(sizeof(gSummary) / sizeof(gSummary[0]))) {
    snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-32s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

// ---- 开发板实测的现场 -------------------------------------------------------------------------------------------------
// 进程退出、预留区脱链那一刻 vm 22 在槽的 6 个组与它们所在的 CSG 槽（开发板实测，按挂起离槽的先后）
static const uint32_t kUnlinkGroup[6] = { 4132u, 4127u, 4126u, 4129u, 4128u, 4131u };
static const uint32_t kUnlinkCsg[6] = { 1u, 3u, 4u, 5u, 6u, 7u };

// 一个在槽组的事实交给 RkgResvGroupDecide
static RKG_RESV_GROUP_ACT
Gate (uint32_t Cause, uint32_t Active, uint32_t CanRun, uint32_t Wddm, uint32_t InFlight, uint32_t SuspendReq, uint32_t Mapped)
{
  RKG_RESV_GROUP_IN In;

  memset(&In, 0, sizeof(In));
  In.Cause = Cause;
  In.Active = Active;
  In.CanRun = CanRun;
  In.Wddm = Wddm;
  In.InFlight = InFlight;
  In.SuspendReq = SuspendReq;
  In.Mapped = Mapped;
  return RkgResvGroupDecide(&In);
}

// group.c 的 RkgSchedSuspendAllLocked 把挂起门的结果折成 RKG_PS_SLOT_IN.Unlinked 的同一条规则
static uint32_t
UnlinkedOf (RKG_RESV_GROUP_ACT Act)
{
  return (Act == RKG_RG_KEEP_UNMAPPED) ? 1u : 0u;
}

static void
PsSlot (RKG_PS_IN *In, uint32_t Slot, uint32_t State, uint32_t CanRun, uint32_t AckOk, uint32_t Unlinked)
{
  In->Slots[Slot].Present = 1u;
  In->Slots[Slot].State = State;
  In->Slots[Slot].CanRun = CanRun;
  In->Slots[Slot].AckOk = AckOk;
  In->Slots[Slot].Unlinked = Unlinked;
}

static void
PsInit (RKG_PS_IN *In)
{
  memset(In, 0, sizeof(*In));
  In->SlotCount = RKG_PS_SLOTS;
  In->HwOk = 1u;
}

// =====================================================================================================================
// KMD-HIB-GSUSP-SLOT gate：断电前挂起的判定只看预留区可不可达
// =====================================================================================================================
static void
TestGate (void)
{
  uint32_t Suspend = 0u;
  uint32_t Unmapped = 0u;
  uint32_t Slots = 0u;
  uint32_t i;

  Section("KMD-HIB-GSUSP-SLOT gate");

  for (i = 0; i < 6u; i++) {
    Slots |= 1u << kUnlinkCsg[i];
    if (Gate(RKG_RG_CAUSE_PWRSUSP, 1u, 1u, 1u, 0u, 0u, 1u) == RKG_RG_SUSPEND) {
      Suspend++;
    }
    if (Gate(RKG_RG_CAUSE_PWRSUSP, 1u, 1u, 1u, 0u, 0u, 0u) == RKG_RG_KEEP_UNMAPPED) {
      Unmapped++;
    }
  }
  Check(Slots == 0xFAu, "开发板实测：vm 22 的 6 个组（%u 起）在 CSG 1、3、4、5、6、7（掩码 %02x）", kUnlinkGroup[0], Slots);
  Check(Suspend == 6u, "链接位全置时断电（预留区可达）→ 6 个组都 SUSPEND（%u 个）", Suspend);
  Check(Unmapped == 6u, "链接位已清、挂起之前断电（预留区不可达）→ 6 个组都判不可达（%u 个）", Unmapped);

  // 断电前挂起不看在途作业：作业冻在挂起缓冲里，恢复后继续
  Check(Gate(RKG_RG_CAUSE_PWRSUSP, 1u, 1u, 1u, 3u, 0u, 1u) == RKG_RG_SUSPEND, "有在途作业（3 个）、预留区可达 → SUSPEND");
  Check(Gate(RKG_RG_CAUSE_PWRSUSP, 1u, 1u, 1u, 3u, 0u, 0u) == RKG_RG_KEEP_UNMAPPED, "有在途作业（3 个）、预留区不可达 → 不可达");
  Check(Gate(RKG_RG_CAUSE_UNLINK, 1u, 1u, 1u, 3u, 0u, 1u) == RKG_RG_KEEP_BUSY,
        "对照：同样的输入按脱链原因判 → 有在途作业留槽（两种原因分开判）");
  // 系统挂起在等确认、非 WDDM 组：断电前挂起照样只看预留区
  Check(Gate(RKG_RG_CAUSE_PWRSUSP, 1u, 1u, 1u, 0u, 1u, 1u) == RKG_RG_SUSPEND, "系统挂起在等确认、预留区可达 → SUSPEND");
  Check(Gate(RKG_RG_CAUSE_PWRSUSP, 1u, 1u, 1u, 0u, 1u, 0u) == RKG_RG_KEEP_UNMAPPED, "系统挂起在等确认、预留区不可达 → 不可达");
  Check(Gate(RKG_RG_CAUSE_PWRSUSP, 1u, 1u, 0u, 0u, 0u, 1u) == RKG_RG_SUSPEND, "非 WDDM 组、预留区可达 → SUSPEND");
  Check(Gate(RKG_RG_CAUSE_PWRSUSP, 1u, 1u, 0u, 0u, 0u, 0u) == RKG_RG_KEEP_UNMAPPED, "非 WDDM 组、预留区不可达 → 不可达");
  // 不是 ACTIVE、不能运行：挂起门不管，由逐槽判定按不能运行发终止或不发
  Check(Gate(RKG_RG_CAUSE_PWRSUSP, 0u, 0u, 1u, 0u, 0u, 0u) == RKG_RG_NONE, "不是 ACTIVE（预留区不可达）→ 挂起门不处理");
  Check(Gate(RKG_RG_CAUSE_PWRSUSP, 1u, 0u, 1u, 0u, 0u, 0u) == RKG_RG_NONE, "不能运行（预留区不可达）→ 挂起门不处理");
  Check(Gate(RKG_RG_CAUSE_PWRSUSP, 1u, 0u, 1u, 0u, 0u, 1u) == RKG_RG_NONE, "不能运行（预留区可达）→ 挂起门不处理");
  // 换出原因的结果不变（输入同活动组用例：空闲、能运行的 WDDM 组）
  Check(Gate(RKG_RG_CAUSE_SWAP, 1u, 1u, 1u, 0u, 0u, 1u) == RKG_RG_SUSPEND &&
        Gate(RKG_RG_CAUSE_SWAP, 1u, 1u, 1u, 0u, 0u, 0u) == RKG_RG_KEEP_UNMAPPED,
        "换出原因：可达 → 允许换出，不可达 → 不挂起（与加断电原因之前相同）");
  // 折成逐槽输入：只有"不可达"置 Unlinked
  Check(UnlinkedOf(RKG_RG_SUSPEND) == 0u && UnlinkedOf(RKG_RG_NONE) == 0u && UnlinkedOf(RKG_RG_KEEP_UNMAPPED) == 1u,
        "挂起门结果折成 Unlinked：SUSPEND 与不处理为 0，不可达为 1");
}

// =====================================================================================================================
// KMD-HIB-GSUSP-SLOT plan：可达 → SUSPEND；不可达 → TERMINATE 并记现场丢失
// =====================================================================================================================
static void
TestPlan (void)
{
  static const uint32_t States[6] = { RKG_PS_GROUP_CREATED, RKG_PS_GROUP_ACTIVE, RKG_PS_GROUP_TERMINATED, RKG_PS_GROUP_DEAD,
                                      RKG_PS_GROUP_SUSPENDED, 7u };
  RKG_PS_IN   In;
  RKG_PS_PLAN P;
  uint32_t    Same = 0u, Total = 0u;
  uint32_t    s, c, p, i;

  Section("KMD-HIB-GSUSP-SLOT plan");

  // 第一次请求：Unlinked = 0 时与 RkgPsSlotRequest 逐项相同（含未定义的状态 7）
  for (p = 0; p < 2u; p++) {
    for (s = 0; s < 6u; s++) {
      for (c = 0; c < 2u; c++) {
        Total++;
        if (RkgPsSlotRequestResv(p, States[s], c, 0u) == RkgPsSlotRequest(p, States[s], c)) {
          Same++;
        }
      }
    }
  }
  Check(Same == Total, "预留区可达时第一次请求不变（%u/%u 种占用）", Same, Total);
  Check(RkgPsSlotRequestResv(1u, RKG_PS_GROUP_ACTIVE, 1u, 1u) == RKG_PS_ACT_TERMINATE, "能运行、预留区不可达 → TERMINATE");
  Check(RkgPsSlotRequestResv(1u, RKG_PS_GROUP_ACTIVE, 0u, 1u) == RKG_PS_ACT_TERMINATE, "不能运行（不可达）→ 仍是 TERMINATE");
  Check(RkgPsSlotRequestResv(1u, RKG_PS_GROUP_SUSPENDED, 0u, 1u) == RKG_PS_ACT_NONE, "已挂起（不可达）→ 不发请求（没有写回）");
  Check(RkgPsSlotRequestResv(0u, RKG_PS_GROUP_ACTIVE, 1u, 1u) == RKG_PS_ACT_NONE, "空槽（不可达）→ 不发请求");

  // 开发板实测：D3 那一刻 2 个能运行的组在 CSG 1、2，全部确认。预留区都可达时结果不变
  PsInit(&In);
  PsSlot(&In, 1u, RKG_PS_GROUP_ACTIVE, 1u, 1u, 0u);
  PsSlot(&In, 2u, RKG_PS_GROUP_ACTIVE, 1u, 1u, 0u);
  Check(RkgPsPlan(&In, &P) == RKG_PS_ALL_SUSPENDED && P.KeepCount == 2u && P.UnlinkedCount == 0u,
        "开发板实测 2 组在槽、预留区可达 → all suspended，保留 2 组，不可达 0");

  // 同一占用，CSG 2 的预留区不可达（设想值）：它改发终止，CSG 1 仍然挂起
  In.Slots[2].Unlinked = 1u;
  Check(RkgPsPlan(&In, &P) == RKG_PS_MIXED, "CSG 2 不可达 → mixed");
  Check(P.Slots[1].Act == RKG_PS_ACT_SUSPEND && P.Slots[1].Res == RKG_PS_SLOT_KEPT, "CSG 1 发 SUSPEND、确认后保留");
  Check(P.Slots[2].Act == RKG_PS_ACT_TERMINATE && P.Slots[2].Res == RKG_PS_SLOT_TERM_UNLINKED,
        "CSG 2 发 TERMINATE、确认后记 terminated (reservation not linked)");
  Check(P.FirstMask == 0x6u && P.EscalateMask == 0u && P.Slots[2].Terminate == 0u, "第一批仍写槽 1、2（0x6），不补发终止");
  Check(P.SuspendCount == 1u && P.KeepCount == 1u && P.TerminateCount == 1u && P.UnlinkedCount == 1u && P.NoAckCount == 0u,
        "发 1 个 SUSPEND，保留 1、终止 1、不可达 1、没 ack 0（调用者返回成功，继续断电）");

  // 开发板实测的 8 槽占用：CSG 0、2 是别的进程的组（可达），CSG 1、3～7 是 vm 22 的组。脱链清位之后断电：
  // vm 22 的 6 个组都改发终止，另外两组照常挂起
  PsInit(&In);
  PsSlot(&In, 0u, RKG_PS_GROUP_ACTIVE, 1u, 1u, 0u);
  PsSlot(&In, 2u, RKG_PS_GROUP_ACTIVE, 1u, 1u, 0u);
  for (i = 0; i < 6u; i++) {
    PsSlot(&In, kUnlinkCsg[i], RKG_PS_GROUP_ACTIVE, 1u, 1u,
           UnlinkedOf(Gate(RKG_RG_CAUSE_PWRSUSP, 1u, 1u, 1u, 0u, 0u, 0u)));
  }
  Check(RkgPsPlan(&In, &P) == RKG_PS_MIXED, "开发板实测的 8 槽占用、vm 22 不可达 → mixed");
  Check(P.FirstMask == 0xFFu && P.SuspendCount == 2u && P.EscalateMask == 0u, "一次写 8 槽（0xff），其中 2 个 SUSPEND");
  Check(P.KeepCount == 2u && P.TerminateCount == 6u && P.UnlinkedCount == 6u && P.NoAckCount == 0u,
        "保留 CSG 0、2 两组，vm 22 的 6 组终止并记不可达");
  for (i = 0, c = 0; i < 6u; i++) {
    c += (P.Slots[kUnlinkCsg[i]].Res == RKG_PS_SLOT_TERM_UNLINKED) ? 1u : 0u;
  }
  Check(c == 6u && P.Slots[0].Res == RKG_PS_SLOT_KEPT && P.Slots[2].Res == RKG_PS_SLOT_KEPT,
        "CSG 1、3、4、5、6、7 都是 terminated (reservation not linked)（%u 个），CSG 0、2 保留", c);

  // 只有 vm 22 的 6 个组在槽、都不可达：没有挂起，不清缓存，全部终止，仍按成功继续断电
  PsInit(&In);
  for (i = 0; i < 6u; i++) {
    PsSlot(&In, kUnlinkCsg[i], RKG_PS_GROUP_ACTIVE, 1u, 1u, 1u);
  }
  Check(RkgPsPlan(&In, &P) == RKG_PS_ALL_TERMINATED && P.SuspendCount == 0u && P.NoAckCount == 0u,
        "6 组都不可达 → all terminated，没有 SUSPEND（不清缓存），没 ack 0");

  // 不可达的组终止没 ack：与其它终止没 ack 相同，调用者退回冷路径
  PsInit(&In);
  PsSlot(&In, 1u, RKG_PS_GROUP_ACTIVE, 1u, 1u, 0u);
  PsSlot(&In, 3u, RKG_PS_GROUP_ACTIVE, 1u, 0u, 1u);
  Check(RkgPsPlan(&In, &P) == RKG_PS_MIXED && P.Slots[3].Res == RKG_PS_SLOT_TERM_NOACK,
        "不可达组的终止没 ack → terminated (terminate not acked)");
  Check(P.NoAckCount == 1u && P.UnlinkedCount == 1u && P.KeepCount == 1u, "NoAckCount 1（调用者退回冷路径），不可达仍计 1");

  // 清缓存失败：刚挂起的组改判终止；不可达的组本来就是终止，去向不变
  PsInit(&In);
  PsSlot(&In, 1u, RKG_PS_GROUP_ACTIVE, 1u, 1u, 0u);
  PsSlot(&In, 2u, RKG_PS_GROUP_ACTIVE, 1u, 1u, 1u);
  In.FlushFailed = 1u;
  Check(RkgPsPlan(&In, &P) == RKG_PS_FLUSH_FAIL, "有一组挂起确认、清缓存失败 → flush failed");
  Check(P.Slots[1].Res == RKG_PS_SLOT_TERM_FLUSH && P.Slots[2].Res == RKG_PS_SLOT_TERM_UNLINKED,
        "CSG 1 改判清缓存失败的终止，CSG 2 仍是预留区不可达的终止");

  // 硬件不可用：一个请求都不发，全部按未 ack 的终止收；预留区不起作用，不计不可达
  PsInit(&In);
  In.HwOk = 0u;
  PsSlot(&In, 1u, RKG_PS_GROUP_ACTIVE, 1u, 1u, 1u);
  PsSlot(&In, 2u, RKG_PS_GROUP_ACTIVE, 1u, 1u, 0u);
  Check(RkgPsPlan(&In, &P) == RKG_PS_ALL_TERMINATED && P.NoAckCount == 2u && P.UnlinkedCount == 0u &&
        P.Slots[1].Res == RKG_PS_SLOT_TERM_NOACK, "硬件不可用 → all terminated，两组按未 ack 收，不可达不计");

  // 预留区不可达对不能运行、已挂起与空槽不起作用
  PsInit(&In);
  PsSlot(&In, 1u, RKG_PS_GROUP_TERMINATED, 0u, 1u, 1u);
  PsSlot(&In, 2u, RKG_PS_GROUP_SUSPENDED, 0u, 0u, 1u);
  In.Slots[3].Unlinked = 1u;                         // 空槽（Present = 0）
  Check(RkgPsPlan(&In, &P) == RKG_PS_MIXED && P.Slots[1].Res == RKG_PS_SLOT_TERM_RUNNING &&
        P.Slots[2].Res == RKG_PS_SLOT_ALREADY && P.Slots[3].Res == RKG_PS_SLOT_EMPTY && P.UnlinkedCount == 0u,
        "已终止 → terminated (cannot run)，已挂起 → 只空出槽，空槽不动，都不计不可达");
}

int
main (void)
{
  TestGate();
  TestPlan();
  Section(NULL);

  printf("\n=== summary\n");
  for (int s = 0; s < gSecCount; s++) {
    printf("  %s\n", gSummary[s]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
  } else {
    printf("RESULT: PASS\n");
  }
  return gFail;
}

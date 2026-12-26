// engreset.c：单引擎复位的执行（1～11 步，ResetEngine 与 ResetHwEngine 共用）、失败行与"没有未完成包"的连续计数；
//   判定在 engreset_calc.c。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-RCV-ENG、KMD-HWS-SUSP
//
// 原在 ddi.c，原型在 render.h 第 4 节。调用方：ddi.c 的 RkgDxgkResetEngine（视频节点先在那里分给
// RkgErResetVideoNode，到这里的是节点 0）与 hwq.c 的 RkgDxgkResetHwEngine（恒为节点 0）；连续计数的清零由 ddi.c 的
// RestartFromTimeout 与 hwq.c 的 SubmitCommandToHwQueue 调 RkgErNothingStreakReset。
// 层次：本文件属 L2 核心服务，只调 core_state.c、engine.c、engreset_calc.c、etw.c、group.c、iface.c、jtdiag.c、submit.c
// 与头文件里的内联函数；不调 L4 的 ddi.c、escape.c、device.c、qai.c（视频节点要查 qai.c 的节点表，所以分派留在 ddi.c）。
#include "wddmif.h"
#include "engreset.h"         // 单引擎复位的纯判定（RkgErPlan、快照上限、LastAbortedFenceId）
#include "etw.h"              // RkgEtwResetEngine：单引擎复位的事件
#include "reset.h"            // GpuIfacePing：第 4 步 PING 固件（实体在 iface.c）
/* 一次性探针（定因后删）：系统 TDR 到达时的逐队列进展快照，规则见 jtdiag.h。 */
#include "jtdiag.h"

/* 单引擎复位。开关 Parameters\EngineReset 为 0（或没有引擎）时只记一行日志、返回 STATUS_UNSUCCESSFUL。
   开关开时按 docs/kmd/recovery/engine-reset/design.md 第 2 节的 1～11 步做：
   不拿 CtlLock、不置 RESETTING、不跨 DDI 持锁；锁序 HwGate 独占 → SchedLock → RetireLock。
   判定用 RkgErPlan（快照数组有界，超了返回失败），受害组用本文件的助手，清表用 RkgRetireEngineReset。 */
#define RKG_ER_ENTRY_CAP     64u     // 退役表项 + 保留项的容量（系统给节点最多排 14 个包，64 留足余量）
#define RKG_ER_LIVE_CAP      128u    // Eng->WddmGroups 在册组编号的容量
#define RKG_ER_FAIL_SNAPSHOT 8u      // 本文件的条件：快照超过容量
#define RKG_ER_FAIL_ACK      9u      // 本文件的条件：受害组 TERMINATE 不 ack（group.c 已置判死）
#define RKG_ER_FAIL_HW       10u     // 本文件的条件：HwGate 之后硬件不可用
#define RKG_ER_FAIL_PING     11u     // 本文件的条件：PING 100 ms 不应答
#define RKG_ER_FAIL_KINDS    12u
// 本文件的条件接在 engreset.h 的 RKG_ER_RESULT 之后，两者共用 RkgErFailSeen 的下标，不能重号
C_ASSERT(RKG_ER_FAIL_SNAPSHOT == RKG_ER_FAIL_TOO_MANY + 1u);

static LONG RkgErFailSeen[RKG_ER_FAIL_KINDS];    // 每种失败是否已写过 'W'；之后只计数
static LONG RkgErFailTimes[RKG_ER_FAIL_KINDS];

// 失败的逐条日志。同一条件只写第一次，之后写 'D' 并带次数；条件与取值一起写，便于上板对账。
static VOID
RkgErFailLog (ULONG Node, ULONG Engine, ULONG Cond, PCSTR Fmt, ...)
{
    CHAR    Why[192];
    va_list Args;
    LONG    Nth;

    va_start(Args, Fmt);
    (VOID)RtlStringCchVPrintfA(Why, RTL_NUMBER_OF(Why), Fmt, Args);
    va_end(Args);
    if (Cond < RKG_ER_FAIL_KINDS && InterlockedCompareExchange(&RkgErFailSeen[Cond], 1, 0) == 0) {
        GpuLog('W', "tdr: ResetEngine node %u engine %u -> STATUS_UNSUCCESSFUL (%s): escalate to adapter reset", Node, Engine, Why);
        return;
    }
    if (Cond < RKG_ER_FAIL_KINDS) {
        Nth = InterlockedIncrement(&RkgErFailTimes[Cond]) + 1;
        GpuLog('D', "tdr: ResetEngine node %u engine %u -> STATUS_UNSUCCESSFUL (%s): same condition, occurrence #%ld", Node, Engine, Why,
               Nth);
        return;
    }
    GpuLog('W', "tdr: ResetEngine node %u engine %u -> STATUS_UNSUCCESSFUL (%s): escalate to adapter reset", Node, Engine, Why);
}

// 与 RkgErPlan 同一口径数受害组：在册、有渲染项、同组只算一次。RkgErPlan 遇到超容量会把 VictimCount 清 0，
// 失败日志用这里另算的数写出实际值（项数有上限，O(n²) 最多 64×64）。
static ULONG
RkgErCountVictimCandidates (const RKG_ER_INPUT *In)
{
    ULONG i, j, Count = 0;

    for (i = 0; i < In->EntryCount; i++) {
        uint32_t Group = In->Entries[i].Group;
        BOOLEAN  Live = FALSE;
        BOOLEAN  Seen = FALSE;

        if (In->Entries[i].Type != RKG_ER_ENTRY_RENDER || Group == 0) {
            continue;
        }
        for (j = 0; j < In->LiveCount; j++) {
            if (In->LiveGroups[j] == Group) {
                Live = TRUE;
                break;
            }
        }
        if (!Live) {
            continue;
        }
        for (j = 0; j < i; j++) {
            if (In->Entries[j].Type == RKG_ER_ENTRY_RENDER && In->Entries[j].Group == Group) {
                Seen = TRUE;
                break;
            }
        }
        if (!Seen) {
            Count++;
        }
    }
    return Count;
}

/* "没有未完成包"连续答过几次（规则见 engreset.h 的 RKG_ER_NOTHING_STREAK_MAX）。模块级：驱动只管一块 GPU，
   一个引擎一个节点；收到新作业、或这次复位真的终止了组时清 0。 */
static volatile LONG RkgErNothingStreak;

_Use_decl_annotations_
VOID
RkgErNothingStreakReset (VOID)
{
    InterlockedExchange(&RkgErNothingStreak, 0);
}

/* d3dkmddi.h 的 DXGKDDI_RESETENGINE。PASSIVE：系统保证本 DDI 不与 SubmitCommand / PreemptCommand / BuildPagingBuffer 并发。
   1～11 步在本函数，ResetEngine 与硬件调度的 ResetHwEngine 共用同一段（CSG 请求、锁序与
   超时只有一套）。调用方先计数、再核句柄；LastAborted / Vic / VicCount 都可空。
   按 RkgErPlan 结果写日志的两个 switch 不写 default：本函数内 C4062 按错误处理，RKG_ER_RESULT 增删一项而这里漏写分支时
   编译不过。视频节点由 ddi.c 的 RkgDxgkResetEngine 先分走（RkgErResetVideoNode），本函数只做节点 0。 */
#pragma warning(push)
#pragma warning(error: 4062)
_Use_decl_annotations_
NTSTATUS
RkgEngineResetRun (PGPU_DEVICE Dev, ULONG Node, ULONG Engine, PULONG LastAborted, RKG_ER_VICTIM_OUT *Vic,
                   ULONG VicCap, PULONG VicCount)
{
    PRKG_ENGINE  Eng;
    RKG_ER_INPUT In;
    RKG_ER_PLAN  Plan;
    RKG_ER_ENTRY Entries[RKG_ER_ENTRY_CAP];
    ULONG        LiveGroups[RKG_ER_LIVE_CAP];
    PLIST_ENTRY  E;
    ULONG        EntryCount = 0;
    ULONG        HeldEntries = 0;
    ULONG        PagingEntries = 0;
    ULONG        LiveCount = 0;
    ULONG        VictimCandidates = 0;
    ULONG        Done = 0;
    ULONG        HeldPaging;
    ULONG        HwInFlight = 0;                 /* 补进快照的硬件调度未完成组数 */
    ULONG        PendGroups = 0;                 /* 带 PendInvalidate 的驱动已杀主因组数 */
    ULONG        q;
    ULONG64      T0;
    LONG         AckFailSlot = -1;
    KIRQL        Irql;
    BOOLEAN      SnapshotFull = FALSE;
    BOOLEAN      PendCulprit = FALSE;
    BOOLEAN      OtherBad = FALSE;

    if (VicCount != NULL) {
        *VicCount = 0;
    }
    if (Dev == NULL) {
        return STATUS_UNSUCCESSFUL;
    }

    Eng = Dev->Eng;
    /* 开关关（或引擎还没有上下文）：只记一行日志、返回失败。 */
    if (Eng == NULL || Eng->EngineReset == 0) {
        GpuLog('W', "tdr: ResetEngine node %u engine %u -> STATUS_UNSUCCESSFUL (escalate to adapter reset)", Node, Engine);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }
    T0 = GpuNowUs();

    /* 第 2 步：不拿锁先查开关、READY、判死、整卡 TDR。用同一个判定函数，输入只留这四项的取值与两个 fence；距上次
       成功的复位多久不查（单引擎复位不设最小间隔）。快照此时为空，分页与受害组超容两种结果到不了这里，分支按原样写。 */
    RtlZeroMemory(&In, sizeof(In));
    In.Enabled = Eng->EngineReset;
    In.Ready = (Eng->State == RKGPU_ENGINE_READY) ? 1u : 0u;
    In.TdrActive = (Eng->Tdr.Active != 0) ? 1u : 0u;
    In.Faulted = (Eng->Faulted != 0) ? 1u : 0u;
    In.FaultReason = Eng->FaultReason;
    In.Completed = (uint32_t)InterlockedCompareExchange(&Dev->LastCompletedFenceId, 0, 0);
    In.Submitted = (uint32_t)InterlockedCompareExchange(&Dev->LastSubmittedFenceId, 0, 0);
    In.NothingStreak = (uint32_t)InterlockedCompareExchange(&RkgErNothingStreak, 0, 0);
    (VOID)RkgErPlan(&In, &Plan);
    switch ((RKG_ER_RESULT)Plan.Result) {
    case RKG_ER_OK:
    case RKG_ER_OK_NOTHING:
        break;
    case RKG_ER_FAIL_OFF:
        RkgErFailLog(Node, Engine, Plan.Result, "field EngineReset is %u", In.Enabled);
        break;
    case RKG_ER_FAIL_STATE:
        RkgErFailLog(Node, Engine, Plan.Result, "engine state %ld, HwState %s", Eng->State, GpuStateName(Dev->HwState));
        break;
    case RKG_ER_FAIL_FAULTED:
        RkgErFailLog(Node, Engine, Plan.Result, "engine faulted (reason %u)", Plan.FaultReason);
        break;
    case RKG_ER_FAIL_TDR:
        RkgErFailLog(Node, Engine, Plan.Result, "field Tdr.Active is %ld", Eng->Tdr.Active);
        break;
    case RKG_ER_FAIL_PAGING:
        RkgErFailLog(Node, Engine, Plan.Result, "paging outstanding (held or untracked %u)", In.HeldPaging);
        break;
    case RKG_ER_FAIL_TOO_MANY:
        RkgErFailLog(Node, Engine, Plan.Result, "victim groups over capacity (cap %u)", RKG_ER_MAX_VICTIMS);
        break;
    case RKG_ER_FAIL_STUCK:
        RkgErFailLog(Node, Engine, Plan.Result, "nothing outstanding answered %u time(s) in a row with no new submission "
                     "and no group terminated (cap %u); the OS still times this node out, so the work it waits for is not "
                     "in the driver's tables", In.NothingStreak, RKG_ER_NOTHING_STREAK_MAX);
        break;
    }
    if (!RkgErSucceeded(Plan.Result)) {
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }

    /* 第 3 步：HwGate 独占。调度线程的硬件段、绑槽与中途抢占都拿共享，此后都停在门外。 */
    RkgHwGateExclusive(Eng);

    /* 第 4 步：拿锁后再查一次，然后 PING 固件一次（100 ms）。 */
    if (Eng->State != RKGPU_ENGINE_READY) {
        RkgErFailLog(Node, Engine, RKG_ER_FAIL_STATE, "engine state %ld after HwGate, HwState %s", Eng->State,
                     GpuStateName(Dev->HwState));
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }
    if (!RkgSchedHwOk(Eng)) {
        RkgErFailLog(Node, Engine, RKG_ER_FAIL_HW, "hardware not usable after HwGate (HwOn %u, HwState %s, IfaceReady %u)",
                     Dev->HwOn, GpuStateName(Dev->HwState), Dev->Fw.IfaceReady);
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }
    if (Eng->Faulted != 0) {
        RkgErFailLog(Node, Engine, RKG_ER_FAIL_FAULTED, "engine faulted after HwGate (reason %u)", Eng->FaultReason);
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }
    if (Eng->Tdr.Active != 0) {
        RkgErFailLog(Node, Engine, RKG_ER_FAIL_TDR, "field Tdr.Active is %ld after HwGate", Eng->Tdr.Active);
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }
    {
        NTSTATUS Ping = GpuIfacePing(Dev, GPU_TIMEOUT_PING_MS);

        if (!NT_SUCCESS(Ping)) {
            RkgErFailLog(Node, Engine, RKG_ER_FAIL_PING, "firmware PING failed (0x%08x, timeout %u ms)", Ping, GPU_TIMEOUT_PING_MS);
            RkgHwGateRelease(Eng);
            RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
            return STATUS_UNSUCCESSFUL;
        }
    }

    /* 第 5 步：SchedLock → RetireLock 取快照。退役表项在前、各组的保留项在后；在册组编号单列一张表。
       快照越界时宁可返回失败：少终止一个组比多返回一次失败代价大。 */
    RkgLockAcquire(&Eng->SchedLock);
    KeAcquireSpinLock(&Eng->RetireLock, &Irql);
    In.Completed = (uint32_t)InterlockedCompareExchange(&Dev->LastCompletedFenceId, 0, 0);
    In.Submitted = (uint32_t)InterlockedCompareExchange(&Dev->LastSubmittedFenceId, 0, 0);
    HeldPaging = Eng->HeldPagingCount + (Eng->SuspendResetUntrackedPaging ? 1u : 0u);
    for (E = Eng->RetireList.Flink; E != &Eng->RetireList; E = E->Flink) {
        PRKG_FENCE_TRACK T = CONTAINING_RECORD(E, RKG_FENCE_TRACK, Link);

        if (EntryCount == RKG_ER_ENTRY_CAP) {
            SnapshotFull = TRUE;
            break;
        }
        Entries[EntryCount].Fence = T->FenceId;
        Entries[EntryCount].Type = T->PagingPkt ? RKG_ER_ENTRY_PAGING : (T->Paging ? RKG_ER_ENTRY_NULL : RKG_ER_ENTRY_RENDER);
        Entries[EntryCount].Group = T->Paging ? 0u : T->GroupHandle;
        if (Entries[EntryCount].Type == RKG_ER_ENTRY_PAGING) {
            PagingEntries++;
        }
        EntryCount++;
    }
    for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups && !SnapshotFull; E = E->Flink) {
        RKG_GROUP  *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);
        PLIST_ENTRY H;

        if (LiveCount == RKG_ER_LIVE_CAP) {
            SnapshotFull = TRUE;
            break;
        }
        LiveGroups[LiveCount++] = G->Handle;
        /* 入口时已有驱动先杀、带 PendInvalidate 等本次作废的主因组，或其余组里有 Timedout/Fatal/FatalQueues。
           前者且其余组都健康、硬件固件也健康（已过第 4 步 PING）时只作废待作废主因组，正常排队组不连坐。 */
        if (G->State != RKG_GROUP_DEAD) {
            if (G->PendInvalidate != 0) {
                PendCulprit = TRUE;
                PendGroups++;
            } else if (RkgErCulpritMark(G->Timedout ? 1u : 0u, G->Fatal ? 1u : 0u, G->FatalQueues, 0u) != 0) {
                OtherBad = TRUE;
            }
        }
        for (H = G->HeldList.Flink; H != &G->HeldList; H = H->Flink) {
            PRKG_FENCE_TRACK T = CONTAINING_RECORD(H, RKG_FENCE_TRACK, Link);

            if (EntryCount == RKG_ER_ENTRY_CAP) {
                SnapshotFull = TRUE;
                break;
            }
            Entries[EntryCount].Fence = T->FenceId;
            Entries[EntryCount].Type = RKG_ER_ENTRY_RENDER;      // HeldList 只收普通提交；保留的分页包在 Eng->HeldPaging
            Entries[EntryCount].Group = G->Handle;
            EntryCount++;
            HeldEntries++;
        }
        /* 硬件调度下硬件队列的作业不在退役表里，按组把"有未完成作业"补成一项，供受害组判定。
           只有 HwSch = 1 才补：软件调度的未完成作业已经在退役表或保留表里。 */
        if (Eng->HwSchActive != 0) {
            BOOLEAN InFlight = FALSE;

            for (q = 0; q < G->QueueCount; q++) {
                if (G->Queues[q] != NULL && !IsListEmpty(&G->Queues[q]->InFlight)) {
                    InFlight = TRUE;
                    break;
                }
            }
            if (InFlight) {
                if (EntryCount == RKG_ER_ENTRY_CAP) {
                    SnapshotFull = TRUE;
                    break;
                }
                Entries[EntryCount].Fence = 0;                 /* 硬件队列的作业没有 SubmissionFenceId */
                Entries[EntryCount].Type = RKG_ER_ENTRY_RENDER;
                Entries[EntryCount].Group = G->Handle;
                EntryCount++;
                HwInFlight++;
            }
        }
    }
    KeReleaseSpinLock(&Eng->RetireLock, Irql);
    /* 一次性探针（定因后删）：受害组还没被终止，把每条在飞队列的进展年龄、在途 seqno、环的取出/写入点与
       CS 阻塞原因写进内核日志。系统 TDR 比驱动的作业超时早到 20～56 ms（上板读数），submit.c 的 job
       timeout diag 一次都来不及写，卡在哪一片在驱动侧没有任何记录。持 SchedLock 调，只读不写、不发请求。 */
    RkgJtDiagDumpLocked(Eng, "ResetEngine (OS TDR)");
    In.EntryCount = EntryCount;
    In.HwInFlight = HwInFlight;
    In.Entries = Entries;
    In.LiveCount = LiveCount;
    In.LiveGroups = (const uint32_t *)LiveGroups;
    In.HeldPaging = HeldPaging;

    if (SnapshotFull) {
        RkgLockRelease(&Eng->SchedLock);
        RkgErFailLog(Node, Engine, RKG_ER_FAIL_SNAPSHOT,
                     "snapshot over capacity (entries %u + held %u of %u, live groups %u of %u)", EntryCount, HeldEntries,
                     RKG_ER_ENTRY_CAP, LiveCount, RKG_ER_LIVE_CAP);
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }

    (VOID)RkgErPlan(&In, &Plan);
    if (!RkgErSucceeded(Plan.Result)) {
        RkgLockRelease(&Eng->SchedLock);
        VictimCandidates = (Plan.Result == RKG_ER_FAIL_TOO_MANY) ? RkgErCountVictimCandidates(&In) : 0;
        switch ((RKG_ER_RESULT)Plan.Result) {
        case RKG_ER_OK:
        case RKG_ER_OK_NOTHING:
            break;                                   // 返回成功的两种结果不进这个分支；列出是为了让编译器核对漏项
        case RKG_ER_FAIL_OFF:
            RkgErFailLog(Node, Engine, Plan.Result, "field EngineReset is %u with the snapshot held", In.Enabled);
            break;
        case RKG_ER_FAIL_STATE:
            RkgErFailLog(Node, Engine, Plan.Result, "engine state %ld with the snapshot held, HwState %s", Eng->State,
                         GpuStateName(Dev->HwState));
            break;
        case RKG_ER_FAIL_FAULTED:
            RkgErFailLog(Node, Engine, Plan.Result, "engine faulted with the snapshot held (reason %u)", Plan.FaultReason);
            break;
        case RKG_ER_FAIL_TDR:
            RkgErFailLog(Node, Engine, Plan.Result, "field Tdr.Active is %ld with the snapshot held", Eng->Tdr.Active);
            break;
        case RKG_ER_FAIL_PAGING:
            RkgErFailLog(Node, Engine, Plan.Result,
                         "paging outstanding with the snapshot held (retire table %u paging entr%s, held or untracked %u)",
                         PagingEntries, (PagingEntries == 1) ? "y" : "ies", HeldPaging);
            break;
        case RKG_ER_FAIL_TOO_MANY:
            RkgErFailLog(Node, Engine, Plan.Result,
                         "victim groups over capacity (distinct live groups with render entries %u, cap %u; field VictimCount "
                         "cleared to 0)", VictimCandidates, RKG_ER_MAX_VICTIMS);
            break;
        case RKG_ER_FAIL_STUCK:
            RkgErFailLog(Node, Engine, Plan.Result, "nothing outstanding answered %u time(s) in a row with the snapshot held "
                         "and no group to terminate (cap %u)", In.NothingStreak, RKG_ER_NOTHING_STREAK_MAX);
            break;
        }
        RkgHwGateRelease(Eng);
        RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
        return STATUS_UNSUCCESSFUL;
    }

    /* ResetHwEngine 入口时已有带 PendInvalidate 的驱动已杀主因组，其余非待作废组都没有 Timedout/Fatal/
       FatalQueues，且硬件/固件健康（第 4 步已核 READY、HwOn、未判死、非 TDR、PING 通过；本段只在非自行复位分支）：
       正常排队组不送入终止与作废，只把 PendInvalidate 主因组留给 hwq.c 补齐作废，完成 GPU_ENGINE_TIMEOUT 闭环。
       复位核心照常返回成功、清退役表；VictimCount 清 0 让第 6 步不动任何组。 */
    if (Plan.Result == RKG_ER_OK && Vic != NULL &&
        RkgErPendOnly(PendCulprit ? 1u : 0u, OtherBad ? 1u : 0u, 1u) != 0) {
        GpuLog('W', "tdr: ResetEngine node %u: %lu PendInvalidate culprit group(s) killed earlier by the driver, firmware healthy "
               "and every other group healthy: %u normal in-flight victim(s) are kept running, only the killed group(s) are "
               "invalidated as culprits (collateral 0)", Node, PendGroups, Plan.VictimCount);
        Plan.VictimCount = 0;
    }

    /* 第 6 步或第 8 步：没有未完成包就不访问组；否则终止受害组（group.c 逐组打 W 行）。 */
    if (Plan.Result == RKG_ER_OK) {
        Done = RkgSchedTerminateVictimsLocked(Eng, (const ULONG *)Plan.Victims, Plan.VictimCount, &AckFailSlot, Vic, VicCap);
        if (AckFailSlot >= 0) {
            RkgLockRelease(&Eng->SchedLock);
            RkgErFailLog(Node, Engine, RKG_ER_FAIL_ACK,
                         "CSG %ld TERMINATE not acknowledged (field Ack, timeout 100 ms); engine faulted (reason %u)", AckFailSlot,
                         Eng->FaultReason);
            RkgHwGateRelease(Eng);
            RkgEtwResetEngine(Node, STATUS_UNSUCCESSFUL);
            return STATUS_UNSUCCESSFUL;
        }
    }

    /* 第 9 步：RetireLock 下清表、把最后完成置为最后提交、撤抢占并让代数加一。它自己取放 RetireLock。 */
    if (Plan.Result == RKG_ER_OK) {
        RkgRetireEngineReset(Dev, Plan.LastAborted);
    }

    /* 第 10 步：记原因 9、计数；放 SchedLock、放 HwGate，再唤醒调度线程。 */
    Eng->LastResetReason = RKGPU_RESET_ENGINE;
    if (RkgErCountsReset(Plan.Result, Done)) {
        /* 计数只算"成功并终止了受害组"的复位：走 OK_NOTHING 的第二次复位返回成功但不加，
           收了 0 组的复位同样不加（Done == 0）。 */
        InterlockedIncrement64(&Eng->EngineResetCount);
    }
    RkgLockRelease(&Eng->SchedLock);
    if (LastAborted != NULL) {
        *LastAborted = Plan.LastAborted;
    }
    if (VicCount != NULL) {
        *VicCount = Done;
    }

    /* 返回成功之前把快照的最后完成、最后提交写进日志，供 0x119 对账；计数写明不加的两种情形。 */
    GpuLog('I', "tdr: ResetEngine node %u: fences last completed %u, last submitted %u, last aborted %u, engine reset count %lld%s",
           Node, Plan.Completed, Plan.Submitted, Plan.LastAborted, Eng->EngineResetCount,
           (Plan.Result == RKG_ER_OK_NOTHING) ? " (unchanged, nothing outstanding)" :
           ((Done == 0) ? " (unchanged, no group terminated)" : ""));
    if (Plan.Result == RKG_ER_OK_NOTHING) {
        GpuLog('W', "tdr: ResetEngine node %u: nothing outstanding (fence %u): last aborted = last completed, no group touched", Node,
               Plan.LastAborted);
    } else {
        GpuLog('W', "tdr: ResetEngine node %u: done in %llu us: %lu group(s) terminated, last aborted fence %u (completed %u), "
               "firmware kept running", Node, GpuNowUs() - T0, Done, Plan.LastAborted, Plan.Completed);
    }
    /* 连续计数：这一笔答"没有未完成包"就加一，终止了组或答了别的就清 0。新提交到来时由提交类 DDI 清 0
       （RkgErNothingStreakReset）。只在这里加一次：上面的早查与这里的判定是同一次 DDI 调用。 */
    if (Plan.Result == RKG_ER_OK_NOTHING) {
        (VOID)InterlockedIncrement(&RkgErNothingStreak);
    } else {
        InterlockedExchange(&RkgErNothingStreak, 0);
    }
    RkgHwGateRelease(Eng);
    RkgEngineWake(Eng, RKG_WAKE_SUBMIT);
    RkgEtwResetEngine(Node, STATUS_SUCCESS);
    return STATUS_SUCCESS;
}
#pragma warning(pop)

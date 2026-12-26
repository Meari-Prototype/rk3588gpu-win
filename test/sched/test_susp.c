// test_susp.c：hosttest_sched 的用例之一，覆盖挂起与写环——预留区可达挂起门、系统挂起推迟、写环前的环空间与
//   作业起点（含与旧判定的逐值对照）、抢占应答、页错误上报计划、挂起请求记录、tiler OOM 的暂缓与丢弃、挂起
//   请求的推进、包中途恢复后挂起不确认、64 KiB 环跨进第二页。挂起请求推进的单槽模型 SUSP_SIM 在
//   hosttest_sched.h，它的 SimInit、SimRequest、SimRound 定义在本文件，test_jobtimeout.c 也用。
// 各节的总说明见 test/hosttest_sched.c 开头。本文件单独编译，同 test/hosttest_sched.c、其余 test/sched/test_*.c 与
//   driver 下的 5 份源文件链接成 hosttest_sched.exe（test/run-sched.ps1）；节的先后由 hosttest_sched.c 的 main
//   决定。跨文件共用的类型与各节入口在 hosttest_sched.h 声明；只在本文件用到的辅助保持 static。
// 文档：KMD-SCH-SLOT-EVICT、KMD-HWS-SUSP-CTX、KMD-HWS-SUB-STAGE、KMD-SCH-RING-PUSH、KMD-SCH-PRMT、KMD-RCV-PF、KMD-RCV-DET
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 开发板实测的输入（原 test/hosttest_sched.c 文件头的对应段落）：
// - 页错误上报（TestPageFaultPlan）：退役表 1874707 已报出、1874774 肇事、1874775 在飞；0x119 子类型 1 现场 Arg2 1874774、
//   Arg3 1874775。重提交的新号与扫描的取值是设想值。
// - 组 5835 在 CSG 2 上的抢占挂起在等确认、没有系统挂起（TestSuspAckPending）。
// - 挂起确认时长 41226、80995、105883、111489、147442、255245 us（TestSuspAckPending、TestSuspRounds）；挂起请求推进的
//   发出时刻、其余时长与事件位是设想值。
// - 包中途挂起 1926 us 确认、RESUME 443 us 确认、51 ms 后再挂起 907628 us 不确认，现场 MMU_INT_RAWSTAT 00ff0000、PMU 0x118
//   00000cae、显示 IOMMU 两组 STATUS 00000321 / 00000119（TestSuspStuckAfterMidResume；忙位图与对照现场是设想值）。
// - 28 次空闲换出涉及组 4115～4122 与 CSG 2～7，发生时预留区均可达。
// - 进程退出时 vm 22 的组 4132、4127、4126、4129、4128、4131 分别在 CSG 1、3、4、5、6、7；均为 ACTIVE、能运行、
//   WDDM、未完成作业 0、没有挂起请求，脱链处理时尚可写回预留区。
// - SUSPEND 写回的 tiler 堆上下文地址有 0x211000、0x211080、0x2110c0，堆上下文池为 128 项、每项 64 B。
//   预留区不可达时的门控输入设想同一写回即将发生；不模拟固件写回。
// - 硬件队列的环长 4096 字节（建队列行 `ring 4096`），每个作业 128 字节（推入行 `ring [f80, 1000)`）。8 个上下文
//   各提交 32 个作业时，第 32 个作业写到 [0xF80, 0x1000)，该 CS 此前一个作业都没有执行（进度栅栏 0、计数器 0），
//   即取出点 0；随后报 CS_FATAL 0x40。另有两种现场：已完成 1 个作业时第 33 个作业写到 [0x1000, 0x1080)，已完成
//   5 个作业时第 37 个作业写到 [0x1200, 0x1280)，两次都随即报同一异常。逐个敲门铃时插入点 0xF80、取出点 0 不报异常。
// - 环未写满（插入点 − 取出点小于环长）也会出错：内核日志 stays queued 行的插入点与取出点（TestRingJobStart 的三张表）。
//   取出点落在作业中间（0x8、0x28、0x30、0x48、0x88、0xA8 等），插入点 − 取出点所在作业的起点 = 0x1000 的 11 行之后
//   该组都报 CS_FATAL 0x40，只有一行（组 4183，插入点 0x1000、取出点 0x48）没有出错；这个差值为 0xF80 的 7 行之后都
//   没有出错。另有组 4125、4126 写了 [0xF80, 0x1000) 后出错、计数器为 0，取出点在第 1 个作业中间。
// - 64 KiB 环第一次跨进第二页（TestRingSecondPage）：glbench fill 计算子队列 CS 2 的 seqno 32～35，环位置 [0xF80, 0x1180)，
//   四条流 0x1E4080000+544、0x1E4060000+2416、0x1E4010000+544、0x1E3FF0000+2416，同步对象 0x202020；取出点 0xF80、0x1080
//   是按"上一次提交的作业都已完成"推算的设想值（日志里没有推入时的取出点）。
// - tiler OOM 回复前后的挂起暂缓（TestOomHold）：堆到上限（2 of 2 与 8 of 8 chunks，vt_start 28、vt_end 27、frag_end 27）时
//   回 0 块；回复之后 116、379 µs 发出的挂起恢复后再无进展，1035、2476 µs 的仍然继续；同一批相邻两次 TILER_OOM 最长相隔
//   12 ms；挂起确认最长 255245 µs。回复之后 200 µs 挂起一次时暂缓的放行读数：第一次 1233 µs 后"TILER_OOM pending 0，
//   job progress 1，doorbell pending 0"，其后 1099～4088 µs 后"TILER_OOM pending 1，job progress 0，doorbell pending 1"。
//   门铃没确认、回了新块、没回复过三种现场没有开发板读数，用设想值。
// 系统挂起推迟的 Active、Mapped、Resumed 八种组合是设想值，用于固定四行规则与优先级。环空间的设想值：取出点停在
// 作业边界（128 × 已完成数，开发板只给出已完成数）或作业中途（SYNC_ADD64 之后的 0x58、作业末尾的 0x78）、跨环尾的
// 插入点、64 KiB 环、不合格的环长、偏移与对齐，以及插入点 0～0x3000、取出点按 8 字节步进的逐值扫描。
#include "hosttest_sched.h"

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

void
TestSuspendGate (void)
{
  static const uint32_t Causes[3] = { RKG_RG_CAUSE_SWAP, RKG_RG_CAUSE_PREEMPT, RKG_RG_CAUSE_OSSUSP };
  static const char    *Names[3] = { "swap", "preempt", "os suspend" };
  static const uint32_t Out[28] = { 4115u, 4119u, 4122u, 4120u, 4118u, 4116u, 4121u, 4117u, 4115u, 4119u, 4122u, 4120u, 4118u, 4116u,
                                    4121u, 4115u, 4122u, 4117u, 4120u, 4119u, 4118u, 4121u, 4116u, 4122u, 4115u, 4117u, 4120u, 4119u };
  static const uint32_t Csg[28] = { 5u, 2u, 4u, 7u, 6u, 3u, 5u, 2u, 7u, 4u, 6u, 3u, 5u, 2u, 4u, 6u, 3u, 7u, 5u, 2u, 4u, 3u, 6u, 7u,
                                    5u, 4u, 2u, 3u };
  static const uint32_t UnlinkGroup[6] = { 4132u, 4127u, 4126u, 4129u, 4128u, 4131u };
  static const uint32_t UnlinkCsg[6] = { 1u, 3u, 4u, 5u, 6u, 7u };
  uint32_t Groups = 0u, Slots = 0u, Linked = 0u, Unlinked = 0u;
  uint32_t Suspended = 0u, Busy = 0u, Other = 0u;
  uint32_t i;

  Section("KMD-SCH-SLOT-EVICT suspend gate");
  for (i = 0u; i < 3u; i++) {
    Check(Gate(Causes[i], 1u, 1u, 1u, 0u, 0u, 1u) == RKG_RG_SUSPEND, "%s：预留区可达 → 允许 SUSPEND", Names[i]);
    Check(Gate(Causes[i], 1u, 1u, 1u, 0u, 0u, 0u) == RKG_RG_KEEP_UNMAPPED,
          "%s：预留区不可达 → 禁止 SUSPEND（设想在堆上下文写回前命中门）", Names[i]);
  }

  // 与 H20d 相同的开发板输入：组号、槽号、顺序与可达状态均不变。
  for (i = 0u; i < 28u; i++) {
    Groups |= 1u << (Out[i] - 4115u);
    Slots |= 1u << Csg[i];
    if (Gate(RKG_RG_CAUSE_SWAP, 1u, 1u, 1u, 0u, 0u, 1u) == RKG_RG_SUSPEND) {
      Linked++;
    }
    if (Gate(RKG_RG_CAUSE_SWAP, 1u, 1u, 1u, 0u, 0u, 0u) == RKG_RG_KEEP_UNMAPPED) {
      Unlinked++;
    }
  }
  Check(Groups == 0xFFu && Slots == 0xFCu, "开发板实测：28 次换出覆盖 8 个组（掩码 %02x）与 6 个槽（掩码 %02x）", Groups, Slots);
  Check(Linked == 28u, "换出原因复测：开发板上的 28 次可达输入全部允许（%u）", Linked);
  Check(Unlinked == 28u, "同样输入改为不可达：28 次全部保留在槽（%u）", Unlinked);
  Check(Gate(RKG_RG_CAUSE_SWAP, 1u, 1u, 1u, 3u, 0u, 1u) == RKG_RG_SUSPEND &&
        Gate(RKG_RG_CAUSE_SWAP, 1u, 1u, 1u, 3u, 0u, 0u) == RKG_RG_KEEP_UNMAPPED,
        "H20d 设想值：忙组可达时允许换出，不可达时禁止");
  Check(Gate(RKG_RG_CAUSE_SWAP, 0u, 1u, 1u, 0u, 0u, 1u) == RKG_RG_NONE &&
        Gate(RKG_RG_CAUSE_SWAP, 1u, 0u, 1u, 0u, 0u, 0u) == RKG_RG_NONE,
        "H20d 设想值：不是 ACTIVE 或不能运行时仍不处理");

  Slots = 0u;
  for (i = 0u; i < 6u; i++) {
    RKG_RESV_GROUP_ACT Act = Gate(RKG_RG_CAUSE_UNLINK, 1u, 1u, 1u, 0u, 0u, 1u);

    Slots |= 1u << UnlinkCsg[i];
    if (Act == RKG_RG_SUSPEND) {
      Suspended++;
    } else if (Act == RKG_RG_KEEP_BUSY) {
      Busy++;
    } else {
      Other++;
    }
  }
  Check(Slots == 0xFAu, "开发板实测：vm 22 的 6 个组（%u 起）位于 CSG 1、3、4、5、6、7（掩码 %02x）", UnlinkGroup[0], Slots);
  Check(Suspended == 6u && Busy == 0u && Other == 0u,
        "开发板实测脱链现场：挂起 %u、忙组留槽 %u、其它留槽 %u", Suspended, Busy, Other);
}

void
TestDeferredSuspend (void)
{
  static const struct {
    uint32_t             Active;
    uint32_t             Mapped;
    uint32_t             Resumed;
    RKG_RESV_OS_DEFER_ACT Want;
  } Cases[8] = {
    { 0u, 0u, 0u, RKG_RESV_OSDEFER_INACTIVE }, { 0u, 0u, 1u, RKG_RESV_OSDEFER_INACTIVE },
    { 0u, 1u, 0u, RKG_RESV_OSDEFER_INACTIVE }, { 0u, 1u, 1u, RKG_RESV_OSDEFER_INACTIVE },
    { 1u, 0u, 0u, RKG_RESV_OSDEFER_WAIT },     { 1u, 0u, 1u, RKG_RESV_OSDEFER_RESUMED },
    { 1u, 1u, 0u, RKG_RESV_OSDEFER_SEND },     { 1u, 1u, 1u, RKG_RESV_OSDEFER_RESUMED }
  };
  uint32_t i;

  Section("KMD-HWS-SUSP-CTX deferred suspend");
  for (i = 0u; i < 8u; i++) {
    RKG_RESV_OS_DEFER_ACT Got = RkgResvOsSuspendDeferPlan(Cases[i].Active, Cases[i].Mapped, Cases[i].Resumed);

    Check(Got == Cases[i].Want, "设想值 Active %u、Mapped %u、Resumed %u → 动作 %d（预期 %d）",
          Cases[i].Active, Cases[i].Mapped, Cases[i].Resumed, (int)Got, (int)Cases[i].Want);
  }
  Check(RkgResvOsSuspendDeferPlan(0u, 1u, 1u) == RKG_RESV_OSDEFER_INACTIVE,
        "判定顺序：离开 ACTIVE 优先于已恢复与可达");
  Check(RkgResvOsSuspendDeferPlan(1u, 1u, 1u) == RKG_RESV_OSDEFER_RESUMED,
        "判定顺序：已恢复优先于可达，不再发送 SUSPEND");
  Check(RkgResvOsSuspendDeferPlan(1u, 0u, 0u) == RKG_RESV_OSDEFER_WAIT,
        "不可达且未恢复：继续等待，不启动 ack 超时");
  Check(RkgResvOsSuspendDeferPlan(1u, 1u, 0u) == RKG_RESV_OSDEFER_SEND,
        "恢复可达且未恢复：发送 SUSPEND，从发送时启动 ack 超时");
}

// 一条队列在驱动侧的环簿记：插入点、取出点、待发链上还有几个作业、已写进环的作业数与写入位置。
#define RING_JOBS_MAX 600u
#define RING_4K       0x1000u

typedef struct _RING_SIM {
  uint64_t RingSize;
  uint64_t Insert;
  uint64_t Extract;
  uint32_t Pending;
  uint32_t Written;
  uint32_t Holds;                 // 判 FULL 的次数（待发链非空时每次推入最多一次）
  uint32_t Limits;                // 写环之后按同一判定已容不下下一个作业的次数（驱动在这时写"到上限"一行）
  uint64_t MaxHeld;               // 写环之后"插入点 − 取出点所在作业的起点"的最大值
  uint64_t Start[RING_JOBS_MAX];  // 第 i 个写进环的作业的插入点
} RING_SIM;

// 插入点 − 取出点所在作业的起点。
static uint64_t
HeldByJob (uint64_t Ins, uint64_t Ext)
{
  return Ins - RkgHwqRingJobStart(Ext, JS_JOB_BYTES);
}

// 4 KiB 环上的三种判定，1 = 写环。New 是现行判定；OldSw 是软件调度一侧的旧判定（JsRingSpace 剩余不小于作业长度即写）；
// OldHw 是硬件队列一侧的旧判定（写入后插入点 − 取出点严格小于环长）。两个旧判定仅用于对照。
static uint32_t
NewWrite (uint64_t Ins, uint64_t Ext)
{
  return (RkgHwqRingPlan(RING_4K, Ins, Ext, JS_JOB_BYTES) == RKG_HWQ_RING_WRITE) ? 1u : 0u;
}

static uint32_t
OldSwWrite (uint64_t Ins, uint64_t Ext)
{
  return (JsRingSpace(RING_4K, Ins, Ext) >= JS_JOB_BYTES) ? 1u : 0u;
}

static uint32_t
OldHwWrite (uint64_t Ins, uint64_t Ext)
{
  return (Ext <= Ins && Ins - Ext <= RING_4K && Ins - Ext + JS_JOB_BYTES < RING_4K) ? 1u : 0u;
}

static void
RingSimInit (RING_SIM *S, uint64_t RingSize, uint64_t Extract, uint32_t Pending)
{
  memset(S, 0, sizeof(*S));
  S->RingSize = RingSize;
  S->Extract = Extract;
  S->Pending = Pending;
}

// 按 RkgQueuePushLocked 的顺序推入：待发链头的作业判 WRITE 就写，判别的就停（FIFO，后面的不越过）。返回写入数。
static uint32_t
RingSimPush (RING_SIM *S)
{
  uint32_t n = 0u;

  while (S->Pending != 0u) {
    uint32_t Plan = RkgHwqRingPlan(S->RingSize, S->Insert, S->Extract, JS_JOB_BYTES);

    if (Plan != RKG_HWQ_RING_WRITE) {
      if (Plan == RKG_HWQ_RING_FULL) {
        S->Holds++;
      }
      break;
    }
    if (S->Written < RING_JOBS_MAX) {
      S->Start[S->Written] = S->Insert;
    }
    S->Insert += JS_JOB_BYTES;
    S->Written++;
    S->Pending--;
    n++;
    if (HeldByJob(S->Insert, S->Extract) > S->MaxHeld) {
      S->MaxHeld = HeldByJob(S->Insert, S->Extract);
    }
    if (RkgHwqRingPlan(S->RingSize, S->Insert, S->Extract, JS_JOB_BYTES) == RKG_HWQ_RING_FULL) {
      S->Limits++;
    }
  }
  return n;
}

// 第 i 个作业（从 1 起）的 SYNC_ADD64 执行完、取出点停在它之后的位置（设想值：作业起点 + 0x58）。
static uint64_t
ExtractAfterSyncAdd (uint32_t Job)
{
  return (uint64_t)(Job - 1u) * JS_JOB_BYTES + 0x58u;
}

void
TestRingSpace (void)
{
  static const uint32_t Bad[4] = { RKG_HWQ_RING_BAD_EXTRACT, RKG_HWQ_RING_BAD_USED, RKG_HWQ_RING_BAD_SIZE, RKG_HWQ_RING_BAD_ALIGN };
  static const uint64_t MidJob1[6] = { 0x8u, 0x28u, 0x30u, 0x48u, 0x58u, 0x78u };
  static CSF_U64        Ring[0x1000u / sizeof(CSF_U64)];
  CSF_U64               Instrs[JS_INSTRS_PER_JOB];
  RING_SIM              S;
  uint64_t              Ins;
  uint32_t              i, Rounds, Done, InOrder, Mid;

  Section("KMD-HWS-SUB-STAGE ring space");

  // ---- 开发板实测：4 KiB 环、每作业 128 字节、取出点 0（该 CS 一个作业都没执行），连续提交 32 个作业 ----
  RingSimInit(&S, 0x1000u, 0u, 32u);
  (void)RingSimPush(&S);
  printf("  （偏移、占用与长度写 0x 的是十六进制，作业个数是十进制）\n");
  Check(S.Written == 31u && S.Insert == 0xF80u && S.Pending == 1u && S.Holds == 1u,
        "开发板实测输入，32 个作业：写入 %u 个、插入点 0x%llx、留在待发链上 %u 个（预期 31、0xf80、1）", S.Written,
        (unsigned long long)S.Insert, S.Pending);
  Check(S.Start[30] == 0xF00u && S.MaxHeld == 0xF80u && S.Limits == 1u,
        "第 31 个作业写到 [0x%llx, 0x%llx)，按作业起点的占用最大 0x%llx，小于环长 0x1000；写完第 31 个时记一次到上限（%u）",
        (unsigned long long)S.Start[30], (unsigned long long)(S.Start[30] + JS_JOB_BYTES), (unsigned long long)S.MaxHeld,
        S.Limits);
  Check(RkgHwqRingPlan(0x1000u, 0xF80u, 0u, JS_JOB_BYTES) == RKG_HWQ_RING_FULL,
        "开发板实测的第 32 个作业：插入点 0xf80、取出点 0 → 排队（写入后插入点 − 作业起点 = 0x1000，开发板上即报 CS_FATAL 0x40）");
  Check(JsRingSpace(0x1000u, 0xF80u, 0u) == 0x80u,
        "同一输入按 JsRingSpace 剩余 0x%llx 字节、不小于作业长度：改动前的软件调度判定会写，写环判定已不用它",
        (unsigned long long)JsRingSpace(0x1000u, 0xF80u, 0u));
  Check(RkgHwqRingPlan(0x1000u, 0xF00u, 0u, JS_JOB_BYTES) == RKG_HWQ_RING_WRITE,
        "开发板实测：逐个敲门铃时插入点到 0xf80（31 个作业）不报异常 → 插入点 0xf00 时第 31 个作业照常写环");

  RingSimInit(&S, 0x1000u, 0u, 33u);
  (void)RingSimPush(&S);
  (void)RingSimPush(&S);
  Check(S.Written == 31u && S.Pending == 2u && S.Insert == 0xF80u && S.Holds == 2u,
        "33 个作业、取出点不动：写入 %u 个、排队 %u 个，再推一轮仍不写（插入点 0x%llx）", S.Written, S.Pending,
        (unsigned long long)S.Insert);

  // 开发板实测的两种"已完成几个作业"现场；取出点按作业边界设想。
  Check(RkgHwqRingPlan(0x1000u, 0x1000u, 0x80u, JS_JOB_BYTES) == RKG_HWQ_RING_FULL,
        "开发板实测已完成 1 个：第 33 个作业在插入点 0x1000 → 排队（写到 [0x1000, 0x1080) 后插入点 − 作业起点 = 0x1000）");
  Check(RkgHwqRingPlan(0x1000u, 0x1200u, 0x280u, JS_JOB_BYTES) == RKG_HWQ_RING_FULL,
        "开发板实测已完成 5 个：第 37 个作业在插入点 0x1200 → 排队（写到 [0x1200, 0x1280) 后插入点 − 作业起点 = 0x1000）");
  RingSimInit(&S, 0x1000u, 0u, 37u);
  (void)RingSimPush(&S);
  S.Extract = 0x280u;
  (void)RingSimPush(&S);
  Check(S.Written == 36u && S.Insert == 0x1200u && S.Pending == 1u,
        "同一现场回放：取出点 0 时写 31 个，前进到 0x280 后共写入 %u 个、插入点 0x%llx、排队 %u 个", S.Written,
        (unsigned long long)S.Insert, S.Pending);

  // ---- 设想值：64 个作业，CS 每轮执行 3 个，取出点停在第 k 个作业的 SYNC_ADD64 之后（仍在该作业里） ----
  RingSimInit(&S, 0x1000u, 0u, 64u);
  Rounds = 0u;
  Done = 0u;
  while (S.Pending != 0u && Rounds < 100u) {
    (void)RingSimPush(&S);
    Rounds++;
    Done = (Done + 3u < S.Written) ? Done + 3u : S.Written;   // 这一轮 CS 执行完的作业数，不超过已写进环的
    if (Done != 0u) {
      S.Extract = ExtractAfterSyncAdd(Done);
    }
  }
  InOrder = 1u;
  for (i = 0u; i < S.Written; i++) {
    if (S.Start[i] != (uint64_t)i * JS_JOB_BYTES) {
      InOrder = 0u;
    }
  }
  Check(S.Written == 64u && S.Pending == 0u && InOrder != 0u && S.Insert == 0x2000u,
        "64 个作业经 %u 轮全部写入、按提交顺序首尾相接（写入 %u，插入点 0x%llx）", Rounds, S.Written,
        (unsigned long long)S.Insert);
  Check(S.MaxHeld < 0x1000u && S.Holds != 0u, "整个过程中按作业起点的占用最大 0x%llx，小于 0x1000；排队 %u 次",
        (unsigned long long)S.MaxHeld, S.Holds);
  Check((S.Start[31] & 0xFFFu) == 0xF80u && (S.Start[32] & 0xFFFu) == 0u && S.Start[32] == 0x1000u,
        "第 32 个作业在环内偏移 0xf80（到环尾为止），第 33 个回到偏移 0（插入点 0x%llx）", (unsigned long long)S.Start[32]);

  // ---- 取出点在作业中间：整段作业算占用，取出点走到下一个作业的起点才放行 ----
  RingSimInit(&S, 0x1000u, 0u, 33u);
  (void)RingSimPush(&S);
  Mid = 1u;
  for (i = 0u; i < 6u; i++) {
    S.Extract = MidJob1[i];
    (void)RingSimPush(&S);
    if (S.Written != 31u || S.Insert != 0xF80u) {
      Mid = 0u;
    }
  }
  Check(Mid != 0u, "取出点停在第 1 个作业中间（开发板实测 0x8、0x28、0x30、0x48；设想值 0x58、0x78）：第 32 个作业都不写，"
        "插入点停在 0x%llx", (unsigned long long)S.Insert);
  S.Extract = 0x80u;
  (void)RingSimPush(&S);
  Check(S.Written == 32u && S.Pending == 1u && S.Start[31] == 0xF80u && HeldByJob(S.Insert, S.Extract) == 0xF80u,
        "取出点 0x80（第 2 个作业的起点）：第 32 个写到 [0xf80, 0x1000)，插入点 − 作业起点 0x%llx，第 33 个排队",
        (unsigned long long)HeldByJob(S.Insert, S.Extract));
  S.Extract = 0x88u;
  (void)RingSimPush(&S);
  Mid = (S.Written == 32u) ? 1u : 0u;
  S.Extract = 0xF8u;
  (void)RingSimPush(&S);
  Check(Mid != 0u && S.Written == 32u && S.Pending == 1u,
        "取出点 0x88（开发板实测的作业内位置）、0xf8（设想值），都在第 2 个作业里：第 33 个仍排队");
  S.Extract = 0x100u;
  (void)RingSimPush(&S);
  Check(S.Written == 33u && S.Pending == 0u && S.Start[32] == 0x1000u && HeldByJob(S.Insert, S.Extract) == 0xF80u,
        "取出点 0x100：第 33 个写到 [0x1000, 0x1080)，插入点 − 作业起点 0x%llx", (unsigned long long)HeldByJob(S.Insert, S.Extract));

  // ---- 跨环尾：插入点按环长取模写进环，到环尾就绕回 0 ----
  Check(RkgHwqRingPlan(0x1000u, 0x1F80u, 0x1080u, JS_JOB_BYTES) == RKG_HWQ_RING_WRITE &&
        RkgHwqRingPlan(0x1000u, 0x1F80u, 0x1010u, JS_JOB_BYTES) == RKG_HWQ_RING_FULL &&
        RkgHwqRingPlan(0x1000u, 0x1F80u, 0x1000u, JS_JOB_BYTES) == RKG_HWQ_RING_FULL,
        "设想值：插入点 0x1f80，取出点 0x1080 → 写；0x1010（作业起点 0x1000）与 0x1000 → 排队");
  memset(Ring, 0, sizeof(Ring));
  for (i = 0u; i < JS_INSTRS_PER_JOB; i++) {
    Instrs[i] = 0xA000u + i;
  }
  Ins = JsRingWrite(Ring, 0x1000u, 0x1F80u, Instrs, JS_INSTRS_PER_JOB);
  Check(Ins == 0x2000u && Ring[0x1F0u] == 0xA000u && Ring[0x1FFu] == 0xA00Fu && Ring[0] == 0u,
        "插入点 0x1f80 的作业占环内第 0x1f0～0x1ff 条，返回插入点 0x%llx", (unsigned long long)Ins);
  Ins = JsRingWrite(Ring, 0x1000u, Ins, Instrs, JS_INSTRS_PER_JOB);
  Check(Ins == 0x2080u && Ring[0] == 0xA000u && Ring[0xFu] == 0xA00Fu, "下一个作业从环头第 0 条写起，返回插入点 0x%llx",
        (unsigned long long)Ins);
  memset(Ring, 0, sizeof(Ring));
  Ins = JsRingWrite(Ring, 0x1000u, 0xFC0u, Instrs, JS_INSTRS_PER_JOB);
  Check(Ins == 0x1040u && Ring[0x1F8u] == 0xA000u && Ring[0x1FFu] == 0xA007u && Ring[0] == 0xA008u && Ring[7] == 0xA00Fu,
        "设想值：插入点 0xfc0（只按 64 字节对齐）的作业前 8 条写在环尾、后 8 条写在环头");
  Check(RkgHwqRingPlan(0x1000u, 0xFC0u, 0u, JS_JOB_BYTES) == RKG_HWQ_RING_BAD_ALIGN,
        "同一个插入点 0xfc0 不是作业长度的倍数，作业起点无法按取整换算 → 判定不写环");

  // ---- 64 KiB 环（私有数据缺省的环长）：同时最多 511 个作业 ----
  RingSimInit(&S, 0x10000u, 0u, 512u);
  (void)RingSimPush(&S);
  Check(S.Written == 511u && S.Insert == 0xFF80u && S.Pending == 1u,
        "设想值：64 KiB 环、取出点 0、512 个作业 → 写入 %u 个、插入点 0x%llx", S.Written, (unsigned long long)S.Insert);

  // ---- 作业起点的换算 ----
  Check(RkgHwqRingJobStart(0xA8u, JS_JOB_BYTES) == 0x80u && RkgHwqRingJobStart(0x7Fu, JS_JOB_BYTES) == 0u &&
        RkgHwqRingJobStart(0x1000u, JS_JOB_BYTES) == 0x1000u && RkgHwqRingJobStart(0xF88u, JS_JOB_BYTES) == 0xF80u,
        "作业起点：0xa8 → 0x80、0x7f → 0、0x1000 → 0x1000、0xf88 → 0xf80（0xa8 与 0xf88 为开发板实测的取出点）");
  Check(RkgHwqRingJobStart(0x130u, 0xC0u) == 0xC0u && RkgHwqRingJobStart(5u, 0u) == 5u,
        "设想值：作业长度 0xc0（不是 2 的幂）时 0x130 → 0xc0；作业长度 0 时原样返回");

  // ---- 不合格的输入：不写环，各有原因名 ----
  Check(RkgHwqRingPlan(0x1000u, 0x80u, 0x100u, JS_JOB_BYTES) == RKG_HWQ_RING_BAD_EXTRACT,
        "设想值：取出点 0x100 大于插入点 0x80 → 不写");
  Check(RkgHwqRingPlan(0x1000u, 0x1080u, 0u, JS_JOB_BYTES) == RKG_HWQ_RING_BAD_USED,
        "设想值：插入点 − 取出点 0x1080 超过环长 → 不写");
  Check(RkgHwqRingPlan(0x1000u, 0x1000u, 0u, JS_JOB_BYTES) == RKG_HWQ_RING_FULL,
        "设想值：插入点 − 取出点正好 0x1000（已写满）→ 排队");
  Check(RkgHwqRingPlan(0u, 0u, 0u, JS_JOB_BYTES) == RKG_HWQ_RING_BAD_SIZE &&
        RkgHwqRingPlan(3000u, 0u, 0u, JS_JOB_BYTES) == RKG_HWQ_RING_BAD_SIZE &&
        RkgHwqRingPlan(0x1000u, 0u, 0u, 0u) == RKG_HWQ_RING_BAD_SIZE &&
        RkgHwqRingPlan(0x1000u, 0u, 0u, 0x1000u) == RKG_HWQ_RING_BAD_SIZE,
        "设想值：环长 0 / 3000（十进制，不是 2 的幂）、作业长度 0 / 等于环长 → 不写");
  Check(RkgHwqRingPlan(0x1000u, 0x40u, 0u, JS_JOB_BYTES) == RKG_HWQ_RING_BAD_ALIGN &&
        RkgHwqRingPlan(0x1000u, 0x1008u, 0x1000u, JS_JOB_BYTES) == RKG_HWQ_RING_BAD_ALIGN,
        "设想值：插入点 0x40、0x1008 不是 128 的倍数 → 不写");
  Check(RkgHwqRingPlan(0x1000u, 0u, 0u, 0xF80u) == RKG_HWQ_RING_WRITE &&
        RkgHwqRingPlan(0x1000u, 0u, 0u, 0xFF8u) == RKG_HWQ_RING_WRITE,
        "设想值：空环上作业长度 0xf80 / 0xff8 → 写（写入后占用小于环长）");
  for (i = 0u; i < 4u; i++) {
    Check(strcmp(RkgHwqRingPlanName(Bad[i]), "?") != 0, "结果 %u 有原因名：%s", Bad[i], RkgHwqRingPlanName(Bad[i]));
  }
  Check(strcmp(RkgHwqRingPlanName(RKG_HWQ_RING_FULL), "?") != 0 && strcmp(RkgHwqRingPlanName(99u), "?") == 0,
        "排队有原因名，不认识的结果回 \"?\"");
}

// 开发板实测：内核日志 stays queued 行里的组、CSG、插入点与取出点。
typedef struct _RING_ROW {
  uint32_t Group;
  uint32_t Csg;
  uint64_t Insert;
  uint64_t Extract;
} RING_ROW;

void
TestRingJobStart (void)
{
  // 按作业起点算 4096（插入点 − 取出点所在作业的起点 = 环长），该组随后报 CS_FATAL 0x40。
  static const RING_ROW Fault[11] = {
    { 4124u, 5u, 0x1080u, 0xA8u },  { 4151u, 4u, 0x1080u, 0xA8u }, { 4153u, 6u, 0x1400u, 0x428u }, { 4154u, 7u, 0x1380u, 0x3A8u },
    { 4162u, 5u, 0x1000u, 0x28u },  { 4163u, 6u, 0x1000u, 0x8u },  { 4164u, 7u, 0x1F80u, 0xF88u }, { 4181u, 4u, 0x1080u, 0x88u },
    { 4184u, 7u, 0x1000u, 0x30u },  { 4182u, 5u, 0x1080u, 0x88u }, { 4183u, 6u, 0x1600u, 0x630u }
  };
  // 同样按作业起点算 4096，但该组这一次没有出错，之后插入点推进到 0x1600。
  static const RING_ROW NoFault = { 4183u, 6u, 0x1000u, 0x48u };
  // 按作业起点算 3968（环长 − 1 个作业），该行之后没有出错、作业继续推进。
  static const RING_ROW Ok[7] = {
    { 4153u, 6u, 0xF80u, 0u }, { 4154u, 7u, 0xF80u, 0u }, { 4164u, 7u, 0xF80u, 0u }, { 4182u, 5u, 0xF80u, 0u },
    { 4183u, 6u, 0xF80u, 0u }, { 4184u, 7u, 0xF80u, 0u }, { 4171u, 4u, 0x1F80u, 0x1000u }
  };
  static const uint64_t TailExt[3] = { 0u, 0x8u, 0x78u };
  uint32_t i;

  Section("KMD-HWS-SUB-STAGE ring job start");
  for (i = 0u; i < 11u; i++) {
    const RING_ROW *R = &Fault[i];
    uint64_t        Prev = R->Insert - JS_JOB_BYTES;

    Check(HeldByJob(R->Insert, R->Extract) == 0x1000u && NewWrite(Prev, R->Extract) == 0u && OldHwWrite(Prev, R->Extract) == 1u &&
          RkgHwqRingPlan(RING_4K, R->Insert, R->Extract, JS_JOB_BYTES) == RKG_HWQ_RING_FULL,
          "开发板实测 group %u CSG %u：insert 0x%llx extract 0x%llx（作业起点 0x%llx），随后 CS_FATAL → 上一次写入"
          "（insert 0x%llx）现判不写，改动前判写", R->Group, R->Csg, (unsigned long long)R->Insert, (unsigned long long)R->Extract,
          (unsigned long long)RkgHwqRingJobStart(R->Extract, JS_JOB_BYTES), (unsigned long long)Prev);
  }
  Check(HeldByJob(NoFault.Insert, NoFault.Extract) == 0x1000u && NewWrite(NoFault.Insert - JS_JOB_BYTES, NoFault.Extract) == 0u,
        "开发板实测 group %u CSG %u：insert 0x%llx extract 0x%llx，按作业起点同为 0x1000 而板上没有出错 → 上一次写入现判仍"
        "不写（按作业起点比板上需要的更严）", NoFault.Group, NoFault.Csg, (unsigned long long)NoFault.Insert,
        (unsigned long long)NoFault.Extract);
  for (i = 0u; i < 7u; i++) {
    const RING_ROW *R = &Ok[i];

    Check(HeldByJob(R->Insert, R->Extract) == 0xF80u &&
          RkgHwqRingPlan(RING_4K, R->Insert, R->Extract, JS_JOB_BYTES) == RKG_HWQ_RING_FULL &&
          NewWrite(R->Insert - JS_JOB_BYTES, R->Extract) == 1u,
          "开发板实测 group %u CSG %u：insert 0x%llx extract 0x%llx（按作业起点 0xf80），板上没有出错 → 不能再写一个作业"
          "（与板上 stays queued 一致），写到这个状态的那一次放行", R->Group, R->Csg, (unsigned long long)R->Insert,
          (unsigned long long)R->Extract);
  }
  for (i = 0u; i < 3u; i++) {
    Check(NewWrite(0xF80u, TailExt[i]) == 0u && OldHwWrite(0xF80u, TailExt[i]) == ((TailExt[i] != 0u) ? 1u : 0u),
          "[0xf80, 0x1000) 在取出点 0x%llx 时不写（改动前%s；开发板实测组 4125、4126 写了这一段后 CS_FATAL，data0 = 0）",
          (unsigned long long)TailExt[i], (TailExt[i] != 0u) ? "判写" : "也不写");
  }
}

// 逐值对照：插入点 0～0x3000 按作业长度步进，取出点在 [插入点 − 环长, 插入点] 内按 8 字节步进（取出点的粒度）。
void
TestRingPushUnchanged (void)
{
  static const uint64_t Empty[6] = { 0u, 0x80u, 0xF80u, 0x1000u, 0x1F80u, 0x2000u };
  static const uint64_t Half[5][2] = { { 0x800u, 0u }, { 0x880u, 0x58u }, { 0x1000u, 0x828u }, { 0x1800u, 0x1000u }, { 0x2400u, 0x1C48u } };
  static const uint64_t Tail[4][2] = { { 0x1000u, 0x100u }, { 0x1080u, 0x1A8u }, { 0x1F80u, 0x1088u }, { 0x2000u, 0x1100u } };
  uint64_t Ins, Ext;
  uint32_t i, Ok;
  uint32_t States = 0u, Far = 0u, FarSwDiff = 0u, FarHwDiff = 0u, Diff = 0u, DiffBad = 0u, Loose = 0u;

  Section("KMD-SCH-RING-PUSH ring space");
  Ok = 1u;
  for (i = 0u; i < 6u; i++) {
    if (NewWrite(Empty[i], Empty[i]) != 1u || OldSwWrite(Empty[i], Empty[i]) != 1u) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u, "设想值：空环（插入点 = 取出点 = 0、0x80、0xf80、0x1000、0x1f80、0x2000）→ 现判与改动前都写");
  Ok = 1u;
  for (i = 0u; i < 5u; i++) {
    if (NewWrite(Half[i][0], Half[i][1]) != OldSwWrite(Half[i][0], Half[i][1]) || NewWrite(Half[i][0], Half[i][1]) != 1u) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u, "设想值：半环（按作业起点占用 0x800～0x880，取出点在作业边界或作业中间）→ 现判与改动前都写");
  Ok = 1u;
  for (i = 0u; i < 4u; i++) {
    if (NewWrite(Tail[i][0], Tail[i][1]) != OldSwWrite(Tail[i][0], Tail[i][1]) || NewWrite(Tail[i][0], Tail[i][1]) != 1u) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u, "设想值：跨环尾（插入点 0x1000、0x1080、0x1f80、0x2000，按作业起点占用 0xf00）→ 现判与改动前都写");
  Check(NewWrite(0x1F80u, 0x1008u) == 0u && OldSwWrite(0x1F80u, 0x1008u) == 1u,
        "设想值：跨环尾而接近满（插入点 0x1f80、取出点 0x1008，按作业起点 0xf80）→ 现判排队，改动前写");

  for (Ins = 0u; Ins <= 0x3000u; Ins += JS_JOB_BYTES) {
    for (Ext = (Ins > RING_4K) ? Ins - RING_4K : 0u; Ext <= Ins; Ext += 8u) {
      uint32_t New = NewWrite(Ins, Ext);
      uint32_t Sw = OldSwWrite(Ins, Ext);
      uint32_t Hw = OldHwWrite(Ins, Ext);

      States++;
      if (HeldByJob(Ins, Ext) <= RING_4K - 2u * JS_JOB_BYTES) {
        Far++;
        FarSwDiff += (New != Sw) ? 1u : 0u;
        FarHwDiff += (New != Hw) ? 1u : 0u;
      }
      if (New != Sw) {
        Diff++;
        if (!(New == 0u && Sw == 1u && HeldByJob(Ins, Ext) >= RING_4K - JS_JOB_BYTES)) {
          DiffBad++;
        }
      }
      // 现判放行时，写入后按作业起点、按取出点所在 64 字节缓存行的起点算都小于环长。
      if (New == 1u && (HeldByJob(Ins, Ext) + JS_JOB_BYTES >= RING_4K || Ins + JS_JOB_BYTES - (Ext & ~(uint64_t)63u) >= RING_4K)) {
        Loose++;
      }
    }
  }
  Check(Far != 0u && FarSwDiff == 0u && FarHwDiff == 0u,
        "设想值扫描 %u 个状态：按作业起点占用不大于 0xf00 的 %u 个状态里，现判与改动前软件调度、硬件队列的判定逐值相同",
        States, Far);
  Check(Diff != 0u && DiffBad == 0u,
        "设想值扫描：与改动前软件调度判定不同的 %u 处，都是现判排队、改动前写，且按作业起点占用不小于 0xf80", Diff);
  Check(Loose == 0u, "设想值扫描：现判放行的每一处，写入后按作业起点与按 64 字节缓存行的起点算都小于环长");
}

// ---- 抢占的应答时机（driver/preemptplan.h） ----
// 退役表的三个编号取开发板实测的一次现场（1874707 已报出，1874774 完成，1874775 在飞、属于在槽组）；在这时到达的抢占请求
// 是设想的。切表后 1874774 按完成报出、1874775 扣在组上；组还在槽上执行它，要发 SUSPEND，确认离槽后才报 DMA_PREEMPTED，
// LastCompletedFenceId 是那时最后报出的完成编号 1874774。
void
TestPreemptAnswer (void)
{
  RKG_PS_RETIRE_IN   Popped[1];
  RKG_PS_REPORT_PLAN Plan;
  int32_t            Waits = 0;

  Section("preempt answer after the suspend");

  Check(RkgPreemptSuspendWanted(1u, 1u, 1u) == 1u, "在槽 ACTIVE 的 WDDM 组、在飞作业里有被切下的包：发 SUSPEND");
  Check(RkgPreemptSuspendWanted(1u, 1u, 0u) == 0u, "在槽组没有被切下的包（只有切点之前的作业在执行）：不挂起");
  Check(RkgPreemptSuspendWanted(1u, 0u, 1u) == 0u, "组已离槽（SUSPENDED）：现场已在挂起缓冲里，不再挂起");
  Check(RkgPreemptSuspendWanted(0u, 1u, 1u) == 0u, "设想值：不是 WDDM 组：不经抢占与重提交，不挂起");
  // 开发板实测：D3D9On12 的 Blt 呈现记录（fence 20154，`flags 0x2`，`handled as present blt record`；之后的重提交
  // `flags 0x82`）在组 4231 的 CS 0 上推环 12.8 ms 后仍未完成，抢占请求 160 到来时组在槽、ACTIVE，在飞作业就是这一项。
  // 判定不按记录类别区分：与普通渲染记录一样发 SUSPEND，组离槽后应答。记录不完成的原因在记录本身（命令流没有申请
  // 计算资源，模板流的 RUN_COMPUTE 不执行），不在挂起与恢复；按记录边界才应答会让应答等到回报期限、终止这个组。
  Check(RkgPreemptSuspendWanted(1u, 1u, 1u) == 1u,
        "开发板实测：Blt 呈现记录在执行中收到抢占（组 4231，在槽 ACTIVE，在飞且被切下）：照普通记录发 SUSPEND");

  // 板上现场回放：切表时退役表头的连续完成段只有 1874774（1874775 未完成、已扣在组上），这一批经上报顺序的纯函数报出
  memset(&Plan, 0, sizeof(Plan));
  Popped[0].FenceId = 1874774u;
  Popped[0].Fault = 0u;
  Check(RkgPsRetireReportPlan(Popped, 1u, &Plan) == 1u && Plan.Step[0].Kind == RKG_PS_REPORT_DONE &&
        Plan.Step[0].FenceId == 1874774u && Plan.Completed == 1874774u,
        "开发板实测：切表时只弹出 1874774，报一次 DMA_COMPLETED 1874774，最后完成的编号 = %u", Plan.Completed);
  Waits = 1;                                           // 1874775 所在的组发了 SUSPEND
  Check(RkgPreemptAnswerReady(1u, 1u, Waits) == 0u, "1874775 的组挂起还没确认：不报 DMA_PREEMPTED");
  Waits = 0;                                           // 确认离槽
  Check(RkgPreemptAnswerReady(1u, 1u, Waits) == 1u && Plan.Completed == 1874774u,
        "组确认离槽：报 DMA_PREEMPTED，LastCompletedFenceId 取上面报出的最后完成编号 1874774（1874775 不计入）");

  Check(RkgPreemptAnswerReady(1u, 1u, 0) == 1u, "没有被切下的包仍在执行（不用挂起任何组）：当场应答");
  Check(RkgPreemptAnswerReady(1u, 0u, 0) == 0u, "设想值：退役表还有切点之后新到的项：等它们报完");
  Check(RkgPreemptAnswerReady(0u, 1u, 0) == 0u, "设想值：没有等待中的抢占：不报");
  Check(RkgPreemptAnswerReady(1u, 1u, 3) == 0u, "设想值：三个组的挂起都还没确认：不报");
  Check(RkgPreemptAnswerReady(1u, 1u, -1) == 1u, "设想值：计数被多减（簿记错误，驱动写一次 E 行）：按已收尾处理，不让应答永远等");
}

// ---- 页错误记到哪里、何时上报、报哪个号（driver/pfplan.h） ----
// 系统一侧按 docs/external/dxgkrnl/scheduling.md 的"页错误上报"一节建一个最小模型：节点的硬件队列（已交给驱动、未完成的
// 包，按提交顺序）、最后完成值与最后提交值。提交 = 进队尾并推进最后提交值；完成 = 弹到这个号并推进最后完成值；抢占应答 =
// 队列里的包全部移出（日后换新号重提交）。判定输出的每个号都要满足"最后完成值 < 号 ≤ 最后提交值"并且在队列里，
// 否则系统判 0x119 子类型 1。
typedef struct _PF_NODE {
  uint32_t Q[16];
  uint32_t N;
  uint32_t LastCompleted;
  uint32_t LastSubmitted;
} PF_NODE;

static void
PfSubmit (PF_NODE *M, uint32_t Fence)
{
  if (M->N < 16u) {
    M->Q[M->N++] = Fence;
  }
  M->LastSubmitted = Fence;
}

static void
PfComplete (PF_NODE *M, uint32_t Fence)
{
  uint32_t i, k = 0;

  for (i = 0; i < M->N; i++) {
    if ((int32_t)(M->Q[i] - Fence) > 0) {
      M->Q[k++] = M->Q[i];
    }
  }
  M->N = k;
  M->LastCompleted = Fence;
}

static void
PfPreemptAnswer (PF_NODE *M)
{
  M->N = 0u;                                          // 应答之后，没完成的包都移出系统的硬件队列
}

static int
PfQueued (const PF_NODE *M, uint32_t Fence)
{
  uint32_t i;

  for (i = 0; i < M->N; i++) {
    if (M->Q[i] == Fence) {
      return 1;
    }
  }
  return 0;
}

// 记录时的判定（只看节点类型与位置）
static uint32_t
PfRecord (uint32_t HwSch, uint32_t Where)
{
  RKG_PFP_IN  In;
  RKG_PFP_OUT Out;

  memset(&In, 0, sizeof(In));
  In.HwSchNode = HwSch;
  In.Where = Where;
  return RkgPfPlan(&In, &Out);
}

// 到表头时的判定：输入取模型的两个节点值
static RKG_PFP_OUT
PfHead (const PF_NODE *M, uint32_t HwSch, uint32_t Fence)
{
  RKG_PFP_IN  In;
  RKG_PFP_OUT Out;

  In.HwSchNode = HwSch;
  In.Where = RKG_PFP_AT_HEAD;
  In.Fence = Fence;
  In.LastCompleted = M->LastCompleted;
  In.LastSubmitted = M->LastSubmitted;
  (void)RkgPfPlan(&In, &Out);
  return Out;
}

// 报出的号是否合系统的规则：在区间内，并且是在队的包
static int
PfReportValid (const PF_NODE *M, const RKG_PFP_OUT *Out)
{
  return Out->Action == RKG_PFP_REPORT_DMA &&
         RkgPfFenceInRange(Out->Fence, M->LastCompleted, M->LastSubmitted) != 0u && PfQueued(M, Out->Fence);
}

void
TestPageFaultPlan (void)
{
  PF_NODE     M;
  RKG_PFP_OUT Out;
  RKG_PFP_IN  In;
  uint32_t    Where, Hw, Bad = 0, Count = 0;
  uint32_t    L, S, F;
  static const uint32_t Base[] = { 0u, 1u, 1874707u, 0x7FFFFFF0u, 0xFFFFFFF0u };

  Section("page fault report plan");

  // 1. 扣下项被重提交后认领、按新号报。号取开发板实测的一次现场：1874774 已报完成，1874775 在飞、属于在槽组（抢占把它
  //    切下扣在组上）；重提交的新号 1874776 是设想值（系统给的号只增）。
  memset(&M, 0, sizeof(M));
  PfSubmit(&M, 1874774u);
  PfSubmit(&M, 1874775u);
  PfComplete(&M, 1874774u);
  Check(PfRecord(0u, RKG_PFP_AT_HELD) == RKG_PFP_RECORD_HELD,
        "软件调度，肇事项被抢占扣下：记到扣下项上，不当场报");
  PfPreemptAnswer(&M);                                 // DMA_PREEMPTED，LastCompletedFenceId 1874774
  Out = PfHead(&M, 0u, 1874775u);
  Check(Out.Action == RKG_PFP_REPORT_DMA && !PfQueued(&M, 1874775u),
        "开发板实测：原号 1874775 仍在 (1874774, 1874775] 内、区间检查会通过，但已不在系统的硬件队列里，所以不能在扣下时报");
  PfSubmit(&M, 1874776u);                              // 系统换新号重提交，认领：扣下项换上 1874776 进退役表
  Out = PfHead(&M, 0u, 1874776u);
  Check(PfReportValid(&M, &Out) && Out.Fence == 1874776u, "认领后到表头：按重提交的新号 1874776 报，号在区间内且在队");

  // 2. 扣下项所在上下文销毁 / 组只是被杀（终止后处理的留与放）
  Check(RkgPfHeldKeep(1u, 1u) == 0u, "上下文销毁：带页错误的扣下项随之放掉，不上报（只写日志）");
  Check(RkgPfHeldKeep(0u, 1u) == 1u, "组被杀、上下文还在：带页错误的扣下项整表留着，等重提交认领");
  Check(RkgPfHeldKeep(0u, 0u) == 0u && RkgPfHeldKeep(1u, 0u) == 0u, "扣下项里没有页错误：照旧全部放弃");
  Check(RkgPfCutHold(1u, 1u, 0u, 0u) == 1u, "切表：组能收活，扣下（原有规则）");
  Check(RkgPfCutHold(1u, 0u, 0u, 1u) == 1u, "切表：组被判死、上下文还在、这一项带页错误，扣下等重提交");
  Check(RkgPfCutHold(1u, 0u, 0u, 0u) == 0u && RkgPfCutHold(1u, 0u, 1u, 1u) == 0u && RkgPfCutHold(0u, 1u, 0u, 1u) == 0u,
        "切表：判死组的普通项、销毁中的组、找不到的组，丢弃");

  // 3. 肇事项在退役表上。开发板实测的退役表：1874707 已报出，1874774 是肇事项，1874775 在飞
  memset(&M, 0, sizeof(M));
  PfSubmit(&M, 1874707u);
  PfComplete(&M, 1874707u);
  PfSubmit(&M, 1874774u);
  PfSubmit(&M, 1874775u);
  Check(PfRecord(0u, RKG_PFP_AT_RETIRE) == RKG_PFP_RECORD_RETIRE, "肇事项在退役表上：记到退役项上");
  Out = PfHead(&M, 0u, 1874774u);
  Check(PfReportValid(&M, &Out) && Out.Fence == 1874774u, "开发板实测：1874774 到表头、1874707 已报完成：报 1874774");
  PfComplete(&M, 1874774u);                            // 系统处理页错误时把最后完成值置为它
  Out = PfHead(&M, 0u, 1874774u);
  Check(Out.Action == RKG_PFP_LOG_ONLY && Out.Why == RKG_PFP_WHY_REPORTED,
        "同一个号再报一次（等于最后完成值）：不报，系统会忽略");

  // 4. 回退路径：肇事项已不在任何表上，记给这个上下文的下一次提交。报最后完成值会被系统忽略，故障丢失。
  //    开发板实测的 0x119/1 现场为 Arg2 1874774、Arg3 1874775
  memset(&M, 0, sizeof(M));
  PfSubmit(&M, 1874775u);
  PfComplete(&M, 1874775u);
  Check(PfRecord(0u, RKG_PFP_AT_CLEARED) == RKG_PFP_RECORD_NEXT, "肇事项已不在任何表上：记给这个上下文的下一次提交");
  Out = PfHead(&M, 0u, 1874774u);
  Check(Out.Action == RKG_PFP_LOG_ONLY && Out.Why == RKG_PFP_WHY_REPORTED,
        "开发板实测：号 1874774 低于最后完成值 1874775：不报");
  Out = PfHead(&M, 0u, 1874775u);
  Check(Out.Action == RKG_PFP_LOG_ONLY && Out.Why == RKG_PFP_WHY_REPORTED, "抬到最后完成值 1874775：不报（系统只写 ETW，故障丢失）");
  PfSubmit(&M, 1874777u);                              // 组判死之后这个上下文的下一次提交（设想的号）接过故障
  Out = PfHead(&M, 0u, 1874777u);
  Check(PfReportValid(&M, &Out) && Out.Fence == 1874777u, "下一次提交 1874777 到表头：按它的号报，号在区间内且在队");
  Out = PfHead(&M, 0u, 1874778u);
  Check(Out.Action == RKG_PFP_LOG_ONLY && Out.Why == RKG_PFP_WHY_AHEAD, "设想值：号高于最后提交值：不报");
  Check(PfRecord(0u, RKG_PFP_AT_NONE) == RKG_PFP_LOG_ONLY, "找不到肇事作业：只写日志");

  // 4a. 组上记给下一次提交的页错误（RKG_GROUP.PfNext）由哪一次提交接过：重提交认领的扣下项与新建的退役项都调同一个判定
  Check(RkgPfNextTake(1u, 0u) == 1u, "组上记着页错误、这次提交的退役项没带故障：接过，按这次的号报");
  Check(RkgPfNextTake(1u, 1u) == 0u, "这次提交的退役项已先记上冷丢失：不接，页错误留在组上给再下一次提交");
  Check(RkgPfNextTake(0u, 0u) == 0u && RkgPfNextTake(0u, 1u) == 0u, "组上没有记着页错误：不动作");
  Check(RkgPfNextTake(2u, 0u) == 1u && RkgPfNextTake(1u, 2u) == 0u, "设想值：两个标志按非 0 判");
  memset(&M, 0, sizeof(M));
  PfSubmit(&M, 1874775u);
  PfComplete(&M, 1874775u);
  PfSubmit(&M, 1874779u);                              // 设想的号：认领扣下项的重提交接过组上的页错误
  Out = PfHead(&M, 0u, 1874779u);
  Check(PfReportValid(&M, &Out) && Out.Fence == 1874779u, "重提交认领时接过：按重提交的号 1874779 报，号在区间内且在队");

  // 5. 硬件调度节点：一律类型 12，不受号的规则约束；退役表头的故障项不按类型 9 报
  Check(PfRecord(1u, RKG_PFP_AT_RETIRE) == RKG_PFP_REPORT_HWQ && PfRecord(1u, RKG_PFP_AT_HELD) == RKG_PFP_REPORT_HWQ &&
        PfRecord(1u, RKG_PFP_AT_CLEARED) == RKG_PFP_REPORT_HWQ && PfRecord(1u, RKG_PFP_AT_NONE) == RKG_PFP_REPORT_HWQ,
        "硬件调度节点：四种位置都当场报 HWQUEUE_PAGE_FAULTED");
  memset(&M, 0, sizeof(M));
  PfSubmit(&M, 5u);
  Out = PfHead(&M, 1u, 5u);
  Check(Out.Action == RKG_PFP_LOG_ONLY && Out.Why == RKG_PFP_WHY_HWSCH, "硬件调度节点上的退役表故障项：不发类型 9");
  Check(PfRecord(2u, RKG_PFP_AT_RETIRE) == RKG_PFP_REPORT_HWQ, "设想值：节点标志非 0 非 1 按硬件调度");
  Check(PfRecord(0u, 5u) == RKG_PFP_LOG_ONLY && PfRecord(1u, 0xFFFFFFFFu) == RKG_PFP_LOG_ONLY,
        "设想值：位置取值越界：不报");

  // 6. 断言：任何输出的号都满足"最后完成值 < 号 ≤ 最后提交值"。基值含 0、开发板实测 1874707 与两处回绕边界，
  //    最后完成值、最后提交值与号各在基值附近 ±8 内取，五种位置与两种节点全扫。
  for (L = 0; L < sizeof(Base) / sizeof(Base[0]); L++) {
    for (S = 0; S < 17u; S++) {
      for (F = 0; F < 33u; F++) {
        for (Where = 0; Where <= RKG_PFP_AT_HEAD + 1u; Where++) {
          for (Hw = 0; Hw < 2u; Hw++) {
            uint32_t Lc = Base[L];
            uint32_t Ls = Base[L] + S;                 // 最后提交值不早于最后完成值
            uint32_t Fn = Base[L] + F - 8u;

            In.HwSchNode = Hw;
            In.Where = Where;
            In.Fence = Fn;
            In.LastCompleted = Lc;
            In.LastSubmitted = Ls;
            (void)RkgPfPlan(&In, &Out);
            if (Out.Action == RKG_PFP_REPORT_DMA) {
              Count++;
              if (RkgPfFenceInRange(Out.Fence, Lc, Ls) == 0u || Out.Fence != Fn || Hw != 0u || Where != RKG_PFP_AT_HEAD) {
                Bad++;
              }
            } else if (Out.Fence != 0u) {
              Bad++;
            }
          }
        }
      }
    }
  }
  Check(Bad == 0u && Count != 0u, "扫描：%u 次输出类型 9 的号，全部满足 最后完成值 < 号 <= 最后提交值、只在软件调度的表头输出", Count);

  // 7. 断言：模型里提交、完成、抢占应答与重提交交替时，表头（最老的在队包）的号总是合规；被抢占移出队列的原号即使落在
  //    区间内，驱动也从不拿它当表头报（它在扣下项上，判定只给 RECORD_HELD）。
  memset(&M, 0, sizeof(M));
  Bad = 0;
  for (F = 1; F <= 400u; F++) {
    PfSubmit(&M, 3000u + F);
    if ((F % 3u) == 0u && M.N != 0u) {
      PfComplete(&M, M.Q[0]);                          // 表头完成
    }
    if ((F % 7u) == 0u && M.N != 0u) {
      Out = PfHead(&M, 0u, M.Q[0]);                     // 表头带故障：照判定报
      if (!PfReportValid(&M, &Out)) {
        Bad++;
      }
      PfComplete(&M, M.Q[0]);                          // 系统把它标为页错误，最后完成值置为它
    }
    if ((F % 11u) == 0u) {
      if (PfRecord(0u, RKG_PFP_AT_HELD) != RKG_PFP_RECORD_HELD) {
        Bad++;
      }
      PfPreemptAnswer(&M);                             // 扣下的包换新号重提交（下一轮的 PfSubmit）
    }
  }
  Check(Bad == 0u, "模型交替 400 次提交：表头故障项报出的号都在区间内且在队，扣下项一律不当场报");
}

// ---- 挂起请求记录：在途判据与固件确认上限（driver/suspack.h） ----

void
TestSuspAckPending (void)
{
  static const uint32_t Origins[] = { RKG_SUSP_SWAP, RKG_SUSP_ROTATE, RKG_SUSP_VM, RKG_SUSP_PREEMPT, RKG_SUSP_OS,
                                      RKG_SUSP_UNLINK };
  static const uint64_t Board[] = { 41226u, 80995u, 105883u, 111489u, 147442u, 255245u };
  uint32_t i, Ok;

  Section("suspend request record");

  Ok = 1u;
  for (i = 0; i < sizeof(Origins) / sizeof(Origins[0]); i++) {
    if (RkgSuspInFlight(Origins[i], 1u) != 1u || RkgSuspInFlight(Origins[i], 0u) != 0u) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u, "设想值：六种发起方各自已发出 → 在途；没发出（只置位）→ 不算在途");
  Check(RkgSuspInFlight(RKG_SUSP_PREEMPT, 1u) == 1u,   // 板上只记下"已发出"，发出时刻取任意非 0 值
        "开发板实测：组 5835（抢占的挂起已发出、等确认）→ 挂起在途");
  Check(RkgSuspInFlight(RKG_SUSP_OS, 0u) == 0u, "设想值：系统挂起推迟中（预留区不可达，SUSPEND 没有发出）→ 不算在途");
  Check(RkgSuspInFlight(0u, 0u) == 0u && RkgSuspInFlight(0u, 5u) == 0u, "设想值：没有发起方 → 不算在途（发出时刻是残值也不算）");
  Check(RkgSuspInFlight(RKG_SUSP_OS | RKG_SUSP_PREEMPT, 5u) == 1u && RkgSuspInFlight(0xFFFFFFFFu, 5u) == 1u,
        "设想值：多个发起方并入同一笔、全部位都置 → 在途");
  Check((RKG_SUSP_ROOM & (RKG_SUSP_PREEMPT | RKG_SUSP_OS | RKG_SUSP_UNLINK)) == 0u &&
        (RKG_SUSP_ROOM & RKG_SUSP_SWAP) != 0u && (RKG_SUSP_ROOM & RKG_SUSP_ROTATE) != 0u && (RKG_SUSP_ROOM & RKG_SUSP_VM) != 0u,
        "设想值：腾地方的三种发起方（换出、轮转、按 VM 换出）与其余三种不重叠");
  Check(RKG_CSG_SUSPEND_TIMEOUT_US == (uint64_t)(RKG_CSG_SUSPEND_FW_MS + RKG_CSG_SUSPEND_HOST_ADDED_MS) * 1000u &&
        RKG_CSG_SUSPEND_TIMEOUT_US == 4100000u, "固件确认上限 = kbase 的 4000 ms + 100 ms = 4100000 us");
  Ok = 1u;
  for (i = 0; i < sizeof(Board) / sizeof(Board[0]); i++) {
    if (Board[i] >= RKG_CSG_SUSPEND_TIMEOUT_US) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u, "开发板实测：41226、80995、105883、111489、147442、255245 us 都在固件确认上限内");
}

// ---- tiler OOM 回复前后的挂起暂缓（driver/suspack.h 的同名一节） ----
// 开发板实测：堆到上限（2 of 2 chunks 与 8 of 8 chunks，1 render pass in flight，0 fragment job pending；vt_start 28、vt_end 27、
// frag_end 27），驱动回 0 块。之后 116 µs、379 µs 发出的挂起恢复后组再无进展，1035 µs、2476 µs 发出的仍然继续；同一批里相邻
// 两次 TILER_OOM 最长相隔 12 ms；挂起确认最长 255245 µs。每次回 0 块之后 200 µs 挂起一次（诊断注入开关）时，暂缓行的现场是
// "incremental rendering after its no-chunk TILER_OOM reply is still running"（门铃已确认），第一次在 1233 µs 后以
// "TILER_OOM pending 0, job progress 1, doorbell pending 0" 放行，其后 7 次在 1099～4088 µs 后以 "TILER_OOM pending 1,
// job progress 0, doorbell pending 1" 放行。门铃没确认、回了新块、没回复过三种现场没有开发板读数，用设想值。
void
TestOomHold (void)
{
  static const uint64_t BoardSuspendUs[] = { 116u, 379u, 1035u, 2476u };
  static const uint64_t BoardReleasedUs[] = { 1233u, 1099u, 1708u, 2216u, 2668u, 3163u, 3603u, 4088u };
  RKG_OOM_HOLD_IN In;
  uint32_t        i, Bad, Ok;

  Section("KMD-SCH-SLOT-EVICT tiler OOM suspend hold");

  // 开发板实测的现场：回过 0 块、门铃已确认、作业没完成、固件还没再报 OOM
  memset(&In, 0, sizeof(In));
  In.Replied = 1u;
  In.NullReply = 1u;
  Check(RkgSuspOomWait(&In) == RKG_OOM_WAIT_IR,
        "[board] 回 0 块之后、门铃已确认、没再报 OOM、作业没完成 → 暂缓（原因只有增量渲染）");
  // 开发板实测的两种放行现场（放行行的三项原样）
  In.Progress = 1u;
  Check(RkgSuspOomWait(&In) == 0u, "[board] TILER_OOM pending 0, job progress 1, doorbell pending 0 → 放行（作业完成）");
  In.Progress = 0u;
  In.OomPending = 1u;
  In.DoorbellPending = 1u;
  Check(RkgSuspOomWait(&In) == 0u,
        "[board] TILER_OOM pending 1, job progress 0, doorbell pending 1 → 放行（固件再报 OOM；门铃位是处理这次事件时翻的）");
  In.OomPending = 0u;

  // 门铃没确认、回了新块、没回复过
  Check(RkgSuspOomWait(&In) == (RKG_OOM_WAIT_DOORBELL | RKG_OOM_WAIT_IR),
        "设想值：门铃没确认、回 0 块之后增量渲染没结束 → 两个原因都在");
  In.Progress = 1u;
  Check(RkgSuspOomWait(&In) == RKG_OOM_WAIT_DOORBELL, "设想值：作业完成过、门铃没确认 → 只等门铃");
  In.Progress = 0u;
  In.NullReply = 0u;
  Check(RkgSuspOomWait(&In) == RKG_OOM_WAIT_DOORBELL, "设想值：最近一次回复给了新块、门铃没确认 → 只等门铃");
  In.DoorbellPending = 0u;
  Check(RkgSuspOomWait(&In) == 0u, "设想值：最近一次回复给了新块、门铃已确认 → 不暂缓（堆还在长，不走增量渲染）");
  In.NullReply = 1u;
  In.Replied = 0u;
  In.DoorbellPending = 1u;
  Check(RkgSuspOomWait(&In) == 0u, "设想值：这条队列没有回复过 TILER_OOM → 不暂缓（门铃位是别的请求翻的）");

  // 五项输入的 32 种组合逐个核对：没回复过或又报了 TILER_OOM 时不暂缓；否则门铃没确认等门铃，回 0 块且作业没完成等增量渲染
  Ok = 1u;
  for (i = 0; i < 32u; i++) {
    uint32_t Want;

    In.Replied = i & 1u;
    In.NullReply = (i >> 1) & 1u;
    In.DoorbellPending = (i >> 2) & 1u;
    In.OomPending = (i >> 3) & 1u;
    In.Progress = (i >> 4) & 1u;
    Want = 0u;
    if (In.Replied != 0u && In.OomPending == 0u) {
      Want = ((In.DoorbellPending != 0u) ? RKG_OOM_WAIT_DOORBELL : 0u) |
             ((In.NullReply != 0u && In.Progress == 0u) ? RKG_OOM_WAIT_IR : 0u);
    }
    if (RkgSuspOomWait(&In) != Want) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u, "设想值：五项输入的 32 种组合都按规则得出原因");

  // 暂缓上限与动作
  Check(RkgSuspOomHoldAct(0u, 0u) == RKG_OOM_ACT_SEND && RkgSuspOomHoldAct(0u, 5000000u) == RKG_OOM_ACT_SEND,
        "设想值：没有原因 → 发出，与暂缓了多久无关");
  Ok = 1u;
  for (i = 0; i < sizeof(BoardSuspendUs) / sizeof(BoardSuspendUs[0]); i++) {
    if (RkgSuspOomHoldAct(RKG_OOM_WAIT_IR, BoardSuspendUs[i]) != RKG_OOM_ACT_HOLD) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u, "开发板实测：回复之后 116、379、1035、2476 µs 来的挂起都在上限之内 → 暂缓");
  Ok = 1u;
  for (i = 0; i < sizeof(BoardReleasedUs) / sizeof(BoardReleasedUs[0]); i++) {
    if (RkgSuspOomHoldAct(RKG_OOM_WAIT_IR, BoardReleasedUs[i]) != RKG_OOM_ACT_HOLD) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u, "开发板实测：1233、1099、1708、2216、2668、3163、3603、4088 µs 后按条件放行，此前一直暂缓，没有到上限");
  Check(RkgSuspOomHoldAct(RKG_OOM_WAIT_IR, 12000u) == RKG_OOM_ACT_HOLD,
        "开发板实测：同一批相邻两次 TILER_OOM 最长相隔 12 ms → 一次暂缓不到上限");
  Check(RkgSuspOomHoldAct(RKG_OOM_WAIT_IR, RKG_OOM_HOLD_CAP_US - 1u) == RKG_OOM_ACT_HOLD &&
        RkgSuspOomHoldAct(RKG_OOM_WAIT_DOORBELL, RKG_OOM_HOLD_CAP_US) == RKG_OOM_ACT_SEND_CAP,
        "边界：上限减 1 µs 仍暂缓，到上限照发");
  Check(RKG_OOM_HOLD_CAP_US + 255245u < 900000u,
        "开发板实测：暂缓上限 100000 µs 加最长的挂起确认 255245 µs 仍在 900000 µs 的回报期限内");

  // 挂起在途时不回复 TILER_OOM：判据就是 RkgSuspInFlight（group.c 的 RkgGroupProcessTilerOom）
  Check(RkgSuspInFlight(RKG_SUSP_TEST, 1u) == 1u && RkgSuspInFlight(RKG_SUSP_PREEMPT, 0u) == 0u && RkgSuspInFlight(0u, 0u) == 0u,
        "设想值：已发出的 SUSPEND 在途（不回复）；暂缓中只置了位、没发出的不算在途（照常回复）");

  // 抢占的确认期限扣掉暂缓
  Check(RkgSuspPreemptLimitAfterHold(900000u, 0u) == 900000u && RkgSuspPreemptLimitAfterHold(900000u, 12000u) == 888000u &&
        RkgSuspPreemptLimitAfterHold(900000u, RKG_OOM_HOLD_CAP_US) == 800000u &&
        RkgSuspPreemptLimitAfterHold(900000u, 900000u) == 0u && RkgSuspPreemptLimitAfterHold(900000u, 950000u) == 0u,
        "设想值：没暂缓 900000 µs；暂缓 12 ms（开发板上一个周期）剩 888000 µs；暂缓到上限剩 800000 µs；不够扣时为 0");

  // 抢占的回报期限取按请求算与按节点进展算的晚者（render.h：RKG_PREEMPT_ANSWER_LIMIT_US 900 ms、
  // RKG_PREEMPT_PROGRESS_LIMIT_US 1.7 s；时刻是 100 ns 计数，SentAt 取开发板内核日志 90911.293 s 的量级）
  {
    const uint64_t Sent = 909112930000ull;

    Check(RkgSuspPreemptAnswerUs(900000u, Sent, 0u, 1700000u) == 900000u,
          "节点还没报过进展：只按请求算，900000 µs");
    Check(RkgSuspPreemptAnswerUs(900000u, Sent, Sent - 500000u, 1700000u) == 1650000u &&
          RkgSuspPreemptAnswerUs(900000u, Sent, Sent, 1700000u) == 1700000u,
          "轮转抢占：进展在发出前 50 ms → 1650000 µs；进展就在发出时 → 1700000 µs（开发板 cts-rtp 上 900 ms 升级后仍在 2.17 s 才 TDR）");
    Check(RkgSuspPreemptAnswerUs(900000u, Sent, Sent + 1000000u, 1700000u) == 1800000u,
          "挂起在途时节点又有进展（发出后 100 ms）：截止时刻随进展后移，1800000 µs");
    Check(RkgSuspPreemptAnswerUs(900000u, Sent, Sent - 20000000u, 1700000u) == 900000u &&
          RkgSuspPreemptAnswerUs(900000u, Sent, Sent - 17000000u, 1700000u) == 900000u,
          "超时抢占：节点已 2.0 s 没有进展（系统在 TdrDelay 时发抢占）→ 按请求算 900000 µs；进展截止恰好到点也按请求算");
    Check(RkgSuspPreemptAnswerUs(900000u, Sent, Sent - 10000000u, 1700000u) == 900000u,
          "进展在发出前 1.0 s：按进展只剩 700000 µs，取按请求算的 900000 µs");
    Check(RkgSuspPreemptAnswerUs(RkgSuspPreemptLimitAfterHold(900000u, RKG_OOM_HOLD_CAP_US), Sent, Sent, 1700000u) ==
              1700000u &&
          RkgSuspPreemptAnswerUs(RkgSuspPreemptLimitAfterHold(900000u, RKG_OOM_HOLD_CAP_US), Sent, 0u, 1700000u) == 800000u,
          "暂缓到上限的请求：按进展算不受暂缓影响 1700000 µs；没有进展时仍是扣掉暂缓的 800000 µs");
    Check(RkgSuspLimitUs(RKG_SUSP_PREEMPT, RkgSuspPreemptAnswerUs(900000u, Sent, Sent, 1700000u)) == 1700000u &&
          RkgSuspLimitUs(RKG_SUSP_PREEMPT, RkgSuspPreemptAnswerUs(900000u, Sent, Sent + 40000000u, 1700000u)) ==
              RKG_CSG_SUSPEND_TIMEOUT_US,
          "固件确认上限 4100000 µs 仍是封顶：进展一直后移也不超过它");
  }

  // 诊断注入开关原值的归一
  Check(RkgSuspOomTestUs(0u, 200u, &Bad) == 0u && Bad == 0u && RkgSuspOomTestUs(1u, 0u, &Bad) == 0u && Bad == 0u &&
        RkgSuspOomTestUs(1u, 200u, &Bad) == 200u && Bad == 0u && RkgSuspOomTestUs(1u, RKG_OOM_TEST_US_MAX, &Bad) == 5000u &&
        Bad == 0u && RkgSuspOomTestUs(1u, RKG_OOM_TEST_US_MAX + 1u, &Bad) == 0u && Bad == 1u,
        "OomSuspendTestUs：没有 → 0（关）；0、200（开发板切片的取值）、5000 原样；5001 → 0 并要求写原因");
  Check((RKG_SUSP_TEST & (RKG_SUSP_SWAP | RKG_SUSP_ROTATE | RKG_SUSP_VM | RKG_SUSP_PREEMPT | RKG_SUSP_OS | RKG_SUSP_UNLINK)) == 0u &&
        (RKG_SUSP_ROOM & RKG_SUSP_TEST) == 0u && RkgSuspRequestPlan(0u, 0u, RKG_SUSP_TEST, 1u).WaitDelta == 0,
        "诊断注入开关的发起方 0x80 与其余六种不重叠，不算腾地方，也不加中途抢占的等待计数");
}

// ---- 挂起在途时不回复的 TILER_OOM 之后的去向（driver/suspack.h 的 RkgOomDropStep，只决定写哪一行诊断） ----
// 开发板实测：tiler-shrink 的 7 次不回复，组都回到挂起前的 CSG 6，恢复后 3～26 ms 固件
// 再报；ir-susp 的 1 次组从 CSG 1 换到 CSG 0 恢复，此后 4.4 s 没再报、环不动，系统复位。
void
TestOomDrop (void)
{
  uint32_t S;
  uint32_t Seen;

  Section("KMD-SCH-SLOT-EVICT tiler OOM not replied: what happens after the resume");

  // tiler-shrink 的现场：不回复 → 回槽 → 回槽后 3～26 ms 内固件再报（每轮查超时时 POLL 都还没到卡住的时长）
  S = RKG_OOM_DROP_NONE;
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_DROP, 0u) == RKG_OOM_DROP_LOG_NONE && S == RKG_OOM_DROP_OFF,
        "[board] 挂起在途不回复 → 记下（这一行由原有的 not replied 写）");
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_POLL, 0u) == RKG_OOM_DROP_LOG_NONE && S == RKG_OOM_DROP_OFF,
        "[board] 还没回槽时每轮的 POLL 不写");
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_BIND, 0u) == RKG_OOM_DROP_LOG_BACK && S == RKG_OOM_DROP_BACK,
        "[board] 第一次回槽 → 写新槽接口页的残留值");
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_POLL, 26000u) == RKG_OOM_DROP_LOG_NONE && S == RKG_OOM_DROP_BACK,
        "[board] 回槽 26 ms（开发板上最晚的一次再报）还不算卡住");
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_OOM, 0u) == RKG_OOM_DROP_LOG_RERAISED && S == RKG_OOM_DROP_NONE,
        "[board] 固件再报 TILER_OOM → 写再报，结束跟踪");
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_OOM, 0u) == RKG_OOM_DROP_LOG_NONE && S == RKG_OOM_DROP_NONE,
        "[board] 之后的 TILER_OOM 照常，不再写");

  // ir-susp 的现场：不回复 → 换槽回槽 → 抢占使组反复离槽、回槽 → 一直没再报、环不动 → 只写一次现场
  S = RKG_OOM_DROP_NONE;
  (void)RkgOomDropStep(&S, RKG_OOM_DROP_EV_DROP, 0u);
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_BIND, 0u) == RKG_OOM_DROP_LOG_BACK, "[board] ir-susp：从 CSG 1 换到 CSG 0 回槽 → 写残留值");
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_BIND, 0u) == RKG_OOM_DROP_LOG_NONE && S == RKG_OOM_DROP_BACK,
        "[board] ir-susp：之后 270 次抢占恢复不再写回槽行");
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_POLL, RKG_OOM_DROP_STALL_US - 1u) == RKG_OOM_DROP_LOG_NONE && S == RKG_OOM_DROP_BACK,
        "边界：回槽差 1 µs 满卡住时长 → 不写");
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_POLL, RKG_OOM_DROP_STALL_US) == RKG_OOM_DROP_LOG_STUCK && S == RKG_OOM_DROP_STUCK,
        "[board] ir-susp：回槽满卡住时长、没再报、环不动 → 写一次 CS 现场");
  Seen = 0u;
  Seen += RkgOomDropStep(&S, RKG_OOM_DROP_EV_POLL, 4400000u);
  Seen += RkgOomDropStep(&S, RKG_OOM_DROP_EV_BIND, 0u);
  Check(Seen == RKG_OOM_DROP_LOG_NONE && S == RKG_OOM_DROP_STUCK, "[board] ir-susp：到 4.4 s 复位之前不再重复写现场");
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_OOM, 0u) == RKG_OOM_DROP_LOG_RERAISED && S == RKG_OOM_DROP_NONE,
        "设想值：写过现场之后固件又报了 → 照样写再报");

  // 没再报但环前进了；没回槽之前的 OOM；没记下时的事件；又一次不回复把跟踪重来
  S = RKG_OOM_DROP_NONE;
  (void)RkgOomDropStep(&S, RKG_OOM_DROP_EV_DROP, 0u);
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_OOM, 0u) == RKG_OOM_DROP_LOG_NONE && S == RKG_OOM_DROP_OFF,
        "设想值：挂起还在途时又处理到 TILER_OOM（照样不回复）→ 不算再报");
  (void)RkgOomDropStep(&S, RKG_OOM_DROP_EV_BIND, 0u);
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_PROGRESS, 0u) == RKG_OOM_DROP_LOG_PROGRESS && S == RKG_OOM_DROP_NONE,
        "设想值：回槽之后没再报而环前进了 → 写一行并结束");
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_PROGRESS, 0u) == RKG_OOM_DROP_LOG_NONE &&
        RkgOomDropStep(&S, RKG_OOM_DROP_EV_BIND, 0u) == RKG_OOM_DROP_LOG_NONE &&
        RkgOomDropStep(&S, RKG_OOM_DROP_EV_POLL, 5000000u) == RKG_OOM_DROP_LOG_NONE && S == RKG_OOM_DROP_NONE,
        "设想值：没记下不回复的队列，任何事件都不写（诊断只跟不回复的那几次）");
  S = RKG_OOM_DROP_STUCK;
  Check(RkgOomDropStep(&S, RKG_OOM_DROP_EV_DROP, 0u) == RKG_OOM_DROP_LOG_NONE && S == RKG_OOM_DROP_OFF &&
        RkgOomDropStep(&S, RKG_OOM_DROP_EV_BIND, 0u) == RKG_OOM_DROP_LOG_BACK,
        "设想值：卡住之后又一次不回复 → 重新跟踪，下次回槽照写");
  Check(RKG_OOM_DROP_STALL_US > 26000u && RKG_OOM_DROP_STALL_US > 12000u && RKG_OOM_DROP_STALL_US < 2000000u,
        "卡住时长 100 ms：大于开发板上最晚的再报（26 ms）与增量渲染相邻两次 TILER_OOM 的最长间隔（12 ms），小于约 2 s 的系统复位");
}

// ---- 不回复过 TILER_OOM 的组回原槽（driver/suspack.h 的 RkgOomDropPickSlot；group.c 的 RkgGroupBindStartLocked 按它取槽） ----
// 槽占用取开发板日志里回槽前后的 fw prio reorder 行（8 个 CSG 槽）。换槽恢复的 3 次都卡住、系统复位；回原槽的都再报。
void
TestOomDropPickSlot (void)
{
  uint32_t Free;
  uint32_t Ok;
  int32_t  Want;
  int32_t  i;

  Section("KMD-SCH-SLOT-EVICT tiler OOM not replied: resume on the same CSG slot");

  // 开发板实测的 tiler-shrink c256k-max2-x64：组 4247 在 CSG 2 不回复后挂起，占用 0、1、3；新组 4248 先绑槽
  Free = 0xF4u;
  Check(RkgOomDropPickSlot(Free, -1, 0u) == 2, "[board] c256k-max2-x64：不预留时 4248 取编号最小的 CSG 2（板上就是这样，4247 随后落到 CSG 4、卡住）");
  Check(RkgOomDropPickSlot(Free, -1, 0x04u) == 4, "[board] c256k-max2-x64：CSG 2 为 4247 预留 → 4248 取 CSG 4");
  Check(RkgOomDropPickSlot(Free & ~0x10u, 2, 0u) == 2, "[board] c256k-max2-x64：4247 回原槽 CSG 2");
  Check(RkgOomDropPickSlot(0xF0u, 2, 0u) == 4, "[board] c256k-max2-x64：CSG 2 已被别的组占了才换槽（兜底，同板上的换槽）");

  // 开发板实测的 tiler-shrink c2m-max2-x64：4258 在 CSG 4、4257 在 CSG 3 先后挂起，占用 0、1、2；4258 先回槽
  Free = 0xF8u;
  Check(RkgOomDropPickSlot(Free, -1, 0u) == 3, "[board] c2m-max2-x64：不预留时 4258 取 CSG 3（4257 的原槽，板上就是这样）");
  Check(RkgOomDropPickSlot(Free, -1, 0x08u) == 4, "[board] c2m-max2-x64：CSG 3 为 4257 预留 → 4258 取 CSG 4");
  Check(RkgOomDropPickSlot(Free & ~0x10u, 3, 0u) == 3, "[board] c2m-max2-x64：4257 回原槽 CSG 3");

  // 开发板实测的 ir-susp：组 4105 在 CSG 1 不回复后挂起，占用 2～7，没有别的组等槽
  Check(RkgOomDropPickSlot(0x03u, -1, 0u) == 0, "[board] ir-susp：不看原槽时取 CSG 0（板上就是这样，换槽后卡住）");
  Check(RkgOomDropPickSlot(0x03u, 1, 0u) == 1, "[board] ir-susp：4105 回原槽 CSG 1");

  // 开发板实测的回原槽再报现场：原槽空着就回原槽
  Check(RkgOomDropPickSlot(0xF4u, 2, 0u) == 2 && RkgOomDropPickSlot(0xF8u, 3, 0u) == 3 && RkgOomDropPickSlot(0xF0u, 4, 0u) == 4,
        "[board] 回原槽的 CSG 2、3、4 空着时都取原槽");

  // 作为最后的处理与边界
  Check(RkgOomDropPickSlot(0x80u, -1, 0x80u) == 7, "设想值：空槽只剩被预留的 CSG 7 → 别的组照样取它，不卡在等槽");
  Check(RkgOomDropPickSlot(0xC0u, -1, 0x40u) == 7, "设想值：CSG 6 被预留、CSG 7 空着 → 取 CSG 7");
  Check(RkgOomDropPickSlot(0xC0u, 6, 0x80u) == 6, "设想值：两个组各预留一个槽 → 各回各的");
  Check(RkgOomDropPickSlot(0u, 2, 0u) == -1 && RkgOomDropPickSlot(0u, -1, 0x04u) == -1, "设想值：没有空槽 → -1（照常 BUSY）");
  Check(RkgOomDropPickSlot(0x10u, 40, 0u) == 4, "设想值：要回的槽号越界 → 不当原槽用");

  // 没有组不回复过 TILER_OOM 时与此前一样取编号最小的空槽：8 个槽的 256 种占用逐个核对
  Ok = 1u;
  for (Free = 0u; Free < 256u; Free++) {
    Want = -1;
    for (i = 0; i < 8; i++) {
      if ((Free & (1u << (uint32_t)i)) != 0u) {
        Want = i;
        break;
      }
    }
    if (RkgOomDropPickSlot(Free, -1, 0u) != Want) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u, "设想值：没有预留时 256 种占用都取编号最小的空槽（与改动前一样）");
}

// ---- 挂起请求的推进：发出 → 下一轮确认 → 离槽（driver/suspack.h 的五个判定与 engreset_calc.c 的 RkgErSuspendPlan） ----
// 一个槽的模型。group.c 的 RkgCsgSuspendRequestLocked、RkgSchedSuspendPollLocked、RkgCsgSuspendStepLocked 与
// RkgCsgSuspClearLocked 按同一组判定执行；这里按判定结果改模型，不模拟寄存器与日志。

void
SimRequest (SUSP_SIM *S, uint32_t Origin, uint32_t Send, uint64_t NowUs)
{
  RKG_SUSP_REQ_PLAN P = RkgSuspRequestPlan(S->Origin, S->SentAt, Origin, Send);

  S->Waits += P.WaitDelta;
  S->Origin = P.Origin;
  if (P.Write != 0u) {
    S->Writes++;
    S->SentAt = NowUs;
  }
}

static void
SimClear (SUSP_SIM *S)
{
  S->Waits += RkgSuspClearWaitDelta(S->Origin);
  S->Origin = 0u;
  S->SentAt = 0u;
  S->Present = 0u;
}

// 一轮。Acked = 固件已确认 SUSPEND；BadCs = 待处理的 CS 致命事件位图；TermAcked = 终止时 TERMINATE 得到确认。
// 返回 RkgSuspPollAct 的结果；STEP 时 *Plan 是 RkgErSuspendPlan 的判定。
uint32_t
SimRound (SUSP_SIM *S, uint64_t NowUs, uint32_t Usable, uint32_t Acked, uint32_t BadCs, uint32_t TermAcked, uint32_t *Plan)
{
  uint32_t             Act = RkgSuspPollAct(S->Present, S->Origin, S->SentAt, Usable);
  RKG_ER_SUSPEND_INPUT In;
  uint32_t             Acts;

  *Plan = 0xFFFFFFFFu;
  if (Act != RKG_SUSP_POLL_STEP) {
    return Act;
  }
  memset(&In, 0, sizeof(In));
  In.Status = (Acked != 0u) ? 0 : (int32_t)0xC00000B5;
  In.Acked = (Acked != 0u) ? RKG_ER_CSG_STATE_MASK : 0u;
  In.State = (Acked != 0u) ? RKG_ER_GROUP_SUSPENDED : RKG_ER_GROUP_ACTIVE;
  In.FatalCs = BadCs;
  In.WaitedUs = NowUs - S->SentAt;
  In.LimitUs = RkgSuspLimitUs(S->Origin, 900000u);    // render.h 的 RKG_PREEMPT_ANSWER_LIMIT_US
  *Plan = RkgErSuspendPlan(&In);
  Acts = RkgSuspStepActs(*Plan, In.State);
  if ((Acts & RKG_SUSP_DO_UNBIND) != 0u) {
    SimClear(S);
  }
  if ((Acts & RKG_SUSP_DO_REPORT) != 0u) {
    S->Reports++;
  }
  if ((Acts & RKG_SUSP_DO_ESCALATE) != 0u) {
    S->Escalates++;
  }
  if ((Acts & RKG_SUSP_DO_KILL) != 0u) {
    S->Kills++;
    if (S->Present != 0u && TermAcked != 0u) {       // 杀组路径：TERMINATE 确认后解绑、按发起方收尾
      SimClear(S);
      S->Reports++;
    }
  }
  return Act;
}

void
SimInit (SUSP_SIM *S)
{
  memset(S, 0, sizeof(*S));
  S->Present = 1u;
}

void
TestSuspRounds (void)
{
  // 三种腾地方的发起方：空闲换出、时间片轮转、按 VM 换出（VM 忙时 group.c 同时置轮转位）
  static const uint32_t Room[] = { RKG_SUSP_SWAP, RKG_SUSP_ROTATE, RKG_SUSP_VM, RKG_SUSP_VM | RKG_SUSP_ROTATE };
  static const char    *RoomName[] = { "swap", "rotate", "vm", "vm|rotate" };
  static const uint64_t Board[] = { 41226u, 80995u, 105883u, 111489u, 147442u, 255245u };
  SUSP_SIM S;
  uint32_t i, Plan, Act, Ok;

  Section("suspend request rounds");

  for (i = 0; i < sizeof(Room) / sizeof(Room[0]); i++) {
    uint32_t Act1, Plan1, Act2, Plan2;

    SimInit(&S);
    SimRequest(&S, Room[i], 1u, 1000u);              // 发出请求：立即返回
    Act1 = SimRound(&S, 2000u, 1u, 0u, 0u, 1u, &Plan1);   // 首次轮询：尚未确认
    Act2 = SimRound(&S, 1000u + 41226u, 1u, 1u, 0u, 1u, &Plan2);   // 再次轮询：确认（开发板实测 41226 us）
    Check(S.Writes == 1u && Act1 == RKG_SUSP_POLL_STEP && Plan1 == RKG_ER_SUSPEND_WAIT && Act2 == RKG_SUSP_POLL_STEP &&
          Plan2 == RKG_ER_SUSPEND_OK && S.Present == 0u && S.Origin == 0u && S.Reports == 1u && S.Kills == 0u && S.Waits == 0,
          "%s: SUSPEND written once, round 1 WAIT, round 2 acked after 41226 us -> off the slot, record cleared", RoomName[i]);
  }

  SimInit(&S);
  SimRequest(&S, RKG_SUSP_ROTATE, 1u, 1000u);
  SimRequest(&S, RKG_SUSP_PREEMPT, 1u, 1500u);         // 中途抢占并入在途的轮转请求
  SimRequest(&S, RKG_SUSP_PREEMPT, 1u, 1600u);         // 同一笔上再来一次抢占
  Check(S.Writes == 1u && S.SentAt == 1000u && S.Origin == (RKG_SUSP_ROTATE | RKG_SUSP_PREEMPT) && S.Waits == 1,
        "preempt merged into the rotate in flight: no second SUSPEND, the send time stays, the wait count is +1 once");
  (void)SimRound(&S, 1000u + 80995u, 1u, 1u, 0u, 1u, &Plan);
  Check(Plan == RKG_ER_SUSPEND_OK && S.Present == 0u && S.Waits == 0, "merged request acked after 80995 us -> wait count back to 0");

  SimInit(&S);
  SimRequest(&S, RKG_SUSP_PREEMPT, 1u, 1000u);
  (void)SimRound(&S, 3000u, 1u, 0u, 0x2u, 1u, &Plan);   // 没确认，CS 1 有待处理的致命事件
  Check(Plan == RKG_ER_SUSPEND_FATAL && S.Kills == 1u && S.Present == 0u && S.Waits == 0 && S.Reports == 1u,
        "preempt, CS fatal before the ack -> terminate this CSG, TERMINATE acked: wait count -1 once (back to 0)");

  SimInit(&S);
  SimRequest(&S, RKG_SUSP_PREEMPT, 1u, 1000u);
  (void)SimRound(&S, 3000u, 1u, 1u, 0x1u, 1u, &Plan);   // 挂起其实确认了，同时有致命事件
  Check(Plan == RKG_ER_SUSPEND_FATAL && S.Kills == 1u && S.Present == 0u && S.Waits == 0 && S.Reports == 1u,
        "preempt, acked with a CS fatal pending -> unbind first, then terminate bookkeeping off the slot: wait count -1 once");

  SimInit(&S);
  SimRequest(&S, RKG_SUSP_PREEMPT, 1u, 1000u);
  (void)SimRound(&S, 1000u + 899999u, 1u, 0u, 0u, 0u, &Plan);
  Ok = (Plan == RKG_ER_SUSPEND_WAIT) ? 1u : 0u;
  (void)SimRound(&S, 1000u + 900000u, 1u, 0u, 0u, 0u, &Plan);   // 到回报期限，TERMINATE 也没确认
  Check(Ok != 0u && Plan == RKG_ER_SUSPEND_ESCALATE && S.Escalates == 1u && S.Kills == 1u && S.Present == 1u && S.Waits == 1,
        "preempt not acked: WAIT at 899999 us, ESCALATE at the 900000 us answer limit; TERMINATE not acked -> record and "
        "wait count kept until the reset");
  SimClear(&S);                                        // 复位解绑
  Check(S.Waits == 0, "the reset unbinds the group -> wait count back to 0");

  SimInit(&S);
  SimRequest(&S, RKG_SUSP_ROTATE, 1u, 1000u);
  (void)SimRound(&S, 1000u + 4099999u, 1u, 0u, 0u, 1u, &Plan);
  Ok = (Plan == RKG_ER_SUSPEND_WAIT) ? 1u : 0u;
  (void)SimRound(&S, 1000u + 4100000u, 1u, 0u, 0u, 1u, &Plan);
  Check(Ok != 0u && Plan == RKG_ER_SUSPEND_ESCALATE && S.Kills == 1u && S.Present == 0u && S.Waits == 0,
        "rotate not acked: WAIT at 4099999 us, ESCALATE at the 4100000 us firmware limit; TERMINATE acked -> off the slot");

  SimInit(&S);
  SimRequest(&S, RKG_SUSP_SWAP, 1u, 1000u);
  Act = SimRound(&S, 5000u, 0u, 1u, 0u, 1u, &Plan);
  Check(Act == RKG_SUSP_POLL_HOLD && S.Present == 1u && S.Origin == RKG_SUSP_SWAP && S.Writes == 1u,
        "hardware not usable -> HOLD: the record is left for the reset, nothing written");

  SimInit(&S);
  SimRequest(&S, RKG_SUSP_OS, 0u, 1000u);              // 预留区不可达：系统挂起只置位
  Act = SimRound(&S, 5000u, 1u, 0u, 0u, 1u, &Plan);
  Ok = (Act == RKG_SUSP_POLL_DEFER && S.Writes == 0u && RkgSuspInFlight(S.Origin, S.SentAt) == 0u) ? 1u : 0u;
  SimRequest(&S, RKG_SUSP_PREEMPT, 1u, 6000u);         // 抢占来时发出这一笔
  Check(Ok != 0u && S.Writes == 1u && S.SentAt == 6000u && S.Waits == 1 &&
        RkgSuspPollAct(S.Present, S.Origin, S.SentAt, 1u) == RKG_SUSP_POLL_STEP,
        "deferred OS suspend: DEFER, not in flight; a preempt request sends it and the next round steps it");

  Check(RkgSuspPollAct(0u, RKG_SUSP_SWAP, 5u, 1u) == RKG_SUSP_POLL_NONE && RkgSuspPollAct(1u, 0u, 5u, 1u) == RKG_SUSP_POLL_NONE,
        "empty slot or no request -> NONE");

  Ok = 1u;
  for (i = 0; i < sizeof(Board) / sizeof(Board[0]); i++) {
    SimInit(&S);
    SimRequest(&S, RKG_SUSP_PREEMPT, 1u, 1000u);
    (void)SimRound(&S, 1000u + Board[i], 1u, 1u, 0u, 1u, &Plan);
    Ok &= (Plan == RKG_ER_SUSPEND_OK && S.Waits == 0 && S.Present == 0u) ? 1u : 0u;
  }
  Check(Ok != 0u, "开发板实测的六个确认时长（41226～255245 us）带抢占位都在 900 ms 回报期限内 -> OK，计数回 0");
}

// ---- 包中途挂起 → 恢复 → 再挂起不确认：时序与现场判读（driver/suspack.h 的 RkgSuspStuckVerdict） ----
// 开发板实测（停机交回时停设备，组 4101 在 CSG 0）：抢占 1972 的 SUSPEND 1926 us 确认、包中途扣下；
// 重提交认领后 RESUME（确认 443 us）；RESUME 之后 51 ms 抢占 1973 的 SUSPEND 907628 us 没有确认（上限 900000 us），TERMINATE
// 也不确认。读数：MMU_INT_RAWSTAT 00ff0000、GPU_FAULTSTATUS 0、AS0 FAULTSTATUS 0（引擎复位时的转储）；PMU 0x118 00000cae
//（硬复位之后读）；显示 IOMMU 组 0 STATUS 00000321、组 1 00000119（停机交回时读）。着色核与平铺器忙位图当时没有读，
// 0x50005 / 0x1（G610 的 4 个核与 1 个平铺器都在执行）与 0 / 0 两种是设想值；页错误、总线错误、PMU 空闲与显示 IOMMU 页错误
// 四种对照现场也是设想值。
void
TestSuspStuckAfterMidResume (void)
{
  SUSP_SIM          S;
  RKG_SUSP_STUCK_IN Board, In;
  uint64_t          Sent;
  uint32_t          Plan, Ok;

  Section("suspend stuck after a mid-packet resume");

  SimInit(&S);
  SimRequest(&S, RKG_SUSP_PREEMPT, 1u, 1000u);         // 抢占 1972
  (void)SimRound(&S, 1000u + 1926u, 1u, 1u, 0u, 1u, &Plan);
  Ok = (Plan == RKG_ER_SUSPEND_OK && S.Present == 0u && S.Origin == 0u && S.Waits == 0 && S.Reports == 1u) ? 1u : 0u;
  Check(Ok != 0u, "preempt 1972: acked after 1926 us -> off the slot, record cleared, wait count back to 0");

  SimInit(&S);                                         // 重提交认领、RESUME 回到 CSG 0：槽上的新记录为空
  Sent = 1000u + 1926u + 1435u + 51000u;               // 认领与 RESUME 共 1435 us（日志 3849.527261 -> 3849.529623 之后 51 ms）
  SimRequest(&S, RKG_SUSP_PREEMPT, 1u, Sent);          // 抢占 1973
  Ok = (S.Writes == 1u && S.SentAt == Sent && S.Waits == 1) ? 1u : 0u;
  (void)SimRound(&S, Sent + 899999u, 1u, 0u, 0u, 0u, &Plan);
  Ok &= (Plan == RKG_ER_SUSPEND_WAIT && S.Escalates == 0u) ? 1u : 0u;
  (void)SimRound(&S, Sent + 907628u, 1u, 0u, 0u, 0u, &Plan);
  Check(Ok != 0u && Plan == RKG_ER_SUSPEND_ESCALATE && S.Escalates == 1u && S.Kills == 1u && S.Present == 1u && S.Waits == 1 &&
        S.Reports == 0u,
        "preempt 1973 51 ms after the resume: SUSPEND written once, WAIT at 899999 us, ESCALATE at 907628 us (the stuck-state "
        "lines are written here); TERMINATE not acked -> group kept on the slot until the reset, no report");

  memset(&Board, 0, sizeof(Board));
  Board.MmuRawStat = 0x00ff0000u;
  Board.PmuIdleAck = 0x00000caeu;
  Board.VopMapped = 1u;
  Board.VopStatus[0] = 0x00000321u;
  Board.VopStatus[1] = 0x00000119u;
  Board.ShaderActive = 0x50005u;
  Board.TilerActive = 0x1u;
  Check((Board.MmuRawStat & RKG_SUSP_STUCK_MMU_PF_MASK) == 0u && RkgSuspStuckVerdict(&Board) == RKG_SUSP_STUCK_ENGINE_BUSY,
        "board readings: MMU_INT_RAWSTAT 00ff0000 has no page fault bit (bits 31:16 are AS command done), no fault, PMU GPU "
        "bit 0, vop_mmu fault bit 0 -> not FAULT; with the cores executing -> ENGINE_BUSY");
  In = Board;
  In.ShaderActive = 0u;
  In.TilerActive = 0u;
  Check(RkgSuspStuckVerdict(&In) == RKG_SUSP_STUCK_FW_SILENT,
        "same readings with the cores idle -> FW_SILENT (the firmware does not act on the request)");

  In = Board;
  In.AsFaultMask = 0x2u;                               // AS1 FAULTSTATUS 非 0
  Ok = (RkgSuspStuckVerdict(&In) == RKG_SUSP_STUCK_FAULT) ? 1u : 0u;
  In = Board;
  In.MmuRawStat = 0x00ff0002u;                         // AS1 页错误位
  Ok &= (RkgSuspStuckVerdict(&In) == RKG_SUSP_STUCK_FAULT) ? 1u : 0u;
  In = Board;
  In.GpuFaultStatus = 0x00001880u;                     // GPU_BUS_FAULT，JASID 有效、AS 1
  Ok &= (RkgSuspStuckVerdict(&In) == RKG_SUSP_STUCK_FAULT) ? 1u : 0u;
  Check(Ok != 0u, "AS1 FAULTSTATUS set, an AS1 page fault bit, or a GPU bus fault (exception 0x80) -> FAULT");

  In = Board;
  In.PmuIdleAck = 0x00000cafu;                         // GPU 位 bit0 = 1
  Ok = (RkgSuspStuckVerdict(&In) == RKG_SUSP_STUCK_BUS_IDLE) ? 1u : 0u;
  In = Board;
  In.VopStatus[0] = 0x00000323u;                       // 组 0 页错误位 bit1 = 1
  Ok &= (RkgSuspStuckVerdict(&In) == RKG_SUSP_STUCK_VOP_FAULT) ? 1u : 0u;
  In.VopMapped = 0u;                                   // 窗口没映射：读数无效，不判
  Ok &= (RkgSuspStuckVerdict(&In) == RKG_SUSP_STUCK_ENGINE_BUSY) ? 1u : 0u;
  Check(Ok != 0u, "PMU GPU idle ack -> BUS_IDLE; vop_mmu group 0 page fault -> VOP_FAULT, ignored when no window is mapped");

  In = Board;
  In.AsFaultMask = 0x2u;
  In.PmuIdleAck = 0x00000cafu;
  In.VopStatus[0] = 0x00000323u;
  Ok = (RkgSuspStuckVerdict(&In) == RKG_SUSP_STUCK_FAULT) ? 1u : 0u;
  In.AsFaultMask = 0u;
  Ok &= (RkgSuspStuckVerdict(&In) == RKG_SUSP_STUCK_BUS_IDLE) ? 1u : 0u;
  Check(Ok != 0u, "order: a latched GPU fault wins over PMU idle and the vop_mmu fault; PMU idle wins over the vop_mmu fault");
}

// 64 KiB 环第一次跨进第二个 4 KiB 页：开发板实测 glbench fill 的计算子队列（CS 2）在 seqno 32～35 报 CS_FATAL 0x48，
// 环位置 [0xF80, 0x1000)、[0x1000, 0x1080)（流 0x1E4080000+544、0x1E4060000+2416）与 [0x1080, 0x1100)、[0x1100, 0x1180)
// （流 0x1E4010000+544、0x1E3FF0000+2416），同步对象 0x202020（CS 2 = 0x202000 + 2 × 16）。取出点 0xF80 / 0x1080 是设想值：
// 按前一次提交的作业都已完成推算，日志里没有推入时的取出点。这里核对主机一侧：写环判定、跨页写入的位置与内容、第一页不被改动。
void
TestRingSecondPage (void)
{
  static CSF_U64 Ring[0x10000u / sizeof(CSF_U64)];
  static const struct {
    CSF_U64 Insert;
    CSF_U64 Extract;
    CSF_U64 Stream;
    CSF_U32 Size;
  } Jobs[4] = {
    { 0xF80u,  0xF80u,  0x1E4080000ull, 544u },
    { 0x1000u, 0xF80u,  0x1E4060000ull, 2416u },
    { 0x1080u, 0x1080u, 0x1E4010000ull, 544u },
    { 0x1100u, 0x1080u, 0x1E3FF0000ull, 2416u },
  };
  JS_PARAMS P;
  CSF_U64   Instrs[JS_INSTRS_PER_JOB];
  CSF_U64   Ins;
  CSF_U32   j, i, n;
  int       Same;

  Section("KMD-HWS-SUB-STAGE 64 KiB ring second page");
  memset(Ring, 0, sizeof(Ring));
  memset(&P, 0, sizeof(P));
  Check(JsParamsFromCsif(&P, 96u, 4u, 8u) == JS_OK, "CSIF 96/4/8（本板）→ 参数可用");
  // 前 31 个作业占满 [0, 0xF80)，内容用作业序号标记，用来核对跨页写入不碰第一页
  for (i = 0u; i < 0xF80u / sizeof(CSF_U64); i++) {
    Ring[i] = 0xC0DE000000000000ull | i;
  }
  for (j = 0u; j < 4u; j++) {
    Check(RkgHwqRingPlan(0x10000u, Jobs[j].Insert, Jobs[j].Extract, JS_JOB_BYTES) == RKG_HWQ_RING_WRITE,
          "seqno %u 插入点 0x%llx（开发板实测）、取出点 0x%llx（设想值）→ 写环", 32u + j, (unsigned long long)Jobs[j].Insert,
          (unsigned long long)Jobs[j].Extract);
    P.LatestFlush = 0u;
    P.CsStart = Jobs[j].Stream;
    P.CsSize = Jobs[j].Size;
    P.SyncAddr = 0x202020ull;
    n = JsPrepare(&P, Instrs);
    Check(n == JS_INSTRS_PER_JOB, "每个作业 %u 条（含补齐）", n);
    Ins = JsRingWrite(Ring, 0x10000u, Jobs[j].Insert, Instrs, n);
    Check(Ins == Jobs[j].Insert + JS_JOB_BYTES, "[board] seqno %u 写完插入点 0x%llx", 32u + j, (unsigned long long)Ins);
    Same = 1;
    for (i = 0u; i < JS_INSTRS_PER_JOB; i++) {
      if (Ring[Jobs[j].Insert / sizeof(CSF_U64) + i] != Instrs[i]) {
        Same = 0;
      }
    }
    Check(Same, "[board] seqno %u 的 16 条写在环内偏移 [0x%llx, 0x%llx)，与 JsPrepare 的输出逐条相同", 32u + j,
          (unsigned long long)Jobs[j].Insert, (unsigned long long)(Jobs[j].Insert + JS_JOB_BYTES));
    Check((Ring[Jobs[j].Insert / sizeof(CSF_U64) + 2u] & 0xFFFFFFFFFFFFull) == Jobs[j].Stream &&
            (Ring[Jobs[j].Insert / sizeof(CSF_U64) + 2u] >> 56) == 1u,
          "[board] seqno %u 的 MOV48 立即数是流地址 0x%llx（CALL 的目标）", 32u + j, (unsigned long long)Jobs[j].Stream);
  }
  Same = 1;
  for (i = 0u; i < 0xF80u / sizeof(CSF_U64); i++) {
    if (Ring[i] != (0xC0DE000000000000ull | i)) {
      Same = 0;
    }
  }
  Check(Same && Ring[0x1180u / sizeof(CSF_U64)] == 0u, "第一页 [0, 0xF80) 不变，0x1180 之后仍为 0：不按 4 KiB 回绕");
}

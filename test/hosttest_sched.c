// hosttest_sched.c：预留区可达挂起门、系统挂起推迟判定、硬件队列提交的核对与返回值、ResetHwEngine 的卡住项判定、写环前
// 环空间判定（硬件队列与软件调度共用）、挂起等确认的槽的共用判据，以及 CSG 请求超时那一刻的现场判读
//（RkgErCsgAckVerdict：已应答 / 门铃没被取走 / 门铃取走而状态域没变 / 事件位没取走 / 引擎不在）的主机自测。
// 文档：KMD-SCH-SLOT-EVICT、KMD-HWS-SUSP-CTX、KMD-HWS-SUSP-ENG、KMD-HWS-SUB-STAGE、KMD-HWS-SUB-FENCE、KMD-SCH-RING-PUSH、KMD-SCH-PRMT、KMD-RCV-DET、KMD-RCV-PF、KMD-RCV-TDR、KMD-MEM-KBUF、KMD-SCH-RING-JSEQ、KMD-HWS-SUB-KFEN、KMD-HWS-SUB-SYS、KMD-HWS-SUSP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 被测函数与内核共用 driver/resvlink.h、driver/suspack.h、driver/preemptplan.h、driver/pfplan.h、driver/pwrsave.h、
// driver/hwq_calc.c、driver/jobseq.c、driver/engreset_calc.c、driver/pfscene_calc.c、driver/killplan.h 与 driver/jobtimeout.h。
// 开发板实测的输入：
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
// - 硬件调度下运行时交给应用硬件队列的呈现提交：入参与私有数据头的原值写在 ScBoard（TestSubmitCheck）；这一笔被拒之后
//   系统反复调 ResetHwEngine 时那条队列的现场写在 TestHangPlan 开头。
// - 环未写满（插入点 − 取出点小于环长）也会出错：内核日志 stays queued 行的插入点与取出点（TestRingJobStart 的三张表）。
//   取出点落在作业中间（0x8、0x28、0x30、0x48、0x88、0xA8 等），插入点 − 取出点所在作业的起点 = 0x1000 的 11 行之后
//   该组都报 CS_FATAL 0x40，只有一行（组 4183，插入点 0x1000、取出点 0x48）没有出错；这个差值为 0xF80 的 7 行之后都
//   没有出错。另有组 4125、4126 写了 [0xF80, 0x1000) 后出错、计数器为 0，取出点在第 1 个作业中间。
// - 64 KiB 环第一次跨进第二页（TestRingSecondPage）：glbench fill 计算子队列 CS 2 的 seqno 32～35，环位置 [0xF80, 0x1180)，
//   四条流 0x1E4080000+544、0x1E4060000+2416、0x1E4010000+544、0x1E3FF0000+2416，同步对象 0x202020；取出点 0xF80、0x1080
//   是按"上一次提交的作业都已完成"推算的设想值（日志里没有推入时的取出点）。
// - 跨组按提交号写环（TestOrderGate）：vkswap 的 scRGB 交换链出现回退的一例，dwm 的 47145 还没做完时应用的拷贝 47146
//   交进内核并在另一个 CSG 槽上执行；随后 47146 被包中挂起扣下，dwm 的 47147、47148 执行。组号与其余情形是设想值。
// - 映射变更表（TestPfsHistFind）：同一组出错前四次叶级更新的区间、分配序号 #7100 / #7104 与时刻，出错地址 0x1CE98024B00；
//   MOVE48 目标（TestPfsMov48Targets）：seqno 33 的流 0x1E4060000+2416、同步对象 0x202020，CSIF 96/4/8。
// - 子队列上下文与时间戳链（TestPfsChains）：另一次出错（fence 49110 seqno 35）转储里的初始化流、2416 字节的用户流、
//   两个时间戳查询节点 0x1E3FE0000 / 0x1E3FE0B78 出错时的内容与上下文 0x1FFFDE580。
// - 片元一侧的诊断记录（TestPfsFragDiag）：W 模式出错时报 CS 致命错误的计算子队列 CS 2，初始化流装入的上下文
//   0x1FFFDA500、它的第一个字（同步对象数组）0x1FFFDA000，按上下文基址加 0x100 读到的全零行。
// - 平铺器上下文的取证读法（TestPfsTilerCtx）：计算子队列 CS 2 的初始化流（同上）不给平铺器上下文；出错地址
//   0x10463000000 当作 Polygon List、增长块 0x800000 之后的 0x800040 当作写进块里的 Polygon List。流里的 MOVE48、
//   上下文与帧缓冲描述符的地址和其余字段是按 v10.xml 编出的设想值。
// - Polygon List 的地址与多边形列表区（TestPfsPlistScan）：两次页错误现场 cs1 平铺器上下文字 0～13 的原文
//   00080000009f5480 …（D）与 00080000007e4680 …（P），completed 0x800200 / 0x600200；分类用的字与堆描述符是设想值。
//   当前块一类用开发板实测的 D 段堆描述符原文（base 600000 bottom 731b40 top 7bc800）。
// - 出错地址的来源（TestPfsPlistSource）：开发板实测的 D、P 两段 cs1 的 polygon list +0/+40 两行原文
//   （e40001d898041c86 3f00010463800000 …、e40001d8980350fe …）、出错地址 0x1CE98041680 / 0x1CE98034B00、completed
//   0x800200 → 0x400200 与 0x400200 → 0x600200、块头 next 原文 0000000000400200 / 0000000000600200、堆描述符 base
//   0x600000 / 0x800000。Polygon List 之下的记录（D 的 e40001ce980416d2）是按两行原文的步长往回推的推算值。
// - 页错误状态字的解码（TestPfsFaultDecode）：四个状态字 006002c0、046002c0、206002c0、246002c0，核编号 0、2、16、18，
//   请求者 6，读访问，级别 0。现场扫描的值匹配（TestPfsScan）与哨兵（TestPfsPoison）用九个实测的出错地址；匹配窗口的
//   边界、块序号 41 与池号是设想值。
// - 硬件调度下作业超时的改判（TestJobTimeoutHwsProbe）：vkd3d 的 test_raytracing_huge_dispatch（HwSch 1）里组 5044 有 6 个
//   队列，未完成 38、空闲 07、阻塞 18；CS 3、CS 4 blocked reason 3、scoreboards 0；CS 5 blocked reason 1、scoreboards 00000033；
//   CSG status_ep_cur 00000004；CS 3 的截止时间 121615809470（100 ns）到期杀组。深递归光追的挂起确认最长 802 ms。CS 5 自己
//   超时、探测不确认、执行的 CS 做完之后的现场与挂起门不开是设想值。
// - 队列号复用（TestSyncobjReuse）：同步对象 0x202020 的槽在旧队列完成 3 个作业之后留着序号 3，新队列的第 1 个作业
//   不得被判为完成；槽归零之后才按序号判。
// - tiler OOM 回复前后的挂起暂缓（TestOomHold）：堆到上限（2 of 2 与 8 of 8 chunks，vt_start 28、vt_end 27、frag_end 27）时
//   回 0 块；回复之后 116、379 µs 发出的挂起恢复后再无进展，1035、2476 µs 的仍然继续；同一批相邻两次 TILER_OOM 最长相隔
//   12 ms；挂起确认最长 255245 µs。回复之后 200 µs 挂起一次时暂缓的放行读数：第一次 1233 µs 后"TILER_OOM pending 0，
//   job progress 1，doorbell pending 0"，其后 1099～4088 µs 后"TILER_OOM pending 1，job progress 0，doorbell pending 1"。
//   门铃没确认、回了新块、没回复过三种现场没有开发板读数，用设想值。
// - ResetHwEngine 收尾受害组时的进度栅栏（TestResetHold）：组 4106 CSG 2 的三条硬件队列 cs 3/4/5，栅栏
//   FFFFF70BA38A00C0、FFFFF70BA38A0140、FFFFF70BA38A01C0 复位前为 4、4、7，两笔带错（0xc00000b5）退役的作业为 5、6、
//   5、6、8、9。作废失败、队列已拆、乱序与表满是设想值。
// - 驱动杀组之后的进度栅栏（TestKillHold）：作业超时杀掉的组 4111 CSG 4 的三条硬件队列 cs 3/4/5，栅栏
//   FFFFF702B49C00C0、FFFFF702B49C0140、FFFFF702B49C01C0 杀组前为 4、4、7，两笔带错（0xc00000b5）退役的作业为 5、6、5、6、
//   8、9。杀组之后的提交、作废之前拆队列与取受害表之后才被杀是设想值。
// - 引擎复位窗口里的挂起完成与硬件队列页错误（TestResetWindowSysGated）：没有组的上下文挂起与在槽组挂起的挂起栅栏 1；组 4114 的运行时上下文句柄 FFFF930486294E30、驱动句柄 FFFF930487573140；组 4103 CSG 3 CS 1 的硬件队列 FFFFC20006632F30 的进度栅栏 2044。窗口里连续两笔页错误的第二笔进度值 2045 是设想值。
// 系统挂起推迟的 Active、Mapped、Resumed 八种组合是设想值，用于固定四行规则与优先级。环空间的设想值：取出点停在
// 作业边界（128 × 已完成数，开发板只给出已完成数）或作业中途（SYNC_ADD64 之后的 0x58、作业末尾的 0x78）、跨环尾的
// 插入点、64 KiB 环、不合格的环长、偏移与对齐，以及插入点 0～0x3000、取出点按 8 字节步进的逐值扫描。
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "resvlink.h"
#include "suspack.h"
#include "preemptplan.h"
#include "pfplan.h"            // 页错误记到哪里、何时上报、报哪个号（RkgPfPlan）
#include "pwrsave.h"          // 退役表一批的上报顺序（RkgPsRetireReportPlan，抢占应答前报出的完成值）
#include "hwq.h"
#include "hwq_calc.h"         // 引擎复位窗口里的上报判定（RkgHwqWinPlan / RkgHwqWinResume）
#include "jobseq.h"
#include "pfscene.h"           // 映射变更表的查表、MOVE48 目标、时间戳链与节点邻近的行（RkgPfs*）
#include "killplan.h"          // 杀组之后的上报判定（RkgKillReportPlan）
#include "engreset.h"         // CSG 请求超时那一刻的判读（RkgErCsgAckVerdict）
#include "jobtimeout.h"        // 硬件调度下作业超时到期的改判（RkgJobTimeoutExpiryPlan）与离槽、回槽的剩余超时

static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
static char        gSummary[64][96];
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
    snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-44s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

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

static void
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

static void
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

static void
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

static void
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
static void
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
static void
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

static void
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

static void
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
static void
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
static void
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
static void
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

typedef struct _SUSP_SIM {
  uint32_t Present;      // 槽上有组
  uint32_t Origin;       // 记录的发起方位图
  uint64_t SentAt;       // 发出时刻（µs）；0 = 没发出
  int32_t  Waits;        // PreemptSuspWaits
  uint32_t Writes;       // 写 SUSPEND 的次数
  uint32_t Reports;      // 解绑后按发起方收尾的次数
  uint32_t Kills;        // 终止这个 CSG 的次数
  uint32_t Escalates;    // 升级的次数
} SUSP_SIM;

static void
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
static uint32_t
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

static void
SimInit (SUSP_SIM *S)
{
  memset(S, 0, sizeof(*S));
  S->Present = 1u;
}

static void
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
static void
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

// ---- 硬件队列提交的核对：运行时交来的呈现记录与用户态提交（driver/hwq_calc.c 的 RkgHwqSubmitCheck） ----

// 开发板实测（硬件调度打开，d3d11probe 的第一次 Present）：DxgkDdiPresent 写了一帧拷贝记录，运行时把它交给应用的
// 硬件队列，入参与私有数据头的原值如下。
#define SC_BOARD_DMA    0x800000011000ull
#define SC_BOARD_FENCE  0xFFFFC1057E810180ull

static void
ScBoard (RKG_HWQ_SUB_INPUT *In)
{
  memset(In, 0, sizeof(*In));
  In->SubmitFlags = 0x2u;                                  // arg flags 0x2
  In->PrivLen = 336u;                                      // private 336 bytes
  In->DmaVa = SC_BOARD_DMA;                                // dma 800000011000+32
  In->DmaSize = 32u;
  In->PrivMagic = 0x534B4752u;                             // magic 534b4752
  In->PrivVersion = 1u;                                    // version 1
  In->PrivFlags = 0x2u;                                    // priv flags 2
  In->PrivQueueCount = 1u;                                 // queues 1
  In->PrivStreamAddr = SC_BOARD_DMA;                       // stream 800000011000+32
  In->PrivStreamSize = 32u;
  In->PrivLatestFlush = 0u;                                // flush 0
  In->FenceCpuVa = SC_BOARD_FENCE;                         // fence cpu FFFFC1057E810180
  In->FenceId = 1u;                                        // id 1
}

static uint32_t
ScRun (const RKG_HWQ_SUB_INPUT *In, RKG_HWQ_SUB_PLAN *Out)
{
  memset(Out, 0xA5, sizeof(*Out));                       // 收与拒都必须把输出写全
  return RkgHwqSubmitCheck(In, Out);
}

static void
TestSubmitCheck (void)
{
  // DXGK_SUBMITCOMMANDFLAGS 的九个具名位与保留位（shared/d3dkmddi.h 的 _DXGK_SUBMITCOMMANDFLAGS），逐位单独输入。
  static const uint32_t Bits[10] = { 0x1u, 0x2u, 0x4u, 0x8u, 0x10u, 0x20u, 0x40u, 0x80u, 0x100u, 0x80000000u };
  static const char    *BitNames[10] = { "Paging", "Present", "RedirectedPresent", "NullRendering", "Flip", "FlipWithNoWait",
                                         "ContextSwitch", "Resubmission", "VirtualMachineData", "Reserved bit31" };
  static const uint32_t BitTakes[10] = { 0u, 1u, 1u, 0u, 1u, 1u, 0u, 0u, 0u, 0u };
  RKG_HWQ_SUB_INPUT In;
  RKG_HWQ_SUB_PLAN  P;
  uint32_t          R, i, Ok;

  Section("KMD-HWS-SUB-STAGE submit check");

  ScBoard(&In);
  R = ScRun(&In, &P);
  Check(R == RKG_HWQ_SUB_R_OK && P.Action == RKG_HWQ_SUB_A_ACCEPT && P.Flags == RKG_SUB_F_PRESENT_BLT && P.LatestFlush == 0u,
        "开发板实测：arg flags 0x2、私有数据 336 字节、'SKGR' 版本 1、priv flags 0x2、1 个队列、流 800000011000+32 与 DMA 一致、"
        "flush 0、栅栏 id 1 → 放行，按内核写的呈现记录收（原因 %u）", R);
  R = RkgHwqSubmitPlan(In.DmaVa, In.DmaSize, In.PrivLen, In.PrivMagic, In.PrivVersion, In.PrivFlags, In.PrivQueueCount,
                       In.PrivStreamAddr, In.PrivStreamSize, In.PrivLatestFlush, In.FenceCpuVa, In.FenceId, &P);
  Check(R == RKG_HWQ_SUB_R_PRIV_PRESENT && P.Action == RKG_HWQ_SUB_A_REJECT && P.Flags == 0u,
        "开发板实测的同一份私有数据，不带入参 Flags 的写法（按 Flags.Value = 0 判）→ 拒绝：呈现记录要入参带 Present 一类的位");

  Ok = 1u;
  for (i = 0u; i < 10u; i++) {
    ScBoard(&In);
    In.SubmitFlags = Bits[i];
    R = ScRun(&In, &P);
    if (BitTakes[i] != 0u) {
      Ok &= (R == RKG_HWQ_SUB_R_OK && P.Flags == RKG_SUB_F_PRESENT_BLT) ? 1u : 0u;
    } else {
      Ok &= (R == RKG_HWQ_SUB_R_PRIV_PRESENT && P.Action == RKG_HWQ_SUB_A_REJECT && P.Flags == 0u) ? 1u : 0u;
    }
    if (Ok == 0u) {
      printf("       first mismatch: submit flags only %s (0x%x) -> reason %u\n", BitNames[i], Bits[i], R);
      break;
    }
  }
  Check(Ok != 0u, "SDK 枚举逐位：呈现记录只在 Present、RedirectedPresent、Flip、FlipWithNoWait 之一时放行，"
                  "Paging、NullRendering、ContextSwitch、Resubmission、VirtualMachineData 与保留位单独出现时拒绝");
  ScBoard(&In);
  In.SubmitFlags = 0x2u | 0x80u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_OK, "设想值：Present 位与 Resubmission 位同时置 → 放行");
  ScBoard(&In);
  In.SubmitFlags = 0u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_PRESENT, "设想值：私有数据带 RKG_SUB_F_PRESENT_BLT、入参 Flags 0（用户态提交的形状）→ 拒绝");

  // 用户态提交照现行规则：Flags 只许 0。开发板实测的用户态提交是 dma 183000+464、arg flags 0x0、flush 0；私有数据长度
  // 日志里没有写，按用户态驱动写的头加一个队列项（56 字节）设想。
  ScBoard(&In);
  In.SubmitFlags = 0u;
  In.PrivLen = RKG_HWQ_SUB_PRIV_BYTES;
  In.DmaVa = In.PrivStreamAddr = 0x183000u;
  In.DmaSize = In.PrivStreamSize = 464u;
  In.PrivFlags = 0u;
  In.FenceId = 3u;
  R = ScRun(&In, &P);
  Check(R == RKG_HWQ_SUB_R_OK && P.Flags == 0u, "开发板实测的用户态提交（dma 183000+464、flags 0x0、flush 0、栅栏 id 3）→ 放行，按用户态提交收");
  In.SubmitFlags = 0x2u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_OK && P.Flags == 0u, "设想值：私有数据 Flags 0、入参带 Present 位 → 照用户态规则放行");
  In.SubmitFlags = 0u;
  In.PrivLen = 0u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_OK && P.Flags == 0u && P.LatestFlush == 0u, "设想值：没有私有数据 → 放行，不核字段");
  In.PrivLen = RKG_HWQ_SUB_PRIV_BYTES;
  In.PrivFlags = RKG_SUB_F_EMPTY_SYNC;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FIELDS, "设想值：用户态提交带 RKG_SUB_F_EMPTY_SYNC → 拒绝（硬件队列不收空流同步）");
  In.SubmitFlags = 0x2u;
  In.PrivFlags = RKG_SUB_F_EMPTY_SYNC | RKG_SUB_F_PRESENT_BLT;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FIELDS, "设想值：两位同置、入参带 Present 位 → 拒绝");
  In.PrivFlags = 0x8000u | RKG_SUB_F_PRESENT_BLT;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FIELDS, "设想值：呈现记录另带未定义的位 0x8000 → 拒绝");

  // 呈现记录的字段核对与用户态提交相同。
  ScBoard(&In);
  In.PrivStreamAddr = SC_BOARD_DMA + 64u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：呈现记录的流地址与 DMA 入参不同 → 拒绝");
  ScBoard(&In);
  In.DmaSize = 96u;                                        // 运行时若按指令加参数块的总占用提交
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：DMA 长度 96（指令加参数块）、记录的流长度 32 → 拒绝");
  ScBoard(&In);
  In.PrivStreamSize = 64u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：记录的流长度 64、DMA 长度 32 → 拒绝");
  ScBoard(&In);
  R = ScRun(&In, &P);
  Check(R == RKG_HWQ_SUB_R_OK && P.StreamAddr == SC_BOARD_DMA && P.StreamSize == 32u,
        "开发板实测（参数块在指令之后的旧布局，流 = DMA 800000011000+32）→ 作业执行 800000011000+32");

  // 参数块在 DMA 开头的布局（dispout_pblt.c）：一个子矩形 = 64 字节参数块 + 32 字节指令，Present 前移 96；
  // SignalMonitoredFence 再追加 96 字节写值指令，记录的流长度加到 128，运行时按 192 提交。DMA 地址取开发板实测值。
  ScBoard(&In);
  In.DmaSize = 96u;
  In.PrivStreamAddr = SC_BOARD_DMA + 64u;
  In.PrivStreamSize = 32u;
  R = ScRun(&In, &P);
  Check(R == RKG_HWQ_SUB_R_OK && P.Flags == RKG_SUB_F_PRESENT_BLT && P.StreamAddr == SC_BOARD_DMA + 64u && P.StreamSize == 32u,
        "设想值：DMA 96、流 +64 长 32（没有追加写值指令）→ 放行，作业执行 +64 起的 32 字节（原因 %u）", R);
  In.DmaSize = 192u;
  In.PrivStreamSize = 128u;
  R = ScRun(&In, &P);
  Check(R == RKG_HWQ_SUB_R_OK && P.StreamAddr == SC_BOARD_DMA + 64u && P.StreamSize == 128u,
        "设想值：DMA 192、流 +64 长 128（加长了 96 字节写值指令）→ 放行，作业执行 +64 起的 128 字节（原因 %u）", R);
  In.DmaSize = 576u + 96u;
  In.PrivStreamAddr = SC_BOARD_DMA + 384u;
  In.PrivStreamSize = 192u + 96u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_OK && P.StreamSize == 288u,
        "设想值：六个子矩形（参数 384 + 指令 192）加写值 96 → 放行");
  In.PrivStreamSize = 192u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM && P.StreamAddr == 0u && P.StreamSize == 0u,
        "设想值：DMA 比流的末尾多 96 字节（追加了指令却没加长记录）→ 拒绝，不给执行范围");
  ScBoard(&In);
  In.DmaSize = 96u;
  In.PrivStreamAddr = SC_BOARD_DMA + 32u;
  In.PrivStreamSize = 64u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：流地址 +32（不 64 字节对齐）、末尾对上 → 拒绝");
  In.PrivStreamAddr = SC_BOARD_DMA - 64u;
  In.PrivStreamSize = 160u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：流从 DMA 缓冲之前起 → 拒绝");
  In.PrivStreamAddr = SC_BOARD_DMA + 128u;
  In.PrivStreamSize = 0u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：流地址 = DMA 末尾之后、长度 0 → 拒绝");
  In.PrivStreamAddr = SC_BOARD_DMA + 64u;
  In.PrivStreamSize = 28u;
  In.DmaSize = 92u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_DMA_SIZE, "设想值：DMA 92（不是 8 的倍数）→ 先按 DMA 长度拒绝");
  ScBoard(&In);
  In.SubmitFlags = 0u;
  In.PrivFlags = 0u;
  In.DmaSize = 96u;
  In.PrivStreamAddr = SC_BOARD_DMA + 64u;
  In.PrivStreamSize = 32u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：用户态提交照旧要求流与 DMA 一致，偏移 64 的流 → 拒绝");
  ScBoard(&In);
  In.PrivLen = RKG_HWQ_SUB_PRIV_BYTES - 1u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_SHORT, "设想值：呈现记录的私有数据 55 字节（短于头加一个队列项）→ 拒绝");
  In.PrivLen = 16u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_SHORT, "设想值：私有数据只有 16 字节的头 → 拒绝");
  In.PrivLen = RKG_HWQ_SUB_PRIV_BYTES;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_OK, "设想值：私有数据正好 56 字节 → 放行");
  ScBoard(&In);
  In.PrivQueueCount = 2u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_QUEUE, "设想值：呈现记录 2 个队列项 → 拒绝");
  ScBoard(&In);
  In.PrivLatestFlush = 0x01000000u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FLUSH, "设想值：LatestFlush 的 bit24 置位 → 拒绝");
  ScBoard(&In);
  In.PrivVersion = 2u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FIELDS, "设想值：记录版本 2 → 拒绝");
  ScBoard(&In);
  In.PrivMagic = 0x544C4244u;                              // 'DBLT'：GDI 路线的 blt/fill 记录
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FIELDS, "设想值：私有数据头是 GDI 路线的 'DBLT' 记录 → 拒绝");
  ScBoard(&In);
  In.FenceId = 0u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_FENCE_ID && P.Flags == 0u, "设想值：呈现记录合格、进度栅栏号 0 → 拒绝，Flags 不带出");
  ScBoard(&In);
  In.FenceCpuVa = SC_BOARD_FENCE + 4u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_FENCE_VA && P.Flags == 0u, "设想值：栅栏地址不 8 字节对齐 → 拒绝");
  Check(RkgHwqSubmitCheck(NULL, &P) == RKG_HWQ_SUB_R_OK && RkgHwqSubmitCheck(&In, NULL) == RKG_HWQ_SUB_R_OK,
        "设想值：入参或输出为空 → 回 0，不访问");
  Check(strcmp(RkgHwqSubReasonName(RKG_HWQ_SUB_R_PRIV_PRESENT), "?") != 0 && strcmp(RkgHwqSubReasonName(RKG_HWQ_SUB_R_COUNT), "?") == 0,
        "原因名：新原因有英文名，越界值回 \"?\"");

  // 返回给系统的状态：dxgkrnl 的包装函数认可 0、0xC0000002、0xC000000D；dxgmms2 对 0xC0000002 什么都不做（进度栅栏
  // 永远不到），对其余失败把设备标成出错并替已交出的提交写进度栅栏。
  Check(RkgHwqSubmitReturn((int32_t)0xC000000Du) == (int32_t)0xC000000Du,
        "开发板实测：内部状态 0xc000000d（核对拒绝）→ 原样回 STATUS_INVALID_PARAMETER，不再改成 STATUS_NOT_IMPLEMENTED");
  Check(RkgHwqSubmitReturn(0) == 0, "设想值：成功 → STATUS_SUCCESS");
  Check(RkgHwqSubmitReturn((int32_t)0xC000009Au) == (int32_t)0xC000000Du &&
        RkgHwqSubmitReturn((int32_t)0xC00002B6u) == (int32_t)0xC000000Du,
        "设想值：作业分配失败（STATUS_INSUFFICIENT_RESOURCES）、组已不在（STATUS_DEVICE_REMOVED）→ STATUS_INVALID_PARAMETER");
  Check(RkgHwqSubmitReturn((int32_t)0xC0000002u) == (int32_t)0xC000000Du && RkgHwqSubmitReturn(0x103) == (int32_t)0xC000000Du,
        "设想值：STATUS_NOT_IMPLEMENTED 与 STATUS_PENDING 都不交给系统 → STATUS_INVALID_PARAMETER");
}

// ---- 有组队列上 GPU 写栅栏：判定（RkgHwqFenceGpuPlan）与指令（jobseq.c 的 JsFenceStore） ----

// 写入点上的呈现记录取开发板实测的头（'SKGR' 版本 1、flags 0x2、1 个队列、私有数据 336 字节）；流按参数块在前的
// 布局放在 DMA + 64。栅栏的 GPU 地址与值按设想值输入（SignalMonitoredFence 首次走这一路）。
static void
FgBoard (RKG_HWQ_FGPU_IN *In)
{
  memset(In, 0, sizeof(*In));
  In->PrivBytes = 336u;
  In->DmaBytes = 65536u - 96u;                             // 开发板实测 DMA 缓冲 65536 字节，Present 用了 96
  In->Magic = 0x534B4752u;
  In->Version = 1u;
  In->Flags = 0x2u;
  In->QueueCount = 1u;
  In->StreamAddr = SC_BOARD_DMA + 64u;
  In->StreamSize = 32u;
  In->DmaGpuVa = SC_BOARD_DMA;
  In->FenceGpuVa = 0x1C0008ull;
}

static void
TestFenceGpu (void)
{
  RKG_HWQ_FGPU_IN In;
  JS_PARAMS       Jp;
  uint64_t        Ins[JS_FENCE_INSTRS];
  uint32_t        n, i, Ok;

  Section("KMD-HWS-SUB-KFEN grouped queue fence");

  FgBoard(&In);
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_OK, "开发板实测的呈现记录头、流 +64 长 32、栅栏地址 8 字节对齐 → 追加");
  Check(RkgHwqFenceGpuPlan(NULL) == RKG_HWQ_FGPU_R_PRIV, "设想值：入参为空 → 按私有数据不够处理");
  In.PrivBytes = RKG_HWQ_SUB_PRIV_BYTES - 1u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_PRIV, "设想值：写入点余量 55 字节（不够头加一个队列项）→ 拒绝");
  In.PrivBytes = 0u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_PRIV, "设想值：私有数据余量 0（Present 前移过私有数据写入点）→ 拒绝");
  FgBoard(&In);
  In.Magic = 0x544C4244u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_RECORD, "设想值：写入点上是 GDI 路线的 'DBLT' 记录 → 拒绝");
  FgBoard(&In);
  In.Flags = 0u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_RECORD, "设想值：Flags 0（用户态提交的头）→ 拒绝");
  In.Flags = 0x3u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_RECORD, "设想值：Flags 带空流同步位 → 拒绝");
  FgBoard(&In);
  In.Version = 2u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_RECORD, "设想值：记录版本 2 → 拒绝");
  FgBoard(&In);
  In.QueueCount = 2u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_RECORD, "设想值：2 个队列项 → 拒绝");
  FgBoard(&In);
  In.StreamSize = 0u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_STREAM, "设想值：流长度 0 → 拒绝");
  In.StreamSize = 36u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_STREAM, "设想值：流长度 36（不是 8 的倍数）→ 拒绝");
  FgBoard(&In);
  In.StreamAddr = SC_BOARD_DMA + 32u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_STREAM, "设想值：流地址不 64 字节对齐 → 拒绝");
  In.StreamAddr = SC_BOARD_DMA - 64u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_STREAM, "设想值：流在 DMA 缓冲之前 → 拒绝");
  In.DmaGpuVa = 0u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_OK, "设想值：系统没给 DMA 的 GPU 地址（0）→ 不核这一项");
  FgBoard(&In);
  In.StreamSize = 0xFFFFFFF8u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_STREAM, "设想值：流长度加 96 越过 32 位 → 拒绝");
  FgBoard(&In);
  In.FenceGpuVa = 0u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_FENCE, "设想值：栅栏 GPU 地址 0（建时置了 NoGPUAccess）→ 拒绝");
  In.FenceGpuVa = 0x1C0004ull;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_FENCE, "设想值：栅栏地址不 8 字节对齐 → 拒绝");
  In.FenceGpuVa = 0x1000000000000ull;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_FENCE, "设想值：栅栏地址越过 48 位 → 拒绝");
  In.FenceGpuVa = 0xFFFFFFFFFFF8ull;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_OK, "设想值：栅栏地址是 48 位内最后 8 字节 → 追加");
  FgBoard(&In);
  In.DmaBytes = RKG_HWQ_FGPU_BYTES - 8u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_DMA, "设想值：DMA 余量 88 → 回 DMA 不够（系统换缓冲重调）");
  In.DmaBytes = RKG_HWQ_FGPU_BYTES;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_OK, "设想值：DMA 余量正好 96 → 追加");
  Check(strcmp(RkgHwqFenceGpuReasonName(RKG_HWQ_FGPU_R_REGS), "?") != 0 &&
        strcmp(RkgHwqFenceGpuReasonName(RKG_HWQ_FGPU_R_COUNT), "?") == 0, "原因名：七个原因有英文名，越界值回 \"?\"");

  // 指令：开发板的 CSIF（寄存器 96、非保留 4、scoreboard 8）→ AddrReg 92、ValReg 94、等待掩码 0xFF。
  Check(JsParamsFromCsif(&Jp, 96u, 4u, 8u) == JS_OK && Jp.AddrReg == 92u && Jp.ValReg == 94u && Jp.WaitAllMask == 0xFFu,
        "开发板实测的 CSIF：寄存器 92 / 94、等待掩码 0xFF");
  memset(Ins, 0xA5, sizeof(Ins));
  n = JsFenceStore(&Jp, 0x1C0008ull, 0xFFFFFFFFFFFFFFFFull, Ins);
  Check(n == JS_FENCE_INSTRS && JS_FENCE_BYTES == RKG_HWQ_FGPU_BYTES, "设想值：写 UINT64_MAX（设备复位时的饱和值）→ 12 条、96 字节");
  Check(Ins[0] == 0x0300000000FF0000ull && Ins[3] == Ins[0] && Ins[8] == Ins[0] && Ins[11] == Ins[0],
        "WAIT 掩码 0xFF 在第 0、3、8、11 条（拷贝完成、刷新完成、写存完成、再刷新完成）");
  Check(Ins[1] == 0x025E000000000000ull && Ins[9] == Ins[1], "刷新号：MOV32 r94, #0（第 1、9 条）");
  Check(Ins[2] == 0x24005E0000000011ull && Ins[10] == Ins[2],
        "FLUSH_CACHE2：L2 Clean、LSC Clean、Other None、刷新号 r94、signal slot 0（第 2、10 条）");
  Check(Ins[4] == 0x015C0000001C0008ull, "MOV48 r92, 1C0008：栅栏的 GPU 地址");
  Check(Ins[5] == 0x025E0000FFFFFFFFull && Ins[6] == 0x025F0000FFFFFFFFull,
        "值分两条 MOV32：r94 = 低 32 位、r95 = 高 32 位（MOV48 装不下 64 位）");
  Check(Ins[7] == 0x155E5C0000030000ull, "STORE_MULTIPLE：基寄存器 r94、地址 r92、掩码 0x3、偏移 0（只写 8 字节）");
  n = JsFenceStore(&Jp, 0x1C0008ull, 4294968092ull, Ins);
  Check(n == JS_FENCE_INSTRS && Ins[5] == 0x025E00000000031Cull && Ins[6] == 0x025F000000000001ull,
        "开发板实测的栅栏目标值 4294968092（0x10000031C）→ 低 0x31C、高 1");
  Ok = 1u;
  for (i = 0; i < JS_FENCE_INSTRS; i++) {
    uint32_t Op = (uint32_t)(Ins[i] >> 56);

    Ok &= (Op == JS_OP_WAIT || Op == JS_OP_MOV32 || Op == JS_OP_MOV48 || Op == JS_OP_FLUSH_CACHE2 ||
           Op == JS_OP_STORE_MULTIPLE) ? 1u : 0u;
  }
  Check(Ok != 0u, "十二条只用 WAIT、MOV32、MOV48、FLUSH_CACHE2、STORE_MULTIPLE，没有 SYNC_SET64（它另写 GpuVa + 8）");
  memset(Ins, 0xA5, sizeof(Ins));
  Check(JsFenceStore(&Jp, 0u, 1u, Ins) == 0u && JsFenceStore(&Jp, 0x1C0004ull, 1u, Ins) == 0u &&
        JsFenceStore(&Jp, 0x1000000000000ull, 1u, Ins) == 0u && Ins[0] == 0xA5A5A5A5A5A5A5A5ull,
        "设想值：地址 0、不对齐、越过 48 位 → 回 0，不写指令");
}

// ---- ResetHwEngine 的卡住项判定（driver/hwq_calc.c 的 RkgHwqHangPlan 与栅栏现场指纹） ----

static uint32_t
HgPlan (uint32_t GroupQueue, int32_t Held, uint64_t Written, uint64_t Submitted, uint64_t RefusedValue, uint64_t RefusedCurrent,
        uint32_t Readable, RKG_HWQ_HANG_PLAN *Out)
{
  RKG_HWQ_HANG_IN In;

  memset(&In, 0, sizeof(In));
  In.GroupQueue = GroupQueue;
  In.Held = Held;
  In.Written = Written;
  In.Submitted = Submitted;
  In.RefusedValue = RefusedValue;
  In.RefusedCurrent = RefusedCurrent;
  In.RefusedReadable = Readable;
  memset(Out, 0xA5, sizeof(*Out));                       // 每一档都必须把输出写全
  return RkgHwqHangPlan(&In, Out);
}

static void
TestHangPlan (void)
{
  // 开发板实测（硬件调度打开，d3d11probe 的硬件队列 FFFF808FCB0FB810，组 4104）：收下的最后一笔是进度栅栏 3
  //（dma 183000+464，已写环、引擎随后空闲）；呈现提交（进度栅栏 1，CPU 地址 0xFFFFC1057E810180，8 字节对齐）被拒；
  // 此后这条队列没有新提交，复位核心报 nothing outstanding。最后完成值 3 与被拒那一笔的栅栏内存 0 是推断值：
  // 进度栅栏 3 的作业在引擎空闲前已退役；系统一直在等进度栅栏 1。被拒这一档只作诊断，不作废上下文。
  RKG_HWQ_HANG_PLAN P;
  uint32_t          K;
  uint64_t          A, B, C;

  Section("KMD-HWS-SUSP-ENG stuck hw queue");

  K = HgPlan(1u, 0, 3u, 3u, 1u, 0u, 1u, &P);
  Check(K == RKG_HWQ_HANG_REFUSED && P.Kind == K && P.Value == 1u,
        "开发板实测：驱动手里 0 个作业、收下的最大值 3、被拒的那一笔进度栅栏 1 没到 → 被拒（只作诊断）");
  K = HgPlan(1u, 0, 3u, 3u, 1u, 1u, 1u, &P);
  Check(K == RKG_HWQ_HANG_NONE && P.Value == 0u, "设想值：同一条队列，系统已替被拒的那一笔写过栅栏（内存 1）→ 不是卡住项");
  K = HgPlan(1u, 0, 3u, 3u, 1u, 0u, 0u, &P);
  Check(K == RKG_HWQ_HANG_NONE, "设想值：被拒那一笔的栅栏地址不可读（空或不对齐）→ 不按被拒判，其余都已完成 → 不是卡住项");
  K = HgPlan(1u, 2, 1u, 3u, 1u, 0u, 1u, &P);
  Check(K == RKG_HWQ_HANG_REFUSED, "设想值：驱动手里还有 2 个作业，被拒的那一笔仍没到 → 先按被拒判");
  K = HgPlan(1u, 1, 2u, 3u, 0u, 0u, 0u, &P);
  Check(K == RKG_HWQ_HANG_BUSY && P.Value == 0u, "设想值：驱动手里还有 1 个作业 → 交给复位核心（终止组时带错退役写栅栏）");
  K = HgPlan(1u, 0, 2u, 3u, 0u, 0u, 0u, &P);
  Check(K == RKG_HWQ_HANG_NONE && P.Value == 0u,
        "设想值：驱动手里没有作业、最后完成值 2 落后于收下的最大值 3 → 不单列（作业只经回收路径释放，别的释放由 RkgJobFree 断言）");
  K = HgPlan(1u, 0, 0u, 0u, 0u, 0u, 0u, &P);
  Check(K == RKG_HWQ_HANG_NONE, "设想值：从未收过提交的队列 → 不是卡住项");
  K = HgPlan(1u, -1, 2u, 3u, 0u, 0u, 0u, &P);
  Check(K == RKG_HWQ_HANG_NONE, "设想值：在手计数读到 -1（不应出现）→ 不按在手判");
  K = HgPlan(0u, 0, 4294968600u, 4294968626u, 4294968627u, 0u, 1u, &P);
  Check(K == RKG_HWQ_HANG_NONE, "设想值（取开发板系统上下文进度值 4294968626 的量级）：无组队列 → 只列现场，不分类");
  Check(RkgHwqHangPlan(NULL, &P) == RKG_HWQ_HANG_NONE && P.Kind == RKG_HWQ_HANG_NONE, "设想值：入参为空 → 不是卡住项");
  {
    RKG_HWQ_HANG_IN In;

    memset(&In, 0, sizeof(In));
    In.GroupQueue = 1u;
    In.RefusedValue = 1u;
    In.RefusedReadable = 1u;
    Check(RkgHwqHangPlan(&In, NULL) == RKG_HWQ_HANG_REFUSED, "设想值：输出为空 → 只回判定");
  }
  Check(strcmp(RkgHwqHangKindName(RKG_HWQ_HANG_REFUSED), "?") != 0 && strcmp(RkgHwqHangKindName(RKG_HWQ_HANG_BUSY), "?") != 0 &&
        strcmp(RkgHwqHangKindName(99u), "?") == 0, "判定名：各档有英文名，不认识的值回 \"?\"");

  // 指纹：同一现场两次复位得到同一个值，只计数；任一取值变了或次序变了，指纹不同，重写整张表。
  A = RkgHwqHangSigStep(RkgHwqHangSigStep(RKG_HWQ_HANG_SIG_SEED, 0xFFFF808FCB0FB810ull), 1u);
  B = RkgHwqHangSigStep(RkgHwqHangSigStep(RKG_HWQ_HANG_SIG_SEED, 0xFFFF808FCB0FB810ull), 1u);
  C = RkgHwqHangSigStep(RkgHwqHangSigStep(RKG_HWQ_HANG_SIG_SEED, 0xFFFF808FCB0FB810ull), 2u);
  Check(A == B && A != C, "指纹：开发板的队列地址与同一取值 → 相同；取值 1 换成 2 → 不同");
  C = RkgHwqHangSigStep(RkgHwqHangSigStep(RKG_HWQ_HANG_SIG_SEED, 1u), 0xFFFF808FCB0FB810ull);
  Check(A != C && RkgHwqHangSigStep(RKG_HWQ_HANG_SIG_SEED, 0u) != RKG_HWQ_HANG_SIG_SEED,
        "指纹：两个取值换了次序 → 不同；并进 0 也改变指纹");
}

// ---- 跨组按提交号写环（driver/hwq_calc.c 的 RkgOrderGateStep，诊断开关 Parameters\CrossGroupOrder） ----
// 开发板实测的一例（时刻已按 QPC 校正）：dwm 交 47144、47145，47144 做完、退役表只剩 47145 时应用的拷贝 47146 交进内核，
// 立即在另一个 CSG 槽上执行，与 47145 在硬件上重叠约 0.2 ms；随后系统抢占，47146 被包中挂起、扣下，dwm 的 47147、47148
// 执行。开关打开时 47146 要等 47145 做完；47146 扣下之后不在退役表里，47147 不等它。组号、分页项、回绕与清表的情形是设想值。
enum { OG_DWM = 0x1001, OG_APP = 0x1002 };

typedef struct _ORDER_ENT {
  uint32_t Fence;
  int32_t  Remaining;
  uint32_t Paging;
  uint32_t Group;
} ORDER_ENT;

// 照 submit.c 的 RkgOrderGateHoldsLocked 从表头逐项判。Own 是本提交自己的项在表里的下标（不在表里时写 N）。
static uint32_t
OrderWalk (const ORDER_ENT *E, uint32_t N, uint32_t Own, uint32_t JobFence, uint32_t JobGroup, uint32_t *By)
{
  uint32_t i;

  *By = 0u;
  for (i = 0; i < N; i++) {
    uint32_t S = RkgOrderGateStep(E[i].Fence, JobFence, (i == Own) ? 1u : 0u, E[i].Remaining, E[i].Paging,
                                  (E[i].Group == JobGroup) ? 1u : 0u);

    if (S != RKG_ORDER_NEXT) {
      if (S == RKG_ORDER_BLOCKED) {
        *By = E[i].Fence;
      }
      return S;
    }
  }
  return RKG_ORDER_NEXT;                               // 看完整张表都不挡：内核按"不留下"处理
}

static void
TestOrderGate (void)
{
  static const ORDER_ENT B1[2] = { { 47145u, 1, 0u, OG_DWM }, { 47146u, 1, 0u, OG_APP } };
  static const ORDER_ENT B2[2] = { { 47145u, 0, 0u, OG_DWM }, { 47146u, 1, 0u, OG_APP } };
  static const ORDER_ENT B3[1] = { { 47147u, 1, 0u, OG_DWM } };
  static const ORDER_ENT B4[3] = { { 47146u, 1, 0u, OG_APP }, { 47147u, 1, 0u, OG_DWM }, { 47148u, 1, 0u, OG_DWM } };
  static const ORDER_ENT Same[2] = { { 500u, 1, 0u, OG_APP }, { 501u, 1, 0u, OG_APP } };
  static const ORDER_ENT Pg[2] = { { 600u, 0, 1u, 0u }, { 601u, 1, 0u, OG_APP } };
  static const ORDER_ENT Wrap[2] = { { 0xFFFFFFFEu, 1, 0u, OG_DWM }, { 1u, 1, 0u, OG_APP } };
  static const ORDER_ENT Gone[2] = { { 100u, 1, 0u, OG_DWM }, { 105u, 1, 0u, OG_DWM } };
  uint32_t               By;

  Section("cross-group order gate");

  Check(OrderWalk(B1, 2u, 1u, 47146u, OG_APP, &By) == RKG_ORDER_BLOCKED && By == 47145u,
        "开发板实测：应用的拷贝 47146 交进来时 dwm 的 47145 还没做完 → 留在待发链上，挡它的是 %u", By);
  Check(OrderWalk(B2, 2u, 1u, 47146u, OG_APP, &By) == RKG_ORDER_CLEAR,
        "开发板实测的后续：47145 做完（Remaining 0、还没从表头弹出）→ 47146 写环");
  Check(OrderWalk(B3, 1u, 0u, 47147u, OG_DWM, &By) == RKG_ORDER_CLEAR,
        "开发板实测：47146 被抢占扣下、不在退役表里 → dwm 的 47147 不等它");
  Check(OrderWalk(B4, 3u, 2u, 47148u, OG_DWM, &By) == RKG_ORDER_BLOCKED && By == 47146u,
        "设想值：47146 没被扣下、仍在执行 → dwm 的 47148 等它（同组的 47147 不挡），挡它的是 %u", By);
  Check(OrderWalk(Same, 2u, 1u, 501u, OG_APP, &By) == RKG_ORDER_CLEAR,
        "设想值：同一组先交的 500 没做完 → 不挡（组内靠队列 FIFO 与子队列同步）");
  Check(OrderWalk(Pg, 2u, 1u, 601u, OG_APP, &By) == RKG_ORDER_CLEAR, "设想值：分页包登记的项 → 不挡");
  Check(OrderWalk(Wrap, 2u, 1u, 1u, OG_APP, &By) == RKG_ORDER_BLOCKED && By == 0xFFFFFFFEu,
        "设想值：提交号回绕，别的组的 0xFFFFFFFE 先于 1、没做完 → 挡");
  Check(OrderWalk(Gone, 2u, 2u, 103u, OG_APP, &By) == RKG_ORDER_BLOCKED && By == 100u,
        "设想值：本项不在表里（复位清过表），表里有别的组更早的 100 → 挡");
  Check(OrderWalk(Gone, 2u, 2u, 99u, OG_APP, &By) == RKG_ORDER_CLEAR,
        "设想值：本项不在表里，表头的 100 已经比本作业的 99 晚 → 放行");
  Check(RkgOrderGateStep(47145u, 47146u, 0u, -1, 0u, 0u) == RKG_ORDER_NEXT,
        "设想值：Remaining 为负（不应出现）按已完成算 → 不挡");
  Check(RkgOrderGateStep(47146u, 47146u, 0u, 1, 0u, 0u) == RKG_ORDER_CLEAR,
        "设想值：号与本作业相同而不是同一项 → 停下放行");
}

// 写栅栏记录的登记表（hwq.h 的 RkgHwqFenceSlotPut / RkgHwqFenceSlotClaim）：执行端只认 SignalMonitoredFence 登记过的
// 记录，写的地址与值取登记的那一份。输入两类：驱动生成的记录（编码函数产出、经登记），与伪造的记录（同一序号换 CPU VA
// 或值、没有登记的序号、别的设备的登记）。SignalMonitoredFence 还没在开发板上运行过，没有它的板上取值：CPU VA 取
// 开发板实测的监视栅栏内核映射（硬件调度打开时 d3d11probe 第一次 Present 的进度栅栏 CPU 地址 0xFFFFC1057E810180），
// 其余是设想值。
static void
TestFenceRegistry (void)
{
  static RKG_HWQ_FENCE_SLOT Tab[RKG_HWQ_FENCE_SLOTS];
  RKG_HWQ_FENCE_SLOT        Out;
  RKG_HWQ_FENCE_REC         Rec;
  RKG_HWQ_FENCE_REC         Forged;
  const uint64_t            Dev = 0xFFFF808FC0001000ull;
  const uint64_t            OtherDev = 0xFFFF808FC0002000ull;
  const uint64_t            CpuVa = 0xFFFFC1057E810180ull;
  const uint64_t            GpuVa = 0x0000800000010000ull;

  Section("KMD-HWS-SUB-KFEN fence registry");
  memset(Tab, 0, sizeof(Tab));
  Check(RkgHwqFenceRecEncode(7u, GpuVa, CpuVa, 5ull, &Rec) == RKG_HWQ_FENCE_R_OK &&
        RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec) == RKG_HWQ_FSLOT_FREE,
        "驱动生成的记录 #7（写 5 到 %llx）登记进空槽 7", (unsigned long long)CpuVa);

  // 伪造：同一序号换 CPU VA（任意内核地址）或换值 → 与登记不一致，拒绝；槽保持未执行，真记录随后照常执行。
  Forged = Rec;
  Forged.CpuVa = 0xFFFFF78000000000ull;
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, &Out) == RKG_HWQ_FCLAIM_DIFF &&
        Out.Rec.CpuVa == CpuVa && Out.State == RKG_HWQ_FSLOT_LIVE,
        "伪造：序号 7、CPU VA 换成 0xFFFFF78000000000 → 不一致，拒绝；Out 带回登记的地址供日志对照");
  Forged = Rec;
  Forged.Value = 0xFFFFFFFFFFFFFFFFull;
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, NULL) == RKG_HWQ_FCLAIM_DIFF,
        "伪造：序号 7、值换成全 1 → 不一致，拒绝");
  Forged = Rec;
  Forged.GpuVa = 0ull;
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, NULL) == RKG_HWQ_FCLAIM_DIFF,
        "伪造：序号 7、GPU VA 换成 0 → 不一致，拒绝");
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, OtherDev, &Rec, NULL) == RKG_HWQ_FCLAIM_NONE,
        "同一条记录交给另一个设备的执行端 → 不是它登记的，拒绝");
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec, &Out) == RKG_HWQ_FCLAIM_OK && Out.Rec.CpuVa == CpuVa &&
        Out.Rec.Value == 5ull && Out.Rec.GpuVa == GpuVa,
        "驱动生成的记录 #7 → 与登记一致：按登记的地址 %llx 写 5（三次伪造没有改动登记）", (unsigned long long)CpuVa);
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec, &Out) == RKG_HWQ_FCLAIM_REPLAY && Out.State == RKG_HWQ_FSLOT_DONE,
        "同一条记录再来（私有数据只读、清不了 Op；或重提交）→ 重放，不再写");

  // 伪造：从没登记过的序号。
  Check(RkgHwqFenceRecEncode(8u, GpuVa, 0xFFFFF78000000008ull, 1ull, &Forged) == RKG_HWQ_FENCE_R_OK &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, &Out) == RKG_HWQ_FCLAIM_NONE &&
        Out.State == RKG_HWQ_FSLOT_FREE && Out.Owner == 0ull,
        "伪造：序号 8 没有登记（槽 8 空）→ 拒绝；Out 是全 0 的空槽");
  Forged.Index = 7u + RKG_HWQ_FENCE_SLOTS;
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, &Out) == RKG_HWQ_FCLAIM_NONE && Out.Rec.Index == 7u,
        "伪造：序号 263 落在槽 7，槽里登记的是 #7 → 序号不同，拒绝");

  // 登记覆盖：同一槽的旧登记还没执行就被新序号覆盖，回 LIVE 让调用方记日志；旧记录随后到达时拒绝。
  (void)RkgHwqFenceRecEncode(9u, GpuVa, CpuVa + 8u, 3ull, &Rec);
  (void)RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec);
  (void)RkgHwqFenceRecEncode(9u + RKG_HWQ_FENCE_SLOTS, GpuVa, CpuVa + 16u, 4ull, &Forged);
  Check(RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged) == RKG_HWQ_FSLOT_LIVE &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec, NULL) == RKG_HWQ_FCLAIM_NONE &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, NULL) == RKG_HWQ_FCLAIM_OK,
        "#9 未执行时 #265 登记进同一槽 → 回 LIVE；#9 随后到达被拒，#265 照常执行");
  Check(RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged) == RKG_HWQ_FSLOT_DONE,
        "覆盖一个已执行过的槽 → 回 DONE，不算覆盖");

  // 序号回绕：0xFFFFFFFF 落在最后一槽，回绕后的 0 落在第 0 槽，互不影响。
  (void)RkgHwqFenceRecEncode(0xFFFFFFFFu, GpuVa, CpuVa, 10ull, &Rec);
  (void)RkgHwqFenceRecEncode(0u, GpuVa, CpuVa, 11ull, &Forged);
  (void)RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec);
  (void)RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged);
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec, NULL) == RKG_HWQ_FCLAIM_OK &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, NULL) == RKG_HWQ_FCLAIM_OK &&
        Tab[RKG_HWQ_FENCE_SLOTS - 1u].Rec.Value == 10ull && Tab[0].Rec.Value == 11ull,
        "序号 0xFFFFFFFF 与回绕后的 0 分在槽 255 与槽 0，各自执行");

  // 不合格输入：什么都不登记、一律按没有登记拒绝。
  Check(RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, 0ull, &Rec) == RKG_HWQ_FSLOT_FREE &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, 0ull, &Rec, NULL) == RKG_HWQ_FCLAIM_NONE,
        "设备为 0 → 不登记，查表按没有登记拒绝");
  Check(RkgHwqFenceSlotPut(Tab, 255u, Dev, &Rec) == RKG_HWQ_FSLOT_FREE &&
        RkgHwqFenceSlotClaim(Tab, 255u, Dev, &Rec, NULL) == RKG_HWQ_FCLAIM_NONE &&
        RkgHwqFenceSlotClaim(NULL, RKG_HWQ_FENCE_SLOTS, Dev, &Rec, NULL) == RKG_HWQ_FCLAIM_NONE &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, NULL, NULL) == RKG_HWQ_FCLAIM_NONE,
        "槽数不是 2 的幂、表或载荷为空 → 不登记、拒绝");
  Check(strcmp(RkgHwqFenceClaimName(RKG_HWQ_FCLAIM_NONE), "not registered by SignalMonitoredFence") == 0 &&
        strcmp(RkgHwqFenceClaimName(RKG_HWQ_FCLAIM_DIFF), "differs from the registered record") == 0 &&
        strcmp(RkgHwqFenceClaimName(99u), "?") == 0,
        "查表结果的英文名；不认识的值回 \"?\"");
  Check(Rec.Value == 10ull && RkgHwqProgressAdvance(9ull, Rec.Value, NULL) == 1u &&
        RkgHwqProgressAdvance(10ull, Rec.Value, NULL) == 0u,
        "执行登记过的记录用进度栅栏的写值规则：值 10 对当前 9 写、对当前 10 不写");
}

// 往一条 336 字节的 'DBLT' 记录里按偏移写 32 位或 64 位字段（偏移按 dispout.h 的 RKG_DISP_BLT_REC：16 个 ULONG 之后是
// SrcVa 64、DstVa 72、DstPa 80、hKmdProcess 88）。
static void
PutU32 (uint8_t *Rec, uint32_t Off, uint32_t V)
{
  memcpy(Rec + Off, &V, sizeof(V));
}

static void
PutU64 (uint8_t *Rec, uint32_t Off, uint64_t V)
{
  memcpy(Rec + Off, &V, sizeof(V));
}

// 'DBLT' 记录的登记表（hwq.h 的 RkgHwqGdiSealPut / RkgHwqGdiSealClaim）：执行端只执行与 DxgkDdiPresent 登记的某一条
// 逐字节相同的记录，一条登记只执行一次。驱动生成的记录取开发板实测的 Present 取值：info 布局（1）、源 VA 0x109e9000 在段 1、
// 目的 VA 0x10200000 在段 2、Size 0x150；宽高、行距、进程句柄与矩形是设想值。伪造的记录在它的基础上改目的 VA、进程句柄
// 或一个矩形坐标。
static void
TestGdiSeal (void)
{
  static RKG_HWQ_GDI_SEAL Tab[RKG_HWQ_GDI_SEALS];
  uint8_t                 Rec[RKG_HWQ_GDI_REC_BYTES];
  uint8_t                 Forged[RKG_HWQ_GDI_REC_BYTES];
  uint32_t                Next = 0u;
  uint32_t                i;
  uint32_t                Over = 0u;
  const uint64_t          Dev = 0xFFFF808FC0001000ull;

  Section("KMD-HWS-SUB-SYS gdi record registry");
  memset(Tab, 0, sizeof(Tab));
  memset(Rec, 0, sizeof(Rec));
  PutU32(Rec, 0u, RKG_HWQ_GDI_REC_MAGIC);
  PutU32(Rec, 4u, 0x150u);
  PutU32(Rec, 8u, 1u);                               // Kind = blt
  PutU32(Rec, 12u, 32u);                             // Bpp
  PutU32(Rec, 16u, 1u);                              // Layout = info
  PutU32(Rec, 20u, 1u);                              // SrcSeg
  PutU32(Rec, 24u, 2u);                              // DstSeg
  PutU32(Rec, 36u, 1u);                              // OpCount
  PutU32(Rec, 40u, 1920u);
  PutU32(Rec, 44u, 1080u);
  PutU32(Rec, 48u, 1920u);
  PutU32(Rec, 52u, 1080u);
  PutU32(Rec, 56u, 7680u);
  PutU32(Rec, 60u, 7680u);
  PutU64(Rec, 64u, 0x109e9000ull);                   // SrcVa（开发板实测）
  PutU64(Rec, 72u, 0x10200000ull);                   // DstVa（开发板实测）
  PutU64(Rec, 88u, 0xFFFF808FC0003000ull);           // hKmdProcess
  PutU32(Rec, 96u + 24u, 640u);                      // Ops[0].Dst.right
  PutU32(Rec, 96u + 28u, 480u);                      // Ops[0].Dst.bottom

  Check(RkgHwqGdiSealPut(Tab, RKG_HWQ_GDI_SEALS, &Next, Dev, Rec) == 0u && Next == 1u,
        "驱动生成的记录（开发板实测的源 VA 0x109e9000、目的 VA 0x10200000）登记进第 0 格");
  memcpy(Forged, Rec, sizeof(Forged));
  PutU64(Forged, 72u, 0x40000000ull);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Forged) == 0u, "伪造：目的 VA 换成 0x40000000 → 没有相同的登记，拒绝");
  memcpy(Forged, Rec, sizeof(Forged));
  PutU64(Forged, 88u, 0xFFFF808FC0004000ull);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Forged) == 0u, "伪造：hKmdProcess 换成另一个内核地址 → 拒绝");
  memcpy(Forged, Rec, sizeof(Forged));
  PutU32(Forged, 96u + 28u, 0x7FFFFFFFu);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Forged) == 0u, "伪造：矩形下边换成 0x7FFFFFFF → 拒绝");
  memcpy(Forged, Rec, sizeof(Forged));
  PutU32(Forged, RKG_HWQ_GDI_REC_BYTES - 4u, 1u);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Forged) == 0u, "伪造：只改最后 4 个字节（保留字段）→ 拒绝");
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, 0xFFFF808FC0002000ull, Rec) == 0u,
        "同一条记录交给另一个设备的执行端 → 拒绝");
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Rec) == 1u && Tab[0].Live == 0u,
        "驱动生成的记录 → 与登记相同，执行，那一格放掉（前面的伪造没有改动登记）");
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Rec) == 0u,
        "同一条记录再来一次（私有数据只读、清不了 magic）→ 登记已放掉，拒绝");

  // 环满：连续登记 64 条不执行，第 65 条覆盖最旧的一格并回 1；最旧那条随后到达被拒，其余仍然执行。
  for (i = 0u; i < RKG_HWQ_GDI_SEALS + 1u; i++) {
    PutU32(Rec, 96u + 16u, i);                       // Ops[0].Dst.left 区分各条
    Over += RkgHwqGdiSealPut(Tab, RKG_HWQ_GDI_SEALS, &Next, Dev, Rec);
  }
  Check(Over == 1u, "连续登记 65 条不执行 → 只有第 65 条覆盖了未执行的登记（回报 %u 次）", Over);
  PutU32(Rec, 96u + 16u, 0u);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Rec) == 0u, "被覆盖的最旧一条随后到达 → 拒绝");
  PutU32(Rec, 96u + 16u, 1u);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Rec) == 1u, "第 2 条仍在表里 → 执行");
  PutU32(Rec, 96u + 16u, RKG_HWQ_GDI_SEALS);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Rec) == 1u, "第 65 条 → 执行");

  Check(RkgHwqGdiSealPut(Tab, RKG_HWQ_GDI_SEALS, &Next, 0ull, Rec) == 0u &&
        RkgHwqGdiSealPut(NULL, RKG_HWQ_GDI_SEALS, &Next, Dev, Rec) == 0u &&
        RkgHwqGdiSealPut(Tab, 0u, &Next, Dev, Rec) == 0u &&
        RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, 0ull, Rec) == 0u &&
        RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, NULL) == 0u,
        "设备为 0、表为空、格数为 0、记录为空 → 不登记、拒绝");
}

// 注入的上报判定与判死引擎的自行复位计划。开发板实测：gpudiag engine fault 1 注入之后引擎
// READY、判死原因 1，系统 29 s 后才自己判超时（整段没有 GPU_ENGINE_TIMEOUT 行），ResetHwEngine 因引擎判死
// 回失败、升级整卡复位。
static void
TestInjectAndSelfReset (void)
{
  uint32_t R;

  Section("KMD-HWS-SUSP-ENG inject report and hw engine self reset");

  // 注入判定（RkgHwqInjectReportPlan，与看门狗共用 RkgHwqTimeoutPlan 的"只报 ping 超时"规则）
  Check(RkgHwqInjectReportPlan(1u, 0u, 1u, 1u) == 1u,
        "硬件调度开、注入前没判死、原因 1（开发板实测 gpudiag engine fault 1）→ 报 GPU_ENGINE_TIMEOUT");
  R = 0u;
  R += RkgHwqInjectReportPlan(1u, 0u, 2u, 1u) + RkgHwqInjectReportPlan(1u, 0u, 3u, 1u) +
       RkgHwqInjectReportPlan(1u, 0u, 4u, 1u) + RkgHwqInjectReportPlan(1u, 0u, 5u, 1u) +
       RkgHwqInjectReportPlan(1u, 0u, 6u, 1u);
  Check(R == 0u, "硬件调度开、原因 2..6（硬件 ack 类超时）→ 都不报，VidSch 的 TDR 接手");
  Check(RkgHwqInjectReportPlan(0u, 0u, 1u, 1u) == 0u, "硬件调度关（HwSchActive 0）、原因 1 → 不报");
  Check(RkgHwqInjectReportPlan(1u, 1u, 1u, 1u) == 0u, "注入前已判死（FaultedBefore 1）→ 不报，同一原因只报第一次");

  // 自行复位计划（RkgHwqResetHwSelfPlan，两条放行原因值由调用方给：ping 超时 1、CSG 应答超时 2）。这两条原因下固件都不再
  // 应答 PING 与 TERMINATE 的 ack，交单引擎复位核心只会等满两段再失败、升级整卡复位，而整卡复位之后的清理期在硬件调度下
  // 无法完成（本单 0x9F/4 的现场）；其余原因固件可能还在应答，交核心试。
  Check(RkgHwqResetHwSelfPlan(1u, 0u, 1u, 1u, 1u, 2u) == RKG_HWQ_RESETHW_SELF,
        "判死原因 1（固件 ping 超时）、引擎 READY、无整卡 TDR（开发板实测注入后的现场）→ 自行复位");
  Check(RkgHwqResetHwSelfPlan(1u, 0u, 1u, 2u, 1u, 2u) == RKG_HWQ_RESETHW_SELF,
        "判死原因 2（CSG 终止 / 应答超时，本单 3308 s 的现场）→ 同样在本 DDI 内自行复位，不再升级整卡复位");
  R = 0u;
  R += (RkgHwqResetHwSelfPlan(1u, 0u, 1u, 3u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING) +
       (RkgHwqResetHwSelfPlan(1u, 0u, 1u, 4u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING) +
       (RkgHwqResetHwSelfPlan(1u, 0u, 1u, 5u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING) +
       (RkgHwqResetHwSelfPlan(1u, 0u, 1u, 6u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING);
  Check(R == 4u, "判死原因 3..6（清缓存 / AS 命令 / CS_FATAL / MCU 页错误）→ 按现有规则交单引擎复位核心（固件可能还在应答）");
  Check(RkgHwqResetHwSelfPlan(0u, 0u, 1u, 1u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING &&
        RkgHwqResetHwSelfPlan(1u, 0u, 1u, 1u, 2u, 3u) == RKG_HWQ_RESETHW_EXISTING,
        "引擎 OFF / LOST（READY 0）→ 按现有规则（回失败交整卡复位）；判死原因不在两条放行值上（原因 1，放行值取 2 与 3）→ 也不放行");
  Check(RkgHwqResetHwSelfPlan(1u, 1u, 1u, 2u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING,
        "整卡 TDR 进行中（TdrActive 1）、判死原因 2 → 按现有规则，两个复位不叠跑");
  Check(RkgHwqResetHwSelfPlan(1u, 0u, 0u, 2u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING,
        "没判死（Faulted 0）→ 按现有规则，单引擎复位核心照常跑");
}

// 复位窗口里暂存的系统上下文提交执行还是丢弃（RkgHwqSysStalePlan）。
// 开发板实测一：同一笔提交在 ResetHwEngine 的现场表里栅栏读 4294970796、系统已提交 4294970797；复位窗口里
// 执行时栅栏已是 4294970797——系统在两者之间替它写完了栅栏。
// 开发板实测二：现场表读 4294969267、系统已提交 4294969268，窗口开始时栅栏仍落后于提交值（此时应执行：
// 系统可能还在等它）。
static void
TestSysStale (void)
{
  Section("KMD-HWS-SUB-SYS stale system submit drop");

  Check(RkgHwqSysStalePlan(4294970797ull, 4294970797ull, 1u) == RKG_HWQ_SYSSTALE_DROP,
        "开发板实测：栅栏 4294970797 已到位、提交值 4294970797、复位前暂存 → 丢弃（不执行分页记录、不写值、不报）");
  Check(RkgHwqSysStalePlan(4294969267ull, 4294969268ull, 1u) == RKG_HWQ_SYSSTALE_EXEC,
        "开发板实测：栅栏 4294969267 还没到提交值 4294969268 → 执行（系统可能还在等它推进）");
  Check(RkgHwqSysStalePlan(4294970797ull, 4294970797ull, 0u) == RKG_HWQ_SYSSTALE_EXEC,
        "清理期到达（ArrivedBeforeReset 0，ResetFromTimeout 返回之后暂存）→ 照现行规则执行，值已到位也报完成");
  Check(RkgHwqSysStalePlan(4294970800ull, 4294970797ull, 1u) == RKG_HWQ_SYSSTALE_DROP,
        "栅栏已越过提交值（4294970800 > 4294970797）→ 同样丢弃（系统完成得比它更远）");
  // 值回绕：栅栏写入的比较（RkgHwqProgressAdvance）与丢弃判定都用 64 位直比、不处理回绕——系统发的进度值
  // 起点约 2^32，64 位空间内不会回绕。0xFFFFFFFFFFFFFFFF 按直比仍大于 2，判"没到位"→ 执行；两条规则一致。
  Check(RkgHwqSysStalePlan(2ull, 0xFFFFFFFFFFFFFFFFull, 1u) == RKG_HWQ_SYSSTALE_EXEC,
        "值回绕（FenceNow 2、SubmitValue 0xFFFFFFFFFFFFFFFF）：按现有栅栏比较的 64 位直比判未到位 → 执行");
  Check(RkgHwqProgressAdvance(2ull, 0xFFFFFFFFFFFFFFFFull, NULL) == 1u,
        "与写入同一比较的镜像：RkgHwqProgressAdvance 对同一对值也判可推进");
}

// 整卡复位清理期（Tdr.Active 为 1）的提交行限次与合计（RkgHwqTdrLogNote / RkgHwqTdrLogClose）。轮次用 ResetFromTimeout
// 写的 Tdr.T0 认，每轮只写前 RKG_HWQ_TDRLOG_LIMIT = 64 行，之后只计数；合计行同时是判据 A 的取证处（本轮 0 笔提交）。
static void
TestTdrLog (void)
{
  RKG_HWQ_TDRLOG L;
  RKG_HWQ_TDRCNT C;
  uint32_t       i, Nth = 0u, Lines = 0u, Over = 0u, Writes = 0u, Counted = 0u;
  const uint64_t Round1 = 1234567ull;
  const uint64_t Round2 = 1234568ull;

  Section("KMD-HWS-SUB-SYS reset cleanup submission log budget");

  memset(&L, 0, sizeof(L));
  // Round1 这一轮：64 笔「当场执行 + 报出去」都写全行，序号 1..64
  for (i = 0u; i < RKG_HWQ_TDRLOG_LIMIT; i++) {
    uint32_t Note = RkgHwqTdrLogNote(&L, Round1,
                                     (1u << RKG_HWQ_TDRK_SEEN) | (1u << RKG_HWQ_TDRK_INLINE) | (1u << RKG_HWQ_TDRK_REPORT),
                                     &Nth);
    if (Note == RKG_HWQ_TDRLOG_WRITE && Nth == i + 1u) {
      Writes++;
    }
  }
  Check(Writes == 64u && L.Lines == 64u && L.Over == 0u,
        "一轮复位的前 64 笔系统提交都写全行，序号 1..64（开发板现场这一段原来只有 'D' 行，看不出报没报）");
  Check(L.Count.N[RKG_HWQ_TDRK_SEEN] == 64u && L.Count.N[RKG_HWQ_TDRK_INLINE] == 64u &&
        L.Count.N[RKG_HWQ_TDRK_REPORT] == 64u && L.Count.N[RKG_HWQ_TDRK_HELD] == 0u,
        "每一笔同时计「来到驱动」「当场执行」「报出去」三项（判据 B 看 REPORT 与 HELD 的比）");
  // 第 65 笔起只计数
  for (i = 0u; i < 3u; i++) {
    if (RkgHwqTdrLogNote(&L, Round1, (1u << RKG_HWQ_TDRK_SEEN) | (1u << RKG_HWQ_TDRK_HELD), &Nth) ==
        RKG_HWQ_TDRLOG_COUNT) {
      Counted++;
    }
  }
  Check(Counted == 3u && L.Lines == 67u && L.Over == 3u && Nth == 3u,
        "第 65 笔起返回 COUNT（不写行），超限序号从 1 起，Lines 继续计（合计行要写出总数）");
  Check(L.Count.N[RKG_HWQ_TDRK_HELD] == 3u, "超限的那几笔照样进分类计数，合计行分得出「没送出去」有几笔");
  // 收口：取出合计并清表，这一轮有过事件
  memset(&C, 0, sizeof(C));
  Check(RkgHwqTdrLogClose(&L, Round1, &C, &Lines, &Over) == 1u && Lines == 67u && Over == 3u &&
        C.N[RKG_HWQ_TDRK_SEEN] == 67u && C.N[RKG_HWQ_TDRK_REPORT] == 64u && C.N[RKG_HWQ_TDRK_HELD] == 3u,
        "RestartFromTimeout / RkgTdrAbandon：交出一轮的合计（67 笔来到驱动、64 报出去、3 没报出去），返回 1 表示本轮有过事件");
  Check(L.Lines == 0u && L.Over == 0u && L.Count.N[RKG_HWQ_TDRK_SEEN] == 0u,
        "收口之后表清空，同轮次再记一笔从序号 1 起（不会把上一轮的行数带进来）");
  Check(RkgHwqTdrLogNote(&L, Round1, (1u << RKG_HWQ_TDRK_SEEN), &Nth) == RKG_HWQ_TDRLOG_WRITE && Nth == 1u &&
        L.Lines == 1u,
        "收口之后同一轮再来一笔：序号重从 1 起");
  // 没有任何事件的一轮：返回 0，调用方按「本轮一笔都没交到驱动」写那一行（判据 A）。表里还留着上面 Round1 的一行，
  // 它不属于 Round2，不能被当成这一轮的合计。
  Check(RkgHwqTdrLogClose(&L, Round2, &C, &Lines, &Over) == 0u && Lines == 0u && Over == 0u &&
        C.N[RKG_HWQ_TDRK_SEEN] == 0u,
        "一笔都没有的一轮（Close 的轮次与表里的残留不同）：返回 0、合计留 0，合计行按「清理期没有系统提交」写——判据 A 的取证处");
  // 换轮：轮次不同先清零（上一轮收口时把代号记成了 Round2，这里换回 Round1 视为新的一轮）
  Check(RkgHwqTdrLogNote(&L, Round1, (1u << RKG_HWQ_TDRK_SEEN) | (1u << RKG_HWQ_TDRK_STAGED), &Nth) ==
        RKG_HWQ_TDRLOG_WRITE && Nth == 1u && L.Lines == 1u && L.Count.N[RKG_HWQ_TDRK_STAGED] == 1u,
        "轮次变了（新的 Tdr.T0）先清零：新的一轮从第 1 行开始，不继承上一轮的 64 行预算");
  // 空指针与未用的计数位
  Check(RkgHwqTdrLogNote(NULL, Round1, (1u << RKG_HWQ_TDRK_SEEN), &Nth) == RKG_HWQ_TDRLOG_COUNT,
        "没有表（NULL）时返回 COUNT：不写行，调用方也不会多算一行");
  Check(RkgHwqTdrLogClose(NULL, Round1, NULL, NULL, NULL) == 0u,
        "Close 的空参数（表、合计、行数、超限数都可缺）不写内存、返回 0");
  Check(RkgHwqTdrLogClose(&L, Round1, NULL, &Lines, &Over) == 1u && Lines == 1u,
        "Close 只要行数不要分类时也能收口");
}

// 栅栏内存当前值的三档含义（RkgHwqFenceState）：驱动只写系统给过的值、只增不减，所以内存里出现更大的值或全 1 都不是
// 驱动倒退写回。开发板实测（批次 20261213-0620）：系统队列栅栏 FFFFFA0F9CEC05C0 的内存值 4294996734，而驱动写过、系统
// 提交过的最大值都是 4294996598（大 136，2^32 + 29438 对 2^32 + 29302）；另一块 FFFFFA002D190200 停在
// 18446744073709551615（系统作废硬件上下文时写的哨兵），之后 5773～5776 一行都写不进。
static void
TestFenceState (void)
{
  Section("KMD-HWS-SUB fence memory state: raise, ahead, saturated");

  Check(RkgHwqFenceState(4294996598ull, 4294996599ull) == RKG_HWQ_FENCE_RAISE,
        "内存 4294996598、这一笔 4294996599 → 写（内存更小）");
  Check(RkgHwqFenceState(0ull, 1ull) == RKG_HWQ_FENCE_RAISE, "空栅栏、第一笔 1 → 写");
  Check(RkgHwqFenceState(4294996734ull, 4294996598ull) == RKG_HWQ_FENCE_AHEAD,
        "开发板实测：内存 4294996734 比要写的 4294996598 大 136 → 不写，且这不是倒退");
  Check(RkgHwqFenceState(5ull, 5ull) == RKG_HWQ_FENCE_AHEAD, "内存已是 5、这一笔也是 5（重复完成）→ 不写");
  Check(RkgHwqFenceState(0xFFFFFFFFFFFFFFFFull, 5773ull) == RKG_HWQ_FENCE_SATURATED,
        "开发板实测：内存停在 18446744073709551615 → 哨兵，此后不再写（不是\"乱序\"）");
  Check(RkgHwqFenceState(0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull) == RKG_HWQ_FENCE_SATURATED,
        "全 1 对全 1 → 仍是哨兵");
  // 与写值判定同一比较：除全 1 那一档外，\"写不写\"与 RkgHwqProgressAdvance 完全一致
  Check((RkgHwqFenceState(4294996598ull, 4294996599ull) == RKG_HWQ_FENCE_RAISE) ==
        (RkgHwqProgressAdvance(4294996598ull, 4294996599ull, NULL) == 1u) &&
        (RkgHwqFenceState(4294996734ull, 4294996598ull) == RKG_HWQ_FENCE_RAISE) ==
        (RkgHwqProgressAdvance(4294996734ull, 4294996598ull, NULL) == 1u),
        "两档比较与 RkgHwqProgressAdvance 同一条（写不写不因分档改变）");
}

// 作业超时杀组的上报判定（RkgHwqJobTimeoutPlan）与作废路径的分类（RkgHwqCancelClass）。
// 开发板实测（HwSch = 2，`d3d11probe -window 600 1 -winhang 60`）：组 4185（带硬件上下文）被作业超时杀掉之后
// 75 s 里系统没有判超时、没有调 ResetHwEngine、没有设备移除，约 3480 笔后续提交被当场写栅栏丢弃，其中一笔记下
// 进度栅栏 128、组可接受数为 0、队列存活标志为 1。
static void
TestJobTimeoutKill (void)
{
  uint32_t R;

  Section("KMD-HWS-SUB-STAGE job timeout kill report and cancel class");

  // 上报判定（RkgHwqJobTimeoutPlan）
  Check(RkgHwqJobTimeoutPlan(1u, 1u, 0u) == RKG_HWQ_JOBTO_MARK_REPORT,
        "硬件调度开、组带硬件上下文、还没标记（开发板实测：组 4185）→ 标记并报 GPU_ENGINE_TIMEOUT");
  Check(RkgHwqJobTimeoutPlan(1u, 1u, 1u) == RKG_HWQ_JOBTO_KEEP,
        "已带标记（AlreadyPending 1）→ 不再报，等 ResetHwEngine 作废并清标记");
  Check(RkgHwqJobTimeoutPlan(1u, 0u, 0u) == RKG_HWQ_JOBTO_KEEP_NOCTX,
        "硬件调度开、组没有硬件上下文（旧式或只簿记的上下文）→ 按现有规则不报，写一行原因");
  Check(RkgHwqJobTimeoutPlan(0u, 1u, 0u) == RKG_HWQ_JOBTO_KEEP &&
        RkgHwqJobTimeoutPlan(0u, 0u, 0u) == RKG_HWQ_JOBTO_KEEP,
        "硬件调度关 → 不标记不报（软件调度的通道由 RkgKillReportPlan 另判，见 KMD-RCV-DET kill report plan）");

  // 作废路径的分类（RkgHwqCancelClass）
  Check(RkgHwqCancelClass(0u, 1u, 1u) == RKG_HWQ_CANCEL_WAIT_CTX,
        "开发板实测：progress fence 128、group can accept 0、queue alive 1，组带标记 → 等系统作废一类");
  Check(RkgHwqCancelClass(0u, 1u, 0u) == RKG_HWQ_CANCEL_PLAIN,
        "同一笔、组不带标记（改动前 b6-hwsch 第 3 步的现场）→ 现行一类（按组状态带错完成）");
  R = (RkgHwqCancelClass(1u, 1u, 1u) == RKG_HWQ_CANCEL_WAIT_CTX) +
      (RkgHwqCancelClass(0u, 0u, 0u) == RKG_HWQ_CANCEL_PLAIN);
  Check(R == 2u, "组还能收活时路由回 PENDING 到不了分类（带标记同样归等待作废）；队列也拆了的不带标记 → 现行一类");
}

// ---- 硬件调度下作业超时到期的改判：按组判与抢占探测（jobtimeout.h 的 RkgJobTimeoutExpiryPlan，suspack.h 的 RKG_SUSP_PROBE） ----
// 开发板实测（vkd3d 的 test_raytracing_huge_dispatch，内核日志的开发板时刻 12156～12162 s）：同一个包、同一块开发板，HwSch 1
// 跑 3 次全在 5.6 s 被作业超时杀组，HwSch 0 跑 3 次全在约 32 s 通过。杀组现场的组 5044 见下面的 Board5044。

// 组 5044 杀组时的现场：6 个队列（0～2 是没有作业的软件调度子队列，3～5 是三条硬件队列）
static RKG_JT_EXPIRY_IN
Board5044 (uint32_t Queue)
{
  RKG_JT_EXPIRY_IN In;

  memset(&In, 0, sizeof(In));
  In.HwSch = 1u;
  In.Queue = Queue;
  In.QueueCount = 6u;
  In.InFlight = 0x38u;       // in-flight queues 38
  In.IdleQueues = 0x07u;     // idle 07
  In.BlockedQueues = 0x18u;  // blocked 18：CS 3、CS 4 blocked reason 3、scoreboards 0
  In.ExecQueues = 0x20u;     // CS 5：blocked reason 1、scoreboards 00000033，CSG status_ep_cur 00000004
  In.Fresh = 1u;
  In.GateOk = 1u;
  return In;
}

// 探测确认之后一条队列的离槽记账与回槽：照 group.c 的 RkgCsSlotResetLocked（离槽）、RkgGroupJtProbePassedLocked（探测确认）
// 与 RkgCsSlotProgLocked（回槽）的次序算回槽之后的截止时间。KeepsRunning = 1 时离槽不停表（阻塞且整组空闲）。返回新截止时间。
static uint64_t
ProbeCycle (uint64_t Deadline, uint64_t SentAt, uint64_t AckAt, uint64_t Rebind, uint64_t Tmo, uint32_t KeepsRunning)
{
  uint64_t Remain = 0u, SuspSince = 0u, D = Deadline;

  if (KeepsRunning == 0u) {
    uint64_t AckWait = AckAt - SentAt;
    uint64_t Overdue = (AckAt > Deadline) ? AckAt - Deadline : 0u;

    Remain = RkgJobTimeoutCreditAckWait(RkgJobTimeoutSuspendRemain(AckAt, Deadline, Tmo),
                                        RkgJobTimeoutAckCredit(AckWait, Overdue, 0u, Tmo), Tmo);
    SuspSince = AckAt;
    D = 0u;
  }
  (void)RkgJobTimeoutProbePassed(SuspSince, AckAt, Tmo, &Remain, &D);
  if (SuspSince != 0u) {
    D = RkgJobTimeoutResumeDeadline(Rebind, Remain);
  }
  return D;
}

// 组 4850 与占着端点的组 4860 的现场（D12-ADV-RT:vkd3d-rt，内核日志 6993.525934～6993.526483）：
// 组 4850（CSG 6）state 1、ep_req 90010404、status_ep_cur 00000000、status_state 00000000，同组 in flight 38、idle 07、
// blocked 18、executing 00；CS 3、CS 4 blocked reason 3（SYNC_WAIT、status_wait c1000000、scoreboards 0）；CS 5 blocked
// reason 5（RESOURCE）、req_resource 00000001、scoreboards 00000000。端点被同时在槽的组 4860（CSG 3）占着：status_ep_cur
// 00000004，它的 CS 5 blocked reason 1、scoreboards 000000c3 在执行，它按"同组还有能运行的队列"每 5 s 续期（日志 6994.143748、
// 6994.143775）。组 4850 的 queue 5 自己 5000 ms 到期被判死（deadline 69935259288）、整组被杀、报 GPU_ENGINE_TIMEOUT。
static RKG_JT_EXPIRY_IN
Board4850 (uint32_t Queue)
{
  RKG_JT_EXPIRY_IN In;

  memset(&In, 0, sizeof(In));
  In.HwSch = 1u;
  In.Queue = Queue;
  In.QueueCount = 6u;
  In.InFlight = 0x38u;       // in flight 38
  In.IdleQueues = 0x07u;     // idle 07
  In.BlockedQueues = 0x18u;  // blocked 18：CS 3、CS 4（blocked reason 3、scoreboards 0）
  In.ExecQueues = 0x00u;     // executing 00：本组没有 CS 在执行
  In.Fresh = 1u;
  In.GateOk = 1u;
  In.DueReason = (Queue == 5u) ? RKG_JT_BLOCKED_RESOURCE : RKG_JT_BLOCKED_SYNC_WAIT;
  In.EpOtherGroup = 4860u;   // 组 4860（CSG 3）占着计算端点
  In.EpOtherCurrent = 0x04u; // 它的 CSG status_ep_cur 00000004（[7:0] 计算端点）
  In.EpOtherProgress = 1u;   // 它的 CS 5 在执行（blocked reason 1、scoreboards 000000c3）
  return In;
}

static void
TestJobTimeoutHwsProbe (void)
{
  const uint64_t Tmo = 50000000ull;                  // JobTimeoutMs 缺省 5000（开发板没设）
  const uint64_t Deadline = 121615809470ull;         // CS 3 杀组行的 deadline（100 ns）
  RKG_JT_EXPIRY_IN In;
  SUSP_SIM         S;
  RKG_KILL_IN      K;
  uint32_t         Plan, Exec, i, Ok;
  uint64_t         NowUs, D, Next;

  Section("KMD-RCV-DET hwsch job timeout: group + probe");

  // 哪个 CS 在执行（抢占探测的前提），按开发板的三条 CS 与 CSG 端点
  Check(RkgJobTimeoutCsExecuting(1u, 0x33u, 0x4u) == 1u,
        "[board] CS 5：blocked reason 1（等 scoreboard）、scoreboards 00000033、status_ep_cur 00000004 → 在执行");
  Check(RkgJobTimeoutCsExecuting(3u, 0u, 0x4u) == 0u, "[board] CS 3、CS 4：blocked reason 3（SYNC_WAIT）、scoreboards 0 → 不在执行");
  Exec = 0u;
  Exec |= RkgJobTimeoutCsExecuting(3u, 0u, 0x4u) << 3;
  Exec |= RkgJobTimeoutCsExecuting(3u, 0u, 0x4u) << 4;
  Exec |= RkgJobTimeoutCsExecuting(1u, 0x33u, 0x4u) << 5;
  Check(Exec == 0x20u, "[board] 组 5044 的执行位 = %02x（want 20，只有 CS 5）", Exec);
  Check(RkgJobTimeoutCsExecuting(1u, 0x33u, 0u) == 0u,
        "设想值：CSG 没分到端点（status_ep_cur 0，例如挂起确认时）→ 不算在执行");
  Check(RkgJobTimeoutCsExecuting(0u, 0u, 0x4u) == 0u && RkgJobTimeoutCsExecuting(0u, 0x1u, 0x4u) == 1u,
        "设想值：UNBLOCKED 而 scoreboard 0（没有延后操作）不算；UNBLOCKED 且有 scoreboard 算");
  Check(RkgJobTimeoutCsExecuting(5u, 0x1u, 0x4u) == 0u && RkgJobTimeoutCsExecuting(2u, 0x1u, 0x4u) == 0u,
        "设想值：在等资源（5，RESOURCE）或进展（2）→ 不算在执行，到期照旧杀组");

  // 开发板的现场：CS 3 到期。改动前杀组；改动后按组判，同组 CS 5 能运行，续一份超时
  In = Board5044(3u);
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW,
        "[board] CS 3 在 SYNC_WAIT、同组 CS 5 能运行 → 续期（改动前这里杀组、报 GPU_ENGINE_TIMEOUT）");
  In.StatusPending = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW,
        "[board] 杀组那一刻的诊断行写 refreshed 0（STATUS_UPDATE 在途）：续期不发请求，照样续期");
  In = Board5044(4u);
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW, "[board] CS 4 同样续期");
  D = Deadline + 10000u + Tmo;                       // 到期后约 1 ms 的那次检查续期：Now + 5 s
  Check(D > Deadline + Tmo, "续期之后的截止时间 %llu 在原截止时间加一份超时之后", (unsigned long long)D);
  In = Board5044(3u);
  In.HwSch = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "同一现场在软件调度下：照旧杀组（软件调度的行为不变）");

  // CS 5 自己的单个作业超过 5 s（设想值：派发没有拆成多个作业）：发抢占探测
  In = Board5044(5u);
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_PROBE, "CS 5 到期、它在执行 → 发 SUSPEND 作为抢占探测，不杀组");
  In.StatusPending = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_WAIT,
        "这个槽的 STATUS_UPDATE 还没确认 → 先等一轮（SUSPEND 的状态转换会压住它的确认，100 ms 后判引擎无响应）");
  In = Board5044(5u);
  In.ProbePending = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_WAIT, "探测在途 → 等它的结果，不杀组也不重发");
  In = Board5044(3u);
  In.ProbePending = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_WAIT, "探测在途时同组别的队列到期 → 同样等");
  In = Board5044(5u);
  In.Fresh = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_WAIT,
        "阻塞与执行位还没在这次上槽之后刷新（接口页可能是槽上一个组的）→ 等刷新");
  In = Board5044(5u);
  In.GateOk = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "设想值：预留区不可达、挂起门不开 → 发不了探测，照旧杀组");

  // 挂起探测成功：不杀组，截止时间往后推
  SimInit(&S);
  NowUs = (Deadline + 10000u) / 10u;                 // 到期后约 1 ms 的一轮（µs）
  SimRequest(&S, RKG_SUSP_PROBE, 1u, NowUs);
  Check(S.Writes == 1u && S.Origin == RKG_SUSP_PROBE && S.Waits == 0,
        "探测：写一次 SUSPEND，发起方 10，不加中途抢占的等待计数");
  (void)SimRound(&S, NowUs + 1000u, 1u, 0u, 0u, 0u, &Plan);
  Check(Plan == RKG_ER_SUSPEND_WAIT && S.Kills == 0u, "1 ms 后还没确认 → 等（不杀组）");
  (void)SimRound(&S, NowUs + 802000u, 1u, 1u, 0u, 0u, &Plan);
  Check(Plan == RKG_ER_SUSPEND_OK && S.Reports == 1u && S.Kills == 0u && S.Present == 0u,
        "[board] 802 ms（深递归光追的最长挂起确认）确认 → 离槽、按发起方收尾、没有终止");
  D = RkgJobTimeoutCreditAckWait(RkgJobTimeoutSuspendRemain(Deadline + 8030000u, Deadline, Tmo),
                                 RkgJobTimeoutAckCredit(8020000u, 8030000u, 0u, Tmo), Tmo);
  Check(D == 0u, "只按离槽规则：截止时间已过，保存的剩余是 0，回槽立即再到期（所以探测确认要重给一份超时）");
  Next = ProbeCycle(Deadline, Deadline + 10000u, Deadline + 8030000u, Deadline + 8040000u, Tmo, 0u);
  Check(Next == Deadline + 8040000u + Tmo && Next > Deadline,
        "探测确认：回槽（确认后 1 ms）之后截止时间 = 回槽 + 5 s = %llu，比原截止时间后推 %llu ms",
        (unsigned long long)Next, (unsigned long long)((Next - Deadline) / 10000u));
  Check(RkgJobTimeoutKeepsRunning(1u, 3u, 6u, 0x27u, 0x18u) == 1u,
        "设想值：CS 5 恰在挂起时做完（确认时空闲 27、阻塞 18）→ CS 3 离槽不停表");
  Next = ProbeCycle(Deadline, Deadline + 10000u, Deadline + 8030000u, Deadline + 8040000u, Tmo, 1u);
  Check(Next == Deadline + 8030000u + Tmo && RkgJobTimeoutOffSlotDue(0u, Next, Deadline + 8030000u) == 0u,
        "这样的队列从确认起给一份超时，离槽检查不立即判到期；真卡住时下一次到期再判");
  // 约 30 s 的派发：每 5 s 到期一次、每次探测都确认，6 轮都不杀组
  Ok = 1u;
  D = Deadline;
  for (i = 0u; i < 6u; i++) {
    In = Board5044(5u);
    if (RkgJobTimeoutExpiryPlan(&In) != RKG_JT_EXP_PROBE) {
      Ok = 0u;
    }
    SimInit(&S);
    SimRequest(&S, RKG_SUSP_PROBE, 1u, D / 10u);
    (void)SimRound(&S, D / 10u + 802000u, 1u, 1u, 0u, 0u, &Plan);
    if (Plan != RKG_ER_SUSPEND_OK || S.Kills != 0u) {
      Ok = 0u;
    }
    Next = ProbeCycle(D, D, D + 8020000u, D + 8030000u, Tmo, 0u);
    if (Next <= D) {
      Ok = 0u;
    }
    D = Next;
  }
  Check(Ok != 0u && D - Deadline >= 6u * Tmo, "约 30 s 的单个作业：6 次到期都发探测、都确认、截止时间逐次后推，不杀组");

  // 挂起探测超时：杀组
  Check(RkgSuspLimitUs(RKG_SUSP_PROBE, 900000u) == RKG_SUSP_PROBE_LIMIT_US && RKG_SUSP_PROBE_LIMIT_US == 1700000u,
        "探测的确认上限 1700000 µs（系统抢占窗口，同 RKG_PREEMPT_PROGRESS_LIMIT_US），不是固件上限 4100000 µs");
  SimInit(&S);
  SimRequest(&S, RKG_SUSP_PROBE, 1u, NowUs);
  (void)SimRound(&S, NowUs + RKG_SUSP_PROBE_LIMIT_US - 1u, 1u, 0u, 0u, 0u, &Plan);
  Check(Plan == RKG_ER_SUSPEND_WAIT && S.Kills == 0u, "差 1 µs 到上限、没确认 → 还在等");
  (void)SimRound(&S, NowUs + RKG_SUSP_PROBE_LIMIT_US, 1u, 0u, 0u, 1u, &Plan);
  Check(Plan == RKG_ER_SUSPEND_ESCALATE && S.Escalates == 1u && S.Kills == 1u,
        "设想值（死循环的着色器挂起不确认）：到 1.7 s → 升级终止、杀组");
  memset(&K, 0, sizeof(K));
  K.Cause = RKG_KILL_SUSPEND_TIMEOUT;
  K.HwSch = 1u;
  K.Wddm = 1u;
  K.HasHwContext = 1u;
  K.Live = 1u;
  Check(RkgKillReportPlan(&K) == RKG_KILL_REPORT_INVALIDATE,
        "探测不确认的杀组原因是 suspend timeout：硬件调度、带硬件上下文 → 报 GPU_ENGINE_TIMEOUT，应用收到设备移除");
  Check(Tmo / 10u + RKG_SUSP_PROBE_LIMIT_US < 10000000u,
        "真挂死从最后一次进展到杀组 = 5 s + 1.7 s，小于 d3d12probe -hang 等栅栏的缺省 10 s");
  SimInit(&S);
  SimRequest(&S, RKG_SUSP_ROTATE, 1u, NowUs);
  SimRequest(&S, RKG_SUSP_PROBE, 1u, NowUs + 100u);
  Check(S.Writes == 1u && S.Origin == (RKG_SUSP_ROTATE | RKG_SUSP_PROBE) &&
            RkgSuspLimitUs(S.Origin, 900000u) == RKG_SUSP_PROBE_LIMIT_US,
        "设想值：探测并进在途的轮转挂起 → 不重发，上限按探测取 1.7 s（组已过作业超时，改动前到期即杀）");
  Check((RKG_SUSP_PROBE & (RKG_SUSP_SWAP | RKG_SUSP_ROTATE | RKG_SUSP_VM | RKG_SUSP_PREEMPT | RKG_SUSP_OS | RKG_SUSP_UNLINK |
                           RKG_SUSP_TEST)) == 0u && (RKG_SUSP_ROOM & RKG_SUSP_PROBE) == 0u,
        "探测的发起方 0x10 与其余七种不重叠，不算腾地方");

  // 组 4850 在等组 4860 占着的计算端点（合法排队等资源，不是挂死）：续一份超时，不杀组
  In = Board4850(5u);
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW_RES,
        "[board] CS 5 在等计算端点（blocked reason 5、req_resource 00000001）、本组 executing 00、组 4860 占着端点"
        "（status_ep_cur 00000004）并有进展 → 续一份超时（改动前这里杀组、报 GPU_ENGINE_TIMEOUT）");
  In.StatusPending = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW_RES,
        "[board] 杀组那一刻组 4850 那一行诊断写 refreshed 0（STATUS_UPDATE 在途）：资源续期不向固件发请求，照样续期");
  In = Board4850(3u);
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW,
        "[board] CS 3、CS 4 是 SYNC_WAIT（blocked reason 3、status_wait c1000000），照旧走同组有能运行队列那一支续期"
        "（日志 6993.525934、6993.525943）");
  Ok = 1u;
  for (i = 0u; i < RKG_JT_RES_RENEW_MAX; i++) {
    In = Board4850(5u);
    In.ResRenews = i;
    if (RkgJobTimeoutExpiryPlan(&In) != RKG_JT_EXP_RENEW_RES) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u && RKG_JT_RES_RENEW_MAX == 6u && RKG_JT_RES_RENEW_MAX * Tmo == 300000000ull,
        "连续 6 次到期都续期（%u × 5 s = 30 s）：正在等的组不会在每一次 5 s 到期时被杀", RKG_JT_RES_RENEW_MAX);
  In = Board4850(5u);
  In.ResRenews = RKG_JT_RES_RENEW_MAX;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "连续第 7 次到期（6 次资源续期已用掉）→ 上限用完，走现有的升级路径杀组（只防两个组互相等对方的死循环）");
  In = Board4850(5u);
  Check(RkgJobTimeoutResWait(&In) == 1u,
        "[board] 等资源续期的前提在组 4850 queue 5 的现场成立：续期与\"上限用满\"那一行日志用同一个判定");
  In = Board4850(3u);
  Check(RkgJobTimeoutResWait(&In) == 0u, "[board] CS 3、CS 4 是 SYNC_WAIT 而不是等资源 → 前提不成立");
  // 占着端点的组还在不在动（jobtimeout.h 的 RkgJobTimeoutOwnerProgress）：输入取组 4860 的快照（执行位 20、在飞队列 38），
  // 三条判据各一条，再加真挂死与边界
  NowUs = 70000000000ull;                            // 任取的一轮（100 ns）
  Check(RkgJobTimeoutOwnerProgress(0u, 0x38u, NowUs - Tmo / 2u, 0u, NowUs, Tmo) == 1u,
        "判据一：它的在飞队列在最近一份超时之内有过进展（作业完成、环前进）→ 还在动");
  Check(RkgJobTimeoutOwnerProgress(0x20u, 0x38u, 0u, 0u, NowUs, Tmo) == 1u,
        "[board] 判据二：固件的执行位与它的在飞队列相交（组 4860 的 CS 5 在执行）→ 还在动，没有作业完成也算");
  Check(RkgJobTimeoutOwnerProgress(0u, 0x38u, 0u, NowUs - 1000u, NowUs, Tmo) == 1u,
        "判据三：它在最近一份超时之内续过一份作业超时（它的队列还有能运行的工作）→ 还在动");
  Check(RkgJobTimeoutOwnerProgress(0u, 0x38u, NowUs - 2u * Tmo, NowUs - 2u * Tmo, NowUs, Tmo) == 0u,
        "设想的真挂死：进展与续期都在两份超时之前、执行位里没有它的在飞队列 → 不算活着，等资源的一组照旧杀组");
  Check(RkgJobTimeoutOwnerProgress(0x02u, 0x38u, 0u, 0u, NowUs, Tmo) == 0u,
        "边界：执行位落在没有未完成作业的队列上（02 不在 38 里）→ 不算它的 CS 在执行");
  Check(RkgJobTimeoutOwnerProgress(0u, 0x38u, NowUs - Tmo, NowUs - Tmo, NowUs, Tmo) == 1u &&
        RkgJobTimeoutOwnerProgress(0u, 0x38u, NowUs - Tmo - 1u, NowUs - Tmo - 1u, NowUs, Tmo) == 0u,
        "边界：刚好一份超时之内算有进展，多 1 个 100 ns 就不算");
  Check(RkgJobTimeoutOwnerProgress(0u, 0x38u, NowUs + 1u, NowUs + 1u, NowUs, Tmo) == 0u &&
        RkgJobTimeoutOwnerProgress(0u, 0x38u, 0u, 0u, NowUs, Tmo) == 0u,
        "边界：时刻比现在新（记账不一致）与为 0 都按\"没有\"算，相减不下溢");
  // 占着端点的组没有进展、或没有别的组占着端点：照旧杀组
  In = Board4850(5u);
  In.EpOtherProgress = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：组 4860 占着端点但这一轮没有进展（CS 没在执行、最近一份超时之内没续期也没有作业完成）→ 照旧杀组");
  In = Board4850(5u);
  In.EpOtherCurrent = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：没有别的组分到端点（status_ep_cur 0，端点空着）→ 等资源说不通，照旧杀组");
  In = Board4850(5u);
  In.EpOtherGroup = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "设想值：在槽的其它组都没有端点（单进程跑这一条）→ 照旧杀组");
  In = Board4850(5u);
  In.Fresh = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_WAIT,
        "位图还没在这次上槽之后刷新 → 等刷新，不续期也不杀组（与其余几支同一口径）");
  In = Board4850(5u);
  In.ExecQueues = 0x20u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_PROBE,
        "设想值：本组自己也有 CS 在执行 → 走抢占探测那一支，不按资源续期（两支互斥）");
  In = Board4850(5u);
  In.DueReason = RKG_JT_BLOCKED_SYNC_WAIT;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：到期的队列自己在等同步对象（blocked reason 3）而不是等资源 → 资源那一支不适用，照旧杀组");
  In = Board4850(5u);
  In.HwSch = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "[board] 同一现场在软件调度下：照旧到期即杀组（软件调度路径不变）");

  // 真挂死的老用例照旧杀组
  memset(&In, 0, sizeof(In));
  In.HwSch = 1u;
  In.QueueCount = 1u;
  In.InFlight = 0x1u;
  In.BlockedQueues = 0x1u;
  In.Fresh = 1u;
  In.GateOk = 1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "[board] 单队列 SYNC_WAIT（blocked reason 3、scoreboards 0）、整组阻塞（kmtsmoke 的挂死）→ 杀组");
  In.BlockedQueues = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：能运行（不空闲也不阻塞）、没有 CS 在执行、阻塞原因是 UNBLOCKED、别的在槽组都没有端点 → 杀组。"
        "口径已改：改动前\"一直等资源\"也走这一条；现在 blocked reason 5 加上另一个在槽组占着端点并有进展时改为续期"
        "（上面组 4850 的用例），所以这里先把阻塞原因写成 UNBLOCKED");
  In.DueReason = RKG_JT_BLOCKED_RESOURCE;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：同一现场改成一直等资源（blocked reason 5），但单队列、单进程、没有别的组占着端点 → 仍然杀组");
  In = Board5044(3u);
  In.InFlight = 0x18u;
  In.IdleQueues = 0x27u;
  In.ExecQueues = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
        "设想值：CS 5 做完而 CS 3、CS 4 仍在 SYNC_WAIT（整组阻塞或空闲，没有能解开它的队列）→ 杀组");
  In = Board5044(3u);
  In.BlockedQueues = 0x38u;
  In.ExecQueues = 0u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "设想值：三条都在 SYNC_WAIT → 杀组");
  memset(&In, 0, sizeof(In));
  In.HwSch = 1u;
  In.Fresh = 1u;
  In.GateOk = 1u;
  In.InFlight = 0x1u;
  In.ExecQueues = 0x1u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "边界：QueueCount 0 → 杀组（不改判）");
  In.QueueCount = 2u;
  In.Queue = 2u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL, "边界：队列下标越界 → 杀组");
  In.QueueCount = 32u;
  In.Queue = 31u;
  In.InFlight = 0x80000001u;
  In.ExecQueues = 0x80000000u;
  Check(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_PROBE, "边界：32 个队列、最后一条在执行 → 探测");
  // 软件调度：任意现场都照旧杀组
  Ok = 1u;
  for (i = 0u; i < 64u; i++) {
    In = Board5044(3u + (i % 3u));
    In.HwSch = 0u;
    In.Fresh = (i >> 2) & 1u;
    In.ProbePending = (i >> 3) & 1u;
    In.StatusPending = (i >> 4) & 1u;
    In.GateOk = (i >> 5) & 1u;
    if (RkgJobTimeoutExpiryPlan(&In) != RKG_JT_EXP_KILL) {
      Ok = 0u;
    }
  }
  Check(Ok != 0u, "软件调度：64 种现场都杀组（与改动前相同）");
}

// 杀组之后的上报判定（killplan.h 的 RkgKillReportPlan）、事件轮认原因（RkgKillCauseOfFlags）与两个名字函数。
// 开发板实测（HwSch = 1、HwFlipQueue = 1、EngineReset = 0，d3d12probe -hang）：
//   W sched: CSG 5 progress timeout (group 4116)
//   I sched: group 4116 killed (destroyed 0 timedout 1 fatal_queues 00000000)
// 组带硬件上下文、没有待作废标记，应用拿到的设备移除原因是 S_OK（hr=0x00000000）。
// 开发板实测（软件调度，kmtsmoke -LongMs 12000）：作业超时杀组 4107，fence 92111 以 0xc00000b5 带错完成，设备没有丢失
// （系统事件 4101、141 为 0），应用没有收到设备移除。
// 开发板实测（软件调度，kmtsmoke -FatalPreempt）：CS_FATAL 异常 0x4a，group 4099 killed (destroyed 0 timedout 0
// fatal_queues 00000001)。其余组合是设想值，逐个原因、逐种调度方式核对。
static void
TestKillReportPlan (void)
{
  // 每个原因是不是"组的工作因错误被丢弃、应用必须知道"的一类。不写数组长度：新增原因而这里没有补一项时，下面的
  // 长度核对编译失败。
  static const unsigned char JobError[] = {
    1u,   // RKG_KILL_JOB_TIMEOUT
    1u,   // RKG_KILL_SUSPEND_TIMEOUT
    1u,   // RKG_KILL_PROGRESS_TIMER
    1u,   // RKG_KILL_CS_FATAL
    1u,   // RKG_KILL_SUSPEND_FAULT
    1u,   // RKG_KILL_HEAP_GROW
    1u,   // RKG_KILL_QUEUE_STOP
    1u,   // RKG_KILL_BIND_FAIL
    0u,   // RKG_KILL_PAGE_FAULT：页错误路径自己报
    0u,   // RKG_KILL_DESTROY
    0u,   // RKG_KILL_VM_CLOSE
  };
  typedef char KillTableMatchesEnum[(sizeof(JobError) == (size_t)RKG_KILL_CAUSE_COUNT) ? 1 : -1];
  RKG_KILL_IN In;
  unsigned    c, k, Bad = 0u, Named = 0u;

  Section("KMD-RCV-DET kill report plan");

  // 开发板实测的三处杀组
  memset(&In, 0, sizeof(In));
  In.Cause = RkgKillCauseOfFlags(0u, 1u);            // destroyed 0 timedout 1
  In.HwSch = 1u;
  In.Wddm = 1u;
  In.HasHwContext = 1u;
  In.Live = 1u;
  Check(In.Cause == RKG_KILL_PROGRESS_TIMER && RkgKillReportPlan(&In) == RKG_KILL_REPORT_INVALIDATE,
        "[board] HwSch 1, group 4116 killed on CSG 5 with timedout 1 (firmware progress timer), hw context present, not "
        "marked: cause %s, plan %s (want GPU_ENGINE_TIMEOUT: mark and report after the lock)", RkgKillCauseName(In.Cause),
        RkgKillReportName(RkgKillReportPlan(&In)));
  In.PendInvalidate = 1u;
  Check(RkgKillReportPlan(&In) == RKG_KILL_REPORT_NONE, "same group already marked: plan %s (want none, reported once)",
        RkgKillReportName(RkgKillReportPlan(&In)));
  memset(&In, 0, sizeof(In));
  In.Cause = RKG_KILL_JOB_TIMEOUT;
  In.Wddm = 1u;
  In.Live = 1u;
  Check(RkgKillReportPlan(&In) == RKG_KILL_REPORT_DMA_FAULT,
        "[board] software scheduling, job timeout kills group 4107 (fence 92111 failed with 0xc00000b5, the device "
        "was not removed): plan %s (want DMA_PAGE_FAULTED with va 0 and the vendor code)", RkgKillReportName(RkgKillReportPlan(&In)));
  In.Cause = RkgKillCauseOfFlags(0u, 0u);            // destroyed 0 timedout 0 fatal_queues 00000001
  Check(In.Cause == RKG_KILL_CS_FATAL && RkgKillReportPlan(&In) == RKG_KILL_REPORT_DMA_FAULT,
        "[board] software scheduling, CS_FATAL 0x4a kills group 4099 (fatal_queues 00000001): cause %s, plan %s (want "
        "DMA_PAGE_FAULTED)", RkgKillCauseName(In.Cause), RkgKillReportName(RkgKillReportPlan(&In)));
  In.EngineFaulted = 1u;
  Check(RkgKillReportPlan(&In) == RKG_KILL_REPORT_NONE,
        "CS_FATAL 0x41 judges the engine dead before the kill (Faulted 1): plan %s (want none, the TDR removes the device)",
        RkgKillReportName(RkgKillReportPlan(&In)));
  Check(RkgKillCauseOfFlags(1u, 1u) == RKG_KILL_DESTROY && RkgKillCauseOfFlags(1u, 0u) == RKG_KILL_DESTROY,
        "event round: a destroyed group is a context destroy whatever else is set (no report)");

  // 逐个原因 × 调度方式与现场
  for (c = 0u; c < (unsigned)RKG_KILL_CAUSE_COUNT; c++) {
    uint32_t WantHw = JobError[c] ? RKG_KILL_REPORT_INVALIDATE : RKG_KILL_REPORT_NONE;
    uint32_t WantNoCtx = JobError[c] ? RKG_KILL_REPORT_NOCTX : RKG_KILL_REPORT_NONE;
    uint32_t WantSw = JobError[c] ? RKG_KILL_REPORT_DMA_FAULT : RKG_KILL_REPORT_NONE;
    uint32_t Got[8];

    memset(&In, 0, sizeof(In));
    In.Cause = (RKG_KILL_CAUSE)c;
    In.Wddm = 1u;
    In.Live = 1u;
    In.HwSch = 1u;
    In.HasHwContext = 1u;
    Got[0] = RkgKillReportPlan(&In);                 // 硬件调度、带硬件上下文
    In.HasHwContext = 0u;
    Got[1] = RkgKillReportPlan(&In);                 // 硬件调度、没有硬件上下文
    In.HwSch = 0u;
    Got[2] = RkgKillReportPlan(&In);                 // 软件调度、WDDM 组
    In.Wddm = 0u;
    Got[3] = RkgKillReportPlan(&In);                 // 软件调度、非 WDDM 组
    In.Wddm = 1u;
    In.WaitForTdr = 1u;
    Got[4] = RkgKillReportPlan(&In);                 // 软件调度、挂起超时扣着上报等 TDR
    In.WaitForTdr = 0u;
    In.Live = 0u;
    Got[5] = RkgKillReportPlan(&In);                 // 组进来时已终止过
    In.Live = 1u;
    In.EngineFaulted = 1u;
    Got[6] = RkgKillReportPlan(&In);                 // 引擎已判死
    In.EngineFaulted = 0u;
    In.HwSch = 1u;
    In.HasHwContext = 1u;
    In.PendInvalidate = 1u;
    Got[7] = RkgKillReportPlan(&In);                 // 硬件调度、已带标记
    k = (Got[0] == WantHw) + (Got[1] == WantNoCtx) + (Got[2] == WantSw) + (Got[3] == RKG_KILL_REPORT_NONE) +
        (Got[4] == RKG_KILL_REPORT_NONE) + (Got[5] == RKG_KILL_REPORT_NONE) + (Got[6] == RKG_KILL_REPORT_NONE) +
        (Got[7] == RKG_KILL_REPORT_NONE);
    if (k != 8u) {
      Bad++;
      printf("  cause %u (%s): plans %u %u %u %u %u %u %u %u, want %u %u %u 0 0 0 0 0\n", c,
             RkgKillCauseName((RKG_KILL_CAUSE)c), Got[0], Got[1], Got[2], Got[3], Got[4], Got[5], Got[6], Got[7], WantHw,
             WantNoCtx, WantSw);
    }
    if (strcmp(RkgKillCauseName((RKG_KILL_CAUSE)c), "unknown cause") != 0) {
      Named++;
    }
  }
  Check(Bad == 0u, "%u cause(s) x 8 situations: every job-error cause is reported in both scheduling modes (hw context -> "
        "GPU_ENGINE_TIMEOUT, no hw context -> one reason line, software scheduling -> DMA_PAGE_FAULTED); destroy, VM close and "
        "page fault are not reported here; engine faulted, TDR held, already terminated or already marked -> none (%u bad)",
        (unsigned)RKG_KILL_CAUSE_COUNT, Bad);
  Check(Named == (unsigned)RKG_KILL_CAUSE_COUNT && strcmp(RkgKillCauseName(RKG_KILL_CAUSE_COUNT), "unknown cause") == 0 &&
        strcmp(RkgKillReportName(RKG_KILL_REPORT_DMA_FAULT), "DMA_PAGE_FAULTED") == 0 &&
        strcmp(RkgKillReportName(9u), "unknown") == 0,
        "every cause has a name (%u of %u), the out-of-range value reads 'unknown cause', report names read back",
        Named, (unsigned)RKG_KILL_CAUSE_COUNT);
  (void)sizeof(KillTableMatchesEnum);
}

// 引擎复位窗口里的上报判定（RkgHwqWinOpen / RkgHwqWinPlan / RkgHwqWinResume）。
// 开发板实测（硬件调度打开，引擎超时注入之后）：536.815 s 系统调 ResetHwEngine，驱动在 DDI 内自行复位，536.837 s 回成功；
// 随后调度线程执行暂存的系统上下文分页提交（进度值 4294970219～4294970221），给节点 0 报 MONITORED_FENCE_SIGNALED，
// 这一次的进度值 4294970220（上一次 4294970219，该队列已提交的最大值 4294970221），dxgmms2 以 0x119 子类型 0x10 终止系统。
// 其余输入（DMA_COMPLETED、DMA_PREEMPTED 的号、视频节点）是设想值；DXGK_INTERRUPT_TYPE 没有"未定"一类的取值，另输入 0
// 与 SDK 之外的 21 各一次。
static void
TestResetWindow (void)
{
  RKG_HWQ_WIN Win[RKG_HWQ_WIN_NODES];
  RKG_HWQ_WIN Out;
  uint32_t    R = 99u;
  uint32_t    A;
  uint32_t    i;

  Section("KMD-HWS-SUB-FENCE reports in the engine reset window");
  memset(Win, 0, sizeof(Win));

  // 窗口外：仍然报
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970219ull, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED,
        "开发板实测：ResetHwEngine 之前节点 0 报 MONITORED_FENCE_SIGNALED 4294970219 → 照常报（窗口没开）");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_DMA_COMPLETED, 100u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED, "窗口外 DMA_COMPLETED 100 → 照常报");
  A = RkgHwqWinPlan(NULL, RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 1u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NO_NODE, "载荷不属于有窗口的节点（W 为 NULL）→ 照常报");

  // ResetHwEngine 成功返回：开节点 0 的窗口
  RkgHwqWinOpen(&Win[0]);
  Check(Win[0].Open == 1u && Win[0].Held == 0u, "ResetHwEngine 成功返回 → 节点 0 窗口开，计数为 0");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970220ull, &R);
  Check(A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_COMPLETION && Win[0].HeldSignal == 1u &&
        Win[0].Progress == 4294970220ull,
        "开发板实测：ResetHwEngine 已返回、Resume 未进入，节点 0 报 MONITORED_FENCE_SIGNALED 4294970220（上次 4294970219，"
        "已提交最大 4294970221）→ 压住，记进度值 4294970220");
  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_REPLAY && R == RKG_HWQ_WIN_R_REPLAY && Out.HeldSignal == 1u && Out.Progress == 4294970220ull &&
        Out.Held == 1u, "开发板实测的同一窗口：ResumeHwEngine 进入 → 补报一次栅栏中断，进度值 4294970220");
  Check(Win[0].Open == 0u && Win[0].Held == 0u, "补报之后窗口关闭、计数清零");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970221ull, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED, "Resume 之后同一节点报 4294970221 → 照常报");

  // 窗口里连着三笔系统分页提交（4294970219～4294970221），补报取最大值，值单调
  RkgHwqWinOpen(&Win[0]);
  (void)RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970220ull, &R);
  (void)RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970221ull, &R);
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970219ull, &R);
  Check(A == RKG_HWQ_WIN_HOLD && Win[0].Progress == 4294970221ull && Win[0].HeldSignal == 3u,
        "窗口里 4294970220、4294970221、再到乱序的 4294970219 → 都压住，记的最大值保持 4294970221（不回退）");
  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_REPLAY && Out.Progress == 4294970221ull && Out.HeldSignal == 3u,
        "Resume → 补报一次，值为当时最大值 4294970221");

  // DMA_COMPLETED 与 DMA_PAGE_FAULTED：合成最大完成号，32 位回绕比较
  RkgHwqWinOpen(&Win[0]);
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_DMA_COMPLETED, 0xFFFFFFF0u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_COMPLETION && Win[0].Fence == 0xFFFFFFF0u,
        "窗口内 DMA_COMPLETED 0xFFFFFFF0 → 压住");
  (void)RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_DMA_PAGE_FAULTED, 0x00000003u, &R);
  (void)RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_DMA_COMPLETED, 0xFFFFFFF8u, &R);
  Check(Win[0].Fence == 0x00000003u && Win[0].HeldDma == 3u,
        "随后 DMA_PAGE_FAULTED 3（回绕后更新）与 DMA_COMPLETED 0xFFFFFFF8（更旧）→ 最大完成号取 3");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_DMA_PREEMPTED, 77u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && Win[0].HeldPreempt == 1u && Win[0].PreemptFence == 77u, "窗口内 DMA_PREEMPTED 77 → 压住");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_NATIVE_FENCE_SIGNALED, 0u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_COMPLETION, "窗口内 NATIVE_FENCE_SIGNALED → 压住（dxgmms2 同样判 0x10）");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_GPU_ENGINE_TIMEOUT, 0u, &R);
  Check(A == RKG_HWQ_WIN_DROP && R == RKG_HWQ_WIN_R_TIMEOUT && Win[0].Dropped == 1u && Win[0].Held == 5u,
        "窗口内 GPU_ENGINE_TIMEOUT → 丢弃、不计入压住数");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SCHEDULING_LOG_INTERRUPT, 0u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NOT_GATED,
        "窗口内 SCHEDULING_LOG_INTERRUPT（15）→ 照常报（dxgmms2 对这一类型不查节点的复位状态）");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED, 5u, &R);
  i = (A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_SYS_GATED) ? 1u : 0u;
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED, 0u, &R);
  i += (A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_SYS_GATED) ? 1u : 0u;
  Check(i == 2u && Win[0].HeldFault == 1u && Win[0].HeldSusp == 1u && Win[0].Held == 7u,
        "窗口内 HWQUEUE_PAGE_FAULTED（12）与 SUSPEND_CONTEXT_COMPLETED（17）→ 压住（dxgmms2 对这两类同样查节点的复位状态），"
        "压住数各加 1");
  A = RkgHwqWinPlan(&Win[0], 0u, 0u, &R);
  i = (A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NOT_GATED) ? 1u : 0u;
  A = RkgHwqWinPlan(&Win[0], 21u, 0u, &R);
  i += (A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NOT_GATED) ? 1u : 0u;
  Check(i == 2u && Win[0].Held == 7u, "窗口内类型 0 与 SDK 之外的 21 → 照常报，不计数");

  // 另一节点不受影响
  A = RkgHwqWinPlan(&Win[1], RKG_HWQ_INT_DMA_COMPLETED, 12u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED && Win[1].Held == 0u,
        "节点 0 窗口开着时视频节点 1 报 DMA_COMPLETED 12 → 照常报");

  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_REPLAY && Out.HeldDma == 3u && Out.Fence == 3u && Out.HeldPreempt == 1u && Out.PreemptFence == 77u &&
        Out.HeldSignal == 1u && Out.Dropped == 1u && Out.HeldSusp == 1u && Out.HeldFault == 1u,
        "Resume → 补报 DMA_COMPLETED 3、DMA_PREEMPTED 77 与一次栅栏中断，带出丢弃的引擎超时 1 次、压住的挂起完成 1 笔与"
        "硬件队列页错误 1 笔");

  // Resume 时没有压住的上报 → 不补报
  RkgHwqWinOpen(&Win[0]);
  (void)RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_GPU_ENGINE_TIMEOUT, 0u, &R);
  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_EMPTY && Out.Held == 0u && Out.Dropped == 1u,
        "窗口开着、只丢过一次引擎超时 → Resume 不补报（原因：窗口空）");
  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_NOT_OPEN && Out.Open == 0u,
        "没有开着的窗口时进入 Resume（ResetHwEngine 没有成功返回）→ 不补报");
  A = RkgHwqWinResume(NULL, NULL, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_NOT_OPEN, "W、Out 为 NULL → 不补报，不访问空指针");
  Check(strcmp(RkgHwqWinTypeName(RKG_HWQ_INT_MONITORED_FENCE_SIGNALED), "MONITORED_FENCE_SIGNALED") == 0 &&
        strcmp(RkgHwqWinTypeName(21u), "other") == 0 && strcmp(RkgHwqWinReasonName(RKG_HWQ_WIN_R_COUNT), "?") == 0,
        "日志名：类型 11 → MONITORED_FENCE_SIGNALED，21 → other，未定义的原因 → ?");
}

// 系统不再调 ResumeHwEngine 时关窗口（RkgHwqWinAbandon）：整卡复位（ResetFromTimeout 返回之前）、StopDevice、StartDevice。
// 开发板实测的那一次上报（节点 0 的 MONITORED_FENCE_SIGNALED，进度值 4294970220）作为窗口里压住的内容；系统随后改走
// 整卡复位而不调 Resume 是设想的去向（开发板上那一次是蓝屏）。
static void
TestResetWindowAbandon (void)
{
  RKG_HWQ_WIN W;
  RKG_HWQ_WIN Out;
  uint32_t    R = 99u;
  uint32_t    A;

  Section("KMD-HWS-SUB-FENCE reset window abandoned by adapter reset and device stop/start");
  memset(&W, 0, sizeof(W));

  RkgHwqWinOpen(&W);
  (void)RkgHwqWinPlan(&W, RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970220ull, &R);
  A = RkgHwqWinAbandon(&W, &Out, &R);
  Check(A == RKG_HWQ_WIN_DISCARD && R == RKG_HWQ_WIN_R_DISCARD && Out.Open == 1u && Out.Held == 1u && Out.HeldSignal == 1u &&
        Out.Progress == 4294970220ull,
        "开发板实测的压住内容（节点 0 MONITORED_FENCE_SIGNALED 4294970220）、系统改走整卡复位 → 关窗口，压住的 1 次丢弃，"
        "行里带出进度值 4294970220");
  Check(W.Open == 0u && W.Held == 0u && W.Progress == 0u, "关窗口之后计数清零");
  A = RkgHwqWinPlan(&W, RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 4294970221ull, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED,
        "整卡复位的清理期里同一节点报 4294970221 → 照常报（不再压住，清理期的分页栅栏能送到系统）");

  RkgHwqWinOpen(&W);
  (void)RkgHwqWinPlan(&W, RKG_HWQ_INT_DMA_COMPLETED, 0xFFFFFFF0u, &R);
  (void)RkgHwqWinPlan(&W, RKG_HWQ_INT_GPU_ENGINE_TIMEOUT, 0u, &R);
  A = RkgHwqWinAbandon(&W, &Out, &R);
  Check(A == RKG_HWQ_WIN_DISCARD && Out.HeldDma == 1u && Out.Fence == 0xFFFFFFF0u && Out.Dropped == 1u,
        "窗口里压住 DMA_COMPLETED 0xFFFFFFF0、丢过一次引擎超时，StopDevice → 丢弃，带出完成号与丢弃数");

  RkgHwqWinOpen(&W);
  A = RkgHwqWinAbandon(&W, &Out, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_EMPTY && W.Open == 0u,
        "窗口开着而什么都没压住，整卡复位 → 关窗口（原因：窗口空）");
  A = RkgHwqWinAbandon(&W, &Out, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_NOT_OPEN, "窗口已关（Resume 已正常进入过）时 StartDevice → 不动作");
  A = RkgHwqWinAbandon(NULL, NULL, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_NOT_OPEN, "W、Out 为 NULL → 不动作，不访问空指针");

  RkgHwqWinOpen(&W);
  (void)RkgHwqWinPlan(&W, RKG_HWQ_INT_MONITORED_FENCE_SIGNALED, 7u, &R);
  (void)RkgHwqWinAbandon(&W, &Out, &R);
  A = RkgHwqWinResume(&W, &Out, &R);
  Check(A == RKG_HWQ_WIN_NOTHING && R == RKG_HWQ_WIN_R_NOT_OPEN,
        "整卡复位关过窗口之后系统仍调了 Resume → 不补报（压住的已丢弃，不会补报两次）");
  Check(strcmp(RkgHwqWinReasonName(RKG_HWQ_WIN_R_DISCARD), "?") != 0, "日志名：R_DISCARD 有英文原因");
}

// 复位窗口里的类型 17（挂起完成）与 12（硬件队列页错误）：窗口里压住，关窗之后补报。
// 依据：dxgmms2.sys 10.0.26100.9444 的 VidSchiProcessIsrSuspendContextCompleted 与 VidSchiProcessIsrHwQueuePageFaulted
// 与完成类一样查节点的复位状态，状态字为 2（ResetHwEngine 成功返回到 ResumeHwEngine 进入）时以 0x119 子类型 0x10 终止
// 系统；状态 1 或节点位图为 1 时静默丢弃（反汇编，见模块文档）。挂起完成的载荷（运行时句柄与栅栏）不带节点序，门控对
// 它取节点 0：本驱动只有节点 0 是硬件调度节点。
// 开发板实测的输入：挂起栅栏 1（没有组的上下文挂起与在槽组挂起的 `fence 1`）；组 4114 的运行时句柄
// FFFF930486294E30、驱动句柄 FFFF930487573140（系统直接判超时那一次的作废行）；硬件队列页错误的进度值 2044、运行时队列
// 句柄 FFFFC20006632F30（组 4103 CSG 3 CS 1 的那条队列）。DXGK_INTERRUPT_TYPE 没有"未定"一类的取值。
static void
TestResetWindowSysGated (void)
{
  RKG_HWQ_WIN Win[RKG_HWQ_WIN_NODES];
  RKG_HWQ_WIN Out;
  const uint64_t Rt = 0xFFFF930486294E30ull;   // 开发板实测：组的运行时上下文句柄
  const uint64_t Drv = 0xFFFF930487573140ull;  // 开发板实测：驱动句柄
  uint32_t    R = 99u;
  uint32_t    Why = 99u;
  uint32_t    A;
  uint32_t    i;

  Section("KMD-HWS-SUSP-CTX suspend completions and hw queue page faults in the engine reset window");
  memset(Win, 0, sizeof(Win));

  // 窗口外：仍然报
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED, 0u, &R);
  i = (A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED) ? 1u : 0u;
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED, 2044u, &R);
  i += (A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED) ? 1u : 0u;
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SCHEDULING_LOG_INTERRUPT, 0u, &R);
  i += (A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED) ? 1u : 0u;
  Check(i == 3u && Win[0].HeldSusp == 0u && Win[0].HeldFault == 0u,
        "窗口没开时挂起完成、硬件队列页错误与调度日志三种上报 → 都照常报（与改动前相同）");

  // ResetHwEngine 成功返回：开节点 0 的窗口
  RkgHwqWinOpen(&Win[0]);
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED, 0u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_SYS_GATED && Win[0].HeldSusp == 1u && Win[0].Held == 1u,
        "窗口里挂起完成（开发板实测栅栏 1）→ 压住，原因写 dxgmms2 对这一类型查节点的复位状态，压住数加 1");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED, 2044u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && R == RKG_HWQ_WIN_R_SYS_GATED && Win[0].HeldFault == 1u && Win[0].Held == 2u,
        "窗口里硬件队列页错误（开发板实测进度值 2044）→ 压住，压住数加 1");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED, 2045u, &R);
  Check(A == RKG_HWQ_WIN_HOLD && Win[0].HeldFault == 2u && Win[0].Held == 3u,
        "窗口里第二笔硬件队列页错误 → 同样压住，只计数（载荷只留第一笔，见 RkgHwqWinHoldFault）");
  A = RkgHwqWinPlan(&Win[0], RKG_HWQ_INT_SCHEDULING_LOG_INTERRUPT, 0u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NOT_GATED && Win[0].Held == 3u,
        "窗口里调度日志满（15）→ 仍照常报（dxgmms2 对这一类型不查节点的复位状态），不计数");
  A = RkgHwqWinPlan(NULL, RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED, 0u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_NO_NODE,
        "载荷不属于有窗口的节点（门控没有取到节点）→ 照常报");

  // 关窗：压住过挂起完成与页错误 → REPLAY
  A = RkgHwqWinResume(&Win[0], &Out, &R);
  Check(A == RKG_HWQ_WIN_REPLAY && R == RKG_HWQ_WIN_R_REPLAY && Out.HeldSusp == 1u && Out.HeldFault == 2u && Out.Held == 3u,
        "只压住挂起完成与页错误时 ResumeHwEngine 进入 → 补报（挂起完成 1 笔、页错误 2 笔），窗口关闭");
  Check(Win[0].Open == 0u && Win[0].HeldSusp == 0u && Win[0].HeldFault == 0u, "补报之后窗口与两类计数都清零");

  // 另一节点不受影响
  RkgHwqWinOpen(&Win[0]);
  A = RkgHwqWinPlan(&Win[1], RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED, 0u, &R);
  Check(A == RKG_HWQ_WIN_REPORT && R == RKG_HWQ_WIN_R_CLOSED && Win[1].HeldSusp == 0u,
        "节点 0 窗口开着时视频节点报挂起完成 → 照常报（挂起完成只查节点 0 的窗口）");

  // 补报的重判：组上留了待补报标记时，按 RkgHwqSuspendReportPlan 重判
  Check(RkgHwqWinSuspendReplayPlan(0u, Rt, Drv, 0u, &Why) == RKG_HWQ_WIN_REPLAY_SKIP && Why == 99u,
        "组上没有待补报标记 → 不补报（原因栏不动）");
  Check(RkgHwqWinSuspendReplayPlan(1u, Rt, Drv, 0u, &Why) == RKG_HWQ_WIN_REPLAY_SEND &&
        Why == RKG_HWQ_SUSP_RPT_SEND,
        "开发板实测的组（运行时句柄 FFFF930486294E30、驱动句柄 FFFF930487573140）带待补报标记 → 补报");
  Check(RkgHwqWinSuspendReplayPlan(1u, Rt, Drv, 1u, &Why) == RKG_HWQ_WIN_REPLAY_DROP &&
        Why == RKG_HWQ_SUSP_RPT_DESTROYED,
        "带标记而组已销毁 → 不补报（系统那一侧的句柄对象可能已释放，原因 DESTROYED）");
  Check(RkgHwqWinSuspendReplayPlan(1u, 0u, Drv, 0u, &Why) == RKG_HWQ_WIN_REPLAY_DROP &&
        Why == RKG_HWQ_SUSP_RPT_NO_RT,
        "带标记而组上没有运行时句柄 → 不补报（系统会读地址 8，原因 NO_RT）");
  Check(RkgHwqWinSuspendReplayPlan(1u, Drv, Drv, 0u, &Why) == RKG_HWQ_WIN_REPLAY_DROP &&
        Why == RKG_HWQ_SUSP_RPT_DRIVER,
        "带标记而运行时句柄等于驱动句柄（取错了句柄）→ 不补报（原因 DRIVER）");

  Check(strcmp(RkgHwqWinReasonName(RKG_HWQ_WIN_R_SYS_GATED), "?") != 0 &&
        strcmp(RkgHwqWinReasonName(RKG_HWQ_WIN_R_NOT_GATED), "?") != 0,
        "日志名：两个原因都有英文说明");
}

// 引擎复位 DDI 里的等待与上限（RkgHwqResetStepPlan / RkgHwqResetStepSeq）。
// 开发板实测（硬件调度打开，引擎超时注入，ResetHwEngine 在 DDI 内自行复位、回成功）：
//   536.815233 栅栏现场最后一行 → 536.815251 取到 HwGate 之后的第一行：取门不超过 18 us；
//   536.815343 MCU 停 → 536.836986 sched: post-reset (ok)：硬件步骤 ②～⑦ 约 21643 us（其中 MCU 启动 115 us、
//   CFG 应答 536.832037 → 536.836952 约 4915 us）；
//   536.837016 → 536.837062：补进待作废组与作废回调（0 个上下文）合计 46 us，两步各按 46 us 输入。
// 之后的开窗口、Resume 各步在那一次没有走到（蓝屏），按 0 us 输入；"之后某一步不应答"按 Resume 的 PING 到 100 ms 上限
// 不应答输入（设想）。
static void
TestResetSteps (void)
{
  static const uint32_t Step[8] = {
    RKG_HWQ_RSTEP_GATE, RKG_HWQ_RSTEP_HW, RKG_HWQ_RSTEP_PEND, RKG_HWQ_RSTEP_INVALIDATE,
    RKG_HWQ_RSTEP_WINDOW, RKG_HWQ_RSTEP_REPLAY, RKG_HWQ_RSTEP_RESUME_GATE, RKG_HWQ_RSTEP_PING,
  };
  uint32_t           St[8] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
  uint64_t           Us[8] = { 18u, 21643u, 46u, 46u, 0u, 0u, 0u, 0u };
  RKG_HWQ_RSTEP_PLAN P;
  uint32_t           i, A, Bad = 0u, Sum;

  Section("KMD-RCV-TDR engine reset DDI waits and limits");

  for (i = 0; i < RKG_HWQ_RSTEP_COUNT; i++) {
    uint32_t L = RkgHwqResetStepLimitMs(i);

    A = RkgHwqResetStepPlan(i, RKG_HWQ_RSTEP_ST_TIMEOUT, (uint64_t)L * 1000u + 1u, &P);
    if (L == 0u || A != RKG_HWQ_RSTEP_FAIL || P.Reason != RKG_HWQ_RSTEP_R_TIMEOUT || strcmp(RkgHwqResetStepName(i), "?") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0u, "表里 9 步每一步都有上限（> 0 ms）与名字，超时的去向都是失败返回（不合格 %u 步）", Bad);

  A = RkgHwqResetStepSeq(Step, St, Us, 5u, &P);
  Check(A == 5u && P.Action == RKG_HWQ_RSTEP_NEXT && P.Reason == RKG_HWQ_RSTEP_R_OK,
        "开发板实测的 ResetHwEngine 序列：取门 18 us、硬件步骤 21643 us（固件重载成功）、补进与作废各 46 us、开窗口 → "
        "每步都在上限内，DDI 回成功");
  St[7] = RKG_HWQ_RSTEP_ST_TIMEOUT;
  Us[7] = 100120u;
  A = RkgHwqResetStepSeq(Step, St, Us, 8u, &P);
  Check(A == 7u && P.Action == RKG_HWQ_RSTEP_FAIL && P.Reason == RKG_HWQ_RSTEP_R_TIMEOUT && P.LimitMs == 100u,
        "开发板实测的序列（固件重载成功）之后 Resume 的 PING 100 ms 不应答 → 停在第 8 步（下标 7），失败返回");
  St[7] = RKG_HWQ_RSTEP_ST_OK;
  St[6] = RKG_HWQ_RSTEP_ST_TIMEOUT;
  Us[6] = 1000000u;
  A = RkgHwqResetStepSeq(Step, St, Us, 8u, &P);
  Check(A == 6u && P.Reason == RKG_HWQ_RSTEP_R_TIMEOUT && P.LimitMs == RKG_HWQ_RESET_GATE_MS,
        "同一序列里 Resume 取 HwGate 1000 ms 拿不到 → 停在 Resume 取门，失败返回");
  St[1] = RKG_HWQ_RSTEP_ST_ERROR;
  A = RkgHwqResetStepSeq(Step, St, Us, 8u, &P);
  Check(A == 1u && P.Action == RKG_HWQ_RSTEP_FAIL && P.Reason == RKG_HWQ_RSTEP_R_ERROR,
        "硬件步骤报失败（固件重载失败、引擎进 LOST）→ 停在第 2 步，失败返回，不再往下走");
  St[1] = RKG_HWQ_RSTEP_ST_OK;
  St[0] = RKG_HWQ_RSTEP_ST_TIMEOUT;
  Us[0] = 1000000u;
  A = RkgHwqResetStepSeq(Step, St, Us, 8u, &P);
  Check(A == 0u && P.Reason == RKG_HWQ_RSTEP_R_TIMEOUT, "自行复位取 HwGate 1000 ms 拿不到 → 停在第 1 步，失败返回");

  A = RkgHwqResetStepPlan(RKG_HWQ_RSTEP_INVALIDATE, RKG_HWQ_RSTEP_ST_OK, 250000u, &P);
  Check(A == RKG_HWQ_RSTEP_NEXT && P.Reason == RKG_HWQ_RSTEP_R_OVERRUN && P.LimitMs == 200u,
        "作废回调做完但用了 250 ms（上限 200 ms，系统回调不能中途放弃）→ 继续，记超限");
  A = RkgHwqResetStepPlan(RKG_HWQ_RSTEP_GATE, RKG_HWQ_RSTEP_ST_OK, 1000000u, &P);
  Check(A == RKG_HWQ_RSTEP_NEXT && P.Reason == RKG_HWQ_RSTEP_R_OK, "取门正好 1000000 us（等于上限）→ 不算超");
  A = RkgHwqResetStepPlan(RKG_HWQ_RSTEP_HW, RKG_HWQ_RSTEP_ST_TIMEOUT, 0u, &P);
  Check(A == RKG_HWQ_RSTEP_FAIL && P.Reason == RKG_HWQ_RSTEP_R_TIMEOUT, "超时的判定先于用时：用时 0 而结果为超时 → 失败");
  A = RkgHwqResetStepPlan(RKG_HWQ_RSTEP_COUNT, RKG_HWQ_RSTEP_ST_OK, 0u, &P);
  Check(A == RKG_HWQ_RSTEP_FAIL && P.Reason == RKG_HWQ_RSTEP_R_UNKNOWN && P.LimitMs == 0u,
        "步骤号 9（不在表里）→ 失败，原因：不在表里");
  Check(RkgHwqResetStepPlan(RKG_HWQ_RSTEP_PING, RKG_HWQ_RSTEP_ST_OK, 5u, NULL) == RKG_HWQ_RSTEP_NEXT &&
        RkgHwqResetStepSeq(Step, St, Us, 0u, NULL) == 0u, "出参为空、序列长 0 → 只回去向，不访问空指针");
  Sum = RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_GATE) + RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_HW) +
        RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_PEND) + RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_INVALIDATE) +
        RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_WINDOW);
  Check(Sum < 5000u && RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_CORE) + RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_PEND) +
        RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_INVALIDATE) + RkgHwqResetStepLimitMs(RKG_HWQ_RSTEP_WINDOW) < 5000u,
        "ResetHwEngine 两条路径各步上限之和（自行复位 %u ms）都在 TdrDdiDelay 缺省 5000 ms 之内", Sum);
  Check(strcmp(RkgHwqResetStepName(99u), "?") == 0 && strcmp(RkgHwqResetStepWaitName(99u), "?") == 0 &&
        strcmp(RkgHwqResetStepReasonName(99u), "?") == 0, "日志名：未定义的步骤与原因 → ?");
}

// 引擎复位时作废被终止组的硬件上下文（RkgHwqInvalidateHandlePlan / RkgHwqResetInvalidatePlan）与失败写栅栏的日志限次
// （RkgHwqFailLogNote / RkgHwqFailLogForget）。
// 开发板实测（HwSch = 2，d3d11probe -winhang，第 61 帧排一次挂住的绘制）：系统没等驱动的作业超时，约 2.3 s 后直接调
// ResetHwEngine；组 4114 终止为主因（culprit，in-flight 2），日志 "1 group(s) terminated, 0 hw context(s) invalidated"。
// 组 4114 的上下文由 CreateContext 建出：驱动句柄 FFFF930487573140、运行时句柄 FFFF930486294E30、Flags 0x14
// （HwQueueSupported）；整段硬件调度的日志里没有一次 CreateHwContext。之后同一组的两个栅栏 FFFFF586FD6E0080 与
// FFFFF586FD6E0180 各写了 3479 次与 540 次 "after the job failed"。
static void
TestResetInvalidate (void)
{
  RKG_HWQ_INV_PLAN     P;
  RKG_HWQ_FAILLOG_SLOT Tab[RKG_HWQ_FAILLOG_SLOTS];
  uint32_t             Next = 0u;
  uint32_t             Nth = 0u;
  uint32_t             First = 0u, Summary = 0u, Count = 0u;
  uint32_t             Invalidated = 0u;
  uint32_t             i, A;

  Section("KMD-HWS-SUSP invalidate terminated groups on ResetHwEngine");

  // 作废用的句柄
  Check(RkgHwqInvalidateHandlePlan(0u, 0xFFFF930486294E30ull, 0xFFFF930487573140ull) == RKG_HWQ_INVH_RECORD,
        "开发板实测：组 4114 还没有句柄、运行时句柄 FFFF930486294E30、驱动句柄 FFFF930487573140 → 记下运行时句柄");
  Check(RkgHwqInvalidateHandlePlan(0xFFFF930486294E30ull, 0xFFFF930486294E30ull, 0xFFFF930487573140ull) ==
        RKG_HWQ_INVH_KEEP, "同一上下文建第二条硬件队列（组已有句柄）→ 不改");
  Check(RkgHwqInvalidateHandlePlan(0u, 0u, 0xFFFF930487573140ull) == RKG_HWQ_INVH_NO_RT,
        "运行时句柄为空 → 不记（写原因）");
  Check(RkgHwqInvalidateHandlePlan(0u, 0xFFFF930487573140ull, 0xFFFF930487573140ull) == RKG_HWQ_INVH_DRIVER,
        "运行时句柄等于驱动句柄 → 不记（取错了句柄）");

  // 作废判定：开发板实测的一次复位，受害表 1 项
  {
    struct { uint32_t Src, Terminated, HasCtx, Innocent; } Vic[1] = {
      { RKG_HWQ_RESET_SRC_OS, 1u, 1u, 0u },          // 组 4114：本次复位终止、主因、记下了运行时句柄
    };

    for (i = 0; i < 1u; i++) {
      A = RkgHwqResetInvalidatePlan(Vic[i].Src, Vic[i].Terminated, Vic[i].HasCtx, Vic[i].Innocent, &P);
      Invalidated += (A == RKG_HWQ_RESET_CTX_INVALIDATE) ? 1u : 0u;
    }
    Check(Invalidated == 1u && P.Collateral == 0u && P.Reason == RKG_HWQ_INV_R_CULPRIT,
          "开发板实测：系统触发的 ResetHwEngine、组 4114 被终止、有一个硬件上下文 → 作废，计数 1，连带位 0");
  }
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_OS, 1u, 0u, 0u, &P);
  Check(A == RKG_HWQ_RESET_CTX_SKIP && P.Reason == RKG_HWQ_INV_R_NO_CONTEXT,
        "开发板实测的改动前现场：组 4114 没记句柄 → 不作废（日志 0 hw context(s) invalidated 的原因）");
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_JOB_TIMEOUT, 1u, 1u, 0u, &P);
  Check(A == RKG_HWQ_RESET_CTX_INVALIDATE && P.Collateral == 0u && P.Reason == RKG_HWQ_INV_R_CULPRIT,
        "驱动作业超时触发、组被终止 → 作废（与系统触发同一结论），连带位 0");
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_JOB_TIMEOUT, 1u, 1u, 1u, &P);
  Check(A == RKG_HWQ_RESET_CTX_INVALIDATE && P.Collateral == 0u,
        "作业超时杀掉的组即使带旁观者标记也按主因（它就是挂住的组）");
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_OS, 0u, 1u, 1u, &P);
  Check(A == RKG_HWQ_RESET_CTX_SKIP && P.Reason == RKG_HWQ_INV_R_NOT_TERMINATED,
        "组未被终止（无辜）→ 不作废，ResumeHwEngine 之后继续调度");
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_OS, 0u, 0u, 0u, &P);
  Check(A == RKG_HWQ_RESET_CTX_SKIP && P.Reason == RKG_HWQ_INV_R_NOT_TERMINATED,
        "没终止、也没句柄 → 先按没终止判（判定次序：终止 → 句柄 → 主因/连带）");
  A = RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_OS, 1u, 1u, 1u, &P);
  Check(A == RKG_HWQ_RESET_CTX_INVALIDATE && P.Collateral == 1u && P.Reason == RKG_HWQ_INV_R_COLLATERAL,
        "系统触发、受牵连终止的组（Innocent 1，日志 aborted）→ 作废，连带位 1");
  Check(RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_OS, 1u, 1u, 0u, NULL) == RKG_HWQ_RESET_CTX_INVALIDATE,
        "出参为空：仍回动作，不写");
  Check(strcmp(RkgHwqResetInvalidateReasonName(99u), "?") == 0 && strcmp(RkgHwqResetSourceName(99u), "?") == 0 &&
        strcmp(RkgHwqInvalidateHandleName(99u), "?") == 0, "日志名：未定义的取值 → ?");

  // 失败写栅栏的日志限次：开发板实测的两个栅栏交替写入（3479 次与 540 次）
  memset(Tab, 0, sizeof(Tab));
  for (i = 0; i < 3479u + 540u; i++) {
    uint64_t Key = (i < 540u * 2u && (i & 1u) != 0u) ? 0xFFFFF586FD6E0180ull : 0xFFFFF586FD6E0080ull;

    A = RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, Key, &Nth);
    First += (A == RKG_HWQ_FAILLOG_FIRST) ? 1u : 0u;
    Summary += (A == RKG_HWQ_FAILLOG_SUMMARY) ? 1u : 0u;
    Count += (A == RKG_HWQ_FAILLOG_COUNT) ? 1u : 0u;
  }
  Check(First == 2u && Summary == 15u && Count == 3479u + 540u - 17u,
        "开发板实测 4019 次失败写栅栏（两个栅栏 3479 + 540 次）→ 全行 2 条、累计行 15 条（3479/256 = 13、540/256 = 2）、"
        "其余只计数（全行 %u、累计 %u、计数 %u）", First, Summary, Count);
  Check(RkgHwqFailLogForget(Tab, RKG_HWQ_FAILLOG_SLOTS, 0xFFFFF586FD6E0080ull) == 3479u &&
        RkgHwqFailLogForget(Tab, RKG_HWQ_FAILLOG_SLOTS, 0xFFFFF586FD6E0080ull) == 0u,
        "拆队列：清掉 FFFFF586FD6E0080 的格，回总数 3479；再清回 0");
  A = RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, 0xFFFFF586FD6E0080ull, &Nth);
  Check(A == RKG_HWQ_FAILLOG_FIRST && Nth == 1u, "地址清掉之后再写（分给了新队列）→ 重新算第一条");
  memset(Tab, 0, sizeof(Tab));
  Next = 0u;
  for (i = 0; i < RKG_HWQ_FAILLOG_SLOTS; i++) {
    (void)RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, 0x1000ull + i * 0x100ull, &Nth);
  }
  A = RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, 0x9000ull, &Nth);
  Check(A == RKG_HWQ_FAILLOG_FIRST && Tab[0].Key == 0x9000ull && Next == 1u,
        "表满（8 个地址）时第 9 个地址 → 顶掉轮转位置第 0 格，写第一条");
  A = RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, 0x1000ull, &Nth);
  Check(A == RKG_HWQ_FAILLOG_FIRST && Tab[1].Key == 0x1000ull, "被顶掉的地址再出现 → 重新算第一条（顶掉第 1 格）");
  A = RkgHwqFailLogNote(Tab, RKG_HWQ_FAILLOG_SLOTS, &Next, 0u, &Nth);
  Check(A == RKG_HWQ_FAILLOG_COUNT && Nth == 0u, "地址 0 → 只计数，不进表");
  Check(RkgHwqFailLogNote(NULL, RKG_HWQ_FAILLOG_SLOTS, &Next, 0x1000ull, &Nth) == RKG_HWQ_FAILLOG_COUNT &&
        RkgHwqFailLogForget(NULL, RKG_HWQ_FAILLOG_SLOTS, 0x1000ull) == 0u, "表为空指针 → 不访问，只计数 / 回 0");
}

// ResetHwEngine 收尾受害组时的进度栅栏：要不要暂扣，暂扣之后作废成功、失败、没有结果时丢弃还是补写
// （RkgHwqHoldArmPlan / RkgHwqHoldRetire / RkgHwqHoldTake / RkgHwqHoldSettlePlan）。
// 开发板实测（HwSch = 2，d3d12probe -hang 的 a1）：复位核心把组 4106（CSG 2，culprit，in-flight 6，硬件上下文
// FFFFCB898B058FB0）的作业以 0xc00000b5 带错退役，三条硬件队列各两笔，进度值 5、6，5、6，8、9；之后作废上下文成功。
// 栅栏现场表：cs 3 队列 FFFFCB898C3AB490 栅栏 FFFFF70BA38A00C0 现值 4、系统已交 6；cs 4 队列 FFFFCB898C3A9F00 栅栏
// FFFFF70BA38A0140 现值 4、系统已交 6；cs 5 队列 FFFFCB898C3AA2C0 栅栏 FFFFF70BA38A01C0 现值 7、系统已交 9（各 held 2）。
// 队列地址在单测里只作暂扣表的键。作废失败、队列已拆、乱序与表满是设想值。
typedef struct {
  uint32_t Cs;
  uint64_t Queue;
  uint64_t Va;
  uint64_t Mem0;      // 复位前栅栏内存里的值
  uint64_t Job[2];    // 两笔在飞作业的进度值，按退役次序
} HOLD_BOARD_Q;

static const HOLD_BOARD_Q HoldBoardQ[3] = {
  { 3u, 0xFFFFCB898C3AB490ull, 0xFFFFF70BA38A00C0ull, 4u, { 5u, 6u } },
  { 4u, 0xFFFFCB898C3A9F00ull, 0xFFFFF70BA38A0140ull, 4u, { 5u, 6u } },
  { 5u, 0xFFFFCB898C3AA2C0ull, 0xFFFFF70BA38A01C0ull, 7u, { 8u, 9u } },
};

#define HOLD_BOARD_GROUP 4106u
#define HOLD_BOARD_ERROR 0xC00000B5u

// 栅栏内存的模型：驱动的写只增不减（与 RkgHwqFenceRaise 相同）
static void
HoldMemRaise (uint64_t *Mem, uint64_t Va, uint64_t Value)
{
  uint32_t q;

  for (q = 0; q < 3u; q++) {
    if (HoldBoardQ[q].Va == Va && Value > Mem[q]) {
      Mem[q] = Value;
    }
  }
}

// 复位核心收尾组 4106：按退役次序交六笔带错作业，照写的值写进 Mem。回暂扣（KEPT 或 MORE）的笔数，*Kept 带回新格数。
static uint32_t
HoldReplayRetire (RKG_HWQ_HOLD_SLOT *Tab, uint64_t *Mem, uint32_t *Kept)
{
  uint32_t Armed = (RkgHwqHoldArmPlan(1u, 1u, NULL) == RKG_HWQ_HOLD_ARM) ? 1u : 0u;
  uint32_t Held = 0u;
  uint32_t q, j, A;

  *Kept = 0u;
  for (q = 0; q < 3u; q++) {
    Mem[q] = HoldBoardQ[q].Mem0;
  }
  for (q = 0; q < 3u; q++) {
    for (j = 0; j < 2u; j++) {
      A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, Armed, 1u, 0u, HOLD_BOARD_GROUP, HoldBoardQ[q].Cs, HoldBoardQ[q].Queue,
                           HoldBoardQ[q].Job[j], HoldBoardQ[q].Va, Mem[q], HOLD_BOARD_ERROR, NULL);
      if (A == RKG_HWQ_HOLD_WRITE) {
        HoldMemRaise(Mem, HoldBoardQ[q].Va, HoldBoardQ[q].Job[j]);
      } else {
        Held++;
        *Kept += (A == RKG_HWQ_HOLD_KEPT) ? 1u : 0u;
      }
    }
  }
  return Held;
}

// 结算组 4106 的每一格：补写的值写进 Mem。Act[] 按动作计数（DISCARD / WRITE_BACK / DROP），*Reason 带回最后一格的原因。
static uint32_t
HoldReplaySettle (RKG_HWQ_HOLD_SLOT *Tab, uint32_t Outcome, uint32_t Alive, uint64_t *Mem, uint32_t *Act, uint32_t *Reason)
{
  RKG_HWQ_HOLD_SLOT S;
  uint32_t          N = 0u;
  uint32_t          A;

  Act[0] = Act[1] = Act[2] = 0u;
  while (RkgHwqHoldTake(Tab, RKG_HWQ_HOLD_SLOTS, HOLD_BOARD_GROUP, &S) != 0u) {
    A = RkgHwqHoldSettlePlan(Outcome, Alive, 0u, Reason);   // 复位核心的受害组：结算之后不再等作废
    if (A == RKG_HWQ_HOLD_WRITE_BACK) {
      HoldMemRaise(Mem, S.Va, S.Value);
    }
    if (A <= RKG_HWQ_HOLD_DROP) {
      Act[A]++;
    }
    N++;
  }
  return N;
}

static void
TestResetHold (void)
{
  static RKG_HWQ_HOLD_SLOT Tab[RKG_HWQ_HOLD_SLOTS];
  RKG_HWQ_HOLD_SLOT        S;
  uint64_t                 Mem[3];
  uint32_t                 Act[3];
  uint32_t                 Reason = 99u;
  uint32_t                 Kept = 0u;
  uint32_t                 Held, N, A, i, q;
  int                      Ok;

  Section("KMD-HWS-SUB-FENCE reset victim fence hold");

  // 要不要暂扣：记进受害表 → 有上下文句柄
  Check(RkgHwqHoldArmPlan(1u, 1u, &Reason) == RKG_HWQ_HOLD_ARM && Reason == RKG_HWQ_HOLD_R_OK,
        "开发板实测的现场：组 4106 记进受害表、有硬件上下文 → 暂扣");
  Check(RkgHwqHoldArmPlan(0u, 1u, &Reason) == RKG_HWQ_HOLD_NOARM && Reason == RKG_HWQ_HOLD_R_NOT_LISTED,
        "组超出受害表容量（不会被作废）→ 不暂扣");
  Check(RkgHwqHoldArmPlan(1u, 0u, &Reason) == RKG_HWQ_HOLD_NOARM && Reason == RKG_HWQ_HOLD_R_NO_CONTEXT,
        "组没有硬件上下文句柄 → 不暂扣");
  Check(RkgHwqHoldArmPlan(0u, 0u, &Reason) == RKG_HWQ_HOLD_NOARM && Reason == RKG_HWQ_HOLD_R_NOT_LISTED &&
        RkgHwqHoldArmPlan(1u, 1u, NULL) == RKG_HWQ_HOLD_ARM,
        "两项都不成立 → 先判受害表；出参为空时只回判定");

  // 作废成功：六笔都暂扣、不写；三条队列各一格（最大值 6、6、9，作业数 2）；结算全部丢弃，驱动不写
  memset(Tab, 0, sizeof(Tab));
  Held = HoldReplayRetire(Tab, Mem, &Kept);
  Ok = (Held == 6u && Kept == 3u && Mem[0] == 4u && Mem[1] == 4u && Mem[2] == 7u);
  for (q = 0; q < 3u; q++) {
    Ok = Ok && Tab[q].Group == HOLD_BOARD_GROUP && Tab[q].Cs == HoldBoardQ[q].Cs && Tab[q].Value == HoldBoardQ[q].Job[1] &&
         Tab[q].Va == HoldBoardQ[q].Va && Tab[q].First == HoldBoardQ[q].Mem0 && Tab[q].Jobs == 2u &&
         Tab[q].Error == HOLD_BOARD_ERROR;
  }
  Check(Ok, "开发板实测的六笔：全部暂扣（%u 笔、%u 格），栅栏留在 %llu、%llu、%llu（要 4、4、7）；"
        "三格为 cs 3/4/5、值 6/6/9、作业数 2、暂扣时栅栏 4/4/7、错误码 0xc00000b5", Held, Kept,
        (unsigned long long)Mem[0], (unsigned long long)Mem[1], (unsigned long long)Mem[2]);
  N = HoldReplaySettle(Tab, RKG_HWQ_HOLD_INV_OK, 1u, Mem, Act, &Reason);
  Check(N == 3u && Act[RKG_HWQ_HOLD_DISCARD] == 3u && Reason == RKG_HWQ_HOLD_R_INVALIDATED && Mem[0] == 4u && Mem[1] == 4u &&
        Mem[2] == 7u && RkgHwqHoldTake(Tab, RKG_HWQ_HOLD_SLOTS, 0u, &S) == 0u,
        "作废成功（开发板实测 STATUS_SUCCESS）：三格都丢弃，驱动不写，栅栏留给系统了结（%llu、%llu、%llu），表已空",
        (unsigned long long)Mem[0], (unsigned long long)Mem[1], (unsigned long long)Mem[2]);

  // 作废失败：补写 6、6、9（开窗口之前）
  memset(Tab, 0, sizeof(Tab));
  (void)HoldReplayRetire(Tab, Mem, &Kept);
  N = HoldReplaySettle(Tab, RKG_HWQ_HOLD_INV_FAILED, 1u, Mem, Act, &Reason);
  Check(N == 3u && Act[RKG_HWQ_HOLD_WRITE_BACK] == 3u && Reason == RKG_HWQ_HOLD_R_INV_FAILED && Mem[0] == 6u && Mem[1] == 6u &&
        Mem[2] == 9u, "作废失败：三格补写，栅栏到 %llu、%llu、%llu（要 6、6、9，即每条队列最后一笔作业的进度值）",
        (unsigned long long)Mem[0], (unsigned long long)Mem[1], (unsigned long long)Mem[2]);

  // 没有调回调 / 没有作废结果：同样补写，原因分开写
  memset(Tab, 0, sizeof(Tab));
  (void)HoldReplayRetire(Tab, Mem, &Kept);
  N = HoldReplaySettle(Tab, RKG_HWQ_HOLD_INV_SKIPPED, 1u, Mem, Act, &Reason);
  Check(N == 3u && Act[RKG_HWQ_HOLD_WRITE_BACK] == 3u && Reason == RKG_HWQ_HOLD_R_INV_SKIPPED && Mem[2] == 9u,
        "没有调作废回调（判定不作废或回调表里没有）：补写，原因 not invalidated");
  memset(Tab, 0, sizeof(Tab));
  (void)HoldReplayRetire(Tab, Mem, &Kept);
  N = HoldReplaySettle(Tab, RKG_HWQ_HOLD_INV_NONE, 1u, Mem, Act, &Reason);
  Check(N == 3u && Act[RKG_HWQ_HOLD_WRITE_BACK] == 3u && Reason == RKG_HWQ_HOLD_R_NO_RESULT && Mem[0] == 6u,
        "ResetHwEngine 提前返回、没有这个组的作废结果：补写，原因 no invalidate result");

  // 队列已拆：作废失败时不写（系统已回收栅栏）；作废成功时照样按丢弃记
  Check(RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_FAILED, 0u, 0u, &Reason) == RKG_HWQ_HOLD_DROP &&
          Reason == RKG_HWQ_HOLD_R_QUEUE_GONE,
        "作废失败、队列已拆 → 不写，原因：组或队列已拆");
  Check(RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_OK, 0u, 0u, &Reason) == RKG_HWQ_HOLD_DISCARD &&
          Reason == RKG_HWQ_HOLD_R_INVALIDATED,
        "作废成功、队列已拆 → 丢弃（先判作废结果）");
  Check(RkgHwqHoldSettlePlan(7u, 1u, 0u, &Reason) == RKG_HWQ_HOLD_WRITE_BACK && Reason == RKG_HWQ_HOLD_R_NO_RESULT &&
        RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_OK, 1u, 0u, NULL) == RKG_HWQ_HOLD_DISCARD,
        "不认识的作废结果 → 按没有结果补写；出参为空时只回动作");

  // 暂扣中的其余照写：作业正常完成、队列号已拆；没有表、组号 0、没有写地址按不在暂扣中
  memset(Tab, 0, sizeof(Tab));
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 0u, 0u, HOLD_BOARD_GROUP, 3u, HoldBoardQ[0].Queue, 5u, HoldBoardQ[0].Va,
                       4u, 0u, &Reason);
  Check(A == RKG_HWQ_HOLD_WRITE && Reason == RKG_HWQ_HOLD_R_JOB_OK && Tab[0].Group == 0u, "暂扣中、作业正常完成 → 照写，不进表");
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 1u, HOLD_BOARD_GROUP, 3u, HoldBoardQ[0].Queue, 5u, HoldBoardQ[0].Va,
                       4u, HOLD_BOARD_ERROR, &Reason);
  Check(A == RKG_HWQ_HOLD_WRITE && Reason == RKG_HWQ_HOLD_R_QUEUE_DEAD && Tab[0].Group == 0u,
        "暂扣中、队列号已拆（拆队列返回之前要写完栅栏）→ 照写");
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 0u, 1u, 0u, HOLD_BOARD_GROUP, 3u, HoldBoardQ[0].Queue, 5u, HoldBoardQ[0].Va,
                       4u, HOLD_BOARD_ERROR, &Reason);
  Check(A == RKG_HWQ_HOLD_WRITE && Reason == RKG_HWQ_HOLD_R_NOT_ARMED, "不在暂扣中（正常退役）→ 照写");
  Check(RkgHwqHoldRetire(NULL, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, HOLD_BOARD_GROUP, 3u, 1u, 5u, 1u, 4u, 0u, &Reason) ==
          RKG_HWQ_HOLD_WRITE && Reason == RKG_HWQ_HOLD_R_NOT_ARMED &&
        RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, 0u, 3u, 1u, 5u, 1u, 4u, 0u, NULL) == RKG_HWQ_HOLD_WRITE &&
        RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, HOLD_BOARD_GROUP, 3u, 1u, 5u, 0u, 4u, 0u, NULL) ==
          RKG_HWQ_HOLD_WRITE && Tab[0].Group == 0u,
        "没有表、组号 0（与空格同值）、写地址 0 → 照写，不动表");

  // 乱序：先 6 后 5，格里留 6 与它的写地址
  memset(Tab, 0, sizeof(Tab));
  (void)RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, HOLD_BOARD_GROUP, 3u, 0x10ull, 6u, 0x2000ull, 4u, 1u, NULL);
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, HOLD_BOARD_GROUP, 3u, 0x10ull, 5u, 0x3000ull, 4u, 2u, NULL);
  Check(A == RKG_HWQ_HOLD_MORE && Tab[0].Value == 6u && Tab[0].Va == 0x2000ull && Tab[0].Jobs == 2u && Tab[0].Error == 1u,
        "乱序退役（先 6 后 5）→ 并入同一格，值留 6、地址留 6 那一笔的，作业数 2，错误码留第一笔的");
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, HOLD_BOARD_GROUP, 3u, 0x11ull, 7u, 0x4000ull, 4u, 1u, NULL);
  Check(A == RKG_HWQ_HOLD_KEPT && Tab[1].Queue == 0x11ull, "同一组同一队列号、换了队列对象（拆后重建）→ 另记一格");

  // 表满：新的队列照写，已有的队列仍并入
  memset(Tab, 0, sizeof(Tab));
  for (i = 0; i < RKG_HWQ_HOLD_SLOTS; i++) {
    (void)RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, 0x1000u + i / 8u, i % 8u, 0x100ull + i, 2u, 0x8000ull + i * 8u,
                           1u, 1u, NULL);
  }
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, 0x2000u, 0u, 0x900ull, 2u, 0x9000ull, 1u, 1u, &Reason);
  Check(A == RKG_HWQ_HOLD_WRITE && Reason == RKG_HWQ_HOLD_R_TABLE_FULL, "表满（%u 格）时新来的队列 → 照写，原因：表满",
        RKG_HWQ_HOLD_SLOTS);
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, 0x1000u, 0u, 0x100ull, 3u, 0x8000ull, 1u, 1u, NULL);
  Check(A == RKG_HWQ_HOLD_MORE && Tab[0].Value == 3u, "表满时已有的队列 → 仍并入，值抬到 3");

  // 按组取：只取这个组的格；组号 0 取任意一格
  Check(RkgHwqHoldTake(Tab, RKG_HWQ_HOLD_SLOTS, 0x1001u, &S) == 1u && S.Group == 0x1001u && S.Cs == 0u &&
        Tab[8].Group == 0u && Tab[0].Group == 0x1000u, "按组 0x1001 取 → 取到它的第一格（cs 0），其余组的格不动");
  N = 0u;
  while (RkgHwqHoldTake(Tab, RKG_HWQ_HOLD_SLOTS, 0u, &S) != 0u) {
    N++;
  }
  Check(N == RKG_HWQ_HOLD_SLOTS - 1u && RkgHwqHoldTake(NULL, RKG_HWQ_HOLD_SLOTS, 0u, &S) == 0u &&
        RkgHwqHoldTake(Tab, RKG_HWQ_HOLD_SLOTS, 0u, NULL) == 0u, "组号 0 逐格取空（%u 格）；表或出参为空 → 回 0", N);
  Check(strcmp(RkgHwqHoldReasonName(99u), "?") == 0 && strcmp(RkgHwqHoldSettleName(99u), "?") == 0 &&
        strcmp(RkgHwqHoldSettleName(RKG_HWQ_HOLD_WRITE_BACK), "written back") == 0,
        "日志名：未定义的取值 → ?；补写 → written back");
}

// 驱动杀组（作业超时）并报 GPU_ENGINE_TIMEOUT 之后的进度栅栏：暂扣到系统调 ResetHwEngine 作废上下文
// （RkgHwqHoldArmPlan / RkgHwqHoldRetire / RkgHwqHoldTakeQueue / RkgHwqHoldSettlePlan / 日志名）。
// 开发板实测（HwSch = 2，d3d12probe -hang）：作业超时 5000 ms 杀掉组 4111（CSG 4、硬件上下文
// FFFF888F3A4FEEB0），三条硬件队列 cs 3 FFFF888F38FF1750 栅栏 FFFFF702B49C00C0、cs 4 FFFF888F38FF1B10 栅栏
// FFFFF702B49C0140、cs 5 FFFF888F38FF1CF0 栅栏 FFFFF702B49C01C0，杀组前栅栏 4、4、7，在飞作业 5、6，5、6，8、9 以 0xc00000b5
// 带错退役；当时驱动当场写出 5、5、8 并报 MONITORED_FENCE_SIGNALED，应用读到 first=0x1。杀组之后到达的提交（cs 3 的 7）、
// 作废之前拆队列、取受害表之后才被杀的组是设想值。
typedef struct {
  uint32_t Cs;
  uint64_t Queue;
  uint64_t Va;
  uint64_t Mem0;      // 杀组前栅栏内存里的值
  uint64_t Job[2];    // 两笔在飞作业的进度值，按退役次序
} KILL_BOARD_Q;

static const KILL_BOARD_Q KillBoardQ[3] = {
  { 3u, 0xFFFF888F38FF1750ull, 0xFFFFF702B49C00C0ull, 4u, { 5u, 6u } },
  { 4u, 0xFFFF888F38FF1B10ull, 0xFFFFF702B49C0140ull, 4u, { 5u, 6u } },
  { 5u, 0xFFFF888F38FF1CF0ull, 0xFFFFF702B49C01C0ull, 7u, { 8u, 9u } },
};

#define KILL_BOARD_GROUP 4111u

static void
TestKillHold (void)
{
  static RKG_HWQ_HOLD_SLOT Tab[RKG_HWQ_HOLD_SLOTS];
  RKG_HWQ_HOLD_SLOT        S;
  uint64_t                 Mem[3];
  uint32_t                 Reason = 99u;
  uint32_t                 Held = 0u, Kept = 0u, Keep = 0u, A, j, q;
  int                      Ok;

  Section("KMD-HWS-SUB-FENCE killed group fence hold");

  // 杀组：刚置上待作废标记、有硬件上下文 → 暂扣；六笔全部暂扣、不写
  memset(Tab, 0, sizeof(Tab));
  for (q = 0; q < 3u; q++) {
    Mem[q] = KillBoardQ[q].Mem0;
  }
  Check(RkgHwqHoldArmPlan(1u, 1u, &Reason) == RKG_HWQ_HOLD_ARM && Reason == RKG_HWQ_HOLD_R_OK,
        "开发板实测的现场：组 4111 被作业超时杀掉、带待作废标记与硬件上下文 FFFF888F3A4FEEB0 → 暂扣");
  for (q = 0; q < 3u; q++) {
    for (j = 0; j < 2u; j++) {
      A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, KILL_BOARD_GROUP, KillBoardQ[q].Cs, KillBoardQ[q].Queue,
                           KillBoardQ[q].Job[j], KillBoardQ[q].Va, Mem[q], 0xC00000B5u, NULL);
      Held += (A == RKG_HWQ_HOLD_KEPT || A == RKG_HWQ_HOLD_MORE) ? 1u : 0u;
      Kept += (A == RKG_HWQ_HOLD_KEPT) ? 1u : 0u;
    }
  }
  Check(Held == 6u && Kept == 3u && Mem[0] == 4u && Mem[1] == 4u && Mem[2] == 7u,
        "开发板实测的六笔（5、6，5、6，8、9）：全部暂扣（%u 笔、%u 格），栅栏留在 4、4、7，不是当时写出的 5、5、8", Held, Kept);

  // 杀组之后、作废之前 cs 3 又到一笔（排空时带错退役）：并进 cs 3 的格，值抬到 7
  A = RkgHwqHoldRetire(Tab, RKG_HWQ_HOLD_SLOTS, 1u, 1u, 0u, KILL_BOARD_GROUP, 3u, KillBoardQ[0].Queue, 7u, KillBoardQ[0].Va,
                       Mem[0], 0xC00000B5u, NULL);
  Check(A == RKG_HWQ_HOLD_MORE && Tab[0].Value == 7u && Tab[0].Jobs == 3u && Tab[0].First == 4u,
        "待作废组的提交（cs 3 值 7）→ 并入 cs 3 的格：值 7、作业数 3、暂扣时栅栏 4");

  // 作废之前拆 cs 3：按组号、队列号与队列对象取出这一格补写；对象不符、组号 0 取不到
  Check(RkgHwqHoldTakeQueue(Tab, RKG_HWQ_HOLD_SLOTS, KILL_BOARD_GROUP, 3u, KillBoardQ[1].Queue, &S) == 0u &&
          RkgHwqHoldTakeQueue(Tab, RKG_HWQ_HOLD_SLOTS, 0u, 3u, KillBoardQ[0].Queue, &S) == 0u &&
          RkgHwqHoldTakeQueue(NULL, RKG_HWQ_HOLD_SLOTS, KILL_BOARD_GROUP, 3u, KillBoardQ[0].Queue, &S) == 0u &&
          RkgHwqHoldTakeQueue(Tab, RKG_HWQ_HOLD_SLOTS, KILL_BOARD_GROUP, 3u, KillBoardQ[0].Queue, NULL) == 0u,
        "拆队列取格：队列对象不符、组号 0、表或出参为空 → 回 0");
  Ok = RkgHwqHoldTakeQueue(Tab, RKG_HWQ_HOLD_SLOTS, KILL_BOARD_GROUP, 3u, KillBoardQ[0].Queue, &S) == 1u;
  if (Ok && S.Value > Mem[0]) {
    Mem[0] = S.Value;
  }
  Check(Ok && S.Value == 7u && S.Va == KillBoardQ[0].Va && Tab[0].Group == 0u && Tab[1].Group == KILL_BOARD_GROUP &&
          Tab[2].Group == KILL_BOARD_GROUP && Mem[0] == 7u &&
          RkgHwqHoldTakeQueue(Tab, RKG_HWQ_HOLD_SLOTS, KILL_BOARD_GROUP, 3u, KillBoardQ[0].Queue, &S) == 0u,
        "作废之前拆 cs 3：取出 cs 3 的格（值 7、栅栏 FFFFF702B49C00C0），补写到 7；cs 4、cs 5 的格不动；再取回 0");

  // 结算：没有作废结果而组仍等着作废 → 留在表里；其余次序不变
  Check(RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_NONE, 1u, 1u, &Reason) == RKG_HWQ_HOLD_KEEP &&
          Reason == RKG_HWQ_HOLD_R_WAIT_INVALIDATE,
        "取受害表之后才被杀的组（没有作废结果、仍带待作废标记）→ 留到下一次 ResetHwEngine");
  Check(RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_OK, 1u, 1u, &Reason) == RKG_HWQ_HOLD_DISCARD &&
          Reason == RKG_HWQ_HOLD_R_INVALIDATED &&
          RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_FAILED, 1u, 1u, &Reason) == RKG_HWQ_HOLD_WRITE_BACK &&
          Reason == RKG_HWQ_HOLD_R_INV_FAILED &&
          RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_SKIPPED, 1u, 1u, &Reason) == RKG_HWQ_HOLD_WRITE_BACK &&
          Reason == RKG_HWQ_HOLD_R_INV_SKIPPED &&
          RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_NONE, 0u, 1u, &Reason) == RKG_HWQ_HOLD_DROP &&
          Reason == RKG_HWQ_HOLD_R_QUEUE_GONE,
        "组仍带待作废标记时：作废成功 → 丢弃；作废失败、没调回调 → 补写；队列已拆 → 不写（先于留下判）");
  for (q = 0; q < RKG_HWQ_HOLD_SLOTS; q++) {
    if (Tab[q].Group != 0u &&
        RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_NONE, 1u, 1u, NULL) == RKG_HWQ_HOLD_KEEP) {
      Keep++;
    }
  }
  Check(Keep == 2u && Tab[1].Value == 6u && Tab[2].Value == 9u, "留下的两格仍是 cs 4 值 6、cs 5 值 9");
  for (q = 0; q < RKG_HWQ_HOLD_SLOTS; q++) {
    if (Tab[q].Group != 0u && RkgHwqHoldSettlePlan(RKG_HWQ_HOLD_INV_OK, 1u, 0u, NULL) == RKG_HWQ_HOLD_DISCARD) {
      memset(&Tab[q], 0, sizeof(Tab[q]));
    }
  }
  Check(Tab[1].Group == 0u && Tab[2].Group == 0u && Mem[1] == 4u && Mem[2] == 7u,
        "下一次 ResetHwEngine 作废成功 → 两格丢弃，栅栏仍是 4、7（由系统了结时写成 UINT64_MAX）");

  // 日志名
  Check(strcmp(RkgHwqHoldSrcName(RKG_HWQ_HOLD_SRC_RESET), "reset hw engine") == 0 &&
          strcmp(RkgHwqHoldSrcName(RKG_HWQ_HOLD_SRC_KILL), "group killed by the driver") == 0 &&
          strcmp(RkgHwqHoldSrcName(RKG_HWQ_HOLD_SRC_WAITCTX), "submission to a group killed by the driver") == 0 &&
          strcmp(RkgHwqHoldSrcName(RKG_HWQ_HOLD_SRC_NONE), "?") == 0 &&
          strcmp(RkgHwqHoldSettleName(RKG_HWQ_HOLD_KEEP), "kept") == 0 &&
          strcmp(RkgHwqHoldReasonName(RKG_HWQ_HOLD_R_WAIT_INVALIDATE), "?") != 0 &&
          strcmp(RkgHwqHoldReasonName(RKG_HWQ_HOLD_R_QUEUE_DESTROY), "?") != 0 &&
          strcmp(RkgHwqHoldReasonName(RKG_HWQ_HOLD_R_ADAPTER_RESET), "?") != 0 &&
          strcmp(RkgHwqHoldReasonName(RKG_HWQ_HOLD_R_QUEUE_GONE), "?") != 0,
        "日志名：三个来源、留下（kept）与新增的三个原因都有名字；来源 0 → ?");
}

// 64 KiB 环第一次跨进第二个 4 KiB 页：开发板实测 glbench fill 的计算子队列（CS 2）在 seqno 32～35 报 CS_FATAL 0x48，
// 环位置 [0xF80, 0x1000)、[0x1000, 0x1080)（流 0x1E4080000+544、0x1E4060000+2416）与 [0x1080, 0x1100)、[0x1100, 0x1180)
// （流 0x1E4010000+544、0x1E3FF0000+2416），同步对象 0x202020（CS 2 = 0x202000 + 2 × 16）。取出点 0xF80 / 0x1080 是设想值：
// 按前一次提交的作业都已完成推算，日志里没有推入时的取出点。这里核对主机一侧：写环判定、跨页写入的位置与内容、第一页不被改动。
static void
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

// 映射变更表（driver/pfscene.h）。开发板实测输入：glbench fill 缺省模式组 4209 出错前的四次叶级更新（内核日志 pg upd# 行）：
// 解除 [0x1E40A0000, +0x10000)（rep 1、alloc none）、映射同一段（分配 #7100）、解除 [0x1E4060000, +0x10000)、映射同一段
// （分配 #7104）。分配序号由 pg upd# 行的分配指针对到同一时段 alloc … (#n) 行得出，时刻取行首；出错地址 0x1CE98024B00 取自
// 同一组的 mmu: 行。fence 52859 与第 5 条之后的记录是设想值。
static void
PfsPush (RKG_PFS_HIST *H, uint64_t Va, uint64_t Size, uint32_t Unmap, uint32_t Seq, uint64_t T)
{
  RKG_PFS_HIST_REC R;

  memset(&R, 0, sizeof(R));
  R.Va = Va;
  R.End = Va + Size;
  R.Unmap = Unmap;
  R.AllocSeq = Seq;
  R.Time100ns = T;
  R.Fence = 52859u;
  (void)RkgPfsHistPush(H, &R);
}

static void
TestPfsHistFind (void)
{
  static RKG_PFS_HIST H;
  int32_t             Li;
  int32_t             Ui;
  uint32_t            k;
  int                 Hidden;

  Section("KMD-RCV-PF mapping history lookup");
  memset(&H, 0, sizeof(H));
  RkgPfsHistFind(&H, 0x1E4060100ull, &Li, &Ui);
  Check(Li == -1 && Ui == -1 && RkgPfsHistNewest(&H) == -1 && RkgPfsHistOldest(&H) == -1, "空表：两项都 -1，最新 / 最旧都 -1");
  PfsPush(&H, 0x1E40A0000ull, 0x10000ull, 1u, 0u, 57772809270ull);      // upd#39193，5777.280927 s
  PfsPush(&H, 0x1E40A0000ull, 0x10000ull, 0u, 7100u, 57772811390ull);   // upd#39194，5777.281139 s，alloc #7100
  PfsPush(&H, 0x1E4060000ull, 0x10000ull, 1u, 0u, 57772817840ull);      // upd#39201，5777.281784 s
  PfsPush(&H, 0x1E4060000ull, 0x10000ull, 0u, 7104u, 57772818970ull);   // upd#39202，5777.281897 s，alloc #7104
  RkgPfsHistFind(&H, 0x1E4060100ull, &Li, &Ui);
  Check(Li == 3 && H.Rec[3].Unmap == 0u && H.Rec[3].AllocSeq == 7104u,
        "[board] 0x1E4060100：现状 = 第 4 条映射，分配 7104（Li %d）", (int)Li);
  Check(Ui == 2, "[board] 0x1E4060100：最近一次解除 = 第 3 条（Ui %d）", (int)Ui);
  RkgPfsHistFind(&H, 0x1CE98024B00ull, &Li, &Ui);
  Check(Li == -1 && Ui == -1, "[board] 出错地址 0x1CE98024B00：没有覆盖它的变更（%d, %d）", (int)Li, (int)Ui);
  RkgPfsHistFind(&H, 0x1E4070000ull, &Li, &Ui);
  Check(Li == -1 && Ui == -1, "[board] 0x1E4070000（紧挨段尾之后）：区间右开，两项都 -1（%d, %d）", (int)Li, (int)Ui);
  RkgPfsHistFind(&H, 0x1E40AFFF8ull, &Li, &Ui);
  Check(Li == 1 && H.Rec[1].AllocSeq == 7100u && Ui == 0, "[board] 0x1E40AFFF8（段内最后一个字）：映射 7100，解除第 1 条");
  RkgPfsHistFind(&H, 0x1E4060000ull, &Li, &Ui);
  Check(Li == 3 && Ui == 2, "[board] 0x1E4060000（段首）：区间左闭");
  Check(RkgPfsHistNewest(&H) == 3 && RkgPfsHistOldest(&H) == 0 && H.Count == 4u && H.Total == 4ull, "4 条：最新 3、最旧 0");
  // 最新一条是解除：现状与最近解除是同一条
  PfsPush(&H, 0x1E4060000ull, 0x10000ull, 1u, 0u, 57772900000ull);
  RkgPfsHistFind(&H, 0x1E4068000ull, &Li, &Ui);
  Check(Li == 4 && Ui == 4 && H.Rec[4].Unmap == 1u, "再解除 0x1E4060000 一段：现状 = 解除（第 5 条），最近解除同一条");

  // 环满覆盖：记 300 条（各自不重叠）之后最旧的 44 条不可见
  memset(&H, 0, sizeof(H));
  for (k = 0u; k < 300u; k++) {
    PfsPush(&H, 0x100000000ull + (uint64_t)k * 0x10000ull, 0x10000ull, k & 1u, k, k);
  }
  Check(H.Count == RKG_PFS_HIST_LEN && H.Total == 300ull, "记 300 条：有效 %u 条、累计 %llu 条", H.Count,
        (unsigned long long)H.Total);
  Check(RkgPfsHistNewest(&H) == 43 && H.Rec[43].AllocSeq == 299u, "最新一条下标 43（第 300 条）");
  Check(RkgPfsHistOldest(&H) == 44 && H.Rec[44].AllocSeq == 44u, "最旧一条下标 44（第 45 条）");
  Hidden = 1;
  for (k = 0u; k < 44u; k++) {
    RkgPfsHistFind(&H, 0x100000000ull + (uint64_t)k * 0x10000ull + 0x100ull, &Li, &Ui);
    if (Li != -1 || Ui != -1) {
      Hidden = 0;
    }
  }
  Check(Hidden, "最旧的 44 条（第 1～44 条）已被覆盖，查不到");
  RkgPfsHistFind(&H, 0x100000000ull + 44ull * 0x10000ull, &Li, &Ui);
  Check(Li == 44 && Ui == -1, "第 45 条（映射）仍可见，没有覆盖它的解除");
  RkgPfsHistFind(&H, 0x100000000ull + 299ull * 0x10000ull, &Li, &Ui);
  Check(Li == 43 && Ui == 43, "第 300 条（解除）：现状与最近解除都是下标 43");
}

// MOVE48 目标（driver/pfscene.h）。开发板实测输入：组 4209 的 seqno 33 推入行 stream 1e4060000+2416、sync 202020，
// latest_flush 0；CSIF 的 cs_reg_count 96、unpreserved_cs_reg_count 4、scoreboard 8（寄存器号 92 / 94，
// docs/d3d-umd/present/blt-swapchain/design.md 的"本板得 92"一条，与 driver/jobseq.h 开头的开发板取值）。
static void
TestPfsMov48Targets (void)
{
  RKG_PFS_TARGET T[RKG_PFS_TARGETS_MAX];
  JS_PARAMS      P;
  CSF_U64        Instrs[JS_INSTRS_PER_JOB];
  uint64_t       W[48];
  uint32_t       n;
  uint32_t       Nt;
  uint32_t       k;

  Section("KMD-RCV-PF mov48 targets");
  memset(&P, 0, sizeof(P));
  Check(JsParamsFromCsif(&P, 96u, 4u, 8u) == JS_OK && P.AddrReg == 92u && P.ValReg == 94u, "[board] CSIF 96/4/8 → r92 / r94");
  P.CsStart = 0x1E4060000ull;
  P.CsSize = 2416u;
  P.SyncAddr = 0x202020ull;
  P.LatestFlush = 0u;
  n = JsPrepare(&P, Instrs);
  Nt = RkgPfsMov48Targets(Instrs, n, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == 2u, "[board] JsPrepare 的 16 条里目标恰为 2 个（得 %u）", Nt);
  Check(Nt >= 1u && T[0].Va == 0x1E4060000ull && T[0].Reg == 92u && T[0].Word == 2u && T[0].Src == RKG_PFS_SRC_STREAM,
        "[board] 第 1 个：0x1E4060000（MOV48 r92，第 2 个字）");
  Check(Nt >= 2u && T[1].Va == 0x202020ull && T[1].Reg == 92u && T[1].Word == 6u, "[board] 第 2 个：0x202020（MOV48 r92，第 6 个字）");
  Check((Instrs[7] >> 56) == 1u && (Instrs[7] & 0xFFFFFFFFFFFFull) == 1u, "[board] MOV48 r94, #1 的立即数 1 < 0x1000，不计");

  // 同一立即数两次只计一次；第二段流按已有的去重，来源记 init
  memset(W, 0, sizeof(W));
  W[0] = (1ull << 56) | (10ull << 48) | 0x5000ull;
  W[1] = (1ull << 56) | (12ull << 48) | 0x5000ull;
  W[2] = (1ull << 56) | (10ull << 48) | 0x6000ull;
  Nt = RkgPfsMov48Targets(W, 3u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == 2u && T[0].Va == 0x5000ull && T[0].Reg == 10u && T[1].Va == 0x6000ull && T[1].Word == 2u,
        "0x5000 出现两次只计一次，按首次出现记 r10；0x6000 是第 2 个");
  W[3] = (1ull << 56) | (14ull << 48) | 0x5000ull;
  W[4] = (1ull << 56) | (14ull << 48) | 0x7000ull;
  Nt = RkgPfsMov48Targets(&W[3], 2u, RKG_PFS_SRC_INIT, T, Nt, RKG_PFS_TARGETS_MAX);
  Check(Nt == 3u && T[2].Va == 0x7000ull && T[2].Src == RKG_PFS_SRC_INIT && T[2].Word == 1u,
        "第二段流：0x5000 已有不再计，0x7000 记为 init 第 1 个字");

  // 边界：0xFFF 不计、0x1000 计；48 位立即数取满
  W[0] = (1ull << 56) | (3ull << 48) | 0xFFFull;
  W[1] = (1ull << 56) | (3ull << 48) | 0x1000ull;
  W[2] = (1ull << 56) | (3ull << 48) | 0xFFFFFFFFFFFFull;
  Nt = RkgPfsMov48Targets(W, 3u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == 2u && T[0].Va == 0x1000ull && T[1].Va == 0xFFFFFFFFFFFFull, "立即数 0xFFF 不计，0x1000 与 0xFFFFFFFFFFFF 计");

  // 位 [63:56] 不是 1 的字不计：MOVE32（操作码 2）、CALL（32）、操作码 0x81
  W[0] = (2ull << 56) | (94ull << 48) | 0x1E4060000ull;
  W[1] = (32ull << 56) | (92ull << 40) | (94ull << 32);
  W[2] = (0x81ull << 56) | 0x1E4060000ull;
  Nt = RkgPfsMov48Targets(W, 3u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == 0u, "MOVE32、CALL 与操作码 0x81 的字都不计（得 %u）", Nt);

  // 超过上限截断：40 个不同目标，返回值等于上限 32，前 32 个按次序
  for (k = 0u; k < 40u; k++) {
    W[k] = (1ull << 56) | (4ull << 48) | (0x10000ull + (uint64_t)k * 0x40ull);
  }
  Nt = RkgPfsMov48Targets(W, 40u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == RKG_PFS_TARGETS_MAX && T[31].Va == 0x10000ull + 31ull * 0x40ull, "40 个目标截到 %u 个，第 32 个是 0x107C0", Nt);
  Nt = RkgPfsMov48Targets(W, 40u, RKG_PFS_SRC_INIT, T, Nt, RKG_PFS_TARGETS_MAX);
  Check(Nt == RKG_PFS_TARGETS_MAX, "已满时第二段流不再追加，返回值仍是上限");
}

// 子队列上下文、时间戳链、节点邻近的行与提交前快照的行（driver/pfscene.h）。开发板实测输入取自 zink glbench fill 缺省模式
// 第 28 次运行的 pfdump #4（组 4191 CSG 3 CS 2 fence 49110 seqno 35）：
//   - 初始化流 init +0 的两个字 015a0001fffde580 1700000000000003（MOVE48 r90 装子队列上下文 0x1FFFDE580）；
//   - 用户流 stream 1e3ff0000+2416 的 302 个字（下面的 PfsBoardStream，逐字取自 stream 行）；
//   - target 1e3fe0000 行与 target 1e3fe0b78 行的前 3 个字（两个时间戳查询节点出错时的 next、reports、avail）；
//   - 出错地址 0x1CE98041780 取自同一批运行另一次页错误的 mmu: 行，当作读不到的 next。
// 两条链的 head / tail 期望值（ts {0x1E3FE0B78, 0x1E3FE0B78}、ts_done {0x1E3FE0000, 0x1E3FE0B78}）是按转储推出的读数，
// 不是开发板读到的上下文 +0x60～+0x7F（这一版转储没有读那一段）。行集合的期望值由脚本按 pfscene.h 的规则从同一份流算出。
static const uint64_t PfsBoardStream[302] = {
  0x0300000000010000ull, 0x01420001fff05180ull, 0x2800420000f80010ull, 0x01420001e3fe0000ull,
  0x144c5a00000f0070ull, 0x0300000000010000ull, 0x16004c0030000003ull, 0x16004d0030000002ull,
  0x114c420000000000ull, 0x1600000060000001ull, 0x15424e0000030000ull, 0x114e420000000000ull,
  0x154c5a00000f0070ull, 0x0300000000010000ull, 0x0144000500000001ull, 0x01420001fff05180ull,
  0x1544420000030018ull, 0x0300000000010000ull, 0x01420001fff05180ull, 0x01440001e3fe0020ull,
  0x024a000000000001ull, 0x16004a0000000009ull, 0x1446420000030010ull, 0x1448420000030018ull,
  0x0300000000010000ull, 0x1546440000030010ull, 0x1548440000030018ull, 0x1142420000000020ull,
  0x1144440000000020ull, 0x104a4a00ffffffffull, 0x16004a001000fff7ull, 0x14425a0000030000ull,
  0x0300000000010000ull, 0x1142420000000000ull, 0x1144540000000001ull, 0x3500424410000000ull,
  0x14425a0000030000ull, 0x0300000000010000ull, 0x1142420000000010ull, 0x1144560000000001ull,
  0x3500424410000000ull, 0x0100000000000000ull, 0x02080000e3fe0040ull, 0x020900000b000001ull,
  0x01100001fffdeec0ull, 0x01180001e3fe00c0ull, 0x0220000000000000ull, 0x0221000000000000ull,
  0x0222000000000000ull, 0x0223000000000000ull, 0x0224000000000000ull, 0x0225000000000001ull,
  0x0226000000000001ull, 0x0227000000000001ull, 0x14425a0000010008ull, 0x0300000000010000ull,
  0x1042420000000001ull, 0x10434200fffffff8ull, 0x1600430040000001ull, 0x0242000000000003ull,
  0x15425a0000010008ull, 0x0300000000010000ull, 0x10434200fffffffdull, 0x1600430030000003ull,
  0x0300000000080000ull, 0x1700000000000003ull, 0x1600000060000013ull, 0x10434200fffffffcull,
  0x1600430030000003ull, 0x0300000000100000ull, 0x1700000000000004ull, 0x160000006000000eull,
  0x10434200fffffffbull, 0x1600430030000003ull, 0x0300000000200000ull, 0x1700000000000005ull,
  0x1600000060000009ull, 0x10434200fffffffaull, 0x1600430030000003ull, 0x0300000000400000ull,
  0x1700000000000006ull, 0x1600000060000004ull, 0x10434200fffffff9ull, 0x1600430030000002ull,
  0x0300000000800000ull, 0x1700000000000007ull, 0x0400000000000001ull, 0x14425a0000070000ull,
  0x0300000000010000ull, 0x1142420000000020ull, 0x0146000000000001ull, 0x10454400fffffffdull,
  0x1600450030000002ull, 0x3301424600080005ull, 0x160000006000000full, 0x10454400fffffffcull,
  0x1600450030000002ull, 0x3301424600100005ull, 0x160000006000000bull, 0x10454400fffffffbull,
  0x1600450030000002ull, 0x3301424600200005ull, 0x1600000060000007ull, 0x10454400fffffffaull,
  0x1600450030000002ull, 0x3301424600400005ull, 0x1600000060000003ull, 0x10454400fffffff9ull,
  0x1600450030000001ull, 0x3301424600800005ull, 0x01420001e3fe0b78ull, 0x144c5a00000f0060ull,
  0x0300000000010000ull, 0x16004c0030000003ull, 0x16004d0030000002ull, 0x114c420000000000ull,
  0x1600000060000001ull, 0x15424e0000030000ull, 0x114e420000000000ull, 0x154c5a00000f0060ull,
  0x0300000000010000ull, 0x0144000600000000ull, 0x01420001fff051a0ull, 0x1544420000030018ull,
  0x14425a0000030060ull, 0x0300000000010000ull, 0x1600420030000001ull, 0x1600430020000016ull,
  0x1444420000030008ull, 0x0300000000010000ull, 0x1600440030000001ull, 0x1600450020000001ull,
  0x2800440000f80010ull, 0x1446420000030000ull, 0x0300000000010000ull, 0x0148000000000000ull,
  0x1548420000030000ull, 0x144c5a00000f0070ull, 0x0300000000010000ull, 0x16004c0030000003ull,
  0x16004d0030000002ull, 0x114c420000000000ull, 0x1600000060000001ull, 0x15424e0000030000ull,
  0x114e420000000000ull, 0x154c5a00000f0070ull, 0x0300000000010000ull, 0x1142460000000000ull,
  0x160042003000ffebull, 0x160043003000ffeaull, 0x0142000000000000ull, 0x15425a0000030060ull,
  0x0300000000010000ull, 0x0300000000f80000ull, 0x14425a0000030000ull, 0x0300000000010000ull,
  0x1142420000000020ull, 0x0144000000000001ull, 0x3300424400000005ull, 0x14425a0000030000ull,
  0x0300000000010000ull, 0x1142420000000010ull, 0x1144560000000003ull, 0x3500424410000000ull,
  0x0300000000010000ull, 0x01420001fff051a0ull, 0x01440001e3fe0b90ull, 0x024a000000000001ull,
  0x16004a0000000009ull, 0x1446420000030010ull, 0x1448420000030018ull, 0x0300000000010000ull,
  0x1546440000030010ull, 0x1548440000030018ull, 0x1142420000000020ull, 0x1144440000000020ull,
  0x104a4a00ffffffffull, 0x16004a001000fff7ull, 0x14425a0000030000ull, 0x0300000000010000ull,
  0x1142420000000000ull, 0x1144540000000003ull, 0x3500424410000000ull, 0x14425a0000030000ull,
  0x0300000000010000ull, 0x1142420000000010ull, 0x1144560000000004ull, 0x3500424410000000ull,
  0x0100000000000000ull, 0x02080000e3fe0bb0ull, 0x020900000b000001ull, 0x01100001fffdeec0ull,
  0x01180001e3fe0c40ull, 0x0220000000000000ull, 0x0221000000000000ull, 0x0222000000000000ull,
  0x0223000000000000ull, 0x0224000000000000ull, 0x0225000000000001ull, 0x0226000000000001ull,
  0x0227000000000001ull, 0x14425a0000010008ull, 0x0300000000010000ull, 0x1042420000000001ull,
  0x10434200fffffff8ull, 0x1600430040000001ull, 0x0242000000000003ull, 0x15425a0000010008ull,
  0x0300000000010000ull, 0x10434200fffffffdull, 0x1600430030000003ull, 0x0300000000080000ull,
  0x1700000000000003ull, 0x1600000060000013ull, 0x10434200fffffffcull, 0x1600430030000003ull,
  0x0300000000100000ull, 0x1700000000000004ull, 0x160000006000000eull, 0x10434200fffffffbull,
  0x1600430030000003ull, 0x0300000000200000ull, 0x1700000000000005ull, 0x1600000060000009ull,
  0x10434200fffffffaull, 0x1600430030000003ull, 0x0300000000400000ull, 0x1700000000000006ull,
  0x1600000060000004ull, 0x10434200fffffff9ull, 0x1600430030000002ull, 0x0300000000800000ull,
  0x1700000000000007ull, 0x0400000000000001ull, 0x14425a0000070000ull, 0x0300000000010000ull,
  0x1142420000000020ull, 0x0146000000000001ull, 0x10454400fffffffdull, 0x1600450030000002ull,
  0x3301424600080005ull, 0x160000006000000full, 0x10454400fffffffcull, 0x1600450030000002ull,
  0x3301424600100005ull, 0x160000006000000bull, 0x10454400fffffffbull, 0x1600450030000002ull,
  0x3301424600200005ull, 0x1600000060000007ull, 0x10454400fffffffaull, 0x1600450030000002ull,
  0x3301424600400005ull, 0x1600000060000003ull, 0x10454400fffffff9ull, 0x1600450030000001ull,
  0x3301424600800005ull, 0x0300000000f80000ull, 0x0242000000000000ull, 0x2400420000000011ull,
  0x0300000000010000ull, 0x14485a0000030070ull, 0x0300000000010000ull, 0x1600480030000001ull,
  0x160049002000000aull, 0x14425a0000030000ull, 0x0300000000010000ull, 0x1142420000000000ull,
  0x1144540000000004ull, 0x3500424410000000ull, 0x14425a0000030000ull, 0x0300000000010000ull,
  0x1142420000000010ull, 0x1144560000000005ull, 0x3500424410000000ull, 0x1600480030000001ull,
  0x1600490020000008ull, 0x1444480000030010ull, 0x0246000000000001ull, 0x0300000000010000ull,
  0x2600444600000005ull, 0x1448480000030000ull, 0x0300000000010000ull, 0x160048003000fff9ull,
  0x160049003000fff8ull, 0x0148000000000000ull, 0x15485a0000030070ull, 0x0300000000010000ull,
  0x1154540000000004ull, 0x1156560000000005ull, 0x1158580000000003ull, 0x0300000000ff0000ull,
  0x14425a0000030000ull, 0x0300000000010000ull, 0x1444420000010028ull, 0x0300000000010000ull,
  0x1600440020000002ull, 0x15445a000001000cull, 0x0300000000010000ull, 0x0242000000000000ull,
  0x2400420000000011ull, 0x0300000000010000ull,
};

typedef struct _PFS_FAKE_NODE {
  uint64_t Va;
  uint64_t W[RKG_PFS_NODE_WORDS];
} PFS_FAKE_NODE;

typedef struct _PFS_FAKE_MEM {
  const PFS_FAKE_NODE *Node;
  uint32_t             N;
  uint32_t             Reads;    // 读函数被调用的次数
} PFS_FAKE_MEM;

// RKG_PFS_READ：表里有这个地址就给 3 个字，没有就当作没有映射（返回 0）
static uint32_t
PfsFakeRead (void *Arg, uint64_t Va, uint64_t *W, uint32_t Words)
{
  PFS_FAKE_MEM *M = (PFS_FAKE_MEM *)Arg;
  uint32_t      I;

  M->Reads++;
  for (I = 0u; I < M->N; I++) {
    if (M->Node[I].Va == Va && Words == RKG_PFS_NODE_WORDS) {
      memcpy(W, M->Node[I].W, sizeof(M->Node[I].W));
      return Words;
    }
  }
  return 0u;
}

static void
TestPfsChains (void)
{
  static const PFS_FAKE_NODE Board[2] = {
    { 0x1E3FE0000ull, { 0x1E3FE0B78ull, 0x1FFF05180ull, 0x1FFF01060ull } },   // target 1e3fe0000 行
    { 0x1E3FE0B78ull, { 0x0ull, 0x1FFF051A0ull, 0x1FFF01068ull } },           // target 1e3fe0b78 行
  };
  static const uint64_t PreLines[17] = {   // 脚本算出：11 个用户流目标各取所在行与后一行，按次序去重
    0x1FFF05180ull, 0x1FFF051C0ull, 0x1E3FE0000ull, 0x1E3FE0040ull, 0x500000000ull, 0x500000040ull,
    0x1FFFDEEC0ull, 0x1FFFDEF00ull, 0x1E3FE00C0ull, 0x1E3FE0100ull, 0x1E3FE0B40ull, 0x1E3FE0B80ull,
    0x600000000ull, 0x600000040ull, 0x1E3FE0BC0ull, 0x1E3FE0C40ull, 0x1E3FE0C80ull,
  };
  uint64_t       Init[2] = { 0x015A0001FFFDE580ull, 0x1700000000000003ull };
  RKG_PFS_TARGET T[RKG_PFS_TARGETS_MAX];
  RKG_PFS_TARGET One;
  RKG_PFS_CHAIN  Ts;
  RKG_PFS_CHAIN  Done;
  RKG_PFS_NODE   Nodes[RKG_PFS_CHAIN_MAX];
  PFS_FAKE_NODE  Fake[6];
  PFS_FAKE_MEM   M;
  uint64_t       Ctx[RKG_PFS_CTX_BYTES / 8u];
  uint64_t       Lines[RKG_PFS_PRE_LINES_MAX];
  uint64_t       W[40];
  uint32_t       Nt;
  uint32_t       N;
  uint32_t       Stop;
  uint64_t       StopVa;
  uint32_t       k;
  int            Same;

  Section("KMD-RCV-PF subqueue context and timestamp chains");
  // 上下文目标的判定
  Nt = RkgPfsMov48Targets(PfsBoardStream, 302u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == 11u, "[board] 用户流 2416 字节里有 11 个 MOVE48 目标（得 %u）", Nt);
  Check(RkgPfsFindCtx(T, Nt) == -1, "[board] 用户流里没有子队列上下文目标（目标都不来自初始化流）");
  Nt = RkgPfsMov48Targets(Init, 2u, RKG_PFS_SRC_INIT, T, Nt, RKG_PFS_TARGETS_MAX);
  Check(Nt == 12u, "[board] 加上初始化流共 12 个目标，与 pfdump #4 首行的 12 mov48 target(s) 相同（得 %u）", Nt);
  Check(RkgPfsFindCtx(T, Nt) == 11 && T[11].Va == 0x1FFFDE580ull && T[11].Reg == RKG_PFS_CTX_REG && T[11].Src == RKG_PFS_SRC_INIT,
        "[board] 第 12 个（init +0 的 MOVE48 r90）是子队列上下文 0x1FFFDE580");
  Init[0] = 0x01420001FFFDE580ull;   // 设想值：同一地址，目的寄存器为 r66
  N = RkgPfsMov48Targets(Init, 2u, RKG_PFS_SRC_INIT, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(N == 1u && T[0].Reg == 66u && !RkgPfsIsCtxTarget(&T[0]) && RkgPfsFindCtx(T, N) == -1, "同一地址由 r66 装入：不判为上下文");
  memset(&One, 0, sizeof(One));
  One.Va = 0x1FFFDE580ull;
  One.Reg = RKG_PFS_CTX_REG;
  One.Src = RKG_PFS_SRC_STREAM;
  Check(!RkgPfsIsCtxTarget(&One), "r90 但来自用户流：不判为上下文（上下文只在队列的初始化流里装入）");

  // 链头解析：上下文前 2 个字取 pfdump #4 的 target 1fffde580 行，+0x60～+0x7F 填按转储推出的读数
  memset(Ctx, 0, sizeof(Ctx));
  Ctx[0] = 0x00000001FFFDE000ull;
  Ctx[1] = 0x0000000000000005ull;
  Ctx[12] = 0x1E3FE0B78ull;
  Ctx[13] = 0x1E3FE0B78ull;
  Ctx[14] = 0x1E3FE0000ull;
  Ctx[15] = 0x1E3FE0B78ull;
  RkgPfsCtxChains(Ctx, &Ts, &Done);
  Check(Ts.Head == 0x1E3FE0B78ull && Ts.Tail == 0x1E3FE0B78ull, "ts_chain（+0x60）= {0x1E3FE0B78, 0x1E3FE0B78}");
  Check(Done.Head == 0x1E3FE0000ull && Done.Tail == 0x1E3FE0B78ull, "ts_done_chain（+0x70）= {0x1E3FE0000, 0x1E3FE0B78}");

  // 顺链：开发板的两个节点
  M.Node = Board;
  M.N = 2u;
  M.Reads = 0u;
  N = RkgPfsChainWalk(Ts.Head, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 1u && Nodes[0].Va == 0x1E3FE0B78ull && Nodes[0].W[0] == 0u && Nodes[0].W[1] == 0x1FFF051A0ull &&
        Stop == RKG_PFS_WALK_END && StopVa == 0u, "[board] ts 链：1 个节点 0x1E3FE0B78（next 0、reports 0x1FFF051A0），读到 next = 0 停");
  N = RkgPfsChainWalk(Done.Head, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 2u && Nodes[0].Va == 0x1E3FE0000ull && Nodes[0].W[0] == 0x1E3FE0B78ull && Nodes[0].W[2] == 0x1FFF01060ull &&
        Nodes[1].Va == 0x1E3FE0B78ull && Stop == RKG_PFS_WALK_END, "[board] ts_done 链：0x1E3FE0000 → 0x1E3FE0B78 → 结束");
  M.Reads = 0u;
  N = RkgPfsChainWalk(0u, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 0u && Stop == RKG_PFS_WALK_END && M.Reads == 0u, "head 为 0 的链不顺读（读函数没被调用）");

  // 防环：next 指回自身只读一次；两个节点互指各读一次
  memset(Fake, 0, sizeof(Fake));
  Fake[0].Va = 0x1E3FE0B78ull;
  Fake[0].W[0] = 0x1E3FE0B78ull;
  M.Node = Fake;
  M.N = 1u;
  M.Reads = 0u;
  N = RkgPfsChainWalk(0x1E3FE0B78ull, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 1u && M.Reads == 1u && Stop == RKG_PFS_WALK_LOOP && StopVa == 0x1E3FE0B78ull, "next 指回自身：只读一次，停在 loop");
  Fake[0].W[0] = 0x1E3FE0000ull;
  Fake[1].Va = 0x1E3FE0000ull;
  Fake[1].W[0] = 0x1E3FE0B78ull;
  M.N = 2u;
  M.Reads = 0u;
  N = RkgPfsChainWalk(0x1E3FE0B78ull, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 2u && M.Reads == 2u && Stop == RKG_PFS_WALK_LOOP && StopVa == 0x1E3FE0B78ull, "两个节点互指：各读一次，停在 loop");

  // 读不到：next 是出错地址 0x1CE98041780（不属于任何分配）；不按 8 字节对齐的 next 不读
  Fake[0].W[0] = 0x1CE98041780ull;
  M.N = 1u;
  M.Reads = 0u;
  N = RkgPfsChainWalk(0x1E3FE0B78ull, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 1u && Stop == RKG_PFS_WALK_UNMAPPED && StopVa == 0x1CE98041780ull,
        "[board] next = 出错地址 0x1CE98041780：读到 1 个节点后停在 not mapped");
  Fake[0].W[0] = 0x1E3FE0B7Cull;
  M.Reads = 0u;
  N = RkgPfsChainWalk(0x1E3FE0B78ull, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 1u && M.Reads == 1u && Stop == RKG_PFS_WALK_UNMAPPED && StopVa == 0x1E3FE0B7Cull, "next 不按 8 字节对齐：不读，按读不到停");

  // 上限：5 个节点的链只读 4 个，停在第 5 个
  for (k = 0u; k < 5u; k++) {
    Fake[k].Va = 0x10000ull + k * 0x40ull;
    Fake[k].W[0] = (k < 4u) ? 0x10000ull + (k + 1u) * 0x40ull : 0u;
  }
  M.N = 5u;
  N = RkgPfsChainWalk(0x10000ull, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == RKG_PFS_CHAIN_MAX && Stop == RKG_PFS_WALK_LIMIT && StopVa == 0x10100ull, "5 个节点的链：读 4 个，停在第 5 个 0x10100");

  // 节点邻近的行（出错时）
  N = RkgPfsNodeLines(0x1E3FE0B78ull, RKG_PFS_NODE_BYTES, Lines, 0u, RKG_PFS_DUMP_LINES_MAX);
  Check(N == 3u && Lines[0] == 0x1E3FE0B00ull && Lines[1] == 0x1E3FE0B40ull && Lines[2] == 0x1E3FE0B80ull,
        "[board] 节点 0x1E3FE0B78（跨两行）→ 0x1E3FE0B00、0x1E3FE0B40、0x1E3FE0B80");
  N = RkgPfsNodeLines(0x1E3FE0000ull, RKG_PFS_NODE_BYTES, Lines, N, RKG_PFS_DUMP_LINES_MAX);
  Check(N == 5u && Lines[3] == 0x1E3FDFFC0ull && Lines[4] == 0x1E3FE0000ull,
        "[board] 再加节点 0x1E3FE0000 → 0x1E3FDFFC0、0x1E3FE0000，两节点共 5 行");
  N = RkgPfsNodeLines(0x1E3FE0B78ull, RKG_PFS_NODE_BYTES, Lines, N, RKG_PFS_DUMP_LINES_MAX);
  Check(N == 5u, "同一节点再算一次：去重，仍 5 行");
  N = RkgPfsNodeLines(0x10ull, RKG_PFS_NODE_BYTES, Lines, 0u, RKG_PFS_DUMP_LINES_MAX);
  Check(N == 1u && Lines[0] == 0x0ull, "首字节在第 0 行：没有前一行，只有第 0 行");
  N = RkgPfsNodeLines(0x1E3FE0B78ull, RKG_PFS_NODE_BYTES, Lines, 0u, 2u);
  Check(N == 2u && Lines[1] == 0x1E3FE0B40ull, "上限 2 行：截在前 2 行");

  // 提交前快照的行：11 个用户流目标
  Nt = RkgPfsMov48Targets(PfsBoardStream, 302u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  N = RkgPfsTargetLines(T, Nt, Lines, RKG_PFS_PRE_LINES_MAX);
  Same = (N == 17u);
  for (k = 0u; Same && k < 17u; k++) {
    Same = (Lines[k] == PreLines[k]);
  }
  Check(Same, "[board] 11 个目标 → 17 行，与脚本算出的次序逐行相同（得 %u 行）", N);
  Check(N >= 12u && Lines[10] == 0x1E3FE0B40ull && Lines[11] == 0x1E3FE0B80ull,
        "[board] 含节点 0x1E3FE0B78 所在的 0x1E3FE0B40（next 是该行第 8 个字）与后一行 0x1E3FE0B80");
  // 上限：40 个相距 0x100 的目标，前 32 个各 2 行 = 64 行
  for (k = 0u; k < 40u; k++) {
    W[k] = (1ull << 56) | (66ull << 48) | (0x20000ull + (uint64_t)k * 0x100ull);
  }
  Nt = RkgPfsMov48Targets(W, 40u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  N = RkgPfsTargetLines(T, Nt, Lines, RKG_PFS_PRE_LINES_MAX);
  Check(Nt == RKG_PFS_TARGETS_MAX && N == RKG_PFS_PRE_LINES_MAX && Lines[63] == 0x20000ull + 31ull * 0x100ull + 0x40ull,
        "40 个目标截到 32 个，共 64 行，最后一行是第 32 个目标的后一行");
}

// PanVK 片元一侧的诊断记录 frag_diag 的读法。开发板实测（W 模式出错时的 pfdump #1）：报 CS 致命错误的是计算子队列
// CS 2，初始化流 015a0001fffda500 1700000000000003，上下文 0x1FFFDA500 的第一行 00000001fffda000 0000000000000003，
// user syncobjs 0x1FFFDA000 的三个序号 40、46、46；按上下文基址加 0x100 读到的一行全是 0（那是计算子队列的上下文，
// 片元流与顶点分块流从不写它）。字段的非零值与 mesa 单测 panvk_frag_diag 执行写入函数之后的内存相同（设想值：
// 顶点与分块流进入两遍结束分块、片元流等完一遍有分块的，门限 39，读到序号 40）。
static void
TestPfsFragDiag (void)
{
  static const uint64_t Init[2] = { 0x015A0001FFFDA500ull, 0x1700000000000003ull };
  uint64_t          Ctx[RKG_PFS_CTX_BYTES / 8u];
  uint64_t          Line[RKG_PFS_LINE_WORDS];
  RKG_PFS_TARGET    T[RKG_PFS_TARGETS_MAX];
  RKG_PFS_FRAG_DIAG D;
  uint32_t          Nt;
  int32_t           C;
  uint64_t          Va;

  Section("KMD-RCV-PF fragment diagnostic line (frag_diag)");
  // 上下文目标与它的第一个字
  Nt = RkgPfsMov48Targets(Init, 2u, RKG_PFS_SRC_INIT, T, 0u, RKG_PFS_TARGETS_MAX);
  C = RkgPfsFindCtx(T, Nt);
  Check(C == 0 && T[0].Va == 0x1FFFDA500ull, "[board] init +0 的 MOVE48 r90：子队列上下文 0x1FFFDA500");
  memset(Ctx, 0, sizeof(Ctx));
  Ctx[0] = 0x00000001FFFDA000ull;
  Ctx[1] = 0x0000000000000003ull;
  Va = RkgPfsFragDiagVa(Ctx[0]);
  Check(Va == 0x1FFFDA040ull, "[board] 上下文第一个字 0x1FFFDA000 → frag_diag 在 0x1FFFDA040（得 %llx）", (unsigned long long)Va);
  Check(C == 0 && Va != T[0].Va + 0x100u,
        "[board] 不再按上下文基址加 0x100（0x1FFFDA600）读：那是计算子队列的上下文，开发板读到全是 0");
  Check(Va - Ctx[0] >= RKG_PFS_SYNC_COUNT * RKG_PFS_SYNC_OBJ_BYTES && Va + RKG_PFS_LINE_BYTES <= Ctx[0] + RKG_PFS_SYNC_ALLOC,
        "[board] 这一行在 user syncobjs 读的 48 字节之后、数组的 192 字节分配之内");
  // 第一个字不像地址：不读
  Check(RkgPfsFragDiagVa(0u) == 0u, "第一个字 0：返回 0（按读不到处理）");
  Check(RkgPfsFragDiagVa(0x1FFFDA004ull) == 0u, "第一个字不按 8 字节对齐：返回 0");
  Check(RkgPfsFragDiagVa(0x800ull) == 0u, "第一个字小于 0x1000：返回 0");

  // 解码：开发板读到的全零行；写入一侧单测的结果（vt_passes 2、frag_passes 1、门限 39、序号 40）
  memset(Line, 0, sizeof(Line));
  RkgPfsFragDiagDecode(Line, &D);
  Check(D.VtPasses == 0u && D.FragPasses == 0u && D.WaitPoint == 0u && D.VtSeqno == 0u && D.FragTiledPasses == 0u,
        "[board] 全零行：vt passes 0, fragment pass 0 (0 with tiling), wait point 0, vt seqno 0");
  Line[0] = 0x0000000100000002ull;
  Line[1] = 39u;
  Line[2] = 40u;
  Line[3] = 0xFFFFFFFF00000001ull;   // 高 32 位是填充，不参与
  Line[4] = 0xFFFFFFFFFFFFFFFFull;   // 保留区不参与
  RkgPfsFragDiagDecode(Line, &D);
  Check(D.VtPasses == 2u && D.FragPasses == 1u && D.WaitPoint == 39u && D.VtSeqno == 40u && D.FragTiledPasses == 1u,
        "+0x0 低 32 位 vt_passes 2、高 32 位 frag_passes 1，+0x8 门限 39，+0x10 序号 40，+0x18 低 32 位 frag_tiled_passes 1");
  // 只清屏的渲染通道之后（mesa 单测的第二段）：frag_passes 2、frag_tiled_passes 仍为 1
  Line[0] = 0x0000000200000002ull;
  Line[1] = 40u;
  Line[2] = 41u;
  Line[3] = 0x0000000000000001ull;
  RkgPfsFragDiagDecode(Line, &D);
  Check(D.VtPasses == 2u && D.FragPasses == 2u && D.FragTiledPasses == 1u && D.WaitPoint == 40u && D.VtSeqno == 41u,
        "只清屏的通道之后：fragment pass 2 (1 with tiling)，vt passes 仍 2");
}

// PanVK 片元作业开始时的快照环 plist_snap 的读法（pfscene.h）。写的一侧在 mesa 单测 panvk_frag_diag 第 5 节：头在
// syncobjs + 0x80，8 个槽从 +0xc0 起各 0x140 字节；按开发板实测的 P 段出错现场的平铺
// 器上下文 0x1fffc6140（Polygon List 00080000007e4680）与分块指针表 0x7e4680 原文，第一遍写第 0 槽、10 遍之后环转过一圈。
// 这里核对 KMD 按同样的偏移取出同样的字段，挑槽取 tiler ctx 相同、序号最大的那一槽。
static void
TestPfsPlistSnap (void)
{
  static const uint64_t BoardCtx[16] = {
    0x00080000007E4680ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull,
    0x0000000000600200ull, 0x0000000000600200ull, 0, 0, 0, 0, 0, 0x0000000000000126ull, 0, 0, 0,
  };
  static const uint64_t BoardTable[16] = {
    0x3F00010463000000ull, 0xE400019A98032DA2ull, 0x3F40010463000000ull, 0xE400019C98032EC6ull,
    0x3F80010463000000ull, 0xE400019E98032FEAull, 0x3FC0010463000000ull, 0xE40001A09803310Eull,
    0x3C00010463400000ull, 0xE40001A298033232ull, 0x3C40010463400000ull, 0xE40001A498033356ull,
    0x3C80010463400000ull, 0xE40001A69803347Aull, 0x3CC0010463400000ull, 0xE40001A89803359Eull,
  };
  uint64_t           Line[RKG_PFS_LINE_WORDS];
  uint64_t           W[RKG_PFS_PSNAP_SLOT_WORDS];
  uint64_t           Now[16];
  RKG_PFS_PSNAP_HDR  H;
  RKG_PFS_PSNAP_SLOT S[RKG_PFS_PSNAP_SLOTS];
  RKG_PFS_CTX_SET    Set;
  uint32_t           Matches;
  uint32_t           I;

  Section("KMD-RCV-PF fragment-start snapshot ring (plist_snap)");
  // 位置：开发板的同步对象数组 0x1FFFDA000 → 头 0x1FFFDA080，第 0 槽 0x1FFFDA0C0，第 7 槽 0x1FFFDA980，止于 0x1FFFDAAC0
  Check(RkgPfsPsnapVa(0x1FFFDA000ull) == 0x1FFFDA080ull, "[board] syncobjs 0x1FFFDA000 → 头 0x1FFFDA080");
  Check(RkgPfsPsnapSlotVa(0x1FFFDA000ull, 0u) == 0x1FFFDA0C0ull && RkgPfsPsnapSlotVa(0x1FFFDA000ull, 7u) == 0x1FFFDA980ull &&
          RkgPfsPsnapSlotVa(0x1FFFDA000ull, 7u) + RKG_PFS_PSNAP_SLOT_BYTES == 0x1FFFDAAC0ull,
        "[board] 第 0 槽 0x1FFFDA0C0，第 7 槽 0x1FFFDA980，止于 0x1FFFDAAC0（mesa 的 PANVK_FRAG_SYNCOBJS_ALLOC 0xac0）");
  Check(RkgPfsPsnapSlotVa(0x1FFFDA000ull, 8u) == 0u && RkgPfsPsnapVa(0u) == 0u && RkgPfsPsnapVa(0x1FFFDA004ull) == 0u &&
          RkgPfsPsnapSlotVa(0x800ull, 0u) == 0u,
        "槽号 8、第一个字 0、不按 8 字节对齐、小于 0x1000：返回 0");

  // 头：magic、槽数、槽大小都对才认；标志关时 +0x80 那一行是数组分配的尾部（建队列时不清零，取任意值）
  memset(Line, 0, sizeof(Line));
  Line[0] = ((uint64_t)10u << 32) | RKG_PFS_PSNAP_MAGIC;
  Line[1] = ((uint64_t)8u << 32) | 2u;
  Line[2] = 0x140u;
  Check(RkgPfsPsnapHdrDecode(Line, &H) == 1u && H.Count == 10u && H.Next == 2u && H.Slots == 8u && H.SlotBytes == 0x140u,
        "头：+0x0 magic、+0x4 count 10、+0x8 next 2、+0xc slots 8、+0x10 slot_bytes 0x140（mesa 单测 10 遍之后）");
  Line[0] = 0u;
  Check(RkgPfsPsnapHdrDecode(Line, &H) == 0u && H.Magic == 0u, "magic 为 0（标志关）：不认");
  Line[0] = RKG_PFS_PSNAP_MAGIC;
  Line[1] = ((uint64_t)1u << 32);
  Check(RkgPfsPsnapHdrDecode(Line, &H) == 0u, "magic 对、槽数 1：不认（不是这一版的布局）");
  Line[1] = ((uint64_t)8u << 32);
  Line[2] = 0x1C0u;
  Check(RkgPfsPsnapHdrDecode(Line, &H) == 0u, "magic 对、槽大小 0x1c0：不认");

  // 槽：[board] P 段现场读表
  memset(W, 0, sizeof(W));
  W[0] = ((uint64_t)RKG_PFS_PSNAP_READ << 32) | 1u;
  W[1] = 0x1FFFC6140ull;
  memcpy(&W[RKG_PFS_PSNAP_CTX_WORD], BoardCtx, sizeof(BoardCtx));
  memcpy(&W[RKG_PFS_PSNAP_TABLE_WORD], BoardTable, sizeof(BoardTable));
  RkgPfsPsnapSlotDecode(W, &S[0]);
  Check(S[0].Seq == 1u && S[0].State == RKG_PFS_PSNAP_READ && S[0].TilerCtx == 0x1FFFC6140ull &&
          S[0].PolygonList == 0x00080000007E4680ull && S[0].TableVa == 0x7E4680ull,
        "[board] 槽：seq 1、state read、tiler ctx 1fffc6140、polygon_list 80000007e4680、表在 7e4680（低 32 位）");
  Check(W[RKG_PFS_PSNAP_CTX_WORD + RKG_PFS_PSNAP_PRIV_WORD] == 0x126u,
        "[board] 快照里平铺器上下文的字 12（Private state 字 24）是 0x126，与出错时 +40 行第 5 个字相同");
  W[0] = ((uint64_t)RKG_PFS_PSNAP_SKIPPED << 32) | 3u;
  RkgPfsPsnapSlotDecode(W, &S[1]);
  Check(S[1].State == RKG_PFS_PSNAP_SKIPPED && S[1].TableVa == 0u, "state skipped：不报表地址");
  W[0] = ((uint64_t)RKG_PFS_PSNAP_WRITING << 32) | 4u;
  RkgPfsPsnapSlotDecode(W, &S[2]);
  Check(S[2].Seq == 4u && S[2].State == RKG_PFS_PSNAP_WRITING && S[2].TableVa == 0u,
        "state writing（片元流停在快照中途）：seq 已记，不报表地址");
  Check(strcmp(RkgPfsPsnapStateName(0u), "no list") == 0 && strcmp(RkgPfsPsnapStateName(1u), "read") == 0 &&
          strcmp(RkgPfsPsnapStateName(2u), "skipped") == 0 && strcmp(RkgPfsPsnapStateName(3u), "writing") == 0 &&
          strcmp(RkgPfsPsnapStateName(4u), "?") == 0,
        "state 的名字：no list、read、skipped、writing，别的为 ?");

  // 逐字比：与快照相同为 0；P 段 +0 换成一个合法的块内指针 → 第 0 位
  memcpy(Now, BoardTable, sizeof(Now));
  Check(RkgPfsWordsDiffMask(&W[RKG_PFS_PSNAP_TABLE_WORD], Now, 16u) == 0u, "表与此刻相同：mask 0");
  Now[0] = 0x0000000000600240ull;
  Now[15] = 0u;
  Check(RkgPfsWordsDiffMask(&W[RKG_PFS_PSNAP_TABLE_WORD], Now, 16u) == 0x8001u && RkgPfsBitCount(0x8001u) == 2u,
        "第 0、15 个字不同：mask 8001，2 个字");
  Check(RkgPfsBitCount(0u) == 0u && RkgPfsBitCount(0xFFFFu) == 16u && RkgPfsBitCount(0xFFFFFFFFu) == 32u, "置位计数");

  // 挑槽：10 遍之后的环（第 0、1 槽是第 9、10 遍，第 2～7 槽是第 3～8 遍），各遍的平铺器上下文在两处轮换
  for (I = 0; I < RKG_PFS_PSNAP_SLOTS; I++) {
    memset(&S[I], 0, sizeof(S[I]));
    S[I].Seq = (I < 2u) ? 9u + I : 1u + I;
    S[I].State = RKG_PFS_PSNAP_READ;
    S[I].TilerCtx = (S[I].Seq & 1u) ? 0x1FFFC6140ull : 0x1FFFC6540ull;
  }
  Check(RkgPfsPsnapPick(S, RKG_PFS_PSNAP_SLOTS, 0x1FFFC6140ull, &Matches) == 0u && Matches == 4u,
        "tiler ctx 1fffc6140（奇数遍 3、5、7、9）：取序号最大的第 9 遍，在第 0 槽，4 个槽对得上");
  Check(RkgPfsPsnapPick(S, RKG_PFS_PSNAP_SLOTS, 0x1FFFC6540ull, &Matches) == 1u && Matches == 4u,
        "tiler ctx 1fffc6540（偶数遍）：取第 10 遍，在第 1 槽");
  Check(RkgPfsPsnapPick(S, RKG_PFS_PSNAP_SLOTS, 0x1E3FA0140ull, &Matches) == RKG_PFS_PSNAP_SLOTS && Matches == 0u,
        "没有对得上的槽：返回槽数");
  S[1].Seq = 0u;
  Check(RkgPfsPsnapPick(S, RKG_PFS_PSNAP_SLOTS, 0x1FFFC6540ull, &Matches) == 7u && Matches == 3u,
        "没写过的槽（seq 0）不算：取下一个最新的第 8 遍，在第 7 槽");

  // 上下文集合：去重、不收 0、满了不收
  memset(&Set, 0, sizeof(Set));
  (void)RkgPfsCtxSetAdd(&Set, 0x1FFFC6140ull);
  (void)RkgPfsCtxSetAdd(&Set, 0u);
  (void)RkgPfsCtxSetAdd(&Set, 0x1FFFC6140ull);
  Check(RkgPfsCtxSetAdd(&Set, 0x1E3FA0140ull) == 2u && Set.Va[0] == 0x1FFFC6140ull && Set.Va[1] == 0x1E3FA0140ull,
        "集合：重复的与 0 不收，按次序 1fffc6140、1e3fa0140");
  for (I = 0; I < 20u; I++) {
    (void)RkgPfsCtxSetAdd(&Set, 0x100000000ull + I * 0x80u);
  }
  Check(Set.N == RKG_PFS_PSNAP_CTX_MAX && Set.Va[RKG_PFS_PSNAP_CTX_MAX - 1u] == 0x100000000ull + 9u * 0x80u,
        "集合满了（%u 个）不再收", (unsigned)RKG_PFS_PSNAP_CTX_MAX);
}

// 平铺器上下文的取证读法（pfscene.h 的"一遍渲染的平铺器上下文"）：哪条子队列有、流里找哪一个寄存器的 MOVE48、
// 帧缓冲描述符指针去标志、上下文第一行按 mesa 树 src/panfrost/genxml/v10.xml 的 "Tiler Context" 解码。
static void
TestPfsTilerCtx (void)
{
  static const uint64_t Init[2] = { 0x015A0001FFFDA500ull, 0x1700000000000003ull };
  uint64_t          S[12];
  uint64_t          Line[RKG_PFS_LINE_WORDS];
  RKG_PFS_TARGET    T[RKG_PFS_TILER_MAX];
  RKG_PFS_TILER_CTX D;
  uint32_t          Dropped;
  uint32_t          N;
  uint32_t          i;

  Section("KMD-RCV-PF tiler context of a pass (tiler ctx)");
  Check(RkgPfsTilerSrcReg(RKG_PFS_CS_VT) == 40u && RkgPfsTilerSrcReg(RKG_PFS_CS_FRAG) == 40u && RkgPfsTilerSrcReg(2u) == 0u &&
        RkgPfsTilerSrcReg(3u) == 0u, "CS 0 找 IDVS TILER_CTX（r40），CS 1 找 FRAGMENT FBD_POINTER（r40），计算子队列 CS 2 不找");
  N = RkgPfsMov48RegTargets(Init, 2u, 40u, T, RKG_PFS_TILER_MAX, &Dropped);
  Check(N == 0u && Dropped == 0u, "[board] 计算子队列的初始化流（MOVE48 r90 0x1FFFDA500）里没有 r40 的目标");

  // 顶点与分块流：r40 的目标按首次出现去重；别的寄存器、小立即数与非 MOVE48 不算
  S[0] = 0x01280001E4030000ull;                      // MOVE48 r40 0x1E4030000
  S[1] = 0x01420001E4040000ull;                      // MOVE48 r66：不是 r40
  S[2] = 0x0228000000000000ull;                      // 操作码 2：不是 MOVE48
  S[3] = 0x0128000000000800ull;                      // MOVE48 r40 0x800：小于 0x1000
  S[4] = 0x01280001E4030000ull;                      // 重复
  S[5] = 0x01280001E4030080ull;                      // 第二个渲染通道
  N = RkgPfsMov48RegTargets(S, 6u, 40u, T, RKG_PFS_TILER_MAX, &Dropped);
  Check(N == 2u && Dropped == 0u && T[0].Va == 0x1E4030000ull && T[0].Word == 0u && T[0].Reg == 40u &&
        T[0].Src == RKG_PFS_SRC_STREAM && T[1].Va == 0x1E4030080ull && T[1].Word == 5u,
        "流里两个不同的 r40 目标：0x1E4030000（+0）与 0x1E4030080（+0x28），重复与 r66、0x800 不算（得 %u 个）", N);
  for (i = 0; i < 6u; i++) {
    S[6u + i] = 0x0128000000000000ull | (0x1E4031000ull + i * 0x80u);
  }
  N = RkgPfsMov48RegTargets(S, 12u, 40u, T, RKG_PFS_TILER_MAX, &Dropped);
  Check(N == RKG_PFS_TILER_MAX && Dropped == 4u && T[3].Va == 0x1E4031080ull,
        "8 个不同的值只跟前 4 个，另 4 条记作没跟（得 %u 个、没跟 %u 条）", N, Dropped);

  // 帧缓冲描述符指针：低 6 位是标志
  Check(RkgPfsFbdVa(0x1E4011001ull) == 0x1E4011000ull && RkgPfsFbdVa(0x1E401103Full) == 0x1E4011000ull &&
        RkgPfsFbdVa(0x1E4011040ull) == 0x1E4011040ull, "帧缓冲描述符指针去掉低 6 位标志");

  // 上下文第一行：Polygon List 是开发板实测的出错地址，其余按 v10.xml 编
  memset(Line, 0, sizeof(Line));
  Line[0] = 0x0000010463000000ull;                   // 字 0～1 Polygon List
  Line[1] = 0x0437077F00000FFFull;                   // 字 2 Hierarchy Mask 0xFFF；字 3 FB 1920x1080（各减 1）
  Line[2] = 0x1234567800000000ull;                   // 字 4 层数 1、偏移 0；字 5 不透明
  Line[3] = 0x00000001FFFD0000ull;                   // 字 6～7 Heap
  Line[4] = 0x00000001FFFD1010ull;                   // 字 8～9 Geometry buffer 0x1FFFD1000，大小 16 × 4 KiB
  Line[5] = 0x0000000000800040ull;                   // 字 10～11 Completed top
  Line[6] = 0x0000000000800080ull;                   // 字 12～13 Completed bottom
  Line[7] = 0xFFFFFFFFFFFFFFFFull;                   // 字 14～15 不在 0～13 里
  RkgPfsTilerCtxDecode(Line, &D);
  Check(D.PolygonList == 0x10463000000ull && D.HierMask == 0xFFFu && D.SamplePattern == 0u && D.FbWidth == 1920u &&
        D.FbHeight == 1080u && D.LayerCount == 1u && D.LayerOffset == 0 && D.Heap == 0x1FFFD0000ull &&
        D.GeomBuf == 0x1FFFD1000ull && D.GeomBufSize == 65536u && D.CompletedTop == 0x800040ull &&
        D.CompletedBottom == 0x800080ull,
        "[board] Polygon List 0x10463000000（出错地址），heap 0x1FFFD0000，geom_buf 0x1FFFD1000 / 65536，completed 0x800040 / "
        "0x800080，fb 1920x1080，1 层");
  Line[1] = 0x00000000000E5FFFull;                   // Hierarchy Mask 0x1FFF，Sample Pattern 2，第 17 位（不在两字段内）
  Line[2] = 0x000000000001FF07ull;                   // 层数 8，偏移 -1（9 位有符号 0x1FF）
  Line[4] = 0x0000000000000FFFull;                   // 地址 0、大小 0xFFF × 4 KiB
  RkgPfsTilerCtxDecode(Line, &D);
  Check(D.HierMask == 0x1FFFu && D.SamplePattern == 2u && D.FbWidth == 1u && D.FbHeight == 1u && D.LayerCount == 8u &&
        D.LayerOffset == -1 && D.GeomBuf == 0u && D.GeomBufSize == 0xFFF000u,
        "字段边界：掩码 13 位、样本模式 3 位、层偏移按 9 位有符号（-1）、几何缓冲大小 12 位");
  Check(D.PolygonListVa == 0x10463000000ull && D.PolygonListHigh == 0u, "高 16 位为 0 时 Polygon List 的地址就是原文");
}

// Polygon List 的高 16 位、块指针、多边形列表区的扫描终点与逐字分类（pfscene.h 的 RKG_PFS_VA_MASK 一段）。输入是
// 开发板两次页错误现场 cs1 平铺器上下文字 0～13 的原文（D、P 两段各一次）；分类用的字是设想值。
static void
TestPfsPlistScan (void)
{
  // D 段（tiler ctx 1e3fa0140）与 P 段（tiler ctx 1fffc6140）的字 0～13
  static const uint64_t BoardD[RKG_PFS_LINE_WORDS] = {
    0x00080000009F5480ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull, 0x0000000000800200ull,
    0x0000000000800200ull, 0 };
  static const uint64_t BoardP[RKG_PFS_LINE_WORDS] = {
    0x00080000007E4680ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull, 0x0000000000600200ull,
    0x0000000000600200ull, 0 };
  uint64_t           Line[RKG_PFS_LINE_WORDS];
  uint64_t           W[8];
  RKG_PFS_TILER_CTX  D;
  RKG_PFS_HEAP_DESC  H;
  RKG_PFS_PLIST_SCAN S;
  uint64_t           Base;
  uint64_t           Size;
  uint64_t           End;
  uint64_t           Chunk;
  uint32_t           How;

  Section("KMD-RCV-PF polygon list address and scan (plist scan)");
  RkgPfsTilerCtxDecode(BoardD, &D);
  Check(D.PolygonList == 0x00080000009F5480ull && D.PolygonListVa == 0x9F5480ull && D.PolygonListHigh == 0x0008u &&
        D.HierMask == 0xFEu && D.FbWidth == 1920u && D.FbHeight == 1080u && D.Heap == 0x1FFFDF000ull &&
        D.GeomBuf == 0x1FFFE0000ull && D.GeomBufSize == 65536u && D.CompletedTop == 0x800200ull &&
        D.CompletedBottom == 0x800200ull,
        "[board] D：polygon_list 00080000009f5480 → 地址 0x9F5480、高 16 位 0008；completed 0x800200，掩码 0xfe");
  Check(RkgPfsChunkSpan(0x800200ull, &Base, &Size) == 1u && Base == 0x800000ull && Size == 0x200000ull,
        "[board] 块指针 0x800200 → 块 0x800000、2 MiB（与 TILER_OOM 的 reply chunk 800200 同一编码）");
  Check(RkgPfsChunkSpan(0u, &Base, &Size) == 0u && Base == 0u && Size == 0u &&
        RkgPfsChunkSpan(0x800000ull, &Base, &Size) == 0u && Base == 0u && Size == 0u,
        "块指针为 0 或大小为 0 时没有块");
  End = RkgPfsPlistScanEnd(&D, &How, &Chunk);
  Check(End == 0xA00000ull && How == RKG_PFS_PLIST_END_TOP && Chunk == 0x800000ull && End - D.PolygonListVa == 0xAB80u,
        "[board] D：扫到 completed_top 那一块的块尾 0xA00000，0xab80 字节（得 %llx，方式 %u）", (unsigned long long)End, How);
  RkgPfsTilerCtxDecode(BoardP, &D);
  End = RkgPfsPlistScanEnd(&D, &How, &Chunk);
  Check(D.PolygonListVa == 0x7E4680ull && D.PolygonListHigh == 0x0008u && End == 0x800000ull &&
        How == RKG_PFS_PLIST_END_TOP && Chunk == 0x600000ull && End - D.PolygonListVa == 0x1B980u,
        "[board] P：地址 0x7E4680 在块 0x600000 里，扫到 0x800000，0x1b980 字节");

  // 只在 completed_bottom 那一块里；两块都不含；块尾超出上限
  memcpy(Line, BoardP, sizeof(Line));
  Line[5] = 0;
  RkgPfsTilerCtxDecode(Line, &D);
  End = RkgPfsPlistScanEnd(&D, &How, &Chunk);
  Check(End == 0x800000ull && How == RKG_PFS_PLIST_END_BOTTOM && Chunk == 0x600000ull, "completed_top 为 0 时按 completed_bottom");
  Line[0] = 0x0000010463000000ull;                   // 开发板实测的出错地址：不在任何块里
  RkgPfsTilerCtxDecode(Line, &D);
  End = RkgPfsPlistScanEnd(&D, &How, &Chunk);
  Check(End == 0x10463000000ull + RKG_PFS_PLIST_SCAN_MAX && How == RKG_PFS_PLIST_END_CAP && Chunk == 0u,
        "两块都不含时扫 RKG_PFS_PLIST_SCAN_MAX 字节");
  Line[0] = 0x0000000000600040ull;                   // 块头之后：到块尾 0x1fffc0 字节，超出 256 KiB
  RkgPfsTilerCtxDecode(Line, &D);
  End = RkgPfsPlistScanEnd(&D, &How, &Chunk);
  Check(End == 0x600040ull + RKG_PFS_PLIST_SCAN_MAX && How == RKG_PFS_PLIST_END_CAP, "块尾超出上限时只扫上限");
  Line[0] = 0x0008000000000000ull;                   // 只有高位：地址为 0
  RkgPfsTilerCtxDecode(Line, &D);
  Check(D.PolygonListVa == 0u && RkgPfsPlistScanEnd(&D, &How, &Chunk) == 0u, "地址为 0 时不扫");

  // 逐字分类：本遍块按低 48 位比，高位带标志的也算本遍块
  RkgPfsTilerCtxDecode(BoardD, &D);
  memset(&S, 0, sizeof(S));
  W[0] = 0;
  W[1] = 0x0000000000800200ull;                      // 块 0x800000 的块指针
  W[2] = 0x00080000009F5480ull;                      // 高位带 0008、低 48 位在块里
  W[3] = 0x0000000000400200ull;                      // 别的块
  W[4] = 0x0000010463000000ull;                      // 开发板实测出错地址的两族
  W[5] = 0x000001CE98041780ull;
  W[6] = 0x0000000000A00000ull;                      // 块尾：右开，不在块里
  W[7] = 0x0000000000000007ull;
  RkgPfsPlistScanAdd(&S, &D, NULL, W, 8u, 0x40u);
  Check(S.Zero == 1u && S.InPass == 2u && S.InCurrent == 0u && S.Other == 5u && S.Shown == RKG_PFS_PLIST_OTHER_MAX &&
        S.OtherOff[0] == 0x58u &&
        S.OtherVal[0] == 0x400200ull && S.OtherOff[1] == 0x60u && S.OtherVal[1] == 0x10463000000ull &&
        S.OtherOff[3] == 0x70u && S.OtherVal[3] == 0xA00000ull,
        "0 一个、本遍块两个（含带高位的）、其它五个只记前 4 个的偏移与原文（得 %u/%u/%u）", S.Zero, S.InPass, S.Other);
  RkgPfsPlistScanAdd(&S, &D, NULL, W, 1u, 0x80u);
  Check(S.Zero == 2u && S.Other == 5u && S.Shown == RKG_PFS_PLIST_OTHER_MAX, "第二段接着累加");

  // 当前块一类：[board] 第 848 包 D 段的堆描述符（当前块 0x600000）。completed 0x800200 / 0x400200 两块里的算本遍块，
  // 0x600000 块里的算当前块，不再算进"其它"；块尾右开
  memcpy(Line, BoardD, sizeof(Line));
  Line[6] = 0x0000000000400200ull;                   // [board] 第 848 包 D 段 completed_bottom
  RkgPfsTilerCtxDecode(Line, &D);
  W[0] = 0x0020000000000029ull;                      // [board] 堆描述符的字 0～7
  W[1] = 0x0000000000600000ull;
  W[2] = 0x0000000000731B40ull;
  W[3] = 0x00000000007BC800ull;
  RkgPfsHeapDescDecode(W, &H);
  memset(&S, 0, sizeof(S));
  W[0] = 0x0000000000731B00ull;                      // 当前块里（低于 bottom）
  W[1] = 0x00080000006A0000ull;                      // 高位带标志、当前块里
  W[2] = 0x0000000000400200ull;                      // completed_bottom 那一块
  W[3] = 0x0000000000800000ull;                      // 当前块的块尾：右开，落在 completed_top 那一块
  W[4] = 0xE40001D898041C86ull;                      // [board] D 段 +0 第一个字
  W[5] = 0;
  W[6] = 0x0000000000A00000ull;                      // completed_top 那一块的块尾：右开，其它
  W[7] = 0x00000000007FFFF8ull;                      // 当前块最后一个字
  RkgPfsPlistScanAdd(&S, &D, &H, W, 8u, 0u);
  Check(H.Base == 0x600000ull && H.Size == 0x200000u && S.Zero == 1u && S.InPass == 2u && S.InCurrent == 3u && S.Other == 2u &&
        S.OtherVal[0] == 0xE40001D898041C86ull && S.OtherOff[0] == 0x20u && S.OtherVal[1] == 0xA00000ull,
        "[board] 当前块 0x600000 里的字单分一类（3 个），completed 两块 2 个，其它只剩 2 个（得 %u/%u/%u/%u）", S.Zero, S.InPass,
        S.InCurrent, S.Other);

  // 堆描述符（字 1 Size、字 2～3 Base、字 4～5 Bottom、字 6～7 Top），按 PanVK init_tiler 的写法编
  W[0] = 0x0020000000000000ull;
  W[1] = 0x400000ull;
  W[2] = 0x400040ull;
  W[3] = 0x600000ull;
  RkgPfsHeapDescDecode(W, &H);
  Check(H.Size == 0x200000u && H.Base == 0x400000ull && H.Bottom == 0x400040ull && H.Top == 0x600000ull,
        "堆描述符：size 2 MiB、base 首块、bottom = base + 64、top = base + size");
}

// 出错地址的来源：PLR 的掩码、逐字比对、本遍的块链与当前块。输入见文件头"出错地址的来源"一条。
typedef struct {
  uint64_t Va;
  uint64_t W;
} PFS_SRC_MEM;

static const PFS_SRC_MEM *gSrcMem;
static uint32_t           gSrcMemN;
static uint32_t           gSrcReads;

// 按字查表的读函数：从第一个表里没有的字起算读不到
static uint32_t
SrcMemRead (void *Arg, uint64_t Va, uint64_t *W, uint32_t Words)
{
  uint32_t k;

  (void)Arg;
  gSrcReads++;
  for (k = 0u; k < Words; k++) {
    uint32_t i;

    for (i = 0u; i < gSrcMemN && gSrcMem[i].Va != Va + (uint64_t)k * 8u; i++) {
    }
    if (i == gSrcMemN) {
      return k;
    }
    W[k] = gSrcMem[i].W;
  }
  return Words;
}

// 第 i 条记录（0 = Polygon List 处的那一条）：第一个字逐条加 0x2_0000_0124；第二个字位 57:54 是 (12 + i) mod 16，
// 位 22 起是 0x18e 加上进位，再或上 0x0104_0000_0000。i = 0..7 与开发板 D 段 +0/+40 两行原文逐字相同。
static void
SrcRecord (uint64_t First0, int32_t i, uint64_t *W0, uint64_t *W1)
{
  int32_t  X = 12 + i;
  int32_t  Y = 0x18E + ((X >= 0) ? X / 16 : -((15 - X) / 16));
  uint32_t Xm = (uint32_t)(((X % 16) + 16) % 16);

  *W0 = First0 + (uint64_t)(int64_t)i * 0x200000124ull;
  *W1 = ((uint64_t)(0x3C00u + Xm * 0x40u) << 48) | 0x0000010400000000ull | ((uint64_t)(uint32_t)Y << 22);
}

static void
TestPfsPlistSource (void)
{
  // [board] 第 848 包 D 段 cs1 polygon list 9f5480 +0、+40 两行原文
  static const uint64_t BoardD[16] = {
    0xE40001D898041C86ull, 0x3F00010463800000ull, 0xE40001DA98041DAAull, 0x3F40010463800000ull,
    0xE40001DC98041ECEull, 0x3F80010463800000ull, 0xE40001DE98041FF2ull, 0x3FC0010463800000ull,
    0xE40001E098042116ull, 0x3C00010463C00000ull, 0xE40001E29804223Aull, 0x3C40010463C00000ull,
    0xE40001E49804235Eull, 0x3C80010463C00000ull, 0xE40001E698042482ull, 0x3CC0010463C00000ull };
  // [board] 第 848 包 D 段 cs1 tiler ctx 1e3fa0140 字 0～13 原文
  static const uint64_t CtxD[RKG_PFS_LINE_WORDS] = {
    0x00080000009F5480ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull, 0x0000000000800200ull,
    0x0000000000400200ull, 0 };
  // [board] 同一包 P 段 polygon list 7d3880 +0 一行原文
  static const uint64_t BoardP[8] = {
    0xE40001D8980350FEull, 0x3F00010463800000ull, 0xE40001DA98035222ull, 0x3F40010463800000ull,
    0xE40001DC98035346ull, 0x3F80010463800000ull, 0xE40001DE9803546Aull, 0x3FC0010463800000ull };
  static PFS_SRC_MEM Mem[48];
  uint64_t           Line[RKG_PFS_LINE_WORDS];
  uint64_t           W[8];
  uint64_t           Base[RKG_PFS_PLIST_CHUNKS];
  uint64_t           Size[RKG_PFS_PLIST_CHUNKS];
  uint64_t           W0;
  uint64_t           W1;
  RKG_PFS_TILER_CTX  D;
  RKG_PFS_HEAP_DESC  H;
  RKG_PFS_PLIST_SRC  S;
  uint32_t           N;
  uint32_t           k;
  int32_t            i;
  int                Ok = 1;

  Section("KMD-RCV-PF fault va source in the polygon list (plist source)");
  // 记录的推法与原文一致：i = 0..7 推出来的 16 个字就是 D 段两行原文；P 段只差第一个字的起点
  for (i = 0; i < 8; i++) {
    SrcRecord(BoardD[0], i, &W0, &W1);
    if (W0 != BoardD[i * 2] || W1 != BoardD[i * 2 + 1]) {
      Ok = 0;
    }
    SrcRecord(BoardP[0], i, &W0, &W1);
    if (i < 4 && (W0 != BoardP[i * 2] || W1 != BoardP[i * 2 + 1])) {
      Ok = 0;
    }
  }
  Check(Ok, "[board] D 段 +0/+40 与 P 段 +0 的 16 字节记录按同一步长排列（第一个字加 0x2_0000_0124，第二个字计数进位）");

  // 掩码：两族出错地址都由这种字得到；高 16 位与低 7 位不比
  SrcRecord(BoardD[0], -5, &W0, &W1);
  Check(W0 == 0xE40001CE980416D2ull && RkgPfsPlrPtrMatch(W0, 0x1CE98041680ull) && !RkgPfsPlrPtrMatch(BoardD[0], 0x1CE98041680ull),
        "[board] D：往回第 5 条记录的第一个字 %016llx 按掩码等于出错地址 0x1CE98041680；Polygon List 处的那一个不等",
        (unsigned long long)W0);
  SrcRecord(BoardP[0], -5, &W0, &W1);
  Check(W0 == 0xE40001CE98034B4Aull && RkgPfsPlrPtrMatch(W0, 0x1CE98034B00ull),
        "[board] P：往回第 5 条记录的第一个字 %016llx 按掩码等于出错地址 0x1CE98034B00", (unsigned long long)W0);
  Check(RkgPfsPlrPtrMatch(0x3C00010463000000ull, 0x10463000000ull) && RkgPfsPlrPtrMatch(0x3E40010464000000ull, 0x10464000000ull) &&
        !RkgPfsPlrPtrMatch(BoardD[1], 0x10463000000ull),
        "[board] 0x1046xxxxxxx 一族是第二个字的低 48 位（4 MiB 对齐，y 字段不同的记录）");
  Check(!RkgPfsPlrPtrMatch(0u, 0x1CE98041680ull) && !RkgPfsPlrPtrMatch(0xE400000000000000ull, 0u) &&
        !RkgPfsPlrPtrMatch(0x1CE98041680ull, 0u) && !RkgPfsPlrPtrMatch(0x1CE98041700ull, 0x1CE98041680ull) &&
        RkgPfsPlrPtrMatch(0x1CE980416FFull, 0x1CE98041680ull),
        "掩码为 0 的不算；128 字节以内同一格算命中，下一格不算");

  // 逐字比对：Polygon List 之下两行（推算值）加 D 段两行原文，命中只有往回第 5 条记录的第一个字（0x9f5430）
  memset(&S, 0, sizeof(S));
  for (i = -8; i < 0; i++) {
    SrcRecord(BoardD[0], i, &W[0], &W[1]);
    RkgPfsPlistSrcAdd(&S, 0x1CE98041680ull, W, 2u, 0x9F5480ull + (uint64_t)(int64_t)i * 16);
  }
  RkgPfsPlistSrcAdd(&S, 0x1CE98041680ull, BoardD, 16u, 0x9F5480ull);
  Check(S.Hits == 1u && S.Shown == 1u && S.HitVa[0] == 0x9F5430ull && S.HitVal[0] == 0xE40001CE980416D2ull &&
        S.NearVa == 0x9F5430ull && S.NearDist == 0x52u,
        "[board] D：来源在 Polygon List 之下 0x50 字节（0x9f5430），最近的字也是它（距离 0x52）");
  memset(&S, 0, sizeof(S));
  RkgPfsPlistSrcAdd(&S, 0x1CE98041680ull, BoardD, 16u, 0x9F5480ull);
  Check(S.Hits == 0u && S.Shown == 0u && S.NearVa == 0x9F5480ull && S.NearVal == BoardD[0] && S.NearDist == 0xA00000606ull,
        "[board] 只有两行原文时没有命中，最近的是 +0 的第一个字（距离 0xa00000606：高位 0x1d8 对 0x1ce）");
  memset(&S, 0, sizeof(S));
  for (k = 0u; k < 6u; k++) {
    W[k] = 0x0000010463000000ull | ((uint64_t)k << 54);   // 6 个都按掩码相等
  }
  W[6] = 0;
  W[7] = 0x10463000080ull;
  RkgPfsPlistSrcAdd(&S, 0x10463000000ull, W, 8u, 0x400000ull);
  Check(S.Hits == 6u && S.Shown == RKG_PFS_PLIST_SRC_MAX && S.HitVa[3] == 0x400018ull && S.NearVa == 0x400000ull &&
        S.NearDist == 0u, "命中 6 处只记前 4 处，总数照计；0 不参与最近");

  // 本遍的块链与当前块。[board] D：completed 0x800200 → 块头 next 0x400200 = completed_bottom；当前块 0x600000
  memcpy(Line, CtxD, sizeof(Line));
  RkgPfsTilerCtxDecode(Line, &D);
  W[0] = 0x0020000000000029ull;
  W[1] = 0x0000000000600000ull;
  W[2] = 0x0000000000731B40ull;
  W[3] = 0x00000000007BC800ull;
  RkgPfsHeapDescDecode(W, &H);
  k = 0u;
  Mem[k].Va = 0x800000ull;  Mem[k++].W = 0x0000000000400200ull;   // [board] chunk 2 seq 19 at 800000: hdr 0000000000400200
  Mem[k].Va = 0x400000ull;  Mem[k++].W = 0u;                      // [board] chunk 0 seq 17 at 400000: hdr 0
  Mem[k].Va = 0x600000ull;  Mem[k++].W = 0u;                      // [board] chunk 1 seq 18 at 600000: hdr 0
  gSrcMem = Mem;
  gSrcMemN = k;
  gSrcReads = 0u;
  N = RkgPfsPassChunks(&D, &H, SrcMemRead, NULL, Base, Size, RKG_PFS_PLIST_CHUNKS);
  Check(N == 3u && Base[0] == 0x800000ull && Base[1] == 0x400000ull && Base[2] == 0x600000ull && Size[0] == 0x200000ull &&
        Size[2] == 0x200000ull && gSrcReads == 1u,
        "[board] D：块链 0x800000 → 0x400000（走到 completed_bottom 就停，只读 1 个块头），再加当前块 0x600000（得 %u 块）", N);
  // [board] P：completed 0x400200 → 块头 next 0x600200 = completed_bottom；当前块 0x800000
  Line[5] = 0x0000000000400200ull;
  Line[6] = 0x0000000000600200ull;
  RkgPfsTilerCtxDecode(Line, &D);
  H.Base = 0x800000ull;
  Mem[0].Va = 0x400000ull;  Mem[0].W = 0x0000000000600200ull;     // [board] chunk 0 seq 17 at 400000: hdr 0000000000600200
  Mem[1].Va = 0x600000ull;  Mem[1].W = 0u;
  Mem[2].Va = 0x800000ull;  Mem[2].W = 0u;
  N = RkgPfsPassChunks(&D, &H, SrcMemRead, NULL, Base, Size, RKG_PFS_PLIST_CHUNKS);
  Check(N == 3u && Base[0] == 0x400000ull && Base[1] == 0x600000ull && Base[2] == 0x800000ull,
        "[board] P：块链 0x400000 → 0x600000，再加当前块 0x800000");
  // 块头读不到：链断在第一块，completed_bottom 补上；当前块与链里的块相同时不重复
  gSrcMemN = 0u;
  H.Base = 0x400000ull;
  N = RkgPfsPassChunks(&D, &H, SrcMemRead, NULL, Base, Size, RKG_PFS_PLIST_CHUNKS);
  Check(N == 2u && Base[0] == 0x400000ull && Base[1] == 0x600000ull, "块头读不到时补上 completed_bottom；当前块已列过时不重复");
  // 块头成环（0x400000 → 0x400200）：不重复列；completed_bottom 仍补上
  Mem[0].W = 0x0000000000400200ull;
  gSrcMemN = 1u;
  N = RkgPfsPassChunks(&D, NULL, SrcMemRead, NULL, Base, Size, RKG_PFS_PLIST_CHUNKS);
  Check(N == 2u && Base[0] == 0x400000ull && Base[1] == 0x600000ull, "块头 next 指回自己时停下，不重复列");
  // 链长于上限：只列 Max 块
  for (k = 0u; k < 12u; k++) {
    Mem[k].Va = 0x1000000ull + (uint64_t)k * 0x200000ull;
    Mem[k].W = (0x1000000ull + (uint64_t)(k + 1u) * 0x200000ull) | 0x200u;
  }
  gSrcMemN = 12u;
  Line[5] = 0x0000000001000200ull;
  Line[6] = 0x0000000002800200ull;                   // 第 13 块
  RkgPfsTilerCtxDecode(Line, &D);
  N = RkgPfsPassChunks(&D, &H, SrcMemRead, NULL, Base, Size, 4u);
  Check(N == 4u && Base[3] == 0x1600000ull, "链长于上限时只列前 %u 块", 4u);
  // 没有 completed 块也没有堆描述符：0 块
  Line[5] = 0;
  Line[6] = 0;
  RkgPfsTilerCtxDecode(Line, &D);
  Check(RkgPfsPassChunks(&D, NULL, SrcMemRead, NULL, Base, Size, RKG_PFS_PLIST_CHUNKS) == 0u, "没有块时返回 0");
  gSrcMem = NULL;
  gSrcMemN = 0u;
}

// 页错误状态字的解码。四个状态字是开发板实测（zink 下 glbench 的 94 次页错误只有这四个取值），其余是设想值。
static void
TestPfsFaultDecode (void)
{
  static const struct {
    uint32_t Status;
    uint32_t Core;
  } Board[4] = { { 0x006002C0u, 0u }, { 0x046002C0u, 2u }, { 0x206002C0u, 16u }, { 0x246002C0u, 18u } };
  RKG_PFS_FAULT_SRC S;
  uint32_t          k;

  Section("KMD-RCV-PF fault status decode");
  for (k = 0u; k < 4u; k++) {
    RkgPfsFaultDecode(Board[k].Status, &S);
    Check(S.Exception == 0xC0u && S.Level == 0u && S.Access == 2u && S.SourceId == (Board[k].Status >> 16) &&
          S.Core == Board[k].Core && S.Utlb == 0u && S.Requester == 6u,
          "[board] status %08x → 第 0 级转换错误、读、核 %u、微 TLB 0、请求者 6", Board[k].Status, Board[k].Core);
    Check(strcmp(RkgPfsCoreTypeName(S.Core), "shader") == 0 && strcmp(RkgPfsRequesterName(&S), "plr") == 0 &&
          strcmp(RkgPfsAccessName(S.Access), "READ") == 0, "[board] status %08x → shader / plr / READ", Board[k].Status);
  }
  // 命令流前端：核编号 62 → 来源编号 62 << 9 = 0x7C00；请求者不查表
  RkgPfsFaultDecode(0x7C0003C1u, &S);
  Check(S.Core == 62u && S.Access == 3u && S.Exception == 0xC1u && S.Level == 1u && strcmp(RkgPfsCoreTypeName(62u), "csf") == 0 &&
        strcmp(RkgPfsRequesterName(&S), "-") == 0 && strcmp(RkgPfsAccessName(3u), "WRITE") == 0,
        "status 7c0003c1 → csf、写、第 1 级转换错误，请求者不查表");
  // 着色器核的写：请求者 8 是 lsc，12 是 tb0；读表里的 6（plr）在写表里没有
  RkgPfsFaultDecode((((1u << 9) | (8u << 4)) << 16) | 0x3C3u, &S);
  Check(S.Core == 1u && S.Requester == 8u && S.Level == 3u && strcmp(RkgPfsRequesterName(&S), "lsc") == 0, "着色器核写、请求者 8 → lsc");
  RkgPfsFaultDecode((((1u << 9) | (12u << 4)) << 16) | 0x3C3u, &S);
  Check(strcmp(RkgPfsRequesterName(&S), "tb0") == 0, "着色器核写、请求者 12 → tb0");
  RkgPfsFaultDecode((((1u << 9) | (6u << 4)) << 16) | 0x3C3u, &S);
  Check(strcmp(RkgPfsRequesterName(&S), "-") == 0, "着色器核写、请求者 6 → 写表里没有");
  RkgPfsFaultDecode((((3u << 9) | (1u << 8)) << 16) | 0x2C0u, &S);
  Check(S.Utlb == 1u && strcmp(RkgPfsRequesterName(&S), "load-store-cache") == 0, "着色器核、微 TLB 位 1 → load-store-cache");
  // 分块器：核编号 51；读请求者 3 是 idx，写请求者 2 是 tcu_pcb，微 TLB 位 1 是多边形列表写入器
  RkgPfsFaultDecode((((51u << 9) | (3u << 4)) << 16) | 0x2C2u, &S);
  Check(S.Core == 51u && strcmp(RkgPfsCoreTypeName(51u), "tiler") == 0 && strcmp(RkgPfsRequesterName(&S), "idx") == 0 && S.Level == 2u,
        "分块器读、请求者 3 → idx");
  RkgPfsFaultDecode((((51u << 9) | (2u << 4)) << 16) | 0x3C2u, &S);
  Check(strcmp(RkgPfsRequesterName(&S), "tcu_pcb") == 0, "分块器写、请求者 2 → tcu_pcb");
  RkgPfsFaultDecode((((51u << 9) | (1u << 8)) << 16) | 0x3C2u, &S);
  Check(strcmp(RkgPfsRequesterName(&S), "polygon-list-writer") == 0, "分块器、微 TLB 位 1 → polygon-list-writer");
  // 其余类别与表外的编号；不是转换错误的异常类型没有级别
  Check(strcmp(RkgPfsCoreTypeName(31u), "shader") == 0 && strcmp(RkgPfsCoreTypeName(32u), "unknown") == 0 &&
        strcmp(RkgPfsCoreTypeName(47u), "l2c") == 0 && strcmp(RkgPfsCoreTypeName(48u), "memsys") == 0 &&
        strcmp(RkgPfsCoreTypeName(55u), "mmu") == 0 && strcmp(RkgPfsCoreTypeName(127u), "unknown") == 0,
        "核编号的类别：31 shader、32 unknown、47 l2c、48 memsys、55 mmu、127 unknown");
  RkgPfsFaultDecode(0x000000C8u, &S);
  Check(S.Level == RKG_PFS_NO_LEVEL && strcmp(RkgPfsAccessName(S.Access), "ATOMIC") == 0, "异常 0xc8（权限错误）没有转换级别");
  RkgPfsFaultDecode(0x000001C4u, &S);
  Check(S.Level == 4u && strcmp(RkgPfsAccessName(S.Access), "EXECUTE") == 0, "异常 0xc4 是第 4 级转换错误，访问 1 是 EXECUTE");
}

// 出错地址附近的字的匹配。出错地址取开发板实测的九个取值；边界是出错地址 ± 0x80。
static void
TestPfsScan (void)
{
  static const uint64_t Board[9] = { 0x10463000000ull, 0x1CE98024B00ull, 0x1CE9803CF80ull, 0x10461400000ull, 0x10464000000ull,
                                     0x1CE98041780ull, 0x1CE98041680ull, 0xF298038C00ull,  0x10460400000ull };
  static uint64_t Page[512];
  uint32_t        Idx[RKG_PFS_SCAN_HITS_MAX];
  uint32_t        k;
  uint32_t        n;
  int             Ok = 1;

  Section("KMD-RCV-PF scan match");
  for (k = 0u; k < 9u; k++) {
    uint64_t Va = Board[k];

    if (!RkgPfsScanMatch(Va, Va) || !RkgPfsScanMatch(Va - 0x80u, Va) || RkgPfsScanMatch(Va - 0x81u, Va) ||
        !RkgPfsScanMatch(Va + 0x7Fu, Va) || RkgPfsScanMatch(Va + 0x80u, Va) || RkgPfsScanMatch(0u, Va)) {
      Ok = 0;
    }
  }
  Check(Ok, "[board] 九个出错地址：地址本身、−0x80、+0x7f 命中；−0x81、+0x80 与 0 不命中");
  // 第 4、5 次测量的对应取值相差 0x1000000 与 0x1cc80，互不命中
  Check(!RkgPfsScanMatch(0x10464000000ull, 0x10463000000ull) && !RkgPfsScanMatch(0x1CE98041780ull, 0x1CE98024B00ull),
        "[board] 两组出错地址之间互不命中");
  // 很小的出错地址：0 与小于 0x1000 的字不算；窗口在 0 处截断
  Check(!RkgPfsScanMatch(0u, 0x40u) && !RkgPfsScanMatch(0x40u, 0x40u) && !RkgPfsScanMatch(0xFFFu, 0x1000u) &&
        RkgPfsScanMatch(0x1000u, 0x1000u) && RkgPfsScanMatch(0x1000u, 0x1070u) && !RkgPfsScanMatch(0x1000u, 0x1081u),
        "小于 0x1000 的字不算命中；出错地址 0x1000 时字 0x1000 命中");
  // 上界越过 2^64 时不设上界
  Check(RkgPfsScanMatch(0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFC0ull) && !RkgPfsScanMatch(0xFFFFFFFFFFFFFF3Full, 0xFFFFFFFFFFFFFFC0ull) &&
        RkgPfsScanMatch(0xFFFFFFFFFFFFFF40ull, 0xFFFFFFFFFFFFFFC0ull), "两边都按低 48 位比：接近 48 位上限时上界不回绕");
  // [board] 第 848 包：PLR 当成指针的字高 16 位带着别的位，按低 48 位比才能命中（D 段往回推的 e40001ce980416d2 离出错
  // 地址 0x52；第二个字 3f00010463800000 一族的低 48 位本身就是出错地址那一族）
  Check(RkgPfsScanMatch(0xE40001CE980416D2ull, 0x1CE98041680ull) && RkgPfsScanMatch(0x3C00010463000000ull, 0x10463000000ull) &&
        !RkgPfsScanMatch(0xE40001D898041C86ull, 0x1CE98041680ull) && !RkgPfsScanMatch(0x3F00010463800000ull, 0x10463000000ull),
        "[board] 高 16 位带标志的字按低 48 位命中；同一串记录里相邻的字不命中");
  // 一页 512 个字里放 20 个命中：返回总数 20，只记前 16 个下标
  memset(Page, 0, sizeof(Page));
  for (k = 0u; k < 20u; k++) {
    Page[k * 25u + 3u] = 0x1CE98024B00ull - 0x80u + k * 8u;
  }
  Page[500] = 0x1CE98024B00ull + 0x80u;                  // 右开边界：不算
  memset(Idx, 0xFF, sizeof(Idx));
  n = RkgPfsScanWords(Page, 512u, 0x1CE98024B00ull, Idx, RKG_PFS_SCAN_HITS_MAX);
  Check(n == 20u && Idx[0] == 3u && Idx[1] == 28u && Idx[15] == 15u * 25u + 3u, "一页 20 处命中：总数 20，记下前 16 个下标");
  n = RkgPfsScanWords(Page, 512u, 0x10463000000ull, Idx, RKG_PFS_SCAN_HITS_MAX);
  Check(n == 0u, "同一页对另一个出错地址没有命中");
}

// 哨兵值。块大小 2 MiB 是开发板上 PanVK 建堆的取值（内核日志 heap … created: 2 x 2048 KiB）；块序号与池号是设想值。
static void
TestPfsPoison (void)
{
  static const uint64_t   Board[9] = { 0x10463000000ull, 0x1CE98024B00ull, 0x1CE9803CF80ull, 0x10461400000ull, 0x10464000000ull,
                                       0x1CE98041780ull, 0x1CE98041680ull, 0xF298038C00ull,  0x10460400000ull };
  static volatile uint64_t Chunk[0x200000 / 8];
  uint32_t                 Id = 99u;
  uint32_t                 Off = 99u;
  uint32_t                 k;
  int                      Ok = 1;

  Section("KMD-MEM-KBUF heap chunk sentinel");
  Check(RkgPfsHeapPoison(1u, 0x40u) == 0x00007D0001000040ull && RkgPfsHeapPoison(3u, 0x1FFFF8u) == 0x00007D00031FFFF8ull &&
        RkgPfsHeapPoison(0x12345u, 0x7FFFF8u) == 0x00007D23457FFFF8ull, "公式：0x7d00_00000000 + (块序号 << 24) + 偏移，序号取低 16 位");
  for (k = 0u; k < 0x200000u / 8u; k++) {
    Chunk[k] = 0x5A5A5A5A5A5A5A5Aull;                    // 页的"前世内容"
  }
  RkgPfsHeapPoisonFill(Chunk, 0x200000u / 8u, 3u);
  for (k = 0u; k < RKG_PFS_HEAP_HDR_WORDS; k++) {
    if (Chunk[k] != 0u) {
      Ok = 0;
    }
  }
  Check(Ok, "KboInit 2：块头 64 字节（8 个字）为 0");
  for (k = RKG_PFS_HEAP_HDR_WORDS; k < 0x200000u / 8u; k++) {
    if (Chunk[k] != (0x00007D0003000000ull | (uint64_t)k * 8u)) {
      Ok = 0;
    }
  }
  Check(Ok && Chunk[8] == 0x00007D0003000040ull && Chunk[0x200000u / 8u - 1u] == 0x00007D00031FFFF8ull,
        "KboInit 2：2 MiB 的块其余每个字等于哨兵公式（第 8 个字 …040，末字 …1ffff8）");
  Check(JS_HEAP_CHUNK_HDR_SIZE == RKG_PFS_HEAP_HDR_WORDS * 8u, "块头长度与 jobseq.h 的 JS_HEAP_CHUNK_HDR_SIZE 相同");
  // 解码：出错地址 = 哨兵 + 被访问字段的偏移
  Check(RkgPfsPoisonDecode(0x00007D0003000040ull, &Id, &Off) == RKG_PFS_POISON_HEAP && Id == 3u && Off == 0x40u,
        "堆块哨兵解码：块序号 3、偏移 0x40");
  Check(RkgPfsPoisonDecode(0x00007D00031FFFF8ull + 0x10u, &Id, &Off) == RKG_PFS_POISON_HEAP && Id == 3u && Off == 0x200008u,
        "哨兵 + 0x10：仍判为堆块哨兵，偏移相应偏大");
  // PanVK 池的哨兵（mesa 一侧写）：0x7e00_00000000 + (池号 << 28) + 偏移
  Check(RkgPfsPoisonDecode(0x00007E0000000000ull | (0xA7ull << 28) | 0xFFC0ull, &Id, &Off) == RKG_PFS_POISON_POOL && Id == 0xA7u &&
        Off == 0xFFC0u, "池哨兵解码：池号 0xa7、偏移 0xffc0");
  Ok = 1;
  for (k = 0u; k < 9u; k++) {
    if (RkgPfsPoisonDecode(Board[k], &Id, &Off) != RKG_PFS_POISON_NONE || Id != 0u || Off != 0u) {
      Ok = 0;
    }
  }
  Check(Ok && RkgPfsPoisonDecode(0u, &Id, &Off) == RKG_PFS_POISON_NONE && RkgPfsPoisonDecode(0x1FFFDA000ull, &Id, &Off) == RKG_PFS_POISON_NONE,
        "[board] 九个实测出错地址、0 与同步对象页 0x1fffda000 都不是哨兵");
}

// 硬件队列号换主时同步对象槽的归零。同步对象的地址 0x202020（页 0x202000 的第 2 个槽，计算子队列）与旧队列的最后序号
// 41 是开发板实测；"拆掉再建同号队列"的槽内容按同样规则处理，其余内容是设想值。
static void
TestSyncobjReuse (void)
{
  volatile CSF_U64 Page[8u * JS_SYNCOBJ_STRIDE / sizeof(CSF_U64)];
  uint32_t         k;

  Section("KMD-SCH-HWQ syncobj slot reuse");
  for (k = 0u; k < 8u; k++) {                            // 八个槽：seqno = 100 + 槽号，status 0
    Page[k * 2u] = 100u + k;
    Page[k * 2u + 1u] = 0u;
  }
  // 槽 2 的旧队列：完成 3 个作业（每个作业末尾的 SYNC_ADD64 加 1），随后被拆掉
  Page[4] = 0u;
  Page[4] += 1u;
  Page[4] += 1u;
  Page[4] += 1u;
  Check(JsJobDone(Page[4], 3u) && !JsJobDone(Page[4], 4u), "旧队列：同步对象 3，作业 3 已完成、作业 4 未完成");
  // 同号的新队列：软件序号从 1 起。不归零时第 1 个作业一入环就被判为完成
  Check(JsJobDone(Page[4], 1u) == 1, "不归零（改动之前）：槽里留着 3，新队列的作业 1 入环即被判为完成");
  JsSyncobjSlotReset(Page, 2u);
  Check(Page[4] == 0u && Page[5] == 0u, "归零：槽 2 的 seqno 与 status 都是 0");
  Check(!JsJobDone(Page[4], 1u), "归零之后：新队列的作业 1 入环时没有被判为完成");
  Page[4] += 1u;                                         // GPU 执行完作业 1
  Check(JsJobDone(Page[4], 1u) && !JsJobDone(Page[4], 2u), "GPU 执行完作业 1：作业 1 完成，作业 2 未完成");
  Check(Page[2] == 101u && Page[3] == 0u && Page[6] == 103u && Page[7] == 0u && Page[0] == 100u && Page[14] == 107u,
        "相邻的槽 1、3 与首尾两个槽不变");
  // [board] 旧队列终止时的现场：组终止后处理把槽写成最后序号 41、status ~0
  Page[4] = 41u;
  Page[5] = 0xFFFFFFFFull;
  Check(JsJobDone(Page[4], 1u) == 1, "[board] 槽 0x202020 留着旧队列的序号 41：不归零时新作业 1 被判为完成");
  JsSyncobjSlotReset(Page, 2u);
  Check(Page[4] == 0u && Page[5] == 0u && !JsJobDone(Page[4], 1u), "[board] 归零之后 seqno 0、status 0，作业 1 未完成");
  Check(JS_SYNCOBJ_STRIDE == 16u && 0x202020ull - 0x202000ull == 2u * JS_SYNCOBJ_STRIDE, "[board] 0x202020 是页内第 2 个槽");
}

// 提交的命令流地址只占 MOV48 的 48 位立即数（JsStreamRangeOk、JsPrepare 的掩码）。流 0x1E4080000 + 544、同步对象
// 0x202020 与 CSIF 96/4/8 是开发板实测（与上面"64 KiB 环第二页"一组取的是同一笔作业）；高 16 位不为 0 的地址与
// 贴着 2^48 的地址是设想值，开发板上的用户态驱动没有发过。
static void
TestStreamRange (void)
{
  JS_PARAMS P;
  CSF_U64   Good[JS_INSTRS_PER_JOB];
  CSF_U64   Bad[JS_INSTRS_PER_JOB];
  CSF_U32   i;
  int       Same = 1;

  Section("KMD-SCH-RING-JSEQ stream address range");
  memset(&P, 0, sizeof(P));
  Check(JsStreamRangeOk(0x1E4080000ull, 544ull) == 1, "[board] 流 0x1E4080000 + 544：在 48 位地址空间内");
  Check(JsStreamRangeOk(0ull, 0ull) == 1, "空流（地址 0、长度 0）：通过，空流另由 F_EMPTY_SYNC 一条核");
  Check(JsStreamRangeOk(0xFFFFFFFFFFC0ull, 0x40ull) == 1, "末尾恰好到 2^48：通过");
  Check(JsStreamRangeOk(0xFFFFFFFFFFC0ull, 0x48ull) == 0, "末尾越过 2^48：拒绝");
  Check(JsStreamRangeOk(0x1000000000000ull, 8ull) == 0, "地址第 48 位为 1（落在寄存器号上）：拒绝");
  Check(JsStreamRangeOk(0x15000001E4080000ull, 544ull) == 0, "地址最高字节 0x15（STORE_MULTIPLE 的操作码）：拒绝");
  Check(JsStreamRangeOk(0xFFFFFFFFFFFFFFC0ull, 0x80ull) == 0, "地址加长度回绕 64 位：拒绝");
  // JsPrepare 的防线：即使这样的地址到了写环处，高 16 位也不进指令
  Check(JsParamsFromCsif(&P, 96u, 4u, 8u) == JS_OK && P.AddrReg == 92u && P.ValReg == 94u && P.WaitAllMask == 0xFFu,
        "[board] CSIF 96/4/8：地址寄存器 92、值寄存器 94、等待掩码 0xFF");
  P.SyncAddr = 0x202020ull;
  P.CsStart = 0x1E4080000ull;
  P.CsSize = 544ull;
  P.LatestFlush = 0u;
  (void)JsPrepare(&P, Good);
  P.SyncAddr = 0x3300000000202020ull;
  P.CsStart = 0x15000001E4080000ull;
  P.CsSize = 0x700000000ull + 544ull;
  (void)JsPrepare(&P, Bad);
  for (i = 0; i < JS_INSTRS_PER_JOB; i++) {
    Same = Same && (Good[i] == Bad[i]);
  }
  Check(Same, "CsStart、SyncAddr 高 16 位与 CsSize 高 32 位不为 0：16 条指令与干净入参逐条相同");
  Check((Good[2] >> 56) == JS_OP_MOV48 && ((Good[2] >> 48) & 0xFFu) == 92u && (Good[2] & JS_VA_MASK) == 0x1E4080000ull,
        "[board] 第 3 条是 MOV48 r92, 0x1E4080000（操作码与寄存器号没有被地址改动）");
}

// 调度线程一轮的停顿判定（hwq.h 的 RkgSchedStallPlan）：超过 RKG_SCHED_STALL_MS 的一轮写一行，含起床原因与卡住的步骤。
// 输入取开发板实测那一轮的换算值：OpenCL Math 组写穿落盘时调度线程停了约 3.3 s，12 s 一次的看门狗 ping 晚 1.7 s、
// 抢占请求晚 1.2 s 才处理，系统随后按超时复位引擎、终止该组。其余时长与回路都是设想值。
static void
TestSchedStall (void)
{
  const uint64_t       S = 10000000ull;              // 1 s（100 ns 单位）
  RKG_SCHED_STALL_IN   In;
  RKG_SCHED_STALL_PLAN P;

  Section("KMD-SCH-SLOT sched thread stall timing");

  memset(&In, 0, sizeof(In));
  In.LimitTicks = (uint64_t)RKG_SCHED_STALL_MS * 10000u;
  In.LogPeriodTicks = (uint64_t)RKG_SCHED_STALL_LOG_MS * 10000u;
  In.WakeDue = 1000ull * S;
  In.WokeAt = In.WakeDue;                            // 按时醒来：迟到为 0

  // 1. [board] 写穿落盘的那一轮：3.3 s 从醒来到轮末落盘返回。
  In.Now = In.WokeAt + 33ull * S / 10ull;
  Check(RkgSchedStallPlan(&In, &P) == 1u && P.Slow == 1u && P.Log == 1u && P.ElapsedTicks == 33000000ull && P.LateTicks == 0ull,
        "[board] a round of 3.3 s (the write-through persist): one line, the wake itself was on time (late %llu us)",
        P.LateTicks / 10u);

  // 2. 上限之下不写、不计数；恰好到上限算慢轮。
  In.Now = In.WokeAt + 4000000ull;
  Check(RkgSchedStallPlan(&In, &P) == 0u && P.Slow == 0u && P.Log == 0u && P.ElapsedTicks == 4000000ull,
        "400 ms into the round: below the %u ms limit, no line, not counted", RKG_SCHED_STALL_MS);
  In.Now = In.WokeAt + In.LimitTicks;
  Check(RkgSchedStallPlan(&In, &P) == 1u && P.Slow == 1u && P.Log == 1u,
        "exactly at the %u ms limit: a slow round, one line", RKG_SCHED_STALL_MS);

  // 3. 限速：同量级的慢轮 1 s 后只计数不写行，10 s 后再写；更长的一轮（新纪录）不受限速。
  In.Now = In.WokeAt + 33ull * S / 10ull;
  In.RecordTicks = 33000000ull;
  In.LastLogAt = In.Now - S;
  Check(RkgSchedStallPlan(&In, &P) == 0u && P.Slow == 1u && P.Log == 0u,
        "the same 3.3 s one second later: counted as slow, no second line");
  In.LastLogAt = In.Now - 10ull * S;
  Check(RkgSchedStallPlan(&In, &P) == 1u && P.Log == 1u,
        "ten seconds later at the same size: one line (%u ms rate limit)", RKG_SCHED_STALL_LOG_MS);
  In.LastLogAt = In.Now - S;
  In.Now = In.WokeAt + 40ull * S / 10ull;            // 4 s：比写过的最长一轮更久
  Check(RkgSchedStallPlan(&In, &P) == 1u && P.Log == 1u && P.ElapsedTicks == 40000000ull,
        "a longer round (4 s) one second later: still one line (new record, not held by the rate limit)");

  // 4. [board] 醒来迟了 1.7 s、这一轮本身只有 100 ms：迟到的差值进 LateTicks，这一轮不算慢轮。
  In.RecordTicks = 0ull;
  In.LastLogAt = 0ull;
  In.WokeAt = In.WakeDue + 17000000ull;
  In.Now = In.WokeAt + 1000000ull;
  Check(RkgSchedStallPlan(&In, &P) == 0u && P.Slow == 0u && P.LateTicks == 17000000ull && P.ElapsedTicks == 1000000ull,
        "[board] the wake 1.7 s late with a 100 ms round: the delay is in late (%llu us), the round is not slow",
        P.LateTicks / 10u);

  // 5. 时钟读数早于醒来、没有输入、没有输出：都不写行，输出结构清零。
  In.Now = In.WokeAt - 1ull;
  Check(RkgSchedStallPlan(&In, &P) == 0u && P.Slow == 0u && P.ElapsedTicks == 0ull,
        "a clock reading before the wake: nothing");
  memset(&P, 0xFF, sizeof(P));
  Check(RkgSchedStallPlan(NULL, &P) == 0u && P.Slow == 0u && P.Log == 0u && P.ElapsedTicks == 0ull && P.LateTicks == 0ull,
        "no input: nothing, with a cleared plan");
  Check(RkgSchedStallPlan(&In, NULL) == 0u, "no output: the judgement still runs");
}

// CSG 请求等不到确认那一刻的现场判读（driver/engreset_calc.c 的 RkgErCsgAckVerdict）。三种情形取自开发板
// 的读数：同槽的请求 0.8 ms 前全部应答、0.4 ms 后 TERMINATE 等满 100 ms 不应答。而"那一刻的 req/ack 停在哪一位"
// 以前没有读数，所以"没送到"与"送到了固件不认"分不开。
// 门铃的判据（已按板上读数修正）：门铃是翻位信号，响门铃把 req 写成与 ack 相反、固件取走一次才把 ack 抄成同一个值
// （group.c 的 RkgRingCsgDoorbells 里调的 CsfToggleReqs、csffw.c 的 CsfToggleReqs；参考 panthor_fw.h 的事件位定义
// 写 req 位 = !ack 位、panthor_fw.c 的 panthor_fw_csg_wait_acks 以 (ack & mask) == req 算应答）。因此 req 位 == ack 位 = 固件已经取走，req 位 != ack 位 = 还在等固件取。
// 后三组输入是三次上板超时行的原文（slot / req / ack / 门铃）：ENC 组 12873 在 CSG 7、DEC 组 4348 在 CSG 6、
// DEC 组 4832 在 CSG 3；三例的门铃 req 与 ack 逐字相同，判读都是"门铃已取走而状态域没变"。
static void
TestErCsgAckVerdict (void)
{
  RKG_ER_CSG_ACK_INPUT In;
  uint32_t             V[6];
  int                  i, j;

  Section("KMD-RCV-ENG csg ack verdict");

  memset(&In, 0, sizeof(In));
  In.Slot = 5;                                       // 开发板实测：组 15360 在 CSG 5
  In.WantState = 0u;                                 // TERMINATE = 0
  In.HwOn = 1u;
  In.IfaceReady = 1u;
  In.WaitedUs = 100772u;                             // 开发板实测：38918.875862 → 38918.976636

  // 1. 已应答：状态域就是 TERMINATE（0）。同槽的其它位不妨碍判定。
  In.Req = 0x00000000u;
  In.Ack = 0x00000000u;
  In.DoorbellReq = 1u << 5;
  In.DoorbellAck = 0u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_REQ_ACKED, "已应答：ack 的状态域已是 TERMINATE（req %08x ack %08x）",
        In.Req, In.Ack);

  // 2. 门铃没被取走：状态域还停在 START，全局 doorbell_req 的第 5 位与 ack **不同**（翻位信号还没被固件取走）。
  In.Ack = 0x00000001u;                              // START
  In.DoorbellReq = 0x00000020u;
  In.DoorbellAck = 0x00000000u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_DOORBELL_NOT_TAKEN,
        "门铃没被取走：doorbell_req 第 5 位 %08x 与 ack 第 5 位 %08x 不同（翻位还在等固件取），状态域仍是 START",
        In.DoorbellReq, In.DoorbellAck);

  // 3. 门铃取走了而状态域没变：req 位与 ack 位相同（固件把 ack 抄回了同一个值），ack 的状态域还是 START。
  In.DoorbellAck = 0x00000020u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_STATE_UNCHANGED,
        "门铃取走了而状态域没变：doorbell req %08x ack %08x 逐位相同，CSG ack 仍 %u", In.DoorbellReq, In.DoorbellAck,
        In.Ack & 7u);

  // 4. 事件位没取走：槽上还有固件置的 SYNC_UPDATE / IDLE / 进度计时事件没应答时，先收走再发，不判引擎死。
  In.Req = 0x10000000u;                              // SYNC_UPDATE
  In.Ack = 0x00000001u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_EVENTS_UNACKED,
        "事件没取走：req %08x ack %08x，未应答事件 %08x", In.Req, In.Ack, (In.Req ^ In.Ack) & RKG_ER_CSG_EVT_MASK);
  In.Req = 0x90000000u;                              // SYNC_UPDATE | PROGRESS_TIMER_EVENT
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_EVENTS_UNACKED, "两个事件位都在（req %08x）：同一判定", In.Req);
  // 事件位收走（req 与 ack 的这些位相同）之后回到上一类判定。
  In.Req = 0x00000000u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_STATE_UNCHANGED, "事件位收走、门铃已取走：回到门铃取走而状态域没变");

  // 5. 引擎不在：门铃写不下去（HwOn / iface ready），或引擎已判死——请求没有去处，不是固件不认这个转换。
  In.HwOn = 0u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_ENGINE_DOWN, "HwOn 0：引擎不在");
  In.HwOn = 1u;
  In.IfaceReady = 0u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_ENGINE_DOWN, "iface ready 0：引擎不在");
  In.IfaceReady = 1u;
  In.Faulted = 1u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_ENGINE_DOWN, "引擎已判死：引擎不在");
  // 已应答优先于引擎不在：状态域已经是 TERMINATE 时按已确认收，不重复判死。
  In.Ack = 0x00000000u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_REQ_ACKED, "状态域已是 TERMINATE 且引擎已判死：仍按已应答收");
  In.Faulted = 0u;

  // 6. 开发板上三次超时行的原文（现场签名）：状态域 req = TERMINATE(0)、ack = SUSPEND(2)，status_state = 1，
  //    门铃 req 与 ack 逐字相同（固件已取走），未应答事件 0。三例判读都应是"门铃取走而状态域没变"。
  In.Slot = 7;                                       // ENC 组 12873
  In.Req = 0x10000030u;
  In.Ack = 0x10000032u;
  In.DoorbellReq = 0x0000005du;
  In.DoorbellAck = 0x0000005du;
  In.SlotDoorbellReq = 0x0000003fu;
  In.SlotDoorbellAck = 0x0000003fu;
  In.StatusState = 0x00000001u;                      // IS_IDLE
  In.WaitedUs = 124225u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_STATE_UNCHANGED,
        "[board] ENC 组 12873 CSG 7：req %08x ack %08x（状态域 %u/%u）、门铃 %08x 与 %08x 相同 → 门铃已取走、状态域没变",
        In.Req, In.Ack, In.Req & 7u, In.Ack & 7u, In.DoorbellReq, In.DoorbellAck);
  In.Slot = 6;                                       // DEC 组 4348
  In.Req = 0x10000010u;
  In.Ack = 0x10000012u;
  In.DoorbellReq = 0x0000003bu;
  In.DoorbellAck = 0x0000003bu;
  In.WaitedUs = 120893u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_STATE_UNCHANGED,
        "[board] DEC 组 4348 CSG 6：req %08x ack %08x、门铃 %08x → 同一判读", In.Req, In.Ack, In.DoorbellReq);
  In.Slot = 3;                                       // DEC 组 4832
  In.Req = 0x00000000u;
  In.Ack = 0x00000002u;
  In.DoorbellReq = 0x000000feu;
  In.DoorbellAck = 0x000000feu;
  In.WaitedUs = 121624u;
  Check(RkgErCsgAckVerdict(&In) == RKG_ER_CSG_STATE_UNCHANGED,
        "[board] DEC 组 4832 CSG 3：req %08x ack %08x、门铃 %08x → 同一判读", In.Req, In.Ack, In.DoorbellReq);

  // 7. 重发一次的条件：三类"请求没被固件处理"的现场值得再发一次（收走事件位、重翻门铃），
  //    已应答与引擎不在不值得。六个名字都非空且互不相同。
  V[0] = RKG_ER_CSG_REQ_ACKED;
  V[1] = RKG_ER_CSG_DOORBELL_NOT_TAKEN;
  V[2] = RKG_ER_CSG_STATE_UNCHANGED;
  V[3] = RKG_ER_CSG_EVENTS_UNACKED;
  V[4] = RKG_ER_CSG_ENGINE_DOWN;
  Check(RkgErCsgAckRetryable(V[0]) == 0 && RkgErCsgAckRetryable(V[4]) == 0 &&
        RkgErCsgAckRetryable(V[1]) == 1 && RkgErCsgAckRetryable(V[2]) == 1 && RkgErCsgAckRetryable(V[3]) == 1,
        "重发：门铃没被取走 / 门铃取走而状态域没变 / 事件没取走 三类；已应答与引擎不在不重发");
  V[5] = RKG_ER_CSG_ENGINE_DOWN + 1u;
  for (i = 0; i < 6; i++) {
    for (j = i + 1; j < 6; j++) {
      if (strcmp(RkgErCsgAckName(V[i]), RkgErCsgAckName(V[j])) == 0) {
        Check(0, "判定名重复：%u 与 %u 都写作 \"%s\"", V[i], V[j], RkgErCsgAckName(V[i]));
        return;
      }
    }
  }
  Check(1, "五个判定各有一个不同的日志名（含越界值的兜底名）");
}

// 发终止前把该槽状态域以外的请求位收干净的判定（driver/engreset_calc.c 的 RkgErCsgDrainPlan）。输入是开发板上三次
// 超时那一刻的 req/ack 原文，以及"该槽还留着没被取走的 ENDPOINT_CONFIG"的构造现场。
static void
TestErCsgDrainPlan (void)
{
  RKG_ER_CSG_DRAIN_INPUT In;
  RKG_ER_CSG_DRAIN_OUT   Out;

  Section("KMD-RCV-ENG csg drain plan");

  // 1. 上板现场的 req/ack（ENC 组 12873 CSG 7）：bit4 两边都是 1、bit5 两边都是 0，事件位 0 → 已经收干净。
  memset(&In, 0, sizeof(In));
  memset(&Out, 0xFF, sizeof(Out));
  In.Req = 0x10000030u;
  In.Ack = 0x10000032u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_DONE && Out.Pending == 0u && Out.EvtAck == 0u,
        "[board] req %08x ack %08x：状态域以外的位都与 ack 相等，不等固件（Pending %08x）", In.Req, In.Ack, Out.Pending);

  // 2. 还有固件置的事件位（SYNC_UPDATE = bit28）：把 ack 那段抄回 req 应答，不判死、不等待。
  In.Req = 0x10000030u;
  In.Ack = 0x00000032u;                              // bit28 只在 req 有 → 未应答事件
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_ACK_EVT && Out.EvtAck == 0x10000000u &&
        Out.Pending == 0x10000000u,
        "事件位没取走（req %08x ack %08x）：要应答 %08x，先收再发", In.Req, In.Ack, Out.EvtAck);
  In.Req = 0x90000030u;                              // SYNC_UPDATE | PROGRESS_TIMER_EVENT
  In.Ack = 0x00000032u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_ACK_EVT && Out.EvtAck == 0x90000000u,
        "两个事件位都在：一并应答 %08x", Out.EvtAck);

  // 3. 还留着没被固件取走的 ENDPOINT_CONFIG（bit4）：host 不能自己应答翻位请求，只能等（上板未应答 EP_CFG 的构造现场）。
  In.Req = 0x00000010u;
  In.Ack = 0x00000002u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_WAIT_UPDATE && Out.EvtAck == 0u && Out.Pending == 0x10u,
        "EP_CFG 还没被取走（req %08x ack %08x）：只能等固件取走", In.Req, In.Ack);
  In.Req = 0x00000030u;                              // EP_CFG + STATUS_UPDATE
  In.Ack = 0x00000002u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_WAIT_UPDATE && Out.Pending == 0x30u,
        "EP_CFG 与 STATUS_UPDATE 都没被取走：Pending %08x，仍只能等", Out.Pending);

  // 4. 到上限：EXPIRED，把还没收干净的位与还要应答的事件位一并交回调用者，不再让它等（不放大等待）。
  In.Expired = 1u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_EXPIRED && Out.Pending == 0x30u,
        "到期：EXPIRED（Pending %08x），带着没收干净的现场继续发终止", Out.Pending);
  In.Req = 0x10000030u;
  In.Ack = 0x00000032u;
  Check(RkgErCsgDrainPlan(&In, &Out) == RKG_ER_CSG_DRAIN_EXPIRED && Out.EvtAck == 0x10000000u,
        "到期且事件位还挂着：仍返回 EXPIRED（避免固件持续置位时循环不停），事件位一并交回 %08x", Out.EvtAck);
  In.Expired = 0u;
  // 5. 空输入不崩：按已收干净处理。
  Check(RkgErCsgDrainPlan(NULL, &Out) == RKG_ER_CSG_DRAIN_DONE, "无输入：按已收干净");
  Check(RkgErCsgDrainPlan(&In, NULL) == RKG_ER_CSG_DRAIN_DONE, "无输出：判定照样返回");
}

// 未应答位按名字枚举（driver/engreset_calc.c 的 RkgErCsgUnackedText）：上板要看的日志文字就是这一份，不能只写十六进制。
static void
TestErCsgUnackedText (void)
{
  char Buf[RKG_ER_CSG_BITS_TEXT_MAX];
  char Small[8];
  uint32_t Len;

  Section("KMD-RCV-ENG csg unacked bits text");

  Len = RkgErCsgUnackedText(0x10000030u, 0x10000030u, Buf, RKG_ER_CSG_BITS_TEXT_MAX);
  Check(Len == 4u && strcmp(Buf, "none") == 0, "req 与 ack 相同：写 none（\"%s\"）", Buf);

  (void)RkgErCsgUnackedText(0x00000000u, 0x00000002u, Buf, RKG_ER_CSG_BITS_TEXT_MAX);
  Check(strcmp(Buf, "STATE req=TERMINATE ack=SUSPEND") == 0, "[board] req %08x ack %08x → \"%s\"", 0u, 2u, Buf);

  (void)RkgErCsgUnackedText(0x10000030u, 0x00000012u, Buf, RKG_ER_CSG_BITS_TEXT_MAX);
  Check(strcmp(Buf, "STATE req=TERMINATE ack=SUSPEND STATUS_UPDATE(5) SYNC_UPDATE(28)") == 0,
        "状态域 + EP_CFG 相等 + 两个位不同 → \"%s\"", Buf);

  (void)RkgErCsgUnackedText(0x80000000u, 0x40000000u, Buf, RKG_ER_CSG_BITS_TEXT_MAX);
  Check(strcmp(Buf, "DOORBELL(30) PROGRESS_TIMER_EVENT(31)") == 0, "两个高位 → \"%s\"", Buf);

  (void)RkgErCsgUnackedText(0x00000008u, 0x00000000u, Buf, RKG_ER_CSG_BITS_TEXT_MAX);
  Check(strcmp(Buf, "OTHER") == 0, "不认识的位写 OTHER（十六进制在日志行里）：\"%s\"", Buf);

  // 缓冲区不够时不越界、结尾仍有 NUL（日志单行预算有限，截断是正常路径）。
  memset(Small, 'X', sizeof(Small));
  Len = RkgErCsgUnackedText(0x90000010u, 0x00000002u, Small, (uint32_t)sizeof(Small));
  Check(Len == (uint32_t)sizeof(Small) - 1u && Small[(uint32_t)sizeof(Small) - 1u] == '\0',
        "缓冲区 8 字节：写满 7 字节并留 NUL（\"%s\"）", Small);
  Check(RkgErCsgUnackedText(0x00000000u, 0x00000002u, NULL, 0u) == 0u, "无缓冲：返回 0，不写");
}

int
main (void)
{
  int i;

  TestSubmitCheck();
  TestFenceGpu();
  TestHangPlan();
  TestSuspAckPending();
  TestOomHold();
  TestOomDrop();
  TestOomDropPickSlot();
  TestSuspRounds();
  TestSuspStuckAfterMidResume();
  TestPreemptAnswer();
  TestPageFaultPlan();
  TestSuspendGate();
  TestDeferredSuspend();
  TestRingSpace();
  TestRingSecondPage();
  TestRingJobStart();
  TestRingPushUnchanged();
  TestOrderGate();
  TestFenceRegistry();
  TestGdiSeal();
  TestInjectAndSelfReset();
  TestSysStale();
  TestTdrLog();
  TestFenceState();
  TestJobTimeoutKill();
  TestJobTimeoutHwsProbe();
  TestKillReportPlan();
  TestResetWindow();
  TestResetWindowAbandon();
  TestResetWindowSysGated();
  TestResetSteps();
  TestResetInvalidate();
  TestResetHold();
  TestKillHold();
  TestPfsHistFind();
  TestPfsMov48Targets();
  TestPfsChains();
  TestPfsFragDiag();
  TestPfsPlistSnap();
  TestPfsTilerCtx();
  TestPfsPlistScan();
  TestPfsPlistSource();
  TestPfsFaultDecode();
  TestPfsScan();
  TestPfsPoison();
  TestSyncobjReuse();
  TestStreamRange();
  TestSchedStall();
  TestErCsgAckVerdict();
  TestErCsgDrainPlan();
  TestErCsgUnackedText();
  Section(NULL);
  printf("\n");
  for (i = 0; i < gSecCount; i++) {
    printf("%s\n", gSummary[i]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
  } else {
    printf("RESULT: PASS\n");
  }
  return gFail;
}

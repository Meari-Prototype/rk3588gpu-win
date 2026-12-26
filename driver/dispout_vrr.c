// dispout_vrr.c：可变刷新率的帧长引擎——每口的名义时序、读当前行、扫描期间唯一写 DSP_VTOTAL_VS_END 的一笔、
// 清空点与停设备时的计数行。
// 文档：DSP-SCAN-VRR、DSP-SCAN-PDUR、DSP-SCAN-PFN
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 每口的状态是 RKG_DISP 的 Vrr[]，下标是目标号：0 = 第一个 HDMI 口（VP2）、1 = 第二个 HDMI 口（VP1）、2 = DP 目标
// （VP0）。三份状态走同一套判据，只有寄存器号不同（RKG_DISP_VRR_TARGET_VP）。
//
// 本文件只做三件事：
//   * 读本口正在扫的那一行（dsp_vcnt，TRM 的 SYS_CTRL_STATUS<n> 的 [28:16]），照瑞芯微内核 vop2_read_vcnt 连读两次。
//   * 写 dsp_vtotal（DSP_VTOTAL_VS_END 的高 16 位）：写值带 sw_dsp_vtotal_imd 立即生效位，写之前核过"写入值不小于
//     当前行 + 保护行数"，避开 TRM 没有写的"新值小于当前行"。
//   * 记下每口的名义时序与最长帧，供翻页、帧开始与呈现时长的路径取用。
//
// 并发：扫描期间 DSP_VTOTAL_VS_END 只有 RkgDispVrrWriteVtotal 一个写点，调用方在中断同步里调它（帧开始中断，或与
// ISR 串行的翻页路径）。模式与名义时序由 PASSIVE 的提交模式经中断同步发布；时序写组提交之后到 RkgDispVrrNoteTiming
// 之间"过期"位为 1，引擎一笔都不写（写组刚换了时序，旧的 Vnom 与 VtotalMax 不能用）。
// 本文件里不写日志的三个入口：RkgDispVrrReadLine、RkgDispVrrWriteVtotal、RkgDispVrrStale（前两个可在中断同步里调）。
#include "dispout.h"

// 读当前行的连读次数：与瑞芯微内核 vop2_read_vcnt 相同，最坏 10 次。
#define RKG_DISP_VRR_VCNT_TRIES  10u

// 呈现时长的日志前缀。这一行只在呈现时长的翻页与查询两条路径里写，所以前缀定义在本文件，不放进 dispout.h 的表。
#define RKG_DISP_LOG_PDUR        "disp.pdur:"

// 模式变化的日志：入口、帧开始中断与提交模式只改模式（在中断同步里），模式变化行由 DPC 写（RkgDispVrrLogDrain）。
// 这里记每口上次写出的模式与最近一次变化的原因。同一个目标的写方都在中断同步里；DPC 读到新原因配旧模式只会让
// 日志晚一帧，诊断用，不影响硬件。
static volatile LONG RkgDispVrrModeWhy[RKG_DISP_VRR_TARGETS];
static volatile LONG RkgDispVrrModeLogged[RKG_DISP_VRR_TARGETS];

// 每口的链路能力（1 = 支持可变刷新率），由提交模式记下名义时序时写、翻页路径读。能力本身在 RKG_DISP 的目标里并由
// Disp->Lock 保护，这里只抄一份：翻页路径在中断同步里跑，不能取那个锁。变化只发生在提交模式时（那期间引擎不写），
// 读到上一次提交的结论最多影响一帧。
static volatile LONG RkgDispVrrCapable[RKG_DISP_VRR_TARGETS];

// 呈现时长的翻页结果行：每源每原因第一次与每次结果变化时置一个待写位，行由 DPC 的 RkgDispVrrLogDrain 写出
// （翻页路径在中断同步里，不写日志）。字段只在同一个源的中断同步里写，DPC 只取走待写位。
#define RKG_DISP_PDUR_UNSET      0x7FFFFFFFL   // "还没有写过结果"

typedef struct _RKG_DISP_PDUR_NOTE {
  volatile LONG Pending;                   // 1 = 有一行待写
  uint32_t      Duration;                  // 这一笔的呈现时长（100 ns，0 = 系统没有指定）
  uint32_t      Kind;                      // RKG_PDUR_*
  uint32_t      K;                         // 固定帧长选中的 k
  uint32_t      Vtotal;                    // 固定帧长的总行数（名义时是 Vnom）
  uint32_t      Reason;                    // RKG_PDUR_REASON_*
} RKG_DISP_PDUR_NOTE, *PRKG_DISP_PDUR_NOTE;

static RKG_DISP_PDUR_NOTE RkgDispPdurNote[RKG_DISP_SRC_COUNT];
static volatile LONG      RkgDispPdurSeen[RKG_DISP_SRC_COUNT];     // 位 = 这个源已写过的原因码
static volatile LONG      RkgDispPdurLastKind[RKG_DISP_SRC_COUNT]; // 上一次写出的结果（Kind、K、Vtotal 一起比）
static volatile LONG      RkgDispPdurLastK[RKG_DISP_SRC_COUNT];
static volatile LONG      RkgDispPdurLastV[RKG_DISP_SRC_COUNT];

// 记一行呈现时长的结果：不支持的原因每个源只写第一次，支持时结果变化才写（桌面每帧一笔，结果不变不写）。
// 中断同步里调用：只置位与填字段，不分配、不写日志。
static VOID
RkgDispVrrPdurNoteSet (_In_ ULONG Source, _In_ uint32_t Duration, _In_ uint32_t Kind, _In_ uint32_t K,
                       _In_ uint32_t Vtotal, _In_ uint32_t Reason)
{
  PRKG_DISP_PDUR_NOTE N;
  LONG                Bit;

  if (Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  if (Reason != RKG_PDUR_REASON_OK) {
    if (Reason >= RKG_PDUR_REASON_COUNT) {
      return;
    }
    Bit = 1L << Reason;
    if ((InterlockedOr(&RkgDispPdurSeen[Source], Bit) & Bit) != 0) {
      return;                                  // 这个原因已经写过一行
    }
  } else {
    if (RkgDispPdurLastKind[Source] == (LONG)Kind && RkgDispPdurLastK[Source] == (LONG)K &&
        RkgDispPdurLastV[Source] == (LONG)Vtotal) {
      return;                                  // 结果没变
    }
    RkgDispPdurLastKind[Source] = (LONG)Kind;
    RkgDispPdurLastK[Source] = (LONG)K;
    RkgDispPdurLastV[Source] = (LONG)Vtotal;
  }
  N = &RkgDispPdurNote[Source];
  N->Duration = Duration;
  N->Kind = Kind;
  N->K = K;
  N->Vtotal = Vtotal;
  N->Reason = Reason;
  InterlockedExchange(&N->Pending, 1);
}

// 本目标所属的源：提交 VidPn 时每个源记下自己接的目标位图，一个目标只由一个源提供画面，取掩码里有这一位的源。
// 中断同步里读一个对齐的 ULONG，不取锁；读不到（源记录正在改）时返回 RKG_DISP_SRC_COUNT。
static ULONG
RkgDispVrrSourceOf (_In_ PRKG_DISP Disp, _In_ ULONG Target)
{
  ULONG Source;

  for (Source = 0u; Source < RKG_DISP_SRC_COUNT; Source++) {
    if ((Disp->Src[Source].TargetMask & RKG_DISP_PORT_BIT(Target)) != 0u) {
      return Source;
    }
  }
  return RKG_DISP_SRC_COUNT;
}

// 这一笔的呈现时长能不能按本口用：本源的每个目标都支持可变刷新率、复制时各目标的时序相同（RkgVrrCalcPdurSource）。
// 填的是本源的位图与各目标的引擎状态，Reason 写不支持的原因码。中断同步里调用，只读记录、不取锁。
static uint32_t
RkgDispVrrDurationOk (_In_ PRKG_DISP Disp, _In_ ULONG Source, _Out_ uint32_t *Reason)
{
  RKG_PDUR_SRC_IN In;
  RKG_PDUR_SRC    Src;
  ULONG           Target;

  *Reason = RKG_PDUR_REASON_NO_TIMING;
  if (Source >= RKG_DISP_SRC_COUNT) {
    return 0u;
  }
  RtlZeroMemory(&In, sizeof(In));
  In.Targets = (uint32_t)Disp->Src[Source].TargetMask & RKG_DISP_TGT_MASK_ALL;
  for (Target = 0u; Target < RKG_DISP_VRR_TARGETS; Target++) {
    if ((In.Targets & RKG_DISP_PORT_BIT(Target)) == 0u) {
      continue;
    }
    In.Target[Target].Capable = (RkgDispVrrCapable[Target] != 0) ? 1u : 0u;
    In.Target[Target].Stale = (uint32_t)Disp->Vrr[Target].Stale;
    In.Target[Target].PclkKhz = (uint32_t)Disp->Vrr[Target].PclkKhz;
    In.Target[Target].Htotal = (uint32_t)Disp->Vrr[Target].Htotal;
    In.Target[Target].Vnom = (uint32_t)Disp->Vrr[Target].Vnom;
    In.Target[Target].VtotalMax = (uint32_t)Disp->Vrr[Target].VtotalMax;
  }
  if (RkgVrrCalcPdurSource(&In, &Src) == 0u) {
    *Reason = Src.Reason;
    return 0u;
  }
  return 1u;
}

// 记下一次模式变化的原因：先写原因再写模式，读侧看到新模式时原因已经就位。
static VOID
RkgDispVrrModeWhySet (_In_ ULONG Target, _In_ ULONG Why)
{
  RkgDispVrrModeWhy[Target] = (LONG)Why;
  KeMemoryBarrier();
}

// 写入值里的两组常量与寄存器头同值：写错一位会落到别的场同步结束行上。
C_ASSERT(RKG_VRR_VTOTAL_SHIFT == RKG_DISP_VOP2_VP_VTOTAL_SHIFT);
C_ASSERT(RKG_VRR_VTOTAL_IMD == RKG_DISP_VOP2_VP_VTOTAL_IMD);
C_ASSERT(RKG_VRR_VS_END_MASK == RKG_DISP_VOP2_VP_VS_END_MASK);
// 呈现时长的源判定按目标号索引，与引擎的端口数同源：改一处另一处编不过。
C_ASSERT(RKG_PDUR_TARGETS == RKG_DISP_VRR_TARGETS);

// 本口正在扫的那一行：dsp_vcnt 在 SYS_CTRL_STATUS<VP> 的 [28:16]。只读寄存器，任意 IRQL。
static ULONG
RkgDispVrrVcnt (_In_ PRKG_DISP Disp, _In_ ULONG Target)
{
  ULONG Vp = RKG_DISP_VRR_TARGET_VP(Target);

  return (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_CTRL_STATUS(Vp)) >> RKG_DISP_VOP2_VCNT_SHIFT) &
         RKG_DISP_VOP2_VCNT_MASK;
}

// 清空点的原因名（日志行用）。
static const char *
RkgDispVrrResetName (ULONG Reason)
{
  switch (Reason) {
  case RKG_DISP_VRR_RESET_TDR:
    return "timeout recovery";
  case RKG_DISP_VRR_RESET_HANDBACK:
    return "stop handback";
  case RKG_DISP_VRR_RESET_DESTROY:
    return "device stop";
  default:
    return "unknown";
  }
}

// 名义时序的结论名（日志行用）。
static const char *
RkgDispVrrNoteName (ULONG Reason)
{
  switch (Reason) {
  case RKG_VRR_NOTE_OK:
    return "link range";
  case RKG_VRR_NOTE_NOT_CAPABLE:
    return "the link is not variable refresh capable";
  case RKG_VRR_NOTE_ABOVE_RANGE:
    return "the mode is above the link range, variable refresh is off for this timing";
  default:
    return "nominal timing unavailable";
  }
}

// ---- 读当前行 ---------------------------------------------------------------------------------------------------------
// 照 vop2_read_vcnt：连读两次，两次的差按 13 位回绕不大于 1 才认后一次，最多 10 次；都不成立时取最后一次并计入
// "vcnt retries"。单次读之间只隔一笔寄存器读的时间（约百纳秒级），落在同一行或下一行才成立。
_Use_decl_annotations_
uint32_t
RkgDispVrrReadLine (_Inout_ PRKG_DISP Disp, _In_ uint32_t Target, _Out_opt_ uint32_t *Line)
{
  PRKG_DISP_VRR_PORT P;
  uint32_t           A;
  uint32_t           B;
  uint32_t           Ok = 0u;
  uint32_t           Try;

  if (Line != NULL) {
    *Line = 0u;
  }
  if (Disp == NULL || Disp->Vop2 == NULL || Target >= RKG_DISP_VRR_TARGETS) {
    return 0u;
  }
  P = &Disp->Vrr[Target];
  A = (uint32_t)RkgDispVrrVcnt(Disp, Target);
  for (Try = 0u; Try < RKG_DISP_VRR_VCNT_TRIES; Try++) {
    B = (uint32_t)RkgDispVrrVcnt(Disp, Target);
    A = RkgVrrCalcVcntPick(A, B, &Ok);
    if (Ok != 0u) {
      if (Line != NULL) {
        *Line = A;
      }
      return 1u;
    }
    P->CntVcntRetries++;
  }
  if (Line != NULL) {
    *Line = A;
  }
  return 0u;
}

// ---- 扫描期间唯一的一笔写 ---------------------------------------------------------------------------------------------
// 判定在纯函数 RkgVrrCalcWrite 里：过期、范围、当前行三种不写，其余写整字（总行数、立即生效位、场同步结束行）。
// 这是扫描期间 DSP_VTOTAL_VS_END 的唯一写点：模式设置的时序写组走 dispout_vop2.c 的写组，不经过这里。
_Use_decl_annotations_
BOOLEAN
RkgDispVrrWriteVtotal (_Inout_ PRKG_DISP Disp, _In_ uint32_t Target, _In_ uint32_t Vtotal)
{
  PRKG_DISP_VRR_PORT P;
  uint32_t           Line = 0u;
  uint32_t           Word = 0u;

  if (Disp == NULL || Disp->Vop2 == NULL || Target >= RKG_DISP_VRR_TARGETS) {
    return FALSE;
  }
  P = &Disp->Vrr[Target];
  if (P->Stale != 0u) {
    // 过期时不读当前行：这期间写组在使用这条寄存器，读出来的行也没有意义。
    P->CntStaleSkips++;
    return FALSE;
  }
  (VOID)RkgDispVrrReadLine(Disp, Target, &Line);
  if (RkgVrrCalcWrite(P->Stale, Line, P->Vnom, Vtotal, P->VsEnd, RKG_VRR_GUARD_LINES, &Word) != RKG_VRR_WRITE_VALUE) {
    P->CntNoWrite++;
    return FALSE;
  }
  RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_VP_VTOTAL_VS_END(RKG_DISP_VRR_TARGET_VP(Target)), Word);
  P->CurVtotal = Vtotal;
  return TRUE;
}

// ---- 一笔翻页之后 -----------------------------------------------------------------------------------------------------
// 入口与状态改动的分工：入口只判"本口能不能拉长"（最长帧大于名义帧长；两个 HDMI 口与没有名义时序的口都不成立，
// 走这一支时一笔寄存器都不访问），其余在中断同步里由下面的 Proc 做：读当前行、按 RkgVrrCalcFlip 改模式与"帧开始要写"
// 的值、按需要立刻写出这一帧的总行数。Proc 在 DIRQL 里只读记录、写寄存器与计数，不分配、不写日志。
typedef struct _RKG_DISP_VRR_FLIP_WORK {
  PRKG_DISP Disp;
  uint32_t  Target;
  uint32_t  Source;
  uint32_t  NoTear;
  uint32_t  Duration;
} RKG_DISP_VRR_FLIP_WORK, *PRKG_DISP_VRR_FLIP_WORK;

static BOOLEAN
RkgDispVrrFlipSync (_In_ PVOID Ctx)
{
  PRKG_DISP_VRR_FLIP_WORK W = (PRKG_DISP_VRR_FLIP_WORK)Ctx;
  PRKG_DISP_VRR_PORT      P = &W->Disp->Vrr[W->Target];
  RKG_VRR_FLIP_IN         In;
  RKG_VRR_FLIP_STATE      St;
  uint32_t                OrigDuration = W->Duration;
  uint32_t                Duration = W->Duration;
  uint32_t                DurReason = RKG_PDUR_REASON_OK;
  uint32_t                Ok;

  In.Extendable = (P->Vnom != 0u && P->VtotalMax > P->Vnom) ? 1u : 0u;
  In.Mode = (uint32_t)P->Mode;
  In.Vnom = (uint32_t)P->Vnom;
  In.VtotalMax = (uint32_t)P->VtotalMax;
  In.NoTear = W->NoTear;
  In.PclkKhz = (uint32_t)P->PclkKhz;
  In.Htotal = (uint32_t)P->Htotal;
  In.DurationOk = 0u;
  // 时长按 0 处理的有两种：系统发来 DURATION_MAX，以及本源有目标不支持可变刷新率、复制时各目标的时序不同。
  // 两种都写一次原因，这一笔按没有时长走（不撕裂位仍在时进可变模式，否则退出）。
  if (Duration == RKG_VRR_DURATION_MAX) {
    Duration = 0u;
    DurReason = RKG_PDUR_REASON_DURATION_MAX;
  } else if (Duration != 0u) {
    In.DurationOk = RkgDispVrrDurationOk(W->Disp, W->Source, &DurReason);
  }
  In.Duration = Duration;
  In.Line = 0u;
  // 读当前行：翻页的写刚完成，这一行之后还有多少消隐可以吃就是这一帧能缩到多短。
  (VOID)RkgDispVrrReadLine(W->Disp, W->Target, &In.Line);
  Ok = RkgVrrCalcFlip(&In, &St);
  // 呈现时长的结果行：带时长的翻页一律记一次（不能拉长的口与源判定不通过的情形也要留下原因），
  // 不带的只在能拉长的口上按结果变化记（桌面每帧一笔，结果不变不写）。
  if (OrigDuration != 0u && In.DurationOk == 0u) {
    RkgDispVrrPdurNoteSet(W->Source, OrigDuration, RKG_PDUR_UNSUPPORTED, 0u, 0u, DurReason);
  } else if (Ok != 0u) {
    if (St.Mode == RKG_VRR_MODE_FIXED) {
      RkgDispVrrPdurNoteSet(W->Source, OrigDuration, RKG_PDUR_FIXED, St.K, St.FsWrite, RKG_PDUR_REASON_OK);
    } else {
      RkgDispVrrPdurNoteSet(W->Source, OrigDuration, RKG_PDUR_NOMINAL, 0u, In.Vnom, RKG_PDUR_REASON_OK);
    }
  }
  if (Ok == 0u) {
    return TRUE;
  }
  P->Mode = St.Mode;
  if (St.Exit != 0u) {
    // 寄存器里可能还是拉长的值：模式已回名义，当前值记成未知，由帧开始那一笔把名义值写回。
    P->Stale = 1u;
    P->CurVtotal = 0u;
  }
  if (St.Arm != 0u) {
    P->FsWrite = St.FsWrite;
    P->FsWriteValid = 1u;
  }
  if (St.Changed != 0u) {
    RkgDispVrrModeWhySet(W->Target, St.Why);
  }
  KeMemoryBarrier();
  if (W->NoTear != 0u) {
    P->CntNoTear++;
  }
  if (St.Write == RKG_VRR_WRITE_VALUE) {
    // 写函数自己核"写入值不小于当前行 + 保护行数"：这里只按值记是哪一种。
    if (RkgDispVrrWriteVtotal(W->Disp, W->Target, St.Vtotal) != FALSE) {
      if (St.Vtotal == In.Vnom) {
        P->CntWroteNominal++;
      } else {
        P->CntWroteLineGuard++;
      }
    }
  } else if (W->NoTear != 0u) {
    P->CntNoWrite++;
  }
  return TRUE;
}

_Use_decl_annotations_
VOID
RkgDispVrrOnFlip (_Inout_ PRKG_DISP Disp, _In_ uint32_t Target, _In_ BOOLEAN NoTear, _In_ uint32_t Duration)
{
  PRKG_DISP_VRR_PORT      P;
  RKG_DISP_VRR_FLIP_WORK  W;

  if (Disp == NULL || Disp->Vop2 == NULL || Target >= RKG_DISP_VRR_TARGETS || Disp->GpuDisplay == 0) {
    return;
  }
  if (InterlockedCompareExchange(&Disp->Reset.ResetHold, 0, 0) != 0) {
    // 复位进行中两个口都在被重写，地址与总行数都不该动。
    return;
  }
  P = &Disp->Vrr[Target];
  if (P->Vnom == 0u || P->VtotalMax <= P->Vnom) {
    // 不能拉长的口：最长帧就是名义帧长，模式没有第二种，翻页不访问总行数，一笔寄存器都不写。
    // 带呈现时长的翻页在这里留下一次原因：本口的链路不支持可变刷新率，改帧长没有依据。
    if (Duration != 0u) {
      RkgDispVrrPdurNoteSet(RkgDispVrrSourceOf(Disp, Target), Duration, RKG_PDUR_UNSUPPORTED, 0u, 0u,
                            (Duration == RKG_VRR_DURATION_MAX) ? RKG_PDUR_REASON_DURATION_MAX
                                                               : RKG_PDUR_REASON_TARGET_NOT_CAPABLE);
    }
    return;
  }
  if (NoTear == FALSE && Duration == 0u && P->Mode == RKG_VRR_MODE_NOMINAL) {
    // 名义模式下不带不撕裂位、也没有呈现时长：模式不变，也没有要退出的东西。DP 口开着可变刷新率、桌面仍然翻页时
    // 走这一支，每帧不多做一次中断同步。
    return;
  }
  if ((RkgDispReadyMask(Disp) & RKG_DISP_PORT_BIT(Target)) == 0u) {
    // 这一笔没有写给这个口（没接管、没点亮或不在出帧）：它的总行数也没有跟着改。
    return;
  }
  if (Target < RKG_DISP_PORT_COUNT && Disp->Mon.PortPowerOff[Target] != 0) {
    // 显示器关停的口不写硬件：翻页那一侧对它的地址也只记不写，帧开始中断也不会来写回约定值。
    return;
  }
  W.Disp = Disp;
  W.Target = Target;
  W.Source = RkgDispVrrSourceOf(Disp, Target);
  W.NoTear = (NoTear != FALSE) ? 1u : 0u;
  W.Duration = Duration;
  RkgDispMpoRecSync(Disp, RkgDispVrrFlipSync, &W);
}

// ---- 帧开始（场）中断 -------------------------------------------------------------------------------------------------
// 帧开始只写一笔总行数。固定模式每帧写同一条可达帧长（"帧开始要写"的值常驻，取走不清）；其余情形先取"帧开始要写"
// 的那一笔（退出的名义值与进入的最长帧都记在这一笔里），没有待写值时可变模式每帧推一次最长帧。待写的那一笔写的
// 就是本口最后一次记下的名义值，所以取走之前清"过期"位；写不进去时留着下一帧再写，避免拉长的总行数留在寄存器里。
_Use_decl_annotations_
VOID
RkgDispVrrOnFrameStart (_Inout_ PRKG_DISP Disp, _In_ uint32_t Target)
{
  PRKG_DISP_VRR_PORT P;
  ULONG               Vtotal;
  BOOLEAN             Written = FALSE;

  if (Disp == NULL || Disp->Vop2 == NULL || Target >= RKG_DISP_VRR_TARGETS) {
    return;
  }
  P = &Disp->Vrr[Target];
  if (P->Mode == RKG_VRR_MODE_FIXED && P->FsWriteValid != 0u && P->Vnom != 0u) {
    // 固定模式：每帧帧开始都把这条可达帧长写一遍（上一帧里可能被别的路径改过），写成功才计一次。
    P->Stale = 0u;
    if (RkgDispVrrWriteVtotal(Disp, Target, P->FsWrite) != FALSE) {
      P->CntFixed++;
      Written = TRUE;
    }
  } else if (P->FsWriteValid != 0u && P->Vnom != 0u) {
    Vtotal = P->FsWrite;
    P->Stale = 0u;
    if (RkgDispVrrWriteVtotal(Disp, Target, Vtotal) != FALSE) {
      P->FsWriteValid = 0u;
      P->FsWrite = 0u;
      Written = TRUE;
    }
  }
  if (Written == FALSE && P->Mode == RKG_VRR_MODE_VARIABLE && P->Stale == 0u && P->VtotalMax > P->Vnom) {
    // 可变模式的每一帧从最长帧开始等翻页：没有翻页时画面按链路的最低频率刷新。
    (VOID)RkgDispVrrWriteVtotal(Disp, Target, P->VtotalMax);
  }
}

// ---- 模式变化的日志 ---------------------------------------------------------------------------------------------------
// 由 DPC 调（ISR 与翻页入口只改模式）。开关 Vrr 为 0 时模式不会离开名义值，这一支不写任何东西。
_Use_decl_annotations_
VOID
RkgDispVrrLogDrain (_Inout_ PRKG_DISP Disp)
{
  PRKG_DISP_VRR_PORT P;
  ULONG              Target;
  ULONG              Mode;

  if (Disp == NULL || Disp->GpuDisplay == 0) {
    return;
  }
  for (Target = 0u; Target < RKG_DISP_VRR_TARGETS; Target++) {
    P = &Disp->Vrr[Target];
    Mode = (ULONG)P->Mode;
    if (Mode == (ULONG)RkgDispVrrModeLogged[Target]) {
      continue;
    }
    RkgDispVrrModeLogged[Target] = (LONG)Mode;
    GpuLog('I', RKG_DISP_LOG_VRR " port %lu mode %s (vtotal %lu, nominal %lu, max %lu, reason %s)", Target,
           RkgVrrCalcModeName(Mode), P->CurVtotal, P->Vnom, P->VtotalMax,
           RkgVrrCalcWhyName((uint32_t)RkgDispVrrModeWhy[Target]));
  }
  // 呈现时长的结果行：翻页路径只置待写位与填字段，行在这里写（每源每原因第一次与每次结果变化）。
  for (Target = 0u; Target < RKG_DISP_SRC_COUNT; Target++) {
    PRKG_DISP_PDUR_NOTE N = &RkgDispPdurNote[Target];

    if (InterlockedExchange(&N->Pending, 0) == 0) {
      continue;
    }
    if (N->Reason != RKG_PDUR_REASON_OK) {
      GpuLog('I', RKG_DISP_LOG_PDUR " source %lu duration %lu -> unsupported: %s", Target, N->Duration,
             RkgVrrCalcPdurReasonName(N->Reason));
    } else if (N->Kind == RKG_PDUR_FIXED) {
      GpuLog('I', RKG_DISP_LOG_PDUR " source %lu duration %lu -> fixed k %lu vtotal %lu", Target, N->Duration, N->K,
             N->Vtotal);
    } else {
      GpuLog('I', RKG_DISP_LOG_PDUR " source %lu duration %lu -> nominal", Target, N->Duration);
    }
  }
}

// ---- 名义时序 ---------------------------------------------------------------------------------------------------------
// 经中断同步发布的一组值。Proc 在 DIRQL 里只填字段，不读别的记录、不写日志。
typedef struct _RKG_DISP_VRR_NOTE {
  PRKG_DISP Disp;
  uint32_t  Target;
  uint32_t  Vnom;
  uint32_t  VsEnd;
  uint32_t  VtotalMax;
  uint32_t  PclkKhz;
  uint32_t  Htotal;
  uint32_t  VactSt;
  uint32_t  VactEnd;
} RKG_DISP_VRR_NOTE, *PRKG_DISP_VRR_NOTE;

static BOOLEAN
RkgDispVrrNoteSync (_In_ PVOID Ctx)
{
  PRKG_DISP_VRR_NOTE N = (PRKG_DISP_VRR_NOTE)Ctx;
  PRKG_DISP_VRR_PORT P = &N->Disp->Vrr[N->Target];

  P->Vnom = N->Vnom;
  P->VsEnd = N->VsEnd;
  P->VtotalMax = N->VtotalMax;
  P->PclkKhz = N->PclkKhz;
  P->Htotal = N->Htotal;
  P->VactSt = N->VactSt;
  P->VactEnd = N->VactEnd;
  if (P->Mode != RKG_VRR_MODE_NOMINAL) {
    // 提交模式把本口拉回名义时序：原因记作提交 VidPn，模式行由 DPC 写。
    RkgDispVrrModeWhySet(N->Target, RKG_VRR_WHY_COMMIT);
  }
  P->Mode = RKG_VRR_MODE_NOMINAL;
  P->Stale = 0u;
  P->FsWriteValid = 0u;
  P->FsWrite = 0u;
  P->CurVtotal = N->Vnom;              // 时序写组刚把 dsp_vtotal 写成名义值
  return TRUE;
}

// 记下本口的名义时序。PASSIVE，不持 Disp->Lock：自己取锁读本目标的链路能力。
// 换模式失败、写组提交没确认时不会走到这里，"过期"位留着由下一次成功的提交模式清掉：这期间引擎不写，
// 方向是安全的。
_Use_decl_annotations_
VOID
RkgDispVrrNoteTiming (_Inout_ PRKG_DISP Disp, _In_ uint32_t Target, _In_ uint32_t PclkKhz, _In_ uint32_t Htotal,
                      _In_ uint32_t Vnom, _In_ uint32_t VsEnd, _In_ uint32_t VactSt, _In_ uint32_t VactEnd)
{
  PRKG_DISP_VRR_PORT   P;
  RKG_DISP_VRR_NOTE    N;
  RKG_VRR_CAPS         Caps;
  RKG_VRR_NOTE_STATE   State;
  ULONG                Valid;
  ULONG                OldVnom;
  ULONG                OldMax;
  ULONG                OldPclk;
  ULONG                OldHtotal;
  uint32_t             Reason;
  PCSTR                Why;

  if (Disp == NULL || Target >= RKG_DISP_VRR_TARGETS) {
    return;
  }
  P = &Disp->Vrr[Target];
  RkgLockAcquire(&Disp->Lock);
  Valid = Disp->Tgt[Target].VrrCapsValid;
  Caps = Disp->Tgt[Target].VrrCaps;
  RkgLockRelease(&Disp->Lock);

  Reason = RkgVrrCalcNote(PclkKhz, Htotal, Vnom, (Valid != 0u) ? Caps.Capable : 0u, Caps.MinMilliHz, Caps.MaxMilliHz,
                          &State);
  Why = RkgDispVrrNoteName(Reason);
  if (Reason == RKG_VRR_NOTE_BAD_TIMING) {
    // 提交成功却给不出可用的时序：把"过期"位留在 1（经中断同步写），写下第一次原因，下一次提交模式再记。
    RkgDispVrrStale(Disp, Target);
    if ((P->WarnSeen & 1u) == 0u) {
      P->WarnSeen |= 1u;
      GpuLog('W', RKG_DISP_LOG_VRR " port %lu: nominal timing unavailable (pclk %lu khz, htotal %lu, vtotal %lu, "
             "limit %lu lines): the engine keeps writing nothing until the next mode commit",
             (ULONG)Target, (ULONG)PclkKhz, (ULONG)Htotal, (ULONG)Vnom, RKG_VRR_VTOTAL_LIMIT);
    }
    return;
  }
  OldVnom = P->Vnom;
  OldMax = P->VtotalMax;
  OldPclk = P->PclkKhz;
  OldHtotal = P->Htotal;

  N.Disp = Disp;
  N.Target = Target;
  N.Vnom = State.Vnom;
  N.VsEnd = VsEnd & RKG_DISP_VOP2_VP_VS_END_MASK;
  N.PclkKhz = PclkKhz;
  N.Htotal = Htotal;
  N.VactSt = VactSt;
  N.VactEnd = VactEnd;
  N.VtotalMax = State.VtotalMax;
  RkgDispMpoRecSync(Disp, RkgDispVrrNoteSync, &N);
  // 翻页路径在中断同步里判呈现时长，不能取 Disp->Lock：链路能力在这里抄一份给引擎。
  RkgDispVrrCapable[Target] = (Reason == RKG_VRR_NOTE_OK) ? 1 : 0;

  // 时序变化时才写一行：每次提交都记会灌满日志。
  if (P->TimingSeen != 0u && OldVnom == N.Vnom && OldMax == N.VtotalMax && OldPclk == PclkKhz && OldHtotal == Htotal) {
    return;
  }
  P->TimingSeen = 1u;
  GpuLog('I', RKG_DISP_LOG_VRR " port %lu nominal timing %lux%lu (pclk %lu khz, vtotal %lu lines, vs end %lu, "
         "active %lu-%lu, max %lu lines): %s", (ULONG)Target, (ULONG)Htotal, (ULONG)State.Vnom, (ULONG)PclkKhz,
         (ULONG)State.Vnom, (ULONG)N.VsEnd, (ULONG)N.VactSt, (ULONG)N.VactEnd, (ULONG)State.VtotalMax, Why);
}

// 按一条模式记名义时序：时序字取同一套式子（DP 目标用 RkgDispCalcDpVpTiming，两个 HDMI 口用 RkgDispCalcVpTiming）。
// 表算不出来（模式不合格）时置"过期"位、一笔不写。
_Use_decl_annotations_
VOID
RkgDispVrrNoteTimingTarget (_Inout_ PRKG_DISP Disp, _In_ uint32_t Target, _In_ const RKG_DISP_EDID_MODE *Mode)
{
  RKG_DISP_BASE_WRITE W[RKG_DISP_VP_TIMING_WRITES];
  uint32_t           Vp;
  uint32_t           Count;
  uint32_t           VtWord = 0u;
  uint32_t           VactWord = 0u;
  uint32_t           i;

  if (Disp == NULL || Mode == NULL || Target >= RKG_DISP_VRR_TARGETS) {
    return;
  }
  Vp = RKG_DISP_VRR_TARGET_VP(Target);
  if (Target == RKG_DISP_VRR_INDEX_DP) {
    Count = RkgDispCalcDpVpTiming(Mode, 0u, W, RKG_DISP_VP_TIMING_WRITES, NULL, NULL);
  } else {
    Count = RkgDispCalcVpTiming(Target, Mode, 0u, W, RKG_DISP_VP_TIMING_WRITES, NULL, NULL);
  }
  for (i = 0u; i < Count; i++) {
    if (W[i].Off == RKG_DISP_VOP2_VP_VTOTAL_VS_END(Vp)) {
      VtWord = W[i].Val;
    } else if (W[i].Off == RKG_DISP_VOP2_VP_VACT_ST_END(Vp)) {
      VactWord = W[i].Val;
    }
  }
  if (VtWord == 0u) {
    RkgDispVrrStale(Disp, Target);
    return;
  }
  RkgDispVrrNoteTiming(Disp, Target, (uint32_t)Mode->ClockKhz, (uint32_t)Mode->HTotal,
                       VtWord >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT, VtWord & RKG_DISP_VOP2_VP_VS_END_MASK,
                       VactWord >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT, VactWord & RKG_DISP_VOP2_VP_VS_END_MASK);
}

// 按本口现在生效的那一条记名义时序：第一个口没动过 PHY0 时按接管时读回的固件时序，其余按 Port0Applied、
// Port1Applied 或 DpApplied。没有生效的模式（口关着、DP 没有出图）时置"过期"位并写一次原因，一条寄存器都不写。
_Use_decl_annotations_
VOID
RkgDispVrrNoteAppliedTarget (_Inout_ PRKG_DISP Disp, _In_ uint32_t Target)
{
  RKG_DISP_EDID_MODE Mode;
  PRKG_DISP_VRR_PORT P;
  ULONG              Valid;
  ULONG              PhyTouched = 0u;

  if (Disp == NULL || Target >= RKG_DISP_VRR_TARGETS) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  if (Target == RKG_DISP_PORT0) {
    Mode = Disp->Port0.Port0Applied;
    Valid = Disp->Port0.Port0AppliedValid;
    PhyTouched = Disp->Port0.Port0PhyTouched;
  } else if (Target == RKG_DISP_VRR_INDEX_DP) {
    Mode = Disp->DpTgt.DpApplied;
    Valid = (Disp->DpTgt.DpAppliedValid != FALSE) ? 1u : 0u;
  } else {
    Mode = Disp->Port1.Port1Applied;
    Valid = Disp->Port1.Port1AppliedValid;
  }
  RkgLockRelease(&Disp->Lock);

  // 第一个口还在跑固件时序：按接管时读回的四个字记，读回不可用时才按模式算。
  if (Target == RKG_DISP_PORT0 && PhyTouched == 0u && Disp->Post.Timing.Valid != 0u) {
    RkgDispVrrNoteTiming(Disp, Target, (uint32_t)Disp->Port0.Port0SnapClockKhz,
                         Disp->Post.Timing.HTotalHsEnd >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT,
                         Disp->Post.Timing.VTotalVsEnd >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT,
                         Disp->Post.Timing.VTotalVsEnd & RKG_DISP_VOP2_VP_VS_END_MASK,
                         Disp->Post.Timing.VactStEnd >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT,
                         Disp->Post.Timing.VactStEnd & RKG_DISP_VOP2_VP_VS_END_MASK);
    return;
  }
  if (Valid == 0u) {
    // 没有生效的模式：引擎保持 NOMINAL、一笔不写；每口第一次写一行原因（DP 没有出图时就是这一支）。
    P = &Disp->Vrr[Target];
    RkgDispVrrStale(Disp, Target);
    if ((P->WarnSeen & 2u) == 0u) {
      P->WarnSeen |= 2u;
      GpuLog('I', RKG_DISP_LOG_VRR " port %lu has no applied mode: the engine stays nominal and writes nothing",
             (ULONG)Target);
    }
    return;
  }
  RkgDispVrrNoteTimingTarget(Disp, Target, &Mode);
}

// ---- 退出与清空点的发布 -------------------------------------------------------------------------------------------
// 引擎状态只在中断同步里改。下面三处的字段写都经 RkgDispMpoRecSync 在中断同步里做（与 RkgDispVrrNoteTiming
// 的发布方式一致），Proc 不分配、不写日志；多字段写之后加屏障。日志在 Proc 之外由 PASSIVE 一侧写。
typedef struct _RKG_DISP_VRR_EXIT_WORK {
  PRKG_DISP        Disp;
  uint32_t         Target;
  RKG_VRR_EXIT_STATE State;
} RKG_DISP_VRR_EXIT_WORK, *PRKG_DISP_VRR_EXIT_WORK;

static BOOLEAN
RkgDispVrrExitSync (_In_ PVOID Ctx)
{
  PRKG_DISP_VRR_EXIT_WORK W = (PRKG_DISP_VRR_EXIT_WORK)Ctx;
  PRKG_DISP_VRR_PORT      P = &W->Disp->Vrr[W->Target];

  if (P->Mode != W->State.Mode) {
    // 提交 VidPn 是这一支唯一的调用方：模式变化的原因记作提交，模式行由 DPC 写。
    RkgDispVrrModeWhySet(W->Target, RKG_VRR_WHY_COMMIT);
  }
  P->Mode = W->State.Mode;
  P->Stale = W->State.Stale;
  P->FsWrite = W->State.FsWrite;
  P->FsWriteValid = W->State.FsWriteValid;
  P->CurVtotal = W->State.CurVtotal;
  KeMemoryBarrier();
  return TRUE;
}

typedef struct _RKG_DISP_VRR_STALE_WORK {
  PRKG_DISP Disp;
  uint32_t  Target;
} RKG_DISP_VRR_STALE_WORK, *PRKG_DISP_VRR_STALE_WORK;

static BOOLEAN
RkgDispVrrStaleSync (_In_ PVOID Ctx)
{
  PRKG_DISP_VRR_STALE_WORK W = (PRKG_DISP_VRR_STALE_WORK)Ctx;
  PRKG_DISP_VRR_PORT       P = &W->Disp->Vrr[W->Target];

  P->Stale = 1u;
  // 写组即将改写本口的时序：之前记下的"帧开始写回名义值"作废——写组自己会把总行数写成新的名义值。
  // 不清掉的话，写组进行中来的帧开始会清掉"过期"位并按旧的名义值写一笔。
  P->FsWriteValid = 0u;
  P->FsWrite = 0u;
  KeMemoryBarrier();
  return TRUE;
}

typedef struct _RKG_DISP_VRR_RESET_WORK {
  PRKG_DISP Disp;
  uint32_t  First;
  uint32_t  Last;
  BOOLEAN   KeepTiming;
  uint32_t  Reason;
  uint32_t  LogMask;               // 位 = 这一口要写一行（这个原因第一次）
} RKG_DISP_VRR_RESET_WORK, *PRKG_DISP_VRR_RESET_WORK;

static BOOLEAN
RkgDispVrrResetSync (_In_ PVOID Ctx)
{
  PRKG_DISP_VRR_RESET_WORK W = (PRKG_DISP_VRR_RESET_WORK)Ctx;
  PRKG_DISP_VRR_PORT       P;
  ULONG                    i;

  for (i = W->First; i <= W->Last; i++) {
    P = &W->Disp->Vrr[i];
    // 清空点自己会写一行"reset ... mode nominal"：模式变化行不再重复，把这一口的模式记成已写出。
    RkgDispVrrModeLogged[i] = (LONG)RKG_VRR_MODE_NOMINAL;
    P->Mode = RKG_VRR_MODE_NOMINAL;
    P->FsWriteValid = 0u;
    P->FsWrite = 0u;
    if (W->KeepTiming != FALSE) {
      // 帧开始时写回名义值：这一笔由帧开始中断取走，与"过期"位无关（时序仍是本驱动记下的那一组）。
      if (P->Vnom != 0u) {
        P->FsWrite = P->Vnom;
        P->FsWriteValid = 1u;
      }
    } else {
      P->Stale = 1u;
      P->CurVtotal = 0u;
    }
    if ((P->ResetSeen & (1u << W->Reason)) == 0u) {
      P->ResetSeen |= (1u << W->Reason);
      W->LogMask |= (1u << i);
    }
  }
  KeMemoryBarrier();
  return TRUE;
}

// ---- 清空点 -----------------------------------------------------------------------------------------------------------
// 时序写组开始之前置"过期"位：从组开始到调用方记下名义时序之间，引擎不写本口的 DSP_VTOTAL_VS_END。
// 经中断同步写入（组本身在中断同步里提交）；可在 DIRQL 调，不分配、不写日志。
_Use_decl_annotations_
VOID
RkgDispVrrStale (_Inout_ PRKG_DISP Disp, _In_ uint32_t Target)
{
  RKG_DISP_VRR_STALE_WORK W;

  if (Disp == NULL || Target >= RKG_DISP_VRR_TARGETS) {
    return;
  }
  W.Disp = Disp;
  W.Target = Target;
  RkgDispMpoRecSync(Disp, RkgDispVrrStaleSync, &W);
}

// 退出可变模式与固定模式，而这一次没有重写整组时序：模式清成 NOMINAL、置"过期"位、记下"下一次帧开始写 Vnom"、
// 当前值记成未知（RkgVrrCalcExit）。寄存器里可能还是拉长的 dsp_vtotal，由帧开始路径取走这一笔写回名义值。
// 先写"帧开始要写"再改模式不会漏：帧开始路径先取这一笔、再按模式写每帧的值。多次调用幂等（同一份状态）。
_Use_decl_annotations_
VOID
RkgDispVrrExit (_Inout_ PRKG_DISP Disp, _In_ uint32_t Target)
{
  RKG_DISP_VRR_EXIT_WORK W;

  if (Disp == NULL || Target >= RKG_DISP_VRR_TARGETS) {
    return;
  }
  W.Disp = Disp;
  W.Target = Target;
  RkgVrrCalcExit(Disp->Vrr[Target].Vnom, &W.State);
  RkgDispMpoRecSync(Disp, RkgDispVrrExitSync, &W);
}

// 提交 VidPn 落在"时序没变"的分支（一笔时序寄存器都不写）：本口已有名义时序时按退出处理；还没有时记下本口现在
// 生效的那一条（判据 RkgVrrCalcSameTiming）。设备启动后第一个口的第一次提交可以直接落在这一支：沿用固件时序而源与
// 有效区不同，只重写图层。那时不记，本口在下一次换模式之前都没有名义时序，周期帧通知算不出比较行。
// Vnom 只在提交模式的路径上改，与本函数同在 PASSIVE 的提交路径里，读一个字不必进中断同步。PASSIVE，不持 Disp->Lock。
_Use_decl_annotations_
VOID
RkgDispVrrCommitSameTiming (_Inout_ PRKG_DISP Disp, _In_ uint32_t Target)
{
  if (Disp == NULL || Target >= RKG_DISP_VRR_TARGETS) {
    return;
  }
  if (RkgVrrCalcSameTiming((uint32_t)Disp->Vrr[Target].Vnom) == RKG_VRR_SAME_NOTE) {
    RkgDispVrrNoteAppliedTarget(Disp, Target);
    return;
  }
  RkgDispVrrExit(Disp, Target);
}

// 清成 NOMINAL。KeepTiming = FALSE 时置"过期"位（时序已不归本驱动管）；为 TRUE 时保留时序，只记下下一次帧开始
// 写回名义值（超时恢复之后显示时序没变，下一帧就把拉长的帧长收回来）。经中断同步写入；日志在锁外写，每处第一次一行。
_Use_decl_annotations_
VOID
RkgDispVrrReset (_Inout_ PRKG_DISP Disp, _In_ uint32_t Target, _In_ BOOLEAN KeepTiming, _In_ uint32_t Reason)
{
  RKG_DISP_VRR_RESET_WORK W;
  ULONG                   i;

  if (Disp == NULL || Reason >= RKG_DISP_VRR_RESET_COUNT) {
    return;
  }
  W.Disp = Disp;
  W.First = (Target < RKG_DISP_VRR_TARGETS) ? Target : 0u;
  W.Last = (Target < RKG_DISP_VRR_TARGETS) ? Target : (RKG_DISP_VRR_TARGETS - 1u);
  W.KeepTiming = KeepTiming;
  W.Reason = Reason;
  W.LogMask = 0u;
  RkgDispMpoRecSync(Disp, RkgDispVrrResetSync, &W);
  for (i = W.First; i <= W.Last; i++) {
    if ((W.LogMask & (1u << i)) == 0u) {
      continue;
    }
    GpuLog('I', RKG_DISP_LOG_VRR " port %lu reset at %s: mode nominal, %s", i, RkgDispVrrResetName(Reason),
           (KeepTiming != FALSE) ? "the next frame start writes the nominal total"
                                 : "the timing is stale until the next mode commit");
  }
}

// 停设备时每口一行计数：取值为这一会话的累计，写明是哪一口与各项数。PASSIVE。
_Use_decl_annotations_
VOID
RkgDispVrrCountsLog (_Inout_ PRKG_DISP Disp)
{
  PRKG_DISP_VRR_PORT P;
  ULONG              Target;

  if (Disp == NULL) {
    return;
  }
  for (Target = 0u; Target < RKG_DISP_VRR_TARGETS; Target++) {
    P = &Disp->Vrr[Target];
    GpuLog('I', RKG_DISP_LOG_VRR " counts port %lu: notear %lu, wrote nominal %lu, wrote line+guard %lu, no write %lu, "
           "fixed %lu, vcnt retries %lu, stale skips %lu", Target, P->CntNoTear, P->CntWroteNominal,
           P->CntWroteLineGuard, P->CntNoWrite, P->CntFixed, P->CntVcntRetries, P->CntStaleSkips);
  }
}

// ---- 呈现时长的查询 ---------------------------------------------------------------------------------------------------
// 名义时序快照：查询要读的各口字段在中断同步里一次抄出。名义时序由 RkgDispVrrNoteTiming 在中断同步里整组发布，
// 一次抄出才不会让同一笔回答混用新旧两组时序。Proc 里只读字段，不分配、不写日志。
typedef struct _RKG_DISP_VRR_SNAP {
  PRKG_DISP Disp;
  uint32_t  Targets;                             // 要抄的目标位图
  uint32_t  Stale[RKG_DISP_VRR_TARGETS];
  uint32_t  PclkKhz[RKG_DISP_VRR_TARGETS];
  uint32_t  Htotal[RKG_DISP_VRR_TARGETS];
  uint32_t  Vnom[RKG_DISP_VRR_TARGETS];
  uint32_t  VtotalMax[RKG_DISP_VRR_TARGETS];
} RKG_DISP_VRR_SNAP, *PRKG_DISP_VRR_SNAP;

static BOOLEAN
RkgDispVrrSnapSync (_In_ PVOID Ctx)
{
  PRKG_DISP_VRR_SNAP S = (PRKG_DISP_VRR_SNAP)Ctx;
  PRKG_DISP_VRR_PORT P;
  ULONG              Target;

  for (Target = 0u; Target < RKG_DISP_VRR_TARGETS; Target++) {
    if ((S->Targets & RKG_DISP_PORT_BIT(Target)) == 0u) {
      continue;
    }
    P = &S->Disp->Vrr[Target];
    S->Stale[Target] = (uint32_t)P->Stale;
    S->PclkKhz[Target] = (uint32_t)P->PclkKhz;
    S->Htotal[Target] = (uint32_t)P->Htotal;
    S->Vnom[Target] = (uint32_t)P->Vnom;
    S->VtotalMax[Target] = (uint32_t)P->VtotalMax;
  }
  return TRUE;
}

// 用户态驱动只有源号，时序与链路能力只在内核：按本源每个目标的能力与引擎记下的名义时序回答两个最接近的可达时长。
// PASSIVE：链路能力在 Disp->Lock 里拷一份，名义时序经中断同步一次抄出；之后只用手上的快照算。
_Use_decl_annotations_
uint32_t
RkgDispVrrQueryDuration (_In_ PRKG_DISP Disp, _In_ uint32_t Source, _In_ uint32_t Duration, _Out_opt_ uint32_t *Smaller,
                         _Out_opt_ uint32_t *Larger, _Out_opt_ uint32_t *Reason)
{
  RKG_PDUR_SRC_IN   In;
  RKG_PDUR_SRC      Src;
  RKG_PDUR_RESULT   Result;
  RKG_DISP_VRR_SNAP Snap;
  ULONG             Target;

  if (Smaller != NULL) {
    *Smaller = 0u;
  }
  if (Larger != NULL) {
    *Larger = 0u;
  }
  if (Reason != NULL) {
    *Reason = RKG_PDUR_REASON_NO_TIMING;
  }
  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return 0u;
  }
  RtlZeroMemory(&In, sizeof(In));
  RkgLockAcquire(&Disp->Lock);
  In.Targets = (uint32_t)Disp->Src[Source].TargetMask & RKG_DISP_TGT_MASK_ALL;
  for (Target = 0u; Target < RKG_DISP_VRR_TARGETS; Target++) {
    if ((In.Targets & RKG_DISP_PORT_BIT(Target)) == 0u) {
      continue;
    }
    In.Target[Target].Capable =
        (Disp->Tgt[Target].VrrCapsValid != 0u && Disp->Tgt[Target].VrrCaps.Capable != 0u) ? 1u : 0u;
  }
  RkgLockRelease(&Disp->Lock);
  RtlZeroMemory(&Snap, sizeof(Snap));
  Snap.Disp = Disp;
  Snap.Targets = In.Targets;
  RkgDispMpoRecSync(Disp, RkgDispVrrSnapSync, &Snap);
  for (Target = 0u; Target < RKG_DISP_VRR_TARGETS; Target++) {
    if ((In.Targets & RKG_DISP_PORT_BIT(Target)) == 0u) {
      continue;
    }
    In.Target[Target].Stale = Snap.Stale[Target];
    In.Target[Target].PclkKhz = Snap.PclkKhz[Target];
    In.Target[Target].Htotal = Snap.Htotal[Target];
    In.Target[Target].Vnom = Snap.Vnom[Target];
    In.Target[Target].VtotalMax = Snap.VtotalMax[Target];
  }
  if (RkgVrrCalcPdurSource(&In, &Src) == 0u) {
    if (Reason != NULL) {
      *Reason = Src.Reason;
    }
    return 0u;
  }
  if (Duration == 0u) {
    // 缺省刷新率：两个回答都是 0，用户态照名义帧长走。时序可用，原因记成支持。
    if (Reason != NULL) {
      *Reason = RKG_PDUR_REASON_OK;
    }
    return 1u;
  }
  if (Duration == RKG_VRR_DURATION_MAX) {
    // WDK 只定义了这个常量，没有写含义：按 0 处理并写出原因（用户态发它多半是没填）。
    if (Reason != NULL) {
      *Reason = RKG_PDUR_REASON_DURATION_MAX;
    }
    return 1u;
  }
  if (RkgVrrCalcDuration(Duration, Src.PclkKhz, Src.Htotal, Src.Vnom, Src.VtotalMax, &Result) == 0u) {
    return 0u;                                       // 时序不可用，Reason 已是 no nominal timing
  }
  if (Result.Smaller == 0u && Result.Larger == 0u) {
    if (Reason != NULL) {
      *Reason = RKG_PDUR_REASON_NO_DURATION;
    }
    return 0u;
  }
  if (Smaller != NULL) {
    *Smaller = Result.Smaller;
  }
  if (Larger != NULL) {
    *Larger = Result.Larger;
  }
  if (Reason != NULL) {
    *Reason = RKG_PDUR_REASON_OK;
  }
  return 1u;
}

// 建上下文时初始化三个口（两个 HDMI 口与 DP）。上下文刚分配、已清零；这里只写"还没有名义时序"这个结论，
// 其余字段的 0 就是初值。
_Use_decl_annotations_
VOID
RkgDispVrrInit (_Inout_ PRKG_DISP Disp)
{
  ULONG Target;
  ULONG Source;

  if (Disp == NULL) {
    return;
  }
  for (Target = 0u; Target < RKG_DISP_VRR_TARGETS; Target++) {
    RtlZeroMemory(&Disp->Vrr[Target], sizeof(Disp->Vrr[Target]));
    Disp->Vrr[Target].Mode = RKG_VRR_MODE_NOMINAL;
    Disp->Vrr[Target].Stale = 1u;
    // 模式变化的日志记录按新会话重来：上一次会话结束时留在静态变量里的模式会让第一行模式变化被吞掉。
    RkgDispVrrModeLogged[Target] = (LONG)RKG_VRR_MODE_NOMINAL;
    RkgDispVrrModeWhy[Target] = (LONG)RKG_VRR_WHY_NONE;
    RkgDispVrrCapable[Target] = 0;
  }
  // 呈现时长的结果行也按新会话重来：第一次翻页与第一次查询各写一行。
  for (Source = 0u; Source < RKG_DISP_SRC_COUNT; Source++) {
    RtlZeroMemory(&RkgDispPdurNote[Source], sizeof(RkgDispPdurNote[Source]));
    RkgDispPdurSeen[Source] = 0;
    RkgDispPdurLastKind[Source] = RKG_DISP_PDUR_UNSET;
    RkgDispPdurLastK[Source] = RKG_DISP_PDUR_UNSET;
    RkgDispPdurLastV[Source] = RKG_DISP_PDUR_UNSET;
  }
}

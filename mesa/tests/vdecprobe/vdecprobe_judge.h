/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_judge.h：解码探针的判定纯函数：计数归属、能力与参数裁决、日志行解析、找未映射地址的判定与 -etwfault 的纯逻辑。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe.c 原样搬出（函数一律 static inline，除此之外逐字不变）。vdecprobe.c 在三个标准头之后、
 * 设备段之前原位包含；vdecprobe_test_probe.c 直接包含它做单测（取代原来的 VDECPROBE_COUNT_TEST 开关）。
 * 包含之前须已包含 <stdint.h>、<stdio.h>、<string.h>；本头自己包含 ../../../driver/rk3588gpu_wddm.h。
 */

#ifndef VDECPROBE_JUDGE_H
#define VDECPROBE_JUDGE_H

/* 累计计数恰好多 1 才能归属于本次提交：跳变可能包含其他进程，回绕之后的差值也不能证明这一次加一。 */
static inline int
VpRejectAdvanced (uint32_t Before, uint32_t After)
{
  return ((Before < After) && ((After - Before) == 1u)) ? 1 : 0;
}

/* 一次坏地址提交被安全拒掉的形态（VpBadAddrFrame 的判定，纯函数，单测在 vdecprobe_test_probe.c）：
     VP_BAD_KIND_PAGE_FAULT   = 驱动写下了本步的页错误中断行，单元读到了没有映射的页；
     VP_BAD_KIND_LOG_REFUSED  = 本步日志有 refused: ... has no mapping ... 行（地址已由调用方核对）；
     VP_BAD_KIND_E08_REFUSED  = 日志检索不到 refused: 行（同进程同原因只写第一次，第 2 次被去重），但 0xE08 读成功、
                                Reject 恰好加 1、Fail 与 Timeout 都没动：这一笔同样在提交入口被拒收，单元没有执行；
     VP_BAD_KIND_MISSING      = 两样都没有：提交既没有页错误也没有入口拒收的证据。 */
enum {
  VP_BAD_KIND_PAGE_FAULT = 0,
  VP_BAD_KIND_LOG_REFUSED = 1,
  VP_BAD_KIND_E08_REFUSED = 2,
  VP_BAD_KIND_MISSING = 3
};

static inline int
VpBadAddrKind (int PageFault, int LogRefused, int E08Ok, uint32_t RejectBefore, uint32_t RejectAfter,
               uint32_t FailBefore, uint32_t FailAfter, uint32_t TimeoutBefore, uint32_t TimeoutAfter)
{
  if (PageFault != 0) {
    return VP_BAD_KIND_PAGE_FAULT;
  }
  if (LogRefused != 0) {
    return VP_BAD_KIND_LOG_REFUSED;
  }
  if ((E08Ok != 0) && (VpRejectAdvanced (RejectBefore, RejectAfter) != 0) &&
      (FailBefore == FailAfter) && (TimeoutBefore == TimeoutAfter)) {
    return VP_BAD_KIND_E08_REFUSED;
  }
  return VP_BAD_KIND_MISSING;
}

/* D3D11_FORMAT_SUPPORT_DECODER_OUTPUT [SDK: um/d3d11.h]。纯函数段不含 d3d11.h，按原值写出。 */
#define VP_FORMAT_SUPPORT_DECODER_OUTPUT 0x08000000u

/* -d3d11caps 的 caps_formats 对一种视频格式的 DECODER_OUTPUT 位的期望。Index：0 NV12、1 P010、2 YUY2、
   3 AYUV。回 1 = 应有，0 = 应无，-1 = 不判。
   视频打开时只 NV12 与 P010 有。-expect-video off 时 P010、YUY2、AYUV 都应无；NV12 不判：D3D11 运行时的格式
   要求表把 NV12 在功能等级 10_0～11_1 上的 DECODER_OUTPUT 定为必需位，硬件适配器上直接置位、不看驱动的回答，
   应用读到的恒为 1，这个读数反映不了驱动（驱动的回答写在用户态驱动日志的 CheckFormatSupport 行）。 */
static inline int
VpCapsFormatsWant (unsigned Index, int ExpectNoVideo)
{
  static const int On[4] = { 1, 1, 0, 0 };

  if (Index >= 4u) {
    return 0;
  }
  if (ExpectNoVideo != 0) {
    return (Index == 0u) ? -1 : 0;
  }
  return On[Index];
}

/* caps_formats 对一种格式的判定：CheckFormatSupport 回成功，且这一格不判或 DECODER_OUTPUT 位与期望相同。
   Hr 是返回值，Support 是输出的位。 */
static inline int
VpCapsFormatsOk (unsigned Index, long Hr, uint32_t Support, int ExpectNoVideo)
{
  const int Want = VpCapsFormatsWant (Index, ExpectNoVideo);
  const int Got = ((Support & VP_FORMAT_SUPPORT_DECODER_OUTPUT) != 0u) ? 1 : 0;

  if (Hr != 0) {
    return 0;
  }
  return ((Want < 0) || (Got == Want)) ? 1 : 0;
}

/* caps_format_vp9p2 对 NV12、P010、YUY2 三次 CheckVideoDecoderFormat 的判定。Hr 是三次的返回值，Got 是
   supported 的读数（1 真、0 假）。视频打开时三次都回成功，且只 P010 为真。-expect-video off 时一个解码
   profile 都不报，运行时对没报的 profile 不调驱动、直接回失败的 hr，三次都应失败（与 HEVC 关掉时同一判法）。 */
static inline int
VpCapsVp9p2Ok (const long Hr[3], const int Got[3], int ExpectNoVideo)
{
  static const int Want[3] = { 0, 1, 0 };
  int I;

  for (I = 0; I < 3; ++I) {
    if (ExpectNoVideo != 0) {
      if (Hr[I] == 0) {
        return 0;
      }
    } else if ((Hr[I] != 0) || (Got[I] != Want[I])) {
      return 0;
    }
  }
  return 1;
}

/* -expect-video 的取值：off（视频单元不上电，一个解码 profile 都不报）或 jpeg-only（vdec0 不上电而 rkjpegd 在：
   只报六个 MJPEG/JPEG profile，其余各组照 off 判）。回 1 = 认得，*Off、*JpegOnly 写结果；0 = 不认得。 */
static inline int
VpParseExpectVideo (const char *Text, int *Off, int *JpegOnly)
{
  *Off = 0;
  *JpegOnly = 0;
  if (Text == NULL) {
    return 0;
  }
  if (strcmp (Text, "off") == 0) {
    *Off = 1;
    return 1;
  }
  if (strcmp (Text, "jpeg-only") == 0) {
    *Off = 1;
    *JpegOnly = 1;
    return 1;
  }
  return 0;
}

/* -load 的秒数只接受十进制整数 1～600；空串、符号、空白与其他字符都不是有效输入。 */
static inline int
VpParseLoadSeconds (const char *Text, uint32_t *Seconds)
{
  uint32_t Value = 0u;
  unsigned I;

  if ((Text == NULL) || (Seconds == NULL) || (Text[0] == '\0')) {
    return 0;
  }
  for (I = 0u; Text[I] != '\0'; I++) {
    if ((Text[I] < '0') || (Text[I] > '9')) {
      return 0;
    }
    Value = Value * 10u + (uint32_t)(Text[I] - '0');
    if (Value > 600u) {
      return 0;
    }
  }
  if (Value == 0u) {
    return 0;
  }
  *Seconds = Value;
  return 1;
}

/* -frame-gap：-pcm 与 -h264 在每两帧之间等待的毫秒数。不给时为 VP_FRAME_GAP_DEFAULT_MS（0，两帧之间不等，
   与不带这个参数时逐字节相同）。上界 VP_FRAME_GAP_MAX_MS：取上界时 -h264 的 13 帧约 2 分钟运行完。 */
#define VP_FRAME_GAP_DEFAULT_MS  0u
#define VP_FRAME_GAP_MAX_MS      10000u

/* -frame-gap 的毫秒数只接受十进制整数 0～VP_FRAME_GAP_MAX_MS；空串、符号、空白与其他字符都不是有效输入。
   回 1 = 有效，*Ms 写结果；0 = 无效，*Ms 不动。 */
static inline int
VpParseFrameGapMs (const char *Text, uint32_t *Ms)
{
  uint32_t Value = 0u;
  unsigned I;

  if ((Text == NULL) || (Ms == NULL) || (Text[0] == '\0')) {
    return 0;
  }
  for (I = 0u; Text[I] != '\0'; I++) {
    if ((Text[I] < '0') || (Text[I] > '9')) {
      return 0;
    }
    Value = Value * 10u + (uint32_t)(Text[I] - '0');
    if (Value > VP_FRAME_GAP_MAX_MS) {
      return 0;
    }
  }
  *Ms = Value;
  return 1;
}

/* ---- -enginetdr：系统复位视频节点之后的日志 ----------------------------------------------------------------------
   系统对节点的单引擎复位经 DxgkDdiResetEngine 进驱动，驱动在复位体之后写一行
   `W tdr: ResetEngine node <节点> (video <单元型号>, <单元名>): last aborted fence <栅栏号>, ...`；复位体自己的行带
   "(system request)"，两引擎节点另有一行 `vdec: ResetEngine node <节点>: engine <a> and engine <b> ...`。
   作业完成行是 `vdec: job <栅栏号> done (<判定名>): pid <进程>, ...`。系统要求回给它的中止栅栏号不小于该节点
   最后上报完成的栅栏号（[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-changes-in-windows-8.md] 的 "Calling sequence to reset an engine"：小于时系统判 0x119）。 */

typedef struct {
  const char *ResetLine;    /* 驱动的 ResetEngine 结论行（指向输入文本，不含换行）；没有时为 NULL */
  int         HaveAborted;  /* 结论行里读到了中止栅栏号 */
  uint32_t    Aborted;      /* 结论行的中止栅栏号 */
  uint32_t    DoneCount;    /* 复位的第一行之前、带本进程 pid 的作业完成行数 */
  uint32_t    LastDone;     /* 这些完成行里按回绕比较最大的栅栏号；DoneCount 为 0 时为 0 */
} VP_ETDR_SCAN;

/* 一行（Line 起、到 '\n' 或 '\0' 止）是否含 Part。 */
static inline int
VpLineHas (const char *Line, const char *Part)
{
  const char *Hit = strstr (Line, Part);
  const char *End = strchr (Line, '\n');

  return ((Hit != NULL) && ((End == NULL) || (Hit < End))) ? 1 : 0;
}

/* 从 P 起读一个十进制无符号数（至多 10 位）。回读掉的位数；没有数字或超出 32 位时回 0，*Out 不动。 */
static inline unsigned
VpReadU32 (const char *P, uint32_t *Out)
{
  uint64_t Value = 0u;
  unsigned N = 0u;

  while ((P[N] >= '0') && (P[N] <= '9') && (N < 10u)) {
    Value = Value * 10u + (uint64_t)(P[N] - '0');
    N++;
  }
  if ((N == 0u) || (Value > 0xFFFFFFFFull)) {
    return 0u;
  }
  *Out = (uint32_t)Value;
  return N;
}

/* 一行是否是节点 Node 的 ResetEngine 结论行：含 "tdr: ResetEngine node <Node> (video "。 */
static inline int
VpEtdrIsResetLine (const char *Line, uint32_t Node)
{
  static const char k_head[] = "tdr: ResetEngine node ";
  const char *Hit = strstr (Line, k_head);
  const char *End = strchr (Line, '\n');
  uint32_t    Got = 0u;
  unsigned    N;

  if ((Hit == NULL) || ((End != NULL) && (Hit > End))) {
    return 0;
  }
  Hit += sizeof (k_head) - 1u;
  N = VpReadU32 (Hit, &Got);
  if ((N == 0u) || (Got != Node)) {
    return 0;
  }
  return (strncmp (Hit + N, " (video ", 8) == 0) ? 1 : 0;
}

/* 中止栅栏号是否满足系统的要求：按 32 位回绕比较不小于最后上报完成值（与驱动取最大时的比较相同）。 */
static inline int
VpEtdrFenceOk (uint32_t Aborted, uint32_t LastDone)
{
  return ((int32_t)(Aborted - LastDone) >= 0) ? 1 : 0;
}

/* 在 Text（转义之前起读到的日志）里找节点 Node 的 ResetEngine 结论行，读出中止栅栏号；再取复位的第一行
   （含 "(system request)" 或 "ResetEngine node "）之前、带 PidTag 的作业完成行的最大栅栏号。 */
static inline void
VpEtdrScan (const char *Text, const char *PidTag, uint32_t Node, VP_ETDR_SCAN *Out)
{
  const char *P = Text;
  int         Before = 1;

  memset (Out, 0, sizeof (*Out));
  while ((P != NULL) && (*P != '\0')) {
    const char *End = strchr (P, '\n');

    if ((Out->ResetLine == NULL) && (VpEtdrIsResetLine (P, Node) != 0)) {
      const char *Num = strstr (P, "last aborted fence ");

      Out->ResetLine = P;
      if ((Num != NULL) && ((End == NULL) || (Num < End))) {
        Out->HaveAborted = (VpReadU32 (Num + 19, &Out->Aborted) != 0u) ? 1 : 0;
      }
    }
    if ((VpLineHas (P, "(system request)") != 0) || (VpLineHas (P, "ResetEngine node ") != 0)) {
      Before = 0;
    }
    if ((Before != 0) && (VpLineHas (P, "vdec: job ") != 0) && (VpLineHas (P, " done (") != 0) &&
        ((PidTag == NULL) || (VpLineHas (P, PidTag) != 0))) {
      uint32_t Fence;

      if (VpReadU32 (strstr (P, "vdec: job ") + 10, &Fence) != 0u) {
        if ((Out->DoneCount == 0u) || (VpEtdrFenceOk (Fence, Out->LastDone) != 0)) {
          Out->LastDone = Fence;
        }
        Out->DoneCount++;
      }
    }
    P = (End != NULL) ? (End + 1) : NULL;
  }
}

/* ---- "第一次"页错误中断行：往前查---------------------------------------------------------------
   驱动对"同一组、同一原因"的页错误中断只写一行 `E video: group <组号> page fault <读|写> at iova …`，
   去重记录（`IrqMmuShown`）在设备（适配器）级、设备重建不清它。因此同一次 GPU 设备启动之内，
   第二个进程或第二次运行读到的新增日志里没有这一行。这一行是否写过，要在本次运行开始之前的日志里查：
   从日志里最后一个 `I start device: rk3588gpu` 行之后找到本次运行开始。 */

#define VPG_FAULT_FOUND     1     /* 找到：最后一次设备启动之后有这一行 */
#define VPG_FAULT_NONE      0     /* 有设备启动行，其后的日志里没有这一行 */
#define VPG_FAULT_NO_START  (-1)  /* 日志里没有设备启动行：不够早，或读不到 */

typedef struct {
  int         Verdict;   /* VPG_FAULT_* 之一 */
  uint32_t    Line;      /* 找到那行的行号（0 起）；不是 VPG_FAULT_FOUND 时为 0 */
  const char *Hit;       /* 找到那行的原文（指向输入的文本，不含换行）；不是 FOUND 时为 NULL */
  const char *Start;     /* 最后一个设备启动行的原文；Verdict 为 NO_START 时为 NULL */
} VPG_FAULT_BEFORE;

/* 在 [P, End) 里找一段文本；找不到时回 NULL */
static inline const char *
VpMemFind (const char *P, const char *End, const char *Needle)
{
  size_t      Len = strlen (Needle);
  const char *Q;

  if ((P == NULL) || (End == NULL) || (Len == 0u) || ((size_t)(End - P) < Len)) {
    return NULL;
  }
  for (Q = P; (size_t)(End - Q) >= Len; Q++) {
    if (memcmp (Q, Needle, Len) == 0) {
      return Q;
    }
  }
  return NULL;
}

/* 一行里是不是"这一组的这一种页错误的第一次中断行"：行内含 `video: group <组号> page fault
   <读|写> at iova` 与 `first time`。匹配串只认 vdec0 的行——驱动给 vdec0 写 `E video: group …`、
   给 vdec1 写 `E video: vdec1 group …`（见 vdec.c 的两个 MMU 故障行），`video: vdec1 group` 的行
   里没有 `video: group ` 这一段，不会命中，因此 vdec1 的第一次行不会被当成 vdec0 的第一次行。
   Access 是 "read at iova" 或 "write at iova"。 */
static inline int
VpFaultFirstMatch (const char *P, const char *End, uint32_t Group, const char *Access)
{
  const char *Q = P;
  size_t      AccessLen = strlen (Access);
  uint32_t    G;

  if (VpMemFind (P, End, "first time") == NULL) {
    return 0;
  }
  for (;;) {
    Q = VpMemFind (Q, End, "video: group ");
    if (Q == NULL) {
      return 0;
    }
    Q += strlen ("video: group ");
    if (Q >= End) {
      return 0;
    }
    if ((*Q < '0') || (*Q > '9')) {
      continue;
    }
    G = 0u;
    while ((Q < End) && (*Q >= '0') && (*Q <= '9')) {
      if (G > 100000u) {
        return 0;
      }
      G = G * 10u + (uint32_t)(*Q - '0');
      Q++;
    }
    if ((G != Group) || ((size_t)(End - Q) < strlen (" page fault ")) ||
        (memcmp (Q, " page fault ", strlen (" page fault ")) != 0)) {
      continue;
    }
    Q += strlen (" page fault ");
    if (((size_t)(End - Q) >= AccessLen) && (memcmp (Q, Access, AccessLen) == 0)) {
      return 1;
    }
  }
}

/* 在本次运行开始之前的日志里往前查"第一次"行。Text 是按次序排好的日志行（以换行分隔，与读日志
   得到的文本相同）。组号与读写取自本次运行里驱动写的那一行故障行。 */
static inline void
VpFaultFirstBefore (const char *Text, uint32_t Group, int Write, VPG_FAULT_BEFORE *Out)
{
  const char *Access = (Write != 0) ? "write at iova" : "read at iova";
  const char *P;
  uint32_t    Line = 0u;
  uint32_t    HitLine = 0u;
  const char *Start = NULL;
  const char *Hit = NULL;

  Out->Verdict = VPG_FAULT_NO_START;
  Out->Line = 0u;
  Out->Hit = NULL;
  Out->Start = NULL;
  if (Text == NULL) {
    return;
  }
  for (P = Text; *P != '\0'; Line++) {
    const char *End = strchr (P, '\n');
    const char *Stop = ((End != NULL) ? End : (P + strlen (P)));

    if (VpMemFind (P, Stop, "I start device: rk3588gpu") != NULL) {
      /* 这一次设备启动之后的日志重新算：更早的那一行属于上一次启动 */
      Start = P;
      Hit = NULL;
    } else if ((Hit == NULL) && (VpFaultFirstMatch (P, Stop, Group, Access) != 0)) {
      Hit = P;
      HitLine = Line;
    }
    if (End == NULL) {
      break;
    }
    P = End + 1;
  }
  if (Start == NULL) {
    Out->Verdict = VPG_FAULT_NO_START;
    return;
  }
  Out->Start = Start;
  if (Hit == NULL) {
    Out->Verdict = VPG_FAULT_NONE;
    return;
  }
  Out->Verdict = VPG_FAULT_FOUND;
  Out->Line = HitLine;
  Out->Hit = Hit;
}

/* 从驱动写的每处页错误行里取组号与读写：`E vdec: page fault group <组号> addr 0x<地址> <read|write> …`。
   Write 回 1 = 写、0 = 读。回 1 = 取到。 */
static inline int
VpFaultLineAccess (const char *Line, uint32_t *Group, int *Write)
{
  const char *End;
  const char *P;
  uint32_t    G = 0u;

  if ((Line == NULL) || (Group == NULL) || (Write == NULL)) {
    return 0;
  }
  End = Line + strlen (Line);
  P = VpMemFind (Line, End, "page fault group ");
  if (P == NULL) {
    return 0;
  }
  P += strlen ("page fault group ");
  if ((P >= End) || (*P < '0') || (*P > '9')) {
    return 0;
  }
  while ((P < End) && (*P >= '0') && (*P <= '9')) {
    if (G > 100000u) {
      return 0;
    }
    G = G * 10u + (uint32_t)(*P - '0');
    P++;
  }
  P = VpMemFind (P, End, " addr ");
  if (P == NULL) {
    return 0;
  }
  P += strlen (" addr ");
  if (((size_t)(End - P) >= 2u) && (P[0] == '0') && ((P[1] == 'x') || (P[1] == 'X'))) {
    P += 2;
    while ((P < End) && (((*P >= '0') && (*P <= '9')) || ((*P >= 'a') && (*P <= 'f')) ||
                         ((*P >= 'A') && (*P <= 'F')))) {
      P++;
    }
  }
  while ((P < End) && (*P == ' ')) {
    P++;
  }
  if (((size_t)(End - P) >= 5u) && (memcmp (P, "write", 5u) == 0)) {
    *Write = 1;
  } else if (((size_t)(End - P) >= 4u) && (memcmp (P, "read", 4u) == 0)) {
    *Write = 0;
  } else {
    return 0;
  }
  *Group = G;
  return 1;
}

/* 一次读出之后要留下的字节数。读到的这一块是 [Next - Got, Next)；本次运行的第一条在 LogStart，
   这一块越过它时截掉超出的部分。日志环把本次运行之前的日志整段覆盖时（读的起点被夹到环里最老的
   偏移，它已在本运行的第一条之后），这一块整个落在 LogStart 之后，一个字节都不留。 */
static inline size_t
VpLogKeep (size_t Got, uint64_t Next, uint64_t LogStart)
{
  if (Next <= LogStart) {
    return Got;
  }
  if ((Next - LogStart) >= (uint64_t)Got) {
    return 0u;
  }
  return Got - (size_t)(Next - LogStart);
}

/* 逐帧读数行里“没有作业完成行”这一句的取舍。驱动只为设备启动之后的前 64 个作业写完成行，完成行也不参与判据，
   因此这一句只是判读用的说明；本帧没有读过内核日志时不能写它——那时不知道驱动有没有写完成行。单测直接调这一份。
   JobFound 非 0 时完成行在手上，按有完成行记；JobSearched 为 0 时本帧没有读日志，不写这一句。 */
static inline const char *
VpJobNote (int JobFound, int JobSearched)
{
  if (JobFound != 0) {
    return "";
  }
  return (JobSearched != 0) ? " (no job done line)" : "";
}

/* ---- 找一段没有映射的 GPU 虚拟地址（各故障组共用一份） ---------------------------------------------------- */

#include "../../../driver/rk3588gpu_wddm.h"   /* 0xE02 PT_WALK 的出参 rkgpu_pt_walk_out 与 RKGPU_PT_WALK_F_* */

/* 从上限下方第一个 2 MiB 起向下逐个试，最多试这么多个。 */
#define VP_UNMAPPED_STEP   0x200000ull
#define VP_UNMAPPED_TRIES  64u

/* 0xE02 一次出参的判读。 */
#define VP_PT_MAPPED    1
#define VP_PT_UNMAPPED  0
#define VP_PT_UNKNOWN   (-1)

/* LPAE 描述符的低 2 位：bit0 为 0 是无效项；1 是上级的块描述符（整段已映射）；3 是表或叶级页描述符。 */
#define VP_PT_DESC_VALID   0x1ull

/* 判读一次 0xE02 的出参：这一页是否有映射。
   - 不知道根表（flags 没有 F_ROOT 或 levels 为 0）：驱动没有走表，出参只说明"根未知"，不说明没有映射。进程
     第一次有映射执行之前就是这样，因此判"不能判定"。
   - 某一级表读失败（F_READ_FAIL）、地址在本进程预留区（F_IN_RESV，那段由内核自己映射）：不能判定。
   - 叶描述符有效（F_MAPPED）：有映射。
   - 走表停在上级（levels 1～3）而最后读到的描述符 bit0 为 1：那是块描述符，整段已映射。
   - 其余（最后读到的描述符无效，或叶级页描述符无效）：没有映射，作业访问它会出页错误。 */
static inline int
VpPtJudge (const rkgpu_pt_walk_out *Out)
{
  uint32_t Lv = Out->levels;

  if (((Out->flags & RKGPU_PT_WALK_F_ROOT) == 0u) || (Lv == 0u) || (Lv > RKGPU_PT_WALK_LEVELS)) {
    return VP_PT_UNKNOWN;
  }
  if ((Out->flags & (RKGPU_PT_WALK_F_READ_FAIL | RKGPU_PT_WALK_F_IN_RESV)) != 0u) {
    return VP_PT_UNKNOWN;
  }
  if ((Out->flags & RKGPU_PT_WALK_F_MAPPED) != 0u) {
    return VP_PT_MAPPED;
  }
  if ((Lv < RKGPU_PT_WALK_LEVELS) && ((Out->desc[Lv - 1u] & VP_PT_DESC_VALID) != 0u)) {
    return VP_PT_MAPPED;
  }
  return VP_PT_UNMAPPED;
}

/* 走一个地址：返回 1 = 读到（Out 已填）；0 = 0xE02 发不出去或出参太短。设备段传 Escape，单测传一张模拟表。 */
typedef int (*VP_PT_WALK_FN) (void *Ctx, uint64_t Va, rkgpu_pt_walk_out *Out);

/* VpUnmappedScan 的结论。 */
#define VP_UNMAPPED_FOUND      1   /* 找到，Bad 是这个地址 */
#define VP_UNMAPPED_NO_ROOM    2   /* MinAddress 不低于上限，映射范围是空的 */
#define VP_UNMAPPED_NO_WALK    3   /* 0xE02 发不出去（管理级码，没有提升权限时如此），停在 LastVa */
#define VP_UNMAPPED_EXHAUSTED  4   /* 试完了，没有一个能判"没有映射" */

typedef struct {
  int               Result;     /* VP_UNMAPPED_* */
  uint64_t          Bad;        /* 找到的地址；没找到为 0 */
  uint64_t          LastVa;     /* 最后一次试的地址 */
  rkgpu_pt_walk_out Last;       /* 最后一次读到的出参（找到时就是那个地址的出参） */
  uint32_t          Tried;      /* 读到出参的地址数 */
  uint32_t          Mapped;     /* 其中判"有映射"的个数 */
  uint32_t          Unknown;    /* 其中判"不能判定"的个数 */
} VP_UNMAPPED_SCAN;

/* 在 [MinAddress, Top) 里从 Top 下方第一个 2 MiB 起向下按 2 MiB 找一个 VpPtJudge 判"没有映射"的地址。
   "不能判定"的地址不选，接着试下一个；0xE02 发不出去时停（后面的地址同样发不出去）。各组要在本进程的
   全部块映射、驻留并核对过页表之后再调它：根表在本进程第一次有映射执行之后才知道，之前每个地址都是
   "不能判定"。返回 1 = 找到。 */
static inline int
VpUnmappedScan (VP_PT_WALK_FN Walk, void *Ctx, uint64_t MinAddress, uint64_t Top, VP_UNMAPPED_SCAN *S)
{
  uint64_t Cand;
  uint32_t Try;

  memset(S, 0, sizeof(*S));
  if ((Top < VP_UNMAPPED_STEP) || (MinAddress > Top - VP_UNMAPPED_STEP)) {
    S->Result = VP_UNMAPPED_NO_ROOM;
    return 0;
  }
  Cand = (Top - VP_UNMAPPED_STEP) & ~(VP_UNMAPPED_STEP - 1u);
  for (Try = 0u; (Try < VP_UNMAPPED_TRIES) && (Cand >= MinAddress); Try++) {
    int J;

    S->LastVa = Cand;
    if (Walk(Ctx, Cand, &S->Last) == 0) {
      S->Result = VP_UNMAPPED_NO_WALK;
      return 0;
    }
    S->Tried++;
    J = VpPtJudge(&S->Last);
    if (J == VP_PT_UNMAPPED) {
      S->Bad = Cand;
      S->Result = VP_UNMAPPED_FOUND;
      return 1;
    }
    if (J == VP_PT_MAPPED) {
      S->Mapped++;
    } else {
      S->Unknown++;
    }
    if (Cand < VP_UNMAPPED_STEP) {
      break;
    }
    Cand -= VP_UNMAPPED_STEP;
  }
  S->Result = VP_UNMAPPED_EXHAUSTED;
  return 0;
}

/* ---- -etwfault 的纯逻辑（参数裁决、越页短输出的地址规划、坏 slice_type 的单字节构造） ---------------------- */

/* 用例 A 的一页与地址上限：亮度首地址必须按 256 字节对齐（4 KiB 页对齐满足它）；紧邻的下一页没有映射。 */
#define VP_ETWF_PAGE   0x1000ull
#define VP_ETWF_TOP    0xFFE00000ull
#define VP_ETWF_ALIGN  256u

/* -etwfault 的开关裁决：与 -fault 互斥（两者验的受理方式相反：一个要靠提交入口拒收原因码 12 与 reg32 下限，
   一个要真实中断），也不与任何别的组或只对别的组有效的选项同给（两处真实故障各要一次单元复位与一次设备重建）。
   Fault、EtwFault 是 -fault、-etwfault 是否给出，Other 是别的组、开关或只对别的组有效的选项是否给出。
   返回 1 = 可以运行；0 = 拒绝，*Why 写原因（静态文本，调用方打印）。纯函数，单测在 vdecprobe_test_probe.c。 */
static inline int
VpEtwFaultGate (int Fault, int EtwFault, int Other, const char **Why)
{
  if (EtwFault == 0) {
    return 1;
  }
  if (Fault != 0) {
    *Why = "-etwfault and -fault are mutually exclusive: -fault verifies the submit check (reason 12) and the reg32 "
           "floor, -etwfault injects a real IOMMU write page fault and a hardware watchdog timeout; give one";
    return 0;
  }
  if (Other != 0) {
    *Why = "-etwfault runs alone: it produces one real IOMMU write page fault and one hardware watchdog timeout, "
           "each followed by the driver's own engine reset (node 1 only) and a device rebuild; give no other test "
           "group or switch";
    return 0;
  }
  return 1;
}

/* 越页短输出的地址规划（用例 A）：Short 是一页驻留块的 GPU 地址，First 是它的 0xE02 走表出参，Next 是
   Short + 4 KiB 的出参。要求三件：地址按 4 KiB 对齐（同时满足单元对亮度地址的 256 字节对齐）；首地址所在页
   判"有映射"（驱动的提交核对只看写表里地址的首地址那一页，因此这一笔能过全部入口检查）；紧邻的下一页判
   "没有映射"（单元写到这一页之外时才会出真实的 IOMMU 写页错）。两个判定都取 VpPtJudge 的结论，不按 flags
   的位自己猜。返回 1 = 可用；0 = 不可用，Why 写原因。纯函数，单测在 vdecprobe_test_probe.c。 */
static inline int
VpEtwFaultShortPlan (uint64_t Short, const rkgpu_pt_walk_out *First, const rkgpu_pt_walk_out *Next,
                     char *Why, size_t WhyCap)
{
  int F;
  int N;

  if ((Short % VP_ETWF_PAGE) != 0u) {
    snprintf(Why, WhyCap, "the short output page 0x%llX is not 4 KiB aligned (the unit wants 256 bytes, a page is "
             "stronger)", (unsigned long long)Short);
    return 0;
  }
  if ((Short + VP_ETWF_PAGE) >= VP_ETWF_TOP) {
    snprintf(Why, WhyCap, "the page above the short output 0x%llX does not fit below 0x%llX",
             (unsigned long long)Short, (unsigned long long)VP_ETWF_TOP);
    return 0;
  }
  F = VpPtJudge(First);
  if (F != VP_PT_MAPPED) {
    snprintf(Why, WhyCap, "the short output page 0x%llX is not judged mapped by the 0xE02 walk (judged %d: 1 = mapped, "
             "0 = unmapped, -1 = cannot be judged)", (unsigned long long)Short, F);
    return 0;
  }
  N = VpPtJudge(Next);
  if (N != VP_PT_UNMAPPED) {
    snprintf(Why, WhyCap, "the page after the short output, 0x%llX, is not judged unmapped by the 0xE02 walk "
             "(judged %d: 1 = mapped, 0 = unmapped, -1 = cannot be judged)", (unsigned long long)(Short + VP_ETWF_PAGE),
             N);
    return 0;
  }
  return 1;
}

/* 坏 slice_type 的单字节构造（用例 B）：码流按 Annex B 找 IDR 片的起始码与 NAL 头 00 00 01 65，把它后面
   那一个字节（slice header 的首字节）从 0x88（first_mb_in_slice 0 加 slice_type 7）改成 0x8B（slice_type 10，
   没有定义）。Dst 由调用方给、长度与 Src 相同：成功时先整份拷过去再改这一个字节，其余字节不变。
   返回 1 = 找到并改好（*Offset、*Old、*New 已填）；0 = 没有找到 IDR 片、或那个字节不是 0x88，Why 写原因。
   纯函数，单测在 vdecprobe_test_probe.c。 */
static inline int
VpEtwFaultBadSlice (const uint8_t *Src, uint32_t Bytes, uint8_t *Dst, uint32_t *Offset, uint8_t *Old, uint8_t *New,
                    char *Why, size_t WhyCap)
{
  uint32_t I;
  uint32_t At;

  *Offset = 0u;
  *Old = 0u;
  *New = 0u;
  if (Bytes < 5u) {
    snprintf(Why, WhyCap, "the frame has %u byte(s): too short for 00 00 01 65 followed by a slice header",
             (unsigned)Bytes);
    return 0;
  }
  for (I = 0u; (I + 5u) <= Bytes; I++) {
    if ((Src[I] == 0x00u) && (Src[I + 1u] == 0x00u) && (Src[I + 2u] == 0x01u) && (Src[I + 3u] == 0x65u)) {
      break;
    }
  }
  if ((I + 5u) > Bytes) {
    snprintf(Why, WhyCap, "no 00 00 01 65 (an IDR slice NAL) in the %u byte(s) of the frame", (unsigned)Bytes);
    return 0;
  }
  At = I + 4u;
  *Offset = At;
  *Old = Src[At];
  if (Src[At] != 0x88u) {
    snprintf(Why, WhyCap, "the slice header byte at offset %u is 0x%02X, want 0x88 (first_mb_in_slice 0 plus "
             "slice_type 7)", (unsigned)At, (unsigned)Src[At]);
    return 0;
  }
  memcpy(Dst, Src, Bytes);
  Dst[At] = 0x8Bu;
  *New = 0x8Bu;
  return 1;
}

/* 从 "0x" 之后读最多 8 位十六进制：日志行里的故障地址与 0x380 读数都是 8 位。返回 1 = 读到至少一位。 */
static inline int
VpEtwFaultHex8 (const char *P, uint32_t *Value)
{
  uint32_t V = 0u;
  uint32_t N = 0u;
  uint32_t D;

  while (N < 8u) {
    if ((*P >= '0') && (*P <= '9')) {
      D = (uint32_t)(*P - '0');
    } else if ((*P >= 'a') && (*P <= 'f')) {
      D = (uint32_t)(*P - 'a') + 10u;
    } else if ((*P >= 'A') && (*P <= 'F')) {
      D = (uint32_t)(*P - 'A') + 10u;
    } else {
      break;
    }
    V = (V << 4) | D;
    P++;
    N++;
  }
  if (N == 0u) {
    return 0;
  }
  *Value = V;
  return 1;
}

/* 页错误行里的故障地址与读写方向："vdec: page fault group N addr 0x%08x write|read (STATUS ...): pid ..."。
   返回 1 = 地址读到；*Write 为 1 表示写访问。纯函数，单测在 vdecprobe_test_probe.c。 */
static inline int
VpEtwFaultFaultLine (const char *Line, uint32_t *Iova, int *Write)
{
  const char *P = strstr(Line, " addr 0x");

  if (P == NULL) {
    return 0;
  }
  if (VpEtwFaultHex8(P + 8, Iova) == 0) {
    return 0;
  }
  *Write = (strstr(Line, " write (STATUS") != NULL) ? 1 : 0;
  return 1;
}

/* 作业失败行的判定名与 0x380 读数："vdec: job N failed (fail|timeout): pid ..., 0x380 = 0x%08x, ..."。
   返回 1 = 判定名与读数都读到；Verdict 是括号里的名字。纯函数，单测在 vdecprobe_test_probe.c。 */
static inline int
VpEtwFaultFailLine (const char *Line, char *Verdict, size_t VerdictCap, uint32_t *Status)
{
  const char *L = strstr(Line, " failed (");
  const char *R = (L != NULL) ? strchr(L + 9, ')') : NULL;
  const char *S = strstr(Line, "0x380 = 0x");
  size_t      Len;

  Verdict[0] = '\0';
  if ((L == NULL) || (R == NULL) || (S == NULL)) {
    return 0;
  }
  Len = (size_t)(R - (L + 9));
  if (Len >= VerdictCap) {
    Len = VerdictCap - 1u;
  }
  memcpy(Verdict, L + 9, Len);
  Verdict[Len] = '\0';
  return VpEtwFaultHex8(S + 11, Status);
}

/* 行里 "job N" 的作业号："vdec: job N failed (…)" 与 "… job N hardware timeout ownership: …" 同一写法。返回 1 =
   读到十进制作业号。纯函数，单测在 vdecprobe_test_probe.c。 */
static inline int
VpEtwFaultJobNo (const char *Line, uint32_t *Fence)
{
  const char *J = strstr(Line, "job ");
  const char *P;
  uint64_t    V = 0u;
  uint32_t    N = 0u;

  if (J == NULL) {
    return 0;
  }
  for (P = J + 4; (*P >= '0') && (*P <= '9'); P++) {
    V = V * 10u + (uint32_t)(*P - '0');
    N++;
  }
  if ((N == 0u) || (V > 0xFFFFFFFFu)) {
    return 0;
  }
  *Fence = (uint32_t)V;
  return 1;
}

/* 硬件超时归属行的读数："vdec: engine E (node N): job F hardware timeout ownership: X us since the start bit ..."。
   返回 1 = job 号是 Fence，X 已读进 *Us（微秒）。纯函数，单测在 vdecprobe_test_probe.c。 */static inline int
VpEtwFaultTmoUs (const char *Line, uint32_t Fence, uint64_t *Us)
{
  const char *J = strstr(Line, "job ");
  const char *O = strstr(Line, "hardware timeout ownership: ");
  const char *P;
  uint64_t    Job = 0u;
  uint64_t    V = 0u;
  uint32_t    N = 0u;

  if ((J == NULL) || (O == NULL)) {
    return 0;
  }
  for (P = J + 4; (*P >= '0') && (*P <= '9'); P++) {
    Job = Job * 10u + (uint32_t)(*P - '0');
    N++;
  }
  if ((N == 0u) || (Job != (uint64_t)Fence)) {
    return 0;
  }
  N = 0u;
  for (P = O + strlen("hardware timeout ownership: "); (*P >= '0') && (*P <= '9'); P++) {
    V = V * 10u + (uint32_t)(*P - '0');
    N++;
  }
  if (N == 0u) {
    return 0;
  }
  *Us = V;
  return 1;
}

#endif /* VDECPROBE_JUDGE_H */

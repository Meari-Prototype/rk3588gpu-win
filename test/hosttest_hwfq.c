// hosttest_hwfq.c：硬件翻转队列纯函数的主机自测——CAP 声明、SUB 到时与提交、EXEC 帧开始时的选择、
// LOG 翻页日志、LATE 已显示一笔晚在哪一侧、RPT 完成上报、CAN 取消；整卡复位一节核对显示一段的调用次序。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DSP-SCAN-HWFQ
//
// 用驱动同一份 driver\dispout_hwfq_calc.c 与 dispout_hwfq.h 在 x64 用户态编译运行。整卡复位一节不调纯函数，运行时读
// driver\ddi_tdr.c（两个超时恢复 DDI 各调一次显示门面）与 driver\dispout_core.c（门面 RkgDispTdrReset / RkgDispTdrRestart
// 里的调用次序）的源文本（路径按 __FILE__ 推出），所以要在仓库的工作树里运行。
// 时刻的单位是 KeQueryPerformanceCounter 的计数（纯函数的时间参数用 RKG_HWFQ_QPC 写明这一点），频率取开发板实测的
// 24 MHz，所以 1 ms 是 24000 个计数；1080p60 一帧 400000 个计数，另一组 898 帧 14.94 秒折成 399287（14.94 / 898 × 24 MHz，向下取整）。目标的算法见 docs/display/scanout/hw-flip-queue/design.md 与 driver/dispout_hwfq_calc.c；期望值按这些输入由算法推出。
// 编号取开发板实测的 1、2、3 与 53；"已声明、队列空"的入参取开发板原文的 target flip time 0 与 duration 0。
// 用法：hosttest_hwfq.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；
// 退出码 = 失败条数。
// 编译（MSVC x64，见 test\run-disp.ps1）：cl /W4 /WX /utf-8 /I ..\driver hosttest_hwfq.c
//   ..\driver\dispout_hwfq_calc.c
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dispout_hwfq.h"

// 纯函数的时间参数用 RKG_HWFQ_QPC（只含一个 64 位成员，写明单位是 KeQueryPerformanceCounter 的计数）：
// 单测里把裸计数写成 Q(...)，逐条核对时一眼看得到哪几项是同一把尺子。
#define Q(Count) RkgHwfqQpc(Count)

// ---- 检查与分节小计（骨架同 hosttest_ctm.c） -------------------------------------------------------------------------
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
    snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-20s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

static int
NameIs (const char *Got, const char *Want)
{
  return strcmp(Got, Want) == 0;
}

// =====================================================================================================================
// DSP-SCAN-HWFQ-CAP 能力与握手
// =====================================================================================================================
static void
TestDeclare (void)
{
  uint32_t Reason = 0xFFu;
  uint32_t Invalid = 0xFFu;

  Section("DSP-SCAN-HWFQ-CAP");

  // 全部成立：MaxHwQueuedFlips 报 8。
  Check(RkgHwfqCalcDeclare(30u, 1u, 1u, 1u, 1u, 1u, 1u, &Reason) == RKG_HWFQ_DEPTH && Reason == RKG_HWFQ_DECLARE_NONE,
        "level 3.0, switch 1, hardware scheduling, os allows, mpo caps, display context, ready -> 8, no reason");
  Check(NameIs(RkgHwfqCalcDeclareName(Reason), "declared"), "reason name of a declared adapter is \"declared\"");

  // 本模块就绪位为 0：仍然不声明。
  Check(RkgHwfqCalcDeclare(30u, 1u, 1u, 1u, 1u, 1u, 0u, &Reason) == 0u &&
            NameIs(RkgHwfqCalcDeclareName(Reason), "not ready"),
        "ready 0 -> 0, \"not ready\"");

  // 每一项单独不成立时给出对应的原因，次序按级别、开关、硬件调度、系统放行、多平面、上下文、就绪。
  Check(RkgHwfqCalcDeclare(29u, 1u, 1u, 1u, 1u, 1u, 1u, &Reason) == 0u &&
            NameIs(RkgHwfqCalcDeclareName(Reason), "level below 3.0"),
        "level 2.9 -> 0, \"level below 3.0\"");
  Check(RkgHwfqCalcDeclare(30u, 0u, 1u, 1u, 1u, 1u, 1u, &Reason) == 0u &&
            NameIs(RkgHwfqCalcDeclareName(Reason), "switch off"),
        "switch 0 -> 0, \"switch off\"");
  Check(RkgHwfqCalcDeclare(30u, 1u, 0u, 1u, 1u, 1u, 1u, &Reason) == 0u &&
            NameIs(RkgHwfqCalcDeclareName(Reason), "hardware scheduling not active"),
        "hardware scheduling inactive -> 0, \"hardware scheduling not active\"");
  Check(RkgHwfqCalcDeclare(30u, 1u, 1u, 0u, 1u, 1u, 1u, &Reason) == 0u &&
            NameIs(RkgHwfqCalcDeclareName(Reason), "os does not allow HWFLIPQUEUE"),
        "os does not allow HWFLIPQUEUE -> 0, its reason");
  Check(RkgHwfqCalcDeclare(30u, 1u, 1u, 1u, 0u, 1u, 1u, &Reason) == 0u &&
            NameIs(RkgHwfqCalcDeclareName(Reason), "no multiplane overlay caps"),
        "mpo caps off -> 0, \"no multiplane overlay caps\"");
  Check(RkgHwfqCalcDeclare(30u, 1u, 1u, 1u, 1u, 0u, 1u, &Reason) == 0u &&
            NameIs(RkgHwfqCalcDeclareName(Reason), "no display context"),
        "no display context -> 0, \"no display context\"");

  // 开关读成 2：先经规范化得 0 并置 Invalid，再据此判不声明。
  Check(RkgHwfqCalcSwitch(1u, 2u, &Invalid) == 0u && Invalid == 1u, "switch value 2 is not 1: normalized to 0, Invalid set");
  Check(RkgHwfqCalcDeclare(30u, RkgHwfqCalcSwitch(1u, 2u, NULL), 1u, 1u, 1u, 1u, 1u, &Reason) == 0u &&
            NameIs(RkgHwfqCalcDeclareName(Reason), "switch off"),
        "switch 2 -> 0 and \"switch off\"");
  Check(RkgHwfqCalcSwitch(0u, 1u, &Invalid) == 0u && Invalid == 0u, "absent switch reads as 0");
  Check(RkgHwfqCalcSwitch(1u, 0u, &Invalid) == 0u, "switch 0 reads as 0");
  Check(RkgHwfqCalcSwitch(1u, 1u, &Invalid) == 1u && Invalid == 0u, "switch 1 reads as 1");

  // 挂表：只有 3.0 档且开关为 1 才挂五个 DDI。
  Check(RkgHwfqCalcHook(30u, 1u) == 1u && RkgHwfqCalcHook(30u, 0u) == 0u && RkgHwfqCalcHook(29u, 1u) == 0u,
        "hook: level 3.0 switch 1 -> 1, switch 0 -> 0, level 2.9 -> 0");
}

// =====================================================================================================================
// DSP-SCAN-HWFQ-SUB 提交与入队：下一次帧起点、到时、简单判定、入口的判定
// =====================================================================================================================
static void
TestNextFsAndDue (void)
{
  const uint64_t F0 = 1000000000ull;
  const uint64_t Period = 400000ull;          // 1080p60 在 24 MHz 下的一帧
  const uint64_t Board = 399287ull;           // 开发板实测：898 帧 14.94 秒
  RKG_HWFQ_QPC Next;

  Next.Count = 0xFFFFu;

  Section("DSP-SCAN-HWFQ-SUB");

  // S1：系统按间隔 1 算出的目标，落在下一次帧起点之前。
  Check(RkgHwfqCalcNextFs(Q(F0), Q(Period), Q(F0 + 100000ull), &Next) == RKG_HWFQ_KNOWN &&
            Next.Count == F0 + 400000ull,
        "S1 next frame start is 1000400000");
  Check(RkgHwfqCalcDue(Q(1000200000ull), Q(F0), Q(Period), Q(F0 + 100000ull)) == 1u,
        "S1 target 1000200000 is due");
  // S2：间隔 2 的目标 1000600000，超过下一次帧起点。
  Check(RkgHwfqCalcDue(Q(1000600000ull), Q(F0), Q(Period), Q(F0 + 100000ull)) == 0u,
        "S2 target 1000600000 is not due");
  // S3、S4：目标正好等于下一次帧起点与时到边界之后一格。
  Check(RkgHwfqCalcDue(Q(1000400000ull), Q(F0), Q(Period), Q(F0 + 100000ull)) == 1u,
        "S3 target == next frame start is due");
  Check(RkgHwfqCalcDue(Q(1000400001ull), Q(F0), Q(Period), Q(F0 + 100000ull)) == 0u,
        "S4 target == next frame start + 1 is not due");

  // S5、S6：帧长未知时按现在判。
  Check(RkgHwfqCalcNextFs(Q(0ull), Q(0ull), Q(F0 + 100000ull), &Next) == RKG_HWFQ_UNKNOWN &&
            Next.Count == RKG_HWFQ_TIME_UNKNOWN,
        "S5 frame start unknown: next frame start is unknown");
  Check(RkgHwfqCalcDue(Q(1000050000ull), Q(0ull), Q(0ull), Q(F0 + 100000ull)) == 1u,
        "S5 target <= now is due when the frame period is unknown");
  Check(RkgHwfqCalcDue(Q(1000150000ull), Q(0ull), Q(0ull), Q(F0 + 100000ull)) == 0u,
        "S6 target > now is not due when the frame period is unknown");

  // S7、S8：上一次帧起点落后 3.5 帧，按整帧推到现在之后。
  Check(RkgHwfqCalcNextFs(Q(F0), Q(Period), Q(F0 + 1400000ull), &Next) == RKG_HWFQ_KNOWN &&
            Next.Count == 1001600000ull,
        "S7 three and a half frames behind: next frame start is 1001600000");
  Check(RkgHwfqCalcDue(Q(1001600000ull), Q(F0), Q(Period), Q(F0 + 1400000ull)) == 1u,
        "S7 target 1001600000 is due");
  Check(RkgHwfqCalcDue(Q(1001600001ull), Q(F0), Q(Period), Q(F0 + 1400000ull)) == 0u,
        "S8 target 1001600001 is not due");

  // S9、S10：开发板实测的帧长。
  Check(RkgHwfqCalcNextFs(Q(F0), Q(Board), Q(F0 + 1000ull), &Next) == RKG_HWFQ_KNOWN &&
            Next.Count == 1000399287ull,
        "S9 board period: next frame start is 1000399287");
  Check(RkgHwfqCalcDue(Q(1000199644ull), Q(F0), Q(Board), Q(F0 + 1000ull)) == 1u,
        "S9 target 1000199644 is due");
  Check(RkgHwfqCalcDue(Q(1000598931ull), Q(F0), Q(Board), Q(F0 + 1000ull)) == 0u,
        "S10 target 1000598931 is not due");

  // 相加回绕按未知处理。
  Check(RkgHwfqCalcNextFs(Q(~0ull - 100ull), Q(400000ull), Q(0ull), &Next) == RKG_HWFQ_UNKNOWN &&
            Next.Count == 0ull,
        "a frame start that would wrap around is treated as unknown");
}

static void
TestSubmit (void)
{
  RKG_HWFQ_SUBMIT_IN In;
  RKG_HWFQ_SUBMIT_OUT Out;
  uint32_t I;

  memset(&In, 0, sizeof(In));
  // 复杂翻页而层 1 的队列有 1 项：回重试，要清空全部平面。
  In.Declared = 1u;
  In.TableOk = 1u;
  In.Complex = 1u;
  In.QueueBusy = 1u;
  In.InvolvedEmpty = 0u;
  In.LayerQueued = 1u;
  Check(RkgHwfqCalcSubmit(&In, &Out) == RKG_HWFQ_ACT_RETRY_BUSY && Out.OutputFlags == 0x6u &&
            NameIs(RkgHwfqCalcActionName(Out.Action), "retry busy") &&
            NameIs(RkgHwfqCalcReasonName(Out.Reason), "a plane queue is not empty"),
        "complex flip with a busy plane queue -> retry busy, OutputFlags 0x6");

  // 简单翻页而该层已有 8 项：回重试，只要求清空这一层。
  In.Complex = 0u;
  In.QueueBusy = 1u;
  In.LayerQueued = RKG_HWFQ_DEPTH;
  Check(RkgHwfqCalcSubmit(&In, &Out) == RKG_HWFQ_ACT_RETRY_FULL && Out.OutputFlags == 0x2u &&
            NameIs(RkgHwfqCalcActionName(Out.Action), "retry full"),
        "simple flip with 8 entries on its plane -> retry full, OutputFlags 0x2");

  // 复杂翻页、全部队列空、未到时：入队。
  In.Complex = 1u;
  In.QueueBusy = 0u;
  In.InvolvedEmpty = 1u;
  In.LayerQueued = 0u;
  In.Due = 0u;
  Check(RkgHwfqCalcSubmit(&In, &Out) == RKG_HWFQ_ACT_ENQUEUE && Out.OutputFlags == 0u,
        "complex flip, all queues empty, not due -> enqueue, OutputFlags 0");

  // 简单翻页、该层队列空、到时：连续三个编号都立即执行。
  In.Complex = 0u;
  In.Due = 1u;
  for (I = 1u; I <= 3u; I++) {
    Check(RkgHwfqCalcSubmit(&In, &Out) == RKG_HWFQ_ACT_IMMEDIATE && Out.OutputFlags == 0u,
          "simple flip with present id %u, empty plane queue, due -> immediate", I);
  }

  // 未声明、读不出平面表、冻结：都交本体，不改 OutputFlags 的语义（入口按起点写或不写）。
  In.Declared = 0u;
  In.QueueBusy = 1u;
  In.LayerQueued = RKG_HWFQ_DEPTH;
  In.Due = 0u;
  Check(RkgHwfqCalcSubmit(&In, &Out) == RKG_HWFQ_ACT_PASS_THROUGH &&
            NameIs(RkgHwfqCalcReasonName(Out.Reason), "not declared"),
        "not declared (even with a full queue) -> pass through");
  In.Declared = 1u;
  In.TableOk = 0u;
  Check(RkgHwfqCalcSubmit(&In, &Out) == RKG_HWFQ_ACT_PASS_THROUGH &&
            NameIs(RkgHwfqCalcReasonName(Out.Reason), "plane table not readable"),
        "plane table not readable -> pass through");
  In.TableOk = 1u;
  In.Frozen = 1u;
  Check(RkgHwfqCalcSubmit(&In, &Out) == RKG_HWFQ_ACT_PASS_THROUGH &&
            NameIs(RkgHwfqCalcReasonName(Out.Reason), "frozen"),
        "frozen after a bugcheck -> pass through");

  // 已声明、队列空、开发板原文的 target flip time 0 与 duration 0：立即执行。
  memset(&In, 0, sizeof(In));
  In.Declared = 1u;
  In.TableOk = 1u;
  In.InvolvedEmpty = 1u;
  In.Due = RkgHwfqCalcDue(Q(0ull), Q(1000000000ull), Q(400000ull), Q(1000100000ull));
  Check(In.Due == 1u && RkgHwfqCalcSubmit(&In, &Out) == RKG_HWFQ_ACT_IMMEDIATE && Out.OutputFlags == 0u,
        "declared, empty queue, board target flip time 0 and duration 0 -> immediate");
}

static RKG_HWFQ_PLANE_CFG
MakeCfg (void)
{
  RKG_HWFQ_PLANE_CFG Cfg;

  memset(&Cfg, 0, sizeof(Cfg));
  Cfg.PlaneCount = 1u;
  Cfg.Enabled = 1u;
  Cfg.InputFlags = 0x5u;                      // 开发板原文：平面 0 的 InputFlags 0x5（enabled 1）
  Cfg.SrcRect.Left = 0u;
  Cfg.SrcRect.Top = 0u;
  Cfg.SrcRect.Right = 1920u;
  Cfg.SrcRect.Bottom = 1080u;
  Cfg.DstRect = Cfg.SrcRect;
  Cfg.ClipRect = Cfg.SrcRect;
  Cfg.Rotation = 1u;                          // D3DKMDT_ROTATION_IDENTITY
  Cfg.Blend = 0u;
  Cfg.ColorSpaceType = 0u;
  Cfg.StretchQuality = 0u;
  Cfg.AllocId = 7u;
  Cfg.AllocWidth = 1920u;
  Cfg.AllocHeight = 1080u;
  Cfg.AllocPitch = 1920u * 4u;
  Cfg.AllocFormat = 28u;                      // DXGI_FORMAT_B8G8R8A8_UNORM
  Cfg.AllocLayout = 0u;
  Cfg.Duration = 0u;
  return Cfg;
}

static void
TestSimple (void)
{
  RKG_HWFQ_PLANE_CFG Prev = MakeCfg();
  RKG_HWFQ_PLANE_CFG Cur = MakeCfg();

  // 只换分配（形状相同）：仍是简单翻页。
  Cur.AllocId = 8u;
  Check(RkgHwfqCalcSimple(&Prev, &Cur) == 1u, "only the allocation changes (same shape) -> simple");

  // 这一层上一次是复杂调用（平面数 2）时只比这一层的配置：形状相同仍是简单翻页。
  Prev.PlaneCount = 2u;
  Check(RkgHwfqCalcSimple(&Prev, &Cur) == 1u,
        "the previous call had two planes but this layer's configuration is unchanged -> simple");
  Prev.PlaneCount = 1u;

  // 改 DstRect、改格式、带 HDR 元数据、Duration 变化、平面数 0：都不是简单翻页。
  Cur = Prev;
  Cur.DstRect.Right = 1280u;
  Check(RkgHwfqCalcSimple(&Prev, &Cur) == 0u, "DstRect changes -> not simple");
  Cur = Prev;
  Cur.AllocFormat = 87u;
  Check(RkgHwfqCalcSimple(&Prev, &Cur) == 0u, "allocation format changes -> not simple");
  Cur = Prev;
  Cur.HdrMetaData = 1u;
  Check(RkgHwfqCalcSimple(&Prev, &Cur) == 0u, "HDR metadata present -> not simple");
  Cur = Prev;
  Cur.Duration = 16666u;
  Check(RkgHwfqCalcSimple(&Prev, &Cur) == 0u, "Duration changes -> not simple");
  Cur = Prev;
  Cur.PlaneCount = 0u;
  Check(RkgHwfqCalcSimple(&Prev, &Cur) == 0u, "zero planes (disabling the plane) -> not simple");
  Check(RkgHwfqCalcSimple(NULL, &Prev) == 0u && RkgHwfqCalcSimple(&Prev, NULL) == 0u,
        "a missing configuration is not simple");
}

// =====================================================================================================================
// DSP-SCAN-HWFQ-SUB 提交与入队
// =====================================================================================================================
static void
TestSnap (void)
{
  RKG_HWFQ_SNAP      Snap;
  RKG_HWFQ_SNAP      Kept;
  RKG_HWFQ_PLANE_CFG Cfg;
  uint32_t           I;

  // 开发板实测形状的一次第 3 版调用：3 个平面、合成后参数与 28 字节的 HDR10 元数据都非空。1920x1080、平面的
  // InputFlags 0x5（enabled 1）、Rotation 1、AllocFormat 28（B8G8R8A8_UNORM）都取自开发板原文；编号取实测的 53
  // （层 0）与同一序列的 2、1。脏矩形给上非 0 的原值：快照要把它们清掉。
  memset(&Snap, 0, sizeof(Snap));
  Snap.TargetFlipTime = 1000400000ull;
  Snap.Source = 0u;
  Snap.InputFlags = 0u;
  Snap.PlaneCount = 3u;
  Snap.Duration = 0u;
  Snap.PostValid = 1u;
  Snap.Post.Flags = 0x1u;
  Snap.Post.SrcRect.Left = 0u;
  Snap.Post.SrcRect.Top = 0u;
  Snap.Post.SrcRect.Right = 1920u;
  Snap.Post.SrcRect.Bottom = 1080u;
  Snap.Post.DstRect = Snap.Post.SrcRect;
  Snap.Post.Rotation = 1u;
  Snap.HdrValid = 1u;
  Snap.Hdr.Type = 1u;                          // D3DDDI_HDR_METADATA_TYPE_HDR10
  Snap.Hdr.Size = 28u;
  for (I = 0u; I < 28u; I++) {
    Snap.Hdr.Bytes[I] = (uint8_t)(I + 1u);
  }
  for (I = 0u; I < 3u; I++) {
    static const uint64_t Id[3] = { 53ull, 2ull, 1ull };

    Snap.Plane[I].LayerIndex = I;
    Snap.Plane[I].PresentId = Id[I];
    Snap.Plane[I].InputFlags = 0x5u;
    Snap.Plane[I].MaxImmediateFlipLine = 0xFFFFFFFFu;
    Snap.Plane[I].ContextCount = 2u;           // 原值 2：本体只看"不小于 1 与第 0 项"，重建时写成 1
    Snap.Plane[I].CtxValid = 1u;
    Snap.Plane[I].Ctx.hContext = 0x1111u;
    Snap.Plane[I].Ctx.hAllocation = 0x2222u;
    Snap.Plane[I].Ctx.SegmentId = 2u;
    Snap.Plane[I].Ctx.SegmentAddress = 0xD5A78000ull;
    Snap.Plane[I].Attr.Flags = 0u;
    Snap.Plane[I].Attr.SrcRect.Left = 0u;
    Snap.Plane[I].Attr.SrcRect.Top = 0u;
    Snap.Plane[I].Attr.SrcRect.Right = 1920u;
    Snap.Plane[I].Attr.SrcRect.Bottom = 1080u;
    Snap.Plane[I].Attr.DstRect = Snap.Plane[I].Attr.SrcRect;
    Snap.Plane[I].Attr.ClipRect = Snap.Plane[I].Attr.SrcRect;
    Snap.Plane[I].Attr.Rotation = 1u;
    Snap.Plane[I].Attr.DirtyRectCnt = 4u;
    Snap.Plane[I].Attr.DirtyRects = 0x1234u;
    Snap.Plane[I].AllocValid = 1u;
    Snap.Plane[I].AllocId = 7u;
    Snap.Plane[I].AllocWidth = 1920u;
    Snap.Plane[I].AllocHeight = 1080u;
    Snap.Plane[I].AllocPitch = 1920u * 4u;
    Snap.Plane[I].AllocFormat = 28u;
    Snap.Plane[I].AllocLayout = 0u;
  }
  Check(RkgHwfqCalcSnapTake(&Snap) == 1u,
        "three planes, post composition and 28-byte HDR metadata fit the snapshot");
  Check(Snap.Plane[0].Attr.DirtyRectCnt == 0u && Snap.Plane[2].Attr.DirtyRects == 0u,
        "the dirty rects are not kept: count 0 and pointer 0 (the body does not read them)");
  Check(Snap.Hdr.Size == 28u && Snap.Hdr.Bytes[27] == 28u, "the 28 bytes of HDR metadata are kept as they were");

  // 重建：只有 ContextCount 按本体的用法改写，其余字段逐字节不变。
  Kept = Snap;
  Check(RkgHwfqCalcSnapBuild(&Snap) == 1u, "the snapshot rebuilds into one call");
  Check(Snap.Plane[0].ContextCount == 1u && Snap.Plane[1].ContextCount == 1u,
        "the rebuilt context count is 1 where the context data is present");
  Snap.Plane[0].ContextCount = Kept.Plane[0].ContextCount;
  Snap.Plane[1].ContextCount = Kept.Plane[1].ContextCount;
  Snap.Plane[2].ContextCount = Kept.Plane[2].ContextCount;
  Check(memcmp(&Kept, &Snap, sizeof(Snap)) == 0, "every other field of the rebuilt call is the value that was queued");
  Check(Snap.Plane[0].PresentId == 53ull && Snap.Plane[2].PresentId == 1ull,
        "the present ids stay 64-bit: 53 and 1");
  Check(Snap.Post.SrcRect.Right == 1920u && Snap.Post.Rotation == 1u, "the post composition survives the rebuild");
  Check(Snap.Plane[2].Attr.ClipRect.Bottom == 1080u && Snap.Plane[2].AllocFormat == 28u,
        "the plane attributes and the allocation shape survive the rebuild");

  // 没有上下文数据时重建写 0（本体据此判"没有上下文"）。
  Snap.Plane[0].CtxValid = 0u;
  (void)RkgHwfqCalcSnapBuild(&Snap);
  Check(Snap.Plane[0].ContextCount == 0u, "no context data rebuilds as context count 0");

  // 装不进定长存储的调用：4 个平面、HDR 元数据超过 64 字节。
  Kept.PlaneCount = 4u;
  Check(RkgHwfqCalcSnapTake(&Kept) == 0u, "four planes do not fit: the call goes through the body");
  Kept.PlaneCount = 3u;
  Kept.Hdr.Size = RKG_HWFQ_HDR_MAX + 1u;
  Check(RkgHwfqCalcSnapTake(&Kept) == 0u, "HDR metadata above 64 bytes does not fit");

  // 一层的配置：层 0 的编号 53 的那一份，平面数与存不存在的两项都照调用。
  memset(&Cfg, 0, sizeof(Cfg));
  Check(RkgHwfqCalcSnapCfg(&Snap, 0u, &Cfg) == 1u && Cfg.PlaneCount == 3u && Cfg.Enabled == 1u &&
            Cfg.InputFlags == 0x5u && Cfg.AttrFlags == 0u && Cfg.SrcRect.Right == 1920u && Cfg.Rotation == 1u &&
            Cfg.AllocWidth == 1920u && Cfg.AllocPitch == 1920u * 4u && Cfg.AllocFormat == 28u &&
            Cfg.PostComposition == 1u && Cfg.HdrMetaData == 1u,
        "the configuration of layer 0 is taken from the plane with present id 53");
  Check(RkgHwfqCalcSnapCfg(&Snap, 3u, &Cfg) == 0u, "layer 3 is not in the snapshot");
  Snap.PlaneCount = 0u;
  Check(RkgHwfqCalcSnapCfg(&Snap, 0u, &Cfg) == 0u,
        "a call that closes every plane has no per-layer configuration");
}

// =====================================================================================================================
// DSP-SCAN-HWFQ-EXEC 帧开始时的选择
// =====================================================================================================================
static void
TestSelect (void)
{
  RKG_HWFQ_ITEM Items[4];
  uint32_t Decisions[4];

  Section("DSP-SCAN-HWFQ-EXEC");

  // 层 0 的队首是四项简单翻页。帧开始 1000400000，下一次帧起点 1000800000。
  memset(Items, 0, sizeof(Items));
  Items[0].TargetFlipTime = 999800000ull;
  Items[0].LayerMask = 0x1u;
  Items[0].PresentId[0] = 10u;
  Items[1].TargetFlipTime = 1000200000ull;
  Items[1].LayerMask = 0x1u;
  Items[1].PresentId[0] = 11u;
  Items[2].TargetFlipTime = 1000600000ull;
  Items[2].LayerMask = 0x1u;
  Items[2].PresentId[0] = 12u;
  Items[3].TargetFlipTime = 1001000000ull;
  Items[3].LayerMask = 0x1u;
  Items[3].PresentId[0] = 13u;
  Check(RkgHwfqCalcSelect(Items, 4u, 1000800000ull, 0u, 0u, Decisions) == 1u &&
            Decisions[0] == RKG_HWFQ_DEC_CANCEL && Decisions[1] == RKG_HWFQ_DEC_CANCEL &&
            Decisions[2] == RKG_HWFQ_DEC_REPLAY && Decisions[3] == RKG_HWFQ_DEC_KEEP,
        "at 1000400000: replay 12, cancel 10 and 11, keep 13");
  // 第一帧之后队列里只剩 13；下一次帧开始 1001200000 时回放它。
  Check(RkgHwfqCalcSelect(&Items[3], 1u, 1001200000ull, 0u, 0u, Decisions) == 1u &&
            Decisions[0] == RKG_HWFQ_DEC_REPLAY,
        "at 1000800000 with only 13 left: replay 13");

  // 本源还有未生效的一笔，或冻结：全部保留。
  Check(RkgHwfqCalcSelect(Items, 4u, 1001200000ull, 5u, 0u, Decisions) == 0u &&
            Decisions[0] == RKG_HWFQ_DEC_KEEP && Decisions[3] == RKG_HWFQ_DEC_KEEP,
        "a flip not yet latched (pending tag) -> all keep");
  Check(RkgHwfqCalcSelect(Items, 4u, 1001200000ull, 0u, 1u, Decisions) == 0u &&
            Decisions[2] == RKG_HWFQ_DEC_KEEP && Decisions[3] == RKG_HWFQ_DEC_KEEP,
        "frozen -> all keep");

  // 队首是成组的复杂项（层 0 编号 30、层 1 编号 40），到时。
  memset(Items, 0, sizeof(Items));
  Items[0].TargetFlipTime = 1000400000ull;
  Items[0].LayerMask = 0x3u;
  Items[0].Complex = 1u;
  Items[0].PresentId[0] = 30u;
  Items[0].PresentId[1] = 40u;
  Items[1].TargetFlipTime = 1000400000ull;
  Items[1].LayerMask = 0x1u;
  Items[1].PresentId[0] = 31u;
  Check(RkgHwfqCalcSelect(Items, 2u, 1000800000ull, 0u, 0u, Decisions) == 1u &&
            Decisions[0] == RKG_HWFQ_DEC_REPLAY && Decisions[1] == RKG_HWFQ_DEC_KEEP,
        "complex head is due, layer 1 has nothing behind -> replay only the complex flip");
  Items[2].TargetFlipTime = 1000400000ull;
  Items[2].LayerMask = 0x2u;
  Items[2].PresentId[1] = 41u;
  Check(RkgHwfqCalcSelect(Items, 3u, 1000800000ull, 0u, 0u, Decisions) == 2u &&
            Decisions[0] == RKG_HWFQ_DEC_CANCEL && Decisions[1] == RKG_HWFQ_DEC_REPLAY &&
            Decisions[2] == RKG_HWFQ_DEC_REPLAY,
        "complex head is due, every plane has something behind -> cancel the group, replay 31 and 41");

  // ---- 生效记账写哪几条日志 ----
  {
    const uint64_t Ids[3] = { 53ull, 7ull, 0ull };     // 开发板实测的编号 53；层 2 没有编号
    RKG_HWFQ_LOG_RET List[3];
    uint64_t         One[3] = { 0ull, 0ull, 0ull };

    memset(List, 0, sizeof(List));
    Check(RkgHwfqCalcRetire(0x3u, Ids, 1u, 1000400000ull, List, 3u) == 2u &&
              List[0].Layer == 0u && List[0].PresentId == 53ull && List[0].Timestamp == 1000400000ull &&
              List[1].Layer == 1u && List[1].PresentId == 7ull && List[1].Timestamp == 1000400000ull,
          "layers 0x3, ids 53 and 7, port confirmed -> two shown entries at the frame start");
    Check(RkgHwfqCalcRetire(0x3u, Ids, 0u, 1000400000ull, List, 3u) == 2u && List[0].Timestamp == 0ull &&
              List[1].Timestamp == 0ull,
          "layers 0x3, ids 53 and 7, no port confirmed -> two cancelled entries");
    Check(RkgHwfqCalcRetire(0x7u, Ids, 1u, 1000400000ull, List, 3u) == 2u,
          "layer 2 has present id 0 -> it is not written");
    Check(RkgHwfqCalcRetire(0x3u, Ids, 1u, 1000400000ull, List, 1u) == 1u && List[0].Layer == 0u,
          "at most Max entries are listed");
    One[0] = 1ull;
    Check(RkgHwfqCalcRetire(0x1u, One, 0u, 1000400000ull, List, 3u) == 1u && List[0].Layer == 0u &&
              List[0].PresentId == 1ull && List[0].Timestamp == 0ull,
          "an overwritten present id 1 -> one cancelled entry");
    Check(RkgHwfqCalcRetire(0x0u, Ids, 1u, 1000400000ull, List, 3u) == 0u &&
              RkgHwfqCalcRetire(0x3u, NULL, 1u, 1000400000ull, List, 3u) == 0u,
          "no layers or no ids -> no entry");
  }

  // ---- 节拍口 ----
  Check(RkgHwfqCalcPacePort(0x3u, 0x3u, 0x0u) == 0u, "both ports ready -> port 0 paces");
  Check(RkgHwfqCalcPacePort(0x3u, 0x2u, 0x0u) == 1u, "port 0 not ready -> port 1 paces");
  Check(RkgHwfqCalcPacePort(0x3u, 0x3u, 0x2u) == 0u, "port 1 powered off -> port 0 paces");
  Check(RkgHwfqCalcPacePort(0x2u, 0x6u, 0x2u) == RKG_HWFQ_PACE_NONE, "the only target port is powered off -> none");
  Check(RkgHwfqCalcPacePort(0x5u, 0x5u, 0x0u) == 0u, "port 0 comes before target 2");
  Check(RkgHwfqCalcPacePort(0x4u, 0x4u, 0x0u) == 2u, "target 2 only -> vp0 paces");
  Check(RkgHwfqCalcPacePort(0x7u, 0x0u, 0x0u) == RKG_HWFQ_PACE_NONE, "nothing ready -> none");
}

// =====================================================================================================================
// DSP-SCAN-HWFQ-LOG 翻页日志
// =====================================================================================================================
typedef struct _LOG_ENTRY {
  uint32_t PresentId;
  uint64_t PresentTimestamp;
} LOG_ENTRY;

// 内核侧 RkgDispHwfqLogRetire 的记账照纯函数的回答走一遍：写入时填条目、推进下标；丢弃时两种都计 Dropped，
// 释放后的一种另计 Released 并记下最后一条的编号（驱动据此写"缓冲已被释放"的一行）。
typedef struct _LOG_TALLY {
  uint32_t Written;
  uint32_t Dropped;
  uint32_t Released;
  uint64_t LastReleasedId;
} LOG_TALLY;

static uint32_t
LogRetireSim (RKG_HWFQ_LOGRING *Ring, LOG_TALLY *Tally, uint64_t PresentId, uint64_t Timestamp)
{
  uint32_t Index = 0u;
  uint32_t Next = 0u;
  uint32_t Put = RkgHwfqCalcLogPut(Ring, &Index, &Next);

  if (Put == RKG_HWFQ_LOGPUT_WRITE) {
    LOG_ENTRY *Entry = (LOG_ENTRY *)(uintptr_t)Ring->Buffer;

    Entry[Index].PresentId = (uint32_t)PresentId;
    Entry[Index].PresentTimestamp = Timestamp;
    Ring->Index = Next;
    Tally->Written++;
    return Put;
  }
  Tally->Dropped++;
  if (Put == RKG_HWFQ_LOGPUT_RELEASED) {
    Tally->Released++;
    Tally->LastReleasedId = PresentId;
  }
  return Put;
}

static void
TestLog (void)
{
  static const uint32_t Want[4] = { 5u, 2u, 3u, 4u };
  static const uint64_t WantTs[4] = { 105ull, 102ull, 0ull, 104ull };
  LOG_ENTRY Buf[4];
  LOG_ENTRY Empty[1];
  uint32_t Index = 0u;
  uint32_t I;
  uint32_t Reason = 0xFFu;

  Section("DSP-SCAN-HWFQ-LOG");

  // 4 项的缓冲依次写 (1,101)、(2,102)、(3,0)、(4,104)、(5,105)。
  memset(Buf, 0, sizeof(Buf));
  Index = 0u;
  Buf[Index].PresentId = 1u;
  Buf[Index].PresentTimestamp = 101ull;
  Index = RkgHwfqCalcLogNext(Index, 4u);
  Buf[Index].PresentId = 2u;
  Buf[Index].PresentTimestamp = 102ull;
  Index = RkgHwfqCalcLogNext(Index, 4u);
  Buf[Index].PresentId = 3u;
  Buf[Index].PresentTimestamp = 0ull;         // 已取消
  Index = RkgHwfqCalcLogNext(Index, 4u);
  Buf[Index].PresentId = 4u;
  Buf[Index].PresentTimestamp = 104ull;
  Index = RkgHwfqCalcLogNext(Index, 4u);
  Buf[Index].PresentId = 5u;
  Buf[Index].PresentTimestamp = 105ull;
  Index = RkgHwfqCalcLogNext(Index, 4u);
  for (I = 0u; I < 4u; I++) {
    Check(Buf[I].PresentId == Want[I] && Buf[I].PresentTimestamp == WantTs[I],
          "ring entry %u is (%u, %llu)", I, Want[I], (unsigned long long)WantTs[I]);
  }
  Check(Index == 1u, "next free index after 5 writes into 4 entries is 1");

  // 文档的例子：64 项、从 40 起写 3 条，下一个下标 43。
  Index = 40u;
  for (I = 0u; I < 3u; I++) {
    Index = RkgHwfqCalcLogNext(Index, 64u);
  }
  Check(Index == 43u, "64 entries from 40, three entries -> 43");

  // 项数为 0 时下标回 0。
  Check(RkgHwfqCalcLogNext(5u, 0u) == 0u, "no entries -> index 0");

  // 缓冲核对：源 3、层 3、指针空、指针非空项数 0、正常一档。
  Check(RkgHwfqCalcLogBufferCheck(3u, 0u, 64u, 0u, &Reason) == RKG_HWFQ_LOGBUF_REJECT &&
            Reason == RKG_HWFQ_LOGBUF_WHY_SOURCE,
        "source 3 is rejected");
  Check(RkgHwfqCalcLogBufferCheck(0u, 3u, 64u, 0u, &Reason) == RKG_HWFQ_LOGBUF_REJECT &&
            Reason == RKG_HWFQ_LOGBUF_WHY_LAYER,
        "layer 3 is rejected");
  Check(RkgHwfqCalcLogBufferCheck(0u, 0u, 0u, 1u, &Reason) == RKG_HWFQ_LOGBUF_RELEASE &&
            Reason == RKG_HWFQ_LOGBUF_WHY_NONE,
        "a null buffer releases the log");
  Check(RkgHwfqCalcLogBufferCheck(0u, 0u, 0u, 0u, &Reason) == RKG_HWFQ_LOGBUF_REJECT &&
            Reason == RKG_HWFQ_LOGBUF_WHY_ENTRIES,
        "a non-null buffer with 0 entries is rejected");
  Check(RkgHwfqCalcLogBufferCheck(0u, 0u, 64u, 0u, &Reason) == RKG_HWFQ_LOGBUF_ACCEPT &&
            Reason == RKG_HWFQ_LOGBUF_WHY_NONE,
        "source 0 layer 0 with 64 entries is accepted");

  // 项数 1 的缓冲连写两条：下标 0 → 0。
  memset(Empty, 0, sizeof(Empty));
  Index = 0u;
  Empty[Index].PresentId = 1u;
  Index = RkgHwfqCalcLogNext(Index, 1u);
  Empty[Index].PresentId = 2u;
  Index = RkgHwfqCalcLogNext(Index, 1u);
  Check(Index == 0u && Empty[0].PresentId == 2u, "one-entry buffer: two writes leave (2) at index 0");

  // 内核侧用的写法：换缓冲、逐条取下标、写完再推进。4 项的环写 5 条的结果与直接算下标相同。
  {
    static const uint32_t Id[5] = { 1u, 2u, 3u, 4u, 5u };
    static const uint64_t Ts[5] = { 101ull, 102ull, 0ull, 104ull, 105ull };
    RKG_HWFQ_LOGRING Ring;
    uint32_t         Next = 0u;

    memset(Buf, 0, sizeof(Buf));
    RkgHwfqCalcLogSet(&Ring, (uint64_t)(uintptr_t)Buf, 4u);
    Check(Ring.Buffer != 0u && Ring.Entries == 4u && Ring.Index == 0u, "a new buffer starts at index 0 with 4 entries");
    for (I = 0u; I < 5u; I++) {
      Check(RkgHwfqCalcLogPut(&Ring, &Index, &Next) == RKG_HWFQ_LOGPUT_WRITE, "write %u takes a free index", I + 1u);
      Buf[Index].PresentId = Id[I];
      Buf[Index].PresentTimestamp = Ts[I];
      Ring.Index = Next;                      // 内核侧这里用 InterlockedExchange 换下标
    }
    for (I = 0u; I < 4u; I++) {
      Check(Buf[I].PresentId == Want[I] && Buf[I].PresentTimestamp == WantTs[I],
            "ring entry %u written through the log ring is (%u, %llu)", I, Want[I], (unsigned long long)WantTs[I]);
    }
    Check(Ring.Index == 1u, "5 writes into 4 entries leave the free index at 1");

    // 项数 1 的环：两条都落在下标 0。
    RkgHwfqCalcLogSet(&Ring, (uint64_t)(uintptr_t)Empty, 1u);
    Index = 7u;
    Next = 7u;
    Check(RkgHwfqCalcLogPut(&Ring, &Index, &Next) == RKG_HWFQ_LOGPUT_WRITE && Index == 0u && Next == 0u,
          "one-entry ring: first write takes index 0 and leaves 0");
    Ring.Index = Next;
    Check(RkgHwfqCalcLogPut(&Ring, &Index, &Next) == RKG_HWFQ_LOGPUT_WRITE && Index == 0u && Next == 0u,
          "one-entry ring: second write also takes index 0");

    // 释放之后写：按"已释放"丢弃，环不动。
    RkgHwfqCalcLogSet(&Ring, 0u, 0u);
    Index = 7u;
    Next = 7u;
    Check(Ring.Entries == 0u && Ring.Index == 0u && Ring.Given == 1u,
          "releasing the buffer clears entries and the index and keeps the given mark");
    Check(RkgHwfqCalcLogPut(&Ring, &Index, &Next) == RKG_HWFQ_LOGPUT_RELEASED && Index == 7u && Next == 7u,
          "writing to a released buffer drops the entry as released and leaves the outputs alone");

    // 换一块新缓冲：下标重新从 0 起。
    RkgHwfqCalcLogSet(&Ring, (uint64_t)(uintptr_t)Buf, 64u);
    Check(RkgHwfqCalcLogPut(&Ring, &Index, &Next) == RKG_HWFQ_LOGPUT_WRITE && Index == 0u && Next == 1u,
          "a replacement buffer starts again at index 0");
  }

  // 两种无缓冲，按原样输入开发板实测的次序与编号（两次重启 GPU 设备时停显示的那几行：先给 64 项，停显示时系统
  // 交空指针释放，关平面的一笔在释放之后生效；或者关平面一笔交来、还没生效就释放）。
  {
    static LOG_ENTRY Big[64];
    RKG_HWFQ_LOGRING Ring;
    LOG_TALLY        Tally;
    uint32_t         Next = 0u;

    // 第一次重启，源 1：给 64 项，已显示 52 条（合计行 s1l0 的 shown 52），释放（64 entries were in use），之后
    // 编号 53 的关平面一笔生效。
    memset(&Ring, 0, sizeof(Ring));
    memset(&Tally, 0, sizeof(Tally));
    RkgHwfqCalcLogSet(&Ring, (uint64_t)(uintptr_t)Big, 64u);
    for (Next = 1u; Next <= 52u; Next++) {
      (void)LogRetireSim(&Ring, &Tally, Next, 1000ull + Next);
    }
    RkgHwfqCalcLogSet(&Ring, 0u, 0u);
    Check(LogRetireSim(&Ring, &Tally, 53u, 0u) == RKG_HWFQ_LOGPUT_RELEASED && Tally.Written == 52u &&
              Tally.Dropped == 1u && Tally.Released == 1u && Tally.LastReleasedId == 53u,
          "board restart 1, source 1: 52 shown, released, then present id 53 -> dropped as released, dropped 1");

    // 第一次重启，源 0：给 64 项、已显示 23 条与已取消 1 条（合计行 s0l0 的 shown 23、logged cancelled 1），释放，
    // 之后编号 25 的关平面一笔生效。
    memset(&Ring, 0, sizeof(Ring));
    memset(&Tally, 0, sizeof(Tally));
    RkgHwfqCalcLogSet(&Ring, (uint64_t)(uintptr_t)Big, 64u);
    for (Next = 1u; Next <= 24u; Next++) {
      (void)LogRetireSim(&Ring, &Tally, Next, (Next == 24u) ? 0ull : 1000ull + Next);
    }
    RkgHwfqCalcLogSet(&Ring, 0u, 0u);
    Check(Tally.Written == 24u && LogRetireSim(&Ring, &Tally, 25u, 0u) == RKG_HWFQ_LOGPUT_RELEASED &&
              Tally.Dropped == 1u && Tally.LastReleasedId == 25u,
          "board restart 1, source 0: 24 entries written, released, then present id 25 -> dropped as released");

    // 第二次重启：源 0 写过 167 条（合计行 s0l0 的 shown 165、logged cancelled 2），先释放、后生效编号 168；
    // 源 1 写过 159 条（s1l0 的 shown 159），先交关平面一笔（编号 160，还没生效），释放之后才生效。64 项的环都绕过几圈。
    memset(&Ring, 0, sizeof(Ring));
    memset(&Tally, 0, sizeof(Tally));
    RkgHwfqCalcLogSet(&Ring, (uint64_t)(uintptr_t)Big, 64u);
    for (Next = 1u; Next <= 167u; Next++) {
      (void)LogRetireSim(&Ring, &Tally, Next, 2000ull + Next);
    }
    RkgHwfqCalcLogSet(&Ring, 0u, 0u);
    Check(Tally.Written == 167u && LogRetireSim(&Ring, &Tally, 168u, 0u) == RKG_HWFQ_LOGPUT_RELEASED &&
              Tally.Dropped == 1u && Tally.LastReleasedId == 168u,
          "board restart 2, source 0: 167 written, released, then present id 168 -> dropped as released");
    memset(&Ring, 0, sizeof(Ring));
    memset(&Tally, 0, sizeof(Tally));
    RkgHwfqCalcLogSet(&Ring, (uint64_t)(uintptr_t)Big, 64u);
    for (Next = 1u; Next <= 159u; Next++) {
      (void)LogRetireSim(&Ring, &Tally, Next, 3000ull + Next);
    }
    RkgHwfqCalcLogSet(&Ring, 0u, 0u);
    Check(LogRetireSim(&Ring, &Tally, 160u, 0u) == RKG_HWFQ_LOGPUT_RELEASED && Tally.Written == 159u &&
              Tally.Released == 1u && Tally.LastReleasedId == 160u,
          "board restart 2, source 1: present id 160 handed over, released before it took effect -> dropped as released");

    // 从没给过：编号 1 按"没给过"丢弃；这时交空指针也不算给过；之后给 64 项，下一条写在下标 0。
    memset(&Ring, 0, sizeof(Ring));
    memset(&Tally, 0, sizeof(Tally));
    Check(LogRetireSim(&Ring, &Tally, 1u, 0u) == RKG_HWFQ_LOGPUT_DROP && Tally.Dropped == 1u && Tally.Released == 0u,
          "never given: present id 1 is dropped as never given, not as released");
    RkgHwfqCalcLogSet(&Ring, 0u, 0u);
    Check(Ring.Given == 0u && LogRetireSim(&Ring, &Tally, 2u, 0u) == RKG_HWFQ_LOGPUT_DROP,
          "a release before any buffer does not count as given");
    RkgHwfqCalcLogSet(&Ring, (uint64_t)(uintptr_t)Big, 0u);
    Check(Ring.Given == 0u, "a buffer with zero entries does not count as given");
    RkgHwfqCalcLogSet(&Ring, (uint64_t)(uintptr_t)Big, 64u);
    Check(LogRetireSim(&Ring, &Tally, 3u, 3000ull) == RKG_HWFQ_LOGPUT_WRITE && Big[0].PresentId == 3u &&
              Ring.Index == 1u,
          "given 64 entries after the drops: the next entry goes to index 0");

    // 清空的丢弃一支（超时恢复与停设备时把指针清掉）之后同样按"已释放"丢弃。
    RkgHwfqCalcLogSet(&Ring, 0u, 0u);
    Check(LogRetireSim(&Ring, &Tally, 4u, 0u) == RKG_HWFQ_LOGPUT_RELEASED && Tally.LastReleasedId == 4u,
          "after the discarding flush clears the pointer, the next entry is dropped as released");
  }

  // 拒绝原因的名字用在驱动的拒绝行上，按原文核对。
  Check(NameIs(RkgHwfqCalcLogBufWhyName(RKG_HWFQ_LOGBUF_WHY_ENTRIES),
               "a buffer with zero entries has no room for a log entry"),
        "the reason name of a zero-entry buffer");
  Check(NameIs(RkgHwfqCalcLogBufWhyName(0x7Fu), "unknown"), "an unknown reason code has a name");
  Check(NameIs(RkgHwfqCalcLogBufWhyName(RKG_HWFQ_LOGBUF_WHY_ARGS), "pArgs is NULL"),
        "the reason name of an empty argument structure");
}

// =====================================================================================================================
// DSP-SCAN-HWFQ-LATE 已显示一笔晚在哪一侧
// =====================================================================================================================

// 开发板实测（source 0 layer 1 的逐笔行第 1～4 笔与第 16 笔，名义帧长 400000）：目标时刻、
// 写入之后的第一次帧开始 e1、确认时刻、节拍口的帧长，按原样输入。十六笔都是系统交来晚、没有驱动侧晚。
typedef struct _BOARD_FLIP {
  int      Nth;
  uint64_t Target;
  uint64_t FirstFs;
  uint64_t Shown;
  uint64_t Period;
} BOARD_FLIP;

static const BOARD_FLIP gBoardFlip[] = {
  { 1, 135889245154ull, 135889702144ull, 135889702186ull, 399924ull },
  { 2, 135890431423ull, 135890902231ull, 135890902252ull, 399987ull },
  { 3, 135891222591ull, 135891702226ull, 135891702219ull, 399987ull },   // 确认比 e1 早 7 个计数（ISR 的抖动）
  { 4, 135891503739ull, 135892102199ull, 135892102234ull, 399980ull },   // 写入时刻 135891703962，写入时的帧开始 135891702219
  { 16, 135896306458ull, 135896902232ull, 135896902260ull, 399987ull },
};

static void
TestLate (void)
{
  const uint64_t Nominal = 400000ull;            // 按正在扫的时序折算的名义帧长（1080p60，24 MHz）
  const uint64_t T4 = 135891503739ull;           // 开发板实测第 4 笔
  const uint64_t E4 = 135892102199ull;
  const uint64_t S4 = 135892102234ull;
  const uint64_t F4 = 399980ull;
  const uint64_t Max = ~0ull;
  size_t         I;

  Section("DSP-SCAN-HWFQ-LATE");

  // 开发板实测的五笔：系统在目标所在的那次帧开始之后才交来，驱动在写入之后的第一次帧开始显示。
  for (I = 0; I < sizeof(gBoardFlip) / sizeof(gBoardFlip[0]); I++) {
    const BOARD_FLIP *B = &gBoardFlip[I];

    Check(RkgHwfqCalcLate(Q(B->Target), Q(B->FirstFs), Q(B->Shown), Q(B->Period), Q(Nominal)) == RKG_HWFQ_LATE_OS,
          "board flip #%d (target %llu, e1 %llu, shown %llu, period %llu): os late, not driver side late", B->Nth,
          (unsigned long long)B->Target, (unsigned long long)B->FirstFs, (unsigned long long)B->Shown,
          (unsigned long long)B->Period);
  }
  // 按时：目标按系统的算法取 e1 之前半帧（上一帧开始 + F − F/2），写入在 e1 之前，确认在 e1。
  Check(RkgHwfqCalcLate(Q(E4 - F4 / 2u), Q(E4), Q(S4), Q(F4), Q(Nominal)) == 0u,
        "target half a frame before e1, confirmed at e1 (board #4 e1 and period) -> on time");
  // 驱动侧晚的边界：确认晚于最早可以显示的那一帧半帧以上。
  Check(RkgHwfqCalcLate(Q(E4 - F4 / 2u), Q(E4), Q(E4 + F4 / 2u), Q(F4), Q(Nominal)) == 0u &&
            RkgHwfqCalcLate(Q(E4 - F4 / 2u), Q(E4), Q(E4 + F4 / 2u + 1u), Q(F4), Q(Nominal)) == RKG_HWFQ_LATE_DRIVER,
        "confirmed exactly half a frame after e1 is on time, one count more is driver side late");
  // 两项同时成立：交来晚的一笔又晚一帧才确认。
  Check(RkgHwfqCalcLate(Q(T4), Q(E4), Q(S4 + F4), Q(F4), Q(Nominal)) == (RKG_HWFQ_LATE_OS | RKG_HWFQ_LATE_DRIVER),
        "board #4 confirmed one frame later -> os late and driver side late");
  // 系统交来晚的边界：目标正好是 e1 之前的那次帧开始（开发板实测第 4 笔写入时的帧开始 135891702219），写入在它之后。
  Check(RkgHwfqCalcLate(Q(E4 - F4), Q(E4), Q(S4), Q(F4), Q(Nominal)) == RKG_HWFQ_LATE_OS &&
            RkgHwfqCalcLate(Q(E4 - F4 + 1u), Q(E4), Q(S4), Q(F4), Q(Nominal)) == 0u,
        "target at the frame start before e1 -> os late, one count later -> on time");
  // 帧长不可用（为 0、不在名义帧长的 ±1% 内、名义帧长不知道）：两项都不计；±1% 的两端仍可用。
  Check(RkgHwfqCalcLate(Q(T4), Q(E4), Q(S4), Q(0ull), Q(Nominal)) == 0u &&
            RkgHwfqCalcLate(Q(T4), Q(E4), Q(S4), Q(395999ull), Q(Nominal)) == 0u &&
            RkgHwfqCalcLate(Q(T4), Q(E4), Q(S4), Q(404001ull), Q(Nominal)) == 0u &&
            RkgHwfqCalcLate(Q(T4), Q(E4), Q(S4), Q(F4), Q(0ull)) == 0u,
        "frame length 0, 395999, 404001 or nominal unknown -> neither counted");
  Check(RkgHwfqCalcLate(Q(T4), Q(E4), Q(S4), Q(396000ull), Q(Nominal)) == RKG_HWFQ_LATE_OS &&
            RkgHwfqCalcLate(Q(T4), Q(E4), Q(S4), Q(404000ull), Q(Nominal)) == RKG_HWFQ_LATE_OS,
        "frame length 396000 and 404000 (the 1%% ends) are usable");
  // 判不了：目标时刻为 0（第 1 版翻页）或 UINT64_MAX、没记下 e1、已取消（确认时刻 0）。
  Check(RkgHwfqCalcLate(Q(0ull), Q(E4), Q(S4), Q(F4), Q(Nominal)) == 0u &&
            RkgHwfqCalcLate(Q(Max), Q(E4), Q(S4), Q(F4), Q(Nominal)) == 0u &&
            RkgHwfqCalcLate(Q(T4), Q(0ull), Q(S4), Q(F4), Q(Nominal)) == 0u &&
            RkgHwfqCalcLate(Q(T4), Q(E4), Q(0ull), Q(F4), Q(Nominal)) == 0u,
        "no target, target UINT64_MAX, no e1 or a cancelled entry -> neither counted");
  // 回绕：目标远得算不出帧开始，或最早可以显示的那一帧加半帧会越过 64 位。
  Check(RkgHwfqCalcLate(Q(Max - 100ull), Q(E4), Q(S4), Q(F4), Q(Nominal)) == 0u &&
            RkgHwfqCalcLate(Q(Max - 100ull), Q(Max - 100ull), Q(Max - 1ull), Q(F4), Q(Nominal)) == 0u,
        "a target or a frame start near UINT64_MAX -> neither counted");
  // 帧开始时刻取本源的节拍口那一次（两个口的帧起点不同相，全局值属于最后进中断的 VP）；没有节拍口或它还没记下
  // 帧开始时取全局值。开发板上两个口都在出帧时，源 0 的确认可能落在端口 0 的中断里，取全局值会把端口 0 的帧开始
  // 当成源 0 节拍口（端口 1）的，判晚的窗口起点错一帧。
  {
    const uint64_t PortFs = E4;                  // 节拍口（端口 1）这一次帧开始
    const uint64_t Other = E4 + F4 / 2u + 1u;    // 另一个口这一次帧开始：比它晚半帧以上

    Check(RkgHwfqCalcStamp(1u, Q(PortFs), Q(Other)).Count == PortFs,
          "pace port 1 with a frame start %llu: the stamp is its own frame start, not the other port's %llu",
          (unsigned long long)PortFs, (unsigned long long)Other);
    Check(RkgHwfqCalcStamp(RKG_HWFQ_PACE_NONE, Q(0ull), Q(Other)).Count == Other &&
              RkgHwfqCalcStamp(1u, Q(0ull), Q(Other)).Count == Other,
          "no pace port, or its frame start not counted yet (0): the global stamp %llu", (unsigned long long)Other);
    Check(RkgHwfqCalcStamp(2u, Q(PortFs), Q(Other)).Count == PortFs &&
              RkgHwfqCalcStamp(RKG_HWFQ_SOURCES, Q(PortFs), Q(Other)).Count == Other,
          "target 2 as the pace port uses its own stamp; a port number outside the targets falls back");
    // 判晚用错口的帧开始会多计一次驱动侧晚；用节拍口自己的则按开发板第 4 笔那样只计系统交来晚。
    Check(RkgHwfqCalcLate(Q(T4), Q(E4), Q(RkgHwfqCalcStamp(1u, Q(E4), Q(Other)).Count), Q(F4), Q(Nominal)) ==
                  RKG_HWFQ_LATE_OS &&
              RkgHwfqCalcLate(Q(T4), Q(E4), Q(Other), Q(F4), Q(Nominal)) ==
                  (RKG_HWFQ_LATE_OS | RKG_HWFQ_LATE_DRIVER),
          "board flip #4 with the pace port's own frame start -> os late only; with the other port's -> also driver side late");
  }
}

// =====================================================================================================================
// DSP-SCAN-HWFQ-RPT 完成上报
// =====================================================================================================================
static void
TestNotify (void)
{
  const uint64_t Max = ~0ull;

  Section("DSP-SCAN-HWFQ-RPT");

  {
    const uint64_t T[1] = { 0ull };

    Check(RkgHwfqCalcNotify(1u, T, 1u) == 1u, "interrupt target 0: every vsync reports");
    Check(RkgHwfqCalcNotify(0u, T, 1u) == 0u, "FS_FIELD off: never report");
  }
  {
    const uint64_t T[1] = { Max };

    Check(RkgHwfqCalcNotify(1u, T, 1u) == 0u, "interrupt target UINT64_MAX: no report");
  }
  {
    // 开发板实测的编号 53 作中断目标：目标还没到的帧开始也报，系统按上报次数数刷新。
    const uint64_t T[1] = { 53ull };

    Check(RkgHwfqCalcNotify(1u, T, 1u) == 1u, "board present id 53 as the interrupt target: every vsync reports");
  }
  {
    const uint64_t T[2] = { Max, 0ull };
    const uint64_t U[2] = { Max, 53ull };

    Check(RkgHwfqCalcNotify(1u, T, 2u) == 1u, "layer 0 needs none, layer 1 target 0: report");
    Check(RkgHwfqCalcNotify(1u, U, 2u) == 1u, "layer 0 needs none, layer 1 target 53 (the board's queue layer): report");
  }
  {
    const uint64_t T[4] = { Max, Max, Max, 0ull };

    Check(RkgHwfqCalcNotify(1u, T, 3u) == 0u, "all three layers UINT64_MAX (vsync disabled in two stages): no report");
    Check(RkgHwfqCalcNotify(1u, T, 4u) == 0u, "more than three layers: only the first three are read");
    Check(RkgHwfqCalcNotify(1u, NULL, 3u) == 0u && RkgHwfqCalcNotify(1u, &T[3], 0u) == 0u,
          "no target array or no layer: no report");
  }
  {
    // 开发板实测第 2 段：间隔 2 的 95 笔走队列（queued 95、replayed 95）。每笔的中断目标是它自己的编号，显示前要经过
    // 两次帧开始；190 次帧开始都要报，系统才数得出每笔两次刷新。
    uint64_t T[1];
    int      Reported = 0;
    int      Fs;

    for (Fs = 0; Fs < 190; Fs++) {
      T[0] = 1000ull + (uint64_t)(Fs / 2);
      Reported += (int)RkgHwfqCalcNotify(1u, T, 1u);
    }
    Check(Reported == 190, "board segment 2 (95 presents at interval 2): %d of 190 frame starts reported", Reported);
  }
}

// =====================================================================================================================
// DSP-SCAN-HWFQ-CAN 取消
// =====================================================================================================================
static void
TestCancel (void)
{
  RKG_HWFQ_ITEM Items[3];
  RKG_HWFQ_CANCEL_REQ Req[3];
  RKG_HWFQ_CANCEL_OUT Out;
  uint32_t Count = 3u;

  Section("DSP-SCAN-HWFQ-CAN");

  // 已写进影子寄存器的 20，队列 21、22、23。
  memset(Items, 0, sizeof(Items));
  memset(Req, 0, sizeof(Req));
  Items[0].LayerMask = 0x1u;
  Items[0].PresentId[0] = 21u;
  Items[1].LayerMask = 0x1u;
  Items[1].PresentId[0] = 22u;
  Items[2].LayerMask = 0x1u;
  Items[2].PresentId[0] = 23u;

  // C1：请求 21，整段取走。
  Req[0].Layer = 0u;
  Req[0].PresentId = 21u;
  Check(RkgHwfqCalcCancel(Items, Count, Req, 1u, &Out) == 3u && Out.PresentIdCancelled[0] == 21u &&
            Out.Remove[0] == 1u && Out.Remove[1] == 1u && Out.Remove[2] == 1u,
        "C1 request 21 with 20 already latched: cancelled 21, queue empty");

  // C2：请求 20（已生效的那一笔），队列同样整段取走，报第一项的 21。
  Req[0].PresentId = 20u;
  Check(RkgHwfqCalcCancel(Items, Count, Req, 1u, &Out) == 3u && Out.PresentIdCancelled[0] == 21u,
        "C2 request 20 (already latched): cancelled 21, 20 stays in effect");

  // C3：请求 25，大于最后提交的 23：什么也不取。
  Req[0].PresentId = 25u;
  Check(RkgHwfqCalcCancel(Items, Count, Req, 1u, &Out) == 0u && Out.PresentIdCancelled[0] == 0u &&
            Out.Remove[0] == 0u && Out.Remove[2] == 0u,
        "C3 request 25 beyond the last submitted 23: nothing cancelled");

  // C4：没有写进影子寄存器的，请求 22：取走 22、23，保留 21。
  Req[0].PresentId = 22u;
  Check(RkgHwfqCalcCancel(Items, Count, Req, 1u, &Out) == 2u && Out.PresentIdCancelled[0] == 22u &&
            Out.Remove[0] == 0u && Out.Remove[1] == 1u && Out.Remove[2] == 1u,
        "C4 request 22 with nothing latched: cancelled 22, 21 kept");

  // C5：队列空。
  Check(RkgHwfqCalcCancel(NULL, 0u, Req, 1u, &Out) == 0u && Out.PresentIdCancelled[0] == 0u,
        "C5 empty queue: nothing cancelled");

  // 编号 64 位：系统侧的 PresentId 是 64 位，超过 2^32 的编号按原值比较、原值报回，不截断。
  memset(Items, 0, sizeof(Items));
  memset(Req, 0, sizeof(Req));
  Items[0].LayerMask = 0x1u;
  Items[0].PresentId[0] = 0x123456789ull;
  Req[0].Layer = 0u;
  Req[0].PresentId = 0x123456780ull;
  Check(RkgHwfqCalcCancel(Items, 1u, Req, 1u, &Out) == 1u && Out.PresentIdCancelled[0] == 0x123456789ull,
        "a present id above 2^32 is compared and reported as 64 bits");
  Req[0].PresentId = 0x12345678Aull;
  Check(RkgHwfqCalcCancel(Items, 1u, Req, 1u, &Out) == 0u && Out.PresentIdCancelled[0] == 0u,
        "a request above the queued 64-bit present id cancels nothing");

  // 成组复杂项：层 0 编号 30、层 1 编号 40。
  memset(Items, 0, sizeof(Items));
  memset(Req, 0, sizeof(Req));
  Items[0].LayerMask = 0x3u;
  Items[0].Complex = 1u;
  Items[0].PresentId[0] = 30u;
  Items[0].PresentId[1] = 40u;
  Req[0].Layer = 0u;
  Req[0].PresentId = 30u;
  Check(RkgHwfqCalcCancel(Items, 1u, Req, 1u, &Out) == 0u && Out.PresentIdCancelled[0] == 0u &&
            Out.PresentIdCancelled[1] == 0u && Out.Remove[0] == 0u,
        "group of 30 and 40, only plane 0 requested: the group stays, nothing cancelled");
  Req[1].Layer = 1u;
  Req[1].PresentId = 40u;
  Check(RkgHwfqCalcCancel(Items, 1u, Req, 2u, &Out) == 1u && Out.PresentIdCancelled[0] == 30u &&
            Out.PresentIdCancelled[1] == 40u && Out.Remove[0] == 1u,
        "group of 30 and 40, both planes requested: the whole group is cancelled");
  // 组保留时它不参与逐项取消，只取消组后面的项。
  Items[1].LayerMask = 0x1u;
  Items[1].PresentId[0] = 31u;
  Check(RkgHwfqCalcCancel(Items, 2u, Req, 1u, &Out) == 1u && Out.PresentIdCancelled[0] == 31u &&
            Out.Remove[0] == 0u && Out.Remove[1] == 1u,
        "group kept: the entry after it (31) is cancelled");

  // 请求的那一段里跨过一个保留的组：组前面的 25 也不取消，取消范围从组后面连续到队尾。
  memset(Items, 0, sizeof(Items));
  memset(Req, 0, sizeof(Req));
  Items[0].LayerMask = 0x1u;
  Items[0].PresentId[0] = 25u;
  Items[1].LayerMask = 0x3u;
  Items[1].Complex = 1u;
  Items[1].PresentId[0] = 30u;
  Items[1].PresentId[1] = 40u;
  Items[2].LayerMask = 0x1u;
  Items[2].PresentId[0] = 31u;
  Req[0].Layer = 0u;
  Req[0].PresentId = 25u;
  Check(RkgHwfqCalcCancel(Items, 3u, Req, 1u, &Out) == 1u && Out.PresentIdCancelled[0] == 31u &&
            Out.Remove[0] == 0u && Out.Remove[1] == 0u && Out.Remove[2] == 1u,
        "a kept group inside the requested range: only 31 is cancelled, 25 stays");

  // 系统给的 UINT64_MAX：队列里的编号都小于它，什么也不取。
  memset(Items, 0, sizeof(Items));
  memset(Req, 0, sizeof(Req));
  Items[0].LayerMask = 0x1u;
  Items[0].PresentId[0] = 53u;               // 开发板实测的编号
  Items[1].LayerMask = 0x1u;
  Items[1].PresentId[0] = 54u;
  Req[0].Layer = 0u;
  Req[0].PresentId = ~(uint64_t)0;
  Check(RkgHwfqCalcCancel(Items, 2u, Req, 1u, &Out) == 0u && Out.PresentIdCancelled[0] == 0u &&
            Out.Remove[0] == 0u && Out.Remove[1] == 0u,
        "request UINT64_MAX: beyond every queued present id, nothing cancelled");
  // 请求 0：取走队列里的全部，段的第一项是 53。
  Req[0].PresentId = 0u;
  Check(RkgHwfqCalcCancel(Items, 2u, Req, 1u, &Out) == 2u && Out.PresentIdCancelled[0] == 53u,
        "request 0: cancel from the first queued present id, 53");

  // 参数核对：源号、平面数、平面指针数组与层号的边界。3 是源数、层数与平面上限之外的最小值。
  {
    uint32_t Layers[3] = { 0u, 1u, 2u };
    uint32_t Why = 0xFFFFFFFFu;
    uint32_t Bad = 0xFFFFFFFFu;

    Check(RkgHwfqCalcCancelCheck(0u, 3u, 0u, Layers, &Why, &Bad) == 1u && Why == RKG_HWFQ_CANCEL_WHY_NONE &&
              Bad == RKG_HWFQ_LAYER_NONE,
          "source 0 with three planes, layers 0-2: accepted");
    Check(RkgHwfqCalcCancelCheck(3u, 1u, 0u, Layers, &Why, &Bad) == 0u && Why == RKG_HWFQ_CANCEL_WHY_SOURCE,
          "source 3 (sources are 0-2): refused, the source is out of range");
    Check(RkgHwfqCalcCancelCheck(0u, 0u, 0u, Layers, &Why, &Bad) == 0u && Why == RKG_HWFQ_CANCEL_WHY_PLANES &&
              Bad == RKG_HWFQ_LAYER_NONE,
          "plane count 0: refused, no plane is named");
    Check(RkgHwfqCalcCancelCheck(0u, 4u, 0u, Layers, &Why, &Bad) == 0u && Why == RKG_HWFQ_CANCEL_WHY_PLANES,
          "plane count 4 (three planes at most): refused");
    Check(RkgHwfqCalcCancelCheck(0u, 1u, 1u, Layers, &Why, &Bad) == 0u && Why == RKG_HWFQ_CANCEL_WHY_ARRAY,
          "ppPlanes NULL: refused");
    Check(RkgHwfqCalcCancelCheck(0u, 2u, 0u, NULL, &Why, &Bad) == 0u && Why == RKG_HWFQ_CANCEL_WHY_ARRAY,
          "no layer array: refused");
    Layers[1] = RKG_HWFQ_LAYER_NONE;
    Check(RkgHwfqCalcCancelCheck(0u, 2u, 0u, Layers, &Why, &Bad) == 0u && Why == RKG_HWFQ_CANCEL_WHY_ARRAY &&
              Bad == RKG_HWFQ_LAYER_NONE,
          "one plane pointer NULL: refused, no layer to name");
    Layers[1] = 3u;
    Check(RkgHwfqCalcCancelCheck(0u, 2u, 0u, Layers, &Why, &Bad) == 0u && Why == RKG_HWFQ_CANCEL_WHY_LAYER &&
              Bad == 3u,
          "layer 3 (layers are 0-2): refused and the layer is named");
    Layers[1] = 2u;
    Check(RkgHwfqCalcCancelCheck(2u, 1u, 0u, Layers, &Why, &Bad) == 1u && Why == RKG_HWFQ_CANCEL_WHY_NONE,
          "CancelQueuedFlips form (one plane, layer 2, source 2): accepted");
    Check(NameIs(RkgHwfqCalcCancelWhyName(RKG_HWFQ_CANCEL_WHY_ARGS), "pArgs is NULL") &&
              NameIs(RkgHwfqCalcCancelWhyName(RKG_HWFQ_CANCEL_WHY_SOURCE), "the source id is out of range") &&
              NameIs(RkgHwfqCalcCancelWhyName(RKG_HWFQ_CANCEL_WHY_PLANES),
                     "the plane count is zero or above the plane limit") &&
              NameIs(RkgHwfqCalcCancelWhyName(RKG_HWFQ_CANCEL_WHY_ARRAY),
                     "the plane pointer array or one of its entries is NULL") &&
              NameIs(RkgHwfqCalcCancelWhyName(RKG_HWFQ_CANCEL_WHY_LAYER), "the layer index is out of range") &&
              NameIs(RkgHwfqCalcCancelWhyName(RKG_HWFQ_CANCEL_WHY_COUNT), "unknown"),
          "refusal reason names, and an unknown code reads unknown");
  }

  // 日志限频：前 8 次逐条，之后每 256 次一行。
  {
    uint32_t I;
    uint32_t Early = 0u;

    for (I = 1u; I <= RKG_HWFQ_CANCEL_LOG_FIRST; I++) {
      Early += RkgHwfqCalcCancelLogDue(I);
    }
    Check(Early == RKG_HWFQ_CANCEL_LOG_FIRST && RkgHwfqCalcCancelLogDue(9u) == 0u &&
              RkgHwfqCalcCancelLogDue(255u) == 0u && RkgHwfqCalcCancelLogDue(256u) == 1u &&
              RkgHwfqCalcCancelLogDue(257u) == 0u && RkgHwfqCalcCancelLogDue(511u) == 0u &&
              RkgHwfqCalcCancelLogDue(512u) == 1u && RkgHwfqCalcCancelLogDue(0u) == 0u,
          "cancel log: each of the first 8, then every 256th (9 and 255 silent, 256 and 512 written)");
  }
}

// =====================================================================================================================
// 整卡复位显示一段的次序（节名 tdr display order）
// =====================================================================================================================
// 次序只体现在调用顺序里：driver\dispout_core.c 的两个门面 RkgDispTdrReset / RkgDispTdrRestart 依次调显示各步，
// driver\ddi_tdr.c 的两个超时恢复 DDI 各调一次门面（复位门面在 HwGate 独占之前），RkgDispTdrScanStop 里先等锁存再读窗口。
// 没有可以抽出来的纯函数，那两个文件也不能在用户态编译。这一节读这两份源文件，去掉注释（字符串与字符常量原样保留），
// 取出函数体，核对各调用第一次出现的位置先后。源文件的位置按本文件编译时的路径（__FILE__）推出仓库根目录。

// 读整个文件，末尾补 0；失败回 NULL。
static char *
TdrReadText (const char *Path)
{
  FILE  *F = fopen(Path, "rb");
  char  *Buf;
  long   Len;
  size_t Got;

  if (F == NULL) {
    return NULL;
  }
  if (fseek(F, 0, SEEK_END) != 0 || (Len = ftell(F)) < 0 || fseek(F, 0, SEEK_SET) != 0) {
    fclose(F);
    return NULL;
  }
  Buf = (char *)malloc((size_t)Len + 1u);
  if (Buf == NULL) {
    fclose(F);
    return NULL;
  }
  Got = fread(Buf, 1u, (size_t)Len, F);
  fclose(F);
  Buf[Got] = '\0';
  return Buf;
}

// 把 /* */ 与 // 注释换成空格（换行保留）；字符串与字符常量里的字符不当注释。原地改写。
static void
TdrStripComments (char *S)
{
  char *P = S;

  while (*P != '\0') {
    if (P[0] == '/' && P[1] == '*') {
      P[0] = ' ';
      P[1] = ' ';
      P += 2;
      while (*P != '\0' && !(P[0] == '*' && P[1] == '/')) {
        if (*P != '\n') {
          *P = ' ';
        }
        P++;
      }
      if (*P != '\0') {
        P[0] = ' ';
        P[1] = ' ';
        P += 2;
      }
    } else if (P[0] == '/' && P[1] == '/') {
      while (*P != '\0' && *P != '\n') {
        *P++ = ' ';
      }
    } else if (P[0] == '"' || P[0] == '\'') {
      char Quote = *P++;

      while (*P != '\0' && *P != Quote && *P != '\n') {
        if (P[0] == '\\' && P[1] != '\0') {
          P++;
        }
        P++;
      }
      if (*P == Quote) {
        P++;
      }
    } else {
      P++;
    }
  }
}

// 取函数体：Sig 之后只隔空白就是 '{' 的那一处（跳过原型与调用），到第一个行首的 '}' 为止。找到回 1。
static int
TdrFuncBody (const char *Text, const char *Sig, const char **Begin, const char **End)
{
  const char *P = Text;

  while ((P = strstr(P, Sig)) != NULL) {
    const char *Q = P + strlen(Sig);

    while (*Q == ' ' || *Q == '\t' || *Q == '\r' || *Q == '\n') {
      Q++;
    }
    if (*Q == '{') {
      const char *E = strstr(Q, "\n}");

      if (E == NULL) {
        return 0;
      }
      *Begin = Q;
      *End = E;
      return 1;
    }
    P += strlen(Sig);
  }
  return 0;
}

// Needle 在 [Begin, End) 里第一次出现的偏移；没有时回 -1。Count 非空时回出现的次数。
static long
TdrPos (const char *Begin, const char *End, const char *Needle, int *Count)
{
  const char *P = Begin;
  long        First = -1;
  size_t      N = strlen(Needle);

  if (Count != NULL) {
    *Count = 0;
  }
  while ((P = strstr(P, Needle)) != NULL && P + N <= End) {
    if (First < 0) {
      First = (long)(P - Begin);
    }
    if (Count != NULL) {
      (*Count)++;
    }
    P += N;
  }
  return First;
}

// 仓库根目录（带末尾的分隔符）：__FILE__ 去掉 "test\hosttest_hwfq.c"。__FILE__ 不带 test 目录时按当前目录在 test 下取 "..\"。
static void
TdrRoot (char *Out, size_t Size)
{
  const char *File = __FILE__;
  size_t      Len = strlen(File);
  size_t      TailLen = strlen("hosttest_hwfq.c") + 5u;   // 再加 "test\" 五个字符

  if (Len >= TailLen && (File[Len - TailLen + 4u] == '\\' || File[Len - TailLen + 4u] == '/')) {
    snprintf(Out, Size, "%.*s", (int)(Len - TailLen), File);
  } else {
    snprintf(Out, Size, "..\\");
  }
}

static void
TestTdrOrder (void)
{
  char        Root[512];
  char        Path[600];
  char       *Ddi;
  char       *Core;
  const char *B;
  const char *E;
  long        Flush;
  long        Planes;
  long        Stop;
  long        Release;
  long        Gate;
  long        Wait;
  long        Read;
  long        Plan;
  long        Enter;
  long        Leave;
  long        Facade;
  int         FlushN;
  int         FacadeN;

  Section("tdr display order");
  TdrRoot(Root, sizeof(Root));

  snprintf(Path, sizeof(Path), "%sdriver\\ddi_tdr.c", Root);
  Ddi = TdrReadText(Path);
  Check(Ddi != NULL, "driver source read: %s", Path);
  if (Ddi != NULL) {
    TdrStripComments(Ddi);
    // ResetFromTimeout：显示一段只调一次门面，整段在 GPU 复位（HwGate 独占）之前。
    if (TdrFuncBody(Ddi, "RkgDxgkResetFromTimeout(IN_CONST_HANDLE hAdapter)", &B, &E)) {
      Facade = TdrPos(B, E, "RkgDispTdrReset(Dev)", &FacadeN);
      Gate = TdrPos(B, E, "RkgHwGateExclusive(", NULL);
      Check(Facade >= 0 && FacadeN == 1, "reset: the DDI calls the display facade RkgDispTdrReset exactly once");
      Check(Facade >= 0 && Gate > Facade, "reset: the whole display step runs before HwGate is taken exclusively");
    } else {
      Check(0, "reset: body of RkgDxgkResetFromTimeout found in ddi_tdr.c");
    }
    // RestartFromTimeout：显示一段只调一次门面。
    if (TdrFuncBody(Ddi, "RkgDxgkRestartFromTimeout(IN_CONST_HANDLE hAdapter)", &B, &E)) {
      Facade = TdrPos(B, E, "RkgDispTdrRestart(Dev)", &FacadeN);
      Check(Facade >= 0 && FacadeN == 1, "restart: the DDI calls the display facade RkgDispTdrRestart exactly once");
    } else {
      Check(0, "restart: body of RkgDxgkRestartFromTimeout found in ddi_tdr.c");
    }
    free(Ddi);
  }

  snprintf(Path, sizeof(Path), "%sdriver\\dispout_core.c", Root);
  Core = TdrReadText(Path);
  Check(Core != NULL, "driver source read: %s", Path);
  if (Core != NULL) {
    TdrStripComments(Core);
    // 复位门面：清队列、关叠加窗口、关扫描光圈的窗口、放显示组件的引用（在 ddi_tdr.c 里整段先于 HwGate 独占，见上）。
    if (TdrFuncBody(Core, "RkgDispTdrReset (PGPU_DEVICE Dev)", &B, &E)) {
      Flush = TdrPos(B, E, "RkgDispHwfqFlush(Dev->Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_TDR_RESET)", &FlushN);
      Planes = TdrPos(B, E, "RkgDispMpoPlanesReset(Dev, \"tdr reset\")", NULL);
      Stop = TdrPos(B, E, "RkgDispTdrScanStop(Dev, \"tdr reset\")", NULL);
      Release = TdrPos(B, E, "RkgDispPwrRelease(Dev, \"tdr reset\")", NULL);
      Enter = TdrPos(B, E, "RkgDispTdrLockEnter(Dev, RKG_DISP_TDR_PHASE_RESET)", NULL);
      Leave = TdrPos(B, E, "RkgDispTdrLockLeave(Dev, RKG_DISP_TDR_PHASE_RESET)", NULL);
      Check(Flush >= 0 && FlushN == 1, "reset: one flush of every source queue (tdr reset, entries dropped unlogged)");
      Check(Flush >= 0 && Planes > Flush, "reset: the queue is flushed before the overlay windows are closed");
      Check(Planes >= 0 && Stop > Planes, "reset: overlay windows closed before the aperture scanout stop");
      Check(Stop >= 0 && Release > Stop, "reset: display power reference released after the scanout stop");
      // 显示一段整段持 Disp->Lock：取锁在清队列之前，放锁在关窗之后、放显示组件的引用之前（它要调系统回调）。
      Check(Enter >= 0 && Flush > Enter, "reset: Disp->Lock is taken (and the reset hold set) before the queue flush");
      Check(Stop >= 0 && Leave > Stop && Release > Leave,
            "reset: Disp->Lock is released after the scanout stop and before the power reference release");
    } else {
      Check(0, "reset: body of RkgDispTdrReset found in dispout_core.c");
    }
    // 重启门面：同样先清队列、后关叠加窗口。
    if (TdrFuncBody(Core, "RkgDispTdrRestart (PGPU_DEVICE Dev)", &B, &E)) {
      Flush = TdrPos(B, E, "RkgDispHwfqFlush(Dev->Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_TDR_RESTART)",
                     &FlushN);
      Planes = TdrPos(B, E, "RkgDispMpoPlanesReset(Dev, \"tdr restart\")", NULL);
      Enter = TdrPos(B, E, "RkgDispTdrLockEnter(Dev, RKG_DISP_TDR_PHASE_RESTART)", NULL);
      Leave = TdrPos(B, E, "RkgDispTdrLockLeave(Dev, RKG_DISP_TDR_PHASE_RESTART)", NULL);
      Check(Flush >= 0 && FlushN == 1, "restart: one flush of every source queue (tdr restart)");
      Check(Flush >= 0 && Planes > Flush, "restart: the queue is flushed before the overlay windows are closed");
      Check(Enter >= 0 && Flush > Enter && Planes >= 0 && Leave > Planes,
            "restart: the display step holds Disp->Lock and clears the reset hold before it releases the lock");
    } else {
      Check(0, "restart: body of RkgDispTdrRestart found in dispout_core.c");
    }
    // 关窗之前先等出帧的口上还没锁存的提交，再读窗口的使能位与地址、交纯函数判定。
    if (TdrFuncBody(Core, "RkgDispTdrScanStop (PGPU_DEVICE Dev, PCSTR Where)", &B, &E)) {
      Wait = TdrPos(B, E, "RkgDispTdrCfgWait(Disp, Pend,", NULL);
      Read = TdrPos(B, E, "RkgDispIommuWinOn(", NULL);
      Plan = TdrPos(B, E, "RkgDispCalcTdrScanClose(", NULL);
      Check(Wait >= 0 && Read > Wait, "scanout stop: pending commits latch before the first window enable read");
      Check(Wait >= 0 && Plan > Wait, "scanout stop: pending commits latch before the close plan");
    } else {
      Check(0, "scanout stop: body of RkgDispTdrScanStop found in dispout_core.c");
    }
    free(Core);
  }
}

// =====================================================================================================================
int
main (void)
{
  TestDeclare();
  TestNextFsAndDue();
  TestSubmit();
  TestSimple();
  TestSnap();
  TestSelect();
  TestLog();
  TestNotify();
  TestLate();
  TestCancel();
  TestTdrOrder();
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

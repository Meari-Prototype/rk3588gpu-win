// hosttest_s3d.c：立体 3D 纯函数的主机自测——VSDB 3D 字段、帧封装能力与时序、厂商信息帧、
//   立体主表面布局核对与两个扫描窗口的几何。
// 文档：DSP-TOP-S3D
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 用驱动同一份 driver\dispout_s3d_calc.c 在 x64 用户态编译运行；时序字一支同时编 driver\dispout_calc.c。
// 输入取本文件 S1～S6 各节的 VSDB 与时序样例；真实输入是 test\edid_test.c 里三份带 HDMI VSDB 的 EDID
// （g_EdidLinkr、g_EdidPixio、g_EdidBoardLinkr），它们都没有声明 3D。
// 用法：hosttest_s3d.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；
// 退出码 = 失败条数。
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define RKG_DISP_CALC_PROTOTYPES
#include "dispout_s3d.h"
#include "dispout_edid.h"
#include "dispout_calc.h"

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
    snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-22s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

// =====================================================================================================================
// S1 VSDB：A～F 六个 VSDB 样例（按 CTA-861 的 HDMI VSDB 3D 字段定义）与真实 EDID 的 VSDB
// =====================================================================================================================
static void
CheckVsdb (const uint8_t *Db, uint32_t Len, uint32_t Present, uint32_t Multi, uint32_t Mandatory, uint32_t Mask,
           uint32_t Reason, const char *Name)
{
  RKG_S3D_CAPS C;
  uint32_t Got;

  memset(&C, 0xA5, sizeof(C));
  Got = RkgS3dVsdbParse(Db, Len, &C);
  Check(Got == Reason && C.Present == Present && C.Multi == Multi && C.Mandatory == Mandatory &&
            C.FpSvdMask == Mask && C.Reason == Reason,
        "%s: present %u multi %u mandatory %u mask 0x%04X reason %s", Name, Present, Multi, Mandatory, Mask,
        RkgS3dVsdbReasonName(Reason));
}

static void
TestVsdb (void)
{
  static const uint8_t A[] = { 0x6A, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 0x1E, 0x20, 0x80, 0x00 };
  static const uint8_t B[] = { 0x6C, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 0x1E, 0x20, 0xA0, 0x02, 0x00, 0x01 };
  static const uint8_t C[] = { 0x6E, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 0x1E, 0x20, 0xC0, 0x04, 0x00, 0x01, 0x00, 0x05 };
  static const uint8_t D[] = { 0x6C, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 0x1E, 0x20, 0x80, 0x02, 0x10, 0x36 };
  static const uint8_t E[] = { 0x6C, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 0x1E, 0xA0, 0x10, 0x10, 0x80, 0x00 };
  static const uint8_t F[] = { 0x67, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 0x1E };
  // 真实 EDID 里的三块 HDMI VSDB（取自 test\edid_test.c，只有这三块带 OUI 03 0C 00）。
  static const uint8_t Linkr[] = { 0x6D, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x38, 0x3C, 0x20, 0x00, 0x60, 0x01, 0x02, 0x03 };
  static const uint8_t Pixio[] = { 0x67, 0x03, 0x0C, 0x00, 0x20, 0x00, 0x18, 0x42 };
  static const uint8_t Board[] = { 0x65, 0x03, 0x0C, 0x00, 0x10, 0x00 };
  RKG_S3D_CAPS Bad;

  Section("DSP-TOP-S3D HDMI VSDB");

  CheckVsdb(A, sizeof(A), 1, 0, 1, 0x0000, RKG_S3D_VSDB_REASON_NONE, "A mandatory only");
  CheckVsdb(B, sizeof(B), 1, 1, 1, 0xFFFF, RKG_S3D_VSDB_REASON_NONE, "B structure_all, mask all");
  CheckVsdb(C, sizeof(C), 1, 2, 1, 0x0005, RKG_S3D_VSDB_REASON_NONE, "C structure_all, mask 0x0005");
  CheckVsdb(D, sizeof(D), 1, 0, 1, 0x0002, RKG_S3D_VSDB_REASON_NONE, "D 2D_VIC_order");
  CheckVsdb(E, sizeof(E), 1, 0, 1, 0x0000, RKG_S3D_VSDB_REASON_NONE, "E latency fields present");
  CheckVsdb(F, sizeof(F), 0, 0, 0, 0x0000, RKG_S3D_VSDB_REASON_SHORT, "F payload 7");
  CheckVsdb(Linkr, sizeof(Linkr), 0, 0, 0, 0x0000, RKG_S3D_VSDB_REASON_NONE, "real EDID SAMZHE");
  CheckVsdb(Pixio, sizeof(Pixio), 0, 0, 0, 0x0000, RKG_S3D_VSDB_REASON_SHORT, "real EDID Pixio");
  CheckVsdb(Board, sizeof(Board), 0, 0, 0, 0x0000, RKG_S3D_VSDB_REASON_SHORT, "real EDID board Linkr");
  memset(&Bad, 0, sizeof(Bad));
  Check(RkgS3dVsdbParse(A, sizeof(A) - 1u, &Bad) == RKG_S3D_VSDB_REASON_TRUNCATED,
        "a buffer shorter than the declared payload is truncated");
  Check(RkgS3dVsdbParse(NULL, 0, &Bad) == RKG_S3D_VSDB_REASON_BAD_ARG, "a null block is a bad argument");
  Check(strcmp(RkgS3dVsdbReasonName(RKG_S3D_VSDB_REASON_PAST_END), "3d length runs past the block") == 0,
        "VSDB reason name for past end is stable");
}

// =====================================================================================================================
// S2 模式能力：必备三条、SVD 位图、隔行与链路上限
// =====================================================================================================================
static void
ParseCaps (const uint8_t *Db, uint32_t Len, RKG_S3D_CAPS *Out)
{
  if (RkgS3dVsdbParse(Db, Len, Out) != RKG_S3D_VSDB_REASON_NONE) {
    Check(0, "internal error: constructed VSDB does not parse");
  }
}

static uint32_t
Fp (const RKG_S3D_CAPS *Caps, uint32_t Svd, uint32_t W, uint32_t H, uint32_t MilliHz, uint32_t Interlaced,
    uint32_t ClockKhz, uint32_t LinkMaxKhz)
{
  return RkgS3dModeFp(Caps, Svd, W, H, MilliHz, Interlaced, ClockKhz, LinkMaxKhz);
}

static void
TestModeFp (void)
{
  static const uint8_t A[] = { 0x6A, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 0x1E, 0x20, 0x80, 0x00 };
  static const uint8_t B[] = { 0x6C, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 0x1E, 0x20, 0xA0, 0x02, 0x00, 0x01 };
  static const uint8_t C[] = { 0x6E, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 0x1E, 0x20, 0xC0, 0x04, 0x00, 0x01, 0x00, 0x05 };
  static const uint8_t D[] = { 0x6C, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 0x1E, 0x20, 0x80, 0x02, 0x10, 0x36 };
  RKG_S3D_CAPS Ca;
  RKG_S3D_CAPS Cb;
  RKG_S3D_CAPS Cc;
  RKG_S3D_CAPS Cd;
  RKG_S3D_CAPS C0;
  uint32_t I;

  Section("DSP-TOP-S3D mode capability");
  ParseCaps(A, sizeof(A), &Ca);
  ParseCaps(B, sizeof(B), &Cb);
  ParseCaps(C, sizeof(C), &Cc);
  ParseCaps(D, sizeof(D), &Cd);
  memset(&C0, 0, sizeof(C0));

  Check(Fp(&Ca, 0, 1920, 1080, 24000, 0, 74250, 200000) == 1u, "mandatory 1920x1080@24 is frame packing");
  Check(Fp(&Ca, 1, 1280, 720, 50000, 0, 74250, 165000) == 1u, "mandatory 1280x720@50 is frame packing");
  Check(Fp(&Ca, 2, 1280, 720, 60000, 0, 74250, 165000) == 1u, "mandatory 1280x720@60 is frame packing");
  Check(Fp(&Ca, RKG_S3D_SVD_NONE, 1920, 1080, 24000, 0, 74250, 200000) == 1u,
        "mandatory 1080p24 from a DTD (no SVD index) is frame packing");
  Check(Fp(&C0, 0, 1920, 1080, 24000, 0, 74250, 340000) == 0u &&
            Fp(&C0, 1, 1280, 720, 50000, 0, 74250, 340000) == 0u &&
            Fp(&C0, 2, 1280, 720, 60000, 0, 74250, 340000) == 0u,
        "the three mandatory formats are not set when 3D_Present is 0");

  for (I = 0; I < 18u; I++) {
    Check(Fp(&Cb, I, 1024, 768, 60000, 0, 65000, 200000) == ((I < 16u) ? 1u : 0u),
          "B mask all: SVD %u %s frame packing", I, (I < 16u) ? "can use" : "cannot use");
  }
  for (I = 0; I < 5u; I++) {
    Check(Fp(&Cc, I, 1024, 768, 60000, 0, 65000, 200000) == ((I == 0u || I == 2u) ? 1u : 0u),
          "C mask 0x0005: SVD %u %s", I, (I == 0u || I == 2u) ? "is set" : "is clear");
  }
  Check(Fp(&Cd, 1, 1024, 768, 60000, 0, 65000, 200000) == 1u &&
            Fp(&Cd, 3, 1024, 768, 60000, 0, 65000, 200000) == 0u,
        "D 2D_VIC_order: SVD 1 frame packing, SVD 3 top-and-bottom only");
  Check(Fp(&Ca, 0, 1920, 1080, 60000, 1, 74250, 340000) == 0u, "interlaced 1080i60 is never frame packing");
  Check(Fp(&Cb, RKG_S3D_SVD_NONE, 1024, 768, 60000, 0, 65000, 200000) == 0u,
        "a non-SVD mode does not use the SVD bitmap");

  Check(Fp(&Ca, 0, 1920, 1080, 24000, 0, 74250, 200000) == 1u,
        "link: 1080p24 fp clock 148500 khz vs link 200000 khz is allowed");
  Check(Fp(&Cb, 0, 1920, 1080, 60000, 0, 148500, 340000) == 1u,
        "link: 1080p60 fp clock 297000 khz vs link 340000 khz is allowed");
  Check(Fp(&Cb, 0, 1920, 1080, 60000, 0, 148500, 250000) == 0u,
        "link: 1080p60 fp clock 297000 khz vs link 250000 khz is refused");
  Check(Fp(&Ca, 0, 1280, 720, 60000, 0, 74250, 165000) == 1u,
        "link: 720p60 fp clock 148500 khz vs link 165000 khz is allowed");
  Check(Fp(&Ca, 0, 1280, 720, 60000, 0, 74250, 140000) == 0u,
        "link: 720p60 fp clock 148500 khz vs link 140000 khz is refused");
  Check(Fp(&Cb, 0, 1024, 768, 60000, 0, 300000, 800000) == 1u &&
            Fp(&Cb, 0, 1024, 768, 60000, 0, 300001, 800000) == 0u,
        "the source-side 600000 khz cap is applied even above a faster sink");
}

// =====================================================================================================================
// S3 帧封装时序：输出模式、右视图行与 VOP2 时序字
// =====================================================================================================================
static RKG_DISP_EDID_MODE
Mode2d (uint32_t Clock, uint16_t Hd, uint16_t Hss, uint16_t Hse, uint16_t Ht,
        uint16_t Vd, uint16_t Vss, uint16_t Vse, uint16_t Vt, uint8_t Vic)
{
  RKG_DISP_EDID_MODE M;

  memset(&M, 0, sizeof(M));
  M.ClockKhz = Clock;
  M.HDisplay = Hd;
  M.HSyncStart = Hss;
  M.HSyncEnd = Hse;
  M.HTotal = Ht;
  M.VDisplay = Vd;
  M.VSyncStart = Vss;
  M.VSyncEnd = Vse;
  M.VTotal = Vt;
  M.HSyncPositive = 1;
  M.VSyncPositive = 1;
  M.Vic = Vic;
  return M;
}

static void
CheckFpTiming (const RKG_DISP_EDID_MODE *In, uint32_t Clock, uint16_t Vd, uint16_t Vss, uint16_t Vse, uint16_t Vt,
               uint32_t RightLine, uint32_t GapLines, uint32_t HtHs, uint32_t Hact, uint32_t VtVs, uint32_t Vact,
               const char *Name)
{
  RKG_DISP_EDID_MODE Out;
  RKG_DISP_BASE_WRITE Wr[7];
  uint32_t Right = 0;
  uint32_t Gap = 0;
  uint32_t Bg = 0;
  uint32_t Pol = 0;
  uint32_t Count;

  memset(&Out, 0, sizeof(Out));
  memset(Wr, 0, sizeof(Wr));
  Check(RkgS3dTiming(In, &Out, &Right, &Gap) == 1u && Out.ClockKhz == Clock &&
            Out.HDisplay == In->HDisplay && Out.HSyncStart == In->HSyncStart && Out.HSyncEnd == In->HSyncEnd &&
            Out.HTotal == In->HTotal && Out.VDisplay == Vd && Out.VSyncStart == Vss && Out.VSyncEnd == Vse &&
            Out.VTotal == Vt && Out.Vic == In->Vic && Right == RightLine && Gap == GapLines,
        "%s output timing: clock %u khz, vertical %u/%u/%u/%u, right line %u, gap %u", Name, Clock, Vd, Vss, Vse,
        Vt, RightLine, GapLines);
  Count = RkgDispCalcVpTiming(0, &Out, 0, Wr, (uint32_t)(sizeof(Wr) / sizeof(Wr[0])), &Bg, &Pol);
  Check(Count == 5u && Wr[0].Val == HtHs && Wr[1].Val == Hact && Wr[2].Val == VtVs && Wr[3].Val == Vact,
        "%s VOP2 words: HTOTAL_HS_END 0x%08X, HACT_ST_END 0x%08X, VTOTAL_VS_END 0x%08X, VACT_ST_END 0x%08X",
        Name, HtHs, Hact, VtVs, Vact);
}

static void
TestTiming (void)
{
  RKG_DISP_EDID_MODE P24 = Mode2d(74250, 1920, 2558, 2602, 2750, 1080, 1084, 1089, 1125, 32);
  RKG_DISP_EDID_MODE P60 = Mode2d(74250, 1280, 1390, 1430, 1650, 720, 725, 730, 750, 4);
  RKG_DISP_EDID_MODE P50 = Mode2d(74250, 1280, 1720, 1760, 1980, 720, 725, 730, 750, 19);

  Section("DSP-TOP-S3D frame packing timing");
  CheckFpTiming(&P24, 148500, 2205, 2209, 2214, 2250, 1125, 45, 0x0ABE002Cu, 0x00C00840u, 0x08CA0005u,
                0x002908C6u, "1920x1080@24");
  CheckFpTiming(&P60, 148500, 1470, 1475, 1480, 1500, 750, 30, 0x06720028u, 0x01040604u, 0x05DC0005u,
                0x001905D7u, "1280x720@60");
  CheckFpTiming(&P50, 148500, 1470, 1475, 1480, 1500, 750, 30, 0x07BC0028u, 0x01040604u, 0x05DC0005u,
                0x001905D7u, "1280x720@50");
}

// =====================================================================================================================
// S4 厂商信息帧：字节、校验和与控制器字
// =====================================================================================================================
static void
CheckVsi (uint32_t Kind, const uint8_t *Bytes, uint32_t Len, const uint32_t *Words, uint32_t Count, const char *Name)
{
  uint8_t Buf[16];
  uint32_t Out[4];
  uint32_t GotLen;
  uint32_t GotCount;
  uint32_t Sum = 0;
  uint32_t I;

  memset(Buf, 0xA5, sizeof(Buf));
  memset(Out, 0xA5, sizeof(Out));
  GotLen = RkgS3dVsiPack(Kind, Buf, sizeof(Buf));
  for (I = 0; I < Len; I++) {
    Sum = (Sum + Bytes[I]) & 0xFFu;
  }
  GotCount = RkgS3dVsiWords(Buf, GotLen, Out, (uint32_t)(sizeof(Out) / sizeof(Out[0])));
  Check(GotLen == Len && memcmp(Buf, Bytes, Len) == 0 && Sum == 0u, "%s bytes: checksum makes the frame sum zero", Name);
  Check(GotCount == Count && memcmp(Out, Words, Count * sizeof(uint32_t)) == 0, "%s controller words match", Name);
}

static void
TestVsi (void)
{
  static const uint8_t FpBytes[] = { 0x81, 0x01, 0x05, 0x2A, 0x03, 0x0C, 0x00, 0x40, 0x00 };
  static const uint32_t FpWords[] = { 0x00050181u, 0x000C032Au, 0x00000040u };
  static const uint8_t T2dBytes[] = { 0x81, 0x01, 0x04, 0x6B, 0x03, 0x0C, 0x00, 0x00 };
  static const uint32_t T2dWords[] = { 0x00040181u, 0x000C036Bu, 0x00000000u };
  uint8_t Buf[16];
  uint32_t Words[3];

  Section("DSP-TOP-S3D vendor infoframe");
  CheckVsi(RKG_S3D_VSI_FRAME_PACKING, FpBytes, sizeof(FpBytes), FpWords, 3, "3d frame packing");
  CheckVsi(RKG_S3D_VSI_2D_TRAILER, T2dBytes, sizeof(T2dBytes), T2dWords, 3, "2d trailer");
  memset(Buf, 0xA5, sizeof(Buf));
  memset(Words, 0xA5, sizeof(Words));
  Check(RkgS3dVsiPack(99u, Buf, sizeof(Buf)) == 0u && Buf[0] == 0xA5u, "an unknown frame kind writes nothing");
  Check(RkgS3dVsiWords(FpBytes, sizeof(FpBytes), Words, 2u) == 0u && Words[0] == 0xA5A5A5A5u,
        "a two-word buffer is too small and writes nothing");
}

// =====================================================================================================================
// S5 立体主表面布局：右视图偏移与内核核对顺序
// =====================================================================================================================
static void
CheckSurf (uint32_t Height, uint32_t Pitch, uint64_t Modifier, uint32_t ArraySize, uint32_t Flags,
           uint64_t RightOffset, uint64_t AllocSize, uint32_t WantOk, uint32_t WantReason, const char *Name)
{
  uint32_t Reason = 0xFFFFFFFFu;
  uint32_t Got = RkgS3dSurfCheck(1920, Height, Pitch, Modifier, ArraySize, Flags, RightOffset, AllocSize, &Reason);

  Check(Got == WantOk && Reason == WantReason, "%s: %s", Name, RkgS3dSurfReasonName(WantReason));
}

static void
TestSurface (void)
{
  const uint64_t Afbc = 0x0800000000000051ull;
  const uint64_t View1080 = 7680ull * 1080ull;
  const uint64_t Right1080 = 8294400ull;

  Section("DSP-TOP-S3D stereo surface layout");
  Check(RkgS3dRightOffset(7680, 1080) == 8294400ull, "1920x1080 pitch 7680: right view offset 8294400");
  Check(RkgS3dRightOffset(5120, 720) == 3686400ull, "1280x720 pitch 5120: right view offset 3686400");
  Check(RkgS3dRightOffset(5632, 768) == 4325376ull, "1366x768 pitch 5632: right view offset 4325376");
  Check(RkgS3dRightOffset(1024, 5) == 8192ull, "pitch 1024 height 5: the offset is rounded up to 8192");

  CheckSurf(1080, 7680, 0, 2, RKG_S3D_SURF_F_STEREO, Right1080, Right1080 + View1080, 1, RKG_S3D_SURF_OK,
            "valid 1920x1080 stereo layout");
  CheckSurf(1080, 7680, 0, 2, 3, Right1080, Right1080 + View1080, 0, RKG_S3D_SURF_BAD_FLAGS,
            "reject Flags 3: an unknown high bit is set");
  Check(strcmp(RkgS3dSurfReasonName(RKG_S3D_SURF_BAD_FLAGS), "unknown Flags bits are set") == 0,
        "surface reason name for unknown Flags bits is stable");
  CheckSurf(1080, 7680, Afbc, 2, RKG_S3D_SURF_F_STEREO, Right1080, Right1080 + View1080, 0,
            RKG_S3D_SURF_BAD_MODIFIER, "reject AFBC modifier");
  CheckSurf(1080, 7680, 0, 1, RKG_S3D_SURF_F_STEREO, Right1080, Right1080 + View1080, 0,
            RKG_S3D_SURF_BAD_ARRAY_SIZE, "reject ArraySize 1");
  CheckSurf(1080, 7680, 0, 2, RKG_S3D_SURF_F_STEREO, Right1080 + 4, Right1080 + View1080 + 4096, 0,
            RKG_S3D_SURF_BAD_ALIGNMENT, "reject a non-4096-multiple RightOffset");
  CheckSurf(1080, 7680, 0, 2, RKG_S3D_SURF_F_STEREO, 4096, 8192 + View1080, 0,
            RKG_S3D_SURF_SMALL_OFFSET, "reject RightOffset smaller than one view");
  CheckSurf(1080, 7680, 0, 2, RKG_S3D_SURF_F_STEREO, Right1080, Right1080 + View1080 - 1, 0,
            RKG_S3D_SURF_ALLOCATION_SHORT, "reject a right view running past the allocation");
  CheckSurf(1080, 7680, Afbc, 1, RKG_S3D_SURF_F_STEREO, Right1080 + 4, 0, 0, RKG_S3D_SURF_BAD_MODIFIER,
            "order: modifier is reported before ArraySize, alignment and size");
  CheckSurf(1080, 7680, 0, 1, RKG_S3D_SURF_F_STEREO, Right1080 + 4, 0, 0, RKG_S3D_SURF_BAD_ARRAY_SIZE,
            "order: ArraySize is reported before alignment and size");
  CheckSurf(1080, 7680, 0, 2, RKG_S3D_SURF_F_STEREO, Right1080 + 4, 0, 0, RKG_S3D_SURF_BAD_ALIGNMENT,
            "order: alignment is reported before the two size checks");
  CheckSurf(1080, 7680, 0, 2, RKG_S3D_SURF_F_STEREO, 4096, 0, 0, RKG_S3D_SURF_SMALL_OFFSET,
            "order: the lower bound is reported before the allocation size");
  CheckSurf(1080, 7680, 0, 1, 0, 0, View1080, 0, RKG_S3D_SURF_NOT_STEREO,
            "stereo flag clear and RightOffset 0: hand back to the existing non-stereo check");
}

// =====================================================================================================================
// S6 窗口几何：设计第 7 条的五种组合与不允许的 Flag 组合
// =====================================================================================================================
static RKG_S3D_WIN_IN
WinBase (void)
{
  RKG_S3D_WIN_IN In;

  memset(&In, 0, sizeof(In));
  In.SourceStereo = 1;
  In.AllocationStereo = 1;
  In.FlipStereo = 1;
  In.BaseAddress = 0x10000000ull;
  In.RightOffset = 0x007E9000ull;
  In.Width = 1920;
  In.Height = 1080;
  In.RightLine = 1125;
  return In;
}

static int
WindowIs (const RKG_S3D_WINDOW *W, uint32_t Enable, uint64_t Address, uint32_t Y, uint32_t Width, uint32_t Height)
{
  if (Enable == 0u) {
    return W->Enable == 0u && W->Address == 0u && W->X == 0u && W->Y == 0u && W->Width == 0u && W->Height == 0u;
  }
  return W->Enable == 1u && W->Address == Address && W->X == 0u && W->Y == Y && W->Width == Width && W->Height == Height;
}

static void
CheckWindows (const RKG_S3D_WIN_IN *In, uint32_t Verdict, uint64_t MainAddress, uint32_t RightEnable,
              uint64_t RightAddress, const char *Name)
{
  RKG_S3D_WIN_OUT Out;
  uint32_t Ok;

  memset(&Out, 0xA5, sizeof(Out));
  Ok = RkgS3dWindows(In, &Out);
  Check(Ok == 1u && Out.Verdict == Verdict &&
            WindowIs(&Out.Main, 1u, MainAddress, 0u, In->Width, In->Height) &&
            WindowIs(&Out.Right, RightEnable, RightAddress, (RightEnable != 0u) ? In->RightLine : 0u,
                     (RightEnable != 0u) ? In->Width : 0u, (RightEnable != 0u) ? In->Height : 0u),
        "%s: verdict %s, main 0x%llX, right %s 0x%llX", Name, RkgS3dWinVerdictName(Verdict),
        (unsigned long long)MainAddress, (RightEnable != 0u) ? "on" : "off", (unsigned long long)RightAddress);
}

static void
TestWindows (void)
{
  RKG_S3D_WIN_IN In;
  const uint64_t Base = 0x10000000ull;
  const uint64_t Right = Base + 0x007E9000ull;

  Section("DSP-TOP-S3D stereo windows");
  In = WinBase();
  CheckWindows(&In, RKG_S3D_WIN_BOTH, Base, 1u, Right, "stereo source + stereo allocation + FlipStereo");
  Check(strcmp(RkgS3dWinVerdictName(RKG_S3D_WIN_BOTH), "both views") == 0,
        "window verdict name for both views is stable");

  In = WinBase();
  In.AllocationStereo = 0;
  In.FlipStereo = 0;
  CheckWindows(&In, RKG_S3D_WIN_MONO_ON_STEREO, Base, 1u, Base, "stereo source + mono allocation");

  In = WinBase();
  In.FlipStereo = 0;
  In.FlipStereoTemporaryMono = 1;
  CheckWindows(&In, RKG_S3D_WIN_TEMPMONO_UNEXPECTED, Base, 1u, Base, "stereo source + FlipStereoTemporaryMono");

  In = WinBase();
  In.SourceStereo = 0;
  In.FlipStereo = 0;
  In.FlipStereoPreferRight = 1;
  CheckWindows(&In, RKG_S3D_WIN_PREFER_RIGHT, Right, 0u, 0u, "mono source + stereo allocation + PreferRight");

  In = WinBase();
  In.SourceStereo = 0;
  In.FlipStereo = 0;
  CheckWindows(&In, RKG_S3D_WIN_LEFT, Base, 0u, 0u, "mono source + stereo allocation without PreferRight");

  In = WinBase();
  In.FlipStereoTemporaryMono = 1;
  CheckWindows(&In, RKG_S3D_WIN_TEMPMONO_UNEXPECTED, Base, 1u, Base,
               "FlipStereo and FlipStereoTemporaryMono together: unexpected mono wins");
}

// =====================================================================================================================
int
main (void)
{
  TestVsdb();
  TestModeFp();
  TestTiming();
  TestVsi();
  TestSurface();
  TestWindows();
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

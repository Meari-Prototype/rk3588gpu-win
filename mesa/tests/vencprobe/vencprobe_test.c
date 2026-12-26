/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_test.c：编码探针纯逻辑部分的电脑单测。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VENC
 *
 * 本文件只测不依赖设备的部分（vencprobe_core.h 与 vencprobe_kmt.h 开头的一节）：两种源图样、PSNR、MD5 与语法核对，
 * 映射返回值的判定与日志的累积。
 * 它们不调 D3DKMT*，所以电脑上不装本驱动也能运行；探针自己访问编码节点的那几组在开发板上
 * 运行，两组分开。
 *
 * 用例：
 *   - 语法核对用 vdecprobe_gen.h 生成的 I_PCM 关键帧与全跳过 P 帧（176x144、1920x1080）：
 *     参数集字段与片头字段逐项与生成器写下的取值相同，NAL 数与片数正确；
 *   - 故意改坏一处的码流被判出：SPS 的 level_idc、PPS 的 deblocking_filter_control_present_flag、
 *     IDR 片的 NAL 头类型，各自的判据与字段名；
 *   - 两种图样的确定性：同一帧号两次写出的字节相同、不同帧号不同；图样 A 与 VpgVecLuma、
 *     VpgVecCb、VpgVecCr 逐像素相同；图样 B 的每帧水平平移 4 像素（色度 2 像素）；
 *   - PSNR：相同记 99 dB，几种已知差值的取值与手算相同，行距不同的两个平面也能比；
 *   - MD5：RFC 1321 附录 A.5 的七个测试串，以及分块传入数据与一次传入完的摘要相同；
 *   - 段表：六段的次序、尺寸、profile、图样、帧数与每帧的帧类型（含 edge 段的两种尺寸）；
 *     按尺寸切拍（edge 段两拍、其余一拍，每帧恰好在一拍里）；语法期望的推导（Table A-1 的 level、
 *     各段的熵编码与 8x8 变换、片类型、距 IDR 的帧数与 idr_pic_id）；护栏页的核对；.md5 一行的写读往返；
 *     按片段取驱动日志的行（第一条与最后一条、只认本进程）；D3DKMT 层不依赖设备的一节（单元 3 编码节点的按名查找与
 *     原因串格式化、映射返回值的判定、一步的日志跨两块、格式拒绝行的期望片段，取开发板实测输入）；编码库真实写出的
 *     参数集（vencprobe_dump_data.h）接一个 IDR 片头走语法核对；判据的两个换算：QP 对应的 PSNR 下限、0x400C 换算的平均 QP。
 *   - HEVC 的段表与几何（五个尺寸的编码宽高、裁剪窗偏移、CTU 数与 8×8 块数）；编码库对五个尺寸写出的
 *     参数集走语法核对（首个 NAL 是 VPS、SPS 与 PPS 的各项、三件编码器约定）；解码探针的两段 8 位向量
 *     （参数集加全部片段）走同一份核对，并从向量改四处期望与截断 SPS 各造一处失败；平均 QP 换除数的三例。
 *   - 码率组：五种配置的表与 -rc 的取值解析；一段 270 帧、每 60 帧一个 IDR 的段表；序列 A 的累计位数、kbps 与 err 的文本；
 *     CBR、峰值受限 VBR、平均 QP、低延迟的单帧上限与加量四类判据的边界值；顶到上下限的计数与累计行整行。
 *     期望值取自参考脚本 vencprobe2_ref.py 第 2、3 节（末行 SELFCHECK OK）。
 *   - 两核组：两个编码上下文各连续提交时每帧的期望编码核与两核的启动数、VIDEO_STATE 第 6 版的字段偏移、
 *     读数的前置判定（含开发板实测的第 4 版读数）、一次运行的三项判定（含计数回绕）、一段码流与参照的比对。
 *     期望值取自参考脚本 mcore_probe_ref.py 第 2、3、4b 节。
 *   - 故障组：驱动日志行首时刻的解析（开发板实测的两次复位）、一次故障运行的四项判定（含开发板实测的整个故障
 *     一步、故障落错核、另一个核的复位行、计数回绕、坏帧判为完成、某一遍与参照不同、另一个上下文被置为出错、
 *     没有帧落在复位期间、复位比一帧还短、复位两行没凑齐）。
 *   - -fault 的 fault_hwtimeout：失败一帧之后的复位路（开发板实测的同步软复位一路：fence 2959、没有复位行、复位计数
 *     1 -> 1；复位工作项开始、做完与失败；编码核 1 的两种行；别的栅栏号与进程；读不到计数与计数对不上）。
 *   - JPEG 编码组（vencprobe_jpege.h）：两种图样第 0 帧的关键取值；六种输入的写法（NV12、I420、YUY2、
 *     UYVY 的字节次序与 BGRA、RGBA 的换回值）；RGB 的亮度参照与交换 R、B 的参照；NV12 的行距与底部
 *     填充；平面的顺时针与逆时针旋转；PSNR 下限表（图样 A 上限 45、图样 B 各组合、RGB 的余量与没有
 *     表项的组合）；标记结构核对（最小合法流、DRI 与 RST、RST 次序、缺 EOI、EOI 之后多字节、数据里的
 *     其它标记、FF 填充、SOF0 采样）与段尾核对（非末段的 RST0+K、末段按"末段 EOI 由硬件写"的推断）；用例表
 *     与输入布局。期望值取自参考脚本 jpege_task_ref.py 第 7、9 节（末行 SELFCHECK OK），标记与段尾用例是
 *     手写的最小码流。
 *   - 自测码流的数据头（vencprobe_jpege_data.h）：-selftest 两项 JPEG 的六个数组（single 的头 624 字节
 *     与熵编码段 507 字节、parts3 的头 616 字节与三段熵编码段 4706、4863、1868 字节）的长度与 CRC32 等于
 *     常量；头接各段熵编码段、末尾补 EOI 之后经 VpjMarkers 合格（single 记 Rst 0、Dri 0、App0 1，parts3
 *     记 Rst 2、Dri 18、App0 0，宽高都是 136x72）；parts3 第 0、1 段以 FF D0、FF D1 结尾（VpjPartTail）。
 *     期望值取自参考脚本 jpege_task_ref.py 第 8 节。
 *
 * 程序返回 0 表示全过，返回 1 表示有失败；build-tests.ps1 在 x64 档编完立即运行它，
 * 失败即构建失败。输出为英文。
 */

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vencprobe_core.h"
#include "vencprobe_jpege.h"      /* JPEG 各组的纯逻辑：输入格式号取 venc_jpeg.h，常量两边同一份 */
#include "vencprobe_jpege_data.h" /* -selftest 两项 JPEG 的自测码流：vencprobe_jpege_gen.py 生成，不手改 */
#define VPK_LOGIC_ONLY            /* 只取 D3DKMT 层里不依赖设备的一节：节点按名查找、映射判定、日志累积、拒绝行原文 */
#include "vencprobe_kmt.h"
#include "../vdecprobe/vdecprobe_hevc_vectors.h"
#include "venc_h264.h"
#include "venc_h265.h"
#include "vepu580_regs.h"
#include "venc_wtab.h"

/* 编码库写出的真实参数集与序列状态：vencprobe -dump -c 生成的数据头。同一份数据头另有内核单测与库的向量单测
   两个消费者，各自只读其中几项；本程序只读参数集、配置与序列状态，其余数组未用，clang 的未用常量警告在这一处关掉。 */
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-const-variable"
#endif
#include "vencprobe_dump_data.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

/* 共享头的 VIDEO_STATE 第 6 版：布局一项按它核对字段偏移。vencprobe_kmt.h 已包含本头，这里显式保留以表明依赖。 */
#include "rk3588gpu_wddm.h"

static int g_pass;
static int g_fail;
static char g_why[256];

static void
Why (const char *Fmt, ...)
{
  va_list Ap;

  va_start (Ap, Fmt);
  vsnprintf (g_why, sizeof (g_why), Fmt, Ap);
  va_end (Ap);
}

static void
Expect (const char *Name, int Ok)
{
  if (Ok != 0) {
    printf ("TEST %s PASS\n", Name);
    g_pass++;
    return;
  }
  printf ("TEST %s FAIL  %s\n", Name, g_why);
  g_fail++;
}

/* ---- 语法核对 ---------------------------------------------------------------------------------------------------- */

#define VPC_TEST_W 176u
#define VPC_TEST_H 144u

/* 按生成器的取值填一份期望。Skip 非 0 时是全跳过的 P 帧。 */
static VPC_SYNTAX_WANT
GenWant (uint32_t Width, uint32_t Height, int Skip)
{
  VPC_SYNTAX_WANT Want;

  memset (&Want, 0, sizeof (Want));
  Want.Width                    = Width;
  Want.Height                   = Height;
  Want.ProfileIdc               = 66u;
  Want.ConstraintFlags          = 0u;
  Want.LevelIdc                 = 40u;
  Want.PocOrderCntType          = 2u;
  Want.MaxNumRefFrames          = 1u;
  Want.FrameMbsOnlyFlag         = 1u;
  Want.Direct8x8InferenceFlag   = 1u;
  Want.EntropyCodingMode        = 0u;
  Want.Transform8x8             = 0u;
  Want.WeightedPred             = 0u;
  Want.DeblockingControlPresent = 1u;
  Want.SliceKind                = (Skip != 0) ? 0u : 2u;
  Want.IsIdr                    = (Skip != 0) ? 0u : 1u;
  Want.FramesSinceIdr           = (Skip != 0) ? 1u : 0u;
  Want.IdrPicId                 = 0u;
  Want.Qp                       = 26u;
  Want.DisableDeblocking        = 1u;
  return Want;
}

/* 生成一段码流；失败时返回 NULL。 */
static uint8_t *
BuildStream (uint32_t Width, uint32_t Height, int Skip, size_t *Len)
{
  VPG_SEQ Seq;
  size_t  Need = 0;
  uint8_t *Buf;

  *Len = 0;
  if (VpgSeqInit (&Seq, Width, Height) != VPG_OK) {
    return NULL;
  }
  if (VpgWriteStream (&Seq, Skip, NULL, 0, &Need) != VPG_OK) {
    return NULL;
  }
  Buf = (uint8_t *)malloc (Need);
  if (Buf == NULL) {
    return NULL;
  }
  if (VpgWriteStream (&Seq, Skip, Buf, Need, Len) != VPG_OK) {
    free (Buf);
    return NULL;
  }
  return Buf;
}

/* 找第一个类型为 Type 的 NAL；找到时返回 1。 */
static int
FindNal (const uint8_t *Data, size_t Bytes, uint32_t Type, VPH_NAL *Nal)
{
  size_t  Pos = 0;
  VPH_NAL Cur;

  while (VphNextNal (Data, Bytes, &Pos, &Cur) != 0) {
    if ((uint32_t)(Data[Cur.Header] & 0x1Fu) == Type) {
      *Nal = Cur;
      return 1;
    }
  }
  return 0;
}

static void
TestSyntax (const char *Name, uint32_t Width, uint32_t Height, int Skip)
{
  VPC_SYNTAX      Syn;
  VPC_SYNTAX_WANT Want = GenWant (Width, Height, Skip);
  size_t          Len = 0;
  uint8_t        *Buf = BuildStream (Width, Height, Skip, &Len);
  char            Label[96];
  int             Rc;

  if (Buf == NULL) {
    Why ("stream generation failed for %ux%u", Width, Height);
    snprintf (Label, sizeof (Label), "%s-build", Name);
    Expect (Label, 0);
    return;
  }
  Rc = VpcCheckSyntax (Buf, Len, &Want, &Syn);

  snprintf (Label, sizeof (Label), "%s-verdict", Name);
  Why ("rc %d err %d at %s diffs %u first %s want %lld got %lld", Rc, Syn.Err,
       (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.DiffCount,
       (Syn.DiffStored != 0u) ? Syn.Diff[0].Field : "-",
       (Syn.DiffStored != 0u) ? (long long)Syn.Diff[0].Want : 0ll,
       (Syn.DiffStored != 0u) ? (long long)Syn.Diff[0].Got : 0ll);
  Expect (Label, (Rc == VPC_SYNTAX_OK) && (Syn.DiffCount == 0u));

  snprintf (Label, sizeof (Label), "%s-nals", Name);
  Why ("nal count %u, slices %u", Syn.NalCount, Syn.SliceCount);
  Expect (Label, (Syn.NalCount == 3u) && (Syn.SliceCount == 1u));

  snprintf (Label, sizeof (Label), "%s-sps", Name);
  Why ("profile %u level %u %ux%u mbs %u", Syn.Sps.ProfileIdc, Syn.Sps.LevelIdc, Syn.Sps.Width,
       Syn.Sps.Height, Syn.Sps.PicWidthInMbs);
  Expect (Label, (Syn.Sps.ProfileIdc == 66u) && (Syn.Sps.LevelIdc == 40u) &&
                    (Syn.Sps.Width == Width) && (Syn.Sps.Height == Height) &&
                    (Syn.Sps.PicWidthInMbs == (Width / 16u)) &&
                    (Syn.Sps.PicOrderCntType == 2u) && (Syn.Sps.MaxNumRefFrames == 1u));

  snprintf (Label, sizeof (Label), "%s-pps", Name);
  Why ("entropy %u transform8x8 %u deblock present %u", Syn.Pps.EntropyCodingModeFlag,
       Syn.Pps.Transform8x8ModeFlag, Syn.Pps.DeblockingFilterControlPresentFlag);
  Expect (Label, (Syn.Pps.EntropyCodingModeFlag == 0u) && (Syn.Pps.Transform8x8ModeFlag == 0u) &&
                    (Syn.Pps.DeblockingFilterControlPresentFlag == 1u) &&
                    (Syn.Pps.NumSliceGroupsMinus1 == 0u));

  snprintf (Label, sizeof (Label), "%s-slice", Name);
  Why ("type %u kind %u idr %u frame_num %u qp_delta %d deblock %u",
       Syn.Slice.SliceType, VphSliceTypeKind (Syn.Slice.SliceType), Syn.Slice.IdrPicFlag,
       Syn.Slice.FrameNum, Syn.Slice.SliceQpDelta, Syn.Slice.DisableDeblockingFilterIdc);
  Expect (Label, (Syn.Slice.IdrPicFlag == Want.IsIdr) && (Syn.Slice.FrameNum == Want.FramesSinceIdr) &&
                    (Syn.Slice.IdrPicId == 0u) && (Syn.Slice.SliceQpDelta == 0) &&
                    (Syn.Slice.DisableDeblockingFilterIdc == 1u) &&
                    (VphSliceTypeKind (Syn.Slice.SliceType) == Want.SliceKind));
  free (Buf);
}

/* 改坏 SPS 的 level_idc：解析仍成立，核对报该字段不符。 */
static void
TestSyntaxCorruptSps (void)
{
  VPC_SYNTAX      Syn;
  VPC_SYNTAX_WANT Want = GenWant (VPC_TEST_W, VPC_TEST_H, 0);
  size_t          Len = 0;
  uint8_t        *Buf = BuildStream (VPC_TEST_W, VPC_TEST_H, 0, &Len);
  VPH_NAL         Nal;
  int             Rc;
  int             Found = 0;
  uint32_t        I;

  if ((Buf == NULL) || (FindNal (Buf, Len, 7u, &Nal) == 0)) {
    Why ("no SPS in the generated stream");
    Expect ("syntax-corrupt-sps", 0);
    free (Buf);
    return;
  }
  /* NAL 头之后依次是 profile_idc、constraint 标志、level_idc。 */
  Buf[Nal.Payload + 2u] = 0x1Eu; /* level_idc 30 */
  Rc = VpcCheckSyntax (Buf, Len, &Want, &Syn);
  for (I = 0; I < Syn.DiffStored; I++) {
    if ((strcmp (Syn.Diff[I].Field, "sps.level_idc") == 0) && (Syn.Diff[I].Want == 40) &&
        (Syn.Diff[I].Got == 30)) {
      Found = 1;
    }
  }
  Why ("rc %d err %d at %s diffs %u level filed %d", Rc, Syn.Err,
       (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.DiffCount, Found);
  Expect ("syntax-corrupt-sps", (Rc == VPC_SYNTAX_MISMATCH) && (Found != 0) &&
                                 (Syn.Sps.LevelIdc == 30u) && (Syn.Sps.Width == VPC_TEST_W));
  free (Buf);
}

/* 改坏 PPS 的 deblocking_filter_control_present_flag：解析仍成立，核对报该字段不符。 */
static void
TestSyntaxCorruptPps (void)
{
  VPC_SYNTAX      Syn;
  VPC_SYNTAX_WANT Want = GenWant (VPC_TEST_W, VPC_TEST_H, 0);
  size_t          Len = 0;
  uint8_t        *Buf = BuildStream (VPC_TEST_W, VPC_TEST_H, 0, &Len);
  VPH_NAL         Nal;
  int             Rc;
  int             Found = 0;
  uint32_t        I;

  if ((Buf == NULL) || (FindNal (Buf, Len, 8u, &Nal) == 0)) {
    Why ("no PPS in the generated stream");
    Expect ("syntax-corrupt-pps", 0);
    free (Buf);
    return;
  }
  /*
   * PPS 的第二个 RBSP 字节：前两位是 weighted_bipred_idc，接着三个 se(v) 各为 0，
   * 第六位（0x04）是 deblocking_filter_control_present_flag，把它清掉。
   */
  Buf[Nal.Payload + 1u] = (uint8_t)(Buf[Nal.Payload + 1u] & (uint8_t)~0x04u);
  Rc = VpcCheckSyntax (Buf, Len, &Want, &Syn);
  for (I = 0; I < Syn.DiffStored; I++) {
    if (strcmp (Syn.Diff[I].Field, "pps.deblocking_filter_control_present") == 0) {
      Found = 1;
    }
  }
  Why ("rc %d err %d at %s diffs %u deblock filed %d present %u", Rc, Syn.Err,
       (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.DiffCount, Found,
       Syn.Pps.DeblockingFilterControlPresentFlag);
  Expect ("syntax-corrupt-pps", (Rc == VPC_SYNTAX_MISMATCH) && (Found != 0) &&
                                 (Syn.Pps.DeblockingFilterControlPresentFlag == 0u));
  free (Buf);
}

/* 把 IDR 片的 NAL 头写成非 IDR 片：核对该判出片头的字段不符。 */
static void
TestSyntaxCorruptSlice (void)
{
  VPC_SYNTAX      Syn;
  VPC_SYNTAX_WANT Want = GenWant (VPC_TEST_W, VPC_TEST_H, 0);
  size_t          Len = 0;
  uint8_t        *Buf = BuildStream (VPC_TEST_W, VPC_TEST_H, 0, &Len);
  VPH_NAL         Nal;
  int             Rc;

  if ((Buf == NULL) || (FindNal (Buf, Len, 5u, &Nal) == 0)) {
    Why ("no IDR slice in the generated stream");
    Expect ("syntax-corrupt-slice", 0);
    free (Buf);
    return;
  }
  Buf[Nal.Header] = (uint8_t)((Buf[Nal.Header] & 0xE0u) | 1u); /* nal_ref_idc 不变、type 1 */
  Rc = VpcCheckSyntax (Buf, Len, &Want, &Syn);
  Why ("rc %d err %d at %s diffs %u idr %u", Rc, Syn.Err,
       (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.DiffCount, Syn.Slice.IdrPicFlag);
  Expect ("syntax-corrupt-slice", (Rc != VPC_SYNTAX_OK));
  free (Buf);
}

/* 没有参数集、没有片的码流按结构不成立处理。 */
static void
TestSyntaxEmpty (void)
{
  VPC_SYNTAX      Syn;
  VPC_SYNTAX_WANT Want = GenWant (VPC_TEST_W, VPC_TEST_H, 0);
  static const uint8_t Junk[8] = { 0x00, 0x00, 0x00, 0x01, 0x0Au, 0x11, 0x22, 0x33 };
  int             Rc = VpcCheckSyntax (Junk, sizeof (Junk), &Want, &Syn);

  Why ("rc %d err field %s", Rc, (Syn.ErrField != NULL) ? Syn.ErrField : "-");
  Expect ("syntax-no-params", (Rc == VPC_SYNTAX_BAD_STREAM) && (Syn.ErrField != NULL) &&
                                (strcmp (Syn.ErrField, "no-sps") == 0) && (Syn.NalCount == 1u));
}

/* ---- 源图样 ------------------------------------------------------------------------------------------------------ */

static void
TestPatternA (void)
{
  const uint32_t W = VPC_TEST_W;
  const uint32_t H = VPC_TEST_H;
  size_t   YBytes  = (size_t)W * H;
  size_t   UvBytes = (size_t)W * (H / 2u);
  uint8_t *Y0      = (uint8_t *)malloc (YBytes);
  uint8_t *Y1      = (uint8_t *)malloc (YBytes);
  uint8_t *Uv0     = (uint8_t *)malloc (UvBytes);
  uint8_t *Uv1     = (uint8_t *)malloc (UvBytes);
  uint8_t  Digest0[16];
  uint8_t  Digest1[16];
  char     Hex0[33];
  char     Hex1[33];
  uint32_t X;
  uint32_t Y;
  int      Ok = 1;

  if ((Y0 == NULL) || (Y1 == NULL) || (Uv0 == NULL) || (Uv1 == NULL)) {
    Why ("out of memory");
    Expect ("pattern-A", 0);
    goto Done;
  }
  VpcFillFrame (VPC_PATTERN_A, W, H, 0u, Y0, W, Uv0, W);
  VpcFillFrame (VPC_PATTERN_A, W, H, 0u, Y1, W, Uv1, W);
  Why ("two fills of frame 0 differ");
  Ok = Ok && (memcmp (Y0, Y1, YBytes) == 0) && (memcmp (Uv0, Uv1, UvBytes) == 0);

  VpcMd5 (Y0, YBytes, Digest0);
  VpcMd5 (Y1, YBytes, Digest1);
  VpcMd5Hex (Digest0, Hex0);
  VpcMd5Hex (Digest1, Hex1);
  Why ("md5 %s vs %s", Hex0, Hex1);
  Ok = Ok && (memcmp (Digest0, Digest1, 16u) == 0);

  /* 图样 A 就是解码探针的图样：逐像素与 VpgVecLuma、VpgVecCb、VpgVecCr 相同。 */
  for (Y = 0; (Y < H) && (Ok != 0); Y++) {
    for (X = 0; X < W; X++) {
      if (Y0[(size_t)Y * W + X] != VpgVecLuma (X, Y, W, H, 0u)) {
        Why ("luma (%u,%u) %u want %u", X, Y, Y0[(size_t)Y * W + X], VpgVecLuma (X, Y, W, H, 0u));
        Ok = 0;
        break;
      }
    }
  }
  for (Y = 0; (Y < (H / 2u)) && (Ok != 0); Y++) {
    for (X = 0; X < (W / 2u); X++) {
      if ((Uv0[(size_t)Y * W + 2u * X] != VpgVecCb (0u)) ||
          (Uv0[(size_t)Y * W + 2u * X + 1u] != VpgVecCr (0u))) {
        Why ("chroma (%u,%u) %u/%u", X, Y, Uv0[(size_t)Y * W + 2u * X],
             Uv0[(size_t)Y * W + 2u * X + 1u]);
        Ok = 0;
        break;
      }
    }
  }
  Expect ("pattern-A-contents", Ok);

  /* 帧号变了图样也变：帧 5 的方块右移 40 像素。 */
  VpcFillFrame (VPC_PATTERN_A, W, H, 5u, Y1, W, Uv1, W);
  Why ("frame 0 and frame 5 identical");
  Expect ("pattern-A-frames", memcmp (Y0, Y1, YBytes) != 0);
  Why ("frame 0 chroma constant but frame 5 differs");
  Expect ("pattern-A-chroma-frames", memcmp (Uv0, Uv1, UvBytes) != 0);

Done:
  free (Y0);
  free (Y1);
  free (Uv0);
  free (Uv1);
}

static void
TestPatternB (void)
{
  const uint32_t W = VPC_TEST_W;
  const uint32_t H = VPC_TEST_H;
  size_t   YBytes  = (size_t)W * H;
  size_t   UvBytes = (size_t)W * (H / 2u);
  uint8_t *Y0      = (uint8_t *)malloc (YBytes);
  uint8_t *Y1      = (uint8_t *)malloc (YBytes);
  uint8_t *Uv0     = (uint8_t *)malloc (UvBytes);
  uint8_t *Uv1     = (uint8_t *)malloc (UvBytes);
  uint8_t  Seen[256];
  uint8_t  Digest0[16];
  uint8_t  Digest1[16];
  uint32_t Distinct = 0;
  uint32_t X;
  uint32_t Y;
  uint32_t I;
  int      Ok = 1;

  if ((Y0 == NULL) || (Y1 == NULL) || (Uv0 == NULL) || (Uv1 == NULL)) {
    Why ("out of memory");
    Expect ("pattern-B", 0);
    goto Done;
  }
  VpcFillFrame (VPC_PATTERN_B, W, H, 3u, Y0, W, Uv0, W);
  VpcFillFrame (VPC_PATTERN_B, W, H, 3u, Y1, W, Uv1, W);
  Why ("two fills of frame 3 differ");
  Ok = Ok && (memcmp (Y0, Y1, YBytes) == 0) && (memcmp (Uv0, Uv1, UvBytes) == 0);
  VpcMd5 (Y0, YBytes, Digest0);
  VpcMd5 (Y1, YBytes, Digest1);
  Why ("md5 of the two fills differ");
  Ok = Ok && (memcmp (Digest0, Digest1, 16u) == 0);

  /* 每个像素一个 xorshift 值：取值散开，不是常数也不是简单渐变。 */
  memset (Seen, 0, sizeof (Seen));
  for (I = 0; I < (uint32_t)YBytes; I++) {
    Seen[Y0[I]] = 1u;
  }
  for (I = 0; I < 256u; I++) {
    Distinct += Seen[I];
  }
  Why ("only %u distinct luma values", Distinct);
  Ok = Ok && (Distinct >= 200u);

  /* 遍历性：逐像素与 VpcTexture 相同（同一帧号两次写出即同一纹理）。 */
  for (Y = 0; (Y < H) && (Ok != 0); Y++) {
    for (X = 0; X < W; X++) {
      if (Y0[(size_t)Y * W + X] != VpcLumaB (X, Y, W, 3u)) {
        Why ("texture (%u,%u) %u", X, Y, Y0[(size_t)Y * W + X]);
        Ok = 0;
        break;
      }
    }
  }
  Expect ("pattern-B-contents", Ok);

  /* 帧 4 是帧 3 右移 4 像素后的结果：X 处取帧 3 的 X - 4（左边回来）。 */
  VpcFillFrame (VPC_PATTERN_B, W, H, 4u, Y1, W, Uv1, W);
  Ok = 1;
  for (Y = 0; (Y < H) && (Ok != 0); Y++) {
    for (X = 0; X < W; X++) {
      uint32_t Src = (X + W - VPC_PATTERN_SHIFT) % W;

      if (Y1[(size_t)Y * W + X] != Y0[(size_t)Y * W + Src]) {
        Why ("shift (%u,%u) %u want %u", X, Y, Y1[(size_t)Y * W + X], Y0[(size_t)Y * W + Src]);
        Ok = 0;
        break;
      }
    }
  }
  Expect ("pattern-B-shift-luma", Ok);

  /* 色度平面一半宽，因此每帧平移 2 像素。 */
  Ok = 1;
  for (Y = 0; (Y < (H / 2u)) && (Ok != 0); Y++) {
    for (X = 0; X < (W / 2u); X++) {
      uint32_t Src = (X + (W / 2u) - (VPC_PATTERN_SHIFT / 2u)) % (W / 2u);

      if ((Uv1[(size_t)Y * W + 2u * X] != Uv0[(size_t)Y * W + 2u * Src]) ||
          (Uv1[(size_t)Y * W + 2u * X + 1u] != Uv0[(size_t)Y * W + 2u * Src + 1u])) {
        Why ("shift chroma (%u,%u)", X, Y);
        Ok = 0;
        break;
      }
    }
  }
  Expect ("pattern-B-shift-chroma", Ok);

  /* 图样 A 与 B 不同、相邻帧不同。 */
  VpcFillFrame (VPC_PATTERN_A, W, H, 3u, Y1, W, Uv1, W);
  Why ("pattern A and B identical");
  Expect ("pattern-B-differs-A", memcmp (Y0, Y1, YBytes) != 0);

Done:
  free (Y0);
  free (Y1);
  free (Uv0);
  free (Uv1);
}

/* ---- PSNR -------------------------------------------------------------------------------------------------------- */

static void
TestPsnr (void)
{
  uint8_t Ref[16 * 16];
  uint8_t Got[16 * 16];
  uint8_t Ref8[8 * 8];
  uint8_t Got8[8 * 8];
  uint8_t Padded[16 * 32];
  double  Value;
  uint32_t I;

  memset (Ref, 0, sizeof (Ref));
  memset (Got, 0, sizeof (Got));
  Value = VpcPsnr (Ref, 16u, Got, 16u, 16u, 16u);
  Why ("identical planes give %.4f", Value);
  Expect ("psnr-same", (Value == VPC_PSNR_SAME));

  memset (Got, 16, sizeof (Got));
  Value = VpcPsnr (Ref, 16u, Got, 16u, 16u, 16u);
  Why ("0 vs 16 gives %.4f, want 24.0484", Value);
  Expect ("psnr-16", (fabs (Value - 24.0484) < 1e-3));

  memset (Got, 255, sizeof (Got));
  Value = VpcPsnr (Ref, 16u, Got, 16u, 16u, 16u);
  Why ("0 vs 255 gives %.4f, want 0", Value);
  Expect ("psnr-255", (fabs (Value - 0.0) < 1e-6));

  /* 8x8 里一个像素差 1：均方误差 1/64。 */
  memset (Ref8, 0, sizeof (Ref8));
  memset (Got8, 0, sizeof (Got8));
  Got8[0] = 1u;
  Value = VpcPsnr (Ref8, 8u, Got8, 8u, 8u, 8u);
  Why ("one pixel off by 1 gives %.4f, want 66.1926", Value);
  Expect ("psnr-one-pixel", (fabs (Value - 66.1926) < 1e-3));

  /* 8x8 里 48 个像素差 2：均方误差 3。 */
  memset (Ref8, 0, sizeof (Ref8));
  memset (Got8, 0, sizeof (Got8));
  for (I = 0; I < 48u; I++) {
    Got8[I] = 2u;
  }
  Value = VpcPsnr (Ref8, 8u, Got8, 8u, 8u, 8u);
  Why ("48 pixels off by 2 gives %.4f, want 43.3596", Value);
  Expect ("psnr-mixed", (fabs (Value - 43.3596) < 1e-3));

  /* 行距不同、方向不同的两个平面：按行距取像素，结果与同一行距时相同。 */
  memset (Padded, 0, sizeof (Padded));
  for (I = 0; I < 16u; I++) {
    memset (Padded + ((size_t)I * 32u), 4, 16u);
  }
  memset (Got, 0, sizeof (Got));
  Value = VpcPsnr (Padded, 32u, Got, 16u, 16u, 16u);
  Why ("stride 32 vs 16 gives %.4f, want 36.0896", Value);
  Expect ("psnr-stride", (fabs (Value - 36.0896) < 1e-3));
}

/* ---- MD5 --------------------------------------------------------------------------------------------------------- */

static void
TestMd5Rfc (void)
{
  static const struct {
    const char *Text;
    const char *Digest;
  } Cases[] = {
    { "", "d41d8cd98f00b204e9800998ecf8427e" },
    { "a", "0cc175b9c0f1b6a831c399e269772661" },
    { "abc", "900150983cd24fb0d6963f7d28e17f72" },
    { "message digest", "f96b697d7cb7938d525a2f31aaf161d0" },
    { "abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b" },
    { "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789",
      "d174ab98d277d9f5a5611c2c9f419d9f" },
    { "12345678901234567890123456789012345678901234567890123456789012345678901234567890",
      "57edf4a22be3c955ac49da2e2107b67a" },
  };
  uint8_t Digest[16];
  char    Hex[33];
  size_t  I;
  int     Ok = 1;

  for (I = 0; I < (sizeof (Cases) / sizeof (Cases[0])); I++) {
    VpcMd5 (Cases[I].Text, strlen (Cases[I].Text), Digest);
    VpcMd5Hex (Digest, Hex);
    if (strcmp (Hex, Cases[I].Digest) != 0) {
      Why ("case %u gave %s want %s", (unsigned)I, Hex, Cases[I].Digest);
      Ok = 0;
      break;
    }
  }
  Expect ("md5-rfc-a5", Ok);
}

/* 分块传入数据与一次传入完的摘要相同；块长取到 64 字节的整数倍两侧。 */
static void
TestMd5Chunk (void)
{
  static const size_t Chunks[] = { 1u, 3u, 7u, 55u, 56u, 63u, 64u, 65u, 200u };
  uint8_t Data[1000];
  uint8_t OneShot[16];
  uint8_t Chunked[16];
  uint32_t I;
  size_t   C;
  int      Ok = 1;

  for (I = 0; I < (uint32_t)sizeof (Data); I++) {
    Data[I] = (uint8_t)((VpcXorShift32 (I + 1u) >> 16) & 0xFFu);
  }
  VpcMd5 (Data, sizeof (Data), OneShot);
  for (C = 0; (C < (sizeof (Chunks) / sizeof (Chunks[0]))) && (Ok != 0); C++) {
    VPC_MD5 Ctx;
    size_t  Pos = 0;

    VpcMd5Init (&Ctx);
    while (Pos < sizeof (Data)) {
      size_t Take = Chunks[C];

      if (Take > (sizeof (Data) - Pos)) {
        Take = sizeof (Data) - Pos;
      }
      VpcMd5Update (&Ctx, Data + Pos, Take);
      Pos += Take;
    }
    VpcMd5Final (&Ctx, Chunked);
    if (memcmp (Chunked, OneShot, 16u) != 0) {
      char HexA[33];
      char HexB[33];

      VpcMd5Hex (OneShot, HexA);
      VpcMd5Hex (Chunked, HexB);
      Why ("chunk %u gave %s want %s", (unsigned)Chunks[C], HexB, HexA);
      Ok = 0;
    }
  }
  Expect ("md5-chunked", Ok);
}

/* ---- 段表与两个判据 ---------------------------------------------------------------------------------------------- */

/* 段表：七段的次序、尺寸、profile、图样、帧数与每段的帧类型；edge 段的两种尺寸各 2 帧；intra_352x288 是
   IDR、I、I、P。 */
static void
TestSegmentPlan (void)
{
  VPC_PLAN_SEGMENT Segs[VPC_SEG_MAX];
  static const char *const Names[VPC_SEG_MAX] = {
    "base_176x144", "main_352x288", "high_1280x720", "high_1920x1080", "qp_176x144", "edge", "intra_352x288"
  };
  static const uint32_t Frames[VPC_SEG_MAX] = { 10u, 30u, 10u, 10u, 6u, 4u, 4u };
  static const uint32_t Profiles[VPC_SEG_MAX] = { 66u, 77u, 100u, 100u, 77u, 77u, 77u };
  static const uint32_t Patterns[VPC_SEG_MAX] = {
    VPC_PATTERN_A, VPC_PATTERN_B, VPC_PATTERN_B, VPC_PATTERN_A, VPC_PATTERN_A, VPC_PATTERN_A, VPC_PATTERN_A
  };
  static const uint32_t IntraTypes[4] = { VPC_PLAN_IDR, VPC_PLAN_I, VPC_PLAN_I, VPC_PLAN_P };
  uint32_t Count;
  uint32_t S;
  uint32_t I;
  int      Ok = 1;

  memset (Segs, 0, sizeof (Segs));
  Count = VpcSegmentPlan (Segs, VPC_SEG_MAX);
  Why ("the plan has %u segment(s), want %u", Count, VPC_SEG_MAX);
  Ok = (Count == VPC_SEG_MAX) ? 1 : 0;
  for (S = 0u; (S < Count) && (Ok != 0); S++) {
    if ((strcmp (Segs[S].Name, Names[S]) != 0) || (Segs[S].FrameCount != Frames[S]) ||
        (Segs[S].Profile != Profiles[S]) || (Segs[S].Pattern != Patterns[S])) {
      Why ("segment %u is %s with %u frame(s), profile %u, pattern %u", S, Segs[S].Name, Segs[S].FrameCount,
           Segs[S].Profile, Segs[S].Pattern);
      Ok = 0;
    }
  }
  Expect ("plan-segments", Ok);

  /* 每段第一帧是 IDR、其余是 P（edge 段换尺寸的那一帧也是 IDR）；intra_352x288 是 IDR、I、I、P */
  Ok = 1;
  for (S = 0u; (S < Count) && (Ok != 0); S++) {
    for (I = 0u; I < Segs[S].FrameCount; I++) {
      uint32_t Want = ((I == 0u) || ((strcmp (Segs[S].Name, "edge") == 0) && (I == 2u))) ? VPC_PLAN_IDR
                                                                                        : VPC_PLAN_P;

      if ((S == 6u) && (I < 4u)) {
        Want = IntraTypes[I];
      }

      if (Segs[S].Frame[I].FrameType != Want) {
        Why ("%s frame %u is type %u, want %u", Segs[S].Name, I, Segs[S].Frame[I].FrameType, Want);
        Ok = 0;
        break;
      }
    }
  }
  Expect ("plan-frame-types", Ok);

  /* 帧数与 QP：qp_176x144 是 10、10、40、40、51、51 */
  Ok = ((Segs[4].FrameCount == 6u) && (Segs[4].Frame[0].Qp == 10u) && (Segs[4].Frame[1].Qp == 10u) &&
        (Segs[4].Frame[2].Qp == 40u) && (Segs[4].Frame[3].Qp == 40u) && (Segs[4].Frame[4].Qp == 51u) &&
        (Segs[4].Frame[5].Qp == 51u)) ? 1 : 0;
  Why ("qp_176x144 has qp %u %u %u %u %u %u", Segs[4].Frame[0].Qp, Segs[4].Frame[1].Qp, Segs[4].Frame[2].Qp,
       Segs[4].Frame[3].Qp, Segs[4].Frame[4].Qp, Segs[4].Frame[5].Qp);
  Expect ("plan-qp-steps", Ok);

  /* edge：64×64 两帧、4096×2304 两帧 */
  Ok = ((Segs[5].Frame[0].Width == 64u) && (Segs[5].Frame[0].Height == 64u) &&
        (Segs[5].Frame[1].Width == 64u) && (Segs[5].Frame[1].Height == 64u) &&
        (Segs[5].Frame[2].Width == 4096u) && (Segs[5].Frame[2].Height == 2304u) &&
        (Segs[5].Frame[3].Width == 4096u) && (Segs[5].Frame[3].Height == 2304u)) ? 1 : 0;
  Why ("edge has %ux%u, %ux%u, %ux%u, %ux%u", Segs[5].Frame[0].Width, Segs[5].Frame[0].Height,
       Segs[5].Frame[1].Width, Segs[5].Frame[1].Height, Segs[5].Frame[2].Width, Segs[5].Frame[2].Height,
       Segs[5].Frame[3].Width, Segs[5].Frame[3].Height);
  Expect ("plan-edge-sizes", Ok);

  /* edge 段的四帧都是 QP 30（字面值）：PSNR 下限因此是 QP 30 那一档的 33 dB，-save 的读数按这个值核 */
  Ok = ((Segs[5].Frame[0].Qp == 30u) && (Segs[5].Frame[1].Qp == 30u) && (Segs[5].Frame[2].Qp == 30u) &&
        (Segs[5].Frame[3].Qp == 30u)) ? 1 : 0;
  Why ("edge has qp %u %u %u %u", Segs[5].Frame[0].Qp, Segs[5].Frame[1].Qp, Segs[5].Frame[2].Qp,
       Segs[5].Frame[3].Qp);
  Expect ("plan-edge-qp", Ok);

  /* 1920×1080 的高不是 16 的倍数：这一段的裁剪由库的参数集写，段表只记配置的尺寸 */
  Why ("high_1920x1080 is %ux%u", Segs[3].Frame[0].Width, Segs[3].Frame[0].Height);
  Expect ("plan-crop-config", ((Segs[3].Frame[0].Width == 1920u) && (Segs[3].Frame[0].Height == 1080u)) ? 1 : 0);

  /* 容量不足时返回 0，不写 */
  memset (Segs, 0x5A, sizeof (Segs));
  Count = VpcSegmentPlan (Segs, VPC_SEG_MAX - 1u);
  Why ("a plan with room for %u segments returned %u", VPC_SEG_MAX - 1u, Count);
  Expect ("plan-capacity", (Count == 0u));
}

/*
 * 按尺寸切拍：edge 段切成 [0, 2) 与 [2, 4) 两拍，其余各段一拍到底；第二拍从帧 2 起，拍内第 K 帧是段内第 2 + K 帧
 * （判定时按"段内帧号减拍首"去取解码器的第几帧，不按段内帧号去比这一拍的帧数）。越界的起点返回帧数。
 */
static void
TestPieces (void)
{
  VPC_PLAN_SEGMENT Segs[VPC_SEG_MAX];
  uint32_t         Count = VpcSegmentPlan (Segs, VPC_SEG_MAX);
  uint32_t         S;
  uint32_t         First;
  uint32_t         Pieces;
  uint32_t         Covered;
  int              Ok = (Count == VPC_SEG_MAX) ? 1 : 0;

  Why ("edge pieces end at %u and %u, want 2 and 4", VpcPieceEnd (Segs[5].Frame, Segs[5].FrameCount, 0u),
       VpcPieceEnd (Segs[5].Frame, Segs[5].FrameCount, 2u));
  Expect ("piece-edge", (Ok != 0) && (VpcPieceEnd (Segs[5].Frame, Segs[5].FrameCount, 0u) == 2u) &&
                          (VpcPieceEnd (Segs[5].Frame, Segs[5].FrameCount, 2u) == 4u) &&
                          (VpcPieceEnd (Segs[5].Frame, Segs[5].FrameCount, 1u) == 2u) &&
                          (VpcPieceEnd (Segs[5].Frame, Segs[5].FrameCount, 3u) == 4u));

  /* 每段逐拍走完：拍数（edge 2、其余 1），每帧恰好落在一拍里 */
  for (S = 0u; (S < Count) && (Ok != 0); S++) {
    Pieces  = 0u;
    Covered = 0u;
    for (First = 0u; First < Segs[S].FrameCount; First = VpcPieceEnd (Segs[S].Frame, Segs[S].FrameCount, First)) {
      Covered += VpcPieceEnd (Segs[S].Frame, Segs[S].FrameCount, First) - First;
      Pieces++;
    }
    if ((Covered != Segs[S].FrameCount) || (Pieces != ((S == 5u) ? 2u : 1u))) {
      Why ("%s splits into %u piece(s) covering %u of %u frame(s)", Segs[S].Name, Pieces, Covered,
           Segs[S].FrameCount);
      Ok = 0;
    }
  }
  Expect ("piece-segments", Ok);

  Why ("a start at or past the frame count returns %u and %u, want 4", VpcPieceEnd (Segs[5].Frame, 4u, 4u),
       VpcPieceEnd (Segs[5].Frame, 4u, 9u));
  Expect ("piece-past-end", (VpcPieceEnd (Segs[5].Frame, 4u, 4u) == 4u) && (VpcPieceEnd (Segs[5].Frame, 4u, 9u) == 4u));
}

/*
 * 语法期望的推导：level 按 Table A-1 手算（30 帧/秒），含 A.3.1 f) 的宽高平方一条与超出最高档；每段的
 * 熵编码、8x8 变换、片类型、距 IDR 的帧数与 idr_pic_id 按段表与规范的取值。
 */
static void
TestExpect (void)
{
  static const struct {
    uint32_t W;
    uint32_t H;
    uint32_t Idc;
  } Lv[] = {
    { 16u, 16u, 10u },       /* 1 个宏块 */
    { 64u, 64u, 10u },       /* 16 个宏块：level 1.0 的 MaxMBPS / 30 = 49 */
    { 176u, 144u, 11u },     /* 99 个宏块：超过 49，level 1.1 的 3000 / 30 = 100 */
    { 352u, 288u, 13u },     /* 396 个宏块：level 1.3 的 11880 / 30 = 396 */
    { 1280u, 720u, 31u },    /* 3600 个宏块：level 3.1 的 108000 / 30 = 3600 */
    { 1920u, 1080u, 40u },   /* 120 × 68 = 8160 个宏块：level 4.0 的 MaxFS 8192 */
    { 4096u, 2304u, 52u },   /* 36864 个宏块：level 5.1 的 983040 / 30 = 32768 不够，5.2 是 69120 */
    { 4096u, 16u, 40u },     /* 256 个宏块，但宽 256 个宏块的平方 65536 要 MaxFS 不小于 8192（A.3.1 f）） */
    { 8192u, 4320u, 60u },   /* 138240 个宏块：level 6.0 的 MaxFS 139264 */
    { 16384u, 16384u, 0u },  /* 超出最高一档 */
  };
  VPC_PLAN_SEGMENT Segs[VPC_SEG_MAX];
  VPC_SYNTAX_WANT  W;
  size_t           I;
  int              Ok = 1;

  for (I = 0u; I < (sizeof (Lv) / sizeof (Lv[0])); I++) {
    if (VpcLevelIdc (Lv[I].W, Lv[I].H) != Lv[I].Idc) {
      Why ("%ux%u gives level %u, want %u", Lv[I].W, Lv[I].H, VpcLevelIdc (Lv[I].W, Lv[I].H), Lv[I].Idc);
      Ok = 0;
      break;
    }
  }
  Expect ("expect-level", Ok);

  (void)VpcSegmentPlan (Segs, VPC_SEG_MAX);
  VpcSyntaxExpect (&Segs[0], 0u, &W);
  Why ("base frame 0: profile %u constraint 0x%x level %u entropy %u t8 %u kind %u idr %u since %u idr_pic_id %u qp %u",
       W.ProfileIdc, W.ConstraintFlags, W.LevelIdc, W.EntropyCodingMode, W.Transform8x8, W.SliceKind, W.IsIdr,
       W.FramesSinceIdr, W.IdrPicId, W.Qp);
  Expect ("expect-base-idr", (W.ProfileIdc == 66u) && (W.ConstraintFlags == 0x40u) && (W.LevelIdc == 11u) &&
                               (W.EntropyCodingMode == 0u) && (W.Transform8x8 == 0u) && (W.SliceKind == 2u) &&
                               (W.IsIdr == 1u) && (W.FramesSinceIdr == 0u) && (W.IdrPicId == 0u) && (W.Qp == 30u) &&
                               (W.PocOrderCntType == 0u) && (W.MaxNumRefFrames == 1u) &&
                               (W.DeblockingControlPresent == 1u) && (W.DisableDeblocking == 0u) &&
                               (W.Width == 176u) && (W.Height == 144u));
  VpcSyntaxExpect (&Segs[0], 3u, &W);
  Why ("base frame 3: kind %u idr %u since %u idr_pic_id %u", W.SliceKind, W.IsIdr, W.FramesSinceIdr, W.IdrPicId);
  Expect ("expect-base-p", (W.SliceKind == 0u) && (W.IsIdr == 0u) && (W.FramesSinceIdr == 3u) && (W.IdrPicId == 0u));

  VpcSyntaxExpect (&Segs[1], 29u, &W);
  Why ("main frame 29: constraint 0x%x level %u entropy %u t8 %u since %u", W.ConstraintFlags, W.LevelIdc,
       W.EntropyCodingMode, W.Transform8x8, W.FramesSinceIdr);
  Expect ("expect-main", (W.ConstraintFlags == 0u) && (W.LevelIdc == 13u) && (W.EntropyCodingMode == 1u) &&
                           (W.Transform8x8 == 0u) && (W.FramesSinceIdr == 29u));
  VpcSyntaxExpect (&Segs[2], 0u, &W);
  Why ("high_1280x720 frame 0: level %u entropy %u t8 %u", W.LevelIdc, W.EntropyCodingMode, W.Transform8x8);
  Expect ("expect-high", (W.LevelIdc == 31u) && (W.EntropyCodingMode == 1u) && (W.Transform8x8 == 1u));
  VpcSyntaxExpect (&Segs[4], 4u, &W);
  Why ("qp_176x144 frame 4: qp %u since %u", W.Qp, W.FramesSinceIdr);
  Expect ("expect-qp-steps", (W.Qp == 51u) && (W.FramesSinceIdr == 4u));

  /* intra_352x288：第 1 帧是非 IDR 的帧内帧（I 片、NAL 类型不是 5、没有 idr_pic_id，距 IDR 1 帧），第 3 帧是 P */
  VpcSyntaxExpect (&Segs[6], 1u, &W);
  Why ("intra frame 1: kind %u idr %u since %u idr_pic_id %u entropy %u level %u", W.SliceKind, W.IsIdr,
       W.FramesSinceIdr, W.IdrPicId, W.EntropyCodingMode, W.LevelIdc);
  Expect ("expect-intra-i", (W.SliceKind == 2u) && (W.IsIdr == 0u) && (W.FramesSinceIdr == 1u) &&
                              (W.IdrPicId == 0u) && (W.EntropyCodingMode == 1u) && (W.LevelIdc == 13u));
  VpcSyntaxExpect (&Segs[6], 3u, &W);
  Why ("intra frame 3: kind %u idr %u since %u", W.SliceKind, W.IsIdr, W.FramesSinceIdr);
  Expect ("expect-intra-p", (W.SliceKind == 0u) && (W.IsIdr == 0u) && (W.FramesSinceIdr == 3u));

  /* edge：换尺寸的第 2 帧是本段第二个 IDR，idr_pic_id 1、帧数归 0；第 3 帧距它 1 帧 */
  VpcSyntaxExpect (&Segs[5], 2u, &W);
  Why ("edge frame 2: idr %u since %u idr_pic_id %u level %u %ux%u", W.IsIdr, W.FramesSinceIdr, W.IdrPicId,
       W.LevelIdc, W.Width, W.Height);
  Expect ("expect-edge-second-idr", (W.IsIdr == 1u) && (W.FramesSinceIdr == 0u) && (W.IdrPicId == 1u) &&
                                      (W.LevelIdc == 52u) && (W.Width == 4096u) && (W.Height == 2304u));
  VpcSyntaxExpect (&Segs[5], 3u, &W);
  Why ("edge frame 3: idr %u since %u idr_pic_id %u", W.IsIdr, W.FramesSinceIdr, W.IdrPicId);
  Expect ("expect-edge-after-idr", (W.IsIdr == 0u) && (W.FramesSinceIdr == 1u) && (W.IdrPicId == 0u));
}

/* 护栏页的核对：一页 4096 字节填 0xA5，没变时判相等；改第一个、中间一个与最后一个字节时各报出那个偏移；
   长度 0 时判相等。 */
static void
TestGuard (void)
{
  static uint8_t Page[4096];
  static const size_t Hit[3] = { 0u, 2049u, 4095u };
  size_t         Off = 99u;
  size_t         I;
  int            Ok;

  memset (Page, 0xA5, sizeof (Page));
  Ok = VpcAllEqual (Page, sizeof (Page), 0xA5u, &Off);
  Why ("an untouched guard page gives %d at %u", Ok, (unsigned)Off);
  Expect ("guard-intact", (Ok == 1) && (Off == 0u));

  Ok = 1;
  for (I = 0u; I < 3u; I++) {
    memset (Page, 0xA5, sizeof (Page));
    Page[Hit[I]] = 0x00u;
    if ((VpcAllEqual (Page, sizeof (Page), 0xA5u, &Off) != 0) || (Off != Hit[I])) {
      Why ("byte %u changed, reported at %u", (unsigned)Hit[I], (unsigned)Off);
      Ok = 0;
    }
  }
  Expect ("guard-changed", Ok);
  Why ("an empty range is not reported as changed");
  Expect ("guard-empty", VpcAllEqual (Page, 0u, 0xA5u, &Off) == 1);
}

/*
 * .md5 一行的写读往返：写出的行再读回，配置与读数相同（PSNR 按两位小数）；文档里的示例行可读；帧号不符、MD5 不足
 * 32 个字符、帧类型不是 IDR 或 P、md5 字段名写错各判不成立；缓冲不够时写不出。
 */
static void
TestRecord (void)
{
  VPC_PLAN_FRAME F = { VPC_PLAN_IDR, 30u, 4096u, 2304u };
  VPC_PLAN_FRAME G;
  VPC_READING    R;
  VPC_READING    S;
  char           Line[256];
  size_t         Len;
  int            Ok;

  R.Bytes = 123456u;
  R.AvgQp = 30.0;
  R.PsnrY = 41.25;
  R.PsnrU = 45.5;
  R.PsnrV = 46.75;
  memcpy (R.Md5, "0123456789abcdef0123456789abcdef", 33u);
  Len = VpcRecordFormat (Line, sizeof (Line), 2u, &F, &R);
  Ok = (Len != 0u) && (Line[Len - 1u] == '\n') && (VpcRecordParse (Line, 2u, &G, &S) == 1) &&
       (G.Width == 4096u) && (G.Height == 2304u) && (G.FrameType == VPC_PLAN_IDR) && (G.Qp == 30u) &&
       (S.Bytes == 123456u) && (fabs (S.AvgQp - 30.0) < 0.005) && (fabs (S.PsnrY - 41.25) < 0.005) &&
       (fabs (S.PsnrU - 45.5) < 0.005) && (fabs (S.PsnrV - 46.75) < 0.005) && (strcmp (S.Md5, R.Md5) == 0);
  Why ("round trip of \"%s\"", Line);
  Expect ("record-round-trip", Ok);

  Ok = (VpcRecordParse ("frame 3 64x64 P qp 30 bytes 77 avg_qp 30.00 psnr_y 40.10 psnr_u 44.00 psnr_v 44.20 md5 "
                        "d41d8cd98f00b204e9800998ecf8427e\n", 3u, &G, &S) == 1) &&
       (G.FrameType == VPC_PLAN_P) && (G.Width == 64u) && (S.Bytes == 77u);
  Why ("the documented line form does not parse");
  Expect ("record-doc-line", Ok);

  Ok = (VpcRecordParse (Line, 3u, &G, &S) == 0);
  Why ("a record for frame 2 was accepted as frame 3");
  Expect ("record-wrong-frame", Ok);

  /* md5 为空的记录另由 record-h264-legacy 核（按"没有板上解码结果"读回）；md5 之后多出别的字段仍不成立 */
  Ok = (VpcRecordParse ("frame 0 64x64 IDR qp 30 bytes 9 avg_qp 30.00 psnr_y 1 psnr_u 1 psnr_v 1 md5 0123\n", 0u, &G,
                        &S) == 0) &&
       (VpcRecordParse ("frame 0 64x64 B qp 30 bytes 9 avg_qp 30.00 psnr_y 1 psnr_u 1 psnr_v 1 md5 "
                        "0123456789abcdef0123456789abcdef\n", 0u, &G, &S) == 0) &&
       (VpcRecordParse ("frame 0 64x64 IDR qp 30 bytes 9 avg_qp 30.00 psnr_y 1 psnr_u 1 psnr_v 1 mdx \n", 0u, &G, &S) ==
        0) &&
       (G.Width == 0u) && (S.Bytes == 0u);
  Why ("a short md5, frame type B or a misspelt md5 field was accepted");
  Expect ("record-bad-fields", Ok);

  Why ("a 16-byte buffer took the line");
  Expect ("record-small-buffer", VpcRecordFormat (Line, 16u, 2u, &F, &R) == 0u);
}

/*
 * 按片段取驱动日志的行：多行里取第一条与最后一条本进程的拒绝行，中间夹着别的进程的拒绝行与完成行，最后一行是
 * 别的进程的；别的 pid 与空串取不到。
 */
static void
TestLineFind (void)
{
  int Ok;

  {
    static const char Log[] =
      "[    1.000000] W vdec: submit 3 refused: pid 0000000000001F48 ctx FFFF8000 (3088 bytes) is not a readable\n"
      "[    1.100000] I vdec: job 4 done (ok): pid 0000000000001F48, 1341 entry(ies), 812 us\n"
      "[    1.200000] W vdec: submit 9 refused: pid 0000000000000ABC ctx FFFF9000 version 2 != 1\n"
      "[    1.300000] W vdec: submit 21 refused: pid 0000000000001F48 ctx FFFF8000 0x038 in reservation [\n"
      "[    1.400000] W vdec: submit 30 refused: pid 0000000000000ABC ctx FFFF9000 0x038 in reservation [";
    const char *First = VpcLineFind (Log, "vdec: submit ", " refused:", "pid 0000000000001F48", 0);
    const char *Last = VpcLineFind (Log, "vdec: submit ", " refused:", "pid 0000000000001F48", 1);
    const char *Any = VpcLineFind (Log, "vdec: submit ", " refused:", NULL, 1);

    Ok = (First == Log) &&
         (Last != NULL) && (strncmp (Last, "[    1.300000] W vdec: submit 21 ", 33u) == 0) &&
         (Any != NULL) && (strncmp (Any, "[    1.400000] W vdec: submit 30 ", 33u) == 0) &&
         (VpcLineFind (Log, "vdec: submit ", " refused:", "pid 0000000000002222", 1) == NULL) &&
         (VpcLineFind ("", "vdec: submit ", " refused:", NULL, 1) == NULL);
    Why ("first at offset %d (want 0), last of this process %.33s, last of any process %.33s",
         (First != NULL) ? (int)(First - Log) : -1, (Last != NULL) ? Last : "(none)", (Any != NULL) ? Any : "(none)");
    Expect ("line-last-refusal", Ok);
  }
}

/*
 * -fault 的 fault_hwtimeout：失败一帧之后编码核走哪条复位路（vencprobe_core.h 的 VpcFailRstScan、VpcFailRstSettled、
 * VpcFailRstVerdict）。
 * 开发板实测：这一帧 fence 2959、0x02C 0x00000100（看门狗）、本进程 pid 0000000000000E14；复位计数（EncReset）在这一项
 * 之前已是 1（前一项页错误的复位工作项），一组结束时仍是 1；这一帧之后 10000 ms 内日志里没有 "video: venc engine reset ("
 * 各行。前一项页错误的复位完成行原文用来核对行首与 ") done: " 片段。
 * 失败行没有留在开发板证据里，按驱动 video_venc_hw.c 的格式串（vidLogVencFail、vidLogVenc1Fail）与上面的实测值拼成；
 * 复位开始行与失败行按 vid_reset.c 复位体的格式串写（设想）。
 */
static void
TestFailRst (void)
{
  static const char PidTag[] = "pid 0000000000000E14";
  /* 按格式串与开发板实测值拼成的失败行（编码核 0 与编码核 1） */
  static const char Fail0[] =
    "[  492.561204] E video: venc job 2959 failed (timeout): pid 0000000000000E14, 0x02c = 0x00000100, fail bits "
    "0x00000100; the encoder is reset before the next job\n";
  static const char Fail1[] =
    "[  492.561204] E video: venc1 job 2959 failed (timeout): pid 0000000000000E14, 0x02c = 0x00000100, fail bits "
    "0x00000100; encoder core 1 is reset before the next job\n";
  /* 开发板实测：前一项页错误的复位完成行原文 */
  static const char BoardDone[] =
    "[  492.549359] I video: venc engine reset (page fault) done: 0 job(s) aborted (last fence 0), soft 0 hard 1, node 3 "
    "resumes; after: iommu status 0x00000019/0x00000019 raw 0x00000000/0x00000000 mask 0x00000003/0x00000003; irq isr "
    "2945, page fault read/write group 0 0/1 group 1 0/0\n";
  /* 开发板实测：同一段日志里与复位无关的一行 */
  static const char Other[] =
    "[  492.600000] I ddi: destroy device FFFF8B0BE765AD90 (0 context(s) still open)\n";
  static const char Start[] =
    "[  492.561300] W video: venc engine reset (encoder error): 9 step(s), no page fault to report; before: iommu status "
    "0x00000019/0x00000019 raw 0x00000000/0x00000000 mask 0x00000003/0x00000003 fault addr 0x00000000/0x00000000\n";
  static const char Start1[] =
    "[  492.561300] W video: venc1 engine reset (encoder error): 9 step(s), no page fault to report; before: iommu status "
    "0x00000019/0x00000019 raw 0x00000000/0x00000000 mask 0x00000003/0x00000003 fault addr 0x00000000/0x00000000\n";
  static const char Failed[] =
    "[  492.570000] E video: venc engine reset (encoder error) failed: the unit is marked broken until the device "
    "restarts (node 3 stays stopped; the other video units are not affected)\n";
  char              Text[2048];
  char              Note[512];
  VPC_FAIL_RST_SCAN S;
  uint32_t          R;
  int               Ok;

  /* 开发板实测的同步软复位一路：失败行之后没有复位行，复位计数 1 -> 1，判同步软复位 */
  snprintf (Text, sizeof (Text), "%s%s", Fail0, Other);
  VpcFailRstScan (Text, 2959u, PidTag, &S);
  R = VpcFailRstVerdict (&S, 2959u, 1, 1u - 1u, 10000u, Note, sizeof (Note));
  Ok = (S.FailLine == 1) && (S.StartLine == 0) && (S.DoneLine == 0) && (S.FailedLine == 0) &&
       (VpcFailRstSettled (&S) == 1) && (R == VPC_FRST_SYNC) && (strstr (Note, "synchronously") != NULL) &&
       (strstr (Note, "fence 2959") != NULL);
  Why ("scan %d/%d/%d/%d, verdict %u: %s", S.FailLine, S.StartLine, S.DoneLine, S.FailedLine, R, Note);
  Expect ("fail-rst-board-sync", Ok);

  /* 编码核 1 的失败行同样认 */
  VpcFailRstScan (Fail1, 2959u, PidTag, &S);
  R = VpcFailRstVerdict (&S, 2959u, 1, 0u, 10000u, Note, sizeof (Note));
  Ok = (S.FailLine == 1) && (R == VPC_FRST_SYNC);
  Why ("venc1 line: scan fail %d, verdict %u", S.FailLine, R);
  Expect ("fail-rst-venc1-line", Ok);

  /* 别的栅栏号（2958，以及是 2959 前缀的 295）与别的进程的失败行不算 */
  VpcFailRstScan (Fail0, 2958u, PidTag, &S);
  Ok = (S.FailLine == 0);
  VpcFailRstScan (Fail0, 295u, PidTag, &S);
  Ok = Ok && (S.FailLine == 0);
  VpcFailRstScan (Fail0, 2959u, "pid 0000000000000ABC", &S);
  Ok = Ok && (S.FailLine == 0) && (VpcFailRstSettled (&S) == 0);
  R = VpcFailRstVerdict (&S, 2959u, 1, 0u, 10000u, Note, sizeof (Note));
  Ok = Ok && (R == VPC_FRST_BAD) && (strstr (Note, "no \"video: venc job 2959 failed") != NULL);
  Why ("other fence or process: verdict %u: %s", R, Note);
  Expect ("fail-rst-other-job", Ok);

  /* 复位工作项一路：开始行之后等完成行；完成行（开发板实测原文）出现即判复位工作项做完 */
  snprintf (Text, sizeof (Text), "%s%s", Fail0, Start);
  VpcFailRstScan (Text, 2959u, PidTag, &S);
  Ok = (S.StartLine == 1) && (S.DoneLine == 0) && (VpcFailRstSettled (&S) == 0);
  R = VpcFailRstVerdict (&S, 2959u, 1, 1u, 10000u, Note, sizeof (Note));
  Ok = Ok && (R == VPC_FRST_BAD) && (strstr (Note, "wrote no \"engine reset (...) done\" line within 10000 ms") != NULL);
  snprintf (Text, sizeof (Text), "%s%s%s", Fail0, Start, BoardDone);
  VpcFailRstScan (Text, 2959u, PidTag, &S);
  R = VpcFailRstVerdict (&S, 2959u, 1, 1u, 10000u, Note, sizeof (Note));
  Ok = Ok && (S.DoneLine == 1) && (VpcFailRstSettled (&S) == 1) && (R == VPC_FRST_WORKITEM);
  Why ("work item: verdict %u: %s", R, Note);
  Expect ("fail-rst-work-item", Ok);

  /* 编码核 1 的复位开始行同样认 */
  snprintf (Text, sizeof (Text), "%s%s", Fail1, Start1);
  VpcFailRstScan (Text, 2959u, PidTag, &S);
  Ok = (S.StartLine == 1) && (VpcFailRstSettled (&S) == 0);
  Why ("venc1 start line: start %d", S.StartLine);
  Expect ("fail-rst-venc1-start", Ok);

  /* 复位失败：不必再等，判失败 */
  snprintf (Text, sizeof (Text), "%s%s%s", Fail0, Start, Failed);
  VpcFailRstScan (Text, 2959u, PidTag, &S);
  R = VpcFailRstVerdict (&S, 2959u, 1, 1u, 10000u, Note, sizeof (Note));
  Ok = (S.FailedLine == 1) && (VpcFailRstSettled (&S) == 1) && (R == VPC_FRST_BAD) &&
       (strstr (Note, "failed: an \"engine reset (...) failed\" line") != NULL);
  Why ("reset failed: verdict %u: %s", R, Note);
  Expect ("fail-rst-reset-failed", Ok);

  /* 没有复位行时：读不到计数判不出，计数增加而日志里没有复位行同样判失败 */
  VpcFailRstScan (Fail0, 2959u, PidTag, &S);
  R = VpcFailRstVerdict (&S, 2959u, 0, 0u, 10000u, Note, sizeof (Note));
  Ok = (R == VPC_FRST_BAD) && (strstr (Note, "VIDEO_STATE was not readable") != NULL);
  R = VpcFailRstVerdict (&S, 2959u, 1, 1u, 10000u, Note, sizeof (Note));
  Ok = Ok && (R == VPC_FRST_BAD) && (strstr (Note, "went up by 1") != NULL);
  Why ("no reset line: verdict %u: %s", R, Note);
  Expect ("fail-rst-counter", Ok);

  /* 空日志：还没有失败行，再等 */
  VpcFailRstScan ("", 2959u, PidTag, &S);
  Ok = (S.FailLine == 0) && (VpcFailRstSettled (&S) == 0);
  VpcFailRstScan (NULL, 2959u, PidTag, &S);
  Ok = Ok && (S.FailLine == 0) && (VpcFailRstSettled (&S) == 0);
  Why ("empty log: fail %d", S.FailLine);
  Expect ("fail-rst-empty", Ok);
}

/*
 * -fault 的 fault_badaddr：提交入口先核对写表里的地址，没有映射的那一笔不执行、按失败上报（原因码 12，见
 * vencprobe.c 的 VphRefusedLine）。这一笔没有执行，驱动不写本核的页错误行、不排复位工作项，也没有本帧的
 * "video: venc job <fence> failed (" 行，所以按失败行判的等待（VpcFailRstSettled）永远不会"定"，等就是白等满
 * 超时。VphFaultWaitKind（vencprobe_core.h，产品与单测共用这一份实现）因此先按项别与 Refused 判该等哪一种收尾行：
 *   Refused != 0       -> 什么都不等（拒收没有任何收尾行）；
 *   页错误（Kind 0）   -> 等 "video: venc engine reset (...) done: " 一行；
 *   硬件超时（Kind 1） -> 等这一帧的失败行。
 *
 * 下面先调用真实实现按表核对，另外用 core.h 的 VpcFailRstScan 与 VpcFailRstSettled 证明"只有拒收行"的日志段
 * 确实等不定——这正是拒收不能走按失败行判那一支的原因。
 */
static void
TestFaultWait (void)
{
  static const struct {
    int Kind;
    int Refused;
    int Wait;
  } Row[] = {
    { 0, 0, 1 },   /* 页错误：等复位完成行 */
    { 0, 1, 0 },   /* 提交入口拒收：没有页错误、没有复位、没有本帧的失败行 */
    { 1, 0, 2 },   /* 硬件超时：等本帧的失败行 */
    { 1, 1, 0 }    /* 拒收与项别无关：什么都不等 */
  };
  /* 提交入口拒收行的原文格式（driver/vdec.c 的 vdec: submit %u refused: ...，行里有两段 VphWaitStep 找的片段） */
  static const char RefusedLog[] =
    "[ 7567.534779] W vdec: submit 7 refused: pid 0000000000000E14 ctx FFFFAE044DAD7F40 entry 4 reg 0x2b8 "
    "iova 0x40400000 has no mapping in the process's page table (reason 12, RKG_VID_REJ_IOVA_MAP)\n";
  VPC_FAIL_RST_SCAN Scan;
  char     Note[256];
  uint32_t I;
  int      Ok = 1;

  for (I = 0u; I < (uint32_t)(sizeof (Row) / sizeof (Row[0])); I++) {
    int Got = VphFaultWaitKind (Row[I].Kind, Row[I].Refused);

    Why ("kind %d, refused %d: wait kind %d, want %d", Row[I].Kind, Row[I].Refused, Got, Row[I].Wait);
    Ok = (Ok != 0) && (Got == Row[I].Wait);
  }
  Expect ("fault-wait-kind", Ok);

  VpcFailRstScan (RefusedLog, 2959u, "pid 0000000000000E14", &Scan);
  (void)VpcFailRstVerdict (&Scan, 2959u, 1, 0u, 10000u, Note, sizeof (Note));
  Ok = (Scan.FailLine == 0) && (Scan.StartLine == 0) && (Scan.DoneLine == 0) && (Scan.FailedLine == 0) &&
       (VpcFailRstSettled (&Scan) == 0);
  Why ("refused step: fail %d start %d done %d failed %d settled %d (never settles: %s)", Scan.FailLine, Scan.StartLine,
       Scan.DoneLine, Scan.FailedLine, VpcFailRstSettled (&Scan), Note);
  Expect ("fault-badaddr-refused-not-settled", Ok);
}

/*
 * 映射返回值的判定（vencprobe_kmt.h 的 VpkMapState 与 VpkMapLine，命令缓冲、探测块与数据缓冲三处共用）：
 * 开发板实测 nt=0x00000103、va=0x10200000、paging_fence=7001 判排队（成功、要等栅栏）；0 加地址判成功；
 * 0xC000000D 判失败，原因行带返回码、页数与地址范围。
 */
static void
TestMapState (void)
{
  char Line[256];
  int  Ok;

  /* 开发板实测：kmt_block 探测块的映射返回 STATUS_PENDING */
  (void)VpkMapLine (Line, sizeof (Line), "probe block", 0x00000103u, 2u, 0x10200000ull, 0xFFE00000ull, 0x10200000ull,
                    7001u);
  Ok = (VpkMapState (0x00000103u, 0x10200000ull) == VPK_MAP_QUEUED) &&
       (strstr (Line, "queued: nt=0x00000103 va=0x10200000 paging_fence=7001") != NULL);
  Why ("state %d, line \"%s\"", (int)VpkMapState (0x00000103u, 0x10200000ull), Line);
  Expect ("map-pending-queued", Ok);

  Ok = (VpkMapState (0u, 0x10200000ull) == VPK_MAP_DONE) && (VpkMapState (0u, 0u) == VPK_MAP_FAILED) &&
       (VpkMapState (0x00000103u, 0u) == VPK_MAP_FAILED);
  Why ("nt 0 with an address %d (want %d); nt 0 without an address %d, pending without an address %d (want %d)",
       (int)VpkMapState (0u, 0x10200000ull), (int)VPK_MAP_DONE, (int)VpkMapState (0u, 0u),
       (int)VpkMapState (0x00000103u, 0u), (int)VPK_MAP_FAILED);
  Expect ("map-success", Ok);

  (void)VpkMapLine (Line, sizeof (Line), "probe block", 0xC000000Du, 2u, 0x10200000ull, 0xFFE00000ull, 0u, 0u);
  Ok = (VpkMapState (0xC000000Du, 0x10200000ull) == VPK_MAP_FAILED) && (strstr (Line, "nt=0xC000000D") != NULL) &&
       (strstr (Line, "(2 pages, min=0x10200000 max=0xFFE00000) failed") != NULL);
  Why ("state %d, line \"%s\"", (int)VpkMapState (0xC000000Du, 0x10200000ull), Line);
  Expect ("map-invalid-parameter", Ok);
}

/*
 * 一步的日志跨两块（vencprobe_kmt.h 的 VpkLogAppend）：第一块 64 KiB 全是开发板实测样式的 "D ddi: paging fence"
 * 行，期望的长度拒绝行（开发板实测原文）在第二块。本步之前已有一行别的日志；缓冲的容量取得接第二块时放不下，
 * 丢掉本步之前的那一行之后放得下：本步的两块都留下，期望行找得到，最后一行是期望行。
 */
static void
TestLogTwoChunks (void)
{
  static const char Fence[] = "[ 7562.523866] D ddi: paging fence 1223: 6/6 record(s) executed, 0 rejected, 0 left the TLB stale\n";
  static const char Want[] =
    "[ 7562.526488] W vdec: submit 1 refused: pid 0000000000000FC4 ctx FFFFAE044DAD7F40 private data FFFFAE044BED0010 "
    "(umd 3088 bytes of 16408) is not a readable 16408-byte write table of unit 3 (counted as reason 0)\n";
  static const char Earlier[] = "[ 7560.000000] I ddi: an earlier step\n";
  static char Chunk[0x10000u];
  static char Buf[0x10000u * 2u];
  size_t      Cap;
  size_t      Len = 0u;
  size_t      From = 0u;
  size_t      Dropped = 0u;
  size_t      Dropped2 = 0u;
  size_t      N = 0u;
  size_t      Kept1;
  size_t      Kept2;
  const char *Hit;
  int         Ok;

  while (N + sizeof (Fence) - 1u <= sizeof (Chunk)) {
    memcpy (Chunk + N, Fence, sizeof (Fence) - 1u);
    N += sizeof (Fence) - 1u;
  }
  /* 容量取得接第二块时放不下、丢掉本步之前的部分之后放得下 */
  Cap = N + (sizeof (Want) - 1u) + 1u + (sizeof (Earlier) - 1u) / 2u;
  (void)VpkLogAppend (Buf, Cap, &Len, &From, Earlier, sizeof (Earlier) - 1u, &Dropped);
  From = Len;
  Kept1 = VpkLogAppend (Buf, Cap, &Len, &From, Chunk, N, &Dropped);
  Kept2 = VpkLogAppend (Buf, Cap, &Len, &From, Want, sizeof (Want) - 1u, &Dropped2);
  Hit = VpcLineFind (Buf + From, "(umd 3088 bytes of 16408) is not a readable 16408-byte write table", "",
                     "pid 0000000000000FC4", 0);
  Ok = (N > 0xF000u) && (Kept1 == N) && (Kept2 == sizeof (Want) - 1u) && (Dropped == 0u) &&
       (Dropped2 == sizeof (Earlier) - 1u) && (From == 0u) && (Len == N + sizeof (Want) - 1u) && (Hit != NULL) &&
       (VpkLastLine (Buf + From, Len - From) == Hit);
  Why ("first chunk %u byte(s) kept %u, second kept %u, dropped %u then %u, step from %u, %u byte(s), line %s",
       (unsigned)N, (unsigned)Kept1, (unsigned)Kept2, (unsigned)Dropped, (unsigned)Dropped2, (unsigned)From,
       (unsigned)Len, (Hit != NULL) ? "found" : "not found");
  Expect ("log-second-chunk", Ok);
}

/*
 * 汇总满时只丢最少的整行（vencprobe_kmt.h 的 VpkLogAppend）：本步之前有一行别的日志与一行本进程早先的长度拒绝行
 * （开发板实测原文，内核每个进程只写第一次）；新的一块只差几个字节放不下，丢掉的恰好是最早那一整行，早先的拒绝行
 * 仍在汇总里。丢弃过时失败原因带说明（VpkDroppedNote），没有丢弃时为空。
 */
static void
TestLogMinimalDrop (void)
{
  static const char Other[] = "[ 7560.000000] I ddi: an earlier step\n";
  static const char Refusal[] =
    "[ 7562.526488] W vdec: submit 1 refused: pid 0000000000000FC4 ctx FFFFAE044DAD7F40 private data FFFFAE044BED0010 "
    "(umd 3088 bytes of 16408) is not a readable 16408-byte write table of unit 3 (counted as reason 0)\n";
  static const char Fence[] = "[ 7562.523866] D ddi: paging fence 1223: 6/6 record(s) executed, 0 rejected, 0 left the TLB stale\n";
  static char Buf[1024];
  char        Note[160];
  size_t      Cap = (sizeof (Other) - 1u) + (sizeof (Refusal) - 1u) + (sizeof (Fence) - 1u) - 10u + 1u;
  size_t      Len = 0u;
  size_t      From = 0u;
  size_t      Dropped = 0u;
  size_t      Kept;
  int         Ok;

  (void)VpkLogAppend (Buf, Cap, &Len, &From, Other, sizeof (Other) - 1u, &Dropped);
  (void)VpkLogAppend (Buf, Cap, &Len, &From, Refusal, sizeof (Refusal) - 1u, &Dropped);
  From = Len;
  Kept = VpkLogAppend (Buf, Cap, &Len, &From, Fence, sizeof (Fence) - 1u, &Dropped);
  Ok = (Kept == sizeof (Fence) - 1u) && (Dropped == sizeof (Other) - 1u) && (From == sizeof (Refusal) - 1u) &&
       (strncmp (Buf, Refusal, sizeof (Refusal) - 1u) == 0) &&
       (VpcLineFind (Buf, "(umd 3088 bytes of 16408) is not a readable", "", "pid 0000000000000FC4", 0) == Buf) &&
       (VpkDroppedNote (Note, sizeof (Note), 0u, 0x200000u)[0] == '\0') &&
       (strstr (VpkDroppedNote (Note, sizeof (Note), Dropped, 0x200000u), "38 byte(s) of earlier log were dropped") !=
        NULL);
  Why ("kept %u, dropped %u (want %u), step from %u (want %u), note \"%s\"", (unsigned)Kept, (unsigned)Dropped,
       (unsigned)(sizeof (Other) - 1u), (unsigned)From, (unsigned)(sizeof (Refusal) - 1u), Note);
  Expect ("log-minimal-drop", Ok);
}

/* 内核现行的格式拒绝行（开发板实测原文）含 reject_format 的期望片段（VPK_WANT_REJECT_FORMAT，带本进程号）。 */
static void
TestRejectFormatWant (void)
{
  static const char Log[] =
    "[ 7567.534779] W vdec: submit 5 refused: pid 0000000000000FC4 ctx FFFFAE044DAD7F40 format 0 != 0x100 / 0x101 "
    "(H.264/HEVC encoder)\n";

  Why ("\"%s\" is not in the kernel line", VPK_WANT_REJECT_FORMAT);
  Expect ("reject-format-want", VpcLineFind (Log, VPK_WANT_REJECT_FORMAT, "", "pid 0000000000000FC4", 0) == Log);
}

/*
 * 真实输入：编码库为 base_176x144 写出的 21 字节参数集（数据头的 k_venc_dump_spspps）。先单独解析参数集（没有片，
 * 判"没有片"，但两份参数集已解析）；再按解析出的字段写一个 IDR 片头接在后面，按 VpcSyntaxExpect 推导的期望核对，
 * 全部相符。另核数据头的配置与段表第一段相同、库选的 level 与按 Table A-1 推导的相同、P 帧提交时的序列状态
 * （frame_num 1、POC 2）与按距 IDR 的帧数推导的相同。
 */
static void
TestRealParams (void)
{
  VPC_PLAN_SEGMENT Segs[VPC_SEG_MAX];
  VPC_SYNTAX       Syn;
  VPC_SYNTAX_WANT  Want;
  VPG_WRITER       W;
  static uint8_t   Buf[VENC_DUMP_SPSPPS_BYTES + 64u];
  size_t           PsLen = (size_t)k_venc_dump_header_len[0];
  VPH_SPS          Sps;
  VPH_PPS          Pps;
  int              Rc;
  int              Ok;

  (void)VpcSegmentPlan (Segs, VPC_SEG_MAX);
  VpcSyntaxExpect (&Segs[0], 0u, &Want);
  Ok = (k_venc_dump_width == Segs[0].Frame[0].Width) && (k_venc_dump_height == Segs[0].Frame[0].Height) &&
       (k_venc_dump_profile == Segs[0].Profile) && (k_venc_dump_qp == Segs[0].Frame[0].Qp) &&
       (k_venc_dump_frame_type[0] == VPC_PLAN_IDR) && (k_venc_dump_frame_type[1] == VPC_PLAN_P) &&
       (k_venc_dump_level == VpcLevelIdc (k_venc_dump_width, k_venc_dump_height));
  Why ("data header %ux%u profile %u qp %u level %u; plan %ux%u profile %u qp %u, derived level %u", k_venc_dump_width,
       k_venc_dump_height, k_venc_dump_profile, k_venc_dump_qp, k_venc_dump_level, Segs[0].Frame[0].Width,
       Segs[0].Frame[0].Height, Segs[0].Profile, Segs[0].Frame[0].Qp,
       VpcLevelIdc (k_venc_dump_width, k_venc_dump_height));
  Expect ("real-config-and-level", Ok);

  /* P 帧提交时的序列状态：frame_num、POC 低位按距 IDR 1 帧推导；序列状态的列见数据头（frame_num、POC、...） */
  VpcSyntaxExpect (&Segs[0], 1u, &Want);
  Why ("seq of frame 1 is frame_num %u poc %u, derived since-idr %u", k_venc_dump_seq[1][0], k_venc_dump_seq[1][1],
       Want.FramesSinceIdr);
  Expect ("real-seq", (k_venc_dump_seq[0][0] == 0u) && (k_venc_dump_seq[0][1] == 0u) &&
                        (k_venc_dump_seq[1][0] == Want.FramesSinceIdr) &&
                        (k_venc_dump_seq[1][1] == 2u * Want.FramesSinceIdr));

  memset (Buf, 0, sizeof (Buf));
  memcpy (Buf, k_venc_dump_spspps[0], PsLen);
  VpcSyntaxExpect (&Segs[0], 0u, &Want);
  Rc = VpcCheckSyntax (Buf, PsLen, &Want, &Syn);
  Sps = Syn.Sps;
  Pps = Syn.Pps;
  Why ("the %u-byte parameter sets give rc %d at %s, %u NAL(s), profile %u level %u %ux%u", (unsigned)PsLen, Rc,
       (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.NalCount, Sps.ProfileIdc, Sps.LevelIdc, Sps.Width, Sps.Height);
  Expect ("real-params-parse", (PsLen == 21u) && (Rc == VPC_SYNTAX_BAD_STREAM) && (Syn.ErrField != NULL) &&
                                 (strcmp (Syn.ErrField, "no-slice") == 0) && (Syn.NalCount == 2u) &&
                                 (Sps.ProfileIdc == 66u) && (Sps.Width == 176u) && (Sps.Height == 144u));

  /* IDR 片头（7.3.3）：first_mb 0、slice_type 7（I）、pps_id、frame_num 0、idr_pic_id 0、POC 低位 0、
     dec_ref_pic_marking 两个 0、slice_qp_delta、去块 idc 0 与两个偏移 0；之后补一个停止位当片数据的结尾 */
  VpgInit (&W, Buf + PsLen, sizeof (Buf) - PsLen);
  VpgBeginNal (&W, 0x65u);
  VpgPutUe (&W, 0u);
  VpgPutUe (&W, 7u);
  VpgPutUe (&W, Pps.PpsId);
  VpgPutBits (&W, 0u, Sps.Log2MaxFrameNumMinus4 + 4u);
  VpgPutUe (&W, 0u);
  if (Sps.PicOrderCntType == 0u) {
    VpgPutBits (&W, 0u, Sps.Log2MaxPicOrderCntLsbMinus4 + 4u);
    if (Pps.BottomFieldPicOrderInFramePresentFlag != 0u) {
      VpgPutSe (&W, 0);
    }
  }
  if (Pps.RedundantPicCntPresentFlag != 0u) {
    VpgPutUe (&W, 0u);
  }
  VpgPutBits (&W, 0u, 1u);
  VpgPutBits (&W, 0u, 1u);
  VpgPutSe (&W, (int32_t)Want.Qp - 26 - Pps.PicInitQpMinus26);
  if (Pps.DeblockingFilterControlPresentFlag != 0u) {
    VpgPutUe (&W, 0u);
    VpgPutSe (&W, 0);
    VpgPutSe (&W, 0);
  }
  VpgTrailingBits (&W);
  (void)VpgEndNal (&W);

  Rc = VpcCheckSyntax (Buf, PsLen + W.Len, &Want, &Syn);
  Why ("library parameter sets + an IDR slice header: rc %d at %s, %u diff(s), first %s want %lld got %lld", Rc,
       (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.DiffCount, (Syn.DiffStored != 0u) ? Syn.Diff[0].Field : "-",
       (Syn.DiffStored != 0u) ? (long long)Syn.Diff[0].Want : 0ll,
       (Syn.DiffStored != 0u) ? (long long)Syn.Diff[0].Got : 0ll);
  Expect ("real-params-expect", (W.Overflow == 0) && (Rc == VPC_SYNTAX_OK) && (Syn.SliceCount == 1u) &&
                                  (Syn.Sps.LevelIdc == k_venc_dump_level));
}

/* 图样 A 的 PSNR 下限按 QP 分三档（与改为按图样定下限之前相同）；平均 QP 是 QP 和除以块数（H.264 是宏块数，
   HEVC 是编码尺寸里的 8×8 块数）。 */
static void
TestLimits (void)
{
  int Ok;

  Ok = ((VpcPsnrFloor (VPC_PATTERN_A, 0u) == 33.0) && (VpcPsnrFloor (VPC_PATTERN_A, 30u) == 33.0) &&
        (VpcPsnrFloor (VPC_PATTERN_A, 31u) == 26.0) && (VpcPsnrFloor (VPC_PATTERN_A, 40u) == 26.0) &&
        (VpcPsnrFloor (VPC_PATTERN_A, 41u) == 18.0) && (VpcPsnrFloor (VPC_PATTERN_A, 51u) == 18.0)) ? 1 : 0;
  Why ("floors are %.1f %.1f %.1f for qp 30, 40, 51", VpcPsnrFloor (VPC_PATTERN_A, 30u),
       VpcPsnrFloor (VPC_PATTERN_A, 40u), VpcPsnrFloor (VPC_PATTERN_A, 51u));
  Expect ("limits-psnr-floor", Ok);

  /* 176×144 是 11 × 9 = 99 个宏块；固定 QP 30 时 QP 和是 99 × 30 = 2970 */
  Why ("average qp of a 99-macroblock frame with QP sum 2970 is %.4f", VpcAverageQp (2970u, 99u));
  Ok = ((VpcAverageQp (2970u, 99u) == 30.0) && (VpcAverageQp (0u, 99u) == 0.0) && (VpcAverageQp (99u, 0u) == 0.0) &&
        (VpcAverageQp (4851u, 99u) == 49.0)) ? 1 : 0;
  Expect ("limits-average-qp", Ok);

  /* 换算本身与块数的口径无关：块数 32640 与 H.264 的宏块数 8160 各一例，QP 30 的 QP 和是块数乘 30；多算一个块
     （QP 和加块数）时平均 QP 是 31.0，超出 VPC_AVG_QP_TOL 的 0.5。 */
  Why ("average qp of 8x8 blocks: %u -> %.4f, %u -> %.4f, %u -> %.4f", 979200u, VpcAverageQp (979200u, 32640u),
       244800u, VpcAverageQp (244800u, 8160u), 979200u + 32640u, VpcAverageQp (979200u + 32640u, 32640u));
  Ok = ((VpcAverageQp (979200u, 32640u) == 30.0) && (VpcAverageQp (244800u, 8160u) == 30.0) &&
        (fabs (VpcAverageQp (979200u, 32640u) - 30.0) <= VPC_AVG_QP_TOL) &&
        (fabs (VpcAverageQp (979200u + 32640u, 32640u) - 30.0) > VPC_AVG_QP_TOL)) ? 1 : 0;
  Expect ("limits-average-qp-blocks", Ok);
}

/* ---- HEVC：段表、几何与语法核对 ---------------------------------------------------------------------------------- */

/* 五个尺寸的几何：编码尺寸、两个裁剪窗偏移、CTU 数与 8×8 块数。编码尺寸、裁剪窗与 CTU 数取自参考脚本
   vencprobe2_ref.py 第 1 节（末行 SELFCHECK OK）：编码尺寸按 8 对齐、裁剪窗偏移按 4:2:0 的色度样点、CTU 数按
   64 向上取整后相乘。8×8 块数是编码尺寸里的块数 (CodedWidth / 8) × (CodedHeight / 8)，五段依次 396、14400、
   32400、32400、147456：开发板实测 0x400C 的 QP 和正好是设定 QP 乘这个块数（176×144 QP 26 的读数换算出
   17.88 = 26 × 396 / 576）。另核按一帧填期望时的几何六项与同一份几何相同。 */
static void
TestH265Geometry (void)
{
  static const struct {
    uint32_t Width;
    uint32_t Height;
    uint32_t CodedWidth;
    uint32_t CodedHeight;
    uint32_t ConfRight;
    uint32_t ConfBottom;
    uint32_t Ctu;
    uint32_t Blocks;
  } Rows[] = {
    { 176u, 144u, 176u, 144u, 0u, 0u, 9u, 396u },
    { 1280u, 720u, 1280u, 720u, 0u, 0u, 240u, 14400u },
    { 1920u, 1080u, 1920u, 1080u, 0u, 0u, 510u, 32400u },
    { 1918u, 1078u, 1920u, 1080u, 1u, 1u, 510u, 32400u },
    { 4096u, 2304u, 4096u, 2304u, 0u, 0u, 2304u, 147456u },
  };
  VPC_H265_GEOMETRY G;
  VPC_H265_EXPECT   Want;
  VPC_PLAN_FRAME    F;
  size_t            I;
  int               Ok = 1;

  memset (&F, 0, sizeof (F));
  for (I = 0u; I < (sizeof (Rows) / sizeof (Rows[0])); I++) {
    VpcH265Geometry (Rows[I].Width, Rows[I].Height, &G);
    if ((G.CodedWidth != Rows[I].CodedWidth) || (G.CodedHeight != Rows[I].CodedHeight) ||
        (G.ConfWinRight != Rows[I].ConfRight) || (G.ConfWinBottom != Rows[I].ConfBottom) ||
        (G.CtuCount != Rows[I].Ctu) || (G.Blocks != Rows[I].Blocks)) {
      Why ("%ux%u gives coded %ux%u, conf %u/%u, ctu %u, blocks %u", Rows[I].Width, Rows[I].Height, G.CodedWidth,
           G.CodedHeight, G.ConfWinRight, G.ConfWinBottom, G.CtuCount, G.Blocks);
      Ok = 0;
      break;
    }
    F.Width  = Rows[I].Width;
    F.Height = Rows[I].Height;
    memset (&Want, 0, sizeof (Want));
    VpcH265ExpectGeometry (&F, &Want);
    if ((Want.Width != Rows[I].Width) || (Want.Height != Rows[I].Height) ||
        (Want.CodedWidth != Rows[I].CodedWidth) || (Want.CodedHeight != Rows[I].CodedHeight) ||
        (Want.ConfWinRight != Rows[I].ConfRight) || (Want.ConfWinBottom != Rows[I].ConfBottom)) {
      Why ("the expect filled for %ux%u is %ux%u coded %ux%u, conf %u/%u", Rows[I].Width, Rows[I].Height, Want.Width,
           Want.Height, Want.CodedWidth, Want.CodedHeight, Want.ConfWinRight, Want.ConfWinBottom);
      Ok = 0;
      break;
    }
  }
  Expect ("h265-geometry", Ok);
}

/* HEVC 段表：六段的次序、尺寸、QP、图样、帧数与每帧的帧类型（第 0 帧 IDR、其余 P；hevc_intra_352x288 是
   IDR、I、I、P）；容量不足时返回 0。 */
static void
TestH265Plan (void)
{
  static const char *const Names[VPC_H265_SEG_MAX] = {
    "hevc_176x144", "hevc_1280x720", "hevc_1920x1080", "hevc_1918x1078", "hevc_4096x2304", "hevc_intra_352x288"
  };
  static const uint32_t Widths[VPC_H265_SEG_MAX] = { 176u, 1280u, 1920u, 1918u, 4096u, 352u };
  static const uint32_t Heights[VPC_H265_SEG_MAX] = { 144u, 720u, 1080u, 1078u, 2304u, 288u };
  static const uint32_t Frames[VPC_H265_SEG_MAX] = { 10u, 10u, 10u, 10u, 2u, 4u };
  static const uint32_t Qps[VPC_H265_SEG_MAX] = { 26u, 30u, 30u, 30u, 30u, 30u };
  static const uint32_t Patterns[VPC_H265_SEG_MAX] = {
    VPC_PATTERN_A, VPC_PATTERN_B, VPC_PATTERN_A, VPC_PATTERN_A, VPC_PATTERN_A, VPC_PATTERN_A
  };
  static const uint32_t IntraTypes[4] = { VPC_PLAN_IDR, VPC_PLAN_I, VPC_PLAN_I, VPC_PLAN_P };
  VPC_PLAN_SEGMENT Segs[VPC_H265_SEG_MAX];
  uint32_t         Count;
  uint32_t         S;
  uint32_t         I;
  int              Ok = 1;

  memset (Segs, 0, sizeof (Segs));
  Count = VpcH265SegmentPlan (Segs, VPC_H265_SEG_MAX);
  Why ("the h265 plan has %u segment(s), want %u", Count, VPC_H265_SEG_MAX);
  Ok = (Count == VPC_H265_SEG_MAX) ? 1 : 0;
  for (S = 0u; (S < Count) && (Ok != 0); S++) {
    if ((strcmp (Segs[S].Name, Names[S]) != 0) || (Segs[S].FrameCount != Frames[S]) ||
        (Segs[S].Profile != VPC_H265_PROFILE_MAIN) || (Segs[S].Pattern != Patterns[S])) {
      Why ("segment %u is %s with %u frame(s), profile %u, pattern %u", S, Segs[S].Name, Segs[S].FrameCount,
           Segs[S].Profile, Segs[S].Pattern);
      Ok = 0;
      break;
    }
    for (I = 0u; (I < Segs[S].FrameCount) && (Ok != 0); I++) {
      const VPC_PLAN_FRAME *F = &Segs[S].Frame[I];

      if ((F->Width != Widths[S]) || (F->Height != Heights[S]) || (F->Qp != Qps[S])) {
        Why ("%s frame %u is %ux%u qp %u", Segs[S].Name, I, F->Width, F->Height, F->Qp);
        Ok = 0;
      }
    }
  }
  Expect ("h265-plan-segments", Ok);

  /* 每段第 0 帧是 IDR、其余是 P（本表没有段内换尺寸的帧）；hevc_intra_352x288 是 IDR、I、I、P */
  Ok = 1;
  for (S = 0u; (S < Count) && (Ok != 0); S++) {
    for (I = 0u; I < Segs[S].FrameCount; I++) {
      uint32_t WantType = (I == 0u) ? VPC_PLAN_IDR : VPC_PLAN_P;

      if ((S == 5u) && (I < 4u)) {
        WantType = IntraTypes[I];
      }

      if (Segs[S].Frame[I].FrameType != WantType) {
        Why ("%s frame %u is type %u, want %u", Segs[S].Name, I, Segs[S].Frame[I].FrameType, WantType);
        Ok = 0;
        break;
      }
    }
  }
  Expect ("h265-plan-frame-types", Ok);

  memset (Segs, 0x5A, sizeof (Segs));
  Count = VpcH265SegmentPlan (Segs, VPC_H265_SEG_MAX - 1u);
  Why ("an h265 plan with room for %u segments returned %u", VPC_H265_SEG_MAX - 1u, Count);
  Expect ("h265-plan-capacity", (Count == 0u));
}

/* 一块能装下六段参数集的缓冲。VPS、SPS 与 PPS 合计不到 200 字节，给 4096 足够。 */
static uint8_t g_h265_params[4096];

/* 同上，另装手写的两个片段：参数集加两个片头不到 200 字节。 */
static uint8_t g_h265_stream[4096];

/*
 * 真实输入：编码库对五个尺寸各写一次参数集（venc_h265_write_headers，level 下限给 0 = 只按尺寸取），
 * 再用 VpcCheckH265Syntax 只核参数集（没有片）。期望里几何六项按尺寸推、profile 1、色度格式 1、两个位深 0、
 * POC 位数 12、三件约定都是 0；level 取库写进结构的值，4096×2304 另核 180（level 6.0）。
 */
static void
TestH265Params (void)
{
  static const uint32_t Sizes[VPC_H265_SEG_MAX][2] = {
    { 176u, 144u }, { 1280u, 720u }, { 1920u, 1080u }, { 1918u, 1078u }, { 4096u, 2304u }, { 352u, 288u }
  };
  VENC_H265_PS       Ps;
  VENC_H265_PS_ERROR PsErr;
  VPC_H265_EXPECT    Want;
  VPC_H265_SYNTAX    Syn;
  VPC_PLAN_FRAME     F;
  uint32_t           Code;
  size_t             I;
  size_t             Bytes;
  char               Label[96];
  int                Rc;

  memset (&F, 0, sizeof (F));
  for (I = 0u; I < VPC_H265_SEG_MAX; I++) {
    memset (g_h265_params, 0, sizeof (g_h265_params));
    Code = venc_h265_write_headers (Sizes[I][0], Sizes[I][1], VENC_H265_PROFILE_MAIN, VENC_H265_LEVEL_NONE,
                                    g_h265_params, sizeof (g_h265_params), &Ps, &PsErr);
    Bytes = (size_t)Ps.VpsLen + (size_t)Ps.SpsLen + (size_t)Ps.PpsLen;
    memset (&Want, 0, sizeof (Want));
    Want.ProfileIdc           = VPC_H265_PROFILE_MAIN;
    Want.LevelIdc             = (I == 4u) ? 180u : Ps.LevelIdc;
    Want.ChromaFormatIdc      = 1u;
    Want.BitDepthLumaMinus8   = 0u;
    Want.BitDepthChromaMinus8 = 0u;
    F.Width                   = Sizes[I][0];
    F.Height                  = Sizes[I][1];
    VpcH265ExpectGeometry (&F, &Want);
    Want.Log2MaxPocLsbMinus4 = 12u;
    Want.NumShortTermRps     = 0u;
    Want.TemporalMvp         = 0u;
    Want.DeblockingOverride  = 0u;
    Rc = VpcCheckH265Syntax (g_h265_params, Bytes, &Want, NULL, 0u, &Syn);

    snprintf (Label, sizeof (Label), "h265-params-%ux%u", Sizes[I][0], Sizes[I][1]);
    Why ("write_headers code %u (%s %u), %u byte(s); rc %d err %d at %s/%s diffs %d first %s frame %u want %lld got "
         "%lld; sps %u/%u %ux%u conf %u/%u rps %u tmvp %u pps override %u",
         Code, (PsErr.Field != NULL) ? PsErr.Field : "-", PsErr.Value, (unsigned)Bytes, Rc, Syn.Err,
         (Syn.ErrPlace != NULL) ? Syn.ErrPlace : "-", (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.Mismatch,
         (Syn.Field != NULL) ? Syn.Field : "-", Syn.Frame, (long long)Syn.Want, (long long)Syn.Got, Syn.Sps.ProfileIdc,
         Syn.Sps.LevelIdc, Syn.Sps.Width, Syn.Sps.Height, Syn.Sps.ConfWinRightOffset, Syn.Sps.ConfWinBottomOffset,
         Syn.Sps.NumShortTermRps, Syn.Sps.TemporalMvpEnabled, Syn.Pps.DeblockingFilterOverrideEnabled);
    Expect (Label, (Code == VENC_H265_PS_OK) && (Bytes != 0u) && (Rc == VPC_SYNTAX_OK) && (Syn.NalCount == 3u) &&
                      (Syn.SliceCount == 0u) && (Syn.Sps.LevelIdc == Want.LevelIdc));
  }

  /* 4096×2304 的 SPS 报 general_level_idc 180（level 6.0）：库给的值与码流里的一致 */
  (void)venc_h265_write_headers (4096u, 2304u, VENC_H265_PROFILE_MAIN, VENC_H265_LEVEL_NONE, g_h265_params,
                                 sizeof (g_h265_params), &Ps, &PsErr);
  Rc = VpcCheckH265Syntax (g_h265_params, (size_t)Ps.VpsLen + (size_t)Ps.SpsLen + (size_t)Ps.PpsLen, &Want, NULL, 0u,
                           &Syn);
  Why ("4096x2304 gives level %u in the struct and %u in the SPS (rc %d at %s)", Ps.LevelIdc, Syn.Sps.LevelIdc, Rc,
       (Syn.ErrPlace != NULL) ? Syn.ErrPlace : "-");
  Expect ("h265-params-level6", (Ps.LevelIdc == 180u) && (Syn.Sps.LevelIdc == 180u));
}

/* 把一段向量的参数集与全部帧的片段拼成整段 Annex B 码流；失败时返回 NULL。 */
static uint8_t *
H265VectorStream (const VDVH_SEGMENT *Seg, size_t *Bytes)
{
  size_t   Total = Seg->ParamsBytes;
  size_t   Pos;
  uint32_t F;
  uint8_t *Buf;

  *Bytes = 0u;
  for (F = 0u; F < Seg->FrameCount; F++) {
    Total += Seg->Frames[F].Bytes;
  }
  Buf = (uint8_t *)malloc (Total);
  if (Buf == NULL) {
    return NULL;
  }
  memcpy (Buf, Seg->Params, Seg->ParamsBytes);
  Pos = Seg->ParamsBytes;
  for (F = 0u; F < Seg->FrameCount; F++) {
    memcpy (Buf + Pos, Seg->Frames[F].Data, Seg->Frames[F].Bytes);
    Pos += Seg->Frames[F].Bytes;
  }
  *Bytes = Total;
  return Buf;
}

/*
 * 按一段向量的段字段与帧字段填期望：几何、位深、色度格式与 POC 位数取向量记下的值（POC 位数在每帧的
 * DXVA_PicParams_HEVC 里）；level、三件约定与片 QP 不核——向量头没有 level，码流来自别家编码器（SPS 带
 * 短期参考集、可能开 TMVP 与加权预测），片 QP 没有期望值的来源。
 */
static void
H265VectorWant (const VDVH_SEGMENT *Seg, VPC_H265_EXPECT *Want, VPC_H265_FRAME_WANT *Frames)
{
  DXVA_PicParams_HEVC Pp;
  uint32_t            F;

  memcpy (&Pp, Seg->Frames[0].PicParams, sizeof (Pp));
  memset (Want, 0, sizeof (*Want));
  Want->ProfileIdc           = Seg->ProfileIdc;
  Want->LevelIdc             = VPC_H265_NOCARE;
  Want->ChromaFormatIdc      = 1u;
  Want->BitDepthLumaMinus8   = Seg->BitDepth - 8u;
  Want->BitDepthChromaMinus8 = Seg->BitDepth - 8u;
  Want->Width                = Seg->Width;
  Want->Height               = Seg->Height;
  Want->CodedWidth           = Seg->CodedWidth;
  Want->CodedHeight          = Seg->CodedHeight;
  Want->ConfWinRight         = (Seg->CodedWidth - Seg->Width) / 2u;
  Want->ConfWinBottom        = (Seg->CodedHeight - Seg->Height) / 2u;
  Want->Log2MaxPocLsbMinus4  = Pp.log2_max_pic_order_cnt_lsb_minus4;
  Want->NumShortTermRps      = VPC_H265_NOCARE;
  Want->TemporalMvp          = VPC_H265_NOCARE;
  Want->DeblockingOverride   = VPC_H265_NOCARE;
  for (F = 0u; F < Seg->FrameCount; F++) {
    Frames[F].SliceType = Seg->Frames[F].FrameType;
    Frames[F].PocLsb    = (uint32_t)Seg->Frames[F].Poc;
    Frames[F].Qp        = VPC_H265_NOCARE;
    Frames[F].NalType   = VPC_H265_NOCARE;
    Frames[F].RpsCount  = VPC_H265_NOCARE;
  }
}

/*
 * 真实输入：解码探针的两段 8 位 HEVC 向量（参数集加全部帧的片段）走语法核对。第一层（几何、位深、色度格式、
 * POC 位数、片类型序列、POC 低位序列）全部相符，片数等于帧数。10 位的段要 P010 的输出，本程序编不出 10 位
 * 码流，不用它。
 */
static void
TestH265Vectors (void)
{
  VPC_H265_EXPECT      Want;
  VPC_H265_FRAME_WANT  Frames[16];
  VPC_H265_SYNTAX      Syn;
  size_t               S;
  uint32_t             Checked = 0u;
  int                  Ok = 1;

  for (S = 0u; S < VDVH_SEGMENT_COUNT; S++) {
    const VDVH_SEGMENT *Seg = &k_vdvh_segments[S];
    char                Label[96];
    uint8_t            *Buf;
    size_t              Bytes = 0u;
    int                 Rc;

    if ((Seg->BitDepth != 8u) || (Seg->FrameCount == 0u) || (Seg->FrameCount > 16u)) {
      continue;
    }
    Buf = H265VectorStream (Seg, &Bytes);
    if (Buf == NULL) {
      Why ("out of memory for %s", Seg->Name);
      Expect ("h265-vectors-memory", 0);
      return;
    }
    H265VectorWant (Seg, &Want, Frames);
    Rc = VpcCheckH265Syntax (Buf, Bytes, &Want, Frames, Seg->FrameCount, &Syn);
    snprintf (Label, sizeof (Label), "h265-vectors-%s", Seg->Name);
    Why ("rc %d err %d at %s/%s diffs %d first %s frame %u want %lld got %lld; %u nal(s), %u slice(s), %u picture(s) "
         "of %u; sps profile %u level %u %ux%u conf %u/%u poc bits %u rps %u",
         Rc, Syn.Err, (Syn.ErrPlace != NULL) ? Syn.ErrPlace : "-", (Syn.ErrField != NULL) ? Syn.ErrField : "-",
         Syn.Mismatch, (Syn.Field != NULL) ? Syn.Field : "-", Syn.Frame, (long long)Syn.Want, (long long)Syn.Got,
         Syn.NalCount, Syn.SliceCount, Syn.PictureCount, Seg->FrameCount, Syn.Sps.ProfileIdc, Syn.Sps.LevelIdc,
         Syn.Sps.Width, Syn.Sps.Height, Syn.Sps.ConfWinRightOffset, Syn.Sps.ConfWinBottomOffset,
         Syn.Sps.Log2MaxPocLsbMinus4, Syn.Sps.NumShortTermRps);
    if ((Rc != VPC_SYNTAX_OK) || (Syn.PictureCount != Seg->FrameCount)) {
      Ok = 0;
    }
    Expect (Label, (Rc == VPC_SYNTAX_OK) && (Syn.PictureCount == Seg->FrameCount));
    free (Buf);
    Checked++;
  }
  Why ("%u of the %u vector segment(s) are 8-bit", Checked, VDVH_SEGMENT_COUNT);
  Expect ("h265-vectors-segments", (Ok != 0) && (Checked == 2u));
}

/*
 * 四处故意不符，都用第一段 8 位向量（hevc-main-320x240，SPS 里带一个短期参考集）的同一份整段码流：
 *   - 期望"短期参考集个数 0"而 SPS 里是 1：判出该字段与两个取值，帧号不属于某一帧；
 *   - 去掉参数集开头的 VPS：判出第一个 NAL 的类型是 SPS（33）而不是 VPS（32）；
 *   - 期望第 1 帧是 I 片而码流里是 P 片：判出片类型与帧号 1；
 *   - 把 SPS 截掉后一半：参数集解析不出来，出参写解析器的位置与字段名。
 */
static void
TestH265Rejects (void)
{
  const VDVH_SEGMENT *Seg = &k_vdvh_segments[0];
  HPHE_NAL            Nals[VPC_H265_MAX_NALS];
  HPHE_ERR            NalErr;
  VPC_H265_EXPECT     Want;
  VPC_H265_FRAME_WANT Frames[16];
  VPC_H265_SYNTAX     Syn;
  uint32_t            Count = 0u;
  uint8_t            *Buf;
  uint8_t            *Cut;
  size_t              Bytes = 0u;
  size_t              CutBytes;
  size_t              Keep;
  int                 Rc;

  Buf = H265VectorStream (Seg, &Bytes);
  if ((Buf == NULL) || (HpheSplitAnnexB (Buf, Bytes, Nals, VPC_H265_MAX_NALS, &Count, &NalErr) != HPHE_OK) ||
      (Count < 4u) || (Nals[0].Type != HPHE_NAL_VPS) || (Nals[1].Type != HPHE_NAL_SPS) ||
      (Nals[2].Type != HPHE_NAL_PPS)) {
    Why ("%s does not start with a VPS, an SPS and a PPS", Seg->Name);
    Expect ("h265-rejects-input", 0);
    free (Buf);
    return;
  }

  /* 期望"短期参考集个数 0"：SPS 里是 1 */
  H265VectorWant (Seg, &Want, Frames);
  Want.NumShortTermRps = 0u;
  Rc = VpcCheckH265Syntax (Buf, Bytes, &Want, Frames, Seg->FrameCount, &Syn);
  Why ("rc %d err %d at %s/%s field %s frame %u want %lld got %lld", Rc, Syn.Err,
       (Syn.ErrPlace != NULL) ? Syn.ErrPlace : "-", (Syn.ErrField != NULL) ? Syn.ErrField : "-",
       (Syn.Field != NULL) ? Syn.Field : "-", Syn.Frame, (long long)Syn.Want, (long long)Syn.Got);
  Expect ("h265-rps-expected-zero",
          (Rc == VPC_SYNTAX_MISMATCH) && (Syn.Field != NULL) &&
            (strcmp (Syn.Field, "sps.num_short_term_ref_pic_sets") == 0) && (Syn.Want == 0) &&
            (Syn.Got == (int64_t)Seg->NumShortTermRps) && (Syn.Frame == VPC_H265_FRAME_NONE));

  /* 去掉开头的 VPS：第一个 NAL 变成 SPS */
  H265VectorWant (Seg, &Want, Frames);
  CutBytes = Bytes - Nals[1].StartCode;
  Cut      = (uint8_t *)malloc (CutBytes);
  if (Cut == NULL) {
    Why ("out of memory for the stream without a VPS");
    Expect ("h265-no-vps", 0);
  } else {
    memcpy (Cut, Buf + Nals[1].StartCode, CutBytes);
    Rc = VpcCheckH265Syntax (Cut, CutBytes, &Want, Frames, Seg->FrameCount, &Syn);
    Why ("rc %d field %s want %lld got %lld", Rc, (Syn.Field != NULL) ? Syn.Field : "-", (long long)Syn.Want,
         (long long)Syn.Got);
    Expect ("h265-no-vps", (Rc == VPC_SYNTAX_MISMATCH) && (Syn.Field != NULL) &&
                             (strcmp (Syn.Field, "nal[0].nal_unit_type") == 0) && (Syn.Want == 32) &&
                             (Syn.Got == 33));
    free (Cut);
  }

  /* 第 1 帧的片类型期望写成 I：码流里是 P */
  H265VectorWant (Seg, &Want, Frames);
  Frames[1].SliceType = HPHE_SLICE_I;
  Rc = VpcCheckH265Syntax (Buf, Bytes, &Want, Frames, Seg->FrameCount, &Syn);
  Why ("rc %d field %s frame %u want %lld got %lld", Rc, (Syn.Field != NULL) ? Syn.Field : "-", Syn.Frame,
       (long long)Syn.Want, (long long)Syn.Got);
  Expect ("h265-slice-type",
          (Rc == VPC_SYNTAX_MISMATCH) && (Syn.Field != NULL) && (strcmp (Syn.Field, "slice.slice_type") == 0) &&
            (Syn.Frame == 1u) && (Syn.Want == (int64_t)HPHE_SLICE_I) && (Syn.Got == (int64_t)HPHE_SLICE_P));

  /* SPS 截掉后一半：从 SPS 的中间直接接上 PPS */
  H265VectorWant (Seg, &Want, Frames);
  Keep     = (Nals[1].End - Nals[1].StartCode) / 2u;
  CutBytes = Nals[1].StartCode + Keep + (Bytes - Nals[2].StartCode);
  Cut      = (uint8_t *)malloc (CutBytes);
  if (Cut == NULL) {
    Why ("out of memory for the truncated SPS");
    Expect ("h265-truncated-sps", 0);
  } else {
    memcpy (Cut, Buf, Nals[1].StartCode + Keep);
    memcpy (Cut + Nals[1].StartCode + Keep, Buf + Nals[2].StartCode, Bytes - Nals[2].StartCode);
    Rc = VpcCheckH265Syntax (Cut, CutBytes, &Want, Frames, Seg->FrameCount, &Syn);
    Why ("rc %d err %d at %s/%s value %u", Rc, Syn.Err, (Syn.ErrPlace != NULL) ? Syn.ErrPlace : "-",
         (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.ErrValue);
    Expect ("h265-truncated-sps",
            (Rc == VPC_SYNTAX_BAD_STREAM) && (Syn.Err != HPHE_OK) && (Syn.ErrPlace != NULL) &&
              (strcmp (Syn.ErrPlace, "sps") == 0) && (Syn.ErrField != NULL));
    free (Cut);
  }

  free (Buf);
}

/*
 * 真实输入：库对 176×144 写出的参数集，接上按本库的片头写法手写的两个片段（一个 IDR 的 I 片、一个 P 片），
 * 核对片头的 slice_qp_delta 换算出的 SliceQpY = 26 + init_qp_minus26 + delta：IDR 写偏移 0 得 26，P 片写
 * 偏移 4 得 30（与库"0x03C0 的 QP 字段减 PPS 的 26"同一口径）。片头各项按库的参数集取值：SAO 两路开、
 * 去块覆盖关、TMVP 关、SPS 不带短期参考集（P 片的参考集显式写在片头）、CABAC 初始化的标志写在片头、
 * 参考表的修改开关打开但只有一个参考（NumPicTotalCurr 为 1，不写修改表）。P 片的片 QP 期望写 31 时判出
 * 片 QP 不符与帧号。
 */
static void
TestH265SliceQp (void)
{
  VENC_H265_PS        Ps;
  VENC_H265_PS_ERROR  PsErr;
  VPC_H265_EXPECT     Want;
  VPC_H265_FRAME_WANT Frames[2];
  VPC_H265_SYNTAX     Syn;
  VPG_WRITER          W;
  uint32_t            Code;
  size_t              Pos;
  size_t              Bytes;
  int                 Rc;

  memset (g_h265_params, 0, sizeof (g_h265_params));
  Code = venc_h265_write_headers (176u, 144u, VENC_H265_PROFILE_MAIN, VENC_H265_LEVEL_NONE, g_h265_params,
                                  sizeof (g_h265_params), &Ps, &PsErr);
  Pos = (size_t)Ps.VpsLen + (size_t)Ps.SpsLen + (size_t)Ps.PpsLen;

  /* IDR 的 I 片：类型 19、first_slice_segment_in_pic_flag 1、no_output_of_prior_pics_flag 1、pps_id 0、
     slice_type 2（I）、SAO 两路、slice_qp_delta 0 */
  memcpy (g_h265_stream, g_h265_params, Pos);
  VpgInit (&W, g_h265_stream + Pos, sizeof (g_h265_stream) - Pos);
  VpgBeginNal (&W, 0x26u);  /* nal_unit_type 19（IDR_W_RADL）、nuh_layer_id 0、nuh_temporal_id_plus1 1 */
  VpgPutBits (&W, 0x01u, 8u);
  VpgPutBits (&W, 1u, 1);   /* first_slice_segment_in_pic_flag */
  VpgPutBits (&W, 1u, 1);   /* no_output_of_prior_pics_flag */
  VpgPutUe (&W, 0u);        /* slice_pic_parameter_set_id */
  VpgPutUe (&W, 2u);        /* slice_type：I 片 */
  VpgPutBits (&W, 1u, 1);   /* slice_sao_luma_flag */
  VpgPutBits (&W, 1u, 1);   /* slice_sao_chroma_flag */
  VpgPutSe (&W, 0);         /* slice_qp_delta：26 */
  VpgTrailingBits (&W);
  (void)VpgEndNal (&W);
  Pos += W.Len;

  /* 它的 P 片：类型 1、POC 低位 1、短期参考集显式（一个负向参考）、SAO 两路、参考号不覆盖、CABAC 初始化
     标志 0、合并候选上限照缺省、slice_qp_delta 4 */
  VpgInit (&W, g_h265_stream + Pos, sizeof (g_h265_stream) - Pos);
  VpgBeginNal (&W, 0x02u);  /* nal_unit_type 1（TRAIL_R） */
  VpgPutBits (&W, 0x01u, 8u);
  VpgPutBits (&W, 1u, 1);   /* first_slice_segment_in_pic_flag */
  VpgPutUe (&W, 0u);        /* slice_pic_parameter_set_id */
  VpgPutUe (&W, 1u);        /* slice_type：P 片 */
  VpgPutBits (&W, 1u, (unsigned)Ps.Log2MaxPocLsbMinus4 + 4u);  /* slice_pic_order_cnt_lsb */
  VpgPutBits (&W, 0u, 1);   /* short_term_ref_pic_set_sps_flag：参考集显式写在片头 */
  VpgPutUe (&W, 1u);        /* num_negative_pics */
  VpgPutUe (&W, 0u);        /* num_positive_pics */
  VpgPutUe (&W, 0u);        /* delta_poc_s0_minus1 */
  VpgPutBits (&W, 1u, 1);   /* used_by_curr_pic_s0_flag */
  VpgPutBits (&W, 1u, 1);   /* slice_sao_luma_flag */
  VpgPutBits (&W, 1u, 1);   /* slice_sao_chroma_flag */
  VpgPutBits (&W, 0u, 1);   /* num_ref_idx_active_override_flag */
  VpgPutBits (&W, 0u, 1);   /* cabac_init_flag */
  VpgPutUe (&W, 0u);        /* five_minus_max_num_merge_cand */
  VpgPutSe (&W, 4);         /* slice_qp_delta：30 */
  VpgTrailingBits (&W);
  (void)VpgEndNal (&W);
  Bytes = Pos + W.Len;

  memset (&Want, 0, sizeof (Want));
  memset (Frames, 0, sizeof (Frames));
  Want.ProfileIdc           = VPC_H265_PROFILE_MAIN;
  Want.LevelIdc             = Ps.LevelIdc;
  Want.ChromaFormatIdc      = 1u;
  Want.BitDepthLumaMinus8   = 0u;
  Want.BitDepthChromaMinus8 = 0u;
  {
    VPC_PLAN_FRAME F;

    memset (&F, 0, sizeof (F));
    F.Width  = 176u;
    F.Height = 144u;
    VpcH265ExpectGeometry (&F, &Want);
  }
  Want.Log2MaxPocLsbMinus4 = (uint32_t)Ps.Log2MaxPocLsbMinus4;
  Want.NumShortTermRps     = 0u;
  Want.TemporalMvp         = 0u;
  Want.DeblockingOverride  = 0u;
  Frames[0].SliceType      = HPHE_SLICE_I;
  Frames[0].PocLsb         = 0u;
  Frames[0].Qp             = 26u;
  Frames[0].NalType        = 19u;
  Frames[0].RpsCount       = 0u;
  Frames[1].SliceType      = HPHE_SLICE_P;
  Frames[1].PocLsb         = 1u;
  Frames[1].Qp             = 30u;
  Frames[1].NalType        = 1u;
  Frames[1].RpsCount       = 1u;
  Rc = VpcCheckH265Syntax (g_h265_stream, Bytes, &Want, Frames, 2u, &Syn);
  Why ("write_headers code %u (%s %u), %u byte(s); rc %d err %d at %s/%s diffs %d first %s frame %u want %lld got "
       "%lld; %u picture(s), pps init_qp_minus26 %d",
       Code, (PsErr.Field != NULL) ? PsErr.Field : "-", PsErr.Value, (unsigned)Bytes, Rc, Syn.Err,
       (Syn.ErrPlace != NULL) ? Syn.ErrPlace : "-", (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.Mismatch,
       (Syn.Field != NULL) ? Syn.Field : "-", Syn.Frame, (long long)Syn.Want, (long long)Syn.Got, Syn.PictureCount,
       Syn.Pps.InitQpMinus26);
  Expect ("h265-slice-qp",
          (Code == VENC_H265_PS_OK) && (W.Overflow == 0) && (Rc == VPC_SYNTAX_OK) && (Syn.PictureCount == 2u) &&
            (Syn.SliceCount == 2u) && (Syn.Sps.SaoEnabled == 1u) && (Syn.Pps.CabacInitPresent == 1u));

  /* P 片的片 QP 期望写 31：码流里是 30 */
  Frames[1].Qp = 31u;
  Rc = VpcCheckH265Syntax (g_h265_stream, Bytes, &Want, Frames, 2u, &Syn);
  Why ("rc %d field %s frame %u want %lld got %lld", Rc, (Syn.Field != NULL) ? Syn.Field : "-", Syn.Frame,
       (long long)Syn.Want, (long long)Syn.Got);
  Expect ("h265-slice-qp-mismatch",
          (Rc == VPC_SYNTAX_MISMATCH) && (Syn.Field != NULL) && (strcmp (Syn.Field, "slice.slice_qp") == 0) &&
            (Syn.Frame == 1u) && (Syn.Want == 31) && (Syn.Got == 30));
}

/*
 * 一个 H.264 片头（7.3.3）：非 IDR 帧（NalType 1）按规范写；ExtraIdrPicId 非 0 时在 frame_num 之后多写一个
 * ue(65535) 的 idr_pic_id，IdrMarking 非 0 时把 dec_ref_pic_marking 按 IDR 的两位写——这两种是硬件若按片类型
 * 而不按 NAL 类型决定片头写法时会出现的错误。CABAC 时片头之后补 cabac_alignment_one_bit，再写一字节片数据与
 * rbsp_trailing_bits。返回写出的字节数。
 */
static size_t
H264SliceWrite (uint8_t *Dst, size_t Cap, const VPH_SPS *Sps, const VPH_PPS *Pps, uint8_t NalHeader,
                uint32_t SliceType, uint32_t FrameNum, uint32_t IdrPicId, uint32_t PocLsb, int32_t QpDelta,
                int ExtraIdrPicId, int IdrMarking)
{
  VPG_WRITER W;
  int        Idr = ((NalHeader & 0x1Fu) == 5u) ? 1 : 0;
  int        RefIdc = ((NalHeader & 0x60u) != 0u) ? 1 : 0;

  VpgInit (&W, Dst, Cap);
  VpgBeginNal (&W, NalHeader);
  VpgPutUe (&W, 0u);                                          /* first_mb_in_slice */
  VpgPutUe (&W, SliceType);
  VpgPutUe (&W, Pps->PpsId);
  VpgPutBits (&W, FrameNum, Sps->Log2MaxFrameNumMinus4 + 4u);
  if ((Idr != 0) || (ExtraIdrPicId != 0)) {
    VpgPutUe (&W, (Idr != 0) ? IdrPicId : 65535u);           /* idr_pic_id */
  }
  VpgPutBits (&W, PocLsb, Sps->Log2MaxPicOrderCntLsbMinus4 + 4u);
  if ((SliceType % 5u) == 0u) {
    VpgPutBits (&W, 0u, 1u);                                  /* num_ref_idx_active_override_flag */
    VpgPutBits (&W, 0u, 1u);                                  /* ref_pic_list_modification_flag_l0 */
  }
  if (RefIdc != 0) {
    if ((Idr != 0) || (IdrMarking != 0)) {
      VpgPutBits (&W, 0u, 1u);                                /* no_output_of_prior_pics_flag */
      VpgPutBits (&W, 0u, 1u);                                /* long_term_reference_flag */
    } else {
      VpgPutBits (&W, 0u, 1u);                                /* adaptive_ref_pic_marking_mode_flag */
    }
  }
  if ((Pps->EntropyCodingModeFlag != 0u) && ((SliceType % 5u) != 2u)) {
    VpgPutUe (&W, 0u);                                        /* cabac_init_idc */
  }
  VpgPutSe (&W, QpDelta);
  if (Pps->DeblockingFilterControlPresentFlag != 0u) {
    VpgPutUe (&W, 0u);
    VpgPutSe (&W, 0);
    VpgPutSe (&W, 0);
  }
  if (Pps->EntropyCodingModeFlag != 0u) {
    while (W.AccBits != 0u) {
      VpgPutBits (&W, 1u, 1u);                                /* cabac_alignment_one_bit */
    }
  }
  VpgPutBits (&W, 0x5Au, 8u);                                 /* 一字节片数据 */
  VpgTrailingBits (&W);
  (void)VpgEndNal (&W);
  return (W.Overflow != 0) ? 0u : W.Len;
}

/*
 * 非 IDR 帧内帧的片头核对（-h264e 的 intra_352x288 一段在开发板上编的就是这种帧）：编码库为 352×288 Main
 * 写出的参数集，接段表第 1 帧（I）的片头。按规范写的片头（nal_unit_type 1、slice_type 7、frame_num 1、POC 低位
 * 2、adaptive_ref_pic_marking_mode_flag 0）全部相符；多写 idr_pic_id、或 dec_ref_pic_marking 按 IDR 写时
 * 核对不通过（不符的字段或解析失败）。
 */
static void
TestH264IntraHeader (void)
{
  static uint8_t     Buf[512];
  VPC_PLAN_SEGMENT   Segs[VPC_SEG_MAX];
  VPC_SYNTAX_WANT    Want;
  VPC_SYNTAX         Syn;
  VENC_H264_PS       Ps;
  VENC_H264_PS_ERROR PsErr;
  VPH_SPS            Sps;
  VPH_PPS            Pps;
  uint32_t           Code;
  size_t             PsLen;
  size_t             Len;
  int                Rc;

  (void)VpcSegmentPlan (Segs, VPC_SEG_MAX);
  memset (Buf, 0, sizeof (Buf));
  Code = venc_h264_write_headers (352u, 288u, VPC_PROFILE_MAIN, 0u, Buf, sizeof (Buf), &Ps, &PsErr);
  PsLen = (size_t)Ps.SpsLen + (size_t)Ps.PpsLen;
  VpcSyntaxExpect (&Segs[6], 1u, &Want);
  (void)VpcCheckSyntax (Buf, PsLen, &Want, &Syn);
  Sps = Syn.Sps;
  Pps = Syn.Pps;

  Len = H264SliceWrite (Buf + PsLen, sizeof (Buf) - PsLen, &Sps, &Pps, 0x61u, 7u, 1u, 0u, 2u,
                        (int32_t)Want.Qp - 26 - Pps.PicInitQpMinus26, 0, 0);
  Rc = VpcCheckSyntax (Buf, PsLen + Len, &Want, &Syn);
  Why ("write_headers code %u, %u byte(s) of slice; rc %d at %s, %u diff(s), first %s want %lld got %lld, header %u "
       "bit(s), alignment %u", Code, (unsigned)Len, Rc, (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.DiffCount,
       (Syn.DiffStored != 0u) ? Syn.Diff[0].Field : "-", (Syn.DiffStored != 0u) ? (long long)Syn.Diff[0].Want : 0ll,
       (Syn.DiffStored != 0u) ? (long long)Syn.Diff[0].Got : 0ll, Syn.SliceHeaderBits, Syn.CabacAlignOk);
  Expect ("intra-h264-header", (Code == VENC_H264_PS_OK) && (Len != 0u) && (Rc == VPC_SYNTAX_OK) &&
                                 (Syn.Slice.IdrPicFlag == 0u) && (Syn.Slice.FrameNum == 1u) &&
                                 (Syn.Slice.PicOrderCntLsb == 2u) && (Syn.CabacAlignOk == 1u));

  Len = H264SliceWrite (Buf + PsLen, sizeof (Buf) - PsLen, &Sps, &Pps, 0x61u, 7u, 1u, 0u, 2u,
                        (int32_t)Want.Qp - 26 - Pps.PicInitQpMinus26, 1, 0);
  Rc = VpcCheckSyntax (Buf, PsLen + Len, &Want, &Syn);
  Why ("an extra idr_pic_id gives rc %d at %s, %u diff(s), first %s", Rc, (Syn.ErrField != NULL) ? Syn.ErrField : "-",
       Syn.DiffCount, (Syn.DiffStored != 0u) ? Syn.Diff[0].Field : "-");
  Expect ("intra-h264-extra-idr-pic-id", (Len != 0u) && (Rc != VPC_SYNTAX_OK));

  Len = H264SliceWrite (Buf + PsLen, sizeof (Buf) - PsLen, &Sps, &Pps, 0x61u, 7u, 1u, 0u, 2u,
                        (int32_t)Want.Qp - 26 - Pps.PicInitQpMinus26, 0, 1);
  Rc = VpcCheckSyntax (Buf, PsLen + Len, &Want, &Syn);
  Why ("an IDR-style dec_ref_pic_marking gives rc %d at %s, %u diff(s), first %s", Rc,
       (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.DiffCount, (Syn.DiffStored != 0u) ? Syn.Diff[0].Field : "-");
  Expect ("intra-h264-idr-marking", (Len != 0u) && (Rc != VPC_SYNTAX_OK));
}

/*
 * 一个 HEVC 片头（7.3.6.1）。CraAsIdr 非 0 时 CRA 的片头按 IDR 的写法省去 POC 低位与短期参考集，NoOutput 为 0
 * 时省去 no_output_of_prior_pics_flag——两种是硬件若按片类型而不按 NAL 类型决定片头写法时会出现的错误。
 * 片头末尾写 byte_alignment()。P 片只有一个负向参考（上一帧）。返回写出的字节数。
 */
static size_t
H265SliceWrite (uint8_t *Dst, size_t Cap, const HPHE_SPS *Sps, const HPHE_PPS *Pps, uint32_t NalType,
                uint32_t SliceType, uint32_t PocLsb, int32_t QpDelta, int CraAsIdr, int NoOutput)
{
  VPG_WRITER W;
  int        Irap = ((NalType >= 16u) && (NalType <= 23u)) ? 1 : 0;
  int        Idr = ((NalType == 19u) || (NalType == 20u) || (CraAsIdr != 0)) ? 1 : 0;

  VpgInit (&W, Dst, Cap);
  VpgBeginNal (&W, (uint8_t)(NalType << 1));
  VpgPutBits (&W, 0x01u, 8u);                                 /* nuh_layer_id 0、nuh_temporal_id_plus1 1 */
  VpgPutBits (&W, 1u, 1u);                                    /* first_slice_segment_in_pic_flag */
  if ((Irap != 0) && (NoOutput != 0)) {
    VpgPutBits (&W, 0u, 1u);                                  /* no_output_of_prior_pics_flag */
  }
  VpgPutUe (&W, 0u);                                          /* slice_pic_parameter_set_id */
  VpgPutUe (&W, SliceType);
  if (Idr == 0) {
    VpgPutBits (&W, PocLsb, Sps->Log2MaxPocLsbMinus4 + 4u);
    VpgPutBits (&W, 0u, 1u);                                  /* short_term_ref_pic_set_sps_flag */
    VpgPutUe (&W, (SliceType == HPHE_SLICE_P) ? 1u : 0u);     /* num_negative_pics */
    VpgPutUe (&W, 0u);                                        /* num_positive_pics */
    if (SliceType == HPHE_SLICE_P) {
      VpgPutUe (&W, 0u);                                      /* delta_poc_s0_minus1 */
      VpgPutBits (&W, 1u, 1u);                                /* used_by_curr_pic_s0_flag */
    }
  }
  if (Sps->SaoEnabled != 0u) {
    VpgPutBits (&W, 1u, 1u);                                  /* slice_sao_luma_flag */
    VpgPutBits (&W, 1u, 1u);                                  /* slice_sao_chroma_flag */
  }
  if (SliceType == HPHE_SLICE_P) {
    VpgPutBits (&W, 0u, 1u);                                  /* num_ref_idx_active_override_flag */
    if (Pps->CabacInitPresent != 0u) {
      VpgPutBits (&W, 0u, 1u);                                /* cabac_init_flag */
    }
    VpgPutUe (&W, 0u);                                        /* five_minus_max_num_merge_cand */
  }
  VpgPutSe (&W, QpDelta);
  if (Pps->LoopFilterAcrossSlicesEnabled != 0u) {
    VpgPutBits (&W, 0u, 1u);                                  /* slice_loop_filter_across_slices_enabled_flag */
  }
  VpgTrailingBits (&W);                                       /* byte_alignment()：1 与补齐的 0 */
  VpgPutBits (&W, 0x5Au, 8u);                                 /* 一字节片数据 */
  VpgTrailingBits (&W);
  (void)VpgEndNal (&W);
  return (W.Overflow != 0) ? 0u : W.Len;
}

/*
 * CRA 片头的核对（-h265e 的 hevc_intra_352x288 一段在开发板上编的就是这种帧）：编码库为 352×288 写出的参数集，
 * 接 IDR、CRA（POC 1，片头有 no_output_of_prior_pics_flag、POC 低位与空的短期参考集）、参考 CRA 的 P（POC 2）。
 * 按规范写的三帧全部相符；CRA 的片头按 IDR 写（省去 POC 与参考集）、或省去 no_output_of_prior_pics_flag 时
 * 核对不通过。
 */
static void
TestH265CraHeader (void)
{
  VENC_H265_PS        Ps;
  VENC_H265_PS_ERROR  PsErr;
  VPC_H265_EXPECT     Want;
  VPC_H265_FRAME_WANT Frames[3];
  VPC_H265_SYNTAX     Syn;
  VPC_PLAN_FRAME      F;
  uint32_t            Code;
  size_t              PsLen;
  size_t              Pos;
  int                 Variant;
  int                 Rc[3];

  memset (g_h265_params, 0, sizeof (g_h265_params));
  Code = venc_h265_write_headers (352u, 288u, VENC_H265_PROFILE_MAIN, VENC_H265_LEVEL_NONE, g_h265_params,
                                  sizeof (g_h265_params), &Ps, &PsErr);
  PsLen = (size_t)Ps.VpsLen + (size_t)Ps.SpsLen + (size_t)Ps.PpsLen;
  memset (&Want, 0, sizeof (Want));
  memset (&F, 0, sizeof (F));
  F.Width  = 352u;
  F.Height = 288u;
  VpcH265ExpectGeometry (&F, &Want);
  Want.ProfileIdc          = VPC_H265_PROFILE_MAIN;
  Want.LevelIdc            = Ps.LevelIdc;
  Want.ChromaFormatIdc     = 1u;
  Want.Log2MaxPocLsbMinus4 = (uint32_t)Ps.Log2MaxPocLsbMinus4;
  Want.NumShortTermRps     = 0u;
  Want.TemporalMvp         = 0u;
  Want.DeblockingOverride  = 0u;
  (void)VpcCheckH265Syntax (g_h265_params, PsLen, &Want, NULL, 0u, &Syn);

  memset (Frames, 0, sizeof (Frames));
  Frames[0].SliceType = HPHE_SLICE_I;
  Frames[0].PocLsb    = 0u;
  Frames[0].Qp        = 30u;
  Frames[0].NalType   = 19u;
  Frames[0].RpsCount  = 0u;
  Frames[1]           = Frames[0];
  Frames[1].PocLsb    = 1u;
  Frames[1].NalType   = 21u;
  Frames[2].SliceType = HPHE_SLICE_P;
  Frames[2].PocLsb    = 2u;
  Frames[2].Qp        = 30u;
  Frames[2].NalType   = 1u;
  Frames[2].RpsCount  = 1u;

  for (Variant = 0; Variant < 3; Variant++) {
    memcpy (g_h265_stream, g_h265_params, PsLen);
    Pos = PsLen;
    Pos += H265SliceWrite (g_h265_stream + Pos, sizeof (g_h265_stream) - Pos, &Syn.Sps, &Syn.Pps, 19u, HPHE_SLICE_I,
                           0u, 30 - 26 - Syn.Pps.InitQpMinus26, 0, 1);
    Pos += H265SliceWrite (g_h265_stream + Pos, sizeof (g_h265_stream) - Pos, &Syn.Sps, &Syn.Pps, 21u, HPHE_SLICE_I,
                           1u, 30 - 26 - Syn.Pps.InitQpMinus26, (Variant == 1) ? 1 : 0, (Variant == 2) ? 0 : 1);
    Pos += H265SliceWrite (g_h265_stream + Pos, sizeof (g_h265_stream) - Pos, &Syn.Sps, &Syn.Pps, 1u, HPHE_SLICE_P,
                           2u, 30 - 26 - Syn.Pps.InitQpMinus26, 0, 1);
    {
      VPC_H265_SYNTAX Got;

      Rc[Variant] = VpcCheckH265Syntax (g_h265_stream, Pos, &Want, Frames, 3u, &Got);
      if (Variant == 0) {
        Why ("write_headers code %u; rc %d err %d at %s/%s, first %s frame %u want %lld got %lld, %u picture(s)", Code,
             Rc[0], Got.Err, (Got.ErrPlace != NULL) ? Got.ErrPlace : "-", (Got.ErrField != NULL) ? Got.ErrField : "-",
             (Got.Field != NULL) ? Got.Field : "-", Got.Frame, (long long)Got.Want, (long long)Got.Got,
             Got.PictureCount);
        Expect ("intra-h265-cra-header", (Code == VENC_H265_PS_OK) && (Rc[0] == VPC_SYNTAX_OK) &&
                                           (Got.PictureCount == 3u));
      } else {
        Why ("variant %d gives rc %d at %s/%s, first %s frame %u", Variant, Rc[Variant],
             (Got.ErrPlace != NULL) ? Got.ErrPlace : "-", (Got.ErrField != NULL) ? Got.ErrField : "-",
             (Got.Field != NULL) ? Got.Field : "-", Got.Frame);
        Expect ((Variant == 1) ? "intra-h265-cra-as-idr" : "intra-h265-cra-no-output-flag",
                Rc[Variant] != VPC_SYNTAX_OK);
      }
    }
  }
}

/* ---- 码率组：配置表、解析、累计统计与四个判据 -------------------------------------------------------------------- */

/*
 * 一份码率序列的读数：Count 帧，每帧的帧 QP、宏块 QP 的上下限、块数、目标位数与实际位数都取同一个值（QP 和
 * 是帧 QP × 块数），调用方按用例改其中几帧。期望值取自参考脚本 vencprobe2_ref.py 第 2、3 节（末行
 * SELFCHECK OK）：1920×1080、30 帧/秒、GOP 60、60 帧（RC_REF_FRAMES）。判据函数按入参的帧数算，60 帧比一个
 * 码率窗口（90 帧）短，CBR 的窗口因此是整段，与脚本的累计判法相同；270 帧与窗口的用例另见 TestRcWindow。
 */
#define RC_REF_FRAMES 60u

static void
RcFill (VPC_RC_FRAME_READING *R, uint32_t Count, uint32_t Qp, uint32_t QpMin, uint32_t QpMax, uint32_t Blocks,
        uint64_t TargetBits, uint64_t Bits)
{
  uint32_t I;

  memset (R, 0, sizeof (VPC_RC_FRAME_READING) * Count);
  for (I = 0u; I < Count; I++) {
    R[I].FrameType  = (I == 0u) ? VPC_PLAN_IDR : VPC_PLAN_P;
    R[I].Qp         = Qp;
    R[I].QpMin      = QpMin;
    R[I].QpMax      = QpMax;
    R[I].Blocks     = Blocks;
    R[I].QpSum      = Qp * Blocks;
    R[I].TargetBits = TargetBits;
    R[I].Bits       = Bits;
  }
}

/* 同一份读数，把累计位数全部放在第 0 帧：判据只看合计时用。 */
static void
RcSum (VPC_RC_FRAME_READING *R, uint32_t Count, uint64_t Total)
{
  RcFill (R, Count, 26u, VPC_RC_QP_MIN, VPC_RC_QP_MAX, 8160u, 0u, 0u);
  R[0].Bits = Total;
}

/* 五种配置的名字、模式、目标码率、峰值码率与缓冲毫秒：与参考实现的五种配置逐项相同。 */
static void
TestRcConfigs (void)
{
  static const char *const names[] = { "cbr1", "cbr2", "cbr4", "vbr2p3", "ldvbr2" };
  static const uint32_t    modes[] = { VPC_RC_MODE_CBR, VPC_RC_MODE_CBR, VPC_RC_MODE_CBR, VPC_RC_MODE_PEAK_VBR,
                                       VPC_RC_MODE_LOW_DELAY_VBR };
  static const uint32_t    targets[] = { 1000000u, 2000000u, 4000000u, 2000000u, 0u };
  static const uint32_t    peaks[] = { 0u, 0u, 0u, 3000000u, 2000000u };
  static const uint32_t    buffers[] = { 0u, 0u, 0u, 0u, 100u };
  VPC_RC_CONFIG Cfgs[VPC_RC_CFG_MAX];
  uint32_t      Count;
  uint32_t      I;
  int           Ok = 1;

  Count = VpcRcConfigs (Cfgs, VPC_RC_CFG_MAX);
  if (Count != VPC_RC_CFG_MAX) {
    Ok = 0;
  }
  for (I = 0u; (I < Count) && (I < VPC_RC_CFG_MAX); I++) {
    if ((strcmp (Cfgs[I].Name, names[I]) != 0) || (Cfgs[I].Mode != modes[I]) || (Cfgs[I].TargetBps != targets[I]) ||
        (Cfgs[I].PeakBps != peaks[I]) || (Cfgs[I].BufferMs != buffers[I])) {
      Ok = 0;
      break;
    }
  }
  Why ("the table has %u configuration(s), %u at %s mode %u target %u peak %u buffer %u", Count, I,
       (I < VPC_RC_CFG_MAX) ? Cfgs[I].Name : "-", (I < VPC_RC_CFG_MAX) ? Cfgs[I].Mode : 0u,
       (I < VPC_RC_CFG_MAX) ? Cfgs[I].TargetBps : 0u, (I < VPC_RC_CFG_MAX) ? Cfgs[I].PeakBps : 0u,
       (I < VPC_RC_CFG_MAX) ? Cfgs[I].BufferMs : 0u);
  Expect ("rc-configs", Ok);
  Why ("the empty table gives %u", VpcRcConfigs (Cfgs, 4u));
  Expect ("rc-configs-cap", VpcRcConfigs (Cfgs, 4u) == 0u);
}

/* -rc 的取值：单个名字、all、两个名字的列表，以及不认识的项（写名字）、空串与结尾的逗号（不写名字）。 */
static void
TestRcParse (void)
{
  char     Bad[VPC_RC_NAME_MAX + 1u];
  uint32_t Mask = 0u;
  int      Ok;

  Bad[0] = '\0';
  Ok = ((VpcRcParse ("cbr1", &Mask, Bad, sizeof (Bad)) == 1) && (Mask == 0x01u)) ? 1 : 0;
  Why ("cbr1 gives mask 0x%X", Mask);
  Expect ("rc-parse-one", Ok);

  Bad[0] = '\0';
  Ok = ((VpcRcParse ("all", &Mask, Bad, sizeof (Bad)) == 1) && (Mask == 0x1Fu)) ? 1 : 0;
  Why ("all gives mask 0x%X", Mask);
  Expect ("rc-parse-all", Ok);

  Bad[0] = '\0';
  Ok = ((VpcRcParse ("cbr1,ldvbr2", &Mask, Bad, sizeof (Bad)) == 1) && (Mask == 0x11u)) ? 1 : 0;
  Why ("cbr1,ldvbr2 gives mask 0x%X", Mask);
  Expect ("rc-parse-list", Ok);

  Bad[0] = '\0';
  Ok = ((VpcRcParse ("cbr4,vbr2p3", &Mask, Bad, sizeof (Bad)) == 1) && (Mask == 0x0Cu)) ? 1 : 0;
  Why ("cbr4,vbr2p3 gives mask 0x%X", Mask);
  Expect ("rc-parse-list-two", Ok);

  Ok = ((VpcRcParse ("", &Mask, Bad, sizeof (Bad)) == 0) && (Mask == 0u) && (Bad[0] == '\0')) ? 1 : 0;
  Ok = Ok && ((VpcRcParse ("cbr1,", &Mask, Bad, sizeof (Bad)) == 0) && (Mask == 0u)) ? 1 : 0;
  Why ("an empty value and a trailing comma give mask 0x%X bad \"%s\"", Mask, Bad);
  Expect ("rc-parse-empty", Ok);

  /* 不认识的项：失败、写出那一项的名字、掩码清空 */
  Bad[0] = '\0';
  Mask = 0xFFu;
  Ok = ((VpcRcParse ("cbr3", &Mask, Bad, sizeof (Bad)) == 0) && (Mask == 0u) && (strcmp (Bad, "cbr3") == 0)) ? 1 : 0;
  Why ("cbr3 gives mask 0x%X bad \"%s\"", Mask, Bad);
  Expect ("rc-parse-unknown", Ok);

  Bad[0] = '\0';
  Ok = ((VpcRcParse ("cbr1,cbr3", &Mask, Bad, sizeof (Bad)) == 0) && (strcmp (Bad, "cbr3") == 0)) ? 1 : 0;
  Why ("cbr1,cbr3 gives mask 0x%X bad \"%s\"", Mask, Bad);
  Expect ("rc-parse-unknown-second", Ok);
}

/* 码率组的一段：1920×1080、270 帧（3 个 90 帧的码率窗口）、每 60 帧一个 IDR（0、60、120、180、240）、其余 P，
   profile 与图样取调用方给的。 */
static void
TestRcSegment (void)
{
  VPC_PLAN_SEGMENT Seg;
  uint32_t         I;
  uint32_t         Idrs = 0u;
  int              Ok;

  VpcRcSegment (VPC_PROFILE_HIGH, VPC_PATTERN_C, &Seg);
  Why ("segment %s %u frame(s) profile %u pattern %u frame 0 %ux%u type %u", Seg.Name, Seg.FrameCount, Seg.Profile,
       Seg.Pattern, Seg.Frame[0].Width, Seg.Frame[0].Height, Seg.Frame[0].FrameType);
  Ok = ((strcmp (Seg.Name, "rc_1920x1080") == 0) && (Seg.FrameCount == 270u) && (VPC_RC_FRAMES == 270u) &&
        (VPC_RC_WINDOW_FRAMES == 90u) && (Seg.Profile == VPC_PROFILE_HIGH) && (Seg.Pattern == VPC_PATTERN_C) &&
        (Seg.Frame[0].FrameType == VPC_PLAN_IDR) && (Seg.Frame[0].Width == 1920u) &&
        (Seg.Frame[0].Height == 1080u)) ? 1 : 0;
  for (I = 0u; (I < Seg.FrameCount) && (Ok != 0); I++) {
    uint32_t Want = ((I % 60u) == 0u) ? VPC_PLAN_IDR : VPC_PLAN_P;

    if ((Seg.Frame[I].FrameType != Want) || (Seg.Frame[I].Width != 1920u) || (Seg.Frame[I].Height != 1080u)) {
      Why ("frame %u is type %u %ux%u, want type %u 1920x1080", I, Seg.Frame[I].FrameType, Seg.Frame[I].Width,
           Seg.Frame[I].Height, Want);
      Ok = 0;
    }
    Idrs += (Seg.Frame[I].FrameType == VPC_PLAN_IDR) ? 1u : 0u;
  }
  Expect ("rc-segment", ((Ok != 0) && (Idrs == 5u)) ? 1 : 0);

  VpcRcSegment (VPC_H265_PROFILE_MAIN, VPC_PATTERN_B, &Seg);
  Why ("the HEVC profile and pattern are %u and %u, frame 0 type %u", Seg.Profile, Seg.Pattern,
       Seg.Frame[0].FrameType);
  Expect ("rc-segment-hevc", ((Seg.Profile == VPC_H265_PROFILE_MAIN) && (Seg.Pattern == VPC_PATTERN_B) &&
                              (Seg.FrameCount == VPC_RC_FRAMES)) ? 1 : 0);
}

/*
 * 序列 A（vencprobe2_ref.py 第 3 节）：I 帧 200000 位、59 个 P 帧各 30000 位，合计 1970000 位；cbr1 的目标
 * 是 1000000 bit/s × 60 / 30 = 2000000 位，kbps 985.0、err −1.5%、判据通过。
 */
static void
TestRcSeqA (void)
{
  VPC_RC_CONFIG        Cfgs[VPC_RC_CFG_MAX];
  VPC_RC_FRAME_READING R[RC_REF_FRAMES];
  VPC_RC_TOTAL         T;
  VPC_RC_JUDGE         Jud;
  char                 Kbps[32];
  char                 Err[32];
  char                 Why2[256];
  uint32_t             Count;
  uint32_t             I;

  Count = VpcRcConfigs (Cfgs, VPC_RC_CFG_MAX);
  Why2[0] = '\0';
  RcFill (R, RC_REF_FRAMES, 26u, VPC_RC_QP_MIN, VPC_RC_QP_MAX, 8160u, 30000u, 30000u);
  R[0].TargetBits = 200000u;
  R[0].Bits       = 200000u;
  VpcRcTotal (R, RC_REF_FRAMES, &T);
  Why ("sequence A holds %llu bit(s) in %u frame(s)", (unsigned long long)T.Bits, T.Frames);
  Expect ("rc-seq-a-bits", ((T.Bits == 1970000u) && (T.Frames == RC_REF_FRAMES)) ? 1 : 0);

  VpcRcKbpsText (Kbps, sizeof (Kbps), T.Bits, T.Frames, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN);
  VpcRcErrText (Err, sizeof (Err), T.Bits, VpcRcSeqTargetBits (Cfgs[0].TargetBps, T.Frames, VPC_RC_FPS_NUM,
                                                              VPC_RC_FPS_DEN));
  Why ("kbps %s err %s, target %llu bit(s)", Kbps, Err,
       (unsigned long long)VpcRcSeqTargetBits (Cfgs[0].TargetBps, RC_REF_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN));
  Expect ("rc-seq-a-text",
          ((strcmp (Kbps, "985.0") == 0) && (strcmp (Err, "-1.5%") == 0) &&
           (VpcRcSeqTargetBits (Cfgs[0].TargetBps, RC_REF_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN) == 2000000u))
            ? 1
            : 0);

  for (I = 0u; I < Count; I++) {
    if (strcmp (Cfgs[I].Name, "cbr1") == 0) {
      break;
    }
  }
  VpcRcJudge ((I < Count) ? &Cfgs[I] : &Cfgs[0], R, RC_REF_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why2,
              sizeof (Why2));
  Why ("the judge says %u (%s) with %llu bit(s) against %llu", Jud.Code, Why2, (unsigned long long)Jud.Got,
       (unsigned long long)Jud.Want);
  Expect ("rc-seq-a-judge",
          ((I < Count) && (Jud.Code == VPC_RC_JUDGE_OK) && (Jud.Total.Bits == 1970000u) && (Jud.Total.QpMin == 26u) &&
           (Jud.Total.QpMax == 26u)) ? 1 : 0);
}

/*
 * CBR 的边界（参考脚本第 3 节）：目标是 2000000 位，2200000 与 1800000 在 ±10% 之内（取到等号）、2200001 与
 * 1799999 在外；err 依次 +10.0%、+10.0%、−10.0%、−10.0%（千分数向零截断）。
 */
static void
TestRcCbrBoundary (void)
{
  VPC_RC_CONFIG        Cfgs[VPC_RC_CFG_MAX];
  VPC_RC_FRAME_READING R[RC_REF_FRAMES];
  VPC_RC_JUDGE         Jud;
  static const uint64_t bits[] = { 2200000u, 2200001u, 1800000u, 1799999u };
  static const uint32_t codes[] = { VPC_RC_JUDGE_OK, VPC_RC_JUDGE_CBR, VPC_RC_JUDGE_OK, VPC_RC_JUDGE_CBR };
  char                 Why2[256];
  uint32_t             Count;
  uint32_t             I;
  int                  Ok = 1;

  Count = VpcRcConfigs (Cfgs, VPC_RC_CFG_MAX);
  for (I = 0u; (I < 4u) && (Ok != 0); I++) {
    Why2[0] = '\0';
    RcSum (R, RC_REF_FRAMES, bits[I]);
    VpcRcJudge (&Cfgs[0], R, RC_REF_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why2, sizeof (Why2));
    if (Jud.Code != codes[I]) {
      Ok = 0;
    }
  }
  Why ("%llu bit(s) against 2000000 gives %u (%s), want %u; %u configuration(s)", (unsigned long long)bits[(I > 0u) ? I - 1u
       : 0u], Jud.Code, Why2, codes[(I > 0u) ? I - 1u : 0u], Count);
  Expect ("rc-cbr-boundary", (Ok != 0) && (Count == VPC_RC_CFG_MAX) ? 1 : 0);

  {
    char e0[32];
    char e1[32];
    char e2[32];
    char e3[32];

    VpcRcErrText (e0, sizeof (e0), 2200000u, 2000000u);
    VpcRcErrText (e1, sizeof (e1), 2200001u, 2000000u);
    VpcRcErrText (e2, sizeof (e2), 1800000u, 2000000u);
    VpcRcErrText (e3, sizeof (e3), 1799999u, 2000000u);
    Why ("err texts are %s %s %s %s", e0, e1, e2, e3);
    Expect ("rc-cbr-err-text",
            ((strcmp (e0, "+10.0%") == 0) && (strcmp (e1, "+10.0%") == 0) && (strcmp (e2, "-10.0%") == 0) &&
             (strcmp (e3, "-10.0%") == 0)) ? 1 : 0);
  }
}

/* 峰值受限 VBR：60 帧 30 帧/秒时累计位数不超过峰值 × 2 = 6000000 位（取到等号），多一位即失败。 */
static void
TestRcPeak (void)
{
  VPC_RC_CONFIG        Cfgs[VPC_RC_CFG_MAX];
  VPC_RC_FRAME_READING R[RC_REF_FRAMES];
  VPC_RC_JUDGE         Jud;
  char                 Why2[256];
  uint32_t             I;
  uint32_t             Vbr = 0u;

  (void)VpcRcConfigs (Cfgs, VPC_RC_CFG_MAX);
  for (I = 0u; I < VPC_RC_CFG_MAX; I++) {
    if (strcmp (Cfgs[I].Name, "vbr2p3") == 0) {
      Vbr = I;
    }
  }
  Why2[0] = '\0';
  RcSum (R, RC_REF_FRAMES, 6000000u);
  VpcRcJudge (&Cfgs[Vbr], R, RC_REF_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why2, sizeof (Why2));
  Why ("6000000 bit(s) under the peak gives %u, the limit is %llu bit(s)", Jud.Code, (unsigned long long)Jud.Want);
  Expect ("rc-peak-vbr-ok", ((Jud.Code == VPC_RC_JUDGE_OK) && (Jud.Want == 6000000u)) ? 1 : 0);

  RcSum (R, RC_REF_FRAMES, 6000001u);
  VpcRcJudge (&Cfgs[Vbr], R, RC_REF_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why2, sizeof (Why2));
  Why ("6000001 bit(s) under the peak gives %u (%s)", Jud.Code, Why2);
  Expect ("rc-peak-vbr-over", (Jud.Code == VPC_RC_JUDGE_PEAK) ? 1 : 0);
}

/* 平均 QP 的判据：QpMin × 块数 ≤ QpSum ≤ QpMax × 块数，上下界取到等号。块数 32640 与 8160（H.264 1080p 的
   宏块）两组相同：652799 与 163199 在界外（少一个块），1305601 与 326401 在界外（多一个块）。 */
static void
TestRcQpRange (void)
{
  int Ok;

  Why ("32640 block(s), qp 20..40: %u %u %u %u -> %d %d %d %d", 652799u, 652800u, 1305600u, 1305601u,
       VpcRcQpOk (652799u, 32640u, 20u, 40u), VpcRcQpOk (652800u, 32640u, 20u, 40u),
       VpcRcQpOk (1305600u, 32640u, 20u, 40u), VpcRcQpOk (1305601u, 32640u, 20u, 40u));
  Ok = ((VpcRcQpOk (652799u, 32640u, 20u, 40u) == 0) && (VpcRcQpOk (652800u, 32640u, 20u, 40u) == 1) &&
        (VpcRcQpOk (1305600u, 32640u, 20u, 40u) == 1) && (VpcRcQpOk (1305601u, 32640u, 20u, 40u) == 0)) ? 1 : 0;
  Expect ("rc-qp-blocks-hevc", Ok);

  Why ("8160 block(s), qp 20..40: %u %u %u %u -> %d %d %d %d", 163199u, 163200u, 326400u, 326401u,
       VpcRcQpOk (163199u, 8160u, 20u, 40u), VpcRcQpOk (163200u, 8160u, 20u, 40u),
       VpcRcQpOk (326400u, 8160u, 20u, 40u), VpcRcQpOk (326401u, 8160u, 20u, 40u));
  Ok = ((VpcRcQpOk (163199u, 8160u, 20u, 40u) == 0) && (VpcRcQpOk (163200u, 8160u, 20u, 40u) == 1) &&
        (VpcRcQpOk (326400u, 8160u, 20u, 40u) == 1) && (VpcRcQpOk (326401u, 8160u, 20u, 40u) == 0)) ? 1 : 0;
  Expect ("rc-qp-blocks-h264", Ok);
}

/* 低延迟的单帧上限：峰值 2000000 bit/s、缓冲 100 ms 给 200000 位，截后是 187500 位；每帧目标位数超过上限即失败
   （写帧号与那个读数），全部不超过时通过。 */
static void
TestRcLowDelayCap (void)
{
  VPC_RC_CONFIG        Cfgs[VPC_RC_CFG_MAX];
  VPC_RC_FRAME_READING R[RC_REF_FRAMES];
  VPC_RC_JUDGE         Jud;
  char                 Why2[256];
  uint32_t             Ld = 0u;
  uint32_t             I;

  (void)VpcRcConfigs (Cfgs, VPC_RC_CFG_MAX);
  for (I = 0u; I < VPC_RC_CFG_MAX; I++) {
    if (strcmp (Cfgs[I].Name, "ldvbr2") == 0) {
      Ld = I;
    }
  }
  Why ("the cap is %llu bit(s) and the cut %llu bit(s)",
       (unsigned long long)VpcRcFrameCap (Cfgs[Ld].PeakBps, Cfgs[Ld].BufferMs),
       (unsigned long long)VpcRcFrameCut (VpcRcFrameCap (Cfgs[Ld].PeakBps, Cfgs[Ld].BufferMs)));
  Expect ("rc-low-delay-cap-value",
          ((VpcRcFrameCap (Cfgs[Ld].PeakBps, Cfgs[Ld].BufferMs) == 200000u) &&
           (VpcRcFrameCut (200000u) == 187500u)) ? 1 : 0);

  RcFill (R, RC_REF_FRAMES, 30u, VPC_RC_QP_MIN, VPC_RC_QP_MAX, 8160u, 187500u, 100000u);
  R[30].TargetBits = 200001u;
  Why2[0] = '\0';
  VpcRcJudge (&Cfgs[Ld], R, RC_REF_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why2, sizeof (Why2));
  Why ("a target of 200001 bit(s) at frame 30 gives %u frame %u got %llu (%s)", Jud.Code, Jud.Frame,
       (unsigned long long)Jud.Got, Why2);
  Expect ("rc-low-delay-cap-over",
          ((Jud.Code == VPC_RC_JUDGE_CAP) && (Jud.Frame == 30u) && (Jud.Got == 200001u)) ? 1 : 0);

  R[30].TargetBits = 200000u;
  VpcRcJudge (&Cfgs[Ld], R, RC_REF_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why2, sizeof (Why2));
  Why ("every target at or under 200000 bit(s) gives %u (%s)", Jud.Code, Why2);
  Expect ("rc-low-delay-cap-ok", (Jud.Code == VPC_RC_JUDGE_OK) ? 1 : 0);
}

/* 低延迟的加量：第 5 帧实际 210000 位（超过上限 200000），下一帧的帧 QP 必须更高：第 6 帧 QP 30 失败、31 通过；
   超限帧的下一帧是 IDR 时不核。 */
static void
TestRcLowDelayRise (void)
{
  VPC_RC_CONFIG        Cfgs[VPC_RC_CFG_MAX];
  VPC_RC_FRAME_READING R[RC_REF_FRAMES];
  VPC_RC_JUDGE         Jud;
  char                 Why2[256];
  uint32_t             Ld = 0u;
  uint32_t             I;

  (void)VpcRcConfigs (Cfgs, VPC_RC_CFG_MAX);
  for (I = 0u; I < VPC_RC_CFG_MAX; I++) {
    if (strcmp (Cfgs[I].Name, "ldvbr2") == 0) {
      Ld = I;
    }
  }
  RcFill (R, RC_REF_FRAMES, 30u, VPC_RC_QP_MIN, VPC_RC_QP_MAX, 8160u, 100000u, 100000u);
  R[5].Bits = 210000u;
  Why2[0] = '\0';
  VpcRcJudge (&Cfgs[Ld], R, RC_REF_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why2, sizeof (Why2));
  Why ("frame 5 spends 210000 bit(s) and frame 6 has qp %u: %u frame %u (%s)", R[6].Qp, Jud.Code, Jud.Frame, Why2);
  Expect ("rc-low-delay-rise",
          ((Jud.Code == VPC_RC_JUDGE_RISE) && (Jud.Frame == 5u) && (Jud.Got == 30u) && (Jud.Want == 31u)) ? 1 : 0);

  R[6].Qp    = 31u;
  R[6].QpSum = 31u * 8160u;
  VpcRcJudge (&Cfgs[Ld], R, RC_REF_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why2, sizeof (Why2));
  Why ("frame 6 with qp 31 gives %u (%s)", Jud.Code, Why2);
  Expect ("rc-low-delay-rise-ok", (Jud.Code == VPC_RC_JUDGE_OK) ? 1 : 0);

  /* 第 59 帧超限、第 60 帧是 IDR（码率组每 60 帧一个 IDR）且 QP 28 低于第 59 帧的 30：IDR 的 QP 按 I 帧给，
     不核加量，判定通过。 */
  {
    VPC_RC_FRAME_READING R2[RC_REF_FRAMES + 1u];

    RcFill (R2, RC_REF_FRAMES + 1u, 30u, VPC_RC_QP_MIN, VPC_RC_QP_MAX, 8160u, 100000u, 100000u);
    R2[59].Bits       = 210000u;
    R2[60].FrameType  = VPC_PLAN_IDR;
    R2[60].Qp         = 28u;
    R2[60].QpSum      = 28u * 8160u;
    VpcRcJudge (&Cfgs[Ld], R2, RC_REF_FRAMES + 1u, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why2, sizeof (Why2));
    Why ("frame 59 spends 210000 bit(s) and frame 60 is an IDR with qp 28: %u (%s)", Jud.Code, Why2);
    Expect ("rc-low-delay-rise-idr", (Jud.Code == VPC_RC_JUDGE_OK) ? 1 : 0);
  }
}

/* 累计统计：3 帧的帧 QP 等于下限（10）、1 帧等于上限（51）、其余 26，写出 at_qpmin 3 与 at_qpmax 1。 */
static void
TestRcAtLimits (void)
{
  VPC_RC_FRAME_READING R[RC_REF_FRAMES];
  VPC_RC_TOTAL         T;
  uint32_t             I;

  RcFill (R, RC_REF_FRAMES, 26u, VPC_RC_QP_MIN, VPC_RC_QP_MAX, 8160u, 100000u, 100000u);
  for (I = 0u; I < 3u; I++) {
    R[I].Qp    = VPC_RC_QP_MIN;
    R[I].QpSum = VPC_RC_QP_MIN * 8160u;
  }
  R[3].Qp    = VPC_RC_QP_MAX;
  R[3].QpSum = VPC_RC_QP_MAX * 8160u;
  VpcRcTotal (R, RC_REF_FRAMES, &T);
  Why ("%u frame(s) at qp %u and %u at qp %u give at_qpmin %u at_qpmax %u (qp %u..%u)", 3u, VPC_RC_QP_MIN, 1u,
       VPC_RC_QP_MAX, T.AtQpMin, T.AtQpMax, T.QpMin, T.QpMax);
  Expect ("rc-at-limits", ((T.AtQpMin == 3u) && (T.AtQpMax == 1u) && (T.QpMin == VPC_RC_QP_MIN) &&
                           (T.QpMax == VPC_RC_QP_MAX)) ? 1 : 0);
}

/* 累计行：序列 A 在 cbr1 下整行逐字相同（格式见 reference.md 的 -rc 一节）。 */
static void
TestRcTotalLine (void)
{
  static const char *const Want =
    "rc h264 cbr1 total frames 60 bits 1970000 kbps 985.0 target_kbps 1000.0 err -1.5% qp 26..26 at_qpmin 0 "
    "at_qpmax 0";
  VPC_RC_CONFIG        Cfgs[VPC_RC_CFG_MAX];
  VPC_RC_FRAME_READING R[RC_REF_FRAMES];
  VPC_RC_TOTAL         T;
  char                 Line[512];

  (void)VpcRcConfigs (Cfgs, VPC_RC_CFG_MAX);
  RcFill (R, RC_REF_FRAMES, 26u, VPC_RC_QP_MIN, VPC_RC_QP_MAX, 8160u, 30000u, 30000u);
  R[0].TargetBits = 200000u;
  R[0].Bits       = 200000u;
  VpcRcTotal (R, RC_REF_FRAMES, &T);
  VpcRcTotalLine (Line, sizeof (Line), "h264", "cbr1", &Cfgs[0], &T, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN);
  Why ("the total line is \"%s\"", Line);
  Expect ("rc-total-line", (strcmp (Line, Want) == 0) ? 1 : 0);
}

/* kbps 的取整：1999999 位在 60 帧 30 帧/秒下是 999.9995 kbit/s，四舍五入到 1000.0。 */
static void
TestRcKbpsRounding (void)
{
  char Kbps[32];

  VpcRcKbpsText (Kbps, sizeof (Kbps), 1999999u, RC_REF_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN);
  Why ("1999999 bit(s) give %s kbit/s", Kbps);
  Expect ("rc-kbps-rounding", (strcmp (Kbps, "1000.0") == 0) ? 1 : 0);
}

/* ---- 平均 QP 的块数、PSNR 下限、图样 C、码率窗口、两遍比对、帧间检查、-fill 与 H.264 记录 -------------------- */

/*
 * HEVC 平均 QP 的判定按编码尺寸里的 8×8 块：开发板 hevc_176x144（QP 26）与 hevc_1280x720（QP 30）的设定，QP 和
 * 取设定 QP 乘块数（开发板实测的读数正是这样：旧块数下换算为 17.88 与 28.12）。另核旧口径（CTU 数 × 64）下
 * 同一读数判不通过。
 */
static void
TestH265AvgQpBlocks (void)
{
  VPC_H265_GEOMETRY G176;
  VPC_H265_GEOMETRY G720;
  double            A176;
  double            A720;

  VpcH265Geometry (176u, 144u, &G176);
  VpcH265Geometry (1280u, 720u, &G720);
  A176 = VpcAverageQp (26u * 396u, G176.Blocks);
  A720 = VpcAverageQp (30u * 14400u, G720.Blocks);
  Why ("176x144: %u block(s), average %.4f; 1280x720: %u block(s), average %.4f; the CTU-based count gives %.4f",
       G176.Blocks, A176, G720.Blocks, A720, VpcAverageQp (26u * 396u, 576u));
  Expect ("h265-avg-qp-blocks",
          ((G176.Blocks == 396u) && (A176 == 26.0) && (VpcAvgQpOk (A176, 26u) == 1) && (G720.Blocks == 14400u) &&
           (A720 == 30.0) && (VpcAvgQpOk (A720, 30u) == 1) && (VpcAvgQpOk (VpcAverageQp (26u * 396u, 576u), 26u) == 0))
            ? 1
            : 0);
}

/* 码率组的 QP 和（开发板实测 rc_h265_cbr2 第 50 帧：324000，帧 QP 顶在下限 10）：按 32400 块在界内（取到等号），
   少 1 越界。 */
static void
TestRcQpBoard (void)
{
  VPC_H265_GEOMETRY G;

  VpcH265Geometry (VPC_RC_WIDTH, VPC_RC_HEIGHT, &G);
  Why ("1920x1080 has %u block(s); 324000 -> %d, 323999 -> %d", G.Blocks, VpcRcQpOk (324000u, G.Blocks, 10u, 51u),
       VpcRcQpOk (323999u, G.Blocks, 10u, 51u));
  Expect ("rc-qp-board", ((G.Blocks == 32400u) && (VpcRcQpOk (324000u, 32400u, 10u, 51u) == 1) &&
                          (VpcRcQpOk (323999u, 32400u, 10u, 51u) == 0)) ? 1 : 0);
}

/*
 * 图样 B 的 PSNR 下限：QP 26 为 32.67、QP 30 为 28.65（按 10 × log10(255² / (Δ² × 7/36)) − 0.5 算出）；开发板
 * 实测的三个 IDR（HEVC hevc_1280x720 QP 30：y 30.88 u 31.30 v 31.31；H.264 main_352x288 QP 30：y 31.74；
 * high_1280x720 QP 26：y 35.68）都不低于下限。图样 A 的三档不变，图样 C 与图样 A 同档。
 */
static void
TestPsnrFloorB (void)
{
  double F26 = VpcPsnrFloor (VPC_PATTERN_B, 26u);
  double F30 = VpcPsnrFloor (VPC_PATTERN_B, 30u);

  Why ("pattern B floors: qp 26 %.4f, qp 30 %.4f", F26, F30);
  Expect ("psnr-floor-b", ((fabs (F26 - 32.67) <= 0.005) && (fabs (F30 - 28.65) <= 0.005)) ? 1 : 0);

  Why ("board readings against %.2f (qp 30) and %.2f (qp 26)", F30, F26);
  Expect ("psnr-floor-b-board", ((30.88 >= F30) && (31.30 >= F30) && (31.31 >= F30) && (31.74 >= F30) &&
                                 (35.68 >= F26)) ? 1 : 0);

  Why ("pattern A floors %.2f %.2f %.2f, pattern C %.2f", VpcPsnrFloor (VPC_PATTERN_A, 30u),
       VpcPsnrFloor (VPC_PATTERN_A, 40u), VpcPsnrFloor (VPC_PATTERN_A, 51u), VpcPsnrFloor (VPC_PATTERN_C, 30u));
  Expect ("psnr-floor-a", ((VpcPsnrFloor (VPC_PATTERN_A, 30u) == 33.0) && (VpcPsnrFloor (VPC_PATTERN_A, 40u) == 26.0) &&
                           (VpcPsnrFloor (VPC_PATTERN_A, 51u) == 18.0) && (VpcPsnrFloor (VPC_PATTERN_C, 30u) == 33.0))
                            ? 1
                            : 0);
}

/*
 * 图样 C：同一帧同一像素两次生成相同；第 0 帧与第 1 帧同一行的噪声项不同的像素占多数；亮度 = 图样 A + 噪声
 * （限在 0～255），噪声在 −4～+4，色度与图样 A 相同。
 */
static void
TestPatternC (void)
{
  enum { W = 176, H = 144 };
  static uint8_t YA[W * H];
  static uint8_t CA[W * (H / 2)];
  static uint8_t Y0[W * H];
  static uint8_t C0[W * (H / 2)];
  static uint8_t Y1[W * H];
  static uint8_t C1[W * (H / 2)];
  uint32_t       X;
  uint32_t       Y;
  uint32_t       Differ = 0u;
  int            Ok = 1;

  VpcFillFrame (VPC_PATTERN_C, W, H, 7u, Y0, W, C0, W);
  VpcFillFrame (VPC_PATTERN_C, W, H, 7u, Y1, W, C1, W);
  Why ("two fills of frame 7 differ");
  Expect ("pattern-c-deterministic", ((memcmp (Y0, Y1, sizeof (Y0)) == 0) && (memcmp (C0, C1, sizeof (C0)) == 0)) ? 1 : 0);

  for (X = 0u; X < W; X++) {
    if (VpcNoiseC (X, 40u, 0u) != VpcNoiseC (X, 40u, 1u)) {
      Differ++;
    }
  }
  Why ("%u of %u pixel(s) of row 40 have a different noise term in frames 0 and 1", Differ, (unsigned)W);
  Expect ("pattern-c-per-frame", (Differ * 2u > (uint32_t)W) ? 1 : 0);

  VpcFillFrame (VPC_PATTERN_A, W, H, 7u, YA, W, CA, W);
  for (Y = 0u; (Y < H) && (Ok != 0); Y += 13u) {
    for (X = 0u; (X < W) && (Ok != 0); X += 7u) {
      int32_t N    = VpcNoiseC (X, Y, 7u);
      int32_t Want = (int32_t)YA[Y * W + X] + N;

      Want = (Want < 0) ? 0 : ((Want > 255) ? 255 : Want);
      if ((N < -4) || (N > 4) || ((int32_t)Y0[Y * W + X] != Want)) {
        Why ("pixel (%u, %u): pattern A %u, noise %d, pattern C %u", X, Y, YA[Y * W + X], N, Y0[Y * W + X]);
        Ok = 0;
      }
    }
  }
  if ((Ok != 0) && (memcmp (C0, CA, sizeof (CA)) != 0)) {
    Why ("the chroma of pattern C differs from pattern A");
    Ok = 0;
  }
  Expect ("pattern-c-luma-chroma", Ok);
}

/*
 * 码率窗口：帧率 30/1、30000/1001、25/1 的窗口帧数 90、89、75。CBR 判最后 90 帧：270 帧、cbr1（1 Mbit/s），
 * 前 180 帧故意偏离目标很多，最后 90 帧共 2700000 位时误差 −10.0%、通过（取到等号），2699999 位时失败并指向
 * 第 180 帧；窗口一行的整行文本。
 */
static void
TestRcWindow (void)
{
  static const char *const WantLine = "rc h264 cbr1 window frames 180..269 bits 2700000 target 3000000 err -10.0%";
  static VPC_RC_FRAME_READING R[VPC_RC_FRAMES];
  VPC_RC_CONFIG        Cfgs[VPC_RC_CFG_MAX];
  VPC_RC_JUDGE         Jud;
  VPC_RC_WINDOW        Win;
  char                 Why2[256];
  char                 Line[256];
  int                  Ok;

  Why ("window frames %u %u %u", VpcRcWindowFrames (30u, 1u), VpcRcWindowFrames (30000u, 1001u),
       VpcRcWindowFrames (25u, 1u));
  Expect ("rc-window-frames", ((VpcRcWindowFrames (30u, 1u) == 90u) && (VpcRcWindowFrames (30000u, 1001u) == 89u) &&
                               (VpcRcWindowFrames (25u, 1u) == 75u) && (VPC_RC_WINDOW_FRAMES == 90u)) ? 1 : 0);

  (void)VpcRcConfigs (Cfgs, VPC_RC_CFG_MAX);
  RcFill (R, VPC_RC_FRAMES, 30u, VPC_RC_QP_MIN, VPC_RC_QP_MAX, 32400u, 30000u, 30000u);
  {
    uint32_t I;

    for (I = 0u; I < 180u; I++) {
      R[I].Bits = 90000u;   /* 前两个窗口偏离目标两倍：不进判据 */
    }
  }
  Why2[0] = '\0';
  VpcRcJudge (&Cfgs[0], R, VPC_RC_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why2, sizeof (Why2));
  VpcRcLastWindow (R, VPC_RC_FRAMES, VpcRcRefBps (&Cfgs[0]), VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Win);
  VpcRcWindowLine (Line, sizeof (Line), "h264", Cfgs[0].Name, &Win);
  Why ("2700000 bit(s) in the last window give %u (%s), want %llu got %llu; line \"%s\"", Jud.Code, Why2,
       (unsigned long long)Jud.Want, (unsigned long long)Jud.Got, Line);
  Ok = (Jud.Code == VPC_RC_JUDGE_OK) && (Jud.Want == 3000000u) && (Jud.Got == 2700000u) &&
       (strcmp (Line, WantLine) == 0);
  Expect ("rc-cbr-window-ok", Ok);

  R[269].Bits = 29999u;
  Why2[0] = '\0';
  VpcRcJudge (&Cfgs[0], R, VPC_RC_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN, &Jud, Why2, sizeof (Why2));
  Why ("2699999 bit(s) in the last window give %u frame %u (%s)", Jud.Code, Jud.Frame, Why2);
  Expect ("rc-cbr-window-over", ((Jud.Code == VPC_RC_JUDGE_CBR) && (Jud.Frame == 180u) && (Jud.Got == 2699999u) &&
                                 (strstr (Why2, "frames 180..269") != NULL)) ? 1 : 0);

  /* 峰值受限 VBR 判整段：270 帧是峰值的 9 倍 */
  Why ("the peak limit of 270 frames is %llu", (unsigned long long)VpcRcPeakLimit (3000000u, VPC_RC_FRAMES,
                                                                                     VPC_RC_FPS_NUM, VPC_RC_FPS_DEN));
  Expect ("rc-peak-270", (VpcRcPeakLimit (3000000u, VPC_RC_FRAMES, VPC_RC_FPS_NUM, VPC_RC_FPS_DEN) == 27000000u) ? 1
                                                                                                                  : 0);
}

/*
 * 两遍比对：开发板 hevc_176x144 两遍的前两帧（第 0 帧 221 与 221 字节，第 1 帧 112 与 99 字节）。两份码流的第 0 帧
 * 相同，第 1 帧的第 0 字节相同、第 1 字节起不同：失败行写出帧 1、112 与 99、偏移 1。两遍相同时没有不同之处。
 */
static void
TestPassDiff (void)
{
  static const uint32_t FirstFrames[2]  = { 221u, 112u };
  static const uint32_t SecondFrames[2] = { 221u, 99u };
  static uint8_t        First[333];
  static uint8_t        Second[320];
  VPC_PASS_DIFF         D;
  char                  Text[512];
  uint32_t              I;
  int                   Rc;

  for (I = 0u; I < 333u; I++) {
    First[I] = (uint8_t)(I * 7u);
  }
  memcpy (Second, First, 320u);
  Second[221u + 1u] ^= 0x5Au;
  Rc = VpcPassDiff (First, 333u, FirstFrames, Second, 320u, SecondFrames, 2u, &D);
  VpcPassDiffText (Text, sizeof (Text), 320u, 333u, &D);
  Why ("rc %d frame %u bytes %u/%u offset %u: \"%s\"", Rc, D.Frame, D.BytesA, D.BytesB, D.Offset, Text);
  Expect ("pass-diff-board", ((Rc == 1) && (D.Frame == 1u) && (D.BytesA == 112u) && (D.BytesB == 99u) &&
                              (D.Offset == 1u) &&
                              (strstr (Text, "frame 1 (112 byte(s) in the first pass, 99 in the second) at byte 1") !=
                               NULL) &&
                              (strstr (Text, "the second pass gives 320 byte(s), the first 333") != NULL)) ? 1 : 0);

  Rc = VpcPassDiff (First, 333u, FirstFrames, First, 333u, FirstFrames, 2u, &D);
  Why ("two equal passes give rc %d frame 0x%X", Rc, D.Frame);
  Expect ("pass-diff-same", ((Rc == 0) && (D.Frame == VPC_DIFF_NONE)) ? 1 : 0);
}

/*
 * 帧间检查：开发板实测 H.264 high_1280x720（IDR 817531、P 7245）通过；HEVC hevc_1280x720（IDR 672251、P 294735）
 * 失败，失败行写出帧 1 与两者字节数；IDR 1000、P 100 取到等号通过，P 101 失败。
 */
static void
TestInter (void)
{
  VPC_PLAN_FRAME Plan[2] = { { VPC_PLAN_IDR, 26u, 1280u, 720u }, { VPC_PLAN_P, 26u, 1280u, 720u } };
  uint32_t       Bytes[2];
  uint32_t       Frame = 0u;
  uint32_t       PBytes = 0u;
  uint32_t       IdrBytes = 0u;
  char           Text[384];
  int            Ok;

  Bytes[0] = 817531u;
  Bytes[1] = 7245u;
  Why ("H.264 high_1280x720: frame %u", Frame);
  Expect ("inter-h264-board", VpcInterOk (Plan, Bytes, 2u, &Frame, &PBytes, &IdrBytes));

  Bytes[0] = 672251u;
  Bytes[1] = 294735u;
  Ok = (VpcInterOk (Plan, Bytes, 2u, &Frame, &PBytes, &IdrBytes) == 0);
  VpcInterText (Text, sizeof (Text), Frame, PBytes, IdrBytes);
  Why ("HEVC hevc_1280x720: \"%s\"", Text);
  Expect ("inter-h265-board", (Ok && (Frame == 1u) && (PBytes == 294735u) && (IdrBytes == 672251u) &&
                               (strstr (Text, "frame 1: the P frame has 294735 byte(s), the IDR 672251 (43.8%") !=
                                NULL)) ? 1 : 0);

  Bytes[0] = 1000u;
  Bytes[1] = 100u;
  Ok = VpcInterOk (Plan, Bytes, 2u, &Frame, &PBytes, &IdrBytes);
  Bytes[1] = 101u;
  Ok = Ok && (VpcInterOk (Plan, Bytes, 2u, &Frame, &PBytes, &IdrBytes) == 0);
  Why ("IDR 1000 with P 100 and 101");
  Expect ("inter-boundary", Ok);
}

/* -fill 的取值：00 与 ff 是一个字节；1ff（三位）与 zz（不是十六进制）不成立，空串也不成立。 */
static void
TestFillParse (void)
{
  uint8_t B0 = 0x55u;
  uint8_t B1 = 0x55u;
  uint8_t B2 = 0x55u;
  int     Ok;

  Ok = (VpcFillParse ("00", &B0) == 1) && (B0 == 0x00u) && (VpcFillParse ("ff", &B1) == 1) && (B1 == 0xFFu) &&
       (VpcFillParse ("1ff", &B2) == 0) && (VpcFillParse ("zz", &B2) == 0) && (VpcFillParse ("", &B2) == 0) &&
       (B2 == 0x55u);
  Why ("00 -> 0x%02X, ff -> 0x%02X, the rejected values left 0x%02X", B0, B1, B2);
  Expect ("fill-parse", Ok);
}

/*
 * H.264 的记录行：开发板实测 main_352x288 第 0 帧（板上没有 MF 的 H.264 解码器）按"没有板上解码结果"的写法写出，
 * 与 HEVC 的记录同一格式；读回得到帧号 0、352×288、IDR、QP 30、76759 字节、没有板上解码结果。开发板实测的写法
 * （md5 之后为空）同样读回为没有板上解码结果，不报"不是第 0 帧的记录"。
 */
static void
TestRecordH264NoDecode (void)
{
  static const char *const Want =
    "frame 0 352x288 IDR qp 30 bytes 76759 avg_qp 30.00 psnr_y 0.00 psnr_u 0.00 psnr_v 0.00 md5 "
    "00000000000000000000000000000000\n";
  static const char *const Legacy =
    "frame 0 352x288 IDR qp 30 bytes 76759 avg_qp 30.00 psnr_y 0.00 psnr_u 0.00 psnr_v 0.00 md5 \r\n";
  VPC_PLAN_FRAME F = { VPC_PLAN_IDR, 30u, 352u, 288u };
  VPC_PLAN_FRAME G;
  VPC_READING    R;
  VPC_READING    S;
  char           Line[256];
  size_t         Len;
  int            Ok;

  memset (&R, 0, sizeof (R));
  R.Bytes = 76759u;
  R.AvgQp = 30.0;
  VpcRecordNoDecode (&R);
  Len = VpcRecordFormat (Line, sizeof (Line), 0u, &F, &R);
  Ok = (Len != 0u) && (strcmp (Line, Want) == 0) && (VpcRecordParse (Line, 0u, &G, &S) == 1) && (G.Width == 352u) &&
       (G.Height == 288u) && (G.FrameType == VPC_PLAN_IDR) && (G.Qp == 30u) && (S.Bytes == 76759u) &&
       (VpcRecordDecoded (&S) == 0);
  Why ("the record is \"%s\"", Line);
  Expect ("record-h264-no-decode", Ok);

  Ok = (VpcRecordParse (Legacy, 0u, &G, &S) == 1) && (G.Width == 352u) && (G.Height == 288u) &&
       (G.FrameType == VPC_PLAN_IDR) && (G.Qp == 30u) && (S.Bytes == 76759u) && (VpcRecordDecoded (&S) == 0) &&
       (strlen (S.Md5) == 32u);
  Why ("the board's old line reads back as %d, md5 \"%s\"", VpcRecordParse (Legacy, 0u, &G, &S), S.Md5);
  Expect ("record-h264-legacy", Ok);

  memcpy (S.Md5, "0803637971ba476b003d809ab788884f", 33u);
  Why ("a record with a real md5 was read as one without a decode on the board");
  Expect ("record-decoded", VpcRecordDecoded (&S) == 1);
}

/*
 * 两核组的计划：两个编码上下文按轮交替提交，段表的 high_1280x720 与 high_1920x1080 各 10 帧。次序 AB 时 A 的 10 帧
 * 全在编码核 0、B 的全在编码核 1，两个核各启动 10 次、10 轮都有两个上下文；次序 BA 时反过来。期望值取自参考脚本
 * mcore_probe_ref.py 第 2 节的 venc 两行。
 */
static void
TestMcPlan (void)
{
  VPC_PLAN_SEGMENT Segs[VPC_SEG_MAX];
  VPC_MC_PLAN      Plan;
  uint32_t         Count = VpcSegmentPlan (Segs, VPC_SEG_MAX);
  uint32_t         I;
  int              Ok;

  memset (&Plan, 0, sizeof (Plan));
  Ok = (Count == VPC_SEG_MAX) ? 1 : 0;
  Ok = (Ok != 0) && (VpcMcPlan (&Plan, Segs[2].FrameCount, Segs[3].FrameCount, 0) == 1) && (Plan.Rounds == 10u) &&
       (Plan.Starts[0] == 10u) && (Plan.Starts[1] == 10u) && (Plan.Pairs == 10u);
  for (I = 0u; (Ok != 0) && (I < 10u); I++) {
    Ok = ((Plan.Engine[0][I] == 0u) && (Plan.Engine[1][I] == 1u)) ? 1 : 0;
  }
  Why ("order AB, %u frames each: start0 %u start1 %u, paired rounds %u, A on core %u and B on core %u at round 0",
       Segs[2].FrameCount, Plan.Starts[0], Plan.Starts[1], Plan.Pairs, Plan.Engine[0][0], Plan.Engine[1][0]);
  Expect ("mcore-plan-ab", Ok);

  Ok = (VpcMcPlan (&Plan, Segs[2].FrameCount, Segs[3].FrameCount, 1) == 1) && (Plan.Starts[0] == 10u) &&
       (Plan.Starts[1] == 10u) && (Plan.Pairs == 10u);
  for (I = 0u; (Ok != 0) && (I < 10u); I++) {
    Ok = ((Plan.Engine[0][I] == 1u) && (Plan.Engine[1][I] == 0u)) ? 1 : 0;
  }
  Why ("order BA: start0 %u start1 %u, A on core %u and B on core %u at round 0", Plan.Starts[0], Plan.Starts[1],
       Plan.Engine[0][0], Plan.Engine[1][0]);
  Expect ("mcore-plan-ba", Ok);
}

/*
 * 序列状态的推进：与编码库 venc_h264_finish 同一规则——换一份重建帧；IDR 帧之后 frame_num 1、POC 低位 2、
 * idr_pic_id 在 0 与 1 之间交替、序列里有可参考的帧；P 帧之后 frame_num 加一、POC 低位加二，各按参数集的上限取模。
 * 上限 16 与 32 是设想值。前四例是个位数的起点（含两个上限都回绕、第二个 IDR 换回 idr_pic_id 0）；第五例是一段
 * 10 帧（第 0 帧 IDR、其余 P）从全 0 起逐帧推进，核第 9 帧前后的两项。期望值取自参考脚本 seq_ref.py。
 */
static void
TestMcSeq (void)
{
  static const uint32_t From[4][5] = {
    { 0u, 0u, 0u, 0u, 0u },
    { 1u, 2u, 1u, 1u, 1u },
    { 15u, 30u, 1u, 0u, 1u },
    { 5u, 10u, 1u, 1u, 1u }
  };
  static const uint32_t Want[4][5] = {
    { 1u, 2u, 1u, 1u, 1u },
    { 2u, 4u, 1u, 0u, 1u },
    { 0u, 0u, 1u, 1u, 1u },
    { 1u, 2u, 0u, 0u, 1u }
  };
  static const char *const Items[4] = { "mcore-seq-idr", "mcore-seq-p", "mcore-seq-wrap", "mcore-seq-idr-second" };
  VPC_MC_SEQ S;
  VPC_MC_SEQ G;
  uint32_t   I;
  uint32_t   K;
  int        Ok;

  for (I = 0u; I < 4u; I++) {
    memcpy (&S, From[I], sizeof (S));
    memset (&G, 0xFF, sizeof (G));
    VpcMcSeqNext (&S, ((I == 0u) || (I == 3u)) ? 1u : 0u, 16u, 32u, &G);
    Ok = (G.FrameNum == Want[I][0]) && (G.PocLsb == Want[I][1]) && (G.IdrPicId == Want[I][2]) &&
         (G.RecnIndex == Want[I][3]) && (G.HaveIdr == Want[I][4]);
    Why ("%s: (%u,%u,%u,%u,%u) -> (%u,%u,%u,%u,%u), expected (%u,%u,%u,%u,%u)", Items[I], From[I][0], From[I][1],
         From[I][2], From[I][3], From[I][4], G.FrameNum, G.PocLsb, G.IdrPicId, G.RecnIndex, G.HaveIdr, Want[I][0],
         Want[I][1], Want[I][2], Want[I][3], Want[I][4]);
    Expect (Items[I], Ok);
  }

  memset (&S, 0, sizeof (S));
  for (K = 0u; K < 9u; K++) {
    VpcMcSeqNext (&S, (K == 0u) ? 1u : 0u, 16u, 32u, &S);
  }
  Ok = (S.FrameNum == 9u) && (S.PocLsb == 18u) && (S.IdrPicId == 1u) && (S.RecnIndex == 1u) && (S.HaveIdr == 1u);
  VpcMcSeqNext (&S, 0u, 16u, 32u, &S);
  Ok = (Ok != 0) && (S.FrameNum == 10u) && (S.PocLsb == 20u) && (S.IdrPicId == 1u) && (S.RecnIndex == 0u) &&
       (S.HaveIdr == 1u);
  Why ("10 frames from zero: before frame 9 (9,18,1,1,1) and after it (10,20,1,0,1), read (%u,%u,%u,%u,%u)",
       S.FrameNum, S.PocLsb, S.IdrPicId, S.RecnIndex, S.HaveIdr);
  Expect ("mcore-seq-run", Ok);
}

/*
 * VIDEO_STATE 的布局：探针读的十六个字段的偏移与文档给出的一致，这些字段都在第 6 版的 392 字节之内，偏移不随版本变；
 * 结构的总长跟随共享头的当前版本（第 10 版 1400 字节）。偏移只在这里核对，程序按字段名取值。
 */
static void
TestMcLayout (void)
{
  int Ok;

  Ok = ((sizeof (rkgpu_video_state) == RKGPU_VIDEO_STATE_SIZE_V10) &&
        (offsetof (rkgpu_video_state, EncStart) == 112u) &&
        (offsetof (rkgpu_video_state, EncFail) == 120u) && (offsetof (rkgpu_video_state, EncTimeout) == 124u) &&
        (offsetof (rkgpu_video_state, EncReset) == 128u) && (offsetof (rkgpu_video_state, EncFault) == 136u) &&
        (offsetof (rkgpu_video_state, EncNode) == 160u) && (offsetof (rkgpu_video_state, Ve1Start) == 320u) &&
        (offsetof (rkgpu_video_state, Ve1Fail) == 328u) && (offsetof (rkgpu_video_state, Ve1Timeout) == 332u) &&
        (offsetof (rkgpu_video_state, Ve1Reset) == 336u) && (offsetof (rkgpu_video_state, Ve1Fault) == 344u) &&
        (offsetof (rkgpu_video_state, Ve1Node) == 352u) &&
        (offsetof (rkgpu_video_state, EncMcNodeInflightMax) == 376u) &&
        (offsetof (rkgpu_video_state, EncMcPairStart) == 380u) &&
        (offsetof (rkgpu_video_state, EncMcOrderHeld) == 384u) &&
        (offsetof (rkgpu_video_state, EncMcOrderHeldMax) == 388u)) ? 1 : 0;
  Why ("size %u, EncStart at %u, Ve1Start at %u, EncMcPairStart at %u, EncMcOrderHeldMax at %u",
       (unsigned)sizeof (rkgpu_video_state), (unsigned)offsetof (rkgpu_video_state, EncStart),
       (unsigned)offsetof (rkgpu_video_state, Ve1Start), (unsigned)offsetof (rkgpu_video_state, EncMcPairStart),
       (unsigned)offsetof (rkgpu_video_state, EncMcOrderHeldMax));
  Expect ("mcore-layout", Ok);
}

/*
 * 前置判定：开发板实测的第 4 版读数是 Size 168、Version 4、EncNode 0（读到版本 4 时驱动打印的
 * "video_jobs_inflight ... enc no node" 一行），整组 SKIP、原因写版本。参考脚本第 3 节的 Ve1Node 0 与
 * "Ve1Node 3 = EncNode 3" 两行，另加版本 5 一行：前两行 SKIP 与 RUN，SKIP 的原因写 VideoEnc1 不是 1 或编码核 1
 * 没有起来；版本 5 的 264 字节同样 SKIP。
 */
static void
TestMcPrecheck (void)
{
  char Why2[256];
  char WhyE1[256];
  int  Ok;

  /* 开发板实测：第 4 版读数 */
  memset (Why2, 0, sizeof (Why2));
  Ok = (VpcMcPrecheck (168u, 4u, 0u, 0u, Why2, sizeof (Why2)) == VPC_MC_SKIP) && (strstr (Why2, "version 4") != NULL);
  Why ("the board's version 4 reading (168 bytes, EncNode 0) gives \"%s\"", Why2);
  Expect ("mcore-precheck-board", Ok);

  memset (Why2, 0, sizeof (Why2));
  Ok = (VpcMcPrecheck (264u, 5u, 3u, 0u, Why2, sizeof (Why2)) == VPC_MC_SKIP) && (strstr (Why2, "version 5") != NULL);
  memset (Why2, 0, sizeof (Why2));
  Ok = (Ok != 0) && (VpcMcPrecheck (392u, 6u, 3u, 0u, Why2, sizeof (Why2)) == VPC_MC_SKIP) &&
       (strstr (Why2, "Ve1Node is 0") != NULL) && (strstr (Why2, "VideoEnc1") != NULL);
  memcpy (WhyE1, Why2, sizeof (WhyE1));
  memset (Why2, 0, sizeof (Why2));
  Ok = (Ok != 0) && (VpcMcPrecheck (392u, 6u, 3u, 3u, Why2, sizeof (Why2)) == VPC_MC_RUN) && (Why2[0] == '\0');
  Why ("version 5 SKIPs, Ve1Node 0 gives \"%s\", Ve1Node 3 = EncNode 3 runs", WhyE1);
  Expect ("mcore-precheck", Ok);
}

/*
 * 按次运行的判定：参考脚本第 4b 节四行（正常、全在编码核 0、编码核 1 报错、编码核 0 复位）。每次运行提交
 * 20 个作业。另加一条计数回绕：EncStart 运行前 0xFFFFFFFB、运行后 5，增量 10（按 32 位无符号相减）。
 */
static void
TestMcVerdict (void)
{
  VPC_MC_DELTA   D;
  VPC_MC_VERDICT V;
  int            Ok;

  memset (&D, 0, sizeof (D));
  D.EncStart        = 10u;
  D.Ve1Start        = 10u;
  D.EncMcPairStart  = 9u;
  VpcMcVerdict (&D, 20u, &V);
  Ok = (V.Pass[VPC_MC_ITEM_ERRORS] != 0u) && (V.Pass[VPC_MC_ITEM_DISPATCH] != 0u) && (V.Pass[VPC_MC_ITEM_PAIR] != 0u);
  Why ("good: errors %u dispatch %u pair %u", V.Pass[0], V.Pass[1], V.Pass[2]);
  Expect ("mcore-verdict-good", Ok);

  D.EncStart       = 20u;
  D.Ve1Start       = 0u;
  D.EncMcPairStart = 0u;
  VpcMcVerdict (&D, 20u, &V);
  Ok = (V.Pass[VPC_MC_ITEM_ERRORS] != 0u) && (V.Pass[VPC_MC_ITEM_DISPATCH] == 0u) &&
       (V.Pass[VPC_MC_ITEM_PAIR] == 0u) && (strcmp (V.Why[VPC_MC_ITEM_DISPATCH],
                                                    "one engine started no job: EncStart +20, Ve1Start +0") == 0) &&
       (strcmp (V.Why[VPC_MC_ITEM_PAIR], "EncMcPairStart +0 (EncStart +20, Ve1Start +0)") == 0);
  Why ("all on core 0: \"%s\"; \"%s\"", V.Why[1], V.Why[2]);
  Expect ("mcore-verdict-core0", Ok);

  memset (&D, 0, sizeof (D));
  D.EncStart       = 10u;
  D.Ve1Start       = 10u;
  D.EncMcPairStart = 9u;
  D.Ve1Fault       = 1u;
  D.Ve1Reset       = 1u;
  VpcMcVerdict (&D, 20u, &V);
  Ok = (V.Pass[VPC_MC_ITEM_ERRORS] == 0u) && (strcmp (V.Why[VPC_MC_ITEM_ERRORS], "Ve1Fault +1, Ve1Reset +1") == 0);
  D.Ve1Fault = 0u;
  D.Ve1Reset = 0u;
  D.EncReset = 1u;
  VpcMcVerdict (&D, 20u, &V);
  Ok = (Ok != 0) && (V.Pass[VPC_MC_ITEM_ERRORS] == 0u) && (strcmp (V.Why[VPC_MC_ITEM_ERRORS], "EncReset +1") == 0);
  Why ("core 1 fault: \"%s\"; core 0 reset: \"%s\"", "Ve1Fault +1, Ve1Reset +1", V.Why[0]);
  Expect ("mcore-verdict-errors", Ok);

  memset (&D, 0, sizeof (D));
  D.EncStart = VpcMcDelta (5u, 0xFFFFFFFBu);
  D.Ve1Start = 10u;
  D.EncMcPairStart = 9u;
  VpcMcVerdict (&D, 20u, &V);
  Ok = (D.EncStart == 10u) && (V.Pass[VPC_MC_ITEM_DISPATCH] != 0u);
  Why ("wrap: EncStart 0xFFFFFFFB -> 5 gives +%u, dispatch %u", D.EncStart, V.Pass[1]);
  Expect ("mcore-verdict-wrap", Ok);
}

/*
 * dispatch 的三条判定。前两条开发板实测（-mcore 的两次运行）：运行 1 读得 EncStart +16、Ve1Start +4、
 * 提交 20（合 20、两个核都启动过）；运行 2 读得 EncStart +13、Ve1Start +7、提交 20。成对增量没有单次运行
 * 的读数可取（改前的两核组不逐次写出 EncMcPairStart，开发板上 gpudiag state 的 pair_start 12 是两次运行
 * 的合计）：运行 1 按合计 12，运行 2 按该次运行的 pair 项 PASS 即成对增量不小于 1 取 1。
 */
static void
TestMcDispatch (void)
{
  VPC_MC_DELTA   D;
  VPC_MC_VERDICT V;
  int            Ok;

  /* 1：开发板实测，运行 1（EncStart +16、Ve1Start +4、提交 20、成对 +12） */
  memset (&D, 0, sizeof (D));
  D.EncStart       = 16u;
  D.Ve1Start       = 4u;
  D.EncMcPairStart = 12u;
  VpcMcVerdict (&D, 20u, &V);
  Ok = (V.Pass[VPC_MC_ITEM_ERRORS] != 0u) && (V.Pass[VPC_MC_ITEM_DISPATCH] != 0u) &&
       (V.Pass[VPC_MC_ITEM_PAIR] != 0u);
  Why ("board run 1: EncStart +16, Ve1Start +4 of 20, pair +12: dispatch %u", V.Pass[VPC_MC_ITEM_DISPATCH]);
  Expect ("mc-dispatch-board-1", Ok);

  /* 2：开发板实测，运行 2（EncStart +13、Ve1Start +7、提交 20、成对 +1：该次运行的 pair 项 PASS） */
  memset (&D, 0, sizeof (D));
  D.EncStart       = 13u;
  D.Ve1Start       = 7u;
  D.EncMcPairStart = 1u;
  VpcMcVerdict (&D, 20u, &V);
  Ok = (V.Pass[VPC_MC_ITEM_ERRORS] != 0u) && (V.Pass[VPC_MC_ITEM_DISPATCH] != 0u) &&
       (V.Pass[VPC_MC_ITEM_PAIR] != 0u);
  Why ("board run 2: EncStart +13, Ve1Start +7 of 20, pair +1: dispatch %u", V.Pass[VPC_MC_ITEM_DISPATCH]);
  Expect ("mc-dispatch-board-2", Ok);

  /* 3：第一条不成立——两个核合 19，提交了 20 */
  memset (&D, 0, sizeof (D));
  D.EncStart       = 12u;
  D.Ve1Start       = 7u;
  D.EncMcPairStart = 5u;
  VpcMcVerdict (&D, 20u, &V);
  Ok = (V.Pass[VPC_MC_ITEM_DISPATCH] == 0u) && (strstr (V.Why[VPC_MC_ITEM_DISPATCH], "sum 19") != NULL) &&
       (strstr (V.Why[VPC_MC_ITEM_DISPATCH], "20 job(s)") != NULL) &&
       (strstr (V.Why[VPC_MC_ITEM_DISPATCH], "EncStart +12") != NULL) &&
       (strstr (V.Why[VPC_MC_ITEM_DISPATCH], "Ve1Start +7") != NULL);
  Why ("sum 19 of 20: \"%s\"", V.Why[VPC_MC_ITEM_DISPATCH]);
  Expect ("mc-dispatch-sum", Ok);

  /* 4：第二条不成立——编码核 1 一个作业都没有启动 */
  memset (&D, 0, sizeof (D));
  D.EncStart       = 20u;
  D.Ve1Start       = 0u;
  D.EncMcPairStart = 0u;
  VpcMcVerdict (&D, 20u, &V);
  Ok = (V.Pass[VPC_MC_ITEM_DISPATCH] == 0u) &&
       (strcmp (V.Why[VPC_MC_ITEM_DISPATCH], "one engine started no job: EncStart +20, Ve1Start +0") == 0);
  Why ("all 20 on core 0: \"%s\"", V.Why[VPC_MC_ITEM_DISPATCH]);
  Expect ("mc-dispatch-one-engine", Ok);

  /* 5：第三条不成立——两个核各启动了 10 次但成对启动一次也没有 */
  memset (&D, 0, sizeof (D));
  D.EncStart       = 10u;
  D.Ve1Start       = 10u;
  D.EncMcPairStart = 0u;
  VpcMcVerdict (&D, 20u, &V);
  Ok = (V.Pass[VPC_MC_ITEM_DISPATCH] == 0u) &&
       (strcmp (V.Why[VPC_MC_ITEM_DISPATCH], "no job started while the other engine was busy: EncStart +10, "
                "Ve1Start +10, EncMcPairStart +0") == 0) && (V.Pass[VPC_MC_ITEM_PAIR] == 0u);
  Why ("no paired start: \"%s\"", V.Why[VPC_MC_ITEM_DISPATCH]);
  Expect ("mc-dispatch-no-pair", Ok);
}

/*
 * 坏帧落核的判定：两个编码核的页错误计数里恰有一个增加时，那个核就是坏帧实际落在的核，与预期的核对。第一例是
 * 开发板实测的情形（核 0 的页错误 +1、核 1 为 0，坏帧本该落核 1），判落错并给出核 0；第二例两个计数反过来，
 * 判落对；第三例两个核都报了页错误（一次故障运行不该有两个核的页错误），判不出落核。
 */
static void
TestMcfLanding (void)
{
  uint32_t Landed;
  int      Ok;

  Landed = 0u;
  Ok = (VpcMcfLanding (1u, 0u, 1u, &Landed) == VPC_MCF_LAND_WRONG) && (Landed == 0u);
  Why ("core 0 fault +1, wanted core 1: the landing is %s on core %u",
       (Ok != 0) ? "wrong" : "not judged wrong", Landed);
  Expect ("mcf-landing-wrong-core", Ok);

  Landed = 0u;
  Ok = (VpcMcfLanding (0u, 1u, 1u, &Landed) == VPC_MCF_LAND_OK) && (Landed == 1u);
  Why ("core 1 fault +1, wanted core 1: the landing is %s on core %u",
       (Ok != 0) ? "right" : "not judged right", Landed);
  Expect ("mcf-landing-right-core", Ok);

  Landed = 0u;
  Ok = (VpcMcfLanding (1u, 1u, 1u, &Landed) == VPC_MCF_LAND_UNDEF);
  Why ("both cores report a page fault: the landing is %s", (Ok != 0) ? "not judged" : "judged");
  Expect ("mcf-landing-undecided", Ok);
}

/*
 * 码流比对：两段相同的码流比对通过；第 37 字节不同时写出偏移 37 与两边的字节；一段多 1 字节时按较短的一段比完
 * 之后报长度（偏移 64、两段 64 与 65 字节）。
 */
static void
TestMcStream (void)
{
  static uint8_t Ref[64];
  static uint8_t Got[65];
  VPC_MC_DIFF    D;
  char           Text[256];
  uint32_t       I;
  int            Ok;

  for (I = 0u; I < 64u; I++) {
    Ref[I] = (uint8_t)(I * 3u + 1u);
    Got[I] = Ref[I];
  }
  Ok = VpcMcStreamDiff (Ref, 64u, Got, 64u, &D);
  Why ("two equal streams give %d", Ok);
  Expect ("mcore-stream-same", (Ok == 1) ? 1 : 0);

  Got[37] = (uint8_t)(Ref[37] ^ 0xFFu);
  Ok = (VpcMcStreamDiff (Ref, 64u, Got, 64u, &D) == 0) && (D.Offset == 37u) && (D.Ref == Ref[37]) &&
       (D.Got == Got[37]) && (D.LengthDiff == 0);
  VpcMcStreamText (Text, sizeof (Text), "high_1280x720", &D);
  Why ("byte 37 differs: \"%s\"", Text);
  Expect ("mcore-stream-byte", Ok);

  Got[37] = Ref[37];
  Got[64] = 0xA5u;
  Ok = (VpcMcStreamDiff (Ref, 64u, Got, 65u, &D) == 0) && (D.Offset == 64u) && (D.LengthDiff == 1) &&
       (D.RefBytes == 64u) && (D.GotBytes == 65u);
  VpcMcStreamText (Text, sizeof (Text), "high_1280x720", &D);
  Why ("one byte more: \"%s\"", Text);
  Expect ("mcore-stream-length", Ok);
}

/*
 * 故障组的基线输入：坏帧的五个事实都成立，另一个上下文 30 帧、0 失败、0 遍不同、没有被置为出错，日志段里另一个核
 * 0 行，落在复位期间 4 帧、复位 123144 µs（开发板实测的两行之差）、最短一帧 9000 µs（设想值）。两个核的 Fault、
 * Reset、Fail、Timeout 在运行前的读数都是 0，坏的那一个核在运行后各加 1。各用例只改它要核的那几项。
 */
static void
McfBase (VPC_MCF_IN *In, uint32_t Core)
{
  memset (In, 0, sizeof (*In));
  In->Core             = Core;
  In->BadSubmitted     = 1u;
  In->SubmitText       = "0x00000000";
  In->BadFenceOk       = 1u;
  In->BadFinishOk      = 1u;
  In->BadVerdict       = 2u;
  In->BadFaultLine     = 1u;
  In->BadResetDoneLine = 1u;
  In->OtherFrames      = 30u;
  In->OverlapFrames    = 4u;
  In->ResetStartLine   = 1u;
  In->ResetDoneLine    = 1u;
  In->ResetUs          = 123144u;
  In->OtherMinUs       = 9000u;
  In->AfterFault[Core] = 1u;
  In->AfterReset[Core] = 1u;
}

/*
 * 故障组的判定：行首时刻的解析与四项判定。
 *
 * 时刻：开发板实测的两次复位（`[ 5119.071232]` 到 `[ 5119.194376]` 是 123144 µs，`[ 5121.887085]` 到
 * `[ 5122.001374]` 是 114289 µs）；三种格式不成立的行（秒里有字母、没有方括号、微秒不足六位）回 0。
 *
 * 四项：基线是核 0 的坏帧五个事实都成立、另一个上下文 30 帧 0 失败 0 遍不同、前后各一次页错误与一次复位、另一个核
 * 0 行、落在复位期间 4 帧、复位 123144 µs、最短一帧 9000 µs（设想值）。各例只改它要核的那几项：开发板实测的整个
 * 故障一步（`fault` 0 → 1、`reset` 0 → 2、`fail` 0 → 3）下 `isolation` 失败、原因写 `core 0 reset delta 2, want 1`；
 * 核 1 的四项、故障落错核时的第一处原因、另一个核的复位行、计数回绕、坏帧判为完成、某一遍与参照不同、另一个上下文
 * 被置为出错、没有帧落在复位期间、复位比一帧还短、复位两行没凑齐。
 */
static void
TestMcFault (void)
{
  VPC_MCF_IN      In;
  VPC_MCF_VERDICT V;
  char            Text[256];
  uint64_t        T0 = 0u;
  uint64_t        T1 = 0u;
  int             Ok;

  /* 1、2：开发板实测的两次复位 */
  Ok = (VpcMcStampUs ("[ 5119.071232] I video: venc reset start (running 1): soft reset, the cru reset if the safe "
                      "clear does not complete", &T0) == 1) &&
       (VpcMcStampUs ("[ 5119.194376] I video: venc reset done: hwid 0x50603312, status 0x00000000", &T1) == 1) &&
       (T0 == 5119071232ull) && (T1 == 5119194376ull) && ((T1 - T0) == 123144u);
  Why ("the first reset reads %llu and %llu us, the difference %llu", (unsigned long long)T0, (unsigned long long)T1,
       (unsigned long long)(T1 - T0));
  Expect ("mcf-stamp-first", Ok);

  Ok = (VpcMcStampUs ("[ 5121.887085] I video: venc reset start (running 1): soft reset", &T0) == 1) &&
       (VpcMcStampUs ("[ 5122.001374] I video: venc reset done: status 0x00000000", &T1) == 1) &&
       ((T1 - T0) == 114289u);
  Why ("the second reset reads %llu and %llu us, the difference %llu", (unsigned long long)T0, (unsigned long long)T1,
       (unsigned long long)(T1 - T0));
  Expect ("mcf-stamp-second", Ok);

  /* 3：三种不成立的行 */
  Ok = (VpcMcStampUs ("[ 51x9.071232] I video: venc reset start (running 1)", &T0) == 0) &&
       (VpcMcStampUs ("video: venc reset start (running 1)", &T0) == 0) &&
       (VpcMcStampUs ("[ 5119.07123] I video: venc reset done:", &T0) == 0) && (T0 == 0u);
  Why ("a letter in the seconds, no bracket and five digits of microseconds all give 0");
  Expect ("mcf-stamp-bad", Ok);

  /* 4：核 0，四项都通过 */
  McfBase (&In, 0u);
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_PASS) && (V.Result[VPC_MCF_ITEM_OTHER] == VPC_MCF_PASS) &&
       (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_PASS) && (V.Result[VPC_MCF_ITEM_OVERLAP] == VPC_MCF_PASS);
  Why ("core 0: bad %u other %u isolation %u overlap %u, \"%s\"", V.Result[0], V.Result[1], V.Result[2], V.Result[3],
       V.Why[2]);
  Expect ("mcf-verdict-core0", Ok);

  /* 5：开发板实测的整个故障一步：fail 0 → 3、reset 0 → 2 */
  McfBase (&In, 0u);
  In.AfterFail[0]  = 3u;
  In.AfterReset[0] = 2u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_FAIL) &&
       (strcmp (V.Why[VPC_MCF_ITEM_ISOLATION], "core 0 reset delta 2, want 1") == 0) &&
       (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_PASS) && (V.Result[VPC_MCF_ITEM_OTHER] == VPC_MCF_PASS) &&
       (V.Result[VPC_MCF_ITEM_OVERLAP] == VPC_MCF_PASS);
  Why ("the board's whole fault step gives isolation \"%s\"", V.Why[2]);
  Expect ("mcf-verdict-reset-twice", Ok);

  /* 6：核 1，四项都通过 */
  McfBase (&In, 1u);
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_PASS) && (V.Result[VPC_MCF_ITEM_OTHER] == VPC_MCF_PASS) &&
       (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_PASS) && (V.Result[VPC_MCF_ITEM_OVERLAP] == VPC_MCF_PASS);
  Why ("core 1: bad %u other %u isolation %u overlap %u, \"%s\"", V.Result[0], V.Result[1], V.Result[2], V.Result[3],
       V.Why[2]);
  Expect ("mcf-verdict-core1", Ok);

  /* 7：核 1，但故障落在核 0 */
  McfBase (&In, 1u);
  In.AfterFault[1] = 0u;
  In.AfterReset[1] = 0u;
  In.AfterFault[0] = 1u;
  In.AfterReset[0] = 1u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_FAIL) &&
       (strcmp (V.Why[VPC_MCF_ITEM_ISOLATION], "core 1 fault delta 0, want 1") == 0);
  Why ("the fault landed on core 0: \"%s\"", V.Why[2]);
  Expect ("mcf-verdict-wrong-core", Ok);

  /* 8：另一个核的复位行 1 条 */
  McfBase (&In, 0u);
  In.OtherResetLines = 1u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_FAIL) && (strstr (V.Why[VPC_MCF_ITEM_ISOLATION], "core 1") != NULL) &&
       (strstr (V.Why[VPC_MCF_ITEM_ISOLATION], "1 ") != NULL);
  Why ("one reset line of the other core: \"%s\"", V.Why[2]);
  Expect ("mcf-verdict-other-reset-line", Ok);

  /* 9：计数回绕 */
  McfBase (&In, 0u);
  In.BeforeReset[0] = 0xFFFFFFFFu;
  In.AfterReset[0]  = 0u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_PASS);
  Why ("EncReset 0xFFFFFFFF -> 0 gives a delta of 1, isolation %u", V.Result[2]);
  Expect ("mcf-verdict-reset-wrap", Ok);

  /* 10：坏帧判为完成 */
  McfBase (&In, 0u);
  In.BadDone    = 1u;
  In.BadVerdict = 0u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_FAIL) && (strstr (V.Why[VPC_MCF_ITEM_BAD], "judged 0") != NULL);
  Why ("a bad frame judged done: \"%s\"", V.Why[0]);
  Expect ("mcf-verdict-bad-done", Ok);

  /* 11：某一遍与参照不同 */
  McfBase (&In, 0u);
  In.OtherPassDiffs = 1u;
  In.OtherPassWhy   = "high_1920x1080: the two streams differ first at byte 9 (the reference 0x01, this run 0x02)";
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_OTHER] == VPC_MCF_FAIL) && (strstr (V.Why[VPC_MCF_ITEM_OTHER], "byte 9") != NULL);
  Why ("one pass differs: \"%s\"", V.Why[1]);
  Expect ("mcf-verdict-pass-diff", Ok);

  /* 12：另一个上下文被置为出错 */
  McfBase (&In, 0u);
  In.OtherDeviceLost = 1u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_OTHER] == VPC_MCF_FAIL) &&
       (strstr (V.Why[VPC_MCF_ITEM_OTHER], "STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE") != NULL);
  Why ("the second device was put into the error state: \"%s\"", V.Why[1]);
  Expect ("mcf-verdict-device-lost", Ok);

  /* 13：没有帧落在复位期间 */
  McfBase (&In, 0u);
  In.OverlapFrames = 0u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_OVERLAP] == VPC_MCF_FAIL) && (strstr (V.Why[VPC_MCF_ITEM_OVERLAP], "0 of 30") != NULL) &&
       (strstr (V.Why[VPC_MCF_ITEM_OVERLAP], "123144") != NULL) &&
       (strstr (V.Why[VPC_MCF_ITEM_OVERLAP], "9000") != NULL);
  Why ("no frame inside the reset: \"%s\"", V.Why[3]);
  Expect ("mcf-verdict-no-overlap", Ok);

  /* 14：复位比一帧还短 */
  McfBase (&In, 0u);
  In.OverlapFrames = 0u;
  In.ResetUs       = 3000u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_OVERLAP] == VPC_MCF_SKIP) && (strstr (V.Why[VPC_MCF_ITEM_OVERLAP], "3000") != NULL) &&
       (strstr (V.Why[VPC_MCF_ITEM_OVERLAP], "9000") != NULL);
  Why ("a 3000 us reset against a 9000 us frame: \"%s\"", V.Why[3]);
  Expect ("mcf-verdict-short-reset", Ok);

  /* 15：复位两行没凑齐 */
  McfBase (&In, 0u);
  In.OverlapFrames = 0u;
  In.ResetDoneLine = 0u;
  In.ResetUs       = 0u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_OVERLAP] == VPC_MCF_FAIL) &&
       (strstr (V.Why[VPC_MCF_ITEM_OVERLAP], "reset done") != NULL);
  Why ("the reset done line is missing: \"%s\"", V.Why[3]);
  Expect ("mcf-verdict-no-reset-line", Ok);

  /* 1a：坏帧的栅栏超时——提交已被受理，原因不能写成"提交未被受理"，要写出时限 */
  McfBase (&In, 0u);
  In.BadFenceOk = 0u;
  In.TimeoutMs  = 5000u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_FAIL) &&
       (strcmp (V.Why[VPC_MCF_ITEM_BAD], "core 0 bad frame: the completion fence did not arrive within 5000 ms") == 0);
  Why ("a fence timeout after an accepted submission: \"%s\"", V.Why[0]);
  Expect ("mcf-verdict-bad-fence", Ok);

  /* 1b：坏帧的完成一半在栅栏到点之后取不到结果——原因用那一处的原文，不写成栅栏超时 */
  McfBase (&In, 0u);
  In.BadFinishOk   = 0u;
  In.BadFinishText = "mcorefault-venc0-bad: no result for seq 1 within 5000 ms: the ring of context 0x1234 has no item";
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_FAIL) && (strstr (V.Why[VPC_MCF_ITEM_BAD], "could not be taken") != NULL) &&
       (strstr (V.Why[VPC_MCF_ITEM_BAD], "no result for seq 1") != NULL);
  Why ("the result of the failed job could not be taken: \"%s\"", V.Why[0]);
  Expect ("mcf-verdict-bad-result", Ok);

  /* 2a：恢复运行里某一帧失败——原因用那一帧的原文，不写成 VIDEO_STATE 读不到 */
  Ok = (VpcMcRecoveryFail (0u, "B: frame 3: the completion fence 12 did not arrive within 5000 ms", 0u, 0u, 0u, 0u, "",
                           0u, Text, sizeof (Text)) == 0) &&
       (strcmp (Text, "B: frame 3: the completion fence 12 did not arrive within 5000 ms") == 0);
  Why ("a frame of the recovery run failed: \"%s\"", Text);
  Expect ("mcf-recovery-frame-fail", Ok);

  /* 2b：恢复运行的前一次读数真失败——写 Escape 行并指出是运行前 */
  Ok = (VpcMcRecoveryFail (1u, "", 1u, 0u, 0u, 0u, "0xC0000001", 0x00000002u, Text, sizeof (Text)) == 0) &&
       (strstr (Text, "Escape 0xE08 VIDEO_STATE could not be read before this run") != NULL) &&
       (strstr (Text, "0xC0000001") != NULL);
  Why ("the reading before the recovery run failed: \"%s\"", Text);
  Expect ("mcf-recovery-read-before", Ok);

  /* 2c：后一次读数真失败——指出是运行后并写出状态；两次都成功时通过 */
  Ok = (VpcMcRecoveryFail (1u, "", 1u, 1u, 1u, 0u, "0x00000000", 0x00000005u, Text, sizeof (Text)) == 0) &&
       (strstr (Text, "after this run") != NULL) && (strstr (Text, "status 0x00000005") != NULL) &&
       (VpcMcRecoveryFail (1u, "", 1u, 1u, 1u, 1u, "0x00000000", 0u, Text, sizeof (Text)) == 1);
  Why ("the reading after the run failed: \"%s\"", Text);
  Expect ("mcf-recovery-read-after", Ok);

  /* 3：故障组的十一项名字（参照失败时只写 1～10 这十项） */
  {
    char     Names[VPC_MCF_TEST_ITEMS][96];
    char     Out[96];
    uint32_t I;
    uint32_t J;
    int      Unique = 1;

    for (I = 0u; I < VPC_MCF_TEST_ITEMS; I++) {
      VpcMcFaultItemName (I, Names[I], sizeof (Names[I]));
      for (J = 0u; J < I; J++) {
        if (strcmp (Names[I], Names[J]) == 0) {
          Unique = 0;
        }
      }
    }
    VpcMcFaultItemName (VPC_MCF_TEST_ITEMS, Out, sizeof (Out));
    Ok = (Unique != 0) && (strcmp (Names[0], "mcorefault-ref") == 0) &&
         (strncmp (Names[1], "mcorefault-venc0-", 17u) == 0) && (strncmp (Names[6], "mcorefault-venc1-", 17u) == 0) &&
         (strcmp (Names[5], "mcorefault-venc0-recovery") == 0) && (strcmp (Names[10], "mcorefault-venc1-recovery") == 0) &&
         (Out[0] == '\0');
    Why ("%u item name(s), \"%s\" .. \"%s\", \"%s\" .. \"%s\"; index 11 gives \"%s\"", VPC_MCF_TEST_ITEMS, Names[0],
         Names[5], Names[6], Names[10], Out);
    Expect ("mcf-item-names", Ok);
  }

  /* 4：另一路第 0 帧提交就失败——原因写出那一帧，不写成"一帧都没编" */
  McfBase (&In, 0u);
  In.OtherFrames       = 0u;
  In.OtherFailedFrames = 1u;
  In.OtherFirstWhy     = "frame 0: D3DKMTSubmitCommand returned 0xC0000001; the job must be accepted";
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_OTHER] == VPC_MCF_FAIL) &&
       (strstr (V.Why[VPC_MCF_ITEM_OTHER], "frame 0: D3DKMTSubmitCommand") != NULL) &&
       (strstr (V.Why[VPC_MCF_ITEM_OTHER], "encoded no frame") == NULL);
  Why ("the first frame of the second context was not accepted: \"%s\"", V.Why[1]);
  Expect ("mcf-verdict-other-first-frame", Ok);
}

/* 入口拒收的基线：坏帧在提交入口被拒（原因码 12，RKG_VID_REJ_IOVA_MAP），没有页错误行与复位行，核 X 没有执行坏帧，
   Reject 加 1，也没有可以落在其中的复位窗口。 */
static void
McfRefusedBase (VPC_MCF_IN *In, uint32_t Core)
{
  McfBase (In, Core);
  In->BadFaultLine     = 0u;
  In->BadResetDoneLine = 0u;
  In->BadRefuseLine    = 1u;
  In->AfterFault[Core] = 0u;
  In->AfterReset[Core] = 0u;
  In->AfterReject[Core] = 1u;
  In->OverlapFrames    = 0u;
  In->ResetStartLine   = 0u;
  In->ResetDoneLine    = 0u;
  In->ResetUs          = 0u;
}

/*
 * -mcorefault 入口拒收：VpcMcFaultRefused 的证据判定（日志行或 Reject 增量，有页错误行优先），以及 VpcMcFaultVerdict
 * 在入口拒收时的四项：bad 通过、好核正常编码隔离不中断通过、坏核没有页错误与复位（Fault/Reset 增量都 +0）通过、
 * 没有复位窗口 overlap 通过；反例：没有拒收证据、坏核 Fault 或 Reset 有增量、好核被中断、真页错误缺复位完成行都
 * 仍判 FAIL。恢复运行（坏核重建后正常编码）另在设备侧由 VphMcfRecovery 走原判据，不在这里放宽。
 */
static void
TestMcFaultRefused (void)
{
  VPC_MCF_IN      In;
  VPC_MCF_VERDICT V;
  int             Ok;

  Ok = (VpcMcFaultRefused (1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u) == 1) &&
       (VpcMcFaultRefused (0u, 0u, 15u, 16u, 0u, 0u, 0u, 0u) == 1) &&
       (VpcMcFaultRefused (1u, 1u, 15u, 16u, 0u, 0u, 0u, 0u) == 0) &&
       (VpcMcFaultRefused (0u, 1u, 15u, 16u, 0u, 0u, 0u, 0u) == 0) &&
       (VpcMcFaultRefused (0u, 0u, 15u, 15u, 0u, 0u, 0u, 0u) == 0) &&
       (VpcMcFaultRefused (0u, 0u, 15u, 16u, 0u, 1u, 0u, 0u) == 0) &&
       (VpcMcFaultRefused (0u, 0u, 15u, 16u, 0u, 0u, 0u, 1u) == 0);
  Why ("refused helper: log-only 1, dedup reject+1 1, fault line 0, reject unchanged 0, fault up 0, timeout up 0");
  Expect ("mcf-refused-helper", Ok);

  /* 核 0：日志里有 refused 行 */
  McfRefusedBase (&In, 0u);
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_PASS) && (V.Result[VPC_MCF_ITEM_OTHER] == VPC_MCF_PASS) &&
       (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_PASS) && (V.Result[VPC_MCF_ITEM_OVERLAP] == VPC_MCF_PASS);
  Why ("refused log on core 0: bad %u other %u isolation %u overlap %u, \"%s\" / \"%s\"", V.Result[0], V.Result[1],
       V.Result[2], V.Result[3], V.Why[0], V.Why[2]);
  Expect ("mcf-verdict-refused-log-core0", Ok);

  /* 核 1：同进程同原因第 2 次拒收，日志没有 refused 行，Reject 15 -> 16、Fault/Timeout 不动 */
  McfBase (&In, 1u);
  In.BadFaultLine       = 0u;
  In.BadResetDoneLine   = 0u;
  In.BadRefuseLine      = 0u;
  In.BeforeReject[1]    = 15u;
  In.AfterReject[1]     = 16u;
  In.AfterFault[1]      = 0u;
  In.AfterReset[1]      = 0u;
  In.OverlapFrames      = 0u;
  In.ResetStartLine     = 0u;
  In.ResetDoneLine      = 0u;
  In.ResetUs            = 0u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_PASS) && (V.Result[VPC_MCF_ITEM_OTHER] == VPC_MCF_PASS) &&
       (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_PASS) && (V.Result[VPC_MCF_ITEM_OVERLAP] == VPC_MCF_PASS);
  Why ("dedup refused on core 1: bad %u other %u isolation %u overlap %u, \"%s\" / \"%s\"", V.Result[0], V.Result[1],
       V.Result[2], V.Result[3], V.Why[0], V.Why[2]);
  Expect ("mcf-verdict-refused-dedup-core1", Ok);

  /* 没有拒收证据（无页错误行、无 refused 行、Reject 未增）：bad 仍 FAIL，原因仍是没有页错误行 */
  McfBase (&In, 0u);
  In.BadFaultLine     = 0u;
  In.BadResetDoneLine = 0u;
  In.BadRefuseLine    = 0u;
  In.AfterFault[0]    = 0u;
  In.AfterReset[0]    = 0u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_FAIL) &&
       (strstr (V.Why[VPC_MCF_ITEM_BAD], "page fault group") != NULL);
  Why ("no refusal evidence: bad %u \"%s\"", V.Result[0], V.Why[0]);
  Expect ("mcf-verdict-refused-no-evidence", Ok);

  /* 入口拒收但坏核 Fault 有增量：isolation FAIL（入口拒收没有执行，桶数不该动） */
  McfRefusedBase (&In, 0u);
  In.AfterFault[0] = 1u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_FAIL) &&
       (strstr (V.Why[VPC_MCF_ITEM_ISOLATION], "fault delta 1, want 0") != NULL) &&
       (strstr (V.Why[VPC_MCF_ITEM_ISOLATION], "refused") != NULL) && (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_PASS);
  Why ("refused but core 0 fault +1: isolation \"%s\", bad %u", V.Why[2], V.Result[0]);
  Expect ("mcf-verdict-refused-bad-fault", Ok);

  /* 入口拒收但坏核 Reset 有增量：isolation FAIL */
  McfRefusedBase (&In, 0u);
  In.AfterFault[0] = 0u;
  In.AfterReset[0] = 1u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_FAIL) &&
       (strstr (V.Why[VPC_MCF_ITEM_ISOLATION], "reset delta 1, want 0") != NULL);
  Why ("refused but core 0 reset +1: isolation \"%s\"", V.Why[2]);
  Expect ("mcf-verdict-refused-bad-reset", Ok);

  /* 好核的编码被中断（Fault 或 Fail 或 Reject 有增量）：isolation FAIL */
  McfRefusedBase (&In, 0u);
  In.AfterFault[1] = 1u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_FAIL) &&
       (strcmp (V.Why[VPC_MCF_ITEM_ISOLATION], "core 1 fault delta 1, want 0") == 0);
  Why ("refused but core 1 fault +1: isolation \"%s\"", V.Why[2]);
  Expect ("mcf-verdict-refused-good-fault", Ok);

  McfRefusedBase (&In, 0u);
  In.AfterFail[1] = 1u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_FAIL) &&
       (strcmp (V.Why[VPC_MCF_ITEM_ISOLATION], "core 1 fail delta 1, want 0") == 0);
  Why ("refused but core 1 fail +1: isolation \"%s\"", V.Why[2]);
  Expect ("mcf-verdict-refused-good-fail", Ok);

  McfRefusedBase (&In, 0u);
  In.AfterReject[1] = 1u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_ISOLATION] == VPC_MCF_FAIL) &&
       (strcmp (V.Why[VPC_MCF_ITEM_ISOLATION], "core 1 reject delta 1, want 0") == 0);
  Why ("refused but core 1 reject +1: isolation \"%s\"", V.Why[2]);
  Expect ("mcf-verdict-refused-good-reject", Ok);

  /* 真页错误仍要 engine reset (...) done：页错误行在时 refused 行与 Reject 增量都不能把它当成入口拒收 */
  McfBase (&In, 0u);
  In.BadResetDoneLine = 0u;
  In.BadRefuseLine    = 1u;
  In.OverlapFrames    = 0u;
  In.ResetStartLine   = 0u;
  In.ResetDoneLine    = 0u;
  In.ResetUs          = 0u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_FAIL) &&
       (strstr (V.Why[VPC_MCF_ITEM_BAD], "engine reset (...) done") != NULL);
  Why ("a real page fault without the reset-done line: bad %u \"%s\"", V.Result[0], V.Why[0]);
  Expect ("mcf-verdict-fault-needs-reset", Ok);

  /* 入口拒收但坏帧结果判为 done：仍 FAIL，不因拒收放宽坏帧的失败判据 */
  McfRefusedBase (&In, 0u);
  In.BadDone    = 1u;
  In.BadVerdict = 0u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_FAIL) &&
       (strstr (V.Why[VPC_MCF_ITEM_BAD], "judged 0") != NULL);
  Why ("refused bad frame judged done: bad %u \"%s\"", V.Result[0], V.Why[0]);
  Expect ("mcf-verdict-refused-bad-done", Ok);
}

/* ---- 故障运行的日志窗口（vencprobe_kmt.h 的 VPK_WIN） ------------------------------------------------------------ */

/* 开发板实测的页错误行（pid 0000000000002110、fence 71、STATUS 0x0000006b、地址 0xffc00000）与复位开始行。 */
static const char k_winFault[] =
  "[  363.382425] E video: venc page fault group 0 addr 0xffc00000 write (STATUS 0x0000006b, 0x02c = 0x00000000): "
  "pid 0000000000002110 ctx FFFFA1049BE18140 fence 71\n";
static const char k_winStart[] =
  "[  363.621278] I video: venc reset start (running 1): soft reset, the cru reset if the safe clear does not "
  "complete, then both iommu groups are reopened on the device level empty directory\n";

/* 复位完成行：判 bad 的复位完成行按行首 "video: venc engine reset (" 与 ") done: " 找，这一行在等待期间才写出。 */
static const char k_winEngineDone[] =
  "[  364.021845] I video: venc engine reset (the faulting job was stopped) done: the group is idle, the encoder "
  "accepts jobs again\n";

/* 同一时段里占大半的 D 级分页栅栏行（开发板实测样式）。 */
static const char k_winPad[] =
  "[ 7562.523866] D ddi: paging fence 1223: 6/6 record(s) executed, 0 rejected, 0 left the TLB stale\n";

/*
 * 故障运行的日志窗口：bad 与 overlap 只看本步读到的日志（vencprobe_kmt.h 的 VPK_WIN）。
 *
 * 五例：3 KB 的本步日志含页错误行与复位开始行（找到）；整次运行的汇总满 2 MiB、已经丢过行时同一份本步日志仍找到
 * （判定不读汇总）；本步 2.5 MB 时期望行留在末尾 10 KB 内、留下与丢掉的字节数相加等于读到的总量，INFO 的正文带
 * 丢掉的字节数；日志环在本步之内覆盖了读位置时 bad 与 overlap 记 SKIP；本步只有别的 pid 的页错误行时找不到，
 * bad 记 FAIL。第六例：复位完成行在等待期间才写出，等待用窗口读循环，读到之后 bad 的复位完成行判为有；日志环在
 * 这一步之内覆盖读位置时已记 SKIP 的一项保留，不被改写成另一条原因。数值期望不写死：留下与丢掉的和等于读到的
 * 总量，留下的接近容量且不小于容量减两行。
 */
static void
TestMcFaultWin (void)
{
  static VPK_WIN  Win;
  static char     Run[0x200000u];   /* 与日志环同样 2 MiB 的整次运行汇总 */
  VPC_MCF_IN      In;
  VPC_MCF_VERDICT V;
  char            Other[sizeof (k_winFault)];
  char            Note[192];
  char            Digits[32];
  char           *P;
  const char     *Hit;
  size_t          Pad = sizeof (k_winPad) - 1u;
  size_t          Total;
  size_t          Len;
  size_t          From;
  size_t          Cut;
  uint32_t        Tries;
  int             Ok;
  int             ShorterOk;
  int             FirstBad;
  int             WrapBad;
  int             WrapOverlap;

  /* 1：3 KB 的本步日志（开发板实测的页错误行与复位开始行） */
  VpkWinClear (&Win);
  for (Tries = 0u; (Win.Len < 3000u) && (Tries < 64u); Tries++) {
    (void)VpkWinAppend (&Win, k_winPad, Pad);
  }
  (void)VpkWinAppend (&Win, k_winFault, sizeof (k_winFault) - 1u);
  (void)VpkWinAppend (&Win, k_winStart, sizeof (k_winStart) - 1u);
  Ok = (Win.Len >= 3000u) && (Win.Lost == 0u) && (Win.Wrapped == 0u) &&
       (VpkWinFind (&Win, "video: venc page fault group ", "", "pid 0000000000002110") != NULL) &&
       (VpkWinFind (&Win, "video: venc reset start (running ", "", NULL) != NULL) &&
       (VpkWinCount (&Win, "video: venc page fault group ", "", "pid 0000000000002110") == 1u);
  Why ("%u byte(s), lost %u, wrapped %llu; the fault line %s, the reset start line %s", (unsigned)Win.Len,
       (unsigned)Win.Lost, (unsigned long long)Win.Wrapped,
       (VpkWinFind (&Win, "video: venc page fault group ", "", "pid 0000000000002110") != NULL) ? "found" : "not found",
       (VpkWinFind (&Win, "video: venc reset start (running ", "", NULL) != NULL) ? "found" : "not found");
  Expect ("mcf-win-step", Ok);

  /* 2：整次运行的汇总满 2 MiB（丢过行）时，同一份本步日志仍找到 */
  Len = 0u;
  From = 0u;
  Cut = 0u;
  while (Len + Pad + 1u <= sizeof (Run)) {
    (void)VpkLogAppend (Run, sizeof (Run), &Len, &From, k_winPad, Pad, &Cut);
  }
  From = Len;                        /* 本步的起点记在汇总的末尾 */
  Cut = 0u;
  (void)VpkLogAppend (Run, sizeof (Run), &Len, &From, k_winPad, Pad, &Cut);
  Ok = (Cut != 0u) && (VpcLineFind (Run, "video: venc page fault group ", "", "pid 0000000000002110", 0) == NULL) &&
       (VpkWinFind (&Win, "video: venc page fault group ", "", "pid 0000000000002110") != NULL);
  Why ("the run's %u-byte buffer dropped %u byte(s) and holds no fault line; the step's window %s", (unsigned)sizeof (Run),
       (unsigned)Cut,
       (VpkWinFind (&Win, "video: venc page fault group ", "", "pid 0000000000002110") != NULL) ? "found it" :
                                                                                                  "lost it");
  Expect ("mcf-win-run-full", Ok);

  /* 3：本步 2.5 MB，期望行在末尾 10 KB 内；只留末尾，丢掉的开头字节数写进 INFO 的正文 */
  VpkWinClear (&Win);
  Total = 0u;
  while (Total + Pad < 2500000u) {
    (void)VpkWinAppend (&Win, k_winPad, Pad);
    Total += Pad;
  }
  (void)VpkWinAppend (&Win, k_winFault, sizeof (k_winFault) - 1u);
  Total += sizeof (k_winFault) - 1u;
  for (Tries = 0u; Tries < 3u; Tries++) {
    (void)VpkWinAppend (&Win, k_winPad, Pad);
    Total += Pad;
  }
  (void)VpkWinAppend (&Win, k_winStart, sizeof (k_winStart) - 1u);
  Total += sizeof (k_winStart) - 1u;
  Hit = VpkWinFind (&Win, "video: venc page fault group ", "", "pid 0000000000002110");
  (void)snprintf (Digits, sizeof (Digits), "%llu", (unsigned long long)Win.Lost);
  Ok = (Total >= 2500000u) && (Win.Lost != 0u) && ((Win.Len + Win.Lost) == Total) &&
       (Win.Len <= sizeof (Win.Text) - 1u) && (Win.Len > sizeof (Win.Text) - 1u - 2u * Pad) && (Hit != NULL) &&
       ((size_t)(Win.Text + Win.Len - Hit) <= 10240u) &&
       (VpkWinFind (&Win, "video: venc reset start (running ", "", NULL) != NULL) &&
       (strstr (VpkWinLostNote (&Win, Note, sizeof (Note)), "were dropped to keep the end") != NULL) &&
       (strstr (Note, Digits) != NULL);
  Why ("%u byte(s) read, %u kept, %u dropped, the fault line %u byte(s) before the end; note \"%s\"", (unsigned)Total,
       (unsigned)Win.Len, (unsigned)Win.Lost,
       (Hit != NULL) ? (unsigned)(Win.Text + Win.Len - Hit) : (unsigned)Win.Len, Note);
  Expect ("mcf-win-tail", Ok);

  /* 4：日志环在本步之内覆盖了读位置：两项由 FAIL 改记 SKIP，原因写出 wrapped；原记 SKIP 的 overlap 不被改写 */
  McfBase (&In, 0u);
  In.BadFaultLine   = 0u;
  In.OverlapFrames  = 0u;
  In.ResetStartLine = 0u;
  VpcMcFaultVerdict (&In, &V);
  VpkMcFaultWrapped (&V, 0u);
  WrapBad     = (int)V.Result[VPC_MCF_ITEM_BAD];
  WrapOverlap = (int)V.Result[VPC_MCF_ITEM_OVERLAP];
  Ok = (WrapBad == VPC_MCF_SKIP) && (WrapOverlap == VPC_MCF_SKIP) &&
       (strstr (V.Why[VPC_MCF_ITEM_BAD], "wrapped") != NULL) &&
       (strstr (V.Why[VPC_MCF_ITEM_OVERLAP], "wrapped") != NULL);
  /* 复位短于另一个上下文最短的一帧：overlap 原本记 SKIP（复位期间放不下一帧），覆盖时不改写成 wrapped */
  McfBase (&In, 0u);
  In.OverlapFrames = 0u;
  In.ResetUs       = 5000u;
  VpcMcFaultVerdict (&In, &V);
  ShorterOk = ((V.Result[VPC_MCF_ITEM_OVERLAP] == VPC_MCF_SKIP) &&
               (strstr (V.Why[VPC_MCF_ITEM_OVERLAP], "shorter than") != NULL)) ? 1 : 0;
  VpkMcFaultWrapped (&V, 0u);
  Ok = (Ok != 0) && (ShorterOk != 0) && (V.Result[VPC_MCF_ITEM_OVERLAP] == VPC_MCF_SKIP) &&
       (strstr (V.Why[VPC_MCF_ITEM_OVERLAP], "wrapped") == NULL);
  Why ("the wrap gives bad %d and overlap %d; the short reset %s, then the wrap gives %u \"%s\"",
       WrapBad, WrapOverlap, (ShorterOk != 0) ? "was skipped" : "was not skipped",
       V.Result[VPC_MCF_ITEM_OVERLAP], V.Why[VPC_MCF_ITEM_OVERLAP]);
  Expect ("mcf-win-wrapped", Ok);

  /* 5：本步只有别的 pid 的页错误行（同一行只换 pid）：找不到，bad 记 FAIL */
  memcpy (Other, k_winFault, sizeof (Other));
  P = (char *)strstr (Other, "pid 0000000000002110");
  Ok = (P != NULL) ? 1 : 0;
  if (P != NULL) {
    memcpy (P, "pid 0000000000000FC4", 20u);
  }
  VpkWinClear (&Win);
  (void)VpkWinAppend (&Win, k_winPad, Pad);
  (void)VpkWinAppend (&Win, Other, sizeof (Other) - 1u);
  Hit = VpkWinFind (&Win, "video: venc page fault group ", "", "pid 0000000000002110");
  McfBase (&In, 0u);
  In.BadFaultLine = 0u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (Ok != 0) && (Hit == NULL) && (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_FAIL) &&
       (strstr (V.Why[VPC_MCF_ITEM_BAD], "page fault group") != NULL);
  Why ("the line of pid 0000000000000FC4 gives %s; bad %u \"%s\"", (Hit != NULL) ? "a hit" : "no hit",
       V.Result[VPC_MCF_ITEM_BAD], V.Why[VPC_MCF_ITEM_BAD]);
  Expect ("mcf-win-other-pid", Ok);

  /* 6：复位完成行在等待期间才写出：第一次窗口读没有它，等栅栏期间的一次窗口读读到之后，bad 的复位完成行判为有 */
  VpkWinClear (&Win);
  (void)VpkWinAppend (&Win, k_winPad, Pad);
  Hit = VpkWinFind (&Win, "video: venc engine reset (", ") done: ", NULL);
  McfBase (&In, 0u);
  In.BadResetDoneLine = (Hit != NULL) ? 1u : 0u;
  VpcMcFaultVerdict (&In, &V);
  FirstBad = (int)V.Result[VPC_MCF_ITEM_BAD];
  Ok = (Hit == NULL) && (In.BadResetDoneLine == 0u) && (FirstBad == VPC_MCF_FAIL) &&
       (strstr (V.Why[VPC_MCF_ITEM_BAD], "engine reset (...) done") != NULL);
  (void)VpkWinAppend (&Win, k_winEngineDone, sizeof (k_winEngineDone) - 1u);
  Hit = VpkWinFind (&Win, "video: venc engine reset (", ") done: ", NULL);
  In.BadResetDoneLine = (Hit != NULL) ? 1u : 0u;
  VpcMcFaultVerdict (&In, &V);
  Ok = (Ok != 0) && (Hit != NULL) && (In.BadResetDoneLine == 1u) && (V.Result[VPC_MCF_ITEM_BAD] == VPC_MCF_PASS);
  Why ("the reset-done line %s before the wait, bad %d; after it the line is %s, the reset-done line %u, bad %u",
       (FirstBad == VPC_MCF_FAIL) ? "is absent" : "is present", FirstBad, (Hit != NULL) ? "found" : "missing",
       In.BadResetDoneLine, V.Result[VPC_MCF_ITEM_BAD]);
  Expect ("mcf-win-wait-done", Ok);
}

/* ---- JPEG 编码组（vencprobe_jpege.h） ---------------------------------------------------------------------------- */

/* 1916×1076 NV12 填充用例的输入缓冲：2048 × 1088 的亮度平面加 2048 × 544 的色度平面。 */
static uint8_t s_jpjBuf[3342336u];

/* 标记用例公共的头：SOI、DQT、SOF0 16×16（三分量、采样 22 11 11）、DHT、SOS（到熵编码数据之前）。 */
static const uint8_t k_jpjHead[] = {
  0xFF, 0xD8,                                                         /* SOI */
  0xFF, 0xDB, 0x00, 0x06, 0x00, 0x01, 0x02, 0x03,                     /* DQT（长度 6） */
  0xFF, 0xC0, 0x00, 0x11, 0x08, 0x00, 0x10, 0x00, 0x10,
  0x03, 0x00, 0x22, 0x00, 0x01, 0x11, 0x01, 0x02, 0x11, 0x01,         /* SOF0：P 8、16×16、三分量 */
  0xFF, 0xC4, 0x00, 0x06, 0x00, 0x00, 0x01, 0x02,                     /* DHT（长度 6） */
  0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x00, 0x00, 0x01, 0x11, 0x02, 0x11,
  0x00, 0x3F, 0x00                                                    /* SOS */
};

/* 同一头但多一段 DRI 4（位置照 T.81 附录 B：SOF0 之后、DHT 之前）。 */
static const uint8_t k_jpjHeadDri[] = {
  0xFF, 0xD8,
  0xFF, 0xDB, 0x00, 0x06, 0x00, 0x01, 0x02, 0x03,
  0xFF, 0xC0, 0x00, 0x11, 0x08, 0x00, 0x10, 0x00, 0x10,
  0x03, 0x00, 0x22, 0x00, 0x01, 0x11, 0x01, 0x02, 0x11, 0x01,
  0xFF, 0xDD, 0x00, 0x04, 0x00, 0x04,                                 /* DRI 4 */
  0xFF, 0xC4, 0x00, 0x06, 0x00, 0x00, 0x01, 0x02,
  0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x00, 0x00, 0x01, 0x11, 0x02, 0x11,
  0x00, 0x3F, 0x00
};

/* SOF0 的分量 0 采样写成 11（k_jpjHead 偏移 21 的采样字段）。 */
static const uint8_t k_jpjHeadSof0Bad[] = {
  0xFF, 0xD8,
  0xFF, 0xDB, 0x00, 0x06, 0x00, 0x01, 0x02, 0x03,
  0xFF, 0xC0, 0x00, 0x11, 0x08, 0x00, 0x10, 0x00, 0x10,
  0x03, 0x00, 0x11, 0x00, 0x01, 0x11, 0x01, 0x02, 0x11, 0x01,
  0xFF, 0xC4, 0x00, 0x06, 0x00, 0x00, 0x01, 0x02,
  0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x00, 0x00, 0x01, 0x11, 0x02, 0x11,
  0x00, 0x3F, 0x00
};

/* 头 + 熵编码数据 + 结尾拼进 Stream（WithEoi 非 0 时补 FF D9），返回总长。 */
static size_t
JpjBuild (uint8_t *Stream, size_t Cap, const uint8_t *Head, size_t HeadBytes,
          const uint8_t *Data, size_t DataBytes, int WithEoi)
{
  size_t n = 0u;

  if (HeadBytes > Cap) {
    return 0u;
  }
  memcpy (Stream, Head, HeadBytes);
  n = HeadBytes;
  if (DataBytes > Cap - n) {
    return 0u;
  }
  memcpy (Stream + n, Data, DataBytes);
  n += DataBytes;
  if (WithEoi != 0) {
    Stream[n++] = 0xFFu;
    Stream[n++] = 0xD9u;
  }
  return n;
}

static void
TestJpegePatternA (void)
{
  uint8_t Y1 = VpcLuma (VPC_PATTERN_A, 0u, 0u, 640u, 480u, 0u);
  uint8_t Y2 = VpcLuma (VPC_PATTERN_A, 639u, 479u, 640u, 480u, 0u);
  uint8_t Y3 = VpcLuma (VPC_PATTERN_A, 40u, 100u, 640u, 480u, 0u);
  uint8_t Cb = VpcChromaU (VPC_PATTERN_A, 0u, 0u, 640u, 0u);
  uint8_t Cr = VpcChromaV (VPC_PATTERN_A, 0u, 0u, 640u, 0u);
  int     Ok = (Y1 == 32u) && (Y2 == 240u) && (Y3 == 235u) && (Cb == 96u) && (Cr == 160u);

  Why ("pattern A frame 0: Y(0,0)=%u Y(639,479)=%u Y(40,100)=%u Cb(0,0)=%u Cr(0,0)=%u",
       Y1, Y2, Y3, Cb, Cr);
  Expect ("jpege-pattern-a", Ok);
}

static void
TestJpegePatternB (void)
{
  uint8_t Y1  = VpcLuma (VPC_PATTERN_B, 0u, 0u, 640u, 480u, 0u);
  uint8_t Y2  = VpcLuma (VPC_PATTERN_B, 1u, 0u, 640u, 480u, 0u);
  uint8_t Y3  = VpcLuma (VPC_PATTERN_B, 2u, 0u, 640u, 480u, 0u);
  uint8_t Y4  = VpcLuma (VPC_PATTERN_B, 3u, 0u, 640u, 480u, 0u);
  uint8_t Y5  = VpcLuma (VPC_PATTERN_B, 7u, 5u, 640u, 480u, 0u);
  uint8_t Cb1 = VpcChromaU (VPC_PATTERN_B, 0u, 0u, 640u, 0u);
  uint8_t Cb2 = VpcChromaU (VPC_PATTERN_B, 1u, 0u, 640u, 0u);
  uint8_t Cr1 = VpcChromaV (VPC_PATTERN_B, 0u, 0u, 640u, 0u);
  uint8_t Cr2 = VpcChromaV (VPC_PATTERN_B, 1u, 0u, 640u, 0u);
  int     Ok  = (Y1 == 90u) && (Y2 == 169u) && (Y3 == 252u) && (Y4 == 79u) && (Y5 == 149u) &&
                (Cb1 == 145u) && (Cb2 == 98u) && (Cr1 == 240u) && (Cr2 == 3u);

  Why ("pattern B frame 0: Y(0..3,0)=%u %u %u %u Y(7,5)=%u Cb=%u %u Cr=%u %u",
       Y1, Y2, Y3, Y4, Y5, Cb1, Cb2, Cr1, Cr2);
  Expect ("jpege-pattern-b", Ok);
}

static void
TestJpegeFillYuv (void)
{
  VPJ_LAYOUT    L;
  uint8_t       Buf[6144u];
  const uint8_t *P1;
  int           Ok;

  VpjCaseLayout (16u, 16u, VENC_JPEG_IN_NV12, &L);
  memset (Buf, 0xEEu, sizeof (Buf));
  VpjFillSource (VPC_PATTERN_A, 16u, 16u, VENC_JPEG_IN_NV12, &L, Buf);
  P1 = Buf + L.Plane1Offset;
  Ok = (L.Stride == 256u) && (L.Plane1Offset == 4096u) && (L.Plane2Offset == 0u) &&
       (L.Bytes == 6144u) && (Buf[0] == 32u) && (Buf[1] == 42u) && (Buf[2] == 53u) &&
       (Buf[3] == 64u) && (P1[0] == 96u) && (P1[1] == 160u) && (P1[2] == 96u) && (P1[3] == 160u);
  Why ("nv12 16x16: stride %u p1 %u bytes %u row0 %02X %02X %02X %02X plane1 %02X %02X %02X %02X",
       L.Stride, L.Plane1Offset, L.Bytes, Buf[0], Buf[1], Buf[2], Buf[3], P1[0], P1[1], P1[2],
       P1[3]);
  Expect ("jpege-fill-nv12", Ok);

  VpjCaseLayout (16u, 16u, VENC_JPEG_IN_I420, &L);
  memset (Buf, 0xEEu, sizeof (Buf));
  VpjFillSource (VPC_PATTERN_A, 16u, 16u, VENC_JPEG_IN_I420, &L, Buf);
  P1 = Buf + L.Plane1Offset;
  Ok = (L.Stride == 256u) && (L.Plane1Offset == 4096u) && (L.Plane2Offset == 5120u) &&
       (L.Bytes == 6144u) && (P1[0] == 96u) && (P1[128] == 96u) &&
       (Buf[L.Plane1Offset + 8u * 128u] == 160u) &&
       (Buf[L.Plane2Offset] == 160u) && (Buf[L.Plane2Offset + 128u] == 160u);
  Why ("i420 16x16: p1 %u p2 %u bytes %u cb %02X/%02X cr %02X",
       L.Plane1Offset, L.Plane2Offset, L.Bytes, P1[0], P1[128], Buf[L.Plane2Offset]);
  Expect ("jpege-fill-i420", Ok);

  VpjCaseLayout (16u, 16u, VENC_JPEG_IN_YUY2, &L);
  memset (Buf, 0xEEu, sizeof (Buf));
  VpjFillSource (VPC_PATTERN_A, 16u, 16u, VENC_JPEG_IN_YUY2, &L, Buf);
  Ok = (L.Stride == 256u) && (Buf[0] == 32u) && (Buf[1] == 96u) && (Buf[2] == 42u) &&
       (Buf[3] == 160u);
  Why ("yuy2 16x16 row0: %02X %02X %02X %02X", Buf[0], Buf[1], Buf[2], Buf[3]);
  Expect ("jpege-fill-yuy2", Ok);

  VpjCaseLayout (16u, 16u, VENC_JPEG_IN_UYVY, &L);
  memset (Buf, 0xEEu, sizeof (Buf));
  VpjFillSource (VPC_PATTERN_A, 16u, 16u, VENC_JPEG_IN_UYVY, &L, Buf);
  Ok = (Buf[0] == 96u) && (Buf[1] == 32u) && (Buf[2] == 160u) && (Buf[3] == 42u);
  Why ("uyvy 16x16 row0: %02X %02X %02X %02X", Buf[0], Buf[1], Buf[2], Buf[3]);
  Expect ("jpege-fill-uyvy", Ok);
}

static void
TestJpegeFillRgb (void)
{
  VPJ_LAYOUT L;
  uint8_t    Buf[4096u];
  size_t     Last;
  int        Ok;

  VpjCaseLayout (16u, 16u, VENC_JPEG_IN_BGRA, &L);
  memset (Buf, 0xEEu, sizeof (Buf));
  VpjFillSource (VPC_PATTERN_A, 16u, 16u, VENC_JPEG_IN_BGRA, &L, Buf);
  Last = 15u * 256u + 15u * 4u;
  Ok   = (L.Stride == 256u) && (L.Bytes == 4096u) && (Buf[0] == 0x00u) && (Buf[1] == 0x14u) &&
         (Buf[2] == 0x4Du) && (Buf[3] == 0xFFu) && (Buf[Last] == 0xB7u) &&
         (Buf[Last + 1u] == 0xE4u) && (Buf[Last + 2u] == 0xFFu) && (Buf[Last + 3u] == 0xFFu);
  Why ("bgra 16x16 pixel (0,0) %02X %02X %02X %02X, (15,15) %02X %02X %02X %02X",
       Buf[0], Buf[1], Buf[2], Buf[3], Buf[Last], Buf[Last + 1u], Buf[Last + 2u],
       Buf[Last + 3u]);
  Expect ("jpege-fill-bgra", Ok);

  VpjCaseLayout (16u, 16u, VENC_JPEG_IN_RGBA, &L);
  memset (Buf, 0xEEu, sizeof (Buf));
  VpjFillSource (VPC_PATTERN_A, 16u, 16u, VENC_JPEG_IN_RGBA, &L, Buf);
  Ok = (Buf[0] == 0x4Du) && (Buf[1] == 0x14u) && (Buf[2] == 0x00u) && (Buf[3] == 0xFFu) &&
       (Buf[Last] == 0xFFu) && (Buf[Last + 1u] == 0xE4u) && (Buf[Last + 2u] == 0xB7u) &&
       (Buf[Last + 3u] == 0xFFu);
  Why ("rgba 16x16 pixel (0,0) %02X %02X %02X %02X, (15,15) %02X %02X %02X %02X",
       Buf[0], Buf[1], Buf[2], Buf[3], Buf[Last], Buf[Last + 1u], Buf[Last + 2u],
       Buf[Last + 3u]);
  Expect ("jpege-fill-rgba", Ok);
}

static void
TestJpegeRefRgb (void)
{
  uint8_t Y[256u];
  uint8_t Ys[256u];
  int     Ok;

  /* BGRA 的亮度参照与交换 R、B 的参照：像素 (0,0) 为 35、21，像素 (15,15) 为 231、218。 */
  VpjRefPlanes (VPC_PATTERN_A, 16u, 16u, VENC_JPEG_IN_BGRA, Y, NULL, NULL, Ys);
  Ok = (Y[0] == 35u) && (Y[255u] == 231u) && (Ys[0] == 21u) && (Ys[255u] == 218u);
  Why ("bgra yref (0,0)=%u (15,15)=%u, swapped %u/%u", Y[0], Y[255u], Ys[0], Ys[255u]);
  Expect ("jpege-ref-rgb", Ok);

  /* 图样 B 像素 (0,0) 的 RGB 写入值与亮度参照：R、G、B = 247、4、120，Yref 90。 */
  {
    VPJ_LAYOUT L;
    uint8_t    Buf[4096u];

    VpjCaseLayout (16u, 16u, VENC_JPEG_IN_BGRA, &L);
    VpjFillSource (VPC_PATTERN_B, 16u, 16u, VENC_JPEG_IN_BGRA, &L, Buf);
    VpjRefPlanes (VPC_PATTERN_B, 16u, 16u, VENC_JPEG_IN_BGRA, Y, NULL, NULL, NULL);
    Ok = (Buf[2] == 247u) && (Buf[1] == 4u) && (Buf[0] == 120u) && (Y[0] == 90u);
    Why ("pattern B pixel (0,0): B %u G %u R %u, yref %u", Buf[0], Buf[1], Buf[2], Y[0]);
    Expect ("jpege-ref-rgb-b", Ok);
  }
}

static void
TestJpegePad (void)
{
  VPJ_LAYOUT L;
  int        Ok;

  /* NV12 1916×1076：行距填充复制最后一列、底部 12 个填充行复制第 1075 行。 */
  VpjCaseLayout (1916u, 1076u, VENC_JPEG_IN_NV12, &L);
  memset (s_jpjBuf, 0xEEu, sizeof (s_jpjBuf));
  VpjFillSource (VPC_PATTERN_A, 1916u, 1076u, VENC_JPEG_IN_NV12, &L, s_jpjBuf);
  Ok = (L.Stride == 2048u) && (L.Bytes == 3342336u) &&
       (s_jpjBuf[1075u * 2048u] == 80u) &&
       (s_jpjBuf[1075u * 2048u + 1915u] == 240u) &&
       (s_jpjBuf[1076u * 2048u] == 80u) &&
       (s_jpjBuf[1087u * 2048u + 1915u] == 240u) &&
       (s_jpjBuf[1915u] == 192u) &&
       (s_jpjBuf[1916u] == 192u) && (s_jpjBuf[1919u] == 192u);
  Why ("nv12 1916x1076: stride %u bytes %u Y(0,1075) %u Y(1915,1075) %u pad row %u col %u",
       L.Stride, L.Bytes, s_jpjBuf[1075u * 2048u], s_jpjBuf[1075u * 2048u + 1915u],
       s_jpjBuf[1076u * 2048u], s_jpjBuf[1916u]);
  Expect ("jpege-pad-nv12", Ok);
}

static void
TestJpegeRotate (void)
{
  uint8_t Src[6] = { 1u, 2u, 3u, 4u, 5u, 6u };
  uint8_t Dst[6];
  uint8_t Cw[6];
  int     Ok;

  VpjRotate (Src, 3u, 2u, 1, Cw);
  Ok = (Cw[0] == 4u) && (Cw[1] == 1u) && (Cw[2] == 5u) && (Cw[3] == 2u) && (Cw[4] == 6u) &&
       (Cw[5] == 3u);
  VpjRotate (Src, 3u, 2u, 0, Dst);
  Ok = Ok && (Dst[0] == 3u) && (Dst[1] == 6u) && (Dst[2] == 2u) && (Dst[3] == 5u) &&
       (Dst[4] == 1u) && (Dst[5] == 4u);
  Why ("rotate 3x2: cw %u %u %u / %u %u %u, ccw %u %u %u / %u %u %u", Cw[0], Cw[1], Cw[2],
       Cw[3], Cw[4], Cw[5], Dst[0], Dst[1], Dst[2], Dst[3], Dst[4], Dst[5]);
  Expect ("jpege-rotate", Ok);
}

static void
TestJpegeFloor (void)
{
  int Ok;

  /* 图样 A：任一组合任一平面 45.0（上限），RGB 的亮度 44.0。 */
  Ok = (VpjFloor (VPC_PATTERN_A, 640u, 480u, 50u, 0u, 0) == 45.0) &&
       (VpjFloor (VPC_PATTERN_A, 96u, 32u, 90u, 1u, 0) == 45.0) &&
       (VpjFloor (VPC_PATTERN_A, 1916u, 1076u, 50u, 2u, 0) == 45.0);
  Why ("floor A: Y %.1f Cb %.1f Cr %.1f", VpjFloor (VPC_PATTERN_A, 640u, 480u, 50u, 0u, 0),
       VpjFloor (VPC_PATTERN_A, 96u, 32u, 90u, 1u, 0),
       VpjFloor (VPC_PATTERN_A, 1916u, 1076u, 50u, 2u, 0));
  Expect ("jpege-floor-a", Ok);

  /* 图样 B：1280×720 Q90 为 35.4、32.8、32.8；96×32 Q50 为 22.1、20.3、19.7。 */
  Ok = (VpjFloor (VPC_PATTERN_B, 1280u, 720u, 90u, 0u, 0) == 35.4) &&
       (VpjFloor (VPC_PATTERN_B, 1280u, 720u, 90u, 1u, 0) == 32.8) &&
       (VpjFloor (VPC_PATTERN_B, 1280u, 720u, 90u, 2u, 0) == 32.8) &&
       (VpjFloor (VPC_PATTERN_B, 96u, 32u, 50u, 0u, 0) == 22.1) &&
       (VpjFloor (VPC_PATTERN_B, 1920u, 1080u, 90u, 1u, 0) == 32.8);
  Why ("floor B 1280x720 Q90: %.1f %.1f %.1f", VpjFloor (VPC_PATTERN_B, 1280u, 720u, 90u, 0u, 0),
       VpjFloor (VPC_PATTERN_B, 1280u, 720u, 90u, 1u, 0),
       VpjFloor (VPC_PATTERN_B, 1280u, 720u, 90u, 2u, 0));
  Expect ("jpege-floor-b", Ok);

  /* RGB 的亮度：图样 B 640×480 Q90 为 34.4（YUV 下限 35.4 再减 1.0），图样 A 为 44.0；色度不判。 */
  Ok = (VpjFloor (VPC_PATTERN_B, 640u, 480u, 90u, 0u, 1) == 34.4) &&
       (VpjFloor (VPC_PATTERN_A, 640u, 480u, 50u, 0u, 1) == 44.0) &&
       (VpjFloor (VPC_PATTERN_B, 640u, 480u, 90u, 1u, 1) < 0.0) &&
       (VpjFloor (VPC_PATTERN_A, 640u, 480u, 50u, 2u, 1) < 0.0);
  Why ("floor rgb: B %.1f A %.1f, chroma B %.1f", VpjFloor (VPC_PATTERN_B, 640u, 480u, 90u, 0u, 1),
       VpjFloor (VPC_PATTERN_A, 640u, 480u, 50u, 0u, 1),
       VpjFloor (VPC_PATTERN_B, 640u, 480u, 90u, 1u, 1));
  Expect ("jpege-floor-rgb", Ok);

  /* 表里没有的组合返回负数：图样 B 800×600 Q90 与未定的图样号。 */
  Ok = (VpjFloor (VPC_PATTERN_B, 800u, 600u, 90u, 0u, 0) < 0.0) &&
       (VpjFloor (3u, 640u, 480u, 50u, 0u, 0) < 0.0) &&
       (VpjFloor (VPC_PATTERN_B, 640u, 480u, 75u, 0u, 0) < 0.0);
  Why ("floor none: B 800x600 %.1f, pattern 3 %.1f, Q75 %.1f",
       VpjFloor (VPC_PATTERN_B, 800u, 600u, 90u, 0u, 0), VpjFloor (3u, 640u, 480u, 50u, 0u, 0),
       VpjFloor (VPC_PATTERN_B, 640u, 480u, 75u, 0u, 0));
  Expect ("jpege-floor-none", Ok);
}

static void
TestJpegeMarkers (void)
{
  uint8_t     Stream[128u];
  VPJ_MARKERS Mk;
  size_t      n;
  int         Ok;
  static const uint8_t k_dataStuff[]  = { 0x12u, 0x34u, 0xFFu, 0x00u, 0x56u };
  static const uint8_t k_dataRst[]    = { 0x12u, 0x34u, 0xFFu, 0xD0u, 0xABu, 0xFFu, 0xD1u, 0xCDu };
  static const uint8_t k_dataRstBad[] = { 0x12u, 0x34u, 0xFFu, 0xD1u, 0x56u };
  static const uint8_t k_dataDht[]    = { 0x12u, 0x34u, 0xFFu, 0xC4u, 0x56u };
  static const uint8_t k_dataFill[]   = { 0x12u, 0x34u, 0xFFu };

  /* 最小合法流：Ok、W 16、H 16、Rst 0、Dri 0。 */
  n  = JpjBuild (Stream, sizeof (Stream), k_jpjHead, sizeof (k_jpjHead), k_dataStuff,
                 sizeof (k_dataStuff), 1);
  Ok = (VpjMarkers (Stream, n, &Mk) == 1) && (Mk.Ok == 1) && (Mk.W == 16u) && (Mk.H == 16u) &&
       (Mk.Rst == 0u) && (Mk.Dri == 0u) && (Mk.Fill == 0u) && (Mk.EoiAt == n - 2u);
  Why ("min: ok=%d why=\"%s\" w=%u h=%u eoi=%u", Mk.Ok, Mk.Why, Mk.W, Mk.H, (unsigned)Mk.EoiAt);
  Expect ("jpege-markers-min", Ok);

  /* 同一头加 DRI 4，数据里有 RST0、RST1：Ok、Rst 2、Dri 4。 */
  n  = JpjBuild (Stream, sizeof (Stream), k_jpjHeadDri, sizeof (k_jpjHeadDri), k_dataRst,
                 sizeof (k_dataRst), 1);
  Ok = (VpjMarkers (Stream, n, &Mk) == 1) && (Mk.Ok == 1) && (Mk.Rst == 2u) && (Mk.Dri == 4u);
  Why ("dri: ok=%d why=\"%s\" rst=%u dri=%u", Mk.Ok, Mk.Why, Mk.Rst, Mk.Dri);
  Expect ("jpege-markers-dri", Ok);

  /* 数据里先出现 RST1：不合格，Why 写期望的 RST0、found RST1 与偏移 53。 */
  n  = JpjBuild (Stream, sizeof (Stream), k_jpjHead, sizeof (k_jpjHead), k_dataRstBad,
                 sizeof (k_dataRstBad), 1);
  Ok = (VpjMarkers (Stream, n, &Mk) == 0) && (Mk.Ok == 0) &&
       (strstr (Mk.Why, "RST0") != NULL) && (strstr (Mk.Why, "RST1") != NULL) &&
       (strstr (Mk.Why, "offset 53") != NULL);
  Why ("rst order: why=\"%s\"", Mk.Why);
  Expect ("jpege-markers-rst-order", Ok);

  /* 缺 EOI：不合格。 */
  n  = JpjBuild (Stream, sizeof (Stream), k_jpjHead, sizeof (k_jpjHead), k_dataStuff,
                 sizeof (k_dataStuff), 0);
  Ok = (VpjMarkers (Stream, n, &Mk) == 0) && (Mk.EoiAt == 0u);
  Why ("no eoi: why=\"%s\"", Mk.Why);
  Expect ("jpege-markers-no-eoi", Ok);

  /* EOI 之后多 00 00：不合格，Why 写"2 byte(s) after EOI"。 */
  n  = JpjBuild (Stream, sizeof (Stream), k_jpjHead, sizeof (k_jpjHead), k_dataStuff,
                 sizeof (k_dataStuff), 1);
  Stream[n++] = 0x00u;
  Stream[n++] = 0x00u;
  Ok = (VpjMarkers (Stream, n, &Mk) == 0) && (strstr (Mk.Why, "2 byte(s) after EOI") != NULL);
  Why ("after eoi: why=\"%s\"", Mk.Why);
  Expect ("jpege-markers-after-eoi", Ok);

  /* 数据里出现 FF C4：不合格，Why 写标记与偏移 53。 */
  n  = JpjBuild (Stream, sizeof (Stream), k_jpjHead, sizeof (k_jpjHead), k_dataDht,
                 sizeof (k_dataDht), 1);
  Ok = (VpjMarkers (Stream, n, &Mk) == 0) && (strstr (Mk.Why, "0xC4") != NULL) &&
       (strstr (Mk.Why, "offset 53") != NULL);
  Why ("dht in data: why=\"%s\"", Mk.Why);
  Expect ("jpege-markers-bad-data", Ok);

  /* EOI 之前一个 FF 填充（FF FF D9）：Ok、Fill 1。 */
  n  = JpjBuild (Stream, sizeof (Stream), k_jpjHead, sizeof (k_jpjHead), k_dataFill,
                 sizeof (k_dataFill), 1);
  Ok = (VpjMarkers (Stream, n, &Mk) == 1) && (Mk.Ok == 1) && (Mk.Fill == 1u);
  Why ("fill: ok=%d why=\"%s\" fill=%u", Mk.Ok, Mk.Why, Mk.Fill);
  Expect ("jpege-markers-fill", Ok);

  /* SOF0 的采样写成 11 11 11：不合格。 */
  n  = JpjBuild (Stream, sizeof (Stream), k_jpjHeadSof0Bad, sizeof (k_jpjHeadSof0Bad),
                 k_dataStuff, sizeof (k_dataStuff), 1);
  Ok = (VpjMarkers (Stream, n, &Mk) == 0) && (strstr (Mk.Why, "sampling") != NULL);
  Why ("sof0 sampling: why=\"%s\"", Mk.Why);
  Expect ("jpege-markers-sof0", Ok);
}

static void
TestJpegeTail (void)
{
  char    Why2[160];
  uint8_t Part[16];
  int     Ok;

  /* 非末段 k 0：以 FF D0 结尾通过；以 FF D1 结尾不合格；FF D0 后还有 2 字节提示"2 byte(s) after RST0"。 */
  memset (Part, 0x12u, sizeof (Part));
  Part[14u] = 0xFFu;
  Part[15u] = 0xD0u;
  Ok = (VpjPartTail (Part, sizeof (Part), 0u, 0, 1, Why2, sizeof (Why2)) != 0);
  Part[15u] = 0xD1u;
  Ok = Ok && (VpjPartTail (Part, sizeof (Part), 0u, 0, 1, Why2, sizeof (Why2)) == 0);
  Part[12u] = 0xFFu;
  Part[13u] = 0xD0u;
  Part[14u] = 0x00u;
  Part[15u] = 0x00u;
  Ok = Ok && (VpjPartTail (Part, sizeof (Part), 0u, 0, 1, Why2, sizeof (Why2)) == 0) &&
       (strstr (Why2, "2 byte(s) after RST0") != NULL);
  Why ("part tail: last why=\"%s\"", Why2);
  Expect ("jpege-tail-part", Ok);

  /* 末段 HwEoi 1：以 FF D9 结尾通过；以 AE CF 结尾提示 hardware did not write EOI；
     FF D9 后还有 3 字节提示"3 byte(s) after EOI"。 */
  memset (Part, 0x12u, sizeof (Part));
  Part[14u] = 0xFFu;
  Part[15u] = 0xD9u;
  Ok = (VpjPartTail (Part, sizeof (Part), 0u, 1, 1, Why2, sizeof (Why2)) != 0);
  Part[14u] = 0xAEu;
  Part[15u] = 0xCFu;
  Ok = Ok && (VpjPartTail (Part, sizeof (Part), 0u, 1, 1, Why2, sizeof (Why2)) == 0) &&
       (strstr (Why2, "hardware did not write EOI") != NULL);
  Part[11u] = 0xFFu;
  Part[12u] = 0xD9u;
  Part[13u] = 0x00u;
  Part[14u] = 0x00u;
  Part[15u] = 0x00u;
  Ok = Ok && (VpjPartTail (Part, sizeof (Part), 0u, 1, 1, Why2, sizeof (Why2)) == 0) &&
       (strstr (Why2, "3 byte(s) after EOI") != NULL);
  Why ("last tail (hw eoi): last why=\"%s\"", Why2);
  Expect ("jpege-tail-last", Ok);

  /* 末段 HwEoi 0：不以 FF D9 结尾通过。 */
  memset (Part, 0x12u, sizeof (Part));
  Part[14u] = 0xAEu;
  Part[15u] = 0xCFu;
  Ok = (VpjPartTail (Part, sizeof (Part), 0u, 1, 0, Why2, sizeof (Why2)) != 0);
  Why ("last tail (no hw eoi): why=\"%s\"", Why2);
  Expect ("jpege-tail-last-nohw", Ok);
}

static void
TestJpegeCases (void)
{
  VPJ_CASE C;
  char     Name[64];
  char     Name5[64];
  char     Name97[64];
  int      Ok;

  /* 用例表共 98 个，第 0、5、95、96、97 个的名字与字段；越界返回 0。 */
  Ok = (VpjJpegeCaseCount () == 98u) && (VpjJpegeCase (98u, &C) == 0) &&
       (VpjJpegeCase (0u, &C) == 1) && (C.Pattern == VPC_PATTERN_A) && (C.Width == 640u) &&
       (C.Height == 480u) && (C.Q == 50u) && (C.Input == VENC_JPEG_IN_NV12) && (C.Rot == 0u);
  VpjCaseName (&C, Name, sizeof (Name));
  Ok = Ok && (strcmp (Name, "jpege-A-640x480-nv12-q50") == 0);
  VpjJpegeCase (5u, &C);
  VpjCaseName (&C, Name5, sizeof (Name5));
  Ok = Ok && (strcmp (Name5, "jpege-A-640x480-rgba-q50") == 0);
  VpjJpegeCase (95u, &C);
  VpjCaseName (&C, Name, sizeof (Name));
  Ok = Ok && (strcmp (Name, "jpege-B-96x32-rgba-q90") == 0) && (C.Pattern == VPC_PATTERN_B) &&
       (C.Width == 96u) && (C.Height == 32u) && (C.Q == 90u) && (C.Input == VENC_JPEG_IN_RGBA);
  VpjJpegeCase (97u, &C);
  VpjCaseName (&C, Name97, sizeof (Name97));
  Ok = Ok && (strcmp (Name97, "jpege-A-640x480-nv12-q90-rot270") == 0) && (C.Rot == 270u) &&
       (C.Q == 90u);
  VpjJpegeCase (96u, &C);
  VpjCaseName (&C, Name, sizeof (Name));
  Ok = Ok && (strcmp (Name, "jpege-A-640x480-nv12-q90-rot90") == 0) && (C.Rot == 90u);
  Why ("cases: count %u, idx5 \"%s\", idx97 \"%s\"", VpjJpegeCaseCount (), Name5, Name97);
  Expect ("jpege-cases", Ok);
}

static void
TestJpegeLayout (void)
{
  VPJ_LAYOUT L;
  int        Ok;

  VpjCaseLayout (1916u, 1076u, VENC_JPEG_IN_BGRA, &L);
  Ok = (L.Stride == 7680u) && (L.Plane1Offset == 0u) && (L.Plane2Offset == 0u) &&
       (L.Bytes == 7680u * 1088u);
  VpjCaseLayout (640u, 480u, VENC_JPEG_IN_I420, &L);
  Ok = Ok && (L.Stride == 768u) && (L.Plane1Offset == 368640u) && (L.Plane2Offset == 460800u) &&
       (L.Bytes == 552960u);
  VpjCaseLayout (640u, 480u, VENC_JPEG_IN_NV12, &L);
  Ok = Ok && (L.Plane1Offset == 368640u) && (L.Plane2Offset == 0u) && (L.Bytes == 552960u);
  Why ("layout: bgra 1916x1076 stride %u bytes %u; i420 640x480 p1 %u p2 %u bytes %u", 7680u,
       7680u * 1088u, 368640u, 460800u, 552960u);
  Expect ("jpege-layout", Ok);
}

/*
 * 640×480 NV12 Q90 旋转 90°、270° 两例（用例 96、97）的寄存器映像、SOF0 宽高与 480×640 参照平面，
 * 以及开发板实测 PSNR 失败读数与缓冲满结果环读数的判定。
 */
static void
TestJpegeRotAndFloor (void)
{
  VPJ_CASE               Case;
  VPJ_LAYOUT             Lay;
  VENC_JPEG_CFG          Cfg;
  VENC_JPEG_PLAN         Plan;
  VENC_JPEG_IMG          Img;
  VENC_JPEG_ERROR        RErr;
  rkgpu_video_enc_result Res;
  VPJ_MARKERS            Mk;
  uint8_t                Hdr[640u];
  uint8_t               *SrcY  = s_jpjBuf;
  uint8_t               *SrcCb = SrcY + 640u * 480u;
  uint8_t               *SrcCr = SrcCb + 320u * 240u;
  uint8_t               *CwY   = SrcCr + 320u * 240u;
  uint8_t               *CcwY  = CwY + 480u * 640u;
  double                 Psnr[3];
  double                 Floor[3];
  uint32_t               Bytes = 0xFFFFFFFFu;
  uint32_t               R;
  int                    NoFloor = 0;
  int                    Ok      = 1;

  for (R = 0u; R < 2u; R++) {
    uint32_t HdrLen;

    Ok = Ok && (VpjJpegeCase (96u + R, &Case) == 1);
    VpjCaseLayout (Case.Width, Case.Height, Case.Input, &Lay);
    memset (&Cfg, 0, sizeof (Cfg));
    Cfg.Width        = Case.Width;
    Cfg.Height       = Case.Height;
    Cfg.Input        = Case.Input;
    Cfg.Stride       = Lay.Stride;
    Cfg.Plane1Offset = Lay.Plane1Offset;
    Cfg.Plane2Offset = Lay.Plane2Offset;
    Cfg.Rotation     = Case.Rot;
    Cfg.Quality      = Case.Q;
    Cfg.MaxParts     = 1u;
    Ok = Ok && (venc_jpeg_plan (&Cfg, &Plan, NULL) == VENC_JPEG_OK) &&
         (Plan.MbW == 30u) && (Plan.MbH == 40u) && (Plan.Parts == 1u);
    HdrLen = venc_jpeg_header (&Cfg, &Plan, Hdr, Plan.HdrSize);
    Ok     = Ok && (HdrLen == 624u);
    Hdr[HdrLen]      = 0x12u;
    Hdr[HdrLen + 1u] = 0xFFu;
    Hdr[HdrLen + 2u] = 0xD9u;
    Ok = Ok && (VpjMarkers (Hdr, HdrLen + 3u, &Mk) == 1) && (Mk.W == 480u) && (Mk.H == 640u);
    Ok = Ok && (venc_jpeg_img (&Cfg, &Plan, 0u, 0x10000000u, 0x20000270u, Plan.PartCap[0], &Img,
                               NULL) == VENC_JPEG_OK) &&
         (Img.R[0x128u / 4u] == ((R == 0u) ? 0x00000014u : 0x00000018u)) &&
         (Img.R[0x19Cu / 4u] == 0x01E02860u) &&
         (Img.R[0x0F0u / 4u] == 0u);
  }
  VpjRefPlanes (VPC_PATTERN_A, 640u, 480u, VENC_JPEG_IN_NV12, SrcY, SrcCb, SrcCr, NULL);
  VpjRotate (SrcY, 640u, 480u, 1, CwY);
  VpjRotate (SrcY, 640u, 480u, 0, CcwY);
  Ok = Ok && (CwY[479u] == 32u) && (CwY[639u * 480u] == 240u) &&
       (CcwY[639u * 480u] == 32u) && (CcwY[479u] == 240u) &&
       (VpcPsnr (CwY, 480u, CcwY, 480u, 480u, 640u) < 15.0);
  Why ("rot90/rot270: 0x19C=0x%08X sof0=%ux%u cw(479,0)=%u ccw(0,639)=%u",
       Img.R[0x19Cu / 4u], Mk.W, Mk.H, CwY[479u], CcwY[639u * 480u]);
  Expect ("jpege-rot-640x480", Ok);

  /* 开发板实测 PSNR 失败读数 Y 16.12 Cb 14.03 Cr 14.85：平面 0 不过下限时三个 Floor 仍全填为 45.0。 */
  Psnr[0] = 16.12;
  Psnr[1] = 14.03;
  Psnr[2] = 14.85;
  Floor[0] = Floor[1] = Floor[2] = -1.0;
  Ok = (VpjPsnrOk (VPC_PATTERN_A, 640u, 480u, 90u, 0, Psnr, Floor, &NoFloor) == 0) &&
       (NoFloor == 0) && (Floor[0] == 45.0) && (Floor[1] == 45.0) && (Floor[2] == 45.0);
  Ok = Ok && (VpjPsnrOk (VPC_PATTERN_A, 640u, 480u, 90u, 1, Psnr, Floor, &NoFloor) == 0) &&
       (NoFloor == 0) && (Floor[0] == 44.0) && (Floor[1] < 0.0) && (Floor[2] < 0.0);
  Ok = Ok && (VpjPsnrOk (VPC_PATTERN_B, 800u, 600u, 90u, 0, Psnr, Floor, &NoFloor) == 0) &&
       (NoFloor == 1);
  Why ("psnr-ok: floor %.1f %.1f %.1f no_floor %d", Floor[0], Floor[1], Floor[2], NoFloor);
  Expect ("jpege-psnr-ok-floors", Ok);

  /* 开发板实测缓冲满读数：Verdict 1、0x1B4 = 0x00001421、BsBytes 524288，库按 Status 的 bit5 返回 STATUS。 */
  memset (&Res, 0, sizeof (Res));
  memset (&RErr, 0, sizeof (RErr));
  Res.Size    = (uint32_t)sizeof (Res);
  Res.Version = RKGPU_VIDEO_ENC_RESULT_VERSION;
  Res.Verdict = RKGPU_VID_ENC_RD_DONE;
  Res.Status  = 0x00001421u;
  Res.BsBytes = 524288u;
  Res.ReadOk  = 1u;
  Ok = (venc_jpeg_result (&Res, 1u, 65536u, &Bytes, &RErr) == VENC_JPEG_RES_STATUS) &&
       (RErr.Field != NULL) && (strcmp (RErr.Field, "result.status") == 0) &&
       (RErr.Value == 0x00001421u) && (RErr.SubCode == 0x20u) && (Bytes == 0u);
  Why ("bufful result: field=%s val=0x%X sub=0x%X bytes=%u",
       (RErr.Field != NULL) ? RErr.Field : "-", RErr.Value, RErr.SubCode, Bytes);
  Expect ("jpege-bufful-board-result", Ok);
}

/* ---- -selftest 两项 JPEG 的数据头（vencprobe_jpege_data.h） ------------------------------------------------------- */

/* CRC32（反射式，多项式 0xEDB88320）：初值 0xFFFFFFFF、最后取反，与 vencprobe 的 VpCrc32 与
   vencprobe_jpege_gen.py 记下的常量同一算法。 */
static uint32_t
JpjCrc32 (const uint8_t *Data, size_t Bytes)
{
  uint32_t Crc = 0xFFFFFFFFu;
  size_t   I;
  unsigned Bit;

  for (I = 0; I < Bytes; I++) {
    Crc ^= (uint32_t)Data[I];
    for (Bit = 0; Bit < 8u; Bit++) {
      Crc = (Crc >> 1) ^ ((Crc & 1u) ? 0xEDB88320u : 0u);
    }
  }
  return Crc ^ 0xFFFFFFFFu;
}

/* 两项自测码流的数据头：single 是图样 A、Q75、有 APP0、无 DRI（头 624 字节、熵编码段
   一段）；parts3 是图样 B、Q90、无 APP0、DRI 18（头 616 字节、熵编码段三段）。长度的
   期望取自参考脚本 jpege_task_ref.py 第 8 节。 */
typedef struct {
  const char    *Name;
  uint32_t       Parts;
  const uint8_t *Hdr;
  size_t         HdrBytes;
  uint32_t       HdrWant;
  uint32_t       HdrCrcWant;
  const uint8_t *Ecs[3];
  size_t         EcsBytes[3];
  uint32_t       EcsWant[3];
  uint32_t       EcsCrcWant[3];
  uint32_t       WantRst;
  uint32_t       WantDri;
  uint32_t       WantApp0;
} JPJ_TEST_SELF;

static const JPJ_TEST_SELF k_jpjSelf[2] = {
  { "single", 1u, k_vpjSelfSingleHdr, sizeof (k_vpjSelfSingleHdr), 624u,
    VPJ_SELF_SINGLE_HDR_CRC32, { k_vpjSelfSingleEcs }, { sizeof (k_vpjSelfSingleEcs) },
    { 507u, 0u, 0u }, { VPJ_SELF_SINGLE_ECS_CRC32, 0u, 0u }, 0u, 0u, 1u },
  { "parts3", 3u, k_vpjSelfParts3Hdr, sizeof (k_vpjSelfParts3Hdr), 616u,
    VPJ_SELF_PARTS3_HDR_CRC32,
    { k_vpjSelfParts3Ecs0, k_vpjSelfParts3Ecs1, k_vpjSelfParts3Ecs2 },
    { sizeof (k_vpjSelfParts3Ecs0), sizeof (k_vpjSelfParts3Ecs1), sizeof (k_vpjSelfParts3Ecs2) },
    { 4706u, 4863u, 1868u },
    { VPJ_SELF_PARTS3_ECS0_CRC32, VPJ_SELF_PARTS3_ECS1_CRC32, VPJ_SELF_PARTS3_ECS2_CRC32 },
    2u, 18u, 0u },
};

static void
TestJpegeSelfData (void)
{
  static const uint8_t k_eoi[2] = { 0xFFu, 0xD9u };
  uint8_t             *Stream;
  VPJ_MARKERS          Mk;
  char                 TailWhy[160];
  size_t               Off;
  uint32_t             C;
  uint32_t             u;
  int                  Ok;
  int                  TailOk;

  /* 各数组的长度与 CRC32 等于常量（长度期望取自参考脚本第 8 节，CRC32 是生成脚本写下的）。 */
  Ok = 1;
  for (C = 0u; C < 2u; C++) {
    const JPJ_TEST_SELF *Sc = &k_jpjSelf[C];

    Ok = Ok && (Sc->HdrBytes == (size_t)Sc->HdrWant) &&
         (JpjCrc32 (Sc->Hdr, Sc->HdrBytes) == Sc->HdrCrcWant);
    for (u = 0; u < Sc->Parts; u++) {
      Ok = Ok && (Sc->EcsBytes[u] == (size_t)Sc->EcsWant[u]) &&
           (JpjCrc32 (Sc->Ecs[u], Sc->EcsBytes[u]) == Sc->EcsCrcWant[u]);
    }
  }
  Why ("selfdata: single hdr %u/%u crc %08X/%08X, ecs %u/%u crc %08X/%08X",
       (unsigned)sizeof (k_vpjSelfSingleHdr), 624u,
       (unsigned)JpjCrc32 (k_vpjSelfSingleHdr, sizeof (k_vpjSelfSingleHdr)),
       (unsigned)VPJ_SELF_SINGLE_HDR_CRC32, (unsigned)sizeof (k_vpjSelfSingleEcs), 507u,
       (unsigned)JpjCrc32 (k_vpjSelfSingleEcs, sizeof (k_vpjSelfSingleEcs)),
       (unsigned)VPJ_SELF_SINGLE_ECS_CRC32);
  Expect ("jpege-selfdata", Ok);

  /* 头接各段熵编码段、末尾补 EOI（模拟"末段 EOI 由硬件写"）之后经 VpjMarkers 合格；
     parts3 第 0、1 段以 FF D0、FF D1 结尾（VpjPartTail，非末段）。 */
  Stream = (uint8_t *)malloc (20000u);
  Ok = (Stream != NULL);
  for (C = 0u; (C < 2u) && (Ok != 0); C++) {
    const JPJ_TEST_SELF *Sc = &k_jpjSelf[C];

    memcpy (Stream, Sc->Hdr, Sc->HdrBytes);
    Off = Sc->HdrBytes;
    for (u = 0; u < Sc->Parts; u++) {
      memcpy (Stream + Off, Sc->Ecs[u], Sc->EcsBytes[u]);
      Off += Sc->EcsBytes[u];
    }
    memcpy (Stream + Off, k_eoi, sizeof (k_eoi));
    Off += sizeof (k_eoi);
    Ok = (VpjMarkers (Stream, Off, &Mk) == 1) && (Mk.Ok == 1) &&
         (Mk.W == VPJ_SELF_WIDTH) && (Mk.H == VPJ_SELF_HEIGHT) &&
         (Mk.Rst == Sc->WantRst) && (Mk.Dri == Sc->WantDri) && (Mk.App0 == Sc->WantApp0);
    Why ("selfstream %s: ok=%d why=\"%s\" w=%u h=%u rst=%u dri=%u app0=%u", Sc->Name, Mk.Ok, Mk.Why,
         Mk.W, Mk.H, Mk.Rst, Mk.Dri, Mk.App0);
  }
  TailOk = (VpjPartTail (k_vpjSelfParts3Ecs0, sizeof (k_vpjSelfParts3Ecs0), 0u, 0, 1, TailWhy,
                         sizeof (TailWhy)) != 0) &&
           (VpjPartTail (k_vpjSelfParts3Ecs1, sizeof (k_vpjSelfParts3Ecs1), 1u, 0, 1, TailWhy,
                         sizeof (TailWhy)) != 0);
  Why ("selfstream tails: ok=%d why=\"%s\"", TailOk, TailWhy);
  Ok = Ok && TailOk;
  Expect ("jpege-selfstream", Ok);
  free (Stream);
}

/* ---- 单元 3 编码节点的按名查找（vencprobe_kmt.h 的 VpkUnit3NodePick 与 VpkNodeListFormat） --------------------- */

static VPK_NODE_INFO
MakeNodeInfo (uint32_t Ordinal, uint32_t EngineType, const char *Name)
{
  VPK_NODE_INFO N;

  memset (&N, 0, sizeof (N));
  N.Ordinal    = Ordinal;
  N.EngineType = EngineType;
  snprintf (N.Name, sizeof (N.Name), "%s", Name);
  return N;
}

static void
TestUnit3NodePick (void)
{
  VPK_NODE_INFO Nodes[8];
  char          WhyBuf[640];
  char          Small[24];
  uint32_t      Picked = 0u;
  int           Found;
  int           Ok;
  static const char k_wantBoardWhy[] =
    "6 node(s): node 0 3D \"Mali-G610 CSF\", node 1 VIDEO_DECODE \"VDPU381\", "
    "node 2 VIDEO_ENCODE \"VEPU121-0\", node 3 VIDEO_ENCODE \"VEPU121-1\", "
    "node 4 VIDEO_ENCODE \"VEPU121-2\", node 5 VIDEO_ENCODE \"VEPU121-3\"; "
    "no node is named VEPU580 (the H.264/HEVC encoder is not registered, or VideoEnc is off)";

  /* 开发板实测（VideoEnable=1、VideoJpege=1、VideoJpegeCores=0xF、VideoEnc=0）：6 个节点中节点 2～5 为四个 JPEG
     编码核 VEPU121-0～VEPU121-3，没有 VEPU580。查找必须返回 0（未找到），原因串列出全部 6 个节点的序号、类型与名字
     并写明 "no node is named VEPU580"；另核开发板实测的节点 2～5 全报 "VDPU381" 的输入，同样返回未找到。 */
  Nodes[0] = MakeNodeInfo (0u, VPK_ENGINE_TYPE_3D,           "Mali-G610 CSF");
  Nodes[1] = MakeNodeInfo (1u, VPK_ENGINE_TYPE_VIDEO_DECODE, RKG_VID_NODE_NAME_STR_VDPU381);
  Nodes[2] = MakeNodeInfo (2u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_0);
  Nodes[3] = MakeNodeInfo (3u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_1);
  Nodes[4] = MakeNodeInfo (4u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_2);
  Nodes[5] = MakeNodeInfo (5u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_3);
  Found = VpkUnit3NodePick (Nodes, 6u, &Picked, WhyBuf, sizeof (WhyBuf));
  Ok = (Found == 0) && (Picked == VPK_NODE_NONE) && (strcmp (WhyBuf, k_wantBoardWhy) == 0);
  Why ("board jpege-only: found=%d picked=%u why=\"%s\"", Found, (unsigned)Picked, WhyBuf);
  Nodes[2] = MakeNodeInfo (2u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VDPU381);
  Nodes[3] = MakeNodeInfo (3u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VDPU381);
  Nodes[4] = MakeNodeInfo (4u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VDPU381);
  Nodes[5] = MakeNodeInfo (5u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VDPU381);
  Ok = Ok && (VpkUnit3NodePick (Nodes, 6u, &Picked, WhyBuf, sizeof (WhyBuf)) == 0) &&
       (Picked == VPK_NODE_NONE) && (strstr (WhyBuf, "6 node(s): ") != NULL) &&
       (strstr (WhyBuf, "no node is named VEPU580") != NULL);
  Expect ("kmt-node-board-jpege-only", Ok);

  /* 含单元 3 节点 VEPU580：节点 2 为 VEPU580、节点 3～6 为 VEPU121-0～VEPU121-3 时返回节点 2；
     VEPU580 排在四个 VEPU121 节点之后（节点 6）时跳过前面的 VIDEO_ENCODE 节点并准确返回节点 6。 */
  Nodes[0] = MakeNodeInfo (0u, VPK_ENGINE_TYPE_3D,           "Mali-G610 CSF");
  Nodes[1] = MakeNodeInfo (1u, VPK_ENGINE_TYPE_VIDEO_DECODE, RKG_VID_NODE_NAME_STR_VDPU381);
  Nodes[2] = MakeNodeInfo (2u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU580);
  Nodes[3] = MakeNodeInfo (3u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_0);
  Nodes[4] = MakeNodeInfo (4u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_1);
  Nodes[5] = MakeNodeInfo (5u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_2);
  Nodes[6] = MakeNodeInfo (6u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_3);
  Found = VpkUnit3NodePick (Nodes, 7u, &Picked, WhyBuf, sizeof (WhyBuf));
  Ok = (Found == 1) && (Picked == 2u) && (WhyBuf[0] == '\0');
  Nodes[2] = MakeNodeInfo (2u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_0);
  Nodes[3] = MakeNodeInfo (3u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_1);
  Nodes[4] = MakeNodeInfo (4u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_2);
  Nodes[5] = MakeNodeInfo (5u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU121_3);
  Nodes[6] = MakeNodeInfo (6u, VPK_ENGINE_TYPE_VIDEO_ENCODE, RKG_VID_NODE_NAME_STR_VEPU580);
  Found = VpkUnit3NodePick (Nodes, 7u, &Picked, WhyBuf, sizeof (WhyBuf));
  Ok = Ok && (Found == 1) && (Picked == 6u) && (WhyBuf[0] == '\0');
  Why ("vepu580 found: last picked=%u why=\"%s\"", (unsigned)Picked, WhyBuf);
  Expect ("kmt-node-vepu580-found", Ok);

  /* 0 个节点与空指针：返回未找到，原因写明没有任何节点回答 KMTQAITYPE_NODEMETADATA。 */
  Found = VpkUnit3NodePick (Nodes, 0u, &Picked, WhyBuf, sizeof (WhyBuf));
  Ok = (Found == 0) && (Picked == VPK_NODE_NONE) &&
       (strcmp (WhyBuf, "no node answered KMTQAITYPE_NODEMETADATA (the driver reports no engine node)") == 0);
  Found = VpkUnit3NodePick (NULL, 3u, &Picked, WhyBuf, sizeof (WhyBuf));
  Ok = Ok && (Found == 0) && (Picked == VPK_NODE_NONE) &&
       (strstr (WhyBuf, "no node answered KMTQAITYPE_NODEMETADATA") != NULL);
  Why ("empty: found=%d picked=%u why=\"%s\"", Found, (unsigned)Picked, WhyBuf);
  Expect ("kmt-node-empty", Ok);

  /* 名字等于 VEPU580 但引擎类型不是 VIDEO_ENCODE：覆盖 VIDEO_DECODE、SDK 枚举未定类别 OTHER（0）与上界值
     DXGK_ENGINE_TYPE_MAX（10），均返回未找到并写出该节点的序号、实报类型与期望的 VIDEO_ENCODE。 */
  Nodes[0] = MakeNodeInfo (0u, VPK_ENGINE_TYPE_3D,           "Mali-G610 CSF");
  Nodes[1] = MakeNodeInfo (1u, VPK_ENGINE_TYPE_VIDEO_DECODE, RKG_VID_NODE_NAME_STR_VDPU381);
  Nodes[2] = MakeNodeInfo (2u, VPK_ENGINE_TYPE_VIDEO_DECODE, RKG_VID_NODE_NAME_STR_VEPU580);
  Found = VpkUnit3NodePick (Nodes, 3u, &Picked, WhyBuf, sizeof (WhyBuf));
  Ok = (Found == 0) && (Picked == VPK_NODE_NONE) &&
       (strstr (WhyBuf, "node 2 is named VEPU580 but reports engine type 2 (VIDEO_DECODE), want 3 (VIDEO_ENCODE)") !=
        NULL);
  Nodes[1] = MakeNodeInfo (1u, VPK_ENGINE_TYPE_OTHER, RKG_VID_NODE_NAME_STR_VEPU580);
  Ok = Ok && (VpkUnit3NodePick (Nodes, 2u, &Picked, WhyBuf, sizeof (WhyBuf)) == 0) &&
       (Picked == VPK_NODE_NONE) &&
       (strstr (WhyBuf, "node 1 is named VEPU580 but reports engine type 0 (OTHER), want 3 (VIDEO_ENCODE)") != NULL);
  Nodes[1] = MakeNodeInfo (1u, 10u, RKG_VID_NODE_NAME_STR_VEPU580);
  Ok = Ok && (VpkUnit3NodePick (Nodes, 2u, &Picked, WhyBuf, sizeof (WhyBuf)) == 0) &&
       (Picked == VPK_NODE_NONE) &&
       (strstr (WhyBuf, "node 1 is named VEPU580 but reports engine type 10 (?), want 3 (VIDEO_ENCODE)") != NULL);
  Why ("wrong engine: last why=\"%s\"", WhyBuf);
  Expect ("kmt-node-wrong-engine", Ok);

  /* 节点清单格式化在小缓冲上的截断边界：以 NUL 结尾且不越界，0 容量返回空串。 */
  memset (Small, 0x7Fu, sizeof (Small));
  (void)VpkNodeListFormat (Nodes, 3u, Small, sizeof (Small));
  Ok = (Small[sizeof (Small) - 1u] == '\0') && (strlen (Small) == sizeof (Small) - 1u) &&
       (strncmp (Small, "node 0 3D \"Mali-G610 CS", sizeof (Small) - 1u) == 0) &&
       (VpkNodeListFormat (Nodes, 3u, NULL, 0u)[0] == '\0');
  Why ("list trunc: len=%u \"%s\"", (unsigned)strlen (Small), Small);
  Expect ("kmt-node-list-trunc", Ok);
}

/* H.264 长期参考与 MMCO 写表与 POC2 改写：
 * 1) RefMark == NULL 与全零结构写出逐字节相同的写表；
 * 2) L1T1 IDR（long_term_reference_flag=1）写出 0x03C8 = 0x2、0x03C4 = 0；
 * 3) L1T1 P（{idc=2, ltpn=0} + MMCO [4:1, 6:0]）写出 0x03C4 = 0x6、0x03C8 = 0x030000C4、
 *    0x03CC = 0、0x03D0 = 0；
 * 4) 非法 MMCO 计数（>3）按 VENC_H264_BUILD_REJ_FRAME 拒绝。 */
static uint32_t
FindWtabReg (const VENC_WTAB_PRIV *Priv, uint32_t Offset)
{
  uint32_t I;

  for (I = 0u; I < (uint32_t)Priv->Count; I++) {
    if ((uint32_t)Priv->Entry[I].Reg == Offset) {
      return Priv->Entry[I].Value;
    }
  }
  return 0xFFFFFFFFu;
}

static void
TestH264LtrRefMark (void)
{
  static VENC_WTAB_PRIV PrivNull;
  static VENC_WTAB_PRIV PrivZero;
  static VENC_WTAB_PRIV PrivIdr;
  static VENC_WTAB_PRIV PrivP;
  VENC_H264_EXT_PS ExtPs;
  VENC_H264_ENCODE_EXT Enc;
  VENC_H264_LAYOUT Layout;
  VENC_H264_PS PsOut;
  VENC_H264_OUT Out;
  VENC_H264_BUILD_ERROR Err;
  VENC_H264_REFMARK RmZero;
  VENC_H264_REFMARK RmIdr;
  VENC_H264_REFMARK RmP;
  VENC_H264_REFMARK RmBad;
  uint32_t Code;
  uint32_t R3c4, R3c8, R3cc, R3d0;
  int Ok;

  memset (&ExtPs, 0, sizeof (ExtPs));
  ExtPs.Profile = VENC_H264_PROFILE_HIGH;
  ExtPs.PpsId = 0u;
  ExtPs.EntropyCabac = 1u;
  ExtPs.Transform8x8 = 1u;
  ExtPs.Direct8x8 = 1u;
  ExtPs.NumRefIdxL0 = 1u;
  ExtPs.NumRefIdxL1 = 1u;
  ExtPs.PicInitQp = 26u;
  ExtPs.DeblockPresent = 1u;
  ExtPs.Log2MaxFrameNumMinus4 = 4u;
  ExtPs.PocType = 2u;
  ExtPs.Log2MaxPocLsbMinus4 = 5u;

  memset (&Enc, 0, sizeof (Enc));
  Enc.Width = 1280u;
  Enc.Height = 720u;
  Enc.Ps = &ExtPs;
  Enc.FrameType = VENC_H264_FRAME_IDR;
  Enc.Qp = 26u;
  Enc.SrcLuma = 0x10000000u;
  Enc.SrcChroma = 0x10100000u;
  Enc.SrcStride = 1280u;
  Enc.RecnWrite = 0x10400000u;
  Enc.ThumbWrite = 0x10600000u;
  Enc.Stream = 0x10800000u;
  Enc.StreamCap = 0x100000u;
  Enc.Layout = &Layout;
  Enc.PsOut = &PsOut;

  memset (&PrivNull, 0xA5, sizeof (PrivNull));
  Enc.Priv = &PrivNull;
  Enc.RefMark = NULL;
  Code = venc_h264_build_ext (&Enc, &Out, &Err);
  Ok = (Code == VENC_H264_BUILD_OK);

  memset (&RmZero, 0, sizeof (RmZero));
  memset (&PrivZero, 0xA5, sizeof (PrivZero));
  Enc.Priv = &PrivZero;
  Enc.RefMark = &RmZero;
  Code = venc_h264_build_ext (&Enc, &Out, &Err);
  Ok = Ok && (Code == VENC_H264_BUILD_OK) && (memcmp (&PrivNull, &PrivZero, sizeof (PrivNull)) == 0);
  Why ("null vs zero refmark: code=%u cmp=%d", Code, memcmp (&PrivNull, &PrivZero, sizeof (PrivNull)));
  Expect ("h264-ltr-null-zero-identical", Ok);

  memset (&RmIdr, 0, sizeof (RmIdr));
  RmIdr.LongTermReferenceFlag = 1u;
  memset (&PrivIdr, 0, sizeof (PrivIdr));
  Enc.Priv = &PrivIdr;
  Enc.RefMark = &RmIdr;
  Code = venc_h264_build_ext (&Enc, &Out, &Err);
  R3c4 = FindWtabReg (&PrivIdr, VENC_580_REG_SLICE_REF);
  R3c8 = FindWtabReg (&PrivIdr, VENC_580_REG_MARK0);
  Ok = (Code == VENC_H264_BUILD_OK) && (R3c4 == 0u) && (R3c8 == 0x00000002u);
  Why ("ltr idr: code=%u 0x3c4=0x%08x 0x3c8=0x%08x", Code, R3c4, R3c8);
  Expect ("h264-ltr-idr-regs", Ok);

  memset (&RmP, 0, sizeof (RmP));
  RmP.L0Mod.Flag = 1u;
  RmP.L0Mod.Idc = 2u;
  RmP.L0Mod.Num = 0u;
  RmP.Adaptive = 1u;
  RmP.MmcoCount = 2u;
  RmP.Mmco[0].Op = 4u;
  RmP.Mmco[0].Param = 1u;
  RmP.Mmco[1].Op = 6u;
  RmP.Mmco[1].Param = 0u;
  Enc.FrameType = VENC_H264_FRAME_P;
  Enc.FrameNum = 1u;
  Enc.Poc = 2u;
  Enc.RecnRef = 0x10A00000u;
  Enc.ThumbRef = 0x10C00000u;
  memset (&PrivP, 0, sizeof (PrivP));
  Enc.Priv = &PrivP;
  Enc.RefMark = &RmP;
  Code = venc_h264_build_ext (&Enc, &Out, &Err);
  R3c4 = FindWtabReg (&PrivP, VENC_580_REG_SLICE_REF);
  R3c8 = FindWtabReg (&PrivP, VENC_580_REG_MARK0);
  R3cc = FindWtabReg (&PrivP, VENC_580_REG_MARK1);
  R3d0 = FindWtabReg (&PrivP, VENC_580_REG_MARK2);
  Ok = (Code == VENC_H264_BUILD_OK) && (R3c4 == 0x00000006u) && (R3c8 == 0x030000C4u) &&
       (R3cc == 0u) && (R3d0 == 0u);
  Why ("ltr p: code=%u 0x3c4=0x%08x 0x3c8=0x%08x 0x3cc=0x%08x 0x3d0=0x%08x", Code, R3c4, R3c8, R3cc, R3d0);
  Expect ("h264-ltr-p-regs", Ok);

  RmBad = RmP;
  RmBad.MmcoCount = 4u;
  Enc.RefMark = &RmBad;
  Code = venc_h264_build_ext (&Enc, &Out, &Err);
  Ok = (Code == VENC_H264_BUILD_REJ_FRAME) && (Err.Inner == VENC_H264_FRAME_REJ_REFMARK);
  Why ("ltr mmco>3 reject: code=%u inner=%u", Code, Err.Inner);
  Expect ("h264-ltr-mmco-over-reject", Ok);
}

int
main (void)
{
  TestSyntax ("syntax-key-176", VPC_TEST_W, VPC_TEST_H, 0);
  TestSyntax ("syntax-skip-176", VPC_TEST_W, VPC_TEST_H, 1);
  TestSyntax ("syntax-key-1080", 1920u, 1080u, 0);
  TestSyntax ("syntax-skip-1080", 1920u, 1080u, 1);
  TestSyntaxCorruptSps ();
  TestSyntaxCorruptPps ();
  TestSyntaxCorruptSlice ();
  TestSyntaxEmpty ();
  TestPatternA ();
  TestPatternB ();
  TestPsnr ();
  TestMd5Rfc ();
  TestMd5Chunk ();
  TestSegmentPlan ();
  TestPieces ();
  TestExpect ();
  TestGuard ();
  TestRecord ();
  TestLineFind ();
  TestFailRst ();
  TestFaultWait ();
  TestMapState ();
  TestLogTwoChunks ();
  TestLogMinimalDrop ();
  TestRejectFormatWant ();
  TestRealParams ();
  TestLimits ();
  TestH265Geometry ();
  TestH265Plan ();
  TestH265Params ();
  TestH265Vectors ();
  TestH265Rejects ();
  TestH265SliceQp ();
  TestH264IntraHeader ();
  TestH265CraHeader ();
  TestRcConfigs ();
  TestRcParse ();
  TestRcSegment ();
  TestRcSeqA ();
  TestRcCbrBoundary ();
  TestRcPeak ();
  TestRcQpRange ();
  TestRcLowDelayCap ();
  TestRcLowDelayRise ();
  TestRcAtLimits ();
  TestRcTotalLine ();
  TestRcKbpsRounding ();
  TestH265AvgQpBlocks ();
  TestRcQpBoard ();
  TestPsnrFloorB ();
  TestPatternC ();
  TestRcWindow ();
  TestPassDiff ();
  TestInter ();
  TestFillParse ();
  TestRecordH264NoDecode ();
  TestMcPlan ();
  TestMcSeq ();
  TestMcLayout ();
  TestMcPrecheck ();
  TestMcVerdict ();
  TestMcDispatch ();
  TestMcStream ();
  TestMcFault ();
  TestMcFaultRefused ();
  TestMcfLanding ();
  TestMcFaultWin ();
  TestJpegePatternA ();
  TestJpegePatternB ();
  TestJpegeFillYuv ();
  TestJpegeFillRgb ();
  TestJpegeRefRgb ();
  TestJpegePad ();
  TestJpegeRotate ();
  TestJpegeFloor ();
  TestJpegeMarkers ();
  TestJpegeTail ();
  TestJpegeCases ();
  TestJpegeLayout ();
  TestJpegeRotAndFloor ();
  TestJpegeSelfData ();
  TestUnit3NodePick ();
  TestH264LtrRefMark ();

  printf ("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
  return (g_fail == 0) ? 0 : 1;
}

/*
 * vdecprobe_mpegdec.h：MPEG-1/2 与 MPEG-4 Part 2 的直接提交组（-mpeg2、-mpeg1、-mpeg4）与 -dump 的 MPEG 部分，
 * 以及这几组四个开关的登记（解析、用法与分派入口，vdecprobe.c 只调这里的几个函数）。-d3d11legacy 一组有 MPEG 与
 * VP8 两半，开关在 vdecprobe.c 的 D3D11 组表里登记；这里的用法只写它的 MPEG 一半。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 直接提交走 VDPU121 的节点：组开始时按节点元数据的名字（"VDPU121"、引擎类型 VIDEO_DECODE）在节点 1～7 里找
 * 它的节点序，在那个节点上另建一个视频上下文（RKG_VID_CTX_PRIV.Unit = 4），把 A->hContext 换过去，组结束时换回
 * 节点 1 的句柄（与 -av1 换到节点 2 的做法相同）。没有这个节点（Parameters\VideoLegacy 不为 1 或单元没有起来）
 * 时每一段写一行 SKIP 与原因。
 *
 * 每段的解码缓冲：码流块（这一段最长的一幅图像）、一块 4 KiB 的辅助块（量化表放偏移 0：MPEG-1/2 256 字节、
 * MPEG-4 128 字节）、VLM_SURFACES 块原生缓冲（寄存器库的原生布局：行距 = 宏块宽 × 16、色度紧接亮度，大小
 * vcodec_vdpu121_layout 的 FrameSize），MPEG-4 另有一块直接模式运动矢量缓冲（DirectMvSize）。每块都经
 * vdecprobe_dec.h 的 VpdBlockCreate 建（映射、驻留、等分页栅栏、0xE02 核对第一页与护栏页、数据区后一页 0xA5
 * 护栏）。表面表的 128 项里只有前 VLM_SURFACES 项有原生缓冲。
 *
 * 每幅图像（MPEG-4 每个编码的 VOP）一个作业：拷这幅图像的码流到码流块偏移 0 → 第一场与帧图先把当前原生缓冲
 * 填 0xCD → 寄存器库出写表（vcodec_mpeg2_build / vcodec_mpeg4_build）→ 读一次 0xE08 → 提交 → 在视频上下文上
 * 把监视栅栏信号到下一个值并等 CPU 读到（5 秒）→ 读日志与 0xE08。一行 TEST 的判据：
 *   1. 提交返回 STATUS_SUCCESS；
 *   2. 5 秒内等到栅栏；
 *   3. 0xE08 的 VDPU121 一段：LegFail、LegTimeout 不增，LegLast（ISR 判过的 0x4DC 原值）有完成位 bit4、没有
 *      错误位（掩码 0x3160：bit5、6、8、12、13）；
 *   4. 这幅图像完成一帧时（帧图、场对的第二场、编码的 VOP）：原生缓冲的可见区与参照的块样本和都在容差之内
 *      （vdecprobe_mpeg2.h 的 VlmCheck；CRC32 相同时另记逐位相同）；
 *   5. 各块的护栏页不变。
 * 场对的第一场只判 1、2、3、5 四条。跳过的 B（不封闭 GOP 开头没有前向参考）与 N-VOP 不起作业，各写一行 INFO。
 * MPEG-4 的作业成功之后把库出参的 VopType 记到当前表面号（寄存器 136 的 prev_pic_type 读它）。
 *
 * MPEG-1/2 的每幅图像在提交之前另写一行 INFO，内容是写表里交给内核的那几个场寄存器（VlkSubmittedLine：寄存器
 * 57、63、120、131、148、134、135；取写表的条目，不是按入参重算）。一帧超差时再写一行底色审计（VlmFillAudit：
 * 整行还是 0xCD 的行数，按平面与行奇偶分开）——场序、参考场与色度起始行写错时的判读就从这两行来。
 *
 * 一帧在设备上失败（栅栏没到或 0xE08 不符）时先打出驱动为本进程写的 "video: v121 job … failed (" 一行，再等
 * "video: v121 engine reset (…) done:" 一行（上限 10 秒），下一帧不落在复位期间；提交回 0xC01E0200（系统已把设备
 * 置为出错）时这一段停下，下一段之前重建设备与两个上下文。
 *
 * 本文件不是纯逻辑：它用 vdecprobe.c（含原位包含的 vdecprobe_kmt.h、vdecprobe_fault.h）与 vdecprobe_dec.h 的公用函数（VpdBlockCreate、VpdFenceWait、VpdJobLine、
 * VpdGuardCheck、VpdReservation、VpDeviceRebuild、QueryNode、VidSubmit、VideoState、StepRead、LineFind、
 * OneLine、Info、Test），由 vdecprobe.c 在这些定义之后包含。程序不开窗口，屏幕上不绘制任何内容。
 */
#ifndef VDECPROBE_MPEGDEC_H
#define VDECPROBE_MPEGDEC_H

#include "vcodec_vdpu121.h"           /* 原生布局、表面表项 */
#include "vcodec_mpeg2.h"             /* MPEG-1/2 的写表入口 */
#include "vcodec_mpeg4.h"             /* MPEG-4 Part 2 的写表入口 */
#include "vdecprobe_mpeg2.h"          /* MPEG-1/2 的主机侧解析与输出比对 */
#include "vdecprobe_mpeg4.h"          /* MPEG-4 Part 2 的主机侧解析 */
#include "vdecprobe_mpeg2_vectors.h"  /* MPEG-1/2 的五段内置码流与期望值 */
#include "vdecprobe_mpeg4_vectors.h"  /* MPEG-4 的两段内置码流与期望值 */

#define VLK_NODE_LAST      7u            /* 找 VDPU121 节点的最大节点序（节点表最多到 5，留余量） */
#define VLK_AUX_BYTES      4096u         /* 辅助块：量化表放偏移 0，按 64 字节对齐 */
#define VLK_FILL_BYTE      0xCDu         /* 第一场与帧图提交前当前原生缓冲的填充值 */
#define VLK_RESET_WAIT_MS  10000u        /* 失败之后等 VDPU121 复位完成一行的上限 */
#define VLK_BAD_LIST_MAX   400u          /* 第一张超差帧逐个列出的超差块数上限 */
#define VLK_BAD_LIST_BYTES 8192u         /* 那一行的缓冲（每项不超过约 20 字节） */

/* 分配私有数据的标签（低 32 位，只作诊断）：'VL' 与块的用途。 */
#define VLK_LABEL_STREAM   0x564C0001ull
#define VLK_LABEL_AUX      0x564C0002ull
#define VLK_LABEL_NATIVE   0x564C0003ull
#define VLK_LABEL_DIRECTMV 0x564C0004ull

/* 三种解码 profile 一行一个：D3D11 与 DXVA2 同值（SDK um/d3d11.h 的 D3D11_DECODER_PROFILE_MPEG2_VLD、
   _MPEG1_VLD、_MPEG2and1_VLD、_MPEG4PT2_VLD_SIMPLE、_MPEG4PT2_VLD_ADVSIMPLE_NOGMC；um/dxva2api.h 的 DXVA2_ModeMPEG2_VLD）。 */
#define VLK_PROF_MPEG2      0u
#define VLK_PROF_MPEG1      1u
#define VLK_PROF_MPEG2AND1  2u
#define VLK_PROF_MPEG4_SP   3u
#define VLK_PROF_MPEG4_ASP  4u
#define VLK_PROF_COUNT      5u

static const GUID k_vlkProfile[VLK_PROF_COUNT] = {
  { 0xee27417fu, 0x5e28u, 0x4e65u, { 0xbeu, 0xeau, 0x1du, 0x26u, 0xb5u, 0x08u, 0xadu, 0xc9u } },
  { 0x6f3ec719u, 0x3735u, 0x42ccu, { 0x80u, 0x63u, 0x65u, 0xccu, 0x3cu, 0xb3u, 0x66u, 0x16u } },
  { 0x86695f12u, 0x340eu, 0x4f04u, { 0x9fu, 0xd3u, 0x92u, 0x53u, 0xddu, 0x32u, 0x74u, 0x60u } },
  { 0xefd64d74u, 0xc9e8u, 0x41d7u, { 0xa5u, 0xe9u, 0xe9u, 0xb0u, 0xe3u, 0x9fu, 0xa3u, 0x19u } },
  { 0xed418a9fu, 0x010du, 0x4edau, { 0x9au, 0xe3u, 0x9au, 0x65u, 0x35u, 0x8du, 0x8du, 0x2eu } },
};
static const char *const k_vlkProfileName[VLK_PROF_COUNT] = {
  "MPEG2_VLD", "MPEG1_VLD", "MPEG2and1_VLD", "MPEG4PT2_VLD_SIMPLE", "MPEG4PT2_VLD_ADVSIMPLE_NOGMC"
};

/* 一次运行：一段向量按一种模式解。直接提交组与 D3D 两组共用这张表（D3D 一侧按 Profile 建解码器）。 */
#define VLK_KIND_M2   0u
#define VLK_KIND_M4   1u
#define VLK_GROUP_MPEG2 0u
#define VLK_GROUP_MPEG1 1u
#define VLK_GROUP_MPEG4 2u

typedef struct {
  const char *Name;        /* TEST 名的词干 */
  const char *Seg;         /* 向量段名（k_vlm2_segments / k_vlm4_segments 里的 Name） */
  uint32_t    Kind;        /* VLK_KIND_M2 / VLK_KIND_M4 */
  uint32_t    Mode;        /* MPEG-1/2：VCODEC_MPEG2_MODE_* */
  uint32_t    Group;       /* VLK_GROUP_* */
  uint32_t    Profile;     /* VLK_PROF_*：解码器 GUID（直接提交时只决定 Mode） */
} VLK_RUN;

static const VLK_RUN k_vlkRuns[] = {
  { "mpeg2-matrixbench",      "mpeg2-matrixbench", VLK_KIND_M2, VCODEC_MPEG2_MODE_MPEG2, VLK_GROUP_MPEG2, VLK_PROF_MPEG2 },
  { "mpeg2-sony-ct3",         "mpeg2-sony-ct3",    VLK_KIND_M2, VCODEC_MPEG2_MODE_MPEG2, VLK_GROUP_MPEG2, VLK_PROF_MPEG2 },
  { "mpeg2-field",            "mpeg2-field",       VLK_KIND_M2, VCODEC_MPEG2_MODE_MPEG2, VLK_GROUP_MPEG2, VLK_PROF_MPEG2 },
  { "mpeg2-matrixbench-both", "mpeg2-matrixbench", VLK_KIND_M2, VCODEC_MPEG2_MODE_BOTH,  VLK_GROUP_MPEG2,
    VLK_PROF_MPEG2AND1 },
  { "mpeg1-zelda",            "mpeg1-zelda",       VLK_KIND_M2, VCODEC_MPEG2_MODE_MPEG1, VLK_GROUP_MPEG1, VLK_PROF_MPEG1 },
  { "mpeg1-japad",            "mpeg1-japad",       VLK_KIND_M2, VCODEC_MPEG2_MODE_MPEG1, VLK_GROUP_MPEG1, VLK_PROF_MPEG1 },
  { "mpeg1-zelda-both",       "mpeg1-zelda",       VLK_KIND_M2, VCODEC_MPEG2_MODE_BOTH,  VLK_GROUP_MPEG1,
    VLK_PROF_MPEG2AND1 },
  { "mpeg4-demo",             "mpeg4-demo",        VLK_KIND_M4, 0u,                      VLK_GROUP_MPEG4, VLK_PROF_MPEG4_SP },
  { "mpeg4-packed",           "mpeg4-packed",      VLK_KIND_M4, 0u,                      VLK_GROUP_MPEG4, VLK_PROF_MPEG4_ASP },
};
#define VLK_RUN_COUNT ((uint32_t)(sizeof (k_vlkRuns) / sizeof (k_vlkRuns[0])))

static const VLM2_VEC_SEGMENT *
VlkSeg2 (const char *Name)
{
  uint32_t I;

  for (I = 0u; I < VLM2_SEGMENT_COUNT; I++) {
    if (strcmp (k_vlm2_segments[I].Name, Name) == 0) {
      return &k_vlm2_segments[I];
    }
  }
  return NULL;
}

static const VLM4_VEC_SEGMENT *
VlkSeg4 (const char *Name)
{
  uint32_t I;

  for (I = 0u; I < VLM4_SEGMENT_COUNT; I++) {
    if (strcmp (k_vlm4_segments[I].Name, Name) == 0) {
      return &k_vlm4_segments[I];
    }
  }
  return NULL;
}

/* ---- 四个开关：解析、用法与是否给出 ------------------------------------------------------------------------ */

typedef struct {
  int Mpeg2;
  int Mpeg1;
  int Mpeg4;
  int D3d9Mpeg2;
  int D3d9Mpeg1;
  int D3d9Mpeg4;
  int D3d9Vp8;
} VLK_OPTS;

/* 认得的开关置位并回 1；不认得回 0（交给 vdecprobe.c 的其余分支）。 */
static int
VlkParseArg (const char *Arg, VLK_OPTS *O)
{
  if (strcmp (Arg, "-mpeg2") == 0) {
    O->Mpeg2 = 1;
  } else if (strcmp (Arg, "-mpeg1") == 0) {
    O->Mpeg1 = 1;
  } else if (strcmp (Arg, "-mpeg4") == 0) {
    O->Mpeg4 = 1;
  } else if (strcmp (Arg, "-d3d9mpeg2") == 0) {
    O->D3d9Mpeg2 = 1;
  } else if (strcmp (Arg, "-d3d9mpeg1") == 0) {
    O->D3d9Mpeg1 = 1;
  } else if (strcmp (Arg, "-d3d9mpeg4") == 0) {
    O->D3d9Mpeg4 = 1;
  } else if (strcmp (Arg, "-d3d9vp8") == 0) {
    O->D3d9Vp8 = 1;
  } else {
    return 0;
  }
  return 1;
}

static int
VlkAnyKmt (const VLK_OPTS *O)
{
  return ((O->Mpeg2 != 0) || (O->Mpeg1 != 0) || (O->Mpeg4 != 0)) ? 1 : 0;
}

static int
VlkAnyD3d (const VLK_OPTS *O)
{
  return ((O->D3d9Mpeg2 != 0) || (O->D3d9Mpeg1 != 0) || (O->D3d9Mpeg4 != 0) ||
          (O->D3d9Vp8 != 0)) ? 1 : 0;
}

/* 用法里这几组的几行（vdecprobe.c 的 Usage 末尾调用）。 */
static void
VlkUsage (void)
{
  printf("  -mpeg2     MPEG-2 on the VDPU121 node (direct submission): mpeg2-matrixbench, mpeg2-sony-ct3 (field and\n"
         "            frame pictures), mpeg2-field (field pictures) and mpeg2-matrixbench-both (the MPEG2and1_VLD mode);\n"
         "            one TEST per picture; a picture that completes a frame is compared with the reference decoder\n"
         "            (every 16x16 luma and 8x8 chroma block sum within 2 per sample; a matching CRC32 is reported as\n"
         "            bit-exact). Needs Parameters\\VideoLegacy=1 (VDPU121 node) and the D3DKMT preconditions; runs only\n"
         "            when given explicitly\n"
         "  -mpeg1     MPEG-1 on the VDPU121 node: mpeg1-zelda, mpeg1-japad (the two leading B pictures of its open GOP\n"
         "            are skipped) and mpeg1-zelda-both (the MPEG2and1_VLD mode); same criteria as -mpeg2\n"
         "  -mpeg4     MPEG-4 Part 2 on the VDPU121 node: mpeg4-demo (Simple, video packets) and mpeg4-packed (DivX packed\n"
         "            B-frames, B-VOPs and not-coded VOPs, which are not submitted); same criteria as -mpeg2\n"
         "  -d3d11legacy, MPEG half: D3D11 video decode of the MPEG formats (no window, no draw): legacy_profiles\n"
         "            (MPEG2_VLD, MPEG1_VLD, MPEG2and1_VLD, MPEG4PT2_VLD_SIMPLE and MPEG4PT2_VLD_ADVSIMPLE_NOGMC are\n"
         "            reported exactly when VIDEO_STATE names a VDPU121 node) and one d11_<run> per run of -mpeg2,\n"
         "            -mpeg1 and -mpeg4 through the matching profile, judged like the direct submission plus the 0xE08\n"
         "            LegDone/LegFail counters; the VP8 half follows in the same group; runs only when given explicitly\n"
         "  -d3d9mpeg2   DXVA2 decode with DXVA2_ModeMPEG2_VLD of the three MPEG-2 vectors (d9_mpeg2-matrixbench,\n"
         "            d9_mpeg2-sony-ct3, d9_mpeg2-field), same criteria as the MPEG half of -d3d11legacy; runs only when\n"
         "            given explicitly\n"
         "  -d3d9mpeg1   DXVA2 decode with DXVA2_ModeMPEG1_VLD of the two MPEG-1 vectors (d9_mpeg1-zelda,\n"
         "            d9_mpeg1-japad), same criteria as -d3d9mpeg2\n"
         "  -d3d9mpeg4   DXVA2 decode of the two MPEG-4 Part 2 vectors: d9_mpeg4-demo with\n"
         "            DXVA2_ModeMPEG4pt2_VLD_Simple and d9_mpeg4-packed with\n"
         "            DXVA2_ModeMPEG4pt2_VLD_AdvSimple_NoGMC, same criteria as -d3d9mpeg2\n"
         "  -d3d9vp8     DXVA2 decode of the 18 -vp8 vectors (d9_vp8-<segment>, one TEST per segment): the same\n"
         "            per-display-frame MD5 as -vp8 plus the 0xE08 VDPU121 counters; VP8 has no DXVA2 Mode\n"
         "            GUID, the decoder device answers with the VP8_VLD GUID (D3D11_DECODER_PROFILE_VP8_VLD)\n");
}

/* ---- VDPU121 的节点与上下文 -------------------------------------------------------------------------------- */

/* 组开始时留下节点 1 的上下文句柄，组运行期间 A->hContext 指向 VDPU121 的上下文。 */
typedef struct {
  D3DKMT_HANDLE Node1;
  D3DKMT_HANDLE Leg;
  UINT          Node;      /* VDPU121 的节点序；0 = 没有找到 */
} VLK_CTX;

/* 按节点元数据在节点 1～VLK_NODE_LAST 里找 "VDPU121"（引擎类型 VIDEO_DECODE）。找不到时 Why 写查到的节点名。 */
static UINT
VlkFindNode (APP *A, char *Why, size_t Cap)
{
  char Seen[256];
  UINT N;

  Seen[0] = '\0';
  for (N = 1u; N <= VLK_NODE_LAST; N++) {
    char   Name[64];
    UINT   Type = 0u;
    size_t Len = strlen (Seen);

    if (QueryNode (A, N, Name, sizeof (Name), &Type) == 0) {
      break;
    }
    if ((strcmp (Name, RKG_VID_NODE_NAME_STR_VDPU121) == 0) && (Type == (UINT)DXGK_ENGINE_TYPE_VIDEO_DECODE)) {
      return N;
    }
    snprintf (Seen + Len, sizeof (Seen) - Len, "%snode %u \"%s\" type %u", (Len != 0u) ? ", " : "", (unsigned)N, Name,
              (unsigned)Type);
  }
  snprintf (Why, Cap, "no VDPU121 node: the node metadata after node 0 lists %s (set Parameters\\VideoLegacy=1 and "
            "restart the GPU device; the VDPU121 unit must come up)", (Seen[0] != '\0') ? Seen : "no node");
  return 0u;
}

/* 在 Node 上建视频上下文（Unit = 4）。EngineAffinity 先 1，回 INVALID_PARAMETER 时换 0 再试一次，与节点 1 相同。 */
static NTSTATUS
VlkCtxCreate (APP *A, UINT Node, D3DKMT_HANDLE *hOut)
{
  D3DKMT_CREATECONTEXTVIRTUAL Cc;
  RKG_VID_CTX_PRIV            Cp;
  NTSTATUS                    Nt;
  UINT                        Aff = 1u;

  *hOut = 0;
  memset (&Cp, 0, sizeof (Cp));
  Cp.Magic = RKG_VID_CTX_PRIV_MAGIC;
  Cp.Version = RKG_VID_CTX_PRIV_VERSION;
  Cp.Unit = RKG_VID_SUB_UNIT_VDPU121;
  Cp.Flags = RKG_VID_CTX_FLAGS_NONE;
  for (;;) {
    memset (&Cc, 0, sizeof (Cc));
    Cc.hDevice = A->hDevice;
    Cc.NodeOrdinal = Node;
    Cc.EngineAffinity = Aff;
    Cc.Flags.Value = 0;
    Cc.pPrivateDriverData = &Cp;
    Cc.PrivateDriverDataSize = (UINT)sizeof (Cp);
    Cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
    Nt = D3DKMTCreateContextVirtual (&Cc);
    if ((Nt == (NTSTATUS)0xC000000DL) && (Aff == 1u)) {
      Aff = 0u;
      continue;
    }
    break;
  }
  if ((Nt == 0) && (Cc.hContext != 0)) {
    *hOut = Cc.hContext;
  }
  return Nt;
}

/* 组开始：找节点、建上下文、换句柄。回 1 = 可以提交；0 = 不能，Why 写原因，*Fail 为 1 表示判 FAIL（节点在而
   上下文建不出），为 0 表示 SKIP（没有节点）。 */
static int
VlkGroupBegin (APP *A, VLK_CTX *C, char *Why, size_t Cap, int *Fail)
{
  NTSTATUS Nt;

  *Fail = 0;
  C->Node1 = A->hContext;
  C->Leg = 0;
  C->Node = VlkFindNode (A, Why, Cap);
  if (C->Node == 0u) {
    return 0;
  }
  Nt = VlkCtxCreate (A, C->Node, &C->Leg);
  if ((Nt != 0) || (C->Leg == 0)) {
    snprintf (Why, Cap, "D3DKMTCreateContextVirtual on the VDPU121 node %u (unit 4) returned %s, hContext=0x%X (the ddi: "
              "create context line in the driver log names the reason)", (unsigned)C->Node, NtStr (Nt),
              (unsigned)C->Leg);
    *Fail = 1;
    return 0;
  }
  A->hContext = C->Leg;
  Info ("legacy: VDPU121 node %u context 0x%X created (unit 4); node 1 context 0x%X is kept for the end of the group",
        (unsigned)C->Node, (unsigned)C->Leg, (unsigned)C->Node1);
  return 1;
}

static void
VlkGroupEnd (APP *A, VLK_CTX *C)
{
  D3DKMT_DESTROYCONTEXT Dc;

  if (C->Leg != 0) {
    memset (&Dc, 0, sizeof (Dc));
    Dc.hContext = C->Leg;
    (void)D3DKMTDestroyContext (&Dc);
    C->Leg = 0;
  }
  A->hContext = C->Node1;
}

/* 重建设备与两个上下文：拆 VDPU121 的上下文，交 VpDeviceRebuild（只建节点 1 的上下文与命令缓冲），再建 VDPU121 的。 */
static int
VlkRebuild (APP *A, VLK_CTX *C, const char *Tag)
{
  NTSTATUS Nt;

  VlkGroupEnd (A, C);
  if (VpDeviceRebuild (A, Tag) == 0) {
    return 0;
  }
  C->Node1 = A->hContext;
  Nt = VlkCtxCreate (A, C->Node, &C->Leg);
  if ((Nt != 0) || (C->Leg == 0)) {
    Info ("%s: the VDPU121 context could not be created on the new device: nt=%s", Tag, NtStr (Nt));
    return 0;
  }
  A->hContext = C->Leg;
  Info ("%s: the VDPU121 node %u context 0x%X is new", Tag, (unsigned)C->Node, (unsigned)C->Leg);
  return 1;
}

/* ---- 一段的解码缓冲 ------------------------------------------------------------------------------------------- */

typedef struct {
  VPD_BLOCK               Stream;
  VPD_BLOCK               Aux;
  VPD_BLOCK               Native[VLM_SURFACES];
  VPD_BLOCK               DirectMv;
  VCODEC_VDPU121_SURFACE  Surfaces[VCODEC_VDPU121_MAX_SURFACES];
  VCODEC_VDPU121_LAYOUT   Layout;
  VCODEC_MPEG2_STATE      M2;            /* MPEG-1/2 的跨帧量化表状态（库只在成功时更新） */
  uint32_t                Width;         /* 可见宽高 */
  uint32_t                Height;
  uint64_t                ResvStart;
  uint64_t                ResvSize;
  UINT64                  MinAddress;
  D3DKMT_HANDLE           hFence;
  volatile UINT64        *FenceCpu;
  UINT64                  FenceValue;
} VLK_DEC;

static void
VlkDecDestroy (APP *A, VLK_DEC *D)
{
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;
  uint32_t                            I;

  if (D->hFence != 0) {
    memset (&Ds, 0, sizeof (Ds));
    Ds.hSyncObject = D->hFence;
    (void)D3DKMTDestroySynchronizationObject (&Ds);
    D->hFence = 0;
  }
  for (I = 0u; I < VLM_SURFACES; I++) {
    VpdBlockDestroy (A, &D->Native[I]);
  }
  VpdBlockDestroy (A, &D->DirectMv);
  VpdBlockDestroy (A, &D->Aux);
  VpdBlockDestroy (A, &D->Stream);
}

/* 建一段的缓冲。LayoutW、LayoutH 是按宏块取整的帧宽高（寄存器库按同一对数算布局），Width、Height 是可见宽高。 */
static int
VlkDecInit (APP *A, VLK_DEC *D, uint32_t LayoutW, uint32_t LayoutH, uint32_t Width, uint32_t Height,
            uint32_t StreamMax, int Mpeg4, const char *Tag)
{
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  NTSTATUS                            Nt;
  uint32_t                            I;

  memset (D, 0, sizeof (*D));
  D->Width = Width;
  D->Height = Height;
  if (vcodec_vdpu121_layout (LayoutW, LayoutH, &D->Layout) != VCODEC_VDPU121_OK) {
    Info ("%s: vcodec_vdpu121_layout refused %ux%u (48..1920 x 48..1088)", Tag, (unsigned)LayoutW, (unsigned)LayoutH);
    return 0;
  }
  if (VpdReservation (A, &D->ResvStart, &D->ResvSize) == 0) {
    return 0;
  }
  D->MinAddress = (D->ResvSize != 0u) ? (D->ResvStart + D->ResvSize) : VPD_LOW_ADDRESS;
  if (D->MinAddress < VPD_LOW_ADDRESS) {
    D->MinAddress = VPD_LOW_ADDRESS;
  }
  if ((VpdBlockCreate (A, ((uint64_t)StreamMax + 63u) & ~63ull, D->MinAddress, VLK_LABEL_STREAM, &D->Stream,
                       "legacy stream") == 0) ||
      (VpdBlockCreate (A, VLK_AUX_BYTES, D->MinAddress, VLK_LABEL_AUX, &D->Aux, "legacy aux block") == 0)) {
    VlkDecDestroy (A, D);
    return 0;
  }
  if ((Mpeg4 != 0) &&
      (VpdBlockCreate (A, D->Layout.DirectMvSize, D->MinAddress, VLK_LABEL_DIRECTMV, &D->DirectMv,
                       "legacy direct-mode buffer") == 0)) {
    VlkDecDestroy (A, D);
    return 0;
  }
  for (I = 0u; I < VLM_SURFACES; I++) {
    if (VpdBlockCreate (A, D->Layout.FrameSize, D->MinAddress, VLK_LABEL_NATIVE, &D->Native[I],
                        "legacy native buffer") == 0) {
      VlkDecDestroy (A, D);
      return 0;
    }
    D->Surfaces[I].Luma = (uint32_t)D->Native[I].Gpu;
  }
  memset (&Cf, 0, sizeof (Cf));
  Cf.hDevice = A->hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.Value = 0u;
  Cf.Info.MonitoredFence.InitialFenceValue = 0u;
  Cf.Info.MonitoredFence.EngineAffinity = 0u;
  Nt = D3DKMTCreateSynchronizationObject2 (&Cf);
  if ((Nt != 0) || (Cf.hSyncObject == 0) || (Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress == NULL)) {
    Info ("%s: D3DKMTCreateSynchronizationObject2(monitored fence) failed: nt=%s", Tag, NtStr (Nt));
    VlkDecDestroy (A, D);
    return 0;
  }
  D->hFence = Cf.hSyncObject;
  D->FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  vcodec_mpeg2_state_init (&D->M2);
  Info ("%s: layout %ux%u: pitch %u, chroma offset %u, native buffer %u bytes x %u; stream va=0x%llX size=%llu; aux "
        "va=0x%llX; direct-mode va=0x%llX size=%llu", Tag, (unsigned)LayoutW, (unsigned)LayoutH,
        (unsigned)D->Layout.Pitch, (unsigned)D->Layout.ChromaOffset, (unsigned)D->Layout.FrameSize,
        (unsigned)VLM_SURFACES, (unsigned long long)D->Stream.Gpu, (unsigned long long)D->Stream.Bytes,
        (unsigned long long)D->Aux.Gpu, (unsigned long long)D->DirectMv.Gpu, (unsigned long long)D->DirectMv.Bytes);
  for (I = 0u; I < VLM_SURFACES; I++) {
    Info ("%s: native[%u] va=0x%llX", Tag, (unsigned)I, (unsigned long long)D->Native[I].Gpu);
  }
  return 1;
}

/* 原生缓冲 S 的可见区。 */
static void
VlkNativeView (const VLK_DEC *D, uint32_t S, VLM_VIEW *V)
{
  const uint8_t *Base = (const uint8_t *)D->Native[S].Cpu;

  V->Y = Base;
  V->YPitch = D->Layout.Pitch;
  V->Uv = Base + D->Layout.ChromaOffset;
  V->UvPitch = D->Layout.Pitch;
  V->Width = D->Width;
  V->Height = D->Height;
}

/* 给了 -save 的目录时，把比对不在容差之内的一帧按可见区写成 NV12 文件（先 Height 行亮度、每行 Width 字节，再
   (Height+1)/2 行色度、每行按偶数取整的 Width 字节），文件名 <名字>-f<输出帧号>.nv12，供拉回电脑与参照逐样本比。 */
static void
VlkSaveView (const char *Dir, const char *Name, uint32_t Frame, const VLM_VIEW *V)
{
  char     Path[520];
  FILE    *F;
  uint32_t Row;
  uint32_t Cw2 = ((V->Width + 1u) / 2u) * 2u;
  int      Ok = 1;

  if ((Dir == NULL) || (Dir[0] == '\0')) {
    return;
  }
  snprintf (Path, sizeof (Path), "%s\\%s-f%u.nv12", Dir, Name, (unsigned)Frame);
  F = fopen (Path, "wb");
  if (F == NULL) {
    Info ("%s: cannot open %s for the frame outside the tolerance", Name, Path);
    return;
  }
  for (Row = 0u; (Ok != 0) && (Row < V->Height); Row++) {
    Ok = (fwrite (V->Y + (size_t)Row * V->YPitch, 1u, V->Width, F) == V->Width) ? 1 : 0;
  }
  for (Row = 0u; (Ok != 0) && (Row < (V->Height + 1u) / 2u); Row++) {
    Ok = (fwrite (V->Uv + (size_t)Row * V->UvPitch, 1u, Cw2, F) == Cw2) ? 1 : 0;
  }
  if (fclose (F) != 0) {
    Ok = 0;
  }
  Info ("%s: %s %s (%ux%u NV12)", Name, (Ok != 0) ? "the frame outside the tolerance was saved as" : "writing failed:",
        Path, (unsigned)V->Width, (unsigned)V->Height);
}

/* ---- 一个作业 ---------------------------------------------------------------------------------------------- */

/* 一个作业的输入：MPEG-1/2 填 Pic2，MPEG-4 填 Vop4。 */
typedef struct {
  const VLM2_PIC *Pic2;
  const VLM4_VOP *Vop4;
  const uint8_t  *Es;
  uint32_t        Mode;      /* MPEG-1/2：VCODEC_MPEG2_MODE_* */
} VLK_JOB;

/* 判据第三条（vdecprobe_mpeg2.h 的 VlmLegVerdict）：0xE08 两次都读到且有 VDPU121 一段（版本 5 起）。 */
static uint32_t
VlkStateVerdict (const VPD_FRAME_RESULT *R)
{
  int Have = ((R->E08Ok != 0) && (R->Before.Version >= RKGPU_VIDEO_STATE_VERSION_5) &&
              (R->Before.Size >= RKGPU_VIDEO_STATE_SIZE_V5) && (R->After.Version >= RKGPU_VIDEO_STATE_VERSION_5) &&
              (R->After.Size >= RKGPU_VIDEO_STATE_SIZE_V5)) ? 1 : 0;

  return VlmLegVerdict (Have, R->Before.LegDone, R->After.LegDone, R->Before.LegFail, R->After.LegFail,
                        R->Before.LegTimeout, R->After.LegTimeout, R->After.LegLast);
}

/* 写表里某个偏移的下一值；表里没有这一条时回 0（本库每帧发完整的一份，未用到的寄存器写 0）。 */
static uint32_t
VlkSubmitted (const RKG_VID_SUB_PRIV *Sp, uint32_t Reg)
{
  uint32_t I;

  for (I = 0u; I < Sp->Count; I++) {
    if (Sp->Entry[I].Reg == Reg) {
      return Sp->Entry[I].Value;
    }
  }
  return 0u;
}

/* 一幅 MPEG-1/2 图像交给内核的那几个寄存器：寄存器 57（隔行、场结构、顶场、B、inter 五位）、63（输出亮度
   地址，底场加一行）、120（宏块数与场图的场序位 bit5、交替扫描 bit6）、131/148/134/135（四个参考地址）。
   这几个是场图的场序与参考选择落到硬件上的全部去处，判读开发板读数时看的就是这一行的值。

   取的是写表里的条目（内核收到的就是它），不是按入参重算一遍：库没写、被核对层改掉或偏移写错时这里都会露出来。 */
static void
VlkSubmittedLine (const char *Name, const RKG_VID_SUB_PRIV *Sp)
{
  VLM2_FIELD_REGS F;
  char            Txt[320];

  F.R57 = VlkSubmitted (Sp, 57u * 4u);
  F.R63 = VlkSubmitted (Sp, 63u * 4u);
  F.R120 = VlkSubmitted (Sp, 120u * 4u);
  F.R131 = VlkSubmitted (Sp, 131u * 4u);
  F.R148 = VlkSubmitted (Sp, 148u * 4u);
  F.R134 = VlkSubmitted (Sp, 134u * 4u);
  F.R135 = VlkSubmitted (Sp, 135u * 4u);
  Vlm2FieldText (&F, Txt, sizeof (Txt));
  Info ("%s: submitted %s", Name, Txt);
}

/* 库出写表。回 1 = 写好；0 = 库拒绝，原因记进 R（BuildCode、Field、FieldValue）并写一行 INFO。 */
static int
VlkBuild (VLK_DEC *D, const VLK_JOB *J, RKG_VID_SUB_PRIV *Sp, VPD_FRAME_RESULT *R, VCODEC_MPEG4_BUILD_OUT *Bo,
          const char *Name)
{
  uint32_t Rc;
  uint32_t I;

  if (J->Pic2 != NULL) {
    VCODEC_MPEG2_BUILD_IN In;
    VCODEC_MPEG2_ERROR    Err;

    memset (&In, 0, sizeof (In));
    In.Pp = &J->Pic2->Pp;
    In.Qm = &J->Pic2->Qm;
    In.Slices = J->Pic2->Slices;
    In.SliceCount = J->Pic2->SliceCount;
    In.Mode = J->Mode;
    In.StreamGpu = (uint32_t)D->Stream.Gpu;
    In.StreamLength = J->Pic2->StreamBytes;
    In.Surfaces = D->Surfaces;
    In.QtableGpu = (uint32_t)D->Aux.Gpu;
    In.QtableCpu = (uint8_t *)D->Aux.Cpu;
    In.ResvStart = D->ResvStart;
    In.ResvSize = D->ResvSize;
    Rc = vcodec_mpeg2_build (&In, &D->M2, Sp, &Err);
    if (Rc != VCODEC_MPEG2_OK) {
      R->BuildCode = Err.Code;
      R->Field = Err.Field;
      R->FieldValue = Err.Value;
      Info ("%s: vcodec_mpeg2_build refused %s = %u (%s; reg 0x%03X, write-table reason %u)", Name,
            (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value, vcodec_mpeg2_reason_name (Err.Code),
            (unsigned)Err.Reg, (unsigned)Err.SubCode);
      return 0;
    }
    VlkSubmittedLine (Name, Sp);
  } else {
    VCODEC_MPEG4_BUILD_IN In;
    VCODEC_MPEG4_ERROR    Err;

    memset (&In, 0, sizeof (In));
    In.Pp = &J->Vop4->Pp;
    In.Qm = (J->Vop4->HaveQm != 0u) ? &J->Vop4->Qm : NULL;
    In.Slices = &J->Vop4->Slice;
    In.SliceCount = 1u;
    In.StreamGpu = (uint32_t)D->Stream.Gpu;
    In.StreamLength = J->Vop4->VopBytes;
    In.Surfaces = D->Surfaces;
    In.QtableGpu = (uint32_t)D->Aux.Gpu;
    In.QtableCpu = (uint8_t *)D->Aux.Cpu;
    In.DirectMvGpu = (uint32_t)D->DirectMv.Gpu;
    In.ResvStart = D->ResvStart;
    In.ResvSize = D->ResvSize;
    Rc = vcodec_mpeg4_build (&In, Sp, Bo, &Err);
    if (Rc != VCODEC_MPEG4_OK) {
      R->BuildCode = Err.Code;
      R->Field = Err.Field;
      R->FieldValue = Err.Value;
      Info ("%s: vcodec_mpeg4_build refused %s = %u (%s; reg 0x%03X, write-table reason %u)", Name,
            (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value, vcodec_mpeg4_reason_name (Err.Code),
            (unsigned)Err.Reg, (unsigned)Err.SubCode);
      return 0;
    }
  }
  R->Entries = Sp->Count;
  R->AddrEntries = 0u;
  for (I = 0u; I < Sp->Count; I++) {
    if ((Sp->Entry[I].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      R->AddrEntries++;
    }
  }
  return 1;
}

/* 一个作业：拷码流 → 当前原生缓冲先填（第一场与帧图）→ 库出写表 → 0xE08 → 提交 → 信号栅栏并等到 → 读日志与 0xE08
   → 护栏。输出由调用方按期望比。回 1 = 提交、栅栏、0xE08 与护栏四条都满足。 */
static int
VlkFrame (APP *A, VLK_DEC *D, const VLK_JOB *J, VPD_FRAME_RESULT *R, VCODEC_MPEG4_BUILD_OUT *Bo, const char *Name)
{
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  RKG_VID_SUB_PRIV                          Sp;
  NTSTATUS                                  E08Nt = 0;
  int32_t                                   E08Status = 0;
  const uint8_t                            *Src;
  uint32_t                                  Bytes;
  uint32_t                                  Surface;
  int                                       Clear;
  UINT                                      PrivSize = 0u;
  uint32_t                                  I;

  memset (R, 0, sizeof (*R));
  memset (Bo, 0, sizeof (*Bo));
  R->GuardOk = 1;
  R->E08Ok = 1;
  if (J->Pic2 != NULL) {
    Src = J->Es + J->Pic2->StreamOffset;
    Bytes = J->Pic2->StreamBytes;
    Surface = J->Pic2->Surface;
    Clear = (J->Pic2->SecondField == 0u) ? 1 : 0;
  } else {
    Src = J->Es + J->Vop4->VopOffset;
    Bytes = J->Vop4->VopBytes;
    Surface = J->Vop4->Surface;
    Clear = 1;
  }
  if ((Bytes == 0u) || (Bytes > D->Stream.Bytes) || (Surface >= VLM_SURFACES)) {
    R->BuildCode = 0xFFFFu;
    R->Field = (Surface >= VLM_SURFACES) ? "surface" : "stream_bytes";
    R->FieldValue = (Surface >= VLM_SURFACES) ? Surface : Bytes;
    return 0;
  }
  memset (D->Stream.Cpu, 0, (size_t)D->Stream.Bytes);
  memcpy (D->Stream.Cpu, Src, Bytes);
  if (Clear != 0) {
    memset (D->Native[Surface].Cpu, VLK_FILL_BYTE, (size_t)D->Layout.FrameSize);
  }
  memset (D->Aux.Cpu, 0, VLK_AUX_BYTES);
  if (VlkBuild (D, J, &Sp, R, Bo, Name) == 0) {
    return 0;
  }

  if (VideoState (A, &R->Before, &E08Nt, &E08Status) == 0) {
    R->E08Ok = 0;
    R->E08Stage = "before the submission";
    R->E08Nt = E08Nt;
    R->E08Status = E08Status;
  }
  A->StepLen = 0u;
  A->Step[0] = '\0';
  R->SubmitNt = VidSubmit (A, &Sp, VP_CMD_BYTES, &PrivSize);
  R->SubmitOk = (R->SubmitNt == 0) ? 1 : 0;
  if (R->SubmitOk == 0) {
    Info ("%s: the submission returned %s%s; the write table has %u entries and %u of them are addresses", Name,
          NtStr (R->SubmitNt), VpdNtMeaning (R->SubmitNt), (unsigned)R->Entries, (unsigned)R->AddrEntries);
    if (R->SubmitNt == VPD_NT_GPU_EXCEPTION) {
      A->DeviceLost = 1;
    }
    return 0;
  }
  D->FenceValue++;
  R->FenceValue = D->FenceValue;
  memset (&Sg, 0, sizeof (Sg));
  Sg.hContext = A->hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &D->hFence;
  Sg.MonitoredFenceValueArray = &R->FenceValue;
  R->SignalNt = D3DKMTSignalSynchronizationObjectFromGpu (&Sg);
  if (R->SignalNt != 0) {
    Info ("%s: D3DKMTSignalSynchronizationObjectFromGpu(fence %llu) failed: nt=%s", Name,
          (unsigned long long)R->FenceValue, NtStr (R->SignalNt));
  }
  R->FenceOk = VpdFenceWait (A, D->hFence, R->FenceValue, &R->FenceMs);
  (void)StepRead (A);
  if (VideoState (A, &R->After, &E08Nt, &E08Status) == 0) {
    R->E08Ok = 0;
    if (R->E08Stage == NULL) {
      R->E08Stage = "after the submission";
      R->E08Nt = E08Nt;
      R->E08Status = E08Status;
    }
  }
  R->Last = R->After.LegLast;
  VpdJobLine (A, R);
  R->StateOk = (VlkStateVerdict (R) == VLM_LEG_OK) ? 1 : 0;
  R->GuardOk = VpdGuardCheck (&D->Stream, "stream", 0xFFFFFFFFu, R) &
               VpdGuardCheck (&D->Aux, "aux block", 0xFFFFFFFFu, R);
  if (D->DirectMv.hAlloc != 0) {
    R->GuardOk = R->GuardOk & VpdGuardCheck (&D->DirectMv, "direct-mode buffer", 0xFFFFFFFFu, R);
  }
  for (I = 0u; I < VLM_SURFACES; I++) {
    R->GuardOk = R->GuardOk & VpdGuardCheck (&D->Native[I], "native buffer", I, R);
  }
  return (R->FenceOk && R->StateOk && R->GuardOk) ? 1 : 0;
}

/* 一个作业失败之后：打出驱动为本进程写的失败行，再等 VDPU121 的复位完成一行。 */
static void
VlkAfterFailure (APP *A, const char *Name)
{
  DWORD       T0 = GetTickCount ();
  const char *Hit;

  Hit = LineFind (A, A->Step, "video: v121 job ", " failed (", 1);
  if (Hit != NULL) {
    Info ("%s: log: %s", Name, OneLine (Hit));
  }
  for (;;) {
    (void)StepRead (A);
    Hit = LineFind (A, A->Step, "video: v121 engine reset (", " done: ", 0);
    if ((Hit != NULL) || ((GetTickCount () - T0) >= VLK_RESET_WAIT_MS)) {
      break;
    }
    Sleep (VP_POLL_MS);
  }
  if (Hit != NULL) {
    Info ("%s: log: %s (waited %lu ms)", Name, OneLine (Hit), (unsigned long)(GetTickCount () - T0));
  } else {
    Info ("%s: no \"video: v121 engine reset (...) done\" line within %u ms after the failed job: the next job may be "
          "submitted while the unit is still being reset", Name, (unsigned)VLK_RESET_WAIT_MS);
  }
}

/* 一个作业的 INFO 与 TEST 行。ExpCrc 为 NULL 表示这一作业不完成一帧（第一场），不比输出；OutIndex 是完成的输出帧号
   （-save 的文件名用）。 */
static void
VlkReport (APP *A, VLK_DEC *D, const char *Name, int Ok, const VPD_FRAME_RESULT *R, uint32_t Surface,
           const uint32_t *ExpCrc, const uint16_t *ExpSums, uint32_t OutIndex, int *Exact)
{
  char        Why[640];
  char        Txt[400];
  VLM_CHECK   C;
  int         OutOk = 1;

  Txt[0] = '\0';
  if (R->BuildCode != 0u) {
    snprintf (Why, sizeof (Why), "%s = %u was refused before the submission (reason %u)",
              (R->Field != NULL) ? R->Field : "?", (unsigned)R->FieldValue, (unsigned)R->BuildCode);
    Test (Name, 0, Why);
    return;
  }
  Info ("%s: entries=%u addresses=%u; surface %u; fence %llu in %lu ms; LegFail %u->%u LegTimeout %u->%u LegDone %u->%u "
        "LegLast=0x%08X%s%s", Name, (unsigned)R->Entries, (unsigned)R->AddrEntries, (unsigned)Surface,
        (unsigned long long)R->FenceValue, (unsigned long)R->FenceMs, (unsigned)R->Before.LegFail,
        (unsigned)R->After.LegFail, (unsigned)R->Before.LegTimeout, (unsigned)R->After.LegTimeout,
        (unsigned)R->Before.LegDone, (unsigned)R->After.LegDone, (unsigned)R->After.LegLast,
        (R->E08Ok == 0) ? " (0xE08 not read)" : "", VpJobNote (R->JobFound, R->JobSearched));
  if (R->JobFound != 0) {
    Info ("%s: log: job done (%s) in %llu us%s", Name, R->JobVerdict, R->JobUs,
          (R->JobNotExecuted != 0) ? ", not executed" : "");
  }
  if ((Ok != 0) && (ExpCrc != NULL)) {
    VLM_VIEW V;

    VlkNativeView (D, Surface, &V);
    VlmCheck (&V, *ExpCrc, ExpSums, &C);
    VlmCheckText (&C, V.Width, V.Height, *ExpCrc, Txt, sizeof (Txt));
    Info ("%s: %s", Name, Txt);
    OutOk = C.Close;
    if ((Exact != NULL) && (C.Exact != 0)) {
      (*Exact)++;
    }
    if (C.Close == 0) {
      /* 超差时先看一眼底色：整行还是提交前的填充值的行，是这一帧从来没被写过的行（第一场与帧图提交之前整块填
         VLK_FILL_BYTE，第二场不填）。场图的第二场只写自己那些行，写错位置时留下的就是这些行。 */
      VLM_FILL Fill;

      VlmFillAudit (&V, VLK_FILL_BYTE, &Fill);
      if ((Fill.YFillEven + Fill.YFillOdd + Fill.UvFillEven + Fill.UvFillOdd) != 0u) {
        char TxtFill[160];

        VlmFillAuditText (&Fill, TxtFill, sizeof (TxtFill));
        Info ("%s: output frame %u still carries the fill byte 0x%02X on some whole lines: %s", Name,
              (unsigned)OutIndex, (unsigned)VLK_FILL_BYTE, TxtFill);
      }
      VlkSaveView (A->SaveDir, Name, OutIndex, &V);
    }
  }
  if (R->SubmitOk == 0) {
    snprintf (Why, sizeof (Why), "the submission returned %s%s", NtStr (R->SubmitNt), VpdNtMeaning (R->SubmitNt));
  } else if (R->FenceOk == 0) {
    snprintf (Why, sizeof (Why), "fence %llu did not complete within %u ms", (unsigned long long)R->FenceValue,
              (unsigned)VPD_FRAME_MS);
  } else if (R->StateOk == 0) {
    if (R->E08Ok == 0) {
      snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE is not readable %s: nt=%s status=0x%08lX",
                (R->E08Stage != NULL) ? R->E08Stage : "", NtStr (R->E08Nt), (unsigned long)(ULONG)R->E08Status);
    } else {
      snprintf (Why, sizeof (Why), "VDPU121 job state: %s; VIDEO_STATE version %u (%u bytes), LegDone %u->%u "
                "LegFail %u->%u LegTimeout %u->%u LegLast 0x%08X (LegDone rising, done bit 0x10 set and no error bit "
                "of 0x3160 expected)",
                VlmLegVerdictName (VlkStateVerdict (R)), (unsigned)R->After.Version, (unsigned)R->After.Size,
                (unsigned)R->Before.LegDone, (unsigned)R->After.LegDone, (unsigned)R->Before.LegFail,
                (unsigned)R->After.LegFail, (unsigned)R->Before.LegTimeout, (unsigned)R->After.LegTimeout,
                (unsigned)R->After.LegLast);
    }
  } else if (R->GuardOk == 0) {
    snprintf (Why, sizeof (Why), "the guard page of the %s block %u changed at byte %u to 0x%02X (va 0x%llX)",
              (R->GuardBlock != NULL) ? R->GuardBlock : "?", (unsigned)R->GuardIndex, (unsigned)R->GuardByte,
              (unsigned)R->GuardValue, (unsigned long long)R->GuardGpu);
  } else if (OutOk == 0) {
    snprintf (Why, sizeof (Why), "the output is outside the tolerance of the reference: %s", Txt);
  } else {
    Why[0] = '\0';
  }
  Test (Name, ((Ok != 0) && (OutOk != 0)) ? 1 : 0, Why);
}

/* ---- 两种格式的一段 -------------------------------------------------------------------------------------------- */

static VLM2_PIC g_vlkPic2;      /* 一幅 MPEG-1/2 图像（片表约 12 KiB，放静态区） */

/* 先遍历一遍：核对与生成文件的逐图像表一致，取最长的一幅码流与帧的宏块宽高。回 1 = 一致。 */
static int
VlkM2Scan (const VLM2_VEC_SEGMENT *S, uint32_t *StreamMax, uint32_t *MbW, uint32_t *MbH, char *Why, size_t Cap)
{
  VLM2_WALK W;
  uint32_t  N = 0u;
  int       Rc;

  *StreamMax = 0u;
  *MbW = 0u;
  *MbH = 0u;
  Vlm2WalkInit (&W, S->Es, S->EsBytes);
  while ((Rc = Vlm2Next (&W, &g_vlkPic2, Why, Cap)) == 1) {
    const VLM2_VEC_PIC *E = (N < S->Pictures) ? &S->Pics[N] : NULL;

    if ((E == NULL) || (E->Type != g_vlkPic2.Type) || (E->Skip != g_vlkPic2.Skip) ||
        ((uint32_t)E->Surface != (g_vlkPic2.Surface & 0xFFFFu)) ||
        ((uint32_t)E->Fwd != (uint32_t)g_vlkPic2.Pp.wForwardRefPictureIndex) ||
        ((uint32_t)E->Bwd != (uint32_t)g_vlkPic2.Pp.wBackwardRefPictureIndex) ||
        (E->Slices != g_vlkPic2.SliceCount) || (E->First != g_vlkPic2.StreamOffset) ||
        (E->Bytes != g_vlkPic2.StreamBytes) || (S->PicOut[N] != (uint16_t)g_vlkPic2.OutIndex)) {
      snprintf (Why, Cap, "picture %u: the host walk differs from the vector table", (unsigned)N);
      return 0;
    }
    if (g_vlkPic2.StreamBytes > *StreamMax) {
      *StreamMax = g_vlkPic2.StreamBytes;
    }
    *MbW = g_vlkPic2.MbWidth;
    *MbH = g_vlkPic2.MbHeight;
    N++;
  }
  if (Rc < 0) {
    return 0;
  }
  if ((N != S->Pictures) || (W.OutCount != S->Frames)) {
    snprintf (Why, Cap, "the host walk found %u picture(s) and %u frame(s), the vector table has %u and %u", (unsigned)N,
              (unsigned)W.OutCount, (unsigned)S->Pictures, (unsigned)S->Frames);
    return 0;
  }
  return 1;
}

/* MPEG-4 的同一遍。 */
static int
VlkM4Scan (const VLM4_VEC_SEGMENT *S, uint32_t *StreamMax, char *Why, size_t Cap)
{
  VLM4_WALK W;
  VLM4_VOP  V;
  uint32_t  N = 0u;
  int       Rc;

  *StreamMax = 0u;
  Vlm4WalkInit (&W, S->Es, S->EsBytes);
  while ((Rc = Vlm4Next (&W, &V, Why, Cap)) == 1) {
    const VLM4_VEC_VOP *E = (N < S->Vops) ? &S->VopTable[N] : NULL;

    if ((E == NULL) || (E->Type != V.Type) || (E->Coded != V.Coded) || (E->Skip != V.Skip) ||
        ((uint32_t)E->Surface != (V.Surface & 0xFFFFu)) || ((uint32_t)E->Fwd != (uint32_t)V.Pp.wForwardRefPictureIndex) ||
        ((uint32_t)E->Bwd != (uint32_t)V.Pp.wBackwardRefPictureIndex) || (E->Trb != V.Trb) || (E->Trd != V.Trd) ||
        (E->MbBit != V.MbBit) || (E->Off != V.VopOffset) || (E->Bytes != V.VopBytes) ||
        (E->SameAs != (uint16_t)V.SameAs) || (S->PicOut[N] != (uint16_t)V.OutIndex)) {
      snprintf (Why, Cap, "VOP %u: the host walk differs from the vector table", (unsigned)N);
      return 0;
    }
    if (V.VopBytes > *StreamMax) {
      *StreamMax = V.VopBytes;
    }
    N++;
  }
  if (Rc < 0) {
    return 0;
  }
  if ((N != S->Vops) || (W.OutCount != S->Frames)) {
    snprintf (Why, Cap, "the host walk found %u VOP(s) and %u frame(s), the vector table has %u and %u", (unsigned)N,
              (unsigned)W.OutCount, (unsigned)S->Vops, (unsigned)S->Frames);
    return 0;
  }
  return 1;
}

/* 一次运行在 VDPU121 节点上解完。设备在这一段里被置为出错时余下的图像不再提交，回 0 让调用方重建。 */
static int
VlkRunOne (APP *A, const VLK_RUN *Run)
{
  const VLM2_VEC_SEGMENT *S2 = (Run->Kind == VLK_KIND_M2) ? VlkSeg2 (Run->Seg) : NULL;
  const VLM4_VEC_SEGMENT *S4 = (Run->Kind == VLK_KIND_M4) ? VlkSeg4 (Run->Seg) : NULL;
  VLK_DEC                 D;
  char                    Why[400];
  char                    Name[96];
  uint32_t                StreamMax = 0u;
  uint32_t                MbW = 0u;
  uint32_t                MbH = 0u;
  uint32_t                Width;
  uint32_t                Height;
  uint32_t                Blocks;
  uint32_t                Frames;
  int                     Exact = 0;
  int                     Alive = 1;
  int                     Rc;

  if ((S2 == NULL) && (S4 == NULL)) {
    Test (Run->Name, 0, "the vector segment of this run is missing from the generated table");
    return 1;
  }
  Why[0] = '\0';
  if (S2 != NULL) {
    Rc = VlkM2Scan (S2, &StreamMax, &MbW, &MbH, Why, sizeof (Why));
    Width = S2->Width;
    Height = S2->Height;
    Frames = S2->Frames;
  } else {
    Rc = VlkM4Scan (S4, &StreamMax, Why, sizeof (Why));
    Width = S4->Width;
    Height = S4->Height;
    Frames = S4->Frames;
    MbW = (Width + 15u) / 16u;
    MbH = (Height + 15u) / 16u;
  }
  if (Rc == 0) {
    Test (Run->Name, 0, Why);
    return 1;
  }
  Blocks = VlmBlockCount (Width, Height);
  if (VlkDecInit (A, &D, MbW * 16u, MbH * 16u, Width, Height, StreamMax, (S4 != NULL) ? 1 : 0, Run->Name) == 0) {
    Test (Run->Name, 0, "the decode buffers could not be created (see the INFO lines above)");
    return 1;
  }
  if (S2 != NULL) {
    VLM2_WALK W;

    Vlm2WalkInit (&W, S2->Es, S2->EsBytes);
    while ((Alive != 0) && (Vlm2Next (&W, &g_vlkPic2, Why, sizeof (Why)) == 1)) {
      VPD_FRAME_RESULT       R;
      VCODEC_MPEG4_BUILD_OUT Bo;
      VLK_JOB                J;
      int                    Ok;

      snprintf (Name, sizeof (Name), "%s-%u", Run->Name, (unsigned)g_vlkPic2.Index);
      if (g_vlkPic2.Skip != 0u) {
        Info ("%s: %c picture skipped: no forward reference in an open GOP (the reference decoder skips it too)", Name,
              g_vlkPic2.Type);
        continue;
      }
      memset (&J, 0, sizeof (J));
      J.Pic2 = &g_vlkPic2;
      J.Es = S2->Es;
      J.Mode = Run->Mode;
      Info ("%s: %c picture, structure %u%s, surface %u, forward 0x%04X, backward 0x%04X, %u slice(s), %u byte(s)", Name,
            g_vlkPic2.Type, (unsigned)g_vlkPic2.Structure, (g_vlkPic2.SecondField != 0u) ? " (second field)" : "",
            (unsigned)g_vlkPic2.Surface, (unsigned)g_vlkPic2.Pp.wForwardRefPictureIndex,
            (unsigned)g_vlkPic2.Pp.wBackwardRefPictureIndex, (unsigned)g_vlkPic2.SliceCount,
            (unsigned)g_vlkPic2.StreamBytes);
      Ok = VlkFrame (A, &D, &J, &R, &Bo, Name);
      VlkReport (A, &D, Name, Ok, &R, g_vlkPic2.Surface,
                 (g_vlkPic2.Done != 0u) ? &S2->Crc[g_vlkPic2.OutIndex] : NULL,
                 (g_vlkPic2.Done != 0u) ? &S2->Sums[(size_t)g_vlkPic2.OutIndex * Blocks] : NULL, g_vlkPic2.OutIndex,
                 &Exact);
      if ((Ok == 0) && (R.BuildCode == 0u) && (R.SubmitOk != 0)) {
        VlkAfterFailure (A, Name);
      }
      if (A->DeviceLost != 0) {
        Info ("%s: the system put the device into the error state; the rest of %s is not submitted", Name, Run->Name);
        Alive = 0;
      }
    }
  } else {
    VLM4_WALK W;
    VLM4_VOP  V;

    Vlm4WalkInit (&W, S4->Es, S4->EsBytes);
    while ((Alive != 0) && (Vlm4Next (&W, &V, Why, sizeof (Why)) == 1)) {
      VPD_FRAME_RESULT       R;
      VCODEC_MPEG4_BUILD_OUT Bo;
      VLK_JOB                J;
      int                    Ok;

      snprintf (Name, sizeof (Name), "%s-%u", Run->Name, (unsigned)V.Index);
      if (V.Coded == 0u) {
        Info ("%s: not-coded VOP (vop_coded 0): no job; its content is output frame %u (the forward reference); through "
              "the D3D interfaces the front end copies that buffer", Name, (unsigned)V.SameAs);
        continue;
      }
      if (V.Skip != 0u) {
        Info ("%s: B-VOP skipped: no two reference VOPs, or the TRB/TRD order does not hold (the reference decoder skips "
              "it too)", Name);
        continue;
      }
      memset (&J, 0, sizeof (J));
      J.Vop4 = &V;
      J.Es = S4->Es;
      Info ("%s: %c-VOP, surface %u, forward 0x%04X, backward 0x%04X, TRB %u TRD %u, macroblock data at bit %u, %u byte(s)",
            Name, V.Type, (unsigned)V.Surface, (unsigned)V.Pp.wForwardRefPictureIndex,
            (unsigned)V.Pp.wBackwardRefPictureIndex, (unsigned)V.Trb, (unsigned)V.Trd, (unsigned)V.MbBit,
            (unsigned)V.VopBytes);
      Ok = VlkFrame (A, &D, &J, &R, &Bo, Name);
      if ((Ok != 0) || ((R.BuildCode == 0u) && (R.SubmitOk != 0))) {
        D.Surfaces[V.Surface].VopType = Bo.VopType;      /* 提交成功之后记到当前表面号 */
      }
      VlkReport (A, &D, Name, Ok, &R, V.Surface, &S4->Crc[V.OutIndex], &S4->Sums[(size_t)V.OutIndex * Blocks],
                 V.OutIndex, &Exact);
      if ((Ok == 0) && (R.BuildCode == 0u) && (R.SubmitOk != 0)) {
        VlkAfterFailure (A, Name);
      }
      if (A->DeviceLost != 0) {
        Info ("%s: the system put the device into the error state; the rest of %s is not submitted", Name, Run->Name);
        Alive = 0;
      }
    }
  }
  Info ("%s: %d of %u output frame(s) are bit-exact with the reference decoder (CRC32)", Run->Name, Exact,
        (unsigned)Frames);
  VlkDecDestroy (A, &D);
  return Alive;
}

/* 一个直接提交组：Group 是 VLK_GROUP_*，Switch 是开关名（写进 SKIP 的原因）。 */
static void
VlkRunGroup (APP *A, uint32_t Group, const char *Switch)
{
  VLK_CTX  C;
  char     Why[400];
  int      Fail = 0;
  uint32_t I;

  memset (&C, 0, sizeof (C));
  if (VlkGroupBegin (A, &C, Why, sizeof (Why), &Fail) == 0) {
    for (I = 0u; I < VLK_RUN_COUNT; I++) {
      if (k_vlkRuns[I].Group == Group) {
        if (Fail != 0) {
          Test (k_vlkRuns[I].Name, 0, Why);
        } else {
          printf ("TEST %s SKIP  %s: %s\n", k_vlkRuns[I].Name, Switch, Why);
        }
      }
    }
    A->hContext = C.Node1;
    return;
  }
  for (I = 0u; I < VLK_RUN_COUNT; I++) {
    if (k_vlkRuns[I].Group != Group) {
      continue;
    }
    if (A->DeviceLost != 0) {
      if (VlkRebuild (A, &C, k_vlkRuns[I].Name) == 0) {
        Test (k_vlkRuns[I].Name, 0, "the device and the VDPU121 context could not be rebuilt after the device was put "
              "into the error state (see the INFO lines above)");
        continue;
      }
    }
    (void)VlkRunOne (A, &k_vlkRuns[I]);
  }
  VlkGroupEnd (A, &C);
}

/* 直接提交的三组（vdecprobe.c 在前提都过之后调用）。 */
static void
VlkRunKmt (APP *A, const VLK_OPTS *O)
{
  if (O->Mpeg2 != 0) {
    VlkRunGroup (A, VLK_GROUP_MPEG2, "-mpeg2");
  }
  if (O->Mpeg1 != 0) {
    VlkRunGroup (A, VLK_GROUP_MPEG1, "-mpeg1");
  }
  if (O->Mpeg4 != 0) {
    VlkRunGroup (A, VLK_GROUP_MPEG4, "-mpeg4");
  }
}

/* ---- 旧格式的文件码流（-mpeg1、-mpeg2 的 -file） ------------------------------------------------------------- */

/* 一段旧格式码流的累计读数与结论。Ref 为 NULL 表示没有给 -yuvref（这一路只判解出帧来）。FirstBad 是第一张
   超出块和容差的输出帧的序号（没有时 VCF_NO_INDEX），FailWhy 是它那一行的原因；Worst* 记差得最大的那一块。 */
typedef struct {
  VCL_REF   *Ref;
  VCL_HASH  *Hash;
  uint32_t   Frames;        /* 已输出的帧数 */
  uint32_t   Exact;         /* 与参照逐位相同的帧数 */
  uint64_t   Gt2;           /* 偏差大于 2 的样本数（全部帧之和） */
  uint32_t   MaxDiff;       /* 最大偏差（全部帧） */
  uint64_t   TotalBlocks;   /* 比过的块数（全部帧之和） */
  uint64_t   BadBlocks;     /* 超出块和容差的块数（全部帧之和） */
  uint32_t   FirstBad;
  uint32_t   WorstBlock;
  uint32_t   WorstFrame;
  uint64_t   WorstScaled;
  int        HaveWorst;
  int        SaveDone;
  int        Failed;
  char       FailWhy[400];
} VCL_RUN;

/* 一幅图像或一个 VOP 之后的行：与 VlkRunOne 的 VlkReport 同一套五条判据与同一种行形，另加完成一帧时与
   参照的比较（VclCompare）、整段摘要的送帧，以及第一张不在容差之内的帧的两份存盘（输出与参照各一份）。
   Done 为 1 表示这一个解出了一帧，Out 是这一帧的输出序号（只在 Done 为 1 时有意义），Type 是图像或 VOP
   的类型（'B' 表示这一帧按输出次序是 B，走读把它标成不占锚帧的位置）。 */
static void
VlkLegacyFrame (APP *A, VLK_DEC *D, VCL_RUN *Run, uint32_t Surface, const VPD_FRAME_RESULT *R, int Ok,
                uint32_t Out, int Done, char Type, const char *Name)
{
  char      Why[640];
  char      Txt[640];
  char      RefWhy[400];
  VLM_VIEW  V;
  VCL_CMP   Cmp;
  uint8_t   Digest[VPA_MD5_DIGEST_BYTES];
  int       RefOk = 1;
  int       OutOk = 1;

  Why[0] = '\0';
  Txt[0] = '\0';
  RefWhy[0] = '\0';
  if (R->BuildCode != 0u) {
    snprintf (Why, sizeof (Why), "%s = %u was refused before the submission (reason %u)",
              (R->Field != NULL) ? R->Field : "?", (unsigned)R->FieldValue, (unsigned)R->BuildCode);
    Test (Name, 0, Why);
    Run->Failed = 1;
    return;
  }
  Info ("%s: entries=%u addresses=%u; surface %u; fence %llu in %lu ms; LegFail %u->%u LegTimeout %u->%u LegDone "
        "%u->%u LegLast=0x%08X%s%s", Name, (unsigned)R->Entries, (unsigned)R->AddrEntries, (unsigned)Surface,
        (unsigned long long)R->FenceValue, (unsigned long)R->FenceMs, (unsigned)R->Before.LegFail,
        (unsigned)R->After.LegFail, (unsigned)R->Before.LegTimeout, (unsigned)R->After.LegTimeout,
        (unsigned)R->Before.LegDone, (unsigned)R->After.LegDone, (unsigned)R->After.LegLast,
        (R->E08Ok == 0) ? " (0xE08 not read)" : "", VpJobNote (R->JobFound, R->JobSearched));
  if (R->JobFound != 0) {
    Info ("%s: log: job done (%s) in %llu us%s", Name, R->JobVerdict, R->JobUs,
          (R->JobNotExecuted != 0) ? ", not executed" : "");
  }
  if ((Ok != 0) && (Done != 0)) {
    VlkNativeView (D, Surface, &V);
    /* 整段摘要按输出次序送：锚帧的输出比解码晚一帧，VclHashPush 把它留到下一次输出事件。 */
    VclHashPush (Run->Hash, &V, (Type != 'B') ? 1 : 0, Digest);
    if (Run->Ref != NULL) {
      if (VclRefRead (Run->Ref, Out, Why, sizeof (Why)) == 0) {
        RefOk = 0;
        OutOk = 0;
        snprintf (RefWhy, sizeof (RefWhy), "%s", Why);
      } else {
        VLM_VIEW RefView;

        VclRefView (Run->Ref, &RefView);
        VclCompare (&V, &RefView, Run->Ref->Sums, &Cmp);
        Run->Gt2 += Cmp.Gt2;
        Run->Exact += Cmp.BitExact;
        Run->TotalBlocks += Cmp.Check.Blocks;
        Run->BadBlocks += Cmp.Check.BadBlocks;
        if (Cmp.Max > Run->MaxDiff) {
          Run->MaxDiff = Cmp.Max;
        }
        {
          /* 差得最大的那一块：按块内样本的平均差比（与 VlmCheck 挑最差块的口径相同）。 */
          const char *Plane;
          uint32_t    Bx;
          uint32_t    By;
          uint32_t    Samples;
          uint32_t    Diff;
          uint64_t    Scaled;

          VlmBlockWhere (V.Width, V.Height, Cmp.Check.WorstIndex, &Plane, &Bx, &By, &Samples);
          Diff = (Cmp.Check.WorstGot > Cmp.Check.WorstExp) ? (Cmp.Check.WorstGot - Cmp.Check.WorstExp)
                                                          : (Cmp.Check.WorstExp - Cmp.Check.WorstGot);
          Scaled = ((uint64_t)Diff * 256u) / ((Samples != 0u) ? Samples : 1u);
          if ((Run->HaveWorst == 0) || (Scaled > Run->WorstScaled)) {
            Run->WorstScaled = Scaled;
            Run->WorstBlock = Cmp.Check.WorstIndex;
            Run->WorstFrame = Out;
            Run->HaveWorst = 1;
          }
        }
        VlmCheckText (&Cmp.Check, V.Width, V.Height, Cmp.RefCrc, Txt, sizeof (Txt));
        Info ("%s: %s", Name, Txt);
        if (Cmp.Check.Close == 0) {
          OutOk = 0;
          snprintf (RefWhy, sizeof (RefWhy), "the output is outside the tolerance of the reference: %s", Txt);
          if (Run->FirstBad == VCF_NO_INDEX) {
            /* 第一张超差帧：超差的块逐个写一行，电脑上对照参照解码器的宏块类型（判读用）。 */
            static char BadList[VLK_BAD_LIST_BYTES];
            uint32_t    Bad = VlmBadBlockList (&V, Run->Ref->Sums, VLK_BAD_LIST_MAX, BadList, sizeof (BadList));

            Info ("%s: legacy: bad blocks of output frame %u (%u): %s%s", Name, (unsigned)Out, (unsigned)Bad, BadList,
                  (Bad > VLK_BAD_LIST_MAX) ? " ..." : "");
          }
        }
      }
      if (OutOk == 0) {
        if (Run->FirstBad == VCF_NO_INDEX) {
          Run->FirstBad = Out;
          snprintf (Run->FailWhy, sizeof (Run->FailWhy), "%s", RefWhy);
        }
        if ((Run->SaveDone == 0) && (A->SaveDir[0] != '\0')) {
          char     RefName[192];
          VLM_VIEW RefView;

          VlkSaveView (A->SaveDir, Name, Out, &V);
          if (RefOk != 0) {
            VclRefView (Run->Ref, &RefView);
            snprintf (RefName, sizeof (RefName), "%s-ref", Name);
            VlkSaveView (A->SaveDir, RefName, Out, &RefView);
          }
          Run->SaveDone = 1;
        }
      }
    }
    Run->Frames++;
  }
  if (R->SubmitOk == 0) {
    snprintf (Why, sizeof (Why), "the submission returned %s%s", NtStr (R->SubmitNt), VpdNtMeaning (R->SubmitNt));
  } else if (R->FenceOk == 0) {
    snprintf (Why, sizeof (Why), "fence %llu did not complete within %u ms", (unsigned long long)R->FenceValue,
              (unsigned)VPD_FRAME_MS);
  } else if (R->StateOk == 0) {
    if (R->E08Ok == 0) {
      snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE is not readable %s: nt=%s status=0x%08lX",
                (R->E08Stage != NULL) ? R->E08Stage : "", NtStr (R->E08Nt), (unsigned long)(ULONG)R->E08Status);
    } else {
      snprintf (Why, sizeof (Why), "VDPU121 job state: %s; VIDEO_STATE version %u (%u bytes), LegDone %u->%u "
                "LegFail %u->%u LegTimeout %u->%u LegLast 0x%08X (LegDone rising, done bit 0x10 set and no error bit "
                "of 0x3160 expected)",
                VlmLegVerdictName (VlkStateVerdict (R)), (unsigned)R->After.Version, (unsigned)R->After.Size,
                (unsigned)R->Before.LegDone, (unsigned)R->After.LegDone, (unsigned)R->Before.LegFail,
                (unsigned)R->After.LegFail, (unsigned)R->Before.LegTimeout, (unsigned)R->After.LegTimeout,
                (unsigned)R->After.LegLast);
    }
  } else if (R->GuardOk == 0) {
    snprintf (Why, sizeof (Why), "the guard page of the %s block %u changed at byte %u to 0x%02X (va 0x%llX)",
              (R->GuardBlock != NULL) ? R->GuardBlock : "?", (unsigned)R->GuardIndex, (unsigned)R->GuardByte,
              (unsigned)R->GuardValue, (unsigned long long)R->GuardGpu);
  } else if (OutOk == 0) {
    snprintf (Why, sizeof (Why), "%s", (RefWhy[0] != '\0') ? RefWhy : "the reference frame of this output index "
              "was not compared");
  } else {
    Why[0] = '\0';
  }
  if (Why[0] != '\0') {
    Run->Failed = 1;
  }
  Test (Name, ((Ok != 0) && (OutOk != 0)) ? 1 : 0, Why);
}

/* 文件一段开始：找 VDPU121 节点、建它的上下文并换进 A->hContext（VlkGroupBegin，与内置向量的组相同），段末由
   VlkGroupEnd 换回节点 1 的上下文。不换时作业提交在节点 1 的上下文上，驱动按单元号不符拒绝、在节点 1 上按序完成，
   输出缓冲留着提交前的填充值。回 0 = 不能提交：没有节点或上下文建不出，写一条 FAIL 与一行 fail 的 CONF（与 -vp8
   的 -file 同一口径）。 */
static int
VlkFileBegin (APP *A, VLK_CTX *C, const char *SegName, uint32_t Codec)
{
  VCF_CONF Conf;
  char     Why[400];
  int      Fail = 0;

  memset (C, 0, sizeof (*C));
  if (VlkGroupBegin (A, C, Why, sizeof (Why), &Fail) != 0) {
    return 1;
  }
  A->hContext = C->Node1;
  Test (SegName, 0, Why);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = SegName;
  Conf.Codec = Codec;
  Conf.Result = VCF_FAIL;
  Conf.FirstBad = VCF_NO_INDEX;
  Conf.Reason = Why;
  VcfWriteConf (&Conf);
  return 0;
}

/*
 * -mpeg1、-mpeg2 的 -file：一段磁盘上的 MPEG-1/2 基本流。建段由 VcfBuild 做（纯逻辑，不碰设备），这里逐幅
 * 图像按 VlkRunOne 同一套提交、等待与读回解码；每完成一帧与 -yuvref 的参照帧比一次，段末写一行读数 INFO
 * 与一行 CONF。子段换了显示尺寸时重建解码缓冲（表面号从第一个重新算）。
 * Ref 为 NULL 表示没有给参照：这一路只判解出帧来，结论记 decoded。
 */
static void
VlkRunLegacyFile (APP *A, VCF_SEG *Seg, VCL_REF *Ref)
{
  const VCL_M2_SEG *S = &Seg->Mpeg.M2;
  VLK_DEC           D;
  VLK_CTX           Ctx;
  VCL_HASH          Hash;
  VCL_RUN           Run;
  char              Name[192];
  char              Why[640];
  char              Txt[720];
  char              Hex[VPA_MD5_HEX_BYTES];
  char              ConfWhy[640];
  VCF_CONF          Conf;
  const char       *Reason = NULL;
  uint32_t          Result;
  uint32_t          Stop = VCF_PASS;
  int               FailBefore = g_fail;
  int               HaveD = 0;
  int               Alive = 1;
  uint32_t          Sub;

  memset (&Run, 0, sizeof (Run));
  memset (&D, 0, sizeof (D));
  memset (&Conf, 0, sizeof (Conf));
  memset (&Hash, 0, sizeof (Hash));
  Hex[0] = '\0';
  ConfWhy[0] = '\0';
  Why[0] = '\0';
  Run.Ref = Ref;
  Run.Hash = &Hash;
  Run.FirstBad = VCF_NO_INDEX;
  if (VclHashBegin (&Hash, S->Width, S->Height, Why, sizeof (Why)) == 0) {
    /* 摘要的缓冲分配不到：这一段没有结论，照 error 写一行并记一次失败。 */
    Test (S->Name, 0, Why);
    Conf.Name = S->Name;
    Conf.Codec = Seg->Mpeg.C.Codec;
    Conf.Result = VCF_ERROR;
    Conf.FirstBad = VCF_NO_INDEX;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    return;
  }
  if (VlkFileBegin (A, &Ctx, S->Name, Seg->Mpeg.C.Codec) == 0) {
    VclHashFree (&Hash);
    return;
  }

  for (Sub = 0u; (Alive != 0) && (Sub < S->SubSegments); Sub++) {
    const VCL_M2_SUB *SubSeg = &S->Sub[Sub];
    VLM2_WALK         W;
    uint32_t          Seen;

    if (HaveD != 0) {
      VlkDecDestroy (A, &D);
      HaveD = 0;
    }
    if (VlkDecInit (A, &D, SubSeg->MbWidth * 16u, SubSeg->MbHeight * 16u, SubSeg->Width, SubSeg->Height,
                    SubSeg->StreamMax, 0, S->Name) == 0) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the decode buffers of the %ux%u sub-segment could not be created (see "
                "the INFO lines above)", (unsigned)SubSeg->Width, (unsigned)SubSeg->Height);
      Test (S->Name, 0, ConfWhy);
      Stop = VCF_FAIL;
      break;
    }
    HaveD = 1;
    Vlm2WalkInit (&W, S->Es + SubSeg->Start, (uint32_t)(S->EsBytes - SubSeg->Start));
    for (Seen = 0u; (Alive != 0) && (Seen < SubSeg->Pictures); Seen++) {
      const VCL_M2_PIC      *P = &S->Pic[SubSeg->First + Seen];
      VPD_FRAME_RESULT       R;
      VCODEC_MPEG4_BUILD_OUT Bo;
      VLK_JOB                J;
      uint32_t               Out = 0u;
      int                    Ok;
      int                    Rc;

      Rc = Vlm2Next (&W, &g_vlkPic2, Why, sizeof (Why));
      if (Rc != 1) {
        snprintf (ConfWhy, sizeof (ConfWhy), "picture %u: the walk stopped after the segment was built (%s)",
                  (unsigned)(SubSeg->First + Seen), (Rc == 0) ? "the stream ended early" : Why);
        Test (S->Name, 0, ConfWhy);
        Stop = VCF_ERROR;
        Alive = 0;
        break;
      }
      snprintf (Name, sizeof (Name), "%s-%u", S->Name, (unsigned)(SubSeg->First + Seen));
      if (g_vlkPic2.Skip != 0u) {
        Info ("%s: %c picture skipped: no forward reference in an open GOP (the reference decoder skips it too)",
              Name, g_vlkPic2.Type);
        continue;
      }
      if (P->Done != 0u) {
        Out = S->Frame[P->Frame].Out;
      }
      Info ("%s: %c picture, structure %u%s, surface %u, forward 0x%04X, backward 0x%04X, %u slice(s), %u byte(s)",
            Name, g_vlkPic2.Type, (unsigned)g_vlkPic2.Structure,
            (g_vlkPic2.SecondField != 0u) ? " (second field)" : "", (unsigned)g_vlkPic2.Surface,
            (unsigned)g_vlkPic2.Pp.wForwardRefPictureIndex, (unsigned)g_vlkPic2.Pp.wBackwardRefPictureIndex,
            (unsigned)g_vlkPic2.SliceCount, (unsigned)g_vlkPic2.StreamBytes);
      memset (&J, 0, sizeof (J));
      J.Pic2 = &g_vlkPic2;
      J.Es = S->Es + SubSeg->Start;
      J.Mode = (g_vlkPic2.Mpeg1 != 0u) ? VCODEC_MPEG2_MODE_MPEG1 : VCODEC_MPEG2_MODE_MPEG2;
      Ok = VlkFrame (A, &D, &J, &R, &Bo, Name);
      VlkLegacyFrame (A, &D, &Run, g_vlkPic2.Surface, &R, Ok, Out, (P->Done != 0u) ? 1 : 0, g_vlkPic2.Type, Name);
      if ((Ok == 0) && (R.BuildCode == 0u) && (R.SubmitOk != 0)) {
        VlkAfterFailure (A, Name);
      }
      if (A->DeviceLost != 0) {
        Info ("%s: the system put the device into the error state; the rest of %s is not submitted", Name, S->Name);
        Alive = 0;
      }
    }
  }
  if (HaveD != 0) {
    VlkDecDestroy (A, &D);
    HaveD = 0;
  }
  VlkGroupEnd (A, &Ctx);
  VclHashEnd (&Hash, Hex);

  /* 段的读数行：逐位相同的帧数、违例数与最大偏差只记录，判据只有块和一项。 */
  if (Ref != NULL) {
    const char *WorstPlane = "-";
    uint32_t    WorstX = 0u;
    uint32_t    WorstY = 0u;

    if (Run.HaveWorst != 0) {
      uint32_t Samples;

      VlmBlockWhere (S->Width, S->Height, Run.WorstBlock, &WorstPlane, &WorstX, &WorstY, &Samples);
    }
    snprintf (Txt, sizeof (Txt), "%s: legacy: %u of %u frame(s) bit-exact; %llu sample(s) beyond 2 (fluster pixel); "
              "max sample diff %u; %llu of %llu block(s) beyond the tolerance (2 per sample); worst block %s "
              "(%u,%u) frame %s%u", S->Name, (unsigned)Run.Exact, (unsigned)Run.Frames,
              (unsigned long long)Run.Gt2, (unsigned)Run.MaxDiff, (unsigned long long)Run.BadBlocks,
              (unsigned long long)Run.TotalBlocks, WorstPlane, (unsigned)WorstX, (unsigned)WorstY,
              (Run.HaveWorst != 0) ? "" : "-", (unsigned)Run.WorstFrame);
    Info ("%s", Txt);
  }

  if (Stop != VCF_PASS) {
    Result = Stop;
    Reason = (ConfWhy[0] != '\0') ? ConfWhy : ((Why[0] != '\0') ? Why : "the segment did not run to its end");
  } else if (Ref == NULL) {
    Result = (Run.Failed != 0) ? VCF_FAIL : VCF_DECODED;
    Reason = (Run.Failed != 0) ? ((Run.FailWhy[0] != '\0') ? Run.FailWhy : "a frame failed") : NULL;
  } else if (Run.Frames != Ref->Frames) {
    /* 帧数不同一律 fail：first_bad 取较短一侧、原因写两边的帧数，规则在 VclFrameCountVerdict 里。 */
    Result = VclFrameCountVerdict (Run.Frames, Ref->Frames, Ref->Path, Run.FirstBad, &Run.FirstBad, ConfWhy,
                                   sizeof (ConfWhy));
    Reason = ConfWhy;
  } else if (Run.Failed != 0) {
    Result = VCF_FAIL;
    Reason = (Run.FailWhy[0] != '\0') ? Run.FailWhy : "a frame is outside the tolerance of the reference";
  } else {
    Result = VCF_PASS;
    Reason = NULL;
  }
  Conf.Name = S->Name;
  Conf.Codec = Seg->Mpeg.C.Codec;
  Conf.Result = Result;
  Conf.Frames = Run.Frames;
  Conf.HasExpected = (Ref != NULL) ? 1 : 0;
  Conf.Expected = (Ref != NULL) ? Ref->Frames : 0u;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = (Hex[0] != '\0') ? Hex : NULL;
  Conf.ExpectedMd5 = NULL;
  Conf.Reason = Reason;
  VcfWriteConf (&Conf);
  if (((Result == VCF_FAIL) || (Result == VCF_ERROR)) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数不符或建缓冲失败：逐帧的 TEST 都通过了，这里补一条，保证退出码为 1 */
  }
  VclHashFree (&Hash);
}

/*
 * -mpeg4 的 -file：一段磁盘上的 MPEG-4 Part 2 基本流。建段由 VcfBuild 做（纯逻辑，不碰设备），这里逐个
 * VOP 按 VlkRunOne 同一套提交、等待与读回解码；每解出一帧与 -yuvref 的参照帧比一次，段末写一行读数 INFO
 * 与一行 CONF。子段换了显示尺寸时重建解码缓冲（表面号从第一个重新算，与 -mpeg1、-mpeg2 的组织相同）。
 * vop_coded 为 0 的 VOP 与没有两张参考的 B-VOP 不起作业、不占输出序号，各写一行 INFO；前者另在段末计数。
 * Ref 为 NULL 表示没有给参照：这一路只判解出帧来，结论记 decoded。
 */
static void
VlkRunLegacyMpeg4File (APP *A, VCF_SEG *Seg, VCL_REF *Ref)
{
  const VCL_M4_SEG *S = &Seg->Mpeg.M4;
  VLK_DEC           D;
  VLK_CTX           Ctx;
  VCL_HASH          Hash;
  VCL_RUN           Run;
  char              Name[192];
  char              Why[640];
  char              Txt[720];
  char              Hex[VPA_MD5_HEX_BYTES];
  char              ConfWhy[640];
  VCF_CONF          Conf;
  const char       *Reason = NULL;
  uint32_t          Result;
  uint32_t          Stop = VCF_PASS;
  int               FailBefore = g_fail;
  int               HaveD = 0;
  int               Alive = 1;
  uint32_t          Sub;

  memset (&Run, 0, sizeof (Run));
  memset (&D, 0, sizeof (D));
  memset (&Conf, 0, sizeof (Conf));
  memset (&Hash, 0, sizeof (Hash));
  Hex[0] = '\0';
  ConfWhy[0] = '\0';
  Why[0] = '\0';
  Run.Ref = Ref;
  Run.Hash = &Hash;
  Run.FirstBad = VCF_NO_INDEX;
  if (VclHashBegin (&Hash, S->Width, S->Height, Why, sizeof (Why)) == 0) {
    /* 摘要的缓冲分配不到：这一段没有结论，照 error 写一行并记一次失败。 */
    Test (S->Name, 0, Why);
    Conf.Name = S->Name;
    Conf.Codec = VCF_CODEC_MPEG4;
    Conf.Result = VCF_ERROR;
    Conf.FirstBad = VCF_NO_INDEX;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    return;
  }
  if (VlkFileBegin (A, &Ctx, S->Name, VCF_CODEC_MPEG4) == 0) {
    VclHashFree (&Hash);
    return;
  }

  for (Sub = 0u; (Alive != 0) && (Sub < S->SubSegments); Sub++) {
    const VCL_M4_SUB *SubSeg = &S->Sub[Sub];
    VLM4_WALK         W;
    VLM4_VOP          V;
    uint32_t          Seen;

    if (HaveD != 0) {
      VlkDecDestroy (A, &D);
      HaveD = 0;
    }
    if (VlkDecInit (A, &D, SubSeg->MbWidth * 16u, SubSeg->MbHeight * 16u, SubSeg->Width, SubSeg->Height,
                    SubSeg->StreamMax, 1, S->Name) == 0) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the decode buffers of the %ux%u sub-segment could not be created (see "
                "the INFO lines above)", (unsigned)SubSeg->Width, (unsigned)SubSeg->Height);
      Test (S->Name, 0, ConfWhy);
      Stop = VCF_FAIL;
      break;
    }
    HaveD = 1;
    Vlm4WalkInit (&W, S->Es + SubSeg->Start, (uint32_t)(S->EsBytes - SubSeg->Start));
    for (Seen = 0u; (Alive != 0) && (Seen < SubSeg->Vops); Seen++) {
      const VCL_M4_VOP      *P = &S->Vop[SubSeg->First + Seen];
      VPD_FRAME_RESULT       R;
      VCODEC_MPEG4_BUILD_OUT Bo;
      VLK_JOB                J;
      int                    Ok;
      int                    Rc;

      Rc = Vlm4Next (&W, &V, Why, sizeof (Why));
      if (Rc != 1) {
        snprintf (ConfWhy, sizeof (ConfWhy), "VOP %u: the walk stopped after the segment was built (%s)",
                  (unsigned)(SubSeg->First + Seen), (Rc == 0) ? "the stream ended early" : Why);
        Test (S->Name, 0, ConfWhy);
        Stop = VCF_ERROR;
        Alive = 0;
        break;
      }
      snprintf (Name, sizeof (Name), "%s-%u", S->Name, (unsigned)(SubSeg->First + Seen));
      if (P->Coded == 0u) {
        Info ("%s: not-coded VOP (vop_coded 0): no job and no frame (the reference decoder does not output one "
              "either)", Name);
        continue;
      }
      if (P->Skip != 0u) {
        Info ("%s: B-VOP skipped: no two reference VOPs, or the TRB/TRD order does not hold (the reference decoder "
              "skips it too)", Name);
        continue;
      }
      Info ("%s: %c-VOP, surface %u, forward 0x%04X, backward 0x%04X, TRB %u TRD %u, macroblock data at bit %u, "
            "%u byte(s)", Name, P->Type, (unsigned)V.Surface, (unsigned)V.Pp.wForwardRefPictureIndex,
            (unsigned)V.Pp.wBackwardRefPictureIndex, (unsigned)V.Trb, (unsigned)V.Trd, (unsigned)V.MbBit,
            (unsigned)V.VopBytes);
      memset (&J, 0, sizeof (J));
      J.Vop4 = &V;
      J.Es = S->Es + SubSeg->Start;
      Ok = VlkFrame (A, &D, &J, &R, &Bo, Name);
      if ((Ok != 0) || ((R.BuildCode == 0u) && (R.SubmitOk != 0))) {
        D.Surfaces[V.Surface].VopType = Bo.VopType;      /* 提交成功之后记到当前表面号 */
      }
      VlkLegacyFrame (A, &D, &Run, V.Surface, &R, Ok, P->Out, (P->Done != 0u) ? 1 : 0, P->Type, Name);
      if ((Ok == 0) && (R.BuildCode == 0u) && (R.SubmitOk != 0)) {
        VlkAfterFailure (A, Name);
      }
      if (A->DeviceLost != 0) {
        Info ("%s: the system put the device into the error state; the rest of %s is not submitted", Name, S->Name);
        Alive = 0;
      }
    }
  }
  if (HaveD != 0) {
    VlkDecDestroy (A, &D);
    HaveD = 0;
  }
  VlkGroupEnd (A, &Ctx);
  VclHashEnd (&Hash, Hex);

  /* 段的读数行：逐位相同的帧数、违例数与最大偏差只记录，判据只有块和一项。 */
  Info ("%s: legacy: %u VOP(s) in %u sub-segment(s); %u not-coded VOP(s) without a job; %u B-VOP(s) skipped", S->Name,
        (unsigned)S->Vops, (unsigned)S->SubSegments, (unsigned)S->NotCoded, (unsigned)S->Skipped);
  if (Ref != NULL) {
    const char *WorstPlane = "-";
    uint32_t    WorstX = 0u;
    uint32_t    WorstY = 0u;

    if (Run.HaveWorst != 0) {
      uint32_t Samples;

      VlmBlockWhere (S->Width, S->Height, Run.WorstBlock, &WorstPlane, &WorstX, &WorstY, &Samples);
    }
    snprintf (Txt, sizeof (Txt), "%s: legacy: %u of %u frame(s) bit-exact; %llu sample(s) beyond 2 (fluster pixel); "
              "max sample diff %u; %llu of %llu block(s) beyond the tolerance (2 per sample); worst block %s "
              "(%u,%u) frame %s%u", S->Name, (unsigned)Run.Exact, (unsigned)Run.Frames,
              (unsigned long long)Run.Gt2, (unsigned)Run.MaxDiff, (unsigned long long)Run.BadBlocks,
              (unsigned long long)Run.TotalBlocks, WorstPlane, (unsigned)WorstX, (unsigned)WorstY,
              (Run.HaveWorst != 0) ? "" : "-", (unsigned)Run.WorstFrame);
    Info ("%s", Txt);
  }

  if (Stop != VCF_PASS) {
    Result = Stop;
    Reason = (ConfWhy[0] != '\0') ? ConfWhy : ((Why[0] != '\0') ? Why : "the segment did not run to its end");
  } else if (Ref == NULL) {
    Result = (Run.Failed != 0) ? VCF_FAIL : VCF_DECODED;
    Reason = (Run.Failed != 0) ? ((Run.FailWhy[0] != '\0') ? Run.FailWhy : "a frame failed") : NULL;
  } else if (Run.Frames != Ref->Frames) {
    /* 帧数不同一律 fail：first_bad 取较短一侧、原因写两边的帧数，规则在 VclFrameCountVerdict 里。 */
    Result = VclFrameCountVerdict (Run.Frames, Ref->Frames, Ref->Path, Run.FirstBad, &Run.FirstBad, ConfWhy,
                                   sizeof (ConfWhy));
    Reason = ConfWhy;
  } else if (Run.Failed != 0) {
    Result = VCF_FAIL;
    Reason = (Run.FailWhy[0] != '\0') ? Run.FailWhy : "a frame is outside the tolerance of the reference";
  } else {
    Result = VCF_PASS;
    Reason = NULL;
  }
  Conf.Name = S->Name;
  Conf.Codec = VCF_CODEC_MPEG4;
  Conf.Result = Result;
  Conf.Frames = Run.Frames;
  Conf.HasExpected = (Ref != NULL) ? 1 : 0;
  Conf.Expected = (Ref != NULL) ? Ref->Frames : 0u;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = (Hex[0] != '\0') ? Hex : NULL;
  Conf.ExpectedMd5 = NULL;
  Conf.Reason = Reason;
  VcfWriteConf (&Conf);
  if (((Result == VCF_FAIL) || (Result == VCF_ERROR)) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数不符或建缓冲失败：逐帧的 TEST 都通过了，这里补一条，保证退出码为 1 */
  }
  VclHashFree (&Hash);
}

/* ---- -dump 的 MPEG 部分 ---------------------------------------------------------------------------------------- */

/* 假地址：码流 0x20000000、辅助块 0x20100000、原生缓冲从 0x20200000 起每块 4 MiB、直接模式缓冲 0x21200000；
   不建设备、不提交，每幅图像打出主机侧解析的要点与库出的写表（与其余格式的 -dump 同一行形）。 */
#define VLK_DUMP_STREAM    0x20000000u
#define VLK_DUMP_AUX       0x20100000u
#define VLK_DUMP_NATIVE    0x20200000u
#define VLK_DUMP_NATIVE_SZ 0x00400000u
#define VLK_DUMP_DIRECTMV  0x21200000u

/* -mem：量化表的地址寄存器（寄存器 61 的字节偏移）。 */
#define VLK_DUMP_REG_QTABLE 0x0F4u

static void
VlkDumpTable (const char *Seg, uint32_t Index, const RKG_VID_SUB_PRIV *Sp)
{
  uint32_t I;
  uint32_t Addr = 0u;

  for (I = 0u; I < Sp->Count; I++) {
    if ((Sp->Entry[I].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      Addr++;
    }
  }
  printf ("DUMP %s frame %u: entries=%u addresses=%u\n", Seg, (unsigned)Index, (unsigned)Sp->Count, (unsigned)Addr);
  for (I = 0u; I < Sp->Count; I++) {
    printf ("DUMP %s frame %u: entry %u reg=0x%03X flags=0x%04X value=0x%08X\n", Seg, (unsigned)Index, (unsigned)I,
            (unsigned)Sp->Entry[I].Reg, (unsigned)Sp->Entry[I].Flags, (unsigned)Sp->Entry[I].Value);
  }
}

/* -mem 的块图：码流、辅助块（量化表在偏移 0）、四块原生缓冲，MPEG-4 另有直接模式运动矢量缓冲。块的大小
   是交给库的字节数：码流是这一段最长的一幅图像（与直接提交那条路径的码流块同口径），辅助块是量化表的
   长度，原生缓冲是假地址的步长，直接模式缓冲由库的原生布局给出。各块按地址升序，互不重叠。 */
static void
VlkDumpBlocks (const VLK_RUN *Run)
{
  const VLM2_VEC_SEGMENT *S2 = (Run->Kind == VLK_KIND_M2) ? VlkSeg2 (Run->Seg) : NULL;
  const VLM4_VEC_SEGMENT *S4 = (Run->Kind == VLK_KIND_M4) ? VlkSeg4 (Run->Seg) : NULL;
  uint32_t                StreamMax = 0u;
  uint32_t                QTableBytes = 0u;
  uint32_t                DirectMvBytes = 0u;
  uint32_t                DirectMvCode = VCODEC_VDPU121_OK;
  uint32_t                I;

  if (S2 != NULL) {
    for (I = 0u; I < S2->Pictures; I++) {
      if (S2->Pics[I].Bytes > StreamMax) {
        StreamMax = S2->Pics[I].Bytes;
      }
    }
    QTableBytes = VCODEC_MPEG2_QTABLE_SIZE;
  } else if (S4 != NULL) {
    VCODEC_VDPU121_LAYOUT L;

    for (I = 0u; I < S4->Vops; I++) {
      if (S4->VopTable[I].Bytes > StreamMax) {
        StreamMax = S4->VopTable[I].Bytes;
      }
    }
    QTableBytes = VCODEC_MPEG4_QTABLE_SIZE;
    DirectMvCode = vcodec_vdpu121_layout (S4->Width, S4->Height, &L);
    if (DirectMvCode == VCODEC_VDPU121_OK) {
      DirectMvBytes = L.DirectMvSize;
    }
  }
  VpMemMap (Run->Name, "stream", VLK_DUMP_STREAM, StreamMax);
  VpMemMap (Run->Name, "aux", VLK_DUMP_AUX, QTableBytes);
  for (I = 0u; I < VLM_SURFACES; I++) {
    char BlockName[32];

    snprintf (BlockName, sizeof (BlockName), "native[%u]", (unsigned)I);
    VpMemMap (Run->Name, BlockName, VLK_DUMP_NATIVE + I * VLK_DUMP_NATIVE_SZ, VLK_DUMP_NATIVE_SZ);
  }
  if (DirectMvBytes != 0u) {
    VpMemMap (Run->Name, "directmv", VLK_DUMP_DIRECTMV, DirectMvBytes);
  } else if (DirectMvCode != VCODEC_VDPU121_OK) {
    /* 布局被拒：直接模式运动矢量块的大小取不到，块图里没有这一块，而库仍拿到那个地址。 */
    Info ("dump: %s: no directmv block; vcodec_vdpu121_layout refused %ux%u (%s); the library still gets 0x%08X, "
          "which is in no block",
          Run->Name, (unsigned)S4->Width, (unsigned)S4->Height, vcodec_vdpu121_reason_name (DirectMvCode),
          (unsigned)VLK_DUMP_DIRECTMV);
  }
}

/* -mem：一幅图像的量化表。寄存器 0x0F4 指向辅助块，量化表在块内偏移 0；地址为 0 时硬件不读这张表。 */
static void
VlkDumpQTable (const char *Seg, uint32_t Frame, const RKG_VID_SUB_PRIV *Sp, uint32_t Bytes, const uint8_t *Qt)
{
  uint32_t Value = VpMemRegValue (Sp, VLK_DUMP_REG_QTABLE);

  if (Value != 0u) {
    VpMemTable (Seg, Frame, "qtable", VLK_DUMP_REG_QTABLE, Value - VLK_DUMP_AUX, Qt, Bytes);
  }
}

/* 一次运行的 -dump。回 1 = 每幅图像都出了写表。 */
static int
VlkDumpRun (const VLK_RUN *Run, int Mem)
{
  static RKG_VID_SUB_PRIV Sp;
  VCODEC_VDPU121_SURFACE  Surf[VCODEC_VDPU121_MAX_SURFACES];
  uint8_t                 Qt[VCODEC_MPEG2_QTABLE_SIZE];
  const VLM2_VEC_SEGMENT *S2 = (Run->Kind == VLK_KIND_M2) ? VlkSeg2 (Run->Seg) : NULL;
  const VLM4_VEC_SEGMENT *S4 = (Run->Kind == VLK_KIND_M4) ? VlkSeg4 (Run->Seg) : NULL;
  char                    Why[400];
  char                    Name[96];
  uint32_t                I;
  int                     All = 1;

  memset (Surf, 0, sizeof (Surf));
  for (I = 0u; I < VLM_SURFACES; I++) {
    Surf[I].Luma = VLK_DUMP_NATIVE + I * VLK_DUMP_NATIVE_SZ;
  }
  if (Mem != 0) {
    VlkDumpBlocks (Run);
  }
  Why[0] = '\0';
  if (S2 != NULL) {
    VLM2_WALK          W;
    VCODEC_MPEG2_STATE St;
    int                Rc;

    vcodec_mpeg2_state_init (&St);
    Vlm2WalkInit (&W, S2->Es, S2->EsBytes);
    while ((Rc = Vlm2Next (&W, &g_vlkPic2, Why, sizeof (Why))) == 1) {
      const DXVA_PictureParameters *Pp = &g_vlkPic2.Pp;
      VCODEC_MPEG2_BUILD_IN         In;
      VCODEC_MPEG2_ERROR            Err;

      snprintf (Name, sizeof (Name), "dump-%s-%u", Run->Name, (unsigned)g_vlkPic2.Index);
      printf ("DUMP %s frame %u: %c structure=%u second=%u skip=%u surface=0x%04X forward=0x%04X backward=0x%04X mb=%ux%u "
              "fcodes=0x%04X pce=0x%04X mvprec=%u slices=%u bytes=%u\n", Run->Name, (unsigned)g_vlkPic2.Index,
              g_vlkPic2.Type, (unsigned)Pp->bPicStructure, (unsigned)Pp->bSecondField, (unsigned)g_vlkPic2.Skip,
              (unsigned)Pp->wDecodedPictureIndex, (unsigned)Pp->wForwardRefPictureIndex,
              (unsigned)Pp->wBackwardRefPictureIndex, (unsigned)Pp->wPicWidthInMBminus1 + 1u,
              (unsigned)Pp->wPicHeightInMBminus1 + 1u, (unsigned)Pp->wBitstreamFcodes,
              (unsigned)Pp->wBitstreamPCEelements, (unsigned)Pp->bMVprecisionAndChromaRelation,
              (unsigned)g_vlkPic2.SliceCount, (unsigned)g_vlkPic2.StreamBytes);
      if (g_vlkPic2.Skip != 0u) {
        continue;
      }
      memset (&In, 0, sizeof (In));
      In.Pp = Pp;
      In.Qm = &g_vlkPic2.Qm;
      In.Slices = g_vlkPic2.Slices;
      In.SliceCount = g_vlkPic2.SliceCount;
      In.Mode = Run->Mode;
      In.StreamGpu = VLK_DUMP_STREAM;
      In.StreamLength = g_vlkPic2.StreamBytes;
      In.Surfaces = Surf;
      In.QtableGpu = VLK_DUMP_AUX;
      In.QtableCpu = Qt;
      if (vcodec_mpeg2_build (&In, &St, &Sp, &Err) != VCODEC_MPEG2_OK) {
        snprintf (Why, sizeof (Why), "vcodec_mpeg2_build refused %s = %u (%s)", (Err.Field != NULL) ? Err.Field : "?",
                  (unsigned)Err.Value, vcodec_mpeg2_reason_name (Err.Code));
        Test (Name, 0, Why);
        All = 0;
        continue;
      }
      VlkDumpTable (Run->Name, g_vlkPic2.Index, &Sp);
      if (Mem != 0) {
        VlkDumpQTable (Run->Name, g_vlkPic2.Index, &Sp, VCODEC_MPEG2_QTABLE_SIZE, Qt);
      }
      Test (Name, 1, "");
    }
    if (Rc < 0) {
      snprintf (Name, sizeof (Name), "dump-%s", Run->Name);
      Test (Name, 0, Why);
      All = 0;
    }
  } else if (S4 != NULL) {
    VLM4_WALK W;
    VLM4_VOP  V;
    int       Rc;

    Vlm4WalkInit (&W, S4->Es, S4->EsBytes);
    while ((Rc = Vlm4Next (&W, &V, Why, sizeof (Why))) == 1) {
      VCODEC_MPEG4_BUILD_IN  In;
      VCODEC_MPEG4_BUILD_OUT Bo;
      VCODEC_MPEG4_ERROR     Err;

      snprintf (Name, sizeof (Name), "dump-%s-%u", Run->Name, (unsigned)V.Index);
      printf ("DUMP %s frame %u: %c coded=%u skip=%u surface=0x%04X forward=0x%04X backward=0x%04X quant=%u fcode=%u/%u "
              "rounding=%u trb=%u trd=%u mbbit=%u bytes=%u\n", Run->Name, (unsigned)V.Index, V.Type, (unsigned)V.Coded,
              (unsigned)V.Skip, (unsigned)V.Pp.wDecodedPictureIndex, (unsigned)V.Pp.wForwardRefPictureIndex,
              (unsigned)V.Pp.wBackwardRefPictureIndex, (unsigned)V.Pp.vop_quant, (unsigned)V.Pp.vop_fcode_forward,
              (unsigned)V.Pp.vop_fcode_backward, (unsigned)V.Pp.vop_rounding_type, (unsigned)V.Trb, (unsigned)V.Trd,
              (unsigned)V.MbBit, (unsigned)V.VopBytes);
      if (V.Skip != 0u) {
        continue;
      }
      memset (&In, 0, sizeof (In));
      In.Pp = &V.Pp;
      In.Qm = (V.HaveQm != 0u) ? &V.Qm : NULL;
      In.Slices = &V.Slice;
      In.SliceCount = 1u;
      In.StreamGpu = VLK_DUMP_STREAM;
      In.StreamLength = V.VopBytes;
      In.Surfaces = Surf;
      In.QtableGpu = VLK_DUMP_AUX;
      In.QtableCpu = Qt;
      In.DirectMvGpu = VLK_DUMP_DIRECTMV;
      if (vcodec_mpeg4_build (&In, &Sp, &Bo, &Err) != VCODEC_MPEG4_OK) {
        snprintf (Why, sizeof (Why), "vcodec_mpeg4_build refused %s = %u (%s)", (Err.Field != NULL) ? Err.Field : "?",
                  (unsigned)Err.Value, vcodec_mpeg4_reason_name (Err.Code));
        Test (Name, 0, Why);
        All = 0;
        continue;
      }
      Surf[V.Surface].VopType = Bo.VopType;
      VlkDumpTable (Run->Name, V.Index, &Sp);
      if (Mem != 0) {
        VlkDumpQTable (Run->Name, V.Index, &Sp, VCODEC_MPEG4_QTABLE_SIZE, Qt);
      }
      Test (Name, 1, "");
    }
    if (Rc < 0) {
      snprintf (Name, sizeof (Name), "dump-%s", Run->Name);
      Test (Name, 0, Why);
      All = 0;
    }
  } else {
    snprintf (Name, sizeof (Name), "dump-%s", Run->Name);
    Test (Name, 0, "the vector segment of this run is missing from the generated table");
    All = 0;
  }
  return All;
}

/* -dump 的 MPEG 部分（vdecprobe.c 的 VpDumpAll 调用）。回 1 = 每次运行都出了写表。 */
static int
VlkDumpOpen (APP *A)
{
  uint32_t I;
  int      Ok = 1;

  for (I = 0u; I < VLK_RUN_COUNT; I++) {
    Ok = VlkDumpRun (&k_vlkRuns[I], A->DumpMem) & Ok;
  }
  return Ok;
}

#endif /* VDECPROBE_MPEGDEC_H */

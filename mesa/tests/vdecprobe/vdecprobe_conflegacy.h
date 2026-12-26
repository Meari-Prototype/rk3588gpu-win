/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_conflegacy.h：旧格式的一致性码流——MPEG-1/2 与 MPEG-4 Part 2
 * 基本流的建段、输出次序，以及整段 I420 YUV 参照的逐帧比较。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 用途：把磁盘上的一段 MPEG-1/2 基本流按「图像 → 帧 → 子段」建段。逐幅图像记它在文件里的位置与长度、
 * 类型、picture_structure、是否完成一帧、所属帧的解码次序号与子段号；逐帧记第一场的图像号与输出次序。
 * 这一段不做内置向量那一条路径的活：vdecprobe_mpegdec.h 的 VlkM2Scan 把走读结果与生成文件的逐图像表
 * 逐项核对，码流文件一侧没有表，因此这里只走读、不核表，期望值改由 -yuvref 的参照逐帧给出。
 *
 * 分帧与输出次序：
 *   - 帧图像一幅一帧；两张场图像（picture_structure 1 与 2，奇偶相反）合成一帧，第二场完成这一帧
 *     （Rec. ITU-T H.262 表 6-14，第 6.3.10 节）。
 *   - repeat_first_field 不多出帧：它「does not affect the decoding process」（第 6.3.10 节），
 *     FFmpeg 用 -fps_mode passthrough 解同一批码流时也不多出帧。
 *   - 输出次序照第 6.1.1.11 节：当前帧是 B 帧时输出这一帧；否则输出上一张 I 或 P 帧重构的那一帧，
 *     开头没有上一张时不输出；码流末尾补出最后一张 I 或 P 帧。
 *   - 没有前向参考的 B 帧（不封闭 GOP 开头、解过的锚帧不到两张）由走读标 Skip，不占输出序号，
 *     与参照解码器跳过的帧相同。
 *   - 序列头换了显示尺寸时另起子段：子段从那个序列头起、走读状态重新起（表面号与锚帧重新算），
 *     输出序号跨子段连续。
 *
 * MPEG-4 Part 2（VclM4Build）：走读复用 vdecprobe_mpeg4.h 的 Vlm4WalkInit 与 Vlm4Next，这里补子段切分、
 * VOP 与帧的编号，并按个记下位置与长度。跳过（N-VOP 与没有两张参考的 B-VOP）在走读里定，这里只记；
 * 输出次序另按 H.262 第 6.1.1.11 节算一遍（B-VOP 输出自己，I、P 的 VOP 输出上一张锚帧，子段末补出最后
 * 一张），带 B-VOP 的码流里它与解码次序不同。VOL 换了显示宽高时另起子段，输出序号仍跨子段连续。
 *
 * 参照与判据（MPEG-1/2 与 MPEG-4 Part 2 共用）：
 *   - 参照是整段 I420 YUV（-yuvref）。帧字节数 = W × H + 2 × ((W + 1) / 2) × ((H + 1) / 2)，W、H 是显示
 *     尺寸。文件长度不是帧字节数的整数倍时记 error，原因写文件长度与帧字节数。
 *   - 逐帧四个读数：是否逐位相同（最大偏差为 0）、偏差大于 2 的样本数（一致性测试工具 fluster 的
 *     PixelComparisonTest 的违例数，容差 2）、最大偏差、超出块和容差的块数。块和容差与内置向量各组
 *     同一口径：16×16 亮度块与 8×8 色度块的样本和之差不超过块内样本数的 2 倍，用 vdecprobe_mpeg2.h
 *     的 VlmViewCrc、VlmBlockSum 与 VlmCheck 算，不另写一份。
 *   - 判据只有块和：输出帧数等于参照帧数、且每帧超出块和容差的块数为 0 才算过。逐位相同的帧数、
 *     违例数与最大偏差只记录：反变换只规定精度（ISO/IEC 13818-2 附录 A），另一个同样合规的参照解码器
 *     在这些段上就会有偏差大于 2 的样本。
 *   - 参照按帧读（每帧一次 fread），不整段读进内存。整段摘要按输出次序算：锚帧的输出比解码晚一帧，
 *     因此锚帧的字节留一份到下一次输出事件再送进摘要上下文，B 帧直接送。内存里同时只有一帧。
 *
 * VP8（VclV8Build）：一段 IVF 文件按 fourcc VP80 拆帧（VpaIvfParseFramesFourCc），逐帧用 vdecprobe_vp8.h 的
 * Vp8hParse 读帧标记与关键帧头，记下是否关键帧、是否显示与所属子段；关键帧换了显示尺寸时另起子段。段的
 * 宽高取 IVF 文件头声明的尺寸（子段换了尺寸时它仍是套件读数），子段的尺寸取那个关键帧头。判据是逐帧清单
 * 与整段摘要（-md5、-md5all），在 vdecprobe_vp8.h 的 Vp8dFileFrame 里做，本文件只建段。
 *
 * 本文件只依赖 C 标准头与 vdecprobe_conf.h、vdecprobe_mpeg2.h、vdecprobe_mpeg4.h、vdecprobe_av1.h 的 IVF
 * 帧表与 vdecprobe_vp8.h 的帧头走读，不访问设备、不建窗口。读参照走 C 标准库
 * 的文件接口：VclRefOpen 的 fopen、fseek 与 ftell 量长度，VclRefRead 的 fread 逐帧读，VclRefClose 的 fclose
 * 关闭。VclM2Build 里有一幅图像的函数内静态缓冲（VLM2_PIC 含 8192 项片表，放静态区以免占用栈）。内存都由
 * 本文件取得、也由本文件的函数释放：建段的图像、帧与子段表取自 VclGrow 的 realloc，VclM2Free 释放，MPEG-4
 * 的 VOP 与子段表同样取自 VclGrow，VclM4Free 释放；参照的
 * 三个缓冲与文件句柄取自 VclRefOpen，VclRefClose 释放并关闭；整段摘要的缓冲取自 VclHashBegin 的 malloc，
 * VclHashFree 释放。由 vdecprobe_conffile.h 在 VCF_* 结果码与 VDC_* 之后包含；vdecprobe_test_conf_priv.h 经它包含到
 * 纯逻辑段里。程序输出的字符串用英文，注释用中文。
 */
#ifndef VDECPROBE_CONFLEGACY_H
#define VDECPROBE_CONFLEGACY_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vdecprobe_conf.h"     /* MD5 口径（VDC_HASH、VDC_FRAME） */
#include "vdecprobe_mpeg2.h"    /* MPEG-1/2 的逐幅遍历与块和口径（VLM2_WALK、VLM_VIEW、VLM_CHECK） */
#include "vdecprobe_mpeg4.h"    /* MPEG-4 Part 2 的走读与原因码（VLM4_WALK、Vlm4RejectText） */
#include "vdecprobe_av1.h"      /* IVF 的文件头与帧表（VPA_IVF、VpaIvfParseFramesFourCc） */
#include "vdecprobe_vp8.h"      /* VP8 的帧标记与帧头走读、文件一侧的段结构（Vp8hParse、VP8H_FILE_SEG） */

/* 没有序号时的取值（子段号从 0 计，图像号与帧号也从 0 计）。 */
#define VCL_NONE 0xFFFFFFFFu

/* 段名与子段名的长度上限（段名取文件名去掉扩展名，与 VCF_COMMON 的 Name 同长）。 */
#define VCL_NAME_MAX 128u

/* ---- 建段的结果：一张图像、一个输出帧、一个子段 ------------------------------------------------------------- */

/* 一幅图像。Offset 是第一片的起始码在整段码流里的偏移，Bytes 是第一片到最后一幅片末尾的字节数。 */
typedef struct {
  uint32_t Offset;
  uint32_t Bytes;
  uint32_t Frame;        /* 所属帧的解码次序号；跳过的 B 帧没有所属帧，为 VCL_NONE */
  uint32_t Sub;          /* 子段号，从 0 计 */
  uint32_t Structure;    /* picture_structure：1 顶场、2 底场、3 帧图 */
  uint32_t SecondField;  /* 1 = 这一幅是场对的第二场 */
  uint32_t Skip;         /* 1 = 没有前向参考的 B，不解、不占输出序号 */
  uint32_t Done;         /* 1 = 这幅图像完成一帧（帧图或场对的第二场） */
  char     Type;         /* 'I'、'P'、'B' */
} VCL_M2_PIC;

/* 一个输出帧：First 是第一场的图像号（帧图像就是它自己），Out 是输出次序，从 0 计。 */
typedef struct {
  uint32_t First;
  uint32_t Out;
  uint32_t Sub;
} VCL_M2_FRAME;

/* 一个子段：First 是第一张图像的下标，Start 是走读的起点（那个序列头的偏移），Pictures 与 Frames 是
   这个子段的图像数与帧数；MbWidth、MbHeight 是帧的宏块宽高（隔行序列的帧高按 32 取整的两倍），
   StreamMax 是这个子段最长的一幅图像的字节数（码流块按它分配），Mpeg1 为 1 表示没有序列扩展。 */
typedef struct {
  uint32_t First;
  uint32_t Start;
  uint32_t Pictures;
  uint32_t Frames;
  uint32_t Width;
  uint32_t Height;
  uint32_t MbWidth;
  uint32_t MbHeight;
  uint32_t StreamMax;
  uint32_t Mpeg1;
} VCL_M2_SUB;

/* 一段 MPEG-1/2 基本流。Es 指向调用方保留的码流字节，本结构不释放它。Pic 是解码次序的图像表
   （Pictures 项），Frame 是输出次序的帧表（Frames 项），Sub 是子段表（SubSegments 项）。 */
typedef struct {
  char           Name[VCL_NAME_MAX];
  const uint8_t *Es;
  size_t         EsBytes;
  uint32_t       Width;
  uint32_t       Height;
  uint32_t       Pictures;
  uint32_t       Frames;
  uint32_t       SubSegments;
  uint32_t       Mpeg1;      /* 1 = 首个序列头之后没有序列扩展（按 ISO/IEC 11172-2 解） */
  VCL_M2_PIC    *Pic;
  VCL_M2_FRAME  *Frame;
  VCL_M2_SUB    *Sub;
} VCL_M2_SEG;

/* 释放建段分配的三张表，并把结构清空（码流字节由调用方释放）。 */
static inline void
VclM2Free (VCL_M2_SEG *Seg)
{
  free (Seg->Pic);
  free (Seg->Frame);
  free (Seg->Sub);
  memset (Seg, 0, sizeof (*Seg));
}

/* 按项数增长一张表：Need 项、每项 ElemSize 字节。回 1 = 够用；0 = 分配不到（表与容量不动）。 */
static inline int
VclGrow (void **Arr, size_t ElemSize, uint32_t *Cap, uint32_t Need)
{
  void    *New;
  uint32_t Cap2 = (*Cap != 0u) ? *Cap : 16u;

  if (Need <= *Cap) {
    return 1;
  }
  while (Cap2 < Need) {
    Cap2 *= 2u;
  }
  New = realloc (*Arr, (size_t)Cap2 * ElemSize);
  if (New == NULL) {
    return 0;
  }
  *Arr = New;
  *Cap = Cap2;
  return 1;
}

/*
 * 起始码预扫：picture_coding_type 不在 1～4 的图像（第 6.3.9 节表 6-12 的 000 与 101～111）与 D 图像
 * （11172-2 的 DC 帧内编码图像，取值 4）都不是本硬件能解的。走读会在这两处停下，但它的原因行不带
 * 「字段=取值」的形状，这里先扫一遍，由本函数写一行带字段与取值的原因。回 VCF_PASS 表示可以往下走；
 * 其余是结论（VCF_UNSUPPORTED 或 VCF_ERROR），原因已写进 Why。
 *
 * 只按 00 00 01 起始码走一遍，与走读同一读法：片数据里不会再出现 00 00 01（ISO/IEC 13818-2 的
 * 片数据不插入防竞争字节，编码器必须保证不出现）。
 */
static inline uint32_t
VclM2CheckPictureTypes (const uint8_t *Es, size_t Bytes, char *Why, size_t Cap)
{
  uint32_t Pos = 0u;
  uint32_t At;
  uint32_t Index = 0u;

  while (VlmNextStart (Es, (uint32_t)Bytes, Pos, &At) != 0) {
    Pos = At + 4u;
    if (Es[At + 3u] != 0x00u) {
      continue;
    }
    if ((At + 5u) >= Bytes) {
      snprintf (Why, Cap, "picture %u at byte %u is truncated before picture_coding_type", (unsigned)Index,
                (unsigned)At);
      return VCF_ERROR;
    }
    {
      /* 图像头从起始码之后的第 4 个字节起：10 位 temporal_reference 之后是 3 位 picture_coding_type，
         即第 5 个字节的第 12、11、10 位（该字节的最低位是第 15 位）。 */
      uint32_t Type = ((uint32_t)Es[At + 5u] >> 3) & 0x07u;

      if (Type == 4u) {
        snprintf (Why, Cap, "picture %u at byte %u: picture_coding_type=%u (a D picture of ISO/IEC 11172-2, "
                  "no hardware support)", (unsigned)Index, (unsigned)At, (unsigned)Type);
        return VCF_UNSUPPORTED;
      }
      if ((Type == 0u) || (Type > 4u)) {
        snprintf (Why, Cap, "picture %u at byte %u: picture_coding_type=%u is not a code of table 6-12",
                  (unsigned)Index, (unsigned)At, (unsigned)Type);
        return VCF_ERROR;
      }
    }
    Index++;
  }
  return VCF_PASS;
}

/*
 * 建一段 MPEG-1/2 基本流的段表。Es、Bytes 是整段码流（由调用方保留），Name 是段名。
 * 回 VCF_PASS、VCF_UNSUPPORTED（D 图像、尺寸或色度格式等能力之外的取值）或 VCF_ERROR（码流截断、
 * 起始码之间的语法不合法、分配不到、没有图像），后两种把一行原因写进 Why。
 *
 * 走读复用 vdecprobe_mpeg2.h 的 Vlm2WalkInit、Vlm2Next（含 Vlm2SeqHeader、Vlm2Extension 与 Vlm2Finish）：
 * 起始码解析、场配对、参考关系与表面号都不在这里另写。这里只补它不做的四件事：子段切分、图像与帧的
 * 编号、输出次序，以及按幅记下位置与长度。
 */
static inline uint32_t
VclM2Build (const char *Name, const uint8_t *Es, size_t Bytes, VCL_M2_SEG *Seg, char *Why, size_t Cap)
{
  static VLM2_PIC Pic;      /* 一幅图像（片表 8192 项，放静态区） */
  VLM2_WALK W;
  uint32_t  PicCap = 0u;
  uint32_t  FrameCap = 0u;
  uint32_t  SubCap = 0u;
  uint32_t  Sub = 0u;
  uint32_t  SubPics = 0u;
  uint32_t  NextFrame = 0u;
  uint32_t  Rc;

  char     Local[VCL_NAME_MAX];

  /* Name 可能就指向 Seg->Name（取文件名之后又传回来），先抄一份再清空结构。 */
  snprintf (Local, sizeof (Local), "%s", (Name != NULL) ? Name : "?");
  memset (Seg, 0, sizeof (*Seg));
  snprintf (Seg->Name, sizeof (Seg->Name), "%s", Local);
  Seg->Es = Es;
  Seg->EsBytes = Bytes;
  if (Bytes == 0u) {
    snprintf (Why, Cap, "the stream is empty");
    return VCF_ERROR;
  }

  Rc = VclM2CheckPictureTypes (Es, Bytes, Why, Cap);
  if (Rc != VCF_PASS) {
    return Rc;
  }
  if ((VclGrow ((void **)&Seg->Sub, sizeof (Seg->Sub[0]), &SubCap, 2u) == 0) ||
      (VclGrow ((void **)&Seg->Pic, sizeof (Seg->Pic[0]), &PicCap, 16u) == 0) ||
      (VclGrow ((void **)&Seg->Frame, sizeof (Seg->Frame[0]), &FrameCap, 16u) == 0)) {
    snprintf (Why, Cap, "cannot allocate the picture table of %s", Seg->Name);
    VclM2Free (Seg);
    return VCF_ERROR;
  }
  memset (&Seg->Sub[0], 0, sizeof (Seg->Sub[0]));

  Vlm2WalkInit (&W, Es, (uint32_t)Bytes);
  for (;;) {
    uint32_t SavePos = W.Pos;
    uint32_t Index = Seg->Pictures;
    int      Next;

    Next = Vlm2Next (&W, &Pic, Why, Cap);
    if (Next == 0) {
      break;
    }
    if (Next < 0) {
      VclM2Free (Seg);
      return VCF_ERROR;
    }
    if ((SubPics != 0u) && ((W.Width != Seg->Sub[Sub].Width) || (W.Height != Seg->Sub[Sub].Height))) {
      /* 序列头换了显示尺寸：这一张起另起子段，走读状态从那个序列头重新起（表面号与锚帧重算）。 */
      if (VclGrow ((void **)&Seg->Sub, sizeof (Seg->Sub[0]), &SubCap, Sub + 2u) == 0) {
        snprintf (Why, Cap, "cannot allocate the sub-segment table of %s", Seg->Name);
        VclM2Free (Seg);
        return VCF_ERROR;
      }
      Seg->Sub[Sub].Pictures = SubPics;
      Sub++;
      memset (&Seg->Sub[Sub], 0, sizeof (Seg->Sub[Sub]));
      Seg->Sub[Sub].First = Index;
      Seg->Sub[Sub].Start = SavePos;
      SubPics = 0u;
      Vlm2WalkInit (&W, Es, (uint32_t)Bytes);
      W.Pos = SavePos;
      continue;
    }
    if (SubPics == 0u) {
      Seg->Sub[Sub].Width = W.Width;
      Seg->Sub[Sub].Height = W.Height;
      Seg->Sub[Sub].MbWidth = Pic.MbWidth;
      Seg->Sub[Sub].MbHeight = Pic.MbHeight;
      Seg->Sub[Sub].Mpeg1 = Pic.Mpeg1;
    }
    if (Pic.StreamBytes > Seg->Sub[Sub].StreamMax) {
      Seg->Sub[Sub].StreamMax = Pic.StreamBytes;
    }
    if (VclGrow ((void **)&Seg->Pic, sizeof (Seg->Pic[0]), &PicCap, Index + 1u) == 0) {
      snprintf (Why, Cap, "cannot allocate the picture table of %s", Seg->Name);
      VclM2Free (Seg);
      return VCF_ERROR;
    }
    {
      VCL_M2_PIC *P = &Seg->Pic[Index];

      P->Offset = Pic.StreamOffset;
      P->Bytes = Pic.StreamBytes;
      P->Sub = Sub;
      P->Structure = Pic.Structure;
      P->SecondField = Pic.SecondField;
      P->Skip = Pic.Skip;
      P->Done = Pic.Done;
      P->Type = Pic.Type;
      /* 所属帧：完成一帧的图像与场对的第一场占一个解码次序的帧号，跳过的图像没有所属帧。 */
      if ((Pic.Done != 0u) || ((Pic.Structure != 3u) && (Pic.Skip == 0u))) {
        P->Frame = NextFrame;
      } else {
        P->Frame = VCL_NONE;
      }
      if (Pic.Done != 0u) {
        NextFrame++;
      }
    }
    Seg->Pictures++;
    SubPics++;
  }
  Seg->Sub[Sub].Pictures = SubPics;
  Seg->SubSegments = Sub + 1u;
  Seg->Sub[0].First = 0u;
  if (Seg->Pictures == 0u) {
    snprintf (Why, Cap, "the stream holds no picture");
    VclM2Free (Seg);
    return VCF_ERROR;
  }

  /* 输出次序（第 6.1.1.11 节）：B 帧输出自己，I、P 帧输出上一张锚帧，子段末补出最后一张锚帧。 */
  if (VclGrow ((void **)&Seg->Frame, sizeof (Seg->Frame[0]), &FrameCap, NextFrame) == 0) {
    snprintf (Why, Cap, "cannot allocate the frame table of %s", Seg->Name);
    VclM2Free (Seg);
    return VCF_ERROR;
  }
  {
    uint32_t Pending = VCL_NONE;
    uint32_t Out = 0u;
    uint32_t CurSub = 0u;
    uint32_t I;

    for (I = 0u; I < Seg->Pictures; I++) {
      const VCL_M2_PIC *P = &Seg->Pic[I];
      VCL_M2_FRAME     *F;

      if (P->Sub != CurSub) {
        if (Pending != VCL_NONE) {
          Seg->Frame[Pending].Out = Out++;
        }
        Pending = VCL_NONE;
        CurSub = P->Sub;
      }
      if (P->Done == 0u) {
        continue;
      }
      F = &Seg->Frame[P->Frame];
      /* 场对的第二场完成这一帧，第一场就是紧接在它前面的那一幅（走读按这一对先后排列）。 */
      F->First = (P->SecondField != 0u) ? (I - 1u) : I;
      F->Sub = P->Sub;
      if (P->Type == 'B') {
        F->Out = Out++;
      } else {
        if (Pending != VCL_NONE) {
          Seg->Frame[Pending].Out = Out++;
        }
        Pending = P->Frame;
      }
    }
    if (Pending != VCL_NONE) {
      Seg->Frame[Pending].Out = Out++;
    }
    if (Out != NextFrame) {
      snprintf (Why, Cap, "%s: the output order table has %u frame(s), the walk found %u", Seg->Name, (unsigned)Out,
                (unsigned)NextFrame);
      VclM2Free (Seg);
      return VCF_ERROR;
    }
  }

  Seg->Width = Seg->Sub[0].Width;
  Seg->Height = Seg->Sub[0].Height;
  Seg->Mpeg1 = Seg->Sub[0].Mpeg1;
  Seg->Frames = NextFrame;
  {
    uint32_t I;

    /* 每个子段的帧数：它的图像里 Done 为 1 的个数（场对的两场只算第二场，跳过的图像不计）。 */
    for (I = 0u; I < Seg->SubSegments; I++) {
      uint32_t J;

      Seg->Sub[I].Frames = 0u;
      for (J = Seg->Sub[I].First; J < Seg->Sub[I].First + Seg->Sub[I].Pictures; J++) {
        Seg->Sub[I].Frames += Seg->Pic[J].Done;
      }
    }
  }
  return VCF_PASS;
}

/* ---- 建段：MPEG-4 Part 2 基本流 ------------------------------------------------------------------------------- */

/* 一个 VOP。Offset 是它的起始码 00 00 01 B6 在整段码流里的偏移，Bytes 是这个 VOP 到下一个起始码的字节数
   （码流块按它拷）。Coded 是 vop_coded，Skip 为 1 表示不起作业（N-VOP，或没有两张参考的 B-VOP），Done 为 1
   表示解出一帧，Out 是这一帧的输出序号（跨子段连续）。 */
typedef struct {
  uint32_t Offset;
  uint32_t Bytes;
  uint32_t Sub;
  uint32_t Coded;
  uint32_t Skip;
  uint32_t Done;
  uint32_t Out;
  char     Type;         /* 'I'、'P'、'B' */
} VCL_M4_VOP;

/* 一个子段：First 是第一个 VOP 的下标，Start 是走读的起点（那一串 VOS、VO、VOL 的偏移），Vops 与 Frames 是
   这个子段的 VOP 数与输出帧数；MbWidth、MbHeight 是帧的宏块宽高，StreamMax 是这个子段最长的一个 VOP 的字节数
   （码流块按它分配）。 */
typedef struct {
  uint32_t First;
  uint32_t Start;
  uint32_t Vops;
  uint32_t Frames;
  uint32_t Width;
  uint32_t Height;
  uint32_t MbWidth;
  uint32_t MbHeight;
  uint32_t StreamMax;
} VCL_M4_SUB;

/* 一段 MPEG-4 Part 2 基本流。Es 指向调用方保留的码流字节，本结构不释放它。Vop 是解码次序的 VOP 表（Vops 项），
   Sub 是子段表（SubSegments 项）。NotCoded 是 vop_coded 为 0 的 VOP 个数，Skipped 是没有两张参考的 B-VOP 个数；
   Interlaced 与 QuarterSample 取最后一个 VOL 的取值。 */
typedef struct {
  char            Name[VCL_NAME_MAX];
  const uint8_t  *Es;
  size_t          EsBytes;
  uint32_t        Width;
  uint32_t        Height;
  uint32_t        Vops;
  uint32_t        Frames;
  uint32_t        SubSegments;
  uint32_t        NotCoded;
  uint32_t        Skipped;
  uint32_t        Interlaced;
  uint32_t        QuarterSample;
  VCL_M4_VOP     *Vop;
  VCL_M4_SUB     *Sub;
} VCL_M4_SEG;

/* 释放建段分配的两张表，并把结构清空（码流字节由调用方释放）。 */
static inline void
VclM4Free (VCL_M4_SEG *Seg)
{
  free (Seg->Vop);
  free (Seg->Sub);
  memset (Seg, 0, sizeof (*Seg));
}

/* 走读停下的原因码归到段结论：能力之外的取值（非矩形形状、sprite、not_8_bit、复杂度估计头、newpred、
   scalability、S-VOP）记 unsupported，其余（截断、VOP 在 VOL 之前、VOL 的时间分辨率与尺寸为 0）记 error。
   没有 VOP 的一类由 VclM4Build 自己归 parser（见那里）。 */
static inline uint32_t
VclM4RejectResult (uint32_t Code)
{
  switch (Code) {
  case VLM4_REJ_SHAPE:
  case VLM4_REJ_SPRITE:
  case VLM4_REJ_NOT_8_BIT:
  case VLM4_REJ_COMPLEXITY:
  case VLM4_REJ_NEWPRED:
  case VLM4_REJ_SCALABILITY:
  case VLM4_REJ_SVOP:
    return VCF_UNSUPPORTED;
  default:
    return VCF_ERROR;
  }
}

/*
 * 建一段 MPEG-4 Part 2 基本流的段表。Es、Bytes 是整段码流（由调用方保留），Name 是段名。
 * 回 VCF_PASS、VCF_UNSUPPORTED（Vlm4Vol 拒绝的取值：非矩形形状、sprite、not_8_bit、复杂度估计头、newpred、
 * scalability、S-VOP，以及库在 MPEG-4 入口报 TOOL 的数据分割、RVLC、降分辨率）、VCF_PARSER（码流里有起始码
 * 但读不出 VOP：MPEG-4 短头没有 VOS、VOL 与 VOP 起始码，探针不读它）或 VCF_ERROR（截断、起始码之间的语法
 * 不合法、分配不到），后三种把一行原因写进 Why。
 *
 * 走读复用 vdecprobe_mpeg4.h 的 Vlm4WalkInit 与 Vlm4Next（VOS、VO、VOL、GOV 与 VOP 头、时间与参考关系、
 * 跳过都在那里）：这里只补它不做的事——子段切分、VOP 与帧的编号、输出次序、按个记下位置与长度。输出次序
 * 另按 H.262 第 6.1.1.11 节算一遍（走读的 VLM4_VOP.OutIndex 是解码次序里的序号，B-VOP 的码流两者不同），
 * 与 VclM2Build 同一规则，子段之间连续。
 *
 * 数据分割、RVLC 与降分辨率在这张表里还留得住（Vlm4Vol 只记不拒），但硬件的 MPEG-4 入口对这三项报 TOOL
 * （docs/video/decode-regs/legacy/design.md 的「MPEG-4 入口」），因此每遇到一个新的 VOL 就在这里报 unsupported，
 * 原因写字段与取值：-file 的建段在找适配器之前，-scan 也不必逐帧过库才看得出这一段解不了。
 */
static inline uint32_t
VclM4Build (const char *Name, const uint8_t *Es, size_t Bytes, VCL_M4_SEG *Seg, char *Why, size_t Cap)
{
  VLM4_WALK W;
  VLM4_VOP  V;
  uint32_t  VopCap = 0u;
  uint32_t  SubCap = 0u;
  uint32_t  Sub = 0u;
  uint32_t  SubVops = 0u;
  uint32_t  LastVol = VCL_NONE;
  uint32_t  Index;
  uint32_t  Rc;
  char      Local[VCL_NAME_MAX];

  snprintf (Local, sizeof (Local), "%s", (Name != NULL) ? Name : "?");
  memset (Seg, 0, sizeof (*Seg));
  snprintf (Seg->Name, sizeof (Seg->Name), "%s", Local);
  Seg->Es = Es;
  Seg->EsBytes = Bytes;
  if (Bytes == 0u) {
    snprintf (Why, Cap, "the stream is empty");
    return VCF_ERROR;
  }
  if ((VclGrow ((void **)&Seg->Sub, sizeof (Seg->Sub[0]), &SubCap, 2u) == 0) ||
      (VclGrow ((void **)&Seg->Vop, sizeof (Seg->Vop[0]), &VopCap, 16u) == 0)) {
    snprintf (Why, Cap, "cannot allocate the VOP table of %s", Seg->Name);
    VclM4Free (Seg);
    return VCF_ERROR;
  }
  memset (&Seg->Sub[0], 0, sizeof (Seg->Sub[0]));

  Vlm4WalkInit (&W, Es, (uint32_t)Bytes);
  for (;;) {
    uint32_t SavePos = W.Pos;
    int      Next;

    Index = Seg->Vops;
    Next = Vlm4Next (&W, &V, Why, Cap);
    if (Next == 0) {
      break;
    }
    if (Next < 0) {
      /* 走读停下：原因行改写成「字段=取值」的形状，结论按 VLM4_REJ_* 归。 */
      char Txt[400];

      if (Vlm4RejectText (&W, Txt, sizeof (Txt)) != 0) {
        snprintf (Why, Cap, "%s", Txt);
      }
      Rc = VclM4RejectResult (W.Reject);
      VclM4Free (Seg);
      return Rc;
    }
    if ((SubVops != 0u) && ((W.Vol.Width != Seg->Sub[Sub].Width) || (W.Vol.Height != Seg->Sub[Sub].Height))) {
      /* VOL 换了显示宽高：这一个 VOP 起另起子段，走读状态从那一串起始码重新起（表面号、参考与时间重算）。
         输出序号跨子段连续（下面那一遍输出次序的计数不清零）。 */
      if (VclGrow ((void **)&Seg->Sub, sizeof (Seg->Sub[0]), &SubCap, Sub + 2u) == 0) {
        snprintf (Why, Cap, "cannot allocate the sub-segment table of %s", Seg->Name);
        VclM4Free (Seg);
        return VCF_ERROR;
      }
      Seg->Sub[Sub].Vops = SubVops;
      Sub++;
      memset (&Seg->Sub[Sub], 0, sizeof (Seg->Sub[Sub]));
      Seg->Sub[Sub].First = Index;
      Seg->Sub[Sub].Start = SavePos;
      SubVops = 0u;
      Vlm4WalkInit (&W, Es, (uint32_t)Bytes);
      W.Pos = SavePos;
      continue;
    }
    if (SubVops == 0u) {
      Seg->Sub[Sub].Width = W.Vol.Width;
      Seg->Sub[Sub].Height = W.Vol.Height;
      Seg->Sub[Sub].MbWidth = (W.Vol.Width + 15u) / 16u;
      Seg->Sub[Sub].MbHeight = (W.Vol.Height + 15u) / 16u;
    }
    if (W.VolOffset != LastVol) {
      /* 新的 VOL：记下它的几项读数，并报出硬件没有的三项工具。 */
      LastVol = W.VolOffset;
      Seg->Interlaced = W.Vol.Interlaced;
      Seg->QuarterSample = W.Vol.QuarterSample;
      if (W.Vol.DataPartitioned != 0u) {
        snprintf (Why, Cap, "the VOL at byte %u: data_partitioned=%u (the hardware has no data-partitioned "
                  "MPEG-4 entry)", (unsigned)W.VolOffset, (unsigned)W.Vol.DataPartitioned);
        VclM4Free (Seg);
        return VCF_UNSUPPORTED;
      }
      if (W.Vol.Rvlc != 0u) {
        snprintf (Why, Cap, "the VOL at byte %u: reversible_vlc=%u (the hardware has no RVLC MPEG-4 entry)",
                  (unsigned)W.VolOffset, (unsigned)W.Vol.Rvlc);
        VclM4Free (Seg);
        return VCF_UNSUPPORTED;
      }
      if (W.Vol.Rrv != 0u) {
        snprintf (Why, Cap, "the VOL at byte %u: reduced_resolution_vop_enable=%u (the hardware has no reduced "
                  "resolution MPEG-4 entry)", (unsigned)W.VolOffset, (unsigned)W.Vol.Rrv);
        VclM4Free (Seg);
        return VCF_UNSUPPORTED;
      }
    }
    if (V.VopBytes > Seg->Sub[Sub].StreamMax) {
      Seg->Sub[Sub].StreamMax = V.VopBytes;
    }
    if (VclGrow ((void **)&Seg->Vop, sizeof (Seg->Vop[0]), &VopCap, Index + 1u) == 0) {
      snprintf (Why, Cap, "cannot allocate the VOP table of %s", Seg->Name);
      VclM4Free (Seg);
      return VCF_ERROR;
    }
    {
      VCL_M4_VOP *P = &Seg->Vop[Index];

      P->Offset = V.VopOffset;
      P->Bytes = V.VopBytes;
      P->Sub = Sub;
      P->Coded = V.Coded;
      P->Skip = V.Skip;
      P->Done = V.Done;
      P->Type = V.Type;
      P->Out = VCL_NONE;      /* 输出序号在下面按第 6.1.1.11 节的那一遍填 */
      if (V.Skip != 0u) {
        if (V.Coded == 0u) {
          Seg->NotCoded++;
        } else {
          Seg->Skipped++;
        }
      }
    }
    Seg->Vops++;
    SubVops++;
  }
  Seg->Sub[Sub].Vops = SubVops;
  Seg->SubSegments = Sub + 1u;
  Seg->Sub[0].First = 0u;
  if (Seg->Vops == 0u) {
    /* 有起始码但没有一个 VOP：MPEG-4 短头（H.263）的码流没有 VOS、VOL 与 VOP 起始码，探针不读它。 */
    snprintf (Why, Cap, "%s: the stream holds no VOP (an MPEG-4 short video header stream carries no VOS, VOL or "
              "VOP start code, which this probe does not read)", Seg->Name);
    VclM4Free (Seg);
    return VCF_PARSER;
  }
  Seg->Width = Seg->Sub[0].Width;
  Seg->Height = Seg->Sub[0].Height;
  {
    /* 输出次序（H.262 第 6.1.1.11 节，与 VclM2Build 同一规则）：B-VOP 输出自己，I、P 的 VOP 输出上一张
       锚帧，子段末补出最后一张。vop_coded 为 0 与跳过的 B-VOP 都不占输出序号。 */
    uint32_t Pending = VCL_NONE;
    uint32_t Out = 0u;
    uint32_t Done = 0u;
    uint32_t CurSub = 0u;
    uint32_t I;

    for (I = 0u; I < Seg->Vops; I++) {
      VCL_M4_VOP *P = &Seg->Vop[I];

      if (P->Sub != CurSub) {
        if (Pending != VCL_NONE) {
          Seg->Vop[Pending].Out = Out++;
        }
        Pending = VCL_NONE;
        CurSub = P->Sub;
      }
      if (P->Done == 0u) {
        continue;
      }
      Done++;
      if (P->Type == 'B') {
        P->Out = Out++;
      } else {
        if (Pending != VCL_NONE) {
          Seg->Vop[Pending].Out = Out++;
        }
        Pending = I;
      }
    }
    if (Pending != VCL_NONE) {
      Seg->Vop[Pending].Out = Out++;
    }
    if (Out != Done) {
      snprintf (Why, Cap, "%s: the output order table has %u frame(s), the walk found %u", Seg->Name, (unsigned)Out,
                (unsigned)Done);
      VclM4Free (Seg);
      return VCF_ERROR;
    }
    Seg->Frames = Out;
  }
  {
    uint32_t I;

    /* 每个子段的输出帧数：它的 VOP 里 Done 为 1 的个数。 */
    for (I = 0u; I < Seg->SubSegments; I++) {
      uint32_t J;

      Seg->Sub[I].Frames = 0u;
      for (J = Seg->Sub[I].First; J < Seg->Sub[I].First + Seg->Sub[I].Vops; J++) {
        Seg->Sub[I].Frames += Seg->Vop[J].Done;
      }
    }
  }
  return VCF_PASS;
}

/* ---- 建段：VP8 的 IVF 文件 ------------------------------------------------------------------------------------- */

/* 释放 VclV8Build 分配的帧表与子段表。 */
static void
VclV8Free (VP8H_FILE_SEG *Seg)
{
  free (Seg->Frame);
  free (Seg->Sub);
  memset (Seg, 0, sizeof (*Seg));
}

/*
 * 一段磁盘上的 VP8：IVF 文件按 fourcc VP80 拆帧（vdecprobe_av1.h 的 VpaIvfParseFramesFourCc），逐帧用
 * vdecprobe_vp8.h 的 Vp8hParse 读帧标记与关键帧头，记下每帧的位置、是否关键帧、是否显示与所属子段。
 * 关键帧换了显示尺寸时另起子段（Design 第 4 条），子段的尺寸取那个关键帧头、最长帧的字节数供码流块分配。
 * 段的宽高取 IVF 文件头声明的尺寸：子段换了尺寸时它仍是套件读数与 CONF-SCAN 的 size。帧数是 IVF 的帧数
 * （含 show_frame 为 0 的帧），输出帧数是 show_frame 为 1 的帧数。
 *
 * 码流的字节由调用方保留（Seg->Ivf 指过去），本函数只填表；表与帧都取自 calloc。失败时写一行原因
 * （帧序号、字段与取值）并回 VCF_ERROR，已分配的表由本函数释放。
 */
static uint32_t
VclV8Build (const char *Name, const uint8_t *Ivf, size_t Bytes, VP8H_FILE_SEG *Seg, char *Why, size_t Cap)
{
  VPA_IVF         Head;
  VPA_IVF_FRAME  *IvfFrames = NULL;
  VP8H_STATE      S;
  VP8H_FRAME      Fr;
  char            FrWhy[400];
  uint32_t        Count = 0u;
  uint32_t        Subs = 0u;
  uint32_t        I;
  uint32_t        Rc;

  memset (Seg, 0, sizeof (*Seg));
  memset (&Head, 0, sizeof (Head));
  snprintf (Seg->Name, sizeof (Seg->Name), "%s", Name);
  Seg->Ivf      = Ivf;
  Seg->IvfBytes = Bytes;
  Rc = (uint32_t)VpaIvfParseFourCc (Ivf, Bytes, (const uint8_t *)"VP80", &Head);
  if (Rc != VPA_OK) {
    snprintf (Why, Cap, "the IVF header of %s failed at %s=%d", Name,
              (Head.Err.Field != NULL) ? Head.Err.Field : "?", (int)Head.Err.Value);
    return VCF_ERROR;
  }
  if (Head.FrameCount == 0u) {
    snprintf (Why, Cap, "%s has no frame", Name);
    return VCF_ERROR;
  }
  IvfFrames  = (VPA_IVF_FRAME *)calloc ((size_t)Head.FrameCount, sizeof (IvfFrames[0]));
  Seg->Frame = (VP8H_FILE_FRAME *)calloc ((size_t)Head.FrameCount, sizeof (Seg->Frame[0]));
  Seg->Sub   = (VP8H_FILE_SUB *)calloc ((size_t)Head.FrameCount, sizeof (Seg->Sub[0]));
  if ((IvfFrames == NULL) || (Seg->Frame == NULL) || (Seg->Sub == NULL)) {
    snprintf (Why, Cap, "calloc failed for the %u frame(s) of %s", (unsigned)Head.FrameCount, Name);
    free (IvfFrames);
    VclV8Free (Seg);
    return VCF_ERROR;
  }
  Rc = (uint32_t)VpaIvfParseFramesFourCc (Ivf, Bytes, (const uint8_t *)"VP80", &Head, IvfFrames, Head.FrameCount,
                                          &Count);
  if (Rc != VPA_OK) {
    snprintf (Why, Cap, "the IVF frame table of %s failed at %s=%d", Name,
              (Head.Err.Field != NULL) ? Head.Err.Field : "?", (int)Head.Err.Value);
    free (IvfFrames);
    VclV8Free (Seg);
    return VCF_ERROR;
  }
  Vp8hStateInit (&S);
  for (I = 0u; I < Count; I++) {
    VP8H_FILE_FRAME *F = &Seg->Frame[I];
    VP8H_FILE_SUB   *Sub;

    FrWhy[0] = '\0';
    if (Vp8hParse (&S, IvfFrames[I].Data, IvfFrames[I].Bytes, I, &Fr, FrWhy, sizeof (FrWhy)) == 0) {
      snprintf (Why, Cap, "frame %u of %u: %s", (unsigned)I, (unsigned)Count, FrWhy);
      free (IvfFrames);
      VclV8Free (Seg);
      return VCF_ERROR;
    }
    if ((Subs == 0u) ||
        ((Fr.KeyFrame != 0u) && ((S.Width != Seg->Sub[Subs - 1u].Width) || (S.Height != Seg->Sub[Subs - 1u].Height)))) {
      Sub = &Seg->Sub[Subs];
      memset (Sub, 0, sizeof (*Sub));
      Sub->First  = I;
      Sub->Width  = S.Width;
      Sub->Height = S.Height;
      Subs++;
    }
    Sub = &Seg->Sub[Subs - 1u];
    F->Offset = (uint32_t)(size_t)(IvfFrames[I].Data - Ivf);
    F->Bytes  = IvfFrames[I].Bytes;
    F->Sub    = Subs - 1u;
    F->Key    = Fr.KeyFrame;
    F->Show   = Fr.ShowFrame;
    Sub->Frames++;
    if (F->Bytes > Sub->StreamMax) {
      Sub->StreamMax = F->Bytes;
    }
    if (F->Show != 0u) {
      Seg->Output++;
    }
    Vp8hFinish (&S, &Fr);
  }
  Seg->Frames      = Count;
  Seg->SubSegments = Subs;
  /* IVF 文件头的尺寸是容器声明的显示尺寸；个别码流留 0 时取第一个子段的关键帧头。 */
  Seg->Width  = (Head.Width != 0u) ? Head.Width : Seg->Sub[0].Width;
  Seg->Height = (Head.Height != 0u) ? Head.Height : Seg->Sub[0].Height;
  free (IvfFrames);
  return VCF_PASS;
}

/* ---- 参照：整段 I420 YUV 的逐帧读入 ------------------------------------------------------------------------- */

/* 一帧的比较读数。BitExact 是最大偏差为 0；Gt2 是偏差大于 2 的样本数（fluster 的违例数）；Max 是最大
   偏差；Check 是块和口径的读数（VlmCheck：CRC32、逐位相同、超差块数与最差的一块）。 */
typedef struct {
  uint32_t  BitExact;
  uint32_t  Gt2;
  uint32_t  Max;
  uint32_t  RefCrc;         /* 参照那一帧的 CRC32（VlmCheck 的期望值，写读数行用） */
  VLM_CHECK Check;
} VCL_CMP;

/* 一份参照。I420 是读进来的那一帧原样，Nv12 是同一帧按输出的排法（色度 U、V 交错）重排之后的字节：
   块和、CRC32 与逐样本比较都在 Nv12 上做，因此与输出的视图只差行距。 */
typedef struct {
  char      Path[520];
  FILE     *F;
  uint32_t  Width;
  uint32_t  Height;
  uint32_t  ChromaStride;   /* 色度平面一行的字节数：((Width + 1) / 2) * 2 */
  size_t    FrameBytes;
  uint64_t  FileBytes;
  uint32_t  Frames;
  uint32_t  Blocks;
  uint8_t  *I420;
  uint8_t  *Nv12;
  uint16_t *Sums;           /* 一帧的块样本和，Blocks 项 */
} VCL_REF;

static inline void
VclRefClose (VCL_REF *R)
{
  if (R->F != NULL) {
    (void)fclose (R->F);
  }
  free (R->I420);
  free (R->Nv12);
  free (R->Sums);
  memset (R, 0, sizeof (*R));
}

/*
 * 打开一份参照并核对文件长度：帧字节数由显示尺寸按 I420 算，长度不是它的整数倍时回 0 并在 Why 里写
 * 文件长度、帧字节数与尺寸。Width、Height 是段的显示尺寸（序列头的 horizontal_size、vertical_size）。
 */
static inline int
VclRefOpen (VCL_REF *R, const char *Path, uint32_t Width, uint32_t Height, char *Why, size_t Cap)
{
  uint32_t Cw = (Width + 1u) / 2u;
  uint32_t Ch = (Height + 1u) / 2u;
  long     End;

  memset (R, 0, sizeof (*R));
  snprintf (R->Path, sizeof (R->Path), "%s", (Path != NULL) ? Path : "?");
  R->Width = Width;
  R->Height = Height;
  if ((Width == 0u) || (Height == 0u)) {
    snprintf (Why, Cap, "the display size of the stream is unknown (%ux%u): the reference cannot be sized",
              (unsigned)Width, (unsigned)Height);
    return 0;
  }
  R->ChromaStride = Cw * 2u;
  R->FrameBytes = (size_t)Width * Height + 2u * (size_t)Cw * Ch;
  R->Blocks = VlmBlockCount (Width, Height);
  R->F = fopen (R->Path, "rb");
  if (R->F == NULL) {
    snprintf (Why, Cap, "cannot open the reference %s", R->Path);
    return 0;
  }
  if ((fseek (R->F, 0, SEEK_END) != 0) || ((End = ftell (R->F)) < 0) || (fseek (R->F, 0, SEEK_SET) != 0)) {
    snprintf (Why, Cap, "cannot measure the reference %s", R->Path);
    VclRefClose (R);
    return 0;
  }
  R->FileBytes = (uint64_t)End;
  if ((R->FileBytes == 0u) || ((R->FileBytes % (uint64_t)R->FrameBytes) != 0u)) {
    snprintf (Why, Cap, "the reference %s is %llu byte(s), not a multiple of the %llu byte frame of a %ux%u "
              "stream", R->Path, (unsigned long long)R->FileBytes, (unsigned long long)R->FrameBytes,
              (unsigned)Width, (unsigned)Height);
    VclRefClose (R);
    return 0;
  }
  R->Frames = (uint32_t)(R->FileBytes / (uint64_t)R->FrameBytes);
  R->I420 = (uint8_t *)malloc (R->FrameBytes);
  R->Nv12 = (uint8_t *)malloc ((size_t)Width * Height + (size_t)R->ChromaStride * Ch);
  R->Sums = (uint16_t *)malloc ((size_t)R->Blocks * sizeof (R->Sums[0]));
  if ((R->I420 == NULL) || (R->Nv12 == NULL) || (R->Sums == NULL)) {
    snprintf (Why, Cap, "cannot allocate a %llu byte reference frame and its %u block sum(s)",
              (unsigned long long)R->FrameBytes, (unsigned)R->Blocks);
    VclRefClose (R);
    return 0;
  }
  return 1;
}

/* 读第 Frame 帧：原样读进 I420，再把色度排成交错的一帧。越界与读不进来各写一行原因并回 0。 */
static inline int
VclRefRead (VCL_REF *R, uint32_t Frame, char *Why, size_t Cap)
{
  uint32_t Cw = (R->Width + 1u) / 2u;
  uint32_t Ch = (R->Height + 1u) / 2u;
  const uint8_t *U;
  const uint8_t *V;
  uint32_t Row;
  uint32_t X;

  if (Frame >= R->Frames) {
    snprintf (Why, Cap, "output frame %u has no reference frame: the reference %s holds %u frame(s)",
              (unsigned)Frame, R->Path, (unsigned)R->Frames);
    return 0;
  }
  if ((fseek (R->F, (long)((uint64_t)Frame * (uint64_t)R->FrameBytes), SEEK_SET) != 0) ||
      (fread (R->I420, 1u, R->FrameBytes, R->F) != R->FrameBytes)) {
    snprintf (Why, Cap, "cannot read frame %u of the reference %s", (unsigned)Frame, R->Path);
    return 0;
  }
  memcpy (R->Nv12, R->I420, (size_t)R->Width * R->Height);
  U = R->I420 + (size_t)R->Width * R->Height;
  V = U + (size_t)Cw * Ch;
  for (Row = 0u; Row < Ch; Row++) {
    uint8_t *Dst = R->Nv12 + (size_t)R->Width * R->Height + (size_t)Row * R->ChromaStride;

    for (X = 0u; X < Cw; X++) {
      Dst[2u * X] = U[(size_t)Row * Cw + X];
      Dst[2u * X + 1u] = V[(size_t)Row * Cw + X];
    }
  }
  return 1;
}

/* 当前这一帧（VclRefRead 读进来的）的视图，行距是 Width 与 ChromaStride。 */
static inline void
VclRefView (const VCL_REF *R, VLM_VIEW *V)
{
  V->Y = R->Nv12;
  V->YPitch = R->Width;
  V->Uv = R->Nv12 + (size_t)R->Width * R->Height;
  V->UvPitch = R->ChromaStride;
  V->Width = R->Width;
  V->Height = R->Height;
}

/*
 * 比一帧：Ref 是参照那一帧的视图（VclRefView），Out 是输出的视图（可见区，行距是原生缓冲的行距）。
 * Scratch 是 VlmBlockCount(Ref->Width, Ref->Height) 项的块样本和缓冲，由调用方给（VCL_REF 的 Sums 即可）。
 * 逐样本读数与块和读数都写进 C；两边的宽高必须相同，调用方保证。
 */
static inline void
VclCompare (const VLM_VIEW *Out, const VLM_VIEW *Ref, uint16_t *Scratch, VCL_CMP *C)
{
  uint32_t Cw2 = Ref->UvPitch;
  uint32_t Ch = (Ref->Height + 1u) / 2u;
  uint32_t Blocks = VlmBlockCount (Ref->Width, Ref->Height);
  uint32_t Crc = VlmViewCrc (Ref);
  uint32_t I;
  uint32_t Row;

  memset (C, 0, sizeof (*C));
  C->RefCrc = Crc;
  for (I = 0u; I < Blocks; I++) {
    Scratch[I] = (uint16_t)VlmBlockSum (Ref, I);
  }
  VlmCheck (Out, Crc, Scratch, &C->Check);
  for (Row = 0u; Row < Ref->Height; Row++) {
    const uint8_t *A = Out->Y + (size_t)Row * Out->YPitch;
    const uint8_t *B = Ref->Y + (size_t)Row * Ref->YPitch;

    for (I = 0u; I < Ref->Width; I++) {
      uint32_t Diff = (A[I] > B[I]) ? (uint32_t)(A[I] - B[I]) : (uint32_t)(B[I] - A[I]);

      if (Diff > C->Max) {
        C->Max = Diff;
      }
      if (Diff > 2u) {
        C->Gt2++;
      }
    }
  }
  for (Row = 0u; Row < Ch; Row++) {
    const uint8_t *A = Out->Uv + (size_t)Row * Out->UvPitch;
    const uint8_t *B = Ref->Uv + (size_t)Row * Ref->UvPitch;

    for (I = 0u; I < Cw2; I++) {
      uint32_t Diff = (A[I] > B[I]) ? (uint32_t)(A[I] - B[I]) : (uint32_t)(B[I] - A[I]);

      if (Diff > C->Max) {
        C->Max = Diff;
      }
      if (Diff > 2u) {
        C->Gt2++;
      }
    }
  }
  C->BitExact = (C->Max == 0u) ? 1u : 0u;
}

/*
 * 整段的结论里与帧数有关的那一条：输出帧数与参照帧数不同时判 fail（判据只有块和一项，帧数不符就不必再比），
 * first_bad 取较短一侧的长度，原因写输出帧数、参照的路径与参照帧数。FirstBad 是逐帧比较已经定下的第一张
 * 超差帧（没有时给 VCL_NONE，与调用方的 VCF_NO_INDEX 同值）：已经定下时保留它，不换成帧数。*FirstBadOut
 * 回写这一条用的 first_bad。帧数相符时回 VCF_PASS，不写原因、不动 *FirstBadOut。
 *
 * 不依赖设备：调用方（VlkRunLegacyFile）在逐帧比较之后调它，单测直接调。
 */
static inline uint32_t
VclFrameCountVerdict (uint32_t Frames, uint32_t RefFrames, const char *RefPath, uint32_t FirstBad,
                      uint32_t *FirstBadOut, char *Why, size_t Cap)
{
  if (FirstBadOut != NULL) {
    *FirstBadOut = FirstBad;
  }
  if (Frames == RefFrames) {
    return VCF_PASS;
  }
  if ((FirstBadOut != NULL) && (FirstBad == VCL_NONE)) {
    *FirstBadOut = (Frames < RefFrames) ? Frames : RefFrames;
  }
  snprintf (Why, Cap, "the output has %u frame(s), the reference %s holds %u frame(s)", (unsigned)Frames, RefPath,
            (unsigned)RefFrames);
  return VCF_FAIL;
}

/* ---- 整段摘要：按输出次序送帧 ------------------------------------------------------------------------------- */

/* 一段的摘要上下文。锚帧的输出比解码晚一帧，因此把它的字节留一份在这里，等下一次输出事件再送进去；
   同一时间只留一帧。 */
typedef struct {
  VDC_HASH Hash;
  uint8_t *Pending;
  size_t   PendingBytes;
  uint32_t Width;
  uint32_t Height;
  uint32_t ChromaStride;
  int      HavePending;
} VCL_HASH;

static inline void
VclHashFree (VCL_HASH *H)
{
  free (H->Pending);
  memset (H, 0, sizeof (*H));
}

/* 一段的开始：整段上下文清成初值，按这一段的显示尺寸备一帧的缓冲。回 1 = 可以送帧。 */
static inline int
VclHashBegin (VCL_HASH *H, uint32_t Width, uint32_t Height, char *Why, size_t Cap)
{
  memset (H, 0, sizeof (*H));
  H->Width = Width;
  H->Height = Height;
  H->ChromaStride = ((Width + 1u) / 2u) * 2u;
  H->PendingBytes = (size_t)Width * Height + (size_t)H->ChromaStride * ((Height + 1u) / 2u);
  H->Pending = (uint8_t *)malloc (H->PendingBytes);
  if (H->Pending == NULL) {
    snprintf (Why, Cap, "cannot allocate a %llu byte frame for the whole-stream md5",
              (unsigned long long)H->PendingBytes);
    return 0;
  }
  VdcHashInit (&H->Hash);
  return 1;
}

/* 一帧的可见区按 NV12 视图取出来送进摘要上下文；Anchor 为 1 表示这是锚帧（留到下一次输出事件）。 */
static inline void
VclHashPush (VCL_HASH *H, const VLM_VIEW *V, int Anchor, uint8_t Digest[VPA_MD5_DIGEST_BYTES])
{
  VDC_FRAME F;
  VDC_FRAME P;
  uint32_t  Row;

  memset (&F, 0, sizeof (F));
  F.Luma = V->Y;
  F.Chroma = V->Uv;
  F.Stride = V->YPitch;
  F.Width = V->Width;
  F.Height = V->Height;
  F.Layout = VDC_LAYOUT_NV12;
  if (Anchor == 0) {
    VdcHashFrame (&H->Hash, &F, Digest);
    return;
  }
  /* 先把上一张锚帧（它在输出次序上排在这一次输出之前）送进去，再留下这一张。 */
  if (H->HavePending != 0) {
    memset (&P, 0, sizeof (P));
    P.Luma = H->Pending;
    P.Chroma = H->Pending + (size_t)H->Width * H->Height;
    P.Stride = H->Width;
    P.Width = H->Width;
    P.Height = H->Height;
    P.Layout = VDC_LAYOUT_NV12;
    VdcHashFrame (&H->Hash, &P, Digest);
    H->HavePending = 0;
  }
  for (Row = 0u; Row < V->Height; Row++) {
    memcpy (H->Pending + (size_t)Row * H->Width, V->Y + (size_t)Row * V->YPitch, V->Width);
  }
  for (Row = 0u; Row < (V->Height + 1u) / 2u; Row++) {
    memcpy (H->Pending + (size_t)H->Width * H->Height + (size_t)Row * H->ChromaStride,
            V->Uv + (size_t)Row * V->UvPitch, H->ChromaStride);
  }
  H->HavePending = 1;
}

/* 段的末尾：补出留着的最后一张锚帧，给出整段摘要。 */
static inline void
VclHashEnd (VCL_HASH *H, char Hex[VPA_MD5_HEX_BYTES])
{
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];

  if (H->HavePending != 0) {
    VDC_FRAME P;

    memset (&P, 0, sizeof (P));
    P.Luma = H->Pending;
    P.Chroma = H->Pending + (size_t)H->Width * H->Height;
    P.Stride = H->Width;
    P.Width = H->Width;
    P.Height = H->Height;
    P.Layout = VDC_LAYOUT_NV12;
    VdcHashFrame (&H->Hash, &P, Digest);
    H->HavePending = 0;
  }
  VdcHashStreamFinal (&H->Hash, Digest);
  VdcHex (Digest, Hex);
}

#endif /* VDECPROBE_CONFLEGACY_H */

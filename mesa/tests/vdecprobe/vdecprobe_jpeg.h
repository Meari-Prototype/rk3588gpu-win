/*
 * vdecprobe_jpeg.h：JPEG 的 Host 解析（标记走读造三个 DXVA 结构）、-jpeg 组（直接提交到 rkjpegd 节点）、
 * -jpegreject 组与 -dump 的 JPEG 部分。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * Host 解析（纯逻辑段）：DXVA 的 MJPEG 三个结构（SDK um/dxva.h 的 DXVA_PicParams_MJPEG、DXVA_QMatrix_MJPEG、
 * DXVA_HuffmanTable_MJPEG）只放帧级的值，宿主从码流里取出来填；本段从 SOI 起按段长逐段走：
 *   - DQT：按表号 Tq 原样（Z 字形次序）写进 quantvals[Tq]（8 位表按字节、16 位表按大端两字节）；
 *   - DHT：按类别 Tc 与表号 Th 写 bits_dc/table_dc[Th] 或 bits_ac/table_ac[Th]（码流里没有 DHT 时不交霍夫曼表，
 *     加速器按 T.81 附录 K 的缺省表解，DXVA 说明页 ns-dxva-dxva_huffmantable_mjpeg 的约定）；
 *   - SOFn（C0～CF 里除 C4、C8、CC）：尺寸、精度、分量号、采样因子与量化表号；
 *   - DRI：restartInterval；
 *   - SOS：scanOffset[k] 是第 k 个扫描的 SOS 标记（FF DA）在码流里的偏移，scanSize[k] 到这一扫描的熵编码段之后的
 *     下一个标记为止；最后一个扫描到码流末尾（含 EOI），与寄存器库单测的 testorig.jpg 输入同一取法。多扫描图
 *     （渐进）最多记 4 个扫描，寄存器库按 scanSize[1..3] 非 0 拒绝。
 * 码流交整份文件（从 SOI 起）。采样按各分量的 H、V 定：单分量为灰度；三分量且 Cb、Cr 都是 1x1 时按 Y 的 2x2、
 * 2x1、1x1 定 4:2:0、4:2:2、4:4:4；其余为"其它"。profile 取 MJPEG_VLD 的同名采样，灰度取 4:2:0（硬件只写亮度，
 * 色度由调用方填 0x80）；"其它"按 Y 的因子取最近的一个，交给寄存器库判。
 *
 * 4096x4096 的图运行时拼出（VpjSpliceBig）：内置图 k_vdvj_tile（256x256、4:2:0、每个 MCU 行一个重启间隔）的
 * 帧头照抄、SOF 换成 4096x4096；大图第 r 个 MCU 行是 16 份小图第 r % 16 个重启间隔，间隔之间按序插 RST0～RST7。
 * 每个重启间隔从 DC 预测 0 起、字节对齐收尾，原样搬过去仍是合法码流（生成脚本按同一算法拼出、Pillow 解出与
 * 16x16 份小图相同，长度与 CRC32 写在 vdecprobe_jpeg_vectors.h，单测核对）。
 *
 * -jpeg 组（设备段）：每张内置图与 4096x4096 的拼图 → Host 解析 → 寄存器库 vcodec_jpeg_build（码流块、每帧辅助块里
 * 的 1,280 字节表缓冲、NV12 输出：行距 align(宽, 16)，色度偏移 行距 × align(高, 16)）→ 在 rkjpegd 节点的上下文上
 * 提交（vdecprobe_vlunit.h）→ 读回 NV12，与 WIC（CLSID_WICImagingFactory 的 JPEG 解码器，平面 YCbCr 输出，
 * IWICPlanarBitmapSourceTransform）在 CPU 上解出的结果比 PSNR：亮度与色度都不低于 40 dB 判通过。WIC 给的色度
 * 是原采样，4:2:2 与 4:4:4 换成 4:2:0 时按两种取法各算一次（相邻两行或 2x2 平均、取左上那一个），取较高的一个
 * 作色度的判据，两个读数都写进 INFO（硬件转 NV12 用哪种取法没有资料，读数回答它）。灰度图另核色度全为 0x80
 * （硬件不写色度，提交之前由本段填）。每张一行 TEST jpeg-<名>。
 *
 * -jpegreject 组：四张硬件不支持的图（算术编码、12 位、两张渐进）→ Host 解析 → 寄存器库（假地址，不建设备）→
 * 库应拒绝且原因码短名与内置表相同。每张一行 TEST jpegreject-<名>。不要设备，电脑上也能运行。
 *
 * 文件一侧（-jpeg -file，一份文件一段一帧）：VpjFrameInfo 走一遍标记段取帧头概览（分量数与扫描数不设上限，
 * 只含表的简略格式也走得完），VpjFileReject 按库的判定次序核能力（分量数、位深、尺寸、采样、扫描数、SOF），
 * 两者都在纯逻辑段里，建段（VcfBuildJpeg）与单测共用。VpjFileImage 是设备段的"按段执行"入口：调用方给好
 * VpjParse 的结果、WIC 的参照与段的字节，它在 RKJPEGD 的上下文上提交这一帧并按 -jpeg 组的判据判 PSNR
 * （VpjJudgeNv12），不写 TEST 行（CONF 行由 vdecprobe_filedec.h 的 RunJpegFile 写）。
 *
 * 纯逻辑段只依赖 C 标准头、<windows.h>、<dxva.h> 与 vdecprobe_jpeg_vectors.h；vdecprobe_test_conf_priv.h 定义
 * VDECPROBE_JPEG_PURE 后只包含它做单测。设备段是 vdecprobe.c 的一部分：在 vdecprobe_vlunit.h 之后包含。
 */
#ifndef VDECPROBE_JPEG_H
#define VDECPROBE_JPEG_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <dxva.h>

#include "vdecprobe_jpeg_vectors.h"

/* 采样，与 vdecprobe_jpeg_vectors.h 的 Sampling 同值。 */
#define VPJ_SAMP_420   0u
#define VPJ_SAMP_422   1u
#define VPJ_SAMP_444   2u
#define VPJ_SAMP_GRAY  3u
#define VPJ_SAMP_OTHER 4u

#define VPJ_PSNR_MIN   40.0     /* -jpeg 的判据：亮度与色度的 PSNR 都不低于它（dB） */
#define VPJ_PSNR_SAME  99.99    /* 两者完全相同时写的 PSNR */

/* 一张图的 Host 解析结果。 */
typedef struct {
  DXVA_PicParams_MJPEG    Pp;
  DXVA_QMatrix_MJPEG      Qm;
  DXVA_HuffmanTable_MJPEG Huff;
  int                     HaveQm;      /* 码流里有 DQT */
  int                     HaveHuff;    /* 码流里有 DHT；为 0 时不交霍夫曼表 */
  uint32_t                SofMarker;   /* SOF 标记的第二字节（基线 0xC0）；0 = 没有 SOF */
  uint32_t                Width;
  uint32_t                Height;
  uint32_t                Components;
  uint8_t                 H[4];
  uint8_t                 V[4];
  uint32_t                Sampling;    /* VPJ_SAMP_* */
  uint32_t                ScanCount;   /* 码流里的扫描数（可以多于 4，只记前 4 个） */
  uint8_t                 SosTdTa[4];  /* 第一个 SOS 里各分量的 Td/Ta 字节（低 4 位是 AC 表号）；
                                          0xFF = 没有记到（分量少于 4 个或没有 SOS） */
} VPJ_PARSE;

/* CRC32（多项式 0xEDB88320，初值与结尾取反），与 zlib.crc32 同值。 */
static inline uint32_t
VpjCrc32 (const uint8_t *Data, size_t Bytes)
{
  uint32_t Crc = 0xFFFFFFFFu;
  size_t   I;
  unsigned Bit;

  for (I = 0u; I < Bytes; I++) {
    Crc ^= Data[I];
    for (Bit = 0u; Bit < 8u; Bit++) {
      Crc = ((Crc & 1u) != 0u) ? ((Crc >> 1) ^ 0xEDB88320u) : (Crc >> 1);
    }
  }
  return ~Crc;
}

/* 熵编码段从 Pos 起延伸到下一个不是填充（FF 00）也不是 RSTn 的标记；回该标记的偏移（找不到回 Len）。 */
static inline uint32_t
VpjEntropyEnd (const uint8_t *Buf, uint32_t Len, uint32_t Pos)
{
  while (Pos + 1u < Len) {
    if ((Buf[Pos] == 0xFFu) && (Buf[Pos + 1u] != 0x00u) && ((Buf[Pos + 1u] < 0xD0u) || (Buf[Pos + 1u] > 0xD7u))) {
      return Pos;
    }
    Pos++;
  }
  return Len;
}

/* 按 SOF 的采样因子定采样。 */
static inline uint32_t
VpjSamplingOf (const VPJ_PARSE *P)
{
  if (P->Components == 1u) {
    return VPJ_SAMP_GRAY;
  }
  if ((P->Components == 3u) && (P->H[1] == 1u) && (P->V[1] == 1u) && (P->H[2] == 1u) && (P->V[2] == 1u)) {
    if ((P->H[0] == 2u) && (P->V[0] == 2u)) {
      return VPJ_SAMP_420;
    }
    if ((P->H[0] == 2u) && (P->V[0] == 1u)) {
      return VPJ_SAMP_422;
    }
    if ((P->H[0] == 1u) && (P->V[0] == 1u)) {
      return VPJ_SAMP_444;
    }
  }
  return VPJ_SAMP_OTHER;
}

/* 交寄存器库与选 profile 用的采样（0 = 4:2:0，1 = 4:2:2，2 = 4:4:4，与 VCODEC_JPEG_SAMP_* 同值）：灰度取 4:2:0，
   "其它"按 Y 的因子取最近的一个。 */
static inline uint32_t
VpjProfileSampling (const VPJ_PARSE *P)
{
  switch (P->Sampling) {
  case VPJ_SAMP_420:
  case VPJ_SAMP_GRAY:
    return 0u;
  case VPJ_SAMP_422:
    return 1u;
  case VPJ_SAMP_444:
    return 2u;
  default:
    if ((P->H[0] == 2u) && (P->V[0] == 2u)) {
      return 0u;
    }
    return ((P->H[0] == 2u) && (P->V[0] == 1u)) ? 1u : 2u;
  }
}

static inline const char *
VpjSamplingName (uint32_t Sampling)
{
  static const char *k_names[5] = { "4:2:0", "4:2:2", "4:4:4", "gray", "other" };

  return (Sampling < 5u) ? k_names[Sampling] : "?";
}

/* 一份 JPEG 文件的帧头概览：走一遍标记段，只为建段时核能力与写 CONF-SCAN 的读数。与
   VPJ_PARSE 的差别是不设上限：分量数可以是 255、扫描数可以多于 4，都照原值记下（VpjParse 的
   四分量、四扫描是解码路径的取法，超出即报错，判定"能力之外"要用这里的原值）。HaveSof 为 0
   表示整份文件没有帧头，即 T.83 的 B1 一类只含表的简略格式：T.81 的简略格式有两类，只含表的
   简略格式在第 B.5 节，压缩图像数据的简略格式在第 B.4 节，完整交换格式在第 B.2、B.3 节
   [参考: ext-src/itu-t81-w3c/itu-t81.pdf:31]。 */
typedef struct {
  int      HaveSof;      /* 1 = 走到了 SOF */
  int      HaveSos;      /* 1 = 走到了 SOS */
  uint32_t SofMarker;    /* SOF 标记的第二字节（基线 0xC0）；0 = 没有 SOF */
  uint32_t Precision;    /* SOF 的样本精度（8、12、16） */
  uint32_t Width;
  uint32_t Height;
  uint32_t Components;   /* SOF 的分量数，原值 */
  uint32_t H[4];         /* 前四个分量的采样因子；只有一个分量时只有 H[0]、V[0] */
  uint32_t V[4];
  uint32_t ScanCount;    /* SOS 的个数，原值 */
  uint32_t ScanOffset;   /* 第一个 SOS 的偏移 */
} VPJ_FRAME_INFO;

/* 走读一份文件的标记段，填 F。回 1 = 走到了 EOI；0 = 码流不成立，Why 写原因与偏移。
   与 VpjParse 同一读法（同一个 VpjEntropyEnd 跳过熵编码段），只是分量数与扫描数不设上限。
   没有 SOF 也没有 SOS 不算错：只含表的简略格式就是这样一份文件。 */
static inline int
VpjFrameInfo (const uint8_t *Buf, uint32_t Len, VPJ_FRAME_INFO *F, char *Why, size_t Cap)
{
  uint32_t Pos = 2u;

  memset (F, 0, sizeof (*F));
  if ((Len < 4u) || (Buf[0] != 0xFFu) || (Buf[1] != 0xD8u)) {
    snprintf (Why, Cap, "the data does not start with SOI (FF D8)");
    return 0;
  }
  while (Pos + 1u < Len) {
    uint32_t M, SegLen;
    const uint8_t *Body;

    if (Buf[Pos] != 0xFFu) {
      snprintf (Why, Cap, "byte 0x%02X at offset %u is not a marker", (unsigned)Buf[Pos], (unsigned)Pos);
      return 0;
    }
    while ((Pos + 1u < Len) && (Buf[Pos + 1u] == 0xFFu)) {
      Pos++;                                       /* 标记前的填充 FF */
    }
    M = Buf[Pos + 1u];
    if (M == 0xD9u) {
      break;
    }
    if ((M == 0xD8u) || (M == 0x01u) || ((M >= 0xD0u) && (M <= 0xD7u))) {
      Pos += 2u;
      continue;
    }
    if (Pos + 4u > Len) {
      snprintf (Why, Cap, "marker FF %02X at offset %u has no length", (unsigned)M, (unsigned)Pos);
      return 0;
    }
    SegLen = ((uint32_t)Buf[Pos + 2u] << 8) | Buf[Pos + 3u];
    if ((SegLen < 2u) || (Pos + 2u + SegLen > Len)) {
      /* 末段被截断的 SOS：采集到的流常在半路截断，库按 sos.length 拒（SCAN），主机侧仍要把帧头读出来，
         把段长收到剩下的字节、扫描长度按到末尾算；其它段的段长越界仍是码流不成立。 */
      if ((M == 0xDAu) && (SegLen >= 2u)) {
        SegLen = Len - Pos - 2u;
      } else {
        snprintf (Why, Cap, "segment FF %02X at offset %u has length %u past the end", (unsigned)M, (unsigned)Pos,
                  (unsigned)SegLen);
        return 0;
      }
    }
    Body = Buf + Pos + 4u;
    SegLen -= 2u;
    if ((M >= 0xC0u) && (M <= 0xCFu) && (M != 0xC4u) && (M != 0xC8u) && (M != 0xCCu)) {   /* SOFn */
      uint32_t Nf, I;

      if (SegLen < 6u) {
        snprintf (Why, Cap, "SOF%X at offset %u is %u bytes", (unsigned)(M - 0xC0u), (unsigned)Pos, (unsigned)SegLen);
        return 0;
      }
      Nf = Body[5];
      if ((Nf == 0u) || (SegLen < 6u + 3u * Nf)) {
        snprintf (Why, Cap, "SOF%X at offset %u has %u component(s) in %u bytes", (unsigned)(M - 0xC0u),
                  (unsigned)Pos, (unsigned)Nf, (unsigned)SegLen);
        return 0;
      }
      F->HaveSof = 1;
      F->SofMarker = M;
      F->Precision = Body[0];
      F->Height = ((uint32_t)Body[1] << 8) | Body[2];
      F->Width = ((uint32_t)Body[3] << 8) | Body[4];
      F->Components = Nf;
      for (I = 0u; (I < Nf) && (I < 4u); I++) {
        F->H[I] = (uint32_t)Body[7u + 3u * I] >> 4;
        F->V[I] = (uint32_t)Body[7u + 3u * I] & 15u;
      }
    } else if (M == 0xDAu) {                         /* SOS 与其后的熵编码段 */
      if (F->HaveSos == 0) {
        F->ScanOffset = Pos;
      }
      F->HaveSos = 1;
      F->ScanCount++;
      Pos = VpjEntropyEnd (Buf, Len, Pos + 4u + SegLen);
      continue;
    }
    Pos += 2u + 2u + SegLen;
  }
  return 1;
}

/* 能力核对：按寄存器库的判定次序（docs/video/decode-regs/jpeg/reference.md 第 5 节的第 2～5、
   7、11 步）看一份文件的帧头，回 1 = 能力之外，原因写进 Why（字段与取值）。步次与库相同，
   因此扫描报出的第一项与库报出的是同一项：
     - 没有帧头（只含表的简略格式）；
     - numComponents 不是 1 或 3；
     - bitDepth 不是 8；
     - 宽或高不在 16～4096；
     - 扫描不是 1（库的第 7 步，scanSize[1..3] 非 0 即拒）；
     - 采样不是硬件写表的 4:2:0、4:2:2、4:4:4（三分量时 Cb、Cr 必须是 1×1，Y 按因子定）；
     - SOF 不是基线 0xC0（算术、渐进、无损、12 位与扩展顺序的 SOF1 都不行）。
   库的第 5 步 SAMPLING 核的是调用方给的 In->Sampling，不核流里的采样因子，这一步因此在本函数里
   永不拒绝；流里的采样因子在库的第 11 步随 SOF 一起核，所以三分量的采样核对排在扫描数之后，
   多扫描而采样也不合的流先报 MULTI_SCAN，与库一致。硬件的采样由解码 profile 定，而 -jpeg -file
   的 profile 由本文件的 VpjProfileSampling 按 Y 的因子取，所以这里核的就是"能不能按某一档
   4:2:0/4:2:2/4:4:4 解"。 */
static inline int
VpjFileReject (const VPJ_FRAME_INFO *F, char *Why, size_t Cap)
{
  if (F->HaveSof == 0) {
    snprintf (Why, Cap, "no frame header (tables-only abbreviated format)");
    return 1;
  }
  if ((F->Components != 1u) && (F->Components != 3u)) {
    snprintf (Why, Cap, "num_components = %u (rkjpegd decodes 1 or 3)", (unsigned)F->Components);
    return 1;
  }
  if (F->Precision != 8u) {
    snprintf (Why, Cap, "bit_depth = %u (rkjpegd decodes 8)", (unsigned)F->Precision);
    return 1;
  }
  if ((F->Width < 16u) || (F->Width > 4096u)) {
    snprintf (Why, Cap, "width = %u (rkjpegd takes 16 to 4096)", (unsigned)F->Width);
    return 1;
  }
  if ((F->Height < 16u) || (F->Height > 4096u)) {
    snprintf (Why, Cap, "height = %u (rkjpegd takes 16 to 4096)", (unsigned)F->Height);
    return 1;
  }
  if (F->ScanCount != 1u) {
    snprintf (Why, Cap, "scan count = %u (rkjpegd takes one scan)", (unsigned)F->ScanCount);
    return 1;
  }
  if (F->Components == 3u) {
    uint32_t H0 = F->H[0], V0 = F->V[0];
    int SamplingOk = (((H0 == 2u) && (V0 == 2u)) || ((H0 == 2u) && (V0 == 1u)) || ((H0 == 1u) && (V0 == 1u)));

    if ((F->H[1] != 1u) || (F->V[1] != 1u) || (F->H[2] != 1u) || (F->V[2] != 1u) || (SamplingOk == 0)) {
      snprintf (Why, Cap, "sampling = %ux%u,%ux%u,%ux%u (rkjpegd takes 4:2:0, 4:2:2 or 4:4:4)",
                (unsigned)F->H[0], (unsigned)F->V[0], (unsigned)F->H[1], (unsigned)F->V[1], (unsigned)F->H[2],
                (unsigned)F->V[2]);
      return 1;
    }
  }
  if (F->SofMarker != 0xC0u) {
    snprintf (Why, Cap, "sof marker = FF %02X (rkjpegd takes the baseline SOF0)", (unsigned)F->SofMarker);
    return 1;
  }
  return 0;
}

/* 走读一张 JPEG，填 P。回 1 = 走到了 SOS（至少一个扫描）；0 = 码流不成立，Why 写原因与偏移。 */
static inline int
VpjParse (const uint8_t *Buf, uint32_t Len, VPJ_PARSE *P, char *Why, size_t Cap)
{
  uint32_t Pos = 2u;
  uint32_t I;

  memset (P, 0, sizeof (*P));
  for (I = 0u; I < 4u; I++) {
    P->SosTdTa[I] = 0xFFu;
  }
  if ((Len < 4u) || (Buf[0] != 0xFFu) || (Buf[1] != 0xD8u)) {
    snprintf (Why, Cap, "the data does not start with SOI (FF D8)");
    return 0;
  }
  while (Pos + 1u < Len) {
    uint32_t M, SegLen;
    const uint8_t *Body;

    if (Buf[Pos] != 0xFFu) {
      snprintf (Why, Cap, "byte 0x%02X at offset %u is not a marker", (unsigned)Buf[Pos], (unsigned)Pos);
      return 0;
    }
    while ((Pos + 1u < Len) && (Buf[Pos + 1u] == 0xFFu)) {
      Pos++;                                       /* 标记前的填充 FF */
    }
    M = Buf[Pos + 1u];
    if (M == 0xD9u) {
      break;
    }
    if ((M == 0xD8u) || (M == 0x01u) || ((M >= 0xD0u) && (M <= 0xD7u))) {
      Pos += 2u;
      continue;
    }
    if (Pos + 4u > Len) {
      snprintf (Why, Cap, "marker FF %02X at offset %u has no length", (unsigned)M, (unsigned)Pos);
      return 0;
    }
    SegLen = ((uint32_t)Buf[Pos + 2u] << 8) | Buf[Pos + 3u];
    if ((SegLen < 2u) || (Pos + 2u + SegLen > Len)) {
      /* 末段被截断的 SOS：采集到的流常在半路截断，库按 sos.length 拒（SCAN），主机侧仍要把帧头读出来，
         把段长收到剩下的字节、扫描长度按到末尾算；其它段的段长越界仍是码流不成立。 */
      if ((M == 0xDAu) && (SegLen >= 2u)) {
        SegLen = Len - Pos - 2u;
      } else {
        snprintf (Why, Cap, "segment FF %02X at offset %u has length %u past the end", (unsigned)M, (unsigned)Pos,
                  (unsigned)SegLen);
        return 0;
      }
    }
    Body = Buf + Pos + 4u;
    SegLen -= 2u;
    if (M == 0xDBu) {                                /* DQT */
      uint32_t Q = 0u;

      while (Q < SegLen) {
        uint32_t Pq = Body[Q] >> 4, Tq = Body[Q] & 15u, N = Pq ? 128u : 64u;

        if ((Tq > 3u) || (Q + 1u + N > SegLen)) {
          snprintf (Why, Cap, "DQT at offset %u: table %u (precision %u) does not fit", (unsigned)Pos, (unsigned)Tq,
                    (unsigned)Pq);
          return 0;
        }
        for (I = 0u; I < 64u; I++) {
          P->Qm.quantvals[Tq][I] = (UINT16)(Pq ? (((uint32_t)Body[Q + 1u + 2u * I] << 8) | Body[Q + 2u + 2u * I])
                                               : Body[Q + 1u + I]);
        }
        P->HaveQm = 1;
        Q += 1u + N;
      }
    } else if (M == 0xC4u) {                         /* DHT */
      uint32_t Q = 0u;

      while (Q < SegLen) {
        uint32_t Tc = Body[Q] >> 4, Th = Body[Q] & 15u, N = 0u;

        if ((Tc > 1u) || (Th > 3u) || (Q + 17u > SegLen)) {
          snprintf (Why, Cap, "DHT at offset %u: class %u table %u does not fit", (unsigned)Pos, (unsigned)Tc,
                    (unsigned)Th);
          return 0;
        }
        for (I = 0u; I < 16u; I++) {
          N += Body[Q + 1u + I];
        }
        if ((N > 256u) || (Q + 17u + N > SegLen)) {
          snprintf (Why, Cap, "DHT at offset %u: %u values do not fit", (unsigned)Pos, (unsigned)N);
          return 0;
        }
        if (Tc == 0u) {
          memcpy (P->Huff.bits_dc[Th], Body + Q + 1u, 16u);
          memset (P->Huff.table_dc[Th], 0, 256u);
          memcpy (P->Huff.table_dc[Th], Body + Q + 17u, N);
        } else {
          memcpy (P->Huff.bits_ac[Th], Body + Q + 1u, 16u);
          memset (P->Huff.table_ac[Th], 0, 256u);
          memcpy (P->Huff.table_ac[Th], Body + Q + 17u, N);
        }
        P->HaveHuff = 1;
        Q += 17u + N;
      }
    } else if ((M >= 0xC0u) && (M <= 0xCFu) && (M != 0xC4u) && (M != 0xC8u) && (M != 0xCCu)) {   /* SOFn */
      uint32_t Nf;

      if (SegLen < 6u) {
        snprintf (Why, Cap, "SOF%X at offset %u is %u bytes", (unsigned)(M - 0xC0u), (unsigned)Pos, (unsigned)SegLen);
        return 0;
      }
      Nf = Body[5];
      if ((Nf == 0u) || (Nf > 4u) || (SegLen < 6u + 3u * Nf)) {
        snprintf (Why, Cap, "SOF%X at offset %u has %u components in %u bytes", (unsigned)(M - 0xC0u), (unsigned)Pos,
                  (unsigned)Nf, (unsigned)SegLen);
        return 0;
      }
      P->SofMarker = M;
      P->Pp.bitDepth = Body[0];
      P->Height = ((uint32_t)Body[1] << 8) | Body[2];
      P->Width = ((uint32_t)Body[3] << 8) | Body[4];
      P->Components = Nf;
      for (I = 0u; I < Nf; I++) {
        P->Pp.componentIdentifier[I] = Body[6u + 3u * I];
        P->H[I] = (uint8_t)(Body[7u + 3u * I] >> 4);
        P->V[I] = (uint8_t)(Body[7u + 3u * I] & 15u);
        P->Pp.quantizationTableSelector[I] = Body[8u + 3u * I];
      }
    } else if (M == 0xDDu) {                         /* DRI */
      if (SegLen < 2u) {
        snprintf (Why, Cap, "DRI at offset %u is %u bytes", (unsigned)Pos, (unsigned)SegLen);
        return 0;
      }
      P->Pp.restartInterval = (USHORT)(((uint32_t)Body[0] << 8) | Body[1]);
    } else if (M == 0xDAu) {                         /* SOS 与其后的熵编码段 */
      uint32_t End = VpjEntropyEnd (Buf, Len, Pos + 4u + SegLen);

      if (P->ScanCount < 4u) {
        P->Pp.scanOffset[P->ScanCount] = Pos;
        P->Pp.scanSize[P->ScanCount] = End - Pos;
      }
      if (P->ScanCount == 0u) {
        uint32_t Ns = (SegLen != 0u) ? Body[0] : 0u;

        if ((Ns >= 1u) && (Ns <= 4u) && (SegLen >= 1u + 2u * Ns)) {
          for (I = 0u; I < Ns; I++) {
            P->SosTdTa[I] = Body[2u + 2u * I];
          }
        }
      }
      P->ScanCount++;
      Pos = End;
      continue;
    }
    Pos += 2u + 2u + SegLen;
  }
  if (P->ScanCount == 0u) {
    snprintf (Why, Cap, "no SOS (FF DA) before the end of the %u-byte data", (unsigned)Len);
    return 0;
  }
  if (P->SofMarker == 0u) {
    snprintf (Why, Cap, "no SOF before the first SOS at offset %u", (unsigned)P->Pp.scanOffset[0]);
    return 0;
  }
  /* 最后一个记下的扫描到码流末尾（含 EOI）。 */
  I = (P->ScanCount < 4u) ? P->ScanCount - 1u : 3u;
  if (P->ScanCount <= 4u) {
    P->Pp.scanSize[I] = Len - P->Pp.scanOffset[I];
  }
  P->Pp.width = P->Width;
  P->Pp.height = P->Height;
  P->Pp.numComponents = (UCHAR)P->Components;
  P->Pp.statusReportFeedbackNumber = 1u;
  P->Sampling = VpjSamplingOf (P);
  return 1;
}

/* 拼 4096 一类的大图（算法见文件头）。Out 的容量至少 Cap 字节；回 1 = 拼成，*Bytes 是长度。 */
static inline int
VpjSpliceBig (const uint8_t *Tile, uint32_t TileBytes, uint32_t W, uint32_t H, uint8_t *Out, uint32_t Cap,
              uint32_t *Bytes, char *Why, size_t WhyCap)
{
  VPJ_PARSE P;
  uint32_t  Mcu, Rows, Cols, R, C, K, I, N = 0u, Head, EntropyStart, Pos;
  uint32_t  IvStart[256], IvLen[256], IvCount = 0u, Sof = 0u;

  *Bytes = 0u;
  if (VpjParse (Tile, TileBytes, &P, Why, WhyCap) == 0) {
    return 0;
  }
  if ((P.Sampling != VPJ_SAMP_420) || (P.ScanCount != 1u) || ((P.Width % 16u) != 0u) || ((P.Height % 16u) != 0u) ||
      ((W % P.Width) != 0u) || ((H % 16u) != 0u) || (P.Pp.restartInterval != P.Width / 16u)) {
    snprintf (Why, WhyCap, "the tile is %ux%u %s with %u scan(s) and restart interval %u; a 4:2:0 tile with one restart "
              "interval per MCU row is needed", (unsigned)P.Width, (unsigned)P.Height, VpjSamplingName (P.Sampling),
              (unsigned)P.ScanCount, (unsigned)P.Pp.restartInterval);
    return 0;
  }
  Mcu = 16u;
  Rows = P.Height / Mcu;
  Cols = W / P.Width;
  /* 帧头：SOI 到 SOS 段末尾照抄，记下 SOF 的位置以改尺寸。 */
  Head = P.Pp.scanOffset[0] + 2u + (((uint32_t)Tile[P.Pp.scanOffset[0] + 2u] << 8) | Tile[P.Pp.scanOffset[0] + 3u]);
  for (Pos = 2u; Pos < P.Pp.scanOffset[0];) {
    uint32_t M = Tile[Pos + 1u];
    uint32_t L = ((uint32_t)Tile[Pos + 2u] << 8) | Tile[Pos + 3u];

    if (M == 0xC0u) {
      Sof = Pos;
    }
    Pos += 2u + L;
  }
  EntropyStart = Head;
  for (Pos = EntropyStart; Pos + 1u < TileBytes;) {
    if ((Tile[Pos] == 0xFFu) && (Tile[Pos + 1u] >= 0xD0u) && (Tile[Pos + 1u] <= 0xD7u)) {
      if (IvCount >= 256u) {
        break;
      }
      IvStart[IvCount] = EntropyStart;
      IvLen[IvCount++] = Pos - EntropyStart;
      Pos += 2u;
      EntropyStart = Pos;
      continue;
    }
    if ((Tile[Pos] == 0xFFu) && (Tile[Pos + 1u] == 0xD9u)) {
      break;
    }
    Pos++;
  }
  if (IvCount < 256u) {
    IvStart[IvCount] = EntropyStart;
    IvLen[IvCount++] = Pos - EntropyStart;
  }
  if ((Sof == 0u) || (IvCount != Rows)) {
    snprintf (Why, WhyCap, "the tile has %u restart interval(s) for %u MCU rows (SOF at %u)", (unsigned)IvCount,
              (unsigned)Rows, (unsigned)Sof);
    return 0;
  }
  if (Head > Cap) {
    snprintf (Why, WhyCap, "the output buffer of %u bytes is too small", (unsigned)Cap);
    return 0;
  }
  memcpy (Out, Tile, Head);
  Out[Sof + 5u] = (uint8_t)(H >> 8);
  Out[Sof + 6u] = (uint8_t)H;
  Out[Sof + 7u] = (uint8_t)(W >> 8);
  Out[Sof + 8u] = (uint8_t)W;
  N = Head;
  K = 0u;
  for (R = 0u; R < H / Mcu; R++) {
    for (C = 0u; C < Cols; C++) {
      I = R % Rows;
      if (N + 2u + IvLen[I] + 2u > Cap) {
        snprintf (Why, WhyCap, "the output buffer of %u bytes is too small", (unsigned)Cap);
        return 0;
      }
      if (K != 0u) {
        Out[N++] = 0xFFu;
        Out[N++] = (uint8_t)(0xD0u + ((K - 1u) & 7u));
      }
      memcpy (Out + N, Tile + IvStart[I], IvLen[I]);
      N += IvLen[I];
      K++;
    }
  }
  Out[N++] = 0xFFu;
  Out[N++] = 0xD9u;
  *Bytes = N;
  return 1;
}

/* 平面差的平方和（宽 W、高 Hh 字节）。 */
static inline uint64_t
VpjSse (const uint8_t *A, size_t AStride, const uint8_t *B, size_t BStride, uint32_t W, uint32_t Hh)
{
  uint64_t Sum = 0u;
  uint32_t X, Y;

  for (Y = 0u; Y < Hh; Y++) {
    for (X = 0u; X < W; X++) {
      int D = (int)A[(size_t)Y * AStride + X] - (int)B[(size_t)Y * BStride + X];

      Sum += (uint64_t)(D * D);
    }
  }
  return Sum;
}

/* PSNR（8 位，峰值 255）；Count 个样本的平方和为 0 时回 VPJ_PSNR_SAME。 */
static inline double
VpjPsnr (uint64_t Sse, uint64_t Count)
{
  if ((Sse == 0u) || (Count == 0u)) {
    return VPJ_PSNR_SAME;
  }
  return 10.0 * log10 (255.0 * 255.0 * (double)Count / (double)Sse);
}

/* 把原采样的一个色度平面（宽 Sw、高 Sh）换成 4:2:0 的大小（宽 Dw、高 Dh）。Avg 非 0 时取相邻两行（4:2:2）或 2x2
   （4:4:4）的平均（四舍五入），为 0 时取左上那一个；源已是 4:2:0 时原样拷。越界的源坐标夹到最后一行或列。 */
static inline void
VpjChromaTo420 (const uint8_t *Src, uint32_t Sw, uint32_t Sh, uint8_t *Dst, uint32_t Dw, uint32_t Dh, int Avg)
{
  uint32_t X, Y;
  uint32_t Fx = (Sw >= 2u * Dw - 1u && Sw > Dw) ? 2u : 1u;
  uint32_t Fy = (Sh >= 2u * Dh - 1u && Sh > Dh) ? 2u : 1u;

  for (Y = 0u; Y < Dh; Y++) {
    for (X = 0u; X < Dw; X++) {
      uint32_t X0 = (X * Fx < Sw) ? X * Fx : Sw - 1u;
      uint32_t Y0 = (Y * Fy < Sh) ? Y * Fy : Sh - 1u;
      uint32_t X1 = (X0 + Fx - 1u < Sw) ? X0 + Fx - 1u : Sw - 1u;
      uint32_t Y1 = (Y0 + Fy - 1u < Sh) ? Y0 + Fy - 1u : Sh - 1u;

      if ((Avg == 0) || ((Fx == 1u) && (Fy == 1u))) {
        Dst[(size_t)Y * Dw + X] = Src[(size_t)Y0 * Sw + X0];
      } else {
        uint32_t S = (uint32_t)Src[(size_t)Y0 * Sw + X0] + Src[(size_t)Y0 * Sw + X1] + Src[(size_t)Y1 * Sw + X0] +
                     Src[(size_t)Y1 * Sw + X1];

        Dst[(size_t)Y * Dw + X] = (uint8_t)((S + 2u) / 4u);
      }
    }
  }
}

#if !defined (VDECPROBE_JPEG_PURE) || defined (VDECPROBE_JPEG_WIC)
/* ============================================================================================================
 * WIC 参照：设备段用它；另定义 VDECPROBE_JPEG_WIC 时单独编入（电脑上核对 WIC 一步用，要链 ole32）
 * ========================================================================================================= */

#include <wincodec.h>

/* WIC 的类号与接口号、平面格式，照 SDK um/wincodec.h 的 DEFINE_GUID 本地固化（不依赖导入库给出 GUID 的定义）。 */
static const GUID k_vpjClsidWicFactory = { 0xcacaf262u, 0x9370u, 0x4615u,
  { 0xa1u, 0x3bu, 0x9fu, 0x55u, 0x39u, 0xdau, 0x4cu, 0x0au } };
static const GUID k_vpjIidWicFactory = { 0xec5ec8a9u, 0xc395u, 0x4314u,
  { 0x9cu, 0x77u, 0x54u, 0xd7u, 0xa9u, 0x35u, 0xffu, 0x70u } };
static const GUID k_vpjIidPlanarTransform = { 0x3aff9cceu, 0xbe95u, 0x4303u,
  { 0xb9u, 0x27u, 0xe7u, 0xd1u, 0x6fu, 0xf4u, 0xa6u, 0x13u } };
static const GUID k_vpjFmt8bppY = { 0x91b4db54u, 0x2df9u, 0x42f0u,
  { 0xb4u, 0x49u, 0x29u, 0x09u, 0xbbu, 0x3du, 0xf8u, 0x8eu } };
static const GUID k_vpjFmt8bppCb = { 0x1339f224u, 0x6bfeu, 0x4c3eu,
  { 0x93u, 0x02u, 0xe4u, 0xf3u, 0xa6u, 0xd0u, 0xcau, 0x2au } };
static const GUID k_vpjFmt8bppCr = { 0xb8145053u, 0x2116u, 0x49f0u,
  { 0x88u, 0x35u, 0xedu, 0x84u, 0x4bu, 0x20u, 0x5cu, 0x51u } };
static const GUID k_vpjFmt8bppGray = { 0x6fddc324u, 0x4e03u, 0x4bfeu,
  { 0xb1u, 0x85u, 0x3du, 0x77u, 0x76u, 0x8du, 0xc9u, 0x08u } };

/* WIC 在 CPU 上解出的参照：亮度 W x H；色度按 4:2:0 的大小（Cw x Ch）给两种取法。灰度图没有色度。 */
typedef struct {
  uint32_t W;
  uint32_t H;
  int      Gray;
  uint32_t Cw;
  uint32_t Ch;
  uint8_t *Y;
  uint8_t *CbAvg;
  uint8_t *CrAvg;
  uint8_t *CbDec;
  uint8_t *CrDec;
  uint32_t NativeCw;   /* WIC 给的原采样色度平面尺寸（只作读数） */
  uint32_t NativeCh;
} VPJ_REF;

static void
VpjRefFree (VPJ_REF *R)
{
  free (R->Y);
  free (R->CbAvg);
  free (R->CrAvg);
  free (R->CbDec);
  free (R->CrDec);
  memset (R, 0, sizeof (*R));
}

/* WIC 解一张图。回 1 = 成功；0 = 某一步失败，Why 写哪一步与 hr。 */
static int
VpjWicDecode (const uint8_t *Data, uint32_t Bytes, VPJ_REF *Ref, char *Why, size_t Cap)
{
  IWICImagingFactory              *Fac = NULL;
  IWICStream                      *Stream = NULL;
  IWICBitmapDecoder               *Dec = NULL;
  IWICBitmapFrameDecode           *Frame = NULL;
  IWICPlanarBitmapSourceTransform *Planar = NULL;
  WICPixelFormatGUID               Fmt;
  HRESULT                          hr;
  UINT                             W = 0u, H = 0u;
  int                              Ok = 0;
  uint8_t                         *Cb = NULL, *Cr = NULL;

  memset (Ref, 0, sizeof (*Ref));
  hr = CoInitializeEx (NULL, COINIT_MULTITHREADED);
  if (FAILED (hr) && (hr != RPC_E_CHANGED_MODE)) {
    snprintf (Why, Cap, "CoInitializeEx hr=0x%08lX", (unsigned long)hr);
    return 0;
  }
  hr = CoCreateInstance (&k_vpjClsidWicFactory, NULL, CLSCTX_INPROC_SERVER, &k_vpjIidWicFactory, (void **)&Fac);
  if (FAILED (hr) || (Fac == NULL)) {
    snprintf (Why, Cap, "CoCreateInstance(CLSID_WICImagingFactory) hr=0x%08lX", (unsigned long)hr);
    goto Done;
  }
  hr = Fac->lpVtbl->CreateStream (Fac, &Stream);
  if (SUCCEEDED (hr)) {
    hr = Stream->lpVtbl->InitializeFromMemory (Stream, (BYTE *)Data, Bytes);
  }
  if (SUCCEEDED (hr)) {
    hr = Fac->lpVtbl->CreateDecoderFromStream (Fac, (IStream *)Stream, NULL, WICDecodeMetadataCacheOnDemand, &Dec);
  }
  if (SUCCEEDED (hr)) {
    hr = Dec->lpVtbl->GetFrame (Dec, 0u, &Frame);
  }
  if (SUCCEEDED (hr)) {
    hr = Frame->lpVtbl->GetSize (Frame, &W, &H);
  }
  if (SUCCEEDED (hr)) {
    hr = Frame->lpVtbl->GetPixelFormat (Frame, &Fmt);
  }
  if (FAILED (hr)) {
    snprintf (Why, Cap, "the WIC decoder could not open the image (stream, decoder, frame, size or pixel format) hr=0x%08lX",
              (unsigned long)hr);
    goto Done;
  }
  Ref->W = W;
  Ref->H = H;
  Ref->Cw = (W + 1u) / 2u;
  Ref->Ch = (H + 1u) / 2u;
  Ref->Y = (uint8_t *)malloc ((size_t)W * H);
  if (Ref->Y == NULL) {
    snprintf (Why, Cap, "out of memory for the %ux%u WIC luma plane", (unsigned)W, (unsigned)H);
    goto Done;
  }
  if (IsEqualGUID (&Fmt, &k_vpjFmt8bppGray)) {
    Ref->Gray = 1;
    hr = Frame->lpVtbl->CopyPixels (Frame, NULL, W, W * H, Ref->Y);
    if (FAILED (hr)) {
      snprintf (Why, Cap, "IWICBitmapFrameDecode::CopyPixels (8bppGray) hr=0x%08lX", (unsigned long)hr);
      goto Done;
    }
    Ok = 1;
    goto Done;
  }
  hr = Frame->lpVtbl->QueryInterface (Frame, &k_vpjIidPlanarTransform, (void **)&Planar);
  if (FAILED (hr) || (Planar == NULL)) {
    snprintf (Why, Cap, "the WIC JPEG frame has no IWICPlanarBitmapSourceTransform (hr=0x%08lX)", (unsigned long)hr);
    goto Done;
  }
  {
    WICPixelFormatGUID        Fmts[3];
    WICBitmapPlaneDescription Desc[3];
    WICBitmapPlane            Planes[3];
    BOOL                      Supported = FALSE;
    UINT                      Pw = W, Ph = H;

    Fmts[0] = k_vpjFmt8bppY;
    Fmts[1] = k_vpjFmt8bppCb;
    Fmts[2] = k_vpjFmt8bppCr;
    memset (Desc, 0, sizeof (Desc));
    hr = Planar->lpVtbl->DoesSupportTransform (Planar, &Pw, &Ph, WICBitmapTransformRotate0, WICPlanarOptionsDefault, Fmts,
                                               Desc, 3u, &Supported);
    if (FAILED (hr) || (Supported == FALSE) || (Pw != W) || (Ph != H) || (Desc[0].Width != W) || (Desc[0].Height != H) ||
        (Desc[1].Width == 0u) || (Desc[1].Height == 0u)) {
      snprintf (Why, Cap, "WIC planar Y/Cb/Cr at %ux%u: DoesSupportTransform hr=0x%08lX supported=%d size %ux%u, planes "
                "%ux%u and %ux%u", (unsigned)W, (unsigned)H, (unsigned long)hr, (int)Supported, (unsigned)Pw,
                (unsigned)Ph, (unsigned)Desc[0].Width, (unsigned)Desc[0].Height, (unsigned)Desc[1].Width,
                (unsigned)Desc[1].Height);
      goto Done;
    }
    Ref->NativeCw = Desc[1].Width;
    Ref->NativeCh = Desc[1].Height;
    Cb = (uint8_t *)malloc ((size_t)Desc[1].Width * Desc[1].Height);
    Cr = (uint8_t *)malloc ((size_t)Desc[1].Width * Desc[1].Height);
    Ref->CbAvg = (uint8_t *)malloc ((size_t)Ref->Cw * Ref->Ch);
    Ref->CrAvg = (uint8_t *)malloc ((size_t)Ref->Cw * Ref->Ch);
    Ref->CbDec = (uint8_t *)malloc ((size_t)Ref->Cw * Ref->Ch);
    Ref->CrDec = (uint8_t *)malloc ((size_t)Ref->Cw * Ref->Ch);
    if ((Cb == NULL) || (Cr == NULL) || (Ref->CbAvg == NULL) || (Ref->CrAvg == NULL) || (Ref->CbDec == NULL) ||
        (Ref->CrDec == NULL)) {
      snprintf (Why, Cap, "out of memory for the WIC chroma planes");
      goto Done;
    }
    Planes[0].Format = k_vpjFmt8bppY;
    Planes[0].pbBuffer = Ref->Y;
    Planes[0].cbStride = W;
    Planes[0].cbBufferSize = W * H;
    Planes[1].Format = k_vpjFmt8bppCb;
    Planes[1].pbBuffer = Cb;
    Planes[1].cbStride = Desc[1].Width;
    Planes[1].cbBufferSize = Desc[1].Width * Desc[1].Height;
    Planes[2].Format = k_vpjFmt8bppCr;
    Planes[2].pbBuffer = Cr;
    Planes[2].cbStride = Desc[2].Width;
    Planes[2].cbBufferSize = Desc[2].Width * Desc[2].Height;
    hr = Planar->lpVtbl->CopyPixels (Planar, NULL, W, H, WICBitmapTransformRotate0, WICPlanarOptionsDefault, Planes, 3u);
    if (FAILED (hr)) {
      snprintf (Why, Cap, "IWICPlanarBitmapSourceTransform::CopyPixels hr=0x%08lX", (unsigned long)hr);
      goto Done;
    }
    VpjChromaTo420 (Cb, Desc[1].Width, Desc[1].Height, Ref->CbAvg, Ref->Cw, Ref->Ch, 1);
    VpjChromaTo420 (Cr, Desc[2].Width, Desc[2].Height, Ref->CrAvg, Ref->Cw, Ref->Ch, 1);
    VpjChromaTo420 (Cb, Desc[1].Width, Desc[1].Height, Ref->CbDec, Ref->Cw, Ref->Ch, 0);
    VpjChromaTo420 (Cr, Desc[2].Width, Desc[2].Height, Ref->CrDec, Ref->Cw, Ref->Ch, 0);
    Ok = 1;
  }
Done:
  free (Cb);
  free (Cr);
  if (Planar != NULL) {
    Planar->lpVtbl->Release (Planar);
  }
  if (Frame != NULL) {
    Frame->lpVtbl->Release (Frame);
  }
  if (Dec != NULL) {
    Dec->lpVtbl->Release (Dec);
  }
  if (Stream != NULL) {
    Stream->lpVtbl->Release (Stream);
  }
  if (Fac != NULL) {
    Fac->lpVtbl->Release (Fac);
  }
  if (Ok == 0) {
    VpjRefFree (Ref);
  }
  return Ok;
}

#endif /* VDECPROBE_JPEG_WIC */

#ifndef VDECPROBE_JPEG_PURE
/* ============================================================================================================
 * 设备段：-jpeg 组、-jpegreject 组与 -dump 的 JPEG 部分
 * ========================================================================================================= */

#include "vcodec_jpeg.h"

/* -dump 的假地址：码流 0x20000000、表缓冲 0x20400000、输出 0x20800000。 */
#define VPJ_DUMP_STREAM  0x20000000u
#define VPJ_DUMP_TABLE   0x20400000u
#define VPJ_DUMP_OUTPUT  0x20800000u

/* -mem：表缓冲的地址寄存器（寄存器 9 的字节偏移；霍夫曼 min code 表与值表在同一个块里的偏移 384 与 704）。 */
#define VPJ_MEM_REG_TABLE 0x024u

/* 一张图的直接提交结果：输出的 CPU 副本（Bytes 字节，行距 Pitch，NV12 时色度在 ChromaOffset）与读数。 */
typedef struct {
  uint8_t *Out;
  uint32_t Bytes;
  uint32_t Pitch;
  uint32_t ChromaOffset;
  uint32_t Format;          /* VCODEC_JPEG_OUT_NV12 或 VCODEC_JPEG_OUT_YUY2 */
  uint32_t Gray;
  uint32_t EoiAppended;
  uint32_t Entries;
  uint32_t JobUs;
  DWORD    FenceMs;
} VPJ_DIRECT;

static void
VpjDirectFree (VPJ_DIRECT *Dr)
{
  free (Dr->Out);
  memset (Dr, 0, sizeof (*Dr));
}

/* 输出布局：行距 align(宽, 16)（YUY2 再乘 2），NV12 的色度偏移 行距 × align(高, 16)，库要求的下限即这两个值。 */
static void
VpjOutLayout (uint32_t W, uint32_t H, uint32_t Format, uint32_t *Pitch, uint32_t *ChromaOffset, uint32_t *Bytes)
{
  uint32_t Aw = (W + 15u) & ~15u;
  uint32_t Ah = (H + 15u) & ~15u;

  if (Format == VCODEC_JPEG_OUT_YUY2) {
    *Pitch = Aw * 2u;
    *ChromaOffset = 0u;
    *Bytes = *Pitch * Ah;
  } else {
    *Pitch = Aw;
    *ChromaOffset = Aw * Ah;
    *Bytes = Aw * Ah + Aw * (Ah / 2u);
  }
}

/* 码流缓冲的容量：码流加 64 字节余量（库补 EOI 用），按 16 字节向上取整。 */
static uint32_t
VpjStreamCapacity (uint32_t Len)
{
  return ((Len + 64u) + 15u) & ~15u;
}

/* 组库输入（码流块与表缓冲由调用方给）。 */
static void
VpjBuildIn (const VPJ_PARSE *P, uint32_t StreamGpu, uint8_t *StreamCpu, uint32_t Len, uint32_t Capacity,
            uint32_t TableGpu, uint8_t *TableCpu, uint32_t OutGpu, uint32_t Format, uint64_t ResvStart, uint64_t ResvSize,
            VCODEC_JPEG_BUILD_IN *In)
{
  uint32_t Pitch, Chroma, Bytes;

  VpjOutLayout (P->Width, P->Height, Format, &Pitch, &Chroma, &Bytes);
  memset (In, 0, sizeof (*In));
  In->Pp = &P->Pp;
  In->Qm = (P->HaveQm != 0) ? &P->Qm : NULL;
  In->Huff = (P->HaveHuff != 0) ? &P->Huff : NULL;
  In->Sampling = VpjProfileSampling (P);
  In->StreamGpu = StreamGpu;
  In->StreamCpu = StreamCpu;
  In->StreamLength = Len;
  In->StreamCapacity = Capacity;
  In->TableGpu = TableGpu;
  In->TableCpu = TableCpu;
  In->OutputGpu = OutGpu;
  In->OutputPitch = Pitch;
  In->OutputChromaOffset = Chroma;
  In->OutputFormat = Format;
  In->ResvStart = ResvStart;
  In->ResvSize = ResvSize;
}

static void
VpjLibWhy (const VCODEC_JPEG_ERROR *Err, char *Why, size_t Cap)
{
  if (Err->Code == VCODEC_JPEG_REJ_WTAB) {
    snprintf (Why, Cap, "vcodec_jpeg_build refused %s = %u (%s, reg 0x%X, write-table reason %u)",
              (Err->Field != NULL) ? Err->Field : "?", (unsigned)Err->Value, vcodec_jpeg_reason_name (Err->Code),
              (unsigned)Err->Reg, (unsigned)Err->SubCode);
  } else {
    snprintf (Why, Cap, "vcodec_jpeg_build refused %s = %u (%s)", (Err->Field != NULL) ? Err->Field : "?",
              (unsigned)Err->Value, vcodec_jpeg_reason_name (Err->Code));
  }
}

/* 直接提交一张图：建码流块（码流加 64 字节余量，库补 EOI 用）、辅助块与输出块 → 输出填 0xCD → 调库 →
   灰度图把 NV12 色度填 0x80 → 在 rkjpegd 上下文上提交 → 判计数与护栏 → 输出拷进 Dr->Out。
   回 1 = 作业完成且护栏不变；0 = 失败，Why 写第一处原因。分配在返回之前拆掉。 */
static int
VpjDecodeDirect (APP *A, VPU_UNIT *U, const char *Name, const VPJ_PARSE *P, const uint8_t *Data, uint32_t Len,
                 uint32_t Format, VPJ_DIRECT *Dr, char *Why, size_t Cap)
{
  VPD_BLOCK             Stream, Aux, Out;
  VCODEC_JPEG_BUILD_IN  In;
  VCODEC_JPEG_BUILD_OUT Bo;
  VCODEC_JPEG_ERROR     Err;
  RKG_VID_SUB_PRIV      Sp;
  VPD_FRAME_RESULT      R;
  VPU_COUNT             Cb, Ca;
  uint32_t              Capacity = VpjStreamCapacity (Len);
  uint32_t              Code;
  int                   Ok = 0;

  memset (Dr, 0, sizeof (*Dr));
  memset (&Stream, 0, sizeof (Stream));
  memset (&Aux, 0, sizeof (Aux));
  memset (&Out, 0, sizeof (Out));
  Dr->Format = Format;
  VpjOutLayout (P->Width, P->Height, Format, &Dr->Pitch, &Dr->ChromaOffset, &Dr->Bytes);
  if ((VpdBlockCreate (A, Capacity, U->MinAddress, VPD_LABEL_STREAM, &Stream, "jpeg stream") == 0) ||
      (VpdBlockCreate (A, VPD_PAGE_BYTES, U->MinAddress, VPU_LABEL_AUX, &Aux, "jpeg table block") == 0) ||
      (VpdBlockCreate (A, Dr->Bytes, U->MinAddress, VPU_LABEL_OUTPUT, &Out, "jpeg output") == 0)) {
    snprintf (Why, Cap, "a decode block could not be created (INFO above)");
    goto Done;
  }
  memset (Stream.Cpu, 0, Capacity);
  memcpy (Stream.Cpu, Data, Len);
  memset (Out.Cpu, VPD_FILL_BYTE, Dr->Bytes);
  VpjBuildIn (P, (uint32_t)Stream.Gpu, (uint8_t *)Stream.Cpu, Len, Capacity, (uint32_t)Aux.Gpu, (uint8_t *)Aux.Cpu,
              (uint32_t)Out.Gpu, Format, U->ResvStart, U->ResvSize, &In);
  memset (&Bo, 0, sizeof (Bo));
  memset (&Err, 0, sizeof (Err));
  memset (&Sp, 0, sizeof (Sp));
  Code = vcodec_jpeg_build (&In, &Sp, &Bo, &Err);
  if (Code != VCODEC_JPEG_OK) {
    VpjLibWhy (&Err, Why, Cap);
    goto Done;
  }
  Dr->Gray = Bo.Gray;
  Dr->EoiAppended = Bo.EoiAppended;
  Dr->Entries = Sp.Count;
  if ((Bo.Gray != 0u) && (Format == VCODEC_JPEG_OUT_NV12)) {
    memset ((uint8_t *)Out.Cpu + Dr->ChromaOffset, 0x80, Dr->Bytes - Dr->ChromaOffset);
  }
  Info ("%s: %ux%u %s, %u scan(s), restart %u, %s huffman tables; stream va=0x%llX %u bytes (entropy at %u%s); table va=0x%llX; "
        "output %s va=0x%llX pitch %u chroma offset %u; entries=%u", Name, (unsigned)P->Width, (unsigned)P->Height,
        VpjSamplingName (P->Sampling), (unsigned)P->ScanCount, (unsigned)P->Pp.restartInterval,
        (P->HaveHuff != 0) ? "stream" : "default", (unsigned long long)Stream.Gpu, (unsigned)Len,
        (unsigned)Bo.EntropyOffset, (Bo.EoiAppended != 0u) ? ", EOI appended" : "", (unsigned long long)Aux.Gpu,
        (Format == VCODEC_JPEG_OUT_YUY2) ? "YUY2" : "NV12", (unsigned long long)Out.Gpu, (unsigned)Dr->Pitch,
        (unsigned)Dr->ChromaOffset, (unsigned)Sp.Count);
  memset (&R, 0, sizeof (R));
  (void)VpuRun (A, U, &Sp, &R, &Cb, &Ca);
  VpuRunInfo (Name, U, &R, &Cb, &Ca);
  Dr->FenceMs = R.FenceMs;
  Dr->JobUs = (uint32_t)R.JobUs;
  if ((R.SubmitOk == 0) || (R.FenceOk == 0) || (R.StateOk == 0)) {
    VpuRunWhy (U, &R, &Cb, &Ca, Why, Cap);
    VpuWaitReset (A, Name);
    goto Done;
  }
  R.GuardOk = VpdGuardCheck (&Stream, "stream", 0xFFFFFFFFu, &R) & VpdGuardCheck (&Aux, "aux", 0xFFFFFFFFu, &R) &
              VpdGuardCheck (&Out, "output", 0xFFFFFFFFu, &R);
  if (R.GuardOk == 0) {
    snprintf (Why, Cap, "the guard page after the %s block changed at byte %u (0x%02X) va=0x%llX",
              (R.GuardBlock != NULL) ? R.GuardBlock : "?", (unsigned)R.GuardByte, (unsigned)R.GuardValue,
              (unsigned long long)R.GuardGpu);
    goto Done;
  }
  Dr->Out = (uint8_t *)malloc (Dr->Bytes);
  if (Dr->Out == NULL) {
    snprintf (Why, Cap, "out of memory for the %u-byte output copy", (unsigned)Dr->Bytes);
    goto Done;
  }
  memcpy (Dr->Out, Out.Cpu, Dr->Bytes);
  Ok = 1;
Done:
  VpdBlockDestroy (A, &Out);
  VpdBlockDestroy (A, &Aux);
  VpdBlockDestroy (A, &Stream);
  return Ok;
}

/* 一张图的 PSNR 判定（NV12 输出对 WIC 参照）。回 1 = 通过；Why 写不通过的读数。 */
static int
VpjJudgeNv12 (const char *Name, const VPJ_DIRECT *Dr, const VPJ_REF *Ref, char *Why, size_t Cap)
{
  uint64_t Count = (uint64_t)Ref->W * Ref->H;
  double   Py = VpjPsnr (VpjSse (Dr->Out, Dr->Pitch, Ref->Y, Ref->W, Ref->W, Ref->H), Count);

  if (Ref->Gray != 0) {
    uint32_t X, Y, Bad = 0u;

    for (Y = 0u; Y < Ref->Ch; Y++) {
      for (X = 0u; X < 2u * Ref->Cw; X++) {
        Bad += (Dr->Out[Dr->ChromaOffset + (size_t)Y * Dr->Pitch + X] != 0x80u) ? 1u : 0u;
      }
    }
    Info ("%s: psnr y %.2f dB against WIC (8bppGray); chroma bytes not 0x80: %u", Name, Py, (unsigned)Bad);
    if ((Py < VPJ_PSNR_MIN) || (Bad != 0u)) {
      snprintf (Why, Cap, "luma psnr %.2f dB (want >= %.0f) and %u chroma byte(s) not 0x80", Py, VPJ_PSNR_MIN,
                (unsigned)Bad);
      return 0;
    }
    return 1;
  }
  {
    uint8_t *Cb = (uint8_t *)malloc ((size_t)Ref->Cw * Ref->Ch);
    uint8_t *Cr = (uint8_t *)malloc ((size_t)Ref->Cw * Ref->Ch);
    uint64_t CCount = 2u * (uint64_t)Ref->Cw * Ref->Ch;
    double   PAvg, PDec, PC;
    uint32_t X, Y;

    if ((Cb == NULL) || (Cr == NULL)) {
      free (Cb);
      free (Cr);
      snprintf (Why, Cap, "out of memory for the chroma planes");
      return 0;
    }
    for (Y = 0u; Y < Ref->Ch; Y++) {
      for (X = 0u; X < Ref->Cw; X++) {
        Cb[(size_t)Y * Ref->Cw + X] = Dr->Out[Dr->ChromaOffset + (size_t)Y * Dr->Pitch + 2u * X];
        Cr[(size_t)Y * Ref->Cw + X] = Dr->Out[Dr->ChromaOffset + (size_t)Y * Dr->Pitch + 2u * X + 1u];
      }
    }
    PAvg = VpjPsnr (VpjSse (Cb, Ref->Cw, Ref->CbAvg, Ref->Cw, Ref->Cw, Ref->Ch) +
                    VpjSse (Cr, Ref->Cw, Ref->CrAvg, Ref->Cw, Ref->Cw, Ref->Ch), CCount);
    PDec = VpjPsnr (VpjSse (Cb, Ref->Cw, Ref->CbDec, Ref->Cw, Ref->Cw, Ref->Ch) +
                    VpjSse (Cr, Ref->Cw, Ref->CrDec, Ref->Cw, Ref->Cw, Ref->Ch), CCount);
    free (Cb);
    free (Cr);
    PC = (PAvg > PDec) ? PAvg : PDec;
    Info ("%s: psnr y %.2f dB, chroma %.2f dB (WIC chroma %ux%u averaged to 4:2:0) / %.2f dB (top-left sample) against "
          "WIC planar Y/Cb/Cr", Name, Py, PAvg, (unsigned)Ref->NativeCw, (unsigned)Ref->NativeCh, PDec);
    if ((Py < VPJ_PSNR_MIN) || (PC < VPJ_PSNR_MIN)) {
      snprintf (Why, Cap, "psnr y %.2f dB, chroma %.2f dB (want both >= %.0f)", Py, PC, VPJ_PSNR_MIN);
      return 0;
    }
  }
  return 1;
}

/* 一张图：解析 → WIC 参照 → 直接提交 → PSNR。 */
static void
VpjRunImage (APP *A, VPU_UNIT *U, const char *Name, const uint8_t *Data, uint32_t Len)
{
  VPJ_PARSE  P;
  VPJ_REF    Ref;
  VPJ_DIRECT Dr;
  char       Why[512];
  int        Ok;

  if (VpjParse (Data, Len, &P, Why, sizeof (Why)) == 0) {
    Test (Name, 0, Why);
    return;
  }
  if (VpjWicDecode (Data, Len, &Ref, Why, sizeof (Why)) == 0) {
    Test (Name, 0, Why);
    return;
  }
  if ((Ref.W != P.Width) || (Ref.H != P.Height)) {
    snprintf (Why, sizeof (Why), "WIC reports %ux%u but SOF says %ux%u", (unsigned)Ref.W, (unsigned)Ref.H,
              (unsigned)P.Width, (unsigned)P.Height);
    VpjRefFree (&Ref);
    Test (Name, 0, Why);
    return;
  }
  if ((A->DeviceLost != 0) && (VpuRebuild (A, U, Name) == 0)) {
    VpjRefFree (&Ref);
    Test (Name, 0, "the device or the RKJPEGD context could not be rebuilt after a device failure");
    return;
  }
  Ok = VpjDecodeDirect (A, U, Name, &P, Data, Len, VCODEC_JPEG_OUT_NV12, &Dr, Why, sizeof (Why));
  if (Ok != 0) {
    Ok = VpjJudgeNv12 (Name, &Dr, &Ref, Why, sizeof (Why));
  }
  Test (Name, Ok, Why);
  VpjDirectFree (&Dr);
  VpjRefFree (&Ref);
}

/* 一份文件的一帧（-jpeg -file 的"按段执行"入口）：P 是这份文件的 VpjParse 结果、Data 与 Len 是段的
   字节、Ref 是 WIC 解同一份字节得到的参照（三者都由调用方在找适配器之前取好）。在 U 的 RKJPEGD
   上下文上直接提交这一帧，判据沿用 -jpeg 组（VpjJudgeNv12：亮度与色度 PSNR 都不低于 40 dB），读数
   写进 INFO 行。回 1 = 通过；0 = 失败，Why 写第一处原因。*Decoded 记这一帧解出来了没有（提交失败时
   为 0、比出不符合时为 1），CONF 行的 frames 按它写。不写 TEST 行：CONF 行由调用方写。 */
static int
VpjFileImage (APP *A, VPU_UNIT *U, const char *Name, const VPJ_PARSE *P, const uint8_t *Data, uint32_t Len,
              const VPJ_REF *Ref, VPJ_DIRECT *Dr, int *Decoded, char *Why, size_t Cap)
{
  int Ok;

  *Decoded = 0;
  if ((Ref->W != P->Width) || (Ref->H != P->Height)) {
    snprintf (Why, Cap, "WIC reports %ux%u but SOF says %ux%u", (unsigned)Ref->W, (unsigned)Ref->H,
              (unsigned)P->Width, (unsigned)P->Height);
    return 0;
  }
  if ((A->DeviceLost != 0) && (VpuRebuild (A, U, Name) == 0)) {
    snprintf (Why, Cap, "the device or the RKJPEGD context could not be rebuilt after a device failure");
    return 0;
  }
  Ok = VpjDecodeDirect (A, U, Name, P, Data, Len, VCODEC_JPEG_OUT_NV12, Dr, Why, Cap);
  if (Ok != 0) {
    *Decoded = 1;
    Ok = VpjJudgeNv12 (Name, Dr, Ref, Why, Cap);
  }
  return Ok;
}

/* 4096x4096 的拼图（调用方 free）。回 NULL 时 Why 写原因。 */
static uint8_t *
VpjBigImage (uint32_t *Bytes, char *Why, size_t Cap)
{
  uint32_t Room = VDVJ_BIG_BYTES + 4096u;
  uint8_t *Big = (uint8_t *)malloc (Room);

  *Bytes = 0u;
  if (Big == NULL) {
    snprintf (Why, Cap, "out of memory for the %u-byte 4096x4096 image", (unsigned)Room);
    return NULL;
  }
  if (VpjSpliceBig (k_vdvj_tile, (uint32_t)sizeof (k_vdvj_tile), VDVJ_BIG_SIZE, VDVJ_BIG_SIZE, Big, Room, Bytes, Why,
                    Cap) == 0) {
    free (Big);
    return NULL;
  }
  return Big;
}

/* -jpeg 组。 */
static void
RunJpegGroup (APP *A)
{
  VPU_UNIT U;
  char     Why[512];
  uint8_t *Big;
  uint32_t BigBytes = 0u, I;

  if (VpuBegin (A, &U, RKG_VID_SUB_UNIT_RKJPEGD, RKG_VID_NODE_NAME_STR_RKJPEGD, Why, sizeof (Why)) == 0) {
    Test ("jpeg-context", 0, Why);
    return;
  }
  for (I = 0u; I < VDVJ_DECODE_COUNT; I++) {
    VpjRunImage (A, &U, k_vdvj_decode[I].Name, k_vdvj_decode[I].Data, k_vdvj_decode[I].Bytes);
  }
  Big = VpjBigImage (&BigBytes, Why, sizeof (Why));
  if (Big == NULL) {
    Test ("jpeg-big-4096", 0, Why);
  } else {
    VpjRunImage (A, &U, "jpeg-big-4096", Big, BigBytes);
    free (Big);
  }
  VpuEnd (A, &U);
}

/* 不建设备调一次库：码流拷进带余量的缓冲，地址取 -dump 的假地址。回库的原因码，Err 与 Bo 带出。 */
static uint32_t
VpjBuildFake (const VPJ_PARSE *P, const uint8_t *Data, uint32_t Len, RKG_VID_SUB_PRIV *Sp, VCODEC_JPEG_BUILD_OUT *Bo,
              VCODEC_JPEG_ERROR *Err, uint8_t *Table)
{
  VCODEC_JPEG_BUILD_IN In;
  uint32_t             Capacity = VpjStreamCapacity (Len);
  uint8_t             *Stream = (uint8_t *)calloc (1u, Capacity);
  uint32_t             Code;

  memset (Bo, 0, sizeof (*Bo));
  memset (Err, 0, sizeof (*Err));
  if (Stream == NULL) {
    Err->Code = VCODEC_JPEG_REJ_POINTER;
    Err->Field = "probe.stream_copy";
    return VCODEC_JPEG_REJ_POINTER;
  }
  memcpy (Stream, Data, Len);
  VpjBuildIn (P, (uint32_t)VPJ_DUMP_STREAM, Stream, Len, Capacity, (uint32_t)VPJ_DUMP_TABLE, Table,
              (uint32_t)VPJ_DUMP_OUTPUT, VCODEC_JPEG_OUT_NV12, 0u, 0u, &In);
  memset (Sp, 0, sizeof (*Sp));                 /* 写表摘要的 CRC32 覆盖整块，条数之后的部分为 0 */
  Code = vcodec_jpeg_build (&In, Sp, Bo, Err);
  free (Stream);
  return Code;
}

/* -jpegreject 组：不建设备。 */
static void
RunJpegRejectGroup (APP *A)
{
  uint32_t I;

  (void)A;
  for (I = 0u; I < VDVJ_REJECT_COUNT; I++) {
    const VDVJ_IMAGE     *Im = &k_vdvj_reject[I];
    VPJ_PARSE             P;
    RKG_VID_SUB_PRIV      Sp;
    VCODEC_JPEG_BUILD_OUT Bo;
    VCODEC_JPEG_ERROR     Err;
    uint8_t               Table[VCODEC_JPEG_TABLE_SIZE];
    char                  Name[96];
    char                  Why[512];
    uint32_t              Code;
    const char           *Got;

    snprintf (Name, sizeof (Name), "jpegreject-%s", Im->Name + 12);   /* 去掉 "jpeg-reject-" */
    if (VpjParse (Im->Data, Im->Bytes, &P, Why, sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      continue;
    }
    Code = VpjBuildFake (&P, Im->Data, Im->Bytes, &Sp, &Bo, &Err, Table);
    Got = vcodec_jpeg_reason_name (Code);
    Info ("%s: %ux%u SOF%X %u-bit %s, %u scan(s); library %s, field %s = %u (want %s)", Name, (unsigned)P.Width,
          (unsigned)P.Height, (unsigned)(P.SofMarker - 0xC0u), (unsigned)P.Pp.bitDepth, VpjSamplingName (P.Sampling),
          (unsigned)P.ScanCount, Got, (Err.Field != NULL) ? Err.Field : "-", (unsigned)Err.Value, Im->Reason);
    if (Code == VCODEC_JPEG_OK) {
      snprintf (Why, sizeof (Why), "the library accepted the image (want %s)", Im->Reason);
      Test (Name, 0, Why);
    } else if (strcmp (Got, Im->Reason) != 0) {
      snprintf (Why, sizeof (Why), "the library refused with %s (field %s = %u), want %s", Got,
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value, Im->Reason);
      Test (Name, 0, Why);
    } else {
      Test (Name, 1, NULL);
    }
  }
}

/* -mem 的块图：码流、表缓冲与输出。块的大小是交给库的字节数：码流是码流缓冲的容量，表缓冲是表缓冲的
   长度，输出是这一张图的 NV12 输出大小。各块按地址升序，互不重叠。 */
static void
VpjDumpBlocks (const char *ImName, const VPJ_PARSE *P, uint32_t Len)
{
  uint32_t Pitch, Chroma, Bytes;

  VpjOutLayout (P->Width, P->Height, VCODEC_JPEG_OUT_NV12, &Pitch, &Chroma, &Bytes);
  VpMemMap (ImName, "stream", VPJ_DUMP_STREAM, VpjStreamCapacity (Len));
  VpMemMap (ImName, "table", VPJ_DUMP_TABLE, VCODEC_JPEG_TABLE_SIZE);
  VpMemMap (ImName, "output", VPJ_DUMP_OUTPUT, Bytes);
}

/* -dump 的 JPEG 部分：不建设备，每张解码图与 4096x4096 的拼图按假地址调库，写一行 DUMP 摘要与一行 TEST
   dump-<名>；库接受时，再写一行 entries=/addresses= 与逐条 entry（行形同 MPEG 部分，帧号恒为 0，供对照台逐条
   比较）。库拒绝时判 FAIL。不写 -c 的数据文件。回 0 = 有图失败。 */
static int
VpjDumpOpen (APP *A)
{
  uint32_t I;
  int      AllOk = 1;
  uint8_t *Big;
  uint32_t BigBytes = 0u;
  char     Why[512];

  Big = VpjBigImage (&BigBytes, Why, sizeof (Why));
  if (Big == NULL) {
    Test ("dump-jpeg-big-4096", 0, Why);
    AllOk = 0;
  }
  for (I = 0u; I <= VDVJ_DECODE_COUNT; I++) {
    const char           *ImName = (I < VDVJ_DECODE_COUNT) ? k_vdvj_decode[I].Name : "jpeg-big-4096";
    const uint8_t        *Data = (I < VDVJ_DECODE_COUNT) ? k_vdvj_decode[I].Data : Big;
    uint32_t              Len = (I < VDVJ_DECODE_COUNT) ? k_vdvj_decode[I].Bytes : BigBytes;
    VPJ_PARSE             P;
    RKG_VID_SUB_PRIV      Sp;
    VCODEC_JPEG_BUILD_OUT Bo;
    VCODEC_JPEG_ERROR     Err;
    uint8_t               Table[VCODEC_JPEG_TABLE_SIZE];
    char                  Name[96];
    uint32_t              Code;
    uint32_t              E;
    uint32_t              Addr = 0u;
    int                   Ok = 0;

    if (Data == NULL) {
      continue;
    }
    snprintf (Name, sizeof (Name), "dump-%s", ImName);
    Why[0] = '\0';
    if (VpjParse (Data, Len, &P, Why, sizeof (Why)) != 0) {
      Code = VpjBuildFake (&P, Data, Len, &Sp, &Bo, &Err, Table);
      if (Code != VCODEC_JPEG_OK) {
        VpjLibWhy (&Err, Why, sizeof (Why));
      } else {
        Ok = 1;
        if (A->DumpMem != 0) {
          VpjDumpBlocks (ImName, &P, Len);
        }
        printf ("DUMP %s: %ux%u %s, %u component(s), %u scan(s), sos at %u, entropy at %u, restart %u, qm %s, huffman %s; "
                "entries=%u%s table crc=0x%08X write-table crc=0x%08X\n", ImName, (unsigned)P.Width, (unsigned)P.Height,
                VpjSamplingName (P.Sampling), (unsigned)P.Components, (unsigned)P.ScanCount,
                (unsigned)P.Pp.scanOffset[0], (unsigned)Bo.EntropyOffset, (unsigned)P.Pp.restartInterval,
                (P.HaveQm != 0) ? "stream" : "default", (P.HaveHuff != 0) ? "stream" : "default", (unsigned)Sp.Count,
                (Bo.EoiAppended != 0u) ? " (EOI appended)" : "", VpjCrc32 (Table, sizeof (Table)),
                VpjCrc32 ((const uint8_t *)&Sp, sizeof (Sp)));
        for (E = 0u; E < Sp.Count; E++) {
          Addr += ((Sp.Entry[E].Flags & RKG_VID_REG_F_IOVA) != 0u) ? 1u : 0u;
        }
        printf ("DUMP %s frame 0: entries=%u addresses=%u\n", ImName, (unsigned)Sp.Count, (unsigned)Addr);
        for (E = 0u; E < Sp.Count; E++) {
          printf ("DUMP %s frame 0: entry %u reg=0x%03X flags=0x%04X value=0x%08X\n", ImName, (unsigned)E,
                  (unsigned)Sp.Entry[E].Reg, (unsigned)Sp.Entry[E].Flags, (unsigned)Sp.Entry[E].Value);
        }
        if (A->DumpMem != 0) {
          uint32_t Value = VpMemRegValue (&Sp, VPJ_MEM_REG_TABLE);

          if (Value != 0u) {
            VpMemTable (ImName, 0u, "table", VPJ_MEM_REG_TABLE, Value - VPJ_DUMP_TABLE, Table,
                        VCODEC_JPEG_TABLE_SIZE);
          }
        }
      }
    }
    Test (Name, Ok, Why);
    AllOk = AllOk & Ok;
  }
  free (Big);
  return AllOk;
}

#endif /* VDECPROBE_JPEG_PURE */

#endif /* VDECPROBE_JPEG_H */

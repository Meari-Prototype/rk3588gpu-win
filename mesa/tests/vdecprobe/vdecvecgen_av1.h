/*
 * gpu-win/mesa/tests/vdecprobe/vdecvecgen_av1.h：vdecvecgen -av1 的 AV1 向量生成。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 向量来源是 libaom 的 8 份测试码流（"下载清单"第 1～8 项），从
 * https://storage.googleapis.com/aom-test-data/<文件名> 下载，逐帧参照是同目录的
 * <文件名>.md5。每份文件在读取时先按 libaom test/test-data.sha1 记录的 SHA-1 核对，
 * 不符时不写头文件、退出码 1：参照本身错了，后面的逐帧 MD5 就没有意义。
 *
 * 生成的头文件 vdecprobe_av1_vectors.h 给每段：段名（文件名去掉 .ivf）、尺寸、位深、
 * 时间单元（IVF 帧）数、每个时间单元的载荷字节数、显示帧数、
 * 每个显示帧的 MD5，以及整份 .ivf 的字节。整份 .ivf 原样保存，使用方用
 * VpaIvfParseFrames 取每帧的载荷，再用 vdecprobe_av1.h 的 OBU、序列头、帧头与 tile
 * 组接口解析；显示帧的 MD5 就是 libaom 的 .md5 文本，按 Y、U、V 三个平面的可见区算，
 * 8 位每样本 1 字节、10 位每样本 2 字节小端，含胶片颗粒。
 *
 * 文件头写来源网址、每份文件的 SHA-1、BSD-2 全文与 AOM 专利许可说明。生成内容不含
 * 时间，同一目录连续运行两次得到相同文件。只编 x64：程序只读下载目录与写一个头文件，
 * 不碰本驱动与开发板，不开窗口，不写注册表。
 */

#ifndef VDECVECGEN_AV1_H
#define VDECVECGEN_AV1_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vdecprobe_av1.h"

#define VDVA1_MAX_SEGMENTS 8u
#define VDVA1_MAX_FRAMES   VPA_MD5_TEXT_MAX_ENTRIES

/* 一份下载件：文件名、libaom test-data.sha1 里的 SHA-1。 */
typedef struct {
  const char *Name;
  const char *Ivf;
  const char *Md5;
  const char *Sha1Ivf;
  const char *Sha1Md5;
} VDVA1_SOURCE;

/* 一段的生成结果。Ivf 指向整份 .ivf 文件，由调用方释放。FrameCount 是时间单元
   （IVF 帧）数，DisplayCount 是显示帧数；一个时间单元里可以有多个 AV1 帧（隐藏帧），
   所以两者可以不同。 */
typedef struct {
  const char *Name;
  uint32_t    Width;
  uint32_t    Height;
  uint32_t    BitDepth;
  uint32_t    FrameCount;      /* 时间单元（IVF 帧）数 */
  uint32_t    DisplayCount;    /* 显示帧数，等于 Md5 的条数 */
  uint32_t    FilmGrain;       /* 有帧施加胶片颗粒 */
  const uint8_t *Ivf;
  size_t      IvfBytes;
  uint32_t    UnitBytes[VDVA1_MAX_FRAMES];
  char        Md5Hex[VDVA1_MAX_FRAMES][VPA_MD5_HEX_BYTES];
} VDVA1_SEGMENT;

/* ---- SHA-1（FIPS 180-4） ---------------------------------------------------------------------------------------- */

typedef struct {
  uint32_t State[5];
  uint64_t Bytes;
  uint8_t  Buf[64];
  size_t   Fill;
} VDVA1_SHA1;

static uint32_t
Vdva1Rotl (uint32_t X, unsigned N)
{
  return (X << N) | (X >> (32u - N));
}

static void
Vdva1Sha1Block (VDVA1_SHA1 *Ctx, const uint8_t Block[64])
{
  uint32_t W[80];
  uint32_t A;
  uint32_t B;
  uint32_t C;
  uint32_t D;
  uint32_t E;
  uint32_t T;
  unsigned I;

  for (I = 0u; I < 16u; I++) {
    W[I] = ((uint32_t)Block[4u * I] << 24) | ((uint32_t)Block[4u * I + 1u] << 16) |
           ((uint32_t)Block[4u * I + 2u] << 8) | (uint32_t)Block[4u * I + 3u];
  }
  for (I = 16u; I < 80u; I++) {
    W[I] = Vdva1Rotl (W[I - 3u] ^ W[I - 8u] ^ W[I - 14u] ^ W[I - 16u], 1u);
  }
  A = Ctx->State[0];
  B = Ctx->State[1];
  C = Ctx->State[2];
  D = Ctx->State[3];
  E = Ctx->State[4];
  for (I = 0u; I < 80u; I++) {
    uint32_t F;
    uint32_t K;

    if (I < 20u) {
      F = (B & C) | ((~B) & D);
      K = 0x5A827999u;
    } else if (I < 40u) {
      F = B ^ C ^ D;
      K = 0x6ED9EBA1u;
    } else if (I < 60u) {
      F = (B & C) | (B & D) | (C & D);
      K = 0x8F1BBCDCu;
    } else {
      F = B ^ C ^ D;
      K = 0xCA62C1D6u;
    }
    T = Vdva1Rotl (A, 5u) + F + E + K + W[I];
    E = D;
    D = C;
    C = Vdva1Rotl (B, 30u);
    B = A;
    A = T;
  }
  Ctx->State[0] += A;
  Ctx->State[1] += B;
  Ctx->State[2] += C;
  Ctx->State[3] += D;
  Ctx->State[4] += E;
}

static void
Vdva1Sha1Init (VDVA1_SHA1 *Ctx)
{
  Ctx->State[0] = 0x67452301u;
  Ctx->State[1] = 0xEFCDAB89u;
  Ctx->State[2] = 0x98BADCFEu;
  Ctx->State[3] = 0x10325476u;
  Ctx->State[4] = 0xC3D2E1F0u;
  Ctx->Bytes = 0u;
  Ctx->Fill = 0u;
}

static void
Vdva1Sha1Update (VDVA1_SHA1 *Ctx, const uint8_t *Data, size_t Bytes)
{
  size_t I = 0u;

  Ctx->Bytes += (uint64_t)Bytes;
  if (Ctx->Fill != 0u) {
    size_t Need = 64u - Ctx->Fill;

    if (Need > Bytes) {
      Need = Bytes;
    }
    memcpy (Ctx->Buf + Ctx->Fill, Data, Need);
    Ctx->Fill += Need;
    I += Need;
    if (Ctx->Fill == 64u) {
      Vdva1Sha1Block (Ctx, Ctx->Buf);
      Ctx->Fill = 0u;
    }
  }
  while ((I + 64u) <= Bytes) {
    Vdva1Sha1Block (Ctx, Data + I);
    I += 64u;
  }
  if (I < Bytes) {
    Ctx->Fill = Bytes - I;
    memcpy (Ctx->Buf, Data + I, Ctx->Fill);
  }
}

static void
Vdva1Sha1Final (VDVA1_SHA1 *Ctx, uint8_t Digest[20])
{
  uint64_t Bits = Ctx->Bytes * 8u;
  uint8_t Pad[72];
  size_t PadBytes;
  unsigned I;

  Pad[0] = 0x80u;
  PadBytes = (Ctx->Fill < 56u) ? (56u - Ctx->Fill) : (120u - Ctx->Fill);
  memset (Pad + 1u, 0, PadBytes - 1u);
  for (I = 0u; I < 8u; I++) {
    Pad[PadBytes + I] = (uint8_t)(Bits >> (56u - 8u * I));
  }
  Vdva1Sha1Update (Ctx, Pad, PadBytes + 8u);
  for (I = 0u; I < 5u; I++) {
    Digest[4u * I]     = (uint8_t)(Ctx->State[I] >> 24);
    Digest[4u * I + 1u] = (uint8_t)(Ctx->State[I] >> 16);
    Digest[4u * I + 2u] = (uint8_t)(Ctx->State[I] >> 8);
    Digest[4u * I + 3u] = (uint8_t)Ctx->State[I];
  }
}

static void
Vdva1Sha1Hex (const uint8_t Digest[20], char Out[41])
{
  static const char k_hex[] = "0123456789abcdef";
  unsigned I;

  for (I = 0u; I < 20u; I++) {
    Out[2u * I]     = k_hex[Digest[I] >> 4];
    Out[2u * I + 1u] = k_hex[Digest[I] & 15u];
  }
  Out[40] = '\0';
}

/* ---- 文件与目录 -------------------------------------------------------------------------------------------------- */

static int
Vdva1ReadFile (const char *Path, uint8_t **Data, size_t *Bytes)
{
  FILE *F;
  long Len;
  uint8_t *Buf;

  *Data = NULL;
  *Bytes = 0u;
  F = fopen (Path, "rb");
  if (F == NULL) {
    printf ("vdecvecgen: -av1: cannot open %s\n", Path);
    return 0;
  }
  if ((fseek (F, 0L, SEEK_END) != 0) || ((Len = ftell (F)) < 0L) ||
      (fseek (F, 0L, SEEK_SET) != 0)) {
    printf ("vdecvecgen: -av1: cannot size %s\n", Path);
    fclose (F);
    return 0;
  }
  Buf = (uint8_t *)malloc ((Len > 0L) ? (size_t)Len : 1u);
  if (Buf == NULL) {
    printf ("vdecvecgen: -av1: out of memory for %s (%ld byte(s))\n", Path, Len);
    fclose (F);
    return 0;
  }
  if ((Len > 0L) && (fread (Buf, 1u, (size_t)Len, F) != (size_t)Len)) {
    printf ("vdecvecgen: -av1: cannot read %s\n", Path);
    free (Buf);
    fclose (F);
    return 0;
  }
  fclose (F);
  *Data = Buf;
  *Bytes = (size_t)Len;
  return 1;
}

static void
Vdva1JoinPath (char *Dst, size_t Cap, const char *Dir, const char *Name)
{
  size_t Len = strlen (Dir);

  if ((Len > 0u) && ((Dir[Len - 1u] == '\\') || (Dir[Len - 1u] == '/'))) {
    (void)snprintf (Dst, Cap, "%s%s", Dir, Name);
  } else {
    (void)snprintf (Dst, Cap, "%s\\%s", Dir, Name);
  }
}

/* ---- 解析一段 ---------------------------------------------------------------------------------------------------- */

/* 解析一份 .ivf：核 IVF 帧数、序列头、每帧的 OBU 与帧头、tile 组与参考状态，
   记下每帧的帧类型与 tile 数、显示帧数，并把 .md5 的摘要原样收进段。 */
static int
Vdva1ParseSegment (VDVA1_SEGMENT *Seg, const char *Md5Text, size_t Md5Bytes)
{
  VPA_IVF Head;
  VPA_IVF_FRAME Frames[VDVA1_MAX_FRAMES];
  VPA_SEQ_HEADER Seq;
  VPA_REF_STATE Refs;
  VPA_MD5_ENTRY Entries[VDVA1_MAX_FRAMES];
  uint32_t Count = 0u;
  uint32_t Md5Count = 0u;
  uint32_t Display = 0u;
  uint32_t CodedFrames = 0u;
  uint32_t TypeCount[4] = { 0u, 0u, 0u, 0u };
  uint32_t TileMax = 0u;
  uint32_t F;
  int HaveSeq = 0;
  int Rc;

  memset (&Head, 0, sizeof (Head));
  memset (&Seq, 0, sizeof (Seq));
  memset (Entries, 0, sizeof (Entries));
  VpaRefStateInit (&Refs);
  Rc = VpaIvfParseFrames (Seg->Ivf, Seg->IvfBytes, &Head, Frames, VDVA1_MAX_FRAMES,
                          &Count);
  if (Rc != VPA_OK) {
    printf ("vdecvecgen: -av1: %s: IVF parse failed at %s (%u)\n", Seg->Name,
            (Head.Err.Field != NULL) ? Head.Err.Field : "?", (unsigned)Head.Err.Value);
    return 0;
  }
  if (Count == 0u) {
    printf ("vdecvecgen: -av1: %s: the IVF file has no frame\n", Seg->Name);
    return 0;
  }
  Seg->Width = Head.Width;
  Seg->Height = Head.Height;
  Seg->FrameCount = Count;
  for (F = 0u; F < Count; F++) {
    size_t Pos = 0u;
    size_t Next = 0u;
    VPA_OBU Obu;
    VPA_FRAME_HEADER Fh;
    VPA_TILE_GROUP Tg;
    VPA_DXVA Dx;
    int Pending = 0;

    Seg->UnitBytes[F] = Frames[F].Bytes;
    memset (&Fh, 0, sizeof (Fh));
    while (Pos < Frames[F].Bytes) {
      Rc = VpaObuNext (Frames[F].Data, Frames[F].Bytes, Pos, &Obu, &Next);
      if (Rc != VPA_OK) {
        printf ("vdecvecgen: -av1: %s: unit %u: OBU parse failed at %s (%u)\n",
                Seg->Name, (unsigned)F, (Obu.Err.Field != NULL) ? Obu.Err.Field : "?",
                (unsigned)Obu.Err.Value);
        return 0;
      }
      if (Obu.Skip != 0u) {
        Pos = Next;
        continue;
      }
      if (Obu.Type == VPA_OBU_SEQUENCE_HEADER) {
        Rc = VpaSeqHeaderFromObu (&Obu, &Seq);
        if (Rc != VPA_OK) {
          printf ("vdecvecgen: -av1: %s: sequence header failed at %s (%u)\n",
                  Seg->Name, (Seq.Err.Field != NULL) ? Seq.Err.Field : "?",
                  (unsigned)Seq.Err.Value);
          return 0;
        }
        HaveSeq = 1;
      } else if ((Obu.Type == VPA_OBU_FRAME) || (Obu.Type == VPA_OBU_FRAME_HEADER)) {
        int Existing = 0;

        if (HaveSeq == 0) {
          printf ("vdecvecgen: -av1: %s: unit %u has no sequence header before it\n",
                  Seg->Name, (unsigned)F);
          return 0;
        }
        Rc = VpaFrameHeaderParse (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
        if (Rc != VPA_OK) {
          printf ("vdecvecgen: -av1: %s: unit %u: header failed at %s (%u)\n",
                  Seg->Name, (unsigned)F,
                  (Fh.Err.Field != NULL) ? Fh.Err.Field : "?", (unsigned)Fh.Err.Value);
          return 0;
        }
        if (Fh.ShowExistingFrame != 0u) {
          Rc = VpaShowExistingParse (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
          if (Rc != VPA_OK) {
            printf ("vdecvecgen: -av1: %s: unit %u: show_existing failed at %s (%u)\n",
                    Seg->Name, (unsigned)F,
                    (Fh.Err.Field != NULL) ? Fh.Err.Field : "?", (unsigned)Fh.Err.Value);
            return 0;
          }
          Rc = VpaFrameBuild (&Seq, &Fh, NULL, 0u, &Refs, &Dx);
          if (Rc != VPA_OK) {
            printf ("vdecvecgen: -av1: %s: unit %u: build failed at %s (%u)\n",
                    Seg->Name, (unsigned)F,
                    (Dx.Err.Field != NULL) ? Dx.Err.Field : "?", (unsigned)Dx.Err.Value);
            return 0;
          }
          Existing = 1;
        } else {
          Rc = VpaFrameHeaderParseRest (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
          if (Rc != VPA_OK) {
            printf ("vdecvecgen: -av1: %s: unit %u: header tail failed at %s (%u)\n",
                    Seg->Name, (unsigned)F,
                    (Fh.Err.Field != NULL) ? Fh.Err.Field : "?", (unsigned)Fh.Err.Value);
            return 0;
          }
          if (Obu.Type == VPA_OBU_FRAME) {
            Rc = VpaTileGroupFromFrameObu (&Obu, &Fh, &Tg);
            if (Rc != VPA_OK) {
              printf ("vdecvecgen: -av1: %s: unit %u: tile group failed at %s (%u)\n",
                      Seg->Name, (unsigned)F,
                      (Tg.Err.Field != NULL) ? Tg.Err.Field : "?", (unsigned)Tg.Err.Value);
              return 0;
            }
            Rc = VpaFrameBuild (&Seq, &Fh, &Tg, 0u, &Refs, &Dx);
            if (Rc != VPA_OK) {
              printf ("vdecvecgen: -av1: %s: unit %u: build failed at %s (%u)\n",
                      Seg->Name, (unsigned)F,
                      (Dx.Err.Field != NULL) ? Dx.Err.Field : "?", (unsigned)Dx.Err.Value);
              return 0;
            }
            Existing = 0;
          } else {
            Pending = 1;
            Pos = Next;
            continue;
          }
        }
        {
          uint32_t Type = Fh.FrameType;
          uint32_t Tiles = Fh.Tile.TileCols * Fh.Tile.TileRows;

          if (Existing != 0) {
            Type = Refs.RefFrameType[Fh.FrameToShowMapIdx];
            Tiles = 0u;
          }
          if (Type < 4u) {
            TypeCount[Type]++;
          }
          if (Tiles > TileMax) {
            TileMax = Tiles;
          }
          if (Fh.FilmGrain.ApplyGrain != 0u) {
            Seg->FilmGrain = 1u;
          }
          if ((Fh.ShowExistingFrame != 0u) || (Fh.ShowFrame != 0u)) {
            Display++;
          }
          printf ("vdecvecgen: -av1:   unit %u frame %u %s type %u tiles %u\n",
                  (unsigned)F, (unsigned)CodedFrames, (Existing != 0) ? "existing" : "coded",
                  (unsigned)Type, (unsigned)Tiles);
          CodedFrames++;
        }
      } else if (Obu.Type == VPA_OBU_TILE_GROUP) {
        if (Pending == 0) {
          printf ("vdecvecgen: -av1: %s: unit %u: tile group without a frame header\n",
                  Seg->Name, (unsigned)F);
          return 0;
        }
        Rc = VpaTileGroupFromObu (&Obu, &Fh, &Tg);
        if (Rc != VPA_OK) {
          printf ("vdecvecgen: -av1: %s: unit %u: tile group failed at %s (%u)\n",
                  Seg->Name, (unsigned)F,
                  (Tg.Err.Field != NULL) ? Tg.Err.Field : "?", (unsigned)Tg.Err.Value);
          return 0;
        }
        Rc = VpaFrameBuild (&Seq, &Fh, &Tg, 0u, &Refs, &Dx);
        if (Rc != VPA_OK) {
          printf ("vdecvecgen: -av1: %s: unit %u: build failed at %s (%u)\n",
                  Seg->Name, (unsigned)F,
                  (Dx.Err.Field != NULL) ? Dx.Err.Field : "?", (unsigned)Dx.Err.Value);
          return 0;
        }
        {
          uint32_t Tiles = Fh.Tile.TileCols * Fh.Tile.TileRows;

          if (Fh.FrameType < 4u) {
            TypeCount[Fh.FrameType]++;
          }
          if (Tiles > TileMax) {
            TileMax = Tiles;
          }
          if (Fh.FilmGrain.ApplyGrain != 0u) {
            Seg->FilmGrain = 1u;
          }
          if ((Fh.ShowExistingFrame != 0u) || (Fh.ShowFrame != 0u)) {
            Display++;
          }
          printf ("vdecvecgen: -av1:   unit %u frame %u coded type %u tiles %u\n",
                  (unsigned)F, (unsigned)CodedFrames, (unsigned)Fh.FrameType,
                  (unsigned)Tiles);
          CodedFrames++;
        }
        Pending = 0;
      }
      Pos = Next;
    }
    if (Pending != 0) {
      printf ("vdecvecgen: -av1: %s: unit %u has a frame header without a tile group\n",
              Seg->Name, (unsigned)F);
      return 0;
    }
  }
  printf ("vdecvecgen: -av1: %s: %u coded frame(s), types key %u inter %u intra_only %u "
          "switch %u, max tiles %u\n", Seg->Name, (unsigned)CodedFrames,
          (unsigned)TypeCount[VPA_FRAME_TYPE_KEY], (unsigned)TypeCount[VPA_FRAME_TYPE_INTER],
          (unsigned)TypeCount[VPA_FRAME_TYPE_INTRA_ONLY],
          (unsigned)TypeCount[VPA_FRAME_TYPE_SWITCH], (unsigned)TileMax);
  if (HaveSeq == 0) {
    printf ("vdecvecgen: -av1: %s: the stream has no sequence header\n", Seg->Name);
    return 0;
  }
  Seg->BitDepth = Seq.BitDepth;
  if ((Seg->Width != Seq.MaxFrameWidth) || (Seg->Height != Seq.MaxFrameHeight)) {
    printf ("vdecvecgen: -av1: %s: IVF says %ux%u, sequence header says %ux%u\n",
            Seg->Name, (unsigned)Seg->Width, (unsigned)Seg->Height,
            (unsigned)Seq.MaxFrameWidth, (unsigned)Seq.MaxFrameHeight);
    return 0;
  }
  Rc = VpaMd5TextParse (Md5Text, Md5Bytes, Entries, VDVA1_MAX_FRAMES, &Md5Count);
  if (Rc != VPA_OK) {
    printf ("vdecvecgen: -av1: %s: .md5 parse failed (rc %d)\n", Seg->Name, Rc);
    return 0;
  }
  if (Md5Count != Display) {
    printf ("vdecvecgen: -av1: %s: %u display frame(s) but %u md5 line(s)\n", Seg->Name,
            (unsigned)Display, (unsigned)Md5Count);
    return 0;
  }
  Seg->DisplayCount = Display;
  for (F = 0u; F < Md5Count; F++) {
    memcpy (Seg->Md5Hex[F], Entries[F].Hex, VPA_MD5_HEX_BYTES);
  }
  return 1;
}

/* ---- 生成头文件 -------------------------------------------------------------------------------------------------- */

static void
Vdva1WriteBytes (FILE *F, const char *Name, const uint8_t *Data, size_t Bytes)
{
  size_t I;

  (void)fprintf (F, "static const uint8_t %s[] = {\n", Name);
  for (I = 0u; I < Bytes; I++) {
    if ((I % 16u) == 0u) {
      (void)fputs ("  ", F);
    }
    (void)fprintf (F, "0x%02x", (unsigned)Data[I]);
    if (I + 1u < Bytes) {
      (void)fputs (",", F);
    }
    if (((I % 16u) == 15u) || (I + 1u == Bytes)) {
      (void)fputs ("\n", F);
    } else {
      (void)fputs (" ", F);
    }
  }
  (void)fputs ("};\n\n", F);
}

/* 8 份下载件与 libaom test/test-data.sha1 记录的 SHA-1。 */
static const VDVA1_SOURCE k_vdva1Sources[VDVA1_MAX_SEGMENTS] = {
  { "av1-1-b8-01-size-66x66", "av1-1-b8-01-size-66x66.ivf",
    "av1-1-b8-01-size-66x66.ivf.md5",
    "68b47b386f61d67cb5b824a7e6bf87c8b9c2bf7b",
    "25974893956ebd92df474325946130c34f880ea7" },
  { "av1-1-b8-01-size-196x196", "av1-1-b8-01-size-196x196.ivf",
    "av1-1-b8-01-size-196x196.ivf.md5",
    "9f386d19c87dbfd6ac84a06d2393dd88863ac003",
    "788f77f655f55de3db94dd69870316134c149116" },
  { "av1-1-b8-04-cdfupdate", "av1-1-b8-04-cdfupdate.ivf",
    "av1-1-b8-04-cdfupdate.ivf.md5",
    "afca5502a489692b0a3c120370b0f43b8fc572a1",
    "13b9423155a08d5e3a2fd9ae4a973bb046718cdf" },
  { "av1-1-b8-06-mfmv", "av1-1-b8-06-mfmv.ivf",
    "av1-1-b8-06-mfmv.ivf.md5",
    "b48a717c7c003b8dd23c3c2caed1ac673380fdb3",
    "1424e3cb53e00eb56b94f4c725826274212c42b6" },
  { "av1-1-b8-23-film_grain-50", "av1-1-b8-23-film_grain-50.ivf",
    "av1-1-b8-23-film_grain-50.ivf.md5",
    "11bb40026103182c23a88133edafca369e5575e2",
    "c58ccf7ff04711acc559c06f0bfce3c5b14800c3" },
  { "av1-1-b10-00-quantizer-40", "av1-1-b10-00-quantizer-40.ivf",
    "av1-1-b10-00-quantizer-40.ivf.md5",
    "86e754e55e9b63c6e0a4fef01761414f8a6b61ca",
    "99a71accf6457264e45ca80d3b1f082ee5acdecc" },
  { "av1-1-b10-23-film_grain-50", "av1-1-b10-23-film_grain-50.ivf",
    "av1-1-b10-23-film_grain-50.ivf.md5",
    "2f883c7e11c21a31f79bd9c809541be90b0c7c4a",
    "83f2094fca597ad38b4fd623b807de1774c53ffb" },
  { "av1-1-b8-16-intra_only-intrabc-extreme-dv",
    "av1-1-b8-16-intra_only-intrabc-extreme-dv.ivf",
    "av1-1-b8-16-intra_only-intrabc-extreme-dv.ivf.md5",
    "c7f336958e7af6162c20ddc84d67c7dfa9826910",
    "36a4fcf07e645ed522cde5845dd9c6ab2b2d1502" },
};

static int
Vdva1WriteHeader (const char *Path, const VDVA1_SEGMENT *Seg, uint32_t Count)
{
  FILE *F;
  uint32_t I;
  uint32_t J;

  F = fopen (Path, "wb");
  if (F == NULL) {
    printf ("vdecvecgen: -av1: cannot create %s\n", Path);
    return 0;
  }
  (void)fprintf (F,
    "/*\n"
    " * gpu-win/mesa/tests/vdecprobe/vdecprobe_av1_vectors.h：AV1 解码向量（由程序生成，不要手改）。\n"
    " *\n"
    " * SPDX-License-Identifier: MIT AND BSD-2-Clause\n"
    " * Copyright (c) 2026 Meari\n"
    " * 码流部分：Copyright (c) 2016, Alliance for Open Media（BSD-2-Clause，全文见下）。\n"
    " *\n"
    " * 生成命令：mesa\\tests\\out\\x64\\vdecvecgen.exe -av1 <下载目录> <本文件>\n"
    " * 来源：libaom 的测试码流，https://storage.googleapis.com/aom-test-data/<文件名>；\n"
    " *       逐帧参照是同目录的 <文件名>.md5。完整性按 libaom test/test-data.sha1 的 SHA-1 核对。\n"
    " *\n"
    " * 来源与 SHA-1：\n");
  for (I = 0u; I < Count; I++) {
    (void)fprintf (F, " *   %s  %s\n", k_vdva1Sources[I].Ivf, k_vdva1Sources[I].Sha1Ivf);
    (void)fprintf (F, " *   %s  %s\n", k_vdva1Sources[I].Md5, k_vdva1Sources[I].Sha1Md5);
  }
  (void)fprintf (F,
    " *\n"
    " * 每段的 Ivf 是整份 .ivf 文件（32 字节文件头、每帧 12 字节帧头与载荷）；UnitBytes 是\n"
    " * 每个时间单元（IVF 帧）的载荷字节数；Md5 是显示帧的逐帧 MD5，条数等于 DisplayCount。\n"
    " * 一个时间单元里可以有多个 AV1 帧（隐藏帧），所以 FrameCount（时间单元数）与\n"
    " * DisplayCount 可以不同。MD5 的口径与 libaom 相同：\n"
    " * 按 Y、U、V 三个平面的可见区算，8 位每样本 1 字节，10 位每样本 2 字节小端，含胶片颗粒。\n"
    " *\n"
    " * 许可：下列测试码流按 BSD-2-Clause 提供（Copyright (c) 2016, Alliance for Open Media. All rights reserved.）。\n"
    " * 全文如下；这些码流同时适用 AOMedia 的 AV1 专利许可 1.0\n"
    " * （https://aomedia.org/license/patent-license/）。本文件只原样收录码流，不做修改。\n"
    " *\n"
    " * Redistribution and use in source and binary forms, with or without\n"
    " * modification, are permitted provided that the following conditions\n"
    " * are met:\n"
    " *\n"
    " * 1. Redistributions of source code must retain the above copyright\n"
    " *    notice, this list of conditions and the following disclaimer.\n"
    " *\n"
    " * 2. Redistributions in binary form must reproduce the above copyright\n"
    " *    notice, this list of conditions and the following disclaimer in\n"
    " *    the documentation and/or other materials provided with the\n"
    " *    distribution.\n"
    " *\n"
    " * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS\n"
    " * \"AS IS\" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT\n"
    " * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS\n"
    " * FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE\n"
    " * COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,\n"
    " * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,\n"
    " * BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;\n"
    " * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER\n"
    " * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT\n"
    " * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN\n"
    " * ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE\n"
    " * POSSIBILITY OF SUCH DAMAGE.\n"
    " */\n\n"
    "#ifndef VDECPROBE_AV1_VECTORS_H\n"
    "#define VDECPROBE_AV1_VECTORS_H\n\n"
    "#include <stddef.h>\n"
    "#include <stdint.h>\n\n"
    "typedef struct {\n"
    "  const char *Name;\n"
    "  uint32_t    Width;\n"
    "  uint32_t    Height;\n"
    "  uint32_t    BitDepth;\n"
    "  uint32_t    FrameCount;      /* 时间单元（IVF 帧）数 */\n"
    "  uint32_t    DisplayCount;    /* 显示帧数，等于 Md5 的条数 */\n"
    "  uint32_t    FilmGrain;       /* 有帧施加胶片颗粒 */\n"
    "  const uint8_t *Ivf;          /* 整份 .ivf 文件 */\n"
    "  size_t      IvfBytes;\n"
    "  const uint32_t *UnitBytes;   /* FrameCount 项，时间单元的载荷字节数 */\n"
    "  const char *const *Md5;      /* DisplayCount 项，32 位小写十六进制 */\n"
    "} VDVA1_SEGMENT;\n\n"
    "#define VDVA1_SEGMENT_COUNT %u\n\n", (unsigned)Count);

  for (I = 0u; I < Count; I++) {
    char Id[64];
    char Name[96];

    IdentOf (Seg[I].Name, Id, sizeof (Id));
    (void)snprintf (Name, sizeof (Name), "k_vdva1_%s_ivf", Id);
    Vdva1WriteBytes (F, Name, Seg[I].Ivf, Seg[I].IvfBytes);
    (void)fprintf (F, "static const uint32_t k_vdva1_%s_unit_bytes[] = {", Id);
    for (J = 0u; J < Seg[I].FrameCount; J++) {
      (void)fprintf (F, "%s%u", (J == 0u) ? "" : ", ", (unsigned)Seg[I].UnitBytes[J]);
    }
    (void)fputs ("};\n\n", F);
    (void)fprintf (F, "static const char *const k_vdva1_%s_md5[] = {\n", Id);
    for (J = 0u; J < Seg[I].DisplayCount; J++) {
      (void)fprintf (F, "  \"%s\"%s\n", Seg[I].Md5Hex[J],
                     (J + 1u < Seg[I].DisplayCount) ? "," : "");
    }
    (void)fputs ("};\n\n", F);
  }

  (void)fputs ("static const VDVA1_SEGMENT k_vdva1_segments[] = {\n", F);
  for (I = 0u; I < Count; I++) {
    char Id[64];

    IdentOf (Seg[I].Name, Id, sizeof (Id));
    (void)fprintf (F,
      "  { \"%s\", %u, %u, %u, %u, %u, %u,\n"
      "    k_vdva1_%s_ivf, sizeof (k_vdva1_%s_ivf),\n"
      "    k_vdva1_%s_unit_bytes, k_vdva1_%s_md5 }%s\n",
      Seg[I].Name, (unsigned)Seg[I].Width, (unsigned)Seg[I].Height,
      (unsigned)Seg[I].BitDepth, (unsigned)Seg[I].FrameCount,
      (unsigned)Seg[I].DisplayCount, (unsigned)Seg[I].FilmGrain,
      Id, Id, Id, Id, (I + 1u < Count) ? "," : "");
  }
  (void)fputs ("};\n\n#endif /* VDECPROBE_AV1_VECTORS_H */\n", F);
  (void)fclose (F);
  return 1;
}

/* ---- 主入口 ------------------------------------------------------------------------------------------------------ */

static int
Vdva1Gen (const char *Dir, const char *Path)
{
  VDVA1_SEGMENT Seg[VDVA1_MAX_SEGMENTS];
  uint8_t *Ivf[VDVA1_MAX_SEGMENTS];
  uint8_t *Md5[VDVA1_MAX_SEGMENTS];
  size_t IvfBytes[VDVA1_MAX_SEGMENTS];
  size_t Md5Bytes[VDVA1_MAX_SEGMENTS];
  uint32_t I;
  int Ok = 1;

  memset (Seg, 0, sizeof (Seg));
  memset (Ivf, 0, sizeof (Ivf));
  memset (Md5, 0, sizeof (Md5));
  memset (IvfBytes, 0, sizeof (IvfBytes));
  memset (Md5Bytes, 0, sizeof (Md5Bytes));
  for (I = 0u; (I < VDVA1_MAX_SEGMENTS) && (Ok != 0); I++) {
    char PathIvf[512];
    char PathMd5[512];
    uint8_t Digest[20];
    char Hex[41];
    VDVA1_SHA1 Sha;

    Vdva1JoinPath (PathIvf, sizeof (PathIvf), Dir, k_vdva1Sources[I].Ivf);
    Vdva1JoinPath (PathMd5, sizeof (PathMd5), Dir, k_vdva1Sources[I].Md5);
    if (Vdva1ReadFile (PathIvf, &Ivf[I], &IvfBytes[I]) == 0) {
      Ok = 0;
      break;
    }
    if (Vdva1ReadFile (PathMd5, &Md5[I], &Md5Bytes[I]) == 0) {
      Ok = 0;
      break;
    }
    Vdva1Sha1Init (&Sha);
    Vdva1Sha1Update (&Sha, Ivf[I], IvfBytes[I]);
    Vdva1Sha1Final (&Sha, Digest);
    Vdva1Sha1Hex (Digest, Hex);
    if (strcmp (Hex, k_vdva1Sources[I].Sha1Ivf) != 0) {
      printf ("vdecvecgen: -av1: %s: SHA-1 %s does not match libaom %s\n", PathIvf, Hex,
              k_vdva1Sources[I].Sha1Ivf);
      Ok = 0;
      break;
    }
    Vdva1Sha1Init (&Sha);
    Vdva1Sha1Update (&Sha, Md5[I], Md5Bytes[I]);
    Vdva1Sha1Final (&Sha, Digest);
    Vdva1Sha1Hex (Digest, Hex);
    if (strcmp (Hex, k_vdva1Sources[I].Sha1Md5) != 0) {
      printf ("vdecvecgen: -av1: %s: SHA-1 %s does not match libaom %s\n", PathMd5, Hex,
              k_vdva1Sources[I].Sha1Md5);
      Ok = 0;
      break;
    }
    Seg[I].Name = k_vdva1Sources[I].Name;
    Seg[I].Ivf = Ivf[I];
    Seg[I].IvfBytes = IvfBytes[I];
    if (Vdva1ParseSegment (&Seg[I], (const char *)Md5[I], Md5Bytes[I]) == 0) {
      Ok = 0;
      break;
    }
    printf ("vdecvecgen: -av1: %s %ux%u depth %u, %u unit(s), %u display frame(s), "
            "grain %u\n", Seg[I].Name, (unsigned)Seg[I].Width, (unsigned)Seg[I].Height,
            (unsigned)Seg[I].BitDepth, (unsigned)Seg[I].FrameCount,
            (unsigned)Seg[I].DisplayCount, (unsigned)Seg[I].FilmGrain);
  }
  if (Ok != 0) {
    Ok = Vdva1WriteHeader (Path, Seg, VDVA1_MAX_SEGMENTS);
  }
  for (I = 0u; I < VDVA1_MAX_SEGMENTS; I++) {
    free (Ivf[I]);
    free (Md5[I]);
  }
  if (Ok != 0) {
    printf ("vdecvecgen: -av1: wrote %s (%u segment(s))\n", Path,
            (unsigned)VDVA1_MAX_SEGMENTS);
  }
  return (Ok != 0) ? 0 : 1;
}

#endif /* VDECVECGEN_AV1_H */

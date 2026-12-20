/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_webm.h：WebM/Matroska 最小拆包。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 用途：把 libvpx 一致性码流的 .webm 拆成所选轨道的全部帧，供生成器写向量头、
 * 供探针的 -vp9 -file 读磁盘上的码流。只拆这几个测试流用到的结构：EBML 头、
 * Segment、Tracks（轨道号、类型、CodecID）、Cluster 的时间戳（Timecode）与 SimpleBlock
 * （轨道号、时间戳、标志、无 lacing 的单帧）。其余元素按"知道不认识"跳过；未知长度按到
 * 父元素末尾为止处理。轨道选 CodecID 为 V_VP9 的，没有时选 TrackType 1（视频）的，再没有
 * 时选第一个轨道。块的时间戳是"所在簇的 Timecode 加块内时间戳"（Matroska 的块内时间戳
 * 相对簇；簇里没有 Timecode 元素时簇时间戳按 0 计），帧按这个值稳定排序：相同的保持文件
 * 序，即解码序。多簇文件按它排出的次序与文件里的块次序相同。
 *
 * 结构 VDV_WEBM 由调用方持有并清零：文件字节的缓冲归调用方（本文件不分配、不读文件），
 * 拆出的帧指向那块缓冲；块表与帧表由 VdwWebmParse 按文件里的实际数目分配（从 32 项起、
 * 不够时加倍），调用方用完以 VdwWebmFree 释放，数据缓冲仍由调用方释放。函数都是
 * static inline、没有全局可写状态，包含本文件而只用一部分函数时不报未使用函数。
 *
 * 拆包失败时写一行到标准输出，前缀由调用方给：生成器给 "vdecvecgen" 得到
 * "vdecvecgen: webm demux failed: …"，探针给段名或程序名。同一段只写第一条失败原因，
 * 之后的失败不再写（第一次失败之后就停止往下拆）；失败时已分配的表由 VdwWebmParse
 * 自己释放。
 */

#ifndef VDECPROBE_WEBM_H
#define VDECPROBE_WEBM_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 内置向量每段的帧数上界（生成器的逐帧表按它开）。拆包的表按文件里的实际数目分配，
   不受这个值限制。 */
#define VDV_WEBM_MAX_FRAMES 64u

/* WebM/Matroska 最小拆包的结果：整个文件、拆包收到的块与按时间序排好的该轨道全部帧。
   块表与帧表的容量由 VdwWebmParse 分配，调用方只看 Count 与各个表的前 Count 项。 */
typedef struct {
  uint8_t       *Data;
  size_t         Bytes;
  uint32_t       Track;                        /* 选中的轨道号（vint 剥标记后的值） */
  const uint8_t **Block;                       /* 拆包先收全部轨道的块，选轨道后再筛 */
  uint32_t      *BlockBytes;
  int32_t       *BlockTime;                    /* 簇时间戳加块内时间戳（毫秒） */
  uint32_t      *BlockTrackOf;
  uint32_t       BlockCapacity;                /* 块表分配到的项数 */
  uint32_t       BlockCount;
  const uint8_t **Frame;
  uint32_t      *FrameBytes;
  int32_t       *Timecode;                     /* 与 BlockTime 同义：簇时间戳加块内时间戳 */
  uint32_t       FrameCapacity;                /* 帧表分配到的项数 */
  uint32_t       FrameCount;
} VDV_WEBM;

/* 走元素树时的状态。Prefix 是失败行的前缀，由调用方在解析之前给出。簇的四个字段在走进
   一个 Cluster 时清零，走出时恢复上一层的值（簇不嵌套，恢复只为状态可重用）。 */
typedef struct {
  VDV_WEBM   *W;
  const char *Prefix;
  uint32_t    TrackNumber[8];
  uint32_t    TrackType[8];
  int         TrackVp9[8];
  uint32_t    TrackCount;
  int         CurrentTrackEntry;      /* 正在读的 TrackEntry 下标，-1 表示不在里面 */
  int         InCluster;              /* 1 = 正在走一个 Cluster 的子元素 */
  uint64_t    ClusterTimecode;        /* 当前簇的 Timecode，没有这个元素时为 0 */
  uint32_t    ClusterBlocks;          /* 当前簇里已拆到的块数 */
  size_t      ClusterFirstBlock;      /* 当前簇第一个块的偏移，写"时间戳在块之后"的原因用 */
  int         Failed;
} VDV_WEBM_CTX;

static inline void
WebmFail (VDV_WEBM_CTX *C, const char *What)
{
  if (C->Failed == 0) {
    printf ("%s: webm demux failed: %s\n", (C->Prefix != NULL) ? C->Prefix : "webm", What);
    C->Failed = 1;
  }
}

/* 释放块表与帧表。文件字节的缓冲 Data 与 Bytes 归调用方，本函数不动它。表指针与数目
   清零之后，同一结构可以再拆一次。 */
static inline void
VdwWebmFree (VDV_WEBM *W)
{
  free (W->Block);
  free (W->BlockBytes);
  free (W->BlockTime);
  free (W->BlockTrackOf);
  free (W->Frame);
  free (W->FrameBytes);
  free (W->Timecode);
  W->Block          = NULL;
  W->BlockBytes     = NULL;
  W->BlockTime      = NULL;
  W->BlockTrackOf   = NULL;
  W->BlockCapacity  = 0u;
  W->BlockCount     = 0u;
  W->Frame          = NULL;
  W->FrameBytes     = NULL;
  W->Timecode       = NULL;
  W->FrameCapacity  = 0u;
  W->FrameCount     = 0u;
  W->Track          = 0u;
}

/* 表的下一档容量：从 32 项起每次加倍，到够 Need 项为止。 */
static inline uint32_t
WebmNextCapacity (uint32_t Current, uint32_t Need)
{
  uint32_t Cap = (Current == 0u) ? 32u : Current;

  while (Cap < Need) {
    Cap = (Cap > 0x3FFFFFFFu) ? Need : (Cap * 2u);
  }
  return Cap;
}

/* 块表的容量扩到至少 Need 项：四张表一起扩。任何一张分配失败时回 0，容量字段不前进
   （已扩的表留着，下一次按同一容量再扩）。 */
static inline int
WebmGrowBlocks (VDV_WEBM *W, uint32_t Need)
{
  uint32_t Cap;
  void    *New;

  if (Need <= W->BlockCapacity) {
    return 1;
  }
  Cap = WebmNextCapacity (W->BlockCapacity, Need);
  New = realloc (W->Block, (size_t)Cap * sizeof (W->Block[0]));
  if (New == NULL) {
    return 0;
  }
  W->Block = (const uint8_t **)New;
  New = realloc (W->BlockBytes, (size_t)Cap * sizeof (W->BlockBytes[0]));
  if (New == NULL) {
    return 0;
  }
  W->BlockBytes = (uint32_t *)New;
  New = realloc (W->BlockTime, (size_t)Cap * sizeof (W->BlockTime[0]));
  if (New == NULL) {
    return 0;
  }
  W->BlockTime = (int32_t *)New;
  New = realloc (W->BlockTrackOf, (size_t)Cap * sizeof (W->BlockTrackOf[0]));
  if (New == NULL) {
    return 0;
  }
  W->BlockTrackOf  = (uint32_t *)New;
  W->BlockCapacity = Cap;
  return 1;
}

/* 帧表的容量扩到至少 Need 项，规则同上。 */
static inline int
WebmGrowFrames (VDV_WEBM *W, uint32_t Need)
{
  uint32_t Cap;
  void    *New;

  if (Need <= W->FrameCapacity) {
    return 1;
  }
  Cap = WebmNextCapacity (W->FrameCapacity, Need);
  New = realloc (W->Frame, (size_t)Cap * sizeof (W->Frame[0]));
  if (New == NULL) {
    return 0;
  }
  W->Frame = (const uint8_t **)New;
  New = realloc (W->FrameBytes, (size_t)Cap * sizeof (W->FrameBytes[0]));
  if (New == NULL) {
    return 0;
  }
  W->FrameBytes = (uint32_t *)New;
  New = realloc (W->Timecode, (size_t)Cap * sizeof (W->Timecode[0]));
  if (New == NULL) {
    return 0;
  }
  W->Timecode      = (int32_t *)New;
  W->FrameCapacity = Cap;
  return 1;
}

/* 读一个 vint：原值（保留标记位）进 Value，字节数进 Len。 */
static inline int
WebmVint (const uint8_t *D, size_t B, size_t Pos, uint64_t *Value, size_t *Len)
{
  uint64_t V;
  unsigned I;

  if (Pos >= B) {
    return 0;
  }
  V = D[Pos];
  {
    uint64_t Mask = 0x80u;
    size_t L = 1u;
    while (L < 8u && (V & Mask) == 0u) {
      Mask >>= 1u;
      L++;
    }
    if ((V & Mask) == 0u) {
      return 0;   /* 8 字节仍没有标记位：不是合法 vint */
    }
    *Len = L;
  }
  for (I = 1u; I < (unsigned)*Len; I++) {
    if (Pos + I >= B) {
      return 0;
    }
    V = (V << 8) | D[Pos + I];
  }
  *Value = V;
  return 1;
}

/* 元素 ID：保留标记位的原值（Matroska 的元素 ID 按含标记位的值写，例如 Segment 是
 * 0x18538067），最长 4 字节。 */
static inline int
WebmReadId (const uint8_t *D, size_t B, size_t Pos, uint32_t *Id, size_t *IdBytes)
{
  uint64_t Raw;
  size_t Len;

  if ((WebmVint (D, B, Pos, &Raw, &Len) == 0) || (Len > 4u)) {
    return 0;
  }
  *Id      = (uint32_t)Raw;
  *IdBytes = Len;
  return 1;
}

/* 长度：剥掉标记位后的值；全部数据位为 1 表示未知长度（到父元素末尾为止）。 */
static inline int
WebmReadSize (const uint8_t *D, size_t B, size_t Pos, uint64_t *Size, int *Unknown, size_t *SzBytes)
{
  uint64_t Raw;
  size_t Len;
  uint64_t Max;

  if ((WebmVint (D, B, Pos, &Raw, &Len) == 0) || (Len > 8u)) {
    return 0;
  }
  Max      = (1ULL << (7u * Len)) - 1ULL;   /* 8 字节长度的标记位在 bit63，数据位是低 56 位 */
  *Size    = Raw & Max;
  *Unknown = (*Size == Max);
  *SzBytes = Len;
  return 1;
}

/* vint 内容（TrackNumber）：剥标记位。 */
static inline int
WebmReadUint (const uint8_t *D, size_t B, size_t Pos, size_t Bytes, uint32_t *Value)
{
  uint64_t V = 0u;
  size_t I;

  if (Pos + Bytes > B) {
    return 0;
  }
  for (I = 0u; I < Bytes; I++) {
    V = (V << 8) | D[Pos + I];
  }
  *Value = (uint32_t)V;
  return 1;
}

/* 无符号整数字段（Cluster 的 Timecode）：1～8 字节，大端。字段长度不在这个范围内时回 0。 */
static inline int
WebmReadUint64 (const uint8_t *D, size_t B, size_t Pos, size_t Bytes, uint64_t *Value)
{
  uint64_t V = 0u;
  size_t I;

  if ((Bytes == 0u) || (Bytes > 8u) || (Pos + Bytes > B)) {
    return 0;
  }
  for (I = 0u; I < Bytes; I++) {
    V = (V << 8) | D[Pos + I];
  }
  *Value = V;
  return 1;
}

/* 块的绝对时间戳：所在簇的 Timecode 加块内时间戳。Matroska 的簇时间戳是无符号整数，块内
   时间戳是 16 位有符号数；和按 64 位算，超出 int32_t 时写一行失败原因并回 0，不截断（截断
   会把块排到错的次序上）。簇里没有 Timecode 时簇时间戳为 0，和就是块内时间戳。 */
static inline int
WebmTotalTime (VDV_WEBM_CTX *C, int32_t BlockTime, int32_t *Total)
{
  int64_t Sum;
  char    Why[96];

  if ((C->ClusterTimecode > (uint64_t)0x7FFFFFFFu) ||
      ((int64_t)C->ClusterTimecode + (int64_t)BlockTime > (int64_t)0x7FFFFFFF) ||
      ((int64_t)C->ClusterTimecode + (int64_t)BlockTime < -((int64_t)0x7FFFFFFF) - 1)) {
    snprintf (Why, sizeof (Why), "cluster timecode %llu + block %d out of range",
              (unsigned long long)C->ClusterTimecode, (int)BlockTime);
    WebmFail (C, Why);
    return 0;
  }
  Sum = (int64_t)C->ClusterTimecode + (int64_t)BlockTime;
  *Total = (int32_t)Sum;
  return 1;
}

/* SimpleBlock/Block 的载荷：轨道号 vint、2 字节有符号时间戳、1 字节标志，之后是帧。 */
static inline void
WebmBlock (VDV_WEBM_CTX *C, size_t Payload, size_t PayloadEnd)
{
  VDV_WEBM *W = C->W;
  const uint8_t *D = W->Data;
  uint64_t RawTrack;
  size_t TrackLen;
  uint32_t Track;
  size_t Head;
  int32_t Timecode;
  int32_t Total;
  unsigned Flags;
  size_t FrameStart;

  if (WebmVint (D, W->Bytes, Payload, &RawTrack, &TrackLen) == 0) {
    WebmFail (C, "block track number");
    return;
  }
  Track = (uint32_t)(RawTrack & ((1ULL << (7u * TrackLen)) - 1ULL));
  Head  = Payload + TrackLen;
  if (Head + 3u > PayloadEnd) {
    WebmFail (C, "block header");
    return;
  }
  Timecode = (int32_t)(int16_t)(((uint16_t)D[Head] << 8) | (uint16_t)D[Head + 1u]);
  Flags    = D[Head + 2u];
  if ((Flags & 0x06u) != 0u) {
    WebmFail (C, "block lacing (these vectors do not use lacing)");
    return;
  }
  if (C->ClusterBlocks == 0u) {
    C->ClusterFirstBlock = Payload;
  }
  C->ClusterBlocks++;
  if (WebmTotalTime (C, Timecode, &Total) == 0) {
    return;
  }
  FrameStart = Head + 3u;
  if (WebmGrowBlocks (W, W->BlockCount + 1u) == 0) {
    char Why[64];

    snprintf (Why, sizeof (Why), "no memory for %u block(s)", (unsigned)(W->BlockCount + 1u));
    WebmFail (C, Why);
    return;
  }
  W->Block[W->BlockCount]        = D + FrameStart;
  W->BlockBytes[W->BlockCount]   = (uint32_t)(PayloadEnd - FrameStart);
  W->BlockTime[W->BlockCount]    = Total;
  W->BlockTrackOf[W->BlockCount] = Track;
  W->BlockCount++;
}

/* 把选中轨道的块筛成帧；没有 Tracks 时（轨道号 0）全收。 */
static inline void
WebmPickTrack (VDV_WEBM_CTX *C)
{
  VDV_WEBM *W = C->W;
  uint32_t I;

  for (I = 0u; I < W->BlockCount; I++) {
    if ((W->Track != 0u) && (W->BlockTrackOf[I] != W->Track)) {
      continue;
    }
    if (WebmGrowFrames (W, W->FrameCount + 1u) == 0) {
      char Why[72];

      snprintf (Why, sizeof (Why), "no memory for %u frame(s) for the track",
                (unsigned)(W->FrameCount + 1u));
      WebmFail (C, Why);
      W->FrameCount = 0u;
      return;
    }
    W->Frame[W->FrameCount]      = W->Block[I];
    W->FrameBytes[W->FrameCount] = W->BlockBytes[I];
    W->Timecode[W->FrameCount]   = W->BlockTime[I];
    W->FrameCount++;
  }
}

/* 帧的稳定插入排序：按时间戳（簇时间戳加块内时间戳）升序，相同的时间戳保持文件序
   （解码序）。多簇文件按这个键排出的次序与文件里的块次序相同。 */
static inline void
WebmOrderByTime (VDV_WEBM *W)
{
  uint32_t I;

  for (I = 1u; I < W->FrameCount; I++) {
    const uint8_t *Fd = W->Frame[I];
    uint32_t Fb = W->FrameBytes[I];
    int32_t T = W->Timecode[I];
    uint32_t J = I;

    while ((J > 0u) && (W->Timecode[J - 1u] > T)) {
      W->Frame[J]       = W->Frame[J - 1u];
      W->FrameBytes[J]  = W->FrameBytes[J - 1u];
      W->Timecode[J]    = W->Timecode[J - 1u];
      J--;
    }
    W->Frame[J]      = Fd;
    W->FrameBytes[J] = Fb;
    W->Timecode[J]   = T;
  }
}

/* 深度优先走元素树；只认识上表列出的元素，其余跳过。 */
static inline void
WebmWalk (VDV_WEBM_CTX *C, size_t Pos, size_t End, unsigned Depth)
{
  while ((Pos < End) && (C->Failed == 0)) {
    uint32_t Id = 0u;
    size_t IdBytes = 0u;
    uint64_t Size = 0u;
    int Unknown = 0;
    size_t SzBytes = 0u;
    size_t Payload;
    size_t PayloadEnd;

    if ((WebmReadId (C->W->Data, C->W->Bytes, Pos, &Id, &IdBytes) == 0) ||
        (WebmReadSize (C->W->Data, C->W->Bytes, Pos + IdBytes, &Size, &Unknown, &SzBytes) == 0)) {
      WebmFail (C, "element id/size");
      return;
    }
    Pos += IdBytes + SzBytes;
    if (Pos > End) {
      WebmFail (C, "element payload outside its parent");
      return;
    }
    Payload    = Pos;
    PayloadEnd = Unknown ? End : (Pos + (size_t)Size);
    if (PayloadEnd > End) {
      WebmFail (C, "element payload past end of file");
      return;
    }
    if (Id == 0xA3u) {            /* SimpleBlock */
      WebmBlock (C, Payload, PayloadEnd);
    } else if (Id == 0xA1u) {     /* Block（BlockGroup 里） */
      WebmBlock (C, Payload, PayloadEnd);
    } else if (Id == 0xA0u) {     /* BlockGroup：递归找里面的 Block */
      if (Depth < 8u) {
        WebmWalk (C, Payload, PayloadEnd, Depth + 1u);
      }
    } else if (Id == 0x1F43B675u) {   /* Cluster：簇时间戳只对这一簇的块有效，进出时清零与恢复 */
      if (Depth < 8u) {
        uint64_t SavedTimecode   = C->ClusterTimecode;
        uint32_t SavedBlocks     = C->ClusterBlocks;
        size_t   SavedFirstBlock = C->ClusterFirstBlock;
        int      SavedInCluster  = C->InCluster;

        C->ClusterTimecode   = 0u;
        C->ClusterBlocks     = 0u;
        C->ClusterFirstBlock = 0u;
        C->InCluster         = 1;
        WebmWalk (C, Payload, PayloadEnd, Depth + 1u);
        C->InCluster         = SavedInCluster;
        C->ClusterTimecode   = SavedTimecode;
        C->ClusterBlocks     = SavedBlocks;
        C->ClusterFirstBlock = SavedFirstBlock;
      }
    } else if (Id == 0xE7u) {            /* Timecode：所在簇的簇时间戳，1～8 字节的无符号整数 */
      if (C->InCluster != 0) {
        uint64_t V = 0u;

        if (WebmReadUint64 (C->W->Data, C->W->Bytes, Payload, PayloadEnd - Payload, &V) == 0) {
          WebmFail (C, "cluster timecode size");
        } else if (C->ClusterBlocks != 0u) {
          /* Matroska 不要求 Timecode 在块之前；块已经拆出来之后再遇到它，块的次序没法补，
             按失败处理，不猜。 */
          char Why[96];

          snprintf (Why, sizeof (Why), "cluster timecode after a block at offset %lu",
                    (unsigned long)C->ClusterFirstBlock);
          WebmFail (C, Why);
        } else {
          C->ClusterTimecode = V;
        }
      }
    } else if ((Id == 0x18538067u) ||   /* Segment */
               (Id == 0x1654AE6Bu)) {   /* Tracks */
      if (Depth < 8u) {
        WebmWalk (C, Payload, PayloadEnd, Depth + 1u);
      }
    } else if ((Id == 0xD7u) ||          /* TrackNumber */
               (Id == 0x83u) ||          /* TrackType */
               (Id == 0x86u)) {          /* CodecID */
      if ((C->CurrentTrackEntry >= 0) && (PayloadEnd > Payload)) {
        if (Id == 0xD7u) {
          uint64_t Raw;
          size_t Len;
          if ((WebmVint (C->W->Data, C->W->Bytes, Payload, &Raw, &Len) != 0) && (Len <= 4u)) {
            C->TrackNumber[C->CurrentTrackEntry] = (uint32_t)(Raw & ((1ULL << (7u * Len)) - 1ULL));
          }
        } else if (Id == 0x83u) {
          uint32_t V = 0u;
          if (WebmReadUint (C->W->Data, C->W->Bytes, Payload, PayloadEnd - Payload, &V) != 0) {
            C->TrackType[C->CurrentTrackEntry] = V;
          }
        } else {
          /* CodecID：ASCII 串，V_VP9 是视频轨道。 */
          size_t N = PayloadEnd - Payload;
          if ((N == 5u) && (memcmp (C->W->Data + Payload, "V_VP9", 5u) == 0)) {
            C->TrackVp9[C->CurrentTrackEntry] = 1;
          }
        }
      }
    } else if (Id == 0xAEu) {     /* TrackEntry */
      if ((Depth < 8u) && (C->TrackCount < 8u)) {
        int Saved = C->CurrentTrackEntry;
        C->CurrentTrackEntry = (int)C->TrackCount;
        C->TrackNumber[C->TrackCount] = 0u;
        C->TrackType[C->TrackCount]   = 0u;
        C->TrackVp9[C->TrackCount]    = 0;
        C->TrackCount++;
        WebmWalk (C, Payload, PayloadEnd, Depth + 1u);
        if ((C->Failed == 0) && (C->TrackNumber[C->CurrentTrackEntry] == 0u)) {
          /* 没写 TrackNumber 时按轨道顺序编号（Matroska 缺省：1 起）。 */
          C->TrackNumber[C->CurrentTrackEntry] = (uint32_t)(C->CurrentTrackEntry + 1);
        }
        C->CurrentTrackEntry = Saved;
      }
    }
    /* 其余元素（EBML 头、SeekHead、Info、Void、Cues、Tags 与 TrackEntry 之外的叶子）跳过。 */
    if (Unknown) {
      return;   /* 未知长度只允许一路走到父元素末尾 */
    }
    Pos = PayloadEnd;
  }
}

/* 拆 W->Data 里的整个文件：走完元素树之后选轨道、筛帧、按时间序排好，结果留在 W 里。
   回 1 表示拆包成功（FrameCount 可能为 0，由调用方判），回 0 表示已经写出一行失败原因。
   W->Data 与 W->Bytes 由调用方填；块表与帧表由本函数分配，失败时本函数自己释放，
   成功时由调用方以 VdwWebmFree 释放。同一结构上再拆一次之前，本函数先释放上一遍的表。 */
static inline int
VdwWebmParse (VDV_WEBM *W, const char *Prefix)
{
  VDV_WEBM_CTX Ctx;
  uint32_t     Chosen = 0u;
  uint32_t     I;
  int          Found = 0;

  VdwWebmFree (W);
  memset (&Ctx, 0, sizeof (Ctx));
  Ctx.W                 = W;
  Ctx.Prefix            = Prefix;
  Ctx.CurrentTrackEntry = -1;
  WebmWalk (&Ctx, 0u, W->Bytes, 0u);
  if (Ctx.Failed != 0) {
    VdwWebmFree (W);
    W->Track = 0u;
    return 0;
  }
  /* 选轨道：CodecID V_VP9 优先，其次 TrackType 1（视频），再没有时第一个轨道；没有
     Tracks 元素时 Track 留 0，WebmPickTrack 全收。 */
  W->Track = 0u;
  if (Ctx.TrackCount > 0u) {
    for (I = 0u; (I < Ctx.TrackCount) && (Found == 0); I++) {
      if (Ctx.TrackVp9[I] != 0) {
        Chosen = I;
        Found  = 1;
      }
    }
    for (I = 0u; (I < Ctx.TrackCount) && (Found == 0); I++) {
      if (Ctx.TrackType[I] == 1u) {
        Chosen = I;
        Found  = 1;
      }
    }
    W->Track = Ctx.TrackNumber[Chosen];
  }
  WebmPickTrack (&Ctx);
  if (Ctx.Failed != 0) {
    VdwWebmFree (W);
    W->Track = 0u;
    return 0;
  }
  WebmOrderByTime (W);
  return 1;
}

#endif /* VDECPROBE_WEBM_H */

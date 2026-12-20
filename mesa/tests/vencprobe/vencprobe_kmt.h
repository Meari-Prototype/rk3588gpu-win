/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_kmt.h：编码探针的 D3DKMT 层。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VENC
 *
 * 本文件把"到编码节点提交一张写表"所需的系统接口串起来：按 LUID 选回答 QKGR 标识块的适配器 → 按节点元数据找友好名为
 * VEPU580 且 EngineType 为 DXGK_ENGINE_TYPE_VIDEO_ENCODE 的单元 3 编码节点 → 建设备与编码上下文（Unit = 3）→ 建分页
 * 队列与命令缓冲 → 建一块分配（映射到 4 GiB 以下、驻留、等分页栅栏、用 0xE02 核实第一页与护栏页）→ 提交
 * RKG_VID_SUB_ENC_PRIV（写表加本程序给的用户序号）→ 在同一视频上下文上信号监视栅栏并等 CPU 读到。三个 Escape 按
 * vdecprobe 的读法写：0x801 GET_LOG 读驱动日志、0xE08 VIDEO_STATE 读作业计数、0xE0A VIDEO_ENC_RESULT 按用户序号取一项
 * 编码作业的结果（必须带 hContext）。
 *
 * 本文件的设备部分不是纯逻辑：它调用 vencprobe.c 里先定义的 Info、Test、Skip 与 VpCrc32，因此只能由 vencprobe.c 在
 * 那些定义之后包含。参数解析、测试组与判据都不在这里。开头"不依赖设备的部分"一节只处理普通数据（引擎类型名、节点清
 * 单格式化与单元 3 编码节点的按名查找、映射返回值的判定、日志的累积、内核拒绝行的原文）：电脑单测在包含本文件之前定义
 * VPK_LOGIC_ONLY，只取这一节。
 *
 * 为什么自写而不包含 vdecprobe_dec.h：那一份调用 vdecprobe.c 的全局函数，不能单独包含；而且编码节点用另一份提交
 * 私有数据（16408 字节：2048 条的写表加 8 字节的用户序号）。分配的步骤与 vdecprobe_dec.h 的 VpdBlockCreate 相同（建分配 → 映射 → 等分页栅栏 →
 * 驻留并等它的分页栅栏 → 0xE02 核第一页与护栏页 → Lock2 → 填护栏页），理由也一样：只映射不驻留时 VidMm 不写页表项，
 * 视频单元一访问就是页错误。
 *
 * 地址：MinimumAddress 取本进程预留区的末端（没有预留区时取 VPK_LOW_ADDRESS），MaximumAddress 取 VPK_TOP_ADDRESS
 * （0xFFE00000，最上面 2 MiB 留给 SRAM 行缓冲），全部在建编码上下文之后映射。
 *
 * 本文件以 /W4 /WX 编译，函数写成 static inline 以免未用到时报未使用函数。
 */

#ifndef VENCPROBE_KMT_H
#define VENCPROBE_KMT_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rk3588gpu_wddm.h"       /* Escape 信封、QAI 标识块、节点名常量、视频上下文与提交私有数据、结果结构 */

/* ---- 不依赖设备的部分 -------------------------------------------------------------------------------------------- */

/* 节点元数据的查询上限、友好名缓冲长度与未找到节点时的占位序号。 */
#define VPK_NODE_MAX      32u
#define VPK_NODE_NAME_MAX 128u
#define VPK_NODE_NONE     0xFFFFFFFFu

/* DXGK_ENGINE_TYPE 的数值（d3dkmdt.h 定义为从 0 起的连续枚举；设备部分以 _Static_assert 与 SDK 头逐项锁住，
   使不依赖设备的一节无需包含 d3dkmdt.h）。 */
#define VPK_ENGINE_TYPE_OTHER            0u
#define VPK_ENGINE_TYPE_3D               1u
#define VPK_ENGINE_TYPE_VIDEO_DECODE     2u
#define VPK_ENGINE_TYPE_VIDEO_ENCODE     3u
#define VPK_ENGINE_TYPE_VIDEO_PROCESSING 4u
#define VPK_ENGINE_TYPE_SCENE_ASSEMBLY   5u
#define VPK_ENGINE_TYPE_COPY             6u
#define VPK_ENGINE_TYPE_OVERLAY          7u
#define VPK_ENGINE_TYPE_CRYPTO           8u
#define VPK_ENGINE_TYPE_VIDEO_CODEC      9u

/* 一个节点的元数据快照：Ordinal 是 KMTQAITYPE_NODEMETADATA 的节点序，EngineType 是 DXGK_ENGINE_TYPE 的数值，
   Name 是转成 UTF-8 的 FriendlyName。纯函数按这组快照查找节点并生成原因串，单测无需调用 D3DKMT。 */
typedef struct {
  uint32_t Ordinal;
  uint32_t EngineType;
  char     Name[VPK_NODE_NAME_MAX];
} VPK_NODE_INFO;

/* 引擎类型的名字（INFO 行与 SKIP 的原因行共用）。 */
static inline const char *
VpkEngineName (uint32_t Type)
{
  switch (Type) {
  case VPK_ENGINE_TYPE_OTHER:            return "OTHER";
  case VPK_ENGINE_TYPE_3D:               return "3D";
  case VPK_ENGINE_TYPE_VIDEO_DECODE:     return "VIDEO_DECODE";
  case VPK_ENGINE_TYPE_VIDEO_ENCODE:     return "VIDEO_ENCODE";
  case VPK_ENGINE_TYPE_VIDEO_PROCESSING: return "VIDEO_PROCESSING";
  case VPK_ENGINE_TYPE_SCENE_ASSEMBLY:   return "SCENE_ASSEMBLY";
  case VPK_ENGINE_TYPE_COPY:             return "COPY";
  case VPK_ENGINE_TYPE_OVERLAY:          return "OVERLAY";
  case VPK_ENGINE_TYPE_CRYPTO:           return "CRYPTO";
  case VPK_ENGINE_TYPE_VIDEO_CODEC:      return "VIDEO_CODEC";
  default:                               return "?";
  }
}

/* 把单个节点格式化为 "node <序> <引擎类型> \"<名字>\"" 追加到 Buf 末尾（非首项前加 ", "）。超出剩余容量时截断在
   Cap - 1 字节并以 NUL 结尾，*Pos 不会越过 Cap - 1。 */
static inline void
VpkNodeListAppend (char *Buf, size_t Cap, size_t *Pos, uint32_t Ordinal, uint32_t EngineType, const char *Name)
{
  int N;

  if ((Buf == NULL) || (Pos == NULL) || (Cap == 0u) || (*Pos + 1u >= Cap)) {
    return;
  }
  N = snprintf (Buf + *Pos, Cap - *Pos, "%snode %u %s \"%s\"", (*Pos == 0u) ? "" : ", ",
                (unsigned)Ordinal, VpkEngineName (EngineType), (Name != NULL) ? Name : "");
  if (N <= 0) {
    return;
  }
  if ((size_t)N >= Cap - *Pos) {
    *Pos = Cap - 1u;
  } else {
    *Pos += (size_t)N;
  }
}

/* 把 Count 个节点依次格式化进 Buf（形如 "node 0 3D \"Mali-G610 CSF\", node 1 VIDEO_DECODE \"VDPU381\""）；
   Count 为 0 时写空串。返回 Buf。单元 3 与单元 6 找不到节点时的原因串共用这一格式。 */
static inline const char *
VpkNodeListFormat (const VPK_NODE_INFO *Nodes, uint32_t Count, char *Buf, size_t Cap)
{
  size_t   Pos = 0u;
  uint32_t I;

  if ((Buf == NULL) || (Cap == 0u)) {
    return "";
  }
  Buf[0] = '\0';
  if (Nodes == NULL) {
    return Buf;
  }
  for (I = 0u; I < Count; I++) {
    VpkNodeListAppend (Buf, Cap, &Pos, Nodes[I].Ordinal, Nodes[I].EngineType, Nodes[I].Name);
  }
  return Buf;
}

/* 在节点元数据表里找单元 3 的编码节点：友好名等于共享头的 RKG_VID_NODE_NAME_STR_VEPU580，且引擎类型为
   VIDEO_ENCODE。仅开启 JPEG 编码时，四个 VEPU121 核同样上报 VIDEO_ENCODE，必须按节点名区分，避免在 VEPU121
   节点上创建单元 3 的上下文。
   找到时 *NodeOut 写该节点的 Ordinal（Why 置空）并返回 1；未找到时 *NodeOut 写 VPK_NODE_NONE 并返回 0，
   Why 写出节点总数、各节点的序号/引擎类型/名字，以及没有同名节点或同名节点引擎类型不符的原因。 */
static inline int
VpkUnit3NodePick (const VPK_NODE_INFO *Nodes, uint32_t Count, uint32_t *NodeOut, char *Why, size_t Cap)
{
  char     List[560];
  uint32_t BadOrd  = VPK_NODE_NONE;
  uint32_t BadType = 0u;
  uint32_t I;

  if (NodeOut != NULL) {
    *NodeOut = VPK_NODE_NONE;
  }
  if ((Why != NULL) && (Cap != 0u)) {
    Why[0] = '\0';
  }
  if ((Nodes == NULL) || (Count == 0u)) {
    if ((Why != NULL) && (Cap != 0u)) {
      snprintf (Why, Cap, "no node answered KMTQAITYPE_NODEMETADATA (the driver reports no engine node)");
    }
    return 0;
  }
  for (I = 0u; I < Count; I++) {
    if (strcmp (Nodes[I].Name, RKG_VID_NODE_NAME_STR_VEPU580) != 0) {
      continue;
    }
    if (Nodes[I].EngineType == VPK_ENGINE_TYPE_VIDEO_ENCODE) {
      if (NodeOut != NULL) {
        *NodeOut = Nodes[I].Ordinal;
      }
      return 1;
    }
    if (BadOrd == VPK_NODE_NONE) {
      BadOrd  = Nodes[I].Ordinal;
      BadType = Nodes[I].EngineType;
    }
  }
  if ((Why != NULL) && (Cap != 0u)) {
    VpkNodeListFormat (Nodes, Count, List, sizeof (List));
    if (BadOrd != VPK_NODE_NONE) {
      snprintf (Why, Cap, "%u node(s): %s; node %u is named %s but reports engine type %u (%s), want %u (%s)",
                (unsigned)Count, List, (unsigned)BadOrd, RKG_VID_NODE_NAME_STR_VEPU580,
                (unsigned)BadType, VpkEngineName (BadType),
                (unsigned)VPK_ENGINE_TYPE_VIDEO_ENCODE, VpkEngineName (VPK_ENGINE_TYPE_VIDEO_ENCODE));
    } else {
      snprintf (Why, Cap, "%u node(s): %s; no node is named %s (the H.264/HEVC encoder is not registered, or "
                "VideoEnc is off)", (unsigned)Count, List, RKG_VID_NODE_NAME_STR_VEPU580);
    }
  }
  return 0;
}

/* STATUS_PENDING 的值。映射与驻留返回它表示调用已受理、页表的修改排进了分页队列，要等返回的分页栅栏值到达。 */
#define VPK_NT_PENDING_VALUE 0x00000103u

/* 单元 3 格式号拒绝行的原文片段（内核作业校验单元 3 的单元描述，H.264 与 HEVC 两种编码格式号都受理）。
   -reject 的 reject_format 按它在日志里找行。 */
#define VPK_WANT_REJECT_FORMAT "!= 0x100 / 0x101 (H.264/HEVC encoder)"

/* D3DKMTMapGpuVirtualAddress 的结果。 */
typedef enum {
  VPK_MAP_FAILED = 0,   /* 返回其它值，或没有给出地址 */
  VPK_MAP_DONE   = 1,   /* 返回 0 且给出地址 */
  VPK_MAP_QUEUED = 2    /* 返回 STATUS_PENDING 且给出地址：成功，等分页栅栏到达之后才能访问 */
} VPK_MAP_STATE;

/* 按返回值与地址判映射的结果。STATUS_PENDING 与 0 一样是成功：用户态回调 pfnMapGpuVirtualAddressCb 的文档写
   E_PENDING "The call was successful, but the operation is not finished. The caller must wait for the returned
   fence value before accessing the allocation."，D3DKMTMapGpuVirtualAddress 是同一操作的内核态入口。 */
static inline VPK_MAP_STATE
VpkMapState (uint32_t Nt, uint64_t Va)
{
  if (Va == 0u) {
    return VPK_MAP_FAILED;
  }
  if (Nt == 0u) {
    return VPK_MAP_DONE;
  }
  if (Nt == VPK_NT_PENDING_VALUE) {
    return VPK_MAP_QUEUED;
  }
  return VPK_MAP_FAILED;
}

/* 映射结果的一行文本（不带 "INFO  "）：排队时写返回码、地址与分页栅栏值；失败时写返回码、页数、地址范围与地址；
   成功时写地址与分页栅栏值。Min 与 Max 为 0 表示由系统选地址。返回 Buf。 */
static inline const char *
VpkMapLine (char *Buf, size_t Cap, const char *What, uint32_t Nt, uint32_t Pages, uint64_t Min, uint64_t Max,
            uint64_t Va, uint64_t Fence)
{
  switch (VpkMapState (Nt, Va)) {
  case VPK_MAP_QUEUED:
    snprintf (Buf, Cap, "kmt: %s: the mapping is queued: nt=0x%08X va=0x%llX paging_fence=%llu", What, (unsigned)Nt,
              (unsigned long long)Va, (unsigned long long)Fence);
    break;
  case VPK_MAP_DONE:
    snprintf (Buf, Cap, "kmt: %s: mapped: va=0x%llX paging_fence=%llu", What, (unsigned long long)Va,
              (unsigned long long)Fence);
    break;
  default:
    snprintf (Buf, Cap, "kmt: %s: D3DKMTMapGpuVirtualAddress(%u pages, min=0x%llX max=0x%llX) failed: nt=0x%08X va=0x%llX",
              What, (unsigned)Pages, (unsigned long long)Min, (unsigned long long)Max, (unsigned)Nt,
              (unsigned long long)Va);
    break;
  }
  return Buf;
}

/* 把一段新读到的日志接在 Buf 末尾。Buf 的容量是 Cap 字节（含结尾的 NUL），*Len 是已有的字节数，*From 是本步的
   日志在 Buf 里的起点。放不下时从最早的行起丢掉前几步的日志，只丢放下新文本所需的最少字节，并延到下一个行首
   （不留半行），至多丢到本步的起点；其余部分挪到开头。仍放不下时只接能放下的部分。返回接上的字节数；*Dropped
   是这一次丢掉的前几步的字节数。本步能留下的日志因此只受 Buf 的容量限制，与一次 GET_LOG 读出的块大小无关；
   前几步较晚的行（内核每个进程只写第一次的原因行可能在其中）尽量留下。 */
static inline size_t
VpkLogAppend (char *Buf, size_t Cap, size_t *Len, size_t *From, const char *Text, size_t TextLen, size_t *Dropped)
{
  size_t Room;
  size_t Cut;

  *Dropped = 0u;
  if ((Cap == 0u) || (*Len + 1u > Cap) || (*From > *Len)) {
    return 0u;
  }
  Room = Cap - 1u - *Len;
  if ((TextLen > Room) && (*From != 0u)) {
    Cut = TextLen - Room;
    if (Cut >= *From) {
      Cut = *From;
    } else {
      while ((Cut < *From) && (Buf[Cut - 1u] != '\n')) {
        Cut++;
      }
    }
    memmove (Buf, Buf + Cut, *Len - Cut);
    *Dropped = Cut;
    *Len -= Cut;
    *From -= Cut;
    Room = Cap - 1u - *Len;
  }
  if (TextLen > Room) {
    TextLen = Room;
  }
  memcpy (Buf + *Len, Text, TextLen);
  *Len += TextLen;
  Buf[*Len] = '\0';
  return TextLen;
}

/* 期望行在本步与汇总里都没有找到时，失败原因的补充：汇总丢弃过早先的日志（共 Dropped 字节）时说明原因可能是
   容量（内核每个进程只写第一次的原因行可能在丢掉的部分里），没有丢弃时为空串。返回 Buf。 */
static inline const char *
VpkDroppedNote (char *Buf, size_t Cap, size_t Dropped, size_t BufBytes)
{
  if (Dropped == 0u) {
    Buf[0] = '\0';
  } else {
    snprintf (Buf, Cap, "; %llu byte(s) of earlier log were dropped from the probe's %llu-byte log buffer, the line "
              "may have been among them", (unsigned long long)Dropped, (unsigned long long)BufBytes);
  }
  return Buf;
}

/* Text 前 Len 字节里最后一个非空行的行首（跳过末尾的换行）；全空时返回 Text。 */
static inline const char *
VpkLastLine (const char *Text, size_t Len)
{
  size_t End = Len;
  size_t Begin;

  while ((End > 0u) && ((Text[End - 1u] == '\n') || (Text[End - 1u] == '\r'))) {
    End--;
  }
  Begin = End;
  while ((Begin > 0u) && (Text[Begin - 1u] != '\n')) {
    Begin--;
  }
  return Text + Begin;
}

/* 本步的日志窗口：一步之内读到的全部日志，超过容量时只留末尾一段。整次运行的日志量可以超过日志环的 2 MiB
   （D 级的分页栅栏、页表项与 pt_walk 行占大半），而这一步要判的行在提交之后才写出、位于本步的末尾，因此窗口留
   末尾、从开头的整行起丢。Wrapped 记日志环在本步之内把读位置覆盖掉的字节数：不为 0 时本步的日志缺了开头，
   页错误行与复位行可能就在那一段里，判定记 SKIP 而不是 FAIL。 */
#define VPK_WIN_MAX 0x200000u   /* 与日志环同样 2 MiB：一步之内写出的日志通常小于它，超出时只留末尾 */

typedef struct {
  char   Text[VPK_WIN_MAX];   /* 本步的日志（末尾一段），以 NUL 结尾 */
  size_t Len;                 /* 其中仍留着的字节数 */
  size_t Lost;                /* 超过容量时丢掉的本步开头字节数 */
  UINT64 Wrapped;             /* 日志环在本步之内覆盖掉的字节数 */
  int    LostSaid;            /* 1 = 本步丢弃开头的那一行已经写过 */
} VPK_WIN;

/* 清空本步的窗口：下一次追加从空缓冲开始。 */
static inline void
VpkWinClear (VPK_WIN *W)
{
  W->Len = 0u;
  W->Lost = 0u;
  W->Wrapped = 0u;
  W->LostSaid = 0;
  W->Text[0] = '\0';
}

/* 把新读到的日志接在本步窗口的末尾。放不下时从开头的整行起丢，只留末尾的容量：期望的行在这一步的末尾写出。
   丢掉的开头字节数累计进 *W 的 Lost，返回这一次丢掉的字节数（0 = 没有丢）。丢掉开头之后窗口里不再是本步的第一
   行，判定的范围就是仍留着的那一段；这一段的起点若落在半行上（新文本自己就超过容量），同样从下一个行首起。 */
static inline size_t
VpkWinAppend (VPK_WIN *W, const char *Text, size_t TextLen)
{
  size_t Room;
  size_t Cut;
  size_t Lost = 0u;

  if (TextLen == 0u) {
    return 0u;
  }
  Room = sizeof (W->Text) - 1u - W->Len;
  if (TextLen > Room) {
    Cut = TextLen - Room;
    if (Cut >= W->Len) {
      Cut = W->Len;
    } else {
      while ((Cut < W->Len) && (W->Text[Cut - 1u] != '\n')) {
        Cut++;
      }
    }
    memmove (W->Text, W->Text + Cut, W->Len - Cut);
    Lost += Cut;
    W->Len -= Cut;
    Room = sizeof (W->Text) - 1u - W->Len;
  }
  if (TextLen > Room) {
    Cut = TextLen - Room;
    while ((Cut < TextLen) && (Text[Cut - 1u] != '\n')) {
      Cut++;
    }
    Lost += Cut;
    Text += Cut;
    TextLen -= Cut;
  }
  memcpy (W->Text + W->Len, Text, TextLen);
  W->Len += TextLen;
  W->Text[W->Len] = '\0';
  W->Lost += Lost;
  return Lost;
}

/* 本步超过容量时写明丢弃量的 INFO 行的正文（不带 "INFO  "）。没有丢弃时为空串。返回 Buf。 */
static inline const char *
VpkWinLostNote (const VPK_WIN *W, char *Buf, size_t Cap)
{
  if (W->Lost == 0u) {
    Buf[0] = '\0';
  } else {
    snprintf (Buf, Cap, "kmt: this step read more than %u bytes of log; the first %llu byte(s) of this step were "
              "dropped to keep the end", (unsigned)sizeof (W->Text), (unsigned long long)W->Lost);
  }
  return Buf;
}

/* 在本步的窗口里找一行：Head 与 Tail 在同一行，PidTag 非 NULL 时这一行还要带它（本进程的 pid 片段）。 */
static inline const char *
VpkWinFind (const VPK_WIN *W, const char *Head, const char *Tail, const char *PidTag)
{
  return VpcLineFind (W->Text, Head, Tail, PidTag, 0);
}

/* 本步的窗口里这样的行的条数。 */
static inline uint32_t
VpkWinCount (const VPK_WIN *W, const char *Head, const char *Tail, const char *PidTag)
{
  const char *P = W->Text;
  uint32_t    Count = 0u;

  for (;;) {
    const char *Hit = VpcLineFind (P, Head, Tail, PidTag, 0);
    const char *End;

    if (Hit == NULL) {
      break;
    }
    Count++;
    End = strchr (Hit, '\n');
    if (End == NULL) {
      break;
    }
    P = End + 1;
  }
  return Count;
}

/* 本步的日志环被覆盖时，故障组两项的 FAIL 改记 SKIP（在 vencprobe_core.h 的 VpcMcFaultVerdict 之后调用）：页错误
   行与复位行可能在被覆盖的那一段里，记 FAIL 会把探针读不到日志写成驱动的故障。已经通过的一项保留（行找到了），
   已经记 SKIP 的一项也保留（复位比一帧还短，与覆盖无关）。Core 是坏帧所在的编码核（0 或 1）。 */
static inline void
VpkMcFaultWrapped (VPC_MCF_VERDICT *V, uint32_t Core)
{
  char Why[VPC_MC_WHY_BYTES];

  if (V->Result[VPC_MCF_ITEM_BAD] == VPC_MCF_FAIL) {
    snprintf (Why, sizeof (Why), "core %u bad frame: the driver log wrapped during this step; the page fault line and "
              "the reset line of core %u may be in the overwritten part", Core, Core);
    VpcMcFaultItem (V, VPC_MCF_ITEM_BAD, VPC_MCF_SKIP, Why);
  }
  if (V->Result[VPC_MCF_ITEM_OVERLAP] == VPC_MCF_FAIL) {
    snprintf (Why, sizeof (Why), "the driver log wrapped during this step; the reset lines of core %u may be in the "
              "overwritten part", Core);
    VpcMcFaultItem (V, VPC_MCF_ITEM_OVERLAP, VPC_MCF_SKIP, Why);
  }
}

#ifndef VPK_LOGIC_ONLY

/* ---- 设备部分 ---------------------------------------------------------------------------------------------------- */

#include <windows.h>              /* LUID、Sleep、WideCharToMultiByte、CreateEventA */
#include <winternl.h>             /* NTSTATUS（d3dkmthk.h 用它但自己不定义） */
#include <d3dkmthk.h>             /* D3DKMT*（gdi32 导出） */
#include <d3dkmdt.h>              /* DXGK_ENGINE_TYPE / D3DKMT_NODEMETADATA */

_Static_assert (VPK_ENGINE_TYPE_OTHER == (uint32_t)DXGK_ENGINE_TYPE_OTHER, "engine type OTHER is 0");
_Static_assert (VPK_ENGINE_TYPE_3D == (uint32_t)DXGK_ENGINE_TYPE_3D, "engine type 3D is 1");
_Static_assert (VPK_ENGINE_TYPE_VIDEO_DECODE == (uint32_t)DXGK_ENGINE_TYPE_VIDEO_DECODE, "engine type VIDEO_DECODE is 2");
_Static_assert (VPK_ENGINE_TYPE_VIDEO_ENCODE == (uint32_t)DXGK_ENGINE_TYPE_VIDEO_ENCODE, "engine type VIDEO_ENCODE is 3");
_Static_assert (VPK_ENGINE_TYPE_VIDEO_PROCESSING == (uint32_t)DXGK_ENGINE_TYPE_VIDEO_PROCESSING, "engine type VIDEO_PROCESSING is 4");
_Static_assert (VPK_ENGINE_TYPE_SCENE_ASSEMBLY == (uint32_t)DXGK_ENGINE_TYPE_SCENE_ASSEMBLY, "engine type SCENE_ASSEMBLY is 5");
_Static_assert (VPK_ENGINE_TYPE_COPY == (uint32_t)DXGK_ENGINE_TYPE_COPY, "engine type COPY is 6");
_Static_assert (VPK_ENGINE_TYPE_OVERLAY == (uint32_t)DXGK_ENGINE_TYPE_OVERLAY, "engine type OVERLAY is 7");
_Static_assert (VPK_ENGINE_TYPE_CRYPTO == (uint32_t)DXGK_ENGINE_TYPE_CRYPTO, "engine type CRYPTO is 8");
_Static_assert (VPK_ENGINE_TYPE_VIDEO_CODEC == (uint32_t)DXGK_ENGINE_TYPE_VIDEO_CODEC, "engine type VIDEO_CODEC is 9");

#define VPK_TOP_ADDRESS   0xFFE00000ull   /* 地址寄存器的上限：最上面 2 MiB 留给 SRAM 行缓冲 */
#define VPK_LOW_ADDRESS   0x100000ull     /* 没有预留区时映射的下界 */
#define VPK_PAGE_BYTES    4096u           /* 映射按 4 KiB 页计，护栏占一页 */
#define VPK_GUARD_BYTE    0xA5u           /* 护栏页的填充值；作业写越界时这一页会变，VpkGuardIntact 核对 */
#define VPK_PAGING_MS     5000u           /* 等映射与驻留的上限 */
#define VPK_POLL_MS       10u             /* 读日志与计数之间歇多久 */
#define VPK_LOG_CHUNK     0x10000u        /* 每次 GET_LOG 读出的文本上限（与 vdecprobe 同量级） */
#define VPK_RUN_MAX       0x200000u       /* 本轮读到的全部新增日志：与日志环同样 2 MiB，覆盖一整轮 */
#define VPK_CMD_BYTES     (64u * 1024u)   /* 命令缓冲的大小，与上下文的 DmaBufferSize 相同 */
#define VPK_LABEL_BLOCK   0x56450001ull   /* 分配私有数据的标签低 32 位（'VE'），只作诊断 */

/* 用户态头文件不带 ntstatus.h；这里按值定义本文件与测试组用到的三个码（与 vdecprobe 对 0xC01E0200 的做法相同）。 */
#define VPK_NT_PENDING           ((NTSTATUS)VPK_NT_PENDING_VALUE)   /* STATUS_PENDING */
#define VPK_NT_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)   /* STATUS_INVALID_PARAMETER */
#define VPK_NT_NOT_FOUND         ((NTSTATUS)0xC0000225L)   /* STATUS_NOT_FOUND */

/* 一块分配。Gpu 是映射到的 GPU 虚拟地址，Cpu 是锁住期间的 CPU 映射；Bytes 是数据区字节数，
   GuardOffset 是数据区按页向上对齐后的偏移，护栏页在它之后。 */
typedef struct {
  D3DKMT_HANDLE hAlloc;
  UINT64        Gpu;
  void         *Cpu;
  uint64_t      Bytes;
  uint64_t      GuardOffset;
} VPK_BLOCK;

/* 本程序用到的全部设备侧状态。PidTag 是本进程在日志里的片段（"pid 0000000000001F48"）：判定只认带它的行，
   别的进程写下的拒绝行不会使本进程的用例通过。 */
typedef struct {
  LUID             Luid;
  D3DKMT_HANDLE    hAdapter;
  D3DKMT_HANDLE    hDevice;
  D3DKMT_HANDLE    hContext;        /* 编码上下文（节点 A->Node，Unit = 3） */
  D3DKMT_HANDLE    hPagingQueue;
  D3DKMT_HANDLE    hPagingSync;     /* 该分页队列的 monitored fence，等映射与驻留完成 */
  D3DKMT_HANDLE    hCmdAlloc;       /* 命令缓冲：一块 64 KiB 的分配 */
  D3DKMT_HANDLE    hFence;          /* 视频上下文上的监视栅栏，每次提交信号到下一个值 */
  UINT64           CmdVa;           /* 命令缓冲的 GPU 虚拟地址，填进 D3DKMT_SUBMITCOMMAND.Commands */
  void            *CmdCpu;          /* 它的 CPU 映射（视频单元不读它，清零只为让内容确定） */
  volatile UINT64 *PagingCpu;       /* 分页队列的栅栏值 */
  volatile UINT64 *FenceCpu;        /* 视频上下文的栅栏值 */
  UINT64           FenceValue;      /* 下一次提交信号到的值 */
  uint64_t         Seq;             /* 上一次提交的用户序号（从 1 起逐次加 1；0 留给"不取结果"） */
  UINT             Node;            /* 编码节点的节点序（KMTQAITYPE_NODEMETADATA） */
  UINT             NodeCount;       /* 查到的节点个数 */
  char             NodeName[128];   /* 编码节点的友好名（UTF-8） */
  UINT64           ResvStart;       /* 本进程的内核预留区（0xE02 读出） */
  UINT64           ResvSize;
  UINT64           LogPos;          /* 下一次 GET_LOG 的 From */
  char             PidTag[32];
  char             Run[VPK_RUN_MAX];  /* 本轮新增的日志；满了时先丢掉本步之前的部分（VpkLogAppend） */
  size_t           RunLen;
  size_t           RunDropped;      /* Run 满了时丢掉的前几步日志的累计字节数 */
  const char      *Step;           /* 上一步之内新增的日志：指向 Run + StepFrom，以 NUL 结尾；还没有提交过时为 NULL */
  size_t           StepFrom;        /* 上一步的日志在 Run 里的起点（提交前记下） */
  size_t           StepLen;
  unsigned         StepReads;       /* 上一步读到文本的 GET_LOG 次数（每次至多 VPK_LOG_CHUNK 字节） */
  NTSTATUS         StepNt;          /* 上一步提交的返回 */
  VPK_WIN          Win;             /* 本步的日志窗口：由 VpkWinBegin 清空，之后的读取追加进来（VpkWinRead） */
  DWORD            TimeoutMs;       /* 等日志、栅栏与计数轮询的上限 */
} VPK_APP;

/* 一次提交的读数。计数在提交前后各读一次（0xE08 VIDEO_STATE），判据用它分辨"到了驱动、被校验拒绝"与"没到驱动"。 */
typedef struct {
  NTSTATUS SubmitNt;
  uint64_t Seq;          /* 这一次提交的用户序号：0xE0A 按它取这一步的结果 */
  UINT     PrivSize;
  UINT     CmdLen;
  UINT64   FenceValue;
  NTSTATUS SignalNt;
  int      FenceOk;
  DWORD    FenceMs;
  int      Have0;
  int      Have1;
  uint32_t Submit0;
  uint32_t Submit1;
  uint32_t Reject0;
  uint32_t Reject1;
} VPK_STEP;

/* ---- 小工具 ------------------------------------------------------------------------------------------------------ */

static inline const char *
VpkNtStr (NTSTATUS Nt)
{
  static char Buf[4][32];
  static int  Slot;

  Slot = (Slot + 1) & 3;
  snprintf (Buf[Slot], sizeof (Buf[Slot]), "0x%08lX", (unsigned long)(ULONG)Nt);
  return Buf[Slot];
}

/* 日志行压成一行 ASCII：非可打印字符换成 '.'。 */
static inline const char *
VpkOneLine (const char *S)
{
  static char Buf[2][512];
  static int  Slot;
  size_t      I;

  Slot = (Slot + 1) & 1;
  for (I = 0; (I + 1u < sizeof (Buf[0])) && (S[I] != '\0') && (S[I] != '\n'); I++) {
    Buf[Slot][I] = ((S[I] >= 0x20) && (S[I] < 0x7f)) ? S[I] : '.';
  }
  Buf[Slot][I] = '\0';
  return Buf[Slot];
}

static inline const char *
VpkLuidStr (LUID L)
{
  static char Buf[2][32];
  static int  Slot;

  Slot = (Slot + 1) & 1;
  snprintf (Buf[Slot], sizeof (Buf[Slot]), "0x%08lX:0x%08lX", (unsigned long)(ULONG)L.HighPart,
            (unsigned long)L.LowPart);
  return Buf[Slot];
}

/* ---- Escape：共享头 §1 的信封 -------------------------------------------------------------------------------------- */

/* 发一个 Escape。Code 的级别由共享头的码表定：0x801 与 0xE02 是管理级（要管理员），0xE08 是公开只读级，
   0xE0A 是公开级但必须带 hContext——HContext 传 0 时由调用方自己决定测的是"没带上下文"那一条拒绝。
   返回 D3DKMTEscape 的 NTSTATUS；信封状态与出参长度从 StatusOut、OutSize 带出。 */
static inline NTSTATUS
VpkEscSend (VPK_APP *A, uint32_t Code, D3DKMT_HANDLE HContext, const void *In, uint32_t InSize, void *Out,
            uint32_t OutCap, uint32_t *OutSize, int32_t *StatusOut)
{
  static uint8_t  Buf[RKGPU_ESC_ARGS_OFFSET + sizeof (rkgpu_esc_log_out) + VPK_LOG_CHUNK];
  rkgpu_esc_hdr  *H = (rkgpu_esc_hdr *)Buf;
  D3DKMT_ESCAPE   E;
  NTSTATUS        Nt;
  uint32_t        Total;

  Total = (uint32_t)RKGPU_ESC_ARGS_OFFSET + ((InSize > OutCap) ? InSize : OutCap);
  memset (Buf, 0, Total);
  if ((In != NULL) && (InSize != 0u)) {
    memcpy (Buf + RKGPU_ESC_ARGS_OFFSET, In, InSize);
  }
  H->magic = RKGPU_ESC_MAGIC;
  H->abi = RKGPU_WDDM_ABI_VERSION;
  H->total_size = Total;
  H->args_size = InSize;
  H->status = 0;
  H->code = Code;
  H->user_tag = 0x564E4350ull ^ Code;             /* 'VNCP' ^ code，工具私用，内核原样回写 */
  memset (&E, 0, sizeof (E));
  E.hAdapter = A->hAdapter;
  E.hDevice = A->hDevice;
  E.hContext = HContext;
  E.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
  E.Flags.HardwareAccess = 0;
  E.pPrivateDriverData = Buf;
  E.PrivateDriverDataSize = Total;
  Nt = D3DKMTEscape (&E);
  *StatusOut = (Nt == 0) ? H->status : 0;
  *OutSize = (Nt == 0) ? H->args_size : 0u;
  if ((Nt == 0) && (H->status == 0) && (Out != NULL) && (*OutSize > InSize) && (*OutSize <= OutCap)) {
    memcpy (Out, Buf + RKGPU_ESC_ARGS_OFFSET, *OutSize);
  }
  return Nt;
}

/* 从 From 读一段日志。*Next 是下一次的 From；*Len 是文本字节数（不含 16 字节的 rkgpu_esc_log_out）。 */
static inline int
VpkLogReadAt (VPK_APP *A, UINT64 From, char *Text, size_t Cap, size_t *Len, UINT64 *Next, UINT64 *Dropped)
{
  static uint8_t Buf[RKGPU_ESC_ARGS_OFFSET + sizeof (rkgpu_esc_log_out) + VPK_LOG_CHUNK];
  const rkgpu_esc_log_out *Lo;
  uint64_t                 F = From;
  uint32_t                 OutSize = 0u;
  int32_t                  St = 0;
  NTSTATUS                 Nt;

  *Len = 0u;
  *Next = From;
  *Dropped = 0u;
  Nt = VpkEscSend (A, RKGPU_ESC_GET_LOG, 0, &F, (uint32_t)sizeof (F), Buf,
                   (uint32_t)(sizeof (rkgpu_esc_log_out) + VPK_LOG_CHUNK), &OutSize, &St);
  if ((Nt != 0) || (St != 0)) {
    Info ("kmt: GET_LOG (0x801) failed: nt=%s status=0x%08lX; the code is admin-level, run this probe elevated",
          VpkNtStr (Nt), (unsigned long)(ULONG)St);
    return 0;
  }
  if (OutSize < (uint32_t)sizeof (rkgpu_esc_log_out)) {
    Info ("kmt: GET_LOG returned %u bytes, less than rkgpu_esc_log_out (%u)", OutSize,
          (unsigned)sizeof (rkgpu_esc_log_out));
    return 0;
  }
  Lo = (const rkgpu_esc_log_out *)Buf;
  *Next = Lo->Next;
  *Dropped = Lo->Dropped;
  *Len = (size_t)(OutSize - (uint32_t)sizeof (rkgpu_esc_log_out));
  if (*Len > Cap) {
    *Len = Cap;
  }
  memcpy (Text, Buf + sizeof (rkgpu_esc_log_out), *Len);
  return 1;
}

/* 把读到的日志接进本轮汇总，本步的日志是汇总里 StepFrom 之后的部分。汇总满了时从最早的行起丢掉本步之前的部分
   （只丢放得下所需的整行，累计记在 RunDropped）；本步自己超过
   汇总的容量（与日志环同为 2 MiB）时截断。两种情况各在第一次写一行。 */
static inline void
VpkStepAppend (VPK_APP *A, const char *Text, size_t Len)
{
  static int DropSaid;
  static int CutSaid;
  size_t     Dropped = 0u;
  size_t     Kept;

  Kept = VpkLogAppend (A->Run, sizeof (A->Run), &A->RunLen, &A->StepFrom, Text, Len, &Dropped);
  A->RunDropped += Dropped;
  if ((Dropped != 0u) && (DropSaid == 0)) {
    DropSaid = 1;
    Info ("kmt: the probe's log buffer (%u bytes) is full; %llu byte(s) read before this step were dropped "
          "(written once)", (unsigned)sizeof (A->Run), (unsigned long long)Dropped);
  }
  if ((Kept < Len) && (CutSaid == 0)) {
    CutSaid = 1;
    Info ("kmt: one step read more than %u bytes of log; %llu byte(s) were not kept (written once)",
          (unsigned)sizeof (A->Run), (unsigned long long)(Len - Kept));
  }
  A->Step = A->Run + A->StepFrom;
  A->StepLen = A->RunLen - A->StepFrom;
}

/* 一步开始（提交之前）：先把提交前已经写出的日志读进汇总，再把本步的起点记在汇总的末尾。 */
static inline size_t VpkStepRead (VPK_APP *A);

static inline void
VpkStepBegin (VPK_APP *A)
{
  (void)VpkStepRead (A);
  A->StepFrom = A->RunLen;
  A->Step = A->Run + A->StepFrom;
  A->StepLen = 0u;
  A->StepReads = 0u;
}

/* 读日志的新增部分，一块接一块读到当前末尾，追加进本轮汇总（本步的部分即 Step）；W 非 NULL 时同时接进本步的
   窗口（超过容量时这一处只留末尾，VpkWinAppend）。返回读到的字节数。 */
static inline size_t
VpkReadNew (VPK_APP *A, VPK_WIN *W)
{
  char   Text[VPK_LOG_CHUNK + 1];
  char   Note[192];
  size_t Len = 0u;
  size_t Total = 0u;
  UINT64 Next = A->LogPos;
  UINT64 Dropped = 0u;

  for (;;) {
    if (VpkLogReadAt (A, Next, Text, sizeof (Text) - 1u, &Len, &Next, &Dropped) == 0) {
      break;
    }
    if (Dropped != 0u) {
      Info ("kmt: %llu byte(s) of the log were overwritten before this probe read them",
            (unsigned long long)Dropped);
      if (W != NULL) {
        W->Wrapped += Dropped;
      }
    }
    if (Len == 0u) {
      break;
    }
    Text[Len] = '\0';
    VpkStepAppend (A, Text, Len);
    if ((W != NULL) && (VpkWinAppend (W, Text, Len) != 0u) && (W->LostSaid == 0)) {
      W->LostSaid = 1;
      Info ("%s", VpkWinLostNote (W, Note, sizeof (Note)));
    }
    A->StepReads++;
    Total += Len;
  }
  A->LogPos = Next;
  return Total;
}

/* 读日志的新增部分，读完为止；只有本轮汇总。 */
static inline size_t
VpkStepRead (VPK_APP *A)
{
  return VpkReadNew (A, NULL);
}

/* 一步的判定窗口开始（提交之前）：先把提交前已经写出的日志读进汇总，再把本步的窗口清空。之后的读取由
   VpkWinRead 同时接进窗口，判定的两项只看这一步写出的日志。 */
static inline void
VpkWinBegin (VPK_APP *A)
{
  (void)VpkStepRead (A);
  VpkWinClear (&A->Win);
}

/* 读日志的新增部分，同时接进本步的窗口（VpkWinBegin 之后清空的那一份）。mcorefault 的每一步用这个读法。 */
static inline size_t
VpkWinRead (VPK_APP *A)
{
  return VpkReadNew (A, &A->Win);
}

/* 第一条同时含 Head 与 Tail 片段、并且（RequirePid 非 0 时）带本进程 pid 的行（vencprobe_core.h 的 VpcLineFind）。 */
static inline const char *
VpkLineFind (VPK_APP *A, const char *Text, const char *Head, const char *Tail, int RequirePid)
{
  return VpcLineFind (Text, Head, Tail, (RequirePid != 0) ? A->PidTag : NULL, 0);
}

/* 本步的日志里有这一句；没有时退到本轮汇总（同一原因每个进程每个单元只写第一次，早先的提交可能已经写掉）。
   *FromEarlier 记下是在汇总里找到的。两处都只认带本进程 pid 的行。 */
static inline int
VpkSawSince (VPK_APP *A, const char *Head, const char *Tail, int *FromEarlier)
{
  *FromEarlier = 0;
  if (VpkLineFind (A, A->Step, Head, Tail, 1) != NULL) {
    return 1;
  }
  if (VpkLineFind (A, A->Run, Head, Tail, 1) != NULL) {
    *FromEarlier = 1;
    return 1;
  }
  return 0;
}

/* Escape 0xE08 VIDEO_STATE：公开级、只读，读节点数与作业计数（不碰视频寄存器）。返回 1 = 读到。 */
static inline int
VpkVideoState (VPK_APP *A, rkgpu_video_state *St, NTSTATUS *NtOut, int32_t *StatusOut)
{
  uint32_t OutSize = 0u;
  int32_t  St2 = 0;
  NTSTATUS Nt;

  if (NtOut != NULL) {
    *NtOut = 0;
  }
  if (StatusOut != NULL) {
    *StatusOut = 0;
  }
  memset (St, 0, sizeof (*St));
  Nt = VpkEscSend (A, RKGPU_ESC_VIDEO_STATE, 0, NULL, 0u, St, (uint32_t)sizeof (*St), &OutSize, &St2);
  if (NtOut != NULL) {
    *NtOut = Nt;
  }
  if (StatusOut != NULL) {
    *StatusOut = St2;
  }
  /* 只用到版本 3 的前缀（144 字节）：驱动按版本 3 回包时同样读得出来 */
  if ((Nt != 0) || (St2 != 0) || (OutSize < RKGPU_VIDEO_STATE_SIZE_V3)) {
    return 0;
  }
  return 1;
}

/* Escape 0xE0A VIDEO_ENC_RESULT：按用户序号取这个编码上下文一项结果。HContext 传 0 时驱动按"没带 hContext"
   拒绝（入参判定的一条）。返回 1 = 读到（Nt 与信封状态都为 0、出参长度够）；否则调用方按 Nt 与 StateOut 判。 */
static inline int
VpkEncResult (VPK_APP *A, D3DKMT_HANDLE HContext, uint64_t Seq, rkgpu_video_enc_result *Out, NTSTATUS *NtOut,
              int32_t *StatusOut, uint32_t *SizeOut)
{
  rkgpu_esc_video_enc_result_in In;
  uint32_t                       OutSize = 0u;
  int32_t                        St = 0;
  NTSTATUS                       Nt;

  memset (Out, 0, sizeof (*Out));
  memset (&In, 0, sizeof (In));
  In.seq = Seq;
  In.reserved = 0u;
  Nt = VpkEscSend (A, RKGPU_ESC_VIDEO_ENC_RESULT, HContext, &In, (uint32_t)sizeof (In), Out,
                   (uint32_t)sizeof (*Out), &OutSize, &St);
  if (NtOut != NULL) {
    *NtOut = Nt;
  }
  if (StatusOut != NULL) {
    *StatusOut = St;
  }
  if (SizeOut != NULL) {
    *SizeOut = OutSize;
  }
  if ((Nt != 0) || (St != 0) || (OutSize < (uint32_t)sizeof (*Out))) {
    return 0;
  }
  return 1;
}

/* ---- 适配器与节点 ------------------------------------------------------------------------------------------------ */

static inline NTSTATUS
VpkQai (D3DKMT_HANDLE hAdapter, KMTQUERYADAPTERINFOTYPE Type, void *Buf, UINT Size)
{
  D3DKMT_QUERYADAPTERINFO Q;

  memset (&Q, 0, sizeof (Q));
  Q.hAdapter = hAdapter;
  Q.Type = Type;
  Q.pPrivateDriverData = Buf;
  Q.PrivateDriverDataSize = Size;
  return D3DKMTQueryAdapterInfo (&Q);
}

/* 是不是本驱动：UMDRIVERPRIVATE 的应答头回 QKGR 标识块（共享头 §7），软件适配器另按 ADAPTERTYPE 挡一次。 */
static inline int
VpkIsOurs (D3DKMT_HANDLE hAdapter)
{
  uint8_t          Priv[256];
  RKG_QAI_PRIV_HDR H;
  D3DKMT_ADAPTERTYPE Type;

  memset (Priv, 0, sizeof (Priv));
  memset (&H, 0, sizeof (H));
  H.Magic = RKG_QAI_PRIV_MAGIC;
  H.Version = (uint16_t)RKG_QAI_PRIV_VERSION;
  H.Type = (uint16_t)RKG_QAI_VERSION;
  memcpy (Priv, &H, sizeof (H));
  if (VpkQai (hAdapter, KMTQAITYPE_UMDRIVERPRIVATE, Priv, (UINT)sizeof (Priv)) != 0) {
    return 0;
  }
  memcpy (&H, Priv, sizeof (H));
  if (H.Magic != RKG_QAI_PRIV_MAGIC) {
    return 0;
  }
  memset (&Type, 0, sizeof (Type));
  if ((VpkQai (hAdapter, KMTQAITYPE_ADAPTERTYPE, &Type, (UINT)sizeof (Type)) == 0) && (Type.SoftwareDevice != 0)) {
    return 0;
  }
  return 1;
}

/* EnumAdapters3（含只计算与只显示的适配器）→ 失败退回 EnumAdapters2；各 hAdapter 由调用方关。 */
static inline NTSTATUS
VpkEnumAdapters (D3DKMT_ADAPTERINFO **Arr, ULONG *Count, const char **Via)
{
  typedef NTSTATUS(APIENTRY *PFN_EnumAdapters3)(D3DKMT_ENUMADAPTERS3 *);
  PFN_EnumAdapters3   Enum3 = (PFN_EnumAdapters3)(void *)GetProcAddress (GetModuleHandleA ("gdi32.dll"),
                                                                        "D3DKMTEnumAdapters3");
  D3DKMT_ADAPTERINFO *A;
  D3DKMT_ENUMADAPTERS3 E3;
  D3DKMT_ENUMADAPTERS2 E2;
  NTSTATUS             Nt;

  *Arr = NULL;
  *Count = 0;
  if (Enum3 != NULL) {
    memset (&E3, 0, sizeof (E3));
    E3.Filter.IncludeComputeOnly = 1;
    E3.Filter.IncludeDisplayOnly = 1;
    Nt = Enum3 (&E3);
    if (((Nt == 0) || (Nt == (NTSTATUS)0xC0000023L) || (Nt == (NTSTATUS)0x80000005L)) && (E3.NumAdapters != 0)) {
      A = (D3DKMT_ADAPTERINFO *)calloc (E3.NumAdapters, sizeof (*A));
      if (A != NULL) {
        E3.pAdapters = A;
        if (Enum3 (&E3) == 0) {
          *Arr = A;
          *Count = E3.NumAdapters;
          *Via = "EnumAdapters3(compute-only+display-only)";
          return 0;
        }
        free (A);
      }
    }
  }
  memset (&E2, 0, sizeof (E2));
  Nt = D3DKMTEnumAdapters2 (&E2);
  if (((Nt != 0) && (Nt != (NTSTATUS)0xC0000023L) && (Nt != (NTSTATUS)0x80000005L)) || (E2.NumAdapters == 0)) {
    return (Nt != 0) ? Nt : (NTSTATUS)0xC0000001L;
  }
  A = (D3DKMT_ADAPTERINFO *)calloc (E2.NumAdapters, sizeof (*A));
  if (A == NULL) {
    return (NTSTATUS)0xC000009AL;
  }
  E2.pAdapters = A;
  if (D3DKMTEnumAdapters2 (&E2) != 0) {
    free (A);
    return (NTSTATUS)0xC0000001L;
  }
  *Arr = A;
  *Count = E2.NumAdapters;
  *Via = "EnumAdapters2(default)";
  return 0;
}

/* "0x12345678:0x9ABCDEF0" 或 "0x123456789ABCDEF0"（照 tools/kmtsmoke.c 的 ParseLuid）。 */
static inline int
VpkParseLuid (const char *S, LUID *Out)
{
  unsigned long long Hi = 0u;
  unsigned long long Lo = 0u;
  const char        *Colon = strchr (S, ':');
  char              *End;

  if (Colon != NULL) {
    char Head[64];

    if (((size_t)(Colon - S) >= sizeof (Head)) || (Colon == S)) {
      return 0;
    }
    memcpy (Head, S, (size_t)(Colon - S));
    Head[Colon - S] = '\0';
    Hi = strtoull (Head, &End, 16);
    if (*End != '\0') {
      return 0;
    }
    if (Colon[1] == '\0') {
      return 0;
    }
    Lo = strtoull (Colon + 1, &End, 16);
    if (*End != '\0') {
      return 0;
    }
  } else {
    unsigned long long V = strtoull (S, &End, 16);

    if ((*End != '\0') || (End == S)) {
      return 0;
    }
    Hi = V >> 32;
    Lo = V & 0xFFFFFFFFull;
  }
  Out->HighPart = (LONG)(ULONG)Hi;
  Out->LowPart = (ULONG)Lo;
  return 1;
}

/* 按 -Luid 打开；不给时枚举并选第一个回答 QKGR 的适配器。返回 1 = 成功；失败时写一行 INFO，并把一句原因写进
   Why（调用方据此写 SKIP 的原因）。 */
static inline int
VpkAdapterOpen (VPK_APP *A, const char *LuidArg, char *Why, size_t Cap)
{
  D3DKMT_ADAPTERINFO      *Arr = NULL;
  D3DKMT_OPENADAPTERFROMLUID O;
  D3DKMT_CLOSEADAPTER     C;
  ULONG                   N = 0u;
  ULONG                   I;
  const char             *Via = "";
  NTSTATUS                Nt;
  int                     Found = -1;

  Why[0] = '\0';
  memset (&O, 0, sizeof (O));
  if (LuidArg != NULL) {
    if (VpkParseLuid (LuidArg, &A->Luid) == 0) {
      Info ("kmt: -Luid \"%s\" is not a LUID (write 0x<high>:0x<low> or one 64-bit value)", LuidArg);
      snprintf (Why, Cap, "-Luid \"%s\" is not a LUID (write 0x<high>:0x<low> or one 64-bit value)", LuidArg);
      return 0;
    }
    O.AdapterLuid = A->Luid;
    Nt = D3DKMTOpenAdapterFromLuid (&O);
    if (Nt != 0) {
      Info ("kmt: OpenAdapterFromLuid(%s) failed: nt=%s", VpkLuidStr (A->Luid), VpkNtStr (Nt));
      snprintf (Why, Cap, "OpenAdapterFromLuid(%s) failed: nt=%s", VpkLuidStr (A->Luid), VpkNtStr (Nt));
      return 0;
    }
    A->hAdapter = O.hAdapter;
    if (VpkIsOurs (A->hAdapter) == 0) {
      Info ("kmt: luid=%s opened but it does not answer QKGR (another vendor's adapter)", VpkLuidStr (A->Luid));
      snprintf (Why, Cap, "the adapter at luid=%s does not answer QKGR (another vendor's adapter)",
                VpkLuidStr (A->Luid));
      return 0;
    }
    Info ("kmt: adapter luid=%s mode=manual", VpkLuidStr (A->Luid));
    return 1;
  }
  Nt = VpkEnumAdapters (&Arr, &N, &Via);
  if (Nt != 0) {
    Info ("kmt: adapter enumeration failed: nt=%s", VpkNtStr (Nt));
    snprintf (Why, Cap, "adapter enumeration failed: nt=%s", VpkNtStr (Nt));
    return 0;
  }
  for (I = 0u; I < N; I++) {
    int Ours;

    memset (&O, 0, sizeof (O));
    O.AdapterLuid = Arr[I].AdapterLuid;
    if (D3DKMTOpenAdapterFromLuid (&O) != 0) {
      goto Next;
    }
    Ours = VpkIsOurs (O.hAdapter);
    if ((Ours != 0) && (Found < 0)) {
      Found = (int)I;
      A->Luid = Arr[I].AdapterLuid;
      A->hAdapter = O.hAdapter;                 /* 留着用，这一项不再关 */
      goto Next;
    }
    memset (&C, 0, sizeof (C));
    C.hAdapter = O.hAdapter;
    D3DKMTCloseAdapter (&C);
Next:
    memset (&C, 0, sizeof (C));
    C.hAdapter = Arr[I].hAdapter;                /* 枚举给的句柄逐个关掉 */
    D3DKMTCloseAdapter (&C);
  }
  free (Arr);
  if (Found < 0) {
    Info ("kmt: %u adapter(s) via %s, none answers QKGR (the driver is not installed or not running)", (unsigned)N, Via);
    snprintf (Why, Cap, "none of the %u adapter(s) answers the QKGR identity block (the driver is not installed or "
              "not running)", (unsigned)N);
    return 0;
  }
  Info ("kmt: adapter luid=%s mode=auto index=%d of %u via %s", VpkLuidStr (A->Luid), Found, (unsigned)N, Via);
  return 1;
}

/* 一个节点的元数据。NodeOrdinalAndAdapterIndex 的低 16 位是节点序、高 16 位是适配器序。查不到返回 0。 */
static inline int
VpkQueryNode (VPK_APP *A, UINT Node, char *Name, size_t NameCap, UINT *EngineType)
{
  D3DKMT_NODEMETADATA Q;

  if ((Name != NULL) && (NameCap != 0u)) {
    Name[0] = '\0';
  }
  if (EngineType != NULL) {
    *EngineType = 0xFFFFFFFFu;
  }
  memset (&Q, 0, sizeof (Q));
  Q.NodeOrdinalAndAdapterIndex = Node;           /* 适配器序 0 */
  if (VpkQai (A->hAdapter, KMTQAITYPE_NODEMETADATA, &Q, (UINT)sizeof (Q)) != 0) {
    return 0;
  }
  if (EngineType != NULL) {
    *EngineType = Q.NodeData.EngineType;
  }
  if ((Name != NULL) && (NameCap > 1u)) {
    if (WideCharToMultiByte (CP_UTF8, 0, Q.NodeData.FriendlyName, -1, Name, (int)NameCap - 1, NULL, NULL) <= 0) {
      Name[0] = '\0';
    }
  }
  return 1;
}

/* 从节点 0 起依次查 KMTQAITYPE_NODEMETADATA，填进 Nodes（至多 Cap 项）并逐节点写一行 INFO：读结果的人据此核对
   节点序与友好名。A->NodeCount 同步更新为查到的节点数，返回节点数。单元 3 与单元 6 的设备建立共用这一枚举步骤。 */
static inline UINT
VpkNodesQuery (VPK_APP *A, VPK_NODE_INFO *Nodes, UINT Cap)
{
  UINT Count = 0u;

  for (Count = 0u; Count < Cap; Count++) {
    char Name[VPK_NODE_NAME_MAX];
    UINT Type = 0xFFFFFFFFu;

    if (VpkQueryNode (A, Count, Name, sizeof (Name), &Type) == 0) {
      break;
    }
    Nodes[Count].Ordinal    = Count;
    Nodes[Count].EngineType = Type;
    snprintf (Nodes[Count].Name, sizeof (Nodes[Count].Name), "%s", Name);
    Info ("kmt: node %u engine type %u (%s) name \"%s\"", Count, Type, VpkEngineName (Type), Name);
  }
  A->NodeCount = Count;
  return Count;
}

/* 按 KMTQAITYPE_NODEMETADATA 找友好名为 VEPU580、EngineType 为 DXGK_ENGINE_TYPE_VIDEO_ENCODE 的单元 3 编码节点。
   找到时填 A->Node 与 A->NodeName 并返回 1；未找到时返回 0，并把节点总数、各节点的序号/引擎类型/名字及原因写进
   Why（调用方据此整组 SKIP，不调用 D3DKMTCreateContextVirtual）。 */
static inline int
VpkNodeFind (VPK_APP *A, char *Why, size_t Cap)
{
  VPK_NODE_INFO Nodes[VPK_NODE_MAX];
  UINT          Count;
  uint32_t      Encode = VPK_NODE_NONE;

  if ((Why != NULL) && (Cap != 0u)) {
    Why[0] = '\0';
  }
  A->NodeCount = 0u;
  A->Node = 0xFFFFFFFFu;
  A->NodeName[0] = '\0';
  Count = VpkNodesQuery (A, Nodes, VPK_NODE_MAX);
  if (VpkUnit3NodePick (Nodes, Count, &Encode, Why, Cap) == 0) {
    return 0;
  }
  A->Node = Encode;
  snprintf (A->NodeName, sizeof (A->NodeName), "%s", RKG_VID_NODE_NAME_STR_VEPU580);
  Info ("kmt: the encode node is node %u (\"%s\", %u node(s) reported)", Encode, A->NodeName, Count);
  return 1;
}

/* ---- 设备、编码上下文、命令缓冲、栅栏 ---------------------------------------------------------------------------- */

/* 下面三个定义在本节之后：命令缓冲先用到分页栅栏的等待，VpkUp 先用到 VpkDown。 */
static inline int  VpkPageFenceWait (VPK_APP *A, UINT64 Value);
static inline void VpkDown (VPK_APP *A);

/* 建设备。Flags 全 0（与 vdecprobe 同法）。 */
static inline NTSTATUS
VpkDeviceCreate (VPK_APP *A)
{
  D3DKMT_CREATEDEVICE Cd;
  NTSTATUS            Nt;

  memset (&Cd, 0, sizeof (Cd));
  Cd.hAdapter = A->hAdapter;
  Nt = D3DKMTCreateDevice (&Cd);
  if ((Nt != 0) || (Cd.hDevice == 0)) {
    A->hDevice = 0;
    Info ("kmt: D3DKMTCreateDevice failed: nt=%s", VpkNtStr (Nt));
    return (Nt != 0) ? Nt : (NTSTATUS)0xC0000001L;
  }
  A->hDevice = Cd.hDevice;
  return 0;
}

/* 建编码上下文：节点序取节点元数据找到的那个，Unit = 3（单元 3 的字段与节点表给的单元号必须一致，否则驱动在
   建上下文那一步拒绝）。EngineAffinity 先 1，回 INVALID_PARAMETER 且还是 1 时换 0 再试一次（照 kmtsmoke 的做法）。 */
static inline NTSTATUS
VpkContextCreate (VPK_APP *A)
{
  D3DKMT_CREATECONTEXTVIRTUAL Cc;
  RKG_VID_CTX_PRIV            Cp;
  NTSTATUS                    Nt;
  UINT                        Aff = 1u;

  memset (&Cp, 0, sizeof (Cp));
  Cp.Magic = RKG_VID_CTX_PRIV_MAGIC;
  Cp.Version = RKG_VID_CTX_PRIV_VERSION;
  Cp.Unit = (uint16_t)RKG_VID_SUB_UNIT_VEPU580;
  Cp.Flags = RKG_VID_CTX_FLAGS_NONE;
  for (;;) {
    memset (&Cc, 0, sizeof (Cc));
    Cc.hDevice = A->hDevice;
    Cc.NodeOrdinal = A->Node;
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
  A->hContext = Cc.hContext;
  if ((Nt != 0) || (A->hContext == 0u)) {
    Info ("kmt: D3DKMTCreateContextVirtual(node %u, unit 3) failed: nt=%s", A->Node, VpkNtStr (Nt));
    return (Nt != 0) ? Nt : (NTSTATUS)0xC0000001L;
  }
  Info ("kmt: encode context hContext=0x%X on node %u (unit 3, %llu-byte submission private data)",
        (unsigned)A->hContext, A->Node, (unsigned long long)RKG_VID_SUB_ENC_PRIV_SIZE);
  return 0;
}

/* 命令缓冲、探测块与数据缓冲共用的映射：在本设备的分页队列上把 hAlloc 的前 Pages 页映射进 [Min, Max)（两者为 0
   时由系统选），可写、不可执行。返回 0 与 STATUS_PENDING（给出了地址）都算成功：有分页栅栏值时等它到达
   （VpkPageFenceWait）再返回，栅栏值为 0 表示映射已经完成。排队一行每个进程只写第一次。其余返回值判失败，
   写返回码、页数、地址范围与地址。返回 1 = 映射可用，*Va 是地址；0 = 失败。 */
static inline int
VpkMapVa (VPK_APP *A, D3DKMT_HANDLE hAlloc, UINT Pages, UINT64 Min, UINT64 Max, const char *What, UINT64 *Va)
{
  static int                  QueuedSaid;
  D3DDDI_MAPGPUVIRTUALADDRESS M;
  VPK_MAP_STATE               State;
  NTSTATUS                    Nt;
  char                        Line[256];

  *Va = 0u;
  memset (&M, 0, sizeof (M));
  M.hPagingQueue = A->hPagingQueue;
  M.hAllocation = hAlloc;
  M.SizeInPages = Pages;
  M.Protection.Write = 1;
  M.DriverProtection = RKG_PROT_NOEXEC;
  M.MinimumAddress = Min;
  M.MaximumAddress = Max;
  Nt = D3DKMTMapGpuVirtualAddress (&M);
  State = VpkMapState ((uint32_t)Nt, M.VirtualAddress);
  if ((State == VPK_MAP_FAILED) || ((State == VPK_MAP_QUEUED) && (QueuedSaid == 0))) {
    Info ("%s%s", VpkMapLine (Line, sizeof (Line), What, (uint32_t)Nt, Pages, Min, Max, M.VirtualAddress,
                              M.PagingFenceValue),
          (State == VPK_MAP_QUEUED) ? " (later queued mappings are not written)" : "");
  }
  if (State == VPK_MAP_FAILED) {
    return 0;
  }
  if (State == VPK_MAP_QUEUED) {
    QueuedSaid = 1;
  }
  if (M.PagingFenceValue != 0u) {
    if (VpkPageFenceWait (A, M.PagingFenceValue) == 0) {
      Info ("kmt: %s: the mapping did not finish (paging fence %llu, nt=%s va=0x%llX)", What,
            (unsigned long long)M.PagingFenceValue, VpkNtStr (Nt), (unsigned long long)M.VirtualAddress);
      return 0;
    }
  }
  *Va = M.VirtualAddress;
  return 1;
}

/* 建一块 64 KiB 的分配当命令缓冲：建分页队列 → 建分配 → 映射 → 等映射完成 → Lock2 锁住并清零。这块不驻留：
   视频单元不读它，系统的提交入口只要一个 GPU 虚拟地址。 */
static inline int
VpkCmdSetup (VPK_APP *A)
{
  D3DKMT_CREATEPAGINGQUEUE    Pq;
  D3DKMT_CREATEALLOCATION     Ca;
  D3DDDI_ALLOCATIONINFO2      Ai;
  D3DKMT_LOCK2                L;
  RKG_ALLOC_PRIV2             P;
  NTSTATUS                    Nt;

  memset (&Pq, 0, sizeof (Pq));
  Pq.hDevice = A->hDevice;
  Pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
  Pq.PhysicalAdapterIndex = 0;
  Nt = D3DKMTCreatePagingQueue (&Pq);
  if ((Nt != 0) || (Pq.hPagingQueue == 0) || (Pq.FenceValueCPUVirtualAddress == NULL)) {
    Info ("kmt: D3DKMTCreatePagingQueue failed: nt=%s hPagingQueue=0x%X fence=%p", VpkNtStr (Nt),
          (unsigned)Pq.hPagingQueue, (void *)Pq.FenceValueCPUVirtualAddress);
    return 0;
  }
  A->hPagingQueue = Pq.hPagingQueue;
  A->hPagingSync = Pq.hSyncObject;
  A->PagingCpu = (volatile UINT64 *)Pq.FenceValueCPUVirtualAddress;

  memset (&P, 0, sizeof (P));
  P.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  P.Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  P.Base.Label = ((uint64_t)GetCurrentProcessId () << 32) | 0x56430000ull;   /* 'VC'，只作诊断 */
  P.Size = VPK_CMD_BYTES;
  memset (&Ai, 0, sizeof (Ai));
  Ai.pPrivateDriverData = &P;
  Ai.PrivateDriverDataSize = (UINT)sizeof (P);
  memset (&Ca, 0, sizeof (Ca));
  Ca.hDevice = A->hDevice;
  Ca.NumAllocations = 1;
  Ca.pAllocationInfo2 = &Ai;
  Nt = D3DKMTCreateAllocation2 (&Ca);
  if ((Nt != 0) || (Ai.hAllocation == 0)) {
    Info ("kmt: D3DKMTCreateAllocation2(%u bytes) failed: nt=%s hAllocation=0x%X", VPK_CMD_BYTES, VpkNtStr (Nt),
          (unsigned)Ai.hAllocation);
    return 0;
  }
  A->hCmdAlloc = Ai.hAllocation;

  if (VpkMapVa (A, A->hCmdAlloc, VPK_CMD_BYTES / VPK_PAGE_BYTES, 0u, 0u, "command buffer", &A->CmdVa) == 0) {
    return 0;
  }

  memset (&L, 0, sizeof (L));
  L.hDevice = A->hDevice;
  L.hAllocation = A->hCmdAlloc;
  Nt = D3DKMTLock2 (&L);
  if ((Nt != 0) || (L.pData == NULL)) {
    Info ("kmt: D3DKMTLock2 on the command buffer failed: nt=%s pData=%p", VpkNtStr (Nt), L.pData);
    return 0;
  }
  A->CmdCpu = L.pData;
  memset (A->CmdCpu, 0, VPK_CMD_BYTES);
  Info ("kmt: command buffer va=0x%llX size=%u, locked (the encoder does not read it)",
        (unsigned long long)A->CmdVa, VPK_CMD_BYTES);
  return 1;
}

/* 命令缓冲的收尾：解锁 → 销毁分配 → 销毁分页队列。 */
static inline void
VpkCmdTeardown (VPK_APP *A)
{
  D3DKMT_UNLOCK2            U;
  D3DKMT_DESTROYALLOCATION2 Da;
  D3DDDI_DESTROYPAGINGQUEUE Dq;
  D3DKMT_HANDLE             hAlloc;

  if (A->hCmdAlloc != 0) {
    if (A->CmdCpu != NULL) {
      memset (&U, 0, sizeof (U));
      U.hDevice = A->hDevice;
      U.hAllocation = A->hCmdAlloc;
      (void)D3DKMTUnlock2 (&U);
      A->CmdCpu = NULL;
    }
    hAlloc = A->hCmdAlloc;
    memset (&Da, 0, sizeof (Da));
    Da.hDevice = A->hDevice;
    Da.phAllocationList = &hAlloc;
    Da.AllocationCount = 1;
    (void)D3DKMTDestroyAllocation2 (&Da);
    A->hCmdAlloc = 0;
  }
  if (A->hPagingQueue != 0) {
    memset (&Dq, 0, sizeof (Dq));
    Dq.hPagingQueue = A->hPagingQueue;
    (void)D3DKMTDestroyPagingQueue (&Dq);
    A->hPagingQueue = 0;
    A->hPagingSync = 0;
    A->PagingCpu = NULL;
  }
}

/* 等分页栅栏到 Value（映射与驻留返回 STATUS_PENDING 时用）。返回 1 = 到点；0 = 调用被拒或超时。 */
static inline int
VpkPageFenceWait (VPK_APP *A, UINT64 Value)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE   Ev;
  NTSTATUS Nt;
  DWORD    Wr;

  Ev = CreateEventA (NULL, TRUE, FALSE, NULL);
  if (Ev == NULL) {
    Info ("kmt: CreateEvent for the paging fence failed: gle=%lu", GetLastError ());
    return 0;
  }
  memset (&W, 0, sizeof (W));
  W.hDevice = A->hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &A->hPagingSync;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  W.Flags.Value = 0;
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu (&W);
  if (Nt != 0) {
    Info ("kmt: D3DKMTWaitForSynchronizationObjectFromCpu(paging fence %llu) failed: nt=%s",
          (unsigned long long)Value, VpkNtStr (Nt));
    CloseHandle (Ev);
    return 0;
  }
  Wr = WaitForSingleObject (Ev, VPK_PAGING_MS);
  if (Wr != WAIT_OBJECT_0) {
    Info ("kmt: the mapping did not finish within %u ms (paging fence %llu, now %llu)", VPK_PAGING_MS,
          (unsigned long long)Value, (unsigned long long)((A->PagingCpu != NULL) ? *A->PagingCpu : 0u));
    return 0;                                    /* 超时那次内核的异步等待还挂着事件，不关 */
  }
  CloseHandle (Ev);
  return 1;
}

/* 视频上下文上的监视栅栏：建一次，每次提交信号到下一个值。 */
static inline int
VpkFenceInit (VPK_APP *A)
{
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  NTSTATUS                            Nt;

  memset (&Cf, 0, sizeof (Cf));
  Cf.hDevice = A->hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.Value = 0u;                      /* GPU 可访问：作业完成由视频上下文信号这条栅栏 */
  Cf.Info.MonitoredFence.InitialFenceValue = 0u;
  Cf.Info.MonitoredFence.EngineAffinity = 0u;
  Nt = D3DKMTCreateSynchronizationObject2 (&Cf);
  if ((Nt != 0) || (Cf.hSyncObject == 0) || (Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress == NULL)) {
    Info ("kmt: D3DKMTCreateSynchronizationObject2(monitored fence) failed: nt=%s hSyncObject=0x%X cpu=%p",
          VpkNtStr (Nt), (unsigned)Cf.hSyncObject,
          (void *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress);
    return 0;
  }
  A->hFence = Cf.hSyncObject;
  A->FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  A->FenceValue = 0u;
  return 1;
}

static inline void
VpkFenceDone (VPK_APP *A)
{
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;

  if (A->hFence != 0) {
    memset (&Ds, 0, sizeof (Ds));
    Ds.hSyncObject = A->hFence;
    (void)D3DKMTDestroySynchronizationObject (&Ds);
    A->hFence = 0;
    A->FenceCpu = NULL;
  }
}

/* 信号监视栅栏到 Value 并等 CPU 读到。返回 1 = 到点；0 = 信号被拒或超时，两种情况都写一行 INFO。 */
static inline int
VpkFenceWait (VPK_APP *A, UINT64 Value, NTSTATUS *SignalNt, DWORD *Ms)
{
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE   Ev;
  NTSTATUS Nt;
  ULONGLONG T0;
  DWORD    Wr;

  *Ms = 0u;
  memset (&Sg, 0, sizeof (Sg));
  Sg.hContext = A->hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &A->hFence;
  Sg.MonitoredFenceValueArray = &Value;
  Nt = D3DKMTSignalSynchronizationObjectFromGpu (&Sg);
  *SignalNt = Nt;
  if (Nt != 0) {
    Info ("kmt: D3DKMTSignalSynchronizationObjectFromGpu(fence %llu) failed: nt=%s", (unsigned long long)Value,
          VpkNtStr (Nt));
    return 0;
  }
  Ev = CreateEventA (NULL, TRUE, FALSE, NULL);
  if (Ev == NULL) {
    Info ("kmt: CreateEvent for the completion fence failed: gle=%lu", GetLastError ());
    return 0;
  }
  memset (&W, 0, sizeof (W));
  W.hDevice = A->hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &A->hFence;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  W.Flags.Value = 0;
  T0 = GetTickCount64 ();
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu (&W);
  if (Nt != 0) {
    Info ("kmt: D3DKMTWaitForSynchronizationObjectFromCpu(fence %llu) failed: nt=%s", (unsigned long long)Value,
          VpkNtStr (Nt));
    CloseHandle (Ev);
    return 0;
  }
  Wr = WaitForSingleObject (Ev, A->TimeoutMs);
  *Ms = (DWORD)(GetTickCount64 () - T0);
  if (Wr == WAIT_OBJECT_0) {
    CloseHandle (Ev);
    return 1;
  }
  if (Wr != WAIT_FAILED) {
    Info ("kmt: fence %llu did not arrive within %u ms (now %llu); the event is left open for the pending kernel "
          "wait", (unsigned long long)Value, (unsigned)A->TimeoutMs,
          (unsigned long long)((A->FenceCpu != NULL) ? *A->FenceCpu : 0u));
  } else {
    Info ("kmt: WaitForSingleObject failed: gle=%lu", GetLastError ());
  }
  return 0;
}

/* ---- 分配：映射到 4 GiB 以下、驻留、0xE02 核实 -------------------------------------------------------------------- */

/* 0xE02 PT_WALK 走一个 GPU VA。返回 1 = 读到（Out 已填）；0 = 调用失败或出参太短（INFO 已写）。 */
static inline int
VpkPtWalk (VPK_APP *A, uint64_t Va, rkgpu_pt_walk_out *Out)
{
  rkgpu_pt_walk_in In;
  uint32_t          OutSize = 0u;
  int32_t           St = 0;
  NTSTATUS          Nt;

  memset (Out, 0, sizeof (*Out));
  memset (&In, 0, sizeof (In));
  In.va = Va;
  Nt = VpkEscSend (A, RKGPU_ESC_PT_WALK, 0, &In, (uint32_t)sizeof (In), Out, (uint32_t)sizeof (*Out), &OutSize, &St);
  if ((Nt != 0) || (St != 0) || (OutSize < (uint32_t)sizeof (*Out))) {
    Info ("kmt: Escape 0xE02 PT_WALK(0x%llX) is not readable: nt=%s status=0x%08lX out_size=%u (it is an "
          "admin-level code)", (unsigned long long)Va, VpkNtStr (Nt), (unsigned long)(ULONG)St, OutSize);
    return 0;
  }
  return 1;
}

/* 一块分配的第一页与护栏页在 GPU 页表里都有映射时返回 1，否则写一行 INFO（地址、0xE02 的标志、级数）并返回 0。 */
static inline int
VpkBlockMapped (VPK_APP *A, const VPK_BLOCK *B, const char *What)
{
  rkgpu_pt_walk_out First;
  rkgpu_pt_walk_out Last;
  uint64_t          LastVa = B->Gpu + B->GuardOffset;
  int               Ok;

  if ((VpkPtWalk (A, B->Gpu, &First) == 0) || (VpkPtWalk (A, LastVa, &Last) == 0)) {
    return 0;
  }
  Ok = (((First.flags & RKGPU_PT_WALK_F_MAPPED) != 0u) && ((Last.flags & RKGPU_PT_WALK_F_MAPPED) != 0u)) ? 1 : 0;
  if (Ok == 0) {
    Info ("kmt: %s: not mapped in the GPU page table after MakeResident and the paging fence: first page va 0x%llX "
          "flags 0x%08X levels %u, guard page va 0x%llX flags 0x%08X levels %u (flag 0x40 = leaf descriptor valid)",
          What, (unsigned long long)B->Gpu, (unsigned)First.flags, (unsigned)First.levels,
          (unsigned long long)LastVa, (unsigned)Last.flags, (unsigned)Last.levels);
  }
  return Ok;
}

static inline void
VpkBlockDestroy (VPK_APP *A, VPK_BLOCK *B)
{
  D3DKMT_UNLOCK2            U;
  D3DKMT_DESTROYALLOCATION2 Da;
  D3DKMT_HANDLE             hAlloc;

  if (B->hAlloc == 0) {
    return;
  }
  if (B->Cpu != NULL) {
    memset (&U, 0, sizeof (U));
    U.hDevice = A->hDevice;
    U.hAllocation = B->hAlloc;
    (void)D3DKMTUnlock2 (&U);
    B->Cpu = NULL;
  }
  hAlloc = B->hAlloc;
  memset (&Da, 0, sizeof (Da));
  Da.hDevice = A->hDevice;
  Da.phAllocationList = &hAlloc;
  Da.AllocationCount = 1;
  (void)D3DKMTDestroyAllocation2 (&Da);
  B->hAlloc = 0;
}

/* 建一块分配：建分配（数据区加一页护栏）→ 在 [MinAddress, 0xFFE00000) 里映射 → 等分页栅栏 → 驻留并等它的分页
   栅栏 → 0xE02 核实第一页与护栏页有映射 → Lock2 → 用 0xA5 填护栏页。任何一步失败写一行 INFO 并返回 0。
   驻留不能省：MapGpuVirtualAddress 只让 VidMm 记下这段地址，分配驻留之前 VidMm 不写页表项。 */
static inline int
VpkBlockCreate (VPK_APP *A, uint64_t Bytes, UINT64 MinAddress, uint64_t Label, VPK_BLOCK *B, const char *What)
{
  D3DKMT_CREATEALLOCATION     Ca;
  D3DDDI_ALLOCATIONINFO2      Ai;
  D3DDDI_MAKERESIDENT         Mr;
  D3DKMT_LOCK2                L;
  RKG_ALLOC_PRIV2             P;
  NTSTATUS                    Nt;
  UINT64                      Total;
  UINT                        Pages;

  memset (B, 0, sizeof (*B));
  B->Bytes = Bytes;
  B->GuardOffset = (Bytes + VPK_PAGE_BYTES - 1u) / VPK_PAGE_BYTES * VPK_PAGE_BYTES;
  Total = B->GuardOffset + VPK_PAGE_BYTES;
  Pages = (UINT)(Total / VPK_PAGE_BYTES);
  if ((Pages == 0u) || ((uint64_t)Pages * VPK_PAGE_BYTES != Total)) {
    Info ("kmt: %s: size %llu bytes does not make a whole number of pages", What, (unsigned long long)Total);
    return 0;
  }

  memset (&P, 0, sizeof (P));
  P.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  P.Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  P.Base.Label = ((uint64_t)GetCurrentProcessId () << 32) | Label;
  P.Size = Total;
  memset (&Ai, 0, sizeof (Ai));
  Ai.pPrivateDriverData = &P;
  Ai.PrivateDriverDataSize = (UINT)sizeof (P);
  memset (&Ca, 0, sizeof (Ca));
  Ca.hDevice = A->hDevice;
  Ca.NumAllocations = 1;
  Ca.pAllocationInfo2 = &Ai;
  Nt = D3DKMTCreateAllocation2 (&Ca);
  if ((Nt != 0) || (Ai.hAllocation == 0)) {
    Info ("kmt: %s: D3DKMTCreateAllocation2(%llu bytes incl. one guard page) failed: nt=%s hAllocation=0x%X", What,
          (unsigned long long)Total, VpkNtStr (Nt), (unsigned)Ai.hAllocation);
    return 0;
  }
  B->hAlloc = Ai.hAllocation;

  if (VpkMapVa (A, B->hAlloc, Pages, MinAddress, VPK_TOP_ADDRESS, What, &B->Gpu) == 0) {
    VpkBlockDestroy (A, B);
    return 0;
  }

  memset (&Mr, 0, sizeof (Mr));
  Mr.hPagingQueue = A->hPagingQueue;
  Mr.NumAllocations = 1;
  Mr.AllocationList = &B->hAlloc;
  Nt = D3DKMTMakeResident (&Mr);
  if ((Nt != 0) && (Nt != VPK_NT_PENDING)) {
    Info ("kmt: %s: D3DKMTMakeResident(va 0x%llX, %u pages) failed: nt=%s resident=%u bytes_to_trim=%llu", What,
          (unsigned long long)B->Gpu, (unsigned)Pages, VpkNtStr (Nt), (unsigned)Mr.NumAllocations,
          (unsigned long long)Mr.NumBytesToTrim);
    VpkBlockDestroy (A, B);
    return 0;
  }
  if (Mr.PagingFenceValue != 0u) {
    if (VpkPageFenceWait (A, Mr.PagingFenceValue) == 0) {
      Info ("kmt: %s: the residency did not finish (paging fence %llu)", What,
            (unsigned long long)Mr.PagingFenceValue);
      VpkBlockDestroy (A, B);
      return 0;
    }
  }
  if (VpkBlockMapped (A, B, What) == 0) {
    VpkBlockDestroy (A, B);
    return 0;
  }

  memset (&L, 0, sizeof (L));
  L.hDevice = A->hDevice;
  L.hAllocation = B->hAlloc;
  Nt = D3DKMTLock2 (&L);
  if ((Nt != 0) || (L.pData == NULL)) {
    Info ("kmt: %s: D3DKMTLock2 failed: nt=%s pData=%p", What, VpkNtStr (Nt), L.pData);
    VpkBlockDestroy (A, B);
    return 0;
  }
  B->Cpu = L.pData;
  memset ((uint8_t *)B->Cpu + (size_t)B->GuardOffset, VPK_GUARD_BYTE, VPK_PAGE_BYTES);
  return 1;
}

/* 一块分配的护栏页是否仍全为 VPK_GUARD_BYTE（经锁住期间的 CPU 映射读）。返回 1 = 没有变；否则返回 0，*Off 是
   护栏页里第一个变了的字节的偏移。没有 CPU 映射的块（没有建成）按没有变处理。 */
static inline int
VpkGuardIntact (const VPK_BLOCK *B, size_t *Off)
{
  *Off = 0u;
  if (B->Cpu == NULL) {
    return 1;
  }
  return VpcAllEqual ((const uint8_t *)B->Cpu + (size_t)B->GuardOffset, VPK_PAGE_BYTES, (uint8_t)VPK_GUARD_BYTE, Off);
}

/* 用 0xE02 PT_WALK 读本进程的预留区。没有预留区时 Size 为 0。返回 1 = 读到。 */
static inline int
VpkReservation (VPK_APP *A)
{
  rkgpu_pt_walk_in  In;
  rkgpu_pt_walk_out Out;
  uint32_t          OutSize = 0u;
  int32_t           St = 0;
  NTSTATUS          Nt;

  A->ResvStart = 0u;
  A->ResvSize = 0u;
  memset (&In, 0, sizeof (In));
  memset (&Out, 0, sizeof (Out));
  In.va = VPK_LOW_ADDRESS;
  Nt = VpkEscSend (A, RKGPU_ESC_PT_WALK, 0, &In, (uint32_t)sizeof (In), &Out, (uint32_t)sizeof (Out), &OutSize, &St);
  if ((Nt != 0) || (St != 0) || (OutSize < (uint32_t)sizeof (Out))) {
    Info ("kmt: Escape 0xE02 PT_WALK is not readable: nt=%s status=0x%08lX out_size=%u (it is an admin-level "
          "code, run this probe elevated); the reservation cannot be read", VpkNtStr (Nt), (unsigned long)(ULONG)St,
          OutSize);
    return 0;
  }
  A->ResvStart = Out.resv_start;
  A->ResvSize = Out.resv_size;
  Info ("kmt: reservation [0x%llX,+0x%llX); allocations map in [0x%llX, 0x%llX)", (unsigned long long)A->ResvStart,
        (unsigned long long)A->ResvSize,
        (unsigned long long)((A->ResvSize != 0u) ? (A->ResvStart + A->ResvSize) : VPK_LOW_ADDRESS),
        (unsigned long long)VPK_TOP_ADDRESS);
  return 1;
}

/* ---- 提交与监视栅栏 ---------------------------------------------------------------------------------------------- */

/* 提交一次。CommandLength 就是 DXGKARG_SUBMITCOMMANDVIRTUAL 的 DmaBufferSize；视频单元不读 DMA 缓冲，非 0 时
   Commands 填命令缓冲的 GPU 虚拟地址。私有数据是编码节点的那一份：Sp 的写表之后接用户序号 Seq
   （RKG_VID_SUB_ENC_PRIV）。PrivBytes 为 0 时交整个结构（16408 字节，与建上下文时报告的 DmaBufferPrivateDataSize
   一致）；非 0 时只交前 PrivBytes 字节（-reject 的长度不足一项）。拼好的私有数据放在静态区（16 KiB，放在栈上
   与调用者的写表各占一份）：本程序单线程提交。 */
static RKG_VID_SUB_ENC_PRIV g_vpkSub;

static inline NTSTATUS
VpkSubmit (VPK_APP *A, const RKG_VID_SUB_PRIV_VEPU580 *Sp, uint64_t Seq, UINT PrivBytes, UINT CommandLength,
           UINT *PrivateSize)
{
  D3DKMT_SUBMITCOMMAND Sc;

  memcpy (&g_vpkSub.Table, Sp, sizeof (g_vpkSub.Table));
  g_vpkSub.UserSeq = Seq;
  memset (&Sc, 0, sizeof (Sc));
  Sc.Commands = (CommandLength != 0u) ? A->CmdVa : 0u;
  Sc.CommandLength = CommandLength;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = A->hContext;
  Sc.pPrivateDriverData = (VOID *)&g_vpkSub;
  Sc.PrivateDriverDataSize = (PrivBytes != 0u) ? PrivBytes : (UINT)sizeof (g_vpkSub);
  *PrivateSize = Sc.PrivateDriverDataSize;
  return D3DKMTSubmitCommand (&Sc);
}

/* 本步（这一次提交）之前或之后的编码作业计数：取 VIDEO_STATE 的编码段（EncSubmit、EncReject，引擎 2 的计数）。
   Submit 与 Reject 两个字段只汇总解码引擎 0，编码上下文的提交与拒绝不计在那里。 */
static inline void
VpkCounters (VPK_APP *A, VPK_STEP *S, int Before)
{
  rkgpu_video_state St;

  if (VpkVideoState (A, &St, NULL, NULL) == 0) {
    if (Before != 0) {
      S->Have0 = 0;
    } else {
      S->Have1 = 0;
    }
    return;
  }
  if (Before != 0) {
    S->Have0 = 1;
    S->Submit0 = St.EncSubmit;
    S->Reject0 = St.EncReject;
  } else {
    S->Have1 = 1;
    S->Submit1 = St.EncSubmit;
    S->Reject1 = St.EncReject;
  }
}

/* 提交的一半：把提交前的日志读完并记下本步的起点 → （PerFrame 非 0 时）读提交前的计数 → 取下一个用户序号 → 提交 →
   栅栏值加一并向它发出信号。等栅栏与读日志放在完成一半（VpkStepFinish）：两半之间可以先提交另一个上下文的作业。
   D3DKMTSubmitCommand 返回不表示系统已经调用驱动。
   每一步取下一个用户序号（A->Seq 加 1），记在 S->Seq：这一步的结果按它用 0xE0A 取。
   PerFrame 为 0 时不读提交前的计数（两核组每帧不判计数，计数在每次运行前后各读一次）。 */
static inline void
VpkStepSubmit (VPK_APP *A, const RKG_VID_SUB_PRIV_VEPU580 *Sp, UINT PrivBytes, int PerFrame, VPK_STEP *S)
{
  memset (S, 0, sizeof (*S));
  S->CmdLen = VPK_CMD_BYTES;
  VpkStepBegin (A);
  if (PerFrame != 0) {
    VpkCounters (A, S, 1);
  }
  A->Seq++;
  S->Seq = A->Seq;
  S->SubmitNt = VpkSubmit (A, Sp, S->Seq, PrivBytes, S->CmdLen, &S->PrivSize);
  A->StepNt = S->SubmitNt;
  if (S->SubmitNt == 0) {
    A->FenceValue++;
    S->FenceValue = A->FenceValue;
  }
}

/* 完成的一半：提交被受理时等监视栅栏（上限 A->TimeoutMs，即 -Timeout，缺省 5000 ms）→ （PerFrame 非 0 时）从起点
   一块接一块读日志，直到 Want 出现或到上限（本步的日志不截在一块之内：别的模块的行可能先占满一块），再读提交后的
   计数 → 写本步的 Info 行。Want 没有出现时另写一行期望片段与读到的最后一行。
   等这一次提交自己的栅栏，前后计数与日志的归属才不含前一笔。
   PerFrame 为 0 时不读日志、不读计数，也不等 Want：日志留给每次运行前后各读一次，计数留给运行前后的两次
   VIDEO_STATE（两核组里两个上下文交错，这些读数不能归到某一帧）。Info 行的次序与拆开之前相同。 */
static inline void
VpkStepFinish (VPK_APP *A, const char *Name, const char *Want, int PerFrame, VPK_STEP *S)
{
  DWORD Deadline;
  int   Found = 1;

  if (S->SubmitNt == 0) {
    S->FenceOk = VpkFenceWait (A, S->FenceValue, &S->SignalNt, &S->FenceMs);
  }
  if (PerFrame != 0) {
    Deadline = GetTickCount () + A->TimeoutMs;
    for (;;) {
      (void)VpkStepRead (A);
      Found = ((Want == NULL) || (VpkLineFind (A, A->Step, Want, "", 1) != NULL)) ? 1 : 0;
      if (Found != 0) {
        break;
      }
      if ((long)(Deadline - GetTickCount ()) <= 0) {
        break;
      }
      Sleep (VPK_POLL_MS);
    }
    VpkCounters (A, S, 0);
  }
  Info ("%s: submit nt=%s seq %llu priv=%u cmd_len=%u; log: %u byte(s) in %u read(s)%s", Name,
        VpkNtStr (S->SubmitNt), (unsigned long long)S->Seq, S->PrivSize, S->CmdLen, (unsigned)A->StepLen,
        A->StepReads, (PerFrame == 0) ? " (the log is not read per step here; it is read around each run)" :
                      ((Found == 0) ? " (the expected line did not appear)" : ""));
  if (Found == 0) {
    Info ("%s: expected \"%s\"; last line read: %s", Name, Want, VpkOneLine (VpkLastLine (A->Step, A->StepLen)));
  }
  if (S->FenceOk != 0) {
    Info ("%s: completion fence %llu reached in %lu ms", Name, (unsigned long long)S->FenceValue,
          (unsigned long)S->FenceMs);
  }
}

/* 提交一次并把这一步之内写出的日志读进 A->Step（两半依次调用，每帧都判计数与日志）：返回值见 VpkStepSubmit 与
   VpkStepFinish。PrivBytes 的含义同 VpkSubmit（0 = 整个结构）。 */
static inline void
VpkStep (VPK_APP *A, const char *Name, const RKG_VID_SUB_PRIV_VEPU580 *Sp, UINT PrivBytes, const char *Want,
         VPK_STEP *S)
{
  VpkStepSubmit (A, Sp, PrivBytes, 1, S);
  VpkStepFinish (A, Name, Want, 1, S);
}

/* 拒绝计数要等一等才读得到（reference.md 第 3 节）：本步还没有看到加一时，在 A->TimeoutMs 之内每 VPK_POLL_MS
   读一次，直到计数变化或到上限。返回 1 = 恰好加一；加了不止一时返回 0（本步之外还有别的提交被拒，这一笔的
   归属不成立），*Grew 是实际的增量。 */
static inline int
VpkRejectGrew (VPK_APP *A, VPK_STEP *S, uint32_t *Grew)
{
  DWORD Deadline = GetTickCount () + A->TimeoutMs;

  *Grew = 0u;
  for (;;) {
    if ((S->Have0 != 0) && (S->Have1 != 0)) {
      *Grew = (S->Reject1 > S->Reject0) ? (S->Reject1 - S->Reject0) : 0u;
      if (*Grew != 0u) {
        return (*Grew == 1u) ? 1 : 0;
      }
    }
    if ((long)(Deadline - GetTickCount ()) <= 0) {
      return 0;
    }
    Sleep (VPK_POLL_MS);
    S->Have1 = 0;
    VpkCounters (A, S, 0);
    (void)VpkStepRead (A);
  }
}

/* ---- 一次完整的设备建立 ------------------------------------------------------------------------------------------ */

/* 适配器 → 编码节点 → 设备 → 编码上下文 → 分页队列与命令缓冲 → 监视栅栏 → 预留区。任何一步失败时把已经建好的
   部分拆掉并返回 0，Why 写不为 0 的那一步（调用方据此写 SKIP 的原因）。 */
static inline int
VpkUp (VPK_APP *A, const char *LuidArg, char *Why, size_t Cap)
{
  Why[0] = '\0';
  if (VpkAdapterOpen (A, LuidArg, Why, Cap) == 0) {
    return 0;
  }
  if (VpkNodeFind (A, Why, Cap) == 0) {
    return 0;
  }
  if (VpkDeviceCreate (A) != 0) {
    snprintf (Why, Cap, "D3DKMTCreateDevice failed on the adapter");
    return 0;
  }
  if (VpkContextCreate (A) != 0) {
    snprintf (Why, Cap, "the encode context (node %u, unit 3) could not be created", A->Node);
    VpkDown (A);
    return 0;
  }
  if (VpkCmdSetup (A) == 0) {
    snprintf (Why, Cap, "the paging queue or the 64 KiB command buffer could not be created");
    VpkDown (A);
    return 0;
  }
  if (VpkFenceInit (A) == 0) {
    snprintf (Why, Cap, "the monitored fence on the encode context could not be created");
    VpkDown (A);
    return 0;
  }
  if (VpkReservation (A) == 0) {
    snprintf (Why, Cap, "the process reservation is not readable through Escape 0xE02 (it is an admin-level code)");
    VpkDown (A);
    return 0;
  }
  return 1;
}

/* 拆掉栅栏、命令缓冲、上下文与设备。适配器由调用方关（VpkDown 之后还要读它的节点数量）。 */
static inline void
VpkDown (VPK_APP *A)
{
  D3DKMT_DESTROYCONTEXT Dc;
  D3DKMT_DESTROYDEVICE  Dd;

  VpkFenceDone (A);
  VpkCmdTeardown (A);
  if (A->hContext != 0) {
    memset (&Dc, 0, sizeof (Dc));
    Dc.hContext = A->hContext;
    (void)D3DKMTDestroyContext (&Dc);
    A->hContext = 0;
  }
  if (A->hDevice != 0) {
    memset (&Dd, 0, sizeof (Dd));
    Dd.hDevice = A->hDevice;
    (void)D3DKMTDestroyDevice (&Dd);
    A->hDevice = 0;
  }
}

static inline void
VpkAdapterClose (VPK_APP *A)
{
  D3DKMT_CLOSEADAPTER C;

  if (A->hAdapter != 0) {
    memset (&C, 0, sizeof (C));
    C.hAdapter = A->hAdapter;
    (void)D3DKMTCloseAdapter (&C);
    A->hAdapter = 0;
  }
}

#endif /* VPK_LOGIC_ONLY */

#endif /* VENCPROBE_KMT_H */

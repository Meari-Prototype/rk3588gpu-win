// video_valid_calc.h：视频作业校验（VID-ENG-VALID，原在 video_calc.h，S5-11 按节原样搬出）——提交私有数据的长度、条目上限与标了
//   地址的条数（RkgVidSubPrivSize～RkgVidValidIovaCount）；寄存器写表的白名单与地址范围在 video_wtab.h。
//   只计算、不访问硬件；自足：只包含用到的叶子头与前置主题头，可以单独包含。驱动与主机单测照旧经 video_calc.h 取得。
// 文档：VID-ENG-VALID
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu_wddm.h" // RKGPU_VDEC_SERR_BUFEMPTY、RKGPU_VDEC_SERR_COLMV、RKGPU_VDEC_SERR_DETECT、RKGPU_VDEC_SERR_ERRMBS 等
#include "video_seq_calc.h" // 定宽整数（内核态在这里 typedef，用户态经 <stdint.h>）
#include "video_job_calc.h" // 主题 job：RKG_VID_DEC_ERR、RKG_VID_JOB_ERRINFO_WORDS、RKG_VID_JOB_FAULT、RKG_VID_JOB_ST_BUFEMPTY

// ---- 作业校验：提交私有数据的长度、条目上限与标了地址的条数 -----------------------------------------------------
// 一条提交的逐条核对（七步、三个单元的可写表与地址表、原因码与出参）在 video_wtab.h，与用户态的写表库共用一份。本段只
//   放内核提交入口要的三件事：按单元取私有数据的长度与条目上限、按用户态私有数据的长度决定拷多少字节、数标了地址的条数。
//   条目的编码 RKG_VID_REG_ENTRY 与头的字段 RKG_VID_SUB_PRIV 在 rk3588gpu_wddm.h。

// 提交私有数据按单元取长度、条目上限与要拷进队列的字节数。单元 3（VEPU580）是编码核，每帧整套写七段寄存器，用的是
//   大的一份（2048 条的写表 16400 B，再接 8 字节的用户序号，共 16408 B）；单元 6（VEPU121）的私有数据与单元 3 同一份
//   （写表之后接 8 字节的用户序号，16408 B；每帧 184 条，条目上限按校验的 384 收，不用写表能放下的 2048）；单元 8（IEP2）
//   也按这一份 16408 B。单元 1、2、
//   4（VDPU121）、5（rkjpegd）与 7（RGA3，一张写表 48 条）是按 384 条、3088 B 的那一份收（VDPU121 一帧约 107 条、
//   rkjpegd 约 17 条、RGA3 恰 48 条，都在 384 之内）。单元号不认识时（含 0：节点表还没发布，提交路径沿用改动前的长度）
//   按解码的那一份——编码、单元 6 与单元 8 的格式要对应的节点在节点表里才受理，那一支不会走到这里。三个纯函数与
//   rk3588gpu_wddm.h 的结构一一对应，vdec.c 的提交入口（取长度、分配副本）与 ddi.c 的建上下文（报
//   DmaBufferPrivateDataSize）都只查这里，不另写数字。
static __inline uint32_t
RkgVidSubPrivSize (uint32_t Unit)
{
  return ((RkgpuVidIsEncUnit(Unit) != 0u) || (Unit == RKG_VID_SUB_UNIT_IEP2))
             ? RKG_VID_SUB_ENC_PRIV_SIZE : RKG_VID_SUB_PRIV_SIZE;
}

static __inline uint32_t
RkgVidSubMaxEntries (uint32_t Unit)
{
  if (Unit == RKG_VID_SUB_UNIT_VEPU580) {
    return RKG_VID_SUB_MAX_ENTRIES_VEPU580;
  }
  return (Unit == RKG_VID_SUB_UNIT_VEPU121) ? RKG_VID_SUB_MAX_ENTRIES_VEPU121 : RKG_VID_SUB_MAX_ENTRIES;
}

// 提交私有数据长度的判定结果：区分受理、无用户态私有数据、缓冲容量不足与用户态私有数据长度不合法。
#define RKG_VID_SUB_LEN_OK     0u   // 长度合法，按 CopySize 复制写表（包含用户序号时 HasUserSeq 为 1）
#define RKG_VID_SUB_LEN_EMPTY  1u   // DmaBufferUmdPrivateDataSize 为 0（无用户态私有数据）
#define RKG_VID_SUB_LEN_BUF    2u   // 整块缓冲 DmaBufferPrivateDataSize 小于用户态私有数据长度
#define RKG_VID_SUB_LEN_SIZE   3u   // 用户态私有数据长度不等于本单元允许的长度

typedef struct _RKG_VID_SUB_PRIV_PLAN {
  uint32_t Reason;       // RKG_VID_SUB_LEN_*
  uint32_t CopySize;     // 要复制进队列副本的字节数；拒绝时为 0
  uint32_t HasUserSeq;   // 1 = 尾部包含 8 字节用户序号（解码 3096 字节，编码与 IEP2 16408 字节）；0 = 不包含
  uint32_t UserSeqOff;   // 用户序号在副本中的字节偏移；HasUserSeq 为 0 时为 0
} RKG_VID_SUB_PRIV_PLAN;

// 判定提交私有数据长度并计算副本大小与用户序号位置；任意 IRQL 无锁纯函数；返回 CopySize，Out 非空时写入完整判定结果。
//   解码单元（单元 1、2、4、5）受理 3088 字节（无用户序号）与 3096 字节（含 8 字节用户序号）两种长度；
//   编码单元与 IEP2（单元 3、6、8）仅受理 16408 字节；RGA3（单元 7）与未知单元仅受理 3088 字节；其余长度一律拒绝。
static __inline uint32_t
RkgVidSubPrivPlan (uint32_t Unit, uint32_t UmdSize, uint32_t BufSize, RKG_VID_SUB_PRIV_PLAN *Out)
{
  RKG_VID_SUB_PRIV_PLAN P;

  P.Reason = RKG_VID_SUB_LEN_OK;
  P.CopySize = 0u;
  P.HasUserSeq = 0u;
  P.UserSeqOff = 0u;
  if (UmdSize == 0u) {
    P.Reason = RKG_VID_SUB_LEN_EMPTY;
  } else if (BufSize < UmdSize) {
    P.Reason = RKG_VID_SUB_LEN_BUF;
  } else if (RkgpuVidIsDecUnit(Unit) != 0u) {
    if (UmdSize == RKG_VID_SUB_PRIV_SIZE) {
      P.CopySize = RKG_VID_SUB_PRIV_SIZE;
    } else if (UmdSize == RKG_VID_SUB_DEC_PRIV_SIZE) {
      P.CopySize = RKG_VID_SUB_DEC_PRIV_SIZE;
      P.HasUserSeq = 1u;
      P.UserSeqOff = RKG_VID_SUB_PRIV_SIZE;
    } else {
      P.Reason = RKG_VID_SUB_LEN_SIZE;
    }
  } else if ((RkgpuVidIsEncUnit(Unit) != 0u) || (Unit == RKG_VID_SUB_UNIT_IEP2)) {
    if (UmdSize == RKG_VID_SUB_ENC_PRIV_SIZE) {
      P.CopySize = RKG_VID_SUB_ENC_PRIV_SIZE;
      P.HasUserSeq = 1u;
      P.UserSeqOff = RKG_VID_SUB_PRIV_SIZE_VEPU580;
    } else {
      P.Reason = RKG_VID_SUB_LEN_SIZE;
    }
  } else {
    if (UmdSize == RKG_VID_SUB_PRIV_SIZE) {
      P.CopySize = RKG_VID_SUB_PRIV_SIZE;
    } else {
      P.Reason = RKG_VID_SUB_LEN_SIZE;
    }
  }
  if (Out != NULL) {
    *Out = P;
  }
  return P.CopySize;
}

// 返回提交私有数据长度判定的原因说明串（英文，供内核日志输出）；任意 IRQL 无锁纯函数。
static __inline const char *
RkgVidSubPrivReasonName (uint32_t Reason)
{
  switch (Reason) {
  case RKG_VID_SUB_LEN_OK:    return "ok";
  case RKG_VID_SUB_LEN_EMPTY: return "umd private data length is 0";
  case RKG_VID_SUB_LEN_BUF:   return "umd private data length exceeds buffer length";
  default:                    return "invalid umd private data length";
  }
}

// 返回本单元允许的提交私有数据长度说明串（英文，供拒绝日志输出期望长度）；任意 IRQL 无锁纯函数。
static __inline const char *
RkgVidSubPrivWantText (uint32_t Unit)
{
  if (RkgpuVidIsDecUnit(Unit) != 0u) {
    return "3088- or 3096-byte";
  }
  if ((RkgpuVidIsEncUnit(Unit) != 0u) || (Unit == RKG_VID_SUB_UNIT_IEP2)) {
    return "16408-byte";
  }
  return "3088-byte";
}

// 计算提交入口应复制的写表副本字节数；任意 IRQL 无锁纯函数；合法时返回要复制的字节数，拒绝时返回 0。
static __inline uint32_t
RkgVidSubCopySize (uint32_t Unit, uint32_t UmdSize, uint32_t BufSize)
{
  return RkgVidSubPrivPlan(Unit, UmdSize, BufSize, NULL);
}

// 判定解码作业结束时是否写入结果环并生成结果项；任意 IRQL 无锁纯函数；
//   返回 1 表示应将 Out 写入本解码上下文的结果环，0 表示不写环（未携带用户序号或 UserSeq 为 0）。
//   当 HasFault 非 0 时（DPC 已判定页错误或 IOMMU 总线错，随后由清队列或超时路径完成），判定固定记为 RKG_VID_JOB_FAULT，
//   状态读数取 DPC 记录的 FaultStatus 与 FaultMmu（ReadOk = 1）。
static __inline uint32_t
RkgVidDecResultBuild (uint32_t HasUserSeq, uint64_t UserSeq, uint32_t Fence, uint32_t HasFault, uint32_t Verdict,
                      uint32_t Read, const uint32_t *IsrStatus, uint32_t FaultStatus, uint32_t FaultMmu,
                      rkgpu_video_dec_result *Out)
{
  if ((HasUserSeq == 0u) || (UserSeq == 0ull)) {
    return 0u;
  }
  if (HasFault != 0u) {
    RkgpuVdecResultFill(Out, Fence, RKG_VID_JOB_FAULT, 1u, FaultStatus, FaultMmu);
  } else if ((Read != 0u) && (IsrStatus != NULL)) {
    RkgpuVdecResultFill(Out, Fence, Verdict, 1u, *IsrStatus, 0u);
  } else {
    RkgpuVdecResultFill(Out, Fence, Verdict, 0u, 0u, 0u);
  }
  return 1u;
}

// 解码核出错状态字是否读到：视频不在运行或窗口没有映射时 vidDecErrSnap 一笔不读，七个原值全填 0xFFFFFFFF。
//   返回 1 = 读到；任意 IRQL 无锁纯函数
static __inline uint32_t
RkgVidDecErrRead (const RKG_VID_DEC_ERR *E)
{
  uint32_t I;

  if (E == NULL) {
    return 0u;
  }
  for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
    if (E->Raw[I] != 0xFFFFFFFFu) {
      return 1u;
    }
  }
  return 0u;
}

// 把解码核的出错状态字与判定所用的 0x380 读数归成 RKGPU_VDEC_SERR_* 位（含义与出处见 rk3588gpu_wddm.h）。
//   没有读到时返回 0。任意 IRQL 无锁纯函数
static __inline uint32_t
RkgVidDecStreamErr (const RKG_VID_DEC_ERR *E, uint32_t Sta)
{
  uint32_t Bits = 0u;

  if (RkgVidDecErrRead(E) == 0u) {
    return 0u;
  }
  if (E->FrameError != 0u) {
    Bits |= RKGPU_VDEC_SERR_FRAME;
  }
  if (E->StrmdDetect != 0u) {
    Bits |= RKGPU_VDEC_SERR_DETECT;
  }
  if (E->StrmdStatus != 0u) {
    Bits |= RKGPU_VDEC_SERR_STRMD;
  }
  if (E->ColmvRefIdx != 0u) {
    Bits |= RKGPU_VDEC_SERR_COLMV;
  }
  if ((Sta & RKG_VID_JOB_ST_BUFEMPTY) != 0u) {
    Bits |= RKGPU_VDEC_SERR_BUFEMPTY;
  }
  if (E->ErrMbCount != 0u) {
    Bits |= RKGPU_VDEC_SERR_ERRMBS;
  }
  return Bits;
}

// 把作业锁存的码流错误写进结果项（RkgVidDecResultBuild 之后调用）。只在作业有解码核读数（HaveErr 非 0）、结果项来自
//   硬件判定（ReadOk 为 1）且不是页错误时写；其余情形三个字段保持 0。任意 IRQL 无锁纯函数
static __inline void
RkgVidDecResultErrSet (rkgpu_video_dec_result *Out, uint32_t HaveErr, uint32_t StreamErr, uint32_t ErrMbs)
{
  if ((Out == NULL) || (HaveErr == 0u) || (Out->ReadOk == 0u) || (Out->Verdict == RKG_VID_JOB_FAULT)) {
    return;
  }
  Out->ErrRead = 1u;
  Out->StreamErr = StreamErr;
  Out->ErrMbs = ErrMbs;
}

// 通过校验的提交里标了地址的条数：提交通过那一行日志的第四个字段。越界的条目数按本单元的
//   条目上限读，只为不越界（越界的提交在校验的第 2 步就被拒，不会走到写日志这一步）。上限由调用者给
//   （RkgVidSubMaxEntries：单元 1、2、4、5、6、7 是 384，单元 3 是 2048）：队列副本按本单元的长度分配，读满上限之外的条目不合法
static __inline uint32_t
RkgVidValidIovaCountMax (const RKG_VID_SUB_PRIV *Priv, uint32_t MaxEntries)
{
  uint32_t Count;
  uint32_t N = 0u;
  uint32_t I;

  if (Priv == NULL) {
    return 0u;
  }
  Count = Priv->Count;
  if (Count > MaxEntries) {
    Count = MaxEntries;
  }
  for (I = 0u; I < Count; I++) {
    if ((Priv->Entry[I].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      N++;
    }
  }
  return N;
}

// 解码单元（条目上限 384）的同一计数：单测与解码的调用点用它，行为与加编码单元之前相同
static __inline uint32_t
RkgVidValidIovaCount (const RKG_VID_SUB_PRIV *Priv)
{
  return RkgVidValidIovaCountMax(Priv, RKG_VID_SUB_MAX_ENTRIES);
}

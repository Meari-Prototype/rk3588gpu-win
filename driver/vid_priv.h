// vid_priv.h：vdec 一族（vdec.c、vid_resring.c、vid_mcore.c、vid_reset.c）之间的私有原型与宏（VID-ENG-JOB）——作业路径、
//   两核分派、结果环与复位之间的跨文件调用，以及作业标志 RKG_VID_JOB_F_NOEXEC / _REJECT / _FAULT 与下电等复位工作项的
//   轮数。只给 vdec 一族与主机单测包含；与单元文件共用的类型与入口在 video_eng.h（本头带入）。本头不包含 render.h：
//   形参里的上下文写 struct _RKG_CONTEXT *（与 PRKG_CONTEXT 同型），需要 render.h 的 .c 自己包含。
// 文档：VID-ENG-JOB、VID-ENG-MCORE、VID-ENG-RST、VID-MMU-PF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_eng.h"   // 作业结构、引擎描述与日志表的类型；vdec 一族给单元文件的入口

struct _RKG_CONTEXT;
struct _RKG_PROCESS;

// 不执行，只按序报完成：空提交、校验拒绝、进程没有影子目录。系统按提交栅栏号等完成通知，不入队会使该进程的等待
//   永不结束；"按序"指它必须等前面的作业都完成之后才报，否则节点 1 的完成号会倒退。
#define RKG_VID_JOB_F_NOEXEC   0x1u
// 带这条标志的 NOEXEC 是拒绝（原因行已经写过）：校验拒绝、没有影子目录，以及整卡复位期间登记的延迟完成。完成行的
//   判定名写 fail：这一帧没有执行，写 done 会让读日志的人以为它解码成功
#define RKG_VID_JOB_F_REJECT   0x2u
// 这个作业已经判过故障（页错误或总线错）：它留在队首等复位，迟到的完成位不许把它报成完成、不许它出队
#define RKG_VID_JOB_F_FAULT    0x4u

// 下电等"复位工作项"归零的轮数：每轮 1 ms（PASSIVE 下睡 1 ms 比空转省一个处理器）
#define RKG_VID_RST_WAIT_ROUNDS    50ul

// ---- vdec 一族之间的跨文件调用（定义处见各组的文件名；签名照定义抄） ----
// vdec.c
BOOLEAN vidEngBroken (PGPU_DEVICE Dev, uint32_t EngIx);
const RKG_VID_ENG_DESC *vidEngDescOf (uint32_t EngIx);
VOID vidEngMarkBroken (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D);
BOOLEAN vidEngRunning (PGPU_DEVICE Dev, uint32_t EngIx);
VOID vidJobDump (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_JOB *J, PCSTR Why);
VOID vidJobFinish (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J, uint32_t Verdict, const RKG_VID_DEC_ERR *Err,
                   uint32_t Read, const uint32_t *IsrStatus);
VOID vidJobPump (PGPU_DEVICE Dev, uint32_t EngIx);
BOOLEAN vidJobTmoEng (const RKG_VID_ENG_DESC *D);
// vid_resring.c
ULONG64 vidResContextSeq (PGPU_DEVICE Dev, struct _RKG_CONTEXT *Ctx, uint32_t Kind);
// vid_mcore.c
BOOLEAN vidJobAnswerPreempt (PGPU_DEVICE Dev, uint32_t EngIx);
VOID vidJobFinishMc (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J, uint32_t Verdict);
VOID vidMcCntStart (PGPU_DEVICE Dev, uint32_t EngIx);
BOOLEAN vidMcEnginesOf (PGPU_DEVICE Dev, uint32_t NodeOrdinal, uint32_t EngIx, uint32_t *MasterEng,
                        uint32_t *SecondEng);
VOID vidMcOrderDrop (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J);
VOID vidMcPreemptDropLog (uint32_t Node, uint32_t Fence, uint32_t First, uint32_t Last);
uint32_t vidMcSubmit (PGPU_DEVICE Dev, uint32_t NodeOrdinal, uint32_t MasterEng, RKG_VID_JOB *J);
VOID vidMcSubmitAbort (PGPU_DEVICE Dev, uint32_t NodeOrdinal, RKG_VID_JOB *J);
// vid_reset.c
BOOLEAN vidJobQueueClear (PGPU_DEVICE Dev, uint32_t EngIx);
VOID vidJobTmoReadout (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_JOB *J, uint32_t Status, uint32_t FailBits);
VOID vidPfReport (PGPU_DEVICE Dev, uint32_t EngIx);
VOID vidPfScene (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                 uint32_t Status);
VOID vidRstArm (PGPU_DEVICE Dev, uint32_t EngIx, ULONG64 T0);
VOID vidRstDisarm (PGPU_DEVICE Dev, uint32_t EngIx);
VOID vidRstPrepare (PGPU_DEVICE Dev, uint32_t EngIx);
VOID vidRstRequest (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Why);

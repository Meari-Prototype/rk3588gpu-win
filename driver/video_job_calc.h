// video_job_calc.h：视频单元的作业执行与完成、vdec0 的作业描述（原在 video_calc.h，S5-11 按节原样搬出）——启动序列的逐笔生成、
//   完成判定与启动前的五道判定，vdec0 的作业描述、错误解码与日志行（RkgVidJobSteps～RkgVidJobDumpLine，含
//   RkgVidDecErrDecode、RkgVidTxtStr/TxtNum、RkgVidPurgeStartPlan）。
//   只计算、不访问硬件；自足：只包含用到的叶子头与前置主题头，可以单独包含。驱动与主机单测照旧经 video_calc.h 取得。
// 文档：VID-ENG-JOB
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu_wddm.h" // RKG_VID_REG_ENTRY
#include "video_seq_calc.h" // 定宽整数（内核态在这里 typedef，用户态经 <stdint.h>）
#include "rk_iommu_v2.h"    // RKG_VID_MMU_INT_BOTH

// ---- 作业执行与完成：启动序列的逐笔生成、完成判定与启动前的五道判定 ----------------------------------------------
// 按 docs\video\engine\jobs\{design,reference}.md：视频单元没有命令处理器，作业由内核直接写寄存器启动。三个引擎（vdec0、
//   AV1、编码核 0）的启动序列同形：第一段切换本进程的页目录（失败时第二段一笔都不写）；第二段是固定笔 → 各地址高半写 0
//   （只有 AV1）→ 用户条目 → 内存屏障 → 启动位，启动位永远是最后一笔，它之前必有一笔屏障。完成判定是同一套规则。
//   按引擎不同的只有数据，放在每个引擎一份的作业描述 RKG_VID_JOB_DESC 里：固定笔、要写 0 的地址高半、用户条目的窗口
//   前缀、启动位、结束作业的位、就绪位、错误掩码与硬件超时位。逐笔生成、判定与补写都只有一份，以描述为参数。
//   vdec0 的描述在本节（RkgVidJobVdec0），AV1 的在 video_av1_calc.h（RkgVidJobAv1），编码核 0 的在 video_venc_calc.h
//   （RkgVidJobVenc）。
//   ISR 只搬读数（读状态寄存器、清源、读 IOMMU 的故障寄存器、排 DPC），完成判定与启动下一个作业都在 DPC。
//   本段只算：不写寄存器、不写日志、不分配内存。

// 一笔启动写：Kind 为 0 时是写寄存器（Off 是窗口偏移、Val 是写值），为 1 时是内存屏障（Off、Val 无意义），
//   为 2 时是延时（Val 是微秒数，Off 无意义），为 3 时是跳过笔（Off、Val 是那一条用户条目的窗口偏移与值，不写）。
//   延时只出现在编码核 0 的启动步骤里：厂商在 0x014 ← 2 之后等 5 µs 再写 0x014 ← 0，这两笔之间不能插别的寄存器写。
//   跳过笔只出现在用户条目一段：描述的 StartUserReg 指明的那个寄存器同时带启动位，它的用户值并进最后的启动笔写出，
//   按条目原位写一次就可能提前启动单元
#define RKG_VID_JOB_ST_WRITE      0u
#define RKG_VID_JOB_ST_BARRIER    1u
#define RKG_VID_JOB_ST_DELAY      2u
#define RKG_VID_JOB_ST_SKIP       3u

typedef struct _RKG_VID_JOB_STEP {
  uint32_t Kind;    // RKG_VID_JOB_ST_*
  uint32_t Off;     // 窗口偏移：vdec0 是 0x100 + 单元内的寄存器号，AV1 与编码核 0 就是寄存器号；延时与屏障不用
  uint32_t Val;     // 写值（延时时是微秒数）
} RKG_VID_JOB_STEP;

// 一个引擎的作业描述。第二段的笔序：Fixed[0..FixedCount) → 对 HighOf 的每一项写 (HighOf[i] − 4) ← 0 → 用户条目
//   （窗口偏移 = UserBase + 条目的 Reg）→ 屏障 → StartOff ← StartVal。
//   启动寄存器取用户值（StartUserReg 不是 RKG_VID_JOB_NO_USER_START）：Reg 等于它的每一条用户条目生成为跳过笔（笔数
//   不变，笔号与下标仍一一对应），启动笔写 (最后一条这样的条目的值 & StartUserMask) | StartVal；没有这样的条目时写
//   StartVal。照厂商：mpp_write_req 跳过带启动位的那个寄存器，run 的最后写 reg[en] | START。
//   作业后补软复位（AfterResetIfClear 非 0）：判定为完成、且状态读数与它相与为 0 时，启动下一个作业之前由引擎描述的
//   软复位入口复位一次单元（RkgVidJobAfterReset 判；厂商 rkjpegd 的 jpgdec_finish 在 soft_rest_rdy 为 0 时补软复位）。
//   判定只看 ISR 交来的状态寄存器读数与 IOMMU 的故障位：先页错误；读数与 EndMask 相与为 0 时这一批位不结束作业；
//   就绪位 DoneBit 置起且错误掩码 ErrMask 内没有位时为完成；其余一律失败，其中 TimeoutBit 置起的单列为硬件超时
typedef struct _RKG_VID_JOB_DESC {
  const RKG_VID_JOB_STEP *Fixed;        // 第二段开头的固定笔
  uint32_t                FixedCount;
  const uint16_t         *HighOf;       // 地址表（低半的偏移）：每项的高半在固定笔之后写 0；NULL = 没有这一组
  uint32_t                HighCount;
  uint32_t                UserBase;     // 用户条目的窗口前缀：vdec0 的 function 段在 0x100，AV1 与编码核 0 为 0
  uint32_t                StartOff;     // 启动位的窗口偏移
  uint32_t                StartVal;     // 启动位的写值
  uint32_t                EndMask;      // 结束作业的位
  uint32_t                DoneBit;      // 就绪位
  uint32_t                ErrMask;      // 错误掩码（含硬件超时位）
  uint32_t                TimeoutBit;   // 硬件超时位
  // 失败作业补写写表的限次：前这么多个失败的作业补写整张写表，之后只计数（RkgVidJobDumpFull 判）。解码两个引擎的
  //   一张写表 174 笔（22 行），限 16 个；编码核 0 的一张写表 1351 笔（169 行，可写区段 1341 条加固定段与启动位），
  //   16 个要 2704 行，因此限 2 个（338 行），与解码的 16 × 22 = 352 行相当
  uint32_t                DumpFirst;
  uint32_t                StartUserReg;      // 带启动位、取用户值的寄存器（单元内偏移）；RKG_VID_JOB_NO_USER_START = 没有
  uint32_t                StartUserMask;     // 用户值里可以并进启动笔的位
  uint32_t                AfterResetIfClear; // 完成时这些位全为 0 就补一次软复位；0 = 不补
} RKG_VID_JOB_DESC;

#define RKG_VID_JOB_DUMP_FIRST_DEC   16u   // vdec0 与 AV1 的作业描述填的补写限次
#define RKG_VID_JOB_DUMP_FIRST_VENC  2u    // 编码核 0 的作业描述填的补写限次
// StartUserReg 的"没有"：条目的 Reg 按 0xFFFC 取低位之后比较，永远等不到 0xFFFF
#define RKG_VID_JOB_NO_USER_START    0xFFFFu

// 第二段的笔数（页目录切换不在其中）：固定笔 + 高半 + Count 笔用户条目 + 屏障 + 启动位。启动寄存器的用户条目生成
//   跳过笔，不减笔数
static __inline uint32_t
RkgVidJobSteps (const RKG_VID_JOB_DESC *D, uint32_t Count)
{
  return D->FixedCount + D->HighCount + Count + 2u;
}

// 用户条目是不是启动寄存器的那一条（是则生成跳过笔）
static __inline uint32_t
RkgVidJobIsStartUser (const RKG_VID_JOB_DESC *D, const RKG_VID_REG_ENTRY *E)
{
  return ((uint32_t)(E->Reg & 0xFFFCu) == D->StartUserReg) ? 1u : 0u;
}

// 启动笔的写值：有启动寄存器的用户条目时取最后一条的值（与按次序逐条写的语义一致，后写的覆盖先写的）& StartUserMask，
//   再并上 StartVal；没有时就是 StartVal。一次作业只在生成启动笔时扫一遍条目
static __inline uint32_t
RkgVidJobStartValue (const RKG_VID_JOB_DESC *D, const RKG_VID_REG_ENTRY *Ent, uint32_t Count)
{
  uint32_t I = Count;

  while (I != 0u) {
    I--;
    if (RkgVidJobIsStartUser(D, &Ent[I]) != 0u) {
      return (Ent[I].Value & D->StartUserMask) | D->StartVal;
    }
  }
  return D->StartVal;
}

// 判定为完成之后要不要在启动下一个作业之前补一次软复位：AfterResetIfClear 非 0、且状态读数在这些位上全为 0 时返回 1。
//   rkjpegd 的位是 bit14 soft_rest_rdy：为 0 说明上一帧的软复位没有完成，厂商在 jpgdec_finish 里补一次
static __inline uint32_t
RkgVidJobAfterReset (const RKG_VID_JOB_DESC *D, uint32_t Status)
{
  return ((D->AfterResetIfClear != 0u) && ((Status & D->AfterResetIfClear) == 0u)) ? 1u : 0u;
}

// 生成第 Index 笔。返回 1 = 有这一笔并填进 Out，0 = 越界（Index 不小于 RkgVidJobSteps）。Ent 是用户条目数组，Count
//   是条目数（条目的 Reg 已由校验保证是 4 的倍数、在本单元的可写表里）。调用顺序即写入顺序。调用前提：本进程的页目录
//   已经切换好
static __inline uint32_t
RkgVidJobStep (const RKG_VID_JOB_DESC *D, uint32_t Index, const RKG_VID_REG_ENTRY *Ent, uint32_t Count,
               RKG_VID_JOB_STEP *Out)
{
  RKG_VID_JOB_STEP S;
  uint32_t         User = D->FixedCount + D->HighCount;

  if (Index >= RkgVidJobSteps(D, Count)) {
    return 0u;
  }
  if (Index < D->FixedCount) {
    S = D->Fixed[Index];
  } else if (Index < User) {
    S.Kind = RKG_VID_JOB_ST_WRITE;
    S.Off = (uint32_t)D->HighOf[Index - D->FixedCount] - 4u;   // 64 位地址的高半：VSI 的 IOVA 是 32 位，写 0
    S.Val = 0u;
  } else if (Index < User + Count) {
    // 启动寄存器的用户条目：笔号不变，只是不写（它的值并进启动笔）
    S.Kind = (RkgVidJobIsStartUser(D, &Ent[Index - User]) != 0u) ? RKG_VID_JOB_ST_SKIP : RKG_VID_JOB_ST_WRITE;
    S.Off = D->UserBase + (uint32_t)(Ent[Index - User].Reg & 0xFFFCu);
    S.Val = Ent[Index - User].Value;
  } else if (Index == User + Count) {
    S.Kind = RKG_VID_JOB_ST_BARRIER;                            // 启动位之前必须把前面的写出去
    S.Off = 0u;
    S.Val = 0u;
  } else {
    S.Kind = RKG_VID_JOB_ST_WRITE;
    S.Off = D->StartOff;
    S.Val = RkgVidJobStartValue(D, Ent, Count);
  }
  if (Out != NULL) {
    *Out = S;
  }
  return 1u;
}

// 两组 INT_STATUS 里与作业有关的两位（RKG_VID_MMU_INT_PAGE / RKG_VID_MMU_INT_BUS）；AV1 的 VSI 三个状态位任一置起时
//   调用者同样传这两位
#define RKG_VID_JOB_MMU_FAULT     RKG_VID_MMU_INT_BOTH

// 判定结果
#define RKG_VID_JOB_NONE          0u   // 这一批位不结束作业（读数与 EndMask 相与为 0）：作业继续跑
#define RKG_VID_JOB_DONE          1u   // 完成：上报 DMA_COMPLETED，启动下一个
#define RKG_VID_JOB_FAIL          2u   // 失败：上报完成，写 E 行，复位视频引擎
#define RKG_VID_JOB_TIMEOUT       3u   // 硬件超时：与失败同一处理，日志写出是超时
#define RKG_VID_JOB_FAULT         4u   // IOMMU 有页错误或总线错：按视频页错误处理
#define RKG_VID_JOB_VERDICT_COUNT 5u

typedef struct _RKG_VID_JOB_JUDGE {
  uint32_t Verdict;    // RKG_VID_JOB_*
  uint32_t Watched;    // 读数与 EndMask 相与
  uint32_t FailBits;   // 读数与 ErrMask 相与（日志写出哪几位置起）
  uint32_t DoneAlso;   // 1 = 就绪位置起（与错误位或页错误同时置起时：先报完成，再按故障处理）
} RKG_VID_JOB_JUDGE;

// 完成判定：输入是 ISR 搬进待处理位的状态寄存器读数与 IOMMU 的故障位，返回判定并填 Out（可为 NULL）。
//   次序：页错误 → 不结束作业 → 完成（就绪且没有错误位）→ 硬件超时 → 失败。页错误排在最前：单元已经读到不该读的地址，
//   之后无论它有没有报就绪都要先复位。依据：主线在中断里只要就绪位置起就完成、否则失败
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1460-1476]
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:423-438]；厂商内核在中断之后
//   无条件结束作业，读数与错误掩码相交时另请求复位
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:650-717]。
//   两家都没有"中断之后继续等"，vdec0 与 AV1 的 EndMask 因此取全部位。编码核 0 的厂商中断只在帧完成位或错误位置起时
//   结束作业，片完成等其余位不结束 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1766-1796]，
//   它的 EndMask 是这两类位
static __inline uint32_t
RkgVidJobJudge (const RKG_VID_JOB_DESC *D, uint32_t Status, uint32_t FaultBits, RKG_VID_JOB_JUDGE *Out)
{
  RKG_VID_JOB_JUDGE J;

  J.Watched = Status & D->EndMask;
  J.FailBits = Status & D->ErrMask;
  J.DoneAlso = ((Status & D->DoneBit) != 0u) ? 1u : 0u;
  if ((FaultBits & RKG_VID_JOB_MMU_FAULT) != 0u) {
    J.Verdict = RKG_VID_JOB_FAULT;
  } else if (J.Watched == 0u) {
    J.Verdict = RKG_VID_JOB_NONE;
  } else if ((J.DoneAlso != 0u) && (J.FailBits == 0u)) {
    J.Verdict = RKG_VID_JOB_DONE;
  } else if ((Status & D->TimeoutBit) != 0u) {
    J.Verdict = RKG_VID_JOB_TIMEOUT;
  } else {
    J.Verdict = RKG_VID_JOB_FAIL;
  }
  if (Out != NULL) {
    *Out = J;
  }
  return J.Verdict;
}

// ---- vdec0 的作业描述 --------------------------------------------------------------------------------------------
// 第二段：0x02C ← 0x01000062 → 0x380 ← 0（清上一个作业留下的状态位）→ 三笔 cache 尺寸 0x13 → 三笔清 cache 1 →
//   用户条目 → 屏障 → 0x028 ← 1。寄存器号是单元内的字节偏移，窗口偏移 = 0x100 + 寄存器号（vdec0 的 function 段从窗口
//   0x100 起）。两组 IOMMU 的页目录切换不在这张表里：它要进停顿、轮询与读回核对，由 RkgVidMmuSwitchRun 在这之前执行。
#define RKG_VID_JOB_REG_START     0x028u    // 启动位：写 1 单元立即开始按现有寄存器解码
#define RKG_VID_JOB_REG_IRQ_EN    0x02Cu    // 中断屏蔽、时钟门控、硬件超时、缓冲空与像素范围检测的使能
#define RKG_VID_JOB_REG_STATUS    0x380u    // 状态寄存器：启动前写 0，清上一个作业留下的状态位（ISR 也读它）
#define RKG_VID_JOB_WIN           0x100u    // function 段在窗口里的起点

// 0x02C 的写值 0x01000062：bit1 dec_clkgate_e（时钟门控）、bit5 dec_timeout_e（硬件超时）、bit6 buf_empty_en（缓冲空
//   状态）、bit24 pix_range_detection_e（像素范围检测）；bit4 dec_irq_dis 为 0，中断不屏蔽
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-regs.h]。三种格式
//   MPP 都置 bit1 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:480]
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1044]
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:794]，统计设置置 bit24
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:177]；主线同样置 bit1、5、6、24
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:235-238]。
//   0x380 写 0 = 清上一个作业留下的状态位；0x380 是状态寄存器，没有使能位，写非 0 可能直接置起错误位
#define RKG_VID_JOB_IRQ_EN        0x01000062u
#define RKG_VID_JOB_STATUS_CLR    0x00000000u

// 三组 cache 寄存器：尺寸（单元内 0x51C、0x55C、0x59C）写 0x13，清 cache（0x510、0x550、0x590）写 1。
//   0x13 = 允许可缓存访问 + 允许读时分配 + 64 字节行
#define RKG_VID_JOB_CACHE_GROUPS  3u
#define RKG_VID_JOB_CACHE_SIZE    0x00000013u
#define RKG_VID_JOB_CACHE_CLEAR   0x00000001u

// 启动位的写值：只写 1（bit0）
#define RKG_VID_JOB_START_VAL     0x00000001u

// 固定的前 8 笔（用户条目从第 8 笔起）
#define RKG_VID_JOB_FIXED         8u

static const RKG_VID_JOB_STEP RkgVidJobVdec0Fixed[RKG_VID_JOB_FIXED] = {
  { RKG_VID_JOB_ST_WRITE, RKG_VID_JOB_WIN + RKG_VID_JOB_REG_IRQ_EN, RKG_VID_JOB_IRQ_EN },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_JOB_WIN + RKG_VID_JOB_REG_STATUS, RKG_VID_JOB_STATUS_CLR },
  { RKG_VID_JOB_ST_WRITE, 0x61Cu, RKG_VID_JOB_CACHE_SIZE },     // cache 尺寸 0x51C、0x55C、0x59C
  { RKG_VID_JOB_ST_WRITE, 0x65Cu, RKG_VID_JOB_CACHE_SIZE },
  { RKG_VID_JOB_ST_WRITE, 0x69Cu, RKG_VID_JOB_CACHE_SIZE },
  { RKG_VID_JOB_ST_WRITE, 0x610u, RKG_VID_JOB_CACHE_CLEAR },    // 清 cache 0x510、0x550、0x590
  { RKG_VID_JOB_ST_WRITE, 0x650u, RKG_VID_JOB_CACHE_CLEAR },
  { RKG_VID_JOB_ST_WRITE, 0x690u, RKG_VID_JOB_CACHE_CLEAR },
};

// 0x380 的位。位序是厂商驱动的 RKVDEC2_INT_*（bit0 中断、bit1 中断原状态、bit2 就绪、bit3 总线错、bit4 错误、bit5 超时、
//   bit6 缓冲空、bit7 colmv 参考错、bit8 cabac 结束、bit9 软复位就绪）
#define RKG_VID_JOB_ST_DONE       0x00000004u   // bit2 就绪：解码完成
#define RKG_VID_JOB_ST_BUS        0x00000008u   // bit3 总线错
#define RKG_VID_JOB_ST_ERROR      0x00000010u   // bit4 错误
#define RKG_VID_JOB_ST_TIMEOUT    0x00000020u   // bit5 硬件超时
#define RKG_VID_JOB_ST_BUFEMPTY   0x00000040u   // bit6 缓冲空：不在错误掩码里（MPP 用户态把它当作帧错误，见 jobs/design.md）
#define RKG_VID_JOB_ST_COLMVERR   0x00000080u   // bit7 colmv 参考错
#define RKG_VID_JOB_ST_CABACEND   0x00000100u   // bit8 cabac 结束
#define RKG_VID_JOB_ST_SOFTRDY    0x00000200u   // bit9 软复位就绪：与作业无关，复位流程用它
#define RKG_VID_JOB_ST_FAIL       (RKG_VID_JOB_ST_BUS | RKG_VID_JOB_ST_ERROR | RKG_VID_JOB_ST_COLMVERR)

static const RKG_VID_JOB_DESC RkgVidJobVdec0 = {
  RkgVidJobVdec0Fixed, RKG_VID_JOB_FIXED, NULL, 0u, RKG_VID_JOB_WIN,
  RKG_VID_JOB_WIN + RKG_VID_JOB_REG_START, RKG_VID_JOB_START_VAL,
  0xFFFFFFFFu, RKG_VID_JOB_ST_DONE, RKG_VID_JOB_ST_FAIL | RKG_VID_JOB_ST_TIMEOUT, RKG_VID_JOB_ST_TIMEOUT,
  RKG_VID_JOB_DUMP_FIRST_DEC,
  RKG_VID_JOB_NO_USER_START, 0u, 0u,     // 启动位 0x028 不在可写表里，没有用户值；作业后不补软复位
};

// 解码核在 0x380 之后的七个状态字：reg225～reg231
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h]。完成判定只看 0x380；这七个字只进作业的
//   失败行与完成行，用来定位码流解析在哪个宏块出错、这一帧解过几个片。作业结束、下一个作业启动之前由 DPC 读，只读：
//   厂商用户态在启动前登记读回 reg224 起的状态字，作业结束后由内核驱动读回，再用其中的 reg225～reg227 判硬件出错
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:878-886]
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:930-935]。
//     0x384 reg225：bit0 all_frame_error_flag（整帧出错），bit1 strmd_detect_error_flag（码流解析单元检测到错误）
//     0x388 reg226：[27:0] strmd_error_status（码流解析单元的出错状态）
//     0x38C reg227：[3:0] colmv_error_ref_picidx（colmv 出错的参考序号）
//     0x390 reg228：[11:0] cabac_error_ctu_offset_x、[27:16] cabac_error_ctu_offset_y（出错宏块的列与行）
//     0x394 reg229：SAO 写出的位置（H.264 没有 SAO，照原值打印）
//     0x398 reg230：[24:0] slicedec_num（这一帧解过的片数）
//     0x39C reg231：frame_ctu_err_num（这一帧出错的宏块数）
#define RKG_VID_JOB_REG_ERRINFO   0x384u    // 第一个状态字（reg225），其后按 4 字节连续
#define RKG_VID_JOB_ERRINFO_WORDS 7u        // reg225～reg231

typedef struct _RKG_VID_DEC_ERR {
  uint32_t Raw[RKG_VID_JOB_ERRINFO_WORDS];   // 原值：0x384、0x388 … 0x39C；没有读（视频不在运行）时全为 0xFFFFFFFF
  uint32_t FrameError;    // reg225 bit0
  uint32_t StrmdDetect;   // reg225 bit1
  uint32_t StrmdStatus;   // reg226 [27:0]
  uint32_t ColmvRefIdx;   // reg227 [3:0]
  uint32_t ErrMbX;        // reg228 [11:0]
  uint32_t ErrMbY;        // reg228 [27:16]
  uint32_t SliceCount;    // reg230 [24:0]
  uint32_t ErrMbCount;    // reg231
} RKG_VID_DEC_ERR;

// 把七个原值拆成字段，填 Out。Raw 按 0x384 起的次序给出
static __inline void
RkgVidDecErrDecode (const uint32_t *Raw, RKG_VID_DEC_ERR *Out)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
    Out->Raw[I] = Raw[I];
  }
  Out->FrameError  = Raw[0] & 0x1u;
  Out->StrmdDetect = (Raw[0] >> 1) & 0x1u;
  Out->StrmdStatus = Raw[1] & 0x0FFFFFFFu;
  Out->ColmvRefIdx = Raw[2] & 0xFu;
  Out->ErrMbX      = Raw[3] & 0xFFFu;
  Out->ErrMbY      = (Raw[3] >> 16) & 0xFFFu;
  Out->SliceCount  = Raw[5] & 0x01FFFFFFu;
  Out->ErrMbCount  = Raw[6];
}

// 判定名（日志行里写它）
static __inline const char *
RkgVidJobVerdictName (uint32_t Verdict)
{
  switch (Verdict) {
  case RKG_VID_JOB_NONE:    return "none";
  case RKG_VID_JOB_DONE:    return "done";
  case RKG_VID_JOB_FAIL:    return "fail";
  case RKG_VID_JOB_TIMEOUT: return "timeout";
  case RKG_VID_JOB_FAULT:   return "page fault";
  default:                  return "?";
  }
}

// 完成行（"vdec: job N done (…)"）写不写。Nth 是本引擎第几个完成（从 1 起），First 是限次。
//   前 First 个完成各写一行，之后不写：正常解码每帧一行会占满日志。
//   例外：本引擎上一个完成的作业判为失败、超时或页错误（PrevVerdict）时，这一个完成行照写。它带写表条数、耗时与
//   解码核状态字，是故障与引擎复位之后下一个作业有没有照常执行的读数；故障行本身不限次，这一行与它同量。
static __inline uint32_t
RkgVidJobDoneLogs (uint32_t Nth, uint32_t First, uint32_t PrevVerdict)
{
  if (Nth <= First) {
    return 1u;
  }
  return (PrevVerdict == RKG_VID_JOB_FAIL || PrevVerdict == RKG_VID_JOB_TIMEOUT || PrevVerdict == RKG_VID_JOB_FAULT) ? 1u : 0u;
}

// 启动作业之前的五道判定（design.md 的"启动作业"与并发一节）。顺序固定：先看"视频在运行"与"标为失效"，再看要不要
//   复位，再看队列有没有作业，最后看进程有没有影子目录。"标为失效"与"没有在运行"分成两档：两者的处理相同（一笔寄存器
//   都不写），日志不同——板上一行 "video not running" 会让人去查上电链，而实际是复位失败判死。
//   第一道排在最前：视频关闭时启动作业会写断电单元的寄存器，而寄存器访问只允许在"视频在运行"为真时发生。
//   第四道拒绝写 0：DTE_ADDR 写 0 等于打开分页却指向物理 0，单元会按地址 0 访存。
#define RKG_VID_JOB_GO_OK         0u   // 可以启动
#define RKG_VID_JOB_GO_NOTRUNNING 1u   // "视频在运行"为假：一笔寄存器都不读
#define RKG_VID_JOB_GO_BROKEN     2u   // 视频标为失效（上电链、复位或整卡复位失败）：单元停在哪里不知道，同样不写
#define RKG_VID_JOB_GO_BLOCKED    3u   // 上一个作业有错误位或页错误，等复位：不再启动
#define RKG_VID_JOB_GO_IDLE       4u   // 队列里没有要执行的作业
#define RKG_VID_JOB_GO_NODIR      5u   // 进程的影子目录没有建立（VidShadPa = 0）
#define RKG_VID_JOB_GO_TOTAL      6u

// 在途作业数的最大值：入队之后的队列深度 Depth（InterlockedIncrement 的返回值）比记下的最大值 Max 大时返回 Depth，
//   否则返回 Max。Depth 为负（计数出错，不该出现）按 0 处理，最大值不因此改变。
static __inline uint32_t
RkgVidInflightMaxNext (uint32_t Max, int32_t Depth)
{
  uint32_t D = (Depth > 0) ? (uint32_t)Depth : 0u;

  return (D > Max) ? D : Max;
}

static __inline uint32_t
RkgVidJobStartCheck (uint32_t Running, uint32_t Broken, uint32_t Blocked, uint32_t HaveJob, uint64_t ShadPa)
{
  if (Running == 0u) {
    return RKG_VID_JOB_GO_NOTRUNNING;
  }
  if (Broken != 0u) {
    return RKG_VID_JOB_GO_BROKEN;
  }
  if (Blocked != 0u) {
    return RKG_VID_JOB_GO_BLOCKED;
  }
  if (HaveJob == 0u) {
    return RKG_VID_JOB_GO_IDLE;
  }
  if (ShadPa == 0ull) {
    return RKG_VID_JOB_GO_NODIR;
  }
  return RKG_VID_JOB_GO_OK;
}

// 判定名（拒绝启动的原因行里写它）。第 5 道按引擎给出名称：vdec0 与编码核 0 的目录写在 DTE_ADDR（0x700/0x740 与
//   编码的两组 0x00/0x40），AV1 的 VSI 目录写在 PTA（0x38C）。引擎 0 与引擎 1 的行文逐字不变
static __inline const char *
RkgVidJobGoName (uint32_t Go, uint32_t EngIx)
{
  switch (Go) {
  case RKG_VID_JOB_GO_OK:         return "ok";
  case RKG_VID_JOB_GO_NOTRUNNING: return "video not running";
  case RKG_VID_JOB_GO_BROKEN:     return "the video unit is marked broken";
  case RKG_VID_JOB_GO_BLOCKED:    return "waiting for the engine reset";
  case RKG_VID_JOB_GO_IDLE:       return "queue empty";
  case RKG_VID_JOB_GO_NODIR:      return (EngIx == 1u)   /* 1 = AV1，见 vid_ids.h 的 RKG_VID_ENGINE_* */
                                         ? "no vsi page directory (writing 0 to PTA (0x38C) would open paging at "
                                           "physical address 0)"
                                         : "no shadow page directory (writing 0 to DTE_ADDR would open paging at "
                                           "physical address 0)";
  default:                        return "?";
  }
}

// 清队列与"正在写寄存器的那一次启动"的关系（docs\video\engine\jobs\design.md 的"下电与进程销毁时的清队列"）。启动在
//   VidJobLock 之外写寄存器，读的是它自己那个作业里的写表副本；清队列要释放的作业若正被它读着，就是释放后使用。
//   输入：StartRef 是正在写寄存器的启动数（VidJobStartRef，正常为 0 或 1），All 为非 0 时清整个队列（下电、上电、复位），
//   StartKey 是那一次启动所属进程的归属键（VidJobStartVmSeq：进程 VM 的 RKG_VM.Seq），Key 是按进程清时被销毁进程的
//   归属键。归属键不用进程号：虚拟机的全部进程在宿主上共用 vmmem 的进程号。三种结论：
//   没有启动在写——直接清；按进程清、启动属于别的进程——不等、不标记复位：那个作业不在本次范围里，不会被摘下或释放，
//   它写进 DTE_ADDR 的也是它自己进程的影子目录，与被销毁的进程无关；其余——等它写完再清：整队清时它的作业一定在范围里，
//   属于被销毁的进程时它正把该进程的影子目录写进 DTE_ADDR，计数大于 1（不应出现）时不知道是哪个进程，按最保守的处理。
//   等待不设上限：一次启动的时长有上限（切换页目录的轮询超时两组合计 180 ms，加至多 394 笔寄存器写），固定的短上限
//   只会在启动偏慢时误判。
#define RKG_VID_PURGE_GO          0u   // 没有启动在写寄存器：直接清
#define RKG_VID_PURGE_OTHER       1u   // 启动属于别的进程：不等，直接清被销毁进程的作业
#define RKG_VID_PURGE_WAIT        2u   // 启动在本次范围里：等它写完再清

static __inline uint32_t
RkgVidPurgeStartPlan (uint32_t StartRef, uint32_t All, uint64_t StartKey, uint64_t Key)
{
  if (StartRef == 0u) {
    return RKG_VID_PURGE_GO;
  }
  if ((All == 0u) && (StartRef == 1u) && (StartKey != Key)) {
    return RKG_VID_PURGE_OTHER;
  }
  return RKG_VID_PURGE_WAIT;
}
// 清队列时一个作业在不在本次范围里：整队清（All 非 0）时都在；按进程清时只看归属键（作业提交进程 VM 的 RKG_VM.Seq）
//   与被销毁进程的归属键是否相同。归属键不用进程号：虚拟机的全部进程在宿主上共用 vmmem 的进程号，按进程号认会把同一台
//   虚拟机里别的来宾的作业一并清掉。键 0 表示作业不属于任何进程，只有整队清会清它。
static __inline uint32_t
RkgVidJobInPurge (uint32_t All, uint64_t JobKey, uint64_t Key)
{
  return ((All != 0u) || (JobKey == Key)) ? 1u : 0u;
}

// 失败作业的写表补写（docs\video\engine\jobs\reference.md）。作业开始不逐笔写日志：vdec0 一次启动最多 394 笔，
//   逐笔写行并落盘时一次启动要数百毫秒，清队列等启动写完也要等这么久。作业失败之后（错误位、硬件超时、软件超时、
//   页错误、切换页目录失败）驱动从作业里的写表副本按 RkgVidJobStep 的次序把第二段的全部笔补写一次，三个引擎同一写法，
//   每行 RKG_VID_JOB_DUMP_PER_LINE 笔，步号从 1 起，一笔的写法与寄存器写入的次序都与启动时相同：
//     "steps <首>-<末>/<总笔数>: [0x<窗口偏移>] <- 0x<写值>, ..., barrier, [0x128] <- 0x00000001"
//   窗口偏移按十六进制小写、不补 0，写值补足 8 位，屏障那一笔写 "barrier"，延时那一笔写 "delay <微秒> us"，跳过笔写
//   "skip [0x<窗口偏移>] 0x<条目的值>"（一笔至多 30 字符，8 笔仍在行缓冲之内）。本段只生成
//   文字，行首的 "vdec: job <栅栏号> " 与日志级别由调用者加；不写日志、不分配内存。
#define RKG_VID_JOB_DUMP_PER_LINE 8u
// 一行正文的缓冲（含结尾 0）：一笔至多 30 字符（跳过笔 "skip [0x" + 8 位 + "] 0x" + 8 位 + ", "；写入笔
//   "[0x" + 8 位 + "] <- 0x" + 8 位 + ", " 是 28 字符），8 笔 240 字符，加至多 40 字符的 "steps <首>-<末>/<总笔数>: "
//   共 280 字符。日志一行的上限是 512 字节（时间前缀约 17 字节，"vdec: job <栅栏号> " 至多 21 字节）
#define RKG_VID_JOB_DUMP_LINE_MAX 320u

// 补写一张写表要多少行：总笔数按每行 RKG_VID_JOB_DUMP_PER_LINE 笔向上取整（vdec0 空写表 10 笔是 2 行，164 条 174 笔是
//   22 行，384 条 394 笔是 50 行）
static __inline uint32_t
RkgVidJobDumpLines (const RKG_VID_JOB_DESC *D, uint32_t Count)
{
  return (RkgVidJobSteps(D, Count) + RKG_VID_JOB_DUMP_PER_LINE - 1u) / RKG_VID_JOB_DUMP_PER_LINE;
}

// 往 Buf 的第 At 个字符起追加字符串，返回追加之后的位置。放不下（要给结尾 0 留一个字符）时返回 Cap，之后的追加都不再写
static __inline uint32_t
RkgVidTxtStr (char *Buf, uint32_t Cap, uint32_t At, const char *S)
{
  for (; *S != '\0'; S++) {
    if (At + 1u >= Cap) {
      return Cap;
    }
    Buf[At++] = *S;
  }
  return At;
}

// 追加一个无符号数：Base 为 10 或 16（十六进制用小写），不足 MinDigits 位时前面补 0。放不下时同上返回 Cap
static __inline uint32_t
RkgVidTxtNum (char *Buf, uint32_t Cap, uint32_t At, uint32_t V, uint32_t Base, uint32_t MinDigits)
{
  char     D[12];
  uint32_t N = 0u;

  do {
    uint32_t R = V % Base;

    D[N++] = (char)((R < 10u) ? ((uint32_t)'0' + R) : ((uint32_t)'a' + R - 10u));
    V /= Base;
  } while (((V != 0u) || (N < MinDigits)) && (N < (uint32_t)sizeof(D)));
  while (N != 0u) {
    if (At + 1u >= Cap) {
      return Cap;
    }
    Buf[At++] = D[--N];
  }
  return At;
}

// 生成补写的第 Line 行（从 0 起）的正文，写进 Buf（Cap 个字符，含结尾 0）。D、Ent 与 Count 同 RkgVidJobStep。
//   返回正文的字符数（不含结尾 0）；0 = 行号越界或缓冲放不下（此时 Buf 是空串）
static __inline uint32_t
RkgVidJobDumpLine (const RKG_VID_JOB_DESC *D, uint32_t Line, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, char *Buf,
                   uint32_t Cap)
{
  RKG_VID_JOB_STEP St;
  uint32_t         Total = RkgVidJobSteps(D, Count);
  uint32_t         First;
  uint32_t         Last;
  uint32_t         I;
  uint32_t         At = 0u;

  if ((Buf == NULL) || (Cap == 0u)) {
    return 0u;
  }
  Buf[0] = '\0';
  if (Line >= RkgVidJobDumpLines(D, Count)) {
    return 0u;
  }
  First = Line * RKG_VID_JOB_DUMP_PER_LINE;
  Last = First + RKG_VID_JOB_DUMP_PER_LINE;
  if (Last > Total) {
    Last = Total;
  }
  At = RkgVidTxtStr(Buf, Cap, At, "steps ");
  At = RkgVidTxtNum(Buf, Cap, At, First + 1u, 10u, 1u);
  At = RkgVidTxtStr(Buf, Cap, At, "-");
  At = RkgVidTxtNum(Buf, Cap, At, Last, 10u, 1u);
  At = RkgVidTxtStr(Buf, Cap, At, "/");
  At = RkgVidTxtNum(Buf, Cap, At, Total, 10u, 1u);
  At = RkgVidTxtStr(Buf, Cap, At, ":");
  for (I = First; I < Last; I++) {
    At = RkgVidTxtStr(Buf, Cap, At, (I == First) ? " " : ", ");
    (void)RkgVidJobStep(D, I, Ent, Count, &St);
    if (St.Kind == RKG_VID_JOB_ST_BARRIER) {
      At = RkgVidTxtStr(Buf, Cap, At, "barrier");
      continue;
    }
    if (St.Kind == RKG_VID_JOB_ST_DELAY) {
      At = RkgVidTxtStr(Buf, Cap, At, "delay ");
      At = RkgVidTxtNum(Buf, Cap, At, St.Val, 10u, 1u);
      At = RkgVidTxtStr(Buf, Cap, At, " us");
      continue;
    }
    if (St.Kind == RKG_VID_JOB_ST_SKIP) {
      // 跳过笔：写出没有写进去的那一条，它的值并进了启动笔
      At = RkgVidTxtStr(Buf, Cap, At, "skip [0x");
      At = RkgVidTxtNum(Buf, Cap, At, St.Off, 16u, 1u);
      At = RkgVidTxtStr(Buf, Cap, At, "] 0x");
      At = RkgVidTxtNum(Buf, Cap, At, St.Val, 16u, 8u);
      continue;
    }
    At = RkgVidTxtStr(Buf, Cap, At, "[0x");
    At = RkgVidTxtNum(Buf, Cap, At, St.Off, 16u, 1u);
    At = RkgVidTxtStr(Buf, Cap, At, "] <- 0x");
    At = RkgVidTxtNum(Buf, Cap, At, St.Val, 16u, 8u);
  }
  if (At >= Cap) {
    Buf[0] = '\0';
    return 0u;
  }
  Buf[At] = '\0';
  return At;
}

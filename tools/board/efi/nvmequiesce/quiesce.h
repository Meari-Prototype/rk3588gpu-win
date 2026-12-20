// quiesce.h：不碰硬件的关闭状态机，以及供外部解析的定长结果结构。
// 给定 CAP、CC、CSTS 决定下一步写什么、等多久、结果是什么；
// 主机单测与 UEFI 应用共用这一份逻辑。
// 依据：NVMe 规范与固件源码树的 Nvme.h 中 CAP、CC、CSTS 的位定义；
// 关闭次序：先写 CC.SHN 等 CSTS.SHST，再写 CC.EN 等 CSTS.RDY。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：KMD-HIB-PLAT

#ifndef RK5T_QUIESCE_H
#define RK5T_QUIESCE_H

#include "uefi.h"

#define RK5T_MODE_OBSERVE  0U
#define RK5T_MODE_QUIESCE  1U

#define RK5T_OP_DONE      0U
#define RK5T_OP_WRITE_CC  1U
#define RK5T_OP_POLL      2U

#define RK5T_POLL_SHST  0U
#define RK5T_POLL_RDY   1U

#define RK5T_RESULT_NONE      0U  // 未执行：只读模式或模式未指定
#define RK5T_RESULT_OK        1U  // 达到目标
#define RK5T_RESULT_TIMEOUT   2U  // 达到轮询上限仍未达到目标
#define RK5T_RESULT_IO_ERROR  3U  // 寄存器读写失败

#define RK5T_PHASE_START      0U
#define RK5T_PHASE_SHN_FIRST  1U
#define RK5T_PHASE_SHN_POLL   2U
#define RK5T_PHASE_EN_START   3U
#define RK5T_PHASE_EN_FIRST   4U
#define RK5T_PHASE_EN_POLL    5U
#define RK5T_PHASE_DONE       6U

// 寄存器位：CC.EN 是 bit 0；CC.SHN 是 bit 15:14，01b 为正常关闭通知；
// CSTS.RDY 是 bit 0；CSTS.SHST 是 bit 3:2，10b 为关闭完成。
#define RK5T_CC_EN_MASK      0x00000001U
#define RK5T_CC_SHN_MASK     0x0000C000U
#define RK5T_CC_SHN_01B      0x00004000U
#define RK5T_CSTS_RDY_MASK   0x00000001U
#define RK5T_CSTS_SHST_MASK  0x0000000CU
#define RK5T_CSTS_SHST_10B   0x00000008U

// 每次轮询前等 10 ms。第一步上限 500 ms；第二步上限取 max(CAP.TO, 1)×500 ms。
// CAP.TO=0 表示未指定，按固件 NvmExpressHci.c 的 NvmeDisableController 与
// NvmeEnableController 取 1×500 ms，与 CAP.TO=1 相同，静默时仍进入轮询。
#define RK5T_STALL_US        10000U
#define RK5T_SHN_WAIT_US     500000U
#define RK5T_CAPTO_UNIT_US   500000U
#define RK5T_SHN_POLL_LIMIT  ((UINT32)(RK5T_SHN_WAIT_US / RK5T_STALL_US))

#define RK5T_VERSION          2U
#define RK5T_MAX_CONTROLLERS  2U
#define RK5T_MAX_PCI_RECORDS  8U
#define RK5T_STATUS_NOT_ATTEMPTED  0xFFFFFFFFFFFFFFFFULL

static UINT32 Rk5tIsNvmeClass(const UINT8 ClassCode[3]) {
  // 配置空间 0x09 起依次是编程接口、子类、基类，与通常显示的类代码相反。
  return ClassCode[0] == 0x02 && ClassCode[1] == 0x08 && ClassCode[2] == 0x01;
}

// 单个控制器的定长记录：字段均为定宽整数，共 72 字节。
// IoStatusLow 记录最后一次寄存器读写失败状态码的低 32 位，全部成功时为 0。
typedef struct {
  UINT32  Segment;       // 偏移 0
  UINT32  Bus;           // 偏移 4
  UINT32  Device;        // 偏移 8
  UINT32  Function;      // 偏移 12
  UINT64  Cap;           // 偏移 16
  UINT32  IntmsBefore;   // 偏移 24
  UINT32  CcBefore;      // 偏移 28
  UINT32  CstsBefore;    // 偏移 32
  UINT32  IntmsAfter;    // 偏移 36
  UINT32  CcAfter;       // 偏移 40
  UINT32  CstsAfter;     // 偏移 44
  UINT32  CapTo;         // 偏移 48
  UINT32  ShnResult;     // 偏移 52
  UINT32  ShnPolls;      // 偏移 56
  UINT32  EnResult;      // 偏移 60
  UINT32  EnPolls;       // 偏移 64
  UINT32  IoStatusLow;   // 偏移 68
} RK5T_CONTROLLER_RECORD;

typedef struct {
  UINT32  Segment;
  UINT32  Bus;
  UINT32  Device;
  UINT32  Function;
  UINT8   ClassCode[3];
  UINT8   Reserved[5];
  UINT64  HandleProtocolStatus;
  UINT64  GetLocationStatus;
  UINT64  PciReadStatus;
} RK5T_PCI_IO_RECORD;

typedef struct {
  UINT32                    Version;
  UINT32                    Mode;
  UINT32                    ControllerCount;
  UINT32                    PciIoRecordCount;
  UINT64                    PciIoHandleCount;
  UINT64                    LocateHandleStatus;
  UINT64                    PciReadStatus;
  UINT64                    PciReadIndex;
  UINT32                    ExitBootServicesSeen;
  UINT32                    Reserved;
  RK5T_PCI_IO_RECORD         PciIoRecords[RK5T_MAX_PCI_RECORDS];
  RK5T_CONTROLLER_RECORD     Controllers[RK5T_MAX_CONTROLLERS];
} RK5T_QUIESCE_RESULT;

typedef struct {
  UINT32  Mode;
  UINT32  CapTo;
  UINT32  Phase;
  UINT32  Cc;
  UINT32  ShnResult;
  UINT32  EnResult;
  UINT32  ShnPolls;
  UINT32  EnPolls;
  UINT32  ShnPollLimit;
  UINT32  EnPollLimit;
} RK5T_QUIESCE_STATE;

typedef struct {
  UINT32  Op;
  UINT32  WriteCc;
  UINT32  StallUs;
  UINT32  PollSubject;
} RK5T_QUIESCE_ACTION;

// 取 CAP.TO（bit 31:24），单位 500 ms。
static UINT32 Rk5tCapToFromCap(UINT64 Cap) {
  return (UINT32)((Cap >> 24) & 0xFFU);
}

// 初始化状态机。CcBefore 是关闭前读到的 CC；模式不是静默时按只读处理。
static VOID Rk5tQuiesceInit(UINT32 Mode, UINT32 CapTo, UINT32 CcBefore,
                            RK5T_QUIESCE_STATE *S) {
  S->Mode = Mode;
  S->CapTo = CapTo;
  S->Phase = RK5T_PHASE_START;
  S->Cc = CcBefore;
  S->ShnResult = RK5T_RESULT_NONE;
  S->EnResult = RK5T_RESULT_NONE;
  S->ShnPolls = 0;
  S->EnPolls = 0;
  if (Mode == RK5T_MODE_QUIESCE) {
    S->ShnPollLimit = RK5T_SHN_POLL_LIMIT;
    S->EnPollLimit = (CapTo ? CapTo : 1) *
                     (UINT32)(RK5T_CAPTO_UNIT_US / RK5T_STALL_US);
  } else {
    S->ShnPollLimit = 0;
    S->EnPollLimit = 0;
  }
}

// 按最近一次读到的 CSTS 推进一步，返回下一步动作。
// 调用方执行动作：WRITE_CC 时写 CC；POLL 时等待 StallUs 后读一次 CSTS，
// 再把读到的值作为下一次调用的输入。函数不访问任何硬件。
static VOID Rk5tQuiesceAdvance(RK5T_QUIESCE_STATE *S, UINT32 CstsObserved,
                               RK5T_QUIESCE_ACTION *A) {
  A->Op = RK5T_OP_DONE;
  A->WriteCc = 0;
  A->StallUs = 0;
  A->PollSubject = RK5T_POLL_SHST;

  for (;;) {
    switch (S->Phase) {
      case RK5T_PHASE_START:
        if (S->Mode != RK5T_MODE_QUIESCE) {
          S->Phase = RK5T_PHASE_DONE;
          return;                       // 只读：不产生任何写入
        }
        S->Cc = (S->Cc & ~RK5T_CC_SHN_MASK) | RK5T_CC_SHN_01B;
        A->Op = RK5T_OP_WRITE_CC;
        A->WriteCc = S->Cc;
        S->Phase = RK5T_PHASE_SHN_FIRST;
        return;

      case RK5T_PHASE_SHN_FIRST:
        A->Op = RK5T_OP_POLL;
        A->StallUs = RK5T_STALL_US;
        A->PollSubject = RK5T_POLL_SHST;
        S->ShnPolls = 1;
        S->Phase = RK5T_PHASE_SHN_POLL;
        return;

      case RK5T_PHASE_SHN_POLL:
        if ((CstsObserved & RK5T_CSTS_SHST_MASK) == RK5T_CSTS_SHST_10B) {
          S->ShnResult = RK5T_RESULT_OK;
          S->Phase = RK5T_PHASE_EN_START;
          continue;                     // 立即给出写 CC.EN 的动作
        }
        if (S->ShnPolls >= S->ShnPollLimit) {
          S->ShnResult = RK5T_RESULT_TIMEOUT;
          S->Phase = RK5T_PHASE_EN_START;
          continue;                     // 超时仍执行第二步，不漏步
        }
        A->Op = RK5T_OP_POLL;
        A->StallUs = RK5T_STALL_US;
        A->PollSubject = RK5T_POLL_SHST;
        S->ShnPolls += 1;
        return;

      case RK5T_PHASE_EN_START:
        S->Cc = S->Cc & ~RK5T_CC_EN_MASK;
        A->Op = RK5T_OP_WRITE_CC;
        A->WriteCc = S->Cc;
        S->Phase = RK5T_PHASE_EN_FIRST;
        return;

      case RK5T_PHASE_EN_FIRST:
        A->Op = RK5T_OP_POLL;
        A->StallUs = RK5T_STALL_US;
        A->PollSubject = RK5T_POLL_RDY;
        S->EnPolls = 1;
        S->Phase = RK5T_PHASE_EN_POLL;
        return;

      case RK5T_PHASE_EN_POLL:
        if ((CstsObserved & RK5T_CSTS_RDY_MASK) == 0) {
          S->EnResult = RK5T_RESULT_OK;
          S->Phase = RK5T_PHASE_DONE;
          return;
        }
        if (S->EnPolls >= S->EnPollLimit) {
          S->EnResult = RK5T_RESULT_TIMEOUT;
          S->Phase = RK5T_PHASE_DONE;
          return;
        }
        A->Op = RK5T_OP_POLL;
        A->StallUs = RK5T_STALL_US;
        A->PollSubject = RK5T_POLL_RDY;
        S->EnPolls += 1;
        return;

      default:
        S->Phase = RK5T_PHASE_DONE;
        return;
    }
  }
}

#endif

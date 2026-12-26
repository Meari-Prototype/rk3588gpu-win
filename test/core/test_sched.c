// test_sched.c：hosttest_core 的用例之一，覆盖作业与调度——jobseq、单引擎复位、作业超时、硬件调度开关、
//   硬件队列的提交与上报、优先级带、挂起、引擎复位、内核栅栏、调度日志、DDI 契约、复位窗口里的系统队列与作业归属、
//   槽调度、fence 上报次序。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// =====================================================================================================================
// KMD-SCH-RING jobseq
// =====================================================================================================================
void
TestJobseq (void)
{
  JS_PARAMS P;
  CSF_U64   I[JS_INSTRS_PER_JOB];
  CSF_U32   n;
  CSF_U32   i;
  CSF_U32   Id;
  CSF_U32   InFlight;
  CSF_U32   Pending;
  int       Ok;

  Section("KMD-SCH-RING jobseq");

  // CSIF → 寄存器与等待掩码（本板 CS0 features 0x7085F：96 个工作寄存器、8 个 scoreboard；unpreserved 4）
  Check(JsCsFeaturesWorkRegs(0x7085F) == 96 && JsCsFeaturesScoreboards(0x7085F) == 8, "CS_FEATURES 0x7085F → 96 寄存器、8 scoreboard");
  memset(&P, 0, sizeof(P));
  Check(JsParamsFromCsif(&P, 96, 4, 8) == JS_OK && P.AddrReg == 92 && P.ValReg == 94 && P.WaitAllMask == 0xFF,
        "CSIF 96/4/8 → addr_reg 92、val_reg 94、waitall 0xFF（12 第 12.1 节）");
  Check(JsParamsFromCsif(&P, 96, 3, 8) == JS_E_INVAL && JsParamsFromCsif(&P, 4, 5, 8) == JS_E_INVAL &&
        JsParamsFromCsif(&P, 96, 4, 0) == JS_E_INVAL && JsParamsFromCsif(&P, 96, 4, 17) == JS_E_INVAL,
        "unpreserved < 4、> 寄存器数、scoreboard 0 / 17 → INVAL");
  Check(JsParamsFromCsif(&P, 96, 4, 16) == JS_OK && P.WaitAllMask == 0xFFFF, "16 个 scoreboard → 0xFFFF");

  // 指令序列与 panthor_sched.c:3218 逐条手抄的期望值比（第一组参数）
  JsParamsFromCsif(&P, 96, 4, 8);
  P.LatestFlush = 0x1234;
  P.CsStart     = 0x10000000;
  P.CsSize      = 0x200;
  P.SyncAddr    = 0x0000800000001010ull;            // 内核区 syncobjs BO + 队列 1 × 16
  n = JsPrepare(&P, I);
  {
    static const CSF_U64 Want[16] = {
      0x025E000000001234ull,   // MOV32 r94, latest_flush
      0x24005E0000000233ull,   // FLUSH_CACHE2.clean_inv_all r94
      0x015C000010000000ull,   // MOV48 r92, cs.start
      0x025E000000000200ull,   // MOV32 r94, cs.size
      0x0300000000010000ull,   // WAIT(0)
      0x20005C5E00000000ull,   // CALL r92, r94
      0x015C800000001010ull,   // MOV48 r92, sync_addr
      0x015E000000000001ull,   // MOV48 r94, #1
      0x0300000000FF0000ull,   // WAIT(all 0xFF)
      0x33005C5E00000001ull,   // SYNC_ADD64.system_scope.propagate_err r92, r94
      0x2F00000000000000ull,   // ERROR_BARRIER
      0, 0, 0, 0, 0
    };
    Ok = 1;
    for (i = 0; i < 16; i++) {
      if (I[i] != Want[i]) {
        Ok = 0;
        printf("        [%2u] 0x%016llx 期望 0x%016llx\n", i, I[i], Want[i]);
      }
    }
    Check(n == 16 && Ok, "第一组（flush 0x1234、cs 0x10000000+0x200、sync 0x800000001010）16 条逐条相等");
  }
  // 第二组：48 位顶端地址、最小流、flush 0
  P.LatestFlush = 0;
  P.CsStart     = 0x0000FFFFFFFFF000ull;
  P.CsSize      = 0x8;
  P.SyncAddr    = 0x00007FFFFFFFFFF0ull;
  n = JsPrepare(&P, I);
  {
    static const CSF_U64 Want[11] = {
      0x025E000000000000ull, 0x24005E0000000233ull, 0x015CFFFFFFFFF000ull, 0x025E000000000008ull,
      0x0300000000010000ull, 0x20005C5E00000000ull, 0x015C7FFFFFFFFFF0ull, 0x015E000000000001ull,
      0x0300000000FF0000ull, 0x33005C5E00000001ull, 0x2F00000000000000ull
    };
    static const CSF_U32 Op[11] = { JS_OP_MOV32, JS_OP_FLUSH_CACHE2, JS_OP_MOV48, JS_OP_MOV32, JS_OP_WAIT, JS_OP_CALL,
                                    JS_OP_MOV48, JS_OP_MOV48, JS_OP_WAIT, JS_OP_SYNC_ADD64, JS_OP_ERROR_BARRIER };
    Ok = 1;
    for (i = 0; i < 11; i++) {
      Ok &= I[i] == Want[i] && (CSF_U32)(I[i] >> 56) == Op[i];
    }
    for (i = 11; i < 16; i++) {
      Ok &= I[i] == 0;
    }
    Check(n == 16 && Ok, "第二组（48 位顶端 cs/sync 地址、size 8）逐条相等，操作码序列对，补齐 5 条 0");
  }
  // 第三组：不同的寄存器布局（cs_reg 64、unpreserved 8 → 56/58，scoreboard 4）
  JsParamsFromCsif(&P, 64, 8, 4);
  P.LatestFlush = 0x00FFFFFF;
  P.CsStart     = 0x1000;
  P.CsSize      = 0xFFFFFFF8ull;
  P.SyncAddr    = 0x2000;
  n = JsPrepare(&P, I);
  Check(n == 16 && I[0] == 0x023A000000FFFFFFull && I[1] == 0x24003A0000000233ull && I[3] == 0x023A0000FFFFFFF8ull &&
        I[5] == 0x2000383A00000000ull && I[8] == 0x03000000000F0000ull && I[9] == 0x3300383A00000001ull,
        "第三组（r56/r58、waitall 0xF、size 0xFFFFFFF8）关键指令相等");

  // 序言里 FLUSH_CACHE2 的三种做法与连发。参数同第一组；JsParamsFromCsif 把 FlushOp、FlushRepeat 置回缺省。
  // 期望值按 jobseq.h 的编码算出：MOV32 = 0x02 << 56 | r << 48 | 立即数；FLUSH_CACHE2 = 0x24 << 56 | r << 40 | 模式。
  {
    static const CSF_U64 Tail[9] = {                 // 序言之后的 9 条，各种做法都相同
      0x015C000010000000ull, 0x025E000000000200ull, 0x0300000000010000ull, 0x20005C5E00000000ull, 0x015C800000001010ull,
      0x015E000000000001ull, 0x0300000000FF0000ull, 0x33005C5E00000001ull, 0x2F00000000000000ull
    };
    static const struct {
      CSF_U32 Op;
      CSF_U32 Repeat;
      CSF_U32 Head;                                  // 序言的条数（MOV32 加若干条 FLUSH_CACHE2）
      CSF_U64 Mov;
      CSF_U64 Flush;
      const char *Name;
    } Case[] = {
      { JS_FLUSH_OP_FULL,  0, 2, 0x025E000000001234ull, 0x24005E0000000233ull, "FULL：清理并失效，11 条" },
      { JS_FLUSH_OP_NONE,  0, 1, 0x025E000000001234ull, 0,                     "NONE：不发 FLUSH_CACHE2，10 条" },
      { JS_FLUSH_OP_CLEAN, 0, 2, 0x025E000000001234ull, 0x24005E0000000011ull, "CLEAN：只清理 L2 与 LSC，11 条" },
      { JS_FLUSH_OP_NO_OTHER, 0, 2, 0x025E000000001234ull, 0x24005E0000000033ull, "NO_OTHER：L2 与 LSC 清理并失效、其它缓存不动，11 条" },
      { JS_FLUSH_OP_NO_OTHER, 2, 3, 0x025E000000000000ull, 0x24005E0000000233ull, "连发 2 次不看 FlushOp NO_OTHER" },
      { 7u,             0, 2, 0x025E000000001234ull, 0x24005E0000000233ull, "表外的 FlushOp 7 按 FULL" },
      { JS_FLUSH_OP_NONE,  1, 2, 0x025E000000000000ull, 0x24005E0000000233ull, "连发 1 次：刷新号 0，不看 FlushOp" },
      { JS_FLUSH_OP_FULL,  3, 4, 0x025E000000000000ull, 0x24005E0000000233ull, "连发 3 次，13 条" },
      { JS_FLUSH_OP_FULL,  6, 7, 0x025E000000000000ull, 0x24005E0000000233ull, "连发 6 次，16 条，没有补 0" },
      { JS_FLUSH_OP_FULL,  9, 7, 0x025E000000000000ull, 0x24005E0000000233ull, "连发 9 次按上限 6 次" },
    };
    // JobFlushCleanMask 按子队列选做法（JsFlushOpForQueue）：缺省 0x50002（低位 0x2：片元子队列不失效其它缓存，L2 与 LSC 照样失效；高位位 16/18 见下方 WCase）
    static const struct {
      CSF_U32 Op;
      CSF_U32 Mask;
      CSF_U32 Queue;
      CSF_U32 Want;
      const char *Name;
    } QCase[] = {
      { JS_FLUSH_OP_FULL,     0x0u,                        1u,  JS_FLUSH_OP_FULL,     "掩码 0：照 JobFlushOp" },
      { JS_FLUSH_OP_FULL,     JS_FLUSH_CLEAN_MASK_DEFAULT, 1u,  JS_FLUSH_OP_NO_OTHER, "缺省 0x50002：CS 1（片元）L2 与 LSC 清理并失效，不失效其它缓存" },
      { JS_FLUSH_OP_FULL,     JS_FLUSH_CLEAN_MASK_DEFAULT, 0u,  JS_FLUSH_OP_FULL,     "缺省 0x50002：CS 0（顶点与分块，单队列的组也是它）照 FULL" },
      { JS_FLUSH_OP_FULL,     JS_FLUSH_CLEAN_MASK_DEFAULT, 2u,  JS_FLUSH_OP_FULL,     "缺省 0x50002：CS 2（计算）照 FULL" },
      { JS_FLUSH_OP_NO_OTHER, JS_FLUSH_CLEAN_MASK_DEFAULT, 2u,  JS_FLUSH_OP_NO_OTHER, "缺省 0x50002：CS 2 照 JobFlushOp 3" },
      { JS_FLUSH_OP_FULL,     0x2u,                        1u,  JS_FLUSH_OP_NO_OTHER, "掩码 0x2：CS 1（片元）L2 与 LSC 清理并失效，不失效其它缓存" },
      { JS_FLUSH_OP_CLEAN,    0x2u,                        1u,  JS_FLUSH_OP_CLEAN,    "JobFlushOp 2：选中的 CS 1 照旧只清理" },
      { JS_FLUSH_OP_NONE,     0x2u,                        1u,  JS_FLUSH_OP_NONE,     "JobFlushOp 1：选中的 CS 1 照旧不发" },
      { JS_FLUSH_OP_NO_OTHER, 0x2u,                        1u,  JS_FLUSH_OP_NO_OTHER, "JobFlushOp 3：选中的 CS 1 照旧" },
      { JS_FLUSH_OP_FULL,     0x5u,        0u,  JS_FLUSH_OP_NO_OTHER, "掩码 5：CS 0 不失效其它缓存" },
      { JS_FLUSH_OP_FULL,     0x5u,        1u,  JS_FLUSH_OP_FULL,     "掩码 5：CS 1 照 FULL" },
      { JS_FLUSH_OP_FULL,     0x5u,        2u,  JS_FLUSH_OP_NO_OTHER, "掩码 5：CS 2 不失效其它缓存" },
      { JS_FLUSH_OP_FULL,     0xFFFFFFFFu, 31u, JS_FLUSH_OP_NO_OTHER, "第 31 位" },
      { JS_FLUSH_OP_FULL,     0xFFFFFFFFu, 32u, JS_FLUSH_OP_FULL,     "子队列号 32 按位为 0" },
    };
    CSF_U32 c;

    for (c = 0; c < sizeof(Case) / sizeof(Case[0]); c++) {
      JsParamsFromCsif(&P, 96, 4, 8);
      Ok = P.FlushOp == JS_FLUSH_OP_FULL && P.FlushRepeat == 0;
      P.LatestFlush = 0x1234;
      P.CsStart     = 0x10000000;
      P.CsSize      = 0x200;
      P.SyncAddr    = 0x0000800000001010ull;
      P.FlushOp     = Case[c].Op;
      P.FlushRepeat = Case[c].Repeat;
      for (i = 0; i < 16; i++) {
        I[i] = 0xDEADBEEFDEADBEEFull;
      }
      n = JsPrepare(&P, I);
      Ok &= n == 16 && I[0] == Case[c].Mov;
      for (i = 1; i < Case[c].Head; i++) {
        Ok &= I[i] == Case[c].Flush;
      }
      for (i = 0; i < 9; i++) {
        Ok &= I[Case[c].Head + i] == Tail[i];
      }
      for (i = Case[c].Head + 9; i < 16; i++) {
        Ok &= I[i] == 0;
      }
      Check(Ok, "序言 %s", Case[c].Name);
    }
    for (c = 0; c < sizeof(QCase) / sizeof(QCase[0]); c++) {
      Check(JsFlushOpForQueue(QCase[c].Op, QCase[c].Mask, QCase[c].Queue) == QCase[c].Want, "序言按子队列：%s",
            QCase[c].Name);
    }
    Check(JS_FLUSH_CLEAN_MASK_DEFAULT == 0x50002u, "序言按子队列：缺省掩码 0x50002（CS 1 不失效其它缓存，CS 0/CS 2 失效前等 CS 1）");

    // JobFlushCleanMask 高位扩展（位 [23:16]）：失效其它缓存前等 CS 1 同步点，避免与在途片元作业重叠
    {
      static const struct {
        CSF_U32 Op;
        CSF_U32 Mask;
        CSF_U32 Queue;
        int     WantWait;
        CSF_U32 WantOp;
        const char *Name;
      } WCase[] = {
        { JS_FLUSH_OP_FULL,     0x2u,                        0u, 0, JS_FLUSH_OP_FULL,     "掩码 0x2：CS 0 不等、FULL" },
        { JS_FLUSH_OP_FULL,     0x2u,                        1u, 0, JS_FLUSH_OP_NO_OTHER, "掩码 0x2：CS 1 不等、NO_OTHER" },
        { JS_FLUSH_OP_FULL,     0x2u,                        2u, 0, JS_FLUSH_OP_FULL,     "掩码 0x2：CS 2 不等、FULL" },
        { JS_FLUSH_OP_FULL,     0x10002u,                    0u, 1, JS_FLUSH_OP_FULL,     "0x10002：CS 0 等 CS 1、FULL" },
        { JS_FLUSH_OP_FULL,     0x10002u,                    1u, 0, JS_FLUSH_OP_NO_OTHER, "0x10002：CS 1 不等、NO_OTHER" },
        { JS_FLUSH_OP_FULL,     0x10002u,                    2u, 0, JS_FLUSH_OP_FULL,     "0x10002：CS 2 不等、FULL" },
        { JS_FLUSH_OP_FULL,     JS_FLUSH_CLEAN_MASK_DEFAULT, 0u, 1, JS_FLUSH_OP_FULL,     "缺省 0x50002：CS 0 等 CS 1、FULL" },
        { JS_FLUSH_OP_FULL,     JS_FLUSH_CLEAN_MASK_DEFAULT, 1u, 0, JS_FLUSH_OP_NO_OTHER, "缺省 0x50002：CS 1 不等、NO_OTHER" },
        { JS_FLUSH_OP_FULL,     JS_FLUSH_CLEAN_MASK_DEFAULT, 2u, 1, JS_FLUSH_OP_FULL,     "缺省 0x50002：CS 2 等 CS 1、FULL" },
        { JS_FLUSH_OP_FULL,     0x10006u,    0u, 1, JS_FLUSH_OP_FULL,     "0x10006：CS 0 等 CS 1、FULL" },
        { JS_FLUSH_OP_FULL,     0x10006u,    2u, 0, JS_FLUSH_OP_NO_OTHER, "0x10006：CS 2 NO_OTHER、不等" },
        { JS_FLUSH_OP_FULL,     0x10003u,    0u, 0, JS_FLUSH_OP_NO_OTHER, "0x10003：CS 0 跳过其它缓存时不加等待" },
        { JS_FLUSH_OP_FULL,     0x20000u,    1u, 0, JS_FLUSH_OP_FULL,     "0x20000：CS 1 自身永不等自己" },
        { JS_FLUSH_OP_NO_OTHER, 0x50002u,    0u, 0, JS_FLUSH_OP_NO_OTHER, "JobFlushOp=NO_OTHER：不加等待" },
        { JS_FLUSH_OP_CLEAN,    0x50002u,    0u, 0, JS_FLUSH_OP_CLEAN,    "JobFlushOp=CLEAN：不加等待" },
        { JS_FLUSH_OP_NONE,     0x50002u,    2u, 0, JS_FLUSH_OP_NONE,     "JobFlushOp=NONE：不加等待" },
        { JS_FLUSH_OP_FULL,     0x00FF0000u, 8u, 0, JS_FLUSH_OP_FULL,     "队列号 8 超出每组上限：不等" },
      };
      static const CSF_U64 WantWaitJob[16] = {
        0x015C000000202010ull,   // MOV48 r92, CS 1 syncobj (0x202000 + 16)
        0x015E000000000018ull,   // MOV48 r94, seqno - 1 (25 - 1 = 24)
        0x35005C5E10000000ull,   // SYNC_WAIT64.gt [r92:r93], r94:r95 (v10.xml, 与板上 0x3500424410000000 同编码)
        0x025E000000000000ull,   // MOV32 r94, #0（强制刷新）
        0x24005E0000000233ull,   // FLUSH_CACHE2.clean_inv_all r94
        0x015C0001E3F90000ull,   // MOV48 r92, cs.start (板上 fill-d 流地址)
        0x025E000000000770ull,   // MOV32 r94, cs.size (1904)
        0x0300000000010000ull,   // WAIT(0)
        0x20005C5E00000000ull,   // CALL r92, r94
        0x015C000000202000ull,   // MOV48 r92, CS 0 syncobj (0x202000)
        0x015E000000000001ull,   // MOV48 r94, #1
        0x0300000000FF0000ull,   // WAIT(all 0xFF)
        0x33005C5E00000001ull,   // SYNC_ADD64.system_scope.propagate_err r92, r94
        0x2F00000000000000ull,   // ERROR_BARRIER
        0, 0
      };
      CSF_U64 FragSeq;

      for (c = 0; c < sizeof(WCase) / sizeof(WCase[0]); c++) {
        Check(JsFlushWaitFragForQueue(WCase[c].Op, WCase[c].Mask, WCase[c].Queue) == WCase[c].WantWait &&
              JsFlushOpForQueue(WCase[c].Op, WCase[c].Mask, WCase[c].Queue) == WCase[c].WantOp,
              "等片元掩码：%s", WCase[c].Name);
      }

      // JsPrepare 带等片元序言（开发板实测地址：syncobjs 0x202000、CS 1 槽 0x202010、流 0x1e3f90000+1904）
      JsParamsFromCsif(&P, 96, 4, 8);
      Ok = P.WaitSyncAddr == 0 && P.WaitSyncSeqno == 0;
      P.LatestFlush   = 0;
      P.CsStart       = 0x1E3F90000ull;
      P.CsSize        = 1904u;
      P.SyncAddr      = 0x202000ull;
      P.WaitSyncAddr  = 0xFFFF000000202010ull;        // 高 16 位必须截掉
      P.WaitSyncSeqno = 25ull;
      for (i = 0; i < 16; i++) {
        I[i] = 0xDEADBEEFDEADBEEFull;
      }
      n = JsPrepare(&P, I);
      Ok &= n == 16;
      for (i = 0; i < 16; i++) {
        if (I[i] != WantWaitJob[i]) {
          Ok = 0;
          printf("        wait[%2u] 0x%016llx 期望 0x%016llx\n", i, I[i], WantWaitJob[i]);
        }
      }
      Check(Ok, "带等片元序言（CS 0 等 CS 1 seqno 25）：14 条有效 + 2 条 0 逐条相等，高 16 位截断");

      // seqno 边界：1 → 立即数 0（*addr > 0）；JS_VA_MASK + 1 → 立即数 JS_VA_MASK；0 / 越界 / 地址 0 → 不发等待
      P.WaitSyncAddr  = 0x202010ull;
      P.WaitSyncSeqno = 1ull;
      n = JsPrepare(&P, I);
      Check(n == 16 && I[1] == 0x015E000000000000ull && (CSF_U32)(I[2] >> 56) == JS_OP_SYNC_WAIT64 &&
            I[4] == 0x24005E0000000233ull, "等片元边界：seqno 1 → MOV48 #0 + SYNC_WAIT64.gt（*addr ≥ 1）");
      P.WaitSyncSeqno = JS_VA_MASK + 1ull;
      n = JsPrepare(&P, I);
      Check(n == 16 && I[1] == (0x015E000000000000ull | JS_VA_MASK) && (CSF_U32)(I[2] >> 56) == JS_OP_SYNC_WAIT64,
            "等片元边界：seqno 2^48 → MOV48 0xFFFFFFFFFFFF");
      P.WaitSyncSeqno = JS_VA_MASK + 2ull;
      n = JsPrepare(&P, I);
      Check(n == 16 && (CSF_U32)(I[0] >> 56) == JS_OP_MOV32 && I[1] == 0x24005E0000000233ull && I[11] == 0,
            "等片元边界：seqno 超 48 位不发 SYNC_WAIT64（退回 11 条）");
      P.WaitSyncSeqno = 25ull;
      P.WaitSyncAddr  = 0;
      n = JsPrepare(&P, I);
      Check(n == 16 && (CSF_U32)(I[0] >> 56) == JS_OP_MOV32 && I[1] == 0x24005E0000000233ull && I[11] == 0,
            "等片元边界：WaitSyncAddr 为 0 不发 SYNC_WAIT64");

      // 等片元 + FlushRepeat（与 JobFlushStress 叠加时上限夹到 3，总计正好 16 条不越界）
      P.WaitSyncAddr  = 0x202010ull;
      P.WaitSyncSeqno = 25ull;
      P.FlushRepeat   = 6u;
      n = JsPrepare(&P, I);
      Check(n == 16 && (CSF_U32)(I[2] >> 56) == JS_OP_SYNC_WAIT64 && I[3] == 0x025E000000000000ull &&
            I[4] == 0x24005E0000000233ull && I[5] == 0x24005E0000000233ull && I[6] == 0x24005E0000000233ull &&
            (CSF_U32)(I[7] >> 56) == JS_OP_MOV48 && (CSF_U32)(I[15] >> 56) == JS_OP_ERROR_BARRIER,
            "等片元 + FlushRepeat 6：连发夹到 3 次（3 + 1 + 3 + 9 = 16 条不越界）");

      // CS 1 序言在缺省 0x50002 下不发等待、仍发 0x033
      JsParamsFromCsif(&P, 96, 4, 8);
      P.LatestFlush = 0x42u;
      P.CsStart     = 0x1E3F90000ull;
      P.CsSize      = 1904u;
      P.SyncAddr    = 0x202010ull;
      P.FlushOp     = JsFlushOpForQueue(JS_FLUSH_OP_FULL, JS_FLUSH_CLEAN_MASK_DEFAULT, 1u);
      n = JsPrepare(&P, I);
      Check(n == 16 && I[0] == 0x025E000000000042ull && I[1] == 0x24005E0000000033ull && I[11] == 0,
            "缺省 0x50002 下 CS 1 序言：不发 SYNC_WAIT64，发 FLUSH_CACHE2(0x033)，11 条");

      // JsPlanSubmitFragWait：波次同步点规划（0x2 不加等待、缺省 0x50002 的 3 流 / 6 流 / 纯计算 / 清屏+绘制 / 空流、0x10002）
      {
        static const CSF_U32 Q3[3]  = { 0u, 1u, 2u };
        static const CSF_U32 E3[3]  = { 1u, 1u, 1u };
        static const CSF_U32 Q6[6]  = { 0u, 1u, 2u, 0u, 1u, 2u };
        static const CSF_U32 E6[6]  = { 1u, 1u, 1u, 1u, 1u, 1u };
        static const CSF_U32 Q1C[1] = { 2u };
        static const CSF_U32 E1C[1] = { 1u };
        static const CSF_U32 QClr[3] = { 1u, 0u, 1u };
        static const CSF_U32 EClr[3] = { 1u, 1u, 1u };
        static const CSF_U32 EEmp[3] = { 1u, 0u, 1u };
        JS_SUBMIT_WAIT_ITEM  Plan[6];

        // 掩码 0x2：累计 CS 1 序号，但全部不等
        FragSeq = 0;
        JsPlanSubmitFragWait(Q3, E3, 3u, JS_FLUSH_OP_FULL, 0x2u, &FragSeq, Plan);
        Check(FragSeq == 1ull && Plan[0].WaitFragSeqno == 0 && Plan[1].WaitFragSeqno == 0 && Plan[2].WaitFragSeqno == 0,
              "波次规划（掩码 0x2）：只累计 CS 1 序号，不加等待");

        // 缺省 0x50002 首次提交（FragSeq = 0）：无前序 CS 1，全部不等，FragSeq 抬到 1
        FragSeq = 0;
        JsPlanSubmitFragWait(Q3, E3, 3u, JS_FLUSH_OP_FULL, JS_FLUSH_CLEAN_MASK_DEFAULT, &FragSeq, Plan);
        Check(FragSeq == 1ull && Plan[0].WaitFragSeqno == 0 && Plan[0].ForceFlush == 0 &&
              Plan[1].WaitFragSeqno == 0 && Plan[2].WaitFragSeqno == 0 && Plan[2].ForceFlush == 0,
              "波次规划（缺省 0x50002 首提交）：无前序片元，全部不等，CS 1 序号 → 1");

        // 缺省 0x50002 6 流提交（Zink barrier_cmdbuf + render cmdbuf）：
        //   波次 0 的 CS 0/2 等前提交 CS 1（seqno 1，不等同波次 CS 1 seqno 2），CS 0 强制刷新、CS 2 保持刷新号；
        //   波次 1 的 CS 0/2 等波次 0 的 CS 1（seqno 2，不等同波次 CS 1 seqno 3），FragSeq 抬到 3。
        JsPlanSubmitFragWait(Q6, E6, 6u, JS_FLUSH_OP_FULL, JS_FLUSH_CLEAN_MASK_DEFAULT, &FragSeq, Plan);
        Check(FragSeq == 3ull &&
              Plan[0].WaitFragSeqno == 1ull && Plan[0].ForceFlush == 1u &&
              Plan[1].WaitFragSeqno == 0ull && Plan[1].ForceFlush == 0u &&
              Plan[2].WaitFragSeqno == 1ull && Plan[2].ForceFlush == 0u &&
              Plan[3].WaitFragSeqno == 2ull && Plan[3].ForceFlush == 1u &&
              Plan[4].WaitFragSeqno == 0ull && Plan[4].ForceFlush == 0u &&
              Plan[5].WaitFragSeqno == 2ull && Plan[5].ForceFlush == 0u,
              "波次规划（缺省 0x50002 6 流两波）：同波次不互等，波次 1 等波次 0 的 CS 1，CS 0 强制刷新、CS 2 沿用刷新号");

        // 缺省 0x50002 纯计算提交（无 CS 0）：CS 2 等前序 CS 1（seqno 3）且强制刷新
        JsPlanSubmitFragWait(Q1C, E1C, 1u, JS_FLUSH_OP_FULL, JS_FLUSH_CLEAN_MASK_DEFAULT, &FragSeq, Plan);
        Check(FragSeq == 3ull && Plan[0].WaitFragSeqno == 3ull && Plan[0].ForceFlush == 1u,
              "波次规划（缺省 0x50002 纯 CS 2 提交）：无 CS 0 时 CS 2 等 seqno 3 且强制刷新");

        // 缺省 0x50002 清屏波次（仅 CS 1）+ 绘制波次（CS 0 + CS 1）：波次 1 的 CS 0 等波次 0 的 CS 1（seqno 4）
        JsPlanSubmitFragWait(QClr, EClr, 3u, JS_FLUSH_OP_FULL, JS_FLUSH_CLEAN_MASK_DEFAULT, &FragSeq, Plan);
        Check(FragSeq == 5ull &&
              Plan[0].WaitFragSeqno == 0ull &&
              Plan[1].WaitFragSeqno == 4ull && Plan[1].ForceFlush == 1u &&
              Plan[2].WaitFragSeqno == 0ull,
              "波次规划（缺省 0x50002 清屏+绘制）：绘制波次的 CS 0 等清屏波次的 CS 1（seqno 4）");

        // 空流：CS 1 空流不抬 FragSeq（仍为 5），避免后续作业等一个不会写环自增的序号
        JsPlanSubmitFragWait(Q3, EEmp, 3u, JS_FLUSH_OP_FULL, JS_FLUSH_CLEAN_MASK_DEFAULT, &FragSeq, Plan);
        Check(FragSeq == 5ull && Plan[0].WaitFragSeqno == 5ull && Plan[1].WaitFragSeqno == 0ull &&
              Plan[2].WaitFragSeqno == 5ull,
              "波次规划（CS 1 空流）：空流不抬 CS 1 序号（仍 5），无死锁风险");

        // 0x10002（仅 CS 0 等）：CS 0 等 seqno 5、CS 2 不等
        JsPlanSubmitFragWait(Q3, E3, 3u, JS_FLUSH_OP_FULL, 0x10002u, &FragSeq, Plan);
        Check(FragSeq == 6ull && Plan[0].WaitFragSeqno == 5ull && Plan[0].ForceFlush == 1u &&
              Plan[1].WaitFragSeqno == 0ull && Plan[2].WaitFragSeqno == 0ull && Plan[2].ForceFlush == 0u,
              "波次规划（0x10002 仅 CS 0 等）：CS 0 等 seqno 5，CS 2 不等");
      }
    }
  }
  // 刷新号的选择。寄存器值是设想值：开发板上还没有读过 LATEST_FLUSH 的记录。
  Check(JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0, 1, 1, 0x2A) == 0x2A && JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0, 1, 1, 0x00FFFFFF) == 0x00FFFFFF &&
        JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0, 1, 1, 0) == 0, "刷新号：提交时取号用寄存器值，寄存器是 0 时就是 0（无条件刷新）");
  Check(JS_FLUSH_ID_RESERVED_MASK == 0x7F000000u && JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0, 1, 1, 0x01000000) == 0 &&
        JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0, 1, 1, 0x40000005) == 0 && JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0, 1, 1, 0xFFFFFFFF) == 0,
        "刷新号：寄存器值的位 24～30 不为 0 时取 0");
  Check(JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0, 1, 1, 0x80000005) == 0x80000005,
        "刷新号：只有位 31 时原样使用（提交核对与 panthor 都只拒绝位 24～30）");
  Check(JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0, 0, 1, 0x2A) == 0 && JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0, 0, 1, 1) == 0,
        "刷新号：GPU 断电时取 0（无条件刷新），不取 1");
  Check(JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0, 1, 0, 0x2A) == 0 && JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0, 0, 0, 0x2A) == 0,
        "刷新号：寄存器窗口不含 LATEST_FLUSH 时取 0（GPU 在运行，不能取一个几乎永不刷新的号）");
  Check(JsFlushIdPick(JS_FLUSH_ID_EVERY_JOB, 0, 1, 1, 0x2A) == 0 && JsFlushIdPick(JS_FLUSH_ID_EVERY_JOB, 0, 0, 1, 0x2A) == 0 &&
        JsFlushIdPick(JS_FLUSH_ID_AT_PUSH, 0, 1, 1, 0x2A) == 0, "刷新号：每个作业无条件刷新与写环时取号两种方式在提交时保持 0");
  Check(JsFlushIdPick(JS_FLUSH_ID_SUBMIT, 0x77, 1, 1, 0x2A) == 0x77 && JsFlushIdPick(JS_FLUSH_ID_EVERY_JOB, 0x77, 0, 0, 0) == 0x77 &&
        JsFlushIdPick(JS_FLUSH_ID_AT_PUSH, 0x77, 1, 1, 0x2A) == 0x77, "刷新号：用户态给了非 0 的号时原样使用");
  Check(JsFlushIdPick(9u, 0, 1, 1, 0x2A) == 0x2A && JsFlushIdPick(9u, 0, 0, 1, 0) == 0, "刷新号：表外的方式按提交时取号");

  // 环：大小、空间、回绕写入
  Check(JsRingSizeValid(0x1000) && JsRingSizeValid(0x10000) && !JsRingSizeValid(0x800) && !JsRingSizeValid(0x20000) &&
        !JsRingSizeValid(0x3000) && !JsRingSizeValid(0), "环大小：4K/64K 合法，2K/128K/12K/0 不合法");
  Check(JsRingSpace(0x1000, 0x80, 0) == 0xF80 && JsRingSpace(0x1000, 0x1000, 0) == 0 && JsRingSpace(0x1000, 0x80, 0x100) == 0 &&
        JsRingSpace(0x1000, 0x2000, 0) == 0 && JsRingSpace(0x1000, (1ull << 40) + 0x100, 1ull << 40) == 0xF00,
        "环空间：用了 128 B / 满 / extract > insert / 超 size / 大偏移");
  Check(JsRingSpace(0x1000, 0xF80, 0) >= JS_JOB_BYTES && JsRingSpace(0x1000, 0xF81, 0) < JS_JOB_BYTES,
        "信用 128 B：剩 128 可推入，剩 127 不行");
  {
    static CSF_U64 Ring[512];                        // 4 KiB
    CSF_U64        Ins;

    for (i = 0; i < 512; i++) {
      Ring[i] = 0xDEADBEEFDEADBEEFull;
    }
    JsParamsFromCsif(&P, 96, 4, 8);
    P.CsStart = 0x10000000;
    P.CsSize = 0x200;
    P.SyncAddr = 0x1000;
    P.LatestFlush = 7;
    n = JsPrepare(&P, I);
    Ins = JsRingWrite(Ring, 0x1000, 0x5000 + 0x1000 - 0x40, I, n);   // 环位置 0xFC0：前 8 条到尾，后 8 条绕到头
    Ok = Ins == 0x5000 + 0x1000 - 0x40 + 128;
    for (i = 0; i < 8; i++) {
      Ok &= Ring[504 + i] == I[i] && Ring[i] == I[8 + i];
    }
    Ok &= Ring[503] == 0xDEADBEEFDEADBEEFull && Ring[8] == 0xDEADBEEFDEADBEEFull;
    Check(Ok, "回绕写入：insert 0x5FC0 → 槽 504..511 + 0..7，返回 insert + 128，两侧不碰");
    for (i = 0; i < 512; i++) {
      Ring[i] = 0xDEADBEEFDEADBEEFull;
    }
    Ins = JsRingWrite(Ring, 0x1000, 0x1000 - 0x80, I, n);            // 正好写到环尾，不绕
    Ok = Ins == 0x1000;
    for (i = 0; i < 16; i++) {
      Ok &= Ring[496 + i] == I[i];
    }
    Ok &= Ring[0] == 0xDEADBEEFDEADBEEFull && Ring[495] == 0xDEADBEEFDEADBEEFull;
    Check(Ok, "正好写到环尾（0xF80）：不回绕，环头不碰");
  }
  Check(JsJobCoversExtract(0x100, 0x180, 0x100) && JsJobCoversExtract(0x100, 0x180, 0x17F) &&
        !JsJobCoversExtract(0x100, 0x180, 0x180) && !JsJobCoversExtract(0x100, 0x180, 0xFF),
        "CS_FAULT 定位：start ≤ extract < end");

  // tiler heap
  Check(JsHeapChunkEncode(0x0000800000200000ull, 0x200000) == 0x0000800000200200ull &&
        JsHeapChunkEncode(0x0000800000201234ull, 0x20000) == 0x0000800000201020ull &&
        JsHeapChunkEncode(0x0000FFFFFF800000ull, 0x800000) == 0x0000FFFFFF800800ull,
        "chunk 指针编码 (va & ~0xFFF) | (size >> 12)：2 MiB / 128 KiB（低位清掉）/ 8 MiB");
  Check(JsHeapCtxStride(0x07120306) == 64 && JsHeapCtxStride(0x05) == 32 && JsHeapCtxStride(0x07) == 128 &&
        JsHeapCtxStride(0x04) == 32, "heap context 步长：行 64/32/128/16 B → 64/32/128/32");
  Check(JsHeapCheckCreate(5, 0x200000, 64) == JS_OK && JsHeapCheckCreate(64, 0x200000, 64) == JS_OK &&
        JsHeapCheckCreate(1, 0x20000, 1) == JS_OK && JsHeapCheckCreate(1, 0x800000, 1) == JS_OK,
        "heap 创建合法：PanVK 2 MiB × 5/64、initial = max、128 KiB、8 MiB");
  Check(JsHeapCheckCreate(0, 0x200000, 64) == JS_E_INVAL && JsHeapCheckCreate(65, 0x200000, 64) == JS_E_INVAL &&
        JsHeapCheckCreate(1, 0x1F000, 4) == JS_E_INVAL && JsHeapCheckCreate(1, 0x801000, 4) == JS_E_INVAL &&
        JsHeapCheckCreate(1, 0x200800, 4) == JS_E_INVAL, "heap 创建非法：initial 0、> max、< 128K、> 8M、不对齐 4K");
  Check(JsHeapIdFromCtx(0x800000000000ull + 64 * 5, 0x800000000000ull, 64, &Id) == JS_OK && Id == 5 &&
        JsHeapIdFromCtx(0x800000000000ull + 64 * 127, 0x800000000000ull, 64, &Id) == JS_OK && Id == 127 &&
        JsHeapIdFromCtx(0x800000000000ull + 70, 0x800000000000ull, 64, &Id) == JS_OK && Id == 1,
        "context 地址 → heap id：5、127、非整倍数按整除取 1");
  Check(JsHeapIdFromCtx(0x800000000000ull + 64 * 128, 0x800000000000ull, 64, &Id) == JS_E_INVAL &&
        JsHeapIdFromCtx(0x7FFFFFFFFFC0ull, 0x800000000000ull, 64, &Id) == JS_E_INVAL &&
        JsHeapIdFromCtx(0x800100000000ull, 0x800000000000ull, 64, &Id) == JS_E_INVAL,
        "heap id 非法：id 128、地址在池之前、偏移 > U32_MAX");
  Check(JsHeapOomEval(5, 3, 1, &InFlight, &Pending) == JS_OK && InFlight == 4 && Pending == 2,
        "tiler OOM：vt_start 5、vt_end 3、frag_end 1 → in_flight 4、pending 2");
  // 开发板实测（zink 的 glbench -s fill，2048 KiB × 2、上限 64、target 65535）：堆第一次增长时固件报
  // vt_start 4 vt_end 3 frag_end 3，驱动按 in flight 1、pending 0 分到第 3 块
  Check(JsHeapOomEval(4, 3, 3, &InFlight, &Pending) == JS_OK && InFlight == 1 && Pending == 0,
        "tiler OOM（开发板实测）：vt_start 4、vt_end 3、frag_end 3 → in_flight 1、pending 0");
  // 游标不合理时照 kbase 的 handle_oom_event 按 1/1 申请（返回 INVAL 只供写原因，调用者不杀队列）
  InFlight = Pending = 77;
  Check(JsHeapOomEval(3, 3, 1, &InFlight, &Pending) == JS_E_INVAL && InFlight == 1 && Pending == 1,
        "tiler OOM 游标不合理：vt_end = vt_start（3、3、1）→ INVAL，in_flight 1、pending 1（kbase 的 frag_end_err）");
  InFlight = Pending = 77;
  Check(JsHeapOomEval(5, 3, 4, &InFlight, &Pending) == JS_E_INVAL && InFlight == 1 && Pending == 1,
        "tiler OOM 游标不合理：frag_end > vt_end（5、3、4）→ INVAL，in_flight 1、pending 1");
  InFlight = Pending = 77;
  Check(JsHeapOomEval(0, 0xFFFFFFFFu, 0, &InFlight, &Pending) == JS_E_INVAL && InFlight == 1 && Pending == 1,
        "tiler OOM 游标不合理：vt_end 回绕到 0xFFFFFFFF → INVAL，in_flight 1、pending 1（不取回绕后的差值）");
  Check(JsHeapGrowRefusal(1, 65535, 3, 64) == JS_HEAP_REFUSE_NONE && JsHeapGrowRefusal(1, 65535, 2, 2) == JS_HEAP_REFUSE_MAX,
        "游标不合理时按 in flight 1 判增长：3/64 块可分，2/2 块到上限回 0 块");
  Check(JsHeapGrowAllowed(4, 65535, 5, 64) == JS_OK && JsHeapGrowAllowed(65536, 65535, 5, 64) == JS_E_NOMEM &&
        JsHeapGrowAllowed(4, 65535, 64, 64) == JS_E_NOMEM && JsHeapGrowAllowed(2, 2, 63, 64) == JS_OK,
        "增长判定：in_flight > target 或 chunk 数到上限 → NOMEM（回复 0），等于 target 仍可分");
  // 开发板实测（D3D11 Superposition）：heap 建为 5 × 2 MiB、max 64、target 65535，长到 64 块时 in flight 1，
  // 再要块被拒，原因是块数到上限
  Check(JsHeapGrowRefusal(1, 65535, 64, 64) == JS_HEAP_REFUSE_MAX && JsHeapGrowRefusal(1, 65535, 63, 64) == JS_HEAP_REFUSE_NONE,
        "被拒原因（开发板实测）：64/64 块、in flight 1、target 65535 → 块数到上限；63/64 块 → 不拒");
  Check(JsHeapGrowRefusal(65536, 65535, 5, 64) == JS_HEAP_REFUSE_INFLIGHT &&
        JsHeapGrowRefusal(3, 2, 64, 64) == (JS_HEAP_REFUSE_MAX | JS_HEAP_REFUSE_INFLIGHT) &&
        JsHeapGrowRefusal(2, 2, 63, 64) == JS_HEAP_REFUSE_NONE && JsHeapGrowRefusal(0, 0, 0, 1) == JS_HEAP_REFUSE_NONE,
        "被拒原因：在飞超过 target、两条同时成立按位合并、等于 target 不拒、空堆不拒");
  {
    CSF_U32 Logged = 0;
    int     First1 = JsHeapRefusalFirst(&Logged, JS_HEAP_REFUSE_MAX);
    int     Again = JsHeapRefusalFirst(&Logged, JS_HEAP_REFUSE_MAX);
    int     First2 = JsHeapRefusalFirst(&Logged, JS_HEAP_REFUSE_MAX | JS_HEAP_REFUSE_INFLIGHT);
    int     Again2 = JsHeapRefusalFirst(&Logged, JS_HEAP_REFUSE_INFLIGHT);
    int     None = JsHeapRefusalFirst(&Logged, JS_HEAP_REFUSE_NONE);

    Check(First1 && !Again && First2 && !Again2 && !None && Logged == (JS_HEAP_REFUSE_MAX | JS_HEAP_REFUSE_INFLIGHT),
          "被拒原因每堆只写第一次：同一原因第二次不写，带新原因位的再写一次，不拒不写");
  }
}

// KMD-RCV-ENG enggreset：单引擎复位的判定——开关、READY、判死、Tdr.Active、分页包、没有未完成包、
// LastAbortedFenceId 取最后提交、受害组（在册、去重、空包不算、分页不算）。判定不看距上次复位多久（不设最小间隔）；
// 连续两次挂起都走单引擎复位由 kshim 的 test_kmd_sched（reset-again 一组，输入开发板实测的间隔）覆盖。
// 两条纯判定：刚 ack 的受害组要不要收尾（RkgErVictimNeedsFinish）、复位计数何时加一（RkgErCountsReset）。
// 挂起等待结束时的收尾（RkgErSuspendPlan）——CS 致命错误 / 故障碰上 SUSPEND 不 ack 时按致命错误收尾，
// 不判引擎死；没有故障才照现在的超时处理。
// 测试钩子 DEFER_FATAL 的推迟判定（RkgErDeferVerdict / RkgErDeferSuspendTakes）——未设定、设定后第一次、
// 第二次不再推迟、到时、遇到挂起五组。
// 板上真值：新路径 3g（完成 1997 / 提交 1998 / 组 4112）、3i（3341 / 3342 / 4116）、
// 页错误后挂死（5477 / 5478 / 4125）、注入故障 4c（完成 = 提交 = 3564，判死原因 1）。
static void
ErBase (RKG_ER_INPUT *In, const RKG_ER_ENTRY *Ent, const uint32_t *Live, uint32_t Completed, uint32_t Submitted)
{
  memset(In, 0, sizeof(*In));
  In->Enabled = 1;
  In->Ready = 1;
  In->Completed = Completed;
  In->Submitted = Submitted;
  In->Entries = Ent;
  In->LiveGroups = Live;
}

void
TestEngreset (void)
{
  RKG_ER_INPUT In;
  RKG_ER_PLAN  Out;
  RKG_ER_SUSPEND_INPUT SIn;
  RKG_ER_DEFER Defer;                                   // DEFER_FATAL 的推迟状态
  RKG_ER_DEFER_EVENT Dev;                               // 本次读到的致命错误
  RKG_ER_ENTRY Ent[RKG_ER_MAX_VICTIMS + 1];
  uint32_t     Live[RKG_ER_MAX_VICTIMS + 1];
  uint32_t     i;

  Section("KMD-RCV-ENG enggreset");

  memset(Ent, 0, sizeof(Ent));
  memset(Live, 0, sizeof(Live));

  // 板上 3g：在册的只有 dwm 的 4097 与肇事组 4112；肇事组的包扣在 HeldList 里（退役表为空）。
  Live[0] = 4097;
  Live[1] = 4112;
  Ent[0].Fence = 1998;
  Ent[0].Type = RKG_ER_ENTRY_RENDER;
  Ent[0].Group = 4112;
  ErBase(&In, Ent, Live, 1997, 1998);
  In.EntryCount = 1;
  In.LiveCount = 2;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK, "3g：回成功");
  Check(Out.LastAborted == 1998, "3g：LastAbortedFenceId = 最后提交 1998（%u）", Out.LastAborted);
  Check(Out.VictimCount == 1 && Out.Victims[0] == 4112,
        "3g：受害组只有 4112，dwm 的 4097 不动（%u 个）", Out.VictimCount);

  // 板上 3i：另 5 个组没有项（4113、4114、4117、4118、4119），肇事组 4116 挂起。
  Live[0] = 4116;
  Live[1] = 4113;
  Live[2] = 4114;
  Live[3] = 4117;
  Live[4] = 4118;
  Live[5] = 4119;
  Ent[0].Fence = 3342;
  Ent[0].Group = 4116;
  ErBase(&In, Ent, Live, 3341, 3342);
  In.EntryCount = 1;
  In.LiveCount = 6;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK && Out.LastAborted == 3342 && Out.VictimCount == 1 &&
        Out.Victims[0] == 4116, "3i：成功、3342、受害只有 4116");

  // 板上页错误后挂死
  Live[0] = 4097;
  Live[1] = 4125;
  Ent[0].Fence = 5478;
  Ent[0].Group = 4125;
  ErBase(&In, Ent, Live, 5477, 5478);
  In.EntryCount = 1;
  In.LiveCount = 2;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK && Out.LastAborted == 5478 && Out.VictimCount == 1 &&
        Out.Victims[0] == 4125, "页错误后挂死：成功、5478、受害 4125");

  // 板上注入故障 4c：完成 = 提交 = 3564，判死（Faulted=1，原因 1）→ 回失败，交整卡
  ErBase(&In, Ent, Live, 3564, 3564);
  In.Faulted = 1;
  In.FaultReason = 1;
  In.EntryCount = 0;
  In.Entries = NULL;
  In.LiveCount = 0;
  In.LiveGroups = NULL;
  Check(RkgErPlan(&In, &Out) == RKG_ER_FAIL_FAULTED && !RkgErSucceeded(Out.Result),
        "4c：判死（原因 1）→ 回失败，交整卡复位");
  Check(Out.FaultReason == 1, "4c：原因值原样带出供日志（%u）", Out.FaultReason);
  // 整卡复位成功清 Faulted、留着原因值：不能据此判死，否则单引擎复位永久失效
  In.Faulted = 0;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK_NOTHING,
        "4c 判死位已清、原因仍是 1：成功、没有未完成包");
  Check(Out.LastAborted == 3564 && Out.VictimCount == 0,
        "4c 判死位已清：LastAborted = 最后完成 3564、不碰任何组");

  // 回绕：完成 0xFFFFFFFF、提交 1，区间里只有 0 和 1
  Live[0] = 4200;
  Ent[0].Fence = 0;
  Ent[0].Group = 4200;
  ErBase(&In, Ent, Live, 0xFFFFFFFFu, 1u);
  In.EntryCount = 1;
  In.LiveCount = 1;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK && Out.LastAborted == 1u && Out.VictimCount == 1,
        "回绕：完成 0xFFFFFFFF、提交 1 → 成功、1、受害 4200");
  Check(RkgErFenceInWindow(0xFFFFFFFFu, 0xFFFFFFFFu, 1u) && RkgErFenceInWindow(0u, 0xFFFFFFFFu, 1u) &&
        RkgErFenceInWindow(1u, 0xFFFFFFFFu, 1u), "回绕：区间 [0xFFFFFFFF, 1] 含 0xFFFFFFFF、0、1");
  Check(!RkgErFenceInWindow(2u, 0xFFFFFFFFu, 1u) && !RkgErFenceInWindow(0xFFFFFFFEu, 0xFFFFFFFFu, 1u),
        "回绕：2 与 0xFFFFFFFE 在区间外");
  Check(RkgErFenceInWindow(100u, 100u, 100u) && !RkgErFenceInWindow(99u, 100u, 100u) &&
        !RkgErFenceInWindow(101u, 100u, 100u), "区间：完成 = 提交时只有它自己");

  // 分页包：退役表里有，或扣下表非空
  ErBase(&In, Ent, Live, 100, 101);
  Ent[0].Type = RKG_ER_ENTRY_PAGING;
  Ent[0].Group = 0;
  In.EntryCount = 1;
  In.LiveCount = 0;
  Check(RkgErPlan(&In, &Out) == RKG_ER_FAIL_PAGING, "分页：退役表里有分页包 → 回失败");
  Ent[0].Type = RKG_ER_ENTRY_RENDER;
  ErBase(&In, Ent, Live, 100, 101);
  In.HeldPaging = 1;
  Check(RkgErPlan(&In, &Out) == RKG_ER_FAIL_PAGING && Out.VictimCount == 0,
        "分页：扣下 1 个分页包 → 回失败，一个组都不终止");

  // 空包项不算受害；找不到的组不算受害
  ErBase(&In, Ent, Live, 100, 101);
  Ent[0].Type = RKG_ER_ENTRY_NULL;
  Ent[0].Group = 0;
  In.EntryCount = 1;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK && Out.VictimCount == 0,
        "空包：只有空包项 → 成功、没有受害组");
  ErBase(&In, Ent, Live, 100, 101);
  Ent[0].Type = RKG_ER_ENTRY_RENDER;
  Ent[0].Group = 5000;                                 // 组已销毁：不在在册表里
  In.EntryCount = 1;
  Live[0] = 4200;
  In.LiveCount = 1;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK && Out.VictimCount == 0,
        "找不到的组：不在在册表里 → 不算受害");

  // 同组多项只记一次；不同组按首次出现顺序
  ErBase(&In, Ent, Live, 100, 102);
  Ent[0].Fence = 101;
  Ent[0].Group = 4200;
  Ent[1].Fence = 102;
  Ent[1].Type = RKG_ER_ENTRY_RENDER;
  Ent[1].Group = 4200;
  Live[1] = 4201;
  In.EntryCount = 2;
  In.LiveCount = 2;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK && Out.VictimCount == 1 && Out.Victims[0] == 4200,
        "同组两项：只记一次（%u 个）", Out.VictimCount);
  Ent[1].Group = 4201;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK && Out.VictimCount == 2 &&
        Out.Victims[0] == 4200 && Out.Victims[1] == 4201, "两组两项：按首次出现顺序记两个");

  // 开关关排在最前：其余条件再好也回失败
  ErBase(&In, Ent, Live, 100, 101);
  In.Enabled = 0;
  In.EntryCount = 0;
  In.LiveCount = 0;
  Check(RkgErPlan(&In, &Out) == RKG_ER_FAIL_OFF && Out.VictimCount == 0,
        "开关关：回失败、不碰组（日志与现状逐字相同）");
  In.Faulted = 1;
  In.FaultReason = 3;
  Check(RkgErPlan(&In, &Out) == RKG_ER_FAIL_OFF, "开关关：判死时仍报开关关（先查开关）");
  In.Faulted = 0;
  In.FaultReason = 0;

  // READY 与 Tdr.Active
  ErBase(&In, Ent, Live, 100, 101);
  In.Ready = 0;
  Check(RkgErPlan(&In, &Out) == RKG_ER_FAIL_STATE, "引擎不在 READY → 回失败");
  ErBase(&In, Ent, Live, 100, 101);
  In.TdrActive = 1;
  Check(RkgErPlan(&In, &Out) == RKG_ER_FAIL_TDR, "整卡 TDR 在进行 → 回失败");

  // 板上形态：每次 TDR 系统连续调两次 ResetEngine，间隔约 40～50 ms。
  // 第一次已把未完成包收尾，第二次进来完成 = 提交——回成功，否则系统升级整卡复位，旁观者仍丢设备。
  ErBase(&In, Ent, Live, 1998, 1998);
  In.EntryCount = 0;
  In.LiveCount = 0;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK_NOTHING,
        "第二次 ResetEngine：完成 = 提交 1998 → 成功、没有未完成包");
  Check(Out.LastAborted == 1998 && Out.VictimCount == 0,
        "第二次 ResetEngine：LastAborted = 1998、不碰任何组");

  // 连续答"没有未完成包"的上限（engreset.h 的 RKG_ER_NOTHING_STREAK_MAX）。开发板实测（批次 20261213-0620）：设备重启
  // 之后节点栅栏恒 0（完成 0 / 提交 0），这一条对每个请求都成立，驱动每约 3 s 答一次成功、整卡挂住 80 分钟，关机时
  // bugcheck 0x9F。系统等的东西不在驱动的表里时，答失败让系统升级整卡复位。
  ErBase(&In, Ent, Live, 1998, 1998);
  In.EntryCount = 0;
  In.LiveCount = 0;
  In.NothingStreak = 0;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK_NOTHING, "连续第 1 次：回成功、没有未完成包");
  In.NothingStreak = 1;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK_NOTHING, "连续第 2 次（一次 TDR 的第二次调用）：仍回成功");
  In.NothingStreak = 2;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK_NOTHING, "连续第 3 次（上限之前）：仍回成功");
  In.NothingStreak = RKG_ER_NOTHING_STREAK_MAX;
  Check(RkgErPlan(&In, &Out) == RKG_ER_FAIL_STUCK && !RkgErSucceeded(Out.Result),
        "连续第 %u 次：回失败（系统等的东西驱动手里没有，交整卡复位）", RKG_ER_NOTHING_STREAK_MAX);
  In.NothingStreak = RKG_ER_NOTHING_STREAK_MAX + 40u;
  Check(RkgErPlan(&In, &Out) == RKG_ER_FAIL_STUCK && Out.VictimCount == 0,
        "更久之后仍回失败、不碰任何组（开发板实测 80 分钟里成百次）");
  // 有未完成包时走别的分支，连续计数不参与：判死、分页、受害组超容的结论不被它改写
  ErBase(&In, Ent, Live, 1997, 1998);
  In.EntryCount = 1;
  In.LiveCount = 1;
  In.NothingStreak = RKG_ER_NOTHING_STREAK_MAX;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK,
        "有未完成包时照常回成功并终止受害组（连续计数只在\"没有未完成包\"那一条上生效）");

  // 受害组装不下：不终止任何组，交整卡
  for (i = 0; i <= RKG_ER_MAX_VICTIMS; i++) {
    Live[i] = 6000 + i;
    Ent[i].Fence = 200 + i;
    Ent[i].Type = RKG_ER_ENTRY_RENDER;
    Ent[i].Group = 6000 + i;
  }
  ErBase(&In, Ent, Live, 100, 200);
  In.EntryCount = RKG_ER_MAX_VICTIMS + 1;
  In.LiveCount = RKG_ER_MAX_VICTIMS + 1;
  Check(RkgErPlan(&In, &Out) == RKG_ER_FAIL_TOO_MANY && Out.VictimCount == 0,
        "受害组 %u 个：超过表容量 → 回失败、一个都不终止", (unsigned)(RKG_ER_MAX_VICTIMS + 1));

  // 板上 546.011：退役表 1 项、fence 2229 属组 4116；组在槽上 ACTIVE 且没被挂起（抢占请求被代数丢掉），
  // 扣下表为空，最后完成 2228、最后提交 2229。选组本身是对的：受害组就是 4116，问题在收尾。
  ErBase(&In, Ent, Live, 2228, 2229);
  Ent[0].Fence = 2229;
  Ent[0].Type = RKG_ER_ENTRY_RENDER;
  Ent[0].Group = 4116;
  Live[0] = 4116;
  In.EntryCount = 1;
  In.LiveCount = 1;
  In.HeldPaging = 0;
  Check(RkgErPlan(&In, &Out) == RKG_ER_OK && Out.LastAborted == 2229 && Out.VictimCount == 1 &&
        Out.Victims[0] == 4116, "546.011：退役表 1 项、完成 2228、提交 2229 → 成功、2229、受害 4116");

  // 收尾判定：第一循环收到 TERMINATE ack 后，RkgCsgSyncStateLocked 已把状态置为 TERMINATED；
  // 第二循环必须照样收尾，否则组留在槽上、Done 不加（板上 546.011 的 "0 group(s) terminated" 与 549.030696 的 E vm 行）。
  Check(RkgErVictimNeedsFinish(RKG_ER_GROUP_TERMINATED, 1u),
        "TERMINATE ack 后状态已是 TERMINATED：本次仍要收尾（546.011 的 0 组）");
  Check(!RkgErVictimNeedsFinish(RKG_ER_GROUP_TERMINATED, 0u),
        "调用前就是 TERMINATED：不重复收尾");
  Check(!RkgErVictimNeedsFinish(RKG_ER_GROUP_DEAD, 0u) && !RkgErVictimNeedsFinish(RKG_ER_GROUP_DEAD, 1u),
        "调用前就是 DEAD：不重复收尾");
  Check(RkgErVictimNeedsFinish(RKG_ER_GROUP_ACTIVE, 0u) && RkgErVictimNeedsFinish(RKG_ER_GROUP_ACTIVE, 1u),
        "在槽 ACTIVE：有没有发过 TERMINATE 都要收尾");
  Check(RkgErVictimNeedsFinish(RKG_ER_GROUP_SUSPENDED, 0u) && RkgErVictimNeedsFinish(RKG_ER_GROUP_CREATED, 0u),
        "不在槽的 SUSPENDED / CREATED 受害组：收尾（只做簿记）");

  // 判主因与连带（RkgErResetVerdict，整卡复位与单引擎复位共用）。板上 -Hang 的现场：系统的 TDR（2 s）先于驱动 5 s
  // 的作业超时，复位时没有一个组带 Timedout；一组 Fatal（页错误杀过）时其余组按连带。
  Check(RkgErResetVerdict(1u, 0u, 0u, 1u) == RKG_ER_VERDICT_KEEP && RkgErResetVerdict(0u, 1u, 0u, 0u) == RKG_ER_VERDICT_KEEP &&
        RkgErResetVerdict(0u, 0u, 0x3u, 1u) == RKG_ER_VERDICT_KEEP,
        "复位前已置 Timedout / Fatal / FatalQueues（板上 fatal_queues 0x3）的组：主因，标记不改");
  Check(RkgErResetVerdict(0u, 0u, 0u, 1u) == RKG_ER_VERDICT_INNOCENT,
        "这一批里认出了主因：其余组按连带（INNOCENT）");
  Check(RkgErResetVerdict(0u, 0u, 0u, 0u) == RKG_ER_VERDICT_CULPRIT,
        "[board] -Hang：没有一个组带标记（系统 TDR 先到）-> 认不出主因，一律按主因，不按在飞作业数猜");
  Check(RkgErResetVerdict(0u, 0u, 0u, 2u) == RKG_ER_VERDICT_INNOCENT, "CulpritKnown 非 0 即真");

  // PendInvalidate != 0 的已杀主因组也算已知主因（开发板现场：4141 已 TERMINATED、带 PendInvalidate，
  // 正常排队组 4170/4171 在飞、未超时未致命）。复位路径凭 CulpritKnown = TRUE 把正常队列判 INNOCENT（collateral 1）。
  Check(RkgErCulpritMark(1u, 0u, 0u, 0u) == 1 && RkgErCulpritMark(0u, 1u, 0u, 0u) == 1 &&
        RkgErCulpritMark(0u, 0u, 0x3u, 0u) == 1 && RkgErCulpritMark(0u, 0u, 0u, 1u) == 1,
        "已知主因标记：Timedout / Fatal / FatalQueues / PendInvalidate 任一非 0 即成主因");
  Check(RkgErCulpritMark(0u, 0u, 0u, 0u) == 0, "对照组：四个标记全 0 不是已知主因");
  Check(RkgErPendOnly(1u, 0u, 0u) == 0 && RkgErPendOnly(1u, 0u, 1u) == 1,
        "PendInvalidate 主因组 + 其余健康 + 固件健康：只作废待作废主因组，正常排队组不连坐");
  Check(RkgErPendOnly(0u, 0u, 1u) == 0, "对照组：没有 PendInvalidate 主因组 -> 走常规复位");
  Check(RkgErPendOnly(1u, 1u, 1u) == 0, "其余组有 Timedout/Fatal/FatalQueues -> 走常规复位（CulpritKnown 保真题）");
  Check(RkgErPendOnly(1u, 0u, 0u) == 0, "硬件/固件不健康（非健康路径）-> 走常规复位");
  // 现场判主因：PendInvalidate 主因组 + 正常排队组（无任何出错标记）→ CulpritKnown = TRUE，正常队列 INNOCENT
  Check(RkgErResetVerdict(0u, 0u, 0u, (RkgErCulpritMark(0u, 0u, 0u, 1u) != 0) ? 1u : 0u) == RKG_ER_VERDICT_INNOCENT,
        "开发板现场：PendInvalidate 主因组在册 -> 正常排队组 4170/4171 判 INNOCENT（collateral 1）");
  Check(RkgErResetVerdict(0u, 0u, 0u, (RkgErCulpritMark(0u, 0u, 0u, 0u) != 0) ? 1u : 0u) == RKG_ER_VERDICT_CULPRIT,
        "对照组：无已知主因组 -> 原判定不变（CULPRIT）");

  // 计数：只有回成功且 Done != 0 才加一。3g、3i 各加一次；546.011 那种 0 组不加；
  // OK_NOTHING 与回失败都不加。
  Check(RkgErCountsReset(RKG_ER_OK, 1u) && RkgErCountsReset(RKG_ER_OK, 2u),
        "终止了组（1、2 组）→ 计数加一");
  Check(!RkgErCountsReset(RKG_ER_OK, 0u), "回成功但终止 0 组（546.011）→ 计数不加一");
  Check(!RkgErCountsReset(RKG_ER_OK_NOTHING, 0u) && !RkgErCountsReset(RKG_ER_FAIL_STATE, 1u),
        "没有未完成包、回失败 → 计数不加一");

  // 成败的判定
  Check(RkgErSucceeded(RKG_ER_OK) && RkgErSucceeded(RKG_ER_OK_NOTHING) &&
        !RkgErSucceeded(RKG_ER_FAIL_OFF) && !RkgErSucceeded(RKG_ER_FAIL_PAGING) &&
        !RkgErSucceeded(RKG_ER_FAIL_TOO_MANY), "成败：0、1 回成功，其余回失败");

  // 挂起等待结束时的收尾。板上的现场：一条自调用 CALL 流报 CS 致命错误 exception 0x4a data 0x0
  // info 0x800000010050，约 3 ms 后 VidSch 发来抢占；挂起 CSG 2 等满 114238 us 没 ack（acked 0、组状态 1），
  // 驱动照旧规则把引擎判死，ResetEngine 回失败，系统整卡复位。
  // info 只进日志，不参与判定（判据是 CS 的 req/ack 事件位）。
  memset(&SIn, 0, sizeof(SIn));
  SIn.Status = (int32_t)0xC00000B5;                    // 板上 0xc00000b5 = STATUS_IO_TIMEOUT
  SIn.Acked = 0;                                       // 板上 acked 00000000：状态域一个值都没等到
  SIn.State = RKG_ER_GROUP_ACTIVE;                     // 板上 state 1
  SIn.FatalCs = 1u;                                    // CS 0 的 CS_FATAL 事件位
  SIn.FatalCode = 0x4a;                                // exception 0x4a data 0x0
  Check(RkgErSuspendPlan(&SIn) == RKG_ER_SUSPEND_FATAL,
        "挂起超时 + CS 致命错误 0x4a：按致命错误收尾、不判引擎死");
  SIn.FatalCs = 0;
  SIn.FatalCode = 0;
  SIn.WaitedUs = 114238;                               // 板上等满的时长
  SIn.LimitUs = RKG_CSG_SUSPEND_TIMEOUT_US;
  Check(RkgErSuspendPlan(&SIn) == RKG_ER_SUSPEND_WAIT,
        "[board] 114238 us 没确认、没有致命错误 / 故障：远在固件确认上限内，继续等，不判引擎死");
  SIn.WaitedUs = RKG_CSG_SUSPEND_TIMEOUT_US;
  Check(RkgErSuspendPlan(&SIn) == RKG_ER_SUSPEND_ESCALATE,
        "到固件确认上限仍没确认：升级为终止这个 CSG，不直接判引擎死");
  SIn.WaitedUs = 0;
  SIn.LimitUs = 0;

  // 挂起正常确认 + 有致命错误：组已离槽，按致命错误收尾只做簿记，不判引擎死
  SIn.Status = 0;                                      // STATUS_SUCCESS
  SIn.Acked = RKG_ER_CSG_STATE_MASK;
  SIn.State = RKG_ER_GROUP_SUSPENDED;
  SIn.FatalCs = 1u;
  SIn.FatalCode = 0x4a;
  Check(RkgErSuspendPlan(&SIn) == RKG_ER_SUSPEND_FATAL, "挂起已确认 + CS 致命错误：仍按致命错误收尾");
  SIn.FatalCs = 0;
  SIn.FatalCode = 0;
  Check(RkgErSuspendPlan(&SIn) == RKG_ER_SUSPEND_OK, "挂起已确认、没有故障：照成功路径离槽");

  // 事件位在、CS 输出的 Fatal 字段还是 0（固件先翻事件位、后写字段）：仍按致命错误收尾
  SIn.Status = (int32_t)0xC00000B5;
  SIn.Acked = 0;
  SIn.State = RKG_ER_GROUP_ACTIVE;
  SIn.FatalCs = 1u << 1;
  Check(RkgErSuspendPlan(&SIn) == RKG_ER_SUSPEND_FATAL, "致命错误码为 0（事件位在）：仍按致命错误收尾");

  // 坏状态（ack 的状态域不认识）：同步状态那一步已置 TERMINATED 并排了整卡复位（引擎判死），交给复位
  SIn.State = RKG_ER_GROUP_TERMINATED;
  SIn.Faulted = 1;
  Check(RkgErSuspendPlan(&SIn) == RKG_ER_SUSPEND_RESET, "坏状态（TERMINATED）+ 致命错误、引擎已判死：交给复位");
  SIn.Faulted = 0;
  SIn.State = RKG_ER_GROUP_ACTIVE;

  // 故障而非致命：CS_FAULT 也按致命错误收尾（event 0x40 一类，字段在 Fault 里，Fatal 为 0）
  SIn.FatalCs = 0;
  SIn.FaultCs = 1u;
  Check(RkgErSuspendPlan(&SIn) == RKG_ER_SUSPEND_FATAL, "挂起超时 + CS 故障（不是致命错误）：也按致命错误收尾");
  SIn.FaultCs = 0;
  SIn.FatalCs = 1u << 3;
  SIn.FaultCs = 1u << 1;
  Check(RkgErSuspendPlan(&SIn) == RKG_ER_SUSPEND_FATAL, "多个 CS、致命与故障同时有：按致命错误收尾");

  // 测试钩子 DEFER_FATAL 的推迟判定。板上事实：不推迟时肇事组上槽后几十微秒就出 CS_FATAL、驱动立即
  // 单独终止它，挂起请求每次都落在别的组上，致命错误与挂起从没在同一轮相遇
// 组号 / 槽照同一次现场（组 4099 CSG 2 CS 0）。
  memset(&Defer, 0, sizeof(Defer));
  memset(&Dev, 0, sizeof(Dev));
  Dev.Group = 4099;
  Dev.Slot = 2;
  Dev.Cs = 0;
  Dev.NowUs = 1000000;
  Check(RkgErDeferVerdict(&Defer, &Dev) == RKG_ER_DEFER_PROCESS, "未设定：照原路径立即处理");
  Defer.Armed = 1;
  Defer.ArmMs = 300;
  Check(RkgErDeferVerdict(&Defer, &Dev) == RKG_ER_DEFER_FIRST, "设定后第一个致命错误：推迟它");
  Check(Defer.Active == 1 && Defer.Armed == 0 && Defer.TargetGroup == 4099 && Defer.TargetSlot == 2 &&
        Defer.TargetCs == 0 && Defer.DeadlineUs == 1000000u + 300u * 1000u,
        "第一次推迟：记下目标（组 4099 CSG 2 CS 0）与期限（+300 ms）");
  Check(RkgErDeferVerdict(&Defer, &Dev) == RKG_ER_DEFER_HOLD, "同一个事件未到期：继续压着");
  Dev.NowUs = 1000000u + 299999u;
  Check(RkgErDeferVerdict(&Defer, &Dev) == RKG_ER_DEFER_HOLD, "差 1 µs 到期：继续压着");
  Dev.NowUs = 1000000u + 300u * 1000u;
  Check(RkgErDeferVerdict(&Defer, &Dev) == RKG_ER_DEFER_EXPIRED, "正好到期限：处理（最多推迟这么多毫秒）");
  Check(Defer.Active == 0, "到期后一次性结束");
  Check(RkgErDeferVerdict(&Defer, &Dev) == RKG_ER_DEFER_PROCESS, "到时处理过：后面的致命错误不再推迟");

  // 第二次不再推迟：一次性押在第一个读到的上，别的组照常处理
  memset(&Defer, 0, sizeof(Defer));
  Defer.Armed = 1;
  Defer.ArmMs = 300;
  Check(RkgErDeferVerdict(&Defer, &Dev) == RKG_ER_DEFER_FIRST, "重新设定后再押第一个");
  Dev.Group = 4100;                                    // 推迟期间别的组的致命错误
  Dev.NowUs = 1000000u + 1000u;
  Check(RkgErDeferVerdict(&Defer, &Dev) == RKG_ER_DEFER_PROCESS, "推迟期间别的组（4100）的致命错误：照常处理");
  Dev.Group = 4101;                                    // 目标组已被销毁、槽复用成新组 4101（组号不复用）
  Check(RkgErDeferVerdict(&Defer, &Dev) == RKG_ER_DEFER_PROCESS, "目标组不在了、同槽新组（4101）的事件：照常处理");
  Check(Defer.Active == 1, "一次性仍押在原目标上（清扫交给到期检查）");

  // 遇到挂起：挂起检查收走推迟中的事件（RkgErSuspendTakes），随后的处理不再被推迟挡住
  Check(RkgErDeferSuspendTakes(&Defer, 4100, 2, 0) == 0, "挂起检查收的不是目标：不消耗一次性");
  Check(RkgErDeferSuspendTakes(&Defer, 4099, 2, 0) == 1, "挂起检查收走目标事件：一次性用掉");
  Check(Defer.Active == 0, "被挂起检查收走后状态清空");
  Check(RkgErDeferVerdict(&Defer, &Dev) == RKG_ER_DEFER_PROCESS, "收走后再来的致命错误：照常处理");
}

// KMD-RCV-DET jobtimeout：作业超时的纯判定（jobtimeout.h）——离槽时计时停不停（RkgJobTimeoutKeepsRunning，panthor 的
// queue_suspend_timeout_locked）、状态刷新请求这一轮做什么（RkgJobTimeoutStatusStep）、挂起恢复后的截止时间。
// 离槽/回槽的剩余时间：离槽保存剩余（RkgJobTimeoutSuspendRemain）、回槽接着算
//（RkgJobTimeoutResumeDeadline），离槽的时长不计入作业超时；离槽中的进展把剩余刷新为整份。
// 板上取值：group 4106 只有一个队列、1 个在飞作业，SYNC_WAIT 无 scoreboard（blocked reason 3），被抢占挂起/恢复 6 次
// （270.660800～270.661066），固定时间戳按开发板实测的取值。
void
TestJobtimeout (void)
{
  uint64_t T = 50000000ull;                        // 5 s = 50,000,000 × 100 ns（RKG_JOB_TIMEOUT_MS 缺省）
  uint64_t Push = 2700530660ull;                   // group 4106 写环：270.053066 s
  uint64_t Resume = 2706610660ull;                 // 抢占总恢复：270.661066 s
  uint64_t AckLimit = 1000000ull;                  // STATUS_UPDATE 的确认上限 100 ms（RKG_CSG_ACK_TIMEOUT_MS）
  uint32_t Slot, Sent, Stopped;

  Section("KMD-RCV-DET jobtimeout");

  // 0. Extract 是否已走出当前队头作业：作业 [0x280, 0x300) 内 +0x28 的 CALL 处把 Extract 刷回不算进展，走出 RingEnd 才算
  Check(RkgJobTimeoutExtractProgress(0x2a8ull, 0x280ull, 0x300ull) == 0u,
        "Extract 0x2a8 inside head job [0x280, 0x300): not progress");
  Check(RkgJobTimeoutExtractProgress(0x2f8ull, 0x280ull, 0x300ull) == 0u,
        "Extract 0x2f8 inside head job [0x280, 0x300): not progress");
  Check(RkgJobTimeoutExtractProgress(0x300ull, 0x280ull, 0x300ull) == 1u,
        "Extract 0x300 reaches the head job's RingEnd: progress");
  Check(RkgJobTimeoutExtractProgress(0x300ull, 0x300ull, 0x300ull) == 0u,
        "Extract unchanged (0x300 == LastExtract 0x300): not progress");

  // 1. 离槽时计时停不停：阻塞且整组空闲（或阻塞）、组还能运行 -> 计时不停，离槽照常到期
  Check(RkgJobTimeoutKeepsRunning(1u, 0u, 1u, 0x0u, 0x1u) == 1u,
        "[board] group 4106: one queue blocked on SYNC_WAIT, group can run -> the timer keeps running off slot");
  Check(RkgJobTimeoutKeepsRunning(0u, 0u, 1u, 0x0u, 0x1u) == 0u,
        "same queue but the group can no longer run (timed out / fatal / destroyed) -> the timer stops");
  Check(RkgJobTimeoutKeepsRunning(1u, 0u, 1u, 0x1u, 0x0u) == 0u,
        "the queue is idle, not blocked -> the timer stops (nothing to timebox)");
  Check(RkgJobTimeoutKeepsRunning(1u, 0u, 2u, 0x2u, 0x1u) == 1u,
        "two queues: queue 0 blocked, queue 1 idle -> the whole group is idle -> keeps running");
  Check(RkgJobTimeoutKeepsRunning(1u, 0u, 2u, 0x0u, 0x1u) == 0u,
        "two queues: queue 0 blocked, queue 1 runnable -> another queue may unblock it -> the timer stops");
  Check(RkgJobTimeoutKeepsRunning(1u, 1u, 2u, 0x0u, 0x3u) == 1u, "two queues both blocked, looking at queue 1 -> keeps running");
  Check(RkgJobTimeoutKeepsRunning(1u, 2u, 2u, 0x0u, 0x7u) == 0u, "queue index outside the group -> the timer stops");
  Check(RkgJobTimeoutKeepsRunning(1u, 0u, 0u, 0x0u, 0x1u) == 0u && RkgJobTimeoutKeepsRunning(1u, 40u, 8u, 0u, ~0u) == 0u,
        "zero queues or an index of 32 and above -> the timer stops");
  Check(RkgJobTimeoutKeepsRunning(1u, 7u, 8u, 0x7Fu, 0x80u) == 1u, "eight queues, the last one blocked, the rest idle -> keeps running");

  // 1b. 离槽组到期被检查：计时没停（SuspSince 0）、截止时间到了 -> 判；停表的或没到的不判
  Check(RkgJobTimeoutOffSlotDue(0u, Push + T, Push + T) == 1u,
        "[board] group 4106 off slot with the timer running: due at its deadline (270.053 s + 5 s)");
  Check(RkgJobTimeoutOffSlotDue(0u, Push + T, Push + T - 1u) == 0u, "one tick before the deadline -> not yet");
  Check(RkgJobTimeoutOffSlotDue(Resume, Push + T, Push + T + 1u) == 0u,
        "the timer was stopped at suspend (SuspSince set) -> not judged off slot, the remaining time applies on resume");
  Check(RkgJobTimeoutOffSlotDue(0u, 0u, Push) == 0u, "no deadline (nothing in flight when it left the slot) -> not judged");

  // 2. 状态刷新请求：发出不等；确认后同步；超过上限判失败；挂起在途不发
  Check(RkgJobTimeoutStatusStep(0u, 1u, Push, AckLimit, 0u, 0u) == RKG_JT_SU_NONE, "nothing past half the timeout -> no request");
  Check(RkgJobTimeoutStatusStep(0u, 1u, Push, AckLimit, 1u, 0u) == RKG_JT_SU_SEND, "a queue past half the timeout -> send, do not wait");
  Check(RkgJobTimeoutStatusStep(0u, 1u, Push, AckLimit, 1u, 1u) == RKG_JT_SU_NONE,
        "a suspend is waiting for its ack on the slot -> no request (the firmware would not ack it)");
  Check(RkgJobTimeoutStatusStep(Push, 0u, Push + AckLimit - 1u, AckLimit, 1u, 0u) == RKG_JT_SU_WAIT, "in flight, under the limit -> wait");
  Check(RkgJobTimeoutStatusStep(Push, 1u, Push + 10u, AckLimit, 0u, 0u) == RKG_JT_SU_ACKED, "acked -> sync the idle and blocked bits");
  Check(RkgJobTimeoutStatusStep(Push, 0u, Push + AckLimit, AckLimit, 1u, 0u) == RKG_JT_SU_FAILED, "in flight for the full 100 ms -> failed");
  Check(RkgJobTimeoutStatusStep(Push, 0u, Push - 1u, AckLimit, 1u, 0u) == RKG_JT_SU_WAIT, "clock before the send time -> still waiting");
  // 状态请求失败后不再对其余槽发请求：按内核的循环（RkgSchedCheckTimeoutsLocked）走 4 个槽，槽 1 的请求已超时
  Sent = 0u;
  Stopped = 0u;
  for (Slot = 0; Slot < 4u; Slot++) {
    uint64_t SentAt = (Slot == 1u) ? Push : 0u;
    uint32_t Step;

    if (Stopped != 0u) {
      continue;                                    // 内核：StatusOk = FALSE 之后跳过 RkgCsgStatusUpdateAsyncLocked
    }
    Step = RkgJobTimeoutStatusStep(SentAt, 0u, Push + AckLimit, AckLimit, 1u, 0u);
    if (Step == RKG_JT_SU_SEND) {
      Sent |= 1u << Slot;
    } else if (Step == RKG_JT_SU_FAILED) {
      Stopped = 1u;
    }
  }
  Check(Sent == 0x1u && Stopped == 1u, "slot 1's request timed out -> slots 2 and 3 get no request this round (sent mask %02x)", Sent);

  // 在槽上的兜底：截止时间被清零（离槽记账本不该走到这里）且有在飞作业时，从 LastProgress 接着算，不按"现在"重算。
  // 挂起/恢复的主路径已改为保存剩余时间（下面的 SuspendRemain / ResumeDeadline 用例）。
  Check(RkgJobTimeoutNextDeadline(Resume, Push, T) == Push + T,
        "在槽兜底：截止时间 = LastProgress + 5 s（%llu），不按 Now 重算", (unsigned long long)(Push + T));
  Check(RkgJobTimeoutNextDeadline(Resume, Push, T) < Resume + T,
        "在槽兜底：截止时间仍在 270.053 + 5 s，没有被推到 270.661 + 5 s");
  Check(RkgJobTimeoutNextDeadline(Resume, 0, T) == Resume + T, "新队列（LastProgress = 0）：从现在起算");
  Check(RkgJobTimeoutNextDeadline(Resume, 1, T) == 1 + T, "LastProgress = 1 照常从它算，不当作未开始");
  Check(RkgJobTimeoutNextDeadline(0, 0, T) == T, "时刻 0、从未进展：截止时间 = 超时值");

  // 离槽保存剩余、回槽接着算，离槽的时长不计入；离槽中的进展把剩余刷新为整份。
// 板上取值：
  // group 4108 queue 2 的 seqno 1171 在 13274.718816 推入（LastProgress 与 Deadline 同时起算），其后被调度抢占挂起 25 次、
  // 每次都恢复，13279.832780 被旧的作业超时杀组（waited 5009 ms，Deadline 132798236085）。按新规则离槽段不计入，
  // 每次离槽都把截止时间推迟同样一段。
  {
    const uint64_t T3T = 50000000ull;                // 5 s = 50,000,000 × 100 ns（RKG_JOB_TIMEOUT_MS 缺省）
    const uint64_t Push1171 = 132747188160ull;       // seqno 1171 推入（:15912），Deadline = 推入 + 5 s = 132797188160
    const uint64_t Susp14 = 132752993940ull;         // mid_suspend #14 确认离槽（:16027）
    const uint64_t Res14 = 132753083080ull;          // mid_resume #14 回槽（:16184）
    const uint64_t Push1172 = 132755259060ull;       // seqno 1172 推入 = 进展（:16325）
    const uint64_t Killed = 132798327800ull;         // 旧规则杀组时刻（74-job-timeouts.txt:7）
    uint64_t D, R;

    // 挂起前已等 0：刚推入就离槽，剩余 = 整份超时
    Check(RkgJobTimeoutSuspendRemain(Push1171, Push1171 + T3T, T3T) == T3T,
          "挂起前已等 0：离槽保存整份超时");
    // 挂起前已等一部分：推入后 2 s 离槽，剩余 3 s
    Check(RkgJobTimeoutSuspendRemain(Push1171 + 20000000ull, Push1171 + T3T, T3T) == 30000000ull,
          "挂起前已等 2 s：离槽保存剩余的 3 s");
    // 已等超过上限（到期没杀，超时检查还没跑到）：剩余 0，回槽立即到期（同 panthor 的 else remaining = 0）
    Check(RkgJobTimeoutSuspendRemain(Killed, Push1171 + T3T, T3T) == 0,
          "挂起前已超过上限：剩余 0，回槽立即到期");
    // 离槽时没有在飞作业（Deadline == 0）：按整份超时存（回槽后没有在飞就用不到，推入时从零起算）
    Check(RkgJobTimeoutSuspendRemain(Push1171, 0, T3T) == T3T, "离槽时没有截止时间：保存整份超时");

    // 板上 group 4108 queue 2 的两段挂起恢复：离槽 89140（8.914 ms）不计入，回槽的截止时间被推迟同样一段
    D = Push1171 + T3T;                              // 132797188160：推入后的截止时间
    R = RkgJobTimeoutSuspendRemain(Susp14, D, T3T);
    Check(R == 44194220ull, "mid_suspend #14 离槽：剩余 44194220（4.419 s）");
    D = RkgJobTimeoutResumeDeadline(Res14, R);
    Check(D == 132797277300ull, "mid_resume #14 回槽：截止时间 = 132797277300（离槽的 8.914 ms 不计入）");
    // 第二次挂起恢复：剩余继续从上一次的截止时间扣，两段离槽的时长都不计入
    R = RkgJobTimeoutSuspendRemain(Res14 + 100000ull, D, T3T);
    Check(R == 44094220ull, "第二次离槽：剩余接着扣（44094220）");
    D = RkgJobTimeoutResumeDeadline(Res14 + 200000ull, R);
    Check(D == 132797377300ull, "第二次回槽：截止时间又被推迟 100000（两段离槽共 189140）");
    // 挂起恢复之后有进展（seqno 1172 推入）：截止时间按进展重算，此后的挂起从新的截止时间扣
    D = RkgJobTimeoutResumeDeadline(Push1172, T3T);  // 推入即进展：Deadline = 推入 + 5 s
    R = RkgJobTimeoutSuspendRemain(Push1172 + 10000000ull, D, T3T);
    Check(R == 40000000ull, "恢复后立即有进展：进展后的离槽从新的截止时间扣（剩 4 s）");

    // 挂起期间有进展：抢占的忙挂起在组置 SUSPENDED 之后还按队列收一次完成，离槽中收到的完成也算进展——
    // 剩余刷新为整份超时，回槽的截止时间 = 回槽时刻 + 整份，而不是离槽时保存的剩余接着走的那一份
    //（上面的 132797277300）。板上取值：group 4108 挂起 #14 确认离槽在 13275.299394（:16027），离槽中
    // 13275.299402 DMA_PREEMPTED 报 last completed 9317（:16029；:16028 是 irq job 行，13275.299461 的
    // held mid-packet 在 :16030），回槽在 13275.308308（:16184）。
    Check(RkgJobTimeoutResumeDeadline(Res14, T3T) == Res14 + T3T,
          "离槽中的进展把剩余刷新为整份：回槽截止时间 = 回槽时刻 + 5 s（%llu），不是离槽剩余接着算的 132797277300",
          (unsigned long long)(Res14 + T3T));
  }

  // 挂起从发出到确认的时长不计入作业超时：这次离槽能加回多少（RkgJobTimeoutAckCredit）、并进剩余超时
  //（RkgJobTimeoutCreditAckWait），以及诊断行里"能运行的在槽时间"（RkgJobTimeoutRunnable）。
  // 开发板实测（四个进程并行的 Vulkan 一致性测试，组 5838 的顶点/分块队列）：回槽 2812.627541，随后的 SUSPEND
  // 在 2812.690324 确认、确认用时 62296 µs，即发出在 2812.628028——回槽后能运行 487 µs，挂起在途 62.296 ms。
  // 杀组行：waited 5201 ms，suspends 80。
  {
    const uint64_t Run = 4870ull;                    // 487 µs
    const uint64_t Ack = 622960ull;                  // 62296 µs
    uint64_t Now = 28126275410ull;                   // 回槽时刻
    uint64_t Remain = T, D, Credited = 0, InSlot = 0, Before, Over;
    unsigned i, Cycles = 0;

    Check(RkgJobTimeoutAckCredit(Ack, 0, 0, T) == Ack, "开发板实测的一次挂起（62.296 ms，离槽时没有过期）：全部加回");
    Check(RkgJobTimeoutAckCredit(0, 0, 0, T) == 0, "没有挂起在途的离槽（终止等）：加回 0");
    Check(RkgJobTimeoutAckCredit(Ack, 222960ull, 0, T) == 400000ull,
          "挂起在途 62.296 ms，其中后 22.296 ms 在截止时间之后：只加回过期之前的 40 ms");
    Check(RkgJobTimeoutAckCredit(Ack, Ack, 0, T) == 0 && RkgJobTimeoutAckCredit(Ack, Ack + 1ull, 0, T) == 0,
          "整个挂起都发生在截止时间之后：加回 0，回槽后立即到期");
    Check(RkgJobTimeoutAckCredit(Ack, 0, T - 100000ull, T) == 100000ull, "累计加回离一份超时只差 10 ms：只加回 10 ms");
    Check(RkgJobTimeoutAckCredit(Ack, 0, T, T) == 0 && RkgJobTimeoutAckCredit(Ack, 0, T + 5ull, T) == 0,
          "累计加回已到一份超时：不再加回");
    Check(RkgJobTimeoutAckCredit(~0ull, 0, 0, T) == T && RkgJobTimeoutAckCredit(~0ull, ~0ull, 0, T) == 0,
          "挂起时长与过期时长取最大值：不超过一份超时，不回绕");

    Check(RkgJobTimeoutCreditAckWait(0, Ack, T) == Ack, "已到期的队列离槽：剩余 0 并进加回量 62.296 ms");
    Check(RkgJobTimeoutCreditAckWait(10000000ull, Ack, T) == 10622960ull, "剩余 1 s 加回 62.296 ms");
    Check(RkgJobTimeoutCreditAckWait(10000000ull, 0, T) == 10000000ull, "加回量 0：剩余不变");
    Check(RkgJobTimeoutCreditAckWait(T - 100000ull, Ack, T) == T, "加回后超过整份超时：取整份");
    Check(RkgJobTimeoutCreditAckWait(T - Ack, Ack, T) == T, "加回后正好等于整份超时");
    Check(RkgJobTimeoutCreditAckWait(T, Ack, T) == T, "剩余已是整份：仍是整份");
    Check(RkgJobTimeoutCreditAckWait(T + 1ull, Ack, T) == T, "剩余大于整份（不应出现）：取整份，不回绕");
    Check(RkgJobTimeoutCreditAckWait(0, ~0ull, T) == T, "加回量取最大值：取整份，不回绕");
    // 80 个"回槽 487 µs 后又被挂起、62.296 ms 后确认"的周期（开发板上杀组之前的次数）：剩余只按能运行的时间减少
    for (i = 0; i < 80; i++) {
      D = RkgJobTimeoutResumeDeadline(Now, Remain);
      Now += Run + Ack;                              // 确认离槽的时刻
      Over = (Now > D) ? Now - D : 0;
      Before = RkgJobTimeoutSuspendRemain(Now, D, T);
      Remain = RkgJobTimeoutCreditAckWait(Before, RkgJobTimeoutAckCredit(Ack, Over, Credited, T), T);
      Credited += Remain - Before;
      Now += 10000ull;                               // 离槽 1 ms 后回槽
    }
    Check(Remain == T - 80ull * Run && Credited == 80ull * Ack,
          "80 个周期后剩余 = 整份 − 80 × 487 µs（%llu），累计加回 80 × 62.296 ms：开发板上被杀的那一刻不再到期",
          (unsigned long long)Remain);
    // 同样的周期一直重复、队列始终没有进展：累计加回量到一份超时为止，之后剩余按整段在槽时间减少。
    // 到期时在槽时间（能运行加挂起在途）不超过两份超时加一个周期，接连的挂起不能把判定无限推后。
    Remain = T;
    Credited = 0;
    Now = 28126275410ull;
    while (Remain != 0 && Cycles < 100000u) {
      D = RkgJobTimeoutResumeDeadline(Now, Remain);
      Now += Run + Ack;
      InSlot += Run + Ack;
      Over = (Now > D) ? Now - D : 0;
      Before = RkgJobTimeoutSuspendRemain(Now, D, T);
      Remain = RkgJobTimeoutCreditAckWait(Before, RkgJobTimeoutAckCredit(Ack, Over, Credited, T), T);
      Credited += Remain - Before;
      Now += 10000ull;
      Cycles++;
    }
    Check(Remain == 0 && Credited == T && InSlot >= 2ull * T && InSlot < 2ull * T + Run + Ack,
          "周期一直重复：%u 个周期后到期，在槽 %llu ms（两份超时 10000 ms 加不到一个周期），累计加回正好一份超时",
          Cycles, (unsigned long long)(InSlot / 10000ull));
    // 不加回（panthor 的口径）时同样 80 个周期：剩余按整段在槽时间减少，约 5.02 s 后到期
    Remain = T;
    Now = 28126275410ull;
    for (i = 0; i < 80; i++) {
      D = RkgJobTimeoutResumeDeadline(Now, Remain);
      Now += Run + Ack;
      Remain = RkgJobTimeoutSuspendRemain(Now, D, T);
      Now += 10000ull;
    }
    Check(Remain == 0, "不加回：80 × 62.783 ms 的在槽时间超过 5 s，剩余 0");

    Check(RkgJobTimeoutRunnable(52010000ull, 80ull * Ack) == 2173200ull,
          "在槽 5201 ms、挂起在途 80 × 62.296 ms：能运行 217.32 ms");
    Check(RkgJobTimeoutRunnable(52010000ull, 0) == 52010000ull, "没有挂起在途：在槽时间全部能运行");
    Check(RkgJobTimeoutRunnable(100ull, 200ull) == 0, "挂起在途的累计大于在槽时间：取 0，不下溢");
    Check(RkgJobTimeoutRunnable(200ull, 200ull) == 0, "两者相等：0");
  }

  // 3. 槽未满同槽同档端点饥饿的受控让出：公平等待阈值、候选真值表、续期兜底的档位与守卫。
  //    现场：组 8912（CSG 2、tier 1、fw prio 13）持端点，组 4103（CSG 3、tier 1、fw prio 12）等资源 35 s；阈值在
  //    默认 50 ms / 5000 ms 时为 1000 ms（封顶），在 preempt-load 的 2000 ms 下正好一半 1000 ms。
  {
    RKG_JT_FAIR_SLOT  S[4];
    RKG_JT_RESYIELD_IN R;
    const uint64_t Thr = 10000000ull;                // 1000 ms = 10,000,000 × 100 ns
    uint32_t i;

    Check(RkgJobTimeoutFairWaitMs(0u, 5000u) == 0u, "TimeSliceMs 0 关轮转：公平让出阈值 0（关）");
    Check(RkgJobTimeoutFairWaitMs(50u, 0u) == 0u, "JobTimeoutMs 0（未配置）：阈值 0（关）");
    Check(RkgJobTimeoutFairWaitMs(50u, 5000u) == 1000u, "[board] 缺省 50 ms / 5000 ms：20 × 50 = 1000 ms 封顶（远小于 5 s）");
    Check(RkgJobTimeoutFairWaitMs(1u, 5000u) == 400u, "很短的片长取 400 ms 下限");
    Check(RkgJobTimeoutFairWaitMs(10u, 5000u) == 400u, "10 ms 片长：20 × 10 = 200 ms 仍取 400 ms 下限");
    Check(RkgJobTimeoutFairWaitMs(40u, 5000u) == 800u && RkgJobTimeoutFairWaitMs(30u, 5000u) == 600u,
          "30 / 40 ms 片长：20 × 片长 = 600 / 800 ms");
    Check(RkgJobTimeoutFairWaitMs(100u, 5000u) == 1000u, "100 ms 片长封顶 1000 ms");
    Check(RkgJobTimeoutFairWaitMs(50u, 2000u) == 1000u,
          "[board preempt-load] 2000 ms 超时：阈值 1000 ms（正好一半，900 ms 的 spin 包在阈值内完成）");
    Check(RkgJobTimeoutFairWaitMs(50u, 1800u) == 900u && RkgJobTimeoutFairWaitMs(50u, 800u) == 400u &&
          RkgJobTimeoutFairWaitMs(50u, 700u) == 350u,
          "阈值超过超时一半时收到一半（1800 → 900，800 → 400，700 → 350）");

    for (i = 0; i < 4u; i++) {
      memset(&S[i], 0, sizeof S[i]);
    }
    // 槽 0：持端点组（CSG 2、tier 1、fw prio 13、已连续在槽 200 ms、片长 50 ms）；槽 1：等待组（CSG 3、tier 1、fw prio 12）
    S[0].Present = 1u; S[0].Tier = 1u; S[0].FwPrio = 13u; S[0].InFlight = 1u; S[0].HoldsEndpoint = 1u;
    S[0].SuspendReady = 1u; S[0].SliceTicks = 500000ull; S[0].RunTicks = 2000000ull;
    S[1].Present = 1u; S[1].Tier = 1u; S[1].FwPrio = 12u; S[1].InFlight = 1u; S[1].ResourceWait = 1u;
    S[1].SuspendReady = 1u; S[1].WaitTicks = Thr;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == 0, "[board] CSG 2 fw 13 持端点压 CSG 3 fw 12：等待 400 ms 即选槽 0 让出");
    S[1].WaitTicks = Thr - 1u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "等待差 1 个 tick 未到阈值：不让出");
    S[1].WaitTicks = Thr;
    Check(RkgJobTimeoutFairYieldSlot(S, 3u, 0u) == -1, "阈值 0（关）：不让出");
    Check(RkgJobTimeoutFairYieldSlot(NULL, 2u, Thr) == -1 && RkgJobTimeoutFairYieldSlot(S, 0u, Thr) == -1 &&
          RkgJobTimeoutFairYieldSlot(S, RKG_JT_FAIR_SLOTS + 1u, Thr) == -1,
          "空表 / 0 槽 / 超出槽数上限 → 不让出（不越界）");

    // 档位隔离：低档等待组不能迫使中档 / 高档组让出；同档与高档等待组可以挤中档，高档被中档持端点压住也可以。
    S[1].Tier = 0u; S[1].FwPrio = 6u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "LOW 等待组（tier 0）不能迫使 MEDIUM 持端点组（tier 1）让出");
    S[1].Tier = 2u; S[1].FwPrio = 8u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == 0, "HIGH 等待组（tier 2）能挤 MEDIUM 持端点组（tier 1，fw 13 > 8）");
    S[0].Tier = 2u; S[1].Tier = 1u; S[1].FwPrio = 12u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "MEDIUM 等待组（tier 1）不能迫使 HIGH 持端点组（tier 2）让出");
    S[0].Tier = 1u;
    S[1].FwPrio = 13u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "等待组 fw prio 与持端点组相同（13 == 13）：不让出");
    S[1].FwPrio = 14u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "等待组 fw prio 更高（14 > 13）：不让出");
    S[1].FwPrio = 12u;

    // 时间片与守卫逐项翻转：任一项不满足都不让出。
    S[0].RunTicks = S[0].SliceTicks - 1u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "持端点组连续在槽差 1 个 tick 未满时间片：不让出");
    S[0].RunTicks = S[0].SliceTicks;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == 0, "正好满时间片：让出");
    S[0].SliceTicks = 0u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "片长为 0（关）：不让出");
    S[0].SliceTicks = 500000ull;
    S[0].SuspendReady = 0u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "持端点组挂起门关 / 有挂起请求 / TilerOOM / 状态刷新在途：不让出");
    S[0].SuspendReady = 1u; S[1].SuspendReady = 0u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "等待组槽上有挂起请求 / TilerOOM / 状态刷新在途：不让出");
    S[1].SuspendReady = 1u; S[0].HoldsEndpoint = 0u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "持端点组实际没持端点（status_ep_cur 0 且无执行位）：不让出");
    S[0].HoldsEndpoint = 1u; S[0].InFlight = 0u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "持端点组没有在飞作业：不让出");
    S[0].InFlight = 1u; S[1].InFlight = 0u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "等待组没有在飞作业：不让出");
    S[1].InFlight = 1u; S[1].ResourceWait = 0u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "等待组不是在等引擎资源（如 SYNC_WAIT）：不让出");
    S[1].ResourceWait = 1u; S[1].Present = 0u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "等待组不在槽 / 不能运行：不让出");
    S[1].Present = 1u;
    S[0].Present = 0u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "只有 1 个活跃在槽组：不让出（零额外流量）");
    S[0].Present = 0u; S[1].Present = 1u;
    Check(RkgJobTimeoutFairYieldSlot(S, 2u, Thr) == -1, "只剩等待组一个在槽组：不让出（零额外流量）");
    S[0].Present = 1u;

    // 多个候选的确定性次序：档位低优先，同档 fw prio 高优先，再同档同 prio 选连续在槽最久（RunTicks 大），再同选低槽号。
    for (i = 0; i < 4u; i++) {
      memset(&S[i], 0, sizeof S[i]);
      S[i].Present = 1u; S[i].Tier = 1u; S[i].FwPrio = 13u; S[i].InFlight = 1u; S[i].HoldsEndpoint = 1u;
      S[i].SuspendReady = 1u; S[i].SliceTicks = 500000ull; S[i].RunTicks = 1000000ull + i * 500000ull;
      S[i].ResourceWait = 1u; S[i].WaitTicks = Thr;    // 先摆成彼此都能当等待组，再单独清掉
    }
    for (i = 0; i < 4u; i++) {
      S[i].ResourceWait = 0u; S[i].WaitTicks = 0u;
    }
    S[1].ResourceWait = 1u; S[1].WaitTicks = Thr; S[1].Tier = 2u; S[1].FwPrio = 1u;
    // 候选 0/2/3 同档同 prio：RunTicks 最大的槽 3 连续在槽最久（SlotStart 最小）
    Check(RkgJobTimeoutFairYieldSlot(S, 4u, Thr) == 3, "三个同档同 prio 候选：选连续在槽最久（RunTicks 最大 = SlotStart 最小）的槽 3");
    S[3].Tier = 0u; S[3].FwPrio = 2u;                // 档位更低（LOW），但 fw prio 仍高于等待组的 1
    Check(RkgJobTimeoutFairYieldSlot(S, 4u, Thr) == 3, "低档（tier 0）持端点组优先于中档候选被让出");
    S[3].FwPrio = 1u;                                // 与等待组相同：不再合格，回到同档候选 2（RunTicks 次久）
    Check(RkgJobTimeoutFairYieldSlot(S, 4u, Thr) == 2, "fw prio 与等待组相同的候选不合格：退到次优同档槽 2");

    // 4. 续期兜底 RkgJobTimeoutResYieldPlan 真值表：档位条件与六项守卫逐项翻转。
    memset(&R, 0, sizeof R);
    R.OwnerTier = 1u; R.WaiterTier = 1u;
    R.GateOk = 1u; R.SlotIdle = 1u; R.TilerOomFree = 1u; R.StatusIdle = 1u; R.OwnerInFlight = 1u; R.OwnerHolds = 1u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 1u, "同档持有者 + 守卫全过：续期兜底让出");
    R.OwnerTier = 0u; R.WaiterTier = 2u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 1u, "LOW 持端点组压 HIGH 等待组：允许让出（低档压高档解饥饿）");
    R.OwnerTier = 1u; R.WaiterTier = 2u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 1u, "MEDIUM 持端点组压 HIGH 等待组：允许让出");
    R.OwnerTier = 2u; R.WaiterTier = 1u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 0u, "HIGH 持端点组 vs MEDIUM 等待组：不让出（高档隔离）");
    R.OwnerTier = 2u; R.WaiterTier = 0u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 0u, "HIGH 持端点组 vs LOW 等待组：不让出");
    R.OwnerTier = 1u; R.WaiterTier = 1u;
    R.GateOk = 0u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 0u, "挂起门关（预留区不可达）：不让出"); R.GateOk = 1u;
    R.SlotIdle = 0u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 0u, "槽上已有挂起请求（Susp.Origin 非 0）：不重发"); R.SlotIdle = 1u;
    R.TilerOomFree = 0u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 0u, "有待处理 TILER_OOM 事件：不让出"); R.TilerOomFree = 1u;
    R.StatusIdle = 0u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 0u, "STATUS_UPDATE 在途：不让出"); R.StatusIdle = 1u;
    R.OwnerInFlight = 0u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 0u, "持有者没有在飞作业：不让出"); R.OwnerInFlight = 1u;
    R.OwnerHolds = 0u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 0u, "持有者实际没持端点：不让出"); R.OwnerHolds = 1u;
    Check(RkgJobTimeoutResYieldPlan(&R) == 1u && RkgJobTimeoutResYieldPlan(NULL) == 0u, "守卫恢复后成立；空指针 → 0");
  }
}

// =====================================================================================================================
// KMD-HWS-VER hwsch：硬件调度开关 HwSch 的归一再加特性握手的判定，以及节点元数据要报的三个位。
//   开关的五种输入逐个走过：没有这个值、0、1、2、0xFFFFFFFF；每种乘系统的五种答复
//   （允许 1、不允许 0、2、0xFF、回调失败）。平台的系统答复还没有板上取值——本模块尚未上板，这一栏按 SDK 头的语义输入：
//   DXGKARGCB_ISFEATUREENABLED.Enabled 是 BOOLEAN，0 = 系统不让驱动开，非 0 = 允许（device.c 按 != FALSE 判）；
//   回调失败时 Enabled 不可信 [SDK: shared/d3dkmddi.h]。
//   节点元数据的三个位：ContextSchedulingSupported 1、RingBufferFenceRelease 1、
//   MaxInFlightHwQueueBuffers 0 [SDK: shared/d3dkmdt.h]。
// =====================================================================================================================

void
TestHwSch (void)
{
  RKG_HWSCH_PLAN     Plan;
  RKG_HWSCH_NODE     Node;
  static const struct {
    uint32_t    Present;
    uint32_t    Value;
    const char *What;
  } Switches[] = {
    { 0u, 0u,          "没有 Parameters\\HwSch" },
    { 1u, 0u,          "写 0" },
    { 1u, 1u,          "写 1" },
    { 1u, 2u,          "内部开关值 2（注册表写 3）" },
    { 1u, 0xFFFFFFFFu, "写 0xFFFFFFFF" },
  };
  static const struct {
    uint32_t    OsAllows;
    uint32_t    CallbackOk;
    const char *What;
  } Answers[] = {
    { 1u, 1u, "系统允许" },
    { 0u, 1u, "系统不允许" },
    { 1u, 0u, "回调失败" },
    /* 下面两条是设想值（本特性还没上板）：Enabled 是 BOOLEAN，device.c 按 != FALSE 判，2 与 0xFF 都算允许。 */
    { 2u,    1u, "系统答复 2（设想值）" },
    { 0xFFu, 1u, "系统答复 0xFF（设想值）" },
  };
  int I, J;

  Section("KMD-HWS-VER hwsch");

  // 内部三档常量。注册表的 0、1 原样换算；注册表的 2（一次性）与 3（只询问）由 RkgHwSchRegMap 换算成 1 与 2（H52）
  Check(RKG_HWSCH_OFF == 0u && RKG_HWSCH_ON == 1u && RKG_HWSCH_QUERY_ONLY == 2u,
        "内部三档取值 0 / 1 / 2（注册表 0、1 原样，2、3 经 RkgHwSchRegMap 换算）");

  // 没有这个值：按缺省报告支持（同 1：询问一次，系统允许时声明）；显式写 0 才是关
  for (I = 0; I < (int)(sizeof(Switches) / sizeof(Switches[0])); I++) {
    for (J = 0; J < (int)(sizeof(Answers) / sizeof(Answers[0])); J++) {
      uint32_t R = RkgHwSchPlan(Switches[I].Present, Switches[I].Value, Answers[J].OsAllows, Answers[J].CallbackOk, &Plan);

      if (Switches[I].Present != 0u && Switches[I].Value == 0u) {
        Check(Plan.Mode == RKG_HWSCH_OFF && Plan.Query == 0u && Plan.Declare == 0u && R == RKG_HWSCH_R_OFF &&
              RkgHwSchNormalize(Switches[I].Present, Switches[I].Value) == RKG_HWSCH_OFF,
              "%s + %s -> 0 档、不询问、不声明（reason=%s）", Switches[I].What, Answers[J].What, RkgHwSchReasonName(R));
      } else if (Switches[I].Value == 0xFFFFFFFFu) {
        Check(Plan.Mode == RKG_HWSCH_OFF && Plan.Query == 0u && Plan.Declare == 0u && R == RKG_HWSCH_R_BAD_SWITCH,
              "%s + %s -> 0 档，原因写开关值不在 0、1、2（reason=%s）", Switches[I].What, Answers[J].What,
              RkgHwSchReasonName(R));
      } else if (Switches[I].Value == RKG_HWSCH_QUERY_ONLY) {
        Check(Plan.Mode == RKG_HWSCH_QUERY_ONLY && Plan.Query == 1u && Plan.Declare == 0u && R == RKG_HWSCH_R_QUERY_ONLY,
              "%s + %s -> 询问一次、不声明（reason=%s）", Switches[I].What, Answers[J].What, RkgHwSchReasonName(R));
      } else if (Answers[J].CallbackOk == 0u) {
        Check(Plan.Mode == RKG_HWSCH_ON && Plan.Query == 1u && Plan.Declare == 0u && R == RKG_HWSCH_R_CALLBACK,
              "%s + %s -> 询问、不声明，原因写回调失败（reason=%s）", Switches[I].What, Answers[J].What,
              RkgHwSchReasonName(R));
      } else if (Answers[J].OsAllows == 0u) {
        Check(Plan.Mode == RKG_HWSCH_ON && Plan.Query == 1u && Plan.Declare == 0u && R == RKG_HWSCH_R_OS_DENIED,
              "%s + %s -> 询问、不声明，原因写系统不允许（reason=%s）", Switches[I].What, Answers[J].What,
              RkgHwSchReasonName(R));
      } else {
        Check(Plan.Mode == RKG_HWSCH_ON && Plan.Query == 1u && Plan.Declare == 1u && R == RKG_HWSCH_R_ENABLED,
              "%s + %s -> 声明硬件调度（reason=%s）", Switches[I].What, Answers[J].What, RkgHwSchReasonName(R));
      }
    }
  }

  // 能力查询的回答随开关的四种取值走：缺省（按 1）、写 0、写 1、一次性的 2（写回成功按 1）。RkgFeatureSupport 只看
  // 归一后的开关值；HWSCH 那一行在 1 时报支持、0 不报，版本范围 1～1 只随报支持给
  {
    static const struct {
      uint32_t    Present;
      uint32_t    Value;
      uint32_t    WriteOk;
      uint32_t    WantOn;
      const char *What;
    } Caps[] = {
      { 0u, 0u, 1u, 1u, "没有 Parameters\\HwSch（缺省）" },
      { 1u, 0u, 1u, 0u, "写 0" },
      { 1u, 1u, 1u, 1u, "写 1" },
      { 1u, 2u, 1u, 1u, "写 2（写回成功，这一次按 1）" },
    };
    int K;

    for (K = 0; K < (int)(sizeof(Caps) / sizeof(Caps[0])); K++) {
      RKG_HWSCH_MAP       M;
      RKG_FEATURE_SUPPORT S;
      uint32_t            On;
      uint32_t            R;

      (void)RkgHwSchRegMap(Caps[K].Present, Caps[K].Value, Caps[K].WriteOk, &M);
      On = (uint32_t)((RkgHwSchNormalize(M.Present, M.Value) == RKG_HWSCH_ON) ? 1u : 0u);
      memset(&S, 0xAA, sizeof(S));
      R = RkgFeatureSupport((uint32_t)RKG_FEATURE_ID_HWSCH, 0u, On, 0u, 0u, 0u, &S);
      Check(On == Caps[K].WantOn && R == RKG_FEATURE_QUERY_KNOWN && S.SupportedByDriver == Caps[K].WantOn &&
            S.SupportedOnCurrentConfig == Caps[K].WantOn &&
            S.MinVersion == (Caps[K].WantOn ? 1u : 0u) && S.MaxVersion == (Caps[K].WantOn ? 1u : 0u),
            "%s -> 归一 %u，HWSCH 能力查询 %s（版本 %u..%u）", Caps[K].What, On,
            (S.SupportedByDriver != 0u) ? "报支持" : "不报支持", S.MinVersion, S.MaxVersion);
    }
  }

  // 缺省状态与系统答复：缺省 + 系统允许 -> 询问一次并声明；缺省 + 查询失败 -> 询问一次、不声明
  Check(RkgHwSchPlan(0u, 0u, 1u, 1u, &Plan) == RKG_HWSCH_R_ENABLED && Plan.Mode == RKG_HWSCH_ON && Plan.Query == 1u &&
        Plan.Declare == 1u,
        "没有 Parameters\\HwSch + 系统允许 -> 声明硬件调度");
  Check(RkgHwSchPlan(0u, 0u, 1u, 0u, &Plan) == RKG_HWSCH_R_CALLBACK && Plan.Query == 1u && Plan.Declare == 0u,
        "没有 Parameters\\HwSch + 查询失败 -> 询问一次、不声明");

  // 回调失败时 Enabled 即使回 1 也不算允许：只有回调成功才认 Enabled
  Check(RkgHwSchPlan(1u, 1u, 1u, 0u, &Plan) == RKG_HWSCH_R_CALLBACK && Plan.Declare == 0u,
        "回调失败 + Enabled 回 1 -> 仍不声明，原因写回调失败");

  // 内部开关值 0、1、2 以外的其它取值也当 0（注册表的 3 先由 RkgHwSchRegMap 换算成内部的 2，不会以 3 到这里）
  Check(RkgHwSchPlan(1u, 3u, 1u, 1u, &Plan) == RKG_HWSCH_R_BAD_SWITCH && Plan.Query == 0u,
        "内部开关值 3 -> 0 档，原因写开关值非法");
  Check(RkgHwSchPlan(1u, 0x80000000u, 1u, 1u, &Plan) == RKG_HWSCH_R_BAD_SWITCH && Plan.Mode == RKG_HWSCH_OFF,
        "写 0x80000000 -> 0 档，原因写开关值不在 0、1、2");
  // 判定的顺序：开关 2 时系统答复不改变结论
  Check(RkgHwSchPlan(1u, 2u, 1u, 1u, &Plan) == RKG_HWSCH_R_QUERY_ONLY && Plan.Declare == 0u,
        "内部开关值 2（注册表写 3）且系统允许 -> 仍不声明");
  // 返回值的英文名（日志用），不认识的值回 "?"
  Check(strcmp(RkgHwSchReasonName(RKG_HWSCH_R_ENABLED), "?") != 0 && strcmp(RkgHwSchReasonName(0xFFFFFFFFu), "?") == 0,
        "原因名有对应文字，不认识的取值回 \"?\"");
  for (I = 0; I <= (int)RKG_HWSCH_R_CALLBACK; I++) {
    Check(strcmp(RkgHwSchReasonName((uint32_t)I), "?") != 0, "原因 %d 的英文名 = %s", I, RkgHwSchReasonName((uint32_t)I));
  }

  // 节点元数据的三个位：不声明时全 0，声明时 1 / 1 / 0
  memset(&Node, 0xA5, sizeof(Node));
  RkgHwSchNodeFlags(1u, &Node);
  Check(Node.ContextSchedulingSupported == 1u && Node.RingBufferFenceRelease == 1u && Node.MaxInFlightHwQueueBuffers == 0u,
        "声明时三个位 1 / 1 / 0（在飞缓冲数 0 = 不设上限，见 DXGK_NODEMETADATA_FLAGS）");
  memset(&Node, 0xA5, sizeof(Node));
  RkgHwSchNodeFlags(0u, &Node);
  Check(Node.ContextSchedulingSupported == 0u && Node.RingBufferFenceRelease == 0u && Node.MaxInFlightHwQueueBuffers == 0u,
        "不声明时三个位全 0");
  // 声明位为非 1 的非零值也当声明（调用方传的是引擎标志，只判是不是 0）
  RkgHwSchNodeFlags(2u, &Node);
  Check(Node.ContextSchedulingSupported == 1u, "声明位传 2 -> 仍报 1");
}

// =====================================================================================================================
// KMD-HWS-HWQ hwqueues：硬件上下文与硬件队列的参数判定与队列号分配（hwq.h / hwq_calc.c）。
//   硬件上下文 = 一个 WDDM 任务组，私有数据沿用建上下文的 RKG_CTX_PRIV（104 B）格式；硬件队列私有数据是
//   RKG_HWQ_PRIV（16 B，rk3588gpu_wddm.h，本驱动自己定的格式）。两份判定的四档长度：0 = 没有私有数据走缺省、
//   正确 = 按字段建、短一字节 = 拒绝（字段不看）、超长 = 取前缀（与普通上下文同一条规则）。
//   队列数与队列号的上限按 CsSlotCount = 8 输入（本板每组 CS 数的上限，取 engine.c 与 render.h 的同值常量）。
//   这一族 DDI 还没上过板（硬件调度只在探查包上走到"声明支持"），系统会送什么私有数据未查到——
//   全部按头文件语义输入设想值；RKG_HWQ_PRIV.Flags 非 0、优先级 16 与环长的三种非法值是"未定取值"档。
// =====================================================================================================================

void
TestHwQueues (void)
{
  static const uint32_t KnownPrivLen[] = { 0u, 103u, 104u, 200u };   // 0、短一字节、正确、超长
  uint32_t q, len, i;
  RKG_HWCTX_PLAN CtxPlan;
  RKG_HWQ_PLAN   QPlan;

  Section("KMD-HWS-HWQ hwqueues");

  // 私有数据格式的静态事实（编译期另有 static assert，这里锁魔法数）
  Check(sizeof(RKG_CTX_PRIV) == 104u, "建上下文的私有数据 104 字节（硬件上下文沿用同一格式）");
  Check(sizeof(RKG_HWQ_PRIV) == 16u && RKG_HWQ_PRIV_MAGIC == 0x484B4752u, "硬件队列私有数据 16 字节，魔法数 'HKGR'");

  // 1. 上下文私有数据：四档长度 × 队列数 0～9（上限 8）。长度 0 不看字段一律缺省 1 个队列；短一字节不看字段
  //    一律拒绝；长度够时核字段与队列数。
  for (len = 0; len < sizeof(KnownPrivLen) / sizeof(KnownPrivLen[0]); len++) {
    for (q = 0; q <= 9u; q++) {
      uint32_t L = KnownPrivLen[len];
      uint32_t R = RkgHwCtxPlan(L, RKG_CTX_PRIV_MAGIC, RKG_CTX_PRIV_VERSION, 0u, q, 8u, &CtxPlan);

      if (L == 0u) {
        Check(R == RKG_HWCTX_R_OK && CtxPlan.Action == RKG_HWCTX_A_DEFAULT && CtxPlan.QueueCount == 1u,
              "长度 0、队列数 %u -> 缺省 1 个队列（不建多个）", q);
      } else if (L == 103u) {
        Check(R == RKG_HWCTX_R_SHORT && CtxPlan.Action == RKG_HWCTX_A_REJECT,
              "长度 %u（短一字节）、队列数 %u -> 拒绝，字段不看", L, q);
      } else if (q == 0u || q == 9u) {
        Check(R == RKG_HWCTX_R_QCOUNT && CtxPlan.Action == RKG_HWCTX_A_REJECT,
              "长度 %u、队列数 %u -> 拒绝（1..8，上限按 CsSlotCount）", L, q);
      } else {
        Check(R == RKG_HWCTX_R_OK && CtxPlan.Action == RKG_HWCTX_A_USE_PRIV && CtxPlan.QueueCount == q,
              "长度 %u、队列数 %u -> 按私有数据建 %u 个队列", L, q, q);
      }
    }
  }
  // 超长只取前缀：200 字节里前 104 字节合格就建（与普通上下文同一条规则）
  Check(RkgHwCtxPlan(200u, RKG_CTX_PRIV_MAGIC, RKG_CTX_PRIV_VERSION, 0u, 3u, 8u, &CtxPlan) == RKG_HWCTX_R_OK &&
        CtxPlan.Action == RKG_HWCTX_A_USE_PRIV && CtxPlan.QueueCount == 3u, "长度 200（超长）-> 取前缀，队列 3");
  // 字段三种不合格：魔法数、版本、标志位
  Check(RkgHwCtxPlan(104u, 0x12345678u, RKG_CTX_PRIV_VERSION, 0u, 1u, 8u, &CtxPlan) == RKG_HWCTX_R_FIELDS,
        "魔法数不对 -> 拒绝");
  Check(RkgHwCtxPlan(104u, RKG_CTX_PRIV_MAGIC, 2u, 0u, 1u, 8u, &CtxPlan) == RKG_HWCTX_R_FIELDS, "版本不对 -> 拒绝");
  Check(RkgHwCtxPlan(104u, RKG_CTX_PRIV_MAGIC, RKG_CTX_PRIV_VERSION, 1u, 1u, 8u, &CtxPlan) == RKG_HWCTX_R_FIELDS,
        "标志位非 0 -> 拒绝");
  // 上限不是 8 时按调用方给的算（cs_slot_count 更小的板型）
  Check(RkgHwCtxPlan(104u, RKG_CTX_PRIV_MAGIC, RKG_CTX_PRIV_VERSION, 0u, 4u, 4u, &CtxPlan) == RKG_HWCTX_R_OK,
        "上限 4、队列数 4 -> 通过");
  Check(RkgHwCtxPlan(104u, RKG_CTX_PRIV_MAGIC, RKG_CTX_PRIV_VERSION, 0u, 5u, 4u, &CtxPlan) == RKG_HWCTX_R_QCOUNT,
        "上限 4、队列数 5 -> 拒绝");
  // 出参为空不崩
  Check(RkgHwCtxPlan(0u, 0u, 0u, 0u, 0u, 8u, NULL) == RKG_HWCTX_R_OK, "出参为空 -> 回 OK 不写");

  // 2. 队列号分配：建成时已有 UsedCount 个队列，硬件队列取下一个号；上限内回 UsedCount，满回 NO_INDEX。
  for (q = 0; q <= 9u; q++) {
    uint32_t Idx = RkgHwQueueAllocIndex(q, 8u);

    if (q < 8u) {
      Check(Idx == q, "已有 %u 个队列、上限 8 -> 新队列号 %u", q, q);
    } else {
      Check(Idx == RKG_HWQ_NO_INDEX, "已有 %u 个队列、上限 8 -> 组满（0xFFFFFFFF）", q);
    }
  }
  Check(RkgHwQueueAllocIndex(0u, 1u) == 0u && RkgHwQueueAllocIndex(1u, 1u) == RKG_HWQ_NO_INDEX,
        "上限 1：0 号分得到，1 号起组满");

  // 3. 队列私有数据：四档长度（0、短一字节、正确、超长）× 优先级与环长的不合格值。环长规则用 jobseq.c 的
  //    JsRingSizeValid（内核侧也调它，规则只写一处）。
  Check(RkgHwQueuePrivPlan(0u, 0u, 0u, 0u, 0u, 0u, 0u, &QPlan) == RKG_HWQ_R_OK &&
        QPlan.Action == RKG_HWQ_A_DEFAULT && QPlan.Priority == 0u && QPlan.RingSize == 0x10000u,
        "长度 0 -> 缺省优先级 0、环 64 KiB");
  Check(RkgHwQueuePrivPlan(15u, RKG_HWQ_PRIV_MAGIC, RKG_HWQ_PRIV_VERSION, 0u, 0u, 0x10000u, 1u, &QPlan) ==
        RKG_HWQ_R_SHORT && QPlan.Action == RKG_HWQ_A_REJECT, "长度 15（短一字节）-> 拒绝，字段不看");
  Check(RkgHwQueuePrivPlan(16u, RKG_HWQ_PRIV_MAGIC, RKG_HWQ_PRIV_VERSION, 0u, 15u, 0x2000u, 1u, &QPlan) ==
        RKG_HWQ_R_OK && QPlan.Action == RKG_HWQ_A_USE_PRIV && QPlan.Priority == 15u && QPlan.RingSize == 0x2000u,
        "长度 16、优先级 15、环 8 KiB -> 按私有数据建");
  Check(RkgHwQueuePrivPlan(32u, RKG_HWQ_PRIV_MAGIC, RKG_HWQ_PRIV_VERSION, 0u, 3u, 0x10000u, 1u, &QPlan) ==
        RKG_HWQ_R_OK && QPlan.Action == RKG_HWQ_A_USE_PRIV, "长度 32（超长）-> 取前缀");
  Check(RkgHwQueuePrivPlan(16u, 0x11223344u, RKG_HWQ_PRIV_VERSION, 0u, 0u, 0x10000u, 1u, &QPlan) == RKG_HWQ_R_FIELDS,
        "魔法数不对 -> 拒绝");
  Check(RkgHwQueuePrivPlan(16u, RKG_HWQ_PRIV_MAGIC, 9u, 0u, 0u, 0x10000u, 1u, &QPlan) == RKG_HWQ_R_FIELDS,
        "版本不对 -> 拒绝");
  Check(RkgHwQueuePrivPlan(16u, RKG_HWQ_PRIV_MAGIC, RKG_HWQ_PRIV_VERSION, 0xFFFFu, 0u, 0x10000u, 1u, &QPlan) ==
        RKG_HWQ_R_FIELDS, "标志位非 0（保留位全 1）-> 拒绝");
  Check(RkgHwQueuePrivPlan(16u, RKG_HWQ_PRIV_MAGIC, RKG_HWQ_PRIV_VERSION, 0u, 16u, 0x10000u, 1u, &QPlan) ==
        RKG_HWQ_R_PRIO, "优先级 16（> CSF 的 15）-> 拒绝");
  Check(RkgHwQueuePrivPlan(16u, RKG_HWQ_PRIV_MAGIC, RKG_HWQ_PRIV_VERSION, 0u, 0u, 0x10000u, 0u, &QPlan) ==
        RKG_HWQ_R_RING, "环长核对不过（调用方给 0）-> 拒绝");
  // 环长的三种非法值（未定取值档）：太小、非 2 的幂、超上限——核对结果经 JsRingSizeValid 给
  {
    static const uint32_t BadRings[] = { 0x800u, 0x1800u, 0x20000u };

    for (i = 0; i < sizeof(BadRings) / sizeof(BadRings[0]); i++) {
      Check(RkgHwQueuePrivPlan(16u, RKG_HWQ_PRIV_MAGIC, RKG_HWQ_PRIV_VERSION, 0u, 0u, BadRings[i],
                               (JsRingSizeValid(BadRings[i]) != 0) ? 1u : 0u, &QPlan) == RKG_HWQ_R_RING,
            "环长 0x%x（< 4 KiB / 非 2 的幂 / > 64 KiB）-> 拒绝", BadRings[i]);
    }
    Check(JsRingSizeValid(0x1000u) != 0 && JsRingSizeValid(0x10000u) != 0, "环长 4 KiB 与 64 KiB 合格（同一条规则）");
  }
  Check(RkgHwQueuePrivPlan(0u, 0u, 0u, 0u, 0u, 0u, 0u, NULL) == RKG_HWQ_R_OK, "出参为空 -> 回 OK 不写");

  // 4. 四个建毁 DDI 的名字（"stop device: ddi counts" 行）
  Check(strcmp(RkgHwDdiName(RKG_HWDDI_CREATEHWCONTEXT), "CreateHwContext") == 0 &&
        strcmp(RkgHwDdiName(RKG_HWDDI_DESTROYHWCONTEXT), "DestroyHwContext") == 0 &&
        strcmp(RkgHwDdiName(RKG_HWDDI_CREATEHWQUEUE), "CreateHwQueue") == 0 &&
        strcmp(RkgHwDdiName(RKG_HWDDI_DESTROYHWQUEUE), "DestroyHwQueue") == 0,
        "四个 DDI 的名字与 DriverInitialization 的字段名一致");
  Check(strcmp(RkgHwDdiName(RKG_HWDDI_COUNT), "?") == 0 && strcmp(RkgHwDdiName(0xFFFFFFFFu), "?") == 0,
        "越界的下标回 \"?\"");
}

// =====================================================================================================================
// 挂起请求一律异步（RkgErSuspendPlan 的 WAIT / ESCALATE / RESET）。
// 板上 10-31：benchncnn 的 vision_transformer 上，固件对着色器任务要 40～110 ms 才确认 SUSPEND，驱动只等 100 ms，
// 超时判引擎死，整卡复位、6 组丢失。同一程序成功的确认是 41226 us；两次失败在 111489 us、105883 us 时还没确认，
// 都没有 CS 致命错误或故障。异步等待里确认的挂起实测 147442～255245 us。这些值原样输入，都不判引擎无响应。
// =====================================================================================================================

void
TestMidSuspendWait (void)
{
  RKG_ER_SUSPEND_INPUT  In;
  const uint64_t        Limit = RKG_CSG_SUSPEND_TIMEOUT_US;
  const uint64_t        Answer = 900000u;              // 与 render.h 的 RKG_PREEMPT_ANSWER_LIMIT_US 同值（内核头不进单测）
  static const uint64_t Board[] = { 41226u, 80995u, 105883u, 111489u, 147442u, 255245u };
  uint32_t              i;

  Section("mid-suspend-wait");

  // 固件确认上限：kbase 的 csg_suspend_timeout_ms（固件 4000 ms + 主机余量 100 ms）
  Check(Limit == 4100000u, "固件确认上限 = 4000 ms + 100 ms = 4100000 us");
  Check(Limit > Answer, "固件确认上限大于向系统回报的期限 %llu us：带抢占位的请求按回报期限先升级", (unsigned long long)Answer);

  // 板上原值：0xc00000b5 acked 00000000 state 1（ACTIVE），没有故障：都不判引擎死，也不升级。
  memset(&In, 0, sizeof(In));
  In.Status = (int32_t)0xC00000B5;                     // STATUS_IO_TIMEOUT
  In.Acked = 0;                                        // 状态域一个值都没等到
  In.State = RKG_ER_GROUP_ACTIVE;
  In.LimitUs = Limit;
  for (i = 0; i < sizeof(Board) / sizeof(Board[0]); i++) {
    In.WaitedUs = Board[i];
    Check(RkgErSuspendPlan(&In) == RKG_ER_SUSPEND_WAIT, "[board] 实测确认时长内没确认、无故障：继续等，不判引擎死");
  }
  In.LimitUs = Answer;                                 // 带中途抢占位的请求取回报期限
  for (i = 0; i < sizeof(Board) / sizeof(Board[0]); i++) {
    In.WaitedUs = Board[i];
    Check(RkgErSuspendPlan(&In) == RKG_ER_SUSPEND_WAIT, "[board] 抢占的回报期限内：实测确认时长都还在等");
  }
  In.LimitUs = Limit;
  In.WaitedUs = Limit - 1u;                            // 上限前一刻
  Check(RkgErSuspendPlan(&In) == RKG_ER_SUSPEND_WAIT, "差 1 us 到上限：仍然等，不判引擎死");

  // 之后确认：板上实测的确认时长都按 OK 收尾。
  In.Status = 0;                                       // STATUS_SUCCESS
  In.Acked = RKG_ER_CSG_STATE_MASK;
  In.State = RKG_ER_GROUP_SUSPENDED;
  for (i = 0; i < sizeof(Board) / sizeof(Board[0]); i++) {
    In.WaitedUs = Board[i];
    Check(RkgErSuspendPlan(&In) == RKG_ER_SUSPEND_OK, "[board] 实测确认时长内确认：按 OK 收尾");
  }

  // 等待期间出致命错误（板上原值 exception 0x4a = CS_CALL_STACK_OVERFLOW）：按 FATAL 收尾，不判引擎死。
  In.Status = (int32_t)0xC00000B5;
  In.Acked = 0;
  In.State = RKG_ER_GROUP_ACTIVE;
  In.WaitedUs = 111489;
  In.FatalCs = 1u;
  In.FatalCode = 0x4a;
  Check(RkgErSuspendPlan(&In) == RKG_ER_SUSPEND_FATAL, "等待中出现 exception 0x4a：按 FATAL 收尾");
  In.FatalCs = 0;
  In.FatalCode = 0;

  // 到上限：升级为终止这个 CSG。等于上限也算到。
  In.WaitedUs = Limit;
  Check(RkgErSuspendPlan(&In) == RKG_ER_SUSPEND_ESCALATE, "等满固件上限仍没确认：升级为终止");
  In.WaitedUs = Limit + 100000u;
  Check(RkgErSuspendPlan(&In) == RKG_ER_SUSPEND_ESCALATE, "超过固件上限：升级为终止");
  In.LimitUs = Answer;
  In.WaitedUs = Answer;
  Check(RkgErSuspendPlan(&In) == RKG_ER_SUSPEND_ESCALATE, "抢占的回报期限到：提前升级为终止");
  In.LimitUs = Limit;

  // TDR 已在进行 / 引擎已判死：不再等，交给复位（不判死、不排复位）。
  In.WaitedUs = 111489;
  In.TdrActive = 1;
  Check(RkgErSuspendPlan(&In) == RKG_ER_SUSPEND_RESET, "TDR 已在进行：不再等，交给复位");
  In.TdrActive = 0;
  In.Faulted = 1;
  Check(RkgErSuspendPlan(&In) == RKG_ER_SUSPEND_RESET, "引擎已判死：交给复位");
  In.Faulted = 0;
}

// =====================================================================================================================
// KMD-HWS-SUB hwq submit：SubmitCommandToHwQueue 的入参判定、入队路由与进度栅栏的顺序（hwq.h / hwq_calc.c）。
//   判定的三组输入：DMA 缓冲（地址 64 B 对齐、长度 8 的倍数、长度非 0）、私有数据（长度 0 / 56 = 头 + 一个子队列项 /
//   55 = 短一字节 / 超长，乘字段不合格、QueueCount、流与 DMA 参数、LatestFlush 的 bit24..30）、进度栅栏（空、不对齐、
//   号 0）。DMA 地址的 64 B 对齐沿用现有提交对 StreamAddr 的规则（ddi.c 的 RkgSubmitUser）。
//   这一族 DDI 还没上过板，系统会送什么私有数据未查到——按 RKG_SUB_PRIV 的语义输入设想值，另把"未定"档
//   （LatestFlush 的 bit24..30 每一位）与边界值（缓冲 0 字节、栅栏号 0、栅栏值 0）各输入一遍。
// =====================================================================================================================

void
TestHwqSubmit (void)
{
  const uint64_t Dma = 0x10000000ull;                // 64 B 对齐的 GPU VA
  const uint64_t Fence = 0x20000000ull;              // 8 B 对齐的内核 CPU VA
  const uint64_t Size = 0x100u;
  RKG_HWQ_SUB_PLAN Plan;
  uint32_t bit;

  Section("KMD-HWS-SUB hwq submit");

  // 私有数据的长度口径（提交沿用 RKG_SUB_PRIV 的格式，只许一个子队列项）
  Check(RKG_HWQ_SUB_PRIV_BYTES == 16u + sizeof(RKG_SUB_QUEUE) && RKG_HWQ_SUB_PRIV_BYTES == 56u,
        "提交的私有数据长度 = RKG_SUB_PRIV 头 16 B + 一个子队列项 40 B = 56 B");

  // 1. 合格的一笔：没有私有数据（缺省 flush 0），进度栅栏号 1
  Check(RkgHwqSubmitPlan(Dma, Size, 0u, 0u, 0u, 0u, 0u, 0ull, 0ull, 0u, Fence, 1ull, &Plan) == RKG_HWQ_SUB_R_OK &&
        Plan.Action == RKG_HWQ_SUB_A_ACCEPT && Plan.LatestFlush == 0u && Plan.Flags == 0u,
        "DMA 0x10000000+256、没有私有数据、栅栏 1 -> 收，flush 缺省 0");
  // 合格的私有数据：56 字节、一个子队列项、StreamAddr / StreamSize 与 DMA 一致
  Check(RkgHwqSubmitPlan(Dma, Size, RKG_HWQ_SUB_PRIV_BYTES, RKG_SUB_PRIV_MAGIC, RKG_SUB_PRIV_VERSION, 0u, 1u,
                         Dma, Size, 0x10u, Fence, 2ull, &Plan) == RKG_HWQ_SUB_R_OK &&
        Plan.Action == RKG_HWQ_SUB_A_ACCEPT && Plan.LatestFlush == 0x10u,
        "私有数据 56 B、flush 0x10 -> 收，flush 原样");
  // 超长只取前缀（头 + 一个子队列项），与建队列同一条规则
  Check(RkgHwqSubmitPlan(Dma, Size, 400u, RKG_SUB_PRIV_MAGIC, RKG_SUB_PRIV_VERSION, 0u, 1u, Dma, Size, 0u, Fence,
                         3ull, &Plan) == RKG_HWQ_SUB_R_OK && Plan.Action == RKG_HWQ_SUB_A_ACCEPT,
        "私有数据 400 B（超长）-> 取前缀，收");

  // 2. DMA 三样：地址未 64 B 对齐、长度不是 8 的倍数、长度 0
  Check(RkgHwqSubmitPlan(Dma + 8u, Size, 0u, 0u, 0u, 0u, 0u, 0ull, 0ull, 0u, Fence, 1ull, &Plan) ==
        RKG_HWQ_SUB_R_DMA_ALIGN && Plan.Action == RKG_HWQ_SUB_A_REJECT,
        "DMA 地址低 4 位 = 8（未 64 B 对齐）-> 拒绝");
  Check(RkgHwqSubmitPlan(Dma + 4u, Size, 0u, 0u, 0u, 0u, 0u, 0ull, 0ull, 0u, Fence, 1ull, &Plan) ==
        RKG_HWQ_SUB_R_DMA_ALIGN, "DMA 地址低 3 位 = 4 -> 拒绝");
  Check(RkgHwqSubmitPlan(Dma, 0x104u, 0u, 0u, 0u, 0u, 0u, 0ull, 0ull, 0u, Fence, 1ull, &Plan) ==
        RKG_HWQ_SUB_R_DMA_SIZE, "DMA 长度 260（不是 8 的倍数）-> 拒绝");
  Check(RkgHwqSubmitPlan(Dma, 0u, 0u, 0u, 0u, 0u, 0u, 0ull, 0ull, 0u, Fence, 1ull, &Plan) ==
        RKG_HWQ_SUB_R_DMA_ZERO, "DMA 长度 0（硬件队列没有空提交）-> 拒绝");
  Check(RkgHwqSubmitPlan(Dma, 0u, RKG_HWQ_SUB_PRIV_BYTES, RKG_SUB_PRIV_MAGIC, RKG_SUB_PRIV_VERSION, 0u, 1u, Dma, 0u, 0u,
                         Fence, 1ull, &Plan) == RKG_HWQ_SUB_R_DMA_ZERO,
        "DMA 长度 0 且私有数据合格 -> 仍拒绝（先核 DMA）");

  // 3. 私有数据的长度四档 × 字段：字段不合格的取值按头文件语义逐个输入
  Check(RkgHwqSubmitPlan(Dma, Size, 55u, RKG_SUB_PRIV_MAGIC, RKG_SUB_PRIV_VERSION, 0u, 1u, Dma, Size, 0u, Fence, 1ull,
                         &Plan) == RKG_HWQ_SUB_R_PRIV_SHORT, "私有数据 55 B（短一字节）-> 拒绝，字段不看");
  Check(RkgHwqSubmitPlan(Dma, Size, 55u, 0x12345678u, 99u, 0xFFFFu, 0u, 0ull, 0ull, 0u, Fence, 1ull, &Plan) ==
        RKG_HWQ_SUB_R_PRIV_SHORT, "私有数据 55 B 且字段全不对 -> 仍按长度拒绝");
  Check(RkgHwqSubmitPlan(Dma, Size, 56u, 0x12345678u, RKG_SUB_PRIV_VERSION, 0u, 1u, Dma, Size, 0u, Fence, 1ull, &Plan) ==
        RKG_HWQ_SUB_R_PRIV_FIELDS, "魔法数不对 -> 拒绝");
  Check(RkgHwqSubmitPlan(Dma, Size, 56u, RKG_SUB_PRIV_MAGIC, 2u, 0u, 1u, Dma, Size, 0u, Fence, 1ull, &Plan) ==
        RKG_HWQ_SUB_R_PRIV_FIELDS, "版本不对 -> 拒绝");
  Check(RkgHwqSubmitPlan(Dma, Size, 56u, RKG_SUB_PRIV_MAGIC, RKG_SUB_PRIV_VERSION, 0xFFFFu, 1u, Dma, Size, 0u, Fence, 1ull,
                         &Plan) == RKG_HWQ_SUB_R_PRIV_FIELDS, "标志位非 0（EMPTY_SYNC / PRESENT_BLT）-> 拒绝");
  Check(RkgHwqSubmitPlan(Dma, Size, 56u, RKG_SUB_PRIV_MAGIC, RKG_SUB_PRIV_VERSION, 0u, 0u, Dma, Size, 0u, Fence, 1ull,
                         &Plan) == RKG_HWQ_SUB_R_PRIV_QUEUE, "QueueCount 0 -> 拒绝");
  Check(RkgHwqSubmitPlan(Dma, Size, 56u, RKG_SUB_PRIV_MAGIC, RKG_SUB_PRIV_VERSION, 0u, 2u, Dma, Size, 0u, Fence, 1ull,
                         &Plan) == RKG_HWQ_SUB_R_PRIV_QUEUE, "QueueCount 2 -> 拒绝（一条提交只对一个硬件队列）");
  Check(RkgHwqSubmitPlan(Dma, Size, 56u, RKG_SUB_PRIV_MAGIC, RKG_SUB_PRIV_VERSION, 0u, 1u, Dma + 64u, Size, 0u, Fence, 1ull,
                         &Plan) == RKG_HWQ_SUB_R_PRIV_STREAM, "私有数据的 StreamAddr 与 DMA 不同 -> 拒绝");
  Check(RkgHwqSubmitPlan(Dma, Size, 56u, RKG_SUB_PRIV_MAGIC, RKG_SUB_PRIV_VERSION, 0u, 1u, Dma, Size + 8u, 0u, Fence, 1ull,
                         &Plan) == RKG_HWQ_SUB_R_PRIV_STREAM, "私有数据的 StreamSize 与 DMA 不同 -> 拒绝");
  // LatestFlush 的 bit24..30 逐位输入（第一版恒 0，这七位"未定"）
  for (bit = 24u; bit <= 30u; bit++) {
    Check(RkgHwqSubmitPlan(Dma, Size, 56u, RKG_SUB_PRIV_MAGIC, RKG_SUB_PRIV_VERSION, 0u, 1u, Dma, Size,
                           1u << bit, Fence, 1ull, &Plan) == RKG_HWQ_SUB_R_PRIV_FLUSH,
          "LatestFlush 的 bit%u 置位 -> 拒绝", bit);
  }
  // bit31 不在屏蔽范围（现有提交只核 bit24..30），原样保留进作业
  Check(RkgHwqSubmitPlan(Dma, Size, 56u, RKG_SUB_PRIV_MAGIC, RKG_SUB_PRIV_VERSION, 0u, 1u, Dma, Size, 0x80000000u, Fence,
                         1ull, &Plan) == RKG_HWQ_SUB_R_OK && Plan.LatestFlush == 0x80000000u,
        "LatestFlush 的 bit31 不在保留范围 -> 收，原样带走");

  // 4. 进度栅栏：内核 CPU 映射空、未 8 字节对齐、号 0（写 0 不推进任何提交）
  Check(RkgHwqSubmitPlan(Dma, Size, 0u, 0u, 0u, 0u, 0u, 0ull, 0ull, 0u, 0ull, 1ull, &Plan) == RKG_HWQ_SUB_R_FENCE_VA,
        "进度栅栏的 CPU 映射为空 -> 拒绝");
  Check(RkgHwqSubmitPlan(Dma, Size, 0u, 0u, 0u, 0u, 0u, 0ull, 0ull, 0u, Fence + 4u, 1ull, &Plan) ==
        RKG_HWQ_SUB_R_FENCE_VA, "进度栅栏的 CPU 映射未 8 字节对齐（64 位原子写要求）-> 拒绝");
  Check(RkgHwqSubmitPlan(Dma, Size, 0u, 0u, 0u, 0u, 0u, 0ull, 0ull, 0u, Fence, 0ull, &Plan) == RKG_HWQ_SUB_R_FENCE_ID,
        "进度栅栏号 0 -> 拒绝");
  Check(RkgHwqSubmitPlan(Dma, Size, 0u, 0u, 0u, 0u, 0u, 0ull, 0ull, 0u, Fence, 0xFFFFFFFFFFFFFFFFull, &Plan) ==
        RKG_HWQ_SUB_R_OK && Plan.Action == RKG_HWQ_SUB_A_ACCEPT, "进度栅栏号 UINT64_MAX -> 收");
  Check(RkgHwqSubmitPlan(0u, 0u, 0u, 0u, 0u, 0u, 0u, 0ull, 0ull, 0u, 0ull, 0ull, NULL) == RKG_HWQ_SUB_R_OK,
        "出参为空 -> 回 OK 不写");

  // 5. 入队路由：组能收活且队列号还在才进待发链，否则当场作废
  Check(RkgHwqSubmitRoute(1u, 1u) == RKG_HWQ_ROUTE_PENDING, "组能收活、队列在 -> 待发链");
  Check(RkgHwqSubmitRoute(0u, 1u) == RKG_HWQ_ROUTE_CANCEL, "组不能收活（销毁 / 判死 / 冷丢失）-> 作废");
  Check(RkgHwqSubmitRoute(1u, 0u) == RKG_HWQ_ROUTE_CANCEL, "队列号已拆 -> 作废");
  Check(RkgHwqSubmitRoute(0u, 0u) == RKG_HWQ_ROUTE_CANCEL, "两者都不成立 -> 作废");
  Check(RkgHwqSubmitRoute(2u, 3u) == RKG_HWQ_ROUTE_PENDING, "非 0 即真（与调用方的布尔口径一致）");

  // 6. 进度栅栏只按序前进：同一队列乱序完成（5、3、7、7、2、9）只写 5、7、9
  {
    static const uint64_t Done[] = { 5ull, 3ull, 7ull, 7ull, 2ull, 9ull };
    static const uint64_t Want[] = { 5ull, 0ull, 7ull, 0ull, 0ull, 9ull };
    uint64_t Cur = 0;
    uint32_t i;

    for (i = 0; i < sizeof(Done) / sizeof(Done[0]); i++) {
      uint64_t Write = 0xDEADBEEFull;
      uint32_t Adv = RkgHwqProgressAdvance(Cur, Done[i], &Write);

      if (Want[i] != 0ull) {
        Check(Adv == 1u && Write == Want[i], "完成 %llu、当前 %llu -> 写 %llu", Done[i], Cur, Want[i]);
        Cur = Write;
      } else {
        Check(Adv == 0u, "完成 %llu、当前 %llu -> 不写（乱序或重复）", Done[i], Cur);
      }
    }
    Check(RkgHwqProgressAdvance(~0ull, 1ull, NULL) == 0u, "当前值 UINT64_MAX -> 不再写（不回绕）");
    Check(RkgHwqProgressAdvance(0u, 0u, NULL) == 0u, "完成值 0 -> 不写");
    Check(RkgHwqProgressAdvance(1u, 2u, NULL) == 1u, "要写时出参可以为空（只问写不写）");
  }

  // 7. 计数名与原因名（"stop device: ddi counts" 行）
  // HwDdi 从 5 槽扩到 8 槽（多了优先级带的三个 DDI），这里跟着核对总数与后三个名字。
  // 再扩到 10（挂起恢复两个 DDI），上界改按"至少 8"核，具体编号在 H46 里核。
  Check(strcmp(RkgHwDdiName(RKG_HWDDI_SUBMITCOMMANDTOHWQUEUE), "SubmitCommandToHwQueue") == 0 &&
        RKG_HWDDI_COUNT >= 8u, "第五个 DDI 的名字与字段名一致，计数槽至少 8 个（T4 起）");
  Check(strcmp(RkgHwDdiName(RKG_HWDDI_SETUPPRIORITYBANDS), "SetupPriorityBands") == 0 &&
        strcmp(RkgHwDdiName(RKG_HWDDI_NOTIFYFOCUSPRESENT), "NotifyFocusPresent") == 0 &&
        strcmp(RkgHwDdiName(RKG_HWDDI_SETCONTEXTSCHEDULING), "SetContextSchedulingProperties") == 0,
        "优先级带三个 DDI 的名字与 DriverInitialization 的字段名一致");
  Check(strcmp(RkgHwDdiName(RKG_HWDDI_COUNT), "?") == 0, "越界的下标仍回 \"?\"");
  Check(strcmp(RkgHwqSubReasonName(RKG_HWQ_SUB_R_OK), "accepted") == 0 &&
        strcmp(RkgHwqSubReasonName(RKG_HWQ_SUB_R_DMA_ALIGN), "the DMA buffer address is not 64-byte aligned") == 0,
        "收到的原因名与对齐拒绝的原因名");
  Check(strcmp(RkgHwqSubReasonName(0xFFFFFFFFu), "?") == 0, "不认识的原因值回 \"?\"");
}

// =====================================================================================================================
// KMD-HWS-SUB hwq report：完成与故障上报的判定（hwq.h / hwq_calc.c）。
//   页错误归属：软件调度的包照旧报 DMA_PAGE_FAULTED；硬件队列的作业报 HWQUEUE_PAGE_FAULTED，带 64 位进度值与
//   运行时队列句柄；候选里没有肇事作业时置 FENCE_INVALID 并载组的硬件上下文（HW_CONTEXT_VALID），
//   连硬件上下文都没有就不报（系统对 FENCE_INVALID 认不出归属时判 0x119 子类型 0xD）。
//   看门狗超时：只在已声明硬件调度、本次由没判死变成已判死、且原因是固件 ping 超时时报 GPU_ENGINE_TIMEOUT。
//   超时那一族还没上过板：原因值用 reset.c 的原因表（1 = ping 超时，2..8 是别的复位原因）[推断]。
//   进度值除下面开发板实测的 1 之外，按 SDK 的 UINT64 边界（0、UINT64_MAX）与载荷的"未定"哨兵输入。
// =====================================================================================================================

void
TestHwqReport (void)
{
  RKG_HWQ_FAULT_PLAN Plan;

  Section("KMD-HWS-SUB hwq report");

  // 0. 归属判定的两个取值（0 = 软件调度照旧、1 = 硬件队列；载荷分支按这两个数走）
  Check(RKG_HWQ_FAULT_DMA == 0u && RKG_HWQ_FAULT_HWQUEUE == 1u, "页错误归属：0 = DMA、1 = HWQUEUE");

  // 1. 软件调度（HwSchActive 0）：原中断不变，Plan 不带进度值与句柄
  Check(RkgHwqFaultPlan(0u, 0ull, 0ull, 0u, 0ull, &Plan) == RKG_HWQ_FAULT_DMA && Plan.Kind == RKG_HWQ_FAULT_DMA &&
        Plan.FenceInvalid == 0u && Plan.HwContextValid == 0u && Plan.Report == 1u,
        "软件调度 + 没有肇事作业 -> 照旧报 DMA_PAGE_FAULTED");
  Check(RkgHwqFaultPlan(0u, 7ull, 0x1000ull, 0u, 0x2000ull, &Plan) == RKG_HWQ_FAULT_DMA && Plan.Progress == 0ull &&
        Plan.RtHandle == 0ull && Plan.HwContextValid == 0u,
        "软件调度即使外面给了作业值也不带（不串到硬件队列的载荷）");
  Check(RkgHwqFaultPlan(1u, 5ull, 0x1234ull, 0u, 0ull, &Plan) == RKG_HWQ_FAULT_HWQUEUE,
        "找到硬件队列的作业时即使开关已关也仍报 HWQUEUE（防御，不退回 DMA）");

  // 2. 硬件队列的作业：进度值 64 位原样带出，句柄原样带出。两个取值都是开发板实测：进度值 1 取自日志环的
  //    "hwq: submit to hw queue FFFF8E05A56591A0 (group 4122 cs 1): progress fence 1"，队列句柄 0xFFFF8E05A6540BF0
  //    取自该队列的 _RKG_HWQ.hRtHwQueue。那次故障时在飞表为空（"sched: group 4122 on faulting VM 95:
  //    FATAL_FAULT (faulted fence 0, none in flight)"），因此这条核对的是提交侧的实际取值。
  Check(RkgHwqFaultPlan(1u, 1ull, 0xFFFF8E05A6540BF0ull, 1u, 0ull, &Plan) == RKG_HWQ_FAULT_HWQUEUE &&
        Plan.Kind == RKG_HWQ_FAULT_HWQUEUE && Plan.Progress == 1ull && Plan.RtHandle == 0xFFFF8E05A6540BF0ull &&
        Plan.FenceInvalid == 0u && Plan.HwContextValid == 0u && Plan.Report == 1u,
        "开发板实测（进度值 1、队列句柄 FFFF8E05A6540BF0）-> 载队列句柄，不带 FENCE_INVALID、不载硬件上下文");
  Check(RkgHwqFaultPlan(1u, 5ull, 0x1234ull, 1u, 0ull, &Plan) == RKG_HWQ_FAULT_HWQUEUE && Plan.Progress == 5ull &&
        Plan.RtHandle == 0x1234ull && Plan.FenceInvalid == 0u, "进度值 5、队列句柄 0x1234 -> HWQUEUE_PAGE_FAULTED");
  Check(RkgHwqFaultPlan(1u, 0x100000001ull, 0xFFFFFFFFFFFFFFFFull, 1u, 0ull, &Plan) == RKG_HWQ_FAULT_HWQUEUE &&
        Plan.Progress == 0x100000001ull && Plan.RtHandle == 0xFFFFFFFFFFFFFFFFull,
        "进度值 2^32+1 不截成 32 位、句柄全 1 原样带出");
  Check(RkgHwqFaultPlan(1u, 0xFFFFFFFFFFFFFFFFull, 1ull, 1u, 0ull, &Plan) == RKG_HWQ_FAULT_HWQUEUE &&
        Plan.Progress == 0xFFFFFFFFFFFFFFFFull, "进度值 UINT64_MAX（载荷\"未知\"哨兵同值）原样带出");

  // 3. 没有肇事作业：硬件调度下仍报 HWQUEUE，置 FENCE_INVALID 并载组的硬件上下文（HW_CONTEXT_VALID）。
  //    系统在 VidSchiProcessHwQueuePageFaultedDpc 里只认这两条：FENCE_INVALID 时联合体里必须是硬件上下文
  //    （HW_CONTEXT_VALID）或进程句柄（PROCESS_HANDLE_VALID 也要带复位位才算），否则判 0x119 子类型 0xD。
  //    硬件上下文句柄 0xFFFF8E05A629A470 是开发板实测（组的 _RKG_CONTEXT.hRtContext）。
  Check(RkgHwqFaultPlan(0u, 0ull, 0ull, 1u, 0xFFFF8E05A629A470ull, &Plan) == RKG_HWQ_FAULT_HWQUEUE &&
        Plan.Kind == RKG_HWQ_FAULT_HWQUEUE && Plan.FenceInvalid == 1u && Plan.HwContextValid == 1u &&
        Plan.HwContext == 0xFFFF8E05A629A470ull && Plan.RtHandle == 0ull && Plan.Progress == 0ull && Plan.Report == 1u,
        "硬件调度 + 没有肇事作业 + 有组的硬件上下文 -> FENCE_INVALID + HW_CONTEXT_VALID，仍报");
  Check(RkgHwqFaultPlan(1u, 0ull, 0x1234ull, 1u, 0x2000ull, &Plan) == RKG_HWQ_FAULT_HWQUEUE &&
        Plan.FenceInvalid == 1u && Plan.HwContextValid == 1u && Plan.HwContext == 0x2000ull && Plan.RtHandle == 0ull &&
        Plan.Progress == 0ull, "有作业但进度值没找到 -> 同样改载硬件上下文，不载队列句柄");
  Check(RkgHwqFaultPlan(1u, 9ull, 0ull, 1u, 0x2000ull, &Plan) == RKG_HWQ_FAULT_HWQUEUE && Plan.FenceInvalid == 1u &&
        Plan.HwContextValid == 1u && Plan.RtHandle == 0ull, "队列句柄 0（已拆）-> FENCE_INVALID + 硬件上下文");
  Check(RkgHwqFaultPlan(0u, 0ull, 0ull, 1u, 0ull, &Plan) == RKG_HWQ_FAULT_HWQUEUE && Plan.FenceInvalid == 1u &&
        Plan.HwContextValid == 0u && Plan.Report == 0u,
        "硬件调度 + 连硬件上下文都没有 -> 不报（报出去系统就判 0x119/0xD）");
  Check(RkgHwqFaultPlan(1u, 3ull, 1ull, 0u, 0ull, NULL) == RKG_HWQ_FAULT_DMA, "出参为空 -> 回 DMA 不写");

  // 4. 看门狗判超时：硬件调度 + 本次由 0 变 1 + 原因 1（固件 ping 超时）才报
  Check(RkgHwqTimeoutPlan(1u, 0u, 1u, 1u, 1u) == 1u, "HwSchActive 1、0 -> 1、原因 1 -> 报 GPU_ENGINE_TIMEOUT");
  Check(RkgHwqTimeoutPlan(0u, 0u, 1u, 1u, 1u) == 0u, "软件调度（HwSchActive 0）-> 不报，VidSch 照旧走 TDR");
  Check(RkgHwqTimeoutPlan(1u, 1u, 1u, 1u, 1u) == 0u, "已判死（不是本次跳变）-> 不重报");
  Check(RkgHwqTimeoutPlan(1u, 0u, 0u, 1u, 1u) == 0u, "看门狗没判超时 -> 不报");
  Check(RkgHwqTimeoutPlan(1u, 0u, 1u, 8u, 1u) == 0u, "原因 8（TDR）-> 不报");
  Check(RkgHwqTimeoutPlan(1u, 0u, 1u, 2u, 1u) == 0u, "原因 2（CSG ack 超时）-> 不报，由 VidSch 的 TDR 接手");
  Check(RkgHwqTimeoutPlan(1u, 0u, 1u, 6u, 1u) == 0u, "原因 6（MCU 页错误）-> 不报");
  Check(RkgHwqTimeoutPlan(2u, 0u, 1u, 1u, 1u) == 1u, "非 0 即真（与调用方的布尔口径一致）");
  Check(RkgHwqTimeoutPlan(1u, 5u, 1u, 1u, 1u) == 0u, "判死前状态非 0（已有故障）-> 不报");

  // 5. 肇事作业的挑法（RkgFaultCulpritPick）：候选是故障 VM 上在槽 ACTIVE 组的每个队列一项，Rank 写明依据
  //    （CS_FAULT 标错 > 覆盖取出点 > 在飞表头）。输入取开发板实测：进度栅栏 1（「progress fence 1 -> group 4130 CSG 0
  //    CS 1」）与运行时队列句柄 0xFFFFAD8820C1D990（「create hw queue … rt FFFFAD8820C1D990」），
  //    软件调度的 fence 1874774、1874775（同一次运行）。
  {
    RKG_FAULT_CAND C[4];

    memset(C, 0, sizeof(C));
    Check(RkgFaultCulpritPick(C, 0u) == 0u, "no candidate (the in-flight lists are empty) -> Count (no culprit)");
    Check(RkgFaultCulpritPick(NULL, 3u) == 3u, "null candidate table -> Count (no culprit)");

    // 5a. 板上的现场：连续推入两笔（进度值 1、2），表头那一笔已退役（不在候选里），出错的是后一笔（2）：取出点落在
    //     第二笔的环区间里，候选就是它，报出的进度值是出错那一笔
    C[0].Rank = RKG_FAULT_RANK_EXTRACT;
    C[0].HwJob = 1u;
    C[0].Progress = 2ull;
    C[0].RtHandle = 0xFFFFAD8820C1D990ull;
    Check(RkgFaultCulpritPick(C, 1u) == 0u && C[0].Progress == 2ull,
          "[board] two pushes, the head retired, the second faults: the culprit is the job covering the extract (progress 2)");

    // 5b. CS_FAULT 标错的作业优先于别的队列的取出点与在飞表头
    memset(C, 0, sizeof(C));
    C[0].Rank = RKG_FAULT_RANK_HEAD;      C[0].FenceId = 1874774u;
    C[1].Rank = RKG_FAULT_RANK_EXTRACT;   C[1].FenceId = 1874776u;
    C[2].Rank = RKG_FAULT_RANK_CSFAULT;   C[2].FenceId = 1874775u;
    Check(RkgFaultCulpritPick(C, 3u) == 2u, "[board] the job flagged by CS_FAULT (1874775) wins over an earlier in-flight head (1874774)");

    // 5c. 同一依据的两个软件调度作业取提交早的；回绕时按 32 位差值比
    memset(C, 0, sizeof(C));
    C[0].Rank = RKG_FAULT_RANK_HEAD; C[0].FenceId = 1874775u;
    C[1].Rank = RKG_FAULT_RANK_HEAD; C[1].FenceId = 1874774u;
    Check(RkgFaultCulpritPick(C, 2u) == 1u, "[board] two in-flight heads, no fault event: the earlier submission 1874774");
    C[0].FenceId = 2u;
    C[1].FenceId = 0xFFFFFFFEu;
    Check(RkgFaultCulpritPick(C, 2u) == 1u, "fence wrap: 0xFFFFFFFE is earlier than 2");

    // 5d. 硬件队列的进度值属于各自的队列，不比大小：同一依据时取候选顺序的前一项
    memset(C, 0, sizeof(C));
    C[0].Rank = RKG_FAULT_RANK_EXTRACT; C[0].HwJob = 1u; C[0].Progress = 9ull; C[0].RtHandle = 0x3000ull;
    C[1].Rank = RKG_FAULT_RANK_EXTRACT; C[1].HwJob = 1u; C[1].Progress = 7ull; C[1].RtHandle = 0x1000ull;
    Check(RkgFaultCulpritPick(C, 2u) == 0u, "two hardware queue jobs with the same rank: the first candidate, not the smaller progress");
    // 一个软件调度表头与一个硬件队列作业：依据相同时不整批放弃，取前一项
    C[0].HwJob = 0u; C[0].FenceId = 42u;
    Check(RkgFaultCulpritPick(C, 2u) == 0u, "a software head and a hardware job with the same rank: the first candidate");
    C[1].Rank = RKG_FAULT_RANK_CSFAULT;
    Check(RkgFaultCulpritPick(C, 2u) == 1u, "the hardware job flagged by CS_FAULT wins over the software head");
  }

  // 6. 归属来源：肇事的硬件队列作业 → 组的硬件上下文。入参的两样真实取值同上（进度栅栏 1、运行时队列句柄
  //    0xFFFFAD8820C1D990）；硬件上下文句柄取开发板实测的 _RKG_CONTEXT.hRtContext 0xFFFF8E05A629A470。AS5、va 0x111000、
  //    status 0x7cd002c3 是故障现场的字段，不进这个纯函数的入参（它们在 pagefault 行里）。
  {
    RKG_HWQ_FAULT_SRC Src;
    uint32_t          S = 0xDEADBEEF;

    // 6a. 板上的现场：肇事作业是硬件队列的那一笔（进度值 1、队列句柄 FFFFAD8820C1D990）
    memset(&Src, 0, sizeof(Src));
    Src.HwSchActive = 1u;
    Src.JobValid = 1u;
    Src.JobProgress = 1ull;
    Src.JobRtHandle = 0xFFFFAD8820C1D990ull;
    Src.JobRtLive = 1u;
    Check(RkgHwqFaultAttribute(&Src, &Plan, &S) == RKG_HWQ_FAULT_HWQUEUE && S == RKG_HWQ_FAULT_SRC_JOB &&
          Plan.Progress == 1ull && Plan.RtHandle == 0xFFFFAD8820C1D990ull && Plan.FenceInvalid == 0u &&
          Plan.HwContextValid == 0u && Plan.Report == 1u,
          "[board] culprit is the hardware queue job (progress 1 + runtime queue): no FENCE_INVALID");

    // 6b. 肇事作业与硬件上下文都在：载队列句柄（硬件上下文是最后手段）
    Src.HwContext = 0xFFFF8E05A629A470ull;
    Check(RkgHwqFaultAttribute(&Src, &Plan, &S) == RKG_HWQ_FAULT_HWQUEUE && S == RKG_HWQ_FAULT_SRC_JOB &&
          Plan.HwContextValid == 0u && Plan.RtHandle == 0xFFFFAD8820C1D990ull,
          "[board] job and hardware context both present -> the runtime queue is carried");

    // 6c. 没有肇事作业：载组的硬件上下文，置 FENCE_INVALID 与 HW_CONTEXT_VALID
    Src.JobValid = 0u;
    Check(RkgHwqFaultAttribute(&Src, &Plan, &S) == RKG_HWQ_FAULT_HWQUEUE && S == RKG_HWQ_FAULT_SRC_HWCTX &&
          Plan.FenceInvalid == 1u && Plan.HwContextValid == 1u && Plan.HwContext == 0xFFFF8E05A629A470ull,
          "[board] no culprit job -> the group's hardware context with FENCE_INVALID + HW_CONTEXT_VALID");

    // 6d. 作业只有一半（进度值或队列句柄缺一）不算一条来源：降级到硬件上下文，两样都没有时不报
    memset(&Src, 0, sizeof(Src));
    Src.HwSchActive = 1u;
    Src.JobValid = 1u;
    Src.JobProgress = 1ull;                          // 队列句柄 0：队列已拆
    Src.HwContext = 0x2000ull;
    Check(RkgHwqFaultAttribute(&Src, &Plan, &S) == RKG_HWQ_FAULT_HWQUEUE && S == RKG_HWQ_FAULT_SRC_HWCTX &&
          Plan.HwContextValid == 1u && Plan.HwContext == 0x2000ull && Plan.Report == 1u,
          "job with progress only (runtime queue 0) -> falls back to the hardware context, no half payload");
    memset(&Src, 0, sizeof(Src));
    Src.HwSchActive = 1u;
    Src.JobValid = 1u;
    Src.JobRtHandle = 0x1234ull;                     // 进度值 0：进度栅栏没给
    Check(RkgHwqFaultAttribute(&Src, &Plan, &S) == RKG_HWQ_FAULT_HWQUEUE && S == RKG_HWQ_FAULT_SRC_NONE &&
          Plan.Report == 0u, "job with the runtime queue only (progress 0), no hardware context -> not reported");

    // 6e. 软件调度：没有硬件队列作业时照旧报 DMA_PAGE_FAULTED；有硬件队列作业时仍按硬件队列上报
    memset(&Src, 0, sizeof(Src));
    Check(RkgHwqFaultAttribute(&Src, &Plan, &S) == RKG_HWQ_FAULT_DMA && S == RKG_HWQ_FAULT_SRC_NONE &&
          Plan.Kind == RKG_HWQ_FAULT_DMA, "software scheduling, no hardware queue job -> DMA_PAGE_FAULTED as before");
    Src.JobValid = 1u;
    Src.JobProgress = 5ull;
    Src.JobRtHandle = 0x1234ull;
    Src.JobRtLive = 1u;
    Check(RkgHwqFaultAttribute(&Src, &Plan, &S) == RKG_HWQ_FAULT_HWQUEUE && S == RKG_HWQ_FAULT_SRC_JOB &&
          Plan.Progress == 5ull, "software scheduling but the culprit is a hardware queue job -> HWQUEUE_PAGE_FAULTED");

    // 6g. 句柄在、进度值在，但它不是本设备启动之后为这个进程交来的那一个（队列已拆、设备重启过、或别的进程的队列）：
    //     系统在那个 DPC 里解不出队列对象、读空指针蓝屏 0xD1，所以不按它报——降级到硬件上下文，再没有就只记日志。
    memset(&Src, 0, sizeof(Src));
    Src.HwSchActive = 1u;
    Src.JobValid = 1u;
    Src.JobProgress = 1ull;
    Src.JobRtHandle = 0xFFFFA60B1C3DBB60ull;         // 转储里载荷填的那个值
    Src.HwContext = 0xFFFF8E05A629A470ull;
    Check(RkgHwqFaultAttribute(&Src, &Plan, &S) == RKG_HWQ_FAULT_HWQUEUE && S == RKG_HWQ_FAULT_SRC_HWCTX &&
          Plan.FenceInvalid == 1u && Plan.HwContextValid == 1u && Plan.HwContext == 0xFFFF8E05A629A470ull &&
          Plan.RtHandle == 0ull && Plan.Progress == 0ull && Plan.Report == 1u,
          "[board] job handle not live -> the group's hardware context, never the unknown queue handle");
    memset(&Src, 0, sizeof(Src));
    Src.HwSchActive = 1u;
    Src.JobValid = 1u;
    Src.JobProgress = 1ull;
    Src.JobRtHandle = 0xFFFFA60B1C3DBB60ull;
    Check(RkgHwqFaultAttribute(&Src, &Plan, &S) == RKG_HWQ_FAULT_HWQUEUE && S == RKG_HWQ_FAULT_SRC_NONE &&
          Plan.Report == 0u && Plan.RtHandle == 0ull && Plan.HwContextValid == 0u,
          "[board] job handle not live and no hardware context -> not reported (the 0xD1 stops here)");

    // 6f. 来源编号就是优先级，空入参与空出参（入参取板上那一笔肇事作业，句柄核得上）
    Check(RKG_HWQ_FAULT_SRC_NONE == 0u && RKG_HWQ_FAULT_SRC_JOB == 1u && RKG_HWQ_FAULT_SRC_HWCTX == 2u,
          "source numbers 0..2 are the priorities (NONE < JOB < HWCTX)");
    memset(&Src, 0, sizeof(Src));
    Src.JobValid = 1u;
    Src.JobProgress = 1ull;
    Src.JobRtHandle = 0xFFFFAD8820C1D990ull;
    Src.JobRtLive = 1u;
    S = 0xDEADBEEF;
    Check(RkgHwqFaultAttribute(NULL, &Plan, &S) == RKG_HWQ_FAULT_DMA && S == RKG_HWQ_FAULT_SRC_NONE && Plan.Report == 1u,
          "null input -> DMA, nothing for the hardware queue");
    Check(RkgHwqFaultAttribute(&Src, NULL, &S) == RKG_HWQ_FAULT_DMA && S == RKG_HWQ_FAULT_SRC_JOB,
          "null output -> DMA without a payload, the source is still filled");
    Check(RkgHwqFaultAttribute(&Src, &Plan, NULL) == RKG_HWQ_FAULT_HWQUEUE && Plan.Report == 1u,
          "the source output may be null (payload only)");
  }
}

// =====================================================================================================================
// KMD-HWS-PRIO hwq bands：优先级带与调度属性的判定（hwq.h / hwq_calc.c）。
//   带 → 档位与"排最前"：0～3 四个带逐一核对，另输入 4（DXGK_SCHEDULING_PRIORITY_BAND_COUNT，不是带）与
//   0xFFFFFFFF（不认识的枚举值）。REALTIME 的 rt level 取 0、31、32（32 超出 0..31）与 -1。
//   进程内优先级取 -7、+7（合法边界）与 -8、+8（越界）。量子取 0（用带缺省或引擎缺省）、1、9999、10000、10001、
//   1 s、超出 1 s 与 0xFFFFFFFFFFFFFFFF（极大值，不许溢出）。宽限期核对带缺省与"取两个字段较大者"。
//   这一族 DDI 还没上过板，系统送什么值未查到：按头文件的合法范围输入设想值，另把每个范围的边界两侧与
//   枚举的"不合法"值各输入一遍 [SDK: shared/d3dkmddi.h]。
// =====================================================================================================================

void
TestHwqBands (void)
{
  RKG_HWQ_BAND_PLAN Plan;
  uint64_t BandQ[4] = {0, 0, 0, 0};
  uint64_t BandG[4] = {0, 0, 0, 0};
  uint32_t Tier = 0xDEADBEEF, Front = 0xDEADBEEF;
  uint32_t Pct = 0;
  uint32_t i;

  Section("KMD-HWS-PRIO hwq bands");

  // 1. 100 ns → 毫秒：0 取缺省，其余向上取整；极大值钳在上限，不溢出
  Check(RkgHwqBandSliceMs(0ull, 50u) == 50u, "量子 0 -> 引擎缺省 50 ms");
  Check(RkgHwqBandSliceMs(0ull, 0u) == 0u, "量子 0、引擎关轮转（0）-> 0（保持不轮转）");
  Check(RkgHwqBandSliceMs(1ull, 50u) == 1u, "1 x100ns（0.1 us）-> 1 ms（向上取整，不足 1 ms 没有意义）");
  Check(RkgHwqBandSliceMs(9999ull, 50u) == 1u, "9999 x100ns -> 1 ms");
  Check(RkgHwqBandSliceMs(10000ull, 50u) == 1u, "10000 x100ns（1 ms）-> 1 ms");
  Check(RkgHwqBandSliceMs(10001ull, 50u) == 2u, "10001 x100ns -> 2 ms");
  Check(RkgHwqBandSliceMs(500000ull, 50u) == 50u, "500000 x100ns（50 ms）-> 50 ms");
  Check(RkgHwqBandSliceMs(10000000ull, 50u) == 1000u, "1 s -> 1000 ms（上限）");
  Check(RkgHwqBandSliceMs(10010000ull, 50u) == 1000u, "1.001 s -> 钳到 1000 ms");
  Check(RkgHwqBandSliceMs(0xFFFFFFFFFFFFFFFFull, 50u) == 1000u, "极大值 0xFFFFFFFFFFFFFFFF -> 1000 ms，不溢出");
  Check(RkgHwqBandSliceMs(0xFFFFFFFFFFFFFFFFull, 0u) == 1000u, "极大值、引擎缺省 0 -> 仍按入参算 1000 ms");

  // 2. 带 → 档位与排最前：IDLE 低、NORMAL 中、FOCUS 高、REALTIME 高且最前
  Check(RkgHwqBandTier(RKG_HWQ_BAND_IDLE, &Tier, &Front) == 1u && Tier == RKG_HWQ_TIER_LOW && Front == 0u,
        "带 0（IDLE）-> 低档，不排最前");
  Check(RkgHwqBandTier(RKG_HWQ_BAND_NORMAL, &Tier, &Front) == 1u && Tier == RKG_HWQ_TIER_MEDIUM && Front == 0u,
        "带 1（NORMAL）-> 中档，不排最前");
  Check(RkgHwqBandTier(RKG_HWQ_BAND_FOCUS, &Tier, &Front) == 1u && Tier == RKG_HWQ_TIER_HIGH && Front == 0u,
        "带 2（FOCUS）-> 高档，不排最前");
  Check(RkgHwqBandTier(RKG_HWQ_BAND_REALTIME, &Tier, &Front) == 1u && Tier == RKG_HWQ_TIER_HIGH && Front == 1u,
        "带 3（REALTIME）-> 高档且排最前");
  Tier = 0xDEADBEEF;
  Front = 0xDEADBEEF;
  Check(RkgHwqBandTier(RKG_HWQ_BAND_COUNT, &Tier, &Front) == 0u && Tier == 0xDEADBEEF && Front == 0xDEADBEEF,
        "带 4（DXGK_SCHEDULING_PRIORITY_BAND_COUNT）不是带：回 0，出参不写");
  Check(RkgHwqBandTier(0xFFFFFFFFu, &Tier, &Front) == 0u && Tier == 0xDEADBEEF,
        "带 0xFFFFFFFF（不认识的枚举值）：回 0，出参不写");
  Check(RkgHwqBandTier(RKG_HWQ_BAND_REALTIME, NULL, NULL) == 1u, "出参为空：仍回 1 不写");

  // 3. 带号非法时 Plan 拒绝并写原因
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_COUNT, 0, 0, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_BAND &&
        Plan.Action == RKG_HWQ_BAND_A_REJECT && Plan.Band == 4u && Plan.SliceMs == 0u,
        "带 4 -> 拒绝（Reason = the priority band is not 0..3），时间片 0");
  Check(RkgHwqBandPlan(0xFFFFFFFFu, 0, 0, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_BAND &&
        Plan.Action == RKG_HWQ_BAND_A_REJECT, "带 0xFFFFFFFF -> 拒绝");
  Check(RkgHwqBandPlan(0u, 0, 0, 0ull, 0ull, 0ull, NULL, NULL, 50u, NULL) == RKG_HWQ_BAND_R_OK,
        "出参为空 -> 回 OK 不写");

  // 4. 四个带依次落到档位；量子 0、没有带的缺省参数时取引擎的 50 ms
  for (i = 0; i < RKG_HWQ_BAND_COUNT; i++) {
    memset(&Plan, 0, sizeof(Plan));
    Check(RkgHwqBandPlan(i, 0, 0, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
          Plan.Action == RKG_HWQ_BAND_A_APPLY && Plan.Band == i && Plan.SliceMs == 50u && Plan.GraceMs == 0u &&
          Plan.FrontMost == ((i == RKG_HWQ_BAND_REALTIME) ? 1u : 0u),
          "带 0～3 收下：时间片缺省 50 ms、无宽限、只有 REALTIME 排最前（首条之外按同一行判）");
    if (i == 0u) {
      Check(Plan.Tier == RKG_HWQ_TIER_LOW, "带 0 落到低档");
    } else if (i == 1u) {
      Check(Plan.Tier == RKG_HWQ_TIER_MEDIUM, "带 1 落到中档");
    } else {
      Check(Plan.Tier == RKG_HWQ_TIER_HIGH, "带 2、3 落到高档（REALTIME 另带最前标志）");
    }
  }

  // 5. REALTIME 的 rt level：0、31 合法；32 与 -1 钳到边界并标记
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_REALTIME, 0, 0, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.RtLevel == 0u && Plan.RtClamped == 0u, "REALTIME 级别 0 -> 0，不钳");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_REALTIME, 31, 0, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.RtLevel == 31u && Plan.RtClamped == 0u, "REALTIME 级别 31 -> 31（合法上限），不钳");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_REALTIME, 32, 0, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.RtLevel == 31u && Plan.RtClamped == 1u, "REALTIME 级别 32 -> 钳到 31 并标记");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_REALTIME, -1, 0, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.RtLevel == 0u && Plan.RtClamped == 1u, "REALTIME 级别 -1 -> 钳到 0 并标记");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_FOCUS, 32, 0, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.RtLevel == 0u && Plan.RtClamped == 0u, "FOCUS 带不看 rt level（系统送的 32 原样忽略，不钳）");

  // 6. 进程内优先级：-7、+7 合法；-8、+8 钳到边界
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_NORMAL, 0, -7, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.InProcPriority == -7 && Plan.InProcClamped == 0u, "进程内优先级 -7 -> -7，不钳");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_NORMAL, 0, 7, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.InProcPriority == 7 && Plan.InProcClamped == 0u, "进程内优先级 +7 -> +7，不钳");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_NORMAL, 0, -8, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.InProcPriority == -7 && Plan.InProcClamped == 1u, "进程内优先级 -8 -> 钳到 -7 并标记");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_NORMAL, 0, 8, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.InProcPriority == 7 && Plan.InProcClamped == 1u, "进程内优先级 +8 -> 钳到 +7 并标记");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_NORMAL, 0, 0, 0ull, 0ull, 0ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.InProcPriority == 0 && Plan.InProcClamped == 0u, "进程内优先级 0（头文件写的缺省）-> 0");

  // 7. 带缺省值：量子 0 用带的缺省；上下文给了量子就用它；宽限期取两个字段换算后的较大者
  BandQ[RKG_HWQ_BAND_NORMAL] = 200000ull;             // 20 ms
  BandG[RKG_HWQ_BAND_NORMAL] = 10000ull;              // 1 ms
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_NORMAL, 0, 0, 0ull, 0ull, 0ull, BandQ, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.SliceMs == 20u, "量子 0、带缺省 20 ms -> 20 ms");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_NORMAL, 0, 0, 30000ull, 0ull, 0ull, BandQ, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.SliceMs == 3u, "上下文量子 3 ms -> 3 ms（盖过带的缺省）");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_NORMAL, 0, 0, 0ull, 0ull, 0ull, NULL, BandG, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.GraceMs == 1u, "宽限期两个字段都是 0、带缺省 1 ms -> 1 ms");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_NORMAL, 0, 0, 0ull, 5000ull, 25000ull, NULL, NULL, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.GraceMs == 3u, "宽限期同优先级 0.5 ms、低优先级 2.5 ms -> 取较大者 3 ms（向上取整）");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_NORMAL, 0, 0, 0ull, 0ull, 0ull, BandQ, BandG, 50u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.SliceMs == 20u && Plan.GraceMs == 1u, "带缺省的量子与宽限期一起生效");
  Check(RkgHwqBandPlan(RKG_HWQ_BAND_NORMAL, 0, 0, 0ull, 0ull, 0ull, NULL, NULL, 0u, &Plan) == RKG_HWQ_BAND_R_OK &&
        Plan.SliceMs == 0u, "引擎关轮转（TimeSliceMs 0）、没有别的缺省 -> 时间片 0（不轮转）");

  // 8. targetNormalBandPercentage：0..50 原样，超出钳到 50；回 1 = 钳过
  Check(RkgHwqBandTargetPct(10u, &Pct) == 0u && Pct == 10u, "目标占比 10（头文件写的缺省）-> 10，不钳");
  Check(RkgHwqBandTargetPct(0u, &Pct) == 0u && Pct == 0u, "目标占比 0 -> 0");
  Check(RkgHwqBandTargetPct(50u, &Pct) == 0u && Pct == 50u, "目标占比 50（合法上限）-> 50，不钳");
  Check(RkgHwqBandTargetPct(51u, &Pct) == 1u && Pct == 50u, "目标占比 51 -> 钳到 50 并标记");
  Check(RkgHwqBandTargetPct(0xFFFFFFFFu, &Pct) == 1u && Pct == 50u, "目标占比 0xFFFFFFFF -> 钳到 50 并标记");
  Check(RkgHwqBandTargetPct(60u, NULL) == 1u, "出参为空：仍回 1 不写");

  // 9. 名字（日志与"拒绝要写原因"用）
  Check(strcmp(RkgHwqBandName(RKG_HWQ_BAND_IDLE), "idle") == 0 && strcmp(RkgHwqBandName(RKG_HWQ_BAND_NORMAL), "normal") == 0 &&
        strcmp(RkgHwqBandName(RKG_HWQ_BAND_FOCUS), "focus") == 0 &&
        strcmp(RkgHwqBandName(RKG_HWQ_BAND_REALTIME), "realtime") == 0,
        "四个带的名字");
  Check(strcmp(RkgHwqBandName(RKG_HWQ_BAND_COUNT), "?") == 0 && strcmp(RkgHwqBandName(0xFFFFFFFFu), "?") == 0,
        "不是带的值 -> \"?\"");
  Check(strcmp(RkgHwqBandReasonName(RKG_HWQ_BAND_R_BAND), "the priority band is not 0..3") == 0 &&
        strcmp(RkgHwqBandReasonName(0xFFFFFFFFu), "?") == 0, "原因值：带号非法与不认识");

  // 10. 取槽次序的 rank：四个带经档位映射后为低 0、中 2、高 4、REALTIME 5；绑定扫描的上界必须盖住 5。
  //     曾经写成 5，首轮从 4 开始，REALTIME 组永远扫不到、等槽不启动（TDR）。
  {
    static const uint32_t WantRank[RKG_HWQ_BAND_COUNT] = {0u, 2u, 4u, 5u};

    for (i = 0; i < RKG_HWQ_BAND_COUNT; i++) {
      Tier = 0xDEADBEEF;
      Front = 0xDEADBEEF;
      Check(RkgHwqBandTier(i, &Tier, &Front) == 1u && RkgHwqGroupRank(Tier, Front) == WantRank[i],
            "带经档位映射后的取槽 rank（IDLE 0、NORMAL 2、FOCUS 4、REALTIME 5；首条之外按同一行判）");
    }
  }
  Check(RkgHwqGroupRank(RKG_HWQ_TIER_HIGH, 0xFFFFFFFFu) == 5u, "排最前标志非 0 即最前：rank 5");
  Check(RKG_HWQ_GROUP_RANK_COUNT == 6u, "绑定扫描从 6 起（不含），首轮 rank 5");
  Check(RKG_HWQ_GROUP_RANK_COUNT > RkgHwqGroupRank(RKG_HWQ_TIER_HIGH, 1u),
        "扫描上界盖住最高 rank 5：REALTIME 组不会永远等槽");
}

// =====================================================================================================================
// KMD-HWS-SUSP hwq suspend：SuspendContext 的四种现场判定（hwq.h / hwq_calc.c）。
//   组在槽有作业、在槽空闲 → 发 CSG SUSPEND（STATUS_PENDING）；离槽 → 回成功并置挂起标记；已挂起 → 回成功。
//   另输入：离槽但带着冻结的在飞作业（轮转 / 抢占挂起过）、已有一笔在等 ack（不重复发）、
//   两个标志同时为 1（Pending 优先）。这一族 DDI 还没上过板，系统按什么顺序调未查到：四种现场按
//   [SDK: shared/d3dkmddi.h] 的语义输入一遍，边界另按"组已挂起还来 Suspend"与"挂起等 ack 还来 Suspend"
//   各输入一遍。
// =====================================================================================================================

void
TestHwqSuspend (void)
{
  RKG_HWQ_SUSP_PLAN Plan;

  Section("KMD-HWS-SUSP hwq suspend");

  // 1. 组在槽有作业：发 CSG SUSPEND，回 STATUS_PENDING，不置标记（ack 之后才挂起）
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgHwqSuspendPlan(1u, 3u, 0u, 0u, &Plan) == RKG_HWQ_SUSP_SEND && Plan.Action == RKG_HWQ_SUSP_SEND &&
        Plan.InSlot == 1u && Plan.InFlight == 3u && Plan.MarkSuspended == 0u,
        "在槽有 3 个在飞作业 -> 发 CSG SUSPEND（STATUS_PENDING），不置挂起标记");

  // 2. 组在槽空闲：同样要发（固件确认 SUSPEND 之后才保证不再动这个槽）
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgHwqSuspendPlan(1u, 0u, 0u, 0u, &Plan) == RKG_HWQ_SUSP_SEND && Plan.Action == RKG_HWQ_SUSP_SEND &&
        Plan.InFlight == 0u && Plan.MarkSuspended == 0u, "在槽空闲 -> 也发 CSG SUSPEND（STATUS_PENDING）");

  // 3. 组离槽：没有在跑的 CS，直接回成功并置标记（调度线程此后不绑它）
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgHwqSuspendPlan(0u, 0u, 0u, 0u, &Plan) == RKG_HWQ_SUSP_DONE && Plan.Action == RKG_HWQ_SUSP_DONE &&
        Plan.InSlot == 0u && Plan.MarkSuspended == 1u, "离槽且没有在飞作业 -> 回成功并置挂起标记");
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgHwqSuspendPlan(0u, 2u, 0u, 0u, &Plan) == RKG_HWQ_SUSP_DONE && Plan.MarkSuspended == 1u,
        "离槽但带着冻结的在飞作业（轮转 / 抢占挂起过）-> 回成功并置标记");

  // 4. 已挂起：再调还是成功（幂等），不重复置标记
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgHwqSuspendPlan(0u, 0u, 1u, 0u, &Plan) == RKG_HWQ_SUSP_DONE && Plan.Action == RKG_HWQ_SUSP_DONE &&
        Plan.MarkSuspended == 0u, "已挂起、离槽 -> 回成功，不重复置标记");
  Check(RkgHwqSuspendPlan(1u, 1u, 1u, 0u, &Plan) == RKG_HWQ_SUSP_DONE,
        "已挂起但记着在槽（现场的两种状态不一致）-> 仍按已挂起回成功，不发第二次 SUSPEND");

  // 5. 已有一笔在等 ack：不重复发（完成报先前那笔的栅栏），回 STATUS_PENDING
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgHwqSuspendPlan(1u, 4u, 0u, 1u, &Plan) == RKG_HWQ_SUSP_WAIT && Plan.Action == RKG_HWQ_SUSP_WAIT &&
        Plan.MarkSuspended == 0u, "挂起等 ack 时再调 -> WAIT（STATUS_PENDING），不重复发");
  // 5a. 挂起、恢复、再挂起落在同一笔在途的 CSG 挂起上：第三次调用（WAIT）要清掉第二次调用记下的恢复意图，
  //     确认时组保持挂起。这个次序还没有在开发板上见过，是设想的现场；开发板实测的是单次挂起后恢复（栅栏 1）。
  Check(Plan.ClearResume == 1u, "挂起等 ack 时再调（WAIT）-> 清掉此前记下的恢复意图");
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgHwqSuspendPlan(1u, 3u, 0u, 0u, &Plan) == RKG_HWQ_SUSP_SEND && Plan.ClearResume == 1u,
        "在槽、新发一笔挂起（SEND）-> 同样清恢复意图");
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgHwqSuspendPlan(0u, 0u, 0u, 0u, &Plan) == RKG_HWQ_SUSP_DONE && Plan.ClearResume == 0u &&
        RkgHwqSuspendPlan(0u, 0u, 1u, 0u, &Plan) == RKG_HWQ_SUSP_DONE && Plan.ClearResume == 0u,
        "离槽或已挂起（DONE）：没有在途的挂起，不涉及恢复意图");
  Check(RkgHwqSuspendPlan(1u, 0u, 1u, 1u, &Plan) == RKG_HWQ_SUSP_WAIT,
        "两个标志同时为 1 -> Pending 优先（等 ack 的这笔先收尾）");

  // 6. 三个动作的名字（日志与"拒绝要写原因"用）与出参为空
  Check(strcmp(RkgHwqSuspendActionName(RKG_HWQ_SUSP_SEND), "send CSG suspend") == 0 &&
        strcmp(RkgHwqSuspendActionName(RKG_HWQ_SUSP_DONE), "already off the run list") == 0 &&
        strcmp(RkgHwqSuspendActionName(RKG_HWQ_SUSP_WAIT), "a suspend is already waiting for the CSG ack") == 0,
        "三个动作的名字");
  Check(strcmp(RkgHwqSuspendActionName(3u), "?") == 0 && strcmp(RkgHwqSuspendActionName(0xFFFFFFFFu), "?") == 0,
        "不认识的动作值 -> \"?\"");
  Check(RkgHwqSuspendPlan(1u, 0u, 0u, 0u, NULL) == RKG_HWQ_SUSP_SEND, "出参为空：仍回动作，不写");

  // 7. 两个新 DDI 的名字与计数槽（"stop device: ddi counts" 行）
  Check(strcmp(RkgHwDdiName(RKG_HWDDI_SUSPENDCONTEXT), "SuspendContext") == 0 &&
        strcmp(RkgHwDdiName(RKG_HWDDI_RESUMECONTEXT), "ResumeContext") == 0,
        "两个 DDI 的名字与 DriverInitialization 的字段名一致");
  // 计数槽从 10 扩到 12（ResetHwEngine、ResumeHwEngine 各一个），这里只改总数，后两个槽位在 H47 里核。
  // 再扩到 13（SignalMonitoredFence），再扩到 14（SetSchedulingLogBuffer，在 H49 里核）。
  Check(RKG_HWDDI_SUSPENDCONTEXT == 8u && RKG_HWDDI_RESUMECONTEXT == 9u && RKG_HWDDI_COUNT == 14u,
        "计数槽 8、9，总数 14（T6 扩到 12、T7 扩到 13、T8 扩到 14；内核侧有槽数 C_ASSERT）");
}

// =====================================================================================================================
// KMD-HWS-SUSP hwq engine reset：ResetHwEngine 的上下文作废判定、ResumeHwEngine 的判定、TDR 载荷（hwq.h / hwq_calc.c）。
//   作废：主因上下文不带连带位，旁观者（终止时判为没有在飞作业）带连带位；没有硬件上下文的组不调回调。
//   恢复：开关、READY、硬件、判死、整卡 TDR 五档按顺序判；PING 超时由 DDI 在拿到 HwGate 之后另判。
//   载荷：硬件调度 + TDR 类型是引擎超时 + 载荷装得下 DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT（40 字节）才填。
//   这一族 DDI 还没上过板：作废的两档按 [SDK: shared/d3dkmddi.h] 的 CollateralDamage 语义输入，
//   载荷按 [SDK: shared/d3dkmddi.h] 的两个字段与引擎超时的类型值 6 输入。
// =====================================================================================================================

void
TestHwqEngineReset (void)
{
  RKG_HWQ_RESET_CTX_PLAN C;
  RKG_HWQ_RESUME_PLAN    R;
  RKG_HWQ_TDR_PLAN       T;

  Section("KMD-HWS-SUSP hwq engine reset");

  // 1. 受影响的硬件上下文：主因（Innocent = 0）作废、不带连带位；旁观者（Innocent = 1）作废、带连带位。
  memset(&C, 0, sizeof(C));
  Check(RkgHwqResetCtxPlan(1u, 0u, &C) == RKG_HWQ_RESET_CTX_INVALIDATE && C.Action == RKG_HWQ_RESET_CTX_INVALIDATE &&
        C.Collateral == 0u, "主因上下文：作废，CollateralDamage = 0（不是被牵连的）");
  Check(RkgHwqResetCtxPlan(1u, 1u, &C) == RKG_HWQ_RESET_CTX_INVALIDATE && C.Collateral == 1u,
        "旁观者（只带扣下项、没在飞作业）：作废，CollateralDamage = 1");
  // 头文件里连带位是 DXGK_INVALIDATEHWCONTEXTFLAGS 的 bit 0（值 0x1）：0 = 挂死主因，1 = 受牵连。
  Check((uint32_t)RKG_HWQ_RESET_CTX_INVALIDATE == 0u && (uint32_t)RKG_HWQ_RESET_CTX_SKIP == 1u,
        "动作值 0、1（作废 / 跳过）；连带位取值与 [SDK: shared/d3dkmddi.h:8285-8300] 的 CollateralDamage 一致");
  memset(&C, 0xEE, sizeof(C));
  Check(RkgHwqResetCtxPlan(0u, 1u, &C) == RKG_HWQ_RESET_CTX_SKIP && C.Collateral == 0u,
        "没有硬件上下文（旧式 / 只簿记的上下文）：不调回调，连带位不置");
  Check(RkgHwqResetCtxPlan(0u, 0u, NULL) == RKG_HWQ_RESET_CTX_SKIP, "出参为空：仍回动作，不写");
  Check(RkgHwqResetCtxPlan(1u, 0u, NULL) == RKG_HWQ_RESET_CTX_INVALIDATE, "出参为空、有上下文：仍回作废");

  // 2. ResumeHwEngine：判定的五个条件与顺序。前四个是单引擎复位第 2、4 步的同一组条件。
  memset(&R, 0, sizeof(R));
  Check(RkgHwqResumePlan(1u, 1u, 1u, 0u, 0u, &R) == RKG_HWQ_RESUME_OK && R.Action == RKG_HWQ_RESUME_OK &&
        R.Reason == RKG_HWQ_RESUME_OK, "开关声明了、READY、硬件可用、没判死、没有整卡 TDR -> 恢复");
  Check(RkgHwqResumePlan(0u, 1u, 1u, 0u, 0u, &R) == RKG_HWQ_RESUME_R_NOT_HWSCH,
        "开关没声明硬件调度 -> 失败（槽位本不该挂表）");
  Check(RkgHwqResumePlan(1u, 0u, 1u, 0u, 0u, &R) == RKG_HWQ_RESUME_R_STATE, "引擎不在 READY -> 失败");
  Check(RkgHwqResumePlan(1u, 1u, 0u, 0u, 0u, &R) == RKG_HWQ_RESUME_R_HW, "硬件不可用 -> 失败");
  Check(RkgHwqResumePlan(1u, 1u, 1u, 1u, 0u, &R) == RKG_HWQ_RESUME_R_FAULTED, "引擎已判死 -> 失败");
  Check(RkgHwqResumePlan(1u, 1u, 1u, 0u, 1u, &R) == RKG_HWQ_RESUME_R_TDR, "整卡 TDR 在进行 -> 失败");
  // 顺序：几个条件同时不满足时按开关 → 状态 → 硬件 → 判死 → TDR 报第一个。
  Check(RkgHwqResumePlan(0u, 0u, 0u, 1u, 1u, &R) == RKG_HWQ_RESUME_R_NOT_HWSCH &&
        RkgHwqResumePlan(1u, 0u, 0u, 1u, 1u, &R) == RKG_HWQ_RESUME_R_STATE &&
        RkgHwqResumePlan(1u, 1u, 0u, 1u, 1u, &R) == RKG_HWQ_RESUME_R_HW &&
        RkgHwqResumePlan(1u, 1u, 1u, 1u, 1u, &R) == RKG_HWQ_RESUME_R_FAULTED &&
        RkgHwqResumePlan(1u, 1u, 1u, 0u, 1u, &R) == RKG_HWQ_RESUME_R_TDR,
        "多个条件同时不满足 -> 按开关、状态、硬件、判死、TDR 的顺序报第一个");

  // 3. 原因值的名字（日志与"拒绝要写原因"用）
  Check(strcmp(RkgHwqResumeReasonName(RKG_HWQ_RESUME_OK), "ok") == 0 &&
        strcmp(RkgHwqResumeReasonName(RKG_HWQ_RESUME_R_NOT_HWSCH), "hardware scheduling not declared") == 0 &&
        strcmp(RkgHwqResumeReasonName(RKG_HWQ_RESUME_R_STATE), "engine state") == 0 &&
        strcmp(RkgHwqResumeReasonName(RKG_HWQ_RESUME_R_HW), "hardware not usable") == 0 &&
        strcmp(RkgHwqResumeReasonName(RKG_HWQ_RESUME_R_FAULTED), "engine faulted") == 0 &&
        strcmp(RkgHwqResumeReasonName(RKG_HWQ_RESUME_R_TDR), "adapter TDR in progress") == 0 &&
        strcmp(RkgHwqResumeReasonName(RKG_HWQ_RESUME_R_PING), "firmware ping") == 0 &&
        strcmp(RkgHwqResumeReasonName(0xFFFFFFFFu), "?") == 0, "七个原因值的名字；不认识的回 \"?\"");
  Check(RkgHwqResumePlan(1u, 1u, 1u, 0u, 0u, NULL) == RKG_HWQ_RESUME_OK, "出参为空：仍回判定，不写");

  // 4. TDR 载荷：TDR 类型按 SDK 的数值传入（0 UNKNOWN、6 ENGINE_TIMEOUT、9 ENGINE_TIMEOUT_PROMOTED、10 PAGE_FAULT）。
  //    三个条件（硬件调度、类型 6、载荷够大）全满足才读；两个计数是系统填的 [in] 值，原样带出供日志，驱动不写回载荷。
  //    DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT = 2 个 UINT + 2 个 ULONGLONG + 2 个 ULONG + HANDLE(8) = 40 字节。
  //    hContext 是唯一的 [out] 字段；驱动判不出是哪个上下文，读载荷时置 NULL。
  memset(&T, 0, sizeof(T));
  Check(RKG_HWQ_TDR_TYPE_ENGINE_TIMEOUT == 6u, "引擎超时的 TDR 类型值取 SDK 的 6（DXGK_TDR_TYPE_ENGINE_TIMEOUT）");
  Check(RkgHwqTdrPlan(1u, 6u, 40u, 40u, 2u, 5u, &T) == RKG_HWQ_TDR_FILL && T.Action == RKG_HWQ_TDR_FILL &&
        T.PendingSuspends == 2u && T.ReadyQueues == 5u, "硬件调度 + 类型 6 + 载荷 40 字节 -> 读，OS 给的计数原样带出");
  Check(RkgHwqTdrPlan(1u, 0u, 40u, 40u, 2u, 5u, &T) == RKG_HWQ_TDR_SKIP, "类型 0（DXGK_TDR_TYPE_UNKNOWN）-> 不读");
  Check(RkgHwqTdrPlan(1u, 9u, 40u, 40u, 2u, 5u, &T) == RKG_HWQ_TDR_SKIP,
        "类型 9（DXGK_TDR_TYPE_ENGINE_TIMEOUT_PROMOTED）-> 不读（只认 6）");
  Check(RkgHwqTdrPlan(1u, 10u, 40u, 40u, 2u, 5u, &T) == RKG_HWQ_TDR_SKIP, "类型 10（DXGK_TDR_TYPE_PAGE_FAULT）-> 不读");
  Check(RkgHwqTdrPlan(1u, 6u, 48u, 40u, 0u, 1u, &T) == RKG_HWQ_TDR_FILL && T.PendingSuspends == 0u && T.ReadyQueues == 1u,
        "载荷比结构大（48 > 40）-> 仍读；OS 报 0 个挂起请求、1 个就绪队列");
  Check(RkgHwqTdrPlan(1u, 6u, 39u, 40u, 2u, 5u, &T) == RKG_HWQ_TDR_SKIP, "载荷比结构小 1 字节 -> 不读");
  Check(RkgHwqTdrPlan(1u, 6u, 0u, 40u, 2u, 5u, &T) == RKG_HWQ_TDR_SKIP, "载荷大小 0（系统没给载荷）-> 不读");
  Check(RkgHwqTdrPlan(0u, 6u, 40u, 40u, 2u, 5u, &T) == RKG_HWQ_TDR_SKIP, "没声明硬件调度 -> 不读（第一版的行为）");
  Check(RkgHwqTdrPlan(1u, 6u, 40u, 40u, 0xFFFFFFFFu, 0u, NULL) == RKG_HWQ_TDR_FILL, "出参为空：仍回动作，不写");

  // 5. 两个新 DDI 的名字与计数槽（"stop device: ddi counts" 行）
  Check(strcmp(RkgHwDdiName(RKG_HWDDI_RESETHWENGINE), "ResetHwEngine") == 0 &&
        strcmp(RkgHwDdiName(RKG_HWDDI_RESUMEHWENGINE), "ResumeHwEngine") == 0,
        "两个 DDI 的名字与 DriverInitialization 的字段名一致");
  // 总数再扩到 13（SignalMonitoredFence，在 H48 里核）；再到 14。
  Check(RKG_HWDDI_RESETHWENGINE == 10u && RKG_HWDDI_RESUMEHWENGINE == 11u && RKG_HWDDI_COUNT == 14u,
        "计数槽 10、11，总数 14（T6 扩到 12、T7 扩到 13、T8 扩到 14；内核侧有槽数 C_ASSERT）");

  // 6. 硬件调度在飞：硬件队列的作业不进退役表、也不推最后提交值；快照把"有在飞作业"的组补成项，判定不能当无事。
  //    [SDK: shared/d3dkmddi.h（进度栅栏与硬件调度引擎的载荷）]
  {
    RKG_ER_INPUT In;
    RKG_ER_PLAN  Out;
    RKG_ER_ENTRY Ent[1];
    uint32_t     Live[2];

    memset(Ent, 0, sizeof(Ent));
    Live[0] = 4112;
    Live[1] = 4097;
    Ent[0].Fence = 0;                                  // 硬件队列的作业没有 SubmissionFenceId
    Ent[0].Type = RKG_ER_ENTRY_RENDER;
    Ent[0].Group = 4112;
    ErBase(&In, Ent, Live, 1997u, 1997u);              // 最后提交 = 最后完成：软件口径是"没有未完成包"
    In.EntryCount = 1;
    In.LiveCount = 2;
    In.HwInFlight = 1;
    Check(RkgErPlan(&In, &Out) == RKG_ER_OK && Out.VictimCount == 1 && Out.Victims[0] == 4112,
          "硬件调度：最后提交 = 最后完成但有一组在飞 -> 仍终止该组（受害组 4112）");
    Check(Out.LastAborted == 1997u, "硬件调度在飞：LastAborted 仍取最后提交值（%u）", Out.LastAborted);
    In.HwInFlight = 0;
    Check(RkgErPlan(&In, &Out) == RKG_ER_OK_NOTHING && Out.VictimCount == 0,
          "没有硬件调度在飞项 -> 回到旧口径：成功、不碰任何组");
    // 在飞组不在册（组已销毁）：不算受害组
    In.HwInFlight = 1;
    In.LiveCount = 1;
    In.LiveGroups = &Live[1];
    Check(RkgErPlan(&In, &Out) == RKG_ER_OK && Out.VictimCount == 0,
          "在飞组不在册 -> 成功但不终止任何组");
  }
}

// =====================================================================================================================
// KMD-HWS-SUB hwq kernel fence：内核提交的写栅栏记录——载荷的编码解码往返、追加判定、执行时的写值判定与
//   记录序号回绕（hwq.h / hwq_calc.c）。载荷是 RKG_HWQ_FENCE_REC：序号 + 保留 + GPU VA + CPU VA + 值，32 字节；
//   记录本身是分页记录头（wddmif.h，64 字节）加这份载荷，DMA 缓冲里另有 8 字节令牌（wddmif.h）。
//   这一族 DDI 还没上过板：三个字段按 [SDK: shared/d3dkmddi.h] 的 MonitoredFenceGpuVa /
//   MonitoredFenceCpuVa / MonitoredFenceValue 输入设想值，另把边界值（值 0 与 UINT64_MAX、GPU VA 0、序号
//   UINT32_MAX、缓冲恰好够与少 1 字节）各输入一遍。
// =====================================================================================================================

// 栅栏内存的模拟：第 RaceAt 次交换（从 1 数）之前，"系统"先把栅栏写成 RaceValue，交换按写入后的值比较。
typedef struct _HT_FENCE_SIM {
  uint64_t Value;
  uint64_t RaceValue;
  uint32_t RaceAt;     // 0 = 不模拟并发写入
  uint32_t Reads;
  uint32_t Cases;
} HT_FENCE_SIM;

static void
HtFenceSimInit (HT_FENCE_SIM *S, uint64_t Value)
{
  memset(S, 0, sizeof(*S));
  S->Value = Value;
}

static uint64_t
HtFenceSimRead (void *Ctx)
{
  HT_FENCE_SIM *S = (HT_FENCE_SIM *)Ctx;

  S->Reads++;
  return S->Value;
}

static uint64_t
HtFenceSimCas (void *Ctx, uint64_t Write, uint64_t Expect)
{
  HT_FENCE_SIM *S = (HT_FENCE_SIM *)Ctx;
  uint64_t      Old;

  S->Cases++;
  if (S->RaceAt != 0u && S->Cases == S->RaceAt) {
    S->Value = S->RaceValue;
  }
  Old = S->Value;
  if (Old == Expect) {
    S->Value = Write;
  }
  return Old;
}

void
TestHwqKernelFence (void)
{
  const uint64_t GpuVa = 0x0000007F00000000ull;     // 栅栏的 GPU VA（落在 GPU VA 空间里，8 字节对齐）
  const uint64_t CpuVa = 0xFFFFF80012345000ull;     // 系统给的内核映射（8 字节对齐）
  RKG_HWQ_FENCE_REC  Rec;
  RKG_HWQ_FENCE_REC  Back;
  RKG_HWQ_FENCE_PLAN Plan;
  uint64_t           Write = 0;
  uint32_t           i;

  Section("KMD-HWS-SUB hwq kernel fence");

  // 1. 载荷布局与分页侧的三个字节数（内核侧有 C_ASSERT 核对同一组值）
  Check(sizeof(RKG_HWQ_FENCE_REC) == 32u && RKG_HWQ_FENCE_REC_BYTES == 32u, "载荷 32 字节：序号 4 + 保留 4 + 三个 8 字节字段");
  Check(offsetof(RKG_HWQ_FENCE_REC, GpuVa) == 8u && offsetof(RKG_HWQ_FENCE_REC, CpuVa) == 16u &&
        offsetof(RKG_HWQ_FENCE_REC, Value) == 24u, "三个 64 位字段从 8 字节边界起（64 位原子写与对齐读）");
  Check(RKG_HWQ_FENCE_HDR_BYTES == 64u && RKG_HWQ_FENCE_TOKEN_BYTES == 8u,
        "记录头 64 字节（RKG_PAGING_REC_HDR_BYTES）、令牌 8 字节（RKG_PAGING_DMA_TOKEN_BYTES）");

  // 2. 编码解码往返：设想值 + 边界值
  memset(&Rec, 0xCD, sizeof(Rec));
  Check(RkgHwqFenceRecEncode(7u, GpuVa, CpuVa, 0x100000001ull, &Rec) == RKG_HWQ_FENCE_R_OK &&
        Rec.Index == 7u && Rec.Flags == 0u && Rec.GpuVa == GpuVa && Rec.CpuVa == CpuVa && Rec.Value == 0x100000001ull,
        "编码：序号 7、GPU VA 0x7F00000000、CPU VA 0xFFFFF80012345000、值 0x100000001，保留位写 0");
  Check(RkgHwqFenceRecDecode(&Rec, RKG_HWQ_FENCE_REC_BYTES, &Back) == RKG_HWQ_FENCE_R_OK &&
        Back.Index == 7u && Back.Flags == 0u && Back.GpuVa == GpuVa && Back.CpuVa == CpuVa &&
        Back.Value == 0x100000001ull, "解码往返：五个字段与编码前相同");
  Check(RkgHwqFenceRecEncode(0u, 0ull, CpuVa, 0ull, &Rec) == RKG_HWQ_FENCE_R_OK &&
        RkgHwqFenceRecDecode(&Rec, 32u, &Back) == RKG_HWQ_FENCE_R_OK && Back.Index == 0u && Back.GpuVa == 0ull &&
        Back.Value == 0ull, "边界：序号 0、GPU VA 0（不拒绝，只记日志）、值 0");
  Check(RkgHwqFenceRecEncode(0xFFFFFFFFu, 0xFFFFFFFFFFFFFFFFull, CpuVa, 0xFFFFFFFFFFFFFFFFull, &Rec) ==
        RKG_HWQ_FENCE_R_OK && RkgHwqFenceRecDecode(&Rec, 32u, &Back) == RKG_HWQ_FENCE_R_OK &&
        Back.Index == 0xFFFFFFFFu && Back.GpuVa == 0xFFFFFFFFFFFFFFFFull && Back.Value == 0xFFFFFFFFFFFFFFFFull,
        "边界：序号、GPU VA 与值都取 64 / 32 位全 1");
  Check(RkgHwqFenceRecDecode(&Rec, 64u, &Back) == RKG_HWQ_FENCE_R_OK, "载荷比结构大（64 > 32）仍解码");
  Check(RkgHwqFenceRecEncode(1u, GpuVa, CpuVa, 1ull, NULL) == RKG_HWQ_FENCE_R_OK,
        "出参为空：编码只回判定，不写");

  // 3. 解码拒绝：长度、保留位、CPU VA 两样
  Check(RkgHwqFenceRecDecode(&Rec, 31u, &Back) == RKG_HWQ_FENCE_R_BYTES, "长度 31 字节 -> 太短");
  Check(RkgHwqFenceRecDecode(NULL, 32u, &Back) == RKG_HWQ_FENCE_R_BYTES, "载荷指针为空 -> 太短");
  memset(&Back, 0, sizeof(Back));
  Back.Index = 1u;
  Back.GpuVa = GpuVa;
  Back.CpuVa = CpuVa;
  Back.Value = 1ull;
  Back.Flags = 1u;
  Check(RkgHwqFenceRecDecode(&Back, 32u, &Rec) == RKG_HWQ_FENCE_R_FLAGS, "保留位非 0 -> 不是本驱动的记录");
  Back.Flags = 0u;
  Back.CpuVa = 0ull;
  Check(RkgHwqFenceRecDecode(&Back, 32u, &Rec) == RKG_HWQ_FENCE_R_CPUVA, "CPU VA 为空 -> 拒绝");
  Back.CpuVa = CpuVa + 4ull;
  Check(RkgHwqFenceRecDecode(&Back, 32u, &Rec) == RKG_HWQ_FENCE_R_ALIGN, "CPU VA 未 8 字节对齐 -> 拒绝");
  Check(RkgHwqFenceRecDecode(&Back, 32u, NULL) == RKG_HWQ_FENCE_R_ALIGN, "出参为空：解码只回判定");
  Check(RkgHwqFenceRecEncode(1u, GpuVa, 0ull, 1ull, &Rec) == RKG_HWQ_FENCE_R_CPUVA &&
        RkgHwqFenceRecEncode(1u, GpuVa, CpuVa + 4ull, 1ull, &Rec) == RKG_HWQ_FENCE_R_ALIGN,
        "编码同样拒绝空与不对齐的 CPU VA");

  // 4. 追加判定：CPU VA 两样 -> 私有命令表余量（64 + 32）-> DMA 缓冲余量（8）
  Check(RkgHwqFencePlan(96u, 8u, CpuVa, &Plan) == RKG_HWQ_FENCE_R_OK && Plan.Action == RKG_HWQ_FENCE_A_APPEND,
        "私有数据恰好 96 字节、DMA 恰好 8 字节 -> 追加");
  Check(RkgHwqFencePlan(95u, 8u, CpuVa, &Plan) == RKG_HWQ_FENCE_R_PRIV && Plan.Action == RKG_HWQ_FENCE_A_REJECT,
        "私有数据少 1 字节 -> 放不下记录");
  Check(RkgHwqFencePlan(96u, 7u, CpuVa, &Plan) == RKG_HWQ_FENCE_R_DMA, "DMA 缓冲少 1 字节 -> 放不下令牌");
  Check(RkgHwqFencePlan(96u, 8u, 0ull, &Plan) == RKG_HWQ_FENCE_R_CPUVA && RkgHwqFencePlan(96u, 8u, CpuVa + 4ull, &Plan) ==
        RKG_HWQ_FENCE_R_ALIGN, "CPU VA 空或未 8 字节对齐 -> 拒绝（缓冲余量不看）");
  Check(RkgHwqFencePlan(0u, 0u, CpuVa, NULL) == RKG_HWQ_FENCE_R_PRIV, "缓冲不可读（余量传 0）-> 按放不下拒绝；出参可空");

  // 5. 执行时的写值判定：执行端（hwq.c 的 RkgHwqFenceRaise 经 RkgHwqFenceRaiseWith）对解码出的记录值调
  //    RkgHwqProgressAdvance，只前进
  Check(RkgHwqFenceRecEncode(3u, GpuVa, CpuVa, 5ull, &Rec) == RKG_HWQ_FENCE_R_OK &&
        RkgHwqFenceRecDecode(&Rec, 32u, &Back) == RKG_HWQ_FENCE_R_OK &&
        RkgHwqProgressAdvance(0ull, Back.Value, &Write) == 1u && Write == 5ull, "栅栏 0、记录 5 -> 写 5");
  Check(RkgHwqProgressAdvance(5ull, Back.Value, &Write) == 0u, "栅栏已是 5、记录 5（重放）-> 不写");
  Check(RkgHwqProgressAdvance(6ull, Back.Value, &Write) == 0u, "栅栏已是 6、记录 5（旧记录）-> 不写，不倒退");
  (void)RkgHwqFenceRecEncode(4u, GpuVa, CpuVa, 0x100000001ull, &Rec);
  (void)RkgHwqFenceRecDecode(&Rec, 32u, &Back);
  Write = 0;
  Check(RkgHwqProgressAdvance(0xFFFFFFFFull, Back.Value, &Write) == 1u && Write == 0x100000001ull,
        "64 位比较：栅栏 0xFFFFFFFF、记录 0x100000001 -> 写（不是 32 位回绕比较）");
  Check(RkgHwqProgressAdvance(0ull, Back.Value, NULL) == 1u, "出参为空 -> 仍回判定");

  // 5b. 执行端的比较交换循环 RkgHwqFenceRaiseWith：模拟系统在"读"与"交换"之间写入别的值
  {
    HT_FENCE_SIM S;
    uint64_t     Before = 0xAAull;

    HtFenceSimInit(&S, 4ull);
    Check(RkgHwqFenceRaiseWith(&S, HtFenceSimRead, HtFenceSimCas, 5ull, &Before) == 1u && S.Value == 5ull &&
          Before == 4ull && S.Reads == 1u && S.Cases == 1u, "没有并发写入：读 4、交换成功写 5，*Before = 4");
    HtFenceSimInit(&S, 4ull);
    S.RaceAt = 1u;
    S.RaceValue = 9ull;
    Check(RkgHwqFenceRaiseWith(&S, HtFenceSimRead, HtFenceSimCas, 5ull, &Before) == 0u && S.Value == 9ull &&
          Before == 9ull && S.Reads == 2u && S.Cases == 1u,
          "读到 4 之后系统写入更大的 9：交换失败、重读 9，不写（栅栏不退回 5），*Before = 9");
    HtFenceSimInit(&S, 4ull);
    S.RaceAt = 1u;
    S.RaceValue = 5ull;
    Check(RkgHwqFenceRaiseWith(&S, HtFenceSimRead, HtFenceSimCas, 5ull, &Before) == 0u && S.Value == 5ull &&
          Before == 5ull && S.Reads == 2u, "系统写入的值恰好等于要写的 5：重读后判为重复，不写");
    HtFenceSimInit(&S, 2ull);
    S.RaceAt = 1u;
    S.RaceValue = 3ull;
    Check(RkgHwqFenceRaiseWith(&S, HtFenceSimRead, HtFenceSimCas, 5ull, &Before) == 1u && S.Value == 5ull &&
          Before == 3ull && S.Reads == 2u && S.Cases == 2u,
          "系统写入更小的 3（仍小于 5）：第一次交换失败，重读 3 后第二次交换写 5，*Before = 3");
    HtFenceSimInit(&S, 7ull);
    Check(RkgHwqFenceRaiseWith(&S, HtFenceSimRead, HtFenceSimCas, 5ull, &Before) == 0u && S.Value == 7ull &&
          Before == 7ull && S.Cases == 0u, "栅栏已是 7、要写 5：不交换");
    Check(RkgHwqFenceRaiseWith(&S, NULL, HtFenceSimCas, 9ull, &Before) == 0u && Before == 0ull && S.Value == 7ull &&
          RkgHwqFenceRaiseWith(&S, HtFenceSimRead, NULL, 9ull, NULL) == 0u, "回调为空：不写，*Before = 0，出参可空");
  }

  // 6. 记录序号回绕（内核侧用 CAS 推进，规则是同一个纯函数）
  Check(RkgHwqFenceRecNextIndex(0u) == 1u && RkgHwqFenceRecNextIndex(41u) == 42u &&
        RkgHwqFenceRecNextIndex(0xFFFFFFFEu) == 0xFFFFFFFFu && RkgHwqFenceRecNextIndex(0xFFFFFFFFu) == 0u,
        "序号 +1；0xFFFFFFFF 之后回 0");
  Write = 0;
  for (i = 0xFFFFFFFDu; i != 2u && Write < 16u; i = RkgHwqFenceRecNextIndex(i)) {
    Write++;                                          // 只数步数：从 0xFFFFFFFD 到 2 应恰好 5 步
  }
  Check(i == 2u && Write == 5u, "从 0xFFFFFFFD 连续 +1，经 0 走到 2（回绕一次，5 步，不跳过也不重复）");

  // 7. 原因名、DDI 名与计数槽
  Check(strcmp(RkgHwqFenceReasonName(RKG_HWQ_FENCE_R_OK), "ok") == 0 &&
        strcmp(RkgHwqFenceReasonName(RKG_HWQ_FENCE_R_CPUVA), "the fence CPU VA is null") == 0 &&
        strcmp(RkgHwqFenceReasonName(RKG_HWQ_FENCE_R_ALIGN), "the fence CPU VA is not 8-byte aligned") == 0 &&
        strcmp(RkgHwqFenceReasonName(RKG_HWQ_FENCE_R_BYTES), "the fence record is too small") == 0 &&
        strcmp(RkgHwqFenceReasonName(RKG_HWQ_FENCE_R_FLAGS), "the fence record flags are not 0") == 0 &&
        strcmp(RkgHwqFenceReasonName(RKG_HWQ_FENCE_R_PRIV), "no room in the private command table") == 0 &&
        strcmp(RkgHwqFenceReasonName(RKG_HWQ_FENCE_R_DMA), "no room in the DMA buffer") == 0 &&
        strcmp(RkgHwqFenceReasonName(0xFFFFFFFFu), "?") == 0, "七个原因值的名字；不认识的回 \"?\"");
  Check(strcmp(RkgHwDdiName(RKG_HWDDI_SIGNALMONITOREDFENCE), "SignalMonitoredFence") == 0,
        "DDI 名与 DriverInitialization 的字段名一致（stop device: ddi counts 行）");
  Check(RKG_HWDDI_SIGNALMONITOREDFENCE == 12u && RKG_HWDDI_COUNT == 14u,
        "计数槽 12，总数 14（T8 加 SetSchedulingLogBuffer；内核侧有槽数 C_ASSERT）");
}

// =====================================================================================================================
// KMD-HWS-LOG hwq scheduling log：SetSchedulingLogBuffer 的入参、32 字节条目的编码解码往返、原子头环形游标。
//   入参的判定次序另含系统解除缓冲的一种形态：条目数 0 且 CPU 指针为空，判为解除而不是拒绝。开发板实测的 2048 条、
//   中断索引 1536 与 SDK 的原值一并输入。SDK 的 operation 只有 CONTEXT_STATE_CHANGE = 0，上下文状态只有 IDLE/RUNNING/READY/
//   READY_STANDBY = 0..3，没有"未定"或"未指定"枚举值；这里按头文件原值把 0 与 0..3 全输入一遍，另测非法值。
//   [SDK: shared/d3dkmddi.h]
// =====================================================================================================================

void
TestHwqSchedLog (void)
{
  const uint64_t             CpuVa = 0xFFFFF80056780000ull;
  RKG_HWQ_SCHED_LOG_PLAN     Plan;
  RKG_HWQ_SCHED_LOG_ENTRY    Rec;
  RKG_HWQ_SCHED_LOG_ENTRY    Back;
  RKG_HWQ_SCHED_LOG_CURSOR   Cur;
  uint32_t                   State;

  Section("KMD-HWS-LOG hwq scheduling log");

  // 1. 镜像条目与 SDK 布局：32 字节，操作占 8 字节，上下文状态变化占 16 字节。
  Check(sizeof(RKG_HWQ_SCHED_LOG_ENTRY) == 32u && RKG_HWQ_SCHED_LOG_ENTRY_BYTES == 32u &&
        RKG_HWQ_SCHED_LOG_HEADER_BYTES == 32u, "SDK mirror: entry and header are both 32 bytes");
  Check(offsetof(RKG_HWQ_SCHED_LOG_ENTRY, GpuTimeStamp) == 0u && offsetof(RKG_HWQ_SCHED_LOG_ENTRY, OperationType) == 8u &&
        offsetof(RKG_HWQ_SCHED_LOG_ENTRY, Context) == 16u && offsetof(RKG_HWQ_SCHED_LOG_ENTRY, NewContextState) == 24u &&
        offsetof(RKG_HWQ_SCHED_LOG_ENTRY, Reserved) == 28u, "SDK mirror: all entry field offsets match the 32-byte layout");

  // 2. DDI 入参：单节点单引擎、非空对齐缓冲、条目数与中断索引。
  Check(RkgHwqSchedLogPlan(0u, 0u, 4u, CpuVa, 3u, &Plan) == RKG_HWQ_SCHED_LOG_R_OK &&
        Plan.Action == RKG_HWQ_SCHED_LOG_A_ACCEPT, "plan: node 0 engine 0, four entries, interrupt entry 3 -> accept");
  Check(RkgHwqSchedLogPlan(1u, 0u, 4u, CpuVa, 3u, &Plan) == RKG_HWQ_SCHED_LOG_R_NODE &&
        RkgHwqSchedLogPlan(0u, 1u, 4u, CpuVa, 3u, &Plan) == RKG_HWQ_SCHED_LOG_R_NODE &&
        Plan.Action == RKG_HWQ_SCHED_LOG_A_REJECT, "plan: nonzero node or engine -> reject with object fields");
  // 系统解除缓冲的调用：条目数 0 且 CPU 指针为空。这一组是唯一的解除形态，条目数 0 而指针非空仍是入参错误。
  Check(RkgHwqSchedLogPlan(0u, 0u, 0u, 0ull, 0u, &Plan) == RKG_HWQ_SCHED_LOG_R_OK &&
        Plan.Action == RKG_HWQ_SCHED_LOG_A_UNBIND, "plan: zero entries with a null buffer -> release");
  Check(RkgHwqSchedLogPlan(0u, 0u, 0u, CpuVa, 0u, &Plan) == RKG_HWQ_SCHED_LOG_R_ENTRIES &&
        Plan.Action == RKG_HWQ_SCHED_LOG_A_REJECT,
        "plan: zero entries with a buffer pointer -> reject (only a null pointer means release)");
  // 开发板实测：系统设一次缓冲，2048 条、中断索引 1536（CPU 与 GPU 地址都有值）。
  Check(RkgHwqSchedLogPlan(0u, 0u, 2048u, CpuVa, 1536u, &Plan) == RKG_HWQ_SCHED_LOG_R_OK &&
        Plan.Action == RKG_HWQ_SCHED_LOG_A_ACCEPT,
        "plan: board reading of 2048 entries and interrupt entry 1536 -> accept");
  Check(RkgHwqSchedLogPlan(0u, 0u, 4u, 0ull, 3u, &Plan) == RKG_HWQ_SCHED_LOG_R_BUFFER,
        "plan: null log buffer -> reject");
  Check(RkgHwqSchedLogPlan(0u, 0u, 4u, CpuVa + 4u, 3u, &Plan) == RKG_HWQ_SCHED_LOG_R_ALIGN,
        "plan: atomic header address not 8-byte aligned -> reject");
  Check(RkgHwqSchedLogPlan(0u, 0u, 4u, CpuVa, 4u, &Plan) == RKG_HWQ_SCHED_LOG_R_INTERRUPT &&
        RkgHwqSchedLogPlan(0u, 0u, 4u, CpuVa, 0xFFFFFFFFu, &Plan) == RKG_HWQ_SCHED_LOG_R_INTERRUPT,
        "plan: interrupt entry equal to or above entry count -> reject");
  Check(RkgHwqSchedLogPlan(9u, 9u, 0u, 0ull, 0xFFFFFFFFu, &Plan) == RKG_HWQ_SCHED_LOG_R_NODE &&
        RkgHwqSchedLogPlan(0u, 0u, 0u, 0ull, 0xFFFFFFFFu, &Plan) == RKG_HWQ_SCHED_LOG_R_OK &&
        Plan.Action == RKG_HWQ_SCHED_LOG_A_UNBIND,
        "plan: validation order is node/engine, release, entry count, buffer, alignment, interrupt entry");
  Check(RkgHwqSchedLogPlan(0u, 0u, 1u, CpuVa, 0u, NULL) == RKG_HWQ_SCHED_LOG_R_OK,
        "plan: null output still returns the decision");

  // 3. SDK 真实枚举输入：operation 0 与全部四种状态逐条编码解码往返。
  for (State = RKG_HWQ_SCHED_LOG_STATE_IDLE; State <= RKG_HWQ_SCHED_LOG_STATE_READY_STANDBY; State++) {
    const uint64_t Ts = 0x1020304050607080ull + State;
    const uint64_t Ctx = 0xFFFF800012340000ull + (uint64_t)State * 0x1000u;

    memset(&Rec, 0xCD, sizeof(Rec));
    memset(&Back, 0, sizeof(Back));
    Check(RkgHwqSchedLogEntryEncode(Ts, Ctx, State, &Rec) == RKG_HWQ_SCHED_LOG_R_OK &&
          Rec.GpuTimeStamp == Ts && Rec.OperationType == RKG_HWQ_SCHED_LOG_OPERATION_CONTEXT_STATE_CHANGE &&
          Rec.ReservedOperationTypeBits == 0u && Rec.Context == Ctx && Rec.NewContextState == State && Rec.Reserved == 0u &&
          RkgHwqSchedLogEntryDecode(&Rec, RKG_HWQ_SCHED_LOG_ENTRY_BYTES, &Back) == RKG_HWQ_SCHED_LOG_R_OK &&
          memcmp(&Rec, &Back, sizeof(Rec)) == 0,
          "SDK enum roundtrip: operation 0, context state %u, timestamp and kernel handle preserved", State);
  }
  Check(RkgHwqSchedLogEntryEncode(0ull, 0ull, RKG_HWQ_SCHED_LOG_STATE_IDLE, &Rec) == RKG_HWQ_SCHED_LOG_R_OK &&
        RkgHwqSchedLogEntryDecode(&Rec, 32u, &Back) == RKG_HWQ_SCHED_LOG_R_OK && Back.Context == 0ull &&
        Back.GpuTimeStamp == 0ull, "roundtrip boundary: zero timestamp and zero handle remain exact");
  Check(RkgHwqSchedLogEntryEncode(0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull, RKG_HWQ_SCHED_LOG_STATE_READY_STANDBY,
                                  &Rec) == RKG_HWQ_SCHED_LOG_R_OK &&
        RkgHwqSchedLogEntryDecode(&Rec, 64u, &Back) == RKG_HWQ_SCHED_LOG_R_OK &&
        Back.GpuTimeStamp == 0xFFFFFFFFFFFFFFFFull && Back.Context == 0xFFFFFFFFFFFFFFFFull,
        "roundtrip boundary: UINT64_MAX fields and an oversized input buffer remain exact");
  Check(RkgHwqSchedLogEntryEncode(1ull, CpuVa, RKG_HWQ_SCHED_LOG_STATE_RUNNING, NULL) == RKG_HWQ_SCHED_LOG_R_OK &&
        RkgHwqSchedLogEntryDecode(&Rec, 32u, NULL) == RKG_HWQ_SCHED_LOG_R_OK,
        "entry: null output performs validation without writing");

  // 4. 防御性输入：这些不是 SDK 定义的枚举，单独验证拒绝，不冒充板上样本。
  Check(RkgHwqSchedLogEntryEncode(1ull, CpuVa, 4u, &Rec) == RKG_HWQ_SCHED_LOG_R_STATE &&
        RkgHwqSchedLogEntryEncode(1ull, CpuVa, 0xFFFFFFFFu, &Rec) == RKG_HWQ_SCHED_LOG_R_STATE,
        "entry: undefined context states 4 and UINT32_MAX -> reject");
  Check(RkgHwqSchedLogEntryDecode(NULL, 32u, &Back) == RKG_HWQ_SCHED_LOG_R_BYTES &&
        RkgHwqSchedLogEntryDecode(&Rec, 31u, &Back) == RKG_HWQ_SCHED_LOG_R_BYTES,
        "decode: null entry or 31-byte input -> reject");
  memset(&Back, 0, sizeof(Back));
  Back.OperationType = 1u;
  Back.NewContextState = RKG_HWQ_SCHED_LOG_STATE_IDLE;
  Check(RkgHwqSchedLogEntryDecode(&Back, 32u, &Rec) == RKG_HWQ_SCHED_LOG_R_OPERATION,
        "decode: undefined operation 1 -> reject");
  Back.OperationType = 0u;
  Back.NewContextState = 4u;
  Check(RkgHwqSchedLogEntryDecode(&Back, 32u, &Rec) == RKG_HWQ_SCHED_LOG_R_STATE,
        "decode: undefined context state 4 -> reject");
  Back.NewContextState = 0u;
  Back.ReservedOperationTypeBits = 1u;
  Check(RkgHwqSchedLogEntryDecode(&Back, 32u, &Rec) == RKG_HWQ_SCHED_LOG_R_RESERVED,
        "decode: nonzero reserved operation bits -> reject");
  Back.ReservedOperationTypeBits = 0u;
  Back.Reserved = 1u;
  Check(RkgHwqSchedLogEntryDecode(&Back, 32u, &Rec) == RKG_HWQ_SCHED_LOG_R_RESERVED,
        "decode: nonzero trailing reserved field -> reject");

  // 5. 环形游标：当前索引用于写条目，末尾之后回 0 并增加高 32 位回绕计数。
  Check(RkgHwqSchedLogCursor((7ull << 32) | 0u, 4u, 0u, &Cur) == RKG_HWQ_SCHED_LOG_R_OK &&
        Cur.EntryIndex == 0u && Cur.WraparoundCount == 7u && Cur.Interrupt == 1u &&
        Cur.NextAtomic == ((7ull << 32) | 1u), "cursor: entry 0 is the interrupt entry, next index is 1");
  Check(RkgHwqSchedLogCursor((7ull << 32) | 2u, 4u, 0u, &Cur) == RKG_HWQ_SCHED_LOG_R_OK &&
        Cur.EntryIndex == 2u && Cur.Interrupt == 0u && Cur.NextAtomic == ((7ull << 32) | 3u),
        "cursor: middle entry advances without changing wraparound count");
  Check(RkgHwqSchedLogCursor((7ull << 32) | 3u, 4u, 0u, &Cur) == RKG_HWQ_SCHED_LOG_R_OK &&
        Cur.EntryIndex == 3u && Cur.NextAtomic == (8ull << 32),
        "cursor: last entry wraps to index 0 and increments wraparound count");
  Check(RkgHwqSchedLogCursor((0xFFFFFFFFull << 32), 1u, 0u, &Cur) == RKG_HWQ_SCHED_LOG_R_OK &&
        Cur.NextAtomic == 0ull && Cur.Interrupt == 1u,
        "cursor: one-entry ring wraps both index and UINT32_MAX wraparound count");
  Check(RkgHwqSchedLogCursor((0x12345678ull << 32) | 0xFFFFFFFFu, 4u, 0u, &Cur) == RKG_HWQ_SCHED_LOG_R_HEADER,
        "cursor: first free index outside the ring -> reject instead of writing out of bounds");
  Check(RkgHwqSchedLogCursor(0ull, 0u, 0u, &Cur) == RKG_HWQ_SCHED_LOG_R_ENTRIES &&
        RkgHwqSchedLogCursor(0ull, 4u, 4u, &Cur) == RKG_HWQ_SCHED_LOG_R_INTERRUPT,
        "cursor: zero entries and invalid interrupt entry -> reject");
  Check(RkgHwqSchedLogCursor(0ull, 1u, 0u, NULL) == RKG_HWQ_SCHED_LOG_R_OK,
        "cursor: null output still validates the ring");

  // 6. 原因名、DDI 名与计数槽。
  Check(strcmp(RkgHwqSchedLogReasonName(RKG_HWQ_SCHED_LOG_R_OK), "ok") == 0 &&
        strcmp(RkgHwqSchedLogReasonName(RKG_HWQ_SCHED_LOG_R_NODE), "the node or engine ordinal is not 0") == 0 &&
        strcmp(RkgHwqSchedLogReasonName(RKG_HWQ_SCHED_LOG_R_HEADER),
               "the first free entry index is outside the log buffer") == 0 &&
        strcmp(RkgHwqSchedLogReasonName(0xFFFFFFFFu), "?") == 0, "reason names: valid, detailed, and unknown fallback");
  Check(strcmp(RkgHwDdiName(RKG_HWDDI_SETSCHEDULINGLOGBUFFER), "SetSchedulingLogBuffer") == 0 &&
        RKG_HWDDI_SETSCHEDULINGLOGBUFFER == 13u && RKG_HWDDI_COUNT == 14u,
        "DDI count: SetSchedulingLogBuffer uses slot 13 of 14 for stop device diagnostics");
}

// KMD-HWS-HWQ hwq DDI contract：启动期系统硬件上下文的真实句柄，以及 dxgkrnl 的返回值过滤。
void
TestHwqDdiContract (void)
{
  const int32_t Success = 0;
  const int32_t NotImplemented = (int32_t)0xC0000002u;
  const int32_t NoMemory = (int32_t)0xC0000017u;
  const int32_t InvalidParameter = (int32_t)0xC000000Du;
  const int32_t Unsuccessful = (int32_t)0xC0000001u;
  RKG_HWQ_CTX_ENTRY_INPUT In;
  RKG_HWQ_CTX_ENTRY_PLAN Out;
  uint32_t Reason;
  uint32_t Seen[RKG_HWQ_CTX_ENTRY_R_NODE + 1u];

  Section("KMD-HWS-HWQ hwq DDI contract");

  // 共享判定而非完整 DDI 夹具：先测普通设备与具体拒绝原因，原因值同时驱动内核的独立去重计数。
  memset(&In, 0, sizeof(In));
  In.HandleKind = RKG_HWQ_CTX_HANDLE_DEVICE;
  In.ArgPresent = 1u;
  In.Limit = 8u;
  Reason = RkgHwqCreateHwContextEntry(&In, &Out);
  Check(Reason == RKG_HWQ_CTX_ENTRY_R_OK && Out.Action == RKG_HWQ_CTX_ENTRY_PROCEED &&
        Out.Private.Action == RKG_HWCTX_A_DEFAULT && Out.Private.QueueCount == 1u,
        "CreateHwContext shared plan: regular device and zero-valued SDK fields proceed with defaults");
  In.HandleKind = RKG_HWQ_CTX_HANDLE_NULL;
  Reason = RkgHwqCreateHwContextEntry(&In, &Out);
  Check(Reason == RKG_HWQ_CTX_ENTRY_R_NULL_DEVICE && Out.Action == RKG_HWQ_CTX_ENTRY_NOT_IMPLEMENTED,
        "CreateHwContext shared plan: NULL device has its own rejection reason and dedup slot");
  In.HandleKind = RKG_HWQ_CTX_HANDLE_DEVICE;
  In.ArgPresent = 0u;
  Reason = RkgHwqCreateHwContextEntry(&In, &Out);
  Check(Reason == RKG_HWQ_CTX_ENTRY_R_NULL_ARG && Reason != RKG_HWQ_CTX_ENTRY_R_NON_DEVICE,
        "CreateHwContext shared plan: valid device plus NULL argument is not mislabeled as startup");

  // 板上 5115 在 GetNodeMetadata 后创建 ADAPTER_RENDER；首参是适配器句柄，不是 RKG_DEVICE。
  // 快照字段：NodeOrdinal=0、EngineAffinity=0、Flags.Value=0、私有数据 0 字节。
  In.HandleKind = RKG_HWQ_CTX_HANDLE_OTHER;
  In.ArgPresent = 1u;
  In.NodeOrdinal = 0u;
  In.EngineAffinity = 0u;
  In.Flags = 0u;
  In.PrivLen = 0u;
  Reason = RkgHwqCreateHwContextEntry(&In, &Out);
  Check(Reason == RKG_HWQ_CTX_ENTRY_R_NON_DEVICE && Out.Action == RKG_HWQ_CTX_ENTRY_NOT_IMPLEMENTED &&
        Out.NodeOrdinal == In.NodeOrdinal && Out.EngineAffinity == In.EngineAffinity && Out.Flags == In.Flags &&
        Out.Private.Action == RKG_HWCTX_A_DEFAULT && Out.Private.QueueCount == 1u,
        "board startup snapshot: adapter handle, node, engine affinity, flags and zero private data are all evaluated");

  // 同一输入结构也实际覆盖节点与私有数据字段；这些原因不能并入启动或空入参的去重计数。
  In.HandleKind = RKG_HWQ_CTX_HANDLE_DEVICE;
  In.NodeOrdinal = 1u;
  Reason = RkgHwqCreateHwContextEntry(&In, &Out);
  Check(Reason == RKG_HWQ_CTX_ENTRY_R_NODE && Out.NodeOrdinal == 1u,
        "CreateHwContext shared plan: nonzero node is reported with its actual value");
  In.NodeOrdinal = 0u;
  In.PrivLen = (uint32_t)sizeof(RKG_CTX_PRIV) - 1u;
  Reason = RkgHwqCreateHwContextEntry(&In, &Out);
  Check(Reason == RKG_HWQ_CTX_ENTRY_R_PRIV_SHORT && Out.Private.Action == RKG_HWCTX_A_REJECT,
        "CreateHwContext shared plan: short private data remains a distinct rejection reason");

  // 独立计数夹具：PRIV_SHORT 已写首次并不抑制 PRIV_FIELDS 的首次完整日志；第 64 次另报计数。
  memset(Seen, 0, sizeof(Seen));
  Seen[RKG_HWQ_CTX_ENTRY_R_PRIV_SHORT]++;
  Check(RkgHwqRejectAction(Seen[RKG_HWQ_CTX_ENTRY_R_PRIV_SHORT]) == RKG_HWQ_REJECT_FIRST &&
        RkgHwqRejectAction(Seen[RKG_HWQ_CTX_ENTRY_R_PRIV_SHORT] + 1u) == RKG_HWQ_REJECT_SUPPRESS,
        "dedup action: reason A gets one full log and its repeat is suppressed");
  Seen[RKG_HWQ_CTX_ENTRY_R_PRIV_SHORT]++;
  Seen[RKG_HWQ_CTX_ENTRY_R_PRIV_FIELDS]++;
  Seen[RKG_HWQ_CTX_ENTRY_R_PRIV_QCOUNT] = 63u;
  Seen[RKG_HWQ_CTX_ENTRY_R_PRIV_QCOUNT]++;
  Check(RkgHwqRejectAction(Seen[RKG_HWQ_CTX_ENTRY_R_PRIV_FIELDS]) == RKG_HWQ_REJECT_FIRST &&
        RkgHwqRejectAction(Seen[RKG_HWQ_CTX_ENTRY_R_PRIV_QCOUNT]) == RKG_HWQ_REJECT_PERIODIC &&
        Seen[RKG_HWQ_CTX_ENTRY_R_PRIV_SHORT] == 2u && Seen[RKG_HWQ_CTX_ENTRY_R_PRIV_FIELDS] == 1u,
        "dedup independence: reason B still gets its first full log after reason A, with independent counts");

  // CreateHwContext / DestroyHwContext：SUCCESS、NOT_IMPLEMENTED、NO_MEMORY；其余失败映射成 NOT_IMPLEMENTED。
  Check(RkgHwqDdiReturn(RKG_HWDDI_CREATEHWCONTEXT, Success) == Success &&
        RkgHwqDdiReturn(RKG_HWDDI_CREATEHWCONTEXT, NotImplemented) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_CREATEHWCONTEXT, NoMemory) == NoMemory,
        "CreateHwContext/DestroyHwContext: preserve all three accepted return values");
  Check(RkgHwqDdiReturn(RKG_HWDDI_CREATEHWCONTEXT, InvalidParameter) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_CREATEHWCONTEXT, (int32_t)0xC00000BBu) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_DESTROYHWCONTEXT, InvalidParameter) == NotImplemented,
        "CreateHwContext/DestroyHwContext: invalid parameter and unsupported become NOT_IMPLEMENTED");

  // 反汇编：5110 CreateHwQueue、5114 SetSchedulingLogBuffer、5115 SetupPriorityBands、
  // 5116 NotifyFocusPresent 都放行 SUCCESS/NOT_IMPLEMENTED/NO_MEMORY。
  Check(RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, Success) == Success &&
        RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, NotImplemented) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, NoMemory) == NoMemory &&
        RkgHwqDdiReturn(RKG_HWDDI_SETUPPRIORITYBANDS, NoMemory) == NoMemory &&
        RkgHwqDdiReturn(RKG_HWDDI_SETSCHEDULINGLOGBUFFER, NoMemory) == NoMemory &&
        RkgHwqDdiReturn(RKG_HWDDI_NOTIFYFOCUSPRESENT, NoMemory) == NoMemory,
        "5110/5114/5115/5116: preserve SUCCESS, NOT_IMPLEMENTED and NO_MEMORY");
  Check(RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, InvalidParameter) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_SETUPPRIORITYBANDS, InvalidParameter) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_SETSCHEDULINGLOGBUFFER, InvalidParameter) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_NOTIFYFOCUSPRESENT, Unsuccessful) == NotImplemented,
        "5110/5114/5115/5116: other failures become NOT_IMPLEMENTED, not INVALID_USER_BUFFER");

  // SubmitCommandToHwQueue 只放行 SUCCESS/NOT_IMPLEMENTED。DestroyHwQueue 一律回 STATUS_SUCCESS（返回前了结全部作业），
  // 不经映射：映射表里没有它的槽，原值不变。
  Check(RkgHwqDdiReturn(RKG_HWDDI_SUBMITCOMMANDTOHWQUEUE, NoMemory) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_DESTROYHWQUEUE, Success) == Success &&
        RkgHwqDdiReturn(RKG_HWDDI_DESTROYHWQUEUE, InvalidParameter) == InvalidParameter,
        "SubmitCommandToHwQueue maps other failures; DestroyHwQueue has no mapping slot (it always returns SUCCESS)");

  // 拆硬件队列的了结方式（RkgHwqDestroyPlan）与 CS 号的收回（RkgHwqIndexPlan）。三种现场：组不在槽上、在槽且 STOP
  // 确认、在槽但 STOP 不确认（或硬件不可用）。号：末位缩回、中间废弃、不在用不动作。
  Check(RkgHwqDestroyPlan(0u, 1u, 0u) == RKG_HWQ_DESTROY_OFF && RkgHwqDestroyPlan(0u, 0u, 0u) == RKG_HWQ_DESTROY_OFF,
        "destroy hw queue: group off the slot -> fail this queue's jobs, free the ring now");
  Check(RkgHwqDestroyPlan(1u, 1u, 1u) == RKG_HWQ_DESTROY_STOPPED,
        "destroy hw queue: on the slot and CS_ACK reached STOP -> fail this queue's jobs, free the ring now");
  Check(RkgHwqDestroyPlan(1u, 1u, 0u) == RKG_HWQ_DESTROY_KILL && RkgHwqDestroyPlan(1u, 0u, 1u) == RKG_HWQ_DESTROY_KILL,
        "destroy hw queue: STOP not acked or firmware unusable -> terminate the group");
  // 环与接口页留不留到组离槽（RkgHwqDestroyKeepBo）。输入是设想的现场：拆队列时组已终止而留在槽上（TERMINATE
  // 没确认）这一档还没有在开发板上见过。
  Check(RkgHwqDestroyKeepBo(0u, 0u, 1u) == 0u && RkgHwqDestroyKeepBo(0u, 1u, 0u) == 0u,
        "destroy hw queue: group holds no slot -> ring and interface page freed now");
  Check(RkgHwqDestroyKeepBo(1u, 1u, 1u) == 0u,
        "destroy hw queue: on the slot, ACTIVE, CS STOP acked -> freed now");
  Check(RkgHwqDestroyKeepBo(1u, 1u, 0u) == 1u,
        "destroy hw queue: STOP not acked and the group still holds the slot -> kept until it leaves the slot");
  Check(RkgHwqDestroyKeepBo(1u, 0u, 1u) == 1u && RkgHwqDestroyKeepBo(1u, 0u, 0u) == 1u,
        "destroy hw queue: group terminated but kept on its slot (TERMINATE not acked) -> kept, no STOP was ever confirmed");
  Check(RkgHwqIndexPlan(1u, 2u, 1u) == RKG_HWQ_INDEX_SHRINK && RkgHwqIndexPlan(1u, 3u, 1u) == RKG_HWQ_INDEX_RETIRE &&
        RkgHwqIndexPlan(0u, 3u, 1u) == RKG_HWQ_INDEX_RETIRE,
        "cs index: the last one shrinks the queue count, a middle one is retired in place");
  Check(RkgHwqIndexPlan(3u, 3u, 1u) == RKG_HWQ_INDEX_NONE && RkgHwqIndexPlan(1u, 3u, 0u) == RKG_HWQ_INDEX_NONE &&
        RkgHwqIndexPlan(0xFFFFFFFFu, 3u, 1u) == RKG_HWQ_INDEX_NONE,
        "cs index: out of range, already retired or RKG_HWQ_NO_INDEX -> nothing to do");
  // 拆号之后的 QueueCount（RkgHwqQueueCountAfter）：末尾连续的废弃号一并收回。设想值：三个号 0、1、2，先拆 1（废弃）、
  // 再拆 2，号数回到 1；末位在用时不变。
  Check(RkgHwqQueueCountAfter(3u, 0x6u) == 1u && RkgHwqQueueCountAfter(3u, 0x4u) == 2u && RkgHwqQueueCountAfter(3u, 0x2u) == 3u &&
        RkgHwqQueueCountAfter(1u, 0x1u) == 0u && RkgHwqQueueCountAfter(8u, 0xFFu) == 0u && RkgHwqQueueCountAfter(8u, 0x7Fu) == 8u,
        "cs index: after removing the last one, trailing retired numbers are reclaimed too; a live last number keeps the count");
  {
    uint32_t Count = 0u, Dead = 0u, Round, MaxCount = 0u;

    // 反复建三个号、先拆中间、再拆末位、最后拆 0 号：每一轮之后号数都回到 0，号不会用完。
    for (Round = 0u; Round < 100u; Round++) {
      Count += 3u;
      Dead |= 1u << (Count - 2u);
      Count = RkgHwqQueueCountAfter(Count, Dead);
      Dead |= 1u << (Count - 1u);
      Count = RkgHwqQueueCountAfter(Count, Dead);
      Dead |= 1u;
      Count = RkgHwqQueueCountAfter(Count, Dead);
      Dead &= (Count < 32u) ? ((1u << Count) - 1u) : 0xFFFFFFFFu;
      MaxCount = (Count > MaxCount) ? Count : MaxCount;
    }
    Check(Count == 0u && MaxCount == 0u, "cs index: 100 rounds of create 3 / remove middle, last, first -> count back to 0 each round");
  }
  // 拆在槽队列时等 CS_ACK 的上限（RkgHwqFwTimeoutMs）：kbase 的 6e8 周期按最低档频率换算，4500 ms 封顶。
  Check(RkgHwqFwTimeoutMs(RKG_HWQ_FW_TIMEOUT_LOWEST_KHZ) == 3030u && RkgHwqFwTimeoutMs(300000u) == 2000u &&
        RkgHwqFwTimeoutMs(RKG_HWQ_FW_TIMEOUT_REF_KHZ) == RKG_HWQ_FW_TIMEOUT_MAX_MS && RkgHwqFwTimeoutMs(0u) == 4500u,
        "cs ack limit: 6e8 cycles at 198 MHz = 3030 ms, at 300 MHz = 2000 ms; the 100 MHz reference (6000 ms) is capped at 4500 ms");
  Check(RKG_HWQ_FW_TIMEOUT_LOWEST_KHZ == GpuClkTable[0].Mhz * 1000u,
        "cs ack limit: the frequency used is the lowest entry of the gpuclk.h table (%u MHz)", GpuClkTable[0].Mhz);

  // 认可集合见 docs/external/dxgkrnl/scheduling.md 的"硬件调度 DDI 的返回值过滤"一行：5117 SetContextSchedulingProperties
  // 与 5119 ResumeContext 认可 SUCCESS/NOT_IMPLEMENTED；5118 SuspendContext 另认可 STATUS_PENDING。
  // 开发板实测：在槽挂起回 STATUS_PENDING，挂起成功（H46）。其它失败映射成 NOT_IMPLEMENTED。
  Check(RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, Success) == Success &&
        RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, NotImplemented) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, InvalidParameter) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, 0x103) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_SUSPENDCONTEXT, InvalidParameter) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_RESUMECONTEXT, InvalidParameter) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_RESUMECONTEXT, 0x103) == NotImplemented,
        "5117/5119: only SUCCESS and NOT_IMPLEMENTED pass the dxgkrnl filter");
  Check(RkgHwqDdiReturn(RKG_HWDDI_SUSPENDCONTEXT, 0x103) == 0x103 &&
        RkgHwqDdiReturn(RKG_HWDDI_SUSPENDCONTEXT, Success) == Success &&
        RkgHwqDdiReturn(RKG_HWDDI_SUSPENDCONTEXT, NotImplemented) == NotImplemented,
        "[board] 5118 SuspendContext: STATUS_PENDING (suspend handed to the scheduler thread) is returned unchanged");
  // 5135 SignalMonitoredFence 的认可集合（依据 dxgkrnl 的反汇编）；集合外的 INVALID_PARAMETER 换成 NOT_IMPLEMENTED。
  Check(RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, (int32_t)0xC0000008u) == (int32_t)0xC0000008u &&
        RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, (int32_t)0xC01E0200u) == (int32_t)0xC01E0200u &&
        RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, (int32_t)0xC000009Au) == (int32_t)0xC000009Au &&
        RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, InvalidParameter) == NotImplemented &&
        RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, Success) == Success,
        "5135 SignalMonitoredFence: the accepted set passes, INVALID_PARAMETER becomes NOT_IMPLEMENTED");

  // ResetHwEngine 的包装函数不过滤（反汇编里返回之后没有比较）；SignalMonitoredFence 的集合包含 INSUFFICIENT_DMA_BUFFER，必须保留原值。
  Check(RkgHwqDdiReturn(RKG_HWDDI_RESETHWENGINE, Unsuccessful) == Unsuccessful &&
        RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, (int32_t)0xC01E0001u) == (int32_t)0xC01E0001u,
        "real reset failure and insufficient-DMA retry are never hidden by the return mapper");
}

// KMD-HWS-HWQ hwq context queues：CreateContext 的 HwQueueSupported、两种上下文句柄的归属、系统上下文队列的提交去向。
// 真实入参来自板上日志：分页进程的系统上下文 flags 0x15 = SystemContext | VirtualAddressing | HwQueueSupported
// [SDK: shared/d3dkmddi.h]。
void
TestHwqContextQueues (void)
{
  const uint32_t HwCtxMagic = 0x48474B52u;   // = render.h 的 RKG_HWCTX_MAGIC
  const uint32_t CtxMagic = 0x43474B52u;     // = render.h 的 RKG_CONTEXT_MAGIC
  uint64_t       Val = 0;
  uint32_t       Owner;
  uint32_t       Path;
  uint32_t       Route;

  Section("KMD-HWS-HWQ hwq context queues");

  // 硬件调度真正生效的两个条件：开关 1 且系统允许（HwSchActive）、DDI 一族已挂表（开关 1）。缺一个都按原样拒绝。
  Check(RkgHwqAcceptHwQueueSupported(1u, 1u) == RKG_HWQ_ACCEPT_YES &&
        RkgHwqAcceptHwQueueSupported(0u, 1u) == RKG_HWQ_ACCEPT_NO &&
        RkgHwqAcceptHwQueueSupported(1u, 0u) == RKG_HWQ_ACCEPT_NO &&
        RkgHwqAcceptHwQueueSupported(0u, 0u) == RKG_HWQ_ACCEPT_NO,
        "HwQueueSupported is accepted only when hardware scheduling is declared and the DDI family is hooked");
  Check((0x15u & 0x1u) != 0u && (0x15u & 0x4u) != 0u && (0x15u & 0x10u) != 0u,
        "[board] flags 0x15 = SystemContext (bit0) | VirtualAddressing (bit2) | HwQueueSupported (bit4)");

  // 句柄按魔数分辨。没有 HwQueueSupported 的 CreateContext 上下文单列一种，调用方按无效句柄拒绝。
  Check(RkgHwqOwnerFromMagic(HwCtxMagic, 0u) == RKG_HWQ_OWNER_HWCTX &&
        RkgHwqOwnerFromMagic(CtxMagic, 1u) == RKG_HWQ_OWNER_CONTEXT &&
        RkgHwqOwnerFromMagic(CtxMagic, 0u) == RKG_HWQ_OWNER_CTX_NOFLAG &&
        RkgHwqOwnerFromMagic(0x12345678u, 1u) == RKG_HWQ_OWNER_INVALID,
        "owner kind follows the object magic; a plain CreateContext context has its own kind");

  // 有组的两类归属占组里的 CS 号；无组队列按上下文种类分系统 / GDI 两条；只簿记的硬件上下文与不认识的对象拒绝。
  Check(RkgHwqQueuePath(RKG_HWQ_OWNER_HWCTX, 1u, 0u) == RKG_HWQ_QPATH_GROUP &&
        RkgHwqQueuePath(RKG_HWQ_OWNER_CONTEXT, 1u, 0u) == RKG_HWQ_QPATH_GROUP &&
        RkgHwqQueuePath(RKG_HWQ_OWNER_CONTEXT, 0u, 0u) == RKG_HWQ_QPATH_SYSTEM &&
        RkgHwqQueuePath(RKG_HWQ_OWNER_CONTEXT, 0u, 1u) == RKG_HWQ_QPATH_GDI &&
        RkgHwqQueuePath(RKG_HWQ_OWNER_HWCTX, 0u, 0u) == RKG_HWQ_QPATH_REJECT &&
        RkgHwqQueuePath(RKG_HWQ_OWNER_CTX_NOFLAG, 0u, 1u) == RKG_HWQ_QPATH_REJECT &&
        RkgHwqQueuePath(RKG_HWQ_OWNER_INVALID, 1u, 0u) == RKG_HWQ_QPATH_REJECT,
        "queues take a CS index only with a group; a no-group context is split into the system and GDI paths");

  // 系统上下文队列的提交：PASSIVE 当场执行分页表，更高 IRQL 交给调度线程；别的归属不走这条路。
  Check(RkgHwqSysSubmitRoute(RKG_HWQ_OWNER_CONTEXT, 1u) == RKG_HWQ_SYSSUB_INLINE &&
        RkgHwqSysSubmitRoute(RKG_HWQ_OWNER_CONTEXT, 0u) == RKG_HWQ_SYSSUB_STAGED &&
        RkgHwqSysSubmitRoute(RKG_HWQ_OWNER_HWCTX, 1u) == RKG_HWQ_SYSSUB_REJECT,
        "system context submissions run inline at PASSIVE and are staged above it");

  // 板上那一串：系统设备上的系统上下文 flags 0x15 → 接受 → 无组 → 系统队列 → PASSIVE 内联提交。
  Owner = RkgHwqOwnerFromMagic(CtxMagic,
                               (RkgHwqAcceptHwQueueSupported(1u, 1u) == RKG_HWQ_ACCEPT_YES) ? 1u : 0u);
  Path = RkgHwqQueuePath(Owner, 0u, 0u);
  Route = RkgHwqSysSubmitRoute(Owner, 1u);
  Check(Owner == RKG_HWQ_OWNER_CONTEXT && Path == RKG_HWQ_QPATH_SYSTEM && Route == RKG_HWQ_SYSSUB_INLINE,
        "[board] system context flags 0x15: accepted, no group, queue follows the CPU paging path");

  // 同一串换成普通上下文（有组）：仍然是 CreateContext 的句柄，但走组里的 CS 号。系统上下文那条路只在 Group = NULL 时进入，
  // 所以这里核 QueuePath，不看 SysSubmitRoute。
  Owner = RkgHwqOwnerFromMagic(CtxMagic,
                               (RkgHwqAcceptHwQueueSupported(1u, 1u) == RKG_HWQ_ACCEPT_YES) ? 1u : 0u);
  Check(Owner == RKG_HWQ_OWNER_CONTEXT && RkgHwqQueuePath(Owner, 1u, 0u) == RKG_HWQ_QPATH_GROUP,
        "[board] same sequence on a normal context: the queue takes a CS index in its own group");

  // 进度栅栏只前进：分页表执行完写 64 位值，重复或倒退回 0（与硬件队列的写值同一条规则）。
  Check(RkgHwqProgressAdvance(0ull, 42ull, &Val) == 1u && Val == 42ull &&
        RkgHwqProgressAdvance(42ull, 42ull, &Val) == 0u &&
        RkgHwqProgressAdvance(42ull, 41ull, &Val) == 0u &&
        RkgHwqProgressAdvance(42ull, 43ull, &Val) == 1u && Val == 43ull,
        "the progress fence advances only forward after the paging table runs");
  // 系统先写大值、驱动后写小值：系统在提交被拒或上下文被作废后替已交出的提交写栅栏（VidSchiSimulateProgressFenceCompletion），
  // 驱动随后完成一笔较早的提交。写函数在比较交换前后都按这条判定，栅栏不回退。
  Check(RkgHwqProgressAdvance(4294968626ull, 4294968600ull, &Val) == 0u &&
        RkgHwqProgressAdvance(4294968626ull, 4294968626ull, &Val) == 0u &&
        RkgHwqProgressAdvance(4294968600ull, 4294968626ull, &Val) == 1u && Val == 4294968626ull,
        "the OS wrote a larger value first: the driver's smaller value is not written, the fence never goes back");

  // 系统上下文提交只核进度栅栏：DMA 地址不要求 64 字节对齐、长度 0 也按"没有记录"处理（与分页包同一条规则）。
  Check(RkgHwqSysSubmitPlan(0ull, 1ull) == RKG_HWQ_SYS_R_FENCE_VA &&
        RkgHwqSysSubmitPlan(0x1001ull, 1ull) == RKG_HWQ_SYS_R_FENCE_VA &&
        RkgHwqSysSubmitPlan(0x1000ull, 0ull) == RKG_HWQ_SYS_R_FENCE_ID &&
        RkgHwqSysSubmitPlan(0x1000ull, 42ull) == RKG_HWQ_SYS_R_OK,
        "system context submit checks the progress fence only; DMA alignment and zero length follow the paging path");

  // 系统上下文建队列时进度栅栏的 CPU 映射为 NULL。提交时的写地址二选一：
  // 提交给的 → 驱动经分页进程页表建的映射；建队列给的是只读映射，不参与。两处都空时，映射延后（FencePending）的队列放行，
  // 写地址由完成路径补建。板上没有走到提交（建队列先失败），栅栏 GPU VA 的真实值未查到；驱动映射用 8 字节对齐的占位值 [推断]。
  Check(RkgHwqSysSubmitPlanVa(0ull, 0ull, 0u, 1ull, &Val) == RKG_HWQ_SYS_R_FENCE_VA &&
        RkgHwqSysSubmitPlanVa(0ull, 0ull, 1u, 1ull, &Val) == RKG_HWQ_SYS_R_OK &&
        RkgHwqSysSubmitPlanVa(0ull, 0ull, 1u, 0ull, &Val) == RKG_HWQ_SYS_R_FENCE_ID,
        "a system queue with no write address is rejected unless the driver's fence mapping is still pending; the fence id is checked first either way");
  Check(RkgHwqSysSubmitPlanVa(0ull, 0x12346000ull, 0u, 42ull, &Val) == RKG_HWQ_SYS_R_OK && Val == 0x12346000ull &&
        RkgHwqSysSubmitPlanVa(0x2000ull, 0x12346000ull, 0u, 42ull, &Val) == RKG_HWQ_SYS_R_OK && Val == 0x2000ull,
        "the fence write address picks the submit VA first, then the driver mapping; the read-only create-time VA is never used");
  Check(RkgHwqSysSubmitPlanVa(0ull, 0x12346001ull, 0u, 42ull, &Val) == RKG_HWQ_SYS_R_FENCE_VA &&
        RkgHwqSysSubmitPlanVa(0ull, 0x12346000ull, 0u, 0ull, &Val) == RKG_HWQ_SYS_R_FENCE_ID &&
        RkgHwqSysSubmitPlanVa(0x1001ull, 0ull, 0u, 42ull, &Val) == RKG_HWQ_SYS_R_FENCE_VA,
        "the driver mapping is checked like the OS mappings: 8-byte aligned, fence id not 0");

  // 板上系统建分页队列时两个地址都为 0。它不是延后映射：建队列直接成功，完成地址由分页提交另给。
  Check(RkgHwqCreateFencePlan(RKG_HWQ_QPATH_SYSTEM, 0ull) == RKG_HWQ_FENCE_CREATE_SUBMIT &&
        RkgHwqCreateFencePlan(RKG_HWQ_QPATH_SYSTEM, 0x12346000ull) == RKG_HWQ_FENCE_CREATE_MAP &&
        RkgHwqCreateFencePlan(RKG_HWQ_QPATH_GROUP, 0ull) == RKG_HWQ_FENCE_CREATE_SUBMIT &&
        RkgHwqCreateFencePlan(RKG_HWQ_QPATH_GROUP, 0x12346000ull) == RKG_HWQ_FENCE_CREATE_SUBMIT,
        "[board] zero create-time fence addresses select submit-supplied completion; grouped queues need no create-time address");

  // 完成路径用板上同类分页提交的内核 CPU VA；没有建队列映射或 FencePending 也不影响。仍缺提交地址才拒绝。
  Check(RkgHwqSysSubmitPlanVa(0x2000ull, 0ull, 0u, 42ull, &Val) == RKG_HWQ_SYS_R_OK && Val == 0x2000ull &&
        RkgHwqProgressAdvance(0ull, 42ull, &Val) == 1u && Val == 42ull &&
        RkgHwqSysSubmitPlanVa(0ull, 0ull, 0u, 42ull, &Val) == RKG_HWQ_SYS_R_FENCE_VA,
        "[board] a queue created with two zero addresses completes through the submit CPU VA without a driver mapping");

  // 板上 dwm 的 GDI 空上下文。HwSch = 1 时它以 flags 0x16 = GdiContext | VirtualAddressing | HwQueueSupported
  // 来建，被本驱动拒绝后 dwm 反复崩溃；flags 0x6 是 HwSch 关时的同一个上下文，逐字建成、不需要接受标志。
// [SDK: shared/d3dkmddi.h]。
  Check(RkgHwqNullCtxPlan(0x16u, 0u, 0u) == RKG_HWQ_NULLCTX_REJECT && RkgHwqNullCtxPlan(0x6u, 0u, 0u) == RKG_HWQ_NULLCTX_NONE,
        "[board] with hardware scheduling off, flags 0x16 is still rejected while 0x6 is accepted without any DDI hook");
  Check(RkgHwqNullCtxPlan(0x16u, 1u, 1u) == RKG_HWQ_NULLCTX_ACCEPT &&
        RkgHwqNullCtxPlan(0x16u, 0u, 1u) == RKG_HWQ_NULLCTX_REJECT &&
        RkgHwqNullCtxPlan(0x16u, 1u, 0u) == RKG_HWQ_NULLCTX_REJECT &&
        RkgHwqNullCtxPlan(0x6u, 0u, 0u) == RKG_HWQ_NULLCTX_NONE &&
        RkgHwqNullCtxPlan(0x6u, 1u, 1u) == RKG_HWQ_NULLCTX_NONE,
        "[board] the GDI context takes HwQueueSupported only with hardware scheduling active; flags 0x6 never needs the flag");

  // GDI 无组 → GDI 路。写地址与系统队列同一条判定，但 GDI 不建驱动映射：建队列两个地址都为 0 时每次提交必须给 CPU 地址。
  Owner = RkgHwqOwnerFromMagic(CtxMagic, (RkgHwqNullCtxPlan(0x16u, 1u, 1u) == RKG_HWQ_NULLCTX_ACCEPT) ? 1u : 0u);
  Check(Owner == RKG_HWQ_OWNER_CONTEXT && RkgHwqQueuePath(Owner, 0u, 1u) == RKG_HWQ_QPATH_GDI &&
        RkgHwqCreateFencePlan(RKG_HWQ_QPATH_GDI, 0ull) == RKG_HWQ_FENCE_CREATE_SUBMIT &&
        RkgHwqCreateFencePlan(RKG_HWQ_QPATH_GDI, 0x12346000ull) == RKG_HWQ_FENCE_CREATE_SUBMIT &&
        RkgHwqSysSubmitRoute(RKG_HWQ_OWNER_CONTEXT, 1u) == RKG_HWQ_SYSSUB_INLINE,
        "[board] a GDI queue is created with zero fence addresses, never maps the GPU VA, and runs inline at PASSIVE");
  Check(RkgHwqSysSubmitPlanVa(0ull, 0ull, 0u, 42ull, &Val) == RKG_HWQ_SYS_R_FENCE_VA &&
        RkgHwqSysSubmitPlanVa(0x2000ull, 0ull, 0u, 42ull, &Val) == RKG_HWQ_SYS_R_OK && Val == 0x2000ull,
        "each GDI submission supplies the fence write address; without one it is rejected or the queue has none");

  // GDI 提交执行私有数据里的至多一条 'DBLT' 记录（RkgSubmitNull 的判定）：合格执行、残缺跳过、别的内容无操作。
  // 记录长度取 sizeof(RKG_DISP_BLT_REC) = 336（RKG_HWQ_GDI_REC_BYTES，hwq_exec.c 的 C_ASSERT 锁住）。不执行分两种原因：
  // 私有数据放不下一条记录（长度不足），记录的 Size 不等于记录大小（Size 不符）。
  Check(RkgHwqGdiRecordPlan(RKG_HWQ_GDI_REC_BYTES, 0x544C4244u, RKG_HWQ_GDI_REC_BYTES, RKG_HWQ_GDI_REC_BYTES) == RKG_HWQ_GDI_EXEC &&
        RkgHwqGdiRecordPlan(RKG_HWQ_GDI_REC_BYTES + 96u, 0x544C4244u, RKG_HWQ_GDI_REC_BYTES, RKG_HWQ_GDI_REC_BYTES) == RKG_HWQ_GDI_EXEC &&
        RkgHwqGdiRecordPlan(336u, 0x414D4442u, 336u, 336u) == RKG_HWQ_GDI_NOP &&
        RkgHwqGdiRecordPlan(0u, 0u, 0u, 336u) == RKG_HWQ_GDI_NOP,
        "the GDI queue executes a complete 'DBLT' record (also with a fence record after it) and treats anything else as no-op");
  Check(RkgHwqGdiRecordPlan(4u, 0x544C4244u, 0u, RKG_HWQ_GDI_REC_BYTES) == RKG_HWQ_GDI_SKIP_SHORT &&
        RkgHwqGdiRecordPlan(RKG_HWQ_GDI_REC_BYTES - 1u, 0x544C4244u, RKG_HWQ_GDI_REC_BYTES, RKG_HWQ_GDI_REC_BYTES) == RKG_HWQ_GDI_SKIP_SHORT,
        "a 'DBLT' head with fewer than 336 private bytes is skipped as too short");
  Check(RkgHwqGdiRecordPlan(RKG_HWQ_GDI_REC_BYTES, 0x544C4244u, 0u, RKG_HWQ_GDI_REC_BYTES) == RKG_HWQ_GDI_SKIP_SIZE &&
        RkgHwqGdiRecordPlan(RKG_HWQ_GDI_REC_BYTES, 0x544C4244u, RKG_HWQ_GDI_REC_BYTES + 8u, RKG_HWQ_GDI_REC_BYTES) == RKG_HWQ_GDI_SKIP_SIZE,
        "a 'DBLT' record whose Size is not 336 is skipped as a size mismatch");
  Check(strcmp(RkgHwqGdiPlanName(RKG_HWQ_GDI_SKIP_SHORT), RkgHwqGdiPlanName(RKG_HWQ_GDI_SKIP_SIZE)) != 0 &&
        strcmp(RkgHwqGdiPlanName(9u), "?") == 0, "the two skip reasons have distinct names; an unknown plan is \"?\"");

  // SignalMonitoredFence 按提交类型分路（d3dkmddi.h 的三个值与一个越界值）。
  Check(RkgHwqFenceRoute(0u, 0u, RKG_HWQ_GDI_NOP) == RKG_HWQ_FENCE_ROUTE_PAGING &&
        RkgHwqFenceRoute(0u, 1u, RKG_HWQ_GDI_EXEC) == RKG_HWQ_FENCE_ROUTE_PAGING,
        "BUILD_PAGING_BUFFER (0): the fence record goes at the paging write position");
  Check(RkgHwqFenceRoute(1u, 0u, RKG_HWQ_GDI_EXEC) == RKG_HWQ_FENCE_ROUTE_GDI &&
        RkgHwqFenceRoute(1u, 0u, RKG_HWQ_GDI_NOP) == RKG_HWQ_FENCE_ROUTE_GDI &&
        RkgHwqFenceRoute(1u, 0u, RKG_HWQ_GDI_SKIP_SIZE) == RKG_HWQ_FENCE_ROUTE_REFUSE_GDI,
        "RENDERGDI (1): placed after the 'DBLT' record for the GDI executor; an incomplete record is refused");
  Check(RkgHwqFenceRoute(2u, 0u, RKG_HWQ_GDI_EXEC) == RKG_HWQ_FENCE_ROUTE_GDI &&
        RkgHwqFenceRoute(2u, 1u, RKG_HWQ_GDI_NOP) == RKG_HWQ_FENCE_ROUTE_GPU &&
        RkgHwqFenceRoute(1u, 1u, RKG_HWQ_GDI_NOP) == RKG_HWQ_FENCE_ROUTE_GPU,
        "PRESENTBLT (2): a no-group queue is handled like RENDERGDI; on a grouped queue (types 1 and 2) the GPU writes "
        "the value from instructions appended to the present command stream");
  Check(RkgHwqFenceRoute(3u, 0u, RKG_HWQ_GDI_NOP) == RKG_HWQ_FENCE_ROUTE_REFUSE_TYPE &&
        RkgHwqFenceRoute(0xFFFFFFFFu, 0u, RKG_HWQ_GDI_NOP) == RKG_HWQ_FENCE_ROUTE_REFUSE_TYPE &&
        strcmp(RkgHwqFenceRouteName(99u), "?") == 0,
        "an out-of-range submission type (3, 0xffffffff) is refused");
}

// =====================================================================================================================
// H52：挂起完成中断的句柄判定（RkgHwqSuspendReportPlan）与一次性开关 HwSch = 2 的换算（RkgHwSchRegMap）。
//   句柄判定的真实输入取开发板实测：dwm 的上下文 FFFF898B16AC2340（组 4099），建上下文时系统给的运行时句柄
//   FFFF898B14C9A5D0，挂起栅栏 1。驱动若把前者报给系统，系统在中断级读它 + 8 处的值当调度器上下文，整机复位。
//   开关换算的真实输入：开发板实测 HwSch = 1 时 "os allows 1 (query ok 1)"；2 与 3 是新增的取值，按设想值输入；
//   另把非法值（4、0x80000000、0xFFFFFFFF）与"没有这个值"各输入一遍。
// =====================================================================================================================

void
TestHwsSuspendReport (void)
{
  const uint64_t Drv = 0xFFFF898B16AC2340ull;          // 开发板实测：驱动句柄（RKG_CONTEXT）
  const uint64_t Rt = 0xFFFF898B14C9A5D0ull;           // 开发板实测：同一上下文建立时系统给的运行时句柄
  static const struct {
    uint32_t    Present;
    uint32_t    Value;
    const char *What;
  } Bad[] = {
    { 1u, 4u,          "写 4" },
    { 1u, 0x80000000u, "写 0x80000000" },
    { 1u, 0xFFFFFFFFu, "写 0xFFFFFFFF" },
  };
  RKG_HWSCH_MAP  Map;
  RKG_HWSCH_PLAN Plan;
  uint32_t       I;

  Section("KMD-HWS-SUSP hws suspend report");

  // 完成中断的句柄
  Check(RkgHwqSuspendReportPlan(Rt, Drv, 0u) == RKG_HWQ_SUSP_RPT_SEND,
        "[board] runtime handle FFFF898B14C9A5D0, driver handle FFFF898B16AC2340, not destroyed -> report with the runtime handle");
  Check(RkgHwqSuspendReportPlan(Drv, Drv, 0u) == RKG_HWQ_SUSP_RPT_DRIVER,
        "[board] the old report (driver handle FFFF898B16AC2340 as hContext) is refused, not sent to the OS");
  Check(RkgHwqSuspendReportPlan(0u, Drv, 0u) == RKG_HWQ_SUSP_RPT_NO_RT,
        "no runtime handle recorded -> not reported (the OS would read address 8 at interrupt level)");
  Check(RkgHwqSuspendReportPlan(Rt, Drv, 1u) == RKG_HWQ_SUSP_RPT_DESTROYED &&
        RkgHwqSuspendReportPlan(0u, Drv, 1u) == RKG_HWQ_SUSP_RPT_DESTROYED &&
        RkgHwqSuspendReportPlan(Drv, Drv, 1u) == RKG_HWQ_SUSP_RPT_DESTROYED,
        "a destroyed context is never reported, whatever the handles are (destroyed is checked first)");
  Check(RkgHwqSuspendReportPlan(Rt, 0u, 0u) == RKG_HWQ_SUSP_RPT_SEND,
        "a missing driver handle does not block the report: only the runtime handle goes to the OS");
  Check(RkgHwqSuspendReportPlan(Rt, Drv, 0xFFFFFFFFu) == RKG_HWQ_SUSP_RPT_DESTROYED,
        "any non-zero destroyed flag counts as destroyed");
  for (I = RKG_HWQ_SUSP_RPT_SEND; I <= RKG_HWQ_SUSP_RPT_DRIVER; I++) {
    Check(strcmp(RkgHwqSuspendReportName(I), "?") != 0, "report verdict %u has a name: %s", I, RkgHwqSuspendReportName(I));
  }
  Check(strcmp(RkgHwqSuspendReportName(RKG_HWQ_SUSP_RPT_DRIVER + 1u), "?") == 0, "an unknown verdict name is \"?\"");

  // 一次性开关：注册表值与写回
  Check(RKG_HWSCH_REG_OFF == 0u && RKG_HWSCH_REG_ON == 1u && RKG_HWSCH_REG_ONCE == 2u && RKG_HWSCH_REG_QUERY == 3u,
        "registry values 0 / 1 / 2 / 3 = off / on / on for this load / query only");
  Check(RkgHwSchRegMap(0u, 2u, 1u, &Map) == RKG_HWSCH_MAP_PLAIN && Map.WriteBack == 0u && Map.Present == 0u && Map.Value == 0u,
        "no Parameters\\HwSch (Value ignored, even 2) -> nothing written, switch absent as before");
  Check(RkgHwSchRegMap(1u, 0u, 1u, &Map) == RKG_HWSCH_MAP_PLAIN && Map.WriteBack == 0u && Map.Present == 1u && Map.Value == 0u,
        "HwSch = 0 -> nothing written, switch 0 as before");
  Check(RkgHwSchRegMap(1u, 1u, 1u, &Map) == RKG_HWSCH_MAP_PLAIN && Map.WriteBack == 0u && Map.Value == RKG_HWSCH_ON &&
        RkgHwSchPlan(Map.Present, Map.Value, 1u, 1u, &Plan) == RKG_HWSCH_R_ENABLED && Plan.Declare == 1u,
        "[board] HwSch = 1, os allows 1 (query ok 1) -> declared, registry left as 1");
  Check(RkgHwSchRegMap(1u, 2u, 1u, &Map) == RKG_HWSCH_MAP_ONCE_ON && Map.WriteBack == 1u && Map.Value == RKG_HWSCH_ON,
        "HwSch = 2, first pass -> write 0 back; written -> switch 1 for this load");
  Check(RkgHwSchPlan(Map.Present, Map.Value, 1u, 1u, &Plan) == RKG_HWSCH_R_ENABLED && Plan.Declare == 1u &&
        RkgHwSchNormalize(Map.Present, Map.Value) == RKG_HWSCH_ON,
        "[board answer] HwSch = 2 written back, os allows 1 (query ok 1) -> declared exactly as switch 1");
  Check(RkgHwSchRegMap(1u, 2u, 0u, &Map) == RKG_HWSCH_MAP_ONCE_FAILED && Map.WriteBack == 1u && Map.Value == RKG_HWSCH_OFF &&
        RkgHwSchPlan(Map.Present, Map.Value, 1u, 1u, &Plan) == RKG_HWSCH_R_OFF && Plan.Query == 0u && Plan.Declare == 0u,
        "HwSch = 2 but writing 0 back failed -> switch 0 (no query, no declare), so a reset cannot repeat");
  Check(RkgHwSchRegMap(1u, 3u, 1u, &Map) == RKG_HWSCH_MAP_QUERY && Map.WriteBack == 0u && Map.Value == RKG_HWSCH_QUERY_ONLY &&
        RkgHwSchPlan(Map.Present, Map.Value, 1u, 1u, &Plan) == RKG_HWSCH_R_QUERY_ONLY && Plan.Query == 1u && Plan.Declare == 0u,
        "HwSch = 3 -> query the OS only (internal switch 2), registry left as 3");
  for (I = 0; I < (uint32_t)(sizeof(Bad) / sizeof(Bad[0])); I++) {
    Check(RkgHwSchRegMap(Bad[I].Present, Bad[I].Value, 1u, &Map) == RKG_HWSCH_MAP_PLAIN && Map.WriteBack == 0u &&
          Map.Value == Bad[I].Value && RkgHwSchPlan(Map.Present, Map.Value, 1u, 1u, &Plan) == RKG_HWSCH_R_BAD_SWITCH &&
          Plan.Query == 0u,
          "%s -> passed through unchanged, nothing written, treated as 0 with the bad-switch reason", Bad[I].What);
  }
  Check(RkgHwSchRegMap(1u, 2u, 1u, NULL) == RKG_HWSCH_MAP_ONCE_ON && RkgHwSchRegMap(1u, 2u, 0u, NULL) == RKG_HWSCH_MAP_ONCE_FAILED,
        "Out = NULL still returns the reason");
  for (I = RKG_HWSCH_MAP_PLAIN; I <= RKG_HWSCH_MAP_QUERY; I++) {
    Check(strcmp(RkgHwSchMapName(I), "?") != 0, "map reason %u has a name: %s", I, RkgHwSchMapName(I));
  }
  Check(strcmp(RkgHwSchMapName(RKG_HWSCH_MAP_QUERY + 1u), "?") == 0, "an unknown map reason name is \"?\"");
}

// =====================================================================================================================
// H57：固件优先级重排的判定（RkgHwqReorderPlan）。
//   真实输入取开发板实测（clprobe -loader ARM64）：组 4112 在 CSG 4、组 4113 在 CSG 5，两个组各有一笔
//   CSG SUSPEND 在等 ack（"suspend sent … ack deadline 100 ms"）。4112 的 ack 先到，解绑后重排打印
//   "0:13 1:15 2:14 3:12 5:11"，随后对 CSG 5 的 ENDPOINT_CONFIG 等满 100 ms 没确认（"sent 20 unacked 20"），排整卡复位；
//   两笔挂起本身在 85 / 52 us 内确认。槽号 5、槽 4 空、CSG 5 的当前值 10 与目标 11 都是日志原文；其余四槽的档位与
//   "排最前"按日志取值反推（15、14、13、12 依次对应排在它前面的组数 0、1、2、3）。
//   "挂起在等 ack"这一个输入来自槽的挂起请求记录（suspack.h 的 RkgSuspInFlight）：不论发起方是哪一条路径，
//   都是同一个槽的 CSG 状态转换未完成，对重排的影响相同。
// =====================================================================================================================

void
TestHwqReorder (void)
{
  RKG_HWQ_REORDER_SLOT S[RKG_HWQ_REORDER_SLOTS];
  RKG_HWQ_REORDER_PLAN Plan;
  uint32_t             I;

  Section("KMD-HWS-SUSP hwq fw prio reorder");

  // 全清：Present = 0，其余字段不参与判定
  for (I = 0; I < RKG_HWQ_REORDER_SLOTS; I++) {
    S[I].Present = 0u;
    S[I].Tier = 0u;
    S[I].Rank = 0u;
    S[I].SuspPending = 0u;
    S[I].Cur = 0u;
  }

  // 1. 板上那一刻：0..3 在槽（中/高档混排），4 空，5 在槽且 SUSPEND 在等 ack，当前值 10
  S[0].Present = 1u; S[0].Tier = RKG_HWQ_TIER_MEDIUM; S[0].Rank = 3u; S[0].Cur = 13u;
  S[1].Present = 1u; S[1].Tier = RKG_HWQ_TIER_HIGH;   S[1].Rank = 5u; S[1].Cur = 15u;
  S[2].Present = 1u; S[2].Tier = RKG_HWQ_TIER_HIGH;   S[2].Rank = 4u; S[2].Cur = 14u;
  S[3].Present = 1u; S[3].Tier = RKG_HWQ_TIER_MEDIUM; S[3].Rank = 2u; S[3].Cur = 12u;
  S[5].Present = 1u; S[5].Tier = RKG_HWQ_TIER_MEDIUM; S[5].Rank = 0u; S[5].Cur = 10u;
  S[5].SuspPending = 1u;
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_OK && Plan.High == 1u &&
        Plan.Want[0] == 13u && Plan.Want[1] == 15u && Plan.Want[2] == 14u && Plan.Want[3] == 12u &&
        Plan.Want[4] == 0u && Plan.Want[5] == 10u,
        "[board] slots 0:13 1:15 2:14 3:12, slot 4 empty, slot 5 (SUSPEND in flight, value 10) -> the same values as the "
        "board log, slot 5 keeps its value");
  Check(Plan.WriteMask == 0u && Plan.DeferredMask == (1u << 5),
        "[board] slot 5 is not written: no ENDPOINT_CONFIG goes out, so the 100 ms ack wait that reset the board cannot happen");
  // 1b. 文档示例的现场（priority-bands/troubleshooting.md）：槽 3 当前 11、目标 12，其余四槽与当前值相同。
  //     行能打印，且只写槽 3；槽 5 的 10 是挂起保留的当前值。
  S[3].Cur = 11u;
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_OK && Plan.Want[3] == 12u &&
        Plan.Want[5] == 10u && Plan.WriteMask == (1u << 3) && Plan.DeferredMask == (1u << 5),
        "doc example: slot 3 11 -> 12 makes the line print as \"0:13 1:15 2:14 3:12 5:10 (...)\" and only slot 3 is written");
  S[3].Cur = 12u;
  S[5].SuspPending = 0u;
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_OK && Plan.Want[5] == 11u &&
        Plan.WriteMask == (1u << 5) && Plan.DeferredMask == 0u,
        "[board] without the suspend, slot 5 gets 11 (the value the board log tried to write) and is the only slot written");
  S[5].Present = 0u;
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_OK && Plan.WriteMask == 0u &&
        Plan.Want[0] == 13u && Plan.Want[1] == 15u && Plan.Want[2] == 14u && Plan.Want[3] == 12u,
        "[board] after the suspend is acked and slot 5 is unbound the reorder yields the same four values: nothing is resent");
  S[5].Present = 1u;
  S[5].SuspPending = 1u;

  // 2. 挂起在途的槽"视同已经离槽"：把它算进排名会让别的槽多一个 Ahead，值差 1；只有它一个高档时
  //    其余槽回到原公式（没有高档组就不重排）
  S[0].Present = 0u; S[1].Present = 1u; S[2].Present = 1u; S[3].Present = 0u;
  S[1].Tier = RKG_HWQ_TIER_MEDIUM; S[1].Rank = 2u; S[1].Cur = 8u;
  S[2].Tier = RKG_HWQ_TIER_HIGH;   S[2].Rank = 4u; S[2].Cur = 0u;
  S[5].Tier = RKG_HWQ_TIER_HIGH;   S[5].Rank = 5u; S[5].Cur = 10u; S[5].SuspPending = 1u;
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_OK && Plan.High == 1u &&
        Plan.Want[1] == 14u && Plan.Want[2] == 15u && Plan.Want[5] == 10u &&
        Plan.WriteMask == ((1u << 1) | (1u << 2)) && Plan.DeferredMask == (1u << 5),
        "a suspended slot does not count as ahead: slot 2 gets 15 and slot 1 gets 14 (13 if the leaving group counted)");
  S[2].Tier = RKG_HWQ_TIER_MEDIUM; S[2].Rank = 4u;
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_OK && Plan.High == 0u &&
        Plan.Want[1] == 14u,
        "only the suspended group is high-tier -> the remaining slots use the plain formula (slot 1 = 14), no reorder");

  // 2b. 撞值窗口：唯一的高档组在挂起，其余按原公式。槽 5 的高档组正在挂起、保留旧值 11；槽 4 的中档组
  //     新值也是 8 + 7 - 4 = 11。两个槽的固件优先级暂时相同，但槽 5 的组不可运行、随后在这次挂起的 ack 收尾时
  //     解绑，所以可以接受。这里同时把槽 1（14）与槽 2（13）的具体取值钉住。
  S[0].Present = 0u; S[3].Present = 0u;
  S[1].Tier = RKG_HWQ_TIER_MEDIUM; S[1].Rank = 2u; S[1].Cur = 8u;
  S[2].Tier = RKG_HWQ_TIER_MEDIUM; S[2].Rank = 2u; S[2].Cur = 0u;
  S[4].Present = 1u; S[4].Tier = RKG_HWQ_TIER_MEDIUM; S[4].Rank = 2u; S[4].Cur = 0u;
  S[5].Tier = RKG_HWQ_TIER_HIGH;   S[5].Rank = 5u; S[5].Cur = 11u; S[5].SuspPending = 1u;
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_OK && Plan.High == 0u &&
        Plan.Want[1] == 14u && Plan.Want[2] == 13u && Plan.Want[4] == 11u && Plan.Want[5] == 11u &&
        Plan.WriteMask == ((1u << 1) | (1u << 2) | (1u << 4)) && Plan.DeferredMask == (1u << 5),
        "collision window: the suspended high-tier slot 5 keeps 11 while slot 4's plain formula also yields 11; "
        "slots 1 and 2 get 14 and 13, and the suspended group is not written");
  S[4].Present = 0u; S[5].SuspPending = 0u;
  S[5].Tier = RKG_HWQ_TIER_MEDIUM; S[5].Cur = 10u;

  // 2c. 板上现场（HwSch = 0、MidPreempt = 1，vkperf -t compute 循环）：中途抢占 request 282
  //     的挂起同步 100 ms 没确认、转异步等待（"preempt: request 282: 1 group(s) suspended, 1 still waiting for the
  //     suspend ack"），随后的重排对 CSG 1..4 写了 ENDPOINT_CONFIG（"fw prio reorder ack timeout (sent 1e unacked
  //     10)"），CSG 4 的挂起转换没完成、固件不确认，判引擎死、约 2.25 s 后蓝屏 0x116。现行判定把
  //     挂起在途的槽 4 视同离槽：只写槽 1..3（0x0e），DeferredMask = 0x10，等挂起确认后再重排。
  //     槽号 4 与掩码 0x1e / 0x10 是开发板实测（日志原文）；板上日志没有逐槽优先级值，槽 1..3 的档位与当前值按
  //     原公式目标 14 / 13 / 12 配对构造，槽 4 的当前值 11 自设。
  for (I = 0; I < RKG_HWQ_REORDER_SLOTS; I++) {
    S[I].Present = 0u; S[I].Tier = 0u; S[I].Rank = 0u; S[I].SuspPending = 0u; S[I].Cur = 0u;
  }
  S[1].Present = 1u; S[1].Tier = RKG_HWQ_TIER_MEDIUM; S[1].Rank = 2u; S[1].Cur = 8u;
  S[2].Present = 1u; S[2].Tier = RKG_HWQ_TIER_MEDIUM; S[2].Rank = 2u; S[2].Cur = 0u;
  S[3].Present = 1u; S[3].Tier = RKG_HWQ_TIER_MEDIUM; S[3].Rank = 2u; S[3].Cur = 0u;
  S[4].Present = 1u; S[4].Tier = RKG_HWQ_TIER_MEDIUM; S[4].Rank = 2u; S[4].Cur = 11u; S[4].SuspPending = 1u;
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_OK &&
        Plan.Want[1] == 14u && Plan.Want[2] == 13u && Plan.Want[3] == 12u && Plan.Want[4] == 11u &&
        Plan.WriteMask == 0x0eu && Plan.DeferredMask == 0x10u,
        "[board] T32: CSG 4's preempt suspend (request 282) is still unacked, so the reorder writes only slots 1..3 "
        "(0x0e) and defers 4; the board's build wrote 4 as well (sent 1e unacked 10) and faulted the engine");
  S[4].Present = 0u; S[4].SuspPending = 0u; S[4].Cur = 0u;

  // 3. 没有高档：原公式逐槽（中档 8..15、低档 0..7），与没有硬件调度时逐值相同
  for (I = 0; I < RKG_HWQ_REORDER_SLOTS; I++) {
    S[I].Present = 1u;
    S[I].Tier = RKG_HWQ_TIER_MEDIUM;
    S[I].Rank = 2u;
    S[I].SuspPending = 0u;
    S[I].Cur = 0u;
  }
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_OK && Plan.High == 0u &&
        Plan.Want[0] == 15u && Plan.Want[1] == 14u && Plan.Want[2] == 13u && Plan.Want[3] == 12u &&
        Plan.Want[4] == 11u && Plan.Want[5] == 10u && Plan.Want[6] == 9u && Plan.Want[7] == 8u &&
        Plan.WriteMask == 0xFFu,
        "no high-tier group -> the plain formula (medium 8..15 by slot), every slot written once");

  // 4. 开关关：高档按中档算（硬约束），低档仍是 0..7
  S[1].Tier = RKG_HWQ_TIER_HIGH;
  S[7].Tier = RKG_HWQ_TIER_LOW;
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 0u, -1, &Plan) == RKG_HWQ_REORDER_OK && Plan.High == 0u &&
        Plan.Want[1] == 14u && Plan.Want[7] == 0u,
        "FwPrioReorder = 0: a high-tier group uses the medium formula (14), the low-tier one 0 at slot 7");

  // 5. 刚绑槽的组（SkipSlot）：只算目标值、不写；同一现场不传 SkipSlot 时要写
  for (I = 0; I < RKG_HWQ_REORDER_SLOTS; I++) {
    S[I].Present = 0u; S[I].SuspPending = 0u; S[I].Cur = 0u;
  }
  S[1].Present = 1u; S[1].Tier = RKG_HWQ_TIER_HIGH;   S[1].Rank = 5u; S[1].Cur = 15u;
  S[4].Present = 1u; S[4].Tier = RKG_HWQ_TIER_MEDIUM; S[4].Rank = 2u; S[4].Cur = 11u;   // 绑槽时按原公式预置 8 + 7 - 4
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, 4, &Plan) == RKG_HWQ_REORDER_OK && Plan.Want[4] == 14u &&
        Plan.WriteMask == 0u,
        "the slot just bound (SkipSlot 4) gets its target 14 but is not written: the full programming carries it");
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_OK &&
        Plan.WriteMask == (1u << 4),
        "the same slots without SkipSlot: slot 4's 11 -> 14 is written");

  // 6. 同档同样排最前：槽号小的排前面
  for (I = 0; I < RKG_HWQ_REORDER_SLOTS; I++) {
    S[I].Present = 0u; S[I].SuspPending = 0u; S[I].Cur = 0u;
  }
  S[0].Present = 1u; S[0].Tier = RKG_HWQ_TIER_HIGH;   S[0].Rank = 5u; S[0].Cur = 15u;
  S[2].Present = 1u; S[2].Tier = RKG_HWQ_TIER_MEDIUM; S[2].Rank = 2u;
  S[5].Present = 1u; S[5].Tier = RKG_HWQ_TIER_MEDIUM; S[5].Rank = 2u;
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_OK && Plan.Want[0] == 15u &&
        Plan.Want[2] == 14u && Plan.Want[5] == 13u,
        "equal rank: the lower slot number ranks first (14 for slot 2, 13 for slot 5)");

  // 7. 入参不合格：槽数 0、超过 8、表为空、SkipSlot 越界 -> BAD，出参不写
  Plan.High = 0xDEADBEEFu;
  Check(RkgHwqReorderPlan(0u, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_BAD && Plan.High == 0xDEADBEEFu,
        "count 0 -> bad, nothing written");
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS + 1u, S, 1u, -1, &Plan) == RKG_HWQ_REORDER_BAD &&
        Plan.High == 0xDEADBEEFu, "count above the slot table -> bad, nothing written");
  Check(RkgHwqReorderPlan(1u, NULL, 1u, -1, &Plan) == RKG_HWQ_REORDER_BAD && Plan.High == 0xDEADBEEFu,
        "no slot table -> bad, nothing written");
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, (int32_t)RKG_HWQ_REORDER_SLOTS, &Plan) == RKG_HWQ_REORDER_BAD &&
        Plan.High == 0xDEADBEEFu, "SkipSlot outside the slot table -> bad, nothing written");
  Check(RkgHwqReorderPlan(RKG_HWQ_REORDER_SLOTS, S, 1u, -1, NULL) == RKG_HWQ_REORDER_OK,
        "Out = NULL still returns the verdict");
}

// H59："挂起确认超时 + 重排确认超时"同时发生，与复位入口在引擎故障后的返回值。
// 开发板实测（HwSch = 0、MidPreempt = 1，vkperf -t compute 循环）：
//   板上日志（preempt）：request 282: 1 group(s) suspended, 1 still waiting for the suspend ack
//   板上日志（sched）：fw prio reorder ack timeout (sent 1e unacked 10), kept in slots until reset
//   板上日志（reset）：CSG ack timeout: engine faulted, completions stopped, waiting for the VidSch TDR
// 判死后约 2.25 s 系统蓝屏 0x116；崩溃上下文里的 owner tag 是 DDI 表登记的 DxgkDdiCollectDbgInfo 指针，
// 驱动的 ResetFromTimeout / RestartFromTimeout 都没有被调（两 DDI 的进入行写穿日志，板上日志里没有）。
// =====================================================================================================================

void
TestSuspendReorderTimeout (void)
{
  RKG_ER_SUSPEND_INPUT SIn;
  RKG_ER_INPUT         In;
  RKG_ER_PLAN          Out;
  const uint64_t       Limit = RKG_CSG_SUSPEND_TIMEOUT_US;

  Section("KMD-SCH-PRMT suspend + reorder timeout (T32)");

  // 1. 挂起确认超时转异步等待（板上 request 282：handing 1216.022024 到 deferred 1216.130865，约 108000 us 没确认），
  //    无 CS 致命错误 / 故障、引擎未判死、未到固件确认上限：判 WAIT，不判引擎死。重排因此还有机会跳过这个槽。
  memset(&SIn, 0, sizeof(SIn));
  SIn.Status = (int32_t)0xC00000B5;                    // STATUS_IO_TIMEOUT（板上超时取值）
  SIn.Acked = 0;
  SIn.State = RKG_ER_GROUP_ACTIVE;
  SIn.LimitUs = Limit;
  SIn.WaitedUs = 108000;
  Check(RkgErSuspendPlan(&SIn) == RKG_ER_SUSPEND_WAIT,
        "[board] T32 request 282: suspend unacked after 108000 us with no fault -> asynchronous wait, engine stays alive");

  // 2. 引擎确实判死（原因 2 = CSG ack timeout）后的单引擎复位入口：RkgErPlan 回失败交整卡，
  //    原因值原样带出供失败日志；整卡入口（ResetFromTimeout / RestartFromTimeout）总回 STATUS_SUCCESS，
  //    不在本表可测范围，这里钉的是 ddi.c 升级路径依据的判定函数输出。
  memset(&In, 0, sizeof(In));
  In.Enabled = 1;
  In.Ready = 1;
  In.Completed = 14741u;                               // 板上最后一次报出的完成值（fence 281 的 last completed）
  In.Submitted = 14741u;
  In.Entries = NULL;
  In.LiveGroups = NULL;
  In.Faulted = 1;
  In.FaultReason = 2;
  Check(RkgErPlan(&In, &Out) == RKG_ER_FAIL_FAULTED && !RkgErSucceeded(Out.Result) && Out.FaultReason == 2u,
        "[board] T32: ResetEngine on the faulted engine (reason 2, CSG ack timeout) -> fail, escalate to the adapter reset");
}

// =====================================================================================================================
// H60 调度线程这一轮执不执行无组队列（系统 / GDI 上下文）的提交（hwq.h / hwq_calc.c 的 RkgHwqSysRunPlan）。
//   整卡 TDR 的清理期（ResetFromTimeout 返回到 RestartFromTimeout）里，系统送分页记录并在 PurgeSegments →
//   QueueSystemCommandAndWait → WaitForFence 里等它们的进度栅栏，不推进就不调重启阶段；这一段引擎状态是 RESETTING、
//   判死标志也可能还在，仍要照常执行。其余时候要求 READY 且硬件可用：分页记录里的 AS 刷新与 AS 使能要碰寄存器。
//   输入是板上的现场（清理期：Tdr.Active 1、State RESETTING 2、Faulted 1；常态：READY 1、HwOk 1）与组合现场
//   （判死未复位、LOST、OFF、挂起、READY 但硬件不可用）。
// =====================================================================================================================

void
TestHwqSysRunPlan (void)
{
  RKG_HWQ_SYSRUN_IN   In;
  RKG_HWQ_SYSRUN_PLAN Plan;
  uint32_t            I;

  Section("KMD-HWS-SUSP reset-window system queue runs");

  memset(&In, 0, sizeof(In));
  memset(&Plan, 0, sizeof(Plan));

  // 1. 板上整卡 TDR 两段之间的现场：Tdr.Active 1、State RESETTING 2、Faulted 1（判死标志到 RestartFromTimeout 才清）。
  //    ResetFromTimeout 已复位 GPU 并重载固件（HwOk 1）；系统在清理期送分页记录并等它们的栅栏，这一格必须执行。
  In.TdrActive = 1u; In.EngState = 2u; In.Faulted = 1u; In.HwOk = 1u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_HW && Plan.Run == RKG_HWQ_SYSRUN_HW &&
        Plan.Why == RKG_HWQ_SYSRUN_WHY_TDR,
        "[board] Tdr.Active 1, State RESETTING 2, Faulted 1 in the TDR cleanup: the no-group queues run "
        "(PurgeSegments waits for their progress fences)");

  // 1b. 复位失败（硬件不可用，HwOk 0）的清理期也照样执行：系统同样在等栅栏，分页记录里写寄存器的那几类由 vm.c
  //     按硬件状态自己跳过。
  In.HwOk = 0u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_HW && Plan.Why == RKG_HWQ_SYSRUN_WHY_TDR,
        "the TDR cleanup does not look at the hardware: with the reset failed the no-group queues still run");

  // 2. 清理期里引擎状态是其它取值（停设备改 OFF 0、拆除收成 LOST 3）也一样：判定的第一档只看 Tdr.Active。
  In.EngState = 3u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_HW && Plan.Why == RKG_HWQ_SYSRUN_WHY_TDR,
        "the TDR cleanup wins over a LOST state as well (Tdr.Active is what decides)");
  In.EngState = 0u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_HW && Plan.Why == RKG_HWQ_SYSRUN_WHY_TDR,
        "and over an OFF state");

  // 3. 常态：READY 1、未判死、硬件可用 → 照旧执行
  In.TdrActive = 0u; In.EngState = RKG_HWQ_SYSRUN_ENGINE_READY; In.Faulted = 0u; In.HwOk = 1u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_HW && Plan.Why == RKG_HWQ_SYSRUN_WHY_NORMAL,
        "normal running: engine READY, no fault, hardware usable -> the no-group queues run (unchanged behaviour)");

  // 4. 判死但系统还没调 ResetFromTimeout：不执行（分页记录会去碰寄存器，而固件已判无响应）
  In.Faulted = 1u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_NO && Plan.Why == RKG_HWQ_SYSRUN_WHY_FAULTED,
        "faulted before the adapter reset starts -> nothing runs (the firmware was already judged unresponsive)");

  // 5. READY 但硬件不可用（没上电、接口没就绪、第 0 段判死硬件）：同样不执行
  In.Faulted = 0u; In.HwOk = 0u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_NO && Plan.Why == RKG_HWQ_SYSRUN_WHY_HW,
        "engine READY but the hardware is not usable -> nothing runs");

  // 6. 引擎状态不是 READY（LOST 3、调度线程自己慢复位中的 RESETTING 2）：不执行
  In.EngState = 3u; In.HwOk = 1u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_NO && Plan.Why == RKG_HWQ_SYSRUN_WHY_STATE,
        "engine LOST -> nothing runs");
  In.EngState = 2u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_NO && Plan.Why == RKG_HWQ_SYSRUN_WHY_STATE,
        "engine in an internal reset without a TDR -> nothing runs");

  // 7. 引擎已停止 / 已挂起（温路径的 D3）：不执行，提交留在队列的待发表里
  In.EngState = RKG_HWQ_SYSRUN_ENGINE_OFF;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_NO && Plan.Why == RKG_HWQ_SYSRUN_WHY_OFF,
        "engine stopped -> nothing runs");
  In.EngState = RKG_HWQ_SYSRUN_ENGINE_SUSPENDED;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_NO && Plan.Why == RKG_HWQ_SYSRUN_WHY_SUSPENDED,
        "engine suspended -> nothing runs");

  // 7b. 运行时电源断电期间。开发板实测：硬件调度打开、组件 0 在 F1 时系统上下文送来只含两条分页记录的提交，引擎 4、
  //     RtpmOff 1、HwOk 0（HwOn 为 0）；这一格执行（CPU 执行，AS 命令由 vm.c 挡住），不唤醒。D3（RtpmOff 0）照旧不执行；
  //     RtpmOff 1 而引擎不是 SUSPENDED（上电已把引擎置回 READY、RtpmOff 尚未清）按引擎状态判
  In.EngState = RKG_HWQ_SYSRUN_ENGINE_SUSPENDED; In.HwOk = 0u; In.RtpmOff = 1u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_HW && Plan.Why == RKG_HWQ_SYSRUN_WHY_RTPM_OFF,
        "[board] runtime power off (engine 4, RtpmOff 1, HwOk 0) -> the no-group queues run on the CPU, no wake");
  In.RtpmOff = 0u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_NO && Plan.Why == RKG_HWQ_SYSRUN_WHY_SUSPENDED,
        "D3 suspend (engine 4, RtpmOff 0) -> nothing runs");
  In.EngState = RKG_HWQ_SYSRUN_ENGINE_READY; In.HwOk = 1u; In.RtpmOff = 1u;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_HW && Plan.Why == RKG_HWQ_SYSRUN_WHY_NORMAL,
        "RtpmOff 1 with the engine READY -> normal run");
  In.EngState = RKG_HWQ_SYSRUN_ENGINE_OFF;
  Check(RkgHwqSysRunPlan(&In, &Plan) == RKG_HWQ_SYSRUN_NO && Plan.Why == RKG_HWQ_SYSRUN_WHY_OFF,
        "RtpmOff 1 with the engine OFF -> nothing runs");
  In.RtpmOff = 0u;
  Check(strcmp(RkgHwqSysRunWhyName(RKG_HWQ_SYSRUN_WHY_RTPM_OFF),
               "the GPU is powered off by the runtime power (run on the CPU, no wake)") == 0, "reason name: runtime power off");

  // 8. 入参为空：按已停止处理（不执行，不写 Out）；Out 为空仍返回动作
  Check(RkgHwqSysRunPlan(NULL, &Plan) == RKG_HWQ_SYSRUN_NO && Plan.Why == RKG_HWQ_SYSRUN_WHY_OFF,
        "no input -> nothing runs and the reason says the engine is stopped");
  In.TdrActive = 1u;
  Check(RkgHwqSysRunPlan(&In, NULL) == RKG_HWQ_SYSRUN_HW, "Out = NULL still returns the action");

  // 9. 名称：八种原因都有名，越界的回 "?"
  for (I = RKG_HWQ_SYSRUN_WHY_TDR; I <= RKG_HWQ_SYSRUN_WHY_RTPM_OFF; I++) {
    Check(strcmp(RkgHwqSysRunWhyName(I), "?") != 0, "reason %u has a name: %s", I, RkgHwqSysRunWhyName(I));
  }
  Check(strcmp(RkgHwqSysRunWhyName(RKG_HWQ_SYSRUN_WHY_RTPM_OFF + 1u), "?") == 0, "an unknown reason name is \"?\"");
}

// =====================================================================================================================
// H66 复位窗口里的作业归属与回收：同一个作业只回收一次。
//   板上现场（完整转储 MEMORY.DMP 的内存日志环，小转储 110726-48250-01.dmp）：组 4103 CSG 3 CS 1 的硬件队列
//   FFFFC20006632F30 在 9461.096825 收下进度栅栏 2044 的提交（"1 staged"），没有对应的 push 行；9463.470649 复位
//   第一阶段按组收尾，这一行写 in-flight 0，说明它只挂在 RKG_HWQ.Subs 上、不在组的待发链 / 在飞链，第一阶段没有
//   碰它；9463.508930 复位后的第一次排空从待发表摘下它，组已 DEAD（can accept 0），当场作废。小转储的 RkgJobRetire
//   在 RemoveEntryList 上记 0x139/3：排空的 RemoveHeadList 已经摘过一次，回收又摘第二次；转储里这个作业
//   的 Link 的 Flink 与 Blink 都是本地批的地址（调度线程栈 ffffe80aa4c3e3f8）。
//   下面把同一时刻的四种作业走一遍：离槽组的待完成作业（组 4097）、在途作业（组 4103 的另一笔）、无组队列的
//   待发作业（系统上下文队列的进度栅栏 4294968852）、还留在待发表上的作业（上面这条 2044）。两个阶段走完再排空，
//   断言每个作业恰好回收一次；按对照写法时排空那条作业摘两次链（回收两次）。另测"复位后第一次排空"的判定：
//   用每轮复位唯一的 Tdr.T0（GpuNowUs）作代号，重启成功后 Stage 恒为 8，因此后续复位也要写首行。
// =====================================================================================================================

typedef struct _RKG_TEST_JOB {
  uint32_t Owner;      // RKG_HWQ_JOB_*
  uint64_t Fence;      // 进度栅栏值（开发板实测；系统队列的值超过 32 位）
  uint32_t Reclaims;   // 回收次数
  uint32_t Unlinks;    // 从链表摘下的次数
} RKG_TEST_JOB;

// 按归属回收一次。OldShape = 1 是对照写法：不论归属都 RemoveEntryList 再回收（本地批上就是第二次摘链）。
static uint32_t
TestJobReclaim (RKG_TEST_JOB *Job, uint32_t OldShape)
{
  RKG_HWQ_RECLAIM_PLAN Plan;
  uint32_t Action;

  if (OldShape != 0u) {
    Job->Unlinks++;
    Job->Reclaims++;
    Job->Owner = RKG_HWQ_JOB_NONE;
    return RKG_HWQ_RECLAIM_FREE;
  }
  Action = RkgHwqReclaimPlan(Job->Owner, &Plan);
  if (Action == RKG_HWQ_RECLAIM_ALREADY || Action == RKG_HWQ_RECLAIM_HELD) {
    return Action;                                    // 拒绝：不摘链、不回收
  }
  if (Action == RKG_HWQ_RECLAIM_UNLINK) {
    Job->Unlinks++;                                  // 还在组的队列链表上：摘这一次
  }
  Job->Reclaims++;
  Job->Owner = Plan.NextOwner;
  return Action;
}

// 排空 / 执行路径把作业从待发表摘到本地批（SubLock 下 RemoveHeadList 一次）。
static void
TestJobTake (RKG_TEST_JOB *Job)
{
  Job->Unlinks++;
  Job->Owner = RKG_HWQ_JOB_BATCH;
}

void
TestHwqJobOwner (void)
{
  RKG_TEST_JOB           OffSlot;       // 离槽组 4097 的待完成作业（第一阶段带错完成）
  RKG_TEST_JOB           InFlight;      // 组 4103 的在途作业（第一阶段带错完成）
  RKG_TEST_JOB           SystemStaged;  // 无组队列的待发作业（窗口里在 CPU 上执行）
  RKG_TEST_JOB           HwqStaged;     // 组 4103 CS 1 的待发表作业（复位后的排空）
  RKG_TEST_JOB           OldStaged;     // 同一现场，对照写法
  RKG_HWQ_RECLAIM_PLAN   Plan;
  RKG_TEST_JOB          *Jobs[4];
  uint64_t               NextT0;
  uint32_t               I;

  Section("KMD-HWS-SUSP reset-window job ownership");

  // 0. 判定本身：队列链表上摘一次；本地批里直接回收；待发表与已回收都拒绝。
  Check(RkgHwqReclaimPlan(RKG_HWQ_JOB_QUEUE, &Plan) == RKG_HWQ_RECLAIM_UNLINK && Plan.NextOwner == RKG_HWQ_JOB_NONE,
        "a job on a group queue list is unlinked once and then reclaimed");
  Check(RkgHwqReclaimPlan(RKG_HWQ_JOB_BATCH, &Plan) == RKG_HWQ_RECLAIM_FREE && Plan.NextOwner == RKG_HWQ_JOB_NONE,
        "a job already taken into the drain's local batch is reclaimed without touching the lists again");
  Check(RkgHwqReclaimPlan(RKG_HWQ_JOB_HWQ, &Plan) == RKG_HWQ_RECLAIM_HELD,
        "a job still on the hardware queue staged list is refused: the drain takes it off under SubLock first");
  Check(RkgHwqReclaimPlan(RKG_HWQ_JOB_NONE, &Plan) == RKG_HWQ_RECLAIM_ALREADY,
        "a reclaimed job is refused a second reclaim");
  Check(RkgHwqReclaimPlan(0xFFFFFFFFu, &Plan) == RKG_HWQ_RECLAIM_ALREADY,
        "an unknown owner is refused rather than unlinked");

  memset(&OffSlot, 0, sizeof(OffSlot));
  memset(&InFlight, 0, sizeof(InFlight));
  memset(&SystemStaged, 0, sizeof(SystemStaged));
  memset(&HwqStaged, 0, sizeof(HwqStaged));
  memset(&OldStaged, 0, sizeof(OldStaged));
  OffSlot.Owner = RKG_HWQ_JOB_QUEUE;  OffSlot.Fence = 0u;           // 离槽组没有在飞的进度值
  InFlight.Owner = RKG_HWQ_JOB_QUEUE; InFlight.Fence = 2043u;       // 组 4103 前一笔（板上已推入）
  SystemStaged.Owner = RKG_HWQ_JOB_HWQ; SystemStaged.Fence = 4294968852u;
  HwqStaged.Owner = RKG_HWQ_JOB_HWQ;  HwqStaged.Fence = 2044u;

  // 1. 复位第一阶段（RkgSchedPreReset → RkgGroupTermPostLocked → RkgQueueFailJobsLocked）：只回收已经在组的
  //    待发链 / 在飞链上的作业，各摘一次。
  Check(TestJobReclaim(&OffSlot, 0u) == RKG_HWQ_RECLAIM_UNLINK && OffSlot.Reclaims == 1u && OffSlot.Unlinks == 1u,
        "[board] off-slot group 4097: the pending job is completed with the reset's error once");
  Check(TestJobReclaim(&InFlight, 0u) == RKG_HWQ_RECLAIM_UNLINK && InFlight.Reclaims == 1u && InFlight.Unlinks == 1u,
        "[board] group 4103: the in-flight job (progress value 2043) is completed with the reset's error once");

  // 1b. 第二阶段再来一次同一格：已经回收的作业不摘链、不再回收（规则是"只回收一次"）。
  Check(TestJobReclaim(&OffSlot, 0u) == RKG_HWQ_RECLAIM_ALREADY && OffSlot.Reclaims == 1u && OffSlot.Unlinks == 1u,
        "the off-slot job is not reclaimed a second time after the reset");
  Check(TestJobReclaim(&InFlight, 0u) == RKG_HWQ_RECLAIM_ALREADY && InFlight.Reclaims == 1u && InFlight.Unlinks == 1u,
        "the in-flight job is not reclaimed a second time after the reset");

  // 2. 复位窗口里的无组队列待发作业（系统上下文队列，进度栅栏 4294968852）：调度线程在 CPU 上执行，先摘到
  //    本地批，执行完释放。只摘一次、只回收一次。
  TestJobTake(&SystemStaged);
  Check(SystemStaged.Unlinks == 1u && SystemStaged.Owner == RKG_HWQ_JOB_BATCH,
        "[board] the no-group staged submission (progress value 4294968852) is taken off RKG_HWQ.Subs once");
  Check(TestJobReclaim(&SystemStaged, 0u) == RKG_HWQ_RECLAIM_FREE && SystemStaged.Reclaims == 1u &&
        SystemStaged.Unlinks == 1u,
        "[board] the no-group staged submission is reclaimed once, without a second list removal");

  // 3. 复位第一阶段没有碰待发表上的作业（组 4103 那一行写 in-flight 0）；复位后的排空先把它摘到本地批，
  //    再按组已 DEAD 带错回收。
  Check(TestJobReclaim(&HwqStaged, 0u) == RKG_HWQ_RECLAIM_HELD && HwqStaged.Reclaims == 0u && HwqStaged.Unlinks == 0u,
        "[board] the staged job (progress value 2044) is refused while it is still on the hardware queue staged list");
  TestJobTake(&HwqStaged);
  Check(TestJobReclaim(&HwqStaged, 0u) == RKG_HWQ_RECLAIM_FREE && HwqStaged.Reclaims == 1u && HwqStaged.Unlinks == 1u,
        "[board] the staged job is reclaimed once after the reset drain takes it off the staged list");
  Check(TestJobReclaim(&HwqStaged, 0u) == RKG_HWQ_RECLAIM_ALREADY && HwqStaged.Reclaims == 1u && HwqStaged.Unlinks == 1u,
        "[board] the staged job is not reclaimed again by a later drain");

  // 4. 对照写法：排空的 RemoveHeadList 已经摘过一次，回收又 RemoveEntryList 一次——同一个作业摘两次链，
  //    开发板上就是这一步记 0x139 参数 3（链表项重复摘除）。这一格与前面的判定断言一起钉住回归。
  OldStaged.Owner = RKG_HWQ_JOB_HWQ; OldStaged.Fence = 2044u;   // 与第 3 格同一条作业的同一现场
  TestJobTake(&OldStaged);
  (void)TestJobReclaim(&OldStaged, 1u);
  Check(OldStaged.Unlinks == 2u && OldStaged.Reclaims == 1u,
        "[old shape] removing the list entry again in RkgJobRetire takes the staged job off the lists twice (0x139 parameter 3)");

  // 5. 整轮的账：四个作业各自恰好回收一次（对照写法的那个另算）。
  Jobs[0] = &OffSlot; Jobs[1] = &InFlight; Jobs[2] = &SystemStaged; Jobs[3] = &HwqStaged;
  for (I = 0u; I < 4u; I++) {
    Check(Jobs[I]->Reclaims == 1u && Jobs[I]->Unlinks == 1u,
          "[board] job %u (progress value %llu): %u reclaim(s), %u list removal(s) - exactly once",
          I, Jobs[I]->Fence, Jobs[I]->Reclaims, Jobs[I]->Unlinks);
  }
  Check(OldStaged.Unlinks != HwqStaged.Unlinks,
        "the previous rule differs from the current one on the same staged job (%u vs %u list removals), so reverting the fix fails here",
        OldStaged.Unlinks, HwqStaged.Unlinks);
  Check(RkgHwqReclaimPlan(RKG_HWQ_JOB_BATCH, &Plan) == RKG_HWQ_RECLAIM_FREE && HwqStaged.Unlinks == 1u,
        "cause chain: the drain's take (RkgJobTakeHead to BATCH) is the only removal; because the reclaim of BATCH does not "
        "unlink, production RkgJobRetire called after RkgHwqDrainSubmitLocked removes the list entry once, not twice");

  // 6. 复位后第一次排空的判定：用每轮复位唯一的 Tdr.T0 作代号，重启成功后 Stage 恒为 8，两轮复位各写一次。
  //    板上两轮复位的 T0（GpuNowUs）取两个不同的设想值；窗口还开着与重启阶段没走完时不写，关闭硬件调度也不写。
  Check(RkgHwqDrainFirstPlan(1u, 0u, 8u, 1000u, 0u, &NextT0) == RKG_HWQ_DRAIN_FIRST_LOG && NextT0 == 1000u,
        "the first drain after a reset logs once (reset T0 1000)");
  Check(RkgHwqDrainFirstPlan(1u, 0u, 8u, 1000u, 1000u, &NextT0) == RKG_HWQ_DRAIN_FIRST_IDLE && NextT0 == 1000u,
        "a later drain of the same reset does not log again (Stage stays 8 after the restart)");
  Check(RkgHwqDrainFirstPlan(1u, 0u, 8u, 2000u, 1000u, &NextT0) == RKG_HWQ_DRAIN_FIRST_LOG && NextT0 == 2000u,
        "a second reset (T0 2000, Stage still 8) logs again: Stage alone cannot be the reset identity");
  Check(RkgHwqDrainFirstPlan(1u, 1u, 2u, 2000u, 1000u, &NextT0) == RKG_HWQ_DRAIN_FIRST_IDLE && NextT0 == 1000u,
        "the reset window is still open: no first-drain line yet");
  Check(RkgHwqDrainFirstPlan(1u, 0u, 4u, 2000u, 1000u, &NextT0) == RKG_HWQ_DRAIN_FIRST_IDLE && NextT0 == 1000u,
        "the restart stage has not run: no first-drain line yet");
  Check(RkgHwqDrainFirstPlan(0u, 0u, 8u, 2000u, 1000u, &NextT0) == RKG_HWQ_DRAIN_FIRST_IDLE && NextT0 == 1000u,
        "hardware scheduling is off: no hardware queues, so no first-drain line");
  Check(RkgHwqDrainFirstPlan(1u, 0u, 8u, 0u, 0u, &NextT0) == RKG_HWQ_DRAIN_FIRST_IDLE && NextT0 == 0u,
        "no reset T0 recorded: nothing to identify this reset by");
}

// =====================================================================================================================
// H68 槽调度：调度线程不做文件 I/O（RkgSchedPersistPlan），未绑槽作业有看护（RkgBindWatchPlan）。
//   开发板实测（关硬件调度，OpenCL Math 组，内核日志 63-t26math-klog.txt）：
//   - 1112.783343 组 4182 被换出槽（CSG 4 给了组 4183）；1112.874707 最后一笔 85831 完成，GPU 空闲。
//   - 1112.875557 之后调度线程没有再写任何一行；1112.960533 提交 85832 进组 4182（"not bound yet"）并叫醒调度线程，
//     没有绑槽。12 秒一次的看门狗 ping 应在 1114.53 前后，实际 1116.197120 才跑；1114.984356 的抢占请求 1116.197027
//     才处理（"held 0 partial / 1 not started"）；1116.785 系统复位引擎，组 4182 被终止。
//   - 1116.197 那一轮的次序是抢占收尾 → 看门狗 → 计数行，说明线程停在上一轮的末尾，即轮末的写穿日志落盘
//     （GpuLogPersistIfOpen：持文件互斥量写文件并刷盘）。
//   下面把同一时间线走一遍：轮末落盘在 1112.9 秒到期，写穿文件的写入加刷盘耗时取现场的约 3.3 秒。负向性断言在第 2 格：
//   调度线程同步落盘时，这笔提交要到 1116.2 秒才有人看，超过系统 2 秒的超时。
// =====================================================================================================================

void
TestSchedNoFileIo (void)
{
  const uint64_t      S = 10000000ull;              // 1 秒（100 ns）
  const uint64_t      RoundEnd = 11129000000ull;    // 1112.9 s：轮末落盘到期
  const uint64_t      Submit = 11129605330ull;      // 1112.960533 s：提交 85832 进组 4182
  const uint64_t      FileStall = 33000000ull;      // 写穿文件的写入加刷盘：约 3.3 s
  const uint64_t      OsTimeout = 2ull * S;         // 系统判超时：2 s
  RKG_SCHED_PERSIST_IN In;
  RKG_BIND_WATCH_IN   W;
  RKG_BIND_WATCH_PLAN P;
  uint32_t            Plan;
  uint64_t            FreeAt;
  uint64_t            SeenAt;

  Section("KMD-SCH-SLOT slot scheduler: no file I/O on the scheduler thread, unbound-job watch");

  memset(&In, 0, sizeof(In));
  memset(&W, 0, sizeof(W));

  // 1. [board] 轮末落盘到期（距上一次已满 1 s，环里有新内容），落盘线程在跑：只叫醒它，调度线程立刻回到等待，
  //    1112.960533 的提交叫醒它时当轮就绑槽。
  In.Now = RoundEnd; In.Last = RoundEnd - S; In.PeriodTicks = S; In.NewData = 1u; In.ThreadRunning = 1u;
  Plan = RkgSchedPersistPlan(&In);
  FreeAt = (Plan == RKG_SCHED_PERSIST_SYNC) ? RoundEnd + FileStall : RoundEnd;
  SeenAt = (Submit > FreeAt) ? Submit : FreeAt;
  Check(Plan == RKG_SCHED_PERSIST_KICK && SeenAt == Submit && SeenAt - Submit < OsTimeout,
        "[board] the due persist only wakes the persist thread: the submit at 1112.960533 is seen at once (delay %llu ms)",
        (SeenAt - Submit) / 10000u);

  // 2. 负向性断言：调度线程同步落盘（等同于落盘线程不在时的 SYNC）时，线程停到 1116.2 秒，这笔提交等了 3.2 秒，
  //    系统 1114.98 秒发抢占、1116.79 秒复位引擎。
  In.ThreadRunning = 0u;
  Plan = RkgSchedPersistPlan(&In);
  FreeAt = (Plan == RKG_SCHED_PERSIST_SYNC) ? RoundEnd + FileStall : RoundEnd;
  SeenAt = (Submit > FreeAt) ? Submit : FreeAt;
  Check(Plan == RKG_SCHED_PERSIST_SYNC && SeenAt - Submit >= OsTimeout,
        "[old shape] a synchronous persist on the scheduler thread leaves the submit unseen for %llu ms, past the OS "
        "timeout of 2000 ms", (SeenAt - Submit) / 10000u);

  // 3. 其余落盘规则：没有新内容也没有挡下的 → NONE；不到 1 s 且没有 'W' / 'E' → DEFER；有 'W' / 'E' → 立刻叫醒。
  In.ThreadRunning = 1u; In.NewData = 0u; In.Deferred = 0u;
  Check(RkgSchedPersistPlan(&In) == RKG_SCHED_PERSIST_NONE, "nothing new and nothing deferred: no persist");
  In.NewData = 1u; In.Last = RoundEnd - S / 2u;
  Check(RkgSchedPersistPlan(&In) == RKG_SCHED_PERSIST_DEFER, "new lines within the 1 s period: deferred to the due time");
  In.Warn = 1u;
  Check(RkgSchedPersistPlan(&In) == RKG_SCHED_PERSIST_KICK, "a 'W' or 'E' line: the persist thread is woken at once");
  In.Warn = 0u; In.NewData = 0u; In.Deferred = 1u; In.Last = RoundEnd - S;
  Check(RkgSchedPersistPlan(&In) == RKG_SCHED_PERSIST_KICK, "deferred lines reach their due time: the persist thread is woken");
  Check(RkgSchedPersistPlan(NULL) == RKG_SCHED_PERSIST_NONE, "no input: NONE");

  // 4. [board] 未绑槽看护：组 4182 从 1112.960533 等绑槽，调度线程停着。到 500 ms 时 DPC 写一行并叫醒调度线程，
  //    之后每 500 ms 再叫醒一次，同一次等待不重复写行。
  W.Since = Submit; W.Logged = 0u; W.LimitTicks = (uint64_t)RKG_BIND_WATCH_MS * 10000u; W.EngineReady = 1u;
  W.Now = Submit + W.LimitTicks / 2u;
  Check(RkgBindWatchPlan(&W, &P) == 0u && P.Log == 0u && P.Rearm == 1u && P.RearmTicks == W.LimitTicks / 2u,
        "250 ms into the wait: no line, no wake, the timer is re-armed for the remaining 250 ms");
  W.Now = Submit + W.LimitTicks;
  Check(RkgBindWatchPlan(&W, &P) == 1u && P.Log == 1u && P.Wake == 1u && P.Rearm == 1u &&
        P.WaitedTicks == W.LimitTicks && P.RearmTicks == W.LimitTicks,
        "[board] at 500 ms (1113.460533) the watch logs one line and wakes the scheduler, re-armed every 500 ms");
  W.Logged = W.Since; W.Now = Submit + 2u * W.LimitTicks;
  Check(RkgBindWatchPlan(&W, &P) == 1u && P.Log == 0u && P.Wake == 1u && P.Rearm == 1u,
        "the same wait at 1000 ms: woken again, no second line");

  // 5. 绑上了（调度线程发布 0）：不写、不叫醒、不再布置。引擎不在可绑槽的状态：同样什么都不做，恢复后由调度线程
  //    重新发布。新的一次等待（起点不同）超限时再写一行。
  W.Since = 0u;
  Check(RkgBindWatchPlan(&W, &P) == 0u && P.Log == 0u && P.Rearm == 0u, "no group waiting: the watch stops");
  W.Since = Submit; W.EngineReady = 0u;
  Check(RkgBindWatchPlan(&W, &P) == 0u && P.Log == 0u && P.Rearm == 0u,
        "engine not ready for binding (suspended, faulted or in the reset window): no line, no wake, no re-arm");
  W.EngineReady = 1u; W.Since = Submit + 5u * S; W.Now = W.Since + W.LimitTicks;
  Check(RkgBindWatchPlan(&W, &P) == 1u && P.Log == 1u, "a new wait with a different start logs its own line");
  W.Now = W.Since - 1u;
  Check(RkgBindWatchPlan(&W, &P) == 0u && P.WaitedTicks == 0u && P.RearmTicks == W.LimitTicks,
        "a clock reading before the start counts as no wait yet");
  Check(RkgBindWatchPlan(NULL, &P) == 0u && P.Rearm == 0u && P.Log == 0u, "no input: nothing, with a cleared plan");
}

// =====================================================================================================================
// KMD-RCV-PF fence report order（wddmif.h）：页错误上报与完成上报共用一个"最后上报值"。
//   系统对节点 0 的每次通知都过 VidSchiVerifyDriverReportedFenceId：报出的号比它记下的节点最后完成值小、或比它允许
//   上报的最大值大，就记 0x119（VIDEO_SCHEDULER_INTERNAL_ERROR）子类型 1 并蓝屏。系统处理 DMA_PAGE_FAULTED 时先按
//   FaultedFenceId 走一遍完成（把这个值抬上去），所以页错误上报的号也必须计入"最后上报值"。
//   输入取开发板实测：最后报出的完成是 fence 1874707（`retire: DMA_COMPLETED fence 1874707`）；
//   随后一轮 MMU 中断里两台 VM 各有一组在飞，后提交的组（fence 1874775，组 4893，`pagefault:` 行）先页错误被杀，
//   先提交的组（fence 1874774，组 4898）还在执行。转储里驱动交出的载荷是 InterruptType 9、FaultedFenceId 1874774
//   （0x1c9b56，va 0x3f16ce000、写故障、层 1），系统拿它跟 1874775 比，判非法。
// =====================================================================================================================

void
TestFenceReportOrder (void)
{
  uint32_t Last;
  uint32_t Report;
  uint32_t Sent[3];
  uint32_t N;
  uint32_t I;
  int      Good;

  Section("KMD-RCV-PF fence report order");

  // 1. 板上这一轮：最后上报值 1874707；后提交的组 1874775 先页错误被杀，先提交的组 1874774 随后完成，
  //    再下一个作业完成 1874776。把驱动会报的每一条都收进序列，再按系统的规则核一遍。
  Last = 1874707u;
  Report = 0u;
  N = 0u;
  (void)RkgFenceReportFaulted(1874775u, Last, &Report, &Last);
  Sent[N++] = Report;
  if (RkgFenceReportCompleted(1874774u, Last, &Report) == RKG_FENCE_REPORT_SEND) {
    Last = Report;
    Sent[N++] = Report;
  }
  if (RkgFenceReportCompleted(1874776u, Last, &Report) == RKG_FENCE_REPORT_SEND) {
    Last = Report;
    Sent[N++] = Report;
  }
  Good = 1;
  for (I = 1u; I < N; I++) {
    if (Sent[I - 1u] > Sent[I]) {
      Good = 0;
    }
  }
  Check(Good != 0 && N == 2u && Sent[0] == 1874775u && Sent[1] == 1874776u,
        "[board] the fences handed to the system never step back: the earlier group's fence 1874774 is dropped, "
        "the sequence is 1874775 then 1874776");

  // 2. 反过来交错：页错误属于先提交的组（1874774），后提交的组（1874775）随后完成，两条都照报
  Last = 1874707u;
  Report = 0u;
  N = 0u;
  Check(RkgFenceReportFaulted(1874774u, Last, &Report, &Last) == RKG_FENCE_REPORT_AS_IS && Report == 1874774u,
        "the page fault of the earlier group goes out as is");
  Sent[N++] = Report;
  if (RkgFenceReportCompleted(1874775u, Last, &Report) == RKG_FENCE_REPORT_SEND) {
    Last = Report;
    Sent[N++] = Report;
  }
  Check(N == 2u && Sent[0] == 1874774u && Sent[1] == 1874775u,
        "the later group completing afterwards is still reported: the sequence stays non-decreasing");

  // 3. 只有一组在飞时的页错误（单组路径）：肇事 fence 照报，最后上报值跟着抬上去
  Last = 1874707u;
  Report = 0u;
  Check(RkgFenceReportFaulted(1874775u, Last, &Report, &Last) == RKG_FENCE_REPORT_AS_IS && Report == 1874775u &&
        Last == 1874775u,
        "one group in flight: the faulted fence goes out unchanged and becomes the last reported value");
  // 3b. 被杀组自己的 fence 带错退役：与最后上报值相等，不重报（系统把页错误的 fence 已经当完成了）
  Check(RkgFenceReportCompleted(1874775u, Last, &Report) == RKG_FENCE_REPORT_SKIP,
        "the killed group's own fence retired with an error is not reported again (equal to the last reported value)");

  // 4. 页错误时没有更早的在飞作业：肇事 fence 就是最后提交的那一项，比最后上报值大 → 照报
  Check(RkgFenceReportFaulted(1874776u, Last, &Report, &Last) == RKG_FENCE_REPORT_AS_IS && Report == 1874776u &&
        Last == 1874776u,
        "no earlier job in flight: the faulted fence is the newest submission and goes out as is");
  // 4b. 一个在飞作业都没有：载荷填最后上报值本身（FENCE_INVALID 路径），不抬也不降
  Report = 0u;
  Check(RkgFenceReportFaulted(Last, Last, &Report, &Last) == RKG_FENCE_REPORT_AS_IS && Report == 1874776u,
        "no job at all: the payload carries the last reported value itself and is reported as is");

  // 5. 同一轮里的第二个页错误（转储里那一次）：肇事 fence 1874774 比最后上报值 1874775 小 → 改报 1874775
  Last = 1874775u;
  Report = 0u;
  Check(RkgFenceReportFaulted(1874774u, Last, &Report, &Last) == RKG_FENCE_REPORT_RAISED && Report == 1874775u &&
        Last == 1874775u,
        "[board] a second page fault carrying the smaller fence 1874774 is reported as 1874775 instead");

  // 6. 还没报过任何 fence（最后上报值 0）：两种上报都照原样报
  Report = 0u;
  Check(RkgFenceReportCompleted(7u, 0u, &Report) == RKG_FENCE_REPORT_SEND && Report == 7u,
        "nothing reported yet: a completion goes out as is");
  Report = 0u;
  Check(RkgFenceReportFaulted(9u, 0u, &Report, &Last) == RKG_FENCE_REPORT_AS_IS && Report == 9u && Last == 9u,
        "nothing reported yet: a page fault goes out as is");

  // 7. 环绕：fence 号自然回绕，比较按 32 位差值做（1 在 0xFFFFFFFE 之后）
  Report = 0u;
  Check(RkgFenceReportCompleted(2u, 0xFFFFFFFEu, &Report) == RKG_FENCE_REPORT_SEND && Report == 2u,
        "around the wrap: fence 2 after 0xFFFFFFFE is reported");
  Report = 0u;
  Check(RkgFenceReportFaulted(1u, 0xFFFFFFFEu, &Report, &Last) == RKG_FENCE_REPORT_AS_IS && Report == 1u,
        "around the wrap: faulted fence 1 after 0xFFFFFFFE goes out as is");
  Report = 0u;
  Check(RkgFenceReportFaulted(0xFFFFFFFEu, 1u, &Report, &Last) == RKG_FENCE_REPORT_RAISED && Report == 1u,
        "around the wrap: faulted fence 0xFFFFFFFE below 1 is reported as 1");

  // 8. 出参可以不给：判定本身不变
  Check(RkgFenceReportCompleted(9u, 8u, NULL) == RKG_FENCE_REPORT_SEND,
        "no out parameter: a completion is still reported");
  Check(RkgFenceReportFaulted(7u, 8u, NULL, NULL) == RKG_FENCE_REPORT_RAISED,
        "no out parameter: a page fault below the last reported value is still raised");

  // 9. 每节点一份最后上报值（report.c 的每节点上报器）：节点 0 用开发板实测的那一轮，节点 1、2 各走各的序列。
  //    节点 0 已报到 1874775 之后，节点 1 报 3、节点 2 报 1 仍然照报；同一节点里的倒退照样拦下。
  {
    uint32_t L[3] = { 1874707u, 0u, 0u };
    uint32_t R = 0u;
    int      Ok = 1;

    (void)RkgFenceReportFaulted(1874775u, L[0], &R, &L[0]);
    Ok &= (R == 1874775u && L[0] == 1874775u);
    Ok &= (RkgFenceReportCompleted(1874774u, L[0], &R) == RKG_FENCE_REPORT_SKIP);
    Ok &= (RkgFenceReportCompleted(3u, L[1], &L[1]) == RKG_FENCE_REPORT_SEND && L[1] == 3u);
    Ok &= (RkgFenceReportCompleted(1u, L[2], &L[2]) == RKG_FENCE_REPORT_SEND && L[2] == 1u);
    Ok &= (RkgFenceReportCompleted(4u, L[1], &L[1]) == RKG_FENCE_REPORT_SEND && L[1] == 4u);
    Ok &= (RkgFenceReportCompleted(2u, L[2], &L[2]) == RKG_FENCE_REPORT_SEND && L[2] == 2u);
    Ok &= (RkgFenceReportCompleted(3u, L[1], &R) == RKG_FENCE_REPORT_SKIP && L[1] == 4u);
    Ok &= (RkgFenceReportCompleted(1874776u, L[0], &L[0]) == RKG_FENCE_REPORT_SEND && L[0] == 1874776u);
    Check(Ok != 0, "[board] per-node last reported values: node 0 at 1874775 (1874774 dropped) does not block node 1 "
          "reporting 3, 4 or node 2 reporting 1, 2; a step back inside node 1 (3 after 4) is still dropped");

    // 节点 0 报过 500 之后，节点 1 的 3 仍报出（混用一个最后上报值时它会被判为倒退）
    L[0] = 500u;
    L[1] = 2u;
    Check(RkgFenceReportCompleted(3u, L[1], &R) == RKG_FENCE_REPORT_SEND && R == 3u &&
          RkgFenceReportCompleted(3u, L[0], NULL) == RKG_FENCE_REPORT_SKIP,
          "node 0 at 500, node 1 at 2: node 1 reports 3 against its own value (against node 0's 500 it would be dropped)");

    // 视频节点的两条上报路径并发：上报锁让"读、判、报、写回"成为一步。DPC 的 5 晚于清队列的 6、7 进锁时，判到的
    //   最后上报值已是 7，5 不报——此时 5 已出队并结束，系统按 7 抬完成值后 5 也算完成
    L[1] = 4u;
    Ok = 1;
    Ok &= (RkgFenceReportCompleted(6u, L[1], &L[1]) == RKG_FENCE_REPORT_SEND);
    Ok &= (RkgFenceReportCompleted(7u, L[1], &L[1]) == RKG_FENCE_REPORT_SEND);
    Ok &= (RkgFenceReportCompleted(5u, L[1], &R) == RKG_FENCE_REPORT_SKIP && L[1] == 7u);
    Check(Ok != 0, "serialized video reports: 6 and 7 from the purge, then 5 from the DPC is dropped (7 already covers it)");
  }

  // 10. 抢占请求按节点序分派（RkgPreemptRoute）：节点数 3（3D、vdec0、AV1）时 0 → 3D、1 与 2 → 视频、3 拒绝；
  //     节点数 2（AV1 没上电）时节点 2 拒绝；节点数 1 或还没算过（0）时只有节点 0
  Check(RkgPreemptRoute(0u, 3u) == RKG_PREEMPT_ROUTE_3D && RkgPreemptRoute(1u, 3u) == RKG_PREEMPT_ROUTE_VIDEO &&
        RkgPreemptRoute(2u, 3u) == RKG_PREEMPT_ROUTE_VIDEO && RkgPreemptRoute(3u, 3u) == RKG_PREEMPT_ROUTE_INVALID,
        "three nodes: node 0 -> 3D scheduler, nodes 1 and 2 -> video engine, node 3 refused");
  Check(RkgPreemptRoute(0u, 2u) == RKG_PREEMPT_ROUTE_3D && RkgPreemptRoute(1u, 2u) == RKG_PREEMPT_ROUTE_VIDEO &&
        RkgPreemptRoute(2u, 2u) == RKG_PREEMPT_ROUTE_INVALID,
        "two nodes (AV1 not powered): node 2 is refused, not handed to the 3D scheduler");
  Check(RkgPreemptRoute(0u, 1u) == RKG_PREEMPT_ROUTE_3D && RkgPreemptRoute(1u, 1u) == RKG_PREEMPT_ROUTE_INVALID &&
        RkgPreemptRoute(0u, 0u) == RKG_PREEMPT_ROUTE_3D && RkgPreemptRoute(1u, 0u) == RKG_PREEMPT_ROUTE_INVALID,
        "one node, or the node count not computed yet: only node 0 is accepted");
  // 编码核 0 在运行且前两个单元都在时报 4 个节点，节点 3 是编码节点，交给视频引擎
  Check(RkgPreemptRoute(3u, 4u) == RKG_PREEMPT_ROUTE_VIDEO && RkgPreemptRoute(4u, 4u) == RKG_PREEMPT_ROUTE_INVALID,
        "four nodes (vdec0, AV1 and the encoder): node 3 -> video engine, node 4 refused");
  Check(RkgPreemptRoute(5u, 6u) == RKG_PREEMPT_ROUTE_VIDEO &&
        RkgPreemptRoute(9u, 10u) == RKG_PREEMPT_ROUTE_VIDEO &&
        RkgPreemptRoute(10u, 11u) == RKG_PREEMPT_ROUTE_VIDEO &&
        RkgPreemptRoute(11u, 12u) == RKG_PREEMPT_ROUTE_VIDEO &&
        RkgPreemptRoute(12u, 13u) == RKG_PREEMPT_ROUTE_INVALID && RkgPreemptRoute(0xFFFFFFFFu, 3u) == RKG_PREEMPT_ROUTE_INVALID,
        "six nodes (vdec0, AV1, the encoder, VDPU121 and rkjpegd): node 5 -> video engine; node 9 (VEPU121-3), "
        "node 10 (RGA3) and node 11 (IEP2) too; a node above the video node limit (11) is refused even when the count "
        "would allow it");

  // 11. 页错误按退役表顺序上报（pwrsave_calc.c 的 RkgPsRetireReportPlan，驱动在 submit.c 的 RkgRetireAdvanceLocked 里
  //     逐步执行）：开发板实测这一轮里后提交的 1874775 先页错误（故障记在它的退役项上，组被杀、带错退役），先提交的
  //     1874774 仍在执行。退役表头是 1874774，没完成之前这一批弹不出来；它完成后两项一起弹出，步骤是先报 1874774 完成，
  //     再报 1874775 故障，最后的完成段（1874775）已被故障抬到，不再重报。逐步按系统的规则核：报出的号从不倒退，
  //     故障上报不走改报。
  {
    static const RKG_PS_RETIRE_IN Batch[] = { { 1874774u, 0u }, { 1874775u, 1u } };
    RKG_PS_REPORT_PLAN Plan;
    uint32_t           Kinds[4];
    uint32_t           Ok = 1u;
    uint32_t           Raised = 0u;

    Last = 1874707u;
    N = 0u;
    Check(RkgPsRetireReportPlan(Batch, 2u, &Plan) == 3u && Plan.Faults == 1u,
          "[board] retire batch 1874774 (done) + 1874775 (page fault) -> 3 steps, 1 fault");
    for (I = 0u; I < Plan.Steps && N < 3u; I++) {
      if (Plan.Step[I].Kind == RKG_PS_REPORT_FAULT) {
        Raised |= (RkgFenceReportFaulted(Plan.Step[I].FenceId, Last, &Report, &Last) == RKG_FENCE_REPORT_RAISED) ? 1u : 0u;
        Kinds[N] = RKG_PS_REPORT_FAULT;
        Sent[N++] = Report;
      } else if (RkgFenceReportCompleted(Plan.Step[I].FenceId, Last, &Report) == RKG_FENCE_REPORT_SEND) {
        Last = Report;
        Kinds[N] = RKG_PS_REPORT_DONE;
        Sent[N++] = Report;
      }
    }
    for (I = 1u; I < N; I++) {
      Ok &= (Sent[I - 1u] <= Sent[I]) ? 1u : 0u;
    }
    Check(N == 2u && Kinds[0] == RKG_PS_REPORT_DONE && Sent[0] == 1874774u && Kinds[1] == RKG_PS_REPORT_FAULT &&
          Sent[1] == 1874775u && Ok == 1u && Raised == 0u && Last == 1874775u,
          "[board] reported in retire order: DMA_COMPLETED 1874774, then DMA_PAGE_FAULTED 1874775, never raised, never back");
    Check(Plan.Step[2].Kind == RKG_PS_REPORT_DONE && Plan.Step[2].FenceId == 1874775u &&
          RkgFenceReportCompleted(1874775u, Last, &Report) == RKG_FENCE_REPORT_SKIP,
          "[board] the closing completion 1874775 is already covered by the fault and is not sent again");
  }

  // 12. 故障项后面还跟着完成段：1874774 故障，1874775、1874776 正常完成 -> 先故障、后报这一批最后一个 fence
  {
    static const RKG_PS_RETIRE_IN Batch[] = { { 1874774u, 1u }, { 1874775u, 0u }, { 1874776u, 0u } };
    RKG_PS_REPORT_PLAN Plan;

    Check(RkgPsRetireReportPlan(Batch, 3u, &Plan) == 2u && Plan.Step[0].Kind == RKG_PS_REPORT_FAULT &&
          Plan.Step[0].FenceId == 1874774u && Plan.Step[1].Kind == RKG_PS_REPORT_DONE && Plan.Step[1].FenceId == 1874776u,
          "fault at the head of the batch: DMA_PAGE_FAULTED 1874774 first, then the completion segment up to 1874776");
  }

  // 13. 两个故障夹着完成：n f n f n（一批 5 项）-> DONE、FAULT、DONE、FAULT、DONE，步骤不越过 Step 的长度
  {
    static const RKG_PS_RETIRE_IN Batch[] = { { 10u, 0u }, { 11u, 1u }, { 12u, 0u }, { 13u, 1u }, { 14u, 0u } };
    static const RKG_PS_RETIRE_IN Alt[RKG_PS_REPORT_MAX] = {
      { 20u, 0u }, { 21u, 1u }, { 22u, 0u }, { 23u, 1u }, { 24u, 0u }, { 25u, 1u }, { 26u, 0u }, { 27u, 1u } };
    RKG_PS_REPORT_PLAN Plan;

    Check(RkgPsRetireReportPlan(Batch, 5u, &Plan) == 5u && Plan.Step[0].FenceId == 10u && Plan.Step[1].FenceId == 11u &&
          Plan.Step[2].FenceId == 12u && Plan.Step[3].FenceId == 13u && Plan.Step[4].FenceId == 14u &&
          Plan.Step[1].Kind == RKG_PS_REPORT_FAULT && Plan.Step[3].Kind == RKG_PS_REPORT_FAULT &&
          Plan.Step[4].Kind == RKG_PS_REPORT_DONE,
          "n f n f n: each fault is reported in place, completions never run ahead of a fault");
    Check(RkgPsRetireReportPlan(Alt, RKG_PS_REPORT_MAX, &Plan) == RKG_PS_REPORT_MAX + 1u && Plan.Faults == 4u &&
          Plan.Step[RKG_PS_REPORT_MAX].Kind == RKG_PS_REPORT_DONE && Plan.Step[RKG_PS_REPORT_MAX].FenceId == 27u,
          "a full batch alternating done/fault uses all RKG_PS_REPORT_MAX + 1 steps and ends with the last fence");
  }
}

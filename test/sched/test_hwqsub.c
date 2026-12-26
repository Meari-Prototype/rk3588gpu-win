// test_hwqsub.c：hosttest_sched 的用例之一，覆盖硬件队列提交——提交核对、分组队列栅栏、卡住队列判定、跨组按
//   提交号写环、栅栏登记、GDI 记录登记、注入上报与硬件引擎自复位、复位窗口里暂存的系统提交、复位收尾的提交日志、
//   栅栏内存状态，以及同步对象槽复用、流地址范围、调度线程停顿。
// 各节的总说明见 test/hosttest_sched.c 开头。本文件单独编译，同 test/hosttest_sched.c、其余 test/sched/test_*.c 与
//   driver 下的 5 份源文件链接成 hosttest_sched.exe（test/run-sched.ps1）；节的先后由 hosttest_sched.c 的 main
//   决定。跨文件共用的类型与各节入口在 hosttest_sched.h 声明；只在本文件用到的辅助保持 static。
// 文档：KMD-HWS-SUB-STAGE、KMD-HWS-SUB-KFEN、KMD-HWS-SUSP-ENG、KMD-SCH-RING、KMD-HWS-SUB-SYS、KMD-HWS-SUB、KMD-SCH-RING-JSEQ、KMD-SCH-SLOT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 开发板实测的输入（原 test/hosttest_sched.c 文件头的对应段落）：
// - 硬件调度下运行时交给应用硬件队列的呈现提交：入参与私有数据头的原值写在 ScBoard（TestSubmitCheck）；这一笔被拒之后
//   系统反复调 ResetHwEngine 时那条队列的现场写在 TestHangPlan 开头。
// - 跨组按提交号写环（TestOrderGate）：vkswap 的 scRGB 交换链出现回退的一例，dwm 的 47145 还没做完时应用的拷贝 47146
//   交进内核并在另一个 CSG 槽上执行；随后 47146 被包中挂起扣下，dwm 的 47147、47148 执行。组号与其余情形是设想值。
// - 队列号复用（TestSyncobjReuse）：同步对象 0x202020 的槽在旧队列完成 3 个作业之后留着序号 3，新队列的第 1 个作业
//   不得被判为完成；槽归零之后才按序号判。
#include "hosttest_sched.h"

// ---- 硬件队列提交的核对：运行时交来的呈现记录与用户态提交（driver/hwq_calc.c 的 RkgHwqSubmitCheck） ----

// 开发板实测（硬件调度打开，d3d11probe 的第一次 Present）：DxgkDdiPresent 写了一帧拷贝记录，运行时把它交给应用的
// 硬件队列，入参与私有数据头的原值如下。
#define SC_BOARD_DMA    0x800000011000ull
#define SC_BOARD_FENCE  0xFFFFC1057E810180ull

static void
ScBoard (RKG_HWQ_SUB_INPUT *In)
{
  memset(In, 0, sizeof(*In));
  In->SubmitFlags = 0x2u;                                  // arg flags 0x2
  In->PrivLen = 336u;                                      // private 336 bytes
  In->DmaVa = SC_BOARD_DMA;                                // dma 800000011000+32
  In->DmaSize = 32u;
  In->PrivMagic = 0x534B4752u;                             // magic 534b4752
  In->PrivVersion = 1u;                                    // version 1
  In->PrivFlags = 0x2u;                                    // priv flags 2
  In->PrivQueueCount = 1u;                                 // queues 1
  In->PrivStreamAddr = SC_BOARD_DMA;                       // stream 800000011000+32
  In->PrivStreamSize = 32u;
  In->PrivLatestFlush = 0u;                                // flush 0
  In->FenceCpuVa = SC_BOARD_FENCE;                         // fence cpu FFFFC1057E810180
  In->FenceId = 1u;                                        // id 1
}

static uint32_t
ScRun (const RKG_HWQ_SUB_INPUT *In, RKG_HWQ_SUB_PLAN *Out)
{
  memset(Out, 0xA5, sizeof(*Out));                       // 收与拒都必须把输出写全
  return RkgHwqSubmitCheck(In, Out);
}

void
TestSubmitCheck (void)
{
  // DXGK_SUBMITCOMMANDFLAGS 的九个具名位与保留位（shared/d3dkmddi.h 的 _DXGK_SUBMITCOMMANDFLAGS），逐位单独输入。
  static const uint32_t Bits[10] = { 0x1u, 0x2u, 0x4u, 0x8u, 0x10u, 0x20u, 0x40u, 0x80u, 0x100u, 0x80000000u };
  static const char    *BitNames[10] = { "Paging", "Present", "RedirectedPresent", "NullRendering", "Flip", "FlipWithNoWait",
                                         "ContextSwitch", "Resubmission", "VirtualMachineData", "Reserved bit31" };
  static const uint32_t BitTakes[10] = { 0u, 1u, 1u, 0u, 1u, 1u, 0u, 0u, 0u, 0u };
  RKG_HWQ_SUB_INPUT In;
  RKG_HWQ_SUB_PLAN  P;
  uint32_t          R, i, Ok;

  Section("KMD-HWS-SUB-STAGE submit check");

  ScBoard(&In);
  R = ScRun(&In, &P);
  Check(R == RKG_HWQ_SUB_R_OK && P.Action == RKG_HWQ_SUB_A_ACCEPT && P.Flags == RKG_SUB_F_PRESENT_BLT && P.LatestFlush == 0u,
        "开发板实测：arg flags 0x2、私有数据 336 字节、'SKGR' 版本 1、priv flags 0x2、1 个队列、流 800000011000+32 与 DMA 一致、"
        "flush 0、栅栏 id 1 → 放行，按内核写的呈现记录收（原因 %u）", R);
  R = RkgHwqSubmitPlan(In.DmaVa, In.DmaSize, In.PrivLen, In.PrivMagic, In.PrivVersion, In.PrivFlags, In.PrivQueueCount,
                       In.PrivStreamAddr, In.PrivStreamSize, In.PrivLatestFlush, In.FenceCpuVa, In.FenceId, &P);
  Check(R == RKG_HWQ_SUB_R_PRIV_PRESENT && P.Action == RKG_HWQ_SUB_A_REJECT && P.Flags == 0u,
        "开发板实测的同一份私有数据，不带入参 Flags 的写法（按 Flags.Value = 0 判）→ 拒绝：呈现记录要入参带 Present 一类的位");

  Ok = 1u;
  for (i = 0u; i < 10u; i++) {
    ScBoard(&In);
    In.SubmitFlags = Bits[i];
    R = ScRun(&In, &P);
    if (BitTakes[i] != 0u) {
      Ok &= (R == RKG_HWQ_SUB_R_OK && P.Flags == RKG_SUB_F_PRESENT_BLT) ? 1u : 0u;
    } else {
      Ok &= (R == RKG_HWQ_SUB_R_PRIV_PRESENT && P.Action == RKG_HWQ_SUB_A_REJECT && P.Flags == 0u) ? 1u : 0u;
    }
    if (Ok == 0u) {
      printf("       first mismatch: submit flags only %s (0x%x) -> reason %u\n", BitNames[i], Bits[i], R);
      break;
    }
  }
  Check(Ok != 0u, "SDK 枚举逐位：呈现记录只在 Present、RedirectedPresent、Flip、FlipWithNoWait 之一时放行，"
                  "Paging、NullRendering、ContextSwitch、Resubmission、VirtualMachineData 与保留位单独出现时拒绝");
  ScBoard(&In);
  In.SubmitFlags = 0x2u | 0x80u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_OK, "设想值：Present 位与 Resubmission 位同时置 → 放行");
  ScBoard(&In);
  In.SubmitFlags = 0u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_PRESENT, "设想值：私有数据带 RKG_SUB_F_PRESENT_BLT、入参 Flags 0（用户态提交的形状）→ 拒绝");

  // 用户态提交照现行规则：Flags 只许 0。开发板实测的用户态提交是 dma 183000+464、arg flags 0x0、flush 0；私有数据长度
  // 日志里没有写，按用户态驱动写的头加一个队列项（56 字节）设想。
  ScBoard(&In);
  In.SubmitFlags = 0u;
  In.PrivLen = RKG_HWQ_SUB_PRIV_BYTES;
  In.DmaVa = In.PrivStreamAddr = 0x183000u;
  In.DmaSize = In.PrivStreamSize = 464u;
  In.PrivFlags = 0u;
  In.FenceId = 3u;
  R = ScRun(&In, &P);
  Check(R == RKG_HWQ_SUB_R_OK && P.Flags == 0u, "开发板实测的用户态提交（dma 183000+464、flags 0x0、flush 0、栅栏 id 3）→ 放行，按用户态提交收");
  In.SubmitFlags = 0x2u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_OK && P.Flags == 0u, "设想值：私有数据 Flags 0、入参带 Present 位 → 照用户态规则放行");
  In.SubmitFlags = 0u;
  In.PrivLen = 0u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_OK && P.Flags == 0u && P.LatestFlush == 0u, "设想值：没有私有数据 → 放行，不核字段");
  In.PrivLen = RKG_HWQ_SUB_PRIV_BYTES;
  In.PrivFlags = RKG_SUB_F_EMPTY_SYNC;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FIELDS, "设想值：用户态提交带 RKG_SUB_F_EMPTY_SYNC → 拒绝（硬件队列不收空流同步）");
  In.SubmitFlags = 0x2u;
  In.PrivFlags = RKG_SUB_F_EMPTY_SYNC | RKG_SUB_F_PRESENT_BLT;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FIELDS, "设想值：两位同置、入参带 Present 位 → 拒绝");
  In.PrivFlags = 0x8000u | RKG_SUB_F_PRESENT_BLT;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FIELDS, "设想值：呈现记录另带未定义的位 0x8000 → 拒绝");

  // 呈现记录的字段核对与用户态提交相同。
  ScBoard(&In);
  In.PrivStreamAddr = SC_BOARD_DMA + 64u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：呈现记录的流地址与 DMA 入参不同 → 拒绝");
  ScBoard(&In);
  In.DmaSize = 96u;                                        // 运行时若按指令加参数块的总占用提交
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：DMA 长度 96（指令加参数块）、记录的流长度 32 → 拒绝");
  ScBoard(&In);
  In.PrivStreamSize = 64u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：记录的流长度 64、DMA 长度 32 → 拒绝");
  ScBoard(&In);
  R = ScRun(&In, &P);
  Check(R == RKG_HWQ_SUB_R_OK && P.StreamAddr == SC_BOARD_DMA && P.StreamSize == 32u,
        "开发板实测（参数块在指令之后的旧布局，流 = DMA 800000011000+32）→ 作业执行 800000011000+32");

  // 参数块在 DMA 开头的布局（dispout_pblt.c）：一个子矩形 = 64 字节参数块 + 32 字节指令，Present 前移 96；
  // SignalMonitoredFence 再追加 96 字节写值指令，记录的流长度加到 128，运行时按 192 提交。DMA 地址取开发板实测值。
  ScBoard(&In);
  In.DmaSize = 96u;
  In.PrivStreamAddr = SC_BOARD_DMA + 64u;
  In.PrivStreamSize = 32u;
  R = ScRun(&In, &P);
  Check(R == RKG_HWQ_SUB_R_OK && P.Flags == RKG_SUB_F_PRESENT_BLT && P.StreamAddr == SC_BOARD_DMA + 64u && P.StreamSize == 32u,
        "设想值：DMA 96、流 +64 长 32（没有追加写值指令）→ 放行，作业执行 +64 起的 32 字节（原因 %u）", R);
  In.DmaSize = 192u;
  In.PrivStreamSize = 128u;
  R = ScRun(&In, &P);
  Check(R == RKG_HWQ_SUB_R_OK && P.StreamAddr == SC_BOARD_DMA + 64u && P.StreamSize == 128u,
        "设想值：DMA 192、流 +64 长 128（加长了 96 字节写值指令）→ 放行，作业执行 +64 起的 128 字节（原因 %u）", R);
  In.DmaSize = 576u + 96u;
  In.PrivStreamAddr = SC_BOARD_DMA + 384u;
  In.PrivStreamSize = 192u + 96u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_OK && P.StreamSize == 288u,
        "设想值：六个子矩形（参数 384 + 指令 192）加写值 96 → 放行");
  In.PrivStreamSize = 192u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM && P.StreamAddr == 0u && P.StreamSize == 0u,
        "设想值：DMA 比流的末尾多 96 字节（追加了指令却没加长记录）→ 拒绝，不给执行范围");
  ScBoard(&In);
  In.DmaSize = 96u;
  In.PrivStreamAddr = SC_BOARD_DMA + 32u;
  In.PrivStreamSize = 64u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：流地址 +32（不 64 字节对齐）、末尾对上 → 拒绝");
  In.PrivStreamAddr = SC_BOARD_DMA - 64u;
  In.PrivStreamSize = 160u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：流从 DMA 缓冲之前起 → 拒绝");
  In.PrivStreamAddr = SC_BOARD_DMA + 128u;
  In.PrivStreamSize = 0u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：流地址 = DMA 末尾之后、长度 0 → 拒绝");
  In.PrivStreamAddr = SC_BOARD_DMA + 64u;
  In.PrivStreamSize = 28u;
  In.DmaSize = 92u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_DMA_SIZE, "设想值：DMA 92（不是 8 的倍数）→ 先按 DMA 长度拒绝");
  ScBoard(&In);
  In.SubmitFlags = 0u;
  In.PrivFlags = 0u;
  In.DmaSize = 96u;
  In.PrivStreamAddr = SC_BOARD_DMA + 64u;
  In.PrivStreamSize = 32u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_STREAM, "设想值：用户态提交照旧要求流与 DMA 一致，偏移 64 的流 → 拒绝");
  ScBoard(&In);
  In.PrivLen = RKG_HWQ_SUB_PRIV_BYTES - 1u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_SHORT, "设想值：呈现记录的私有数据 55 字节（短于头加一个队列项）→ 拒绝");
  In.PrivLen = 16u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_SHORT, "设想值：私有数据只有 16 字节的头 → 拒绝");
  In.PrivLen = RKG_HWQ_SUB_PRIV_BYTES;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_OK, "设想值：私有数据正好 56 字节 → 放行");
  ScBoard(&In);
  In.PrivQueueCount = 2u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_QUEUE, "设想值：呈现记录 2 个队列项 → 拒绝");
  ScBoard(&In);
  In.PrivLatestFlush = 0x01000000u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FLUSH, "设想值：LatestFlush 的 bit24 置位 → 拒绝");
  ScBoard(&In);
  In.PrivVersion = 2u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FIELDS, "设想值：记录版本 2 → 拒绝");
  ScBoard(&In);
  In.PrivMagic = 0x544C4244u;                              // 'DBLT'：GDI 路线的 blt/fill 记录
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_PRIV_FIELDS, "设想值：私有数据头是 GDI 路线的 'DBLT' 记录 → 拒绝");
  ScBoard(&In);
  In.FenceId = 0u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_FENCE_ID && P.Flags == 0u, "设想值：呈现记录合格、进度栅栏号 0 → 拒绝，Flags 不带出");
  ScBoard(&In);
  In.FenceCpuVa = SC_BOARD_FENCE + 4u;
  Check(ScRun(&In, &P) == RKG_HWQ_SUB_R_FENCE_VA && P.Flags == 0u, "设想值：栅栏地址不 8 字节对齐 → 拒绝");
  Check(RkgHwqSubmitCheck(NULL, &P) == RKG_HWQ_SUB_R_OK && RkgHwqSubmitCheck(&In, NULL) == RKG_HWQ_SUB_R_OK,
        "设想值：入参或输出为空 → 回 0，不访问");
  Check(strcmp(RkgHwqSubReasonName(RKG_HWQ_SUB_R_PRIV_PRESENT), "?") != 0 && strcmp(RkgHwqSubReasonName(RKG_HWQ_SUB_R_COUNT), "?") == 0,
        "原因名：新原因有英文名，越界值回 \"?\"");

  // 返回给系统的状态：dxgkrnl 的包装函数认可 0、0xC0000002、0xC000000D；dxgmms2 对 0xC0000002 什么都不做（进度栅栏
  // 永远不到），对其余失败把设备标成出错并替已交出的提交写进度栅栏。
  Check(RkgHwqSubmitReturn((int32_t)0xC000000Du) == (int32_t)0xC000000Du,
        "开发板实测：内部状态 0xc000000d（核对拒绝）→ 原样回 STATUS_INVALID_PARAMETER，不再改成 STATUS_NOT_IMPLEMENTED");
  Check(RkgHwqSubmitReturn(0) == 0, "设想值：成功 → STATUS_SUCCESS");
  Check(RkgHwqSubmitReturn((int32_t)0xC000009Au) == (int32_t)0xC000000Du &&
        RkgHwqSubmitReturn((int32_t)0xC00002B6u) == (int32_t)0xC000000Du,
        "设想值：作业分配失败（STATUS_INSUFFICIENT_RESOURCES）、组已不在（STATUS_DEVICE_REMOVED）→ STATUS_INVALID_PARAMETER");
  Check(RkgHwqSubmitReturn((int32_t)0xC0000002u) == (int32_t)0xC000000Du && RkgHwqSubmitReturn(0x103) == (int32_t)0xC000000Du,
        "设想值：STATUS_NOT_IMPLEMENTED 与 STATUS_PENDING 都不交给系统 → STATUS_INVALID_PARAMETER");
}

// ---- 有组队列上 GPU 写栅栏：判定（RkgHwqFenceGpuPlan）与指令（jobseq.c 的 JsFenceStore） ----

// 写入点上的呈现记录取开发板实测的头（'SKGR' 版本 1、flags 0x2、1 个队列、私有数据 336 字节）；流按参数块在前的
// 布局放在 DMA + 64。栅栏的 GPU 地址与值按设想值输入（SignalMonitoredFence 首次走这一路）。
static void
FgBoard (RKG_HWQ_FGPU_IN *In)
{
  memset(In, 0, sizeof(*In));
  In->PrivBytes = 336u;
  In->DmaBytes = 65536u - 96u;                             // 开发板实测 DMA 缓冲 65536 字节，Present 用了 96
  In->Magic = 0x534B4752u;
  In->Version = 1u;
  In->Flags = 0x2u;
  In->QueueCount = 1u;
  In->StreamAddr = SC_BOARD_DMA + 64u;
  In->StreamSize = 32u;
  In->DmaGpuVa = SC_BOARD_DMA;
  In->FenceGpuVa = 0x1C0008ull;
}

void
TestFenceGpu (void)
{
  RKG_HWQ_FGPU_IN In;
  JS_PARAMS       Jp;
  uint64_t        Ins[JS_FENCE_INSTRS];
  uint32_t        n, i, Ok;

  Section("KMD-HWS-SUB-KFEN grouped queue fence");

  FgBoard(&In);
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_OK, "开发板实测的呈现记录头、流 +64 长 32、栅栏地址 8 字节对齐 → 追加");
  Check(RkgHwqFenceGpuPlan(NULL) == RKG_HWQ_FGPU_R_PRIV, "设想值：入参为空 → 按私有数据不够处理");
  In.PrivBytes = RKG_HWQ_SUB_PRIV_BYTES - 1u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_PRIV, "设想值：写入点余量 55 字节（不够头加一个队列项）→ 拒绝");
  In.PrivBytes = 0u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_PRIV, "设想值：私有数据余量 0（Present 前移过私有数据写入点）→ 拒绝");
  FgBoard(&In);
  In.Magic = 0x544C4244u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_RECORD, "设想值：写入点上是 GDI 路线的 'DBLT' 记录 → 拒绝");
  FgBoard(&In);
  In.Flags = 0u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_RECORD, "设想值：Flags 0（用户态提交的头）→ 拒绝");
  In.Flags = 0x3u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_RECORD, "设想值：Flags 带空流同步位 → 拒绝");
  FgBoard(&In);
  In.Version = 2u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_RECORD, "设想值：记录版本 2 → 拒绝");
  FgBoard(&In);
  In.QueueCount = 2u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_RECORD, "设想值：2 个队列项 → 拒绝");
  FgBoard(&In);
  In.StreamSize = 0u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_STREAM, "设想值：流长度 0 → 拒绝");
  In.StreamSize = 36u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_STREAM, "设想值：流长度 36（不是 8 的倍数）→ 拒绝");
  FgBoard(&In);
  In.StreamAddr = SC_BOARD_DMA + 32u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_STREAM, "设想值：流地址不 64 字节对齐 → 拒绝");
  In.StreamAddr = SC_BOARD_DMA - 64u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_STREAM, "设想值：流在 DMA 缓冲之前 → 拒绝");
  In.DmaGpuVa = 0u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_OK, "设想值：系统没给 DMA 的 GPU 地址（0）→ 不核这一项");
  FgBoard(&In);
  In.StreamSize = 0xFFFFFFF8u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_STREAM, "设想值：流长度加 96 越过 32 位 → 拒绝");
  FgBoard(&In);
  In.FenceGpuVa = 0u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_FENCE, "设想值：栅栏 GPU 地址 0（建时置了 NoGPUAccess）→ 拒绝");
  In.FenceGpuVa = 0x1C0004ull;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_FENCE, "设想值：栅栏地址不 8 字节对齐 → 拒绝");
  In.FenceGpuVa = 0x1000000000000ull;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_FENCE, "设想值：栅栏地址越过 48 位 → 拒绝");
  In.FenceGpuVa = 0xFFFFFFFFFFF8ull;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_OK, "设想值：栅栏地址是 48 位内最后 8 字节 → 追加");
  FgBoard(&In);
  In.DmaBytes = RKG_HWQ_FGPU_BYTES - 8u;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_DMA, "设想值：DMA 余量 88 → 回 DMA 不够（系统换缓冲重调）");
  In.DmaBytes = RKG_HWQ_FGPU_BYTES;
  Check(RkgHwqFenceGpuPlan(&In) == RKG_HWQ_FGPU_R_OK, "设想值：DMA 余量正好 96 → 追加");
  Check(strcmp(RkgHwqFenceGpuReasonName(RKG_HWQ_FGPU_R_REGS), "?") != 0 &&
        strcmp(RkgHwqFenceGpuReasonName(RKG_HWQ_FGPU_R_COUNT), "?") == 0, "原因名：七个原因有英文名，越界值回 \"?\"");

  // 指令：开发板的 CSIF（寄存器 96、非保留 4、scoreboard 8）→ AddrReg 92、ValReg 94、等待掩码 0xFF。
  Check(JsParamsFromCsif(&Jp, 96u, 4u, 8u) == JS_OK && Jp.AddrReg == 92u && Jp.ValReg == 94u && Jp.WaitAllMask == 0xFFu,
        "开发板实测的 CSIF：寄存器 92 / 94、等待掩码 0xFF");
  memset(Ins, 0xA5, sizeof(Ins));
  n = JsFenceStore(&Jp, 0x1C0008ull, 0xFFFFFFFFFFFFFFFFull, Ins);
  Check(n == JS_FENCE_INSTRS && JS_FENCE_BYTES == RKG_HWQ_FGPU_BYTES, "设想值：写 UINT64_MAX（设备复位时的饱和值）→ 12 条、96 字节");
  Check(Ins[0] == 0x0300000000FF0000ull && Ins[3] == Ins[0] && Ins[8] == Ins[0] && Ins[11] == Ins[0],
        "WAIT 掩码 0xFF 在第 0、3、8、11 条（拷贝完成、刷新完成、写存完成、再刷新完成）");
  Check(Ins[1] == 0x025E000000000000ull && Ins[9] == Ins[1], "刷新号：MOV32 r94, #0（第 1、9 条）");
  Check(Ins[2] == 0x24005E0000000011ull && Ins[10] == Ins[2],
        "FLUSH_CACHE2：L2 Clean、LSC Clean、Other None、刷新号 r94、signal slot 0（第 2、10 条）");
  Check(Ins[4] == 0x015C0000001C0008ull, "MOV48 r92, 1C0008：栅栏的 GPU 地址");
  Check(Ins[5] == 0x025E0000FFFFFFFFull && Ins[6] == 0x025F0000FFFFFFFFull,
        "值分两条 MOV32：r94 = 低 32 位、r95 = 高 32 位（MOV48 装不下 64 位）");
  Check(Ins[7] == 0x155E5C0000030000ull, "STORE_MULTIPLE：基寄存器 r94、地址 r92、掩码 0x3、偏移 0（只写 8 字节）");
  n = JsFenceStore(&Jp, 0x1C0008ull, 4294968092ull, Ins);
  Check(n == JS_FENCE_INSTRS && Ins[5] == 0x025E00000000031Cull && Ins[6] == 0x025F000000000001ull,
        "开发板实测的栅栏目标值 4294968092（0x10000031C）→ 低 0x31C、高 1");
  Ok = 1u;
  for (i = 0; i < JS_FENCE_INSTRS; i++) {
    uint32_t Op = (uint32_t)(Ins[i] >> 56);

    Ok &= (Op == JS_OP_WAIT || Op == JS_OP_MOV32 || Op == JS_OP_MOV48 || Op == JS_OP_FLUSH_CACHE2 ||
           Op == JS_OP_STORE_MULTIPLE) ? 1u : 0u;
  }
  Check(Ok != 0u, "十二条只用 WAIT、MOV32、MOV48、FLUSH_CACHE2、STORE_MULTIPLE，没有 SYNC_SET64（它另写 GpuVa + 8）");
  memset(Ins, 0xA5, sizeof(Ins));
  Check(JsFenceStore(&Jp, 0u, 1u, Ins) == 0u && JsFenceStore(&Jp, 0x1C0004ull, 1u, Ins) == 0u &&
        JsFenceStore(&Jp, 0x1000000000000ull, 1u, Ins) == 0u && Ins[0] == 0xA5A5A5A5A5A5A5A5ull,
        "设想值：地址 0、不对齐、越过 48 位 → 回 0，不写指令");
}

// ---- ResetHwEngine 的卡住项判定（driver/hwq_calc.c 的 RkgHwqHangPlan 与栅栏现场指纹） ----

static uint32_t
HgPlan (uint32_t GroupQueue, int32_t Held, uint64_t Written, uint64_t Submitted, uint64_t RefusedValue, uint64_t RefusedCurrent,
        uint32_t Readable, RKG_HWQ_HANG_PLAN *Out)
{
  RKG_HWQ_HANG_IN In;

  memset(&In, 0, sizeof(In));
  In.GroupQueue = GroupQueue;
  In.Held = Held;
  In.Written = Written;
  In.Submitted = Submitted;
  In.RefusedValue = RefusedValue;
  In.RefusedCurrent = RefusedCurrent;
  In.RefusedReadable = Readable;
  memset(Out, 0xA5, sizeof(*Out));                       // 每一档都必须把输出写全
  return RkgHwqHangPlan(&In, Out);
}

void
TestHangPlan (void)
{
  // 开发板实测（硬件调度打开，d3d11probe 的硬件队列 FFFF808FCB0FB810，组 4104）：收下的最后一笔是进度栅栏 3
  //（dma 183000+464，已写环、引擎随后空闲）；呈现提交（进度栅栏 1，CPU 地址 0xFFFFC1057E810180，8 字节对齐）被拒；
  // 此后这条队列没有新提交，复位核心报 nothing outstanding。最后完成值 3 与被拒那一笔的栅栏内存 0 是推断值：
  // 进度栅栏 3 的作业在引擎空闲前已退役；系统一直在等进度栅栏 1。被拒这一档只作诊断，不作废上下文。
  RKG_HWQ_HANG_PLAN P;
  uint32_t          K;
  uint64_t          A, B, C;

  Section("KMD-HWS-SUSP-ENG stuck hw queue");

  K = HgPlan(1u, 0, 3u, 3u, 1u, 0u, 1u, &P);
  Check(K == RKG_HWQ_HANG_REFUSED && P.Kind == K && P.Value == 1u,
        "开发板实测：驱动手里 0 个作业、收下的最大值 3、被拒的那一笔进度栅栏 1 没到 → 被拒（只作诊断）");
  K = HgPlan(1u, 0, 3u, 3u, 1u, 1u, 1u, &P);
  Check(K == RKG_HWQ_HANG_NONE && P.Value == 0u, "设想值：同一条队列，系统已替被拒的那一笔写过栅栏（内存 1）→ 不是卡住项");
  K = HgPlan(1u, 0, 3u, 3u, 1u, 0u, 0u, &P);
  Check(K == RKG_HWQ_HANG_NONE, "设想值：被拒那一笔的栅栏地址不可读（空或不对齐）→ 不按被拒判，其余都已完成 → 不是卡住项");
  K = HgPlan(1u, 2, 1u, 3u, 1u, 0u, 1u, &P);
  Check(K == RKG_HWQ_HANG_REFUSED, "设想值：驱动手里还有 2 个作业，被拒的那一笔仍没到 → 先按被拒判");
  K = HgPlan(1u, 1, 2u, 3u, 0u, 0u, 0u, &P);
  Check(K == RKG_HWQ_HANG_BUSY && P.Value == 0u, "设想值：驱动手里还有 1 个作业 → 交给复位核心（终止组时带错退役写栅栏）");
  K = HgPlan(1u, 0, 2u, 3u, 0u, 0u, 0u, &P);
  Check(K == RKG_HWQ_HANG_NONE && P.Value == 0u,
        "设想值：驱动手里没有作业、最后完成值 2 落后于收下的最大值 3 → 不单列（作业只经回收路径释放，别的释放由 RkgJobFree 断言）");
  K = HgPlan(1u, 0, 0u, 0u, 0u, 0u, 0u, &P);
  Check(K == RKG_HWQ_HANG_NONE, "设想值：从未收过提交的队列 → 不是卡住项");
  K = HgPlan(1u, -1, 2u, 3u, 0u, 0u, 0u, &P);
  Check(K == RKG_HWQ_HANG_NONE, "设想值：在手计数读到 -1（不应出现）→ 不按在手判");
  K = HgPlan(0u, 0, 4294968600u, 4294968626u, 4294968627u, 0u, 1u, &P);
  Check(K == RKG_HWQ_HANG_NONE, "设想值（取开发板系统上下文进度值 4294968626 的量级）：无组队列 → 只列现场，不分类");
  Check(RkgHwqHangPlan(NULL, &P) == RKG_HWQ_HANG_NONE && P.Kind == RKG_HWQ_HANG_NONE, "设想值：入参为空 → 不是卡住项");
  {
    RKG_HWQ_HANG_IN In;

    memset(&In, 0, sizeof(In));
    In.GroupQueue = 1u;
    In.RefusedValue = 1u;
    In.RefusedReadable = 1u;
    Check(RkgHwqHangPlan(&In, NULL) == RKG_HWQ_HANG_REFUSED, "设想值：输出为空 → 只回判定");
  }
  Check(strcmp(RkgHwqHangKindName(RKG_HWQ_HANG_REFUSED), "?") != 0 && strcmp(RkgHwqHangKindName(RKG_HWQ_HANG_BUSY), "?") != 0 &&
        strcmp(RkgHwqHangKindName(99u), "?") == 0, "判定名：各档有英文名，不认识的值回 \"?\"");

  // 指纹：同一现场两次复位得到同一个值，只计数；任一取值变了或次序变了，指纹不同，重写整张表。
  A = RkgHwqHangSigStep(RkgHwqHangSigStep(RKG_HWQ_HANG_SIG_SEED, 0xFFFF808FCB0FB810ull), 1u);
  B = RkgHwqHangSigStep(RkgHwqHangSigStep(RKG_HWQ_HANG_SIG_SEED, 0xFFFF808FCB0FB810ull), 1u);
  C = RkgHwqHangSigStep(RkgHwqHangSigStep(RKG_HWQ_HANG_SIG_SEED, 0xFFFF808FCB0FB810ull), 2u);
  Check(A == B && A != C, "指纹：开发板的队列地址与同一取值 → 相同；取值 1 换成 2 → 不同");
  C = RkgHwqHangSigStep(RkgHwqHangSigStep(RKG_HWQ_HANG_SIG_SEED, 1u), 0xFFFF808FCB0FB810ull);
  Check(A != C && RkgHwqHangSigStep(RKG_HWQ_HANG_SIG_SEED, 0u) != RKG_HWQ_HANG_SIG_SEED,
        "指纹：两个取值换了次序 → 不同；并进 0 也改变指纹");
}

// ---- 跨组按提交号写环（driver/hwq_calc.c 的 RkgOrderGateStep，诊断开关 Parameters\CrossGroupOrder） ----
// 开发板实测的一例（时刻已按 QPC 校正）：dwm 交 47144、47145，47144 做完、退役表只剩 47145 时应用的拷贝 47146 交进内核，
// 立即在另一个 CSG 槽上执行，与 47145 在硬件上重叠约 0.2 ms；随后系统抢占，47146 被包中挂起、扣下，dwm 的 47147、47148
// 执行。开关打开时 47146 要等 47145 做完；47146 扣下之后不在退役表里，47147 不等它。组号、分页项、回绕与清表的情形是设想值。
enum { OG_DWM = 0x1001, OG_APP = 0x1002 };

typedef struct _ORDER_ENT {
  uint32_t Fence;
  int32_t  Remaining;
  uint32_t Paging;
  uint32_t Group;
} ORDER_ENT;

// 照 submit.c 的 RkgOrderGateHoldsLocked 从表头逐项判。Own 是本提交自己的项在表里的下标（不在表里时写 N）。
static uint32_t
OrderWalk (const ORDER_ENT *E, uint32_t N, uint32_t Own, uint32_t JobFence, uint32_t JobGroup, uint32_t *By)
{
  uint32_t i;

  *By = 0u;
  for (i = 0; i < N; i++) {
    uint32_t S = RkgOrderGateStep(E[i].Fence, JobFence, (i == Own) ? 1u : 0u, E[i].Remaining, E[i].Paging,
                                  (E[i].Group == JobGroup) ? 1u : 0u);

    if (S != RKG_ORDER_NEXT) {
      if (S == RKG_ORDER_BLOCKED) {
        *By = E[i].Fence;
      }
      return S;
    }
  }
  return RKG_ORDER_NEXT;                               // 看完整张表都不挡：内核按"不留下"处理
}

void
TestOrderGate (void)
{
  static const ORDER_ENT B1[2] = { { 47145u, 1, 0u, OG_DWM }, { 47146u, 1, 0u, OG_APP } };
  static const ORDER_ENT B2[2] = { { 47145u, 0, 0u, OG_DWM }, { 47146u, 1, 0u, OG_APP } };
  static const ORDER_ENT B3[1] = { { 47147u, 1, 0u, OG_DWM } };
  static const ORDER_ENT B4[3] = { { 47146u, 1, 0u, OG_APP }, { 47147u, 1, 0u, OG_DWM }, { 47148u, 1, 0u, OG_DWM } };
  static const ORDER_ENT Same[2] = { { 500u, 1, 0u, OG_APP }, { 501u, 1, 0u, OG_APP } };
  static const ORDER_ENT Pg[2] = { { 600u, 0, 1u, 0u }, { 601u, 1, 0u, OG_APP } };
  static const ORDER_ENT Wrap[2] = { { 0xFFFFFFFEu, 1, 0u, OG_DWM }, { 1u, 1, 0u, OG_APP } };
  static const ORDER_ENT Gone[2] = { { 100u, 1, 0u, OG_DWM }, { 105u, 1, 0u, OG_DWM } };
  uint32_t               By;

  Section("cross-group order gate");

  Check(OrderWalk(B1, 2u, 1u, 47146u, OG_APP, &By) == RKG_ORDER_BLOCKED && By == 47145u,
        "开发板实测：应用的拷贝 47146 交进来时 dwm 的 47145 还没做完 → 留在待发链上，挡它的是 %u", By);
  Check(OrderWalk(B2, 2u, 1u, 47146u, OG_APP, &By) == RKG_ORDER_CLEAR,
        "开发板实测的后续：47145 做完（Remaining 0、还没从表头弹出）→ 47146 写环");
  Check(OrderWalk(B3, 1u, 0u, 47147u, OG_DWM, &By) == RKG_ORDER_CLEAR,
        "开发板实测：47146 被抢占扣下、不在退役表里 → dwm 的 47147 不等它");
  Check(OrderWalk(B4, 3u, 2u, 47148u, OG_DWM, &By) == RKG_ORDER_BLOCKED && By == 47146u,
        "设想值：47146 没被扣下、仍在执行 → dwm 的 47148 等它（同组的 47147 不挡），挡它的是 %u", By);
  Check(OrderWalk(Same, 2u, 1u, 501u, OG_APP, &By) == RKG_ORDER_CLEAR,
        "设想值：同一组先交的 500 没做完 → 不挡（组内靠队列 FIFO 与子队列同步）");
  Check(OrderWalk(Pg, 2u, 1u, 601u, OG_APP, &By) == RKG_ORDER_CLEAR, "设想值：分页包登记的项 → 不挡");
  Check(OrderWalk(Wrap, 2u, 1u, 1u, OG_APP, &By) == RKG_ORDER_BLOCKED && By == 0xFFFFFFFEu,
        "设想值：提交号回绕，别的组的 0xFFFFFFFE 先于 1、没做完 → 挡");
  Check(OrderWalk(Gone, 2u, 2u, 103u, OG_APP, &By) == RKG_ORDER_BLOCKED && By == 100u,
        "设想值：本项不在表里（复位清过表），表里有别的组更早的 100 → 挡");
  Check(OrderWalk(Gone, 2u, 2u, 99u, OG_APP, &By) == RKG_ORDER_CLEAR,
        "设想值：本项不在表里，表头的 100 已经比本作业的 99 晚 → 放行");
  Check(RkgOrderGateStep(47145u, 47146u, 0u, -1, 0u, 0u) == RKG_ORDER_NEXT,
        "设想值：Remaining 为负（不应出现）按已完成算 → 不挡");
  Check(RkgOrderGateStep(47146u, 47146u, 0u, 1, 0u, 0u) == RKG_ORDER_CLEAR,
        "设想值：号与本作业相同而不是同一项 → 停下放行");
}

// 写栅栏记录的登记表（hwq.h 的 RkgHwqFenceSlotPut / RkgHwqFenceSlotClaim）：执行端只认 SignalMonitoredFence 登记过的
// 记录，写的地址与值取登记的那一份。输入两类：驱动生成的记录（编码函数产出、经登记），与伪造的记录（同一序号换 CPU VA
// 或值、没有登记的序号、别的设备的登记）。SignalMonitoredFence 还没在开发板上运行过，没有它的板上取值：CPU VA 取
// 开发板实测的监视栅栏内核映射（硬件调度打开时 d3d11probe 第一次 Present 的进度栅栏 CPU 地址 0xFFFFC1057E810180），
// 其余是设想值。
void
TestFenceRegistry (void)
{
  static RKG_HWQ_FENCE_SLOT Tab[RKG_HWQ_FENCE_SLOTS];
  RKG_HWQ_FENCE_SLOT        Out;
  RKG_HWQ_FENCE_REC         Rec;
  RKG_HWQ_FENCE_REC         Forged;
  const uint64_t            Dev = 0xFFFF808FC0001000ull;
  const uint64_t            OtherDev = 0xFFFF808FC0002000ull;
  const uint64_t            CpuVa = 0xFFFFC1057E810180ull;
  const uint64_t            GpuVa = 0x0000800000010000ull;

  Section("KMD-HWS-SUB-KFEN fence registry");
  memset(Tab, 0, sizeof(Tab));
  Check(RkgHwqFenceRecEncode(7u, GpuVa, CpuVa, 5ull, &Rec) == RKG_HWQ_FENCE_R_OK &&
        RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec) == RKG_HWQ_FSLOT_FREE,
        "驱动生成的记录 #7（写 5 到 %llx）登记进空槽 7", (unsigned long long)CpuVa);

  // 伪造：同一序号换 CPU VA（任意内核地址）或换值 → 与登记不一致，拒绝；槽保持未执行，真记录随后照常执行。
  Forged = Rec;
  Forged.CpuVa = 0xFFFFF78000000000ull;
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, &Out) == RKG_HWQ_FCLAIM_DIFF &&
        Out.Rec.CpuVa == CpuVa && Out.State == RKG_HWQ_FSLOT_LIVE,
        "伪造：序号 7、CPU VA 换成 0xFFFFF78000000000 → 不一致，拒绝；Out 带回登记的地址供日志对照");
  Forged = Rec;
  Forged.Value = 0xFFFFFFFFFFFFFFFFull;
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, NULL) == RKG_HWQ_FCLAIM_DIFF,
        "伪造：序号 7、值换成全 1 → 不一致，拒绝");
  Forged = Rec;
  Forged.GpuVa = 0ull;
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, NULL) == RKG_HWQ_FCLAIM_DIFF,
        "伪造：序号 7、GPU VA 换成 0 → 不一致，拒绝");
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, OtherDev, &Rec, NULL) == RKG_HWQ_FCLAIM_NONE,
        "同一条记录交给另一个设备的执行端 → 不是它登记的，拒绝");
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec, &Out) == RKG_HWQ_FCLAIM_OK && Out.Rec.CpuVa == CpuVa &&
        Out.Rec.Value == 5ull && Out.Rec.GpuVa == GpuVa,
        "驱动生成的记录 #7 → 与登记一致：按登记的地址 %llx 写 5（三次伪造没有改动登记）", (unsigned long long)CpuVa);
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec, &Out) == RKG_HWQ_FCLAIM_REPLAY && Out.State == RKG_HWQ_FSLOT_DONE,
        "同一条记录再来（私有数据只读、清不了 Op；或重提交）→ 重放，不再写");

  // 伪造：从没登记过的序号。
  Check(RkgHwqFenceRecEncode(8u, GpuVa, 0xFFFFF78000000008ull, 1ull, &Forged) == RKG_HWQ_FENCE_R_OK &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, &Out) == RKG_HWQ_FCLAIM_NONE &&
        Out.State == RKG_HWQ_FSLOT_FREE && Out.Owner == 0ull,
        "伪造：序号 8 没有登记（槽 8 空）→ 拒绝；Out 是全 0 的空槽");
  Forged.Index = 7u + RKG_HWQ_FENCE_SLOTS;
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, &Out) == RKG_HWQ_FCLAIM_NONE && Out.Rec.Index == 7u,
        "伪造：序号 263 落在槽 7，槽里登记的是 #7 → 序号不同，拒绝");

  // 登记覆盖：同一槽的旧登记还没执行就被新序号覆盖，回 LIVE 让调用方记日志；旧记录随后到达时拒绝。
  (void)RkgHwqFenceRecEncode(9u, GpuVa, CpuVa + 8u, 3ull, &Rec);
  (void)RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec);
  (void)RkgHwqFenceRecEncode(9u + RKG_HWQ_FENCE_SLOTS, GpuVa, CpuVa + 16u, 4ull, &Forged);
  Check(RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged) == RKG_HWQ_FSLOT_LIVE &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec, NULL) == RKG_HWQ_FCLAIM_NONE &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, NULL) == RKG_HWQ_FCLAIM_OK,
        "#9 未执行时 #265 登记进同一槽 → 回 LIVE；#9 随后到达被拒，#265 照常执行");
  Check(RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged) == RKG_HWQ_FSLOT_DONE,
        "覆盖一个已执行过的槽 → 回 DONE，不算覆盖");

  // 序号回绕：0xFFFFFFFF 落在最后一槽，回绕后的 0 落在第 0 槽，互不影响。
  (void)RkgHwqFenceRecEncode(0xFFFFFFFFu, GpuVa, CpuVa, 10ull, &Rec);
  (void)RkgHwqFenceRecEncode(0u, GpuVa, CpuVa, 11ull, &Forged);
  (void)RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec);
  (void)RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged);
  Check(RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Rec, NULL) == RKG_HWQ_FCLAIM_OK &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, &Forged, NULL) == RKG_HWQ_FCLAIM_OK &&
        Tab[RKG_HWQ_FENCE_SLOTS - 1u].Rec.Value == 10ull && Tab[0].Rec.Value == 11ull,
        "序号 0xFFFFFFFF 与回绕后的 0 分在槽 255 与槽 0，各自执行");

  // 不合格输入：什么都不登记、一律按没有登记拒绝。
  Check(RkgHwqFenceSlotPut(Tab, RKG_HWQ_FENCE_SLOTS, 0ull, &Rec) == RKG_HWQ_FSLOT_FREE &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, 0ull, &Rec, NULL) == RKG_HWQ_FCLAIM_NONE,
        "设备为 0 → 不登记，查表按没有登记拒绝");
  Check(RkgHwqFenceSlotPut(Tab, 255u, Dev, &Rec) == RKG_HWQ_FSLOT_FREE &&
        RkgHwqFenceSlotClaim(Tab, 255u, Dev, &Rec, NULL) == RKG_HWQ_FCLAIM_NONE &&
        RkgHwqFenceSlotClaim(NULL, RKG_HWQ_FENCE_SLOTS, Dev, &Rec, NULL) == RKG_HWQ_FCLAIM_NONE &&
        RkgHwqFenceSlotClaim(Tab, RKG_HWQ_FENCE_SLOTS, Dev, NULL, NULL) == RKG_HWQ_FCLAIM_NONE,
        "槽数不是 2 的幂、表或载荷为空 → 不登记、拒绝");
  Check(strcmp(RkgHwqFenceClaimName(RKG_HWQ_FCLAIM_NONE), "not registered by SignalMonitoredFence") == 0 &&
        strcmp(RkgHwqFenceClaimName(RKG_HWQ_FCLAIM_DIFF), "differs from the registered record") == 0 &&
        strcmp(RkgHwqFenceClaimName(99u), "?") == 0,
        "查表结果的英文名；不认识的值回 \"?\"");
  Check(Rec.Value == 10ull && RkgHwqProgressAdvance(9ull, Rec.Value, NULL) == 1u &&
        RkgHwqProgressAdvance(10ull, Rec.Value, NULL) == 0u,
        "执行登记过的记录用进度栅栏的写值规则：值 10 对当前 9 写、对当前 10 不写");
}

// 往一条 336 字节的 'DBLT' 记录里按偏移写 32 位或 64 位字段（偏移按 dispout_scan_k.h 的 RKG_DISP_BLT_REC：16 个 ULONG 之后是
// SrcVa 64、DstVa 72、DstPa 80、hKmdProcess 88）。
static void
PutU32 (uint8_t *Rec, uint32_t Off, uint32_t V)
{
  memcpy(Rec + Off, &V, sizeof(V));
}

static void
PutU64 (uint8_t *Rec, uint32_t Off, uint64_t V)
{
  memcpy(Rec + Off, &V, sizeof(V));
}

// 'DBLT' 记录的登记表（hwq.h 的 RkgHwqGdiSealPut / RkgHwqGdiSealClaim）：执行端只执行与 DxgkDdiPresent 登记的某一条
// 逐字节相同的记录，一条登记只执行一次。驱动生成的记录取开发板实测的 Present 取值：info 布局（1）、源 VA 0x109e9000 在段 1、
// 目的 VA 0x10200000 在段 2、Size 0x150；宽高、行距、进程句柄与矩形是设想值。伪造的记录在它的基础上改目的 VA、进程句柄
// 或一个矩形坐标。
void
TestGdiSeal (void)
{
  static RKG_HWQ_GDI_SEAL Tab[RKG_HWQ_GDI_SEALS];
  uint8_t                 Rec[RKG_HWQ_GDI_REC_BYTES];
  uint8_t                 Forged[RKG_HWQ_GDI_REC_BYTES];
  uint32_t                Next = 0u;
  uint32_t                i;
  uint32_t                Over = 0u;
  const uint64_t          Dev = 0xFFFF808FC0001000ull;

  Section("KMD-HWS-SUB-SYS gdi record registry");
  memset(Tab, 0, sizeof(Tab));
  memset(Rec, 0, sizeof(Rec));
  PutU32(Rec, 0u, RKG_HWQ_GDI_REC_MAGIC);
  PutU32(Rec, 4u, 0x150u);
  PutU32(Rec, 8u, 1u);                               // Kind = blt
  PutU32(Rec, 12u, 32u);                             // Bpp
  PutU32(Rec, 16u, 1u);                              // Layout = info
  PutU32(Rec, 20u, 1u);                              // SrcSeg
  PutU32(Rec, 24u, 2u);                              // DstSeg
  PutU32(Rec, 36u, 1u);                              // OpCount
  PutU32(Rec, 40u, 1920u);
  PutU32(Rec, 44u, 1080u);
  PutU32(Rec, 48u, 1920u);
  PutU32(Rec, 52u, 1080u);
  PutU32(Rec, 56u, 7680u);
  PutU32(Rec, 60u, 7680u);
  PutU64(Rec, 64u, 0x109e9000ull);                   // SrcVa（开发板实测）
  PutU64(Rec, 72u, 0x10200000ull);                   // DstVa（开发板实测）
  PutU64(Rec, 88u, 0xFFFF808FC0003000ull);           // hKmdProcess
  PutU32(Rec, 96u + 24u, 640u);                      // Ops[0].Dst.right
  PutU32(Rec, 96u + 28u, 480u);                      // Ops[0].Dst.bottom

  Check(RkgHwqGdiSealPut(Tab, RKG_HWQ_GDI_SEALS, &Next, Dev, Rec) == 0u && Next == 1u,
        "驱动生成的记录（开发板实测的源 VA 0x109e9000、目的 VA 0x10200000）登记进第 0 格");
  memcpy(Forged, Rec, sizeof(Forged));
  PutU64(Forged, 72u, 0x40000000ull);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Forged) == 0u, "伪造：目的 VA 换成 0x40000000 → 没有相同的登记，拒绝");
  memcpy(Forged, Rec, sizeof(Forged));
  PutU64(Forged, 88u, 0xFFFF808FC0004000ull);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Forged) == 0u, "伪造：hKmdProcess 换成另一个内核地址 → 拒绝");
  memcpy(Forged, Rec, sizeof(Forged));
  PutU32(Forged, 96u + 28u, 0x7FFFFFFFu);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Forged) == 0u, "伪造：矩形下边换成 0x7FFFFFFF → 拒绝");
  memcpy(Forged, Rec, sizeof(Forged));
  PutU32(Forged, RKG_HWQ_GDI_REC_BYTES - 4u, 1u);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Forged) == 0u, "伪造：只改最后 4 个字节（保留字段）→ 拒绝");
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, 0xFFFF808FC0002000ull, Rec) == 0u,
        "同一条记录交给另一个设备的执行端 → 拒绝");
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Rec) == 1u && Tab[0].Live == 0u,
        "驱动生成的记录 → 与登记相同，执行，那一格放掉（前面的伪造没有改动登记）");
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Rec) == 0u,
        "同一条记录再来一次（私有数据只读、清不了 magic）→ 登记已放掉，拒绝");

  // 环满：连续登记 64 条不执行，第 65 条覆盖最旧的一格并回 1；最旧那条随后到达被拒，其余仍然执行。
  for (i = 0u; i < RKG_HWQ_GDI_SEALS + 1u; i++) {
    PutU32(Rec, 96u + 16u, i);                       // Ops[0].Dst.left 区分各条
    Over += RkgHwqGdiSealPut(Tab, RKG_HWQ_GDI_SEALS, &Next, Dev, Rec);
  }
  Check(Over == 1u, "连续登记 65 条不执行 → 只有第 65 条覆盖了未执行的登记（回报 %u 次）", Over);
  PutU32(Rec, 96u + 16u, 0u);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Rec) == 0u, "被覆盖的最旧一条随后到达 → 拒绝");
  PutU32(Rec, 96u + 16u, 1u);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Rec) == 1u, "第 2 条仍在表里 → 执行");
  PutU32(Rec, 96u + 16u, RKG_HWQ_GDI_SEALS);
  Check(RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, Rec) == 1u, "第 65 条 → 执行");

  Check(RkgHwqGdiSealPut(Tab, RKG_HWQ_GDI_SEALS, &Next, 0ull, Rec) == 0u &&
        RkgHwqGdiSealPut(NULL, RKG_HWQ_GDI_SEALS, &Next, Dev, Rec) == 0u &&
        RkgHwqGdiSealPut(Tab, 0u, &Next, Dev, Rec) == 0u &&
        RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, 0ull, Rec) == 0u &&
        RkgHwqGdiSealClaim(Tab, RKG_HWQ_GDI_SEALS, Dev, NULL) == 0u,
        "设备为 0、表为空、格数为 0、记录为空 → 不登记、拒绝");
}

// 注入的上报判定与判死引擎的自行复位计划。开发板实测：gpudiag engine fault 1 注入之后引擎
// READY、判死原因 1，系统 29 s 后才自己判超时（整段没有 GPU_ENGINE_TIMEOUT 行），ResetHwEngine 因引擎判死
// 回失败、升级整卡复位。
void
TestInjectAndSelfReset (void)
{
  uint32_t R;

  Section("KMD-HWS-SUSP-ENG inject report and hw engine self reset");

  // 注入判定（RkgHwqInjectReportPlan，与看门狗共用 RkgHwqTimeoutPlan 的"只报 ping 超时"规则）
  Check(RkgHwqInjectReportPlan(1u, 0u, 1u, 1u) == 1u,
        "硬件调度开、注入前没判死、原因 1（开发板实测 gpudiag engine fault 1）→ 报 GPU_ENGINE_TIMEOUT");
  R = 0u;
  R += RkgHwqInjectReportPlan(1u, 0u, 2u, 1u) + RkgHwqInjectReportPlan(1u, 0u, 3u, 1u) +
       RkgHwqInjectReportPlan(1u, 0u, 4u, 1u) + RkgHwqInjectReportPlan(1u, 0u, 5u, 1u) +
       RkgHwqInjectReportPlan(1u, 0u, 6u, 1u);
  Check(R == 0u, "硬件调度开、原因 2..6（硬件 ack 类超时）→ 都不报，VidSch 的 TDR 接手");
  Check(RkgHwqInjectReportPlan(0u, 0u, 1u, 1u) == 0u, "硬件调度关（HwSchActive 0）、原因 1 → 不报");
  Check(RkgHwqInjectReportPlan(1u, 1u, 1u, 1u) == 0u, "注入前已判死（FaultedBefore 1）→ 不报，同一原因只报第一次");

  // 自行复位计划（RkgHwqResetHwSelfPlan，两条放行原因值由调用方给：ping 超时 1、CSG 应答超时 2）。这两条原因下固件都不再
  // 应答 PING 与 TERMINATE 的 ack，交单引擎复位核心只会等满两段再失败、升级整卡复位，而整卡复位之后的清理期在硬件调度下
  // 无法完成（本单 0x9F/4 的现场）；其余原因固件可能还在应答，交核心试。
  Check(RkgHwqResetHwSelfPlan(1u, 0u, 1u, 1u, 1u, 2u) == RKG_HWQ_RESETHW_SELF,
        "判死原因 1（固件 ping 超时）、引擎 READY、无整卡 TDR（开发板实测注入后的现场）→ 自行复位");
  Check(RkgHwqResetHwSelfPlan(1u, 0u, 1u, 2u, 1u, 2u) == RKG_HWQ_RESETHW_SELF,
        "判死原因 2（CSG 终止 / 应答超时，本单 3308 s 的现场）→ 同样在本 DDI 内自行复位，不再升级整卡复位");
  R = 0u;
  R += (RkgHwqResetHwSelfPlan(1u, 0u, 1u, 3u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING) +
       (RkgHwqResetHwSelfPlan(1u, 0u, 1u, 4u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING) +
       (RkgHwqResetHwSelfPlan(1u, 0u, 1u, 5u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING) +
       (RkgHwqResetHwSelfPlan(1u, 0u, 1u, 6u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING);
  Check(R == 4u, "判死原因 3..6（清缓存 / AS 命令 / CS_FATAL / MCU 页错误）→ 按现有规则交单引擎复位核心（固件可能还在应答）");
  Check(RkgHwqResetHwSelfPlan(0u, 0u, 1u, 1u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING &&
        RkgHwqResetHwSelfPlan(1u, 0u, 1u, 1u, 2u, 3u) == RKG_HWQ_RESETHW_EXISTING,
        "引擎 OFF / LOST（READY 0）→ 按现有规则（回失败交整卡复位）；判死原因不在两条放行值上（原因 1，放行值取 2 与 3）→ 也不放行");
  Check(RkgHwqResetHwSelfPlan(1u, 1u, 1u, 2u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING,
        "整卡 TDR 进行中（TdrActive 1）、判死原因 2 → 按现有规则，两个复位不叠跑");
  Check(RkgHwqResetHwSelfPlan(1u, 0u, 0u, 2u, 1u, 2u) == RKG_HWQ_RESETHW_EXISTING,
        "没判死（Faulted 0）→ 按现有规则，单引擎复位核心照常跑");
}

// 复位窗口里暂存的系统上下文提交执行还是丢弃（RkgHwqSysStalePlan）。
// 开发板实测一：同一笔提交在 ResetHwEngine 的现场表里栅栏读 4294970796、系统已提交 4294970797；复位窗口里
// 执行时栅栏已是 4294970797——系统在两者之间替它写完了栅栏。
// 开发板实测二：现场表读 4294969267、系统已提交 4294969268，窗口开始时栅栏仍落后于提交值（此时应执行：
// 系统可能还在等它）。
void
TestSysStale (void)
{
  Section("KMD-HWS-SUB-SYS stale system submit drop");

  Check(RkgHwqSysStalePlan(4294970797ull, 4294970797ull, 1u) == RKG_HWQ_SYSSTALE_DROP,
        "开发板实测：栅栏 4294970797 已到位、提交值 4294970797、复位前暂存 → 丢弃（不执行分页记录、不写值、不报）");
  Check(RkgHwqSysStalePlan(4294969267ull, 4294969268ull, 1u) == RKG_HWQ_SYSSTALE_EXEC,
        "开发板实测：栅栏 4294969267 还没到提交值 4294969268 → 执行（系统可能还在等它推进）");
  Check(RkgHwqSysStalePlan(4294970797ull, 4294970797ull, 0u) == RKG_HWQ_SYSSTALE_EXEC,
        "清理期到达（ArrivedBeforeReset 0，ResetFromTimeout 返回之后暂存）→ 照现行规则执行，值已到位也报完成");
  Check(RkgHwqSysStalePlan(4294970800ull, 4294970797ull, 1u) == RKG_HWQ_SYSSTALE_DROP,
        "栅栏已越过提交值（4294970800 > 4294970797）→ 同样丢弃（系统完成得比它更远）");
  // 值回绕：栅栏写入的比较（RkgHwqProgressAdvance）与丢弃判定都用 64 位直比、不处理回绕——系统发的进度值
  // 起点约 2^32，64 位空间内不会回绕。0xFFFFFFFFFFFFFFFF 按直比仍大于 2，判"没到位"→ 执行；两条规则一致。
  Check(RkgHwqSysStalePlan(2ull, 0xFFFFFFFFFFFFFFFFull, 1u) == RKG_HWQ_SYSSTALE_EXEC,
        "值回绕（FenceNow 2、SubmitValue 0xFFFFFFFFFFFFFFFF）：按现有栅栏比较的 64 位直比判未到位 → 执行");
  Check(RkgHwqProgressAdvance(2ull, 0xFFFFFFFFFFFFFFFFull, NULL) == 1u,
        "与写入同一比较的镜像：RkgHwqProgressAdvance 对同一对值也判可推进");
}

// 整卡复位清理期（Tdr.Active 为 1）的提交行限次与合计（RkgHwqTdrLogNote / RkgHwqTdrLogClose）。轮次用 ResetFromTimeout
// 写的 Tdr.T0 认，每轮只写前 RKG_HWQ_TDRLOG_LIMIT = 64 行，之后只计数；合计行同时是判据 A 的取证处（本轮 0 笔提交）。
void
TestTdrLog (void)
{
  RKG_HWQ_TDRLOG L;
  RKG_HWQ_TDRCNT C;
  uint32_t       i, Nth = 0u, Lines = 0u, Over = 0u, Writes = 0u, Counted = 0u;
  const uint64_t Round1 = 1234567ull;
  const uint64_t Round2 = 1234568ull;

  Section("KMD-HWS-SUB-SYS reset cleanup submission log budget");

  memset(&L, 0, sizeof(L));
  // Round1 这一轮：64 笔「当场执行 + 报出去」都写全行，序号 1..64
  for (i = 0u; i < RKG_HWQ_TDRLOG_LIMIT; i++) {
    uint32_t Note = RkgHwqTdrLogNote(&L, Round1,
                                     (1u << RKG_HWQ_TDRK_SEEN) | (1u << RKG_HWQ_TDRK_INLINE) | (1u << RKG_HWQ_TDRK_REPORT),
                                     &Nth);
    if (Note == RKG_HWQ_TDRLOG_WRITE && Nth == i + 1u) {
      Writes++;
    }
  }
  Check(Writes == 64u && L.Lines == 64u && L.Over == 0u,
        "一轮复位的前 64 笔系统提交都写全行，序号 1..64（开发板现场这一段原来只有 'D' 行，看不出报没报）");
  Check(L.Count.N[RKG_HWQ_TDRK_SEEN] == 64u && L.Count.N[RKG_HWQ_TDRK_INLINE] == 64u &&
        L.Count.N[RKG_HWQ_TDRK_REPORT] == 64u && L.Count.N[RKG_HWQ_TDRK_HELD] == 0u,
        "每一笔同时计「来到驱动」「当场执行」「报出去」三项（判据 B 看 REPORT 与 HELD 的比）");
  // 第 65 笔起只计数
  for (i = 0u; i < 3u; i++) {
    if (RkgHwqTdrLogNote(&L, Round1, (1u << RKG_HWQ_TDRK_SEEN) | (1u << RKG_HWQ_TDRK_HELD), &Nth) ==
        RKG_HWQ_TDRLOG_COUNT) {
      Counted++;
    }
  }
  Check(Counted == 3u && L.Lines == 67u && L.Over == 3u && Nth == 3u,
        "第 65 笔起返回 COUNT（不写行），超限序号从 1 起，Lines 继续计（合计行要写出总数）");
  Check(L.Count.N[RKG_HWQ_TDRK_HELD] == 3u, "超限的那几笔照样进分类计数，合计行分得出「没送出去」有几笔");
  // 收口：取出合计并清表，这一轮有过事件
  memset(&C, 0, sizeof(C));
  Check(RkgHwqTdrLogClose(&L, Round1, &C, &Lines, &Over) == 1u && Lines == 67u && Over == 3u &&
        C.N[RKG_HWQ_TDRK_SEEN] == 67u && C.N[RKG_HWQ_TDRK_REPORT] == 64u && C.N[RKG_HWQ_TDRK_HELD] == 3u,
        "RestartFromTimeout / RkgTdrAbandon：交出一轮的合计（67 笔来到驱动、64 报出去、3 没报出去），返回 1 表示本轮有过事件");
  Check(L.Lines == 0u && L.Over == 0u && L.Count.N[RKG_HWQ_TDRK_SEEN] == 0u,
        "收口之后表清空，同轮次再记一笔从序号 1 起（不会把上一轮的行数带进来）");
  Check(RkgHwqTdrLogNote(&L, Round1, (1u << RKG_HWQ_TDRK_SEEN), &Nth) == RKG_HWQ_TDRLOG_WRITE && Nth == 1u &&
        L.Lines == 1u,
        "收口之后同一轮再来一笔：序号重从 1 起");
  // 没有任何事件的一轮：返回 0，调用方按「本轮一笔都没交到驱动」写那一行（判据 A）。表里还留着上面 Round1 的一行，
  // 它不属于 Round2，不能被当成这一轮的合计。
  Check(RkgHwqTdrLogClose(&L, Round2, &C, &Lines, &Over) == 0u && Lines == 0u && Over == 0u &&
        C.N[RKG_HWQ_TDRK_SEEN] == 0u,
        "一笔都没有的一轮（Close 的轮次与表里的残留不同）：返回 0、合计留 0，合计行按「清理期没有系统提交」写——判据 A 的取证处");
  // 换轮：轮次不同先清零（上一轮收口时把代号记成了 Round2，这里换回 Round1 视为新的一轮）
  Check(RkgHwqTdrLogNote(&L, Round1, (1u << RKG_HWQ_TDRK_SEEN) | (1u << RKG_HWQ_TDRK_STAGED), &Nth) ==
        RKG_HWQ_TDRLOG_WRITE && Nth == 1u && L.Lines == 1u && L.Count.N[RKG_HWQ_TDRK_STAGED] == 1u,
        "轮次变了（新的 Tdr.T0）先清零：新的一轮从第 1 行开始，不继承上一轮的 64 行预算");
  // 空指针与未用的计数位
  Check(RkgHwqTdrLogNote(NULL, Round1, (1u << RKG_HWQ_TDRK_SEEN), &Nth) == RKG_HWQ_TDRLOG_COUNT,
        "没有表（NULL）时返回 COUNT：不写行，调用方也不会多算一行");
  Check(RkgHwqTdrLogClose(NULL, Round1, NULL, NULL, NULL) == 0u,
        "Close 的空参数（表、合计、行数、超限数都可缺）不写内存、返回 0");
  Check(RkgHwqTdrLogClose(&L, Round1, NULL, &Lines, &Over) == 1u && Lines == 1u,
        "Close 只要行数不要分类时也能收口");
}

// 栅栏内存当前值的三档含义（RkgHwqFenceState）：驱动只写系统给过的值、只增不减，所以内存里出现更大的值或全 1 都不是
// 驱动倒退写回。开发板实测（批次 20261213-0620）：系统队列栅栏 FFFFFA0F9CEC05C0 的内存值 4294996734，而驱动写过、系统
// 提交过的最大值都是 4294996598（大 136，2^32 + 29438 对 2^32 + 29302）；另一块 FFFFFA002D190200 停在
// 18446744073709551615（系统作废硬件上下文时写的哨兵），之后 5773～5776 一行都写不进。
void
TestFenceState (void)
{
  Section("KMD-HWS-SUB fence memory state: raise, ahead, saturated");

  Check(RkgHwqFenceState(4294996598ull, 4294996599ull) == RKG_HWQ_FENCE_RAISE,
        "内存 4294996598、这一笔 4294996599 → 写（内存更小）");
  Check(RkgHwqFenceState(0ull, 1ull) == RKG_HWQ_FENCE_RAISE, "空栅栏、第一笔 1 → 写");
  Check(RkgHwqFenceState(4294996734ull, 4294996598ull) == RKG_HWQ_FENCE_AHEAD,
        "开发板实测：内存 4294996734 比要写的 4294996598 大 136 → 不写，且这不是倒退");
  Check(RkgHwqFenceState(5ull, 5ull) == RKG_HWQ_FENCE_AHEAD, "内存已是 5、这一笔也是 5（重复完成）→ 不写");
  Check(RkgHwqFenceState(0xFFFFFFFFFFFFFFFFull, 5773ull) == RKG_HWQ_FENCE_SATURATED,
        "开发板实测：内存停在 18446744073709551615 → 哨兵，此后不再写（不是\"乱序\"）");
  Check(RkgHwqFenceState(0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull) == RKG_HWQ_FENCE_SATURATED,
        "全 1 对全 1 → 仍是哨兵");
  // 与写值判定同一比较：除全 1 那一档外，\"写不写\"与 RkgHwqProgressAdvance 完全一致
  Check((RkgHwqFenceState(4294996598ull, 4294996599ull) == RKG_HWQ_FENCE_RAISE) ==
        (RkgHwqProgressAdvance(4294996598ull, 4294996599ull, NULL) == 1u) &&
        (RkgHwqFenceState(4294996734ull, 4294996598ull) == RKG_HWQ_FENCE_RAISE) ==
        (RkgHwqProgressAdvance(4294996734ull, 4294996598ull, NULL) == 1u),
        "两档比较与 RkgHwqProgressAdvance 同一条（写不写不因分档改变）");
}

// 硬件队列号换主时同步对象槽的归零。同步对象的地址 0x202020（页 0x202000 的第 2 个槽，计算子队列）与旧队列的最后序号
// 41 是开发板实测；"拆掉再建同号队列"的槽内容按同样规则处理，其余内容是设想值。
void
TestSyncobjReuse (void)
{
  volatile CSF_U64 Page[8u * JS_SYNCOBJ_STRIDE / sizeof(CSF_U64)];
  uint32_t         k;

  Section("KMD-SCH-HWQ syncobj slot reuse");
  for (k = 0u; k < 8u; k++) {                            // 八个槽：seqno = 100 + 槽号，status 0
    Page[k * 2u] = 100u + k;
    Page[k * 2u + 1u] = 0u;
  }
  // 槽 2 的旧队列：完成 3 个作业（每个作业末尾的 SYNC_ADD64 加 1），随后被拆掉
  Page[4] = 0u;
  Page[4] += 1u;
  Page[4] += 1u;
  Page[4] += 1u;
  Check(JsJobDone(Page[4], 3u) && !JsJobDone(Page[4], 4u), "旧队列：同步对象 3，作业 3 已完成、作业 4 未完成");
  // 同号的新队列：软件序号从 1 起。不归零时第 1 个作业一入环就被判为完成
  Check(JsJobDone(Page[4], 1u) == 1, "不归零（改动之前）：槽里留着 3，新队列的作业 1 入环即被判为完成");
  JsSyncobjSlotReset(Page, 2u);
  Check(Page[4] == 0u && Page[5] == 0u, "归零：槽 2 的 seqno 与 status 都是 0");
  Check(!JsJobDone(Page[4], 1u), "归零之后：新队列的作业 1 入环时没有被判为完成");
  Page[4] += 1u;                                         // GPU 执行完作业 1
  Check(JsJobDone(Page[4], 1u) && !JsJobDone(Page[4], 2u), "GPU 执行完作业 1：作业 1 完成，作业 2 未完成");
  Check(Page[2] == 101u && Page[3] == 0u && Page[6] == 103u && Page[7] == 0u && Page[0] == 100u && Page[14] == 107u,
        "相邻的槽 1、3 与首尾两个槽不变");
  // [board] 旧队列终止时的现场：组终止后处理把槽写成最后序号 41、status ~0
  Page[4] = 41u;
  Page[5] = 0xFFFFFFFFull;
  Check(JsJobDone(Page[4], 1u) == 1, "[board] 槽 0x202020 留着旧队列的序号 41：不归零时新作业 1 被判为完成");
  JsSyncobjSlotReset(Page, 2u);
  Check(Page[4] == 0u && Page[5] == 0u && !JsJobDone(Page[4], 1u), "[board] 归零之后 seqno 0、status 0，作业 1 未完成");
  Check(JS_SYNCOBJ_STRIDE == 16u && 0x202020ull - 0x202000ull == 2u * JS_SYNCOBJ_STRIDE, "[board] 0x202020 是页内第 2 个槽");
}

// 提交的命令流地址只占 MOV48 的 48 位立即数（JsStreamRangeOk、JsPrepare 的掩码）。流 0x1E4080000 + 544、同步对象
// 0x202020 与 CSIF 96/4/8 是开发板实测（与上面"64 KiB 环第二页"一组取的是同一笔作业）；高 16 位不为 0 的地址与
// 贴着 2^48 的地址是设想值，开发板上的用户态驱动没有发过。
void
TestStreamRange (void)
{
  JS_PARAMS P;
  CSF_U64   Good[JS_INSTRS_PER_JOB];
  CSF_U64   Bad[JS_INSTRS_PER_JOB];
  CSF_U32   i;
  int       Same = 1;

  Section("KMD-SCH-RING-JSEQ stream address range");
  memset(&P, 0, sizeof(P));
  Check(JsStreamRangeOk(0x1E4080000ull, 544ull) == 1, "[board] 流 0x1E4080000 + 544：在 48 位地址空间内");
  Check(JsStreamRangeOk(0ull, 0ull) == 1, "空流（地址 0、长度 0）：通过，空流另由 F_EMPTY_SYNC 一条核");
  Check(JsStreamRangeOk(0xFFFFFFFFFFC0ull, 0x40ull) == 1, "末尾恰好到 2^48：通过");
  Check(JsStreamRangeOk(0xFFFFFFFFFFC0ull, 0x48ull) == 0, "末尾越过 2^48：拒绝");
  Check(JsStreamRangeOk(0x1000000000000ull, 8ull) == 0, "地址第 48 位为 1（落在寄存器号上）：拒绝");
  Check(JsStreamRangeOk(0x15000001E4080000ull, 544ull) == 0, "地址最高字节 0x15（STORE_MULTIPLE 的操作码）：拒绝");
  Check(JsStreamRangeOk(0xFFFFFFFFFFFFFFC0ull, 0x80ull) == 0, "地址加长度回绕 64 位：拒绝");
  // JsPrepare 的防线：即使这样的地址到了写环处，高 16 位也不进指令
  Check(JsParamsFromCsif(&P, 96u, 4u, 8u) == JS_OK && P.AddrReg == 92u && P.ValReg == 94u && P.WaitAllMask == 0xFFu,
        "[board] CSIF 96/4/8：地址寄存器 92、值寄存器 94、等待掩码 0xFF");
  P.SyncAddr = 0x202020ull;
  P.CsStart = 0x1E4080000ull;
  P.CsSize = 544ull;
  P.LatestFlush = 0u;
  (void)JsPrepare(&P, Good);
  P.SyncAddr = 0x3300000000202020ull;
  P.CsStart = 0x15000001E4080000ull;
  P.CsSize = 0x700000000ull + 544ull;
  (void)JsPrepare(&P, Bad);
  for (i = 0; i < JS_INSTRS_PER_JOB; i++) {
    Same = Same && (Good[i] == Bad[i]);
  }
  Check(Same, "CsStart、SyncAddr 高 16 位与 CsSize 高 32 位不为 0：16 条指令与干净入参逐条相同");
  Check((Good[2] >> 56) == JS_OP_MOV48 && ((Good[2] >> 48) & 0xFFu) == 92u && (Good[2] & JS_VA_MASK) == 0x1E4080000ull,
        "[board] 第 3 条是 MOV48 r92, 0x1E4080000（操作码与寄存器号没有被地址改动）");
}

// 调度线程一轮的停顿判定（hwq.h 的 RkgSchedStallPlan）：超过 RKG_SCHED_STALL_MS 的一轮写一行，含起床原因与卡住的步骤。
// 输入取开发板实测那一轮的换算值：OpenCL Math 组写穿落盘时调度线程停了约 3.3 s，12 s 一次的看门狗 ping 晚 1.7 s、
// 抢占请求晚 1.2 s 才处理，系统随后按超时复位引擎、终止该组。其余时长与回路都是设想值。
void
TestSchedStall (void)
{
  const uint64_t       S = 10000000ull;              // 1 s（100 ns 单位）
  RKG_SCHED_STALL_IN   In;
  RKG_SCHED_STALL_PLAN P;

  Section("KMD-SCH-SLOT sched thread stall timing");

  memset(&In, 0, sizeof(In));
  In.LimitTicks = (uint64_t)RKG_SCHED_STALL_MS * 10000u;
  In.LogPeriodTicks = (uint64_t)RKG_SCHED_STALL_LOG_MS * 10000u;
  In.WakeDue = 1000ull * S;
  In.WokeAt = In.WakeDue;                            // 按时醒来：迟到为 0

  // 1. [board] 写穿落盘的那一轮：3.3 s 从醒来到轮末落盘返回。
  In.Now = In.WokeAt + 33ull * S / 10ull;
  Check(RkgSchedStallPlan(&In, &P) == 1u && P.Slow == 1u && P.Log == 1u && P.ElapsedTicks == 33000000ull && P.LateTicks == 0ull,
        "[board] a round of 3.3 s (the write-through persist): one line, the wake itself was on time (late %llu us)",
        P.LateTicks / 10u);

  // 2. 上限之下不写、不计数；恰好到上限算慢轮。
  In.Now = In.WokeAt + 4000000ull;
  Check(RkgSchedStallPlan(&In, &P) == 0u && P.Slow == 0u && P.Log == 0u && P.ElapsedTicks == 4000000ull,
        "400 ms into the round: below the %u ms limit, no line, not counted", RKG_SCHED_STALL_MS);
  In.Now = In.WokeAt + In.LimitTicks;
  Check(RkgSchedStallPlan(&In, &P) == 1u && P.Slow == 1u && P.Log == 1u,
        "exactly at the %u ms limit: a slow round, one line", RKG_SCHED_STALL_MS);

  // 3. 限速：同量级的慢轮 1 s 后只计数不写行，10 s 后再写；更长的一轮（新纪录）不受限速。
  In.Now = In.WokeAt + 33ull * S / 10ull;
  In.RecordTicks = 33000000ull;
  In.LastLogAt = In.Now - S;
  Check(RkgSchedStallPlan(&In, &P) == 0u && P.Slow == 1u && P.Log == 0u,
        "the same 3.3 s one second later: counted as slow, no second line");
  In.LastLogAt = In.Now - 10ull * S;
  Check(RkgSchedStallPlan(&In, &P) == 1u && P.Log == 1u,
        "ten seconds later at the same size: one line (%u ms rate limit)", RKG_SCHED_STALL_LOG_MS);
  In.LastLogAt = In.Now - S;
  In.Now = In.WokeAt + 40ull * S / 10ull;            // 4 s：比写过的最长一轮更久
  Check(RkgSchedStallPlan(&In, &P) == 1u && P.Log == 1u && P.ElapsedTicks == 40000000ull,
        "a longer round (4 s) one second later: still one line (new record, not held by the rate limit)");

  // 4. [board] 醒来迟了 1.7 s、这一轮本身只有 100 ms：迟到的差值进 LateTicks，这一轮不算慢轮。
  In.RecordTicks = 0ull;
  In.LastLogAt = 0ull;
  In.WokeAt = In.WakeDue + 17000000ull;
  In.Now = In.WokeAt + 1000000ull;
  Check(RkgSchedStallPlan(&In, &P) == 0u && P.Slow == 0u && P.LateTicks == 17000000ull && P.ElapsedTicks == 1000000ull,
        "[board] the wake 1.7 s late with a 100 ms round: the delay is in late (%llu us), the round is not slow",
        P.LateTicks / 10u);

  // 5. 时钟读数早于醒来、没有输入、没有输出：都不写行，输出结构清零。
  In.Now = In.WokeAt - 1ull;
  Check(RkgSchedStallPlan(&In, &P) == 0u && P.Slow == 0u && P.ElapsedTicks == 0ull,
        "a clock reading before the wake: nothing");
  memset(&P, 0xFF, sizeof(P));
  Check(RkgSchedStallPlan(NULL, &P) == 0u && P.Slow == 0u && P.Log == 0u && P.ElapsedTicks == 0ull && P.LateTicks == 0ull,
        "no input: nothing, with a cleared plan");
  Check(RkgSchedStallPlan(&In, NULL) == 0u, "no output: the judgement still runs");
}

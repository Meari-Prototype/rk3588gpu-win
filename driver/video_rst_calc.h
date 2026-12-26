// video_rst_calc.h：视频单元的超时、复位与页错误（VID-ENG-RST、VID-MMU-PF，原在 video_calc.h，S5-11 按节原样搬出）——作业超时、
//   硬件超时（0x380 的 bit5）的归属读数、reg032 的下限钳制、引擎号（RkgVidMcoreMaster/MasterOf）与两引擎节点的复位
//   与清队列（RkgVidJobTimedOut～RkgVidPfWalkJudgeVsi）。
//   只计算、不访问硬件；自足：只包含用到的叶子头与前置主题头，可以单独包含。驱动与主机单测照旧经 video_calc.h 取得。
// 文档：VID-ENG-RST、VID-MMU-PF、VID-ENG-MCORE
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu_wddm.h"  // RKGPU_W_STATIC_ASSERT、RKG_VID_REG_ENTRY
#include "video_seq_calc.h"  // 定宽整数（内核态在这里 typedef，用户态经 <stdint.h>）
#include "rk_iommu_v2.h"     // RKG_VID_MMU_ENT_FLAGS、RKG_VID_MMU_ENT_READ、RKG_VID_MMU_ENT_VALID、RKG_VID_MMU_ENT_WRITE 等
#include "video_vsi_calc.h"  // RKG_VID_VSI_DTE_VALID、RKG_VID_VSI_PTE_VALID、RKG_VID_VSI_PTE_WRITE、RKG_VID_VSI_SLOT 等
#include "vid_ids.h"         // RKG_VID_ENGINE_AV1、RKG_VID_ENGINE_COUNT、RKG_VID_ENGINE_IEP2、RKG_VID_ENGINE_JPEGD 等
#include "video_life_calc.h" // 主题 life：RKG_VID_IRQ_KIND_COUNT、RKG_VID_IRQ_KIND_PAGE_RD、RKG_VID_IRQ_KIND_PAGE_WR
#include "video_job_calc.h"  // 主题 job：RKG_VID_JOB_FAIL、RKG_VID_JOB_STEP、RKG_VID_JOB_ST_WRITE、RKG_VID_JOB_TIMEOUT 等
#include "video_shad_calc.h" // 主题 shad：RKG_VID_SHAD_DESC_PA、RKG_VID_SHAD_DESC_TYPE、RKG_VID_SHAD_DIR_SHIFT、RKG_VID_SHAD_PAGE_SHIFT 等

// ---- 超时、复位与页错误（VID-ENG-RST、VID-MMU-PF） ---------------------------------------------------------------------
// 按 docs\video\engine\engine-reset\{design,reference}.md 与 docs\video\iommu\page-faults\{design,reference}.md：
//   每作业一个软件看门狗（只看启动时刻）、复位按固定顺序执行、复位期间不接受新作业、页错误归属到正在执行的作业。
//   本段只算：不写寄存器、不写日志、不计数、不分配内存，也不碰定时器与工作项（它们在 vdec.c）。

// 系统的 TDR 窗口：dxgkrnl 的 TdrDelay 缺省是 2 秒（HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers，客户端
//   与工作站同值）。它一旦先到，视频节点就被系统当作整卡挂死：系统复位、提交它的设备被置为出错，之后的 D3DKMT
//   调用读到 0x887a0005（DEVICE_REMOVED）。**驱动的每作业预算与单元看门狗都必须早于它**，因此把它写成独立常量，
//   由下面的静态断言与宿主单测守住 floor < 预算 < TDR 这个次序（VID-D12V-QUE）。
#define RKG_VID_JOB_TDR_US   (2ull * 1000ull * 1000ull)

// 每作业的超时（软件看门狗）：从启动位写完之后起算的微秒数。一帧 8K 的解码在 600 MHz 下约 10 ms 到 30 ms，1.2 秒
//   仍给出两个数量级以上的余量（engine-reset/design.md 的设计选择表按 2 秒写的余量，改短不减这一条）。
//   取 TDR 的 60%：留给定时器 DPC、复位工作项与清队列 0.8 秒的调度余量。原值是 2 秒、与 TDR 的缺省值同窗——板上
//   VID-D12V-QUE 的坏帧跑满 2.03 秒（reg032 的下限钳到 2 秒预算）之后，软件定时器与 TDR 抢同一个时刻，某一轮整卡
//   复位把设备移除了。预算必须严格小于 TDR，不能改成"相等、靠先后次序"。
#define RKG_VID_JOB_TIMEOUT_US   (1200000ull)

RKGPU_W_STATIC_ASSERT(RKG_VID_JOB_TIMEOUT_US < RKG_VID_JOB_TDR_US,
                      "the per-job software budget must stay inside the TDR window");

// 同一个预算折成 KeSetTimer 的相对时间单位：100 ns。1 µs = 10 个 100 ns，因此是微秒乘 10（不是除 10）：
//   1.2 s = 1200000 µs × 10 = 12000000。与 GPU 看门狗的写法同源：12 s 是 -10000LL * Ms（reset.c 的 RkgWatchdogStart）。
#define RKG_VID_JOB_TIMEOUT_100NS  (RKG_VID_JOB_TIMEOUT_US * 10ull)

// 一个作业是否超时：T0 是启动时刻、NowUs 是当前时刻，两者都取 GpuNowUs() 的微秒数。
//   仅比 T0：不读 0x380 的待处理位、不看中断。T0 为 0（作业尚未启动）时不超时——队列里排着但未启动的作业没有在运行，
//   复位它没有意义；NowUs 不大于 T0（时钟读数的次序被抢过一次）时也不超时。
//   返回 1 = 超过 RKG_VID_JOB_TIMEOUT_US。
static __inline uint32_t
RkgVidJobTimedOut (uint64_t T0, uint64_t NowUs)
{
  if (T0 == 0ull || NowUs <= T0) {
    return 0u;
  }
  return ((NowUs - T0) >= RKG_VID_JOB_TIMEOUT_US) ? 1u : 0u;
}

// 定时器早于预算到期时还差多少微秒（vid_reset.c 的 vidRstDpc 按它重新布置）：返回 0 = 已经超时或不该再布置（T0 为 0），
//   否则是剩余的微秒数。时钟读数的次序被抢过一次（NowUs 不大于 T0）时回整个预算。定时器的到期时刻由系统的时钟粒度
//   取整，可能早于布置时的预算，这时不重新布置，作业就失去了驱动侧的超时。剩余不足 1 ms 时按 1 ms 布置：更短的相对
//   时间同样按时钟粒度取整，只会让定时器连续早到几次
#define RKG_VID_JOB_REARM_MIN_US  1000ull

static __inline uint64_t
RkgVidJobTimeoutLeftUs (uint64_t T0, uint64_t NowUs)
{
  if (T0 == 0ull) {
    return 0ull;
  }
  if (NowUs <= T0) {
    return RKG_VID_JOB_TIMEOUT_US;
  }
  if ((NowUs - T0) >= RKG_VID_JOB_TIMEOUT_US) {
    return 0ull;
  }
  return ((RKG_VID_JOB_TIMEOUT_US - (NowUs - T0)) < RKG_VID_JOB_REARM_MIN_US) ? RKG_VID_JOB_REARM_MIN_US :
         (RKG_VID_JOB_TIMEOUT_US - (NowUs - T0));
}

// ---- 硬件超时（0x380 的 bit5）的归属读数（VID-ENG-RST） ------------------------------------------------
//   与上面的软件预算分开的一档：这一档不是驱动判的，是单元自己把 0x380 的 bit5（RKG_VID_JOB_ST_TIMEOUT）置起来
//   结束作业。阈值是 reg032（公共段 0x080），**内核不写它**——它在调用方给的写表里
//   [参考: docs\video\decode-regs\common\reference.md 第 1 节的 vdpu381_timeout_threshold，四档 0x00EFFFFF～0xFFFFFFFF]，
//   因此"驱动没等够"与"单元没回"只能靠三个数分开，判据是下面的 RkgVidJobTmoVerdict：实测从启动位写完之后到读到
//   bit5 的微秒数、写表里 reg032 的取值、以及本引擎自 start device 起来完成过多少作业。
//   这几个读数全部来自已经在手里的东西（J->T0、写表副本 Priv、E->VidJobDone），这里只判，不写寄存器、不改行为。
#define RKG_VID_JOB_REG_TIMEOUT        0x080u           // reg032：解码核硬件超时的阈值，单元 1、2 公共段的最后一格
#define RKG_VID_JOB_TMO_NO_THRESHOLD   0xFFFFFFFFu      // 写表里没有 reg032：阈值是单元的复位值，不是调用方给的
#define RKG_VID_JOB_TMO_LATE      0u   // 实测已到软件预算（RKG_VID_JOB_TIMEOUT_US）：软件的定时器本该先结束它
#define RKG_VID_JOB_TMO_NOWATCH   1u   // 写表里没有 reg032
#define RKG_VID_JOB_TMO_COLD      2u   // 本次上电以来这个引擎一帧都没有完成过
#define RKG_VID_JOB_TMO_STALLED   3u   // 之前完成过作业，这一帧停在硬件侧
#define RKG_VID_JOB_TMO_COUNT     4u

// 硬件超时这一档的归属判定。ElapsedUs 是启动位写完之后到读到 bit5 的实测微秒（拿不到时传 0）、Reg032 是写表里
//   reg032 的值（没有这一条时传 RKG_VID_JOB_TMO_NO_THRESHOLD）、Done 是本引擎自 start device 起完成的作业数。
//   次序即优先次序：软件预算先到 → 写表没给阈值 → 引擎根本没跑起来 → 核停在硬件侧。LATE 说明驱动的每作业定时器
//   没有布置或没有生效，与单元无关；NOWATCH 说明超时阈值不是应用给的，不能用"阈值太小"解释；COLD 说明这一次上电
//   之后核一帧都没完成过，先查上电与写表；STALLED 是核在跑得动的前提下停在这一帧里，方向在码流与访存一侧。
//   单元自己的看门狗（reg032 的钳后值，见下面的下限）按点在 RKG_VID_JOB_TMO_FLOOR_US（1.0 s），比软件预算早 0.2 s、
//   比 TDR 早 1 s，因此"看门狗准时到"落在 COLD/STALLED，只有定时器没生效才会出现 LATE（VID-D12V-QUE）。
static __inline uint32_t
RkgVidJobTmoVerdict (uint64_t ElapsedUs, uint32_t Reg032, uint32_t Done)
{
  if (ElapsedUs >= RKG_VID_JOB_TIMEOUT_US) {
    return RKG_VID_JOB_TMO_LATE;
  }
  if (Reg032 == RKG_VID_JOB_TMO_NO_THRESHOLD) {
    return RKG_VID_JOB_TMO_NOWATCH;
  }
  return (Done == 0u) ? RKG_VID_JOB_TMO_COLD : RKG_VID_JOB_TMO_STALLED;
}

// 上面四个判定的短名（读数行里写它）。未知码写 "?"
static __inline const char *
RkgVidJobTmoName (uint32_t Kind)
{
  switch (Kind) {
  case RKG_VID_JOB_TMO_LATE:    return "late (the software budget should have ended it first)";
  case RKG_VID_JOB_TMO_NOWATCH: return "no threshold (the write table carries no reg032)";
  case RKG_VID_JOB_TMO_COLD:    return "cold (no job has completed on this engine since the start device)";
  case RKG_VID_JOB_TMO_STALLED: return "stalled (the engine completed jobs before this one)";
  default:                      return "?";
  }
}

// 在调用方的写表里找一条寄存器（按字节偏移）：返回 1 = 找到并把值写进 *Val（Val 可省），0 = 没有这一条。
//   Ent 为 NULL 或 Count 为 0 时返回 0。同一偏移出现多条时取最后一条（写表按次序写，后写的覆盖先写的），与
//   RkgVidJobStartValue 的取法一致。任意 IRQL 无锁纯函数，只读条目数组
static __inline uint32_t
RkgVidWtabValue (const RKG_VID_REG_ENTRY *Ent, uint32_t Count, uint32_t Off, uint32_t *Val)
{
  uint32_t I = Count;

  if (Ent == NULL) {
    return 0u;
  }
  while (I != 0u) {
    I--;
    if ((uint32_t)Ent[I].Reg == Off) {
      if (Val != NULL) {
        *Val = Ent[I].Value;
      }
      return 1u;
    }
  }
  return 0u;
}

// 由实测微秒与 reg032 反推解码核的时钟（MHz = 阈值周期数 ÷ 实测微秒）：超过 0 说明超时位是"到点"置起来的——
//   计数从启动位写完之后起算，实测正好等于 reg032 个核周期；各行给出同一个数（开发板上是 590）才说明阈值确实是
//   核周期数。ElapsedUs 为 0、Reg032 为 RKG_VID_JOB_TMO_NO_THRESHOLD 或 0、或商不在 1～65535 之间时返回 0
//   （推不出来：不判，也不写一个假的数）。任意 IRQL 无锁纯函数
#define RKG_VID_JOB_TMO_CLK_MAX_MHZ  65535u
static __inline uint32_t
RkgVidJobTmoClockMhz (uint64_t ElapsedUs, uint32_t Reg032)
{
  uint64_t Mhz;

  if ((ElapsedUs == 0ull) || (Reg032 == 0u) || (Reg032 == RKG_VID_JOB_TMO_NO_THRESHOLD)) {
    return 0u;
  }
  Mhz = (uint64_t)Reg032 / ElapsedUs;
  return (Mhz == 0ull || Mhz > (uint64_t)RKG_VID_JOB_TMO_CLK_MAX_MHZ) ? 0u : (uint32_t)Mhz;
}

// ---- reg032 的下限钳制（下限的取值按 VID-D12V-QUE 改）---------------------------------------------------
//   reg032 是调用方的写表给的，内核原本一个字节都不改，于是这一格同时是"一帧最多能跑多久"：单元到点就把
//   0x380 的 bit5 置起来结束作业，驱动只看到硬件超时。开发板实测的 21 条硬件超时里，四档中的前两档
//   （0x00EFFFFF = 26.2 ms、0x02CFFFFF = 78.6 ms，600 MHz 折算）各占 12 与 9 条，实测 µs 各自恰好贴着阈值
//   （26545～26950、79962～81704），同期 183 个完成作业最慢 14545 µs——阈值确实"到点"，但两档都短于驱动自己的
//   每作业上限：合法而慢的一帧在上限之前就被单元掐断，驱动无从分辨"核停了"与"阈值太小"。因此对低于下限的取值
//   不采用、改用下限。
//   单位与 reg032 相同：计数时钟的周期数。主线用 AXI 时钟把这一格折成时间（rkvdec.c 的 rkvdec_schedule_watchdog：
//   watchdog = 2 × Threshold ÷ axi_rate），可见它是 AXI 周期的计数；板上 21 条反推的时钟是 577～592 MHz，故取
//   600 MHz 折算下限。高于下限的取值照用：四档里的第四档（0xFFFFFFFF ≈ 7.2 s）比预算长，调用方要看门狗看得更松
//   时不替它缩短——这一档由驱动的软件看门狗在 1.2 s 收尾，不会落进 TDR。
//   **下限必须严格小于软件预算，不能等于它**（VID-D12V-QUE）：下限曾经取的就是 RKG_VID_JOB_TIMEOUT_US（2 秒，
//   1.2e9 个周期 ≈ 2.03 s），理由曾是"让驱动的每作业定时器先到、硬件这一档只作兜底"。这条理由在板上不成立：坏帧
//   跑满 2.03 s 恰好落在 TDR（2 s）窗口内，软件定时器与 TDR 在同一个时刻到，某一轮系统按整卡挂死复位、设备被移除。
//   坏帧应当由单元自己的看门狗在 TDR 与软件预算**之前**结束并报 Status = 3（RKG_VID_JOB_TIMEOUT），驱动只复位出
//   超时的那个引擎、后续帧照常启动。因此下限取 1.0 s：在板上反推的 577～592 MHz 下是 1.01～1.04 s，比 1.2 s 的
//   软件预算早 0.16 s 以上、比 TDR 早近 1 s；它不是预算的替代品，只是"太短的阈值"的下界。
#define RKG_VID_JOB_TMO_AXI_MHZ    600u            // reg032 的计数时钟（主线按 AXI 时钟折算；板上反推 577～592 MHz）
#define RKG_VID_JOB_TMO_FLOOR_US   1000000u        // 下限的时长：1.0 s，严格小于 RKG_VID_JOB_TIMEOUT_US
#define RKG_VID_JOB_TMO_FLOOR_MAX  0xFFFFFFFFu     // 折算结果的上界：reg032 是 32 位

// 次序是硬约束：下限 → 软件预算 → TDR。审阅与宿主单测都按这三个刻度判（floor < 预算 < TDR）
RKGPU_W_STATIC_ASSERT((RKG_VID_JOB_TMO_FLOOR_US < RKG_VID_JOB_TIMEOUT_US) &&
                      (RKG_VID_JOB_TIMEOUT_US < RKG_VID_JOB_TDR_US),
                      "the reg032 floor must be shorter than the per-job budget, which must be shorter than TDR");

// 下限本身：下限时长折算成 reg032 的计数。微秒 × MHz 就是周期数（1 s = 1e6 us，× 600 = 6e8，32 位放得下），
//   不必再除 1e6。无参、任意 IRQL
static __inline uint32_t
RkgVidJobTmoFloor (void)
{
  uint64_t Cycles = (uint64_t)RKG_VID_JOB_TMO_FLOOR_US * (uint64_t)RKG_VID_JOB_TMO_AXI_MHZ;

  return (Cycles > (uint64_t)RKG_VID_JOB_TMO_FLOOR_MAX) ? RKG_VID_JOB_TMO_FLOOR_MAX : (uint32_t)Cycles;
}

// 实际写进 reg032 的值。Have 为 1 且调用方给的 Caller 不低于下限时照用；Have 为 0（写表里没有这一格）或
//   Caller 低于下限时用下限。返回 1 = 钳过（写的不是调用方给的那个数），0 = 照用。
//   Caller 为 RKG_VID_JOB_TMO_NO_THRESHOLD 时不必先判：它大于下限，只有 Have 为 0 才走到下限这一支。
//   Have 为 0 也算钳过——这一格不由调用方决定（不补写的话它会留着上一个作业的值，那可能正是被钳掉的小阈值），
//   于是"调用方给的值 / 实际用的值"一行里的两个数总能对上。任意 IRQL 无锁纯函数
static __inline uint32_t
RkgVidJobTmoClamp (uint32_t Caller, uint32_t Have, uint32_t *Use)
{
  uint32_t Floor = RkgVidJobTmoFloor();
  uint32_t Val = ((Have == 0u) || (Caller < Floor)) ? Floor : Caller;

  if (Use != NULL) {
    *Use = Val;
  }
  return (Val == Caller) ? 0u : 1u;
}

// 逐笔写之前对 reg032 这一笔的取值：本笔就是那格（窗口偏移 = 用户段前缀 + 0x080）时换成钳过的值 Use，其余原样返回
//   St->Val。Clamp 为 0（本单元没有这一格的含义，或这一笔不由写表给）时一律原样。屏障、跳过、启动位与别的条目都不动，
//   笔数、笔序与其余偏移因此一个字都不变。任意 IRQL 无锁纯函数
static __inline uint32_t
RkgVidJobTmoStepVal (const RKG_VID_JOB_STEP *St, uint32_t UserBase, uint32_t Clamp, uint32_t Use)
{
  if ((Clamp != 0u) && (St->Kind == RKG_VID_JOB_ST_WRITE) && (St->Off == (UserBase + RKG_VID_JOB_REG_TIMEOUT))) {
    return Use;
  }
  return St->Val;
}

// "调用方给的值 / 实际用的值"一行的正文（启动作业处与硬件超时的归属读数各写一次；行首由调用者加）。两个数各自
//   独立写：Have 为 0 时调用方那一栏写 none（写表里没有这一格，值不是应用给的），实际用的那一栏永远是写进窗口的
//   那个数；末段一句话说明是抬到下限、补写下限还是照用。写进 Buf（Cap 个字符，含结尾 0），返回正文长度；
//   0 = 缓冲放不下或给的是空缓冲（此时 Buf 是空串）。任意 IRQL 无锁纯函数，只用 RkgVidTxtStr/RkgVidTxtNum
#define RKG_VID_JOB_TMO_TXT_MAX  224u
static __inline uint32_t
RkgVidJobTmoText (uint32_t Caller, uint32_t Have, uint32_t Use, char *Buf, uint32_t Cap)
{
  uint32_t Floor = RkgVidJobTmoFloor();
  uint32_t At = 0u;

  if ((Buf == NULL) || (Cap == 0u)) {
    return 0u;
  }
  Buf[0] = '\0';
  At = RkgVidTxtStr(Buf, Cap, At, "caller ");
  if (Have == 0u) {
    At = RkgVidTxtStr(Buf, Cap, At, "none (the write table carries no reg032)");
  } else {
    At = RkgVidTxtStr(Buf, Cap, At, "0x");
    At = RkgVidTxtNum(Buf, Cap, At, Caller, 16u, 8u);
  }
  At = RkgVidTxtStr(Buf, Cap, At, " / used 0x");
  At = RkgVidTxtNum(Buf, Cap, At, Use, 16u, 8u);
  At = RkgVidTxtStr(Buf, Cap, At, ", floor 0x");
  At = RkgVidTxtNum(Buf, Cap, At, Floor, 16u, 8u);
  if (Have == 0u) {
    At = RkgVidTxtStr(Buf, Cap, At, ": the floor is written instead (no threshold in the table, so the floor bounds "
                                    "the unit's watchdog)");
  } else if (Caller < Floor) {
    At = RkgVidTxtStr(Buf, Cap, At, ": raised to the floor (the caller's threshold is shorter than the floor, which "
                                    "is already shorter than the driver's per-job budget)");
  } else {
    At = RkgVidTxtStr(Buf, Cap, At, ": kept (at or above the floor)");
  }
  if ((At == 0u) || (At + 1u >= Cap)) {
    Buf[0] = '\0';                                 /* 放不下：当没写，调用者不据此判定 */
    return 0u;
  }
  Buf[At] = '\0';                                  /* RkgVidTxtStr 只追加字符：结尾 0 在这里补，复用缓冲时不带出上一次的尾巴 */
  return At;
}

// 复位要做哪几步。输入是软复位的结果与"允许硬复位"（视频引擎的复位恒传 1）。
//   Soft 恒为 1：软复位先让解码核停下，之后的硬复位不会截断解码核正在发出的访存。Hard 在允许时恒为 1，与软复位
//   成败无关：软复位只写解码核的两个寄存器，不动两组 IOMMU；作业出错或页错误之后 IOMMU 可能停在页错误或停顿
//   状态，只有硬复位（复位线覆盖整个单元，含两组 IOMMU）并重新打开分页才能把它带回初始状态。开发板实测：一次页
//   错误之后连做七次软复位，之后每个作业都以 0x380 = 0x23（硬件超时）结束，IOMMU 不再报任何中断。厂商驱动每次复位
//   之后同样重新初始化 IOMMU [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:712-719]。
//   Fail 为 1 表示软复位没有完成；这时硬复位是唯一的退路，Hard 为 0（不允许）时直接把视频标为失效。
typedef struct _RKG_VID_RESET_PLAN {
  uint32_t Soft;     // 1 = 做软复位
  uint32_t Hard;     // 1 = 软复位之后做硬复位并重新打开两组分页
  uint32_t Fail;     // 1 = 软复位没有完成
} RKG_VID_RESET_PLAN;

static __inline RKG_VID_RESET_PLAN
RkgVidResetPlan (uint32_t SoftOk, uint32_t HardAllowed)
{
  RKG_VID_RESET_PLAN P;

  P.Soft = 1u;
  P.Fail = (SoftOk == 0u) ? 1u : 0u;
  P.Hard = (HardAllowed != 0u) ? 1u : 0u;
  return P;
}

// vdec1 的复位要做哪几步（复位入口 RkgVidVdec1Reset 按它决定是否拉 CRU 复位线；Hard 在这里指 CRU 复位）。输入是软复位
//   的结果与复位的用途：
//   - 上电链与探测模式 2（RKG_VID_VDEC1_RST_UP）：单元刚上电，软复位完成即可；等不到就绪位时 CRU 复位是退路。
//   - 引擎复位体（RKG_VID_VDEC1_RST_ERROR，页错误、错误位与超时之后）：软复位之后一律拉 CRU 复位线，与 vdec0 的软复位
//     加硬复位同一做法。厂商驱动在 RK3588 上每次复位都走 CRU 复位（经固件），双核调度时先软复位、再 CRU 复位
//     [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1839-1859]
//     [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1487-1503、:1591-1597]。开发板
//     实测：页错误之后只做软复位时，就绪位仍然置起（0x380 读到 0x00000202），但之后 vdec1 上的第一个作业在 26.7 ms 时以
//     0x380 = 0x00000023（硬件超时）结束，一个像素都没有写出；vdec0 软复位加硬复位之后的作业都正常完成。
//   用途取未定义的值时按引擎复位体处理：多做一次 CRU 复位不会让单元停在错误状态。Fail 为 1 表示软复位没有完成。
#define RKG_VID_VDEC1_RST_UP     0u   // 上电链与探测模式 2
#define RKG_VID_VDEC1_RST_ERROR  1u   // 引擎复位体（页错误、错误位与超时之后）

#define RKG_VID_VDEC1_DONE_SOFT  1u   // 复位入口的出参：软复位完成
#define RKG_VID_VDEC1_DONE_CRU   2u   // 复位入口的出参：CRU 复位完成

static __inline RKG_VID_RESET_PLAN
RkgVidVdec1ResetPlan (uint32_t SoftOk, uint32_t Mode)
{
  RKG_VID_RESET_PLAN P;

  P.Soft = 1u;
  P.Fail = (SoftOk == 0u) ? 1u : 0u;
  P.Hard = ((Mode != RKG_VID_VDEC1_RST_UP) || (SoftOk == 0u)) ? 1u : 0u;
  return P;
}

// 一次复位执行的动作，按顺序。三个视频引擎是同一张清单：第 1 步在复位之前，第 2 步动硬件，之后的几步只在复位成功
//   之后做。第 2、3 步做什么由引擎描述给出（vid_reset.c 的复位体按它执行）：单元复位是 vdec0 的软复位加硬复位并重新打开两组分页、AV1 的
//   复位表加 swreg0 核对与 VSI 分页的关闭再打开、编码核 0 的软复位（等不到 0x02C 的 bit2 时 CRU 复位）加两组分页的
//   重新打开；屏蔽补写只有 vdec0 有（编码核的复位自己补写两组 INT_MASK，AV1 的 VSI 没有屏蔽寄存器），没有时是空操作。
#define RKG_VID_RST_ACT_QUEUE    0u   // 停队列：清空队列，队首起连续的那一段补报完成
#define RKG_VID_RST_ACT_UNIT     1u   // 本引擎的单元复位（引擎描述的 UnitReset）
#define RKG_VID_RST_ACT_MASK     2u   // 补写本引擎 IOMMU 的 INT_MASK（引擎描述的 MaskOn；没有时跳过）
#define RKG_VID_RST_ACT_SHAD     3u   // 还本引擎扣住的影子页表：单元已经停下
#define RKG_VID_RST_ACT_UNBLOCK  4u   // 清"等复位"：故障作业已经上报并出队
#define RKG_VID_RST_ACT_PUMP     5u   // 推队列：下一个作业开始执行
#define RKG_VID_RST_ACT_TOTAL    6u   // 动作数（三个引擎相同）
#define RKG_VID_RST_ACT_SLOTS    6u   // 动作数组的容量

// 为什么要复位。整卡复位与慢复位不改动作的次序，只改日志与"要不要上报页错误"。
#define RKG_VID_RST_WHY_TIMEOUT  0u   // 作业超过软件预算（RKG_VID_JOB_TIMEOUT_US，1.2 s）没有完成
#define RKG_VID_RST_WHY_FAULT    1u   // 作业遇到 IOMMU 页错误或总线错
#define RKG_VID_RST_WHY_SYSTEM   2u   // 系统的单引擎复位（ResetEngine）
#define RKG_VID_RST_WHY_ADAPTER  3u   // 整卡复位（TDR 的 ResetFromTimeout）
#define RKG_VID_RST_WHY_SLOW     4u   // 慢复位（原因 7，诊断与验收用）
#define RKG_VID_RST_WHY_ERROR    5u   // 解码核置起错误位或硬件超时位（0x380 的 bit3、4、5、7），作业已按失败上报
#define RKG_VID_RST_WHY_PURGE    6u   // 进程销毁清掉了正在执行的队首：单元可能还在按那张影子目录访存，复位之后才能放开队列
#define RKG_VID_RST_WHY_COUNT    7u

typedef struct _RKG_VID_RST_RUN {
  uint32_t Steps;                       // 动作个数（引擎 0 是 RKG_VID_RST_ACT_TOTAL）
  uint32_t Act[RKG_VID_RST_ACT_SLOTS];  // 按执行顺序排列的动作
  uint32_t Pf;                          // 1 = 复位之前上报一次页错误（只有 RKG_VID_RST_WHY_FAULT）
} RKG_VID_RST_RUN;

// 一次复位的动作序列。每一次复位、每一个引擎都走同一条：先停队列、再做单元复位、补写屏蔽、还扣住的影子页表、清
//   "等复位"、推队列。Why 只决定要不要上报页错误（Pf；复位体另按 RkgVidRstPf 把等着上报的页错误一并报掉）。
//   返回 Steps（Out 可为 NULL）。
static __inline uint32_t
RkgVidRstActions (uint32_t Why, RKG_VID_RST_RUN *Out)
{
  RKG_VID_RST_RUN R;

  R.Steps = RKG_VID_RST_ACT_TOTAL;
  R.Act[0] = RKG_VID_RST_ACT_QUEUE;
  R.Act[1] = RKG_VID_RST_ACT_UNIT;
  R.Act[2] = RKG_VID_RST_ACT_MASK;
  R.Act[3] = RKG_VID_RST_ACT_SHAD;
  R.Act[4] = RKG_VID_RST_ACT_UNBLOCK;
  R.Act[5] = RKG_VID_RST_ACT_PUMP;
  R.Pf = (Why == RKG_VID_RST_WHY_FAULT) ? 1u : 0u;
  if (Out != NULL) {
    *Out = R;
  }
  return R.Steps;
}

// ---- 引擎号 ----------------------------------------------------------------------------------------------------
// 作业队列按引擎（VID-ENG-JOB）：引擎号是 GPU_VIDEO 的 Eng 下标，每个视频引擎一套队列、锁与计数。节点表把节点序换成
//   引擎号，提交分流（vdec.c 按上下文的节点序选队列）、拒绝日志（按单元的单元号改写句子）与完成上报（节点序）都按表取值。
//   编码核 0 的队列 Eng[2] 与 vdec0、AV1 的两套同形：引擎 2 只在编码核 0 在运行时启动作业（节点表里有没有编码节点由
//   编码的上电链决定，见 RkgVidNodeLayout）。按引擎取值的地方一律先判 EngIx < RKG_VID_ENGINE_COUNT 再用
//   两核调度（docs\video\engine\multicore\design.md）：vdec1 与编码核 1 是各自节点的第二引擎——它们是引擎，不是节点，
//   有自己的队列与描述（vdec.c 的 vidEngDesc），提交按上下文分派到它们
//   引擎号、引擎数、主引擎数与引擎号上界（RKG_VID_ENGINE_*）的常量在 vid_ids.h，这里只留核对次序与上界的断言
RKGPU_W_STATIC_ASSERT(RKG_VID_ENGINE_COUNT <= RKG_VID_ENGINE_SLOTS && RKG_VID_ENGINE_VDEC1 == RKG_VID_ENGINE_VENC0 + 1u &&
                      RKG_VID_ENGINE_VENC1 == RKG_VID_ENGINE_VDEC1 + 1u &&
                      RKG_VID_ENGINE_VDPU121 == RKG_VID_ENGINE_VENC1 + 1u && RKG_VID_ENGINE_JPEGD == RKG_VID_ENGINE_VDPU121 + 1u &&
                      RKG_VID_ENGINE_JPEGE0 == RKG_VID_ENGINE_JPEGD + 1u && RKG_VID_ENGINE_JPEGE3 == RKG_VID_ENGINE_JPEGE0 + 3u &&
                      RKG_VID_ENGINE_RGA3_0 == RKG_VID_ENGINE_JPEGE3 + 1u && RKG_VID_ENGINE_RGA3_1 == RKG_VID_ENGINE_RGA3_0 + 1u &&
                      RKG_VID_ENGINE_IEP2 == RKG_VID_ENGINE_RGA3_1 + 1u && RKG_VID_ENGINE_IEP2 < RKG_VID_ENGINE_SLOTS &&
                      RKG_VID_ENGINE_MASTER_COUNT <= RKG_VID_ENGINE_COUNT &&
                      RKG_VID_ENGINE_VENC1 < RKG_VID_ENGINE_COUNT && RKG_VID_ENGINE_VDPU121 < RKG_VID_ENGINE_COUNT &&
                      RKG_VID_ENGINE_JPEGE3 < RKG_VID_ENGINE_COUNT && RKG_VID_ENGINE_RGA3_1 < RKG_VID_ENGINE_COUNT &&
                      RKG_VID_ENGINE_IEP2 < RKG_VID_ENGINE_COUNT,
                      "engine numbers are dense: vdec1 follows encoder core 0, encoder core 1 follows vdec1, VDPU121, "
                      "rkjpegd and the four VEPU121 cores follow encoder core 1 in order, the two RGA3 cores follow them "
                      "(core 0 is the master, core 1 the second engine), IEP2 follows RGA3 core 1, and masters fit in the "
                      "described engines (encoder core 1 is a described engine: its power-on chain establishes its "
                      "timeout timer and reset work item)");

// 主引擎表（两核调度，docs\video\engine\multicore\design.md 的概述）：每个引擎的主引擎，下标是引擎号。第二引擎的
//   主引擎是同一节点的第一个引擎——vdec1 的是 vdec0、编码核 1 的是编码核 0、RGA3 核 1 的是核 0；其余引擎是它自己。
//   节点由主引擎产生（RkgVidNodeLayoutEng 只为 MasterOf(E) == E 的引擎编节点序），一个节点的引擎集合是主引擎与以它
//   为主引擎、建表时在运行的引擎（RKG_VID_NODE.Set）。第二引擎的引擎号总在它的主引擎之后：
//   RkgVidNodeLayoutEng 按引擎号次序编表，主引擎先拿到节点序，第二引擎才找得到它
static const uint32_t RkgVidMcoreMaster[RKG_VID_ENGINE_SLOTS] = {
  RKG_VID_ENGINE_VDEC0,    // vdec0：主引擎是它自己
  RKG_VID_ENGINE_AV1,      // AV1：主引擎是它自己
  RKG_VID_ENGINE_VENC0,    // 编码核 0：主引擎是它自己
  RKG_VID_ENGINE_VDEC0,    // vdec1：主引擎是 vdec0，vdec1 是节点 1 的第二引擎
  RKG_VID_ENGINE_VENC0,    // 编码核 1：主引擎是编码核 0，编码核 1 是编码节点的第二引擎
  RKG_VID_ENGINE_VDPU121,  // VDPU121：主引擎是它自己（节点接在编码节点之后）
  RKG_VID_ENGINE_JPEGD,    // rkjpegd：主引擎是它自己（节点接在 VDPU121 节点之后）
  RKG_VID_ENGINE_JPEGE0,   // VEPU121 的核 0：主引擎是它自己（四个核各是一个节点，接在 rkjpegd 节点之后）
  RKG_VID_ENGINE_JPEGE1,   // VEPU121 的核 1：主引擎是它自己
  RKG_VID_ENGINE_JPEGE2,   // VEPU121 的核 2：主引擎是它自己
  RKG_VID_ENGINE_JPEGE3,   // VEPU121 的核 3：主引擎是它自己
  RKG_VID_ENGINE_RGA3_0,   // RGA3 的核 0：主引擎是它自己（"RGA3" 节点，接在 VEPU121 四核之后）
  RKG_VID_ENGINE_RGA3_0,   // RGA3 的核 1：主引擎是核 0，核 1 是 "RGA3" 节点的第二引擎
  RKG_VID_ENGINE_IEP2,     // IEP2：主引擎是它自己（"IEP2" 节点，接在 RGA3 节点之后）
};

// 引擎的主引擎（查主引擎表）：引擎号越界时返回它自己——越界的号没有"第二引擎"可言，调用点按 MasterOf(E) == E 判主引擎
static __inline uint32_t
RkgVidMcoreMasterOf (uint32_t EngIx)
{
  return (EngIx < RKG_VID_ENGINE_SLOTS) ? RkgVidMcoreMaster[EngIx] : EngIx;
}

// 按引擎的复位动作清单（vid_reset.c 的复位体 vidRecoverRun 按它执行）。有引擎描述的引擎（引擎号小于 RKG_VID_ENGINE_COUNT）
//   都是 RkgVidRstActions 的同一张清单，单元复位与屏蔽补写的差别在引擎描述里。越界的引擎号只清队列、清"等复位"、推队列
//   （三步，不写寄存器）。
static __inline uint32_t
RkgVidRstActionsEng (uint32_t EngIx, uint32_t Why, RKG_VID_RST_RUN *Out)
{
  RKG_VID_RST_RUN R = { 0u, { 0u }, 0u };

  if (EngIx < RKG_VID_ENGINE_COUNT) {
    return RkgVidRstActions(Why, Out);
  }
  R.Steps = 3u;
  R.Act[0] = RKG_VID_RST_ACT_QUEUE;
  R.Act[1] = RKG_VID_RST_ACT_UNBLOCK;
  R.Act[2] = RKG_VID_RST_ACT_PUMP;
  R.Pf = (Why == RKG_VID_RST_WHY_FAULT) ? 1u : 0u;
  if (Out != NULL) {
    *Out = R;
  }
  return R.Steps;
}

// 复位要不要上报一次页错误：原因是页错误，或本引擎还有一次页错误的现场等着上报（编码核故障之后作业先由看门狗或
//   软件超时结束，复位的原因因此是超时或错误位；其他引擎的复位与一次页错误的复位并进时同理）。现场留到下一次复位
//   才报会排在别的作业的完成之后、栅栏号也不再是肇事作业的。PendingFault 是本引擎 VidPfPending 的读数
static __inline uint32_t
RkgVidRstPf (uint32_t Why, uint32_t PendingFault)
{
  return (((Why == RKG_VID_RST_WHY_FAULT) || (PendingFault != 0u)) ? 1u : 0u);
}

// 复位完成行要的页错误计数（按单元实有的 IOMMU 组数读）：计数按组定长排（`IrqMmuCount[组][种类]` 一类），只有一组
//   的单元把计数当两组读会读出数组之外相邻成员的值。Counts 指向第一组的第一格，只读 Groups 组这么多格；Out 按
//   RKG_VID_MMU_GROUPS 组填页错误读与页错误写，没有的那一组填 0。Groups 为 0（单元没有第 2 版的 IOMMU，AV1 的 VSI）
//   时 Out 两组全 0，调用点按描述不读计数（MmuSnap 为 NULL）
static __inline void
RkgVidRstPfCounts (const uint32_t *Counts, uint32_t Groups, uint32_t Out[RKG_VID_MMU_GROUPS][2])
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    Out[G][0] = 0u;
    Out[G][1] = 0u;
  }
  for (G = 0u; G < Groups && G < RKG_VID_MMU_GROUPS; G++) {
    Out[G][0] = Counts[G * RKG_VID_IRQ_KIND_COUNT + RKG_VID_IRQ_KIND_PAGE_RD];
    Out[G][1] = Counts[G * RKG_VID_IRQ_KIND_COUNT + RKG_VID_IRQ_KIND_PAGE_WR];
  }
}

// 复位原因的名字（复位开始、清队列、复位完成各行里写它）。各引擎只有错误位一档（RKG_VID_RST_WHY_ERROR：作业带错误位
//   或硬件超时位，或作业后补的软复位失败）的写法不同，由调用者按引擎给出 Err；其余原因各引擎同名
static __inline const char *
RkgVidRstWhyNameErr (uint32_t Why, const char *Err)
{
  switch (Why) {
  case RKG_VID_RST_WHY_TIMEOUT: return "timeout";
  case RKG_VID_RST_WHY_FAULT:   return "page fault";
  case RKG_VID_RST_WHY_SYSTEM:  return "system request";
  case RKG_VID_RST_WHY_ADAPTER: return "adapter reset";
  case RKG_VID_RST_WHY_SLOW:    return "slow reset";
  case RKG_VID_RST_WHY_ERROR:   return Err;
  case RKG_VID_RST_WHY_PURGE:   return "process destroy";
  default:                      return "?";
  }
}

// 解码单元（vdec0、AV1、vdec1、VDPU121、rkjpegd）与沿用同一张表的引擎的复位原因名：错误位一档写 decoder error
static __inline const char *
RkgVidRstWhyName (uint32_t Why)
{
  return RkgVidRstWhyNameErr(Why, "decoder error");
}

// 视频处理单元（IEP2、RGA3 两核）的复位原因名：错误位一档写 unit error（单元的中断状态报错误位或硬件超时位，
//   它们不是解码单元）
static __inline const char *
RkgVidProcRstWhyName (uint32_t Why)
{
  return RkgVidRstWhyNameErr(Why, "unit error");
}

// VEPU121 四个 JPEG 编码核的复位原因名：错误位一档写 encoder error（0x1B4 的总线错与硬件超时位，它们是编码核）
static __inline const char *
RkgVidJpeRstWhyName (uint32_t Why)
{
  return RkgVidRstWhyNameErr(Why, "encoder error");
}

// 复位开始一行要不要写出 IOMMU 原始中断状态里的故障位：这一次复位不上报页错误（RkgVidRstPf 为 0），而某一组的
//   INT_RAWSTAT 有页错误或总线错位时，返回各组这两位的并集，否则返回 0。这种读数说明 IOMMU 记下了故障，但屏蔽
//   （INT_MASK）没有打开、中断服务没有收到，所以没有计入页错误次数；复位行只写出读数，不另计数（页错误只经中断
//   服务计一次）。Raw 为 0xFFFFFFFF 的组是"未读到"（这一组不存在或单元不在运行），不参与
static __inline uint32_t
RkgVidRstRawFault (uint32_t Pf, const uint32_t *Raw, uint32_t Groups)
{
  uint32_t Bits = 0u;
  uint32_t G;

  if (Pf != 0u || Raw == NULL) {
    return 0u;
  }
  for (G = 0u; G < Groups; G++) {
    if (Raw[G] != 0xFFFFFFFFu) {
      Bits |= Raw[G] & RKG_VID_MMU_INT_BOTH;
    }
  }
  return Bits;
}

// 下电链关闭分页之前要不要先复位单元（vid_reset.c 的 RkgVidEngPowerDownStop）：清队列清掉了已经启动、还没报完成的
//   队首（单元可能还在执行它），或本引擎还有扣留的影子页表（进程销毁清掉了队首、排的复位没有执行）时复位；
//   复位失败时不关闭分页、不下电、不还扣留
#define RKG_VID_DOWN_IDLE   0u   // 没有在执行的作业、没有扣留：直接关闭分页
#define RKG_VID_DOWN_RESET  1u   // 先复位单元（成功后关闭分页、还扣留）
#define RKG_VID_DOWN_FAIL   2u   // 单元复位失败（RkgVidEngPowerDownStop 的返回值，不是本函数的）

static __inline uint32_t
RkgVidDownStopPlan (uint32_t DroppedBusy, uint32_t Held)
{
  return ((DroppedBusy != 0u) || (Held != 0u)) ? RKG_VID_DOWN_RESET : RKG_VID_DOWN_IDLE;
}

// 提交入口（vdec.c 的 RkgVidSubmit）对一个新提交的处理。Resetting = 本引擎"复位待处理"（VidResetAsk），
//   TdrActive = 整卡复位进行中。判定次序：
//   1 TdrActive 非 0 → DEFER：作业不校验、不执行，入队并登记一次延迟完成，由 RestartFromTimeout 按序报掉。系统按
//     提交栅栏号等完成通知，返回失败会判 0x119，不入队又不登记会让进程的等待永不结束。
//   2 Resetting 非 0 → HOLD：作业照常校验、入队，推队列在"复位待处理"为真时不启动它（vidJobPump），复位成功之后按序
//     执行、按真实结果报完成；复位失败时由复位体按失败补报。入队本身不写寄存器，因此不会写进正在复位的单元。
//   3 其余 → RUN：照常校验、入队、推队列。
//   理由：厂商内核在作业失败之后只置"要复位"、复位单元，然后工作线程照常从待执行链表取下一个任务执行，只有被标为
//   中止的任务才被移除；失败只影响失败的那一个任务
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:708-715]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2020-2034]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:917-975]。
//   复位窗口里到达的提交登记不执行的延迟完成时，失败帧之后的下一帧没有执行，用户态读到的是驱动填的失败，不是
//   硬件的读数。整卡复位一档不改：那一条由系统的 ResetFromTimeout / RestartFromTimeout 两步定界。
#define RKG_VID_SUB_RUN    0u   // 照常校验、入队、推队列
#define RKG_VID_SUB_HOLD   1u   // 照常校验、入队；复位成功之后才启动
#define RKG_VID_SUB_DEFER  2u   // 整卡复位期间：入队并登记延迟完成，不校验、不执行

static __inline uint32_t
RkgVidSubmitPlan (uint32_t Resetting, uint32_t TdrActive)
{
  if (TdrActive != 0u) {
    return RKG_VID_SUB_DEFER;
  }
  return (Resetting != 0u) ? RKG_VID_SUB_HOLD : RKG_VID_SUB_RUN;
}

// 复位第 1 步（清队列）要不要留下排着的作业。返回 1 = 留下：驱动自己因一个作业排的复位（超时、页错误、错误位、
//   进程销毁清掉了正在执行的队首），失败的或已判故障的那一个作业之外，排着的作业都没有启动过，复位成功之后照常执行
//   （厂商内核同样只移除被标为中止的任务 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/
//   mpp_common.c:917-975]）。返回 0 = 整队清：系统的单引擎复位、整卡复位与慢复位，以及越界的原因。系统在单引擎复位
//   之后按 LastAbortedFenceId 判定中止的范围，并以新的栅栏号重新提交受影响的包 [参考: ext-src/windows-driver-docs/
//   windows-driver-docs-pr/display/tdr-changes-in-windows-8.md:62-67]；慢复位是诊断要求的整引擎恢复。
static __inline uint32_t
RkgVidRstKeepQueued (uint32_t Why)
{
  switch (Why) {
  case RKG_VID_RST_WHY_TIMEOUT:
  case RKG_VID_RST_WHY_FAULT:
  case RKG_VID_RST_WHY_ERROR:
  case RKG_VID_RST_WHY_PURGE:
    return 1u;
  default:
    return 0u;
  }
}

// 复位第 1 步对队列里的一个作业：返回 1 = 清掉、按失败补报完成，0 = 留在队列里。KeepQueued 是 RkgVidRstKeepQueued 的
//   结果；IsHead = 这个作业是队首；HeadBusy = 队首已经启动、还没有报完成（VidJobBusy）；Faulted = 作业带
//   RKG_VID_JOB_F_FAULT（已判页错误或总线错）。KeepQueued 为 0 时一律清掉（整队清）。为 1 时只清正在执行或已判故障的
//   队首：它们执行过，留下会让放开"等复位"之后的推队列按 DTE_ADDR 再启动一遍；排在后面的作业一定没有启动过
//   （一个引擎同一时刻只执行队首）
static __inline uint32_t
RkgVidRstPurgeJob (uint32_t KeepQueued, uint32_t IsHead, uint32_t HeadBusy, uint32_t Faulted)
{
  if (KeepQueued == 0u) {
    return 1u;
  }
  return ((IsHead != 0u) && ((HeadBusy != 0u) || (Faulted != 0u))) ? 1u : 0u;
}

// 复位工作项返回之前要不要再排一次（vid_reset.c 的 vidRstWorkRoutine，在 VidRstLock 内判）。Again = 工作项开始执行之后
//   又来了一次复位请求（VidRstAgain）；Stopping = 正在下电（VidRstStopping）；WorkNull = 工作项指针为 NULL。
//   返回 1：Again 非 0、不在下电、工作项还在。复位体第 6 步推队列会在工作项里启动留队的作业，它在工作项清"已排队"
//   之前失败或遇到页错误时，DPC 的复位请求见"已排队"仍为 1 而排不进；不重排的话这次复位丢失，"等复位"没有人清，
//   节点停到系统的 TDR。下电置"停止中"之后不再重排，下电链轮询"已排队"归 0 因此一定等得到
static __inline uint32_t
RkgVidRstRequeue (uint32_t Again, uint32_t Stopping, uint32_t WorkNull)
{
  return ((Again != 0u) && (Stopping == 0u) && (WorkNull == 0u)) ? 1u : 0u;
}

// 工作项已在队列里或正在执行时到达的一次复位请求要不要记下"又来了一次"（vid_reset.c 的 vidRstRequest，在 VidRstLock 内判）。
//   Queued = "已排队"（VidRstQueued）；Resetting = "复位待处理"（VidResetAsk）。返回 1：Queued 非 0 且 Resetting 为 0，
//   即复位体已过第 5 步。推队列只在"复位待处理"为 0 时启动作业，因此需要重排的请求（第 6 步启动的作业失败或遇到
//   页错误）一定在第 5 步之后到达。Resetting 为 1 时请求并进当次执行、什么都不改：此时重排会让第二次复位把第 6 步
//   刚启动的正常作业当作正在执行的队首清掉。Queued 为 0 时返回 0（那时 vidRstRequest 直接排工作项）
static __inline uint32_t
RkgVidRstNoteAgain (uint32_t Queued, uint32_t Resetting)
{
  return ((Queued != 0u) && (Resetting == 0u)) ? 1u : 0u;
}

// 复位之后要不要把本引擎队列里剩下的作业整队清掉、按失败补报完成。UnitOk = 单元复位成功。
//   返回 1：单元复位失败，不论复位原因。复位失败之后引擎不可用、节点随即停住，队列里剩下的作业（第 1 步留下的，
//   以及复位期间按 RkgVidSubmitPlan 的 HOLD 入队的——整队清的复位也会有后者）不再有启动的机会，必须带错完成，
//   不报完成会让进程的等待永不结束。返回 0：复位成功，剩下的作业由第 6 步推队列启动
static __inline uint32_t
RkgVidRstFailPurgeRest (uint32_t UnitOk)
{
  return (UnitOk == 0u) ? 1u : 0u;
}

// 失败作业在上报完成之前、在 DPC 里先做一次同步软复位（vdec.c 的 vidJobDpcRun；引擎描述有 FailSoftReset 的只有两个
//   编码核）。返回 1 = 做：软复位成功时作业照常报失败，之后直接推队列，不排复位工作项、不置"复位待处理"，紧随其后到达的
//   提交照常入队执行；软复位失败时退回"置等复位、报完成、排复位工作项"。返回 0 = 不做，走那条异步复位路径。
//   要做的条件：本引擎有这一入口（HasEntry）；判定是失败或硬件超时（错误位、看门狗）；本引擎没有复位在排队或执行
//   （Resetting，即"复位待处理"）、整卡复位没有进行（TdrActive）、本引擎也不在"等复位"（Blocked：那是别的原因要的复位，
//   例如进程销毁清掉了正在执行的队首、留下扣住的影子页表，要由完整复位归还）。页错误（判定 4）不在此列：它要重新打开
//   IOMMU 分页，由复位工作项做。
//   理由：异步复位从排上到做完之间，提交按 RkgVidSubmitPlan 留在队列里，要等复位工作项做完才启动；用户态在失败帧的
//   栅栏完成之后立即提交下一帧，正好落在这一段里，同步软复位省掉这一段等待。厂商内核在失败任务收尾时先同步复位、再标完成
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2020-2034]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1837-1850]。厂商的复位在任务
//   队列的内核线程里做（可以睡眠），含 IOMMU 重新挂接，安全清除超时时还有 CRU 复位；DPC 里只做软复位（寄存器写与约 5 µs 的轮询），CRU 复位只在软复位
//   等不到安全清除时才要（厂商 rkvenc_reset 同一取舍），那时退回复位工作项
static __inline uint32_t
RkgVidFailSoftRst (uint32_t HasEntry, uint32_t Verdict, uint32_t Resetting, uint32_t TdrActive, uint32_t Blocked)
{
  if (HasEntry == 0u) {
    return 0u;
  }
  if ((Verdict != RKG_VID_JOB_FAIL) && (Verdict != RKG_VID_JOB_TIMEOUT)) {
    return 0u;
  }
  return ((Resetting == 0u) && (TdrActive == 0u) && (Blocked == 0u)) ? 1u : 0u;
}

// 失败作业（判为失败或硬件超时）的收尾动作（vdec.c 的 vidJobDpcRun）。Tried = RkgVidFailSoftRst 为 1、调过同步软复位；
//   SoftOk = 那次软复位成功。返回下列位的组合：
//   - PUMP：放锁、报完成之后直接推队列。
//   - DROP：在同一段 VidJobLock 里丢掉本引擎残留的状态待处理位（ISR 记下、DPC 还没有取走的 0x02C 读数）。DPC 取走待处理位
//     到软复位第 1 步屏蔽中断之间，硬件可能对失败的那一帧再报一次位，ISR 把它记进待处理位；不丢掉时，推队列启动的下一个
//     作业会在下一次 DPC 里被这批位判成失败或完成。异步复位那条路上，这批位到达时队列已清空、没有正在执行的作业，由 DPC 的
//     "没有正在执行的作业"一支丢弃，因此两条路的结果相同：新作业从没有残留位的状态开始。
//   - BLOCK：置"等复位"；RESET：放锁、报完成之后排复位工作项（置"复位待处理"，其后的提交按 RkgVidSubmitPlan 留队，复位成功之后才启动）。
//   软复位成功时只有 PUMP 与 DROP，"复位待处理"保持 0；没有调或不成功时是 BLOCK 与 RESET，与没有同步软复位时相同
#define RKG_VID_FAIL_END_PUMP   0x1u
#define RKG_VID_FAIL_END_DROP   0x2u
#define RKG_VID_FAIL_END_BLOCK  0x4u
#define RKG_VID_FAIL_END_RESET  0x8u

static __inline uint32_t
RkgVidFailEnd (uint32_t Tried, uint32_t SoftOk)
{
  if ((Tried != 0u) && (SoftOk != 0u)) {
    return RKG_VID_FAIL_END_PUMP | RKG_VID_FAIL_END_DROP;
  }
  return RKG_VID_FAIL_END_BLOCK | RKG_VID_FAIL_END_RESET;
}

// 视频节点的抢占请求怎样影响队列推进（vdec.c 的 vidJobPump、vid_mcore.c 的 vidJobAnswerPreempt 与 RkgVidPreempt；单引擎节点与
//   两引擎节点同一份判定）。系统的要求：引擎被要求抢占时，必须让已经开始的 DMA 缓冲执行完，并取消全部还没有开始的
//   DMA 缓冲 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/mcdm-architecture.md:58]；上报
//   DMA_PREEMPTED 之后，系统把 LastCompletedFenceId 之后的提交都当作已被抢占 [参考: ext-src/windows-driver-docs-ddi/
//   wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkargcb_notify_interrupt_data.md:90]，并以新的栅栏号重新提交
//   [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-preemption.md:63]。因此应答之后再启动或
//   再上报应答时尚未开始的作业，报出的是系统已经撤回的栅栏号（蓝屏 0x119，子类型 1）。
//   入参：Ask = 有等着应答的抢占请求；Busy = 有作业正在执行，或有已经出队、还没有上报完成的作业（两引擎节点是
//   两个引擎之一）；WaitReset = 引擎在等复位（"等复位"标志非 0）；NotStarted = 队列里还没有开始的作业数（两引擎
//   节点含上报表里已有结果、排在未上报作业之后的暂存项）。判定次序：
//   1 没有请求 → 照常启动；
//   2 有请求、Busy → 不启动、不应答，等它结束（解码帧不能中途停下）；
//   3 有请求、在等复位、还有未开始的作业 → 不启动、不应答，复位完成后推队列时再判（复位的清队列会把它们按失败
//     上报，之后队列为空）；
//   4 其余 → 现在应答，未开始的作业全部摘下、释放、不报完成。在等复位但没有未开始的作业时同样现在应答：没有要
//     上报的作业，等下去只会让节点停到系统的抢占超时
#define RKG_VID_PRE_START   0u   // 没有请求：照常启动队首
#define RKG_VID_PRE_WAIT    1u   // 有请求：不启动、不应答
#define RKG_VID_PRE_ANSWER  2u   // 有请求：不启动、现在应答，摘下 Drop 个未开始的作业

typedef struct _RKG_VID_PRE_PLAN {
  uint32_t Act;       // RKG_VID_PRE_*
  uint32_t Start;     // 1 = 可以启动下一个作业
  uint32_t Answer;    // 1 = 现在上报 DMA_PREEMPTED
  uint32_t Drop;      // 应答时摘下的未开始作业数（只在 Answer 为 1 时非 0）
} RKG_VID_PRE_PLAN;

static __inline uint32_t
RkgVidPreemptPlan (uint32_t Ask, uint32_t Busy, uint32_t WaitReset, uint32_t NotStarted, RKG_VID_PRE_PLAN *Out)
{
  RKG_VID_PRE_PLAN P;

  P.Act = RKG_VID_PRE_ANSWER;
  if (Ask == 0u) {
    P.Act = RKG_VID_PRE_START;
  } else if (Busy != 0u) {
    P.Act = RKG_VID_PRE_WAIT;
  } else if ((WaitReset != 0u) && (NotStarted != 0u)) {
    P.Act = RKG_VID_PRE_WAIT;
  }
  P.Start = (P.Act == RKG_VID_PRE_START) ? 1u : 0u;
  P.Answer = (P.Act == RKG_VID_PRE_ANSWER) ? 1u : 0u;
  P.Drop = (P.Answer != 0u) ? NotStarted : 0u;
  if (Out != NULL) {
    *Out = P;
  }
  return P.Act;
}

// 整卡复位与慢复位对一个引擎做什么（vid_reset.c 的 RkgVidTdrReset、RkgVidSlowReset 按引擎循环调用）：这个引擎的计时器与
//   工作项建立过（RstInit，该单元的上电链建立，vdec1 在第一次提交之前补建）并且单元在运行时走它自己的复位体，否则只清
//   它的队列。四个引擎各判各的，不看别的引擎：只开编码、vdec0 不在运行时编码照样复位
#define RKG_VID_ADAPTER_PURGE    0u   // 只清队列与标志，不写寄存器（扣住的影子页表留给下电链或复位体还）
#define RKG_VID_ADAPTER_RECOVER  1u   // 走该引擎的复位体（经它的复位互斥）

static __inline uint32_t
RkgVidAdapterPlan (uint32_t RstInit, uint32_t Running)
{
  return ((RstInit != 0u) && (Running != 0u)) ? RKG_VID_ADAPTER_RECOVER : RKG_VID_ADAPTER_PURGE;
}

// 整卡复位的第二条入口（RestartFromTimeout）对一个引擎做什么（vid_reset.c 的 RkgVidTdrRestart 按引擎循环调用）。每一档都
//   先清这个引擎的"复位待处理"：窗口里到期的超时会置它，而工作项见整卡复位进行中直接退出、不清它
#define RKG_VID_RESTART_PURGE    0u   // 单元不在运行：清队列与标志
#define RKG_VID_RESTART_FAIL     1u   // 整卡复位失败：单元标为失效，置"等复位"并清队列（作业按失败上报）
#define RKG_VID_RESTART_KEEP     2u   // 单元已失效，或窗口里它的复位体没有完成："等复位"留着，推队列只报登记的延迟完成
#define RKG_VID_RESTART_RESUME   3u   // 清"等复位"并推队列：窗口期间登记的延迟完成按序报掉

// RstFail：本次整卡复位窗口里这个引擎的复位体没有完成（RKG_VID_JOB_ENG 的 VidRstLastFail）。复位体失败而不标失效的
//   两种情形（能否访问判定不通过、空页目录分配失败）单元没有复位过，与已失效一样不能放开"等复位"
static __inline uint32_t
RkgVidRestartPlan (uint32_t Running, uint32_t Failed, uint32_t Broken, uint32_t RstFail)
{
  if (Running == 0u) {
    return RKG_VID_RESTART_PURGE;
  }
  if (Failed != 0u) {
    return RKG_VID_RESTART_FAIL;
  }
  return ((Broken != 0u) || (RstFail != 0u)) ? RKG_VID_RESTART_KEEP : RKG_VID_RESTART_RESUME;
}

// ---- 两引擎节点的复位与清队列（VID-ENG-MCORE-FAULT） ----------------------------------------------------------------
// 系统要求的节点复位要动哪些引擎（vid_reset.c 的 RkgVidRecoverEngine）：节点的引擎集合里主引擎与第二引擎各一次，按引擎号
//   小的先（两个单元的复位互不依赖，依次执行便于在日志里分开两段）。返回个数（1 = 单引擎节点，2 = 两引擎节点），
//   Out 按次序填全局引擎号。集合为空（节点表还没发布、节点 0、主引擎没有在运行）时按单引擎：只有调用者给的主引擎；
//   主引擎不在集合里（防御路径）同样只有一个。第二引擎至多一个，因此找到第一个即止
static __inline uint32_t
RkgVidMcNodeResetEngines (uint32_t Set, uint32_t Master, uint32_t Out[2])
{
  uint32_t E;

  Out[0] = Master;
  Out[1] = Master;
  for (E = 0u; E < 32u; E++) {
    if (E == Master || (Set & (1u << E)) == 0u) {
      continue;
    }
    if (E < Master) {
      Out[0] = E;
      Out[1] = Master;
    } else {
      Out[1] = E;
    }
    return 2u;
  }
  return 1u;
}

// 系统要求的节点复位（DxgkDdiResetEngine）返回的 LastAbortedFenceId。系统把它与超时那一刻的快照比较：小于最后完成值
//   或大于最后提交值时蓝屏 0x119（子类型 0xA）；文档同时允许它取"硬件队列里的一个栅栏号"或"GPU 上最后完成的栅栏号"
//   （硬件队列在超时之后、复位回调之前已经排空的情形）[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/
//   display/tdr-changes-in-windows-8.md:88-96]。
//   两引擎节点里被中止的作业分属两个队列、栅栏号不连续；复位期间两个引擎的完成按提交次序上报，被中止的作业与
//   已经完成而暂存的作业都在这一轮里报出。因此取三者的最大：各引擎最后中止的栅栏号与节点最后上报的完成值。
//   只取"被中止的作业里最大的一个"时，它后面若还有暂存的完成在本轮报出，返回值会小于节点的最后完成值（系统判
//   0x119）；最大值一定不小于最后完成值、不大于最后提交值（中止的栅栏号都是提交过的）。没有中止的作业时它就是
//   最后完成值。
//   "最大"按 32 位栅栏号的回绕比较（(int32_t)(A - B) > 0，与 RkgVidMcAbortInRange 和 wddmif.h 的完成上报同一口径）：
//   栅栏号回绕之后，回绕前的大数在序上早于回绕后的小数，按无符号比较会选错。取值 0 表示"没有"：中止号为 0 时不参与，
//   最后上报值为 0（这个节点还没有报过完成）时取中止号
static __inline uint32_t
RkgVidMcAbortFence (uint32_t AbortMaster, uint32_t AbortSecond, uint32_t LastReported)
{
  uint32_t R = LastReported;

  if ((AbortMaster != 0u) && ((R == 0u) || ((int32_t)(AbortMaster - R) > 0))) {
    R = AbortMaster;
  }
  if ((AbortSecond != 0u) && ((R == 0u) || ((int32_t)(AbortSecond - R) > 0))) {
    R = AbortSecond;
  }
  return R;
}

// LastAbortedFenceId 在系统快照的"已完成、已提交"区间内：1 = 在区间内。单测用它证明本模块给出的值不会落在区间外
static __inline uint32_t
RkgVidMcAbortInRange (uint32_t Aborted, uint32_t LastCompleted, uint32_t LastSubmitted)
{
  return (((int32_t)(Aborted - LastCompleted) >= 0) && ((int32_t)(Aborted - LastSubmitted) <= 0)) ? 1u : 0u;
}

// QueryEngineStatus 对节点的回答（ddi.c 的 RkgVidEngineStatus 之前）：节点的任一引擎复位进行中时报告不响应（一小段
//   时间里的不响应只会让系统等一等；长期不响应会让系统做整卡恢复，而视频是可选功能），StallMs 取各引擎执行中作业的
//   较大者。单引擎节点与起点同一取值。返回 1 = 节点有引擎在复位
static __inline uint32_t
RkgVidMcNodeQuery (const uint32_t Reset[2], const uint32_t Stall[2], uint32_t *StallOut)
{
  if (StallOut != NULL) {
    *StallOut = (Stall[0] > Stall[1]) ? Stall[0] : Stall[1];
  }
  return ((Reset[0] != 0u) || (Reset[1] != 0u)) ? 1u : 0u;
}

// 清队列的补报段：从队首起连续属于本次清理的那一段才补报完成（InScope 是这一项属于本次清理，KeepSeen 是它之前
//   出现过不属于本次清理的作业）。遇到第一项不在范围里的即停：补报会越过还在执行的栅栏号，让它的真实完成被单调性
//   检查丢掉，而单元还在为它写内存。进程销毁时被清出的作业分属节点上的两个引擎，每套队列各判各的
static __inline uint32_t
RkgVidPurgeReports (uint32_t InScope, uint32_t KeepSeen)
{
  return (((InScope != 0u) && (KeepSeen == 0u)) ? 1u : 0u);
}

// DPC 里一次故障读数的动作（四个视频引擎同一个判定，vdec.c 的 vidJobDpcRun）。两种时机由引擎描述的 WaitEnd 给出：
//   WaitEnd 为 0（vdec0、AV1 与 vdec1）时第一次故障记录现场、上报并立刻复位；为 1（编码核 0）时照厂商，故障的中断里把该
//   IOMMU 的两组 INT_MASK 写 0（不发"页错误已处理"，同一个故障不会反复进 ISR；本驱动在 ISR 的 RkgVidMmuIsrGroup 里做），
//   作业照常执行到硬件看门狗（0x02C 的 bit8）或软件超时（RKG_VID_JOB_TIMEOUT_US，1.2 s，严格早于 TDR 的 2 s）为止，
//   之后才复位
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iommu.c:480-485]。
#define RKG_VID_PFA_IGNORE  0u   // 不动作：没有中断，或解码引擎的作业已判过故障（等复位，迟到的读数不算）
#define RKG_VID_PFA_LOG     1u   // 故障而没有在飞的作业：只记日志与计数（没有可填的栅栏号）
#define RKG_VID_PFA_COUNT   2u   // 复位期间，或作业已判过故障之后的又一个故障：只计数，不读也不写 MMIO
#define RKG_VID_PFA_REPORT  3u   // 第一次故障：记录现场；WaitEnd 为 0 时随即复位，为 1 时等看门狗或软件超时
#define RKG_VID_PFA_END     4u   // WaitEnd 为 1、已判过故障的作业遇到硬件看门狗：按失败上报，随后复位（页错误那一档）

// HaveJob 是"本引擎队首非空且正在执行"，Resetting 是本引擎的复位待处理标志，Kind 是故障解码出的种类，Faulted 是
//   队首带不带"已判故障"，Watchdog 是这一次状态读数里的硬件超时位。已判故障的作业等看门狗时，ISR 已把两组屏蔽写 0，
//   看门狗那一次中断不带 IOMMU 读数（Kind 为 0），因此看门狗的判定排在"没有中断"之前；复位期间不收尾，交给复位
static __inline uint32_t
RkgVidPfAction (uint32_t WaitEnd, uint32_t HaveJob, uint32_t Resetting, uint32_t Kind, uint32_t Faulted,
                uint32_t Watchdog)
{
  if (Faulted != 0u) {
    if (WaitEnd == 0u) {
      return RKG_VID_PFA_IGNORE;
    }
    if ((Resetting == 0u) && (Watchdog != 0u)) {
      return RKG_VID_PFA_END;
    }
    return (Kind == RKG_VID_MMU_FLT_NONE) ? RKG_VID_PFA_IGNORE : RKG_VID_PFA_COUNT;
  }
  if (Kind == RKG_VID_MMU_FLT_NONE) {
    return RKG_VID_PFA_IGNORE;
  }
  if (Resetting != 0u) {
    return RKG_VID_PFA_COUNT;
  }
  return (HaveJob == 0u) ? RKG_VID_PFA_LOG : RKG_VID_PFA_REPORT;
}

// 页错误上报的栅栏号：肇事作业的栅栏号不低于节点 1 的最后上报值（系统的完成值按它抬，报低了判 0x119 子类型 1），
//   低于时改报最后上报值。返回要报的编号；Raised 非空时填 1 表示改报过。
//   "低于"按 32 位栅栏号的回绕比较（(int32_t)(A - B) < 0），最后上报值为 0（还没有报过完成）时不改报：与 wddmif.h 的
//   RkgFenceReportFaulted 同一口径
static __inline uint32_t
RkgVidPfFence (uint32_t JobFenceId, uint32_t LastFenceId, uint32_t *Raised)
{
  uint32_t Low = ((LastFenceId != 0u) && ((int32_t)(JobFenceId - LastFenceId) < 0)) ? 1u : 0u;

  if (Raised != NULL) {
    *Raised = Low;
  }
  return (Low != 0u) ? LastFenceId : JobFenceId;
}

// 故障地址本应有没有映射：1 = 本应有（4 GiB 以下、预留区之外、0xFFE00000 以下三条都成立），0 = 本就没有。
//   两种都按页错误上报，系统的处理相同，差别只在日志（影子页表被改写之后没有同步，还是用户态给了越界的地址）。
static __inline uint32_t
RkgVidPfShouldMap (uint64_t Iova, uint64_t ResvStart, uint64_t ResvSize)
{
  return RkgVidShadAllow(Iova, ResvStart, ResvSize);
}

// 页错误的读回诊断（docs\video\iommu\shadow-tables\design.md"出错时的读回诊断"）：故障地址在三处的样子——两组
//   DTE_ADDR 的读回、影子目录项与它指向的影子页表项、GPU 页表的叶描述符。解码与判定写成纯函数；读表在 vdec.c
//   （PASSIVE，按物理地址读），本段不访问内存。
typedef struct _RKG_VID_PF_WALK {
  uint32_t Iova;          // 故障地址（PAGE_FAULT_ADDR 的读数）
  uint32_t DirIdx;        // 影子目录项的下标 = Iova [31:22]
  uint32_t PteIdx;        // 影子页表项的下标 = Iova [21:12]
  uint32_t DirValid;      // 影子目录项的 bit0
  uint64_t PtPa;          // 影子目录项解出的页表页物理地址（无效项也照位解出，只进日志）
  uint32_t PteValid;      // 影子页表项的 bit0（目录项无效时为 0）
  uint32_t PteFlags;      // 影子页表项的 [3:0]：bit0 有效、bit1 可读、bit2 可写、bit3 安全位
  uint64_t ShadPa;        // 影子页表项解出的物理地址加页内偏移；页表项无效时为 0
  uint32_t GpuMapped;     // GPU 页表的叶描述符低 2 位为 3
  uint64_t GpuPa;         // 叶描述符的 [47:12] 加页内偏移；没有映射时为 0
  uint32_t Same;          // 1 = 两边都有映射且物理地址相同
} RKG_VID_PF_WALK;

// 解码。DirEnt、PteEnt 是读到的影子目录项与页表项原值（目录项无效时调用者不读页表项，传 0）；GpuLeaf 是 GPU 页表在
//   该地址的叶描述符（走表没有走到叶时传 0）。影子表项的编码见 RkgVidMmuEnt，GPU 描述符的格式见 RKG_VID_SHAD_DESC_*。
static __inline void
RkgVidPfWalkDecode (uint32_t Iova, uint32_t DirEnt, uint32_t PteEnt, uint64_t GpuLeaf, RKG_VID_PF_WALK *Out)
{
  RKG_VID_PF_WALK W;
  uint64_t        Off = (uint64_t)(Iova & 0xFFFu);

  W.Iova = Iova;
  W.DirIdx = Iova >> RKG_VID_SHAD_DIR_SHIFT;
  W.PteIdx = (Iova >> RKG_VID_SHAD_PAGE_SHIFT) & (RKG_VID_SHAD_PT_ENTRIES - 1u);
  W.DirValid = DirEnt & RKG_VID_MMU_ENT_VALID;
  W.PtPa = RkgVidMmuEntPa(DirEnt);
  W.PteValid = (W.DirValid != 0u) ? (PteEnt & RKG_VID_MMU_ENT_VALID) : 0u;
  W.PteFlags = (W.DirValid != 0u) ? (PteEnt & RKG_VID_MMU_ENT_FLAGS) : 0u;
  W.ShadPa = (W.PteValid != 0u) ? (RkgVidMmuEntPa(PteEnt) | Off) : 0ull;
  W.GpuMapped = ((GpuLeaf & RKG_VID_SHAD_DESC_TYPE) == RKG_VID_SHAD_DESC_TYPE) ? 1u : 0u;
  W.GpuPa = (W.GpuMapped != 0u) ? ((GpuLeaf & RKG_VID_SHAD_DESC_PA) | Off) : 0ull;
  W.Same = ((W.PteValid != 0u) && (W.GpuMapped != 0u) && (W.ShadPa == W.GpuPa)) ? 1u : 0u;
  *Out = W;
}

// 判定是哪一层出错。按下面的次序取第一条成立的：
//   DTE_ADDR 不是本作业的目录（切换页目录那一层）→ 有一张表读不到（诊断不完整）→ GPU 页表在这个地址没有映射
//   （驻留与 GPU 页表那一层；影子按设计也没有映射）→ 影子目录项无效 → 影子页表项无效 → 影子与 GPU 页表的物理地址
//   不同（这三条是影子同步那一层）→ 影子页表项缺这次访问要的可读或可写位 → 都一致（寄存器与内存里的表都对，
//   单元用的却不是这份表：TLB、切换顺序或表写入对 IOMMU 的可见性）。
//   DteOk 为 1 表示两组的读回都与本作业的写值一致（RkgVidMmuDteSame）；ReadOk 为 0 表示影子或 GPU 页表有一处读不到；
//   Write 为 1 表示故障是写访问。
#define RKG_VID_PFW_DTE           0u
#define RKG_VID_PFW_READ          1u
#define RKG_VID_PFW_GPU           2u
#define RKG_VID_PFW_SHAD_DIR      3u
#define RKG_VID_PFW_SHAD_PTE      4u
#define RKG_VID_PFW_SHAD_PA       5u
#define RKG_VID_PFW_PERM          6u
#define RKG_VID_PFW_AGREE         7u
#define RKG_VID_PFW_COUNT         8u

static __inline uint32_t
RkgVidPfWalkJudge (uint32_t DteOk, uint32_t ReadOk, uint32_t Write, const RKG_VID_PF_WALK *W)
{
  uint32_t Need = (Write != 0u) ? RKG_VID_MMU_ENT_WRITE : RKG_VID_MMU_ENT_READ;

  if (DteOk == 0u) {
    return RKG_VID_PFW_DTE;
  }
  if (ReadOk == 0u) {
    return RKG_VID_PFW_READ;
  }
  if (W->GpuMapped == 0u) {
    return RKG_VID_PFW_GPU;
  }
  if (W->DirValid == 0u) {
    return RKG_VID_PFW_SHAD_DIR;
  }
  if (W->PteValid == 0u) {
    return RKG_VID_PFW_SHAD_PTE;
  }
  if (W->Same == 0u) {
    return RKG_VID_PFW_SHAD_PA;
  }
  if ((W->PteFlags & Need) == 0u) {
    return RKG_VID_PFW_PERM;
  }
  return RKG_VID_PFW_AGREE;
}

// 判定名（诊断行的 layer 字段写它）
static __inline const char *
RkgVidPfWalkName (uint32_t Verdict)
{
  switch (Verdict) {
  case RKG_VID_PFW_DTE:      return "directory switch: DTE_ADDR does not hold this job's directory";
  case RKG_VID_PFW_READ:     return "incomplete: a table could not be read";
  case RKG_VID_PFW_GPU:      return "GPU page table: no mapping at this address (residency)";
  case RKG_VID_PFW_SHAD_DIR: return "shadow sync: directory entry invalid";
  case RKG_VID_PFW_SHAD_PTE: return "shadow sync: page table entry invalid";
  case RKG_VID_PFW_SHAD_PA:  return "shadow sync: shadow and GPU page table point to different pages";
  case RKG_VID_PFW_PERM:     return "shadow entry: the read or write bit for this access is clear";
  case RKG_VID_PFW_AGREE:    return "registers and tables agree: TLB, switch order or table visibility";
  default:                   return "?";
  }
}

// VSI 影子表的读回诊断解码（AV1 的页错误）：PTA 页 → 目录项 → 页表项 → GPU 页表的叶描述符。与第 2 版的三处不同：
//   目录项只存 32 位页表页地址（RkgVidVsiDtePa），页表项的高 8 位在 [11:4]（RkgVidVsiPtePa），没有可读位。
//   PtaEnt 是 PTA 页第 0 项（只用于日志，不参与判定），DirEnt 与 PteEnt 是读到的原值；目录项无效时调用者不读页表项，
//   传 0。GpuLeaf 与第 2 版相同（GPU 页表在该地址的叶描述符，走表没有走到叶时传 0）。
static __inline void
RkgVidPfWalkDecodeVsi (uint32_t Iova, uint32_t DirEnt, uint32_t PteEnt, uint64_t GpuLeaf, RKG_VID_PF_WALK *Out)
{
  RKG_VID_PF_WALK  W;
  RKG_VID_VSI_SLOT S = RkgVidVsiSlot(Iova);
  uint64_t         Off = (uint64_t)(Iova & 0xFFFu);

  W.Iova = Iova;
  W.DirIdx = S.Dir;
  W.PteIdx = S.Pte;
  W.DirValid = DirEnt & RKG_VID_VSI_DTE_VALID;
  W.PtPa = RkgVidVsiDtePa(DirEnt);
  W.PteValid = (W.DirValid != 0u) ? (PteEnt & RKG_VID_VSI_PTE_VALID) : 0u;
  W.PteFlags = (W.DirValid != 0u) ? (PteEnt & (RKG_VID_VSI_PTE_VALID | RKG_VID_VSI_PTE_WRITE)) : 0u;
  W.ShadPa = (W.PteValid != 0u) ? (RkgVidVsiPtePa(PteEnt) | Off) : 0ull;
  W.GpuMapped = ((GpuLeaf & RKG_VID_SHAD_DESC_TYPE) == RKG_VID_SHAD_DESC_TYPE) ? 1u : 0u;
  W.GpuPa = (W.GpuMapped != 0u) ? ((GpuLeaf & RKG_VID_SHAD_DESC_PA) | Off) : 0ull;
  W.Same = ((W.PteValid != 0u) && (W.GpuMapped != 0u) && (W.ShadPa == W.GpuPa)) ? 1u : 0u;
  *Out = W;
}

// VSI 的判定：与第 2 版同一层次序，但没有读写方向位（0x384 的三个状态位不区分读与写），也没有可读位，因此不判
//   "这一位访问要的权限位"。DteOk 为 1 表示 0x38C 的读回与本作业写进去的 PTA 页地址相同。
static __inline uint32_t
RkgVidPfWalkJudgeVsi (uint32_t DteOk, uint32_t ReadOk, const RKG_VID_PF_WALK *W)
{
  if (DteOk == 0u) {
    return RKG_VID_PFW_DTE;
  }
  if (ReadOk == 0u) {
    return RKG_VID_PFW_READ;
  }
  if (W->GpuMapped == 0u) {
    return RKG_VID_PFW_GPU;
  }
  if (W->DirValid == 0u) {
    return RKG_VID_PFW_SHAD_DIR;
  }
  if (W->PteValid == 0u) {
    return RKG_VID_PFW_SHAD_PTE;
  }
  if (W->Same == 0u) {
    return RKG_VID_PFW_SHAD_PA;
  }
  return RKG_VID_PFW_AGREE;
}

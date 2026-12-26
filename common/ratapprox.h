// ratapprox.h：分子、分母各有上限时，求最接近给定比值的分数（纯函数，内核与主机单测共用）。
// 文档：DSP-HDMI-PHY-PLL、HRX-CAP-AUD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 使用方：HDPTX 锁相环小数分频的两组分数（driver/dispout_pll.c）、HDMI 输入音频时钟的小数分频（hdmirx/hrx_calc.h），
//   以及主机单测 test/disp/test_vop.c。
//
// 为什么放在 common/：GPU 内核驱动与 HDMI 输入采集驱动是两个独立的驱动，共用这一份；放在任何一方的目录里，
//   另一方就要跨目录包含对方的头。本目录的规矩：只放纯头，不包含内核头，也不包含 driver/、hdmirx/ 等驱动目录的头；
//   定宽整数（uint32_t、uint64_t）由包含方先备好。包含方按相对路径写 "../common/ratapprox.h"，不给编译命令加包含目录。
//
// 做法：在 Stern–Brocot 树上有界下降 [参考: R. L. Graham, D. E. Knuth, O. Patashnik, Concrete Mathematics,
// 2nd ed., §4.5 "Relative Primality"]。树上相邻的两个分数 a/b < c/d 满足 c×b − a×d = 1，夹在它们之间的分数都能写成
// (m×a + n×c)/(m×b + n×d)（m、n ≥ 1），分子不小于 a + c、分母不小于 b + d。
//   - 始终保持下界 Lo ≤ x < 上界 Hi，两者在树上相邻；起点是 0/1 与 1/0（1/0 表示无穷大）。
//   - 每一步看中位分数 (Lo.P + Hi.P)/(Lo.Q + Hi.Q)：不大于 x 时下界加若干个上界，否则上界加若干个下界；一次推满
//     x 与上限允许的整数倍，同侧连走的几步合成一步，所以步数与 Num、Den 的位数同阶。
//   - 中位分数的分子或分母超出上限时停：Lo 与 Hi 之间已没有上限内的分数，答案只能是两者之一，取离 x 近的那个；
//     一样近时取分母小的，分母也相同（只在两者分母都是 1 时）取下界。
// 误差量 E = Num×Lo.Q − Lo.P×Den、F = Hi.P×Den − Num×Hi.Q（分别是 x − Lo、Hi − x 乘上 Den 与各自的分母）：
// 起点 E = Num、F = Den，下界推 K 步时 E 减 K×F，上界推 K 步时 F 减 K×E，只减不增；又因 Lo、Hi 相邻，
// E×Hi.Q + F×Lo.Q 恰等于 Den，最后比远近时两项各自不超过 Den。全程 64 位无符号运算不会溢出，入参取满 64 位也成立。
#pragma once

// Num/Den 是要逼近的非负比值，MaxNum、MaxDen 是结果分子、分母的上限。结果写进 *BestNum/*BestDen：
// Num 为 0 时是 0/1；比值不小于 MaxNum 时是 MaxNum/1；比值能在上限内精确表示时就是它的最简分数。
// Den 或 MaxDen 为 0 时没有合法分数，输出 0/0，调用方按不可用处理。
static __inline void
RkgRatApprox (uint64_t Num, uint64_t Den, uint32_t MaxNum, uint32_t MaxDen, uint32_t *BestNum, uint32_t *BestDen)
{
  uint32_t LoP = 0u;
  uint32_t LoQ = 1u;
  uint32_t HiP = 1u;
  uint32_t HiQ = 0u;
  uint64_t E = Num;
  uint64_t F = Den;
  uint64_t K;
  uint64_t Lim;
  uint64_t U;

  if (Den == 0u || MaxDen == 0u) {
    *BestNum = 0u;
    *BestDen = 0u;
    return;
  }
  while (E != 0u) {
    if ((uint64_t)LoP + HiP > MaxNum || (uint64_t)LoQ + HiQ > MaxDen) {
      break;                                   // 中位分数超出上限
    }
    if (F <= E) {
      // 中位分数不大于 x：下界加 K 个上界。HiP 不会是 0（从 1 起只增），K×HiP 因此不超过 MaxNum − LoP。
      K   = E / F;
      Lim = (MaxNum - LoP) / HiP;
      if (Lim < K) {
        K = Lim;
      }
      if (HiQ != 0u) {
        Lim = (MaxDen - LoQ) / HiQ;
        if (Lim < K) {
          K = Lim;
        }
      }
      LoP += (uint32_t)K * HiP;
      LoQ += (uint32_t)K * HiQ;
      E   -= K * F;
    } else {
      // 中位分数大于 x：上界加 K 个下界，K 取使上界仍大于 x 的最大值。LoQ 不会是 0（从 1 起只增）。
      K   = (F - 1u) / E;
      Lim = (MaxDen - HiQ) / LoQ;
      if (Lim < K) {
        K = Lim;
      }
      if (LoP != 0u) {
        Lim = (MaxNum - HiP) / LoP;
        if (Lim < K) {
          K = Lim;
        }
      }
      HiP += (uint32_t)K * LoP;
      HiQ += (uint32_t)K * LoQ;
      F   -= K * E;
    }
  }
  // E 为 0：下界就是 x。HiQ 为 0：上界仍是无穷大（比值不小于 MaxNum，或 MaxNum 为 0），只有下界可取。
  if (E == 0u || HiQ == 0u) {
    *BestNum = LoP;
    *BestDen = LoQ;
    return;
  }
  U = E * HiQ;                                 // 与 F×LoQ 之和为 Den，比 U 与 Den − U 就是比 x − Lo 与 Hi − x
  if (U < Den - U || (U == Den - U && LoQ <= HiQ)) {
    *BestNum = LoP;
    *BestDen = LoQ;
  } else {
    *BestNum = HiP;
    *BestDen = HiQ;
  }
}

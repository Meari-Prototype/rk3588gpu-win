#!/usr/bin/env python3
# dp_v0pll_ref.py：V0PLL 选频的参考模型——单测里 V0PLL 那 12 行的期望值由它算出。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：DPA-OUT
#
# 输入是主线 Linux 的 CRU 头文件（drivers/clk/rockchip/clk-rk3588.c），频点表 rk3588_pll_rates 从它的
# RK3588_PLL_RATE(...) 行里取：频率、p、m、s、k 五列原样。算式与范围见同一目录的 clk-pll.c（Fout =
# ((m + k / 65536) * 24 MHz) / (p * 2^s)，整数分频只有 dclk_vop0_src 的 1～128 这一级）。
#
# 挑选规则与驱动里的 RkgDispCalcV0pllPick 相同（三档取舍，缺一不可）：
#   1. 只收输出不超过 600 MHz 的组合，相对误差不超过 0.5%；
#   2. 取误差最小者；
#   3. 误差相同时取分频小者，再相同取表里靠前者。
# 像素时钟超过 600 000 kHz 时报不可得：V0PLL 与分频给不出比 600 MHz 更高的 dclk，再近的频点也不是这个模式。
# 只按误差最小挑（不看分频、不看表的先后）会得到另一张表：108 000 kHz 选 1 188 MHz 分频 11 一类的组合也在
# 0.5% 以内，但它的分频比 216 MHz 分频 2 大。
#
# 用法（工作树根目录）：
#   python -I test\dp_v0pll_ref.py [clk-rk3588.c 的路径]
# 不给路径时读 <工作区>\ext-src\linux-mainline-typec-dp\drivers\clk\rockchip\clk-rk3588.c：工作区是仓库目录
# 的上一级（槽位与主仓库都在它下面），因此从本文件所在目录往上两级找。
# 输出：每个像素时钟一行，列出 V0PLL 的频率与 p、m、s、k、分频、CLKSEL_CON111 bit6:0 的值、实际 dclk 与相对
# 误差（保留三位小数的百分比），与单测表逐格相同。不可得的一行写 none。
import os
import re
import sys

# 选频的四个常量：dclk 上限、允许的相对误差、分频范围、像素时钟上限（与驱动同一组取值）。
DCLK_MAX_HZ = 600_000_000
ERR_MAX = 0.005
DIV_MIN = 1
DIV_MAX = 128
CLOCK_MAX_KHZ = 600_000

# 单测表的 12 个像素时钟，单位 kHz。
CLOCKS_KHZ = [25175, 65000, 108000, 138500, 148500, 154000, 241500, 297000, 533250, 594000, 600000, 601000]


def load_table(path):
  """回 [(rate_hz, p, m, s, k)]，按文件里的先后（表里的顺序就是最后的取舍依据）。"""
  with open(path, encoding='utf-8') as f:
    src = f.read()
  out = []
  for m in re.finditer(r'RK3588_PLL_RATE\((\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*(-?\d+)\)', src):
    rate, p, m_, s, k = (int(x) for x in m.groups())
    out.append((rate, p, m_, s, k))
  return out


def pick(table, clock_khz):
  """按三档取舍挑一个组合，回 (rate, p, m, s, k, div, dclk, err) 或 None（不可得）。"""
  if clock_khz > CLOCK_MAX_KHZ:
    return None
  tgt = clock_khz * 1000
  best = None
  for index, (rate, p, m, s, k) in enumerate(table):
    for div in range(DIV_MIN, DIV_MAX + 1):
      dclk = rate // div
      if dclk > DCLK_MAX_HZ:
        continue
      diff = abs(dclk - tgt)
      if diff > tgt * ERR_MAX:
        continue
      key = (diff, div, index)          # 误差、分频、表里的先后：越小越好
      if best is None or key < best[0]:
        best = (key, (rate, p, m, s, k, div, dclk, diff / tgt))
  return None if best is None else best[1]


def main():
  if len(sys.argv) > 1:
    path = sys.argv[1]
  else:
    here = os.path.dirname(os.path.abspath(__file__))
    path = os.path.join(here, '..', '..', 'ext-src', 'linux-mainline-typec-dp', 'drivers', 'clk', 'rockchip',
                        'clk-rk3588.c')
  table = load_table(os.path.normpath(path))
  print('table: %d pll rates from %s' % (len(table), os.path.basename(path)))
  print('clock khz | v0pll hz | p | m | s | k | div | clksel bit6:0 | dclk hz | err')
  for clock in CLOCKS_KHZ:
    got = pick(table, clock)
    if got is None:
      print('%9d | none' % clock)
      continue
    rate, p, m, s, k, div, dclk, err = got
    print('%9d | %d | %d | %d | %d | %d | %d | %d | %d | %.3f%%' %
          (clock, rate, p, m, s, k, div, div - 1, dclk, err * 100.0))
  return 0


if __name__ == '__main__':
  sys.exit(main())

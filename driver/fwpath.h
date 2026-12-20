// fwpath.h：固件文件的路径——由服务键 ImagePath 推出驱动库目录再拼固件文件名，以及判断 Parameters\FirmwarePath
// 是不是"没有覆盖"（等于两个 INF 写的旧缺省路径）。
// 文档：INS-HU-FW
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 用途：固件随驱动包装进驱动库（DIRID 13），与 rk3588gpu.sys 同目录。该目录名由系统在装包时按包内容起，INF 写不出绝对
// 路径，所以 Parameters\FirmwarePath 没有覆盖时，驱动按服务键 ImagePath（驱动库里 rk3588gpu.sys 的全路径）所在目录找固件。
// 这两条函数就是那一步的判定：一条比路径，一条拼同目录的文件名。
// 读者：driver/fw.c 的 GpuFwLoadFromFile（选路与日志）与 test/hosttest_core.c（主机自测）。两边的约束是编同一份
// 代码，所以函数写在头里，同 logring.h、diaginfo.h 的做法。
// 编译约束同 logring.h：不引用 ntddk.h / rk3588gpu.h，定宽整数取 rk3588gpu_wddm.h 的双模式定义。输入是宽字符数组与
// 字符数，不分配内存、不访问注册表、只解引用调用方给的指针。
// 外部规则见 docs/install/hot-update/firmware-store/README.md。
#pragma once

#include "rk3588gpu_wddm.h"

// 两条 NT 路径是不是同一条（ASCII 不分大小写，'/' 与 '\\' 当同一个分隔符）。Chars 是字符数，不含结尾 NUL。
// 返回 1 = 相同。任一条为空或字符数不同返回 0。
static __inline int
RkgFwPathSame (const uint16_t *A, uint32_t AChars, const uint16_t *B, uint32_t BChars)
{
  uint32_t i;

  if (A == 0 || B == 0 || AChars == 0 || AChars != BChars) {
    return 0;
  }
  for (i = 0; i < AChars; i++) {
    uint16_t a = (A[i] == (uint16_t)'/') ? (uint16_t)'\\' : A[i];
    uint16_t b = (B[i] == (uint16_t)'/') ? (uint16_t)'\\' : B[i];
    if (a >= (uint16_t)'A' && a <= (uint16_t)'Z') {
      a = (uint16_t)(a + 32u);
    }
    if (b >= (uint16_t)'A' && b <= (uint16_t)'Z') {
      b = (uint16_t)(b + 32u);
    }
    if (a != b) {
      return 0;
    }
  }
  return 1;
}

// 由一条全路径推出同目录下的另一个文件：取最后一个分隔符（含）之前的目录，接上 Name。
// 返回写进 Out 的字符数（不含结尾 NUL），调用者按它定长度；Out 里不写结尾 NUL。拼不出时返回 0：
// Path 或 Name 为空、Path 里没有分隔符（不是全路径）、结果超过 OutChars 个字符。
static __inline uint32_t
RkgFwPathSibling (const uint16_t *Path, uint32_t PathChars, const uint16_t *Name, uint32_t NameChars,
                  uint16_t *Out, uint32_t OutChars)
{
  uint32_t Dir;
  uint32_t Need;
  uint32_t i;

  if (Path == 0 || Name == 0 || Out == 0 || PathChars == 0 || NameChars == 0) {
    return 0;
  }
  for (Dir = PathChars; Dir > 0; Dir--) {
    if (Path[Dir - 1] == (uint16_t)'\\' || Path[Dir - 1] == (uint16_t)'/') {
      break;
    }
  }
  if (Dir == 0) {
    return 0;                                        // 没有分隔符：不是全路径，拼不出目录
  }
  Need = Dir + NameChars;
  if (Need > OutChars) {
    return 0;                                        // 装不下：调用者按拼不出处理
  }
  for (i = 0; i < Dir; i++) {
    Out[i] = Path[i];
  }
  for (i = 0; i < NameChars; i++) {
    Out[Dir + i] = Name[i];
  }
  return Need;
}

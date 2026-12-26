// dispout_ctm_calc.c：色彩变换矩阵的纯函数——核对、解成 Q16、生成 3D 查找表与 1D 表、恒等判定。
// 文档：DSP-HDR-CTM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 系统的接口、VOP2 的寄存器、合成方法与误差见 [DSP-HDR-CTM]。
// 本文件不包含 rk3588gpu.h/ntddk.h，类型用 uint32_t 等，才能进主机单测 test/run-disp.ps1 的 hosttest_ctm。
// 内核不做浮点运算：float 只读 IEEE 754 位型，换算与求值都在整数域。
// 1D 表的打包与恒等判定复用 dispout_calc.c 的两个纯函数（RkgDispCalcGammaPack、RkgDispCalcGammaRampIsIdentity）：原型取
// dispout_calc.h 的生成段，本文件不包含带内核头的 dispout.h，在包含之前定义 RKG_DISP_CALC_PROTOTYPES 展开那一段
// （与 test/hosttest_ctm.c 同一做法），原型只有那一份。
#ifndef RKG_DISP_CALC_PROTOTYPES
#define RKG_DISP_CALC_PROTOTYPES   // 展开 dispout_calc.h 的原型段（主机可编，不含内核头）
#endif
#include "dispout_ctm.h"
#include "dispout_calc.h"   // RkgDispCalcGammaPack、RkgDispCalcGammaRampIsIdentity（生成段）

// 一个 float 位型解成有符号 S15.16 定点（1 位符号、15 位整数、16 位小数；1.0 = 65536）。矩阵元素与 ScalarMultiplier
// 用它：SDK 与微软文档都没有限定这两类值的值域（[SDK: d3dukmdt.h] 只有 float 的定义），
// 色域转换矩阵常含负系数与大于 1 的系数。
// 拒绝 NaN、无穷与绝对值不小于 32768 的数（超出 S15.16 的范围）。±0 与非规格化数解成 0。按绝对值四舍五入到 1/65536。
static uint32_t
RkgDispCtmFloatS16 (uint32_t Bits, int32_t *Out)
{
  uint32_t Sign = Bits >> 31;
  uint32_t Exp = (Bits >> 23) & 0xFFu;
  uint32_t Sig;
  uint64_t Mag;

  if (Exp == 0xFFu) {
    return 0u;                              // NaN 与两个无穷
  }
  if (Exp == 0u) {
    *Out = 0;                               // ±0 与非规格化数：都小于半个 Q16 单位
    return 1u;
  }
  if (Exp >= 127u + 15u) {
    return 0u;                              // 绝对值不小于 32768：超出 S15.16 的范围
  }
  Sig = 0x800000u | (Bits & 0x7FFFFFu);     // 24 位有效数，值 = Sig * 2^(Exp - 150)，Q16 = Sig * 2^(Exp - 134)
  if (Exp >= 134u) {
    Mag = (uint64_t)Sig << (Exp - 134u);    // Exp 至多 141：至多 2^31 - 2^7
  } else if (134u - Exp > 24u) {
    Mag = 0u;                               // 小于半个 Q16 单位
  } else {
    Mag = ((uint64_t)Sig + (1ull << (133u - Exp))) >> (134u - Exp);
  }
  if (Mag > 0x7FFFFFFFull) {
    return 0u;                              // 舍入之后到了 32768：同样超出
  }
  *Out = (Sign != 0u) ? -(int32_t)Mag : (int32_t)Mag;
  return 1u;
}

// 一个 float 位型解成 [0, 1] 的无符号 Q16。1D 表的分量用它：1D 表是每个分量 [0, 1] 的查找表。NaN、无穷、负数与
// 大于 1 的数都拒绝（返回 0）。0、正的非规格化数与 ±0 解成 0；正好 1.0 解成 65536。四舍五入到 Q16。
static uint32_t
RkgDispCtmFloatUnit (uint32_t Bits, uint32_t *Out)
{
  uint32_t Sign = Bits >> 31;
  uint32_t Exp = (Bits >> 23) & 0xFFu;
  uint32_t Mant = Bits & 0x7FFFFFu;
  uint32_t Sig;
  uint32_t Shift;

  if (Exp == 0xFFu) {
    return 0u;                              // NaN 与两个无穷
  }
  if (Exp == 0u) {
    if (Sign != 0u && Mant != 0u) {
      return 0u;                            // 负的非规格化数小于 0
    }
    *Out = 0u;                              // ±0 与正的非规格化数
    return 1u;
  }
  if (Sign != 0u) {
    return 0u;                              // 负数不在 [0, 1]
  }
  if (Exp > 127u) {
    return 0u;                              // 2.0 及以上
  }
  if (Exp == 127u) {
    if (Mant != 0u) {
      return 0u;                            // 1.0 与 2.0 之间
    }
    *Out = RKG_DISP_CTM_ONE_Q16;            // 正好 1.0
    return 1u;
  }
  Sig = 0x800000u | Mant;                   // 24 位有效数，值 = Sig * 2^(Exp - 150)
  Shift = 134u - Exp;                       // Q16 = Sig * 2^(Exp - 134)
  if (Shift > 24u) {
    *Out = 0u;                              // 小于半个 Q16 单位，四舍五入为 0
    return 1u;
  }
  *Out = (uint32_t)(((uint64_t)Sig + (1ull << (Shift - 1u))) >> Shift);
  return 1u;
}

// 按（类型，DataSize，数据指针）判可用与拒因。顺序固定：先类型，再数据指针，最后 DataSize。
// 类型 0、1 不看数据（SDK 约定这时 DataSize 为 0、指针为空）。
uint32_t
RkgDispCtmCheck (uint32_t Type, uint64_t DataSize, const void *Data)
{
  if (Type == 0u || Type == 1u) {
    return RKG_DISP_CTM_DEFAULT;
  }
  if (Type == 5u) {
    return RKG_DISP_CTM_UNSUPPORTED;
  }
  if (Type != 4u) {
    return RKG_DISP_CTM_BAD_TYPE;
  }
  if (Data == NULL) {
    return RKG_DISP_CTM_BAD_DATA;
  }
  return (DataSize == RKG_DISP_CTM_SIZE_3X4) ? RKG_DISP_CTM_OK : RKG_DISP_CTM_BAD_SIZE;
}

// 12 个矩阵元素与 ScalarMultiplier 解成 S15.16 定点。先全部解到局部变量，全部通过才写 Out，因此拒绝时 Out 一个字段都
// 不写；*BadWord（可空）写第一个被拒的 32 位字的下标（0～11 矩阵、12 ScalarMultiplier）。
uint32_t
RkgDispCtmDecodeMatrix (const void *Data, RKG_DISP_CTM_Q16 *Out, uint32_t *BadWord)
{
  const uint32_t *Bits = (const uint32_t *)Data;
  int32_t  Element[RKG_DISP_CTM_MATRIX_FLOATS];
  int32_t  Scalar;
  uint32_t I;

  if (Data == NULL || Out == NULL) {
    return 0u;
  }
  for (I = 0; I < RKG_DISP_CTM_MATRIX_FLOATS; I++) {
    if (RkgDispCtmFloatS16(Bits[I], &Element[I]) == 0u) {
      if (BadWord != NULL) {
        *BadWord = I;
      }
      return 0u;
    }
  }
  if (RkgDispCtmFloatS16(Bits[RKG_DISP_CTM_SCALAR_WORD], &Scalar) == 0u) {
    if (BadWord != NULL) {
      *BadWord = RKG_DISP_CTM_SCALAR_WORD;
    }
    return 0u;
  }
  for (I = 0; I < RKG_DISP_CTM_MATRIX_FLOATS; I++) {
    Out->Matrix[I / 4u][I % 4u] = Element[I];
  }
  Out->Scalar = Scalar;
  return 1u;
}

// 第一个口是 VP2（17³），第二个口是 VP1（9³）。端口号越界返回 0。
uint32_t
RkgDispCtmGrid (uint32_t Port)
{
  if (Port == 0u) {
    return RKG_DISP_CTM_GRID_17;
  }
  if (Port == 1u) {
    return RKG_DISP_CTM_GRID_9;
  }
  return 0u;
}

// 每两个表项打包成 4 个 32 位字；项数为奇数时最后一项单独占 16 字节。
uint32_t
RkgDispCtmWords (uint32_t Grid)
{
  uint32_t Entries;

  if (Grid == RKG_DISP_CTM_GRID_9) {
    Entries = RKG_DISP_CTM_ENTRIES_9;
  } else if (Grid == RKG_DISP_CTM_GRID_17) {
    Entries = RKG_DISP_CTM_ENTRIES_17;
  } else {
    return 0u;
  }
  return ((Entries + 1u) / 2u) * 4u;
}

// 一项的三个 12 位分量。有符号求值：Acc = 各系数乘输入之和（Q32，绝对值小于 2^50），再乘 ScalarMultiplier（Q16）回到
// Q16，最后夹到 [0, 1] 量化成 12 位。Acc 乘 Scalar 可能超过 64 位，按 Acc 的高低 32 位分两段乘：低段乘积绝对值小于
// 2^63、高段小于 2^49，各自不溢出。右移是算术右移（向负无穷），舍入加半个单位。
static void
RkgDispCtmEval (const RKG_DISP_CTM_Q16 *Matrix, uint32_t Rq, uint32_t Gq, uint32_t Bq, uint32_t *Value)
{
  uint32_t C;

  for (C = 0; C < 3u; C++) {
    int64_t Acc = (int64_t)Matrix->Matrix[C][0] * (int64_t)Rq + (int64_t)Matrix->Matrix[C][1] * (int64_t)Gq +
                  (int64_t)Matrix->Matrix[C][2] * (int64_t)Bq +
                  (int64_t)Matrix->Matrix[C][3] * (int64_t)RKG_DISP_CTM_ONE_Q16;
    int64_t Hi = Acc >> 32;                                   // 带符号的高段
    int64_t Lo = (int64_t)(uint32_t)(Acc & 0xFFFFFFFFll);     // 非负的低段
    int64_t Q16 = Hi * (int64_t)Matrix->Scalar + ((Lo * (int64_t)Matrix->Scalar + (1ll << 31)) >> 32);

    if (Q16 < 0) {
      Q16 = 0;
    }
    if (Q16 > (int64_t)RKG_DISP_CTM_ONE_Q16) {
      Q16 = (int64_t)RKG_DISP_CTM_ONE_Q16;
    }
    Value[C] = (uint32_t)(((uint64_t)Q16 * RKG_DISP_CTM_FULL12 + 32768u) >> 16);
  }
}

// 两个表项按厂商的打包格式写 4 个字：前三个字放两项的 12 位分量，第 4 个字写 0。
static void
RkgDispCtmPackPair (uint32_t *Out, const uint32_t *First, const uint32_t *Second)
{
  Out[0] = (First[0] & 0xFFFu) | ((First[1] & 0xFFFu) << 12) | ((First[2] & 0xFFu) << 24);
  Out[1] = ((First[2] >> 8) & 0xFu) | ((Second[0] & 0xFFFu) << 4) | ((Second[1] & 0xFFFu) << 16) |
           ((Second[2] & 0xFu) << 28);
  Out[2] = (Second[2] >> 4) & 0xFFu;
  Out[3] = 0u;
}

// 项数为奇数时最后一项单独占 16 字节：第一个字放完整的 R、G 与 B 的低 8 位，第二个字放 B 的高 4 位。
static void
RkgDispCtmPackSingle (uint32_t *Out, const uint32_t *Value)
{
  Out[0] = (Value[0] & 0xFFFu) | ((Value[1] & 0xFFFu) << 12) | ((Value[2] & 0xFFu) << 24);
  Out[1] = (Value[2] >> 8) & 0xFu;
  Out[2] = 0u;
  Out[3] = 0u;
}

// 生成整张 3D 表。网格点按 i / (Grid − 1) 均匀划分：9 与 17 都能整除 65536，网格点的 Q16 值没有舍入误差。
// 矩阵是线性函数，三线性插值在网格点上等于函数本身，因此这一步不引入插值误差。
uint32_t
RkgDispCtmBuild3D (const RKG_DISP_CTM_Q16 *Matrix, uint32_t Grid, uint32_t *Out)
{
  uint32_t Step;
  uint32_t B;
  uint32_t G;
  uint32_t R;
  uint32_t Word = 0;
  uint32_t Pending[3];
  uint32_t HavePending = 0u;

  if (Matrix == NULL || Out == NULL || RkgDispCtmWords(Grid) == 0u) {
    return 0u;
  }
  Step = RKG_DISP_CTM_ONE_Q16 / (Grid - 1u);
  for (B = 0; B < Grid; B++) {
    for (G = 0; G < Grid; G++) {
      for (R = 0; R < Grid; R++) {
        uint32_t Value[3];

        RkgDispCtmEval(Matrix, R * Step, G * Step, B * Step, Value);
        if (HavePending == 0u) {
          Pending[0] = Value[0];
          Pending[1] = Value[1];
          Pending[2] = Value[2];
          HavePending = 1u;
        } else {
          RkgDispCtmPackPair(&Out[Word], Pending, Value);
          Word += 4u;
          HavePending = 0u;
        }
      }
    }
  }
  if (HavePending != 0u) {
    RkgDispCtmPackSingle(&Out[Word], Pending);
    Word += 4u;
  }
  return (Word == RkgDispCtmWords(Grid)) ? 1u : 0u;
}

// 一个口 3d_lut_mst 的扫描地址：未就绪（Ready = 0）写缓冲的物理地址 Pa，就绪写映射到的自管 IOVA。缓冲页有没有映射好
// 由调用者先做，本函数只按就绪状态选地址。Addr 为空时返回 0，不写。
uint32_t
RkgDispCalcCtmMst (uint32_t Ready, uint64_t Pa, uint64_t Iova, uint64_t *Addr)
{
  if (Addr == NULL) {
    return 0u;
  }
  *Addr = (Ready != 0u) ? Iova : Pa;
  return 1u;
}

// 把 4096 项降为 1024 项。先逐项核对被取到的分量，全部通过才写输出，因此拒绝时 Out 一个字节都不写。
// 第 i 项取源表的第 i × 4095 / 1023 项：两端正好取到第 0 项与第 4095 项，恒等斜坡降采样后仍是恒等表。
uint32_t
RkgDispCtmBuild1D (const void *Data, uint32_t *Out, uint32_t *BadWord)
{
  const uint32_t *Lut;
  uint32_t I;
  uint32_t C;

  if (Data == NULL || Out == NULL) {
    return 0u;
  }
  Lut = (const uint32_t *)Data + RKG_DISP_CTM_LUT1D_WORD;
  for (I = 0; I < RKG_DISP_CTM_LUT1D_OUT; I++) {
    uint32_t Src = (I * (RKG_DISP_CTM_LUT1D_IN - 1u)) / (RKG_DISP_CTM_LUT1D_OUT - 1u);

    for (C = 0; C < 3u; C++) {
      uint32_t Q16;

      if (RkgDispCtmFloatUnit(Lut[Src * 3u + C], &Q16) == 0u) {
        if (BadWord != NULL) {
          *BadWord = RKG_DISP_CTM_LUT1D_WORD + Src * 3u + C;
        }
        return 0u;
      }
    }
  }
  for (I = 0; I < RKG_DISP_CTM_LUT1D_OUT; I++) {
    uint32_t Src = (I * (RKG_DISP_CTM_LUT1D_IN - 1u)) / (RKG_DISP_CTM_LUT1D_OUT - 1u);
    uint32_t Value[3];

    for (C = 0; C < 3u; C++) {
      uint32_t Q16;

      (void)RkgDispCtmFloatUnit(Lut[Src * 3u + C], &Q16);
      Value[C] = (Q16 * (RKG_DISP_CTM_LUT1D_OUT - 1u) + 32768u) >> 16;
    }
    Out[I] = RkgDispCalcGammaPack(Value[0], Value[1], Value[2]);
  }
  return 1u;
}

// 矩阵为单位矩阵、ScalarMultiplier 为 1.0 且 1D 表为恒等斜坡时返回 1。这时两张表都可以关闭。
uint32_t
RkgDispCtmIsIdentity (const RKG_DISP_CTM_Q16 *Matrix, const uint32_t *Lut1024)
{
  uint32_t Row;
  uint32_t Col;

  if (Matrix == NULL || Lut1024 == NULL) {
    return 0u;
  }
  if (Matrix->Scalar != (int32_t)RKG_DISP_CTM_ONE_Q16) {
    return 0u;
  }
  for (Row = 0; Row < 3u; Row++) {
    for (Col = 0; Col < 4u; Col++) {
      int32_t Want = (Row == Col) ? (int32_t)RKG_DISP_CTM_ONE_Q16 : 0;

      if (Matrix->Matrix[Row][Col] != Want) {
        return 0u;
      }
    }
  }
  return RkgDispCalcGammaRampIsIdentity(Lut1024, RKG_DISP_CTM_LUT1D_OUT);
}

// 快照写回与执行层关表：清掉两位使能，其它位保留。
uint32_t
RkgDispCtmSnapCtrl (uint32_t Ctrl)
{
  return Ctrl & ~(RKG_DISP_CTM_3D_LUT_EN | RKG_DISP_CTM_3D_LUT_UPDATE_EN);
}

// 装表那一笔：置两位使能，其它位保留。
uint32_t
RkgDispCtmCtrlInstall (uint32_t Ctrl)
{
  return RkgDispCtmSnapCtrl(Ctrl) | RKG_DISP_CTM_3D_LUT_EN | RKG_DISP_CTM_3D_LUT_UPDATE_EN;
}

// 提交生效之后：只清更新位。
uint32_t
RkgDispCtmCtrlIdle (uint32_t Ctrl)
{
  return Ctrl & ~RKG_DISP_CTM_3D_LUT_UPDATE_EN;
}

// 3D 表控制寄存器的位 8：装表提交生效之后由硬件置起，软件没有写过它。开发板实测两个口都是写 0x215、读回 0x315。
// 厂商驱动只定义了这个寄存器的位 0（cubic_lut_en）与位 2（cubic_lut_update_en），写入只按软件副本 regsbak
// 读改写，写完从不读回这个寄存器 [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:2896-2897、2961-2962]
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:1325-1349]；位 8 的名称与含义在厂商与主线源码里都查不到，
// 按硬件置起的状态位处理 [推断]。
#define RKG_DISP_CTM_3D_LUT_HW_STATUS  0x00000100u

// 读回核对比较的位：两位使能与位 8 以外的位。两位使能由本驱动写、单独判；位 8 由硬件置起，不参与比较。
#define RKG_DISP_CTM_3D_LUT_CMP_MASK   \
  (~(RKG_DISP_CTM_3D_LUT_EN | RKG_DISP_CTM_3D_LUT_UPDATE_EN | RKG_DISP_CTM_3D_LUT_HW_STATUS))

// 读回核对：两位使能都必须在，比较掩码内的位与写前相同。
// 位 2（cubic_lut_update_en）不自清，因此读回里必须还在：手册把这一位写成电平（"Update the LUT of 3d_lut.
// 1'b0: Disable / 1'b1: Enable"），没有自清的说法 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13135-13170]；
// 厂商的 vop2_crtc_atomic_cubic_lut_set 装表时置 1、vop2_crtc_atomic_update 在没有颜色变化的提交里由软件清 0，
// 从不轮询这一位 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c]；开发板实测写 0x215 读回 0x315，
// 位 2 仍在。位 2 没读回，说明这一笔没落进影子寄存器，按没装上处理。
uint32_t
RkgDispCtmCtrlCheck (uint32_t Before, uint32_t Readback)
{
  if ((Readback & (RKG_DISP_CTM_3D_LUT_EN | RKG_DISP_CTM_3D_LUT_UPDATE_EN)) !=
      (RKG_DISP_CTM_3D_LUT_EN | RKG_DISP_CTM_3D_LUT_UPDATE_EN)) {
    return 0u;
  }
  return ((Readback & RKG_DISP_CTM_3D_LUT_CMP_MASK) == (Before & RKG_DISP_CTM_3D_LUT_CMP_MASK)) ? 1u : 0u;
}

// 执行层的处置：关表请求且表关着时不动；口不在出帧时只记待装；其余写寄存器。
uint32_t
RkgDispCtmPortAction (uint32_t Live, uint32_t WantOff, uint32_t On)
{
  if (WantOff != 0u && On == 0u) {
    return RKG_DISP_CTM_ACT_NOTHING;
  }
  if (Live == 0u) {
    return RKG_DISP_CTM_ACT_STORE;
  }
  return RKG_DISP_CTM_ACT_WRITE;
}

// 结果码归类：只记待装（STANDBY）与装上、同一内容、已关一样算成功。
uint32_t
RkgDispCtmResultClass (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_CTM_OK:
    case RKG_DISP_CTM_SAME:
    case RKG_DISP_CTM_OFF_OK:
    case RKG_DISP_CTM_STANDBY:
      return RKG_DISP_CTM_CLASS_OK;
    case RKG_DISP_CTM_NO_BUFFER:
    case RKG_DISP_CTM_NO_WINDOW:
    case RKG_DISP_CTM_SWITCH_OFF:
      return RKG_DISP_CTM_CLASS_UNSUPPORTED;
    case RKG_DISP_CTM_NO_MAPPING:
      return RKG_DISP_CTM_CLASS_FAIL;
    default:
      return RKG_DISP_CTM_CLASS_FAIL;
  }
}

// 结果码的英文名（日志与单测共用）。
const char *
RkgDispCtmReason (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_CTM_OK:
      return "usable";
    case RKG_DISP_CTM_DEFAULT:
      return "default ramp (type 0 or 1): no table";
    case RKG_DISP_CTM_UNSUPPORTED:
      return "matrix v2 (type 5) is not supported in this batch";
    case RKG_DISP_CTM_BAD_TYPE:
      return "not a 3x4 color transform matrix (type 4)";
    case RKG_DISP_CTM_BAD_SIZE:
      return "DataSize does not match the 3x4 color transform (49204)";
    case RKG_DISP_CTM_BAD_DATA:
      return "color transform data pointer is null";
    case RKG_DISP_CTM_BAD_ARG:
      return "color transform output buffer is null";
    case RKG_DISP_CTM_BAD_VALUE:
      return "a matrix element or the scalar multiplier is NaN, infinite or not within +-32768, or a 1D table "
             "entry is NaN, infinite or outside 0..1";
    case RKG_DISP_CTM_BAD_PORT:
      return "port is out of range";
    case RKG_DISP_CTM_NO_BUFFER:
      return "no 3D LUT buffer for this port (allocation failed or the port is not reported)";
    case RKG_DISP_CTM_NO_WINDOW:
      return "the vop2 window is not mapped";
    case RKG_DISP_CTM_STANDBY:
      return "the port is in standby, the table is kept pending for the next light-up";
    case RKG_DISP_CTM_CFG_TIMEOUT:
      return "the port cfg_done did not self clear within the budget";
    case RKG_DISP_CTM_READBACK:
      return "the 3D LUT control register readback does not match the write";
    case RKG_DISP_CTM_SWITCH_OFF:
      return "ColorTransform is not 1: no allocation and no 3D LUT register access";
    case RKG_DISP_CTM_SAME:
      return "the same matrix is already installed, only the count changed";
    case RKG_DISP_CTM_OFF_OK:
      return "the 3D LUT is off";
    case RKG_DISP_CTM_NO_MAPPING:
      return "the 3D LUT buffer could not be mapped into the VOP page table at the port's iova";
    default:
      return "unknown";
  }
}

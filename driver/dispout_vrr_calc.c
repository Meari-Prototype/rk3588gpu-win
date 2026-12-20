// dispout_vrr_calc.c：可变刷新率、呈现时长与周期帧通知的纯函数——链路能力、最长帧、不撕裂翻页的写入值、
// 当前行连读、可达时长、周期帧通知的行号与句柄。
// 文档：DSP-SCAN-VRR、DSP-SCAN-PDUR、DSP-SCAN-PFN
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 判定规则见 docs/display/scanout/vrr/design.md、docs/display/scanout/present-duration/design.md 与 docs/display/scanout/periodic-frame/design.md；
// 系统的接口见 d3dkmddi.h 的 DXGK_PLANE_SPECIFIC_INPUT_FLAGS、DXGKARG_SETVIDPNSOURCEADDRESS 与
// DXGKARG_CREATEPERIODICFRAMENOTIFICATION；EDID 的范围照 Linux drm_edid.c 的 get_monitor_range；
// VOP2 的 dsp_vtotal 与 dsp_vcnt 见 RK3588 TRM 第二册第 7 章。
// 本文件不包含 rk3588gpu.h/ntddk.h，可在 x64 用户态编译（test/run-disp.ps1 的 hosttest_vrr）。
#include "dispout_vrr.h"

// 量都按 64 位无符号算：像素时钟 × 10^6 与 时长 × 像素时钟 在 32 位下会溢出。
#define RKG_VRR_HZ_TO_MILLIHZ     1000u

// ---- 开关 -------------------------------------------------------------------------------------------------------------
// 两个开关共用。只认 0 与 1：注册表里没有这个值（Present = 0）与值 0 都取 0；其它值取 0 并置 Invalid，
// 原因由调用方写（取值超出 0、1）。归一规则与 feature_calc.c 的 RkgFeatureProbeNormalize 相同：只有 1 算打开。
uint32_t
RkgVrrCalcSwitch (uint32_t Present, uint32_t Value, uint32_t *Invalid)
{
  if (Invalid != NULL) {
    *Invalid = 0u;
  }
  if (Present == 0u || Value == 0u) {
    return 0u;
  }
  if (Value == 1u) {
    return 1u;
  }
  if (Invalid != NULL) {
    *Invalid = 1u;
  }
  return 0u;
}

// ---- EDID 的范围 ------------------------------------------------------------------------------------------------------
// 描述符从字节 54 起，每个 18 字节、共 4 个。像素时钟的 10 kHz 字段为 0 且 tag 为 0xFD 的是范围描述符。
// 字节 4 是 +255 偏移位（bit0 给最低、bit1 给最高），字节 5、6 是 1 Hz 单位的垂直频率，字节 10 是标志。
// 照 drm_edid.c 的 get_monitor_range：只认 EDID 1.4、特征字节 bit0 与标志 0x01。
uint32_t
RkgVrrCalcEdidRange (const uint8_t *Edid, uint32_t Len, RKG_VRR_EDID_RANGE *Out)
{
  uint32_t Found = 0u;
  uint32_t Index;
  const uint8_t *Range = NULL;

  if (Out == NULL) {
    return 0u;
  }
  Out->Major = 0u;
  Out->Minor = 0u;
  Out->Features = 0u;
  Out->Continuous = 0u;
  Out->HasRange = 0u;
  Out->Flags = 0u;
  Out->Offsets = 0u;
  Out->MinHz = 0u;
  Out->MaxHz = 0u;
  Out->Reason = RKG_VRR_REASON_BAD_EDID;
  if (Edid == NULL || Len < 128u) {
    return 0u;
  }
  Out->Major = Edid[18];
  Out->Minor = Edid[19];
  Out->Features = Edid[24];
  Out->Continuous = Edid[24] & 0x01u;
  for (Index = 0u; Index < 4u; Index++) {
    const uint8_t *Desc = &Edid[54u + 18u * Index];

    if (Desc[0] == 0u && Desc[1] == 0u && Desc[3] == 0xFDu && Found == 0u) {
      Found = 1u;
      Range = Desc;
    }
  }
  if (Range != NULL) {
    uint32_t Min = Range[5];
    uint32_t Max = Range[6];

    Out->HasRange = 1u;
    Out->Flags = Range[10];
    Out->Offsets = Range[4];
    if ((Range[4] & 0x01u) != 0u) {
      Min += 255u;
    }
    if ((Range[4] & 0x02u) != 0u) {
      Max += 255u;
    }
    Out->MinHz = Min;
    Out->MaxHz = Max;
  }
  // 判定次序：版本 → 连续频率 → 有没有范围描述符 → 标志。第一个不成立的原因就是结论。
  if (Out->Major != 1u || Out->Minor < 4u) {
    Out->Reason = RKG_VRR_REASON_EDID_BELOW_1_4;
    return 0u;
  }
  if (Out->Continuous == 0u) {
    Out->Reason = RKG_VRR_REASON_NO_CONTINUOUS;
    return 0u;
  }
  if (Found == 0u) {
    Out->Reason = RKG_VRR_REASON_NO_RANGE;
    return 0u;
  }
  if (Out->Flags != 0x01u) {
    Out->Reason = RKG_VRR_REASON_NOT_LIMITS_ONLY;
    return 0u;
  }
  Out->Reason = RKG_VRR_REASON_OK;
  return 1u;
}

// ---- HF-VSDB 的 VRRmin 与 VRRmax --------------------------------------------------------------------------------------
// CTA 扩展块（tag 0x02）从字节 2 起是数据块的末尾偏移，数据块从字节 4 起，每块一个 tag/长度字节。
// HDMI Forum VSDB 是 tag 3、OUI D8 5D C4；它的载荷第 8 字节的 [5:0] 是 VRRmin，[7:6] 与第 9 字节是 VRRmax。
// 这两个值只写日志：本包对 HDMI 口一律判不支持，DP 口的范围来自 EDID 的范围描述符。
uint32_t
RkgVrrCalcHfVsdbVrr (const uint8_t *Edid, uint32_t Len, uint32_t *Min, uint32_t *Max)
{
  uint32_t Block;

  if (Min != NULL) {
    *Min = 0u;
  }
  if (Max != NULL) {
    *Max = 0u;
  }
  if (Edid == NULL) {
    return 0u;
  }
  for (Block = 1u; Block < Len / 128u; Block++) {
    const uint8_t *Base = &Edid[128u * Block];
    uint32_t End;
    uint32_t Pos;

    if (Base[0] != 0x02u) {
      continue;
    }
    End = Base[2];
    if (End > 127u) {
      End = 127u;
    }
    for (Pos = 4u; Pos + 1u < End;) {
      uint32_t Tag = Base[Pos] >> 5;
      uint32_t Paylen = Base[Pos] & 0x1Fu;

      if (Pos + 1u + Paylen > 128u) {
        break;
      }
      if (Tag == 3u && Paylen >= 3u && Base[Pos + 1u] == 0xD8u && Base[Pos + 2u] == 0x5Du &&
          Base[Pos + 3u] == 0xC4u) {
        uint32_t Byte9 = (Paylen >= 9u) ? Base[Pos + 1u + 8u] : 0u;
        uint32_t Byte10 = (Paylen >= 10u) ? Base[Pos + 1u + 9u] : 0u;

        if (Min != NULL) {
          *Min = Byte9 & 0x3Fu;
        }
        if (Max != NULL) {
          *Max = (((Byte9 >> 6) & 0x03u) << 8) | Byte10;
        }
        return 1u;
      }
      Pos += 1u + Paylen;
    }
  }
  return 0u;
}

// ---- 链路能力 ---------------------------------------------------------------------------------------------------------
// 判定次序见头文件的注释。范围宽度按 EDID 给的两个 1 Hz 值算，成立时换成毫赫兹。
uint32_t
RkgVrrCalcCaps (const RKG_VRR_CAPS_IN *In, RKG_VRR_CAPS *Out)
{
  uint32_t Reason;

  if (In == NULL || Out == NULL) {
    return 0u;
  }
  Out->Capable = 0u;
  Out->MinMilliHz = 0u;
  Out->MaxMilliHz = 0u;
  if (In->Switch != 1u) {
    Reason = RKG_VRR_REASON_SWITCH_OFF;
  } else if (In->HasEdid == 0u) {
    Reason = RKG_VRR_REASON_NO_EDID;
  } else if (In->Link == RKG_VRR_LINK_HDMI) {
    Reason = RKG_VRR_REASON_HDMI;
  } else if (In->MsaIgnore == 0u) {
    Reason = RKG_VRR_REASON_NO_MSA_IGNORE;
  } else {
    Reason = In->Edid.Reason;
    if (Reason == RKG_VRR_REASON_OK) {
      if (In->Edid.MaxHz <= In->Edid.MinHz + RKG_VRR_MIN_SPAN_HZ) {
        Reason = RKG_VRR_REASON_RANGE_TOO_NARROW;
      } else {
        Out->Capable = 1u;
        Out->MinMilliHz = In->Edid.MinHz * RKG_VRR_HZ_TO_MILLIHZ;
        Out->MaxMilliHz = In->Edid.MaxHz * RKG_VRR_HZ_TO_MILLIHZ;
      }
    }
  }
  Out->Reason = Reason;
  return Out->Capable;
}

const char *
RkgVrrCalcCapsReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_VRR_REASON_OK:
      return "ok";
    case RKG_VRR_REASON_SWITCH_OFF:
      return "switch off";
    case RKG_VRR_REASON_NO_EDID:
      return "no edid";
    case RKG_VRR_REASON_HDMI:
      return "hdmi vrr not implemented";
    case RKG_VRR_REASON_NO_MSA_IGNORE:
      return "no msa timing ignore";
    case RKG_VRR_REASON_EDID_BELOW_1_4:
      return "edid below 1.4";
    case RKG_VRR_REASON_NO_CONTINUOUS:
      return "no continuous frequency";
    case RKG_VRR_REASON_NO_RANGE:
      return "no range descriptor";
    case RKG_VRR_REASON_NOT_LIMITS_ONLY:
      return "range descriptor is not limits-only";
    case RKG_VRR_REASON_RANGE_TOO_NARROW:
      return "range too narrow";
    case RKG_VRR_REASON_BAD_EDID:
      return "edid too short";
    default:
      return "unknown";
  }
}

// ---- 最长帧与当前行 ---------------------------------------------------------------------------------------------------
uint32_t
RkgVrrCalcVtotalMax (uint32_t PclkKhz, uint32_t Htotal, uint32_t Vnom, uint32_t MinMilliHz)
{
  uint64_t Num;
  uint64_t Total;

  if (PclkKhz == 0u || Htotal == 0u || MinMilliHz == 0u || Vnom > RKG_VRR_VTOTAL_LIMIT) {
    return 0u;
  }
  Num = (uint64_t)PclkKhz * 1000000ull;
  Total = Num / ((uint64_t)Htotal * MinMilliHz);
  if (Total < Vnom) {
    Total = Vnom;
  }
  if (Total > RKG_VRR_VTOTAL_LIMIT) {
    Total = RKG_VRR_VTOTAL_LIMIT;
  }
  return (uint32_t)Total;
}

// 名义模式已经高于链路范围：可变刷新率只能把帧拉长，超过最高频率的模式按不支持处理。
uint32_t
RkgVrrCalcAboveRange (uint32_t PclkKhz, uint32_t Htotal, uint32_t Vnom, uint32_t MaxMilliHz)
{
  uint64_t ModeMilliHz;

  if (PclkKhz == 0u || Htotal == 0u || Vnom == 0u || MaxMilliHz == 0u) {
    return 0u;
  }
  // 刷新率（毫赫兹）= 像素时钟 kHz × 10^6 / (htotal × vtotal)：1 kHz = 1000 Hz、1 Hz = 1000 mHz。
  ModeMilliHz = ((uint64_t)PclkKhz * 1000000ull) / ((uint64_t)Htotal * Vnom);
  return (ModeMilliHz > MaxMilliHz) ? 1u : 0u;
}

// 两次读数之间允许的最大差：计数器在扫描期间只会加一（相邻两次读同一行时差为 0）。
uint32_t
RkgVrrCalcVcntPick (uint32_t A, uint32_t B, uint32_t *Ok)
{
  uint32_t Diff = (B - A) & RKG_VRR_VCNT_MASK;

  if (Ok != NULL) {
    *Ok = (Diff <= 1u) ? 1u : 0u;
  }
  return B;
}

// 非名义模式下的扫描行：dsp_vcnt 数的是整帧，场有效区的第一行是 VactSt，所以行号要减掉它。
// 落在场有效区之外（垂直同步与前后肩，拉长的那一段也在其中）时报最后一个有效行并置消隐，与 RkgDispCalcScanLine 相同。
uint32_t
RkgVrrCalcScanLine (uint32_t Vcnt, uint32_t VactSt, uint32_t ActiveLines, uint32_t *ScanLine,
                    uint32_t *InVerticalBlank)
{
  if (ScanLine != NULL) {
    *ScanLine = 0u;
  }
  if (InVerticalBlank != NULL) {
    *InVerticalBlank = 0u;
  }
  if (ScanLine == NULL || InVerticalBlank == NULL || ActiveLines == 0u) {
    return 0u;
  }
  if (Vcnt >= VactSt && Vcnt - VactSt < ActiveLines) {
    *ScanLine = Vcnt - VactSt;
    return 1u;
  }
  *InVerticalBlank = 1u;
  *ScanLine = ActiveLines - 1u;
  return 1u;
}

// ---- 不撕裂立即翻页 ---------------------------------------------------------------------------------------------------
uint32_t
RkgVrrCalcNoTear (uint32_t Line, uint32_t Vnom, uint32_t VtotalMax, uint32_t Guard, uint32_t *Vtotal)
{
  if (Vtotal != NULL) {
    *Vtotal = 0u;
  }
  if (Line + Guard <= Vnom) {
    if (Vtotal != NULL) {
      *Vtotal = Vnom;
    }
    return RKG_VRR_WRITE_VALUE;
  }
  if (Line + Guard < VtotalMax) {
    if (Vtotal != NULL) {
      *Vtotal = Line + Guard;
    }
    return RKG_VRR_WRITE_VALUE;
  }
  return RKG_VRR_WRITE_NONE;
}

// ---- 帧长引擎的写入判定 -----------------------------------------------------------------------------------------------
// 写整个寄存器：总行数 << 16 | bit15 立即生效 | 场同步结束行。判定次序与 RKG_DISP_VRR_PORT 的说明一致。
uint32_t
RkgVrrCalcWrite (uint32_t Stale, uint32_t Line, uint32_t Vnom, uint32_t Vtotal, uint32_t VsEnd, uint32_t Guard,
                 uint32_t *Word)
{
  if (Word != NULL) {
    *Word = 0u;
  }
  if (Stale != 0u) {
    return RKG_VRR_WRITE_NONE;
  }
  if (Vnom == 0u || Vnom > RKG_VRR_VTOTAL_LIMIT || Vtotal < Vnom || Vtotal > RKG_VRR_VTOTAL_LIMIT) {
    return RKG_VRR_WRITE_NONE;
  }
  if (Line > RKG_VRR_VTOTAL_LIMIT || Line + Guard > Vtotal) {
    return RKG_VRR_WRITE_NONE;
  }
  if (Word != NULL) {
    *Word = (Vtotal << RKG_VRR_VTOTAL_SHIFT) | RKG_VRR_VTOTAL_IMD | (VsEnd & RKG_VRR_VS_END_MASK);
  }
  return RKG_VRR_WRITE_VALUE;
}

// ---- 名义时序的记录 ---------------------------------------------------------------------------------------------------
// 三个目标共用：两个 HDMI 口与 DP 的口在引擎里只差端口号，判据相同（DP 的链路能力来自 DPCD 与 EDID，由调用方取好）。
// 不可用的时序一律 Stale = 1（引擎不写），可用的时序一律 Mode = NOMINAL、Stale = 0。
uint32_t
RkgVrrCalcNote (uint32_t PclkKhz, uint32_t Htotal, uint32_t Vnom, uint32_t Capable, uint32_t MinMilliHz,
                uint32_t MaxMilliHz, RKG_VRR_NOTE_STATE *Out)
{
  uint32_t Reason;
  uint32_t Max = Vnom;

  if (PclkKhz == 0u || Htotal == 0u || Vnom == 0u || Vnom > RKG_VRR_VTOTAL_LIMIT) {
    if (Out != NULL) {
      Out->Vnom = 0u;
      Out->VtotalMax = 0u;
      Out->Mode = RKG_VRR_MODE_NOMINAL;
      Out->Stale = 1u;
    }
    return RKG_VRR_NOTE_BAD_TIMING;
  }
  if (Capable == 0u) {
    Reason = RKG_VRR_NOTE_NOT_CAPABLE;
  } else if (RkgVrrCalcAboveRange(PclkKhz, Htotal, Vnom, MaxMilliHz) != 0u) {
    Reason = RKG_VRR_NOTE_ABOVE_RANGE;
  } else {
    uint32_t T = RkgVrrCalcVtotalMax(PclkKhz, Htotal, Vnom, MinMilliHz);

    Reason = RKG_VRR_NOTE_OK;
    if (T > Max) {
      Max = T;
    }
  }
  if (Out != NULL) {
    Out->Vnom = Vnom;
    Out->VtotalMax = Max;
    Out->Mode = RKG_VRR_MODE_NOMINAL;
    Out->Stale = 0u;
  }
  return Reason;
}

// Exit：退出可变/固定模式但这一次没有写组。寄存器里可能还是拉长的值，所以记一笔"下一次帧开始写 Vnom"，并置 Stale
// （之后不按模式写）。没有名义时序（Vnom 为 0）时这一笔也没有值可写。
void
RkgVrrCalcExit (uint32_t Vnom, RKG_VRR_EXIT_STATE *Out)
{
  if (Out == NULL) {
    return;
  }
  Out->Mode = RKG_VRR_MODE_NOMINAL;
  Out->Stale = 1u;
  Out->FsWrite = Vnom;
  Out->FsWriteValid = (Vnom != 0u) ? 1u : 0u;
  Out->CurVtotal = 0u;
}

// SameTiming：时序没变的提交。有名义时序时退出，没有时记一次（判据见头文件）。
uint32_t
RkgVrrCalcSameTiming (uint32_t Vnom)
{
  return (Vnom != 0u) ? RKG_VRR_SAME_EXIT : RKG_VRR_SAME_NOTE;
}

// ---- 一笔翻页之后 -----------------------------------------------------------------------------------------------------
// 平面标志只看位值：bit0 平面开着、bit5 不撕裂立即翻页。关着的平面带不带这一位都不算（它不上屏）。
uint32_t
RkgVrrCalcPlaneNoTear (const uint32_t *Flags, uint32_t Count)
{
  uint32_t Index;

  if (Flags == NULL) {
    return 0u;
  }
  for (Index = 0u; Index < Count; Index++) {
    if ((Flags[Index] & (RKG_VRR_PLANE_ENABLED | RKG_VRR_PLANE_NO_TEAR)) ==
        (RKG_VRR_PLANE_ENABLED | RKG_VRR_PLANE_NO_TEAR)) {
      return 1u;
    }
  }
  return 0u;
}

// 一笔翻页之后的状态。不可拉长的口（最长帧等于名义帧长）什么都不做：两个 HDMI 口在本驱动里永远是这一支，
// 因此它上面每一笔翻页一笔寄存器都不多写。其余按"有没有不撕裂位"分两种：
//   有：进入或保持在可变模式，按当前行定这一帧的总行数，并记下下一帧从最长帧开始；
//   没有且 Duration 为 0：退出可变模式，下一次帧开始写回名义值。寄存器里可能还是拉长的值，所以退出不改寄存器。
// Duration 非 0 的那一笔要固定帧长，由呈现时长的路径决定写入值，这里不动模式。
uint32_t
RkgVrrCalcFlip (const RKG_VRR_FLIP_IN *In, RKG_VRR_FLIP_STATE *Out)
{
  if (In == NULL || Out == NULL) {
    return 0u;
  }
  Out->Mode = RKG_VRR_MODE_NOMINAL;
  Out->Changed = 0u;
  Out->Why = RKG_VRR_WHY_NONE;
  Out->Exit = 0u;
  Out->Write = RKG_VRR_WRITE_NONE;
  Out->Vtotal = 0u;
  Out->Arm = 0u;
  Out->FsWrite = 0u;
  Out->K = 0u;
  if (In->Extendable == 0u || In->Vnom == 0u || In->VtotalMax <= In->Vnom) {
    return 0u;
  }
  Out->Mode = In->Mode;
  // 呈现时长：源判定通过且选中的可达帧长不是名义帧长时，本口固定成那一帧长，下一次帧开始写入。
  // 选中名义帧长（或时长按 0 处理）时按没有时长走下面的分支：不撕裂位仍在时进可变模式，否则退出。
  if (In->DurationOk != 0u && In->Duration != 0u && In->Duration != RKG_VRR_DURATION_MAX) {
    RKG_PDUR_RESULT Result;

    if (RkgVrrCalcDuration(In->Duration, In->PclkKhz, In->Htotal, In->Vnom, In->VtotalMax, &Result) != 0u &&
        Result.Kind == RKG_PDUR_FIXED) {
      Out->Mode = RKG_VRR_MODE_FIXED;
      Out->Changed = (In->Mode != RKG_VRR_MODE_FIXED) ? 1u : 0u;
      Out->Why = RKG_VRR_WHY_DURATION;
      Out->Arm = 1u;
      Out->FsWrite = Result.Vtotal;
      Out->K = Result.K;
      return 1u;
    }
  }
  if (In->NoTear != 0u) {
    Out->Mode = RKG_VRR_MODE_VARIABLE;
    Out->Changed = (In->Mode != RKG_VRR_MODE_VARIABLE) ? 1u : 0u;
    Out->Why = RKG_VRR_WHY_NOTEAR;
    Out->Write = RkgVrrCalcNoTear(In->Line, In->Vnom, In->VtotalMax, RKG_VRR_GUARD_LINES, &Out->Vtotal);
    // 下一帧从最长帧开始：这一次翻页结束的这一帧按上面的值，下一次帧开始把它推到最长帧，再由下一笔缩短。
    Out->Arm = 1u;
    Out->FsWrite = In->VtotalMax;
    return 1u;
  }
  if (In->Mode == RKG_VRR_MODE_NOMINAL) {
    return 1u;
  }
  Out->Mode = RKG_VRR_MODE_NOMINAL;
  Out->Changed = 1u;
  Out->Why = RKG_VRR_WHY_PLAIN;
  Out->Exit = 1u;
  Out->Arm = 1u;
  Out->FsWrite = In->Vnom;
  return 1u;
}

const char *
RkgVrrCalcModeName (uint32_t Mode)
{
  switch (Mode) {
    case RKG_VRR_MODE_NOMINAL:
      return "nominal";
    case RKG_VRR_MODE_VARIABLE:
      return "variable";
    case RKG_VRR_MODE_FIXED:
      return "fixed";
    default:
      return "unknown";
  }
}

const char *
RkgVrrCalcWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_VRR_WHY_NONE:
      return "none";
    case RKG_VRR_WHY_NOTEAR:
      return "no-tearing flip";
    case RKG_VRR_WHY_PLAIN:
      return "flip without the no-tearing flag";
    case RKG_VRR_WHY_COMMIT:
      return "vidpn commit";
    case RKG_VRR_WHY_DURATION:
      return "present duration";
    default:
      return "unknown";
  }
}

// ---- 呈现时长 ---------------------------------------------------------------------------------------------------------
const char *
RkgVrrCalcPdurReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_PDUR_REASON_OK:
      return "ok";
    case RKG_PDUR_REASON_DURATION_MAX:
      return "duration max";
    case RKG_PDUR_REASON_TARGET_NOT_CAPABLE:
      return "target not capable";
    case RKG_PDUR_REASON_CLONE_DIFFERS:
      return "clone timings differ";
    case RKG_PDUR_REASON_NO_TIMING:
      return "no nominal timing";
    case RKG_PDUR_REASON_NO_DURATION:
      return "no reachable duration";
    default:
      return "unknown";
  }
}

// 源判定：先看每个目标的能力，再看时序是否可用，最后比各目标的时序。复制时两个口各扫自己的寄存器，
// 帧长必须同一条：两口的时序不同时拉长哪一个都不能同时满足两个显示器的刷新率。
uint32_t
RkgVrrCalcPdurSource (const RKG_PDUR_SRC_IN *In, RKG_PDUR_SRC *Out)
{
  uint32_t First = RKG_PDUR_TARGETS;
  uint32_t Reason = RKG_PDUR_REASON_OK;
  uint32_t Index;

  if (Out == NULL) {
    return 0u;
  }
  Out->Supported = 0u;
  Out->Reason = RKG_PDUR_REASON_NO_TIMING;
  Out->PclkKhz = 0u;
  Out->Htotal = 0u;
  Out->Vnom = 0u;
  Out->VtotalMax = 0u;
  if (In == NULL) {
    return 0u;
  }
  if (In->Targets == 0u || (In->Targets & ~((1u << RKG_PDUR_TARGETS) - 1u)) != 0u) {
    return 0u;
  }
  for (Index = 0u; Index < RKG_PDUR_TARGETS; Index++) {
    if ((In->Targets & (1u << Index)) == 0u) {
      continue;
    }
    if (In->Target[Index].Capable == 0u) {
      Reason = RKG_PDUR_REASON_TARGET_NOT_CAPABLE;
      break;
    }
    if (First == RKG_PDUR_TARGETS) {
      First = Index;
    }
  }
  if (Reason == RKG_PDUR_REASON_OK) {
    for (Index = 0u; Index < RKG_PDUR_TARGETS; Index++) {
      if ((In->Targets & (1u << Index)) == 0u) {
        continue;
      }
      if (In->Target[Index].Stale != 0u || In->Target[Index].PclkKhz == 0u || In->Target[Index].Htotal == 0u ||
          In->Target[Index].Vnom == 0u) {
        Reason = RKG_PDUR_REASON_NO_TIMING;
        break;
      }
      if (In->Target[Index].PclkKhz != In->Target[First].PclkKhz ||
          In->Target[Index].Htotal != In->Target[First].Htotal ||
          In->Target[Index].Vnom != In->Target[First].Vnom ||
          In->Target[Index].VtotalMax != In->Target[First].VtotalMax) {
        Reason = RKG_PDUR_REASON_CLONE_DIFFERS;
        break;
      }
    }
  }
  if (Reason != RKG_PDUR_REASON_OK || First == RKG_PDUR_TARGETS) {
    Out->Reason = (Reason != RKG_PDUR_REASON_OK) ? Reason : RKG_PDUR_REASON_NO_TIMING;
    return 0u;
  }
  Out->Supported = 1u;
  Out->Reason = RKG_PDUR_REASON_OK;
  Out->PclkKhz = In->Target[First].PclkKhz;
  Out->Htotal = In->Target[First].Htotal;
  Out->Vnom = In->Target[First].Vnom;
  Out->VtotalMax = In->Target[First].VtotalMax;
  return 1u;
}

// 一帧的可达时长（100 ns）= k × v × htotal × 10000 / 像素时钟 kHz，四舍五入。
// 四个 k 各算一次：不大于 D 的最大值取 floor 给的行数，不小于 D 的最小值取 ceil 给的行数；行数夹到
// [Vnom, VtotalMax]。四舍五入之后可能跨过 D，所以两个方向都要再核对一次。
static uint32_t
RkgVrrCalcFrameDur (uint32_t K, uint32_t V, uint32_t PclkKhz, uint32_t Htotal)
{
  uint64_t Num = (uint64_t)K * V * Htotal * 10000ull;

  // 四舍五入：floor(Num / Pclk + 1/2)，写成整数以避免奇数像素时钟时丢掉半行。
  return (uint32_t)((Num * 2ull + PclkKhz) / ((uint64_t)PclkKhz * 2ull));
}

uint32_t
RkgVrrCalcDuration (uint32_t D, uint32_t PclkKhz, uint32_t Htotal, uint32_t Vnom, uint32_t VtotalMax,
                    RKG_PDUR_RESULT *Out)
{
  uint32_t Smaller = 0u;
  uint32_t Larger = 0u;
  uint32_t SmallerK = 0u;
  uint32_t SmallerV = 0u;
  uint32_t LargerK = 0u;
  uint32_t LargerV = 0u;
  uint32_t HaveSmaller = 0u;
  uint32_t HaveLarger = 0u;
  uint32_t K;

  if (Out == NULL) {
    return 0u;
  }
  Out->Kind = RKG_PDUR_UNSUPPORTED;
  Out->Smaller = 0u;
  Out->Larger = 0u;
  Out->K = 0u;
  Out->Vtotal = Vnom;
  // D = 0 是"按缺省刷新率"，DURATION_MAX 按 0 处理（原因由调用方写一次）。
  if (D == 0u || D == RKG_VRR_DURATION_MAX) {
    Out->Kind = RKG_PDUR_NOMINAL;
    return 1u;
  }
  if (PclkKhz == 0u || Htotal == 0u || Vnom == 0u || VtotalMax < Vnom) {
    return 0u;
  }
  for (K = 1u; K <= RKG_PDUR_MAX_K; K++) {
    uint64_t Den = (uint64_t)K * Htotal * 10000ull;
    uint64_t Num = (uint64_t)D * PclkKhz;
    uint64_t Floor = Num / Den;
    uint64_t Ceil = (Num + Den - 1ull) / Den;
    uint32_t V;
    uint32_t Dur;

    V = (Floor < VtotalMax) ? (uint32_t)Floor : VtotalMax;
    if (V >= Vnom) {
      Dur = RkgVrrCalcFrameDur(K, V, PclkKhz, Htotal);
      if (Dur <= D && (HaveSmaller == 0u || Dur > Smaller)) {
        HaveSmaller = 1u;
        Smaller = Dur;
        SmallerK = K;
        SmallerV = V;
      }
    }
    V = (Ceil > Vnom) ? (uint32_t)Ceil : Vnom;
    if (V <= VtotalMax) {
      Dur = RkgVrrCalcFrameDur(K, V, PclkKhz, Htotal);
      if (Dur >= D && (HaveLarger == 0u || Dur < Larger)) {
        HaveLarger = 1u;
        Larger = Dur;
        LargerK = K;
        LargerV = V;
      }
    }
  }
  if (HaveSmaller == 0u && HaveLarger == 0u) {
    return 1u;
  }
  Out->Smaller = Smaller;
  Out->Larger = Larger;
  // 取与 D 最接近的一项；到 D 的距离相等时取较小的 k（刷新率较高的一侧）。
  if (HaveSmaller != 0u && HaveLarger != 0u) {
    uint32_t SmallDiff = (Smaller <= D) ? (D - Smaller) : (Smaller - D);
    uint32_t LargeDiff = (Larger <= D) ? (D - Larger) : (Larger - D);

    if (SmallDiff < LargeDiff || (SmallDiff == LargeDiff && SmallerK <= LargerK)) {
      Out->K = SmallerK;
      Out->Vtotal = SmallerV;
    } else {
      Out->K = LargerK;
      Out->Vtotal = LargerV;
    }
  } else if (HaveSmaller != 0u) {
    Out->K = SmallerK;
    Out->Vtotal = SmallerV;
  } else {
    Out->K = LargerK;
    Out->Vtotal = LargerV;
  }
  // 选中的行数就是名义行数时这一帧等于名义帧长，按 NOMINAL 处理，下一次帧开始不必改总行数。
  Out->Kind = (Out->Vtotal == Vnom) ? RKG_PDUR_NOMINAL : RKG_PDUR_FIXED;
  return 1u;
}

// ---- 周期帧通知 -------------------------------------------------------------------------------------------------------
// Time 是一帧之内 VSync 之前的偏移，换算成行数要向上取整：比较行落在请求时刻之前不会晚到。
// 行号从帧开始所在行往前推，模本口的总行数。
uint32_t
RkgPfnCalcLine (uint32_t TimeHns, uint32_t PclkKhz, uint32_t Htotal, uint32_t Vnom, uint32_t FsLine,
                uint32_t *Line, const char **Reason)
{
  uint64_t Num;
  uint64_t Den;
  uint64_t Lines;

  if (Reason != NULL) {
    *Reason = NULL;
  }
  if (Line == NULL) {
    if (Reason != NULL) {
      *Reason = "no output";
    }
    return 0u;
  }
  if (PclkKhz == 0u || Htotal == 0u || Vnom == 0u) {
    if (Reason != NULL) {
      *Reason = "no timing";
    }
    return 0u;
  }
  Num = (uint64_t)TimeHns * PclkKhz;
  Den = (uint64_t)Htotal * 10000ull;
  Lines = (Num + Den - 1ull) / Den;
  if (Lines > Vnom) {
    if (Reason != NULL) {
      *Reason = "time longer than a frame";
    }
    return 0u;
  }
  *Line = (uint32_t)(((uint64_t)FsLine % Vnom + Vnom - Lines % Vnom) % Vnom);
  return 1u;
}

// 帧开始行动了没有：相差不超过一行（按总行数回绕）不算动。
uint32_t
RkgPfnCalcFsMoved (uint32_t Old, uint32_t New, uint32_t Vnom)
{
  uint32_t Diff;

  if (Old == RKG_PFN_FS_UNSET) {
    return 1u;
  }
  Diff = (Old > New) ? (Old - New) : (New - Old);
  if (Vnom != 0u && Diff < Vnom && Vnom - Diff < Diff) {
    Diff = Vnom - Diff;                          // 跨过帧尾的那一侧更近
  }
  return (Diff > 1u) ? 1u : 0u;
}

// ---- 周期帧通知的句柄 -------------------------------------------------------------------------------------------------
uint32_t
RkgPfnCalcHandle (uint32_t Index)
{
  return RKG_PFN_HANDLE_MAGIC | (Index & 0x0Fu);
}

uint32_t
RkgPfnCalcHandleIndex (uint32_t Handle, uint32_t *Index)
{
  uint32_t Slot;

  if ((Handle & RKG_PFN_HANDLE_MASK) != RKG_PFN_HANDLE_MAGIC) {
    return 0u;
  }
  Slot = Handle & 0x0Fu;
  if (Slot >= RKG_PFN_COUNT) {
    return 0u;
  }
  if (Index != NULL) {
    *Index = Slot;
  }
  return 1u;
}

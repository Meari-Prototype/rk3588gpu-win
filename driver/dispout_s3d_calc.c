// dispout_s3d_calc.c：HDMI 1.4 帧封装与立体主表面的纯函数——VSDB 3D 字段、模式能力、输出时序、
//   厂商信息帧、右视图布局核对与两个扫描窗口的几何。
// 文档：DSP-TOP-S3D
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本文件不包含 rk3588gpu.h/ntddk.h，内核与主机单测编同一份。VSDB 的字节次序与边界条件照
// Linux do_hdmi_vsdb_modes；帧封装的纵向时序照 Linux drm_mode_set_crtcinfo 的 CRTC_STEREO_DOUBLE。
#include <stddef.h>
#include <string.h>

#include "dispout_s3d.h"
#include "dispout_edid.h"

// VSDB 的 Db[0] 是标签与长度，低 5 位是载荷长度；载荷第 1 字节在 Db[1]，所以载荷长度 len 时最后一个
// 可访问字节是 Db[len]。Linux 的 len 是载荷长度，本函数的 Len 是含块头的总长度，先把两种口径分开。
uint32_t
RkgS3dVsdbParse (const uint8_t *Db, uint32_t Len, RKG_S3D_CAPS *Out)
{
  uint32_t Ln;
  uint32_t Off;
  uint32_t VicLen;
  uint32_t Hdmi3dLen;
  uint32_t MultiLen;
  uint32_t Reason = RKG_S3D_VSDB_REASON_NONE;
  uint32_t I;

  if (Out == NULL) {
    return RKG_S3D_VSDB_REASON_BAD_ARG;
  }
  memset(Out, 0, sizeof(*Out));
  if (Db == NULL || Len < 1u) {
    Out->Reason = RKG_S3D_VSDB_REASON_BAD_ARG;
    return Out->Reason;
  }
  Ln = (uint32_t)(Db[0] & 0x1Fu);
  if (Len < Ln + 1u) {
    Out->Reason = RKG_S3D_VSDB_REASON_TRUNCATED;
    return Out->Reason;
  }
  if (Ln < 8u) {
    Reason = RKG_S3D_VSDB_REASON_SHORT;
  } else if ((Db[8] & (1u << 5)) == 0u) {
    Reason = RKG_S3D_VSDB_REASON_NO_VIDEO;
  } else {
    Off = 0u;
    if ((Db[8] & (1u << 7)) != 0u) {
      Off += 2u;
      if ((Db[8] & (1u << 6)) != 0u) {
        Off += 2u;
      }
    }
    if (Ln < 8u + Off + 2u) {
      Reason = RKG_S3D_VSDB_REASON_SHORT_CAPS;
    } else {
      Off += 1u;
      if ((Db[8u + Off] & (1u << 7)) != 0u) {
        Out->Present = 1u;
        Out->Mandatory = 1u;
        Out->Multi = (uint32_t)((Db[8u + Off] & 0x60u) >> 5);
      }
      Off += 1u;
      VicLen = (uint32_t)(Db[8u + Off] >> 5);
      Hdmi3dLen = (uint32_t)(Db[8u + Off] & 0x1Fu);
      Off += 1u + VicLen;
      MultiLen = (Out->Multi == 1u) ? 2u : ((Out->Multi == 2u) ? 4u : 0u);
      if (Ln < 8u + Off + Hdmi3dLen - 1u) {
        Reason = RKG_S3D_VSDB_REASON_PAST_END;
      } else if (Hdmi3dLen < MultiLen) {
        Reason = RKG_S3D_VSDB_REASON_SHORT_MULTI;
      } else {
        if (Out->Multi == 1u || Out->Multi == 2u) {
          uint32_t StructureAll = ((uint32_t)Db[8u + Off] << 8) | (uint32_t)Db[9u + Off];
          uint32_t Mask = (Out->Multi == 2u)
                            ? (((uint32_t)Db[10u + Off] << 8) | (uint32_t)Db[11u + Off])
                            : 0xFFFFu;

          if ((StructureAll & 1u) != 0u) {
            for (I = 0; I < 16u; I++) {
              if ((Mask & (1u << I)) != 0u) {
                Out->FpSvdMask |= 1u << I;
              }
            }
          }
        }
        Off += MultiLen;
        // 逐条的 2D_VIC_order（高 4 位）与 3D_Structure（低 4 位）。低 4 位大于 7 时后面还有一个
        // 3D_Detail 字节；Linux 的边界原样保留：它是最后一条而又没有那一字节时整条不看。
        for (I = 0; I < Hdmi3dLen - MultiLen; I++) {
          uint32_t B = Db[8u + Off + I];
          uint32_t Detail = ((B & 0x0Fu) > 7u) ? 1u : 0u;

          if (Detail != 0u && I + 1u == Hdmi3dLen - MultiLen) {
            break;
          }
          if ((B & 0x0Fu) == 0u) {
            Out->FpSvdMask |= 1u << (B >> 4);
          }
          if (Detail != 0u) {
            I++;
          }
        }
      }
    }
  }
  Out->Reason = Reason;
  return Reason;
}

static uint32_t
RkgS3dMandatoryFp (uint32_t W, uint32_t H, uint32_t Hz)
{
  return (W == 1920u && H == 1080u && Hz == 24u) || (W == 1280u && H == 720u && Hz == 50u) ||
         (W == 1280u && H == 720u && Hz == 60u);
}

uint32_t
RkgS3dModeFp (const RKG_S3D_CAPS *Caps, uint32_t SvdIndex, uint32_t W, uint32_t H, uint32_t MilliHz,
              uint32_t Interlaced, uint32_t ClockKhz, uint32_t LinkMaxKhz)
{
  uint32_t Hz;
  uint32_t Listed = 0u;
  uint64_t FpClock;

  if (Caps == NULL || Interlaced != 0u) {
    return 0u;
  }
  Hz = (uint32_t)(((uint64_t)MilliHz + 500u) / 1000u);
  if (Caps->Mandatory != 0u && RkgS3dMandatoryFp(W, H, Hz) != 0u) {
    Listed = 1u;
  }
  if (SvdIndex < 16u && (Caps->FpSvdMask & (1u << SvdIndex)) != 0u) {
    Listed = 1u;
  }
  if (Listed == 0u) {
    return 0u;
  }
  if (LinkMaxKhz > RKG_S3D_SOURCE_MAX_KHZ) {
    LinkMaxKhz = RKG_S3D_SOURCE_MAX_KHZ;
  }
  FpClock = (uint64_t)ClockKhz * 2u;
  return (FpClock <= (uint64_t)LinkMaxKhz) ? 1u : 0u;
}

uint32_t
RkgS3dTiming (const struct _RKG_DISP_EDID_MODE *In, struct _RKG_DISP_EDID_MODE *Out,
              uint32_t *RightLine, uint32_t *GapLines)
{
  RKG_DISP_EDID_MODE Mode;
  uint32_t Total;

  if (In == NULL || Out == NULL) {
    return 0u;
  }
  Mode = *In;
  Total = Mode.VTotal;
  Mode.ClockKhz *= 2u;
  Mode.VDisplay = (uint16_t)(Mode.VDisplay + Total);
  Mode.VSyncStart = (uint16_t)(Mode.VSyncStart + Total);
  Mode.VSyncEnd = (uint16_t)(Mode.VSyncEnd + Total);
  Mode.VTotal = (uint16_t)(Mode.VTotal * 2u);
  *Out = Mode;
  if (RightLine != NULL) {
    *RightLine = Total;
  }
  if (GapLines != NULL) {
    *GapLines = Total - (uint32_t)In->VDisplay;
  }
  return 1u;
}

uint32_t
RkgS3dVsiPack (uint32_t Kind, uint8_t *Buf, uint32_t Size)
{
  uint32_t Len;
  uint32_t Sum;
  uint32_t I;

  if (Kind == RKG_S3D_VSI_FRAME_PACKING) {
    Len = RKG_S3D_VSI_FRAME_PACKING_LEN;
  } else if (Kind == RKG_S3D_VSI_2D_TRAILER) {
    Len = RKG_S3D_VSI_2D_TRAILER_LEN;
  } else {
    return 0u;
  }
  if (Buf == NULL || Size < Len) {
    return 0u;
  }
  memset(Buf, 0, Size);
  Buf[0] = 0x81u;                    // 厂商专用信息帧
  Buf[1] = 1u;                       // 版本 1
  Buf[2] = (uint8_t)(Len - 4u);      // 载荷长度：校验和之后、OUI 起
  Buf[4] = 0x03u;                    // HDMI OUI 03 0C 00
  Buf[5] = 0x0Cu;
  Buf[6] = 0x00u;
  if (Kind == RKG_S3D_VSI_FRAME_PACKING) {
    Buf[7] = 0x40u;                  // HDMI_Video_Format = 2（3D）
    Buf[8] = 0x00u;                  // 3D_Structure = 0（帧封装）
  } else {
    Buf[7] = 0x00u;                  // HDMI_Video_Format = 0（2D 尾随帧）
  }
  Sum = 0u;
  for (I = 0; I < Len; I++) {
    if (I != 3u) {
      Sum += Buf[I];
    }
  }
  Buf[3] = (uint8_t)((0x100u - (Sum & 0xFFu)) & 0xFFu);
  return Len;
}

uint32_t
RkgS3dVsiWords (const uint8_t *Buf, uint32_t Len, uint32_t *Words, uint32_t Max)
{
  uint32_t Payload;
  uint32_t Count;
  uint32_t W;
  uint32_t I;

  if (Buf == NULL || Words == NULL || Len < 3u) {
    return 0u;
  }
  Payload = Len - 3u;
  Count = 1u + (Payload + 3u) / 4u;
  if (Max < Count) {
    return 0u;
  }
  Words[0] = ((uint32_t)Buf[2] << 16) | ((uint32_t)Buf[1] << 8) | (uint32_t)Buf[0];
  for (W = 1u; W < Count; W++) {
    uint32_t Value = 0u;

    for (I = 0; I < 4u; I++) {
      uint32_t Index = 3u + (W - 1u) * 4u + I;

      if (Index < Len) {
        Value |= (uint32_t)Buf[Index] << (I * 8u);
      }
    }
    Words[W] = Value;
  }
  return Count;
}

uint64_t
RkgS3dRightOffset (uint32_t Pitch, uint32_t Height)
{
  uint64_t View = (uint64_t)Pitch * Height;

  return ((View + RKG_S3D_RIGHT_ALIGN - 1u) / RKG_S3D_RIGHT_ALIGN) * RKG_S3D_RIGHT_ALIGN;
}

uint32_t
RkgS3dSurfCheck (uint32_t Width, uint32_t Height, uint32_t Pitch, uint64_t Modifier, uint32_t ArraySize,
                 uint32_t Flags, uint64_t RightOffset, uint64_t AllocSize, uint32_t *Reason)
{
  uint64_t View = (uint64_t)Pitch * Height;
  uint32_t Why = RKG_S3D_SURF_OK;
  uint32_t Ok = 0u;

  (void)Width;                       // 现有非立体核对管宽与行距的关系；这里只核立体新增的三项
  if ((Flags & RKG_S3D_SURF_F_STEREO) == 0u) {
    Why = RKG_S3D_SURF_NOT_STEREO;
  } else if ((Flags & ~RKG_S3D_SURF_F_STEREO) != 0u) {
    Why = RKG_S3D_SURF_BAD_FLAGS;
  } else if (Modifier != 0u) {
    Why = RKG_S3D_SURF_BAD_MODIFIER;
  } else if (ArraySize != 2u) {
    Why = RKG_S3D_SURF_BAD_ARRAY_SIZE;
  } else if ((RightOffset & (RKG_S3D_RIGHT_ALIGN - 1u)) != 0u) {
    Why = RKG_S3D_SURF_BAD_ALIGNMENT;
  } else if (RightOffset < View) {
    Why = RKG_S3D_SURF_SMALL_OFFSET;
  } else if (RightOffset > AllocSize || View > AllocSize - RightOffset) {
    Why = RKG_S3D_SURF_ALLOCATION_SHORT;
  } else {
    Ok = 1u;
  }
  if (Reason != NULL) {
    *Reason = Why;
  }
  return Ok;
}

uint32_t
RkgS3dWindows (const RKG_S3D_WIN_IN *In, RKG_S3D_WIN_OUT *Out)
{
  RKG_S3D_WIN_OUT W;

  if (In == NULL || Out == NULL) {
    return 0u;
  }
  memset(&W, 0, sizeof(W));
  W.Main.Enable = 1u;
  W.Main.Address = In->BaseAddress;
  W.Main.X = 0u;
  W.Main.Y = 0u;
  W.Main.Width = In->Width;
  W.Main.Height = In->Height;
  W.Right.X = 0u;
  W.Right.Y = In->RightLine;
  W.Right.Width = In->Width;
  W.Right.Height = In->Height;

  if (In->SourceStereo == 0u) {
    memset(&W.Right, 0, sizeof(W.Right));   // 单目源不用叠加平面：窗口关闭时地址与矩形全为 0
    if (In->AllocationStereo != 0u && In->FlipStereoPreferRight != 0u) {
      W.Main.Address = In->BaseAddress + In->RightOffset;
      W.Verdict = RKG_S3D_WIN_PREFER_RIGHT;
    } else {
      W.Verdict = RKG_S3D_WIN_LEFT;
    }
  } else {
    W.Right.Enable = 1u;
    W.Right.Address = In->BaseAddress;
    if (In->FlipStereoTemporaryMono != 0u) {
      W.Verdict = RKG_S3D_WIN_TEMPMONO_UNEXPECTED;
    } else if (In->AllocationStereo != 0u && In->FlipStereo != 0u) {
      W.Right.Address = In->BaseAddress + In->RightOffset;
      W.Verdict = RKG_S3D_WIN_BOTH;
    } else {
      W.Verdict = RKG_S3D_WIN_MONO_ON_STEREO;
    }
  }
  *Out = W;
  return 1u;
}

const char *
RkgS3dVsdbReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_S3D_VSDB_REASON_NONE:         return "none";
    case RKG_S3D_VSDB_REASON_BAD_ARG:      return "bad argument";
    case RKG_S3D_VSDB_REASON_TRUNCATED:    return "block shorter than its declared payload";
    case RKG_S3D_VSDB_REASON_SHORT:        return "payload shorter than 8";
    case RKG_S3D_VSDB_REASON_NO_VIDEO:     return "no HDMI_Video_Present";
    case RKG_S3D_VSDB_REASON_SHORT_CAPS:   return "too short for the 2 video capability bytes";
    case RKG_S3D_VSDB_REASON_PAST_END:     return "3d length runs past the block";
    case RKG_S3D_VSDB_REASON_SHORT_MULTI:  return "3d length shorter than the multi fields";
    default:                               return "unknown";
  }
}

const char *
RkgS3dSurfReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_S3D_SURF_OK:                 return "ok";
    case RKG_S3D_SURF_NOT_STEREO:         return "not stereo";
    case RKG_S3D_SURF_BAD_MODIFIER:       return "modifier is not linear";
    case RKG_S3D_SURF_BAD_ARRAY_SIZE:     return "ArraySize is not 2";
    case RKG_S3D_SURF_BAD_ALIGNMENT:      return "RightOffset is not aligned to 4096";
    case RKG_S3D_SURF_SMALL_OFFSET:       return "RightOffset is smaller than one view";
    case RKG_S3D_SURF_ALLOCATION_SHORT:   return "the right view does not fit the allocation";
    case RKG_S3D_SURF_BAD_FLAGS:          return "unknown Flags bits are set";
    default:                              return "unknown";
  }
}

const char *
RkgS3dWinVerdictName (uint32_t Verdict)
{
  switch (Verdict) {
    case RKG_S3D_WIN_BOTH:                return "both views";
    case RKG_S3D_WIN_MONO_ON_STEREO:      return "mono on stereo";
    case RKG_S3D_WIN_PREFER_RIGHT:        return "prefer right";
    case RKG_S3D_WIN_LEFT:                return "left";
    case RKG_S3D_WIN_TEMPMONO_UNEXPECTED: return "temporary mono unexpected";
    default:                              return "unknown";
  }
}

// surfdesc.h：UMD 建的共享 / 主表面类分配的表面描述——RKG_SURF_PRIV 的不可信校验、DXGI_FORMAT → D3DDDIFORMAT
//   转换、AFBC 布局尺寸核对、NV12、P010 两平面布局与 YUY2 打包布局。纯逻辑（alloc.c 的 CreateAllocation 用，
//   test\hosttest_core.c 直接编同一份）。
// 文档：DSP-PRES-PRIM、DSP-MPO-YUV
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据：
//   * DXGKARG_DESCRIBEALLOCATION.Format 是 D3DDDIFORMAT 类型（WDK d3dkmddi.h 的 DXGKARG_DESCRIBEALLOCATION；learn DXGKARG_DESCRIBEALLOCATION "A D3DDDIFORMAT-typed
//     value"）；D3DDDIFORMAT 枚举仅有 D3D9 系值（SDK d3dukmdt.h 的 D3DDDIFORMAT），没有 DXGI 值，所以 RKG_SURF_PRIV.Format（DXGI_FORMAT 原值）
//     必须转换。对应关系取 D3D9 ↔ DXGI 的字节序等价（B8G8R8A8 = A8R8G8B8 的内存序，等等）[推断：转换表按布局等价写，不是 MS 官方表]。
//   * RKG_SURF_PRIV 是 UMD 经资源级私有数据交给 dxgkrnl 的、对 KMD 不可信的用户态输入。
//
// 不依赖 WDK 头，只用 rk3588gpu_wddm.h 的定宽整数与 RKG_SURF_PRIV；D3DDDIFORMAT 数值写成本文件常量，alloc.c 用 C_ASSERT 对 WDK 枚举核。
#pragma once

#include "rk3588gpu_wddm.h"
#include "dispout_s3d.h"

#define RKG_SURF_MAX_DIM    16384u               // 同 UMD OpenResource 的上限（Resource.cpp RKG_SURF_MAX_DIM）与 alloc.c RKG_STD_MAX_DIM
#define RKG_SURF_MAX_PITCH  (16384u * 16u)       // 同 UMD：最大边长 × 最大每像素 16 B

// D3DDDIFORMAT 数值（SDK d3dukmdt.h 的 D3DDDIFORMAT）
#define RKG_D3DFMT_A8R8G8B8      21u
#define RKG_D3DFMT_X8R8G8B8      22u
#define RKG_D3DFMT_R5G6B5        23u
#define RKG_D3DFMT_A1R5G5B5      25u
#define RKG_D3DFMT_A8            28u
#define RKG_D3DFMT_A2B10G10R10   31u
#define RKG_D3DFMT_A8B8G8R8      32u
#define RKG_D3DFMT_A16B16G16R16  36u
#define RKG_D3DFMT_L8            50u
#define RKG_D3DFMT_A16B16G16R16F 113u
#define RKG_D3DFMT_A32B32G32R32F 116u

// DXGI_FORMAT 数值（SDK dxgiformat.h）
#define RKG_DXGI_R32G32B32A32_FLOAT   2u
#define RKG_DXGI_R16G16B16A16_FLOAT   10u
#define RKG_DXGI_R16G16B16A16_UNORM   11u
#define RKG_DXGI_R10G10B10A2_UNORM    24u
#define RKG_DXGI_R8G8B8A8_UNORM       28u
#define RKG_DXGI_R8G8B8A8_UNORM_SRGB  29u
#define RKG_DXGI_R8_UNORM             61u
#define RKG_DXGI_A8_UNORM             65u
#define RKG_DXGI_B5G6R5_UNORM         85u
#define RKG_DXGI_B5G5R5A1_UNORM       86u
#define RKG_DXGI_B8G8R8A8_UNORM       87u
#define RKG_DXGI_B8G8R8X8_UNORM       88u
#define RKG_DXGI_B8G8R8A8_UNORM_SRGB  91u
#define RKG_DXGI_B8G8R8X8_UNORM_SRGB  93u
#define RKG_DXGI_NV12                 103u
#define RKG_DXGI_P010                 104u
#define RKG_DXGI_YUY2                 107u

// NV12、P010 与 YUY2 的 D3DDDIFORMAT 取四字符码 MAKEFOURCC('N','V','1','2')、MAKEFOURCC('P','0','1','0') 与
//   MAKEFOURCC('Y','U','Y','2')：SDK d3dukmdt.h 的 D3DDDIFORMAT 枚举只有 YUY2 一项，NV12 与 P010 按同样的
//   四字符码写。alloc.c 用 C_ASSERT 核
#define RKG_D3DFMT_NV12          0x3231564Eu
#define RKG_D3DFMT_P010          0x30313050u
#define RKG_D3DFMT_YUY2          0x32595559u

// RKG_SURF_PRIV.BindFlags 里的 BIND_DECODER 位（WDK d3d10umddi.h 的 D3D11_DDI_BIND_DECODER）。带这一位的视频表面按
//   64 行对齐高度，色度平面的起点随之后移；带这一位的 P010 另在两个平面之后留一块紧凑区，见下面的 RkgSurfYuvLayout
#define RKG_SURF_BIND_DECODER    0x200u
#define RKG_SURF_YUV_DECODER_HEIGHT_ALIGN 64u
#define RKG_SURF_YUV_COMPACT_PITCH_ALIGN  256u

typedef struct _RKG_SURF_DESC {
  uint32_t Width;                // 像素
  uint32_t Height;
  uint32_t Format;               // D3DDDIFORMAT 数值（DescribeAllocation 的 Format）
  uint32_t Pitch;                // 字节；两平面格式是亮度与色度共用的行距
  uint32_t Layout;               // 0 = 线性、1 = AFBC（对应 RKG_SURF_MOD_LINEAR / RKG_SURF_MOD_AFBC）
  uint64_t ChromaOffset;         // 两平面格式（NV12、P010）的色度平面在分配内的起点（字节）；单平面格式为 0
} RKG_SURF_DESC;

// NV12 与 P010 共享表面的布局（亮度平面在前、交错的 UV 平面紧随其后，两平面同一行距；P010 每样本 2 字节）：
//   对齐高度 = 带 BIND_DECODER 时 align(高, 64)，否则 = 高；
//   色度起点 = 行距 × 对齐高度；两平面的总长 = 色度起点 + 行距 × 对齐高度 ÷ 2。
//   带 BIND_DECODER 的 P010 另有紧凑区（解码单元写 RK 紧凑 10 位，用户态驱动每帧再转成 P010 写进两个平面）：紧凑行距 =
//   align(ceil(宽 × 10 ÷ 8), 256)，紧凑区接在色度平面之后，长 = 紧凑行距 × 对齐高度 × 3 ÷ 2，计入总长。紧凑区只由本驱动
//   读写，紧凑行距不随创建方的行距变。
// 这与 D3D 用户态驱动建视频格式资源的布局是同一条公式（mesa d3d10umd 的 VideoFormat.h 的 vfmtComputeLayout 与
// vfmtLayoutWithPitch，单层时层大小另按 4 KiB 取整，不影响色度起点）；两端各有一份单测，按同一组取值核对色度起点、
// 行距与总长。行距由创建方写进 RKG_SURF_PRIV.Pitch，打开方与内核都不重算它。全用 64 位乘法。
typedef struct _RKG_SURF_YUV_LAYOUT {
  uint32_t AlignedHeight;
  uint64_t ChromaOffset;
  uint64_t CompactPitch;         // 0 = 没有紧凑区
  uint64_t Total;
} RKG_SURF_YUV_LAYOUT;

static void
RkgSurfYuvLayout (uint32_t Format, uint32_t Width, uint32_t Height, uint32_t Pitch, uint32_t BindFlags,
                  RKG_SURF_YUV_LAYOUT *Out)
{
  int      Decoder = (BindFlags & RKG_SURF_BIND_DECODER) != 0u;
  uint32_t Align = Decoder ? RKG_SURF_YUV_DECODER_HEIGHT_ALIGN : 1u;
  uint64_t Ah = (((uint64_t)Height + Align - 1u) / Align) * Align;
  uint64_t Cp = 0;

  Out->AlignedHeight = (uint32_t)Ah;
  Out->ChromaOffset = (uint64_t)Pitch * Ah;
  Out->Total = Out->ChromaOffset + (uint64_t)Pitch * (Ah / 2u);
  if (Format == RKG_DXGI_P010 && Decoder) {
    Cp = ((((uint64_t)Width * 10u + 7u) / 8u + RKG_SURF_YUV_COMPACT_PITCH_ALIGN - 1u) / RKG_SURF_YUV_COMPACT_PITCH_ALIGN) *
         RKG_SURF_YUV_COMPACT_PITCH_ALIGN;
    Out->Total += Cp * Ah + Cp * (Ah / 2u);
  }
  Out->CompactPitch = Cp;
}

// DXGI_FORMAT → D3DDDIFORMAT 数值；*Bpp 出每像素字节。不认的格式返回 0（D3DDDIFMT_UNKNOWN），*Bpp 为 0。
// sRGB 变体与对应 UNORM 同值（D3DDDIFORMAT 没有 sRGB 位；PrivateDriverFormatAttribute 返回 0，描述只到布局这一级）。
static uint32_t
RkgSurfDxgiToD3dddi (uint32_t Dxgi, uint32_t *Bpp)
{
  *Bpp = 4;
  switch (Dxgi) {
  case RKG_DXGI_B8G8R8A8_UNORM:
  case RKG_DXGI_B8G8R8A8_UNORM_SRGB:  return RKG_D3DFMT_A8R8G8B8;
  case RKG_DXGI_B8G8R8X8_UNORM:
  case RKG_DXGI_B8G8R8X8_UNORM_SRGB:  return RKG_D3DFMT_X8R8G8B8;
  case RKG_DXGI_R8G8B8A8_UNORM:
  case RKG_DXGI_R8G8B8A8_UNORM_SRGB:  return RKG_D3DFMT_A8B8G8R8;
  case RKG_DXGI_R10G10B10A2_UNORM:    return RKG_D3DFMT_A2B10G10R10;
  case RKG_DXGI_B5G6R5_UNORM:         *Bpp = 2; return RKG_D3DFMT_R5G6B5;
  case RKG_DXGI_B5G5R5A1_UNORM:       *Bpp = 2; return RKG_D3DFMT_A1R5G5B5;
  case RKG_DXGI_R8_UNORM:             *Bpp = 1; return RKG_D3DFMT_L8;
  case RKG_DXGI_A8_UNORM:             *Bpp = 1; return RKG_D3DFMT_A8;
  case RKG_DXGI_R16G16B16A16_UNORM:   *Bpp = 8; return RKG_D3DFMT_A16B16G16R16;
  case RKG_DXGI_R16G16B16A16_FLOAT:   *Bpp = 8; return RKG_D3DFMT_A16B16G16R16F;
  case RKG_DXGI_R32G32B32A32_FLOAT:   *Bpp = 16; return RKG_D3DFMT_A32B32G32R32F;
  default:                            *Bpp = 0; return 0;
  }
}

// AFBC 布局尺寸（16×16、SPARSE、不平铺、每像素 32 位；G610 是 v10）[参考: mesa src/panfrost/lib/pan_afbc.h 的
//   pan_afbc_header_row_stride_align / pan_afbc_header_align / pan_afbc_body_offset / pan_afbc_row_stride，
//   src/panfrost/lib/pan_mod.c 的 pan_mod_afbc_get_wsi_row_pitch / pan_mod_afbc_init_slice_layout]。
// Wb = ⌈宽 ÷ 16⌉、Hb = ⌈高 ÷ 16⌉；头长 = Wb × Hb × 16 B；数据区偏移 = 头长向 128 B 对齐；
// 数据区长 = Wb × Hb × 1024 B；总长 = 数据区偏移 + 数据区长；WSI 行距 = Wb × 64 B。
// 全用 64 位乘法；宽高上限 16384 时总长约 1.1 GB，不会溢出。
typedef struct _RKG_SURF_AFBC_SIZE {
  uint64_t Pitch;         // WSI 行距 = Wb × 64
  uint64_t HeaderSize;    // 头长 = Wb × Hb × 16
  uint64_t BodyOffset;    // 数据区偏移 = 头长向 128 对齐
  uint64_t Total;         // 总长 = 数据区偏移 + 数据区长
} RKG_SURF_AFBC_SIZE;

static void
RkgSurfAfbcSize (uint32_t Width, uint32_t Height, RKG_SURF_AFBC_SIZE *Out)
{
  uint64_t Wb = ((uint64_t)Width + 15u) / 16u;
  uint64_t Hb = ((uint64_t)Height + 15u) / 16u;
  uint64_t Header = Wb * Hb * 16u;
  uint64_t Offset = (Header + 127u) & ~(uint64_t)127u;

  Out->Pitch = Wb * 64u;
  Out->HeaderSize = Header;
  Out->BodyOffset = Offset;
  Out->Total = Offset + Wb * Hb * 1024u;
}

// 能按 AFBC 建的 DXGI 格式：8 位三种及各自的 sRGB 变体、10 位 R10G10B10A2（内核的核对口径）。其余格式即使转换表认得也不能按 AFBC 扫描。
static int
RkgSurfAfbcFormatOk (uint32_t Dxgi)
{
  return Dxgi == RKG_DXGI_B8G8R8A8_UNORM || Dxgi == RKG_DXGI_B8G8R8X8_UNORM ||
         Dxgi == RKG_DXGI_R8G8B8A8_UNORM || Dxgi == RKG_DXGI_B8G8R8A8_UNORM_SRGB ||
         Dxgi == RKG_DXGI_B8G8R8X8_UNORM_SRGB || Dxgi == RKG_DXGI_R8G8B8A8_UNORM_SRGB ||
         Dxgi == RKG_DXGI_R10G10B10A2_UNORM;
}

// 校验一份来自用户态的 RKG_SURF_PRIV（调用者已拷到本地）并还原表面描述。AllocSize = 这个分配 KMD 实际给的大小（4 KiB 取整后）。
// 合格返回 1、填 *Out（含布局）；不合格返回 0，*Why 指向静态原因串（日志用），*Out 清零。
// 共用规则：魔数 / 版本对；Flags、RightOffset 为 0；宽高 1..RKG_SURF_MAX_DIM；单 mip、单 array 元素、无 MSAA；格式认得。
//   描述只返回 Width / Height / Format，多 mip 或多采样的分配这三项描述不全，宁可不描述。乘法全用 64 位。
// 线性（Modifier = RKG_SURF_MOD_LINEAR）：Pitch >= 宽 × 每像素字节且 <= RKG_SURF_MAX_PITCH；Pitch × Height <= AllocSize。
// AFBC（Modifier = RKG_SURF_MOD_AFBC）：格式在 RkgSurfAfbcFormatOk 的七种之内；Pitch = Wb × 64；
//   AllocSize >= RkgSurfAfbcSize 算出的总长（不要求相等，分配按 4 KiB 取整）。其余修饰符一律不认。
// NV12（DXGI 103）与 P010（DXGI 104）：只收线性；宽高为偶数；Pitch >= 宽 × 每样本字节（NV12 为 1、P010 为 2）且
//   <= RKG_SURF_MAX_PITCH；RkgSurfYuvLayout 算出的总长（P010 解码表面含紧凑区）<= AllocSize。描述的格式是 'NV12' 或
//   'P010' 四字符码，*Out 另带色度平面的起点。
// YUY2（DXGI 107）：打包 4:2:2、单平面，色度与亮度在同一个 32 位样本里交错，没有独立的色度平面（色度起点 0）。
//   只收线性；宽为偶数（一个样本含一对像素）；Pitch >= 宽 × 2 且 <= RKG_SURF_MAX_PITCH；Pitch × Height <= AllocSize。
//   描述的格式是 'YUY2' 四字符码。AYUV 等其余 YUV 格式仍按"格式不认得"不描述。
static int
RkgSurfValidate (const RKG_SURF_PRIV *P, uint64_t AllocSize, RKG_SURF_DESC *Out, const char **Why)
{
  uint32_t Bpp;
  uint32_t Fmt = RkgSurfDxgiToD3dddi(P->Format, &Bpp);
  RKG_SURF_AFBC_SIZE S;
  RKG_SURF_YUV_LAYOUT N;
  uint32_t Sample = (P->Format == RKG_DXGI_P010) ? 2u : 1u;

  Out->Width = Out->Height = Out->Format = Out->Pitch = Out->Layout = 0;
  Out->ChromaOffset = 0;
  if (P->Magic != RKG_SURF_PRIV_MAGIC || P->Version != RKG_SURF_PRIV_VERSION) {
    *Why = "bad magic / version";
  } else if ((P->Flags & ~RKG_SURF_PRIV_F_STEREO) != 0u ||
             ((P->Flags & RKG_SURF_PRIV_F_STEREO) == 0u && P->RightOffset != 0u)) {
    *Why = "flags / reserved field not 0";
  } else if (P->Width == 0 || P->Height == 0 || P->Width > RKG_SURF_MAX_DIM || P->Height > RKG_SURF_MAX_DIM) {
    *Why = "width / height 0 or above the limit";
  } else if (P->MipLevels != 1 || P->SampleCount != 1 ||
             (P->ArraySize != 1 && !((P->Flags & RKG_SURF_PRIV_F_STEREO) != 0u && P->ArraySize == 2u))) {
    *Why = "not a single-mip, single-element, non-MSAA surface";
  } else if ((P->Flags & RKG_SURF_PRIV_F_STEREO) != 0u) {
    uint32_t Reason = RKG_S3D_SURF_OK;

    // 立体主表面是一个线性分配里的两个视图；布局的判定次序与边界都在 dispout_s3d_calc.c 的 RkgS3dSurfCheck 里，主机与内核编同一份。
    if (Fmt == 0) {
      *Why = "DXGI format not known to the KMD";
    } else if (P->Pitch > RKG_SURF_MAX_PITCH || (uint64_t)P->Pitch < (uint64_t)P->Width * Bpp) {
      // 立体支先过与普通线性表面相同的格式、宽度与行距核对；RkgS3dSurfCheck 不知道每像素字节，不能替代这一条。
      *Why = "pitch below width x bytes-per-pixel or above the limit";
    } else if (RkgS3dSurfCheck(P->Width, P->Height, P->Pitch, P->Modifier, P->ArraySize, P->Flags, P->RightOffset,
                               AllocSize, &Reason) == 0u) {
      // 创建失败的原因要能让开发板日志直接指到越界的字段；判定次序与代码值由 RkgS3dSurfCheck 统一。
      switch (Reason) {
      case RKG_S3D_SURF_NOT_STEREO:       *Why = "stereo surface flag not set"; break;
      case RKG_S3D_SURF_BAD_MODIFIER:     *Why = "stereo surface is not linear"; break;
      case RKG_S3D_SURF_BAD_ARRAY_SIZE:   *Why = "stereo surface ArraySize is not 2"; break;
      case RKG_S3D_SURF_BAD_ALIGNMENT:    *Why = "stereo right-view offset is not 4 KiB aligned"; break;
      case RKG_S3D_SURF_SMALL_OFFSET:     *Why = "stereo right-view offset is before the left view end"; break;
      case RKG_S3D_SURF_ALLOCATION_SHORT: *Why = "stereo two views do not fit the allocation"; break;
      case RKG_S3D_SURF_BAD_FLAGS:        *Why = "stereo surface flags have unknown bits"; break;
      default:                            *Why = "stereo surface layout rejected"; break;
      }
    } else {
      Out->Width = P->Width;
      Out->Height = P->Height;
      Out->Format = Fmt;
      Out->Pitch = P->Pitch;
      Out->Layout = 0;
      *Why = NULL;
      return 1;
    }
  } else if (P->Format == RKG_DXGI_NV12 || P->Format == RKG_DXGI_P010) {
    // NV12 与 P010：只收线性；4:2:0 要求宽高为偶数；行距不小于亮度一行的字节数（宽 × 每样本字节）；总长放得进分配
    RkgSurfYuvLayout(P->Format, P->Width, P->Height, P->Pitch, P->BindFlags, &N);
    if (P->Modifier != RKG_SURF_MOD_LINEAR) {
      *Why = "NV12 / P010 surface is not linear";
    } else if ((P->Width & 1u) != 0u || (P->Height & 1u) != 0u) {
      *Why = "NV12 / P010 width / height not even";
    } else if (P->Pitch > RKG_SURF_MAX_PITCH || (uint64_t)P->Pitch < (uint64_t)P->Width * Sample) {
      *Why = "NV12 / P010 pitch below a luma row or above the limit";
    } else if (N.Total > AllocSize) {
      *Why = "NV12 / P010 planes (and the P010 compact area) do not fit the allocation";
    } else {
      Out->Width = P->Width;
      Out->Height = P->Height;
      Out->Format = (P->Format == RKG_DXGI_P010) ? RKG_D3DFMT_P010 : RKG_D3DFMT_NV12;
      Out->Pitch = P->Pitch;
      Out->Layout = 0;
      Out->ChromaOffset = N.ChromaOffset;
      *Why = NULL;
      return 1;
    }
  } else if (P->Format == RKG_DXGI_YUY2) {
    // YUY2：打包 4:2:2、单平面。只收线性；宽为偶数（一个 32 位样本含一对像素）；行距不小于一行的字节数（宽 × 2）；
    // 色度与亮度交错，没有独立的色度平面，色度起点保持 0
    if (P->Modifier != RKG_SURF_MOD_LINEAR) {
      *Why = "YUY2 surface is not linear";
    } else if ((P->Width & 1u) != 0u) {
      *Why = "YUY2 width not even";
    } else if (P->Pitch > RKG_SURF_MAX_PITCH || (uint64_t)P->Pitch < (uint64_t)P->Width * 2u) {
      *Why = "YUY2 pitch below a row or above the limit";
    } else if ((uint64_t)P->Pitch * P->Height > AllocSize) {
      *Why = "YUY2 pitch x height does not fit the allocation";
    } else {
      Out->Width = P->Width;
      Out->Height = P->Height;
      Out->Format = RKG_D3DFMT_YUY2;
      Out->Pitch = P->Pitch;
      Out->Layout = 0;
      *Why = NULL;
      return 1;
    }
  } else if (Fmt == 0) {
    *Why = "DXGI format not known to the KMD";
  } else if (P->Modifier == RKG_SURF_MOD_LINEAR) {
    if (P->Pitch > RKG_SURF_MAX_PITCH || (uint64_t)P->Pitch < (uint64_t)P->Width * Bpp) {
      *Why = "pitch below width x bytes-per-pixel or above the limit";
    } else if ((uint64_t)P->Pitch * P->Height > AllocSize) {
      *Why = "pitch x height does not fit the allocation";
    } else {
      Out->Width = P->Width;
      Out->Height = P->Height;
      Out->Format = Fmt;
      Out->Pitch = P->Pitch;
      Out->Layout = 0;
      *Why = NULL;
      return 1;
    }
  } else if (P->Modifier == RKG_SURF_MOD_AFBC) {
    if (!RkgSurfAfbcFormatOk(P->Format)) {
      *Why = "DXGI format cannot be AFBC";
    } else {
      RkgSurfAfbcSize(P->Width, P->Height, &S);
      if ((uint64_t)P->Pitch != S.Pitch) {
        *Why = "pitch is not Wb x 64 for AFBC";
      } else if (AllocSize < S.Total) {
        *Why = "allocation is shorter than the AFBC total size";
      } else {
        Out->Width = P->Width;
        Out->Height = P->Height;
        Out->Format = Fmt;
        Out->Pitch = P->Pitch;
        Out->Layout = 1;
        *Why = NULL;
        return 1;
      }
    }
  } else {
    *Why = "modifier not known to the KMD";
  }
  return 0;
}

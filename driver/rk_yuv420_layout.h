// rk_yuv420_layout.h：NV12、P010 两平面与紧凑区的布局公式——内核（surfdesc.h 的 RkgSurfYuvLayout）与 mesa vcore
//   （VideoFormatLayout.h）共用这一份。内核按它核共享 NV12、P010 表面的 RKG_SURF_PRIV（D3D12 的共享路径经 surfdesc.h
//   复用）；用户态 vcore 的 vfmtComputeLayout、vfmtComputeD3d12Layout、vfmtFillLayout、vfmtLayoutWithPitch 按它排
//   D3D10/11/9、D3D12 视频纹理与 PanVK 视频的布局。两端的单测共用 rk_yuv420_vectors.h 的向量表。
// 文档：KMD-MEM-ALLOC、VID-D11V-FMT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include <stddef.h>

// ---- 定宽整数：与 rk3588gpu_wddm.h 同款（用户态用 <stdint.h>；内核态 km/crt 里没有 stdint.h，用编译器内建类型） --------
// 本头不包含 rk3588gpu.h、ntddk.h、d3dkmddi.h：主机自测与内核都能直接包含。
#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(RKGPU_HAVE_STDINT_TYPES)
#    define RKGPU_HAVE_STDINT_TYPES 1
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned int       uint32_t;
typedef __int64            int64_t;
typedef unsigned __int64   uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

// ---- 布局（亮度平面在前、交错的 UV 平面紧随其后，两平面同一行距；P010 每样本 2 字节） ------------------------------
// 本头是 L1 纯计算头，不包含别的头：只带主仓库 driver/ 的 -I 的用户态目标与内核共同包含它。
//   * 对齐高度：BindFlags 带 DECODER 时 align(高, 64)，否则 = 高。64 行对齐是 VDPU381 的色度起点与 VP9 输出表面的
//     共同要求。CPU 可映射的创建方（D3D11 的 DYNAMIC、STAGING 用法或带 CPU 访问位）必须去掉 DECODER 再写进
//     RKG_SURF_PRIV.BindFlags：D3D11 的 Map 只交出行距，应用按 pData + 行距 × 高写色度，用户态、打开方与内核三方
//     要算出同一个色度起点（出处：mesa vcore VideoFormat.h 的 vfmtDecoderLayout）。
//   * 色度起点 = 行距 × 对齐高度；两平面的总长 = 色度起点 + 行距 × (对齐高度 ÷ 2)。单平面的打包格式（vcore 的 YUY2、
//     AYUV）只有亮度。
//   * 紧凑区：只有带 DECODER 的 P010 有（解码单元写 RK 紧凑 10 位，用户态驱动每帧再转成 P010 写进两个平面）。紧凑行距 =
//     align(ceil(宽 × 10 ÷ 8), 256)，紧凑亮度（紧凑行距 × 对齐高度）、紧凑色度（紧凑行距 × (对齐高度 ÷ 2)）依次接在
//     平面之后，计入总长。紧凑区只由本驱动读写，紧凑行距不随创建方的行距变。
//   * 行距由创建方写进 RKG_SURF_PRIV.Pitch，打开方与内核都不重算它；本头只给公式，行距的口径见契约头 §15 的
//     RKG_SURF_PITCH_ALIGN。
//   * 全用 64 位乘法：内核按 64 位的对齐高度相乘（高接近 2^32 时对齐高度超出 32 位），vcore 先把对齐高度截成 32 位再用。
//   * 取整写成 ((x + a - 1) / a) * a；a 是 2 的幂，与 vcore 的掩码写法逐值相同。
#define RKG_YUV420_BIND_DECODER          0x200u   // D3D11_DDI_BIND_DECODER [SDK: um/d3d10umddi.h]
#define RKG_YUV420_DECODER_HEIGHT_ALIGN  64u      // VDPU381 的色度起点与 VP9 输出表面的共同要求
#define RKG_YUV420_COMPACT_PITCH_ALIGN   256u     // 紧凑区行距的对齐（与创建口径的 256 含义不同）

typedef struct _RKG_YUV420_PLANES {
  uint64_t ChromaOffset;     // 两平面时 = Pitch × AlignedHeight；PlaneCount 为 1（vcore 的 YUY2、AYUV）时为 0
  uint64_t CompactOffset0;   // 紧凑亮度起点；CompactPitch 为 0 时为 0
  uint64_t CompactOffset1;   // 紧凑色度起点；CompactPitch 为 0 时为 0
  uint64_t RawTotal;         // 平面与紧凑区的总长，未按页取整
} RKG_YUV420_PLANES;

// Decoder 非 0 时 align(Height, 64)，否则 = Height。按 64 位返回：内核用 64 位值相乘，vcore 照旧截成 32 位再用
static __inline uint64_t
RkgYuv420AlignedHeight (uint32_t Height, int Decoder)
{
  if (Decoder == 0) {
    return (uint64_t)Height;
  }
  return (((uint64_t)Height + RKG_YUV420_DECODER_HEIGHT_ALIGN - 1u) / RKG_YUV420_DECODER_HEIGHT_ALIGN) *
         RKG_YUV420_DECODER_HEIGHT_ALIGN;
}

// 一行 Width 个 10 位样本的字节数 ceil(Width × 10 ÷ 8)。色度平面一行是 Width ÷ 2 对交错的 Cb、Cr，同样是 Width 个样本
static __inline uint64_t
RkgYuv420CompactRowBytes (uint32_t Width)
{
  return ((uint64_t)Width * 10u + 7u) / 8u;
}

// align(RkgYuv420CompactRowBytes(Width), 256)
static __inline uint64_t
RkgYuv420CompactPitch (uint32_t Width)
{
  return ((RkgYuv420CompactRowBytes(Width) + RKG_YUV420_COMPACT_PITCH_ALIGN - 1u) / RKG_YUV420_COMPACT_PITCH_ALIGN) *
         RKG_YUV420_COMPACT_PITCH_ALIGN;
}

// 亮度 = Pitch × AlignedHeight；PlaneCount == 2 时色度 = Pitch × (AlignedHeight ÷ 2) 接在亮度之后，PlaneCount 不是 2 时
//   只有亮度；CompactPitch 非 0 时紧凑亮度（CompactPitch × AlignedHeight）、紧凑色度（CompactPitch × (AlignedHeight ÷ 2)）
//   依次接在后面（与 PlaneCount 无关）。*Out 的每个字段都写
static __inline void
RkgYuv420Planes (uint64_t Pitch, uint64_t AlignedHeight, uint32_t PlaneCount, uint64_t CompactPitch,
                 RKG_YUV420_PLANES *Out)
{
  uint64_t Luma = Pitch * AlignedHeight;
  uint64_t Raw = Luma;

  Out->ChromaOffset = 0u;
  if (PlaneCount == 2u) {
    Out->ChromaOffset = Luma;
    Raw = Luma + Pitch * (AlignedHeight / 2u);
  }
  Out->CompactOffset0 = 0u;
  Out->CompactOffset1 = 0u;
  if (CompactPitch != 0u) {
    uint64_t CompactLuma = CompactPitch * AlignedHeight;

    Out->CompactOffset0 = Raw;
    Out->CompactOffset1 = Raw + CompactLuma;
    Raw += CompactLuma + CompactPitch * (AlignedHeight / 2u);
  }
  Out->RawTotal = Raw;
}

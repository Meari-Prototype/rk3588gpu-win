// stdalloc.h：标准分配（DxgkDdiGetStandardAllocationDriverData）的尺寸、行距与受理判定，写给 dxgkrnl 的私有数据的
//   布局与填法（RkgStdFillPriv），以及跨适配器分配在 DxgkDdiCreateAllocation 里要改报的两个标志（RkgStdCreateFlags）。
//   纯逻辑：alloc.c 用它，
//   test\hosttest_core.c 与 D3D12 用户态驱动（mesa 的 d3d12_shared_rules.h，认跨适配器堆）直接编同一份；
//   函数写成 static __inline，只用到一部分的编译单元不报未用函数。
// 文档：KMD-MEM-STD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据：
//   * 类型与 GDI 子类型的数值 [SDK: shared/d3dkmdt.h 的 D3DKMDT_STANDARDALLOCATION_TYPE 与 D3DKMDT_GDISURFACETYPE]；GDI 表面的入参是
//     D3DKMDT_GDISURFACEDATA 的宽、高、格式、子类型，行距是出参 [SDK: shared/d3dkmdt.h 的 D3DKMDT_GDISURFACEDATA]。
//   * 跨适配器资源是线性的单个分配，行距按 128 字节对齐，高按 4 行对齐，起址按页对齐
//     [SDK: shared/d3dukmdt.h 的 D3DKMT_CROSS_ADAPTER_RESOURCE_PITCH_ALIGNMENT 与 _HEIGHT_ALIGNMENT]
//     [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/using-cross-adapter-resources-in-a-hybrid-system.md:32-42]。
//   * D3D12 的跨适配器堆（OpenExistingHeapFromAddress 与运行时的自动面包屑缓冲）到达本 DDI 时是 GDI 子类型 7、
//     格式 UNKNOWN、宽 = 字节数、高 1（开发板实测：type 4 65536x1 fmt 0 gdi type 7）。微软样例按"线性缓冲、
//     大小 = 宽、行距 = 宽"受理这一组 [参考: ext-src/graphics-driver-samples/compute-only-sample/coskmd/CosKmdAdapter.cpp:2417-2459]。
//   * 已有系统内存作后备时，地址按页对齐、大小是页的整数倍
//     [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_allocationinfoflags_wddm2_0.md:87]。
//
// 不依赖 WDK 头：类型与子类型的数值写成本文件常量，alloc.c 用 C_ASSERT 对 WDK 枚举核；每像素字节数由调用者按
// D3DDDIFORMAT 算好传入（alloc.c 的 RkgStdBytesPerPixel）。
#pragma once

#include "rk3588gpu_wddm.h"

#define RKG_STD_TYPE_SHAREDPRIMARY   1u   // D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE
#define RKG_STD_TYPE_SHADOW          2u   // D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE
#define RKG_STD_TYPE_STAGING         3u   // D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE
#define RKG_STD_TYPE_GDI             4u   // D3DKMDT_STANDARDALLOCATION_GDISURFACE
#define RKG_STD_GDI_EXISTINGSYSMEM   5u   // D3DKMDT_GDISURFACE_EXISTINGSYSMEM
#define RKG_STD_GDI_XA               7u   // D3DKMDT_GDISURFACE_TEXTURE_CROSSADAPTER
#define RKG_STD_GDI_XA_CPUVISIBLE    8u   // D3DKMDT_GDISURFACE_TEXTURE_CPUVISIBLE_CROSSADAPTER（系统保留）

#define RKG_STD_PITCH_ALIGN          RKG_SURF_PITCH_ALIGN   // 普通标准表面的行距对齐 = 契约头的创建口径（是 128 的整数倍）
#define RKG_STD_MAX_DIM              16384u   // 普通标准表面与跨适配器表面的宽高上限
#define RKG_STD_XA_PITCH_ALIGN       128u     // D3DKMT_CROSS_ADAPTER_RESOURCE_PITCH_ALIGNMENT
#define RKG_STD_XA_HEIGHT_ALIGN      4u       // D3DKMT_CROSS_ADAPTER_RESOURCE_HEIGHT_ALIGNMENT
#define RKG_STD_XA_HEAP_PAGE         4096u    // 跨适配器堆的字节数须是页的整数倍

// 标准分配的私有数据：GetStandardAllocationDriverData 第二趟写、dxgkrnl 原样交给 CreateAllocation；打开这块分配时
// dxgkrnl 把同一份数据作为第一项分配的私有数据交给用户态驱动（D3D12 用户态驱动按它认出跨适配器堆，
// mesa 的 d3d12_shared_rules.h 包含本文件）。前 48 B 是 RKG_ALLOC_PRIV2（Size 是分配字节数，Alignment 0 = 4 KiB，
// Flags 是 RKG_ALLOC_PRIV_F_* 位），后面是表面描述，字段宽度固定，内核、主机单测与用户态驱动看到同一布局。
#define RKG_STD_PRIV_MAGIC           0x53474B52u   // 'R','K','G','S'

typedef struct _RKG_STD_ALLOC_PRIV {
  RKG_ALLOC_PRIV2 Priv2;              //  0 Magic 'AKGR'、Version 2、Size、Alignment 0
  uint32_t        StdMagic;           // 48 RKG_STD_PRIV_MAGIC
  uint32_t        StdType;            // 52 D3DKMDT_STANDARDALLOCATION_TYPE（1～4）
  uint32_t        Width;              // 56 跨适配器堆为字节数
  uint32_t        Height;             // 60
  uint32_t        Format;             // 64 D3DDDIFORMAT（暂存表面恒 X8R8G8B8；跨适配器堆为 0 = UNKNOWN）
  uint32_t        Pitch;              // 68 字节行距
  uint32_t        GdiType;            // 72 D3DKMDT_GDISURFACETYPE（类型 4 才有）
  uint32_t        RefreshNumerator;   // 76 D3DDDI_RATIONAL.Numerator（类型 1 才有）
  uint32_t        RefreshDenominator; // 80 D3DDDI_RATIONAL.Denominator（类型 1 才有）
  uint32_t        Reserved;           // 84 0（补齐到 RKG_ALLOC_PRIV2.Size 的 8 字节对齐）
} RKG_STD_ALLOC_PRIV;                 // 88 B

RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_STD_ALLOC_PRIV, StdMagic) == 48, "RKG_STD_ALLOC_PRIV.StdMagic at 48");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_STD_ALLOC_PRIV, GdiType) == 72, "RKG_STD_ALLOC_PRIV.GdiType at 72");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_STD_ALLOC_PRIV) == 88, "RKG_STD_ALLOC_PRIV must be 88 bytes");

// 判定结果
#define RKG_STD_OK                   0u
#define RKG_STD_INVALID              1u   // 驱动返回 STATUS_INVALID_PARAMETER
#define RKG_STD_NOT_SUPPORTED        2u   // 驱动返回 STATUS_NOT_SUPPORTED

// 受理后的种类
#define RKG_STD_KIND_SURFACE         0u   // 类型 1～4 的普通线性表面
#define RKG_STD_KIND_XA_HEAP         1u   // 跨适配器堆：格式 UNKNOWN，宽 = 字节数，高 1
#define RKG_STD_KIND_XA_SURFACE      2u   // 带格式的跨适配器线性表面

typedef struct _RKG_STD_IN {
  uint32_t StdType;    // D3DKMDT_STANDARDALLOCATION_TYPE
  uint32_t Width;
  uint32_t Height;
  uint32_t Format;     // D3DDDIFORMAT；暂存表面由调用者填 X8R8G8B8
  uint32_t GdiType;    // D3DKMDT_GDISURFACETYPE，类型 4 才有，其余为 0
  uint32_t Bpp;        // Format 的每像素字节数，不认的格式为 0
  uint32_t RefreshNumerator;     // 刷新率（类型 1 才有，其余为 0）：只抄进私有数据，不参与判定
  uint32_t RefreshDenominator;
} RKG_STD_IN;

typedef struct _RKG_STD_PLAN {
  uint32_t    Result;     // RKG_STD_OK / RKG_STD_INVALID / RKG_STD_NOT_SUPPORTED
  uint32_t    Kind;       // RKG_STD_KIND_*（Result 为 OK 时有效）
  uint32_t    Pitch;      // 字节行距
  uint32_t    PrivFlags;  // 写进私有数据 RKG_ALLOC_PRIV.Flags 的 RKG_ALLOC_PRIV_F_* 位
  uint64_t    Size;       // 写进 RKG_ALLOC_PRIV2.Size 的字节数
  const char *Field;      // 拒绝时：出问题的字段名
  uint64_t    Value;      // 拒绝时：该字段的取值
  const char *Why;        // 拒绝时：原因（英文，进日志）；同一原因恒为同一指针
} RKG_STD_PLAN;

static __inline void
RkgStdReject (RKG_STD_PLAN *Out, uint32_t Result, const char *Field, uint64_t Value, const char *Why)
{
  Out->Result = Result;
  Out->Field = Field;
  Out->Value = Value;
  Out->Why = Why;
}

// 跨适配器子类型（7，以及同族的系统保留值 8）
static __inline int
RkgStdIsCrossAdapter (uint32_t StdType, uint32_t GdiType)
{
  return StdType == RKG_STD_TYPE_GDI && (GdiType == RKG_STD_GDI_XA || GdiType == RKG_STD_GDI_XA_CPUVISIBLE);
}

// 跨适配器子类型、格式 UNKNOWN（0）：D3D12 的跨适配器堆
static __inline int
RkgStdIsCrossAdapterHeap (uint32_t StdType, uint32_t GdiType, uint32_t Format)
{
  return RkgStdIsCrossAdapter(StdType, GdiType) && Format == 0u;
}

// 判定次序：
//   1. 类型不在 1～4 → NOT_SUPPORTED；GDI 子类型 5（要已有系统内存后备的 GDI 表面）→ NOT_SUPPORTED。
//   2. GDI 子类型 7、8 且格式 UNKNOWN：跨适配器堆。高须为 1，宽须为非 0 的页整数倍；行距 = 宽，大小 = 宽；
//      私有标志带 F_UNCACHED（GPU 侧不经 L2，见 alloc.c 的说明）。
//   3. GDI 子类型 7、8 且有格式：跨适配器线性表面。宽高非 0 且不超过 16384、格式认得；
//      行距 = 宽 × 每像素字节向上对齐到 128，大小 = 行距 × 高向上对齐到 4 行。
//   4. 其余：普通线性表面。宽高非 0 且不超过 16384、格式认得；行距 = 宽 × 每像素字节向上对齐到 256，大小 = 行距 × 高。
// 参数为空返回 0，否则返回 1（结果在 Out->Result）。
static __inline int
RkgStdPlan (const RKG_STD_IN *In, RKG_STD_PLAN *Out)
{
  uint64_t Row;
  uint32_t Align;

  if (In == NULL || Out == NULL) {
    return 0;
  }
  Out->Result = RKG_STD_OK;
  Out->Kind = RKG_STD_KIND_SURFACE;
  Out->Pitch = 0u;
  Out->PrivFlags = 0u;
  Out->Size = 0u;
  Out->Field = NULL;
  Out->Value = 0u;
  Out->Why = NULL;
  if (In->StdType < RKG_STD_TYPE_SHAREDPRIMARY || In->StdType > RKG_STD_TYPE_GDI) {
    RkgStdReject(Out, RKG_STD_NOT_SUPPORTED, "StandardAllocationType", In->StdType,
                 "only standard allocation types 1 to 4 are implemented");
    return 1;
  }
  if (In->StdType == RKG_STD_TYPE_GDI && In->GdiType == RKG_STD_GDI_EXISTINGSYSMEM) {
    RkgStdReject(Out, RKG_STD_NOT_SUPPORTED, "pCreateGdiSurfaceData->Type", In->GdiType,
                 "GDI surfaces backed by existing system memory are not implemented");
    return 1;
  }
  if (RkgStdIsCrossAdapterHeap(In->StdType, In->GdiType, In->Format)) {
    if (In->Height != 1u) {
      RkgStdReject(Out, RKG_STD_INVALID, "pCreateGdiSurfaceData->Height", In->Height,
                   "a cross-adapter heap (format UNKNOWN) is described as Width bytes by 1 row");
      return 1;
    }
    if (In->Width == 0u || (In->Width % RKG_STD_XA_HEAP_PAGE) != 0u) {
      RkgStdReject(Out, RKG_STD_INVALID, "pCreateGdiSurfaceData->Width", In->Width,
                   "a cross-adapter heap must be a non-zero multiple of the 4 KiB page");
      return 1;
    }
    Out->Kind = RKG_STD_KIND_XA_HEAP;
    Out->Pitch = In->Width;
    Out->Size = In->Width;
    Out->PrivFlags = RKG_ALLOC_PRIV_F_UNCACHED;
    return 1;
  }
  if (In->Width == 0u || In->Width > RKG_STD_MAX_DIM) {
    RkgStdReject(Out, RKG_STD_INVALID, "Width", In->Width, "width is 0 or above 16384");
    return 1;
  }
  if (In->Height == 0u || In->Height > RKG_STD_MAX_DIM) {
    RkgStdReject(Out, RKG_STD_INVALID, "Height", In->Height, "height is 0 or above 16384");
    return 1;
  }
  if (In->Bpp == 0u) {
    RkgStdReject(Out, RKG_STD_INVALID, "Format", In->Format, "the format has no known bytes per pixel");
    return 1;
  }
  Align = RkgStdIsCrossAdapter(In->StdType, In->GdiType) ? RKG_STD_XA_PITCH_ALIGN : RKG_STD_PITCH_ALIGN;
  Row = ((uint64_t)In->Width * In->Bpp + (Align - 1u)) & ~(uint64_t)(Align - 1u);   // ≤ 16384 × 8，不溢出 32 位
  Out->Pitch = (uint32_t)Row;
  if (RkgStdIsCrossAdapter(In->StdType, In->GdiType)) {
    Out->Kind = RKG_STD_KIND_XA_SURFACE;
    Out->Size = Row * (((uint64_t)In->Height + (RKG_STD_XA_HEIGHT_ALIGN - 1u)) & ~(uint64_t)(RKG_STD_XA_HEIGHT_ALIGN - 1u));
  } else {
    Out->Size = Row * In->Height;
  }
  return 1;
}

// 第二趟写给 dxgkrnl 的私有数据：按入参与受理结果（RkgStdPlan 返回 OK 的 P）填 RKG_STD_ALLOC_PRIV。整块先清零；
// RKG_ALLOC_PRIV2 的对齐 0 表示 4 KiB；Flags 取 P->PrivFlags（跨适配器堆带 F_UNCACHED，其余为 0）。
// 内核驱动（alloc.c）、主机单测与 D3D12 用户态驱动的单测都用它造同一份数据。
static __inline void
RkgStdFillPriv (const RKG_STD_IN *In, const RKG_STD_PLAN *P, RKG_STD_ALLOC_PRIV *S)
{
  uint8_t *Byte = (uint8_t *)S;
  uint32_t i;

  for (i = 0u; i < (uint32_t)sizeof(*S); i++) {     // 逐字节清零：本文件只包含 rk3588gpu_wddm.h，不要求包含方带 string.h
    Byte[i] = 0u;
  }
  S->Priv2.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  S->Priv2.Base.Version = RKG_ALLOC_PRIV_VERSION_2;
  S->Priv2.Base.Flags = (uint16_t)P->PrivFlags;
  S->Priv2.Size = P->Size;
  S->StdMagic = RKG_STD_PRIV_MAGIC;
  S->StdType = In->StdType;
  S->Width = In->Width;
  S->Height = In->Height;
  S->Format = In->Format;
  S->Pitch = P->Pitch;
  S->GdiType = In->GdiType;
  S->RefreshNumerator = In->RefreshNumerator;
  S->RefreshDenominator = In->RefreshDenominator;
}

// DxgkDdiCreateAllocation 收到的一项私有数据是不是标准分配的（长度够且魔数对）：是则回指针，否则返回 NULL。
static __inline const RKG_STD_ALLOC_PRIV *
RkgStdFromPriv (const void *Priv, uint32_t PrivSize)
{
  if (Priv == NULL || PrivSize < (uint32_t)sizeof(RKG_STD_ALLOC_PRIV) ||
      ((const RKG_STD_ALLOC_PRIV *)Priv)->StdMagic != RKG_STD_PRIV_MAGIC) {
    return NULL;
  }
  return (const RKG_STD_ALLOC_PRIV *)Priv;
}

// DxgkDdiCreateAllocation 收到的带 'RKGS' 的私有数据是不是本驱动第二趟会写出的那一份。返回 1 = 是。
// 魔数是公开的常量，用户态建分配时也可以在私有数据的偏移 48 处放上它，所以只认魔数不够：按这份数据里的类型、宽、
// 高、格式与 GDI 子类型重算一次（RkgStdPlan，与查询时同一规则），行距、RKG_ALLOC_PRIV2.Size 与 F_UNCACHED 位都
// 要与重算的结果相同。不相同时宽高与行距同分配的实际大小对不上，后面按它做的 Blt、翻页与缓存属性都不可信。
// Bpp 由调用者按 S->Format 算（同 RkgStdPlan 的入参）。不合格时 *P 的 Field、Value、Why 给出字段、取值与原因。
static __inline int
RkgStdPrivCheck (const RKG_STD_ALLOC_PRIV *S, uint32_t Bpp, RKG_STD_PLAN *P)
{
  RKG_STD_IN In;

  if (S == NULL || P == NULL) {
    return 0;
  }
  In.StdType = S->StdType;
  In.Width = S->Width;
  In.Height = S->Height;
  In.Format = S->Format;
  In.GdiType = S->GdiType;
  In.Bpp = Bpp;
  In.RefreshNumerator = S->RefreshNumerator;       // 不参与判定
  In.RefreshDenominator = S->RefreshDenominator;
  (void)RkgStdPlan(&In, P);
  if (P->Result != RKG_STD_OK) {
    return 0;
  }
  if (S->Pitch != P->Pitch) {
    RkgStdReject(P, RKG_STD_INVALID, "Pitch", S->Pitch, "the pitch is not the one the driver computes for this size and format");
    return 0;
  }
  if (S->Priv2.Size != P->Size) {
    RkgStdReject(P, RKG_STD_INVALID, "Priv2.Size", S->Priv2.Size,
                 "the allocation size is not the one the driver computes for this size and format");
    return 0;
  }
  if (((uint32_t)S->Priv2.Base.Flags & RKG_ALLOC_PRIV_F_UNCACHED) != P->PrivFlags) {
    RkgStdReject(P, RKG_STD_INVALID, "Priv2.Base.Flags", S->Priv2.Base.Flags,
                 "the uncached flag is not the one the driver sets for this kind of standard allocation");
    return 0;
  }
  return 1;
}

// 跨适配器标准分配在 DxgkDdiCreateAllocation 里改报的两个标志。Std 是 RkgStdFromPriv 的结果（NULL = 不是标准分配），
// PermanentSysMem 是分配上报表给的值：
//   - 跨适配器分配（GDI 子类型 7、8）：PermanentSysMem 恒 0。dxgmms2 要求跨适配器分配可共享，Shareable 不许与
//     PermanentSysMem 同置（依据见 alloc.c 的 RkgDxgkCreateAllocation）。
//   - 其中格式 UNKNOWN 的跨适配器堆：Cached 1。后备是应用的 CPU 可缓存的已有内存，WDK 要求此时报 Cached。
//   - 其余分配：PermanentSysMem 不变，Cached 0。
typedef struct _RKG_STD_CREATE_FLAGS {
  uint32_t CrossAdapter;      // 1 = 跨适配器标准分配
  uint32_t Heap;              // 1 = 其中的跨适配器堆
  uint32_t PermanentSysMem;   // 报给 VidMm 的 FlagsWddm2.PermanentSysMem
  uint32_t Cached;            // 报给 VidMm 的 FlagsWddm2.Cached
} RKG_STD_CREATE_FLAGS;

static __inline RKG_STD_CREATE_FLAGS
RkgStdCreateFlags (const RKG_STD_ALLOC_PRIV *Std, uint32_t PermanentSysMem)
{
  RKG_STD_CREATE_FLAGS F;

  F.CrossAdapter = (Std != NULL && RkgStdIsCrossAdapter(Std->StdType, Std->GdiType)) ? 1u : 0u;
  F.Heap = (Std != NULL && RkgStdIsCrossAdapterHeap(Std->StdType, Std->GdiType, Std->Format)) ? 1u : 0u;
  F.PermanentSysMem = (F.CrossAdapter != 0u) ? 0u : PermanentSysMem;
  F.Cached = F.Heap;
  return F;
}

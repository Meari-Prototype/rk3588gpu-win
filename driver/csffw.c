// csffw.c：Mali CSF 固件镜像解析、全局接口控制区校验、非缓存内存对齐拷贝/清零的实现——纯逻辑，驱动与主机自测共用。
// 文档：KMD-FW-LOAD、KMD-FW-BOOT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 解析与校验规则照 Linux panthor（GPL-2.0 or MIT 双许可，这里按 MIT 使用）：
//   panthor_fw.c：Copyright 2023 Collabora ltd.
// 只做计算：不分配内存、不访问硬件、不调用 CRT/内核函数（驱动和 MSVC x64 主机程序编同一份源码）。
#include "csffw.h"

// 小端读 32 位，按字节读，源可以不对齐（固件镜像在普通内存里）
static CSF_U32
CsfRd32 (const CSF_U8 *P)
{
  return (CSF_U32)P[0] | ((CSF_U32)P[1] << 8) | ((CSF_U32)P[2] << 16) | ((CSF_U32)P[3] << 24);
}

static int
CsfFail (CSF_FW_INFO *Info, int Code, CSF_U32 Offset, const char *Why)
{
  Info->Error = Why;
  Info->ErrorOffset = Offset;
  return Code;
}

// IFACE entry：panthor_fw.c panthor_fw_load_section_entry() 的检查顺序与结论
static int
CsfParseSection (const CSF_U8 *Image, CSF_U32 Size, CSF_FW_INFO *Info, CSF_U32 Off, CSF_U32 Ehdr,
                 CSF_U32 BodyOff, CSF_U32 BodyLen, const CSF_FW_SECTION **Out)
{
  const CSF_U8   *B = Image + BodyOff;
  CSF_FW_SECTION *S;
  CSF_U32        SecSize;
  CSF_U32        DataSize;

  // panthor_fw_binary_iter_read(&hdr, 20)：段头不够 20 字节 → "Firmware too small"
  if (BodyLen < 20) {
    return CsfFail(Info, CSF_E_TRUNCATED, Off, "section entry smaller than its 20-byte header");
  }
  if (Info->SectionCount >= CSF_FW_MAX_SECTIONS) {
    return CsfFail(Info, CSF_E_TOO_MANY, Off, "more IFACE entries than CSF_FW_MAX_SECTIONS");
  }

  S = &Info->Section[Info->SectionCount];
  S->EntryOffset = Off;
  S->Ehdr        = Ehdr;
  S->Flags       = CsfRd32(B + 0);
  S->VaStart     = CsfRd32(B + 4);
  S->VaEnd       = CsfRd32(B + 8);
  S->DataStart   = CsfRd32(B + 12);
  S->DataEnd     = CsfRd32(B + 16);
  S->NameOffset  = BodyOff + 20;          // name_len = iter->size - iter->offset（entry 剩余字节）
  S->NameLen     = BodyLen - 20;
  S->ReadOnly    = (S->Flags & CSF_IFACE_WR) ? 0u : 1u;
  S->NoExec      = (S->Flags & CSF_IFACE_EX) ? 0u : 1u;
  S->Cached      = ((S->Flags & CSF_IFACE_CACHE_MODE_MASK) == CSF_IFACE_CACHE_MODE_CACHED) ? 1u : 0u;
  S->Load        = 0;
  S->SkipReason  = CSF_SKIP_NONE;
  Info->SectionCount++;
  *Out = S;

  if (S->DataEnd < S->DataStart) {
    return CsfFail(Info, CSF_E_SECTION, Off, "section data.end < data.start");
  }
  if (S->VaEnd < S->VaStart) {
    return CsfFail(Info, CSF_E_SECTION, Off, "section va.end < va.start");
  }
  if (S->DataEnd > Size) {                // 注意：比的是整个文件长度（fw->size），不是头部 size
    return CsfFail(Info, CSF_E_SECTION, Off, "section data beyond the end of the image");
  }
  if (((S->VaStart | S->VaEnd) & (CSF_PAGE_SIZE - 1)) != 0) {
    return CsfFail(Info, CSF_E_SECTION, Off, "section VA not 4 KiB aligned");
  }
  if ((S->Flags & ~CSF_IFACE_SUPPORTED) != 0) {
    return CsfFail(Info, CSF_E_FLAGS, Off, "section has unsupported flags");
  }
  if ((S->Flags & CSF_IFACE_PROT) != 0) {  // "Firmware protected mode entry is not supported, ignoring"
    S->SkipReason = CSF_SKIP_PROT;
    return CSF_OK;
  }
  if (S->VaStart == CSF_MCU_SHARED_VA && (S->Flags & CSF_IFACE_SHARED) == 0) {
    return CsfFail(Info, CSF_E_SHARED, Off, "section at 0x04000000 must be SHARED");
  }

  SecSize  = S->VaEnd - S->VaStart;
  DataSize = S->DataEnd - S->DataStart;
  if (DataSize > SecSize) {
    return CsfFail(Info, CSF_E_SECTION, Off, "section data exceeds section size");
  }
  if (SecSize == 0) {
    S->SkipReason = CSF_SKIP_EMPTY;
    return CSF_OK;
  }
  if (Info->LoadBytes + SecSize < Info->LoadBytes) {
    return CsfFail(Info, CSF_E_SECTION, Off, "section sizes overflow");
  }

  S->Load = 1;
  Info->LoadBytes += SecSize;
  if (S->VaStart == CSF_MCU_SHARED_VA) {   // ptdev->fw->shared_section = section
    Info->SharedIndex = Info->SectionCount - 1;
  }
  return CSF_OK;
}

// BUILD_INFO_METADATA：panthor_fw.c panthor_fw_read_build_info()。内容不合格只忽略，不算错（同 panthor）。
static void
CsfParseBuildInfo (const CSF_U8 *Image, CSF_U32 Size, CSF_FW_INFO *Info, CSF_U32 MetaStart, CSF_U32 MetaSize)
{
  static const CSF_U8 Header[] = "git_sha: ";
  const CSF_U32       HeaderLen = sizeof(Header) - 1;
  CSF_U32             i;

  if (MetaStart > Size || MetaSize > Size - MetaStart || MetaSize <= HeaderLen) {
    return;                                // "Firmware build info corrupt"
  }
  for (i = 0; i < HeaderLen; i++) {
    if (Image[MetaStart + i] != Header[i]) {
      return;                              // 不是认识的元数据
    }
  }
  if (Image[MetaStart + MetaSize - 1] != 0) {
    return;                                // "Firmware's git sha is not NULL terminated"
  }

  Info->BuildInfoOffset = MetaStart + HeaderLen;
  for (i = Info->BuildInfoOffset; i < MetaStart + MetaSize && Image[i] != 0; i++) {
  }
  Info->BuildInfoLen = i - Info->BuildInfoOffset;
}

int
CsfFwParse (const CSF_U8 *Image, CSF_U32 Size, CSF_FW_INFO *Info, CSF_FW_ENTRY_FN *OnEntry, void *Ctx)
{
  static const CSF_FW_INFO Zero = { 0 };
  CSF_U32  Off;
  CSF_U32  End;
  CSF_U32  i;
  CSF_U32  j;
  int      Rc;

  *Info = Zero;
  Info->ImageSize   = Size;
  Info->SharedIndex = CSF_NO_INDEX;
  Info->Error       = "ok";

  // 文件头（panthor_fw_load()）
  if (Image == CSF_NULL || Size < CSF_FW_HDR_SIZE) {
    return CsfFail(Info, CSF_E_TRUNCATED, 0, "image smaller than the 20-byte header");
  }
  Info->Magic       = CsfRd32(Image + 0);
  Info->Minor       = Image[4];
  Info->Major       = Image[5];
  Info->VersionHash = CsfRd32(Image + 8);
  Info->EntriesEnd  = CsfRd32(Image + 16);
  if (Info->Magic != CSF_FW_HDR_MAGIC) {
    return CsfFail(Info, CSF_E_MAGIC, 0, "invalid firmware magic");
  }
  if (Info->Major != CSF_FW_HDR_MAJOR_MAX) {
    return CsfFail(Info, CSF_E_VERSION, 0, "unsupported firmware binary header major version");
  }
  if (Info->EntriesEnd > Size) {
    return CsfFail(Info, CSF_E_TRUNCATED, 0, "firmware image is truncated (header size > file length)");
  }

  // entry 区：iter.size = hdr.size，从偏移 20 解析到 hdr.size（panthor_fw_load_entry()）
  End = Info->EntriesEnd;
  Off = CSF_FW_HDR_SIZE;
  while (Off < End) {
    CSF_FW_ENTRY E;
    CSF_U32      Ehdr;
    CSF_U32      ESize;
    CSF_U32      BodyOff;
    CSF_U32      BodyLen;

    if (End - Off < 4) {
      return CsfFail(Info, CSF_E_TRUNCATED, Off, "entry header beyond the entry area");
    }
    Ehdr    = CsfRd32(Image + Off);
    ESize   = CSF_ENTRY_SIZE(Ehdr);
    BodyOff = Off + 4;
    if ((BodyOff % 4) != 0 || (ESize % 4) != 0) {
      return CsfFail(Info, CSF_E_ALIGN, Off, "entry is not 32-bit aligned");
    }
    if (ESize < 4) {                       // panthor：size - sizeof(ehdr) 下溢，子迭代器越界
      return CsfFail(Info, CSF_E_ENTRY, Off, "entry size smaller than its header");
    }
    BodyLen = ESize - 4;
    if (BodyLen > End - BodyOff) {         // panthor_fw_binary_sub_iter_init()："Firmware entry too long"
      return CsfFail(Info, CSF_E_ENTRY, Off, "entry too long");
    }

    E.Offset    = Off;
    E.Ehdr      = Ehdr;
    E.Type      = CSF_ENTRY_TYPE(Ehdr);
    E.Size      = ESize;
    E.Body      = Image + BodyOff;
    E.BodyLen   = BodyLen;
    E.Section   = CSF_NULL;
    E.MetaStart = 0;
    E.MetaSize  = 0;

    switch (E.Type) {
    case CSF_ENTRY_TYPE_IFACE:
      Rc = CsfParseSection(Image, Size, Info, Off, Ehdr, BodyOff, BodyLen, &E.Section);
      if (Rc != CSF_OK) {
        return Rc;
      }
      break;
    case CSF_ENTRY_TYPE_BUILD_INFO:
      if (BodyLen < 8) {                   // panthor_fw_binary_iter_read(&hdr, 8) 失败 → 整个加载失败
        return CsfFail(Info, CSF_E_ENTRY, Off, "build info entry smaller than its 8-byte header");
      }
      E.MetaStart = CsfRd32(E.Body + 0);
      E.MetaSize  = CsfRd32(E.Body + 4);
      CsfParseBuildInfo(Image, Size, Info, E.MetaStart, E.MetaSize);
      break;
    case CSF_ENTRY_TYPE_CONFIG:            // panthor："FIXME: handle those entry types?" → 忽略
    case CSF_ENTRY_TYPE_FUTF_TEST:
    case CSF_ENTRY_TYPE_TRACE_BUFFER:
    case CSF_ENTRY_TYPE_TIMELINE_METADATA:
      break;
    default:
      if ((Ehdr & CSF_ENTRY_OPTIONAL) == 0) {
        return CsfFail(Info, CSF_E_UNKNOWN, Off, "unsupported non-optional entry type");
      }
      break;
    }

    Info->EntryCount++;
    if (OnEntry != CSF_NULL) {
      OnEntry(Ctx, &E);
    }
    Off = BodyOff + BodyLen;
  }

  if (Info->SharedIndex == CSF_NO_INDEX) {
    return CsfFail(Info, CSF_E_SHARED, End, "shared interface region not found");
  }

  // 要装载的段 VA 不能重叠（panthor 由 drm_gpuvm 拒绝重叠映射；我们的页表生成也会拒绝，这里先查出来）
  for (i = 0; i < Info->SectionCount; i++) {
    const CSF_FW_SECTION *A = &Info->Section[i];
    if (!A->Load) {
      continue;
    }
    for (j = i + 1; j < Info->SectionCount; j++) {
      const CSF_FW_SECTION *Bs = &Info->Section[j];
      if (Bs->Load && A->VaStart < Bs->VaEnd && Bs->VaStart < A->VaEnd) {
        return CsfFail(Info, CSF_E_OVERLAP, Bs->EntryOffset, "two loaded sections overlap in MCU VA");
      }
    }
  }
  return CSF_OK;
}

void
CsfNcZero (volatile CSF_U32 *Dst, CSF_U32 Len)
{
  volatile CSF_U8  *P = (volatile CSF_U8 *)Dst;
  CSF_U32          Done = 0;

  // volatile 逐字写：编译器不会把循环换成 memset（memset 可能用 DC ZVA，在 Device 内存上会对齐异常）
  if ((((CSF_U64)P) & 7) != 0 && Len >= 4) {
    *(volatile CSF_U32 *)P = 0;
    Done = 4;
  }
  while (Len - Done >= 8) {
    *(volatile CSF_U64 *)(P + Done) = 0;
    Done += 8;
  }
  if (Len - Done >= 4) {
    *(volatile CSF_U32 *)(P + Done) = 0;
  }
}

void
CsfNcCopy (volatile CSF_U32 *Dst, const CSF_U8 *Src, CSF_U32 Len)
{
  CSF_U32  Words = Len / 4;
  CSF_U32  Tail  = Len % 4;
  CSF_U32  i;

  for (i = 0; i < Words; i++) {
    Dst[i] = CsfRd32(Src + 4 * i);
  }
  if (Tail != 0) {                         // 尾部：对目标 ULONG 读-改-写，不做字节写
    CSF_U32 V = Dst[Words];
    for (i = 0; i < Tail; i++) {
      V &= ~(0xFFu << (8 * i));
      V |= (CSF_U32)Src[4 * Words + i] << (8 * i);
    }
    Dst[Words] = V;
  }
}

CSF_U32
CsfSharedOffset (CSF_U32 SharedVa, CSF_U32 SharedSize, CSF_U32 McuVa, CSF_U32 ObjSize)
{
  CSF_U32 Off;

  // panthor_fw.c iface_fw_to_cpu_addr()；另外要求 4 字节对齐（我们只做对齐的 32 位访问）
  if (McuVa < SharedVa) {
    return CSF_NO_INDEX;
  }
  Off = McuVa - SharedVa;
  if (Off > SharedSize || ObjSize > SharedSize - Off || (Off & 3) != 0) {
    return CSF_NO_INDEX;
  }
  return Off;
}

int
CsfGlbCheck (const volatile CSF_U32 *Shared, CSF_U32 SharedSize, CSF_U32 SharedVa,
             CSF_GLB_SUMMARY *Sum, const char **Error)
{
  static const CSF_GLB_SUMMARY Zero = { 0 };
  CSF_U32  g;
  CSF_U32  s;

#define CSF_RD(Off)  (Shared[(Off) / 4])

  *Sum = Zero;
  Sum->BadGroup  = CSF_NO_INDEX;
  Sum->BadStream = CSF_NO_INDEX;
  *Error = "ok";

  // panthor_fw_init_ifaces()
  if (SharedSize < sizeof(CSF_GLB_CONTROL)) {
    *Error = "shared section smaller than the global control block";
    return CSF_E_SHARED;
  }
  Sum->Version     = CSF_RD(0x00);
  Sum->Features    = CSF_RD(0x04);
  Sum->InputVa     = CSF_RD(0x08);
  Sum->OutputVa    = CSF_RD(0x0C);
  Sum->GroupNum    = CSF_RD(0x10);
  Sum->GroupStride = CSF_RD(0x14);
  Sum->PerfcntSize = CSF_RD(0x18);
  Sum->InstrFeatures = (Sum->Version >= CSF_IFACE_VERSION(1, 1, 0)) ? CSF_RD(0x1C) : 0;  // panthor_get_instr_features

  Sum->InputOffset  = CsfSharedOffset(SharedVa, SharedSize, Sum->InputVa, sizeof(CSF_GLB_INPUT));
  Sum->OutputOffset = CsfSharedOffset(SharedVa, SharedSize, Sum->OutputVa, sizeof(CSF_GLB_OUTPUT));
  if (Sum->InputOffset == CSF_NO_INDEX || Sum->OutputOffset == CSF_NO_INDEX) {
    *Error = "invalid global control interface input/output VA";
    return CSF_E_SHARED;
  }
  if (Sum->GroupNum > CSF_MAX_CSGS || Sum->GroupNum < CSF_MIN_CSGS) {
    *Error = "invalid number of control groups";
    return CSF_E_SHARED;
  }

  for (g = 0; g < Sum->GroupNum; g++) {
    // panthor_init_csg_iface()
    CSF_U64 CsgOff = CSF_GROUP_CONTROL_OFFSET + (CSF_U64)g * Sum->GroupStride;
    CSF_U32 Features, InputVa, OutputVa, Suspend, ProtmSuspend, StreamNum, StreamStride;

    Sum->BadGroup = g;
    if (CsgOff > SharedSize || sizeof(CSF_CSG_CONTROL) > SharedSize - CsgOff || (CsgOff & 3) != 0) {
      *Error = "CSG control block outside the shared section";
      return CSF_E_SHARED;
    }
    Features     = CSF_RD((CSF_U32)CsgOff + 0x00);
    InputVa      = CSF_RD((CSF_U32)CsgOff + 0x04);
    OutputVa     = CSF_RD((CSF_U32)CsgOff + 0x08);
    Suspend      = CSF_RD((CSF_U32)CsgOff + 0x0C);
    ProtmSuspend = CSF_RD((CSF_U32)CsgOff + 0x10);
    StreamNum    = CSF_RD((CSF_U32)CsgOff + 0x14);
    StreamStride = CSF_RD((CSF_U32)CsgOff + 0x18);
    if (StreamNum < CSF_MIN_CS_PER_CSG || StreamNum > CSF_MAX_CS_PER_CSG) {
      *Error = "invalid stream_num in a CSG control block";
      return CSF_E_SHARED;
    }
    if (CsfSharedOffset(SharedVa, SharedSize, InputVa, sizeof(CSF_CSG_INPUT)) == CSF_NO_INDEX ||
        CsfSharedOffset(SharedVa, SharedSize, OutputVa, sizeof(CSF_CSG_OUTPUT)) == CSF_NO_INDEX) {
      *Error = "invalid group control interface input/output VA";
      return CSF_E_SHARED;
    }
    if (g == 0) {
      Sum->CsgFeatures      = Features;
      Sum->SuspendSize      = Suspend;
      Sum->ProtmSuspendSize = ProtmSuspend;
      Sum->StreamNum        = StreamNum;
      Sum->StreamStride     = StreamStride;
    } else if (Features != Sum->CsgFeatures || Suspend != Sum->SuspendSize ||
               ProtmSuspend != Sum->ProtmSuspendSize || StreamNum != Sum->StreamNum) {
      *Error = "expecting identical CSG slots";          // compare_csg()
      return CSF_E_SHARED;
    }

    for (s = 0; s < StreamNum; s++) {
      // panthor_init_cs_iface()
      CSF_U64 CsOff = CsgOff + CSF_STREAM_CONTROL_OFFSET + (CSF_U64)s * StreamStride;
      CSF_U32 CsFeatures, CsIn, CsOut;

      Sum->BadStream = s;
      if (CsOff > SharedSize || sizeof(CSF_CS_CONTROL) > SharedSize - CsOff || (CsOff & 3) != 0) {
        *Error = "CS control block outside the shared section";
        return CSF_E_SHARED;
      }
      CsFeatures = CSF_RD((CSF_U32)CsOff + 0x00);
      CsIn       = CSF_RD((CSF_U32)CsOff + 0x04);
      CsOut      = CSF_RD((CSF_U32)CsOff + 0x08);
      if (CsfSharedOffset(SharedVa, SharedSize, CsIn, sizeof(CSF_CS_INPUT)) == CSF_NO_INDEX ||
          CsfSharedOffset(SharedVa, SharedSize, CsOut, sizeof(CSF_CS_OUTPUT)) == CSF_NO_INDEX) {
        *Error = "invalid stream control interface input/output VA";
        return CSF_E_SHARED;
      }
      if (g == 0 && s == 0) {
        Sum->CsFeatures = CsFeatures;
      } else if (CsFeatures != Sum->CsFeatures) {
        *Error = "expecting identical CS slots";
        return CSF_E_SHARED;
      }
    }
    Sum->BadStream = CSF_NO_INDEX;
  }
  Sum->BadGroup = CSF_NO_INDEX;
  return CSF_OK;

#undef CSF_RD
}

CSF_U32
CsfToggleReqs (CSF_U32 Req, CSF_U32 Ack, CSF_U32 Mask)
{
  return ((Ack ^ Mask) & Mask) | (Req & ~Mask);
}

CSF_U32
CsfUpdateReqs (CSF_U32 Req, CSF_U32 Val, CSF_U32 Mask)
{
  return (Req & ~Mask) | (Val & Mask);
}

CSF_U32
CsfConvTimeout (CSF_U32 TimeoutUs, CSF_U64 TimerHz)
{
  const CSF_U64 Div = 1000000ull << 10;
  CSF_U64       Mod;

  if (TimerHz == 0) {                      // 无法获得频率：最大值 + GPU 计数器源（panthor 的 drm_WARN_ON 分支）
    return CSF_GLB_TIMER_VAL_MASK | CSF_GLB_TIMER_SOURCE_GPU;
  }
  Mod = ((CSF_U64)TimeoutUs * TimerHz + Div - 1) / Div;   // DIV_ROUND_UP_ULL
  if (Mod > CSF_GLB_TIMER_VAL_MASK) {
    Mod = CSF_GLB_TIMER_VAL_MASK;
  }
  return (CSF_U32)Mod;                     // arch timer 源：bit31 = 0
}

// hosttest.c：主机侧自测——用驱动同一份 csffw.c/mcupt.c 解析 mali_csffw.bin、在模拟物理内存上建 AS0 页表并逐页反查自检。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 用法：hosttest.exe <mali_csffw.bin 路径（原样打印，和 fwparse.py 的 file= 行一致）> <输出目录>
// 产物：<输出目录>\hosttest-fwparse.txt  与 tools\fwparse.py 同格式的逐 entry 输出（run.ps1 逐行比对）
//       <输出目录>\hosttest-pt.txt       四级页表每个非零描述符（级、表 PA、索引、值、覆盖的 VA）
//       标准输出                          段表、各项自检结果；最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"
// 退出码：0 = 全部通过；否则 = 失败项数。
// 编译（MSVC x64，见 run.ps1）：cl /nologo /W4 /WX /utf-8 /I ..\driver hosttest.c ..\driver\csffw.c ..\driver\mcupt.c
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rk3588gpu_ioctl.h"   // 顺便在用户态把契约头文件和它的 C_ASSERT 编一遍
#include "csffw.h"
#include "mcupt.h"

// ---- shared 段 global control / input / output 偏移，用 C_ASSERT 固定 ---------------------------
C_ASSERT(FIELD_OFFSET(CSF_GLB_CONTROL, Version) == 0x00);
C_ASSERT(FIELD_OFFSET(CSF_GLB_CONTROL, Features) == 0x04);
C_ASSERT(FIELD_OFFSET(CSF_GLB_CONTROL, InputVa) == 0x08);
C_ASSERT(FIELD_OFFSET(CSF_GLB_CONTROL, OutputVa) == 0x0C);
C_ASSERT(FIELD_OFFSET(CSF_GLB_CONTROL, GroupNum) == 0x10);
C_ASSERT(FIELD_OFFSET(CSF_GLB_CONTROL, GroupStride) == 0x14);
C_ASSERT(FIELD_OFFSET(CSF_GLB_CONTROL, PerfcntSize) == 0x18);
C_ASSERT(FIELD_OFFSET(CSF_GLB_CONTROL, InstrFeatures) == 0x1C);
C_ASSERT(sizeof(CSF_GLB_CONTROL) == 0x20);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, Req) == 0x00);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, AckIrqMask) == 0x04);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, DoorbellReq) == 0x08);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, ProgressTimer) == 0x10);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PoweroffTimer) == 0x14);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, CoreEnMask) == 0x18);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PerfcntAs) == 0x24);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PerfcntBase) == 0x28);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PerfcntExtract) == 0x30);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PerfcntConfig) == 0x40);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PerfcntCsgSelect) == 0x44);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PerfcntFwEnable) == 0x48);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PerfcntCsgEnable) == 0x4C);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PerfcntCsfEnable) == 0x50);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PerfcntShaderEnable) == 0x54);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PerfcntTilerEnable) == 0x58);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, PerfcntMmuL2Enable) == 0x5C);
C_ASSERT(FIELD_OFFSET(CSF_GLB_INPUT, IdleTimer) == 0x80);
C_ASSERT(sizeof(CSF_GLB_INPUT) == 0x88);
C_ASSERT(FIELD_OFFSET(CSF_GLB_OUTPUT, Ack) == 0x00);
C_ASSERT(FIELD_OFFSET(CSF_GLB_OUTPUT, DoorbellAck) == 0x08);
C_ASSERT(FIELD_OFFSET(CSF_GLB_OUTPUT, HaltStatus) == 0x10);
C_ASSERT(FIELD_OFFSET(CSF_GLB_OUTPUT, PerfcntStatus) == 0x14);
C_ASSERT(FIELD_OFFSET(CSF_GLB_OUTPUT, PerfcntInsert) == 0x18);
C_ASSERT(sizeof(CSF_GLB_OUTPUT) == 0x1C);
C_ASSERT(sizeof(CSF_CSG_CONTROL) == 0x1C);
C_ASSERT(sizeof(CSF_CS_CONTROL) == 0x0C);

// ---- 契约头文件里的 IOCTL 值在用户态也对得上 ------------------------------------------------
C_ASSERT(IOCTL_RK3588GPU_GET_STATE  == 0x85882000);
C_ASSERT(IOCTL_RK3588GPU_POWER_ON   == 0x85882010);
C_ASSERT(IOCTL_RK3588GPU_FW_LOAD    == 0x85882024);
C_ASSERT(IOCTL_RK3588GPU_PING       == 0x85882034);
C_ASSERT(IOCTL_RK3588GPU_WRITE_PHYS == 0x85882048);
C_ASSERT(RK3588GPU_FW_MAX_SECTIONS == CSF_FW_MAX_SECTIONS);

static int gFail;

static void
Check (int Ok, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, Ap);
  printf("\n");
  va_end(Ap);
  if (!Ok) {
    gFail++;
  }
}

// ---------------------------------------------------------------------------------------------------------------
// 1. 和 tools\fwparse.py 同格式的输出（逐字照它的 print 语句）

typedef struct {
  FILE          *F;
  const CSF_U8  *Image;
  CSF_U32        Size;
} FWPARSE_CTX;

static const char *
TypeName (CSF_U32 Type, char *Buf, size_t Len)
{
  switch (Type) {
  case 0: return "IFACE";
  case 1: return "CONFIG";
  case 2: return "FUTF_TEST";
  case 3: return "TRACE_BUFFER";
  case 4: return "TIMELINE_METADATA";
  case 6: return "BUILD_INFO_METADATA";
  default:
    snprintf(Buf, Len, "UNKNOWN(%u)", Type);
    return Buf;
  }
}

static void
FwparseEntry (void *Ctx, const CSF_FW_ENTRY *E)
{
  static const char *CacheName[4] = { "NONE", "CACHED", "UNCACHED_COHERENT", "CACHED_COHERENT" };
  FWPARSE_CTX *C = (FWPARSE_CTX *)Ctx;
  char         TypeBuf[32];
  int          Known = (E->Type <= 4 || E->Type == 6);

  fprintf(C->F, "@0x%05x ehdr=0x%08x type=%s size=%u%s%s",
          E->Offset, E->Ehdr, TypeName(E->Type, TypeBuf, sizeof(TypeBuf)), E->Size,
          (E->Ehdr & CSF_ENTRY_OPTIONAL) ? " OPTIONAL" : "", (E->Ehdr & CSF_ENTRY_UPDATE) ? " UPDATE" : "");

  if (E->Type == CSF_ENTRY_TYPE_IFACE && E->Section != NULL) {
    const CSF_FW_SECTION *S = E->Section;
    CSF_U32 Cm = (S->Flags >> 3) & 3;
    char    Extra[32] = "";
    CSF_U32 i;

    fprintf(C->F, "\n");
    if (S->Flags & CSF_IFACE_PROT) {
      strcat_s(Extra, sizeof(Extra), "PROT");
    }
    if (S->Flags & CSF_IFACE_SHARED) {
      strcat_s(Extra, sizeof(Extra), Extra[0] ? " SHARED" : "SHARED");
    }
    if (S->Flags & CSF_IFACE_ZERO) {
      strcat_s(Extra, sizeof(Extra), Extra[0] ? " ZERO" : "ZERO");
    }
    fprintf(C->F, "    flags=0x%08x %c%c%c cache=%s %s name='", S->Flags,
            (S->Flags & CSF_IFACE_RD) ? 'R' : '-', (S->Flags & CSF_IFACE_WR) ? 'W' : '-',
            (S->Flags & CSF_IFACE_EX) ? 'X' : '-', CacheName[Cm], Extra);
    for (i = 0; i < S->NameLen && C->Image[S->NameOffset + i] != 0; i++) {
      CSF_U8 Ch = C->Image[S->NameOffset + i];
      fputc((Ch >= 0x20 && Ch < 0x7F) ? Ch : '?', C->F);
    }
    fprintf(C->F, "'\n");
    fprintf(C->F, "    va=[0x%08x,0x%08x) size=0x%x  data=[0x%x,0x%x) len=0x%x  gpu_map=%s%s%s%s\n",
            S->VaStart, S->VaEnd, S->VaEnd - S->VaStart, S->DataStart, S->DataEnd, S->DataEnd - S->DataStart,
            (S->Flags & CSF_IFACE_WR) ? "RW" : "RO", (S->Flags & CSF_IFACE_EX) ? "" : ",NOEXEC",
            (Cm == 1) ? ",CACHED(MAIR idx1)" : ",UNCACHED(MAIR idx0)",
            (S->Flags & CSF_IFACE_PROT) ? " -> SKIP(PROT)" : ((S->VaEnd == S->VaStart) ? " -> SKIP(size 0)" : ""));
  } else if (E->Type == CSF_ENTRY_TYPE_BUILD_INFO) {
    CSF_U32 i;
    CSF_U64 End = (CSF_U64)E->MetaStart + E->MetaSize;

    if (End > C->Size) {
      End = C->Size;
    }
    fprintf(C->F, "\n    meta=[0x%x+0x%x] '", E->MetaStart, E->MetaSize);
    for (i = E->MetaStart; i < End && C->Image[i] != 0; i++) {
      CSF_U8 Ch = C->Image[i];
      fputc((Ch >= 0x20 && Ch < 0x7F) ? Ch : '?', C->F);
    }
    fprintf(C->F, "'\n");
  } else {
    fprintf(C->F, "%s\n", (Known || (E->Ehdr & CSF_ENTRY_OPTIONAL)) ? "" : "  ERROR: unsupported non-optional");
  }
}

// ---------------------------------------------------------------------------------------------------------------
// 2. 模拟物理地址分配器（对应驱动 mem.c 的连续池 + 顺序分页）

typedef struct {
  CSF_U8   *Cpu;        // 4 KiB 对齐的主机内存
  CSF_U64   Pa;         // 假定的物理基址
  CSF_U32   Size;
  CSF_U32   Used;
  CSF_U32   TableAllocs;
} SIM_POOL;

static int
SimAllocPages (SIM_POOL *P, CSF_U32 Pages, CSF_U8 **Cpu, CSF_U64 *Pa)
{
  CSF_U32 Bytes = Pages * 0x1000u;

  if (Bytes > P->Size - P->Used) {
    return -1;
  }
  *Cpu = P->Cpu + P->Used;
  *Pa  = P->Pa + P->Used;
  CsfNcZero((volatile CSF_U32 *)*Cpu, Bytes);   // 驱动同一个清零函数
  P->Used += Bytes;
  return 0;
}

static int
SimAllocTable (void *Ctx, CSF_U64 *Pa, volatile CSF_U64 **Cpu)
{
  SIM_POOL *P = (SIM_POOL *)Ctx;
  CSF_U8   *C;

  if (SimAllocPages(P, 1, &C, Pa) != 0) {
    return -1;
  }
  *Cpu = (volatile CSF_U64 *)C;
  P->TableAllocs++;
  return 0;
}

static volatile CSF_U64 *
SimTableCpu (void *Ctx, CSF_U64 Pa)
{
  SIM_POOL *P = (SIM_POOL *)Ctx;

  if (Pa < P->Pa || Pa - P->Pa >= P->Used || (Pa & 0xFFF) != 0) {
    return NULL;
  }
  return (volatile CSF_U64 *)(P->Cpu + (Pa - P->Pa));
}

// ---------------------------------------------------------------------------------------------------------------
// 3. 页表描述符打印

typedef struct {
  FILE     *F;
  CSF_U32   Count[MCUPT_LEVELS];
} PT_DUMP_CTX;

static void
PtDump (void *Ctx, CSF_U32 Level, CSF_U64 TablePa, CSF_U32 Index, CSF_U64 Desc, CSF_U64 VaBase)
{
  PT_DUMP_CTX *C = (PT_DUMP_CTX *)Ctx;
  static const char *Indent[MCUPT_LEVELS] = { "", "  ", "    ", "      " };

  C->Count[Level]++;
  if (C->F != NULL) {
    fprintf(C->F, "%sL%u table_pa=0x%010llx [%3u] = 0x%016llx  va=0x%08llx%s\n", Indent[Level], Level,
            TablePa, Index, Desc, VaBase, (Level < 3) ? "  (table)" : "");
  }
}

// 页表的四个模板：按段属性查表（与 McuPtAttr 的计算互相独立）
static int
ExpectedTemplate (const CSF_FW_SECTION *S, CSF_U64 *T)
{
  if (S->Cached && S->ReadOnly && S->NoExec) {
    *T = 0x0060000000000FC7ull;
  } else if (S->Cached && S->ReadOnly && !S->NoExec) {
    *T = 0x0000000000000FC7ull;
  } else if (S->Cached && !S->ReadOnly && S->NoExec) {
    *T = 0x0060000000000F47ull;
  } else if (!S->Cached && !S->ReadOnly && S->NoExec) {
    *T = 0x0060000000000E43ull;
  } else {
    return 0;
  }
  return 1;
}

// 按位定义逐位解码一个 L3 页描述符，与段属性比较
static int
DecodeOk (CSF_U64 D, const CSF_FW_SECTION *S, char *Why, size_t Len)
{
  const CSF_U64 Known = 0x3ull | (7ull << 2) | (1ull << 5) | (1ull << 6) | (1ull << 7) | (3ull << 8) |
                        (1ull << 10) | (1ull << 11) | MCUPT_PA_MASK | (3ull << 53);

  if ((D & 3) != 3)                                 { snprintf(Why, Len, "type bits != 0b11"); return 0; }
  if (((D >> 2) & 7) != (S->Cached ? 1u : 0u))      { snprintf(Why, Len, "AttrIndx"); return 0; }
  if ((D >> 5) & 1)                                 { snprintf(Why, Len, "NS set"); return 0; }
  if (((D >> 6) & 1) != 1)                          { snprintf(Why, Len, "AP[1] (unpriv) clear"); return 0; }
  if (((D >> 7) & 1) != (S->ReadOnly ? 1u : 0u))    { snprintf(Why, Len, "AP[2] (read-only)"); return 0; }
  if (((D >> 8) & 3) != (S->Cached ? 3u : 2u))      { snprintf(Why, Len, "SH"); return 0; }
  if (((D >> 10) & 1) != 1)                         { snprintf(Why, Len, "AF clear"); return 0; }
  if (((D >> 11) & 1) != 1)                         { snprintf(Why, Len, "nG clear"); return 0; }
  if (((D >> 53) & 3) != (S->NoExec ? 3u : 0u))     { snprintf(Why, Len, "XN"); return 0; }
  if ((D & ~Known) != 0)                            { snprintf(Why, Len, "stray bits 0x%llx", D & ~Known); return 0; }
  return 1;
}

typedef struct {
  CSF_U64   Pa[CSF_FW_MAX_SECTIONS];
  CSF_U8   *Cpu[CSF_FW_MAX_SECTIONS];
} LOADED;

// 照驱动 FW_LOAD 的顺序：根表 → 逐段分页、清零、拷数据、映射。Verbose 时打印并写 hosttest-pt.txt。
static void
BuildAndCheck (const CSF_U8 *Image, const CSF_FW_INFO *Info, CSF_U64 BasePa, const char *PtPath, int Verbose)
{
  SIM_POOL     Pool;
  MCUPT_OPS    Ops;
  MCUPT        Pt;
  LOADED       L;
  PT_DUMP_CTX  Dump;
  CSF_U32      i;
  CSF_U32      BadPages = 0;
  CSF_U32      BadData = 0;
  CSF_U32      CheckedPages = 0;
  int          Rc;

  printf("\n== page tables on a simulated pool at PA 0x%010llx\n", BasePa);
  memset(&L, 0, sizeof(L));
  memset(&Dump, 0, sizeof(Dump));
  Pool.Size = 4u * 1024 * 1024;                     // 池 4 MiB
  Pool.Cpu  = (CSF_U8 *)_aligned_malloc(Pool.Size, 0x1000);
  Pool.Pa   = BasePa;
  Pool.Used = 0;
  Pool.TableAllocs = 0;
  if (Pool.Cpu == NULL) {
    Check(0, "allocate the simulated pool");
    return;
  }
  memset(Pool.Cpu, 0xA5, Pool.Size);                // 模拟脏内存：清零必须真的发生

  Ops.Ctx        = &Pool;
  Ops.AllocTable = SimAllocTable;
  Ops.TableCpu   = SimTableCpu;
  Rc = McuPtInit(&Pt, &Ops);
  Check(Rc == MCUPT_OK, "McuPtInit: root (L0) at PA 0x%010llx", Pt.RootPa);

  for (i = 0; i < Info->SectionCount; i++) {
    const CSF_FW_SECTION *S = &Info->Section[i];
    CSF_U32 Size = S->VaEnd - S->VaStart;
    CSF_U64 Attr;

    if (!S->Load) {
      continue;
    }
    if (SimAllocPages(&Pool, Size / 0x1000, &L.Cpu[i], &L.Pa[i]) != 0) {
      Check(0, "allocate section %u", i);
      continue;
    }
    CsfNcZero((volatile CSF_U32 *)L.Cpu[i], Size);
    CsfNcCopy((volatile CSF_U32 *)L.Cpu[i], Image + S->DataStart, S->DataEnd - S->DataStart);
    Attr = McuPtAttr(S->ReadOnly, S->NoExec, S->Cached);
    Rc = McuPtMap(&Pt, S->VaStart, L.Pa[i], Size, Attr);
    if (Verbose) {
      printf("  map sec%u va=0x%08x..0x%08x pa=0x%010llx size=0x%05x attr=0x%016llx rc=%d\n",
             i, S->VaStart, S->VaEnd, L.Pa[i], Size, Attr, Rc);
    }
    if (Rc != MCUPT_OK) {
      Check(0, "McuPtMap section %u rc=%d", i, Rc);
    }
  }

  // 每个段的每一页：查表反推 PA 和属性
  for (i = 0; i < Info->SectionCount; i++) {
    const CSF_FW_SECTION *S = &Info->Section[i];
    CSF_U64 Tmpl;
    CSF_U32 Off;
    CSF_U32 DataLen = S->DataEnd - S->DataStart;
    CSF_U32 SecBad = 0;

    if (!S->Load || L.Cpu[i] == NULL) {
      continue;
    }
    if (!ExpectedTemplate(S, &Tmpl)) {
      Check(0, "sec%u: attributes not in the 01 4.4 table", i);
      continue;
    }
    for (Off = 0; Off < S->VaEnd - S->VaStart; Off += 0x1000) {
      CSF_U64 Desc[MCUPT_LEVELS];
      CSF_U32 Levels;
      CSF_U64 Pa;
      char    Why[64];
      CSF_U32 Lv;
      int     Ok = 1;

      CheckedPages++;
      Rc = McuPtWalk(&Pt, (CSF_U64)S->VaStart + Off + 0x123, Desc, &Levels, &Pa);
      if (Rc != MCUPT_OK || Levels != 4 || Pa != L.Pa[i] + Off + 0x123) {
        Ok = 0;
        snprintf(Why, sizeof(Why), "walk rc=%d levels=%u pa=0x%llx", Rc, Levels, Pa);
      }
      for (Lv = 0; Ok && Lv < 3; Lv++) {
        if ((Desc[Lv] & ~MCUPT_PA_MASK) != MCUPT_DESC_TABLE) {
          Ok = 0;
          snprintf(Why, sizeof(Why), "L%u table descriptor 0x%llx", Lv, Desc[Lv]);
        }
      }
      if (Ok && (Desc[3] & ~MCUPT_PA_MASK) != Tmpl) {
        Ok = 0;
        snprintf(Why, sizeof(Why), "template 0x%llx != 0x%llx", Desc[3] & ~MCUPT_PA_MASK, Tmpl);
      }
      if (Ok && (Desc[3] & MCUPT_PA_MASK) != L.Pa[i] + Off) {
        Ok = 0;
        snprintf(Why, sizeof(Why), "PA field");
      }
      if (Ok && !DecodeOk(Desc[3], S, Why, sizeof(Why))) {
        Ok = 0;
      }
      if (!Ok) {
        if (SecBad < 3) {
          printf("  FAIL  sec%u va=0x%08x: %s\n", i, S->VaStart + Off, Why);
        }
        SecBad++;
      }
    }
    BadPages += SecBad;

    // 段内容：[0, DataLen) = 镜像数据，其余 = 0（先清零再拷初始数据）
    for (Off = 0; Off < S->VaEnd - S->VaStart; Off++) {
      CSF_U8 Want = (Off < DataLen) ? Image[S->DataStart + Off] : 0;
      if (L.Cpu[i][Off] != Want) {
        BadData++;
        break;
      }
    }
    if (Verbose) {
      printf("  sec%u va=0x%08x..0x%08x pages=%u template=0x%016llx %s\n", i, S->VaStart, S->VaEnd,
             (S->VaEnd - S->VaStart) / 0x1000, Tmpl, SecBad ? "BAD" : "all pages walk back to PA+template");
    }
  }
  Check(BadPages == 0, "every page of every loaded section walks back to its PA and the 01 4.4 template (%u pages, %u bad)",
        CheckedPages, BadPages);
  Check(BadData == 0, "section contents = image data then zeros (aligned CsfNcZero/CsfNcCopy), %u bad sections", BadData);
  Check(Pt.PagesMapped * 0x1000u == Info->LoadBytes, "L3 page descriptors %u x 4 KiB = LoadBytes 0x%x",
        Pt.PagesMapped, Info->LoadBytes);
  Check(Pt.TablePages == 9 && Pool.TableAllocs == 9, "table pages = 9 (L0 1 + L1 1 + L2 1 + L3 6, 01 4.2): %u",
        Pt.TablePages);
  Check(Pool.Used == Info->LoadBytes + Pt.TablePages * 0x1000u, "pool used 0x%x = sections + tables", Pool.Used);

  // 没映射的地址必须查不到：PROT 段、段与段之间、共享段之后
  {
    static const CSF_U64 Holes[] = { 0x03000000, 0x0303F000, 0x00010000, 0x00420000, 0x00820000,
                                     0x01040000, 0x02040000, 0x04010000, 0x08000000, 0xFFFFF000 };
    CSF_U32 h;
    CSF_U32 Mapped = 0;
    for (h = 0; h < ARRAYSIZE(Holes); h++) {
      CSF_U64 Desc[MCUPT_LEVELS];
      CSF_U32 Levels;
      CSF_U64 Pa;
      if (McuPtWalk(&Pt, Holes[h], Desc, &Levels, &Pa) == MCUPT_OK) {
        Mapped++;
        printf("  FAIL  hole va=0x%llx is mapped to 0x%llx\n", Holes[h], Pa);
      }
    }
    Check(Mapped == 0, "unmapped VAs (PROT section 0x03000000, gaps, after 0x04010000) do not translate");
  }

  // 重复映射必须被拒绝
  if (Info->SharedIndex != CSF_NO_INDEX) {
    const CSF_FW_SECTION *S = &Info->Section[Info->SharedIndex];
    Rc = McuPtMap(&Pt, S->VaStart, L.Pa[Info->SharedIndex], 0x1000, McuPtAttr(0, 1, 0));
    Check(Rc == MCUPT_E_BUSY, "mapping an already mapped page fails with MCUPT_E_BUSY (rc=%d)", Rc);
  }

  // 打印所有非零描述符
  if (Verbose) {
    FILE *F = NULL;
    if (fopen_s(&F, PtPath, "wb") != 0 || F == NULL) {
      Check(0, "open %s", PtPath);
    } else {
      fprintf(F, "# AS0 page tables, simulated pool PA 0x%010llx, root (AS_TRANSTAB) 0x%010llx\n", BasePa, Pt.RootPa);
      fprintf(F, "# every non-zero descriptor: level, table PA, index, value, first VA it covers\n");
      Dump.F = F;
      McuPtVisit(&Pt, PtDump, &Dump);
      fprintf(F, "# counts: L0 %u, L1 %u, L2 %u, L3 %u\n", Dump.Count[0], Dump.Count[1], Dump.Count[2], Dump.Count[3]);
      fclose(F);
      printf("  descriptors written to %s: L0 %u, L1 %u, L2 %u, L3 %u\n", PtPath,
             Dump.Count[0], Dump.Count[1], Dump.Count[2], Dump.Count[3]);
      Check(Dump.Count[0] == 1 && Dump.Count[1] == 1 && Dump.Count[2] == 6 && Dump.Count[3] == Pt.PagesMapped,
            "descriptor counts L0 1, L1 1, L2 6, L3 %u", Pt.PagesMapped);
    }
  } else {
    McuPtVisit(&Pt, PtDump, &Dump);
    Check(Dump.Count[3] == Pt.PagesMapped, "descriptor walk count L3 %u", Dump.Count[3]);
  }

  // 共享段控制区：镜像里的初始数据，用驱动同一个校验函数
  if (Verbose && Info->SharedIndex != CSF_NO_INDEX) {
    const CSF_FW_SECTION *S = &Info->Section[Info->SharedIndex];
    CSF_GLB_SUMMARY Sum;
    const char *Err;
    const volatile CSF_U32 *Sh = (const volatile CSF_U32 *)L.Cpu[Info->SharedIndex];

    printf("\n== shared section (MCU VA 0x%08x) as loaded from the image\n", S->VaStart);
    Rc = CsfGlbCheck(Sh, S->VaEnd - S->VaStart, S->VaStart, &Sum, &Err);
    printf("  version=0x%08x features=0x%x input_va=0x%08x output_va=0x%08x group_num=%u group_stride=0x%x\n",
           Sum.Version, Sum.Features, Sum.InputVa, Sum.OutputVa, Sum.GroupNum, Sum.GroupStride);
    printf("  instr_features(raw +0x1C)=0x%x stream_num=%u stream_stride=0x%x csg_features=0x%x cs_features=0x%x\n",
           Sh[0x1C / 4], Sum.StreamNum, Sum.StreamStride, Sum.CsgFeatures, Sum.CsFeatures);
    Check(Rc == CSF_OK, "CsfGlbCheck on the image's shared data: %s", Err);
    Check(Sum.Version == 0, "version in the image is 0 (only the running firmware writes 0x01050000)");
    Check(Sum.InputVa == 0x04002000 && Sum.OutputVa == 0x04006000, "input_va 0x04002000, output_va 0x04006000");
    Check(Sum.GroupNum == 8 && Sum.GroupStride == 0xA0, "group_num 8, group_stride 0xA0");
    Check(Sh[0x1C / 4] == 0x71, "instr_features word = 0x71");
    Check(Sum.StreamNum == 8 && Sum.StreamStride == 0xC, "CSG stream_num 8, stream_stride 0xC");
    Check(Sh[(0x2000 + 0x00) / 4] == 0, "global input req (0x04002000) is 0 after load (ZERO section)");
  }

  _aligned_free(Pool.Cpu);
}

static int
ReadFileAll (const char *Path, CSF_U8 **Data, CSF_U32 *Size)
{
  FILE  *F = NULL;
  long   Len;

  if (fopen_s(&F, Path, "rb") != 0 || F == NULL) {
    return -1;
  }
  fseek(F, 0, SEEK_END);
  Len = ftell(F);
  fseek(F, 0, SEEK_SET);
  if (Len <= 0 || Len > 16 * 1024 * 1024) {
    fclose(F);
    return -1;
  }
  *Data = (CSF_U8 *)malloc((size_t)Len);
  if (*Data == NULL || fread(*Data, 1, (size_t)Len, F) != (size_t)Len) {
    fclose(F);
    return -1;
  }
  fclose(F);
  *Size = (CSF_U32)Len;
  return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// 4. 边界用例（仅测试，不改驱动行为）：解析器每个拒绝/跳过分支、控制区校验、页表入口检查与索引位。
//    依据：panthor_fw.c panthor_fw_load() / panthor_fw_load_entry() / panthor_fw_load_section_entry() /
//    panthor_fw_read_build_info() / iface_fw_to_cpu_addr() / panthor_fw_init_ifaces() / panthor_init_csg_iface() /
//    panthor_init_cs_iface() / compare_csg()；页表为四级，VA 48 位、PA 40 位、页大小 4 KiB。

static void
Wr32 (CSF_U8 *P, CSF_U32 V)
{
  P[0] = (CSF_U8)V;
  P[1] = (CSF_U8)(V >> 8);
  P[2] = (CSF_U8)(V >> 16);
  P[3] = (CSF_U8)(V >> 24);
}

// 先存返回值、再打印 Error
static void
ExpectParse (const CSF_U8 *Img, CSF_U32 Size, int Want, const char *What)
{
  static CSF_FW_INFO Bi;
  int                Rc = CsfFwParse(Img, Size, &Bi, NULL, NULL);

  Check(Rc == Want, "%s: rc=%d (%s at 0x%x)", What, Rc, Bi.Error, Bi.ErrorOffset);
}

// 本板镜像（EntriesEnd 0x318、长 0x45000）里的字节偏移：entry0 的 ehdr 在 0x14（段头 0x18 起：flags、+4 va.start、
// +8 va.end、+0xC data.start = 0x131C、+0x10 data.end）；entry2 段头 0x58 起（va 0–0x10000）；共享段 entry 0xF4（flags 0xF8）；
// 类型 7 的可选 entry 0x2B8；BUILD_INFO entry 0x2C8（meta_start 0x2CC、meta_size 0x2D0）；最后一个 entry 0x310（类型 8，长 8）。
static void
ParserEdgeCases (const CSF_U8 *Image, CSF_U32 Size)
{
  static const struct { CSF_U32 Flags; CSF_U32 Cached; const char *Name; } Cm[4] = {
    { 0x01, 0, "NONE" }, { 0x09, 1, "CACHED" }, { 0x11, 0, "UNCACHED_COHERENT" }, { 0x19, 0, "CACHED_COHERENT" },
  };
  static CSF_FW_INFO Bi;
  CSF_U8            *Bad = (CSF_U8 *)malloc(Size);
  CSF_U32            i;
  int                Rc;

  printf("\n== CsfFwParse edge cases (panthor_fw.c checks, R2 review)\n");
  if (Bad == NULL) {
    Check(0, "allocate the edge-case buffer");
    return;
  }
#define FRESH()  memcpy(Bad, Image, Size)
  // panthor_fw_load()：文件头
  FRESH();
  ExpectParse(Bad, 19, CSF_E_TRUNCATED, "image shorter than the 20-byte header rejected");
  FRESH(); Bad[5] = 1;
  ExpectParse(Bad, Size, CSF_E_VERSION, "header major 1 rejected (CSF_FW_BINARY_HEADER_MAJOR_MAX = 0)");
  FRESH(); Bad[4] = 0x7F;
  ExpectParse(Bad, Size, CSF_OK, "header minor is not checked");
  FRESH(); Wr32(Bad + 16, Size + 4);
  ExpectParse(Bad, Size, CSF_E_TRUNCATED, "header size > file length rejected");
  // panthor_fw_load_entry()：entry 头
  FRESH(); Bad[0x15] = 0x21;
  ExpectParse(Bad, Size, CSF_E_ALIGN, "entry size 0x21 (not a multiple of 4) rejected");
  FRESH(); Bad[0x15] = 0;
  ExpectParse(Bad, Size, CSF_E_ENTRY, "entry size 0 rejected");
  FRESH(); Bad[0x311] = 0x0C;
  ExpectParse(Bad, Size, CSF_E_ENTRY, "last entry running past the header size rejected (entry too long)");
  FRESH(); Bad[0x2BB] &= 0x7F;
  ExpectParse(Bad, Size, CSF_E_UNKNOWN, "unknown type 7 without OPTIONAL rejected");
  // panthor_fw_load_section_entry()：段头各判据
  FRESH(); Wr32(Bad + 0x28, 0x1318);
  ExpectParse(Bad, Size, CSF_E_SECTION, "data.end < data.start rejected");
  FRESH(); Wr32(Bad + 0x20, 0x003F0000);
  ExpectParse(Bad, Size, CSF_E_SECTION, "va.end < va.start rejected");
  FRESH(); Wr32(Bad + 0x28, Size + 4);
  ExpectParse(Bad, Size, CSF_E_SECTION, "data.end beyond the file rejected");
  FRESH(); Wr32(Bad + 0x1C, 0x00400800);
  ExpectParse(Bad, Size, CSF_E_SECTION, "VA not 4 KiB aligned rejected");
  FRESH(); Wr32(Bad + 0x28, 0x131C + 0x10004);
  ExpectParse(Bad, Size, CSF_E_SECTION, "data longer than the VA range rejected");
  FRESH(); Bad[0xF8] |= 0x20;
  Rc = CsfFwParse(Bad, Size, &Bi, NULL, NULL);
  Check(Rc == CSF_E_SHARED && Bi.ErrorOffset == 0x318,
        "PROT on the 0x04000000 section: skipped before the SHARED check, then 'shared region not found' (%s)", Bi.Error);
  FRESH(); Wr32(Bad + 0x60, 0); Wr32(Bad + 0x68, 0x131C);  // entry2：va [0,0)、data [0x131C,0x131C)
  Rc = CsfFwParse(Bad, Size, &Bi, NULL, NULL);
  Check(Rc == CSF_OK && Bi.Section[2].SkipReason == CSF_SKIP_EMPTY && !Bi.Section[2].Load && Bi.LoadBytes == 0xD0000,
        "empty section (va.end == va.start) skipped, LoadBytes 0x%x (%s)", Bi.LoadBytes, Bi.Error);
  // CACHE_MODE 两位的四个取值：只有 CACHED（1）GPU 侧可缓存，其余一律 MAP_UNCACHED（panthor_fw_load_section_entry()）
  for (i = 0; i < 4; i++) {
    FRESH(); Wr32(Bad + 0x18, Cm[i].Flags);
    Rc = CsfFwParse(Bad, Size, &Bi, NULL, NULL);
    Check(Rc == CSF_OK && Bi.Section[0].Cached == Cm[i].Cached && Bi.Section[0].ReadOnly && Bi.Section[0].NoExec,
          "flags 0x%02x: cache mode %s -> %s, RO, NOEXEC", Cm[i].Flags, Cm[i].Name,
          Cm[i].Cached ? "cached (AttrIndx 1)" : "uncached (AttrIndx 0)");
  }
  // panthor_fw_read_build_info()：内容不合格只忽略；entry 本身不够 8 字节才失败
  FRESH(); Wr32(Bad + 0x2D0, 0xFFFFFFF0);
  Rc = CsfFwParse(Bad, Size, &Bi, NULL, NULL);
  Check(Rc == CSF_OK && Bi.BuildInfoLen == 0, "build info with meta_size beyond the file is ignored, not fatal");
  FRESH(); Wr32(Bad + 0x2D0, 0x20);
  Rc = CsfFwParse(Bad, Size, &Bi, NULL, NULL);
  Check(Rc == CSF_OK && Bi.BuildInfoLen == 0, "build info without a terminating NUL is ignored, not fatal");
  FRESH(); Bad[0x2C9] = 0x08;
  ExpectParse(Bad, Size, CSF_E_ENTRY, "build info entry shorter than its 8-byte header rejected");
#undef FRESH
  free(Bad);
}

// 控制区校验：在"刚装载完"的共享段副本（镜像数据 + 清零）上改字段。本板：group_stride 0xA0、stream_stride 0xC。
static void
GlbCheckEdgeCases (const CSF_U8 *Image, const CSF_FW_INFO *Info)
{
  const CSF_FW_SECTION *S;
  CSF_U32              *Base;
  CSF_U32              *Sh;
  CSF_U32               Len;
  CSF_GLB_SUMMARY       Sum;
  const char           *Err = "";
  int                   Rc;

  if (Info->SharedIndex == CSF_NO_INDEX) {
    return;
  }
  S   = &Info->Section[Info->SharedIndex];
  Len = S->VaEnd - S->VaStart;
  printf("\n== CsfGlbCheck / CsfSharedOffset edge cases (R2 review)\n");
  Base = (CSF_U32 *)malloc(Len);
  Sh   = (CSF_U32 *)malloc(Len);
  if (Base == NULL || Sh == NULL) {
    Check(0, "allocate the shared-section copies");
    free(Base);
    free(Sh);
    return;
  }
  memset(Base, 0, Len);
  memcpy(Base, Image + S->DataStart, S->DataEnd - S->DataStart);
#define FRESH()  memcpy(Sh, Base, Len)
#define GLB()    CsfGlbCheck((const volatile CSF_U32 *)Sh, Len, S->VaStart, &Sum, &Err)
  FRESH(); Sh[0x00 / 4] = CSF_IFACE_VERSION_EXPECTED;
  Rc = GLB();
  Check(Rc == CSF_OK && Sum.InstrFeatures == 0x71, "version 1.5.0: instr_features is read (>= 1.1.0) = 0x%x", Sum.InstrFeatures);
  FRESH(); Sh[0x10 / 4] = 2;
  Rc = GLB();
  Check(Rc == CSF_E_SHARED, "group_num 2 (< MIN_CSGS 3) rejected (%s)", Err);
  FRESH(); Sh[0x10 / 4] = 32;
  Rc = GLB();
  Check(Rc == CSF_E_SHARED, "group_num 32 (> MAX_CSGS 31) rejected (%s)", Err);
  FRESH(); Sh[0x08 / 4] = S->VaEnd - 0x80;
  Rc = GLB();
  Check(Rc == CSF_E_SHARED, "global input_va whose 0x88-byte block crosses the section end rejected (%s)", Err);
  FRESH(); Sh[0x0C / 4] = S->VaStart - 0x1000;
  Rc = GLB();
  Check(Rc == CSF_E_SHARED, "global output_va below the shared section rejected (%s)", Err);
  FRESH(); Sh[(0x1000 + 0x14) / 4] = 7;
  Rc = GLB();
  Check(Rc == CSF_E_SHARED && Sum.BadGroup == 0, "CSG0 stream_num 7 (< MIN_CS_PER_CSG 8) rejected (%s)", Err);
  FRESH(); Sh[(0x1000 + 0xA0 + 0x0C) / 4] = 0x1000;
  Rc = GLB();
  Check(Rc == CSF_E_SHARED && Sum.BadGroup == 1, "CSG1 suspend_size different from CSG0 rejected (%s)", Err);
  FRESH(); Sh[(0x1000 + 0x40 + 0x0C) / 4] = 1;
  Rc = GLB();
  Check(Rc == CSF_E_SHARED && Sum.BadGroup == 0 && Sum.BadStream == 1, "CSG0/CS1 features different from CS0 rejected (%s)", Err);
#undef GLB
#undef FRESH
  // CsfSharedOffset = iface_fw_to_cpu_addr() 的范围检查 + 我们加的 4 字节对齐
  Check(CsfSharedOffset(S->VaStart, Len, S->VaEnd - 4, 4) == Len - 4 &&
        CsfSharedOffset(S->VaStart, Len, S->VaEnd - 4, 8) == CSF_NO_INDEX &&
        CsfSharedOffset(S->VaStart, Len, S->VaStart - 4, 4) == CSF_NO_INDEX &&
        CsfSharedOffset(S->VaStart, Len, S->VaStart + 2, 4) == CSF_NO_INDEX,
        "CsfSharedOffset: last word accepted; past the end, below the start and unaligned rejected");
  free(Base);
  free(Sh);
}

// 页表：McuPtInit/McuPtMap 的入口检查（对齐、VA < 2^48、PA < 2^40、模板），以及四级索引位
static void
PageTableEdgeCases (void)
{
  const CSF_U64      A = MCUPT_ATTR_RW_NX_NC;
  const CSF_U64      V = (1ull << 39) | (2ull << 30) | (3ull << 21) | (4ull << 12);   // L0 1、L1 2、L2 3、L3 4
  SIM_POOL           Pool;
  MCUPT_OPS          Ops;
  MCUPT              Pt;
  CSF_U64            Desc[MCUPT_LEVELS];
  CSF_U32            Levels = 0;
  CSF_U64            Pa = 0;
  volatile CSF_U64  *T1;
  volatile CSF_U64  *T2;
  volatile CSF_U64  *T3;
  int                Rc;
  int                Rc2;

  printf("\n== McuPt edge cases (R2 review)\n");
  Pool.Size = 64 * 1024;
  Pool.Cpu  = (CSF_U8 *)_aligned_malloc(Pool.Size, 0x1000);
  if (Pool.Cpu == NULL) {
    Check(0, "allocate the small simulated pool");
    return;
  }
  Ops.Ctx        = &Pool;
  Ops.AllocTable = SimAllocTable;
  Ops.TableCpu   = SimTableCpu;

  Pool.Pa = MCUPT_OA_LIMIT;                         // 根表落在 2^40：AS_TRANSTAB 超出 PA_BITS 40
  Pool.Used = 0;
  Pool.TableAllocs = 0;
  Rc = McuPtInit(&Pt, &Ops);
  Check(Rc == MCUPT_E_RANGE, "root table at PA 2^40 rejected (rc=%d)", Rc);

  Pool.Pa = 0x00000000E1A00000ull;
  Pool.Used = 0;
  Pool.TableAllocs = 0;
  Rc = McuPtInit(&Pt, &Ops);
  Check(Rc == MCUPT_OK, "McuPtInit on a small pool (rc=%d)", Rc);
  Rc = McuPtMap(&Pt, 0x10000800, 0x80000000, 0x1000, A);
  Check(Rc == MCUPT_E_ALIGN, "VA not 4 KiB aligned rejected (rc=%d)", Rc);
  Rc = McuPtMap(&Pt, 0x10000000, 0x80000800, 0x1000, A);
  Check(Rc == MCUPT_E_ALIGN, "PA not 4 KiB aligned rejected (rc=%d)", Rc);
  Rc = McuPtMap(&Pt, 0x10000000, 0x80000000, 0x800, A);
  Check(Rc == MCUPT_E_ALIGN, "size not a multiple of 4 KiB rejected (rc=%d)", Rc);
  Rc = McuPtMap(&Pt, 0x10000000, MCUPT_OA_LIMIT - 0x1000, 0x2000, A);
  Check(Rc == MCUPT_E_RANGE, "PA range crossing 2^40 rejected (rc=%d)", Rc);
  Rc = McuPtMap(&Pt, MCUPT_IA_LIMIT, 0x80000000, 0x1000, A);
  Check(Rc == MCUPT_E_RANGE, "VA at 2^48 rejected (rc=%d)", Rc);
  Rc = McuPtMap(&Pt, 0x10000000, 0x80000000, 0x1000, A | 0x1000);
  Check(Rc == MCUPT_E_RANGE, "template carrying address bits rejected (rc=%d)", Rc);
  Rc = McuPtMap(&Pt, 0x10000000, 0x80000000, 0x1000, (A & ~3ull) | 1);
  Check(Rc == MCUPT_E_RANGE, "template with block type 0b01 rejected (rc=%d)", Rc);
  Check(Pt.PagesMapped == 0 && Pt.TablePages == 1, "rejected calls mapped nothing and allocated no table");

  Rc  = McuPtMap(&Pt, MCUPT_IA_LIMIT - 0x1000, MCUPT_OA_LIMIT - 0x1000, 0x1000, A);
  Rc2 = McuPtWalk(&Pt, MCUPT_IA_LIMIT - 0x1000 + 0xABC, Desc, &Levels, &Pa);
  Check(Rc == MCUPT_OK && Rc2 == MCUPT_OK && Levels == 4 && Pa == MCUPT_OA_LIMIT - 0x1000 + 0xABC &&
        Desc[3] == (A | (MCUPT_OA_LIMIT - 0x1000)) && (Pt.Root[511] & 3) == 3 && Pt.TablePages == 4,
        "top page: VA 2^48 - 4 KiB (indices 511/511/511/511) -> PA 2^40 - 4 KiB, 3 new tables");

  Rc = McuPtMap(&Pt, V, 0x80000000, 0x1000, A);
  T1 = ((Pt.Root[1] & 3) == 3) ? SimTableCpu(&Pool, Pt.Root[1] & MCUPT_PA_MASK) : NULL;
  T2 = (T1 != NULL && (T1[2] & 3) == 3) ? SimTableCpu(&Pool, T1[2] & MCUPT_PA_MASK) : NULL;
  T3 = (T2 != NULL && (T2[3] & 3) == 3) ? SimTableCpu(&Pool, T2[3] & MCUPT_PA_MASK) : NULL;
  Check(Rc == MCUPT_OK && T3 != NULL && T3[4] == (A | 0x80000000ull) && Pt.Root[0] == 0,
        "index bits: VA 0x%llx -> L0[1] L1[2] L2[3] L3[4] = VA[47:39], [38:30], [29:21], [20:12]", V);
  _aligned_free(Pool.Cpu);
}

// McuPtSetPte / McuPtClearPte 的核对：MCU 内核窗口 [0x04200000, 0x08000000) 的逐页映射与解除。
// 依据：mcupt.h 两个函数的注释（BUSY 不改、
// 低两位 0b11、PA < 2^40、VA < 2^48、缺表/空页 → BADTABLE 且 *Old = 0、不回收表页）。
static void
McuPtSetClearChecks (void)
{
  const CSF_U64      Win = 0x04200000ull;           // MCU 窗口起点（vm.c RKG_MCU_WIN_BASE）
  const CSF_U64      Top = 0x07FFF000ull;           // 窗口最后一页
  const CSF_U64      Seg = 0x04000000ull;           // shared 段（McuPtMap 建的段映射）
  const CSF_U64      A = McuPtAttr(0, 1, 1);        // RW、NX、可缓存（RKG_KBO_NOEXEC 的内核 BO）
  const CSF_U64      Pte = A | 0x80001000ull;
  SIM_POOL           Pool;
  MCUPT_OPS          Ops;
  MCUPT              Pt;
  MCUPT              Empty;
  CSF_U64            Desc[MCUPT_LEVELS];
  CSF_U32            Levels = 0;
  CSF_U32            Tables;
  CSF_U64            Pa = 0;
  CSF_U64            Old = 0;
  int                Rc;

  printf("\n== McuPtSetPte / McuPtClearPte (stage 1, MCU kernel window)\n");
  Pool.Size = 64 * 1024;
  Pool.Cpu  = (CSF_U8 *)_aligned_malloc(Pool.Size, 0x1000);
  if (Pool.Cpu == NULL) {
    Check(0, "allocate the small simulated pool");
    return;
  }
  Pool.Pa = 0x00000000E1A00000ull;
  Pool.Used = 0;
  Pool.TableAllocs = 0;
  Ops.Ctx        = &Pool;
  Ops.AllocTable = SimAllocTable;
  Ops.TableCpu   = SimTableCpu;
  Rc = McuPtInit(&Pt, &Ops);
  if (Rc == MCUPT_OK) {
    Rc = McuPtMap(&Pt, Seg, 0x80000000ull, 0x1000, MCUPT_ATTR_RW_NX_NC);
  }
  Check(Rc == MCUPT_OK && Pt.PagesMapped == 1 && Pt.TablePages == 4, "setup: root + shared section page at 0x%llx (rc=%d)", Seg, Rc);

  Rc = McuPtSetPte(&Pt, Win, Pte);
  Check(Rc == MCUPT_OK && Pt.PagesMapped == 2 && Pt.TablePages == 5,
        "SetPte at the window base: ok, one new L3 table (rc=%d, pages %u, tables %u)", Rc, Pt.PagesMapped, Pt.TablePages);
  Rc = McuPtWalk(&Pt, Win + 0x10, Desc, &Levels, &Pa);
  Check(Rc == MCUPT_OK && Levels == 4 && Pa == 0x80001010ull && Desc[3] == Pte,
        "walk the window base: PA 0x%llx, L3 descriptor = Pte", Pa);

  Rc = McuPtSetPte(&Pt, Win, A | 0x80002000ull);
  McuPtWalk(&Pt, Win, Desc, &Levels, &Pa);
  Check(Rc == MCUPT_E_BUSY && Desc[3] == Pte && Pt.PagesMapped == 2, "SetPte on a mapped page -> BUSY, descriptor unchanged (rc=%d)", Rc);
  Tables = Pt.TablePages;
  Rc = McuPtSetPte(&Pt, Win + 0x800, Pte);
  Check(Rc == MCUPT_E_ALIGN, "SetPte VA not 4 KiB aligned -> ALIGN (rc=%d)", Rc);
  Rc = McuPtSetPte(&Pt, Win + 0x1000, (Pte & ~3ull) | 1);
  Check(Rc == MCUPT_E_RANGE, "SetPte with descriptor type 0b01 (block) -> RANGE (rc=%d)", Rc);
  Rc = McuPtSetPte(&Pt, Win + 0x1000, A | MCUPT_OA_LIMIT);
  Check(Rc == MCUPT_E_RANGE, "SetPte with PA = 2^40 -> RANGE (rc=%d)", Rc);
  Rc = McuPtSetPte(&Pt, MCUPT_IA_LIMIT, Pte);
  Check(Rc == MCUPT_E_RANGE, "SetPte with VA = 2^48 -> RANGE (rc=%d)", Rc);
  Check(Pt.PagesMapped == 2 && Pt.TablePages == Tables, "rejected SetPte calls changed no counter and allocated no table");

  Rc = McuPtClearPte(&Pt, Win, &Old);
  Check(Rc == MCUPT_OK && Old == Pte && Pt.PagesMapped == 1, "ClearPte returns the old descriptor (rc=%d, old 0x%016llx)", Rc, Old);
  Check(McuPtWalk(&Pt, Win, Desc, &Levels, &Pa) == MCUPT_E_BADTABLE && Pa == 0, "walk after ClearPte: not mapped");
  Check(Pt.TablePages == Tables, "ClearPte does not free table pages (D5)");
  Old = 1;
  Rc = McuPtClearPte(&Pt, Win, &Old);
  Check(Rc == MCUPT_E_BADTABLE && Old == 0, "ClearPte twice -> BADTABLE, *Old = 0 (rc=%d)", Rc);
  Old = 1;
  Rc = McuPtClearPte(&Pt, 0x04400000ull, &Old);
  Check(Rc == MCUPT_E_BADTABLE && Old == 0, "ClearPte where the L3 table is missing -> BADTABLE (rc=%d)", Rc);
  Rc = McuPtClearPte(&Pt, 0x40000000ull, NULL);
  Check(Rc == MCUPT_E_BADTABLE, "ClearPte where the L2 table is missing -> BADTABLE (rc=%d)", Rc);
  Rc = McuPtClearPte(&Pt, Win + 0x800, NULL);
  Check(Rc == MCUPT_E_BADTABLE, "ClearPte VA not aligned -> BADTABLE (rc=%d)", Rc);

  Rc = McuPtWalk(&Pt, Seg + 0x20, Desc, &Levels, &Pa);
  Check(Rc == MCUPT_OK && Pa == 0x80000020ull && Desc[3] == (MCUPT_ATTR_RW_NX_NC | 0x80000000ull),
        "the shared section mapping is untouched");

  Rc = McuPtSetPte(&Pt, Top, A | 0x80003000ull);
  Check(Rc == MCUPT_OK && Pt.TablePages == Tables + 1 && Pt.PagesMapped == 2,
        "SetPte at the window top page 0x%llx: one new L3 table, L0-L2 shared (tables %u)", Top, Pt.TablePages);
  Rc = McuPtWalk(&Pt, Top + 0xFF8, Desc, &Levels, &Pa);
  Check(Rc == MCUPT_OK && Pa == 0x80003FF8ull, "walk the window top page: PA 0x%llx", Pa);
  Rc = McuPtClearPte(&Pt, Top, NULL);
  Check(Rc == MCUPT_OK && Pt.PagesMapped == 1, "ClearPte with Old = NULL (rc=%d, pages %u)", Rc, Pt.PagesMapped);

  memset(&Empty, 0, sizeof(Empty));
  Check(McuPtSetPte(&Empty, Win, Pte) == MCUPT_E_BADTABLE && McuPtClearPte(&Empty, Win, NULL) == MCUPT_E_BADTABLE,
        "SetPte / ClearPte without a root table -> BADTABLE");
  _aligned_free(Pool.Cpu);
}

int
main (int argc, char **argv)
{
  CSF_U8       *Image = NULL;
  CSF_U32       Size = 0;
  CSF_FW_INFO   Info;
  FWPARSE_CTX   Fc;
  char          Path[MAX_PATH];
  CSF_U32       i;
  int           Rc;

  if (argc != 3) {
    fprintf(stderr, "usage: hosttest <mali_csffw.bin> <outdir>\n");
    return 100;
  }
  if (ReadFileAll(argv[1], &Image, &Size) != 0) {
    fprintf(stderr, "cannot read %s\n", argv[1]);
    return 101;
  }
  printf("hosttest: %s (%u bytes)\n", argv[1], Size);

  // ---- 固件解析（驱动同一个 CsfFwParse），同时按 fwparse.py 的格式写文件 -----------------------------------
  snprintf(Path, sizeof(Path), "%s\\hosttest-fwparse.txt", argv[2]);
  Fc.F = NULL;
  Fc.Image = Image;
  Fc.Size = Size;
  if (fopen_s(&Fc.F, Path, "wb") != 0 || Fc.F == NULL) {
    fprintf(stderr, "cannot write %s\n", Path);
    return 102;
  }
  fprintf(Fc.F, "file=%s len=0x%x\n", argv[1], Size);
  if (Size >= 20) {
    CSF_U32 Magic = Image[0] | (Image[1] << 8) | (Image[2] << 16) | ((CSF_U32)Image[3] << 24);
    CSF_U32 Vh    = Image[8] | (Image[9] << 8) | (Image[10] << 16) | ((CSF_U32)Image[11] << 24);
    CSF_U32 Hs    = Image[16] | (Image[17] << 8) | (Image[18] << 16) | ((CSF_U32)Image[19] << 24);
    fprintf(Fc.F, "hdr: magic=0x%08x (%s) ver=%u.%u version_hash=0x%08x size=0x%x\n", Magic,
            Magic == CSF_FW_HDR_MAGIC ? "OK" : "BAD", Image[5], Image[4], Vh, Hs);
  }
  Rc = CsfFwParse(Image, Size, &Info, FwparseEntry, &Fc);
  fprintf(Fc.F, "sections to allocate (non-PROT, non-empty): total 0x%x bytes\n", Info.LoadBytes);
  fclose(Fc.F);

  printf("\n== CsfFwParse\n");
  Check(Rc == CSF_OK, "parse rc=%d (%s at 0x%x)", Rc, Info.Error, Info.ErrorOffset);
  printf("  header: magic=0x%08x ver=%u.%u version_hash=0x%08x entries_end=0x%x entries=%u\n",
         Info.Magic, Info.Major, Info.Minor, Info.VersionHash, Info.EntriesEnd, Info.EntryCount);
  printf("  build info: '%.*s'\n", (int)Info.BuildInfoLen, Info.BuildInfoLen ? (const char *)Image + Info.BuildInfoOffset : "");
  printf("\n  sec entry   flags      perm cache              va_start   va_end     size     data_off data_len load   attr template\n");
  for (i = 0; i < Info.SectionCount; i++) {
    const CSF_FW_SECTION *S = &Info.Section[i];
    static const char *CacheName[4] = { "NONE", "CACHED", "UNCACHED_COHERENT", "CACHED_COHERENT" };
    printf("  %3u 0x%05x 0x%08x %c%c%c  %-18s 0x%08x 0x%08x 0x%06x 0x%06x 0x%06x %-6s 0x%016llx\n",
           i, S->EntryOffset, S->Flags,
           (S->Flags & CSF_IFACE_RD) ? 'R' : '-', (S->Flags & CSF_IFACE_WR) ? 'W' : '-', (S->Flags & CSF_IFACE_EX) ? 'X' : '-',
           CacheName[(S->Flags >> 3) & 3], S->VaStart, S->VaEnd, S->VaEnd - S->VaStart, S->DataStart,
           S->DataEnd - S->DataStart, S->Load ? "yes" : (S->SkipReason == CSF_SKIP_PROT ? "PROT" : "empty"),
           S->Load ? McuPtAttr(S->ReadOnly, S->NoExec, S->Cached) : 0ull);
  }
  Check(Info.SectionCount == 8, "8 IFACE sections (01 3.6): %u", Info.SectionCount);
  Check(Info.LoadBytes == 0xE0000, "sections to allocate = 0xE0000 (01 3.6): 0x%x", Info.LoadBytes);
  Check(Info.SharedIndex == 7 && Info.Section[7].VaStart == CSF_MCU_SHARED_VA, "shared section is entry 7 at 0x04000000");
  Check(Info.Section[6].SkipReason == CSF_SKIP_PROT && !Info.Section[6].Load, "entry 6 (0x03000000) is PROT and skipped");
  Check(Info.BuildInfoLen >= 40 && memcmp(Image + Info.BuildInfoOffset, "95a25d71030715381f33105394285e1dcc860a65", 40) == 0,
        "git sha 95a25d71030715381f33105394285e1dcc860a65 (03 section 3)");

  // 解析器的负面用例：坏魔数、截断、不支持的 flags
  // 同一个 Check() 调用里既解析又取 Bi.Error 时，实参的求值顺序未定
  // （C11 6.5.2.2 第 10 段仅保证调用前全部求值完），Bi.Error 可能在解析之前就被取走。第一条用例里这是未初始化指针
  // 交给 printf("%s")，后面几条会打印上一条的错误原因。因此 ExpectParse 先存返回值，再打印。
  {
    CSF_U8     *Bad = (CSF_U8 *)malloc(Size);
    if (Bad != NULL) {
      memcpy(Bad, Image, Size);
      Bad[0] ^= 1;
      ExpectParse(Bad, Size, CSF_E_MAGIC, "bad magic rejected");
      memcpy(Bad, Image, Size);
      ExpectParse(Bad, 0x300, CSF_E_TRUNCATED, "truncated image rejected");
      memcpy(Bad, Image, Size);
      Bad[0x14 + 4 + 1] |= 0x01;            // 第一个段的 flags bit8：不支持
      ExpectParse(Bad, Size, CSF_E_FLAGS, "unsupported section flag rejected");
      memcpy(Bad, Image, Size);
      Bad[0xF4 + 4 + 3] &= (CSF_U8)~0x40;   // 共享段去掉 SHARED
      ExpectParse(Bad, Size, CSF_E_SHARED, "0x04000000 without SHARED rejected");
      memcpy(Bad, Image, Size);
      Bad[0x54 + 4 + 4 + 2] = 0x40;         // 第三个段 va.start 0 → 0x00400000，与第一个段重叠
      Bad[0x54 + 4 + 8 + 2] = 0x41;         // va.end → 0x00410000
      ExpectParse(Bad, Size, CSF_E_OVERLAP, "overlapping sections rejected");
      free(Bad);
    }
  }
  Check(Info.EntryCount == 24, "24 entries parsed; optional unknown types 5/7/8/9 skipped (01 3.6): %u", Info.EntryCount);
  if (Rc == CSF_OK && Info.EntriesEnd == 0x318 && Size == 0x45000) {   // 下面的用例按本板镜像的偏移改字节
    ParserEdgeCases(Image, Size);
  }
  if (Rc == CSF_OK) {
    GlbCheckEdgeCases(Image, &Info);
  }
  PageTableEdgeCases();
  McuPtSetClearChecks();                            // AS0 窗口的逐页 Set/Clear

  // ---- 全局接口常量与换算 --------------------------------------------------------------------------------------
  printf("\n== interface constants\n");
  Check(CsfConvTimeout(CSF_PWROFF_HYSTERESIS_US, 24000000) == 0xEB, "poweroff_timer = conv(10000 us @ 24 MHz) = 0xEB: 0x%x",
        CsfConvTimeout(CSF_PWROFF_HYSTERESIS_US, 24000000));
  Check(CsfConvTimeout(CSF_IDLE_HYSTERESIS_US, 24000000) == 0x13, "idle_timer = conv(800 us @ 24 MHz) = 0x13: 0x%x",
        CsfConvTimeout(CSF_IDLE_HYSTERESIS_US, 24000000));
  Check(CsfConvTimeout(1000, 0) == 0xFFFFFFFFu, "conv without a timer rate = GLB_TIMER_VAL(~0) | GPU counter");
  Check(CSF_PROGRESS_TIMER_VALUE == 0x271000, "progress_timer = 0x271000");
  {
    CSF_U32 Req = CsfUpdateReqs(0, CSF_GLB_IDLE_EN | CSF_GLB_COUNTER_EN, CSF_GLB_IDLE_EN | CSF_GLB_COUNTER_EN);
    Req = CsfToggleReqs(Req, 0, CSF_GLB_CFG_MASK);
    Check(Req == 0x48E, "global init req with ack = 0: 0x%x (01 5.6: 0x48E)", Req);
    Check(CsfToggleReqs(0x48E, 0x48E, CSF_GLB_PING) == 0x58E, "PING toggles bit 8 against ack");
    Check(CsfToggleReqs(0x58E, 0x58E, CSF_GLB_PING) == 0x48E, "second PING toggles it back");
    Check(CsfUpdateReqs(0x48E, 0x04000000, CSF_GLB_IDLE) == 0x0400048E, "GLB_IDLE event ack copies ack bit 26 into req");
  }
  Check(McuPtMemattrFromMair(MCUPT_MAIR, 0) == MCUPT_MEMATTR, "AS_MEMATTR from MAIR (mair_to_memattr) = 0x%016llx",
        McuPtMemattrFromMair(MCUPT_MAIR, 0));
  Check(McuPtTranscfg(48, 0) == MCUPT_TRANSCFG, "AS_TRANSCFG for 48-bit VA = 0x%016llx", McuPtTranscfg(48, 0));
  Check(McuPtAttr(1, 1, 1) == MCUPT_ATTR_RO_NX_WB && McuPtAttr(1, 0, 1) == MCUPT_ATTR_RO_X_WB &&
        McuPtAttr(0, 1, 1) == MCUPT_ATTR_RW_NX_WB && McuPtAttr(0, 1, 0) == MCUPT_ATTR_RW_NX_NC,
        "McuPtAttr gives the four 01 4.4 templates");

  // CsfNcCopy 的尾部读-改-写
  {
    CSF_U32 Buf[4] = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF };
    static const CSF_U8 Src[7] = { 1, 2, 3, 4, 5, 6, 7 };
    CsfNcCopy((volatile CSF_U32 *)Buf, Src, 7);
    Check(Buf[0] == 0x04030201 && Buf[1] == 0xFF070605 && Buf[2] == 0xFFFFFFFF, "CsfNcCopy tail keeps the bytes after the data");
    CsfNcZero((volatile CSF_U32 *)&Buf[1], 12);
    Check(Buf[0] == 0x04030201 && Buf[1] == 0 && Buf[2] == 0 && Buf[3] == 0, "CsfNcZero from a 4-byte (not 8-byte) aligned start");
  }

  // ---- 页表：低于 4 GiB 的池（驱动的实际约束）打印并全面自检；40 位高地址再跑一次自检 ---------------------------
  if (Rc == CSF_OK) {
    snprintf(Path, sizeof(Path), "%s\\hosttest-pt.txt", argv[2]);
    BuildAndCheck(Image, &Info, 0x00000000E1A00000ull, Path, 1);
    BuildAndCheck(Image, &Info, 0x000000FFC0000000ull, NULL, 0);
  }

  free(Image);
  printf("\nRESULT: %s", gFail ? "FAIL" : "PASS");
  if (gFail) {
    printf(" (%d)", gFail);
  }
  printf("\n");
  return gFail;
}

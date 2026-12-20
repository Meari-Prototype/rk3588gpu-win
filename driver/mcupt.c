// mcupt.c：MCU 地址空间（AS0）四级 4 KiB 页表的生成、查表与核对，全部地址空间共用的属性模板、AS_LOCKADDR 区域计算
// 与故障位判读、IRQ_TEST 的触发位——纯逻辑，驱动与主机自测共用。
// 文档：KMD-FW-AS
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 按 ARM VMSAv8-64 描述符格式自己写，未参考 io-pgtable-arm.c 的代码。
// mair_to_memattr / transcfg 两个换算照 panthor_mmu.c，McuPtLockRegion 按原样写 panthor_mmu.c pack_region_range()
// （GPL-2.0 or MIT，按 MIT 使用）：
//   Copyright 2019 Linaro, Ltd, Rob Herring <robh@kernel.org>
//   Copyright 2023 Collabora ltd.
//   Copyright 2025 ARM Limited. All rights reserved.
#include "mcupt.h"
#include "regs.h"           // IRQ_TEST 的触发位：JOB_INT_CSG_IF、MMU_INT_CMD_DONE、GPU_IRQ_CLEAN_CACHES_COMPLETED（只有 #define）

// 第 Level 级的索引：L0 = VA[47:39]，L1 = VA[38:30]，L2 = VA[29:21]，L3 = VA[20:12]
static CSF_U32
McuPtIndex (CSF_U64 Va, CSF_U32 Level)
{
  return (CSF_U32)((Va >> (39 - 9 * Level)) & (MCUPT_ENTRIES - 1));
}

static int
McuPtCheckTablePa (CSF_U64 Pa)
{
  if ((Pa & (MCUPT_PAGE_SIZE - 1)) != 0) {
    return MCUPT_E_ALIGN;
  }
  if (Pa >= MCUPT_OA_LIMIT) {
    return MCUPT_E_RANGE;
  }
  return MCUPT_OK;
}

int
McuPtInit (MCUPT *Pt, const MCUPT_OPS *Ops)
{
  CSF_U64            Pa = 0;
  volatile CSF_U64  *Cpu = CSF_NULL;
  int                Rc;

  Pt->Ops         = *Ops;
  Pt->RootPa      = 0;
  Pt->Root        = CSF_NULL;
  Pt->TablePages  = 0;
  Pt->PagesMapped = 0;

  if (Ops->AllocTable(Ops->Ctx, &Pa, &Cpu) != 0 || Cpu == CSF_NULL) {
    return MCUPT_E_NOMEM;
  }
  Rc = McuPtCheckTablePa(Pa);
  if (Rc != MCUPT_OK) {
    return Rc;
  }
  Pt->Root       = Cpu;
  Pt->RootPa     = Pa;                     // AS_TRANSTAB：低位没有别的编码
  Pt->TablePages = 1;
  return MCUPT_OK;
}

// 取 Table[Idx] 指向的下一级表；空项就分配一页并写表描述符
static int
McuPtNextTable (MCUPT *Pt, volatile CSF_U64 *Table, CSF_U32 Idx, volatile CSF_U64 **Next)
{
  CSF_U64            D = Table[Idx];
  CSF_U64            Pa = 0;
  volatile CSF_U64  *Cpu = CSF_NULL;
  int                Rc;

  if (D == 0) {
    if (Pt->Ops.AllocTable(Pt->Ops.Ctx, &Pa, &Cpu) != 0 || Cpu == CSF_NULL) {
      return MCUPT_E_NOMEM;
    }
    Rc = McuPtCheckTablePa(Pa);
    if (Rc != MCUPT_OK) {
      return Rc;
    }
    // 表描述符 = 下一级表 PA[47:12] | 0b11；不设 NSTable/APTable/XNTable，也不加 Linux 的软件位 bit55
    Table[Idx] = (Pa & MCUPT_PA_MASK) | MCUPT_DESC_TABLE;
    Pt->TablePages++;
    *Next = Cpu;
    return MCUPT_OK;
  }
  if ((D & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
    return MCUPT_E_BADTABLE;               // 块描述符或非零的无效项：本页表从不写这种项
  }
  *Next = Pt->Ops.TableCpu(Pt->Ops.Ctx, D & MCUPT_PA_MASK);
  return (*Next == CSF_NULL) ? MCUPT_E_BADTABLE : MCUPT_OK;
}

int
McuPtMap (MCUPT *Pt, CSF_U64 Va, CSF_U64 Pa, CSF_U64 Size, CSF_U64 Attr)
{
  CSF_U64  Off;
  CSF_U32  Level;
  int      Rc;

  if (Pt->Root == CSF_NULL) {
    return MCUPT_E_BADTABLE;
  }
  if (((Va | Pa | Size) & (MCUPT_PAGE_SIZE - 1)) != 0) {
    return MCUPT_E_ALIGN;
  }
  if ((Attr & MCUPT_PA_MASK) != 0 || (Attr & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
    return MCUPT_E_RANGE;                  // 模板里不能带地址位，低两位必须是页描述符 0b11
  }
  if (Va + Size < Va || Va + Size > MCUPT_IA_LIMIT || Pa + Size < Pa || Pa + Size > MCUPT_OA_LIMIT) {
    return MCUPT_E_RANGE;                  // io-pgtable 的 oas 检查：PA < 2^40
  }

  for (Off = 0; Off < Size; Off += MCUPT_PAGE_SIZE) {
    CSF_U64            V = Va + Off;
    volatile CSF_U64  *T = Pt->Root;
    CSF_U32            Idx;

    for (Level = 0; Level < MCUPT_LEVELS - 1; Level++) {
      Rc = McuPtNextTable(Pt, T, McuPtIndex(V, Level), &T);
      if (Rc != MCUPT_OK) {
        return Rc;
      }
    }
    Idx = McuPtIndex(V, MCUPT_LEVELS - 1);
    if (T[Idx] != 0) {
      return MCUPT_E_BUSY;
    }
    T[Idx] = Attr | ((Pa + Off) & MCUPT_PA_MASK);  // L3 页描述符：PA[47:12] | 属性 | 0b11
    Pt->PagesMapped++;
  }
  return MCUPT_OK;
}

// ---- MCU 运行中改单个页描述符（自己写，与上面 McuPtMap 同一描述符格式） --------

int
McuPtSetPte (MCUPT *Pt, CSF_U64 Va, CSF_U64 Pte)
{
  volatile CSF_U64  *T;
  CSF_U32            Level;
  CSF_U32            Idx;
  int                Rc;

  if (Pt->Root == CSF_NULL) {
    return MCUPT_E_BADTABLE;
  }
  if ((Va & (MCUPT_PAGE_SIZE - 1)) != 0) {
    return MCUPT_E_ALIGN;
  }
  if (Va >= MCUPT_IA_LIMIT || (Pte & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE || (Pte & MCUPT_PA_MASK) >= MCUPT_OA_LIMIT) {
    return MCUPT_E_RANGE;                  // 低两位必须是页描述符 0b11；PA < 2^40（同 McuPtMap 的检查）
  }
  T = Pt->Root;
  for (Level = 0; Level < MCUPT_LEVELS - 1; Level++) {
    Rc = McuPtNextTable(Pt, T, McuPtIndex(Va, Level), &T);
    if (Rc != MCUPT_OK) {
      return Rc;
    }
  }
  Idx = McuPtIndex(Va, MCUPT_LEVELS - 1);
  if (T[Idx] != 0) {
    return MCUPT_E_BUSY;
  }
  T[Idx] = Pte;
  Pt->PagesMapped++;
  return MCUPT_OK;
}

int
McuPtClearPte (MCUPT *Pt, CSF_U64 Va, CSF_U64 *Old)
{
  volatile CSF_U64  *T = Pt->Root;
  CSF_U32            Level;
  CSF_U32            Idx;
  CSF_U64            D;

  if (Old != CSF_NULL) {
    *Old = 0;
  }
  if (T == CSF_NULL || (Va & (MCUPT_PAGE_SIZE - 1)) != 0 || Va >= MCUPT_IA_LIMIT) {
    return MCUPT_E_BADTABLE;
  }
  for (Level = 0; Level < MCUPT_LEVELS - 1; Level++) {
    D = T[McuPtIndex(Va, Level)];
    if ((D & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
      return MCUPT_E_BADTABLE;             // 缺表（或非表项，本页表从不写）：这页本来就没映射
    }
    T = Pt->Ops.TableCpu(Pt->Ops.Ctx, D & MCUPT_PA_MASK);
    if (T == CSF_NULL) {
      return MCUPT_E_BADTABLE;
    }
  }
  Idx = McuPtIndex(Va, MCUPT_LEVELS - 1);
  D = T[Idx];
  if (D == 0) {
    return MCUPT_E_BADTABLE;
  }
  T[Idx] = 0;
  Pt->PagesMapped--;
  if (Old != CSF_NULL) {
    *Old = D;
  }
  return MCUPT_OK;
}

CSF_U64
McuPtAttr (CSF_U32 ReadOnly, CSF_U32 NoExec, CSF_U32 Cached)
{
  // panthor_mmu.c flags_to_prot()：非 MAP_UNCACHED → IOMMU_CACHE（SH=IS、AttrIndx 1），否则 SH=OS、AttrIndx 0；
  // MAP_READONLY → 只读；MAP_NOEXEC → XN。nG、AF、AP[1] 总是置位。
  CSF_U64 A = MCUPT_ATTR_BASE;

  if (Cached) {
    A |= MCUPT_PTE_SH_IS | MCUPT_PTE_ATTRIDX(MCUPT_ATTRIDX_WB);
  } else {
    A |= MCUPT_PTE_SH_OS | MCUPT_PTE_ATTRIDX(MCUPT_ATTRIDX_NC);
  }
  if (ReadOnly) {
    A |= MCUPT_PTE_AP_RDONLY;
  }
  if (NoExec) {
    A |= MCUPT_PTE_XN;
  }
  return A;
}

CSF_U64
McuPtAttrNonShareable (CSF_U64 Attr)
{
  return (Attr & ~MCUPT_PTE_SH_MASK) | MCUPT_PTE_SH_NS;
}

// Linux fls64()：最高置位位的位置（1 起），0 → 0
static CSF_U32
McuPtFls64 (CSF_U64 X)
{
  CSF_U32 N = 0;

  while (X != 0) {
    N++;
    X >>= 1;
  }
  return N;
}

CSF_U64
McuPtLockRegion (CSF_U64 *Start, CSF_U64 *Size)
{
  // 按原样写 panthor_mmu.c pack_region_range()：
  // 锁定的区域是按 log2 减 1 编码的、自然对齐的 2 的幂块。
  // 计算期望的起止，找出最高的不同位。最小自然对齐块必须包含该位的变化，
  // 期望区域从该位（及其后各位）清零处开始，到该位（及其后各位）置一处结束。
  CSF_U32 Width;
  CSF_U32 MinWidth = 15;                             // const_ilog2(AS_LOCK_REGION_MIN_SIZE)
  CSF_U64 End;

  if (*Size == 0) {
    return 0;                                        // panthor：drm_WARN_ON_ONCE(!*size) 返回 0
  }
  // 与 panthor 不同之处：先把区间收进输入地址范围 [0, 2^48)。panthor 的调用者只传 VM 范围以内的区间；本驱动的区间
  // 还来自系统的 FLUSH_TLB（64 位的起止地址）。不收的话，起止跨过 2^48 或相加回绕时 Width 会到 63，下面的
  // 1ull << (Width + 1) 移出 64 位（C 里没有定义），写进 AS_LOCKADDR 的宽度也超过硬件的 48 位。
  // 超出的部分不在任何页表里，没有可失效的 TLB 项：起点越界时改锁地址空间最后一个最小块。
  if (*Start >= MCUPT_IA_LIMIT) {
    *Start = MCUPT_IA_LIMIT - (1ull << MinWidth);
    End = MCUPT_IA_LIMIT;
  } else if (*Size > MCUPT_IA_LIMIT - *Start) {
    End = MCUPT_IA_LIMIT;
  } else {
    End = *Start + *Size;
  }
  Width = McuPtFls64(*Start ^ (End - 1));
  if (Width < MinWidth) {
    Width = MinWidth;
  }
  Width -= 1;
  // 掩掉 region_start 的低位（硬件本来也会忽略）
  *Start &= ~0ull << Width;                          // GENMASK_ULL(63, region_width)
  *Size = 1ull << (Width + 1);                       // 区间已收进 2^48 以内，Width + 1 ≤ 48，不会移出 64 位
  return (CSF_U64)Width | *Start;
}

int
McuPtWalk (const MCUPT *Pt, CSF_U64 Va, CSF_U64 Desc[MCUPT_LEVELS], CSF_U32 *Levels, CSF_U64 *Pa)
{
  volatile CSF_U64  *T = Pt->Root;
  CSF_U32            Level;

  for (Level = 0; Level < MCUPT_LEVELS; Level++) {
    Desc[Level] = 0;
  }
  *Levels = 0;
  *Pa = 0;
  if (T == CSF_NULL || Va >= MCUPT_IA_LIMIT) {
    return MCUPT_E_BADTABLE;
  }

  for (Level = 0; Level < MCUPT_LEVELS; Level++) {
    CSF_U64 D = T[McuPtIndex(Va, Level)];

    Desc[Level] = D;
    *Levels = Level + 1;
    if ((D & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
      return MCUPT_E_BADTABLE;             // 无效项（或块，本页表不用块）
    }
    if (Level == MCUPT_LEVELS - 1) {
      *Pa = (D & MCUPT_PA_MASK) | (Va & (MCUPT_PAGE_SIZE - 1));
      return MCUPT_OK;
    }
    T = Pt->Ops.TableCpu(Pt->Ops.Ctx, D & MCUPT_PA_MASK);
    if (T == CSF_NULL) {
      return MCUPT_E_BADTABLE;
    }
  }
  return MCUPT_E_BADTABLE;
}

int
McuPtVerify (const MCUPT *Pt, CSF_U64 Va, CSF_U64 ExpectPa, MCUPT_VERIFY *V)
{
  volatile CSF_U64  *T = Pt->Root;
  CSF_U32            Level;

  for (Level = 0; Level < MCUPT_LEVELS; Level++) {
    V->Desc[Level] = 0;
  }
  V->Levels = 0;
  V->Level = 0;
  V->GotPa = 0;
  V->Result = MCUPT_VERIFY_NOTABLE;
  if (T == CSF_NULL || Va >= MCUPT_IA_LIMIT) {
    return V->Result;
  }

  for (Level = 0; Level < MCUPT_LEVELS; Level++) {
    CSF_U64 D = T[McuPtIndex(Va, Level)];

    V->Desc[Level] = D;
    V->Levels = Level + 1;
    V->Level = Level;
    if ((D & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
      V->Result = MCUPT_VERIFY_INVALID;
      return V->Result;
    }
    V->GotPa = D & MCUPT_PA_MASK;
    if (Level == MCUPT_LEVELS - 1) {
      V->Result = (V->GotPa == (ExpectPa & MCUPT_PA_MASK)) ? MCUPT_VERIFY_OK : MCUPT_VERIFY_MISMATCH;
      return V->Result;
    }
    T = Pt->Ops.TableCpu(Pt->Ops.Ctx, V->GotPa);
    if (T == CSF_NULL) {
      V->Result = MCUPT_VERIFY_OUTSIDE;
      return V->Result;
    }
  }
  return V->Result;
}

void
McuPtFaultDecode (CSF_U32 MmuRawStat, CSF_U32 GpuFaultStatus, CSF_U32 As0FaultStatus, MCUPT_FAULT *F)
{
  F->PageFaultMask = MmuRawStat & MCUPT_MMU_IRQ_FAULT_MASK;
  F->CmdDoneMask = MmuRawStat >> MCUPT_MMU_IRQ_DONE_SHIFT;
  F->GpuException = GpuFaultStatus & MCUPT_GPU_FAULT_EXC_MASK;
  F->GpuBusFault = (F->GpuException == MCUPT_GPU_FAULT_EXC_BUS) ? 1u : 0u;
  F->GpuBusFaultAs = 0xFFFFFFFFu;
  if (F->GpuBusFault != 0u && (GpuFaultStatus & MCUPT_GPU_FAULT_JASID_VALID) != 0u) {
    F->GpuBusFaultAs = (GpuFaultStatus >> MCUPT_GPU_FAULT_JASID_SHIFT) & MCUPT_GPU_FAULT_JASID_MASK;
  }
  F->As0PageFault = ((F->PageFaultMask & 1u) != 0u || As0FaultStatus != 0u) ? 1u : 0u;
  // kbase 对 JASID 无效或为 MCU 的 AS 的总线错误同样按 MCU 出错处理（复位整个 GPU）
  F->McuBusFault = (F->GpuBusFault != 0u && (F->GpuBusFaultAs == 0xFFFFFFFFu || F->GpuBusFaultAs == 0u)) ? 1u : 0u;
}

CSF_U32
GpuIrqTestTriggerBit (CSF_U32 Which)
{
  switch (Which) {
  case MCUPT_IRQ_TEST_JOB:
    return JOB_INT_CSG_IF(0u);
  case MCUPT_IRQ_TEST_MMU:
    return MMU_INT_CMD_DONE(0u);
  case MCUPT_IRQ_TEST_GPU:
    return GPU_IRQ_CLEAN_CACHES_COMPLETED;
  default:
    return 0u;
  }
}

CSF_U32
GpuIrqTestMaskAdd (CSF_U32 Cur, CSF_U32 Bit)
{
  return Cur | Bit;
}

CSF_U32
GpuIrqTestMaskDrop (CSF_U32 Seen, CSF_U32 Cur, CSF_U32 Bit, CSF_U32 *Next)
{
  if ((Seen & Bit) != 0u) {
    *Next = Cur;
    return 0u;
  }
  *Next = Cur & ~Bit;
  return 1u;
}

int
McuPtReadRangeOk (CSF_U64 McuVa, CSF_U32 Length)
{
  if ((McuVa & 3u) != 0u || Length < 4u || Length > MCUPT_READ_MAX || (Length & 3u) != 0u) {
    return 0;
  }
  if (McuVa >= MCUPT_MCU_VA_LIMIT || McuVa + Length > MCUPT_MCU_VA_LIMIT) {
    return 0;
  }
  return 1;
}

static void
McuPtVisitTable (const MCUPT *Pt, volatile CSF_U64 *T, CSF_U64 TablePa, CSF_U32 Level, CSF_U64 VaBase,
                 MCUPT_VISIT_FN *Fn, void *Ctx)
{
  CSF_U32 i;

  for (i = 0; i < MCUPT_ENTRIES; i++) {
    CSF_U64 D = T[i];
    CSF_U64 Va;

    if (D == 0) {
      continue;
    }
    Va = VaBase + ((CSF_U64)i << (39 - 9 * Level));
    Fn(Ctx, Level, TablePa, i, D, Va);
    if (Level < MCUPT_LEVELS - 1 && (D & MCUPT_DESC_TYPE_MASK) == MCUPT_DESC_TABLE) {
      volatile CSF_U64 *Next = Pt->Ops.TableCpu(Pt->Ops.Ctx, D & MCUPT_PA_MASK);
      if (Next != CSF_NULL) {
        McuPtVisitTable(Pt, Next, D & MCUPT_PA_MASK, Level + 1, Va, Fn, Ctx);
      }
    }
  }
}

void
McuPtVisit (const MCUPT *Pt, MCUPT_VISIT_FN *Fn, void *Ctx)
{
  if (Pt->Root != CSF_NULL) {
    McuPtVisitTable(Pt, Pt->Root, Pt->RootPa, 0, 0, Fn, Ctx);
  }
}

CSF_U64
McuPtMemattrFromMair (CSF_U64 Mair, CSF_U32 Coherent)
{
  // panthor_mmu.c mair_to_memattr()（AS_MEMATTR_AARCH64_* 宏见 panthor_mmu_regs.h）
  CSF_U64 Memattr = 0;
  CSF_U32 i;

  for (i = 0; i < 8; i++) {
    CSF_U32 In    = (CSF_U32)(Mair >> (8 * i)) & 0xFF;
    CSF_U32 Outer = In >> 4;
    CSF_U32 Inner = In & 0xF;
    CSF_U32 Out;

    if ((Outer & 3) == 0 || (Outer & 4) == 0 || (Inner & 4) == 0) {
      Out = (1u << 6) | (0u << 4) | (3u << 2);        // INNER_OUTER_NC | SH_MIDGARD_INNER | INNER_ALLOC_EXPL(0, 0)
    } else {
      Out = (2u << 6) | (3u << 2) | ((Inner & 1) ? 1u : 0u) | ((Inner & 2) ? 2u : 0u);  // INNER_OUTER_WB | EXPL(w, r)
      Out |= Coherent ? (1u << 4) : (0u << 4);        // SH_CPU_INNER : SH_MIDGARD_INNER
    }
    Memattr |= (CSF_U64)Out << (8 * i);
  }
  return Memattr;
}

CSF_U64
McuPtTranscfg (CSF_U32 VaBits, CSF_U32 Coherent)
{
  // panthor_mmu.c panthor_vm_active()：AS_TRANSCFG_PTW_MEMATTR_WB | AS_TRANSCFG_PTW_RA |
  // AS_TRANSCFG_ADRMODE_AARCH64_4K | AS_TRANSCFG_INA_BITS(55 - va_bits)；coherent 再加 PTW_SH_OS
  CSF_U64 T = (2ull << 24) | (1ull << 30) | 6ull | ((CSF_U64)(55 - VaBits) << 6);

  if (Coherent) {
    T |= 2ull << 28;
  }
  return T;
}

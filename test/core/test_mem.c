// test_mem.c：hosttest_core 的用例之一，覆盖内存管理——页表属性与锁定区、固件启动现场的页表核对、
//   虚拟地址分配（vamap）、表面描述、分配计数与优先级、预留区链接、DMA 页错误上报、AS 命令等待与停用、共享后备存储、
//   CPU 可见分配、CPU 可缓存分配、系统段、标准分配，以及 vop_mmu 的窗口、光圈规划、步骤表与生命周期。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// 固定种子的 LCG（结果可复现）
static CSF_U64 gRng = 0x9E3779B97F4A7C15ull;
static CSF_U64
Rand64 (void)
{
  gRng = gRng * 6364136223846793005ull + 1442695040888963407ull;
  return gRng ^ (gRng >> 29);
}

static CSF_U32
Log2U64 (CSF_U64 X)
{
  CSF_U32 N = 0;

  while (X > 1) {
    X >>= 1;
    N++;
  }
  return N;
}

// =====================================================================================================================
// H3 页表属性模板与 AS_LOCKADDR 区域（mcupt.c，全部地址空间共用）
// =====================================================================================================================
void
TestPgtable (void)
{
  CSF_U32 i;
  int     Ok;

  Section("KMD-MEM-PT pte attr + lock region");

  // 属性：McuPtAttr 的 8 种组合与 mcupt.h 的四个模板、逐位手算值一致
  Ok = 1;
  for (i = 0; i < 8; i++) {
    CSF_U64 Want = MCUPT_ATTR_BASE | (((i & 4u) == 0) ? (MCUPT_PTE_SH_IS | MCUPT_PTE_ATTRIDX(MCUPT_ATTRIDX_WB))
                                                      : (MCUPT_PTE_SH_OS | MCUPT_PTE_ATTRIDX(MCUPT_ATTRIDX_NC))) |
                   (((i & 1u) != 0) ? MCUPT_PTE_AP_RDONLY : 0) | (((i & 2u) != 0) ? MCUPT_PTE_XN : 0);

    if (McuPtAttr((i & 1u) != 0, (i & 2u) != 0, (i & 4u) == 0) != Want) {
      Ok = 0;
    }
  }
  Check(Ok, "McuPtAttr（RO/NX/UNCACHED 8 种组合）逐位等于 BASE | SH/AttrIdx | AP[2] | XN");
  Check(McuPtAttr(1, 1, 1) == MCUPT_ATTR_RO_NX_WB, "RO|NX = 0x%016llx (RO_NX_WB)", McuPtAttr(1, 1, 1));
  Check(McuPtAttr(1, 0, 1) == MCUPT_ATTR_RO_X_WB, "RO = 0x%016llx (RO_X_WB)", McuPtAttr(1, 0, 1));
  Check(McuPtAttr(0, 1, 1) == MCUPT_ATTR_RW_NX_WB, "NX = 0x%016llx (RW_NX_WB)", McuPtAttr(0, 1, 1));
  Check(McuPtAttr(0, 1, 0) == MCUPT_ATTR_RW_NX_NC, "NX|UNCACHED = 0x%016llx (RW_NX_NC)", McuPtAttr(0, 1, 0));
  Check(McuPtAttr(0, 0, 1) == 0x0000000000000F47ull && McuPtAttr(0, 0, 0) == 0x0000000000000E43ull,
        "RW = 0x%016llx，UNCACHED = 0x%016llx（AttrIdx/SH 逐位）", McuPtAttr(0, 0, 1), McuPtAttr(0, 0, 0));
  // heap context（内核 BO 带 NOEXEC 与驱动内部的 NONSHARE）：照 kbase 只清 SH 位，AttrIdx（WB）、XN、AF、nG 不变
  Check(McuPtAttrNonShareable(McuPtAttr(0, 1, 1)) == 0x0060000000000C47ull &&
        (McuPtAttrNonShareable(McuPtAttr(0, 1, 1)) & MCUPT_PTE_SH_MASK) == MCUPT_PTE_SH_NS &&
        McuPtAttrNonShareable(MCUPT_ATTR_RW_NX_WB) == (MCUPT_ATTR_RW_NX_WB & ~MCUPT_PTE_SH_MASK) &&
        McuPtAttrNonShareable(McuPtAttrNonShareable(MCUPT_ATTR_RW_NX_WB)) == 0x0060000000000C47ull,
        "不共享：RW|NX|WB 0x%016llx → 0x%016llx（SH 11 → 00，其余位不变，重复调用结果相同）", McuPtAttr(0, 1, 1),
        McuPtAttrNonShareable(McuPtAttr(0, 1, 1)));

  // LOCKADDR（pack_region_range）手算值
  {
    CSF_U64 S;
    CSF_U64 Z;
    CSF_U64 V;
    CSF_U32 Iter;
    CSF_U32 Bad = 0;

    S = 0x1000; Z = 0x1000; V = McuPtLockRegion(&S, &Z);
    Check(V == 0xE && S == 0 && Z == 0x8000, "lock(0x1000,+0x1000) = 0x%llx，区域 [0x%llx,+0x%llx)（期望 0xE、0、32K）", V, S, Z);
    S = 0x10000; Z = 0x10000; V = McuPtLockRegion(&S, &Z);
    Check(V == 0x1000F && S == 0x10000 && Z == 0x10000, "lock(0x10000,+64K) = 0x%llx（期望 0x1000F）", V);
    S = 0x7000; Z = 0x2000; V = McuPtLockRegion(&S, &Z);
    Check(V == 0xF && S == 0 && Z == 0x10000, "lock(0x7000,+8K) 跨 32K 边界 = 0x%llx，[0,+64K)", V);
    S = 0x100000000ull; Z = 0x100000000ull; V = McuPtLockRegion(&S, &Z);
    Check(V == 0x10000001Full && S == 0x100000000ull && Z == 0x100000000ull, "lock(4G,+4G) = 0x%llx（期望 0x10000001F）", V);
    // 最小块时 panthor 只按 GENMASK(63, 14) 清低位，bit14 可能留着（硬件按块大小忽略低位，kbase lock_region 则按块对齐）：照抄
    S = MCUPT_IA_LIMIT - 0x1000; Z = 0x1000; V = McuPtLockRegion(&S, &Z);
    Check(V == 0xFFFFFFFFC00Eull && S == 0xFFFFFFFFC000ull && Z == 0x8000 && (V & ~0x7FFFull) == MCUPT_IA_LIMIT - 0x8000,
          "lock(2^48−4K,+4K) = 0x%llx（panthor 原样；硬件看到的 32K 块 = [2^48−32K, 2^48)）", V);
    S = 0x4000; Z = 0x1000; V = McuPtLockRegion(&S, &Z);
    Check(V == 0x400E && S == 0x4000 && Z == 0x8000, "lock(0x4000,+4K) = 0x%llx（bit14 保留，硬件块 [0,32K)）", V);
    S = 0x5000; Z = 0; V = McuPtLockRegion(&S, &Z);
    Check(V == 0 && S == 0x5000 && Z == 0, "lock 长度 0 → 0，不改参数");
    // 区间收进输入地址范围 [0, 2^48)：系统的 FLUSH_TLB 给的是 64 位起止地址（设想值，开发板上没有见到越界的区间）
    S = 0; Z = MCUPT_IA_LIMIT; V = McuPtLockRegion(&S, &Z);
    Check(V == 0x2F && S == 0 && Z == MCUPT_IA_LIMIT, "lock(0,+2^48) 整个地址空间 = 0x%llx（宽度 47，块 2^48）", V);
    S = 0; Z = ~0ull; V = McuPtLockRegion(&S, &Z);
    Check(V == 0x2F && S == 0 && Z == MCUPT_IA_LIMIT, "lock(0,+2^64−1) 收到 2^48 = 0x%llx（宽度不超过 47，不移出 64 位）", V);
    S = 0x200000; Z = ~0ull; V = McuPtLockRegion(&S, &Z);
    Check(V == 0x2F && S == 0 && Z == MCUPT_IA_LIMIT, "lock(2M,+2^64−1) 起点加长度回绕 → 收到 2^48 = 0x%llx", V);
    S = MCUPT_IA_LIMIT - 0x1000; Z = 0x100000; V = McuPtLockRegion(&S, &Z);
    Check(V == 0xFFFFFFFFC00Eull && S == 0xFFFFFFFFC000ull && Z == 0x8000,
          "lock(2^48−4K,+1M) 尾部越界 → 与 lock(2^48−4K,+4K) 相同 = 0x%llx", V);
    S = MCUPT_IA_LIMIT; Z = 0x1000; V = McuPtLockRegion(&S, &Z);
    Check(V == 0xFFFFFFFF800Eull && S == MCUPT_IA_LIMIT - 0x8000 && Z == 0x8000,
          "lock(2^48,+4K) 起点越界 → 地址空间最后一个 32K 块 = 0x%llx", V);
    S = 0x8000000000000000ull; Z = 0x8000000000000000ull; V = McuPtLockRegion(&S, &Z);
    Check(V == 0xFFFFFFFF800Eull && S == MCUPT_IA_LIMIT - 0x8000 && Z == 0x8000,
          "lock(2^63,+2^63) 起点越界且相加回绕 → 地址空间最后一个 32K 块 = 0x%llx", V);
    // 性质（按硬件看到的块 HwS = V 的基址按块大小向下对齐）：覆盖原区间、2 的幂、≥ 32K、最小；*Start 至少按半块对齐
    for (Iter = 0; Iter < 20000; Iter++) {
      CSF_U64 S0 = (Rand64() % (MCUPT_IA_LIMIT >> 12)) << 12;
      CSF_U64 Z0 = (Iter & 1) ? (1 + Rand64() % 8) << 12 : (1 + Rand64() % 0x10000) << 12;   // 一半是 ≤ 32K 的小区间

      if (S0 + Z0 > MCUPT_IA_LIMIT) {
        continue;
      }
      S = S0;
      Z = Z0;
      V = McuPtLockRegion(&S, &Z);
      {
        CSF_U64 HwS = S & ~(Z - 1);

        if ((Z & (Z - 1)) != 0 || Z < 0x8000 || (S & (Z / 2 - 1)) != 0 || HwS > S0 || HwS + Z < S0 + Z0 ||
            (V & 0x3F) != Log2U64(Z) - 1 || (V & ~0x3Full) != S ||
            (Z > 0x8000 && S0 / (Z / 2) == (S0 + Z0 - 1) / (Z / 2))) {   // 半个块就够 → 不是最小
          Bad++;
        }
      }
    }
    Check(Bad == 0, "20000 个随机区间：硬件块覆盖、2 的幂、≥32K、最小，基址至少半块对齐（不满足 %u 个）", Bad);
  }
}

// =====================================================================================================================
// H3b 固件启动失败现场的 AS0 页表核对与故障位判读（mcupt.c McuPtVerify、McuPtFaultDecode）
// =====================================================================================================================
// 模拟的表页池：物理地址从开发板实测的根表地址 0x00000000efaf6000 起连续分配，与第一页即根表的建表次序一致。
#define PTV_POOL_PA    0x00000000efaf6000ull
#define PTV_POOL_PAGES 16u
static CSF_U64 gPtvPages[PTV_POOL_PAGES][MCUPT_ENTRIES];
static CSF_U32 gPtvUsed;

static int
PtvAlloc (void *Ctx, CSF_U64 *Pa, volatile CSF_U64 **Cpu)
{
  (void)Ctx;
  if (gPtvUsed >= PTV_POOL_PAGES) {
    return -1;
  }
  memset(gPtvPages[gPtvUsed], 0, sizeof(gPtvPages[0]));
  *Pa = PTV_POOL_PA + (CSF_U64)gPtvUsed * MCUPT_PAGE_SIZE;
  *Cpu = gPtvPages[gPtvUsed];
  gPtvUsed++;
  return 0;
}

static volatile CSF_U64 *
PtvTableCpu (void *Ctx, CSF_U64 Pa)
{
  (void)Ctx;
  if (Pa < PTV_POOL_PA || Pa >= PTV_POOL_PA + (CSF_U64)gPtvUsed * MCUPT_PAGE_SIZE || (Pa & (MCUPT_PAGE_SIZE - 1)) != 0) {
    return CSF_NULL;
  }
  return gPtvPages[(Pa - PTV_POOL_PA) / MCUPT_PAGE_SIZE];
}

// 取 Va 在第 Level 级的描述符地址（建好的表上，测试用来改坏某一级）
static volatile CSF_U64 *
PtvSlot (const MCUPT *Pt, CSF_U64 Va, CSF_U32 Level)
{
  volatile CSF_U64 *T = Pt->Root;
  CSF_U32           L;

  for (L = 0; L < Level; L++) {
    T = PtvTableCpu(CSF_NULL, T[(Va >> (39 - 9 * L)) & (MCUPT_ENTRIES - 1)] & MCUPT_PA_MASK);
  }
  return &T[(Va >> (39 - 9 * Level)) & (MCUPT_ENTRIES - 1)];
}

void
TestPtVerify (void)
{
  // 开发板实测（固件启动失败的那次 StartDevice）：sec2 gva 0x00000000 pa 0xefb1a000、sec7 gva 0x04000000 pa 0xefbce000，
  // 两段各 0x10000 字节；根表 0xefaf6000；transcfg 0x420001c6
  const CSF_U64 Sec2Pa = 0x00000000efb1a000ull;
  const CSF_U64 Sec7Pa = 0x00000000efbce000ull;
  MCUPT         Pt;
  MCUPT_OPS     Ops;
  MCUPT_VERIFY  V;
  MCUPT_FAULT   F;
  CSF_U64       Saved;
  int           Rc;

  Section("KMD-FW-BOOT pt verify + fault decode");
  gPtvUsed = 0;
  Ops.Ctx = CSF_NULL;
  Ops.AllocTable = PtvAlloc;
  Ops.TableCpu = PtvTableCpu;
  Rc = McuPtInit(&Pt, &Ops);
  Check(Rc == MCUPT_OK && Pt.RootPa == PTV_POOL_PA, "根表 pa = 0x%016llx（开发板实测 0x00000000efaf6000）", Pt.RootPa);
  Rc = McuPtMap(&Pt, 0x00000000ull, Sec2Pa, 0x10000, MCUPT_ATTR_RO_NX_WB);
  Rc |= McuPtMap(&Pt, 0x04000000ull, Sec7Pa, 0x10000, MCUPT_ATTR_RW_NX_NC);
  Check(Rc == MCUPT_OK, "sec2、sec7 按实测地址映射成功");
  Check(MCUPT_TRANSCFG == 0x00000000420001c6ull, "MCUPT_TRANSCFG = 0x%016llx（开发板实测 0x00000000420001c6）",
        (CSF_U64)MCUPT_TRANSCFG);

  // 一致
  Rc = McuPtVerify(&Pt, 0x00000000ull, Sec2Pa, &V);
  Check(Rc == MCUPT_VERIFY_OK && V.GotPa == Sec2Pa && V.Levels == 4 && V.Level == 3 &&
        V.Desc[3] == (MCUPT_ATTR_RO_NX_WB | Sec2Pa), "sec2 va 0：一致，L3 = 0x%016llx", V.Desc[3]);
  Rc = McuPtVerify(&Pt, 0x04000000ull, Sec7Pa, &V);
  Check(Rc == MCUPT_VERIFY_OK && V.GotPa == Sec7Pa && V.Desc[3] == (MCUPT_ATTR_RW_NX_NC | Sec7Pa),
        "sec7 va 0x04000000：一致，L3 = 0x%016llx", V.Desc[3]);
  Rc = McuPtVerify(&Pt, 0x0000F000ull, Sec2Pa + 0xF000, &V);
  Check(Rc == MCUPT_VERIFY_OK, "sec2 末页 va 0xF000：一致");

  // 某一级描述符为 0：L1（va 0 与 0x04000000 共用的 L1 表项）
  {
    volatile CSF_U64 *S = PtvSlot(&Pt, 0x00000000ull, 1);
    Saved = *S;
    *S = 0;
    Rc = McuPtVerify(&Pt, 0x00000000ull, Sec2Pa, &V);
    Check(Rc == MCUPT_VERIFY_INVALID && V.Level == 1 && V.Levels == 2 && V.Desc[1] == 0 && V.Desc[2] == 0,
          "L1 描述符清 0：INVALID，停在 L1");
    Rc = McuPtVerify(&Pt, 0x04000000ull, Sec7Pa, &V);
    Check(Rc == MCUPT_VERIFY_INVALID && V.Level == 1, "同一 L1 表项也影响 sec7：INVALID，停在 L1");
    *S = Saved;
  }
  // 某一级描述符为 0：L3（sec7 首页）
  {
    volatile CSF_U64 *S = PtvSlot(&Pt, 0x04000000ull, 3);
    Saved = *S;
    *S = 0;
    Rc = McuPtVerify(&Pt, 0x04000000ull, Sec7Pa, &V);
    Check(Rc == MCUPT_VERIFY_INVALID && V.Level == 3 && V.Levels == 4, "sec7 L3 清 0：INVALID，停在 L3");
    *S = Saved;
  }
  // 某一级物理地址不符：L3 指向 sec2 的页
  {
    volatile CSF_U64 *S = PtvSlot(&Pt, 0x04000000ull, 3);
    Saved = *S;
    *S = MCUPT_ATTR_RW_NX_NC | Sec2Pa;
    Rc = McuPtVerify(&Pt, 0x04000000ull, Sec7Pa, &V);
    Check(Rc == MCUPT_VERIFY_MISMATCH && V.Level == 3 && V.GotPa == Sec2Pa, "sec7 L3 改指 0x%016llx：MISMATCH", V.GotPa);
    *S = Saved;
  }
  // 某一级物理地址不符：L2 表描述符指向池外（低两位仍是 0b11）
  {
    volatile CSF_U64 *S = PtvSlot(&Pt, 0x00000000ull, 2);
    Saved = *S;
    *S = MCUPT_DESC_TABLE | 0x00000000efbce000ull;
    Rc = McuPtVerify(&Pt, 0x00000000ull, Sec2Pa, &V);
    Check(Rc == MCUPT_VERIFY_OUTSIDE && V.Level == 2 && V.GotPa == 0x00000000efbce000ull,
          "L2 表描述符改指段页 0x%016llx：OUTSIDE，停在 L2", V.GotPa);
    *S = Saved;
  }
  Rc = McuPtVerify(&Pt, 0x00000000ull, Sec2Pa, &V);
  Check(Rc == MCUPT_VERIFY_OK, "恢复后再核：一致");
  Rc = McuPtVerify(&Pt, MCUPT_IA_LIMIT, 0, &V);
  Check(Rc == MCUPT_VERIFY_NOTABLE, "va = 2^48：NOTABLE");

  // 故障位判读。开发板实测（固件启动失败现场）：MMU RAWSTAT 00010000、GPU_FAULTSTATUS 0、AS0 FAULTSTATUS 0
  McuPtFaultDecode(0x00010000u, 0u, 0u, &F);
  Check(F.PageFaultMask == 0 && F.CmdDoneMask == 1 && F.As0PageFault == 0 && F.GpuBusFault == 0 && F.McuBusFault == 0,
        "实测 RAWSTAT 00010000：AS0 命令完成，无页错误、无总线错误");
  McuPtFaultDecode(0x00000001u, 0u, 0x000000c0u, &F);
  Check(F.As0PageFault == 1 && F.PageFaultMask == 1, "RAWSTAT bit0 + FAULTSTATUS 0xc0：AS0 页错误");
  McuPtFaultDecode(0u, 0u, 0x000000c3u, &F);
  Check(F.As0PageFault == 1, "RAWSTAT 已被 ISR 清掉、只剩 AS0 FAULTSTATUS：AS0 页错误");
  McuPtFaultDecode(0x00000004u, 0u, 0u, &F);
  Check(F.As0PageFault == 0 && F.PageFaultMask == 4, "只有 AS2 页错误：不算 AS0");
  McuPtFaultDecode(0u, 0x00000080u, 0u, &F);
  Check(F.GpuBusFault == 1 && F.GpuBusFaultAs == 0xFFFFFFFFu && F.McuBusFault == 1, "总线错误、JASID 无效：属于 MCU");
  McuPtFaultDecode(0u, 0x00000880u, 0u, &F);
  Check(F.McuBusFault == 1 && F.GpuBusFaultAs == 0, "总线错误、JASID 有效且为 0：属于 MCU");
  McuPtFaultDecode(0u, 0x00003880u, 0u, &F);
  Check(F.GpuBusFault == 1 && F.GpuBusFaultAs == 3 && F.McuBusFault == 0, "总线错误、JASID 3：用户地址空间，不属于 MCU");
  McuPtFaultDecode(0u, 0x000000c1u, 0u, &F);
  Check(F.GpuBusFault == 0 && F.GpuException == 0xc1, "GPU_FAULTSTATUS 异常 0xc1：不是总线错误");
}

// =====================================================================================================================
// H3c IRQ_TEST 的触发位（mcupt.c GpuIrqTestTriggerBit；hw.c GpuOpIrqTest 用同一份）
// =====================================================================================================================
void
TestIrqTestTrigger (void)
{
  CSF_U32 Job = GpuIrqTestTriggerBit(RKGPU_ESC_IRQ_JOB);
  CSF_U32 Mmu = GpuIrqTestTriggerBit(RKGPU_ESC_IRQ_MMU);
  CSF_U32 Gpu = GpuIrqTestTriggerBit(RKGPU_ESC_IRQ_GPU);
  CSF_U32 Which;
  CSF_U32 Bad = 0;

  Section("KMD-HW-IRQ irqtest trigger bits");
  Check(MCUPT_IRQ_TEST_JOB == RKGPU_ESC_IRQ_JOB && MCUPT_IRQ_TEST_MMU == RKGPU_ESC_IRQ_MMU &&
        MCUPT_IRQ_TEST_GPU == RKGPU_ESC_IRQ_GPU, "路号与 RKGPU_ESC_IRQ_* 相同（job 0、mmu 1、gpu 2）");
  Check(Job == 0x00000001u, "job（Which 0）：0x%08x，期望 0x00000001（CSG 槽 0）", Job);
  Check(Mmu == 0x00010000u, "mmu（Which 1）：0x%08x，期望 0x00010000（AS0 命令完成）", Mmu);
  Check(Gpu == GPU_IRQ_CLEAN_CACHES_COMPLETED && Gpu == 0x00020000u,
        "gpu（Which 2）：0x%08x，期望 GPU_IRQ_CLEAN_CACHES_COMPLETED 0x00020000", Gpu);
  Check((Mmu & MMU_INT_FAULT_MASK) == 0u && (Mmu & MMU_INT_CMD_DONE_MASK) == Mmu,
        "mmu 触发位与 MMU_INT_FAULT_MASK 相与为 0，落在命令完成位里");
  Check(Mmu == MMU_INT_CMD_DONE(0u), "mmu 触发位 = MMU_INT_CMD_DONE(0)");
  for (Which = RKGPU_ESC_IRQ_COUNT; Which < RKGPU_ESC_IRQ_COUNT + 64u; Which++) {
    Bad += (GpuIrqTestTriggerBit(Which) != 0u) ? 1u : 0u;
  }
  Bad += (GpuIrqTestTriggerBit(0xFFFFFFFFu) != 0u) ? 1u : 0u;
  Check(Bad == 0, "越界的路号（3～66 与 0xFFFFFFFF）回 0（不为 0 的 %u 个）", Bad);
  // mmu 触发位就是开发板实测的 MMU RAWSTAT 00010000（固件装载之后一直置着、无故障）；它的故障判读由 H3b 的
  // "实测 RAWSTAT 00010000" 一项核对，这里不重复
}

// =====================================================================================================================
// H3c IRQ_TEST 改屏蔽的加位与去位（mcupt.c GpuIrqTestMaskAdd、GpuIrqTestMaskDrop；hw.c GpuOpIrqTest 三路共用）。
// 引擎运行时的屏蔽 gpu 00020103、mmu 00000001、job ffffffff 是开发板实测（engine: resumed … masks … 一行）。
// =====================================================================================================================
void
TestIrqTestMask (void)
{
  CSF_U32 Job = GpuIrqTestTriggerBit(RKGPU_ESC_IRQ_JOB);
  CSF_U32 Mmu = GpuIrqTestTriggerBit(RKGPU_ESC_IRQ_MMU);
  CSF_U32 Gpu = GpuIrqTestTriggerBit(RKGPU_ESC_IRQ_GPU);
  CSF_U32 Add;
  CSF_U32 Next;
  CSF_U32 Wr;

  Section("KMD-HW-IRQ irqtest mask add and drop");
  // job，引擎运行时（开发板实测 job ffffffff）：触发位本来就在屏蔽里，去位不写
  Add = GpuIrqTestMaskAdd(0xFFFFFFFFu, Job);
  Wr = GpuIrqTestMaskDrop(0xFFFFFFFFu, 0xFFFFFFFFu, Job, &Next);
  Check(Add == 0xFFFFFFFFu && Wr == 0u && Next == 0xFFFFFFFFu,
        "job 实测屏蔽 ffffffff：加位后 0x%08x（期望 0xffffffff），去位 写=%u（期望 0）", Add, Wr);
  // job：等待期间复位把屏蔽清成 0，去位不写，屏蔽保持 0（写回整份旧值会把 ffffffff 重新打开）
  Wr = GpuIrqTestMaskDrop(0xFFFFFFFFu, 0u, Job, &Next);
  Check(Wr == 0u && Next == 0u, "job 加位时 ffffffff、等待期间复位清零：去位 写=%u（期望 0），屏蔽 0x%08x（期望 0）", Wr,
        Next);
  // job，引擎 OFF：屏蔽 0
  Add = GpuIrqTestMaskAdd(0u, Job);
  Wr = GpuIrqTestMaskDrop(0u, 0x00000001u, Job, &Next);
  Check(Add == 0x00000001u && Wr == 1u && Next == 0u,
        "job 引擎 OFF 屏蔽 0：加位后 0x%08x（期望 0x00000001），去位 写=%u 值 0x%08x（期望 写 0）", Add, Wr, Next);
  // mmu（开发板实测 mmu 00000001）：等待期间调度线程开了 AS2（bit2），去位保留它
  Add = GpuIrqTestMaskAdd(0x00000001u, Mmu);
  Wr = GpuIrqTestMaskDrop(0x00000001u, 0x00010005u, Mmu, &Next);
  Check(Add == 0x00010001u && Wr == 1u && Next == 0x00000005u,
        "mmu 实测屏蔽 00000001：加位后 0x%08x（期望 0x00010001），等待期间开了 AS2 时去位 写=%u 值 0x%08x（期望 写 0x00000005）",
        Add, Wr, Next);
  // gpu，引擎运行时（开发板实测 gpu 00020103）：CLEAN_CACHES_COMPLETED 本来就在屏蔽里，去位不写
  Add = GpuIrqTestMaskAdd(0x00020103u, Gpu);
  Wr = GpuIrqTestMaskDrop(0x00020103u, 0x00020103u, Gpu, &Next);
  Check(Add == 0x00020103u && Wr == 0u && Next == 0x00020103u,
        "gpu 实测屏蔽 00020103：加位后 0x%08x（期望 0x00020103），去位 写=%u（期望 0）", Add, Wr);
  // gpu，屏蔽为 0 的轮询状态
  Add = GpuIrqTestMaskAdd(0u, Gpu);
  Wr = GpuIrqTestMaskDrop(0u, 0x00020000u, Gpu, &Next);
  Check(Add == 0x00020000u && Wr == 1u && Next == 0u,
        "gpu 屏蔽 0：加位后 0x%08x（期望 0x00020000），去位 写=%u 值 0x%08x（期望 写 0）", Add, Wr, Next);
  // 加位时没有这一位、等待期间复位把屏蔽清零：去位写 0，不会把复位之前的屏蔽重新打开
  Wr = GpuIrqTestMaskDrop(0x00000001u, 0u, Mmu, &Next);
  Check(Wr == 1u && Next == 0u, "mmu 加位时 00000001、等待期间复位清零：去位 写=%u 值 0x%08x（期望 写 0）", Wr, Next);
}

// =====================================================================================================================
// H3c MCU_READ 的入参核对（mcupt.c McuPtReadRangeOk；mmu.c GpuQueryMcuRead 用同一份）。
// 开发板上用过的输入：MCU VA 0x04000000（共享段）起 64 字节。其余是设想的边界与回绕输入。
// =====================================================================================================================
void
TestMcuReadRange (void)
{
  static const struct {
    CSF_U64     Va;
    CSF_U32     Len;
    int         Want;
    const char *What;
  } T[] = {
    { 0x04000000ull,         64u,       1, "board input: shared section, 64 bytes" },
    { 0x00000000ull,         4u,        1, "entry section, one word" },
    { 0x00000000ull,         65536u,    1, "longest read" },
    { 0xFFFF0000ull,         65536u,    1, "ends exactly at 4 GiB" },
    { 0xFFFFFFFCull,         4u,        1, "last word below 4 GiB" },
    { 0xFFFFFFFCull,         8u,        0, "crosses 4 GiB" },
    { 0x100000000ull,        4u,        0, "starts at 4 GiB" },
    { 0x04000002ull,         64u,       0, "address not a multiple of 4" },
    { 0x04000000ull,         0u,        0, "length 0" },
    { 0x04000000ull,         6u,        0, "length not a multiple of 4" },
    { 0x04000000ull,         65540u,    0, "length above 65536" },
    { 0xFFFFFFFFFFFFFFFCull, 8u,        0, "64-bit wrap: va + length = 4" },
    { 0xFFFFFFFFFFFFF000ull, 4096u,     0, "64-bit wrap: va + length = 0" },
    { 0xFFFFFFFFFFFF0000ull, 65536u,    0, "64-bit wrap with the longest read" },
    { 0x0001000000000000ull, 4u,        0, "above the 48-bit input address range" },
  };
  CSF_U32 i;

  Section("KMD-HW-IRQ mcu read range");
  for (i = 0; i < sizeof(T) / sizeof(T[0]); i++) {
    Check(McuPtReadRangeOk(T[i].Va, T[i].Len) == T[i].Want, "va 0x%016llx length %u: %s（期望 %d）",
          (unsigned long long)T[i].Va, T[i].Len, T[i].What, T[i].Want);
  }
}

// =====================================================================================================================
// H3d 启动时残留状态恢复的复位后核对（startleft.h RkgStartLeftCheck；device.c GpuLeftoverCheckLocked 用同一份）
// =====================================================================================================================
void
TestStartLeft (void)
{
  static const struct {
    CSF_U32     Mcu;
    CSF_U32     Gpu;
    CSF_U32     Want;
    const char *What;
  } Cases[] = {
    // 开发板实测：BROKEN 之后新上下文的启动，"power on: HwState ON (MCU_STATUS 0)" 与 "soft reset ... status 00000000"
    { 0u, 0x00000000u, RKG_START_LEFT_CLEAN, "board: MCU_STATUS 0, GPU_STATUS 00000000 after the soft reset" },
    // 开发板实测：MCU 启动失败的现场 "dump (mcu boot): MCU_STATUS=1 ... GPU_STATUS=00000001"（两项都不满足取 MCU 一项）
    { 1u, 0x00000001u, RKG_START_LEFT_MCU_NOT_DISABLED, "board: MCU_STATUS 1, GPU_STATUS 00000001 (mcu boot dump)" },
    { 0u, 0x00000001u, RKG_START_LEFT_GPU_ACTIVE, "MCU disabled, GPU_STATUS_ACTIVE set" },
    { 2u, 0x00000000u, RKG_START_LEFT_MCU_NOT_DISABLED, "MCU_STATUS HALT" },
    { 3u, 0x00000000u, RKG_START_LEFT_MCU_NOT_DISABLED, "MCU_STATUS FATAL" },
    // 只有 PWR_ACTIVE（bit1）：panthor 复位后不判这一位，只看 GPU_STATUS_ACTIVE（bit0）
    { 0u, 0x00000002u, RKG_START_LEFT_CLEAN, "only GPU_STATUS_PWR_ACTIVE (bit1)" },
    { 1u, 0x00000000u, RKG_START_LEFT_MCU_NOT_DISABLED, "MCU_STATUS ENABLED, GPU idle" },
    { 0xFFFFFFFFu, 0x00000000u, RKG_START_LEFT_MCU_NOT_DISABLED, "MCU_STATUS all ones (bus read failure)" },
    { 0u, 0xFFFFFFFEu, RKG_START_LEFT_CLEAN, "GPU_STATUS every bit except bit0" },
  };
  const char *Names[RKG_START_LEFT_COUNT];
  CSF_U32     i;
  CSF_U32     k;
  CSF_U32     Got;
  int         Ascii = 1;
  int         Distinct = 1;

  Section("KMD-LC-START start leftover check");
  Check(MCU_STATUS_DISABLED == 0u && GPU_STATUS_ACTIVE == 0x1u,
        "常量与 panthor 相同：MCU_STATUS_DISABLED 0（panthor_fw_regs.h），GPU_STATUS_ACTIVE BIT(0)（panthor_gpu_regs.h）");
  for (i = 0; i < (CSF_U32)(sizeof(Cases) / sizeof(Cases[0])); i++) {
    Got = RkgStartLeftCheck(Cases[i].Mcu, Cases[i].Gpu);
    Check(Got == Cases[i].Want, "%s：MCU_STATUS %u GPU_STATUS %08x -> %s，期望 %s", Cases[i].What, Cases[i].Mcu, Cases[i].Gpu,
          RkgStartLeftName(Got), RkgStartLeftName(Cases[i].Want));
  }
  for (i = 0; i < RKG_START_LEFT_COUNT; i++) {
    Names[i] = RkgStartLeftName(i);
    for (k = 0; Names[i][k] != 0; k++) {
      if ((unsigned char)Names[i][k] < 0x20u || (unsigned char)Names[i][k] > 0x7Eu) {
        Ascii = 0;
      }
    }
    Check(Names[i][0] != 0 && strcmp(Names[i], "?") != 0, "结论 %u 的名字串非空：'%s'", i, Names[i]);
    for (k = 0; k < i; k++) {
      if (strcmp(Names[i], Names[k]) == 0) {
        Distinct = 0;
      }
    }
  }
  Check(Ascii, "结论名字串全为可打印 ASCII");
  Check(Distinct, "结论名字串互不相同");
  Check(strcmp(RkgStartLeftName(RKG_START_LEFT_COUNT), "?") == 0, "越界的结论回 '?'");
}

// =====================================================================================================================
// KMD-MEM-VM vamap
// =====================================================================================================================
// 区间树的结构核对（只给自测用）：AVL 高度、平衡、父指针、InTree、有序且不重叠、个数；一致返回 1
static CSF_U32
VaCheckSub (const VA_NODE *N, const VA_NODE *Parent, CSF_U64 *Count, int *Ok)
{
  CSF_U32 L;
  CSF_U32 R;

  if (N == NULL) {
    return 0;
  }
  if (N->Parent != Parent || N->InTree != 1) {
    *Ok = 0;
  }
  L = VaCheckSub(N->Left, N, Count, Ok);
  R = VaCheckSub(N->Right, N, Count, Ok);
  if (N->Height != 1 + ((L > R) ? L : R) || L > R + 1 || R > L + 1) {
    *Ok = 0;
  }
  (*Count)++;
  return N->Height;
}

static int
VaTreeCheck (const VA_TREE *T)
{
  int            Ok = 1;
  CSF_U64        Count = 0;
  const VA_NODE *N;
  const VA_NODE *Prev = NULL;

  VaCheckSub(T->Root, NULL, &Count, &Ok);
  if (Count != T->Count) {
    Ok = 0;
  }
  for (N = VaTreeFirst(T); N != NULL; N = VaTreeNext(N)) {
    if (N->Size == 0 || (Prev != NULL && Prev->Start + Prev->Size > N->Start)) {
      Ok = 0;
    }
    Prev = N;
  }
  return Ok;
}

void
TestVamap (void)
{
  VA_TREE      T;
  CSF_U32      i;

  Section("KMD-MEM-VM vamap");

  // ---- 区间树：2000 个区间乱序插入，与暴力结果比对查找 ----
  {
    static VA_NODE  Nodes[2000];
    static CSF_U32  Order[2000];
    static int      In[2000];
    CSF_U32         Bad = 0;
    CSF_U32         Busy = 0;
    CSF_U32         Iter;

    VaTreeInit(&T);
    for (i = 0; i < 2000; i++) {
      Order[i] = i;
      Nodes[i].Start = (CSF_U64)i * 0x10000;
      Nodes[i].Size  = 0x1000 * (1 + Rand64() % 16);
    }
    for (i = 1999; i > 0; i--) {
      CSF_U32 j = (CSF_U32)(Rand64() % (i + 1));
      CSF_U32 t = Order[i];

      Order[i] = Order[j];
      Order[j] = t;
    }
    for (i = 0; i < 2000; i++) {
      Bad += VaTreeInsert(&T, &Nodes[Order[i]]) != VA_OK;
      In[Order[i]] = 1;
    }
    Check(Bad == 0 && T.Count == 2000 && VaTreeCheck(&T), "2000 个区间乱序插入：AVL 高度/平衡/父指针/有序一致");
    for (Iter = 0; Iter < 500; Iter++) {
      VA_NODE X;
      CSF_U32 k = (CSF_U32)(Rand64() % 2000);

      memset(&X, 0, sizeof(X));
      X.Start = Nodes[k].Start + Nodes[k].Size - 0x1000;
      X.Size  = 0x1000 + (Rand64() % 4) * 0x10000;
      Busy += VaTreeInsert(&T, &X) == VA_E_BUSY;
    }
    Check(Busy == 500 && T.Count == 2000, "500 次重叠插入全部 BUSY，树不变");
    {
      VA_NODE X;

      memset(&X, 0, sizeof(X));
      X.Start = 0x123456000ull;
      X.Size = 0;
      Check(VaTreeInsert(&T, &X) == VA_E_INVAL, "插入长度 0 → INVAL");
      X.Start = ~0ull - 0xFFF;
      X.Size = 0x2000;
      Check(VaTreeInsert(&T, &X) == VA_E_INVAL, "插入溢出 → INVAL");
    }
    // 随机删一半，再做查找比对
    for (Iter = 0; Iter < 1000; Iter++) {
      CSF_U32 k = (CSF_U32)(Rand64() % 2000);

      if (In[k]) {
        VaTreeRemove(&T, &Nodes[k]);
        In[k] = 0;
      }
    }
    Check(VaTreeCheck(&T), "随机删除后 AVL 仍一致（剩 %llu 个）", T.Count);
    Bad = 0;
    for (Iter = 0; Iter < 20000; Iter++) {
      CSF_U64  A = Rand64() % (2000ull * 0x10000 + 0x20000);
      CSF_U32  k = (CSF_U32)(A / 0x10000);
      VA_NODE *Want = (k < 2000 && In[k] && A - Nodes[k].Start < Nodes[k].Size) ? &Nodes[k] : NULL;

      if (VaTreeLookup(&T, A) != Want) {
        Bad++;
      }
    }
    Check(Bad == 0, "20000 次随机 Lookup 与暴力结果一致（不一致 %u）", Bad);
    Check(VaTreeLookup(&T, Nodes[1999].Start + 0x100000) == NULL, "末尾之后查不到");
    for (i = 0; i < 2000; i++) {
      if (In[i]) {
        VaTreeRemove(&T, &Nodes[i]);
      }
    }
    Check(T.Count == 0 && T.Root == NULL, "全部删除后树空");
  }

  // ---- 区间分配器 ----
  {
    VA_ALLOC A;
    VA_NODE  N[40];
    CSF_U32  Cnt = 0;

    memset(N, 0, sizeof(N));
    VaAllocInit(&A, RKGPU_MMAP_COOKIE_BASE, RKGPU_MMAP_COOKIE_LIMIT);
    Check(VaAllocTake(&A, &N[0], 0x1000, 0x1000) == VA_OK && N[0].Start == 0x10000 &&
          VaAllocTake(&A, &N[1], 0x1000, 0x1000) == VA_OK && N[1].Start == 0x11000 &&
          VaAllocTake(&A, &N[2], 0x3000, 0x1000) == VA_OK && N[2].Start == 0x12000, "cookie：顺序分配 0x10000/0x11000/0x12000");
    VaAllocRelease(&A, &N[1]);
    Check(VaAllocTake(&A, &N[3], 0x1000, 0x1000) == VA_OK && N[3].Start == 0x11000, "归还中间一块后首次适配复用 0x11000");
    Check(VaAllocTake(&A, &N[4], 0x2000, 0x1000) == VA_OK && N[4].Start == 0x15000, "放不进空隙的去末尾 0x15000");
    Check(VaAllocTake(&A, &N[5], 0x10000, 0x10000) == VA_OK && N[5].Start == 0x20000, "64 KiB 对齐 → 0x20000");
    Check(VaAllocTake(&A, &N[6], 0, 0x1000) == VA_E_INVAL && VaAllocTake(&A, &N[6], 0x1000, 3) == VA_E_INVAL &&
          VaAllocTake(&A, &N[6], 0x1000, 0) == VA_E_INVAL, "长度 0、对齐 3、对齐 0 → INVAL");

    VaAllocInit(&A, 0x1000, 0x5000);
    Check(VaAllocTake(&A, &N[10], 0x4000, 0x1000) == VA_OK && N[10].Start == 0x1000 &&
          VaAllocTake(&A, &N[11], 0x1000, 0x1000) == VA_E_NOSPACE, "小区 [0x1000,0x5000)：恰好占满，再要 → NOSPACE");
    VaAllocRelease(&A, &N[10]);
    Check(VaAllocTake(&A, &N[11], 0x5000, 0x1000) == VA_E_NOSPACE && VaAllocTake(&A, &N[11], 0x4000, 0x1000) == VA_OK &&
          N[11].Start == 0x1000, "比整区大 → NOSPACE；整区正好 → OK");

    VaAllocInit(&A, ~0ull - 0x2FFF, ~0ull);
    Check(VaAllocTake(&A, &N[12], 0x1000, 0x10000) == VA_E_NOSPACE &&
          VaAllocTake(&A, &N[12], 0x1000, 0x1000) == VA_OK && N[12].Start == ~0ull - 0x2FFF, "地址顶端：对齐上溢 → NOSPACE，不回绕");

    VaAllocInit(&A, 1ull << 47, 1ull << 48);          // 用户 VM 内核区
    Check(VaAllocTake(&A, &N[13], 0x2000, 0x1000) == VA_OK && N[13].Start == (1ull << 47) &&
          VaAllocTake(&A, &N[14], 0x200000, 0x200000) == VA_OK && N[14].Start == (1ull << 47) + 0x200000 &&
          VaAllocTake(&A, &N[15], 0x1000, 0x1000) == VA_OK && N[15].Start == (1ull << 47) + 0x2000,
          "内核区：8K → 2^47；2 MiB 按 2 MiB 对齐；之后 4K 填回前面的空隙");

    VaAllocInit(&A, 0x04200000, 0x08000000);         // MCU 内核窗口
    for (i = 0; i < 40; i++) {
      if (VaAllocTake(&A, &N[i], 0x200000, 0x1000) != VA_OK) {
        break;
      }
      Cnt++;
    }
    Check(Cnt == 31 && VaTreeCheck(&A.Used), "MCU 窗口 [0x04200000,0x08000000) 放下 31 个 2 MiB，第 32 个 NOSPACE");
  }
}

// =====================================================================================================================
// KMD-MEM-ALLOC surfdesc：RKG_SURF_PRIV 校验 + DXGI → D3DDDIFORMAT
// =====================================================================================================================
// 交叉断言用：AFBC 总长的另一份算式在 dispout_calc.c，原型取 dispout_calc.h 的原型段；
// run-core.ps1 的源文件清单里本来就编了 dispout_calc.c。

static RKG_SURF_PRIV
SurfGood (void)
{
  RKG_SURF_PRIV P;

  memset(&P, 0, sizeof(P));
  P.Magic = RKG_SURF_PRIV_MAGIC;
  P.Version = RKG_SURF_PRIV_VERSION;
  P.Width = 1920;
  P.Height = 1080;
  P.Pitch = 7680;
  P.Format = RKG_DXGI_B8G8R8A8_UNORM;
  P.MipLevels = P.ArraySize = P.SampleCount = 1;
  return P;
}

// 对 P 校验；期望 Want（1 合格 / 0 不合格）；不合格时 *Out 必须清零、Why 非空，合格时 Why 为空
static int
SurfCheck (RKG_SURF_PRIV P, uint64_t AllocSize, int Want, const char *What)
{
  RKG_SURF_DESC D;
  const char   *Why = "unset";
  int           Got = RkgSurfValidate(&P, AllocSize, &D, &Why);
  int           Ok = (Got == Want) && (Want ? Why == NULL : (Why != NULL && D.Width == 0 && D.Height == 0 && D.Format == 0 && D.Pitch == 0 && D.Layout == 0));

  Check(Ok, "校验 %s → %s%s%s", What, Got ? "合格" : "拒", Got ? "" : "：", Got ? "" : (Why != NULL ? Why : "(Why 为空)"));
  return Ok;
}

void
TestSurfdesc (void)
{
  RKG_SURF_PRIV P;
  RKG_SURF_DESC D;
  const char   *Why = NULL;
  uint32_t      Bpp;
  uint32_t      Dxgi;
  static const struct { uint32_t Dxgi, D3d, Bpp; } Map[] = {
    { 87, 21, 4 }, { 91, 21, 4 },                  // B8G8R8A8_UNORM / _SRGB → A8R8G8B8
    { 88, 22, 4 }, { 93, 22, 4 },                  // B8G8R8X8 → X8R8G8B8
    { 28, 32, 4 }, { 29, 32, 4 },                  // R8G8B8A8 → A8B8G8R8
    { 24, 31, 4 },                                 // R10G10B10A2 → A2B10G10R10
    { 85, 23, 2 }, { 86, 25, 2 },                  // B5G6R5 → R5G6B5、B5G5R5A1 → A1R5G5B5
    { 61, 50, 1 }, { 65, 28, 1 },                  // R8 → L8、A8 → A8
    { 11, 36, 8 }, { 10, 113, 8 }, { 2, 116, 16 }, // R16G16B16A16 UNORM / FLOAT、R32G32B32A32_FLOAT
  };
  int i;
  int AllMap = 1;

  Section("KMD-MEM-ALLOC surfdesc");
  for (i = 0; i < (int)(sizeof(Map) / sizeof(Map[0])); i++) {
    uint32_t D3d = RkgSurfDxgiToD3dddi(Map[i].Dxgi, &Bpp);

    if (D3d != Map[i].D3d || Bpp != Map[i].Bpp) {
      AllMap = 0;
      Check(0, "DXGI %u → D3DDDIFORMAT %u（每像素 %u B），实际 %u / %u B", Map[i].Dxgi, Map[i].D3d, Map[i].Bpp, D3d, Bpp);
    }
  }
  Check(AllMap, "DXGI → D3DDDIFORMAT：%d 个认得的格式（含 dwm 的 B8G8R8A8_UNORM = 87 → A8R8G8B8 = 21，每像素 4 B）", (int)(sizeof(Map) / sizeof(Map[0])));
  AllMap = 1;
  for (Dxgi = 0; Dxgi < 200; Dxgi++) {                       // 表里没有的 DXGI 值（含 TYPELESS / 压缩 / 深度格式）一律 0
    int InMap = 0;

    for (i = 0; i < (int)(sizeof(Map) / sizeof(Map[0])); i++) {
      InMap |= (Map[i].Dxgi == Dxgi);
    }
    if (!InMap && (RkgSurfDxgiToD3dddi(Dxgi, &Bpp) != 0 || Bpp != 0)) {
      AllMap = 0;
    }
  }
  Check(AllMap && RkgSurfDxgiToD3dddi(0xFFFFFFFFu, &Bpp) == 0 && Bpp == 0, "不认的格式回 0（DXGI 0..199 里表外的全部、0xFFFFFFFF；含 TYPELESS 27 / 90）");

  P = SurfGood();
  Check(RkgSurfValidate(&P, 8294400, &D, &Why) == 1 && Why == NULL && D.Width == 1920 && D.Height == 1080 && D.Format == 21 && D.Pitch == 7680,
        "第八轮的 dwm 共享表面（1920x1080 pitch 7680 B8G8R8A8，分配 8294400 B）→ 合格，描述 1920x1080 fmt 21 pitch 7680");
  P = SurfGood(); P.Width = 64; P.Height = 64; P.Pitch = 256;
  Check(RkgSurfValidate(&P, 16384, &D, &Why) == 1 && D.Width == 64 && D.Pitch == 256, "S8-20c 的 64x64 pitch 256 size 16384 → 合格");
  P = SurfGood(); SurfCheck(P, 8294400 - 1, 0, "pitch × height 比分配大 1 B");
  P = SurfGood(); SurfCheck(P, 0, 0, "分配大小 0");
  P = SurfGood(); P.Magic = 0x41474B52u; SurfCheck(P, 8294400, 0, "魔数 'RKGA'");
  P = SurfGood(); P.Version = 2; SurfCheck(P, 8294400, 0, "版本 2");
  P = SurfGood(); P.Flags = 1; SurfCheck(P, 8294400, 0, "Flags 非 0");
  P = SurfGood(); P.Reserved = 1; SurfCheck(P, 8294400, 0, "Reserved 非 0");
  P = SurfGood(); P.Width = 0; SurfCheck(P, 8294400, 0, "宽 0");
  P = SurfGood(); P.Height = 0; SurfCheck(P, 8294400, 0, "高 0");
  P = SurfGood(); P.Width = RKG_SURF_MAX_DIM + 1; SurfCheck(P, ~(uint64_t)0, 0, "宽 16385");
  P = SurfGood(); P.Height = RKG_SURF_MAX_DIM + 1; SurfCheck(P, ~(uint64_t)0, 0, "高 16385");
  P = SurfGood(); P.MipLevels = 2; SurfCheck(P, 8294400, 0, "2 级 mip");
  P = SurfGood(); P.MipLevels = 0; SurfCheck(P, 8294400, 0, "0 级 mip");
  P = SurfGood(); P.ArraySize = 2; SurfCheck(P, 8294400, 0, "2 个数组元素");
  P = SurfGood(); P.SampleCount = 4; SurfCheck(P, 8294400, 0, "4x MSAA");
  P = SurfGood(); P.Modifier = 1; SurfCheck(P, 8294400, 0, "非线性 Modifier");
  P = SurfGood(); P.Format = 90; SurfCheck(P, 8294400, 0, "格式 B8G8R8A8_TYPELESS");
  P = SurfGood(); P.Format = 0; SurfCheck(P, 8294400, 0, "格式 UNKNOWN(0)");
  P = SurfGood(); P.Pitch = 7679; SurfCheck(P, 8294400, 0, "pitch 比 宽 × 4 小 1 B");
  P = SurfGood(); P.Pitch = 0; SurfCheck(P, 8294400, 0, "pitch 0");
  P = SurfGood(); P.Width = RKG_SURF_MAX_DIM; P.Height = RKG_SURF_MAX_DIM; P.Pitch = RKG_SURF_MAX_PITCH + 256; P.Format = RKG_DXGI_R32G32B32A32_FLOAT;
  SurfCheck(P, ~(uint64_t)0, 0, "pitch 超上限（即使分配大小是 2^64 − 1）");
  P = SurfGood(); P.Width = RKG_SURF_MAX_DIM; P.Height = RKG_SURF_MAX_DIM; P.Pitch = RKG_SURF_MAX_PITCH; P.Format = RKG_DXGI_R32G32B32A32_FLOAT;
  SurfCheck(P, (uint64_t)RKG_SURF_MAX_PITCH * RKG_SURF_MAX_DIM, 1, "上限 16384x16384 每像素 16 B，分配刚好 4 GiB（64 位乘法不溢出）");
  P = SurfGood(); P.Width = RKG_SURF_MAX_DIM; P.Height = RKG_SURF_MAX_DIM; P.Pitch = RKG_SURF_MAX_PITCH; P.Format = RKG_DXGI_R32G32B32A32_FLOAT;
  SurfCheck(P, (uint64_t)RKG_SURF_MAX_PITCH * RKG_SURF_MAX_DIM - 1, 0, "同上，分配少 1 B");

  // 立体支也必须先过普通线性表面的宽/距核对：7679 × 1080 按 4 KiB 对齐后的 RightOffset 与 7680 × 1080
  // 相同，只靠立体布局核对会误收；上限同理不能靠分配大小掩盖。合格例的分层布局仍由 RkgS3dSurfCheck 核。
  P = SurfGood();
  P.Flags = RKG_SURF_PRIV_F_STEREO;
  P.ArraySize = 2;
  P.RightOffset = 8294400ull;
  SurfCheck(P, 2ull * 8294400ull, 1, "立体 1920x1080 pitch 7680 rightoffset 8294400，两个视图刚好放下");
  P.Pitch = 7679u;
  SurfCheck(P, 2ull * 8294400ull, 0, "立体 pitch 比 宽 × 4 小 1 B（RightOffset 对齐后相同也不能收）");
  P = SurfGood();
  P.Width = 64u; P.Height = 64u; P.Pitch = RKG_SURF_MAX_PITCH + 256u;
  P.Flags = RKG_SURF_PRIV_F_STEREO;
  P.ArraySize = 2;
  P.RightOffset = ((uint64_t)P.Pitch * P.Height + 4095ull) & ~4095ull;
  SurfCheck(P, 2ull * P.RightOffset, 0, "立体 pitch 超上限（即使两个视图都放得下）");

  // ---- AFBC 布局。AFBC 布局按 SDK 把
  // "未定 / 未指定"一类的取值各输入一遍：格式 0（UNKNOWN）、DRM_FORMAT_MOD_INVALID；其余取算例表七组尺寸 ----
  {
    static const struct {
      uint32_t W, H;
      uint64_t Pitch, Header, Offset, Total;
    } Dim[] = {
      { 1920u, 1080u, 7680ull,  130560ull, 130560ull, 8486400ull },
      { 3840u, 2160u, 15360ull, 518400ull, 518400ull, 33696000ull },
      { 2560u, 1440u, 10240ull, 230400ull, 230400ull, 14976000ull },
      { 1280u, 720u,  5120ull,  57600ull,  57600ull,  3744000ull },
      { 1366u, 768u,  5504ull,  66048ull,  66048ull,  4293120ull },
      { 17u,   17u,   128ull,   64ull,     128ull,     4224ull },
      { 16u,   16u,   64ull,    16ull,     128ull,     1152ull },
    };
    static const uint32_t AfbcFmt[] = { 87u, 88u, 28u, 29u, 91u, 93u, 24u };
    static const uint32_t NonAfbcFmt[] = { 85u, 86u, 61u, 65u, 11u, 10u, 2u };
    static const uint64_t BadMod[] = { 0x0800000000000071ull, 0x0800000000000091ull, 0x0800000000000151ull,
                                       0x0800000000000052ull, 0x00FFFFFFFFFFFFFFull };
    RKG_SURF_AFBC_SIZE S;
    RKG_SURF_DESC     A;
    int               AllOk = 1;   // 复用函数开头的 Why 与 i

    for (i = 0; i < (int)(sizeof(Dim) / sizeof(Dim[0])); i++) {
      RkgSurfAfbcSize(Dim[i].W, Dim[i].H, &S);
      if (S.Pitch != Dim[i].Pitch || S.HeaderSize != Dim[i].Header ||
          S.BodyOffset != Dim[i].Offset || S.Total != Dim[i].Total) {
        AllOk = 0;
        Check(0, "AFBC 尺寸 %ux%u：行距 %llu 头长 %llu 偏移 %llu 总长 %llu", Dim[i].W, Dim[i].H,
              S.Pitch, S.HeaderSize, S.BodyOffset, S.Total);
      }
    }
    Check(AllOk, "AFBC 尺寸纯函数：算例表七组尺寸逐值核对（含 17x17、16x16 头长向 128 B 对齐）");

    // 交叉断言：同一组尺寸下 surfdesc.h 的 RkgSurfAfbcSize 与 dispout_calc.c 的 RkgDispCalcAfbcTotal
    // 两份算式必须给同一个总长——改了一处忘了另一处会先在这里报错。
    AllOk = 1;
    for (i = 0; i < (int)(sizeof(Dim) / sizeof(Dim[0])); i++) {
      RkgSurfAfbcSize(Dim[i].W, Dim[i].H, &S);
      if (RkgDispCalcAfbcTotal(Dim[i].W, Dim[i].H) != S.Total) {
        AllOk = 0;
        Check(0, "AFBC total %ux%u: surfdesc %llu vs dispout_calc %llu", Dim[i].W, Dim[i].H,
              S.Total, RkgDispCalcAfbcTotal(Dim[i].W, Dim[i].H));
      }
    }
    Check(AllOk,
          "AFBC total: surfdesc RkgSurfAfbcSize and dispout_calc RkgDispCalcAfbcTotal agree on all seven sizes");

    AllOk = 1;
    for (i = 0; i < (int)(sizeof(Dim) / sizeof(Dim[0])); i++) {
      P = SurfGood();
      P.Modifier = RKG_SURF_MOD_AFBC;
      P.Width = Dim[i].W; P.Height = Dim[i].H; P.Pitch = (uint32_t)Dim[i].Pitch;
      AllOk &= (RkgSurfValidate(&P, Dim[i].Total, &A, &Why) == 1 && A.Layout == 1u &&
                A.Width == Dim[i].W && A.Height == Dim[i].H && A.Pitch == (uint32_t)Dim[i].Pitch);
    }
    Check(AllOk, "AFBC 核对：七组尺寸 × 修饰符 0x0800000000000051 × 行距 Wb×64 × 分配大小 = 总长 → 合格，布局 = AFBC");

    AllOk = 1;
    for (i = 0; i < (int)(sizeof(AfbcFmt) / sizeof(AfbcFmt[0])); i++) {
      P = SurfGood(); P.Format = AfbcFmt[i]; P.Modifier = RKG_SURF_MOD_AFBC;
      AllOk &= (RkgSurfValidate(&P, 8486400ull, &A, &Why) == 1 && A.Layout == 1u);
    }
    Check(AllOk, "AFBC 核对：七种 DXGI 格式（87 / 88 / 28 / 29 / 91 / 93 / 24）都按 AFBC 合格");
    for (i = 0; i < (int)(sizeof(NonAfbcFmt) / sizeof(NonAfbcFmt[0])); i++) {
      P = SurfGood(); P.Format = NonAfbcFmt[i]; P.Modifier = RKG_SURF_MOD_AFBC;
      SurfCheck(P, 8486400ull, 0, "AFBC + 转换表认得但不能按 AFBC 扫描的格式");
    }
    P = SurfGood(); P.Format = 0u; P.Modifier = RKG_SURF_MOD_AFBC;
    SurfCheck(P, 8486400ull, 0, "AFBC + 格式 UNKNOWN(0)");

    for (i = 0; i < (int)(sizeof(BadMod) / sizeof(BadMod[0])); i++) {
      P = SurfGood(); P.Modifier = BadMod[i];
      SurfCheck(P, 8486400ull, 0, "AFBC 变体修饰符（SPLIT / CBR / TILED / 32×8 / INVALID）");
    }
    P = SurfGood(); P.Modifier = RKG_SURF_MOD_LINEAR;
    Check(RkgSurfValidate(&P, 8294400ull, &A, &Why) == 1 && A.Layout == 0u,
          "线性修饰符 0：合格且布局 = 线性（起点逐项相同）");

    P = SurfGood(); P.Modifier = RKG_SURF_MOD_AFBC; P.Pitch = 7680u - 64u;
    SurfCheck(P, 8486400ull, 0, "AFBC 行距少 64 B");
    P = SurfGood(); P.Modifier = RKG_SURF_MOD_AFBC; P.Pitch = 7680u + 64u;
    SurfCheck(P, 8486400ull, 0, "AFBC 行距多 64 B");
    P = SurfGood(); P.Modifier = RKG_SURF_MOD_AFBC;
    SurfCheck(P, 8486400ull - 1u, 0, "AFBC 分配大小比总长少 1 B");
    P = SurfGood(); P.Modifier = RKG_SURF_MOD_AFBC;
    Check(RkgSurfValidate(&P, 8486912ull, &A, &Why) == 1 && A.Layout == 1u,
          "AFBC 分配大小按 4 KiB 取整（8 486 912 B）→ 合格，不要求与总长相等");
  }

  // ---- NV12 与 P010 共享表面的两平面布局。下表与 mesa d3d10umd 的 VideoFormat_test.cpp 的"共享 NV12 与 P010 布局"一组
  // 逐行相同：行距取 D3D 用户态驱动建资源时写进 RKG_SURF_PRIV.Pitch 的值（align(宽 × 每样本字节, 256)），两端各自算出的
  // 色度起点与总长必须一致（用户态的层大小另按 4 KiB 取整，等于本表的 Alloc）。带 BIND_DECODER 的 P010 另含紧凑区
  // （紧凑行距 align(ceil(宽 × 10 / 8), 256)，长 = 紧凑行距 × 对齐高 × 3 / 2）。开发板上还没有记下 NV12 与 P010 的
  // RKG_SURF_PRIV 原值（那条日志只有原因串），BindFlags 另按 SDK 把 0 与全 1 各输入一遍 ----
  {
    static const struct {
      uint32_t Fmt, W, H, Bind, Pitch, AlignedH;
      uint64_t Chroma, Compact, Total, Alloc;
    } Nv[] = {
      { 103u, 1920u, 1080u, 0x28u,  2048u, 1080u, 2211840ull, 0u, 3317760ull, 3317760ull },     // 浏览器共享的视频帧（着色器资源 + 渲染目标）
      { 103u, 1920u, 1080u, 0x208u, 2048u, 1088u, 2228224ull, 0u, 3342336ull, 3342336ull },     // 带 BIND_DECODER 的解码表面
      { 103u, 1280u, 720u,  0x28u,  1280u, 720u,  921600ull,  0u, 1382400ull, 1384448ull },
      { 103u, 3840u, 2160u, 0x200u, 3840u, 2176u, 8355840ull, 0u, 12533760ull, 12533760ull },
      { 103u, 64u,   64u,   0u,     256u,  64u,   16384ull,   0u, 24576ull,   24576ull },
      { 103u, 352u,  288u,  0x200u, 512u,  320u,  163840ull,  0u, 245760ull,  245760ull },
      { 103u, 640u,  360u,  0xFFFFFFFFu, 768u, 384u, 294912ull, 0u, 442368ull, 442368ull },    // BindFlags 全 1：含 BIND_DECODER
      { 104u, 1920u, 1080u, 0x28u,  3840u, 1080u, 4147200ull, 0u,    6220800ull,  6221824ull },  // 10 位视频帧（无紧凑区）
      { 104u, 1920u, 1080u, 0x208u, 3840u, 1088u, 4177920ull, 2560u, 10444800ull, 10444800ull }, // HEVC Main10 / AV1 10 位解码表面
      { 104u, 1280u, 720u,  0x28u,  2560u, 720u,  1843200ull, 0u,    2764800ull,  2764800ull },
      { 104u, 3840u, 2160u, 0x200u, 7680u, 2176u, 16711680ull, 4864u, 40943616ull, 40943616ull },
      { 104u, 64u,   64u,   0u,     256u,  64u,   16384ull,   0u,    24576ull,    24576ull },
      { 104u, 352u,  288u,  0x200u, 768u,  320u,  245760ull,  512u,  614400ull,   614400ull },
      { 104u, 640u,  360u,  0xFFFFFFFFu, 1280u, 384u, 491520ull, 1024u, 1327104ull, 1327104ull }, // BindFlags 全 1：含 BIND_DECODER
    };
    RKG_SURF_YUV_LAYOUT L;
    RKG_SURF_DESC       A;
    int                 AllOk = 1;

    for (i = 0; i < (int)(sizeof(Nv) / sizeof(Nv[0])); i++) {
      uint32_t WantFmt = (Nv[i].Fmt == RKG_DXGI_P010) ? RKG_D3DFMT_P010 : RKG_D3DFMT_NV12;

      RkgSurfYuvLayout(Nv[i].Fmt, Nv[i].W, Nv[i].H, Nv[i].Pitch, Nv[i].Bind, &L);
      P = SurfGood();
      P.Format = Nv[i].Fmt; P.Width = Nv[i].W; P.Height = Nv[i].H; P.Pitch = Nv[i].Pitch; P.BindFlags = Nv[i].Bind;
      if (L.AlignedHeight != Nv[i].AlignedH || L.ChromaOffset != Nv[i].Chroma || L.CompactPitch != Nv[i].Compact ||
          L.Total != Nv[i].Total || RkgSurfValidate(&P, Nv[i].Alloc, &A, &Why) != 1 || Why != NULL || A.Format != WantFmt ||
          A.Pitch != Nv[i].Pitch || A.ChromaOffset != Nv[i].Chroma || A.Layout != 0u || A.Width != Nv[i].W) {
        AllOk = 0;
        Check(0, "fmt %u %ux%u bind 0x%x pitch %u：对齐高 %u 色度 %llu 紧凑行距 %llu 总长 %llu", Nv[i].Fmt, Nv[i].W, Nv[i].H,
              Nv[i].Bind, Nv[i].Pitch, L.AlignedHeight, L.ChromaOffset, L.CompactPitch, L.Total);
      }
      P.Width = Nv[i].W;
      SurfCheck(P, Nv[i].Total - 1u, 0, "NV12 / P010 分配比总长少 1 B");
    }
    Check(AllOk, "NV12 与 P010 两平面布局：各七组尺寸（含 BIND_DECODER 的 64 行对齐、P010 解码表面的紧凑区与 BindFlags 全 1）"
          "色度起点、行距、总长与用户态同表一致，描述格式 = 'NV12' / 'P010' 四字符码");

    P = SurfGood(); P.Format = RKG_DXGI_NV12; P.Width = 1920u; P.Height = 1080u; P.Pitch = 2048u; P.BindFlags = 0x28u;
    P.Modifier = RKG_SURF_MOD_AFBC;
    SurfCheck(P, 3317760ull, 0, "NV12 + AFBC 修饰符");
    P.Modifier = RKG_SURF_MOD_LINEAR; P.Width = 1919u;
    SurfCheck(P, 3317760ull, 0, "NV12 宽为奇数");
    P.Width = 1920u; P.Height = 1079u;
    SurfCheck(P, 3317760ull, 0, "NV12 高为奇数");
    P.Height = 1080u; P.Pitch = 1918u;
    SurfCheck(P, 3317760ull, 0, "NV12 行距小于宽");
    P.Pitch = RKG_SURF_MAX_PITCH + 256u;
    SurfCheck(P, ~(uint64_t)0, 0, "NV12 行距超上限");
    // P010：行距要不小于宽 × 2；只收线性；带 BIND_DECODER 时分配要放得下紧凑区
    P = SurfGood(); P.Format = RKG_DXGI_P010; P.Width = 1920u; P.Height = 1080u; P.Pitch = 3584u; P.BindFlags = 0x28u;
    SurfCheck(P, 6221824ull, 0, "P010 行距小于宽 × 2");
    P.Pitch = 3840u; P.Modifier = RKG_SURF_MOD_AFBC;
    SurfCheck(P, 6221824ull, 0, "P010 + AFBC 修饰符");
    P.Modifier = RKG_SURF_MOD_LINEAR; P.BindFlags = 0x208u;
    SurfCheck(P, 6266880ull, 0, "P010 解码表面的分配只够两个平面、放不下紧凑区");
    P = SurfGood(); P.Format = RKG_DXGI_NV12; P.Width = 1920u; P.Height = 1080u; P.Pitch = 2048u; P.ArraySize = 4u;
    SurfCheck(P, 3317760ull * 4u, 0, "NV12 纹理数组（4 层）不描述");

    // YUY2（DXGI 107）：打包 4:2:2、单平面，色度与亮度交错。开发板上还没有出现过 YUY2 共享表面，取值按 D3D 用户态
    // 驱动的行距公式 align(宽 × 2, 256) = 3840 与被测分配 8 MiB 各输入一遍，另按 SDK 把"未定"一类（格式 0、修饰符
    // 全 1）在 H7 开头与 AFBC 一组输入过
    P = SurfGood(); P.Format = RKG_DXGI_YUY2; P.Width = 1920u; P.Height = 1080u; P.Pitch = 3840u;
    Check(RkgSurfValidate(&P, 8388608ull, &D, &Why) == 1 && Why == NULL && D.Format == RKG_D3DFMT_YUY2 &&
          D.ChromaOffset == 0u && D.Width == 1920u && D.Height == 1080u && D.Pitch == 3840u && D.Layout == 0u,
          "YUY2 1920x1080 pitch 3840、分配 8 MiB → 合格，描述格式 0x32595559、色度起点 0");
    Check(RkgSurfValidate(&P, 3840ull * 1080ull, &D, &Why) == 1, "YUY2 分配恰好等于 行距 × 高 → 合格");
    SurfCheck(P, 3840ull * 1080ull - 1ull, 0, "YUY2 分配比 行距 × 高 少 1 B");
    P.Width = 1919u;
    SurfCheck(P, 8388608ull, 0, "YUY2 宽为奇数（4:2:2 一个样本含一对像素）");
    P.Width = 1920u; P.Modifier = RKG_SURF_MOD_AFBC;
    SurfCheck(P, 8486400ull, 0, "YUY2 + AFBC 修饰符");
    P.Modifier = RKG_SURF_MOD_LINEAR; P.Pitch = 3838u;
    SurfCheck(P, 8388608ull, 0, "YUY2 行距小于宽 × 2");
    P.Pitch = RKG_SURF_MAX_PITCH + 2u;
    SurfCheck(P, ~(uint64_t)0, 0, "YUY2 行距超上限");
    P.Pitch = 3840u; P.ArraySize = 2u;
    SurfCheck(P, 8388608ull * 2u, 0, "YUY2 纹理数组（2 层）不描述");
  }
}

// =====================================================================================================================
// KMD-DIAG-DESC allocacct
//   process_alloc 的建 / 毁记到建分配时记下的归属进程，开 / 关记本次调用（hDevice）的进程。板上的
//   kmtprobe alloc：适配器计数 4/4 平、DDI 调用 4 次，本进程 proc_created=4、proc_destroyed=0——销毁分配不在发起进程
//   的上下文里执行。这里用共享头的同一份判定
//   （RkgpuAllocAcctCharges）模拟 alloc.c 的簿记（RKG_ALLOC.Owner / RKG_PROCESS 四项），回放三种情形：同进程建毁
//   平衡、归属进程先退出、共享分配跨进程开闭。OwnerVm 只影响对象生命周期，模拟里不出现。
// =====================================================================================================================
typedef struct _ACCT_PROC {
  uint32_t Created;                  // 模拟 RKG_PROCESS.AllocCreated / AllocDestroyed / AllocOpened / AllocClosed
  uint32_t Destroyed;
  uint32_t Opened;
  uint32_t Closed;
  uint32_t Live;                     // 1 = Magic 还是 RKG_PROCESS_MAGIC（没 DestroyProcess）
} ACCT_PROC;

typedef struct _ACCT_ALLOC {
  ACCT_PROC *Owner;                  // 模拟 RKG_ALLOC.Owner；NULL = 建分配时没定位到进程
} ACCT_ALLOC;

// 建分配：记归属，计数按本次调用定位到的进程
static void
AcctCreate (ACCT_ALLOC *A, ACCT_PROC *Proc)
{
  A->Owner = Proc;
  if (RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_CREATED, 0u, 0u, (Proc != NULL) ? 1u : 0u) != 0u) {
    Proc->Created++;
  }
}

// 销毁分配：计数按归属进程。板上销毁时当前进程不是发起进程，所以 CallerRecorded 一律传 0
static void
AcctDestroy (ACCT_ALLOC *A)
{
  ACCT_PROC *P = A->Owner;

  if (RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_DESTROYED, (P != NULL) ? 1u : 0u, (P != NULL && P->Live) ? 1u : 0u, 0u) != 0u) {
    P->Destroyed++;
  }
}

// 打开 / 关闭共享分配：计数按本次 hDevice 的进程，不看归属
static void
AcctOpen (ACCT_ALLOC *A, ACCT_PROC *Caller)
{
  if (RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_OPENED, (A->Owner != NULL) ? 1u : 0u, 0u, (Caller != NULL) ? 1u : 0u) != 0u) {
    Caller->Opened++;
  }
}

static void
AcctClose (ACCT_ALLOC *A, ACCT_PROC *Caller)
{
  if (RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_CLOSED, (A->Owner != NULL) ? 1u : 0u, 0u, (Caller != NULL) ? 1u : 0u) != 0u) {
    Caller->Closed++;
  }
}

void
TestAllocAcct (void)
{
  ACCT_PROC   P, Gone, None, Creator, Sharer;
  ACCT_ALLOC  A[4];
  int         i;

  Section("KMD-DIAG-DESC allocacct");

  // 判定表：销毁只看归属进程，不看本次调用能定位到谁
  Check(RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_CREATED, 0u, 0u, 1u) == 1u, "建分配且本次定位到进程 → 计");
  Check(RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_CREATED, 0u, 0u, 0u) == 0u, "建分配但没定位到进程 → 不计");
  Check(RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_DESTROYED, 1u, 1u, 0u) == 1u,
        "销毁：归属进程记到且还活着 → 计，即使当前进程查不到发起者（板上这一条）");
  Check(RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_DESTROYED, 1u, 0u, 1u) == 0u, "销毁：归属进程已 DestroyProcess → 不计");
  Check(RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_DESTROYED, 0u, 0u, 1u) == 0u, "销毁：建分配时没记到归属 → 不计");
  Check(RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_OPENED, 0u, 0u, 1u) == 1u &&
        RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_CLOSED, 1u, 0u, 1u) == 1u,
        "开 / 关共享分配 → 按本次调用的进程计（归属进程的生死不参与）");
  Check(RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_OPENED, 0u, 0u, 0u) == 0u, "开分配但没定位到进程 → 不计");

  // 1. 板上那 4 个分配：建毁都平衡。销毁时当前进程查不到发起者（CallerRecorded = 0），仍记到建时的归属进程
  memset(&P, 0, sizeof(P));
  P.Live = 1u;
  for (i = 0; i < 4; i++) {
    AcctCreate(&A[i], &P);
  }
  Check(P.Created == 4u, "同进程建 4 个：proc_created = 4（板上 1-t4b-off.txt 的 proc_created=4）");
  for (i = 0; i < 4; i++) {
    AcctDestroy(&A[i]);
  }
  Check(P.Destroyed == 4u, "销毁记到归属进程：proc_destroyed = 4（改前是 0）");
  Check(P.Created == P.Destroyed, "同进程建毁平衡：proc_created == proc_destroyed（kmtprobe step=objects 的判据）");

  // 2. 归属进程先退出：系统先 DestroyProcess，再统一销毁分配。不记，也不读已释放的对象
  memset(&Gone, 0, sizeof(Gone));
  Gone.Live = 1u;
  AcctCreate(&A[0], &Gone);
  Gone.Live = 0u;
  AcctDestroy(&A[0]);
  Check(Gone.Created == 1u && Gone.Destroyed == 0u, "归属进程已退出：销毁不计（created=1、destroyed=0，不是漏记）");
  Check(RkgpuAllocAcctCharges(RKGPU_ALLOC_ACCT_DESTROYED, 1u, 0u, 0u) == 0u, "同一判定在归属进程已死、当前也查不到时仍为 0");

  // 3. 建分配时没定位到进程：Owner 为空，建毁都不计
  memset(&None, 0, sizeof(None));
  AcctCreate(&A[0], NULL);
  AcctDestroy(&A[0]);
  Check(A[0].Owner == NULL && None.Created == 0u && None.Destroyed == 0u, "没记到归属进程：建毁都不计，销毁不访问空对象");

  // 4. 共享分配跨进程：创建者建、另一个进程打开和关闭。开 / 关记打开方，销毁仍记创建者
  memset(&Creator, 0, sizeof(Creator));
  memset(&Sharer, 0, sizeof(Sharer));
  Creator.Live = 1u;
  Sharer.Live = 1u;
  AcctCreate(&A[0], &Creator);
  AcctOpen(&A[0], &Sharer);
  AcctClose(&A[0], &Sharer);
  AcctDestroy(&A[0]);
  Check(Sharer.Opened == 1u && Sharer.Closed == 1u, "共享分配由 P2 打开 / 关闭：记到 P2（opened=1、closed=1）");
  Check(Creator.Opened == 0u && Creator.Closed == 0u, "创建者 P1 不记开 / 关（板上 proc_opened == proc_closed == 4 是打开方自己的平衡）");
  Check(Creator.Created == 1u && Creator.Destroyed == 1u && Sharer.Created == 0u && Sharer.Destroyed == 0u,
        "共享分配的建 / 毁只记创建者 P1，打开方 P2 的建毁不动");
}

// =====================================================================================================================
// KMD-MEM-PT resvlink（页表预留区接回）
//   vkswap：同一进程先建 D3D11 设备再销毁，VidMm 逐级把 level-1、level-2、level-3 项置无效（Level 2
//   接回、Level 3 脱链），随后新建 Vulkan 设备时复用同一张 level-2 表页（pa 52c00c000）重建。页里还留着上次改写的 KMD
//   level-1 指针，旧判定按"原值相同 = 记录重放"早退，链接位一直是 0，组 4115 绑不上，约 2.2 s 后 TDR
//   这里按板上顺序回放
//   RkgResvLinkDecide（paging.c 的 RkgPgExecUpdate 用同一份），模拟那张 level-2 表页的第 0 项和 128 个链接位。
//   逐项看 DXGK_PTE.Valid 的扫描在 paging.c 里（DXGK_PTE 是内核头的类型），这里直接给出"盖住 / 写成无效"的结论。
// =====================================================================================================================
#define HT_RL_RESV_START   0x200000ull       // 预留区 [0x200000, 0x10200000)
#define HT_RL_RESV_SIZE    0x10000000ull
#define HT_RL_KMD_L1       (0x3ull | 0x2fb1d2000ull)   // KMD level-1 表 pa 0x2fb1d2000，表描述符 = 0x3 | PA
#define HT_RL_VIDMM_L1     (0x3ull | 0x52c00e000ull)   // upd#4111 pte[0] raw 52c00e（VidMm 的 level-1 表）

typedef struct _HT_RL_PROC {
  uint64_t L2Entry0;                 // level-2 表页 pa 52c00c000 的第 0 项（预留区所在项）
  uint32_t Linked;                   // 已链接的叶表张数（模拟 LinkedMask；只出现全置与全清）
  uint32_t Relinks;                  // resv_relink_l2
  uint32_t Unlinks;                  // resv_unlink
  uint32_t OldRule;                  // 1 = 旧判定：原值相同一律视为重放
} HT_RL_PROC;

// 执行一条覆盖预留区所在项的 Level 2 / 3 记录。Invalid = 该项写成无效；有效时 L2 项写成 ValidDesc
static RKG_RESV_LINK_ACT
HtRlExec (HT_RL_PROC *S, uint32_t Level, uint32_t Invalid, uint64_t ValidDesc)
{
  RKG_RESV_LINK_IN  In;
  RKG_RESV_LINK_ACT Act;

  memset(&In, 0, sizeof(In));
  In.Level = Level;
  In.Covered = 1u;
  In.Invalid = Invalid;
  In.HasLeaves = 1u;
  In.HasKmdL1 = 1u;
  In.OldIsKmdL1 = (Level == 2u && Invalid && S->L2Entry0 == HT_RL_KMD_L1) ? 1u : 0u;
  In.LinkedAll = (S->Linked == 128u) ? 1u : 0u;
  In.LinkedAny = (S->Linked != 0u) ? 1u : 0u;
  Act = RkgResvLinkDecide(&In);
  if (S->OldRule && In.OldIsKmdL1 && RkgResvLinkIsRelink(Act)) {
    Act = RKG_RL_RELINK_REPLAY;      // 旧判定：paging.c 只比较原值
  }
  if (RkgResvLinkIsRelink(Act)) {
    S->L2Entry0 = HT_RL_KMD_L1;
  } else if (Level == 2u) {
    S->L2Entry0 = Invalid ? 0u : ValidDesc;
  }
  switch (Act) {
  case RKG_RL_RELINK:
  case RKG_RL_RELINK_REUSED:
    S->Linked = 128u;
    S->Relinks++;
    break;
  case RKG_RL_UNLINK:
    S->Linked = 0u;
    S->Unlinks++;
    break;
  default:
    break;
  }
  return Act;
}

// 回放该进程从建表到重建的全部上级表更新（只取覆盖预留区所在项的 Level 2 / 3 记录；Level 1 的改写直接置位）
static void
HtRlReplay (HT_RL_PROC *S, RKG_RESV_LINK_ACT Act[6])
{
  uint32_t OldRule = S->OldRule;

  memset(S, 0, sizeof(*S));
  S->OldRule = OldRule;
  S->Linked = 128u;                                         // 板上原文：128 个槽全部链接（linked 128/128）
  Act[0] = HtRlExec(S, 2u, 0u, HT_RL_VIDMM_L1);              // upd#4111 lvl 2 idx 0 n 512，pte[0] valid
  Act[1] = HtRlExec(S, 3u, 0u, 0u);                          // upd#4112 lvl 3 idx 0 n 512，pte[0] valid
  Act[2] = HtRlExec(S, 2u, 1u, 0u);                          // upd#4148 lvl 2 idx 0 n 1，pte[0] valid 0
  Act[3] = HtRlExec(S, 3u, 1u, 0u);                          // upd#4149 lvl 3 idx 0 n 1，pte[0] valid 0
  Act[4] = HtRlExec(S, 2u, 1u, 0u);                          // upd#4153 lvl 2 idx 0 n 512 init 1，同一表页，pte[0] valid 0
  Act[5] = HtRlExec(S, 3u, 0u, 0u);                          // upd#4154 lvl 3 idx 0 n 512 init 1，pte[0] valid
}

// =====================================================================================================================
// KMD-MEM-PT cohflush（header-only pgcoh.h）：诊断开关 CohFlushOnMap 打开时，UPDATE_PAGE_TABLE 记录里哪些项指向的页要在
//   写表之前清理 CPU 缓存。入选的只有叶级（Level 0）、有效、非 REPEAT 的项；上级表项、无效项与 REPEAT 记录的项不入选。
//   开发板实测输入（Zink 缺省模式一次运行的内核日志）：
//     upd#40588 lvl 0 n 16 rep 0，pte[480] flags 11 valid 1 seg 0 → 入选（GPU 分配的数据页）；
//     upd#26425 lvl 1 n 32 rep 0，pte[479] flags 1 valid 1 seg 0 → 不入选（指向叶表页）；
//     upd#26383 lvl 0 n 1 rep 1，pte[510] flags 0 valid 0 → 不入选（REPEAT 的无效填充）；
//     upd#26384 lvl 0 n 1 rep 0，pte[510] flags 11 valid 1 seg 0 → 入选（叶级有效项）。
//   设想值：叶级、非 REPEAT 的无效项不入选（日志里没有这种组合）。
// =====================================================================================================================
void
TestPgCohFlushPick (void)
{
  uint32_t Level;

  Section("KMD-MEM-PT cohflush");

  Check(RkgPgCohFlushPick(0u, 1u, 0u) == 1u, "[board] upd#40588 lvl 0 rep 0 pte valid 1 -> flushed before the entry is written");
  Check(RkgPgCohFlushPick(1u, 1u, 0u) == 0u, "[board] upd#26425 lvl 1 rep 0 pte valid 1 -> not flushed (points at a leaf table)");
  Check(RkgPgCohFlushPick(0u, 0u, 1u) == 0u, "[board] upd#26383 lvl 0 rep 1 pte valid 0 -> not flushed (REPEAT fill)");
  Check(RkgPgCohFlushPick(0u, 1u, 0u) == 1u, "[board] upd#26384 lvl 0 rep 0 pte valid 1 -> flushed before the entry is written");
  Check(RkgPgCohFlushPick(0u, 0u, 0u) == 0u, "lvl 0 rep 0 pte valid 0 -> not flushed (invalid entry)");
  Check(RkgPgCohFlushPick(0u, 1u, 1u) == 0u, "lvl 0 rep 1 pte valid 1 -> not flushed (one entry repeated over the range)");
  for (Level = 1u; Level < 4u; Level++) {
    Check(RkgPgCohFlushPick(Level, 1u, 0u) == 0u && RkgPgCohFlushPick(Level, 0u, 0u) == 0u,
          "lvl %u -> never flushed (upper-level entries point at page tables)", Level);
  }
}

void
TestResvLink (void)
{
  HT_RL_PROC        S;
  RKG_RESV_LINK_ACT Act[6];
  RKG_RESV_LINK_IN  In;
  uint32_t          F;
  uint32_t          L;

  Section("KMD-MEM-PT resvlink");

  // 下标：板上预留区 [200000, 10200000) 在 Level 2、3 都落在第 0 项，在 Level 1 是第 1～128 项
  RkgResvLinkIdx(2u, HT_RL_RESV_START, HT_RL_RESV_SIZE, &F, &L);
  Check(F == 0u && L == 0u, "板上预留区：Level 2 下标 %u..%u（日志里 upd#4148 / #4153 的 idx 0）", F, L);
  RkgResvLinkIdx(3u, HT_RL_RESV_START, HT_RL_RESV_SIZE, &F, &L);
  Check(F == 0u && L == 0u, "板上预留区：Level 3 下标 %u..%u（upd#4149 / #4154 的 idx 0）", F, L);
  RkgResvLinkIdx(1u, HT_RL_RESV_START, HT_RL_RESV_SIZE, &F, &L);
  Check(F == 1u && L == 128u, "板上预留区：Level 1 下标 %u..%u（128 项，upd#4147 的 idx 0 不在其中）", F, L);
  RkgResvLinkIdx(2u, 0x3FF00000ull, HT_RL_RESV_SIZE, &F, &L);
  Check(F == 0u && L == 1u, "设想：预留区跨 1 GiB 边界 → Level 2 下标 %u..%u（两项）", F, L);

  // 记录写的是不是覆盖预留区的那张表：下标按 9 位取模，每 512 GiB 各有一张 level-2 表，第 0 项下标相同
  Check(RkgResvLinkSameTable(2u, 0ull, HT_RL_RESV_START) == 1u &&
        RkgResvLinkSameTable(2u, 0x40000000ull, HT_RL_RESV_START) == 1u &&
        RkgResvLinkSameTable(2u, 0x7FFFFFF000ull, HT_RL_RESV_START) == 1u,
        "第一个 512 GiB 的 level-2 表（va 0、表内第 1 项 0x40000000、末页 0x7FFFFFF000）→ 覆盖板上预留区，照常判定");
  Check(RkgResvLinkSameTable(2u, 0x8000000000ull, HT_RL_RESV_START) == 0u &&
        RkgResvLinkSameTable(2u, 0x8000200000ull, HT_RL_RESV_START) == 0u &&
        RkgResvLinkSameTable(2u, 0x7F8000000000ull, HT_RL_RESV_START) == 0u,
        "设想：512 GiB、512 GiB + 2 MiB、用户地址上限前最后一张 level-2 表 → 不覆盖预留区，第 0 项置无效也不接回");
  Check(RkgResvLinkSameTable(3u, 0ull, HT_RL_RESV_START) == 1u &&
        RkgResvLinkSameTable(3u, 0x8000000000ull, HT_RL_RESV_START) == 1u &&
        RkgResvLinkSameTable(3u, 0xFFFFFFFFF000ull, HT_RL_RESV_START) == 1u,
        "根表（Level 3）只有一张：48 位以内任何地址都是同一张");
  Check(RkgResvLinkSameTable(2u, 0x8000000000ull, 0x8000200000ull) == 1u &&
        RkgResvLinkSameTable(2u, 0ull, 0x8000200000ull) == 0u,
        "设想：预留区落在第二个 512 GiB → 只有那一张 level-2 表算，第一张不算");

  // 开发板顺序
  memset(&S, 0, sizeof(S));
  HtRlReplay(&S, Act);
  Check(Act[0] == RKG_RL_NONE && Act[1] == RKG_RL_NONE, "建表：Level 2 / 3 写成有效且已链接 → 不动");
  Check(Act[2] == RKG_RL_RELINK, "销毁：Level 2 项置无效 → 接回 KMD level-1（原文 :4406 relink l2 #11）");
  Check(Act[3] == RKG_RL_UNLINK, "销毁：Level 3 项置无效 → 脱链（原文 :4409 unlink、:4410 0/128）");
  Check(Act[4] == RKG_RL_RELINK_REUSED,
        "重建：复用的 level-2 表页里仍是 KMD level-1 指针、链接位 0 → 按复用接回，不当记录重放（原文 :4472 的早退）");
  Check(Act[5] == RKG_RL_NONE, "重建：Level 3 写成有效时已链接 → 不再告警");
  Check(S.Linked == 128u && S.L2Entry0 == HT_RL_KMD_L1, "重建完：128/128 已链接、level-2 第 0 项指向 KMD level-1 → K2 能绑组 4115");
  Check(S.Relinks == 2u && S.Unlinks == 1u, "计数：resv_relink_l2 +%u（销毁 1 次 + 重建 1 次），resv_unlink +%u", S.Relinks, S.Unlinks);

  // 同一顺序按旧判定：链接位停在 0，Level 3 重建时报"根表重建但未链上"
  memset(&S, 0, sizeof(S));
  S.OldRule = 1u;
  HtRlReplay(&S, Act);
  Check(Act[4] == RKG_RL_RELINK_REPLAY && S.Linked == 0u, "修复前的判定：重建的 Level 2 当重放，链接位停在 0（板上现象）");
  Check(Act[5] == RKG_RL_ROOT_UNLINKED, "修复前的判定：Level 3 写成有效而链接位 0 → 新增的 'W' 能看见");

  // 真正的记录重放：接回后同一条 Level 2 记录再执行一次，链接位全置 → 不计数
  memset(&S, 0, sizeof(S));
  S.Linked = 128u;
  S.L2Entry0 = HT_RL_VIDMM_L1;
  (void)HtRlExec(&S, 2u, 1u, 0u);
  Check(HtRlExec(&S, 2u, 1u, 0u) == RKG_RL_RELINK_REPLAY && S.Relinks == 1u && S.Linked == 128u,
        "记录重放：原值是 KMD level-1 且 128/128 → 不重复计数");

  // 单项判定：设想值与边界
  memset(&In, 0, sizeof(In));
  In.Level = 2u;
  In.Covered = 1u;
  In.Invalid = 1u;
  In.HasLeaves = 1u;
  In.HasKmdL1 = 1u;
  In.OldIsKmdL1 = 1u;
  In.LinkedAny = 1u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_RELINK_REUSED, "部分链接位（⑤ 清过一部分）+ 原值是 KMD level-1 → 全置并计数");
  In.OldIsKmdL1 = 0u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_RELINK, "部分链接位 + 原值不是 KMD level-1 → 首次接回");
  In.Evict = 1u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_NONE, "带 NotifyEviction → 不判（生成时已按 ⑤ 清位）");
  In.Evict = 0u;
  In.HasKmdL1 = 0u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_UNLINK, "没有 KMD level-1、Level 2 置无效、有链接位 → 脱链");
  In.LinkedAny = 0u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_UNLINK_NOOP, "没有 KMD level-1、链接位已全清 → 只记");
  In.Level = 3u;
  In.HasKmdL1 = 1u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_UNLINK_NOOP, "Level 3 置无效、链接位已全清（建表期全无效写入）→ 只记");
  In.Covered = 0u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_NONE, "没盖住预留区所在项（如 idx 3 n 1）→ 不判");
  In.Covered = 1u;
  In.Invalid = 0u;
  In.HasLeaves = 0u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_NONE, "Level 3 写成有效、没有 KMD 叶表 → 不告警");
  In.HasLeaves = 1u;
  In.LinkedAll = 1u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_NONE, "Level 3 写成有效、128/128 → 不动");
  In.LinkedAll = 0u;
  In.Level = 2u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_NONE, "Level 2 写成有效（指向 VidMm 的 level-1）、链接位不全 → 交给 Level 1 改写，不动");
  In.Invalid = 1u;
  In.Level = 1u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_NONE, "Level 1 → 不在这里判（④ 改写）");
  In.Level = 0u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_NONE, "Level 0 → 不判");
  In.Level = 4u;
  Check(RkgResvLinkDecide(&In) == RKG_RL_NONE, "Level 4（越界）→ 不判");
  Check(RkgResvLinkIsRelink(RKG_RL_RELINK) && RkgResvLinkIsRelink(RKG_RL_RELINK_REUSED) &&
        RkgResvLinkIsRelink(RKG_RL_RELINK_REPLAY) && !RkgResvLinkIsRelink(RKG_RL_UNLINK) &&
        !RkgResvLinkIsRelink(RKG_RL_UNLINK_NOOP) && !RkgResvLinkIsRelink(RKG_RL_ROOT_UNLINKED) &&
        !RkgResvLinkIsRelink(RKG_RL_NONE), "三种接回都改写该项，其余不改写");
}

// =====================================================================================================================
// H20b 预留区脱链与页错误时对在槽组的处理（resvlink.h 的 RkgResvGroupDecide；group.c 的 RkgGroupVmUnlinked 与
//   RkgGroupKillVm 用同一份）。
//   开发板实测（OpenCL 数学库两段，各一个单进程运行，进程退出时）：VidMm 依次把 level-1、level-2、level-3 的第 0 项置无效，
//   Level 3 脱链那一刻该进程的 VM 有 6 个组在 CSG 槽上；6 个组都是 ACTIVE、能跑（日志 "destroyed 0 timedout 0"），
//   没有在途作业（日志 "faulted fence 0, none in flight"），之后几毫秒才逐个 DestroyContext。第一段 VM 11 的组是
//   4119、4112、4118、4114、4120、4116，第二段 VM 13 的组是 4131、4128、4130、4132、4127、4133。旧判定把脱链当页错误，
//   每个组打一行 "W sched: group … on faulting VM …: FATAL_FAULT"。
// =====================================================================================================================
// Mapped：预留区此刻在硬件页表里可达（脱链处理排在写无效项之前时为 1，排在之后时为 0）
static RKG_RESV_GROUP_ACT
HtRgM (uint32_t Cause, uint32_t Active, uint32_t CanRun, uint32_t Wddm, uint32_t InFlight, uint32_t SuspendReq, uint32_t Mapped)
{
  RKG_RESV_GROUP_IN In;

  memset(&In, 0, sizeof(In));
  In.Cause = Cause;
  In.Active = Active;
  In.CanRun = CanRun;
  In.Wddm = Wddm;
  In.InFlight = InFlight;
  In.SuspendReq = SuspendReq;
  In.Mapped = Mapped;
  return RkgResvGroupDecide(&In);
}

// 预留区仍可达时的判定（脱链处理在写无效项之前调用）
static RKG_RESV_GROUP_ACT
HtRg (uint32_t Cause, uint32_t Active, uint32_t CanRun, uint32_t Wddm, uint32_t InFlight, uint32_t SuspendReq)
{
  return HtRgM(Cause, Active, CanRun, Wddm, InFlight, SuspendReq, 1u);
}

void
TestResvGroup (void)
{
  // 开发板实测：两段退出时脱链那一刻在槽的组（前 6 个 VM 11，后 6 个 VM 13）
  static const uint32_t Board[12] = { 4119u, 4112u, 4118u, 4114u, 4120u, 4116u, 4131u, 4128u, 4130u, 4132u, 4127u, 4133u };
  uint32_t Suspend = 0u;
  uint32_t Fatal = 0u;
  uint32_t OldFatal = 0u;
  uint32_t i;

  Section("KMD-MEM-PT resvlink groups");

  // 每个组的事实都是开发板实测值：ACTIVE、能跑、WDDM、在途 0、没有挂起请求
  for (i = 0; i < 12u; i++) {
    RKG_RESV_GROUP_ACT A = HtRg(RKG_RG_CAUSE_UNLINK, 1u, 1u, 1u, 0u, 0u);

    if (A == RKG_RG_SUSPEND) {
      Suspend++;
    } else {
      printf("    group %u: action %d\n", Board[i], (int)A);
    }
    if (A == RKG_RG_FATAL) {
      Fatal++;
    }
    // 旧判定：脱链按页错误处理，ACTIVE 的组一律判出错
    if (HtRg(RKG_RG_CAUSE_FAULT, 1u, 1u, 1u, 0u, 0u) == RKG_RG_FATAL) {
      OldFatal++;
    }
  }
  Check(Suspend == 12u && Fatal == 0u,
        "开发板实测退出：组 %u..%u（VM 11）与 %u..%u（VM 13）脱链时在途 0、预留区仍可达 → %u 个挂起离槽，判 FATAL_FAULT %u 个",
        Board[0], Board[5], Board[6], Board[11], Suspend, Fatal);
  Check(OldFatal == 12u, "旧判定（脱链当页错误）→ %u 个 FATAL_FAULT，与开发板上两段各 6 行一致", OldFatal);

  // 同样 12 个组，但判定发生在根表第 0 项已写成无效之后（预留区不可达）：挂起会让固件把 tiler 堆上下文写回不可达的
  // 预留区（开发板实测三次蓝屏的页错误地址都是堆上下文），所以一个都不能挂起，留在槽上等 DestroyContext 的 TERMINATE
  Suspend = 0u;
  for (i = 0; i < 12u; i++) {
    RKG_RESV_GROUP_ACT A = HtRgM(RKG_RG_CAUSE_UNLINK, 1u, 1u, 1u, 0u, 0u, 0u);

    if (A == RKG_RG_SUSPEND) {
      Suspend++;
    } else if (A != RKG_RG_KEEP_UNMAPPED) {
      printf("    group %u (unmapped): action %d\n", Board[i], (int)A);
    }
  }
  Check(Suspend == 0u, "同样 12 个组、预留区已不可达 → 挂起 %u 个（应为 0：全部 KEEP_UNMAPPED 留槽）", Suspend);
  Check(HtRgM(RKG_RG_CAUSE_UNLINK, 1u, 1u, 1u, 2u, 0u, 0u) == RKG_RG_KEEP_BUSY, "预留区不可达、在途 2 → 仍按在途作业留槽");
  Check(HtRgM(RKG_RG_CAUSE_UNLINK, 1u, 1u, 0u, 0u, 0u, 0u) == RKG_RG_KEEP_OTHER, "预留区不可达、非 WDDM 组 → 按非 WDDM 留槽");
  Check(HtRgM(RKG_RG_CAUSE_FAULT, 1u, 1u, 1u, 0u, 0u, 0u) == RKG_RG_FATAL, "预留区不可达时真页错误 → 仍判 FATAL_FAULT");
  Check(HtRgM(RKG_RG_CAUSE_UNLINK, 1u, 0u, 1u, 0u, 0u, 0u) == RKG_RG_NONE, "预留区不可达、组已不能跑 → 不处理");
  Check(HtRg(RKG_RG_CAUSE_FAULT, 0u, 1u, 1u, 0u, 0u) == RKG_RG_NONE,
        "挂起离槽后（不再是 ACTIVE、不在槽上）同一 VM 再报页错误 → 不碰这些组，随后 DestroyContext 按正常销毁收尾");

  // 撤映射后真的有页错误：组带着在途作业留槽，GPU 访问预留区 → MMU 报页错误 → 仍判出错
  Check(HtRg(RKG_RG_CAUSE_UNLINK, 1u, 1u, 1u, 2u, 0u) == RKG_RG_KEEP_BUSY, "脱链时在途 2 个作业 → 留在槽上，不抢先判出错");
  Check(HtRg(RKG_RG_CAUSE_FAULT, 1u, 1u, 1u, 2u, 0u) == RKG_RG_FATAL, "随后 MMU 报该 VM 页错误 → 判 FATAL_FAULT（页错误路径）");
  Check(HtRg(RKG_RG_CAUSE_FAULT, 1u, 1u, 1u, 0u, 0u) == RKG_RG_FATAL,
        "进程仍活着：脱链挂起后预留区重新链接、组重新绑槽，之后真页错误（在途 0 也一样）→ 判 FATAL_FAULT");

  // 设想值：脱链时不挂起的情形
  Check(HtRg(RKG_RG_CAUSE_UNLINK, 1u, 1u, 0u, 0u, 0u) == RKG_RG_KEEP_OTHER, "非 WDDM 组、在途 0 → 留槽（离槽后没有路径再绑回）");
  Check(HtRg(RKG_RG_CAUSE_UNLINK, 1u, 1u, 0u, 1u, 0u) == RKG_RG_KEEP_BUSY, "非 WDDM 组、在途 1 → 按在途作业留槽");
  Check(HtRg(RKG_RG_CAUSE_UNLINK, 1u, 1u, 1u, 0u, 1u) == RKG_RG_KEEP_OTHER,
        "系统挂起或中途抢占的 SUSPEND 在等确认 → 留槽，不重发 SUSPEND");
  Check(HtRg(RKG_RG_CAUSE_UNLINK, 1u, 1u, 1u, 3u, 1u) == RKG_RG_KEEP_BUSY, "挂起请求在等确认且在途 3 → 按在途作业留槽");

  // 设想值：不处理的情形
  Check(HtRg(RKG_RG_CAUSE_UNLINK, 0u, 0u, 1u, 0u, 0u) == RKG_RG_NONE, "脱链、组不是 ACTIVE（CREATED / SUSPENDED / TERMINATED）→ 不处理");
  Check(HtRg(RKG_RG_CAUSE_UNLINK, 1u, 0u, 1u, 0u, 0u) == RKG_RG_NONE,
        "脱链、组 ACTIVE 但已销毁 / 判死 / 判超时 → 不处理（由各自的收尾路径终止）");
  Check(HtRg(RKG_RG_CAUSE_UNLINK, 1u, 0u, 1u, 4u, 0u) == RKG_RG_NONE, "同上且在途 4 → 不处理");
  Check(HtRg(RKG_RG_CAUSE_FAULT, 1u, 0u, 1u, 0u, 0u) == RKG_RG_FATAL,
        "页错误、组 ACTIVE 但已不能跑 → 判 FATAL_FAULT（与改动前的页错误路径一样只看 ACTIVE）");
  Check(HtRg(RKG_RG_CAUSE_FAULT, 1u, 1u, 0u, 0u, 1u) == RKG_RG_FATAL, "页错误、非 WDDM 组、挂起请求在等 → 判 FATAL_FAULT");
  Check(HtRg(RKG_RG_CAUSE_FAULT, 0u, 1u, 1u, 5u, 0u) == RKG_RG_NONE, "页错误、组不是 ACTIVE → 不处理");
}

// =====================================================================================================================
// KMD-MEM-PT resvlink unlink order（resvlink.h 的 RkgResvUnlinkFirst 与 RkgResvGroupDecide；paging.c 的 RkgPgExecUpdate 按同一
//   顺序执行）：一条 Level 3 脱链记录执行时，脱链处理与写无效项谁先谁后，决定槽上空闲组挂起时固件的写回落不落在映射里。
//   开发板实测（硬件调度关，三份转储的页错误载荷）：
//     OpenCL 第一段  进程 pid 0x1BA0（vm 13，dxgk FFFFB589FC5DA0A0）  va 0x2110c0  fence 32902  PageFaultFlags 0x3  level 3
//     OpenCL 第二段  进程 pid 0x6D8 （vm 13，dxgk FFFFC20F185FCBF0）  va 0x211080  fence 11352  PageFaultFlags 0x3  level 3
//     装包重启设备   进程 pid 0x1E48（dxgk FFFFCA86BBB94200）          va 0x211000  fence 1738   PageFaultFlags 0x3  level 3
//   0x211000 是该 VM 的堆上下文池（日志 "heap: vm 13 pool created: contexts 211000 (128 x 64 B)"），0x211080、0x2110c0
//   是第 2、3 号堆的上下文；写访问、根级（level 3）翻译错误、没有在途作业（FENCE_INVALID）。旧顺序（先写无效项、后挂起）
//   在这里重现同一组地址的写入页错误。
// =====================================================================================================================
typedef struct _HT_UNLINK_GROUP {
  uint32_t Group;          // 组句柄（日志编号）
  uint64_t HeapCtx;        // 该组的 tiler 堆上下文 GPU 地址（挂起时固件写回这里）
} HT_UNLINK_GROUP;

typedef struct _HT_UNLINK_RESULT {
  uint32_t Suspended;      // 挂起离槽的组数
  uint32_t Faults;         // 写回时根表第 0 项已无效、MMU 报页错误的次数
  uint64_t FirstFaultVa;   // 第一个页错误的地址
} HT_UNLINK_RESULT;

// 按 RkgResvUnlinkFirst 的顺序回放一条 Level 3 脱链记录。Root0 是根表第 0 项（通向预留区）是否有效：脱链处理不排在
// 写表之前时，驱逐钩子运行时它已是无效；排在之前时，钩子跑完才写无效项（之后不再有写回，回放到此为止）。
static void
HtUnlinkReplay (const HT_UNLINK_GROUP *G, uint32_t Count, HT_UNLINK_RESULT *R)
{
  uint32_t Root0 = (RkgResvUnlinkFirst(RKG_RL_UNLINK) != 0u) ? 1u : 0u;
  uint32_t i;

  memset(R, 0, sizeof(*R));
  for (i = 0; i < Count; i++) {                      // 驱逐钩子：逐个在槽空闲组判定
    if (HtRgM(RKG_RG_CAUSE_UNLINK, 1u, 1u, 1u, 0u, 0u, Root0) != RKG_RG_SUSPEND) {
      continue;
    }
    R->Suspended++;
    if (Root0 == 0u && R->Faults++ == 0u) {          // 固件写回堆上下文：根级翻译错误
      R->FirstFaultVa = G[i].HeapCtx;
    }
  }
}

void
TestResvUnlinkOrder (void)
{
  // 开发板实测：三次蓝屏各自的出错组的堆上下文（另两个组按同一池的相邻堆补齐，模拟槽上不止一个空闲组）
  static const HT_UNLINK_GROUP Cl1[3] = { { 4118u, 0x2110c0ull }, { 4116u, 0x211040ull }, { 4120u, 0x211100ull } };
  static const HT_UNLINK_GROUP Cl2[2] = { { 4115u, 0x211080ull }, { 4117u, 0x2110c0ull } };
  static const HT_UNLINK_GROUP Rst[1] = { { 4100u, 0x211000ull } };
  HT_UNLINK_RESULT R;

  Section("KMD-MEM-PT resvlink unlink order");

  Check(RkgResvUnlinkFirst(RKG_RL_UNLINK) == 1u, "Level 3 脱链：清链接位与驱逐钩子排在写无效项之前");
  Check(RkgResvUnlinkFirst(RKG_RL_NONE) == 0u && RkgResvUnlinkFirst(RKG_RL_RELINK) == 0u &&
        RkgResvUnlinkFirst(RKG_RL_RELINK_REUSED) == 0u && RkgResvUnlinkFirst(RKG_RL_RELINK_REPLAY) == 0u &&
        RkgResvUnlinkFirst(RKG_RL_UNLINK_NOOP) == 0u && RkgResvUnlinkFirst(RKG_RL_ROOT_UNLINKED) == 0u,
        "其余六种判定没有写表前的动作（接回与只记都在写表之后处理）");

  HtUnlinkReplay(Cl1, 3u, &R);
  Check(R.Faults == 0u && R.Suspended == 3u,
        "OpenCL 第一段（开发板实测 va 0x2110c0）：3 个空闲组挂起 %u 个，写回页错误 %u 个（第一个 va %llx）", R.Suspended, R.Faults,
        (unsigned long long)R.FirstFaultVa);
  HtUnlinkReplay(Cl2, 2u, &R);
  Check(R.Faults == 0u && R.Suspended == 2u,
        "OpenCL 第二段（开发板实测 va 0x211080）：2 个空闲组挂起 %u 个，写回页错误 %u 个（第一个 va %llx）", R.Suspended, R.Faults,
        (unsigned long long)R.FirstFaultVa);
  HtUnlinkReplay(Rst, 1u, &R);
  Check(R.Faults == 0u && R.Suspended == 1u,
        "装包重启设备（开发板实测 va 0x211000）：1 个空闲组挂起 %u 个，写回页错误 %u 个（第一个 va %llx）", R.Suspended, R.Faults,
        (unsigned long long)R.FirstFaultVa);
  HtUnlinkReplay(Rst, 0u, &R);
  Check(R.Faults == 0u && R.Suspended == 0u, "槽上没有该 VM 的组 → 什么也不做");
}

// =====================================================================================================================
// KMD-MEM-PT resvlink swap gate（resvlink.h 的 RkgResvGroupDecide，原因 RKG_RG_CAUSE_SWAP；group.c 的空闲换出、时间片轮转与
//   按 VM 换出用同一个门）：调度器换出在槽组时要求该 VM 的预留区可达。
//   开发板实测（OpenCL 多上下文段，404.925～405.160 s 共 235 ms）：一个进程（vm 13，AS 7）的 8 个
//   WDDM 组 4115～4122 轮流在 CSG 2～7 这 6 个槽上空闲换出 28 次——每个组的提交轮到它时它往往刚被换出（换出挑最久
//   没有进展的空闲组，8 个组按固定次序轮流提交时挑中的正是下一个要用的组），于是同一批组在几十毫秒里被反复挂起。
//   这 28 次挂起都发生在预留区已链接时（绑槽行都带 "reservation linked"），固件写回落在映射里，没有页错误。
// =====================================================================================================================
void
TestResvSwapGate (void)
{
  // 开发板实测：28 次空闲换出里被挂起的组（按时间先后）与它们空出的 CSG 槽
  static const uint32_t Out[28] = { 4115u, 4119u, 4122u, 4120u, 4118u, 4116u, 4121u, 4117u, 4115u, 4119u, 4122u, 4120u, 4118u, 4116u,
                                    4121u, 4115u, 4122u, 4117u, 4120u, 4119u, 4118u, 4121u, 4116u, 4122u, 4115u, 4117u, 4120u, 4119u };
  static const uint32_t Csg[28] = { 5u, 2u, 4u, 7u, 6u, 3u, 5u, 2u, 7u, 4u, 6u, 3u, 5u, 2u, 4u, 6u, 3u, 7u, 5u, 2u, 4u, 3u, 6u, 7u, 5u, 4u, 2u, 3u };
  uint32_t Groups = 0u, Slots = 0u;
  uint32_t Linked = 0u, Unlinked = 0u;
  uint32_t i;

  Section("KMD-MEM-PT resvlink swap gate");

  for (i = 0; i < 28u; i++) {
    Groups |= 1u << (Out[i] - 4115u);
    Slots |= 1u << Csg[i];
    if (HtRgM(RKG_RG_CAUSE_SWAP, 1u, 1u, 1u, 0u, 0u, 1u) == RKG_RG_SUSPEND) {
      Linked++;
    }
    if (HtRgM(RKG_RG_CAUSE_SWAP, 1u, 1u, 1u, 0u, 0u, 0u) == RKG_RG_KEEP_UNMAPPED) {
      Unlinked++;
    }
  }
  Check(Groups == 0xFFu && Slots == 0xFCu, "开发板实测：28 次换出涉及 8 个组（掩码 %02x）、6 个槽（掩码 %02x）", Groups, Slots);
  Check(Linked == 28u, "预留区已链接（开发板上的 28 次）→ 允许换出 %u 次", Linked);
  Check(Unlinked == 28u, "同样 28 次换出请求落在脱链之后（预留区不可达）→ 一律不挂起、留槽 %u 次", Unlinked);
  Check(HtRgM(RKG_RG_CAUSE_SWAP, 1u, 1u, 1u, 3u, 0u, 1u) == RKG_RG_SUSPEND, "轮转换出忙组（在途 3、冻结）且预留区可达 → 允许");
  Check(HtRgM(RKG_RG_CAUSE_SWAP, 1u, 1u, 1u, 3u, 0u, 0u) == RKG_RG_KEEP_UNMAPPED, "轮转换出忙组但预留区不可达 → 不挂起");
  Check(HtRgM(RKG_RG_CAUSE_SWAP, 0u, 1u, 1u, 0u, 0u, 1u) == RKG_RG_NONE, "组不是 ACTIVE → 不处理");
  Check(HtRgM(RKG_RG_CAUSE_SWAP, 1u, 0u, 1u, 0u, 0u, 0u) == RKG_RG_NONE, "组已不能跑 → 不处理（由各自的收尾路径终止）");
}

// =====================================================================================================================
// KMD-MEM-PT dma page fault report（hwq.h / hwq_calc.c 的 RkgDmaFaultPlan；submit.c 的 RkgSchedReportFaults 用同一份）：软件调度下
//   DMA_PAGE_FAULTED 的标志位与发不发。系统判定按 dxgmms2 10.0.26100.9444 的反汇编写成 HtOsPageFaultVerdict：
//     VidSchiValidatePageFaultFlags：带 FATAL_HARDWARE_ERROR → 子类型 0xC；两个复位位同时带、或有未定义的位（≥ 0x100）→ 0xD；
//     VidSchDdiNotifyInterruptWorker：DMA_PAGE_FAULTED 带 FENCE_INVALID 就搬进 HWQUEUE_PAGE_FAULTED 的 DPC 记录（与是否开
//       硬件调度无关）；HWQUEUE_PAGE_FAULTED 落在没开硬件调度的节点上 → 0xD；
//     VidSchiProcessHwQueuePageFaultedDpc：FENCE_INVALID 而 HW_CONTEXT_VALID 与两个复位位都不带 → 0xD。
//   开发板实测（三份转储）：硬件调度关，驱动报 DMA_PAGE_FAULTED、PageFaultFlags 0x3（WRITE | FENCE_INVALID），系统在
//   VidSchiProcessHwQueuePageFaultedDpc 里以 0x119 / 0xD / 0x3 / FaultedProcessHandle / 故障地址蓝屏。
// =====================================================================================================================
#define HT_INT_DMA_PAGE_FAULTED     9u    // DXGK_INTERRUPT_DMA_PAGE_FAULTED [SDK: shared/d3dkmddi.h]
#define HT_INT_HWQUEUE_PAGE_FAULTED 12u   // DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED [SDK: shared/d3dkmddi.h]

// 回系统记录的 0x119 子类型；0 = 不记。HwSchNode：节点按硬件队列调度。只模拟与标志位有关的判定（fence 号的核对见 H61）。
static uint32_t
HtOsPageFaultVerdict (uint32_t Type, uint32_t Flags, uint32_t HwSchNode)
{
  if ((Flags & RKG_PF_FATAL_HARDWARE_ERROR) != 0u) {
    return 0xCu;
  }
  if ((Flags & (RKG_PF_ADAPTER_RESET_REQUIRED | RKG_PF_ENGINE_RESET_REQUIRED)) ==
      (RKG_PF_ADAPTER_RESET_REQUIRED | RKG_PF_ENGINE_RESET_REQUIRED) || Flags >= 0x100u) {
    return 0xDu;
  }
  if (Type == HT_INT_HWQUEUE_PAGE_FAULTED && HwSchNode == 0u) {
    return 0xDu;
  }
  if (Type == HT_INT_DMA_PAGE_FAULTED) {
    if (HwSchNode != 0u && (Flags & RKG_PF_FENCE_INVALID) == 0u) {
      return 0xDu;
    }
    if ((Flags & RKG_PF_FENCE_INVALID) == 0u) {
      return 0u;                                     // 按 DMA 包处理
    }
  }
  if ((Flags & RKG_PF_FENCE_INVALID) != 0u && (Flags & RKG_PF_HW_CONTEXT_VALID) == 0u &&
      (Flags & (RKG_PF_ADAPTER_RESET_REQUIRED | RKG_PF_ENGINE_RESET_REQUIRED)) == 0u) {
    return 0xDu;
  }
  return 0u;
}

void
TestDmaFaultReport (void)
{
  // 开发板实测：三次蓝屏的载荷（FaultedFenceId 是 FENCE_INVALID 时填的最后完成 fence）
  static const struct { uint32_t Fence; uint64_t Va; uint64_t Process; } Board[3] = {
    { 32902u, 0x2110c0ull, 0xFFFFB589FC5DA0A0ull },  // OpenCL 第一段
    { 11352u, 0x211080ull, 0xFFFFC20F185FCBF0ull },  // OpenCL 第二段
    { 1738u, 0x211000ull, 0xFFFFCA86BBB94200ull },   // 装包重启设备
  };
  RKG_DMA_FAULT_PLAN P;
  uint32_t           Fv, Wr, i;
  uint32_t           Bad = 0u;

  Section("KMD-MEM-PT dma page fault report");

  Check(RKG_PF_WRITE == 0x1u && RKG_PF_FENCE_INVALID == 0x2u && RKG_PF_ADAPTER_RESET_REQUIRED == 0x4u &&
        RKG_PF_ENGINE_RESET_REQUIRED == 0x8u && RKG_PF_FATAL_HARDWARE_ERROR == 0x10u && RKG_PF_HW_CONTEXT_VALID == 0x40u &&
        RKG_PF_PROCESS_HANDLE_VALID == 0x80u, "标志位与 SDK 同值（d3dkmdt.h:2309-2330）");
  Check(HtOsPageFaultVerdict(HT_INT_DMA_PAGE_FAULTED, 0x3u, 0u) == 0xDu,
        "开发板实测载荷 PageFaultFlags 0x3、硬件调度关 → 系统判 0x119 子类型 0xD（与转储 Arg1 0xd、Arg2 0x3 一致）");

  for (i = 0; i < 3u; i++) {
    RkgDmaFaultPlan(0u, 1u, &P);
    Check(P.Report == 0u && P.Flags == 0x3u,
          "开发板实测：fence %u（FENCE_INVALID）va %llx 写访问 process %llx → 不发通知（Report %u），日志写 flags 0x%x",
          Board[i].Fence, (unsigned long long)Board[i].Va, (unsigned long long)Board[i].Process, P.Report, P.Flags);
  }

  // 找到肇事作业：开发板实测的两种状态字（page-faults/platform.md：叶级读 7cd002c3、根级写 04c003c0）
  RkgDmaFaultPlan(1u, ((0x7cd002c3u >> 8) & 3u) == 3u ? 1u : 0u, &P);
  Check(P.Report == 1u && P.Flags == 0u && HtOsPageFaultVerdict(HT_INT_DMA_PAGE_FAULTED, P.Flags, 0u) == 0u,
        "开发板实测 status 7cd002c3（读）、找到肇事作业 → 报，flags 0x%x，系统不判", P.Flags);
  RkgDmaFaultPlan(1u, ((0x04c003c0u >> 8) & 3u) == 3u ? 1u : 0u, &P);
  Check(P.Report == 1u && P.Flags == RKG_PF_WRITE && HtOsPageFaultVerdict(HT_INT_DMA_PAGE_FAULTED, P.Flags, 0u) == 0u,
        "开发板实测 status 04c003c0（写）、找到肇事作业 → 报，flags 0x%x，系统不判", P.Flags);

  // 全部组合（含非 0 即真的 2）：发出去的载荷系统一律不判
  for (Fv = 0; Fv <= 2u; Fv++) {
    for (Wr = 0; Wr <= 2u; Wr++) {
      RkgDmaFaultPlan(Fv, Wr, &P);
      if (P.Report != (Fv != 0u ? 1u : 0u) || ((P.Flags & RKG_PF_WRITE) != 0u) != (Wr != 0u) ||
          (P.Report != 0u && HtOsPageFaultVerdict(HT_INT_DMA_PAGE_FAULTED, P.Flags, 0u) != 0u)) {
        Bad++;
        printf("    FenceValid %u Write %u: report %u flags 0x%x\n", Fv, Wr, P.Report, P.Flags);
      }
    }
  }
  Check(Bad == 0u, "FenceValid × Write 九种组合：找到作业才报、WRITE 跟访问类型、报出去的系统都不判（不符 %u 种）", Bad);
  Check(RkgDmaFaultPlan(1u, 1u, NULL) == 0u, "出参为空 → 回 0（不报）");

  // 为什么不换别的标志组合：进程句柄位不进判定；复位位能过判定但会让系统复位引擎或整卡
  Check(HtOsPageFaultVerdict(HT_INT_DMA_PAGE_FAULTED, RKG_PF_FENCE_INVALID | RKG_PF_PROCESS_HANDLE_VALID, 0u) == 0xDu,
        "FENCE_INVALID + PROCESS_HANDLE_VALID → 仍判 0xD（反汇编只测 0x40、0x4、0x8）");
  Check(HtOsPageFaultVerdict(HT_INT_DMA_PAGE_FAULTED, RKG_PF_FENCE_INVALID | RKG_PF_ENGINE_RESET_REQUIRED, 0u) == 0u &&
        HtOsPageFaultVerdict(HT_INT_DMA_PAGE_FAULTED, RKG_PF_FENCE_INVALID | RKG_PF_ADAPTER_RESET_REQUIRED, 0u) == 0u,
        "FENCE_INVALID + 任一复位位 → 不判，但系统随之复位引擎 / 整卡（不采用）");
  Check(HtOsPageFaultVerdict(HT_INT_HWQUEUE_PAGE_FAULTED, RKG_PF_FENCE_INVALID | RKG_PF_HW_CONTEXT_VALID, 0u) == 0xDu,
        "软件调度的节点收到 HWQUEUE_PAGE_FAULTED → 判 0xD（改报硬件队列的载荷也不行）");
  Check(HtOsPageFaultVerdict(HT_INT_DMA_PAGE_FAULTED, RKG_PF_WRITE | RKG_PF_FATAL_HARDWARE_ERROR, 0u) == 0xCu,
        "FATAL_HARDWARE_ERROR → 判 0xC（本驱动不置）");
}

// =====================================================================================================================
// KMD-MEM-ALLOC allocprio：建分配时给系统填的初始优先级。系统在 CreateVidMmAllocations 里查
//   DXGK_ALLOCATIONINFO.AllocationPriority，为 0 时记 triage 4309，文字是
//   "KMD should set a non-zero initial priority for allocations."。驱动按共享头的 RkgpuAllocPriority 取两档：
//   主表面（F_SCANOUT 或标准分配 SHAREDPRIMARYSURFACE）与可扫描的可显示候选 HIGH，其余 NORMAL。
//   三个入参由板上真实分配的 priv flags 与段选择推出：普通分配 priv flags 0、seg 1 sets r/w 1 e 0
// 主表面 priv flags 8、seg 2 sets r/w 2
// 或标准分配 priv flags 0、类型 1、seg 2
// 可显示 priv flags 20、seg 1 sets r/w 3
//   0x21 priv flags 21、seg 2 sets r/w 2。
//   三个入参的顺序与 alloc.c 一致：Primary、Displayable、Scanout（扫描段标记）。
// =====================================================================================================================
typedef struct _PRIO_ALLOC {
  uint32_t AllocationPriority;       // 模拟 DXGK_ALLOCATIONINFO.AllocationPriority
} PRIO_ALLOC;

void
TestAllocPriority (void)
{
  PRIO_ALLOC Plain;
  PRIO_ALLOC Primary;

  Section("KMD-MEM-ALLOC allocprio");

  // 两个模拟的分配记录：一个普通分配、一个主表面。驱动建分配时用同一个函数填这个字段
  memset(&Plain, 0xA5, sizeof(Plain));
  Plain.AllocationPriority = RkgpuAllocPriority(0u, 0u, 0u);
  memset(&Primary, 0xA5, sizeof(Primary));
  Primary.AllocationPriority = RkgpuAllocPriority(1u, 0u, 1u);

  Check(RKG_ALLOC_PRIORITY_NORMAL == 0x78000000u && RKG_ALLOC_PRIORITY_HIGH == 0xA0000000u,
        "两档的数值同 d3dukmdt.h 的 D3DDDI_ALLOCATIONPRIORITY_NORMAL / HIGH");
  Check(Plain.AllocationPriority == RKG_ALLOC_PRIORITY_NORMAL && Plain.AllocationPriority != 0u,
        "普通分配（priv flags 0、seg 1 sets r/w 1）-> NORMAL，不为 0");
  Check(Primary.AllocationPriority == RKG_ALLOC_PRIORITY_HIGH && Primary.AllocationPriority != 0u,
        "主表面（priv flags 8、seg 2 sets r/w 2）-> HIGH，不为 0");

  // 显示关时仍是主表面
  Check(RkgpuAllocPriority(1u, 0u, 0u) == RKG_ALLOC_PRIORITY_HIGH, "主表面（Scanout = 0）-> 仍 HIGH");
  // 标准分配 SHAREDPRIMARYSURFACE 在 alloc.c 里也归入 Primary（StdType == 1）；到这里与 F_SCANOUT 是同一个入参。
  // 重复一次把板上的标准分配原值写进测试；StdType == 1 这一分支本身由代码审查核对。
  Check(RkgpuAllocPriority(1u, 0u, 1u) == RKG_ALLOC_PRIORITY_HIGH, "标准分配类型 1（priv flags 0）-> HIGH");

  // 可显示候选：不可扫描的 NORMAL；可扫描的 HIGH
  Check(RkgpuAllocPriority(0u, 1u, 0u) == RKG_ALLOC_PRIORITY_NORMAL, "可显示候选 priv flags 20、不可扫描 -> NORMAL");
  Check(RkgpuAllocPriority(0u, 1u, 1u) == RKG_ALLOC_PRIORITY_HIGH, "可显示候选修正档 priv flags 21、可扫描 -> HIGH");

  // 扫描测试分配不是可上屏分配
  Check(RkgpuAllocPriority(0u, 0u, 1u) == RKG_ALLOC_PRIORITY_NORMAL, "F_SCANOUT_TEST 测试分配 -> 仍 NORMAL");

  // 主表面与可显示标志同时带：主表面优先
  Check(RkgpuAllocPriority(1u, 1u, 1u) == RKG_ALLOC_PRIORITY_HIGH, "主表面与可显示标志同时带 -> HIGH");

  // 两档的先后：系统按数值比较
  Check(RKG_ALLOC_PRIORITY_NORMAL < RKG_ALLOC_PRIORITY_HIGH, "NORMAL < HIGH");
}

// =====================================================================================================================
// KMD-MEM-BSTOR（bstor_calc.c）：共享后备存储的建分配判定（RkgBstorAllocVerdict）与后备存储地址检查
// （RkgBstorBackingOk）。判定次序的出处是 docs/kmd/memory/shared-backing-store/design.md 的判定表。
//   判定次序（design.md）：新位在不在 → 系统开没开 → 段集合只有光圈段 → 共享分配 → 没有已有系统内存与三个
//   上屏标志位。下面的期望表就是这条次序，不另算。
//   输入：新位 {无, 有} × OsEnabled {0, 1} × 段集合 {0x1, 0x2, 0x3} × 共享 {否, 是} × ExistingSysMem {0, 1} 共 48 格；
//   段集合 0x1、0x2、0x3 是本驱动报给 VidMm 的三个实际取值（光圈段、含第 2 段的集合、可显示候选的集合）。
//   开发板实测：SetAllocationBackingStore 与 CreateCpuEvent 目前一次都没被调（"stop device" 的 ddi counts 行里没有这两项），
//   私有标志带新位的分配尚未上板验证；0x2 与 0x3 两组来自退役段 2 之前的分配日志，留着看判定不会接受这两组。
//   另用板上的私有标志原值（0x21 = F_NO_CPU_VISIBLE|F_DISPLAYABLE、0x20、0x1、0x4）与新位组合，核对除上屏位外的位不影响判定。
// =====================================================================================================================

void
TestBstor (void)
{
  // [新位][OsEnabled][段集合 0x1/0x2/0x3][共享][ExistingSysMem] → 期望的原因码
  // 0 = 没有新位；1 = 接受；2 = 系统没打开；3 = 段集合；4 = 不是共享；5 = 已有系统内存。
  static const uint32_t Expect[2][2][3][2][2] = {
    {   // 没有新位：其余五项不管怎么取都不请求
      { { { 0u, 0u }, { 0u, 0u } }, { { 0u, 0u }, { 0u, 0u } }, { { 0u, 0u }, { 0u, 0u } } },   // OsEnabled 0
      { { { 0u, 0u }, { 0u, 0u } }, { { 0u, 0u }, { 0u, 0u } }, { { 0u, 0u }, { 0u, 0u } } },   // OsEnabled 1
    },
    {   // 有新位
      // OsEnabled 0：系统没打开，后面的项不再看
      { { { 2u, 2u }, { 2u, 2u } }, { { 2u, 2u }, { 2u, 2u } }, { { 2u, 2u }, { 2u, 2u } } },
      // OsEnabled 1
      { { { 4u, 4u }, { 1u, 5u } },   // 段集合 0x1：不是共享 → 4；共享且没有已有系统内存 → 接受 1；有 → 5
        { { 3u, 3u }, { 3u, 3u } },   // 段集合 0x2
        { { 3u, 3u }, { 3u, 3u } } }, // 段集合 0x3
    },
  };
  static const uint32_t Bits[] = { 0u, RKG_ALLOC_PRIV_F_SHARE_KMD };
  static const uint32_t Os[] = { 0u, 1u };
  static const uint32_t Segs[] = { 0x1u, 0x2u, 0x3u };
  static const uint32_t Shared[] = { 0u, 1u };
  static const uint32_t Ex[] = { 0u, 1u };
  // 板上的私有标志原值（不带新位）与新位组合
  static const struct {
    uint32_t    PrivFlags;
    uint32_t    Expect;
    const char *What;
  } Real[] = {
    { 0x0080u, 1u, "新位单独" },
    { 0x0081u, 1u, "0x0080|F_NO_CPU_VISIBLE" },
    { 0x0082u, 1u, "0x0080|F_EXCLUSIVE" },
    { 0x0084u, 1u, "0x0080|F_UNCACHED" },
    { 0x0088u, 6u, "0x0080|F_SCANOUT" },
    { 0x0090u, 7u, "0x0080|F_SCANOUT_TEST" },
    { 0x00A0u, 8u, "0x0080|F_DISPLAYABLE（板上 0x20 的原值加新位）" },
    { 0x00A1u, 8u, "0x0080|0x21（0x21 = F_DISPLAYABLE(0x20) | F_NO_CPU_VISIBLE(0x01)，与新位 0x0080 组合）" },
    { 0x00A8u, 6u, "0x0080|F_SCANOUT|F_DISPLAYABLE：按次序先报主表面" },
    { 0x0090u | 0x0020u, 7u, "0x0080|F_SCANOUT_TEST|F_DISPLAYABLE：先报扫描测试" },
    { 0x0000u, 0u, "没有新位（板上普通分配）" },
    { 0x0021u, 0u, "板上可显示缓冲 0x21，没有新位：不请求" },
  };
  static const struct {
    uint64_t    Addr;
    uint32_t    Expect;
    const char *What;
  } Addr[] = {
    { 0u, 0u, "NULL" },
    { 0x1000u, 1u, "4 KiB 对齐" },
    { 0x1008u, 0u, "偏 8 字节" },
    { 0x2000u, 1u, "8 KiB 对齐" },
    { 0x10000u, 1u, "64 KiB 对齐" },
    { 0xFFFFFFFFFFFFF000ull, 1u, "最高一页" },
    { 0xFFFFFFFFFFFFF001ull, 0u, "最高一页偏 1 字节" },
  };
  uint32_t O;
  uint32_t S;
  uint32_t H;
  uint32_t E;
  uint32_t I;

  Section("KMD-MEM-BSTOR");

  // 常量：新位与原因码的个数（改一个就要同时改文档与判定表）
  Check(RKG_ALLOC_PRIV_F_SHARE_KMD == 0x0080u, "私有数据新位 RKG_ALLOC_PRIV_F_SHARE_KMD = 0x0080");
  Check(RKG_BSTOR_R_COUNT == 13u, "原因码 13 个（含 NOT_REQUESTED 与 OK）");
  Check(RKG_BSTOR_ALLOC_NOT_REQUESTED == 0u && RKG_BSTOR_ALLOC_OK == 1u, "结果码：0 = 不请求、1 = 接受");

  // 逐格：48 格全表
  for (I = 0; I < 2u; I++) {
    for (O = 0; O < 2u; O++) {
      for (S = 0; S < 3u; S++) {
        for (H = 0; H < 2u; H++) {
          for (E = 0; E < 2u; E++) {
            uint32_t R = RkgBstorAllocVerdict(Bits[I], Segs[S], Shared[H], Ex[E], Os[O]);

            Check(R == Expect[I][O][S][H][E], "判定：新位 %u、os %u、段集合 %x、共享 %u、已有系统内存 %u -> %u（%s）",
                  I, O, Segs[S], H, E, Expect[I][O][S][H][E], RkgBstorReasonName(Expect[I][O][S][H][E]));
          }
        }
      }
    }
  }

  // 板上的私有标志原值与新位的组合
  for (I = 0; I < (uint32_t)(sizeof(Real) / sizeof(Real[0])); I++) {
    Check(RkgBstorAllocVerdict(Real[I].PrivFlags, 0x1u, 1u, 0u, 1u) == Real[I].Expect, "私有标志 %x（%s）-> %u", Real[I].PrivFlags,
          Real[I].What, Real[I].Expect);
  }
  // 没有新位时，哪怕系统开着、段集合与共享都对，也不请求（建分配一侧不调判定之后的任何代码）
  Check(RkgBstorAllocVerdict(0x0021u, 0x1u, 1u, 0u, 1u) == RKG_BSTOR_ALLOC_NOT_REQUESTED, "没有新位时不请求（别的项都不看）");
  // 已有系统内存连同主表面位时先报已有系统内存（次序）
  Check(RkgBstorAllocVerdict(RKG_ALLOC_PRIV_F_SHARE_KMD | RKG_ALLOC_PRIV_F_SCANOUT, 0x1u, 1u, 1u, 1u) ==
        RKG_BSTOR_R_EXISTING_SYSMEM, "已有系统内存排在主表面之前");

  // 地址检查：空指针、对齐与不对齐
  for (I = 0; I < (uint32_t)(sizeof(Addr) / sizeof(Addr[0])); I++) {
    Check(RkgBstorBackingOk(Addr[I].Addr) == Addr[I].Expect, "地址 %016llx（%s）-> %u", Addr[I].Addr, Addr[I].What,
          Addr[I].Expect);
  }

  // 原因名：一行一个英文名（日志用），不认识的号码回 "?"
  Check(strcmp(RkgBstorReasonName(RKG_BSTOR_ALLOC_NOT_REQUESTED), "not requested (no RKG_ALLOC_PRIV_F_SHARE_KMD)") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_ALLOC_OK), "accepted") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_R_OS_OFF), "the OS did not enable SHARE_BACKING_STORE_WITH_KMD") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_R_SEGMENT_SET), "the segment set is not only the aperture segment") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_R_NOT_SHARED), "the allocation is not shared (flags.Resource is 0)") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_R_EXISTING_SYSMEM), "the allocation is backed by existing system memory") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_R_SCANOUT), "the allocation is a scanout primary (F_SCANOUT)") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_R_SCANOUT_TEST), "the allocation is a scanout test allocation (F_SCANOUT_TEST)") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_R_DISPLAYABLE), "the allocation is a displayable candidate (F_DISPLAYABLE)") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_R_ARGS), "the DDI arguments are NULL") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_R_ADDR), "the backing store address is NULL or not page aligned") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_R_HANDLE), "the allocation handle is not a shared allocation of this driver") == 0 &&
        strcmp(RkgBstorReasonName(RKG_BSTOR_R_NO_MEMORY), "out of memory for the backing store entry") == 0,
        "13 个原因名的英文串");
  Check(strcmp(RkgBstorReasonName(RKG_BSTOR_R_COUNT), "?") == 0 && strcmp(RkgBstorReasonName(0xFFFFFFFFu), "?") == 0,
        "表外的原因码回 ?");
}

// =====================================================================================================================
// KMD-MEM-SYS（header-only ddilevel.h）：光圈段的本地预算组标志合成 RkgQaiApertureSegFlags。
//   段 1（光圈段）基础标志与保留位合计 0x00000185（Aperture 0x1 | CpuVisible 0x4 加保留标志 0x180；
//   PopulatedFromSystemMemory 0x40 在光圈段上无效且被忽略，不报）。开发板实测输入：段 1 标志字 0x000001C5
//   与 0x000801C5（多出的只有 0x40），段 2（可扫描内存段，GpuDisplay = 1）标志字 0x000005C4。
//   五档 DDI 级别（27、29、30、31、32，接口版本 0xC004～0x11007；显示与只计算变体共用同一接口版本）及 WDDM 2.0
//   起点 0x5023 下，段 1 合成 0x00080185（置 LocalBudgetGroup 0x00080000，不置 ApplicationTarget 0x00008000 与
//   NonLocalBudgetGroup 0x00100000）；低于 0x5023 的接口版本（例如 WDDM 1.3 的 0x4002）不置该位，保持 0x00000185；
//   段 2 保持 0x000005C4（GpuDisplay = 0 时为 0x000001C4），不进入任何预算组
//   [SDK: shared/d3dkmddi.h DXGK_SEGMENTFLAGS] [SDK: shared/d3dukmdt.h DXGKDDI_INTERFACE_VERSION_WDDM2_0]。
// =====================================================================================================================

void
TestSysSegBudgetFlags (void)
{
  static const uint32_t Levels[] = { 27u, 29u, 30u, 31u, 32u };
  static const uint32_t WantIfaces[] = { 0xC004u, 0xE003u, 0xF003u, 0x10004u, 0x11007u };
  static const uint32_t PreWddm20[] = { 0u, 0x1052u, 0x1053u, 0x2005u, 0x300Eu, 0x4002u, 0x4003u, 0x5022u };
  static const uint32_t Wddm20Plus[] = { 0x5023u, 0x6003u, 0x700Au, 0x8001u, 0x9006u, 0xA00Bu, 0xB004u };
  uint32_t              Keep = 0u;
  uint32_t              Rc;
  uint32_t              I;

  Section("KMD-MEM-SYS");

  // 常量核对：基础位 0x5、本地预算组位 0x00080000（位 19）、WDDM 2.0 接口版本 0x5023
  Check(RKG_DDI_SEGFLAGS_APERTURE_BASE == (0x00000001u | 0x00000004u),
        "aperture base flags equal Aperture(0x1) | CpuVisible(0x4) = 0x%08X", RKG_DDI_SEGFLAGS_APERTURE_BASE);
  Check((RKG_DDI_SEGFLAGS_APERTURE_BASE & 0x00000040u) == 0u,
        "aperture base flags do not carry PopulatedFromSystemMemory(0x40): invalid and ignored on aperture segments");
  Check(RKG_DDI_SEGFLAGS_LOCAL_BUDGET_GROUP == 0x00080000u && RKG_DDI_LOCAL_BUDGET_GROUP_IFACE == 0x00005023u,
        "LocalBudgetGroup bit is 0x00080000 (bit 19) and WDDM 2.0 DDI interface threshold is 0x5023");

  // 开发板实测保留位 0x180：与基础位 0x5 合成未置预算组位时的标志字 0x00000185，即开发板实测值 0x000001C5 去掉 0x40
  Rc = RkgPsSegPreserve(RKG_PS_SEG_KEEP_STANDBY | RKG_PS_SEG_KEEP_HIBERNATE, &Keep);
  Check(Rc == RKG_PS_SEG_LEGAL && Keep == 0x00000180u && (RKG_DDI_SEGFLAGS_APERTURE_BASE | Keep) == 0x00000185u &&
        (RKG_DDI_SEGFLAGS_APERTURE_BASE | Keep) == (0x000001C5u & ~0x00000040u),
        "[board] aperture base 0x5 | preserve 0x180 = 0x00000185 (board flags before the change 0x000001C5 without 0x40)");

  // 五档 DDI 级别（显示与 MCDM 变体共用接口版本）：0x00000185 -> 0x00080185；无保留位时 0x5 -> 0x00080005
  for (I = 0u; I < (uint32_t)(sizeof(Levels) / sizeof(Levels[0])); I++) {
    uint32_t Iface = RkgDdiLevelInterfaceVersion(Levels[I]);
    uint32_t GotFromParts = RkgQaiApertureSegFlags(RKG_DDI_SEGFLAGS_APERTURE_BASE, Keep, Iface);
    uint32_t GotFromBoard = RkgQaiApertureSegFlags(0x000001C5u & ~0x00000040u, 0u, Iface);
    uint32_t GotNoKeep = RkgQaiApertureSegFlags(RKG_DDI_SEGFLAGS_APERTURE_BASE, 0u, Iface);

    Check(Iface == WantIfaces[I] && Iface >= RKG_DDI_LOCAL_BUDGET_GROUP_IFACE,
          "[board level %u] DDI interface version 0x%X >= WDDM 2.0 (0x5023) on both Display and MCDM variants",
          Levels[I], Iface);
    Check(GotFromParts == 0x00080185u && GotFromBoard == 0x00080185u && GotNoKeep == 0x00080005u &&
          (GotFromParts & (0x00008000u | 0x00100000u)) == 0u && RkgPsSegPreserveLegal(GotFromParts) == 1u,
          "[board level %u] segment 1 flags 0x00000185 -> 0x%08X (LocalBudgetGroup set, ApplicationTarget/NonLocal 0)",
          Levels[I], GotFromParts);
  }

  // WDDM 2.0 起点 0x5023 及 2.1～2.6 接口版本：均置 0x00080000
  for (I = 0u; I < (uint32_t)(sizeof(Wddm20Plus) / sizeof(Wddm20Plus[0])); I++) {
    Check(RkgQaiApertureSegFlags(RKG_DDI_SEGFLAGS_APERTURE_BASE, Keep, Wddm20Plus[I]) == 0x00080185u &&
          RkgQaiApertureSegFlags(0x00000185u, 0u, Wddm20Plus[I]) == 0x00080185u,
          "DDI interface 0x%X (>= 0x5023) sets LocalBudgetGroup -> 0x00080185", Wddm20Plus[I]);
  }

  // 低于 WDDM 2.0（< 0x5023，含 Vista～WDDM 1.3 全部版本与不认识级别返回的 0）：不置 0x00080000，保持 0x00000185
  for (I = 0u; I < (uint32_t)(sizeof(PreWddm20) / sizeof(PreWddm20[0])); I++) {
    Check(RkgQaiApertureSegFlags(RKG_DDI_SEGFLAGS_APERTURE_BASE, Keep, PreWddm20[I]) == 0x00000185u &&
          RkgQaiApertureSegFlags(0x00000185u, 0u, PreWddm20[I]) == 0x00000185u,
          "DDI interface 0x%X (< 0x5023) omits LocalBudgetGroup -> stays 0x00000185", PreWddm20[I]);
  }
  Check(RkgQaiApertureSegFlags(0x00000185u, 0u, RkgDdiLevelInterfaceVersion(28u)) == 0x00000185u,
        "unknown DDI level 28 (interface 0) omits LocalBudgetGroup -> stays 0x00000185");

}

// =====================================================================================================================
// KMD-LC-UPG alloc cpuvis 3.0（header-only ddilevel.h）：3.0 起用户态驱动建的主表面不报 CpuVisible。
// 板上 dxgmms2 在驱动版本不小于 3000 时拒绝"CpuVisible 而段集合无光圈段、又不带 Primary 内部位"的分配，
// dwm 的主表面带 ManagedPrimary 位，不豁免。驱动先用 RkgDispCalcAllocSegPlan 算段与 CpuVisible，再按级别过
// RkgDdiLevelAllocCpuVisible；本组照同一顺序输入板上 2.9 档的五类分配，级别取五档与不认识的值。

// 一类分配：私有标志与段规则输入（取自板上建分配行），以及 2.9 档与 3.0 起应报的 CpuVisible。
typedef struct _HT_CPUVIS_CASE {
  const char *What;
  uint32_t    PrivFlags;     // 板上行里的 "priv flags"
  uint32_t    Primary;       // 段规则的主表面输入：F_SCANOUT 或标准主表面
  uint32_t    Displayable;
  uint32_t    DisplayableNoCpu;
  uint32_t    WantSet;       // 板上行里的 "sets r/w"
  uint32_t    Want29;        // 2.7、2.9 档报的 CpuVisible（板上 "cpuvis"）
  uint32_t    Want30;        // 3.0 起报的 CpuVisible
} HT_CPUVIS_CASE;

void
TestAllocCpuVis (void)
{
  // 板上原文（级别 2.9；标准主表面取级别 3.2，系统照常建成）：
  //   dwm 主表面   "seg 2 sets r/w 2 e 0 flags2 1 (cpuvis 1) priv flags 8 … (resource)"
  //   CDD 标准主表面 "seg 2 sets r/w 2 e 0 flags2 1 (cpuvis 1) priv flags 0 … (resource)"，"std alloc … type 1"
  //   可显示修正档 "seg 2 sets r/w 2 e 0 flags2 0 (cpuvis 0) priv flags 21 … (resource)"
  //   可显示       "seg 1 sets r/w 3 e 0 flags2 1 (cpuvis 1) priv flags 20 … (resource)"
  //   普通分配     "seg 1 sets r/w 1 e 0 flags2 3 (cpuvis 1) priv flags 0"
  static const HT_CPUVIS_CASE Cases[] = {
    { "dwm 主表面（F_SCANOUT）",        RKG_ALLOC_PRIV_F_SCANOUT, 1u, 0u, 0u, RKG_DISP_SEG_APERTURE_SET,    1u, 1u },
    { "CDD 标准主表面（私有标志 0）",   0u,                       1u, 0u, 0u, RKG_DISP_SEG_APERTURE_SET,    1u, 1u },
    { "可显示修正档（0x21）",           RKG_ALLOC_PRIV_F_DISPLAYABLE | RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE,
                                                                  0u, 1u, 1u, RKG_DISP_SEG_APERTURE_SET,    1u, 1u },
    { "可显示（0x20）",                 RKG_ALLOC_PRIV_F_DISPLAYABLE, 0u, 1u, 0u, RKG_DISP_SEG_APERTURE_SET, 1u, 1u },
    { "普通分配",                       0u,                       0u, 0u, 0u, RKG_DISP_SEG_APERTURE_SET,    1u, 1u },
  };
  static const uint32_t Known[] = { 27u, 29u, 30u, 31u, 32u };
  static const uint32_t Unknown[] = { 0u, 26u, 28u, 33u, 0xB004u, 0xD001u, 0xFFFFFFFFu };
  uint32_t c, l, s, cv, Bad;

  Section("KMD-LC-UPG alloc cpuvis 3.0");

  Check(RKG_ALLOC_PRIV_F_SCANOUT == 0x0008u, "F_SCANOUT = 0x8（板上 dwm 主表面 \"priv flags 8\"）");
  Check(RKG_DDI_APERTURE_RULE_WDDM == 0x3000u && RkgDdiLevelWddmVersion(29u) < RKG_DDI_APERTURE_RULE_WDDM &&
        RkgDdiLevelWddmVersion(30u) == RKG_DDI_APERTURE_RULE_WDDM,
        "规则从 WDDMVersion 0x3000 起：2.9 档不在内，3.0 档正好在内（dxgmms2 比的是驱动版本 3000）");

  // 1. 板上五类分配 × 五档：全部进光圈段，CpuVisible 恒 1（段集合含光圈段，3.0 起的级别规则不再改值）
  for (c = 0; c < sizeof(Cases) / sizeof(Cases[0]); c++) {
    const HT_CPUVIS_CASE *K = &Cases[c];
    RKG_DISP_SEG_IN   In;
    RKG_DISP_SEG_PLAN P;

    memset(&In, 0, sizeof(In));
    In.Primary = K->Primary; In.Displayable = K->Displayable; In.DisplayableNoCpu = K->DisplayableNoCpu;
    In.GpuDisplay = 1u;
    // 板上实测输入：这五类分配的缓冲都是 B8G8R8A8 类 32 位 RGB（1920x1080 行距 7680），换算格式 21；
    // 主表面与普通分配不看格式，可显示两类按它能扫描、保持原选段
    In.Format = RKG_D3DFMT_A8R8G8B8;
    memset(&P, 0xA5, sizeof(P));
    Check(RkgDispCalcAllocSegPlan(&In, &P) == 1u && P.ReadSet == K->WantSet && P.WriteSet == K->WantSet &&
          P.CpuVisible == K->Want29, "%s：段规则给出板上的集合 0x%x 与 cpuvis %u", K->What, K->WantSet, K->Want29);
    for (l = 0; l < sizeof(Known) / sizeof(Known[0]); l++) {
      uint32_t Want = (Known[l] >= 30u) ? K->Want30 : K->Want29;
      uint32_t Got = RkgDdiLevelAllocCpuVisible(Known[l], (K->PrivFlags & RKG_ALLOC_PRIV_F_SCANOUT) ? 1u : 0u,
                                                P.CpuVisible, P.ReadSet, RKG_DISP_SEG_APERTURE_SET);

      Check(Got == Want, "%s，级别 %u（%s）：报 CpuVisible %u", K->What, Known[l], RkgDdiLevelName(Known[l]), Want);
    }
  }

  // 2. 显示开关为 0：主表面退回光圈段，任何级别都照报 CpuVisible（全光圈集合必须报）
  for (s = 0; s < 2u; s++) {
    RKG_DISP_SEG_IN   In;
    RKG_DISP_SEG_PLAN P;

    memset(&In, 0, sizeof(In));
    In.Primary = 1u; In.GpuDisplay = s;
    memset(&P, 0xA5, sizeof(P));
    (void)RkgDispCalcAllocSegPlan(&In, &P);
    for (l = 0; l < sizeof(Known) / sizeof(Known[0]); l++) {
      Check(RkgDdiLevelAllocCpuVisible(Known[l], 1u, P.CpuVisible, P.ReadSet, RKG_DISP_SEG_APERTURE_SET) == 1u,
            "主表面、GpuDisplay %u，级别 %u：集合 0x%x 含光圈段，照报 CpuVisible", s,
            Known[l], P.ReadSet);
    }
  }

  // 3. 逐格：主表面标志 × 原 CpuVisible × 集合 0～3，五档与不认识的级别。只有"3.0 起、F_SCANOUT、原值 1、集合无光圈段"回 0
  Bad = 0;
  for (l = 0; l < sizeof(Known) / sizeof(Known[0]) + sizeof(Unknown) / sizeof(Unknown[0]); l++) {
    uint32_t Level = (l < sizeof(Known) / sizeof(Known[0])) ? Known[l] : Unknown[l - sizeof(Known) / sizeof(Known[0])];
    uint32_t Rule = (RkgDdiLevelKnown(Level) != 0u && Level >= 30u) ? 1u : 0u;

    for (c = 0; c < 2u; c++) {
      for (cv = 0; cv < 2u; cv++) {
        for (s = 0; s < 4u; s++) {
          uint32_t Want = (Rule != 0u && c == 1u && cv == 1u && (s & RKG_DISP_SEG_APERTURE_SET) == 0u) ? 0u : cv;

          if (RkgDdiLevelAllocCpuVisible(Level, c, cv, s, RKG_DISP_SEG_APERTURE_SET) != Want) {
            Bad++;
          }
        }
      }
    }
  }
  Check(Bad == 0u, "逐格 12 个级别 × 主表面 0/1 × 原 CpuVisible 0/1 × 集合 0～3：只有 3.0 起的主表面在无光圈段时改报 0"
        "（不认识的级别 0、26、28、33、0xB004、0xD001、0xFFFFFFFF 一律原样返回），不符 %u 格", Bad);

  // 4. 原值已是 0 的不会置 1；光圈位取别的值时按入参判
  Check(RkgDdiLevelAllocCpuVisible(32u, 1u, 0u, RKG_DISP_SEG_APERTURE_SET, RKG_DISP_SEG_APERTURE_SET) == 0u, "原值 0 → 仍 0");
  Check(RkgDdiLevelAllocCpuVisible(32u, 1u, 1u, RKG_DISP_SEG_APERTURE_SET, RKG_DISP_SEG_APERTURE_SET) == 1u,
        "集合含光圈段 → 照报 1");
}

// =====================================================================================================================
// KMD-MEM-ALLOC cached：FlagsWddm2.Cached 的判定（rk3588gpu_wddm.h 的 RkgAllocCachedFlag，alloc.c 建分配用同一份）
//   用户态驱动给码流缓冲要可缓存的 CPU 映射：私有数据置 F_CPU_CACHED，光圈段上的普通设备分配报 Cached，VidMm 把
//   后备存储建成可缓存内存并在非一致段上清处理器缓存（WDK 的 Cached 一节）。组合不合格时照旧报 0。
// =====================================================================================================================
void
TestAllocCached (void)
{
  const uint32_t Ap = RKG_ALLOC_CACHED_SEG_SET;                 // 光圈段（0x1）
  const uint32_t Scan = 0x2u;                                   // 只放第 2 段（板上的 seg 2 sets r/w 2）

  Section("KMD-MEM-ALLOC cached");

  Check(RKG_ALLOC_PRIV_F_CPU_CACHED == 0x0100u, "F_CPU_CACHED = 0x100（与已用的七位不重叠）");
  Check((RKG_ALLOC_PRIV_F_CPU_CACHED & (RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE | RKG_ALLOC_PRIV_F_EXCLUSIVE |
                                        RKG_ALLOC_PRIV_F_UNCACHED | RKG_ALLOC_PRIV_F_SCANOUT |
                                        RKG_ALLOC_PRIV_F_SCANOUT_TEST | RKG_ALLOC_PRIV_F_DISPLAYABLE |
                                        RKG_ALLOC_PRIV_F_HISTORY_BUFFER | RKG_ALLOC_PRIV_F_SHARE_KMD)) == 0u,
        "F_CPU_CACHED 不与已用的八位重叠");
  Check(RKG_ALLOC_CACHED_SEG_SET == 0x1u, "只认光圈段（位号 = 段号 - 1）");

  // 1. 光圈段上的普通设备分配：带这一位报 1，不带报 0
  Check(RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_CPU_CACHED, Ap, 0u, 0u, 0u, 0u, 0u) == 1u,
        "光圈段普通分配带 F_CPU_CACHED → Cached 1");
  Check(RkgAllocCachedFlag(0u, Ap, 0u, 0u, 0u, 0u, 0u) == 0u, "不带 F_CPU_CACHED → Cached 0");
  Check(RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_EXCLUSIVE | RKG_ALLOC_PRIV_F_CPU_CACHED, Ap, 0u, 0u, 0u, 0u, 0u) == 1u,
        "与 F_EXCLUSIVE 同置不影响（独占 VM 与缓存属性无关）");

  // 2. 段集合不是光圈段：可扫描的两类（主表面、扫描测试）与可显示候选都报 0
  Check(RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_CPU_CACHED, Scan, 0u, 0u, 0u, 0u, 0u) == 0u,
        "段集合不含光圈段 → Cached 0");
  Check(RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_CPU_CACHED, Ap | Scan, 0u, 0u, 0u, 0u, 0u) == 0u,
        "段集合 0x3（含第 2 段）→ Cached 0：dxgmms2 只让 Cached 的分配支持光圈段");

  // 3. 每一类排除项各自把 Cached 压回 0（入参只多置那一项）
  Check(RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_CPU_CACHED, Ap, 1u, 0u, 0u, 0u, 0u) == 0u, "主表面 → Cached 0（WDK 禁止）");
  Check(RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_CPU_CACHED, Ap, 0u, 1u, 0u, 0u, 0u) == 0u, "扫描测试分配 → Cached 0");
  Check(RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_CPU_CACHED, Ap, 0u, 0u, 1u, 0u, 0u) == 0u, "可显示候选 → Cached 0");
  Check(RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_CPU_CACHED, Ap, 0u, 0u, 0u, 1u, 0u) == 0u,
        "历史缓冲 → Cached 0（FlagsWddm2 恰是 HistoryBuffer | CpuVisible）");
  Check(RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_CPU_CACHED, Ap, 0u, 0u, 0u, 0u, 1u) == 0u, "标准分配 → Cached 0");
  Check(RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_CPU_CACHED | RKG_ALLOC_PRIV_F_UNCACHED, Ap, 0u, 0u, 0u, 0u, 0u) == 0u,
        "GPU 侧不缓存（F_UNCACHED）→ Cached 0：不需要 CPU 缓存");

  // 4. 四位同时成立才报 1：逐项去掉都能过，多置一项都不过
  Check(RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_CPU_CACHED, Ap, 0u, 0u, 0u, 0u, 0u) == 1u &&
        RkgAllocCachedFlag(RKG_ALLOC_PRIV_F_CPU_CACHED, Scan, 0u, 0u, 0u, 0u, 0u) == 0u &&
        RkgAllocCachedFlag(0u, Scan, 0u, 0u, 0u, 0u, 0u) == 0u,
        "只有\"光圈段 + 普通设备分配 + F_CPU_CACHED + 不是 GPU 不缓存\"这一种组合报 Cached 1");
}

// =====================================================================================================================
// KMD-MEM-VM mmu wait（mmuwait.h：vm.c 的 RkgAsSendCmd 与 paging.c 用同一份）
//   开发板实测（D3D11 的 Unigine Superposition，硬件调度关）：AS6 在 va 0 写页错误、组终止应答超时、引擎判死之后，
//   VidMm 的页表更新照常来。每条记录先发 LOCK，AS_ACTIVE 一直为 1（"AS1 AS_ACTIVE bit stuck (AS_STATUS 00000001)"），
//   每条都等满 100 ms 再失败：41 s 里 369 次、183 个分页包（AS1 341 次、AS5 28 次），分页包照常报完成，系统的超时检测
//   推迟到最后一个分页包之后 2.5 s 才来。这里用模拟的 AS_STATUS 按同一顺序回放（每个分页包的记录数与 AS 取自内核日志
//   里两条"paging fence"行之间的超时行），核对：只等一次、只请求一次复位、其余命令不等待不写寄存器、TLB 失效没做成
//   的分页包全部压到复位之后，复位清标记后恢复正常。成功等待的时长旧驱动不记，开发板没有读数，慢等待按设想值输入。
// =====================================================================================================================
#define HT_MW_HUNG  0xFFFFFFFFFFFFFFFFull     // AS_ACTIVE 一直保持（GPU 挂死）

typedef struct _HT_MW_SIM {
  uint64_t NowUs;                    // 模拟时钟（µs）
  uint64_t BusyUntil[8];             // 各 AS 的 AS_ACTIVE 保持到何时；HT_MW_HUNG = 一直保持
  uint32_t BusyUs;                   // 正常时一条命令让 AS_ACTIVE 保持多久
  uint32_t Hung;                     // 1 = GPU 挂死：写命令之后 AS_ACTIVE 不再清零
  uint32_t Polls;                    // 读等次数
  uint32_t Writes;                   // AS_COMMAND 写入次数
} HT_MW_SIM;

typedef struct _HT_MW_RUN {
  uint32_t Timeouts;                 // 结果为 TIMEOUT 的命令数（= 'E' 行数）
  uint32_t ResetRequests;            // vm.c 在每个 TIMEOUT 上请求一次复位
  uint32_t Skips;                    // 跳过的命令数
  uint32_t FirstSkips;               // "第一次跳过"的原因行数
  uint32_t SlowLogs;                 // 慢等待诊断行数
} HT_MW_RUN;

static uint32_t
HtMwPoll (void *Ctx, uint32_t As, uint32_t TimeoutUs, uint32_t *Status, uint32_t *WaitedUs)
{
  HT_MW_SIM *S = (HT_MW_SIM *)Ctx;
  uint64_t   Until = S->BusyUntil[As & 7u];

  S->Polls++;
  if (Until <= S->NowUs) {
    *Status = 0;
    *WaitedUs = 0;
    return 0;
  }
  if (Until - S->NowUs > TimeoutUs) {
    S->NowUs += TimeoutUs;
    *Status = 0x00000001u;           // 板上原文 "AS_STATUS 00000001"：只有 AS_ACTIVE 位
    *WaitedUs = TimeoutUs;
    return 1;
  }
  *WaitedUs = (uint32_t)(Until - S->NowUs);
  S->NowUs = Until;
  *Status = 0;
  return 0;
}

static void
HtMwWrite (void *Ctx, uint32_t As, uint32_t Cmd)
{
  HT_MW_SIM *S = (HT_MW_SIM *)Ctx;

  (void)Cmd;
  S->Writes++;
  S->BusyUntil[As & 7u] = S->Hung ? HT_MW_HUNG : S->NowUs + S->BusyUs;
}

static void
HtMwCount (HT_MW_RUN *R, const RKG_MW_EVENT *Ev)
{
  if (Ev->Result == RKG_MW_TIMEOUT) {
    R->Timeouts++;
    R->ResetRequests++;
  } else if (Ev->Result == RKG_MW_SKIPPED) {
    R->Skips++;
    R->FirstSkips += Ev->FirstSkip;
  }
  R->SlowLogs += Ev->SlowLog;
}

// 一条页表更新记录的 TLB 失效（同 vm.c 的 RkgVmAsFlushLocked：LOCK 成功才 UNLOCK）。回 1 = 这个分页包要压到复位之后
static uint32_t
HtMwFlush (RKG_MMU_WAIT *W, HT_MW_SIM *S, HT_MW_RUN *R, uint32_t As)
{
  RKG_MW_EVENT Ev;
  uint32_t     Res;

  Res = RkgMmuCmdRun(W, As, RKG_MW_CMD_LOCK, HtMwPoll, HtMwWrite, S, &Ev);
  HtMwCount(R, &Ev);
  if (Res == RKG_MW_OK) {
    Res = RkgMmuCmdRun(W, As, RKG_MW_CMD_UNLOCK, HtMwPoll, HtMwWrite, S, &Ev);
    HtMwCount(R, &Ev);
  }
  return RkgMmuPagingMustWait(1u, (Res == RKG_MW_OK) ? 1u : 0u);
}

// 板上那一段的分页包：连续 Fences 个包、每包 Records 条记录、都在 AS As 上（fence 230002～230184）
static const struct {
  uint32_t Fences;
  uint32_t Records;
  uint32_t As;
} HtMwBoard[] = {
  { 17, 2, 1 }, { 2, 2, 5 }, { 2, 2, 1 }, { 6, 2, 5 }, { 6, 2, 1 }, { 2, 2, 5 }, { 4, 2, 1 }, { 2, 2, 5 }, { 4, 2, 1 },
  { 2, 2, 5 }, { 4, 2, 1 }, { 2, 3, 1 }, { 54, 2, 1 }, { 1, 3, 1 }, { 20, 2, 1 }, { 2, 1, 1 }, { 19, 2, 1 }, { 2, 3, 1 },
  { 32, 2, 1 },
};

void
TestMmuWait (void)
{
  RKG_MMU_WAIT W;
  HT_MW_SIM    S;
  HT_MW_RUN    R;
  uint64_t     T0;
  uint32_t     Writes0;
  uint32_t     Polls0;
  uint32_t     Fences = 0;
  uint32_t     Records = 0;
  uint32_t     As5 = 0;
  uint32_t     Held = 0;
  uint32_t     Skipped = 0;
  uint32_t     i, f, r, Hold;
  RKG_MW_EVENT Ev;

  Section("KMD-MEM-VM mmu wait (AS_ACTIVE stuck)");

  // 1. 挂死之前：AS1 上 20 个分页包、每包 2 条记录，AS_ACTIVE 每条命令保持 40 µs
  memset(&W, 0, sizeof(W));
  memset(&S, 0, sizeof(S));
  memset(&R, 0, sizeof(R));
  S.BusyUs = 40u;
  for (f = 0; f < 20u; f++) {
    Hold = 0;
    for (r = 0; r < 2u; r++) {
      Hold |= HtMwFlush(&W, &S, &R, 1u);
    }
    Held += Hold;
  }
  Check(R.Timeouts == 0u && Held == 0u && W.Stuck == 0u && S.Writes == 80u,
        "挂死前：40 条记录各发 LOCK + UNLOCK（写 %u 次），没有超时，没有压住的分页包", S.Writes);
  Check(W.MaxWaitUs == 40u && R.SlowLogs == 0u, "挂死前：最长等待 %u us，不到 %u us 不写慢等待行", W.MaxWaitUs, RKG_MW_SLOW_US);

  // 2. GPU 挂死（AS6 页错误、组终止应答超时之后）：AS1、AS5 的 AS_ACTIVE 一直为 1；按板上顺序回放 183 个分页包
  S.Hung = 1u;
  S.BusyUntil[1] = HT_MW_HUNG;
  S.BusyUntil[5] = HT_MW_HUNG;
  T0 = S.NowUs;
  Writes0 = S.Writes;
  Held = 0;
  for (i = 0; i < sizeof(HtMwBoard) / sizeof(HtMwBoard[0]); i++) {
    for (f = 0; f < HtMwBoard[i].Fences; f++) {
      Hold = 0;
      for (r = 0; r < HtMwBoard[i].Records; r++) {
        Hold |= HtMwFlush(&W, &S, &R, HtMwBoard[i].As);
        Records++;
        As5 += (HtMwBoard[i].As == 5u) ? 1u : 0u;
      }
      Fences++;
      Held += Hold;
    }
  }
  Check(Fences == 183u && Records == 369u && As5 == 28u, "回放表：%u 个分页包、%u 条记录、AS5 %u 条（板上 183 / 369 / 28）",
        Fences, Records, As5);
  Check(R.Timeouts == 1u, "AS_ACTIVE 一直为 1：超时 %u 次（板上 369 次各等满 100 ms）", R.Timeouts);
  Check(R.ResetRequests == 1u, "只请求一次复位（%u 次）", R.ResetRequests);
  Check(S.NowUs - T0 <= RKG_MW_TIMEOUT_US, "挂死之后分页路径一共等了 %llu us，不超过一次时限 %u us（板上 41 s）",
        (unsigned long long)(S.NowUs - T0), RKG_MW_TIMEOUT_US);
  Check(R.Skips == 368u && R.FirstSkips == 1u, "其余 %u 条命令不等待直接跳过，原因行 %u 行", R.Skips, R.FirstSkips);
  Check(S.Writes == Writes0, "MMU 无响应期间不写 AS_COMMAND（多写 %u 次）", S.Writes - Writes0);
  Check(Held == 183u, "TLB 失效没做成的分页包全部压到复位之后：%u / 183（板上全部照常报完成）", Held);
  Check(W.Stuck == 1u && W.StuckAs == 1u && W.StuckCmd == RKG_MW_CMD_LOCK && W.StuckAfter == 0u && W.StuckStatus == 0x1u,
        "标记记下第一次超时的现场：AS%u %s，%s写命令，AS_STATUS %08x", W.StuckAs, RkgMmuCmdName(W.StuckCmd),
        W.StuckAfter ? "" : "还没", W.StuckStatus);

  // 3. 整卡复位（硬件复位、AS 重建）→ 清标记 → 之后的页表更新照常等待、照常完成
  S.Hung = 0u;
  memset(S.BusyUntil, 0, sizeof(S.BusyUntil));
  Check(RkgMmuWaitClear(&W, &Skipped) == 1u && Skipped == 368u && W.Stuck == 0u && W.Episodes == 1u,
        "复位后清标记：之前标记着，期间跳过 %u 条，累计标记 %u 次", Skipped, W.Episodes);
  Check(HtMwFlush(&W, &S, &R, 1u) == 0u && R.Timeouts == 1u && W.Stuck == 0u, "清标记后 AS1 的 LOCK + UNLOCK 照常完成，分页包照常报");
  Check(RkgMmuWaitClear(&W, &Skipped) == 0u && Skipped == 0u, "没有标记时清标记是空操作");

  // 4. 慢而不卡（设想值）：AS_ACTIVE 保持 60 ms、99.99 ms 都算成功，第一次与创新高时写慢等待行；100.001 ms 超时
  memset(&W, 0, sizeof(W));
  memset(&S, 0, sizeof(S));
  memset(&R, 0, sizeof(R));
  S.BusyUs = 60000u;
  Check(HtMwFlush(&W, &S, &R, 1u) == 0u && R.Timeouts == 0u && R.SlowLogs == 1u && W.MaxWaitUs == 60000u,
        "LOCK / UNLOCK 各保持 60 ms：成功，慢等待行 %u 行（同值不再写），最长 %u us", R.SlowLogs, W.MaxWaitUs);
  Check(HtMwFlush(&W, &S, &R, 1u) == 0u && R.SlowLogs == 1u, "再来一条同样 60 ms：不是新的最大值，不写");
  S.BusyUs = 99990u;
  Check(HtMwFlush(&W, &S, &R, 1u) == 0u && R.Timeouts == 0u && R.SlowLogs == 2u && W.MaxWaitUs == 99990u,
        "保持 99.99 ms：仍在时限内，成功，新的最大值写一行");
  S.BusyUs = 100001u;
  Check(HtMwFlush(&W, &S, &R, 1u) == 1u && R.Timeouts == 1u && W.StuckAfter == 1u,
        "保持 100.001 ms：写 LOCK 之后超时（时限 %u us 与 panthor 相同），分页包压到复位之后", RKG_MW_TIMEOUT_US);

  // 5. 写命令之后才卡住：之后的命令不再读等、不再写
  memset(&W, 0, sizeof(W));
  memset(&S, 0, sizeof(S));
  S.Hung = 1u;
  Check(RkgMmuCmdRun(&W, 2u, RKG_MW_CMD_UPDATE, HtMwPoll, HtMwWrite, &S, &Ev) == RKG_MW_TIMEOUT && Ev.After == 1u &&
        Ev.Status == 0x1u && Ev.WaitedUs == RKG_MW_TIMEOUT_US && S.Writes == 1u,
        "AS2 UPDATE 写入后 AS_ACTIVE 不清零：TIMEOUT，After 1，等待 %u us", Ev.WaitedUs);
  Polls0 = S.Polls;
  Writes0 = S.Writes;
  Check(RkgMmuCmdRun(&W, 3u, RKG_MW_CMD_LOCK, HtMwPoll, HtMwWrite, &S, &Ev) == RKG_MW_SKIPPED && Ev.FirstSkip == 1u &&
        Ev.WaitedUs == 0u && S.Polls == Polls0 && S.Writes == Writes0,
        "之后别的 AS（AS3 LOCK）也跳过：不读等、不写，第一次跳过写原因");
  Check(RkgMmuCmdRun(&W, 3u, RKG_MW_CMD_UNLOCK, HtMwPoll, HtMwWrite, &S, &Ev) == RKG_MW_SKIPPED && Ev.FirstSkip == 0u &&
        W.Skipped == 2u, "第二次跳过只计数（共 %u 次）", W.Skipped);

  // 6. 慢等待行最多 RKG_MW_SLOW_LOG_MAX 行
  memset(&W, 0, sizeof(W));
  memset(&S, 0, sizeof(S));
  memset(&R, 0, sizeof(R));
  for (i = 0; i < 12u; i++) {
    S.BusyUs = 10000u + i * 1000u;
    (void)RkgMmuCmdRun(&W, 1u, RKG_MW_CMD_LOCK, HtMwPoll, HtMwWrite, &S, &Ev);
    R.SlowLogs += Ev.SlowLog;
  }
  Check(R.SlowLogs == RKG_MW_SLOW_LOG_MAX && W.SlowLogged == RKG_MW_SLOW_LOG_MAX && W.MaxWaitUs == 21000u,
        "12 次递增的慢等待只写 %u 行，最大值照常更新到 %u us", R.SlowLogs, W.MaxWaitUs);

  // 7. 命令名与"分页包要不要压住"的真值表
  Check(strcmp(RkgMmuCmdName(RKG_MW_CMD_UPDATE), "UPDATE") == 0 && strcmp(RkgMmuCmdName(RKG_MW_CMD_LOCK), "LOCK") == 0 &&
        strcmp(RkgMmuCmdName(RKG_MW_CMD_UNLOCK), "UNLOCK") == 0 && strcmp(RkgMmuCmdName(0u), "?") == 0 &&
        strcmp(RkgMmuCmdName(4u), "?") == 0, "命令名：1 UPDATE、2 LOCK、3 UNLOCK，0（NOP）与 4 回 ?");
  Check(RkgMmuPagingMustWait(0u, 0u) == 0u && RkgMmuPagingMustWait(0u, 1u) == 0u && RkgMmuPagingMustWait(1u, 1u) == 0u &&
        RkgMmuPagingMustWait(1u, 0u) == 1u, "VM 不占 AS 或 TLB 失效成功：照常报完成；发了失效命令而失败：压到复位之后");

  // 8. AS0（MCU 的地址空间）与用户 AS 共用同一份等待状态：AS0 的 UPDATE 超时同样标记 MMU 无响应、只请求一次复位，
  //    之后 AS0 与用户 AS 的命令都跳过；软复位之后清标记，AS0 的 UPDATE 照常完成
  memset(&W, 0, sizeof(W));
  memset(&S, 0, sizeof(S));
  memset(&R, 0, sizeof(R));
  S.Hung = 1u;
  (void)RkgMmuCmdRun(&W, 0u, RKG_MW_CMD_UPDATE, HtMwPoll, HtMwWrite, &S, &Ev);
  HtMwCount(&R, &Ev);
  (void)RkgMmuCmdRun(&W, 0u, RKG_MW_CMD_UPDATE, HtMwPoll, HtMwWrite, &S, &Ev);
  HtMwCount(&R, &Ev);
  (void)RkgMmuCmdRun(&W, 4u, RKG_MW_CMD_LOCK, HtMwPoll, HtMwWrite, &S, &Ev);
  HtMwCount(&R, &Ev);
  Check(R.Timeouts == 1u && R.ResetRequests == 1u && W.Stuck == 1u && W.StuckAs == 0u && W.StuckAfter == 1u,
        "AS0 UPDATE 写入后不清零：标记 MMU 无响应（AS%u），只请求一次复位（%u 次）", W.StuckAs, R.ResetRequests);
  Check(R.Skips == 2u && R.FirstSkips == 1u && S.Writes == 1u,
        "之后 AS0 与 AS4 的命令跳过 %u 条、原因行 %u 行，AS_COMMAND 只写了 %u 次", R.Skips, R.FirstSkips, S.Writes);
  S.Hung = 0u;
  memset(S.BusyUntil, 0, sizeof(S.BusyUntil));
  Check(RkgMmuWaitClear(&W, &Skipped) == 1u && Skipped == 2u &&
        RkgMmuCmdRun(&W, 0u, RKG_MW_CMD_UPDATE, HtMwPoll, HtMwWrite, &S, &Ev) == RKG_MW_OK,
        "软复位后清标记（跳过 %u 条），AS0 UPDATE 照常完成", Skipped);
}

// ---- vmgate.h：地址空间操作能否写硬件、能否当场放页（vm.c 的 RkgVmHwEnter 用同一份） ----------------------------------
// 期望值按 vmgate.h 文件头的三条规则逐条写出（不调被测函数）
static uint32_t
HtVmHwWant (const RKG_VMHW_IN *In)
{
  if (In->TdrActive && In->TdrStage >= 2u && In->TdrStage <= 6u) {
    if (In->TdrStage >= 4u && !In->TdrFailed) {
      return RKG_VMHW_HALTED;                        // 复位线程在 ⑤～⑦：软复位已做完，AS 寄存器已清
    }
    return RKG_VMHW_STALE;                           // 复位线程在 ②③④，或复位已失败
  }
  if (!In->HwOn) {
    return RKG_VMHW_HALTED;
  }
  if (In->HwBroken) {
    return RKG_VMHW_STALE;
  }
  if (In->EngineState == RKG_VMHW_ENG_OFF || In->EngineState == RKG_VMHW_ENG_SUSPENDED) {
    return RKG_VMHW_HALTED;
  }
  if (In->EngineState == RKG_VMHW_ENG_READY || In->EngineState == RKG_VMHW_ENG_RESETTING) {
    return In->AsEnabled ? RKG_VMHW_OK : RKG_VMHW_HALTED;
  }
  return RKG_VMHW_STALE;
}

static RKG_VMHW_IN
HtVmHwIn (uint32_t Active, uint32_t Stage, uint32_t Failed, uint32_t Eng, uint32_t HwOn, uint32_t Broken,
          uint32_t AsEn)
{
  RKG_VMHW_IN In;

  In.TdrActive = Active;
  In.TdrStage = Stage;
  In.TdrFailed = Failed;
  In.EngineState = Eng;
  In.HwOn = HwOn;
  In.HwBroken = Broken;
  In.AsEnabled = AsEn;
  return In;
}

void
TestVmHwGate (void)
{
  RKG_VMHW_IN In;
  uint32_t    Bad = 0;
  uint32_t    Rows = 0;
  uint32_t    Stage, Failed, Eng, HwOn, Broken, AsEn, Active;
  uint32_t    i;

  Section("KMD-MEM-VM vm hw gate");

  // 1. 全表：TDR 窗口内外 × Stage 0～8 × Failed × 引擎状态（含不认识的 5）× 上电 × 判死 × AS 已启用
  for (Active = 0; Active < 2u; Active++) {
    for (Stage = 0; Stage <= 8u; Stage++) {
      for (Failed = 0; Failed < 2u; Failed++) {
        for (Eng = 0; Eng <= 5u; Eng++) {
          for (HwOn = 0; HwOn < 2u; HwOn++) {
            for (Broken = 0; Broken < 2u; Broken++) {
              for (AsEn = 0; AsEn < 2u; AsEn++) {
                In = HtVmHwIn(Active, Stage, Failed, Eng, HwOn, Broken, AsEn);
                Rows++;
                Bad += RkgVmHwDecide(&In) != HtVmHwWant(&In);
              }
            }
          }
        }
      }
    }
  }
  Check(Bad == 0 && Rows == 2u * 9u * 2u * 6u * 2u * 2u * 2u, "全表 %u 行与三条规则逐行一致（不一致 %u）", Rows, Bad);

  // 2. 复位线程在 ②～⑦ 里（Stage 2～6）只看复位进行到哪一步；Stage 0、1、7、8 按通常规则判
  Bad = 0;
  for (Stage = 2; Stage < 4u; Stage++) {
    In = HtVmHwIn(1u, Stage, 0u, RKG_VMHW_ENG_RESETTING, 1u, 0u, 1u);
    Bad += RkgVmHwDecide(&In) != RKG_VMHW_STALE;
  }
  Check(Bad == 0, "复位线程在 ②③④（Stage 2～3，组还在槽上或正在软复位）：不写硬件、不放页");
  In = HtVmHwIn(1u, 4u, 1u, RKG_VMHW_ENG_RESETTING, 1u, 0u, 1u);
  Check(RkgVmHwDecide(&In) == RKG_VMHW_STALE, "④ 失败（软复位与 CRU 硬复位都没成功）后 Stage 照样走到 4：仍判可能在运行");
  In = HtVmHwIn(1u, 4u, 0u, RKG_VMHW_ENG_READY, 1u, 0u, 1u);
  Check(RkgVmHwDecide(&In) == RKG_VMHW_HALTED, "复位线程在 ⑤～⑦ 里：即使引擎读作 READY，也只按复位步骤判（已停）");
  In = HtVmHwIn(1u, 7u, 0u, RKG_VMHW_ENG_RESETTING, 1u, 0u, 1u);
  Check(RkgVmHwDecide(&In) == RKG_VMHW_OK, "清理期（Stage 7、RESETTING、AS0 已启用、门可取）：照常写硬件，MCU 窗口发 LOCK/UNLOCK");
  In = HtVmHwIn(1u, 1u, 0u, RKG_VMHW_ENG_OFF, 1u, 0u, 1u);
  Check(RkgVmHwDecide(&In) == RKG_VMHW_HALTED, "引擎不是 READY 时 ResetFromTimeout 跳过硬件步骤、Stage 停在 1：按通常规则（OFF 已停）");

  // 3. 按 ddi.c RkgDxgkResetFromTimeout 与 reset.c RkgResetSteps 的步骤次序回放一轮成功的整卡 TDR。开发板实测
  //   （HwSch = 2、gpudiag engine fault 1）的完成行 "tdr: ResetFromTimeout done in 5032 us (stage 4, ...)"
  //    是复位拆在两个 DDI 里时的取值；现在 ②～⑦ 都在 ResetFromTimeout 内做完，完成行的 stage 是 7，下表按此写。
  {
    static const struct { uint32_t Active, Stage, Failed, Eng, AsEn, Want; const char *What; } Replay[] = {
      { 0u, 8u, 0u, RKG_VMHW_ENG_READY,     1u, RKG_VMHW_OK,     "TDR 之前：READY" },
      { 1u, 0u, 0u, RKG_VMHW_ENG_READY,     1u, RKG_VMHW_OK,     "ResetFromTimeout 入口置 Tdr.Active，独占之前别的线程照常持共享" },
      { 1u, 1u, 0u, RKG_VMHW_ENG_RESETTING, 1u, RKG_VMHW_OK,     "① 取门独占、RESETTING（复位线程此时不做 VM 操作）" },
      { 1u, 2u, 0u, RKG_VMHW_ENG_RESETTING, 1u, RKG_VMHW_STALE,  "②③ 终止组（stage 2）" },
      { 1u, 3u, 0u, RKG_VMHW_ENG_RESETTING, 1u, RKG_VMHW_STALE,  "④ MCU 停与软复位（stage 3）" },
      { 1u, 4u, 0u, RKG_VMHW_ENG_RESETTING, 0u, RKG_VMHW_HALTED, "⑤ 收回全部 AS（stage 4）" },
      { 1u, 5u, 0u, RKG_VMHW_ENG_RESETTING, 1u, RKG_VMHW_HALTED, "⑥ 固件重载、AS0 重新启用（stage 5）" },
      { 1u, 6u, 0u, RKG_VMHW_ENG_RESETTING, 1u, RKG_VMHW_HALTED, "⑦ 槽清空（stage 6）" },
      { 1u, 7u, 0u, RKG_VMHW_ENG_RESETTING, 1u, RKG_VMHW_OK,     "ResetFromTimeout 放门返回，系统清理期（stage 7）" },
      { 1u, 8u, 0u, RKG_VMHW_ENG_READY,     1u, RKG_VMHW_OK,     "RestartFromTimeout ⑧ READY、Tdr.Active 还没清（stage 8）" },
      { 0u, 8u, 0u, RKG_VMHW_ENG_READY,     1u, RKG_VMHW_OK,     "RestartFromTimeout 清 Tdr.Active" },
    };

    Bad = 0;
    for (i = 0; i < sizeof(Replay) / sizeof(Replay[0]); i++) {
      In = HtVmHwIn(Replay[i].Active, Replay[i].Stage, Replay[i].Failed, Replay[i].Eng, 1u, 0u, Replay[i].AsEn);
      if (RkgVmHwDecide(&In) != Replay[i].Want) {
        printf("    replay row %u (%s): got %s\n", i, Replay[i].What, RkgVmHwName(RkgVmHwDecide(&In)));
        Bad++;
      }
    }
    Check(Bad == 0, "整卡 TDR 的 11 个时刻按步骤回放：②③④ 不放页，⑤～⑦ 只改簿记、可放页，清理期起照常写硬件");
  }

  // 4. 窗口外的几种情形
  In = HtVmHwIn(0u, 8u, 0u, RKG_VMHW_ENG_LOST, 1u, 0u, 1u);
  Check(RkgVmHwDecide(&In) == RKG_VMHW_STALE, "LOST（复位失败后的状态）：GPU 可能仍在运行");
  In = HtVmHwIn(0u, 8u, 0u, RKG_VMHW_ENG_OFF, 1u, 0u, 1u);
  Check(RkgVmHwDecide(&In) == RKG_VMHW_HALTED, "引擎 OFF：停止时已关 AS，只改簿记、可放页");
  In = HtVmHwIn(0u, 8u, 0u, RKG_VMHW_ENG_SUSPENDED, 1u, 0u, 1u);
  Check(RkgVmHwDecide(&In) == RKG_VMHW_HALTED, "引擎 SUSPENDED：挂起时已关全部用户 AS");
  In = HtVmHwIn(0u, 8u, 0u, RKG_VMHW_ENG_READY, 1u, 1u, 1u);
  Check(RkgVmHwDecide(&In) == RKG_VMHW_STALE, "硬件判死（软复位超时）：不写寄存器、不放页");
  In = HtVmHwIn(0u, 8u, 0u, RKG_VMHW_ENG_READY, 0u, 0u, 1u);
  Check(RkgVmHwDecide(&In) == RKG_VMHW_HALTED, "已下电：GPU 不再访存");
  In = HtVmHwIn(0u, 8u, 0u, RKG_VMHW_ENG_READY, 1u, 0u, 0u);
  Check(RkgVmHwDecide(&In) == RKG_VMHW_HALTED, "AS0 没有启用（软复位清掉 AS0、固件还没重载）：MCU 不经 AS0 访存");
  In = HtVmHwIn(0u, 8u, 0u, 5u, 1u, 0u, 1u);
  Check(RkgVmHwDecide(&In) == RKG_VMHW_STALE, "不认识的引擎状态 5：按可能仍在运行处理");

  // 5. 判定与分页包：GPU 可能仍在运行而 VM 占着 AS 时，RkgVmFlushRange 报"需要失效而没做成"，分页包压到复位之后
  Check(RkgMmuPagingMustWait(1u, 0u) == 1u && RkgMmuPagingMustWait(0u, 1u) == 0u,
        "STALE → Flushed = 1、失败 → 压到复位之后；HALTED → Flushed = 0 → 照常报完成");
  Check(strcmp(RkgVmHwName(RKG_VMHW_OK), "ok") == 0 && strcmp(RkgVmHwName(RKG_VMHW_HALTED), "gpu halted") == 0 &&
        strcmp(RkgVmHwName(RKG_VMHW_STALE), "gpu may still run") == 0 && strcmp(RkgVmHwName(3u), "?") == 0,
        "判定名：ok / gpu halted / gpu may still run，越界回 ?");
}

// =====================================================================================================================
// KMD-MEM-VM mmu as disable（mmuwait.h 的 RkgMmuAsDisableRun：vm.c 的 RkgAsDisable 用同一份）
//   用户 AS 停用的次序：关故障中断位 → 置 UNMAPPED 并 UPDATE → 清缓存；UPDATE 失败不清缓存；清缓存失败时
//   Unmapped 仍为 1。替身回调按调用次序记下步骤与收到的 AS 号。AS 号取开发板实测的出错 AS（内核日志
//   "E vm: unhandled page fault in AS2 (vm 66) at va 0000000000000000: status 047002c2"）与最后一个用户 AS 槽 7
//   （AS_PRESENT = 0xFF，GPU_AS_COUNT = 8）。
// =====================================================================================================================
#define HT_AO_IRQ    1u
#define HT_AO_UNMAP  2u
#define HT_AO_FLUSH  3u

typedef struct _HT_AO_SIM {
  uint32_t Steps[8];             // 调用次序（HT_AO_*）
  uint32_t StepAs[8];            // 每一步收到的 AS 号
  uint32_t N;
  uint32_t UnmapFail;            // 1 = Unmap 回失败（AS 命令超时）
  uint32_t FlushFail;            // 1 = Flush 回失败（清缓存超时）
} HT_AO_SIM;

static void
HtAoRec (HT_AO_SIM *S, uint32_t Step, uint32_t As)
{
  if (S->N < 8u) {
    S->Steps[S->N] = Step;
    S->StepAs[S->N] = As;
  }
  S->N++;
}

static void
HtAoIrq (void *Ctx, uint32_t As)
{
  HtAoRec((HT_AO_SIM *)Ctx, HT_AO_IRQ, As);
}

static uint32_t
HtAoUnmap (void *Ctx, uint32_t As)
{
  HtAoRec((HT_AO_SIM *)Ctx, HT_AO_UNMAP, As);
  return ((HT_AO_SIM *)Ctx)->UnmapFail;
}

static uint32_t
HtAoFlush (void *Ctx, uint32_t As)
{
  HtAoRec((HT_AO_SIM *)Ctx, HT_AO_FLUSH, As);
  return ((HT_AO_SIM *)Ctx)->FlushFail;
}

// 跑一次停用，回 1 = 次序是 Want[0..WantN)、每一步收到的 AS 都是 As
static uint32_t
HtAoRun (uint32_t As, uint32_t UnmapFail, uint32_t FlushFail, const uint32_t *Want, uint32_t WantN, RKG_ASOFF_OUT *Out,
         uint32_t *Ret)
{
  HT_AO_SIM S;
  uint32_t  i;

  memset(&S, 0, sizeof(S));
  memset(Out, 0xA5, sizeof(*Out));                  // 出参先填垃圾值：核对函数自己填全
  S.UnmapFail = UnmapFail;
  S.FlushFail = FlushFail;
  *Ret = RkgMmuAsDisableRun(&S, As, HtAoIrq, HtAoUnmap, HtAoFlush, Out);
  if (S.N != WantN) {
    return 0;
  }
  for (i = 0; i < WantN; i++) {
    if (S.Steps[i] != Want[i] || S.StepAs[i] != As) {
      return 0;
    }
  }
  return 1;
}

static int
HtAoAscii (const char *Str)
{
  for (; *Str != 0; Str++) {
    if ((unsigned char)*Str < 0x20u || (unsigned char)*Str > 0x7Eu) {
      return 0;
    }
  }
  return 1;
}

void
TestMmuAsDisable (void)
{
  static const uint32_t All[3] = { HT_AO_IRQ, HT_AO_UNMAP, HT_AO_FLUSH };
  static const uint32_t NoFlush[2] = { HT_AO_IRQ, HT_AO_UNMAP };
  RKG_ASOFF_OUT Out;
  uint32_t      Ret = 0;
  uint32_t      Seq;
  const char   *N0, *N1, *N2;

  Section("KMD-MEM-VM mmu as disable");

  // 1. 开发板实测的出错 AS2，三步都成功
  Seq = HtAoRun(2u, 0u, 0u, All, 3u, &Out, &Ret);
  Check(Seq && Ret == RKG_ASOFF_OK && Out.Result == RKG_ASOFF_OK && Out.Unmapped == 1u,
        "AS2 都成功：IrqOff(2) → Unmap(2) → Flush(2)，结论成功，Unmapped = 1（ret %u unmapped %u）", Ret, Out.Unmapped);

  // 2. AS2，UPDATE(UNMAPPED) 失败（AS 命令超时）：不清缓存
  Seq = HtAoRun(2u, 1u, 0u, NoFlush, 2u, &Out, &Ret);
  Check(Seq && Ret == RKG_ASOFF_UNMAP_FAILED && Out.Result == RKG_ASOFF_UNMAP_FAILED && Out.Unmapped == 0u,
        "AS2 Unmap 失败：IrqOff → Unmap，没有 Flush，结论 UNMAPPED failed，Unmapped = 0（ret %u unmapped %u）", Ret,
        Out.Unmapped);

  // 3. AS2，UPDATE 成功、清缓存失败（清缓存超时）：硬件 AS 已是 UNMAPPED
  Seq = HtAoRun(2u, 0u, 1u, All, 3u, &Out, &Ret);
  Check(Seq && Ret == RKG_ASOFF_FLUSH_FAILED && Out.Result == RKG_ASOFF_FLUSH_FAILED && Out.Unmapped == 1u,
        "AS2 Flush 失败：IrqOff → Unmap → Flush，结论 cache flush failed，Unmapped = 1（ret %u unmapped %u）", Ret,
        Out.Unmapped);

  // 4. 最后一个用户 AS 槽 7：每个回调收到的都是 7
  Seq = HtAoRun(7u, 0u, 0u, All, 3u, &Out, &Ret);
  Check(Seq && Ret == RKG_ASOFF_OK && Out.Unmapped == 1u, "AS7 都成功：三个回调收到的 AS 都是 7");

  // 5. 两步都会失败时只报 Unmap 的失败：Flush 不调
  Seq = HtAoRun(2u, 1u, 1u, NoFlush, 2u, &Out, &Ret);
  Check(Seq && Ret == RKG_ASOFF_UNMAP_FAILED && Out.Unmapped == 0u, "Unmap 与 Flush 都会失败：只调到 Unmap，结论 UNMAPPED failed");

  // 6. 结论名字串：非空、互不相同、纯 ASCII（进日志），越界回 ?
  N0 = RkgMmuAsOffName(RKG_ASOFF_OK);
  N1 = RkgMmuAsOffName(RKG_ASOFF_UNMAP_FAILED);
  N2 = RkgMmuAsOffName(RKG_ASOFF_FLUSH_FAILED);
  Check(N0[0] != 0 && N1[0] != 0 && N2[0] != 0 && strcmp(N0, N1) != 0 && strcmp(N0, N2) != 0 && strcmp(N1, N2) != 0 &&
        HtAoAscii(N0) && HtAoAscii(N1) && HtAoAscii(N2) && strcmp(RkgMmuAsOffName(3u), "?") == 0,
        "结论名：%s / %s / %s，互不相同、纯 ASCII，越界回 ?", N0, N1, N2);
}

// =====================================================================================================================
// vopmmu-window（vop_mmu 的寄存器窗口并入 GPU 节点）：第 20 块内存的识别（header-only vopmmu.h，
//   device.c 的 GpuParseResources 用同一份）。真实输入按测试表的 _CRS 顺序：前 19 块（GPU、六块显示窗口、八个视频
//   单元的十块窗口、DP0 0xFDE50000/0x4000）+ 第 20 块 vop_mmu 0xFDD97E00/0x200 + 第 21、22 块 RGA3 两核，随后 30 个中断（acpi/gpu0-ssdt.asl
//   原样）。识别的期望值取自设备树 iommu@fdd97e00 与 _CRS 声明的值；这一节的板上探测读数（开发板原文）
//   要等阶段 1 上板才有，识别没有它可用的输入，寄存器偏移常量按 Armbian 已取的读数核对。
// =====================================================================================================================

// 现行测试表的 52 个描述符：与 VidFillRga3Crs 相同（22 块内存，第 20 块 vop_mmu 0xFDD97E00/0x200 排在 DP0 之后、
//   RGA3 两核之前，随后 30 个中断；acpi/gpu0-ssdt.asl 的 _CRS 原样）
static void
VopMmuFillCrs (RKG_DISP_RES *R)
{
  VidFillRga3Crs(R);
}

void
TestVopMmuWindow (void)
{
  RKG_DISP_RES     R[52];
  RKG_VOPMMU_WIN   W;
  RKG_DISP_WIN_RES Win;
  RKG_VID_WIN_RES  V;
  uint32_t         I;

  Section("KMD-MEM-SCAN.T4 vopmmu-window");

  // 1. 19 块内存的表（18 块 + 第 19 块 DP0，28 路中断）：vop_mmu 不在，不认，也没有长度不足块——
  //    按缺块处理，调用者按固定地址 0xFDD97E00 自映射；同一份输入的显示判定不变。
  VidFillJpegeCrs(R);
  for (I = 46u; I > 18u; I--) {
    R[I] = R[I - 1u];
  }
  VidFill(R, 18, RKG_DISP_RES_MEMORY, 0xFDE50000ull, 0x00004000u);
  Check(RkgVopMmuCalcWinFromRes(47u, R, &W) == 0u && W.Have == 0u && W.Index == RKG_VOPMMU_WIN_NONE &&
        W.Pa == 0u && W.Len == 0u && W.ShortIndex == RKG_VOPMMU_WIN_NONE && W.ShortLen == 0u,
        "[test table before vopmmu] 19 memories (DP0 at resource 19): no vopmmu block, treated as missing "
        "(self-mapped at the fixed address), nothing reported as short");
  Check(RkgDispCalcWinFromRes(47u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 18u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u,
        "the same table: display judgement unchanged, six windows from the first 7 memories "
        "(MemCount 18 = every memory except the GPU registers)");

  // 2. 现行测试表 22 块内存 + 30 路中断：第 20 块（下标 19）vop_mmu 0xFDD97E00/0x200 按基址与长度认出，基址与
  //    长度取自表，其后的 RGA3 两块不影响它；同一份输入的显示判定不变，视频识别数到 22 块、vdec0 照常。
  VopMmuFillCrs(R);
  Check(RKG_VOPMMU_WIN_PHYS == 0xFDD97E00ull && RKG_VOPMMU_WIN_LEN == 0x200u &&
        RkgVopMmuCalcWinFromRes(52u, R, &W) == 1u && W.Have == 1u && W.Index == 19u &&
        W.Pa == 0xFDD97E00ull && W.Len == 0x200u && W.ShortIndex == RKG_VOPMMU_WIN_NONE && W.ShortLen == 0u,
        "[test table] 22 memories with vopmmu 0xfdd97e00/200 at resource 20 (index 19): recognized by base and "
        "length, not by block number");
  Check(RkgDispCalcWinFromRes(52u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 21u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u,
        "the same table: display judgement unchanged (the vopmmu block sits after DP0, the first 7 are untouched, "
        "MemCount counts every memory except the GPU registers)");
  Check(RkgVidCalcWinFromRes(52u, R, &V) == 1u && V.HaveWindow == 1u && V.Pa == 0xFDC38000ull &&
        V.MemCount == 22u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "the same table: video recognition still finds vdec0, counts 22 memories and treats vopmmu as known "
        "(no unknown block, like DP0)");

  // 3. 长度 0x100：盖不住组 1（0xFDD97F00 的寄存器到窗口 +0x1FF），不合格，按缺块处理（自映射），第一个长度不足
  //    块的位置与长度写进 ShortIndex/ShortLen 供调用者写日志。
  VopMmuFillCrs(R);
  VidFill(R, 19, RKG_DISP_RES_MEMORY, 0xFDD97E00ull, 0x00000100u);
  Check(RkgVopMmuCalcWinFromRes(52u, R, &W) == 0u && W.Have == 0u && W.Index == RKG_VOPMMU_WIN_NONE &&
        W.Pa == 0u && W.Len == 0u && W.ShortIndex == 19u && W.ShortLen == 0x100u,
        "vopmmu shorter than 0x200 (resource 20 length 0x100): not recognized and treated as a missing block, "
        "resource 20 reported as short");

  // 4. 长度更大（0x300）：认出，映射长度取资源上的原值（视频窗口的同一条规则）。
  VopMmuFillCrs(R);
  VidFill(R, 19, RKG_DISP_RES_MEMORY, 0xFDD97E00ull, 0x00000300u);
  Check(RkgVopMmuCalcWinFromRes(52u, R, &W) == 1u && W.Have == 1u && W.Index == 19u &&
        W.Pa == 0xFDD97E00ull && W.Len == 0x300u,
        "vopmmu longer than 0x200 (resource 20 length 0x300): recognized with the resource's own length");

  // 5. 出现两次：取第一块长度足够的，重复的第二块不报长度不足。
  VopMmuFillCrs(R);
  VidFill(R, 51, RKG_DISP_RES_MEMORY, 0xFDD97E00ull, 0x00000200u);
  Check(RkgVopMmuCalcWinFromRes(52u, R, &W) == 1u && W.Index == 19u && W.Pa == 0xFDD97E00ull && W.Len == 0x200u &&
        W.ShortIndex == RKG_VOPMMU_WIN_NONE,
        "vopmmu listed twice (resources 20 and 52): the first one is taken, the duplicate is ignored");

  // 6. 块序无关：把第 20 块的位置换成中断、块挪到全部中断之后（下标 51），照常按基址认出。
  VopMmuFillCrs(R);
  VidFill(R, 19, 2u, 0, 0);
  VidFill(R, 51, RKG_DISP_RES_MEMORY, 0xFDD97E00ull, 0x00000200u);
  Check(RkgVopMmuCalcWinFromRes(52u, R, &W) == 1u && W.Index == 51u && W.Pa == 0xFDD97E00ull,
        "the vopmmu block placed after the interrupts (index 51) is still recognized: the scan covers every "
        "descriptor by base, not by block number");

  // 7. 空表、个数 0 与空数组：不认，不越界读。
  Check(RkgVopMmuCalcWinFromRes(0u, R, &W) == 0u && W.Have == 0u && W.Index == RKG_VOPMMU_WIN_NONE &&
        W.ShortIndex == RKG_VOPMMU_WIN_NONE,
        "empty resource list (count 0): nothing recognized, no read past the array");
  Check(RkgVopMmuCalcWinFromRes(52u, 0, &W) == 0u && W.Have == 0u,
        "null descriptor array: nothing recognized, no read");

  // 8. 寄存器偏移与组跨度按 Armbian 的实测读数（开发板原文）：两组在 0xFDD97E00 与
  //    +0x100，五个寄存器在组内 0x00/0x04/0x1C/0x20/0x24，VOP2 的 SYS_CTRL_AXI_LUT_CTRL_IMD 在主窗 +0x24。
  Check(RKG_VOPMMU_WIN_PHYS == 0xFDD97E00ull && RKG_VOPMMU_GROUP_STRIDE == 0x100u &&
        RKG_VOPMMU_GROUP_COUNT == 2u &&
        RKG_VOPMMU_REG_DTE_ADDR == 0x000u && RKG_VOPMMU_REG_STATUS == 0x004u &&
        RKG_VOPMMU_REG_INT_MASK == 0x01Cu && RKG_VOPMMU_REG_INT_STATUS == 0x020u &&
        RKG_VOPMMU_REG_AUTO_GATING == 0x024u && RKG_VOPMMU_VOP2_AXI_LUT_CTRL == 0x024u,
        "[board armbian e647] the offsets match the Armbian readings: group 1 at group 0 + 0x100, the five "
        "registers at 0x00/0x04/0x1c/0x20/0x24 within a group, vop2 axi_lut_ctrl at the main window + 0x24");
}

// =====================================================================================================================
// vopmmu plan（光圈的 IOVA 规划与页表对象的纯函数）：规划（基址、恒等窗口与目录项范围）、光圈内的
//   范围与页下标、翻页的首末页核对、恢复分类与强制复位的判定（driver/vopmmu_calc.c；页表对象 driver/vopmmu.c 填表
//   用同一份）。期望值取自规划与分类两段（已用脚本算出）与开发板原文：Armbian 的
//   STATUS 0x19/0x30B 与 DTE_ADDR 0xDE406000、打开分页时的页错误 0xE69D0800（dte_index 0x39a、pte_index 0x1d0），
//   4K 开机的 FwScanPa 0xE5D10000 + 0x1FA4000，Windows 下固件交来的 STATUS 0x18 与 DTE_ADDR 0。
// =====================================================================================================================
void
TestVopMmuPlan (void)
{
  RKG_VOPMMU_PLAN P;
  uint32_t        Dir;
  uint32_t        Pte;
  uint64_t        Iova;
  uint32_t        Ent[3];

  Section("KMD-MEM-SCAN.T5 vopmmu plan");

  // 1. 规划的范围、目录项张数与固定区间（IOVA 划分表）。
  Check(RKG_VOPMMU_PAGE_SIZE == 0x1000u && RKG_VOPMMU_PT_ENTRIES == 1024u &&
        RKG_VOPMMU_PT_SPAN == 0x400000u && RKG_VOPMMU_DIR_ENTRIES == 1024u &&
        RKG_VOPMMU_APERTURE_SIZE == 0x40000000u && RKG_VOPMMU_APERTURE_PAGES == 262144u &&
        RKG_VOPMMU_APERTURE_TABLES == 256u && RKG_VOPMMU_SELF_SIZE == 0x4000000u &&
        RKG_VOPMMU_RESV_SIZE == 0x400000u && RKG_VOPMMU_CURSOR_BASE == 0x400000u &&
        RKG_VOPMMU_CURSOR_SIZE == 0x10000u && RKG_VOPMMU_LUT_BASE == 0x410000u &&
        RKG_VOPMMU_LUT_SIZE == 0x1D000u && RKG_VOPMMU_BS_BASE == 0x1000000u &&
        RKG_VOPMMU_BS_MAX == 0x3000000u,
        "aperture 1 GiB = 262144 pages = 256 page tables of 4 MiB; the driver ranges sit in [0, 64 MiB): reserved "
        "4 MiB, cursor 64 KiB at 0x400000, 3D tables 0x410000..0x42cfff, blue screen at 0x1000000 up to 48 MiB");

  // 2. 开发板实测的 1080p 固件窗口：B = 0x40000000，恒等窗口 3 个目录项
  //    0x39D～0x39F。
  Check(RkgVopMmuCalcPlan(0xE76E0000ull, 0x7E9000ull, &P) == 1u &&
        P.ApertureBase == 0x40000000ull && P.ApertureDirFirst == 0x100u &&
        P.AperturePages == 262144u && P.ApertureTables == 256u &&
        P.Identity == 1u && P.IdDirFirst == 0x39Du && P.IdDirLast == 0x39Fu,
        "[board] fw 0xe76e0000 + 0x7e9000 (1080p): base 0x40000000, identity entries 0x39d..0x39f (3)");

  // 3. 4K 窗口的设想值：9 个目录项 0x39D～0x3A5。
  Check(RkgVopMmuCalcPlan(0xE76E0000ull, 0x1FA4000ull, &P) == 1u &&
        P.ApertureBase == 0x40000000ull && P.Identity == 1u &&
        P.IdDirFirst == 0x39Du && P.IdDirLast == 0x3A5u,
        "fw 0xe76e0000 + 0x1fa4000 (4K): identity entries 0x39d..0x3a5 (9)");

  // 4. 4K 开机的实际读数（开发板原文：宽 3840、高 2160、行距 15360、FwScanPa 0xE5D10000）：
  //    B = 0x40000000，恒等窗口 0x397～0x39F。
  Check(RkgVopMmuCalcPlan(0xE5D10000ull, 0x1FA4000ull, &P) == 1u &&
        P.ApertureBase == 0x40000000ull && P.Identity == 1u &&
        P.IdDirFirst == 0x397u && P.IdDirLast == 0x39Fu,
        "[board 4k takeover] fw 0xe5d10000 + 0x1fa4000 (pitch 15360 x 2160): base 0x40000000, identity entries "
        "0x397..0x39f (9)");

  // 5. Armbian 打开分页时的页错误读数（开发板原文：Page fault at 0xE69D0800，dte_index 0x39a、
  //    pte_index 0x1d0）：固件帧缓冲起点 0xE69D0000 落在目录项 0x39A，页内下标 0x1d0 与换算一致。
  Check(RkgVopMmuCalcPlan(0xE69D0000ull, 0x7E9000ull, &P) == 1u && P.Identity == 1u &&
        P.IdDirFirst == 0x39Au && P.IdDirLast == 0x39Cu &&
        ((0xE69D0800ull >> 12) & 0x3FFu) == 0x1D0u,
        "[board armbian page fault] fw 0xe69d0000: first identity entry 0x39a and page offset 0x1d0, matching the "
        "kernel log dte_index 0x39a pte_index 0x1d0");

  // 6. 固件窗口与第一个候选相交：B 换到 0x80000000。
  Check(RkgVopMmuCalcPlan(0x41000000ull, 0x7E9000ull, &P) == 1u &&
        P.ApertureBase == 0x80000000ull && P.ApertureDirFirst == 0x200u &&
        P.Identity == 1u && P.IdDirFirst == 0x104u && P.IdDirLast == 0x105u,
        "fw 0x41000000 + 0x7e9000: base moved to 0x80000000 (identity entries stay 0x104..0x105)");

  // 7. 窗口跨两个候选的边界（末端 0x80FA4000）：B 换到 0xC0000000。
  Check(RkgVopMmuCalcPlan(0x7F000000ull, 0x1FA4000ull, &P) == 1u &&
        P.ApertureBase == 0xC0000000ull && P.ApertureDirFirst == 0x300u &&
        P.Identity == 1u && P.IdDirFirst == 0x1FCu && P.IdDirLast == 0x203u,
        "fw 0x7f000000 + 0x1fa4000 (end 0x80fa4000) crosses both lower candidates: base 0xC0000000, identity "
        "entries 0x1fc..0x203");

  // 8. 窗口落在驱动自管区内：不建恒等窗口，B 仍取 0x40000000。
  Check(RkgVopMmuCalcPlan(0x02000000ull, 0x7E9000ull, &P) == 1u &&
        P.ApertureBase == 0x40000000ull && P.Identity == 0u,
        "fw 0x02000000 inside the driver range [0, 64 MiB): no identity window, base 0x40000000");

  // 9. 没有固件帧缓冲（FwScanPa 0）：没有恒等窗口，B = 0x40000000；窗口越过
  //    4 GiB 同样不建（MST 是 32 位）。
  Check(RkgVopMmuCalcPlan(0ull, 0ull, &P) == 1u &&
        P.ApertureBase == 0x40000000ull && P.Identity == 0u && P.FwScanPa == 0u,
        "fw address 0 (no takeover): no identity window, base 0x40000000");
  Check(RkgVopMmuCalcPlan(0xFFFFF000ull, 0x2000ull, &P) == 1u && P.Identity == 0u,
        "fw window ending past 4 GiB: no identity window (the scan address register is 32-bit)");

  // 10. 光圈内的范围：总数等于光圈页数通过，多一页拒绝，页数 0 拒绝。
  Check(RkgVopMmuCalcApertureRange(0x10u, 3u) == 1u &&
        RkgVopMmuCalcApertureRange(0x3FFF0u, 0x10u) == 1u &&
        RkgVopMmuCalcApertureRange(0x3FFF0u, 0x11u) == 0u &&
        RkgVopMmuCalcApertureRange(0x40000u, 1u) == 0u &&
        RkgVopMmuCalcApertureRange(0x10u, 0u) == 0u,
        "offset 0x3fff0 + 16 pages = 262144 passes, one more page is rejected, offset past the end and zero pages "
        "are rejected");

  // 11. 区间映射（模拟页表）：B = 0x40000000、段内页偏移 0x10、3 页，PFN 0x123456 / 0xABCDEF / 0x1234567 的
  //     表项按第 2 版编码（期望值）；同区间撤下到哑页 0xE0000000。
  Check(RkgVopMmuCalcPlan(0xE76E0000ull, 0x7E9000ull, &P) == 1u, "plan for the mapping case: base 0x40000000");
  RkgVopMmuCalcPageIdx(&P, 0x10u, 0u, &Dir, &Pte, &Iova);
  Check(Dir == 0x100u && Pte == 0x10u && Iova == 0x40010000ull,
        "page 0 of offset 0x10: directory entry 0x100, page table index 0x10, iova 0x40010000");
  Ent[0] = RkgVopMmuCalcEnt(0x123456000ull);
  Ent[1] = RkgVopMmuCalcEnt(0xABCDEF000ull);
  Ent[2] = RkgVopMmuCalcEnt(0x1234567000ull);
  Check(Ent[0] == 0x23456107u && Ent[1] == 0xBCDEFA07u && Ent[2] == 0x34567217u,
        "three pages with pfn 0x123456/0xabcdef/0x1234567 encode to 0x23456107/0xbcdefa07/0x34567217");
  Ent[0] = RkgVopMmuCalcEnt(0xE0000000ull);
  Check(Ent[0] == 0xE0000007u,
        "unmapping the same range to the dummy page 0xe0000000 writes 0xe0000007 in every entry");

  // 12. 一段跨页表页：第 0x3FF 页在目录项 0x100 的末项，下一页是目录项 0x101 的第 0 项（4K 一帧 8100 页要跨 8 张）。
  RkgVopMmuCalcPageIdx(&P, 0x3FFu, 0u, &Dir, &Pte, &Iova);
  Check(Dir == 0x100u && Pte == 0x3FFu && Iova == 0x403FF000ull,
        "page 0x3ff: last entry of directory entry 0x100, iova 0x403ff000");
  RkgVopMmuCalcPageIdx(&P, 0x3FFu, 1u, &Dir, &Pte, &Iova);
  Check(Dir == 0x101u && Pte == 0u && Iova == 0x40400000ull,
        "the next page crosses into directory entry 0x101, page table index 0, iova 0x40400000");

  // 13. 翻页的首末页核对：首末页都已映射通过；首页是哑页、末页是哑页、表项无效都拒绝；
  //     地址与长度不在光圈内拒绝。
  {
    uint32_t E1 = RkgVopMmuCalcEnt(0x12345000ull);
    uint32_t E2 = RkgVopMmuCalcEnt(0xABCDE000ull);
    uint32_t ED = RkgVopMmuCalcEnt(0xE0000000ull);

    Check(RkgVopMmuCalcScanCheck(&P, 0x40000000ull, 0x7E9000ull, E1, E2, 0xE0000000ull) == RKG_VOPMMU_SCAN_OK,
          "both end entries mapped: the scan address is accepted");
    Check(RkgVopMmuCalcScanCheck(&P, 0x40000000ull, 0x7E9000ull, ED, E2, 0xE0000000ull) == RKG_VOPMMU_SCAN_DUMMY,
          "first entry points at the dummy page: rejected");
    Check(RkgVopMmuCalcScanCheck(&P, 0x40000000ull, 0x7E9000ull, E1, ED, 0xE0000000ull) == RKG_VOPMMU_SCAN_DUMMY,
          "last entry points at the dummy page: rejected");
    Check(RkgVopMmuCalcScanCheck(&P, 0x40000000ull, 0x7E9000ull, 0u, E2, 0xE0000000ull) == RKG_VOPMMU_SCAN_DUMMY,
          "first entry invalid (0): rejected");
    Check(RkgVopMmuCalcScanCheck(&P, 0x3FFFF000ull, 0x2000ull, E1, E2, 0xE0000000ull) == RKG_VOPMMU_SCAN_RANGE &&
          RkgVopMmuCalcScanCheck(&P, 0x7FFFF000ull, 0x2000ull, E1, E2, 0xE0000000ull) == RKG_VOPMMU_SCAN_RANGE &&
          RkgVopMmuCalcScanCheck(&P, 0x40000000ull, 0ull, E1, E2, 0xE0000000ull) == RKG_VOPMMU_SCAN_RANGE,
          "below the base, across the tail and zero length: rejected as out of range");
    Check(RkgVopMmuCalcScanCheck(&P, 0x7FF00000ull, 0x100000ull, E1, E2, 0xE0000000ull) == RKG_VOPMMU_SCAN_OK,
          "a 1 MiB surface ending exactly at the aperture end is accepted");
  }

  // 14. 恢复分类（恢复分类用例）：STATUS 0x19 且目录一致 → 保持；0x18、DTE 0 → 打开；
  //     STATUS 0x19 而目录不同 → 换目录；组 0 保持、组 1 打开两种动作各自独立。
  Check(RkgVopMmuCalcRestore(0x19u, 0x4BF1D000u, 0x4BF1D000ull) == RKG_VOPMMU_RESTORE_KEEP,
        "status 0x19 with the same directory: keep");
  Check(RkgVopMmuCalcRestore(0x18u, 0u, 0x4BF1D000ull) == RKG_VOPMMU_RESTORE_OPEN,
        "status 0x18 (paging off) with dte 0: open");
  Check(RkgVopMmuCalcRestore(0x19u, 0xDE406000u, 0x4BF1D000ull) == RKG_VOPMMU_RESTORE_SWITCH,
        "status 0x19 with another directory: switch the table");
  Check(RkgVopMmuCalcRestore(0x19u, 0xDE406000u, 0xDE406000ull) == RKG_VOPMMU_RESTORE_KEEP &&
        RkgVopMmuCalcRestore(0x18u, 0u, 0xDE406000ull) == RKG_VOPMMU_RESTORE_OPEN,
        "[board armbian] group 0 0x19/0xde406000 keeps, group 1 0x18/0 opens");
  Check(RkgVopMmuCalcRestore(0x30Bu, 0xDE406000u, 0x4BF1D000ull) == RKG_VOPMMU_RESTORE_SWITCH,
        "[board armbian] group 1 status 0x30b (paging on, page fault state not cleared) with another directory: "
        "switch the table");
  Check(RkgVopMmuCalcRestore(0x19u, 0x08E67100u, 0x108E67000ull) == RKG_VOPMMU_RESTORE_KEEP &&
        RkgVopMmuCalcRestore(0x19u, 0x08E67000u, 0x108E67000ull) == RKG_VOPMMU_RESTORE_SWITCH,
        "[board video iommu] a directory above 4 GiB is compared by its encoded bits: dte 0x08e67100 matches "
        "0x108e67000, the raw low word 0x08e67000 does not");

// 15. 接管时的强制复位（开发板原文）：Windows 下固件交来两组复位值不发；
//     Armbian 的 0x19/0x30B 有分页或页错误时发。
  Check(RkgVopMmuCalcForceReset(0x18u, 0u, 0x18u, 0u) == 0u,
        "[board windows takeover] both groups status 0x18 dte 0 (the reset values the firmware hands over): no "
        "force reset");
  Check(RkgVopMmuCalcForceReset(0x19u, 0xDE406000u, 0x30Bu, 0xDE406000u) == 1u,
        "[board armbian] status 0x19 and 0x30b with a non-zero dte: force reset");
  Check(RkgVopMmuCalcForceReset(0x18u, 0u, 0x30Bu, 0xDE406000u) == 1u,
        "one group still at the reset values, the other with paging on: force reset");
  Check(RkgVopMmuCalcForceReset(0x02u, 0u, 0x18u, 0u) == 1u && RkgVopMmuCalcForceReset(0x01u, 0u, 0x18u, 0u) == 1u,
        "a leftover page fault (0x02) or paging on (0x01) alone forces the reset");
}

// 在步骤数组里找一步的次序（找不到回 -1）。本节的三条次序用例都用它核对先后。
static int
VopMmuLifeIdx (const uint32_t *Steps, uint32_t Count, uint32_t Step)
{
  uint32_t I;

  for (I = 0; I < Count; I++) {
    if (Steps[I] == Step) {
      return (int)I;
    }
  }
  return -1;
}

// =====================================================================================================================
// vopmmu lifecycle：接管、停机交回与休眠恢复的次序（driver/vopmmu_calc.c 的三个纯函数）。
//   输入取开发板原文：Windows 下固件交来的 STATUS 0x18、DTE_ADDR 0、INT_MASK 0、AUTO_GATING
//   0x00000003 与 FwScanPa 0xE76E0000 + 0x7E9000（1080p）、4K 开机的 0xE5D10000 + 0x1FA4000、Armbian
//   的 STATUS 0x19 / 0x30B 与 DTE_ADDR 0xDE406000；期望值取自步骤表。
// =====================================================================================================================
void
TestVopMmuLifecycle (void)
{
  RKG_VOPMMU_PLAN   P;
  RKG_VOPMMU_RESUME R;
  RKG_VOPMMU_FW_WIN Win[2];
  uint32_t          Steps[RKG_VOPMMU_TAKEOVER_MAX];
  uint32_t          N;
  uint32_t          Bad = 0u;
  int               IProbe;
  int               ITable;
  int               IClose;
  int               IReset;
  int               IPaging;
  int               IClaim;
  int               IUnmask;
  int               IReady;
  int               IDesk;
  int               ICursor;
  const uint64_t    Dir = 0x4BF1D000ull;        // 本驱动的目录页物理地址（设想值，按同一编码比较）
  const uint32_t    Dte = 0x4BF1D000u;          // DTE_ADDR 的读回（[31:4]，与 Dir 指向同一张目录）

  Section("KMD-MEM-SCAN.T12 vopmmu lifecycle");

  // 1. 步骤编号与恢复步骤的编码：接管最多 10 步；恢复步骤的种类在 [15:8]、组号在 [7:0]。
  Check(RKG_VOPMMU_TAKEOVER_MAX == 10u && RKG_VOPMMU_TAKEOVER_CURSOR == 9u &&
        RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_OPEN, 1u) == 0x0101u &&
        RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_DESK, 0u) == 0x0300u,
        "takeover has 10 steps (probe .. cursor); a resume step encodes its kind in [15:8] and the group in [7:0] "
        "(open group 1 = 0x0101, desk = 0x0300)");

  // 2. 开发板接管时的读数（两组 0x18、DTE 0、INT_MASK 0、AUTO_GATING 0x3）与能恒等映射的固件窗口：
  //    不发强制复位，没有关窗口那一步；次序是建表先于打开分页、认领标志先于写 3、就绪先于换桌面与光标。
  Check(RkgVopMmuCalcForceReset(0x18u, 0u, 0x18u, 0u) == 0u, "[board] the takeover readback asks for no force reset");
  N = RkgVopMmuCalcTakeoverOrder(1u, 0u, Steps, RKG_VOPMMU_TAKEOVER_MAX);
  IProbe = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_PROBE);
  ITable = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_TABLE);
  IClose = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_CLOSE_DESK);
  IReset = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_RESET);
  IPaging = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_PAGING);
  IClaim = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_CLAIM);
  IUnmask = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_UNMASK);
  IReady = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_READY);
  IDesk = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_DESK);
  ICursor = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_CURSOR);
  Check(N == 8u && IProbe == 0 && ITable == 1 && IClose == -1 && IReset == -1 && IPaging == 2 && IClaim == 3 &&
        IUnmask == 4 && IReady == 5 && IDesk == 6 && ICursor == 7,
        "[board windows takeover] firmware window 0xe76e0000 + 0x7e9000 can be identity mapped and the readback needs "
        "no force reset: 8 steps without close-desk and without reset");
  Check(ITable < IPaging && IClaim < IUnmask && IUnmask < IReady && IReady < IDesk && IDesk < ICursor,
        "the page table is built before paging opens, the interrupt claim precedes writing INT_MASK 3 on both groups, "
        "and ready precedes the desktop switch and the cursor layer (both write iovae)");

  // 3. 同样两组读数、固件窗口不能恒等映射（例如快照几何没取到）：关第一个口桌面窗口排在打开分页之前。
  N = RkgVopMmuCalcTakeoverOrder(0u, 0u, Steps, RKG_VOPMMU_TAKEOVER_MAX);
  IClose = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_CLOSE_DESK);
  IPaging = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_PAGING);
  ITable = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_TABLE);
  Check(N == 9u && IClose >= 0 && ITable < IClose && IClose < IPaging && IPaging == IClose + 1,
        "firmware window without an identity mapping: the port 0 desktop window is closed right before paging opens "
        "(nothing is read from it from then on)");

  // 4. Armbian 的读数（0x19 与 0x30B、DTE 0xDE406000）要求强制复位：复位排在打开分页之前。
  Check(RkgVopMmuCalcForceReset(0x19u, 0xDE406000u, 0x30Bu, 0xDE406000u) == 1u,
        "[board armbian] 0x19 and 0x30b with a non-zero dte: the takeover forces a reset");
  N = RkgVopMmuCalcTakeoverOrder(1u, 1u, Steps, RKG_VOPMMU_TAKEOVER_MAX);
  IReset = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_RESET);
  IPaging = VopMmuLifeIdx(Steps, N, RKG_VOPMMU_TAKEOVER_PAGING);
  Check(N == 9u && IReset >= 0 && IReset < IPaging && IPaging == IReset + 1,
        "[board armbian] a takeover that forces a reset does it right before opening paging (after the table is built)");
  Check(RkgVopMmuCalcTakeoverOrder(1u, 0u, NULL, 10u) == 0u && RkgVopMmuCalcTakeoverOrder(1u, 0u, Steps, 3u) == 0u,
        "a null step array or one shorter than 10 steps is rejected (0 steps)");

  // 5. 交回核对：两个口都写回固件地址（MST = FwScanPa，整面 0x7E9000）通过；关着的窗口不看地址；有一个窗口
  //    不在恒等窗口里（或整面越过窗口尾）时指出是哪一个；表里没有恒等窗口时任何开着的窗口都不通过。
  Check(RkgVopMmuCalcPlan(0xE76E0000ull, 0x7E9000ull, &P) == 1u && P.Identity == 1u &&
        P.IdDirFirst == 0x39Du && P.IdDirLast == 0x39Fu,
        "[board] plan for the handback cases: identity window = directory entries 0x39d..0x39f "
        "(iova 0xe7400000..0xe8000000)");
  Win[0].On = 1u;  Win[0].Pa = 0xE76E0000ull; Win[0].Len = 0x7E9000ull;
  Win[1].On = 1u;  Win[1].Pa = 0xE76E0000ull; Win[1].Len = 0x7E9000ull;
  Check(RkgVopMmuCalcHandbackCheck(&P, Win, 2u, &Bad) == 1u,
        "[board] both ports written back to 0xe76e0000 + 0x7e9000 are inside the identity window: paging may close");
  Win[1].On = 0u;  Win[1].Pa = 0x40000000ull; Win[1].Len = 0x1000ull;
  Check(RkgVopMmuCalcHandbackCheck(&P, Win, 2u, &Bad) == 1u,
        "a disabled window is not checked (its address does not matter)");
  Win[1].On = 1u;  Win[1].Pa = 0x40000000ull; Win[1].Len = 0x1000ull;
  Check(RkgVopMmuCalcHandbackCheck(&P, Win, 2u, &Bad) == 0u && Bad == 1u,
        "one window left on an aperture iova: the check fails and names window 1 (paging is not closed)");
  Win[0].On = 1u;  Win[0].Pa = 0xE7FFF000ull; Win[0].Len = 0x2000ull;
  Win[1].On = 1u;  Win[1].Pa = 0xE76E0000ull; Win[1].Len = 0x7E9000ull;
  Check(RkgVopMmuCalcHandbackCheck(&P, Win, 2u, &Bad) == 0u && Bad == 0u,
        "a surface that starts inside the identity window but ends past it: window 0 fails");
  Win[0].Pa = 0xE76E0000ull; Win[0].Len = 0ull;
  Win[1].On = 0u;
  Check(RkgVopMmuCalcHandbackCheck(&P, Win, 2u, &Bad) == 1u,
        "an unknown surface length (0) only has its start address checked");
  Check(RkgVopMmuCalcPlan(0ull, 0ull, &P) == 1u && P.Identity == 0u,
        "plan without a firmware window: no identity window");
  Win[0].Pa = 0xE76E0000ull; Win[0].Len = 0x7E9000ull;
  Check(RkgVopMmuCalcHandbackCheck(&P, Win, 1u, &Bad) == 0u && Bad == 0u,
        "with no identity window any enabled window fails the handback check");
  Check(RkgVopMmuCalcPlan(0xE5D10000ull, 0x1FA4000ull, &P) == 1u && P.Identity == 1u &&
        P.IdDirFirst == 0x397u && P.IdDirLast == 0x39Fu,
        "[board 4k takeover] plan 0xe5d10000 + 0x1fa4000: identity window 0x397..0x39f (0xe5c00000..0xe8000000)");
  Win[0].Pa = 0xE5D10000ull; Win[0].Len = 0x1FA4000ull;
  Check(RkgVopMmuCalcHandbackCheck(&P, Win, 1u, &Bad) == 1u,
        "[board 4k takeover] a 4k firmware surface (0x1fa4000 bytes) is inside that identity window");

  // 6. 恢复分类接上电链的五种：两组都保持、一组打开、一组换目录、Armbian 的两组都换、两组都打开；步骤按
  //    "先安排第一个口读的地址，再逐组写（先组 0 后组 1），最后重写桌面"。
  Check(RkgVopMmuCalcPlan(0xE76E0000ull, 0x7E9000ull, &P) == 1u, "plan for the resume cases: base 0x40000000");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x19u, Dte, 0x19u, Dte, 0xE76E0000ull, 0x7E9000ull, &R) == 1u &&
        R.Action[0] == RKG_VOPMMU_RESTORE_KEEP && R.Action[1] == RKG_VOPMMU_RESTORE_KEEP &&
        R.Fw == RKG_VOPMMU_FW_INSIDE,
        "both groups keep (status 0x19, same directory) and the port 0 window is already identity mapped");
  N = RkgVopMmuCalcResumeOrder(&R, Steps, 4u);
  Check(N == 1u && Steps[0] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_DESK, 0u),
        "no group is written when both keep: only the desktop rewrite remains");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x19u, Dte, 0x18u, 0u, 0xE76E0000ull, 0x7E9000ull, &R) == 1u &&
        R.Action[0] == RKG_VOPMMU_RESTORE_KEEP && R.Action[1] == RKG_VOPMMU_RESTORE_OPEN && R.Fw == RKG_VOPMMU_FW_INSIDE,
        "group 0 keeps, group 1 opens (status 0x18, dte 0)");
  N = RkgVopMmuCalcResumeOrder(&R, Steps, 4u);
  Check(N == 2u && Steps[0] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_OPEN, 1u) &&
        Steps[1] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_DESK, 0u),
        "the open of group 1 precedes the desktop rewrite; the keeping group is not touched");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x19u, Dte, 0x19u, 0xDE406000u, 0xE76E0000ull, 0x7E9000ull, &R) == 1u &&
        R.Action[0] == RKG_VOPMMU_RESTORE_KEEP && R.Action[1] == RKG_VOPMMU_RESTORE_SWITCH,
        "group 0 keeps, group 1 switches the table (paging on with another directory)");
  N = RkgVopMmuCalcResumeOrder(&R, Steps, 4u);
  Check(N == 2u && Steps[0] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_SWITCH, 1u),
        "a switch is written where an open would be (never close then open)");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x19u, 0xDE406000u, 0x30Bu, 0xDE406000u, 0xE76E0000ull, 0x7E9000ull, &R) == 1u &&
        R.Action[0] == RKG_VOPMMU_RESTORE_SWITCH && R.Action[1] == RKG_VOPMMU_RESTORE_SWITCH,
        "[board armbian] 0x19 and 0x30b with dte 0xde406000 (another directory): both groups switch");
  N = RkgVopMmuCalcResumeOrder(&R, Steps, 4u);
  Check(N == 3u && Steps[0] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_SWITCH, 0u) &&
        Steps[1] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_SWITCH, 1u) &&
        Steps[2] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_DESK, 0u),
        "the groups are written in order 0 then 1, the desktop last");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x18u, 0u, 0x18u, 0u, 0xE76E0000ull, 0x7E9000ull, &R) == 1u &&
        R.Action[0] == RKG_VOPMMU_RESTORE_OPEN && R.Action[1] == RKG_VOPMMU_RESTORE_OPEN &&
        R.Fw == RKG_VOPMMU_FW_INSIDE,
        "[board windows stop line] both groups 0x18 with dte 0 (the device restart): both open, the firmware window is "
        "still identity mapped");

  // 7. 恢复时第一个口读的地址：没有接管或窗口关着（0）不动；已在恒等窗口里不动；在别处就补一段恒等表项；
  //    与光圈或自管区重叠、或越过 4 GiB 就先关桌面窗口。
  Check(RkgVopMmuCalcResume(&P, Dir, 0x18u, 0u, 0x18u, 0u, 0ull, 0ull, &R) == 1u && R.Fw == RKG_VOPMMU_FW_INSIDE,
        "port 0 scan address 0 (no takeover or window off): nothing to arrange");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x18u, 0u, 0x18u, 0u, 0xE76E0000ull, 0x7E9000ull, &R) == 1u &&
        R.Fw == RKG_VOPMMU_FW_INSIDE,
        "[board] the firmware window is inside the identity window: open without adding entries");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x18u, 0u, 0x18u, 0u, 0xE8000000ull, 0x7E9000ull, &R) == 1u &&
        R.Fw == RKG_VOPMMU_FW_ADD && R.IdDirFirst == 0x3A0u && R.IdDirLast == 0x3A1u && R.FwPa == 0xE8000000ull &&
        R.FwLen == 0x7E9000ull,
        "the firmware moved to 0xe8000000 (just past the old identity window): add directory entries 0x3a0..0x3a1");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x18u, 0u, 0x18u, 0u, 0x41000000ull, 0x7E9000ull, &R) == 1u &&
        R.Fw == RKG_VOPMMU_FW_CLOSE,
        "a firmware address inside the aperture: close the port 0 desktop window first (adding entries would overwrite "
        "the aperture table entries)");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x18u, 0u, 0x18u, 0u, 0x02000000ull, 0x7E9000ull, &R) == 1u &&
        R.Fw == RKG_VOPMMU_FW_CLOSE,
        "a firmware address inside the driver range [0, 64 MiB): close the port 0 desktop window first");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x18u, 0u, 0x18u, 0u, 0xE76E0000ull, 0ull, &R) == 1u &&
        R.Fw == RKG_VOPMMU_FW_CLOSE,
        "a firmware address with an unknown surface length (0): close the port 0 desktop window first (a one-page "
        "identity mapping would leave the rest unmapped)");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x18u, 0u, 0x18u, 0u, 0xFFFFF000ull, 0x2000ull, &R) == 1u &&
        R.Fw == RKG_VOPMMU_FW_CLOSE,
        "a firmware surface ending past 4 GiB has no directory entries: close the port 0 desktop window first");
  N = RkgVopMmuCalcResumeOrder(&R, Steps, 4u);
  Check(N == 4u && Steps[0] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_FW, 0u) &&
        Steps[1] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_OPEN, 0u) &&
        Steps[2] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_OPEN, 1u) &&
        Steps[3] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_DESK, 0u),
        "the firmware window step (close or add) comes before every group write");
  Check(RkgVopMmuCalcResume(&P, Dir, 0x18u, 0u, 0x18u, 0u, 0xE76E0000ull, 0x7E9000ull, &R) == 1u &&
        RkgVopMmuCalcResumeOrder(&R, Steps, 4u) == 3u &&
        Steps[0] == RkgVopMmuCalcRStep(RKG_VOPMMU_RSTEP_OPEN, 0u),
        "when the firmware window needs nothing the first step is the first group that has to be written");
  Check(RkgVopMmuCalcResumeOrder(&R, NULL, 4u) == 0u && RkgVopMmuCalcResume(&P, Dir, 0x18u, 0u, 0x18u, 0u, 0ull, 0ull,
                                                                           NULL) == 0u,
        "a null plan or step array is rejected");

  // 8. 写表之后要不要当场清整表（步骤表）：恢复时补恒等表项用同一条判定——两组都保持（KEEP）时
  //    不会再执行带清 TLB 的打开或换目录表，分页开着就必须当场清，否则新表项不生效。
  Check(RkgVopMmuCalcZapNeeded(1u, 1u) == 1u && RkgVopMmuCalcZapNeeded(1u, 0u) == 0u &&
        RkgVopMmuCalcZapNeeded(0u, 1u) == 0u && RkgVopMmuCalcZapNeeded(0u, 0u) == 0u,
        "a table write zaps both groups only when paging is live and the window is mapped; otherwise it is recorded as "
        "pending (the identity window added during a resume takes this same decision, where both groups may keep)");
}

// =====================================================================================================================
// vopmmu seq：VOP 的 Bank、打开与关闭分页、换目录与清 TLB 的入口、故障中断的写序与风暴保护
//   （driver/vopmmu_calc.c 的纯入口，driver/vopmmu.c 的驱动入口跑同一份表与执行器）。寄存器用模拟的两组窗口：组 0 的
//   偏移 0x000、组 1 的 0x100，组内偏移与视频的第 2 版相同；命令按 docs/video/iommu/rk-iommu/design.md 各表的"判定"
//   列改同组 STATUS 的位，DTE_ADDR 只保存写入值的 [31:4]（开发板实测）。输入取开发板原文：
//   Armbian 的 STATUS 0x19/0x30B、DTE_ADDR 0xDE406000、AUTO_GATING 0x80000003，Windows 下固件交来的
//   STATUS 0x18、DTE_ADDR 0、AUTO_GATING 0x00000003（bit31 读回为 0）。
// =====================================================================================================================

#define VOP_SIM_JOURNAL 1024u
#define VOP_SIM_GRP(Off)   ((Off) >> 8)
#define VOP_SIM_INNER(Off) ((Off) & 0xFFu)
#define VOP_SIM_PT_SLOTS 2u                         // 模拟的两张页表页（够测"目录项有效、页表项无效"那一路）

typedef struct _VOP_SIM_WR { uint32_t Off; uint32_t Val; } VOP_SIM_WR;

// 模拟的两组寄存器（窗口 0x200 字节）、写日志、几处硬件行为的开关，以及页表内存（目录页一张、页表页两张）：
//   命令 5 按"表项有效才清除页错误"应答——出错的 IOVA 现在的目录项与页表项都有效（或整块指到哑页表、或指向驱动
//   哑页）时清 bit1 并把 bit4（replay_buffer_empty）置 1，否则仍停在页错误态。排空写进去的表项就活在这份内存里，
//   所以"写表之后命令 5 才生效"这条次序在模拟器上也能核出来。
typedef struct _VOP_SIM {
  uint32_t    Reg[0x200u / 4u];
  VOP_SIM_WR  J[VOP_SIM_JOURNAL];
  uint32_t    NWr;            // 已记录的写数（日志满了之后不再记）
  uint32_t    Delay;          // 延时回调次数
  uint32_t    GateDrop;       // 1 = 写 AUTO_GATING 时丢掉 bit31（Windows 下读回 0x00000003 的行为）
  uint32_t    GateNeedsB1;    // 1 = 打开分页的命令只在 AUTO_GATING bit1 为 1 后生效（mmu_cfg_mode 为 0 的设想硬件）
  uint32_t    PagingNeverOn;  // 1 = 打开分页的命令永远不生效（轮询超时的设想硬件）
  uint32_t    FaultStickyMask; // bit g = 组 g 在未映射页错误态（开发板实测 0x20b）：命令 5 清不掉 bit1，且 bit1 为 1 时忽略命令 2
  uint32_t    FaultAdvance;   // 非 0 = 每次命令 5 都把 PAGE_FAULT_ADDR 往前推 4 MiB（排空做了也不收工的设想硬件）
  uint32_t    ReplayNeverEmpty; // bit g = 组 g 的命令 5 清掉页错误但不置重放缓冲为空（清 bit1 不置 bit4 的设想硬件）
  uint32_t    Dir[1024];      // 模拟的目录页：目录项原值
  uint32_t    Pt[VOP_SIM_PT_SLOTS][1024];   // 模拟的页表页
  uint32_t    PtOwner[VOP_SIM_PT_SLOTS];    // 这张页表页挂在哪一个目录项上（0xFFFFFFFF = 空）
  uint32_t    DummyPtEnt;     // 哑页表的目录项值（测试按驱动建表时的写法给定）
  uint32_t    DummyPteEnt;    // 驱动哑页的页表项值
  uint32_t    DirWrites;      // 写目录项的次数
  uint32_t    PteWrites;      // 写页表项的次数
  uint32_t    FaultDoneUnmapped;   // 命令 5 到达时出错地址仍然翻不动的次数（写表先于命令 5 时应为 0）
} VOP_SIM;

static void
VopSimInit (VOP_SIM *S, uint32_t Status0, uint32_t Dte0, uint32_t Status1, uint32_t Dte1, uint32_t Auto0, uint32_t Auto1)
{
  uint32_t I;

  memset(S, 0, sizeof(*S));
  S->Reg[0x000u / 4u] = Dte0 & RKG_VID_MMU_DTE_RD_MASK;
  S->Reg[0x004u / 4u] = Status0;
  S->Reg[0x024u / 4u] = Auto0;
  S->Reg[0x100u / 4u] = Dte1 & RKG_VID_MMU_DTE_RD_MASK;
  S->Reg[0x104u / 4u] = Status1;
  S->Reg[0x124u / 4u] = Auto1;
  for (I = 0u; I < VOP_SIM_PT_SLOTS; I++) {
    S->PtOwner[I] = 0xFFFFFFFFu;
  }
  S->DummyPtEnt = RkgVopMmuCalcDirEnt(0x22222000ull);   // 哑页表与驱动哑页的物理地址由测试指定（不对应真实内存）
  S->DummyPteEnt = RkgVopMmuCalcEnt(0x33333000ull);
}

// 出错地址现在翻不翻得动：目录项有效，且（整块指到哑页表、页表项有效、或指向驱动哑页）之一成立。
static uint32_t
VopSimMapped (VOP_SIM *S, uint32_t Iova)
{
  uint32_t Dir = (Iova >> 22) & 0x3FFu;
  uint32_t Pte = (Iova >> 12) & 0x3FFu;
  uint32_t Ent = S->Dir[Dir];
  uint32_t I;
  uint32_t P;

  if ((Ent & RKG_VOPMMU_ENT_VALID) == 0u) {
    return 0u;
  }
  if (Ent == S->DummyPtEnt) {
    return 1u;                                          // 整块 4 MiB 落在哑页表：1024 项都指驱动哑页
  }
  for (I = 0u; I < VOP_SIM_PT_SLOTS; I++) {
    if (S->PtOwner[I] != Dir) {
      continue;
    }
    P = S->Pt[I][Pte];
    return (((P & RKG_VOPMMU_ENT_VALID) != 0u) ? 1u : 0u);
  }
  return 0u;
}

// 命令 5 的应答（表项有效才清除页错误）。成功时清 bit1、把 bit4（重放缓冲为空）置 1。
static void
VopSimFaultDone (VOP_SIM *S, uint32_t Base, uint32_t StIdx)
{
  uint32_t Iova;

  if ((S->FaultStickyMask & (1u << VOP_SIM_GRP(Base))) != 0u) {
    return;                                             // 反例：这一组永远清不掉，地址也不变
  }
  Iova = S->Reg[(Base + RKG_VID_MMU_PAGE_FAULT) / 4u];
  if (S->FaultAdvance != 0u) {
    S->Reg[(Base + RKG_VID_MMU_PAGE_FAULT) / 4u] = Iova + 0x400000u;   // 反例：换一个没有映射的块继续出错
    return;
  }
  if (VopSimMapped(S, Iova) == 0u) {
    S->FaultDoneUnmapped++;                             // 命令 5 来早了：表项还没写好
    return;
  }
  S->Reg[StIdx] &= ~RKG_VID_MMU_ST_FAULT;
  if ((S->ReplayNeverEmpty & (1u << VOP_SIM_GRP(Base))) == 0u) {
    S->Reg[StIdx] |= RKG_VOPMMU_ST_REPLAY_EMPTY;        // 反例：页错误清掉、重放缓冲不空（排空的第三种结局）
  }
}

// 模拟的页表内存：驱动侧的四个回调（vopmmu.c 的 RkgVopMmuDrainRdDir / WrDir / RdPte / WrPte 的模拟版）。
static uint32_t
VopSimMemRdDir (void *Ctx, uint32_t Dir)
{
  return ((VOP_SIM *)Ctx)->Dir[Dir & 0x3FFu];
}

static void
VopSimMemWrDir (void *Ctx, uint32_t Dir, uint32_t Ent)
{
  VOP_SIM *S = (VOP_SIM *)Ctx;

  S->Dir[Dir & 0x3FFu] = Ent;
  S->DirWrites++;
}

static uint32_t
VopSimMemRdPte (void *Ctx, uint32_t Dir, uint32_t Pte)
{
  VOP_SIM *S = (VOP_SIM *)Ctx;
  uint32_t I;

  for (I = 0u; I < VOP_SIM_PT_SLOTS; I++) {
    if (S->PtOwner[I] == (Dir & 0x3FFu)) {
      return S->Pt[I][Pte & 0x3FFu];
    }
  }
  return 0u;
}

static void
VopSimMemWrPte (void *Ctx, uint32_t Dir, uint32_t Pte, uint32_t Ent)
{
  VOP_SIM *S = (VOP_SIM *)Ctx;
  uint32_t I;

  for (I = 0u; I < VOP_SIM_PT_SLOTS; I++) {
    if (S->PtOwner[I] == (Dir & 0x3FFu)) {
      S->Pt[I][Pte & 0x3FFu] = Ent;
      S->PteWrites++;
      return;
    }
  }
  // 这一块没有页表页：驱动侧也不写（RkgVopMmuDrainWrPte 的 PtCpu[Dir] 为 NULL 时什么也不做）
}

// 一份排空用的内存对象（Ctx 指向同一个模拟器）。
static RKG_VOPMMU_MEM
VopSimMem (VOP_SIM *S)
{
  RKG_VOPMMU_MEM Mem;

  Mem.Ctx = S;
  Mem.RdDir = VopSimMemRdDir;
  Mem.WrDir = VopSimMemWrDir;
  Mem.RdPte = VopSimMemRdPte;
  Mem.WrPte = VopSimMemWrPte;
  Mem.DummyPtEnt = S->DummyPtEnt;
  Mem.DummyPteEnt = S->DummyPteEnt;
  return Mem;
}

// 执行器的四个回调（vopmmu.c 的 RkgVopMmuSeqRd / SeqWr / SeqDelay 的模拟版）
static uint32_t
VopSimRd (void *Ctx, uint32_t Space, uint32_t Off)
{
  VOP_SIM *S = (VOP_SIM *)Ctx;

  return (Space == RKG_VID_SP_VOP_MMU) ? S->Reg[Off / 4u] : 0xFFFFFFFFu;
}

static void
VopSimWr (void *Ctx, uint32_t Space, uint32_t Off, uint32_t Val)
{
  VOP_SIM *S = (VOP_SIM *)Ctx;
  uint32_t Base = Off & ~0xFFu;
  uint32_t Inner = VOP_SIM_INNER(Off);
  uint32_t St;

  if (Space != RKG_VID_SP_VOP_MMU) {
    return;
  }
  if (S->NWr < VOP_SIM_JOURNAL) {
    S->J[S->NWr].Off = Off;
    S->J[S->NWr].Val = Val;
    S->NWr++;
  }
  if (Inner == RKG_VID_MMU_AUTO_GATING) {
    S->Reg[Off / 4u] = (S->GateDrop != 0u) ? (Val & ~RKG_VID_MMU_GATE_B31) : Val;
    return;
  }
  if (Inner == RKG_VID_MMU_DTE_ADDR) {
    S->Reg[Off / 4u] = Val & RKG_VID_MMU_DTE_RD_MASK;   // 硬件只保存 [31:4]
    return;
  }
  if (Inner == RKG_VID_MMU_INT_CLEAR) {
    S->Reg[(Base + RKG_VID_MMU_INT_STATUS) / 4u] &= ~Val;
    return;
  }
  if (Inner != RKG_VID_MMU_COMMAND) {
    S->Reg[Off / 4u] = Val;
    return;
  }
  St = (Base + RKG_VID_MMU_STATUS) / 4u;
  switch (Val) {
  case RKG_VID_MMU_CMD_ON:
    if (S->PagingNeverOn == 0u && (S->GateNeedsB1 == 0u || (S->Reg[(Base + RKG_VID_MMU_AUTO_GATING) / 4u] &
                                                              RKG_VID_MMU_GATE_B1) != 0u)) {
      S->Reg[St] |= RKG_VID_MMU_ST_PAGING;
    }
    break;
  case RKG_VID_MMU_CMD_OFF:      S->Reg[St] &= ~RKG_VID_MMU_ST_PAGING; break;
  case RKG_VID_MMU_CMD_STALL:
    if ((S->Reg[St] & RKG_VID_MMU_ST_FAULT) == 0u) {
      S->Reg[St] |= RKG_VID_MMU_ST_STALL;
    }
    break;
  case RKG_VID_MMU_CMD_UNSTALL:  S->Reg[St] &= ~RKG_VID_MMU_ST_STALL;  break;
  case RKG_VID_MMU_CMD_FLT_DONE: VopSimFaultDone(S, Base, St); break;
  case RKG_VID_MMU_CMD_FORCE_RST:
    S->Reg[Base / 4u] = 0u;                            // 强制复位清这个 IOMMU 的全部寄存器
    S->Reg[St] = 0u;
    S->Reg[(Base + RKG_VID_MMU_INT_MASK) / 4u] = 0u;
    S->Reg[(Base + RKG_VID_MMU_AUTO_GATING) / 4u] = 0u;
    break;
  default: break;                                      // 命令 4（清整表）不改状态位
  }
}

static void
VopSimDelay (void *Ctx, uint32_t Us)
{
  ((VOP_SIM *)Ctx)->Delay += Us;
}

static const RKG_VID_SEQ_CB VopSimCb = { VopSimRd, VopSimWr, VopSimDelay, NULL, 0u, NULL };

// 日志里第一笔满足 Off/Val 的下标；没有时回 0xFFFFFFFF
static uint32_t
VopSimFind (const VOP_SIM *S, uint32_t Off, uint32_t Val)
{
  uint32_t I;

  for (I = 0u; I < S->NWr; I++) {
    if (S->J[I].Off == Off && S->J[I].Val == Val) {
      return I;
    }
  }
  return 0xFFFFFFFFu;
}

// 日志里写到 COMMAND 的子步数（按组内偏移算，含两组的组基址）
static uint32_t
VopSimCmdCount (const VOP_SIM *S)
{
  uint32_t I;
  uint32_t N = 0u;

  for (I = 0u; I < S->NWr; I++) {
    if (VOP_SIM_INNER(S->J[I].Off) == RKG_VID_MMU_COMMAND) {
      N++;
    }
  }
  return N;
}

// 步骤表里第一个指定 Op 与步号的子步下标；没有时回 0xFFFFFFFF
static uint32_t
VopStepFind (const RKG_VID_SEQ_STEP *T, uint32_t Count, uint32_t Op, uint32_t No)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    if (T[I].Op == (uint8_t)Op && T[I].No == (uint8_t)No) {
      return I;
    }
  }
  return 0xFFFFFFFFu;
}

void
TestVopMmuSeq (void)
{
  VOP_SIM            S;
  RKG_VID_MMU_RUN    Run;
  RKG_VID_MMU_SW_RUN Sw;
  RKG_VOPMMU_IRQ     Irq;
  RKG_VOPMMU_PLAN    P;
  RKG_VID_MMU_BANK   Bank;
  RKG_VID_SEQ_STEP   T[RKG_VID_MMU_ON_STEPS_MAX];
  uint32_t           Dir = 0x1FF00000u;
  uint32_t           DirEnt = RkgVopMmuCalcDirEnt(Dir);
  uint32_t           Res;
  uint32_t           Cfg;
  uint32_t           N;
  uint32_t           I;
  uint32_t           AtLimit;
  uint32_t           D0;
  uint32_t           C0;
  uint32_t           W0;
  uint32_t           D1;
  uint32_t           W1;

  Section("KMD-MEM-SCAN.T6 vopmmu seq");

  // 1. 组基址、寄存器组、常量（组内偏移与视频相同）。
  Check(RKG_VOPMMU_GROUP_COUNT == 2u && RkgVopMmuGroupBase[0] == 0x000u && RkgVopMmuGroupBase[1] == 0x100u &&
        RKG_VID_SP_VOP_MMU == 16u && RKG_VID_MMU_GATE_B1 == 0x00000002u && RKG_VOPMMU_IRQ_MASK == 3u &&
        RKG_VOPMMU_STORM_LIMIT == 256u,
        "two groups at window +0x000 and +0x100, register space 16, cfg-mode bit1 = 2, interrupt mask 3, storm limit "
        "256 page faults per group per frame");

  // 2. 表：VOP 的 Bank 带强制复位（一组 15 个子步，复位四步在前），第 7 步只写不核；vdec0 的一份逐项不变（视频的步骤表不改）。
  Bank.Base = RkgVopMmuGroupBase;
  Bank.Space = RKG_VID_SP_VOP_MMU;
  Bank.Groups = RKG_VOPMMU_GROUP_COUNT;
  Bank.ForceReset = 1u;
  Bank.GateNoCheck = 1u;
  N = RkgVidMmuOnTable(&Bank, 0u, DirEnt, T);
  I = VopStepFind(T, N, RKG_VID_SEQ_WROR, 7u);
  Check(N == RKG_VID_MMU_ON_STEPS_MAX && T[0].No == RKG_VID_MMU_FR_NO_DUMMY && T[0].Val == 0xCAFEB000u &&
        T[1].No == RKG_VID_MMU_FR_NO_CHECK && T[2].No == RKG_VID_MMU_FR_NO_CMD && T[3].No == RKG_VID_MMU_FR_NO_DONE &&
        I != 0xFFFFFFFFu && T[I].Off == 0x024u && T[I].Val == RKG_VID_MMU_GATE_B31 && T[I].Mask == 0u,
        "vop bank with force reset: 15 sub-steps with the reset four (10..13) first; step 7 writes AUTO_GATING 0x024 "
        "with bit31 and no read-back check (mask 0), bit1:0 kept by the read-modify-write");
  N = RkgVidMmuOnTable(&RkgVidMmuBankVdec0, 0u, DirEnt, T);
  I = VopStepFind(T, N, RKG_VID_SEQ_WROR, 7u);
  Check(N == RKG_VID_MMU_ON_STEPS && I != 0xFFFFFFFFu && T[I].Off == 0x724u && T[I].Val == RKG_VID_MMU_GATE_B31 &&
        T[I].Mask == RKG_VID_MMU_GATE_B31 && T[I].Expect == RKG_VID_MMU_GATE_B31,
        "vdec0 open table unchanged: still 11 sub-steps and step 7 still checks bit31 (GateNoCheck 0)");

  // 3. [board w] 接管时不发强制复位（STATUS 0x18、DTE_ADDR 0）：两组按打开表打开；AUTO_GATING 读回 0x00000003
  //    （bit31 被硬件丢掉）不判失败，写进去的值保留 bit1:0。
  VopSimInit(&S, 0x18u, 0u, 0x18u, 0u, 0x00000003u, 0x00000003u);
  S.GateDrop = 1u;
  Res = RkgVopMmuPagingOnCb(&VopSimCb, &S, 0u, DirEnt, &Run, &Cfg);
  Check(Res == RKG_VID_MMU_OK && Cfg == 0u && Run.Group == 1u,
        "[board w takeover] open without force reset succeeds on both groups (DTE_ADDR 0, STATUS 0x18)");
  Check((S.Reg[0x004u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u && (S.Reg[0x104u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        S.Reg[0x000u / 4u] == (DirEnt & RKG_VID_MMU_DTE_RD_MASK) &&
        S.Reg[0x100u / 4u] == (DirEnt & RKG_VID_MMU_DTE_RD_MASK) &&
        S.Reg[0x01Cu / 4u] == 0u && S.Reg[0x11Cu / 4u] == 0u,
        "both groups: paging on, DTE_ADDR the directory entry [31:4], INT_MASK 0");
  Check(VopSimFind(&S, 0x024u, 0x80000003u) != 0xFFFFFFFFu && VopSimFind(&S, 0x124u, 0x80000003u) != 0xFFFFFFFFu &&
        S.Reg[0x024u / 4u] == 0x00000003u && S.Reg[0x124u / 4u] == 0x00000003u &&
        VopSimFind(&S, 0x000u, 0xCAFEB000u) == 0xFFFFFFFFu && VopSimCmdCount(&S) == 4u,
        "[board w takeover] AUTO_GATING reads back 0x00000003 (bit31 dropped on this board) and the open still "
        "succeeds: the written value is 0x80000003 on both groups, no force reset is sent (2 zap + 2 paging-on "
        "commands)");

  // 4. [board armbian] STATUS 0x19/0x30B、DTE_ADDR 0xDE406000、AUTO_GATING 0x80000003：发强制复位，复位之后逐组
  //    打开；页错误态被复位清掉。"复位 → 打开"按组，组 0 全部做完再做组 1（2 组且强制复位的组合）。
  VopSimInit(&S, 0x19u, 0xDE406000u, 0x30Bu, 0xDE406000u, 0x80000003u, 0x80000003u);
  Res = RkgVopMmuPagingOnCb(&VopSimCb, &S, RkgVopMmuCalcForceReset(0x19u, 0xDE406000u, 0x30Bu, 0xDE406000u), DirEnt,
                            &Run, &Cfg);
  Check(RkgVopMmuCalcForceReset(0x19u, 0xDE406000u, 0x30Bu, 0xDE406000u) == 1u && Res == RKG_VID_MMU_OK &&
        (S.Reg[0x004u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u && (S.Reg[0x104u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        (S.Reg[0x004u / 4u] & RKG_VID_MMU_ST_FAULT) == 0u && (S.Reg[0x104u / 4u] & RKG_VID_MMU_ST_FAULT) == 0u &&
        S.Reg[0x000u / 4u] == (DirEnt & RKG_VID_MMU_DTE_RD_MASK) &&
        S.Reg[0x100u / 4u] == (DirEnt & RKG_VID_MMU_DTE_RD_MASK),
        "[board armbian e647] STATUS 0x19 and 0x30b sharing DTE_ADDR 0xde406000: force reset first, both groups then "
        "open and the leftover page fault state is gone");
  D0 = VopSimFind(&S, 0x000u, 0xCAFEB000u);
  C0 = VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_FORCE_RST);
  W0 = VopSimFind(&S, 0x000u, DirEnt);          // 日志记写入值，硬件才把它截成 [31:4]
  D1 = VopSimFind(&S, 0x100u, 0xCAFEB000u);
  W1 = VopSimFind(&S, 0x100u, DirEnt);
  Check(D0 != 0xFFFFFFFFu && C0 != 0xFFFFFFFFu && W0 != 0xFFFFFFFFu && D1 != 0xFFFFFFFFu && W1 != 0xFFFFFFFFu &&
        D0 < C0 && C0 < W0 && W0 < D1 && D1 < W1,
        "[board armbian e647] per group reset then open: DTE_ADDR dummy, command 6, the directory; group 0 finishes "
        "before group 1 starts");

  // 5. 关闭：分页已开时两组按先组 1 后组 0 依次停顿、关分页、INT_MASK 0、DTE_ADDR 0、退出停顿；分页没开的一组
  //    （STATUS 0x18）按已关闭处理，不发命令，只写 INT_MASK 0 与 DTE_ADDR 0 两笔。
  S.NWr = 0;
  Res = RkgVopMmuPagingOffCb(&VopSimCb, &S, &Run);
  Check(Res == RKG_VID_MMU_OK && (S.Reg[0x004u / 4u] & RKG_VID_MMU_ST_PAGING) == 0u &&
        (S.Reg[0x104u / 4u] & RKG_VID_MMU_ST_PAGING) == 0u && (S.Reg[0x004u / 4u] & RKG_VID_MMU_ST_STALL) == 0u &&
        (S.Reg[0x104u / 4u] & RKG_VID_MMU_ST_STALL) == 0u && S.Reg[0x000u / 4u] == 0u && S.Reg[0x100u / 4u] == 0u &&
        S.Reg[0x01Cu / 4u] == 0u && S.Reg[0x11Cu / 4u] == 0u,
        "close from paging on: stall, paging off, INT_MASK 0, DTE_ADDR 0, leave stall on both groups");
  Check(S.NWr != 0u && VOP_SIM_GRP(S.J[0].Off) == 1u && VOP_SIM_GRP(S.J[S.NWr - 1u].Off) == 0u,
        "close order: group 1 before group 0");
  VopSimInit(&S, 0x18u, 0u, 0x18u, 0u, 0x00000003u, 0x00000003u);
  Res = RkgVopMmuPagingOffCb(&VopSimCb, &S, &Run);
  Check(Res == RKG_VID_MMU_OK && S.NWr == 4u && VopSimCmdCount(&S) == 0u &&
        VopSimFind(&S, 0x01Cu, 0u) != 0xFFFFFFFFu && VopSimFind(&S, 0x000u, 0u) != 0xFFFFFFFFu &&
        VopSimFind(&S, 0x11Cu, 0u) != 0xFFFFFFFFu && VopSimFind(&S, 0x100u, 0u) != 0xFFFFFFFFu,
        "[board w stop] a group whose paging is already off (STATUS 0x18) counts as closed: no command, only INT_MASK 0 "
        "and DTE_ADDR 0 per group");

  // 6. 换目录：分页已开时在停顿中写目录、清 TLB、退出停顿；两组都换到新目录。
  VopSimInit(&S, 0x19u, 0xDE406000u, 0x19u, 0xDE406000u, 0x80000003u, 0x80000003u);
  Res = RkgVopMmuDirSwitchCb(&VopSimCb, &S, DirEnt, &Sw);
  Check(Res == 1u && Sw.Group == 1u && Sw.PagingOff == 0u && Sw.FaultAck == 0u &&
        S.Reg[0x000u / 4u] == (DirEnt & RKG_VID_MMU_DTE_RD_MASK) &&
        S.Reg[0x100u / 4u] == (DirEnt & RKG_VID_MMU_DTE_RD_MASK),
        "directory switch on a paging-on unit: both groups now use the new directory");
  Check(VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_STALL) < VopSimFind(&S, 0x000u, DirEnt) &&
        VopSimFind(&S, 0x000u, DirEnt) < VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_ZAP) &&
        VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_ZAP) < VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_UNSTALL),
        "switch order in group 0: stall (command 2), DTE_ADDR, zap TLB (command 4), leave stall (command 3)");

  // 7. 清 TLB 的入口：两组各一笔命令 4，不轮询。
  S.NWr = 0;
  RkgVopMmuZapTlbCb(&VopSimCb, &S);
  Check(S.NWr == 2u && S.J[0].Off == 0x008u && S.J[0].Val == RKG_VID_MMU_CMD_ZAP &&
        S.J[1].Off == 0x108u && S.J[1].Val == RKG_VID_MMU_CMD_ZAP,
        "zap TLB entry: one command 4 per group, group 0 first");

  // 8. ISR：INT_STATUS = 1、STATUS = 0x23（页错误、写访问）、PAGE_FAULT_ADDR = 0x1000 → 解码为组 0 的写页错误，
  //    写序命令 4、命令 5、INT_CLEAR 1。总线错误只写 INT_CLEAR。
  RkgVopMmuIsrReset(&Irq);
  Irq.Claim = 1u;
  VopSimInit(&S, 0x23u, 0xDE406000u, 0x18u, 0u, 0x00000003u, 0x00000003u);
  S.Reg[0x020u / 4u] = RKG_VID_MMU_INT_PAGE;
  S.Reg[0x00Cu / 4u] = 0x00001000u;
  N = RkgVopMmuIsrRun(&VopSimCb, &S, &Irq, NULL, NULL);
  Check(N == 1u && Irq.Page[0] == 1u && Irq.Page[1] == 0u && Irq.LastIova[0] == 0x1000u &&
        Irq.LastWrite[0] == 1u && S.NWr == 3u &&
        S.J[0].Off == 0x008u && S.J[0].Val == RKG_VID_MMU_CMD_ZAP &&
        S.J[1].Off == 0x008u && S.J[1].Val == RKG_VID_MMU_CMD_FLT_DONE &&
        S.J[2].Off == 0x018u && S.J[2].Val == RKG_VID_MMU_INT_PAGE,
        "isr: INT_STATUS 1, STATUS 0x23, PAGE_FAULT_ADDR 0x1000 -> write page fault on group 0, iova 0x1000; write "
        "order command 4, command 5, INT_CLEAR 1");
  Check(Irq.Total[0] == 1u && Irq.Total[1] == 0u && Irq.LastStatus[0] == 0x23u && Irq.LastStatus[1] == 0u,
        "isr: the page fault also counts in group 0's running total and keeps the raw STATUS 0x23");
  // [board] 写回取帧时组 0 报 `last iova 0x00000000 (write access)`：STATUS 的 [10:6] page_fault_bus_id 说出是哪个
  //   主设备发的那一笔（写回的两个 AXI id 是 0xD 与 0xE）。STATUS 0x363 = 主设备 0xD、写、页错误态、分页开。
  S.NWr = 0;
  S.Reg[0x004u / 4u] = 0x363u;
  S.Reg[0x020u / 4u] = RKG_VID_MMU_INT_PAGE;
  S.Reg[0x00Cu / 4u] = 0x00000000u;
  N = RkgVopMmuIsrRun(&VopSimCb, &S, &Irq, NULL, NULL);
  Check(N == 1u && Irq.Total[0] == 2u && Irq.LastStatus[0] == 0x363u && Irq.LastIova[0] == 0u &&
        Irq.LastWrite[0] == 1u &&
        ((Irq.LastStatus[0] >> RKG_VOPMMU_ST_BUS_ID_SHIFT) & RKG_VOPMMU_ST_BUS_ID_MASK) == 0x0Du,
        "[board wb-nv12] write page fault at iova 0 with STATUS 0x363: running total 2, page_fault_bus_id 0xd "
        "(STATUS [10:6], the writeback YRGB id)");
  RkgVopMmuIsrVsync(&VopSimCb, &S, &Irq);
  Check(Irq.Page[0] == 0u && Irq.Total[0] == 2u && Irq.LastStatus[0] == 0x363u,
        "vertical sync clears the per-frame count but not the running total or the last STATUS");
  S.Reg[0x004u / 4u] = 0x23u;
  S.NWr = 0;
  S.Reg[0x020u / 4u] = RKG_VID_MMU_INT_BUS;
  N = RkgVopMmuIsrRun(&VopSimCb, &S, &Irq, NULL, NULL);
  Check(N == 1u && Irq.Bus[0] == 1u && S.NWr == 1u && S.J[0].Off == 0x018u &&
        S.J[0].Val == RKG_VID_MMU_INT_BUS,
        "isr: INT_STATUS 2 (bus read error) -> only INT_CLEAR 2, no command");
  Irq.Claim = 0u;
  S.NWr = 0;
  S.Reg[0x020u / 4u] = RKG_VID_MMU_INT_PAGE;
  N = RkgVopMmuIsrRun(&VopSimCb, &S, &Irq, NULL, NULL);
  Check(N == 0u && S.NWr == 0u,
        "isr: claim flag 0 -> returns 0 and writes nothing (INT_MASK is 0 then, the level line cannot be left unclaimed)");

  // 9. 风暴：一帧内 256 次不屏蔽，第 257 次把两组 INT_MASK 写 0；下一个垂直同步时 STATUS 的页错误位仍为 1 的组
  //    先发一次"页错误已处理"（Armbian 的组 1 是 0x30B），再把两组屏蔽写回 3，计数清零。
  RkgVopMmuIsrReset(&Irq);
  Irq.Claim = 1u;
  VopSimInit(&S, 0x23u, DirEnt & RKG_VID_MMU_DTE_RD_MASK, 0x18u, 0u, 0x00000003u, 0x00000003u);
  AtLimit = 1u;
  for (I = 0u; I < RKG_VOPMMU_STORM_LIMIT + 1u; I++) {
    S.NWr = 0;
    S.Reg[0x004u / 4u] = 0x23u;
    S.Reg[0x020u / 4u] = RKG_VID_MMU_INT_PAGE;
    S.Reg[0x00Cu / 4u] = 0x40000000u + I * RKG_VOPMMU_PAGE_SIZE;
    N = RkgVopMmuIsrRun(&VopSimCb, &S, &Irq, NULL, NULL);
    if (I == RKG_VOPMMU_STORM_LIMIT - 1u) {
      AtLimit = Irq.Masked;
    }
  }
  Check(N == 1u && AtLimit == 0u && Irq.Page[0] == RKG_VOPMMU_STORM_LIMIT + 1u && Irq.Masked == 1u &&
        Irq.StormGroup == 0u && S.Reg[0x01Cu / 4u] == 0u && S.Reg[0x11Cu / 4u] == 0u &&
        S.J[S.NWr - 2u].Off == 0x01Cu && S.J[S.NWr - 1u].Off == 0x11Cu && S.J[S.NWr - 1u].Val == 0u,
        "storm: 256 page faults in one frame leave the masks alone, the 257th writes INT_MASK 0 to both groups");
  S.Reg[0x004u / 4u] = 0x19u;                        // 组 0 没有残留页错误
  S.Reg[0x104u / 4u] = 0x30Bu;                       // 组 1 有（Armbian 的读数）
  S.NWr = 0;
  RkgVopMmuIsrVsync(&VopSimCb, &S, &Irq);
  Check(Irq.Masked == 0u && Irq.Page[0] == 0u && Irq.Page[1] == 0u && Irq.Bus[0] == 0u &&
        VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_FLT_DONE) == 0xFFFFFFFFu &&
        VopSimFind(&S, 0x108u, RKG_VID_MMU_CMD_FLT_DONE) != 0xFFFFFFFFu &&
        S.Reg[0x01Cu / 4u] == RKG_VOPMMU_IRQ_MASK && S.Reg[0x11Cu / 4u] == RKG_VOPMMU_IRQ_MASK,
        "[board armbian e647] vsync after the storm: only group 1 (STATUS 0x30b) is acknowledged, then both groups "
        "INT_MASK are 3 again and the per-frame counters are cleared");

  // 10. 故障地址的区间归类（DPC 的故障行用）：光圈、驱动自管区、恒等窗口；Armbian 打开分页时的页错误
  //     0xE69D0800 落在 Windows 的恒等窗口之外，哪一段都不是。
  Check(RkgVopMmuCalcPlan(0xE76E0000ull, 0x7E9000ull, &P) == 1u &&
        RkgVopMmuCalcInterval(&P, 0x40000000ull) == RKG_VOPMMU_IV_APERTURE &&
        RkgVopMmuCalcInterval(&P, 0x7FFFFFFFull) == RKG_VOPMMU_IV_APERTURE &&
        RkgVopMmuCalcInterval(&P, 0x00410000ull) == RKG_VOPMMU_IV_SELF &&
        RkgVopMmuCalcInterval(&P, 0xE76E0000ull) == RKG_VOPMMU_IV_IDENTITY &&
        RkgVopMmuCalcInterval(&P, 0xE69D0800ull) == RKG_VOPMMU_IV_OTHER &&
        RkgVopMmuCalcInterval(NULL, 0u) == RKG_VOPMMU_IV_OTHER,
        "[board armbian e647] fault intervals: aperture, driver-managed range, identity window; the armbian fault "
        "0xe69d0800 is outside the Windows firmware window and in no interval");

  // 11. 打开分页的第 8 步轮询超时：AUTO_GATING 的 bit1（mmu_cfg_mode）为 0 时把两组置 1 后重试一趟（不再强制
  //     复位），重试成功；bit1 本来就是 1 时不重试，原样回第 8 步的失败。
  VopSimInit(&S, 0x18u, 0u, 0x18u, 0u, 0x00000001u, 0x00000001u);
  S.GateNeedsB1 = 1u;
  Res = RkgVopMmuPagingOnCb(&VopSimCb, &S, 0u, DirEnt, &Run, &Cfg);
  Check(Res == RKG_VID_MMU_OK && Cfg == 1u && Run.Seq.Step == 8u &&
        (S.Reg[0x004u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u && (S.Reg[0x104u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        S.Reg[0x024u / 4u] == 0x80000003u && S.Reg[0x124u / 4u] == 0x80000003u,
        "open poll timeout with mmu_cfg_mode 0: AUTO_GATING bit1 set on both groups, the retry opens both, bit0 and "
        "bit31 kept (0x80000003); the first attempt is recorded at step 8");
  VopSimInit(&S, 0x18u, 0u, 0x18u, 0x80000003u, 0x80000003u, 0x80000003u);
  S.PagingNeverOn = 1u;
  Res = RkgVopMmuPagingOnCb(&VopSimCb, &S, 0u, DirEnt, &Run, &Cfg);
  Check(Res != RKG_VID_MMU_OK && Cfg == 0u && Run.Seq.Step == 8u,
        "open poll timeout with bit1 already set on both groups: no retry, the step 8 failure is returned");
}

void
TestVopMmuStopAndUnmap (void)
{
  VOP_SIM              S;
  RKG_VID_MMU_RUN      Run;
  RKG_VOPMMU_STOP_PLAN SP;
  RKG_VOPMMU_STOP_RUN  SR;
  RKG_VOPMMU_PLAN      Plan;
  RKG_VOPMMU_PLAN      IdPlan;
  RKG_VOPMMU_MEM       Mem;
  RKG_VOPMMU_IRQ       Irq;
  RKG_VOPMMU_FW_WIN    FwWin[2];
  RKG_VOPMMU_SCAN_WIN  ScanWin[2];
  RKG_VOPMMU_UNMAP_HIT Hit;
  RKG_DISP_LAYER_WIN   Lw;
  RKG_VOPMMU_HANDBACK  HbThis;
  RKG_VOPMMU_HANDBACK  HbStored;
  RKG_VOPMMU_HANDBACK  HbMemory;
  RKG_VOPMMU_HANDBACK  HbEmpty;
  RKG_VOPMMU_HANDBACK  HbPick;
  uint8_t              Store[RKG_VOPMMU_HANDBACK_BYTES];
  uint8_t              Store2[RKG_VOPMMU_HANDBACK_BYTES];
  uint32_t             HdrMagic;
  uint32_t             HdrVersion;
  uint32_t             HdrLen;
  uint32_t             Bad = 0u;
  uint32_t             Chk;
  uint32_t             Res;
  uint32_t             D0;
  uint32_t             C0;
  uint32_t             N;
  uint32_t             Bytes;

  Section("vopmmu stop and unmap");

  // 1. 两组 STATUS 都是 0x19（分页开、空闲，开发板实测干净停机目录 0x1157f000）：先组 1 后组 0 关分页，不发强制复位、不留表，
  //    两组都没有页错误，排空一步也不做。
  Check(RkgVopMmuCalcStopPlan(1u, 0x19u, 0x19u, &SP) == RKG_VOPMMU_STOP_CLOSE &&
        SP.KeepTable == 0u && SP.Order[0] == 1u && SP.Order[1] == 0u &&
        SP.Grp[1] == RKG_VOPMMU_SGRP_NORMAL && SP.Grp[0] == RKG_VOPMMU_SGRP_NORMAL &&
        SP.CmdCount == 6u && SP.Cmd[0].Group == 1u && SP.Cmd[0].Cmd == RKG_VID_MMU_CMD_STALL &&
        SP.Cmd[3].Group == 0u && SP.Cmd[3].Cmd == RKG_VID_MMU_CMD_STALL,
        "stop plan #1 (both STATUS 0x19, check ok): group 1 then group 0 normal close, 6 commands, KeepTable 0");
  VopSimInit(&S, 0x19u, 0x1157F100u, 0x19u, 0x1157F100u, 0x80000003u, 0x80000003u);
  Mem = VopSimMem(&S);
  Res = RkgVopMmuStopCb(&VopSimCb, &S, 1u, &Run, &Mem, &SR);
  Check(Res == RKG_VID_MMU_OK && SR.KeepTable == 0u && SR.ResetMask == 0u &&
        SR.Drain[0].Rounds == 0u && SR.Drain[1].Rounds == 0u && S.DirWrites == 0u &&
        (S.Reg[0x004u / 4u] & RKG_VID_MMU_ST_PAGING) == 0u && (S.Reg[0x104u / 4u] & RKG_VID_MMU_ST_PAGING) == 0u &&
        S.Reg[0x000u / 4u] == 0u && S.Reg[0x100u / 4u] == 0u &&
        VOP_SIM_GRP(S.J[0].Off) == 1u && VOP_SIM_GRP(S.J[S.NWr - 1u].Off) == 0u &&
        VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_FORCE_RST) == 0xFFFFFFFFu,
        "stop run #1 (both STATUS 0x19): no drain (no page fault), group 1 closes before group 0, both end with paging "
        "off and DTE 0, no force reset");

  // 2. 开发板实测（第 32 包那次致命故障的现场）：组 0 STATUS = 0x20b、PAGE_FAULT_ADDR = 0x3fa8c180（目录项 0xFE），
  //    组 1 STATUS = 0x10b、PAGE_FAULT_ADDR = 0x3fa7c080（同一块 0xFE），核对通过。两组先把出错的 IOVA 指到哑页表，
  //    命令 5 才清得掉页错误：结局两组都不强制复位、不留表，目录项 0xFE 是哑页表的地址。
  Check(RkgVopMmuCalcPlan(0xE5D10000ull, 0x1FA4000ull, &Plan) == 1u,
        "[board pkg32] firmware window 0xe5d10000+0x1fa4000 plan");
  FwWin[0].On = 1u;
  FwWin[0].Pa = 0xE5D10000ull;
  FwWin[0].Len = 0ull;
  FwWin[1].On = 0u;
  FwWin[1].Pa = 0x41030000ull;
  FwWin[1].Len = 0ull;
  Chk = RkgVopMmuCalcHandbackCheck(&Plan, FwWin, 2u, &Bad);
  VopSimInit(&S, 0x20Bu, 0x1157F100u, 0x10Bu, 0x1157F100u, 0x80000003u, 0x80000003u);
  S.Reg[0x00Cu / 4u] = 0x3FA8C180u;
  S.Reg[0x10Cu / 4u] = 0x3FA7C080u;
  Mem = VopSimMem(&S);
  Res = RkgVopMmuStopCb(&VopSimCb, &S, Chk, &Run, &Mem, &SR);
  Check(Chk == 1u && Res == RKG_VID_MMU_OK && SR.KeepTable == 0u && SR.ResetMask == 0u &&
        SR.Drain[0].Drained == 1u && SR.Drain[0].Rounds == 1u && SR.Drain[0].Writes == 1u &&
        SR.Drain[1].Drained == 1u && SR.Drain[1].Rounds == 1u && SR.Drain[1].Writes == 1u &&
        S.Dir[(0x3FA8C180u >> 22) & 0x3FFu] == S.DummyPtEnt && S.DirWrites == 1u &&
        S.FaultDoneUnmapped == 0u &&
        VopSimFind(&S, 0x000u, RKG_VID_MMU_FR_DUMMY) == 0xFFFFFFFFu &&
        VopSimFind(&S, 0x100u, RKG_VID_MMU_FR_DUMMY) == 0xFFFFFFFFu &&
        VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_FORCE_RST) == 0xFFFFFFFFu &&
        VopSimFind(&S, 0x108u, RKG_VID_MMU_CMD_FORCE_RST) == 0xFFFFFFFFu &&
        (S.Reg[0x004u / 4u] & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT)) == 0u &&
        (S.Reg[0x104u / 4u] & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT)) == 0u &&
        (S.Reg[0x004u / 4u] & RKG_VOPMMU_ST_REPLAY_EMPTY) != 0u &&
        (S.Reg[0x104u / 4u] & RKG_VOPMMU_ST_REPLAY_EMPTY) != 0u &&
        S.Reg[0x000u / 4u] == 0u && S.Reg[0x100u / 4u] == 0u && S.Reg[0x01Cu / 4u] == 0u && S.Reg[0x11Cu / 4u] == 0u,
        "[board pkg32] stop run #2 (grp0 0x20b at 0x3fa8c180, grp1 0x10b at 0x3fa7c080, check ok): both groups point "
        "directory entry 0xfe at the dummy page table before command 5, no force reset (mask 0x0), no 0xcafeb000 write, "
        "paging off, page fault clear, replay buffer empty, DTE 0, KeepTable 0");

  // 2b. 同一份输入、但不给排空用的表对象（Mem 为空）：命令 5 之后硬件重放同一笔未映射的读，页错误清不掉，两组都进强制
  //     复位。这一例是"只有命令 5、没有排空"时的结局：驱动在这种情况下不做表项写入，两组都被强制复位。
  VopSimInit(&S, 0x20Bu, 0x1157F100u, 0x10Bu, 0x1157F100u, 0x80000003u, 0x80000003u);
  S.Reg[0x00Cu / 4u] = 0x3FA8C180u;
  S.Reg[0x10Cu / 4u] = 0x3FA7C080u;
  Res = RkgVopMmuStopCb(&VopSimCb, &S, 1u, &Run, NULL, &SR);
  Check(Res == RKG_VID_MMU_OK && SR.KeepTable == 0u && SR.ResetMask == 0x3u &&
        SR.Drain[0].Rounds == 0u && SR.Drain[1].Rounds == 0u && S.DirWrites == 0u &&
        VopSimFind(&S, 0x000u, RKG_VID_MMU_FR_DUMMY) != 0xFFFFFFFFu &&
        VopSimFind(&S, 0x100u, RKG_VID_MMU_FR_DUMMY) != 0xFFFFFFFFu,
        "stop run #2b (the same pkg32 input with no table object for the drain): command 5 alone cannot clear the page "
        "fault, both groups end in the force reset (mask 0x3)");

  // 2c. 排空的第三种结局：命令 5 清掉了页错误、重放缓冲却迟迟不空（模拟器清 bit1 但不置 bit4）。这一组已经不带页错误，
  //     计划按"分页已开、无页错误"的常规路径关掉、不强制复位；排空的结论单列为 ReplayPending，日志行分开写（不写
  //     "仍在页错误态"）。
  VopSimInit(&S, 0x20Bu, 0x1157F100u, 0x19u, 0x1157F100u, 0x80000003u, 0x80000003u);
  S.ReplayNeverEmpty = 1u;
  S.Reg[0x00Cu / 4u] = 0x3FA8C180u;
  Mem = VopSimMem(&S);
  Res = RkgVopMmuStopCb(&VopSimCb, &S, 1u, &Run, &Mem, &SR);
  Check(Res == RKG_VID_MMU_OK && SR.KeepTable == 0u && SR.ResetMask == 0u &&
        SR.Drain[0].Drained == 0u && SR.Drain[0].ReplayPending == 1u && SR.Drain[0].Rounds == 1u &&
        SR.Drain[0].Writes == 1u && (SR.Drain[0].Status & RKG_VID_MMU_ST_FAULT) == 0u &&
        (SR.Drain[0].Status & RKG_VOPMMU_ST_REPLAY_EMPTY) == 0u &&
        S.Dir[0xFEu] == S.DummyPtEnt && S.FaultDoneUnmapped == 0u &&
        VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_FORCE_RST) == 0xFFFFFFFFu &&
        (S.Reg[0x004u / 4u] & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT)) == 0u,
        "stop run #2c (grp0 0x20b whose page fault clears but the replay buffer never empties): Drained 0 with "
        "ReplayPending 1, one table write, no force reset (mask 0x0), paging closed as if there were no page fault");

  // 3. 整卡复位之后重启 GPU 设备那次的输入：组 0 STATUS = 0x10b、PAGE_FAULT_ADDR = 0xa5756200（目录项 0x295），组 1
  //    分页已关（0x18）。排空只动组 0，目录项 0x295 写成哑页表。
  VopSimInit(&S, 0x10Bu, 0x1157F100u, 0x18u, 0u, 0x80000003u, 0x80000003u);
  S.Reg[0x00Cu / 4u] = 0xA5756200u;
  Mem = VopSimMem(&S);
  Res = RkgVopMmuStopCb(&VopSimCb, &S, 1u, &Run, &Mem, &SR);
  Check(Res == RKG_VID_MMU_OK && SR.KeepTable == 0u && SR.ResetMask == 0u &&
        SR.Drain[0].Drained == 1u && SR.Drain[0].Rounds == 1u && SR.Drain[1].Rounds == 0u &&
        S.Dir[0x295u] == S.DummyPtEnt && S.DirWrites == 1u && S.FaultDoneUnmapped == 0u &&
        VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_FORCE_RST) == 0xFFFFFFFFu &&
        (S.Reg[0x004u / 4u] & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT)) == 0u,
        "[board e737] stop run #3 (grp0 0x10b at 0xa5756200, grp1 0x18): group 0 only, directory entry 0x295 written "
        "with the dummy page table, no force reset, group 1 untouched");

  // 4. 反例一：组 0 的页错误永远清不掉（模拟器不认表项），且出错地址不变 → 一轮之后不再做（地址没变），
  //    强制复位兜底，结局与排空之前相同（ResetMask 置位、自己没有 0xcafeb000 之外的多余写）。计划按排空之后的
  //    STATUS 算：组 0 仍是 0x20b，因此是"页错误 + 停顿失败后强制复位"那一类。
  VopSimInit(&S, 0x20Bu, 0x1157F100u, 0x19u, 0x1157F100u, 0x80000003u, 0x80000003u);
  S.FaultStickyMask = 1u;
  S.Reg[0x00Cu / 4u] = 0x3FA8C180u;
  Mem = VopSimMem(&S);
  Check(RkgVopMmuCalcStopPlan(1u, 0x20Bu, 0x19u, &SP) == RKG_VOPMMU_STOP_CLOSE && SP.KeepTable == 0u &&
        SP.Grp[1] == RKG_VOPMMU_SGRP_NORMAL && SP.Grp[0] == RKG_VOPMMU_SGRP_FAULT &&
        SP.Cmd[SP.CmdCount - 1u].Group == 0u && SP.Cmd[SP.CmdCount - 1u].Stage == 1u &&
        SP.Cmd[SP.CmdCount - 1u].Cmd == RKG_VID_MMU_CMD_FORCE_RST,
        "stop plan #4 (grp0 0x20b after a failed drain, grp1 0x19, check ok): group 1 normal, group 0 fault + "
        "stage-1 force reset");
  Res = RkgVopMmuStopCb(&VopSimCb, &S, Chk, &Run, &Mem, &SR);
  D0 = VopSimFind(&S, 0x000u, RKG_VID_MMU_FR_DUMMY);
  C0 = VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_FORCE_RST);
  Check(Res == RKG_VID_MMU_OK && SR.KeepTable == 0u && SR.ResetMask == 1u && SR.FaultStatus[0] == 0x20Bu &&
        SR.Drain[0].Drained == 0u && SR.Drain[0].Rounds == 1u && SR.Drain[0].Stuck == 1u &&
        SR.Drain[0].Writes == 1u && SR.Drain[0].LastIova == 0x3FA8C180ull &&
        S.J[0].Off == 0x008u && S.J[0].Val == RKG_VID_MMU_CMD_ZAP &&
        VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_FLT_DONE) < D0 && D0 < C0 &&
        (S.Reg[0x004u / 4u] & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT)) == 0u &&
        (S.Reg[0x104u / 4u] & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT)) == 0u &&
        S.Reg[0x000u / 4u] == 0u && S.Reg[0x100u / 4u] == 0u && S.Reg[0x01Cu / 4u] == 0u && S.Reg[0x11Cu / 4u] == 0u,
        "[board] stop run #4 (grp0 0x20b whose page fault never clears, same iova every time): one drain round then "
        "stop, force reset is the only way out, paging off, fault cleared, DTE 0, KeepTable 0");

  // 5. 反例二：每一轮都换一个没有映射的 4 MiB 块继续出错（出错地址每次都变）→ 做到轮数上限 16 轮为止，之后强制复位。
  //    这一例核的是上限：轮数不能无限做下去。
  VopSimInit(&S, 0x20Bu, 0x1157F100u, 0x19u, 0x1157F100u, 0x80000003u, 0x80000003u);
  S.FaultAdvance = 1u;
  S.Reg[0x00Cu / 4u] = 0x3FA8C180u;
  Mem = VopSimMem(&S);
  Res = RkgVopMmuStopCb(&VopSimCb, &S, 1u, &Run, &Mem, &SR);
  Check(Res == RKG_VID_MMU_OK && SR.KeepTable == 0u && SR.ResetMask == 1u && SR.Drain[0].Drained == 0u &&
        SR.Drain[0].Rounds == RKG_VOPMMU_DRAIN_ROUNDS && SR.Drain[0].Writes == RKG_VOPMMU_DRAIN_ROUNDS &&
        S.DirWrites == RKG_VOPMMU_DRAIN_ROUNDS &&
        VopSimFind(&S, 0x008u, RKG_VID_MMU_CMD_FORCE_RST) != 0xFFFFFFFFu &&
        (S.Reg[0x004u / 4u] & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT)) == 0u,
        "stop run #5 (a hardware that faults again at a new 4 MiB block on every command 5): the drain stops at the "
        "16-round cap, one table write per round, then the force reset closes the group");

  // 6. 同 2 的情形，但核对不通过（某使能窗口 MST = 0x41030000 在光圈内）：不排空、不关分页、留表。
  FwWin[1].On = 1u;
  Chk = RkgVopMmuCalcHandbackCheck(&Plan, FwWin, 2u, &Bad);
  VopSimInit(&S, 0x20Bu, 0x1157F100u, 0x19u, 0x1157F100u, 0x80000003u, 0x80000003u);
  S.Reg[0x00Cu / 4u] = 0x3FA8C180u;
  Mem = VopSimMem(&S);
  Res = RkgVopMmuStopCb(&VopSimCb, &S, Chk, &Run, &Mem, &SR);
  Check(Chk == 0u && Bad == 1u && SR.Plan.Outcome == RKG_VOPMMU_STOP_KEEP && Res != RKG_VID_MMU_OK &&
        SR.KeepTable == 1u && S.NWr == 0u && S.DirWrites == 0u &&
        S.Reg[0x004u / 4u] == 0x20Bu && S.Reg[0x104u / 4u] == 0x19u,
        "stop #6 (grp0 0x20b, grp1 0x19, active window still at aperture 0x41030000): check fails, no drain, 0 writes, "
        "KeepTable 1");

  // 7. 两组都是 0x18（分页关）：什么都不发，不留表。
  VopSimInit(&S, 0x18u, 0u, 0x18u, 0u, 0x80000003u, 0x80000003u);
  Mem = VopSimMem(&S);
  Res = RkgVopMmuStopCb(&VopSimCb, &S, 1u, &Run, &Mem, &SR);
  Check(SR.Plan.Outcome == RKG_VOPMMU_STOP_ALREADY_OFF && SR.Plan.CmdCount == 0u && Res == RKG_VID_MMU_OK &&
        SR.KeepTable == 0u && S.NWr == 0u,
        "stop #7 (both STATUS 0x18): nothing written, KeepTable 0");

  // 8. 运行期排空（ISR）：组 0 在 0xa5756200 出错（光圈之外、目录项 0x295 无效）→ 命令 5 之前把目录项 0x295 写成
  //    哑页表，页错误当场清掉；同一路光圈内的 0x40001000 不写表（表项归 MAP/UNMAP）。
  RkgVopMmuIsrReset(&Irq);
  Irq.Claim = 1u;
  VopSimInit(&S, 0x10Bu, 0x1157F100u, 0x18u, 0u, 0x80000003u, 0x80000003u);
  S.Reg[0x020u / 4u] = RKG_VID_MMU_INT_PAGE;
  S.Reg[0x00Cu / 4u] = 0xA5756200u;
  Mem = VopSimMem(&S);
  N = RkgVopMmuIsrRun(&VopSimCb, &S, &Irq, &Plan, &Mem);
  Check(N == 1u && Irq.Drain[0] == 1u && S.Dir[0x295u] == S.DummyPtEnt && S.DirWrites == 1u &&
        S.FaultDoneUnmapped == 0u && S.J[0].Off == 0x008u && S.J[0].Val == RKG_VID_MMU_CMD_ZAP &&
        S.J[1].Off == 0x008u && S.J[1].Val == RKG_VID_MMU_CMD_FLT_DONE &&
        (S.Reg[0x004u / 4u] & RKG_VID_MMU_ST_FAULT) == 0u,
        "[board e737] isr drain: a page fault at 0xa5756200 writes directory entry 0x295 with the dummy page table "
        "before command 4 and command 5, and the page fault is gone afterwards");
  S.NWr = 0u;
  S.DirWrites = 0u;
  S.Reg[0x004u / 4u] = 0x10Bu;
  S.Reg[0x020u / 4u] = RKG_VID_MMU_INT_PAGE;
  S.Reg[0x00Cu / 4u] = 0x40001000u;                    // 光圈基址之后的第一页：表项由 MAP/UNMAP 写
  N = RkgVopMmuIsrRun(&VopSimCb, &S, &Irq, &Plan, &Mem);
  Check(N == 1u && Irq.Drain[0] == 1u && S.DirWrites == 0u && S.J[0].Off == 0x008u &&
        S.J[0].Val == RKG_VID_MMU_CMD_ZAP && S.J[1].Val == RKG_VID_MMU_CMD_FLT_DONE,
        "isr drain: a page fault at 0x40001000 (inside the aperture) writes no table entry: the Isr leaves that "
        "directory entry to MAP/UNMAP and only sends command 4 and command 5");
  Irq.Claim = 0u;

  // 8b. 恒等窗口刚补进规划、那一块还没有表项落下的当口：ISR 不写（补恒等窗口的顺序是"先扩规划、再写表项"，两笔之间
  //     的这段地址必须已经算在恒等窗口里）。规划里的恒等窗口取开发板实测的固件窗口 0xe5d10000 + 0x1fa4000，
  //     出错地址取其中的 0xe69d0800（与上面那条 IO_OTHER 的判定同一口径）；目录项无效时也不写。
  memset(&IdPlan, 0, sizeof(IdPlan));
  Check(RkgVopMmuCalcPlan(0xE5D10000ull, 0x1FA4000ull, &IdPlan) == 1u && IdPlan.Identity == 1u &&
        IdPlan.IdDirFirst == 0x397u && IdPlan.IdDirLast == 0x39Fu,
        "[board pkg32] identity window 0xe5d10000+0x1fa4000 covers directory entries 0x397..0x39f");
  Check(RkgVopMmuCalcIsrDrain(&IdPlan, 0xE69D0800ull, 0u, 0x80000005u, NULL) == 0u &&
        RkgVopMmuCalcInterval(&IdPlan, 0xE69D0800ull) == RKG_VOPMMU_IV_IDENTITY,
        "isr drain: an address inside the identity window the plan already holds writes no table entry, even while "
        "its directory entry is still invalid (0xe69d0800)");
  S.NWr = 0u;
  S.DirWrites = 0u;
  S.Reg[0x004u / 4u] = 0x10Bu;
  S.Reg[0x020u / 4u] = RKG_VID_MMU_INT_PAGE;
  S.Reg[0x00Cu / 4u] = 0xE69D0800u;                    // 恒等窗口里的一页：表项由补恒等窗口那一步写
  RkgVopMmuIsrReset(&Irq);
  Irq.Claim = 1u;
  N = RkgVopMmuIsrRun(&VopSimCb, &S, &Irq, &IdPlan, &Mem);
  Check(N == 1u && Irq.Drain[0] == 0u && S.DirWrites == 0u && S.J[1].Val == RKG_VID_MMU_CMD_FLT_DONE,
        "isr run: a page fault at 0xe69d0800 inside the identity window leaves the directory entry to the identity "
        "window step and only sends command 4 and command 5");
  Irq.Claim = 0u;

  // 9. 交还记录跨驱动映像重载保留（打包、解包与选用）：交还时写进设备硬件键下那个易失子键的值读回来必须逐项相同
  //    （映像重载之后静态变量是空的，关联行只能靠它）；读到旧值（存储里那份）优先；读不到时退回这份映像里的记录；
  //    两份都没有时回 0，关联行写"没有交回记录"；不是本驱动的值（标识或版本不对、长度不够）当读不到。
  memset(&HbThis, 0, sizeof(HbThis));
  HbThis.Have = 1u;
  HbThis.ResetMask = 1u;
  HbThis.Status[0] = 0x20Bu;
  HbThis.Status[1] = 0x10Bu;
  HbThis.FaultGroup = 0u;
  HbThis.FaultIova = 0x3FA8C180ull;
  memset(Store, 0, sizeof(Store));
  Bytes = RkgVopMmuCalcHandbackPack(&HbThis, Store, sizeof(Store));
  Check(Bytes == RKG_VOPMMU_HANDBACK_BYTES && RkgVopMmuCalcHandbackUnpack(Store, Bytes, &HbStored) == 1u &&
        HbStored.Have == 1u && HbStored.ResetMask == 1u && HbStored.Status[0] == 0x20Bu &&
        HbStored.Status[1] == 0x10Bu && HbStored.FaultGroup == 0u && HbStored.FaultIova == 0x3FA8C180ull,
        "handback store: a record of the pkg32 handback is packed into 40 bytes and unpacks to the same fields "
        "(mask 0x1, grp0 0x20b, grp1 0x10b, iova 0x3fa8c180)");
  Check(RkgVopMmuCalcHandbackUnpack(Store, RKG_VOPMMU_HANDBACK_BYTES - 1u, &HbStored) == 0u &&
        RkgVopMmuCalcHandbackUnpack(NULL, 0u, &HbStored) == 0u && HbStored.Have == 0u &&
        RkgVopMmuCalcHandbackPack(&HbThis, NULL, RKG_VOPMMU_HANDBACK_BYTES) == 0u &&
        RkgVopMmuCalcHandbackPack(&HbThis, Store, RKG_VOPMMU_HANDBACK_BYTES - 1u) == 0u,
        "handback store: short buffers are refused on both directions, an empty value unpacks to Have 0");
  Store[0] ^= 0xFFu;                                   // 标识不对：不是本驱动写的值
  Check(RkgVopMmuCalcHandbackUnpack(Store, RKG_VOPMMU_HANDBACK_BYTES, &HbStored) == 0u && HbStored.Have == 0u &&
        RkgVopMmuCalcHandbackWhy(Store, RKG_VOPMMU_HANDBACK_BYTES) == RKG_VOPMMU_HB_WHY_MAGIC,
        "handback store: a foreign value (wrong magic) counts as not read, and the reason says the magic is not ours");
  // 解不开的原因是分开报的（日志按原因各写第一次）：标识、版本、长度、字节数不够、空值各说各的；
  // 记录开头的三项原值另取（日志里写字段的取值）。
  (void)RkgVopMmuCalcHandbackPack(&HbThis, Store, sizeof(Store));
  memcpy(Store2, Store, sizeof(Store2));
  Store2[4] = 9u;                                      // 标识对、版本不认识
  Check(RkgVopMmuCalcHandbackWhy(Store2, RKG_VOPMMU_HANDBACK_BYTES) == RKG_VOPMMU_HB_WHY_VERSION,
        "handback store: a record of an unknown version reports the version as the reason");
  Store[8] = 39u;                                      // 记录自己写的长度不是 40
  Check(RkgVopMmuCalcHandbackWhy(Store, RKG_VOPMMU_HANDBACK_BYTES) == RKG_VOPMMU_HB_WHY_LEN,
        "handback store: a record whose length field is not 40 bytes reports the length as the reason");
  Check(RkgVopMmuCalcHandbackWhy(Store, 12u) == RKG_VOPMMU_HB_WHY_SHORT &&
        RkgVopMmuCalcHandbackWhy(NULL, 40u) == RKG_VOPMMU_HB_WHY_NULL &&
        RkgVopMmuCalcHandbackWhy(Store, RKG_VOPMMU_HANDBACK_BYTES) != RKG_VOPMMU_HB_WHY_OK,
        "handback store: a short value and an empty value report their own reasons");
  Check(strcmp(RkgVopMmuCalcHandbackWhyName(RKG_VOPMMU_HB_WHY_OK), "a complete record") == 0 &&
        strcmp(RkgVopMmuCalcHandbackWhyName(RKG_VOPMMU_HB_WHY_MAGIC),
               "the magic is not the one this driver writes") == 0 &&
        strcmp(RkgVopMmuCalcHandbackWhyName(99u), "unknown") == 0,
        "handback store: every reason has a name for the log line, an out-of-range reason says unknown");
  RkgVopMmuCalcHandbackHdr(Store, RKG_VOPMMU_HANDBACK_BYTES, &HdrMagic, &HdrVersion, &HdrLen);
  Check(HdrMagic == RKG_VOPMMU_HANDBACK_MAGIC && HdrVersion == RKG_VOPMMU_HANDBACK_VERSION && HdrLen == 39u,
        "handback store: the header reader gives the magic, the version and the raw length field (39) for the log");
  RkgVopMmuCalcHandbackHdr(Store, 5u, &HdrMagic, &HdrVersion, &HdrLen);
  Check(HdrMagic == RKG_VOPMMU_HANDBACK_MAGIC && HdrVersion == 0u && HdrLen == 0u,
        "handback store: a value shorter than the header gives 0 for the fields it cannot read");
  RkgVopMmuCalcHandbackHdr(NULL, 40u, &HdrMagic, &HdrVersion, &HdrLen);
  Check(HdrMagic == 0u && HdrVersion == 0u && HdrLen == 0u,
        "handback store: an empty value gives 0 for all three header fields");
  (void)RkgVopMmuCalcHandbackPack(&HbThis, Store, sizeof(Store));

  // 9a. 读到旧值：映像重载之后这份映像里没有记录（模拟空白），存储里是上一次交还的那条 → 用存储里的。
  memset(&HbEmpty, 0, sizeof(HbEmpty));
  Check(RkgVopMmuCalcHandbackUnpack(Store, RKG_VOPMMU_HANDBACK_BYTES, &HbStored) == 1u &&
        RkgVopMmuCalcHandbackPick(&HbEmpty, &HbStored, &HbPick) == 1u && HbPick.Have == 1u &&
        HbPick.ResetMask == 1u && HbPick.Status[0] == 0x20Bu && HbPick.FaultIova == 0x3FA8C180ull,
        "handback store: after a driver image reload (empty memory record) the read-back record is used: mask 0x1, "
        "grp0 0x20b, iova 0x3fa8c180");

  // 9b. 两份都有时用存储里那份（交还时就写进去了，两份应当一样；这里给内存那份不同的值，证明用的是读回的那份）。
  memset(&HbMemory, 0, sizeof(HbMemory));
  HbMemory.Have = 1u;
  HbMemory.ResetMask = 0x3u;
  HbMemory.Status[0] = 0x19u;
  HbMemory.FaultIova = 0xA5756200ull;
  Check(RkgVopMmuCalcHandbackPick(&HbMemory, &HbStored, &HbPick) == 1u && HbPick.ResetMask == 1u &&
        HbPick.Status[0] == 0x20Bu && HbPick.FaultIova == 0x3FA8C180ull,
        "handback store: when both exist the record read back from the device key wins (mask 0x1, iova 0x3fa8c180)");

  // 9c. 读不到存储（子键不存在）：退回这份映像里的记录。
  Check(RkgVopMmuCalcHandbackPick(&HbMemory, NULL, &HbPick) == 1u && HbPick.Have == 1u &&
        HbPick.ResetMask == 0x3u && HbPick.Status[0] == 0x19u && HbPick.FaultIova == 0xA5756200ull,
        "handback store: with nothing readable in the device key the record of this image is used (mask 0x3)");

  // 9d. 两份都没有：回 0，关联行写"没有交回记录"。
  Check(RkgVopMmuCalcHandbackPick(&HbEmpty, NULL, &HbPick) == 0u && HbPick.Have == 0u &&
        RkgVopMmuCalcHandbackPick(&HbEmpty, &HbEmpty, &HbPick) == 0u && HbPick.Have == 0u &&
        HbPick.ResetMask == 0u && HbPick.FaultIova == 0ull,
        "handback store: no record in either place returns 0 and the link line says that no handback was recorded");

  // ---- UNMAP 命中核对（开发板实测：CLUSTER1 扫 0x41030000，UNMAP #9 [0x41030000, +2072 页)） ----
  memset(ScanWin, 0, sizeof(ScanWin));
  ScanWin[0].Win = RKG_DISP_WIN_CLUSTER1;
  ScanWin[0].Enabled = 1u;
  ScanWin[0].Ctrl = 1u;
  ScanWin[0].Mst = 0x41030000ull;
  Check(RkgVopMmuCalcUnmapScanHit(0x41030000ull, 2072ull, ScanWin, 1u, &Hit) == 1u &&
        Hit.Count == 1u && Hit.Items[0].Win == RKG_DISP_WIN_CLUSTER1 && Hit.Items[0].Chroma == 0u &&
        Hit.Items[0].HitMst == 0x41030000ull,
        "[board e680 unmap #9] unmap #1: CLUSTER1 enabled at 0x41030000 overlaps [0x41030000, +2072 pages)");

  ScanWin[0].Enabled = 0u;
  ScanWin[0].Ctrl = 0u;
  Check(RkgVopMmuCalcUnmapScanHit(0x41030000ull, 2072ull, ScanWin, 1u, &Hit) == 0u && Hit.Count == 0u,
        "unmap #2: CLUSTER1 WIN_EN = 0 with leftover MST 0x41030000 does not hit");

  ScanWin[0].Enabled = 1u;
  ScanWin[0].Ctrl = 1u;
  ScanWin[0].Mst = 0x40000000ull;
  Check(RkgVopMmuCalcUnmapScanHit(0x41030000ull, 2072ull, ScanWin, 1u, &Hit) == 0u && Hit.Count == 0u,
        "unmap #3: CLUSTER1 enabled at 0x40000000 does not hit [0x41030000, +2072 pages)");

  ScanWin[1].Win = RKG_DISP_WIN_ESMART0;
  ScanWin[1].Enabled = 1u;
  ScanWin[1].Ctrl = 0x00010009u;
  ScanWin[1].SemiPlanar = 1u;
  ScanWin[1].Mst = 0x40000000ull;
  ScanWin[1].UvMst = 0x41250000ull;
  Check(RkgVopMmuCalcUnmapScanHit(0x41030000ull, 2072ull, ScanWin, 2u, &Hit) == 1u &&
        Hit.Items[0].Win == RKG_DISP_WIN_ESMART0 && Hit.Items[0].Chroma == 1u &&
        Hit.Items[0].HitMst == 0x41250000ull,
        "unmap #4: ESMART0 semi-planar YUV with luma 0x40000000 outside and chroma 0x41250000 inside UNMAP hits");

  // ---- 整卡复位之后的三笔 UNMAP（开发板实测：OVL_PORT_SEL 0xa5a47730，第二个口 VP1 出帧，CLUSTER1 扫 0x41030000；
  //      UNMAP #2 0x40000000、#3 0x40818000、#4 0x41030000，各 2072 页）。Enabled 按核对一侧的组合取：使能位为 1 且
  //      归属字段（按窗口表的 PortOffset，RkgDispCalcLayerWinOwner）指向的 VP 在出帧。 ----
  // 对照：旧口径把窗口寄存器块偏移 Lw.Offset（CLUSTER1 为 0x1200）当成归属字段序号，移位量 16 + 2 × 0x1200 远超
  // 31 位，ARM64 与 x64 的移位指令按模 32 取到 [17:16]，读数 0xa5a47730 在那里是 0，CLUSTER1 判不到 VP1，在扫核对因此
  // 漏报；新口径按窗口表的 PortOffset（CLUSTER1 为 1）取 [19:18]，得到 VP1。只断言旧口径"不是 VP1"，不依赖越界移位的值。
  memset(&Lw, 0, sizeof(Lw));
  Check(RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER1, &Lw) != 0u && Lw.Offset == 0x1200u && Lw.PortOffset == 1u &&
            RkgDispCalcLayerOwner(0xa5a47730u, Lw.Offset) != 1u &&
            RkgDispCalcLayerWinOwner(0xa5a47730u, RKG_DISP_WIN_CLUSTER1) == 1u,
        "[board pkg23] OVL_PORT_SEL 0xa5a47730: CLUSTER1 owner by window block offset 0x1200 is not vp1, by the "
        "owner field index 1 it is vp1");
  memset(ScanWin, 0, sizeof(ScanWin));
  ScanWin[0].Win = RKG_DISP_WIN_CLUSTER1;
  ScanWin[0].Ctrl = 1u;
  ScanWin[0].Mst = 0x41030000ull;
  ScanWin[0].Enabled = (RkgDispCalcLayerWinOwner(0xa5a47730u, RKG_DISP_WIN_CLUSTER1) == 1u) ? 1u : 0u;   // VP1 出帧
  Check(ScanWin[0].Enabled == 1u &&
            RkgVopMmuCalcUnmapScanHit(0x40000000ull, 2072ull, ScanWin, 1u, &Hit) == 0u &&
            RkgVopMmuCalcUnmapScanHit(0x40818000ull, 2072ull, ScanWin, 1u, &Hit) == 0u,
        "[board pkg23 unmap #2 #3] CLUSTER1 owned by vp1 at 0x41030000: [0x40000000, +2072) and [0x40818000, +2072) "
        "do not hit");
  Check(RkgVopMmuCalcUnmapScanHit(0x41030000ull, 2072ull, ScanWin, 1u, &Hit) == 1u &&
            Hit.Items[0].Win == RKG_DISP_WIN_CLUSTER1 && Hit.Items[0].HitMst == 0x41030000ull,
        "[board pkg23 unmap #4] CLUSTER1 owned by vp1 at 0x41030000 overlaps [0x41030000, +2072 pages)");
}

// =====================================================================================================================
// vopmmu aperture：光圈段一段的 MAP/UNMAP——核对（段号、光圈内的范围、MDL、哑页、表）与逐页
//   填表（driver/vopmmu_calc.c 的 RkgVopMmuCalcApWrite）。本平台没有收到过这两种分页操作，输入按 WDK 的头文件取值：
//   Flags.CacheCoherent 0 与 1、hAllocation NULL 与非 NULL、SegmentId 1 与 2 各一遍
//   （[SDK: shared/d3dkmddi.h] 的 MapApertureSegment / UnmapApertureSegment 与 DXGK_MAPAPERTUREFLAGS）。
//   页号与表项的期望值取脚本算出的那一组：段内偏移 0x10 的 3 页、PFN 0x123456 / 0xABCDEF / 0x1234567 → 表项 0x23456107 /
//   0xBCDEFA07 / 0x34567217，目录项 0x100、页表下标 0x10～0x12，IOVA 从 0x40010000 起。
// =====================================================================================================================

#define VOP_AP_REC 16u

// 模拟的页表写入口：记下每一次 (目录项, 页表下标, 表项)；超过容量只计数，用来查出多写的页
typedef struct _VOP_AP_RECORD {
  uint32_t N;
  uint32_t Dir[VOP_AP_REC];
  uint32_t Pte[VOP_AP_REC];
  uint32_t Ent[VOP_AP_REC];
} VOP_AP_RECORD;

static void
VopApSet (void *Ctx, uint32_t Dir, uint32_t Pte, uint32_t Ent)
{
  VOP_AP_RECORD *R = (VOP_AP_RECORD *)Ctx;

  if (R->N < VOP_AP_REC) {
    R->Dir[R->N] = Dir;
    R->Pte[R->N] = Pte;
    R->Ent[R->N] = Ent;
  }
  R->N++;
}

// 模拟的 MDL PFN 数组：按下标取物理地址，并数被取了几次（拒绝时应当是 0）
typedef struct _VOP_AP_PA {
  const uint64_t *Pa;
  uint32_t        Calls;
} VOP_AP_PA;

static uint64_t
VopApPa (void *Ctx, uint32_t Index)
{
  VOP_AP_PA *P = (VOP_AP_PA *)Ctx;

  P->Calls++;
  return P->Pa[Index];
}

void
TestVopMmuAperture (void)
{
  RKG_VOPMMU_PLAN     P;
  RKG_VOPMMU_APREQ    Req;
  RKG_VOPMMU_PTE_SINK Sink;
  RKG_VOPMMU_PA_SRC   Pa;
  VOP_AP_RECORD       R;
  VOP_AP_PA           Src;
  // 第 0 页是 MdlOffset 之前的页（期望值里用不到），第 1～3 页是那三个 PFN
  // 第 4～15 页为 0：第 3 组用例按 16 页的 MDL 映射光圈末尾 16 页，驱动按下标读满 16 项，数组短于 MdlPages 会读出界；
  //   那一例只核对表项的位置，不核对取到的物理地址
  static const uint64_t Phys[16] = { 0x1000ull, 0x123456000ull, 0xABCDEF000ull, 0x1234567000ull };
  uint32_t            Cc;
  uint32_t            Al;
  uint32_t            Seg;
  uint32_t            St;

  Section("KMD-MEM-SCAN.T7 vopmmu aperture");
  Check(RkgVopMmuCalcPlan(0xE76E0000ull, 0x7E9000ull, &P) == 1u && P.ApertureBase == 0x40000000ull &&
        P.ApertureDirFirst == 0x100u,
        "plan for the 1080p board values (firmware 0xe76e0000 + 0x7e9000): base 0x40000000, directory entry 0x100; "
        "the mapping cases below use this plan");
  Sink.Ctx = &R;
  Sink.Set = VopApSet;
  Src.Pa = Phys;
  Src.Calls = 0u;
  Pa.Ctx = &Src;
  Pa.Get = VopApPa;

  // 1. MAP 的八个真实输入组合：CacheCoherent 0/1 × hAllocation NULL/非 NULL × SegmentId 1/2。段 1 写三页、段 2 拒绝
  for (Cc = 0u; Cc <= 1u; Cc++) {
    for (Al = 0u; Al <= 1u; Al++) {
      for (Seg = 1u; Seg <= 2u; Seg++) {
        memset(&R, 0, sizeof(R));
        memset(&Req, 0, sizeof(Req));
        Req.Map = 1u;
        Req.SegmentId = Seg;
        Req.OffsetInPages = 0x10u;
        Req.NumberOfPages = 3u;
        Req.HaveMdl = 1u;
        Req.MdlOffset = 1u;
        Req.MdlPages = 4u;
        Req.CacheCoherent = Cc;
        Req.HaveAllocation = Al;
        Src.Calls = 0u;
        St = RkgVopMmuCalcApWrite(&P, 1u, &Req, &Pa, &Sink);
        if (Seg == 1u) {
          Check(St == RKG_VOPMMU_AP_OK && R.N == 3u && Src.Calls == 3u &&
                R.Dir[0] == 0x100u && R.Pte[0] == 0x10u && R.Ent[0] == 0x23456107u &&
                R.Dir[1] == 0x100u && R.Pte[1] == 0x11u && R.Ent[1] == 0xBCDEFA07u &&
                R.Dir[2] == 0x100u && R.Pte[2] == 0x12u && R.Ent[2] == 0x34567217u,
                "[cc %u alloc %u] map seg 1 off 0x10 pages 3: three entries in directory 0x100 at 0x10..0x12 with "
                "the T5 expected values, PFN index = MdlOffset + i; hAllocation NULL or not does not change the "
                "write", Cc, Al);
        } else {
          Check(St == RKG_VOPMMU_AP_SEG && R.N == 0u && Src.Calls == 0u,
                "[cc %u alloc %u] SegmentId 2 is not the aperture: rejected, no entry written and no PFN read", Cc, Al);
        }
      }
    }
  }

  // 2. UNMAP 的四个真实输入组合：hAllocation NULL/非 NULL × SegmentId 1/2，哑页 0xE0000000
  for (Al = 0u; Al <= 1u; Al++) {
    for (Seg = 1u; Seg <= 2u; Seg++) {
      memset(&R, 0, sizeof(R));
      memset(&Req, 0, sizeof(Req));
      Req.Map = 0u;
      Req.SegmentId = Seg;
      Req.OffsetInPages = 0x10u;
      Req.NumberOfPages = 3u;
      Req.HaveAllocation = Al;
      Req.DummyPa = 0xE0000000ull;
      St = RkgVopMmuCalcApWrite(&P, 1u, &Req, NULL, &Sink);
      if (Seg == 1u) {
        Check(St == RKG_VOPMMU_AP_OK && R.N == 3u &&
              R.Dir[0] == 0x100u && R.Pte[0] == 0x10u && R.Ent[0] == 0xE0000007u &&
              R.Dir[2] == 0x100u && R.Pte[2] == 0x12u && R.Ent[2] == 0xE0000007u,
              "[alloc %u] unmap seg 1 off 0x10 pages 3 to dummy 0xe0000000: the same three entries all point to "
              "the dummy page (0xe0000007); no PFN source is used", Al);
      } else {
        Check(St == RKG_VOPMMU_AP_SEG && R.N == 0u,
              "[alloc %u] unmap non-aperture SegmentId 2: rejected, no entry written", Al);
      }
    }
  }

  // 3. 光圈内的范围：总数等于 262,144 页时通过，多一页、0 页、起点在尾上与 64 位回绕都拒绝，且一个表项也不写
  memset(&Req, 0, sizeof(Req));
  Req.Map = 1u;
  Req.SegmentId = 1u;
  Req.OffsetInPages = 0x3FFF0u;
  Req.NumberOfPages = 0x10u;
  Req.HaveMdl = 1u;
  Req.MdlOffset = 0u;
  Req.MdlPages = 0x10u;
  memset(&R, 0, sizeof(R));
  St = RkgVopMmuCalcApWrite(&P, 1u, &Req, &Pa, &Sink);
  Check(St == RKG_VOPMMU_AP_OK && R.N == 0x10u && R.Dir[0] == 0x1FFu && R.Pte[0] == 0x3F0u &&
        R.Dir[15] == 0x1FFu && R.Pte[15] == 0x3FFu,
        "offset 0x3fff0 with 16 pages ends exactly at the 262,144th aperture page: accepted, entries 0x3f0..0x3ff "
        "of directory 0x1ff");
  Req.NumberOfPages = 0x11u;
  Req.MdlPages = 0x11u;
  memset(&R, 0, sizeof(R));
  St = RkgVopMmuCalcApWrite(&P, 1u, &Req, &Pa, &Sink);
  Check(St == RKG_VOPMMU_AP_RANGE && R.N == 0u,
        "one page past the aperture end: rejected with no entry written");
  Req.OffsetInPages = 0x10u;
  Req.NumberOfPages = 0u;
  Check(RkgVopMmuCalcApWrite(&P, 1u, &Req, &Pa, &Sink) == RKG_VOPMMU_AP_RANGE && R.N == 0u,
        "zero pages: rejected (VIDMM_APERTURE_SEGMENT with an empty range writes nothing)");
  Req.OffsetInPages = 0x40000u;
  Req.NumberOfPages = 1u;
  Req.MdlPages = 1u;
  Check(RkgVopMmuCalcApWrite(&P, 1u, &Req, &Pa, &Sink) == RKG_VOPMMU_AP_RANGE && R.N == 0u,
        "offset at the aperture page count: rejected");
  Req.OffsetInPages = 0xFFFFFFFFFFFFFFFFull;
  Req.NumberOfPages = 2u;
  Req.MdlPages = 2u;
  Check(RkgVopMmuCalcApWrite(&P, 1u, &Req, &Pa, &Sink) == RKG_VOPMMU_AP_RANGE && R.N == 0u,
        "offset 0xffffffffffffffff with 2 pages: rejected, the sum does not wrap around into a small value");

  // 4. MDL：没有 MDL、MdlOffset + 页数越过 MDL 页数、MdlOffset 加页数越过 32 位都拒绝
  memset(&Req, 0, sizeof(Req));
  Req.Map = 1u;
  Req.SegmentId = 1u;
  Req.OffsetInPages = 0x10u;
  Req.NumberOfPages = 3u;
  Req.MdlPages = 4u;
  memset(&R, 0, sizeof(R));
  Src.Calls = 0u;
  Check(RkgVopMmuCalcApWrite(&P, 1u, &Req, &Pa, &Sink) == RKG_VOPMMU_AP_MDL && R.N == 0u && Src.Calls == 0u,
        "no MDL (HaveMdl 0): rejected, no entry written");
  Req.HaveMdl = 1u;
  Req.MdlOffset = 2u;
  Check(RkgVopMmuCalcApWrite(&P, 1u, &Req, &Pa, &Sink) == RKG_VOPMMU_AP_MDL && R.N == 0u && Src.Calls == 0u,
        "MdlOffset 2 with 3 pages in a 4-page MDL: rejected before reading the PFN array");
  Req.MdlOffset = 0xFFFFFFFFu;
  Req.MdlPages = 0x100000000ull;
  Check(RkgVopMmuCalcApWrite(&P, 1u, &Req, &Pa, &Sink) == RKG_VOPMMU_AP_MDL && R.N == 0u && Src.Calls == 0u,
        "MdlOffset 0xffffffff with 3 pages does not fit the 32-bit index: rejected");

  // 5. UNMAP 的哑页：0 与非页对齐都拒绝（写进去是无效表项，VOP2 读到会报页错误）
  memset(&Req, 0, sizeof(Req));
  Req.Map = 0u;
  Req.SegmentId = 1u;
  Req.OffsetInPages = 0x10u;
  Req.NumberOfPages = 3u;
  memset(&R, 0, sizeof(R));
  Check(RkgVopMmuCalcApWrite(&P, 1u, &Req, NULL, &Sink) == RKG_VOPMMU_AP_DUMMY && R.N == 0u,
        "unmap with a zero dummy page: rejected, no invalid entry is written");
  Req.DummyPa = 0xE0000001ull;
  Check(RkgVopMmuCalcApWrite(&P, 1u, &Req, NULL, &Sink) == RKG_VOPMMU_AP_DUMMY && R.N == 0u,
        "unmap with a dummy page that is not 4 KiB aligned: rejected");

  // 6. 表：表没建只拒绝（调用者写 'E' 与计数、回 SUCCESS）；表在就写，不看就绪位（显示引擎复位期间就绪为 0 而表还在，
  //    这段时间的 MAP 与 UNMAP 都要进表，复位之后按同一张表重新打开分页）
  memset(&Req, 0, sizeof(Req));
  Req.Map = 1u;
  Req.SegmentId = 1u;
  Req.OffsetInPages = 0x10u;
  Req.NumberOfPages = 3u;
  Req.HaveMdl = 1u;
  Req.MdlOffset = 1u;
  Req.MdlPages = 4u;
  memset(&R, 0, sizeof(R));
  Src.Calls = 0u;
  Check(RkgVopMmuCalcApWrite(&P, 0u, &Req, &Pa, &Sink) == RKG_VOPMMU_AP_NOTREADY && R.N == 0u && Src.Calls == 0u,
        "table not built: rejected with no entry written and no PFN read");
  memset(&R, 0, sizeof(R));
  Check(RkgVopMmuCalcApWrite(&P, 1u, &Req, &Pa, &Sink) == RKG_VOPMMU_AP_OK && R.N == 3u &&
        R.Dir[0] == 0x100u && R.Pte[0] == 0x10u && R.Ent[0] == 0x23456107u &&
        R.Dir[2] == 0x100u && R.Pte[2] == 0x12u && R.Ent[2] == 0x34567217u,
        "table built (the ready bit is not an input): map writes the three entries with the expected values");
  memset(&Req, 0, sizeof(Req));
  Req.Map = 0u;
  Req.SegmentId = 1u;
  Req.OffsetInPages = 0x10u;
  Req.NumberOfPages = 3u;
  Req.DummyPa = 0xE0000000ull;
  memset(&R, 0, sizeof(R));
  Check(RkgVopMmuCalcApWrite(&P, 0u, &Req, NULL, &Sink) == RKG_VOPMMU_AP_NOTREADY && R.N == 0u,
        "unmap with the table not built: rejected with no entry written");
  Check(RkgVopMmuCalcApWrite(&P, 1u, &Req, NULL, &Sink) == RKG_VOPMMU_AP_OK && R.N == 3u &&
        R.Ent[0] == 0xE0000007u && R.Ent[2] == 0xE0000007u,
        "unmap with the table built (the ready bit is not an input): the three entries point to the dummy page");

  // 7. 空规划按表未建拒绝，不越界
  Check(RkgVopMmuCalcApWrite(NULL, 1u, &Req, &Pa, &Sink) == RKG_VOPMMU_AP_NOTREADY,
        "no plan: rejected");
}

// =====================================================================================================================
// vopmmu self：光标缓冲与两口 3D 表缓冲的自管区间（IOVA 划分）
// =====================================================================================================================
// 三段固定 IOVA 与 IOVA 划分表逐项相同：光标 0x00400000～0x0040FFFF（16 页），第一个口的 3D 表 0x00410000 起
// 13 页（0xD000 字节），第二个口 0x00420000 起 13 页、到 0x0042CFFF。槽 3 的 IOVA 0x0040C000 的期望值：
// 目录项 0x1、页表下标 0xC。三种"就绪为 0 时的旧行为"由显示一侧的单测核（D153）：未就绪时扫描分配仍按
// 物理地址走、3D 表仍写物理地址；本节核自管区间的识别与换算，映射与写表在驱动里、由开发板判据看。
void
TestVopMmuSelf (void)
{
  uint32_t Dir = 0u;
  uint32_t Pte = 0u;

  Section("KMD-MEM-SCAN.T8 vopmmu self");

  // 1. 常量：与 IOVA 划分逐项相同
  Check(RKG_VOPMMU_CURSOR_BASE == 0x00400000u && RKG_VOPMMU_CURSOR_SIZE == 0x00010000u &&
        RKG_VOPMMU_LUT0_IOVA == 0x00410000u && RKG_VOPMMU_LUT1_IOVA == 0x00420000u &&
        RKG_VOPMMU_LUT_SIZE == 0x0001D000u && RKG_VOPMMU_LUT_WIN == 0x0000D000u,
        "cursor 0x00400000 + 0x10000, port 0 lut 0x00410000, port 1 lut 0x00420000, 13 pages per port (0xd000), the "
        "joint lut range 0x1d000");

  // 2. 槽 3 的 IOVA：目录项 0x1、页表下标 0xC（0x0040C000 >> 22 = 1、(0x0040C000 >> 12) & 0x3FF = 0xC）
  RkgVopMmuCalcIdxOf(0x0040C000ull, &Dir, &Pte);
  Check(Dir == 0x1u && Pte == 0xCu,
        "cursor slot 3 at iova 0x0040c000: directory entry 0x1, page table index 0xc");
  RkgVopMmuCalcIdxOf(0x00400000ull, &Dir, &Pte);
  Check(Dir == 0x1u && Pte == 0x0u, "cursor slot 0: directory entry 0x1, page table index 0");
  RkgVopMmuCalcIdxOf(0x00410000ull, &Dir, &Pte);
  Check(Dir == 0x1u && Pte == 0x10u, "port 0 lut base 0x00410000: directory entry 0x1, page table index 0x10");
  RkgVopMmuCalcIdxOf(0x00420000ull, &Dir, &Pte);
  Check(Dir == 0x1u && Pte == 0x20u, "port 1 lut base 0x00420000: directory entry 0x1, page table index 0x20");
  RkgVopMmuCalcIdxOf(0x40000000ull, &Dir, &Pte);
  Check(Dir == 0x100u && Pte == 0x0u, "aperture base 0x40000000: directory entry 0x100 (the aperture starts there)");
  Dir = 0xEEu;
  RkgVopMmuCalcIdxOf(0x00420000ull, &Dir, NULL);
  Check(Dir == 0x1u, "a null page table output is accepted, the directory entry is still written");

  // 3. 区间识别：整段都要在那一段里，跨出段尾的不算
  Check(RkgVopMmuCalcSelfInterval(0x00400000ull, 0x00010000u) == RKG_VOPMMU_SELF_CURSOR &&
        RkgVopMmuCalcSelfInterval(0x0040C000ull, 0x00004000u) == RKG_VOPMMU_SELF_CURSOR &&
        RkgVopMmuCalcSelfInterval(0x0040C000ull, 0x00001000u) == RKG_VOPMMU_SELF_CURSOR,
        "the 64 KiB cursor buffer, its slot 3 and one page of slot 3: inside the cursor interval");
  Check(RkgVopMmuCalcSelfInterval(0x0040F000ull, 0x00002000u) == RKG_VOPMMU_SELF_NONE &&
        RkgVopMmuCalcSelfInterval(0x003FF000ull, 0x00002000u) == RKG_VOPMMU_SELF_NONE &&
        RkgVopMmuCalcSelfInterval(0x00400000ull, 0x00010001u) == RKG_VOPMMU_SELF_NONE,
        "one page over the cursor end, one page under the base, one byte over 64 KiB: not inside");
  Check(RkgVopMmuCalcSelfInterval(0x00410000ull, 0x0000A000u) == RKG_VOPMMU_SELF_LUT0 &&
        RkgVopMmuCalcSelfInterval(0x00410000ull, 0x0000D000u) == RKG_VOPMMU_SELF_LUT0,
        "[board size] port 0's 39,312-byte table padded to 0xA000 and its whole 13 pages (0xD000): inside port 0's lut "
        "range");
  Check(RkgVopMmuCalcSelfInterval(0x00420000ull, 0x00002000u) == RKG_VOPMMU_SELF_LUT1 &&
        RkgVopMmuCalcSelfInterval(0x0042C000ull, 0x00002000u) == RKG_VOPMMU_SELF_NONE,
        "[board size] port 1's 5,840-byte table padded to two pages: inside port 1's range; 0x42c000 + 2 pages crosses "
        "the joint lut end 0x42d000 and is rejected");
  Check(RkgVopMmuCalcSelfInterval(0x00411000ull, 0x00010000u) == RKG_VOPMMU_SELF_NONE &&
        RkgVopMmuCalcSelfInterval(0x00410000ull, 0x0ull) == RKG_VOPMMU_SELF_NONE &&
        RkgVopMmuCalcSelfInterval(0x0ull, 0x1000ull) == RKG_VOPMMU_SELF_NONE &&
        RkgVopMmuCalcSelfInterval(0x40000000ull, 0x1000ull) == RKG_VOPMMU_SELF_NONE &&
        RkgVopMmuCalcSelfInterval(0xFFFFFFFFFFFFF000ull, 0x2000ull) == RKG_VOPMMU_SELF_NONE,
        "port 0 lut base + 0x1000 for 64 KiB crosses out of port 0's 13 pages; zero length, below the driver range, "
        "the aperture and an address that wraps past 64 bits: not inside");

  // 4. 写回的取帧缓冲：[0x00800000, 0x01000000)，8 MiB（2,048 页，最大 1920×1080×4 = 2,025 页装得下）
  Check(RKG_VOPMMU_WB_BASE == 0x00800000u && RKG_VOPMMU_WB_SIZE == 0x00800000u &&
        RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_WB_BASE, RKG_VOPMMU_WB_SIZE) == RKG_VOPMMU_SELF_WB,
        "the writeback frame buffer is the whole 8 MiB at 0x00800000");
  Check(RkgVopMmuCalcSelfInterval(0x00FFF000ull, 0x1000u) == RKG_VOPMMU_SELF_WB,
        "the last page of the writeback buffer (0x00fff000) is inside");
  Check(RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_WB_BASE, RKG_VOPMMU_WB_SIZE + 0x1000u) ==
        RKG_VOPMMU_SELF_NONE &&
        RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_WB_BASE - 0x1000u, 0x2000u) == RKG_VOPMMU_SELF_NONE &&
        RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_WB_BASE, 8294400u) == RKG_VOPMMU_SELF_WB,
        "the writeback range plus one page, a range starting one page before it: not inside; a 1920x1080x4 frame "
        "(8,294,400 bytes) is inside");
}

// =====================================================================================================================
// vopmmu bs：蓝屏缓冲的自管区间（IOVA 划分与蓝屏缓冲）
// =====================================================================================================================
// 蓝屏缓冲固定在 0x01000000 起，最多 48 MiB（0x03000000），四个目录项到 12 个。最长的一块是 4096×2160×4 = 8,640 页；
// 开发板实测的第一个口 4K 开机模式 3840×2160 一帧是 8,100 页（开发板原文）。
void
TestVopMmuBs (void)
{
  uint32_t Dir = 0u;
  uint32_t Pte = 0u;

  Section("KMD-MEM-SCAN.T9 vopmmu bs");

  Check(RKG_VOPMMU_BS_BASE == 0x01000000u && RKG_VOPMMU_BS_MAX == 0x03000000u,
        "the blue screen buffer starts at 0x01000000 and may be 48 MiB (0x03000000) long");

  // 目录项：起点是 0x4（0x01000000 >> 22），48 MiB 的最后一项是 0xF；一块 8,100 页的 4K 缓冲跨 0x4～0xB。
  RkgVopMmuCalcIdxOf(RKG_VOPMMU_BS_BASE, &Dir, &Pte);
  Check(Dir == 0x4u && Pte == 0x0u, "blue screen base 0x01000000: directory entry 0x4, page table index 0");
  RkgVopMmuCalcIdxOf((uint64_t)RKG_VOPMMU_BS_BASE + RKG_VOPMMU_BS_MAX - RKG_VOPMMU_PAGE_SIZE, &Dir, &Pte);
  Check(Dir == 0xFu, "the last page of the 48 MiB range: directory entry 0xf");

  // 区间识别：整段都要在 [0x01000000, 0x04000000) 里
  Check(RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_BS_BASE, RKG_VOPMMU_BS_MAX) == RKG_VOPMMU_SELF_BS,
        "the whole 48 MiB blue screen range: inside");
  Check(RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_BS_BASE, 0x03000000u) == RKG_VOPMMU_SELF_BS &&
        RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_BS_BASE, 0x02000000u) == RKG_VOPMMU_SELF_BS,
        "the 48 MiB and 32 MiB sizes: inside");
  Check(RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_BS_BASE, 33177600u) == RKG_VOPMMU_SELF_BS &&
        RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_BS_BASE, 35389440u) == RKG_VOPMMU_SELF_BS,
        "[board] the 4K frame 33,177,600 bytes (8,100 pages) and 4096x2160's 35,389,440 bytes (8,640 pages): inside");
  Check(RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_BS_BASE + RKG_VOPMMU_BS_MAX - RKG_VOPMMU_PAGE_SIZE,
                                  RKG_VOPMMU_PAGE_SIZE) == RKG_VOPMMU_SELF_BS,
        "the last page of the range: inside");
  Check(RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_BS_BASE + RKG_VOPMMU_BS_MAX, RKG_VOPMMU_PAGE_SIZE) ==
        RKG_VOPMMU_SELF_NONE, "one page past the range: not inside");
  Check(RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_BS_BASE, RKG_VOPMMU_BS_MAX + RKG_VOPMMU_PAGE_SIZE) ==
        RKG_VOPMMU_SELF_NONE, "48 MiB + one page in one range: not inside");
  Check(RkgVopMmuCalcSelfInterval((uint64_t)RKG_VOPMMU_BS_BASE - RKG_VOPMMU_PAGE_SIZE, 2u * RKG_VOPMMU_PAGE_SIZE) ==
        RKG_VOPMMU_SELF_NONE, "a range starting one page before the base: not inside");
  Check(RkgVopMmuCalcSelfInterval(0x0042D000ull, RKG_VOPMMU_PAGE_SIZE) == RKG_VOPMMU_SELF_NONE &&
        RkgVopMmuCalcSelfInterval(0x00410000ull, RKG_VOPMMU_LUT_WIN) == RKG_VOPMMU_SELF_LUT0 &&
        RkgVopMmuCalcSelfInterval(0x00400000ull, 0x00010000u) == RKG_VOPMMU_SELF_CURSOR,
        "the page just past the 3D tables is not the blue screen range; cursor and port 0 lut keep their values");
}

// =====================================================================================================================
// std alloc：标准分配查询（DxgkDdiGetStandardAllocationDriverData）的受理与尺寸（stdalloc.h 的 RkgStdPlan，alloc.c 用同一份）
// =====================================================================================================================
// 开发板实测输入两条：
//   - D3D12 打开已有系统内存堆（OpenExistingHeapFromAddress）：
//     "GetStandardAllocationDriverData #1 type 4 65536x1 fmt 0 gdi type 7 -> 0xc000000d"（开发板实测）。
//   - dwm 的影子表面："type 2 1920x1080 fmt 21"，板上回 pitch 7680、建成的分配 size 7e9000（standard-allocations/testing.md）。
// 其余是按 WDK 枚举逐个输入的取值：类型 0～6（0 与 5、6 未实现）、GDI 子类型 0～8（0 是 INVALID）、格式 0（UNKNOWN）。
// 期望值按 WDK 的规则用脚本算：普通表面行距 = 宽 × 每像素字节向上对齐 256；跨适配器分配行距向上对齐 128、高向上对齐 4；
// 跨适配器堆行距 = 宽 = 大小。

static RKG_STD_PLAN
HtStdPlan (uint32_t Type, uint32_t W, uint32_t H, uint32_t Fmt, uint32_t Gdi, uint32_t Bpp)
{
  RKG_STD_IN   In;
  RKG_STD_PLAN P;

  memset(&In, 0, sizeof(In));
  memset(&P, 0xCC, sizeof(P));
  In.StdType = Type;
  In.Width = W;
  In.Height = H;
  In.Format = Fmt;
  In.GdiType = Gdi;
  In.Bpp = Bpp;
  if (RkgStdPlan(&In, &P) != 1) {
    P.Result = 0xFFFFFFFFu;
  }
  return P;
}

static int
HtStdRejected (const RKG_STD_PLAN *P, uint32_t Result, const char *Field)
{
  return P->Result == Result && P->Field != NULL && strcmp(P->Field, Field) == 0 && P->Why != NULL;
}

void
TestStdAlloc (void)
{
  RKG_STD_PLAN P;
  RKG_STD_PLAN Q;
  uint32_t     g;
  uint32_t     t;

  Section("std alloc");

  Check(RkgStdPlan(NULL, &P) == 0, "null input: returns 0");

  // 1. 开发板实测：跨适配器堆 65536 字节
  P = HtStdPlan(4u, 65536u, 1u, 0u, 7u, 0u);
  Check(P.Result == RKG_STD_OK && P.Kind == RKG_STD_KIND_XA_HEAP && P.Pitch == 65536u && P.Size == 65536ull &&
        P.PrivFlags == RKG_ALLOC_PRIV_F_UNCACHED,
        "[board] type 4 65536x1 fmt 0 gdi type 7: accepted as a cross-adapter heap, pitch 65536, size 65536, GPU uncached");
  Check(RkgStdIsCrossAdapter(4u, 7u) && RkgStdIsCrossAdapterHeap(4u, 7u, 0u),
        "[board] type 4 gdi type 7 fmt 0: cross-adapter and heap");
  // 第二趟写的私有数据（RkgStdFillPriv）与建分配时据它改报的两个标志（RkgStdCreateFlags），alloc.c 用同一份
  {
    RKG_STD_IN           In;
    RKG_STD_ALLOC_PRIV   S;
    RKG_STD_CREATE_FLAGS F;

    memset(&In, 0, sizeof(In));
    In.StdType = 4u;
    In.Width = 65536u;
    In.Height = 1u;
    In.GdiType = 7u;
    memset(&S, 0xCC, sizeof(S));
    RkgStdFillPriv(&In, &P, &S);
    Check(S.Priv2.Base.Magic == RKG_ALLOC_PRIV_MAGIC && S.Priv2.Base.Version == RKG_ALLOC_PRIV_VERSION_2 &&
          S.Priv2.Base.Flags == RKG_ALLOC_PRIV_F_UNCACHED && S.Priv2.Size == 65536ull && S.Priv2.Alignment == 0u &&
          S.StdMagic == RKG_STD_PRIV_MAGIC && S.StdType == 4u && S.Width == 65536u && S.Height == 1u && S.Format == 0u &&
          S.Pitch == 65536u && S.GdiType == 7u && S.RefreshNumerator == 0u && S.RefreshDenominator == 0u &&
          S.Reserved == 0u && RkgStdFromPriv(&S, (uint32_t)sizeof(S)) == &S,
          "[board] heap private data: 88 bytes, 'RKGS', priv2 size 65536 uncached alignment 0, pitch 65536, gdi type 7");
    F = RkgStdCreateFlags(RkgStdFromPriv(&S, (uint32_t)sizeof(S)), 1u);
    Check(F.CrossAdapter == 1u && F.Heap == 1u && F.PermanentSysMem == 0u && F.Cached == 1u,
          "[board] CreateAllocation of the heap: PermanentSysMem 1 from the segment plan reported as 0, Cached 1");
    Check(RkgStdFromPriv(&S, (uint32_t)sizeof(S) - 1u) == NULL && RkgStdFromPriv(NULL, 88u) == NULL,
          "private data shorter than 88 bytes or absent is not a standard allocation");
    // 建分配时的核对（RkgStdPrivCheck）：带 'RKGS' 的私有数据要与本驱动第二趟会写出的那一份相同
    Check(RkgStdPrivCheck(&S, 0u, &Q) == 1,
          "[board] heap private data as written by the driver (type 4 65536x1 fmt 0 gdi type 7): accepted at CreateAllocation");
    S.Priv2.Base.Flags = 0u;
    Check(RkgStdPrivCheck(&S, 0u, &Q) == 0 && HtStdRejected(&Q, RKG_STD_INVALID, "Priv2.Base.Flags"),
          "forged: a cross-adapter heap without F_UNCACHED (CPU cached and GPU cached together) is rejected");
    S.Priv2.Base.Flags = (uint16_t)(RKG_ALLOC_PRIV_F_UNCACHED | RKG_ALLOC_PRIV_F_SCANOUT);
    Check(RkgStdPrivCheck(&S, 0u, &Q) == 1, "other private flag bits do not take part in the check (only F_UNCACHED does)");
    S.Priv2.Base.Flags = RKG_ALLOC_PRIV_F_UNCACHED;
    S.Priv2.Size = 4096ull;
    Check(RkgStdPrivCheck(&S, 0u, &Q) == 0 && HtStdRejected(&Q, RKG_STD_INVALID, "Priv2.Size") && Q.Value == 4096ull,
          "forged: heap of 65536 bytes over a 4096-byte allocation is rejected");
    S.Priv2.Size = 65536ull;
    S.Pitch = 4096u;
    Check(RkgStdPrivCheck(&S, 0u, &Q) == 0 && HtStdRejected(&Q, RKG_STD_INVALID, "Pitch"),
          "forged: heap pitch that differs from the width is rejected");
    S.Pitch = 65536u;
    S.Height = 2u;
    Check(RkgStdPrivCheck(&S, 0u, &Q) == 0 && HtStdRejected(&Q, RKG_STD_INVALID, "pCreateGdiSurfaceData->Height"),
          "forged: fields the query itself would refuse are refused with the same reason");
    S.Height = 1u;
    Check(RkgStdPrivCheck(NULL, 0u, &Q) == 0 && RkgStdPrivCheck(&S, 0u, NULL) == 0, "null arguments: not accepted");
    {
      // 设想的伪造：4 KiB 的分配声明成 3840x2160 A8R8G8B8 的共享主表面，行距 15360
      RKG_STD_ALLOC_PRIV Forged;

      memset(&Forged, 0, sizeof(Forged));
      Forged.Priv2.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
      Forged.Priv2.Base.Version = RKG_ALLOC_PRIV_VERSION_2;
      Forged.Priv2.Size = 4096ull;
      Forged.StdMagic = RKG_STD_PRIV_MAGIC;
      Forged.StdType = 1u;
      Forged.Width = 3840u;
      Forged.Height = 2160u;
      Forged.Format = 21u;
      Forged.Pitch = 15360u;
      Check(RkgStdFromPriv(&Forged, (uint32_t)sizeof(Forged)) == &Forged && RkgStdPrivCheck(&Forged, 4u, &Q) == 0 &&
            HtStdRejected(&Q, RKG_STD_INVALID, "Priv2.Size") && Q.Value == 4096ull,
            "forged: a 4096-byte allocation described as a 3840x2160 shared primary passes the magic test but is rejected");
      Forged.Priv2.Size = 15360ull * 2160ull;
      Check(RkgStdPrivCheck(&Forged, 4u, &Q) == 1 && Q.Pitch == 15360u && Q.Size == 33177600ull,
            "the same description with the size the driver computes (33177600) is consistent and accepted");
      Forged.Pitch = 15361u;
      Check(RkgStdPrivCheck(&Forged, 4u, &Q) == 0 && HtStdRejected(&Q, RKG_STD_INVALID, "Pitch"),
            "forged: an odd pitch on a standard surface is rejected");
      Forged.Pitch = 15360u;
      Check(RkgStdPrivCheck(&Forged, 0u, &Q) == 0 && HtStdRejected(&Q, RKG_STD_INVALID, "Format"),
            "a format with no known bytes per pixel is rejected");
      // 开发板实测的 dwm 影子表面：type 2 1920x1080 fmt 21，行距 7680，建成的分配 size 7e9000
      Forged.StdType = 2u;
      Forged.Width = 1920u;
      Forged.Height = 1080u;
      Forged.Pitch = 7680u;
      Forged.Priv2.Size = 0x7e9000ull;
      Check(RkgStdPrivCheck(&Forged, 4u, &Q) == 1,
            "[board] shadow surface type 2 1920x1080 fmt 21 pitch 7680 size 7e9000: accepted at CreateAllocation");
    }
    S.StdMagic = 0u;
    Check(RkgStdFromPriv(&S, (uint32_t)sizeof(S)) == NULL, "private data without 'RKGS' is not a standard allocation");
    // 带格式的跨适配器表面：PermanentSysMem 0，Cached 0
    In.Width = 1366u;
    In.Height = 768u;
    In.Format = 21u;
    In.Bpp = 4u;
    Check(RkgStdPlan(&In, &Q) == 1 && Q.Result == RKG_STD_OK, "gdi type 7 1366x768 A8R8G8B8 accepted");
    RkgStdFillPriv(&In, &Q, &S);
    F = RkgStdCreateFlags(RkgStdFromPriv(&S, (uint32_t)sizeof(S)), 1u);
    Check(S.Pitch == 5504u && S.Priv2.Size == 4227072ull && S.Priv2.Base.Flags == 0u && F.CrossAdapter == 1u &&
          F.Heap == 0u && F.PermanentSysMem == 0u && F.Cached == 0u,
          "cross-adapter surface with a format: pitch 5504, size 4227072, PermanentSysMem 0, Cached 0");
    // 共享主表面：刷新率抄进私有数据；不是跨适配器，两个标志照上报表
    memset(&In, 0, sizeof(In));
    In.StdType = 1u;
    In.Width = 1920u;
    In.Height = 1080u;
    In.Format = 21u;
    In.Bpp = 4u;
    In.RefreshNumerator = 60000u;
    In.RefreshDenominator = 1001u;
    Check(RkgStdPlan(&In, &Q) == 1 && Q.Result == RKG_STD_OK, "type 1 1920x1080 accepted");
    RkgStdFillPriv(&In, &Q, &S);
    F = RkgStdCreateFlags(RkgStdFromPriv(&S, (uint32_t)sizeof(S)), 1u);
    Check(S.RefreshNumerator == 60000u && S.RefreshDenominator == 1001u && S.GdiType == 0u && S.Pitch == 7680u &&
          F.CrossAdapter == 0u && F.Heap == 0u && F.PermanentSysMem == 1u && F.Cached == 0u &&
          RkgStdCreateFlags(RkgStdFromPriv(&S, (uint32_t)sizeof(S)), 0u).PermanentSysMem == 0u &&
          RkgStdCreateFlags(NULL, 1u).PermanentSysMem == 1u && RkgStdCreateFlags(NULL, 1u).Cached == 0u,
          "shared primary: refresh 60000/1001 copied, not cross-adapter, PermanentSysMem kept, Cached 0; no standard "
          "private data keeps both");
  }
  // 系统保留的子类型 8 与 7 同族
  P = HtStdPlan(4u, 65536u, 1u, 0u, 8u, 0u);
  Check(P.Result == RKG_STD_OK && P.Kind == RKG_STD_KIND_XA_HEAP && P.Pitch == 65536u && P.Size == 65536ull,
        "type 4 65536x1 fmt 0 gdi type 8: same as gdi type 7");
  // 堆的大小上限不受 16384 约束：64 MiB
  P = HtStdPlan(4u, 64u << 20, 1u, 0u, 7u, 0u);
  Check(P.Result == RKG_STD_OK && P.Pitch == (64u << 20) && P.Size == (64ull << 20), "gdi type 7 fmt 0, 64 MiB: accepted");

  // 2. 跨适配器堆的拒绝：高不是 1、宽不是页的整数倍、宽 0
  P = HtStdPlan(4u, 65536u, 2u, 0u, 7u, 0u);
  Check(HtStdRejected(&P, RKG_STD_INVALID, "pCreateGdiSurfaceData->Height") && P.Value == 2u,
        "gdi type 7 fmt 0 height 2: INVALID, field Height, value 2");
  P = HtStdPlan(4u, 65536u, 0u, 0u, 7u, 0u);
  Check(HtStdRejected(&P, RKG_STD_INVALID, "pCreateGdiSurfaceData->Height") && P.Value == 0u,
        "gdi type 7 fmt 0 height 0: INVALID, field Height, value 0");
  P = HtStdPlan(4u, 65537u, 1u, 0u, 7u, 0u);
  Check(HtStdRejected(&P, RKG_STD_INVALID, "pCreateGdiSurfaceData->Width") && P.Value == 65537u,
        "gdi type 7 fmt 0 width 65537: INVALID, field Width, value 65537 (not a page multiple)");
  P = HtStdPlan(4u, 0u, 1u, 0u, 7u, 0u);
  Check(HtStdRejected(&P, RKG_STD_INVALID, "pCreateGdiSurfaceData->Width") && P.Value == 0u,
        "gdi type 7 fmt 0 width 0: INVALID, field Width");
  Q = HtStdPlan(4u, 65536u, 3u, 0u, 7u, 0u);
  Check(Q.Why == HtStdPlan(4u, 65536u, 2u, 0u, 7u, 0u).Why, "the same reason gives the same string pointer (log de-dup key)");

  // 3. 带格式的跨适配器分配：行距 128 对齐、高 4 行对齐
  P = HtStdPlan(4u, 1366u, 768u, 21u, 7u, 4u);
  Check(P.Result == RKG_STD_OK && P.Kind == RKG_STD_KIND_XA_SURFACE && P.Pitch == 5504u && P.Size == 4227072ull &&
        P.PrivFlags == 0u, "gdi type 7 1366x768 A8R8G8B8: pitch 5504, size 4227072");
  P = HtStdPlan(4u, 1366u, 766u, 21u, 7u, 4u);
  Check(P.Result == RKG_STD_OK && P.Pitch == 5504u && P.Size == 4227072ull, "gdi type 7 1366x766: height rounded up to 768");
  P = HtStdPlan(4u, 100u, 3u, 23u, 7u, 2u);
  Check(P.Result == RKG_STD_OK && P.Pitch == 256u && P.Size == 1024ull, "gdi type 7 100x3 R5G6B5: pitch 256, size 1024");
  Check(RkgStdIsCrossAdapter(4u, 7u) && !RkgStdIsCrossAdapterHeap(4u, 7u, 21u),
        "gdi type 7 with a format: cross-adapter, not a heap");
  P = HtStdPlan(4u, 1366u, 768u, 0x3231564Eu, 7u, 0u);
  Check(HtStdRejected(&P, RKG_STD_INVALID, "Format") && P.Value == 0x3231564Eull,
        "gdi type 7 with a format of unknown bytes per pixel (NV12): INVALID, field Format");
  P = HtStdPlan(4u, 16385u, 768u, 21u, 7u, 4u);
  Check(HtStdRejected(&P, RKG_STD_INVALID, "Width"), "gdi type 7 width 16385 with a format: INVALID, field Width");

  // 4. 不变的部分：开发板实测的影子表面、普通 GDI 表面、GDI 子类型 5
  P = HtStdPlan(2u, 1920u, 1080u, 21u, 0u, 4u);
  Check(P.Result == RKG_STD_OK && P.Kind == RKG_STD_KIND_SURFACE && P.Pitch == 7680u && P.Size == 8294400ull &&
        ((P.Size + 0xFFFull) & ~0xFFFull) == 0x7E9000ull && P.PrivFlags == 0u,
        "[board] type 2 1920x1080 fmt 21: pitch 7680, size 8294400 (0x7e9000 after the 4 KiB round)");
  P = HtStdPlan(4u, 1920u, 1080u, 21u, 1u, 4u);
  Check(P.Result == RKG_STD_OK && P.Kind == RKG_STD_KIND_SURFACE && P.Pitch == 7680u && P.Size == 8294400ull,
        "type 4 gdi type 1 1920x1080 B8G8R8A8 (A8R8G8B8): unchanged, pitch 7680");
  P = HtStdPlan(4u, 1366u, 768u, 21u, 1u, 4u);
  Check(P.Result == RKG_STD_OK && P.Pitch == 5632u && P.Size == 5632ull * 768u, "type 4 gdi type 1 1366x768: pitch 5632 (256 aligned)");
  Check(!RkgStdIsCrossAdapter(4u, 1u) && !RkgStdIsCrossAdapter(2u, 7u) && !RkgStdIsCrossAdapterHeap(1u, 7u, 0u),
        "gdi type 1 and non-GDI types are not cross-adapter");
  P = HtStdPlan(4u, 65536u, 1u, 0u, 5u, 0u);
  Check(HtStdRejected(&P, RKG_STD_NOT_SUPPORTED, "pCreateGdiSurfaceData->Type") && P.Value == 5u,
        "gdi type 5 (EXISTINGSYSMEM): NOT_SUPPORTED");
  P = HtStdPlan(4u, 1920u, 1080u, 21u, 5u, 4u);
  Check(HtStdRejected(&P, RKG_STD_NOT_SUPPORTED, "pCreateGdiSurfaceData->Type"), "gdi type 5 with a normal surface: NOT_SUPPORTED");

  // 5. 每个 GDI 子类型（0～8）各输入一遍开发板的堆描述：只有 7、8 受理，5 不支持，其余按普通表面拒（宽 65536 超上限）
  for (g = 0u; g <= 8u; g++) {
    P = HtStdPlan(4u, 65536u, 1u, 0u, g, 0u);
    if (g == 7u || g == 8u) {
      Check(P.Result == RKG_STD_OK && P.Kind == RKG_STD_KIND_XA_HEAP, "gdi type %u, 65536x1 fmt 0: cross-adapter heap", g);
    } else if (g == 5u) {
      Check(P.Result == RKG_STD_NOT_SUPPORTED, "gdi type %u, 65536x1 fmt 0: NOT_SUPPORTED", g);
    } else {
      Check(HtStdRejected(&P, RKG_STD_INVALID, "Width") && P.Value == 65536u,
            "gdi type %u, 65536x1 fmt 0: INVALID, field Width (ordinary surface limit 16384)", g);
    }
  }
  // 格式 UNKNOWN 的普通表面（未定值）：每像素字节 0 → 拒
  P = HtStdPlan(4u, 1920u, 1080u, 0u, 0u, 0u);
  Check(HtStdRejected(&P, RKG_STD_INVALID, "Format") && P.Value == 0u, "gdi type 0 (INVALID) 1920x1080 fmt 0: INVALID, field Format");

  // 6. 类型 0～6：1～4 受理普通表面，0、5、6 不支持
  for (t = 0u; t <= 6u; t++) {
    P = HtStdPlan(t, 1920u, 1080u, 21u, 0u, 4u);
    if (t >= 1u && t <= 4u) {
      Check(P.Result == RKG_STD_OK && P.Pitch == 7680u, "type %u 1920x1080 fmt 21: accepted, pitch 7680", t);
    } else {
      Check(HtStdRejected(&P, RKG_STD_NOT_SUPPORTED, "StandardAllocationType") && P.Value == t,
            "type %u: NOT_SUPPORTED, field StandardAllocationType", t);
    }
  }
  P = HtStdPlan(1u, 16384u, 16384u, 113u, 0u, 8u);
  Check(P.Result == RKG_STD_OK && P.Pitch == 131072u && P.Size == 131072ull * 16384u,
        "type 1 16384x16384 A16B16G16R16F: pitch 131072, size 2 GiB (64-bit)");
  P = HtStdPlan(1u, 16384u, 16385u, 21u, 0u, 4u);
  Check(HtStdRejected(&P, RKG_STD_INVALID, "Height") && P.Value == 16385u, "type 1 height 16385: INVALID, field Height");
}

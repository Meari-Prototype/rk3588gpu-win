// mcupt.h：GPU MMU 页表格式的纯逻辑——MCU 地址空间（AS0）四级 4 KiB 页表的生成、查表与核对（McuPtVerify），以及全部
// 地址空间共用的页描述符属性模板（McuPtAttr）、AS_LOCKADDR 区域计算（McuPtLockRegion）与故障位判读（McuPtFaultDecode）。
// 驱动与主机自测共用。
// 用户地址空间（AS1～7）的页表归 VidMm 所有，驱动只按 McuPtAttr 写页描述符，不在驱动里另建页表树。
// 文档：KMD-FW-AS
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 描述符按 ARM VMSAv8-64 stage 1、4 KiB 粒度、48 位 VA 的格式自己写，
// 没有参考也没有复制 Linux io-pgtable-arm.c（GPL-2.0-only）。
// 内存由调用者通过回调提供（驱动：连续非缓存池；主机自测：模拟物理地址分配器），这里只做计算和填表；
// 表项一律用 8 字节对齐的 64 位 volatile 读写。
// MEMATTR/TRANSCFG 的换算照 panthor_mmu.c mair_to_memattr() / panthor_vm_active()
// （GPL-2.0 or MIT，按 MIT 使用；Copyright 2019 Linaro, Ltd, Rob Herring；Copyright 2023 Collabora ltd.；
//   Copyright 2025 ARM Limited）。
#pragma once

#include "csffw.h"

#define MCUPT_LEVELS          4u
#define MCUPT_ENTRIES         512u                       // 每级 9 位索引，一页 512 项
#define MCUPT_PAGE_SIZE       0x1000ull
#define MCUPT_PA_MASK         0x0000FFFFFFFFF000ull      // 描述符里的输出地址位 [47:12]
#define MCUPT_IA_LIMIT        (1ull << 48)               // ias = VA_BITS = 48（GPU_MMU_FEATURES 0x2830 的 [7:0]）
#define MCUPT_OA_LIMIT        (1ull << 40)               // oas = PA_BITS = 40（GPU_MMU_FEATURES 的 [15:8]）

// 描述符位
#define MCUPT_DESC_TYPE_MASK  0x3ull
#define MCUPT_DESC_TABLE      0x3ull                     // L0–L2：下一级表；L3：页
#define MCUPT_PTE_ATTRIDX(n)  ((CSF_U64)(n) << 2)        // [4:2] AttrIndx
#define MCUPT_PTE_ATTRIDX_MASK 0x1Cull
#define MCUPT_PTE_NS          (1ull << 5)                // 不设
#define MCUPT_PTE_AP_UNPRIV   (1ull << 6)                // AP[1]：总是置 1（没有 IOMMU_PRIV）
#define MCUPT_PTE_AP_RDONLY   (1ull << 7)                // AP[2]：只读映射置 1
#define MCUPT_PTE_SH_MASK     (3ull << 8)
#define MCUPT_PTE_SH_NS       (0ull << 8)                // 不共享：只用于 heap context（McuPtAttrNonShareable）
#define MCUPT_PTE_SH_OS       (2ull << 8)                // 不带 IOMMU_CACHE
#define MCUPT_PTE_SH_IS       (3ull << 8)                // 带 IOMMU_CACHE
#define MCUPT_PTE_AF          (1ull << 10)               // 总是置 1（TRANSCFG 没开 DISABLE_AF_FAULT）
#define MCUPT_PTE_NG          (1ull << 11)               // 总是置 1
#define MCUPT_PTE_XN          (3ull << 53)               // UXN|PXN：不可执行
#define MCUPT_ATTRIDX_NC      0u                         // MAIR idx0 = 0x44 → MEMATTR 0x4C（非缓存）
#define MCUPT_ATTRIDX_WB      1u                         // MAIR idx1 = 0xFF → MEMATTR 0x8F（WB，Mali 内部共享）

// 四个属性模板（PTE = 模板 | (PA & MCUPT_PA_MASK)）
#define MCUPT_ATTR_BASE       (MCUPT_PTE_NG | MCUPT_PTE_AF | MCUPT_PTE_AP_UNPRIV | MCUPT_DESC_TABLE)
#define MCUPT_ATTR_RO_NX_WB   0x0060000000000FC7ull      // VA 0、0x400000、0x410000、0x01000000
#define MCUPT_ATTR_RO_X_WB    0x0000000000000FC7ull      // 代码段 0x00800000
#define MCUPT_ATTR_RW_NX_WB   0x0060000000000F47ull      // 数据段 0x02000000
#define MCUPT_ATTR_RW_NX_NC   0x0060000000000E43ull      // shared 段 0x04000000
CSF_C_ASSERT(MCUPT_ATTR_RO_NX_WB == (MCUPT_ATTR_BASE | MCUPT_PTE_SH_IS | MCUPT_PTE_ATTRIDX(MCUPT_ATTRIDX_WB) |
                                     MCUPT_PTE_AP_RDONLY | MCUPT_PTE_XN));
CSF_C_ASSERT(MCUPT_ATTR_RO_X_WB  == (MCUPT_ATTR_BASE | MCUPT_PTE_SH_IS | MCUPT_PTE_ATTRIDX(MCUPT_ATTRIDX_WB) |
                                     MCUPT_PTE_AP_RDONLY));
CSF_C_ASSERT(MCUPT_ATTR_RW_NX_WB == (MCUPT_ATTR_BASE | MCUPT_PTE_SH_IS | MCUPT_PTE_ATTRIDX(MCUPT_ATTRIDX_WB) |
                                     MCUPT_PTE_XN));
CSF_C_ASSERT(MCUPT_ATTR_RW_NX_NC == (MCUPT_ATTR_BASE | MCUPT_PTE_SH_OS | MCUPT_PTE_ATTRIDX(MCUPT_ATTRIDX_NC) |
                                     MCUPT_PTE_XN));

// AS 寄存器值（01 第 4.5、4.6 节）
#define MCUPT_MAIR            0x00000000F404FF44ull      // idx0 0x44、idx1 0xFF、idx2 0x04、idx3 0xF4、idx4–7 0
#define MCUPT_MEMATTR         0x4C4C4C4C8C4C8F4Cull      // AS_MEMATTR（非 coherent）
#define MCUPT_TRANSCFG        0x00000000420001C6ull      // AS_TRANSCFG：PTW_MEMATTR_WB | PTW_RA | AARCH64_4K | INA_BITS(7)
#define MCUPT_TRANSCFG_UNMAPPED 0x1ull                   // AS_TRANSCFG_ADRMODE_UNMAPPED

// 错误码（0 = 成功）
#define MCUPT_OK              0
#define MCUPT_E_ALIGN         1                          // VA/PA/长度不是 4 KiB 对齐
#define MCUPT_E_RANGE         2                          // VA ≥ 2^48 或 PA ≥ 2^40
#define MCUPT_E_NOMEM         3                          // 回调分配表页失败
#define MCUPT_E_BUSY          4                          // 页已经映射过（段重叠）
#define MCUPT_E_BADTABLE      5                          // 路径上遇到非表描述符，或表 PA 换不返回 CPU 指针

typedef struct _MCUPT_OPS {
  void *Ctx;
  // 分配一页（4 KiB 对齐、已清零）的表，返回 0 = 成功，*Pa = 物理地址，*Cpu = CPU 指针
  int (*AllocTable)(void *Ctx, CSF_U64 *Pa, volatile CSF_U64 **Cpu);
  // 把 AllocTable 给过的表 PA 换回 CPU 指针（换不回返返回 CSF_NULL）
  volatile CSF_U64 *(*TableCpu)(void *Ctx, CSF_U64 Pa);
} MCUPT_OPS;

typedef struct _MCUPT {
  MCUPT_OPS          Ops;
  CSF_U64            RootPa;        // L0 表 = AS_TRANSTAB
  volatile CSF_U64  *Root;
  CSF_U32            TablePages;    // 含根表
  CSF_U32            PagesMapped;   // L3 页描述符个数
} MCUPT;

// 分配根表（L0）
int McuPtInit(MCUPT *Pt, const MCUPT_OPS *Ops);
// 把 [Va, Va+Size) 映射到 [Pa, Pa+Size)，逐 4 KiB 页写 L3 描述符 = Attr | (PA & MCUPT_PA_MASK)；中间级按需建表。
// 只用 4 KiB 页（不做 2 MiB 块：本固件不需要）。页已映射返返回 MCUPT_E_BUSY。
int McuPtMap(MCUPT *Pt, CSF_U64 Va, CSF_U64 Pa, CSF_U64 Size, CSF_U64 Attr);
// 页描述符属性模板（不含 PA），全部地址空间共用：AS0 的固件段与内核窗口、用户地址空间里驱动写的页描述符。
// 取舍照 panthor_mmu.c flags_to_prot()：Cached → SH=IS、AttrIndx 1（WB），否则 SH=OS、AttrIndx 0（NC）；
// ReadOnly → AP[2]；NoExec → UXN|PXN；nG、AF、AP[1] 总是置位。
CSF_U64 McuPtAttr(CSF_U32 ReadOnly, CSF_U32 NoExec, CSF_U32 Cached);
// 把属性模板的共享属性改为不共享（SH = 0），其余位不变。照 kbase 的 get_mmu_flags：区域不带 KBASE_REG_SHARE_IN /
// KBASE_REG_SHARE_BOTH 时不设 SH 位；kbase 分 tiler heap context 时就是这样
CSF_U64 McuPtAttrNonShareable(CSF_U64 Attr);
// AS_LOCKADDR 的最小锁定区域（panthor_mmu_regs.h AS_LOCK_REGION_MIN_SIZE）
#define MCUPT_LOCK_REGION_MIN_SIZE (1ull << 15)
// panthor_mmu.c pack_region_range()（按原样写）：把 [*Start, *Start+*Size) 扩成 2 的幂块（≥ 32 KiB），回写 *Start/*Size，
// 返返回 AS_LOCKADDR 值（= 起点 | (log2(块大小) − 1)）。*Size == 0 返回 0 且不改。全部地址空间共用。
// 注意（panthor 原样）：起点按 GENMASK(63, log2(块) − 1) 清低位，只在最小块（32 KiB）时可能留下 bit14——硬件按块大小
// 忽略低位，锁住的是自然对齐的那块；调用者若要记录锁定范围，用 *Start & ~(*Size − 1)。
CSF_U64 McuPtLockRegion(CSF_U64 *Start, CSF_U64 *Size);
// 查表：Desc[0..3] = 各级读到的描述符（停下后为 0），*Levels = 读了几级，*Pa = 结果（未映射为 0）。
// 映射了返返回 MCUPT_OK，否则 MCUPT_E_BADTABLE。
int McuPtWalk(const MCUPT *Pt, CSF_U64 Va, CSF_U64 Desc[MCUPT_LEVELS], CSF_U32 *Levels, CSF_U64 *Pa);

// 核对 Va 所在页的映射是否指向 ExpectPa 所在页（固件启动失败时从 CPU 一侧沿页表重走一遍，与建表时记下的段物理地址比对）。
// 与 McuPtWalk 的区别：分出"描述符无效"与"表描述符指向的地址不是本页表的表页"两种中途停止，并给出停在哪一级。
// 结果写进 *V：Desc[] 为各级读到的描述符（未读到的级为 0），Levels 为读了几级，Level 为不一致的一级（一致时为 3），
// GotPa 为停下那一级描述符给出的物理地址（一致或 L3 不符时是页地址）。返返回值同 V->Result。
#define MCUPT_VERIFY_OK        0                         // 四级都是表/页描述符，L3 指向 ExpectPa 所在页
#define MCUPT_VERIFY_NOTABLE   1                         // 没有根表，或 Va 不小于 2^48
#define MCUPT_VERIFY_INVALID   2                         // 第 Level 级描述符低两位不是 0b11（含整项为 0）
#define MCUPT_VERIFY_OUTSIDE   3                         // 第 Level 级（L0～L2）表描述符指向的地址换不回本页表的表页
#define MCUPT_VERIFY_MISMATCH  4                         // L3 页描述符的物理地址与 ExpectPa 所在页不同
typedef struct _MCUPT_VERIFY {
  CSF_U64 Desc[MCUPT_LEVELS];
  CSF_U32 Levels;
  CSF_U32 Level;
  CSF_U64 GotPa;
  int     Result;
} MCUPT_VERIFY;
int McuPtVerify(const MCUPT *Pt, CSF_U64 Va, CSF_U64 ExpectPa, MCUPT_VERIFY *V);

// CSF GPU 的故障位判读（全部地址空间共用）。
// - MMU_INT_RAWSTAT 的 bit0～15 是 AS n 的页错误；bit16～31 是 AS n 的命令完成，不是错误
//   [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:655-659 panthor_mmu_fault_mask()]。
//   kbase 的 MMU_BUS_ERROR(n) = 1 << (n + 16) 只在非 CSF 的 JM GPU 上使用
//   [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mmu/mali_kbase_mmu_hw_direct.c:632-635、664-667 的 #if !MALI_USE_CSF]。
// - CSF GPU 的总线错误由 GPU 中断的 GPU_FAULT 报告：GPU_FAULTSTATUS[7:0] = 0x80（GPU_BUS_FAULT），[11] JASID 有效，
//   [15:12] JASID；JASID 无效或为 0（MCU 的 AS0）时属于 MCU
//   [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/device/backend/mali_kbase_device_hw_csf.c:62-84；
//    hw_access/regmap/mali_kbase_regmap_csf_macros.h 的 GPU_FAULTSTATUS_* 定义]。
#define MCUPT_MMU_IRQ_FAULT_MASK     0x0000FFFFu         // 页错误位
#define MCUPT_MMU_IRQ_DONE_SHIFT     16u                 // 命令完成位的起点
#define MCUPT_GPU_FAULT_EXC_MASK     0x000000FFu
#define MCUPT_GPU_FAULT_EXC_BUS      0x00000080u         // GPU_FAULTSTATUS_EXCEPTION_TYPE_GPU_BUS_FAULT
#define MCUPT_GPU_FAULT_JASID_VALID  0x00000800u
#define MCUPT_GPU_FAULT_JASID_SHIFT  12u
#define MCUPT_GPU_FAULT_JASID_MASK   0x0000000Fu
typedef struct _MCUPT_FAULT {
  CSF_U32 PageFaultMask;    // MMU_INT_RAWSTAT[15:0]：bit n = AS n 页错误
  CSF_U32 CmdDoneMask;      // MMU_INT_RAWSTAT[31:16]：bit n = AS n 命令完成（不是错误）
  CSF_U32 GpuException;     // GPU_FAULTSTATUS[7:0]
  CSF_U32 GpuBusFault;      // GPU_FAULTSTATUS 是总线错误
  CSF_U32 GpuBusFaultAs;    // 总线错误的 AS；JASID 无效时为 0xFFFFFFFF
  CSF_U32 As0PageFault;     // AS0 页错误：RAWSTAT bit0，或 AS0 FAULTSTATUS 非 0（中断模式下 ISR 已清 RAWSTAT 时只剩它）
  CSF_U32 McuBusFault;      // 总线错误属于 MCU：JASID 无效或为 0
} MCUPT_FAULT;
void McuPtFaultDecode(CSF_U32 MmuRawStat, CSF_U32 GpuFaultStatus, CSF_U32 As0FaultStatus, MCUPT_FAULT *F);
// IRQ_TEST（hw.c GpuOpIrqTest）每一路写进 INT_RAWSTAT 或用来触发的那一位。Which 与 RKGPU_ESC_IRQ_* 相同（hw.c 核对），
// 越界返回 0。三路都不是故障位：
// - job：CSG 槽 0 的中断位 JOB_INT_CSG_IF(0)（写 INT_RAWSTAT 触发，同 kbase validate_interrupt()）；
// - mmu：AS0 的命令完成位 MMU_INT_CMD_DONE(0)，与 MMU_INT_FAULT_MASK 不相交，DPC（GpuLogAsFaults）与调度线程
//   （RkgEngineOnIrq）只取 MMU_INT_FAULT_MASK 的位，引擎运行与否都一样；
// - gpu：GPU_IRQ_CLEAN_CACHES_COMPLETED，由一次真实的清缓存产生（不写 RAWSTAT）。
#define MCUPT_IRQ_TEST_JOB    0u
#define MCUPT_IRQ_TEST_MMU    1u
#define MCUPT_IRQ_TEST_GPU    2u
CSF_U32 GpuIrqTestTriggerBit(CSF_U32 Which);
// IRQ_TEST 改屏蔽的两步取值，三路共用。两步各是持锁时的一次先读后写，Cur 是持锁时读到的屏蔽：
// - GpuIrqTestMaskAdd：加位，返回 Cur | Bit。
// - GpuIrqTestMaskDrop：去位。Seen 是加位那一步持锁时读到的屏蔽。Seen 里本来就有 Bit 时这一位不归 IRQ_TEST 管，
//   返回 0（不写），*Next = Cur；否则返回 1，*Next = Cur & ~Bit。只去掉 Bit，不写回加位之前的整份屏蔽：等待期间别处改的
//   其它位得以保留；等待期间复位把屏蔽清零时 Cur 里没有 Bit，写回的仍是 0，不会把复位之前的屏蔽重新打开。
CSF_U32 GpuIrqTestMaskAdd(CSF_U32 Cur, CSF_U32 Bit);
CSF_U32 GpuIrqTestMaskDrop(CSF_U32 Seen, CSF_U32 Cur, CSF_U32 Bit, CSF_U32 *Next);
// MCU_READ（mmu.c GpuQueryMcuRead）的入参核对：McuVa 与 Length 都是 4 的倍数，Length 在 [4, MCUPT_READ_MAX] 之内，
// 整段在 MCU 的 32 位地址空间 [0, 4 GiB) 之内。McuVa 是调用者给的 64 位值：先核它在 4 GiB 之内，再与 Length 相加，
// 相加不会回绕。返回 1 = 合格。
#define MCUPT_READ_MAX        65536u
#define MCUPT_MCU_VA_LIMIT    0x100000000ull
int McuPtReadRangeOk(CSF_U64 McuVa, CSF_U32 Length);
// MCU 运行中往 AS0 的内核窗口 [0x04200000, 0x08000000) 映射/解除内核 BO。
// 逐页操作；调用者持 McuWinLock，并在前后做 LOCK / dsb / 清缓存 / UNLOCK。
// McuPtSetPte：把 Va 处的 L3 描述符写成 Pte（= 属性模板 | PA[47:12]，低两位 0b11）；中间级按需建表（表页仍经 Ops.AllocTable，
//   驱动里是连续池）；该页已映射 → MCUPT_E_BUSY，什么都不改。
// McuPtClearPte：清 Va 处的 L3 描述符，*Old = 原值（可为 CSF_NULL）；路径上缺表或该页本来就空 → MCUPT_E_BADTABLE、*Old = 0。
//   不回收表页。
int McuPtSetPte(MCUPT *Pt, CSF_U64 Va, CSF_U64 Pte);
int McuPtClearPte(MCUPT *Pt, CSF_U64 Va, CSF_U64 *Old);
// 深度优先访问每个非零描述符（主机自测打印用）
typedef void MCUPT_VISIT_FN(void *Ctx, CSF_U32 Level, CSF_U64 TablePa, CSF_U32 Index, CSF_U64 Desc, CSF_U64 VaBase);
void McuPtVisit(const MCUPT *Pt, MCUPT_VISIT_FN *Fn, void *Ctx);

// panthor_mmu.c mair_to_memattr()：MAIR → AS_MEMATTR
CSF_U64 McuPtMemattrFromMair(CSF_U64 Mair, CSF_U32 Coherent);
// panthor_mmu.c panthor_vm_active()：transcfg = PTW_MEMATTR_WB | PTW_RA | ADRMODE_AARCH64_4K | INA_BITS(55 - va_bits)
CSF_U64 McuPtTranscfg(CSF_U32 VaBits, CSF_U32 Coherent);

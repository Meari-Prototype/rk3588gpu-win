// fw.c：固件装载（解析在 csffw.c，页表在 mcupt.c）、MCU 启停、第 0 段的 RESET 操作（GpuOpReset），以及设备启停层的
//   固件一段（复位前停 MCU、复位后重载）。
// 文档：KMD-FW-LOAD、KMD-FW-BOOT、KMD-FW-RELD、KMD-HW-RST
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据：panthor_fw.c panthor_fw_load() / panthor_fw_start() / panthor_fw_stop() / panthor_fw_halt_mcu() /
// panthor_reload_fw_sections() / panthor_fw_pre_reset() / panthor_fw_post_reset() / panthor_fw_unplug()
// （GPL-2.0 or MIT，按 MIT 按原样写；Copyright 2023 Collabora ltd.）。
//
// 设备启停按 panthor 的子模块组合（复位、挂起见 [参考: ref/linux/panthor/panthor_device.c:139-145、:598-602]）：
//   固件 GpuFwPreReset（本文件）→ MMU GpuMmuSuspend（mmu.c）→ GPU GpuGpuSuspend（hw.c），调用者只决定失败后进 BROKEN
//   还是返回、是否释放内存。拆除（device.c GpuQuiesce）、D3 温断电（device.c GpuPowerSuspendLocked）与整卡复位
//   （GpuFwResetHalt）都由这三个函数组合。
//
// 固件镜像副本 Fw.Image 的寿命同 panthor 的段数据（panthor_fw_init 建立、panthor_fw_unplug 才释放，[参考: ref/linux/panthor/panthor_fw.c:1305-1330]）：
// StartDevice 读文件时取得，只有 GpuFwFreeImage（StopDevice、RemoveDevice 最后处理与 StartDevice 失败的 GpuReleaseHwLocked）
// 释放。GpuFwRelease 只收回 GPU 侧的段、页表与池；装载（GpuOpFwLoad）借用副本，失败时也不释放，所以 D0 的装载失败一次
// 之后，下一次 D0 仍从同一份副本重装。
//
// 固件文件随驱动包装进驱动库（DIRID 13），与 rk3588gpu.sys 同目录。FirmwarePath 没有覆盖（没有这个值，或还是旧缺省路径）时，
// GpuFwLoadFromFile 先按服务键 ImagePath 所在目录找固件（GpuRegQueryServiceString + fwpath.h 的 RkgFwPathSibling），读不出
// 再退回旧路径并写 W 行；Path 是别的值时当覆盖用。
#include "rk3588gpu.h"
#include "reset.h"
#include "fwpath.h"                                  // RkgFwPathSame / RkgFwPathSibling（与主机自测 INS-PKG-FW 组同一份）
#include "etw.h"                                     // 固件停、重载启动事件
#include "wddmif.h"                                  // GpuFwLoadFromImageCopy 的原型
#include "vopmmu.h"                                  // RKG_VOPMMU_HANDBACK 与纯函数 RkgVopMmuCalcHandbackPick；四个读数经 RKG_CORE_HOOKS
#include "core_hooks.h"                              // RKG_CORE_HOOKS：启动失败关联行的 vop_mmu 读数（VopHandbackGet 等四项）

static const char *GpuMcuStatusName (ULONG S)
{
  static const char *Names[4] = { "disabled", "enabled", "halt", "fatal" };   // panthor_fw_start() 的 status_str
  return (S < 4) ? Names[S] : "unknown";
}

// csffw.c 每解析完一个 entry 回调一次：记日志
static void
GpuFwLogEntry (void *Ctx, const CSF_FW_ENTRY *E)
{
  UNREFERENCED_PARAMETER(Ctx);

  if (E->Section != CSF_NULL) {
    const CSF_FW_SECTION *S = E->Section;
    GpuLog('D', "fw: entry @%05x IFACE flags %08x va %08x-%08x data %x+%x %s%s%s", E->Offset, S->Flags, S->VaStart,
           S->VaEnd, S->DataStart, S->DataEnd - S->DataStart, S->Load ? "load" : "skip",
           (S->SkipReason == CSF_SKIP_PROT) ? " (PROT)" : "", (S->SkipReason == CSF_SKIP_EMPTY) ? " (empty)" : "");
  } else {
    GpuLog('D', "fw: entry @%05x type %u size %u%s", E->Offset, E->Type, E->Size,
           (E->Ehdr & CSF_ENTRY_OPTIONAL) ? " optional" : "");
  }
}

// 收回 GPU 侧的固件状态：段、AS0 页表与池（池本身留到 GpuPoolFree）。主机侧镜像副本 Image/ImageSize 保留，
// 只由 GpuFwFreeImage 释放。调用者保证 GPU 不再访问这些内存（MCU 已停、AS0 已关，或软复位已完成）。
_Use_decl_annotations_
VOID
GpuFwRelease (PGPU_DEVICE Dev)
{
  PUCHAR Image = Dev->Fw.Image;
  ULONG  ImageSize = Dev->Fw.ImageSize;

  GpuIfaceStop(Dev);
  RtlZeroMemory(&Dev->Fw, sizeof(Dev->Fw));
  Dev->Fw.Image = Image;
  Dev->Fw.ImageSize = ImageSize;
  RtlZeroMemory(&Dev->Mmu, sizeof(Dev->Mmu));
  Dev->GlbVersion = 0;
  GpuPoolReset(Dev);
}

// 释放主机侧镜像副本（GPU 从不访问它，普通非分页池）。只在设备释放时调：GpuReleaseHwLocked（StopDevice、RemoveDevice
// 最后处理、StartDevice 失败）。BROKEN 时池与页表照旧不释放（GPU 可能还在访问），副本照样释放。
_Use_decl_annotations_
VOID
GpuFwFreeImage (PGPU_DEVICE Dev)
{
  if (Dev->Fw.Image != NULL) {
    ExFreePoolWithTag(Dev->Fw.Image, GPU_POOL_TAG);
    Dev->Fw.Image = NULL;
    Dev->Fw.Loaded = FALSE;
    if (Dev->HwState == RK3588GPU_HW_BROKEN) {
      GpuLog('W', "fw: BROKEN: host-side firmware image copy (%u bytes) freed; pool and page tables still kept",
             Dev->Fw.ImageSize);
    } else {
      GpuLog('I', "fw: host-side firmware image copy (%u bytes) freed (device released)", Dev->Fw.ImageSize);
    }
  }
}

// 慢复位：所有段（含只读段）重新清零并拷初始数据（panthor_reload_fw_sections(full_reload = true)）
static VOID
GpuFwReloadSections (PGPU_DEVICE Dev)
{
  ULONG i;

  for (i = 0; i < Dev->Fw.Info.SectionCount; i++) {
    const CSF_FW_SECTION *S = &Dev->Fw.Info.Section[i];
    if (!S->Load || Dev->Fw.SecCpu[i] == NULL) {
      continue;
    }
    CsfNcZero((volatile CSF_U32 *)Dev->Fw.SecCpu[i], S->VaEnd - S->VaStart);
    CsfNcCopy((volatile CSF_U32 *)Dev->Fw.SecCpu[i], Dev->Fw.Image + S->DataStart, S->DataEnd - S->DataStart);
  }
  GpuLog('I', "fw: all sections reloaded from the image copy");
}

// 固件出参的段表与驱动的段表同长：循环按 Out->SectionCount 写出参，两个上限由这条断言保持一致。
C_ASSERT(CSF_FW_MAX_SECTIONS == RK3588GPU_FW_MAX_SECTIONS);

// 从主机侧镜像副本 Dev->Fw.Image 装载固件（panthor_fw_load）：解析 → 池 → AS0 页表 → 逐段分页、拷数据、映射 → 启用 AS0。
// 副本只是借用：任何失败都只经 GpuFwRelease 收回 GPU 侧，副本留给下一次装载。前提：HwState ON、调用者持 CtlLock。
_Use_decl_annotations_
VOID
GpuOpFwLoad (PGPU_DEVICE Dev, RK3588GPU_FW_LOAD_OUT *Out)
{
  CSF_FW_INFO *Info = &Dev->Fw.Info;
  PUCHAR       Image = Dev->Fw.Image;
  ULONG        ImageSize = Dev->Fw.ImageSize;
  NTSTATUS     St;
  int          Rc;
  ULONG        i;
  BOOLEAN      Unmapped = FALSE;                     // AS0 启用失败后的停用里 UPDATE(UNMAPPED) 是否已成功

  if (Dev->HwState != RK3588GPU_HW_ON || Image == NULL) {
    GpuLog('E', "fw: load refused: HwState %s, image %p (%u bytes)", GpuStateName(Dev->HwState), Image, ImageSize);
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  GpuFwRelease(Dev);                                 // ON 态没有装着的段；清一遍 GPU 侧状态，副本保留

  // 解析（驱动只接受魔数与主版本，PROT 段跳过）
  Rc = CsfFwParse(Image, ImageSize, Info, GpuFwLogEntry, Dev);
  Out->VersionMajor = Info->Major;
  Out->VersionMinor = Info->Minor;
  Out->VersionHash  = Info->VersionHash;
  Out->SectionCount = min(Info->SectionCount, (ULONG)RK3588GPU_FW_MAX_SECTIONS);   // CsfFwParse 已限定不超过 CSF_FW_MAX_SECTIONS
  if (Info->BuildInfoLen != 0) {
    ULONG n = min(Info->BuildInfoLen, (ULONG)sizeof(Out->BuildInfo) - 1);
    RtlCopyMemory(Out->BuildInfo, Image + Info->BuildInfoOffset, n);
    Out->BuildInfo[n] = 0;
  }
  for (i = 0; i < Out->SectionCount; i++) {
    Out->Section[i].Flags      = Info->Section[i].Flags;
    Out->Section[i].McuVaStart = Info->Section[i].VaStart;
    Out->Section[i].McuVaEnd   = Info->Section[i].VaEnd;
    Out->Section[i].DataSize   = Info->Section[i].DataEnd - Info->Section[i].DataStart;
  }
  GpuLog(Rc == CSF_OK ? 'I' : 'E', "fw: image %u bytes, header %u.%u version_hash %08x, %u entries, %u sections, load 0x%x bytes, "
         "git_sha '%s': %s (offset 0x%x)", ImageSize, Info->Major, Info->Minor, Info->VersionHash, Info->EntryCount,
         Info->SectionCount, Info->LoadBytes, Out->BuildInfo, Info->Error, Info->ErrorOffset);
  if (Rc != CSF_OK) {
    GpuFwRelease(Dev);
    Out->Result.Status = STATUS_INVALID_IMAGE_FORMAT;
    Out->Result.Step = RK3588GPU_STEP_FW_PARSE;
    return;
  }

  // 池（PrepareHardware 里分配失败时这里再试一次）
  St = GpuPoolAlloc(Dev);
  if (!NT_SUCCESS(St)) {
    GpuFwRelease(Dev);
    Out->Result.Status = STATUS_INSUFFICIENT_RESOURCES;
    Out->Result.Step = RK3588GPU_STEP_FW_ALLOC;
    return;
  }
  GpuPoolReset(Dev);                                 // ON 态池里没有在用的页
  St = GpuMmuInit(Dev);
  if (!NT_SUCCESS(St)) {
    GpuFwRelease(Dev);
    Out->Result.Status = St;
    Out->Result.Step = (St == STATUS_INSUFFICIENT_RESOURCES) ? RK3588GPU_STEP_FW_ALLOC : RK3588GPU_STEP_FW_MAP;
    return;
  }

  // 逐段：分页（已清零）→ 拷初始数据 → 映射（"先清零再拷数据"；每个 entry 各一份内存）
  for (i = 0; i < Out->SectionCount; i++) {
    const CSF_FW_SECTION *S = &Info->Section[i];
    ULONG   Size = S->VaEnd - S->VaStart;
    ULONG64 Attr;
    PUCHAR  Va;
    ULONG64 Pa;
    CHAR    Name[12];

    if (!S->Load) {
      continue;
    }
    (VOID)RtlStringCbPrintfA(Name, sizeof(Name), "fw-sec%u", i);
    St = GpuPoolAllocPages(Dev, Size / PAGE_SIZE, Name, S->VaStart, &Va, &Pa);
    if (!NT_SUCCESS(St)) {
      GpuFwRelease(Dev);
      Out->Result.Status = STATUS_INSUFFICIENT_RESOURCES;
      Out->Result.Step = RK3588GPU_STEP_FW_ALLOC;
      return;
    }
    CsfNcCopy((volatile CSF_U32 *)Va, Image + S->DataStart, S->DataEnd - S->DataStart);
    Attr = McuPtAttr(S->ReadOnly, S->NoExec, S->Cached);
    St = GpuMmuMap(Dev, S->VaStart, Pa, Size, Attr);
    if (!NT_SUCCESS(St)) {
      GpuFwRelease(Dev);
      Out->Result.Status = St;
      Out->Result.Step = (St == STATUS_INSUFFICIENT_RESOURCES) ? RK3588GPU_STEP_FW_ALLOC : RK3588GPU_STEP_FW_MAP;
      return;
    }
    GpuLog('I', "fw: sec%u gva=%08x size=%08x flags=%08x attr=%016llx data=%x+%x pa=%016llx", i, S->VaStart, Size,
           S->Flags, Attr, S->DataStart, S->DataEnd - S->DataStart, Pa);
    Dev->Fw.SecCpu[i] = Va;
    Dev->Fw.SecPa[i] = Pa;
    Out->Section[i].Phys = Pa;
    Out->Section[i].Loaded = 1;
    if (i == Info->SharedIndex) {
      Dev->Fw.Shared = (volatile ULONG *)Va;
      Dev->Fw.SharedSize = Size;
      Dev->Fw.SharedPa = Pa;
    }
  }
  if (Dev->HwCounters == 1u) {
    (VOID)GpuHwcMapRing(Dev);                        // Mali 硬件性能计数器的环形缓冲：失败只写日志，计数器保持关闭，装载仍然
  }
  GpuLog('I', "fw: %u L3 pages mapped, %u table pages, pool used 0x%x of 0x%x (%s)", Dev->Mmu.Pt.PagesMapped,
         Dev->Mmu.Pt.TablePages, Dev->Pool.Used, Dev->Pool.Size, Dev->Pool.WriteCombine ? "WC" : "NOCACHE");

  // 屏障后启用 AS0
  St = GpuAs0Enable(Dev);
  if (!NT_SUCCESS(St)) {
    Out->Result.Status = STATUS_IO_TIMEOUT;
    Out->Result.Step = RK3588GPU_STEP_AS_ENABLE;
    GpuDumpState(Dev, "AS0 enable");
    // GpuAs0Disable 失败有两种：UPDATE(UNMAPPED) 失败，AS0 状态未知，MMU 可能还在遍历内存池；UPDATE 成功、随后的
    // 清缓存失败，AS0 已停用但 L2 的脏行没有确认写回。两种都不能释放内存池，进 BROKEN，原因串按 Unmapped 分写。
    // 不能按 As0Enabled 区分：这里是启用失败，As0Enabled 本来就是 FALSE。
    if (NT_SUCCESS(GpuAs0Disable(Dev, &Unmapped))) {
      GpuFwRelease(Dev);                             // AS0 已返回 UNMAPPED、缓存已写回，内存可以收回
    } else {
      GpuEnterBroken(Dev, Unmapped ? "AS0 disable not completed (AS0 is UNMAPPED, the cache flush after it failed): L2 may "
                                     "still write dirty lines back to the pool"
                                   : "AS0 not confirmed off (UPDATE to UNMAPPED failed, AS0 state unknown): the MMU may "
                                     "still walk the pool");
    }
    return;
  }

  Dev->Fw.Loaded = TRUE;
  Dev->Fw.Ran = FALSE;
  Dev->HwState = RK3588GPU_HW_FW_LOADED;
  Out->PtRootPhys = Dev->Mmu.Pt.RootPa;
  Out->PoolUsed = Dev->Pool.Used;
}

// GLB_HALT → MCU_STATUS == HALT（1 s）→ JOB 屏蔽 0 → MCU_CONTROL = DISABLE → MCU_STATUS == DISABLED。
// 接口没就绪（启动失败时）就跳过 HALT 直接 DISABLE。返回第一个失败。
_Use_decl_annotations_
NTSTATUS
GpuMcuHaltAndDisable (PGPU_DEVICE Dev, ULONG DisableTimeoutMs, PULONG McuStatus)
{
  NTSTATUS Halt = STATUS_SUCCESS;
  NTSTATUS Dis;
  ULONG    Last = 0;
  ULONG64  T0 = GpuNowUs();                          // FirmwareHalt 事件的耗时

  if (Dev->Fw.IfaceReady) {
    GpuIfaceRequestHalt(Dev);
    GpuLogPersistIfOpen();
    Halt = GpuPoll32(Dev, MCU_STATUS, 0xFFFFFFFF, MCU_STATUS_HALT, GPU_TIMEOUT_MCU_HALT_US, &Last);
    KeMemoryBarrier();
    GpuLog(NT_SUCCESS(Halt) ? 'I' : 'E', "mcu: halt %s, MCU_STATUS %u (%s), halt_status %#x",
           NT_SUCCESS(Halt) ? "done" : "TIMEOUT (1 s)", Last, GpuMcuStatusName(Last), Dev->Fw.GlbOut->HaltStatus);
  } else {
    GpuLog('W', "mcu: global interface not ready: no GLB_HALT, disabling directly");
  }
  GpuIfaceStop(Dev);
  GpuSetMask(Dev, RK3588GPU_IRQ_JOB, 0);            // panthor_job_irq_suspend
  GpuWr(Dev, MCU_CONTROL, MCU_CONTROL_DISABLE);      // panthor_fw_stop
  Dis = GpuPoll32(Dev, MCU_STATUS, 0xFFFFFFFF, MCU_STATUS_DISABLED, DisableTimeoutMs * 1000, &Last);
  GpuLog(NT_SUCCESS(Dis) ? 'I' : 'E', "mcu: MCU_CONTROL = DISABLE %s, MCU_STATUS %u (%s)", NT_SUCCESS(Dis) ? "done" : "TIMEOUT",
         Last, GpuMcuStatusName(Last));
  *McuStatus = Last;
  Dev->McuStatus = Last;
  if (!NT_SUCCESS(Halt) || !NT_SUCCESS(Dis)) {
    // 超时现场在这里统一导出：FW_START 失败回退与 GpuFwPreReset（拆除、温断电、整卡复位）都经过这里
    GpuDumpState(Dev, "mcu halt/disable");
  }
  // 事件在 GpuDumpState 之后打：耗时包含现场导出，与同一条日志行的先后一致
  RkgEtwFirmwareHalt(NT_SUCCESS(Halt) ? Dis : Halt, Last, GpuNowUs() - T0);
  return NT_SUCCESS(Halt) ? Dis : Halt;
}

// 启动失败现场的页表核对：从 CPU 一侧沿 AS0 页表重走 Va 所在页，与建表时记下的段物理地址 ExpectPa 比对，结论写进 Buf。
// 只核对内存中的页表内容：AS0 按 MCUPT_TRANSCFG 的写回属性（PTW_MEMATTR_WB | PTW_RA）经 GPU L2 走表，
// GPU L2 与 TLB 中的内容不在核对范围内。
static VOID
GpuFwPtCheckText (PGPU_DEVICE Dev, PCSTR What, ULONG Va, ULONG64 ExpectPa, PCHAR Buf, size_t BufSize)
{
  MCUPT_VERIFY V;

  (VOID)McuPtVerify(&Dev->Mmu.Pt, Va, ExpectPa, &V);
  switch (V.Result) {
  case MCUPT_VERIFY_OK:
    (VOID)RtlStringCbPrintfA(Buf, BufSize, "%s va %08x match pa %016llx (L0-L3 %016llx %016llx %016llx %016llx)", What, Va,
                             V.GotPa, V.Desc[0], V.Desc[1], V.Desc[2], V.Desc[3]);
    break;
  case MCUPT_VERIFY_INVALID:
    (VOID)RtlStringCbPrintfA(Buf, BufSize, "%s va %08x MISMATCH: L%u descriptor %016llx is not a table/page descriptor "
                             "(expected pa %016llx)", What, Va, V.Level, V.Desc[V.Level], ExpectPa);
    break;
  case MCUPT_VERIFY_OUTSIDE:
    (VOID)RtlStringCbPrintfA(Buf, BufSize, "%s va %08x MISMATCH: L%u descriptor %016llx points to %016llx, not a page table "
                             "page of the pool", What, Va, V.Level, V.Desc[V.Level], V.GotPa);
    break;
  case MCUPT_VERIFY_MISMATCH:
    (VOID)RtlStringCbPrintfA(Buf, BufSize, "%s va %08x MISMATCH: L3 descriptor %016llx maps pa %016llx, section loaded at "
                             "pa %016llx", What, Va, V.Desc[3], V.GotPa, ExpectPa);
    break;
  default:
    (VOID)RtlStringCbPrintfA(Buf, BufSize, "%s va %08x not checked: no root table", What, Va);
    break;
  }
}

// FW_START 失败后、停 MCU 之前的现场判读，每次失败的 FW_START 写一次：
//  1. 故障位按 CSF GPU 的定义分开写（McuPtFaultDecode）：MMU RAWSTAT 低 16 位是页错误、高 16 位是 AS 命令完成；
//     总线错误看 GPU_FAULTSTATUS。AS0 的 FAULTEXTRA 一并读出（kbase 对 v10.8 起的 GPU 读这个寄存器，
//     ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/hw_access/regmap/mali_kbase_regmap_csf.c:206）。
//  2. AS0 页表核对：固件入口所在段（MCU VA 0，Cortex-M 的向量表）与共享段（全局接口）各核一页，结论合成一行。
//  3. 显示 IOMMU 的关联行：上一次停机交回的强制复位掩码、两组 STATUS 与出错 IOVA，连同此刻两组 vop_mmu 的 STATUS 与
//     PMU 0x118（总线空闲应答）、0x120（总线空闲状态）的读数写进同一行。
//     固件起不来的那几次现场都有"上一个上下文里组 0 带着页错误被强制复位"这一端，两端的读数分开写就对不上。
// 结果交回调用者，决定停 MCU 之前要不要先关 AS0。
static VOID
GpuFwStartFailReport (PGPU_DEVICE Dev, MCUPT_FAULT *F)
{
  const CSF_FW_INFO *Info = &Dev->Fw.Info;
  RKG_VOPMMU_HANDBACK Hb;
  RKG_VOPMMU_HANDBACK ThisImage;
  RKG_VOPMMU_HANDBACK Stored;
  uint32_t VSt0 = 0;
  uint32_t VSt1 = 0;
  ULONG    Have;
  ULONG    StoredOk;
  ULONG    Live;
  ULONG    PmuAck;
  ULONG    PmuIdle;
  ULONG    MmuRaw = GpuRd(Dev, MMU_INT_BASE + INT_RAWSTAT);
  ULONG    GpuFault = GpuRd(Dev, GPU_FAULT_STATUS);
  ULONG    As0Fault = GpuRd(Dev, AS_FAULTSTATUS(0));
  PCSTR    Verdict;
  CHAR     Entry[192];
  CHAR     Shared[192];
  ULONG    i;
  ULONG    EntryIdx = MAXULONG;

  McuPtFaultDecode(MmuRaw, GpuFault, As0Fault, F);
  if (F->As0PageFault != 0u) {
    Verdict = "AS0 page fault";
  } else if (F->McuBusFault != 0u) {
    Verdict = "GPU bus fault on the MCU address space";
  } else if (F->GpuBusFault != 0u) {
    Verdict = "GPU bus fault on a user address space";
  } else if (F->PageFaultMask != 0u) {
    Verdict = "page fault on a user address space only";
  } else {
    Verdict = "no page fault and no bus fault";
  }
  GpuLog('W', "fw: fault state after a failed FW_START: %s; MMU RAWSTAT %08x (page fault mask %04x, AS command done mask %04x, "
         "not a fault); GPU_FAULTSTATUS %08x (exception %02x) addr %016llx; AS0 FAULTSTATUS %08x addr %016llx extra %016llx",
         Verdict, MmuRaw, F->PageFaultMask, F->CmdDoneMask, GpuFault, F->GpuException, GpuRd64(Dev, GPU_FAULT_ADDR), As0Fault,
         GpuRd64(Dev, AS_FAULTADDRESS(0)), GpuRd64(Dev, AS_FAULTEXTRA(0)));

  // 显示 IOMMU 的关联行（一行写全）：上一次停机交回的强制复位掩码、两组 STATUS 与出错 IOVA；此刻两组 vop_mmu 的
  //   STATUS；PMU 0x118（总线空闲应答，bit0 是 GPU）与 0x120（总线空闲状态，bit0 是 GPU）的原值，另解出两位读法：
  //   每一位是一路总线主，GPU 在 bit0，VOP 在 bit 13、14。
  //   交回记录优先用设备硬件键下那份：PnP 重启 GPU 设备会重载驱动映像、清掉文件级静态，只读这份映像里的记录时，注入
  //   复现成功的那次重启之后写不出任何读数。两份都没有时才写"没有交回记录"。
  Dev->CoreHooks->VopHandbackGet(&ThisImage);
  StoredOk = Dev->CoreHooks->VopHandbackLoad(Dev->Pdo, &Stored);
  Have = RkgVopMmuCalcHandbackPick(&ThisImage, (StoredOk != 0u) ? &Stored : NULL, &Hb);
  Live = Dev->CoreHooks->VopStatusNow(&VSt0, &VSt1);
  PmuAck = GpuPmuRd(Dev, PMU_BUS_IDLE_ACK0);
  PmuIdle = GpuPmuRd(Dev, PMU_BUS_IDLE_ST0);
  if (Have != 0u) {
    GpuLog('W', "fw: vop_mmu link: last handback force reset mask 0x%lx, grp0 status 0x%08lx, grp1 status 0x%08lx, fault "
           "iova 0x%08llx in grp%lu (%s); now grp0 status 0x%08lx, grp1 status 0x%08lx (%s); PMU 0x118 %08x (GPU ack bit0 "
           "%lu, VOP bits 13:14 %lu), PMU 0x120 %08x (GPU idle bit0 %lu, VOP bits 13:14 %lu)",
           (ULONG)Hb.ResetMask, (ULONG)Hb.Status[0], (ULONG)Hb.Status[1], (ULONGLONG)Hb.FaultIova, (ULONG)Hb.FaultGroup,
           (StoredOk != 0u) ? "read back from the device key, the image may have been reloaded since that handback"
                            : "recorded in this adapter image",
           (ULONG)VSt0, (ULONG)VSt1, (Live != 0) ? "registers mapped" : "no vop_mmu window mapped", PmuAck,
           (PmuAck & PMU_GPU_BIT), (PmuAck >> 13) & 0x3u, PmuIdle, (PmuIdle & PMU_GPU_BIT), (PmuIdle >> 13) & 0x3u);
  } else {
    GpuLog('W', "fw: vop_mmu link: no handback recorded in the device key nor in this adapter image; now grp0 status "
           "0x%08lx, grp1 status 0x%08lx (%s); PMU 0x118 %08x (GPU ack bit0 %lu, VOP bits 13:14 %lu), PMU 0x120 %08x (GPU "
           "idle bit0 %lu, VOP bits 13:14 %lu)",
           (ULONG)VSt0, (ULONG)VSt1, (Live != 0) ? "registers mapped" : "no vop_mmu window mapped", PmuAck,
           (PmuAck & PMU_GPU_BIT), (PmuAck >> 13) & 0x3u, PmuIdle, (PmuIdle & PMU_GPU_BIT), (PmuIdle >> 13) & 0x3u);
  }
  // 上一行的十六进制读法与先后：交回那一刻两组的位（"fault iova 0" 是 IOVA 0 的页错误还是没有
  //   页错误，看这里）、交回之前 GPU 电源域断没断电与断电那一刻两组的位、此刻与这份映像里最近一次 GPU 断电的位。
  Dev->CoreHooks->VopLogPowerOrder((Have != 0u) ? &Hb : NULL,
                                   (StoredOk != 0u) ? "read back from the device key" : "recorded in this adapter image");

  for (i = 0; i < Info->SectionCount && i < CSF_FW_MAX_SECTIONS; i++) {
    if (Info->Section[i].Load && Dev->Fw.SecCpu[i] != NULL && Info->Section[i].VaStart == 0) {
      EntryIdx = i;
      break;
    }
  }
  if (EntryIdx != MAXULONG) {
    GpuFwPtCheckText(Dev, "entry", 0, Dev->Fw.SecPa[EntryIdx], Entry, sizeof(Entry));
  } else {
    (VOID)RtlStringCbCopyA(Entry, sizeof(Entry), "entry va 00000000 not checked: no loaded section starts there");
  }
  if (Dev->Fw.Shared != NULL && Info->SharedIndex < CSF_FW_MAX_SECTIONS) {
    GpuFwPtCheckText(Dev, "shared", Info->Section[Info->SharedIndex].VaStart, Dev->Fw.SharedPa, Shared, sizeof(Shared));
  } else {
    (VOID)RtlStringCbCopyA(Shared, sizeof(Shared), "shared section not checked: not loaded");
  }
  GpuLog('W', "fw: AS0 page table check (CPU side): %s; %s", Entry, Shared);
}

_Use_decl_annotations_
VOID
GpuOpFwStart (PGPU_DEVICE Dev, const RK3588GPU_FW_START_IN *In, RK3588GPU_FW_START_OUT *Out)
{
  ULONG    Timeout = In->TimeoutMs ? In->TimeoutMs : GPU_TIMEOUT_MCU_BOOT_MS;
  BOOLEAN  Poll = (In->Flags & RK3588GPU_F_POLL) ? TRUE : FALSE;
  ULONG    ByIrq = 0;
  ULONG    Mcu;
  ULONG64  Start;
  NTSTATUS St;
  MCUPT_FAULT Fault;                                 // 启动失败时的故障位判读
  NTSTATUS As0St = STATUS_SUCCESS;                   // 故障分支里 AS0 停用（置 UNMAPPED、再清缓存）的结果
  BOOLEAN  Unmapped = FALSE;                         // 同上，其中 UPDATE(UNMAPPED) 是否已成功
  BOOLEAN  Cycled;                                   // 这次启动之前做过硬复位的电源域一段（hw.c GpuHardResetPowerCycle）

  if (Dev->HwState != RK3588GPU_HW_FW_LOADED || !Dev->Fw.Loaded) {
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  if ((In->Flags & ~RK3588GPU_F_POLL) != 0 || Timeout > 60000) {
    Out->Result.Status = STATUS_INVALID_PARAMETER;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  // 上一次 FW_START 因 AS0 页错误或 MCU 的总线错误把 AS0 置成了 UNMAPPED（见下面 StopMcu），MCU 再启动只会在取向量表时
  // 出错。panthor 是在下一次 panthor_vm_active() 里清错误、重新 panthor_mmu_as_enable()；本驱动不在这里重建，要求先
  // 拆除收回固件之后重新装载。正常的 FW_LOADED 里 As0Enabled 恒为 TRUE，这条不触发。
  if (!Dev->Mmu.As0Enabled) {
    GpuLog('E', "fw: AS0 is UNMAPPED (disabled after an AS0 page fault or an MCU bus fault in a failed FW_START): tear the firmware down and load it again first");
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }

  // MCU 跑过：GPU L2 里可能还有上次的脏行，先清缓存再重拷各段（慢复位，panthor_reload_fw_sections(full_reload = true)）
  if (Dev->Fw.Ran) {
    St = GpuFlushCaches(Dev);
    if (!NT_SUCCESS(St)) {
      Out->Result.Status = St;
      Out->Result.Step = RK3588GPU_STEP_MCU_BOOT;
      return;
    }
    GpuFwReloadSections(Dev);
    GpuBarrier();
  }

  // L2 没开就先开（MCU 取指要经过 L2）
  if ((GpuRd(Dev, GPU_L2_READY) & 1) == 0) {
    GpuLog('I', "fw: L2 not powered, powering it on first");
    St = GpuL2Power(Dev, TRUE, GPU_TIMEOUT_L2_US);
    if (!NT_SUCCESS(St)) {
      Out->Result.Status = STATUS_IO_TIMEOUT;
      Out->Result.Step = RK3588GPU_STEP_L2;
      return;
    }
  }

  // F_POLL：三组 INT_MASK 保持 0、只看 RAWSTAT；否则 GPU 0x20103 / MMU 0xFFFF / JOB ~0。
  // 先 JOB INT_CLEAR = ~0 再开屏蔽（panthor_fw.c panthor_fw_start() → panthor_device.h panthor_job_irq_resume()：
  // INT_CLEAR 在 INT_MASK 之前）。反过来的话，上一轮留在 RAWSTAT 的 bit31（FW_STOP 后 JOB 屏蔽为 0，GLB 事件照样置位）
  // 会在开屏蔽瞬间进 ISR，DPC 若晚于 GpuArmWait 把它并进 Seen，GpuWaitIrq 就把旧事件当成"MCU 已启动"。
  GpuWr(Dev, JOB_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  if (Poll) {
    GpuSetMasks(Dev, 0, 0, 0);
  } else {
    GpuSetMasks(Dev, GPU_INTERRUPTS_MASK, MMU_INT_FAULT_MASK, JOB_INT_ALL);
  }
  GpuArmWait(Dev, RK3588GPU_IRQ_JOB, JOB_INT_GLOBAL_IF);

  // MCU_CONTROL = AUTO，等 JOB_INT_GLOBAL_IF（panthor_fw_start()，1 s）
  Cycled = Dev->HardCycled;                          // 只对紧接着的这一次启动有效
  Dev->HardCycled = FALSE;
  GpuLog('I', "fw: MCU_CONTROL = AUTO (timeout %u ms, %s)", Timeout, Poll ? "polling JOB_INT_RAWSTAT" : "interrupts on");
  GpuLogPersist();                                   // 风险点
  Dev->Fw.Ran = TRUE;
  Start = GpuNowUs();
  GpuWr(Dev, MCU_CONTROL, MCU_CONTROL_AUTO);
  St = GpuWaitIrq(Dev, RK3588GPU_IRQ_JOB, JOB_INT_GLOBAL_IF, Timeout, &ByIrq);
  Out->McuStatus = GpuRd(Dev, MCU_STATUS);
  Dev->McuStatus = Out->McuStatus;
  Out->ByIrq = ByIrq;
  Out->JobRawStat = GpuRd(Dev, JOB_INT_BASE + INT_RAWSTAT);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "fw: Failed to boot MCU (status=%s) within %u ms", GpuMcuStatusName(Out->McuStatus), Timeout);
    GpuDumpState(Dev, "mcu boot");
    Out->Result.Status = STATUS_IO_TIMEOUT;
    Out->Result.Step = RK3588GPU_STEP_MCU_BOOT;
    goto StopMcu;
  }
  GpuLog('I', "fw: MCU booted after %llu us (by %s), MCU_STATUS %u (%s)", GpuNowUs() - Start, ByIrq ? "irq" : "poll",
         Out->McuStatus, GpuMcuStatusName(Out->McuStatus));

  // 控制区（version 必须 0x01050000）；全局初始化并等 CFG ack
  St = GpuIfaceInit(Dev, Out);
  if (NT_SUCCESS(St)) {
    St = GpuIfaceGlobalInit(Dev, Poll);
  }
  if (!NT_SUCCESS(St)) {
    Out->Result.Status = St;
    Out->Result.Step = RK3588GPU_STEP_GLB_IFACE;
    goto StopMcu;
  }
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  return;

StopMcu:
  // 有 AS0 页错误或 MCU 的总线错误时，按 panthor_mmu.c panthor_mmu_irq_handler() 对 fault 的处理——出错的 AS 立即
  // panthor_mmu_as_disable()（TRANSTAB/MEMATTR = 0、TRANSCFG = UNMAPPED → UPDATE → 清缓存 CLEAN|INV）——先把 AS0 关掉，
  // 让 MCU 卡住的那笔访问出错返回，再停 MCU；否则 DISABLE 可能 100 ms 内到不了 DISABLED → BROKEN。
  // 判据由 GpuFwStartFailReport 按 CSF 的位定义给出（见 mcupt.h McuPtFaultDecode）：MMU RAWSTAT bit0 或 AS0 FAULTSTATUS
  // 非 0（中断模式下 ISR 已把 RAWSTAT 清掉，只剩它）是页错误；GPU_FAULTSTATUS 的 GPU_BUS_FAULT 且属于 AS0 是总线错误。
  // MMU RAWSTAT 的 bit16 是 AS0 命令完成（装载时写 AS_COMMAND UPDATE 留下的），不作判据。
  // 与 panthor 的差别：不写 MMU INT_CLEAR（RAWSTAT 留给事后 gpudiag regs 当证据）；故障寄存器在动 AS0 之前先记一行。
  // AS0 停用失败有两种，处理都同 FW_LOAD 进 BROKEN（内存池不释放）：UPDATE(UNMAPPED) 失败，AS0 处于未知状态；UPDATE
  // 成功、随后的清缓存失败（同 panthor_mmu_as_disable() 返回清缓存的结果），AS0 已停用但 L2 的脏行没有确认写回。
  // 原因串按 GpuAs0Disable 的 Unmapped 出参分写。没有故障时不动 AS0，直接停 MCU。
  GpuFwStartFailReport(Dev, &Fault);
  // 硬复位已把电源域断过一次、总线空闲握手也通过了（断电前 GPU 的总线口没有未完成的事务），固件仍起不来且没有故障位：
  // GPU 寄存器与它的总线接口都已回到冷启动的形态，取指停住的地方在电源域之外（互连或别的总线主设备）[推断]。
  // 与"闸门不过"（hw.c 的 bus idle request not granted 行）一起，把两类候选分开：停在 GPU 电源域之内还是之外。
  if (Cycled && Out->Result.Step == RK3588GPU_STEP_MCU_BOOT && Fault.As0PageFault == 0u && Fault.McuBusFault == 0u) {
    GpuLog('W', "fw: this start followed a hard reset that cycled the GPU power domain (bus idle granted after %u polls: no GPU "
           "transaction outstanding before the power-off): {MCU boot, JOB_INT_RAWSTAT GLOBAL_IF within %u ms, expected 1 / "
           "actual 0}, MCU_STATUS %u: the stall is outside the GPU power domain (interconnect or another bus master), not GPU "
           "state left behind by the reset path", Dev->HardCycleAckPolls, Timeout, Out->McuStatus);
  }
  if (Fault.As0PageFault != 0u || Fault.McuBusFault != 0u) {
    GpuLog('W', "fw: %s after a failed FW_START: AS0 -> UNMAPPED, then flush caches, before stopping the MCU",
           (Fault.As0PageFault != 0u) ? "AS0 page fault" : "GPU bus fault on the MCU address space");
    GpuLogPersist();
    As0St = GpuAs0Disable(Dev, &Unmapped);           // 先置 UNMAPPED 再清缓存（panthor_mmu_as_disable）
  }
  // 启动失败：把 MCU 停下返回 FW_LOADED（段下次启动前会重拷）；停不下 → BROKEN
  if (!NT_SUCCESS(GpuMcuHaltAndDisable(Dev, GPU_TIMEOUT_MCU_DISABLE_MS, &Mcu))) {
    GpuEnterBroken(Dev, "MCU could not be stopped after a failed FW_START");
  } else if (!NT_SUCCESS(As0St)) {
    if (Unmapped) {
      GpuEnterBroken(Dev, (Fault.As0PageFault != 0u)
                              ? "AS0 disable not completed (AS0 is UNMAPPED, the cache flush after it failed) after an "
                                "AS0 page fault in a failed FW_START"
                              : "AS0 disable not completed (AS0 is UNMAPPED, the cache flush after it failed) after a GPU "
                                "bus fault on the MCU address space in a failed FW_START");
    } else {
      GpuEnterBroken(Dev, (Fault.As0PageFault != 0u)
                              ? "AS0 not confirmed off (UPDATE to UNMAPPED failed, AS0 state unknown) after an AS0 page "
                                "fault in a failed FW_START"
                              : "AS0 not confirmed off (UPDATE to UNMAPPED failed, AS0 state unknown) after a GPU bus "
                                "fault on the MCU address space in a failed FW_START");
    }
  }
  Out->McuStatus = Dev->McuStatus;
}

// ---- 第 0 段操作 RESET（device.c 的 GpuHwUpLocked 在上电 bringup 时调） ------------------------------------------------

// RESET：软复位或硬复位整颗 GPU。调用条件：HwState 为 ON 或 FW_LOADED，Type 为 SOFT/HARD，TimeoutMs ≤ 60000
//   （0 取 GPU_TIMEOUT_RESET_MS）。FW_LOADED 时先清缓存再复位，成功后释放固件内存返回 ON。结果与失败步骤写在
//   Out->Result（超时 STATUS_IO_TIMEOUT、STEP_RESET），复位后的读数也写回 Out。
_Use_decl_annotations_
VOID
GpuOpReset (PGPU_DEVICE Dev, const RK3588GPU_RESET_IN *In, RK3588GPU_RESET_OUT *Out)
{
  ULONG    Timeout = In->TimeoutMs ? In->TimeoutMs : GPU_TIMEOUT_RESET_MS;
  ULONG    ByIrq = 0;
  NTSTATUS St;

  if (Dev->HwState != RK3588GPU_HW_ON && Dev->HwState != RK3588GPU_HW_FW_LOADED) {
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  if ((In->Type != RK3588GPU_RESET_SOFT && In->Type != RK3588GPU_RESET_HARD) || Timeout > 60000) {
    Out->Result.Status = STATUS_INVALID_PARAMETER;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }

  if (Dev->HwState == RK3588GPU_HW_FW_LOADED) {
    // AS0 还指着我们的内存、GPU L2 里可能有 MCU 写过的脏行：先清缓存（复位后才释放内存）
    (VOID)GpuFlushCaches(Dev);
  }
  GpuLogPersist();
  St = GpuGpuReset(Dev, (In->Type == RK3588GPU_RESET_HARD) ? GPU_HARD_RESET : GPU_SOFT_RESET, Timeout,
                   (In->Flags & RK3588GPU_F_POLL) ? TRUE : FALSE, &ByIrq);
  Out->ByIrq      = ByIrq;
  Out->GpuRawStat = GpuRd(Dev, GPU_INT_BASE + INT_RAWSTAT);
  Out->GpuStatus  = GpuRd(Dev, GPU_STATUS);
  if (!NT_SUCCESS(St)) {
    GpuDumpState(Dev, "reset timeout");
    Out->Result.Status = STATUS_IO_TIMEOUT;     // 超时即失败，不自动硬复位
    Out->Result.Step = RK3588GPU_STEP_RESET;
    return;
  }
  if (Dev->HwState == RK3588GPU_HW_FW_LOADED) {
    // 复位清掉了 AS0 和 MCU：段内存随之释放，返回 ON
    Dev->Mmu.As0Enabled = FALSE;
    GpuFwRelease(Dev);
    Dev->HwState = RK3588GPU_HW_ON;
  }
}

// ---- 设备启停层的固件一段 --------------------------------------------------------------------------------------------

// panthor_fw_pre_reset(on_hang)（[参考: ref/linux/panthor/panthor_fw.c:1229-1246]）：OnHang = FALSE 时先发 GLB_HALT 并等 MCU 停在
// HALT（1 s），OnHang = TRUE 时不发（MCU 可能已挂死）；然后 JOB 屏蔽 0（panthor_job_irq_suspend）、MCU_CONTROL = DISABLE
// 并等 DISABLED（panthor_fw_stop）。HwState 从 FW_RUNNING 记为 FW_LOADED：MCU 已停或停了没确认，段与页表都还在。
// 超时照 panthor 只记日志、不进 BROKEN：panthor_fw_pre_reset 在 HALT 等不到时只告警并记 reset.fast = false，
// panthor_fw_stop 在 DISABLE 等不到时只报错（[参考: ref/linux/panthor/panthor_fw.c:1162-1171、:1229-1246]），随后的 GPU 一段
// 在 reset.fast = false 时改做软复位（[参考: ref/linux/panthor/panthor_gpu.c:420-429]）。这里把"HALT 或 DISABLE 超时"记在
// Dev->McuStopFailed，GpuQuiesce 据此改做软复位。DISABLE 超时也算在内：MCU 没确认停下时只下 L2，不能保证它不再访问
// 内存 [推断]。超时行由 GpuMcuHaltAndDisable 写出。返回第一个失败（HALT 或 DISABLE 超时）：温断电据它退回冷拆除。
// 调用者持 CtlLock 或 HwGate 独占，PASSIVE。
_Use_decl_annotations_
NTSTATUS
GpuFwPreReset (PGPU_DEVICE Dev, BOOLEAN OnHang, PULONG McuStatus)
{
  NTSTATUS St = STATUS_SUCCESS;

  *McuStatus = Dev->McuStatus;
  if (Dev->HwState != RK3588GPU_HW_FW_RUNNING) {
    return STATUS_SUCCESS;                           // MCU 没在跑：没有要停的；McuStopFailed 保留上一次停机的结果
  }
  if (OnHang) {
    GpuIfaceStop(Dev);                               // 不发 GLB_HALT；DPC 也不再访问共享段
  }
  St = GpuMcuHaltAndDisable(Dev, GPU_TIMEOUT_MCU_DISABLE_MS, McuStatus);
  Dev->McuStopFailed = (BOOLEAN)!NT_SUCCESS(St);
  Dev->HwState = RK3588GPU_HW_FW_LOADED;
  return St;
}

// ---- 整卡复位用的两个助手（声明在 reset.h） ----------------------------------------------------------------------------

// 复位④：panthor_device_reset_work()（[参考: ref/linux/panthor/panthor_device.c:139-145]）的 panthor_fw_pre_reset(ptdev, true) → panthor_hw_soft_reset()
// → panthor_hw_l2_power_on()，由设备启停层的公共函数组合：GpuFwPreReset(OnHang = TRUE)（DISABLE 超时同 panthor_fw_stop
// 只记日志）→ 清缓存（失败忽略：随后的软复位丢弃 L2 内容，段在复位⑥全部重拷）→ 软复位（100 ms；超时 → BROKEN，不自动
// 硬复位）→ L2 上电。软复位后 MCU 已停、AS0 配置已清：HwState = FW_LOADED、As0Enabled = FALSE，段内存与页表都还在，
// 复位⑥用它们重新启动。调用者持 CtlLock 或 HwGate 独占。
_Use_decl_annotations_
NTSTATUS
GpuFwResetHalt (PGPU_DEVICE Dev)
{
  ULONG    Mcu = 0;
  ULONG    ByIrq = 0;
  NTSTATUS St;

  if (Dev->HwState != RK3588GPU_HW_FW_RUNNING || !Dev->HwOn) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  GpuLog('W', "fw: engine reset: MCU stop without GLB_HALT (on hang), soft reset, L2 on");
  GpuLogPersist();
  (VOID)GpuFwPreReset(Dev, TRUE, &Mcu);              // 超时只记日志（panthor_fw_stop："Failed to stop MCU"）
  (VOID)GpuFlushCaches(Dev);
  St = GpuGpuReset(Dev, GPU_SOFT_RESET, GPU_TIMEOUT_RESET_MS, (Dev->Irq[RK3588GPU_IRQ_GPU].Info.Mask == 0), &ByIrq);
  if (!NT_SUCCESS(St)) {
    GpuDumpState(Dev, "engine reset: soft reset timeout");
    GpuEnterBroken(Dev, "engine reset: soft reset timed out");
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  Dev->Mmu.As0Enabled = FALSE;                       // 复位清掉了 AS0 的 TRANSTAB/TRANSCFG；段与页表还在
  St = GpuL2Power(Dev, TRUE, GPU_TIMEOUT_L2_US);
  return NT_SUCCESS(St) ? STATUS_SUCCESS : STATUS_DEVICE_HARDWARE_ERROR;
}

// 复位⑥：panthor_fw_post_reset() 的慢复位分支——MCU VM 重新激活（AS0 用原页表 GpuAs0Enable）→ 全部段（含只读段）重拷 →
// panthor_fw_start() → panthor_fw_init_global_iface()。后三步就是 FW_START：Fw.Ran 为真时它先清缓存再
// GpuFwReloadSections（panthor_reload_fw_sections(ptdev, true)），再 L2、MCU_CONTROL = AUTO 等 GLOBAL_IF、GpuIfaceInit、
// GpuIfaceGlobalInit；这里直接调它，不另写一份。失败回退也是 FW_START 的：MCU 停下 → FW_LOADED，停不下 → BROKEN。
// 有中断就按中断等（引擎态 GPU/JOB 屏蔽开着），否则轮询。调用者持 CtlLock。
_Use_decl_annotations_
NTSTATUS
GpuFwReloadAndStart (PGPU_DEVICE Dev, ULONG TimeoutMs)
{
  RK3588GPU_FW_START_IN  In;
  RK3588GPU_FW_START_OUT Out;
  NTSTATUS               St;
  ULONG64                T0 = GpuNowUs();            // FirmwareReload 事件的耗时
  BOOLEAN                Unmapped = FALSE;           // AS0 启用失败后的停用里 UPDATE(UNMAPPED) 是否已成功

  if (Dev->HwState != RK3588GPU_HW_FW_LOADED || !Dev->Fw.Loaded || Dev->Fw.Image == NULL || !Dev->HwOn) {
    RkgEtwFirmwareReload(STATUS_INVALID_DEVICE_STATE, 0, GpuNowUs() - T0);
    return STATUS_INVALID_DEVICE_STATE;
  }
  if (!Dev->Mmu.As0Enabled) {
    St = GpuAs0Enable(Dev);                          // panthor_vm_active(ptdev->fw->vm)
    if (!NT_SUCCESS(St)) {
      GpuDumpState(Dev, "engine reset: AS0 enable");
      // 同 GpuOpFwLoad：置回 UNMAPPED 并清完缓存就留在 FW_LOADED（要拆除后重新装载才能再启动）；UPDATE 失败（AS0 状态
      // 未知）或其后的清缓存失败（AS0 已停用，L2 的脏行没有确认写回）→ BROKEN，原因串按 Unmapped 分写
      if (!NT_SUCCESS(GpuAs0Disable(Dev, &Unmapped))) {
        GpuEnterBroken(Dev, Unmapped
                                ? "engine reset: AS0 disable not completed (AS0 is UNMAPPED, the cache flush after it failed)"
                                : "engine reset: AS0 not confirmed off (UPDATE to UNMAPPED failed, AS0 state unknown)");
      }
      RkgEtwFirmwareReload(STATUS_DEVICE_HARDWARE_ERROR, 0, GpuNowUs() - T0);
      return STATUS_DEVICE_HARDWARE_ERROR;
    }
  }
  Dev->Fw.Ran = TRUE;                                // 慢复位：FW_START 清缓存并重拷全部段
  RtlZeroMemory(&In, sizeof(In));
  RtlZeroMemory(&Out, sizeof(Out));
  In.TimeoutMs = TimeoutMs;
  In.Flags = Dev->IrqConnected ? 0 : RK3588GPU_F_POLL;
  GpuOpFwStart(Dev, &In, &Out);
  if (!NT_SUCCESS(Out.Result.Status)) {
    GpuLog('E', "fw: engine reset: restart failed 0x%08x at step %u, MCU_STATUS %u, HwState %s", Out.Result.Status,
           Out.Result.Step, Out.McuStatus, GpuStateName(Dev->HwState));
    RkgEtwFirmwareReload(Out.Result.Status, Out.McuStatus, GpuNowUs() - T0);
    return Out.Result.Status;
  }
  RkgEtwFirmwareReload(STATUS_SUCCESS, Out.McuStatus, GpuNowUs() - T0);
  return STATUS_SUCCESS;
}

// ---- 固件文件与镜像副本 ----------------------------------------------------------------------------------------------

// 下面这条字面量是旧 INF 写进 Parameters\FirmwarePath 的缺省值；device.c 在没有这个值时用的也是同一条（GPU_FW_DEFAULT_PATH）。
// FirmwarePath 等于它说明"没有覆盖"——两种情况在驱动里分不出来，按同一件事处理：先按服务键 ImagePath 所在目录找固件，
// 读不出再退回这条旧路径。
static const WCHAR GpuFwLegacyPath[] = L"\\SystemRoot\\System32\\drivers\\rk3588gpu\\mali_csffw.bin";
#define GPU_FW_FILE_NAME   L"mali_csffw.bin"
#define GPU_FW_FILE_CHARS  14u                       // "mali_csffw.bin" 的字符数（不含结尾 NUL）

// 读文件：ZwCreateFile(NT 路径，只读、共享读) → 标准信息取大小 → 大小检查（0 < Size <= 4 MiB）→ NonPaged 缓冲
// （GPU_POOL_TAG）→ ZwReadFile 全量。两条路径
// （驱动库目录、FirmwarePath）共用它。成功时 *Image 是读到的缓冲（所有权交给调用者）、*Size 是字节数；
// 失败时这里释放缓冲并写出路径与状态码。PASSIVE。
static NTSTATUS
GpuFwReadImage (PCUNICODE_STRING Path, PUCHAR *Image, PULONG Size)
{
  OBJECT_ATTRIBUTES          Oa;
  IO_STATUS_BLOCK            Iosb;
  FILE_STANDARD_INFORMATION  Std;
  LARGE_INTEGER              Off;
  HANDLE                     H = NULL;
  PUCHAR                     Buf = NULL;
  ULONG                      Len = 0;
  NTSTATUS                   St;

  *Image = NULL;
  *Size = 0;
  RtlZeroMemory(&Std, sizeof(Std));
  GpuLog('I', "fw: reading %wZ", Path);
  GpuLogPersist();
  InitializeObjectAttributes(&Oa, (PUNICODE_STRING)Path, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
  St = ZwCreateFile(&H, GENERIC_READ | SYNCHRONIZE, &Oa, &Iosb, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
                    FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
  if (NT_SUCCESS(St)) {
    St = ZwQueryInformationFile(H, &Iosb, &Std, sizeof(Std), FileStandardInformation);
  }
  if (NT_SUCCESS(St)) {
    if (Std.EndOfFile.QuadPart <= 0 || Std.EndOfFile.QuadPart > RK3588GPU_FW_MAX_SIZE) {
      GpuLog('E', "fw: %wZ is %lld bytes (allowed 1..%u)", Path, Std.EndOfFile.QuadPart, RK3588GPU_FW_MAX_SIZE);
      St = STATUS_INVALID_BUFFER_SIZE;
    } else {
      Len = (ULONG)Std.EndOfFile.QuadPart;
      Buf = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, Len, GPU_POOL_TAG);
      St = (Buf != NULL) ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
    }
  }
  if (NT_SUCCESS(St)) {
    Off.QuadPart = 0;
    St = ZwReadFile(H, NULL, NULL, NULL, &Iosb, Buf, Len, &Off, NULL);
    if (NT_SUCCESS(St) && Iosb.Information != Len) {
      St = STATUS_END_OF_FILE;                       // 读短了
    }
  }
  if (H != NULL) {
    ZwClose(H);
  }
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "fw: cannot read %wZ: status 0x%08x", Path, St);
    if (Buf != NULL) {
      ExFreePoolWithTag(Buf, GPU_POOL_TAG);
    }
    return St;
  }
  *Image = Buf;
  *Size = Len;
  return STATUS_SUCCESS;
}

// 读到的文件成为设备的镜像副本（Fw.Image 的唯一来源），然后从它装载。设备已有副本时（StartDevice 之前没有经过释放）
// 先放旧的。
static VOID
GpuFwAdoptAndLoad (PGPU_DEVICE Dev, PUCHAR Image, ULONG Size, RK3588GPU_FW_LOAD_OUT *Out)
{
  if (Dev->Fw.Image != NULL) {
    GpuLog('I', "fw: replacing the previous host-side image copy (%u bytes) with the file just read (%u bytes)",
           Dev->Fw.ImageSize, Size);
    ExFreePoolWithTag(Dev->Fw.Image, GPU_POOL_TAG);
  }
  Dev->Fw.Image = Image;
  Dev->Fw.ImageSize = Size;
  GpuOpFwLoad(Dev, Out);
}

// StartDevice 的装载：读文件（GpuFwReadImage）→ GpuFwAdoptAndLoad（magic/头/段在 CsfFwParse 里查，失败 STEP_FW_PARSE）。
// Path 等于旧缺省路径（= FirmwarePath 没有覆盖）时先按服务键 ImagePath 所在目录找固件——固件与 rk3588gpu.sys 同目录，
// 那个目录名由系统起，INF 写不出绝对路径。读不出时各写一行 E（路径与状态码），再退回 Path；两条都读不出时再写一行 E
// 汇总。Path 是别的值时不找驱动库目录，当覆盖用。前提同 GpuOpFwLoad：HwState ON、调用者持 CtlLock。PASSIVE。
_Use_decl_annotations_
VOID
GpuFwLoadFromFile (PGPU_DEVICE Dev, PCUNICODE_STRING Path, RK3588GPU_FW_LOAD_OUT *Out)
{
  UNICODE_STRING StorePath;
  WCHAR          StoreBuf[GPU_FW_PATH_MAX];
  UNICODE_STRING SvcPath;
  WCHAR          SvcBuf[GPU_FW_PATH_MAX];
  PUCHAR         Image = NULL;
  ULONG          Size = 0;
  ULONG          Chars;
  NTSTATUS       StoreSt = STATUS_UNSUCCESSFUL;
  NTSTATUS       St;
  BOOLEAN        TriedStore = FALSE;

  RtlZeroMemory(Out, sizeof(*Out));
  RtlZeroMemory(&StorePath, sizeof(StorePath));
  RtlZeroMemory(&SvcPath, sizeof(SvcPath));
  if (KeGetCurrentIrql() != PASSIVE_LEVEL || Path == NULL || Path->Length == 0) {
    Out->Result.Status = STATUS_INVALID_PARAMETER;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  // 没有覆盖时先找驱动库目录（服务键 ImagePath 所在目录）
  if (RkgFwPathSame((const uint16_t *)Path->Buffer, (ULONG)(Path->Length / sizeof(WCHAR)),
                    (const uint16_t *)GpuFwLegacyPath, (ULONG)(RTL_NUMBER_OF(GpuFwLegacyPath) - 1)) != 0) {
    St = GpuRegQueryServiceString(L"ImagePath", SvcBuf, sizeof(SvcBuf), &SvcPath);
    if (!NT_SUCCESS(St)) {
      GpuLog('W', "fw: no FirmwarePath override and the service ImagePath is not readable (status 0x%08x): using %wZ", St, Path);
    } else {
      Chars = RkgFwPathSibling((const uint16_t *)SvcPath.Buffer, (ULONG)(SvcPath.Length / sizeof(WCHAR)),
                               (const uint16_t *)GPU_FW_FILE_NAME, GPU_FW_FILE_CHARS,
                               (uint16_t *)StoreBuf, (ULONG)RTL_NUMBER_OF(StoreBuf));
      if (Chars == 0) {
        GpuLog('W', "fw: no FirmwarePath override and the service ImagePath \"%wZ\" gives no directory (empty, no separator, "
               "or the result is longer than %u characters): using %wZ", &SvcPath, (ULONG)RTL_NUMBER_OF(StoreBuf), Path);
      } else {
        StorePath.Buffer = StoreBuf;
        StorePath.Length = (USHORT)(Chars * sizeof(WCHAR));
        StorePath.MaximumLength = sizeof(StoreBuf);
        TriedStore = TRUE;
        St = GpuFwReadImage(&StorePath, &Image, &Size);
        if (NT_SUCCESS(St)) {
          GpuFwAdoptAndLoad(Dev, Image, Size, Out);  // 缓冲成为设备的镜像副本
          return;
        }
        StoreSt = St;
        GpuLog('W', "fw: %wZ is not usable (status 0x%08x): falling back to %wZ", &StorePath, StoreSt, Path);
      }
    }
  }
  St = GpuFwReadImage(Path, &Image, &Size);
  if (!NT_SUCCESS(St)) {
    if (TriedStore) {
      GpuLog('E', "fw: firmware not found: tried %wZ (status 0x%08x) and %wZ (status 0x%08x)", &StorePath, StoreSt, Path, St);
    }
    Out->Result.Status = St;
    Out->Result.Step = (St == STATUS_INSUFFICIENT_RESOURCES) ? RK3588GPU_STEP_FW_ALLOC : RK3588GPU_STEP_FW_PARSE;
    return;
  }
  GpuFwAdoptAndLoad(Dev, Image, Size, Out);          // 缓冲成为设备的镜像副本
}

// D0 的装载：从 StartDevice 读入的镜像副本重装（CsfFwReloadCheck 判能否重装），不做任何文件 I/O——睡眠、休眠与快速启动
// 恢复时存储栈可能还没回到 D0。装载只借用副本，失败一次之后下一次 D0 仍能从它重装；没有副本时要 StopDevice +
// StartDevice 重读文件。前提同 GpuOpFwLoad：HwState ON、调用者持 CtlLock。PASSIVE。
_Use_decl_annotations_
VOID
GpuFwLoadFromImageCopy (PGPU_DEVICE Dev, RK3588GPU_FW_LOAD_OUT *Out)
{
  CSF_U32 Why = CsfFwReloadCheck(Dev->Fw.Image != NULL ? 1u : 0u, Dev->Fw.ImageSize, Dev->Fw.Loaded ? 1u : 0u);

  RtlZeroMemory(Out, sizeof(*Out));
  if (Why != CSF_FW_RELOAD_OK) {
    GpuLog('E', "fw: cannot reload from the host-side image copy: %s (image %p, %u bytes, loaded %u); D0 does no file I/O, "
           "stop and start the device to read the file again", CsfFwReloadCheckName(Why), Dev->Fw.Image, Dev->Fw.ImageSize,
           Dev->Fw.Loaded);
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  GpuLog('I', "fw: reloading from the host-side image copy (%u bytes, no file I/O)", Dev->Fw.ImageSize);
  GpuOpFwLoad(Dev, Out);
}

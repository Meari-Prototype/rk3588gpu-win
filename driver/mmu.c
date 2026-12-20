// mmu.c：MCU 的 AS0 页表（纯逻辑在 mcupt.c，表页从池里分）、AS0 启用/置 UNMAPPED、AS_DUMP 与 MCU_READ 两个查询。
// 文档：KMD-MEM-PT
// SPDX-License-Identifier: MIT
// Copyright 2019 Linaro, Ltd, Rob Herring <robh@kernel.org>
// Copyright 2023 Collabora ltd.
// Copyright 2025 ARM Limited. All rights reserved.
// Copyright (c) 2026 Meari
// 上面的上游版权行照 Linux drivers/gpu/drm/panthor/panthor_mmu.c 保留；panthor 按其双许可中的 MIT 使用。
//
// 页表格式、MEMATTR 0x4C4C4C4C8C4C8F4C、TRANSCFG 0x420001C6 与 AS 命令流程照
// panthor_mmu.c panthor_mmu_as_enable() / panthor_mmu_as_disable() / as_send_cmd_and_wait() / wait_ready()。
#include "rk3588gpu.h"
#include "render.h"          // RkgEng / RkgLockAcquire：两个诊断查询取 AS0 页表的运行期锁

static int
GpuPtAllocTable (void *Ctx, CSF_U64 *Pa, volatile CSF_U64 **Cpu)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Ctx;
  PUCHAR      Va;
  ULONG64     P;

  if (!NT_SUCCESS(GpuPoolAllocPages(Dev, 1, "pt", MAXULONG, &Va, &P))) {   // 每级一页 4 KiB，已清零
    return -1;
  }
  *Pa = P;
  *Cpu = (volatile CSF_U64 *)Va;
  return 0;
}

static volatile CSF_U64 *
GpuPtTableCpu (void *Ctx, CSF_U64 Pa)
{
  return (volatile CSF_U64 *)GpuPoolPaToVa((PGPU_DEVICE)Ctx, Pa, PAGE_SIZE);
}

static NTSTATUS
GpuPtStatus (int Rc)
{
  switch (Rc) {
  case MCUPT_OK:       return STATUS_SUCCESS;
  case MCUPT_E_NOMEM:  return STATUS_INSUFFICIENT_RESOURCES;
  case MCUPT_E_BUSY:   return STATUS_CONFLICTING_ADDRESSES;
  default:             return STATUS_INVALID_PARAMETER;
  }
}

_Use_decl_annotations_
NTSTATUS
GpuMmuInit (PGPU_DEVICE Dev)
{
  MCUPT_OPS Ops;
  int       Rc;

  Ops.Ctx = Dev;
  Ops.AllocTable = GpuPtAllocTable;
  Ops.TableCpu = GpuPtTableCpu;
  Rc = McuPtInit(&Dev->Mmu.Pt, &Ops);
  Dev->Mmu.Built = (Rc == MCUPT_OK);
  Dev->Mmu.As0Enabled = FALSE;
  GpuLog(Rc == MCUPT_OK ? 'I' : 'E', "mmu: AS0 root (L0) pa=%016llx rc=%d", Dev->Mmu.Pt.RootPa, Rc);
  return GpuPtStatus(Rc);
}

_Use_decl_annotations_
NTSTATUS
GpuMmuMap (PGPU_DEVICE Dev, ULONG Va, ULONG64 Pa, ULONG Size, ULONG64 Attr)
{
  int Rc = McuPtMap(&Dev->Mmu.Pt, Va, Pa, Size, Attr);

  if (Rc != MCUPT_OK) {
    GpuLog('E', "mmu: map va=%08x pa=%016llx size=%08x attr=%016llx failed rc=%d", Va, Pa, Size, Attr, Rc);
  }
  return GpuPtStatus(Rc);
}

// AS0 的启用与关闭：寄存器步骤与 AS 命令的等待都在 vm.c（GpuDevAsProgram / GpuDevAsSendCmd，用户 AS 用同一份），
// 这里只记 As0Enabled 并写 AS0 的日志。AS0 的 MMU 中断屏蔽由固件启动与复位统一设置，不在这里改。
_Use_decl_annotations_
NTSTATUS
GpuAs0Enable (PGPU_DEVICE Dev)
{
  NTSTATUS St;

  GpuLog('I', "mmu: AS0 transtab=%016llx memattr=%016llx transcfg=%016llx, AS_COMMAND UPDATE", Dev->Mmu.Pt.RootPa,
         MCUPT_MEMATTR, MCUPT_TRANSCFG);
  GpuLogPersist();                                   // 风险点：写 AS_COMMAND UPDATE 之前须先落盘
  St = GpuDevAsProgram(Dev, 0, Dev->Mmu.Pt.RootPa, MCUPT_MEMATTR, MCUPT_TRANSCFG);   // 含页表写完之后的屏障
  if (NT_SUCCESS(St)) {
    Dev->Mmu.As0Enabled = TRUE;
  }
  GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "mmu: AS0 readback transtab=%016llx memattr=%016llx transcfg=%016llx status=%08x",
         GpuRd64(Dev, AS_TRANSTAB(0)), GpuRd64(Dev, AS_MEMATTR(0)), GpuRd64(Dev, AS_TRANSCFG(0)), GpuRd(Dev, AS_STATUS(0)));
  return St;
}

// panthor_mmu.c panthor_mmu_as_disable()：TRANSTAB = 0、MEMATTR = 0、TRANSCFG = UNMAPPED → UPDATE 并等完成 → 清缓存
// （L2/LSC clean+inv、其他 inv）。清缓存放在 UPDATE(UNMAPPED) 之后，理由照 panthor 的原文注释：UNMAPPED 生效之后不再有
// 页表遍历或 MCU 访问把 AS0 的数据拉进缓存，这时清缓存写回的才是全部脏行，调用者随后可以释放内存池；先清缓存的话，
// 清完到 UNMAPPED 生效之间 MCU 或页表遍历仍可把行写进 L2，释放内存池之后才写回。
// 失败语义同 panthor：UPDATE 失败直接返回，AS0 状态未知，As0Enabled 不改；UPDATE 成功即 As0Enabled = FALSE，再清缓存，
// 返回清缓存的结果。清缓存失败时 AS0 已停用，但缓存没有确认写回，调用者不能释放内存池。
// Unmapped（可为 NULL）告诉调用者失败在哪一步：UPDATE(UNMAPPED) 成功时置 TRUE，否则 FALSE。调用者不能改用 As0Enabled
// 区分：AS0 启用失败时 As0Enabled 本来就是 FALSE（GpuAs0Enable 只在成功时置位），UPDATE 再失败也读到 FALSE。
// 与 panthor 的差别：不改 AS0 的 MMU 中断屏蔽（由固件启动与复位统一设置）；AS0 不用 LOCK，没有"先 UNLOCK"一步。
_Use_decl_annotations_
NTSTATUS
GpuAs0Disable (PGPU_DEVICE Dev, PBOOLEAN Unmapped)
{
  NTSTATUS St;

  if (Unmapped != NULL) {
    *Unmapped = FALSE;
  }
  St = GpuDevAsProgram(Dev, 0, 0, 0, MCUPT_TRANSCFG_UNMAPPED);
  GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "mmu: AS0 -> UNMAPPED %s (status 0x%08x)", NT_SUCCESS(St) ? "done" : "FAILED", St);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  if (Unmapped != NULL) {
    *Unmapped = TRUE;
  }
  Dev->Mmu.As0Enabled = FALSE;
  St = GpuDevFlushCaches(Dev, "mmu: AS0 disable");   // 超时行由 GpuDevFlushCaches 写出
  if (NT_SUCCESS(St)) {
    GpuLog('I', "mmu: AS0 disable: flush caches (GPU_CMD %08x) done, status %08x", GPU_FLUSH_CLEAN_INV, GpuRd(Dev, GPU_STATUS));
  }
  return St;
}

// 设备启停层的 MMU 一段（panthor_mmu_suspend，[参考: ref/linux/panthor/panthor_mmu.c:1936-1950]：解除 AS 槽、使内容写回内存，
// 再停 MMU 中断）。用户 AS 由引擎停止或挂起收回；这里处理 MCU 的 AS0：启用着或段在用时 GpuAs0Disable（置 UNMAPPED，
// 再清缓存），然后 MMU 屏蔽 0。返返回 AS0 停用的结果；失败时是否进 BROKEN 由调用者决定。调用者持 CtlLock，PASSIVE。
_Use_decl_annotations_
NTSTATUS
GpuMmuSuspend (PGPU_DEVICE Dev)
{
  NTSTATUS St = STATUS_SUCCESS;

  if (Dev->HwState == RK3588GPU_HW_FW_LOADED || Dev->Mmu.As0Enabled) {
    St = GpuAs0Disable(Dev, NULL);
  }
  GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0);
  return St;
}

_Use_decl_annotations_
NTSTATUS
GpuMcuVaToCpu (PGPU_DEVICE Dev, ULONG64 McuVa, ULONG Len, volatile ULONG **Cpu)
{
  CSF_U64 Desc[MCUPT_LEVELS];
  CSF_U32 Levels;
  CSF_U64 Pa;
  PUCHAR  Va;

  *Cpu = NULL;
  if (!Dev->Mmu.Built || Len == 0 || (McuVa & (PAGE_SIZE - 1)) + Len > PAGE_SIZE) {
    return STATUS_INVALID_PARAMETER;                 // 只换算一页之内
  }
  if (McuPtWalk(&Dev->Mmu.Pt, McuVa, Desc, &Levels, &Pa) != MCUPT_OK) {
    return STATUS_INVALID_ADDRESS;
  }
  Va = GpuPoolPaToVa(Dev, Pa, Len);
  if (Va == NULL) {
    return STATUS_INVALID_ADDRESS;
  }
  *Cpu = (volatile ULONG *)Va;
  return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS
GpuQueryAsDump (PGPU_DEVICE Dev, const RK3588GPU_AS_DUMP_IN *In, RK3588GPU_AS_DUMP_OUT *Out)
{
  ULONG As = In->As;

  if (As >= GPU_AS_COUNT || (In->Flags & ~RK3588GPU_AS_F_WALK) != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  if (!ExAcquireRundownProtection(&Dev->HwRundown)) {
    return STATUS_DEVICE_NOT_READY;                  // GPU 没由驱动上电（或 BROKEN）
  }
  Out->Transtab        = GpuRd64(Dev, AS_TRANSTAB(As));
  Out->Memattr         = GpuRd64(Dev, AS_MEMATTR(As));
  Out->Lockaddr        = GpuRd64(Dev, AS_LOCKADDR(As));
  Out->FaultAddress    = GpuRd64(Dev, AS_FAULTADDRESS(As));
  Out->Transcfg        = GpuRd64(Dev, AS_TRANSCFG(As));
  Out->FaultExtra      = GpuRd64(Dev, AS_FAULTEXTRA(As));
  Out->FaultStatus     = GpuRd(Dev, AS_FAULTSTATUS(As));
  Out->Status          = GpuRd(Dev, AS_STATUS(As));
  Out->MmuRawStat      = GpuRd(Dev, MMU_INT_BASE + INT_RAWSTAT);
  Out->GpuFaultStatus  = GpuRd(Dev, GPU_FAULT_STATUS);
  Out->GpuFaultAddress = GpuRd64(Dev, GPU_FAULT_ADDR);
  ExReleaseRundownProtection(&Dev->HwRundown);

  if ((In->Flags & RK3588GPU_AS_F_WALK) && Dev->Mmu.Built) {
    PRKG_ENGINE Eng = RkgEng(Dev);
    CSF_U64 Pa = 0;
    CSF_U32 Levels = 0;

    // 走表读的是 AS0 的表页（CPU 侧）。运行期的映射与撤销在 vm.c 的 McuWinLock 下改同一张表，取同一把锁，物理地址与
    // 级数才来自同一次改动。没有引擎上下文（bringup 与拆除阶段）时不取锁：那两处写者都经引擎，没有并发的改动。
    // 持锁期间只读内存，不取 HwGate、SchedLock、AsLock，不写日志。
    if (Eng != NULL) {
      RkgLockAcquire(&Eng->McuWinLock);
    }
    (VOID)McuPtWalk(&Dev->Mmu.Pt, In->Va, Out->WalkPte, &Levels, &Pa);   // 驱动自己的表（CPU 侧）
    Out->WalkPhys = Pa;
    Out->WalkLevels = Levels;
    if (Eng != NULL) {
      RkgLockRelease(&Eng->McuWinLock);
    }
  }
  return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS
GpuQueryMcuRead (PGPU_DEVICE Dev, const RK3588GPU_MCU_READ_IN *In, PUCHAR Out)
{
  volatile ULONG *Cpu = NULL;
  PRKG_ENGINE     Eng;
  ULONG           Off;
  ULONG           V;
  NTSTATUS        St;

  if (Dev->HwState != RK3588GPU_HW_FW_LOADED && Dev->HwState != RK3588GPU_HW_FW_RUNNING) {
    return STATUS_DEVICE_NOT_READY;
  }
  if (!McuPtReadRangeOk(In->McuVa, In->Length)) {      // 对齐、长度 4～65536、整段在 4 GiB 之内（相加不回绕）
    return STATUS_INVALID_PARAMETER;
  }
  // 整段读取持 AS0 页表的运行期锁：vm.c 的 MCU 窗口映射与撤销在 McuWinLock 下改同一张表与同一段页，持锁读到的各页
  // 才来自同一次改动（跨页时每一页重新查表）。没有引擎上下文（bringup 与拆除阶段）时不取锁：那两处写者都经引擎，
  // 没有并发的改动。持锁期间只读内存，不取 HwGate、SchedLock、AsLock，不写日志。
  Eng = RkgEng(Dev);
  if (Eng != NULL) {
    RkgLockAcquire(&Eng->McuWinLock);
  }
  KeMemoryBarrier();                                 // 读 GPU 写过的共享内存之前先做屏障
  for (Off = 0; Off < In->Length; Off += 4) {
    ULONG64 Va = In->McuVa + Off;
    if (Off == 0 || (Va & (PAGE_SIZE - 1)) == 0) {   // 每页重新查表（跨段时物理上不连续）
      ULONG Chunk = (ULONG)min((ULONG64)(PAGE_SIZE - (Va & (PAGE_SIZE - 1))), (ULONG64)(In->Length - Off));
      St = GpuMcuVaToCpu(Dev, Va, Chunk, &Cpu);
      if (!NT_SUCCESS(St)) {
        if (Eng != NULL) {
          RkgLockRelease(&Eng->McuWinLock);
        }
        return St;                                   // 范围里有没映射的页
      }
    }
    V = *Cpu++;                                      // 对齐的 32 位 volatile 读
    RtlCopyMemory(Out + Off, &V, sizeof(V));
  }
  if (Eng != NULL) {
    RkgLockRelease(&Eng->McuWinLock);
  }
  return STATUS_SUCCESS;
}

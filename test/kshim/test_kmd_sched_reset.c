// test_kmd_sched_reset.c：test_kmd_sched 的硬复位与电源用例：CRU 硬复位与电源域循环、软复位失败注入、SUSPEND 应答
//   丢失、遗留检查、vop_mmu 上电快照、中断回调表、GPU 运行时电源状态机、整卡复位的切换位置（第 9～11a 节）与下电切换窗口。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#include "test_kmd_sched.h"

// ---- 9. CRU 硬复位之后的电源域循环（hw.c 的 GpuCruPulse、GpuHardResetPowerCycle，reset.c 的 HardRetry，
//      device.c 的 GpuLeftoverCheckLocked） --------------------------------------------------------------------------------
// 寄存器模型（GPU、PMU1、CRU 三块窗口）只取复位路径的轮询与读回条件，不另造硬件行为：
//   * GPU：g_HrWedged 为真时是开发板实测的挂死（MCU_CONTROL = DISABLE 之后 MCU_STATUS 仍为 1，清缓存与软复位都不完成），
//     为假时 DISABLE 把 MCU_STATUS 置 0，软复位置 RAWSTAT 的 RESET_COMPLETED 并把 MCU_STATUS、GPU_STATUS、L2_READY 归 0，
//     清缓存置 CLEAN_CACHES_COMPLETED；L2_PWRON / L2_PWROFF 的 bit0 把 L2_READY 置 1 / 0；三组 INT_CLEAR 清对应 RAWSTAT 的位。
//     电源域断电期间对 GPU 窗口的任何读写记进 g_HrOffAccess（真硬件上是总线挂死）。
//   * CRU：高 16 位是写使能，只改使能的位；SOFTRST_CON66 bit4 写 1 是复位线脉冲（计 g_HrPulses），g_HrPulseClears 为真时
//     清掉挂死、核的状态归零。
//   * PMU1：高 16 位是写使能；0x10C bit0（GPU 总线空闲请求）写什么，0x118 与 0x120 的 bit0 就跟成什么，g_HrPortStuck 为真时
//     请求写 1 也不应答（GPU 的总线口在互连上还有未完成的事务）；0x14C bit0 写 1 断电（0x290 bit1 清 0、0x180 bit0 置 1、
//     GPU 状态归零、挂死清除），写 0 上电。
// 初值取开发板实测（停设备挂死之后的内核日志与装包日志）：PMU 10c=00000010 118=00000cbe 120=00000cbe 14c=0000eaf8
//   180=0000eaf8 290=ffff8a83（"power P0" 行，电源域开着），CRU sel158=00001f01 gate66=00000004 gate67=0 softrst66=0，
//   GPU_ID a8670005、MCU_STATUS 1、GPU_STATUS 00000001、L2_READY 1（"leftover" 那一行的读数）。
BOOLEAN g_HrWedged;
static BOOLEAN g_HrPulseClears;
static BOOLEAN g_HrPortStuck;
static BOOLEAN g_HrDomainOff;
static ULONG   g_HrPulses;
static ULONG   g_HrOffAccess;

static VOID HrGpuSet(ULONG Off, ULONG V) { kshim_mmio_poke32(GPU_MMIO_PHYS + Off, V); }
static ULONG HrGpuGet(ULONG Off) { return kshim_mmio_peek32(GPU_MMIO_PHYS + Off); }

// 核复位（软复位、复位线、断电共用）：MCU 停、GPU 空闲、L2 掉电、三组 RAWSTAT 清零
static VOID HrCoreReset(VOID)
{
  HrGpuSet(MCU_STATUS, MCU_STATUS_DISABLED);
  HrGpuSet(GPU_STATUS, 0u);
  HrGpuSet(GPU_L2_READY, 0u);
  HrGpuSet(GPU_INT_BASE + INT_RAWSTAT, 0u);
  HrGpuSet(JOB_INT_BASE + INT_RAWSTAT, 0u);
  HrGpuSet(MMU_INT_BASE + INT_RAWSTAT, 0u);
}

static ULONG64 HrGpuRead(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Stored)
{
  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Pa);
  UNREFERENCED_PARAMETER(Width);
  if (g_HrDomainOff) g_HrOffAccess++;
  return Stored;
}

static BOOLEAN HrGpuWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - GPU_MMIO_PHYS);
  ULONG V = (ULONG)Value;

  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Width);
  if (g_HrDomainOff) {
    g_HrOffAccess++;
    return FALSE;
  }
  if (Off == GPU_INT_BASE + INT_CLEAR || Off == JOB_INT_BASE + INT_CLEAR || Off == MMU_INT_BASE + INT_CLEAR) {
    ULONG Raw = Off - INT_CLEAR + INT_RAWSTAT;
    HrGpuSet(Raw, HrGpuGet(Raw) & ~V);
    return FALSE;
  }
  if (Off == GPU_CMD) {
    if (V == GPU_SOFT_RESET && !g_HrWedged) {
      HrCoreReset();
      HrGpuSet(GPU_INT_BASE + INT_RAWSTAT, GPU_IRQ_RESET_COMPLETED);
    } else if (V == GPU_FLUSH_CLEAN_INV && !g_HrWedged) {
      HrGpuSet(GPU_INT_BASE + INT_RAWSTAT, HrGpuGet(GPU_INT_BASE + INT_RAWSTAT) | GPU_IRQ_CLEAN_CACHES_COMPLETED);
    }
    return TRUE;
  }
  if (Off == MCU_CONTROL && V == MCU_CONTROL_DISABLE && !g_HrWedged) {
    HrGpuSet(MCU_STATUS, MCU_STATUS_DISABLED);
  }
  if (Off == GPU_L2_PWRON && (V & 1u) != 0) {
    HrGpuSet(GPU_L2_READY, 1u);
    return FALSE;
  }
  if (Off == GPU_L2_PWROFF && (V & 1u) != 0) {
    HrGpuSet(GPU_L2_READY, 0u);
    return FALSE;
  }
  return TRUE;
}

static VOID HrHiwordMerge(ULONG64 Pa, ULONG64 Value)
{
  ULONG We = (ULONG)((Value >> 16) & 0xFFFFu);
  ULONG Dat = (ULONG)Value & 0xFFFFu;
  kshim_mmio_poke32(Pa, (kshim_mmio_peek32(Pa) & ~We) | (Dat & We));
}

static BOOLEAN HrCruWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) kshim_fail("MMIO", "cru: a %lu-byte access; the model answers 32-bit accesses only", (ULONG)Width);
  HrHiwordMerge(Pa, Value);
  if (Pa - CRU_PHYS == CRU_SOFTRST_CON66 && ((Value >> 16) & 0x10u) != 0 && (Value & 0x10u) != 0) {
    g_HrPulses++;
    if (g_HrPulseClears) {
      g_HrWedged = FALSE;
      HrCoreReset();
    }
  }
  return FALSE;
}

static VOID HrPmuBit(ULONG Off, ULONG Mask, BOOLEAN One)
{
  ULONG64 Pa = PMU1_PHYS + Off;
  kshim_mmio_poke32(Pa, One ? (kshim_mmio_peek32(Pa) | Mask) : (kshim_mmio_peek32(Pa) & ~Mask));
}

static BOOLEAN HrPmuWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - PMU1_PHYS);
  ULONG We = (ULONG)((Value >> 16) & 0xFFFFu);
  BOOLEAN One = ((ULONG)Value & PMU_GPU_BIT) != 0;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) kshim_fail("MMIO", "pmu: a %lu-byte access at 0x%03lx; the model answers 32-bit accesses only", (ULONG)Width, Off);
  HrHiwordMerge(Pa, Value);
  if ((We & PMU_GPU_BIT) == 0) return FALSE;
  if (Off == PMU_BUS_IDLE_SFTCON0 && !(One && g_HrPortStuck)) {
    HrPmuBit(PMU_BUS_IDLE_ACK0, PMU_GPU_BIT, One);
    HrPmuBit(PMU_BUS_IDLE_ST0, PMU_GPU_BIT, One);
  } else if (Off == PMU_PWR_GATE_SFTCON0) {
    HrPmuBit(PMU_BISR_STATUS4, PMU_GPU_REPAIR_BIT, !One);
    HrPmuBit(PMU_PWR_GATE_ST0, PMU_GPU_BIT, One);
    g_HrDomainOff = One;
    if (One) {
      g_HrWedged = FALSE;
      HrCoreReset();
    }
  }
  return FALSE;
}

// 摆出开发板实测的现场：电源域开着、MCU 挂在 enabled 上停不下、软复位不完成；驱动侧电源路径、寄存器可访问
PGPU_DEVICE HrRigUp(BOOLEAN PulseClears, BOOLEAN PortStuck, ULONG HwState)
{
  static const struct { ULONG Off; ULONG Val; } PmuSeed[] = {
    { PMU_BUS_IDLE_SFTCON0, 0x00000010u }, { PMU_BUS_IDLE_ACK0, 0x00000CBEu }, { PMU_BUS_IDLE_ST0, 0x00000CBEu },
    { PMU_PWR_GATE_SFTCON0, 0x0000EAF8u }, { PMU_PWR_GATE_ST0, 0x0000EAF8u }, { PMU_BISR_STATUS4, 0xFFFF8A83u },
  };
  PGPU_DEVICE Dev = SchedDevAdd();
  ULONG i;

  g_HrWedged = TRUE;
  g_HrPulseClears = PulseClears;
  g_HrPortStuck = PortStuck;
  g_HrDomainOff = FALSE;
  g_HrPulses = 0;
  g_HrOffAccess = 0;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, HrGpuRead, HrGpuWrite, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->Pmu = (volatile ULONG *)kshim_mmio_add("pmu1", PMU1_PHYS, PMU1_MAP_SIZE, NULL, HrPmuWrite, NULL);
  Dev->Cru = (volatile ULONG *)kshim_mmio_add("cru", CRU_PHYS, CRU_MAP_SIZE, NULL, HrCruWrite, NULL);
  for (i = 0; i < RTL_NUMBER_OF(PmuSeed); i++) kshim_mmio_poke32(PMU1_PHYS + PmuSeed[i].Off, PmuSeed[i].Val);
  kshim_mmio_poke32(CRU_PHYS + CRU_CLKSEL_CON158, 0x00001F01u);
  kshim_mmio_poke32(CRU_PHYS + CRU_GATE_CON66, 0x00000004u);
  kshim_mmio_poke32(CRU_PHYS + CRU_GPLL_CON0, 0x000000C6u);
  kshim_mmio_poke32(CRU_PHYS + CRU_GPLL_CON1, 0x00000042u);
  HrGpuSet(GPU_ID, GPU_EXPECT_ID);
  HrGpuSet(MCU_STATUS, MCU_STATUS_ENABLED);
  HrGpuSet(GPU_STATUS, 1u);
  HrGpuSet(GPU_L2_READY, 1u);
  HrGpuSet(MMU_INT_BASE + INT_RAWSTAT, 0x00FF0000u); // 开发板现场读数：8 个 AS 的命令完成位，没有页错误
  Dev->PowerPath = GPU_PWR_DRIVER;
  Dev->HwOn = TRUE;
  Dev->HwState = HwState;
  return Dev;
}

VOID HrRigDown(PGPU_DEVICE Dev)
{
  Dev->Regs = NULL;                                  // 三块窗口由 kshim 在用例结束时撤销，拆除时不归还、不再访问
  Dev->RegsLen = 0;
  Dev->Pmu = NULL;
  Dev->Cru = NULL;
  Dev->HwOn = FALSE;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->PowerPath = GPU_PWR_NONE;
  KmdDevRemove(Dev);
}

// 轨迹里第一次写 Pa、值的低 16 位等于 Lo 的序号（From 起）；没有时回 -1
static LONG HrFindWriteLo(ULONG64 Pa, ULONG Lo, ULONG Mask, ULONG From)
{
  ULONG n = kshim_mmio_trace_count();
  for (ULONG i = From; i < n; i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e->Write && e->Pa == Pa && ((ULONG)e->Value & Mask) == Lo) return (LONG)i;
  }
  return -1;
}

// 硬复位之后要重设的那几样（根因分析的结论）：复位线只复位 GPU 核，所以核停下（停 MCU、软复位）之后，以 GPU 总线
// 空闲握手为闸门，电源域断一次再上电，再软复位、L2 上电（一致性协议在 L2 上电之前写），然后才启动固件。PortStuck 为真时
// 闸门不过：撤回空闲请求、不断电、不启动固件，进 BROKEN（GPU 核停在干净状态，留给下一次启动）。走 TDR 的入口
// RkgDxgkResetFromTimeout；主机上没有固件，⑥ 的重载以 STATUS_INVALID_DEVICE_STATE 失败，这里只看它有没有被走到。
VOID TestHardResetPowerCycle(BOOLEAN PortStuck)
{
  KmdCaseBegin(PortStuck ? "hard-reset-bus-not-idle" : "hard-reset-power-cycle");
  PGPU_DEVICE Dev = HrRigUp(TRUE, PortStuck, RK3588GPU_HW_FW_RUNNING);
  PRKG_ENGINE Eng = RkgEng(Dev);
  EngineReady(Eng);
  kshim_mmio_trace_clear();
  ULONG mark = KmdLogMark();
  NTSTATUS st = RkgDxgkResetFromTimeout(Dev);

  const ULONG64 Soft66 = CRU_PHYS + CRU_SOFTRST_CON66, Req = PMU1_PHYS + PMU_BUS_IDLE_SFTCON0, Pwr = PMU1_PHYS + PMU_PWR_GATE_SFTCON0;
  LONG pulse = kshim_mmio_find_write(Soft66, 0x10u, 0);
  LONG idleReq = (pulse >= 0) ? HrFindWriteLo(Req, PMU_GPU_BIT, PMU_GPU_BIT, (ULONG)pulse) : -1;
  LONG off = (idleReq >= 0) ? HrFindWriteLo(Pwr, PMU_GPU_BIT, PMU_GPU_BIT, (ULONG)idleReq) : -1;
  LONG on = (off >= 0) ? HrFindWriteLo(Pwr, 0u, PMU_GPU_BIT, (ULONG)off + 1u) : -1;
  LONG release = (idleReq >= 0) ? HrFindWriteLo(Req, 0u, PMU_GPU_BIT, (ULONG)idleReq + 1u) : -1;
  LONG coh = (on >= 0) ? kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_COHERENCY_PROTOCOL, 0, (ULONG)on) : -1;
  LONG l2on = (on >= 0) ? kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_L2_PWRON, 1u, (ULONG)on) : -1;
  LONG soft = (on >= 0) ? HrFindWriteLo(GPU_MMIO_PHYS + GPU_CMD, GPU_SOFT_RESET, 0xFFFFFFFFu, (ULONG)on) : -1;
  LONG anyPwr = kshim_mmio_find_write(Pwr, 0, 0);
  LONG autoBoot = HrFindWriteLo(GPU_MMIO_PHYS + MCU_CONTROL, MCU_CONTROL_AUTO, 0xFFFFFFFFu, 0);

  KCHECK(st == STATUS_SUCCESS && Eng->Tdr.HardReset == 1 && g_HrPulses == 1 && Eng->Tdr.Failed,
    "ResetFromTimeout on the board's wedge (MCU stuck enabled, soft reset never completes): status 0x%08lx, hard reset %lu "
    "(want 1), SRST_GPU pulses %lu (want exactly 1), Tdr.Failed %u (want 1: no firmware on the host)",
    st, Eng->Tdr.HardReset, g_HrPulses, Eng->Tdr.Failed);
  KCHECK(g_HrOffAccess == 0, "no GPU register read or write while the GPU power domain is off: %lu access(es)", g_HrOffAccess);
  KCHECK(KmdLogFind(mark, "mmu=00ff0000 MASK") != NULL && KmdLogFind(mark, "; mmu pagefault-as 0x0000 done-as 0x00ff") != NULL,
    "the dump decodes MMU RAWSTAT 00ff0000 (board reading) as {MMU RAWSTAT, low 16 bits page fault per AS, expected 0x0000}, "
    "{MMU RAWSTAT, high 16 bits AS command done per AS, expected 0x00ff}, not as a bus error");
  if (!PortStuck) {
    KCHECK(pulse >= 0 && idleReq > pulse && off > idleReq && on > off && release > on && soft > on && coh > on && l2on > coh,
      "after the pulse: bus idle request #%ld -> power off #%ld -> power on #%ld -> idle release #%ld, then soft reset #%ld, "
      "COHERENCY_PROTOCOL #%ld before L2_PWRON #%ld (pulse #%ld)", idleReq, off, on, release, soft, coh, l2on, pulse);
    KCHECK(KmdLogFind(mark, "reset: hard reset: GPU power domain cycled (bus idle granted") != NULL &&
           KmdLogLine(mark, "hard reset: GPU power domain cycled") < KmdLogLine(mark, "reset: firmware reload failed") &&
           !Dev->Mmu.As0Enabled && Dev->HwState == RK3588GPU_HW_FW_LOADED && Dev->HardCycled,
      "the firmware reload (step 6) runs only after the cycle: HwState %s (want FW_LOADED), As0Enabled %u (want 0: AS0 re-enabled "
      "by the reload), HardCycled %u (want 1 until the next FW_START)", GpuStateName(Dev->HwState), Dev->Mmu.As0Enabled, Dev->HardCycled);
  } else {
    KCHECK(idleReq > pulse && release > idleReq && anyPwr < 0 && autoBoot < 0 && Dev->HwState == RK3588GPU_HW_BROKEN,
      "GPU bus idle not granted after the pulse: request #%ld withdrawn #%ld, power gate writes #%ld (want none), "
      "MCU_CONTROL = AUTO #%ld (want none), HwState %s (want BROKEN)", idleReq, release, anyPwr, autoBoot,
      GpuStateName(Dev->HwState));
    KCHECK(KmdLogFind(mark, "{PMU 0x118 BUS_IDLE_ACK0 bit0 (GPU), expected 1 / actual 0}") != NULL &&
           KmdLogFind(mark, "reset: firmware reload failed") == NULL &&
           HrGpuGet(MCU_STATUS) == MCU_STATUS_DISABLED && HrGpuGet(GPU_STATUS) == 0u,
      "the refusal is logged as {object, field, expected / actual}, step 6 is skipped and the GPU core is left stopped "
      "(MCU_STATUS %lu, GPU_STATUS %08lx) for the next start", HrGpuGet(MCU_STATUS), HrGpuGet(GPU_STATUS));
  }

  st = RkgDxgkRestartFromTimeout(Dev);
  KCHECK(st == STATUS_SUCCESS && Eng->State == RKGPU_ENGINE_LOST && HwGateFree(Eng),
    "RestartFromTimeout: status 0x%08lx, State %ld (want LOST %u), HwGate free", st, Eng->State, RKGPU_ENGINE_LOST);
  HrRigDown(Dev);
  KmdCaseEnd();
}

// 测试开关 TdrSoftResetFail（只供测试的软复位失败注入）：软复位本身成功，注入把结论判为超时，走已有的 CRU 硬复位与
// 电源域一段；开关关时同一个"软复位会成功"的现场不脉冲、不断电。现场用 HrRigUp 摆出，再把 g_HrWedged 清掉（这个现场
// 的软复位按模型会完成）；⑥ 的重载在主机上以 STATUS_INVALID_DEVICE_STATE 失败，这里只看④ 走没走。
VOID TestTdrSoftResetFailInjection(BOOLEAN Armed)
{
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  ULONG       mark;
  NTSTATUS    st;

  KmdCaseBegin(Armed ? "tdr-softreset-fail-injected" : "tdr-softreset-fail-off");
  Dev = HrRigUp(TRUE, FALSE, RK3588GPU_HW_FW_RUNNING);
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  g_HrWedged = FALSE;                                // 软复位、L2 与停 MCU 都按模型成功：注入只在结论上做手脚
  Dev->TdrSoftResetFail = Armed ? 1u : 0u;
  kshim_mmio_trace_clear();
  mark = KmdLogMark();
  st = RkgDxgkResetFromTimeout(Dev);

  const ULONG64 Soft66 = CRU_PHYS + CRU_SOFTRST_CON66, Req = PMU1_PHYS + PMU_BUS_IDLE_SFTCON0, Pwr = PMU1_PHYS + PMU_PWR_GATE_SFTCON0;
  LONG pulse = kshim_mmio_find_write(Soft66, 0x10u, 0);
  LONG idleReq = (pulse >= 0) ? HrFindWriteLo(Req, PMU_GPU_BIT, PMU_GPU_BIT, (ULONG)pulse) : -1;
  LONG off = (idleReq >= 0) ? HrFindWriteLo(Pwr, PMU_GPU_BIT, PMU_GPU_BIT, (ULONG)idleReq) : -1;
  LONG on = (off >= 0) ? HrFindWriteLo(Pwr, 0u, PMU_GPU_BIT, (ULONG)off + 1u) : -1;
  LONG coh = (on >= 0) ? kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_COHERENCY_PROTOCOL, 0, (ULONG)on) : -1;
  LONG l2on = (on >= 0) ? kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_L2_PWRON, 1u, (ULONG)on) : -1;
  LONG soft = (on >= 0) ? HrFindWriteLo(GPU_MMIO_PHYS + GPU_CMD, GPU_SOFT_RESET, 0xFFFFFFFFu, (ULONG)on) : -1;
  LONG anyPwr = kshim_mmio_find_write(Pwr, 0, 0);
  LONG autoBoot = HrFindWriteLo(GPU_MMIO_PHYS + MCU_CONTROL, MCU_CONTROL_AUTO, 0xFFFFFFFFu, 0);

  if (Armed) {
    KCHECK(st == STATUS_SUCCESS && Eng->Tdr.HardReset == 1 && g_HrPulses == 1 && Eng->Tdr.Failed &&
           KmdLogFind(mark, "reset: fault injection TdrSoftResetFail 1") != NULL &&
           KmdLogFind(mark, "the soft reset completed, reported as timed out on purpose") != NULL,
      "ResetFromTimeout with TdrSoftResetFail 1: status 0x%08lx, hard reset %lu (want 1), SRST_GPU pulses %lu (want exactly 1), "
      "Tdr.Failed %u (want 1: no firmware on the host), injection line %s",
      st, Eng->Tdr.HardReset, g_HrPulses, Eng->Tdr.Failed,
      KmdLogFind(mark, "reset: fault injection TdrSoftResetFail 1") ? "written" : "missing");
    KCHECK(pulse >= 0 && idleReq > pulse && off > idleReq && on > off && soft > on && coh > on && l2on > coh,
      "after the injected timeout: pulse #%ld -> bus idle request #%ld -> power off #%ld -> power on #%ld, then soft reset #%ld, "
      "COHERENCY_PROTOCOL #%ld before L2_PWRON #%ld", pulse, idleReq, off, on, soft, coh, l2on);
    KCHECK(Dev->HardCycled && !Dev->Mmu.As0Enabled && Dev->HwState == RK3588GPU_HW_FW_LOADED,
      "the power-domain cycle ran before the firmware reload: HardCycled %u (want 1), As0Enabled %u (want 0), HwState %s (want "
      "FW_LOADED)", Dev->HardCycled, Dev->Mmu.As0Enabled, GpuStateName(Dev->HwState));
  } else {
    KCHECK(st == STATUS_SUCCESS && Eng->Tdr.HardReset == 0 && g_HrPulses == 0 && Eng->Tdr.Failed &&
           KmdLogFind(mark, "fault injection TdrSoftResetFail") == NULL,
      "ResetFromTimeout with TdrSoftResetFail 0: status 0x%08lx, hard reset %lu (want 0), SRST_GPU pulses %lu (want 0), "
      "Tdr.Failed %u (want 1: no firmware on the host), injection line %s (want none)", st, Eng->Tdr.HardReset, g_HrPulses,
      Eng->Tdr.Failed, KmdLogFind(mark, "fault injection TdrSoftResetFail") ? "written" : "not written");
    KCHECK(anyPwr < 0 && autoBoot < 0 && Dev->HwState == RK3588GPU_HW_FW_LOADED,
      "switch off: no power-gate write #%ld, MCU_CONTROL = AUTO #%ld (want none), HwState %s (want FW_LOADED; the soft reset "
      "success alone does not pulse the reset line)", anyPwr, autoBoot, GpuStateName(Dev->HwState));
  }

  st = RkgDxgkRestartFromTimeout(Dev);
  KCHECK(st == STATUS_SUCCESS && Eng->State == RKGPU_ENGINE_LOST && HwGateFree(Eng),
    "RestartFromTimeout: status 0x%08lx, State %ld (want LOST %u), HwGate free", st, Eng->State, RKGPU_ENGINE_LOST);
  HrRigDown(Dev);
  KmdCaseEnd();
}

// 注入的范围：只对整卡 TDR 生效（ResetFromTimeout 在调 RkgResetSteps 之前置 Tdr.Active）。硬件调度的引擎自复位
// （ResetHwEngine）也传 HardRetry = TRUE，但它不置 Tdr.Active：同一个现场直接调 RkgResetSteps 时软复位成功，不注入、
// 不脉冲复位线、不断电源域。
VOID TestTdrSoftResetFailNotTdr(VOID)
{
  KmdCaseBegin("tdr-softreset-fail-not-tdr");
  PGPU_DEVICE Dev = HrRigUp(TRUE, FALSE, RK3588GPU_HW_FW_RUNNING);
  PRKG_ENGINE Eng = RkgEng(Dev);
  ULONG       mark;
  ULONG       stage = 0;
  ULONG       hard = 0;
  BOOLEAN     failed = FALSE;
  BOOLEAN     lost;

  EngineReady(Eng);
  g_HrWedged = FALSE;
  Dev->TdrSoftResetFail = 1;                         // 开关开着，但这不是整卡 TDR
  InterlockedExchange(&Eng->Tdr.Active, 0);
  kshim_mmio_trace_clear();
  mark = KmdLogMark();
  lost = RkgResetSteps(Eng, RKGPU_RESET_TDR, FALSE, TRUE, &stage, &hard, &failed);
  const ULONG64 Pwr = PMU1_PHYS + PMU_PWR_GATE_SFTCON0;
  LONG anyPwr = kshim_mmio_find_write(Pwr, 0, 0);
  LONG autoBoot = HrFindWriteLo(GPU_MMIO_PHYS + MCU_CONTROL, MCU_CONTROL_AUTO, 0xFFFFFFFFu, 0);
  KCHECK(lost && failed && hard == 0 && g_HrPulses == 0 && anyPwr < 0 && autoBoot < 0 &&
         KmdLogFind(mark, "fault injection TdrSoftResetFail") == NULL &&
         Dev->HwState == RK3588GPU_HW_FW_LOADED,
    "RkgResetSteps(HardRetry) outside an adapter TDR with TdrSoftResetFail 1: lost %u, failed %u (want both 1: no firmware "
    "on the host), hard reset %lu (want 0), SRST_GPU pulses %lu (want 0), power-gate write #%ld (want none), MCU_CONTROL = "
    "AUTO #%ld (want none), injection line %s (want none), HwState %s (want FW_LOADED)", lost, failed, hard, g_HrPulses, anyPwr,
    autoBoot, KmdLogFind(mark, "fault injection TdrSoftResetFail") ? "written" : "not written", GpuStateName(Dev->HwState));
  HrRigDown(Dev);
  KmdCaseEnd();
}

// 测试开关 TdrSoftResetFail 的第二个值（2）：CSG 挂起确认永远不来（group.c 的 RkgSuspAckDropArmed）。固件已经确认
// （req 与 ack 的 CSG 状态位相同）时把结论当成没确认：不解绑、不收尾，请求到上限（中途抢占的 900000 us）后按 ESCALATE
// 升级成终止——先写 RkgCsgSuspStuckNoteLocked 的现场（停设备时那一类现场），再杀组。那个现场是停设备时抢占
// 刚从包中途恢复的组，本用例用同一笔抢占请求（origin 08）代为摆出。
// 开关为 0（缺省）与 1（只注入 TDR 的软复位失败）时同一个现场照常确认离槽：缺省路径不变，也没有注入行与 stuck 行。
VOID TestSuspAckDrop(ULONG Switch)
{
  KmdCaseBegin((Switch >= 2u) ? "susp-ack-drop-injected" : Switch != 0 ? "susp-ack-drop-softreset-only" : "susp-ack-drop-off");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  // 与 group.c 的组分配布局一致，由本用例持有组和槽引用（RKG_GX 指向 Storage.TilerOom）。
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage = {0};
  RKG_GROUP *G = &Storage.Group;
  RKG_VM     Vm = {0};
  ULONG      Mark;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, FinishHangDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->TdrSoftResetFail = Switch;                    // GpuReadTdrSoftResetFailSwitch 读过参数键之后的样子

  Vm.Eng = Eng;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 4105;
  G->Ref = 2;
  G->Slot = 7;
  G->State = RKG_GROUP_ACTIVE;
  InitializeListHead(&G->HeldList);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);

  // 槽 7 上一次中途抢占的 SUSPEND 已发出，固件确认了（两边都是 SUSPEND；CS 上没有故障、没有在途作业）。
  CsgIn.Req = 0x30000000u | CSF_CSG_STATE_SUSPEND;
  CsgOut.Ack = CsgIn.Req;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[7].In = &CsgIn;
  Eng->Slots[7].Out = &CsgOut;
  Eng->Slots[7].Group = G;
  Eng->Slots[7].Susp.Origin = RKG_SUSP_PREEMPT;
  Eng->Slots[7].Susp.SentAt = GpuNow100ns();
  Eng->PreemptWaiting = TRUE;
  Eng->PreemptWaitFenceId = 1;
  Eng->PreemptSuspWaits = 1;
  Dev->LastCompletedFenceId = 5329;
  Dev->LastSubmittedFenceId = 5329;                  // 没有在途提交：升级不扣报，WaitForTdr 为假

  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);

  if (Switch >= 2u) {
    KCHECK(G->State == RKG_GROUP_ACTIVE && G->Slot == 7 && Eng->Slots[7].Susp.Origin == RKG_SUSP_PREEMPT &&
           KmdLogFind(Mark, "sched: fault injection TdrSoftResetFail 2") != NULL &&
           KmdLogFind(Mark, "escalated to terminate") == NULL,
      "TdrSoftResetFail 2 with an acked SUSPEND: still on the slot (state %lu, slot %ld), the request is kept (origin %02lx), "
      "injection line %s, escalation %s (want none at once)", G->State, G->Slot, Eng->Slots[7].Susp.Origin,
      KmdLogFind(Mark, "sched: fault injection TdrSoftResetFail 2") ? "written" : "missing",
      KmdLogFind(Mark, "escalated to terminate") ? "written" : "not written");
    kshim_clock_advance_us(RKG_PREEMPT_ANSWER_LIMIT_US + 1u);
    Mark = KmdLogMark();
    RkgHwGateShared(Eng);
    RkgLockAcquire(&Eng->SchedLock);
    (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && G->Timedout &&
           KmdLogFind(Mark, "suspend request not acked") != NULL &&
           KmdLogFind(Mark, "suspend stuck (group 4105") != NULL,
      "past the limit the dropped ack escalates to TERMINATE: group %lu state %lu, slot %ld, Timedout %u, escalation line %s, "
      "stuck-note line %s", G->Handle, G->State, G->Slot, G->Timedout,
      KmdLogFind(Mark, "suspend request not acked") ? "written" : "missing",
      KmdLogFind(Mark, "suspend stuck (group 4105") ? "written" : "missing");

    // 一次设备启动只丢一次确认（Dev->TdrSoftResetFailUsed）：另一个槽上同一笔已确认的请求照常离槽，没有第二行注入。
    // 循环蓝屏就是每一次抢占都丢确认、系统 60 s 里的 5 次超时恢复被用光造成的。
    {
      struct {
        RKG_GROUP Group;
        RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
        ULONG     TilerOom;
      } Storage2 = {0};
      RKG_GROUP     *G2 = &Storage2.Group;
      RKG_VM         Vm2 = {0};
      CSF_CSG_INPUT  CsgIn2 = {0};
      CSF_CSG_OUTPUT CsgOut2 = {0};

      Vm2.Eng = Eng;
      G2->Eng = Eng;
      G2->Vm = &Vm2;
      G2->Wddm = TRUE;
      G2->Handle = 4106;
      G2->Ref = 2;
      G2->Slot = 6;
      G2->State = RKG_GROUP_ACTIVE;
      InitializeListHead(&G2->HeldList);
      InsertTailList(&Eng->WddmGroups, &G2->WddmLink);
      CsgIn2.Req = 0x30000000u | CSF_CSG_STATE_SUSPEND;
      CsgOut2.Ack = CsgIn2.Req;
      Eng->CsgSlotsUsed = 2;
      Eng->Slots[6].In = &CsgIn2;
      Eng->Slots[6].Out = &CsgOut2;
      Eng->Slots[6].Group = G2;
      Eng->Slots[6].Susp.Origin = RKG_SUSP_PREEMPT;
      Eng->Slots[6].Susp.SentAt = GpuNow100ns();
      Mark = KmdLogMark();
      RkgHwGateShared(Eng);
      RkgLockAcquire(&Eng->SchedLock);
      (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
      RkgLockRelease(&Eng->SchedLock);
      RkgHwGateRelease(Eng);
      KCHECK(G2->State == RKG_GROUP_SUSPENDED && G2->Slot < 0 &&
             KmdLogFind(Mark, "sched: group 4106 suspended: CSG 6") != NULL &&
             KmdLogFind(Mark, "fault injection TdrSoftResetFail") == NULL,
        "the next acked SUSPEND of the same device start leaves the slot as before: group 4106 state %lu, slot %ld, "
        "suspended line %s, injection line %s (want none: one drop per device start)",
        G2->State, G2->Slot, KmdLogFind(Mark, "sched: group 4106 suspended: CSG 6") ? "written" : "missing",
        KmdLogFind(Mark, "fault injection TdrSoftResetFail") ? "written" : "not written");
      RemoveEntryList(&G2->WddmLink);
    }
  } else {
    KCHECK(G->State == RKG_GROUP_SUSPENDED && G->Slot < 0 &&
           KmdLogFind(Mark, "sched: group 4105 suspended: CSG 7") != NULL &&
           KmdLogFind(Mark, "fault injection TdrSoftResetFail") == NULL &&
           KmdLogFind(Mark, "suspend stuck") == NULL && KmdLogFind(Mark, "suspend request not acked") == NULL,
      "switch %lu: the same acked SUSPEND leaves the slot as before (state %lu, slot %ld), suspended line %s, injection line "
      "%s (want none), stuck line %s (want none)", Switch, G->State, G->Slot,
      KmdLogFind(Mark, "sched: group 4105 suspended: CSG 7") ? "written" : "missing",
      KmdLogFind(Mark, "fault injection TdrSoftResetFail") ? "written" : "not written",
      KmdLogFind(Mark, "suspend stuck") ? "written" : "not written");
  }
  KCHECK(RkgTdrSoftResetFailArmed(Dev) == ((Switch != 0) ? TRUE : FALSE),
    "the switch also arms the TDR soft-reset failure for value %lu: armed %u (value 1 and 2 arm it, 0 does not)", Switch,
    RkgTdrSoftResetFailArmed(Dev));

  RemoveEntryList(&G->WddmLink);
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->TdrSoftResetFail = 0;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 开关 StartLeftoverHardReset 写成 0 时（缺省是 1，维护者 2026-12-07 批准；读法的用例在 test_kmd_reg.c）回到改缺省之前的行为：
// 残留状态软复位超时即 BROKEN，不碰复位线、不发总线空闲请求、不断电源域，'E' 行末尾写明开关为 0。复位线模型设成
// "一脉冲就清"：真有脉冲时核对会通过，借此确认确实没有脉冲。
VOID TestLeftoverSwitchOff(VOID)
{
  KmdCaseBegin("start-leftover-switch-off");
  PGPU_DEVICE Dev = HrRigUp(TRUE, FALSE, RK3588GPU_HW_ON);
  ULONG ByIrq = 0;
  Dev->StartLeftoverHardReset = 0;                   // GpuReadStartLeftoverSwitch 读到参数键里的 0 之后的样子
  Dev->LeftoverOn = TRUE;
  kshim_mmio_trace_clear();
  ULONG mark = KmdLogMark();
  NTSTATUS rst = GpuGpuReset(Dev, GPU_SOFT_RESET, GPU_TIMEOUT_RESET_MS, TRUE, &ByIrq);
  RkgLockAcquire(&Dev->CtlLock);                     // 同 device.c 的 GpuHwUpLocked：持 CtlLock 调
  NTSTATUS st = GpuLeftoverCheckLocked(Dev, rst);
  RkgLockRelease(&Dev->CtlLock);
  LONG anyCru = kshim_mmio_find_write(CRU_PHYS + CRU_SOFTRST_CON66, 0, 0);
  LONG idleReq = kshim_mmio_find_write(PMU1_PHYS + PMU_BUS_IDLE_SFTCON0, 0, 0);
  LONG anyPwr = kshim_mmio_find_write(PMU1_PHYS + PMU_PWR_GATE_SFTCON0, 0, 0);

  KCHECK(rst == STATUS_IO_TIMEOUT && st == STATUS_DEVICE_HARDWARE_ERROR && Dev->HwState == RK3588GPU_HW_BROKEN &&
         g_HrPulses == 0 && anyCru < 0 && idleReq < 0 && anyPwr < 0 && !Dev->LeftoverHardReset && !Dev->LeftoverCycled &&
         !Dev->LeftoverRecovered,
    "switch 0, soft reset timed out (0x%08lx): status 0x%08lx (want 0xc0000483), HwState %s (want BROKEN), SRST_GPU pulses %lu "
    "and CRU writes #%ld (want none), bus idle request #%ld and power gate writes #%ld (want none)", rst, st,
    GpuStateName(Dev->HwState), g_HrPulses, anyCru, idleReq, anyPwr);
  KCHECK(KmdLogFind(mark, "start device: leftover GPU state not cleared: MCU_NOT_DISABLED, soft reset timed out (MCU_STATUS 1, "
                          "GPU_STATUS 00000001): no hard reset and no power-off, reboot required (StartLeftoverHardReset 0: "
                          "the hard reset at start is switched off)") != NULL &&
         KmdLogFind(mark, "pulsing a CRU SRST_GPU") == NULL,
    "the refusal names the switch: {StartLeftoverHardReset, expected 1 for a hard reset / actual 0}");
  HrRigDown(Dev);
  KmdCaseEnd();
}

// 开关 StartLeftoverHardReset 为 1 时：StartDevice 遇到上一个适配器上下文留下的 MCU 停不下、软复位超时
// （开发板实测装包三次的现场）：补一次 CRU 硬复位，一次为限，再决定是否进 BROKEN。PulseClears 为真时复位线清掉了挂死：
// 核对通过，电源域循环一次，回成功；为假时复位之后仍停不下：只脉冲一次，不断电，进 BROKEN。调用点照 device.c 的
// GpuHwUpLocked：上电、停 MCU 之后的软复位超时，交 GpuLeftoverCheckLocked。
VOID TestLeftoverHardReset(BOOLEAN PulseClears)
{
  KmdCaseBegin(PulseClears ? "start-leftover-hard-reset" : "start-leftover-hard-reset-fails");
  PGPU_DEVICE Dev = HrRigUp(PulseClears, FALSE, RK3588GPU_HW_ON);
  ULONG ByIrq = 0;
  Dev->StartLeftoverHardReset = 1;                   // GpuReadStartLeftoverSwitch 读到参数键里的 1 之后的样子
  Dev->LeftoverOn = TRUE;
  kshim_mmio_trace_clear();
  ULONG mark = KmdLogMark();
  NTSTATUS rst = GpuGpuReset(Dev, GPU_SOFT_RESET, GPU_TIMEOUT_RESET_MS, TRUE, &ByIrq);
  RkgLockAcquire(&Dev->CtlLock);                     // 同 device.c 的 GpuHwUpLocked：持 CtlLock 调
  NTSTATUS st = GpuLeftoverCheckLocked(Dev, rst);
  RkgLockRelease(&Dev->CtlLock);
  LONG pulse = kshim_mmio_find_write(CRU_PHYS + CRU_SOFTRST_CON66, 0x10u, 0);
  LONG off = HrFindWriteLo(PMU1_PHYS + PMU_PWR_GATE_SFTCON0, PMU_GPU_BIT, PMU_GPU_BIT, 0);

  KCHECK(rst == STATUS_IO_TIMEOUT && g_HrPulses == 1 && Dev->LeftoverHardReset &&
         KmdLogFind(mark, "start device: leftover GPU state not cleared: MCU_NOT_DISABLED, soft reset timed out (MCU_STATUS 1, "
                          "GPU_STATUS 00000001): pulsing a CRU SRST_GPU hard reset and retrying once") != NULL,
    "the leftover soft reset times out (0x%08lx): one CRU hard reset is tried (pulses %lu, want 1; LeftoverHardReset %u)",
    rst, g_HrPulses, Dev->LeftoverHardReset);
  KCHECK(g_HrOffAccess == 0, "no GPU register read or write while the GPU power domain is off: %lu access(es)", g_HrOffAccess);
  if (PulseClears) {
    KCHECK(st == STATUS_SUCCESS && Dev->LeftoverRecovered && Dev->LeftoverCycled && Dev->HwState == RK3588GPU_HW_ON &&
           Dev->HwOn && off > pulse && HrGpuGet(GPU_L2_READY) == 1u &&
           KmdLogFind(mark, "start device: leftover GPU state cleared: CLEAN after the CRU hard reset and the soft reset") != NULL,
      "after the pulse the check passes and the power domain is cycled: status 0x%08lx, Recovered %u Cycled %u, HwState %s "
      "(want ON), power off #%ld after pulse #%ld, L2_READY %lu", st, Dev->LeftoverRecovered, Dev->LeftoverCycled,
      GpuStateName(Dev->HwState), off, pulse, HrGpuGet(GPU_L2_READY));
  } else {
    KCHECK(st == STATUS_DEVICE_HARDWARE_ERROR && Dev->HwState == RK3588GPU_HW_BROKEN && !Dev->LeftoverRecovered && off < 0 &&
           KmdLogFind(mark, "start device: leftover GPU state not cleared after one CRU hard reset: MCU_NOT_DISABLED") != NULL,
      "the pulse does not clear the wedge: status 0x%08lx (want 0xc0000483), HwState %s (want BROKEN), power off #%ld (want "
      "none), one retry only", st, GpuStateName(Dev->HwState), off);
  }
  HrRigDown(Dev);
  KmdCaseEnd();
}

// ---- 10. GPU 电源域断电/上电那一刻两组 vop_mmu 的读数（诊断：hw.c 的 GpuPowerSeqOff /
//      GpuPowerSeqOn 经回调表的 GpuPowerNote → vopmmu.c 的 RkgVopMmuNoteGpuPower，交回记录的版本 2，固件启动失败时的 RkgVopMmuLogPowerOrder） -----
// 开发板实测（DSP-MPO-YUV:caps-rgb 重启 GPU 设备）：停机 6420.9005 s 断 GPU 电源域，6421.3201 s 显示交回
//   才排空组 0 的那笔写缺页（交回前 STATUS 0x32b、IOVA 0、mask 0x0），下一次固件启动起不来。交回记录分不出"断电时组 0 是否
//   带着页错误"，诊断补的就是这一项。电源序列用上一节的 PMU/CRU 模型；vop_mmu 窗口只用数组，按板上读数摆两组 STATUS
//   （组 0 0x32b、PAGE_FAULT_ADDR 0，组 1 0x19），写一笔就记一笔（诊断只读，断电/上电路径上写数必须为 0）。
#define VS_VOP_PAGE    0xFDD97000ull                     // 登记 vop_mmu 窗口所在的那一页（窗口本身 0xFDD97E00/0x200）
#define VS_VOP(g, off) (RKG_VOPMMU_WIN_PHYS + (ULONG64)(g) * RKG_VOPMMU_GROUP_STRIDE + (off))
#define VS_ST_BOARD0   0x0000032Bu                       // 交回前组 0：分页开、页错误进行中、idle、写、bus id 0x0c
#define VS_ST_BOARD1   0x00000019u                       // 交回前组 1：分页开、idle、重放缓冲空
#define VS_TXT_BOARD0  "grp0 0x0000032b (paging 1, idle 1, replay empty 0, fault write 0x00000000 bus 0x0c)"
#define VS_TXT_BOARD1  "grp1 0x00000019 (paging 1, idle 1, replay empty 1, no fault)"
static ULONG g_VsVopWrites;

static BOOLEAN VsVopWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Pa);
  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  g_VsVopWrites++;
  return TRUE;
}

// 轨迹里第一次访问 [Lo, Hi) 的序号（Write 为 2 时读写都算，0 只算读、1 只算写）；没有时回 -1
static LONG VsFindAccess(ULONG64 Lo, ULONG64 Hi, ULONG Write)
{
  ULONG n = kshim_mmio_trace_count();
  for (ULONG i = 0; i < n; i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e->Pa >= Lo && e->Pa < Hi && (Write == 2u || (ULONG)e->Write == Write)) return (LONG)i;
  }
  return -1;
}

VOID TestVopMmuGpuPowerSnapshot(VOID)
{
  KmdCaseBegin("vopmmu-gpu-power-snapshot");
  PGPU_DEVICE Dev = HrRigUp(TRUE, FALSE, RK3588GPU_HW_ON);
  RKG_VOPMMU_SNAP Off;
  RKG_VOPMMU_HANDBACK Hb, Back, Board;
  RKG_VID_MMU_RUN Run;
  RKG_VOPMMU_STOP_RUN Sr;
  UCHAR Store[RKG_VOPMMU_HANDBACK_BYTES];
  const ULONG64 Gate = PMU1_PHYS + PMU_PWR_GATE_SFTCON0, Req = PMU1_PHYS + PMU_BUS_IDLE_SFTCON0;

  g_VsVopWrites = 0;
  (VOID)kshim_mmio_add("vopmmu", VS_VOP_PAGE, 0x1000, NULL, VsVopWrite, NULL);
  kshim_mmio_poke32(VS_VOP(0, RKG_VOPMMU_REG_STATUS), VS_ST_BOARD0);
  kshim_mmio_poke32(VS_VOP(0, RKG_VID_MMU_PAGE_FAULT), 0u);
  kshim_mmio_poke32(VS_VOP(1, RKG_VOPMMU_REG_STATUS), VS_ST_BOARD1);
  RkgVopMmuSetWindow(NULL);                          // 固定地址自映射（_CRS 没有这一块时的做法），落在上面那一页里
  RkgVopMmuCreate();

  // ① 接管探测之前（VOP2 可能没被固件上电）：断电与上电都不碰 vop_mmu 窗口，只写"没有读"
  kshim_mmio_trace_clear();
  ULONG mark = KmdLogMark();
  NTSTATUS st = GpuPowerSeqOff(Dev);
  LONG acc = VsFindAccess(VS_VOP_PAGE, VS_VOP_PAGE + 0x1000, 2u);
  RkgVopMmuGpuOffGet(&Off);
  KCHECK(st == STATUS_SUCCESS && acc < 0 && Off.Have == 1u && Off.Mapped == 0u &&
         KmdLogFind(mark, "vopmmu: at the GPU power-off: not read (no vop_mmu window mapped, or the display had not taken "
                          "VOP2 over)") != NULL,
    "before the takeover probe the power-off reads no vop_mmu register: status 0x%08lx, first vop_mmu access #%ld (want none), "
    "snapshot Have %u Mapped %u (want 1, 0)", st, acc, Off.Have, Off.Mapped);
  st = GpuPowerSeqOn(Dev);
  acc = VsFindAccess(VS_VOP_PAGE, VS_VOP_PAGE + 0x1000, 2u);
  KCHECK(st == STATUS_SUCCESS && acc < 0 && KmdLogFind(mark, "vopmmu: at the GPU power-on: not read") != NULL,
    "before the takeover probe the power-on reads no vop_mmu register either: status 0x%08lx, access #%ld", st, acc);

  // ② 接管探测之后：断电写之前读两组（板上那一刻的组 0 带着写缺页），一笔不写；序列本身不变（读 → 空闲请求 → 断电）
  RkgVopMmuProbe('I', "takeover", 0u, NULL);
  kshim_mmio_trace_clear();
  mark = KmdLogMark();
  st = GpuPowerSeqOff(Dev);
  LONG rd0 = VsFindAccess(VS_VOP(0, RKG_VOPMMU_REG_STATUS), VS_VOP(0, RKG_VOPMMU_REG_STATUS) + 4u, 0u);
  LONG rdFault = VsFindAccess(VS_VOP(0, RKG_VID_MMU_PAGE_FAULT), VS_VOP(0, RKG_VID_MMU_PAGE_FAULT) + 4u, 0u);
  LONG idleReq = HrFindWriteLo(Req, PMU_GPU_BIT, PMU_GPU_BIT, 0);
  LONG off = HrFindWriteLo(Gate, PMU_GPU_BIT, PMU_GPU_BIT, 0);
  RkgVopMmuGpuOffGet(&Off);
  KCHECK(st == STATUS_SUCCESS && rd0 >= 0 && rdFault > rd0 && idleReq > rdFault && off > idleReq && g_VsVopWrites == 0 &&
         VsFindAccess(VS_VOP_PAGE, VS_VOP_PAGE + 0x1000, 1u) < 0,
    "the power-off reads grp0 STATUS #%ld and PAGE_FAULT_ADDR #%ld before the bus idle request #%ld and the power gate #%ld, "
    "and writes no vop_mmu register (%lu write(s))", rd0, rdFault, idleReq, off, g_VsVopWrites);
  KCHECK(Off.Have == 1u && Off.Mapped == 1u && Off.Status[0] == VS_ST_BOARD0 && Off.Status[1] == VS_ST_BOARD1 &&
         Off.FaultIova[0] == 0u && Off.FaultIova[1] == 0u,
    "snapshot at the power-off: Have %u Mapped %u, grp0 0x%08lx iova 0x%08lx, grp1 0x%08lx (want 1, 1, 0x32b, 0, 0x19)",
    Off.Have, Off.Mapped, (ULONG)Off.Status[0], (ULONG)Off.FaultIova[0], (ULONG)Off.Status[1]);
  KCHECK(KmdLogFind(mark, "vopmmu: at the GPU power-off (domain still on, before the power gate): " VS_TXT_BOARD0 ", "
                          VS_TXT_BOARD1 "; fault mask 0x1: a group holds a faulted access while the GPU power domain is "
                          "cut") != NULL,
    "the power-off line decodes 0x32b as {paging 1, idle 1, replay empty 0, fault write at iova 0 by bus 0x0c} and names the cut");

  // ③ GPU 还断着时交回：交回记录带上断电那一刻的读数（排空不在这里演：两组摆成分页已关，计划是 ALREADY_OFF）
  kshim_mmio_poke32(VS_VOP(0, RKG_VOPMMU_REG_STATUS), 0x00000338u);
  kshim_mmio_poke32(VS_VOP(1, RKG_VOPMMU_REG_STATUS), 0x00000018u);
  uint32_t res = RkgVopMmuStop(1u, &Run, &Sr);
  RkgVopMmuHandbackGet(&Hb);
  KCHECK(res == 0u && Sr.Plan.Outcome == RKG_VOPMMU_STOP_ALREADY_OFF && Hb.Have == 1u &&
         Hb.Version == RKG_VOPMMU_HANDBACK_VERSION && Hb.Status[0] == 0x338u && Hb.Status[1] == 0x18u &&
         Hb.GpuOff.Have == 1u && Hb.GpuOff.Mapped == 1u && Hb.GpuOff.Status[0] == VS_ST_BOARD0 &&
         Hb.GpuOff.Status[1] == VS_ST_BOARD1,
    "a handback while the GPU is still cut keeps the power-off reading: stop %u outcome %u, record version %lu, at the "
    "handback 0x%08lx/0x%08lx, at the cut Have %u grp0 0x%08lx grp1 0x%08lx", res, Sr.Plan.Outcome, (ULONG)Hb.Version,
    (ULONG)Hb.Status[0], (ULONG)Hb.Status[1], Hb.GpuOff.Have, (ULONG)Hb.GpuOff.Status[0], (ULONG)Hb.GpuOff.Status[1]);

  // ④ 版本 2 打包、解包逐项相同（64 字节）；升级驱动之前写进易失子键的版本 1（40 字节）照样读得回，断电读数全 0
  memset(Store, 0, sizeof(Store));
  uint32_t n = RkgVopMmuCalcHandbackPack(&Hb, Store, sizeof(Store));
  memset(&Back, 0xA5, sizeof(Back));
  uint32_t ok = RkgVopMmuCalcHandbackUnpack(Store, n, &Back);
  KCHECK(n == 64u && ok == 1u && Back.Version == 2u && Back.Status[0] == 0x338u && Back.GpuOff.Have == 1u &&
         Back.GpuOff.Mapped == 1u && Back.GpuOff.Status[0] == VS_ST_BOARD0 && Back.GpuOff.Status[1] == VS_ST_BOARD1 &&
         Back.GpuOff.FaultIova[0] == 0u && Back.GpuOff.FaultIova[1] == 0u,
    "record version 2: %lu byte(s) (want 64), unpack %lu, version %lu, at the cut Have %u grp0 0x%08lx", n, ok,
    (ULONG)Back.Version, Back.GpuOff.Have, (ULONG)Back.GpuOff.Status[0]);
  Store[4] = 1u;                                     // 版本 1、长度 40：升级之前那一版驱动写的样子
  Store[8] = 40u;
  memset(&Back, 0xA5, sizeof(Back));
  ok = RkgVopMmuCalcHandbackUnpack(Store, 40u, &Back);
  KCHECK(ok == 1u && Back.Version == 1u && Back.Have == 1u && Back.Status[0] == 0x338u && Back.GpuOff.Have == 0u &&
         Back.GpuOff.Mapped == 0u && Back.GpuOff.Status[0] == 0u,
    "a version 1 record of 40 bytes still reads back (unpack %lu, version %lu) with no power-off reading (Have %u)", ok,
    (ULONG)Back.Version, Back.GpuOff.Have);
  Store[4] = 2u;
  Store[8] = 64u;
  KCHECK(RkgVopMmuCalcHandbackWhy(Store, 40u) == RKG_VOPMMU_HB_WHY_SHORT &&
         RkgVopMmuCalcHandbackWhy(Store, 64u) == RKG_VOPMMU_HB_WHY_OK,
    "a version 2 header on a 40-byte value is too short; 64 bytes are a complete record");

  // ⑤ 固件启动失败时的三行，摆板上那一次：交回前 0x32b/0x19、IOVA 0、mask 0x0，断电那一刻同一读数
  Board = Hb;
  Board.ResetMask = 0u;
  Board.Status[0] = VS_ST_BOARD0;
  Board.Status[1] = VS_ST_BOARD1;
  Board.FaultGroup = 0u;
  Board.FaultIova = 0ull;
  mark = KmdLogMark();
  RkgVopMmuLogPowerOrder(&Board, "read back from the device key");
  KCHECK(KmdLogFind(mark, "fw: vop_mmu power order 1/3: last handback (read back from the device key, record version 2, "
                          "force reset mask 0x0): " VS_TXT_BOARD0 ", " VS_TXT_BOARD1) != NULL,
    "line 1/3 tells the iova 0 of the link line apart: grp0 has the page fault bit, a write at iova 0 by bus 0x0c");
  KCHECK(KmdLogFind(mark, "fw: vop_mmu power order 2/3: GPU power domain before that handback: cut, at the cut "
                          VS_TXT_BOARD0 ", " VS_TXT_BOARD1 "; fault mask 0x1: a group held a faulted access across "
                          "the cut") != NULL,
    "line 2/3 says the GPU domain was cut while grp0 held the faulted write");
  KCHECK(KmdLogFind(mark, "fw: vop_mmu power order 3/3: now grp0 0x00000338 (paging 0, idle 1, replay empty 1, no fault), "
                          "grp1 0x00000018 (paging 0, idle 1, replay empty 1, no fault); last GPU power-off in this image: "
                          VS_TXT_BOARD0) != NULL,
    "line 3/3 decodes the live reading and the last power-off of this image");

  // ⑥ 上电之后（例如 BROKEN 时 StartDevice 失败的撤销）再交回：记录不带断电读数，第二行写"开着"
  mark = KmdLogMark();
  st = GpuPowerSeqOn(Dev);
  KCHECK(st == STATUS_SUCCESS && KmdLogFind(mark, "vopmmu: at the GPU power-on (bus idle released): grp0 0x00000338 (paging 0, "
                                                  "idle 1, replay empty 1, no fault), grp1 0x00000018") != NULL,
    "the power-on line reads both groups after P4: status 0x%08lx", st);
  res = RkgVopMmuStop(1u, &Run, &Sr);
  RkgVopMmuHandbackGet(&Hb);
  mark = KmdLogMark();
  RkgVopMmuLogPowerOrder(&Hb, "recorded in this adapter image");
  KCHECK(res == 0u && Hb.Have == 1u && Hb.GpuOff.Have == 0u &&
         KmdLogFind(mark, "fw: vop_mmu power order 2/3: GPU power domain before that handback: on (the driver had not cut it "
                          "between its last power-on and that handback)") != NULL,
    "a handback after the GPU power-on carries no power-off reading (Have %u) and line 2/3 says the domain was on",
    Hb.GpuOff.Have);
  Hb.Version = 1u;
  mark = KmdLogMark();
  RkgVopMmuLogPowerOrder(&Hb, "read back from the device key");
  RkgVopMmuLogPowerOrder(NULL, NULL);
  KCHECK(KmdLogFind(mark, "fw: vop_mmu power order 2/3: GPU power domain before that handback: not recorded (a version 1 "
                          "record has no GPU power-off reading)") != NULL &&
         KmdLogFind(mark, "fw: vop_mmu power order 1/3: no handback record, nothing to decode") != NULL,
    "a version 1 record and no record each say so on their own lines");

  RkgVopMmuDestroy();                                // 解除映射（窗口由 kshim 在用例结束时撤销）
  HrRigDown(Dev);
  KmdCaseEnd();
}

// ---- 10b. hw.c 回调上层的表（irq_sink.h 的 RKG_IRQ_SINKS）：AddDevice 的登记与 hw.c 查表的次序 ------------------------
// hw.c 的单入口 ISR/DPC、BROKEN 与上下电序列只经 Dev->IrqSinks 回调显示、视频、引擎、固件接口与 vop_mmu
//   （docs\kmd\hw-access\interrupts\design.md 的"回调上层的表"）。下面四条核：表的内容与次序；ISR 每个域都调、不短路，
//   两个域的认领合成一个量；DPC 每路先引擎转发（HwRundown 外）再 GLB 应答（HwRundown 内），之后按表的次序调两个域，
//   NotifyDpc 最后；进 BROKEN 时经表停固件接口。记录表的函数只往全局轨迹追加一项（ISR 那两个在 DIRQL 被调：不拿锁、
//   不写日志）。上下电经表的 GpuPowerNote 由上一节 TestVopMmuGpuPowerSnapshot 按日志行证明（那两行只能经表写出）。
C_ASSERT(RKG_IRQ_SINK_DISP == 0u && RKG_IRQ_SINK_VID == 1u && RKG_IRQ_SINK_COUNT == 2u);
C_ASSERT(RK3588GPU_IRQ_JOB == 0u && RK3588GPU_IRQ_MMU == 1u && RK3588GPU_IRQ_GPU == 2u);   // DPC 逐路的次序

enum { IS_DISP_ISR = 1, IS_VID_ISR, IS_DISP_DPC, IS_VID_DPC, IS_LINE, IS_GLB, IS_GLB_STOP, IS_POWER, IS_NOTIFY };
typedef struct { ULONG Code; ULONG Index; ULONG Bits; } IS_EVENT;
#define IS_TRACE_MAX 16u
static IS_EVENT      g_IsTrace[IS_TRACE_MAX];
static volatile LONG g_IsCount;
static BOOLEAN       g_IsDispClaims;                 // 记录表的两个 Isr 的返回值
static BOOLEAN       g_IsVidClaims;

static VOID IsRecord(ULONG Code, ULONG Index, ULONG Bits)
{
  LONG n = InterlockedIncrement(&g_IsCount) - 1;
  if (n >= 0 && (ULONG)n < IS_TRACE_MAX) {
    g_IsTrace[n].Code = Code;
    g_IsTrace[n].Index = Index;
    g_IsTrace[n].Bits = Bits;
  }
}

static VOID IsReset(VOID)
{
  memset(g_IsTrace, 0, sizeof(g_IsTrace));
  InterlockedExchange(&g_IsCount, 0);
}

static BOOLEAN IsRecDispIsr(struct _GPU_DEVICE *Dev) { UNREFERENCED_PARAMETER(Dev); IsRecord(IS_DISP_ISR, 0u, 0u); return g_IsDispClaims; }
static BOOLEAN IsRecVidIsr(struct _GPU_DEVICE *Dev) { UNREFERENCED_PARAMETER(Dev); IsRecord(IS_VID_ISR, 0u, 0u); return g_IsVidClaims; }
static VOID IsRecDispDpc(struct _GPU_DEVICE *Dev) { UNREFERENCED_PARAMETER(Dev); IsRecord(IS_DISP_DPC, 0u, 0u); }
static VOID IsRecVidDpc(struct _GPU_DEVICE *Dev) { UNREFERENCED_PARAMETER(Dev); IsRecord(IS_VID_DPC, 0u, 0u); }
// 返回 TRUE（引擎已接收）：返回 FALSE 时 JOB 路的 CSG 位会多写一行 'W'/'D'，不影响判据
static BOOLEAN IsRecEngineLine(struct _GPU_DEVICE *Dev, ULONG Index, ULONG Bits)
{
  UNREFERENCED_PARAMETER(Dev);
  IsRecord(IS_LINE, Index, Bits);
  return TRUE;
}
static VOID IsRecGlbEvents(struct _GPU_DEVICE *Dev) { UNREFERENCED_PARAMETER(Dev); IsRecord(IS_GLB, 0u, 0u); }
static VOID IsRecGlbStop(struct _GPU_DEVICE *Dev) { UNREFERENCED_PARAMETER(Dev); IsRecord(IS_GLB_STOP, 0u, 0u); }
static VOID IsRecPowerNote(uint32_t On) { IsRecord(IS_POWER, (ULONG)On, 0u); }
static VOID APIENTRY IsRecNotifyDpc(HANDLE DeviceHandle) { UNREFERENCED_PARAMETER(DeviceHandle); IsRecord(IS_NOTIFY, 0u, 0u); }

static const RKG_IRQ_SINKS kIsRecSinks = {
  { { "rec-disp", IsRecDispIsr, IsRecDispDpc },
    { "rec-vid",  IsRecVidIsr,  IsRecVidDpc } },
  IsRecEngineLine,
  IsRecGlbEvents,
  IsRecGlbStop,
  IsRecPowerNote,
};

// 轨迹恰为 Want 的 N 项（码、路号与位都相同）
static BOOLEAN IsTraceIs(const IS_EVENT *Want, ULONG N)
{
  if ((ULONG)g_IsCount != N) {
    return FALSE;
  }
  for (ULONG i = 0; i < N; i++) {
    if (g_IsTrace[i].Code != Want[i].Code || g_IsTrace[i].Index != Want[i].Index || g_IsTrace[i].Bits != Want[i].Bits) {
      return FALSE;
    }
  }
  return TRUE;
}

// 轨迹的文字（失败信息用）：disp-isr,vid-isr,line(0,0x80000001),glb,...
static const char *IsTraceText(VOID)
{
  static const char *Names[] = { "?", "disp-isr", "vid-isr", "disp-dpc", "vid-dpc", "line", "glb", "glb-stop", "power",
                                 "notify" };
  static char Buf[512];
  size_t      Len = 0;
  ULONG       N = (ULONG)g_IsCount;

  Buf[0] = '\0';
  for (ULONG i = 0; i < N && i < IS_TRACE_MAX && Len < sizeof(Buf); i++) {
    const IS_EVENT *E = &g_IsTrace[i];
    const char     *Name = (E->Code < RTL_NUMBER_OF(Names)) ? Names[E->Code] : "?";
    int             W;

    if (E->Code == IS_LINE) {
      W = snprintf(Buf + Len, sizeof(Buf) - Len, "%s%s(%lu,0x%08lx)", i ? "," : "", Name, E->Index, E->Bits);
    } else if (E->Code == IS_POWER) {
      W = snprintf(Buf + Len, sizeof(Buf) - Len, "%s%s(%lu)", i ? "," : "", Name, E->Index);
    } else {
      W = snprintf(Buf + Len, sizeof(Buf) - Len, "%s%s", i ? "," : "", Name);
    }
    if (W < 0) {
      break;
    }
    Len += (size_t)W;
  }
  if (N > IS_TRACE_MAX && Len < sizeof(Buf)) {
    (VOID)snprintf(Buf + Len, sizeof(Buf) - Len, ",... (%lu events)", N);
  }
  return Buf;
}

VOID TestIrqSinkTable(VOID)
{
  KmdCaseBegin("irq sink table: AddDevice registers the domains in priority order");
  PGPU_DEVICE          Dev = KmdDevAdd();
  const RKG_IRQ_SINKS *S = Dev->IrqSinks;

  KCHECK(S != NULL, "AddDevice registered the irq sink table (Dev->IrqSinks is %s)", S != NULL ? "set" : "NULL");
  if (S != NULL) {
    const RKG_IRQ_SINK *D = &S->Domain[RKG_IRQ_SINK_DISP];
    const RKG_IRQ_SINK *V = &S->Domain[RKG_IRQ_SINK_VID];
    BOOLEAN DispOk = (D->Name != NULL && strcmp(D->Name, "disp") == 0 && D->Isr == RkgDispIsr && D->Dpc == RkgDispDpc);
    BOOLEAN VidOk = (V->Name != NULL && strcmp(V->Name, "vid") == 0 && V->Isr == RkgVidIsrAll && V->Dpc == RkgVidDpcAll);

    KCHECK(DispOk && VidOk,
      "Domain[0] is %s (want disp / RkgDispIsr / RkgDispDpc: %u), Domain[1] is %s (want vid / RkgVidIsrAll / RkgVidDpcAll: "
      "%u)", D->Name != NULL ? D->Name : "(null)", (UINT)DispOk, V->Name != NULL ? V->Name : "(null)", (UINT)VidOk);
    KCHECK(S->EngineLine == RkgEngineOnIrq && S->GlbEvents == GpuIfaceGlbEvents && S->GlbStop == GpuIfaceStop &&
           S->GpuPowerNote == RkgVopMmuNoteGpuPower,
      "EngineLine is RkgEngineOnIrq %u, GlbEvents is GpuIfaceGlbEvents %u, GlbStop is GpuIfaceStop %u, GpuPowerNote is "
      "RkgVopMmuNoteGpuPower %u (want all 1)", (UINT)(S->EngineLine == RkgEngineOnIrq),
      (UINT)(S->GlbEvents == GpuIfaceGlbEvents), (UINT)(S->GlbStop == GpuIfaceStop),
      (UINT)(S->GpuPowerNote == RkgVopMmuNoteGpuPower));
  }
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

typedef struct {
  PGPU_DEVICE Dev;
  BOOLEAN     Claimed;
} IS_ISR_CALL;

static VOID IsIsrAtDirql(PVOID P)
{
  IS_ISR_CALL *C = (IS_ISR_CALL *)P;

  C->Claimed = RkgDxgkInterruptRoutine(C->Dev, 0);
}

// GPU 断电（HwOn 为假）时进 hw.c 的 ISR，两个域的认领各摆一种：每组都要两个域按表的次序都被调；有域认领时返回 TRUE、
//   不按"断电时的中断"记账，两个都不认领时返回 FALSE、IsrWhileOff[0] 与 Irq[0].Info.WhileOff 各加 1（MessageNumber 0）
VOID TestIrqSinkIsrOrder(VOID)
{
  KmdCaseBegin("isr calls every domain in table order without short-circuit");
  PGPU_DEVICE           Dev = KmdDevAdd();
  const RKG_IRQ_SINKS  *Saved = Dev->IrqSinks;
  BOOLEAN               SavedOn = Dev->HwOn;
  static const IS_EVENT Want[] = { { IS_DISP_ISR, 0u, 0u }, { IS_VID_ISR, 0u, 0u } };
  static const struct { BOOLEAN Disp; BOOLEAN Vid; BOOLEAN Claimed; const char *What; } Grp[] = {
    { TRUE,  FALSE, TRUE,  "display claims, video does not" },
    { FALSE, TRUE,  TRUE,  "video claims, display does not" },
    { FALSE, FALSE, FALSE, "neither claims" },
  };
  IS_ISR_CALL C;

  Dev->IrqSinks = &kIsRecSinks;
  Dev->HwOn = FALSE;
  for (ULONG g = 0; g < RTL_NUMBER_OF(Grp); g++) {
    LONG  Off0 = Dev->Diag.IsrWhileOff[0];
    ULONG Line0 = (ULONG)Dev->Irq[0].Info.WhileOff;
    LONG  Add = Grp[g].Claimed ? 0 : 1;

    IsReset();
    g_IsDispClaims = Grp[g].Disp;
    g_IsVidClaims = Grp[g].Vid;
    C.Dev = Dev;
    C.Claimed = (BOOLEAN)!Grp[g].Claimed;
    kshim_run_at_irql(KSHIM_DIRQL, IsIsrAtDirql, &C);
    KCHECK(C.Claimed == Grp[g].Claimed && IsTraceIs(Want, RTL_NUMBER_OF(Want)) &&
           Dev->Diag.IsrWhileOff[0] == Off0 + Add && (ULONG)Dev->Irq[0].Info.WhileOff == Line0 + (ULONG)Add,
      "%s: isr returned %u (want %u), trace %s (want disp-isr,vid-isr), IsrWhileOff[0] %ld -> %ld and "
      "Irq[0].WhileOff %lu -> %lu (want +%ld)", Grp[g].What, (UINT)C.Claimed, (UINT)Grp[g].Claimed, IsTraceText(), Off0,
      Dev->Diag.IsrWhileOff[0], Line0, (ULONG)Dev->Irq[0].Info.WhileOff, Add);
  }
  Dev->IrqSinks = Saved;
  Dev->HwOn = SavedOn;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID IsDpcAtDispatch(PVOID P)
{
  RkgDxgkDpcRoutine((PGPU_DEVICE)P);
}

// 三路都摆不读寄存器的位：JOB 的 GLOBAL_IF 与一个 CSG 位、MMU 的命令完成位（不在 MMU_INT_FAULT_MASK 里，不读 AS
//   寄存器）、GPU 的清缓存完成位（不含 GPU_FAULT/PROTM_FAULT）。第 1 组 rundown 取不到（AddDevice 之后即"已收尾"）：
//   引擎转发照样每路一次，GLB 应答不做；第 2 组 rundown 可取：JOB 路的 GLB 应答紧跟在它的引擎转发之后。两组的两个域
//   都按表的次序排在三路之后，NotifyDpc 最后
VOID TestIrqSinkDpcOrder(VOID)
{
  KmdCaseBegin("dpc: engine line before glb ack per line, then domains in table order, notify last");
  PGPU_DEVICE          Dev = KmdDevAdd();
  const RKG_IRQ_SINKS *Saved = Dev->IrqSinks;
  DXGKRNL_INTERFACE    SavedIface = Dev->Iface;
  HANDLE               SavedHandle = Dev->DxgkDeviceHandle;
  const ULONG          JobBits = JOB_INT_GLOBAL_IF | 0x1u;
  const ULONG          MmuBits = 0x00010000u;
  const ULONG          GpuBits = GPU_IRQ_CLEAN_CACHES_COMPLETED;
  const IS_EVENT       WantOff[] = {
    { IS_LINE, RK3588GPU_IRQ_JOB, JobBits }, { IS_LINE, RK3588GPU_IRQ_MMU, MmuBits },
    { IS_LINE, RK3588GPU_IRQ_GPU, GpuBits }, { IS_DISP_DPC, 0u, 0u }, { IS_VID_DPC, 0u, 0u }, { IS_NOTIFY, 0u, 0u },
  };
  const IS_EVENT       WantOn[] = {
    { IS_LINE, RK3588GPU_IRQ_JOB, JobBits }, { IS_GLB, 0u, 0u }, { IS_LINE, RK3588GPU_IRQ_MMU, MmuBits },
    { IS_LINE, RK3588GPU_IRQ_GPU, GpuBits }, { IS_DISP_DPC, 0u, 0u }, { IS_VID_DPC, 0u, 0u }, { IS_NOTIFY, 0u, 0u },
  };

  KCHECK((MmuBits & MMU_INT_FAULT_MASK) == 0u && (GpuBits & (GPU_IRQ_FAULT | GPU_IRQ_PROTM_FAULT)) == 0u,
    "precondition: the staged bits read no fault register (mmu 0x%08lx, gpu 0x%08lx)", MmuBits, GpuBits);
  Dev->IrqSinks = &kIsRecSinks;
  KmdIfaceInstall(Dev);
  Dev->Iface.DxgkCbNotifyDpc = IsRecNotifyDpc;       // KmdIfaceInstall 不装它
  for (ULONG g = 0; g < 2u; g++) {
    const IS_EVENT *Want = g ? WantOn : WantOff;
    ULONG           N = g ? RTL_NUMBER_OF(WantOn) : RTL_NUMBER_OF(WantOff);

    if (g == 1u) {
      ExReInitializeRundownProtection(&Dev->HwRundown);   // 同 GpuSetHwOn(TRUE) 的第一步：rundown 可取
    }
    IsReset();
    Dev->Irq[RK3588GPU_IRQ_JOB].Pending = JobBits;
    Dev->Irq[RK3588GPU_IRQ_MMU].Pending = MmuBits;
    Dev->Irq[RK3588GPU_IRQ_GPU].Pending = GpuBits;
    Dev->Irq[RK3588GPU_IRQ_JOB].Seen = 0u;
    Dev->Irq[RK3588GPU_IRQ_MMU].Seen = 0u;
    Dev->Irq[RK3588GPU_IRQ_GPU].Seen = 0u;
    kshim_run_at_irql(DISPATCH_LEVEL, IsDpcAtDispatch, Dev);
    KCHECK(IsTraceIs(Want, N),
      "rundown %s: trace %s (want line(0,0x%08lx),%sline(1,0x%08lx),line(2,0x%08lx),disp-dpc,vid-dpc,notify)",
      g ? "acquirable" : "run down", IsTraceText(), JobBits, g ? "glb," : "", MmuBits, GpuBits);
    KCHECK(Dev->Irq[RK3588GPU_IRQ_JOB].Pending == 0u && Dev->Irq[RK3588GPU_IRQ_MMU].Pending == 0u &&
           Dev->Irq[RK3588GPU_IRQ_GPU].Pending == 0u && Dev->Irq[RK3588GPU_IRQ_JOB].Seen == JobBits &&
           Dev->Irq[RK3588GPU_IRQ_MMU].Seen == MmuBits && Dev->Irq[RK3588GPU_IRQ_GPU].Seen == GpuBits,
      "rundown %s: pending job/mmu/gpu 0x%08lx/0x%08lx/0x%08lx (want 0), seen 0x%08lx/0x%08lx/0x%08lx",
      g ? "acquirable" : "run down", Dev->Irq[RK3588GPU_IRQ_JOB].Pending, Dev->Irq[RK3588GPU_IRQ_MMU].Pending,
      Dev->Irq[RK3588GPU_IRQ_GPU].Pending, Dev->Irq[RK3588GPU_IRQ_JOB].Seen, Dev->Irq[RK3588GPU_IRQ_MMU].Seen,
      Dev->Irq[RK3588GPU_IRQ_GPU].Seen);
  }
  ExWaitForRundownProtectionRelease(&Dev->HwRundown);   // 回到 AddDevice 之后的"已收尾"
  KeClearEvent(&Dev->IrqEvent);
  Dev->Iface = SavedIface;
  Dev->DxgkDeviceHandle = SavedHandle;
  Dev->IrqSinks = Saved;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 进 BROKEN（HwOn 为假：不碰寄存器）：经表的 GlbStop 停固件接口恰一次，HwState 记 BROKEN
VOID TestIrqSinkBrokenStop(VOID)
{
  KmdCaseBegin("entering BROKEN tells the glb sink to stop");
  PGPU_DEVICE           Dev = KmdDevAdd();
  const RKG_IRQ_SINKS  *Saved = Dev->IrqSinks;
  BOOLEAN               SavedOn = Dev->HwOn;
  static const IS_EVENT Want[] = { { IS_GLB_STOP, 0u, 0u } };

  Dev->IrqSinks = &kIsRecSinks;
  Dev->HwOn = FALSE;
  IsReset();
  GpuEnterBroken(Dev, "kshim");
  KCHECK(IsTraceIs(Want, RTL_NUMBER_OF(Want)) && Dev->HwState == RK3588GPU_HW_BROKEN,
    "trace %s (want glb-stop), HwState %s (want BROKEN)", IsTraceText(), GpuStateName(Dev->HwState));
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->IrqSinks = Saved;
  Dev->HwOn = SavedOn;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 11. 整个 GPU（组件 0）运行时电源状态机（gpu_rtpm.c）------------------------------------------------------------
// 核对 GpuRtpm 缺省（0）与模式 2 初始化、200 ms 空闲计时器的布置/取消/到期排工作项、活跃引用与单引擎复位等待对 F1 的拒绝、
// 与整卡复位（Tdr.Active 拒绝 F1 / 推迟 F0、RkgGpuRtpmTdrInF1、复位后 Kick 唤醒回 F0）以及与停止设备（RkgGpuRtpmSuspend、
// RkgGpuRtpmResume、RkgGpuRtpmStopComplete、RkgGpuRtpmFree）的交错。
static DRIVER_OBJECT g_GpuRtpmDrv;
static volatile LONG g_GpuRtpmCompleteCalls;
static UINT          g_GpuRtpmLastComp;

static PGPU_DEVICE   g_GpuRtpmCbDev;     // 完成回调里核持锁的设备（NULL = 不核）

// "放锁之后才回调"：组件 0 的完成回调运行时当前线程不得持有任何一把驱动锁（hub 的去重锁、CtlLock、视频与组件 0 的
//   运行时电源自旋锁；显示的三把锁在 test_kmd_disp.c 核）。持有时写出是哪一把
static VOID GpuRtpmCbNoLockHeld(UINT ComponentIndex)
{
  PGPU_DEVICE Dev = g_GpuRtpmCbDev;
  PCSTR       Held = NULL;

  if (Dev == NULL) {
    return;
  }
  if (kshim_lock_held_by_current(&Dev->RtpmHub.Lock)) {
    Held = "RtpmHub.Lock";
  } else if (kshim_lock_held_by_current(&Dev->CtlLock)) {
    Held = "CtlLock";
  } else if (kshim_lock_held_by_current(&Dev->Vid->RtpmLock)) {
    Held = "Vid.RtpmLock";
  } else if (kshim_lock_held_by_current(&Dev->GpuRtpmK.Lock)) {
    Held = "GpuRtpmK.Lock";
  }
  KCHECK(Held == NULL, "component 0 completion callback (component %u) runs with no driver lock held: %s held",
         ComponentIndex, (Held != NULL) ? Held : "none");
}

static VOID APIENTRY CALLBACK FakeGpuCompleteFState(IN_CONST_HANDLE hAdapter, UINT ComponentIndex)
{
  UNREFERENCED_PARAMETER(hAdapter);
  GpuRtpmCbNoLockHeld(ComponentIndex);
  g_GpuRtpmLastComp = ComponentIndex;
  InterlockedIncrement(&g_GpuRtpmCompleteCalls);
}

VOID TestGpuRtpmStateMachine(VOID)
{
  PGPU_DEVICE    Dev;
  PRKG_ENGINE    Eng;
  UNICODE_STRING SvcPath;
  PDRIVER_OBJECT SavedDrv;
  ULONG          Mark;
  NTSTATUS       St;
  static const WCHAR kSvcPath[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";

  KmdCaseBegin("gpu-rtpm-state-machine");
  memset(&g_GpuRtpmDrv, 0, sizeof(g_GpuRtpmDrv));
  RtlInitUnicodeString(&SvcPath, kSvcPath);
  GpuLogInit(&g_GpuRtpmDrv, &SvcPath);
  g_GpuRtpmCompleteCalls = 0;
  g_GpuRtpmLastComp = 0xFFFFFFFFu;

  SavedDrv = RkgDriverObject();
  RkgSetDriverObject(&g_GpuRtpmDrv);
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Iface.DxgkCbCompleteFStateTransition = FakeGpuCompleteFState;
  g_GpuRtpmCbDev = Dev;

  // 1. 缺省状态（注册表无 GpuRtpm）：模式 0，不分配工作项、不布置空闲计时器
  KmdRegEnable(TRUE);
  RkgGpuRtpmSwitchRead(Dev);
  RkgGpuRtpmInit(Dev);
  KCHECK(Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_OFF && Dev->GpuRtpmK.Work == NULL && Dev->GpuRtpm.IdleArmed == 0,
         "default absent GpuRtpm -> mode 0: mode %u, work %p, idleArmed %ld",
         Dev->GpuRtpm.Mode, (PVOID)Dev->GpuRtpmK.Work, Dev->GpuRtpm.IdleArmed);

  // 2. GpuRtpm = 2：初始化分配工作项并布置 200 ms 空闲计时器，组件从 F0 开始
  KmdRegSetDword(KMD_REG_PARAMETERS, L"GpuRtpm", RKG_GPU_RTPM_MODE_DRIVER);
  RkgGpuRtpmSwitchRead(Dev);
  RkgGpuRtpmInit(Dev);
  KCHECK(Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_DRIVER && Dev->GpuRtpm.RawValue == 2u &&
           Dev->GpuRtpmK.Work != NULL && Dev->GpuRtpmK.IdleInited == 1 && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0 &&
           Dev->GpuRtpm.IdleArmed == 1 && KeReadStateEvent(&Dev->GpuRtpmK.OnF0) != 0,
         "GpuRtpm=2 init: mode %u, raw %u, work %p, idleInited %ld, cur F%u, idleArmed %ld, onF0 %ld",
         Dev->GpuRtpm.Mode, Dev->GpuRtpm.RawValue, (PVOID)Dev->GpuRtpmK.Work, Dev->GpuRtpmK.IdleInited,
         Dev->GpuRtpm.Cur, Dev->GpuRtpm.IdleArmed, KeReadStateEvent(&Dev->GpuRtpmK.OnF0));

  // 3. 空闲计时器的取消、再布置、到期排工作项，以及 HwResetAwait 期间按忙拒绝 F1
  RkgGpuRtpmIdleCancel(Dev);
  KCHECK(Dev->GpuRtpm.IdleArmed == 0 && Dev->GpuRtpm.WantDown == 0,
         "IdleCancel clears IdleArmed and WantDown: armed %ld, wantDown %ld",
         Dev->GpuRtpm.IdleArmed, Dev->GpuRtpm.WantDown);
  RkgGpuRtpmIdleEdge(Dev);
  KCHECK(Dev->GpuRtpm.IdleArmed == 1, "IdleEdge re-arms idle timer: armed %ld", Dev->GpuRtpm.IdleArmed);
  kshim_clock_advance_us(250000);
  (VOID)kshim_dpc_run_all();
  KCHECK(Dev->GpuRtpm.IdleArmed == 0 && Dev->GpuRtpm.WantDown == 1 && Dev->GpuRtpm.Queued == 1 &&
           kshim_work_pending() == 1,
         "idle timer expiry queues switch work: armed %ld, wantDown %ld, queued %ld, pending %lu",
         Dev->GpuRtpm.IdleArmed, Dev->GpuRtpm.WantDown, Dev->GpuRtpm.Queued, kshim_work_pending());

  RkgGpuRtpmHwResetAwait(Dev);
  (VOID)kshim_work_run_all();
  KCHECK(Dev->GpuRtpm.HwResetWait == 1 && Dev->GpuRtpm.HwResetWaits == 1 &&
           Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_BUSY] == 1u && Dev->GpuRtpm.WantDown == 0 &&
           Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0,
         "HwResetAwait causes F0->F1 to refuse as busy: resetWait %ld, refusedBusy %u, wantDown %ld, cur F%u",
         Dev->GpuRtpm.HwResetWait, Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_BUSY], Dev->GpuRtpm.WantDown,
         Dev->GpuRtpm.Cur);
  RkgGpuRtpmIdleEdge(Dev);
  KCHECK(Dev->GpuRtpm.IdleArmed == 0,
         "IdleEdge does not arm while HwResetWait=1: armed %ld", Dev->GpuRtpm.IdleArmed);
  RkgGpuRtpmHwResetDone(Dev);
  RkgGpuRtpmIdleEdge(Dev);
  KCHECK(Dev->GpuRtpm.HwResetWait == 0 && Dev->GpuRtpm.IdleArmed == 1,
         "HwResetDone allows IdleEdge to arm again: resetWait %ld, armed %ld",
         Dev->GpuRtpm.HwResetWait, Dev->GpuRtpm.IdleArmed);

  // 4. 活跃引用拒绝 F1，释放后重新布置空闲计时器
  St = RkgGpuRtpmHwRef(Dev, "unit test");
  KCHECK(St == STATUS_SUCCESS && Dev->GpuRtpm.Refs == 1 && Dev->GpuRtpm.IdleArmed == 0,
         "HwRef in F0 succeeds and cancels idle timer: st 0x%08lx, refs %ld, armed %ld",
         St, Dev->GpuRtpm.Refs, Dev->GpuRtpm.IdleArmed);
  InterlockedExchange(&Dev->GpuRtpm.WantDown, 1);
  RkgGpuRtpmKick(Dev);
  (VOID)kshim_work_run_all();
  KCHECK(Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_REF] == 1u && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0 &&
           Dev->GpuRtpm.WantDown == 0,
         "active ref refuses F0->F1: refusedRef %u, cur F%u, wantDown %ld",
         Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_REF], Dev->GpuRtpm.Cur, Dev->GpuRtpm.WantDown);
  RkgGpuRtpmHwUnref(Dev, "unit test");
  KCHECK(Dev->GpuRtpm.Refs == 0 && Dev->GpuRtpm.IdleArmed == 1,
         "HwUnref clears Refs and re-arms idle timer: refs %ld, armed %ld",
         Dev->GpuRtpm.Refs, Dev->GpuRtpm.IdleArmed);

  // 5. 与整卡复位（TDR）交错：Tdr.Active 拒绝 F1、推迟 F0（保留 WantOn），TdrInF1 不触硬件，复位后 Kick 唤醒回 F0
  RkgGpuRtpmIdleCancel(Dev);
  InterlockedExchange(&Eng->Tdr.Active, 1);
  InterlockedExchange(&Dev->GpuRtpm.WantDown, 1);
  RkgGpuRtpmKick(Dev);
  (VOID)kshim_work_run_all();
  KCHECK(Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_TDR] == 1u && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0 &&
           Dev->GpuRtpm.WantDown == 0,
         "Tdr.Active refuses F0->F1: refusedTdr %u, cur F%u, wantDown %ld",
         Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_TDR], Dev->GpuRtpm.Cur, Dev->GpuRtpm.WantDown);

  Dev->GpuRtpm.Cur = RKG_GPU_RTPM_F1;
  InterlockedExchange(&Eng->RtpmOff, 1);
  KeClearEvent(&Dev->GpuRtpmK.OnF0);
  RkgGpuRtpmSubmitInF1(Dev, "kernel-mode submit");
  (VOID)kshim_work_run_all();
  KCHECK(Dev->GpuRtpm.ArrivedInF1 == 1u && Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_DEFER_TDR] == 1u &&
           Dev->GpuRtpm.WantOn == 1 && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F1,
         "SubmitInF1 during TDR defers F0 and keeps WantOn: arrived %u, deferTdr %u, wantOn %ld, cur F%u",
         Dev->GpuRtpm.ArrivedInF1, Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_DEFER_TDR], Dev->GpuRtpm.WantOn,
         Dev->GpuRtpm.Cur);

  InterlockedExchange(&Eng->State, RKGPU_ENGINE_SUSPENDED);
  Dev->HwState = RK3588GPU_HW_OFF_KEPT;
  Mark = KmdLogMark();
  RkgGpuRtpmTdrInF1(Dev);
  KCHECK(Dev->GpuRtpm.TdrInF1 == 1 && KmdLogFind(Mark, "adapter reset while component 0 is in F1") != NULL,
         "TdrInF1 records reset on F1 without touching hardware: tdrInF1 %ld", Dev->GpuRtpm.TdrInF1);

  InterlockedExchange(&Eng->Tdr.Active, 0);
  EngineReady(Eng);
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  RkgGpuRtpmKick(Dev);
  (VOID)kshim_work_run_all();
  KCHECK(Dev->GpuRtpm.WantOn == 0 && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0 && Eng->RtpmOff == 0 &&
           KeReadStateEvent(&Dev->GpuRtpmK.OnF0) != 0,
         "post-TDR Kick executes deferred WantOn back to F0: wantOn %ld, cur F%u, rtpmOff %ld, onF0 %ld",
         Dev->GpuRtpm.WantOn, Dev->GpuRtpm.Cur, Eng->RtpmOff, KeReadStateEvent(&Dev->GpuRtpmK.OnF0));

  // 6. 与停止设备交错：Suspend 取消计时器并同步唤醒 F1、停止中不排新工作项、Resume 重开、StopComplete 补调/丢弃、Free 释放工作项
  RkgGpuRtpmIdleEdge(Dev);
  Mark = KmdLogMark();
  RkgGpuRtpmSuspend(Dev, "stop device");
  KCHECK(Dev->GpuRtpm.Stopping == 1 && Dev->GpuRtpm.IdleArmed == 0 &&
           KmdLogFind(Mark, "stop device: component 0 already in F0 at entry") != NULL,
         "Suspend in F0 stops idle timer and logs already-in-F0: stopping %ld, armed %ld",
         Dev->GpuRtpm.Stopping, Dev->GpuRtpm.IdleArmed);
  RkgGpuRtpmWantOn(Dev, "during stop");
  KCHECK(kshim_work_pending() == 0,
         "WantOn while Stopping=1 does not queue work: pending %lu", kshim_work_pending());

  RkgGpuRtpmResume(Dev);
  KCHECK(Dev->GpuRtpm.Stopping == 0 && Dev->GpuRtpm.IdleArmed == 1,
         "Resume clears Stopping and re-arms idle timer: stopping %ld, armed %ld",
         Dev->GpuRtpm.Stopping, Dev->GpuRtpm.IdleArmed);

  Dev->GpuRtpm.Cur = RKG_GPU_RTPM_F1;
  InterlockedExchange(&Eng->RtpmOff, 1);
  KeClearEvent(&Dev->GpuRtpmK.OnF0);
  Mark = KmdLogMark();
  RkgGpuRtpmSuspend(Dev, "stop device");
  KCHECK(Dev->GpuRtpm.Stopping == 1 && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0 && Eng->RtpmOff == 0 &&
           KeReadStateEvent(&Dev->GpuRtpmK.OnF0) != 0 &&
           KmdLogFind(Mark, "stop device: component 0 was in F1 at entry") != NULL &&
           KmdLogFind(Mark, "woken synchronously before it, now F0") != NULL,
         "Suspend in F1 wakes synchronously to F0: cur F%u, rtpmOff %ld, onF0 %ld",
         Dev->GpuRtpm.Cur, Eng->RtpmOff, KeReadStateEvent(&Dev->GpuRtpmK.OnF0));

  // 停止设备的系统请求补调（STARTED 补调、STOPPED 丢弃）
  Dev->RtpmHub.PmState = RKG_RTPM_CTL_STARTED;
  InterlockedExchange(&Dev->GpuRtpm.SysPending, 1);
  InterlockedExchange(&Dev->GpuRtpm.SysTarget, RKG_GPU_RTPM_F1);
  RkgGpuRtpmStopComplete(Dev);
  KCHECK(Dev->GpuRtpm.SysPending == 0 && Dev->GpuRtpm.StopCall == 1 && g_GpuRtpmCompleteCalls == 1 &&
           g_GpuRtpmLastComp == 0u,
         "StopComplete under STARTED calls CompleteFStateTransition(0): pending %ld, stopCall %ld, calls %ld, comp %u",
         Dev->GpuRtpm.SysPending, Dev->GpuRtpm.StopCall, g_GpuRtpmCompleteCalls, g_GpuRtpmLastComp);

  Dev->RtpmHub.PmState = RKG_RTPM_CTL_STOPPED;
  InterlockedExchange(&Dev->GpuRtpm.SysPending, 1);
  RkgGpuRtpmStopComplete(Dev);
  KCHECK(Dev->GpuRtpm.SysPending == 0 && Dev->GpuRtpm.StopDrop == 1 && g_GpuRtpmCompleteCalls == 1,
         "StopComplete under STOPPED drops pending transition without callback: pending %ld, stopDrop %ld, calls %ld",
         Dev->GpuRtpm.SysPending, Dev->GpuRtpm.StopDrop, g_GpuRtpmCompleteCalls);

  RkgGpuRtpmFree(Dev);
  KCHECK(Dev->GpuRtpmK.Work == NULL && Dev->GpuRtpm.Stopping == 1 && Dev->GpuRtpm.IdleArmed == 0,
         "Free releases switch work item: work %p, stopping %ld, armed %ld",
         (PVOID)Dev->GpuRtpmK.Work, Dev->GpuRtpm.Stopping, Dev->GpuRtpm.IdleArmed);

  g_GpuRtpmCbDev = NULL;
  KmdRegEnable(FALSE);
  RkgSetDriverObject(SavedDrv);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 11a. 整卡复位等运行时电源切换的位置（rtpm_hub.c 的 RkgRtpmHubTdrQuiesce） ------------------------------------
// ResetFromTimeout 只在一处等"切换中"：置 Tdr.Active 之后、取 HwGate 独占之前，经 hub 的登记表先等组件 0、再等视频，
//   两段收到同一个截止时刻 Tdr.T0 + RKG_TDR_RTPM_QUIESCE_MS。登记表换成记录用的假表：两段记下调用次序、截止时刻与当时
//   的 Tdr.Stage / Tdr.Active；F 状态与控制的四个指向不应被调用
static ULONG   g_QsOrder;          // 按调用先后排成十进制数：1 = 组件 0 一段，2 = 视频一段
static ULONG64 g_QsDl[2];
static LONG    g_QsStage[2], g_QsActive[2];
static LONG    g_QsOther;          // 四个不应被调用的指向被调的次数

static VOID QsRecord(struct _GPU_DEVICE *Dev, ULONG Which, ULONG64 DeadlineUs)
{
  PRKG_ENGINE Eng = RkgEng(Dev);

  g_QsOrder = g_QsOrder * 10u + Which + 1u;
  g_QsDl[Which] = DeadlineUs;
  g_QsStage[Which] = (LONG)Eng->Tdr.Stage;
  g_QsActive[Which] = InterlockedCompareExchange(&Eng->Tdr.Active, 0, 0);
}
static VOID QsGpuTdrWait(struct _GPU_DEVICE *Dev, ULONG64 DeadlineUs) { QsRecord(Dev, 0u, DeadlineUs); }
static VOID QsVidTdrWait(struct _GPU_DEVICE *Dev, ULONG64 DeadlineUs) { QsRecord(Dev, 1u, DeadlineUs); }
static VOID QsGpuFState(struct _GPU_DEVICE *Dev, ULONG FState)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(FState);
  InterlockedIncrement(&g_QsOther);
}
static VOID QsVidFState(struct _GPU_DEVICE *Dev, ULONG K, ULONG FState)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(K);
  UNREFERENCED_PARAMETER(FState);
  InterlockedIncrement(&g_QsOther);
}
static VOID QsDispCall(struct _GPU_DEVICE *Dev, ULONG Arg)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Arg);
  InterlockedIncrement(&g_QsOther);
}
static const RKG_RTPM_SINKS g_QsRecSinks = { QsGpuFState, QsGpuTdrWait, QsVidFState, QsVidTdrWait, QsDispCall, QsDispCall };

VOID TestTdrQuiesceBeforeHwGate(VOID)
{
  PGPU_DEVICE           Dev;
  PRKG_ENGINE           Eng;
  const RKG_RTPM_SINKS *Saved;
  ULONG64               Want;
  NTSTATUS              St;

  KmdCaseBegin("tdr: runtime power quiesce runs once through the hub, before HwGate is taken exclusive");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Saved = Dev->RtpmHub.Sinks;
  Dev->RtpmHub.Sinks = &g_QsRecSinks;
  g_QsOrder = 0u;
  g_QsDl[0] = g_QsDl[1] = 0ull;
  g_QsStage[0] = g_QsStage[1] = -1;
  g_QsActive[0] = g_QsActive[1] = -1;
  g_QsOther = 0;
  St = RkgDxgkResetFromTimeout(Dev);
  Want = Eng->Tdr.T0 + (ULONG64)RKG_TDR_RTPM_QUIESCE_MS * 1000u;
  KCHECK(St == STATUS_SUCCESS && g_QsOrder == 12u,
    "ResetFromTimeout calls the component 0 segment, then the video segment, once each: status 0x%08lx, order %lu "
    "(want 12)", (ULONG)St, g_QsOrder);
  KCHECK(g_QsDl[0] == Want && g_QsDl[1] == Want && Want == Eng->Tdr.T0 + 3000000ull,
    "both segments get the deadline Tdr.T0 + 3000 ms: %llu / %llu us (want %llu)", (unsigned long long)g_QsDl[0],
    (unsigned long long)g_QsDl[1], (unsigned long long)Want);
  KCHECK(g_QsStage[0] == 0 && g_QsStage[1] == 0 && g_QsActive[0] == 1 && g_QsActive[1] == 1,
    "both segments run with Tdr.Active set and before HwGate is taken exclusive: Stage %ld / %ld (want 0), Active %ld / "
    "%ld (want 1)", g_QsStage[0], g_QsStage[1], g_QsActive[0], g_QsActive[1]);
  KCHECK(g_QsOther == 0, "no F state or control sink is called by an adapter reset: %ld call(s) (want 0)", g_QsOther);
  Dev->RtpmHub.Sinks = Saved;
  St = RkgDxgkRestartFromTimeout(Dev);
  KCHECK(St == STATUS_SUCCESS && Eng->Tdr.Active == 0 && HwGateFree(Eng),
    "RestartFromTimeout after the recorded quiesce: status 0x%08lx, Tdr.Active %ld (want 0), HwGate free",
    (ULONG)St, Eng->Tdr.Active);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- KMD-PWR-RTPM:hwsch-on F0 -> F1 下电切换窗口：RkgEngineQueryInfo 与 TILER_HEAP Escape 等待切换完成 ----------------
// 切换工作项持 CtlLock 做完整个下电（引擎 SUSPENDED、RtpmOff 1、rundown 先收后重开，6～20 ms）。窗口内两入口必须等 CtlLock
// 再判一次放行：切换完 rundown 重开时 Query 返回 GPU_INFO、TILER_HEAP_DESTROY 成功销毁之前建的堆；真实设备停止/不可恢复
// （OFF/LOST、D3 的 SUSPENDED 而 RtpmOff 0）不等、按原码返回 STATUS_INVALID_DEVICE_STATE。
typedef struct {
  PRKG_ENGINE Eng;
  NTSTATUS    St;
  ULONG       Size;
  struct rkgpu_panthor_gpu_info Info;
  KEVENT      Started;
  KEVENT      Done;
} RTPM_QUERY_CALL;

static VOID RtpmQueryThread(PVOID P)
{
  RTPM_QUERY_CALL *c = (RTPM_QUERY_CALL *)P;

  KeSetEvent(&c->Started, 0, FALSE);
  c->St = RkgEngineQueryInfo(c->Eng, RKGPU_PANTHOR_DEV_QUERY_GPU_INFO, &c->Info, sizeof(c->Info), &c->Size);
  KeSetEvent(&c->Done, 0, FALSE);
}

typedef struct {
  PGPU_DEVICE Dev;
  DXGKARG_ESCAPE Esc;
  UCHAR Buf[96];
  NTSTATUS St;
  KEVENT Started;
  KEVENT Done;
} RTPM_ESC_CALL;

static VOID RtpmEscThread(PVOID P)
{
  RTPM_ESC_CALL *c = (RTPM_ESC_CALL *)P;

  KeSetEvent(&c->Started, 0, FALSE);
  c->St = RkgDxgkEscape(c->Dev, &c->Esc);
  KeSetEvent(&c->Done, 0, FALSE);
}

NTSTATUS APIENTRY FakeResvRtpm(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARGCB_RESERVEGPUVIRTUALADDRESSRANGE Args)
{
  UNREFERENCED_PARAMETER(hAdapter);
  if (Args->SizeInBytes != RKG_RESV_SIZE || Args->AllowUserModeMapping != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  Args->StartVirtualAddress = 0x200000ull;
  return STATUS_SUCCESS;
}

static VOID RtpmEscPackTilerHeapDestroy(RTPM_ESC_CALL *c, HANDLE hDevice, ULONG Handle)
{
  rkgpu_esc_hdr *Hdr = (rkgpu_esc_hdr *)c->Buf;
  struct rkgpu_panthor_tiler_heap_destroy *D;

  RtlZeroMemory(c->Buf, sizeof(c->Buf));
  Hdr->magic = RKGPU_ESC_MAGIC;
  Hdr->abi = RKGPU_WDDM_ABI_VERSION;
  Hdr->code = RKGPU_ESC_PANTHOR_TILER_HEAP_DESTROY;
  Hdr->args_size = (ULONG)sizeof(*D);
  Hdr->total_size = RKGPU_ESC_ARGS_OFFSET + Hdr->args_size;
  D = (struct rkgpu_panthor_tiler_heap_destroy *)(c->Buf + RKGPU_ESC_ARGS_OFFSET);
  D->handle = Handle;
  D->pad = 0;
  RtlZeroMemory(&c->Esc, sizeof(c->Esc));
  c->Esc.hDevice = hDevice;
  c->Esc.pPrivateDriverData = c->Buf;
  c->Esc.PrivateDriverDataSize = Hdr->total_size;
}

VOID TestRtpmEntryWaitSwitch(VOID)
{
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  DXGKARG_CREATEPROCESS Cp;
  DXGKARG_CREATEDEVICE Cd;
  HANDLE hProc = NULL;
  HANDLE hDev = NULL;
  RTPM_QUERY_CALL Q;
  RTPM_ESC_CALL E, ERefuse;
  UCHAR CreateBuf[96];
  rkgpu_esc_hdr *Hdr = (rkgpu_esc_hdr *)CreateBuf;
  struct rkgpu_panthor_tiler_heap_create *Hc;
  DXGKARG_ESCAPE Esc;
  NTSTATUS St, St2;
  PVOID tq, te;
  LARGE_INTEGER To;
  ULONG mark;

  KmdCaseBegin("rtpm-entry-wait-switch");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  ExReInitializeRundownProtection(&Eng->Rundown);    // START 之后 rundown 重开（主机跳过 START 直接置 READY）
  Dev->Eng->GpuInfo.gpu_id = 0x3588u;
  Dev->Eng->GpuInfo.l2_features = 0x07120306u;
  Dev->Eng->BoQuotaBytes = 64ull << 20;               // 主机上物理内存度量很小：给建堆留足配额（128 KiB + 8 KiB 上下文）
  Dev->Eng->RtpmOff = 0;
  Dev->Iface.DxgkCbReserveGpuVirtualAddressRange = FakeResvRtpm;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;

  RtlZeroMemory(&Cp, sizeof(Cp));
  Cp.hDxgkProcess = (HANDLE)(ULONG_PTR)0x7400;
  St = RkgDxgkCreateProcess(Dev, &Cp);
  hProc = Cp.hKmdProcess;
  RtlZeroMemory(&Cd, sizeof(Cd));
  Cd.hKmdProcess = hProc;
  St2 = NT_SUCCESS(St) ? RkgDxgkCreateDevice(Dev, &Cd) : St;
  hDev = Cd.hDevice;
  KCHECK(NT_SUCCESS(St) && NT_SUCCESS(St2) && hDev != NULL,
    "CreateProcess 0x%08lx (hKmdProcess %p), CreateDevice 0x%08lx (hDevice %p)", St, hProc, St2, hDev);

  // 先在 READY 下建一个 tiler 堆，供切换窗口内的 TILER_HEAP_DESTROY 销毁
  RtlZeroMemory(CreateBuf, sizeof(CreateBuf));
  Hdr->magic = RKGPU_ESC_MAGIC;
  Hdr->abi = RKGPU_WDDM_ABI_VERSION;
  Hdr->code = RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE;
  Hdr->args_size = (ULONG)sizeof(*Hc);
  Hdr->total_size = RKGPU_ESC_ARGS_OFFSET + Hdr->args_size;
  Hc = (struct rkgpu_panthor_tiler_heap_create *)(CreateBuf + RKGPU_ESC_ARGS_OFFSET);
  Hc->vm_id = 0;
  Hc->initial_chunk_count = 1;
  Hc->chunk_size = 128u * 1024u;
  Hc->max_chunks = 64;
  Hc->target_in_flight = 65535;
  RtlZeroMemory(&Esc, sizeof(Esc));
  Esc.hDevice = hDev;
  Esc.pPrivateDriverData = CreateBuf;
  Esc.PrivateDriverDataSize = Hdr->total_size;
  St = RkgDxgkEscape(Dev, &Esc);
  KCHECK(NT_SUCCESS(St) && Hdr->status == 0 && Hc->handle == 0,
    "TILER_HEAP_CREATE while engine READY: outer 0x%08lx, hdr status 0x%08x, handle %u", St, Hdr->status, Hc->handle);

  // 进入 F0 -> F1 下电切换窗口：引擎 SUSPENDED、RtpmOff 1、rundown 已收掉；另一线程持 CtlLock（下电进行中）
  InterlockedExchange(&Eng->RtpmOff, 1);
  InterlockedExchange(&Eng->State, RKGPU_ENGINE_SUSPENDED);
  ExWaitForRundownProtectionRelease(&Eng->Rundown);
  RkgLockAcquire(&Dev->CtlLock);

  RtlZeroMemory(&Q, sizeof(Q));
  Q.Eng = Eng;
  KeInitializeEvent(&Q.Started, NotificationEvent, FALSE);
  KeInitializeEvent(&Q.Done, NotificationEvent, FALSE);
  RtlZeroMemory(&E, sizeof(E));
  E.Dev = Dev;
  RtpmEscPackTilerHeapDestroy(&E, hDev, Hc->handle);
  KeInitializeEvent(&E.Started, NotificationEvent, FALSE);
  KeInitializeEvent(&E.Done, NotificationEvent, FALSE);
  mark = KmdLogMark();
  tq = kshim_thread_start(RtpmQueryThread, &Q);
  te = kshim_thread_start(RtpmEscThread, &E);
  To.QuadPart = -10LL * 1000 * 5000;
  NTSTATUS qs = KeWaitForSingleObject(&Q.Started, Executive, KernelMode, FALSE, &To);
  NTSTATUS es = KeWaitForSingleObject(&E.Started, Executive, KernelMode, FALSE, &To);
  To.QuadPart = -10LL * 1000 * 100;
  NTSTATUS qd = KeWaitForSingleObject(&Q.Done, Executive, KernelMode, FALSE, &To);
  NTSTATUS ed = KeWaitForSingleObject(&E.Done, Executive, KernelMode, FALSE, &To);
  KCHECK(qs == STATUS_SUCCESS && es == STATUS_SUCCESS && qd == STATUS_TIMEOUT && ed == STATUS_TIMEOUT,
    "both entries are inside the power-off switch window (rundown closed, CtlLock held): Query %s, TILER_HEAP %s within 100 ms "
    "(they wait for the switch instead of failing immediately)", (qd == STATUS_TIMEOUT) ? "waited" : "returned",
    (ed == STATUS_TIMEOUT) ? "waited" : "returned");

  // 切换完成：rundown 重开（引擎仍 SUSPENDED、RtpmOff 1，RkgEngineRtpmRundownOpen 的做法），再放 CtlLock
  RkgEngineRtpmRundownOpen(Dev);
  RkgLockRelease(&Dev->CtlLock);
  kshim_thread_join(tq);
  kshim_thread_join(te);
  KCHECK(Q.St == STATUS_SUCCESS && Q.Size == sizeof(Q.Info) && Q.Info.gpu_id == 0x3588u && Q.Info.l2_features == 0x07120306u,
    "RkgEngineQueryInfo waited for the switch and then succeeded: status 0x%08lx, size %lu, gpu_id 0x%x, l2_features 0x%x",
    Q.St, Q.Size, Q.Info.gpu_id, Q.Info.l2_features);
  KCHECK(NT_SUCCESS(E.St) && ((rkgpu_esc_hdr *)E.Buf)->status == 0,
    "TILER_HEAP_DESTROY waited for the switch and then destroyed the heap: outer 0x%08lx, hdr status 0x%08x", E.St,
    ((rkgpu_esc_hdr *)E.Buf)->status);
  KCHECK(KmdLogFind(mark, "query entry refused after waiting") == NULL &&
         KmdLogFind(mark, "for the runtime power switch (CtlLock") == NULL,
    "neither entry wrote a refusal after the switch completed");

  // 真实设备停止/不可恢复：OFF 与 LOST（rundown 已收掉、RtpmOff 1）不等，仍按原码 STATUS_INVALID_DEVICE_STATE 拒绝
  RtlZeroMemory(&ERefuse, sizeof(ERefuse));
  ERefuse.Dev = Dev;
  {
    static const ULONG States[2] = { RKGPU_ENGINE_OFF, RKGPU_ENGINE_LOST };
    for (ULONG i = 0; i < 2; i++) {
      ULONG Size = 0;
      struct rkgpu_panthor_gpu_info GInfo;

      InterlockedExchange(&Eng->State, (LONG)States[i]);
      ExWaitForRundownProtectionRelease(&Eng->Rundown);
      St = RkgEngineQueryInfo(Eng, RKGPU_PANTHOR_DEV_QUERY_GPU_INFO, &GInfo, sizeof(GInfo), &Size);
      KCHECK(St == STATUS_INVALID_DEVICE_STATE,
        "RkgEngineQueryInfo with engine state %lu (stopped/unrecoverable), rundown closed: status 0x%08lx (want "
        "STATUS_INVALID_DEVICE_STATE, no wait)", States[i], St);
      RtpmEscPackTilerHeapDestroy(&ERefuse, hDev, 0);
      St = RkgDxgkEscape(Dev, &ERefuse.Esc);
      KCHECK(NT_SUCCESS(St) && ((rkgpu_esc_hdr *)ERefuse.Buf)->status == (int32_t)STATUS_INVALID_DEVICE_STATE,
        "TILER_HEAP_DESTROY with engine state %lu (stopped/unrecoverable), rundown closed: outer 0x%08lx, hdr status 0x%08x "
        "(want STATUS_INVALID_DEVICE_STATE, no wait)", States[i], St, ((rkgpu_esc_hdr *)ERefuse.Buf)->status);
      ExReInitializeRundownProtection(&Eng->Rundown);
    }
  }

  if (hDev != NULL) {
    (VOID)RkgDxgkDestroyDevice(hDev);
  }
  if (hProc != NULL) {
    (VOID)RkgDxgkDestroyProcess(Dev, hProc);
  }
  Dev->Iface.DxgkCbReserveGpuVirtualAddressRange = NULL;
  Dev->Fw.IfaceReady = FALSE;
  Dev->HwOn = FALSE;
  Dev->HwState = RK3588GPU_HW_OFF;
  InterlockedExchange(&Eng->RtpmOff, 0);
  EngineReady(Eng);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

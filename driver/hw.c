// hw.c：PMU/CRU 常开域映射、P0 快照、前置检查、驱动侧上/下电序列，单入口 ISR/DPC，等待与轮询，RESET/L2/IRQ_TEST。
// 文档：KMD-HW-IRQ、KMD-HW-PWR、KMD-PWR-CLK、KMD-PWR-DVFS、KMD-PWR-THERM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// PMU/CRU 是常开域，任何时候可读。
// 规则：任何读 GPU 寄存器（0xFB000000 起）的路径都先过 HwOn（ISR）或由持 CtlLock 的操作在 HwOn 期间执行。
// 中断走 WDDM 的单入口：RkgDxgkInterruptRoutine 固定读 3 个 INT_STAT、用 Interlocked 合并 Pending 后调 DxgkCbQueueDpc；
// RkgDxgkDpcRoutine 逐路取走 Pending 并调 GpuIrqDpcLine（每路的原有处理），末尾必调 DxgkCbNotifyDpc。DPC 还把引擎态的
// JOB/MMU 位转给调度线程（RkgEngineOnIrq），因此本文件包含 render.h（它带 rk3588gpu.h）。改 HwOn 经 RkgDxgkSynchronize
// （DxgkCbSynchronizeExecution 的包装）与 ISR 互斥；GpuArmWait 与 GpuSeen 用 Interlocked，DPC 取位不依赖同步例程。
// 中断资源：GpuIrqInitLines 在 AddDevice 定死三路基址，GpuIrqRecordResource 在 StartDevice 只登记翻译后的资源信息。
// P1 按 Parameters\GpuClockMHz 选频（gpuclk.h，缺省 GPLL/2 = 594 MHz）：先关门再改源与分频，750 档启用前核对 CPLL。
// GpuClockSelect 在 StartDevice 选频，GpuClockLogActual 按 CRU 读返回值记实际频率。
// GpuOpIrqTest 在 FW_RUNNING 与引擎运行时三路都可用，判据是该路 IsrCount 的增量；MMU 一路触发 AS0 的命令完成位，
// 不是故障位；三路改屏蔽都在 HwGate 共享下各做一次短的先读后写。
#include "wddmif.h"                                 // render.h + RKG_DDI_*/RkgDiagCount*/RkgDxgkSynchronize 原型
#include "gpuclk.h"                                 // GpuClockMHz 选频表、PLL 解码、CPLL 核对、源/分频写入顺序（纯逻辑）
#include "dispout.h"                                // RkgDispIsr/RkgDispDpc（显示中断分支）
#include "etw.h"                                    // MMU 故障事件（RkgEtwMmuFault，DPC 里调）
#include "pfscene.h"                                // 页错误状态字的解码（RkgPfsFaultDecode，纯函数，DPC 里可调）
#include "vopmmu.h"                                 // RkgVopMmuNoteGpuPower：GPU 断电/上电那一刻两组 vop_mmu 的读数（只读）

static const char *GpuIrqName[RK3588GPU_IRQ_COUNT] = { "job", "mmu", "gpu" };

// ---- 与 ISR 互斥：DxgkCbSynchronizeExecution --------------------------------------------------------------------------
// 原型见 wddmif.h：在 DIRQL 跑 Proc（与本适配器的 ISR 互斥），返返回 Proc 的返返回值；回调表还没存（StartDevice 之前或之外）
// 或回调失败时不执行，返返回 FALSE（调用者按"中断没有连接"处理）。≤ DISPATCH。
// 形参按回调槽的实际类型写 PKSYNCHRONIZE_ROUTINE：wddmif.h 的 RKG_SYNC_PROC 没有 _Function_class_
// (KSYNCHRONIZE_ROUTINE)，定义侧照抄那个别名再转进槽位时 /analyze 判 C28023；两者签名同为 BOOLEAN(PVOID)，
// 调用方仍按 RKG_SYNC_PROC 传。
_Use_decl_annotations_
BOOLEAN
RkgDxgkSynchronize (PGPU_DEVICE Dev, PKSYNCHRONIZE_ROUTINE Proc, PVOID Ctx)
{
  BOOLEAN Ret = FALSE;

  if (Dev == NULL || Dev->Iface.DxgkCbSynchronizeExecution == NULL || Dev->DxgkDeviceHandle == NULL) {
    return FALSE;
  }
  if (!NT_SUCCESS(Dev->Iface.DxgkCbSynchronizeExecution(Dev->DxgkDeviceHandle, Proc, Ctx, 0, &Ret))) {
    return FALSE;
  }
  return Ret;
}

typedef struct _GPU_HWON_CTX {
  PGPU_DEVICE Dev;
  BOOLEAN     On;
} GPU_HWON_CTX;

// 同步例程（DIRQL）：改 HwOn（ISR 进来先读它，"HwOn 只在中断锁里改"的 WDDM 版）
_Function_class_(KSYNCHRONIZE_ROUTINE)
static BOOLEAN
GpuSyncSetHwOn (_In_ PVOID Ctx)
{
  GPU_HWON_CTX *C = (GPU_HWON_CTX *)Ctx;

  C->Dev->HwOn = C->On;
  return TRUE;
}

// ---- 常开域映射 ----------------------------------------------------------------------------------------------------

static volatile ULONG *
GpuMapPhys (ULONG64 Phys, ULONG Size)
{
  PHYSICAL_ADDRESS Pa;

  Pa.QuadPart = (LONGLONG)Phys;
  return (volatile ULONG *)MmMapIoSpaceEx(Pa, Size, PAGE_READWRITE | PAGE_NOCACHE);   // 同 rk3588peek.c
}

_Use_decl_annotations_
NTSTATUS
GpuMapAlwaysOn (PGPU_DEVICE Dev)
{
  if (Dev->Pmu == NULL) {
    Dev->Pmu = GpuMapPhys(PMU1_PHYS, PMU1_MAP_SIZE);
  }
  if (Dev->Cru == NULL) {
    Dev->Cru = GpuMapPhys(CRU_PHYS, CRU_MAP_SIZE);
  }
  return (Dev->Pmu != NULL && Dev->Cru != NULL) ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

_Use_decl_annotations_
VOID
GpuUnmapAll (PGPU_DEVICE Dev)
{
  if (Dev->Regs != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Regs, Dev->RegsLen);
    Dev->Regs = NULL;
  }
  if (Dev->Pmu != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Pmu, PMU1_MAP_SIZE);
    Dev->Pmu = NULL;
  }
  if (Dev->Cru != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Cru, CRU_MAP_SIZE);
    Dev->Cru = NULL;
  }
  if (Dev->Tsadc != NULL) {                          // 温控的只读映射
    MmUnmapIoSpace((PVOID)Dev->Tsadc, TSADC_MAP_SIZE);
    Dev->Tsadc = NULL;
    Dev->ThermalReady = FALSE;
  }
}

// ---- TSADC 的 GPU 通道（docs/kmd/power/thermal/README.md 的"温度来源"） ----------------------------------------------
// 固定地址映射 TSADC，只读。核对固件是否已开自动采样：AUTO_CON bit0 与 AUTO_SRC_CON bit5 都要为 1。任一项不成立时不读
// 温度、不降频，写一行 'W' 并解映射（本次加载不再访问 TSADC）。用 PAGE_READONLY 映射：写入会在第一条指令上失败，不会
// 悄悄改掉温度传感器驱动的设置。PASSIVE（MmMapIoSpaceEx）。
_Use_decl_annotations_
NTSTATUS
GpuThermalProbe (PGPU_DEVICE Dev)
{
  PHYSICAL_ADDRESS Pa;
  ULONG            Auto;
  ULONG            Src;

  Pa.QuadPart = (LONGLONG)TSADC_PHYS;
  Dev->Tsadc = (volatile ULONG *)MmMapIoSpaceEx(Pa, TSADC_MAP_SIZE, PAGE_READONLY | PAGE_NOCACHE);
  if (Dev->Tsadc == NULL) {
    GpuLog('W', "thermal: MmMapIoSpaceEx(TSADC %016llx) failed: no GPU temperature and no thermal cap this load", TSADC_PHYS);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  Auto = READ_REGISTER_ULONG(&Dev->Tsadc[TSADC_AUTO_CON / 4]);
  Src = READ_REGISTER_ULONG(&Dev->Tsadc[TSADC_AUTO_SRC_CON / 4]);
  if ((Auto & TSADC_AUTO_ON) == 0 || (Src & TSADC_AUTO_SRC_GPU) == 0) {
    GpuLog('W', "thermal: TSADC %016llx check failed (AUTO_CON 0x%08lx bit0 = %lu, AUTO_SRC_CON 0x%08lx bit%u = %lu): automatic "
           "sampling of GPU channel %u is off, so no GPU temperature and no thermal cap this load", TSADC_PHYS, Auto,
           (Auto & TSADC_AUTO_ON) ? 1u : 0u, Src, TSADC_GPU_CHAN, (Src & TSADC_AUTO_SRC_GPU) ? 1u : 0u, TSADC_GPU_CHAN);
    MmUnmapIoSpace((PVOID)Dev->Tsadc, TSADC_MAP_SIZE);
    Dev->Tsadc = NULL;
    return STATUS_DEVICE_NOT_READY;
  }
  Dev->ThermalReady = TRUE;
  GpuLog('I', "thermal: TSADC %016llx ready (AUTO_CON 0x%08lx bit0 = 1, AUTO_SRC_CON 0x%08lx bit%u = 1): reading DATA(%u) at "
         "%016llx, read only", TSADC_PHYS, Auto, Src, TSADC_GPU_CHAN, TSADC_GPU_CHAN, TSADC_PHYS + TSADC_GPU_DATA);
  return STATUS_SUCCESS;
}

// 读 GPU 通道 DATA(5) 的低 9 位。只读；映射本身也是只读。没有映射时返回 0（调用者先看 ThermalReady）。
_Use_decl_annotations_
ULONG
GpuThermalReadCode (PGPU_DEVICE Dev)
{
  if (Dev->Tsadc == NULL) {
    return 0;
  }
  return READ_REGISTER_ULONG(&Dev->Tsadc[TSADC_GPU_DATA / 4]) & TSADC_DATA_MASK;
}


// CLKSEL_CON158 → clk_gpu_src 估算：bit14 = 1 走 PVTPLL（返回 0 = 未知）
static ULONG
GpuSrcMhz (ULONG Sel)
{
  static const ULONG PllMhz[5] = { 1188, 1500, 786, 850, 702 };   // GPLL CPLL AUPLL NPLL SPLL（板上 clk_summary）
  ULONG Mux = (Sel >> 5) & 7;

  if ((Sel & 0x4000) != 0 || Mux >= ARRAYSIZE(PllMhz)) {
    return 0;
  }
  return PllMhz[Mux] / ((Sel & 0x1F) + 1);
}

// 只读快照，不访问 0xFB000000、0xFDF35xxx
_Use_decl_annotations_
VOID
GpuLogSnapshot (PGPU_DEVICE Dev, PCSTR When)
{
  ULONG Sel;

  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    GpuLog('W', "%s: PMU/CRU not mapped", When);
    return;
  }
  GpuLog('I', "%s: PMU 10c=%08x 118=%08x 120=%08x 14c=%08x 180=%08x 290=%08x -> GPU domain %s, bus %s",
         When, GpuPmuRd(Dev, PMU_BUS_IDLE_SFTCON0), GpuPmuRd(Dev, PMU_BUS_IDLE_ACK0), GpuPmuRd(Dev, PMU_BUS_IDLE_ST0),
         GpuPmuRd(Dev, PMU_PWR_GATE_SFTCON0), GpuPmuRd(Dev, PMU_PWR_GATE_ST0), GpuPmuRd(Dev, PMU_BISR_STATUS4),
         (GpuPmuRd(Dev, PMU_BISR_STATUS4) & PMU_GPU_REPAIR_BIT) ? "ON" : "OFF",
         (GpuPmuRd(Dev, PMU_BUS_IDLE_ST0) & PMU_GPU_BIT) ? "IDLE" : "active");
  Sel = GpuCruRd(Dev, CRU_CLKSEL_CON158);
  GpuLog('I', "%s: CRU gpll=%08x/%08x sel158=%08x (clk_gpu_src ~%u MHz%s) sel159=%08x sel160=%08x sel161=%08x",
         When, GpuCruRd(Dev, CRU_GPLL_CON0), GpuCruRd(Dev, CRU_GPLL_CON1), Sel, GpuSrcMhz(Sel),
         (Sel & 0x4000) ? ", PVTPLL path" : "", GpuCruRd(Dev, CRU_CLKSEL_CON159), GpuCruRd(Dev, CRU_CLKSEL_CON160),
         GpuCruRd(Dev, CRU_CLKSEL_CON161));
  GpuLog('I', "%s: CRU gate16=%08x gate66=%08x (gpu gates %s) gate67=%08x softrst66=%08x softrst67=%08x",
         When, GpuCruRd(Dev, CRU_GATE_CON16), GpuCruRd(Dev, CRU_GATE_CON66),
         (GpuCruRd(Dev, CRU_GATE_CON66) & CRU_GATE66_GPU_BITS) ? "closed" : "open",
         GpuCruRd(Dev, CRU_GATE_CON67), GpuCruRd(Dev, CRU_SOFTRST_CON66), GpuCruRd(Dev, CRU_SOFTRST_CON67));
}

// 第一次读 GPU 寄存器之前，常开域必须说 GPU 可访问
typedef struct {
  PCSTR  Name;
  BOOLEAN Cru;
  ULONG  Off;
  ULONG  Mask;
  ULONG  Want;
} GPU_PRECHECK;

static const GPU_PRECHECK GpuPrecheckTable[] = {
  // pm-domains.c rockchip_pmu_domain_is_on()：repair_status 0x290，GPU r_status = BIT(1)
  { "PMU 0x290 bit1 = 1 (GPU domain powered and repaired)", FALSE, PMU_BISR_STATUS4, PMU_GPU_REPAIR_BIT, PMU_GPU_REPAIR_BIT },
  // pm-domains.c rockchip_pmu_set_idle_request()：idle_offset 0x120 / ack_offset 0x118，GPU BIT(0)
  { "PMU 0x120 bit0 = 0 (GPU bus not idle-isolated)",       FALSE, PMU_BUS_IDLE_ST0,  PMU_GPU_BIT, 0 },
  { "PMU 0x118 bit0 = 0 (GPU idle ack released)",           FALSE, PMU_BUS_IDLE_ACK0, PMU_GPU_BIT, 0 },
  // clk-rk3588.c：GATE_CON66 bit1/4/6/7（clk_gpu_src、clk_gpu、coregroup、stacks），1 = 门关
  { "CRU 0x908 bits 1/4/6/7 = 0 (GPU clocks ungated)",      TRUE,  CRU_GATE_CON66,    CRU_GATE66_GPU_BITS, 0 },
};

_Use_decl_annotations_
BOOLEAN
GpuPrecheck (PGPU_DEVICE Dev)
{
  BOOLEAN All = TRUE;
  ULONG   i;

  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    GpuLog('E', "precheck: PMU/CRU not mapped");
    return FALSE;
  }
  for (i = 0; i < ARRAYSIZE(GpuPrecheckTable); i++) {
    const GPU_PRECHECK *P = &GpuPrecheckTable[i];
    ULONG V = P->Cru ? GpuCruRd(Dev, P->Off) : GpuPmuRd(Dev, P->Off);
    BOOLEAN Ok = ((V & P->Mask) == P->Want);
    GpuLog(Ok ? 'I' : 'E', "precheck: %-55s value %08x %s", P->Name, V, Ok ? "ok" : "FAIL");
    All = All && Ok;
  }
  return All;
}

// ---- 轮询与睡眠 ----------------------------------------------------------------------------------------------------

_Use_decl_annotations_
VOID
GpuSleepMs (ULONG Ms)
{
  LARGE_INTEGER T;

  T.QuadPart = -10000LL * (LONGLONG)Ms;
  (VOID)KeDelayExecutionThread(KernelMode, FALSE, &T);
}

// "读 → 判 → 等 → 超时后再读一次"（panthor read_poll_timeout 的语义）。
// Sleep = FALSE：每次 KeStallExecutionProcessor(1)（PMU：每 1 µs 读一次，最多忙等 10 ms）；
// Sleep = TRUE（只在 PASSIVE）：前 2 ms 每 10 µs，之后每 1 ms 睡一次。
_Use_decl_annotations_
NTSTATUS
GpuPollReg (volatile ULONG *Reg, ULONG Mask, ULONG Want, ULONG TimeoutUs, BOOLEAN Sleep, PULONG Last, PULONG Polls)
{
  ULONG64 Start = GpuNowUs();
  ULONG64 El;
  ULONG   V;

  *Polls = 0;
  for (;;) {
    V = READ_REGISTER_ULONG(Reg);
    (*Polls)++;
    if ((V & Mask) == Want) {
      *Last = V;
      return STATUS_SUCCESS;
    }
    El = GpuNowUs() - Start;
    if (El >= TimeoutUs) {
      break;
    }
    if (!Sleep) {
      KeStallExecutionProcessor(1);
    } else if (El < 2000) {
      KeStallExecutionProcessor(10);
    } else {
      GpuSleepMs(1);
    }
  }
  V = READ_REGISTER_ULONG(Reg);
  (*Polls)++;
  *Last = V;
  return ((V & Mask) == Want) ? STATUS_SUCCESS : STATUS_IO_TIMEOUT;
}

_Use_decl_annotations_
NTSTATUS
GpuPoll32 (PGPU_DEVICE Dev, ULONG Off, ULONG Mask, ULONG Want, ULONG TimeoutUs, PULONG Last)
{
  ULONG Polls;

  return GpuPollReg((volatile ULONG *)(Dev->Regs + Off), Mask, Want, TimeoutUs, TRUE, Last, &Polls);
}

// ---- GPU 时钟选频（gpuclk.h） ------------------------------------------------------------------------------------------

// StartDevice 读完 Parameters\GpuClockMHz 后调（device.c GpuReadStartParams）。QuerySt = GpuRegQueryULong 的结果：成功 → Req 有效；
// STATUS_OBJECT_TYPE_MISMATCH（不是 REG_DWORD）→ 按表外的值处理；其余（没有这个值、键读不了）→ 缺省 594。表外 → 198 + 'W'。
// 750 档的 CPLL 核对在每次 P1（GpuPowerSeqOn）做，不在这里。只记选择结果，不访问 CRU。
_Use_decl_annotations_
VOID
GpuClockSelect (PGPU_DEVICE Dev, NTSTATUS QuerySt, ULONG Req)
{
  const GPU_CLK_SEL *Sel;

  Dev->GpuClockHave = (BOOLEAN)(NT_SUCCESS(QuerySt) || QuerySt == STATUS_OBJECT_TYPE_MISMATCH);
  Dev->GpuClockReq = NT_SUCCESS(QuerySt) ? Req : 0;
  Sel = GpuClkPick(Dev->GpuClockHave, Dev->GpuClockReq);
  Dev->GpuClockMhz = Sel->Mhz;
  Dev->GpuClockLimitMhz = Sel->Mhz;     // GpuDvfs 为 1 时是选档的上限，为 0 时固定在此档
  if (QuerySt == STATUS_OBJECT_TYPE_MISMATCH) {
    GpuLog('W', "start device: Parameters\\GpuClockMHz is not a REG_DWORD: using %u MHz (%s)", Sel->Mhz, Sel->Name);
  } else if (Dev->GpuClockHave && GpuClkFind(Req) == NULL) {
    GpuLog('W', "start device: GpuClockMHz %lu not supported (198, 297, 396, 594, 750): using %u MHz (%s)", Req, Sel->Mhz,
           Sel->Name);
  }
}

// CLKSEL_CON158 读回 → 实际频率。源 PLL 按 CRU 寄存器解码（GPLL/CPLL；k 不计），不用标称值。PVTPLL 路径或其它源 → 0 MHz。
// When = "start device" 时输出：start device: GPU clock 594 MHz (GPLL/2; GpuClockMHz 594)。与所选频率不符记 'W'
_Use_decl_annotations_
VOID
GpuClockLogActual (PGPU_DEVICE Dev, PCSTR When)
{
  ULONG Sel = GpuCruRd(Dev, CRU_CLKSEL_CON158);
  ULONG Mux = (Sel >> 5) & 7;
  ULONG Div = (Sel & 0x1F) + 1;
  ULONG Khz = 0;
  ULONG Mhz;
  PCSTR Src = "?";

  if ((Sel & 0x4000) == 0 && Mux == GPU_CLK_MUX_GPLL) {
    Src = "GPLL";
    Khz = GpuClkPllKhz(GpuCruRd(Dev, CRU_GPLL_CON0), GpuCruRd(Dev, CRU_GPLL_CON1));
  } else if ((Sel & 0x4000) == 0 && Mux == GPU_CLK_MUX_CPLL) {
    Src = "CPLL";
    Khz = GpuClkPllKhz(GpuCruRd(Dev, CRU_CPLL_CON0), GpuCruRd(Dev, CRU_CPLL_CON1));
  }
  Mhz = (Khz / Div + 500) / 1000;
  if (Dev->GpuClockHave) {
    GpuLog(Mhz == Dev->GpuClockMhz ? 'I' : 'W', "%s: GPU clock %lu MHz (%s/%lu; GpuClockMHz %lu)", When, Mhz, Src, Div,
           Dev->GpuClockReq);
  } else {
    GpuLog(Mhz == Dev->GpuClockMhz ? 'I' : 'W', "%s: GPU clock %lu MHz (%s/%lu; GpuClockMHz not set, default %u)", When, Mhz,
           Src, Div, GPU_CLK_DEFAULT_MHZ);
  }
}

// ---- 运行中切换频率（KMD-PWR-DVFS 的"运行中切换频率"） ----------------------------------------------------------------

// gpuclk.h 的三个允许状态与对外接口的 HwState 值一致（gpuclk.h 不包含 rk3588gpu_ioctl.h）
CSF_C_ASSERT(GPU_CLK_HW_ON == RK3588GPU_HW_ON);
CSF_C_ASSERT(GPU_CLK_HW_FW_LOADED == RK3588GPU_HW_FW_LOADED);
CSF_C_ASSERT(GPU_CLK_HW_FW_RUNNING == RK3588GPU_HW_FW_RUNNING);

// 跳过一次调档的日志：按原因分别计数，一个原因第一次出现时写 'W'，此后该原因每 1000 次记一行 'D'
// （选档线程每 50 ms 一次，不能每周期写一行）。'W' 行带 HwState 的原始值：GpuStateName 对越界值只回 "?"。
static VOID
GpuClockSkipLog (PGPU_DEVICE Dev, ULONG Reason, ULONG Mhz)
{
  static const PCSTR Why[GPU_CLK_SKIP_REASONS] = {
    "not one of 198, 297, 396, 594, 750",
    "CRU window not mapped",
    "HwState does not allow switching",
    "a full-adapter TDR is not finished or the engine is resetting",
    "HwGate is held exclusively (reset, engine stop or suspend)",
  };
  LONG N = InterlockedIncrement(&Dev->GpuClockSkipCount[Reason]);

  if (N == 1) {
    GpuLog('W', "clock switch: %lu MHz refused: %s (HwState %lu %s); later refusals of this reason are counted only", Mhz,
           Why[Reason], Dev->HwState, GpuStateName(Dev->HwState));
  } else if ((N % 1000) == 0) {
    GpuLog('D', "clock switch: %ld refusals of this reason so far (last %lu MHz: %s, HwState %lu %s)", N, Mhz,
           Why[Reason], Dev->HwState, GpuStateName(Dev->HwState));
  }
}

// dvfs/design.md"运行中切换频率"的 6 步。与上电 P1 的差别：不关门控；CtlLock 等待 0；HwState 不是 ON、FW_LOADED 或
// FW_RUNNING 时不动；读回不一致时写回原值、记 'E'、本次加载不再调档。成功时更新 Dev->GpuClockMhz，下一次上电按它写。
// 调用者不持 CtlLock（Escape 0xE06 与选档线程都从这里进来）。*AppliedMhz/*SelAfter/*DivFirst 是给诊断出参的回读事实，
// 调用者可以传 NULL。PASSIVE。
_Use_decl_annotations_
NTSTATUS
GpuClockSetRuntime (PGPU_DEVICE Dev, ULONG Mhz, PULONG AppliedMhz, PULONG SelAfter, PULONG DivFirst)
{
  LARGE_INTEGER      Zero;
  const GPU_CLK_SEL *New;
  const GPU_CLK_SEL *Fallback;
  ULONG              Old;
  ULONG              First;
  ULONG              Second;
  ULONG              Read;
  ULONG              DivFirstLocal = 0;
  ULONG64            Start;
  BOOLEAN            Gated = FALSE;

  if (AppliedMhz != NULL) {
    *AppliedMhz = 0;
  }
  if (SelAfter != NULL) {
    *SelAfter = 0;
  }
  if (DivFirst != NULL) {
    *DivFirst = 0;
  }
  New = GpuClkFind(Mhz);
  if (New == NULL) {
    GpuClockSkipLog(Dev, GPU_CLK_SKIP_BAD_MHZ, Mhz);
    return STATUS_INVALID_PARAMETER;
  }
  if (Dev->Cru == NULL) {
    GpuClockSkipLog(Dev, GPU_CLK_SKIP_NO_CRU, Mhz);
    return STATUS_DEVICE_NOT_READY;
  }

  // 1. CtlLock 等待 0：取不到就本周期不调档（上电、下电与别的操作持着它）
  Zero.QuadPart = 0;
  if (!RkgLockAcquireTimeout(&Dev->CtlLock, &Zero)) {
    Dev->GpuClockBusy++;
    if (Dev->GpuClockBusy == 1 || (Dev->GpuClockBusy % 1000u) == 0) {
      GpuLog('D', "clock switch: %lu MHz skipped, CtlLock is held (count %lu)", Mhz, Dev->GpuClockBusy);
    }
    return STATUS_DEVICE_BUSY;
  }

  // 上一次读回不一致：本次加载不再调档。'E' 行在发现时已写，这里不并入按原因的拒绝计数（原因只出现一次）
  if (Dev->GpuClockStopped) {
    RkgLockRelease(&Dev->CtlLock);
    return STATUS_DEVICE_NOT_READY;
  }

  // 2. HwState：设备正在上电、下电或复位时不调档
  if (!GpuClkStateCanSwitch(Dev->HwState)) {
    GpuClockSkipLog(Dev, GPU_CLK_SKIP_HW_STATE, Mhz);
    RkgLockRelease(&Dev->CtlLock);
    return STATUS_INVALID_DEVICE_STATE;
  }

  // 2b. 与复位互斥：整卡 TDR 的 ResetFromTimeout 只持 HwGate 独占、不取 CtlLock，复位期间 HwState 仍能过上面的闸门。
  //     ResetFromTimeout 返回之后到 RestartFromTimeout 之前（Tdr.Active）与引擎 RESETTING 时拒绝；再以等待 0 取 HwGate
  //     共享，排除持独占的复位、停引擎与挂起。选档线程与 0xE06 都经这里，判定只有这一份。锁序 CtlLock → HwGate。
  if (Dev->Eng != NULL) {
    PRKG_ENGINE Eng = Dev->Eng;

    if (Eng->Tdr.Active != 0 || Eng->State == RKGPU_ENGINE_RESETTING) {
      GpuClockSkipLog(Dev, GPU_CLK_SKIP_RESET, Mhz);
      RkgLockRelease(&Dev->CtlLock);
      return STATUS_DEVICE_BUSY;
    }
    KeEnterCriticalRegion();
    if (!ExAcquireResourceSharedLite(&Eng->HwGate, FALSE)) {
      KeLeaveCriticalRegion();
      GpuClockSkipLog(Dev, GPU_CLK_SKIP_HWGATE, Mhz);
      RkgLockRelease(&Dev->CtlLock);
      return STATUS_DEVICE_BUSY;
    }
    Gated = TRUE;
  }

  // 3. 750 档每次切换前核对 CPLL（别的组件可能改过它）；不通过改用 594，同一原因只写第一次
  if (New->Mux == GPU_CLK_MUX_CPLL) {
    ULONG C0 = GpuCruRd(Dev, CRU_CPLL_CON0);
    ULONG C1 = GpuCruRd(Dev, CRU_CPLL_CON1);
    ULONG C2 = GpuCruRd(Dev, CRU_CPLL_CON2);
    ULONG Mode = GpuCruRd(Dev, CRU_MODE_CON0);

    if (!GpuClkCpllOk(C0, C1, C2, Mode)) {
      Fallback = GpuClkFind(GPU_CLK_CPLL_FALLBACK_MHZ);
      if (!Dev->GpuClockCpllBad) {
        GpuLog('W', "clock switch: 750 MHz refused, CPLL CON0/1/2 %08x/%08x/%08x mode_con0 %08x is not 1500 MHz in integer "
               "PLL mode (%u kHz): using %u MHz instead", C0, C1, C2, Mode, GpuClkPllKhz(C0, C1), Fallback->Mhz);
      }
      Dev->GpuClockCpllBad = TRUE;
      New = Fallback;
    } else if (Dev->GpuClockCpllBad) {
      GpuLog('I', "clock switch: CPLL is 1500 MHz again, 750 MHz is usable");
      Dev->GpuClockCpllBad = FALSE;
    }
  }

  // 4. 按"新源配旧分频的频率是否高于目标"决定先后，再写 bit14 = 0。不关门控
  Start = GpuNowUs();
  Old = GpuCruRd(Dev, CRU_CLKSEL_CON158);
  DivFirstLocal = (ULONG)GpuClkDivFirst(Old, New);
  First = DivFirstLocal ? CRU_SEL158_DIV(New->Div) : CRU_SEL158_MUX(New->Mux);
  Second = DivFirstLocal ? CRU_SEL158_MUX(New->Mux) : CRU_SEL158_DIV(New->Div);
  GpuCruWr(Dev, CRU_CLKSEL_CON158, First);
  GpuCruWr(Dev, CRU_CLKSEL_CON158, Second);
  GpuCruWr(Dev, CRU_CLKSEL_CON158, CRU_SEL158_NORMAL_PATH);

  // 5. 读回核对：不一致就写回原值，记 'E'，本次加载不再调档
  Read = GpuCruRd(Dev, CRU_CLKSEL_CON158);
  if (!GpuClkSelMatches(Read, New)) {
    GpuCruWr(Dev, CRU_CLKSEL_CON158, GpuClkRestoreWord(Old));
    Dev->GpuClockStopped = TRUE;
    GpuLog('E', "clock switch: CLKSEL_CON158 %08x -> %08x, (& 0x40ff) = 0x%04x but %s needs 0x%04x: wrote back %08x, "
           "no more switching in this load", Old, Read, Read & CRU_SEL158_CHECK_MASK, New->Name,
           CRU_SEL158_WANT(New->Mux, New->Div), GpuClkRestoreWord(Old));
    if (Gated) {
      RkgHwGateRelease(Dev->Eng);
    }
    RkgLockRelease(&Dev->CtlLock);
    return STATUS_DEVICE_NOT_READY;
  }

  // 6. 记新的档位（下一次上电按它写）、实测耗时与换档日志。耗时只算成功的一次，NODEPERFDATA 报最大实测耗时（100 ns）
  Dev->GpuClockMhz = New->Mhz;
  {
    ULONG64 ElapsedUs = GpuNowUs() - Start;
    // GpuNowUs 的分辨率是 1 us：不足 1 us 的成功换档按 1 us 记，报 0 会被当成没有换过档。
    ULONG   Us = (ElapsedUs == 0) ? 1u : (ElapsedUs > 429496729u) ? 429496729u : (ULONG)ElapsedUs;
    ULONG   V = Us * 10u;

    if (V > Dev->GpuClockSwitch100ns) {
      Dev->GpuClockSwitch100ns = V;                  /* 字段是最大换档延迟，只增不减 */
    }
  }
  if (AppliedMhz != NULL) {
    *AppliedMhz = New->Mhz;
  }
  if (SelAfter != NULL) {
    *SelAfter = Read;
  }
  if (DivFirst != NULL) {
    *DivFirst = DivFirstLocal;
  }
  GpuLog('D', "clock switch: %u -> %lu MHz (%s), CLKSEL_CON158 %08x -> %08x (%s first), gates left open, %llu us",
         GpuSrcMhz(Old), New->Mhz, New->Name, Old, Read, DivFirstLocal ? "divider" : "mux", GpuNowUs() - Start);
  if (Gated) {
    RkgHwGateRelease(Dev->Eng);
  }
  RkgLockRelease(&Dev->CtlLock);
  return STATUS_SUCCESS;
}

// ---- 驱动侧上/下电 -----------------------------------------------------------------------------------------------------

_Use_decl_annotations_
NTSTATUS
GpuPowerSeqOff (PGPU_DEVICE Dev)
{
  ULONG    Last;
  ULONG    Polls;
  NTSTATUS St;

  // 先请求总线空闲，等 ack 和 idle；再断电，等 0x290 bit1 = 0；最后关四个门
  if ((GpuPmuRd(Dev, PMU_BISR_STATUS4) & PMU_GPU_REPAIR_BIT) != 0) {
    // 诊断（只读）：电源域还开着时记下两组 vop_mmu 的 STATUS 与出错 IOVA，交回记录据此写出
    //   "交回之前 GPU 断电时有没有组带着页错误"。不改下面的序列。
    RkgVopMmuNoteGpuPower(0u);
    GpuPmuWr(Dev, PMU_BUS_IDLE_SFTCON0, PMU_IDLE_REQUEST);
    St = GpuPollReg(&Dev->Pmu[PMU_BUS_IDLE_ACK0 / 4], PMU_GPU_BIT, PMU_GPU_BIT, PMU_TIMEOUT_US, FALSE, &Last, &Polls);
    GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "power off: idle request 10c<-%08x, ack 118=%08x after %u polls %s",
           PMU_IDLE_REQUEST, Last, Polls, NT_SUCCESS(St) ? "ok" : "TIMEOUT");
    if (NT_SUCCESS(St)) {
      St = GpuPollReg(&Dev->Pmu[PMU_BUS_IDLE_ST0 / 4], PMU_GPU_BIT, PMU_GPU_BIT, PMU_TIMEOUT_US, FALSE, &Last, &Polls);
      GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "power off: idle 120=%08x after %u polls %s", Last, Polls,
             NT_SUCCESS(St) ? "ok" : "TIMEOUT");
    }
    if (!NT_SUCCESS(St)) {
      GpuLog('E', "power off: GPU bus did not go idle: power domain LEFT ON (cutting power now could hang the bus)");
      GpuLogSnapshot(Dev, "power off idle timeout");   // 任一步超时记下所有状态寄存器（只读 PMU/CRU）
      return STATUS_IO_TIMEOUT;
    }
    GpuPmuWr(Dev, PMU_PWR_GATE_SFTCON0, PMU_PWR_OFF);
    St = GpuPollReg(&Dev->Pmu[PMU_BISR_STATUS4 / 4], PMU_GPU_REPAIR_BIT, 0, PMU_TIMEOUT_US, FALSE, &Last, &Polls);
    GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "power off: 14c<-%08x, 290=%08x 180=%08x after %u polls %s", PMU_PWR_OFF, Last,
           GpuPmuRd(Dev, PMU_PWR_GATE_ST0), Polls, NT_SUCCESS(St) ? "ok" : "TIMEOUT");
    if (!NT_SUCCESS(St)) {
      GpuLogSnapshot(Dev, "power off pwr timeout");
      return STATUS_IO_TIMEOUT;
    }
  } else {
    GpuLog('I', "power off: GPU domain already off (290=%08x)", GpuPmuRd(Dev, PMU_BISR_STATUS4));
  }
  GpuCruWr(Dev, CRU_GATE_CON66, CRU_GATE66_CLOSE);
  GpuLog('I', "power off: gate66<-%08x, now %08x", CRU_GATE66_CLOSE, GpuCruRd(Dev, CRU_GATE_CON66));
  return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS
GpuPowerSeqOn (PGPU_DEVICE Dev)
{
  ULONG    V;
  ULONG    V67;
  ULONG    Stray66;
  ULONG    Stray67;
  ULONG    Last;
  ULONG    Polls;
  NTSTATUS St;
  ULONG    G66;
  int      DivFirst;
  const GPU_CLK_SEL *Clk;

  // P1：频率（StartDevice 选定的 Dev->GpuClockMhz；StartDevice 冷启动、D3 后的 D0 都经这里，TDR 的软/硬复位不访问时钟）。
  //   ① 750 档（CPLL/2）启用前核对 CPLL = 1500 MHz（gpuclk.h GpuClkCpllOk），不符 → 退回 594 并 'W'，之后的上电也用 594。
  //   ② 先关四个门（0x00D200D2）再改源/分频：门关着，改的过程中出什么波形都到不了 GPU。冷启动时固件留下的门是开的
  //      （开发板实测 gate66 = 00000004，GPU 域断电），D3 后的 D0 门已由 GpuPowerSeqOff 关上。P2 再开门。
  //   ③ 分频与选源的先后照 clk_composite_set_rate_and_parent（gpuclk.h GpuClkDivFirst），最后切普通路径（bit14 = 0），
  //      与 BL31 clk_gpu_set_rate() 的三笔写同形（TF-A rk3588_clk.c:990-998）。
  Clk = GpuClkFind(Dev->GpuClockMhz);
  if (Clk == NULL) {
    Clk = &GpuClkTable[0];                             // 还没选（GPU_DEVICE 清零）：按 198 MHz 档写
  }
  if (Clk->Mux == GPU_CLK_MUX_CPLL) {
    ULONG C0 = GpuCruRd(Dev, CRU_CPLL_CON0);
    ULONG C1 = GpuCruRd(Dev, CRU_CPLL_CON1);
    ULONG C2 = GpuCruRd(Dev, CRU_CPLL_CON2);
    ULONG Mode = GpuCruRd(Dev, CRU_MODE_CON0);
    BOOLEAN Ok = (BOOLEAN)GpuClkCpllOk(C0, C1, C2, Mode);

    GpuLog(Ok ? 'I' : 'W', "power P1: CPLL check for %s: CON0/1/2 %08x/%08x/%08x mode_con0 %08x (mode %lu, %u kHz, k %lu, pwrdown %lu) "
           "%s", Clk->Name, C0, C1, C2, Mode, (Mode >> 8) & 3, GpuClkPllKhz(C0, C1), C2 & 0xFFFF, (C1 >> 13) & 1,
           Ok ? "= 1500 MHz: ok" : "is not 1500 MHz in PLL mode: falling back to GPLL/2 = 594 MHz");
    if (!Ok) {
      Clk = GpuClkFind(GPU_CLK_CPLL_FALLBACK_MHZ);
      Dev->GpuClockMhz = Clk->Mhz;                     // 之后的 D0 与 QAI 都按 594
    }
    // 把本次上电的核对结果记进同一标志，选档线程据此把上限档压到 594（否则每 50 ms 重试一次 750）。
    // 每次上电重新核对，CPLL 恢复后下一次上电即可再用 750 档。
    Dev->GpuClockCpllBad = Ok ? FALSE : TRUE;
  }
  V = GpuCruRd(Dev, CRU_CLKSEL_CON158);
  G66 = GpuCruRd(Dev, CRU_GATE_CON66);
  if ((G66 & CRU_GATE66_GPU_BITS) != CRU_GATE66_GPU_BITS) {
    GpuCruWr(Dev, CRU_GATE_CON66, CRU_GATE66_CLOSE);
  }
  DivFirst = GpuClkDivFirst(V, Clk);
  GpuCruWr(Dev, CRU_CLKSEL_CON158, DivFirst ? CRU_SEL158_DIV(Clk->Div) : CRU_SEL158_MUX(Clk->Mux));
  GpuCruWr(Dev, CRU_CLKSEL_CON158, DivFirst ? CRU_SEL158_MUX(Clk->Mux) : CRU_SEL158_DIV(Clk->Div));
  GpuCruWr(Dev, CRU_CLKSEL_CON158, CRU_SEL158_NORMAL_PATH);
  Last = GpuCruRd(Dev, CRU_CLKSEL_CON158);
  if ((Last & CRU_SEL158_CHECK_MASK) != CRU_SEL158_WANT(Clk->Mux, Clk->Div)) {
    GpuLog('E', "power P1: CLKSEL_CON158 %08x -> %08x, (& 0x40FF) != 0x%04x (%s): GPU clocks left gated", V, Last,
           CRU_SEL158_WANT(Clk->Mux, Clk->Div), Clk->Name);
    return STATUS_DEVICE_NOT_READY;
  }
  GpuLog('I', "power P1: CLKSEL_CON158 %08x (~%u MHz) -> %08x = %s = %u MHz (%s first; gate66 %08x -> %08x while switching); "
         "CLKSEL_CON159 %08x", V, GpuSrcMhz(V), Last, Clk->Name, Clk->Mhz, DivFirst ? "divider" : "mux", G66,
         GpuCruRd(Dev, CRU_GATE_CON66), GpuCruRd(Dev, CRU_CLKSEL_CON159));

  // P2：开 clk_gpu_src/clk_gpu/coregroup/stacks 四个门（0x00D20000）；bit3、bit8..14、GATE_CON67 bit2/3 若是 1 就单独打开
  V = GpuCruRd(Dev, CRU_GATE_CON66);
  GpuCruWr(Dev, CRU_GATE_CON66, CRU_GATE66_OPEN);
  Last = GpuCruRd(Dev, CRU_GATE_CON66);
  V67 = GpuCruRd(Dev, CRU_GATE_CON67);
  Stray66 = Last & CRU_GATE66_STRAY_MASK;
  Stray67 = V67 & CRU_GATE67_CHECK_MASK;
  if (Stray66 != 0) {
    GpuLog('W', "power P2: gate66 bits %04x closed (Linux never saw that); opening them", Stray66);
    GpuCruWr(Dev, CRU_GATE_CON66, Stray66 << 16);
  }
  if (Stray67 != 0) {
    GpuLog('W', "power P2: gate67 bits %04x closed; opening them", Stray67);
    GpuCruWr(Dev, CRU_GATE_CON67, Stray67 << 16);
  }
  Last = GpuCruRd(Dev, CRU_GATE_CON66);
  V67 = GpuCruRd(Dev, CRU_GATE_CON67);
  if ((Last & CRU_GATE66_CHECK_MASK) != 0 || (V67 & CRU_GATE67_CHECK_MASK) != 0) {
    GpuLog('E', "power P2: gate66 %08x -> %08x gate67 %08x: GPU clocks still gated; closing again", V, Last, V67);
    GpuCruWr(Dev, CRU_GATE_CON66, CRU_GATE66_CLOSE);
    return STATUS_DEVICE_NOT_READY;
  }
  GpuLog('I', "power P2: gate66 %08x -> %08x, gate67 %08x: clocks open", V, Last, V67);

  // P3：PMU 上电（pm-domains.c rockchip_do_pmu_set_power_domain()：0x14C <- 0x00010000，等 0x290 bit1，10 ms）
  GpuLogPersist();                                   // 风险点：电源域切换
  V = GpuPmuRd(Dev, PMU_BISR_STATUS4);
  if ((V & PMU_GPU_REPAIR_BIT) == 0) {
    GpuPmuWr(Dev, PMU_PWR_GATE_SFTCON0, PMU_PWR_ON);
    St = GpuPollReg(&Dev->Pmu[PMU_BISR_STATUS4 / 4], PMU_GPU_REPAIR_BIT, PMU_GPU_REPAIR_BIT, PMU_TIMEOUT_US, FALSE,
                    &Last, &Polls);
    if (!NT_SUCCESS(St)) {
      GpuLog('E', "power P3: 14c<-%08x but 290=%08x (180=%08x) after %u polls / 10 ms: powering off again",
             PMU_PWR_ON, Last, GpuPmuRd(Dev, PMU_PWR_GATE_ST0), Polls);
      GpuLogSnapshot(Dev, "power P3 timeout");          // 超时现场（回退之前，只读 PMU/CRU）
      // 回退：断电后同样等 0x290 bit1 = 0（10 ms）再关门
      // （pm-domains.c rockchip_do_pmu_set_power_domain()：readx_poll_timeout_atomic(is_on == on, 0, 10000)）。
      // 总线空闲请求此时还没撤（P4 未做），不再发空闲请求；等不到也照样关门（同 rockchip_pd_power() 的 out: 路径）。
      GpuPmuWr(Dev, PMU_PWR_GATE_SFTCON0, PMU_PWR_OFF);
      St = GpuPollReg(&Dev->Pmu[PMU_BISR_STATUS4 / 4], PMU_GPU_REPAIR_BIT, 0, PMU_TIMEOUT_US, FALSE, &Last, &Polls);
      GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "power P3 rollback: 14c<-%08x, 290=%08x 180=%08x after %u polls %s",
             PMU_PWR_OFF, Last, GpuPmuRd(Dev, PMU_PWR_GATE_ST0), Polls, NT_SUCCESS(St) ? "ok" : "TIMEOUT");
      GpuCruWr(Dev, CRU_GATE_CON66, CRU_GATE66_CLOSE);
      return STATUS_IO_TIMEOUT;
    }
    GpuLog('I', "power P3: 14c<-%08x, 290 %08x -> %08x after %u polls, 180=%08x", PMU_PWR_ON, V, Last, Polls,
           GpuPmuRd(Dev, PMU_PWR_GATE_ST0));
  } else {
    GpuLog('I', "power P3: GPU domain already on (290=%08x)", V);
  }

  // P4：撤总线空闲（pm-domains.c rockchip_pmu_set_idle_request(pd, false)：0x10C <- 0x00010000，等 ack、等 idle 各 10 ms）
  GpuLogPersist();                                   // 风险点：GPU 总线接入
  GpuPmuWr(Dev, PMU_BUS_IDLE_SFTCON0, PMU_IDLE_RELEASE);
  St = GpuPollReg(&Dev->Pmu[PMU_BUS_IDLE_ACK0 / 4], PMU_GPU_BIT, 0, PMU_TIMEOUT_US, FALSE, &Last, &Polls);
  GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "power P4: 10c<-%08x, ack 118=%08x after %u polls %s", PMU_IDLE_RELEASE, Last,
         Polls, NT_SUCCESS(St) ? "ok" : "TIMEOUT");
  if (NT_SUCCESS(St)) {
    St = GpuPollReg(&Dev->Pmu[PMU_BUS_IDLE_ST0 / 4], PMU_GPU_BIT, 0, PMU_TIMEOUT_US, FALSE, &Last, &Polls);
    GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "power P4: idle 120=%08x after %u polls %s", Last, Polls,
           NT_SUCCESS(St) ? "ok" : "TIMEOUT");
  }
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "power P4: bus idle not released: rolling back");
    GpuLogSnapshot(Dev, "power P4 timeout");            // 超时现场（回退之前，只读 PMU/CRU）
    (VOID)GpuPowerSeqOff(Dev);
    return STATUS_IO_TIMEOUT;
  }
  RkgVopMmuNoteGpuPower(1u);                         // 诊断（只读）：GPU 总线接回那一刻两组 vop_mmu 的读数
  return STATUS_SUCCESS;
}

// ---- 中断资源与单入口 ISR ----------------------------------------------------------------------------------------------

// AddDevice 就把三路基址定死（job、mmu、gpu）：
// 单入口 ISR 固定按这个顺序读，不依赖 dxgkrnl 连上几路、按什么顺序连
_Use_decl_annotations_
VOID
GpuIrqInitLines (PGPU_DEVICE Dev)
{
  static const ULONG Base[RK3588GPU_IRQ_COUNT] = { JOB_INT_BASE, MMU_INT_BASE, GPU_INT_BASE };   // job、mmu、gpu
  ULONG              i;

  for (i = 0; i < RK3588GPU_IRQ_COUNT; i++) {
    Dev->Irq[i].Base = Base[i];
    Dev->Irq[i].Pending = 0;
    Dev->Irq[i].Seen = 0;
    Dev->Irq[i].Info.Mask = 0;
  }
}

// StartDevice 解析翻译后资源表时按 _CRS 顺序（job、mmu、gpu）登记。WDDM 下中断由
// dxgkrnl 连接，这里不建任何对象。DXGK_DEVICE_INFO 只给翻译后资源表：Gsiv 记翻译后的 u.Interrupt.Vector（第 0 段记的是 raw
// 描述符里的 GSIV；ARM64 GIC 上两者是否相同未确认），Vector 同值，Irql/Flags 照搬
_Use_decl_annotations_
VOID
GpuIrqRecordResource (PGPU_DEVICE Dev, ULONG Index, PCM_PARTIAL_RESOURCE_DESCRIPTOR Trans)
{
  static const ULONG Gsiv[RK3588GPU_IRQ_COUNT] = { GPU_GSIV_JOB, GPU_GSIV_MMU, GPU_GSIV_GPU };
  GPU_IRQ           *Irq = &Dev->Irq[Index];

  Irq->Info.Gsiv    = Trans->u.Interrupt.Vector;
  Irq->Info.Vector  = Trans->u.Interrupt.Vector;
  Irq->Info.Irql    = Trans->u.Interrupt.Level;
  Irq->Info.Flags   = Trans->Flags;
  GpuLog(Irq->Info.Gsiv == Gsiv[Index] ? 'I' : 'W', "irq %s: translated vector %u (gsiv expected %u) irql %u affinity %llx %s",
         GpuIrqName[Index], Irq->Info.Vector, Gsiv[Index], Irq->Info.Irql, (ULONG64)Trans->u.Interrupt.Affinity,
         (Trans->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? "edge" : "level");
}

/* dispmprt.h 的 DxgkDdiInterruptRoutine（DIRQL，头注 HIGH_LEVEL）：
   线中断 MessageNumber 恒 0，靠自己读 3 个 INT_STAT 分辨来源；三路都在同一个 ISR 里读，dxgkrnl 连上几路都正确。
   多路线中断可能在不同 CPU 并发进来：Pending 用 InterlockedOr、计数用 Interlocked。只调 DxgkCbQueueDpc。 */
BOOLEAN
RkgDxgkInterruptRoutine (IN_CONST_PVOID MiniportDeviceContext, IN_ULONG MessageNumber)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;
  ULONG       Who = (MessageNumber < RK3588GPU_IRQ_COUNT) ? MessageNumber : 0;   // 认不出来源的计数记在这一路
  ULONG       Any = 0;
  ULONG       i;
  ULONG64     Qpc;
  BOOLEAN     DispIrq;
  BOOLEAN     VidIrq;
  BOOLEAN     Av1Irq;
  BOOLEAN     VencIrq;
  BOOLEAN     Venc1Irq;
  BOOLEAN     Dec1Irq;
  BOOLEAN     V121Irq;
  BOOLEAN     JpgdIrq;
  BOOLEAN     JpegeIrq;
  BOOLEAN     Rga0Irq;
  BOOLEAN     Rga1Irq;
  BOOLEAN     IepIrq;
  BOOLEAN     OtherIrq;                              // 显示或视频的任一分支已认领本次中断

  RkgDiagCountDdi(Dev, RKG_DDI_INTERRUPT_ROUTINE);
  // 显示中断必须在 HwOn 判断之前认领。VOP2 与 GPU 不同电源域，GPU 断电时 VOP2 中断仍会来；
  // 放到 HwOn 之后会被当成"断电时的中断"丢掉。RkgDispIsr 只读 STATUS、清自己的源、计数、QueueDpc；
  // 没有显示上下文时立即返回 FALSE，缺省路径与起点相同。
  DispIrq = RkgDispIsr(Dev);
  // 视频的二十七路中断（vdec0 与它的 IOMMU 两路、AV1 解码器与它的 VSI 两路、编码核 0 与它的两组 IOMMU 三路、编码核 1
  // 与它的两组 IOMMU 三路、vdec1 与它的 IOMMU 两路、VDPU121 与它的 IOMMU 两路、rkjpegd 与它的 IOMMU 两路、VEPU121
  // 四核各一路与各自 IOMMU 一路的八路、RGA3 两核各一路的两路、IEP2 与它的 IOMMU 共用的一路）与显示分支
  // 同一位置：视频与 GPU 也不在同一个电源域。
  // RkgVidIsr 在"视频在运行"为假时立即返回 FALSE、不读视频寄存器；随后 RkgVidAv1Isr 在"AV1 在运行"为假时同样立即
  // 返回 FALSE、不读 AV1 与 VSI 的寄存器；RkgVidVencIsr 在"编码在运行"为假时同样立即返回 FALSE、不读编码核 0 与
  // 它的 IOMMU 组窗口；RkgVidVenc1Isr 在"编码核 1 在运行"为假时同样立即返回 FALSE、不读核 1 的两块窗口；随后
  // RkgVidVdec1Isr 在"vdec1 在运行"为假时同样立即返回 FALSE、不读 vdec1 窗口，RkgVidV121Isr 在"VDPU121 在运行"
  // 为假时、RkgVidJpgdIsr 在"rkjpegd 在运行"为假时同样立即返回 FALSE、不读各自的窗口；RkgVidJpegeIsr 按核循环，
  // 只读"在运行"为真的那一核的窗口；RkgVidRga3Isr 按中断索引 24、25 各调一次（核 0、核 1），本核"在运行"为假时
  // 同样立即返回 FALSE、不读它的窗口；RkgVidIep2Isr 在"IEP2 在运行"为假时同样立即返回 FALSE、不读 IEP2 的窗口与它的
  // IOMMU。认领的分支
  // 已经清源、记位并排了 DPC。理由见 docs\video\platform\interrupts\design.md。
  VidIrq = RkgVidIsr(Dev);
  Av1Irq = RkgVidAv1Isr(Dev);
  VencIrq = RkgVidVencIsr(Dev);
  Venc1Irq = RkgVidVenc1Isr(Dev);
  Dec1Irq = RkgVidVdec1Isr(Dev);
  V121Irq = RkgVidV121Isr(Dev);
  JpgdIrq = RkgVidJpgdIsr(Dev);
  JpegeIrq = RkgVidJpegeIsr(Dev);
  Rga0Irq = RkgVidRga3Isr(Dev, 0u);     // 索引 24：核 0 与它的 IOMMU
  Rga1Irq = RkgVidRga3Isr(Dev, 1u);     // 索引 25：核 1 与它的 IOMMU
  IepIrq = RkgVidIep2Isr(Dev);          // 索引 26：IEP2 与它的 IOMMU（一路两个来源）
  // 上面各分支的认领合成一个量，下面两处"GPU 三路没有位"的返回用同一个判断：新增分支只改这一行，两处不会不一致。
  OtherIrq = (BOOLEAN)(DispIrq || VidIrq || Av1Irq || VencIrq || Venc1Irq || Dec1Irq || V121Irq || JpgdIrq || JpegeIrq ||
                       Rga0Irq || Rga1Irq || IepIrq);
  // 断电（或 BROKEN）时绝不读 GPU 寄存器：会挂总线 / SError
  if (!Dev->HwOn) {
    if (OtherIrq) {
      return TRUE;                                   // VOP2 或视频已认领并排了 DPC，不按 GPU 中断记账
    }
    InterlockedIncrement(&Dev->Diag.IsrWhileOff[Who]);
    InterlockedIncrement((volatile LONG *)&Dev->Irq[Who].Info.WhileOff);
    return FALSE;
  }
  for (i = 0; i < RK3588GPU_IRQ_COUNT; i++) {        // 固定顺序 job、mmu、gpu
    GPU_IRQ *Irq = &Dev->Irq[i];
    ULONG    Stat = GpuRd(Dev, Irq->Base + INT_STAT);

    if (Stat == 0) {
      continue;
    }
    GpuWr(Dev, Irq->Base + INT_CLEAR, Stat);         // 电平线立刻撤销
    InterlockedOr((volatile LONG *)&Irq->Pending, (LONG)Stat);
    InterlockedIncrement64((volatile LONG64 *)&Irq->Info.IsrCount);
    InterlockedIncrement(&Dev->Diag.IsrClaimed[i]);
    Irq->Info.LastStat = Stat;
    Irq->Info.LastIsrTime = KeQueryInterruptTimePrecise(&Qpc);
    Any |= Stat;
  }
  if (Any == 0) {
    if (OtherIrq) {
      return TRUE;                                   // 本次只有 VOP2 或视频的中断（已 QueueDpc）
    }
    InterlockedIncrement(&Dev->Diag.IsrNotOurs[Who]);
    InterlockedIncrement((volatile LONG *)&Dev->Irq[Who].Info.NotOurs);
    return FALSE;                                    // INT_STAT 全 0：已被并发的另一次 ISR 认领（三条线在 SSDT 里都是 Exclusive，不共享）
  }
  (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  return TRUE;
}

static VOID
GpuLogAsFaults (PGPU_DEVICE Dev, ULONG Bits)
{
  ULONG As;

  for (As = 0; As < GPU_AS_COUNT; As++) {
    if (Bits & (1u << As)) {
      ULONG   St    = GpuRd(Dev, AS_FAULTSTATUS(As));
      ULONG64 Addr  = GpuRd64(Dev, AS_FAULTADDRESS(As));
      ULONG64 Extra = GpuRd64(Dev, AS_FAULTEXTRA(As));
      // panthor_mmu.c panthor_mmu_irq_handler()：[7:0] 异常码，[9:8] 访问类型，bit10 decoder/slave，[31:16] source id
      // 页错误位置着而 FAULTSTATUS 为 0：参考（panthor_mmu_irq_handler）对这种读数没有单独的处理，原因未查明；
      // 这一类记 'W'，不发 ETW 事件。IRQ_TEST 的 MMU 一路触发的是命令完成位，到不了这里。
      // 行尾是来源编号的细分（核编号、微 TLB 位、内部请求者，表见 pfscene.h）。
      RKG_PFS_FAULT_SRC Src;

      RkgPfsFaultDecode(St, &Src);
      GpuLog(St ? 'E' : 'W', "mmu: AS%u fault status=%08x (exception 0x%02x, access %u, %s, source 0x%04x) addr=%016llx extra=%016llx; "
             "core %u (%s) utlb %u requester %u (%s) access %s", As, St, St & 0xFF, (St >> 8) & 3,
             (St & 0x400) ? "decoder" : "slave", St >> 16, Addr, Extra, Src.Core, RkgPfsCoreTypeName(Src.Core), Src.Utlb,
             Src.Requester, RkgPfsRequesterName(&Src), RkgPfsAccessName(Src.Access));
      // DPC 里只写一次事件（不分配、不拿可能睡眠的锁）。status = 0 的那一类不是页错误，只进日志。
      if (St != 0) {
        RkgEtwMmuFault(As, St, Addr, Extra);
      }
    }
  }
}

// 引擎态 DPC 日志限速——引擎不在 OFF 时，三个 DPC 合计每秒最多 GPU_IRQ_LOG_PER_SEC 行
// "irq %s"（每次 VM_BIND 清缓存、每个作业完成都会来一次中断）；多出来的只计数，下一秒第一行之前补一行省略数。
// 只有一个 dxgkrnl DPC 回调（RkgDxgkDpcRoutine）；并发只来自多路 ISR 与 DPC 的交错：只用 Interlocked，
// 窗口切换时的竞态最多多放/少放一两行，不影响正确性。
#define GPU_IRQ_LOG_PER_SEC 16
static volatile LONG64 mIrqLogSec;                   // 当前窗口（开机秒）
static volatile LONG   mIrqLogCount;                 // 本窗口已记行数
static volatile LONG   mIrqLogDropped;               // 本窗口被省略的行数

static BOOLEAN
GpuIrqLogAllow (VOID)
{
  LONG64 Sec = (LONG64)(GpuNowUs() / 1000000u);
  LONG64 Cur = mIrqLogSec;
  LONG   Dropped;

  if (Sec != Cur && InterlockedCompareExchange64(&mIrqLogSec, Sec, Cur) == Cur) {
    InterlockedExchange(&mIrqLogCount, 0);
    Dropped = InterlockedExchange(&mIrqLogDropped, 0);
    if (Dropped != 0) {
      GpuLog('D', "irq: %ld engine-state irq log lines suppressed in the last window", Dropped);
    }
  }
  if (InterlockedIncrement(&mIrqLogCount) <= GPU_IRQ_LOG_PER_SEC) {
    return TRUE;
  }
  InterlockedIncrement(&mIrqLogDropped);
  return FALSE;
}

// 一路中断的 DPC 处理：取位之后转发调度线程、日志限速、第 0 段 GPU/MMU/JOB 处理
static VOID
GpuIrqDpcLine (PGPU_DEVICE Dev, ULONG Index, ULONG Bits)
{
  BOOLEAN     Eng;

  // 合并 Seen 之后把引擎态的 JOB 位（CSG + GLOBAL）、MMU 的 AS 故障位转给调度线程
  // （engine.c RkgEngineOnIrq：只在 EvtLock 下记位 + KeSetEvent，DISPATCH 可调；引擎 OFF 时返返回 FALSE、什么都不做）。
  // GLB_IDLE 应答、GPU_FAULT 等日志仍由下面第 0 段原样处理。
  Eng = RkgEngineOnIrq(Dev, Index, Bits);
  if (RkgEng(Dev)->State == RKGPU_ENGINE_OFF || GpuIrqLogAllow()) {
    GpuLog('D', "irq %s 0x%08x", GpuIrqName[Index], Bits);
  }
  if (ExAcquireRundownProtection(&Dev->HwRundown)) { // 拆除开始后无法获得：不读写寄存器
    switch (Index) {
    case RK3588GPU_IRQ_GPU:
      if (Bits & GPU_IRQ_FAULT) {
        GpuLog('E', "gpu: GPU_FAULT status=%08x addr=%016llx", GpuRd(Dev, GPU_FAULT_STATUS), GpuRd64(Dev, GPU_FAULT_ADDR));
      }
      if (Bits & GPU_IRQ_PROTM_FAULT) {
        GpuLog('E', "gpu: PROTM_FAULT");
      }
      break;
    case RK3588GPU_IRQ_MMU:
      GpuLogAsFaults(Dev, Bits & MMU_INT_FAULT_MASK);
      break;
    case RK3588GPU_IRQ_JOB:
      if (Bits & JOB_INT_GLOBAL_IF) {
        GpuIfaceGlbEvents(Dev);                      // GLB_IDLE 应答
      }
      if ((Bits & ~JOB_INT_GLOBAL_IF) && !Eng) {   // 引擎已接收的 CSG 位是正常事件，不报"第 0 段不该有"
        // 引擎不在 READY（!Eng 即 OFF），而且本次加载里启动过（Generation 不为 0）
        // 时，CSG 位是 STOP 的 TERMINATE ack 之类的迟到中断，记 'D'；从没启动过引擎时仍按第 0 段的意外记 'W'。
        if (RkgEng(Dev)->Generation != 0) {
          GpuLog('D', "job: CSG interface bits 0x%08x while the engine is not READY (gen %lu: late ack after STOP, or irqtest)",
                 Bits & ~JOB_INT_GLOBAL_IF, RkgEng(Dev)->Generation);
        } else {
          GpuLog('W', "job: CSG interface bits 0x%08x (unexpected in stage 0)", Bits & ~JOB_INT_GLOBAL_IF);
        }
      }
      break;
    default:
      break;
    }
    ExReleaseRundownProtection(&Dev->HwRundown);
  }
}

/* dispmprt.h 的 DxgkDdiDpcRoutine（DISPATCH）：三路逐个 InterlockedExchange 取走
   Pending、并进 Seen（不依赖同步例程），有位的路走第 0 段处理并唤醒 IrqEvent 的等待者；末尾必调 DxgkCbNotifyDpc
   （VidSch 在这里处理 ISR 与同步例程里报的 NotifyInterrupt；即便本次没有位也调） */
VOID
RkgDxgkDpcRoutine (IN_CONST_PVOID MiniportDeviceContext)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;
  ULONG       Bits[RK3588GPU_IRQ_COUNT];
  ULONG       Any = 0;
  ULONG       i;

  RkgDiagCountDdi(Dev, RKG_DDI_DPC_ROUTINE);
  InterlockedIncrement(&Dev->Diag.Dpc);
  for (i = 0; i < RK3588GPU_IRQ_COUNT; i++) {
    Bits[i] = (ULONG)InterlockedExchange((volatile LONG *)&Dev->Irq[i].Pending, 0);
    if (Bits[i] != 0) {
      InterlockedOr((volatile LONG *)&Dev->Irq[i].Seen, (LONG)Bits[i]);
      Any |= Bits[i];
    }
  }
  for (i = 0; i < RK3588GPU_IRQ_COUNT; i++) {
    if (Bits[i] != 0) {
      GpuIrqDpcLine(Dev, i, Bits[i]);
    }
  }
  if (Any != 0) {
    KeSetEvent(&Dev->IrqEvent, IO_NO_INCREMENT, FALSE);
  }
  // 显示源待报的垂直同步并入本次 DPC；RkgDispDpc 只上报、不写日志（每个 VSYNC 都走）。
  RkgDispDpc(Dev);
  // 视频的两路中断：解码并按原因写日志与计数（同一原因只写第一次，之后只计数）。
  // 作业的完成判定与下一个作业的启动在 vdec.c 的 RkgVidJobDpc 里，排在前面：它取走 0x380 的待处理位、判定作业，
  // 并把读数放进 VidJobTakeVdec0；下面这一行只计那个字段（一份位只判一次、只计一次）。
  RkgVidJobDpc(Dev);
  RkgVidDpc(Dev);
  // AV1 的两路中断：解码并按原因写日志与计数（同一原因只写第一次，之后只计数），再把同一份位交给引擎 1 的判定
  // （RkgVidAv1JobDpc：完成判定、上报与下一个作业的启动）；vdec0 的两个分支不动。
  RkgVidAv1Dpc(Dev);
  // 编码核 0 的三路中断：解码 0x02C 与两组 INT_STATUS 并按原因写日志与计数（同一原因只写第一次，之后只计数），
  // 再把同一份读数交给引擎 2 的完成判定（vdec.c 的 RkgVidVencJobDpc）
  RkgVidVencDpc(Dev);
  // 编码核 1 的三路中断：解码 0x02C 与两组 INT_STATUS 并按原因写日志与计数（同一原因只写第一次，之后只计数），
  //   再把同一份读数交给引擎 4 的完成判定（vdec.c 的 RkgVidVenc1JobDpc）
  RkgVidVenc1Dpc(Dev);
  // vdec1 的两路中断没有单独的一行：上面的 RkgVidJobDpc 是它们待处理位唯一的取走者（判定、计数与日志都在那里）
  // VDPU121 的两路中断：解码 0x4DC 与一组 INT_STATUS 并按原因写日志与计数（同一原因只写第一次）。VDPU121 还没有
  //   接入引擎，这一份位只计数；接入之后由引擎的完成判定先取走
  RkgVidV121Dpc(Dev);
  // rkjpegd 的两路中断：0x004 与一组 INT_STATUS 的待处理位由上面的 RkgVidJobDpc 末尾（vidJpgdJobDpc）取走、交引擎 6
  //   的完成判定并交接计数；这一行只计交接过来的那一份（同一原因只写第一次）
  RkgVidJpgdDpc(Dev);
  // VEPU121 四核的八路中断：每核 0x1B4 与一组 INT_STATUS 的待处理位由上面的 RkgVidJobDpc 末尾（vidJpegeJobDpc）取走、
  //   交引擎 7～10 各自的完成判定并交接计数；这一行只计交接过来的那一份（同一原因只写第一次）
  RkgVidJpegeDpc(Dev);
  Dev->Iface.DxgkCbNotifyDpc(Dev->DxgkDeviceHandle);
}

// HwOn 只在"与 ISR 互斥"的地方改：置位前先 ReInitialize rundown；清零后等所有持有者离开。
// 互斥经 RkgDxgkSynchronize 的同步例程；中断不在（没存回调表或回调失败）时直接改。rundown 的等待留在同步例程外（PASSIVE 部分）。
_Use_decl_annotations_
VOID
GpuSetHwOn (PGPU_DEVICE Dev, BOOLEAN On)
{
  GPU_HWON_CTX C;

  C.Dev = Dev;
  C.On = On;
  if (On) {
    if (Dev->HwOn) {
      return;
    }
    ExReInitializeRundownProtection(&Dev->HwRundown);
    if (!Dev->IrqConnected || !RkgDxgkSynchronize(Dev, GpuSyncSetHwOn, &C)) {
      Dev->HwOn = TRUE;
    }
  } else {
    if (!Dev->HwOn) {
      return;
    }
    if (!Dev->IrqConnected || !RkgDxgkSynchronize(Dev, GpuSyncSetHwOn, &C)) {
      Dev->HwOn = FALSE;
    }
    ExWaitForRundownProtectionRelease(&Dev->HwRundown);
  }
}

_Use_decl_annotations_
VOID
GpuSetMask (PGPU_DEVICE Dev, ULONG Index, ULONG Mask)
{
  Dev->Irq[Index].Info.Mask = Mask;
  GpuWr(Dev, Dev->Irq[Index].Base + INT_MASK, Mask);
}

_Use_decl_annotations_
VOID
GpuSetMasks (PGPU_DEVICE Dev, ULONG GpuMask, ULONG MmuMask, ULONG JobMask)
{
  GpuSetMask(Dev, RK3588GPU_IRQ_GPU, GpuMask);
  GpuSetMask(Dev, RK3588GPU_IRQ_MMU, MmuMask);
  GpuSetMask(Dev, RK3588GPU_IRQ_JOB, JobMask);
}

_Use_decl_annotations_
VOID
GpuReprogramMasks (PGPU_DEVICE Dev)
{
  ULONG i;

  for (i = 0; i < RK3588GPU_IRQ_COUNT; i++) {
    GpuWr(Dev, Dev->Irq[i].Base + INT_MASK, Dev->Irq[i].Info.Mask);
  }
}

// ISR 用 InterlockedOr 置 Pending、DPC 用 InterlockedExchange 取——这里同样只用原子操作清位与读位，
// 不再进中断锁（语义同第 0 段：触发硬件前先清掉自己要等的位）
_Use_decl_annotations_
VOID
GpuArmWait (PGPU_DEVICE Dev, ULONG Index, ULONG Bits)
{
  InterlockedAnd((volatile LONG *)&Dev->Irq[Index].Seen, (LONG)~Bits);
  InterlockedAnd((volatile LONG *)&Dev->Irq[Index].Pending, (LONG)~Bits);
  KeClearEvent(&Dev->IrqEvent);
}

_Use_decl_annotations_
ULONG
GpuSeen (PGPU_DEVICE Dev, ULONG Index)
{
  return (ULONG)InterlockedOr((volatile LONG *)&Dev->Irq[Index].Seen, 0);
}

// 等 Bits（全部）出现：先看 ISR 记下的 Seen（ByIrq = 1），再看 INT_RAWSTAT（ByIrq = 0）——中断模式下 ISR 会先清掉
// RAWSTAT，不能只看 RAWSTAT。屏蔽位里有 Bits 时睡在 IrqEvent 上，否则按 GpuPollReg 的节奏轮询。
// RAWSTAT 先出现而 ISR 还没来：再给 ISR 2 ms，仍没来就算轮询看到的（ByIrq = 0），并用 INT_CLEAR 清掉。
_Use_decl_annotations_
NTSTATUS
GpuWaitIrq (PGPU_DEVICE Dev, ULONG Index, ULONG Bits, ULONG TimeoutMs, PULONG ByIrq)
{
  GPU_IRQ      *Irq = &Dev->Irq[Index];
  BOOLEAN       IrqMode = Dev->IrqConnected && ((Irq->Info.Mask & Bits) == Bits);
  ULONG64       Start = GpuNowUs();
  ULONG64       Grace = 0;
  ULONG64       El;
  LARGE_INTEGER OneMs;
  ULONG         Raw;

  *ByIrq = 0;
  OneMs.QuadPart = -10000;
  for (;;) {
    if (IrqMode && (GpuSeen(Dev, Index) & Bits) == Bits) {
      *ByIrq = 1;
      return STATUS_SUCCESS;
    }
    Raw = GpuRd(Dev, Irq->Base + INT_RAWSTAT);
    El = GpuNowUs() - Start;
    if ((Raw & Bits) == Bits) {
      if (!IrqMode) {
        GpuWr(Dev, Irq->Base + INT_CLEAR, Bits);
        return STATUS_SUCCESS;
      }
      if (Grace == 0) {
        Grace = El + 2000;                           // 硬件已完成，给 ISR 2 ms
      }
    }
    if (Grace != 0 && El >= Grace) {                 // 完成过但 ISR 一直没认领：按轮询结果算（不论 RAWSTAT 现在是否还在）
      GpuWr(Dev, Irq->Base + INT_CLEAR, Bits);
      GpuLog('W', "irq %s: bits %08x seen in RAWSTAT but the ISR never claimed them", GpuIrqName[Index], Bits);
      return STATUS_SUCCESS;
    }
    if (Grace == 0 && El >= (ULONG64)TimeoutMs * 1000) {
      break;
    }
    if (IrqMode) {
      (VOID)KeWaitForSingleObject(&Dev->IrqEvent, Executive, KernelMode, FALSE, &OneMs);
    } else if (El < 2000) {
      KeStallExecutionProcessor(10);
    } else {
      GpuSleepMs(1);
    }
  }
  // 超时后再看一次（panthor_gpu_soft_reset / panthor_fw_start 的做法）
  if (IrqMode && (GpuSeen(Dev, Index) & Bits) == Bits) {
    *ByIrq = 1;
    return STATUS_SUCCESS;
  }
  Raw = GpuRd(Dev, Irq->Base + INT_RAWSTAT);
  if ((Raw & Bits) == Bits) {
    GpuWr(Dev, Irq->Base + INT_CLEAR, Bits);
    return STATUS_SUCCESS;
  }
  return STATUS_IO_TIMEOUT;
}

// ---- GPU 命令 --------------------------------------------------------------------------------------------------------

// 软复位（GPU_CMD 0x101）超时后的最后一招——CRU 常开域的 SRST_GPU 复位线。
// bit4 = SRST_GPU（CRU_SOFTRST_CON66，偏移 0xB08；SOFTRST_CON(x) = x*4 + 0xa00 → 0xB08，与 regs.h 一致；
//   见 docs/kmd/hw-access/reset-cache/platform.md），
// 其余位（5 = SYS_GPU、8..12 = NIU、14 = P_GPU_NIU）不访问。hiword 写法（写使能高 16 位）：
//   置位写 (1<<20)|(1<<4) = 0x00100010，10 µs 后清位写 (1<<20) = 0x00100000。
// 常开域寄存器，GPU 电源域 / 命令通路卡死也能写（这正是它存在的意义）。调用者持 HwGate 独占（TDR ④ 失败路径）或
// CtlLock（StartDevice 的残留状态恢复）。总线接口那几位要在总线空闲握手之后才能动，由 GpuHardResetPowerCycle 的断电
// 一并复位，复位线这里不访问。
#define CRU_SOFTRST66_SRST_GPU_SET     0x00100010u        // hiword 使能 + bit4 置位（1 = 复位）
#define CRU_SOFTRST66_SRST_GPU_CLR     0x00100000u        // hiword 使能 + bit4 清位
#define CRU_SOFTRST_PULSE_US           10u                // 置位 → 10 µs → 清位

// 复位线脉冲本身（TDR 的 GpuCruHardReset 与 StartDevice 的残留状态恢复共用）。复位线只复位 GPU 核（连 MCU）：AS0 配置
// 清掉、MCU 停、L2 掉电，寄存器形态与软复位成功后一致；GPU 的总线接口（同一寄存器 bit8～12、14 的 BIU）与 PMU 的总线
// 空闲握手不在它的作用域里，互连上没有完成的事务不受它影响（开发板实测：脉冲之后停 MCU、软复位、
// L2 上电都成功，第一笔要访存的固件启动却停住）。所以脉冲之后调用者要先让核停下（停 MCU、软复位），再做
// GpuHardResetPowerCycle，才能启动固件。HwState 不在这里改，Next 只写进日志行（"HwState <当前> -> <Next>"）。
// 段内存与页表不动（DRAM 里）；GpuEnterBroken 置过的 Leaked 标志不撤（池保守留到重启，只多占内存）。
_Use_decl_annotations_
NTSTATUS
GpuCruPulse (PGPU_DEVICE Dev, PCSTR Next)
{
  ULONG Before;
  ULONG After;

  if (Dev->Cru == NULL) {
    GpuLog('E', "cru: hard reset refused: CRU not mapped (always-on window is set up at StartDevice)");
    return STATUS_DEVICE_NOT_READY;
  }
  // 脉冲期间不让 ISR、DPC 与持 HwRundown 的入口访问 GPU 寄存器：复位线置位时寄存器接口是否应答没有依据 [推断]。
  // 软复位超时进来时 GpuEnterBroken 已关 HwOn，这一段不执行。软复位成功、随后的 L2 上电失败时（TDR），或启动时的残留
  // 状态恢复里软复位超时时，HwOn 仍为 TRUE：照进入 BROKEN 的次序先把三组屏蔽清零（电平线不会在 HwOn 为 FALSE 期间没人
  // 清），再关 HwOn 并等访问者离开。屏蔽的记录随之为 0；重试的软复位按轮询等完成，屏蔽由复位的最后一步或固件启动重写。
  if (Dev->HwOn) {
    GpuLog('W', "cru: hard reset requested while GPU registers are still open (HwState %s): interrupt masks cleared and "
           "register access closed for the pulse", GpuStateName(Dev->HwState));
    GpuSetMasks(Dev, 0, 0, 0);
    GpuSetHwOn(Dev, FALSE);
  }
  Before = GpuCruRd(Dev, CRU_SOFTRST_CON66);
  GpuCruWr(Dev, CRU_SOFTRST_CON66, CRU_SOFTRST66_SRST_GPU_SET);
  KeStallExecutionProcessor(CRU_SOFTRST_PULSE_US);
  GpuCruWr(Dev, CRU_SOFTRST_CON66, CRU_SOFTRST66_SRST_GPU_CLR);
  After = GpuCruRd(Dev, CRU_SOFTRST_CON66);
  // 复位线不动 CRU 的时钟配置，P1 设的频率保持 [推断]；sel158 记下来供核对
  GpuLog('W', "cru: SRST_GPU hard reset pulsed: softrst66 %08x -> %08x (bit4 %u), gate66 %08x gate67 %08x sel158 %08x, HwState %s -> "
         "%s", Before, After, (After >> 4) & 1u, GpuCruRd(Dev, CRU_GATE_CON66), GpuCruRd(Dev, CRU_GATE_CON67),
         GpuCruRd(Dev, CRU_CLKSEL_CON158), GpuStateName(Dev->HwState), Next);
  GpuSetHwOn(Dev, TRUE);                               // BROKEN 撤销（ISR 重新可以读状态；屏蔽仍是全 0，进不来中断）
  Dev->Mmu.As0Enabled = FALSE;                         // 复位线清掉了 AS0 的 TRANSTAB/TRANSCFG（同软复位）
  return STATUS_SUCCESS;
}

// TDR ④ 失败之后的硬复位：脉冲之后把 HwState 改回 FW_RUNNING，随后调用者（reset.c）重试一次 GpuFwResetHalt（其入口
// 条件 FW_RUNNING + HwOn 在这里修复：对已停的 MCU 发停命令 / 对空缓存清缓存是空操作或无害超时，软复位 / L2 上电才是
// 真正的验证），再做 GpuHardResetPowerCycle。Restart ⑥ 的 GpuFwReloadAndStart 前置条件（FW_LOADED + Fw.Loaded + 段在）
// 由此成立。
_Use_decl_annotations_
NTSTATUS
GpuCruHardReset (PGPU_DEVICE Dev)
{
  NTSTATUS St = GpuCruPulse(Dev, "FW_RUNNING for the halt retry");

  if (NT_SUCCESS(St)) {
    Dev->HwState = RK3588GPU_HW_FW_RUNNING;            // GpuFwResetHalt 重试的入口条件；重试内部会换回 FW_LOADED
  }
  return St;
}

// 硬复位的电源域一段。复位线只管 GPU 核；开发板上正常的启动每次都是从电源域断电的状态由
// P1～P4 上电（P3 行 290 ffff8001 -> ffff8003），而硬复位与启动时的残留状态恢复都从"电源域一直开着"的状态启动固件，
// 两次失败的现场相同：停 MCU、软复位、L2 上电、AS0 都成功，MCU_CONTROL = AUTO 之后 MCU 停在 enabled、控制区 version
// 为 0、无页错误无总线错误，之后 MCU 停不下、软复位超时。只做寄存器访问的步骤都成功、第一笔要访存的步骤停住，读法是
// GPU 的访存通路在 GPU 核之外被占住 [推断]。这里补上冷启动有而复位路径没有的一段，调用者先让 GPU 核停下（MCU
// DISABLED、软复位完成）：
//   1. GpuGpuSuspend(Fast)：L2 下电、三组屏蔽清零、INT_CLEAR、关 HwOn（同温断电第 3 步）。
//   2. 闸门：请求 GPU 总线空闲，等应答（0x118 bit0）与空闲（0x120 bit0）各 10 ms。断电前先对 NIU 发空闲请求、等应答
//      [参考: ref/linux/soc/pm-domains.c:408-445、664-669]。核已复位、不再发请求时仍等不到，说明 GPU 的总线口在互连上
//      还有没完成的事务：撤回请求、电源域不动、不启动固件，返返回 STATUS_IO_TIMEOUT，调用者进 BROKEN。此时启动固件，MCU
//      的第一笔取指走的就是这条通路，会把刚复位好的 GPU 再卡死（开发板实测的第二次现场）；不启动则 GPU 核停在干净状态，
//      下一次 StartDevice 的残留状态恢复还能再试。
//   3. GpuPowerSeqOff → GpuPowerSeqOn：与 StopDevice / StartDevice 同一套下电与 P1～P4 上电，电源域里的 GPU 与它的总线
//      接口一并复位。QoS 寄存器不保存恢复：驱动的冷启动同样不配（Linux 的 rockchip_pmu_save_qos 是另一回事）。
//   4. 前置检查 → 开 HwOn → GPU_ID 核对 → 软复位（轮询）→ L2 上电：与 GpuHwUpLocked 上电之后的两步相同。
// 只在驱动侧电源路径上做（PowerPath = DRIVER）；ACPI 或手动路径返返回 STATUS_NOT_SUPPORTED（写一行 'W'），调用者照旧继续。
// 成功后 As0Enabled = FALSE、HwState 不变（TDR 是 FW_LOADED，StartDevice 是 ON），记下 HardCycled 与应答轮询次数，
// GpuOpFwStart 失败时据此写判读行。失败路径各写一行 'E'，格式 {对象, 字段, 期望/实际}。调用者持 CtlLock 或 HwGate 独占，
// PASSIVE。
_Use_decl_annotations_
NTSTATUS
GpuHardResetPowerCycle (PGPU_DEVICE Dev, PCSTR Why)
{
  NTSTATUS St;
  ULONG    Ack = 0;
  ULONG    Idle = 0;
  ULONG    AckPolls = 0;
  ULONG    IdlePolls = 0;
  ULONG    Before290;
  ULONG    Off290;
  ULONG    Id;
  ULONG    ByIrq = 0;

  Dev->HardCycled = FALSE;
  if (Dev->PowerPath != GPU_PWR_DRIVER || Dev->Pmu == NULL || Dev->Cru == NULL) {
    GpuLog('W', "%s: hard reset: power-domain cycle skipped: power path %u is not the driver path or PMU/CRU not mapped "
           "(PMU %p CRU %p); the firmware starts without the GPU bus idle check", Why, Dev->PowerPath, Dev->Pmu, Dev->Cru);
    return STATUS_NOT_SUPPORTED;
  }
  if (!Dev->HwOn) {
    GpuLog('E', "%s: hard reset: power-domain cycle refused: {GPU registers, HwOn, expected 1 / actual 0}", Why);
    return STATUS_INVALID_DEVICE_STATE;
  }
  GpuLogSnapshot(Dev, "hard reset P0");
  Before290 = GpuPmuRd(Dev, PMU_BISR_STATUS4);

  // 1. L2 下电、屏蔽清零、关 HwOn
  St = GpuGpuSuspend(Dev, TRUE);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "%s: hard reset: {GPU L2, L2_READY bit0 after power-off, expected 0 / actual %u} right after the reset: "
           "the power domain is not cycled and the firmware is not started", Why, GpuRd(Dev, GPU_L2_READY) & 1u);
    return St;
  }

  // 2. 闸门：GPU 总线空闲请求要得到应答与空闲
  GpuLogPersist();                                   // 风险点：GPU 总线隔离
  GpuPmuWr(Dev, PMU_BUS_IDLE_SFTCON0, PMU_IDLE_REQUEST);
  St = GpuPollReg(&Dev->Pmu[PMU_BUS_IDLE_ACK0 / 4], PMU_GPU_BIT, PMU_GPU_BIT, PMU_TIMEOUT_US, FALSE, &Ack, &AckPolls);
  if (NT_SUCCESS(St)) {
    St = GpuPollReg(&Dev->Pmu[PMU_BUS_IDLE_ST0 / 4], PMU_GPU_BIT, PMU_GPU_BIT, PMU_TIMEOUT_US, FALSE, &Idle, &IdlePolls);
  } else {
    Idle = GpuPmuRd(Dev, PMU_BUS_IDLE_ST0);
  }
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "%s: hard reset: GPU bus idle request not granted: {PMU 0x118 BUS_IDLE_ACK0 bit0 (GPU), expected 1 / actual %u}, "
           "{PMU 0x120 BUS_IDLE_ST0 bit0 (GPU), expected 1 / actual %u} after %u+%u polls (0x118 %08x 0x120 %08x, VOP bits 13:14 "
           "ack %u idle %u): the GPU core is reset and stopped but its AXI port still has transactions outstanding in the "
           "interconnect; the request is withdrawn, the power domain stays on and the firmware is NOT started (its first fetch "
           "would take the same path and wedge the MCU again)", Why, Ack & PMU_GPU_BIT, Idle & PMU_GPU_BIT, AckPolls, IdlePolls,
           Ack, Idle, (Ack >> 13) & 0x3u, (Idle >> 13) & 0x3u);
    GpuPmuWr(Dev, PMU_BUS_IDLE_SFTCON0, PMU_IDLE_RELEASE);
    GpuLogSnapshot(Dev, "hard reset idle timeout");
    return STATUS_IO_TIMEOUT;
  }

  // 3. 断电再上电（与 StopDevice / StartDevice 同一套序列）
  St = GpuPowerSeqOff(Dev);
  Off290 = GpuPmuRd(Dev, PMU_BISR_STATUS4);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "%s: hard reset: power off failed 0x%08x: {PMU 0x290 bit1 (GPU domain), expected 0 / actual %u}; the firmware "
           "is not started", Why, St, (Off290 & PMU_GPU_REPAIR_BIT) ? 1u : 0u);
    if ((Off290 & PMU_GPU_REPAIR_BIT) != 0) {
      GpuPmuWr(Dev, PMU_BUS_IDLE_SFTCON0, PMU_IDLE_RELEASE);   // 电源域还开着：撤回空闲请求，与闸门失败一样留在原状
    }
    return St;
  }
  St = GpuPowerSeqOn(Dev);                           // 失败时它自己退回到断电
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "%s: hard reset: power on (P1-P4) failed 0x%08x after the power off: the GPU domain is left off and the "
           "firmware is not started", Why, St);
    return St;
  }

  // 4. 前置检查、GPU_ID、软复位、L2 上电
  if (!GpuPrecheck(Dev)) {
    GpuLog('E', "%s: hard reset: precheck failed after the power-domain cycle (see the precheck lines): GPU registers stay "
           "closed", Why);
    return STATUS_DEVICE_NOT_READY;
  }
  GpuSetHwOn(Dev, TRUE);
  Id = GpuRd(Dev, GPU_ID);
  if (Id != GPU_EXPECT_ID) {
    GpuLog('E', "%s: hard reset: {GPU_ID after the power-domain cycle, expected %08x / actual %08x}", Why, GPU_EXPECT_ID, Id);
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  GpuWr(Dev, GPU_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  GpuWr(Dev, MMU_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  GpuWr(Dev, JOB_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  St = GpuGpuReset(Dev, GPU_SOFT_RESET, GPU_TIMEOUT_RESET_MS, TRUE, &ByIrq);
  if (!NT_SUCCESS(St)) {
    GpuDumpState(Dev, "hard reset: soft reset after the power-domain cycle");
    return St;
  }
  Dev->Mmu.As0Enabled = FALSE;                       // 断电与软复位都清掉了 AS0
  Dev->McuStatus = GpuRd(Dev, MCU_STATUS);
  St = GpuL2Power(Dev, TRUE, GPU_TIMEOUT_L2_US);
  if (!NT_SUCCESS(St)) {
    return St;                                       // 超时行由 GpuL2Power 写出
  }
  Dev->HardCycled = TRUE;
  Dev->HardCycleAckPolls = AckPolls;
  GpuLog('W', "%s: hard reset: GPU power domain cycled (bus idle granted after %u+%u polls, PMU 290 %08x -> %08x -> %08x), "
         "soft reset and L2 on: the firmware starts from the cold-boot state (HwState %s, MCU_STATUS %u)", Why, AckPolls,
         IdlePolls, Before290, Off290, GpuPmuRd(Dev, PMU_BISR_STATUS4), GpuStateName(Dev->HwState), Dev->McuStatus);
  return STATUS_SUCCESS;
}

// 软/硬复位（panthor_gpu.c panthor_gpu_soft_reset()）：INT_CLEAR = RESET_COMPLETED → GPU_CMD → 等 RAWSTAT bit8。
// Poll：GPU 屏蔽保持/置 0；否则打开 GPU_INTERRUPTS_MASK。复位会清掉 INT_MASK，完成后按 Info.Mask 重写。
// 顺序：先 INT_CLEAR 再开屏蔽（panthor_device.h panthor_gpu_irq_resume()：INT_CLEAR 在 INT_MASK 之前），再布置等待、
// 最后发命令。先开屏蔽的话，RAWSTAT 里残留的 bit8 会在开屏蔽瞬间进 ISR，DPC 若晚于 GpuArmWait 并进 Seen，
// GpuWaitIrq 会在复位还没做完时就返回成功。
// 软复位与清缓存在 FlushLock 下串行（panthor_gpu_soft_reset 与 panthor_gpu_flush_caches 共用 pending_reqs 与 reqs_lock）：
// 复位不会在一次清缓存的等待中途发出。复位成功后 AS 全部回到复位态，MMU 无响应的标记随之清除（mmuwait.h；之后的
// AS 命令重新等待）。
_Use_decl_annotations_
NTSTATUS
GpuGpuReset (PGPU_DEVICE Dev, ULONG Cmd, ULONG TimeoutMs, BOOLEAN Poll, PULONG ByIrq)
{
  NTSTATUS St;
  uint32_t Skipped = 0;
  uint32_t Cleared = 0;

  RkgLockAcquire(&Dev->FlushLock);
  GpuWr(Dev, GPU_INT_BASE + INT_CLEAR, GPU_IRQ_RESET_COMPLETED);   // panthor_gpu_soft_reset()：INT_CLEAR → GPU_CMD
  GpuSetMask(Dev, RK3588GPU_IRQ_GPU, Poll ? 0 : GPU_INTERRUPTS_MASK);
  GpuArmWait(Dev, RK3588GPU_IRQ_GPU, GPU_IRQ_RESET_COMPLETED);
  GpuWr(Dev, GPU_CMD, Cmd);
  St = GpuWaitIrq(Dev, RK3588GPU_IRQ_GPU, GPU_IRQ_RESET_COMPLETED, TimeoutMs, ByIrq);
  GpuWr(Dev, GPU_INT_BASE + INT_CLEAR, GPU_IRQ_RESET_COMPLETED);
  GpuReprogramMasks(Dev);
  if (NT_SUCCESS(St)) {
    Cleared = RkgMmuWaitClear(&Dev->MmuWait, &Skipped);
  }
  RkgLockRelease(&Dev->FlushLock);
  GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "gpu: %s reset (GPU_CMD %03x) %s, by %s, rawstat %08x status %08x",
         (Cmd == GPU_HARD_RESET) ? "hard" : "soft", Cmd, NT_SUCCESS(St) ? "done" : "TIMEOUT",
         *ByIrq ? "irq" : "poll", GpuRd(Dev, GPU_INT_BASE + INT_RAWSTAT), GpuRd(Dev, GPU_STATUS));
  if (Cleared != 0) {
    GpuLog('I', "gpu: MMU unresponsive mark cleared by the reset (%u AS command(s) were skipped while marked)", Skipped);
  }
  return St;
}

// 清缓存（panthor_gpu.c panthor_gpu_flush_caches()）：实现在 vm.c 的 GpuDevFlushCaches（持 FlushLock，
// 超时写 'E'）；固件启停与拆除的调用点在成功时另写一行 'I'。
_Use_decl_annotations_
NTSTATUS
GpuFlushCaches (PGPU_DEVICE Dev)
{
  NTSTATUS St = GpuDevFlushCaches(Dev, "gpu");

  if (NT_SUCCESS(St)) {
    GpuLog('I', "gpu: flush caches (GPU_CMD %08x) done, status %08x", GPU_FLUSH_CLEAN_INV, GpuRd(Dev, GPU_STATUS));
  }
  return St;
}

// 设备启停层的 GPU 一段（panthor_gpu_suspend，ref/linux/panthor/panthor_gpu.c:420-429：快速路径只下 L2，否则软复位；
// 之后停 GPU 中断）。Fast = TRUE：L2 下电（20 ms）；FALSE：软复位（100 ms，轮询）。随后三组屏蔽 0、三个 INT_CLEAR；成功时
// 关 HwOn（等 rundown 中的寄存器访问退出）。失败时 HwOn 保持，调用者可再以 Fast = FALSE 补一次软复位，或进 BROKEN。
// SimTeardownTimeout（StartDevice 故障注入的撤销阶段）把一次成功的 L2 下电报成超时，用后清零。调用者持 CtlLock，PASSIVE。
_Use_decl_annotations_
NTSTATUS
GpuGpuSuspend (PGPU_DEVICE Dev, BOOLEAN Fast)
{
  NTSTATUS St;
  ULONG    ByIrq = 0;

  if (Fast) {
    St = GpuL2Power(Dev, FALSE, GPU_TIMEOUT_L2_US);
    if (NT_SUCCESS(St) && Dev->SimTeardownTimeout) {
      Dev->SimTeardownTimeout = FALSE;
      GpuLog('W', "gpu suspend: fault injection: L2 power-off reported as TIMEOUT (simulated, StartFailAt bit 8)");
      St = STATUS_IO_TIMEOUT;
    }
  } else {
    St = GpuGpuReset(Dev, GPU_SOFT_RESET, GPU_TIMEOUT_RESET_MS, TRUE, &ByIrq);
  }
  GpuSetMasks(Dev, 0, 0, 0);
  GpuWr(Dev, GPU_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  GpuWr(Dev, MMU_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  GpuWr(Dev, JOB_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  if (NT_SUCCESS(St)) {
    GpuSetHwOn(Dev, FALSE);
  }
  return St;
}

// L2 上/下电（panthor_gpu.c panthor_gpu_l2_power_on() / panthor_gpu_block_power_on/off()）。
// L2_PWRON_LO = 1，按位等 L2_READY_LO bit0 == 1（不用 panthor 的 (mask & val) == val）。
_Use_decl_annotations_
NTSTATUS
GpuL2Power (PGPU_DEVICE Dev, BOOLEAN On, ULONG TimeoutUs)
{
  ULONG    Last;
  NTSTATUS St;

  if (On) {
    GpuWr(Dev, GPU_COHERENCY_PROTOCOL, GPU_COHERENCY_NONE);  // 必须在 L2 上电前（panthor_gpu_coherency_set）
  }
  St = GpuPoll32(Dev, GPU_L2_PWRTRANS, 1, 0, TimeoutUs, &Last);
  if (!NT_SUCCESS(St)) {
    // 超时把 L2/SHADER 状态一并记下（同下面成功/失败行的寄存器集合）
    GpuLog('E', "l2: L2_PWRTRANS %08x stuck before %s: L2_READY %08x SHADER_READY %08x GPU_STATUS %08x", Last,
           On ? "power on" : "power off", GpuRd(Dev, GPU_L2_READY), GpuRd(Dev, GPU_SHADER_READY), GpuRd(Dev, GPU_STATUS));
    return St;
  }
  GpuWr64(Dev, On ? GPU_L2_PWRON : GPU_L2_PWROFF, 1);
  if (On) {
    St = GpuPoll32(Dev, GPU_L2_READY, 1, 1, TimeoutUs, &Last);
  } else {
    St = GpuPoll32(Dev, GPU_L2_PWRTRANS, 1, 0, TimeoutUs, &Last);
    if (NT_SUCCESS(St)) {
      St = GpuPoll32(Dev, GPU_L2_READY, 1, 0, TimeoutUs, &Last);
    }
  }
  GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "l2: power %s %s: L2_READY %08x L2_PWRTRANS %08x SHADER_READY %08x",
         On ? "on" : "off", NT_SUCCESS(St) ? "done" : "TIMEOUT", GpuRd(Dev, GPU_L2_READY), GpuRd(Dev, GPU_L2_PWRTRANS),
         GpuRd(Dev, GPU_SHADER_READY));
  return St;
}

// 失败时要导出的寄存器
_Use_decl_annotations_
VOID
GpuDumpState (PGPU_DEVICE Dev, PCSTR Why)
{
  ULONG MmuRaw;

  if (!Dev->HwOn) {
    GpuLog('W', "dump (%s): GPU registers not accessible", Why);
    return;
  }
  GpuLog('W', "dump (%s): MCU_STATUS=%u MCU_CONTROL=%u GPU_STATUS=%08x L2_READY=%08x SHADER_READY=%08x", Why,
         GpuRd(Dev, MCU_STATUS), GpuRd(Dev, MCU_CONTROL), GpuRd(Dev, GPU_STATUS), GpuRd(Dev, GPU_L2_READY),
         GpuRd(Dev, GPU_SHADER_READY));
  // MMU 中断原始值当场拆开：低 16 位每位是一个 AS 的页错误，高 16 位每位是一个 AS 的 AS_COMMAND 完成，
  // 不是总线错误（mmu=00ff0000 只说明 8 个 AS 的命令都做完了）
  // [参考: ref/linux/panthor/panthor_mmu.c:599-602] [参考: ref/linux/panthor/panthor_mmu.c:661-665]
  MmuRaw = GpuRd(Dev, MMU_INT_BASE + INT_RAWSTAT);
  GpuLog('W', "dump (%s): RAWSTAT gpu=%08x job=%08x mmu=%08x MASK gpu=%08x job=%08x mmu=%08x; mmu pagefault-as 0x%04x done-as 0x%04x",
         Why, GpuRd(Dev, GPU_INT_BASE + INT_RAWSTAT), GpuRd(Dev, JOB_INT_BASE + INT_RAWSTAT), MmuRaw,
         GpuRd(Dev, GPU_INT_BASE + INT_MASK), GpuRd(Dev, JOB_INT_BASE + INT_MASK), GpuRd(Dev, MMU_INT_BASE + INT_MASK),
         MmuRaw & MCUPT_MMU_IRQ_FAULT_MASK, MmuRaw >> MCUPT_MMU_IRQ_DONE_SHIFT);
  GpuLog('W', "dump (%s): GPU_FAULT status=%08x addr=%016llx AS0 fault=%08x addr=%016llx status=%08x transtab=%016llx transcfg=%016llx",
         Why, GpuRd(Dev, GPU_FAULT_STATUS), GpuRd64(Dev, GPU_FAULT_ADDR), GpuRd(Dev, AS_FAULTSTATUS(0)),
         GpuRd64(Dev, AS_FAULTADDRESS(0)), GpuRd(Dev, AS_STATUS(0)), GpuRd64(Dev, AS_TRANSTAB(0)),
         GpuRd64(Dev, AS_TRANSCFG(0)));
  if (Dev->Fw.Shared != NULL) {
    volatile ULONG *S = Dev->Fw.Shared;
    GpuBarrier();
    GpuLog('W', "dump (%s): glb control %08x %08x %08x %08x %08x %08x %08x %08x", Why, S[0], S[1], S[2], S[3], S[4],
           S[5], S[6], S[7]);
    GpuLog('W', "dump (%s): glb control+20 %08x %08x %08x %08x %08x %08x %08x %08x", Why, S[8], S[9], S[10], S[11],
           S[12], S[13], S[14], S[15]);
    if (Dev->Fw.GlbIn != NULL && Dev->Fw.GlbOut != NULL) {
      GpuLog('W', "dump (%s): glb req=%08x ack=%08x halt_status=%08x", Why, Dev->Fw.GlbIn->Req, Dev->Fw.GlbOut->Ack,
             Dev->Fw.GlbOut->HaltStatus);
    }
  }
}

// ---- 操作：RESET / L2_POWER / IRQ_TEST ----------------------------------------------------------------------------------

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

// L2_POWER：按 On 打开或关闭 GPU 的 L2 电源域。调用条件：HwState == ON、On 为 0/1、TimeoutMs ≤ 10000
//   （0 取 GPU_TIMEOUT_L2_US）。结果写 Out->Result（超时 STATUS_IO_TIMEOUT、STEP_L2），并回四个电源状态读数。
_Use_decl_annotations_
VOID
GpuOpL2Power (PGPU_DEVICE Dev, const RK3588GPU_L2_IN *In, RK3588GPU_L2_OUT *Out)
{
  ULONG    TimeoutUs = In->TimeoutMs ? In->TimeoutMs * 1000 : GPU_TIMEOUT_L2_US;
  NTSTATUS St;

  if (Dev->HwState != RK3588GPU_HW_ON) {
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  if (In->On > 1 || In->TimeoutMs > 10000) {
    Out->Result.Status = STATUS_INVALID_PARAMETER;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  St = GpuL2Power(Dev, In->On ? TRUE : FALSE, TimeoutUs);
  Out->L2Present   = GpuRd64(Dev, GPU_L2_PRESENT);
  Out->L2Ready     = GpuRd64(Dev, GPU_L2_READY);
  Out->L2PwrTrans  = GpuRd64(Dev, GPU_L2_PWRTRANS);
  Out->ShaderReady = GpuRd64(Dev, GPU_SHADER_READY);
  if (!NT_SUCCESS(St)) {
    Out->Result.Status = STATUS_IO_TIMEOUT;
    Out->Result.Step = RK3588GPU_STEP_L2;
  }
}

// IRQ_TEST 单独验证中断通路。触发位取 mcupt.c GpuIrqTestTriggerBit（job 0x00000001、mmu 0x00010000、gpu 0x00020000）。
// JOB/MMU：INT_MASK 加这一位、写 INT_RAWSTAT = 位（kbase validate_interrupt() 的做法）；
// GPU：屏蔽加 CLEAN_CACHES_COMPLETED、清一次缓存（GpuDevFlushCachesLocked）。结束时只去掉本路的这一位，不写回整份旧屏蔽。
//   * 状态闸门接受 ON、FW_LOADED 与 FW_RUNNING（见下面函数开头的三个值）：WDDM 下 StartDevice 之后恒是 FW_RUNNING + 引擎 READY；
//   * 判据 = 该路 Info.IsrCount 增量（单入口 ISR 按 INT_STAT 把认领计到对应那一路；工具另读 0xE01 的 isr_claimed[]），
//     不清 Pending、不看 Seen（引擎运行时清 Pending/Seen 会吞掉调度线程要的真实事件）；
//   * MMU 路触发 bit16，即 AS0 的命令完成位（REQ_COMPLETE），引擎运行与否都一样：MMU_INT 的第 0～15 位是 AS n 的
//     页错误，第 16～31 位是 AS n 的命令完成，不是故障
//     [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:655-659 panthor_mmu_fault_mask()]。
//     DPC（GpuLogAsFaults）与调度线程（RkgEngineOnIrq、RkgVmHandleFaults）只取 MMU_INT_FAULT_MASK 的位，触发这一位
//     不会被当成故障；驱动按 AS_STATUS 轮询等 AS 命令完成（vm.c GpuDevAsSendCmd 与 mmuwait.h），不等这一位，ISR 清掉
//     它也不影响别的路径。窗口期间其它路径的 AS0 命令同样置这一位，ISR 认领哪一次都证明 MMU 中断线是通的。
//   * 屏蔽的加锁，三路同一条规则。三路屏蔽都另有写入方：引擎运行时调度线程在 HwGate 共享 + AsLock 下经 vm.c
//     RkgMmuIrqSet 先读后写 MMU 屏蔽；调度线程的复位、整卡 TDR 的 ResetFromTimeout、单引擎复位、引擎挂起与恢复在
//     HwGate 独占下整份改写屏蔽；软复位 GpuGpuReset 在 FlushLock 下改写 GPU 屏蔽并按 Info.Mask 重写三路；上电、固件
//     启停、ping、引擎启停与拆除持 CtlLock。所以加位、去位各做一次短的先读后写，每次都在 HwGate 共享之下，再按路取
//     内层锁：mmu 取 AsLock（与 RkgMmuIrqSet 互斥）；gpu 取 FlushLock（与 GpuGpuReset 和别的清缓存互斥）；job 不取
//     内层锁：JOB 屏蔽的写入方都持 CtlLock 或 HwGate 独占，本函数持 CtlLock 与 HwGate 共享时它们进不来。锁序：本函数
//     已持的 CtlLock → HwGate → AsLock 或 FlushLock（同 group.c 文件头；CtlLock 在 HwGate 之前，同 escape.c 的硬件
//     计数器采样）。加位写 Mask | 位；去位只在加位时读到的屏蔽本来没有这一位时做，写 Mask & ~位，本来就有时去位一步
//     什么都不做（mcupt.c GpuIrqTestMaskAdd、GpuIrqTestMaskDrop）。等待期间复位把屏蔽清零时，去位写回的仍是 0，不会
//     把复位之前的屏蔽重新打开。
//   * 整卡 TDR 的 RestartFromTimeout 恢复三路屏蔽时不持上面任何一把锁。它与本函数不会同时运行：它按 WDDM 第三级
//     同步调用，本函数所在的 Escape 是第二级（Level 2 码，带 HardwareAccess），两级都保证驱动里只有调用它的这一个
//     线程 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:13-15、30]
//     [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-second-level.md:13-19、29]。
//   * job、mmu 两路的锁不跨中断等待：加位与去位各取一次锁，中间等 ISR 时不持 HwGate 与内层锁。
//   * gpu 路的触发就是一次清缓存，用 vm.c 的同一份序列 GpuDevFlushCachesLocked：加位、清缓存、去位在同一次持 HwGate
//     共享 + FlushLock 里做，等待上限是清缓存的 GPU_TIMEOUT_FLUSH_MS（与 vm.c RkgFlushCaches 持 HwGate 共享清缓存相同）。
//     别的线程的清缓存与软复位也持 FlushLock，并在进锁时按屏蔽里有没有这一位选择等中断还是轮询 RAWSTAT；锁外改屏蔽
//     或清位，会让 ISR 先认领、清掉对方在轮询的完成位，对方判超时并请求一次不该有的复位。持 FlushLock 时不写日志，
//     IsrCount 增量在放锁之后判。
//   * 加位时以等待 0 取 HwGate 共享（同 GpuClockSetRuntime）：取不到说明单引擎复位（不取 CtlLock）正持独占或在排队，
//     拒绝并写一次原因（每路各写第一次，之后只计数），返返回 STATUS_DEVICE_BUSY，不改屏蔽。整卡 TDR 的 ResetFromTimeout
//     同样不取 CtlLock，但它按第三级同步调用，与本函数所在的第二级 Escape 不会同时运行（同上面 RestartFromTimeout 一条的依据）。去位时等待
//     取得：这一位不能留在屏蔽里。持独占的路径要么同时持 CtlLock（引擎停止、挂起、调度线程的复位，本函数持锁期间
//     进不来），要么是单引擎复位，在一个调用内放门，等待有界。取 AsLock 可能要等调度线程的一条 AS 命令（每条最多
//     GPU_TIMEOUT_AS_US）。
//   * 引擎对象不存在时不取 HwGate 与 AsLock（同时没有调度线程与引擎的复位）；gpu 路照旧取 FlushLock（在 GPU_DEVICE
//     上）。引擎 OFF 时同样取：HwGate 与 AsLock 在 AddDevice 的 RkgEngineInit 里初始化，RemoveDevice 才释放。
CSF_C_ASSERT(MCUPT_IRQ_TEST_JOB == RK3588GPU_IRQ_JOB && MCUPT_IRQ_TEST_MMU == RK3588GPU_IRQ_MMU &&
             MCUPT_IRQ_TEST_GPU == RK3588GPU_IRQ_GPU);

#define GPU_IRQT_MASK_OK    0u   // 已写
#define GPU_IRQT_MASK_GATE  1u   // HwGate 共享没有取到（只在不等待时），没有写
#define GPU_IRQT_MASK_NOHW  2u   // 取到锁后硬件不可用（HwOn 为 FALSE 或 BROKEN），没有写

static const char   *GpuIrqTestMaskName[RK3588GPU_IRQ_COUNT] = { "JOB", "MMU", "GPU" };   // 下标同 Dev->Irq[]
static volatile LONG GpuIrqTestGateBusy[RK3588GPU_IRQ_COUNT];   // 每路"HwGate 共享没有取到"的拒绝次数
static volatile LONG GpuIrqTestNoHw[RK3588GPU_IRQ_COUNT];       // 每路"取到锁后硬件不可用"的拒绝次数

// 取 HwGate 共享；引擎对象不存在时不取，返回 TRUE。Wait 为 FALSE 时取不到返回 FALSE。
static BOOLEAN
GpuIrqTestGateEnter (PRKG_ENGINE Eng, BOOLEAN Wait)
{
  if (Eng == NULL) {
    return TRUE;
  }
  KeEnterCriticalRegion();
  if (!ExAcquireResourceSharedLite(&Eng->HwGate, Wait)) {
    KeLeaveCriticalRegion();
    return FALSE;
  }
  return TRUE;
}

static VOID
GpuIrqTestGateLeave (PRKG_ENGINE Eng)
{
  if (Eng != NULL) {
    RkgHwGateRelease(Eng);
  }
}

static BOOLEAN
GpuIrqTestHwUsable (PGPU_DEVICE Dev)
{
  return (BOOLEAN)(Dev->HwOn && Dev->HwState != RK3588GPU_HW_BROKEN);
}

// job、mmu 两路屏蔽的一次先读后写。Add：清 Bit 的挂起、屏蔽写 GpuIrqTestMaskAdd(屏蔽, Bit)、写 INT_RAWSTAT = Bit 触发
// （三步都在锁内，ISR 随后认领，不需要本线程放锁）；否则按 GpuIrqTestMaskDrop(Seen, 屏蔽, Bit) 去位，Seen 是加位时
// 读到的屏蔽。*Cur = 持锁时读到的屏蔽（没取到 HwGate 时是锁外读的）。加位以等待 0 取 HwGate 共享，去位等待取得；内层锁
// mmu 取 AsLock，job 不取。调用者持 CtlLock，PASSIVE。
static ULONG
GpuIrqTestMaskRmw (PGPU_DEVICE Dev, ULONG Which, ULONG Bit, BOOLEAN Add, ULONG Seen, PULONG Cur)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  BOOLEAN     AsLocked = (BOOLEAN)(Eng != NULL && Which == RK3588GPU_IRQ_MMU);
  GPU_IRQ    *Irq = &Dev->Irq[Which];
  CSF_U32     Next;
  ULONG       Rc = GPU_IRQT_MASK_OK;

  *Cur = Irq->Info.Mask;
  if (!GpuIrqTestGateEnter(Eng, (BOOLEAN)!Add)) {
    return GPU_IRQT_MASK_GATE;
  }
  if (AsLocked) {
    RkgLockAcquire(&Eng->AsLock);
  }
  *Cur = Irq->Info.Mask;
  if (!GpuIrqTestHwUsable(Dev)) {
    Rc = GPU_IRQT_MASK_NOHW;
  } else if (Add) {
    GpuWr(Dev, Irq->Base + INT_CLEAR, Bit);
    GpuSetMask(Dev, Which, GpuIrqTestMaskAdd(*Cur, Bit));
    GpuWr(Dev, Irq->Base + INT_RAWSTAT, Bit);
  } else if (GpuIrqTestMaskDrop(Seen, *Cur, Bit, &Next) != 0u) {
    GpuSetMask(Dev, Which, Next);
  }
  if (AsLocked) {
    RkgLockRelease(&Eng->AsLock);
  }
  GpuIrqTestGateLeave(Eng);
  return Rc;
}

// 加位一步没有做时写原因并填出参。两种原因每路各写第一次，之后只计数。
static VOID
GpuIrqTestRefuse (PGPU_DEVICE Dev, PRKG_ENGINE Eng, ULONG Which, ULONG Rc, RK3588GPU_IRQ_TEST_OUT *Out)
{
  if (Rc == GPU_IRQT_MASK_GATE) {
    if (InterlockedIncrement(&GpuIrqTestGateBusy[Which]) == 1) {
      GpuLog('W', "irqtest %s refused: HwGate is held exclusively or an exclusive request is waiting (a single-engine "
             "reset; engine state %ld, HwState %s); the %s mask is not touched; later refusals of this reason on this line "
             "are counted", GpuIrqName[Which], (Eng != NULL) ? Eng->State : -1L, GpuStateName(Dev->HwState),
             GpuIrqTestMaskName[Which]);
    }
    Out->Result.Status = STATUS_DEVICE_BUSY;
  } else {
    if (InterlockedIncrement(&GpuIrqTestNoHw[Which]) == 1) {
      GpuLog('E', "irqtest %s refused: GPU registers not usable after taking HwGate (HwOn %u, HwState %s); the %s mask is "
             "not touched; later refusals of this reason on this line are counted", GpuIrqName[Which], (ULONG)Dev->HwOn,
             GpuStateName(Dev->HwState), GpuIrqTestMaskName[Which]);
    }
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
  }
  Out->Result.Step = RK3588GPU_STEP_STATE;
}

// 开始前屏蔽里已有触发位：去位一步不做。引擎运行时 JOB 屏蔽 ffffffff 与 GPU 屏蔽 00020103 本来就含 job、gpu 两路的
// 触发位，记 'I'；MMU 屏蔽正常不含 bit16，记 'W'。
static VOID
GpuIrqTestLogHadBit (ULONG Which, ULONG Bit, ULONG Seen)
{
  GpuLog((Which == RK3588GPU_IRQ_MMU) ? 'W' : 'I', "irqtest %s: trigger bit %08x was already in the %s mask %08x before the "
         "test; it is left set after the test", GpuIrqName[Which], Bit, GpuIrqTestMaskName[Which], Seen);
}

_Use_decl_annotations_
VOID
GpuOpIrqTest (PGPU_DEVICE Dev, const RK3588GPU_IRQ_TEST_IN *In, RK3588GPU_IRQ_TEST_OUT *Out)
{
  ULONG         Timeout = In->TimeoutMs ? In->TimeoutMs : GPU_TIMEOUT_IRQ_TEST_MS;
  PRKG_ENGINE   Eng = RkgEng(Dev);
  BOOLEAN       EngineOn;
  GPU_IRQ      *Irq;
  ULONG         Bit;
  ULONG         Old;
  ULONG         Rc;
  ULONG         After;
  ULONG64       T0;
  ULONG64       Start;
  ULONG64       Before;
  LARGE_INTEGER OneMs;
  ULONG64       IsrTime;

  if (Dev->HwState != RK3588GPU_HW_ON && Dev->HwState != RK3588GPU_HW_FW_LOADED &&
      Dev->HwState != RK3588GPU_HW_FW_RUNNING) {
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  if (In->Which >= RK3588GPU_IRQ_COUNT || Timeout > 10000) {
    Out->Result.Status = STATUS_INVALID_PARAMETER;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  if (!Dev->IrqConnected) {
    Out->Result.Status = STATUS_DEVICE_NOT_READY;
    Out->Result.Step = RK3588GPU_STEP_IRQ;
    return;
  }

  Irq = &Dev->Irq[In->Which];
  EngineOn = (BOOLEAN)(Eng != NULL && Eng->State != RKGPU_ENGINE_OFF);
  Bit = GpuIrqTestTriggerBit(In->Which);
  Old = Irq->Info.Mask;                              // 锁外读，只用于下一行日志；三路都在持锁时重读
  Before = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Irq->Info.IsrCount, 0, 0);
  GpuLog('I', "irqtest %s: mask %08x -> %08x, trigger bit %08x (isr_count %llu, engine %s)", GpuIrqName[In->Which], Old,
         Old | Bit, Bit, Before, EngineOn ? "running" : "off");
  GpuLogPersist();

  T0 = GpuNow100ns();
  if (In->Which == RK3588GPU_IRQ_GPU) {
    NTSTATUS FlushSt = STATUS_SUCCESS;
    CSF_U32  Next;
    BOOLEAN  Usable;

    if (!GpuIrqTestGateEnter(Eng, FALSE)) {
      GpuIrqTestRefuse(Dev, Eng, In->Which, GPU_IRQT_MASK_GATE, Out);
      return;
    }
    RkgLockAcquire(&Dev->FlushLock);                 // L7：持锁期间只写寄存器、等完成位，不写日志
    Old = Irq->Info.Mask;
    Usable = GpuIrqTestHwUsable(Dev);
    if (Usable) {
      GpuSetMask(Dev, In->Which, GpuIrqTestMaskAdd(Old, Bit));
      FlushSt = GpuDevFlushCachesLocked(Dev);        // 清位、发 GPU_CMD、等完成；ISR 在等待期间认领这一位
      if (GpuIrqTestMaskDrop(Old, Irq->Info.Mask, Bit, &Next) != 0u) {
        GpuSetMask(Dev, In->Which, Next);
      }
    }
    RkgLockRelease(&Dev->FlushLock);
    GpuIrqTestGateLeave(Eng);
    if (!Usable) {
      GpuIrqTestRefuse(Dev, Eng, In->Which, GPU_IRQT_MASK_NOHW, Out);
      return;
    }
    if ((Old & Bit) != 0) {
      GpuIrqTestLogHadBit(In->Which, Bit, Old);
    }
    if (!NT_SUCCESS(FlushSt)) {
      GpuLog('E', "irqtest gpu: flush caches (GPU_CMD %08x) TIMEOUT after %u ms, rawstat %08x status %08x",
             GPU_FLUSH_CLEAN_INV, GPU_TIMEOUT_FLUSH_MS, GpuRd(Dev, GPU_INT_BASE + INT_RAWSTAT), GpuRd(Dev, GPU_STATUS));
    }
    // 清缓存已等完、去位一步已做，之后不再等：等待上限就是清缓存的 GPU_TIMEOUT_FLUSH_MS
    Out->Fired = ((ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Irq->Info.IsrCount, 0, 0) != Before) ? 1 : 0;
    if (!Out->Fired) {
      GpuLog('E', "irqtest gpu: no ISR while the flush waited (limit %u ms), rawstat %08x", GPU_TIMEOUT_FLUSH_MS,
             GpuRd(Dev, Irq->Base + INT_RAWSTAT));
    }
  } else {
    Rc = GpuIrqTestMaskRmw(Dev, In->Which, Bit, TRUE, 0, &Old);
    if (Rc != GPU_IRQT_MASK_OK) {
      GpuIrqTestRefuse(Dev, Eng, In->Which, Rc, Out);
      return;
    }
    if ((Old & Bit) != 0) {
      GpuIrqTestLogHadBit(In->Which, Bit, Old);
    }
    Start = GpuNowUs();
    OneMs.QuadPart = -10000;
    while ((ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Irq->Info.IsrCount, 0, 0) == Before &&
           GpuNowUs() - Start < (ULONG64)Timeout * 1000) {
      (VOID)KeWaitForSingleObject(&Dev->IrqEvent, Executive, KernelMode, FALSE, &OneMs);
    }
    Out->Fired = ((ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Irq->Info.IsrCount, 0, 0) != Before) ? 1 : 0;
    // 加位时屏蔽里本来就有这一位：去位一步什么都不做，也不取锁
    if ((Old & Bit) == 0 && GpuIrqTestMaskRmw(Dev, In->Which, Bit, FALSE, Old, &After) != GPU_IRQT_MASK_OK) {
      GpuLog('E', "irqtest %s: trigger bit %08x left in the %s mask %08x: GPU registers not usable after the wait (HwOn "
             "%u, HwState %s)", GpuIrqName[In->Which], Bit, GpuIrqTestMaskName[In->Which], After, (ULONG)Dev->HwOn,
             GpuStateName(Dev->HwState));
    }
    if (!Out->Fired) {
      GpuLog('E', "irqtest %s: no ISR within %u ms, rawstat %08x", GpuIrqName[In->Which], Timeout,
             GpuRd(Dev, Irq->Base + INT_RAWSTAT));
      GpuWr(Dev, Irq->Base + INT_CLEAR, Bit);
    }
  }
  Out->RawStatAfter = GpuRd(Dev, Irq->Base + INT_RAWSTAT);
  IsrTime = Irq->Info.LastIsrTime;                   // 64 位对齐读（ISR 写；第 0 段直接读，不进中断锁）
  Out->LatencyUs = (Out->Fired && IsrTime >= T0) ? (IsrTime - T0) / 10 : 0;
  GpuLog(Out->Fired ? 'I' : 'E', "irqtest %s: fired=%u latency=%llu us rawstat_after=%08x isr_count=%llu",
         GpuIrqName[In->Which], Out->Fired, Out->LatencyUs, Out->RawStatAfter, Irq->Info.IsrCount);
  if (!Out->Fired) {
    Out->Result.Status = STATUS_IO_TIMEOUT;
    Out->Result.Step = RK3588GPU_STEP_IRQ;
  }
}

// dispout_mode.c：点亮与换模式顺序、第一个口快照与写回。
// 文档：DSP-TOP-MODE、DSP-HDMI-P0SW、DSP-CLR-DEEP、DSP-HDR-HDR10
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本文件实现第二个口的点亮、换模式与关输出，第一个口的只读快照与写回，
// 以及第一个口在 FirstPortModeset = 1 时的换模式。点亮与换模式之前先做上电前提的
// 只读核对（RkgDispPort1Preflight）。
// 点亮、换模式与显示器电源恢复三条序列经 RkgDispModeDeepPick 按位深策略取位深与码率
//（开关 DeepColor、EDID 深色能力与模式一起判），PHY 锁相环按码率写、GRF 位深字段按位深写；
// 第一个口只在 FirstPortModeset = 1 的换模式路径用同一套。
// 点亮之前读不了 EDID：DDC 走本口控制器里的 I2CM，PHY1 在复位中读它触发 ARM SError
// PHY 出复位而 VP1 没出时序时，控制器的 IPI 与视频时钟仍关（开发板实测 cmu_status 0x25a），
// 这一档访问 0xB0 以上寄存器同样 SError；三路时钟全开最早在 VP1 出时序之后。因此开关 DeepColor
// 非 0 且缓存没有有效 EDID 的第一次点亮（设备启动、显示器打开、关着期间插拔）在点亮序列内读一次 EDID：
// 先按 8 位配锁相环，VP1 出时序之后读，再按策略定一次（结论行只写这一次），位深变了把锁相环按新码率
// 重锁一次，模式与点亮次数不变；读失败按 8 位点亮并在结论行写原因，不重试。开关为 0 时点亮路径不读 EDID，
// 读的位置（点亮完成之后的收尾）与次数不变。
// HPD 那一项取的是掩码后的电平：测试开关 HdmiTestMask 的 bit1 置位时按低读（纯函数 RkgDispCalcHpdMasked 与
// RkgDispHpdTestMask 的当前值），与热插拔线程的采样、开机播种是同一个量——接上、换模式、复制与恢复都走这一份
// 核对，掩码开着时这四路都以为本口没接，不会出现"守护以为拔了、点亮那一路以为还接着"。
#include "dispout.h"
#include "dispout_hdptx.h"   // PHY 锁相环、lane 与停止清理
#include "dispout_hdmiqp.h"  // GRF 复用、TX_ON、控制器配置与清 avmute
#include "dispout_audio.h"   // 第二个口点亮与接上之后配置音频寄存器
#include "dispout_mpo.h"     // CLUSTER2 的写表容量（RKG_DISP_MPO_CL_WRITES）
#include "dispout_s3d.h"      // 帧封装输出时序

// Disp->InfoFrame.AviVicCount 的第二维在 dispout.h 手写（两个头不能互相包含），用编译期断言钉住与原因码总数同值。
C_ASSERT(RKG_DISP_HDMIQP_AVI_VIC_WHY_COUNT == 7);



// 排重写回时无法获得线程对象，就经句柄等线程退出。ZwWaitForSingleObject 只在 ntifs.h 里声明（ntoskrnl 导出），
// 照 dispout_hpd.c 的同款声明，不为一个原型引入 ntifs.h。
NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject(_In_ HANDLE Handle, _In_ BOOLEAN Alertable, _In_opt_ PLARGE_INTEGER Timeout);

// ---- 第二个口上电前提的只读核对 --------------------------------------------------------------------------
// 照旧路径的只读探测与 Hdmi1Light 的门条件，读出点亮第二个口要的前提：
// 电源域、hdmi1 与 PHY1 的时钟门、PHY1 复位位、HPD 电平、几处接口位的现值。只读 CRU、PMU1、PMU1CRU、SYS_GRF、
// VOP_GRF 与 VOP2 主窗；不读 HDMI 控制器与 PHY 的窗口。PASSIVE：RkgDispStart 与换模式
// 都在 PASSIVE 调。驱动不能开电源域、不能开时钟门（旧路径也不开），所以电源域与时钟门不满足时调用者不点亮。
// PHY1 的三个复位由点亮序列自己先置位再按序放开（dispout_hdptx.c 的 PhyCmnInit/PhyLaneInit），任何进入状态
// 都可接受，这一项只记现值、恒判满足。
//
// 每项一行里写现值与 ok/miss，结尾写 ready 或缺哪几项。项名按下面数组的顺序。
#define RKG_DISP_PF_PD_VO1       0u   // PMU1 电源域 PD_VO1
#define RKG_DISP_PF_CLK_VO1      1u   // CRU GATE_CON59 的 VO1 行门
#define RKG_DISP_PF_CLK_HDMITX1  2u   // CRU GATE_CON61 bit2 与 bit7
#define RKG_DISP_PF_CLK_HDMIHDP1 3u   // CRU GATE_CON73 bit13
#define RKG_DISP_PF_CLK_HDPTX1   4u   // CRU GATE_CON72 bit6
#define RKG_DISP_PF_CLK_VO1GRF   5u   // CRU GATE_CON59 bit12
#define RKG_DISP_PF_CLK_GPIO0    6u   // PMU1CRU GATE_CON5 bit5
#define RKG_DISP_PF_PHY1_RST     7u   // PMU1CRU SOFTRST_CON03 / CON04 的三个 PHY1 复位
#define RKG_DISP_PF_HPD          8u   // SYS_GRF SOC_STATUS1 bit24
#define RKG_DISP_PF_HDMI1_FREE   9u   // VOP2 DSP_IF_EN bit5 = 0（固件没在用 hdmi1）
#define RKG_DISP_PF_ESMART_PD    10u  // VOP2 SYS_STATUS0 bit15 = 0（ESMART 已上电）
#define RKG_DISP_PF_COUNT        11u

static const PCSTR RkgDispPort1PreflightNames[RKG_DISP_PF_COUNT] = {
  "pd_vo1", "clk_vo1", "clk_hdmitx1", "clk_hdmihdp1", "clk_hdptx1", "clk_vo1grf",
  "clk_gpio0", "phy1_rst", "hpd", "hdmi1_free", "esmart_pd",
};

static const PCSTR RkgDispPort1PreflightOk[2] = { "miss", "ok" };
static const PCSTR RkgDispPort1PreflightIgnored = "ignored";   // 换模式不判本口自己的使能位

// 就绪准备需要的四项结果。其它调用方不传这个出参，预检与日志行为不变。
// Verdict 是这一拍的结论串（"ready" 或 "missing <项名…>"），接上入口把它带进跳过的原因行。
#define RKG_DISP_PORT1_VERDICT_LEN 160u

typedef struct _RKG_DISP_PORT1_START_CHECK {
  ULONG DspIfEn;
  ULONG Hpd;
  ULONG OtherMiss;
  CHAR  Verdict[RKG_DISP_PORT1_VERDICT_LEN];
} RKG_DISP_PORT1_START_CHECK, *PRKG_DISP_PORT1_START_CHECK;

// 映射一个页（读或写）。快照只读，写回要可写；两者都 PAGE_NOCACHE。读完由调用者解映射。
// 失败返回 NULL：调用者把该块的项按"没取到"记，不当成读到 0。
static volatile ULONG *
RkgDispModeMapPageEx (ULONG64 Phys, ULONG Len, ULONG Protect)
{
  PHYSICAL_ADDRESS Pa;

  Pa.QuadPart = (LONGLONG)Phys;
  return (volatile ULONG *)MmMapIoSpaceEx(Pa, Len, Protect | PAGE_NOCACHE);
}

// 只读映射一个页（PAGE_READONLY | PAGE_NOCACHE）；读完由调用者解映射。失败返回 NULL：调用者把该页的项按不满足记。
static volatile ULONG *
RkgDispModeMapPage (ULONG64 Phys, ULONG Len)
{
  return RkgDispModeMapPageEx(Phys, Len, PAGE_READONLY);
}

static ULONG
RkgDispModeRead32 (volatile ULONG *Page, ULONG Off)
{
  return READ_REGISTER_ULONG((PULONG)((PUCHAR)Page + Off));
}

// 按地址读一页里的一个偏移。只读；映射失败返回 FALSE，*Val 不动。
static BOOLEAN
RkgDispModeReadPage (ULONG64 Phys, ULONG Len, ULONG Off, PULONG Val)
{
  volatile ULONG *Page;

  if (Off + sizeof(ULONG) > Len) {
    return FALSE;
  }
  Page = RkgDispModeMapPage(Phys, Len);
  if (Page == NULL) {
    return FALSE;
  }
  *Val = RkgDispModeRead32(Page, Off);
  MmUnmapIoSpace((PVOID)Page, Len);
  return TRUE;
}

// 判一项的满足。电源域与时钟门的取值口径见 dispout_regs.h 的“第二个口的上电前提”一节。
// IgnoreOwnEnable：换模式时端口已由本驱动点亮，DSP_IF_EN bit5 必然是 1；这一项只对未点亮的接上路径有意义，
// 换模式把它按“已满足”记（日志写 ignored）而不是判 miss。其余项与接上路径完全一致。
static BOOLEAN
RkgDispPort1PreflightEx (PRKG_DISP Disp, BOOLEAN IgnoreOwnEnable, PRKG_DISP_PORT1_START_CHECK Start,
                         BOOLEAN StartRecheck)
{
  volatile ULONG *Page;
  ULONG   Gate59 = 0, Gate61 = 0, Gate72 = 0, Gate73 = 0;
  ULONG   PmPwr = 0, PmStatus = 0;
  ULONG   PmuCruGate5 = 0, Srst3 = 0, Srst4 = 0;
  ULONG   SocStatus1 = 0;
  ULONG   HpdLevel = 0;
  ULONG   VopCon2 = 0;
  ULONG   DspIfEn = 0, DspIfCtrl = 0, SysStatus0 = 0;
  BOOLEAN Ok[RKG_DISP_PF_COUNT];
  BOOLEAN CruRead = FALSE, PmuRead = FALSE, PmuCruRead = FALSE, SysGrfRead = FALSE, Vop2Read = FALSE;
  ULONG   Miss = 0;
  ULONG   i;
  CHAR    Verdict[RKG_DISP_PORT1_VERDICT_LEN];

  for (i = 0; i < RKG_DISP_PF_COUNT; i++) {
    Ok[i] = FALSE;
  }
  if (Start != NULL) {
    RtlZeroMemory(Start, sizeof(*Start));
  }
  if (Disp == NULL) {
    return FALSE;                              // 防御：调用点恒非空
  }

  // CRU：四个门寄存器都在第 0 页（GATE_CON73 = +0x924）。一次映射读四个，读完立刻解映射。
  // 映射失败时保持 CruRead = FALSE：四个门项都按不满足记，绝不当成“读到 0 就是门开”。
  Page = RkgDispModeMapPage(RKG_DISP_CRU_PHYS, RKG_DISP_GRF_WIN_LEN);
  if (Page != NULL) {
    Gate59 = RkgDispModeRead32(Page, RKG_DISP_CRU_GATE_CON(59));
    Gate61 = RkgDispModeRead32(Page, RKG_DISP_CRU_GATE_CON(61));
    Gate72 = RkgDispModeRead32(Page, RKG_DISP_CRU_GATE_CON(72));
    Gate73 = RkgDispModeRead32(Page, RKG_DISP_CRU_GATE_CON(73));
    MmUnmapIoSpace((PVOID)Page, RKG_DISP_GRF_WIN_LEN);
    CruRead = TRUE;
  }
  PmuRead = (BOOLEAN)(RkgDispModeReadPage(RKG_DISP_PMU1_PHYS, RKG_DISP_PMU1_LEN, RKG_DISP_PMU1_PWR_OFF, &PmPwr) &&
                      RkgDispModeReadPage(RKG_DISP_PMU1_PHYS, RKG_DISP_PMU1_LEN, RKG_DISP_PMU1_STATUS_OFF, &PmStatus));
  Page = RkgDispModeMapPage(RKG_DISP_PMU1CRU_PHYS, RKG_DISP_PMU1CRU_LEN);
  if (Page != NULL) {
    PmuCruGate5 = RkgDispModeRead32(Page, RKG_DISP_PMU1CRU_GATE5_OFF);
    Srst3 = RkgDispModeRead32(Page, RKG_DISP_PMU1CRU_SRST_CON03_OFF);
    Srst4 = RkgDispModeRead32(Page, RKG_DISP_PMU1CRU_SRST_CON04_OFF);
    MmUnmapIoSpace((PVOID)Page, RKG_DISP_PMU1CRU_LEN);
    PmuCruRead = TRUE;
  }
  SysGrfRead = RkgDispModeReadPage(RKG_DISP_SYS_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, RKG_DISP_SYS_GRF_SOC_STATUS1_OFF,
                                   &SocStatus1);
  (VOID)RkgDispModeReadPage(RKG_DISP_VOP_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, RKG_DISP_VOP_GRF_VOP_CON2_OFF, &VopCon2);

  // VOP2 主窗（Start 已映射）里的三处接口位。
  if (Disp->Vop2 != NULL && Disp->Vop2Len >= RKG_DISP_VOP2_SYS_STATUS0 + sizeof(ULONG)) {
    DspIfEn = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
    DspIfCtrl = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_CTRL);
    SysStatus0 = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0);
    Vop2Read = TRUE;
  }

  // 逐项判满足。电源域：请求位 = 0 且完成位 = 1；时钟门与 GPIO0 门：GFLAGS 下 bit = 0 是开。
  // 每个条件都先带“这一页读到了没有”，否则映射失败时全 0 会被当成满足。
  Ok[RKG_DISP_PF_PD_VO1] = (BOOLEAN)(PmuRead &&
                                     ((PmPwr >> RKG_DISP_PMU1_PD_VO1_BIT) & 1u) == 0 &&
                                     ((PmStatus >> RKG_DISP_PMU1_PD_VO1_ST_BIT) & 1u) == 1u);
  Ok[RKG_DISP_PF_CLK_VO1] = (BOOLEAN)(CruRead && (Gate59 & RKG_DISP_CRU_GATE59_VO1_BITS) == 0);
  Ok[RKG_DISP_PF_CLK_HDMITX1] = (BOOLEAN)(CruRead &&
                                          (Gate61 & (1u << RKG_DISP_CRU_GATE61_HDMITX1_BIT)) == 0 &&
                                          (Gate61 & (1u << RKG_DISP_CRU_GATE61_HDMITX1_REF_BIT)) == 0);
  Ok[RKG_DISP_PF_CLK_HDMIHDP1] = (BOOLEAN)(CruRead && (Gate73 & (1u << RKG_DISP_CRU_GATE73_HDMIHDP1_BIT)) == 0);
  Ok[RKG_DISP_PF_CLK_HDPTX1] = (BOOLEAN)(CruRead && (Gate72 & (1u << RKG_DISP_CRU_GATE72_PCLK_HDPTX1_BIT)) == 0);
  Ok[RKG_DISP_PF_CLK_VO1GRF] = (BOOLEAN)(CruRead && (Gate59 & (1u << RKG_DISP_CRU_GATE59_VO1GRF_BIT)) == 0);
  Ok[RKG_DISP_PF_CLK_GPIO0] = (BOOLEAN)(PmuCruRead &&
                                        (PmuCruGate5 & (1u << RKG_DISP_PMU1CRU_GATE5_PCLK_GPIO0_BIT)) == 0);
  Ok[RKG_DISP_PF_PHY1_RST] = PmuCruRead;       // 只记现值：点亮序列自己先置位三个复位再放开
  // HPD 这一项取掩码后的电平（纯函数 RkgDispCalcHpdMasked，掩码 = RkgDispHpdTestMask 的当前值）：测试开关
  // bit1 置位时这里必须和热插拔线程的采样、开机播种看到同一个电平，否则会出现"守护以为拔了、点亮那一路
  // 以为还接着"。日志与判定用的都是这同一个量（掩码不作用时它等于读到的原始位）。
  HpdLevel = RkgDispCalcHpdMasked((SocStatus1 >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u, RkgDispHpdTestMask(Disp),
                                  RKG_DISP_PORT1);
  Ok[RKG_DISP_PF_HPD] = (BOOLEAN)(SysGrfRead && HpdLevel != 0u);
  Ok[RKG_DISP_PF_HDMI1_FREE] = (BOOLEAN)(IgnoreOwnEnable ||
                                         (Vop2Read && (DspIfEn & RKG_DISP_VOP2_DSP_IF_HDMI1_EN) == 0));
  Ok[RKG_DISP_PF_ESMART_PD] = (BOOLEAN)(Vop2Read && (SysStatus0 & (1u << RKG_DISP_VOP2_ESMART_PD_STATUS_BIT)) == 0);

  // 缺哪几项：按项名顺序列出。
  (VOID)RtlStringCbCopyA(Verdict, sizeof(Verdict), "ready");
  for (i = 0; i < RKG_DISP_PF_COUNT; i++) {
    if (!Ok[i]) {
      if (Miss == 0) {
        (VOID)RtlStringCbCopyA(Verdict, sizeof(Verdict), "missing");
      }
      Miss++;
      (VOID)RtlStringCbCatA(Verdict, sizeof(Verdict), " ");
      (VOID)RtlStringCbCatA(Verdict, sizeof(Verdict), RkgDispPort1PreflightNames[i]);
    }
  }

  if (Start != NULL) {
    Start->DspIfEn = DspIfEn;
    Start->Hpd = (ULONG)HpdLevel;
    Start->OtherMiss = Miss;
    if (!Ok[RKG_DISP_PF_HDMI1_FREE] && Start->OtherMiss != 0) {
      Start->OtherMiss--;
    }
    (VOID)RtlStringCbCopyA(Start->Verdict, sizeof(Start->Verdict), Verdict);
  }
  // 启动收尾后的复检若仍缺项，用 W 再写全各项值。其余预检保持 I 行与字段。
  GpuLog((StartRecheck && Miss != 0) ? 'W' : 'I', RKG_DISP_LOG_MODE " %s: pd_vo1 0x%08lx/0x%08lx %s, "
         "clk_vo1 0x%08lx %s, clk_hdmitx1 0x%08lx %s, clk_hdmihdp1 0x%08lx %s, clk_hdptx1 0x%08lx %s, "
         "clk_vo1grf 0x%08lx %s, clk_gpio0 0x%08lx %s, phy1_rst 0x%08lx/0x%08lx %s, hpd %lu %s, "
         "hdmi1_free 0x%08lx %s, esmart_pd 0x%08lx %s, vop_con2 0x%08lx, dsp_if_ctrl 0x%08lx: %s",
         StartRecheck ? "port 1 start preflight recheck" : "port 1 preflight",
         PmPwr, PmStatus, RkgDispPort1PreflightOk[Ok[RKG_DISP_PF_PD_VO1] ? 1 : 0],
         Gate59, RkgDispPort1PreflightOk[Ok[RKG_DISP_PF_CLK_VO1] ? 1 : 0],
         Gate61, RkgDispPort1PreflightOk[Ok[RKG_DISP_PF_CLK_HDMITX1] ? 1 : 0],
         Gate73, RkgDispPort1PreflightOk[Ok[RKG_DISP_PF_CLK_HDMIHDP1] ? 1 : 0],
         Gate72, RkgDispPort1PreflightOk[Ok[RKG_DISP_PF_CLK_HDPTX1] ? 1 : 0],
         Gate59, RkgDispPort1PreflightOk[Ok[RKG_DISP_PF_CLK_VO1GRF] ? 1 : 0],
         PmuCruGate5, RkgDispPort1PreflightOk[Ok[RKG_DISP_PF_CLK_GPIO0] ? 1 : 0],
         Srst3, Srst4, RkgDispPort1PreflightOk[Ok[RKG_DISP_PF_PHY1_RST] ? 1 : 0],
         (ULONG)HpdLevel,
         RkgDispPort1PreflightOk[Ok[RKG_DISP_PF_HPD] ? 1 : 0],
         DspIfEn, IgnoreOwnEnable ? RkgDispPort1PreflightIgnored
                                  : RkgDispPort1PreflightOk[Ok[RKG_DISP_PF_HDMI1_FREE] ? 1 : 0],
         SysStatus0, RkgDispPort1PreflightOk[Ok[RKG_DISP_PF_ESMART_PD] ? 1 : 0],
         VopCon2, DspIfCtrl, Verdict);

  return (BOOLEAN)(Miss == 0);
}

// 第二个口的就绪准备：设备启动与热插拔接上两条路径共用。交回遗留 hdmi1 时，HPD 一直为高，等不到新的热插拔边沿；
// PortMask 含第二个口且唯一缺项是 hdmi1_free 时先复用停设备收尾，再复检一次。其它缺项保持只读拒绝。
// 换模式与电源恢复仍走 Ex：它们在自己的序列里已经处理了 hdmi1 的使能位。
// Verdict 非空时写出这一拍的结论（"ready" 或 "missing <项名…>"）；VerdictLen 是它的字节数。
_Use_decl_annotations_
BOOLEAN
RkgDispPort1Preflight (PRKG_DISP Disp, PSTR Verdict, size_t VerdictLen, PRKG_DISP_PORT1_PREP Prep)
{
  RKG_DISP_PORT1_START_CHECK Start;
  RKG_DISP_PORT1_START_CHECK Again;
  RKG_DISP_PORT1_PREP        Done;
  BOOLEAN                    Ready;
  ULONG                      DspIfEn;
  ULONG                      Clear;
  ULONG                      Readback;
  ULONG                      Win;
  RKG_DISP_LAYER_WIN         WinRec;
  uint32_t                   MstOff;
  uint32_t                   CtrlOff;
  uint32_t                   WinCtrl;
  PCSTR                      Why;

  RtlZeroMemory(&Done, sizeof(Done));
  if (Prep != NULL) {
    RtlZeroMemory(Prep, sizeof(*Prep));
  }
  if ((Verdict != NULL) && (VerdictLen != 0)) {
    Verdict[0] = '\0';
  }
  Ready = RkgDispPort1PreflightEx(Disp, FALSE, &Start, FALSE);
  if ((Verdict != NULL) && (VerdictLen != 0)) {
    (VOID)RtlStringCbCopyA(Verdict, VerdictLen, Start.Verdict);
  }
  if (Ready || Disp == NULL || (Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) == 0 ||
      RkgDispCalcPort1StartCleanup(Start.DspIfEn, Start.Hpd, Start.OtherMiss) == 0u) {
    if (Prep != NULL) {
      *Prep = Done;
    }
    return Ready;
  }
  GpuLog('I', RKG_DISP_LOG_MODE " port 1 start preflight: hdmi1 is still enabled (dsp_if_en 0x%08lx, hpd %lu, "
         "other missing %lu); running the port 1 device-stop cleanup, then checking once more",
         Start.DspIfEn, Start.Hpd, Start.OtherMiss);
  Done.CleanupRan = TRUE;
  // 收尾与 DSP_IF_EN 的读、算、写、读回都在 Disp->Lock 里：同一寄存器的其他写者（视频端口一层的点亮与撤回、第一个口
  // 的整组写回）都持这把锁，锁外读改写会与热插拔线程或提交交错而丢位。RkgDispPort1Off 自己再拿一次（KMUTEX 可重入）。
  RkgLockAcquire(&Disp->Lock);
  // 热装留下的本口桌面窗口：旧驱动卸载时把 port 1 交回固件帧缓冲（CLUSTER1 win_en = 1）而不清使能位。新驱动第一次
  // 绑定读到使能位已置 1 会按"别人开着的"跳过（dispout_vop2.c 的 RkgDispLayerBindCommon），第二个口再也绑不上。
  // RkgDispLayerUnbind 关不掉它：它按 Disp->Desk.LayerEntry.On 判"本口没绑"，新驱动这时正是 0。所以在这里按窗口记录读硬件
  // 使能位，已打开就按 RkgDispDeskClose 的关窗表关掉（不依赖 LayerEntry）。
  // 位置在 RkgDispPort1Off 之前：那一步把 VP1 交回待机，此后本口没有帧起点，关窗的 CFG_DONE 不会自清；这里 hdmi1_en
  // 还没清、VP1 仍在出帧，Wait = TRUE 的自清轮询在 PASSIVE 上安全（超时上限见 RkgDispVop2Wait）。
  // 窗口编号取本口"当前桌面窗口"的记录（与 RkgDispVop2DeskWin 同一个量：static，跨文件用这个字段）。
  Win = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT1], 0, 0);
  if (Win != 0u && RkgDispCalcLayerWindow((uint32_t)Win, &WinRec) != 0u &&
      RkgDispCalcMpoWinRegs((uint32_t)Win, &MstOff, &CtrlOff) != 0u) {
    // 使能位在窗口块里的 REGION0_CTRL（Esmart）或 WIN_CTRL0（Cluster）：MpoWinRegs 给的是块内偏移，窗口块偏移取窗口表。
    WinCtrl = RkgDispVop2ReadReg(Disp, WinRec.Offset + CtrlOff);
    if ((WinCtrl & RKG_DISP_LAYER_WIN_EN) != 0u) {
      Why = NULL;
      if (RkgDispDeskClose(Disp, RKG_DISP_PORT1, TRUE, NULL, NULL, &Why)) {
        GpuLog('I', RKG_DISP_LOG_MODE " port 1 start preflight: leftover desktop window %lu was still enabled "
               "(win_ctrl 0x%08lx); closed before the device-stop cleanup so the port 1 layer bind can succeed",
               Win, (ULONG)WinCtrl);
      } else {
        // 关不掉也照旧做后面的收尾：这一笔失败只是让后面的绑定继续按"别人开着"跳过，与改动前一样，不额外回退。
        GpuLog('W', RKG_DISP_LOG_MODE " port 1 start preflight: leftover desktop window %lu is still enabled "
               "(win_ctrl 0x%08lx) but the close failed: %s; the device-stop cleanup continues",
               Win, (ULONG)WinCtrl, (Why != NULL) ? Why : "unknown");
      }
    } else {
      GpuLog('I', RKG_DISP_LOG_MODE " port 1 start preflight: leftover desktop window %lu is already closed "
             "(win_ctrl 0x%08lx); nothing to close", Win, (ULONG)WinCtrl);
    }
  }
  RkgDispPort1Off(Disp, TRUE);
  // 新驱动第一次启动时视频端口一层没有第二个口的点亮记录（RkgDispVpLit 为假），RkgDispVpRestore 一笔不写，
  // 固件留下的 hdmi1_en 要在这里补清。
  // 只在启动收尾与接上两条路径写 DSP_IF_EN；以访问层的读改写底值（RkgDispVop2ReadCached）为底，只清 hdmi1_en，
  // 第一个口字段与其它位都保留。读回核对读硬件。
  DspIfEn = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_DSP_IF_EN);
  if ((DspIfEn & RKG_DISP_VOP2_DSP_IF_HDMI1_EN) != 0u) {
    Clear = (ULONG)RkgDispCalcPort1StartClearHdmi1(DspIfEn);
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_DSP_IF_EN, Clear);
    Done.ClearRan = TRUE;
    Readback = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
    GpuLog((Readback == Clear) ? 'I' : 'W',
           RKG_DISP_LOG_MODE " port 1 start preflight: hdmi1 enable clear %s (dsp_if_en before 0x%08lx, "
           "wrote 0x%08lx, readback 0x%08lx)", (Readback == Clear) ? "succeeded" : "failed", DspIfEn, Clear, Readback);
  }
  RkgLockRelease(&Disp->Lock);
  Ready = RkgDispPort1PreflightEx(Disp, FALSE, &Again, TRUE);
  if ((Verdict != NULL) && (VerdictLen != 0)) {
    (VOID)RtlStringCbCopyA(Verdict, VerdictLen, Again.Verdict);
  }
  if (Prep != NULL) {
    *Prep = Done;
  }
  return Ready;
}

// ---- 第二个口的点亮、换模式与关输出 ------------------------------------------------------------------------
// 三个入口都在 PASSIVE 调、进入后持 Disp->Lock，只服务 RKG_DISP_PORT1。硬件序列分给三层：
//   1. 一次性准备（接上时）：GRF 复用（VO1 的 SCLIN/SDAIN/MODE 与 SYS_GRF 的 HPD 通路）→ TX_ON 输出高。
//   2. 每个模式都要做的：PHY 锁相环（CmnInit）→ VP1 时序（VpLightUp）→ HDMI 控制器（CtrlConfig，AVI 的 VIC
//      按模式给）→ 扰码与显示器 SCDC（LinkSet，字符率高于 340 MHz 时）→ PHY lane（LaneInit）→ 清 avmute。
//      顺序照旧路径与 EDK2：VP1 先出时序，控制器的三路内部
//      时钟才全开（CMU_STATUS = 0x255），控制器配置才不被 CMU 守卫跳过。
//   3. 撤回：关扰码与清显示器 SCDC（LinkOff，排在第一步，VP1 撤回之后控制器时钟就关了）→
//      关图层 → VpRestore（等待机回执）→ PHY1 复位（StopCleanup）→ TX_ON 恢复。
// 失败收口：校验失败不动硬件；硬件序列失败按相反顺序撤回；换模式再按 1080p60 重做一次，
// 再失败关输出、Tgt[1].Connected = 0。拒绝与跳过都写对象、字段与取值。


// 一个目标这条链路的判据输入：有没有 EDID（HasEdid）、这台显示器的链路上限（LinkMaxKhz，kHz）、显示器有没有声明
// SCDC（ScdcPresent，来自论坛块）。取 EDID 解析一次存下的能力 Tgt[].EdidInfo（EdidInfoValid 非 0 时），不在这里再解析；
// 没有有效能力时 HasEdid = 0、LinkMaxKhz 返回 340000（链路计划按"没有 EDID"只放行 ≤ 340 MHz）、ScdcPresent = 0。
// 这一份只读，不记 EDID 指纹：写回判定要在同一时刻拿"取快照时那台"与当前缓存比，判定这一刻不能顺手把当前
// 缓存记成"取快照时那台"。
// 调用方要么持 Disp->Lock，要么已保证缓存稳定：点亮、换模式、关输出与热插拔线程的每秒守护都在锁里调它
// （热插拔线程的守护也要这份输入，原型在 dispout.h）。
static VOID
RkgDispModeLinkInfoRaw (PRKG_DISP Disp, ULONG Port, uint32_t *HasEdid, uint32_t *LinkMaxKhz, uint32_t *ScdcPresent)
{
  *HasEdid = 0;
  *LinkMaxKhz = RKG_DISP_EDID_LINK_DEFAULT_KHZ;
  *ScdcPresent = 0;
  if (Disp->Tgt[Port].EdidInfoValid == 0 || Disp->Tgt[Port].EdidValid == 0) {
    return;
  }
  *HasEdid = 1;
  *LinkMaxKhz = Disp->Tgt[Port].EdidInfo.LinkMaxKhz;
  *ScdcPresent = Disp->Tgt[Port].EdidInfo.HfScdcPresent;
}

// 端口 0 当前缓存的 EDID 指纹：长度 + 哈希。没有有效 EDID 时 Len = 0、Hash = 0。
// 指纹只回答"是不是同一台显示器"，不回答它能做什么（能力看 RkgDispModeLinkInfoRaw 的另外两格）。
// 哈希本身在 dispout_calc.c 的纯函数里（主机单测用同一份，免得两处各算一套）。
static VOID
RkgDispModePort0EdidFingerprint (PRKG_DISP Disp, uint32_t *Len, uint32_t *Hash)
{
  uint32_t Len1 = 0;
  uint32_t Hash0 = 0;

  if ((Disp->Tgt[RKG_DISP_PORT0].EdidValid != 0) &&
      (Disp->Tgt[RKG_DISP_PORT0].EdidLen >= RKG_DISP_EDID_BLOCK_SIZE) &&
      (Disp->Tgt[RKG_DISP_PORT0].EdidLen <= RKG_DISP_EDID_MAX)) {
    Len1 = (uint32_t)Disp->Tgt[RKG_DISP_PORT0].EdidLen;
    Hash0 = RkgDispCalcEdidFingerprint(Disp->Tgt[RKG_DISP_PORT0].Edid, Len1);
  }
  *Len = Len1;
  *Hash = Hash0;
}

// 记下端口 0 的 EDID 指纹：取快照之后第一次观测到有效 EDID 时，把它冻结成"取快照时那台"。
// 快照在第一次读 EDID 之前取（dispout_core.c 的 RkgDispStart 先取快照，描述符查询与模式表重建才读 EDID），
// 快照那一刻缓存是空的，所以"取快照时那台"只能按取快照之后的第一次观测来认。
// 冻结之后不再改：换过显示器时冻结的那一份仍是开机那台，写回判定才比得出"换过"。
// 调用方持 Disp->Lock（热插拔线程的每秒守护与换模式在锁里观测端口 0 的 EDID）。
static VOID
RkgDispModePort0EdidNote (PRKG_DISP Disp)
{
  uint32_t Len;
  uint32_t Hash;
  uint64_t Cur;

  RkgDispModePort0EdidFingerprint(Disp, &Len, &Hash);
  // 长度与指纹合成一个 64 位量整体读写（Disp->Port0.Port0SnapEdid）。写方在停止设备那条路径不持锁
  // （靠"两条线程已停"保证），两次独立的 32 位写会让人读到"长度已更新、指纹还是旧的"那一瞬，误判成"现在没有 EDID"。
  // 读用 InterlockedCompareExchange64（不改值、只取值），写用 InterlockedExchange64。
  Cur = (uint64_t)InterlockedCompareExchange64(&Disp->Port0.Port0SnapEdid, 0, 0);
  if ((RKG_DISP_EDID_PACK_LEN(Cur) == 0u) && (Len != 0u)) {
    InterlockedExchange64(&Disp->Port0.Port0SnapEdid, (LONG64)RKG_DISP_EDID_PACK(Len, Hash));
  }
}

// 公开入口：判据输入与上面那份读法一样；端口 0 时顺带记一次 EDID 指纹——热插拔线程每秒的守护与换模式都经这里
// 观测端口 0 的 EDID，写回判定拿冻结的那一份与当前缓存比。
_Use_decl_annotations_
VOID
RkgDispModeLinkInfo (PRKG_DISP Disp, ULONG Port, uint32_t *HasEdid, uint32_t *LinkMaxKhz, uint32_t *ScdcPresent)
{
  RkgDispModeLinkInfoRaw(Disp, Port, HasEdid, LinkMaxKhz, ScdcPresent);
  if (Port == RKG_DISP_PORT0) {
    RkgDispModePort0EdidNote(Disp);
  }
}

// 模式能否编程：锁相环有参数且 VP 时序能算出来，再过一次链路计划：字符率高于 600 MHz（要 HDMI 2.1
// 的 FRL，不实施）、高于回退开关、高于这台显示器的链路上限、或要扰码但显示器没声明 SCDC 的模式都不点亮。
// 算不出来时一笔硬件都不写。*Reason 给静态原因串（拒因英文名，日志写得出对象与取值）。
// 调用方不得持 Disp->Lock：本函数自己短持一次锁读 EDID，链路计划的开关上限取 RkgDispCreate 记下的像素口径值。
// 线路位深与 PHY 码率的唯一来源；定义在点亮序列那一段。
static VOID RkgDispModeDeepPickEx (PRKG_DISP Disp, ULONG Port, uint32_t PixelKhz, uint32_t Enc, PCSTR WhyOverride,
                                   BOOLEAN Log, uint32_t *Bits, uint32_t *Rate);
static VOID RkgDispModeOutputTiming (const RKG_DISP_EDID_MODE *Mode, uint32_t Stereo, RKG_DISP_EDID_MODE *Out,
                                     uint32_t *RightLine, uint32_t *GapLines, BOOLEAN *Fp);
static uint32_t RkgDispModeStereoForSink (PRKG_DISP Disp, ULONG Port, uint32_t Stereo);

static BOOLEAN
RkgDispModeUsable (PRKG_DISP Disp, ULONG Port, const RKG_DISP_EDID_MODE *Mode, uint32_t Stereo, PCSTR *Reason)
{
  RKG_DISP_PHY_ROPLL Cfg;
  RKG_DISP_LINK_PLAN Plan;
  RKG_DISP_EDID_MODE OutMode;
  uint32_t           OutClockKhz;
  uint32_t           HasEdid;
  uint32_t           LinkMaxKhz;
  uint32_t           ScdcPresent;
  uint32_t           PlanState;
  uint32_t           Enc;
  uint32_t           Bits = 8u;
  uint32_t           PllRate = 0u;
  BOOLEAN            Fp = FALSE;
  ULONG              SwitchMax;

  if (Reason != NULL) {
    *Reason = NULL;
  }
  if (Mode == NULL) {
    return FALSE;
  }
  // 这一次要出的编码、位深、这台 EDID 的链路上限与开关在同一拍取。位深与点亮序列同一个来源（RkgDispModeDeepPickEx：
  // 新接口取系统选定的位深，旧入口取策略并核对锁相环），锁相环、VP 时序与链路计划都按帧封装后的输出时钟算；
  // AVI/VIC 不属于这里的预检，仍由点亮序列按原二维模式写。
  RkgLockAcquire(&Disp->Lock);
  RkgDispModeOutputTiming(Mode, RkgDispModeStereoForSink(Disp, Port, Stereo), &OutMode, NULL, NULL, &Fp);
  OutClockKhz = (uint32_t)OutMode.ClockKhz;
  if (Fp && OutClockKhz == 0u) {
    RkgLockRelease(&Disp->Lock);
    if (Reason != NULL) {
      *Reason = "frame packing output timing overflow";
    }
    return FALSE;
  }
  Enc = RkgDispCalcYuvEncoding(Port, Disp->FirstPortModeset,
                               Disp->Tgt[Port].SetTimingValid, Disp->Tgt[Port].SetTimingEncoding);
  RkgDispModeDeepPickEx(Disp, Port, OutClockKhz, Enc, NULL, FALSE, &Bits, &PllRate);
  RkgDispModeLinkInfo(Disp, Port, &HasEdid, &LinkMaxKhz, &ScdcPresent);
  SwitchMax = Disp->HdmiMaxPixelKhz;
  RkgLockRelease(&Disp->Lock);
  if (PllRate == 0u || !RkgDispHdptxRopllFromBitRate(PllRate, &Cfg)) {
    if (Reason != NULL) {
      *Reason = (Enc == RKG_DISP_WIRE_YUV420) ? "no pll parameters for this 4:2:0 char rate"
                                             : "no pll parameters for this char rate";
    }
    return FALSE;
  }
  if (RkgDispCalcVpTiming(Port, &OutMode, 0u, NULL, 0u, NULL, NULL) == 0u) {
    if (Reason != NULL) {
      *Reason = "no usable vp timing";
    }
    return FALSE;
  }
  // 链路判定用当拍的开关与这台 EDID 的上限，字符率按这一次的编码算（4:2:0 分母 16）；开关按像素时钟口径原样传进去。
  PlanState = RkgDispCalcLinkPlanWire(OutClockKhz, Bits, Enc, HasEdid, LinkMaxKhz, ScdcPresent, SwitchMax, &Plan);
  if (PlanState != RKG_DISP_LINK_PLAN_OK) {
    if (Reason != NULL) {
      *Reason = RkgDispCalcLinkPlanName(PlanState);
    }
    return FALSE;
  }
  return TRUE;
}

// 从 EDID 解析一次存下的能力（Tgt[].EdidInfo）里取视频能力块的 QS/QY 与 HDMI 2.0 判定的两个来源。没有有效能力时
// HasEdid = 0，QS/QY/Scdc/Y420 都返回 0；有 EDID 但没有视频能力数据块时 HasEdid = 1、QS/QY = 0（按不可选处理）。
// Scdc = 论坛块字节 6 bit7（显示器有 SCDC），Y420 = Y420VDB 或 Y420CMDB 位图有任一 VIC；两者按 Linux 的
// is_hdmi2_sink 同口径合成"是 HDMI 2.0 显示器"（出处见 dispout_hdmiqp.h 的 RkgDispHdmiQpAviVic）。只填 Info，
// 不分配模式表。
static VOID
RkgDispModeEdidRange (PRKG_DISP Disp, ULONG Port, uint32_t *Qs, uint32_t *Qy, uint32_t *HasEdid,
                      uint32_t *Scdc, uint32_t *Y420)
{
  CONST RKG_DISP_EDID_INFO *Info = &Disp->Tgt[Port].EdidInfo;
  uint32_t                  I;

  *Qs = 0;
  *Qy = 0;
  *HasEdid = 0;
  *Scdc = 0;
  *Y420 = 0;
  if (Disp->Tgt[Port].EdidInfoValid == 0 || Disp->Tgt[Port].EdidValid == 0) {
    return;
  }
  *HasEdid = 1;
  *Qs = Info->CtaQs;
  *Qy = Info->CtaQy;
  *Scdc = (Info->HfScdcPresent != 0u) ? 1u : 0u;
  for (I = 0u; I < RKG_DISP_EDID_VIC_MAP_BYTES; I++) {
    if (Info->Y420VdbVic[I] != 0u || Info->Y420CmdbVic[I] != 0u) {
      *Y420 = 1u;
      break;
    }
  }
}

// AVI 的 VIC 原因行（第二个口；规则回的原因不是 MODE、NONE 才走到）：写模式 VIC、AVI 实际写的 VIC、HDMI VIC、
// 原因名与规则四个输入的取值。同一（端口，原因）只写第一次，之后只计数。调用路径有的持 Disp->Lock、有的
// 不持（点亮序列、换模式与 EDID 读到后的补写不同），去重位图与计数用 Interlocked 改。PASSIVE。
static VOID
RkgDispModeAviVicNote (PRKG_DISP Disp, ULONG Port, uint32_t Why, uint32_t ModeVic, uint32_t AviVic,
                       uint32_t HdmiVic, uint32_t VsiSent, uint32_t Scdc, uint32_t Y420, uint32_t VicFromEdid)
{
  ULONG Bit;

  if (Port >= RKG_DISP_PORT_COUNT || Why >= RKG_DISP_HDMIQP_AVI_VIC_WHY_COUNT) {
    return;
  }
  Bit = 1u << Why;
  if ((InterlockedOr(&Disp->InfoFrame.AviVicSeen[Port], (LONG)Bit) & Bit) != 0) {
    InterlockedIncrement(&Disp->InfoFrame.AviVicCount[Port][Why]);
    return;
  }
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u avi vic: mode vic %u -> avi vic %u, hdmi vic %u (%s; vendor infoframe "
         "sent %u, sink hdmi 2.0 %u: scdc %u y420 %u, vic from the edid %u)", Port, ModeVic, AviVic, HdmiVic,
         RkgDispHdmiQpAviVicName(Why), VsiSent, (Scdc != 0u || Y420 != 0u) ? 1u : 0u, Scdc, Y420, VicFromEdid);
  InterlockedIncrement(&Disp->InfoFrame.AviVicCount[Port][Why]);
}

// 填一份 AVI 参数。VIC 取模式；第二个口的 AVI VIC 按规则算（RkgDispHdmiQpAviVic：HDMI 1.4b 四档 4K
// 与 HDMI 1.4 显示器等情形写 0，本驱动不发厂商信息帧），第一个口 AVI 写模式的 VIC（写表不碰）。Q 与来源取
// RgbRange 开关和 EDID 的 QS（规则在 dispout_calc.c 的 RkgDispCalcAviRangePlan）。同一个模式每次换模式都重算，
// EDID 读到之后下一次提交就按它写。
static VOID
RkgDispModeAviCfg (PRKG_DISP Disp, ULONG Port, uint32_t Vic, RKG_DISP_HDMIQP_AVI_CFG *Cfg)
{
  RKG_DISP_AVI_RANGE_PLAN Plan;
  uint32_t                Qs;
  uint32_t                Qy;
  uint32_t                HasEdid;
  uint32_t                Scdc;
  uint32_t                Y420;
  uint32_t                AviVic;
  uint32_t                HdmiVic;
  uint32_t                Why;

  Scdc = 0;
  Y420 = 0;
  RkgDispModeEdidRange(Disp, Port, &Qs, &Qy, &HasEdid, &Scdc, &Y420);
  RtlZeroMemory(Cfg, sizeof(*Cfg));
  Cfg->Vic = Vic;
  if (Port == RKG_DISP_PORT1) {
    // 第二个口：AVI 的 VIC 按规则算；厂商信息帧本驱动不发，VsiSent 恒传 0。模式表里带 VIC 的模式都来自
    // 这台显示器的 EDID，VicFromEdid 取 HasEdid；没有 EDID 时表里只有 1080p60 这一条（VIC 16，规则仍然返回 MODE）。
    Why = RkgDispHdmiQpAviVic(Vic, 0u, (Scdc != 0u || Y420 != 0u) ? 1u : 0u, HasEdid, &AviVic, &HdmiVic);
    Cfg->AviVic = AviVic;
    Cfg->HdmiVic = HdmiVic;
    if (Why != RKG_DISP_HDMIQP_AVI_VIC_MODE && Why != RKG_DISP_HDMIQP_AVI_VIC_NONE) {
      RkgDispModeAviVicNote(Disp, Port, Why, Vic, AviVic, HdmiVic, 0u, Scdc, Y420, HasEdid);
    }
  } else {
    Cfg->AviVic = Vic;
    Cfg->HdmiVic = 0u;
  }
  Cfg->Qs = Qs;
  Cfg->Qy = Qy;
  (VOID)RkgDispCalcAviRangePlan(HasEdid, Qs, Vic, Disp->RgbRange, &Plan);
  Cfg->Q = Plan.Q;
  Cfg->Source = Plan.Source;
  // AVI 的 Y 字段按本目标记录的编码；记录未生效时回 RGB。
  Cfg->Encoding = RkgDispCalcYuvEncoding(Port, Disp->FirstPortModeset,
                                         Disp->Tgt[Port].SetTimingValid, Disp->Tgt[Port].SetTimingEncoding);
  // 色度按本目标记录的输出色彩空间。12（G2084_P2020）且记录生效时写 BT.2020（C = 3、EC = 6）；
  // 其余情形写 0。复制模式与第一个口归固件时记录不生效（SetTimingValid = 0），色度因此不写。
  Cfg->Colorimetry = ((Disp->Tgt[Port].SetTimingValid != 0u) &&
                      (Disp->Tgt[Port].SetTimingColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020)) ? 1u : 0u;
}

// 按本目标记录的输出色彩空间开、停或重发 DRM 静态元数据信息帧。记录是 12（G2084_P2020）且生效时，
// 用喂本口的源待写槽里的 28 字节元数据造帧（序号 0 = 还没收到过元数据，按缺省帧发），写一次信息帧；其它情形
// 本口在发就停掉，没在发就一笔不写（缺省路径与起点逐项相同）。调用方持 Disp->Lock、PASSIVE。
// 返回 TRUE = 状态与记录一致；FALSE = 写失败或控制器时钟没全开（原因已由 RkgDispHdmiQpDrmFrameSet 写出）。
BOOLEAN
RkgDispModeHdrInfo (PRKG_DISP Disp, ULONG Port)
{
  RKG_DISP_HDR10_METADATA Meta;
  uint8_t                 Frame[RKG_DISP_DRM_IF_BYTES];
  ULONG                   Feed;
  uint32_t                Seq = 0u;
  uint32_t                HasMeta = 0u;
  BOOLEAN                 Skipped = FALSE;
  PCSTR                   Why = NULL;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return FALSE;
  }
  if ((Disp->Tgt[Port].SetTimingValid != 0u) &&
      (Disp->Tgt[Port].SetTimingColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020)) {
    RtlZeroMemory(&Meta, sizeof(Meta));
    Feed = Disp->Tgt[Port].Feed;
    if (Feed < RKG_DISP_SRC_COUNT) {
      // 按序号锁读待写槽；写侧一直在改时按缺省帧发、序号记 0，热插拔线程下一拍按稳定的序号重发
      if (RkgDispHdmiQpHdrMetaRead(Disp, Feed, &Meta, &Seq) && Seq != 0u) {
        HasMeta = 1u;
      } else {
        Seq = 0u;
      }
    }
    RkgDispHdmiQpDrmFrame((HasMeta != 0u) ? &Meta : NULL, Frame);
    if (!RkgDispHdmiQpDrmFrameSet(Disp, Port, Frame, Seq, &Skipped, &Why)) {
      GpuLog('W', RKG_DISP_LOG_MODE " port %lu drm infoframe: the hdr10 color space is on but the frame was not written (%s)",
             Port, (Why != NULL) ? Why : "unknown");
      return FALSE;
    }
    if (Skipped) {
      GpuLog('W', RKG_DISP_LOG_MODE " port %lu drm infoframe: the hdr10 color space is on but the controller clocks are off; "
             "the frame is not written yet", Port);
      return FALSE;
    }
    return TRUE;
  }
  if (Disp->InfoFrame.Drm[Port].On == 0u) {
    return TRUE;                             // 没在发：缺省路径一笔不写
  }
  if (!RkgDispHdmiQpDrmFrameSet(Disp, Port, NULL, 0u, &Skipped, &Why)) {
    GpuLog('W', RKG_DISP_LOG_MODE " port %lu drm infoframe: the color space left hdr10 but the frame was not stopped (%s)",
           Port, (Why != NULL) ? Why : "unknown");
    return FALSE;
  }
  return TRUE;
}

// 时序提交把某目标的输出色彩空间在 0 与 12 之间切换之后调一次：按新记录重写 AVI（带色度）并开或停
// 信息帧。端口没点亮时没有 AVI 可重写，记录留给下一次点亮（点亮序列按同一份记录带色度并发帧）。
// 显示器关着的口（PortPowerOff 非 0：系统关了显示器，或恢复接管重做失败后等重试）同样不动硬件：第一个口这时
// PHY0 在复位里、没有像素时钟，第二个口已撤回。唤醒按同一份记录重做换模式或点亮，AVI 的色度与信息帧在那里写。
// 写不写由纯函数 RkgDispCalcHdrSwitchGate 判。调用方持 Disp->Lock、PASSIVE。*AviResult 与 *DrmResult 给调用方
// 写一行日志。回 RKG_DISP_HDR_SWITCH_*（dispout_regs.h）：0 = 失败，1 = 已切换，2 = 端口没点亮、留给下一次点亮，
// 3 = 显示器关着、留给唤醒。
_Use_decl_annotations_
uint32_t
RkgDispModeHdrSwitch (PRKG_DISP Disp, ULONG Port, PCSTR *AviResult, PCSTR *DrmResult)
{
  RKG_DISP_HDMIQP_AVI_CFG Avi;
  uint32_t                Vic;
  uint32_t                Lit;
  uint32_t                Gate;
  BOOLEAN                 Skipped = FALSE;

  if (AviResult != NULL) {
    *AviResult = "not attempted";
  }
  if (DrmResult != NULL) {
    *DrmResult = "not attempted";
  }
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_HDR_SWITCH_FAILED;
  }
  if (Port == RKG_DISP_PORT1) {
    Lit = RkgDispVpLit(Disp, RKG_DISP_PORT1) ? 1u : 0u;
    Vic = (uint32_t)Disp->Port1.Port1Applied.Vic;
  } else {
    Lit = (Disp->Port0.Port0AppliedValid != 0) ? 1u : 0u;
    Vic = (uint32_t)Disp->Port0.Port0Applied.Vic;
  }
  Gate = RkgDispCalcHdrSwitchGate(Lit, (uint32_t)Disp->Mon.PortPowerOff[Port]);
  if (Gate != RKG_DISP_HDR_SWITCH_DONE) {
    if (AviResult != NULL) {
      *AviResult = (Gate == RKG_DISP_HDR_SWITCH_POWER_OFF) ? "display off, deferred to the wake-up mode set"
                                                           : "port not lit, deferred to the next lightup";
    }
    if (DrmResult != NULL) {
      *DrmResult = "deferred";
    }
    return Gate;
  }
  RkgDispModeAviCfg(Disp, Port, Vic, &Avi);
  if (!RkgDispHdmiQpAviRewrite(Disp, Port, &Avi, &Skipped)) {
    if (AviResult != NULL) {
      *AviResult = "rewrite failed";
    }
    return RKG_DISP_HDR_SWITCH_FAILED;
  }
  if (Skipped != FALSE) {
    // 控制器时钟没全开时重写入口一笔不写、回成功：AVI 的色度没有换过来，不能按"已切换"报。信息帧同样写不进，
    // 不再试；下一次换模式或点亮按记录重写。
    if (AviResult != NULL) {
      *AviResult = "rewrite skipped (controller clocks off)";
    }
    return RKG_DISP_HDR_SWITCH_FAILED;
  }
  if (AviResult != NULL) {
    *AviResult = "rewritten";
  }
  if (!RkgDispModeHdrInfo(Disp, Port)) {
    if (DrmResult != NULL) {
      *DrmResult = "write failed";
    }
    return RKG_DISP_HDR_SWITCH_FAILED;
  }
  if (DrmResult != NULL) {
    *DrmResult = (Disp->InfoFrame.Drm[Port].On != 0u) ? "on" : "off";
  }
  return RKG_DISP_HDR_SWITCH_DONE;
}

// 这一模式在显式立体状态下要不要按 HDMI 1.4 帧封装输出。Stereo 必须由调用方按"这次要写的模式"显式给出：
// 请求模式取本次提交的源状态，换回/写回取提交前生效输出的状态；提交记账已经先行，这里不能实时读 Src[].Stereo。
static BOOLEAN
RkgDispModeFpStereo (const RKG_DISP_EDID_MODE *Mode, uint32_t Stereo)
{
  return (Mode != NULL && Stereo != 0u && Mode->Fp3d != 0u && Mode->Interlaced == 0u) ? TRUE : FALSE;
}

// 非提交路径（热插拔、显示器唤醒）取当拍 authoritative 的源状态。提交硬件路径不用它：那里的状态必须显式传递，
// 换模式与回滚可能对应不同的记账状态。调用方持 Disp->Lock。
static uint32_t
RkgDispModeStereoNow (PRKG_DISP Disp, ULONG Port)
{
  ULONG Feed;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return 0u;
  }
  Feed = Disp->Tgt[Port].Feed;
  return (Feed < RKG_DISP_SRC_COUNT && Disp->Src[Feed].Stereo != 0) ? 1u : 0u;
}

// 本口当前接收端是否按 HDMI 处理（与控制器配置同一判据）：没有解析出的 EDID 时按 HDMI；有解析结果时必须
// 有 HDMI VSDB。DVI 接收端不收任何信息帧，帧封装与 3D/2D VSI 都不因立体源而启用。
static uint32_t
RkgDispModeSinkHdmi (PRKG_DISP Disp, ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || Disp->Tgt[Port].EdidInfoValid == 0) {
    return 1u;
  }
  return (Disp->Tgt[Port].EdidInfo.HasHdmiVsdb != 0) ? 1u : 0u;
}

// 交给输出时序的立体状态：DVI 接收端一律折成非立体，行为与没有立体支持时逐项相同。
static uint32_t
RkgDispModeStereoForSink (PRKG_DISP Disp, ULONG Port, uint32_t Stereo)
{
  return (Stereo != 0u && RkgDispModeSinkHdmi(Disp, Port) != 0u) ? 1u : 0u;
}

// 输出时序：显式立体状态且模式可帧封装时用 RkgS3dTiming 的加倍时钟与纵向时序；否则原样复制。
// *Fp 非空时带回是不是帧封装。RightLine/GapLines 只在帧封装时有意义，其余为 0。
static VOID
RkgDispModeOutputTiming (const RKG_DISP_EDID_MODE *Mode, uint32_t Stereo, RKG_DISP_EDID_MODE *Out,
                         uint32_t *RightLine, uint32_t *GapLines, BOOLEAN *Fp)
{
  BOOLEAN FramePacking = RkgDispModeFpStereo(Mode, Stereo);

  if (RightLine != NULL) {
    *RightLine = 0u;
  }
  if (GapLines != NULL) {
    *GapLines = 0u;
  }
  if (FramePacking) {
    uint32_t Total = Mode->VTotal;
    uint32_t Clock2 = RkgDispCalcFpOutClockKhz((uint32_t)Mode->ClockKhz, Stereo, (uint32_t)Mode->Fp3d,
                                               (uint32_t)Mode->Interlaced);
    BOOLEAN Fits = (BOOLEAN)(Clock2 != 0u && Total <= 0x7FFFu &&
                             (uint32_t)Mode->VDisplay + Total <= 0xFFFFu &&
                             (uint32_t)Mode->VSyncStart + Total <= 0xFFFFu &&
                             (uint32_t)Mode->VSyncEnd + Total <= 0xFFFFu);

    if (Fits && RkgS3dTiming(Mode, Out, RightLine, GapLines) != 0u) {
      if (Fp != NULL) {
        *Fp = TRUE;
      }
      return;
    }
    // 需要帧封装但加倍时钟或纵向时序装不进字段时，不能把原二维时序当成立体输出写出去。保留 Fp = TRUE、
    // 输出时钟置 0：预检按无可用时钟拒绝，点亮序列防御性地在第一笔写之前失败。
    *Out = *Mode;
    Out->ClockKhz = 0;
    if (Fp != NULL) {
      *Fp = TRUE;
    }
    return;
  }
  *Out = *Mode;
  if (Fp != NULL) {
    *Fp = FALSE;
  }
}

// 本口实际出的线路编码与位深：控制器配置写成后记下的那一份（Disp->Output.Wire.Port[]，由 dispout_hdmiqp.c 填）。没有记录时
// （本驱动还没配过这个口的控制器，第一个口由固件点亮）按 RGB 8 位：固件只出 RGB 8 位。调用方持 Disp->Lock。
static VOID
RkgDispModeWireNow (PRKG_DISP Disp, ULONG Port, uint32_t *Encoding, uint32_t *Bits)
{
  *Encoding = RKG_DISP_WIRE_RGB;
  *Bits = 8u;
  if (Disp->Output.Wire.Port[Port].Valid != 0) {
    *Encoding = (uint32_t)Disp->Output.Wire.Port[Port].Encoding;
    if (Disp->Output.Wire.Port[Port].Bits != 0) {
      *Bits = (uint32_t)Disp->Output.Wire.Port[Port].Bits;
    }
  }
}

// 提交按这个模式要出的线路编码与位深（目标记录与位深策略，与点亮序列同一份口径）是否与本口实际在出的相同。不同时
// 提交按换模式处理：Linux 把输出格式、位深与量化范围的变化都当作模式变化，走整次停用与启用
// [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/display/drm_hdmi_state_helper.c:917-927]。四个出参给调用方写日志，
// 可为 NULL。调用方持 Disp->Lock。
_Use_decl_annotations_
BOOLEAN
RkgDispModeWireSame (PRKG_DISP Disp, ULONG Port, const RKG_DISP_EDID_MODE *Mode, uint32_t Stereo, uint32_t *WantEnc,
                     uint32_t *WantBits, uint32_t *NowEnc, uint32_t *NowBits)
{
  uint32_t We;
  uint32_t Wb = 8u;
  uint32_t Rate = 0u;
  uint32_t Ne;
  uint32_t Nb;
  uint32_t OutStereo;

  if (Disp == NULL || Mode == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return TRUE;
  }
  OutStereo = RkgDispModeStereoForSink(Disp, Port, Stereo);
  We = RkgDispCalcYuvEncoding(Port, Disp->FirstPortModeset, Disp->Tgt[Port].SetTimingValid,
                              Disp->Tgt[Port].SetTimingEncoding);
  RkgDispModeDeepPickEx(Disp, Port,
                        RkgDispCalcFpOutClockKhz((uint32_t)Mode->ClockKhz, OutStereo, (uint32_t)Mode->Fp3d,
                                                 (uint32_t)Mode->Interlaced),
                        We, NULL, FALSE, &Wb, &Rate);
  RkgDispModeWireNow(Disp, Port, &Ne, &Nb);
  if (WantEnc != NULL) {
    *WantEnc = We;
  }
  if (WantBits != NULL) {
    *WantBits = Wb;
  }
  if (NowEnc != NULL) {
    *NowEnc = Ne;
  }
  if (NowBits != NULL) {
    *NowBits = Nb;
  }
  {
    // 立体也是线路状态：进入立体要改出帧封装时序与 3D VSI，退出立体要写 2D 尾随帧。VSI 状态单独不够：
    // 拔线清理可能已把使能清掉而 VP/PHY 仍按帧封装输出，所以再按真正写成的输出时钟比较一次。缺输出时钟
    // 只表示固件输出或快照写回后记录失效；这两类都没有可信任的帧封装记录，不能拿本次 desired mode 反推当前
    // 硬件。期望帧封装而记录缺失时必须走完整换模式；期望非帧封装时仍可匹配固件/快照的二维输出。
    uint32_t WantFp = (RkgDispModeFpStereo(Mode, OutStereo) != FALSE) ? 1u : 0u;
    uint32_t WantVsi = (WantFp != 0u) ? RKG_DISP_VSI_STATE_3D
                       : ((Disp->InfoFrame.VsiState[Port] == RKG_DISP_VSI_STATE_OFF) ? RKG_DISP_VSI_STATE_OFF
                                                                            : RKG_DISP_VSI_STATE_2D_TRAILER);
    uint32_t WantOutKhz = RkgDispCalcFpOutClockKhz((uint32_t)Mode->ClockKhz, OutStereo, (uint32_t)Mode->Fp3d,
                                                   (uint32_t)Mode->Interlaced);
    uint32_t NowOutKhz = (uint32_t)Disp->Output.PortOutClockKhz[Port];
    uint32_t OutputSame;

    if (NowOutKhz != 0u) {
      OutputSame = (NowOutKhz == WantOutKhz) ? 1u : 0u;
    } else {
      OutputSame = (WantFp == 0u) ? 1u : 0u;
    }
    return (BOOLEAN)(We == Ne && Wb == Nb && OutputSame != 0u && Disp->InfoFrame.VsiState[Port] == WantVsi);
  }
}

// 本口这一模式这一编码的线路位深与 PHY 码率，点亮、换模式、显示器电源恢复与模式可用性判定都经这里，同一份位深：
//   * 新接口提交、线路格式记录有效时取系统选定的位深（Tgt[].SetTimingBits），所有编码都一样；
//   * 旧入口取位深策略（RkgDispCalcDeepColor，读 EDID 解析一次存下的能力 Tgt[].EdidInfo），策略给 10 位而锁相环对
//     10 位码率没有参数时返回 8 位（RkgDispCalcWireBits）。
// *Rate = RkgDispCalcWirePhyRateKhz（字符率 × 10，4:2:2 按像素时钟）。Log 非 0 时写一行结论（位深、来源与原因、字符率与
// 码率），WhyOverride 非空时结论的原因用它：点亮序列内读 EDID 失败时写"edid read failed"，不写策略对空缓存回的"没声明
// dc_30bit"——原因是读取失败，不是显示器的能力。调用方持 Disp->Lock。
static VOID
RkgDispModeDeepPickEx (PRKG_DISP Disp, ULONG Port, uint32_t PixelKhz, uint32_t Enc, PCSTR WhyOverride, BOOLEAN Log,
                       uint32_t *Bits, uint32_t *Rate)
{
  RKG_DISP_PHY_ROPLL Cfg;
  uint32_t           PolicyBits = 8u;
  uint32_t           PolicyRate = 0u;
  uint32_t           Pll10;
  uint32_t           Why;
  ULONG              StValid = Disp->Tgt[Port].SetTimingValid;

  Why = RkgDispCalcDeepColor((uint32_t)Disp->DeepColor, Port,
                             (Disp->Tgt[Port].EdidInfoValid != 0) ? &Disp->Tgt[Port].EdidInfo : NULL, PixelKhz,
                             &PolicyBits, &PolicyRate);
  Pll10 = RkgDispCalcWirePhyRateKhz(PixelKhz, 10u, Enc);
  Pll10 = (Pll10 != 0u && RkgDispHdptxRopllFromBitRate(Pll10, &Cfg)) ? 1u : 0u;
  *Bits = RkgDispCalcWireBits((uint32_t)StValid, (uint32_t)Disp->Tgt[Port].SetTimingBits, PolicyBits, Pll10);
  *Rate = RkgDispCalcWirePhyRateKhz(PixelKhz, *Bits, Enc);
  if (Log) {
    GpuLog('I', RKG_DISP_LOG_MODE " port %lu wire depth: %u bit (%s: %s), encoding %lu, char %u khz, tmds %u khz", Port,
           *Bits, (StValid != 0) ? "selected by the os" : "deep color policy",
           (StValid != 0) ? "SetTimingBits" :
           ((WhyOverride != NULL) ? WhyOverride :
            ((PolicyBits == 10u && *Bits != 10u) ? "no pll parameters for the 10-bit rate, 8 bit"
                                                 : RkgDispCalcDeepColorWhyName(Why))),
           (ULONG)Enc, RkgDispCalcWireCharKhz(PixelKhz, *Bits, Enc), *Rate);
  }
}

// 点亮、换模式与显示器电源恢复的位深：同 RkgDispModeDeepPickEx，写结论行。调用方持 Disp->Lock。
static VOID
RkgDispModeDeepPick (PRKG_DISP Disp, ULONG Port, uint32_t PixelKhz, uint32_t Enc, uint32_t *Bits, uint32_t *Rate)
{
  RkgDispModeDeepPickEx(Disp, Port, PixelKhz, Enc, NULL, TRUE, Bits, Rate);
}

// 提交沿用固件时序、不经点亮时补写本口的位深结论行（何时写由 RkgDispCalcPort0WireNote 定）。位深、编码与输出时钟的
// 取法与 RkgDispModeWireSame 相同，结论行与点亮时同一格式。调用方持 Disp->Lock。
_Use_decl_annotations_
VOID
RkgDispModeWireNote (PRKG_DISP Disp, ULONG Port, const RKG_DISP_EDID_MODE *Mode, uint32_t Stereo)
{
  uint32_t Enc;
  uint32_t Bits = 8u;
  uint32_t Rate = 0u;

  if (Disp == NULL || Mode == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  Enc = RkgDispCalcYuvEncoding(Port, Disp->FirstPortModeset, Disp->Tgt[Port].SetTimingValid,
                               Disp->Tgt[Port].SetTimingEncoding);
  RkgDispModeDeepPickEx(Disp, Port,
                        RkgDispCalcFpOutClockKhz((uint32_t)Mode->ClockKhz, RkgDispModeStereoForSink(Disp, Port, Stereo),
                                                 (uint32_t)Mode->Fp3d, (uint32_t)Mode->Interlaced),
                        Enc, NULL, TRUE, &Bits, &Rate);
}

// 按一个模式点亮本口：两个口共用的唯一点亮序列，接上、换模式与显示器电源恢复都走这里。顺序照 Linux 的
// vop2_crtc_atomic_enable：PHY 锁相环（像素时钟）→ VP 时序与 CFG_DONE → 清待机 → 控制器、链路、lane、清 avmute
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1941-1947]。调用前本口必须已停止出图：第二个口已撤回
// （RkgDispVpLit 为假），第一个口已进待机（RkgDispModeVpOff），否则 VpLightUp 会拒绝。
// 端口差异只有三处，都由 Port 决定：
//   * 一次性准备（GRF 复用、TX_ON）：只有第二个口在 FromScratch = TRUE 时做；第一个口由固件做好，换模式入口在
//     调本函数之前只读核对。
//   * 序列内读 EDID：只有第二个口（RkgDispEdidLightPending 对端口 0 恒返回 0）。
//   * 失败处置：第二个口按 RkgDispCalcModeUndo 给出的已完成步骤反序撤回；第一个口这里一笔不撤，由调用方按路径
//     处置（Commit 换模式按快照写回固件时序，显示器上电走 1080p60 回落或关输出，RkgDispCalcModeUndo 对端口 0 返回 0）。
// 位深与码率按 RkgDispModeDeepPickEx 取，与模式可用性判定同一份。AVI 参数在序列内读 EDID 之后、控制器配置之前算。
// PASSIVE，调用者持 Disp->Lock。*Why 给静态原因串；OutStep 非空时失败写出步骤号（RKG_DISP_P0SET_STEP_PHY_PLL..AVMUTE）。
// TestFail 非 0 时 PHY lane 一步按失败处理，走与 lane 真失败同一条路径（测试开关 DispTestCommitFail：Commit 时第一个口
// bit0、第二个口 bit1；第一个口上电时 bit4 仅请求模式、bit5 每一次尝试）。
static BOOLEAN
RkgDispModeProgram (PRKG_DISP Disp, ULONG Port, const RKG_DISP_EDID_MODE *Mode, uint32_t Stereo, BOOLEAN FromScratch,
                    uint32_t TestFail, _Out_opt_ uint32_t *OutStep, PCSTR *Why)
{
  RKG_DISP_HDMIQP_AVI_CFG Avi;
  uint32_t           Bits;
  uint32_t           Rate;
  uint32_t           Bits0;        // 序列内读 EDID 之前的线路位深
  uint32_t           EdidPending;  // 这一次点亮要不要在序列内读一次 EDID
  uint32_t           Done = 0u;    // 已完成的步骤（RKG_DISP_MODE_DONE_*），失败时据此选撤回的步
  uint32_t           Undo;
  uint32_t           Step = RKG_DISP_P0SET_STEP_PHY_PLL;
  NTSTATUS           EdidSt;
  uint32_t           YuvEnc;
  RKG_DISP_EDID_MODE OutMode;      // 写到 VOP 与 PHY 的输出时序；帧封装时是加倍后的时序
  uint32_t           RightLine = 0u;
  uint32_t           GapLines = 0u;
  BOOLEAN            FramePacking = FALSE;
  PCSTR   W = NULL;

  *Why = NULL;
  if (OutStep != NULL) {
    *OutStep = RKG_DISP_P0SET_STEP_CHECK;
  }
  // 本口这一次的线路编码：按本目标的线路格式记录。VP、窗口、GRF 与 AVI 按同一个值写。
  YuvEnc = RkgDispCalcYuvEncoding(Port, Disp->FirstPortModeset, Disp->Tgt[Port].SetTimingValid,
                                  Disp->Tgt[Port].SetTimingEncoding);
  RkgDispModeOutputTiming(Mode, RkgDispModeStereoForSink(Disp, Port, Stereo), &OutMode, &RightLine, &GapLines,
                          &FramePacking);
  if (FramePacking && OutMode.ClockKhz == 0) {
    *Why = "frame packing output timing overflow";
    return FALSE;
  }
  if (FramePacking) {
    uint64_t Pixels = (uint64_t)Mode->HTotal * Mode->VTotal;
    uint32_t Hz = (Pixels != 0u) ? (uint32_t)(((uint64_t)Mode->ClockKhz * 1000u + Pixels / 2u) / Pixels) : 0u;

    GpuLog('I', RKG_DISP_LOG_MODE " port %lu frame packing %ux%u@%u: clock %u khz, vtotal %u, right view at line %u",
           Port, (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, Hz, (ULONG)OutMode.ClockKhz, (ULONG)OutMode.VTotal,
           RightLine);
  }
  // 位深与码率按策略取。第二个口点亮之前读不了 EDID（DDC 的 I2CM 要控制器三路内部时钟，最早在 VP1 出时序
  // 之后全开；PHY1 在复位中读它会 SError，见文件头），所以开关 DeepColor 非 0 且缓存没有有效 EDID 时
  //（设备启动、显示器打开、关着期间插拔后的第一次点亮）：先按"没读 EDID"的 8 位缺省配锁相环——策略对空缓存
  // 恒返回 8 位与像素时钟 × 10——结论行等 VP1 出时序、序列内读完 EDID 再写一次；位深变了把锁相环按新码率
  // 重锁一次，模式与点亮次数不变。开关为 0 或缓存有效时：点亮这一次就按当时的缓存定并写结论行。
  EdidPending = RkgDispEdidLightPending(Port, Disp->DeepColor, Disp->Tgt[Port].EdidValid,
                                        (uint32_t)Disp->Tgt[Port].EdidLen);
  if (EdidPending != 0u) {
    Bits = 8u;
  } else {
    RkgDispModeDeepPick(Disp, Port, (uint32_t)OutMode.ClockKhz, YuvEnc, &Bits, &Rate);
  }
  // PHY 码率 = 字符率 × 10（4:2:0 按半速档，8 位 1080p60 = 742 500 kHz 是表项；4:2:2 按像素时钟）。
  Rate = RkgDispCalcWirePhyRateKhz((uint32_t)OutMode.ClockKhz, Bits, YuvEnc);
  if (Port == RKG_DISP_PORT1 && FromScratch) {
    if (!RkgDispHdmiQpGrfIomux(Disp, Port)) {
      *Why = "grf iomux failed";
      return FALSE;
    }
    if (!RkgDispHdmiQpTxOnSet(Disp, Port)) {
      *Why = "tx_on failed";
      RkgDispHdmiQpTxOnRestore(Disp, Port);    // 防御：置位失败时没改寄存器，空操作
      return FALSE;
    }
    Disp->LightUp.ModePrepared = TRUE;
    Done |= RKG_DISP_MODE_DONE_PREP;
  }
  // PHY 先置位三个复位，再按策略给出的码率写锁相环并等锁定（10 位 = 像素时钟 × 12.5）。CmnInit 一开始就置复位，
  // 失败时 PHY 同样不是进入前的样子，所以先记"PHY 已动"。
  Step = RKG_DISP_P0SET_STEP_PHY_PLL;
  Done |= RKG_DISP_MODE_DONE_PHY;
  // PHY 的位深按 RkgDispCalcWirePhyBpc 配（4:2:2 恒为 8，与码率同一口径）；线路记录与 AVI 仍按 Bits。
  if (!RkgDispHdptxPhyCmnInit(Disp, Port, Rate, RkgDispCalcWirePhyBpc(YuvEnc, Bits))) {
    *Why = "phy pll failed";
    goto Fail;
  }
  // VP 时序（含后处理、bg_dly、LINE_FLAG 与极性）与 VP 级四项（DSP_CTRL 整字、背景、core 分频、OVL_CTRL 本 VP 位）
  // 按这次的线路编码与位深一次写好、同一笔提交，standby 随 DSP_CTRL 那一笔清掉。这一步也写本口的接口位与像素时钟源。
  // VpLightUp 失败时自己按相反顺序撤回，所以只在成功之后记"VP 已点亮"。
  Step = RKG_DISP_P0SET_STEP_VP2;
  if (!RkgDispVpLightUp(Disp, Port, &OutMode, YuvEnc, Bits, &W)) {
    *Why = (W != NULL) ? W : "vp light up failed";
    goto Fail;
  }
  Done |= RKG_DISP_MODE_DONE_VP;
  // VP1 出时序之后控制器的三路内部时钟已全开（下一步控制器配置的守卫在这一档放行，板上 cmu_status 0x255），
  // DDC 可读：这里在序列内读一次 EDID，再按策略定一次位深与码率。只读一次：失败不重试，按 8 位点亮并在结论行写
  // "edid read failed"，缓存留给下一次连接。点亮之前（本函数开头）不读：PHY1 还在复位中或控制器时钟没全开，读了会 SError。
  if (EdidPending != 0u) {
    EdidSt = RkgDispDdcReadEdid(Disp, Port);
    if (!NT_SUCCESS(EdidSt)) {
      RkgDispModeDeepPickEx(Disp, Port, (uint32_t)OutMode.ClockKhz, YuvEnc, RkgDispDeepEdidFailName, TRUE, &Bits, &Rate);
      GpuLog('W', RKG_DISP_LOG_MODE " port %lu lightup: the edid read failed (status 0x%08x): lighting at 8 bit, "
             "no retry until the next connection", Port, (ULONG)EdidSt);
    } else {
      Bits0 = Bits;
      RkgDispModeDeepPick(Disp, Port, (uint32_t)OutMode.ClockKhz, YuvEnc, &Bits, &Rate);
      if (Bits != Bits0) {
        // 与已配的位深不同：按原模式只重配位深一次——锁相环按新码率重锁（0x218 的位深分频随这一次写），
        // GRF 的位深字段随下面的控制器配置写。VP 不撤回、不重新点亮，监视器只见到点亮完成时的最终位深。
        GpuLog('I', RKG_DISP_LOG_MODE " port %lu: the edid read changed the wire depth from %u to %u bit: re-locking "
               "the phy pll once at tmds %u khz (same mode, same lightup)", Port, Bits0, Bits, Rate);
        Step = RKG_DISP_P0SET_STEP_PHY_PLL;
        if (!RkgDispHdptxPhyCmnInit(Disp, Port, Rate, RkgDispCalcWirePhyBpc(YuvEnc, Bits))) {
          *Why = "phy pll failed";
          goto Fail;
        }
        // DSP_CTRL 的抖动位随位深（RGB 8 位开、10 位关）：按新位深补写 VP 级四项。
        Step = RKG_DISP_P0SET_STEP_VP2;
        if (!RkgDispVpYuvVpSet(Disp, Port, YuvEnc, Bits)) {
          *Why = "vp output bits failed";
          goto Fail;
        }
      }
    }
  }
  // 控制器配置。AVI 参数在这里算：序列内读到的 EDID 已进缓存，Q、VIC 与 HDMI 2.0 判定都按它。AVI 的 VIC 按模式给；
  // 没有 VIC 的模式写 0（CEA-861 允许不发 VIC）。Q 按 EDID 与 RgbRange 开关给；写完 AVI 之后把查找表的压缩状态同步过去。
  // 控制器配置在颜色格式那笔之后按 RkgDispCalcWirePhyBpc 写 GRF 的 [7:4] 位深字段（10 位而不是 4:2:2 时写 10BPC）。CMU 守卫在这之前自己等三路时钟开（板上实测有
  // 13~26 µs 到几十 ms 的滞后）；等不到时返回 FALSE，这里按失败处置。
  Step = RKG_DISP_P0SET_STEP_CTRL;
  RkgDispModeAviCfg(Disp, Port, (uint32_t)Mode->Vic, &Avi);
  Avi.Encoding = YuvEnc;
  if (!RkgDispHdmiQpCtrlConfig(Disp, Port, &Avi, Bits)) {
    *Why = "hdmi controller config failed";
    goto Fail;
  }
  // VSI 跟在控制器配置的 AVI 之后：进立体写 3D 帧，离开立体且本口进过立体写 2D 尾随帧；从未进过立体不写。
  // DVI 接收端不收信息帧：不写 3D，也不写 2D 尾随帧。只有软件还记着旧 HDMI 接收端留下的非 OFF 状态时，
  // 趁控制器时钟在清一次使能并读回；普通 DVI 点亮（状态本来就是 OFF）不多任何一笔，保持逐字节一致。
  {
    uint32_t SinkHdmi = RkgDispModeSinkHdmi(Disp, Port);
    uint32_t WantVsi = FramePacking ? RKG_DISP_VSI_STATE_3D
                       : ((Disp->InfoFrame.VsiState[Port] == RKG_DISP_VSI_STATE_OFF) ? RKG_DISP_VSI_STATE_OFF
                                                                            : RKG_DISP_VSI_STATE_2D_TRAILER);
    PCSTR    Vw = NULL;
    BOOLEAN  Vsk = FALSE;

    if (SinkHdmi == 0u && WantVsi != RKG_DISP_VSI_STATE_OFF) {
      PCSTR   Ow = NULL;
      BOOLEAN Osk = FALSE;

      GpuLog('I', RKG_DISP_LOG_HDMI " port %lu vsi off: dvi sink, no 3d/2d vendor infoframe is written", Port);
      if (!RkgDispHdmiQpVsiOff(Disp, Port, &Osk, &Ow)) {
        GpuLog('W', RKG_DISP_LOG_MODE " port %lu vsi off for a dvi sink failed (%s); the mode program continues", Port,
               (Ow != NULL) ? Ow : "unknown");
      }
      WantVsi = RKG_DISP_VSI_STATE_OFF;
    }
    if (WantVsi != RKG_DISP_VSI_STATE_OFF) {
      BOOLEAN Vbad = !RkgDispHdmiQpVsiFrameSet(Disp, Port, WantVsi, (uint32_t)Mode->ClockKhz, (uint32_t)Mode->HDisplay,
                                               (uint32_t)Mode->VDisplay, &Vsk, &Vw);

      // 完整点亮不是关停旁路：时钟守卫跳过意味着帧封装输出会没有 3D VSI（或离开立体后没有 2D 尾随帧）却报告成功。
      // skipped 同样按失败回滚，原因写成时钟不在。
      Vbad = (BOOLEAN)(Vbad || Vsk != FALSE);
      if (Vbad) {
        GpuLog('E', RKG_DISP_LOG_MODE " port %lu vsi %s failed for %ux%u clock %u khz (%s%s); treating the mode "
               "program as failed", Port, (WantVsi == RKG_DISP_VSI_STATE_3D) ? "3d frame packing" : "2d trailer",
               (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, (ULONG)Mode->ClockKhz,
               (Vw != NULL) ? Vw : "unknown", (Vsk != FALSE) ? ", clock-guard skip" : "");
        *Why = (Vsk != FALSE) ? "vsi infoframe skipped (controller clocks are off)" : "vsi infoframe failed";
        goto Fail;
      }
    }
  }
  (VOID)RkgDispColorRange(Disp, Port, Avi.Q, Avi.Vic);
  // 控制器配置之后、PHY lane 之前做扰码与显示器 SCDC。链路计划按当拍的模式、这台 EDID 的上限与开关算一次；
  // 要扰码时控制器的三路时钟必已全开（时钟守卫在控制器配置里等过、超时即失败）。LinkSet 写显示器的 0x20 失败回
  // FALSE，按失败处置，不出高码率。不扰码且这一口从没开过扰码（状态"关"）时 LinkSet 零写入。
  {
    RKG_DISP_LINK_PLAN Plan;
    uint32_t           HasEdid;
    uint32_t           LinkMaxKhz;
    uint32_t           ScdcPresent;
    uint32_t           Ps;
    PCSTR              Lw = NULL;

    RkgDispModeLinkInfo(Disp, Port, &HasEdid, &LinkMaxKhz, &ScdcPresent);
    // 链路计划的位深取策略结果：10 位的字符率 = 像素时钟 × 1.25，策略放行的 10 位码率不超过 3 400 000 kHz，
    // 字符率不越过 340 MHz，扰码判定与 8 位相同，日志里的字符率与码率按真实位深写。4:2:0 按每两个像素共用一组
    // 色度算字符率（8 位是一半），4K60 的 297 000 kHz 因此不落到扰码那一档。
    Ps = RkgDispCalcLinkPlanWire((uint32_t)OutMode.ClockKhz, Bits, YuvEnc, HasEdid, LinkMaxKhz, ScdcPresent,
                                 Disp->HdmiMaxPixelKhz, &Plan);
    if (Ps != RKG_DISP_LINK_PLAN_OK) {
      GpuLog('W', RKG_DISP_LOG_MODE " port %lu lit: %ux%u clock %u khz rejected by the link plan (%s); rolling back",
             Port, (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, (ULONG)Mode->ClockKhz, RkgDispCalcLinkPlanName(Ps));
      *Why = RkgDispCalcLinkPlanName(Ps);
      goto Fail;
    }
    if (!RkgDispHdmiQpLinkSet(Disp, Port, &Plan, ScdcPresent, &Lw)) {
      *Why = (Lw != NULL) ? Lw : "scrambling setup failed";
      goto Fail;
    }
  }
  // PHY lane（340 MHz 以上走 1/40 档，其余 1/10 档），成功后清 avmute。
  Step = RKG_DISP_P0SET_STEP_LANE;
  if (TestFail != 0u) {
    if (Port == RKG_DISP_PORT0) {
      if ((TestFail & RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_ALL) != 0u) {
        *Why = "phy lane failed (DispTestCommitFail bit5)";
      } else if ((TestFail & RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_REQ) != 0u) {
        *Why = "phy lane failed (DispTestCommitFail bit4)";
      } else {
        *Why = "phy lane failed (DispTestCommitFail bit0)";
      }
    } else {
      *Why = "phy lane failed (DispTestCommitFail bit1)";
    }
    goto Fail;
  }
  if (!RkgDispHdptxPhyLaneInit(Disp, Port)) {
    *Why = "phy lane failed";
    goto Fail;
  }
  Step = RKG_DISP_P0SET_STEP_AVMUTE;
  if (!RkgDispHdmiQpAvmuteClear(Disp, Port)) {
    *Why = "avmute clear failed";
    goto Fail;
  }
  // 音频包：清 avmute 之后按 platform.md 的配置顺序写音频寄存器（两个口同一个入口）。字符率按真正写成的输出时钟
  // （帧封装时 OutMode.ClockKhz 已加倍）与本口位深、编码算，与链路计划同一个算式 RkgDispCalcWireCharKhz。条件不满足时
  // 一笔不写，原因见 dispout_audio.c 的跳过行。
  (VOID)RkgDispAudioPort1Apply(Disp, Port, RkgDispCalcWireCharKhz((uint32_t)OutMode.ClockKhz, Bits, YuvEnc));
  // 收尾按目标记录的输出色彩空间开或停 DRM 信息帧。记录不是 12 时本口没在发就一笔不写。
  (VOID)RkgDispModeHdrInfo(Disp, Port);
  // 本口实际出的编码与位深只记一份：控制器配置写成时由 dispout_hdmiqp.c 记进 Disp->Output.Wire.Port[]，这里不另记。
  // 立体状态与输出时钟只在整段点亮真正写成后记账：提交失败写回/换回按这一份还原提交前输出，不能实时读新记账。
  Disp->Output.PortAppliedStereo[Port] = (Stereo != 0u) ? 1u : 0u;
  Disp->Output.PortOutClockKhz[Port] = (uint32_t)OutMode.ClockKhz;
  if (OutStep != NULL) {
    *OutStep = Step;
  }
  return TRUE;

Fail:
  if (OutStep != NULL) {
    *OutStep = Step;
  }
  // 按已完成的步骤反序撤回：VP → PHY 复位 → TX_ON。PHY 在复位中时 TX_ON 的高低不影响输出。第一个口不在这里撤回
  // （Undo 为 0），由调用方决定（Commit 写回快照，上电回落 1080p60 或关输出）。
  Undo = RkgDispCalcModeUndo(Port, Done);
  if ((Undo & RKG_DISP_MODE_UNDO_VP) != 0u) {
    RkgDispVpRestore(Disp, Port, FALSE);
  }
  if ((Undo & RKG_DISP_MODE_UNDO_PHY) != 0u) {
    RkgDispHdptxPhyAbort(Disp, Port);
  }
  if ((Undo & RKG_DISP_MODE_UNDO_TXON) != 0u) {
    RkgDispHdmiQpTxOnRestore(Disp, Port);
    Disp->LightUp.ModePrepared = FALSE;
  }
  GpuLog('W', RKG_DISP_LOG_MODE " port %lu lightup %ux%u clock %u khz failed at step %lu (%s): done 0x%lx, undo 0x%lx%s",
         Port, (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, (ULONG)Mode->ClockKhz, (ULONG)Step,
         (*Why != NULL) ? *Why : "unknown step", (ULONG)Done, (ULONG)Undo,
         (Port == RKG_DISP_PORT0) ? " (port 0: handled by the caller)" : "");
  return FALSE;
}

// 关 PHY、撤回 VP 与换模式之前置 avmute 并等 50 ms（RkgDispHdmiQpAvmuteSetBegin 写入，RkgDispHdmiQpAvmuteSetSettle
// 按余下时间等满）。第二个口没在出时序时先由 RkgDispVpLit 判掉，不访问控制器，返回 FALSE；其余情形由
// RkgDispHdmiQpAvmuteSetBegin 自己读 CMU_STATUS 判（时钟关着时跳过写入、只计数），返回 FALSE。置不上不影响后面的步骤：
// avmute 只让显示器在信号中断前先静音，不是关停与换模式的前提。调用者持 Disp->Lock。
// 停止路径把这两件事分开：Begin 只写（第二个口），Settle 在第一个口写回之后只等余下的时间。
static BOOLEAN
RkgDispModeAvmuteBegin (PRKG_DISP Disp, ULONG Port)
{
  if (Port == RKG_DISP_PORT1 && !RkgDispVpLit(Disp, RKG_DISP_PORT1)) {
    return FALSE;
  }
  return RkgDispHdmiQpAvmuteSetBegin(Disp, Port);
}

static VOID
RkgDispModeAvmuteSettle (PRKG_DISP Disp, ULONG Port)
{
  RkgDispHdmiQpAvmuteSetSettle(Disp, Port);
}

static BOOLEAN
RkgDispModeAvmuteOn (PRKG_DISP Disp, ULONG Port)
{
  if (!RkgDispModeAvmuteBegin(Disp, Port)) {
    return FALSE;
  }
  RkgDispModeAvmuteSettle(Disp, Port);
  return TRUE;
}

// 让本口停止出图并等待机回执（WaitHold = TRUE 时）。本层点亮过的口按撤回序列（窗口转换位 → 待机 → 接口位 → CRU）；
// 第一个口由固件点亮、本层没有记录时只进待机，接口位与 dclk 源保持固件的值。已在待机时一笔不写。调用者持 Disp->Lock。
static VOID
RkgDispModeVpOff (PRKG_DISP Disp, ULONG Port, BOOLEAN WaitHold)
{
  BOOLEAN WasLit = RkgDispVpLit(Disp, Port);

  RkgDispVpRestore(Disp, Port, WaitHold);
  if (Port == RKG_DISP_PORT0 && !WasLit) {
    (VOID)RkgDispVpStandby(Disp, Port, WaitHold);
  }
}

// 按端口执行关链路：关扰码、清显示器的 SCDC。写入决定与点亮共用同一份（RkgDispCalcLinkSteps），
// 这里不另比 Disp->Link 状态。端口 1 的拔线、停设备、拓扑或模式变化关口，以及两个口的显示器电源关停都经这里。调用者持 Disp->Lock。
static VOID
RkgDispModeLinkOff (PRKG_DISP Disp, ULONG Port)
{
  uint32_t HasEdid;
  uint32_t LinkMaxKhz;
  uint32_t ScdcPresent;

  RkgDispModeLinkInfo(Disp, Port, &HasEdid, &LinkMaxKhz, &ScdcPresent);
  (VOID)RkgDispHdmiQpLinkOff(Disp, Port, ScdcPresent);
}

// 进过立体的口在关链路、拔线、停设备与关输出时停厂商信息帧。必须在 VP 待机与 PHY 复位之前调：
// 那之后控制器时钟不在，偏移不能再访问。从未进过立体的口返回 FALSE、一笔不写；清位失败、读回不能确认或时钟
// 守卫跳过都不能把状态说成 OFF——硬件可能仍留着使能，下一次非立体编程仍要补 2D 尾随帧。失败只写原因，
// 余下的关停照常继续。调用方持 Disp->Lock。返回 TRUE = 本口做过收尾尝试。
static BOOLEAN
RkgDispModeVsiShutdown (PRKG_DISP Disp, ULONG Port, PCSTR What)
{
  BOOLEAN Skipped = FALSE;
  PCSTR   Why = NULL;
  ULONG   Old;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || Disp->InfoFrame.VsiState[Port] == RKG_DISP_VSI_STATE_OFF) {
    return FALSE;
  }
  Old = Disp->InfoFrame.VsiState[Port];
  if (!RkgDispHdmiQpVsiOff(Disp, Port, &Skipped, &Why)) {
    GpuLog('W', RKG_DISP_LOG_MODE " port %lu vsi off failed during %s (%s); shutdown continues, vsi state %lu", Port,
           (What != NULL) ? What : "output shutdown", (Why != NULL) ? Why : "unknown", Disp->InfoFrame.VsiState[Port]);
  } else if (Skipped != FALSE) {
    GpuLog('I', RKG_DISP_LOG_MODE " port %lu vsi off skipped during %s: controller clocks were already off, state %lu "
           "unchanged (not confirmed off)", Port, (What != NULL) ? What : "output shutdown", Old);
  }
  return TRUE;
}

// 按端口关输出（调用者持 Disp->Lock），定义在 RkgDispModePort0NoClockLog 之后，端口 0 与端口 1 共用。
// 停止路径把第二个口的关输出分成两段：第一段按旧路径的次序做到 avmute 写入，第二段结算余下的等待再做其余步骤。
// 两段之间的第一个口写回承担这段时间，两个口的等待因此并行，而每一口的写入次序仍与旧路径逐笔相同
//（见 RkgDispPort1Mute / RkgDispPort1OffFinish）。
#define RKG_DISP_OFF_PART_FULL           0u   // 一次做完：VSI 收尾、avmute 写入并等满、其余步骤与终态
#define RKG_DISP_OFF_PART_AVMUTE_WRITE   1u   // 只做到 avmute 写入：关表事件与 VSI 收尾之后写 avmute，不等待、不改终态
#define RKG_DISP_OFF_PART_AVMUTE_REST    2u   // 结算 avmute 的余下等待，再做其余步骤与终态（VSI 收尾已做过）
static VOID RkgDispModeOffLocked(PRKG_DISP Disp, ULONG Port, BOOLEAN WaitHold, uint32_t Part);

// 接上第二个口：只读 EDID、记连接态，不点亮（做法与依据见 dispout.h）。口没在出图时先做前提核对与就绪准备
// （锁外：就绪准备经 RkgDispPort1Off 自己拿 Disp->Lock）；接上入口只有启动与热插拔线程两条路径，启动在起线程之前，
// 两者不并发。读 EDID 经 RkgDispPort1EdidRead（自己持 Disp->Lock）。返回 TRUE = 已记连接。
_Use_decl_annotations_
BOOLEAN
RkgDispPort1Connect (PRKG_DISP Disp, PCSTR *Why)
{
  NTSTATUS            St;
  PCSTR               EdidWhy = NULL;
  RKG_DISP_PORT1_PREP Prep;
  CHAR                Verdict[RKG_DISP_PORT1_VERDICT_LEN];
  BOOLEAN             Lit;

  Verdict[0] = '\0';
  if (Why != NULL) {
    *Why = NULL;
  }
  if (Disp == NULL) {
    if (Why != NULL) {
      *Why = "no display context";
    }
    return FALSE;
  }

  RkgLockAcquire(&Disp->Lock);
  Lit = RkgDispVpLit(Disp, RKG_DISP_PORT1);
  RkgLockRelease(&Disp->Lock);
  // 前提核对与就绪准备：开机时第二个口没接、固件又留着 hdmi1_en 时，启动那一次核对因 HPD 低而不做收尾；热插拔
  // 接上时 HPD 已经是高，这里补做同一个就绪准备（停设备的第二个口收尾、清 DSP_IF_EN 的 hdmi1_en），再复检一次。
  // 口在出图时不做：收尾会撤掉正在出图的口。缺项没补上时不读 EDID、报未接。
  if (!Lit && !RkgDispPort1Preflight(Disp, Verdict, sizeof(Verdict), &Prep)) {
    if (Why != NULL) {
      *Why = "port 1 preflight missing";
    }
    // 失败日志写出这一路实际做过的写入。门判不成立时一笔未写；收尾过时写出收尾与 hdmi1_en 清位各自做没做。
    if (!Prep.CleanupRan) {
      GpuLog('W', RKG_DISP_LOG_MODE " port 1 connect skipped: preflight did not report ready; no cleanup and no write");
    } else if (!Prep.ClearRan) {
      GpuLog('W', RKG_DISP_LOG_MODE " port 1 connect skipped: preflight did not report ready; the device-stop cleanup "
             "ran, hdmi1_en was already clear");
    } else {
      GpuLog('W', RKG_DISP_LOG_MODE " port 1 connect skipped: preflight did not report ready; the device-stop cleanup "
             "ran and hdmi1_en was written clear");
    }
    GpuLog('W', RKG_DISP_LOG_MODE " port 1 readiness: %s %s (item values in the preflight line above); child 1 will be "
           "reported disconnected", (Verdict[0] != '\0') ? Verdict : "no verdict",
           Prep.CleanupRan ? "after the cleanup and recheck" : "from the read-only check");
    RkgLockAcquire(&Disp->Lock);
    Disp->Tgt[RKG_DISP_PORT1].Connected = 0;
    RkgLockRelease(&Disp->Lock);
    return FALSE;
  }

  St = RkgDispPort1EdidRead(Disp, &EdidWhy);
  RkgLockAcquire(&Disp->Lock);
  Disp->Tgt[RKG_DISP_PORT1].Connected = 1;
  Disp->Port1.Port1LayerBound = 0;
  RkgLockRelease(&Disp->Lock);
  if (NT_SUCCESS(St)) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 connect: edid %lu byte(s) read (port %s), connection recorded; the os "
           "commit lights the port", (ULONG)Disp->Tgt[RKG_DISP_PORT1].EdidLen, Lit ? "lit" : "off");
  } else {
    GpuLog('W', RKG_DISP_LOG_MODE " port 1 connect: the edid read failed (%s, status 0x%08x, up to %u tries per "
           "block): connection recorded without an edid; the os commit lights the port",
           (EdidWhy != NULL) ? EdidWhy : "unknown step", (ULONG)St, RKG_DISP_DDC_BLOCK_TRIES);
  }
  return TRUE;
}

// 口关着时读 EDID 的入口等链路时钟的节奏：5 ms 一步、最多 10 步。锁相完成后链路时钟随即由 PHY1 给出，等待只为
// 盖住 CMU 状态位的滞后。
#define RKG_DISP_MODE_EDID_OFF_CLK_POLLS   10u
#define RKG_DISP_MODE_EDID_OFF_CLK_POLL_MS 5u

// 读一次第二个口的 EDID，不改变口的状态（说明见 dispout.h）。DDC 的 I2CM 只用控制器的链路时钟：口关着时 PHY1 锁相之后
// CMU_STATUS 是 0x24a（LINKQP 开，IPI 与 VIDQP 关，开发板实测），这一档 I2CM 的寄存器可以访问；IPI 与 VIDQP 两路要等
// VP1 出时序才开，口关着时本入口不出时序，所以除 CMU_STATUS 与 DDC 自己用的 I2CM 寄存器之外，控制器的偏移一个都不碰。
// 撤回与点亮序列失败时相同：PHY1 三个复位置位、TX_ON 恢复进入前值。
_Use_decl_annotations_
NTSTATUS
RkgDispPort1EdidRead (PRKG_DISP Disp, PCSTR *Why)
{
  RKG_DISP_EDID_MODE Mode;
  LARGE_INTEGER      Interval;
  NTSTATUS           St = STATUS_DEVICE_NOT_READY;
  ULONG              Cmu = 0;
  ULONG              I;
  uint32_t           Rate;
  BOOLEAN            Peeked = FALSE;

  if (Why == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  *Why = NULL;
  if (Disp == NULL) {
    *Why = "no display context";
    return STATUS_INVALID_PARAMETER;
  }
  if (!RkgDispEdidModeFromVic(16u, &Mode)) {
    *Why = "vic 16 mode is not in the table";
    return STATUS_NOT_FOUND;
  }
  Rate = RkgDispCalcWirePhyRateKhz((uint32_t)Mode.ClockKhz, 8u, RKG_DISP_WIRE_RGB);

  RkgLockAcquire(&Disp->Lock);
  if (RkgDispVpLit(Disp, RKG_DISP_PORT1)) {
    // 口在出图：控制器的三路时钟开着，直接读（DDC 入口自己过时钟守卫）。持 Disp->Lock 读的锁序见 dispout_ddc.c。
    St = RkgDispDdcReadEdid(Disp, RKG_DISP_PORT1);
    if (!NT_SUCCESS(St)) {
      *Why = "edid read failed";
    }
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 edid read while lit: %s (status 0x%08x, edid %lu byte(s), valid %lu)",
           (*Why != NULL) ? *Why : "edid read ok", (ULONG)St, (ULONG)Disp->Tgt[RKG_DISP_PORT1].EdidLen,
           (ULONG)Disp->Tgt[RKG_DISP_PORT1].EdidValid);
    goto Out;
  }
  if (Disp->LightUp.ModePrepared || RkgDispHdptxResetsReleased(Disp, RKG_DISP_PORT1)) {
    *Why = "port 1 is neither lit nor off";
    GpuLog('W', RKG_DISP_LOG_MODE " port 1 edid read: refused, the port is neither lit nor off (vp1 lit 0, prepared %lu, "
           "phy1 resets released %lu); no register written", (ULONG)Disp->LightUp.ModePrepared,
           (ULONG)RkgDispHdptxResetsReleased(Disp, RKG_DISP_PORT1));
    goto Out;
  }
  if (!RkgDispPort1PreflightEx(Disp, FALSE, NULL, FALSE)) {
    *Why = "port 1 preflight missing";
    GpuLog('W', RKG_DISP_LOG_MODE " port 1 edid while off: refused, preflight did not report ready (values in the "
           "preflight line above); no register written");
    goto Out;
  }
  if (!RkgDispHdmiQpGrfIomux(Disp, RKG_DISP_PORT1)) {
    *Why = "grf iomux failed";
    goto Out;
  }
  if (!RkgDispHdmiQpTxOnSet(Disp, RKG_DISP_PORT1)) {
    *Why = "tx_on failed";
    RkgDispHdmiQpTxOnRestore(Disp, RKG_DISP_PORT1);    // 防御：置位失败时没改寄存器，空操作
    goto Out;
  }
  if (!RkgDispHdptxPhyCmnInit(Disp, RKG_DISP_PORT1, Rate, 8u)) {
    *Why = "phy pll failed";
    goto Undo;
  }
  Interval.QuadPart = -(LONGLONG)(RKG_DISP_MODE_EDID_OFF_CLK_POLL_MS * 10000u);
  for (I = 0; I < RKG_DISP_MODE_EDID_OFF_CLK_POLLS; I++) {
    Peeked = RkgDispHdmiQpCmuPeek(RKG_DISP_PORT1, &Cmu);
    if (!Peeked || RkgDispCalcHdmiQpLinkClockOn(Cmu) != 0u) {
      break;
    }
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
  }
  if (!Peeked || RkgDispCalcHdmiQpLinkClockOn(Cmu) == 0u) {
    *Why = Peeked ? "link clock off" : "cmu_status not readable";
    GpuLog('W', RKG_DISP_LOG_MODE " port 1 edid while off: phy1 pll locked at %u khz but cmu_status 0x%08lx (read %lu) "
           "has the linkqp clock off after %lu poll(s) of %u ms; no ddc access", Rate, Cmu, (ULONG)Peeked, I,
           RKG_DISP_MODE_EDID_OFF_CLK_POLL_MS);
    goto Undo;
  }
  GpuLog('I', RKG_DISP_LOG_MODE " port 1 edid while off: tx_on set, phy1 pll locked at %u khz, cmu_status 0x%08lx "
         "(linkqp clock on after %lu poll(s)); reading the edid with no vp1 timing and no controller config", Rate, Cmu,
         I);
  GpuLogPersistStep();                                 // 风险步骤前落盘：卡死时文件末行就是最后一步
  St = RkgDispDdcReadEdid(Disp, RKG_DISP_PORT1);
  if (!NT_SUCCESS(St)) {
    *Why = "edid read failed";
  }

Undo:
  RkgDispHdptxPhyAbort(Disp, RKG_DISP_PORT1);
  RkgDispHdmiQpTxOnRestore(Disp, RKG_DISP_PORT1);
  GpuLog('I', RKG_DISP_LOG_MODE " port 1 edid while off: %s (status 0x%08x, edid %lu byte(s), valid %lu); phy1 back in "
         "reset, tx_on restored", (*Why != NULL) ? *Why : "edid read ok", (ULONG)St,
         (ULONG)Disp->Tgt[RKG_DISP_PORT1].EdidLen, (ULONG)Disp->Tgt[RKG_DISP_PORT1].EdidValid);
Out:
  RkgLockRelease(&Disp->Lock);
  return St;
}

// ---- 开机时第二个口的后台接上：进度标记与描述符查询的等待（说明见 dispout.h） --------------------------------
// StartDevice 只记连接态并把这些工作交给热插拔线程：系统的子设备状态查询报"已连接"，EDID 读完之前到来的描述符查询等这一次
// 读完（上限 RKG_DISP_PORT1_EDID_WAIT_MS，出处见该宏），读完经连接变化队列报一次（dispout_hpd.c 的
// RkgDispHpdPort1BootConnect）。三个入口都只碰标记与事件，不读寄存器、不拿 Disp->Lock。
_Use_decl_annotations_
VOID
RkgDispPort1EdidBegin (PRKG_DISP Disp)
{
  if (Disp == NULL) {
    return;
  }
  // 先清事件再置"还没读完"：等待方读到非 0 之后一定等得到 End 的那一次置位（不会丢唤醒）。
  KeClearEvent(&Disp->Port1.Port1EdidDone);
  (VOID)InterlockedExchange(&Disp->Port1.Port1EdidPending, 1);
  (VOID)InterlockedExchange(&Disp->Port1.Port1EdidOk, 0);
}

_Use_decl_annotations_
VOID
RkgDispPort1EdidEnd (PRKG_DISP Disp, BOOLEAN Ok)
{
  if (Disp == NULL) {
    return;
  }
  (VOID)InterlockedExchange(&Disp->Port1.Port1EdidOk, (Ok != FALSE) ? 1 : 0);
  (VOID)InterlockedExchange(&Disp->Port1.Port1EdidPending, 0);
  KeSetEvent(&Disp->Port1.Port1EdidDone, IO_NO_INCREMENT, FALSE);
}

_Use_decl_annotations_
BOOLEAN
RkgDispPort1EdidWait (PRKG_DISP Disp, PULONG WaitedMs)
{
  LARGE_INTEGER T;
  ULONG64       Qpc;
  ULONG64       Start;
  ULONG64       Now;

  if (WaitedMs != NULL) {
    *WaitedMs = 0;
  }
  if (Disp == NULL || InterlockedCompareExchange(&Disp->Port1.Port1EdidPending, 0, 0) == 0) {
    return TRUE;
  }
  Start = KeQueryInterruptTimePrecise(&Qpc);
  T.QuadPart = -(LONGLONG)(RKG_DISP_PORT1_EDID_WAIT_MS * 10000u);
  (VOID)KeWaitForSingleObject(&Disp->Port1.Port1EdidDone, Executive, KernelMode, FALSE, &T);
  Now = KeQueryInterruptTimePrecise(&Qpc);
  if (WaitedMs != NULL) {
    *WaitedMs = (ULONG)((Now - Start) / 10000ull);
  }
  // 超时仍没读完：把事件清回，下一次查询重新等（Begin 也会清）。返回这一次读结束没有。
  if (InterlockedCompareExchange(&Disp->Port1.Port1EdidPending, 0, 0) != 0) {
    KeClearEvent(&Disp->Port1.Port1EdidDone);
    return FALSE;
  }
  return TRUE;
}


// RkgDispCalcPort0EdidReadPlan 定，判定次序与第二个口的 RkgDispPort1EdidRead 相同，另在"本层点亮"之后、"口关着"
// 之前多一档"固件点亮着"：第一个口开机时由固件点亮，本层的 VP 与 PHY 复位记录都是 0，没有这一档会被当成口关着
// 去锁相，收尾把 PHY0 复位置位、固件的输出断开。这一档按本驱动的记录（RkgDispCalcPort0FwRecord）与一次只读的
// CMU_STATUS（RkgDispCalcPort0FwLit）判，成立时直接读、PHY0 一笔不写，读失败也不退回锁相。
// PHY_LOCK 一支照第二个口的次序与日志写法。两个口在关停后 PHY 的状态相同（VP 待机、PHY 三个复位置位），差别只有三处：
//   * 第 0 步的前提核对换成纯函数的计划判（REFUSE 时一笔不写，写一行原因与四个取值）；第二个口的
//     RkgDispPort1PreflightEx 核对 hdmi1 的接口位与门，第一个口没有对应物，跳过。
//   * 锁相之前置 Port0PhyTouched：PHY0 从此不是快照的样子，之后的写回按快照时钟重走它（与换模式第 1 步、
//     关停第 4 步同一笔）。
//   * 端口 0 的 GRF 复用、TX_ON 与 GPIO4 归固件与 Windows 的 GPIO 驱动（PrepReadOnly）：GrfIomux 与 TxOnSet 只
//     做只读核对、一笔不写，TxOnRestore 是空操作；收尾只写 PHY0 的关断计划（三个复位置位），TX_ON 无需恢复。
// 计划要读（DIRECT、PHY_LOCK）时先看热插拔：为低时判为 NO_SINK，不读、一笔不写（RkgDispCalcPort0EdidPlanHpd）；
// 为高或读不到时以下各步不变。
// 全程持 Disp->Lock（KMUTEX 可重入：调用方持着锁调进来也成立；持锁挡住提交在读到一半时关 PHY，锁序先 Disp->Lock
// 后本口 DDC 锁，与第二个口相同）。PlanOut 非空时带回所走的计划（调用方的汇总行写它）；失败时 *Why 给静态原因串。
_Use_decl_annotations_
NTSTATUS
RkgDispPort0EdidRead (PRKG_DISP Disp, uint32_t *PlanOut, PCSTR *Why)
{
  RKG_DISP_EDID_MODE Mode;
  LARGE_INTEGER      Interval;
  NTSTATUS           St = STATUS_DEVICE_NOT_READY;
  ULONG              Cmu = 0;
  ULONG              I;
  uint32_t           Rate;
  uint32_t           Plan;
  uint32_t           VpLit;
  uint32_t           Prepared = 0u;      // 第一个口没有一次性准备的状态位（ModePrepared 是第二个口的），恒 0
  uint32_t           Reason = RKG_DISP_P0EDID_WHY_NO_SNAP;
  uint32_t           FwRecord = 0u;      // 本驱动的记录表明 PHY0 仍是固件点亮的样子
  uint32_t           FwCmuRead = 0u;     // 读到了一次 CMU_STATUS（只在 FwRecord 为 1 时读）
  uint32_t           FwLit = 0u;         // 固件点亮着、链路时钟开着
  uint32_t           FwCmuAfterRead = 0u;
  ULONG              FwCmu = 0;
  ULONG              FwCmuAfter = 0;
  ULONG              SocStatus1 = 0;
  uint32_t           HpdRead = 0u;
  uint32_t           PlanBeforeHpd = RKG_DISP_P0EDID_REFUSE;
  BOOLEAN            Peeked = FALSE;
  BOOLEAN            ResetsReleased;

  if (PlanOut != NULL) {
    *PlanOut = RKG_DISP_P0EDID_REFUSE;
  }
  if (Why == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  *Why = NULL;
  if (Disp == NULL) {
    *Why = "no display context";
    return STATUS_INVALID_PARAMETER;
  }
  if (!RkgDispEdidModeFromVic(16u, &Mode)) {
    *Why = "vic 16 mode is not in the table";
    return STATUS_NOT_FOUND;
  }
  Rate = RkgDispCalcWirePhyRateKhz((uint32_t)Mode.ClockKhz, 8u, RKG_DISP_WIRE_RGB);

  RkgLockAcquire(&Disp->Lock);
  VpLit = RkgDispVpLit(Disp, RKG_DISP_PORT0) ? 1u : 0u;
  ResetsReleased = RkgDispHdptxResetsReleased(Disp, RKG_DISP_PORT0);
  // 固件点亮着：先看本驱动的记录（快照有效、快照时钟非 0、PHY0 没写过、口没关停），记录成立才读一次 CMU_STATUS
  // （只读）看链路时钟。记录成立时 PHY0 不在复位中，控制器窗口可读。本层点亮着（VpLit 1）时判定在前，不读。
  if (VpLit == 0u) {
    FwRecord = RkgDispCalcPort0FwRecord(Disp->Post.Port0Snap.Valid, Disp->Port0.Port0SnapClockKhz, Disp->Port0.Port0PhyTouched,
                                        Disp->Mon.PortPowerOff[RKG_DISP_PORT0]);
    if (FwRecord != 0u) {
      FwCmuRead = RkgDispHdmiQpCmuPeek(RKG_DISP_PORT0, &FwCmu) ? 1u : 0u;
      FwLit = RkgDispCalcPort0FwLit(FwRecord, FwCmuRead, FwCmu);
    }
  }
  Plan = RkgDispCalcPort0EdidReadPlan(VpLit, Prepared, ResetsReleased ? 1u : 0u, Disp->Post.Port0Snap.Valid, FwLit, &Reason);
  if (PlanOut != NULL) {
    *PlanOut = Plan;
  }
  if (FwRecord != 0u && FwLit == 0u) {
    // 记录像固件点亮，寄存器却显示链路时钟没开（或读不到）：不按固件点亮直接读，降回原有判定，写一行取值。
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 edid read: records say lit by the firmware (snapshot clock %lu khz, phy0 "
           "touched 0, power off 0) but cmu_status 0x%08lx (read %lu) has the linkqp clock off; plan %s (%s)",
           (ULONG)Disp->Port0.Port0SnapClockKhz, FwCmu, (ULONG)FwCmuRead,
           RkgDispCalcPort0EdidPlanName(Plan), RkgDispCalcPort0EdidWhyName(Reason));
  }
  if (Plan == RKG_DISP_P0EDID_DIRECT || Plan == RKG_DISP_P0EDID_PHY_LOCK) {
    // 要读之前先看热插拔（SOC_STATUS1 bit16，只读映射一页、读一次，不经测试开关的掩码）：为低时没有接收端，DDC
    // 读必然失败，不读、PHY0 一笔不写。为高或读不到时计划不变，以下各步与不做这一判时逐条相同。
    PlanBeforeHpd = Plan;
    HpdRead = RkgDispModeReadPage(RKG_DISP_SYS_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, RKG_DISP_SYS_GRF_SOC_STATUS1_OFF,
                                  &SocStatus1) ? 1u : 0u;
    Plan = RkgDispCalcPort0EdidPlanHpd(Plan, HpdRead, RkgDispCalcHpdLevel(SocStatus1, RKG_DISP_PORT0), &Reason);
    if (PlanOut != NULL) {
      *PlanOut = Plan;
    }
  }
  if (Plan == RKG_DISP_P0EDID_NO_SINK) {
    // 与 DDC 入口查到热插拔为低时回同一个状态，调用方按读失败（没有 EDID）处置。属预期情况：每次启动只写第一次。
    St = STATUS_DEVICE_NOT_CONNECTED;
    *Why = "no sink on port 0 (hpd is low)";
    if (RkgDispCalcPort0NoSinkLog((uint32_t)InterlockedIncrement(&Disp->Hpd.Port0EdidNoSinkCount)) != 0u) {
      GpuLog('I', RKG_DISP_LOG_MODE " port 0 edid read: no sink on port 0 (soc_status1 0x%08lx, hpd bit16 0), the "
             "edid is not read; plan %s skipped, no register written, handled as no edid (first time; later ones are "
             "only counted)", SocStatus1, RkgDispCalcPort0EdidPlanName(PlanBeforeHpd));
    }
    goto Out;
  }
  if (Plan == RKG_DISP_P0EDID_REFUSE) {
    // 既不亮也不关（点亮序列做了一半，锁相会打断它）或快照无效（写回重走不了 PHY0）：一笔不写，写一行四个取值。
    *Why = "port 0 is neither lit nor off, or the snapshot is invalid";
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 edid read: refused, no plan fits (vp2 lit %lu, prepared %lu, phy0 resets "
           "released %lu, snapshot valid %lu); no register written", VpLit, Prepared,
           ResetsReleased ? 1ul : 0ul, (ULONG)Disp->Post.Port0Snap.Valid);
    goto Out;
  }
  if (Plan == RKG_DISP_P0EDID_DIRECT) {
    // 口在出图（本层点亮，或固件点亮着、链路时钟开着）：直接读（DDC 入口自己过时钟守卫），PHY0 一笔不写。
    St = RkgDispDdcReadEdid(Disp, RKG_DISP_PORT0);
    if (NT_SUCCESS(St)) {
      RkgDispModePort0EdidNote(Disp);
    } else {
      *Why = "edid read failed";
    }
    if (!NT_SUCCESS(St) && Reason == RKG_DISP_P0EDID_WHY_FW_LIT) {
      // 固件点亮而读失败：不退回锁相（锁相的收尾把 PHY0 复位置位，固件的输出会断开），缓存留空，目标 0 只报
      // 接管模式；下一次接上或上电之后的补读（RkgDispPortPowerOn）再读。写出口、起读偏移与读前读后两次 CMU_STATUS。
      FwCmuAfterRead = RkgDispHdmiQpCmuPeek(RKG_DISP_PORT0, &FwCmuAfter) ? 1u : 0u;
      GpuLog('W', RKG_DISP_LOG_MODE " port 0 edid read while lit by the firmware failed: port 0 edid offset 0x00 "
             "status 0x%08x, cmu_status 0x%08lx before the read, 0x%08lx after (read %lu); no phy lock fallback (its "
             "cleanup would put phy0 in reset and cut the firmware output), the edid cache stays empty until the next "
             "connect or the read after a power on", (ULONG)St, FwCmu, FwCmuAfter, (ULONG)FwCmuAfterRead);
    }
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 edid read while lit (%s, cmu_status 0x%08lx read %lu): %s (status 0x%08x, "
           "edid %lu byte(s), valid %lu)", RkgDispCalcPort0EdidWhyName(Reason), FwCmu, (ULONG)FwCmuRead,
           (*Why != NULL) ? *Why : "edid read ok", (ULONG)St, (ULONG)Disp->Tgt[RKG_DISP_PORT0].EdidLen,
           (ULONG)Disp->Tgt[RKG_DISP_PORT0].EdidValid);
    goto Out;
  }

  // PHY_LOCK：口关着。PHY0 不再是快照里的样子：之后的写回（唤醒失败、停止设备）先按快照时钟重走它。VP2、图层
  // 与控制器的配置寄存器一笔不写；第一个口的一次性准备固件已做好，这里只读核对。
  Disp->Port0.Port0PhyTouched = RkgDispCalcPort0PhyTouchedNext(Disp->Port0.Port0PhyTouched, 1u, 0u);
  if (!RkgDispHdmiQpGrfIomux(Disp, RKG_DISP_PORT0)) {     // PrepReadOnly：只读核对，一笔不写
    *Why = "one-time prep check failed";
    goto Out;
  }
  if (!RkgDispHdmiQpTxOnSet(Disp, RKG_DISP_PORT0)) {      // 同上：只读核对 TX_ON 引脚电平，一笔不写
    *Why = "one-time prep check failed (tx_on)";
    RkgDispHdmiQpTxOnRestore(Disp, RKG_DISP_PORT0);       // 端口 0 从不改 TX_ON：空操作，防御与第二个口同形
    goto Out;
  }
  if (!RkgDispHdptxPhyCmnInit(Disp, RKG_DISP_PORT0, Rate, 8u)) {
    *Why = "phy pll failed";
    goto Undo;
  }
  Interval.QuadPart = -(LONGLONG)(RKG_DISP_MODE_EDID_OFF_CLK_POLL_MS * 10000u);
  for (I = 0; I < RKG_DISP_MODE_EDID_OFF_CLK_POLLS; I++) {
    Peeked = RkgDispHdmiQpCmuPeek(RKG_DISP_PORT0, &Cmu);
    if (!Peeked || RkgDispCalcHdmiQpLinkClockOn(Cmu) != 0u) {
      break;
    }
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
  }
  if (!Peeked || RkgDispCalcHdmiQpLinkClockOn(Cmu) == 0u) {
    *Why = Peeked ? "link clock off" : "cmu_status not readable";
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 edid while off: phy0 pll locked at %u khz but cmu_status 0x%08lx (read %lu) "
           "has the linkqp clock off after %lu poll(s) of %u ms; no ddc access", Rate, Cmu, (ULONG)Peeked, I,
           RKG_DISP_MODE_EDID_OFF_CLK_POLL_MS);
    goto Undo;
  }
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 edid while off: prep verified, phy0 pll locked at %u khz, cmu_status 0x%08lx "
         "(linkqp clock on after %lu poll(s)); reading the edid with no vp2 timing and no controller config", Rate, Cmu,
         I);
  GpuLogPersistStep();                                 // 风险步骤前落盘：卡死时文件末行就是最后一步
  St = RkgDispDdcReadEdid(Disp, RKG_DISP_PORT0);
  if (NT_SUCCESS(St)) {
    RkgDispModePort0EdidNote(Disp);
  } else {
    *Why = "edid read failed";
  }

Undo:
  RkgDispHdptxPhyAbort(Disp, RKG_DISP_PORT0);      // PHY0 三个复位置位：回到与进入时相同的关着样子
  RkgDispHdmiQpTxOnRestore(Disp, RKG_DISP_PORT0);  // 端口 0 从不改 TX_ON：空操作（GPIO4 归 Windows 的 GPIO 驱动）
  GpuLog(NT_SUCCESS(St) ? 'I' : 'W', RKG_DISP_LOG_MODE " port 0 edid while off: %s (status 0x%08x, edid %lu byte(s), "
         "valid %lu); phy0 back in reset, tx_on untouched (the port 0 pin belongs to the gpio driver)",
         (*Why != NULL) ? *Why : "edid read ok", (ULONG)St, (ULONG)Disp->Tgt[RKG_DISP_PORT0].EdidLen,
         (ULONG)Disp->Tgt[RKG_DISP_PORT0].EdidValid);
Out:
  RkgLockRelease(&Disp->Lock);
  return St;
}

// 第二个口按 请求的模式 → 提交前的模式 Back → 1080p60 的先后依次试点亮（先后由纯函数 RkgDispCalcPort1NextTry 定），
// 换模式与显示器唤醒共用这一份：唤醒时请求 = 关停前的生效模式、Back 为空。调用前本口已撤回。点亮了任一次返回 TRUE，
// *Try 指向生效的那一条（可能是 *Fallback），*Kind 是它的类别（RKG_DISP_P1TRY_*）；都失败返回 FALSE，调用方按关输出收口。
// *FirstW 是请求的模式失败的那一步，*LastW 是最后一次失败的那一步（都可能为 NULL）。失败的那一步自己已写出寄存器取值
// （disp.phy / disp.vop2 / disp.hdmi 的上一行），这里补上是哪个模式失败、下一次试哪一条。TestFail 只作用于请求的模式。
// 一次性准备没做过时（例如接上入口没跑）点亮序列先补做。PASSIVE，调用方持 Disp->Lock。
static BOOLEAN
RkgDispPort1TryLocked (PRKG_DISP Disp, const RKG_DISP_EDID_MODE *Mode, const RKG_DISP_EDID_MODE *Back, uint32_t Stereo,
                       uint32_t BackStereo, uint32_t TestFail, RKG_DISP_EDID_MODE *Fallback,
                       const RKG_DISP_EDID_MODE **Try, uint32_t *Kind, PCSTR *FirstW, PCSTR *LastW)
{
  const RKG_DISP_EDID_MODE *FallbackPtr = NULL;
  const RKG_DISP_EDID_MODE *T = Mode;
  PCSTR                     W = NULL;
  uint32_t                  K;
  uint32_t                  Next;
  BOOLEAN                   Lit = FALSE;

  *FirstW = NULL;
  *LastW = NULL;
  RtlZeroMemory(Fallback, sizeof(*Fallback));
  if (RkgDispEdidModeFromVic(16u, Fallback)) {
    FallbackPtr = Fallback;
  }
  K = RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_NONE, Mode, Back, FallbackPtr);
  while (K != RKG_DISP_P1TRY_NONE) {
    T = (K == RKG_DISP_P1TRY_REQUEST) ? Mode : ((K == RKG_DISP_P1TRY_BACK) ? Back : FallbackPtr);
    W = NULL;
    {
      // 请求与 1080p60 的默认模式都属于"这一次要点亮的输出"，用调用方显式给的本次立体状态；换回提交前的模式时用
      // 上一次点亮真正写成的立体状态。提交记账已先改 Src[].Stereo，Back 不能实时读它。
      uint32_t TryStereo = (K == RKG_DISP_P1TRY_BACK) ? BackStereo : Stereo;

      Lit = RkgDispModeProgram(Disp, RKG_DISP_PORT1, T, TryStereo, (BOOLEAN)!Disp->LightUp.ModePrepared,
                               (K == RKG_DISP_P1TRY_REQUEST) ? TestFail : 0u, NULL, &W);
    }
    if (Lit) {
      break;
    }
    W = (W != NULL) ? W : "unknown step";
    *LastW = W;
    if (K == RKG_DISP_P1TRY_REQUEST) {
      *FirstW = W;
    }
    Next = RkgDispCalcPort1NextTry(K, Mode, Back, FallbackPtr);
    GpuLog('W', RKG_DISP_LOG_MODE " port 1 %s %ux%u clock %u khz (vic %u) failed at %s (register values in the disp.phy / "
           "disp.vop2 / disp.hdmi line above), %s", (K == RKG_DISP_P1TRY_REQUEST) ? "mode change to" :
           ((K == RKG_DISP_P1TRY_BACK) ? "change back to the pre-commit mode" : "1080p60 fallback"),
           (ULONG)T->HDisplay, (ULONG)T->VDisplay, (ULONG)T->ClockKhz, (ULONG)T->Vic, W,
           (Next == RKG_DISP_P1TRY_BACK) ? "changing back to the pre-commit mode" :
           ((Next == RKG_DISP_P1TRY_FALLBACK) ? "retrying at 1080p60 (vic 16)" : "no more tries"));
    K = Next;
  }
  *Try = T;
  *Kind = Lit ? K : RKG_DISP_P1TRY_NONE;
  return Lit;
}

// 换模式：关图层 → 撤回 VP1（等待机回执）→ 新模式的 PLL → VP 时序 →
// 控制器 → lane → 清 avmute。请求的模式失败时先换回 Back（提交前的模式），再失败按 1080p60 重做；都失败关输出、
// Tgt[1].Connected = 0，并登记待报断开（Port1DiscPending，由热插拔线程在 DDI 之外上报）。先后由纯函数 RkgDispCalcPort1NextTry 定，结果由 RkgDispCalcPort1TryResult 给。
// 点亮了任一次都在锁内把 Port1Applied 记成实际生效的模式：硬件与记录同一把锁里改，翻页线程的补绑不会看到半组状态。
// Applied 可为空，给实际生效的模式。返回 TRUE 只表示请求的模式生效；FALSE 时 *Why 是请求模式失败的原因，*Result 给硬件停在
// 哪个模式（RKG_DISP_MODESET_REFUSED / _BACK / _LOST）。TestFail 只作用于请求的模式那一次。
// PASSIVE，进入后持 Disp->Lock。
_Use_decl_annotations_
BOOLEAN
RkgDispPort1SetMode (PRKG_DISP Disp, const RKG_DISP_EDID_MODE *Mode, const RKG_DISP_EDID_MODE *Back, uint32_t Stereo,
                     uint32_t BackStereo, uint32_t TestFail, RKG_DISP_EDID_MODE *Applied, PCSTR *Why, uint32_t *Result)
{
  RKG_DISP_EDID_MODE        Fallback;
  const RKG_DISP_EDID_MODE *Try = Mode;
  PCSTR                     W = NULL;
  PCSTR                     FirstW = NULL;
  BOOLEAN                   Lit = FALSE;
  uint32_t                  Kind = RKG_DISP_P1TRY_NONE;

  if (Why != NULL) {
    *Why = NULL;
  }
  if (Applied != NULL) {
    RtlZeroMemory(Applied, sizeof(*Applied));
  }
  if (Result != NULL) {
    *Result = RKG_DISP_MODESET_REFUSED;          // 到第 4 步撤回 VP1 之前的每个出口都没写硬件
  }
  if (Disp == NULL || Mode == NULL) {
    if (Why != NULL) {
      *Why = "no display context or mode";
    }
    return FALSE;
  }
  // 校验失败时硬件不动、回错误码。拒绝行写端口、模式、取值与链路判定的拒因。
  {
    PCSTR Reason = NULL;
    if (!RkgDispModeUsable(Disp, RKG_DISP_PORT1, Mode, Stereo, &Reason)) {
      GpuLog('W', RKG_DISP_LOG_MODE " port 1 mode change rejected: %ux%u clock %u khz not usable (%s); no writes",
             (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, (ULONG)Mode->ClockKhz,
             (Reason != NULL) ? Reason : "no pll or no vp timing");
      if (Why != NULL) {
        *Why = (Reason != NULL) ? Reason : "mode has no pll parameters or no usable vp timing";
      }
      return FALSE;
    }
  }

  RkgLockAcquire(&Disp->Lock);
  // 换模式时端口已由本驱动点亮，DSP_IF_EN bit5 必然为 1：核对时忽略本口自己的使能位（hdmi1_free 只在
  // 未点亮的接上路径有意义），其它前提照旧。
  if (!RkgDispPort1PreflightEx(Disp, (BOOLEAN)RkgDispVpLit(Disp, RKG_DISP_PORT1), NULL, FALSE)) {
    GpuLog('W', RKG_DISP_LOG_MODE " port 1 mode change skipped: preflight did not report ready; hardware stays on "
           "the current mode");
    if (Why != NULL) {
      *Why = "port 1 preflight missing";
    }
    RkgLockRelease(&Disp->Lock);
    return FALSE;
  }
  GpuLog('I', RKG_DISP_LOG_MODE " port 1 mode change to %ux%u clock %u khz (vic %u): layer off, vp restore, then "
         "pll -> vp -> controller -> lane -> avmute", (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay,
         (ULONG)Mode->ClockKhz, (ULONG)Mode->Vic);
  // 第 4 步：置 avmute 并等 50 ms，关 ESMART0、撤回 VP1 并等 standby 生效；PHY 的复位由 CmnInit 重新置位。
  (VOID)RkgDispModeAvmuteOn(Disp, RKG_DISP_PORT1);
  RkgDispLayerUnbind(Disp, RKG_DISP_WIN_ESMART0, RKG_DISP_PORT1);
  RkgDispVpRestore(Disp, RKG_DISP_PORT1, TRUE);
  // 第 5～8 步：请求的模式 → 提交前的模式 → 1080p60 依次试点亮（RkgDispPort1TryLocked，显示器唤醒用同一份）。
  Lit = RkgDispPort1TryLocked(Disp, Mode, Back, Stereo, BackStereo, TestFail, &Fallback, &Try, &Kind, &FirstW, &W);
  if (Result != NULL) {
    *Result = RkgDispCalcPort1TryResult(Lit ? Kind : RKG_DISP_P1TRY_NONE);
  }
  if (Why != NULL) {
    *Why = FirstW;
  }
  if (!Lit) {
    GpuLog('E', RKG_DISP_LOG_MODE " port 1 mode change to %ux%u failed at %s and every retry failed (the last at %s); port 1 "
           "off, Tgt[1].Connected 0; the disconnect of child 1 is queued: the hotplug thread reports it after the call "
           "returns, unless the commit-fail recovery or an hpd change reports it first", (ULONG)Mode->HDisplay,
           (ULONG)Mode->VDisplay, (FirstW != NULL) ? FirstW : "unknown step", (W != NULL) ? W : "unknown step");
    RkgDispModeOffLocked(Disp, RKG_DISP_PORT1, TRUE, RKG_DISP_OFF_PART_FULL);
    // 这里在提交的调用栈里，不同步上报：只登记，由热插拔线程在 DDI 之外上报（dispout_hpd.h 的待报断开一节）。
    // 先写时刻再加计数：线程见到新的计数时读到的是这一次的时刻。
    (VOID)InterlockedExchange64(&Disp->Port1.Port1DiscTime, (LONG64)GpuNow100ns());
    (VOID)InterlockedIncrement(&Disp->Port1.Port1DiscPending);
    RkgLockRelease(&Disp->Lock);
    return FALSE;
  }
  if (Kind == RKG_DISP_P1TRY_BACK) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 back to the pre-commit mode %ux%u clock %u khz (vic %u) after the %ux%u mode "
           "change failed at %s", (ULONG)Try->HDisplay, (ULONG)Try->VDisplay, (ULONG)Try->ClockKhz, (ULONG)Try->Vic,
           (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, FirstW);
  } else if (Kind == RKG_DISP_P1TRY_FALLBACK) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 fallback 1080p60 ok after the %ux%u mode change failed at %s",
           (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, FirstW);
  }
  Disp->Tgt[RKG_DISP_PORT1].Connected = 1;
  Disp->Port1.Port1Applied = *Try;
  Disp->Port1.Port1AppliedValid = 1;
  // 换模式重写了 VP1 的 DSP_CTRL，在用的表按新状态装回去（换回或回落到 1080p60 时也一样）。
  (VOID)RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_MODESET_OK, RKG_DISP_PORT1);
  if (Applied != NULL) {
    *Applied = *Try;
  }
  RkgLockRelease(&Disp->Lock);
  return (Kind == RKG_DISP_P1TRY_REQUEST) ? TRUE : FALSE;
}

// 关第二个口的输出。PASSIVE，进入后持 Disp->Lock。可重复调；停止设备与拔线都用它。
_Use_decl_annotations_
VOID
RkgDispPort1Off (PRKG_DISP Disp, BOOLEAN WaitHold)
{
  if (Disp == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  // VP1 马上进待机（待机的口不取影子寄存器，写进去读不回）。趁它还在跑把第二个口的表关掉；
  // 口还会再点亮，所以记着重装请求。
  (VOID)RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_PORT1_OFF, RKG_DISP_PORT1);
  RkgDispModeOffLocked(Disp, RKG_DISP_PORT1, WaitHold, RKG_DISP_OFF_PART_FULL);
  RkgLockRelease(&Disp->Lock);
}

// 停止设备的第一阶段：第二个口还要关输出时，先按旧路径的次序做 avmute 写入之前的步骤（关表事件、VSI 收尾），再写
// avmute（不等待，见 RkgDispPort1OffFinish）。停止路径在第一个口写回之前调它：写回里有 100 ms 的扰码稳定等待，这段
// 时间正好盖过这里要等的 50 ms。第一段不写 avmute 之后的任何步骤，终态也不动。
// PASSIVE，进入后持 Disp->Lock。返回 TRUE = 写入了 avmute，第二阶段有等待要结算。
_Use_decl_annotations_
BOOLEAN
RkgDispPort1Mute (PRKG_DISP Disp)
{
  BOOLEAN Was;

  if (Disp == NULL) {
    return FALSE;
  }
  RkgLockAcquire(&Disp->Lock);
  // 与 RkgDispPort1Off 的开头同一次序：关表事件先做，随后 VSI 收尾与 avmute 写入（都在 RkgDispModeOffLocked 里）。
  (VOID)RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_PORT1_OFF, RKG_DISP_PORT1);
  RkgDispModeOffLocked(Disp, RKG_DISP_PORT1, TRUE, RKG_DISP_OFF_PART_AVMUTE_WRITE);
  Was = Disp->InfoFrame.HdmiAvmutePending[RKG_DISP_PORT1];
  // 第二段还没跑：RkgDispStop 的关表那一步据此只碰第一个口（见 RkgDispPort1OffFinish）。
  Disp->Port1.Port1OffTwoPhase = TRUE;
  RkgLockRelease(&Disp->Lock);
  return Was;
}

// 停止设备的第二阶段：在 avmute 那一步结算余下的等待（第一阶段之后已经过去 50 ms 以上时不等），再走 avmute 之后的
// 全部步骤与终态（关链路 → 光标图层与桌面窗口解绑 → VP1 待机 → PHY1 复位 → TX_ON 恢复）。与 RkgDispPort1Off 的写入
// 次序逐笔相同，只是 avmute 的写入与等待分在两处。关表事件与 VSI 收尾已在第一阶段做过，这里不重复。
// 停止路径的两段（Disp->Port1.Port1OffTwoPhase）还要把旧路径里排在 RkgDispPort1Off 之后的第二步补在这里：关第二个口的
// 全部叠加窗口（活动 stereo 右窗也关）与两个口的 Gamma 表。旧路径的这些写入在 link off、光标/桌面解绑、VP1 与 PHY1
// 之后，次序与此相同；RkgDispStop 的关表那一步因此只碰第一个口。PASSIVE，进入后持 Disp->Lock。
_Use_decl_annotations_
VOID
RkgDispPort1OffFinish (PRKG_DISP Disp, BOOLEAN WaitHold)
{
  BOOLEAN TwoPhase;

  if (Disp == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  TwoPhase = Disp->Port1.Port1OffTwoPhase;
  RkgDispModeOffLocked(Disp, RKG_DISP_PORT1, WaitHold, RKG_DISP_OFF_PART_AVMUTE_REST);
  if (TwoPhase) {
    // 旧路径的第二步（RkgDispStop 的关表那一步）排在 RkgDispPort1Off 之后：关第二个口剩余的叠加窗口，再关两个口的
    // Gamma 表（汇总行与旧路径相同）。第一个口的对应写入已在 RkgDispStop 里按同一相对时刻做过。
    // PD_ESMART 关着时叠加窗口的块不能读也不能写（RkgDispStop 的同一步也跳过它），Gamma 表照关：它写 VP 的 DSP_CTRL。
    Disp->Port1.Port1OffTwoPhase = FALSE;
    if (!RkgDispPwrEsmartDown(Disp, RKG_DISP_WIN_ESMART2, "stop")) {
      RkgDispMpoPlanesResetPort(Disp, RKG_DISP_PORT1, "stop");
    }
    (VOID)RkgDispColorStop(Disp);
  }
  RkgLockRelease(&Disp->Lock);
}

// 关第二个口的输出而保留连接态：提交把目标 1 摘出拓扑、或提交失败把它换回提交前的状态时用。摘拓扑不是拔线，
// Tgt[1].Connected 在同一把锁里先读后写回，热插拔线程（也在这把锁里写连接态）的结果不会被锁外的旧值盖掉。
// PASSIVE，进入后持 Disp->Lock。
_Use_decl_annotations_
VOID
RkgDispPort1OffKeepConnected (PRKG_DISP Disp, BOOLEAN WaitHold)
{
  ULONG Connected;

  if (Disp == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  Connected = Disp->Tgt[RKG_DISP_PORT1].Connected;
  (VOID)RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_PORT1_OFF, RKG_DISP_PORT1);
  RkgDispModeOffLocked(Disp, RKG_DISP_PORT1, WaitHold, RKG_DISP_OFF_PART_FULL);
  Disp->Tgt[RKG_DISP_PORT1].Connected = Connected;
  RkgLockRelease(&Disp->Lock);
}

// ---- 第一个口的只读快照与按快照写回 ---------------------------------------------------------------
// 分工：项表（哪些寄存器、什么顺序、读改写掩码）在 dispout_calc.c 的纯函数里；本文件只做四件事——映射窗口、
// 按项读、按项读改写、发一笔 CFG_DONE 提交。读到的值存在 Disp->Post.Port0Snap，项表不存值。
//
// 三个窗口：
//   * VOP2 主窗用 Start 已经整窗映射的 Disp->Vop2；偏移越出 Vop2Len 时该项跳过。
//   * PHY0 与 HDMI0 在本文件临时映射，用完立刻解。快照只读映射，写回映射成可写。
//   * HDMI0 的两个前提与 dispout_hdmiqp.c 同一口径：先读 CMU_STATUS（0xB0 本身可以读），三路时钟有 off 位时
//     一个高于 0xB0 的偏移都不访问（读到只写或写入触发的寄存器会挂住总线，读改写 0x8E0 / 0x968 会蓝屏 0x124，见
//     docs/display/hdmi/port0-mode-switch/design.md 的 DSP-HDMI-P0SW-ACC 一节）。
//
// 注：写回只把扫描地址改为 FwScanPa，且要与窗口同一笔提交，因此 MST 与项表的 VOP2 各项排进同一个写组，
// 连同 CFG_DONE 经中断同步一笔写完（RkgDispModeCommitPort0），整次写回只发一笔 CFG_DONE。
// 端口 0 的 CFG_DONE 值是 RkgDispPortHw[0].CfgDone（0x00048004），端口位 bit2 由硬件取走影子寄存器后自清。
//
// 保存的数组容量（dispout.h 的 RKG_DISP_SNAP_*_MAX）必须装得下项表每块的项数（dispout_regs.h）。
C_ASSERT(RKG_DISP_SNAP_PHY_COUNT <= RKG_DISP_SNAP_PHY_MAX);
C_ASSERT(RKG_DISP_SNAP_IF_COUNT == 2u);          // DSP_IF_EN 与 DSP_IF_CTRL 各一项，各占结构体的一个字段
C_ASSERT(RKG_DISP_SNAP_VP2_COUNT <= RKG_DISP_SNAP_VP2_MAX);
C_ASSERT(RKG_DISP_SNAP_HDMI_COUNT <= RKG_DISP_SNAP_HDMI_MAX);
C_ASSERT(RKG_DISP_SNAP_WIN_COUNT <= RKG_DISP_SNAP_WIN_MAX);

// VOP2 主窗内的一笔读/写，经 VOP2 访问层（dispout_vop2.c）。读是硬件值（快照与读回核对比的是生效值），写同时
// 记进软件缓存。偏移越出映射的长度时返回 FALSE、不读不写。
static BOOLEAN
RkgDispModeVop2OffOk (PRKG_DISP Disp, ULONG Off)
{
  return (Disp != NULL && Disp->Vop2 != NULL && (Off & 3u) == 0u && Off + sizeof(ULONG) <= Disp->Vop2Len) ? TRUE
                                                                                                         : FALSE;
}

static BOOLEAN
RkgDispModeVop2Read (PRKG_DISP Disp, ULONG Off, PULONG Val)
{
  if (!RkgDispModeVop2OffOk(Disp, Off)) {
    return FALSE;
  }
  *Val = (ULONG)RkgDispVop2ReadReg(Disp, Off);
  return TRUE;
}

static BOOLEAN
RkgDispModeVop2Write (PRKG_DISP Disp, ULONG Off, ULONG Val)
{
  if (!RkgDispModeVop2OffOk(Disp, Off)) {
    return FALSE;
  }
  RkgDispVop2WriteReg(Disp, Off, Val);
  return TRUE;
}

// 第一个口整组写回的 VOP2 写组（Disp->Vop2Io.Port0WbW）。写回期间（Port0WbOn = 1）项表里 VOP2 主窗的各项、OVL_CTRL 与扫描地址
// 不直接写，按算好的整字排进写组；提交点由 RkgDispModeCommitPort0 把写组连同本口 CFG_DONE 经中断同步一笔写完
// （RkgDispVop2CommitSync），与 DIRQL 的翻页串行：翻页的 CFG_DONE 不会把写到一半的写回提交出去，写回的 CFG_DONE 也不会
// 提交翻页写到一半的整张表。写组满了（容量按项表长度留，正常走不到）或不在写回期间时直接写。偏移越界返回 FALSE。
static BOOLEAN
RkgDispModeWbWrite (PRKG_DISP Disp, ULONG Off, ULONG Val)
{
  if (!RkgDispModeVop2OffOk(Disp, Off)) {
    return FALSE;
  }
  if (Disp->Vop2Io.Port0WbOn != 0u && Disp->Vop2Io.Port0WbN < RTL_NUMBER_OF(Disp->Vop2Io.Port0WbW)) {
    Disp->Vop2Io.Port0WbW[Disp->Vop2Io.Port0WbN].Off = Off;
    Disp->Vop2Io.Port0WbW[Disp->Vop2Io.Port0WbN].Mask = RKG_DISP_LAYER_ANY;
    Disp->Vop2Io.Port0WbW[Disp->Vop2Io.Port0WbN].Val = Val;
    Disp->Vop2Io.Port0WbN++;
    return TRUE;
  }
  RkgDispVop2WriteReg(Disp, Off, Val);
  return TRUE;
}

// 写回开始排写组 / 收尾：没走到提交点（项表在提交点之前就停了）时把排下的整字按原样写、不另发提交（与逐项直接写时相同）。
static VOID
RkgDispModeWbBegin (PRKG_DISP Disp)
{
  Disp->Vop2Io.Port0WbN = 0u;
  Disp->Vop2Io.Port0WbOn = 1u;
}

static VOID
RkgDispModeWbEnd (PRKG_DISP Disp)
{
  if (Disp->Vop2Io.Port0WbOn != 0u && Disp->Vop2Io.Port0WbN != 0u) {
    RkgDispVop2WriteTable(Disp, Disp->Vop2Io.Port0WbW, Disp->Vop2Io.Port0WbN);
  }
  Disp->Vop2Io.Port0WbN = 0u;
  Disp->Vop2Io.Port0WbOn = 0u;
}

// 一项在快照结构体里的存储：*Slot 给数组项（PHY / VP2 / HDMI / WIN 四块，含偏移与值），IF 块没有数组，*Slot 返回 NULL、
// *Val 指向结构体里那一项专用的字段。块号或槽号越界返回 FALSE（调用者计一次跳过）。
static BOOLEAN
RkgDispModeSnapSlot (PRKG_DISP_PORT0_SNAP Snap, const RKG_DISP_SNAP_ITEM *Item, PRKG_DISP_REG_SNAP *Slot, PULONG *Val)
{
  *Slot = NULL;
  *Val = NULL;
  switch (Item->Block) {
  case RKG_DISP_SNAP_BLK_PHY:
    if (Item->Slot >= RKG_DISP_SNAP_PHY_MAX) {
      return FALSE;
    }
    *Slot = &Snap->Phy[Item->Slot];
    break;
  case RKG_DISP_SNAP_BLK_VP2:
    if (Item->Slot >= RKG_DISP_SNAP_VP2_MAX) {
      return FALSE;
    }
    *Slot = &Snap->Vp2[Item->Slot];
    break;
  case RKG_DISP_SNAP_BLK_HDMI:
    if (Item->Slot >= RKG_DISP_SNAP_HDMI_MAX) {
      return FALSE;
    }
    *Slot = &Snap->Hdmi[Item->Slot];
    break;
  case RKG_DISP_SNAP_BLK_WIN:
    if (Item->Slot >= RKG_DISP_SNAP_WIN_MAX) {
      return FALSE;
    }
    *Slot = &Snap->Win[Item->Slot];
    break;
  case RKG_DISP_SNAP_BLK_IF:
    if (Item->Off == RKG_DISP_VOP2_DSP_IF_EN) {
      *Val = &Snap->DspIfEn;
    } else if (Item->Off == RKG_DISP_VOP2_DSP_IF_CTRL) {
      *Val = &Snap->DspIfCtrl;
    } else {
      return FALSE;
    }
    return TRUE;
  case RKG_DISP_SNAP_BLK_GRF:
    if (Item->Off == RKG_DISP_VO_GRF_CON0_OFF) {
      *Val = &Snap->Vo1Con0;
    } else if (Item->Off == RKG_DISP_VO_GRF_CON3_OFF) {
      *Val = &Snap->Vo1Con3;
    } else {
      return FALSE;
    }
    return TRUE;
  default:
    return FALSE;
  }
  *Val = &(*Slot)->Val;
  return TRUE;
}

// VO1_GRF 一项（第一个口的极性或颜色字段）：按项现映射一页、读或写一次、解映射。写是 hiword 写，只动项的掩码位。
static BOOLEAN
RkgDispModeSnapGrf (const RKG_DISP_SNAP_ITEM *Item, BOOLEAN Write, PULONG Val)
{
  PHYSICAL_ADDRESS Pa;
  PUCHAR           Page;

  Pa.QuadPart = (LONGLONG)RkgDispPortHw[RKG_DISP_PORT0].GrfPa;
  if (Pa.QuadPart == 0 || Item->Off + sizeof(ULONG) > RKG_DISP_GRF_WIN_LEN) {
    return FALSE;
  }
  Page = (PUCHAR)MmMapIoSpaceEx(Pa, RKG_DISP_GRF_WIN_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  if (Page == NULL) {
    return FALSE;
  }
  if (Write) {
    WRITE_REGISTER_ULONG((PULONG)(Page + Item->Off), (Item->Mask << 16) | (*Val & Item->Mask));
  } else {
    *Val = READ_REGISTER_ULONG((PULONG)(Page + Item->Off));
  }
  MmUnmapIoSpace((PVOID)Page, RKG_DISP_GRF_WIN_LEN);
  return TRUE;
}

// 按项读一次寄存器。Phy / Hdmi 是本文件映射的 PHY0 与 HDMI0 页（NULL = 没映射或守卫跳过），IF、VP2 与 ESMART2 走 VOP2 主窗，
// GRF 块现映射 VO1_GRF 一页。
static BOOLEAN
RkgDispModeSnapRead (PRKG_DISP Disp, const RKG_DISP_SNAP_ITEM *Item, volatile ULONG *Phy, volatile ULONG *Hdmi,
                     PULONG Val)
{
  volatile ULONG *Page;
  ULONG           Len;

  switch (Item->Block) {
  case RKG_DISP_SNAP_BLK_PHY:
    Page = Phy;
    Len = RKG_DISP_PHY_WIN_LEN;
    break;
  case RKG_DISP_SNAP_BLK_HDMI:
    Page = Hdmi;
    Len = RKG_DISP_HDMIQP_HDMI_LEN;
    break;
  case RKG_DISP_SNAP_BLK_IF:
  case RKG_DISP_SNAP_BLK_VP2:
  case RKG_DISP_SNAP_BLK_WIN:
    return RkgDispModeVop2Read(Disp, Item->Off, Val);
  case RKG_DISP_SNAP_BLK_GRF:
    return RkgDispModeSnapGrf(Item, FALSE, Val);
  default:
    return FALSE;
  }
  if (Page == NULL || Item->Off + sizeof(ULONG) > Len) {
    return FALSE;
  }
  *Val = RkgDispModeRead32(Page, Item->Off);
  return TRUE;
}

// 按项写一次寄存器。块的取舍与读一样；写之前已按 RkgDispCalcSnapMerge 算好整字。
static BOOLEAN
RkgDispModeSnapWrite (PRKG_DISP Disp, const RKG_DISP_SNAP_ITEM *Item, volatile ULONG *Phy, volatile ULONG *Hdmi,
                      ULONG Val)
{
  volatile ULONG *Page;
  ULONG           Len;

  switch (Item->Block) {
  case RKG_DISP_SNAP_BLK_PHY:
    Page = Phy;
    Len = RKG_DISP_PHY_WIN_LEN;
    break;
  case RKG_DISP_SNAP_BLK_HDMI:
    Page = Hdmi;
    Len = RKG_DISP_HDMIQP_HDMI_LEN;
    break;
  case RKG_DISP_SNAP_BLK_IF:
  case RKG_DISP_SNAP_BLK_VP2:
  case RKG_DISP_SNAP_BLK_WIN:
    return RkgDispModeWbWrite(Disp, Item->Off, Val);   // 写回期间排进写组
  case RKG_DISP_SNAP_BLK_GRF:
    return RkgDispModeSnapGrf(Item, TRUE, &Val);
  default:
    return FALSE;
  }
  if (Page == NULL || Item->Off + sizeof(ULONG) > Len) {
    return FALSE;
  }
  WRITE_REGISTER_ULONG((PULONG)((PUCHAR)Page + Item->Off), Val);
  return TRUE;
}

// 快照里 ESMART2 的窗口（ACT_INFO 与 VIR）按 Port0Win 的口径打包，两项有一项没取到返回 0（不知道）。按偏移找、
// 不按槽号：项表的顺序改了也不会拿错项。
static uint64_t
RkgDispModeSnapGeom (PRKG_DISP_PORT0_SNAP Snap)
{
  ULONG Base = RKG_DISP_MST_OFF_PORT0 - RKG_DISP_WIN_YRGB_MST_OFF;
  ULONG Act = 0;
  ULONG Vir = 0;
  ULONG Got = 0;
  ULONG I;

  for (I = 0; I < RKG_DISP_SNAP_WIN_MAX; I++) {
    if (Snap->Win[I].Off == Base + RKG_DISP_WIN_ACT_INFO_OFF) {
      Act = Snap->Win[I].Val;
      Got |= 1u;
    } else if (Snap->Win[I].Off == Base + RKG_DISP_WIN_VIR_OFF) {
      Vir = Snap->Win[I].Val;
      Got |= 2u;
    }
  }
  return (Got == 3u) ? RkgDispCalcPort0WinFromRegs(Act, Vir) : 0u;
}

// 快照时这一项取到了没有。数组项看"记下的偏移 = 0 表示没取到"（项表里没有偏移 0 的项）；接口位两项没有数组
// 项，看 Snap->IfValid 的两个位。写回不能写没取到的项：按项表里的偏移读改写，会把 hdmi0 的字段或本块基址的
// 第一个寄存器写成 0。
static BOOLEAN
RkgDispModeSnapCaptured (PRKG_DISP_PORT0_SNAP Snap, const RKG_DISP_SNAP_ITEM *Item, PRKG_DISP_REG_SNAP Slot)
{
  if (Slot != NULL) {
    return (BOOLEAN)(Slot->Off != 0);
  }
  if (Item->Block == RKG_DISP_SNAP_BLK_IF && Item->Off == RKG_DISP_VOP2_DSP_IF_CTRL) {
    return (BOOLEAN)((Snap->IfValid & RKG_DISP_SNAP_IF_CTRL_BIT) != 0);
  }
  if (Item->Block == RKG_DISP_SNAP_BLK_GRF) {
    return (BOOLEAN)((Snap->IfValid & ((Item->Off == RKG_DISP_VO_GRF_CON3_OFF) ? RKG_DISP_SNAP_GRF_COLOR_BIT
                                                                             : RKG_DISP_SNAP_GRF_POL_BIT)) != 0);
  }
  if (Item->Off == RKG_DISP_VOP2_DSP_IF_EN) {
    return (BOOLEAN)((Snap->IfValid & RKG_DISP_SNAP_IF_EN_BIT) != 0);
  }
  return FALSE;
}

// 一项读或写失败时窗口这一侧的原因：本块窗口已映射，那只能是偏移越出窗口，返回 TRUE 并给出窗口长度；
// 窗口没映射（整块在入口已经写过一行日志，逐项不再打）或块号不认识时返回 FALSE。
static BOOLEAN
RkgDispModeSnapWin (PRKG_DISP Disp, const RKG_DISP_SNAP_ITEM *Item, volatile ULONG *Phy, volatile ULONG *Hdmi,
                    PULONG Len)
{
  switch (Item->Block) {
  case RKG_DISP_SNAP_BLK_PHY:
    *Len = RKG_DISP_PHY_WIN_LEN;
    return (BOOLEAN)(Phy != NULL);
  case RKG_DISP_SNAP_BLK_HDMI:
    *Len = RKG_DISP_HDMIQP_HDMI_LEN;
    return (BOOLEAN)(Hdmi != NULL);
  case RKG_DISP_SNAP_BLK_IF:
  case RKG_DISP_SNAP_BLK_VP2:
  case RKG_DISP_SNAP_BLK_WIN:
    *Len = (Disp != NULL) ? Disp->Vop2Len : 0;
    return (BOOLEAN)(Disp != NULL && Disp->Vop2 != NULL);
  case RKG_DISP_SNAP_BLK_GRF:
    *Len = RKG_DISP_GRF_WIN_LEN;
    return TRUE;
  default:
    *Len = 0;
    return FALSE;
  }
}

// 跳过一项的原因。上板看到"N skipped"要能查出是哪一项，所以每个不同原因写一行，带块号、槽号、偏移、掩码、
// 取值与窗口长度。同一原因只写第一次（*Seen 是本次调用的原因位图），之后只累加计数，免得几十项刷屏。
// 整块跳过（PHY0、HDMI0 窗口没映射或 hdmi0 时钟关着）在入口已有整块日志，调用者按 RkgDispModeSnapWin 回
// FALSE 时不调这里。
#define RKG_DISP_SNAP_WHY_BADSLOT   0u   // 项表的块号或槽号超出存值的数组
#define RKG_DISP_SNAP_WHY_NOITEM    1u   // 快照时没取到这一项，写回不能用项表里的偏移
#define RKG_DISP_SNAP_WHY_READWIN   2u   // 读现值失败：偏移超出本块窗口
#define RKG_DISP_SNAP_WHY_WRITEWIN  3u   // 写寄存器失败：偏移超出本块窗口
#define RKG_DISP_SNAP_WHY_PWROFF    4u   // Cluster 窗口块的项，这个窗口的电源域关着（RkgDispPwrClusterDown）
#define RKG_DISP_SNAP_WHY_COUNT     5u

static VOID
RkgDispModeSnapWhyLog (PULONG Seen, ULONG Why, PCSTR Tag, const RKG_DISP_SNAP_ITEM *Item, ULONG Mask, ULONG Val,
                       ULONG Len)
{
  PCSTR Text;
  ULONG Bit;

  if (Seen == NULL || Item == NULL || Why >= RKG_DISP_SNAP_WHY_COUNT) {
    return;                                  // 防御：原因码越界就不写，计数照旧
  }
  Bit = 1u << Why;
  if ((*Seen & Bit) != 0) {
    return;                                  // 同一原因只写第一次
  }
  *Seen |= Bit;
  switch (Why) {
  case RKG_DISP_SNAP_WHY_BADSLOT:
    Text = "block or slot is out of the value arrays";
    break;
  case RKG_DISP_SNAP_WHY_NOITEM:
    Text = "the snapshot has no value for it";
    break;
  case RKG_DISP_SNAP_WHY_READWIN:
    Text = "read failed: offset is beyond the block window";
    break;
  case RKG_DISP_SNAP_WHY_PWROFF:
    Text = "the cluster power domain of this window is off: the window does not scan, the item is neither read nor "
           "written";
    break;
  default:
    Text = "write failed: offset is beyond the block window";
    break;
  }
  GpuLog('W', RKG_DISP_LOG_MODE " port 0 item skipped (%s): block %lu slot %lu off 0x%03lx mask 0x%08lx val 0x%08lx, "
         "%s (block window 0x%lx); further items with this reason are counted only",
         (Tag != NULL) ? Tag : "unknown", (ULONG)Item->Block, (ULONG)Item->Slot, (ULONG)Item->Off, (ULONG)Mask,
         (ULONG)Val, Text, (ULONG)Len);
}

// 把写回的写组（Disp->Vop2Io.Port0WbW，没有排写组时为空）连同端口 0 的 CFG_DONE 经中断同步一笔写完，再按 RkgDispVpPollCfgDone
// 等提交位自清（端口在跑时才会自清）。*Polls / *ElapsedMs 给日志用。TRUE = 已自清；FALSE = 没写进去，或超时（待机时这一位
// 保持置位，超时不算失败）。
static BOOLEAN
RkgDispModeCommitPort0 (PRKG_DISP Disp, PULONG Polls, PULONG ElapsedMs)
{
  BOOLEAN Sent;

  *Polls = 0;
  *ElapsedMs = 0;
  Sent = RkgDispVop2CommitSync(Disp, RKG_DISP_PORT0, (Disp->Vop2Io.Port0WbOn != 0u) ? Disp->Vop2Io.Port0WbW : NULL,
                               (Disp->Vop2Io.Port0WbOn != 0u) ? Disp->Vop2Io.Port0WbN : 0u);
  Disp->Vop2Io.Port0WbN = 0u;                         // 写组已写出：提交点之后的项（若有）另起一组
  if (!Sent) {
    return FALSE;
  }
  return RkgDispVpPollCfgDone(Disp, RKG_DISP_PORT0, Polls, ElapsedMs);
}

// 读一次第一个口的换模式开关（Parameters\FirstPortModeset），缓存进 Disp->FirstPortModeset。
// 读一次就够：开关只在 StartDevice 之后生效，改它要重启 GPU 设备。没读过时读，读过就返回字段值，
// 所以 RkgDispStart 里唯一那次快照调用同时也是唯一的读点；没有这个值时按缺省 1，读失败（类型不对、服务键打不开）
// 同样按缺省并由 RkgDispReadSwitchKind 写一行原因；两种都置 Read 位——不置的话每次快照都会再读一遍注册表，日志也会
// 重复。PASSIVE。
// 日志写开关值与来源（registry / default），与 Hdmi1Port 那一行同一口径。
static ULONG
RkgDispModeReadFirstPortModeset (PRKG_DISP Disp)
{
  ULONG FromRegistry = 0;

  if (Disp == NULL) {
    return RKG_DISP_DEF_FIRST_PORT_MODESET;
  }
  if (Disp->Port0.FirstPortModesetRead != 0) {
    return Disp->FirstPortModeset;
  }
  // GpuDisplay = 0 时不读注册表，直接按缺省记。
  Disp->FirstPortModeset = RkgDispReadSwitchKind(Disp->GpuDisplay, RKG_DISP_REG_FIRST_PORT_MODESET,
                                                 RKG_DISP_SW_KIND_ONOFF, RKG_DISP_DEF_FIRST_PORT_MODESET, &FromRegistry);
  Disp->Port0.FirstPortModesetRead = 1;
  GpuLog('I', RKG_DISP_LOG_MODE " FirstPortModeset %lu (%s): port 0 %s", Disp->FirstPortModeset,
         (FromRegistry != 0) ? "registry" : "default",
         (Disp->FirstPortModeset != 0) ? "mode switches are allowed (snapshot restore on stop)"
                                       : "registers stay with the firmware");
  return Disp->FirstPortModeset;
}

// PHY 的 CMN_REG(0008)（寄存器号 × 4 = 0x020）：bit4 = LCPLL_LCVCO_MODE_EN，置位时 PHY 在 LCPLL（FRL）模式
// [参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:55、:2761-2765]。这一位不在快照项表里。
#define RKG_DISP_PHY_CMN_MODE_OFF   0x020u

// 快照时 EXACT 候选的英文名（RKG_DISP_P0SC_*，日志用）。
static const PCSTR RkgDispModeSnapCandName[RKG_DISP_P0SC_READBACK + 1u] = {
  "none", "vp2 timing", "1000/1001", "phy0 readback",
};

// 一个候选时钟是否与快照的 PHY0 12 项逐项相同：按它查锁相环参数，由纯函数 RkgDispCalcPort0SnapClockConfirm 照重走
// 初始化的计划算出 12 项的期望值，与快照逐项比。Plan 是调用方的计划缓冲（RKG_DISP_PHY_PLAN_MAX 项）。返回 TRUE =
// 12 项都取到且都相同；*Rate 回这个时钟的锁相环码率（查不到参数时为 0），Want / Bad 按槽号回期望值与对不上的槽位图。
// 只读快照里的值，不碰寄存器。PASSIVE（调用方在取快照）。
static BOOLEAN
RkgDispModeSnapClockMatches (PRKG_DISP Disp, ULONG Khz, PRKG_DISP_PHY_WRITE Plan, uint32_t *Rate, uint32_t *Want,
                             uint32_t *Bad)
{
  RKG_DISP_PHY_ROPLL Cfg;
  uint32_t           Got[RKG_DISP_SNAP_PHY_COUNT];
  uint32_t           GotMask = 0;
  uint32_t           I;

  if ((Disp == NULL) || (Plan == NULL)) {
    return FALSE;
  }
  if (Rate != NULL) {
    *Rate = 0;
  }
  if (Bad != NULL) {
    *Bad = 0;
  }
  RtlZeroMemory(&Cfg, sizeof(Cfg));
  for (I = 0; I < RKG_DISP_SNAP_PHY_COUNT; I++) {
    Got[I] = (uint32_t)Disp->Post.Port0Snap.Phy[I].Val;
    if (Disp->Post.Port0Snap.Phy[I].Off != 0) {
      GotMask |= 1u << I;                     // 偏移 0 = 快照时没取到（项表里没有偏移 0 的项）
    }
  }
  if (RkgDispHdptxRopllFromPixelClock((uint32_t)Khz, &Cfg) == 0) {
    if (Bad != NULL) {
      *Bad = (1u << RKG_DISP_SNAP_PHY_COUNT) - 1u;
    }
    return FALSE;
  }
  if (Rate != NULL) {
    *Rate = (uint32_t)Cfg.BitRateKhz;
  }
  return (RkgDispCalcPort0SnapClockConfirm((uint32_t)Khz, &Cfg, Plan, RKG_DISP_PHY_PLAN_MAX, Got, GotMask, Want,
                                           Bad) != 0u)
             ? TRUE
             : FALSE;
}

// 把对不上的 PHY0 项按项表的正向顺序写成一行：" 144:7c/7d …"（偏移:期望/实际，十六进制；快照时没取到的写 -）。
// 回项数，List 以 '\0' 开头。12 项全列也只约 130 字节。只读快照里的值。
static ULONG
RkgDispModeSnapClockList (PRKG_DISP Disp, const uint32_t *Want, uint32_t Bad, PSTR List, size_t ListLen)
{
  RKG_DISP_SNAP_ITEM Item;
  NTSTRSAFE_PSTR     End = List;
  size_t             Left = ListLen;
  ULONG              NBad = 0;
  ULONG              I;

  if ((Disp == NULL) || (List == NULL) || (ListLen == 0u)) {
    return 0;
  }
  List[0] = '\0';
  for (I = 0; I < RkgDispCalcSnapItemCount(); I++) {
    if (RkgDispCalcSnapItem(I, &Item) == 0) {
      break;
    }
    if (Item.Block != RKG_DISP_SNAP_BLK_PHY || Item.Slot >= RKG_DISP_SNAP_PHY_COUNT || (Bad & (1u << Item.Slot)) == 0) {
      continue;
    }
    NBad++;
    if (Disp->Post.Port0Snap.Phy[Item.Slot].Off != 0) {
      (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " %03lx:%02lx/%02lx", (ULONG)Item.Off,
                                 (ULONG)Want[Item.Slot], (ULONG)Disp->Post.Port0Snap.Phy[Item.Slot].Val);
    } else {
      (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " %03lx:%02lx/-", (ULONG)Item.Off, (ULONG)Want[Item.Slot]);
    }
  }
  return NBad;
}

// 重走 PHY0 用的时钟来自哪一支（日志用）：EXACT 是对上了 12 项的那一档，RATE 是按 PHY0 寄存器反算的，其余是
// VP2 时序算出的（PHY0 没在出像素时钟，或按它算不出参数）。
static PCSTR
RkgDispModeSnapClockSrcName (ULONG Verdict)
{
  switch (Verdict) {
    case RKG_DISP_P0SPHY_EXACT:
      return "exact";
    case RKG_DISP_P0SPHY_RATE:
      return "phy0 readback";
    default:
      return "vp2 timing (phy0 was not driving a pixel clock)";
  }
}

// 窗口块里光标图层那 6 项（槽 9～14）取到了几项，日志按它把 esmart3 从 esmart2 里分出来。没取到的项记下的偏移是 0。
// 光标后面还有 Cluster 与混合器的项（槽 15 起），因此上界是光标块的末尾，不是窗口块的末尾。
static ULONG
RkgDispModeSnapCursorCount (PRKG_DISP_PORT0_SNAP Snap)
{
  ULONG I;
  ULONG N = 0;

  for (I = RKG_DISP_SNAP_WIN_ESMART2_COUNT; I < RKG_DISP_SNAP_WIN_ESMART2_COUNT + RKG_DISP_SNAP_WIN_CURSOR_COUNT; I++) {
    if (Snap->Win[I].Off != 0) {
      N++;
    }
  }
  return N;
}

// 窗口块里 [First, Last) 一段槽的新项取到了几项（CLUSTER2 是槽 15～24、CLUSTER3 是 25～34、
// 混合器 4/5 是 35～42）。没取到的项记下的偏移是 0。全部取到时快照记 ClusterValid = 1；缺任一项
// DeskCluster bit0 都不生效（换窗会改这些寄存器，写回没有基准就把第一个口留在坏状态）。
static ULONG
RkgDispModeSnapSlotCount (PRKG_DISP_PORT0_SNAP Snap, ULONG First, ULONG Last)
{
  ULONG I;
  ULONG N = 0;

  for (I = First; I < Last; I++) {
    if (Snap->Win[I].Off != 0) {
      N++;
    }
  }
  return N;
}

// 读一次 Parameters\RgbRange（0 = 自动、1 = 强制有限、2 = 强制全范围），缓存进 Disp->RgbRange。
// 读法与 FirstPortModeset 相同：StartDevice 之后生效，改它要重启 GPU 设备；越界的值按 0 并记一行。PASSIVE。
static ULONG
RkgDispModeReadRgbRange (PRKG_DISP Disp)
{
  ULONG Val;
  ULONG FromRegistry = 0;
  ULONG Range;

  if (Disp == NULL) {
    return RKG_DISP_DEF_RGB_RANGE;
  }
  if (Disp->RgbRangeRead != 0) {
    return Disp->RgbRange;
  }
  Val = RkgDispReadSwitchKind(Disp->GpuDisplay, RKG_DISP_REG_RGB_RANGE, RKG_DISP_SW_KIND_RAW, RKG_DISP_DEF_RGB_RANGE,
                              &FromRegistry);
  Range = ((FromRegistry != 0) && (Val <= 2u)) ? Val : RKG_DISP_DEF_RGB_RANGE;
  Disp->RgbRange = Range;
  Disp->RgbRangeRead = 1;
  GpuLog('I', RKG_DISP_LOG_MODE " RgbRange %lu (%s): %s", Range, (FromRegistry != 0) ? "registry" : "default",
         (Range == 1u) ? "force limited range (avi q 1, table compressed)"
                       : ((Range == 2u) ? "force full range (avi q 2)" : "auto from the edid video capability block"));
  if ((FromRegistry != 0) && (Val > 2u)) {
    GpuLog('W', RKG_DISP_LOG_MODE " RgbRange %lu is not 0 (auto), 1 (limited) or 2 (full): using 0 (auto)", Val);
  }
  return Range;
}

// 启动时只读一次固件写的 AVI（PKT_AVI_CONTENTS0～4 已在第一个口快照里），把 Q 位记进日志。
// 第一个口在 FirstPortModeset = 0 时驱动不写 AVI，这一行是固件帧的唯一记录。PASSIVE，不写寄存器。
static VOID
RkgDispModeLogPort0Avi (PRKG_DISP Disp)
{
  uint32_t Words[RKG_DISP_HDMIQP_AVI_WORDS];
  uint32_t Vic = 0;
  uint32_t Q = 0;
  ULONG    I;
  ULONG    J;
  BOOLEAN  Found = TRUE;

  for (I = 0; I < RKG_DISP_HDMIQP_AVI_WORDS; I++) {
    Words[I] = 0;
    Found = FALSE;
    for (J = 0; J < RKG_DISP_SNAP_HDMI_MAX; J++) {
      if (Disp->Post.Port0Snap.Hdmi[J].Off == RKG_DISP_HDMIQP_AVI_CONTENTS0 + 4u * I) {
        Words[I] = Disp->Post.Port0Snap.Hdmi[J].Val;
        Found = TRUE;
        break;
      }
    }
    if (!Found) {
      break;
    }
  }
  if (!Found) {
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 firmware avi: pkt_avi_contents0..4 are not in the snapshot (hdmi0 block "
           "skipped); q not read");
    return;
  }
  (VOID)RkgDispCalcAviQFromContents(Words, &Vic, &Q);
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 firmware avi (read once, read-only): q %u (%s), vic %u, contents0 0x%08lx "
         "contents1 0x%08lx", Q,
         (Q == RKG_DISP_AVI_RANGE_LIMITED) ? "limited" : ((Q == RKG_DISP_AVI_RANGE_FULL) ? "full" : "default"),
         Vic, (ULONG)Words[0], (ULONG)Words[1]);
}

// 读一次第一个口的快照（只读）。RkgDispStart 在读回 VP2 时序之后调一次，不管 FirstPortModeset 都调：
// 显式的旧值是回退与演练的基准，而读它不需要开任何开关。PASSIVE，不持锁（Start 里 CtlLock 已持）。
// 有一项没取到就少存一项并计数，快照仍然有效（其余项照样能写回）；VOP2 没映射时整次跳过、不置 Valid。
_Use_decl_annotations_
VOID
RkgDispSnapshotPort0 (PRKG_DISP Disp)
{
  PRKG_DISP_PORT0_SNAP Snap;
  RKG_DISP_SNAP_ITEM  Item;
  PRKG_DISP_REG_SNAP  Slot;
  PULONG              Val;
  volatile ULONG     *Phy = NULL;
  volatile ULONG     *Hdmi = NULL;
  ULONG               Cmu = 0;
  ULONG               I;
  ULONG               J;
  ULONG               Read = 0;
  ULONG               Miss = 0;
  ULONG               Why = 0;
  ULONG               Len = 0;
  ULONG               RefreshHz;
  ULONG               Khz;
  ULONG               Alt;
  uint32_t            Rate;
  uint32_t            Mux;
  ULONG               Mode8 = 0;
  ULONG               GrfCon0 = 0;
  uint32_t            GrfRead;
  uint32_t            Live;
  uint32_t            LiveWhy = RKG_DISP_P0LIVE_WHY_NONE;
  uint32_t            Complete;
  uint32_t            ExactK;
  uint32_t            ExactAlt;
  uint32_t            ExactR;
  uint32_t            KHasPll;
  uint32_t            RHasPll;
  uint32_t            Got[RKG_DISP_SNAP_PHY_COUNT];
  uint32_t            GotMask;
  uint32_t            Want[RKG_DISP_SNAP_PHY_COUNT];
  uint32_t            Bad = 0;
  ULONG               Cand[3];
  ULONG               C;
  uint32_t            CandRate = 0;
  RKG_DISP_PHY_ROPLL  Cfg;
  RKG_DISP_P0_SNAPCLK Result;
  PRKG_DISP_PHY_WRITE Plan = NULL;
  CHAR                List[RKG_DISP_SNAP_PHY_COUNT * 16];
  ULONG               NBad;
  volatile ULONG     *ClkSel = NULL;
  uint32_t            WinW = 0;
  uint32_t            WinH = 0;
  uint32_t            WinP = 0;
  BOOLEAN             HdmiOk = FALSE;

  if (Disp == NULL) {
    return;                                   // 防御：调用点只在有上下文时进
  }
  // 开关的读点放在这里（Start 必经），读一次之后 Commit 与 Stop 只看字段。放在最前面：后面任何一步
  // 提前返回（VOP2 没映射等）都不影响开关被读到。
  (VOID)RkgDispModeReadFirstPortModeset(Disp);
  // RgbRange 与 FirstPortModeset 同一个读点，读一次就缓存。
  (VOID)RkgDispModeReadRgbRange(Disp);
  Snap = &Disp->Post.Port0Snap;
  RtlZeroMemory(Snap, sizeof(*Snap));
  Disp->Port0.Port0SnapClockKhz = 0;
  Disp->Port0.Port0RelockKhz = 0;
  Disp->Port0.Port0SnapPhy = RKG_DISP_P0SPHY_UNREAD;
  Disp->Port0.Port0SnapPhyWhy = "no snapshot (vop2 window not mapped)";
  Disp->Port0.Port0SnapClockWhy = "no snapshot (vop2 window not mapped)";
  Disp->Port0.Port0NoClock = 0;
  // 新一轮快照，"取快照时那台显示器"重新记（快照这一刻第一个口的 EDID 尚未读过，缓存是空的；
  // 取快照之后第一次观测到的 EDID 就是它，见 RkgDispModePort0EdidNote）。长度与指纹合成一个 64 位量，整体清 0。
  InterlockedExchange64(&Disp->Port0.Port0SnapEdid, 0);
  Disp->Port0.Port0PhyTouched = 0;                  // 新快照：PHY0 就是快照里的样子
  (VOID)InterlockedExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0);
  // 新的一次接管：窗口是固件开着的那一个，按下面的读回填（读不到就是"不知道"），没有等翻页写的描述。
  RkgDispPort0DeskWant(Disp, NULL, 0u, "snapshot");
  if (Disp->Vop2 == NULL) {
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 snapshot skipped: vop2 window is not mapped; no register read");
    return;
  }

  Phy = RkgDispModeMapPageEx(RkgDispPortHw[RKG_DISP_PORT0].PhyPa, RKG_DISP_PHY_WIN_LEN, PAGE_READONLY);
  Hdmi = RkgDispModeMapPageEx(RkgDispPortHw[RKG_DISP_PORT0].HdmiPa, RKG_DISP_HDMIQP_HDMI_LEN, PAGE_READONLY);
  if (Phy == NULL) {
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 snapshot: phy0 window map failed at 0x%08llx (len 0x%x); phy block not "
           "read", (ULONGLONG)RkgDispPortHw[RKG_DISP_PORT0].PhyPa, RKG_DISP_PHY_WIN_LEN);
  }
  if (Hdmi != NULL) {
    Cmu = RkgDispModeRead32(Hdmi, RKG_DISP_HDMIQP_CMU_STATUS);
    HdmiOk = (BOOLEAN)((Cmu & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK) == 0);
    if (!HdmiOk) {
      GpuLog('W', RKG_DISP_LOG_MODE " port 0 snapshot: hdmi0 block skipped: cmu_status 0x%08lx has clock off bits 0x%02lx "
             "(0 = on); no offset above 0x%03x is read", Cmu, Cmu & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK,
             RKG_DISP_HDMIQP_CMU_STATUS);
      MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
      Hdmi = NULL;
    }
  } else {
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 snapshot: hdmi0 window map failed at 0x%08llx (len 0x%x); hdmi0 block not "
           "read", (ULONGLONG)RkgDispPortHw[RKG_DISP_PORT0].HdmiPa, RKG_DISP_HDMIQP_HDMI_LEN);
  }

  for (I = 0; I < RkgDispCalcSnapItemCount(); I++) {
    ULONG Raw = 0;

    if (RkgDispCalcSnapItem(I, &Item) == 0) {
      break;                                  // 表长与计数不一致：按已取到的项收尾
    }
    if (!RkgDispModeSnapSlot(Snap, &Item, &Slot, &Val)) {
      Miss++;
      RkgDispModeSnapWhyLog(&Why, RKG_DISP_SNAP_WHY_BADSLOT, "snapshot", &Item, Item.Mask, 0, 0);
      continue;
    }
    if (!RkgDispModeSnapRead(Disp, &Item, Phy, Hdmi, &Raw)) {
      Miss++;
      if (RkgDispModeSnapWin(Disp, &Item, Phy, Hdmi, &Len)) {
        RkgDispModeSnapWhyLog(&Why, RKG_DISP_SNAP_WHY_READWIN, "snapshot", &Item, Item.Mask, 0, Len);
      }
      continue;
    }
    *Val = Raw & Item.Mask;
    if (Slot != NULL) {
      Slot->Off = Item.Off;
      if (Item.Block == RKG_DISP_SNAP_BLK_PHY) {
        Snap->PhyCount++;
      } else if (Item.Block == RKG_DISP_SNAP_BLK_VP2) {
        Snap->Vp2Count++;
      } else if (Item.Block == RKG_DISP_SNAP_BLK_WIN) {
        Snap->WinCount++;
      } else {
        Snap->HdmiCount++;
      }
    } else if (Item.Block == RKG_DISP_SNAP_BLK_GRF) {
      // GRF 两项同样没有数组项
      Snap->IfValid |= (Item.Off == RKG_DISP_VO_GRF_CON3_OFF) ? RKG_DISP_SNAP_GRF_COLOR_BIT : RKG_DISP_SNAP_GRF_POL_BIT;
    } else if (Item.Off == RKG_DISP_VOP2_DSP_IF_CTRL) {
      Snap->IfValid |= RKG_DISP_SNAP_IF_CTRL_BIT;   // 接口位没有数组项，另记"取到了"
    } else {
      Snap->IfValid |= RKG_DISP_SNAP_IF_EN_BIT;
    }
    Read++;
  }
  Snap->Valid = 1;
  // Cluster 与混合器的新项（槽 15～42）全取到才置位。缺任一项 DeskCluster bit0 都不生效：
  // 换窗要改 CLUSTER2、CLUSTER3 与混合器 4、5 的寄存器，写回没有这些项的基准，第一个口会留在坏状态。
  Snap->ClusterValid = (RkgDispModeSnapSlotCount(Snap, RKG_DISP_SNAP_WIN_ESMART2_COUNT + RKG_DISP_SNAP_WIN_CURSOR_COUNT,
                                                RKG_DISP_SNAP_WIN_COUNT) ==
                        RKG_DISP_SNAP_WIN_COUNT - RKG_DISP_SNAP_WIN_ESMART2_COUNT - RKG_DISP_SNAP_WIN_CURSOR_COUNT)
                           ? 1u
                           : 0u;
  // PHY 的 CMN_REG(0008)（寄存器号 × 4 = 0x020）的 bit4 是 LCPLL_LCVCO_MODE_EN：置位时 PHY 在 LCPLL（FRL）模式。
  // 它不在快照项表里（写回不逐项写它：PHY0 整体重走），取快照时趁 PHY 窗还映射着只读一次，供快照时钟的判定。
  if (Phy != NULL) {
    Mode8 = RkgDispModeRead32(Phy, RKG_DISP_PHY_CMN_MODE_OFF);
  }
  if (Phy != NULL) {
    MmUnmapIoSpace((PVOID)Phy, RKG_DISP_PHY_WIN_LEN);
  }
  if (Hdmi != NULL) {
    MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
  }

  // 两行：值一行、计数一行。值行定宽（%08lx 各 8 个字符）453 字节，合上计数是 514 字节，超过 GpuLog 的实参
  // 预算 494（GPU_LOG_LINE_MAX 512 减时间前缀 17 与结尾换行 1），末尾四个计数会被截掉——正是上板要看的数。
  // 值行按项表的正向顺序（PHY → IF → VP2 → HDMI），块内按槽号；写回按同一张表的倒序，所以值行与写回的值行
  // 逐段反着对。格式里的项数（phy 12、if 2、vp2 17、hdmi 11）与后面的实参个数一一对应，加一项两处一起改。
  // VP2 写 17 项：开关 ColorTransform 为 1 时槽 16 是 3D 表控制寄存器（为 0 时这一格是 0）。值行约 462 字节。
  // ESMART2 的 9 项放不进这一行（再加约 95 字节就超预算），另起一行，紧跟在值行之后。
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 snapshot: cmu_status 0x%08lx, phy 12: %08lx %08lx %08lx %08lx %08lx %08lx "
         "%08lx %08lx %08lx %08lx %08lx %08lx, if 2: %08lx %08lx, vp2 17: %08lx %08lx %08lx %08lx %08lx %08lx %08lx "
         "%08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx, hdmi 11: %08lx %08lx %08lx %08lx %08lx %08lx "
         "%08lx %08lx %08lx %08lx %08lx",
         Cmu,
         Snap->Phy[0].Val, Snap->Phy[1].Val, Snap->Phy[2].Val, Snap->Phy[3].Val, Snap->Phy[4].Val, Snap->Phy[5].Val,
         Snap->Phy[6].Val, Snap->Phy[7].Val, Snap->Phy[8].Val, Snap->Phy[9].Val, Snap->Phy[10].Val, Snap->Phy[11].Val,
         Snap->DspIfCtrl, Snap->DspIfEn,
         Snap->Vp2[0].Val, Snap->Vp2[1].Val, Snap->Vp2[2].Val, Snap->Vp2[3].Val, Snap->Vp2[4].Val, Snap->Vp2[5].Val,
         Snap->Vp2[6].Val, Snap->Vp2[7].Val, Snap->Vp2[8].Val, Snap->Vp2[9].Val, Snap->Vp2[10].Val, Snap->Vp2[11].Val,
         Snap->Vp2[12].Val, Snap->Vp2[13].Val, Snap->Vp2[14].Val, Snap->Vp2[15].Val, Snap->Vp2[16].Val,
         Snap->Hdmi[0].Val, Snap->Hdmi[1].Val, Snap->Hdmi[2].Val, Snap->Hdmi[3].Val, Snap->Hdmi[4].Val,
         Snap->Hdmi[5].Val, Snap->Hdmi[6].Val, Snap->Hdmi[7].Val, Snap->Hdmi[8].Val, Snap->Hdmi[9].Val,
         Snap->Hdmi[10].Val);
  // 端口 0 的窗口从这里起算：描述按读回的固件窗口 1:1，翻页按它判送来的缓冲配不配。宽高行距接在 esmart2 那一行末尾。
  RkgDispPort0DeskWant(Disp, NULL, RkgDispModeSnapGeom(Snap), "snapshot");
  (VOID)RkgDispCalcPort0WinUnpack((uint64_t)Disp->Port0.Port0Win, &WinW, &WinH, &WinP);
  // 同一行接着写光标图层的 6 项（窗口块槽 9～14：光标混合器的四个 Alpha、ESMART3 的 REGION0_CTRL 与 CTRL0）。
  // 混合器偏移取快照项表的固定值 0x6B0；行长约 280 字节，在预算之内。
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 snapshot: esmart2 9: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx, "
         "window %lux%lu pitch %lu (0 = not known), esmart3 6: %08lx %08lx %08lx %08lx %08lx %08lx (alpha 0x%03lx..0x%03lx, "
         "region0_ctrl, ctrl0)", Snap->Win[0].Val, Snap->Win[1].Val, Snap->Win[2].Val, Snap->Win[3].Val, Snap->Win[4].Val,
         Snap->Win[5].Val, Snap->Win[6].Val, Snap->Win[7].Val, Snap->Win[8].Val, (ULONG)WinW, (ULONG)WinH, (ULONG)WinP,
         Snap->Win[9].Val, Snap->Win[10].Val, Snap->Win[11].Val, Snap->Win[12].Val, Snap->Win[13].Val, Snap->Win[14].Val,
         (ULONG)RKG_DISP_CURSOR_ALPHA_OFF, (ULONG)(RKG_DISP_CURSOR_ALPHA_OFF + 0xCu));
  // Cluster 与混合器的新项再起一行（28 个值放不进上面两行）。顺序与项表一致：CLUSTER2 的 10 项
  // （ctrl0/1/2、vir、act_info、dsp_info、dsp_st、scl_factor、trans、cluster_ctrl）、CLUSTER3 的 10 项、混合器 4 与 5
  // 的各四个 Alpha。写回也是这一顺序的倒序（先关两个 Cluster）。行长约 350 字节，在预算之内。
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 snapshot: cluster2 10: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx, "
         "cluster3 10: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx, mixer4 4: %08lx %08lx %08lx %08lx, "
         "mixer5 4: %08lx %08lx %08lx %08lx",
         Snap->Win[15].Val, Snap->Win[16].Val, Snap->Win[17].Val, Snap->Win[18].Val, Snap->Win[19].Val,
         Snap->Win[20].Val, Snap->Win[21].Val, Snap->Win[22].Val, Snap->Win[23].Val, Snap->Win[24].Val,
         Snap->Win[25].Val, Snap->Win[26].Val, Snap->Win[27].Val, Snap->Win[28].Val, Snap->Win[29].Val,
         Snap->Win[30].Val, Snap->Win[31].Val, Snap->Win[32].Val, Snap->Win[33].Val, Snap->Win[34].Val,
         Snap->Win[35].Val, Snap->Win[36].Val, Snap->Win[37].Val, Snap->Win[38].Val,
         Snap->Win[39].Val, Snap->Win[40].Val, Snap->Win[41].Val, Snap->Win[42].Val);

  // 第一个口的时钟在取快照时一次判完。三个候选：按 VP2 时序（Disp->Post.Timing，与目标 0 报给系统的模式同一算式）与
  // 当时的刷新率算的 K、它的 1000/1001 一档 Alt、按 PHY0 的锁相环寄存器反算的 R。依次与快照的 PHY0 12 项核对，
  // 第一个对上的就是固件在用的那一档。都对不上时看 PHY0 在不在出 TMDS 像素时钟：在出就按反算的 R 写回，没在出就按
  // K 写回（PHY0 没在出就没有"固件的样子"可保）。判定拆成两个量，见 dispout.h 与 dispout_calc.h 的
  // RkgDispCalcPort0SnapClock。
  RefreshHz = RkgDispCalcRefreshHz((ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Irq.PortPeriod100ns[RKG_DISP_PORT0], 0, 0));
  Khz = RkgDispCalcPort0SnapClockKhz(Disp->Post.Timing.Valid, Disp->Post.Timing.HTotalHsEnd, Disp->Post.Timing.HactStEnd,
                                     Disp->Post.Timing.VTotalVsEnd, Disp->Post.Timing.VactStEnd, Disp->Post.Timing.DspCtrl, RefreshHz);
  Alt = RkgDispCalcPort0ClockAlt(Khz);
  GotMask = 0;
  for (I = 0; I < RKG_DISP_SNAP_PHY_COUNT; I++) {
    Got[I] = (uint32_t)Snap->Phy[I].Val;
    if (Snap->Phy[I].Off != 0) {
      GotMask |= 1u << I;                     // 偏移 0 = 快照时没取到（项表里没有偏移 0 的项）
    }
  }
  Complete = (GotMask == (1u << RKG_DISP_SNAP_PHY_COUNT) - 1u) ? 1u : 0u;
  Rate = RkgDispHdptxRopllRateFromRegs(Got, GotMask);
  // PHY0 在不在出 TMDS 像素时钟：GRF CON0 的 I_PLL_EN、PHY 0x020 的 LCPLL 位、0x218 的 CLK_EN 与反算的码率。
  GrfRead = RkgDispHdptxGrfCon0(RKG_DISP_PORT0, &GrfCon0) ? 1u : 0u;
  Live = (Complete != 0u) ? RkgDispCalcPort0PhyLive(GrfRead, GrfCon0, Mode8, (uint32_t)Snap->Phy[RKG_DISP_PHY_RB_PCG].Val,
                                                     Rate, &LiveWhy)
                          : RKG_DISP_P0LIVE_NO;
  RtlZeroMemory(&Cfg, sizeof(Cfg));
  KHasPll = RkgDispHdptxRopllFromPixelClock((uint32_t)Khz, &Cfg);
  RHasPll = ((Rate != 0u) && (RkgDispHdptxRopllFromPixelClock(Rate, &Cfg) != 0u)) ? 1u : 0u;
  // 快照的时钟源字段（CLKSEL_CON112 的 [12:11]）：只读一次，写进计数行供开发板核对。0 = dclk_vop2_src、
  // 1 = PHY0 的像素时钟、2 = PHY1 的。映射失败记 -1。
  Mux = 0xFFFFFFFFu;
  ClkSel = RkgDispModeMapPageEx(RKG_DISP_CRU_PHYS, RKG_DISP_GRF_WIN_LEN, PAGE_READONLY);
  if (ClkSel != NULL) {
    Mux = (RkgDispModeRead32(ClkSel, RKG_DISP_CRU_CLKSEL112_OFF) & RKG_DISP_CRU_CLKSEL112_MUX2_MASK) >>
          RKG_DISP_CRU_CLKSEL112_MUX2_SHIFT;
    MmUnmapIoSpace((PVOID)ClkSel, RKG_DISP_GRF_WIN_LEN);
  }
  // 三个候选按 K、Alt、R 的次序逐个核对，去掉 0 与重复，第一个通过的就是固件在用的那一档。
  ExactK = 0;
  ExactAlt = 0;
  ExactR = 0;
  Plan = (PRKG_DISP_PHY_WRITE)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(RKG_DISP_PHY_WRITE) * RKG_DISP_PHY_PLAN_MAX,
                                              RKG_DISP_POOL_TAG);
  Cand[0] = Khz;
  Cand[1] = Alt;
  Cand[2] = Rate;
  if (Plan != NULL) {
    for (J = 0; J < 3u; J++) {
      C = Cand[J];
      if (C == 0u) {
        continue;
      }
      for (I = 0; I < J; I++) {
        if (Cand[I] == C) {
          break;                              // 与前面的候选同值：结论相同，不必再核
        }
      }
      if (I < J) {
        continue;
      }
      if (RkgDispModeSnapClockMatches(Disp, C, Plan, &CandRate, Want, &Bad)) {
        if (J == 0u) {
          ExactK = 1;
        } else if (J == 1u) {
          ExactAlt = 1;
        } else {
          ExactR = 1;
        }
        break;
      }
    }
  }
  if (Plan != NULL) {
    ExFreePoolWithTag(Plan, RKG_DISP_POOL_TAG);
    Plan = NULL;
  }
  (VOID)RkgDispCalcPort0SnapClock(Complete, Khz, ExactK, Alt, ExactAlt, Rate, ExactR, Live, KHasPll, RHasPll, &Result);
  Disp->Port0.Port0SnapClockKhz = Result.SnapKhz;
  Disp->Port0.Port0RelockKhz = Result.RelockKhz;
  Disp->Port0.Port0SnapPhy = Result.Verdict;
  switch (Result.Verdict) {
    case RKG_DISP_P0SPHY_EXACT:
      Disp->Port0.Port0SnapClockWhy = NULL;
      Disp->Port0.Port0SnapPhyWhy = NULL;
      RtlZeroMemory(&Cfg, sizeof(Cfg));
      (VOID)RkgDispHdptxRopllFromPixelClock((uint32_t)Result.SnapKhz, &Cfg);
      GpuLog('I', RKG_DISP_LOG_MODE " port 0 snapshot clock check ok: %lu khz (refresh %lu hz, 0 = 60 assumed), ropll "
             "rate %lu khz matches all 12 phy0 items (candidate %s)", Result.SnapKhz, RefreshHz, (ULONG)Cfg.BitRateKhz,
             RkgDispModeSnapCandName[Result.Candidate]);
      break;
    case RKG_DISP_P0SPHY_RATE:
      Disp->Port0.Port0SnapClockWhy = NULL;
      Disp->Port0.Port0SnapPhyWhy = "the phy0 registers carry parameters the driver's table and calc do not reproduce";
      // 对不上的项：按反算的 R 再核一次，列出差异（RATE 这一支必然对不上）。计划缓冲分配不到时不核，Want 先清 0，
      // 日志里不列差异：否则列表会打出栈上的旧值。
      Bad = (1u << RKG_DISP_SNAP_PHY_COUNT) - 1u;
      RtlZeroMemory(Want, sizeof(Want));
      Plan = (PRKG_DISP_PHY_WRITE)ExAllocatePool2(POOL_FLAG_NON_PAGED,
                                                  sizeof(RKG_DISP_PHY_WRITE) * RKG_DISP_PHY_PLAN_MAX, RKG_DISP_POOL_TAG);
      if (Plan != NULL) {
        (VOID)RkgDispModeSnapClockMatches(Disp, Result.SnapKhz, Plan, &CandRate, Want, &Bad);
        ExFreePoolWithTag(Plan, RKG_DISP_POOL_TAG);
        Plan = NULL;
        NBad = RkgDispModeSnapClockList(Disp, Want, Bad, List, sizeof(List));
        GpuLog('W', RKG_DISP_LOG_MODE " port 0 snapshot clock from the phy0 readback: %lu khz (vp2 timing %lu khz, 1000/1001 "
               "%lu khz), %lu of 12 phy0 item(s) differ from the driver's ropll parameters (off:want/got):%s; write backs "
               "relock phy0 at %lu khz with the driver's parameters", Result.SnapKhz, Khz, Alt, NBad, List, Result.RelockKhz);
      } else {
        GpuLog('W', RKG_DISP_LOG_MODE " port 0 snapshot clock from the phy0 readback: %lu khz (vp2 timing %lu khz, 1000/1001 "
               "%lu khz): the comparison plan buffer (%lu byte(s)) could not be allocated, the differing phy0 items are not "
               "listed; write backs relock phy0 at %lu khz with the driver's parameters", Result.SnapKhz, Khz, Alt,
               (ULONG)(sizeof(RKG_DISP_PHY_WRITE) * RKG_DISP_PHY_PLAN_MAX), Result.RelockKhz);
      }
      break;
    case RKG_DISP_P0SPHY_DARK:
    case RKG_DISP_P0SPHY_FOREIGN:
      Disp->Port0.Port0SnapClockWhy = (Result.Verdict == RKG_DISP_P0SPHY_DARK)
                                    ? "phy0 is not driving a pixel clock"
                                    : "the phy0 parameters are not in the driver's table or calc";
      Disp->Port0.Port0SnapPhyWhy = Disp->Port0.Port0SnapClockWhy;
      GpuLog('W', RKG_DISP_LOG_MODE " port 0 snapshot: phy0 is not driving a pixel clock (%s; phy0 readback %lu khz, vp2 "
             "timing %lu khz, dclk_vop2 mux %ld): no firmware mode, mode switches program phy0 from scratch, write backs "
             "relock phy0 at %lu khz",
             (Result.Verdict == RKG_DISP_P0SPHY_DARK) ? RkgDispCalcPort0PhyLiveName(LiveWhy)
                                                      : "the phy0 parameters are not in the driver's table or calc",
             Rate, Khz, (LONG)Mux, Result.RelockKhz);
      break;
    default:
      Disp->Port0.Port0SnapClockWhy = (Result.Verdict == RKG_DISP_P0SPHY_UNREAD)
                                    ? "the phy0 snapshot does not hold all 12 items"
                                    : "no clock the write back could relock phy0 at";
      Disp->Port0.Port0SnapPhyWhy = Disp->Port0.Port0SnapClockWhy;
      GpuLog('E', RKG_DISP_LOG_MODE " port 0 snapshot clock check FAILED: %s: vp2 timing %lu khz (refresh %lu hz, 0 = 60 "
             "assumed), phy0 readback %lu khz (%s), dclk_vop2 mux %ld; snapshot clock set to 0 (no phy0 relock, no mode "
             "switch)", RkgDispCalcPort0SnapPhyName(Result.Verdict), Khz, RefreshHz, Rate,
             (Result.Verdict == RKG_DISP_P0SPHY_UNREAD) ? "the 12 phy0 items were not all read"
                                                        : RkgDispCalcPort0PhyLiveName(LiveWhy),
             (LONG)Mux);
      break;
  }
  // 窗口块里 ESMART2 的 9 项与光标的 6 项分开计（esmart2 9、esmart3 6），光标的 6 项不算在 esmart2 名下。
  // Cluster 与混合器的新项（cluster2 10、cluster3 10、mixers 8）也分开计。
  {
    ULONG First = RKG_DISP_SNAP_WIN_ESMART2_COUNT + RKG_DISP_SNAP_WIN_CURSOR_COUNT;

    GpuLog('I', RKG_DISP_LOG_MODE " port 0 snapshot: %lu of %u item(s) read (vp2 %lu, phy %lu, hdmi %lu, esmart2 %lu, "
           "esmart3 %lu, cluster2 %lu, cluster3 %lu, mixers %lu, %lu skipped), pixel clock %lu khz (%s), relock %lu khz, "
           "dclk_vop2 mux %ld%s", Read,
           RkgDispCalcSnapItemCount(), Snap->Vp2Count, Snap->PhyCount, Snap->HdmiCount,
           Snap->WinCount - RkgDispModeSnapCursorCount(Snap) - RkgDispModeSnapSlotCount(Snap, First, RKG_DISP_SNAP_WIN_COUNT),
           RkgDispModeSnapCursorCount(Snap), RkgDispModeSnapSlotCount(Snap, First, First + RKG_DISP_SNAP_WIN_CLUSTER_COUNT),
           RkgDispModeSnapSlotCount(Snap, First + RKG_DISP_SNAP_WIN_CLUSTER_COUNT,
                                    First + 2u * RKG_DISP_SNAP_WIN_CLUSTER_COUNT),
           RkgDispModeSnapSlotCount(Snap, First + 2u * RKG_DISP_SNAP_WIN_CLUSTER_COUNT, RKG_DISP_SNAP_WIN_COUNT),
           Miss, Disp->Port0.Port0SnapClockKhz,
           (Disp->Port0.Port0SnapClockWhy != NULL) ? Disp->Port0.Port0SnapClockWhy : "phy0 matched, the firmware clock is kept",
           Disp->Port0.Port0RelockKhz, (LONG)Mux,
           ((Result.Verdict == RKG_DISP_P0SPHY_NOCLOCK) || (Result.Verdict == RKG_DISP_P0SPHY_UNREAD))
               ? ": no phy0 relock on write back, mode switches refused"
               : "");
    // 缺任一新项时写原因——bit0 不生效。桌面窗口换窗与整组写回都要这 28 项的基准。快照一次开机只取
    // 一次，这一行不会刷屏。
    if (Snap->ClusterValid == 0) {
      GpuLog('W', RKG_DISP_LOG_MODE " port 0 snapshot: only %lu of %u cluster/mixer item(s) read (see the skipped lines "
             "above): DeskCluster bit0 will not take effect, the desktop stays on esmart2 (the write back would have no "
             "values to restore the clusters and mixers with)",
             RkgDispModeSnapSlotCount(Snap, First, RKG_DISP_SNAP_WIN_COUNT),
             RKG_DISP_SNAP_WIN_COUNT - First);
    }
  }
  // 快照里已经有固件的 AVI 五个字，这里仅解出 Q 与 VIC 记一行，不再读寄存器。
  RkgDispModeLogPort0Avi(Disp);

  // 接管固件快照之后，第一个口的扰码状态按快照的像素时钟填。0x960（SCRAMB_CONFIG0）在任何路径只写不读，
  // 而 EDK2 在字符率高于 340 000 kHz 时一定开扰码，所以这一口是不是在扰码只能按快照时钟推断（8 位 RGB 下字符率 =
  // 像素时钟）：高于 340 000 记"开"，否则记"关"。这一步是纯软件赋值：取快照时热插拔与重写回两条线程都还没起、设备
  // 也还没对外暴露诊断查询，与 RkgDispCreate 给两个口初值"关"同一口径，不加锁。它决定第一个口的 SCDC 守护
  // （Port0ScdcWatch）这一拍会不会去读那三个读数：板上 Linkr 的快照 148 500 kHz ≤ 340 000 → "关" → 守护对第一个口
  // 一次 DDC 事务都不发，hdmi0 的写入序列与起点逐笔相同。
  Disp->Link[RKG_DISP_PORT0].State = RkgDispCalcLinkStateFromSnapClock((uint32_t)Disp->Port0.Port0SnapClockKhz);
}

// 从快照里取 PKT_AVI_CONTENTS0～4 五个字。缺一项返回 FALSE，调用方保持现状。
static BOOLEAN
RkgDispModeSnapAviWords (PRKG_DISP Disp, uint32_t *Words)
{
  ULONG I;
  ULONG J;

  for (I = 0; I < RKG_DISP_HDMIQP_AVI_WORDS; I++) {
    Words[I] = 0;
    for (J = 0; J < RKG_DISP_SNAP_HDMI_MAX; J++) {
      if (Disp->Post.Port0Snap.Hdmi[J].Off == RKG_DISP_HDMIQP_AVI_CONTENTS0 + 4u * I) {
        Words[I] = Disp->Post.Port0Snap.Hdmi[J].Val;
        break;
      }
    }
    if (J == RKG_DISP_SNAP_HDMI_MAX) {
      return FALSE;
    }
  }
  return TRUE;
}

// 整组写回把 AVI 整字写回快照值，Q 可能与失败或掉电前那次模式相反，而 Gamma 的期望状态 QuantCompress 还留着那次
// 模式的结论。写回成功之后、颜色事件之前按快照的 AVI 解出 Q，交给 RkgDispColorRange：压缩状态变了时更新
// QuantCompress 并按期望状态（RkgDispCalcGammaWant）下发一次——Q = 1 时没有用户斜坡也装压缩的恒等表；Q 离开 1 时
// 用户斜坡按原样重装，没有用户斜坡时关表。
// PASSIVE，调用方持 Disp->Lock。
static VOID
RkgDispModeSyncRangeFromSnap (PRKG_DISP Disp)
{
  uint32_t Words[RKG_DISP_HDMIQP_AVI_WORDS];
  uint32_t Vic = 0;
  uint32_t Q = 0;

  if (Disp == NULL || Disp->Post.Port0Snap.Valid == 0) {
    return;
  }
  if (!RkgDispModeSnapAviWords(Disp, Words)) {
    return;                                    // 快照没有 AVI：压缩状态保持原样
  }
  (VOID)RkgDispCalcAviQFromContents(Words, &Vic, &Q);
  (VOID)RkgDispColorRange(Disp, RKG_DISP_PORT0, Q, Vic);
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 snapshot avi q %u vic %u: range compression state follows the write back",
         Q, Vic);
}

// 写回一项的结果（RkgDispModeRestoreItem 的返回值），计数由调用者按它累加。
#define RKG_DISP_RESTORE_PHY      0u   // PHY0 的项：重走或不碰，都不逐项写
#define RKG_DISP_RESTORE_WRITTEN  1u   // 写了
#define RKG_DISP_RESTORE_SAME     2u   // 写了，现值本来就等于快照值（只为另计个数）
#define RKG_DISP_RESTORE_SKIPPED  3u   // 没写：槽号越界、快照时没取到、读现值失败，或 Cluster 窗口的电源域关着
#define RKG_DISP_RESTORE_FAILED   4u   // 写寄存器失败

// 写回第 Index 项（写回顺序的下标）：按快照记下的偏移读现值，按掩码合入再写。跳过与写失败按原因写一行（同一原因只写
// 第一次，*Why 是本次写回的原因位图）。Item 是这一项的项表副本，偏移会被改为快照记下的那个。*Bits 回写入前现值与
// 写入值不同的位（只在掩码之内），只有回 RKG_DISP_RESTORE_WRITTEN 时不为 0；调用者据此列出与快照不同的项。
static ULONG
RkgDispModeRestoreItem (PRKG_DISP Disp, PRKG_DISP_PORT0_SNAP Snap, ULONG Index, RKG_DISP_SNAP_ITEM *Item,
                        volatile ULONG *Hdmi, PCSTR Tag, PULONG Why, PULONG Bits)
{
  PRKG_DISP_REG_SNAP Slot;
  PULONG             Val;
  ULONG              Cur = 0;
  ULONG              New;
  ULONG              Len = 0;

  *Bits = 0;
  if (RkgDispCalcSnapRestoreWrites(Index) == 0u) {
    return RKG_DISP_RESTORE_PHY;
  }
  if (!RkgDispModeSnapSlot(Snap, Item, &Slot, &Val)) {
    RkgDispModeSnapWhyLog(Why, RKG_DISP_SNAP_WHY_BADSLOT, Tag, Item, Item->Mask, 0, 0);
    return RKG_DISP_RESTORE_SKIPPED;
  }
  if (!RkgDispModeSnapCaptured(Snap, Item, Slot)) {
    RkgDispModeSnapWhyLog(Why, RKG_DISP_SNAP_WHY_NOITEM, Tag, Item, Item->Mask, 0, 0);
    return RKG_DISP_RESTORE_SKIPPED;
  }
  if (Slot != NULL) {
    Item->Off = Slot->Off;                    // 写回的偏移以快照记下的为准（快照时从项表抄进来的）
  }
  // 合入的底值：VOP2 主窗内的项取软件缓存（RkgDispVop2ReadCached）。换模式刚写过、本口 CFG_DONE 还没生效的笔，
  // 硬件读回仍是旧值，以它为底会把掩码以外刚写的位盖回去。其余块（GRF、HDMI）不在缓存里，读硬件。
  if (Item->Block == RKG_DISP_SNAP_BLK_IF || Item->Block == RKG_DISP_SNAP_BLK_VP2 ||
      Item->Block == RKG_DISP_SNAP_BLK_WIN) {
    uint32_t ClWin = 0u;

    // Cluster 窗口块的项（CLUSTER2、CLUSTER3 各 10 项）：这个窗口的电源域关着时不读不写，按"窗口已关"计入跳过、不算失败。
    // 停设备开域超时（PwrPdOff 仍为 1）时才会走到；缺省配置 PwrPdOff 为 0，一个寄存器都不多读。
    if (Item->Block == RKG_DISP_SNAP_BLK_WIN && RkgDispCalcClusterWinOfOff((uint32_t)Item->Off, &ClWin) != 0u &&
        RkgDispPwrClusterDown(Disp, ClWin, Tag)) {
      RkgDispModeSnapWhyLog(Why, RKG_DISP_SNAP_WHY_PWROFF, Tag, Item, Item->Mask, *Val, 0);
      return RKG_DISP_RESTORE_SKIPPED;
    }
    if (!RkgDispModeVop2OffOk(Disp, Item->Off)) {
      if (RkgDispModeSnapWin(Disp, Item, NULL, Hdmi, &Len)) {
        RkgDispModeSnapWhyLog(Why, RKG_DISP_SNAP_WHY_READWIN, Tag, Item, Item->Mask, 0, Len);
      }
      return RKG_DISP_RESTORE_SKIPPED;
    }
    Cur = (ULONG)RkgDispVop2ReadCached(Disp, Item->Off);
  } else if (!RkgDispModeSnapRead(Disp, Item, NULL, Hdmi, &Cur)) {
    if (RkgDispModeSnapWin(Disp, Item, NULL, Hdmi, &Len)) {
      RkgDispModeSnapWhyLog(Why, RKG_DISP_SNAP_WHY_READWIN, Tag, Item, Item->Mask, 0, Len);
    }
    return RKG_DISP_RESTORE_SKIPPED;
  }
  New = RkgDispCalcSnapMerge(Cur, *Val, Item->Mask);
  if (!RkgDispModeSnapWrite(Disp, Item, NULL, Hdmi, New)) {
    if (RkgDispModeSnapWin(Disp, Item, NULL, Hdmi, &Len)) {
      RkgDispModeSnapWhyLog(Why, RKG_DISP_SNAP_WHY_WRITEWIN, Tag, Item, Item->Mask, New, Len);
    }
    return RKG_DISP_RESTORE_FAILED;
  }
  *Bits = Cur ^ New;
  return (New == Cur) ? RKG_DISP_RESTORE_SAME : RKG_DISP_RESTORE_WRITTEN;
}

// 写回的差异行，接在计数行之后：写回时现值与快照值不同的项（组、块内偏移、不同的位）与各组的项数。停止设备时窗口块
// 与层序留着桌面的值是常态（桌面在接管后挪到 CLUSTER2，停止只关它的使能位），GRF、接口位与 VP2 时序不同则说明
// 出口或时序在写回之前被改过；只看"已同值"的个数分不出这两种。行文由纯函数 RkgDispCalcSnapDiffText 拼出，
// 最长约 490 字节（Where 为 commit-fail 时），在 GpuLog 一行 494 字节的预算之内。行缓冲只在这个函数里占栈。
static VOID
RkgDispModeRestoreDiffLog (PCSTR Tag, const RKG_DISP_SNAP_DIFF *Diff, ULONG Written)
{
  char Line[RKG_DISP_SNAP_DIFF_TEXT_CAP];

  (VOID)RkgDispCalcSnapDiffText(Diff, (uint32_t)Written, Line, (uint32_t)sizeof(Line));
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): %s", Tag, Line);
}

// 写回的那一笔提交：先把端口 0 的扫描地址排进写组（改为固件帧缓冲），再把写组连同 CFG_DONE 一笔写完、等自清，
// 交还的地址与写回的窗口同一笔生效。写回把窗口改回快照，可能比现在大；只换窗口、地址留到交还再换，中间一两帧按大窗口扫小缓冲。已经在扫固件帧缓冲
// 或没接管（FwScanPa 不可用）时不写地址。地址与 CFG_DONE 这里直接写（第 6 步写窗口也直接写 MST），不经唯一写点：那里
// 会多发一笔 CFG_DONE。*OldPa 回写前的读回；*Mst 回地址这一笔的结果（RKG_DISP_RESTORE_MST_*）。
// DeskOnly 非 0（保持当前模式那一档）：项表一项不写，桌面记录不是 ESMART2 时不写，结果记 NOTDESK，提交照发（判定是
// RkgDispCalcRestoreMst，结果码在 dispout_calc.h）。
static BOOLEAN
RkgDispModeRestoreCommit (PRKG_DISP Disp, BOOLEAN DeskOnly, PULONG64 OldPa, PULONG Mst, PULONG Polls, PULONG ElapsedMs)
{
  *OldPa = RkgDispReadBase(Disp, RKG_DISP_PORT0);
  *Mst = RkgDispCalcRestoreMst(DeskOnly ? 1u : 0u,
                               (uint32_t)InterlockedCompareExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT0], 0, 0),
                               (uint64_t)*OldPa, (uint64_t)Disp->Post.FwScanPa);
  if (*Mst == RKG_DISP_RESTORE_MST_WRITTEN &&
      !RkgDispModeWbWrite(Disp, RkgDispPortHw[RKG_DISP_PORT0].MstOff, (ULONG)Disp->Post.FwScanPa)) {
    *Mst = RKG_DISP_RESTORE_MST_FAILED;
  }
  return RkgDispModeCommitPort0(Disp, Polls, ElapsedMs);
}

// 扫描地址那一笔的结果的固定英文名（日志用，程序输出用英文）。四档之外的值也要说出来：那是结果码被写坏了。
static PCSTR
RkgDispModeRestoreMstText (ULONG Mst)
{
  switch (Mst) {
    case RKG_DISP_RESTORE_MST_WRITTEN:
      return "written, same cfg_done as the window";
    case RKG_DISP_RESTORE_MST_ALREADY:
      return "already the firmware framebuffer, not written";
    case RKG_DISP_RESTORE_MST_NOFW:
      return "port 0 was not taken over, not written";
    case RKG_DISP_RESTORE_MST_FAILED:
      return "write fell outside the vop2 window";
    case RKG_DISP_RESTORE_MST_NOTDESK:
      return "not written: the desktop record is cluster2, esmart2 is closed and not the desktop window; the scan address "
             "above is cluster2's and the next flip addresses cluster2";
    default:
      return "unknown";
  }
}

// 整组写回落在哪一档（RkgDispModeRestoreBody 的 *Tier）：
//   SNAP：按快照写回（或没有快照、一笔没写）；光标与 Gamma 表按 CommitOk 跟进。
//   KEPT：当前显示器承受不了快照时序，按进写回之前的生效模式重新点亮了；光标图层的寄存器没有被写回，只重开窗口。
//   OFF：没有可重走的模式或重走失败，本口留在待机、生效模式无效；不排重写回，等下一次提交。
#define RKG_DISP_WB_SNAP 0u
#define RKG_DISP_WB_KEPT 1u
#define RKG_DISP_WB_OFF  2u

// 整组写回之后的光标一步，四个写回入口共用：快照一档交给 RkgDispCursorAfterRestore（写回把光标窗口与混合器写成了
// 快照值，按 CommitOk 决定重不重绑）；保持一档写回没有写光标图层的寄存器，非停止设备路径（Kind != RKG_DISP_RESTORE_KIND_STOP）
// 先为待机启动延后的第一个口按需补绑一次，再按当前形状与位置重开窗口（停止设备已解绑光标，即将释放 CursorPa，绝不补绑）；
// 关闭一档关掉窗口（口在待机，窗口留开也不出图），等下一次换模式第 6 步之后重开。
static VOID
RkgDispModeWbCursor (PRKG_DISP Disp, uint32_t Kind, uint32_t Tier, BOOLEAN CommitOk)
{
  if (Tier == RKG_DISP_WB_KEPT) {
    if (RkgDispCalcWbKeptCursorLateBind(Kind) != 0u) {
      RkgDispCursorPort0BindIfNeeded(Disp);
    }
    RkgDispCursorPortOn(Disp, RKG_DISP_PORT0, "port 0 write back (mode kept)");
  } else if (Tier == RKG_DISP_WB_OFF) {
    RkgDispCursorPortOff(Disp, RKG_DISP_PORT0, "port 0 write back (port left off)");
  } else {
    RkgDispCursorAfterRestore(Disp, Kind, CommitOk);
  }
}

// 整组写回之后 Gamma 表的时机事件：快照一档用调用方的事件（Snap）；保持一档重新点亮写了 VP2 的 DSP_CTRL，与换模式成功
// 同一事件；关闭一档本口不出图，按"写回没提交"记重装请求，下一次点亮或换模式再装。
static uint32_t
RkgDispModeWbColorEv (uint32_t Tier, uint32_t Snap)
{
  if (Tier == RKG_DISP_WB_KEPT) {
    return RKG_DISP_GAMMA_EV_MODESET_OK;
  }
  return (Tier == RKG_DISP_WB_OFF) ? RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED : Snap;
}

// 在第 1 笔 CFG_DONE 提交 VP2 时序与接口位、解除 VP2 待机之后，可写映射 HDMI0 并读 CMU_STATUS（0x0B0）。
// PHY0 重走仅打开链路时钟（LINKQP bit5 = 0），IPI（bit1）与视频（VIDQP bit3）两路时钟要等 VP2 输出像素流
// 到达控制器后才打开（开发板实测待机下读数为 0x0000025a，off 位 0x0a）。首次读到 off 位非 0 时照控制器配置守卫
// 轮询至多 100 ms（步进 5 ms）；超时仍关着时置 *OutMapOk = FALSE、写一行 W、解映射并返回 NULL，后续 HDMI0 块 11 项整块跳过。
static volatile ULONG *
RkgDispModeRestoreMapHdmi (PCSTR Tag, PULONG OutCmu, PBOOLEAN OutMapOk)
{
  volatile ULONG *Hdmi;
  ULONG           Cmu;
  ULONG64         Qpc = 0;
  ULONG64         Start100ns;
  ULONG64         Now100ns;
  LARGE_INTEGER   Interval;

  *OutCmu = 0;
  *OutMapOk = TRUE;
  Hdmi = RkgDispModeMapPageEx(RkgDispPortHw[RKG_DISP_PORT0].HdmiPa, RKG_DISP_HDMIQP_HDMI_LEN, PAGE_READWRITE);
  if (Hdmi == NULL) {
    *OutMapOk = FALSE;
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 restore (%s): hdmi0 window map failed at 0x%08llx (len 0x%x); hdmi0 block "
           "not written", Tag, (ULONGLONG)RkgDispPortHw[RKG_DISP_PORT0].HdmiPa, RKG_DISP_HDMIQP_HDMI_LEN);
    return NULL;
  }
  Cmu = RkgDispModeRead32(Hdmi, RKG_DISP_HDMIQP_CMU_STATUS);
  if (RkgDispCalcHdmiQpCmuClocksOn(Cmu) == 0u) {
    Interval.QuadPart = -(LONGLONG)(RKG_DISP_HDMIQP_CMU_WAIT_INTERVAL_MS * 10000u);
    Start100ns = KeQueryInterruptTimePrecise(&Qpc);
    for (;;) {
      Now100ns = KeQueryInterruptTimePrecise(&Qpc);
      if ((Now100ns - Start100ns) / 10000ull >= RKG_DISP_HDMIQP_CMU_WAIT_TIMEOUT_MS) {
        break;
      }
      KeDelayExecutionThread(KernelMode, FALSE, &Interval);
      Cmu = RkgDispModeRead32(Hdmi, RKG_DISP_HDMIQP_CMU_STATUS);
      if (RkgDispCalcHdmiQpCmuClocksOn(Cmu) != 0u) {
        break;
      }
    }
  }
  *OutCmu = Cmu;
  if (RkgDispCalcHdmiQpCmuClocksOn(Cmu) == 0u) {
    *OutMapOk = FALSE;
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 restore (%s): hdmi0 block skipped: cmu_status 0x%08lx has clock off bits "
           "0x%02lx (0 = on); no offset above 0x%03x is written", Tag, Cmu, Cmu & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK,
           RKG_DISP_HDMIQP_CMU_STATUS);
    MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
    return NULL;
  }
  return Hdmi;
}

// 按快照写回第一个口（倒序）的本体。没有有效快照时一个寄存器都不写，返回 TRUE。
// 四个调用者：停止设备经入口 RkgDispRestorePort0（先收掉 10 秒重写回线程、两条线程都已停，不拿锁）；换模式失败
// 在锁外收掉重写回线程后持 Disp->Lock 调；重写回线程与显示器唤醒自己持 Disp->Lock 调。Locked 标明调用方持着
// Disp->Lock：只有持锁的写回路径在写回之后配置第一个口的音频，停止路径不写（调用方不持锁，音频配置要求持锁）。
// PASSIVE；不自己拿锁。PHY0 那一块不逐项写：自快照以来换模式写过 PHY0 时，最先按快照时的像素时钟重走 PHY0 的
// 初始化，没写过就不碰。*CommitOk 给写回那一笔 CFG_DONE 是否已自清（没发提交也算没自清），光标一步据此
// 决定重不重绑。Keep 是进写回之前第一个口的生效模式（NULL = 没有生效模式），换模式失败的调用方在清
// Port0AppliedValid 之前取一份副本：当前显示器承受不了快照时序时，这一档按它重走点亮（见下面 WbWriteTiming 为 0 一支）。
// *Tier 回这次写回落在哪一档（RKG_DISP_WB_*），调用方据此决定光标、Gamma 表与重写回怎样跟进。
// 链路（扰码与显示器的 SCDC）按步骤表 RkgDispCalcPort0WbSteps：写回之后的固件时序不要扰码而本口还在扰码时，关链路
// 排在重走 PHY0 与写回各项之前（恢复之后控制器时钟关着，关不掉）；设链路排在最后。
static BOOLEAN
RkgDispModeRestoreBody (PRKG_DISP Disp, PCSTR Where, PBOOLEAN CommitOk, BOOLEAN Locked, const RKG_DISP_EDID_MODE *Keep,
                        uint32_t KeepStereo, uint32_t *Tier)
{
  PRKG_DISP_PORT0_SNAP Snap;
  RKG_DISP_SNAP_ITEM  Item;
  RKG_DISP_SNAP_DIFF  Diff;
  volatile ULONG     *Hdmi = NULL;
  PCSTR               Tag = (Where != NULL) ? Where : "unknown";
  PCSTR               Relock = "not reached";
  PCSTR               MstText = "not reached";
  PCSTR               WbWhy = "unknown";
  PCSTR               WbDisp = "unknown";
  ULONG               Cmu = 0;
  ULONG               I;
  ULONG               Writes = 0;
  ULONG               Same = 0;
  ULONG               Skipped = 0;
  ULONG               PhyItems = 0;
  ULONG               Commits = 0;
  ULONG               Polls = 0;
  ULONG               Elapsed = 0;
  ULONG               Why = 0;
  ULONG               Bits = 0;
  ULONG               Mst = RKG_DISP_RESTORE_MST_FAILED;
  uint32_t            CurEdidLen = 0;
  uint32_t            CurEdidHash = 0;
  uint32_t            SnapEdidLen = 0;
  uint32_t            SnapEdidHash = 0;
  uint64_t            SnapEdid = 0;
  uint32_t            HasEdid0 = 0;
  uint32_t            LinkMax0 = 0;
  uint32_t            ScdcPresent0 = 0;
  uint32_t            CurClockKhz = 0;
  uint32_t            WbChanged = 0;
  uint32_t            WbWriteTiming = 1;
  uint32_t            WbScramble = 0;
  uint32_t            WbScdcPresent = 0;
  uint32_t            WbPlanOk = 0;
  uint32_t            WbSteps[RKG_DISP_WB_STEP_MAX];
  uint32_t            WbN = 0;
  uint32_t            KeepEnc = RKG_DISP_WIRE_RGB;
  uint32_t            KeepBits = 8u;
  RKG_DISP_LINK_PLAN  WbPlan;
  ULONG64             MstOld = 0;
  uint64_t            Geom;
  BOOLEAN             Ok = TRUE;
  BOOLEAN             Committed = FALSE;
  BOOLEAN             RelockOk = FALSE;

  if (CommitOk != NULL) {
    *CommitOk = FALSE;
  }
  if (Tier != NULL) {
    *Tier = RKG_DISP_WB_SNAP;
  }
  if (Disp == NULL) {
    return TRUE;
  }
  if (Disp->Post.Port0Snap.Valid == 0) {
    return TRUE;                              // 没快照：不写（开关为 0 时 Stop 也不到这里）
  }
  Snap = &Disp->Post.Port0Snap;
  if (Disp->Vop2 == NULL) {
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 restore (%s) skipped: vop2 window is not mapped; no register write", Tag);
    return FALSE;
  }

  // 写回前判两件事——第一个口的显示器换过没有，当前这台显示器能否承受快照的时序。
  // 判定在本体里做一次，三处入口（停止设备、换模式失败、10 秒重写回）共用同一份口径，不是三份各写一遍。
  // 读当前缓存用不记指纹的那份读法：判定这一刻不能把当前缓存记成"取快照时那台"。
  // 此刻缓存是稳的：停止设备先停热插拔线程，换模式失败与 10 秒重写回都在 Disp->Lock 里。
  RkgDispModeLinkInfoRaw(Disp, RKG_DISP_PORT0, &HasEdid0, &LinkMax0, &ScdcPresent0);
  RkgDispModePort0EdidFingerprint(Disp, &CurEdidLen, &CurEdidHash);
  // 冻结的那份（长度 + 指纹）是一个 64 位量，一次原子读出来再拆成两格。
  // 判定口径不动：仍然只用指纹比、长度只进日志。停止设备这一路不持锁（两条线程已停），所以读要用原子读。
  SnapEdid = (uint64_t)InterlockedCompareExchange64(&Disp->Port0.Port0SnapEdid, 0, 0);
  SnapEdidLen = RKG_DISP_EDID_PACK_LEN(SnapEdid);
  SnapEdidHash = RKG_DISP_EDID_PACK_HASH(SnapEdid);
  (VOID)RkgDispCalcPort0WriteBack((uint32_t)Disp->Port0.Port0RelockKhz, SnapEdidHash, CurEdidHash, LinkMax0,
                                  ScdcPresent0, &WbChanged, &WbWriteTiming, &WbScramble, &WbScdcPresent, &WbWhy, &WbDisp);
  // 保持当前模式那一档的链路计划与音频字符率也按真正输出时钟算：Keep 是帧封装时这里是加倍后的时钟。
  CurClockKhz = (Keep != NULL)
                    ? RkgDispCalcFpOutClockKhz((uint32_t)Keep->ClockKhz,
                                               RkgDispModeStereoForSink(Disp, RKG_DISP_PORT0, KeepStereo),
                                               (uint32_t)Keep->Fp3d, (uint32_t)Keep->Interlaced)
                    : 0u;
  if (WbChanged != 0u) {
    // 判为"换过"时写一行 W：两份 EDID 的长度、写回用与当前的像素时钟、选的处置。
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 restore (%s): the display on port 0 changed (%s): snapshot edid %lu byte(s) "
           "0x%08lx, current edid %lu byte(s) 0x%08lx (has edid %lu, link max %lu khz, scdc declared %lu); write-back "
           "clock %lu khz, current pixel clock %lu khz; disposition: %s", Tag, WbWhy, (ULONG)SnapEdidLen,
           SnapEdidHash, (ULONG)CurEdidLen, CurEdidHash, HasEdid0, LinkMax0, ScdcPresent0,
           (ULONG)Disp->Port0.Port0RelockKhz, (ULONG)CurClockKhz, WbDisp);
  }
  // 写回之后那一次链路设置的计划在这里一次算好，末尾的链路设置用同一份。编码与位深在这一刻读：快照一档的计划固定取
  // 8 位 RGB，与读到的值无关；保持固件时序一档只清待机，不改编码记录；保持当前模式一档不用这份计划（点亮序列自己设链路）。
  // 链路的两步做不做、排在恢复的哪一侧由步骤表 RkgDispCalcPort0WbSteps 决定，本体的写法与它一一对应：关链路只可能是
  // 第一步，在下面这里做；恢复是中间一步（三档各一支）；设链路只可能是最后一步，在 LinkSet 标号处做。表的长度上限是
  // RKG_DISP_WB_STEP_MAX，这里按它给 Max，表一定放得下。
  RtlZeroMemory(&WbPlan, sizeof(WbPlan));
  RkgDispModeWireNow(Disp, RKG_DISP_PORT0, &KeepEnc, &KeepBits);
  WbPlanOk = RkgDispCalcPort0WbLinkPlan(WbWriteTiming, (uint32_t)Disp->Port0.Port0RelockKhz, CurClockKhz, KeepBits, KeepEnc,
                                        WbScdcPresent, &WbPlan);
  WbN = RkgDispCalcPort0WbSteps(WbWriteTiming, (Keep != NULL) ? 1u : 0u, WbPlanOk, WbPlan.Scramble,
                                Disp->Link[RKG_DISP_PORT0].State, WbScdcPresent, WbSteps, RKG_DISP_WB_STEP_MAX);
  // 步骤表每次写回都写一行：写回只在停止设备、换模式失败与 10 秒重写回时发生，不是高频路径；开发板按这一行核对
  // 链路两步与恢复的实际次序，以及给出这张表的几项入参。表最多 RKG_DISP_WB_STEP_MAX（3）步，不足的位置写 "-"。
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): write-back steps %lu: [%s] [%s] [%s] (write timing %lu, "
         "applied mode %lu, link plan ok %lu scramble %lu, scrambler state %s, scdc declared %lu)", Tag, (ULONG)WbN,
         (WbN > 0u) ? RkgDispCalcPort0WbStepName(WbSteps[0]) : "-",
         (WbN > 1u) ? RkgDispCalcPort0WbStepName(WbSteps[1]) : "-",
         (WbN > 2u) ? RkgDispCalcPort0WbStepName(WbSteps[2]) : "-", (ULONG)WbWriteTiming,
         (ULONG)((Keep != NULL) ? 1u : 0u), (ULONG)WbPlanOk, (ULONG)WbPlan.Scramble,
         RkgDispCalcLinkStateName(Disp->Link[RKG_DISP_PORT0].State), (ULONG)WbScdcPresent);
  if (WbN != 0u && WbSteps[0] == RKG_DISP_WB_STEP_LINK_OFF) {
    // 写回之后出的固件时序不要扰码，而本口还在扰码：趁控制器三路时钟还开着（VP2 仍按本驱动的模式出图）先关源端扰码、
    // 清显示器的 SCDC 0x20，状态记"关"。恢复之后 VP2 回到固件的状态，ipi 与 vidqp 两路时钟关着（开发板实测 cmu_status
    // 0x25a），那时再关会被时钟守卫拒绝，显示器留在"扰码开、1/40"，收不下固件的信号。不置 avmute：写回不恢复控制器
    // 的寄存器（时钟关着，hdmi0 块整块跳过），置上的 avmute 会一直留给固件。时钟守卫不放宽：这一步本身时钟已关
    // （例如换模式在第 1、2 步失败、VP2 已进待机）时照常按失败写 E 行。
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): link off first: scrambler state %s, the write-back timing "
           "%lu khz (char rate %lu khz) needs no scrambling; the scrambler is turned off and the sink scdc cleared "
           "before vp2 and phy0 are restored (scdc declared %lu)", Tag,
           RkgDispCalcLinkStateName(Disp->Link[RKG_DISP_PORT0].State), (ULONG)WbPlan.PixelKhz,
           (ULONG)WbPlan.CharRateKhz, (ULONG)WbScdcPresent);
    (VOID)RkgDispHdmiQpLinkOff(Disp, RKG_DISP_PORT0, WbScdcPresent);
  }
  if (WbWriteTiming == 0u) {
    // 当前这台显示器承受不了快照的时序，那一份时序不写回：不重走 PHY0（重走时钟不用）、项表一项不写（VP2 时序、窗口、
    // 接口位都是快照的那一份）。保持进写回之前的生效模式 Keep：按它重走一次"关 VP → 点亮"（RkgDispModeVpOff →
    // RkgDispModeProgram，与换模式第 1～5 步同一份序列），点亮序列自带 PHY0 锁相环、VP2 时序、控制器、链路、lane、
    // 清 avmute 与音频，硬件实际出的就是 Keep 这一组；再把扫描地址交回固件帧缓冲，这一笔 CFG_DONE 与窗口一起提交
    //（只在桌面记录是 ESMART2 时写：记录是 CLUSTER2 时 ESMART2 关着、不是桌面窗口，见 RkgDispModeRestoreCommit）。
    // 窗口记录与待写描述都不动：这一档没有把窗口写回快照。快照没有写回，CommitOk 返回 FALSE。
    // 没有生效模式可重走，或重走失败时，本口保持关闭：VP2 进待机、生效模式记为无效，写一行 E，等下一次提交重新
    // 点亮；不排重写回（*Tier 回 OFF）。例外：没有生效模式且自快照以来 PHY0 没被写过时，硬件仍是固件点亮的那一组时序，
    // 只清待机、交回扫描地址。停止设备一路调用方不持锁（两条线程已停），重走期间在这里持 Disp->Lock（点亮序列的要求）。
    PCSTR   KeepWhy = NULL;
    BOOLEAN Lit = FALSE;
    BOOLEAN WasOff = RkgDispPort0NotScanning(Disp);

    if (Keep != NULL) {
      if (!Locked) {
        RkgLockAcquire(&Disp->Lock);
      }
      RkgDispModeVpOff(Disp, RKG_DISP_PORT0, TRUE);
      Lit = RkgDispModeProgram(Disp, RKG_DISP_PORT0, Keep, KeepStereo, FALSE, 0u, NULL, &KeepWhy);
      if (Lit) {
        Disp->Port0.Port0Applied = *Keep;
        Disp->Port0.Port0AppliedValid = 1;
      } else {
        RkgDispModeVpOff(Disp, RKG_DISP_PORT0, TRUE);
      }
      if (!Locked) {
        RkgLockRelease(&Disp->Lock);
      }
    } else if (Disp->Port0.Port0PhyTouched == 0u) {
      (VOID)RkgDispVpWake(Disp, RKG_DISP_PORT0);
      Lit = TRUE;
    } else {
      KeepWhy = "no applied mode before the write back and phy0 is not as in the snapshot";
    }
    RkgDispPort0OutSet(Disp, Lit ? 0 : 1, Lit ? 0 : 1);
    if (!Lit) {
      Disp->Port0.Port0AppliedValid = 0;
      if (Tier != NULL) {
        *Tier = RKG_DISP_WB_OFF;
      }
      // 当写回之前端口 0 已处于主动关停或关输出态（例如上电失败关输出后拔线停机）时，跳过超上限快照写回并保持关断属预期安全处置，
      // 记 W；仅在端口原本在出图而快照写回与恢复原模式均失败时记 E。
      GpuLog(WasOff ? 'W' : 'E',
             RKG_DISP_LOG_MODE " port 0 restore (%s): the snapshot timing is not written back (%s) and the mode in "
             "effect before the write back %s%ux%u clk %u khz could not be lit again (%s); port 0 stays off (vp2 in "
             "standby, no applied mode), no retry; the next commit lights it", Tag, WbDisp,
             (Keep != NULL) ? "" : "(none) ", (Keep != NULL) ? (ULONG)Keep->HDisplay : 0u,
             (Keep != NULL) ? (ULONG)Keep->VDisplay : 0u, (Keep != NULL) ? (ULONG)Keep->ClockKhz : 0u,
             (KeepWhy != NULL) ? KeepWhy : "unknown step");
      return FALSE;
    }
    if (Tier != NULL && Keep != NULL) {
      *Tier = RKG_DISP_WB_KEPT;
    }
    RkgDispModeWbBegin(Disp);
    Committed = RkgDispModeRestoreCommit(Disp, TRUE, &MstOld, &Mst, &Polls, &Elapsed);
    RkgDispModeWbEnd(Disp);
    if (!Committed || (Mst == RKG_DISP_RESTORE_MST_FAILED)) {
      Ok = FALSE;
    }
    if (!Committed && Keep == NULL) {
      RkgDispPort0OutSet(Disp, RKG_DISP_PORT0_KEEP, 1);
    }
    MstText = RkgDispModeRestoreMstText(Mst);
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): the snapshot timing is not written back (%s); %s%ux%u clk %u "
           "khz, the scan address %016llx -> firmware framebuffer %016llx: %s; no snapshot item written, window "
           "unchanged", Tag, WbDisp, (Keep != NULL) ? "the mode in effect before the write back is lit again at "
           : "phy0 untouched since the snapshot, the firmware timing is kept at ", (Keep != NULL) ? (ULONG)Keep->HDisplay
           : 0u, (Keep != NULL) ? (ULONG)Keep->VDisplay : 0u, (Keep != NULL) ? (ULONG)Keep->ClockKhz : 0u,
           (ULONGLONG)MstOld, (ULONGLONG)Disp->Post.FwScanPa, MstText);
    GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_MODE " port 0 restore (%s) %s: cfg_done %s after %lu poll(s) %lu ms", Tag,
           Ok ? "done" : "incomplete", Committed ? "self cleared" : "NOT self cleared (port may be in standby)", Polls,
           Elapsed);
    // 重走的点亮序列已按 Keep 设过链路与音频。只有固件时序保持不动的例外一支还要按当前时序设链路。
    if (Keep != NULL) {
      return Ok;
    }
    goto LinkSet;
  }

  RkgDispPort0OutSet(Disp, 0, RKG_DISP_PORT0_KEEP);
  // PHY0 先于其余各项处理，这是"写回顺序与写入相反"的例外：点亮时 PHY0 本来就是第 1 步；换模式第 1 步或
  // 第 4 步失败时三个复位又被置上，VP2 没有像素时钟，先重走 PHY0，后面的写入与 CFG_DONE 才有时钟，hdmi0 块也不会因
  // CMU_STATUS 显示时钟关着而被跳过。12 项不逐项写（lane 复位不在快照里，锁相环也不能原地改）；自快照以来换模式没写过
  // PHY0 就不碰它。重走失败（E 行由 RkgDispHdptxPhyRelock 写）时照写剩下的各项，结果记为不完整。
  // PHY0 不在这里映射：由 RkgDispHdptxPhyRelock 自己映射、写、解映射。
  if (RkgDispCalcSnapRestoreRelock(Disp->Port0.Port0PhyTouched) == 0u) {
    Relock = "skipped (untouched since the snapshot)";
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): phy0 untouched since the snapshot, not re-initialized", Tag);
  } else if (Disp->Port0.Port0RelockKhz == 0) {
    // 重走时钟为 0 时换模式在第 0 步就被拒，到不了第 1 步，这里正常走不到；留着防御。与换模式的拒绝同一原因、同一计数。
    Relock = "skipped (no relock clock)";
    Ok = FALSE;
    if (RkgDispCalcPort0NoClock(0u, &Disp->Port0.Port0NoClock) == 1u) {
      GpuLog('E', RKG_DISP_LOG_MODE " port 0 restore (%s): phy0 not re-initialized: relock clock 0 khz (%s, %s); "
             "phy0 left as it is (this reason is logged once, later ones are counted)", Tag,
             RkgDispCalcPort0SnapPhyName(Disp->Port0.Port0SnapPhy),
             (Disp->Port0.Port0SnapPhyWhy != NULL) ? Disp->Port0.Port0SnapPhyWhy : "unknown");
    }
  } else {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): phy0 relock clock %lu khz from %s", Tag,
           Disp->Port0.Port0RelockKhz, RkgDispModeSnapClockSrcName(Disp->Port0.Port0SnapPhy));
    RelockOk = RkgDispHdptxPhyRelock(Disp, RKG_DISP_PORT0, (uint32_t)Disp->Port0.Port0RelockKhz, Tag);
    Relock = RelockOk ? "ok" : "FAILED";
    if (!RelockOk) {
      Ok = FALSE;
    }
  }
  Disp->Port0.Port0PhyTouched = RkgDispCalcPort0PhyTouchedNext(Disp->Port0.Port0PhyTouched, 0u, RelockOk ? 1u : 0u);

  // 写回的 VOP2 各项从这里起排进写组，在每段影子寄存器的提交点连同 CFG_DONE 经中断同步一笔写完（RkgDispModeCommitPort0）。
  RkgDispModeWbBegin(Disp);
  RkgDispCalcSnapDiffInit(&Diff);
  // 线路格式与层序的生效端口：第一个口的快照不含共享的 OVL_CTRL。写回快照（固件出 RGB）时清本 VP（VP2）的 YUV 合成位；
  // 项表里的两个层序寄存器（OVL_LAYER_SEL、OVL_PORT_SEL 本口的字段）随 OVL_CTRL [31:30] 选定的 VP 的帧同步生效，所以
  // [31:30] 写成 VP2、清 bit28（同 RkgDispVop2OvlApply 的规则 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2297-2299]）。
  // 两处都与现值相同时不写，缺省路径的写回序列不多一笔。这一笔随第 1 笔 CFG_DONE 与 VP2、接口位一起提交。保持当前模式那一档整组
  // 保持，不动它：那时合成与出口仍按当前的编码。
  {
    ULONG OvlCur = 0;
    ULONG OvlNew;

    if (RkgDispModeVop2Read(Disp, RKG_DISP_VOP2_OVL_CTRL, &OvlCur)) {
      OvlNew = RkgDispCalcOvlCtrlLayerSel(OvlCur & ~RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(RKG_DISP_VP2), RKG_DISP_VP2);
      if (OvlNew != OvlCur) {
        (VOID)RkgDispModeWbWrite(Disp, RKG_DISP_VOP2_OVL_CTRL, OvlNew);
        GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): ovl_ctrl 0x%08lx -> 0x%08lx (vp2 yuv bit cleared, "
               "layersel_regdone_sel vp2)", Tag, OvlCur, OvlNew);
      }
    }
  }
  // 按写回顺序走项表的其余五块：GRF → VP2 → 接口位（第 1 笔 CFG_DONE 唤醒 VP2 出时序，再映射 HDMI0 读 CMU_STATUS）→
  // HDMI0 → 窗口块（混合器 → CLUSTER3 → CLUSTER2 → 光标 → ESMART2，先关两个 Cluster、再写 ESMART2 的项，连同 FwScanPa
  // 发第 2 笔 CFG_DONE）→ PHY0（跳过）。每一项读现值再按掩码合入，只改本项覆盖的位。跳过与写失败按原因各写一行
  // （块号、槽号、偏移、掩码、取值、窗口长度），同一原因只写第一次。
  for (I = 0; I < RkgDispCalcSnapItemCount(); I++) {
    if (RkgDispCalcSnapRestoreItem(I, &Item) == 0) {
      break;
    }
    switch (RkgDispModeRestoreItem(Disp, Snap, I, &Item, Hdmi, Tag, &Why, &Bits)) {
    case RKG_DISP_RESTORE_PHY:
      PhyItems++;
      break;
    case RKG_DISP_RESTORE_SAME:
      Same++;                                 // 现值已等于快照值：照样写了一笔，只把这个数另计出来
      Writes++;
      break;
    case RKG_DISP_RESTORE_WRITTEN:
      Writes++;
      RkgDispCalcSnapDiffAdd(&Diff, &Item, (uint32_t)Bits);   // 与快照不同的项：记组、偏移与不同的位，计数行之后列出
      break;
    case RKG_DISP_RESTORE_FAILED:
      Ok = FALSE;
      Skipped++;
      break;
    default:
      Skipped++;
      break;
    }
    // 提交判断放在逐项处理之后，不受上面的跳过影响。
    // 第 1 个提交点（IF 末尾的 DSP_IF_CTRL）：把 OVL_CTRL、VP2 时序/清待机位与接口位一起提交（不写 FwScanPa）并等自清，
    // 使 VP2 解除待机向 hdmi0 输出像素流，再映射 HDMI0 读 CMU_STATUS；
    // 第 2 个提交点（WIN 末尾的 ESMART2 SCL_FACTOR）：把窗口块 43 项与 FwScanPa 放进同一笔 CFG_DONE 提交并等自清。
    if (RkgDispCalcSnapCommitAfter(I) != 0) {
      ULONG   StepPolls = 0;
      ULONG   StepElapsed = 0;
      BOOLEAN StepCommitted;

      if (Item.Block == RKG_DISP_SNAP_BLK_WIN) {
        StepCommitted = RkgDispModeRestoreCommit(Disp, FALSE, &MstOld, &Mst, &StepPolls, &StepElapsed);
        MstText = RkgDispModeRestoreMstText(Mst);
        if (!StepCommitted || Mst == RKG_DISP_RESTORE_MST_FAILED) {
          Ok = FALSE;
        }
      } else {
        BOOLEAN MapOk = TRUE;

        StepCommitted = RkgDispModeCommitPort0(Disp, &StepPolls, &StepElapsed);
        if (!StepCommitted) {
          Ok = FALSE;
        }
        if (Hdmi == NULL) {
          Hdmi = RkgDispModeRestoreMapHdmi(Tag, &Cmu, &MapOk);
          if (!MapOk) {
            Ok = FALSE;
          }
        }
      }
      Commits++;
      Polls += StepPolls;
      Elapsed += StepElapsed;
      Committed = (Commits == 1u) ? StepCommitted : (Committed && StepCommitted);
    }
  }
  RkgDispModeWbEnd(Disp);
  if (Hdmi != NULL) {
    MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
  }
  // 项表把接口位、极性与 VP2 的寄存器（含 DSP_CTRL，待机位随之清掉）写回了固件的值：视频端口一层的记录作废，
  // 下一次换模式按"固件点亮"从进待机开始。同步更新 VP2 扫描状态：当快照 DSP_CTRL 不带待机位且 PHY0 未停在复位中时恢复为 0。
  RkgDispVpForget(Disp, RKG_DISP_PORT0);
  {
    ULONG SnapStandby = (Snap->Vp2Count != 0 &&
                         Snap->Vp2[0].Off == RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[RKG_DISP_PORT0].Vp) &&
                         (Snap->Vp2[0].Val & RKG_DISP_VOP2_VP_STANDBY) != 0)
                            ? 1u
                            : 0u;

    RkgDispPort0OutSet(Disp, RKG_DISP_PORT0_KEEP,
                       (SnapStandby != 0u || Disp->Port0.Port0PhyTouched != 0u || !Committed) ? 1 : 0);
  }
  // 线路格式：项表把 VP2、AVI 与 VO1_GRF CON3 的编码与位深都写回了快照值（固件出 RGB 8 位）。本口实际出的线路格式
  // 的记录随之回到"本驱动没写过"：读的一侧按 RGB 8 位取（RkgDispModeWireNow）。
  Disp->Output.Wire.Port[RKG_DISP_PORT0].Valid = 0;
  Disp->Output.Wire.Port[RKG_DISP_PORT0].Encoding = RKG_DISP_WIRE_RGB;
  Disp->Output.Wire.Port[RKG_DISP_PORT0].Bits = 0;
  // 只有整组 SNAP 写回到达这里：KEPT 分支在前面返回或跳到 LinkSet，它的 RkgDispModeProgram 成功时自己更新输出记账，
  // 不能在这里清。SNAP 写回把 VP/PHY 时序带回快照，快照项也覆盖 PKTSCHED_PKT_EN 的 VSI_TX_EN；最近一次点亮序列留下的
  // 双倍时钟、立体状态与 3D/2D VSI 状态都不再能代表当前硬件。两项输出记账归零，下一次立体提交由 WireSame 强制完整
  // 重编程；音频确保也因输出时钟缺失退回二维安全时钟。逐项写回没有 VSI 读回确认，写回前不是 OFF 时只记 UNKNOWN，
  // 让后续非立体编程补 trailer、关停再清一次，不把不确定的硬件说成确定没发。
  Disp->Output.PortAppliedStereo[RKG_DISP_PORT0] = 0;
  Disp->Output.PortOutClockKhz[RKG_DISP_PORT0] = 0;
  if (Disp->InfoFrame.VsiState[RKG_DISP_PORT0] != RKG_DISP_VSI_STATE_OFF) {
    Disp->InfoFrame.VsiState[RKG_DISP_PORT0] = RKG_DISP_VSI_STATE_UNKNOWN;
    Disp->InfoFrame.VsiRepeat[RKG_DISP_PORT0] = 0;
  }
  // 窗口与图层开关已按快照写回（ESMART2 的 REGION0_CTRL 在项表里），地址是 FwScanPa：描述改为快照的窗口 1:1，
  // 翻页从此按它判送来的缓冲配不配（配不上时窗口留在固件帧缓冲上）。快照里两项没取到时窗口没写回，记录不动。
  Geom = RkgDispModeSnapGeom(Snap);
  RkgDispPort0DeskWant(Disp, NULL,
                       (Geom != 0u) ? Geom : (ULONG64)InterlockedCompareExchange64(&Disp->Port0.Port0Win, 0, 0), Where);
  if (Geom != 0u) {
    InterlockedExchange(&Disp->Desk.DeskState[RKG_DISP_PORT0],
                        RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888));
  }
  // 快照的项把 ESMART2 开回、两个 Cluster 关掉（同一笔提交），桌面记录还指着 CLUSTER2 时把它搬回
  // ESMART2——翻页的写点与中断读回从此按 ESMART2 的 0x1C14，与硬件一致。反向换窗（桌面窗口换回 ESMART2）只挂在停设备的两步，
  // 失败写回、10 秒重写回与唤醒写回走这里。快照没取到 ESMART2 的几何时不搬：窗口没有写回，硬件可能还在 CLUSTER2。
  if (Geom != 0u &&
      (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT0], 0, 0) ==
          RKG_DISP_WIN_CLUSTER2) {
    InterlockedExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT0], (LONG)RKG_DISP_WIN_ESMART2);
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): the desktop record moves back to esmart2 (was cluster2); the "
           "snapshot items turned esmart2 on and both clusters off with the firmware scan address in one cfg_done", Tag);
  }

  // 值行、ESMART2 一行、计数一行（理由同快照）。值行的顺序与快照那一行相同，都是项表的正向顺序；写回的先后是它的
  // 倒序。PHY0 不再列 12 个值（不逐项写），改写重走初始化用的像素时钟与结果；值行最长约 390 字节（Where 是
  // commit-fail、结果是 skipped (untouched since the snapshot) 时），在 GpuLog 一行 494 字节的实参预算之内。
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): phy0 relock %lu khz %s, if 2: %08lx %08lx, vp2 17: %08lx %08lx "
         "%08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx, hdmi 11: %08lx %08lx "
         "%08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx",
         Tag, Disp->Port0.Port0RelockKhz, Relock,
         Snap->DspIfCtrl, Snap->DspIfEn,
         Snap->Vp2[0].Val, Snap->Vp2[1].Val, Snap->Vp2[2].Val, Snap->Vp2[3].Val, Snap->Vp2[4].Val, Snap->Vp2[5].Val,
         Snap->Vp2[6].Val, Snap->Vp2[7].Val, Snap->Vp2[8].Val, Snap->Vp2[9].Val, Snap->Vp2[10].Val, Snap->Vp2[11].Val,
         Snap->Vp2[12].Val, Snap->Vp2[13].Val, Snap->Vp2[14].Val, Snap->Vp2[15].Val, Snap->Vp2[16].Val,
         Snap->Hdmi[0].Val, Snap->Hdmi[1].Val, Snap->Hdmi[2].Val, Snap->Hdmi[3].Val, Snap->Hdmi[4].Val,
         Snap->Hdmi[5].Val, Snap->Hdmi[6].Val, Snap->Hdmi[7].Val, Snap->Hdmi[8].Val, Snap->Hdmi[9].Val,
         Snap->Hdmi[10].Val);
  // ESMART2 的 9 个值另起一行（同快照），顺序同快照的 esmart2 那一行。
  // 同一行接着写光标图层的 6 个值（esmart3 6，顺序同快照那一行）；写回时先写 Cluster 与混合器（下一行），
  // 再写这 6 项，ESMART2 紧随其后。
  // 同一行最后写扫描地址这一笔：写前读回、固件帧缓冲的地址、结果。行长约 330 字节，在预算之内。
  if (Commits != 0) {
    MstText = RkgDispModeRestoreMstText(Mst);
  }
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): esmart2 9: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx, "
         "esmart3 6: %08lx %08lx %08lx %08lx %08lx %08lx, scan address %016llx -> firmware framebuffer %016llx: %s", Tag,
         Snap->Win[0].Val, Snap->Win[1].Val, Snap->Win[2].Val, Snap->Win[3].Val, Snap->Win[4].Val, Snap->Win[5].Val,
         Snap->Win[6].Val, Snap->Win[7].Val, Snap->Win[8].Val, Snap->Win[9].Val, Snap->Win[10].Val, Snap->Win[11].Val,
         Snap->Win[12].Val, Snap->Win[13].Val, Snap->Win[14].Val, (ULONGLONG)MstOld, (ULONGLONG)Disp->Post.FwScanPa, MstText);
  // Cluster 与混合器的新项的值再起一行，顺序同快照的那一行；写回按它的倒序走——先关两个 Cluster
  // （CTRL0 的使能位与 CLUSTER_CTRL 的使能位都回快照值），再写 ESMART2 的 9 项，同一笔 CFG_DONE 提交。
  // 行长约 350 字节，在预算之内。
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): cluster2 10: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx, "
         "cluster3 10: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx, mixer4 4: %08lx %08lx %08lx %08lx, "
         "mixer5 4: %08lx %08lx %08lx %08lx", Tag,
         Snap->Win[15].Val, Snap->Win[16].Val, Snap->Win[17].Val, Snap->Win[18].Val, Snap->Win[19].Val,
         Snap->Win[20].Val, Snap->Win[21].Val, Snap->Win[22].Val, Snap->Win[23].Val, Snap->Win[24].Val,
         Snap->Win[25].Val, Snap->Win[26].Val, Snap->Win[27].Val, Snap->Win[28].Val, Snap->Win[29].Val,
         Snap->Win[30].Val, Snap->Win[31].Val, Snap->Win[32].Val, Snap->Win[33].Val, Snap->Win[34].Val,
         Snap->Win[35].Val, Snap->Win[36].Val, Snap->Win[37].Val, Snap->Win[38].Val,
         Snap->Win[39].Val, Snap->Win[40].Val, Snap->Win[41].Val, Snap->Win[42].Val);
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 restore (%s): %lu written, %lu already equal, %lu skipped, %lu commit(s), "
         "%lu phy0 item(s) not written one by one (phy0 %s), %lu no-clock refusal(s)", Tag, Writes, Same, Skipped,
         Commits, PhyItems, RelockOk ? "re-initialized" : "not re-initialized", (ULONG)Disp->Port0.Port0NoClock);
  RkgDispModeRestoreDiffLog(Tag, &Diff, Writes);
  GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_MODE " port 0 restore (%s) %s: cfg_done %s after %lu poll(s) %lu ms, cmu_status "
         "0x%08lx, phy0 relock %s", Tag, Ok ? "done" : "incomplete",
         Committed ? "self cleared" : "NOT self cleared (port may be in standby)", Polls, Elapsed, Cmu, Relock);
  // 整组写回之后按这一次实际出的那组时钟、位深与编码设一次链路（扰码与显示器 SCDC）：写回快照时序那一档取重走时钟
  // （Port0RelockKhz：DARK / FOREIGN 时是 VP2 时序的时钟，与 PHY0 与 VP2 这一组自洽）与 8 位 RGB；固件时序保持不动的
  // 那一支取当前时钟（没有生效模式时为 0，这时不设链路）与本口实际出的编码、位深。
  // 两支都经同一个纯函数 RkgDispCalcPort0WbLinkPlan（内部是 RkgDispCalcLinkPlanWire），写回判定只决定用哪一组与 SCDC 声明：当前显示器的
  // EDID 没声明 SCDC 时不开扰码、显示器的 SCDC 一个偏移都不访问。这时 lane 已在出图，SCDC 写在出图期间做，与守护重写
  // 同一口径。扰码的初值只能从这组取值与写回结果推出，绝不读 0x960（只写不读）。扰码状态"关"且不需要扰码时链路设置
  // 判为零写入：写回之前已关了链路的那一档走的就是这一支，不再碰控制器。LinkSet 失败只由它自己按"同一原因每口只写
  // 第一次"记一行，不改写回本体的成败结论。计划与步骤表在本体开头已算好（WbPlan、WbSteps）。
LinkSet:
  {
    if (WbN != 0u && WbSteps[WbN - 1u] == RKG_DISP_WB_STEP_LINK_SET) {
      (VOID)RkgDispHdmiQpLinkSet(Disp, RKG_DISP_PORT0, &WbPlan, WbScdcPresent, NULL);
    }
    // 写回按快照恢复了 PKTSCHED_PKT_EN（快照里音频包是关的），这里按写回后的模式重新配置音频包。只有持锁的写回
    // 路径做：停止设备经 RkgDispRestorePort0 写回时不持 Disp->Lock，按设计也不必关音频（链路关闭后音频包随之停止），
    // 那一点只写一行原因。判据在 RkgDispAudioPort0Need（停止设备不写、持锁的写回一律配置）。字符率取上面同一份链路
    // 计划；为 0 时音频配置按"没有链路"跳过并写原因。
    (VOID)RkgDispAudioPort0Ensure(Disp, Locked ? RKG_DISP_AUDIO_AT_WRITE_BACK : RKG_DISP_AUDIO_AT_STOP,
                                  WbPlan.CharRateKhz);
  }
  if (CommitOk != NULL) {
    // 快照的时序没有写回的那一档，CommitOk 返回 FALSE：调用方据此不重绑光标、不同步 AVI 范围
    // （那两项都按快照的那一份来，这一档快照没有写回）。
    *CommitOk = (WbWriteTiming != 0u) ? Committed : FALSE;
  }
  return Ok;
}

// 按快照写回第一个口。FirstPortModeset = 1 时 RkgDispStop 总调一次（没改过模式也写同值；PHY0 只在换模式写过时重走）。
// 换模式失败与 10 秒重写回不经这里：它们持 Disp->Lock 直接调本体。
// 先收掉 10 秒重写回线程：它会写同一批寄存器。放在快照有效性之前，快照无效时线程也可能已经排上。
// 没等到线程退出就一笔不写（E 行由 RkgDispPort0RetryStop 写）。PASSIVE；调用方不得持 Disp->Lock。
// 停止设备先撤回光标、再到这里整组写回，写回之后不重绑光标（光标一步按 STOP 什么都不做）。
_Use_decl_annotations_
BOOLEAN
RkgDispRestorePort0 (PRKG_DISP Disp, PCSTR Where)
{
  RKG_DISP_EDID_MODE Keep;
  BOOLEAN            Ok;
  BOOLEAN            CommitOk = FALSE;
  uint32_t           Tier = RKG_DISP_WB_SNAP;

  if (Disp == NULL) {
    return TRUE;
  }
  if (!RkgDispPort0RetryStop(Disp, Where)) {
    return FALSE;
  }
  // 停止设备的写回在交还固件前停掉第一个口的厂商信息帧。这个入口的调用方不持锁；收尾只在进过立体时写，
  // 普通停止不多一笔控制器访问。
  RkgLockAcquire(&Disp->Lock);
  (VOID)RkgDispModeVsiShutdown(Disp, RKG_DISP_PORT0, "device stop");
  RkgLockRelease(&Disp->Lock);
  // 停止设备交还固件前，若目标 0 的 EDID 缓存为空（例如上电失败关输出已清空缓存，而物理显示器仍插在口上），
  // 先经统一入口补读一次 EDID（关断态下对 PHY0 临时锁相读取并恢复复位），使写回判定获得真实接收端链路上限与 SCDC 声明。
  if (Where != NULL && strcmp(Where, "stop") == 0 &&
      RkgDispCalcRestoreStopReadEdid(Disp->FirstPortModeset, Disp->Post.Port0Snap.Valid,
                                     Disp->Tgt[RKG_DISP_PORT0].EdidValid) != 0u) {
    uint32_t EdidPlan = RKG_DISP_P0EDID_REFUSE;
    PCSTR    EdidWhy = NULL;
    NTSTATUS EdidSt = RkgDispPort0EdidRead(Disp, &EdidPlan, &EdidWhy);

    // 没有接收端（NO_SINK）是预期情况，按没有 EDID 往下判写回，记 I；读了而失败或被拒仍记 W。
    GpuLog((NT_SUCCESS(EdidSt) || EdidPlan == RKG_DISP_P0EDID_NO_SINK) ? 'I' : 'W',
           RKG_DISP_LOG_MODE " port 0 restore (stop): edid cache was empty, re-read before write back (%s): "
           "status 0x%08x, edid %lu byte(s) valid %lu%s%s", RkgDispCalcPort0EdidPlanName(EdidPlan),
           (ULONG)EdidSt, (ULONG)Disp->Tgt[RKG_DISP_PORT0].EdidLen, (ULONG)Disp->Tgt[RKG_DISP_PORT0].EdidValid,
           (EdidWhy != NULL) ? ", reason: " : "", (EdidWhy != NULL) ? EdidWhy : "");
  }
  Keep = Disp->Port0.Port0Applied;
  Ok = RkgDispModeRestoreBody(Disp, Where, &CommitOk, FALSE, (Disp->Port0.Port0AppliedValid != 0) ? &Keep : NULL,
                              (uint32_t)Disp->Output.PortAppliedStereo[RKG_DISP_PORT0], &Tier);
  RkgDispModeWbCursor(Disp, RKG_DISP_RESTORE_KIND_STOP, Tier, CommitOk);
  return Ok;
}

// ---- 第一个口的换模式（FirstPortModeset = 1 时才走） --------------------------------------------------------
// 第 0 步只读：模式可用性（RkgDispModeUsable，与第二个口同一入口）、快照时钟、新窗口几何、一次性准备的只读核对。
// 第 1～5 步：先进待机并等 DSP_HOLD_VALID，再走两个口共用的点亮序列 RkgDispModeProgram（PHY0 锁相环 → VP2 时序与
// 提交、清待机 → hdmi0 控制器 → 链路 → PHY0 lane → 清 avmute → 音频与 DRM 信息帧）。
// 第 6 步：当前桌面窗口按本次提交的主表面几何重写，再发一笔 CFG_DONE。扫描地址只给够新窗口的缓冲，不够时扫固件帧缓冲。
// 与第二个口不同的三点：一次性准备（GRF 复用、HPD 通路、GRANT_SEL、TX_ON）只读核对、不写，核对在第 1 步之前，
// 不通过时一笔不写（固件给第一个口做好了，GPIO4 归 Windows 的 GPIO 驱动）；CRU 的 dclk 源由固件指向 PHY0，不写；
// 失败不重做 1080p60，直接按快照写回固件时序并排一次 10 秒后的重写回。快照时钟为 0 时也在第 0 步拒绝、一笔不写：
// 失败后要按它重走 PHY0。
// 校验通过后、拿锁之前先取消并等上一次失败排上的重写回线程，等不到就拒绝、一笔不写。
// PASSIVE；调用方可以持 Disp->Lock（KMUTEX 可重入，显示器唤醒在锁里调），拿锁之后一直持到六步做完或失败。
// *Why 给静态原因串。
#define RKG_DISP_PORT0_RETRY_MS      10000u   // 写回之后等垂直同步的时间
#define RKG_DISP_PORT0_RETRY_JOIN_MS 5000u    // 取消后线程不再等锁，最多做完手上那次写回再退出

// 10 秒重写回的线程本体。Context = Disp。等 Port0RetryCancel（相对超时 10 秒）：
//   * 事件被置位 = 停止设备或另有写回要接手：直接退出，不碰硬件。
//   * 超时且 VsyncCount 涨了 = 第一个口还在出画面：只记日志。
//   * 超时且 VsyncCount 没涨、垂直同步中断开着 = 写回没救回来：在 Disp->Lock 里再按快照写回一次。
//   * 超时且 VsyncCount 没涨、垂直同步中断被屏蔽（系统关着 CRTC_VSYNC，IrqEnable 镜像里没有 FS_FIELD）：计数由
//     中断服务例程累加，屏蔽时不涨，不能据此判没有出帧。改看 VP2 的 INT_RAW（不受 INT_EN 影响的锁存位）：清掉
//     FS_FIELD 一位，再等 RKG_DISP_P0RETRY_PROBE_MS，读回置位就是这段时间里有帧开始，只记日志；仍为 0 才再写回。
//     清这一位只在中断被屏蔽时做：这时中断服务例程不处理它，清掉不会抹掉待处理的事件；观察期间系统恰好打开
//     CRTC_VSYNC 时，中断服务例程会清 INT_RAW 并累加计数，所以判定先看计数（RkgDispCalcPort0RetryProbe）。
//     INT_RAW 在屏蔽时不置位的硬件上，这一步读到 0，结果与只看计数相同（再写回一次）。
// 这条线程只在换模式失败后排一次；退出路径没有驱动设下的定时器对象（相对超时不是 KTIMER）。
// 等锁时同时等取消事件，取消先到就不拿锁直接走，因此取消方等线程退出时不会卡在这把锁上；
// 拿到锁后再看一次事件，已取消就放锁走。线程不改 Port0RetryThread（归取消方回收）。
_Function_class_(KSTART_ROUTINE)
static VOID
RkgDispModePort0RetryThread (PVOID Context)
{
  PRKG_DISP     Disp = (PRKG_DISP)Context;
  PVOID         Objs[2];
  LARGE_INTEGER Interval;
  NTSTATUS      Wait;
  ULONG64       Before;
  ULONG64       After;
  ULONG         Mirror = 0;
  ULONG         Raw = 0;
  ULONG         Vp;
  uint32_t      Verdict = RKG_DISP_P0RETRY_ALIVE_VSYNC;
  BOOLEAN       Probed = FALSE;
  BOOLEAN       CommitOk = FALSE;
  uint32_t      Tier = RKG_DISP_WB_SNAP;
  RKG_DISP_EDID_MODE Keep;

  if (Disp == NULL) {
    PsTerminateSystemThread(STATUS_SUCCESS);
    return;
  }
  Before = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Irq.VsyncCount, 0, 0);
  Interval.QuadPart = -(LONGLONG)RKG_DISP_PORT0_RETRY_MS * 10000ll;
  Wait = KeWaitForSingleObject(&Disp->Port0.Port0RetryCancel, Executive, KernelMode, FALSE, &Interval);
  After = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Irq.VsyncCount, 0, 0);
  if (Wait == STATUS_TIMEOUT) {
    Mirror = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IrqEnable, 0, 0);
    Verdict = RkgDispCalcPort0RetryFirst(After - Before, Mirror);
    if (Verdict == RKG_DISP_P0RETRY_PROBE) {
      // 垂直同步中断被屏蔽：计数来源不可用，改看 INT_RAW（说明见本函数上面的注释）。等待仍挂在取消事件上。
      Vp = RkgDispPortHw[RKG_DISP_PORT0].Vp;
      Probed = TRUE;
      (VOID)RkgDispModeVop2Write(Disp, RKG_DISP_VOP2_VP_INT_CLR(Vp), RKG_DISP_VOP2_INT_CLEAR(RKG_DISP_VOP2_INT_FS_FIELD));
      Interval.QuadPart = -(LONGLONG)RKG_DISP_P0RETRY_PROBE_MS * 10000ll;
      Wait = KeWaitForSingleObject(&Disp->Port0.Port0RetryCancel, Executive, KernelMode, FALSE, &Interval);
      After = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Irq.VsyncCount, 0, 0);
      (VOID)RkgDispModeVop2Read(Disp, RKG_DISP_VOP2_VP_INT_RAW(Vp), &Raw);
      Verdict = RkgDispCalcPort0RetryProbe(After - Before, Raw);
    }
  }
  if (Wait != STATUS_TIMEOUT) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 retry: cancelled after %llu vsync(s), no second write back",
           (ULONGLONG)(After - Before));
  } else if (Verdict == RKG_DISP_P0RETRY_ALIVE_VSYNC) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 retry: %llu vsync(s) in the %lu ms after the write back (%llu -> %llu), "
           "no second write back", (ULONGLONG)(After - Before), (ULONG)RKG_DISP_PORT0_RETRY_MS, (ULONGLONG)Before,
           (ULONGLONG)After);
  } else if (Verdict == RKG_DISP_P0RETRY_ALIVE_RAW) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 retry: the vsync count stays %llu because the vsync interrupt is masked "
           "(IrqEnable 0x%02x has no FS_FIELD: CRTC_VSYNC is off); vp2 int_raw 0x%08x has FS_FIELD set %lu ms after "
           "clearing it: frames are going out, no second write back", (ULONGLONG)Before, Mirror, Raw,
           (ULONG)RKG_DISP_P0RETRY_PROBE_MS);
  } else {
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 retry: no vsync in the %lu ms after the write back (count stays %llu), "
           "writing the snapshot back again (IrqEnable 0x%02x: %s, vp2 int_raw 0x%08x)", (ULONG)RKG_DISP_PORT0_RETRY_MS,
           (ULONGLONG)Before, Mirror,
           Probed ? "the vsync interrupt is masked, FS_FIELD stayed clear in int_raw for the probe window"
                  : "the vsync interrupt is enabled, int_raw not probed", Raw);
    Objs[0] = &Disp->Port0.Port0RetryCancel;        // 下标 0：两者同时就绪时 WaitAny 取下标小的，取消优先
    Objs[1] = &Disp->Lock;                    // 下标 1：KMUTEX，满足时本线程成为拥有者
    Wait = KeWaitForMultipleObjects(2, Objs, WaitAny, Executive, KernelMode, FALSE, NULL, NULL);
    if (Wait != STATUS_WAIT_1) {
      GpuLog('I', RKG_DISP_LOG_MODE " port 0 retry: cancelled while waiting for the display lock (wait 0x%08x), no "
             "second write back", (ULONG)Wait);
    } else if (KeReadStateEvent(&Disp->Port0.Port0RetryCancel) != 0) {
      RkgLockRelease(&Disp->Lock);
      GpuLog('I', RKG_DISP_LOG_MODE " port 0 retry: cancelled right after taking the display lock, no second write "
             "back");
    } else {
      Keep = Disp->Port0.Port0Applied;
      (VOID)RkgDispModeRestoreBody(Disp, "retry", &CommitOk, TRUE, (Disp->Port0.Port0AppliedValid != 0) ? &Keep : NULL,
                                   (uint32_t)Disp->Output.PortAppliedStereo[RKG_DISP_PORT0], &Tier);
      // 写回把光标窗口关了。光标绑着、写回那一笔 CFG_DONE 已自清时，在同一把锁里按绑定写表重写、另发一笔；
      // 没自清（这里正是 10 秒没有垂直同步的情形，多半如此）就不重绑、记为没绑，免得持锁再等几笔不会自清的提交。
      // 保持一档只重开窗口，关闭一档关窗口（RkgDispModeWbCursor）。
      RkgDispModeWbCursor(Disp, RKG_DISP_RESTORE_KIND_RETRY, Tier, CommitOk);
      if (CommitOk) {
        // 写回把 AVI 的 Q 也带回快照值，先把压缩标志同步到快照，再让事件按它重装表。10 秒重写回按快照重写了 DSP_CTRL，
        // 与光标同一步把在用的表装回去。
        RkgDispModeSyncRangeFromSnap(Disp);
      }
      // 写回那一笔没自清时不写表，由时机层按期望状态记重装请求（延后），下一次点亮或换模式再装。
      (VOID)RkgDispColorEvent(Disp, RkgDispModeWbColorEv(Tier, CommitOk ? RKG_DISP_GAMMA_EV_RESTORE_RETRY
                                                                         : RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED),
                              RKG_DISP_PORT0);
      // 快照一档写回成功（提交位已自清）时项表把 ESMART2 开回、两个 Cluster 关掉，桌面记录回到了 ESMART2，扫的是固件
      // 帧缓冲；开关要桌面在 CLUSTER2 时，主表面是 AFBC 的翻页在 ESMART2 上一直跳过，到下一次提交之前第一个口没有桌面。
      // 这里与提交失败回到提交前模式那一支同样搬回 CLUSTER2，窗口由随后的翻页按主表面整张表打开。本线程与每帧翻页并发，
      // 用在中断同步里换记录的版本。写回没确认、保持或关闭一档时不搬（硬件不是快照的样子）。
      if (Tier == RKG_DISP_WB_SNAP && CommitOk && (Disp->Desk.DeskCluster & RKG_DISP_DESK_CL_VP0) != 0u &&
          (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT0], 0, 0) ==
              RKG_DISP_WIN_ESMART2 &&
          RkgDispPort0DeskToClusterLive(Disp, "retry")) {
        GpuLog('I', RKG_DISP_LOG_MODE " port 0 retry: the record was on esmart2 after the snapshot write back; moved back "
               "to cluster2 (esmart2 and cluster2 closed, cluster2 layer order), the next flip opens cluster2 with the "
               "main surface");
      }
      RkgLockRelease(&Disp->Lock);
    }
  }
  InterlockedExchange(&Disp->Port0.Port0RetryArmed, 0);
  PsTerminateSystemThread(STATUS_SUCCESS);
}

// 取消 10 秒重写回并等线程退出（写回入口与 RkgDispStop 都调它）。调用方不得持 Disp->Lock：线程在锁前与锁后
// 都看取消事件，取消后最多做完手上那一次写回就走。等不到（超时）不当已退出：写 E 行、引用留在 Port0RetryThread，
// 返回 FALSE，调用方不写回，RkgDispDestroy 见它非空不放上下文。PASSIVE。
_Use_decl_annotations_
BOOLEAN
RkgDispPort0RetryStop (PRKG_DISP Disp, PCSTR Where)
{
  PKTHREAD      Thread;
  LARGE_INTEGER Timeout;
  NTSTATUS      Wait;

  if (Disp == NULL || Disp->Port0.Port0RetryThread == NULL) {
    return TRUE;
  }
  Thread = Disp->Port0.Port0RetryThread;
  KeSetEvent(&Disp->Port0.Port0RetryCancel, IO_NO_INCREMENT, FALSE);
  Timeout.QuadPart = -(LONGLONG)RKG_DISP_PORT0_RETRY_JOIN_MS * 10000ll;
  Wait = KeWaitForSingleObject(Thread, Executive, KernelMode, FALSE, &Timeout);
  if (Wait != STATUS_SUCCESS) {
    GpuLog('E', RKG_DISP_LOG_MODE " port 0 retry thread did not exit within %lu ms after cancel (%s): wait status "
           "0x%08x, armed %ld; the thread may still use the context, so the write back is skipped and the context "
           "is not freed", (ULONG)RKG_DISP_PORT0_RETRY_JOIN_MS, (Where != NULL) ? Where : "unknown", (ULONG)Wait,
           Disp->Port0.Port0RetryArmed);
    GpuLogPersistIfOpen();
    return FALSE;
  }
  Disp->Port0.Port0RetryThread = NULL;
  ObDereferenceObject(Thread);
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 retry thread stopped (%s)", (Where != NULL) ? Where : "unknown");
  return TRUE;
}

// 排一次"10 秒内没有垂直同步就再写回一次"。已经排过（线程还在等）时只记一行日志，不再起线程。上一次写回让第一个口
// 留在待机（Port0LeftOff）时不排：写回已经没有可重走的模式，再写一次结果相同。
_Use_decl_annotations_
VOID
RkgDispPort0RetryArm (PRKG_DISP Disp)
{
  OBJECT_ATTRIBUTES Oa;
  HANDLE            Handle = NULL;
  NTSTATUS          Status;

  if (Disp == NULL || Disp->FirstPortModeset == 0) {
    return;
  }
  if (InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0) != 0) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 retry: not armed: port 0 output is off (Port0LeftOff 1); the next commit "
           "lights it");
    return;
  }
  if (InterlockedCompareExchange(&Disp->Port0.Port0RetryArmed, 1, 0) != 0) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 retry: already armed, no second thread");
    return;
  }
  if (Disp->Port0.Port0RetryThread != NULL) {
    InterlockedExchange(&Disp->Port0.Port0RetryArmed, 0);
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 retry: a thread is still running, not arming another");
    return;
  }
  if (Disp->Port0.Port0RetryEventInit == 0) {
    // ExAllocatePool2 只清零：KEVENT 的 WaitListHead 要显式初始化（同 HpdStopEvent）。
    KeInitializeEvent(&Disp->Port0.Port0RetryCancel, NotificationEvent, FALSE);
    Disp->Port0.Port0RetryEventInit = 1;
  }
  KeClearEvent(&Disp->Port0.Port0RetryCancel);
  InitializeObjectAttributes(&Oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
  Status = PsCreateSystemThread(&Handle, THREAD_ALL_ACCESS, &Oa, NULL, NULL, RkgDispModePort0RetryThread, Disp);
  if (!NT_SUCCESS(Status)) {
    InterlockedExchange(&Disp->Port0.Port0RetryArmed, 0);
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 retry: PsCreateSystemThread failed 0x%08x: no second write back",
           (ULONG)Status);
    return;
  }
  Status = ObReferenceObjectByHandle(Handle, SYNCHRONIZE, *PsThreadType, KernelMode, (PVOID *)&Disp->Port0.Port0RetryThread,
                                     NULL);
  if (!NT_SUCCESS(Status)) {
    // 无法获得线程对象就没法在停止时等它：让它立刻结束，并经句柄等它真的退出再走。事件已置位，
    // 线程第一处等待马上返回、不拿锁，所以这次无限等待很快结束。
    Disp->Port0.Port0RetryThread = NULL;
    KeSetEvent(&Disp->Port0.Port0RetryCancel, IO_NO_INCREMENT, FALSE);
    (VOID)ZwWaitForSingleObject(Handle, FALSE, NULL);
    (VOID)ZwClose(Handle);
    InterlockedExchange(&Disp->Port0.Port0RetryArmed, 0);
    GpuLog('E', RKG_DISP_LOG_MODE " port 0 retry: ObReferenceObjectByHandle(thread) failed 0x%08x: the retry is "
           "cancelled", (ULONG)Status);
    return;
  }
  (VOID)ZwClose(Handle);
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 retry: armed, waiting %lu ms for a vsync (vsync count %llu)",
         (ULONG)RKG_DISP_PORT0_RETRY_MS,
         (ULONGLONG)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Irq.VsyncCount, 0, 0));
}

// ---- 进待机之前关第一个口的桌面窗口：按 VP2 出不出帧选做法 ----------------------------------------------------------
// 换模式第 1 步（换模式、唤醒、接上显示器之后的提交都经这里）与关显示器的关图层一步共用。VP2 出不出帧按
// RkgDispCalcPort0VpHalt 判：DSP_CTRL 的待机位（生效读回与软件缓存都带位，RkgDispCalcVpStandby）与 PHY0 的复位
// 记录（Port0PhyTouched、RkgDispHdptxResetsReleased）。PHY0 被本驱动置回复位而 VP2 不在待机时（例如读 EDID 的
// 临时锁相收尾在一个未待机的口上；固件点亮的口读 EDID 已改为直接读，不再走这条），VP2 没有像素时钟，提交关窗口
// 与进待机都等不到，这里按不出帧处理。窗口开没开按关窗口入口写的同一组使能笔逐笔读回生效值。
// 做法按 RkgDispCalcPort0CloseWait：在出帧照旧写关窗口并等提交位（RkgDispVop2Wait 的轮询预算）；不出帧时窗口已关
// 一笔不写，窗口开着只写关窗口的笔、不等，恢复出帧时随下一笔提交生效。调用方据 Halt 决定进待机时等不等
// DSP_HOLD_VALID：只有在出帧时等。
// PhyTouched 由调用方给：换模式要在第 1 步把 Port0PhyTouched 置 1 之前取，取的是进入换模式时 PHY0 的样子（固件
// 点亮、本驱动没写过的 PHY0 按时钟在走算）。读寄存器、写关窗口的笔，PASSIVE，调用方持 Disp->Lock。
typedef struct _RKG_DISP_P0DESK_OFF {
  uint32_t Halt;        // RKG_DISP_P0VP_*
  uint32_t Plan;        // RKG_DISP_P0CLOSE_*
  uint32_t CtrlLive;    // VP2 DSP_CTRL 的生效读回
  uint32_t WinEn;       // 桌面窗口使能位生效读回的并集，0 = 已关
  uint32_t Released;    // 第一个口 PHY 复位是否由本驱动放开着（RkgDispHdptxResetsReleased）
  uint32_t Touched;     // 判定所用的 PhyTouched
  BOOLEAN  Closed;      // 窗口已关或关窗口的笔已写出（WAIT 时还要求提交位自清）
  PCSTR    Why;         // Closed 为 FALSE 时的原因（RkgDispDeskClose 给出）
} RKG_DISP_P0DESK_OFF;

// 没有像素时钟而跳过等待的次数：第一次写一行 I（带全部取值），之后同一原因只写 D 行并计数。
static volatile LONG mPort0NoClockSkips;

static uint32_t
RkgDispModePort0Halt (PRKG_DISP Disp, ULONG PhyTouched, uint32_t *CtrlLive, uint32_t *Released)
{
  ULONG Vp = RkgDispPortHw[RKG_DISP_PORT0].Vp;

  *CtrlLive = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
  *Released = RkgDispHdptxResetsReleased(Disp, RKG_DISP_PORT0) ? 1u : 0u;
  return RkgDispCalcPort0VpHalt(RkgDispCalcVpStandby(*CtrlLive,
                                                     RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp))),
                                (uint32_t)PhyTouched, *Released);
}

static VOID
RkgDispModePort0DeskOff (PRKG_DISP Disp, ULONG PhyTouched, RKG_DISP_P0DESK_OFF *Out)
{
  RKG_DISP_WIN_WRITE EnW[2];
  uint32_t           EnN;
  uint32_t           K;

  RtlZeroMemory(Out, sizeof(*Out));
  Out->Touched = (uint32_t)PhyTouched;
  Out->Halt = RkgDispModePort0Halt(Disp, PhyTouched, &Out->CtrlLive, &Out->Released);
  EnN = RkgDispCalcPort0LayerEnWrite(Disp->Desk.DeskWin[RKG_DISP_PORT0], 0u, EnW, 2u);
  for (K = 0u; K < EnN && K < 2u; K++) {
    Out->WinEn |= RkgDispVop2ReadReg(Disp, EnW[K].Off) & EnW[K].Mask;
  }
  Out->Plan = RkgDispCalcPort0CloseWait((Out->Halt != RKG_DISP_P0VP_RUN) ? 1u : 0u, Out->WinEn);
  if (Out->Plan == RKG_DISP_P0CLOSE_SKIP) {
    Out->Closed = TRUE;
    return;
  }
  Out->Closed = RkgDispDeskClose(Disp, RKG_DISP_PORT0, (Out->Plan == RKG_DISP_P0CLOSE_WAIT) ? TRUE : FALSE, NULL, NULL,
                                 &Out->Why);
}

// 没有像素时钟时跳过两处等待的说明行（Where 是调用处："commit"、"power off"）。同一原因只在第一次写 I。
static VOID
RkgDispModePort0NoClockLog (PRKG_DISP Disp, PCSTR Where, const RKG_DISP_P0DESK_OFF *D)
{
  LONG Nth = InterlockedIncrement(&mPort0NoClockSkips);

  GpuLog((Nth == 1) ? 'I' : 'D', RKG_DISP_LOG_MODE " port 0 %s: %s (phy0 touched %lu, resets released %lu, dsp_ctrl "
         "0x%08x): desktop window %lu %s; no cfg_done wait and no standby hold wait (skip #%ld, logged as I once)",
         Where, RkgDispCalcPort0VpHaltName(D->Halt), (ULONG)D->Touched, (ULONG)D->Released, D->CtrlLive,
         Disp->Desk.DeskWin[RKG_DISP_PORT0], (D->Plan == RKG_DISP_P0CLOSE_SKIP)
           ? "is already closed, nothing written"
           : "close written without waiting, it takes effect once vp2 scans out again", Nth);
}

// 按 RkgDispCalcPort0HpdSteps 清空目标 0 的 EDID 缓存与模式表计数，供热插拔翻转与上电两次失败收口共用。
// 调用条件：PASSIVE，调用方持 Disp->Lock；不写入任何寄存器。
// 返回值：无；清理前的缓存有效标志、字节数与模式数通过三个可选出参返回供日志输出。
static VOID
RkgDispPort0ClearCacheAndModesLocked (PRKG_DISP Disp, uint32_t Steps, ULONG *OldValid, ULONG *OldLen, ULONG *OldModes)
{
  if (OldValid != NULL) {
    *OldValid = Disp->Tgt[RKG_DISP_PORT0].EdidValid;
  }
  if (OldLen != NULL) {
    *OldLen = Disp->Tgt[RKG_DISP_PORT0].EdidLen;
  }
  if (OldModes != NULL) {
    *OldModes = Disp->Port0.Port0ModeCount;
  }
  if ((Steps & RKG_DISP_P0HPD_CLEAR_EDID) != 0u) {
    // 清缓存之前记录当前缓存的 EDID 指纹：冻结的那一份尚未记录时，即作为取快照时连接的显示器指纹。
    RkgDispModePort0EdidNote(Disp);
    Disp->Tgt[RKG_DISP_PORT0].EdidValid = 0;
    Disp->Tgt[RKG_DISP_PORT0].EdidLen = 0;
    Disp->Tgt[RKG_DISP_PORT0].EdidInfoValid = 0;
    Disp->Tgt[RKG_DISP_PORT0].EdidModeCount = 0;
    Disp->Port0.Port0EdidTried = 1;
  }
  if ((Steps & RKG_DISP_P0HPD_RESET_MODES) != 0u) {
    Disp->Port0.Port0ModeCount = 0;
    Disp->Tgt[RKG_DISP_PORT0].ModeCount = 0;
  }
}

// 按端口关输出（调用者持 Disp->Lock）。步骤取显示器电源关停的同一张表（RkgDispCalcPowerSteps 关停方向）：
//   * 端口 1：置 avmute → 关扰码与清显示器 SCDC（LinkOff）→ 关图层 → 撤回 VP1（等待机回执）→ PHY1 复位 →
//     恢复 TX_ON；清 ModePrepared、Port1AppliedValid 与 Tgt[1].Connected。可重复调，行为与起点逐笔相同。
//     Part 把这一次调用截成停止路径的两段：AVMUTE_WRITE 只做 VSI 收尾与 avmute 写入（写入之前的步骤照原次序做完），
//     AVMUTE_REST 从 avmute 那一步接着做（先结算余下的等待）到终态；FULL 一次做完。三段每口的写入次序相同。
//   * 端口 0（FirstPortModeset != 0）：跳过核对步（上电失败收口不因快照或重走时钟受阻），依次执行置 avmute →
//     关扰码与清显示器 SCDC → 关本口叠加/光标/桌面窗口（VP2 已待机或 PHY0 复位时不等待）→ VP2 待机 → PHY0 三个
//     复位置位；与热插拔拔掉共用 RkgDispPort0ClearCacheAndModesLocked 清空目标 0 的 EDID 缓存与模式表并置
//     Port0EdidTried = 1，清 Port0AppliedValid、Port0GeomValid、Tgt[0].Connected，置 Port0PwrDisc = 1 与 Port0LeftOff = 1。
//     端口 0 只走 FULL（Part 对端口 0 无意义，仍按 FULL 做）。
static VOID
RkgDispModeOffLocked (PRKG_DISP Disp, ULONG Port, BOOLEAN WaitHold, uint32_t Part)
{
  uint32_t Steps[RKG_DISP_PWR_STEP_MAX];
  uint32_t N;
  uint32_t I;
  BOOLEAN  AvmuteSeen = FALSE;

  // VSI 收尾在 avmute 写入之前（旧路径同一次序）。停止路径的第二段不重复做：第一段已经做过。
  if (Part != RKG_DISP_OFF_PART_AVMUTE_REST) {
    (VOID)RkgDispModeVsiShutdown(Disp, Port, "output shutdown");
  }

  if (Port == RKG_DISP_PORT0) {
    ULONG OldValid = 0;
    ULONG OldLen = 0;
    ULONG OldModes = 0;

    if (Disp->FirstPortModeset == 0) {
      return;
    }
    N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 0u, 0u, Steps, RKG_DISP_PWR_STEP_MAX);
    for (I = 0u; I < N; I++) {
      switch (Steps[I]) {
        case RKG_DISP_PWR_STEP_CHECK:
          break;
        case RKG_DISP_PWR_STEP_AVMUTE_ON:
          (VOID)RkgDispModeAvmuteOn(Disp, RKG_DISP_PORT0);
          break;
        case RKG_DISP_PWR_STEP_LINK_OFF:
          RkgDispModeLinkOff(Disp, RKG_DISP_PORT0);
          break;
        case RKG_DISP_PWR_STEP_LAYER_OFF: {
          RKG_DISP_P0DESK_OFF D;

          RkgDispMpoPortClose(Disp, RKG_DISP_PORT0);
          RkgDispCursorPortOff(Disp, RKG_DISP_PORT0, "port 0 off");
          RkgDispModePort0DeskOff(Disp, Disp->Port0.Port0PhyTouched, &D);
          if (D.Closed && D.Halt == RKG_DISP_P0VP_NO_CLOCK) {
            RkgDispModePort0NoClockLog(Disp, "off", &D);
          }
          InterlockedExchange(&Disp->Port0.Port0WantDone, 0);
          break;
        }
        case RKG_DISP_PWR_STEP_VP_OFF: {
          uint32_t Halt = RKG_DISP_P0VP_RUN;
          uint32_t Ctrl = 0u;
          uint32_t Released = 0u;

          if (WaitHold) {
            Halt = RkgDispModePort0Halt(Disp, Disp->Port0.Port0PhyTouched, &Ctrl, &Released);
          }
          RkgDispModeVpOff(Disp, RKG_DISP_PORT0, (WaitHold && Halt == RKG_DISP_P0VP_RUN) ? TRUE : FALSE);
          break;
        }
        case RKG_DISP_PWR_STEP_PHY_OFF:
          if (RkgDispHdptxPhyPowerOff(Disp, RKG_DISP_PORT0)) {
            Disp->Port0.Port0PhyTouched = RkgDispCalcPort0PhyTouchedNext(Disp->Port0.Port0PhyTouched, 1u, 0u);
          }
          break;
        default:
          GpuLog('E', RKG_DISP_LOG_MODE " port 0 off: step code %lu is not an off step, skipped", (ULONG)Steps[I]);
          break;
      }
    }
    if (N == 0u) {
      GpuLog('E', RKG_DISP_LOG_MODE " port 0 off: the off step table is empty (RKG_DISP_PWR_STEP_MAX %lu), nothing done",
             (ULONG)RKG_DISP_PWR_STEP_MAX);
    }
    Disp->Port0.Port0AppliedValid = 0;
    Disp->Port0.Port0GeomValid = 0;
    RkgDispPort0ClearCacheAndModesLocked(Disp, RkgDispCalcPort0HpdSteps(0u, Disp->FirstPortModeset), &OldValid, &OldLen,
                                         &OldModes);
    // 先置 Port0PwrDisc = 1，再清 Tgt[0].Connected = 0（与接上时先置 Connected = 1 再清 Port0PwrDisc 的写序相反），
    // 避免无锁读者在非热插拔模式下观察到 Connected == 0 且 Port0PwrDisc == 0 的撕裂态。
    (VOID)InterlockedExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 1);
    (VOID)InterlockedExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 0);
    RkgDispPort0OutSet(Disp, 1, RKG_DISP_PORT0_KEEP);
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 off: avmute, link off, layer closed, vp2 standby (wait hold %lu), phy0 "
           "resets asserted (phy0 touched %lu); Port0AppliedValid 0, Port0GeomValid 0, Tgt[0].Connected 0, "
           "Port0PwrDisc 1, Port0LeftOff 1", (ULONG)WaitHold, Disp->Port0.Port0PhyTouched);
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 disconnected (power-on failure): edid cache cleared (Tgt[0].EdidValid %lu, "
           "EdidLen %lu), target 0 mode list emptied (%lu mode(s)); port 0 output is off (Port0LeftOff 1)",
           OldValid, OldLen, OldModes);
    return;
  }

  N = RkgDispCalcPowerSteps(RKG_DISP_PORT1, 0u, 0u, Steps, RKG_DISP_PWR_STEP_MAX);
  for (I = 0u; I < N; I++) {
    // 第二段从 avmute 那一步接着做：排在它之前的步骤第一段已按原次序做完，不重复。
    if (Part == RKG_DISP_OFF_PART_AVMUTE_REST && Steps[I] != RKG_DISP_PWR_STEP_AVMUTE_ON && !AvmuteSeen) {
      continue;
    }
    switch (Steps[I]) {
      case RKG_DISP_PWR_STEP_AVMUTE_ON:
        AvmuteSeen = TRUE;
        // 停止路径的两段：第一段只写入（不等待），第二段结算余下的等待；其余调用方写入并等满。
        if (Part == RKG_DISP_OFF_PART_AVMUTE_WRITE) {
          (VOID)RkgDispModeAvmuteBegin(Disp, RKG_DISP_PORT1);
        } else if (Part == RKG_DISP_OFF_PART_AVMUTE_REST) {
          RkgDispModeAvmuteSettle(Disp, RKG_DISP_PORT1);
        } else {
          (VOID)RkgDispModeAvmuteOn(Disp, RKG_DISP_PORT1);
        }
        break;
      case RKG_DISP_PWR_STEP_LINK_OFF:
        RkgDispModeLinkOff(Disp, RKG_DISP_PORT1);
        break;
      case RKG_DISP_PWR_STEP_LAYER_OFF:
        RkgDispLayerUnbind(Disp, RKG_DISP_WIN_ESMART0, RKG_DISP_PORT1);
        break;
      case RKG_DISP_PWR_STEP_VP_OFF:
        RkgDispVpRestore(Disp, RKG_DISP_PORT1, WaitHold);
        break;
      case RKG_DISP_PWR_STEP_PHY_OFF:
        RkgDispHdptxStopCleanup(Disp, RKG_DISP_PORT1);
        break;
      case RKG_DISP_PWR_STEP_TXON_OFF:
        RkgDispHdmiQpTxOnRestore(Disp, RKG_DISP_PORT1);
        break;
      default:
        GpuLog('E', RKG_DISP_LOG_MODE " port 1 off: step code %lu is not an off step, skipped", (ULONG)Steps[I]);
        break;
    }
    // 第一段到 avmute 写入为止：之后的步骤留给第二段，终态也不在这里改。
    if (Part == RKG_DISP_OFF_PART_AVMUTE_WRITE && Steps[I] == RKG_DISP_PWR_STEP_AVMUTE_ON) {
      break;
    }
  }
  if (N == 0u) {
    GpuLog('E', RKG_DISP_LOG_MODE " port 1 off: the off step table is empty (RKG_DISP_PWR_STEP_MAX %lu), nothing done",
           (ULONG)RKG_DISP_PWR_STEP_MAX);
  }
  if (Part != RKG_DISP_OFF_PART_AVMUTE_WRITE) {
    Disp->LightUp.ModePrepared = FALSE;
    Disp->Port1.Port1AppliedValid = 0;                 // 没有自己的输出了；下一次 Commit 按目标 1 的模式重做
    Disp->Tgt[RKG_DISP_PORT1].Connected = 0;
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 off: link off, layer closed, vp restored (wait hold %lu), phy1 reset, tx_on "
           "restored", (ULONG)WaitHold);
  }
}

// 换模式第 6 步：桌面窗口跟着新模式。时序已换，正在扫的缓冲按旧模式分配，新主表面要等之后的翻页才到。这里关掉当前
// 桌面窗口（RkgDispDeskClose：只清使能位，VOP2 只出背景色、不读任何缓冲），把新几何记成待写描述
// （RkgDispPort0DeskWant），由翻页在新主表面到达时把整张窗口表与地址写进同一笔 CFG_DONE（dispout_flip.c 的
// RkgDispFlipDeskPlan/Hold/Done）。参考在一次原子提交里同时换时序与平面 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1247-1490、
// 2014-2028]；WDDM 的提交与新主表面分两次到达，中间这一段窗口关着。背景色（目标矩形没铺满本口有效区时的边框）由
// 前面的点亮序列按本口的编码写好（YCbCr 的黑是 0x20010200，RGB 是 0），这里不写 [参考:
// ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1643-1680]。桌面窗口的线路格式转换位（R2Y、CSC）按本口实际在出的
// 编码（Wire.Port[]）同一笔写，窗口打开后仍然有效。硬件光标是另一个窗口，不受影响。PASSIVE，调用方持 Disp->Lock。
static BOOLEAN
RkgDispModePort0Layer (PRKG_DISP Disp, const RKG_DISP_WIN_GEOM *Geom, PCSTR *Why)
{
  uint32_t DeskWin = Disp->Desk.DeskWin[RKG_DISP_PORT0];
  PCSTR    FitWhy = NULL;
  ULONG    Polls = 0;
  ULONG    Elapsed = 0;

  if (Geom == NULL) {
    *Why = "no layer geometry for the new window";
    return FALSE;
  }
  if (RkgDispCalcPort0LayerFits(RkgDispCalcPort0WinPack(Geom->SrcW, Geom->SrcH, Geom->Pitch), &FitWhy) == 0u) {
    *Why = "layer geometry rejected (mode size or pitch)";
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 layer: %lux%lu pitch %lu: %s; no layer register written", (ULONG)Geom->SrcW,
           (ULONG)Geom->SrcH, (ULONG)Geom->Pitch, (FitWhy != NULL) ? FitWhy : "unknown");
    return FALSE;
  }
  if (!RkgDispDeskClose(Disp, RKG_DISP_PORT0, TRUE, &Polls, &Elapsed, Why)) {
    return FALSE;
  }
  // 桌面窗口已关、提交位已自清：记录在 ESMART2（整组写回把记录搬回，或接管时的前置当时不满足）时趁此搬到 CLUSTER2，
  // 翻页随后按记录打开窗口。10 位与 AFBC 只能经 Cluster 窗口扫。Geom 是第 0 步按 ESMART2 的窗口类别算的，搬之前按
  // Cluster 类再核一次缩放（Cluster 倍率上限 4，Esmart 8），做不了就不搬、照这份计划留在 ESMART2；不搬时第 6 步照常成功。
  // 接管时 VP2 不出帧的情形记录在接管时已定为 CLUSTER2，这里是空操作。
  (VOID)RkgDispPort0DeskToClusterClosed(Disp, Geom, "mode set");
  RkgDispPort0DeskWant(Disp, Geom, 0u, "mode set");
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 layer: %s closed (cfg_done self cleared after %lu poll(s) %lu ms); the window "
         "description %lux%lu pitch %lu target rect (%lu,%lu,%lu,%lu) in %lux%lu waits for the new scan address of "
         "commit #%ld, the flip writes the whole window table with the address in one cfg_done",
         RkgDispCalcMpoWinLabel(DeskWin), Polls, Elapsed, (ULONG)Geom->SrcW, (ULONG)Geom->SrcH, (ULONG)Geom->Pitch,
         (ULONG)Geom->Plan.DstX, (ULONG)Geom->Plan.DstY, (ULONG)Geom->Plan.DstW, (ULONG)Geom->Plan.DstH,
         (ULONG)Geom->DstW, (ULONG)Geom->DstH, InterlockedCompareExchange(&Disp->Port0.Port0WantSeq, 0, 0));
  return TRUE;
}

// 第一个口桌面窗口的待写描述（字段见 dispout.h 里 RKG_DISP 的 Port0Want 一节）。写的顺序：几何记录（Port0Geom 与
// DeskGeom）→ 提交号 Port0WantSeq → 窗口记录 Port0Win（Interlocked 是全屏障）；翻页先读提交号、再读窗口记录
// （dispout_flip.c 的 RkgDispFlipDeskPlan），按窗口记录的宽高与送来的缓冲配，配不上就不写表。
_Use_decl_annotations_
VOID
RkgDispPort0DeskWant (PRKG_DISP Disp, const RKG_DISP_WIN_GEOM *Geom, ULONG64 Win, PCSTR Where)
{
  ULONG Source;
  LONG  Seq = 0;

  if (Disp == NULL) {
    return;
  }
  if (Geom != NULL) {
    Source = Disp->Tgt[RKG_DISP_PORT0].Feed;
    Seq = (Source < RKG_DISP_SRC_COUNT) ? InterlockedCompareExchange(&Disp->Src[Source].CommitSeq, 0, 0) : 0;
    Disp->Port0.Port0Geom = *Geom;
    Disp->Port0.Port0GeomValid = 1;
    Win = RkgDispCalcPort0WinPack(Geom->SrcW, Geom->SrcH, Geom->Pitch);
  } else {
    Disp->Port0.Port0GeomValid = 0;
  }
  RkgDispDeskGeomPublish(Disp, RKG_DISP_PORT0, Geom);
  InterlockedExchange(&Disp->Port0.Port0WantDone, (Geom != NULL) ? 0 : 1);
  InterlockedExchange(&Disp->Port0.Port0WantWarn, 0);
  InterlockedExchange(&Disp->Port0.Port0WantWhy, (LONG)RKG_DISP_DESKFLIP_R_OK);
  InterlockedExchange64(&Disp->Port0.Port0WantQpc, (Geom != NULL) ? (LONG64)GpuNow100ns() : 0);
  InterlockedExchange(&Disp->Port0.Port0WantSeq, Seq);
  InterlockedExchange64(&Disp->Port0.Port0Win, (LONG64)Win);
  GpuLog('D', RKG_DISP_LOG_MODE " port 0 window description (%s): window 0x%016llx, commit #%ld, %s",
         (Where != NULL) ? Where : "unknown", (ULONGLONG)Win, Seq,
         (Geom != NULL) ? "the flip writes it" : "already in the window");
}

// 第一个口的六步点亮尝试（调用方已持 Disp->Lock）。Commit 换模式（RkgDispPort0SetMode）与显示器上电
// （RkgDispPowerProgram）共用这一份纯尝试本体：
//   * 绝不调用 RkgDispModeRestoreBody（不写回固件快照），绝不调用 RkgDispPort0RetryArm，绝不在锁内调 RetryStop。
//   * CheckRelockClock = TRUE（Commit 路径）在第 0 步核对 Port0RelockKhz，因为 Commit 失败要按它写回快照重走 PHY0；
//     CheckRelockClock = FALSE（上电路径）跳过该项，因为上电失败不再写回快照。
//   * 第 0 步只读核对窗口几何（RkgDispCalcPort0LayerFits）与固件一次性准备（RkgDispHdmiQpGrfIomux），不通过时一笔
//     不写，*OutStep 回 RKG_DISP_P0SET_STEP_CHECK（0）。
//   * 第 1～5 步先停止出图（avmute、关叠加/光标/桌面窗口、VP2 待机），再走 RkgDispModeProgram；失败时 *OutStep
//     回实际失败的步号（1=PHY PLL、2=VP2、3=控制器/链路、4=PHY lane、5=清 avmute）。
//   * 第 6 步调 RkgDispModePort0Layer；失败时 *OutStep 回 RKG_DISP_P0SET_STEP_LAYER（6）。
//   * 全部成功时更新 Port0Applied / Port0AppliedValid / Port0AppliedPitch，点亮前 Port0PwrDisc 为 1 时清它，
//     清 Port0LeftOff = 0，重开光标窗口并重装颜色表；Tgt[0].Connected 不改（连接态只由插拔决定）。
// PASSIVE，调用方持 Disp->Lock，且调用前已在锁外完成 RkgDispModeUsable 与 RkgDispPort0RetryStop。
static BOOLEAN
RkgDispPort0TryModeLocked (PRKG_DISP Disp, const RKG_DISP_EDID_MODE *Mode, const RKG_DISP_WIN_GEOM *Geom,
                           uint32_t Stereo, BOOLEAN CheckRelockClock, uint32_t TestFail, PCSTR Who,
                           uint32_t *OutStep, PCSTR *Why)
{
  PCSTR               W = NULL;
  uint32_t            Step = RKG_DISP_P0SET_STEP_CHECK;
  uint32_t            NoClock;
  ULONG               PhyTouchedIn = 0;
  RKG_DISP_P0DESK_OFF DeskOff;
  PCSTR               Tag = (Who != NULL) ? Who : "mode";

  *OutStep = RKG_DISP_P0SET_STEP_CHECK;
  *Why = NULL;
  // 第 0 步（一）：写回用的重走时钟为 0 时 Commit 路径拒绝、一笔不写（失败后要按它重走 PHY0 写回快照）；上电路径跳过。
  if (CheckRelockClock) {
    NoClock = RkgDispCalcPort0NoClock((uint32_t)Disp->Port0.Port0RelockKhz, &Disp->Port0.Port0NoClock);
    if (NoClock != 0u) {
      if (NoClock == 1u) {
        GpuLog('E', RKG_DISP_LOG_MODE " port 0 %s: %ux%u clk %u khz refused at step 0: no relock clock (%s: %s), phy0 "
               "could not be written back; no register written, no write back, no retry (refusal #1, this reason is "
               "logged once, later refusals are counted)", Tag, (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay,
               (ULONG)Mode->ClockKhz, RkgDispCalcPort0SnapPhyName(Disp->Port0.Port0SnapPhy),
               (Disp->Port0.Port0SnapPhyWhy != NULL) ? Disp->Port0.Port0SnapPhyWhy : "unknown");
      }
      *Why = "no clock to relock phy0 with (the write back could not restore it)";
      return FALSE;
    }
  }
  // 第 0 步（二）：第 6 步的几何能不能记成待写描述（写不进窗口寄存器时第 1～5 步不白写）。
  {
    uint64_t NewWin = RkgDispCalcPort0WinPack(Geom->SrcW, Geom->SrcH, Geom->Pitch);
    uint64_t OldWin = (uint64_t)InterlockedCompareExchange64(&Disp->Port0.Port0Win, 0, 0);
    PCSTR    FitWhy = NULL;
    LONG     Nth;

    if (RkgDispCalcPort0LayerFits(NewWin, &FitWhy) == 0u) {
      Nth = InterlockedIncrement(&Disp->LightUp.Port0NoBufCount);
      GpuLog((Nth == 1) ? 'W' : 'D', RKG_DISP_LOG_MODE " port 0 %s: %ux%u clk %u khz refused at step 0: %s (layer "
             "%lux%lu pitch %lu, old window 0x%016llx, firmware framebuffer 0x%016llx %lux%lu pitch %lu); no register "
             "written (refusal #%ld, logged as W once)", Tag, (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay,
             (ULONG)Mode->ClockKhz, (FitWhy != NULL) ? FitWhy : "unknown", (ULONG)Geom->SrcW, (ULONG)Geom->SrcH,
             (ULONG)Geom->Pitch, (ULONGLONG)OldWin, (ULONGLONG)Disp->Post.FwScanPa, (ULONG)Disp->Post.AcquireInfo.Width,
             (ULONG)Disp->Post.AcquireInfo.Height, (ULONG)Disp->Post.AcquireInfo.Pitch, Nth);
      *Why = "the new layer window has no geometry (refused before any register write)";
      return FALSE;
    }
  }
  // 第 0 步（三）：只读核对固件做好的一次性准备（端口 0 走 GrfIomux 只读不写）。必须在第 1 步之前。
  if (!RkgDispHdmiQpGrfIomux(Disp, RKG_DISP_PORT0)) {
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 %s: %ux%u clk %u khz: port 0 one-time prep check failed (reason in the "
           "disp.hdmi prep check line); no register written", Tag, (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay,
           (ULONG)Mode->ClockKhz);
    *Why = "port 0 one-time prep check failed";
    return FALSE;
  }
  // 第 1～5 步按关闭→点亮两段做：先停止出图（进待机并在出帧时等 DSP_HOLD_VALID），再走两个口共用的点亮序列
  // RkgDispModeProgram（PHY0 锁相环 → VP2 时序与提交、清待机 → hdmi0 控制器 → 链路 → PHY0 lane → 清 avmute →
  // 音频与 DRM 信息帧）。桌面窗口在进待机之前关掉，第 6 步记新几何的描述，窗口由翻页按新主表面重开。
  Step = RKG_DISP_P0SET_STEP_PHY_PLL;
  PhyTouchedIn = Disp->Port0.Port0PhyTouched;
  Disp->Port0.Port0PhyTouched = RkgDispCalcPort0PhyTouchedNext(Disp->Port0.Port0PhyTouched, 1u, 0u);
  (VOID)RkgDispModeAvmuteOn(Disp, RKG_DISP_PORT0);
  RkgDispMpoPortClose(Disp, RKG_DISP_PORT0);
  RkgDispCursorPortOff(Disp, RKG_DISP_PORT0, Tag);
  RkgDispModePort0DeskOff(Disp, PhyTouchedIn, &DeskOff);
  if (!DeskOff.Closed) {
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 %s: %ux%u: the desktop window was not closed before standby (%s); "
           "the mode switch continues", Tag, (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay,
           (DeskOff.Why != NULL) ? DeskOff.Why : "unknown");
  } else if (DeskOff.Halt == RKG_DISP_P0VP_NO_CLOCK) {
    RkgDispModePort0NoClockLog(Disp, Tag, &DeskOff);
  } else if (DeskOff.Plan == RKG_DISP_P0CLOSE_SKIP) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 %s: %ux%u: the desktop window %lu is already closed and vp2 is in "
           "standby (dsp_ctrl 0x%08x): nothing to close, no wait", Tag, (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay,
           Disp->Desk.DeskWin[RKG_DISP_PORT0], DeskOff.CtrlLive);
  } else if (DeskOff.Plan == RKG_DISP_P0CLOSE_NOWAIT) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 %s: %ux%u: vp2 is in standby (dsp_ctrl 0x%08x): desktop window %lu "
           "close written without waiting, it takes effect when the standby is cleared", Tag, (ULONG)Mode->HDisplay,
           (ULONG)Mode->VDisplay, DeskOff.CtrlLive, Disp->Desk.DeskWin[RKG_DISP_PORT0]);
  }
  RkgDispModeVpOff(Disp, RKG_DISP_PORT0, (DeskOff.Halt == RKG_DISP_P0VP_RUN) ? TRUE : FALSE);
  if (!RkgDispModeProgram(Disp, RKG_DISP_PORT0, Mode, Stereo, FALSE, TestFail, &Step, &W)) {
    // 第 2 步 RkgDispVpLightUp 可能已清零 Port0VpStandby；第 3～5 步失败返回前仅置回软件标志 Port0VpStandby = 1，
    // 不关硬件 VP2，使上电回落路径仍可趁 VP2 时钟在跑时先清显示器 SCDC 0x20。
    RkgDispPort0OutSet(Disp, RKG_DISP_PORT0_KEEP, 1);
    *OutStep = Step;
    *Why = (W != NULL) ? W : "unknown step";
    return FALSE;
  }
  // 第 6 步：图层几何跟着新模式。
  Step = RKG_DISP_P0SET_STEP_LAYER;
  if (!RkgDispModePort0Layer(Disp, Geom, &W)) {
    RkgDispPort0OutSet(Disp, RKG_DISP_PORT0_KEEP, 1);
    *OutStep = Step;
    *Why = (W != NULL) ? W : "unknown step";
    return FALSE;
  }
  Disp->Port0.Port0Applied = *Mode;
  Disp->Port0.Port0AppliedValid = 1;
  Disp->Port0.Port0AppliedPitch = Geom->Pitch;
  // 点亮成功只说明输出已恢复，不说明显示器重新接上：Tgt[0].Connected 不在这里改，连接态只由真实 HPD 翻转、
  // HdmiTestMask 的边沿与重启 GPU 设备恢复（RkgDispPort0Hotplug、RkgDispHpdStart）。
  // 本次点亮前处于上电失败关输出态（Port0PwrDisc = 1）时清掉该标志，因为输出已不再是失败处置关掉的状态。
  // 热插拔线程在采端口 0 时 Connected 仍为 0，子设备 0 继续报断开；线程不采端口 0 时上报按改动前恒连接的口径回到 1。
  if (InterlockedCompareExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0, 1) == 1) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 %s: %ux%u lit after a power-on failure: Port0PwrDisc 1 -> 0, "
           "Tgt[0].Connected %lu unchanged (the connection state follows hpd only)", Tag, (ULONG)Mode->HDisplay,
           (ULONG)Mode->VDisplay,
           (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 0, 0));
  }
  RkgDispPort0OutSet(Disp, 0, RKG_DISP_PORT0_KEEP);
  // 启动接管处于待机时延后了端口 0 光标图层绑定，此处点亮成功后先补绑一次，再按新模式下的桌面几何重开光标窗口。
  RkgDispCursorPort0BindIfNeeded(Disp);
  RkgDispCursorPortOn(Disp, RKG_DISP_PORT0, Tag);
  // 点亮成功：点亮序列与第 6 步重写了 VP2 的 DSP_CTRL 与窗口，在用的表按新状态装回去。
  (VOID)RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_MODESET_OK, RKG_DISP_PORT0);
  *OutStep = RKG_DISP_P0SET_STEP_LAYER;
  return TRUE;
}

_Use_decl_annotations_
BOOLEAN
RkgDispPort0SetMode (PRKG_DISP Disp, const RKG_DISP_EDID_MODE *Mode, const RKG_DISP_WIN_GEOM *Geom,
                     uint32_t Stereo, uint32_t BackStereo, uint32_t TestFail, PCSTR *Why, uint32_t *Result)
{
  PCSTR              W = NULL;
  uint32_t           Step = RKG_DISP_P0SET_STEP_CHECK;
  uint32_t           Action;
  RKG_DISP_EDID_MODE Keep;
  BOOLEAN            KeepValid;
  uint32_t           Tier = RKG_DISP_WB_SNAP;
  ULONG64            OldPa = 0;
  NTSTATUS           St;
  BOOLEAN            RollbackOk = FALSE;
  BOOLEAN            CommitOk = FALSE;

  if (Why != NULL) {
    *Why = NULL;
  }
  if (Result != NULL) {
    *Result = RKG_DISP_MODESET_REFUSED;        // 第 1 步之前的每个出口都没写硬件；成功与第 1 步起失败时下面再改
  }
  if (Disp == NULL || Mode == NULL) {
    if (Why != NULL) {
      *Why = "no display context or no mode";
    }
    return FALSE;                              // 开关不设（Disp 为 NULL）：一条日志都不打
  }
  if (Geom == NULL) {
    if (Why != NULL) {
      *Why = "no layer geometry for the new window";
    }
    return FALSE;                              // 没给窗口几何：一笔硬件都不写
  }
  if (Disp->FirstPortModeset == 0) {
    if (Why != NULL) {
      *Why = "FirstPortModeset is 0";
    }
    return FALSE;                              // 开关为 0：与起点相同，第一个口一个寄存器都不写
  }
  // 校验与第二个口同一个入口：按这一次的编码与位深（与点亮序列同一份）查锁相环、VP 时序与链路计划。不通过时
  // 一笔硬件都不写。
  {
    PCSTR Reason = NULL;

    if (!RkgDispModeUsable(Disp, RKG_DISP_PORT0, Mode, Stereo, &Reason)) {
      if (Why != NULL) {
        *Why = (Reason != NULL) ? Reason : "mode not usable";
      }
      GpuLog('W', RKG_DISP_LOG_MODE " port 0 commit: %ux%u clk %u khz not usable (%s): no register written",
             (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, (ULONG)Mode->ClockKhz,
             (Reason != NULL) ? Reason : "mode not usable");
      return FALSE;
    }
  }
  // 先在 Disp->Lock 外收掉上一次失败排上的 10 秒重写回线程。没等到线程退出（E 行由 RkgDispPort0RetryStop 写）就拒绝
  // 这次换模式，一笔不写。
  if (!RkgDispPort0RetryStop(Disp, "commit")) {
    if (Why != NULL) {
      *Why = "the retry thread of an earlier failure did not exit";
    }
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 commit: %ux%u clk %u khz refused: the retry thread of an earlier failure "
           "did not exit (see the retry thread E line above); no register written, no write back, no retry",
           (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, (ULONG)Mode->ClockKhz);
    return FALSE;
  }

  RkgLockAcquire(&Disp->Lock);
  if (RkgDispPort0TryModeLocked(Disp, Mode, Geom, Stereo, TRUE, TestFail, "commit", &Step, &W)) {
    RkgLockRelease(&Disp->Lock);
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit: %ux%u clk %u khz vic %u applied (phy0 pll, vp2 timing, hdmi0 "
           "controller, phy0 lane, avmute clear, layer %lux%lu pitch %lu target rect (%lu,%lu,%lu,%lu) in %lux%lu)",
           (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, (ULONG)Mode->ClockKhz, (ULONG)Mode->Vic, (ULONG)Geom->SrcW,
           (ULONG)Geom->SrcH, (ULONG)Geom->Pitch, (ULONG)Geom->Plan.DstX, (ULONG)Geom->Plan.DstY,
           (ULONG)Geom->Plan.DstW, (ULONG)Geom->Plan.DstH, (ULONG)Geom->DstW, (ULONG)Geom->DstH);
    if (Result != NULL) {
      *Result = RKG_DISP_MODESET_OK;
    }
    return TRUE;
  }

  // 第 0 步失败一笔没写：硬件与 Port0Applied 都还是换模式之前的样子，不写回、不排重写回。
  // 第 1 步起失败：按快照写回固件时序，再排一次 10 秒后的重写回。先放锁、在锁外等重写回线程退出，再拿 Disp->Lock
  // 写回，放锁后排重写回。
  Action = RkgDispCalcPort0FailAction(Step);
  // 保持当前模式那一档的写回按进写回之前的生效模式重新点亮：先取一份副本，再清生效标志。
  KeepValid = (Disp->Port0.Port0AppliedValid != 0) ? TRUE : FALSE;
  Keep = Disp->Port0.Port0Applied;
  if (Action != 0u) {
    Disp->Port0.Port0AppliedValid = 0;
    if (Result != NULL) {
      *Result = RKG_DISP_MODESET_LOST;         // 写过硬件：下面按快照写回固件模式，换回提交前的模式由调用方决定
    }
  }
  RkgLockRelease(&Disp->Lock);
  if (Action != 0u) {
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 commit: %ux%u clk %u khz failed at step %lu (%s); writing the snapshot back",
           (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, (ULONG)Mode->ClockKhz, (ULONG)Step,
           (W != NULL) ? W : "unknown step");
  }
  // 没等到重写回线程退出时不写回（线程可能正在写同一批寄存器，E 行由 RkgDispPort0RetryStop 写）。
  if ((Action & RKG_DISP_P0SET_FAIL_RESTORE) != 0u && RkgDispPort0RetryStop(Disp, "commit-fail")) {
    RkgLockAcquire(&Disp->Lock);
    (VOID)RkgDispModeRestoreBody(Disp, "commit-fail", &CommitOk, TRUE, KeepValid ? &Keep : NULL, BackStereo, &Tier);
    // 写回把光标窗口关了。光标绑着、写回那一笔 CFG_DONE 已自清时，在同一把锁里按绑定写表重写、另发一笔 CFG_DONE；
    // 没自清就不重绑、记为没绑（端口 0 多半没出图，重绑的提交同样不会自清）。保持一档只重开窗口，关闭一档关窗口。
    RkgDispModeWbCursor(Disp, RKG_DISP_RESTORE_KIND_COMMIT_FAIL, Tier, CommitOk);
    // 写回把 AVI 的 Q 也带回快照值，先把压缩标志同步到快照，再让事件按它重装表。
    if (CommitOk) {
      RkgDispModeSyncRangeFromSnap(Disp);
    }
    // 整组写回按快照重写了 VP2 的 DSP_CTRL（bit28 = 0）。与光标的重绑同一步，把在用的表装回去。
    (VOID)RkgDispColorEvent(Disp, RkgDispModeWbColorEv(Tier, RKG_DISP_GAMMA_EV_MODESET_FAIL), RKG_DISP_PORT0);
    RkgLockRelease(&Disp->Lock);
    // 窗口回到了快照，系统随后送来的是请求模式的缓冲，端口 0 先扫固件帧缓冲，送来的缓冲够长才由翻页换回。
    // 写回那一笔已带上 FwScanPa；这里在锁外（读回要轮询、会睡）再核一次，没到位才换。本口留在不出帧态时不核：
    // 提交位不会自清。
    {
      BOOLEAN StayOff = (BOOLEAN)(Tier == RKG_DISP_WB_OFF || RkgDispPort0NotScanning(Disp));

      St = StayOff ? STATUS_DEVICE_NOT_READY : RkgDispPort0ScanToFw(Disp, &OldPa, &RollbackOk);
      if (StayOff) {
        GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit-fail: port 0 is not scanning after the write back, scan address "
               "not checked%s", (Tier == RKG_DISP_WB_OFF) ? ", no retry armed" : "");
      } else if (St == STATUS_DEVICE_NOT_READY) {
        GpuLog('W', RKG_DISP_LOG_MODE " port 0 commit-fail: scan address not moved to the firmware framebuffer: port 0 "
               "was not taken over or vop2 is not mapped");
      } else if (NT_SUCCESS(St) && OldPa == Disp->Post.FwScanPa) {
        GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit-fail: scan address is the firmware framebuffer 0x%016llx "
               "(no write); flips shorter than the window are recorded, not scanned", (ULONGLONG)OldPa);
      } else if (NT_SUCCESS(St)) {
        GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit-fail: scan address 0x%016llx -> 0x%016llx (firmware framebuffer) "
               "confirmed after the write back", (ULONGLONG)OldPa, (ULONGLONG)Disp->Post.FwScanPa);
      } else {
        GpuLog('W', RKG_DISP_LOG_MODE " port 0 commit-fail: scan address 0x%016llx -> 0x%016llx (firmware framebuffer) "
               "FAILED (status 0x%08x), rollback %s", (ULONGLONG)OldPa, (ULONGLONG)Disp->Post.FwScanPa, (ULONG)St,
               RollbackOk ? "confirmed" : "NOT confirmed");
      }
    }
  }
  if ((Action & RKG_DISP_P0SET_FAIL_RETRY) != 0u) {
    RkgDispPort0RetryArm(Disp);                // 本口留在待机（Port0LeftOff）时不排
  }
  if (Why != NULL) {
    *Why = (W != NULL) ? W : "unknown step";
  }
  return FALSE;
}

// ---- 第一个口只换桌面窗口 ------------------------------------------------------------------------------------------
// 生效时序不变、窗口几何变了时（RkgDispCommitPort0Mode 的一条去向）只把新几何记成待写描述，不写寄存器：提交先到、
// 新主表面的翻页后到，两者之间约一帧；在旧缓冲上先套新几何时，窗口按新行距读旧缓冲，整屏斜条纹（开发板实测）。窗口在
// 这段时间仍按旧几何扫旧缓冲；翻页送来属于这次提交、宽高等于新几何的缓冲时，整张窗口表与地址写进同一笔 CFG_DONE
// （dispout_flip.c 的 RkgDispFlipDeskPlan/Hold/Done）。几何写不进窗口寄存器时按失败处理（与第 0 步同一个判据）。
// PASSIVE，进入后持 Disp->Lock。
_Use_decl_annotations_
BOOLEAN
RkgDispPort0LayerOnly (PRKG_DISP Disp, const RKG_DISP_WIN_GEOM *Geom, PCSTR *Why)
{
  PCSTR W = NULL;
  LONG  Seq;

  if (Why != NULL) {
    *Why = NULL;
  }
  if (Disp == NULL || Geom == NULL) {
    if (Why != NULL) {
      *Why = "no display context or no layer geometry";
    }
    return FALSE;
  }
  RkgLockAcquire(&Disp->Lock);
  if (RkgDispCalcPort0LayerFits(RkgDispCalcPort0WinPack(Geom->SrcW, Geom->SrcH, Geom->Pitch), &W) == 0u) {
    RkgLockRelease(&Disp->Lock);
    if (Why != NULL) {
      *Why = (W != NULL) ? W : "the new layer window has no geometry";
    }
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 commit: layer only: %lux%lu pitch %lu has no usable geometry (%s); no register "
           "written", (ULONG)Geom->SrcW, (ULONG)Geom->SrcH, (ULONG)Geom->Pitch, (W != NULL) ? W : "unknown");
    return FALSE;
  }
  RkgDispPort0DeskWant(Disp, Geom, 0u, "layer only");
  Seq = InterlockedCompareExchange(&Disp->Port0.Port0WantSeq, 0, 0);
  RkgLockRelease(&Disp->Lock);
  GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit: layer only: the window description %lux%lu pitch %lu (target rect "
         "(%lu,%lu,%lu,%lu) in %lux%lu) is recorded, waiting for the new scan address of commit #%ld; no register "
         "written", (ULONG)Geom->SrcW, (ULONG)Geom->SrcH, (ULONG)Geom->Pitch, (ULONG)Geom->Plan.DstX,
         (ULONG)Geom->Plan.DstY, (ULONG)Geom->Plan.DstW, (ULONG)Geom->Plan.DstH, (ULONG)Geom->DstW,
         (ULONG)Geom->DstH, Seq);
  return TRUE;
}

// 第一个口不换模式的三种提交结果之后补开音频包（调用点见 dispout_audio.h 的 RKG_DISP_AUDIO_AT_*）。字符率按
// 点亮序列真正写成的输出时钟（PortOutClockKhz，帧封装时是加倍后的时钟）与本口实际出的编码、位深
// （Disp->Output.Wire.Port[0]）算，与点亮序列里那一次配置是同一个算式（RkgDispCalcWireCharKhz），所以换模式之后紧跟的
// layer only 判为"已开着"。SNAP 写回已把输出时钟与立体记账归零时，这里按生效模式与归零后的立体状态补算，
// 得到固件/快照二维输出的安全字符率；没有生效模式时字符率记 0。要不要写由 RkgDispAudioPort0Ensure 判。
// PASSIVE，调用方持 Disp->Lock。
_Use_decl_annotations_
VOID
RkgDispModePort0AudioEnsure (PRKG_DISP Disp, uint32_t Point)
{
  uint32_t Enc;
  uint32_t Bits;
  uint32_t PixelKhz = 0u;
  uint32_t CharKhz = 0u;

  if (Disp == NULL) {
    return;
  }
  if (Disp->Port0.Port0AppliedValid != 0) {
    PixelKhz = (uint32_t)Disp->Output.PortOutClockKhz[RKG_DISP_PORT0];
    if (PixelKhz == 0u) {
      PixelKhz = RkgDispCalcFpOutClockKhz((uint32_t)Disp->Port0.Port0Applied.ClockKhz,
                                          RkgDispModeStereoForSink(Disp, RKG_DISP_PORT0,
                                                                   (uint32_t)Disp->Output.PortAppliedStereo[RKG_DISP_PORT0]),
                                          (uint32_t)Disp->Port0.Port0Applied.Fp3d,
                                          (uint32_t)Disp->Port0.Port0Applied.Interlaced);
    }
    if (PixelKhz != 0u) {
      RkgDispModeWireNow(Disp, RKG_DISP_PORT0, &Enc, &Bits);
      CharKhz = RkgDispCalcWireCharKhz(PixelKhz, Bits, Enc);
    }
  }
  (VOID)RkgDispAudioPort0Ensure(Disp, Point, CharKhz);
}


// 热插拔线程在端口 0 的稳定态翻转之后调（Port0Hotplug = 1 时才有），做哪几步由 RkgDispCalcPort0HpdSteps 定：
//   * 两个方向都清 Tgt[0] 的 EDID 缓存与目标 0 的模式表，并置 Port0EdidTried：拔着时描述符查询与模式表重建不去碰 DDC，
//     接上时由这里读、它们不再重复读。模式表本来就在每次枚举时按缓存重建（dispout_vidpn.c 的 RkgDispPortModeTable），
//     换了一台显示器，系统看到的就是按新 EDID 重建的表，表的日志按内容签名重写一次。
//   * 接上且 FirstPortModeset 非 0：经 RkgDispPort0EdidRead 重读 EDID（口在出图——本层点亮，或固件点亮着、链路时钟
//     开着——直接读；口关着——VP2 待机、PHY0 在复位中——按 PHY0 临时锁相读，读完 PHY0 回复位，见
//     RkgDispPort0EdidRead 的说明）。快照时钟（含 1000/1001 一档）在取快照时一次判完，这里不再补核。
//   * 最后写 Tgt[0].Connected，调用方随后向系统报。
// 拔掉方向不写寄存器；接上方向写的寄存器只有 PHY_LOCK 一支的 PHY0 锁相与收尾（关停表之外的访问，与第二个口关着
// 时插回同一类）。拔掉时不关第一个口的输出：
//   1. 第一个口接着远程验收用的采集卡。误报拔掉时画面不断；系统把目标 0 移出拓扑后 Commit 让端口 0 改扫固件帧缓冲
//      （dispout_vidpn.c 的 RkgDispCommitPort0Left），接回来时同一条模式不重配（RkgDispCommitPort0Mode 比 Port0Applied）。
//   2. 第一个口没有从头点亮的路径。关掉之后只能靠重走时钟与换模式六步拉回来，多一个失败点。
//   3. 停机交回与蓝屏画面不看连接态：交回按 FwScanPa 判第一个口能不能留（dispout_post.c），输出开着这两条路照旧可用。
// PASSIVE，调用方不得持任何锁：读 EDID 经 RkgDispPort0EdidRead，它自己持 Disp->Lock（锁序
// 先 Disp->Lock 后本口 DDC 锁，DDC 写缓存再拿一次 Disp->Lock 是同一线程重入，与第二个口接上路径相同），调用处
// 在锁外等它，不在这把锁里等 DDC 事务与 PHY0 读取。
_Use_decl_annotations_
VOID
RkgDispPort0Hotplug (PRKG_DISP Disp, ULONG Connected)
{
  uint32_t Steps;
  uint32_t Plan = RKG_DISP_P0EDID_REFUSE;
  ULONG    OldValid;
  ULONG    OldLen;
  ULONG    OldModes;
  ULONG    NewLen = 0;
  PCSTR    EdidWhy = NULL;
  PCSTR    PlanName = "not read";
  NTSTATUS St = STATUS_SUCCESS;

  if (Disp == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  Steps = RkgDispCalcPort0HpdSteps(Connected, Disp->FirstPortModeset);
  RkgDispPort0ClearCacheAndModesLocked(Disp, Steps, &OldValid, &OldLen, &OldModes);
  if (Connected == 0) {
    (VOID)InterlockedExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 0);
    // 拔掉时输出按设计不关，但 3D 厂商信息帧不能继续发给已经不在的接收端。此刻 VP/PHY 还没动、控制器时钟仍在，
    // 进过立体就清 VSI 使能并读回；失败只写原因，缓存清理与连接态收尾不受影响。
    (VOID)RkgDispModeVsiShutdown(Disp, RKG_DISP_PORT0, "hot unplug");
  }
  RkgLockRelease(&Disp->Lock);

  if (Connected == 0) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 disconnected: edid cache cleared (Tgt[0].EdidValid %lu, EdidLen %lu), target 0 "
           "mode list emptied (%lu mode(s)); vsi cleanup attempted when needed, no other register written, port 0 "
           "keeps its output and scans the firmware framebuffer once target 0 leaves the topology", OldValid, OldLen,
           OldModes);
    return;
  }

  if ((Steps & RKG_DISP_P0HPD_READ_EDID) != 0u) {
    // 读经 RkgDispPort0EdidRead：自己持 Disp->Lock（锁序先 Disp->Lock 后本口 DDC 锁，与第二个口相同）；口关着时
    // 在里面按 PHY0 临时锁相读，口在出图时直接读。调用处不持锁，Plan/Why 在放锁后进汇总行。
    St = RkgDispPort0EdidRead(Disp, &Plan, &EdidWhy);
    PlanName = RkgDispCalcPort0EdidPlanName(Plan);
  }
  RkgLockAcquire(&Disp->Lock);
  // 新接上那台的 EDID 也记一次指纹（冻结的那一份已经记上时不动它，写回判定才比得出"换过"）。
  RkgDispModePort0EdidNote(Disp);
  if (Disp->Tgt[RKG_DISP_PORT0].EdidValid != 0) {
    NewLen = Disp->Tgt[RKG_DISP_PORT0].EdidLen;
  }
  (VOID)InterlockedExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 1);
  (VOID)InterlockedExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0);
  RkgLockRelease(&Disp->Lock);
  if ((Steps & RKG_DISP_P0HPD_READ_EDID) != 0u) {
    GpuLog(NT_SUCCESS(St) ? 'I' : 'W', RKG_DISP_LOG_MODE " port 0 connected: edid re-read (%s%s%s) status 0x%08x, %lu "
           "byte(s) cached (was %lu, valid %lu); target 0 mode list rebuilt from it at the next enumeration%s; %s",
           PlanName, (EdidWhy != NULL) ? ": " : "", (EdidWhy != NULL) ? EdidWhy : "",
           (ULONG)St, NewLen, OldLen, OldValid,
           (NewLen != 0) ? "" : " (no edid: only the takeover mode is reported)",
           (Plan == RKG_DISP_P0EDID_PHY_LOCK) ? "phy0 phase-locked for the read and back in reset, vp2 timing and "
                                              "controller config untouched" : "no register written");
  } else {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 connected: edid not read (FirstPortModeset %lu: hdmi0 stays with the firmware, "
           "only the takeover mode is reported); no register written", Disp->FirstPortModeset);
  }
}

// ---- 显示器关闭时按端口停输出与恢复 ---------------------------------------------------------------------------------
// 两个入口按 RkgDispCalcPowerSteps 的步骤表逐步做，失败按 RkgDispCalcPowerFail 处置，每步一行 disp.power:。
// 两个口的关停都先置 avmute 并等 50 ms（见 dispout_calc.c 的 RkgDispCalcPowerSteps）。
//   端口 1 关停 = 拔线撤回里断开输出的六步（置 avmute → 关链路 → 关图层 → 撤回 VP1 → PHY1 复位 → TX_ON；
//     RkgDispModeOffLocked 按同一张表走），不清连接态、生效模式与源的地址记录：恢复要按它们重做，系统也不该看到断开。
//   端口 1 恢复 = 插回的点亮序列按 Port1Applied 重做（失败按 1080p60 再试，同换模式），再绑 ESMART0、写当前扫描地址。
//   端口 0 关停 = 核对 → 置 avmute → 关链路 → 关窗口 → VP2 进待机并等回执 → PHY0 三个复位置位（先静音并关扰码、清显示器 SCDC，
//     再停止出图、最后动像素时钟）。停止设备交还固件靠快照与重走时钟，关停前先核对这两项。
//   端口 0 恢复 = 核对（开关、连接态、Port0AppliedValid）→ 经内部纯尝试函数 RkgDispPort0TryModeLocked 按 Port0Applied
//     重做六步（失败且非 1080p60 时按 1080p60 回落再试一次，绝不写回固件快照、绝不排 10 秒重写回；两次都失败按
//     RkgDispModeOffLocked 关输出并清 Tgt[0].Connected，由调用方在锁外报断开）→ 写当前扫描地址。
// 单独关 TMDS 输出没有参考依据，不用。PASSIVE，调用方持 Disp->Lock。
#define RKG_DISP_PWR_RES_OK    0u     // 这一步做完
#define RKG_DISP_PWR_RES_FAIL  1u     // 这一步失败，按 RkgDispCalcPowerFail 处置
#define RKG_DISP_PWR_RES_DONE  2u     // 不用往下做（本口没连着或没有要恢复的输出），算成功
#define RKG_DISP_PWR_DETAIL    256u   // 每步日志里"做了什么"那一段的长度

// 前提核对。端口 0：开关、VOP2 主窗；上电另核对连接态（RkgDispPort0Connected）与 Port0AppliedValid，不满足时回 DONE、
// 不点亮；关停另要有效快照与重走时钟（停止设备交还固件时要按它们写回、重走 PHY0，没有就一笔不写）。
// 端口 1 只在恢复时核对：没连着或没有要恢复的输出时回 DONE、不点亮；前提不满足回 FAIL（调用方按关输出收口）。
static ULONG
RkgDispPowerCheck (PRKG_DISP Disp, ULONG Port, BOOLEAN On, PCHAR Detail, PCSTR *Why)
{
  if (Port == RKG_DISP_PORT0) {
    if (Disp->FirstPortModeset == 0) {
      *Why = "FirstPortModeset is 0";
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "FirstPortModeset %lu: port 0 stays with the firmware, no register "
                               "written", Disp->FirstPortModeset);
      return RKG_DISP_PWR_RES_FAIL;
    }
    if (Disp->Vop2 == NULL) {
      *Why = "vop2 window is not mapped";
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "vop2 window is not mapped, no register written");
      return RKG_DISP_PWR_RES_FAIL;
    }
    if (On) {
      if (!RkgDispPort0Connected(Disp)) {
        (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "Tgt[0].Connected 0: port 0 stays off");
        return RKG_DISP_PWR_RES_DONE;
      }
      if (Disp->Port0.Port0AppliedValid == 0) {
        (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL,
                                 "Port0AppliedValid 0: no output to bring back, port 0 stays off until the next commit");
        return RKG_DISP_PWR_RES_DONE;
      }
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL,
                               "FirstPortModeset %lu, connected, applied mode %ux%u clk %u khz, phy0 touched %lu",
                               Disp->FirstPortModeset, (ULONG)Disp->Port0.Port0Applied.HDisplay,
                               (ULONG)Disp->Port0.Port0Applied.VDisplay, (ULONG)Disp->Port0.Port0Applied.ClockKhz,
                               Disp->Port0.Port0PhyTouched);
      return RKG_DISP_PWR_RES_OK;
    }
    if (Disp->Post.Port0Snap.Valid == 0) {
      *Why = "no port 0 snapshot";
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "Port0Snap.Valid 0: nothing to write back on stop, "
                               "no register written");
      return RKG_DISP_PWR_RES_FAIL;
    }
    if (Disp->Port0.Port0RelockKhz == 0) {
      (VOID)RkgDispCalcPort0NoClock(0u, &Disp->Port0.Port0NoClock);   // 与换模式的拒绝同一原因、同一计数
      *Why = "no relock clock (phy0 could not be brought back)";
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "relock clock 0 khz (%s: %s): phy0 could not be "
                               "re-initialized on stop, no register written (no-clock refusals %lu)",
                               RkgDispCalcPort0SnapPhyName(Disp->Port0.Port0SnapPhy),
                               (Disp->Port0.Port0SnapPhyWhy != NULL) ? Disp->Port0.Port0SnapPhyWhy : "unknown",
                               (ULONG)Disp->Port0.Port0NoClock);
      return RKG_DISP_PWR_RES_FAIL;
    }
    (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "FirstPortModeset %lu, snapshot valid, relock clock %lu khz, "
                             "Port0AppliedValid %lu", Disp->FirstPortModeset, Disp->Port0.Port0RelockKhz,
                             Disp->Port0.Port0AppliedValid);
    return RKG_DISP_PWR_RES_OK;
  }

  if (Disp->Tgt[RKG_DISP_PORT1].Connected == 0) {
    (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "Tgt[1].Connected 0: port 1 stays off");
    return RKG_DISP_PWR_RES_DONE;
  }
  if (Disp->Port1.Port1AppliedValid == 0) {
    (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "Port1AppliedValid 0: no output to bring back, port 1 "
                             "stays off until the next commit");
    return RKG_DISP_PWR_RES_DONE;
  }
  // 关停时 VP1 已撤回，DSP_IF_EN 的 hdmi1 位写回了进入前值：按接上路径的完整核对（hdmi1_free 参与判定）。
  // 恢复路径没走关停时，恢复表在这一步之前先走一遍关停（RKG_DISP_PWR_F_LIT），这一句照样成立。
  if (!RkgDispPort1PreflightEx(Disp, FALSE, NULL, FALSE)) {
    *Why = "port 1 preflight missing";
    (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "preflight did not report ready (values in the disp.mode preflight "
                             "line above), no register written");
    return RKG_DISP_PWR_RES_FAIL;
  }
  (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "connected, applied mode %ux%u clk %u khz, preflight ready",
                           (ULONG)Disp->Port1.Port1Applied.HDisplay,
                           (ULONG)Disp->Port1.Port1Applied.VDisplay, (ULONG)Disp->Port1.Port1Applied.ClockKhz);
  return RKG_DISP_PWR_RES_OK;
}

// 按当前模式重做点亮。
// 端口 0：按 RkgDispCalcPort0PowerOnNextTry 先试请求模式（Port0Applied，几何按 RkgDispCalcPowerPort0Geom 三级次序），
// 失败且请求模式不是 1080p60 时再按 1080p60（VIC 16，同桌面窗口按原源尺寸与行距整屏缩放到 1920x1080）试一次；
// 每次尝试经内部纯尝试函数 RkgDispPort0TryModeLocked（不写回快照、不排 10 秒重写回）。支持 DispTestCommitFail bit4
// （仅请求模式失败）与 bit5（每次尝试都失败）。都失败回 FAIL，由 RkgDispPortPower 按关输出收口并清连接态，调用方在锁外报断开。
// 端口 1：换模式的尝试循环 RkgDispPort1TryLocked（TX_ON 已在关停时恢复，一次性准备重做）；请求的模式失败按 1080p60 再试，
// 成功就把 Port1Applied 记为实际点亮的那一条、*Why 给第一次失败的那一步（同 RkgDispPort1SetMode）。
static ULONG
RkgDispPowerProgram (PRKG_DISP Disp, ULONG Port, PCHAR Detail, PCSTR *Why)
{
  RKG_DISP_EDID_MODE Mode;
  RKG_DISP_EDID_MODE Fallback;
  const RKG_DISP_EDID_MODE *Try = NULL;
  uint32_t           Kind = RKG_DISP_P1TRY_NONE;
  PCSTR              W = NULL;
  PCSTR              W2 = NULL;
  RKG_DISP_WIN_GEOM  Geom;
  uint32_t           WinClass;
  uint32_t           Scaling = 0u;
  uint32_t           Stereo;
  ULONG              Feed;

  if (Port == RKG_DISP_PORT0) {
    const RKG_DISP_EDID_MODE *FallbackPtr = NULL;
    const RKG_DISP_EDID_MODE *LitMode = NULL;
    RKG_DISP_WIN_GEOM         OrigGeom;
    RKG_DISP_WIN_GEOM         LitGeom;
    ULONG                     OrigGeomValid;
    ULONG64                   Port0Win;
    ULONG                     AppliedPitch;
    ULONG                     Test;
    uint32_t                  SrcW = 0u;
    uint32_t                  SrcH = 0u;
    uint32_t                  SrcPitch = 0u;
    uint32_t                  K;
    uint32_t                  Next;
    uint32_t                  LitKind = RKG_DISP_P1TRY_NONE;
    uint32_t                  LitGeomSrc = RKG_DISP_P0PWR_GEOM_NONE;
    uint32_t                  FirstStep = RKG_DISP_P0SET_STEP_CHECK;
    uint32_t                  LastStep = RKG_DISP_P0SET_STEP_CHECK;
    uint32_t                  Tries = 0u;
    PCSTR                     FirstWhy = NULL;
    PCSTR                     LastWhy = NULL;
    BOOLEAN                   Lit = FALSE;

    Mode = Disp->Port0.Port0Applied;
    OrigGeom = Disp->Port0.Port0Geom;
    OrigGeomValid = Disp->Port0.Port0GeomValid;
    Port0Win = (ULONG64)InterlockedCompareExchange64(&Disp->Port0.Port0Win, 0, 0);
    AppliedPitch = Disp->Port0.Port0AppliedPitch;
    Feed = Disp->Tgt[RKG_DISP_PORT0].Feed;
    Stereo = (Feed < RKG_DISP_SRC_COUNT && Disp->Src[Feed].Stereo != 0) ? 1u : 0u;
    if (Feed < RKG_DISP_SRC_COUNT) {
      SrcW = (uint32_t)Disp->Src[Feed].Mode.Width;
      SrcH = (uint32_t)Disp->Src[Feed].Mode.Height;
      SrcPitch = (uint32_t)Disp->Src[Feed].Mode.Pitch;
      Scaling = (uint32_t)Disp->Src[Feed].Port0Scaling;
    }
    WinClass = RkgDispCalcScaleWinClass((uint32_t)Disp->Desk.DeskWin[RKG_DISP_PORT0]);
    Test = RkgDispReadTestCommitFail(Disp);
    RtlZeroMemory(&Fallback, sizeof(Fallback));
    RtlZeroMemory(&LitGeom, sizeof(LitGeom));
    if (RkgDispEdidModeFromVic(16u, &Fallback)) {
      FallbackPtr = &Fallback;
    }
    K = RkgDispCalcPort0PowerOnNextTry(RKG_DISP_P1TRY_NONE, &Mode, FallbackPtr);
    while (K != RKG_DISP_P1TRY_NONE) {
      PCSTR    TryLabel = (K == RKG_DISP_P1TRY_REQUEST) ? "requested" : "1080p60 fallback";
      PCSTR    TryWhy = NULL;
      uint32_t TryStep = RKG_DISP_P0SET_STEP_CHECK;
      uint32_t GeomSrc = RKG_DISP_P0PWR_GEOM_NONE;
      uint32_t TestBit = 0u;
      BOOLEAN  GeomOk = FALSE;

      Try = (K == RKG_DISP_P1TRY_REQUEST) ? &Mode : FallbackPtr;
      Tries++;
      if (!RkgDispModeUsable(Disp, RKG_DISP_PORT0, Try, Stereo, &TryWhy)) {
        TryWhy = (TryWhy != NULL) ? TryWhy : "mode not usable";
        TryStep = RKG_DISP_P0SET_STEP_CHECK;
      } else {
        if (K == RKG_DISP_P1TRY_REQUEST) {
          GeomOk = (RkgDispCalcPowerPort0Geom(WinClass, Try, (uint32_t)OrigGeomValid, &OrigGeom, SrcW, SrcH, SrcPitch,
                                              Scaling, (uint64_t)Port0Win, (uint32_t)AppliedPitch, &Geom,
                                              &GeomSrc) != 0u) ? TRUE : FALSE;
          if (!GeomOk) {
            TryWhy = "no layer geometry for port 0";
            TryStep = RKG_DISP_P0SET_STEP_CHECK;
            GpuLog('W', RKG_DISP_LOG_POWER " port 0 on try (%s): no usable window geometry (Port0GeomValid %lu, "
                   "feed %lu, src %ux%u pitch %u, Port0Win 0x%016llx, mode %ux%u, applied pitch %lu, scaling %u, "
                   "win class %u)", TryLabel, OrigGeomValid, Feed, SrcW, SrcH, SrcPitch, (ULONGLONG)Port0Win,
                   (ULONG)Try->HDisplay, (ULONG)Try->VDisplay, AppliedPitch, Scaling, WinClass);
          }
        } else {
          // 1080p60 回落：保持当前桌面窗口（Disp->Desk.DeskWin[0]，不退回 ESMART2），以原源宽高与行距整屏缩放到 1920x1080
          // （Scaling = 0，按 STRETCHED 整屏铺满，确保 4K 桌面原缓冲在 1080p60 下完整可见）；若原源尺寸不可缩放，
          // 退回 1920x1080 1:1 几何并记 W，避免几何报错阻塞 1080p60 的默认模式点亮。
          uint32_t FbSrcW = (OrigGeomValid != 0 && OrigGeom.SrcW != 0u && OrigGeom.SrcH != 0u && OrigGeom.Pitch != 0u)
                              ? OrigGeom.SrcW : SrcW;
          uint32_t FbSrcH = (OrigGeomValid != 0 && OrigGeom.SrcW != 0u && OrigGeom.SrcH != 0u && OrigGeom.Pitch != 0u)
                              ? OrigGeom.SrcH : SrcH;
          uint32_t FbSrcPitch = (OrigGeomValid != 0 && OrigGeom.SrcW != 0u && OrigGeom.SrcH != 0u &&
                                 OrigGeom.Pitch != 0u) ? OrigGeom.Pitch : SrcPitch;

          GeomOk = (RkgDispCalcPowerPort0Geom(WinClass, Try, 0u, NULL, FbSrcW, FbSrcH, FbSrcPitch, 0u, 0u, 0u, &Geom,
                                              &GeomSrc) != 0u) ? TRUE : FALSE;
          if (!GeomOk) {
            RkgDispCalcGeomIdentity(Try->HDisplay, Try->VDisplay, Try->HDisplay * 4u, &Geom);
            GeomSrc = RKG_DISP_P0PWR_GEOM_NONE;
            GeomOk = TRUE;
            GpuLog('W', RKG_DISP_LOG_POWER " port 0 on try (%s): source %ux%u pitch %u cannot scale to %ux%u on "
                   "window %lu (win class %u); using 1:1 %ux%u pitch %u geometry", TryLabel, FbSrcW, FbSrcH,
                   FbSrcPitch, (ULONG)Try->HDisplay, (ULONG)Try->VDisplay, Disp->Desk.DeskWin[RKG_DISP_PORT0], WinClass,
                   Geom.SrcW, Geom.SrcH, Geom.Pitch);
          }
        }
        if (GeomOk) {
          if (RkgDispCalcTestPowerOnFail((uint32_t)Test, RKG_DISP_PORT0, K) != 0u) {
            TestBit = ((Test & RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_ALL) != 0u)
                        ? RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_ALL
                        : RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_REQ;
          }
          Lit = RkgDispPort0TryModeLocked(Disp, Try, &Geom, Stereo, FALSE, TestBit, "power on", &TryStep, &TryWhy);
          if (Lit) {
            LitKind = K;
            LitMode = Try;
            LitGeom = Geom;
            LitGeomSrc = GeomSrc;
            GpuLog('I', RKG_DISP_LOG_POWER " port 0 on try (%s): %ux%u clk %u khz vic %u ok (window %lu, "
                   "layer %ux%u pitch %u -> (%u,%u,%u,%u) scale 0x%04x 0x%04x skip %u, %s)", TryLabel,
                   (ULONG)Try->HDisplay, (ULONG)Try->VDisplay, (ULONG)Try->ClockKhz, (ULONG)Try->Vic,
                   Disp->Desk.DeskWin[RKG_DISP_PORT0], Geom.SrcW, Geom.SrcH, Geom.Pitch, Geom.Plan.DstX, Geom.Plan.DstY,
                   Geom.Plan.DstW, Geom.Plan.DstH, Geom.Plan.FactorX, Geom.Plan.FactorY, Geom.Plan.Skip,
                   (GeomSrc != RKG_DISP_P0PWR_GEOM_NONE) ? RkgDispCalcPowerPort0GeomSourceName(GeomSrc)
                                                         : "1080p60 identity fallback");
            break;
          }
        }
      }
      TryWhy = (TryWhy != NULL) ? TryWhy : "unknown step";
      LastWhy = TryWhy;
      LastStep = TryStep;
      if (K == RKG_DISP_P1TRY_REQUEST) {
        FirstWhy = TryWhy;
        FirstStep = TryStep;
      }
      Next = RkgDispCalcPort0PowerOnNextTry(K, &Mode, FallbackPtr);
      GpuLog('W', RKG_DISP_LOG_POWER " port 0 on try (%s): %ux%u clk %u khz vic %u FAILED at step %lu (%s; "
             "DispTestCommitFail 0x%lx test bit 0x%lx), %s", TryLabel, (ULONG)Try->HDisplay, (ULONG)Try->VDisplay,
             (ULONG)Try->ClockKhz, (ULONG)Try->Vic, (ULONG)TryStep, TryWhy, Test, (ULONG)TestBit,
             (Next == RKG_DISP_P1TRY_FALLBACK) ? "retrying at 1080p60 (vic 16)" : "no more tries");
      // 上一次尝试走到第 3 步控制器/链路之后失败（如 4K60 第 4 步 PHY lane 失败），趁 VP2 时钟还开着先把扰码与显示器 SCDC
      // 清掉，避免 1080p60 回落在第 1/2 步失败时把 SCDC 0x20 留在 1/40 扰码开状态。
      if (Next != RKG_DISP_P1TRY_NONE && TryStep >= RKG_DISP_P0SET_STEP_CTRL) {
        RkgDispModeLinkOff(Disp, RKG_DISP_PORT0);
      }
      K = Next;
    }
    if (Lit) {
      if (LitKind == RKG_DISP_P1TRY_REQUEST) {
        (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL,
                                 "%ux%u clk %u khz vic %u: phy0 pll, vp2 timing, hdmi0 controller, phy0 lane, avmute clear, "
                                 "layer %ux%u pitch %u -> (%u,%u,%u,%u) scale 0x%04x 0x%04x skip %u (%s)",
                                 (ULONG)LitMode->HDisplay, (ULONG)LitMode->VDisplay, (ULONG)LitMode->ClockKhz,
                                 (ULONG)LitMode->Vic, LitGeom.SrcW, LitGeom.SrcH, LitGeom.Pitch, LitGeom.Plan.DstX,
                                 LitGeom.Plan.DstY, LitGeom.Plan.DstW, LitGeom.Plan.DstH, LitGeom.Plan.FactorX,
                                 LitGeom.Plan.FactorY, LitGeom.Plan.Skip,
                                 RkgDispCalcPowerPort0GeomSourceName(LitGeomSrc));
        return RKG_DISP_PWR_RES_OK;
      }
      *Why = (FirstWhy != NULL) ? FirstWhy : "unknown step";
      GpuLog('I', RKG_DISP_LOG_POWER " port 0 on fallback ok: %ux%u clk %u khz vic %u lit on window %lu "
             "(layer %ux%u pitch %u -> (%u,%u,%u,%u) scale 0x%04x 0x%04x skip %u) after requested %ux%u clk %u khz "
             "failed at step %lu (%s)", (ULONG)LitMode->HDisplay, (ULONG)LitMode->VDisplay, (ULONG)LitMode->ClockKhz,
             (ULONG)LitMode->Vic, Disp->Desk.DeskWin[RKG_DISP_PORT0], LitGeom.SrcW, LitGeom.SrcH, LitGeom.Pitch,
             LitGeom.Plan.DstX, LitGeom.Plan.DstY, LitGeom.Plan.DstW, LitGeom.Plan.DstH, LitGeom.Plan.FactorX,
             LitGeom.Plan.FactorY, LitGeom.Plan.Skip, (ULONG)Mode.HDisplay, (ULONG)Mode.VDisplay,
             (ULONG)Mode.ClockKhz, (ULONG)FirstStep, *Why);
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL,
                               "%ux%u clk %u khz failed at step %lu (%s), lit at %ux%u clk %u khz fallback instead "
                               "(layer %ux%u pitch %u -> (%u,%u,%u,%u) scale 0x%04x 0x%04x skip %u)",
                               (ULONG)Mode.HDisplay, (ULONG)Mode.VDisplay, (ULONG)Mode.ClockKhz, (ULONG)FirstStep, *Why,
                               (ULONG)LitMode->HDisplay, (ULONG)LitMode->VDisplay, (ULONG)LitMode->ClockKhz,
                               LitGeom.SrcW, LitGeom.SrcH, LitGeom.Pitch, LitGeom.Plan.DstX, LitGeom.Plan.DstY,
                               LitGeom.Plan.DstW, LitGeom.Plan.DstH, LitGeom.Plan.FactorX, LitGeom.Plan.FactorY,
                               LitGeom.Plan.Skip);
      return RKG_DISP_PWR_RES_OK;
    }
    *Why = (LastWhy != NULL) ? LastWhy : ((FirstWhy != NULL) ? FirstWhy : "unknown step");
    if (Tries > 1u) {
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL,
                               "%ux%u clk %u khz failed at step %lu (%s) and 1080p60 fallback failed at step %lu (%s); "
                               "no snapshot write back, shutting port 0 off", (ULONG)Mode.HDisplay,
                               (ULONG)Mode.VDisplay, (ULONG)Mode.ClockKhz, (ULONG)FirstStep,
                               (FirstWhy != NULL) ? FirstWhy : "unknown step", (ULONG)LastStep, *Why);
    } else {
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL,
                               "%ux%u clk %u khz failed at step %lu (%s), no retry; no snapshot write back, shutting "
                               "port 0 off", (ULONG)Mode.HDisplay, (ULONG)Mode.VDisplay, (ULONG)Mode.ClockKhz,
                               (ULONG)LastStep, *Why);
    }
    return RKG_DISP_PWR_RES_FAIL;
  }

  // 端口 1：与换模式同一个尝试循环（请求 = 关停前的生效模式，没有提交前的模式），失败处置相同：都没点亮时步骤表
  // 停下，RkgDispPortPower 按关输出收口、报断开。
  Mode = Disp->Port1.Port1Applied;
  Stereo = RkgDispModeStereoNow(Disp, RKG_DISP_PORT1);
  if (RkgDispPort1TryLocked(Disp, &Mode, NULL, Stereo, Stereo, 0u, &Fallback, &Try, &Kind, &W, &W2)) {
    Disp->Port1.Port1Applied = *Try;
    if (Kind == RKG_DISP_P1TRY_REQUEST) {
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "%ux%u clk %u khz vic %u lit (pll -> vp1 -> controller -> lane "
                               "-> avmute)", (ULONG)Mode.HDisplay, (ULONG)Mode.VDisplay, (ULONG)Mode.ClockKhz,
                               (ULONG)Mode.Vic);
      return RKG_DISP_PWR_RES_OK;
    }
    *Why = (W != NULL) ? W : "unknown step";
    (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "%ux%u clk %u khz failed at %s, lit at %ux%u clk %u khz instead "
                             "(desktop binds only if the committed mode fits)", (ULONG)Mode.HDisplay,
                             (ULONG)Mode.VDisplay, (ULONG)Mode.ClockKhz, *Why, (ULONG)Try->HDisplay,
                             (ULONG)Try->VDisplay, (ULONG)Try->ClockKhz);
    return RKG_DISP_PWR_RES_OK;
  }
  *Why = (W2 != NULL) ? W2 : ((W != NULL) ? W : "unknown step");
  (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "%ux%u clk %u khz failed at %s and every retry failed (the last at "
                           "%s)", (ULONG)Mode.HDisplay, (ULONG)Mode.VDisplay, (ULONG)Mode.ClockKhz,
                           (W != NULL) ? W : "unknown step", *Why);
  return RKG_DISP_PWR_RES_FAIL;
}

// 唤醒最后一步：桌面窗口按待写描述与喂本口的源最近一次翻页记下的主表面重写（RkgDispDeskRewrite：与翻页同一个判定，
// 整张表、窗口不归本驱动描述时只写地址，配不上描述时不写），经慢路径写并等读回。换模式第 6 步只记了描述、关着窗口，
// 这一步把窗口按新几何打开，不等下一次翻页。源的地址记录不改：本口恢复出帧后翻页照常写。
static ULONG
RkgDispPowerScan (PRKG_DISP Disp, ULONG Port, PCHAR Detail, PCSTR *Why)
{
  ULONG64  Pa = 0;
  ULONG64  Now;
  PCSTR    What = NULL;
  uint32_t Res;

  Res = RkgDispDeskRewrite(Disp, Port, &Pa, &What);
  Now = RkgDispReadBase(Disp, Port);
  (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "source %lu main 0x%016llx, scan 0x%016llx: %s",
                           Disp->Tgt[Port].Feed, (ULONGLONG)Pa, (ULONGLONG)Now, (What != NULL) ? What : "unknown");
  if (Res == RKG_DISP_DESK_RW_FAIL) {
    *Why = "desktop window rewrite not confirmed";
    return RKG_DISP_PWR_RES_FAIL;
  }
  return RKG_DISP_PWR_RES_OK;
}

// 执行一步。每步的 Detail 写做了什么、取值多少；*Why 只在失败（或退回成功）时给静态原因串。
static ULONG
RkgDispPowerStep (PRKG_DISP Disp, ULONG Port, BOOLEAN On, uint32_t Step, PCHAR Detail, PCSTR *Why)
{
  ULONG Was;

  switch (Step) {
    case RKG_DISP_PWR_STEP_CHECK:
      return RkgDispPowerCheck(Disp, Port, On, Detail, Why);
    case RKG_DISP_PWR_STEP_LAYER_OFF:
      if (Port == RKG_DISP_PORT0) {
        // 第一个口：先关本口的叠加窗口与光标窗口（中断同步里各一笔、不等；光标不撤回图层），再关当前桌面窗口
        // （RkgDispModePort0DeskOff：本口在出帧时清使能位并等提交位自清；VP2 已待机或 PHY0 复位置位着、没有像素时钟时
        // 不等，窗口已关时一笔不写）。描述留着：唤醒按生效模式重做换模式，第 6 步重新记描述并重开光标窗口，翻页按
        // 描述重开桌面窗口；叠加窗口等下一次多平面翻页。关不上不判失败：随后的待机让 VP2 不再取数，原因写进这一步的细节。
        RKG_DISP_P0DESK_OFF D;

        RkgDispMpoPortClose(Disp, RKG_DISP_PORT0);
        RkgDispCursorPortOff(Disp, RKG_DISP_PORT0, "port 0 power off");
        RkgDispModePort0DeskOff(Disp, Disp->Port0.Port0PhyTouched, &D);
        if (D.Closed && D.Halt == RKG_DISP_P0VP_NO_CLOCK) {
          RkgDispModePort0NoClockLog(Disp, "power off", &D);
        }
        (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "desktop window %lu %s%s%s%s%s",
                                 Disp->Desk.DeskWin[RKG_DISP_PORT0],
                                 !D.Closed ? "not closed"
                                 : ((D.Plan == RKG_DISP_P0CLOSE_SKIP) ? "already closed, nothing written"
                                 : ((D.Plan == RKG_DISP_P0CLOSE_NOWAIT) ? "close written without waiting" : "closed")),
                                 (D.Why != NULL) ? ": " : "", (D.Why != NULL) ? D.Why : "",
                                 (D.Halt != RKG_DISP_P0VP_RUN) ? "; " : "",
                                 (D.Halt != RKG_DISP_P0VP_RUN) ? RkgDispCalcPort0VpHaltName(D.Halt) : "");
        InterlockedExchange(&Disp->Port0.Port0WantDone, 0);
        return RKG_DISP_PWR_RES_OK;
      }
      Was = Disp->Port1.Port1LayerBound;
      RkgDispLayerUnbind(Disp, RKG_DISP_WIN_ESMART0, RKG_DISP_PORT1);
      Disp->Port1.Port1LayerBound = 0;                 // 恢复时由 RkgDispPort1Bind 重新绑
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "desktop closed (was bound %lu)", Was);
      return RKG_DISP_PWR_RES_OK;
    case RKG_DISP_PWR_STEP_AVMUTE_ON:
      // 置不上（控制器时钟关着、访问被拒）不判失败：avmute 只让显示器先静音，原因已由 disp.hdmi 那一行写出。
      Was = (ULONG)RkgDispModeAvmuteOn(Disp, Port);
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "avmute %s", (Was != 0u)
                               ? "set, waited 50 ms before the phy goes off"
                               : "not set (controller clocks off or port not lit; reason in the disp.hdmi line), continuing");
      return RKG_DISP_PWR_RES_OK;
    case RKG_DISP_PWR_STEP_VP_OFF:
      {
        // 第一个口只在出帧时等待机回执（DSP_HOLD_VALID）：VP2 已待机或没有像素时钟时不会再有帧结束，等只会等满预算。
        uint32_t Halt = RKG_DISP_P0VP_RUN;
        uint32_t Ctrl = 0u;
        uint32_t Released = 0u;

        if (Port == RKG_DISP_PORT0) {
          Halt = RkgDispModePort0Halt(Disp, Disp->Port0.Port0PhyTouched, &Ctrl, &Released);
        }
        // 窗口已在上一步关掉、待机还没写：本口是最后一个出帧的口时，四个 Cluster 域的关电要在这里随本口的帧起点生效
        RkgDispPwrPdOffBeforeStandby(Disp, Port, (Halt == RKG_DISP_P0VP_RUN) ? TRUE : FALSE);
        RkgDispModeVpOff(Disp, Port, (Halt == RKG_DISP_P0VP_RUN) ? TRUE : FALSE);
        (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "vp%lu standby%s (lit now %lu)%s%s",
                                 RkgDispPortHw[Port].Vp,
                                 (Port == RKG_DISP_PORT1) ? ", interface bits and dclk source restored"
                                                          : " (interface bits and dclk source stay as the firmware set them)",
                                 (ULONG)RkgDispVpLit(Disp, Port),
                                 (Halt != RKG_DISP_P0VP_RUN) ? "; hold not waited: " : "",
                                 (Halt != RKG_DISP_P0VP_RUN) ? RkgDispCalcPort0VpHaltName(Halt) : "");
      }
      return RKG_DISP_PWR_RES_OK;
    case RKG_DISP_PWR_STEP_LINK_OFF:
      // 两个口关停都将关链路排在置 avmute 之后、关图层与停 VP 之前，此时控制器三路时钟仍打开（与关输出共用同一决定与入口）。
      // 进过立体的口在同一个时机停厂商信息帧；从未进过立体的口不多写一笔。扰码状态为"关"或"未知"且显示器未声明
      // SCDC 时一笔不写。结论写在上一行 disp.hdmi 的 link off 里；这一步不判失败（失败的对象、字段与取值已由那一侧写出）。
      {
        BOOLEAN VsiDone = RkgDispModeVsiShutdown(Disp, Port, "display power off");

        RkgDispModeLinkOff(Disp, Port);
        (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "scrambler state now %s, scramb_config0 last wrote 0x%lx "
                                 "(values in the disp.hdmi link off line)%s",
                                 RkgDispCalcLinkStateName(Disp->Link[Port].State),
                                 Disp->Link[Port].ScrambLast,
                                 (VsiDone != FALSE)
                                     ? ((Disp->InfoFrame.VsiState[Port] == RKG_DISP_VSI_STATE_OFF)
                                            ? "; vsi cleared before the link went off"
                                            : "; vsi cleanup attempted, not confirmed off")
                                     : "");
      }
      return RKG_DISP_PWR_RES_OK;
    case RKG_DISP_PWR_STEP_PHY_OFF:
      if (Port == RKG_DISP_PORT1) {
        RkgDispHdptxStopCleanup(Disp, RKG_DISP_PORT1);
        (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "phy1 resets asserted (released now %lu)",
                                 (ULONG)RkgDispHdptxResetsReleased(Disp, RKG_DISP_PORT1));
        return RKG_DISP_PWR_RES_OK;
      }
      if (!RkgDispHdptxPhyPowerOff(Disp, RKG_DISP_PORT0)) {
        *Why = "phy0 resets not asserted";
        (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "reason in the disp.phy power off line above, port 0 keeps its "
                                 "output");
        return RKG_DISP_PWR_RES_FAIL;
      }
      // PHY0 不再是快照里的样子：之后停止设备写回固件快照时先按重走时钟重走它。
      Disp->Port0.Port0PhyTouched = RkgDispCalcPort0PhyTouchedNext(Disp->Port0.Port0PhyTouched, 1u, 0u);
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "phy0 init/cmn/lane resets asserted after the vp2 standby, "
                               "desktop window closed by the layer off step, phy0 touched %lu", Disp->Port0.Port0PhyTouched);
      return RKG_DISP_PWR_RES_OK;
    case RKG_DISP_PWR_STEP_TXON_OFF:
      RkgDispHdmiQpTxOnRestore(Disp, RKG_DISP_PORT1);
      Disp->LightUp.ModePrepared = FALSE;               // 恢复时一次性准备（GRF 复用、TX_ON）重做
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "tx_on back to its entry level");
      return RKG_DISP_PWR_RES_OK;
    case RKG_DISP_PWR_STEP_PROGRAM:
      return RkgDispPowerProgram(Disp, Port, Detail, Why);
    case RKG_DISP_PWR_STEP_LAYER_ON:
      Was = Disp->Tgt[RKG_DISP_PORT1].Feed;
      if (Was >= RKG_DISP_SRC_COUNT) {
        (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "no source feeds target 1 (feed 0x%lx), desktop stays unbound", Was);
        return RKG_DISP_PWR_RES_OK;
      }
      RkgDispPort1Bind(Disp, Was, "power on");
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "source %lu, desktop bound %lu", Was, Disp->Port1.Port1LayerBound);
      return RKG_DISP_PWR_RES_OK;
    case RKG_DISP_PWR_STEP_SCAN:
      return RkgDispPowerScan(Disp, Port, Detail, Why);
    default:
      *Why = "unknown power step";
      (VOID)RtlStringCbPrintfA(Detail, RKG_DISP_PWR_DETAIL, "step code %lu is not in the table", (ULONG)Step);
      return RKG_DISP_PWR_RES_FAIL;
  }
}

// 每步一行。失败行同一原因只写第一次 W，之后降为 D（计数照加，结尾那一行写出累计次数）。
static VOID
RkgDispPowerLog (PRKG_DISP Disp, ULONG Port, BOOLEAN On, uint32_t Index, uint32_t Count, uint32_t Step, PCSTR Tag, ULONG Res,
                 PCSTR Why, PCSTR Detail)
{
  CHAR Level = 'I';

  if (Res == RKG_DISP_PWR_RES_FAIL) {
    Level = (Why != NULL && Why == Disp->Mon.PowerLastWhy[Port]) ? 'D' : 'W';
    Disp->Mon.PowerLastWhy[Port] = Why;
  }
  GpuLog(Level, RKG_DISP_LOG_POWER " port %lu %s step %lu/%lu %s%s: %s: %s", Port, On ? "on" : "off", (ULONG)Index + 1u,
         (ULONG)Count, RkgDispCalcPowerStepName(Step), Tag,
         (Res == RKG_DISP_PWR_RES_FAIL) ? "FAILED" : ((Res == RKG_DISP_PWR_RES_DONE) ? "nothing more to do" : "done"), Detail);
}

static BOOLEAN
RkgDispPortPower (PRKG_DISP Disp, ULONG Port, BOOLEAN On, PCSTR *Why)
{
  uint32_t Steps[RKG_DISP_PWR_STEP_MAX];
  uint32_t Flags = 0;
  uint32_t N;
  uint32_t I;
  ULONG    Res;
  PCSTR    W;
  PCSTR    Fallback = NULL;              // 退回恢复成功时第一次失败的原因
  PCSTR    Failed = NULL;                // 没有恢复回来的失败
  PCSTR    PrevWhy = NULL;               // 上一次失败的原因（进门时记，结尾判汇总行要不要降 D）
  PCSTR    Result = "all steps done";
  BOOLEAN  Stopped = FALSE;
  BOOLEAN  Done = FALSE;
  uint32_t VpOffDone = 0u;               // 停止出图（RKG_DISP_PWR_STEP_VP_OFF）这一步回 OK 了没有
  ULONG    Installs = 0;                 // 本次唤醒开始时装过 Gamma 表的次数
  ULONG    CtmWrites = 0;                // 本次唤醒开始时写过 3D 表的次数（装表与事件重装之和）
  uint32_t Redo;                         // 末尾还要补做的颜色表（RKG_DISP_PWRON_COLOR_*）
  CHAR     Detail[RKG_DISP_PWR_DETAIL];

  if (Why != NULL) {
    *Why = NULL;
  }
  if (Disp == NULL) {
    return FALSE;                        // 不设 GpuDisplay：一行都不走
  }
  if (Port >= RKG_DISP_PORT_COUNT || (Disp->PortMask & RKG_DISP_PORT_BIT(Port)) == 0) {
    GpuLog('W', RKG_DISP_LOG_POWER " port %lu %s refused: not a reported display port (port mask 0x%lx), no register written",
           Port, On ? "on" : "off", Disp->PortMask);
    if (Why != NULL) {
      *Why = "port is not reported";
    }
    return FALSE;
  }
  // 进门先记上一次的失败原因：下面的步骤行（RkgDispPowerLog）会把 PowerLastWhy 改为这次的原因，
  // 结尾再比就永远相等了（同一原因只写第一次 W，之后降 D）。
  PrevWhy = Disp->Mon.PowerLastWhy[Port];
  Flags |= (Disp->Mon.PortPowerOff[Port] != 0) ? RKG_DISP_PWR_F_OFF : 0u;
  // 恢复路径只把端口 1 记成关着、没走关停（固件或模拟把 VP1 停了，本驱动的 VP 记录仍是点亮）。
  // 这时恢复表先走一遍关停：撤回 VP1 把 hdmi1 的接口位写回进入前值，前提核对才不会把本驱动自己的使能位读成缺项。
  Flags |= (Port == RKG_DISP_PORT1 && RkgDispVpLit(Disp, RKG_DISP_PORT1)) ? RKG_DISP_PWR_F_LIT : 0u;
  N = RkgDispCalcPowerSteps(Port, On ? 1u : 0u, Flags, Steps, RKG_DISP_PWR_STEP_MAX);
  if (N == 0) {
    GpuLog('I', RKG_DISP_LOG_POWER " port %lu already %s (PortPowerOff %lu), no register written", Port, On ? "on" : "off",
           Disp->Mon.PortPowerOff[Port]);
    return TRUE;
  }
  Installs = Disp->Color.GammaPortCount[Port];
  CtmWrites = Disp->Color.Ctm.Port[Port].InstallCount + Disp->Color.Ctm.Port[Port].ReinstallCount;
  for (I = 0; I < N && !Stopped; I++) {
    Detail[0] = '\0';
    W = NULL;
    Res = RkgDispPowerStep(Disp, Port, On, Steps[I], Detail, &W);
    RkgDispPowerLog(Disp, Port, On, I, N, Steps[I], "", Res, W, Detail);
    if (Steps[I] == RKG_DISP_PWR_STEP_VP_OFF && Res == RKG_DISP_PWR_RES_OK) {
      VpOffDone = 1u;
    }
    if (Res == RKG_DISP_PWR_RES_DONE) {
      Done = TRUE;
      Result = "nothing to bring back";
      break;
    }
    if (Res == RKG_DISP_PWR_RES_OK) {
      if (W != NULL && Fallback == NULL) {
        Fallback = W;                    // 端口 0 或端口 1 回落 1080p60 点亮了
      }
      continue;
    }
    switch (RkgDispCalcPowerFail(Port, Steps[I])) {
      case RKG_DISP_PWR_FAIL_NEXT:
        if (Failed == NULL) {
          Failed = W;
        }
        break;
      default:
        Failed = (W != NULL) ? W : "unknown step";
        Stopped = TRUE;
        break;
    }
  }

  if (!On) {
    // 停止出图做成之后口不再扫描，后面一步失败也记成关着：IOMMU 交还按它判"不在扫描"，下一次唤醒按关着的口重新点亮。
    // 停止出图没做成时口可能仍在扫光圈地址，记成开着，下一次唤醒不做事。
    Disp->Mon.PortPowerOff[Port] = RkgDispCalcPowerOffAfter((Failed != NULL) ? 1u : 0u, VpOffDone);
    // 关输出不关表。表留着，唤醒时按在用的斜坡重装（口在待机时那一次装不进去，会记成待装）。
  } else {
    Disp->Mon.PortPowerOff[Port] = 0;
    // 唤醒步骤走过一遍：恢复接管留下的待重试用掉了。恢复入口这一次仍失败时由它自己重新置上。
    Disp->Mon.PortResumeRetry[Port] = 0;
    if (Port == RKG_DISP_PORT1 && Stopped) {
      // 点不亮：按关输出收口（硬件已撤回，这里只清生效模式与连接态），调用方报断开，同插回失败与换模式两次失败。
      RkgDispModeOffLocked(Disp, RKG_DISP_PORT1, TRUE, RKG_DISP_OFF_PART_FULL);
      Disp->Port1.Port1LayerBound = 0;
    } else if (Port == RKG_DISP_PORT0 && Stopped && Disp->FirstPortModeset != 0 && Disp->Vop2 != NULL) {
      // 端口 0 点不亮：按关停步骤收口（不写回快照、不排 10 秒重写回），清空 EDID 缓存、目标 0 模式表、
      // Port0AppliedValid、Port0GeomValid 与 Tgt[0].Connected 并置 Port0LeftOff = 1，在 DDI 返回后上报断开。
      GpuLog('W', RKG_DISP_LOG_POWER " port 0 on failed (%s): shutting port 0 output off, clearing Tgt[0].Connected, "
             "edid cache and target 0 mode list, and deferring target 0 disconnect report outside the DDI (no snapshot "
             "write back, no 10s retry)", Failed);
      RkgDispModeOffLocked(Disp, RKG_DISP_PORT0, TRUE, RKG_DISP_OFF_PART_FULL);
    } else if (Port == RKG_DISP_PORT0 && Done) {
      // 端口 0 核对判无输出可恢复（未连接或 Port0AppliedValid 为 0）：硬件停在关输出态，置 Port0LeftOff = 1，
      // 避免翻页/中断/可见性/光标向待机 VP2 写入，并保证下一次提交重新点亮。
      Disp->Port0.Port0AppliedValid = 0;
      RkgDispPort0OutSet(Disp, 1, RKG_DISP_PORT0_KEEP);
    }
    // 显示器电源恢复之后，把在用的表装回去。点不亮或留在关输出态时现场仍是待机，判定会记成待装。
    // 按"本次唤醒是否已经装过表"判（比较循环前后的装表计数），不能按"表在用"（GammaPortOn）判：表在待机前
    // 就在用，第二个口唤醒时换模式那条路这次没装表，事件会被挡住。计数变了说明点亮路径本次已装过，不重复装。
    // Gamma 表与 3D 表分开判（RkgDispCalcPowerOnColor）：前面步骤里的颜色事件两样都会处置，Gamma 表不在用时它的
    // 装表次数不变，而 3D 表可能已经在那次事件里重装过；合在一起判会把整张 3D 表再写一遍，画面多一次短暂的
    // 关表再开表。3D 表按它自己的写表次数判：本次没有写成过（没有缓存的矩阵、被挡下或失败）才补一次。
    Redo = RkgDispCalcPowerOnColor((uint32_t)Installs, (uint32_t)Disp->Color.GammaPortCount[Port], (uint32_t)CtmWrites,
                                   Disp->Color.Ctm.Port[Port].InstallCount + Disp->Color.Ctm.Port[Port].ReinstallCount);
    if ((Redo & RKG_DISP_PWRON_COLOR_GAMMA) != 0u) {
      (VOID)RkgDispColorEventGamma(Disp, RKG_DISP_GAMMA_EV_POWER_ON, Port);
    }
    if ((Redo & RKG_DISP_PWRON_COLOR_CTM) != 0u) {
      (VOID)RkgDispCtmReinstall(Disp, Port);
    }
  }
  if (Failed != NULL) {
    Disp->Mon.PowerFails[Port]++;
  }
  GpuLog(((Failed != NULL) ? ((Failed == PrevWhy) ? 'D' : 'W') : 'I'), RKG_DISP_LOG_POWER
         " port %lu %s %s: %s%s%s (PortPowerOff %lu, failures %lu)", Port,
         On ? "on" : "off", (Failed != NULL) ? "FAILED" : "done", (Failed != NULL) ? Failed : Result,
         (Fallback != NULL) ? ", fell back after: " : "", (Fallback != NULL) ? Fallback : "", Disp->Mon.PortPowerOff[Port],
         Disp->Mon.PowerFails[Port]);
  if (Why != NULL) {
    *Why = (Failed != NULL) ? Failed : Fallback;
  }
  return (BOOLEAN)(Failed == NULL);
}

_Use_decl_annotations_
BOOLEAN
RkgDispPortPowerOff (PRKG_DISP Disp, ULONG Port, PCSTR *Why)
{
  return RkgDispPortPower(Disp, Port, FALSE, Why);
}

_Use_decl_annotations_
BOOLEAN
RkgDispPortPowerOn (PRKG_DISP Disp, ULONG Port, PCSTR *Why)
{
  BOOLEAN Ok;

  // 关停最后一个口时随帧关掉的 Cluster 域，在点亮之前打开（写 0 立即生效）
  if (Disp != NULL) {
    RkgDispPwrPortOnLocked(Disp, "port power on");
  }
  Ok = RkgDispPortPower(Disp, Port, TRUE, Why);

  // 退回补读：上电真正点亮（Port0LeftOff == 0）而缓存还空着时，这时时钟已开，直接读一次，只更新缓存与写一行，
  // 不向系统另报子设备状态（报断开会触发再一次关停与上电）。调用方持 Disp->Lock，DDC 在持锁下读
  // （锁序先 Disp->Lock 后 DdcLock，与点亮序列内的读相同）。
  if (Ok && Disp != NULL && Port == RKG_DISP_PORT0 &&
      InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0) == 0 &&
      Disp->Tgt[RKG_DISP_PORT0].Connected == 1 &&
      Disp->Tgt[RKG_DISP_PORT0].EdidValid == 0) {
    NTSTATUS St = RkgDispDdcReadEdid(Disp, RKG_DISP_PORT0);

    GpuLog(NT_SUCCESS(St) ? 'I' : 'W', RKG_DISP_LOG_POWER " port 0 on: edid read after power on: status 0x%08x, %lu "
           "byte(s) cached (valid %lu); the mode list is rebuilt from it at the next enumeration, no child status "
           "reported", (ULONG)St, (ULONG)Disp->Tgt[RKG_DISP_PORT0].EdidLen,
           (ULONG)Disp->Tgt[RKG_DISP_PORT0].EdidValid);
  }
  return Ok;
}

// =====================================================================================================================
// Escape 0xE04 DISP_LINK 的查询。管理级 + Level 2、只读、入参无。PASSIVE，在 Disp->Lock 里复制一份链路
// 记录与生效模式，放锁后读 VOP2 现成的时序与 INT_RAW；第二个口的点时钟源经一次只读映射取 CLKSEL_CON112 [10:9]。
//
// 放锁后的最后一段只持 Disp->Ddc.DdcLock[1] 发一笔 SCDC 读事务，现场读第二个口显示器的 0x50～0x55（三条通道的字符
// 错误计数），门判 = 纯函数 RkgDispCalcScdcErrReadGate（这一口在出图、真实 HPD 高、这台显示器声明 SCDC）。这一段绝不
// 拿 Disp->Lock（锁序：持 Disp->Lock 时可以拿 DDC 锁，反过来不行），整段最多一笔 DDC 事务，等待预算全部沿用
// dispout_ddc.c 的现口径（整笔 2 s 封顶），不加重试、不自造等待。读不到或超时时三项填 0xFFFFFFFF，由新鲜度字段
// 说明这是上一次成功现场读的数（距今毫秒数）还是这个驱动加载以来一次都没读成；不回错、不阻塞换模式。
// 端口 0 不参与这一段：查询在端口 0 不碰 hdmi0 控制器窗、也不发一笔 DDC（VP2 的时序与 INT_RAW 照读，见下一节）。
//
// VP INT_RAW 只读不清。VP_INT_RAW（+0x0C）是锁存的事件位，不是这一瞬间的电平：按位写 INT_CLR（+0x04）清得掉，
// 下一次读 RAW 就不再看到那一位——待机那一路就靠"先写 INT_CLR 清 bit6、再轮询 RAW 等它置起来"拿回执
// 开发板实测：清除后读到 int_raw 0x000002af -> 0x000002ef。
// 这里不清 bit4 仅有一条理由：INT_CLR 是中断服务
// 例程自己的清除源，它每认一次本口中断就按读到的 INT_STATUS 清掉全部已知位（RKG_DISP_VOP2_INT_KNOWN = 0x7D 含
// bit4），诊断在 PASSIVE 抢先清一位，可能抹掉它尚未处理的锁存事件——那是往
// 垂直同步与翻页的路径里插行为，诊断路径不得这么做。不是"清了也没用"：清了用得上，只是不该由诊断去清。
// 开发板判据：隔 10 s 运行两次 gpudiag link，这一位锁存着，第一次欠载之后两次都读得到置位，只判得出"这段
// 时间里有没有出现过欠载"；要数次数看中断计数（0xE03 的 IsrCount、0xE01 的三路 ISR 计数）。
//
// 字符率/码率/时钟比档取当拍的生效模式（Port1Applied / Port0Applied）按链路计划现算，与点亮那一条 link set 日志
// 同一拍口径；Disp->Link[] 里那份 PixelKhz/CharRateKhz/Lane140 只跟"最后一次真动过链路的那一拍"（零写入那一拍
// 不记），不拿来当生效模式的读数——那会让查询和当拍的日志对不上。扰码状态、SCRAMB_CONFIG0 最后写值、SCDC
// 0x01/0x20/0x21/0x40 与写/失败/重写次数、最后原因码都取 Disp->Link[] 缓存（守护与点亮填的尽力记录，不是本次
// 现场读；本次现场读的只有 0x50～0x55 那一段）。链路记录字段口径见
// docs/display/hdmi/hdmi20-tmds/design.md 的"每口的链路状态：三档"与 reference.md 的查询一节。
// =====================================================================================================================

// 一份缓存读数距今的毫秒数：从没记过时刻（0）或时钟没往前走时回 RKG_DISP_LINK_UNREAD；差值超过 32 位能装的
// 毫秒数时夹到 0xFFFFFFFF。SCDC 三项缓存（RegTime100ns）与错误计数缓存（ErrTime100ns）都算这一个量，只这一处。
static uint32_t
RkgDispLinkAgeMs (ULONG64 Then100ns, ULONG64 Now100ns)
{
  ULONG64 Age;

  if (Then100ns == 0 || Now100ns < Then100ns) {
    return RKG_DISP_LINK_UNREAD;
  }
  Age = Now100ns - Then100ns;
  return (uint32_t)((Age >= (ULONG64)0xFFFFFFFFull * 10000ull) ? 0xFFFFFFFFull : (Age / 10000ull));
}

// 读第二个口的点时钟源：一次只读映射 CRU 页，取 CLKSEL_CON112 [10:9]（2 = clk_hdmiphy_pixel1）。映射失败回
// RKG_DISP_LINK_UNREAD，不当成读到 0。只读，绝不写这一窗的任何偏移。
static uint32_t
RkgDispLinkQueryClkSrc (void)
{
  volatile ULONG *Page;
  ULONG           Val = 0;

  Page = RkgDispModeMapPage(RKG_DISP_CRU_PHYS, RKG_DISP_GRF_WIN_LEN);
  if (Page == NULL) {
    return RKG_DISP_LINK_UNREAD;
  }
  Val = RkgDispModeRead32(Page, RKG_DISP_CRU_CLKSEL112_OFF);
  MmUnmapIoSpace((PVOID)Page, RKG_DISP_GRF_WIN_LEN);
  return (uint32_t)((Val >> RKG_DISP_CRU_CLKSEL112_MUX_SHIFT) & 0x3u);
}

// 读回某个口的 VP 时序现成值填进生效区与总尺寸四格与 INT_RAW；VOP2 窗没映射或某项越界时该项不动（保持 0）。
static VOID
RkgDispLinkQueryVpTiming (_In_ PRKG_DISP Disp, _In_ ULONG Port, _Inout_ rkgpu_disp_link *Out)
{
  uint32_t HsEnd, ActEnd, VsEnd, VactEnd, DspCtrl;
  uint32_t Ht = 0, Vt = 0, Ha = 0, Va = 0, Vs = 0, Hs = 0, Pr = 0, Il = 0;
  uint32_t Vp;
  ULONG    Raw = 0;

  Vp = RkgDispPortHw[Port].Vp;
  if (!RkgDispModeVop2Read(Disp, RKG_DISP_VOP2_VP_HTOTAL_HS_END(Vp), &Raw)) {
    return;                                   // VOP2 没映射：读回四项与 INT_RAW 都留 0
  }
  HsEnd = Raw;
  (VOID)RkgDispModeVop2Read(Disp, RKG_DISP_VOP2_VP_HACT_ST_END(Vp), &Raw);
  ActEnd = Raw;
  (VOID)RkgDispModeVop2Read(Disp, RKG_DISP_VOP2_VP_VTOTAL_VS_END(Vp), &Raw);
  VsEnd = Raw;
  (VOID)RkgDispModeVop2Read(Disp, RKG_DISP_VOP2_VP_VACT_ST_END(Vp), &Raw);
  VactEnd = Raw;
  (VOID)RkgDispModeVop2Read(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp), &Raw);
  DspCtrl = Raw;
  if (RkgDispCalcSignalFromTiming(HsEnd, ActEnd, VsEnd, VactEnd, DspCtrl, 0u, &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr,
                                  &Il) != 0u) {
    Out->VpHTotal[Port] = Ht;
    Out->VpVTotal[Port] = Vt;
    Out->VpHActive[Port] = Ha;
    Out->VpVActive[Port] = Va;
  }
  (VOID)RkgDispModeVop2Read(Disp, RKG_DISP_VOP2_VP_INT_RAW(Vp), &Raw);
  Out->IntRaw[Port] = Raw;                    // bit4 = POST_BUF_EMPTY；只读不清（理由见本节开头的注释）
}

// 现场读第二个口显示器的三条通道字符错误计数（SCDC 0x50～0x55），并把这一份与它的时刻缓存进 Disp->Link[1]。
// 放锁后只持 DDC 锁读错误计数——本函数只在 Disp->Lock 已经放掉之后调，
// 锁只由 RkgDispDdcScdcRead 自己拿放 Disp->Ddc.DdcLock[1]，这一段绝不拿 Disp->Lock。
// 整段最多一笔 DDC 事务：0x50 起 6 个字节一次读完（SCDC 入口的字节级循环与 2 s 整笔预算都是现口径，这里不
// 另加等待、不重试）。门判三格不齐时一笔都不发（连 DDC 锁都不拿）。读失败或超时不报错、不阻塞换模式：
// 失败行由 dispout_ddc.c 按"同一口同一原因只写第一次"写好，这里只把出参按缓存填。
// 端口 0 不走这一条：查询在第一个口不发一笔 DDC、不碰 hdmi0 控制器窗（VP2 的时序与 INT_RAW 在上一段读）。
C_ASSERT(RTL_NUMBER_OF(((PRKG_DISP)0)->LightUp.LinkErrSkipSeq) == RKG_DISP_SCDC_ERR_SKIP_COUNT);   // 现场读跳过的次数，按原因

static VOID
RkgDispLinkQueryScdcErr (_Inout_ PRKG_DISP Disp, _Inout_ rkgpu_disp_link *Out)
{
  PRKG_DISP_LINK  L = &Disp->Link[RKG_DISP_PORT1];
  UCHAR           Buf[RKG_DISP_SCDC_ERR_BYTES] = { 0 };
  ULONG           SocStatus1 = 0;
  uint32_t        Lane0 = RKG_DISP_LINK_UNREAD;
  uint32_t        Lane1 = RKG_DISP_LINK_UNREAD;
  uint32_t        Lane2 = RKG_DISP_LINK_UNREAD;
  uint32_t        HpdHigh = 0u;
  uint32_t        ClocksOn = 0u;
  uint32_t        Skip;
  ULONG           Cmu = 0;

  // 先看这一口能不能碰（RkgDispCalcScdcErrSkip）：口关着时 hdmi1 的控制器窗一次都不映射；口点着时只读一次
  // CMU_STATUS（0xB0，三路时钟的 off 位，读它本身不受时钟门影响）。两种不能碰时连 DDC 锁都不拿，四项按"没有读"
  // 报（不报口开着时缓存下来的旧数：那是另一段链路的计数），同一原因只写第一次 I，之后只计数。读 DDC 那一层的
  // 时钟守卫照旧留着，管别的调用方。
  if (Out->Lit[RKG_DISP_PORT1] != 0u && RkgDispPortHw[RKG_DISP_PORT1].HdmiPa != 0u &&
      RkgDispModeReadPage(RkgDispPortHw[RKG_DISP_PORT1].HdmiPa, RKG_DISP_HDMIQP_HDMI_LEN, RKG_DISP_HDMIQP_CMU_STATUS,
                          &Cmu)) {
    ClocksOn = RkgDispCalcHdmiQpCmuClocksOn((uint32_t)Cmu);
  }
  Skip = RkgDispCalcScdcErrSkip(Out->Lit[RKG_DISP_PORT1], ClocksOn);
  if (Skip != RKG_DISP_SCDC_ERR_SKIP_NONE) {
    LONG Nth = (Skip < RKG_DISP_SCDC_ERR_SKIP_COUNT) ? InterlockedIncrement(&Disp->LightUp.LinkErrSkipSeq[Skip]) : 1;

    if (Nth == 1) {
      GpuLog('I', RKG_DISP_LOG_MODE " link query: port 1 scdc error counters %s (lit %lu, cmu_status 0x%08lx%s); "
             "no ddc transaction, err lanes and err age reported as unread (0xffffffff); later queries with this "
             "reason are counted only", RkgDispCalcScdcErrSkipName(Skip), (ULONG)Out->Lit[RKG_DISP_PORT1], Cmu,
             (Out->Lit[RKG_DISP_PORT1] != 0u) ? "" : ", not read while the port is off");
    }
    Out->ScdcErrLane0 = RKG_DISP_LINK_UNREAD;
    Out->ScdcErrLane1 = RKG_DISP_LINK_UNREAD;
    Out->ScdcErrLane2 = RKG_DISP_LINK_UNREAD;
    Out->ScdcErrAgeMs = RKG_DISP_LINK_UNREAD;
    return;
  }

  // 门判的三个输入：Lit 与 ScdcPresent 用查询在锁里已经算好的那一拍；HPD 取 SYS_GRF SOC_STATUS1 的原始电平位
  // （不经 HdmiTestMask 的掩码，与 dispout_ddc.c 传输开始前那道 HPD 检查是同一个位）。再一次只读映射，只读。
  if (RkgDispModeReadPage(RKG_DISP_SYS_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, RKG_DISP_SYS_GRF_SOC_STATUS1_OFF,
                          &SocStatus1)) {
    HpdHigh = (uint32_t)((SocStatus1 >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u);
  }
  if (RkgDispCalcScdcErrReadGate(Out->Lit[RKG_DISP_PORT1], Out->ScdcPresent[RKG_DISP_PORT1], HpdHigh) != 0u &&
      NT_SUCCESS(RkgDispDdcScdcRead(Disp, RKG_DISP_PORT1, RKG_DISP_SCDC_ERR_BASE, RKG_DISP_SCDC_ERR_BYTES, Buf))) {
    // 读成了才更新缓存与时刻：拆三条通道的计数（高字节 bit7 = 该条有效）由纯函数做，没标有效的那一条留标记值。
    (VOID)RkgDispCalcScdcErrCounts((uint32_t)Buf[0], (uint32_t)Buf[1], (uint32_t)Buf[2],
                                   (uint32_t)Buf[3], (uint32_t)Buf[4], (uint32_t)Buf[5],
                                   &Lane0, &Lane1, &Lane2);
    L->ErrLane0 = Lane0;
    L->ErrLane1 = Lane1;
    L->ErrLane2 = Lane2;
    L->ErrTime100ns = KeQueryInterruptTime();
  }

  // 出参：三项与新鲜度都取这一组缓存——本次读成了就是本次的数（新鲜度 0 ms），门判没过或本次读不成就是上一次成功
  // 现场读的数加上它距今的毫秒数，一次都没读成时三项 0xFFFFFFFF、新鲜度 0xFFFFFFFF。
  if (L->ErrTime100ns == 0) {
    Out->ScdcErrLane0 = RKG_DISP_LINK_UNREAD;
    Out->ScdcErrLane1 = RKG_DISP_LINK_UNREAD;
    Out->ScdcErrLane2 = RKG_DISP_LINK_UNREAD;
    Out->ScdcErrAgeMs = RKG_DISP_LINK_UNREAD;
    return;
  }
  Out->ScdcErrLane0 = L->ErrLane0;
  Out->ScdcErrLane1 = L->ErrLane1;
  Out->ScdcErrLane2 = L->ErrLane2;
  Out->ScdcErrAgeMs = RkgDispLinkAgeMs(L->ErrTime100ns, KeQueryInterruptTime());
}

_Use_decl_annotations_
VOID
RkgDispLinkQuery (PRKG_DISP Disp, rkgpu_disp_link *Out, BOOLEAN Regs)
{
  RKG_DISP_LINK  Link[RKGPU_DISP_LINK_PORTS];
  ULONG          Port;
  uint32_t       LinkWhy;
  uint32_t       LinkMaxKhz;
  uint32_t       ScdcPresent;
  const RKG_DISP_EDID_MODE *Applied;
  uint64_t       Now100ns;

  RtlZeroMemory(Out, sizeof(*Out));
  Out->Size = sizeof(*Out);
  Out->Version = RKGPU_DISP_LINK_VERSION;
  if (Disp == NULL) {
    return;                                   // 没有显示上下文：块头之后两口全 0
  }

  // 锁里拷链路记录、生效模式与这台 EDID 的判据输入；放锁后才读 VOP2/CRU 并发那一笔 SCDC 读事务（只持 DDC 锁）。
  RkgLockAcquire(&Disp->Lock);
  for (Port = 0; Port < RKGPU_DISP_LINK_PORTS; Port++) {
    Link[Port] = Disp->Link[Port];
  }
  Out->GpuDisplay = Disp->GpuDisplay;
  Out->PortMask = Disp->PortMask;
  {
    ULONG  PowerOff[RKGPU_DISP_LINK_PORTS];
    ULONG  P1Valid = Disp->Port1.Port1AppliedValid;
    ULONG  P0Valid = Disp->Port0.Port0AppliedValid;
    ULONG  P0SnapKhz = Disp->Port0.Port0SnapClockKhz;
    RKG_DISP_EDID_MODE P1Applied = Disp->Port1.Port1Applied;
    RKG_DISP_EDID_MODE P0Applied = Disp->Port0.Port0Applied;

    PowerOff[0] = Disp->Mon.PortPowerOff[0];
    PowerOff[1] = Disp->Mon.PortPowerOff[1];

    Now100ns = KeQueryInterruptTime();
    for (Port = 0; Port < RKGPU_DISP_LINK_PORTS; Port++) {
      const RKG_DISP_LINK *L = &Link[Port];

      // 生效模式：端口 1 用自己的那条；
      // 端口 0 换模式生效后用自己的那条，没换过（沿用固件）时像素时钟取快照那拍。
      if (Port == RKG_DISP_PORT1) {
        Applied = &P1Applied;
        // 出图 = 报给系统、没按显示器电源关停、VP1 真的点着（RkgDispVpLit）。拓扑里去掉目标 1 之后口被关掉
        // （link off、layer closed、vp restored），PortMask 与 PortPowerOff 都不变，只有点亮记录跟着变。
        Out->Lit[Port] = ((Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0 && PowerOff[1] == 0 &&
                          RkgDispVpLit(Disp, RKG_DISP_PORT1)) ? 1u : 0u;
      } else {
        Applied = &P0Applied;
        Out->Lit[Port] = ((Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0 && PowerOff[0] == 0) ? 1u : 0u;
        if (P0Valid == 0 && P0SnapKhz != 0) {
          Out->PixelKhz[Port] = P0SnapKhz;    // 固件点亮的第一个口：像素时钟取快照那拍
        }
      }

      // 生效模式的宽高与像素时钟取当拍的模式（端口 0 换过模式才记，否则留快照时钟、宽高回读 VP）。
      if ((Port == RKG_DISP_PORT1 && P1Valid != 0) || (Port == RKG_DISP_PORT0 && P0Valid != 0)) {
        Out->ModeWidth[Port] = Applied->HDisplay;
        Out->ModeHeight[Port] = Applied->VDisplay;
        if (Applied->ClockKhz != 0) {
          Out->PixelKhz[Port] = Applied->ClockKhz;
        }
      }

      // 字符率/码率/时钟比档按当拍的生效像素时钟与本口实际输出的编码、位深现算（与点亮同一个函数
      // RkgDispCalcWireCharKhz：4:2:2 等于像素时钟，4:2:0 是像素时钟 × 位深 / 16，RGB 与 4:4:4 是像素时钟 × 位深 / 8），
      // 码率 = 字符率 × 10，时钟比档取 PHY 那一条判据 RkgDispHdptxPhyLaneIs1_40（码率高于 3 400 000 kHz 走 1/40）。
      // 编码与位深取控制器配置写成后的记录 Disp->Output.Wire.Port[]（没有记录时按 8 位 RGB）。
      // 这台 EDID 的判据输入取解析一次存下的能力 Tgt[].EdidInfo，没有有效能力时按缺省 340 000 与 NO_CAP。
      LinkMaxKhz = RKG_DISP_EDID_LINK_DEFAULT_KHZ;
      ScdcPresent = 0;
      LinkWhy = (uint32_t)RKG_DISP_EDID_LINK_WHY_NO_CAP;
      if (Disp->Tgt[Port].EdidInfoValid != 0 && Disp->Tgt[Port].EdidValid != 0) {
        LinkMaxKhz = Disp->Tgt[Port].EdidInfo.LinkMaxKhz;
        ScdcPresent = Disp->Tgt[Port].EdidInfo.HfScdcPresent;
        LinkWhy = (uint32_t)Disp->Tgt[Port].EdidInfo.LinkWhy;
      }
      {
        uint32_t WireBits;
        uint32_t WireEnc;

        RkgDispModeWireNow(Disp, Port, &WireEnc, &WireBits);
        Out->CharRateKhz[Port] = RkgDispCalcWireCharKhz(Out->PixelKhz[Port], WireBits, WireEnc);
        Out->TmdsRateKhz[Port] = RkgDispCalcWirePhyRateKhz(Out->PixelKhz[Port], WireBits, WireEnc);
      }
      Out->Lane140[Port] = RkgDispHdptxPhyLaneIs1_40(Out->TmdsRateKhz[Port]);              // 时钟比档：与 PHY 同一个判据
      Out->LnTop804[Port] = (Out->Lane140[Port] != 0u) ? 0x00u : 0x07u;                    // 当拍 LNTOP 0x804 的写法

      // 下面这些取 Disp->Link[] 的缓存值（守护与点亮填的尽力记录），不参与任何判定。
      Out->ScrambleState[Port] = L->State;
      Out->ScrambLast[Port] = L->ScrambLast;
      Out->ScdcPresent[Port] = ScdcPresent;
      Out->SinkVer[Port] = L->SinkVer;
      Out->Scdc20[Port] = L->TmdsConfig;
      Out->Scdc21[Port] = L->ScramblerStatus;
      Out->Scdc40[Port] = L->StatusFlags;
      Out->RegAgeMs[Port] = RkgDispLinkAgeMs(L->RegTime100ns, Now100ns);
      Out->WriteCount[Port] = L->WriteCount;
      Out->FailCount[Port] = L->FailCount;
      Out->RestoreCount[Port] = L->RestoreCount;
      Out->LastWhy[Port] = L->LastWhy;

      // 链路上限与来源：上面那一次解析的结论（没有有效 EDID 或解析失败时按缺省 340 000、来源 NO_CAP）。
      Out->LinkMaxKhz[Port] = LinkMaxKhz;
      Out->LinkWhy[Port] = LinkWhy;

      // 端口 1 的点时钟源在锁外读（一次只读映射）；这里先记占位，放锁后统一填。端口 0 不适用。
      Out->ClkSrc109[Port] = (Port == RKG_DISP_PORT1) ? 0u : RKG_DISP_LINK_UNREAD;
    }
  }
  RkgLockRelease(&Disp->Lock);

  // 硬件不能读（Regs = FALSE：适配器不在 D0 或 VOP2 没映射，判据在调用方）时只报软件记录：VOP2 时序与点时钟源两段
  // 留 0，不发 SCDC 读事务，三条通道的错误计数与新鲜度报"没有读"。
  if (!Regs) {
    Out->ScdcErrLane0 = RKG_DISP_LINK_UNREAD;
    Out->ScdcErrLane1 = RKG_DISP_LINK_UNREAD;
    Out->ScdcErrLane2 = RKG_DISP_LINK_UNREAD;
    Out->ScdcErrAgeMs = RKG_DISP_LINK_UNREAD;
    return;
  }

  // 放锁后读 VOP2 现成的时序与 INT_RAW；再读一次第二个口的点时钟源。这三段都不写寄存器。
  for (Port = 0; Port < RKGPU_DISP_LINK_PORTS; Port++) {
    RkgDispLinkQueryVpTiming(Disp, Port, Out);
  }
  Out->ClkSrc109[RKG_DISP_PORT1] = RkgDispLinkQueryClkSrc();

  // 最后一段：锁全放掉之后，只持 Disp->Ddc.DdcLock[1] 现场读第二个口的 0x50～0x55 错误计数。
  // 放在最后是让它去等的 DDC 锁挡在其它字段都已经填好之后，也让一次查询里最多只有这一笔 DDC 事务。
  RkgDispLinkQueryScdcErr(Disp, Out);
}

// =====================================================================================================================
// 0xE04 第 2 版：第 1 版整块之后追加三个目标的显示诊断段
//
// 段里的字段与 DXGK_DISPLAY_DIAGNOSTICS_INTERFACE 的两个读法同源：非侵入读法的四个字段（连接、拓扑、链路、模式设置）
// 与侵入读法的五个字段（显示器就绪、扫描状态、硬件错误、带宽、缓冲校验）各调同一个映射函数，子状态取两个映射结果的
// 按位或（没接显示器时非侵入报 0、侵入报 MONITOR_NOT_CONNECTED（0x4），段里报 0x4）。
// 这一路不发 AUX：目标 2 的显示器电源按 DP 视频流是否打开推算（见 RkgDispDiagCollect 的 NoAux）。Regs 为 FALSE
// （适配器不在 D0 或 VOP2 窗口没映射）时侵入的五个字段不取，留 0（UNINITIALIZED），与第 1 版里寄存器项留 0 同一口径。
// 没有显示上下文时快照函数回失败，三个段全 0。
// =====================================================================================================================
_Use_decl_annotations_
VOID
RkgDispLinkQuery2 (PRKG_DISP Disp, rkgpu_disp_link2 *Out, BOOLEAN Regs)
{
  ULONG t;

  RkgDispLinkQuery(Disp, &Out->Link, Regs);
  Out->Link.Size = sizeof(*Out);                        // 392：块头跟着诊断段一起变长
  Out->Link.Version = RKGPU_DISP_LINK_VERSION_2;

  RtlZeroMemory(Out->Tgt, sizeof(Out->Tgt));
  for (t = 0; t < RKGPU_DISP_LINK_TGT_COUNT; t++) {
    RKG_DISP_DIAG_SNAP   Snap;
    RKG_DISP_DIAG_NONINTR Ni;
    RKG_DISP_DIAG_INTR   In;

    // 快照的 NoAux 恒为 TRUE：Escape 查询里一笔 AUX 事务都不发。侵入字段只在硬件能读时取。
    if (!NT_SUCCESS(RkgDispDiagCollect(Disp, t, Regs, TRUE, &Snap))) {
      continue;                                        // 没有显示上下文：这一段留 0
    }
    RtlZeroMemory(&Ni, sizeof(Ni));
    RkgDispDiagMapNonIntrusive(&Snap, &Ni);
    Out->Tgt[t].Connectivity = Ni.DisplayConnectivity;
    Out->Tgt[t].Topology = Ni.DisplayTopology;
    Out->Tgt[t].LinkState = Ni.DisplayLinkState;
    Out->Tgt[t].ModeSet = Ni.DisplayModeSet;
    Out->Tgt[t].SubStatus = Ni.ReturnSubStatus;
    if (Regs) {
      RtlZeroMemory(&In, sizeof(In));
      RkgDispDiagMapIntrusive(&Snap, &In);
      Out->Tgt[t].MonitorState = In.MonitorState;
      Out->Tgt[t].ScanoutState = In.DisplayScanoutState;
      Out->Tgt[t].ErrorState = In.DisplayErrorState;
      Out->Tgt[t].Bandwidth = In.DisplayBandwidth;
      Out->Tgt[t].BufferCrc = In.DisplayBufferContent.ScanoutBufferCrc;
      Out->Tgt[t].SubStatus |= In.ReturnSubStatus;
    }
  }
}

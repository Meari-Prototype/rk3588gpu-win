// test_vid_diag.c：hosttest_core 的用例之一，覆盖视频诊断——诊断探测与 VIDEO_STATE 的 Escape 布局、三个 ETW 事件。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// =====================================================================================================================
// VID-PLAT-DIAG probe（诊断探测的 Escape 布局）：Escape 0xE07 VIDEO_PROBE 的入参出参布局与快照平铺顺序
//   （header-only rk3588gpu_wddm.h + video_calc.h + video_av1_calc.h；探测入口 video_hw.c 的 RkgVidProbe 与
//   video_av1_hw.c 的探测体 vidAv1ProbeBody 用同一份定义）。断言跟随共享头的 RKGPU_W_STATIC_ASSERT：谁单独改了某一侧，
//   另一侧会在这里点名。平铺顺序用一份每个寄存器填了不同值的快照核（探测出参的 Snap[3][23] 行内顺序 =
//   RKG_VID_SNAP 字段的声明顺序、SnapAv1[3][17] = RKG_VID_AV1_SNAP 的声明顺序，docs\video\platform\
//   diagnostics\reference.md 的出参表）。模式 1 只读探测核两件事：11 个寄存器的 vdec0 窗口内偏移对照
//   rk-iommu/README.md"只读探测"表的物理地址（窗口基址 0xFDC38000）；读数判定 RkgVidProbeReadsOk 的判据
//   （产品号与两组 STATUS）与第一个无效项的回报，输入用 0 与 0xFFFFFFFF 两个边界值（开发板读数尚未取得，
//   上板后在 testing.md 的验证记录回填）。单元 2 同一套：5 个寄存器的窗口与偏移、读数判定
//   RkgVidAv1ProbeReadsOk（AV1 还没上过电，swreg0/swreg1/VSI 的读数按 0、非零与 0xFFFFFFFF 三类输入）、
//   读数进出参的映射 RkgVidAv1ProbeFillOut 与模式判定 RkgVidAv1ProbeModeOk。入口的入参判定 RkgVidProbeInOk
//   用开发板实测的两条请求字节（模式 0 为 `00000000 00000000`、模式 1 为 `00000000 01000000`）作真实输入，并
//   回放"先清出参再读入参"的旧顺序（出参的版本号压在入参的单元号上，回放用单元 5 当那个读错的取值）；
//   单元号收 0、1、2、3、4、5、6、7；版本 7 追加的 VEPU121 段（120 个字：段首 16 项 + 四个核各 26 项）与选核的
//   纯函数 RkgVidJpegeCoresPlan 在同一节核对。
// =====================================================================================================================

// ---- 单元 7 探测的收尾（video_jpege_calc.h 的 RkgVidJpeReclaimPlan） --------------------------------------------------
// 探测体在 driver\video_jpege_hw.c 的 vidJpeProbeBody，主机单测不含那个 .c：下面的模拟按探测体模式 2 的次序调同一组
//   纯函数与步骤表，并按同一张计划收尾。CRU 复位之后这一组 IOMMU 的读数取开发板实测（DTE_ADDR 0x738c0100 → 0、
//   STATUS 0x19 → 0x18）；空页目录地址取链用例的设想值
#define VID_JPEPM_SETUP 0xFFu           // 模拟在关闭分页之前就停下了（起点的读数不满足判定）

// 模式 2 的一个核：取公共段 → "能否为核 n 上电" → 取低速段 → 上电表 → "能否访问核 n" → 通路核对 → 强制复位并打开
//   一组分页 → CRU 复位表（之后照开发板实测把这一组 IOMMU 清回初值）→ 关闭分页 → 成功时本核的下电表 → 收尾。
//   FailClose 为 1 时在关闭分页之前把这一组的 STATUS 冻结为 0x01（分页开着、停顿永不生效），关闭分页停在第 1 步。
//   AfterClose 是关闭分页结束时的写数。返回关闭分页的结果（RkgVidMmuOffRunBank）或 VID_JPEPM_SETUP
static uint32_t
VidJpeProbeM2Sim (VID_SIM *S, uint32_t *VdpuRefs, uint32_t *LowRefs, uint32_t Core, uint32_t FailClose,
                  uint32_t *AfterClose, RKG_VID_MMU_RUN *Mmu)
{
  RKG_VID_SEQ_FAIL     Fail;
  RKG_VID_SEQ_FAIL     Roll;
  RKG_VID_SNAP         Vd;
  RKG_VID_JPE_SNAP     V;
  RKG_VID_CHK          Chk;
  RKG_VID_VDPU_LOW_RUN Low;
  RKG_VID_JPE_RC       Plan[RKG_VID_JPE_RC_MAX];
  uint32_t             Bit = VID_JPEGEC_REF(VID_JPEGE_UNIT0);   // 探测把两段记在核 0 的电源单元名下
  uint32_t             Win = RKG_VID_JPEGE_MMU_BASE;
  uint32_t             PowerUp;
  uint32_t             PowerDown;
  uint32_t             Pow;
  uint32_t             Res;
  uint32_t             N;
  uint32_t             I;

  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  memset(Mmu, 0, sizeof(*Mmu));
  *AfterClose = 0u;
  *VdpuRefs = RkgVidVdpuGetPlan(*VdpuRefs, VID_JPEGE_UNIT0, &PowerUp);
  if (PowerUp != 0u) {
    VidSimSnap(S, &Vd);
    if (RkgVidCanPowerOn(&Vd, &Chk) == 0u || RkgVidVdpuSeqPowerOn(&VidSimCb, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
      return VID_JPEPM_SETUP;
    }
  }
  VidJpeSnap(S, &V);
  if (RkgVidJpeCanPowerOn(&V, &Chk) == 0u || RkgVidVdpuLowRun(&VidSimCbCru, S, *LowRefs, Bit, 1u, &Low) != 1u) {
    return VID_JPEPM_SETUP;
  }
  *LowRefs = Low.Mask;
  if (RkgVidJpeSeqPowerOn(Core, &VidSimCbCru, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
    return VID_JPEPM_SETUP;
  }
  Pow = 1u << Core;
  VidJpeSnap(S, &V);
  if (RkgVidJpeCanAccess(&V, Core, &Chk) == 0u || RkgVidJpeSeqGuard(Core, &VidSimCbCru, S, &Fail) == 0u ||
      RkgVidMmuOnRunBank(&VidSimCbCru, S, RkgVidJpeCore[Core].Bank, VID_JPEGEC_DTE, Mmu) != RKG_VID_MMU_OK ||
      RkgVidJpeSeqCruReset(Core, &VidSimCbCru, S, &Fail) == 0u) {
    return VID_JPEPM_SETUP;
  }
  // 开发板实测：CRU 复位把这一组 IOMMU 清回初值
  S->Jpe[Core][(Win + RKG_VID_MMU_DTE_ADDR) / 4u] = 0u;
  S->Jpe[Core][(Win + RKG_VID_MMU_STATUS) / 4u] = 0x00000018u;
  if (FailClose != 0u) {
    VidSimFreeze(S, RkgVidJpeCore[Core].Space, Win + RKG_VID_MMU_STATUS, RKG_VID_MMU_ST_PAGING);
  }
  memset(Mmu, 0, sizeof(*Mmu));
  Res = RkgVidMmuOffRunBank(&VidSimCbCru, S, RkgVidJpeCore[Core].Bank, Mmu);
  *AfterClose = S->NWr;
  if (Res == RKG_VID_MMU_OK) {
    (void)RkgVidJpeSeqPowerOff(Core, &VidSimCbCru, S, &Fail);   // 成功路径：本核随即下电
    Pow = 0u;
  }
  // 收尾：与探测体同一张计划，任一动作的结果都不打断后面的动作
  N = RkgVidJpeReclaimPlan(Pow, 1u, 1u, Plan);
  for (I = 0u; I < N; I++) {
    if (Plan[I].Act == RKG_VID_JPE_RC_CORE_OFF) {
      memset(&Fail, 0, sizeof(Fail));
      (void)RkgVidJpeSeqPowerOff(Plan[I].Core, &VidSimCbCru, S, &Fail);
    } else if (Plan[I].Act == RKG_VID_JPE_RC_LOW_PUT) {
      memset(&Low, 0, sizeof(Low));
      if (RkgVidVdpuLowRun(&VidSimCbCru, S, *LowRefs, Bit, 0u, &Low) == 1u) {
        *LowRefs = Low.Mask;
      }
    } else {
      *VdpuRefs = RkgVidVdpuPutPlan(*VdpuRefs, VID_JPEGE_UNIT0, &PowerDown);
      if (PowerDown != 0u) {
        memset(&Fail, 0, sizeof(Fail));
        (void)RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail);
      }
    }
  }
  return Res;
}

// 一个写日志里某一笔（寄存器组、偏移、写值）出现的次数
static uint32_t
VidWrCount (const VID_SIM *S, uint32_t From, uint32_t Space, uint32_t Off, uint32_t Val)
{
  uint32_t I;
  uint32_t N = 0u;

  for (I = From; I < S->NWr && I < VID_SIM_JOURNAL; I++) {
    if (VidWrIs(S, I, Space, Off, Val)) {
      N++;
    }
  }
  return N;
}

static void
TestVidJpegeProbeReclaim (void)
{
  VID_SIM         Ok;
  VID_SIM         Bad;
  RKG_VID_MMU_RUN Mmu;
  RKG_VID_JPE_RC  Plan[RKG_VID_JPE_RC_MAX];
  uint32_t        VdpuOk = 0u;
  uint32_t        LowOk = 0u;
  uint32_t        VdpuBad = 0u;
  uint32_t        LowBad = 0u;
  uint32_t        AtOk = 0u;
  uint32_t        AtBad = 0u;
  uint32_t        I;
  int             Same;

  Section("VID-PLAT-DIAG jpege probe reclaim");

  // 1. 计划：已上电的核按核号从大到小下电，再放低速段，最后放公共段；没有持有的不排
  Check(RkgVidJpeReclaimPlan(0x5u, 1u, 1u, Plan) == 4u &&
        Plan[0].Act == RKG_VID_JPE_RC_CORE_OFF && Plan[0].Core == 2u &&
        Plan[1].Act == RKG_VID_JPE_RC_CORE_OFF && Plan[1].Core == 0u &&
        Plan[2].Act == RKG_VID_JPE_RC_LOW_PUT && Plan[3].Act == RKG_VID_JPE_RC_VDPU_PUT,
        "reclaim plan for cores 0 and 2 with both segments: core 2 off, core 0 off, low-speed put, common put");
  Check(RkgVidJpeReclaimPlan(0xFu, 1u, 1u, Plan) == RKG_VID_JPE_RC_MAX && Plan[0].Core == 3u && Plan[3].Core == 0u &&
        Plan[4].Act == RKG_VID_JPE_RC_LOW_PUT && Plan[5].Act == RKG_VID_JPE_RC_VDPU_PUT,
        "reclaim plan for all four cores: 3, 2, 1, 0, then the two segments (six actions)");
  Check(RkgVidJpeReclaimPlan(0u, 0u, 1u, Plan) == 1u && Plan[0].Act == RKG_VID_JPE_RC_VDPU_PUT,
        "reclaim plan after a power-on judgement refusal: only the common segment is put");
  Check(RkgVidJpeReclaimPlan(0u, 0u, 0u, Plan) == 0u, "reclaim plan with nothing held: no action");
  Check(RkgVidJpeReclaimPlan(0xF0u, 1u, 0u, Plan) == 1u && Plan[0].Act == RKG_VID_JPE_RC_LOW_PUT,
        "reclaim plan ignores mask bits above bit 3");

  // 2. 成功路径（两段引用为 0、PD_VDPU 断电的起点，核 0）：CRU 复位之后关闭分页读到 0x18，不写 0x808，只写 0x81C 与
  //    0x800；之后本核下电表 1 笔、低速段下电表 1 笔、公共段下电表 6 笔
  if (!VidJpeChainInitWin(&Ok)) {
    return;
  }
  Check(VidJpeProbeM2Sim(&Ok, &VdpuOk, &LowOk, 0u, 0u, &AtOk, &Mmu) == RKG_VID_MMU_OK &&
        VidWrIs(&Ok, AtOk - 2u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Ok, AtOk - 1u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_DTE_ADDR, 0u) &&
        VidWrIs(&Ok, AtOk - 3u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_INT, RKG_VID_JPEGE_INT_CLEAR),
        "mode 2 success: after the cru reset (STATUS 0x18) the close writes only 0x81c and 0x800, no 0x808");
  Check(Ok.NWr - AtOk == 8u && VidWrIs(&Ok, AtOk, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x0C000C00u) &&
        VidWrIs(&Ok, AtOk + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u) &&
        VidWrIs(&Ok, AtOk + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u) && VdpuOk == 0u && LowOk == 0u &&
        (Ok.Pmu[RKG_VID_PMU_REPAIR / 4u] & 0x00000200u) == 0u,
        "mode 2 success: core 0 off, low-speed off, then the common segment's six writes; refs 0/0, PD_VDPU off; "
        "writes after the close %u", Ok.NWr - AtOk);

  // 3. 同一起点，关闭分页一步注入失败（STATUS 冻结 0x01，停顿永不生效）：收尾照样执行本核的下电表、放低速段与公共段，
  //    写序与成功路径的收尾逐笔相同、各一次；两段掩码回到探测前（0/0），PD_VDPU 断电
  if (!VidJpeChainInitWin(&Bad)) {
    return;
  }
  Check(VidJpeProbeM2Sim(&Bad, &VdpuBad, &LowBad, 0u, 1u, &AtBad, &Mmu) == RKG_VID_MMU_BROKEN && Mmu.Group == 0u &&
        Mmu.Seq.Step == 1u && Mmu.Seq.Off == RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_COMMAND &&
        Mmu.Seq.Last == RKG_VID_MMU_ST_PAGING &&
        VidWrCount(&Bad, 0u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_COMMAND,
                   RKG_VID_MMU_CMD_STALL) == 4u,
        "mode 2 with the close failing at step 1: four stall commands, then the close returns broken");
  Same = (Bad.NWr - AtBad == Ok.NWr - AtOk) ? 1 : 0;
  for (I = 0u; Same != 0 && AtBad + I < Bad.NWr; I++) {
    if (!VidWrIs(&Bad, AtBad + I, Ok.J[AtOk + I].Space, Ok.J[AtOk + I].Off, Ok.J[AtOk + I].Val)) {
      Same = 0;
    }
  }
  Check(Same != 0, "mode 2 close failure: the reclaim writes the same %u writes in the same order as the success path",
        Ok.NWr - AtOk);
  Check(VidWrCount(&Bad, AtBad, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x0C000C00u) == 1u &&
        VidWrCount(&Bad, AtBad, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u) == 1u &&
        VidWrCount(&Bad, AtBad, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u) == 1u,
        "mode 2 close failure: the core's power-off table, the low-speed put and the common put each run once");
  Check(VdpuBad == 0u && LowBad == 0u && (Bad.Pmu[RKG_VID_PMU_REPAIR / 4u] & 0x00000200u) == 0u,
        "mode 2 close failure: both masks are back to 0 (as before the probe) and PD_VDPU is off; refs 0x%02x/0x%02x",
        VdpuBad, LowBad);

  // 4. 两段已由 VDPU121 占着（掩码 0x20/0x20）时同样注入：收尾只写本核的下电表 1 笔，两段掩码回到 0x20/0x20，
  //    PD_VDPU 仍上电（VDPU121 还在用）
  if (!VidAv1Init(&Bad)) {
    return;
  }
  Bad.CruEn = 1u;
  Bad.Cru[RKG_VID_CRU_GATE44 / 4u] &= ~0x0022u;   // 低速段两位由 VDPU121 的链打开
  VdpuBad = VID_JPEGEC_REF(5);
  LowBad = VID_JPEGEC_REF(5);
  Check(VidJpeProbeM2Sim(&Bad, &VdpuBad, &LowBad, 0u, 1u, &AtBad, &Mmu) == RKG_VID_MMU_BROKEN &&
        Bad.NWr - AtBad == 1u && VidWrIs(&Bad, AtBad, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x0C000C00u) &&
        VdpuBad == VID_JPEGEC_REF(5) && LowBad == VID_JPEGEC_REF(5) &&
        (Bad.Pmu[RKG_VID_PMU_REPAIR / 4u] & 0x00000200u) != 0u,
        "mode 2 close failure with vdp121 holding both segments: only core 0's power-off write, refs back to "
        "0x%02x/0x%02x, PD_VDPU stays on for vdp121", VdpuBad, LowBad);
}

// ---- 单元 8 探测体的模拟（三个模式各一例） ------------------------------------------------------------------------------
// 探测体在 driver\video_rga3_hw.c 的 vidRgaProbeBody / vidRgaProbeCore，主机单测不含那个 .c（它依赖 WDK）。下面的模拟
//   按 vidRgaProbeCore 的次序调同一组纯函数与 RGA3 组的步骤表：经不经 PD_VDPU 公共段按 RkgVidRga3Core[].Common，上电表由
//   RkgVidRga3CanPowerOn 的结果选，窗口与 IOMMU 的读在模拟窗口上做，写都经执行器。写日志与"每个读发生在第几笔写之后"
//   一起记下来，核的是这一份模拟按探测体次序调用时的写序（D 行的位置、窗口只读、CRU 复位表的笔数与次序）。主机侧不
//   执行 driver\video_rga3_hw.c：D 行是否真在窗口读之前、CRU 复位九步是否真在两次 DTE_ADDR 读之间，由静态代码核对与
//   开发板判据覆盖，本模拟不证明这两条。位置断言仍能抓 RGA3 组的步骤表与纯函数的回归：表里多一笔或少一笔时，模拟照抄
//   之后记录的位置就对不上
// 模拟寄存器的起点是 platform.md 的 Windows 运行中读数（0x150 = 0，固件留着 PD_RGA31 上电，0x290 取补取的一组）；
//   窗口里放一组互不相同的值（版本号取 Armbian 的 3.0.76831 换算），模式 1 读出来应当逐项等于它们
#define VID_RGA3PM_SETUP   0xFFu             // 模拟在某个前提上停下了（起点读数不满足判定）
#define VID_RGA3PM_NONE    0xFFFFFFFFu       // 事件没有发生：在写日志里的位置

#define VID_RGA3PM_SYSCTRL  0x00030003u
#define VID_RGA3PM_INTRAW   0x00000101u
#define VID_RGA3PM_ROSRST   0x0000003Fu
#define VID_RGA3PM_STATUS0  0x00000001u
#define VID_RGA3PM_CMDSTATE 0x00000002u
#define VID_RGA3PM_VERSION  0x30076831u      // Armbian 的 hw_version:3.0.76831
#define VID_RGA3PM_MMUST    0x00000018u      // 开发板实测的 IOMMU STATUS
#define VID_RGA3PM_GATING   0x80000003u      // 开发板实测的 AUTO_GATING
#define VID_RGA3PM_DTE      0x4BF1D000u      // 设备级空页目录（与 VID-MMU 用例的实测地址同一组）

typedef struct _VID_RGA3_PM {
  uint32_t Path;          // 0xFF 没上电、0 完整表、1 固件已上电表
  uint32_t VdpuGet;       // 1 = 模拟取了公共段
  uint32_t VdpuPut;       // 1 = 模拟放了公共段
  uint32_t DLineAt;       // 写 D 行时的写数
  uint32_t WinReadAt;     // 读六个窗口寄存器时的写数
  uint32_t MmuReadAt;     // 读四个 IOMMU 寄存器时的写数
  uint32_t DtePreAt;      // 读 CRU 复位之前的 DTE_ADDR 时的写数
  uint32_t DtePostAt;     // 读 CRU 复位之后的 DTE_ADDR 时的写数
  uint32_t ResetAt;       // CRU 复位第一笔之前的写数
  uint32_t ResetWrites;   // CRU 复位表里的写数
  uint32_t PagingOpen;    // 1 = 打开了一组分页
  uint32_t PagingClose;   // 1 = 关闭了一组分页
  rkgpu_esc_video_probe_rga3 Out;
} VID_RGA3_PM;

static uint32_t
VidRga3ProbeSim (VID_SIM *S, const RKG_VID_RGA3_SNAP *In, uint32_t Core, uint32_t Mode, VID_RGA3_PM *P)
{
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];
  RKG_VID_RGA3_SNAP  Snap;
  RKG_VID_CHK        Chk;
  RKG_VID_SEQ_FAIL   Fail;
  RKG_VID_SEQ_FAIL   Roll;
  RKG_VID_MMU_RUN    Mmu;
  uint32_t           FwOn = 0u;
  uint32_t           Refs = 0u;
  uint32_t           Power;
  uint32_t           PowOn = 0u;
  uint32_t           Paging = 0u;
  uint32_t           Win = (RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u) / 4u;

  memset(P, 0, sizeof(*P));
  P->Path = 0xFFu;
  P->DLineAt = VID_RGA3PM_NONE;
  P->WinReadAt = VID_RGA3PM_NONE;
  P->MmuReadAt = VID_RGA3PM_NONE;
  P->DtePreAt = VID_RGA3PM_NONE;
  P->DtePostAt = VID_RGA3PM_NONE;
  P->ResetAt = VID_RGA3PM_NONE;
  P->Out.Path = 0xFFu;
  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  VidRga3SimInit(S, In);
  S->CruEn = 1u;
  S->Rga3[Core][RKG_VID_RGA3_SYS_CTRL / 4u] = VID_RGA3PM_SYSCTRL;
  S->Rga3[Core][RKG_VID_RGA3_VERSION / 4u] = VID_RGA3PM_VERSION;
  S->Rga3[Core][RKG_VID_RGA3_INT_RAW / 4u] = VID_RGA3PM_INTRAW;
  S->Rga3[Core][RKG_VID_RGA3_RO_SRST / 4u] = VID_RGA3PM_ROSRST;
  S->Rga3[Core][RKG_VID_RGA3_STATUS0 / 4u] = VID_RGA3PM_STATUS0;
  S->Rga3[Core][RKG_VID_RGA3_CMD_STATE / 4u] = VID_RGA3PM_CMDSTATE;
  S->Rga3[Core][Win + RKG_VID_MMU_DTE_ADDR / 4u] = VID_RGA3PM_DTE;
  S->Rga3[Core][Win + RKG_VID_MMU_STATUS / 4u] = VID_RGA3PM_MMUST;
  S->Rga3[Core][Win + RKG_VID_MMU_INT_MASK / 4u] = 0xFFFFFFFFu;
  S->Rga3[Core][Win + RKG_VID_MMU_AUTO_GATING / 4u] = VID_RGA3PM_GATING;
  // 公共段：按按核号表的 Common 列（核 0 才取）。起点取"公共段之后"的状态：先跑公共段的上电表（与 RGA3 组的 8.15 同一
  //   做法），此后核 0 的"能否上电"与"能否访问"才有意义
  if (C->Common != 0u) {
    P->VdpuGet = 1u;
    Refs = RkgVidVdpuGetPlan(Refs, VID_RGA3_UNIT0 + Core, &Power);
    if (Power != 0u &&
        RkgVidVdpuSeqPowerOn(&VidSimCb, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
      return VID_RGA3PM_SETUP;
    }
  }
  VidRga3Snap(S, &Snap);
  if (RkgVidRga3CanPowerOn(&Snap, Core, &FwOn, &Chk) == 0u ||
      RkgVidRga3SeqPowerOn(Core, FwOn, &VidSimCbCru, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
    return VID_RGA3PM_SETUP;
  }
  P->Path = FwOn;
  P->Out.Path = FwOn;
  PowOn = 1u;
  VidRga3Snap(S, &Snap);
  if (Mode == RKG_VID_PROBE_MODE_OFF) {
    goto Down;
  }
  if (RkgVidRga3CanAccess(&Snap, Core, &Chk) == 0u) {
    return VID_RGA3PM_SETUP;
  }
  if (Mode == RKG_VID_PROBE_MODE_READ) {
    P->DLineAt = S->NWr;                         // 探测体在这一点写 D 行并落盘
    P->WinReadAt = S->NWr;
    P->Out.SysCtrl = S->Rga3[Core][RKG_VID_RGA3_SYS_CTRL / 4u];
    P->Out.Version = S->Rga3[Core][RKG_VID_RGA3_VERSION / 4u];
    P->Out.IntRaw = S->Rga3[Core][RKG_VID_RGA3_INT_RAW / 4u];
    P->Out.RoSrst = S->Rga3[Core][RKG_VID_RGA3_RO_SRST / 4u];
    P->Out.Status0 = S->Rga3[Core][RKG_VID_RGA3_STATUS0 / 4u];
    P->Out.CmdState = S->Rga3[Core][RKG_VID_RGA3_CMD_STATE / 4u];
    P->MmuReadAt = S->NWr;
    P->Out.MmuPreDte = S->Rga3[Core][Win + RKG_VID_MMU_DTE_ADDR / 4u];
    P->Out.MmuPreStatus = S->Rga3[Core][Win + RKG_VID_MMU_STATUS / 4u];
    P->Out.MmuPreIntMask = S->Rga3[Core][Win + RKG_VID_MMU_INT_MASK / 4u];
    P->Out.MmuPreAutoGating = S->Rga3[Core][Win + RKG_VID_MMU_AUTO_GATING / 4u];
    goto Down;                                   // 全程不写窗口
  }
  // 模式 2：通路核对（版本号）、强制复位并打开一组分页、读打开后的四个 IOMMU 寄存器、两次 DTE_ADDR 之间的 CRU 复位
  P->Out.Version = S->Rga3[Core][RKG_VID_RGA3_VERSION / 4u];
  if (RkgVidRga3IdOk(P->Out.Version) == 0u) {
    return VID_RGA3PM_SETUP;
  }
  memset(&Mmu, 0, sizeof(Mmu));
  if (RkgVidMmuOnRunBank(&VidSimCbCru, S, C->Bank, VID_RGA3PM_DTE, &Mmu) != RKG_VID_MMU_OK) {
    return VID_RGA3PM_SETUP;
  }
  P->PagingOpen = 1u;
  Paging = 1u;
  P->MmuReadAt = S->NWr;
  P->Out.MmuOnDte = S->Rga3[Core][Win + RKG_VID_MMU_DTE_ADDR / 4u];
  P->Out.MmuOnStatus = S->Rga3[Core][Win + RKG_VID_MMU_STATUS / 4u];
  P->Out.MmuOnIntMask = S->Rga3[Core][Win + RKG_VID_MMU_INT_MASK / 4u];
  P->Out.MmuOnAutoGating = S->Rga3[Core][Win + RKG_VID_MMU_AUTO_GATING / 4u];
  P->DtePreAt = S->NWr;
  P->Out.DtePreRst = S->Rga3[Core][Win + RKG_VID_MMU_DTE_ADDR / 4u];
  P->ResetAt = S->NWr;
  memset(&Fail, 0, sizeof(Fail));
  if (RkgVidRga3SeqCruReset(Core, &VidSimCbCru, S, &Fail) == 0u) {
    return VID_RGA3PM_SETUP;
  }
  P->ResetWrites = S->NWr - P->ResetAt;
  P->DtePostAt = S->NWr;
  P->Out.DtePostRst = S->Rga3[Core][Win + RKG_VID_MMU_DTE_ADDR / 4u];
  P->Out.StatusPostRst = S->Rga3[Core][Win + RKG_VID_MMU_STATUS / 4u];
  P->Out.VerPostRst = S->Rga3[Core][RKG_VID_RGA3_VERSION / 4u];
  memset(&Mmu, 0, sizeof(Mmu));
  if (RkgVidMmuOffRunBank(&VidSimCbCru, S, C->Bank, &Mmu) != RKG_VID_MMU_OK) {
    return VID_RGA3PM_SETUP;
  }
  P->PagingClose = 1u;
  Paging = 0u;

Down:
  if (Paging != 0u) {
    memset(&Mmu, 0, sizeof(Mmu));
    (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, C->Bank, &Mmu);
  }
  if (PowOn != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    if (RkgVidRga3SeqPowerOff(Core, &VidSimCbCru, S, &Fail) != RKG_VID_SEQ_DONE) {
      return VID_RGA3PM_SETUP;
    }
  }
  VidRga3Snap(S, &Snap);
  if (C->Common != 0u) {
    P->VdpuPut = 1u;
    Refs = RkgVidVdpuPutPlan(Refs, VID_RGA3_UNIT0 + Core, &Power);
    if (Power != 0u) {
      memset(&Fail, 0, sizeof(Fail));
      if (RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail) != RKG_VID_SEQ_DONE) {
        return VID_RGA3PM_SETUP;
      }
    }
  }
  return 0u;
}

// 写日志里落在两个 RGA3 窗口的笔数（模式 0、1 的"全程不写窗口"按它核）
static uint32_t
VidRga3WinWrites (const VID_SIM *S, uint32_t From)
{
  uint32_t I;
  uint32_t N = 0u;

  for (I = From; I < S->NWr && I < VID_SIM_JOURNAL; I++) {
    if (S->J[I].Space == (uint8_t)RKG_VID_SP_RGA3_0 || S->J[I].Space == (uint8_t)RKG_VID_SP_RGA3_1) {
      N++;
    }
  }
  return N;
}

// 写日志里落在两个 RGA3 窗口的单元部分（`+0xF00` 之前）的笔数：模式 2 的 IOMMU 一组要写，单元寄存器一笔都不写
static uint32_t
VidRga3UnitWrites (const VID_SIM *S, uint32_t From)
{
  uint32_t I;
  uint32_t N = 0u;

  for (I = From; I < S->NWr && I < VID_SIM_JOURNAL; I++) {
    if ((S->J[I].Space == (uint8_t)RKG_VID_SP_RGA3_0 || S->J[I].Space == (uint8_t)RKG_VID_SP_RGA3_1) &&
        S->J[I].Off < RKG_VID_RGA3_MMU_BASE) {
      N++;
    }
  }
  return N;
}

static void
TestVidRga3ProbeBody (void)
{
  RKG_VID_RGA3_SNAP  Wb;
  VID_SIM            Sim;
  VID_RGA3_PM        Pm;
  uint32_t           Res;
  uint32_t           N;
  uint32_t           K;
  uint32_t           Ok;
  const RKG_VID_SEQ_STEP *Step;

  Section("VID-PLAT-DIAG rga3 probe body");

  // 真实输入：Windows 运行中（platform.md 的表，0x150 取补取的 0，0x290 取 0xFFFF8283）
  memset(&Wb, 0, sizeof(Wb));
  Wb.Valid = 1u;
  Wb.Req = 0x00000000u;
  Wb.Ack = 0x00000FFEu;
  Wb.Idle = 0x00000FFEu;
  Wb.Pwr = 0x0000FFF8u;
  Wb.Pwr1 = 0x00000000u;
  Wb.Chain = 0xFF0007FFu;
  Wb.MemStatus = 0x00FFF800u;
  Wb.Repair = 0xFFFF8283u;
  Wb.Sel98 = 0x00000021u;
  Wb.Sel100 = 0x00002121u;
  Wb.Sel174 = 0x00004221u;
  Wb.GpllCon0 = 0x000000C6u;
  Wb.GpllCon1 = 0x00000042u;
  Wb.GpllCon2 = 0xFFFF0000u;
  Wb.ModeCon0 = 0x00000544u;

  // 1. 模式 0 只选核 1（Windows 状态）：不访问窗口、不取公共段，走上电路径 1（固件已上电表）；十笔写都在核 1 的
  //    固件已上电表与下电表里（GATE_CON(76)、CLKSEL_CON(174)、0x10C、0x150 与 SOFTRST_CON(76)）
  Res = VidRga3ProbeSim(&Sim, &Wb, 1u, RKG_VID_PROBE_MODE_OFF, &Pm);
  Ok = ((Res == 0u) && Pm.Path == 1u && Pm.Out.Path == 1u && Pm.VdpuGet == 0u && Pm.VdpuPut == 0u &&
        Pm.DLineAt == VID_RGA3PM_NONE && Pm.WinReadAt == VID_RGA3PM_NONE && Pm.MmuReadAt == VID_RGA3PM_NONE &&
        VidRga3WinWrites(&Sim, 0u) == 0u && Sim.NWr == 10u) ? 1u : 0u;
  for (K = 0u; Ok != 0u && K < Sim.NWr; K++) {
    if (Sim.J[K].Space == (uint8_t)RKG_VID_SP_PMU) {
      if (Sim.J[K].Off != RKG_VID_PMU_REQ && Sim.J[K].Off != RKG_VID_PMU_PWR1) {
        Ok = 0u;
      }
    } else if (Sim.J[K].Space == (uint8_t)RKG_VID_SP_CRU) {
      if (Sim.J[K].Off != RKG_VID_CRU_GATE76 && Sim.J[K].Off != RKG_VID_CRU_SEL174 &&
          Sim.J[K].Off != RKG_VID_CRU_RST76) {
        Ok = 0u;
      }
    } else {
      Ok = 0u;
    }
  }
  Check(Ok != 0u,
        "mode 0 core 1 (windows state): path 1 (firmware-on table), no window access, no common segment, 10 writes "
        "in the core 1 tables (gate76, sel174, 0x10c, 0x150, softrst76); writes %u", Sim.NWr);
  // 上电的写法就是固件已上电表：先关五个门控、写选源、再开四个切换时钟
  Check(Pm.Path == 1u && VidWrIs(&Sim, 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00730073u) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL174, 0xFFFF0201u) &&
        VidWrIs(&Sim, 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00330000u),
        "mode 0 core 1: the firmware-on table runs (gate76 <- 0x00730073, sel174 <- 0xffff0201, gate76 <- 0x00330000)");

  // 2. 模式 1 只选核 0（公共段之后的状态）：先取公共段、再核 0 的上电表，模拟在同一个写数上记下 D 行与六个窗口寄存
  //    器、四个 IOMMU 寄存器的读（这是模拟自己的调用次序，不是 video_rga3_hw.c 的次序），全程不写窗口；收尾是核 0 的
  //    下电表与放公共段（PD_VDPU 回到断电）
  Res = VidRga3ProbeSim(&Sim, &Wb, 0u, RKG_VID_PROBE_MODE_READ, &Pm);
  Check(Res == 0u && Pm.Path == 0u && Pm.VdpuGet == 1u && Pm.VdpuPut == 1u &&
        Pm.DLineAt == Pm.WinReadAt && Pm.MmuReadAt == Pm.WinReadAt && Pm.WinReadAt != VID_RGA3PM_NONE &&
        VidRga3WinWrites(&Sim, 0u) == 0u,
        "mode 1 core 0 (after the common segment): the simulated write order is the probe body's call order (D line and "
        "the six window and four iommu reads at one write count); not one window write. The host does not run "
        "video_rga3_hw.c: the real order comes from the static code check and the board criteria");
  Check(Pm.Out.SysCtrl == VID_RGA3PM_SYSCTRL && Pm.Out.Version == VID_RGA3PM_VERSION &&
        Pm.Out.IntRaw == VID_RGA3PM_INTRAW && Pm.Out.RoSrst == VID_RGA3PM_ROSRST &&
        Pm.Out.Status0 == VID_RGA3PM_STATUS0 && Pm.Out.CmdState == VID_RGA3PM_CMDSTATE &&
        Pm.Out.MmuPreDte == VID_RGA3PM_DTE && Pm.Out.MmuPreStatus == VID_RGA3PM_MMUST &&
        Pm.Out.MmuPreIntMask == 0xFFFFFFFFu && Pm.Out.MmuPreAutoGating == VID_RGA3PM_GATING,
        "mode 1 core 0: 0x000/0x018/0x024/0x030/0x034/0x040 and the iommu 0xf00/0xf04/0xf1c/0xf24 land in their fields");
  Check(VidWrIs(&Sim, Pm.WinReadAt, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x0C000000u) &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_RGA3_VDPU_REPAIR) == 0u,
        "mode 1 core 0: the first write after the reads is the core 0 power-off table, and the common segment is put "
        "(pd_vdpu off)");

  // 3. 模式 2（只选核 0）：通路核对用开发板的版本号；打开一组分页；CRU 复位九步（6 笔写与 3 个 1 µs 延时）夹在模拟
  //    记账的两次 DTE_ADDR 读之间（同样是模拟的调用次序，不是 video_rga3_hw.c 的次序），之后关闭分页、下电与放公共段
  Res = VidRga3ProbeSim(&Sim, &Wb, 0u, RKG_VID_PROBE_MODE_RESET, &Pm);
  Check(Res == 0u && Pm.Path == 0u && Pm.PagingOpen == 1u && Pm.PagingClose == 1u &&
        Pm.WinReadAt == VID_RGA3PM_NONE && Pm.DtePreAt != VID_RGA3PM_NONE && Pm.DtePostAt != VID_RGA3PM_NONE &&
        Pm.ResetAt == Pm.DtePreAt && Pm.DtePostAt == Pm.ResetAt + Pm.ResetWrites && Pm.ResetWrites == 6u &&
        Sim.Delay1 == 3u,
        "mode 2 core 0: the simulated write order is the probe body's call order (the nine-step cru reset: 6 writes and "
        "three 1-us delays between the recorded DTE_ADDR read points); paging opens and closes. The host does not run "
        "video_rga3_hw.c: the real order comes from the static code check and the board criteria");
  Ok = 1u;
  N = 0u;
  for (K = 0u; K < RKG_VID_RGA3_CRU_RST_STEPS; K++) {
    Step = &RkgVidRga30SeqCruRst[K];
    if (Step->Op != RKG_VID_SEQ_WRITE) {
      continue;
    }
    if (!VidWrIs(&Sim, Pm.ResetAt + N, RKG_VID_SP_CRU, Step->Off, Step->Val)) {
      Ok = 0u;
    }
    N++;
  }
  Check(Ok != 0u && N == Pm.ResetWrites && VidRga3UnitWrites(&Sim, 0u) == 0u,
        "mode 2 core 0: the writes between the two DTE_ADDR reads are the core 0 cru reset table in order, and no unit "
        "register of the window is written (only the iommu group at +0xf00 is)");
  Check(Pm.Out.Version == VID_RGA3PM_VERSION && Pm.Out.DtePreRst == Pm.Out.DtePostRst &&
        Pm.Out.VerPostRst == VID_RGA3PM_VERSION,
        "mode 2 core 0: the path check reads 0x30076831, the pre-reset dte is the one the open table left, and the "
        "version still reads after the reset");
}

// ---- 单元 9 探测体的模拟（三个模式各一例） ------------------------------------------------------------------------------
// 探测体在 driver\video_iep2_hw.c 的 vidIep2ProbeBody，主机单测不含那个 .c（它依赖 WDK）。下面的模拟按探测体的次序调
//   同一组纯函数与步骤表：公共段（RkgVidVdpuSeqPowerOn）、低速段（RkgVidVdpuLowRun）、IEP2 的上电与下电表、
//   "能否为 IEP2 上电"与"能否访问 IEP2"两项判定、0x054 的通路核对、一组分页的打开与关闭、软复位表与 CRU 复位表；
//   窗口与 IOMMU 的读在模拟窗口上做（经 VidSimRd，读次数记在 Sim.IepReads），写都经执行器。写日志与"每个读发生在
//   第几笔写之后"一起记下来，核的是这一份模拟按探测体次序调用时的写序：D 行的位置、窗口只读、软复位的一笔写夹在
//   两次 STATUS 读之间、CRU 复位七个子步在软复位之后、强制复位与打开分页在 CRU 之前。主机侧不执行 video_iep2_hw.c：
//   D 行是否真在窗口读之前、这些步骤在真机上的先后由静态代码核对与开发板判据覆盖，本模拟不证明那两条；位置断言仍能
//   抓步骤表与纯函数的回归——表里多一笔或少一笔时，模拟照抄之后记录的位置就对不上
// 模拟寄存器的起点是 platform.md 的 Windows 运行中读数（与 RGA3 用例的 Wb 同一组：Repair 0xFFFF8283、Idle 0xEBE、
//   GPLL 1188 MHz），窗口里放一组互不相同的值（版本号取 [31:28] = 2 的合成值，开发板上主版本为 2 由用例覆盖）
#define VID_IEP2PM_SETUP   0xFFu             // 模拟在某个前提上停下了（起点读数不满足判定）
#define VID_IEP2PM_NONE    0xFFFFFFFFu       // 事件没有发生：在写日志里的位置
#define VID_IEP2_UNIT      13u               // RKG_VID_UNIT_IEP2（本文件不含 video.h，同 VDPU121、RGA3 的既有做法）

#define VID_IEP2PM_WORK    0x00000001u
#define VID_IEP2PM_STATUS  0x00000001u
#define VID_IEP2PM_INTSTS  0x00000003u
#define VID_IEP2PM_INTRAW  0x00000011u
#define VID_IEP2PM_VERSION 0x20001234u
#define VID_IEP2PM_MMUDTE  0x7F0E1000u
#define VID_IEP2PM_MMUST   0x00000009u
#define VID_IEP2PM_GATING  0x80000003u
#define VID_IEP2PM_DTE     0x4BF1D000u       // 设备级空页目录（与 VID-MMU 用例的实测地址同一组）

typedef struct _VID_IEP2_PM {
  uint32_t Path;          // 0 没上电、1 上电表已完成
  uint32_t VdpuUpAt;      // 公共段上电表第一笔之前的写数
  uint32_t LowUpAt;       // 低速段上电表之前的写数
  uint32_t UpAt;          // IEP2 上电表第一笔之前的写数
  uint32_t ChkAt;         // 上电后的快照读（模式 0 在两张表之间唯一的读点）
  uint32_t DownAt;        // IEP2 下电表第一笔之前的写数
  uint32_t LowDownAt;     // 低速段下电表之前的写数
  uint32_t VdpuDownAt;    // 公共段下电表之前的写数
  uint32_t EndAt;         // 收尾时的写数
  uint32_t DLineAt;       // 写 D 行时的写数（模式 1）
  uint32_t DLineReads;    // 写 D 行时的 IEP2 窗口读次数（模式 1）
  uint32_t WinReadAt;     // 读窗口五个寄存器时的写数
  uint32_t MmuReadAt;     // 读四个 IOMMU 寄存器时的写数
  uint32_t PathAt;        // 通路核对读 0x054 时的写数（模式 2）
  uint32_t PathReads;     // 通路核对之前的 IEP2 窗口读次数（模式 2）
  uint32_t MmuOnAt;       // 强制复位与打开一组分页之前的写数
  uint32_t MmuOnReads;    // 强制复位与打开一组分页之前的 IEP2 窗口读次数
  uint32_t OpenReads;     // 打开一组分页完成之后的 IEP2 窗口读次数（打开表的轮询读过窗口）
  uint32_t StatusPreAt;   // 软复位之前的 STATUS 读
  uint32_t SoftAt;        // 软复位第一笔之前的写数
  uint32_t SoftWrites;    // 软复位表的写数
  uint32_t SoftPolls;     // 软复位的轮询次数
  uint32_t SoftOk;        // 软复位的结果
  uint32_t StatusPostAt;  // 软复位之后的 STATUS 读
  uint32_t CruAt;         // CRU 复位第一笔之前的写数
  uint32_t CruWrites;     // CRU 复位表的写数
  uint32_t DtePostRstAt;  // CRU 复位之后的 DTE_ADDR 读
  uint32_t PagingCloseAt; // 关闭分页之前的写数
  uint32_t PagingOpen;    // 1 = 打开了一组分页
  uint32_t PagingClose;   // 1 = 关闭了一组分页
  rkgpu_esc_video_probe_iep2 Out;
} VID_IEP2_PM;

static uint32_t
VidIep2Read (VID_SIM *S, uint32_t Off)
{
  return VidSimRd(S, RKG_VID_SP_IEP2, Off);   // 经模拟的读回调：IepReads 加一（"窗口有没有被读"按它核）
}

static uint32_t
VidIep2ProbeSim (VID_SIM *S, const VID_SNAP_IN *In, uint32_t Mode, VID_IEP2_PM *P)
{
  RKG_VID_IEP2_SNAP      Snap;
  RKG_VID_CHK            Chk;
  RKG_VID_SEQ_FAIL       Fail;
  RKG_VID_SEQ_FAIL       Roll;
  RKG_VID_MMU_RUN        Mmu;
  RKG_VID_VDPU_LOW_RUN   Low;
  uint32_t               Refs = 0u;
  uint32_t               LowMask = 0u;
  uint32_t               Power;
  uint32_t               PowOn = 0u;
  uint32_t               LowOn = 0u;
  uint32_t               Paging = 0u;
  uint32_t               Res;
  uint32_t               Win = (RKG_VID_IEP2_MMU_BASE + RKG_VID_IEP2_MMU_GROUP * 0x40u) / 4u;

  memset(P, 0, sizeof(*P));
  P->DLineAt = VID_IEP2PM_NONE;
  P->WinReadAt = VID_IEP2PM_NONE;
  P->MmuReadAt = VID_IEP2PM_NONE;
  P->PathAt = VID_IEP2PM_NONE;
  P->SoftAt = VID_IEP2PM_NONE;
  P->CruAt = VID_IEP2PM_NONE;
  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  VidIep2SimInit(S, In);
  S->CruEn = 1u;
  S->Iep[RKG_VID_IEP2_WORK_MODE / 4u] = VID_IEP2PM_WORK;
  S->Iep[RKG_VID_IEP2_STATUS / 4u] = VID_IEP2PM_STATUS;
  S->Iep[RKG_VID_IEP2_INT_STS_REG / 4u] = VID_IEP2PM_INTSTS;
  S->Iep[RKG_VID_IEP2_INT_RAW_REG / 4u] = VID_IEP2PM_INTRAW;
  S->Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2PM_VERSION;
  S->Iep[Win + RKG_VID_MMU_DTE_ADDR / 4u] = VID_IEP2PM_MMUDTE;
  S->Iep[Win + RKG_VID_MMU_STATUS / 4u] = VID_IEP2PM_MMUST;
  S->Iep[Win + RKG_VID_MMU_INT_MASK / 4u] = 0xFFFFFFFFu;
  S->Iep[Win + RKG_VID_MMU_AUTO_GATING / 4u] = VID_IEP2PM_GATING;
  // 公共段：掩码为 0（首用）时执行公共段的上电表
  P->VdpuUpAt = S->NWr;
  Refs = RkgVidVdpuGetPlan(Refs, VID_IEP2_UNIT, &Power);
  if (Power == 0u || RkgVidVdpuSeqPowerOn(&VidSimCb, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
    return VID_IEP2PM_SETUP;
  }
  VidIep2Snap(S, &Snap);
  if (RkgVidIep2CanPowerOn(&Snap, &Chk) == 0u) {
    return VID_IEP2PM_SETUP;
  }
  // 低速段：掩码由 0 变非 0 时执行上电表
  P->LowUpAt = S->NWr;
  memset(&Low, 0, sizeof(Low));
  if (RkgVidVdpuLowRun(&VidSimCb, S, LowMask, RKG_VID_VDPU_LOW_BIT(VID_IEP2_UNIT), 1u, &Low) == 0u) {
    return VID_IEP2PM_SETUP;
  }
  LowMask = Low.Mask;
  LowOn = 1u;
  // IEP2 的上电表
  P->UpAt = S->NWr;
  if (RkgVidIep2SeqPowerOn(&VidSimCbCru, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
    return VID_IEP2PM_SETUP;
  }
  P->Path = 1u;
  P->Out.Path = 1u;
  PowOn = 1u;
  VidIep2Snap(S, &Snap);
  P->ChkAt = S->NWr;                         // 上电后的快照读：模式 0 在两张表之间只有这一个读点
  if (Mode == RKG_VID_PROBE_MODE_OFF) {
    goto Down;
  }
  if (RkgVidIep2CanAccess(&Snap, &Chk) == 0u) {
    return VID_IEP2PM_SETUP;
  }
  if (Mode == RKG_VID_PROBE_MODE_READ) {
    P->DLineAt = S->NWr;                     // 探测体在这一点写 D 行并落盘
    P->DLineReads = S->IepReads;
    P->WinReadAt = S->NWr;
    P->Out.WorkMode = VidIep2Read(S, RKG_VID_IEP2_WORK_MODE);
    P->Out.Status = VidIep2Read(S, RKG_VID_IEP2_STATUS);
    P->Out.IntSts = VidIep2Read(S, RKG_VID_IEP2_INT_STS_REG);
    P->Out.IntRaw = VidIep2Read(S, RKG_VID_IEP2_INT_RAW_REG);
    P->Out.Version = VidIep2Read(S, RKG_VID_IEP2_VERSION);
    P->MmuReadAt = S->NWr;
    P->Out.MmuPreDte = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_DTE_ADDR);
    P->Out.MmuPreStatus = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_STATUS);
    P->Out.MmuPreIntMask = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK);
    P->Out.MmuPreAutoGating = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_AUTO_GATING);
    goto Down;                               // 全程不写窗口
  }
  // 模式 2：通路核对（0x054）、强制复位并打开一组分页、两次 STATUS 读之间的软复位、CRU 复位、关闭分页
  P->PathAt = S->NWr;
  P->PathReads = S->IepReads;
  P->Out.Version = VidIep2Read(S, RKG_VID_IEP2_VERSION);
  if (RkgVidIep2IdOk(P->Out.Version) == 0u) {
    return VID_IEP2PM_SETUP;
  }
  P->MmuOnAt = S->NWr;
  P->MmuOnReads = S->IepReads;
  memset(&Mmu, 0, sizeof(Mmu));
  if (RkgVidMmuOnRunBank(&VidSimCbCru, S, &RkgVidMmuBankIep2, VID_IEP2PM_DTE, &Mmu) != RKG_VID_MMU_OK) {
    return VID_IEP2PM_SETUP;
  }
  P->PagingOpen = 1u;
  Paging = 1u;
  P->OpenReads = S->IepReads;
  P->Out.MmuOnDte = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_DTE_ADDR);
  P->Out.MmuOnStatus = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_STATUS);
  P->Out.MmuOnIntMask = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK);
  P->Out.MmuOnAutoGating = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_AUTO_GATING);
  P->StatusPreAt = S->NWr;
  P->Out.StatusPreSoftRst = VidIep2Read(S, RKG_VID_IEP2_STATUS);
  P->Out.DtePreSoftRst = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_DTE_ADDR);
  P->SoftAt = S->NWr;
  memset(&Fail, 0, sizeof(Fail));
  Res = RkgVidIep2SeqSoftReset(&VidSimCbCru, S, &Fail);
  P->SoftWrites = S->NWr - P->SoftAt;
  P->SoftPolls = Fail.Polls;
  P->SoftOk = (Res != 0u) ? 1u : 0u;
  P->Out.SoftPolls = P->SoftPolls;
  P->Out.SoftOk = P->SoftOk;
  if (Res == 0u) {
    return VID_IEP2PM_SETUP;                 // 模拟里 STATUS 的 bit0 总会置起；等不到的那一支由状态位用例覆盖
  }
  P->StatusPostAt = S->NWr;
  P->Out.StatusPostSoftRst = VidIep2Read(S, RKG_VID_IEP2_STATUS);
  P->Out.DtePostSoftRst = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_DTE_ADDR);
  P->Out.MmuStatusPostSoftRst = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_STATUS);
  P->CruAt = S->NWr;
  memset(&Fail, 0, sizeof(Fail));
  if (RkgVidIep2SeqCruReset(&VidSimCbCru, S, &Fail) == 0u) {
    return VID_IEP2PM_SETUP;
  }
  P->CruWrites = S->NWr - P->CruAt;
  P->DtePostRstAt = S->NWr;
  P->Out.DtePostRst = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_DTE_ADDR);
  P->Out.StatusPostRst = VidIep2Read(S, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_STATUS);
  P->Out.VerPostRst = VidIep2Read(S, RKG_VID_IEP2_VERSION);
  P->PagingCloseAt = S->NWr;
  memset(&Mmu, 0, sizeof(Mmu));
  if (RkgVidMmuOffRunBank(&VidSimCbCru, S, &RkgVidMmuBankIep2, &Mmu) != RKG_VID_MMU_OK) {
    return VID_IEP2PM_SETUP;
  }
  P->PagingClose = 1u;
  Paging = 0u;

Down:
  P->DownAt = S->NWr;
  if (Paging != 0u) {
    memset(&Mmu, 0, sizeof(Mmu));
    (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, &RkgVidMmuBankIep2, &Mmu);
  }
  if (PowOn != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    if (RkgVidIep2SeqPowerOff(&VidSimCbCru, S, &Fail) != RKG_VID_SEQ_DONE) {
      return VID_IEP2PM_SETUP;
    }
  }
  VidIep2Snap(S, &Snap);
  P->LowDownAt = S->NWr;
  if (LowOn != 0u) {
    memset(&Low, 0, sizeof(Low));
    if (RkgVidVdpuLowRun(&VidSimCb, S, LowMask, RKG_VID_VDPU_LOW_BIT(VID_IEP2_UNIT), 0u, &Low) == 0u) {
      return VID_IEP2PM_SETUP;
    }
    LowMask = Low.Mask;
  }
  P->VdpuDownAt = S->NWr;
  Refs = RkgVidVdpuPutPlan(Refs, VID_IEP2_UNIT, &Power);
  if (Power != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    if (RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail) != RKG_VID_SEQ_DONE) {
      return VID_IEP2PM_SETUP;
    }
  }
  P->EndAt = S->NWr;
  return 0u;
}

// 写日志里落在 IEP2 窗口的笔数：OnlyUnit 为 1 时只数单元寄存器（窗口内 +0x800 之前），为 0 时把 IOMMU 组也算进来
static uint32_t
VidIep2Writes (const VID_SIM *S, uint32_t From, uint32_t OnlyUnit)
{
  uint32_t I;
  uint32_t N = 0u;

  for (I = From; I < S->NWr && I < VID_SIM_JOURNAL; I++) {
    if (S->J[I].Space != (uint8_t)RKG_VID_SP_IEP2) {
      continue;
    }
    if (OnlyUnit == 0u || S->J[I].Off < RKG_VID_IEP2_MMU_BASE) {
      N++;
    }
  }
  return N;
}

static void
TestVidIep2ProbeBody (void)
{
  VID_SIM                  Sim;
  VID_IEP2_PM              Pm;
  uint32_t                 Res;
  uint32_t                 N;
  uint32_t                 Ok;
  uint32_t                 K;
  const RKG_VID_SEQ_STEP  *Step;

  Section("VID-PLAT-DIAG iep2 probe body");

  // 1. 模式 0（真实输入：Windows 运行中的读数）：公共段与低速段各取放一次，次序是公共段上电表 → 低速段 → IEP2 上电表
  //    → 上电后的快照读（模式 0 在两张表之间唯一的读点；窗口的通路核对只在模式 2）→ 下电表 → 放低速段 → 放公共段；
  //    全程不读也不写 IEP2 窗口（读次数与写日志都为 0）
  Res = VidIep2ProbeSim(&Sim, &VidSnapWinRunning, RKG_VID_PROBE_MODE_OFF, &Pm);
  Check(Res == 0u && Pm.Path == 1u && Pm.Out.Path == 1u &&
        Pm.VdpuUpAt == 0u && Pm.LowUpAt > Pm.VdpuUpAt && Pm.UpAt == Pm.LowUpAt + 1u &&
        Pm.ChkAt == Pm.UpAt + RKG_VID_IEP2_SEQ_UP_COUNT && Pm.DownAt == Pm.ChkAt &&
        Pm.LowDownAt == Pm.DownAt + RKG_VID_IEP2_SEQ_DOWN_COUNT && Pm.VdpuDownAt == Pm.LowDownAt + 1u &&
        Pm.EndAt > Pm.VdpuDownAt && Sim.IepReads == 0u && VidIep2Writes(&Sim, 0u, 0u) == 0u &&
        Pm.DLineAt == VID_IEP2PM_NONE && Pm.WinReadAt == VID_IEP2PM_NONE &&
        Pm.MmuReadAt == VID_IEP2PM_NONE && Pm.PathAt == VID_IEP2PM_NONE && Pm.SoftAt == VID_IEP2PM_NONE &&
        Pm.CruAt == VID_IEP2PM_NONE,
        "mode 0: the simulated write order is the probe body's call order (common segment up, low-speed segment, the "
        "IEP2 up table, the post-power snapshot read, the down table, low-speed put, common put); the IEP2 window is "
        "never read (%u reads) or written (%u writes). The host does not run video_iep2_hw.c: the real order comes "
        "from the static code check and the board criteria", Sim.IepReads, VidIep2Writes(&Sim, 0u, 0u));
  Check(VidWrIs(&Sim, Pm.LowUpAt, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220000u) &&
        VidWrIs(&Sim, Pm.UpAt, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x00700070u) &&
        VidWrIs(&Sim, Pm.DownAt, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x00700070u) &&
        VidWrIs(&Sim, Pm.LowDownAt, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u),
        "mode 0: the low-speed get opens GATE_CON(44) bits 1, 5, the IEP2 up and down tables close GATE_CON(45) "
        "bits 4..6, and the low-speed put closes GATE_CON(44) again");

  // 2. 模式 1：D 行与九个窗口读在同一个写数上（D 行先于读：模拟在写 D 行时记下读次数，之后才读），窗口只读不写；
  //    读数逐项落进 IEP2 段
  Res = VidIep2ProbeSim(&Sim, &VidSnapWinRunning, RKG_VID_PROBE_MODE_READ, &Pm);
  Check(Res == 0u && Pm.Path == 1u && Pm.DLineAt != VID_IEP2PM_NONE &&
        Pm.DLineAt == Pm.WinReadAt && Pm.WinReadAt == Pm.MmuReadAt && Pm.DLineReads == 0u &&
        Sim.IepReads == 9u && VidIep2Writes(&Sim, 0u, 0u) == 0u,
        "mode 1: the D line comes before the window reads (0 IEP2 reads when the D line is written, 9 after it: "
        "0x008/0x014/0x028/0x02c/0x054 and the iommu 0x800/0x804/0x81c/0x824), and not one window write. The "
        "host does not run video_iep2_hw.c: the real order comes from the static code check and the board criteria");
  Check(Pm.Out.WorkMode == VID_IEP2PM_WORK && Pm.Out.Status == VID_IEP2PM_STATUS &&
        Pm.Out.IntSts == VID_IEP2PM_INTSTS && Pm.Out.IntRaw == VID_IEP2PM_INTRAW &&
        Pm.Out.Version == VID_IEP2PM_VERSION && Pm.Out.MmuPreDte == VID_IEP2PM_MMUDTE &&
        Pm.Out.MmuPreStatus == VID_IEP2PM_MMUST && Pm.Out.MmuPreIntMask == 0xFFFFFFFFu &&
        Pm.Out.MmuPreAutoGating == VID_IEP2PM_GATING,
        "mode 1: 0x008/0x014/0x028/0x02c/0x054 and the iommu 0x800/0x804/0x81c/0x824 land in their fields");
  Check(VidWrIs(&Sim, Pm.MmuReadAt, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x00700070u),
        "mode 1: the first write after the reads is the IEP2 power-off table (GATE_CON(45) bits 4..6 closed)");

  // 3. 模式 2：通路核对读 0x054 在强制复位之前；强制复位与打开分页在软复位之前；软复位表的一笔写夹在两次 STATUS 读
  //    之间（模拟在两次读之前各记一个写数，读不改变写数）；CRU 复位七个子步（6 笔写与 1 个 5 µs 延时）在软复位之后，
  //    之后才读 DTE_ADDR / STATUS / 0x054，再关闭分页
  Res = VidIep2ProbeSim(&Sim, &VidSnapWinRunning, RKG_VID_PROBE_MODE_RESET, &Pm);
  Check(Res == 0u && Pm.Path == 1u && Pm.PagingOpen == 1u && Pm.PagingClose == 1u &&
        Pm.PathAt != VID_IEP2PM_NONE && Pm.PathAt <= Pm.MmuOnAt &&
        Pm.PathReads == 0u && Pm.MmuOnReads == 1u && Pm.OpenReads > Pm.MmuOnReads &&
        Pm.MmuOnAt < Pm.SoftAt &&
        Pm.SoftAt == Pm.StatusPreAt && Pm.SoftWrites == 1u && Pm.SoftPolls == 1u && Pm.SoftOk == 1u &&
        Pm.StatusPostAt == Pm.SoftAt + Pm.SoftWrites && Pm.CruAt == Pm.StatusPostAt &&
        Pm.CruWrites == 6u && Pm.DtePostRstAt == Pm.CruAt + Pm.CruWrites &&
        Pm.PagingCloseAt == Pm.DtePostRstAt && Sim.Delay5 == 1u,
        "mode 2: the simulated write order is the probe body's call order (the path check reads 0x054, force reset "
        "and paging open, the soft-reset write between the two STATUS read points, the seven-step cru reset with 6 "
        "writes and one 5-us delay, the post-reset reads, paging close). The host does not run video_iep2_hw.c: the "
        "real order comes from the static code check and the board criteria");
  Ok = 1u;
  N = 0u;
  for (K = 0u; K < RKG_VID_IEP2_CRU_RST_STEPS; K++) {
    Step = &RkgVidIep2SeqCruRst[K];
    if (Step->Op != RKG_VID_SEQ_WRITE) {
      continue;
    }
    if (!VidWrIs(&Sim, Pm.CruAt + N, RKG_VID_SP_CRU, Step->Off, Step->Val)) {
      Ok = 0u;
    }
    N++;
  }
  Check(Ok != 0u && N == Pm.CruWrites,
        "mode 2: the writes after the soft reset are the IEP2 cru reset table in order (A, H, CORE pulled, then the "
        "three released)");
  Check(VidWrIs(&Sim, Pm.SoftAt, RKG_VID_SP_IEP2, RKG_VID_IEP2_CONFIG0, RKG_VID_IEP2_SOFT_RST_BIT) &&
        VidIep2Writes(&Sim, 0u, 1u) == 1u,
        "mode 2: the only unit-register write is IEP_CONFIG0 bit21 (the soft reset); everything else written in the "
        "window is the iommu group at +0x800");
  Check(Pm.Out.Version == VID_IEP2PM_VERSION && Pm.Out.DtePostRst == Pm.Out.MmuOnDte &&
        Pm.Out.VerPostRst == VID_IEP2PM_VERSION && Pm.Out.SoftOk == 1u && Pm.Out.SoftPolls == 1u,
        "mode 2: the path check reads the version, the pre-soft-reset dte is the one the open table left, and the "
        "version still reads after the cru reset");
}

void
TestVidDiag (void)
{
  RKG_VID_SNAP Snap;
  RKG_VID_CHK Chk;
  uint32_t Row[RKG_VID_SNAP_REGS];
  uint32_t Prb[RKG_VID_PROBE_READ_COUNT];
  uint32_t Bad;
  uint32_t I;

  Section("VID-PLAT-DIAG probe");

  // 1. 码号与码表：WDDM 段新行，管理级 + Level 2 与 0xE04、0xE05 同一套属性
  Check(RKGPU_ESC_VIDEO_PROBE == 0xE07u,
        "escape code VIDEO_PROBE = 0xE07, WDDM segment (admin + Level 2, same attributes as 0xE04/0xE05)");
  Check(RKGPU_ESC_COUNT == 53u,
        "escape table has %u codes (24 diagnostic-segment codes, 10 render-segment codes, 19 WDDM-segment codes "
        "0xE00..0xE12)", (unsigned)RKGPU_ESC_COUNT);

  // 2. 入参 8 字节：单元与模式
  Check(sizeof(rkgpu_esc_video_probe_in) == 8u, "probe in: unit + mode = 8 bytes");
  Check(RKGPU_VID_PROBE_SNAP_BEFORE == 0u && RKGPU_VID_PROBE_SNAP_ON == 1u && RKGPU_VID_PROBE_SNAP_AFTER == 2u,
        "snapshot rows: before = 0, on = 1, after = 2");

  // 3. 出参 1676 字节按 8 字节对齐：头部 8 个字段、三行 vdec0 快照、模式 1 的读数、补齐两个字、三行 AV1 快照，
  //    版本 3 再补齐一个字并追加编码的 CRU 三行，版本 4 再追加 vdec1 快照的三行并补齐一个字，版本 5 再追加
  //    VDPU121 段的 43 个字并补齐一个字，版本 6 再追加 rkjpegd 段的 43 个字，版本 7 再追加 VEPU121 段（段首 16 项 +
  //    四个核各 26 项，共 120 个字）。已有字段的偏移逐个不变
  Check(sizeof(rkgpu_esc_video_probe_out) == 2184u,
        "probe out is 2184 bytes (8-byte aligned; version 2 appends SnapAv1, version 3 appends SnapVenc, "
        "version 4 appends SnapVdec1, version 5 appends the 43-word VDPU121 segment, version 6 appends the "
        "43-word rkjpegd segment, version 7 appends the 120-word VEPU121 segment, version 8 appends the 81-word "
        "RGA3 segment, version 9 appends the 46-word IEP2 segment)");
  Check(RKGPU_VIDEO_PROBE_VERSION == 3u, "the structure version of the encoder probes is 3");
  Check(RKGPU_VIDEO_PROBE_VERSION_VDEC1 == 4u,
        "the structure version of the vdec1 probe is the encoder version plus one");
  Check(RKGPU_VIDEO_PROBE_VERSION_V121 == 5u,
        "the structure version of the vdp121 probe follows the vdec1 version (not RKGPU_VIDEO_PROBE_VERSION + 1)");
  Check(RKGPU_VIDEO_PROBE_VERSION_JPGD == 6u,
        "the structure version of the rkjpegd probe follows the vdp121 version");
  Check(RKGPU_VIDEO_PROBE_VERSION_JPEGE == 7u,
        "the structure version of the jpege probe follows the rkjpegd version");
  Check(RKGPU_VIDEO_PROBE_VERSION_RGA3 == 8u,
        "the structure version of the rga3 probe follows the jpege version");
  Check(RKGPU_VIDEO_PROBE_VERSION_IEP2 == 9u,
        "the structure version of the iep2 probe follows the rga3 version");
  Check(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, FailStage) == 8u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, FailValue) == 24u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, ElapsedUs) == 28u,
        "probe out header: FailStage at 8, FailValue at 24, ElapsedUs at 28");
  Check(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Snap) == 32u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, HwId) == 308u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Mmu) == 312u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved) == 352u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, SnapAv1) == 360u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved2) == 564u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, SnapVenc) == 568u,
        "probe out: Snap at 32 (3x23 words), HwId at 308, Mmu at 312 (2x5 words), Reserved at 352, "
        "SnapAv1 at 360 (3x17 words), Reserved2 at 564, SnapVenc at 568 (3x6 words)");
  Check(RKGPU_VID_PROBE_SNAP_VENC_REGS == 6u && RKG_VID_VENC_CRU_REGS == 6u &&
        sizeof(((rkgpu_esc_video_probe_out *)0)->SnapVenc) == 3u * 6u * 4u,
        "SnapVenc is 3 rows of 6 CRU words (the version-3 tail)");
  Check(RKGPU_VID_PROBE_SNAP_VDEC1_REGS == 17u && RKG_VID_VDEC1_SNAP_REGS == 17u &&
        sizeof(((rkgpu_esc_video_probe_out *)0)->SnapVdec1) == 3u * 17u * 4u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, SnapVdec1) == 640u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved3) == 844u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved3) + sizeof(uint32_t) ==
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121CruPreClksel98),
        "SnapVdec1 is 3 rows of 17 words at 640, Reserved3 pads to 844 and the VDPU121 segment starts at 848");
  // 版本 5 的 VDPU121 段：43 个字，段首在 848，最后的清缓存寄存器在 +168（1016），补齐字在 1020，整结构 1024
  Check(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121CruPreClksel98) == 848u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121IntStatus) == 920u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121MmuPreFrDte) == 932u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121MmuPostOnDte) == 948u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121SoftRstRead0) == 964u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121DtePreSoftRst) == 1004u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121ClrCache) == 1016u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved4) == 1020u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved4) + sizeof(uint32_t) ==
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdCruPreClksel98),
        "VDPU121 segment: start 848, b1 at +72 (920), the iommu rows at +84 and +100, the ten soft-reset "
        "reads at +116, dte at +156, clr cache at +168 (1016), Reserved4 at 1020, the rkjpegd segment at 1024");
  Check(RKGPU_VID_PROBE_V121_WORDS == 43u && RKGPU_VID_PROBE_V121_WORDS * sizeof(uint32_t) ==
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved4) -
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121CruPreClksel98),
        "the VDPU121 segment is 43 uint32 words (172 bytes)");
  // 版本 6 的 rkjpegd 段（单元 6）：43 个字，段首在 1024，B5 的三个字在 +72、两行 IOMMU 在 +84 与 +100、软复位的
  //    10 次读在 +116～+152、软复位前后的 DTE_ADDR 与软复位之后的 STATUS 在 +156～+164、强制复位的读次数在 +168，
  //    段末在 1196（VEPU121 段从这里起）；单元 0～5 的字段偏移逐个不变
  Check(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdCruPreClksel98) == 1024u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdCruDownRst45) == 1092u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdId) == 1096u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdMmuPreFrDte) == 1108u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdMmuPostOnDte) == 1124u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdSoftRstRead0) == 1140u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdSoftRstRead9) == 1176u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdDtePreSoftRst) == 1180u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdMmuStatusPostSoftRst) == 1188u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdForceResetPolls) == 1192u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdForceResetPolls) + sizeof(uint32_t) ==
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCoreMask),
        "rkjpegd segment: cru rows at +0/+24/+48, id at +72 (1096), the iommu rows at +84 and +100, the ten "
        "soft-reset reads at +116..+152, dte at +156, status at +164, force reset polls at +168 (1192), the "
        "VEPU121 segment at 1196");
  Check(RKGPU_VID_PROBE_JPGD_WORDS == 43u && RKGPU_VID_PROBE_JPGD_WORDS * sizeof(uint32_t) ==
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCoreMask) -
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdCruPreClksel98),
        "the rkjpegd segment is 43 uint32 words (172 bytes)");
  // 版本 7 的 VEPU121 段（单元 7）：段首 16 项（JpeCoreMask 与三组五项 CRU 读数）在 1196，四个核各 26 项（104 字节）
  //    从 1260 起，整结构 1676 字节；每核的上下电读数在 +0/+20、B1 在 +40、B2 的两行 IOMMU 在 +52/+68、B3 在 +84、
  //    B4 在 +88、B5 在 +100
  Check(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCoreMask) == 1196u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCruCommonClksel98) == 1200u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCruLowClksel98) == 1220u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCruEndClksel98) == 1240u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCruEndRst45) == 1256u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Jpe) == 1260u,
        "VEPU121 segment: mask at 1196, the three five-word CRU groups at 1200..1256, the four core blocks at 1260");
  Check(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, CruDownClksel98) == 20u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, IntStatus) == 40u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, EncCtrl) == 44u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, StrmLimit) == 48u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, MmuPreDte) == 52u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, MmuOnDte) == 68u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, ForceResetPolls) == 84u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, DtePreRst) == 88u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, DtePostRst) == 92u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, StatusPostRst) == 96u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, ClrCache) == 100u,
        "VEPU121 core block: cru rows at +0/+20, b1 at +40/44/48, the iommu rows at +52 and +68, polls at +84, "
        "the reset reads at +88/92/96, clr cache at +100");
  Check(RKGPU_VID_PROBE_JPEGE_CORE_WORDS == 26u && sizeof(rkgpu_esc_video_probe_core) == 104u &&
        RKGPU_VID_PROBE_JPEGE_WORDS == 120u && RKGPU_VID_PROBE_JPEGE_WORDS * sizeof(uint32_t) == 480u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, RgaCoreMask) -
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCoreMask) == 480u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Jpe) +
        RKGPU_VID_PROBE_JPEGE_CORES * sizeof(rkgpu_esc_video_probe_core) ==
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, RgaCoreMask),
        "the VEPU121 segment is 120 words (16 header + 4 cores x 26), and the four core blocks end where the "
        "RGA3 segment starts");
  Check(RKG_VID_PROBE_UNIT_JPEGE == 7u && RKG_VID_SP_JPEGE0 == RKG_VID_SP_JPEGD + 1u &&
        RKG_VID_SP_JPEGE3 == RKG_VID_SP_JPEGE0 + 3u &&
        RKG_VID_JPEGE_MMU_BASE == 0x800u && RKG_VID_JPEGE_MMU_GROUP == 0u,
        "probe unit 7 is the four VEPU121 cores; register spaces 10..13 (video.h unit indices 7..10), the "
        "window stride is 0x4000, one IOMMU group at +0x800");
  // 选核的纯函数：缺省 0xf；有 bit4 及以上取低 4 位并给 W；低 4 位为 0 时给 W 且不选核。原值同时有高位与低 4 位全 0
  //    时两位都给（0x10 与 0xf0）
  Check(RkgVidJpegeCoresPlan(0u, 0u, &Bad) == 0xFu && Bad == 0u,
        "VideoJpegeCores absent: all four cores (0xf), no warning");
  Check(RkgVidJpegeCoresPlan(1u, 1u, &Bad) == 1u && Bad == 0u, "VideoJpegeCores = 1: core 0 only, no warning");
  Check(RkgVidJpegeCoresPlan(1u, 5u, &Bad) == 5u && Bad == 0u, "VideoJpegeCores = 5: cores 0 and 2, no warning");
  Check(RkgVidJpegeCoresPlan(1u, 0xFu, &Bad) == 0xFu && Bad == 0u, "VideoJpegeCores = 0xf: all four cores");
  Check(RkgVidJpegeCoresPlan(1u, 0x15u, &Bad) == 5u && Bad == RKG_VID_JPEGE_CORES_W_EXCESS,
        "VideoJpegeCores = 0x15: bits above bit 3 are dropped, cores 0 and 2 with the excess warning");
  Check(RkgVidJpegeCoresPlan(1u, 0u, &Bad) == 0u && Bad == RKG_VID_JPEGE_CORES_W_ZERO,
        "VideoJpegeCores = 0: no core, with the no-core warning");
  Check(RkgVidJpegeCoresPlan(1u, 0x10u, &Bad) == 0u &&
        Bad == (RKG_VID_JPEGE_CORES_W_EXCESS | RKG_VID_JPEGE_CORES_W_ZERO),
        "VideoJpegeCores = 0x10: both warnings (bits above bit 3 and no low core)");
  Check(RkgVidJpegeCoresPlan(1u, 0xFFFFFFFFu, &Bad) == 0xFu && Bad == RKG_VID_JPEGE_CORES_W_EXCESS,
        "VideoJpegeCores = 0xffffffff (unspecified): all four cores with the excess warning");
  // 选核的纯函数（RGA3）：缺省与低两位为 0 都是 0x3；只取低两位，bit2 及以上不写原因；0x3 是两个核
  Check(RkgVidRgaCoresPlan(0u, 0u, &Bad) == 0x3u && Bad == 0u,
        "VideoRgaCores absent: both cores (0x3), no warning");
  Check(RkgVidRgaCoresPlan(1u, 0u, &Bad) == 0x3u && Bad == RKG_VID_RGA_CORES_W_ZERO,
        "VideoRgaCores = 0: both cores (0x3) with the no-core warning");
  Check(RkgVidRgaCoresPlan(1u, 1u, &Bad) == 1u && Bad == 0u, "VideoRgaCores = 1: core 0 only, no warning");
  Check(RkgVidRgaCoresPlan(1u, 2u, &Bad) == 2u && Bad == 0u, "VideoRgaCores = 2: core 1 only, no warning");
  Check(RkgVidRgaCoresPlan(1u, 3u, &Bad) == 3u && Bad == 0u, "VideoRgaCores = 3: both cores, no warning");
  Check(RkgVidRgaCoresPlan(1u, 0xFFu, &Bad) == 3u && Bad == 0u,
        "VideoRgaCores = 0xff: only the low two bits are used, both cores, no warning");
  // 共用开关与核掩码合算每核 Enable（RkgVidCoreEnable）：开发板实测（VID-PLAT-PWR:on-demand 的 units-boot.txt）
  //   曾因只填 JPEGE0 与 RGA3_0 的 Enable，导致 VEPU121-1..3（单元 8～10）与 RGA3-1（单元 12）全部显示 switch off、
  //   节点数少 3 个（table 9 而不是全开 12）。核对缺省掩码、部分掩码、RGA 只选核 1 与共用开关为 0 四种情形。
  {
    uint32_t K;
    uint32_t Mj = RkgVidJpegeCoresPlan(0u, 0u, &Bad);  // 缺省 0xF
    uint32_t Mr = RkgVidRgaCoresPlan(0u, 0u, &Bad);    // 缺省 0x3

    for (K = 0u; K < 4u; K++) {
      Check(RkgVidCoreEnable(1u, Mj, K) == 1u && RkgVidCoreEnable(0u, Mj, K) == 0u,
            "[board] VEPU121-%u with default mask 0x%x: group on -> Enable 1, group off -> Enable 0", K, Mj);
    }
    Check(RkgVidCoreEnable(1u, 0x5u, 0u) == 1u && RkgVidCoreEnable(1u, 0x5u, 1u) == 0u &&
          RkgVidCoreEnable(1u, 0x5u, 2u) == 1u && RkgVidCoreEnable(1u, 0x5u, 3u) == 0u,
          "VEPU121 partial mask 0x5: cores 0 and 2 enabled, cores 1 and 3 off");
    Check(RkgVidCoreEnable(1u, Mr, 0u) == 1u && RkgVidCoreEnable(1u, Mr, 1u) == 1u &&
          RkgVidCoreEnable(0u, Mr, 0u) == 0u && RkgVidCoreEnable(0u, Mr, 1u) == 0u,
          "[board] RGA3 with default mask 0x%x: both cores enabled when group on, both off when group off", Mr);
    Check(RkgVidCoreEnable(1u, 0x1u, 0u) == 1u && RkgVidCoreEnable(1u, 0x1u, 1u) == 0u &&
          RkgVidCoreEnable(1u, 0x2u, 0u) == 0u && RkgVidCoreEnable(1u, 0x2u, 1u) == 1u,
          "RGA3 partial masks: 0x1 enables core 0 only, 0x2 enables core 1 only");
  }
  // 单元 8 的探测编号、出参版本与段：版本在 VEPU121 的 7 之上加 1；段首 1 项与两核各 40 项，共 324 字节；已有字段的
  //    偏移逐个不变，结构从 1676 增到 2000
  Check(RKG_VID_PROBE_UNIT_RGA3 == 8u && RKGPU_VIDEO_PROBE_VERSION_RGA3 == 8u &&
        RKGPU_VIDEO_PROBE_VERSION_JPEGE == 7u && RKGPU_VIDEO_PROBE_VERSION_JPGD == 6u &&
        RKGPU_VIDEO_PROBE_VERSION_V121 == 5u && RKGPU_VIDEO_PROBE_VERSION_VDEC1 == 4u,
        "probe unit 8 is RGA3; its version is 8 and the versions of units 0..7 are unchanged");
  Check(sizeof(rkgpu_esc_video_probe_out) == 2184u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, RgaCoreMask) == 1676u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Rga) == 1680u &&
        RKGPU_VID_PROBE_RGA3_WORDS == 81u && RKGPU_VID_PROBE_RGA3_CORE_WORDS == 40u &&
        sizeof(rkgpu_esc_video_probe_rga3) == 160u &&
        RKGPU_VID_PROBE_RGA3_WORDS * sizeof(uint32_t) == 324u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Iep2) -
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, RgaCoreMask) == 324u,
        "the RGA3 segment is 81 words (1 mask + 2 cores x 40) = 324 bytes from 1676; the IEP2 segment starts at 2000");
  Check(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, CruPre) == 4u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, CruUp) == 28u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, CruDown) == 52u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, SysCtrl) == 76u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, MmuPreDte) == 100u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, MmuOnDte) == 116u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, ForceResetPolls) == 132u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, DtePreRst) == 136u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, VerPostRst) == 148u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, FailStage) == 152u,
        "RGA3 core block: cru rows at +4/+28/+52, the window reads at +76, the iommu rows at +100 and +116, force "
        "reset polls at +132, dte at +136, the post-reset version at +148, the per-core failure at +152");
  // 单元 9 的 IEP2 段（版本 9 追加的 46 个字：45 个有效字 + 1 个补齐字）：段首 2000、整结构 2184；已有字段的偏移
  //    逐个不变。段内的三组六项 CRU 快照在 +4/+28/+52，窗口五个读数在 +76～+92，两行 IOMMU 在 +96 与 +112，强制复位
  //    的读次数 +128、软复位的轮询次数与结果 +132/+136，软复位之前 STATUS 在 +140、CRU 复位之后的 DTE_ADDR 在 +160、
  //    失败段与步号在 +172/+176、补齐字在 +180
  Check(RKG_VID_PROBE_UNIT_IEP2 == 9u && RKGPU_VIDEO_PROBE_VERSION_IEP2 == 9u &&
        RKGPU_VIDEO_PROBE_VERSION_RGA3 == 8u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Iep2) == 2000u &&
        RKGPU_VID_PROBE_IEP2_WORDS == 46u && RKGPU_VID_PROBE_IEP2_CRU == 6u &&
        sizeof(rkgpu_esc_video_probe_iep2) == 184u &&
        RKGPU_VID_PROBE_IEP2_WORDS * sizeof(uint32_t) == 184u &&
        sizeof(rkgpu_esc_video_probe_out) - RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Iep2) == 184u,
        "probe unit 9 is IEP2; its version is 9 and the versions of units 0..8 are unchanged; the IEP2 segment is "
        "46 words (45 valid + 1 pad) = 184 bytes from 2000; the struct grows 2000 -> 2184");
  Check(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, CruPre) == 4u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, CruUp) == 28u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, CruDown) == 52u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, WorkMode) == 76u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, Version) == 92u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, MmuPreDte) == 96u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, MmuOnDte) == 112u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, ForceResetPolls) == 128u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, SoftPolls) == 132u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, StatusPreSoftRst) == 140u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, DtePostRst) == 160u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, FailStage) == 172u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, Reserved) == 180u,
        "IEP2 segment: cru rows at +4/+28/+52, the five window reads at +76..+92, the iommu rows at +96 and +112, "
        "force reset polls at +128, the soft reset polls and result at +132/+136, the pre-soft-reset status at "
        "+140, the post-CRU-reset dte at +160, the failure at +172 and the pad at +180");
  // 单元 9 的探测引用的项：寄存器组 16、一组 IOMMU 在窗口内 +0x800（组 0）、快照表 12 个寄存器、序列名表四项。
  //    上下电表与 CRU 复位表只写 PMU 与 CRU（模式 0 全程不访问窗口）；软复位表写窗口的 0x004 与 0x014。描述宏展开后
  //    的其余字段只写在 driver/video_iep2_hw.c 里，本测试不含那个 .c，取值交给内核编译与验收核对
  Check(RKG_VID_SP_IEP2 == 16u && RKG_VID_IEP2_MMU_GROUP == 0u && RKG_VID_IEP2_MMU_BASE == 0x800u &&
        RkgVidMmuBankIep2.Space == RKG_VID_SP_IEP2 && RkgVidMmuBankIep2.Groups == 1u &&
        RkgVidMmuBankIep2.ForceReset == 1u && RkgVidMmuBankIep2.Base != NULL &&
        RkgVidMmuBankIep2.Base[0] == RKG_VID_IEP2_MMU_BASE,
        "IEP2 uses register space 16 with one iommu group at +0x800 (force reset before paging)");
  Check(RKG_VID_IEP2_SNAP_REGS == 12u && RkgVidIep2SnapRegs[0].Space == RKG_VID_SP_PMU &&
        RkgVidIep2SnapRegs[0].Off == RKG_VID_PMU_REPAIR &&
        RkgVidIep2SnapRegs[1].Space == RKG_VID_SP_PMU && RkgVidIep2SnapRegs[1].Off == RKG_VID_PMU_IDLE &&
        RkgVidIep2SnapRegs[RKG_VID_IEP2_SNAP_REGS - 1u].Space == RKG_VID_SP_CRU &&
        RkgVidIep2SnapRegs[RKG_VID_IEP2_SNAP_REGS - 1u].Off == RKG_VID_CRU_MODE_CON0,
        "the descriptor's snapshot table has the 12 T51 registers (repair, idle, then the six cru and four gpll)");
  Check(RKG_VID_IEP2_SEQ_NAMES == 4u &&
        RkgVidIep2SeqNames[0].Steps == RkgVidIep2SeqUp &&
        strcmp(RkgVidIep2SeqNames[0].Name, "iep2-power-on") == 0 &&
        RkgVidIep2SeqNames[1].Steps == RkgVidIep2SeqDown &&
        strcmp(RkgVidIep2SeqNames[1].Name, "iep2-power-off") == 0 &&
        RkgVidIep2SeqNames[2].Steps == RkgVidIep2SeqCruRst &&
        strcmp(RkgVidIep2SeqNames[2].Name, "iep2-cru-reset") == 0 &&
        RkgVidIep2SeqNames[3].Steps == RkgVidIep2SeqSoftRst &&
        strcmp(RkgVidIep2SeqNames[3].Name, "iep2-soft-reset") == 0,
        "the descriptor's sequence-name table names the four T51 tables: iep2-power-on/off, cru-reset, soft-reset");
  {
    const RKG_VID_SEQ_STEP *Tab[4];
    uint32_t                Count[4];
    uint32_t                T;
    uint32_t                N;
    uint32_t                Win = 0u;

    Tab[0] = RkgVidIep2SeqUp;      Count[0] = RKG_VID_IEP2_SEQ_UP_COUNT;
    Tab[1] = RkgVidIep2SeqDown;    Count[1] = RKG_VID_IEP2_SEQ_DOWN_COUNT;
    Tab[2] = RkgVidIep2SeqCruRst;  Count[2] = RKG_VID_IEP2_CRU_RST_STEPS;
    Tab[3] = RkgVidIep2SeqSoftRst; Count[3] = RKG_VID_IEP2_SOFT_RST_STEPS;
    for (T = 0u; T < 3u; T++) {
      for (N = 0u; N < Count[T]; N++) {
        if (Tab[T][N].Space == RKG_VID_SP_IEP2) {
          Win++;
        }
      }
    }
    Check(Win == 0u,
          "the IEP2 power-on, power-off and CRU reset tables write PMU and CRU only; mode 0 never touches the window");
    Check(Count[3] == 2u && Tab[3][0].Op == RKG_VID_SEQ_WRITE && Tab[3][0].Space == RKG_VID_SP_IEP2 &&
          Tab[3][0].Off == RKG_VID_IEP2_CONFIG0 && Tab[3][0].Val == RKG_VID_IEP2_SOFT_RST_BIT &&
          Tab[3][1].Op == RKG_VID_SEQ_POLL && Tab[3][1].Space == RKG_VID_SP_IEP2 &&
          Tab[3][1].Off == RKG_VID_IEP2_STATUS && Tab[3][1].Mask == RKG_VID_IEP2_STATUS_DONE,
          "the soft-reset table writes IEP_CONFIG0 bit21 and then polls STATUS bit0 (the poll cap is "
          "RKG_VID_IEP2_RST_POLLS = 100)");
    Check(RKG_VID_IEP2_RST_POLLS == 100u,
          "the soft-reset poll cap is 100 reads of STATUS (1 us apart), matching rkjpegd");
  }
  // RGA3 的两个单元描述（driver\video_rga3_hw.c 的 VID_RGA3_DESC 宏）引用的 RGA3 组项逐项核对：快照表的 21 个寄存器、
  //    七行序列名、两核的步骤表与两项判定的函数、Bank、Tag 与中断号。主机侧只能核 RGA3 组的按核表，这些表本身是 RGA3
  //    纯逻辑头里的静态数据。描述宏展开后的其余字段只写在 driver\video_rga3_hw.c 里，本测试不含那个 .c（它依赖
  //    WDK），因此不核它们的取值：由内核编译（声明的类型与初始化器）与人工核对覆盖
  {
    static const struct { uint32_t Space; uint32_t Off; } SnapExp[RKG_VID_RGA3_SNAP_REGS] = {
      { RKG_VID_SP_PMU, RKG_VID_PMU_REQ },       { RKG_VID_SP_PMU, RKG_VID_PMU_ACK },
      { RKG_VID_SP_PMU, RKG_VID_PMU_IDLE },      { RKG_VID_SP_PMU, RKG_VID_PMU_PWR },
      { RKG_VID_SP_PMU, RKG_VID_PMU_PWR1 },      { RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN },
      { RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS }, { RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR },
      { RKG_VID_SP_CRU, RKG_VID_CRU_SEL98 },     { RKG_VID_SP_CRU, RKG_VID_CRU_SEL100 },
      { RKG_VID_SP_CRU, RKG_VID_CRU_SEL174 },    { RKG_VID_SP_CRU, RKG_VID_CRU_GATE44 },
      { RKG_VID_SP_CRU, RKG_VID_CRU_GATE45 },    { RKG_VID_SP_CRU, RKG_VID_CRU_GATE76 },
      { RKG_VID_SP_CRU, RKG_VID_CRU_RST44 },     { RKG_VID_SP_CRU, RKG_VID_CRU_RST45 },
      { RKG_VID_SP_CRU, RKG_VID_CRU_RST76 },     { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0 },
      { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON1 }, { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2 },
      { RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0 },
    };
    static const struct {
      const RKG_VID_SEQ_STEP *Steps; uint32_t Count; const char *Name; const char *Roll;
    } NameExp[RKG_VID_RGA3_SEQ_NAMES] = {
      { RkgVidRga30SeqUp,     RKG_VID_RGA3_C0_UP_COUNT,    "rga0-power-on",    NULL },
      { RkgVidRga30SeqDown,   RKG_VID_RGA3_C0_DOWN_COUNT,  NULL,               "rga0-rollback" },
      { RkgVidRga30SeqCruRst, RKG_VID_RGA3_CRU_RST_STEPS,  "rga0-cru-reset",   NULL },
      { RkgVidRga31SeqUp,     RKG_VID_RGA3_C1_UP_COUNT,    "rga1-power-on",    NULL },
      { RkgVidRga31SeqUpFw,   RKG_VID_RGA3_C1_UP_FW_COUNT, "rga1-power-on-fw", NULL },
      { RkgVidRga31SeqDown,   RKG_VID_RGA3_C1_DOWN_COUNT,  NULL,               "rga1-rollback" },
      { RkgVidRga31SeqCruRst, RKG_VID_RGA3_CRU_RST_STEPS,  "rga1-cru-reset",   NULL },
    };
    uint32_t BadDesc = 0u;
    uint32_t K;

    for (K = 0u; K < RKG_VID_RGA3_SNAP_REGS && BadDesc == 0u; K++) {
      if (RkgVidRga3SnapRegs[K].Space != SnapExp[K].Space || RkgVidRga3SnapRegs[K].Off != SnapExp[K].Off) {
        BadDesc = 1u;
      }
    }
    Check(BadDesc == 0u && RKG_VID_RGA3_SNAP_REGS == 21u && RKG_VID_RGA3_SEQ_NAMES == 7u,
          "the descriptors' snapshot table is the 21 T46 registers (pmu 8, cru 13) in declaration order");
    for (K = 0u; K < RKG_VID_RGA3_SEQ_NAMES && BadDesc == 0u; K++) {
      if (RkgVidRga3SeqNames[K].Steps != NameExp[K].Steps || RkgVidRga3SeqNames[K].Count != NameExp[K].Count ||
          (RkgVidRga3SeqNames[K].Name == NULL) != (NameExp[K].Name == NULL) ||
          (RkgVidRga3SeqNames[K].RollName == NULL) != (NameExp[K].Roll == NULL) ||
          (NameExp[K].Name != NULL && strcmp(RkgVidRga3SeqNames[K].Name, NameExp[K].Name) != 0) ||
          (NameExp[K].Roll != NULL && strcmp(RkgVidRga3SeqNames[K].RollName, NameExp[K].Roll) != 0)) {
        BadDesc = 1u;
      }
    }
    Check(BadDesc == 0u,
          "the descriptors' sequence-name table names the 7 T46 tables: rga0/rga1 power-on, rollback, cru-reset and "
          "the rga1 firmware-on table");
    Check(RkgVidRga3Core[0].SeqUp == RkgVidRga30SeqUp && RkgVidRga3Core[0].SeqUpFw == NULL &&
          RkgVidRga3Core[0].SeqDown == RkgVidRga30SeqDown && RkgVidRga3Core[0].SeqCruRst == RkgVidRga30SeqCruRst &&
          RkgVidRga3Core[0].SeqIrqOn == RkgVidRga30SeqIrqOn && RkgVidRga3Core[0].SeqIrqOff == RkgVidRga30SeqIrqOff &&
          RkgVidRga3Core[0].CanPowerOn == RkgVidRga3CanPowerOn0 && RkgVidRga3Core[0].CanAccess == RkgVidRga3CanAccess0 &&
          RkgVidRga3Core[0].Bank == &RkgVidMmuBankRga30 && RkgVidRga3Core[0].Tag != NULL &&
          strcmp(RkgVidRga3Core[0].Tag, "rga0 ") == 0 && RkgVidRga3Core[0].Irq == 24u && RkgVidRga3Core[0].Common == 1u,
          "core 0 description fields: the T46 power-on/power-off/cru-reset/irq tables, both judgements, its bank, "
          "tag \"rga0 \", irq 24 and the common segment");
    Check(RkgVidRga3Core[1].SeqUp == RkgVidRga31SeqUp && RkgVidRga3Core[1].SeqUpFw == RkgVidRga31SeqUpFw &&
          RkgVidRga3Core[1].SeqDown == RkgVidRga31SeqDown && RkgVidRga3Core[1].SeqCruRst == RkgVidRga31SeqCruRst &&
          RkgVidRga3Core[1].SeqIrqOn == RkgVidRga31SeqIrqOn && RkgVidRga3Core[1].SeqIrqOff == RkgVidRga31SeqIrqOff &&
          RkgVidRga3Core[1].CanPowerOn == RkgVidRga3CanPowerOn1 && RkgVidRga3Core[1].CanAccess == RkgVidRga3CanAccess1 &&
          RkgVidRga3Core[1].Bank == &RkgVidMmuBankRga31 && RkgVidRga3Core[1].Tag != NULL &&
          strcmp(RkgVidRga3Core[1].Tag, "rga1 ") == 0 && RkgVidRga3Core[1].Irq == 25u && RkgVidRga3Core[1].Common == 0u,
          "core 1 description fields: the T46 full/firmware-on/power-off/cru-reset/irq tables, both judgements, its "
          "bank, tag \"rga1 \", irq 25 and no common segment");
  }
  // RGA3 的五张上下电表与两张 CRU 复位表只写 PMU 与 CRU：模式 0 与模式 1 的窗口访问在探测体里由"能否访问"判定把守，
  //    表本身一笔窗口寄存器都不写（模式 1 的六个窗口读数只由探测体读；两张中断开关表另写窗口的 INT_CLR、INT_EN）
  {
    const RKG_VID_SEQ_STEP *Tab[7];
    uint32_t                Count[7];
    uint32_t                T;
    uint32_t                N;
    uint32_t                S;
    uint32_t                Win = 0u;

    Tab[0] = RkgVidRga30SeqUp;      Count[0] = RKG_VID_RGA3_C0_UP_COUNT;
    Tab[1] = RkgVidRga30SeqDown;    Count[1] = RKG_VID_RGA3_C0_DOWN_COUNT;
    Tab[2] = RkgVidRga31SeqUp;      Count[2] = RKG_VID_RGA3_C1_UP_COUNT;
    Tab[3] = RkgVidRga31SeqUpFw;    Count[3] = RKG_VID_RGA3_C1_UP_FW_COUNT;
    Tab[4] = RkgVidRga31SeqDown;    Count[4] = RKG_VID_RGA3_C1_DOWN_COUNT;
    Tab[5] = RkgVidRga30SeqCruRst;  Count[5] = RKG_VID_RGA3_CRU_RST_STEPS;
    Tab[6] = RkgVidRga31SeqCruRst;  Count[6] = RKG_VID_RGA3_CRU_RST_STEPS;
    for (T = 0u; T < 7u; T++) {
      for (N = 0u; N < Count[T]; N++) {
        S = Tab[T][N].Space;
        if (S == RKG_VID_SP_RGA3_0 || S == RKG_VID_SP_RGA3_1) {
          Win++;
        }
      }
    }
    Check(Win == 0u,
          "the RGA3 power-on, power-off, firmware-on and CRU reset tables write PMU and CRU only; the window is "
          "read by the probe body after the access check");
  }
  // 单元 6 的探测用到的编号与探测表：寄存器组 9、一组 IOMMU 在窗口内 +0x480（组 0）、快照表 8 个寄存器（首项 PMU
  //    0x290、末项 SOFTRST_CON(45)）、序列名表一项（下电表在上电这一趟改称 jpgd-rollback）、两项判定在公共段上电之后
  //    的读数上通过（0xFC22、0x01B3 是同一组值）
  Check(RKG_VID_PROBE_UNIT_JPEGD == 6u,
        "probe unit 6 is rkjpegd (its GPU_VIDEO.Unit[] index is the same number)");
  Check(RKG_VID_SP_JPEGD == 9u && RKG_VID_JPGD_MMU_GROUP == 0u && RKG_VID_JPGD_MMU_BASE == 0x480u &&
        RkgVidMmuBankJpgd.Space == RKG_VID_SP_JPEGD && RkgVidMmuBankJpgd.Groups == 1u &&
        RkgVidMmuBankJpgd.ForceReset == 1u,
        "rkjpegd uses register space 9 with one iommu group at +0x480 (force reset before paging)");
  Check(RKG_VID_JPGD_SNAP_REGS == 8u && RkgVidJpgdSnapRegs[0].Space == RKG_VID_SP_PMU &&
        RkgVidJpgdSnapRegs[0].Off == RKG_VID_PMU_REPAIR &&
        RkgVidJpgdSnapRegs[RKG_VID_JPGD_SNAP_REGS - 1u].Space == RKG_VID_SP_CRU &&
        RkgVidJpgdSnapRegs[RKG_VID_JPGD_SNAP_REGS - 1u].Off == RKG_VID_JPGD_RST45,
        "the descriptor's snapshot table has the 8 T28 registers (repair first, SOFTRST_CON(45) last)");
  Check(RKG_VID_JPGD_SEQ_NAMES == 1u && RkgVidJpgdSeqNames[0].Steps == RkgVidJpgdSeqDown &&
        RkgVidJpgdSeqNames[0].Count == RKG_VID_JPGD_SEQ_DOWN_COUNT && RkgVidJpgdSeqNames[0].RollName != NULL &&
        strcmp(RkgVidJpgdSeqNames[0].RollName, "jpgd-rollback") == 0,
        "the descriptor's sequence-name table renames the power-off table to jpgd-rollback while powering on");
  {
    RKG_VID_JPGD_SNAP J;
    RKG_VID_CHK       C;

    memset(&J, 0, sizeof(J));
    J.Valid = 1u;
    J.Repair = 0xFFFF8203u;                  // PD_VDPU 已上电（bit9）
    J.Idle = 0x00000EFEu;                    // 总线已撤出空闲（bit8 为 0）
    J.Sel99 = 0x00000101u;                   // GPLL 1188 MHz ÷2 = 594 MHz
    J.Gate44 = 0x0000FC22u;                  // 公共段的两根与 rkjpegd 的两个父时钟都已打开
    J.Gate45 = 0x000001B3u;                  // rkjpegd 的两个门控已打开
    Check(RkgVidJpgdCanPowerOn(&J, &C) == 1u && RkgVidJpgdCanAccess(&J, &C) == 1u,
          "the descriptor's two judgments pass on the readings taken after the common segment is powered");
  }
  Check(RKGPU_VID_PROBE_STAGE_NONE == 0u && RKGPU_VID_PROBE_STAGE_PWRCHK == 1u &&
        RKGPU_VID_PROBE_STAGE_UP == 2u && RKGPU_VID_PROBE_STAGE_ACCCHK == 3u &&
        RKGPU_VID_PROBE_STAGE_READ == 4u && RKGPU_VID_PROBE_STAGE_DOWN == 5u &&
        RKGPU_VID_PROBE_STAGE_ROLLBACK == 6u && RKGPU_VID_PROBE_STAGE_RESET == 7u &&
        RKGPU_VID_PROBE_STAGE_MMU == 8u,
        "fail stages: 0 none, 1 power-on check, 2 up, 3 access check, 4 read, 5 down, 6 rollback, 7 reset, 8 iommu");
  Check(RKGPU_VID_PROBE_STAGE_AV1_PWRCHK == 9u && RKGPU_VID_PROBE_STAGE_AV1_UP == 10u &&
        RKGPU_VID_PROBE_STAGE_AV1_ACCCHK == 11u && RKGPU_VID_PROBE_STAGE_AV1_READ == 12u &&
        RKGPU_VID_PROBE_STAGE_AV1_DOWN == 13u && RKGPU_VID_PROBE_STAGE_AV1_ROLLBACK == 14u,
        "fail stages 9..14 are the unit-2 av1 stages: 9 power-on check, 10 up, 11 access check, 12 read, "
        "13 down, 14 rollback");
  Check(RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_PWRCHK == 26u && RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_UP == 27u &&
        RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_ROLLBACK == 28u && RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_DOWN == 29u &&
        RKGPU_VID_PROBE_STAGE_VDEC1_PWRCHK == 30u && RKGPU_VID_PROBE_STAGE_VDEC1_UP == 31u &&
        RKGPU_VID_PROBE_STAGE_VDEC1_ROLLBACK == 32u && RKGPU_VID_PROBE_STAGE_VDEC1_ACCCHK == 33u &&
        RKGPU_VID_PROBE_STAGE_VDEC1_RESET == 34u && RKGPU_VID_PROBE_STAGE_VDEC1_MMU == 35u &&
        RKGPU_VID_PROBE_STAGE_VDEC1_READ == 36u && RKGPU_VID_PROBE_STAGE_VDEC1_DOWN == 37u,
        "fail stages 26..37 are the unit-1 vdec1 stages: 26..29 the common segment (power-on check, up, "
        "rollback, down), 30 power-on check, 31 up, 32 rollback, 33 access check, 34 reset, 35 iommu, "
        "36 read, 37 down");
  Check(RKGPU_VID_PROBE_STAGE_JPGD_VDPU_PWRCHK == 51u && RKGPU_VID_PROBE_STAGE_JPGD_VDPU_UP == 52u &&
        RKGPU_VID_PROBE_STAGE_JPGD_VDPU_ROLLBACK == 53u && RKGPU_VID_PROBE_STAGE_JPGD_VDPU_DOWN == 54u &&
        RKGPU_VID_PROBE_STAGE_JPGD_PWRCHK == 55u && RKGPU_VID_PROBE_STAGE_JPGD_UP == 56u &&
        RKGPU_VID_PROBE_STAGE_JPGD_ROLLBACK == 57u && RKGPU_VID_PROBE_STAGE_JPGD_ACCCHK == 58u &&
        RKGPU_VID_PROBE_STAGE_JPGD_PATH == 59u && RKGPU_VID_PROBE_STAGE_JPGD_MMU == 60u &&
        RKGPU_VID_PROBE_STAGE_JPGD_DOWN == 61u,
        "fail stages 51..61 are the unit-6 rkjpegd stages: 51..54 the common segment (power-on check, up, "
        "rollback, down), 55 power-on check, 56 up, 57 rollback, 58 access check, 59 the 0x000 path check, "
        "60 iommu, 61 down");
  Check(RKGPU_VID_PROBE_STAGE_IEP2_VDPU_PWRCHK == 86u && RKGPU_VID_PROBE_STAGE_IEP2_VDPU_UP == 87u &&
        RKGPU_VID_PROBE_STAGE_IEP2_VDPU_ROLLBACK == 88u && RKGPU_VID_PROBE_STAGE_IEP2_VDPU_DOWN == 89u &&
        RKGPU_VID_PROBE_STAGE_IEP2_LOW_GET == 90u && RKGPU_VID_PROBE_STAGE_IEP2_LOW_PUT == 91u &&
        RKGPU_VID_PROBE_STAGE_IEP2_PWRCHK == 92u && RKGPU_VID_PROBE_STAGE_IEP2_UP == 93u &&
        RKGPU_VID_PROBE_STAGE_IEP2_ROLLBACK == 94u && RKGPU_VID_PROBE_STAGE_IEP2_ACCCHK == 95u &&
        RKGPU_VID_PROBE_STAGE_IEP2_PATH == 96u && RKGPU_VID_PROBE_STAGE_IEP2_MMU == 97u &&
        RKGPU_VID_PROBE_STAGE_IEP2_DOWN == 98u,
        "fail stages 86..98 are the unit-9 iep2 stages: 86..89 the common segment (power-on check, up, rollback, "
        "down), 90 and 91 the low-speed segment, 92 power-on check, 93 up, 94 rollback, 95 access check, 96 the "
        "0x054 path check, 97 iommu (force reset and paging; a soft-reset timeout is only recorded in SoftPolls/SoftOk "
        "and does not fail the probe), 98 down");

  // 4. 快照平铺顺序 = RKG_VID_SNAP 字段的声明顺序（PMU 9、选源 5、门控 3、复位 2、GPLL 4）
  Snap.Valid = 0x5A5A5A5Au;                          // Valid 不平铺：探测出参的行里没有它
  Snap.Req = 1u;  Snap.Ack = 2u;  Snap.Idle = 3u;
  Snap.Pwr = 4u;  Snap.Status = 5u;  Snap.MemPwr = 6u;
  Snap.Chain = 7u;  Snap.MemStatus = 8u;  Snap.Repair = 9u;
  Snap.Sel89 = 10u;  Snap.Sel90 = 11u;  Snap.Sel91 = 12u;  Snap.Sel98 = 13u;  Snap.Sel99 = 14u;
  Snap.Gate40 = 15u;  Snap.Gate44 = 16u;  Snap.Gate45 = 17u;
  Snap.Rst40 = 18u;  Snap.Rst44 = 19u;
  Snap.GpllCon0 = 20u;  Snap.GpllCon1 = 21u;  Snap.GpllCon2 = 22u;  Snap.ModeCon0 = 23u;
  RkgVidSnapFlatten(&Snap, Row);
  for (I = 0u; I < RKG_VID_SNAP_REGS; I++) {
    if (Row[I] != I + 1u) {
      break;
    }
  }
  Check(I == RKG_VID_SNAP_REGS,
        "flatten keeps the RKG_VID_SNAP declaration order (pmu 9, sel 5, gate 3, rst 2, gpll 4), no Valid field");

  // 4b. AV1 快照的平铺顺序 = RKG_VID_AV1_SNAP 字段的声明顺序（PMU 9、AV1 的 CRU 4、GPLL 4；Valid 不平铺）。
  //     出参 SnapAv1 的行内顺序就是它（单元 2 的探测填三行，单元 0 的探测保持全 0）
  {
    RKG_VID_AV1_SNAP ASnap;
    uint32_t ARow[RKG_VID_AV1_SNAP_REGS];

    memset(&ASnap, 0, sizeof(ASnap));
    ASnap.Valid = 0x5A5A5A5Au;                       // Valid 不平铺
    ASnap.Req = 1u;  ASnap.Ack = 2u;  ASnap.Idle = 3u;
    ASnap.Pwr = 4u;  ASnap.Status = 5u;  ASnap.MemPwr = 6u;
    ASnap.Chain = 7u;  ASnap.MemStatus = 8u;  ASnap.Repair = 9u;
    ASnap.Sel163 = 10u;  ASnap.Gate44 = 11u;  ASnap.Gate68 = 12u;  ASnap.Rst68 = 13u;
    ASnap.GpllCon0 = 14u;  ASnap.GpllCon1 = 15u;  ASnap.GpllCon2 = 16u;  ASnap.ModeCon0 = 17u;
    RkgVidAv1SnapFlatten(&ASnap, ARow);
    for (I = 0u; I < RKG_VID_AV1_SNAP_REGS; I++) {
      if (ARow[I] != I + 1u) {
        break;
      }
    }
    Check(I == RKG_VID_AV1_SNAP_REGS && RKG_VID_AV1_SNAP_REGS == 17u,
          "av1 flatten keeps the RKG_VID_AV1_SNAP declaration order (pmu 9, av1 cru 4, gpll 4), no Valid field");
  }

  // 4c. vdec1 快照的平铺顺序 = RKG_VID_VDEC1_SNAP 字段的声明顺序（PMU 9、vdec1 的 CRU 4、GPLL 4；Valid 不平铺）。
  //     出参 SnapVdec1 的行内顺序就是它（单元 1 的探测填三行，其余单元的探测全 0）
  {
    RKG_VID_VDEC1_SNAP DSnap;
    uint32_t           DRow[RKG_VID_VDEC1_SNAP_REGS];

    memset(&DSnap, 0, sizeof(DSnap));
    DSnap.Valid = 0x5A5A5A5Au;                       // Valid 不平铺
    DSnap.Req = 1u;  DSnap.Ack = 2u;  DSnap.Idle = 3u;
    DSnap.Pwr = 4u;  DSnap.Status = 5u;  DSnap.MemPwr = 6u;
    DSnap.Chain = 7u;  DSnap.MemStatus = 8u;  DSnap.Repair = 9u;
    DSnap.Sel93 = 10u;  DSnap.Sel94 = 11u;  DSnap.Gate41 = 12u;  DSnap.Rst41 = 13u;
    DSnap.GpllCon0 = 14u;  DSnap.GpllCon1 = 15u;  DSnap.GpllCon2 = 16u;  DSnap.ModeCon0 = 17u;
    RkgVidVdec1SnapFlatten(&DSnap, DRow);
    for (I = 0u; I < RKG_VID_VDEC1_SNAP_REGS; I++) {
      if (DRow[I] != I + 1u) {
        break;
      }
    }
    Check(I == RKG_VID_VDEC1_SNAP_REGS && RKG_VID_VDEC1_SNAP_REGS == 17u,
          "vdec1 flatten keeps the RKG_VID_VDEC1_SNAP declaration order (pmu 9, vdec1 cru 4, gpll 4), no Valid field");
  }

  // 5. 模式 1 只读探测的 11 个寄存器（docs\video\iommu\rk-iommu\README.md 的"只读探测"表）：窗口内偏移对照表上
  //    的物理地址（窗口基址 0xFDC38000；产品号 0xFDC38100，两组 IOMMU 从 0xFDC38700 与 0xFDC38740 起）。
  //    每组内五个寄存器的偏移不均匀，逐个核对
  Check(RKG_VID_PROBE_READ_COUNT == 11u,
        "mode 1 reads 11 registers (vdec0 product id + 2 IOMMU groups x dte/status/pfa/int/gating)");
  Check(RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID] == 0x100u,
        "vdec0 product id is window offset 0x100 (physical 0xFDC38100)");
  Check(RkgVidProbeReadOff[1] == 0x700u && RkgVidProbeReadOff[2] == 0x704u && RkgVidProbeReadOff[3] == 0x70Cu &&
        RkgVidProbeReadOff[4] == 0x720u && RkgVidProbeReadOff[5] == 0x724u,
        "IOMMU group 0 window offsets: dte 0x700, status 0x704, pfa 0x70c, int 0x720, gating 0x724");
  Check(RkgVidProbeReadOff[6] == 0x740u && RkgVidProbeReadOff[7] == 0x744u && RkgVidProbeReadOff[8] == 0x74Cu &&
        RkgVidProbeReadOff[9] == 0x760u && RkgVidProbeReadOff[10] == 0x764u,
        "IOMMU group 1 window offsets: dte 0x740, status 0x744, pfa 0x74c, int 0x760, gating 0x764");

  // 6. 读数判定 RkgVidProbeReadsOk（rk-iommu/README.md 的判据）：只看产品号与两组 STATUS，其余八个寄存器不判
  //    （复位后的期望值没有资料）。判为无效的取值按 0 与 0xFFFFFFFF 两个边界输入；设想的有效读数：产品号高
  //    16 位是产品号（VDPU381 的取值未查到），STATUS 取分页已打开、空闲、重放缓冲为空（bit0、3、4）
  for (I = 0u; I < RKG_VID_PROBE_READ_COUNT; I++) {
    Prb[I] = 0u;
  }
  Check(RkgVidProbeReadsOk(Prb, &Chk) == 0u && Chk.Item == 1u && Chk.Space == RKG_VID_SP_VDEC0 &&
        Chk.Off == 0x100u && Chk.Val == 0u,
        "all-zero readings fail at item 1 (product id 0 invalid), vdec0 offset 0x100");
  for (I = 0u; I < RKG_VID_PROBE_READ_COUNT; I++) {
    Prb[I] = 0xFFFFFFFFu;
  }
  Check(RkgVidProbeReadsOk(Prb, &Chk) == 0u && Chk.Item == 1u && Chk.Space == RKG_VID_SP_VDEC0 &&
        Chk.Off == 0x100u && Chk.Val == 0xFFFFFFFFu,
        "all-one readings fail at item 1 (product id 0xffffffff invalid)");
  for (I = 0u; I < RKG_VID_PROBE_READ_COUNT; I++) {
    Prb[I] = 0u;
  }
  Prb[RKG_VID_PROBE_READ_HWID] = 0x38100001u;
  Prb[RKG_VID_PROBE_READ_ST0] = 0x00000019u;
  Prb[RKG_VID_PROBE_READ_ST1] = 0x00000019u;
  Check(RkgVidProbeReadsOk(Prb, &Chk) == 1u,
        "synthetic readings pass (product id not 0/0xffffffff, both STATUS not 0xffffffff)");
  Bad = 0u;
  for (I = 0u; I < RKG_VID_PROBE_READ_COUNT; I++) {
    if (I == RKG_VID_PROBE_READ_HWID || I == RKG_VID_PROBE_READ_ST0 || I == RKG_VID_PROBE_READ_ST1) {
      continue;                          // 判据涉及的三个寄存器已在上面的用例里
    }
    Prb[I] = 0xFFFFFFFFu;                // 其余八个寄存器取两个边界值都不影响判定
    if (RkgVidProbeReadsOk(Prb, &Chk) != 1u) {
      Bad = 1u;
    }
    Prb[I] = 0u;
  }
  Check(Bad == 0u,
        "the 8 non-judged registers (dte/pfa/int/gating x 2) at 0xffffffff do not affect the verdict");
  Prb[RKG_VID_PROBE_READ_ST0] = 0xFFFFFFFFu;
  Check(RkgVidProbeReadsOk(Prb, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_VDEC0 &&
        Chk.Off == 0x704u && Chk.Val == 0xFFFFFFFFu,
        "group 0 STATUS 0xffffffff fails at item 2, vdec0 offset 0x704");
  Prb[RKG_VID_PROBE_READ_ST0] = 0x00000019u;
  Prb[RKG_VID_PROBE_READ_ST1] = 0xFFFFFFFFu;
  Check(RkgVidProbeReadsOk(Prb, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_VDEC0 &&
        Chk.Off == 0x744u && Chk.Val == 0xFFFFFFFFu,
        "group 1 STATUS 0xffffffff fails at item 3, vdec0 offset 0x744");

  // 6b. 单元 2 模式 1 只读探测的 5 个寄存器（video_av1_calc.h 的 RkgVidAv1ProbeReadOff）：swreg0、swreg1 在
  //     解码器窗口（基址 0xFDC70000）内偏移 0x000、0x004，VSI 的三个在 IOMMU 窗口（基址 0xFDCA0000）内偏移
  //     0x384、0x388、0x380；只读 Linux 在同一状态下读过的寄存器（厂商探测读 swreg0，ISR 读 swreg1 与 VSI 的
  //     0x384、0x380，打开分页之前读 0x388）
  Check(RKG_VID_AV1_PROBE_READ_COUNT == 5u && RKG_VID_SP_AV1DEC == 4u && RKG_VID_SP_VSI == 3u,
        "unit 2 mode 1 reads 5 registers; space 3 is the vsi window, 4 is the av1 decoder window");
  Check(RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Win == RKG_VID_SP_AV1DEC &&
        RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off == 0x000u &&
        RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_SW1].Win == RKG_VID_SP_AV1DEC &&
        RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_SW1].Off == 0x004u,
        "swreg0/swreg1 are decoder window offsets 0x000/0x004 (vendor probe reads swreg0, the ISR reads swreg1)");
  Check(RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_INT].Win == RKG_VID_SP_VSI &&
        RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_INT].Off == 0x384u &&
        RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_CTRL].Win == RKG_VID_SP_VSI &&
        RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_CTRL].Off == 0x388u &&
        RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_PFA].Win == RKG_VID_SP_VSI &&
        RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_PFA].Off == 0x380u,
        "vsi reads are offsets 0x384 (int status), 0x388 (paging ctrl) and 0x380 (fault iova)");

  // 6c. 单元 2 读数的判定 RkgVidAv1ProbeReadsOk（判据：swreg0 不为 0 与 0xFFFFFFFF，VSI 0x388 与 0x384 不为
  //     0xFFFFFFFF；swreg1 与 VSI 0x380 不判）。AV1 还没有在开发板上过电，四个被读的寄存器各按 0、任意非零与
  //     0xFFFFFFFF 三类输入（真实输入；板上读数取得后在 testing.md 回填）
  {
    uint32_t Av1Prb[RKG_VID_AV1_PROBE_READ_COUNT];
    uint32_t V;

    for (I = 0u; I < RKG_VID_AV1_PROBE_READ_COUNT; I++) {
      Av1Prb[I] = 0u;
    }
    Check(RkgVidAv1ProbeReadsOk(Av1Prb, &Chk) == 0u && Chk.Item == 1u && Chk.Space == RKG_VID_SP_AV1DEC &&
          Chk.Off == 0x000u && Chk.Val == 0u,
          "all-zero readings fail at item 1 (swreg0 0 invalid), av1 decoder offset 0x000");
    for (I = 0u; I < RKG_VID_AV1_PROBE_READ_COUNT; I++) {
      Av1Prb[I] = 0xFFFFFFFFu;
    }
    Check(RkgVidAv1ProbeReadsOk(Av1Prb, &Chk) == 0u && Chk.Item == 1u && Chk.Space == RKG_VID_SP_AV1DEC &&
          Chk.Off == 0x000u && Chk.Val == 0xFFFFFFFFu,
          "all-one readings fail at item 1 (swreg0 0xffffffff invalid)");
    for (I = 0u; I < RKG_VID_AV1_PROBE_READ_COUNT; I++) {
      Av1Prb[I] = 0u;
    }
    Av1Prb[RKG_VID_AV1_PROBE_READ_HWID] = 0x98180001u;    // 设想的 swreg0：高 16 位是 VDPU981 的产品号占位
    Av1Prb[RKG_VID_AV1_PROBE_READ_SW1] = 0x00000100u;     // swreg1 的原始中断位（设想值，不判）
    Check(RkgVidAv1ProbeReadsOk(Av1Prb, &Chk) == 1u,
          "synthetic readings pass (swreg0 not 0/0xffffffff, vsi ctrl and int not 0xffffffff)");
    Av1Prb[RKG_VID_AV1_PROBE_READ_SW1] = 0xFFFFFFFFu;     // swreg1 不判：两个边界值都不影响判定
    Check(RkgVidAv1ProbeReadsOk(Av1Prb, &Chk) == 1u,
          "swreg1 at 0xffffffff does not affect the verdict (it is logged, not judged)");
    Av1Prb[RKG_VID_AV1_PROBE_READ_SW1] = 0u;
    for (V = 0u; V < 2u; V++) {
      Av1Prb[RKG_VID_AV1_PROBE_READ_PFA] = (V == 0u) ? 0u : 0xFFFFFFFFu;   // VSI 0x380 同样不判
      Check(RkgVidAv1ProbeReadsOk(Av1Prb, &Chk) == 1u,
            "vsi 0x380 (fault iova) at 0x%08x does not affect the verdict", (V == 0u) ? 0u : 0xFFFFFFFFu);
    }
    Av1Prb[RKG_VID_AV1_PROBE_READ_PFA] = 0u;
    Av1Prb[RKG_VID_AV1_PROBE_READ_CTRL] = 0xFFFFFFFFu;
    Check(RkgVidAv1ProbeReadsOk(Av1Prb, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_VSI &&
          Chk.Off == 0x388u && Chk.Val == 0xFFFFFFFFu,
          "vsi ctrl 0xffffffff fails at item 2, vsi offset 0x388");
    Av1Prb[RKG_VID_AV1_PROBE_READ_CTRL] = 0u;
    Av1Prb[RKG_VID_AV1_PROBE_READ_INT] = 0xFFFFFFFFu;
    Check(RkgVidAv1ProbeReadsOk(Av1Prb, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_VSI &&
          Chk.Off == 0x384u && Chk.Val == 0xFFFFFFFFu,
          "vsi int status 0xffffffff fails at item 3, vsi offset 0x384");
    Av1Prb[RKG_VID_AV1_PROBE_READ_INT] = 0u;
    Av1Prb[RKG_VID_AV1_PROBE_READ_CTRL] = 0x00000001u;    // 分页已打开的读数（设想值）也有效
    Check(RkgVidAv1ProbeReadsOk(Av1Prb, &Chk) == 1u,
          "vsi ctrl with paging on (bit0) passes the verdict");
  }

  // 6d. 读数进出参的映射 RkgVidAv1ProbeFillOut：HwId ← swreg0，Mmu[0][0..2] ← VSI 的 0x388、0x384、0x380，
  //     其余 7 个字写 0（rk3588gpu_wddm.h 的布局）
  {
    uint32_t Av1Prb[RKG_VID_AV1_PROBE_READ_COUNT];
    uint32_t HwId = 0xDEADBEEFu;
    uint32_t Mmu[10];
    uint32_t K;

    for (I = 0u; I < RKG_VID_AV1_PROBE_READ_COUNT; I++) {
      Av1Prb[I] = 0x0100u + I;                           // 每个读数不同的值，映射错了会在这里点名
    }
    RkgVidAv1ProbeFillOut(Av1Prb, &HwId, Mmu);
    Check(HwId == Av1Prb[RKG_VID_AV1_PROBE_READ_HWID],
          "fill-out puts swreg0 in HwId");
    Check(Mmu[0] == Av1Prb[RKG_VID_AV1_PROBE_READ_CTRL] && Mmu[1] == Av1Prb[RKG_VID_AV1_PROBE_READ_INT] &&
          Mmu[2] == Av1Prb[RKG_VID_AV1_PROBE_READ_PFA],
          "fill-out puts vsi 0x388/0x384/0x380 in Mmu[0][0..2]");
    for (K = 3u; K < 10u; K++) {
      if (Mmu[K] != 0u) {
        break;
      }
    }
    Check(K == 10u,
          "fill-out zeroes Mmu[0][3..4] and the whole Mmu[1] row (7 words)");
  }

  // 6e. 单元 2 收下的模式 RkgVidAv1ProbeModeOk：0、1 与 2 通过（模式 2 执行 AV1 的复位与 VSI 分页的关闭再打开，
  //     随复位入口接入）；3 与 0xFFFFFFFF 按入口校验同一规则拒绝
  Check(RkgVidAv1ProbeModeOk(RKG_VID_PROBE_MODE_OFF) == 1u && RkgVidAv1ProbeModeOk(RKG_VID_PROBE_MODE_READ) == 1u &&
        RkgVidAv1ProbeModeOk(RKG_VID_PROBE_MODE_RESET) == 1u,
        "unit 2 accepts modes 0, 1 and 2 (mode 2 runs the av1 reset and the vsi paging close/reopen)");
  Check(RkgVidAv1ProbeModeOk(3u) == 0u && RkgVidAv1ProbeModeOk(0xFFFFFFFFu) == 0u,
        "unit 2 refuses 3 and 0xffffffff like the entry check");

  // 7. 入口的入参判定 RkgVidProbeInOk（video_calc.h；video_hw.c 的 RkgVidProbe 用同一份）。输入是开发板实测的两条
  //    请求的 8 字节：模式 0 为 `00000000 00000000`、模式 1 为 `00000000 01000000`，单元号在偏移 0、模式在偏移 4，
  //    两条的单元号都是 0，都必须通过。请求放在 Escape 缓冲偏移 32 起（RKGPU_ESC_ARGS_OFFSET），出参也写在同一
  //    位置：判定必须在写出参之前取走入参。最后一个用例按先清出参、把 Version 写 1 的顺序再判，复现板上
  //    的 "unit 1" 拒绝——Version 压在入参的单元号上，读出来就是 1。
  {
    struct {
      rkgpu_esc_hdr              Hdr;      // 32 字节信封；判定只看参数区，这里只用来对齐缓冲
      rkgpu_esc_video_probe_out  Out;      // 偏移 32 起：入参与出参共用这块内存
    } Buf;
    static const uint8_t kBoardReq[2][8] = {
      { 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u },   // 开发板实测：模式 0
      { 0x00u, 0x00u, 0x00u, 0x00u, 0x01u, 0x00u, 0x00u, 0x00u },   // 开发板实测：模式 1
    };
    rkgpu_esc_video_probe_in In;
    uint32_t Why = 0xFFFFFFFFu;
    uint32_t Val = 0xFFFFFFFFu;
    uint32_t K;
    uint32_t Mismatch = 0u;

    for (K = 0u; K < 2u; K++) {
      memset(&Buf, 0, sizeof(Buf));
      memcpy(&Buf.Out, kBoardReq[K], sizeof(kBoardReq[K]));
      memcpy(&In, &Buf.Out, sizeof(In));                 // 探测入口的第一件事：拷走入参
      memset(&Buf.Out, 0, sizeof(Buf.Out));              // 清出参
      Buf.Out.Version = 1u;
      if (RkgVidProbeInOk(&In, &Why, &Val) != 1u || Why != 0u || Val != 0u) {
        Mismatch = 1u;
      }
    }
    Check(Mismatch == 0u,
          "board requests (unit 0, mode 0 / mode 1) pass the entry check when the input is taken before the "
          "output is written");
    Check(In.unit == 0u && In.mode == 1u,
          "the snapshot keeps mode 1 of the board request after the output area was cleared and Version was written");

    // 对照顺序：先清出参并写 Version，再对缓冲当入参判定——板上那一行就是这么来的。Version 压在入参的
    //   单元号上，读出来就是版本号那个"单元号"；探测单元号 1～9 已收（vdec1、VDPU121、rkjpegd、VEPU121、RGA3 与
    //   IEP2），回放用单元 10 当那个读错的取值
    memset(&Buf, 0, sizeof(Buf));
    memcpy(&Buf.Out, kBoardReq[1], sizeof(kBoardReq[1]));
    memset(&Buf.Out, 0, sizeof(Buf.Out));
    Buf.Out.Version = 10u;
    Check(RkgVidProbeInOk((const rkgpu_esc_video_probe_in *)&Buf.Out, &Why, &Val) == 0u &&
          Why == RKG_VID_PROBE_REF_UNIT && Val == 10u,
          "reading the input after the output was written processes the request as unit = the version number "
          "(refused here at 10; the board's old line came from version 1 overwriting the unit field)");
    Buf.Out.Version = 1u;
    Check(RkgVidProbeInOk((const rkgpu_esc_video_probe_in *)&Buf.Out, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "the same stale read with version 1 over the unit field now passes (probe unit 1 is vdec1)");

    // 拒绝的取值：每种原因都带出收到的值（拒绝日志要写原因与取值）
    In.unit = 0xFFFFFFFFu;  In.mode = 1u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 0u && Why == RKG_VID_PROBE_REF_UNIT && Val == 0xFFFFFFFFu,
          "unit 0xffffffff (unspecified) is refused with the received value");
    In.unit = 0u;  In.mode = 2u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "mode 2 (reset, then the IOMMU paging on and off) passes the entry check");
    In.unit = RKG_VID_PROBE_UNIT_VDEC1;  In.mode = 0u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "unit 1 mode 0 (vdec1 power only, no window access) passes the entry check");
    In.unit = RKG_VID_PROBE_UNIT_VDEC1;  In.mode = 1u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "unit 1 mode 1 (vdec1 read only) passes the entry check");
    In.unit = RKG_VID_PROBE_UNIT_VDEC1;  In.mode = 2u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "unit 1 mode 2 (vdec1 soft reset and iommu paging) passes the entry check");
    In.unit = RKG_VID_PROBE_UNIT_AV1;  In.mode = 0u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "unit 2 (av1 and its vsi iommu) passes the entry check like unit 0");
    In.unit = RKG_VID_PROBE_UNIT_AV1;  In.mode = 2u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "unit 2 mode 2 passes the entry check (the av1 probe body refuses it until the av1 reset lands)");
    In.unit = RKG_VID_PROBE_UNIT_VENC0;  In.mode = 0u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "unit 3 (encoder core 0) passes the entry check; the encoder probe body runs it");
    In.unit = RKG_VID_PROBE_UNIT_VENC1;  In.mode = 1u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "unit 4 (encoder core 1, powered through core 0) passes the entry check");
    In.unit = RKG_VID_PROBE_UNIT_VDPU121;  In.mode = 0u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "unit 5 (vdp121, the old-format decoder) passes the entry check; its probe body runs it");
    In.unit = RKG_VID_PROBE_UNIT_JPEGD;  In.mode = 0u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "unit 6 (rkjpegd, the jpeg decoder) passes the entry check; its probe body runs it");
    In.unit = RKG_VID_PROBE_UNIT_JPEGD;  In.mode = 2u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
          "unit 6 mode 2 (path check, force reset and one iommu group) passes the entry check");
    In.unit = RKG_VID_PROBE_UNIT_JPEGE;  In.mode = 0u;
    for (K = 0u; K < 3u; K++) {
      In.mode = K;
      Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
            "unit 7 (VEPU121 four cores, one probe reads the cores VideoJpegeCores selects) mode %u passes the "
            "entry check", K);
    }
    In.unit = RKG_VID_PROBE_UNIT_RGA3;  In.mode = 0u;
    for (K = 0u; K < 3u; K++) {
      In.mode = K;
      Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
            "unit 8 (RGA3 two cores, one probe reads the cores VideoRgaCores selects) mode %u passes the entry "
            "check", K);
    }
    In.unit = RKG_VID_PROBE_UNIT_IEP2;  In.mode = 0u;
    for (K = 0u; K < 3u; K++) {
      In.mode = K;
      Check(RkgVidProbeInOk(&In, &Why, &Val) == 1u && Why == 0u && Val == 0u,
            "unit 9 (iep2, one unit with one iommu group) mode %u passes the entry check", K);
    }
    In.unit = 10u;  In.mode = 0u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 0u && Why == RKG_VID_PROBE_REF_UNIT && Val == 10u,
          "unit 10 is refused with the received value (the accepted units are 0, 1, 2, 3, 4, 5, 6, 7, 8 and 9)");
    In.unit = 0u;  In.mode = 3u;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 0u && Why == RKG_VID_PROBE_REF_MODE && Val == 3u,
          "mode 3 is refused with the received value (the three modes are 0, 1 and 2)");
    In.unit = 0u;  In.mode = 0xFFFFFFFFu;
    Check(RkgVidProbeInOk(&In, &Why, &Val) == 0u && Why == RKG_VID_PROBE_REF_MODE && Val == 0xFFFFFFFFu,
          "mode 0xffffffff (unspecified) is refused with the received value");
  }

  TestVidJpegeProbeReclaim();
  TestVidRga3ProbeBody();
  TestVidIep2ProbeBody();
}

// =====================================================================================================================
// VID-PLAT-DIAG state（Escape 0xE08 VIDEO_STATE 的出参布局）：版本 2 在 64 字节的 vdec0 段之后追加 AV1 段
//   （引擎 1 / 节点 2），版本 3 在 104 字节之后追加编码段（引擎 2 / 编码核 0），版本 4 在 144 字节之后追加在途作业段
//   （每个引擎的节点序与在途作业数的最大值），版本 5 在 168 字节之后追加 VDPU121 段与 rkjpegd 段（各 12 个字段），
//   版本 6 在 264 字节之后追加 vdec1 段、编码核 1 段（各 12 个字段）与节点 1、编码节点的四项两核调度计数，
//   版本 8 在 1048 字节（版本 7 的运行时电源段之后）追加 VEPU121（JPEG 编码）四个核的四段（各 12 个字段，
//   段号按核号、不按节点序），版本 9 在 1240 字节（版本 8 之后）追加 RGA3（二维加速）两核的两段（各 12 个字段，
//   段号按核号）与 "RGA3" 节点的四项两核调度计数，已有字段的偏移逐个不变。
//   gpudiag 按这些偏移解码；旧驱动（版本 1 的 64 字节、版本 2 的 104 字节、版本 3 的 144 字节、版本 4 的 168 字节、
//   版本 5 的 264 字节、版本 6 的 392 字节、版本 7 的 1048 字节、版本 8 的 1240 字节、版本 9 的 1352 字节）只解到自己
//   的段，后面的段写 not reported 或不打行；VDPU121 段在 LegNode 非 0 时在 video_jobs_inflight 行的末尾加 vdpu121 一项，计数全 0
//   也加，LegNode 为 0 时不加；VEPU121 四段在 Jpe<n>Node 非 0 时同一行的末尾加 vepu121-<n> 一项，Jpe<n>Node 为 0
//   时不加；RGA3 两段在 Rg<n>Node 非 0 时同一行的末尾加 rga3-<n> 一项，Rg<n>Node 为 0 时不加，Rg1Node 非 0 时
//   video_mcore 一行另加 rga3 node 一段；IEP2 段在 IepNode 非 0 时同一行的末尾在 rga3 两项之后加 iep2 一项，
//   IepNode 为 0 时不加。出参容量只够版本 3、4、5、6、7、8、9 时驱动回版本 3、4、5、6、7、8、9（共享头
//   RkgpuVidStateOutBytes，逐档核）；
//   在途作业数的最大值按 video_calc.h 的 RkgVidInflightMaxNext 更新（核一串入队深度与负深度）。
//   VDPU121 段、VEPU121 四段与 RGA3 两段由驱动的 RkgEscVideoState 按各自引擎的现有计数填写（主机单测不含
//   GPU_DEVICE，填写本身由验收的代码核对）：这一节核没有运行过时整段全为 0 的口径，与 Jpe<n>Node、Rg<n>Node 的
//   来源——节点表按引擎号取的节点序（RkgVidJobNodeOfEngine，核 n 上电时是排在前面的视频节点之后的节点序）。
//   编码段的换算是共享头的纯函数（驱动的 RkgEscVideoState 与这里走同一份）：这一节核"编码没有运行过
//   时整段为 0"、单值计数原样搬、按原因的合计按 64 位求和再饱和到 32 位，以及最近一次 0x02C 读数（0、0xFFFFFFFF、
//   单错误位、只有 bit2 没有 bit0）的原样搬。
//   虚拟机进程的调用方只收到头五项（Size、Version、Nodes、VideoEnable、Running）：清零是共享头的纯函数
//   RkgpuVidStateGuestScrub，驱动填完全部字段之后调它。这一节按 1400、264、144 三种长度核"前 20 字节不动、
//   [20, Bytes) 全为 0、Bytes 之后不动"，并输入一份 gpudiag state 的实际出参核来宾拿不到任何计数（LegNode 也是 0）。
// =====================================================================================================================

// 码表里 0xE08 一行的最小出参（RKGPU_ESC_ATTR_LIST 展开；找不到回 0）
static uint32_t
HtVidStateOutMin (void)
{
  struct HtEscOut { uint32_t Code; uint32_t Out; };
  static const struct HtEscOut Rows[] = {
#define HT_ESC_OUT_ROW(name, code, flags, in_size, out_min) { (code), (uint32_t)(out_min) },
    RKGPU_ESC_ATTR_LIST(HT_ESC_OUT_ROW)
#undef HT_ESC_OUT_ROW
  };
  uint32_t I;

  for (I = 0u; I < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); I++) {
    if (Rows[I].Code == RKGPU_ESC_VIDEO_STATE) {
      return Rows[I].Out;
    }
  }
  return 0u;
}

void
TestVidState (void)
{
  // 最近一次 0x02C 读数按原值搬进 EncLast（不平移、不按位名改写）：0、全 1、单个错误位（bit4 码流溢出、bit6
  //   写总线错、bit8 看门狗）、只有 bit2（安全清除完成）没有 bit0（完成）
  static const uint32_t kEncLast[] = { 0u, 0xFFFFFFFFu, 0x00000010u, 0x00000040u, 0x00000100u, 0x00000004u };
  rkgpu_video_state     Out;
  RKG_VID_STATE_ENC_CNT Cnt;
  uint32_t              K;
  uint32_t              Wrap;
  uint32_t              Same;

  Section("VID-PLAT-DIAG state");

  Check(RKGPU_ESC_VIDEO_STATE == 0xE08u, "escape code VIDEO_STATE = 0xE08, WDDM segment (public, read-only)");
  Check(RKGPU_VIDEO_STATE_VERSION == 10u && RKGPU_VIDEO_STATE_VERSION_9 == 9u && RKGPU_VIDEO_STATE_VERSION_8 == 8u &&
        RKGPU_VIDEO_STATE_VERSION_7 == 7u &&
        RKGPU_VIDEO_STATE_VERSION_6 == 6u && RKGPU_VIDEO_STATE_VERSION_5 == 5u && RKGPU_VIDEO_STATE_VERSION_4 == 4u &&
        RKGPU_VIDEO_STATE_VERSION_3 == 3u,
        "version is 10 (version 1 is the 64-byte layout without the AV1 segment, version 2 is 104 bytes "
        "without the encoding segment, version 3 is 144 bytes without the in-flight segment, version 4 is 168 bytes "
        "without the VDPU121 and rkjpegd segments, version 5 is 264 bytes without the two second-engine and "
        "two node segments, version 6 is 392 bytes without the runtime power segment, version 7 is 1048 bytes "
        "without the four VEPU121 segments, version 8 is 1240 bytes without the two RGA3 core segments and "
        "the RGA3 node segment, version 9 is 1352 bytes without the IEP2 segment)");
  Check(sizeof(rkgpu_video_state) == 1400u && RKGPU_VIDEO_STATE_SIZE_V10 == 1400u &&
        RKGPU_VIDEO_STATE_SIZE_V9 == 1352u &&
        RKGPU_VIDEO_STATE_SIZE_V8 == 1240u && RKGPU_VIDEO_STATE_SIZE_V7 == 1048u,
        "rkgpu_video_state is 1400 bytes (64-byte vdec0 segment + 40-byte AV1 segment + 40-byte encoding segment + "
        "24-byte in-flight segment + two 48-byte segments for VDPU121 and rkjpegd + two 48-byte second-engine "
        "segments + two 16-byte node segments + 4 runtime power fields + 16 segments of 40 bytes + four 48-byte "
        "VEPU121 segments + two 48-byte RGA3 core segments + one 16-byte RGA3 node segment + one 48-byte IEP2 "
        "segment)");
  Check(RKGPU_VIDEO_STATE_SIZE_V1 == 64u && RKGPU_VIDEO_STATE_SIZE_V2 == 104u && RKGPU_VIDEO_STATE_SIZE_V3 == 144u &&
        RKGPU_VIDEO_STATE_SIZE_V4 == 168u && RKGPU_VIDEO_STATE_SIZE_V5 == 264u && RKGPU_VIDEO_STATE_SIZE_V6 == 392u &&
        RKGPU_VIDEO_STATE_SIZE_V7 == 1048u && RKGPU_VIDEO_STATE_SIZE_V8 == 1240u && RKGPU_VIDEO_STATE_SIZE_V9 == 1352u,
        "the old readers' lengths are the prefixes of the new struct: version 1 is 64 bytes, version 2 is 104, "
        "version 3 is 144, version 4 is 168, version 5 is 264, version 6 is 392, version 7 is 1048, "
        "version 8 is 1240, version 9 is 1352");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Size) == 0u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Version) == 4u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Nodes) == 8u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, VideoEnable) == 12u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Running) == 16u,
        "header: Size 0, Version 4, Nodes 8, VideoEnable 12, Running 16 (unchanged from version 1)");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Submit) == 20u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ok) == 24u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Start) == 28u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Done) == 32u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Fail) == 36u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Timeout) == 40u,
        "vdec0 counters: Submit 20, Ok 24, Start 28, Done 32, Fail 36, Timeout 40 (unchanged)");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Reject) == 44u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Nostart) == 48u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Queued) == 52u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Preempt) == 56u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Last) == 60u,
        "vdec0 tail: Reject 44, Nostart 48, Queued 52, Preempt 56, Last 60 (unchanged)");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Submit) == 64u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Ok) == 68u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Start) == 72u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Done) == 76u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Fail) == 80u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Timeout) == 84u,
        "AV1 counters: Av1Submit 64, Av1Ok 68, Av1Start 72, Av1Done 76, Av1Fail 80, Av1Timeout 84");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Reset) == 88u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Reject) == 92u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Fault) == 96u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Last) == 100u,
        "AV1 tail: Av1Reset 88, Av1Reject 92, Av1Fault 96, Av1Last 100");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Last) + sizeof(((rkgpu_video_state *)0)->Av1Last) ==
        RKGPU_VIDEO_STATE_SIZE_V2,
        "Av1Last is one uint32 and ends the version 2 prefix at %u", (unsigned)RKGPU_VIDEO_STATE_SIZE_V2);
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, EncSubmit) == 104u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncOk) == 108u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncStart) == 112u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncDone) == 116u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncFail) == 120u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncTimeout) == 124u,
        "encoding counters: EncSubmit 104, EncOk 108, EncStart 112, EncDone 116, EncFail 120, EncTimeout 124");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, EncReset) == 128u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncReject) == 132u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncFault) == 136u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncLast) == 140u,
        "encoding tail: EncReset 128, EncReject 132, EncFault 136, EncLast 140");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, EncLast) + sizeof(((rkgpu_video_state *)0)->EncLast) ==
        RKGPU_VIDEO_STATE_SIZE_V3,
        "EncLast is one uint32 and ends the version 3 prefix at %u", (unsigned)RKGPU_VIDEO_STATE_SIZE_V3);
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, VdecNode) == 144u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, VdecInflightMax) == 148u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Node) == 152u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Av1InflightMax) == 156u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncNode) == 160u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncInflightMax) == 164u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncInflightMax) + 4u == RKGPU_VIDEO_STATE_SIZE_V4 &&
        RKGPU_VIDEO_STATE_SIZE_V4 == 168u,
        "in-flight segment: VdecNode 144, VdecInflightMax 148, Av1Node 152, Av1InflightMax 156, EncNode 160, "
        "EncInflightMax 164, the version 4 prefix ends at 168");
  // 版本 5 的两段：偏移取自参考脚本 vl_core_ref.py 的输出（起点版本 4 = 168 字节）
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, LegSubmit) == 168u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, LegOk) == 172u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, LegStart) == 176u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, LegDone) == 180u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, LegFail) == 184u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, LegTimeout) == 188u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, LegReset) == 192u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, LegReject) == 196u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, LegFault) == 200u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, LegLast) == 204u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, LegNode) == 208u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, LegInflightMax) == 212u,
        "VDPU121 segment: LegSubmit 168, LegOk 172, LegStart 176, LegDone 180, LegFail 184, LegTimeout 188, "
        "LegReset 192, LegReject 196, LegFault 200, LegLast 204, LegNode 208, LegInflightMax 212");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, JpgSubmit) == 216u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgOk) == 220u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgStart) == 224u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgDone) == 228u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgFail) == 232u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgTimeout) == 236u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgReset) == 240u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgReject) == 244u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgFault) == 248u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgLast) == 252u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgNode) == 256u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgInflightMax) == 260u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, JpgInflightMax) + 4u == RKGPU_VIDEO_STATE_SIZE_V5 &&
        RKGPU_VIDEO_STATE_SIZE_V5 == 264u,
        "rkjpegd segment: JpgSubmit 216, JpgOk 220, JpgStart 224, JpgDone 228, JpgFail 232, JpgTimeout 236, "
        "JpgReset 240, JpgReject 244, JpgFault 248, JpgLast 252, JpgNode 256, JpgInflightMax 260, the version 5 "
        "prefix ends at 264");
  // 版本 6 的四个段：偏移取自参考脚本 mc_sched_ref.py 的输出（起点版本 5 = 264 字节）
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Submit) == 264u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Ok) == 268u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Start) == 272u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Done) == 276u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Fail) == 280u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Timeout) == 284u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Reset) == 288u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Reject) == 292u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Fault) == 296u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Last) == 300u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Node) == 304u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1InflightMax) == 308u,
        "vdec1 segment: Vd1Submit 264, Vd1Ok 268, Vd1Start 272, Vd1Done 276, Vd1Fail 280, Vd1Timeout 284, "
        "Vd1Reset 288, Vd1Reject 292, Vd1Fault 296, Vd1Last 300, Vd1Node 304, Vd1InflightMax 308");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Submit) == 312u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Ok) == 316u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Start) == 320u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Done) == 324u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Fail) == 328u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Timeout) == 332u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Reset) == 336u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Reject) == 340u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Fault) == 344u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Last) == 348u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Node) == 352u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1InflightMax) == 356u,
        "encoder core 1 segment: Ve1Submit 312, Ve1Ok 316, Ve1Start 320, Ve1Done 324, Ve1Fail 328, Ve1Timeout 332, "
        "Ve1Reset 336, Ve1Reject 340, Ve1Fault 344, Ve1Last 348, Ve1Node 352, Ve1InflightMax 356");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, DecMcNodeInflightMax) == 360u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, DecMcPairStart) == 364u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, DecMcOrderHeld) == 368u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, DecMcOrderHeldMax) == 372u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncMcNodeInflightMax) == 376u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncMcPairStart) == 380u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncMcOrderHeld) == 384u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncMcOrderHeldMax) == 388u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, EncMcOrderHeldMax) + 4u == RKGPU_VIDEO_STATE_SIZE_V6,
        "node segments: DecMcNodeInflightMax 360, DecMcPairStart 364, DecMcOrderHeld 368, DecMcOrderHeldMax 372, "
        "EncMcNodeInflightMax 376, EncMcPairStart 380, EncMcOrderHeld 384, EncMcOrderHeldMax 388, the version 6 "
        "prefix ends at 392");
  // 版本 7 的运行时电源段：偏移取自参考脚本 rtpm_ref.py 的输出（起点版本 6 = 392 字节）
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmMode) == 392u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmComps) == 396u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmPmState) == 400u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmIdleMs) == 404u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmSeg) == 408u &&
        sizeof(rkgpu_video_state_rtpm_seg) == 40u &&
        RKGPU_VIDEO_STATE_RTPM_COMPS == 16u,
        "runtime power header: RtpmMode 392, RtpmComps 396, RtpmPmState 400, RtpmIdleMs 404, 16 segments of "
        "40 bytes from 408");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmSeg) == 408u &&
        sizeof(rkgpu_video_state_rtpm_seg) == 40u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state_rtpm_seg, Node) == 0u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state_rtpm_seg, MaxUpUs) == 36u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmSeg) + 40u + 0u == 448u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmSeg) + 15u * 40u + 36u == 1044u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmSeg) + 16u * 40u == RKGPU_VIDEO_STATE_SIZE_V7,
        "segment k starts at 408 + 40k: segment 0 Node 408, MaxUpUs 444; segment 1 Node 448; segment 15 Node 1008, "
        "MaxUpUs 1044, the version 7 prefix ends at 1048");
  // 版本 8 的四段：每段 12 个字段，核 n 的段从 1048 + 48n 起；偏移取自参考脚本 vjk_ref.py 的输出
  //   （起点版本 7 = 1048 字节）。段号按核号、不按节点序：Jpe0～Jpe3 是核 0～3，核的节点序写在 Jpe<n>Node 里
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Submit) == 1048u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Ok) == 1052u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Start) == 1056u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Done) == 1060u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Fail) == 1064u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Timeout) == 1068u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Reset) == 1072u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Reject) == 1076u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Fault) == 1080u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Last) == 1084u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Node) == 1088u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0InflightMax) == 1092u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Submit) == RKGPU_VIDEO_STATE_SIZE_V7,
        "VEPU121 core 0 segment: Jpe0Submit 1048 (the version 7 prefix ends there), Jpe0Ok 1052, Jpe0Start 1056, "
        "Jpe0Done 1060, Jpe0Fail 1064, Jpe0Timeout 1068, Jpe0Reset 1072, Jpe0Reject 1076, Jpe0Fault 1080, "
        "Jpe0Last 1084, Jpe0Node 1088, Jpe0InflightMax 1092");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe1Submit) == 1096u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe1Node) == 1136u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe1InflightMax) == 1140u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe2Submit) == 1144u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe2Node) == 1184u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe2InflightMax) == 1188u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe3Submit) == 1192u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe3Node) == 1232u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe3InflightMax) == 1236u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe3InflightMax) + 4u == RKGPU_VIDEO_STATE_SIZE_V8,
        "cores 1 to 3: Jpe1Submit 1096, Jpe1Node 1136, Jpe1InflightMax 1140, Jpe2Submit 1144, Jpe2Node 1184, "
        "Jpe2InflightMax 1188, Jpe3Submit 1192, Jpe3Node 1232, Jpe3InflightMax 1236, the version 8 prefix "
        "ends at 1240 (48 new fields of 4 bytes after the version 7 prefix)");
  // 版本 9 的三段：Rg0、Rg1 两段与 Jpe 段同一口径（每段 12 个字段，核 n 的段从 1240 + 48n 起），RgMc 段与
  //   DecMc、EncMc 两段同一口径（4 个字段，1336～1351）；偏移取自参考脚本 vpk_ref.py 的输出（起点
  //   版本 8 = 1240 字节）。段号按核号、不按节点序：Rg0、Rg1 是核 0、1，核的节点序写在 Rg<n>Node 里
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Submit) == 1240u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Ok) == 1244u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Start) == 1248u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Done) == 1252u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Fail) == 1256u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Timeout) == 1260u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Reset) == 1264u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Reject) == 1268u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Fault) == 1272u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Last) == 1276u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Node) == 1280u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0InflightMax) == 1284u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Submit) == RKGPU_VIDEO_STATE_SIZE_V8,
        "RGA3 core 0 segment: Rg0Submit 1240 (the version 8 prefix ends there), Rg0Ok 1244, Rg0Start 1248, "
        "Rg0Done 1252, Rg0Fail 1256, Rg0Timeout 1260, Rg0Reset 1264, Rg0Reject 1268, Rg0Fault 1272, Rg0Last 1276, "
        "Rg0Node 1280, Rg0InflightMax 1284");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Submit) == 1288u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Ok) == 1292u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Start) == 1296u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Done) == 1300u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Fail) == 1304u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Timeout) == 1308u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Reset) == 1312u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Reject) == 1316u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Fault) == 1320u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Last) == 1324u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Node) == 1328u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1InflightMax) == 1332u,
        "RGA3 core 1 segment: Rg1Submit 1288, Rg1Ok 1292, Rg1Start 1296, Rg1Done 1300, Rg1Fail 1304, "
        "Rg1Timeout 1308, Rg1Reset 1312, Rg1Reject 1316, Rg1Fault 1320, Rg1Last 1324, Rg1Node 1328, "
        "Rg1InflightMax 1332");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, RgMcNodeInflightMax) == 1336u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, RgMcPairStart) == 1340u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, RgMcOrderHeld) == 1344u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, RgMcOrderHeldMax) == 1348u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, RgMcOrderHeldMax) + 4u == RKGPU_VIDEO_STATE_SIZE_V9 &&
        RKGPU_VIDEO_STATE_SIZE_V9 == 1352u,
        "RGA3 node segment: RgMcNodeInflightMax 1336, RgMcPairStart 1340, RgMcOrderHeld 1344, "
        "RgMcOrderHeldMax 1348, the version 9 prefix ends at 1352 (28 new fields of 4 bytes after the version 8 "
        "prefix)");
  // 版本 10 的一段：Iep 段与 VDPU121 段同一口径，12 个 uint32 平铺（1352～1399）；偏移取自参考脚本 vpk_ref.py
  //   的输出（起点版本 9 = 1352 字节）
  Check(RKGPU_W_OFFSETOF(rkgpu_video_state, IepSubmit) == RKGPU_VIDEO_STATE_SIZE_V9 &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepOk) == 1356u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepStart) == 1360u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepDone) == 1364u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepFail) == 1368u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepTimeout) == 1372u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepReset) == 1376u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepReject) == 1380u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepFault) == 1384u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepLast) == 1388u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepNode) == 1392u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepInflightMax) == 1396u &&
        RKGPU_W_OFFSETOF(rkgpu_video_state, IepInflightMax) + 4u == RKGPU_VIDEO_STATE_SIZE_V10 &&
        RKGPU_VIDEO_STATE_SIZE_V10 == 1400u,
        "IEP2 segment: IepSubmit 1352 (the version 9 prefix ends there), IepOk 1356, IepStart 1360, IepDone 1364, "
        "IepFail 1368, IepTimeout 1372, IepReset 1376, IepReject 1380, IepFault 1384, IepLast 1388, IepNode 1392, "
        "IepInflightMax 1396, the struct ends at 1400 (12 new fields of 4 bytes after the version 9 prefix)");
  Check(HtVidStateOutMin() == RKGPU_VIDEO_STATE_SIZE_V3,
        "the escape table's minimum output is the version 3 length, so callers built against the version 3 "
        "header are still accepted");

  // 0. 出参的版本与长度：按调用方给的容量回最新的、放得下的版本。1400 是按版本 10 的头编的调用方，
  //    1352 是按版本 9 的头编的调用方，1240 是按版本 8 的头编的调用方，1048 是按版本 7 的头编的调用方，392 是按
  //    版本 6 的头编的调用方，264 是按版本 5 的头编的调用方，168 是按版本 4 的头编的调用方，144 是按版本 3 的头编
  //    的调用方，其余是边界与越界。
  {
    static const struct { uint32_t Cap; uint32_t Bytes; uint32_t Ver; } kCap[] = {
      { 1400u, 1400u, 10u }, { 4096u, 1400u, 10u }, { 0xFFFFFFFFu, 1400u, 10u }, { 1399u, 1352u, 9u },
      { 1352u, 1352u, 9u }, { 1351u, 1240u, 8u },
      { 1240u, 1240u, 8u }, { 1239u, 1048u, 7u },
      { 1048u, 1048u, 7u }, { 1047u, 392u, 6u },
      { 392u, 392u, 6u }, { 391u, 264u, 5u },
      { 264u, 264u, 5u }, { 263u, 168u, 4u },
      { 168u, 168u, 4u }, { 167u, 144u, 3u },
      { 144u, 144u, 3u }, { 143u, 0u, 0u }, { 104u, 0u, 0u }, { 64u, 0u, 0u }, { 0u, 0u, 0u },
    };
    uint32_t Ver;

    for (K = 0u; K < (uint32_t)(sizeof(kCap) / sizeof(kCap[0])); K++) {
      Ver = 0xA5A5A5A5u;
      Check(RkgpuVidStateOutBytes(kCap[K].Cap, &Ver) == kCap[K].Bytes && Ver == kCap[K].Ver,
            "output capacity %u bytes -> write %u bytes as version %u", (unsigned)kCap[K].Cap,
            (unsigned)kCap[K].Bytes, (unsigned)kCap[K].Ver);
    }
    Check(RkgpuVidStateOutBytes(168u, NULL) == 168u, "the version out-parameter may be NULL");
  }

  // 0a. 版本 5 的 VDPU121 段与 rkjpegd 段、版本 6 的四个段、版本 8 的 VEPU121 四段在驱动里都按各自引擎的计数填写
  //     （RkgEscVideoState 先按回的字节数清零；引擎没有运行过时计数与在途最大值本来就是 0、节点表里也没有它的节点，
  //     整段仍为 0）。这里只核"清零的范围按版本定"这一条，填数在 escape.c、主机单测不编它：缓冲先填 0x5A，再按
  //     RkgpuVidStateOutBytes 回的字节数清零。容量 392 时版本 6 的 32 个字段与 VDPU121 段全为 0；容量 264 时只有
  //     版本 5 的 24 个字段清零，版本 6 的 32 个字段保持 0x5A；容量 168 时清零只到 168，168 起的 56 个字段保持
  //     0x5A；容量 1240 时 VEPU121 的 48 个字段全为 0；容量 1048 时这 48 个字段保持 0x5A。
  {
    uint32_t Bytes;
    uint32_t Ver = 0u;
    uint32_t Zero = 1u;
    uint32_t Kept = 1u;
    const uint32_t *Seg;

    memset(&Out, 0x5A, sizeof(Out));
    Bytes = RkgpuVidStateOutBytes(392u, &Ver);
    memset(&Out, 0, Bytes);
    Seg = &Out.Vd1Submit;
    for (K = 0u; K < 32u; K++) {
      if (Seg[K] != 0u) {
        Zero = 0u;
      }
    }
    Check(Bytes == 392u && Ver == 6u && Zero == 1u && Out.Vd1Node == 0u && Out.EncMcOrderHeldMax == 0u,
          "capacity 392: version 6, the 32 second-engine and node fields are all 0 (the second engines never ran)");
    Seg = &Out.LegSubmit;
    Zero = 1u;
    for (K = 0u; K < 12u; K++) {
      if (Seg[K] != 0u) {
        Zero = 0u;
      }
    }
    Check(Zero == 1u && Out.LegNode == 0u && Out.LegInflightMax == 0u,
          "capacity 392: the 12 VDPU121 fields are all 0 too (engine 5's counters and the node-table lookup are "
          "0 until VDPU121 runs)");
    memset(&Out, 0x5A, sizeof(Out));
    Bytes = RkgpuVidStateOutBytes(RKGPU_VIDEO_STATE_SIZE_V5, &Ver);
    memset(&Out, 0, Bytes);
    Seg = &Out.Vd1Submit;
    for (K = 0u; K < 32u; K++) {
      if (Seg[K] != 0x5A5A5A5Au) {
        Kept = 0u;
      }
    }
    Check(Bytes == 264u && Ver == 5u && Out.JpgInflightMax == 0u && Kept == 1u,
          "capacity 264: version 5, 264 bytes; the 32 version 6 fields keep 0x5A (not written)");
    Seg = &Out.LegSubmit;
    Zero = 1u;
    for (K = 0u; K < 12u; K++) {
      if (Seg[K] != 0u) {
        Zero = 0u;
      }
    }
    Check(Zero == 1u && Out.LegNode == 0u,
          "capacity 264: the 12 VDPU121 fields inside the version 5 prefix are 0 (the driver fills them from "
          "engine 5, which is 0 until VDPU121 runs)");
    memset(&Out, 0x5A, sizeof(Out));
    Bytes = RkgpuVidStateOutBytes(RKGPU_VIDEO_STATE_SIZE_V4, &Ver);
    memset(&Out, 0, Bytes);
    Seg = &Out.LegSubmit;
    for (K = 0u; K < 56u; K++) {
      if (Seg[K] != 0x5A5A5A5Au) {
        Kept = 0u;
      }
    }
    Check(Bytes == 168u && Ver == 4u && Out.EncInflightMax == 0u && Kept == 1u,
          "capacity 168: version 4, 168 bytes; nothing is written from offset 168 on (the new segments keep 0x5A)");
    // 容量 1240：版本 8 的四段在清零范围内，核没有运行过时 48 个字段全为 0；容量 1048：按版本 7 的头编的调用方
    //   收 1048 字节的版本 7 前缀，1048 起的 48 个字段不在清零范围内（旧读者也读不到它们）
    memset(&Out, 0x5A, sizeof(Out));
    Bytes = RkgpuVidStateOutBytes(RKGPU_VIDEO_STATE_SIZE_V8, &Ver);
    memset(&Out, 0, Bytes);
    Seg = &Out.Jpe0Submit;
    Zero = 1u;
    for (K = 0u; K < 48u; K++) {
      if (Seg[K] != 0u) {
        Zero = 0u;
      }
    }
    Check(Bytes == 1240u && Ver == 8u && Zero == 1u && Out.Jpe0Node == 0u && Out.Jpe2Node == 0u &&
          Out.Jpe3InflightMax == 0u,
          "capacity 1240: version 8, the 48 VEPU121 fields are all 0 (a core that never ran has zero counters "
          "and no node in the table, so its whole segment stays 0)");
    memset(&Out, 0x5A, sizeof(Out));
    Bytes = RkgpuVidStateOutBytes(RKGPU_VIDEO_STATE_SIZE_V7, &Ver);
    memset(&Out, 0, Bytes);
    Seg = &Out.Jpe0Submit;
    Kept = 1u;
    for (K = 0u; K < 48u; K++) {
      if (Seg[K] != 0x5A5A5A5Au) {
        Kept = 0u;
      }
    }
    Check(Bytes == 1048u && Ver == 7u && Out.Jpe0Submit == 0x5A5A5A5Au && Out.Jpe3InflightMax == 0x5A5A5A5Au &&
          Out.Rg0Submit == 0x5A5A5A5Au && Out.RgMcOrderHeldMax == 0x5A5A5A5Au && Kept == 1u,
          "capacity 1048: version 7, 1048 bytes; nothing is written from offset 1048 on (the 48 VEPU121 fields "
          "keep 0x5A, a version 7 reader never sees them)");
    // 容量 1352：版本 9 的三段在清零范围内，两核没有运行过时 28 个字段全为 0；容量 1240：按版本 8 的头编的调用方
    //   收 1240 字节的版本 8 前缀（VEPU121 四段照给），1240 起的 28 个 RGA3 字段不在清零范围内（旧读者也读不到）
    memset(&Out, 0x5A, sizeof(Out));
    Bytes = RkgpuVidStateOutBytes(RKGPU_VIDEO_STATE_SIZE_V9, &Ver);
    memset(&Out, 0, Bytes);
    Seg = &Out.Rg0Submit;
    Zero = 1u;
    for (K = 0u; K < 28u; K++) {
      if (Seg[K] != 0u) {
        Zero = 0u;
      }
    }
    Check(Bytes == 1352u && Ver == 9u && Zero == 1u && Out.Rg0Node == 0u && Out.Rg1Node == 0u &&
          Out.RgMcPairStart == 0u && Out.RgMcOrderHeldMax == 0u,
          "capacity 1352: version 9, the 28 RGA3 fields are all 0 (a core that never ran has zero counters "
          "and no node in the table, so its whole segment stays 0, and a single-engine node has no report "
          "table, so the four node fields stay 0)");
    memset(&Out, 0x5A, sizeof(Out));
    Bytes = RkgpuVidStateOutBytes(RKGPU_VIDEO_STATE_SIZE_V8, &Ver);
    memset(&Out, 0, Bytes);
    Seg = &Out.Rg0Submit;
    Kept = 1u;
    for (K = 0u; K < 28u; K++) {
      if (Seg[K] != 0x5A5A5A5Au) {
        Kept = 0u;
      }
    }
    Check(Bytes == 1240u && Ver == 8u && Out.Rg0Submit == 0x5A5A5A5Au && Out.Rg1InflightMax == 0x5A5A5A5Au &&
          Out.RgMcOrderHeldMax == 0x5A5A5A5Au && Kept == 1u,
          "capacity 1240: version 8, 1240 bytes; nothing is written from offset 1240 on (the 28 RGA3 fields "
          "keep 0x5A, a version 8 reader never sees them)");
    // 容量 1400：版本 10 的 Iep 段在清零范围内，IEP2 没有运行过时 12 个字段全为 0；容量 1352：按版本 9 的头编的
    //   调用方收 1352 字节的版本 9 前缀（RGA3 三段照给），1352 起的 12 个 IEP2 字段不在清零范围内（旧读者也读不到）
    memset(&Out, 0x5A, sizeof(Out));
    Bytes = RkgpuVidStateOutBytes(RKGPU_VIDEO_STATE_SIZE_V10, &Ver);
    memset(&Out, 0, Bytes);
    Seg = &Out.IepSubmit;
    Zero = 1u;
    for (K = 0u; K < 12u; K++) {
      if (Seg[K] != 0u) {
        Zero = 0u;
      }
    }
    Check(Bytes == 1400u && Ver == 10u && Zero == 1u && Out.IepNode == 0u && Out.IepInflightMax == 0u,
          "capacity 1400: version 10, the 12 IEP2 fields are all 0 (IEP2 never ran, so its counters and its node "
          "in the table are 0 and the whole segment stays 0)");
    memset(&Out, 0x5A, sizeof(Out));
    Bytes = RkgpuVidStateOutBytes(RKGPU_VIDEO_STATE_SIZE_V9, &Ver);
    memset(&Out, 0, Bytes);
    Seg = &Out.IepSubmit;
    Kept = 1u;
    for (K = 0u; K < 12u; K++) {
      if (Seg[K] != 0x5A5A5A5Au) {
        Kept = 0u;
      }
    }
    Check(Bytes == 1352u && Ver == 9u && Out.RgMcOrderHeldMax == 0u && Out.IepSubmit == 0x5A5A5A5Au &&
          Out.IepInflightMax == 0x5A5A5A5Au && Kept == 1u,
          "capacity 1352: version 9, 1352 bytes; nothing is written from offset 1352 on (the 12 IEP2 fields "
          "keep 0x5A, a version 9 reader never sees them)");
  }

  // 0b. 在途作业数的最大值（video_calc.h 的 RkgVidInflightMaxNext）：入队后的深度比记下的大才更新。按一次
  //     "连交 3 个、完成 2 个、再交 1 个"的深度序列 1 2 3 2 1 2 走一遍，最大值停在 3；负深度不改最大值。
  {
    static const int32_t kDepth[] = { 1, 2, 3, 2, 1, 2 };
    static const uint32_t kMax[]  = { 1u, 2u, 3u, 3u, 3u, 3u };
    uint32_t Max = 0u;
    uint32_t Ok = 1u;

    for (K = 0u; K < (uint32_t)(sizeof(kDepth) / sizeof(kDepth[0])); K++) {
      Max = RkgVidInflightMaxNext(Max, kDepth[K]);
      if (Max != kMax[K]) {
        Ok = 0u;
      }
    }
    Check(Ok == 1u && Max == 3u, "depth sequence 1 2 3 2 1 2 leaves the maximum at 3 (got %u)", (unsigned)Max);
    Check(RkgVidInflightMaxNext(0u, 1) == 1u && RkgVidInflightMaxNext(5u, 5) == 5u &&
          RkgVidInflightMaxNext(5u, 6) == 6u, "0 -> 1 on the first job; an equal depth keeps the maximum");
    Check(RkgVidInflightMaxNext(4u, -1) == 4u && RkgVidInflightMaxNext(0u, -2147483647 - 1) == 0u &&
          RkgVidInflightMaxNext(0u, 0x7FFFFFFF) == 0x7FFFFFFFu,
          "a negative depth (a counting error) does not change the maximum; INT32_MAX is taken as is");
  }

  // 0c. LegNode 的来源：RkgEscVideoState 把 LegNode 填成节点表按引擎号取的节点序（主机单测不含 GPU_DEVICE，填写
  //     本身由验收的代码核对）。VDPU121 已上电（vdec0、AV1、编码核 0 与它都在运行——开关 VideoLegacy 为 1 的真实
  //     组合）时它接在编码节点之后、节点序是 4，LegNode 就是 4；VDPU121 没有上电时没有节点，LegNode 为 0，
  //     gpudiag 不加 vdpu121 一项
  {
    RKG_VID_NODE_TABLE TabL;
    uint32_t           UpL[RKG_VID_ENGINE_SLOTS];
    uint32_t           NL;

    for (K = 0u; K < RKG_VID_ENGINE_SLOTS; K++) {
      UpL[K] = 0u;
    }
    UpL[RKG_VID_ENGINE_VDEC0] = 1u;
    UpL[RKG_VID_ENGINE_AV1] = 1u;
    UpL[RKG_VID_ENGINE_VENC0] = 1u;
    UpL[RKG_VID_ENGINE_VDPU121] = 1u;
    NL = RkgVidNodeLayoutEng(UpL, 0u, 0u, &TabL);
    Check(NL == 5u && RkgVidJobNodeOfEngine(&TabL, RKG_VID_ENGINE_VDPU121) == 4u,
          "the four units up (VideoLegacy 1): %u nodes, LegNode's source answers node 4 for VDPU121 (the ordinal "
          "after the encoder node)", (unsigned)NL);
    UpL[RKG_VID_ENGINE_VDPU121] = 0u;
    (void)RkgVidNodeLayoutEng(UpL, 0u, 0u, &TabL);
    Check(RkgVidJobNodeOfEngine(&TabL, RKG_VID_ENGINE_VDPU121) == RKG_VID_NODE_3D,
          "VDPU121 down: LegNode's source answers node 0 (3D) - no node, the whole segment stays 0");
  }

  // 0d. Jpe<n>Node 的来源：与 LegNode 同一条路，节点表按核 n 的引擎号（RKG_VID_ENGINE_JPEGE0 + n）取节点序。
  //     九个视频单元都在运行（编码判据第 2 步的真实组合）时四个核接在 rkjpegd 之后，节点序依次是 6、7、8、9；
  //     只选核 0 与核 2（VideoJpegeCores = 5）时 VEPU121-0、VEPU121-2 是节点 6、7，核 1、3 没有节点（Jpe1Node、
  //     Jpe3Node 为 0，gpudiag 不加它们的两项）。段号仍按核号：Jpe0 永远是核 0，与节点序无关
  {
    RKG_VID_NODE_TABLE TabJ;
    uint32_t           UpJ[RKG_VID_ENGINE_SLOTS];
    uint32_t           NJ;

    for (K = 0u; K < RKG_VID_ENGINE_SLOTS; K++) {
      UpJ[K] = 0u;
    }
    UpJ[RKG_VID_ENGINE_VDEC0] = 1u;
    UpJ[RKG_VID_ENGINE_AV1] = 1u;
    UpJ[RKG_VID_ENGINE_VENC0] = 1u;
    UpJ[RKG_VID_ENGINE_VDPU121] = 1u;
    UpJ[RKG_VID_ENGINE_JPEGD] = 1u;
    UpJ[RKG_VID_ENGINE_JPEGE0] = 1u;
    UpJ[RKG_VID_ENGINE_JPEGE1] = 1u;
    UpJ[RKG_VID_ENGINE_JPEGE2] = 1u;
    UpJ[RKG_VID_ENGINE_JPEGE3] = 1u;
    NJ = RkgVidNodeLayoutEng(UpJ, 0u, 0u, &TabJ);
    Check(NJ == 10u && RkgVidJobNodeOfEngine(&TabJ, RKG_VID_ENGINE_JPEGE0) == 6u &&
          RkgVidJobNodeOfEngine(&TabJ, RKG_VID_ENGINE_JPEGE1) == 7u &&
          RkgVidJobNodeOfEngine(&TabJ, RKG_VID_ENGINE_JPEGE2) == 8u &&
          RkgVidJobNodeOfEngine(&TabJ, RKG_VID_ENGINE_JPEGE3) == 9u,
          "the nine video units up (the encode board criterion's combination): %u nodes, Jpe<n>Node's source "
          "answers 6, 7, 8, 9 for cores 0 to 3 (right after the rkjpegd node)", (unsigned)NJ);
    UpJ[RKG_VID_ENGINE_JPEGE1] = 0u;
    UpJ[RKG_VID_ENGINE_JPEGE3] = 0u;
    NJ = RkgVidNodeLayoutEng(UpJ, 0u, 0u, &TabJ);
    Check(NJ == 8u && RkgVidJobNodeOfEngine(&TabJ, RKG_VID_ENGINE_JPEGE0) == 6u &&
          RkgVidJobNodeOfEngine(&TabJ, RKG_VID_ENGINE_JPEGE1) == RKG_VID_NODE_3D &&
          RkgVidJobNodeOfEngine(&TabJ, RKG_VID_ENGINE_JPEGE2) == 7u &&
          RkgVidJobNodeOfEngine(&TabJ, RKG_VID_ENGINE_JPEGE3) == RKG_VID_NODE_3D,
          "cores 0 and 2 only (VideoJpegeCores 5): %u nodes, the ordinals move up to 6 and 7 and the two cores "
          "without a node answer 0 - their segments stay 0 while the segment number keeps being the core number",
          (unsigned)NJ);
  }

  // 0e. Rg0Node 与 Rg1Node 的来源，与 Rg1、RgMc 两段的填写条件：与 Jpe<n>Node 同一条路，节点表按核 n 的引擎号取
  //     节点序（RkgVidJobNodeOfEngine 对第二引擎先换成主引擎再查，escape.c 的填写核对 RkgVidNodeEngines 里核 1
  //     的位）。九个视频单元与两核都在运行（开发板判据第 3 步的组合）时 RGA3 是节点 10、集合两位（Rg0、Rg1 两段
  //     与 RgMc 段都填）；只选核 0（VideoRgaCores 1）时节点仍在、集合只有核 0 一位（Rg1 段整段为 0，Rg1Node 解出
  //     0）；只选核 1（VideoRgaCores 2）时主引擎没有节点，两段的节点来源都回 0，节点也不报
  {
    RKG_VID_NODE_TABLE TabR;
    uint32_t           UpR[RKG_VID_ENGINE_SLOTS];
    uint32_t           NR;
    uint32_t           Set;

    for (K = 0u; K < RKG_VID_ENGINE_SLOTS; K++) {
      UpR[K] = 0u;
    }
    UpR[RKG_VID_ENGINE_VDEC0] = 1u;
    UpR[RKG_VID_ENGINE_AV1] = 1u;
    UpR[RKG_VID_ENGINE_VENC0] = 1u;
    UpR[RKG_VID_ENGINE_VDPU121] = 1u;
    UpR[RKG_VID_ENGINE_JPEGD] = 1u;
    UpR[RKG_VID_ENGINE_JPEGE0] = 1u;
    UpR[RKG_VID_ENGINE_JPEGE1] = 1u;
    UpR[RKG_VID_ENGINE_JPEGE2] = 1u;
    UpR[RKG_VID_ENGINE_JPEGE3] = 1u;
    UpR[RKG_VID_ENGINE_RGA3_0] = 1u;
    UpR[RKG_VID_ENGINE_RGA3_1] = 1u;
    NR = RkgVidNodeLayoutEng(UpR, 0u, 0u, &TabR);
    Set = RkgVidNodeEngines(&TabR, RkgVidJobNodeOfEngine(&TabR, RKG_VID_ENGINE_RGA3_0));
    Check(NR == 11u && RkgVidJobNodeOfEngine(&TabR, RKG_VID_ENGINE_RGA3_0) == 10u &&
          (Set & (1u << RKG_VID_ENGINE_RGA3_0)) != 0u && (Set & (1u << RKG_VID_ENGINE_RGA3_1)) != 0u,
          "the nine video units and both RGA3 cores up (the board criterion's two-core combination): %u nodes, "
          "Rg0Node's source answers node 10 and the engine set holds both cores, so RkgEscVideoState fills the "
          "Rg0* and Rg1* segments and the four RgMc* fields", (unsigned)NR);
    UpR[RKG_VID_ENGINE_RGA3_1] = 0u;
    NR = RkgVidNodeLayoutEng(UpR, 0u, 0u, &TabR);
    Set = RkgVidNodeEngines(&TabR, RkgVidJobNodeOfEngine(&TabR, RKG_VID_ENGINE_RGA3_0));
    Check(NR == 11u && RkgVidJobNodeOfEngine(&TabR, RKG_VID_ENGINE_RGA3_0) == 10u &&
          (Set & (1u << RKG_VID_ENGINE_RGA3_0)) != 0u && (Set & (1u << RKG_VID_ENGINE_RGA3_1)) == 0u,
          "core 0 only (VideoRgaCores 1): the node stays 10 (a lone second engine owns no node of its own) and "
          "the set has core 0 only, so the Rg0* segment fills while the whole Rg1* segment stays 0 (Rg1Node "
          "decodes 0 and the four RgMc* fields stay 0)", (unsigned)NR);
    for (K = 0u; K < RKG_VID_ENGINE_SLOTS; K++) {
      UpR[K] = 0u;
    }
    UpR[RKG_VID_ENGINE_RGA3_1] = 1u;
    NR = RkgVidNodeLayoutEng(UpR, 0u, 0u, &TabR);
    Check(NR == 1u && RkgVidJobNodeOfEngine(&TabR, RKG_VID_ENGINE_RGA3_0) == RKG_VID_NODE_3D &&
          RkgVidJobNodeOfEngine(&TabR, RKG_VID_ENGINE_RGA3_1) == RKG_VID_NODE_3D,
          "core 1 only (VideoRgaCores 2): %u nodes (node 0 only), core 0 has no node, so both segments' node "
          "source answers 0 and no video node is reported (a lone second engine makes no node)", (unsigned)NR);
  }

  // 1. 编码没有运行过（Seen = 0）：十个字段全写 0，连 VidLastStatus 里的上一次读数也不给；别的段不动。
  //    来源填的是任意值，函数不看它们。
  memset(&Out, 0x5A, sizeof(Out));
  Out.Nodes = 0x1234u;
  Out.Av1Last = 0x5678u;
  memset(&Cnt, 0x77, sizeof(Cnt));
  Cnt.Seen = 0u;
  RkgpuVidStateEncFill(&Out, &Cnt);
  Check(Out.EncSubmit == 0u && Out.EncOk == 0u && Out.EncStart == 0u && Out.EncDone == 0u &&
        Out.EncFail == 0u && Out.EncTimeout == 0u && Out.EncReset == 0u && Out.EncReject == 0u &&
        Out.EncFault == 0u && Out.EncLast == 0u,
        "Seen 0 (the power-on chain never completed in this load) writes ten zeros, including EncLast");
  Check(Out.Nodes == 0x1234u && Out.Av1Last == 0x5678u,
        "the fill touches only the encoding segment: Nodes and Av1Last keep what the caller wrote");
  RkgpuVidStateEncFill(&Out, NULL);
  Check(Out.EncSubmit == 0u && Out.EncLast == 0u,
        "a NULL source is treated as Seen 0 (the segment stays zero)");

  // 2. 运行过（Seen = 1）：七个单值计数原样搬（32 位），两个合计与最近一次读数按各自的规则换算
  memset(&Out, 0, sizeof(Out));
  memset(&Cnt, 0, sizeof(Cnt));
  Cnt.Seen = 1u;
  Cnt.Submit = 40u;
  Cnt.Ok = 38u;
  Cnt.Start = 38u;
  Cnt.Done = 37u;
  Cnt.Fail = 1u;
  Cnt.Timeout = 1u;
  Cnt.Reset = 2u;
  Cnt.Reject = 5u;
  Cnt.Fault = 3u;
  Cnt.Last = 0x00000110u;
  RkgpuVidStateEncFill(&Out, &Cnt);
  Check(Out.EncSubmit == 40u && Out.EncOk == 38u && Out.EncStart == 38u && Out.EncDone == 37u &&
        Out.EncFail == 1u && Out.EncTimeout == 1u && Out.EncReset == 2u && Out.EncReject == 5u &&
        Out.EncFault == 3u && Out.EncLast == 0x00000110u,
        "Seen 1 copies the seven single counters and both totals as they are (submit 40, done 37, reset 2, "
        "reject 5, fault 3)");
  Cnt.Submit = 0xFFFFFFFFu;
  Cnt.Done = 0x80000000u;
  RkgpuVidStateEncFill(&Out, &Cnt);
  Check(Out.EncSubmit == 0xFFFFFFFFu && Out.EncDone == 0x80000000u,
        "a 32-bit counter keeps all 32 bits (0xFFFFFFFF and 0x80000000 are not clamped or sign-extended)");

  // 3. 按原因的合计按 64 位算、写入出参时饱和到 32 位：每个原因各 0x40000000（RKG_VID_REJ_TOTAL = 13 个）的和是
  //    0x340000000，越过 32 位（只看低 32 位会以为几乎没有拒绝），饱和后是 0xFFFFFFFF
  Wrap = 0u;
  for (K = 0u; K < RKG_VID_REJ_TOTAL; K++) {
    Wrap += 0x40000000u;
  }
  Cnt.Reject = (uint64_t)0x40000000u * (uint64_t)RKG_VID_REJ_TOTAL;
  Cnt.Fault = 0x100000000u;                      // 超过 32 位一位
  RkgpuVidStateEncFill(&Out, &Cnt);
  Check((uint64_t)(uint32_t)Cnt.Reject != Cnt.Reject && Cnt.Reject > (uint64_t)0xFFFFFFFFu &&
        Out.EncReject == 0xFFFFFFFFu,
        "%u reasons of 0x40000000 sum to 0x%llx in 64 bits (the low 32 bits alone say 0x%08x) and saturate to "
        "0xFFFFFFFF", (unsigned)RKG_VID_REJ_TOTAL, (unsigned long long)Cnt.Reject, (unsigned)Wrap);
  Check(Out.EncFault == 0xFFFFFFFFu, "a fault total of 0x100000000 saturates to 0xFFFFFFFF");
  Cnt.Reject = 0xFFFFFFFFu;
  Cnt.Fault = 0xFFFFFFFEu;
  RkgpuVidStateEncFill(&Out, &Cnt);
  Check(Out.EncReject == 0xFFFFFFFFu && Out.EncFault == 0xFFFFFFFEu,
        "totals up to 0xFFFFFFFF are written unchanged (0xFFFFFFFE is not saturated)");
  Check(RkgpuVidStateSat32(0u) == 0u && RkgpuVidStateSat32(0xFFFFFFFEu) == 0xFFFFFFFEu &&
        RkgpuVidStateSat32(0xFFFFFFFFu) == 0xFFFFFFFFu && RkgpuVidStateSat32(0x100000000u) == 0xFFFFFFFFu &&
        RkgpuVidStateSat32(0xFFFFFFFFFFFFFFFFull) == 0xFFFFFFFFu,
        "RkgpuVidStateSat32: 0 stays 0, 0xFFFFFFFE and 0xFFFFFFFF stay, 0x100000000 and the 64-bit maximum clamp");

  // 4. 最近一次 0x02C 读数按原值搬：0、全 1、单个错误位、只有 bit2 没有 bit0
  memset(&Cnt, 0, sizeof(Cnt));
  Cnt.Seen = 1u;
  Same = 1u;
  for (K = 0u; K < (uint32_t)(sizeof(kEncLast) / sizeof(kEncLast[0])); K++) {
    Cnt.Last = kEncLast[K];
    RkgpuVidStateEncFill(&Out, &Cnt);
    if (Out.EncLast != kEncLast[K]) {
      Same = 0u;
    }
  }
  Check(Same == 1u,
        "EncLast is the raw 0x02C reading: 0, 0xFFFFFFFF, one error bit (bit4, bit6, bit8) and bit2 without bit0");
  Cnt.Last = 0x00000004u;
  RkgpuVidStateEncFill(&Out, &Cnt);
  Check(Out.EncLast == 0x00000004u && (Out.EncLast & 0x1u) == 0u,
        "a reading of bit2 only (safe clear finished) stays as it is; bit0 (done) is not set for it");

  // 5. 来宾分级（共享头 §16e.3 的 RkgpuVidStateGuestScrub）：分发层把调用方是不是虚拟机进程写进 Req，
  //    RkgEscVideoState 填完全部字段之后按它调本函数，来宾只收到头五项（Size、Version、Nodes、VideoEnable、
  //    Running，偏移 0～19），其余字段（含全部 *Node 与 LegNode）清零。调用方的缓冲是 1400 字节（版本 10 的长度），
  //    下面按三种长度调用：全 1400、版本 5 的 264、版本 3 的 144。清零不得越过 Bytes：其后的字节保持调用方写下的内容。
  {
    static const uint32_t kHead[5] = { RKGPU_VIDEO_STATE_SIZE_V10, RKGPU_VIDEO_STATE_VERSION, 2u, 1u, 1u };
    static const uint32_t kLen[2] = { RKGPU_VIDEO_STATE_SIZE_V5, RKGPU_VIDEO_STATE_SIZE_V3 };
    rkgpu_video_state G;
    uint8_t          *Raw = (uint8_t *)&G;
    uint8_t           Head[5 * sizeof(uint32_t)];
    uint32_t          Ix;
    uint32_t          Li;
    uint32_t          Stray;
    uint32_t          Past;

    Check(RKGPU_VIDEO_STATE_GUEST_KEEP == 20u && RKGPU_W_OFFSETOF(rkgpu_video_state, Submit) == 20u &&
          RKGPU_W_OFFSETOF(rkgpu_video_state, Running) == 16u,
          "the guest cut keeps offsets 0..19 (Running at 16) and starts at 20, where Submit begins");

    // 全长度：前 20 字节逐字节不变，[20, 1400) 全为 0
    memset(&G, 0xA5, sizeof(G));
    G.Size = kHead[0];
    G.Version = kHead[1];
    G.Nodes = kHead[2];
    G.VideoEnable = kHead[3];
    G.Running = kHead[4];
    memcpy(Head, Raw, sizeof(Head));
    RkgpuVidStateGuestScrub(&G, (uint32_t)sizeof(G));
    Stray = 0u;
    for (Ix = RKGPU_VIDEO_STATE_GUEST_KEEP; Ix < (uint32_t)sizeof(G); Ix++) {
      if (Raw[Ix] != 0u) {
        Stray++;
      }
    }
    Check(memcmp(Head, Raw, sizeof(Head)) == 0 && Stray == 0u,
          "1400 bytes of 0xA5 with the head five filled (size 1400, version 10, nodes 2, video on, running): the "
          "first 20 bytes stay byte for byte and the remaining %u bytes are all 0 (stray %u bytes)",
          (unsigned)(sizeof(G) - RKGPU_VIDEO_STATE_GUEST_KEEP), (unsigned)Stray);

    // 短包：只清到 Bytes，Bytes 之后的字节保持 0xA5（不越过调用方的缓冲）
    for (Li = 0u; Li < (uint32_t)(sizeof(kLen) / sizeof(kLen[0])); Li++) {
      memset(&G, 0xA5, sizeof(G));
      G.Size = kLen[Li];
      G.Version = (kLen[Li] == RKGPU_VIDEO_STATE_SIZE_V5) ? RKGPU_VIDEO_STATE_VERSION_5 : RKGPU_VIDEO_STATE_VERSION_3;
      G.Nodes = kHead[2];
      G.VideoEnable = kHead[3];
      G.Running = kHead[4];
      memcpy(Head, Raw, sizeof(Head));
      RkgpuVidStateGuestScrub(&G, kLen[Li]);
      Stray = 0u;
      for (Ix = RKGPU_VIDEO_STATE_GUEST_KEEP; Ix < kLen[Li]; Ix++) {
        if (Raw[Ix] != 0u) {
          Stray++;
        }
      }
      Past = 0u;
      for (Ix = kLen[Li]; Ix < (uint32_t)sizeof(G); Ix++) {
        if (Raw[Ix] != 0xA5u) {
          Past++;
        }
      }
      Check(memcmp(Head, Raw, sizeof(Head)) == 0 && Stray == 0u && Past == 0u,
            "Bytes %u (version %u): [20, %u) is zeroed (%u stray bytes) and the %u bytes past it keep 0xA5 "
            "(%u changed): the scrub never writes past the caller's buffer",
            (unsigned)kLen[Li], (unsigned)G.Version, (unsigned)kLen[Li], (unsigned)Stray,
            (unsigned)(sizeof(G) - kLen[Li]), (unsigned)Past);
    }

    // 开发板实测：gpudiag state 的四行读数按原样输入——video_jobs 的 nodes 2、submit 40、ok 38、start 38、
    //   done 37、fail 1、timeout 1、reject 2、nostart 0、queued 0、preempt 1、last 0x00000016；video_jobs_av1 的
    //   submit 12、ok 12、start 12、done 12 与 last 0x00001000；video_jobs_enc 的 submit 30、ok 30、start 30、
    //   done 29、fail 1、reset 1、reject 2、last 0x00000001；video_jobs_inflight 的 vdec0 node 1 max 2、
    //   av1 没有节点、enc node 2 max 1。
    //   四行读数里没有 VDPU121 段（那一行只在该段非全 0 时加 vdpu121 一项），所以 LegNode 1、LegOk 7、LegStart 7、
    //   LegInflightMax 1 是自行设的非 0 值。来宾收到的是同一份头五项与全零的计数：LegNode 为 0，mesa 的 kmod
    //   取快照回失败，LegacyV121JobJudge 按“没有快照”判过（不是每一项都是 0）。
    memset(&G, 0, sizeof(G));
    G.Size = RKGPU_VIDEO_STATE_SIZE_V10;
    G.Version = RKGPU_VIDEO_STATE_VERSION;
    G.Nodes = 2u;
    G.VideoEnable = 1u;
    G.Running = 1u;
    G.Submit = 40u;
    G.Ok = 38u;
    G.Start = 38u;
    G.Done = 37u;
    G.Fail = 1u;
    G.Timeout = 1u;
    G.Reject = 2u;
    G.Nostart = 0u;
    G.Queued = 0u;
    G.Preempt = 1u;
    G.Last = 0x00000016u;
    G.Av1Submit = 12u;
    G.Av1Ok = 12u;
    G.Av1Start = 12u;
    G.Av1Done = 12u;
    G.Av1Last = 0x00001000u;
    G.EncSubmit = 30u;
    G.EncOk = 30u;
    G.EncStart = 30u;
    G.EncDone = 29u;
    G.EncReset = 1u;
    G.EncReject = 2u;
    G.EncLast = 0x00000001u;
    G.VdecNode = 1u;
    G.VdecInflightMax = 2u;
    G.EncNode = 2u;
    G.EncInflightMax = 1u;
    G.LegNode = 1u;
    G.LegOk = 7u;
    G.LegStart = 7u;
    G.LegInflightMax = 1u;
    memcpy(Head, Raw, sizeof(Head));
    RkgpuVidStateGuestScrub(&G, (uint32_t)sizeof(G));
    Check(memcmp(Head, Raw, sizeof(Head)) == 0 && G.Size == RKGPU_VIDEO_STATE_SIZE_V10 &&
          G.Version == RKGPU_VIDEO_STATE_VERSION && G.Nodes == 2u && G.VideoEnable == 1u && G.Running == 1u,
          "the host state the caller measured keeps its five head fields (size 1400, version 10, nodes 2, "
          "video on, running)");
    Check(G.Submit == 0u && G.Ok == 0u && G.Start == 0u && G.Done == 0u && G.Fail == 0u && G.Timeout == 0u &&
          G.Reject == 0u && G.Nostart == 0u && G.Queued == 0u && G.Preempt == 0u && G.Last == 0u,
          "the vdec0 segment of the host state is withheld from a guest (submit 40, done 37, last 0x16 read 0)");
    Check(G.Av1Submit == 0u && G.Av1Last == 0u && G.EncSubmit == 0u && G.EncReset == 0u && G.EncLast == 0u,
          "the AV1 and encoding segments are withheld from a guest as well (12 submits, reset 1, last 0x1 read 0)");
    Check(G.VdecNode == 0u && G.VdecInflightMax == 0u && G.EncNode == 0u && G.EncInflightMax == 0u &&
          G.LegNode == 0u && G.LegOk == 0u && G.LegStart == 0u && G.LegInflightMax == 0u,
          "every node number and in-flight maximum is zeroed, LegNode included: the guest kmod fails to take a "
          "snapshot and the legacy VDPU121 judge passes instead of deferring every frame");

    // 边界：Bytes 不大于头五项时什么都不改；Out 为 NULL 时不写
    memset(&G, 0xA5, sizeof(G));
    RkgpuVidStateGuestScrub(&G, RKGPU_VIDEO_STATE_GUEST_KEEP);
    RkgpuVidStateGuestScrub(&G, 0u);
    RkgpuVidStateGuestScrub(NULL, RKGPU_VIDEO_STATE_SIZE_V10);
    Stray = 0u;
    for (Ix = 0u; Ix < (uint32_t)sizeof(G); Ix++) {
      if (Raw[Ix] != 0xA5u) {
        Stray++;
      }
    }
    Check(Stray == 0u,
          "Bytes 20 and Bytes 0 leave the buffer untouched and a NULL pointer writes nothing (%u changed bytes)",
          (unsigned)Stray);
  }

  // 6. 0xE08 Running 的语义（video_calc.h 的 RkgVidVdec0AcceptsJobs）：vdec0 能否接作业——开关开、没有标为失效、
  //    节点表里有 vdec0 的节点时回 1（按需上电下单元未上电同样回 1）；其余任一条件不成立时回 0。
  {
    Check(RkgVidVdec0AcceptsJobs(1u, 0u, 1u) == 1u && RkgVidVdec0AcceptsJobs(1u, 0u, 2u) == 1u,
          "switch on, not broken, node present (1 or 2) -> Running 1 (accepts jobs even when unpowered on demand)");
    Check(RkgVidVdec0AcceptsJobs(0u, 0u, 1u) == 0u && RkgVidVdec0AcceptsJobs(0u, 0u, 0u) == 0u,
          "switch off -> Running 0 regardless of node table");
    Check(RkgVidVdec0AcceptsJobs(1u, 1u, 1u) == 0u,
          "unit marked broken -> Running 0 even while the node ordinal stays in the StartDevice table");
    Check(RkgVidVdec0AcceptsJobs(1u, 0u, RKG_VID_NODE_3D) == 0u,
          "no vdec0 node in the table (compute-only, VideoEnable=0, or before StartDevice) -> Running 0");
  }
}

// =====================================================================================================================
// VID-PLAT-DIAG etw（视频的三个 ETW 事件：字段填写、关键字位与失败原因的折叠）。纯函数在 etw.h（本文件直接包含），
//   实体在 etw.c 的 RkgEtwVideo*，三个挂点在 vdec.c 的失败行与 vid_reset.c 的复位完成、页错误日志行旁边，同一位置、同一 IRQL。
//   真实输入：开发板实测的失败与故障现场——硬件超时的 0x380 = 0x00000023、读访问页错误的 STATUS 0x0000001A 与
//   故障地址 0x004BF000（影子页表与瑞芯微 IOMMU 测试的同一组板上地址）、进程号 0x2678 与 0x26E0、复位重开分页之后
//   的 STATUS 0x00000019（分页打开）；写访问页错误的 STATUS 0x0000003A 按页错误测试文档"写访问另置 bit5"的语义
//   推得（读档 0x1A 加写位），不是板上原值；栅栏号 42 取自视频页错误接口文档的同一行日志例句。
//   判据见 docs/video/platform/diagnostics/testing.md 的用例表。
// =====================================================================================================================

void
TestVidDiagEtw (void)
{
  RKG_ETW_VID_JOB_FAIL Jf;
  RKG_ETW_VID_RST      Rs;
  RKG_ETW_VID_MMU_FLT  Mf;
  uint32_t             V;

  Section("VID-PLAT-DIAG etw");

  // 1. 关键字位：视频取下一个空闲位 0x80，与已有的七位互不重叠，全体位 0xff 包含它
  Check(RKG_ETW_KW_VIDEO == 0x00000080u &&
        (RKG_ETW_KW_VIDEO & (RKG_ETW_KW_RESET | RKG_ETW_KW_FAULT | RKG_ETW_KW_FW | RKG_ETW_KW_PREEMPT |
                             RKG_ETW_KW_PAGING | RKG_ETW_KW_FLIP | RKG_ETW_KW_CONTROL)) == 0u &&
        RKG_ETW_KW_ALL == 0x000000ffu && (RKG_ETW_KW_ALL & RKG_ETW_KW_VIDEO) != 0u,
        "the video keyword is the next free bit 0x80, disjoint from the seven existing bits, and 0xff (all) includes it");

  // 2. VideoJobFailed：字段与失败行同一组输入。开发板实测：硬件超时的作业以 0x380 = 0x00000023 结束，判定 timeout
  RkgEtwVidJobFailFill(RKG_VID_NODE_DECODE, RKG_VID_JOB_TIMEOUT, 42u, 0x00000023u, &Jf);
  Check(Jf.Node == RKG_VID_NODE_DECODE && Jf.Fence == 42u && Jf.Reason == RKG_VID_JOB_TIMEOUT &&
        Jf.Vdec0 == 0x00000023u,
        "board-measured hardware timeout (0x380 = 0x23): Node 1, Fence 42, Reason = the verdict, Vdec0 verbatim");
  Check(strcmp(RkgVidJobVerdictName(Jf.Reason), "timeout") == 0,
        "Reason shares the log line's verdict name (timeout)");

  // 3. 原因值的换算：判定值 0～4 原样进事件，越界的判定值折叠成 5（日志行对越界判定输出 "?"）
  for (V = 0u; V <= 4u; V++) {
    RkgEtwVidJobFailFill(RKG_VID_NODE_DECODE, V, 1u, 0u, &Jf);
    if (Jf.Reason != V) {
      break;
    }
  }
  Check(V == 5u, "every in-range verdict (none, done, fail, timeout, page fault) passes through unchanged");
  RkgEtwVidJobFailFill(RKG_VID_NODE_DECODE, 5u, 1u, 0u, &Jf);
  Check(Jf.Reason == RKG_ETW_VID_RSN_OUT_OF_RANGE && Jf.Reason == 5u,
        "verdict 5 (one past the last verdict) folds to RKG_ETW_VID_RSN_OUT_OF_RANGE");
  RkgEtwVidJobFailFill(RKG_VID_NODE_DECODE, 0xFFFFFFFFu, 1u, 0u, &Jf);
  Check(Jf.Reason == RKG_ETW_VID_RSN_OUT_OF_RANGE,
        "verdict 0xFFFFFFFF folds to the same out-of-range value");

  // 4. VideoEngineReset：字段与复位完成行同一组输入。开发板实测：第一次页错误复位软复位与硬复位各一次，
  //    重开分页之后作业开始前两组 STATUS 是 0x00000019（分页打开）
  RkgEtwVidEngineResetFill(RKG_VID_NODE_DECODE, 1u, 1u, 0x00000019u, 0x00000019u, &Rs);
  Check(Rs.Node == RKG_VID_NODE_DECODE && Rs.Soft == 1u && Rs.Hard == 1u &&
        Rs.Status0 == 0x00000019u && Rs.Status1 == 0x00000019u,
        "board-measured: the first page-fault reset counts Soft 1 Hard 1, both STATUS read 0x19 after the reopen");
  // 0xFFFFFFFF 是 vidMmuSnap 在视频不在运行或窗口没有映射时填的"未读到"标记：原样进事件，与完成行同值
  RkgEtwVidEngineResetFill(RKG_VID_NODE_DECODE, 0u, 1u, 0xFFFFFFFFu, 0xFFFFFFFFu, &Rs);
  Check(Rs.Soft == 0u && Rs.Hard == 1u && Rs.Status0 == 0xFFFFFFFFu && Rs.Status1 == 0xFFFFFFFFu,
        "the not-read marker 0xFFFFFFFF passes through verbatim (the log line prints ffffffff for it)");

  // 5. VideoMmuFault：字段与页错误行同一组输入。开发板实测：故障地址 0x004BF000、进程号 0x2678 与读访问的页错误
  //    STATUS 0x0000001A（第 6 条用进程号 0x26E0 的同一档输入）；写访问的 STATUS 0x0000003A 按 bit5 语义推得；
  //    组号 0；栅栏号取接口文档例句的 42
  RkgEtwVidMmuFaultFill(0u, 0x004BF000u, 1u, 0x0000003Au, 0x2678u, 42u, &Mf);
  Check(Mf.Group == 0u && Mf.Iova == 0x004BF000u && Mf.Write == 1u && Mf.Status == 0x0000003Au &&
        Mf.Pid == 0x2678u && Mf.Fence == 42u,
        "write fault (STATUS 0x3A = the board-measured read fault 0x1A plus write bit5; addr 0x004BF000 and pid "
        "0x2678 board-measured): fields verbatim, Write = 1");
  RkgEtwVidMmuFaultFill(1u, 0x004BF000u, 0u, 0x0000001Au, 0x26E0u, 43u, &Mf);
  Check(Mf.Group == 1u && Mf.Write == 0u && Mf.Status == 0x0000001Au && Mf.Pid == 0x26E0u,
        "a read fault (STATUS 0x1A, board-measured per the page-fault test inputs, pid 0x26E0): Write = 0, group 1 "
        "passes through");

  // 6. 越界输入：Write 非 0 归一成 1（与日志行 " write"/" read" 的选择一致）；组号与 STATUS 原样进事件——
  //    事件必须与日志行同值，越界的组号不折叠
  RkgEtwVidMmuFaultFill(2u, 0u, 0xFFu, 0xFFFFFFFFu, 0u, 0u, &Mf);
  Check(Mf.Write == 1u && Mf.Group == 2u && Mf.Status == 0xFFFFFFFFu,
        "out-of-range inputs: Write 0xFF normalizes to 1 (the log prints \" write\"), group 2 and STATUS pass through");
}

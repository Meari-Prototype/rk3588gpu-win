// test_power.c：hosttest_hrx 的用例之一，覆盖上电与下电——步骤表与执行器、DDC 复位、5V 去抖与 5V 检测脚的
//   配置、子模块与 PHY 的步骤表、HPD 后的采样时刻表。HRX-CAP-CTRL-HPD 一段末尾讲的 HPD 读改写一节在 test_edid.c。
// 各组的说明见下面"单测组"一段。本文件单独编译，同 test/hosttest_hrx.c、其余 test/hrx/test_*.c 与 hdmirx、driver
//   下的 4 份源文件链接成 hosttest_hrx.exe（test/run-hrx.ps1）；节的先后由 hosttest_hrx.c 的 main 决定。
//   跨文件共用的类型、夹具与各节入口在 hosttest_hrx.h 声明；只在本文件用到的辅助保持 static。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（原 test/hosttest_hrx.c 文件头的对应段落）：
// - HRX-CAP-CTRL-PWR（上电与下电的步骤表与执行器，hrx_calc.h）：步骤表逐项与
//   controller/design.md 的"上电步骤表""下电步骤表"对照（偏移、写值含写使能、回读核对）；
//   执行器在模拟寄存器上运行（CRU/GRF/IOC 的高 16 位写使能语义，接收控制器寄存器整字写）。
//   输入：
//   初始寄存器取 platform.md"开发板读数"的 Armbian 一组（PMU1CRU、IOC、VO1_GRF 该组没有
//   读数，按该节说明取 0）；第 16、18 步跳过的分支用设想输入（PCLK_VO1GRF 已打开）；
//   回读不符与恢复失败的注入值是设想值（核对期望值按掩码取反）。
// - HRX-CAP-CTRL-HPD（5V 去抖，hrx_calc.h 的 HrxFiveVDebounce）：间隔 1 ms 采样 10 次、
//   至少 7 次为 0 判"有 5V"（controller/design.md"5V 检测"），覆盖 7 次与 6 次低电平的
//   边界与全低、全高、乱序 7 次低；采样值是设想值（开发板实测只有单次电平：platform.md
//   "开发板读数"Windows 一组的 GPIO2 0x070 = 0xFF1137CB，bit15 = 0，已在 test_res.c 的
//   decode: Windows 组核对）。五种接线（没接、回接第二个口的下电与上电、拔下的上电中与
//   下电）实测 10 次采样全是低，本组逐行输入并核对去抖的结论。5V 检测脚的配置序列
//   （hrx_calc.h 的 HrxBuildFiveVPinPlan）用开发板实测的寄存器读数核对：
//   BUS_IOC 0x04C = 0x00000099、VCCIO3_5_IOC 0x124 = 0x00005F7F（B7 为下拉），
//   写入后 0x124 = 0x00001F7F（B7 不上拉不下拉）。HPD 的读改写用开发板实测的
//   SCDC_CONFIG 0x00001000 核对：掩码 2 把 HPDLOW 置 1 得 0x1002、清 0 得 0x1000，
//   bit0 POWERPROVIDED 与 bit12 保留；位号 1 当掩码会改到 bit0（0x1001）。
#include "hosttest_hrx.h"

// =====================================================================================================================
// 上电与下电的步骤表与执行器（HRX-CAP-CTRL-PWR）：模拟寄存器 + 回调记录
// =====================================================================================================================

// 模拟寄存器的一项：块下标、块内偏移、当前值。
typedef struct {
  uint32_t Block;
  uint32_t Offset;
  uint32_t Value;
} SimRegEntry;

// 模拟寄存器的初始值：platform.md"开发板读数"的 Armbian 一组（快照单测同一来源）。
// PMU1CRU、IOC、VO1_GRF 该组没有读数，按该节说明取 0（VO1_GRF 在上电前门关读不到）。
// PHY_CONFIG 取上电后的读数 0x103（bit0 PHY_RESET、bit1 PHY_PDDQ、bit8 HDMI_DISABLE 都是 1）。
static const SimRegEntry PowerInit[] = {
  { HRX_BLOCK_CONTROLLER, 0x00C0u, 0x00000103u },
  { HRX_BLOCK_PMU1,    0x150u,  0x00000441u },
  { HRX_BLOCK_PMU1,    0x290u,  0xFEDF0001u },
  { HRX_BLOCK_CRU,     0x500u,  0x00001140u },
  { HRX_BLOCK_CRU,     0x8ECu,  0x0000D048u },
  { HRX_BLOCK_CRU,     0x8F4u,  0x00002000u },
  { HRX_BLOCK_CRU,     0x904u,  0x000000FFu },
  { HRX_BLOCK_CRU,     0xAECu,  0x00000000u },
  { HRX_BLOCK_CRU,     0xAF4u,  0x00000000u },
  { HRX_BLOCK_PMU1CRU, 0x33Cu,  0x00000000u },
  { HRX_BLOCK_PMU1CRU, 0x810u,  0x00000000u },
  { HRX_BLOCK_BUS_IOC, 0x078u,  0x00000000u },
  { HRX_BLOCK_BUS_IOC, 0x07Cu,  0x00000000u },
  { HRX_BLOCK_BUS_IOC, 0x213Cu, 0x00000000u },
  { HRX_BLOCK_VO1_GRF, 0x008u,  0x00000000u },
  { HRX_BLOCK_BUS_IOC, 0x223Cu, 0x00000000u },   // VCCIO3_5_IOC 0x23C：Windows 下开发板实测 0x00000000
};
#define POWER_INIT_COUNT ((int)(sizeof(PowerInit) / sizeof(PowerInit[0])))
#define SIM_REG_MAX 24
#define SIM_LOG_MAX 48
#define SIM_WAIT_MAX 8

typedef struct {
  SimRegEntry Reg[SIM_REG_MAX];
  int         RegCount;
  SimRegEntry Log[SIM_LOG_MAX];    // 收到的写入（原样含写使能高位），按执行顺序
  int         LogCount;
  uint32_t    WaitUs[SIM_WAIT_MAX];
  int         WaitCount;
  int         BeforeCount;         // 每步之前的通知次数
  // 注入一：这一笔（块、偏移、写值）之后的下一次读返回错值——覆盖写步回读不符。
  int         FaultWriteOn;
  uint32_t    FaultBlock;
  uint32_t    FaultOffset;
  uint32_t    FaultWriteVal;
  // 注入二：第 N 次读之后全部读返回错值——覆盖上电第 19 步（"能否访问"）的注入。
  int         ArmAfterReads;
  uint32_t    FaultReadVal;        // 注入的读数
  int         ReadCount;
  int         FaultPending;
  int         FaultAllReads;
} SimState;

static void
SimInit (SimState *s)
{
  memset(s, 0, sizeof(*s));
  s->RegCount = POWER_INIT_COUNT;
  memcpy(s->Reg, PowerInit, sizeof(PowerInit));
}

static SimRegEntry *
SimFind (SimState *s, uint32_t Block, uint32_t Offset)
{
  int i;

  for (i = 0; i < s->RegCount; i++) {
    if (s->Reg[i].Block == Block && s->Reg[i].Offset == Offset) {
      return &s->Reg[i];
    }
  }
  return NULL;
}

static uint32_t
SimReadCb (void *Cookie, uint32_t Block, uint32_t Offset)
{
  SimState *s = (SimState *)Cookie;

  if (s->FaultPending) {
    s->FaultPending = 0;
    return s->FaultReadVal;
  }
  if (s->FaultAllReads) {
    return s->FaultReadVal;
  }
  s->ReadCount++;
  if (s->ArmAfterReads != 0 && s->ReadCount > s->ArmAfterReads) {
    return s->FaultReadVal;          // 写步回读之后的读（第 19 步的重读）注入错值
  }
  {
    SimRegEntry *r = SimFind(s, Block, Offset);
    return r != NULL ? r->Value : 0u;
  }
}

static void
SimWriteCb (void *Cookie, uint32_t Block, uint32_t Offset, uint32_t Value)
{
  SimState    *s = (SimState *)Cookie;
  SimRegEntry *r = SimFind(s, Block, Offset);
  uint32_t     mask = Value >> 16;   // CRU/GRF/IOC 的写使能：高 16 位为 1 的位才写入

  if (s->LogCount < SIM_LOG_MAX) {
    s->Log[s->LogCount].Block = Block;
    s->Log[s->LogCount].Offset = Offset;
    s->Log[s->LogCount].Value = Value;
    s->LogCount++;
  }
  if (s->FaultWriteOn && s->FaultBlock == Block && s->FaultOffset == Offset && s->FaultWriteVal == Value) {
    s->FaultPending = 1;             // 下一读（本步的回读）返回错值
  }
  if (r == NULL) {
    if (s->RegCount >= SIM_REG_MAX) {
      return;
    }
    r = &s->Reg[s->RegCount++];
    r->Block = Block;
    r->Offset = Offset;
    r->Value = 0u;
  }
  if (Block == HRX_BLOCK_CONTROLLER) {
    // 接收控制器的寄存器没有写使能（registers.md"访问规则"）：整字写入。
    r->Value = Value;
  } else {
    r->Value = (r->Value & ~mask) | (Value & mask);
  }
}

static void
SimWaitCb (void *Cookie, uint32_t Us)
{
  SimState *s = (SimState *)Cookie;

  if (s->WaitCount < SIM_WAIT_MAX) {
    s->WaitUs[s->WaitCount++] = Us;
  }
}

static void
SimBeforeCb (void *Cookie, uint32_t Num)
{
  SimState *s = (SimState *)Cookie;

  (void)Num;
  s->BeforeCount++;
}

static const HRX_STEP_CALLBACKS SimCb = { SimReadCb, SimWriteCb, SimWaitCb, SimBeforeCb };

// 全部寄存器是否都回到初始值（回退与下电的判据）。
static int
SimMatchesInit (const SimState *s)
{
  int i;

  if (s->RegCount != POWER_INIT_COUNT) {
    return 0;
  }
  for (i = 0; i < s->RegCount; i++) {
    if (s->Reg[i].Block != PowerInit[i].Block || s->Reg[i].Offset != PowerInit[i].Offset ||
        s->Reg[i].Value != PowerInit[i].Value) {
      return 0;
    }
  }
  return 1;
}

// 上电前快照（"真实输入"的 Armbian 组：常开域九项已读、VO1_GRF 未读；跳步分支的设想
// 输入另行给定 CLKGATE_CON(59) 与 VO1_GRF 0x008 的读数）。
static HRX_SNAPSHOT
MakePowerSnap (uint32_t Clkgate59, uint32_t Vo1Grf008, int Vo1Read)
{
  uint32_t     v[HRX_SNAP_COUNT];
  uint32_t     mask = 0x0007FFFFu;   // 已读：PMU1（0..1）、CRU（2..16）、PMU1CRU（17..18）
  HRX_SNAPSHOT s;

  memset(v, 0, sizeof(v));
  v[HRX_SNAP_PMU1_150] = 0x00000441u;
  v[HRX_SNAP_PMU1_290] = 0xFEDF0001u;
  v[HRX_SNAP_CLKSEL_128] = 0x00001140u;
  v[HRX_SNAP_CLKGATE_59] = Clkgate59;
  v[HRX_SNAP_CLKGATE_61] = 0x00002000u;
  v[HRX_SNAP_CLKGATE_65] = 0x000000FFu;
  v[HRX_SNAP_VO1_GRF_008] = Vo1Grf008;
  if (Vo1Read) {
    mask |= (1u << HRX_SNAP_VO1_GRF_008);
  }
  s = MakeSnap(v, mask, 1u);
  return s;
}

// 步骤表的一项与期望逐字段比较（偏移、写值含写使能、回读核对的掩码与期望值、名字）。
// 延时步以 WantWrite 传微秒数。
static void
CheckStep (const HRX_PWR_PLAN *Plan, int Idx, uint32_t WantNum, uint32_t WantKind, uint32_t WantBlock,
           uint32_t WantOffset, uint32_t WantWrite, uint32_t WantMask, uint32_t WantRd, const char *WantName)
{
  const HRX_PWR_STEP *s = &Plan->Step[Idx];
  int same = s->Kind == WantKind && s->Num == WantNum && (uint32_t)s->Block == WantBlock &&
             (uint32_t)s->Offset == WantOffset && s->RdMask == WantMask && s->RdValue == WantRd;

  if (WantKind == HRX_STEP_WRITE) {
    same = same && s->Write == WantWrite && s->Name != NULL && strcmp(s->Name, WantName) == 0;
  } else if (WantKind == HRX_STEP_UPDATE) {
    same = same && s->Write == 0u && s->Name != NULL && strcmp(s->Name, WantName) == 0;
  } else if (WantKind == HRX_STEP_DELAY) {
    same = same && s->Us == WantWrite;
  }
  Check(same, "step %u: block %u offset 0x%03X write 0x%08X, check mask 0x%X expect 0x%X",
        WantNum, WantBlock, WantOffset, WantWrite, WantMask, WantRd);
}

// 上电步骤表与 design.md 的"上电步骤表"逐项对照（21 步，Armbian 输入下第 16、18 步在场）。
void
TestPowerOnPlan (void)
{
  HRX_SNAPSHOT snap = MakePowerSnap(0x0000D048u, 0u, 0);
  HRX_PWR_PLAN plan;

  Section("power-on plan");
  HrxBuildPowerOnPlan(&snap, &plan);
  Check(plan.Count == 21u && HRX_PWR_STEP_MAX == 21u, "Armbian input (PCLK_VO1GRF closed): all 21 steps present");
  Check(plan.Step[0].Num == 1u && plan.Step[15].Num == 16u && plan.Step[16].Num == 17u &&
        plan.Step[17].Num == 18u && plan.Step[18].Num == 19u && plan.Step[19].Num == 20u &&
        plan.Step[20].Num == 21u,
        "step numbers keep the design numbering when nothing is skipped");
  CheckStep(&plan, 0,  1, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x500, 0x1F801100u, 0x1F80u, 0x1100u, "CLKSEL_CON(128)");
  CheckStep(&plan, 1,  2, HRX_STEP_WRITE, HRX_BLOCK_PMU1CRU, 0x33C, 0x007F0000u, 0x7Fu, 0u, "PMU_CLKSEL_CON(15)");
  CheckStep(&plan, 2,  3, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x00020000u, 0x2u, 0u, "CLKGATE_CON(59)");
  CheckStep(&plan, 3,  4, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8F4, 0x0E000000u, 0xE00u, 0u, "CLKGATE_CON(61)");
  CheckStep(&plan, 4,  5, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x904, 0x01000000u, 0x100u, 0u, "CLKGATE_CON(65)");
  CheckStep(&plan, 5,  6, HRX_STEP_WRITE, HRX_BLOCK_PMU1CRU, 0x810, 0x08000000u, 0x800u, 0u, "PMU_CLKGATE_CON(4)");
  CheckStep(&plan, 6,  7, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000E00u, 0xE00u, 0xE00u, "SOFTRST_CON(61)");
  CheckStep(&plan, 7,  8, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800080u, 0x80u, 0x80u, "SOFTRST_CON(59)");
  CheckStep(&plan, 8,  9, HRX_STEP_DELAY, 0, 0, 150u, 0, 0, "");
  CheckStep(&plan, 9,  10, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000000u, 0xE00u, 0u, "SOFTRST_CON(61)");
  CheckStep(&plan, 10, 11, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800000u, 0x80u, 0u, "SOFTRST_CON(59)");
  CheckStep(&plan, 11, 12, HRX_STEP_DELAY, 0, 0, 150u, 0, 0, "");
  CheckStep(&plan, 12, 13, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x078, 0xFFF05550u, 0xFFF0u, 0x5550u, "BUS_IOC 0x078");
  CheckStep(&plan, 13, 14, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x07C, 0x000F0005u, 0xFu, 0x5u, "BUS_IOC 0x07C");
  CheckStep(&plan, 14, 15, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x213C, 0x03FC0000u, 0x3FCu, 0u, "VCCIO3_5_IOC 0x13C");
  CheckStep(&plan, 15, 16, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x10000000u, 0x1000u, 0u, "CLKGATE_CON(59)");
  CheckStep(&plan, 16, 17, HRX_STEP_WRITE, HRX_BLOCK_VO1_GRF, 0x008, 0x00060006u, 0x6u, 0x6u, "VO1_GRF 0x008");
  CheckStep(&plan, 17, 18, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x10001000u, 0x1000u, 0x1000u, "CLKGATE_CON(59)");
  Check(plan.Step[18].Kind == HRX_STEP_ACCESS && plan.Step[18].Num == 19u,
        "step 19 re-reads the access registers and re-checks access");
  CheckStep(&plan, 19, 20, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0xC0, 0u, 0x3u, 0u, "PHY_CONFIG");
  Check(plan.Step[19].RdMask == HRX_CTRL_PHY_WAKE_MASK && HRX_CTRL_PHY_WAKE_MASK == 0x3u,
        "step 20 clears PHY_RESET (bit 0) and PHY_PDDQ (bit 1), leaving HDMI_DISABLE (bit 8) alone");
  CheckStep(&plan, 20, 21, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x223C, 0x000C000Cu, 0xCu, 0xCu, "VCCIO3_5_IOC 0x23C");

  // 第 16、18 步跳过（设想输入：PCLK_VO1GRF 已打开，CLKGATE_CON(59) bit12 = 0）：
  // 19 步，编号保留 17、19、20 与 21，没有开关门的两笔写，第 17 步仍写固定值。
  {
    HRX_SNAPSHOT snapOpen = MakePowerSnap(0x0000C048u, 0u, 1);
    HRX_PWR_PLAN planOpen;

    HrxBuildPowerOnPlan(&snapOpen, &planOpen);
    Check(planOpen.Count == 19u, "PCLK_VO1GRF open: steps 16 and 18 skipped (19 steps)");
    Check(planOpen.Step[15].Num == 17u && planOpen.Step[16].Num == 19u && planOpen.Step[17].Num == 20u &&
          planOpen.Step[18].Num == 21u,
          "skip keeps the numbering of steps 17, 19, 20 and 21");
    CheckStep(&planOpen, 15, 17, HRX_STEP_WRITE, HRX_BLOCK_VO1_GRF, 0x008, 0x00060006u, 0x6u, 0x6u,
              "VO1_GRF 0x008");
    CheckStep(&planOpen, 17, 20, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0xC0, 0u, 0x3u, 0u, "PHY_CONFIG");
    CheckStep(&planOpen, 18, 21, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x223C, 0x000C000Cu, 0xCu, 0xCu,
              "VCCIO3_5_IOC 0x23C");
  }
}

// 恢复步骤表与 design.md 的"下电步骤表"对照：相反顺序、复位先置位再恢复、
// 临时开关 PCLK_VO1GRF、快照值原样恢复。
void
TestPowerOffPlan (void)
{
  HRX_SNAPSHOT snap = MakePowerSnap(0x0000D048u, 0u, 0);
  HRX_PWR_PLAN plan;

  Section("power-off plan");
  HrxBuildPowerOffPlan(&snap, 20u, 1, &plan);
  Check(plan.Count == 18u, "full recovery: 18 steps (17 writes and one 150 us wait)");
  CheckStep(&plan, 0,  1, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0xC0, 0u, 0x3u, 0x3u, "PHY_CONFIG");
  CheckStep(&plan, 1,  2, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x10000000u, 0x1000u, 0u, "CLKGATE_CON(59)");
  CheckStep(&plan, 2,  3, HRX_STEP_WRITE, HRX_BLOCK_VO1_GRF, 0x008, 0x00060000u, 0x6u, 0u, "VO1_GRF 0x008");
  CheckStep(&plan, 3,  4, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x10001000u, 0x1000u, 0x1000u, "CLKGATE_CON(59)");
  CheckStep(&plan, 4,  5, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x213C, 0x03FC0000u, 0x3FCu, 0u, "VCCIO3_5_IOC 0x13C");
  CheckStep(&plan, 5,  6, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x07C, 0x000F0000u, 0xFu, 0u, "BUS_IOC 0x07C");
  CheckStep(&plan, 6,  7, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x078, 0xFFF00000u, 0xFFF0u, 0u, "BUS_IOC 0x078");
  CheckStep(&plan, 7,  8, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000E00u, 0xE00u, 0xE00u, "SOFTRST_CON(61)");
  CheckStep(&plan, 8,  9, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800080u, 0x80u, 0x80u, "SOFTRST_CON(59)");
  CheckStep(&plan, 9,  10, HRX_STEP_DELAY, 0, 0, 150u, 0, 0, "");
  CheckStep(&plan, 10, 11, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800000u, 0x80u, 0u, "SOFTRST_CON(59)");
  CheckStep(&plan, 11, 12, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000000u, 0xE00u, 0u, "SOFTRST_CON(61)");
  CheckStep(&plan, 12, 13, HRX_STEP_WRITE, HRX_BLOCK_PMU1CRU, 0x810, 0x08000000u, 0x800u, 0u, "PMU_CLKGATE_CON(4)");
  CheckStep(&plan, 13, 14, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x904, 0x01000000u, 0x100u, 0u, "CLKGATE_CON(65)");
  CheckStep(&plan, 14, 15, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8F4, 0x0E000000u, 0xE00u, 0u, "CLKGATE_CON(61)");
  CheckStep(&plan, 15, 16, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x00020000u, 0x2u, 0u, "CLKGATE_CON(59)");
  CheckStep(&plan, 16, 17, HRX_STEP_WRITE, HRX_BLOCK_PMU1CRU, 0x33C, 0x007F0000u, 0x7Fu, 0u, "PMU_CLKSEL_CON(15)");
  CheckStep(&plan, 17, 18, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x500, 0x1F801100u, 0x1F80u, 0x1100u, "CLKSEL_CON(128)");

  // 下电（N = 21）：第 21 步最先恢复——两脚的施密特位清 0（上电前的开发板实测值），其后与
  // N = 20 的 18 步相同。
  {
    HRX_PWR_PLAN p20 = plan;
    int          i;
    int          same = 1;

    HrxBuildPowerOffPlan(&snap, 21u, 1, &plan);
    Check(plan.Count == 19u, "full power-off (N = 21): 19 steps, the Schmitt restore first");
    CheckStep(&plan, 0, 1, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x223C, 0x000C0000u, 0xCu, 0u, "VCCIO3_5_IOC 0x23C");
    for (i = 0; i < 18; i++) {
      const HRX_PWR_STEP *a = &plan.Step[i + 1];
      const HRX_PWR_STEP *b = &p20.Step[i];
      if (a->Kind != b->Kind || a->Block != b->Block || a->Offset != b->Offset || a->Write != b->Write ||
          a->RdMask != b->RdMask || a->RdValue != b->RdValue) {
        same = 0;
      }
    }
    Check(same, "after the Schmitt restore, N = 21 recovers exactly the N = 20 steps in the same order");
    // 控制器不可访问：PHY_CONFIG 不恢复，IOC 里的施密特位照样恢复。
    HrxBuildPowerOffPlan(&snap, 21u, 0, &plan);
    Check(plan.Count == 18u && (uint32_t)plan.Step[0].Offset == 0x223Cu && plan.Step[1].Offset == 0x8ECu,
          "N = 21 without access: 18 steps, Schmitt restore first, then the gate (no PHY_CONFIG)");
  }

  // 控制器不可访问（上电早步失败后的回退、或下电时撤销 HPD 被"能否访问"拒绝）：
  // 恢复表不含 PHY_CONFIG 的读改步，范围是第 1～18 步（CRU、IOC、GRF）。
  HrxBuildPowerOffPlan(&snap, 20u, 0, &plan);
  Check(plan.Count == 17u, "no access: recovery has 17 steps (steps 1..18 only)");
  Check(plan.Step[0].Kind == HRX_STEP_WRITE && plan.Step[0].Offset == 0x8ECu,
        "no access: the first recovery step is the PCLK_VO1GRF gate, not PHY_CONFIG");
  {
    int i;
    int noPhy = 1;
    for (i = 0; i < (int)plan.Count; i++) {
      if (plan.Step[i].Kind == HRX_STEP_UPDATE && plan.Step[i].Offset == 0x00C0u) {
        noPhy = 0;
      }
    }
    Check(noPhy, "no access: no PHY_CONFIG step is generated");
  }

  // 判定层：接收控制器窗口未映射时，即使"能否访问"通过也不允许恢复 PHY_CONFIG——该步的
  // 读改写会读到 0、写 0，回读核对的期望值 0x3 不可能满足，恢复会误报失败。
  {
    HRX_GATE_CHECK ok = HrxGateCheckOk();
    HRX_GATE_CHECK gates = HrxGateCheckFail(HRX_ACC_ITEM_GATES, HRX_SNAP_CLKGATE_61,
                                            HRX_GATE_PCLK_HDMIRX_BIT, 0xFFFFFFFFu);

    Check(HrxPhyRestoreAllowed(0, &ok) == 0,
          "window unmapped: PHY restore not allowed even when the access check passes");
    Check(HrxPhyRestoreAllowed(1, &ok) == 1,
          "window mapped and access passes: PHY restore allowed");
    Check(HrxPhyRestoreAllowed(1, &gates) == 0 && HrxPhyRestoreAllowed(0, &gates) == 0,
          "access check fails: PHY restore not allowed whether the window is mapped or not");
  }

  // 第 19 步（"能否访问"）失败：没有写 PHY_CONFIG，恢复表与第 18 步失败时相同（17 步）。
  HrxBuildPowerOffPlan(&snap, 19u, 1, &plan);
  Check(plan.Count == 17u && plan.Step[0].Kind == HRX_STEP_WRITE && plan.Step[0].Offset == 0x8ECu,
        "recovery for step 19 (access check only) has no PHY step: 17 steps, first is the gate");

  // 部分恢复（上电第 13 步失败）：只含第 1～13 步的字段——没有第 15、17 步的三个寄存器。
  HrxBuildPowerOffPlan(&snap, 13u, 1, &plan);
  Check(plan.Count == 12u, "recovery for steps 1..13 has 12 steps");
  Check((uint32_t)plan.Step[0].Block == HRX_BLOCK_BUS_IOC && (uint32_t)plan.Step[0].Offset == 0x078u,
        "first restore is the last written field (BUS_IOC 0x078, reverse order)");
  {
    int i;
    int clean = 1;
    for (i = 0; i < (int)plan.Count; i++) {
      if ((plan.Step[i].Block == HRX_BLOCK_BUS_IOC &&
           (plan.Step[i].Offset == 0x07C || plan.Step[i].Offset == 0x213C)) ||
          plan.Step[i].Block == HRX_BLOCK_VO1_GRF) {
        clean = 0;
      }
    }
    Check(clean, "recovery for steps 1..13 touches none of the step-15/17 registers");
  }
}

// DDC 最小复位：四根接收控制器复位与 DDC 恢复项，不关电源域，不改显示输出。
void
TestDdcResetPlan (void)
{
  HRX_PWR_PLAN plan;
  HRX_STEP_RESULT res;
  SimState sim;

  Section("ddc reset plan");
  HrxBuildDdcResetPlan(&plan);
  Check(plan.Count == HRX_DDC_RESET_PLAN_STEPS && plan.Count == 13u && HRX_PWR_STEP_MAX >= plan.Count,
        "DDC reset has 13 steps and fits the shared power-step executor");
  CheckStep(&plan, 0, 1, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000E00u, 0xE00u, 0xE00u, "SOFTRST_CON(61)");
  CheckStep(&plan, 1, 2, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800080u, 0x80u, 0x80u, "SOFTRST_CON(59)");
  CheckStep(&plan, 2, 3, HRX_STEP_DELAY, 0, 0, 150u, 0, 0, "");
  CheckStep(&plan, 3, 4, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000000u, 0xE00u, 0u, "SOFTRST_CON(61)");
  CheckStep(&plan, 4, 5, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800000u, 0x80u, 0u, "SOFTRST_CON(59)");
  CheckStep(&plan, 5, 6, HRX_STEP_DELAY, 0, 0, 150u, 0, 0, "");
  Check(plan.Step[6].Kind == HRX_STEP_ACCESS && plan.Step[6].Num == 7u,
        "step 7 rechecks receiver access after all four resets are released");
  CheckStep(&plan, 7, 8, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0xC0, 0u, 0x3u, 0u, "PHY_CONFIG");
  CheckStep(&plan, 8, 9, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x223C, 0x000C000Cu, 0xCu, 0xCu,
            "VCCIO3_5_IOC 0x23C");
  CheckStep(&plan, 9, 10, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0x2F0, 0u, 0x6u, 0x2u, "HDCP2_CONFIG");
  CheckStep(&plan, 10, 11, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0x164, 0u, 0xFFFFu, 0x8015u,
            "I2C_SLAVE_CONFIG1");
  CheckStep(&plan, 11, 12, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0x5C0, 0u, 0xFFu, 1u,
            "SCDC_REGBANK_CONFIG0");
  CheckStep(&plan, 12, 13, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0x4428, 0u, 0x1FFu, 0x50u,
            "DMA_CONFIG11");

  SimInit(&sim);
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 0u && res.DoneSteps == 13u && sim.WaitCount == 2 &&
        sim.WaitUs[0] == 150u && sim.WaitUs[1] == 150u,
        "all 13 reset steps pass with two 150 us reset waits");
  Check(SimFind(&sim, HRX_BLOCK_CRU, 0xAF4u)->Value == 0u &&
        SimFind(&sim, HRX_BLOCK_CRU, 0xAECu)->Value == 0u &&
        SimFind(&sim, HRX_BLOCK_CRU, 0x500u)->Value == 0x00001140u &&
        SimFind(&sim, HRX_BLOCK_PMU1, 0x150u)->Value == 0x00000441u,
        "axi/apb/ref/biu are released; clocks and PD_VO1 are not changed");
  Check(SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x00C0u)->Value == 0x00000100u &&
        SimFind(&sim, HRX_BLOCK_BUS_IOC, 0x223Cu)->Value == 0x0000000Cu &&
        SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x02F0u)->Value == 0x00000002u,
        "PHY is awake, Schmitt inputs are on and HDCP2 override is restored");
  Check(SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x0164u)->Value == 0x00008015u &&
        SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x05C0u)->Value == 1u &&
        SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x4428u)->Value == 0x50u,
        "SDA holds, SCDC version, slave 0x50 and idle EDID read/write enables are restored");
  SimInit(&sim);
  sim.FaultWriteOn = 1;
  sim.FaultBlock = HRX_BLOCK_CRU;
  sim.FaultOffset = 0xAF4u;
  sim.FaultWriteVal = 0x0E000000u;
  sim.FaultReadVal = 0x00000E00u;
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 4u && res.DoneSteps == 3u && SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x0164u) == NULL,
        "a reset-release readback failure stops at step 4 and never writes the DDC restore registers");
}

// 执行器在模拟寄存器上运行：全部成功、每一步回读不符、恢复中回读不符、第 19 步不通过。
void
TestPowerRun (void)
{
  HRX_SNAPSHOT   snap = MakePowerSnap(0x0000D048u, 0u, 0);
  HRX_PWR_PLAN   plan;
  HRX_PWR_PLAN   back;
  HRX_STEP_RESULT res;
  SimState       sim;
  int            i;

  Section("power run");
  // 全部成功：21 步、18 笔写（17 个写步加第 20 步的读改写）、两处 150 µs、每一步之前落盘通知。
  SimInit(&sim);
  HrxBuildPowerOnPlan(&snap, &plan);
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 0u && res.FailCount == 0u && res.DoneSteps == 21u,
        "all 21 steps pass on the Armbian state");
  Check(sim.WaitCount == 2 && sim.WaitUs[0] == 150u && sim.WaitUs[1] == 150u,
        "two 150 us waits (steps 9 and 12)");
  Check(sim.BeforeCount == 21, "persist notified before every step");
  // 每一笔写与步骤表逐项一致（块、偏移、写值含写使能）。第 20 步的读改写夹在第 18 步与
  // 第 21 步之间，比较时跳过它在记录里的那一笔。
  {
    int w = 0;
    int same = sim.LogCount == 18;
    for (i = 0; same && i < (int)plan.Count; i++) {
      if (plan.Step[i].Kind == HRX_STEP_UPDATE) {
        w++;
        continue;
      }
      if (plan.Step[i].Kind != HRX_STEP_WRITE) {
        continue;
      }
      same = w < sim.LogCount && sim.Log[w].Block == plan.Step[i].Block &&
             sim.Log[w].Offset == plan.Step[i].Offset && sim.Log[w].Value == plan.Step[i].Write;
      w++;
    }
    Check(same && w == 18, "every write matches its plan entry (block, offset, value with write-enable)");
  }
  Check(SimFind(&sim, HRX_BLOCK_BUS_IOC, 0x223Cu)->Value == 0x0000000Cu,
        "VCCIO3_5_IOC 0x23C: step 21 turns the Schmitt input on for SCL and SDA (bits 2..3)");
  // 写使能语义下的终值：选源分频、门控、复位、引脚复用与 GRF 位，其余位不动。
  Check(SimFind(&sim, HRX_BLOCK_CRU, 0x500u)->Value == 0x00001140u,
        "CLKSEL_CON(128): [12:7] = 0x22 (CPLL / 3), other bits unchanged");
  Check(SimFind(&sim, HRX_BLOCK_CRU, 0x8ECu)->Value == 0x0000D048u,
        "CLKGATE_CON(59): aclk_hdmirx_root opened (bit1), PCLK_VO1GRF closed again (bit12)");
  Check(SimFind(&sim, HRX_BLOCK_CRU, 0x8F4u)->Value == 0x00002000u &&
        SimFind(&sim, HRX_BLOCK_CRU, 0x904u)->Value == 0x000000FFu,
        "CLKGATE_CON(61)/(65): receiver gates 9..11 and bit8 written open, audio gate 13 untouched");
  Check(SimFind(&sim, HRX_BLOCK_CRU, 0xAECu)->Value == 0u && SimFind(&sim, HRX_BLOCK_CRU, 0xAF4u)->Value == 0u,
        "SOFTRST_CON(59)/(61): resets set and released again");
  Check(SimFind(&sim, HRX_BLOCK_BUS_IOC, 0x078u)->Value == 0x00005550u &&
        SimFind(&sim, HRX_BLOCK_BUS_IOC, 0x07Cu)->Value == 0x5u,
        "BUS_IOC 0x078/0x07C: GPIO3_D1..D4 muxed to function 5");
  Check(SimFind(&sim, HRX_BLOCK_BUS_IOC, 0x213Cu)->Value == 0u,
        "VCCIO3_5_IOC 0x13C: pulls cleared ([9:2] = 0)");
  Check(SimFind(&sim, HRX_BLOCK_VO1_GRF, 0x008u)->Value == 0x6u,
        "VO1_GRF 0x008: SCLIN/SDAIN masks set (bits 1..2)");
  Check(SimFind(&sim, HRX_BLOCK_PMU1CRU, 0x33Cu)->Value == 0u && SimFind(&sim, HRX_BLOCK_PMU1CRU, 0x810u)->Value == 0u,
        "PMU_CLKSEL_CON(15) [6:0] = 0 and PMU_CLKGATE_CON(4) bit11 = 0 (already at the target values)");
  Check(SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x00C0u)->Value == 0x00000100u,
        "PHY_CONFIG: PHY_RESET and PHY_PDDQ cleared (0x103 -> 0x100), HDMI_DISABLE (bit 8) kept");

  // 第 16、18 步跳过的运行（设想输入）：19 步、16 笔写，PCLK_VO1GRF 保持打开。
  // 模拟寄存器的初值照前提改：门开着（0x8EC bit12 = 0，其余仍为 Armbian 读数）。
  {
    HRX_SNAPSHOT   snapOpen = MakePowerSnap(0x0000C048u, 0u, 1);
    HRX_PWR_PLAN   planOpen;
    HRX_STEP_RESULT rOpen;

    HrxBuildPowerOnPlan(&snapOpen, &planOpen);
    SimInit(&sim);
    SimFind(&sim, HRX_BLOCK_CRU, 0x8ECu)->Value = 0x0000C048u;
    HrxRunSteps(&planOpen, &SimCb, &sim, 1, &rOpen);
    Check(rOpen.FailedNum == 0u && rOpen.DoneSteps == 19u && sim.LogCount == 16 && sim.WaitCount == 2,
          "skip run: 19 steps, 16 writes, two waits, no failures");
    Check(SimFind(&sim, HRX_BLOCK_CRU, 0x8ECu)->Value == 0x0000C048u,
          "PCLK_VO1GRF gate left open (bit12 untouched)");
    Check(SimFind(&sim, HRX_BLOCK_VO1_GRF, 0x008u)->Value == 0x6u,
          "VO1_GRF 0x008 still written to the fixed value");
    Check(SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x00C0u)->Value == 0x00000100u,
          "skip run: PHY is still taken out of reset (step 20 has no skip condition)");
    // 跳过分支的下电（设想输入）：快照中门开着，恢复不含临时开关的两步，VO1_GRF 恢复为快照值。
    HrxBuildPowerOffPlan(&snapOpen, 20u, 1, &planOpen);
    Check(planOpen.Count == 16u, "skip recovery: no temporary gate steps (16 steps)");
    Check((uint32_t)planOpen.Step[1].Block == HRX_BLOCK_VO1_GRF && planOpen.Step[1].Write == 0x00060000u,
          "skip recovery: VO1_GRF restored to the pre-power value, no gate writes");
  }

  // 只执行到第 16 步（设想输入：第 16 步成功、第 17 步之前中止）：恢复不含第 17 步的
  // 字段，但要把第 16 步打开的 PCLK_VO1GRF 关回去。
  {
    HRX_PWR_PLAN back16;

    HrxBuildPowerOffPlan(&snap, 16u, 1, &back16);
    Check(back16.Count == 15u, "recovery for steps 1..16 has 15 steps");
    Check((uint32_t)back16.Step[0].Block == HRX_BLOCK_CRU &&
          (uint32_t)back16.Step[0].Offset == 0x8ECu && back16.Step[0].Write == 0x10001000u,
          "recovery for steps 1..16 closes the gate opened by step 16 first");
  }

  // 每一个写步回读不符：执行器停在第一步不符处，报告步号、偏移、期望值与读数；
  // 对第 1～N 步恢复后，寄存器全部回到初始值。
  for (i = 0; i < (int)plan.Count; i++) {
    const HRX_PWR_STEP *s = &plan.Step[i];
    SimState       s2;
    HRX_STEP_RESULT r2;
    uint32_t       faultRead;

    if (s->Kind != HRX_STEP_WRITE) {
      continue;
    }
    faultRead = ~s->RdValue & s->RdMask;   // 设想注入值：核对位必不符
    SimInit(&s2);
    s2.FaultWriteOn = 1;
    s2.FaultBlock = s->Block;
    s2.FaultOffset = s->Offset;
    s2.FaultWriteVal = s->Write;
    s2.FaultReadVal = faultRead;
    HrxRunSteps(&plan, &SimCb, &s2, 1, &r2);
    Check(r2.FailedNum == s->Num && r2.FailedOffset == s->Offset && r2.Expected == s->RdValue &&
          r2.Read == faultRead && r2.DoneSteps == (uint32_t)i,
          "fault at step %u: stops there, reports num/offset/expected/read", s->Num);
    s2.FaultWriteOn = 0;                   // 恢复运行不带注入（恢复的写值可能与本步写值相同）
    s2.FaultPending = 0;
    HrxBuildPowerOffPlan(&snap, s->Num, 1, &back);
    HrxRunSteps(&back, &SimCb, &s2, 0, &r2);
    Check(r2.FailedNum == 0u && SimMatchesInit(&s2),
          "fault at step %u: recovery clean, registers back to the pre-power values", s->Num);
  }

  // 第 19 步（"能否访问"）不通过：报告步号 19 与判定的第一项，全部字段恢复。
  SimInit(&sim);
  sim.ArmAfterReads = 16;                  // 16 笔写的回读之后（第 19 步的重读）开始注入
  sim.FaultReadVal = 0xFFFFFFFFu;
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 19u && res.FailedOffset == 0u && res.Expected == HRX_ACC_ITEM_POWER &&
        res.Read == 0xFFFFFFFFu,
        "fault at step 19: access check fails at item 1 (all-ones read), full recovery follows");
  sim.ArmAfterReads = 0;                   // 恢复运行不带注入
  HrxBuildPowerOffPlan(&snap, 19u, 1, &back);
  HrxRunSteps(&back, &SimCb, &sim, 0, &res);
  Check(res.FailedNum == 0u && SimMatchesInit(&sim),
        "step 19 failure: recovery of all steps clean, registers back to initial");

  // 第 20 步（清 PHY_RESET 与 PHY_PDDQ）回读不符：报告步号 20、偏移 0xC0、期望 0、读数 1；
  // 恢复先把这两位置回 1（0x103），再恢复其余字段。
  SimInit(&sim);
  sim.FaultWriteOn = 1;
  sim.FaultBlock = HRX_BLOCK_CONTROLLER;
  sim.FaultOffset = 0x00C0u;
  sim.FaultWriteVal = 0x00000100u;         // 0x103 读改写之后写入的值
  sim.FaultReadVal = 0x00000001u;          // 读回的 PHY_RESET 位仍为 1
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 20u && res.FailedOffset == 0x00C0u && res.Expected == 0u &&
        res.Read == 1u && res.DoneSteps == 19u,
        "fault at step 20: PHY readback mismatch reported (num 20, offset 0xC0)");
  sim.FaultWriteOn = 0;
  sim.FaultPending = 0;
  HrxBuildPowerOffPlan(&snap, 20u, 1, &back);
  HrxRunSteps(&back, &SimCb, &sim, 0, &res);
  Check(res.FailedNum == 0u && SimMatchesInit(&sim),
        "step 20 failure: recovery puts PHY_RESET and PHY_PDDQ back and restores the other fields");

  // 第 21 步（施密特输入）回读不符：报告步号 21 与偏移 0x223C；此时第 19 步已通过、第 20 步
  // 写过 PHY_CONFIG，恢复按 N = 21 进行，全部字段回到初始值（施密特位为 0、PHY 为 0x103）。
  SimInit(&sim);
  sim.FaultWriteOn = 1;
  sim.FaultBlock = HRX_BLOCK_BUS_IOC;
  sim.FaultOffset = 0x223Cu;
  sim.FaultWriteVal = HRX_DDC_SMT_ON_WRITE;
  sim.FaultReadVal = 0u;                   // 读回两位仍为 0
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 21u && res.FailedOffset == 0x223Cu && res.Expected == 0xCu && res.Read == 0u &&
        res.DoneSteps == 20u,
        "fault at step 21: Schmitt readback mismatch reported (num 21, offset 0x223C, want 0xC got 0)");
  sim.FaultWriteOn = 0;
  sim.FaultPending = 0;
  HrxBuildPowerOffPlan(&snap, 21u, 1, &back);
  HrxRunSteps(&back, &SimCb, &sim, 0, &res);
  Check(res.FailedNum == 0u && SimMatchesInit(&sim),
        "step 21 failure: recovery clears the Schmitt bits, puts PHY back and restores the other fields");

  // 恢复中某一步回读不符：只记录，继续恢复其余步骤。
  SimInit(&sim);
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  HrxBuildPowerOffPlan(&snap, 21u, 1, &back);
  sim.FaultWriteOn = 1;
  sim.FaultBlock = HRX_BLOCK_VO1_GRF;
  sim.FaultOffset = 0x008u;
  sim.FaultWriteVal = back.Step[3].Write;  // 恢复第 4 步：VO1_GRF 的恢复写（第 1 步施密特、第 2 步 PHY、第 3 步开门）
  sim.FaultReadVal = ~back.Step[3].RdValue & back.Step[3].RdMask;
  HrxRunSteps(&back, &SimCb, &sim, 0, &res);
  Check(res.FailedNum == 4u && res.FailCount == 1u && res.DoneSteps == 18u,
        "recovery fault at step 4: recorded once, the remaining steps still executed");
  Check(sim.LogCount == 36, "18 power-on writes plus all 18 recovery writes despite the fault");
  Check(SimMatchesInit(&sim), "recovery fault: every other register still restored to initial");
}

// =====================================================================================================================
// 5V 去抖（HRX-CAP-CTRL-HPD）：间隔 1 ms 采样 10 次、至少 7 次为 0 判"有 5V"
// （controller/design.md 的"5V 检测"，与主线驱动相同）。边界：恰 7 次低判有、6 次低判无。
// =====================================================================================================================
void
TestFiveVDebounce (void)
{
  uint32_t s[HRX_FIVEV_SAMPLES];
  int      i;

  Section("5V debounce");
  Check(HRX_FIVEV_SAMPLES == 10u && HRX_FIVEV_LOW_MIN == 7u,
        "ten samples, at least 7 low samples mean 5V present");
  // 边界一：恰 7 次低（0）判"有 5V"。低电平不要求连续（采样间隔 1 ms，与位置无关）。
  for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
    s[i] = (i < 3) ? 1u : 0u;          // 3 高 7 低
  }
  Check(HrxFiveVDebounce(s) == 1, "exactly 7 low samples -> 5V present (the passing boundary)");
  for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
    s[i] = (i < 4) ? 1u : 0u;          // 4 高 6 低
  }
  Check(HrxFiveVDebounce(s) == 0, "only 6 low samples -> no 5V (the failing boundary)");
  // 全低与全高。
  for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
    s[i] = 0u;
  }
  Check(HrxFiveVDebounce(s) == 1, "all 10 low -> 5V present");
  for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
    s[i] = 1u;
  }
  Check(HrxFiveVDebounce(s) == 0, "all 10 high -> no 5V");
  // 乱序 7 次低（低电平分散在 10 次里，不连续；高电平在下标 0、2、5）。
  {
    static const uint32_t Mixed[HRX_FIVEV_SAMPLES] = { 1u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u };
    Check(HrxFiveVDebounce(Mixed) == 1, "7 low samples scattered over the 10 reads -> 5V present");
  }
  // 电平的极性：platform.md"开发板读数"Windows 一组 GPIO2 0x070 = 0xFF1137CB 的 bit15 = 0
  // （GPIO2_B7 读为低 = 信号源供 5V）。作为一次真实输入取它的电平，其余 9 次与它相同。
  for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
    s[i] = (0xFF1137CBu >> HRX_GPIO2_B7_BIT) & 1u;
  }
  Check(s[0] == 0u && HrxFiveVDebounce(s) == 1,
        "the board reading 0xFF1137CB (bit15 = 0, low) repeats as 10 low samples -> 5V present");
  // 开发板实测的五种接线（controller/platform.md "开发板读数"的五行）：没接、回接第二个口
  // （下电）、回接第二个口（上电）、拔下（上电中）、拔下（下电），10 次采样全是低。去抖对
  // 每一行都判"有 5V"——错在脚的电平与配置，不在去抖；上电的两行实测就是 "5V present"。
  // GPIO 中断计数在五种情况下都是 1（启动时的自检），插拔不增加。
  {
    int row;
    int allPresent = 1;

    for (row = 0; row < 5; row++) {
      for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
        s[i] = 0u;
      }
      if (HrxFiveVDebounce(s) != 1) {
        allPresent = 0;
      }
    }
    Check(allPresent, "all five board wirings sample ten lows: debounce reports 5V present for each");
  }

  // 采样的文字（就绪结论代码 5 的读数）：L 为低、H 为高，返回低电平个数，与去抖同一口径。
  {
    char text[HRX_FIVEV_SAMPLES + 1u];
    uint32_t low;
    int row;
    int allLow = 1;

    // 开发板实测的五种接线（同上）：10 次采样全是低，文字为 LLLLLLLLLL、低电平 10 个。
    for (row = 0; row < 5; row++) {
      for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
        s[i] = 0u;
      }
      memset(text, 'x', sizeof(text));
      low = HrxFiveVSampleText(s, text);
      if (low != 10u || strcmp(text, "LLLLLLLLLL") != 0) {
        allLow = 0;
      }
    }
    Check(allLow, "the five board wirings: sample text LLLLLLLLLL, 10 low");
    // 开发板实测（改正上下拉之后，线接回显示器而 HDMI IN 没有信号源）：hrxdiag 5v 十个采样 H、去抖为 no 5V。
    for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
      s[i] = 1u;
    }
    memset(text, 'x', sizeof(text));
    low = HrxFiveVSampleText(s, text);
    Check(low == 0u && strcmp(text, "HHHHHHHHHH") == 0 && HrxFiveVDebounce(s) == 0,
          "board reading without a source: sample text HHHHHHHHHH, 0 low, no 5V");
    // 设想值：两个边界（3 高 7 低、4 高 6 低）与乱序的 7 次低，个数与去抖一致，末尾补 0。
    for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
      s[i] = (i < 3) ? 1u : 0u;
    }
    memset(text, 'x', sizeof(text));
    low = HrxFiveVSampleText(s, text);
    Check(low == 7u && strcmp(text, "HHHLLLLLLL") == 0 && HrxFiveVDebounce(s) == 1,
          "3 high 7 low: text HHHLLLLLLL, 7 low, 5V present");
    for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
      s[i] = (i < 4) ? 1u : 0u;
    }
    memset(text, 'x', sizeof(text));
    low = HrxFiveVSampleText(s, text);
    Check(low == 6u && strcmp(text, "HHHHLLLLLL") == 0 && HrxFiveVDebounce(s) == 0,
          "4 high 6 low: text HHHHLLLLLL, 6 low, no 5V");
    {
      static const uint32_t Mixed[HRX_FIVEV_SAMPLES] = { 1u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u };
      memset(text, 'x', sizeof(text));
      low = HrxFiveVSampleText(Mixed, text);
      Check(low == 7u && strcmp(text, "HLHLLHLLLL") == 0 && text[HRX_FIVEV_SAMPLES] == '\0',
            "scattered 7 low: text HLHLLHLLLL, terminated after 10 characters");
    }
  }
}

// =====================================================================================================================
// 5V 检测脚的配置（HRX-CAP-CTRL-HPD）：controller/design.md 的"5V 检测"。
// 序列是 hrx_calc.h 的 HrxBuildFiveVPinPlan，驱动 hrx_driver.c 的 HrxFiveVPinSetup 在启动
// 设备时按它写并回读。真实输入是开发板实测的寄存器读数（platform.md "开发板读数"
// Windows 一组）：BUS_IOC 0x04C = 0x00000099（[15:12] = 0，已是 GPIO）、
// VCCIO3_5_IOC 0x124 = 0x00005F7F（[15:14] = 1，下拉——这就是脚一直读低的原因）。
// =====================================================================================================================
void
TestFiveVPin (void)
{
  HRX_FIVEV_PIN_PLAN p;
  uint32_t           mux = 0x00000099u;   // 开发板实测：BUS_IOC 0x04C
  uint32_t           pull = 0x00005F7Fu;  // 开发板实测：VCCIO3_5_IOC 0x124
  uint32_t           i;

  Section("5V pin");
  // 板上读数：复用已是 GPIO，上下拉是下拉（1），配置未就位。
  Check(HrxFiveVPinConfigured(mux, pull) == 0,
        "board values (0x04C 0x00000099, 0x124 0x00005F7F): pull 1 = pull-down, not configured");
  Check(((pull >> HRX_PULL_GPIO2B7_SHIFT) & 3u) == 1u, "VCCIO3_5_IOC 0x124 [15:14] = 1 (pull-down)");
  Check(((mux >> HRX_MUX_GPIO2B7_SHIFT) & 0xFu) == 0u, "BUS_IOC 0x04C [15:12] = 0 (GPIO)");

  HrxBuildFiveVPinPlan(&p);
  Check(p.Count == HRX_FIVEV_PIN_OP_MAX && p.Count == 2u, "two writes: mux, then pull");
  Check(p.Op[0].Offset == 0x04Cu && p.Op[0].Write == 0xF0000000u && p.Op[0].Mask == 0xF000u &&
        p.Op[0].Value == 0u && strcmp(p.Op[0].Name, "BUS_IOC 0x04C") == 0,
        "step 1 BUS_IOC 0x04C: write enable 0xF000, mux 0 (GPIO)");
  Check(p.Op[1].Offset == HRX_SNAP_OFF_VCCIO35_124 && p.Op[1].Write == 0xC0000000u &&
        p.Op[1].Mask == 0xC000u && p.Op[1].Value == 0u &&
        strcmp(p.Op[1].Name, "VCCIO3_5_IOC 0x124") == 0,
        "step 2 VCCIO3_5_IOC 0x124: write enable 0xC000, pull 0 (none)");

  // 按写使能语义套到板上读数：只改 B7 的字段，同组其余脚不动。
  for (i = 0; i < p.Count; i++) {
    uint32_t mask = p.Op[i].Write >> 16;
    uint32_t value = p.Op[i].Write & 0xFFFFu;
    uint32_t *reg = (p.Op[i].Offset == 0x04Cu) ? &mux : &pull;

    *reg = (*reg & ~mask) | (value & mask);
  }
  Check(mux == 0x00000099u, "after the mux write: 0x04C unchanged (B7 already GPIO, B4/B1 stay)");
  Check(pull == 0x00001F7Fu, "after the pull write: 0x124 = 0x00001F7F (B7 none, B0..B6 unchanged)");
  Check(HrxFiveVPinConfigured(mux, pull) == 1, "after both writes the pin is configured");
  Check((mux & p.Op[0].Mask) == p.Op[0].Value && (pull & p.Op[1].Mask) == p.Op[1].Value,
        "readback of both fields equals the expected values");

  // 快照解码带上 5V 脚的上下拉：同一份板上读数（加上 GPIO2 0x070 的电平）。
  {
    uint32_t v[HRX_SNAP_COUNT];
    uint32_t mask = (1u << HRX_SNAP_BUS_IOC_04C) | (1u << HRX_SNAP_VCCIO35_124) |
                    (1u << HRX_SNAP_GPIO2_070);
    HRX_SNAPSHOT    s;
    HRX_SNAP_DECODE d;

    memset(v, 0, sizeof(v));
    v[HRX_SNAP_BUS_IOC_04C] = 0x00000099u;
    v[HRX_SNAP_VCCIO35_124] = 0x00005F7Fu;
    v[HRX_SNAP_GPIO2_070] = 0xFF1137CBu;
    s = MakeSnap(v, mask, 1u);
    HrxDecodeSnapshot(&s, &d);
    Check(d.MuxGpio2B7 == 0u && d.PullGpio2B7 == 1u && d.FiveVValid == 1u && d.FiveVLevel == 0u,
          "decode: mux 0 (GPIO), pull 1 (pull-down), level 0 (low) on the board snapshot");
  }
}

// =====================================================================================================================
// 子模块与 PHY 的步骤表、执行器与 HPD 后的采样时刻表（HRX-CAP-CTRL-PHY / HPD）。
// =====================================================================================================================
typedef struct {
  uint32_t Ctrl[0x6000 / 4];
  uint32_t Sys[0x400 / 4];
  uint32_t CurrentStep;
  uint32_t TimeoutStep;
  uint32_t ReadbackStep;
  uint32_t AfterCount;
  uint32_t WaitMs;
  uint32_t WaitUs;
  uint32_t WriteCount;
  uint32_t WriteOff[8];
  uint32_t WriteValue[8];
  uint32_t FirstPhyCount;
  uint32_t FirstPhyOff[8];
  uint32_t FirstPhyValue[8];
  uint64_t Now100ns;
  uint32_t BeforeWaitCalls;
} HRX_TEST_PHY_MOCK;

static HRX_TEST_PHY_MOCK gPhy;

static uint32_t
TestPhyRead (void *Cookie, uint32_t Block, uint32_t Offset)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  if (Block == HRX_BLOCK_CONTROLLER) { return m->Ctrl[Offset / 4u]; }
  if (Block == HRX_BLOCK_SYS_GRF) { return m->Sys[Offset / 4u]; }
  return 0u;
}

static void
TestPhyWrite (void *Cookie, uint32_t Block, uint32_t Offset, uint32_t Value)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  if (m->WriteCount < 8u) {
    m->WriteOff[m->WriteCount] = Offset;
    m->WriteValue[m->WriteCount] = Value;
  }
  m->WriteCount++;
  if (Block == HRX_BLOCK_SYS_GRF) {
    uint32_t mask = Value >> 16;
    m->Sys[Offset / 4u] = (m->Sys[Offset / 4u] & ~mask) | (Value & mask);
    return;
  }
  if (Block != HRX_BLOCK_CONTROLLER) { return; }
  if (Offset >= 0x5000u && (Offset & 0xFu) == 0x8u) {
    m->Ctrl[(Offset - 8u) / 4u] = 0u;
    return;
  }
  m->Ctrl[Offset / 4u] = Value;
  if (Offset == HRX_CTRL_GLOBAL_TIMER_REF_BASE && m->TimeoutStep != 6u) {
    m->Ctrl[HRX_CTRL_MAINUNIT_0_INT_STATUS / 4u] |= HRX_CTRL_TIMER_BASE_LOCKED_MASK;
  }
  if (Offset == HRX_CTRL_PHYCREG_CONTROL && m->CurrentStep != m->TimeoutStep) {
    m->Ctrl[HRX_CTRL_MAINUNIT_2_INT_STATUS / 4u] |= HRX_CTRL_PHYCREG_WRITE_DONE;
  }
  if (m->CurrentStep == m->ReadbackStep && Offset == HRX_CTRL_HDCP2_CONFIG) {
    m->Ctrl[Offset / 4u] ^= 0x4u;
  }
}

static void
TestPhyWaitMs (void *Cookie, uint32_t Ms)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  m->WaitMs += Ms;
  m->Now100ns += (uint64_t)Ms * 10000u;
}

static void
TestPhyWaitUs (void *Cookie, uint32_t Us)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  m->WaitUs += Us;
  m->Now100ns += (uint64_t)Us * 10u;
}

static void
TestPhyBefore (void *Cookie, uint32_t Num)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  m->CurrentStep = Num;
  m->WriteCount = 0u;
  m->Now100ns += 10000u;  // 设想每步的 MMIO 与记录耗时 1 ms，核对汇总行使用实际总用时
}

static uint64_t
TestPhyNow100ns (void *Cookie)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  return m->Now100ns;
}

static void
TestPhyBeforeWait (void *Cookie)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  m->BeforeWaitCalls++;
}

static void
TestPhyAfter (void *Cookie, uint32_t Num, const HRX_PHY_OP *Op, const HRX_PHY_STEP_RESULT *Result)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  uint32_t i;
  (void)Op;
  (void)Result;
  m->AfterCount++;
  if (Num == 22u) {
    m->FirstPhyCount = m->WriteCount;
    for (i = 0u; i < m->WriteCount && i < 8u; i++) {
      m->FirstPhyOff[i] = m->WriteOff[i];
      m->FirstPhyValue[i] = m->WriteValue[i];
    }
  }
}

static void
TestPhyRunMock (const HRX_PHY_PLAN *Plan, uint32_t TimeoutStep, uint32_t ReadbackStep,
                uint32_t ScdcRatio, HRX_PHY_RESULT *Result)
{
  static const HRX_PHY_CALLBACKS cb = {
    TestPhyRead, TestPhyWrite, TestPhyWaitMs, TestPhyWaitUs, TestPhyBefore, TestPhyAfter,
    TestPhyNow100ns, TestPhyBeforeWait
  };
  memset(&gPhy, 0, sizeof(gPhy));
  gPhy.TimeoutStep = TimeoutStep;
  gPhy.ReadbackStep = ReadbackStep;
  // 开发板实测输入：PHY_CONFIG、I2C 保持值、SCDC_CONFIG、MAINUNIT_0 状态与 SYS_GRF 基值。
  gPhy.Ctrl[HRX_CTRL_PHY_CONFIG / 4u] = 0x00000100u;
  gPhy.Ctrl[HRX_CTRL_I2C_SLAVE_CONFIG1 / 4u] = 0x00008015u;
  gPhy.Ctrl[HRX_CTRL_SCDC_CONFIG / 4u] = 0x00001000u;
  gPhy.Ctrl[HRX_CTRL_MAINUNIT_0_INT_STATUS / 4u] = 0xC40000C3u;
  gPhy.Ctrl[HRX_CTRL_HDCP2_CONFIG / 4u] = 0x00001002u;
  gPhy.Ctrl[HRX_CTRL_SCDC_REGBANK_STATUS1 / 4u] = ScdcRatio;
  gPhy.Sys[0x384u / 4u] = 0x1DFF2250u | ((TimeoutStep == 20u) ? 0u : HRX_SYS_GRF_SRAM_INIT_DONE);
  if (TimeoutStep == 38u) { gPhy.Ctrl[HRX_CTRL_PHY_STATUS / 4u] |= HRX_CTRL_PHY_STATUS_PDDQ_ACK; }
  if (TimeoutStep == 40u) { gPhy.Ctrl[HRX_CTRL_PHY_STATUS / 4u] |= HRX_CTRL_PHY_STATUS_DISABLE_ACK; }
  HrxRunPhyPlan(Plan, &cb, &gPhy, Result);
}

void
TestPhyPlan (void)
{
  static const uint16_t masks[10] = {
    0x5014u, 0x5024u, 0x5034u, 0x5044u, 0x5054u, 0x5084u, 0x5094u, 0x50A4u, 0x50C4u, 0x5104u
  };
  static const uint16_t clears[12] = {
    0x5018u, 0x5028u, 0x5038u, 0x5048u, 0x5058u, 0x5088u,
    0x5098u, 0x50A8u, 0x50C8u, 0x50D8u, 0x50E8u, 0x5108u
  };
  static const uint16_t phyAddr[15] = {
    0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu,
    0x20E9u, 0x20EAu, 0x20EBu, 0x20FBu, 0x20FCu
  };
  static const uint16_t phyValue[15] = {
    2u, 3u, 2u, 2u, 3u, 2u, 0u, 1u, 0u, 0u, 0x52DAu, 0x43CDu, 0x35B3u, 0x2799u, 0x1B65u
  };
  HRX_PHY_PLAN p;
  HRX_PHY_PLAN first;
  HRX_PHY_RESULT r;
  const HRX_PHY_OP *o;
  uint32_t i;
  int same;

  Section("phy plan");
  HrxBuildPhyPlan(0, 428571429u, &p);
  HrxBuildPhyPlan(1, 0u, &first);
  Check(p.Count == HRX_PHY_REGULAR_STEPS && p.Count == 41u && p.FirstCount == 0u,
        "regular PHY plan has 41 steps and no one-time interrupt prefix");
  Check(first.Count == 63u && first.FirstCount == HRX_PHY_FIRST_STEPS && first.FirstCount == 22u,
        "first PHY plan adds 10 mask writes and 12 interrupt clears (63 total)");
  same = 1;
  for (i = 0u; i < 10u; i++) {
    if (first.Op[i].Kind != HRX_PHY_OP_WRITE || first.Op[i].Offset != masks[i] ||
        first.Op[i].Mask != 0xFFFFFFFFu || first.Op[i].Value != 0u) { same = 0; }
  }
  Check(same, "first steps 1..10: Linux order of interrupt mask registers, full-mask write zero");
  same = 1;
  for (i = 0u; i < 12u; i++) {
    if (first.Op[10u + i].Kind != HRX_PHY_OP_CLEAR || first.Op[10u + i].Offset != clears[i] ||
        first.Op[10u + i].Value != 0xFFFFFFFFu) { same = 0; }
  }
  Check(same, "first steps 11..22: Linux order of all 12 interrupt clear registers");
  same = 1;
  for (i = 0u; i < p.Count; i++) {
    const HRX_PHY_OP *a = &first.Op[22u + i];
    const HRX_PHY_OP *b = &p.Op[i];
    if (a->Kind != b->Kind || a->Block != b->Block || a->Offset != b->Offset ||
        a->Mask != b->Mask || a->Value != b->Value || a->WaitMs != b->WaitMs ||
        strcmp(a->Name, b->Name) != 0) { same = 0; }
  }
  Check(same, "the regular 41-step suffix is identical with and without the first-time prefix");

  o = &p.Op[0];
  Check(o->Kind == HRX_PHY_OP_UPDATE && o->Offset == 0x02F0u && o->Mask == 0x6u && o->Value == 0x2u,
        "step 1: HDCP2_CONFIG switch override enable=1 value=0");
  Check(p.Op[1].Offset == 0x0164u && p.Op[1].Mask == 0xFFFFu && p.Op[1].Value == 0x8015u &&
        p.Op[2].Offset == 0x05C0u && p.Op[2].Mask == 0xFFu && p.Op[2].Value == 1u,
        "steps 2..3: I2C SDA hold 0x80/0x15, then SCDC sink version 1");
  Check(p.Op[3].Kind == HRX_PHY_OP_CLEAR && p.Op[3].Offset == 0x5018u && p.Op[3].Value == 0xFFFFFFFFu &&
        p.Op[4].Kind == HRX_PHY_OP_WRITE_NR && p.Op[4].Offset == 0x0028u && p.Op[4].Value == 428571429u &&
        p.Op[5].Kind == HRX_PHY_OP_POLL && p.Op[5].Offset == 0x5010u && p.Op[5].WaitMs == 20u,
        "steps 4..6: clear MAINUNIT_0, write the reference base, poll TIMER_BASE_LOCKED for 20 ms");
  Check(p.Op[6].Offset == 0x0060u && p.Op[6].Mask == 0x7FFF0E00u && p.Op[6].Value == 0x00020200u &&
        p.Op[7].Offset == 0x0210u && p.Op[7].Mask == 3u && p.Op[7].Value == 1u,
        "steps 7..8: CMU margins 2/1 and descrambler selection 1");
  Check(p.Op[8].Offset == 0x0760u && p.Op[8].Mask == 0x0F007FFFu && p.Op[8].Value == 0x0B000010u &&
        p.Op[9].Offset == 0x0270u && p.Op[9].Mask == 0x103u && p.Op[9].Value == 0x103u &&
        p.Op[10].Offset == 0x0580u && p.Op[10].Mask == 1u && p.Op[10].Value == 1u,
        "steps 9..11: CED checks, mainline deframer filter, then POWERPROVIDED");
  Check(p.Op[11].Kind == HRX_PHY_OP_CLEAR && p.Op[11].Offset == 0x50C8u &&
        p.Op[12].Offset == 0x00C0u && p.Op[12].Mask == 0xE00u && p.Op[12].Value == 0u &&
        p.Op[13].Offset == 0x00C0u && p.Op[13].Mask == 0x8000u && p.Op[13].Value == 0x8000u,
        "steps 12..14: clear SCDC events, REFFREQ_SEL=0, RXDATA_WIDTH=1");
  Check(p.Op[14].Mask == 1u && p.Op[14].Value == 1u && p.Op[15].Kind == HRX_PHY_OP_DELAY_US &&
        p.Op[15].Value == 100u && p.Op[16].Mask == 1u && p.Op[16].Value == 0u &&
        p.Op[17].Kind == HRX_PHY_OP_DELAY_US && p.Op[17].Value == 100u,
        "steps 15..18: PHY_RESET 1, 100 us, 0, 100 us");
  Check(p.Op[18].Kind == HRX_PHY_OP_WRITE_NR && p.Op[18].Offset == 0x00E0u && p.Op[18].Value == 3u &&
        p.Op[19].Kind == HRX_PHY_OP_POLL && p.Op[19].Block == HRX_BLOCK_SYS_GRF &&
        p.Op[19].Offset == 0x384u && p.Op[19].Mask == 0x400u && p.Op[19].Value == 0x400u &&
        p.Op[19].WaitMs == 10u,
        "steps 19..20: select CR parallel interface, poll SRAM_INIT_DONE bit10 for 10 ms");
  Check(p.Op[20].Kind == HRX_PHY_OP_WRITE && p.Op[20].Block == HRX_BLOCK_SYS_GRF &&
        p.Op[20].Offset == 0x304u && p.Op[20].Value == 0x00020002u && p.Op[20].Mask == 2u,
        "step 21: SYS_GRF_SOC_CON1 bit1 with hiword write enable, readback checks bit1");
  same = 1;
  for (i = 0u; i < 15u; i++) {
    o = &p.Op[21u + i];
    if (o->Kind != HRX_PHY_OP_PHY_WRITE || o->Offset != phyAddr[i] || o->Value != phyValue[i] ||
        o->WaitMs != 20u) { same = 0; }
  }
  Check(same, "steps 22..36: all 15 PHY addresses, values and order match both Linux drivers");
  Check(p.Op[36].Offset == 0x00C0u && p.Op[36].Mask == 2u && p.Op[36].Value == 0u &&
        p.Op[37].Offset == 0x00C8u && p.Op[37].Mask == 1u && p.Op[37].Value == 0u && p.Op[37].WaitMs == 10u,
        "steps 37..38: clear PHY_PDDQ and wait up to 10 ms for PDDQ_ACK=0");
  Check(p.Op[38].Offset == 0x00C0u && p.Op[38].Mask == 0x100u && p.Op[38].Value == 0u &&
        p.Op[39].Offset == 0x00C8u && p.Op[39].Mask == 2u && p.Op[39].Value == 0u && p.Op[39].WaitMs == 50u,
        "steps 39..40: clear HDMI_DISABLE and wait up to 50 ms for HDMI_DISABLE_ACK=0");
  Check(p.Op[40].Kind == HRX_PHY_OP_TMDS_RATIO && p.Op[40].Offset == 0x00C0u && p.Op[40].Mask == 0x10000u,
        "step 41: apply SCDC_REGBANK_STATUS1 bit1 to PHY TMDS_CLOCK_RATIO");
  Check(first.Op[22u + 4].Value == 428571429u,
        "a zero reference frequency input falls back to the Linux constant 428571429 Hz");

  Section("phy run");
  TestPhyRunMock(&p, 0u, 0u, 0u, &r);
  Check(r.FailedNum == 0u && r.DoneSteps == 41u && gPhy.AfterCount == 41u,
        "all 41 steps execute successfully on simulated registers");
  Check(r.ElapsedMs == 41u && r.FinalPhyConfig == gPhy.Ctrl[HRX_CTRL_PHY_CONFIG / 4u] &&
        r.FinalSramStatus == gPhy.Sys[0x384u / 4u],
        "summary records 41 ms actual elapsed time and the final PHY_CONFIG / SYS_GRF values");
  same = 1;
  for (i = 0u; i < 41u; i++) { if (r.Step[i].Status != HRX_PHY_STEP_OK) { same = 0; } }
  Check(same, "every successful step reports HRX_PHY_STEP_OK");
  Check(gPhy.FirstPhyCount == 5u &&
        gPhy.FirstPhyOff[0] == 0x5038u && gPhy.FirstPhyValue[0] == 0xFFFFFFFFu &&
        gPhy.FirstPhyOff[1] == 0x00E4u && gPhy.FirstPhyValue[1] == 0x004Fu &&
        gPhy.FirstPhyOff[2] == 0x00E8u && gPhy.FirstPhyValue[2] == 2u &&
        gPhy.FirstPhyOff[3] == 0x00F0u && gPhy.FirstPhyValue[3] == 2u &&
        gPhy.FirstPhyOff[4] == 0x5038u && gPhy.FirstPhyValue[4] == 0xFFFFFFFFu,
        "one PHY write is clear, address, data, control, poll, clear (no interrupt mask write)");
  Check((gPhy.Ctrl[HRX_CTRL_PHY_CONFIG / 4u] & 0x00018103u) == 0x00008000u &&
        gPhy.Ctrl[HRX_CTRL_GLOBAL_TIMER_REF_BASE / 4u] == 428571429u,
        "final PHY_CONFIG: reset/PDDQ/HDMI_DISABLE clear, RXDATA_WIDTH set, ratio clear; timer base kept");
  Check((gPhy.Sys[0x304u / 4u] & 2u) == 2u && gPhy.WaitUs == 200u && gPhy.WaitMs == 0u,
        "GRF hiword write sets SRAM_EXT_LD_DONE; two 100-us delays; immediate polls do not sleep");
  TestPhyRunMock(&p, 0u, 0u, 2u, &r);
  Check((gPhy.Ctrl[HRX_CTRL_PHY_CONFIG / 4u] & 0x10000u) == 0x10000u && r.Step[40].Extra == 2u,
        "SCDC ratio=1 sets TMDS_CLOCK_RATIO and the step records the SCDC status");

  // 五种轮询超时都必须在原步停止：定时器、SRAM、第一次 PHY 写、PDDQ_ACK、HDMI_DISABLE_ACK。
  for (i = 0u; i < 5u; i++) {
    static const uint32_t step[5] = { 6u, 20u, 22u, 38u, 40u };
    static const uint32_t limit[5] = { 20u, 10u, 20u, 10u, 50u };
    TestPhyRunMock(&p, step[i], 0u, 0u, &r);
    Check(r.FailedNum == step[i] && r.DoneSteps == step[i] - 1u &&
          r.Step[step[i] - 1u].Status == HRX_PHY_STEP_TIMEOUT &&
          r.Step[step[i] - 1u].WaitMs == limit[i] && gPhy.AfterCount == step[i],
          "poll timeout at step %u stops after that step with limit %u ms", step[i], limit[i]);
    if (i == 0u) {
      Check(gPhy.BeforeWaitCalls == 20u && r.ElapsedMs == 26u,
            "20 one-ms polls each offer a scheduling point; elapsed is 6 attempted steps + 20 ms waiting");
    }
  }
  TestPhyRunMock(&p, 0u, 1u, 0u, &r);
  Check(r.FailedNum == 1u && r.DoneSteps == 0u && r.Step[0].Status == HRX_PHY_STEP_READBACK &&
        gPhy.AfterCount == 1u && r.FailedOffset == 0x02F0u && r.ElapsedMs == 1u,
        "a readback mismatch stops before later writes and the summary names step 1, offset and 1 ms elapsed");
}

void
TestHpdDdcSchedule (void)
{
  static const uint32_t want[6] = { 50u, 150u, 300u, 600u, 1200u, 2500u };
  uint32_t i;

  Section("hpd ddc times");
  Check(HRX_HPD_DDC_SAMPLE_COUNT == 6u, "six DDC samples follow each successful HPD assertion");
  for (i = 0u; i < 6u; i++) {
    Check(HrxHpdDdcSampleMs[i] == want[i] &&
          HrxHpdDdcRemainingMs(want[i], 0u) == want[i] &&
          HrxHpdDdcRemainingMs(want[i], want[i] - 1u) == 1u &&
          HrxHpdDdcRemainingMs(want[i], want[i]) == 0u &&
          HrxHpdDdcRemainingMs(want[i], want[i] + 100u) == 0u,
          "sample %u is %u ms; wait remaining=target-elapsed, clamped to zero", i + 1u, want[i]);
  }
  Check(HrxHpdDdcSampleMs[0] < 100u && HrxHpdDdcSampleMs[1] > 100u,
        "50/150 ms samples bracket the board transmitter's EDID read starting about 100 ms after HPD");
  Check(!HrxHpdDdcSampleDue(0u, 49u) && HrxHpdDdcSampleDue(0u, 50u) &&
        !HrxHpdDdcSampleDue(HRX_HPD_DDC_SAMPLE_COUNT, 2500u) &&
        HrxHpdDdcElapsedMs(1000000u, 1520000u) == 52u,
        "50 ms is not due at 49 ms, is due at 50 ms, an out-of-range index is never due, actual can be 52 ms");
  {
    uint32_t next = 0u;
    while (HrxHpdDdcSampleDue(next, HrxHpdDdcElapsedMs(0u, 10640000u))) {
      next++;
    }
    Check(next == 4u && HrxHpdDdcElapsedMs(0u, 10640000u) == 1064u &&
          HrxHpdDdcRemainingMs(HrxHpdDdcSampleMs[next], 1064u) == 136u,
          "at actual 1064 ms, 50/150/300/600 ms are all immediately due; 1200 ms still waits 136 ms");
  }
}


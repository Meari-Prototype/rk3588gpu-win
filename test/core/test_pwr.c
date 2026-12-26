// test_pwr.c：hosttest_core 的用例之一，覆盖电源与时钟——GPU 时钟、断电前挂起与引擎挂起恢复、D3 选路与 D0 温重启、
//   段保留标志、电源循环入口、冷路径、运行时频率、负载统计、DVFS 与温控、整个 GPU 与显示控制器的运行时电源。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// =====================================================================================================================
// KMD-PWR-CLK gpuclk：GpuClockMHz 选频表、选频规则、PLL 解码、CPLL 核对、源/分频写入顺序与中间频率上界
// =====================================================================================================================
// 当前 CLKSEL_CON158 的源输出（kHz）：GPLL 1188、CPLL 1500、SPLL 702（冷启动时固件留下 0x1F80 = SPLL ÷1）；其它源不出现
static CSF_U32
ClkParentKhz (CSF_U32 Mux)
{
  return (Mux == GPU_CLK_MUX_GPLL) ? GPU_CLK_GPLL_KHZ : (Mux == GPU_CLK_MUX_CPLL) ? GPU_CLK_CPLL_KHZ : (Mux == 4) ? 702000u : 0u;
}

void
TestGpuclk (void)
{
  static const CSF_U32 Good[] = { 198, 297, 396, 594, 750 };
  static const CSF_U32 Bad[] = { 0, 1, 100, 200, 237, 300, 400, 500, 600, 700, 800, 1000, 0xFFFFFFFFu };
  CSF_U32 Olds[7];
  CSF_U32 NOld = 0;
  CSF_U32 Worst = 0;
  int     AllOk = 1;
  int     i;
  int     j;

  Section("KMD-PWR-CLK gpuclk");
  // 表：5 档，频率 = 源 / (分频 + 1)（整除），都不超过 800 MHz（主线 OPP 750 mV 的上限档），第一档 198（GPU_DEVICE 清零时的回退）
  for (i = 0; i < (int)(sizeof(GpuClkTable) / sizeof(GpuClkTable[0])); i++) {
    const GPU_CLK_SEL *T = &GpuClkTable[i];
    CSF_U32 P = ClkParentKhz(T->Mux);

    if (P % (T->Div + 1) != 0 || P / (T->Div + 1) != T->Mhz * 1000u || T->Mhz > 800 || T->Div > 0x1F) {
      AllOk = 0;
      Check(0, "表项 %u MHz %s：源 %u kHz / %u 不等于标称值", T->Mhz, T->Name, P, T->Div + 1);
    }
  }
  Check(AllOk && sizeof(GpuClkTable) / sizeof(GpuClkTable[0]) == 5 && GpuClkTable[0].Mhz == 198,
        "选频表 5 档：198 GPLL/6、297 GPLL/4、396 GPLL/3、594 GPLL/2、750 CPLL/2，频率与分频一致，均 <= 800 MHz，第一档 198");
  Check(GpuClkFind(750) != NULL && GpuClkFind(750)->Mux == GPU_CLK_MUX_CPLL && GpuClkFind(750)->Div == 1 &&
        GpuClkFind(594) != NULL && GpuClkFind(594)->Mux == GPU_CLK_MUX_GPLL && GpuClkFind(594)->Div == 1 &&
        GpuClkFind(198)->Div == 5, "750 = CPLL ÷2，594 = GPLL ÷2，198 = GPLL ÷6");

  // 选频规则：没有值 → 594；表内 → 原值；表外（含类型不对时传的 0）→ 198
  Check(GpuClkPick(0, 0)->Mhz == 594 && GpuClkPick(0, 750)->Mhz == 594, "注册表没有 GpuClockMHz → 594（缺省）");
  AllOk = 1;
  for (i = 0; i < (int)(sizeof(Good) / sizeof(Good[0])); i++) {
    AllOk &= (GpuClkPick(1, Good[i])->Mhz == Good[i]);
  }
  Check(AllOk, "GpuClockMHz = 198 / 297 / 396 / 594 / 750 → 原值");
  AllOk = 1;
  for (i = 0; i < (int)(sizeof(Bad) / sizeof(Bad[0])); i++) {
    AllOk &= (GpuClkPick(1, Bad[i])->Mhz == 198 && GpuClkFind(Bad[i]) == NULL);
  }
  Check(AllOk, "表外的值（0、1、100、200、237、300、400、500、600、700、800、1000、0xFFFFFFFF）→ 198");

  // PLL 解码：开发板实测的读数
  Check(GpuClkPllKhz(0x000000C6u, 0x00000042u) == 1188000u, "GPLL CON0/1 = 0xC6/0x42 → 24 × 198 / 2 >> 1 = 1188 MHz");
  Check(GpuClkPllKhz(0x000000FAu, 0x00000042u) == 1500000u, "CPLL CON0/1 = 0xFA/0x42 → 24 × 250 / 2 >> 1 = 1500 MHz");
  Check(GpuClkPllKhz(0x000000FAu, 0x00000040u) == 0, "p = 0 → 0（不除零）");
  Check(GpuClkPllKhz(0xFFFFFFFFu, 0x00000001u) == 24000u * 1023u, "CON0 全 1 只取 [9:0]（m 1023）、p 1、s 0：24 × 1023 不溢出");

  // CPLL 核对：mode_con0 [9:8] = 1、CON1 bit13 = 0、k = 0、输出 1500 MHz 才可用
  Check(GpuClkCpllOk(0xFA, 0x42, 0, 0x00000100u) == 1, "板上 CPLL（0xFA/0x42、k 0、PLL 模式）→ 可用");
  Check(GpuClkCpllOk(0xFA, 0x42, 0, 0x00000000u) == 0, "CPLL 在 24 MHz 慢速模式（mode 0）→ 不可用");
  Check(GpuClkCpllOk(0xFA, 0x42, 0, 0x00000200u) == 0, "CPLL 在 32 kHz 深慢速模式（mode 2）→ 不可用");
  Check(GpuClkCpllOk(0xFA, 0x42, 0, 0xFFFFFDFFu) == 1, "mode_con0 只看 [9:8]（其它 PLL 的模式位全 1 也不影响）");
  Check(GpuClkCpllOk(0xFA, 0x2042, 0, 0x100) == 0, "CON1 bit13 掉电 → 不可用");
  Check(GpuClkCpllOk(0xFA, 0x42, 1, 0x100) == 0, "k ≠ 0（小数模式）→ 不可用");
  Check(GpuClkCpllOk(0xF9, 0x42, 0, 0x100) == 0 && GpuClkCpllOk(0xFA, 0x02, 0, 0x100) == 0 &&
        GpuClkCpllOk(0xC6, 0x42, 0, 0x100) == 0, "m 249（1494 MHz）、s 0（3000 MHz）、GPLL 的参数（1188 MHz）→ 不可用");

  // 写入顺序（clk_composite_set_rate_and_parent）：旧分频配新源 > 目标 → 先分频
  Check(GpuClkDivFirst(0x1F80u, GpuClkFind(594)) == 1 && GpuClkDivFirst(0x1F80u, GpuClkFind(750)) == 1 &&
        GpuClkDivFirst(0x1F80u, GpuClkFind(198)) == 1,
        "冷启动（0x1F80 = SPLL ÷1）→ 594 / 750 / 198：先分频（198 与 BL31 clk_gpu_set_rate 的顺序相同）");
  Check(GpuClkDivFirst(0x1F05u, GpuClkFind(594)) == 0 && GpuClkDivFirst(0x1F05u, GpuClkFind(750)) == 0,
        "198（GPLL ÷6）→ 594 / 750：旧分频配新源 198 / 250 MHz 不高于目标 → 先换源");
  Check(GpuClkDivFirst(0x1F21u, GpuClkFind(198)) == 1 && GpuClkDivFirst(0x1F01u, GpuClkFind(594)) == 0,
        "750（CPLL ÷2）→ 198：先分频；594 → 594（不变）：先换源（两笔都是原值）");

  // 中间频率上界：旧值取冷启动 SPLL ÷1 与表内 5 档，新值取表内 5 档，第一笔写之后的频率 <= max(旧, 新)
  Olds[NOld++] = (4u << 5) | 0u;                     // 0x80：SPLL ÷1（702 MHz）
  for (i = 0; i < (int)(sizeof(GpuClkTable) / sizeof(GpuClkTable[0])); i++) {
    Olds[NOld++] = CRU_SEL158_WANT(GpuClkTable[i].Mux, GpuClkTable[i].Div);
  }
  AllOk = 1;
  for (i = 0; i < (int)NOld; i++) {
    CSF_U32 OldMux = (Olds[i] >> 5) & 7u;
    CSF_U32 OldDiv = Olds[i] & 0x1Fu;
    CSF_U32 OldKhz = ClkParentKhz(OldMux) / (OldDiv + 1);

    for (j = 0; j < (int)(sizeof(GpuClkTable) / sizeof(GpuClkTable[0])); j++) {
      const GPU_CLK_SEL *N = &GpuClkTable[j];
      CSF_U32 Mid = GpuClkDivFirst(Olds[i], N) ? ClkParentKhz(OldMux) / (N->Div + 1) : ClkParentKhz(N->Mux) / (OldDiv + 1);
      CSF_U32 Max = (OldKhz > N->Mhz * 1000u) ? OldKhz : N->Mhz * 1000u;

      if (Mid > Max) {
        AllOk = 0;
        Check(0, "旧 %03x（%u kHz）→ %s：中间 %u kHz 高于 %u kHz", Olds[i], OldKhz, N->Name, Mid, Max);
      }
      if (Mid > Worst) {
        Worst = Mid;
      }
    }
  }
  Check(AllOk, "%u 种旧值 × 5 档：第一笔写之后的中间频率都不高于新旧两者的较大值（最高中间值 %u kHz）", NOld, Worst);

  // CLKSEL_CON158 写入值与读回判据
  Check(CRU_SEL158_DIV(1) == 0x001F0001u && CRU_SEL158_MUX(GPU_CLK_MUX_CPLL) == 0x00E00020u && CRU_SEL158_NORMAL_PATH == 0x40000000u,
        "hiword 写入值：分频 ÷2 = 0x001F0001，选 CPLL = 0x00E00020，普通路径 = 0x40000000");
  Check((0x00001F05u & CRU_SEL158_CHECK_MASK) == CRU_SEL158_WANT(0, 5) && (0x00001F01u & CRU_SEL158_CHECK_MASK) == CRU_SEL158_WANT(0, 1) &&
        (0x00001F21u & CRU_SEL158_CHECK_MASK) == CRU_SEL158_WANT(1, 1) && (0x00005F01u & CRU_SEL158_CHECK_MASK) != CRU_SEL158_WANT(0, 1),
        "读回判据：板上 0x1F05 = GPLL/6；0x1F01 = GPLL/2；0x1F21 = CPLL/2；bit14 = 1（PVTPLL 路径）不算");
}

// =====================================================================================================================
// KMD-HIB-GSUSP pwrsave：断电前挂起全部在槽组的逐槽判定。输入是 8 个槽的占用与 ack 结果；板上两组在槽那一刻与一次
// 挂起超时的原值见 docs/kmd/hibernate/group-suspend/testing.md。
// =====================================================================================================================
static void
PsSlot (RKG_PS_IN *In, uint32_t Slot, uint32_t State, uint32_t CanRun, uint32_t AckOk)
{
  In->Slots[Slot].Present = 1u;
  In->Slots[Slot].State = State;
  In->Slots[Slot].CanRun = CanRun;
  In->Slots[Slot].AckOk = AckOk;
}

void
TestPwrsave (void)
{
  RKG_PS_IN   In;
  RKG_PS_PLAN P;

  Section("KMD-HIB-GSUSP pwrsave");

  // 每槽第一次发什么请求：空槽不写，能运行的挂起，已终止 / 已挂起组的处理
  Check(RkgPsSlotRequest(0u, RKG_PS_GROUP_ACTIVE, 1u) == RKG_PS_ACT_NONE, "空槽 → 不发请求");
  Check(RkgPsSlotRequest(1u, RKG_PS_GROUP_ACTIVE, 1u) == RKG_PS_ACT_SUSPEND, "能运行的组 → SUSPEND");
  Check(RkgPsSlotRequest(1u, RKG_PS_GROUP_ACTIVE, 0u) == RKG_PS_ACT_TERMINATE, "有在槽但不能再运行 → TERMINATE");
  Check(RkgPsSlotRequest(1u, RKG_PS_GROUP_TERMINATED, 0u) == RKG_PS_ACT_TERMINATE, "已终止的组 → TERMINATE");
  Check(RkgPsSlotRequest(1u, RKG_PS_GROUP_DEAD, 0u) == RKG_PS_ACT_TERMINATE, "已判死、等用户销毁的组 → TERMINATE");
  Check(RkgPsSlotRequest(1u, RKG_PS_GROUP_CREATED, 0u) == RKG_PS_ACT_TERMINATE, "还没启动的组 → TERMINATE");
  Check(RkgPsSlotRequest(1u, RKG_PS_GROUP_SUSPENDED, 0u) == RKG_PS_ACT_NONE, "已挂起的组 → 不发请求");

  // 板上 D3 那一刻：2 个组在槽（`I sched: engine stop: 2 groups terminated`），其余 6 槽空。
  // 温路径不终止它们，全部挂起保留。
  memset(&In, 0, sizeof(In));
  In.SlotCount = 8u;
  In.HwOk = 1u;
  PsSlot(&In, 1u, RKG_PS_GROUP_ACTIVE, 1u, 1u);
  PsSlot(&In, 2u, RKG_PS_GROUP_ACTIVE, 1u, 1u);
  Check(RkgPsPlan(&In, &P) == RKG_PS_ALL_SUSPENDED, "板上 2 组在槽、全部确认 → all suspended（改前是终止 2 组）");
  Check(P.FirstMask == 0x6u && P.EscalateMask == 0u, "一次写槽 1、2（mask 0x6），没有要补发的终止");
  Check(P.SuspendCount == 2u && P.KeepCount == 2u && P.TerminateCount == 0u && P.NoAckCount == 0u,
        "发 2 个 SUSPEND、保留 2 组、终止 0 组、没有不 ack 的终止");
  Check(P.Slots[1].Res == RKG_PS_SLOT_KEPT && P.Slots[2].Res == RKG_PS_SLOT_KEPT, "两组都记挂起保留");
  Check(P.Slots[0].Res == RKG_PS_SLOT_EMPTY && P.Slots[1].Act == RKG_PS_ACT_SUSPEND && P.Slots[2].Act == RKG_PS_ACT_SUSPEND,
        "空槽不动，两槽的动作都是 suspend");

  // 板上一次挂起超时：CSG 2 的组 4099 等满 114238 us 没 ack，`0xc00000b5 acked 00000000 state 1`。
  // 温路径改发终止、只作废它，槽 1 的组照常保留。
  In.Slots[2].AckOk = 0u;
  Check(RkgPsPlan(&In, &P) == RKG_PS_MIXED, "一槽挂起超时 → mixed（其余组照常挂起）");
  Check(P.EscalateMask == 0x4u && P.Slots[2].Terminate == 1u, "槽 2 改发 TERMINATE（escalate mask 位 2）");
  Check(P.Slots[1].Res == RKG_PS_SLOT_KEPT && P.Slots[2].Res == RKG_PS_SLOT_TERM_TIMEOUT,
        "槽 1 保留挂起，槽 2 只作废自己（板上原值 0xc00000b5 acked 00000000 state 1, 114238 us）");
  Check(P.KeepCount == 1u && P.TerminateCount == 1u && P.SuspendCount == 2u && P.NoAckCount == 0u,
        "保留 1 组、终止 1 组；两个槽都发过 SUSPEND；超时不进 NoAckCount（补发那次另算）");
  Check(P.FirstMask == 0x6u, "第一批仍是一次写槽 1、2");

  // 清 L2/LSC 失败：挂起现场不保证已写回内存，刚挂起的组全部终止。
  In.Slots[2].AckOk = 1u;
  In.FlushFailed = 1u;
  Check(RkgPsPlan(&In, &P) == RKG_PS_FLUSH_FAIL, "清缓存失败 → flush failed（调用者退回冷路径）");
  Check(P.Slots[1].Res == RKG_PS_SLOT_TERM_FLUSH && P.Slots[2].Res == RKG_PS_SLOT_TERM_FLUSH,
        "两组都改成终止（刚挂起的组全部终止）");
  Check(P.KeepCount == 0u && P.TerminateCount == 2u && P.EscalateMask == 0u, "没有保留的组，两组记终止，不补发终止");
  In.FlushFailed = 0u;

  // 8 槽各种占用：空槽、能运行、已终止、已挂起、已判死、不能再运行、挂起超时、空槽
  memset(&In, 0, sizeof(In));
  In.SlotCount = 8u;
  In.HwOk = 1u;
  PsSlot(&In, 1u, RKG_PS_GROUP_ACTIVE, 1u, 1u);
  PsSlot(&In, 2u, RKG_PS_GROUP_TERMINATED, 0u, 1u);
  PsSlot(&In, 3u, RKG_PS_GROUP_SUSPENDED, 0u, 0u);
  PsSlot(&In, 4u, RKG_PS_GROUP_DEAD, 0u, 1u);
  PsSlot(&In, 5u, RKG_PS_GROUP_ACTIVE, 0u, 1u);
  PsSlot(&In, 6u, RKG_PS_GROUP_ACTIVE, 1u, 0u);
  Check(RkgPsPlan(&In, &P) == RKG_PS_MIXED, "8 槽混合占用 → mixed");
  Check(P.Slots[0].Res == RKG_PS_SLOT_EMPTY && P.Slots[7].Res == RKG_PS_SLOT_EMPTY, "两个空槽不动");
  Check(P.Slots[1].Res == RKG_PS_SLOT_KEPT && P.Slots[6].Res == RKG_PS_SLOT_TERM_TIMEOUT, "槽 1 保留、槽 6 挂起超时改终止");
  Check(P.Slots[2].Res == RKG_PS_SLOT_TERM_RUNNING && P.Slots[4].Res == RKG_PS_SLOT_TERM_RUNNING &&
        P.Slots[5].Res == RKG_PS_SLOT_TERM_RUNNING, "已终止、已判死与不能再运行的三组都终止并确认");
  Check(P.Slots[3].Res == RKG_PS_SLOT_ALREADY, "已在挂起状态的组只把槽空出");
  Check(P.FirstMask == (0x2u | 0x4u | 0x10u | 0x20u | 0x40u), "第一批写槽 1、2、4、5、6（mask 0x76）");
  Check(P.EscalateMask == 0x40u, "只有槽 6 补发终止");
  Check(P.KeepCount == 2u && P.TerminateCount == 4u && P.SuspendCount == 2u && P.NoAckCount == 0u,
        "保留 2 组（含本来挂起的）、终止 4 组、发过 2 个 SUSPEND");

  // 终止没 ack：按已终止处理，但计数给调用者退回冷路径
  memset(&In, 0, sizeof(In));
  In.SlotCount = 8u;
  In.HwOk = 1u;
  PsSlot(&In, 0u, RKG_PS_GROUP_ACTIVE, 0u, 0u);
  Check(RkgPsPlan(&In, &P) == RKG_PS_ALL_TERMINATED, "只有一个不能再运行、终止没 ack 的组 → all terminated");
  Check(P.Slots[0].Res == RKG_PS_SLOT_TERM_NOACK && P.NoAckCount == 1u && P.TerminateCount == 1u,
        "记 terminated (terminate not acked)，NoAckCount 1");

  // 硬件不可用：一个请求都不发，全部按终止收
  memset(&In, 0, sizeof(In));
  In.SlotCount = 8u;
  In.HwOk = 0u;
  PsSlot(&In, 1u, RKG_PS_GROUP_ACTIVE, 1u, 1u);
  PsSlot(&In, 2u, RKG_PS_GROUP_ACTIVE, 1u, 1u);
  Check(RkgPsPlan(&In, &P) == RKG_PS_ALL_TERMINATED, "硬件不可用 → all terminated");
  Check(P.FirstMask == 0u && P.EscalateMask == 0u, "不发任何请求（mask 都是 0）");
  Check(P.KeepCount == 0u && P.TerminateCount == 2u && P.NoAckCount == 2u, "两组按未 ack 的终止收，调用者退回冷路径");

  // 没有在槽组
  memset(&In, 0, sizeof(In));
  In.SlotCount = 8u;
  In.HwOk = 1u;
  Check(RkgPsPlan(&In, &P) == RKG_PS_EMPTY, "8 个空槽 → empty");
  Check(P.FirstMask == 0u && P.KeepCount == 0u && P.TerminateCount == 0u, "什么都不发、没有计数");

  // 槽数超过 8 时按 8 算（本板固件报 8）
  memset(&In, 0, sizeof(In));
  In.SlotCount = 9u;
  In.HwOk = 1u;
  Check(RkgPsPlan(&In, &P) == RKG_PS_EMPTY, "SlotCount 9 → 只判前 8 槽，其余不越界");

  // 全部终止
  memset(&In, 0, sizeof(In));
  In.SlotCount = 8u;
  In.HwOk = 1u;
  PsSlot(&In, 0u, RKG_PS_GROUP_TERMINATED, 0u, 1u);
  PsSlot(&In, 1u, RKG_PS_GROUP_DEAD, 0u, 1u);
  Check(RkgPsPlan(&In, &P) == RKG_PS_ALL_TERMINATED, "两组都已终止 → all terminated");
  Check(P.Slots[0].Res == RKG_PS_SLOT_TERM_RUNNING && P.Slots[1].Res == RKG_PS_SLOT_TERM_RUNNING,
        "都按 terminate 已确认记账");
}

// =====================================================================================================================
// KMD-HIB-GSUSP psengine：引擎挂起与恢复的状态转移，与"已挂起时到达提交"的去向。状态与动作的取值在 driver/pwrsave.h；
// 板上原值见 docs/kmd/hibernate/group-suspend/testing.md。
// =====================================================================================================================
void
TestPsEngine (void)
{
  Section("KMD-HIB-GSUSP psengine");

  // 转移表的每条边：可用（READY）、已挂起（SUSPENDED）、故障（LOST）、停止（OFF）、复位中（RESETTING）
  // 挂起：可用 → 已挂起；已挂起再挂起是幂等
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_SUSPEND, RKG_PS_ENG_READY) == RKG_PS_ENG_SUSPENDED, "挂起：可用 → 已挂起");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_SUSPEND, RKG_PS_ENG_SUSPENDED) == RKG_PS_ENG_SUSPENDED, "挂起：已挂起 → 已挂起（幂等）");
  // 恢复：已挂起 → 可用；可用再恢复是幂等
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_RESUME, RKG_PS_ENG_SUSPENDED) == RKG_PS_ENG_READY, "恢复：已挂起 → 可用");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_RESUME, RKG_PS_ENG_READY) == RKG_PS_ENG_READY, "恢复：可用 → 可用（幂等）");
  // 停止：可用 / 已挂起 / 故障 / 已停都能停；已停幂等
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_STOP, RKG_PS_ENG_READY) == RKG_PS_ENG_OFF, "停止：可用 → 已停");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_STOP, RKG_PS_ENG_SUSPENDED) == RKG_PS_ENG_OFF, "停止：已挂起 → 已停");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_STOP, RKG_PS_ENG_LOST) == RKG_PS_ENG_OFF, "停止：故障 → 已停");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_STOP, RKG_PS_ENG_OFF) == RKG_PS_ENG_OFF, "停止：已停 → 已停（幂等）");
  // 非法边：已停 / 故障 / 复位中不能挂起；已停 / 故障 / 复位中不能恢复；复位中不能停
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_SUSPEND, RKG_PS_ENG_OFF) == RKG_PS_ENG_ILLEGAL, "挂起：已停 → 不接受");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_SUSPEND, RKG_PS_ENG_LOST) == RKG_PS_ENG_ILLEGAL, "挂起：故障 → 不接受");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_SUSPEND, RKG_PS_ENG_RESETTING) == RKG_PS_ENG_ILLEGAL, "挂起：复位中 → 不接受（等复位结束）");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_RESUME, RKG_PS_ENG_OFF) == RKG_PS_ENG_ILLEGAL, "恢复：已停 → 不接受（要走完整 bringup）");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_RESUME, RKG_PS_ENG_LOST) == RKG_PS_ENG_ILLEGAL, "恢复：故障 → 不接受（走冷路径）");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_RESUME, RKG_PS_ENG_RESETTING) == RKG_PS_ENG_ILLEGAL, "恢复：复位中 → 不接受");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_STOP, RKG_PS_ENG_RESETTING) == RKG_PS_ENG_ILLEGAL, "停止：复位中 → 不接受");
  // 不认识的动作与状态
  Check(RkgPsEngineNext(3u, RKG_PS_ENG_READY) == RKG_PS_ENG_ILLEGAL, "未知动作 → 不接受");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_SUSPEND, 7u) == RKG_PS_ENG_ILLEGAL, "未知状态 → 不接受");

  // 板上 D3 那一刻：`power: uid 0xffffffff -> D3 (action 3), from D0, HwState FW_RUNNING, engine 1`
  // engine 1 = READY → 温路径挂起。
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_SUSPEND, 1u) == RKG_PS_ENG_SUSPENDED,
        "板上 engine 1（READY）+ action 3 → 已挂起");
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_RESUME, RKG_PS_ENG_SUSPENDED) == RKG_PS_ENG_READY,
        "板上同一时刻回到 D0 → 可用");

  // 板上一次挂起超时：`CSG 2 suspend request failed (group 4099, 0xc00000b5 acked 00000000 state 1, 114238 us)`
  // 那一刻挂起请求回失败、引擎状态退回 READY，
  // 接着走现行冷路径（STOP 仍成立）。
  Check(RkgPsEngineNext(RKG_PS_ENG_OP_STOP, RKG_PS_ENG_READY) == RKG_PS_ENG_OFF,
        "挂起超时（0xc00000b5 acked 0 state 1）退回 READY 后，冷路径停止仍成立");

  // 提交去向：可用、未判死、组在槽 → 就地推入
  Check(RkgPsSubmitRoute(RKG_PS_ENG_READY, 0u, 1u) == RKG_PS_SUB_PUSH, "可用 + 未判死 + 组在槽 → 就地推入");
  // 已挂起：入待发队列，不就地推入，也不报错（组不在槽、硬件可用也一样）
  Check(RkgPsSubmitRoute(RKG_PS_ENG_SUSPENDED, 0u, 0u) == RKG_PS_SUB_DEFER, "已挂起、组不在槽 → 只入队");
  Check(RkgPsSubmitRoute(RKG_PS_ENG_SUSPENDED, 0u, 1u) == RKG_PS_SUB_DEFER, "已挂起、组还在槽 → 仍然只入队");
  Check(RkgPsSubmitRoute(RKG_PS_ENG_SUSPENDED, 1u, 1u) == RKG_PS_SUB_DEFER, "已挂起 + 判死 → 只入队");
  // 其余不合"推入"条件的都只入队（判死、没绑槽、已停、复位中、故障）
  Check(RkgPsSubmitRoute(RKG_PS_ENG_READY, 1u, 1u) == RKG_PS_SUB_DEFER, "可用 + 判死 → 只入队");
  Check(RkgPsSubmitRoute(RKG_PS_ENG_READY, 0u, 0u) == RKG_PS_SUB_DEFER, "可用 + 组不在槽 → 只入队");
  Check(RkgPsSubmitRoute(RKG_PS_ENG_OFF, 0u, 0u) == RKG_PS_SUB_DEFER, "已停 → 只入队（不在这里拒收）");
  Check(RkgPsSubmitRoute(RKG_PS_ENG_RESETTING, 0u, 1u) == RKG_PS_SUB_DEFER, "复位中 → 只入队");
  Check(RkgPsSubmitRoute(RKG_PS_ENG_LOST, 0u, 1u) == RKG_PS_SUB_DEFER, "故障 → 只入队");
  // 板上 engine 1 那一刻的普通提交：可用、组在槽、没判死 → 推入
  Check(RkgPsSubmitRoute(1u, 0u, 1u) == RKG_PS_SUB_PUSH, "板上 engine 1 的提交 → 就地推入");
}

// =====================================================================================================================
// KMD-HIB-WARM pswarm：D3 走温路径还是冷路径。四个入参是 ActionType（ntpoapi.h 的 POWER_ACTION 0~8）、引擎状态、
// HwState 与开关 WarmPower。板上原值见 docs/kmd/hibernate/warm-power/testing.md。
// =====================================================================================================================
void
TestPsWarm (void)
{
  static const char *ActionNames[9] = { "None", "Reserved", "Sleep", "Hibernate", "Shutdown", "ShutdownReset", "ShutdownOff",
                                        "WarmEject", "DisplayOff" };
  uint32_t a;
  uint32_t Expect;
  uint32_t Got;

  Section("KMD-HIB-WARM pswarm");

  // ActionType 0~8 每个取值都输入一遍（PowerActionNone 到 PowerActionDisplayOff）。4~6 是关机系，永远冷路径；
  // 其余在引擎可用、HwState FW_RUNNING、开关开时走温路径。[SDK: ntpoapi.h]
  for (a = 0; a <= 8; a++) {
    Expect = (a >= RKG_PS_ACTION_SHUTDOWN && a <= RKG_PS_ACTION_SHUTDOWN_OFF) ? RKG_PS_POWER_COLD_ACTION : RKG_PS_POWER_WARM;
    Got = RkgPsPowerRoute(a, RKG_PS_ENG_READY, RKG_PS_HW_FW_RUNNING, 1u);
    Check(Got == Expect, "ActionType %u (%s) + engine READY + HwState FW_RUNNING + WarmPower 1 -> %s (got %s)", a, ActionNames[a],
          RkgPsPowerRouteName(Expect), RkgPsPowerRouteName(Got));
  }

  // 板上 D3 那一刻的原文：`power: uid 0xffffffff -> D3 (action 3), from D0, HwState FW_RUNNING, engine 1`
  // action 3 = PowerActionHibernate，engine 1 = READY。
  Check(RkgPsPowerRoute(3u, 1u, 3u, 1u) == RKG_PS_POWER_WARM, "板上 action 3 / engine 1 / HwState 3 / 开关 1 → 温路径");
  Check(strcmp(RkgPsPowerRouteName(RKG_PS_POWER_WARM), "warm") == 0, "温路径的名字是 warm");

  // 开关 WarmPower：键不存在时 StartDevice 按缺省 1 传入；0 = 现行冷路径；1 = 温；0xFFFFFFFF 非 0，归一成 1 后仍是温。
  Check(RkgPsPowerRoute(3u, 1u, 3u, 1u) == RKG_PS_POWER_WARM, "开关键不存在（缺省 1）→ 温路径");
  Check(RkgPsPowerRoute(3u, 1u, 3u, 0u) == RKG_PS_POWER_COLD_SWITCH, "开关 0 → 冷路径");
  Check(RkgPsPowerRoute(3u, 1u, 3u, 1u) == RKG_PS_POWER_WARM, "开关 1 → 温路径");
  Check(RkgPsPowerRoute(3u, 1u, 3u, 0xFFFFFFFFu) == RKG_PS_POWER_WARM, "开关 0xFFFFFFFF（非 0）→ 温路径");

  // 判定顺序：关机系先于开关；关机分支不看开关（SetPowerState 本来也另有分支）
  Check(RkgPsPowerRoute(4u, 1u, 3u, 0u) == RKG_PS_POWER_COLD_ACTION, "action 4（Shutdown）+ 开关 0 → 仍报关机系原因");

  // 引擎状态：可用与已挂起走温；已停、复位中、故障退回冷路径（已停要走完整 bringup，故障走冷路径）
  Check(RkgPsPowerRoute(3u, RKG_PS_ENG_SUSPENDED, RKG_PS_HW_OFF_KEPT, 1u) == RKG_PS_POWER_WARM,
        "已挂起 + 已断电保留内存再收到 D3 → 温路径（入口幂等）");
  Check(RkgPsPowerRoute(3u, RKG_PS_ENG_OFF, RKG_PS_HW_FW_RUNNING, 1u) == RKG_PS_POWER_COLD_ENGINE, "引擎已停 → 冷路径");
  Check(RkgPsPowerRoute(3u, RKG_PS_ENG_RESETTING, RKG_PS_HW_FW_RUNNING, 1u) == RKG_PS_POWER_COLD_ENGINE, "引擎复位中 → 冷路径");
  Check(RkgPsPowerRoute(3u, RKG_PS_ENG_LOST, RKG_PS_HW_FW_RUNNING, 1u) == RKG_PS_POWER_COLD_ENGINE, "引擎故障 → 冷路径");

  // HwState：FW_RUNNING 走温；OFF_KEPT 幂等走温；其余（OFF、ON、FW_LOADED、BROKEN）退回冷路径
  Check(RkgPsPowerRoute(3u, RKG_PS_ENG_READY, RKG_PS_HW_OFF_KEPT, 1u) == RKG_PS_POWER_WARM,
        "HwState OFF_KEPT + 引擎可用 → 温路径（幂等）");
  Check(RkgPsPowerRoute(3u, RKG_PS_ENG_READY, RKG_PS_HW_OFF, 1u) == RKG_PS_POWER_COLD_HW, "HwState OFF → 冷路径");
  Check(RkgPsPowerRoute(3u, RKG_PS_ENG_READY, RKG_PS_HW_ON, 1u) == RKG_PS_POWER_COLD_HW, "HwState ON（MCU 没跑）→ 冷路径");
  Check(RkgPsPowerRoute(3u, RKG_PS_ENG_READY, RKG_PS_HW_FW_LOADED, 1u) == RKG_PS_POWER_COLD_HW, "HwState FW_LOADED → 冷路径");
  Check(RkgPsPowerRoute(3u, RKG_PS_ENG_READY, RKG_PS_HW_BROKEN, 1u) == RKG_PS_POWER_COLD_HW, "HwState BROKEN → 冷路径");

  // 不认识的值按冷路径处理，不在这里猜
  Check(RkgPsPowerRoute(3u, 7u, RKG_PS_HW_FW_RUNNING, 1u) == RKG_PS_POWER_COLD_ENGINE, "未知引擎状态 7 → 冷路径");
  Check(RkgPsPowerRoute(3u, RKG_PS_ENG_READY, 9u, 1u) == RKG_PS_POWER_COLD_HW, "未知 HwState 9 → 冷路径");
  Check(RkgPsPowerRoute(9u, RKG_PS_ENG_READY, RKG_PS_HW_FW_RUNNING, 1u) == RKG_PS_POWER_WARM,
        "未知 ActionType 9 按非关机系处理 → 温路径（系统不会给，调用点另有 D3 判断）");

  // 五条返回值都有名字，不认识的回 "?"
  Check(strcmp(RkgPsPowerRouteName(RKG_PS_POWER_COLD_ACTION), "cold (shutdown action)") == 0, "冷路径原因：关机系");
  Check(strcmp(RkgPsPowerRouteName(RKG_PS_POWER_COLD_SWITCH), "cold (WarmPower 0)") == 0, "冷路径原因：开关 0");
  Check(strcmp(RkgPsPowerRouteName(RKG_PS_POWER_COLD_ENGINE), "cold (engine not ready)") == 0, "冷路径原因：引擎不可用");
  Check(strcmp(RkgPsPowerRouteName(RKG_PS_POWER_COLD_HW), "cold (hardware not running)") == 0, "冷路径原因：硬件没跑");
  Check(strcmp(RkgPsPowerRouteName(0x7FFFFFFFu), "?") == 0, "不认识的原因回 ?");
}

// =====================================================================================================================
// KMD-HIB-WARM pwresume：D0 温重启。选路（HwState、引擎状态、WarmPower）、五个失败步骤的名字与状态码、成功时的保留计数。
// 板上原值只有 action 3、HwState FW_RUNNING（3）、engine 1 与停引擎时终止的 2 个组
// 温断电后的 HwState OFF_KEPT（5）、engine SUSPENDED（4）
// 与保留 2 个组是推断：温路径未上板 [推断]。
// =====================================================================================================================
void
TestPsResume (void)
{
  static const uint32_t Steps[5] = { RKG_PS_WSTEP_POWER_ON, RKG_PS_WSTEP_RESET, RKG_PS_WSTEP_L2_ON, RKG_PS_WSTEP_FW,
                                     RKG_PS_WSTEP_ENGINE };
  static const char *StepNames[5] = { "power on", "reset soft", "l2 on", "firmware reload and start", "engine resume" };
  static const int32_t FailStatus[5] = { (int32_t)0xC00000B5u, (int32_t)0xC000009Au, (int32_t)0xC00000BBu,
                                         (int32_t)0xC0000185u, (int32_t)0xC000000Du };
  RKG_PS_WARM_RESUME Out;
  RKG_PS_WARM_RESUME Warm;
  uint32_t i;

  Section("KMD-HIB-WARM pwresume");

  // 选路：断电保留内存 + 已挂起 + 开关 1 → 温重启；其余各回一个原因
  Check(RkgPsWarmResumeRoute(RKG_PS_HW_OFF_KEPT, RKG_PS_ENG_SUSPENDED, 1u) == RKG_PS_RESUME_WARM,
        "OFF_KEPT + 已挂起 + 开关 1 → 温重启");
  Check(RkgPsWarmResumeRoute(RKG_PS_HW_OFF_KEPT, RKG_PS_ENG_SUSPENDED, 0xFFFFFFFFu) == RKG_PS_RESUME_WARM,
        "开关 0xFFFFFFFF（非 0）→ 温重启");
  Check(RkgPsWarmResumeRoute(RKG_PS_HW_OFF_KEPT, RKG_PS_ENG_SUSPENDED, 0u) == RKG_PS_RESUME_COLD_SWITCH, "开关 0 → 冷 bringup");
  Check(RkgPsWarmResumeRoute(RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_SUSPENDED, 1u) == RKG_PS_RESUME_COLD_STATE,
        "HwState FW_RUNNING（没有保留内存）→ 冷 bringup");
  Check(RkgPsWarmResumeRoute(RKG_PS_HW_OFF, RKG_PS_ENG_SUSPENDED, 1u) == RKG_PS_RESUME_COLD_STATE, "HwState OFF → 冷 bringup");
  Check(RkgPsWarmResumeRoute(9u, RKG_PS_ENG_SUSPENDED, 1u) == RKG_PS_RESUME_COLD_STATE, "未知 HwState 9 → 冷 bringup");
  Check(RkgPsWarmResumeRoute(RKG_PS_HW_OFF_KEPT, RKG_PS_ENG_READY, 1u) == RKG_PS_RESUME_COLD_ENGINE,
        "引擎可用（没挂起）→ 冷 bringup");
  Check(RkgPsWarmResumeRoute(RKG_PS_HW_OFF_KEPT, RKG_PS_ENG_OFF, 1u) == RKG_PS_RESUME_COLD_ENGINE, "引擎已停 → 冷 bringup");
  Check(RkgPsWarmResumeRoute(RKG_PS_HW_OFF_KEPT, 7u, 1u) == RKG_PS_RESUME_COLD_ENGINE, "未知引擎状态 7 → 冷 bringup");
  Check(RkgPsWarmResumeRoute(RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_READY, 0u) == RKG_PS_RESUME_COLD_SWITCH,
        "开关 0 先于状态判（明确要求现行行为）");

  // 原因名：与 reference.md 的表逐字相同
  Check(strcmp(RkgPsWarmResumeRouteName(RKG_PS_RESUME_WARM), "warm") == 0, "原因名：warm");
  Check(strcmp(RkgPsWarmResumeRouteName(RKG_PS_RESUME_COLD_SWITCH), "cold (WarmPower 0)") == 0, "原因名：开关 0");
  Check(strcmp(RkgPsWarmResumeRouteName(RKG_PS_RESUME_COLD_STATE), "cold (HwState not OFF_KEPT)") == 0,
        "原因名：状态不是 OFF_KEPT");
  Check(strcmp(RkgPsWarmResumeRouteName(RKG_PS_RESUME_COLD_ENGINE), "cold (engine not suspended)") == 0, "原因名：引擎没挂起");
  Check(strcmp(RkgPsWarmResumeRouteName(0x7FFFFFFFu), "?") == 0, "不认识的原因回 ?");

  // 五步各失败一组：判退回冷 bringup（Ok = 0），步骤名与状态码原样；保留计数照旧带出
  for (i = 0; i < 5; i++) {
    RkgPsWarmResumeOutcome(2u, 3u, Steps[i], FailStatus[i], &Out);
    Check(Out.Ok == 0u, "步骤 %s 失败 → 退回冷 bringup", StepNames[i]);
    Check(Out.Step == Steps[i] && Out.Status == FailStatus[i], "步骤 %s 的步骤码与状态码原样（step %u status 0x%08x）",
          StepNames[i], Out.Step, (uint32_t)Out.Status);
    Check(strcmp(RkgPsWarmStepName(Steps[i]), StepNames[i]) == 0, "失败行用的步骤名：%s", StepNames[i]);
    Check(Out.GroupsKept == 2u && Out.Vms == 3u, "失败时保留计数仍取自保留值（2 组、3 VM）");
  }

  // 成功一组：组数与 VM 数取自保留值
  RkgPsWarmResumeOutcome(2u, 3u, RKG_PS_WSTEP_DONE, 0, &Warm);
  Check(Warm.Ok == 1u, "温重启成功 → 不退回冷 bringup");
  Check(Warm.Step == RKG_PS_WSTEP_DONE && Warm.Status == 0, "成功时步骤归一成 DONE、状态码 0");
  Check(Warm.GroupsKept == 2u && Warm.Vms == 3u, "成功行写 N=2 组、M=3 VM（取自 PsSuspendedGroups / PsUnboundVms）");
  Check(strcmp(RkgPsWarmStepName(RKG_PS_WSTEP_DONE), "none") == 0, "成功行的步骤名是 none");
  Check(strcmp(RkgPsWarmStepName(0x7FFFFFFFu), "?") == 0, "不认识的步骤回 ?");

  // 非负状态码（信息类）也算成功；没有保留的组时计数是 0
  RkgPsWarmResumeOutcome(0u, 0u, RKG_PS_WSTEP_ENGINE, 0x103, &Warm);
  Check(Warm.Ok == 1u && Warm.Step == RKG_PS_WSTEP_DONE, "非负状态码 0x103 也算成功、步骤归一成 DONE");
  Check(Warm.GroupsKept == 0u && Warm.Vms == 0u, "没有保留的组与 VM 时写 0");
}

// =====================================================================================================================
// KMD-HIB-SEGF pwseg：段的保留标志。两个段的实际取值（光圈段与可扫描内存段）、四种合法组合、缺待机位的归一与
// 非法组合的拒绝。位值见 [SDK: shared/d3dkmddi.h]；四种合法组合由下面的用例逐一核对。
// 光圈段的基值取自 driver/dispout_calc.c 的 RkgDispCalcApertureSeg：光圈段 = Aperture|CpuVisible（不报在光圈段上
// 无效的 PopulatedFromSystemMemory），可扫描段 = CpuVisible|PopulatedFromSystemMemory，GpuDisplay = 1 时另加
// DirectFlip（0x400）。
// =====================================================================================================================
void
TestPsSegFlags (void)
{
  static const struct {
    const char *Name;
    uint32_t    Base;
  } Segs[] = {
    { "aperture (segment 0)",              0x001u | 0x004u },
    { "scanout (segment 1, GpuDisplay 0)", 0x004u | 0x040u },
    { "scanout (segment 1, GpuDisplay 1)", 0x004u | 0x040u | 0x400u }
  };
  static const uint32_t Legal[4] = { 0x180u, 0x280u, 0x080u, 0x000u };
  static const char    *WantNames[8] = { "0/0/0", "1/0/0", "0/1/0", "1/1/0", "0/0/1", "1/0/1", "0/1/1", "1/1/1" };
  uint32_t Keep;
  uint32_t Rc;
  uint32_t i;
  uint32_t w;
  uint32_t N;

  Section("KMD-HIB-SEGF pwseg");

  // 两个段各一组：按原样用 qai.c 的入参（待机 + 休眠）求保留位，再拼到段的基值上。结果是四种合法组合之一。
  for (i = 0; i < 3; i++) {
    Keep = 0;
    Rc = RkgPsSegPreserve(RKG_PS_SEG_KEEP_STANDBY | RKG_PS_SEG_KEEP_HIBERNATE, &Keep);
    Check(Rc == RKG_PS_SEG_LEGAL && Keep == 0x180u, "%s: standby+hibernate -> 0x%03X (1/1/0), %s", Segs[i].Name, Keep,
          RkgPsSegPreserveName(Rc));
    Check(RkgPsSegPreserveLegal(Segs[i].Base | Keep) == 1u, "%s: flags 0x%08X are one of the four legal combinations",
          Segs[i].Name, Segs[i].Base | Keep);
  }

  // 四种合法组合原样接受，输出与输入相同
  for (i = 0; i < 4; i++) {
    Keep = 0xFFFFFFFFu;
    Rc = RkgPsSegPreserve(Legal[i], &Keep);
    Check(Rc == RKG_PS_SEG_LEGAL && Keep == Legal[i], "legal 0x%03X stays 0x%03X", Legal[i], Keep);
    Check(RkgPsSegPreserveLegal(Legal[i]) == 1u, "legal 0x%03X is accepted by the predicate", Legal[i]);
  }

  // 缺待机位的休眠位补上待机位（两个休眠位都要求同时设待机位）
  Rc = RkgPsSegPreserve(RKG_PS_SEG_KEEP_HIBERNATE, &Keep);
  Check(Rc == RKG_PS_SEG_NORMALIZED && Keep == 0x180u, "hibernate only (0/1/0) -> 0x180 (1/1/0), %s",
        RkgPsSegPreserveName(Rc));
  Rc = RkgPsSegPreserve(RKG_PS_SEG_KEEP_PARTIAL, &Keep);
  Check(Rc == RKG_PS_SEG_NORMALIZED && Keep == 0x280u, "partial only (0/0/1) -> 0x280 (1/0/1), %s",
        RkgPsSegPreserveName(Rc));
  Check(RkgPsSegPreserveLegal(Keep) == 1u, "normalized 0x280 is one of the four legal combinations");

  // 非法组合拒绝：两个休眠位都设但没设待机位、三个保留位全设、带三个保留位以外的位。拒绝时不设任何位。
  Rc = RkgPsSegPreserve(RKG_PS_SEG_KEEP_HIBERNATE | RKG_PS_SEG_KEEP_PARTIAL, &Keep);
  Check(Rc == RKG_PS_SEG_REFUSED && Keep == 0u, "both hibernate bits without standby (0/1/1) is refused (out 0x%03X)", Keep);
  Rc = RkgPsSegPreserve(RKG_PS_SEG_KEEP_STANDBY | RKG_PS_SEG_KEEP_HIBERNATE | RKG_PS_SEG_KEEP_PARTIAL, &Keep);
  Check(Rc == RKG_PS_SEG_REFUSED && Keep == 0u, "all three bits (1/1/1) is refused (out 0x%03X)", Keep);
  Rc = RkgPsSegPreserve(0x400u, &Keep);
  Check(Rc == RKG_PS_SEG_REFUSED && Keep == 0u, "a bit outside the three preserve bits is refused (out 0x%03X)", Keep);
  Check(RkgPsSegPreserveLegal(0x380u) == 0u, "1/1/1 is not legal");
  Check(RkgPsSegPreserveLegal(0x300u) == 0u, "0/1/1 is not legal");

  // 三个保留位的 8 种取值全走一遍：只有 4 种原样合法、2 种补待机位后合法、2 种拒绝；出口只有四种组合
  N = 0;
  for (w = 0; w < 8; w++) {
    uint32_t Want = ((w & 1u) ? RKG_PS_SEG_KEEP_STANDBY : 0u) | ((w & 2u) ? RKG_PS_SEG_KEEP_HIBERNATE : 0u) |
                    ((w & 4u) ? RKG_PS_SEG_KEEP_PARTIAL : 0u);
    uint32_t Got = 0xFFFFFFFFu;

    Rc = RkgPsSegPreserve(Want, &Got);
    Check(Rc != RKG_PS_SEG_LEGAL || Got == Want, "%s: legal input is not changed", WantNames[w]);
    Check(Rc != RKG_PS_SEG_NORMALIZED || (Got != Want && RkgPsSegPreserveLegal(Got) == 1u),
          "%s: normalized output is legal", WantNames[w]);
    Check(Rc != RKG_PS_SEG_REFUSED || Got == 0u, "%s: refused output is 0", WantNames[w]);
    if (Rc != RKG_PS_SEG_REFUSED) {
      Check(RkgPsSegPreserveLegal(Got) == 1u, "%s: output 0x%03X is one of the four legal combinations", WantNames[w], Got);
      N++;
    }
  }
  Check(N == 6u, "of the 8 bit patterns, 6 yield a legal combination (4 kept, 2 normalized) and 2 are refused");

  Check(strcmp(RkgPsSegPreserveName(RKG_PS_SEG_LEGAL), "legal") == 0, "name: legal");
  Check(strcmp(RkgPsSegPreserveName(RKG_PS_SEG_NORMALIZED), "normalized") == 0, "name: normalized");
  Check(strcmp(RkgPsSegPreserveName(RKG_PS_SEG_REFUSED), "refused") == 0, "name: refused");
  Check(strcmp(RkgPsSegPreserveName(0x7FFFFFFFu), "?") == 0, "unknown result -> ?");
}

// =====================================================================================================================
// KMD-HIB-CYCLE pscycle：电源循环测试入口的开关与入参判定。开关缺省 0 与 1、OffMs（0、500、501、0xFFFFFFFF）、
// Mode（0、1、2、0xFFFFFFFF）、HwState 与引擎状态各一组。板上 D3 那一刻的上下文的 HwState（FW_RUNNING = 3）与引擎
// 状态（1 = READY）按原样输入；那一刻的 ActionType 3
// 不进纯函数——这个入口由用户态直接发 Escape，没有系统给的 ActionType，只借用同一套硬件与引擎状态。
// =====================================================================================================================
void
TestPsCycle (void)
{
  static const uint32_t OffMs[4] = { 0u, 500u, 501u, 0xFFFFFFFFu };
  static const uint32_t OffExpect[4] = { RKG_PS_PC_OK, RKG_PS_PC_OK, RKG_PS_PC_REF_OFFMS, RKG_PS_PC_REF_OFFMS };
  static const uint32_t Mode[4] = { 0u, 1u, 2u, 0xFFFFFFFFu };
  static const uint32_t ModeExpect[4] = { RKG_PS_PC_OK, RKG_PS_PC_OK, RKG_PS_PC_REF_MODE, RKG_PS_PC_REF_MODE };
  uint32_t i;

  Section("KMD-HIB-CYCLE pscycle");

  // OffMs：0 与 500 接受，501 与 0xFFFFFFFF 越界拒绝
  for (i = 0; i < 4; i++) {
    Check(RkgPsPowerCycleCheck(OffMs[i], 0u, 1u, RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_READY) == OffExpect[i],
          "OffMs %u -> %s", OffMs[i], RkgPsPowerCycleReasonName(OffExpect[i]));
  }

  // Mode：0 温、1 冷接受；2 与 0xFFFFFFFF 拒绝
  for (i = 0; i < 4; i++) {
    Check(RkgPsPowerCycleCheck(0u, Mode[i], 1u, RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_READY) == ModeExpect[i],
          "Mode %u -> %s", Mode[i], RkgPsPowerCycleReasonName(ModeExpect[i]));
  }

  // 开关键：缺省 0 拒绝；1 接受；非 0（注册表 0xFFFFFFFF，StartDevice 归一成 1）也接受
  Check(RkgPsPowerCycleCheck(0u, 0u, 0u, RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_READY) == RKG_PS_PC_REF_SWITCH,
        "开关缺省 0 -> 拒绝");
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_READY) == RKG_PS_PC_OK, "开关 1 -> 接受");
  Check(RkgPsPowerCycleCheck(0u, 1u, 0xFFFFFFFFu, RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_READY) == RKG_PS_PC_OK,
        "开关 0xFFFFFFFF（非 0）-> 接受");

  // 判定顺序：开关先于参数；OffMs 先于 Mode
  Check(RkgPsPowerCycleCheck(501u, 2u, 0u, RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_READY) == RKG_PS_PC_REF_SWITCH,
        "判定顺序：开关先于 OffMs 与 Mode");
  Check(RkgPsPowerCycleCheck(501u, 2u, 1u, RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_READY) == RKG_PS_PC_REF_OFFMS,
        "判定顺序：OffMs 先于 Mode");

  // 板上那一刻的 HwState 3 与 engine 1，开关 1：温模式 OffMs 0、冷模式 OffMs 500 都接受
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, 3u, 1u) == RKG_PS_PC_OK, "板上 HwState 3 / engine 1 / 开关 1 -> 接受");
  Check(RkgPsPowerCycleCheck(500u, 1u, 1u, 3u, 1u) == RKG_PS_PC_OK, "板上状态 + OffMs 500 + 冷模式 -> 接受");

  // 状态不允许：HwState 不是 FW_RUNNING（OFF、ON、FW_LOADED、BROKEN、OFF_KEPT、未知 9）
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, RKG_PS_HW_OFF, RKG_PS_ENG_READY) == RKG_PS_PC_REF_HW, "HwState OFF -> 拒绝");
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, RKG_PS_HW_ON, RKG_PS_ENG_READY) == RKG_PS_PC_REF_HW, "HwState ON -> 拒绝");
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, RKG_PS_HW_FW_LOADED, RKG_PS_ENG_READY) == RKG_PS_PC_REF_HW,
        "HwState FW_LOADED -> 拒绝");
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, RKG_PS_HW_BROKEN, RKG_PS_ENG_READY) == RKG_PS_PC_REF_HW, "HwState BROKEN -> 拒绝");
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, RKG_PS_HW_OFF_KEPT, RKG_PS_ENG_READY) == RKG_PS_PC_REF_HW,
        "HwState OFF_KEPT（上一次循环没收尾）-> 拒绝");
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, 9u, RKG_PS_ENG_READY) == RKG_PS_PC_REF_HW, "未知 HwState 9 -> 拒绝");

  // 引擎不是 READY：已停、复位中、故障、已挂起
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_OFF) == RKG_PS_PC_REF_ENGINE, "引擎已停 -> 拒绝");
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_RESETTING) == RKG_PS_PC_REF_ENGINE,
        "引擎复位中 -> 拒绝");
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_LOST) == RKG_PS_PC_REF_ENGINE, "引擎故障 -> 拒绝");
  Check(RkgPsPowerCycleCheck(0u, 0u, 1u, RKG_PS_HW_FW_RUNNING, RKG_PS_ENG_SUSPENDED) == RKG_PS_PC_REF_ENGINE,
        "引擎已挂起 -> 拒绝");

  // 原因名与文档的表逐字相同，不认识的回 ?
  Check(strcmp(RkgPsPowerCycleReasonName(RKG_PS_PC_REF_SWITCH), "refused (PowerCycleTest 0)") == 0, "原因名：开关 0");
  Check(strcmp(RkgPsPowerCycleReasonName(RKG_PS_PC_REF_OFFMS), "refused (OffMs out of range)") == 0, "原因名：OffMs 越界");
  Check(strcmp(RkgPsPowerCycleReasonName(RKG_PS_PC_REF_MODE), "refused (Mode not 0 or 1)") == 0, "原因名：Mode 非法");
  Check(strcmp(RkgPsPowerCycleReasonName(RKG_PS_PC_REF_HW), "refused (HwState not FW_RUNNING)") == 0, "原因名：HwState");
  Check(strcmp(RkgPsPowerCycleReasonName(RKG_PS_PC_REF_ENGINE), "refused (engine not Ready)") == 0, "原因名：引擎");
  Check(strcmp(RkgPsPowerCycleReasonName(0x7FFFFFFFu), "?") == 0, "不认识的原因回 ?");
}

// =====================================================================================================================
// KMD-HIB-WARM psentry：渲染引擎入口的放行判定。入参是引擎状态（render.h 的 RKGPU_ENGINE_*）与"rundown 已收掉"
// （取 ExAcquireRundownProtection 的结果）。三条序列按板上的原值回放：引擎状态 4 = SUSPENDED、1 = READY、0 = OFF
// 失败那一次是 `D escape PANTHOR_DEV_QUERY -> 0xc0000184`
// 判定顺序固定：状态 → rundown。
// =====================================================================================================================
void
TestPsEntry (void)
{
  // 一段序列的一步：说明、引擎状态、rundown 是否已收掉、期望的放行判定
  static const struct {
    const char *Step;
    uint32_t    State;
    uint32_t    Closed;
    uint32_t    Want;
  } Warm[] = {
    { "温循环之前：引擎 READY、rundown 可用",                         1u, 0u, RKG_PS_GATE_OK },
    { "温断电：置 SUSPENDED 后收掉 rundown（板上 engine: suspended）", 4u, 1u, RKG_PS_GATE_REF_STATE },
    { "温重启：重开 rundown 后置回 READY（板上 engine: resumed）",     1u, 0u, RKG_PS_GATE_OK },
    { "修复前：置回 READY 但 rundown 仍收掉（板上 0xc0000184）",       1u, 1u, RKG_PS_GATE_REF_RUNDOWN },
  };
  static const struct {
    const char *Step;
    uint32_t    State;
    uint32_t    Closed;
    uint32_t    Want;
  } Rollback[] = {
    { "温断电：置 SUSPENDED 后收掉 rundown",                           4u, 1u, RKG_PS_GATE_REF_STATE },
    { "组挂起失败：重开 rundown 后改回 READY（不走冷路径也要放行）",    1u, 0u, RKG_PS_GATE_OK },
  };
  static const struct {
    const char *Step;
    uint32_t    State;
    uint32_t    Closed;
    uint32_t    Want;
  } Cold[] = {
    { "冷拆除：引擎置 OFF 后收掉 rundown",                             0u, 1u, RKG_PS_GATE_REF_STATE },
    { "冷重装：START 重开 rundown 后置回 READY",                       1u, 0u, RKG_PS_GATE_OK },
  };
  static const char *StateNames[6] = { "OFF", "READY", "RESETTING", "LOST", "SUSPENDED", "未知 5" };
  uint32_t i;
  uint32_t s;

  Section("KMD-HIB-WARM psentry");

  // 三条序列：每一步的放行判定
  for (i = 0; i < 4; i++) {
    Check(RkgPsEntryGate(Warm[i].State, Warm[i].Closed) == Warm[i].Want, "温路径第 %u 步 %s -> %s", i + 1, Warm[i].Step,
          RkgPsEntryGateName(Warm[i].Want));
  }
  for (i = 0; i < 2; i++) {
    Check(RkgPsEntryGate(Rollback[i].State, Rollback[i].Closed) == Rollback[i].Want, "挂起失败回退第 %u 步 %s -> %s",
          i + 1, Rollback[i].Step, RkgPsEntryGateName(Rollback[i].Want));
  }
  for (i = 0; i < 2; i++) {
    Check(RkgPsEntryGate(Cold[i].State, Cold[i].Closed) == Cold[i].Want, "冷路径第 %u 步 %s -> %s", i + 1, Cold[i].Step,
          RkgPsEntryGateName(Cold[i].Want));
  }

  // 状态先于 rundown 判：挂起期间两者都不合格，报"不是 READY"，挂起请求的拒绝行才不会消失
  Check(RkgPsEntryGate(RKG_PS_ENG_SUSPENDED, 1u) == RKG_PS_GATE_REF_STATE, "SUSPENDED + rundown 已收掉 -> 报状态");
  Check(RkgPsEntryGate(RKG_PS_ENG_SUSPENDED, 0u) == RKG_PS_GATE_REF_STATE, "SUSPENDED + rundown 可用 -> 报状态");

  // 状态 × rundown 的全表：只有 READY + rundown 可用放行；READY + 已收掉单列 rundown 原因
  for (s = 0; s < 6; s++) {
    uint32_t Want0 = (s == RKG_PS_ENG_READY) ? RKG_PS_GATE_OK : RKG_PS_GATE_REF_STATE;

    Check(RkgPsEntryGate(s, 0u) == Want0, "%s + rundown 可用 -> %s", StateNames[s], RkgPsEntryGateName(Want0));
    Check(RkgPsEntryGate(s, 1u) == ((s == RKG_PS_ENG_READY) ? RKG_PS_GATE_REF_RUNDOWN : RKG_PS_GATE_REF_STATE),
          "%s + rundown 已收掉 -> %s", StateNames[s],
          RkgPsEntryGateName((s == RKG_PS_ENG_READY) ? RKG_PS_GATE_REF_RUNDOWN : RKG_PS_GATE_REF_STATE));
  }
  Check(RkgPsEntryGate(RKG_PS_ENG_READY, 0xFFFFFFFFu) == RKG_PS_GATE_REF_RUNDOWN,
        "rundown 标志取非 0（0xFFFFFFFF）也按已收掉算");

  // 原因名与 reference.md 的表逐字相同，不认识的回 ?
  Check(strcmp(RkgPsEntryGateName(RKG_PS_GATE_OK), "ok") == 0, "原因名：ok");
  Check(strcmp(RkgPsEntryGateName(RKG_PS_GATE_REF_STATE), "refused (engine not Ready)") == 0, "原因名：状态");
  Check(strcmp(RkgPsEntryGateName(RKG_PS_GATE_REF_RUNDOWN), "refused (rundown completed)") == 0, "原因名：rundown");
  Check(strcmp(RkgPsEntryGateName(0x7FFFFFFFu), "?") == 0, "不认识的原因回 ?");
}

// =====================================================================================================================
// KMD-HIB-CYCLE coldlost：可恢复冷路径的冷丢失标志与退役表的上报顺序。组状态取板上原值：冷拆除之后旧组 4103 保持
// `state 2`（TERMINATED），fence 307689 被取消后又按完成报出；
// 同一次冷循环里用户态看到 `submit=ok`、`completed=21736`、`data=21735`，差的那一条就是被丢掉的作业
// 温路径反例取同一批退役项但入口为温（ColdEntry 0）。
// =====================================================================================================================
void
TestColdLost (void)
{
  // 一批退役项：两个早已完成、被取消的 307689、之后在旧组上到达的 307690（fence 取板上的原值）
  static const RKG_PS_RETIRE_IN Board[] = {
    { 307687u, 0u },   // 冷拆除前已报出的普通完成
    { 307688u, 0u },
    { 307689u, 1u },   // 板上被取消的那一条：冷丢失
    { 307690u, 1u },   // 旧组之后的提交：只登记、不执行
  };
  static const RKG_PS_RETIRE_IN Warm[] = {
    { 307687u, 0u },
    { 307688u, 0u },
    { 307689u, 0u },   // 温路径的单组终止：不置冷丢失，照旧按完成报
  };
  RKG_PS_REPORT_PLAN Plan;
  uint32_t i;

  Section("KMD-HIB-CYCLE coldlost");

  // 冷丢失标志：入口 × 状态 × 销毁的全表
  Check(RkgPsColdLostMark(1u, 2u, 0u) == RKG_PS_COLD_MARK, "冷入口 + 板上 state 2（TERMINATED）+ 未销毁 -> 置");
  Check(RkgPsColdLostMark(1u, RKG_PS_GROUP_ACTIVE, 0u) == RKG_PS_COLD_MARK, "冷入口 + 在槽 ACTIVE -> 置");
  Check(RkgPsColdLostMark(1u, RKG_PS_GROUP_CREATED, 0u) == RKG_PS_COLD_MARK, "冷入口 + 未绑槽 CREATED -> 置");
  Check(RkgPsColdLostMark(1u, RKG_PS_GROUP_SUSPENDED, 0u) == RKG_PS_COLD_MARK, "冷入口 + 挂起 SUSPENDED -> 置");
  Check(RkgPsColdLostMark(0u, 2u, 0u) == RKG_PS_COLD_KEEP, "温入口（D3 / 停设备 / 单组终止）+ state 2 -> 不置");
  Check(RkgPsColdLostMark(0u, RKG_PS_GROUP_ACTIVE, 0u) == RKG_PS_COLD_KEEP, "温入口 + 在槽 ACTIVE -> 不置");
  Check(RkgPsColdLostMark(0u, RKG_PS_GROUP_SUSPENDED, 0u) == RKG_PS_COLD_KEEP, "温入口 + 挂起 SUSPENDED -> 不置（入口传 0 的路径）");
  Check(RkgPsColdLostMark(1u, 2u, 1u) == RKG_PS_COLD_KEEP, "已销毁的组 -> 不置");
  Check(RkgPsColdLostMark(1u, RKG_PS_GROUP_DEAD, 0u) == RKG_PS_COLD_SKIP_DEAD, "复位后清表的 DEAD 组 -> 不置");
  Check(strcmp(RkgPsColdLostMarkName(RKG_PS_COLD_MARK), "mark") == 0, "标志名：mark");
  Check(strcmp(RkgPsColdLostMarkName(RKG_PS_COLD_KEEP), "keep (not a cold entry)") == 0, "标志名：keep");
  Check(strcmp(RkgPsColdLostMarkName(RKG_PS_COLD_SKIP_DEAD), "skip (dead group)") == 0, "标志名：skip");
  Check(strcmp(RkgPsColdLostMarkName(0x7FFFFFFFu), "?") == 0, "不认识的标志名回 ?");

  // 板上这一批：故障之前的两条普通项先报一次完成（307688），再按 fence 升序报两条故障（307689、307690），最后报完成
  // （307690）。故障之后的普通项不得先于故障报完成。
  Check(RkgPsRetireReportPlan(Board, 4u, &Plan) == 4u, "板上这一批 -> 4 步（1 完成 + 2 故障 + 1 完成）");
  Check(Plan.Faults == 2u, "故障 2 条（被取消的 307689 与旧组之后的 307690）");
  Check(Plan.Step[0].Kind == RKG_PS_REPORT_DONE && Plan.Step[0].FenceId == 307688u, "第 1 步：故障之前的完成 fence 307688");
  Check(Plan.Step[1].Kind == RKG_PS_REPORT_FAULT && Plan.Step[1].FenceId == 307689u, "第 2 步：故障 fence 307689");
  Check(Plan.Step[2].Kind == RKG_PS_REPORT_FAULT && Plan.Step[2].FenceId == 307690u, "第 3 步：故障 fence 307690");
  Check(Plan.Step[3].Kind == RKG_PS_REPORT_DONE && Plan.Step[3].FenceId == 307690u, "第 4 步：完成 fence 307690（这一批最后一项）");
  for (i = 0; i < Plan.Steps; i++) {
    Check(Plan.Step[i].Kind != RKG_PS_REPORT_DONE || (int32_t)(Plan.Step[i].FenceId - 307689u) < 0 || i + 1u == Plan.Steps,
          "第一个故障 307689 之后、最后一步之前不许出现普通完成（第 %u 步）", i + 1u);
  }

  // 空包：旧组上只有一条冷丢失项 -> 故障在前、完成在后
  {
    static const RKG_PS_RETIRE_IN NullPkt[] = { { 307691u, 1u } };

    Check(RkgPsRetireReportPlan(NullPkt, 1u, &Plan) == 2u, "空包（冷丢失）-> 2 步");
    Check(Plan.Step[0].Kind == RKG_PS_REPORT_FAULT && Plan.Step[0].FenceId == 307691u, "空包第 1 步：故障");
    Check(Plan.Step[1].Kind == RKG_PS_REPORT_DONE && Plan.Step[1].FenceId == 307691u, "空包第 2 步：完成");
  }

  // 温路径反例：同一批退役项没有冷丢失项 -> 只有一条完成，与改前逐字相同
  Check(RkgPsRetireReportPlan(Warm, 3u, &Plan) == 1u, "温路径这一批 -> 1 步（只有完成）");
  Check(Plan.Faults == 0u && Plan.Completed == 307689u, "温路径：0 条故障，完成 fence 307689");

  // 一批全是普通完成：仍然只报连续最大的一条
  {
    static const RKG_PS_RETIRE_IN Plain[] = { { 400000u, 0u }, { 400001u, 0u }, { 400002u, 0u } };

    Check(RkgPsRetireReportPlan(Plain, 3u, &Plan) == 1u && Plan.Step[0].FenceId == 400002u, "普通一批 -> 只报最大 fence");
  }

  // 边界：0 项、超过一批上限、空指针都不报
  Check(RkgPsRetireReportPlan(Board, 0u, &Plan) == 0u, "0 项 -> 不报");
  Check(RkgPsRetireReportPlan(Board, RKG_PS_REPORT_MAX + 1u, &Plan) == 0u, "超过一批上限 -> 不报（留给下一次推进）");
  Check(RkgPsRetireReportPlan(Board, 4u, NULL) == 0u, "Out 为空 -> 不报");
  Check(RkgPsRetireReportPlan(NULL, 4u, &Plan) == 0u, "In 为空 -> 不报");
}

// =====================================================================================================================
// KMD-PWR-CLK gpuclk runtime：运行中切换频率的三条纯判定——HwState 闸门、读回核对、写回原值。
//   真实输入：板上的 CLKSEL_CON158 实测值 0x1F05（GPLL ÷6 = 198）、
//   0x1F01（GPLL ÷2 = 594）、0x1F21（CPLL ÷2 = 750）
//   297、396 的编码按 gpuclk.h 的分频推出（GPLL ÷4、÷3）。
//   两个写值照 CRU 的 hiword 写使能模拟：低 16 位的第 i 位在 hiword 的第 i 位为 1 时才改变。判据：
//     1. 第一笔写之后的中间频率不高于新旧两端的较大值；两笔写与 bit14 = 0 之后读回等于目标；
//     2. 读回不一致时 GpuClkRestoreWord 按原样写回能恢复源、分频与 bit14；
//     3. HwState 只有 ON / FW_LOADED / FW_RUNNING 可以调档（WDDM 下运行期间恒为 FW_RUNNING）。
// =====================================================================================================================

// CRU 寄存器模型：hiword 是 lowword 的写使能，只有置位的那些位会变
static CSF_U32
ClkApplyWrite (CSF_U32 Sel, CSF_U32 Val)
{
  CSF_U32 Lo = Val & 0xFFFFu;
  CSF_U32 En = (Val >> 16) & 0xFFFFu;

  return (Sel & ~En) | (Lo & En);
}

// CLKSEL_CON158 的当前频率（kHz）：表中的源与分频；bit14 = 1（PVTPLL 路径）或表外的源回 0
static CSF_U32
ClkSelKhz (CSF_U32 Sel)
{
  CSF_U32 Mux = (Sel >> 5) & 7u;
  CSF_U32 Div = (Sel & 0x1Fu) + 1u;

  if ((Sel & 0x4000u) != 0) {
    return 0;
  }
  return ClkParentKhz(Mux) / Div;
}

void
TestGpuclkRuntime (void)
{
  static const struct {
    const char *Why;
    CSF_U32     Old;
    CSF_U32     NewMhz;
    int         DivFirst;
  } Cases[] = {
    // 升档、同源：198（GPLL ÷6）→ 297（GPLL ÷4）：新源配旧分频 1188 ÷ 6 = 198 不高于 297 → 先写源
    { "up, same source 198 -> 297",                 0x00001F05u, 297u, 0 },
    // 升档、跨源：594（GPLL ÷2）→ 750（CPLL ÷2）：1500 ÷ 2 = 750 不高于 750 → 先写源
    { "up, cross source 594 -> 750",                0x00001F01u, 750u, 0 },
    // 降档、同源：594（GPLL ÷2）→ 396（GPLL ÷3）：1188 ÷ 2 = 594 高于 396 → 先写分频
    { "down, same source 594 -> 396",               0x00001F01u, 396u, 1 },
    // 降档、跨源：750（CPLL ÷2）→ 594（GPLL ÷2）：1188 ÷ 2 = 594 不高于 594 → 先写源
    { "down, cross source 750 -> 594",              0x00001F21u, 594u, 0 },
    // 同源换分频：297（GPLL ÷4）→ 396（GPLL ÷3）：1188 ÷ 4 = 297 不高于 396 → 先写源
    { "same source, other divider 297 -> 396",      0x00001F03u, 396u, 0 },
    // 跨源：396（GPLL ÷3）→ 750（CPLL ÷2）：1500 ÷ 3 = 500 不高于 750 → 先写源
    { "cross source 396 -> 750",                    0x00001F02u, 750u, 0 },
    // 降档、跨源：750（CPLL ÷2）→ 198（GPLL ÷6）：1188 ÷ 2 = 594 高于 198 → 先写分频
    { "down, cross source 750 -> 198",              0x00001F21u, 198u, 1 },
    // 不变：594 → 594：两笔写都是原值，前后频率相同
    { "no change 594 -> 594",                       0x00001F01u, 594u, 0 },
  };
  size_t I;

  Section("KMD-PWR-CLK gpuclk runtime");

  for (I = 0; I < sizeof(Cases) / sizeof(Cases[0]); I++) {
    const GPU_CLK_SEL *New = GpuClkFind(Cases[I].NewMhz);
    CSF_U32            OldKhz = ClkSelKhz(Cases[I].Old);
    CSF_U32            NewKhz;
    CSF_U32            First;
    CSF_U32            Second;
    CSF_U32            Mid;
    CSF_U32            After;
    CSF_U32            Read;
    CSF_U32            Max;
    int                DivFirst;

    if (New == NULL) {
      Check(0, "%s: %u MHz is not in the clock table", Cases[I].Why, Cases[I].NewMhz);
      continue;
    }
    NewKhz = New->Mhz * 1000u;
    DivFirst = GpuClkDivFirst(Cases[I].Old, New);
    First = DivFirst ? CRU_SEL158_DIV(New->Div) : CRU_SEL158_MUX(New->Mux);
    Second = DivFirst ? CRU_SEL158_MUX(New->Mux) : CRU_SEL158_DIV(New->Div);
    Mid = ClkApplyWrite(Cases[I].Old, First);
    After = ClkApplyWrite(Mid, Second);
    Read = ClkApplyWrite(After, CRU_SEL158_NORMAL_PATH);
    Max = (OldKhz > NewKhz) ? OldKhz : NewKhz;

    Check(DivFirst == Cases[I].DivFirst, "%s: write order is %s (new source with old divider %u kHz, target %u kHz)",
          Cases[I].Why, DivFirst ? "divider first" : "source first",
          (New->Mux == GPU_CLK_MUX_CPLL ? GPU_CLK_CPLL_KHZ : GPU_CLK_GPLL_KHZ) / ((Cases[I].Old & 0x1Fu) + 1u), NewKhz);
    Check(ClkSelKhz(Mid) <= Max, "%s: after the first write %u kHz does not exceed the larger end %u kHz", Cases[I].Why,
          ClkSelKhz(Mid), Max);
    Check(GpuClkSelMatches(Read, New) && (Read & CRU_SEL158_CHECK_MASK) == CRU_SEL158_WANT(New->Mux, New->Div),
          "%s: after both writes and bit14 = 0, read back %08x = %s (& 0x40ff = %04x)", Cases[I].Why, Read, New->Name,
          Read & CRU_SEL158_CHECK_MASK);

    // 读回不一致时写回原值：按 hiword 形式重写原值，源、分频与 bit14 都回到改前
    Check(ClkApplyWrite(Read, GpuClkRestoreWord(Cases[I].Old)) == Cases[I].Old &&
          ClkApplyWrite(Read, Cases[I].Old) == Read,
          "%s: writing back %08x restores the previous %08x; writing %08x as-is changes no bit (hiword is all 0)",
          Cases[I].Why,
          GpuClkRestoreWord(Cases[I].Old), Cases[I].Old, Cases[I].Old);
  }

  // 读回核对：bit14 = 1（PVTPLL 路径）不算切到普通路径上的同一组源与分频；板上三个实测值都认
  Check(GpuClkSelMatches(0x00001F05u, GpuClkFind(198)) && GpuClkSelMatches(0x00001F01u, GpuClkFind(594)) &&
        GpuClkSelMatches(0x00001F21u, GpuClkFind(750)),
        "[board] read-back of 0x1F05 = 198 MHz, 0x1F01 = 594 MHz and 0x1F21 = 750 MHz all match");
  Check(!GpuClkSelMatches(0x00005F01u, GpuClkFind(594)) && !GpuClkSelMatches(0x00001F01u, GpuClkFind(750)) &&
        !GpuClkSelMatches(0x00001F21u, GpuClkFind(594)),
        "bit14 = 1 (PVTPLL path) or a different source/divider -> read-back check fails");

  // 写回原值的编码：低 16 位写使能全开，值 = 改前读到的低 16 位
  Check(GpuClkRestoreWord(0x00001F05u) == 0xFFFF1F05u && GpuClkRestoreWord(0x00005F01u) == 0xFFFF5F01u &&
        GpuClkRestoreWord(0x00000000u) == 0xFFFF0000u,
        "GpuClkRestoreWord: 0x1F05 -> 0xFFFF1F05 (all write enables set); an original with bit14 = 1 is restored as-is too");

  // HwState 闸门：ON / FW_LOADED / FW_RUNNING 可以调档；OFF / BROKEN / OFF_KEPT 与越界值不调档
  Check(GpuClkStateCanSwitch(GPU_CLK_HW_ON) && GpuClkStateCanSwitch(GPU_CLK_HW_FW_LOADED) &&
        GpuClkStateCanSwitch(GPU_CLK_HW_FW_RUNNING),
        "HwState ON(1) / FW_LOADED(2) / FW_RUNNING(3) can switch (WDDM stays in FW_RUNNING while running)");
  Check(!GpuClkStateCanSwitch(0u) && !GpuClkStateCanSwitch(4u) && !GpuClkStateCanSwitch(5u) &&
        !GpuClkStateCanSwitch(0xFFFFFFFFu),
        "HwState OFF(0) / BROKEN(4) / OFF_KEPT(5) and out-of-range values do not switch (powering up/down, reset, removed)");
}

// =====================================================================================================================
// KMD-PWR-DVFS gpuload：负载统计的忙 / 闲累计与取样。纯逻辑在 driver\gpuload.h，submit.c 写队列门铃时记忙、
//   iface.c 收到 GLB_IDLE 时记闲。时间单位 100 ns（GpuNow100ns = KeQueryInterruptTimePrecise 的返回值）。
//   真实取值：汇总周期 60 s 取自 docs/kmd/power/dvfs/design.md"向系统报告"；GLB_IDLE 在全部任务组空闲 800 µs 之后才到，
//   取自 docs/kmd/power/dvfs/platform.md"负载统计的参照"，这一偏差计入忙时间，使算出的负载偏高 [推断]。
// =====================================================================================================================
void
TestGpuLoad (void)
{
  GPU_LOAD L;
  uint64_t Busy;
  uint64_t Total;
  uint32_t Percent;
  uint32_t Changes;

  Section("KMD-PWR-DVFS gpuload");

  // 汇总周期：60 s；100 ns 单位下 60 s = 600000000
  Check(GPU_LOAD_LOG_MS == 60000u && (uint64_t)GPU_LOAD_LOG_MS * 10000u == GPU_LOAD_LOG_100NS,
        "summary period: 60 s = 600000000 x 100 ns");

  // 闲 → 忙 → 闲 → 取样：忙 100 ms、闲 200 ms，总 300 ms，负载 33%
  memset(&L, 0, sizeof(L));
  GpuLoadBegin(&L, 0ull);
  Check(GpuLoadMark(&L, 1, 1000000ull) == 1 && L.Busy == 1u && L.Changes == 1u && L.Busy100ns == 0ull,
        "idle -> busy at 100 ms is one change; the busy segment starts there and nothing is counted yet");
  Check(GpuLoadMark(&L, 1, 1500000ull) == 0,
        "a second doorbell while busy is not a change (100 ms -> 150 ms still one busy segment)");
  Check(GpuLoadMark(&L, 0, 2000000ull) == 1 && L.Busy100ns == 1000000ull,
        "busy 100 -> 200 ms closes one 100 ms busy segment (1000000 x 100 ns)");
  GpuLoadSample(&L, 3000000ull, &Busy, &Total, &Percent, &Changes);
  Check(Busy == 1000000ull && Total == 3000000ull && Percent == 33u && Changes == 2u,
        "sample at 300 ms: busy 100 ms of 300 ms = 33%%, 2 state changes");
  Check(L.Busy100ns == 0ull && L.Idle100ns == 0ull && L.Changes == 0u && L.Busy == 0u && L.Since == 3000000ull,
        "after the sample the totals are cleared, the state stays idle and the next segment starts at the sample");

  // 取样后仍在闲：再过 100 ms 取样，忙 0、总 100 ms、0%
  GpuLoadSample(&L, 4000000ull, &Busy, &Total, &Percent, &Changes);
  Check(Busy == 0ull && Total == 1000000ull && Percent == 0u && Changes == 0u,
        "next sample at 400 ms while idle: 0 us busy of 100 ms, no change");

  // 没有 Begin 时第一次置位就是起点（日志线程启动前门铃先到）
  memset(&L, 0, sizeof(L));
  Check(GpuLoadMark(&L, 1, 500ull) == 1 && L.Since == 500ull && L.Started == 1u,
        "first mark without begin: the segment starts at the mark (t = 500)");
  GpuLoadSample(&L, 1500ull, &Busy, &Total, &Percent, &Changes);
  Check(Busy == 1000ull && Total == 1000ull && Percent == 100u,
        "sample at 1500: the whole window is busy = 100%%");

  // GLB_IDLE 迟 800 µs：实际忙 1 ms 的作业被记成 1.8 ms，2 ms 窗口里 90%（设计文档说偏差使选档偏高）
  memset(&L, 0, sizeof(L));
  GpuLoadBegin(&L, 0ull);
  (void)GpuLoadMark(&L, 1, 1000ull);                  // 门铃：t = 0.1 ms
  (void)GpuLoadMark(&L, 0, 19000ull);                 // GLB_IDLE：真实空闲在 t = 1.1 ms，事件晚 8000 x 100 ns
  GpuLoadSample(&L, 20000ull, &Busy, &Total, &Percent, &Changes);
  Check(Busy == 18000ull && Total == 20000ull && Percent == 90u,
        "GLB_IDLE 800 us late: a 1 ms busy segment is counted as 1.8 ms -> 90%% of a 2 ms window (the bias is upward)");

  // 防御：Now 早于起点时不并入（时钟不会倒退）
  memset(&L, 0, sizeof(L));
  GpuLoadBegin(&L, 1000ull);
  (void)GpuLoadMark(&L, 1, 500ull);
  Check(L.Busy100ns == 0ull && L.Since == 500ull,
        "a now earlier than the start adds nothing and the segment restarts at that now");

  // 比例向下取整，总时间 0 时为 0
  Check(GpuLoadPercent(45ull, 100ull) == 45u && GpuLoadPercent(1ull, 3ull) == 33u &&
        GpuLoadPercent(999ull, 1000ull) == 99u && GpuLoadPercent(100ull, 100ull) == 100u && GpuLoadPercent(0ull, 0ull) == 0u,
        "percent: 45/100 = 45, 1/3 = 33 (floor), 999/1000 = 99, 100/100 = 100, 0/0 = 0");
}

// =====================================================================================================================
// KMD-PWR-CLK gpu-clock envelope：同一块缓冲连续调用 0xE06——每次发送前重填信封 args_size 与入参
//   （header-only rk3588gpu_wddm.h 的 rkgpu_esc_gpu_clock_refill，kmtprobe 的 clock 循环调同一份）。
//   真实输入（开发板实测）：第一次调用入参
//   Mhz = 198（读回 sel 0x00001F05、esc_us = 7），第二次调用入参 Mhz = 594（新进程首调读回 sel 0x00001F01）；
//   第一次成功后分发层把出参（32 B）写在入参同一偏移并把信封 args_size 回写成 32，缓冲复用不重填时
//   第二次调用被信封校验拒成 STATUS_INVALID_PARAMETER（板上 nt=0xC000000D，只剩通用拒绝行）。
// =====================================================================================================================
void
TestGpuClockEnvelope (void)
{
  uint8_t                  Buf[RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_gpu_clock_out)];
  rkgpu_esc_hdr           *H   = (rkgpu_esc_hdr *)Buf;
  rkgpu_esc_gpu_clock_in  *In  = (rkgpu_esc_gpu_clock_in *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  rkgpu_esc_gpu_clock_out *Out = (rkgpu_esc_gpu_clock_out *)(Buf + RKGPU_ESC_ARGS_OFFSET);

  Section("KMD-PWR-CLK gpu-clock envelope");

  // 布局前提：出参（32 B）大于入参（8 B），同在偏移 32——第一次调用成功必然覆盖入参并改写 args_size
  Check(RKGPU_ESC_ARGS_OFFSET == 32u && sizeof(rkgpu_esc_gpu_clock_in) == 8u &&
        sizeof(rkgpu_esc_gpu_clock_out) == 32u,
        "0xE06 layout: args at offset 32, in 8 B, out 32 B (the out covers the in and the dispatcher rewrites args_size)");

  // 分配时的初态（开发板实测第一次调用的入参：198 MHz）
  memset(Buf, 0, sizeof(Buf));
  rkgpu_esc_gpu_clock_refill(Buf, 198u);
  Check(H->args_size == sizeof(rkgpu_esc_gpu_clock_in) && In->Mhz == 198u && In->Reserved == 0u && H->status == 0,
        "first fill: args_size = 8, in = {198, 0}, status = 0 (board: first switch to 198 MHz, read back sel 0x1F05)");

  // 模拟第一次调用成功后驱动的回写：出参盖写入参（板上 esc_us = 7、AppliedMhz = 198、sel 0x1F05、先分频），
  // 信封 args_size = 写出的 32 B（escape.c 的 Hdr->args_size = OutBytes）
  Out->Result.Status = 0;
  Out->Result.Step = RKGPU_ESC_STEP_DONE;
  Out->Result.ElapsedUs = 7ull;
  Out->AppliedMhz = 198u;
  Out->SelAfter = 0x00001F05u;
  Out->DivFirst = 1u;
  H->args_size = (uint32_t)sizeof(rkgpu_esc_gpu_clock_out);
  Check(H->args_size == 32u && In->Mhz == 0u && In->Reserved == 0u,
        "after the first call the out covers the in (Mhz now holds Result.Status = 0, Reserved holds Result.Step = 0) "
        "and args_size is 32");

  // 复用缓冲直接再发：args_size 32 与码表入参 8 不符——板上第二次调用 594 被拒（nt=0xC000000D）的原因
  Check(H->args_size != sizeof(rkgpu_esc_gpu_clock_in),
        "reusing the buffer without a refill: args_size 32 != code table in-size 8, the board's second call was refused here (nt=0xC000000D)");

  // 每次发送前重填（kmtprobe clock 循环现在做的事）：入参换第二次调用的 594（开发板实测值）
  rkgpu_esc_gpu_clock_refill(Buf, 594u);
  Check(H->args_size == sizeof(rkgpu_esc_gpu_clock_in) && In->Mhz == 594u && In->Reserved == 0u && H->status == 0,
        "refill before every send: args_size = 8, in = {594, 0}, status = 0 (board: 594 MHz, read back sel 0x1F01)");

  // 重填不动发送方自管的信封字段（magic/abi/total_size/code/user_tag 的槽位保持调用前的值）
  H->magic = RKGPU_ESC_MAGIC;
  H->code = RKGPU_ESC_GPU_CLOCK;
  H->user_tag = 0x1234567890ABCDEFull;
  rkgpu_esc_gpu_clock_refill(Buf, 198u);
  Check(H->magic == RKGPU_ESC_MAGIC && H->code == RKGPU_ESC_GPU_CLOCK && H->user_tag == 0x1234567890ABCDEFull,
        "refill touches only args_size, status and the in args; magic, code and user_tag stay as the sender set them");
}

// =====================================================================================================================
// KMD-PWR-DVFS gpu-dvfs：按负载选档的纯函数（driver/gpudvfs.h）。
//   规则：总时间为 0 保持当前档；负载高于 45% 选上限档；40%～45%（含两端）保持；其余按 目标 = 当前 × 负载 ÷ 42.5%
//   取不低于目标的最低档；结果不超过上限档与温控上限档；稳定功耗状态固定为上限档。阈值与周期取自
//   docs/kmd/power/dvfs/design.md"选档"与 platform.md"负载统计的参照"（panthor：45%、回差 5%、50 ms）。
//   真实输入：档位 198 / 297 / 396 / 594 / 750 MHz 取自 design.md"频率档"与 gpuclk.h，是开发板逐档切换验证过的五档；
//   负载用千分数直接构造（1000 = 100%），不依赖 QPC 的具体频率。
// =====================================================================================================================
void
TestGpuDvfs (void)
{
  static const struct {
    CSF_U32     Cur;
    uint64_t    Busy;
    uint64_t    Total;
    CSF_U32     Upper;
    CSF_U32     Thermal;
    int         Fixed;
    CSF_U32     Want;
    const char *Why;
  } Cases[] = {
    { 396,    0,    0, 594, 750, 0, 594, "total time 0 -> highest (DEVFREQ_MAX_FREQ), capped at the upper tier" },
    { 297, 4504, 10000, 594, 750, 0, 594, "45.04% is above 45% (busy*100 > total*45) -> upper tier" },
    { 198,  500, 1000, 594, 750, 0, 594, "50% is above 45% -> upper tier" },
    { 198,  460, 1000, 594, 750, 0, 594, "46% -> upper tier" },
    { 297,  450, 1000, 594, 750, 0, 297, "exactly 45% is inside the keep band" },
    { 297,  440, 1000, 594, 750, 0, 297, "44% keeps 297 (the 42.5% rule alone would say 396)" },
    { 297,  400, 1000, 594, 750, 0, 297, "exactly 40% is not above 40%: recomputed, 118 * 100 / 43 = 274 -> 297" },
    { 594,  400, 1000, 594, 750, 0, 594, "exactly 40% at 594 recomputes: 237 * 100 / 43 = 551 -> 594" },
    { 750,  227, 1000, 750, 750, 0, 396, "divisor 43: 170 * 100 / 43 = 395 -> 396 (42.5% would give 401 -> 594)" },
    { 594,  216, 1000, 594, 750, 0, 297, "round down: 128 * 100 / 43 = 297.6 -> 297 (rounding up would give 396)" },
    { 750,  401, 1000, 750, 750, 0, 750, "40.1% is above 40%: keep the current tier" },
    { 396,  425, 1000, 594, 750, 0, 396, "42.5% keeps the current tier exactly" },
    { 594,  200, 1000, 594, 750, 0, 297, "20% at 594 -> target 279 -> lowest tier 297" },
    { 594,  250, 1000, 594, 750, 0, 396, "25% at 594 -> target 349 -> 396" },
    { 594,  300, 1000, 594, 750, 0, 594, "30% at 594 -> target 419 -> 594" },
    { 750,  100, 1000, 750, 750, 0, 198, "10% at 750 -> target 177 -> 198" },
    { 198, 1000, 1000, 396, 750, 0, 396, "100% cannot exceed the upper tier 396" },
    { 297,  200, 1000, 297, 750, 0, 198, "below 40% may go below the upper tier (to 198)" },
    { 198, 1000, 1000, 750, 297, 0, 297, "thermal cap 297 wins over 100% load and the upper tier 750" },
    { 198,  500, 1000, 594, 750, 1, 594, "stable power is fixed at the upper tier" },
    { 750,    0, 1000, 594, 750, 1, 594, "stable power ignores the load and the current tier" },
    { 198,  500, 1000, 594, 297, 1, 297, "stable power still respects the thermal cap" },
    { 594,    0,    0, 594, 750, 1, 594, "stable power with no samples is still the upper tier" },
  };
  CSF_U32 i;
  CSF_U32 j;
  CSF_U32 k;
  int     Ok;

  Section("KMD-PWR-DVFS gpu-dvfs");

  // 阈值、周期与占位值：50 ms、45%、回差 5%（保持下沿 40%）、整数除数 45 − 5/2 = 43、没有温控时 750
  Check(GPU_DVFS_PERIOD_MS == 50u && GPU_DVFS_UP_PERCENT == 45u && GPU_DVFS_DOWN_DIFF == 5u && GPU_DVFS_KEEP_PERCENT == 40u &&
        GPU_DVFS_TARGET_DIV == 43u && GPU_DVFS_THERMAL_NONE_MHZ == 750u,
        "period 50 ms, upthreshold 45%%, downdifferential 5%% (keep above 40%%), integer divisor 43, no thermal cap = 750 MHz");

  // 档位夹取：不低于目标的最低档、不高于上限的最高档
  Check(GpuDvfsTierAtLeast(0u) == 198u && GpuDvfsTierAtLeast(198u) == 198u && GpuDvfsTierAtLeast(199u) == 297u &&
        GpuDvfsTierAtLeast(396u) == 396u && GpuDvfsTierAtLeast(397u) == 594u && GpuDvfsTierAtLeast(750u) == 750u &&
        GpuDvfsTierAtLeast(751u) == 750u && GpuDvfsTierAtLeast(0xFFFFFFFFu) == 750u,
        "tier at least: 0|198 -> 198, 199 -> 297, 397 -> 594, 751|0xFFFFFFFF -> 750 (highest tier)");
  Check(GpuDvfsTierAtMost(0u) == 198u && GpuDvfsTierAtMost(198u) == 198u && GpuDvfsTierAtMost(296u) == 198u &&
        GpuDvfsTierAtMost(297u) == 297u && GpuDvfsTierAtMost(593u) == 396u && GpuDvfsTierAtMost(594u) == 594u &&
        GpuDvfsTierAtMost(1000u) == 750u,
        "tier at most: below 198 -> 198, 296 -> 198, 593 -> 396, 1000 -> 750");

  for (i = 0; i < sizeof(Cases) / sizeof(Cases[0]); i++) {
    CSF_U32 Got = GpuDvfsPick(Cases[i].Cur, Cases[i].Busy, Cases[i].Total, Cases[i].Upper, Cases[i].Thermal, Cases[i].Fixed, 0u);

    Check(Got == Cases[i].Want, "%s: %u MHz (want %u)", Cases[i].Why, Got, Cases[i].Want);
  }

  // 穷举：当前档 × 10% 步长的负载 × 上限档 × 温控档。结果必须是表内的一档，且不超过两个上限中的较小者；
  // 固定模式必须正好是较小者。
  Ok = 1;
  for (i = 0; i < (CSF_U32)(sizeof(GpuClkTable) / sizeof(GpuClkTable[0])); i++) {
    for (j = 0; j < (CSF_U32)(sizeof(GpuClkTable) / sizeof(GpuClkTable[0])); j++) {
      for (k = 0; k < (CSF_U32)(sizeof(GpuClkTable) / sizeof(GpuClkTable[0])); k++) {
        CSF_U32 Load;
        CSF_U32 Cap = (GpuClkTable[i].Mhz < GpuClkTable[j].Mhz) ? GpuClkTable[i].Mhz : GpuClkTable[j].Mhz;

        for (Load = 0; Load <= 1000u; Load += 100u) {
          CSF_U32 Got = GpuDvfsPick(GpuClkTable[k].Mhz, Load, 1000u, GpuClkTable[i].Mhz, GpuClkTable[j].Mhz, 0, 0u);
          CSF_U32 Fixed = GpuDvfsPick(GpuClkTable[k].Mhz, Load, 1000u, GpuClkTable[i].Mhz, GpuClkTable[j].Mhz, 1, 0u);
          CSF_U32 t;
          int     IsTier = 0;

          for (t = 0; t < (CSF_U32)(sizeof(GpuClkTable) / sizeof(GpuClkTable[0])); t++) {
            if (Got == GpuClkTable[t].Mhz) {
              IsTier = 1;
            }
          }
          if (!IsTier || Got > Cap) {
            Ok = 0;
            Check(0, "cur %u, load %u%%, upper %u, thermal %u: got %u (cap %u), not a tier or above the cap",
                  GpuClkTable[k].Mhz, Load / 10u, GpuClkTable[i].Mhz, GpuClkTable[j].Mhz, Got, Cap);
          }
          if (Fixed != Cap) {
            Ok = 0;
            Check(0, "fixed %u MHz with upper %u and thermal %u: got %u, want %u", GpuClkTable[k].Mhz, GpuClkTable[i].Mhz,
                  GpuClkTable[j].Mhz, Fixed, Cap);
          }
        }
      }
    }
  }
  Check(Ok, "exhaustive: the result is always a table tier, never above the upper tier, and the fixed mode is the "
        "smaller of the upper / thermal caps");

  // 穷举上限档：负载 100% 时结果等于上限档（当前档取最低的 198）
  Ok = 1;
  for (i = 0; i < (CSF_U32)(sizeof(GpuClkTable) / sizeof(GpuClkTable[0])); i++) {
    if (GpuDvfsPick(198u, 1000u, 1000u, GpuClkTable[i].Mhz, GPU_DVFS_THERMAL_NONE_MHZ, 0, 0u) != GpuClkTable[i].Mhz) {
      Ok = 0;
    }
  }
  Check(Ok, "100%% load picks the upper tier for every tier in the table (198, 297, 396, 594, 750)");

  // 升档与降档的方向：保持区间内不动，高于 45% 直接到上限档
  Check(GpuDvfsPick(198u, 430u, 1000u, 594u, 750u, 0, 0u) == 198u &&
        GpuDvfsPick(198u, 430u, 1000u, 750u, 750u, 0, 0u) == 198u &&
        GpuDvfsPick(198u, 451u, 1000u, 750u, 750u, 0, 0u) == 750u,
        "43%% keeps 198 (keep band); 45.1%% jumps to the upper tier 750");

  // 工具经 0xE06 设定的档：devfreq 的用户 min = max = 该档，按负载选档的结果夹进这一档；温控上限仍优先；0 = 没有设定
  Check(GpuDvfsPick(198u, 1000u, 1000u, 750u, 750u, 0, 396u) == 396u, "tool 396: 100%% load stays at 396");
  Check(GpuDvfsPick(750u, 0u, 1000u, 750u, 750u, 0, 396u) == 396u, "tool 396: idle stays at 396");
  Check(GpuDvfsPick(198u, 0u, 0u, 750u, 750u, 0, 594u) == 594u, "tool 594: no samples (total 0) stays at 594");
  Check(GpuDvfsPick(594u, 1000u, 1000u, 750u, 297u, 0, 750u) == 297u, "tool 750 with thermal cap 297: thermal wins -> 297");
  Check(GpuDvfsPick(594u, 1000u, 1000u, 396u, 750u, 0, 750u) == 396u, "tool 750 above the upper tier 396: capped at 396");
  Check(GpuDvfsPick(594u, 1000u, 1000u, 750u, 750u, 1, 297u) == 297u, "stable power with tool 297: the tool range applies");
  Check(GpuDvfsPick(594u, 200u, 1000u, 750u, 750u, 0, 0u) == 297u, "tool cleared (0): back to the governor (20%% at 594 -> 297)");
}

// =====================================================================================================================
// KMD-PWR-THERM thermal：温控降频的纯函数（driver/gputhermal.h）——TSADC 码值与温度的换算、码值有效性、
//   注册表降频温度的夹取、每 1 s 一次的温度上限档升降；以及固定档与温控的交接（driver/gpudvfs.h 的 GpuDvfsFixedPick）。
//   真实输入：码值表 215 = −40 °C、285 = 25 °C、350 = 85 °C、395 = 125 °C 取自 docs/kmd/power/thermal/platform.md
//   的"TSADC 的寄存器与通道"（Linux rk3588_code_table 与 devicetree 判据相同）；降频温度 85 °C、回差 2 °C、
//   1 s 周期与 50～85 的开关范围取自同目录 README.md 的"降频与恢复"与"测试开关"。
// =====================================================================================================================
// 加入工具档参数之前的固定档规则，照原写法冻结在这里，只作为回归的参照：工具档为 0 时新规则应与它逐项相同。
// 期望值不能由待测函数生成，因此这里不复用 GpuDvfsFixedPick。
static void
FixedPickOldRule (CSF_U32 CurMhz, CSF_U32 UpperMhz, CSF_U32 ThermalMhz, int ThermalForced, CSF_U32 *NextMhz, int *NextForced)
{
  CSF_U32 Upper = GpuDvfsTierAtMost(UpperMhz);
  CSF_U32 Cap   = GpuDvfsTierAtMost((UpperMhz < ThermalMhz) ? UpperMhz : ThermalMhz);

  if (Cap < Upper) {
    if (ThermalForced == 0 && CurMhz <= Cap) {
      *NextForced = 0;
      *NextMhz    = CurMhz;
      return;
    }
    *NextForced = 1;
    *NextMhz    = Cap;
    return;
  }
  *NextForced = 0;
  *NextMhz    = (ThermalForced != 0) ? Upper : CurMhz;
}

void
TestGpuThermal (void)
{
  static const struct {
    CSF_U32 Code;
    int     DeciC;
    const char *Why;
  } Conv[] = {
    { 215, -400, "215 = -40.0 C (the lowest valid code)" },
    { 216, -391, "-39.1 C: one code up the -40..25 C segment (650 / 70 = 9.28 -> 9)" },
    { 250,  -75, "-7.5 C: halfway up the -40..25 C segment (650 x 35 / 70)" },
    { 285,  250, "285 = 25.0 C (second table point)" },
    { 300,  388, "38.8 C: 15 codes up the 25..85 C segment (600 x 15 / 65 = 138.46 -> 138)" },
    { 349,  840, "84.0 C: one code below the 85 C point (600 x 64 / 65 = 590.7 -> 590)" },
    { 350,  850, "350 = 85.0 C (third table point)" },
    { 351,  858, "85.8 C: one code up the 85..125 C segment (400 / 45 = 8.88 -> 8)" },
    { 375, 1072, "107.2 C: halfway up the 85..125 C segment (400 x 25 / 45 = 222.2 -> 222)" },
    { 394, 1241, "124.1 C: one code below the 125 C point (400 x 44 / 45 = 391.1 -> 391)" },
    { 395, 1250, "395 = 125.0 C (the highest valid code)" },
  };
  static const int Invalid[] = { 0, 1, 214, 396, 511 };
  static const struct {
    CSF_U32     Cap;
    int         Temp;
    CSF_U32     Trip;
    CSF_U32     Upper;
    CSF_U32     Want;
    const char *Why;
  } Steps[] = {
    { 594,  850, 85, 594,  396, "85.0 C >= trip: 594 drops one tier to 396" },
    { 594,  860, 85, 594,  396, "86.0 C is above the trip: one tier down" },
    { 594,  849, 85, 594,  594, "84.9 C is inside the 83..85 C band: keep" },
    { 594,  830, 85, 594,  594, "83.0 C is the lower edge of the band: keep" },
    { 396,  829, 85, 594,  594, "82.9 C is below the lower edge: one tier up, capped at the upper 594" },
    { 396,  700, 85, 594,  594, "70 C: one tier up per second, not straight to 594 in one step from 198" },
    { 198,  700, 85, 594,  297, "lowest tier recovers one step to 297" },
    { 750,  850, 85, 750,  594, "750 C cap drops to 594 (the 750 tier is the high-temperature first step)" },
    { 198,  900, 85, 750,  198, "already at the lowest tier: a hot GPU stays at 198" },
    { 594,  200, 85, 750,  750, "cap 594 recovers to the registry upper tier 750" },
    { 750,  200, 85, 750,  750, "already at the upper tier: stays" },
    { 750,  200, 85, 396,  396, "cap above the registry upper tier is clamped to 396" },
    { 396,  500, 50, 594,  297, "trip 50 C: 50.0 C drops one tier" },
    { 396,  480, 50, 594,  396, "trip 50 C: 48.0 C is the lower edge of the band: keep" },
    { 396,  479, 50, 594,  594, "trip 50 C: 47.9 C recovers one tier to 594" },
    // 开发板实测：空闲（GPU 忙比例 0%～1%）、上限 594 时驱动写出的四行升降档，入参与结果照原文
    { 594,  563, 50, 594,  396, "board measured: GPU 56.3 C, trip 50 C: thermal cap 594 -> 396 MHz (step down)" },
    { 396,  573, 50, 594,  297, "board measured: GPU 57.3 C, trip 50 C: thermal cap 396 -> 297 MHz (step down)" },
    { 594,  600, 60, 594,  396, "board measured: GPU 60.0 C, trip 60 C: thermal cap 594 -> 396 MHz (step down)" },
    { 396,  573, 60, 594,  594, "board measured: GPU 57.3 C, trip 60 C: thermal cap 396 -> 594 MHz (step up)" },
  };
  CSF_U32 i;
  CSF_U32 j;
  int     Ok;

  Section("KMD-PWR-THERM thermal");

  // 常量：码值范围、降频温度的开关范围与缺省、回差、周期、最高一档
  Check(GPU_THERMAL_TRIP_MIN_C == 50u && GPU_THERMAL_TRIP_MAX_C == 85u && GPU_THERMAL_TRIP_DEFAULT_C == 85u &&
        GPU_THERMAL_HYST_C == 2u && GPU_THERMAL_PERIOD_MS == 1000u && GPU_THERMAL_PERIOD_100NS == 10000000ull &&
        GPU_THERMAL_CAP_MIN_MHZ == 198u && GPU_THERMAL_MAX_DECI_C == 1150L,
        "trip 50..85 C (default 85), hysteresis 2 C, cap period 1 s, lowest cap 198 MHz, max 115.0 C");

  // 码值表：四个点与区间内的线性插值（开发板文档里的真实取值）
  for (i = 0; i < sizeof(Conv) / sizeof(Conv[0]); i++) {
    Check(GpuThermalCodeToDeciC(Conv[i].Code) == Conv[i].DeciC, "%s: got %d.%d", Conv[i].Why,
          GpuThermalCodeToDeciC(Conv[i].Code) / 10, GpuThermalCodeToDeciC(Conv[i].Code) % 10);
  }

  // 有效性：215～395 有效；0、1、214、396、511 无效（越界时换算回表两端，调用者先判有效性）
  Ok = GpuThermalCodeValid(215u) == 1 && GpuThermalCodeValid(285u) == 1 && GpuThermalCodeValid(395u) == 1;
  for (i = 0; i < sizeof(Invalid) / sizeof(Invalid[0]); i++) {
    if (GpuThermalCodeValid((CSF_U32)Invalid[i]) != 0) {
      Ok = 0;
      Check(0, "code %d must be invalid (215..395 are the valid codes)", Invalid[i]);
    }
  }
  Check(Ok && GpuThermalCodeToDeciC(0u) == -400 && GpuThermalCodeToDeciC(214u) == -400 &&
        GpuThermalCodeToDeciC(396u) == 1250 && GpuThermalCodeToDeciC(0x1FFu) == 1250,
        "valid codes 215|285|395; 0, 1, 214, 396, 511 invalid; out-of-range conversion returns the table ends");

  // 注册表降频温度：没有这个值 = 85；50 与 85 保留；49 夹到 50、86 与 0xFFFFFFFF 夹到 85，Bad 置 1
  {
    int Bad = -1;

    // Have = 0 同时覆盖注册表没有这个值与类型不是 REG_DWORD 两种情况：调用方都对 NT_SUCCESS 取反，两者走同一条路。
    Check(GpuThermalTripPick(0, 0u, &Bad) == 85u && Bad == 0, "no GpuThermalTripC: default 85 C, not flagged");
    Check(GpuThermalTripPick(1, 50u, &Bad) == 50u && Bad == 0, "GpuThermalTripC 50: kept, not flagged");
    Check(GpuThermalTripPick(1, 85u, &Bad) == 85u && Bad == 0, "GpuThermalTripC 85: kept, not flagged");
    Check(GpuThermalTripPick(1, 49u, &Bad) == 50u && Bad == 1, "GpuThermalTripC 49: clamped to 50, flagged");
    Check(GpuThermalTripPick(1, 86u, &Bad) == 85u && Bad == 1, "GpuThermalTripC 86: clamped to 85, flagged");
    Check(GpuThermalTripPick(1, 0u, &Bad) == 50u && Bad == 1, "GpuThermalTripC 0: clamped to 50, flagged");
    Check(GpuThermalTripPick(1, 0xFFFFFFFFu, &Bad) == 85u && Bad == 1,
          "GpuThermalTripC 0xFFFFFFFF: clamped to 85, flagged");
  }

  // 上限档升降：每个用例的四个入参与文档里的规则
  for (i = 0; i < sizeof(Steps) / sizeof(Steps[0]); i++) {
    CSF_U32 Got = GpuThermalStep(Steps[i].Cap, Steps[i].Temp, Steps[i].Trip, Steps[i].Upper);

    Check(Got == Steps[i].Want, "%s: got %u MHz (want %u)", Steps[i].Why, Got, Steps[i].Want);
  }

  // 穷举：每档 × 0～1250（0.1 °C 的每一步）× 上限 198..750 的五个档。结果必须是表内的一档、不超过上限档，
  // 与入参的差不超过一档；同一温度重复计算的结果不变（1 s 一次的调整是幂等的）。
  Ok = 1;
  for (i = 0; i < (CSF_U32)GPU_DVFS_TIERS; i++) {
    for (j = 0; j < (CSF_U32)GPU_DVFS_TIERS; j++) {
      int Temp;

      for (Temp = 0; Temp <= 1250; Temp++) {
        CSF_U32 Cap  = GpuClkTable[i].Mhz;
        CSF_U32 Got  = GpuThermalStep(Cap, Temp, 85u, GpuClkTable[j].Mhz);
        CSF_U32 Ceil = GpuDvfsTierAtMost(GpuClkTable[j].Mhz);
        CSF_U32 Hi   = (Cap < Ceil) ? Cap : Ceil;
        CSF_U32 t;
        int     IdxHi = -1;
        int     IdxGot = -1;

        for (t = 0; t < (CSF_U32)GPU_DVFS_TIERS; t++) {
          if (GpuClkTable[t].Mhz == Hi) {
            IdxHi = (int)t;
          }
          if (GpuClkTable[t].Mhz == Got) {
            IdxGot = (int)t;
          }
        }
        if (IdxGot < 0 || IdxHi < 0 || Got > Ceil || IdxGot - IdxHi > 1 || IdxHi - IdxGot > 1) {
          Ok = 0;
          Check(0, "cap %u, temp %d, upper %u: got %u (ceil %u), not a tier, above the ceiling or more than one tier away",
                Cap, Temp, GpuClkTable[j].Mhz, Got, Ceil);
        }
      }
    }
  }
  Check(Ok, "exhaustive 5 caps x 1251 temperatures x 5 upper tiers: always a tier, never above the upper tier and at most "
        "one tier per step");

  // 与选档的接口：升降后的温度上限档传给 GpuDvfsPick 时夹住 100% 负载的结果
  Check(GpuDvfsPick(198u, 1000u, 1000u, 594u, GpuThermalStep(594u, 860, 85u, 594u), 0, 0u) == 396u,
        "86 C turns the 594 MHz upper tier into a 396 MHz thermal cap, and 100%% load stops at 396");
  Check(GpuDvfsPick(198u, 0u, 1000u, 594u, GpuThermalStep(594u, 860, 85u, 594u), 1, 0u) == 396u,
        "stable power state also stays at the 396 MHz thermal cap when hot");

  // 固定档（GpuDvfs 为 0）与温控的交接：GpuDvfsFixedPick。工具经 0xE06 设定的档不被覆盖；温控降档后逐档恢复，
  // 恢复到工具设定的那一档（没有设定时是上限档）之后清标志、不再动档。第 5 个参数是工具档，0 = 没有设定。
  // 档位取档位表里的值；198、297、396、594、750 都是开发板上出现过的档（kmtprobe clock、11-03 的降档序列、
  // 注册表缺省上限 594）；温度上限档的取值有一部分是设想的（固定档下工具档低于温度上限档的情形没有在开发板上
  // 运行过）。
  {
    int Forced = -1;

    // 没有工具档时与改动前的规则逐项相同：恢复的终点是上限档。
    Check(GpuDvfsFixedPick(750u, 594u, 594u, 0, 0u, &Forced) == 750u && Forced == 0,
          "no tool tier, thermal cap at the 594 MHz upper tier: the 750 MHz tier stays");
    Check(GpuDvfsFixedPick(198u, 594u, 594u, 0, 0u, &Forced) == 198u && Forced == 0,
          "no tool tier, thermal cap at the upper tier: the 198 MHz tier stays");
    Check(GpuDvfsFixedPick(594u, 594u, 396u, 0, 0u, &Forced) == 396u && Forced == 1,
          "thermal cap 396 below the 594 MHz upper tier: take 396 and set the forced flag");
    Check(GpuDvfsFixedPick(594u, 750u, 396u, 0, 0u, &Forced) == 396u && Forced == 1,
          "thermal cap 396 below a 750 MHz upper tier: step down to 396");
    // 温度上限档是上限，不是目标：当前档不高于它、又不是温控降下来的，就不换档。
    Forced = -1;
    Check(GpuDvfsFixedPick(198u, 594u, 396u, 0, 0u, &Forced) == 198u && Forced == 0,
          "tier 198 below the 396 MHz thermal cap: no switch up while hot, flag stays clear");
    Forced = -1;
    Check(GpuDvfsFixedPick(297u, 750u, 594u, 0, 0u, &Forced) == 297u && Forced == 0,
          "tier 297, upper 750, thermal cap steps down to 594: the clock is not raised from 297 to 594");
    Forced = -1;
    Check(GpuDvfsFixedPick(297u, 750u, 750u, 0, 0u, &Forced) == 297u && Forced == 0,
          "thermal cap back at 750 with the flag clear: the 297 MHz tier is not replaced by 750");
    Forced = -1;
    Check(GpuDvfsFixedPick(396u, 594u, 396u, 0, 0u, &Forced) == 396u && Forced == 0,
          "current tier equal to the thermal cap, flag clear: nothing to do");
    Forced = -1;
    Check(GpuDvfsFixedPick(297u, 750u, 198u, 0, 0u, &Forced) == 198u && Forced == 1,
          "thermal cap 198 below the 297 MHz tier: thermal wins, step down and set the flag");
    Check(GpuDvfsFixedPick(198u, 750u, 297u, 1, 0u, &Forced) == 297u && Forced == 1,
          "no tool tier, flag set: the tier follows the thermal cap up to 297");
    Check(GpuDvfsFixedPick(297u, 750u, 396u, 1, 0u, &Forced) == 396u && Forced == 1,
          "no tool tier, flag set: recovery continues past the former tool tier (the end point is the upper tier)");
    Check(GpuDvfsFixedPick(396u, 750u, 594u, 1, 0u, &Forced) == 594u && Forced == 1,
          "cap recovers one tier to 594, still below 750: step up to 594 and stay forced");
    Check(GpuDvfsFixedPick(594u, 750u, 750u, 1, 0u, &Forced) == 750u && Forced == 0,
          "cap back at the 750 MHz upper tier: return to 750 once and clear the flag");
    Check(GpuDvfsFixedPick(750u, 750u, 750u, 0, 0u, &Forced) == 750u && Forced == 0,
          "flag cleared, cap at the upper tier: no further switching");
    Check(GpuDvfsFixedPick(198u, 594u, 750u, 0, 0u, &Forced) == 198u && Forced == 0,
          "thermal cap above the registry upper tier: the 198 MHz tier stays");

    // 设定了工具档之后，恢复的终点是工具档。改动前这几例的终点都是上限档：第 1 例回 594，第 2、3、5 例回 396
    // 或 198 但标志仍置位，驱动此后还会继续往上换档。
    Forced = -1;
    Check(GpuDvfsFixedPick(297u, 594u, 594u, 1, 396u, &Forced) == 396u && Forced == 0,
          "tool 396, cap back at the 594 MHz upper tier: the end point is 396, not 594");
    Check(GpuDvfsFixedPick(297u, 594u, 396u, 1, 396u, &Forced) == 396u && Forced == 0,
          "tool 396, cap recovers to 396: stop at the tool tier and clear the flag");
    Check(GpuDvfsFixedPick(198u, 750u, 396u, 1, 297u, &Forced) == 297u && Forced == 0,
          "tool 297, upper 750, cap recovers to 396: stop at 297, not at the cap");
    Check(GpuDvfsFixedPick(396u, 594u, 594u, 1, 750u, &Forced) == 594u && Forced == 0,
          "tool 750 above the CPLL fallback upper tier 594: the end point is clamped to 594");
    Check(GpuDvfsFixedPick(297u, 594u, 396u, 1, 198u, &Forced) == 198u && Forced == 0,
          "tool 198 while the cap is 396: go down to the tool tier and clear the flag");
    Check(GpuDvfsFixedPick(396u, 594u, 396u, 1, 750u, &Forced) == 396u && Forced == 1,
          "tool 750 above the upper tier, cap 396 still binding: stay at 396 with the flag set");
    Check(GpuDvfsFixedPick(297u, 594u, 297u, 1, 396u, &Forced) == 297u && Forced == 1,
          "tool 396, cap still at 297 below the tool tier: follow the cap and keep the flag");

    {
      // 穷举：5 个当前档 × 5 个上限档 × 5 个温度上限档 × 标志 × 6 种工具档（没有设定与五档）。带标志时结果等于
      // min(温度上限档, 恢复终点)，下一次的标志等于"温度上限档低于上限档且低于恢复终点"；恢复终点是工具档按上限档
      // 夹取，没有工具档时是上限档。没有标志时结果不高于当前档（温控不升频）。另核：工具档为 0 时与改动前的规则
      // 逐项相同（旧规则冻结在 FixedPickOldRule）。
      CSF_U32 c, u, t, k;
      int     f, Bad = 0, Diff = 0;

      for (c = 0; c < GPU_DVFS_TIERS; c++) {
        for (u = 0; u < GPU_DVFS_TIERS; u++) {
          for (t = 0; t < GPU_DVFS_TIERS; t++) {
            for (f = 0; f <= 1; f++) {
              CSF_U32 Cur = GpuClkTable[c].Mhz, Up = GpuClkTable[u].Mhz, Th = GpuClkTable[t].Mhz;
              CSF_U32 Upper = GpuDvfsTierAtMost(Up);
              CSF_U32 Cap   = GpuDvfsTierAtMost((Up < Th) ? Up : Th);

              for (k = 0; k <= GPU_DVFS_TIERS; k++) {
                CSF_U32 Tool = (k == 0) ? 0u : GpuClkTable[k - 1].Mhz;
                CSF_U32 Restore = (Tool != 0u) ? GpuDvfsTierAtMost((Tool < Up) ? Tool : Up) : Upper;
                CSF_U32 Want;
                int     WantForced;
                int     Next = -1;
                CSF_U32 Got = GpuDvfsFixedPick(Cur, Up, Th, f, Tool, &Next);

                if (f != 0) {
                  Want       = (Cap < Restore) ? Cap : Restore;
                  WantForced = (Cap < Upper && Cap < Restore) ? 1 : 0;
                } else if (Cap < Upper) {
                  Want       = (Cur <= Cap) ? Cur : Cap;
                  WantForced = (Cur <= Cap) ? 0 : 1;
                } else {
                  Want       = Cur;
                  WantForced = 0;
                }
                if (Got != Want || Next != WantForced) {
                  Bad++;
                }
                if (Tool == 0u) {
                  CSF_U32 Old = 0;
                  int     OldForced = -1;

                  FixedPickOldRule(Cur, Up, Th, f, &Old, &OldForced);
                  if (Got != Old || Next != OldForced) {
                    Diff++;
                  }
                }
              }
            }
          }
        }
      }
      Check(Bad == 0, "fixed mode exhaustive 5 x 5 x 5 tiers x flag x 6 tool tiers: with the flag set the result is "
            "min(thermal cap, restore level) and the next flag is set only while both limits are below the restore "
            "level; without the flag the clock is never raised (%d violation(s))", Bad);
      Check(Diff == 0, "no tool tier: the rule matches the rule before the fix over 5 x 5 x 5 tiers x flag "
            "(%d difference(s))", Diff);
    }

    {
      // 一段序列：工具档 396，上限 594，温度上限档依次 594、396、297、396、594。频率应依次停在 396、396、297、
      // 396、396，标志依次为 0、0、1、0、0；改动前的最后两步是 594（恢复到上限档，覆盖了工具档）。
      static const CSF_U32 SeqCaps[]   = { 594u, 396u, 297u, 396u, 594u };
      static const CSF_U32 SeqWant[]   = { 396u, 396u, 297u, 396u, 396u };
      static const int     SeqForced[] = { 0, 0, 1, 0, 0 };
      CSF_U32 Cur = 396u;
      int     Flag = 0;
      CSF_U32 s;

      for (s = 0; s < sizeof(SeqCaps) / sizeof(SeqCaps[0]); s++) {
        int Next = -1;

        Cur  = GpuDvfsFixedPick(Cur, 594u, SeqCaps[s], Flag, 396u, &Next);
        Flag = Next;
        Check(Cur == SeqWant[s] && Flag == SeqForced[s],
              "tool 396, upper 594, thermal cap %u MHz: clock %u MHz, flag %d", SeqCaps[s], SeqWant[s], SeqForced[s]);
      }
    }

    {
      // 开发板实测：同一次运行（上限 594，空闲）的内核日志里两种情形的换档与不换档，入参照原文。
      //   没有工具档、门限 50 C：温度上限档 594 -> 396、396 -> 297，时钟各跟着换到 396、297（两行 clock switch）。
      //   kmtprobe clock 396 设了工具档、门限 60 C：温度上限档 594 -> 396、再 396 -> 594，两次都没有 clock switch 行。
      int Next = -1;

      Check(GpuDvfsFixedPick(594u, 594u, 396u, 0, 0u, &Next) == 396u && Next == 1,
            "board measured: no tool tier, thermal cap 594 -> 396 at 56.3 C: clock switch 594 -> 396, flag set");
      Check(GpuDvfsFixedPick(396u, 594u, 297u, 1, 0u, &Next) == 297u && Next == 1,
            "board measured: no tool tier, thermal cap 396 -> 297 at 57.3 C: clock switch 396 -> 297, flag kept");
      Check(GpuDvfsFixedPick(396u, 594u, 396u, 0, 396u, &Next) == 396u && Next == 0,
            "board measured: tool 396, thermal cap 594 -> 396 at 60.0 C: no clock switch, flag clear");
      Check(GpuDvfsFixedPick(396u, 594u, 594u, 0, 396u, &Next) == 396u && Next == 0,
            "board measured: tool 396, thermal cap 396 -> 594 at 57.3 C: no clock switch, the clock stays at 396");
    }

    {
      // 切片 restore-level 的 restore 一步在开发板空闲温度下应走出的序列。输入：开发板实测的 GPU 通道 56.3 °C、
      // 上限 594；工具档取上限档下面一档 396；门限先 50 C 三个周期、再回到缺省 85 C 三个周期。每个周期先调温度上限档
      // 再选档，与选档线程同序。温度上限档依次 396、297、198、297、396、594，频率依次 396、297、198、297、396、396；
      // 改动前的规则最后一步换到 594。
      static const CSF_U32 Trip[]   = { 50u, 50u, 50u, 85u, 85u, 85u };
      static const CSF_U32 Caps[]   = { 396u, 297u, 198u, 297u, 396u, 594u };
      static const CSF_U32 Clock[]  = { 396u, 297u, 198u, 297u, 396u, 396u };
      static const CSF_U32 OldClk[] = { 396u, 297u, 198u, 297u, 396u, 594u };
      CSF_U32 Cap = 594u;
      CSF_U32 Cur = 396u;
      CSF_U32 Old = 396u;
      int     Flag = 0;
      int     OldFlag = 0;
      CSF_U32 s;

      for (s = 0; s < sizeof(Trip) / sizeof(Trip[0]); s++) {
        int Next = -1;

        Cap  = GpuThermalStep(Cap, 563, Trip[s], 594u);
        Cur  = GpuDvfsFixedPick(Cur, 594u, Cap, Flag, 396u, &Next);
        Flag = Next;
        FixedPickOldRule(Old, 594u, Cap, OldFlag, &Old, &OldFlag);
        Check(Cap == Caps[s] && Cur == Clock[s] && Old == OldClk[s],
              "56.3 C, trip %u C, tool 396: thermal cap %u MHz, clock %u MHz (the rule before the fix: %u MHz)", Trip[s],
              Caps[s], Clock[s], OldClk[s]);
      }
      Check(Flag == 0 && OldFlag == 0, "after the walk both flags are clear; only the end point differs (396 vs 594)");
    }
  }

  // 百分比边界按频率比例独立列出；期望值不调用待测函数生成。
  {
    static const struct { CSF_U32 Percent, Upper, Want; } OsCaps[] = {
      { 100, 594, 594 }, { 99, 594, 396 }, { 67, 594, 396 }, { 66, 594, 297 },
      { 50, 594, 297 }, { 49, 594, 198 }, { 0, 594, 198 }, { 101, 594, 594 }, { 0xFFFFFFFFu, 594, 594 },
      { 80, 750, 594 }, { 79, 750, 396 }, { 53, 750, 396 }, { 52, 750, 297 }, { 40, 750, 297 }, { 39, 750, 198 },
      { 75, 396, 297 }, { 74, 396, 198 }, { 100, 297, 297 }, { 99, 297, 198 },
      { 0, 198, 198 }, { 50, 198, 198 }, { 100, 198, 198 }, { 100, 600, 594 }
    };
    int Clamped;

    for (i = 0; i < sizeof(OsCaps) / sizeof(OsCaps[0]); i++) {
      Check(GpuThermalOsCap(OsCaps[i].Percent, OsCaps[i].Upper) == OsCaps[i].Want,
            "Windows percent %u, upper %u: cap %u MHz", OsCaps[i].Percent, OsCaps[i].Upper, OsCaps[i].Want);
    }
    Check(GpuThermalOsPercent(100u, &Clamped) == 100u && Clamped == 0, "Windows 100 percent is not clamped");
    Check(GpuThermalOsPercent(101u, &Clamped) == 100u && Clamped == 1, "Windows 101 percent is clamped and flagged");
    Check(GpuThermalOsPercent(0xFFFFFFFFu, &Clamped) == 100u && Clamped == 1, "Windows ULONG_MAX is clamped and flagged");
    Check(GpuThermalOsPercent(0u, &Clamped) == 0u && Clamped == 0, "Windows zero percent is not clamped");
    Ok = 1;
    for (i = 0; i < GPU_DVFS_TIERS; i++) {
      CSF_U32 Previous = 0;

      for (j = 0; j <= 100u; j++) {
        CSF_U32 Got = GpuThermalOsCap(j, GpuClkTable[i].Mhz);
        CSF_U32 t;
        int IsTier = 0;

        for (t = 0; t < GPU_DVFS_TIERS; t++) {
          if (Got == GpuClkTable[t].Mhz) { IsTier = 1; }
        }
        if (!IsTier || Got > GpuClkTable[i].Mhz || Got < Previous) { Ok = 0; }
        Previous = Got;
      }
    }
    Check(Ok, "Windows exhaustive 5 upper tiers x 101 percentages: tier membership, ceiling and monotonicity");
  }

  // 开发板实测请求为版本 1、大小 56；无缓冲或大小不足仍须在版本核对之后判定。
  Check(GpuThermalQiCheck(1u, 56u, 1, 1u, 56u) == GPU_THERMAL_QI_OK, "board thermal query version 1 size 56 accepted");
  Check(GpuThermalQiCheck(1u, 64u, 1, 1u, 56u) == GPU_THERMAL_QI_OK, "larger thermal query buffer accepted");
  Check(GpuThermalQiCheck(0u, 56u, 1, 1u, 56u) == GPU_THERMAL_QI_VERSION, "thermal version 0 refused");
  Check(GpuThermalQiCheck(2u, 56u, 1, 1u, 56u) == GPU_THERMAL_QI_VERSION, "thermal version 2 refused");
  Check(GpuThermalQiCheck(1u, 55u, 1, 1u, 56u) == GPU_THERMAL_QI_BUFFER, "thermal size 55 refused");
  Check(GpuThermalQiCheck(1u, 0u, 1, 1u, 56u) == GPU_THERMAL_QI_BUFFER, "thermal size zero refused");
  Check(GpuThermalQiCheck(1u, 56u, 0, 1u, 56u) == GPU_THERMAL_QI_BUFFER, "null thermal buffer refused");
  Check(GpuThermalQiCheck(2u, 0u, 0, 1u, 56u) == GPU_THERMAL_QI_VERSION, "thermal version checked before null buffer and size");

  // 两个上限先取较低者再选档，固定档降频及恢复共用既有强制标志。
  {
    CSF_U32 OsCap = GpuThermalOsCap(67u, 594u);
    CSF_U32 Cap = (594u < OsCap) ? 594u : OsCap;
    int Forced = 0;

    Check(Cap == 396u && GpuDvfsPick(198u, 1000u, 1000u, 594u, Cap, 0, 0u) == 396u,
          "thermal cap 594 and Windows 67 percent cap 100 percent load at 396 MHz");
    OsCap = GpuThermalOsCap(100u, 594u);
    Cap = (297u < OsCap) ? 297u : OsCap;
    Check(Cap == 297u && GpuDvfsPick(594u, 1000u, 1000u, 594u, Cap, 0, 0u) == 297u,
          "Windows 100 percent preserves the lower internal thermal cap 297");
    OsCap = GpuThermalOsCap(66u, 594u);
    Cap = (594u < OsCap) ? 594u : OsCap;
    Check(GpuDvfsFixedPick(594u, 594u, Cap, 0, 0u, &Forced) == 297u && Forced == 1,
          "fixed mode Windows 66 percent selects 297 and sets the forced flag");
    OsCap = GpuThermalOsCap(100u, 594u);
    Check(GpuDvfsFixedPick(297u, 594u, OsCap, Forced, 0u, &Forced) == 594u && Forced == 0,
          "fixed mode Windows 100 percent restores 594 and clears the forced flag");
    Check(GpuDvfsPick(750u, 1000u, 1000u, 594u, OsCap, 0, 0u) ==
          GpuDvfsPick(750u, 1000u, 1000u, 594u, 750u, 0, 0u),
          "Windows 100 percent and CPLL fallback preserve the existing load-selected result");
    Check(GpuDvfsFixedPick(750u, 594u, OsCap, 0, 0u, &Forced) == 750u && Forced == 0,
          "Windows 100 percent and CPLL fallback preserve the fixed tool tier and flag");
    Check(GpuDvfsFixedPick(297u, 594u, OsCap, 1, 0u, &Forced) == 594u && Forced == 0,
          "Windows 100 percent and CPLL fallback restore the effective upper tier and clear the forced flag");
  }
}

// =====================================================================================================================
// DSP-TOP-PWR comp：显示控制器组件的合表、取值与查询入参（header-only video_rtpm_calc.h；qai.c 的建表、两种查询
//   与视频模块分派 F 状态用同一份）
// =====================================================================================================================
// 真实输入：节点表按 video_hw.c 的 RkgVidNodeTableBuild 的写法填（按引擎号的"已上电"数组），用开发板实测的两个视频节点
//   （VDPU381 与 VDPU981，11-16 的包日志 "vdec: jobs: nodes 2"），即 vdec0 与 AV1 起来的节点表。开关取值覆盖
//   0、1、2 与"值不存在"（调用方按 0 传入）。
static int
HtRtpmCompSame (const RKG_VID_RTPM_COMP *A, const RKG_VID_RTPM_COMP *B)
{
  return (A->Kind == B->Kind && A->Node == B->Node && A->EngIx == B->EngIx && A->Name == B->Name &&
          A->StateCount == B->StateCount && A->Flags == B->Flags && A->Cur == B->Cur && A->ToF1 == B->ToF1 &&
          A->ToF0 == B->ToF0 && A->Refused == B->Refused && A->ArrivedInF1 == B->ArrivedInF1 &&
          A->Fail == B->Fail && A->LastDownUs == B->LastDownUs && A->LastUpUs == B->LastUpUs &&
          A->MaxUpUs == B->MaxUpUs) ? 1 : 0;
}

void
TestDispRtpmComp (void)
{
  static const uint32_t VideoMode[3] = { RKG_VID_RTPM_MODE_OFF, RKG_VID_RTPM_MODE_WDDM, RKG_VID_RTPM_MODE_DRIVER };
  static const uint32_t DispValue[4] = { 0u, 1u, 2u, 0u };   // 最后一格是"值不存在"：调用方按 0 传入
  static const uint8_t  DispRest[8] = { 0xbc, 0x91, 0x34, 0x39, 0x82, 0x99, 0x64, 0x10 };
  RKG_VID_NODE_TABLE      Tab;
  RKG_VID_NODE_TABLE      One;
  RKG_VID_RTPM_COMP       Video[RKG_VID_RTPM_COMP_MAX];
  RKG_VID_RTPM_COMP       All[RKG_VID_RTPM_COMP_MAX];
  RKG_RTPM_DISPLAY_COMP   D;
  const RKG_VID_RTPM_GUID *G;
  uint32_t                Up[RKG_VID_ENGINE_SLOTS];
  uint32_t                VideoCount;
  uint32_t                RepV;
  uint32_t                Comps;
  uint32_t                Reported;
  uint32_t                DispIndex;
  uint32_t                Invalid;
  uint32_t                Base;
  uint32_t                V;
  uint32_t                M;
  uint32_t                I;
  int                     Ok;

  Section("DSP-TOP-PWR comp");

  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_AV1] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(Tab.Count == 3u, "the board node table: node 0, VDPU381 and VDPU981 (%u node(s))", Tab.Count);

  // 1. 合表的十二格：VideoRtpm ∈ {0,1,2} × DisplayRtpm ∈ {0,1,2,值不存在}。VideoRtpm 是 2（驱动自管）时组件表、
  //    Reported 与能力位与 RkgVidRtpmCompBuild 逐字段相同——显示组件接不上去，因为报给系统的组件是表的前 Reported 个，
  //    而驱动自管的视频组件不报又必须留在表里做按需上电。是 1（WDDM）时显示组件接在视频的组件之后；是 0 时只建组件 0
  //    与显示组件。Invalid 只在取值不是 0、1 时置 1（值不存在按 0 传入，不置）。
  for (V = 0u; V < 3u; V++) {
    VideoCount = RkgVidRtpmCompBuild(VideoMode[V], &Tab, &RepV, Video);
    for (M = 0u; M < 4u; M++) {
      Comps = RkgRtpmCompBuildAll(VideoMode[V], DispValue[M], &Tab, &Reported, &DispIndex, &Invalid, All);
      Ok = (Invalid == (((DispValue[M] != RKG_RTPM_DISPLAY_OFF) && (DispValue[M] != RKG_RTPM_DISPLAY_ON)) ? 1u : 0u))
               ? 1 : 0;
      if (DispValue[M] != RKG_RTPM_DISPLAY_ON || VideoMode[V] == RKG_VID_RTPM_MODE_DRIVER) {
        Ok = Ok && Comps == VideoCount && Reported == RepV && DispIndex == RKG_RTPM_INDEX_NONE &&
             memcmp(All, Video, sizeof(All)) == 0 && RkgVidRtpmCapsOn(Reported) == RkgVidRtpmCapsOn(RepV);
      } else {
        Base = (VideoMode[V] == RKG_VID_RTPM_MODE_WDDM) ? VideoCount : 1u;
        Ok = Ok && Comps == Base + 1u && Reported == Base + 1u && DispIndex == Base &&
             RkgVidRtpmCapsOn(Reported) == 1u && All[Base].Kind == RKG_RTPM_KIND_DISPLAY;
        if (Ok != 0 && VideoMode[V] == RKG_VID_RTPM_MODE_WDDM && VideoCount != 0u) {
          Ok = HtRtpmCompSame(&All[0], &Video[0]);
        }
      }
      Check(Ok != 0, "video mode %u, display value %u%s: %u component(s), %u reported, display index %u, "
            "invalid %u, capability %u", VideoMode[V], DispValue[M], (M == 3u) ? " (absent)" : "", Comps, Reported,
            DispIndex, Invalid, RkgVidRtpmCapsOn(Reported));
    }
  }

  // 2. 显示组件的项与取值：种类、不用节点序、2 个状态、只有 DriverCompletesFStateTransition（0x2）、名字与 GUID
  (void)RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_WDDM, RKG_RTPM_DISPLAY_ON, &Tab, &Reported, &DispIndex, &Invalid, All);
  Check(All[DispIndex].Kind == RKG_RTPM_KIND_DISPLAY && All[DispIndex].Node == RKG_RTPM_NODE_DISPLAY &&
        All[DispIndex].Node == 0xFFFFFFFFu && All[DispIndex].EngIx == RKG_VID_ENGINE_COUNT &&
        All[DispIndex].Name == RKG_RTPM_NAME_DISPLAY && All[DispIndex].StateCount == 2u &&
        All[DispIndex].Flags == RKG_VID_RTPM_FLAG_DRIVER_COMPLETES && All[DispIndex].Flags == 0x2u &&
        All[DispIndex].Cur == 0u && All[DispIndex].ToF1 == 0u && All[DispIndex].ToF0 == 0u,
        "the display component: kind %u, node 0x%X, %u state(s), flags 0x%x", All[DispIndex].Kind,
        All[DispIndex].Node, All[DispIndex].StateCount, All[DispIndex].Flags);
  G = RkgVidRtpmCompGuid(RKG_RTPM_NAME_DISPLAY);
  Check(RtpmLe32(G->B) == 0x29c0d041u && RtpmLe16(G->B + 4) == 0x9f99u && RtpmLe16(G->B + 6) == 0x4620u &&
        memcmp(G->B + 8, DispRest, 8) == 0 &&
        strcmp(RkgVidRtpmCompText(RKG_RTPM_NAME_DISPLAY), "Display controller") == 0 &&
        strlen(RkgVidRtpmCompText(RKG_RTPM_NAME_DISPLAY)) < 40u,
        "the display component GUID is 0x29c0d041-0x9f99-0x4620-... and the name is \"Display controller\"");
  Check(memcmp(G->B, RkgVidRtpmCompGuid(RKG_VID_RTPM_NAME_3D)->B, 16) != 0 &&
        memcmp(G->B, RkgVidRtpmCompGuid(RKG_VID_NODE_NAME_VDPU381)->B, 16) != 0,
        "the display GUID differs from the node GUIDs");

  // 3. 显示组件的完整取值（RkgDispPwrComp）：类型 5（DXGK_POWER_COMPONENT_OTHER）、F0 与 F1 的四个数值、
  //    名字、节点序、ProviderCount。数值取 expect.txt。
  RkgDispPwrComp(&D);
  Check(D.Type == RKG_RTPM_TYPE_OTHER && RKG_RTPM_TYPE_OTHER == 5u && D.StateCount == 2u && D.Flags == 0x2u &&
        D.Name == RKG_RTPM_NAME_DISPLAY && D.Node == RKG_RTPM_NODE_DISPLAY && D.ProviderCount == 0u,
        "the display component: type %u (DXGK_POWER_COMPONENT_OTHER), %u state(s), flags 0x%x, providers %u",
        D.Type, D.StateCount, D.Flags, D.ProviderCount);
  Check(D.State[RKG_VID_RTPM_F0].TransitionLatency == 0ull && D.State[RKG_VID_RTPM_F0].ResidencyRequirement == 0ull &&
        D.State[RKG_VID_RTPM_F0].NominalPower == 200000u,
        "F0: TransitionLatency %llu, ResidencyRequirement %llu, NominalPower %u uW",
        D.State[RKG_VID_RTPM_F0].TransitionLatency, D.State[RKG_VID_RTPM_F0].ResidencyRequirement,
        D.State[RKG_VID_RTPM_F0].NominalPower);
  Check(D.State[RKG_VID_RTPM_F1].TransitionLatency == 12000000ull &&
        D.State[RKG_VID_RTPM_F1].ResidencyRequirement == 10000000ull && D.State[RKG_VID_RTPM_F1].NominalPower == 0u,
        "F1: TransitionLatency %llu (1.2 s), ResidencyRequirement %llu (1 s), NominalPower %u uW",
        D.State[RKG_VID_RTPM_F1].TransitionLatency, D.State[RKG_VID_RTPM_F1].ResidencyRequirement,
        D.State[RKG_VID_RTPM_F1].NominalPower);

  // 4. 视频的表为空（只有节点 0、没有视频节点）时显示开关为 1：照第二个分支补组件 0，它仍是节点 0
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &One);
  Comps = RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_WDDM, RKG_RTPM_DISPLAY_ON, &One, &Reported, &DispIndex, &Invalid, All);
  Check(One.Count == 1u && Comps == 2u && Reported == 2u && DispIndex == 1u && Invalid == 0u &&
        All[0].Kind == RKG_RTPM_KIND_ENGINE && All[0].Node == RKG_VID_NODE_3D && All[0].EngIx == RKG_VID_ENGINE_COUNT &&
        All[0].Name == RKG_VID_RTPM_NAME_3D && All[0].StateCount == 1u && All[0].Flags == 0u &&
        All[1].Kind == RKG_RTPM_KIND_DISPLAY,
        "node 0 only with the display switch on: component 0 is node 0, the display component is component %u",
        DispIndex);

  // 5. 空指针：出参为空回 0 并把 Reported 清 0、显示序号置空；Reported 为空仍回组件数
  Comps = RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_WDDM, RKG_RTPM_DISPLAY_ON, &Tab, &Reported, &DispIndex, &Invalid, NULL);
  Check(Comps == 0u && Reported == 0u && DispIndex == RKG_RTPM_INDEX_NONE && Invalid == 0u,
        "a null component table output: 0 and the outputs are cleared");
  Comps = RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_WDDM, RKG_RTPM_DISPLAY_ON, &Tab, NULL, &DispIndex, &Invalid, All);
  Check(Comps == Tab.Count + 1u && DispIndex == Tab.Count && Invalid == 0u,
        "a null reported count: the component count still answers %u", Comps);

  // 6. POWERCOMPONENTINFO 的入参在合表之后：组件序 0、报告数减 1（显示组件）、报告数、0xFFFFFFFF，长度 0 与 3
  (void)RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_WDDM, RKG_RTPM_DISPLAY_ON, &Tab, &Reported, &DispIndex, &Invalid, All);
  Check(RkgVidRtpmPcCheck(4u, 0u, Reported) == RKG_VID_RTPM_PC_OK &&
        RkgVidRtpmPcCheck(4u, Reported - 1u, Reported) == RKG_VID_RTPM_PC_OK &&
        RkgVidRtpmPcCheck(4u, Reported, Reported) == RKG_VID_RTPM_PC_BAD_INDEX &&
        RkgVidRtpmPcCheck(4u, 0xFFFFFFFFu, Reported) == RKG_VID_RTPM_PC_BAD_INDEX &&
        RkgVidRtpmPcCheck(0u, 0u, Reported) == RKG_VID_RTPM_PC_BAD_INPUT &&
        RkgVidRtpmPcCheck(3u, 0u, Reported) == RKG_VID_RTPM_PC_BAD_INPUT,
        "with %u reported component(s): indices 0 and %u are accepted; %u, 0xFFFFFFFF, a 0-byte and a 3-byte input "
        "are refused", Reported, Reported - 1u, Reported);
}

// =====================================================================================================================
// DSP-TOP-PWR hook：显示开关的五格换算、合表接入后的报告数与能力位、显示组件序上的 F 状态请求核对
// =====================================================================================================================
// 真实输入与上一节同一份节点表（开发板实测的两个视频节点）。qai.c 的 RkgVidNodesSet 把 DisplayRtpm 的原值直接交给
// RkgRtpmCompBuildAll，因此五格换算与 Invalid 在这里按合表函数核对；显示组件序上的请求按 RkgFStateRequestPlan 核对，
// 与 rtpm_hub.c 的 RkgDxgkSetPowerComponentFState 分派用同一份函数。
void
TestDispRtpmHook (void)
{
  static const uint32_t Value[5] = { 0u, 1u, 2u, 0xFFFFFFFFu, 0u };   // 最后一格是"值不存在"：调用方按 0 传入
  RKG_VID_NODE_TABLE    Tab;
  RKG_VID_RTPM_COMP     All[RKG_VID_RTPM_COMP_MAX];
  uint32_t              Up[RKG_VID_ENGINE_SLOTS];
  uint32_t              Comps;
  uint32_t              Reported;
  uint32_t              DispIndex;
  uint32_t              Invalid;
  uint32_t              I;

  Section("DSP-TOP-PWR hook");

  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_AV1] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);

  // 1. 五格换算：0 与"值不存在"按 0（Invalid 0），1 报告显示组件，2 与 0xFFFFFFFF 按 0 且 Invalid 1。
  for (I = 0u; I < 5u; I++) {
    Comps = RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_WDDM, Value[I], &Tab, &Reported, &DispIndex, &Invalid, All);
    if (Value[I] == RKG_RTPM_DISPLAY_ON) {
      Check(Invalid == 0u && Comps == Tab.Count + 1u && Reported == Tab.Count + 1u && DispIndex == Tab.Count &&
            RkgVidRtpmCapsOn(Reported) == 1u,
            "DisplayRtpm 1: %u component(s), %u reported, display index %u, invalid %u, capability 1", Comps, Reported,
            DispIndex, Invalid);
    } else {
      Check((Invalid == (((Value[I] != RKG_RTPM_DISPLAY_OFF) && (Value[I] != RKG_RTPM_DISPLAY_ON)) ? 1u : 0u)) &&
            Comps == Tab.Count && Reported == Tab.Count && DispIndex == RKG_RTPM_INDEX_NONE &&
            RkgVidRtpmCapsOn(Reported) == 1u,
            "DisplayRtpm %u%s: %u component(s) (video only), %u reported, display index 0x%X, invalid %u", Value[I],
            (I == 4u) ? " (absent)" : "", Comps, Reported, DispIndex, Invalid);
    }
  }

  // 2. 两个开关都不设：一个组件都不建、报告数 0、能力位 0，与起点逐字相同。
  Comps = RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_OFF, RKG_RTPM_DISPLAY_OFF, &Tab, &Reported, &DispIndex, &Invalid,
                              All);
  Check(Comps == 0u && Reported == 0u && DispIndex == RKG_RTPM_INDEX_NONE && Invalid == 0u &&
        RkgVidRtpmCapsOn(Reported) == 0u, "both switches off: 0 component(s), 0 reported, capability 0");

  // 3. VideoRtpm 不是 1 而显示开关为 1：表 = 组件 0（节点 0）+ 显示组件，报告数与能力位按表里的全部组件。
  Comps = RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_OFF, RKG_RTPM_DISPLAY_ON, &Tab, &Reported, &DispIndex, &Invalid, All);
  Check(Comps == 2u && Reported == 2u && DispIndex == 1u && Invalid == 0u && RkgVidRtpmCapsOn(Reported) == 1u &&
        All[0].Kind == RKG_RTPM_KIND_ENGINE && All[1].Kind == RKG_RTPM_KIND_DISPLAY,
        "VideoRtpm 0 with DisplayRtpm 1: %u component(s), %u reported, display index %u", Comps, Reported, DispIndex);

  // 4. 显示组件序上的请求核对：报告的组件数之内、状态数 2 → 采纳切换；F2 → BAD_F；报告数 → BAD_COMP；
  //    组件 0（只有 F0）→ 不动作；0xFFFFFFFF → BAD_COMP。
  (void)RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_WDDM, RKG_RTPM_DISPLAY_ON, &Tab, &Reported, &DispIndex, &Invalid, All);
  Check(DispIndex == Reported - 1u && All[DispIndex].StateCount == 2u &&
        RkgFStateRequestPlan(Reported, DispIndex, All[DispIndex].StateCount, RKG_VID_RTPM_F0) == RKG_FSTATE_REQ_SWITCH &&
        RkgFStateRequestPlan(Reported, DispIndex, All[DispIndex].StateCount, RKG_VID_RTPM_F1) == RKG_FSTATE_REQ_SWITCH &&
        RkgFStateRequestPlan(Reported, DispIndex, All[DispIndex].StateCount, 2u) == RKG_FSTATE_REQ_BAD_F &&
        RkgFStateRequestPlan(Reported, Reported, 2u, 0u) == RKG_FSTATE_REQ_BAD_COMP &&
        RkgFStateRequestPlan(Reported, 0u, All[0].StateCount, 0u) == RKG_FSTATE_REQ_NOACT &&
        RkgFStateRequestPlan(Reported, 0xFFFFFFFFu, 0u, 0u) == RKG_FSTATE_REQ_BAD_COMP,
        "display component %u of %u: F0 and F1 accepted, F2 refused by the state count", DispIndex, Reported);

  // 5. 生效模式 RkgVidRtpmModeEffective（视频单元按需上电）：开关只决定组件报不报给系统，硬件的按需进出 F0 与空闲下电
  //    一律由驱动做。0（缺省）与 2 都按驱动自管执行，1 照报 WDDM 组件，越界与本文件其余换算同一规则（收下 0、1、2）。
  //    报告数因此只在开关为 1 时非 0，而组件表在三个取值下都建得出来——按需上电靠它判每个节点在不在 F0。
  //    输入是开关的三种合法取值与两个越界值；节点表与前几节同一份（开发板实测的两个视频节点）。
  {
    static const uint32_t Switch[5] = { RKG_VID_RTPM_MODE_OFF, RKG_VID_RTPM_MODE_WDDM, RKG_VID_RTPM_MODE_DRIVER,
                                        3u, 0xFFFFFFFFu };
    uint32_t              Eff;

    for (I = 0u; I < 5u; I++) {
      Eff = RkgVidRtpmModeEffective(Switch[I]);
      Comps = RkgVidRtpmCompBuild(Eff, &Tab, &Reported, All);
      Check(Eff == ((Switch[I] == RKG_VID_RTPM_MODE_WDDM) ? RKG_VID_RTPM_MODE_WDDM : RKG_VID_RTPM_MODE_DRIVER) &&
            Comps == Tab.Count && Reported == ((Switch[I] == RKG_VID_RTPM_MODE_WDDM) ? Tab.Count : 0u) &&
            RkgVidRtpmCapsOn(Reported) == ((Switch[I] == RKG_VID_RTPM_MODE_WDDM) ? 1u : 0u),
            "VideoRtpm %u takes effect as mode %u: %u component(s) built, %u reported (only mode 1 reports them, "
            "the on-demand power-up uses the table in every mode)", Switch[I], Eff, Comps, Reported);
    }
  }
}

// =====================================================================================================================
// KMD-PWR-RTPM calc：整个 GPU 运行时电源的取值（header-only gpu_rtpm_calc.h；qai.c 的组件 0 应答用同一份）
// =====================================================================================================================
// 期望值由脚本算出：各 342 次的一组开发板实测里温断电与温重启的最大值 64100 µs 与 76608 µs（停留要求），全部实测里最长的温重启
//   155475 µs（切换时延），能量模型的三个参数（C、f、V）。F 状态与模式的表外值按 UINT 的边界取 2、3 与 0xFFFFFFFF。
void
TestGpuRtpmCalc (void)
{
  static const uint32_t Modes[5] = { 0u, 1u, 2u, 3u, 0xFFFFFFFFu };
  static const uint32_t Fs[4] = { 0u, 1u, 2u, 0xFFFFFFFFu };
  // 开发板实测：一组运行时温断电与温重启各 342 次的最大耗时（µs），停留要求按它们取
  static const unsigned long long WarmSuspendUs = 64100ull;
  static const unsigned long long WarmResumeUs = 76608ull;
  // 开发板实测：驱动自管、内核态提交一组 150 次温重启的最大耗时（µs），切换时延按它取
  static const unsigned long long WarmResumeMaxUs = 155475ull;
  RKG_VID_RTPM_FSTATE   S;
  RKG_VID_RTPM_FSTATE   V;
  uint32_t              Count;
  uint32_t              Flags;
  uint32_t              Mode;
  uint32_t              Reason;
  uint32_t              I;

  Section("KMD-PWR-RTPM calc");

  // 1. F 状态的取值：F0 = 0、0、996360 µW；F1 = 3110000、1410000（100 ns）、0 µW；表外与视频组件同一规则（全 0）
  RkgGpuRtpmFState(0u, &S);
  Check(S.TransitionLatency == 0ull && S.ResidencyRequirement == 0ull && S.NominalPower == 996360u,
        "F0: TransitionLatency %llu, ResidencyRequirement %llu, NominalPower %u uW (expect.txt: 996360)",
        S.TransitionLatency, S.ResidencyRequirement, S.NominalPower);
  RkgGpuRtpmFState(1u, &S);
  Check(S.TransitionLatency == 3110000ull && S.ResidencyRequirement == 1410000ull && S.NominalPower == 0u &&
        S.TransitionLatency / 10ull == 311000ull,
        "F1: TransitionLatency %llu (311000 us = 2 x the longest measured warm resume 155475 us, rounded up to 1 ms), "
        "ResidencyRequirement %llu (141 ms), NominalPower %u", S.TransitionLatency, S.ResidencyRequirement,
        S.NominalPower);
  // F1 的切换时延取全部实测里最长温重启 155475 µs 的 2 倍向上取整到 1 ms；停留要求取各 342 次那组实测的最长温断电 64100 µs
  //   与最长温重启 76608 µs 之和（一次往返期间不省电）向上取整到 1 ms；两者都换成 100 ns，且声明的时延不小于实测最大值
  Check(((2ull * WarmResumeMaxUs + 999ull) / 1000ull) * 1000ull * 10ull == RKG_GPU_RTPM_F1_TRANSITION_LATENCY &&
        RKG_GPU_RTPM_F1_TRANSITION_LATENCY == 3110000ull &&
        RKG_GPU_RTPM_F1_TRANSITION_LATENCY >= WarmResumeMaxUs * 10ull &&
        RKG_GPU_RTPM_F1_TRANSITION_LATENCY >= WarmResumeUs * 10ull,
        "F1 TransitionLatency %llu (100 ns) = 2 x the longest measured warm resume %llu us, rounded up to 1 ms",
        (unsigned long long)RKG_GPU_RTPM_F1_TRANSITION_LATENCY, WarmResumeMaxUs);
  Check(((WarmSuspendUs + WarmResumeUs + 999ull) / 1000ull) * 10000ull == RKG_GPU_RTPM_F1_RESIDENCY &&
        WarmSuspendUs + WarmResumeUs == 140708ull,
        "F1 ResidencyRequirement %llu (100 ns) = longest warm suspend %llu us + longest warm resume %llu us = %llu us, "
        "rounded up to 1 ms", (unsigned long long)RKG_GPU_RTPM_F1_RESIDENCY, WarmSuspendUs, WarmResumeUs,
        WarmSuspendUs + WarmResumeUs);
  for (I = 2u; I < 4u; I++) {
    RkgGpuRtpmFState(Fs[I], &S);
    RkgVidRtpmFState(Fs[I], &V);
    Check(S.TransitionLatency == 0ull && S.ResidencyRequirement == 0ull && S.NominalPower == 0u &&
          S.TransitionLatency == V.TransitionLatency && S.ResidencyRequirement == V.ResidencyRequirement &&
          S.NominalPower == V.NominalPower,
          "F 0x%X (outside the table): all three values 0, the same rule as the video components", Fs[I]);
  }

  // 2. 组件 0 的应答：只有模式 1 报 2 个状态与 0x6（DriverCompletesFStateTransition | TransitionTo_F0_OnDx）
  for (I = 0u; I < 5u; I++) {
    Count = 0xFFFFFFFFu;
    Flags = 0xFFFFFFFFu;
    RkgGpuRtpmComp0(Modes[I], &Count, &Flags);
    Check((Modes[I] == 1u) ? (Count == 2u && Flags == 0x6u) : (Count == 1u && Flags == 0u),
          "component 0 in mode 0x%X: %u state(s), flags 0x%x", Modes[I], Count, Flags);
  }

  // 3. 开关 GpuRtpm 的读法与 VideoRtpm 同一张表：0、1、2 收下；3 与 0xFFFFFFFF 按 0 且一行 W；值不存在按 0 不写；
  //    类型不符按 0 且一行 W
  for (I = 0u; I < 5u; I++) {
    Mode = 0xEEu;
    Reason = RkgVidRtpmModePlan(RKG_VID_RTPM_READ_OK, Modes[I], &Mode);
    Check((Modes[I] <= 2u) ? (Mode == Modes[I] && Reason == RKG_VID_RTPM_SW_NONE)
                           : (Mode == RKG_GPU_RTPM_MODE_OFF && Reason == RKG_VID_RTPM_SW_RANGE),
          "GpuRtpm value 0x%X: mode %u, reason %u", Modes[I], Mode, Reason);
  }
  Reason = RkgVidRtpmModePlan(RKG_VID_RTPM_READ_ABSENT, 0u, &Mode);
  Check(Mode == RKG_GPU_RTPM_MODE_OFF && Reason == RKG_VID_RTPM_SW_NONE, "GpuRtpm absent: mode %u, no line", Mode);
  Reason = RkgVidRtpmModePlan(RKG_VID_RTPM_READ_TYPE, 1u, &Mode);
  Check(Mode == RKG_GPU_RTPM_MODE_OFF && Reason == RKG_VID_RTPM_SW_TYPE,
        "GpuRtpm is not a REG_DWORD: mode %u, one W line", Mode);

  // 4. 常量：等 F0 的上限 622 ms（F1 切换时延的 2 倍）、空闲 200 ms（瑞芯微 kbase 的缺省断电延时）与它的相对到期时间，
  //    空闲时长不小于 F1 的停留要求；判定用的状态取值与驱动常量同值
  Check(RKG_GPU_RTPM_REF_WAIT_MS == 622u &&RKG_GPU_RTPM_REF_WAIT_MS * 10000ull == 2ull * RKG_GPU_RTPM_F1_TRANSITION_LATENCY &&
        RKG_GPU_RTPM_IDLE_MS == 200u && RKG_GPU_RTPM_IDLE_DUE == -2000000ll &&
        (uint64_t)RKG_GPU_RTPM_IDLE_MS * 10000ull >= RKG_GPU_RTPM_F1_RESIDENCY,
        "wait F0 limit %u ms (2 x F1 TransitionLatency), idle %u ms, due %lld (100 ns)", RKG_GPU_RTPM_REF_WAIT_MS,
        RKG_GPU_RTPM_IDLE_MS, RKG_GPU_RTPM_IDLE_DUE);
  Check(RKG_GPU_RTPM_ENG_READY == RKGPU_ENGINE_READY && RKG_GPU_RTPM_ENG_SUSPENDED == RKG_PS_ENG_SUSPENDED &&
        RKG_GPU_RTPM_HW_FW_RUNNING == RKGPU_ESC_HW_FW_RUNNING && RKG_GPU_RTPM_HW_OFF_KEPT == RKGPU_ESC_HW_OFF_KEPT &&
        RKG_GPU_RTPM_MODE_WDDM == RKG_VID_RTPM_MODE_WDDM && RKG_GPU_RTPM_MODE_DRIVER == RKG_VID_RTPM_MODE_DRIVER,
        "engine READY %u, SUSPENDED %u, HwState FW_RUNNING %u, OFF_KEPT %u match the driver constants",
        RKG_GPU_RTPM_ENG_READY, RKG_GPU_RTPM_ENG_SUSPENDED, RKG_GPU_RTPM_HW_FW_RUNNING, RKG_GPU_RTPM_HW_OFF_KEPT);

  // 5. 与视频无关的公共部分（rtpm_common.h）与视频头留下的旧名 RKG_VID_RTPM_*：取值逐项相同；组件项与 F 状态的结构是
  //    同一个类型（typedef 别名），本模块按公共类型写、视频的组件表按旧名传，两边交换指针不用转换（类型不同时
  //    /W4 /WX 报 C4133）。gpu_rtpm_calc.h 只依赖 rtpm_common.h 与 vid_ids.h，补建组件 0 照样写进视频的组件表。
  {
    RKG_VID_RTPM_COMP     VidComp[2] = { { 7u, 7u, 7u, 7u, 7u, 7u, 7u } };
    RKG_RTPM_COMP        *Common = VidComp;
    RKG_RTPM_FSTATE      *CommonF = &V;
    RKG_RTPM_DISPLAY_COMP Disp;
    uint32_t              N = 0u;
    uint32_t              R = 0u;

    Check(RKG_VID_RTPM_MODE_OFF == RKG_RTPM_MODE_OFF && RKG_VID_RTPM_MODE_WDDM == RKG_RTPM_MODE_WDDM &&
          RKG_VID_RTPM_MODE_DRIVER == RKG_RTPM_MODE_DRIVER && RKG_GPU_RTPM_MODE_OFF == RKG_RTPM_MODE_OFF &&
          RKG_VID_RTPM_F0 == RKG_RTPM_F0 && RKG_VID_RTPM_F1 == RKG_RTPM_F1 &&
          RKG_VID_RTPM_FLAG_DRIVER_COMPLETES == RKG_RTPM_FLAG_DRIVER_COMPLETES &&
          RKG_VID_RTPM_FLAG_F0_ON_DX == RKG_RTPM_FLAG_F0_ON_DX && RKG_VID_RTPM_VIDEO_FLAGS == RKG_RTPM_ENGINE_FLAGS &&
          RKG_RTPM_ENGINE_FLAGS == (RKG_RTPM_FLAG_DRIVER_COMPLETES | RKG_RTPM_FLAG_F0_ON_DX) &&
          RKG_GPU_RTPM_COMP0_FLAGS == RKG_RTPM_ENGINE_FLAGS && RKG_VID_RTPM_NAME_3D == RKG_RTPM_NAME_3D &&
          RKG_RTPM_DISPLAY_FLAGS == RKG_RTPM_FLAG_DRIVER_COMPLETES &&
          sizeof(RKG_VID_RTPM_COMP) == sizeof(RKG_RTPM_COMP) && sizeof(RKG_VID_RTPM_FSTATE) == sizeof(RKG_RTPM_FSTATE),
          "rtpm_common.h names equal the RKG_VID_RTPM_* aliases: engine flags 0x%x, name 3D %u, display flags 0x%x",
          RKG_RTPM_ENGINE_FLAGS, RKG_RTPM_NAME_3D, RKG_RTPM_DISPLAY_FLAGS);
    RkgGpuRtpmCompMerge(RKG_GPU_RTPM_MODE_WDDM, &N, &R, Common);
    Check(N == 1u && R == 1u && VidComp[0].Kind == RKG_RTPM_KIND_ENGINE && VidComp[0].Node == RKG_VID_NODE_3D &&
          VidComp[0].EngIx == RKG_VID_ENGINE_COUNT && VidComp[0].Name == RKG_RTPM_NAME_3D &&
          VidComp[0].StateCount == 1u && VidComp[0].Flags == 0u && VidComp[0].Cur == RKG_RTPM_F0,
          "component 0 built through RKG_RTPM_COMP into the video table: count %u, reported %u, node %u, engine %u, name %u",
          N, R, VidComp[0].Node, VidComp[0].EngIx, VidComp[0].Name);
    RkgVidRtpmFState(RKG_RTPM_F1, CommonF);
    Check(V.TransitionLatency == RKG_VID_RTPM_F1_TRANSITION_LATENCY && V.ResidencyRequirement == RKG_VID_RTPM_F1_RESIDENCY,
          "video F1 through RKG_RTPM_FSTATE: TransitionLatency %llu, ResidencyRequirement %llu", V.TransitionLatency,
          V.ResidencyRequirement);
    RkgDispPwrComp(&Disp);
    Check(Disp.Flags == RKG_RTPM_FLAG_DRIVER_COMPLETES && Disp.StateCount == 2u &&
          Disp.State[RKG_RTPM_F0].NominalPower == RKG_RTPM_DISPLAY_F0_POWER_UW &&
          Disp.State[RKG_RTPM_F1].TransitionLatency == RKG_RTPM_DISPLAY_F1_TRANSITION_LATENCY &&
          Disp.State[RKG_RTPM_F1].ResidencyRequirement == RKG_RTPM_DISPLAY_F1_RESIDENCY,
          "display component from rtpm_common.h: flags 0x%x, F0 power %u uW, F1 latency %llu", Disp.Flags,
          Disp.State[RKG_RTPM_F0].NominalPower, Disp.State[RKG_RTPM_F1].TransitionLatency);
  }
}

// =====================================================================================================================
// KMD-PWR-RTPM plan：一次切换的动作判定（header-only gpu_rtpm_calc.h；gpu_rtpm.c 的切换工作项用同一份）
// =====================================================================================================================
// 真实输入：开发板实测的引擎状态 READY 1、SUSPENDED 4，HwState FW_RUNNING 3、OFF_KEPT 5（温循环前后的读数）；其余逐项取
//   SDK 与驱动的各个取值与 UINT 的边界值。
void
TestGpuRtpmPlan (void)
{
  static const uint32_t BadEng[5] = { 0u, 2u, 3u, 4u, 7u };
  static const uint32_t BadHw[6] = { 0u, 1u, 2u, 4u, 5u, 9u };
  static const uint32_t BadF[2] = { 2u, 0xFFFFFFFFu };
  const char           *Name;
  uint32_t              Act;
  uint32_t              I;
  uint32_t              J;
  int                   Ok;

  Section("KMD-PWR-RTPM plan");

  // 1. 已在目标：F0→F0（在运行）、F1→F1（已断电）
  Act = RkgGpuRtpmPlan(0u, 0u, 0u, 0u, 1u, 3u, 0u, 0u);
  Check(Act == RKG_GPU_RTPM_ACT_NONE, "F0 -> F0 (engine 1, HwState 3): %s", RkgGpuRtpmPlanName(Act));
  Act = RkgGpuRtpmPlan(1u, 1u, 0u, 0u, 4u, 5u, 0u, 0u);
  Check(Act == RKG_GPU_RTPM_ACT_NONE, "F1 -> F1 (engine 4, HwState 5): %s", RkgGpuRtpmPlanName(Act));

  // 2. 要 F1，开发板实测的正常状态：引擎 READY 1、HwState FW_RUNNING 3、引用 0、不忙、无复位、不停止
  Act = RkgGpuRtpmPlan(0u, 1u, 0u, 0u, 1u, 3u, 0u, 0u);
  Check(Act == RKG_GPU_RTPM_ACT_DOWN, "F0 -> F1 (engine 1, HwState 3, no reference, idle): %s", RkgGpuRtpmPlanName(Act));

  // 3. 要 F1，逐项置一个条件
  Act = RkgGpuRtpmPlan(0u, 1u, 1u, 0u, 1u, 3u, 0u, 0u);
  Check(Act == RKG_GPU_RTPM_ACT_REFUSE_STOPPING, "F0 -> F1 while stopping: %s", RkgGpuRtpmPlanName(Act));
  Act = RkgGpuRtpmPlan(0u, 1u, 0u, 1u, 1u, 3u, 0u, 0u);
  Check(Act == RKG_GPU_RTPM_ACT_REFUSE_TDR, "F0 -> F1 during an adapter reset: %s", RkgGpuRtpmPlanName(Act));
  for (I = 0u; I < 5u; I++) {
    Act = RkgGpuRtpmPlan(0u, 1u, 0u, 0u, BadEng[I], 3u, 0u, 0u);
    Check(Act == RKG_GPU_RTPM_ACT_REFUSE_STATE, "F0 -> F1 with engine state %u: %s", BadEng[I], RkgGpuRtpmPlanName(Act));
  }
  for (I = 0u; I < 6u; I++) {
    Act = RkgGpuRtpmPlan(0u, 1u, 0u, 0u, 1u, BadHw[I], 0u, 0u);
    Check(Act == RKG_GPU_RTPM_ACT_REFUSE_STATE, "F0 -> F1 with HwState %u: %s", BadHw[I], RkgGpuRtpmPlanName(Act));
  }
  Act = RkgGpuRtpmPlan(0u, 1u, 0u, 0u, 1u, 3u, 1u, 0u);
  Check(Act == RKG_GPU_RTPM_ACT_REFUSE_REF, "F0 -> F1 with 1 active reference: %s", RkgGpuRtpmPlanName(Act));
  Act = RkgGpuRtpmPlan(0u, 1u, 0u, 0u, 1u, 3u, 0xFFFFFFFFu, 0u);
  Check(Act == RKG_GPU_RTPM_ACT_REFUSE_REF, "F0 -> F1 with 0xFFFFFFFF active references: %s", RkgGpuRtpmPlanName(Act));
  Act = RkgGpuRtpmPlan(0u, 1u, 0u, 0u, 1u, 3u, 0u, 1u);
  Check(Act == RKG_GPU_RTPM_ACT_REFUSE_BUSY, "F0 -> F1 with unretired submissions: %s", RkgGpuRtpmPlanName(Act));

  // 4. 次序：停止中先于整卡复位；整卡复位先于忙；引用先于忙
  Act = RkgGpuRtpmPlan(0u, 1u, 1u, 1u, 1u, 3u, 0u, 0u);
  Check(Act == RKG_GPU_RTPM_ACT_REFUSE_STOPPING, "stopping and adapter reset together: %s", RkgGpuRtpmPlanName(Act));
  Act = RkgGpuRtpmPlan(0u, 1u, 0u, 1u, 1u, 3u, 0u, 1u);
  Check(Act == RKG_GPU_RTPM_ACT_REFUSE_TDR, "adapter reset and busy together: %s", RkgGpuRtpmPlanName(Act));
  Act = RkgGpuRtpmPlan(0u, 1u, 0u, 0u, 1u, 3u, 1u, 1u);
  Check(Act == RKG_GPU_RTPM_ACT_REFUSE_REF, "an active reference and busy together: %s", RkgGpuRtpmPlanName(Act));

  // 5. 要 F0：开发板实测的断电状态（HwState 5、引擎 4）→ UP；整卡复位 → 推迟；停止中 → 拒绝
  Act = RkgGpuRtpmPlan(1u, 0u, 0u, 0u, 4u, 5u, 0u, 0u);
  Check(Act == RKG_GPU_RTPM_ACT_UP, "F1 -> F0 (engine 4, HwState 5): %s", RkgGpuRtpmPlanName(Act));
  Act = RkgGpuRtpmPlan(1u, 0u, 0u, 1u, 4u, 5u, 0u, 0u);
  Check(Act == RKG_GPU_RTPM_ACT_DEFER_TDR, "F1 -> F0 during an adapter reset: %s", RkgGpuRtpmPlanName(Act));
  Act = RkgGpuRtpmPlan(1u, 0u, 1u, 0u, 4u, 5u, 0u, 0u);
  Check(Act == RKG_GPU_RTPM_ACT_REFUSE_STOPPING, "F1 -> F0 while stopping: %s", RkgGpuRtpmPlanName(Act));

  // 6. 表外的 Cur 与 Want（2、0xFFFFFFFF）：按 REFUSE_STATE 返回（不动硬件）；停止中仍先判
  for (I = 0u; I < 2u; I++) {
    Ok = RkgGpuRtpmPlan(BadF[I], 0u, 0u, 0u, 1u, 3u, 0u, 0u) == RKG_GPU_RTPM_ACT_REFUSE_STATE &&
         RkgGpuRtpmPlan(BadF[I], 1u, 0u, 0u, 1u, 3u, 0u, 0u) == RKG_GPU_RTPM_ACT_REFUSE_STATE &&
         RkgGpuRtpmPlan(0u, BadF[I], 0u, 0u, 1u, 3u, 0u, 0u) == RKG_GPU_RTPM_ACT_REFUSE_STATE &&
         RkgGpuRtpmPlan(1u, BadF[I], 0u, 0u, 4u, 5u, 0u, 0u) == RKG_GPU_RTPM_ACT_REFUSE_STATE &&
         RkgGpuRtpmPlan(BadF[I], BadF[I], 0u, 0u, 1u, 3u, 0u, 0u) == RKG_GPU_RTPM_ACT_REFUSE_STATE &&
         RkgGpuRtpmPlan(BadF[I], BadF[I], 1u, 0u, 1u, 3u, 0u, 0u) == RKG_GPU_RTPM_ACT_REFUSE_STOPPING;
    Check(Ok, "Cur or Want 0x%X (outside the table): refused by state, stopping still first", BadF[I]);
  }

  // 7. 动作名：九个动作各有名字且互不相同；9 与 99 回 "?"
  Ok = 1;
  for (I = 0u; I < RKG_GPU_RTPM_ACT_COUNT; I++) {
    Name = RkgGpuRtpmPlanName(I);
    if (strcmp(Name, "?") == 0) {
      Ok = 0;
    }
    for (J = 0u; J < I; J++) {
      if (strcmp(Name, RkgGpuRtpmPlanName(J)) == 0) {
        Ok = 0;
      }
    }
  }
  Check(Ok && RKG_GPU_RTPM_ACT_COUNT == 9u && strcmp(RkgGpuRtpmPlanName(9u), "?") == 0 &&
        strcmp(RkgGpuRtpmPlanName(99u), "?") == 0, "nine distinct action names; 9 and 99 answer \"?\"");
}

// =====================================================================================================================
// KMD-PWR-RTPM comp：组件 0 的报告数调整、系统请求的入参与能力位（header-only gpu_rtpm_calc.h；qai.c 的 RkgVidNodesSet
//   与 rtpm_hub.c 的 F 状态 DDI 用同一份）
// =====================================================================================================================
// 真实输入：节点表与 DSP-TOP-PWR comp 同一份（开发板实测的 VDPU381 与 VDPU981 两个视频节点，"vdec: jobs: nodes 2"）。
//   开关取 GpuRtpm ∈ {0,1,2,3} × VideoRtpm ∈ {0,1,2} × DisplayRtpm ∈ {0,1}，GpuRtpm 先按 RkgVidRtpmModePlan 换算。
void
TestGpuRtpmComp (void)
{
  static const uint32_t GpuValue[4] = { 0u, 1u, 2u, 3u };
  static const uint32_t VideoMode[3] = { RKG_VID_RTPM_MODE_OFF, RKG_VID_RTPM_MODE_WDDM, RKG_VID_RTPM_MODE_DRIVER };
  static const uint32_t DispValue[2] = { 0u, 1u };
  static const uint32_t Fs[4] = { 0u, 1u, 2u, 0xFFFFFFFFu };
  RKG_VID_NODE_TABLE    Tab;
  RKG_VID_RTPM_COMP     Base[RKG_VID_RTPM_COMP_MAX];
  RKG_VID_RTPM_COMP     Merged[RKG_VID_RTPM_COMP_MAX];
  RKG_VID_RTPM_COMP     Ref[RKG_VID_RTPM_COMP_MAX];
  RKG_VID_RTPM_COMP     Zero;
  uint32_t              Up[RKG_VID_ENGINE_SLOTS];
  uint32_t              BaseCount;
  uint32_t              BaseRep;
  uint32_t              Count;
  uint32_t              Rep;
  uint32_t              RefRep;
  uint32_t              DispIndex;
  uint32_t              Invalid;
  uint32_t              GMode;
  uint32_t              Plan;
  uint32_t              G;
  uint32_t              V;
  uint32_t              D;
  uint32_t              I;
  uint32_t              CapsOn1 = 0u;
  int                   Ok;

  Section("KMD-PWR-RTPM comp");

  memset(&Zero, 0, sizeof(Zero));
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_AV1] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(Tab.Count == 3u, "the board node table: node 0, VDPU381 and VDPU981 (%u node(s))", Tab.Count);
  // 合表在 VideoRtpm 1 时建出的组件 0：补建的组件 0 与它逐字段相同
  (void)RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_WDDM, RKG_RTPM_DISPLAY_OFF, &Tab, &RefRep, &DispIndex, &Invalid, Ref);

  // 1. 二十四格
  for (G = 0u; G < 4u; G++) {
    (void)RkgVidRtpmModePlan(RKG_VID_RTPM_READ_OK, GpuValue[G], &GMode);
    for (V = 0u; V < 3u; V++) {
      for (D = 0u; D < 2u; D++) {
        BaseCount = RkgRtpmCompBuildAll(VideoMode[V], DispValue[D], &Tab, &BaseRep, &DispIndex, &Invalid, Base);
        memcpy(Merged, Base, sizeof(Merged));
        Count = BaseCount;
        Rep = BaseRep;
        RkgGpuRtpmCompMerge(GMode, &Count, &Rep, Merged);
        if (GMode != RKG_GPU_RTPM_MODE_WDDM) {
          // GpuRtpm 0、2、3：组件数、报告数、全部表项与合表结果逐字段相同（显示组件序不经这里，原样保留）
          Ok = Count == BaseCount && Rep == BaseRep && memcmp(Merged, Base, sizeof(Merged)) == 0;
        } else if (BaseRep == 0u) {
          // GpuRtpm 1 且合表的报告数为 0（VideoRtpm 不是 1、DisplayRtpm 0）：报告数 1；组件数原为 0 时补建组件 0、为 1，
          //   VideoRtpm 2 的表照建（3 项）时组件数不变
          Ok = Rep == 1u && Count == ((BaseCount == 0u) ? 1u : BaseCount) && HtRtpmCompSame(&Merged[0], &Ref[0]) &&
               memcmp(&Merged[1], &Base[1], sizeof(Merged) - sizeof(Merged[0])) == 0;
        } else {
          Ok = Count == BaseCount && Rep == BaseRep && memcmp(Merged, Base, sizeof(Merged)) == 0;
        }
        // 组件 0 的表项：有组件时恒为 StateCount 1、Flags 0、节点 0；没有组件时整项为 0（一个组件都没有建）
        if (Count != 0u) {
          Ok = Ok && Merged[0].StateCount == 1u && Merged[0].Flags == 0u && Merged[0].Node == RKG_VID_NODE_3D &&
               Merged[0].Kind == RKG_RTPM_KIND_ENGINE;
        } else {
          Ok = Ok && memcmp(&Merged[0], &Zero, sizeof(Zero)) == 0;
        }
        // 能力位与报告数非 0 一致；GpuRtpm 1 的六格全部为真
        Ok = Ok && RkgVidRtpmCapsOn(Rep) == ((Rep != 0u) ? 1u : 0u);
        if (GMode == RKG_GPU_RTPM_MODE_WDDM && RkgVidRtpmCapsOn(Rep) == 1u) {
          CapsOn1++;
        }
        Check(Ok, "GpuRtpm %u (mode %u), VideoRtpm %u, DisplayRtpm %u: %u component(s) (merged %u), %u reported "
              "(merged %u), component 0 states %u flags 0x%x, capability %u", GpuValue[G], GMode, VideoMode[V],
              DispValue[D], BaseCount, Count, BaseRep, Rep, Merged[0].StateCount, Merged[0].Flags, RkgVidRtpmCapsOn(Rep));
      }
    }
  }
  Check(CapsOn1 == 6u, "GpuRtpm 1: the capability is on in all six cells (%u)", CapsOn1);

  // 2. 组件 0 的请求入参：模式 1 时 F0、F1 合法，2 与 0xFFFFFFFF 越界；模式 0 与 2 交回现有判定（组件 0 状态数 1：
  //    F0 不动作、其余参数无效）
  for (I = 0u; I < 4u; I++) {
    Plan = RkgGpuRtpmRequestPlan(RKG_GPU_RTPM_MODE_WDDM, Fs[I]);
    Check(Plan == ((Fs[I] < 2u) ? RKG_GPU_RTPM_REQ_OK : RKG_GPU_RTPM_REQ_BAD_F), "mode 1, F 0x%X: %s", Fs[I],
          (Plan == RKG_GPU_RTPM_REQ_OK) ? "accepted" : "out of range");
    for (G = 0u; G < 3u; G += 2u) {
      Plan = RkgGpuRtpmRequestPlan(G, Fs[I]);
      Check(Plan == RKG_GPU_RTPM_REQ_PASS &&
            RkgFStateRequestPlan(1u, 0u, 1u, Fs[I]) == ((Fs[I] == 0u) ? RKG_FSTATE_REQ_NOACT : RKG_FSTATE_REQ_BAD_F),
            "mode %u, F 0x%X: passed to the existing check (%s)", G, Fs[I], (Fs[I] == 0u) ? "no action" : "bad F state");
    }
  }

  // 3. 补建的空指针：表为空时只改两个数，不写表项
  Count = 0u;
  Rep = 0u;
  RkgGpuRtpmCompMerge(RKG_GPU_RTPM_MODE_WDDM, &Count, &Rep, NULL);
  Check(Count == 1u && Rep == 1u, "a null component table: count %u, reported %u", Count, Rep);
}

// =====================================================================================================================
// KMD-PWR-RTPM idle：驱动自管的空闲判定与取值（header-only gpu_rtpm_calc.h；gpu_rtpm.c 的空闲边沿用同一份）
// =====================================================================================================================
// 期望值来自期望值脚本的输出：空闲 50 ms 的相对到期时间 -500000（100 ns），等 F0 的上限 126 ms（F1 的
//   TransitionLatency 63 ms 的 2 倍），整卡复位等切换的上限 3000 ms（TdrDdiDelay 5000 ms 减复位自身的步骤 1600 ms，
//   向下取整到 1 s）。温断电、温重启与失败回退全程的超时求和 17000 ms 只作对照：上限不覆盖失败回退的长尾。
void
TestGpuRtpmIdle (void)
{
  static const uint32_t Modes[4] = { RKG_GPU_RTPM_MODE_OFF, RKG_GPU_RTPM_MODE_WDDM, RKG_GPU_RTPM_MODE_DRIVER, 3u };
  static const uint32_t Curs[2] = { RKG_GPU_RTPM_F0, RKG_GPU_RTPM_F1 };
  static const uint32_t Refs[3] = { 0u, 1u, 0xFFFFFFFFu };
  uint32_t              M;
  uint32_t              C;
  uint32_t              B;
  uint32_t              R;
  uint32_t              S;
  uint32_t              Got;
  uint32_t              Want;

  Section("KMD-PWR-RTPM idle");

  // 1. 全表：模式 0、1、2、3 × F0 与 F1 × 忙与不忙 × 引用 0、1、0xFFFFFFFF × 停止与不停止；只有模式 2、F0、不忙、
  //    引用 0、不停止布置
  for (M = 0u; M < 4u; M++) {
    for (C = 0u; C < 2u; C++) {
      for (B = 0u; B < 2u; B++) {
        for (R = 0u; R < 3u; R++) {
          for (S = 0u; S < 2u; S++) {
            Got = RkgGpuRtpmIdleArm(Modes[M], Curs[C], B, Refs[R], S);
            Want = (Modes[M] == RKG_GPU_RTPM_MODE_DRIVER && Curs[C] == RKG_GPU_RTPM_F0 && B == 0u && Refs[R] == 0u &&
                    S == 0u) ? 1u : 0u;
            Check(Got == Want, "idle arm: mode %u, F%u, busy %u, refs 0x%X, stopping %u -> %u", Modes[M], Curs[C], B,
                  Refs[R], S, Want);
          }
        }
      }
    }
  }

  // 2. 取值
  Check(RKG_GPU_RTPM_IDLE_DUE == -2000000ll, "idle due: %lld (100 ns, relative)", (long long)RKG_GPU_RTPM_IDLE_DUE);
  Check(RKG_GPU_RTPM_IDLE_DUE == -(long long)RKG_GPU_RTPM_IDLE_MS * 10000ll &&
        (unsigned long long)RKG_GPU_RTPM_IDLE_MS * 10000ull >= RKG_GPU_RTPM_F1_RESIDENCY,
        "idle %u ms is not shorter than the F1 ResidencyRequirement", RKG_GPU_RTPM_IDLE_MS);
  Check(RKG_GPU_RTPM_REF_WAIT_MS == 622u && RKG_GPU_RTPM_REF_WAIT_MS == 2u *(RKG_GPU_RTPM_F1_TRANSITION_LATENCY / 10000u),
        "wait F0 limit: %u ms", RKG_GPU_RTPM_REF_WAIT_MS);
  Check(RKG_GPU_RTPM_TDR_WAIT_MS == 3000u, "adapter reset wait limit: %u ms", RKG_GPU_RTPM_TDR_WAIT_MS);
  Check(RKG_GPU_RTPM_TDR_WAIT_MS == ((5000u - 1600u) / 1000u) * 1000u,
        "the wait limit is TdrDdiDelay 5000 ms minus the reset steps 1600 ms, rounded down to 1 s");
  Check(RKG_GPU_RTPM_TDR_WAIT_MS + 1600u <= 5000u, "the wait limit plus the reset steps stays within TdrDdiDelay");
  Check(RKG_TDR_RTPM_QUIESCE_MS == RKG_GPU_RTPM_TDR_WAIT_MS,
        "the component 0 wait limit is the adapter reset quiesce budget shared with the video wait: %u ms",
        RKG_TDR_RTPM_QUIESCE_MS);
}

// =====================================================================================================================
// KMD-PWR-RTPM gate：运行时电源断电期间的入口放行（header-only gpu_rtpm_calc.h；engine.c 的 RkgEngineQueryInfo 与
//   escape.c 的 RkgEscEngineEnter 用同一份）。入参与 KMD-HIB-WARM psentry 同一组：引擎状态 0 OFF、1 READY、2 RESETTING、
//   3 LOST、4 SUSPENDED、5（表外），rundown 可取与已收掉；再加 RtpmOff 0 与 1。
//   开发板温循环序列取完成行的状态原值：`engine: suspended (READY -> SUSPENDED)` 为 4、`engine: resumed
//   (SUSPENDED -> READY, gen 1)` 为 1。
// =====================================================================================================================
void
TestGpuRtpmGate (void)
{
  static const struct {
    const char *Step;
    uint32_t    State;
    uint32_t    Closed;
    uint32_t    Off;
    uint32_t    Want;
  } Seq[] = {
    { "power off in progress (engine suspended, rundown closed, RtpmOff 1)", 4u, 1u, 1u, RKG_PS_GATE_REF_RUNDOWN },
    { "power off done (rundown reopened, RtpmOff 1)",                       4u, 0u, 1u, RKG_PS_GATE_OK_RTPM_OFF },
    { "power on done (engine resumed, RtpmOff cleared)",                    1u, 0u, 0u, RKG_PS_GATE_OK },
  };
  uint32_t Off;
  uint32_t St;
  uint32_t Cl;
  uint32_t Got;
  uint32_t Want;
  uint32_t I;

  Section("KMD-PWR-RTPM gate");

  // 1. 纯头抄的编号与 pwrsave.h 同值
  Check(RKG_GPU_RTPM_GATE_OK == RKG_PS_GATE_OK && RKG_GPU_RTPM_GATE_REF_STATE == RKG_PS_GATE_REF_STATE &&
        RKG_GPU_RTPM_GATE_REF_RUNDOWN == RKG_PS_GATE_REF_RUNDOWN && RKG_GPU_RTPM_GATE_OK_RTPM_OFF == RKG_PS_GATE_OK_RTPM_OFF,
        "gate codes match pwrsave.h (ok_rtpm_off %u)", RKG_PS_GATE_OK_RTPM_OFF);

  // 2. 二十四格：RtpmOff 0 的十二格与 RkgPsEntryGate 逐值相同；RtpmOff 1 只有 SUSPENDED 两格不同
  for (Off = 0u; Off < 2u; Off++) {
    for (St = 0u; St < 6u; St++) {
      for (Cl = 0u; Cl < 2u; Cl++) {
        Got = RkgGpuRtpmEntryGate(St, Cl, Off);
        if (Off != 0u && St == RKG_PS_ENG_SUSPENDED) {
          Want = (Cl != 0u) ? RKG_PS_GATE_REF_RUNDOWN : RKG_PS_GATE_OK_RTPM_OFF;
        } else {
          Want = RkgPsEntryGate(St, Cl);
        }
        Check(Got == Want, "entry gate: RtpmOff %u, engine %u, rundown %s -> %s", Off, St, (Cl != 0u) ? "closed" : "open",
              RkgPsEntryGateName(Want));
      }
    }
  }

  // 3. 开发板温循环序列逐步加上 RtpmOff
  for (I = 0u; I < 3u; I++) {
    Got = RkgGpuRtpmEntryGate(Seq[I].State, Seq[I].Closed, Seq[I].Off);
    Check(Got == Seq[I].Want, "board sequence step %u: %s -> %s", I + 1u, Seq[I].Step, RkgPsEntryGateName(Seq[I].Want));
  }

  // 4. 原因名；RkgPsEntryGate 自己不返回新码
  Check(strcmp(RkgPsEntryGateName(RKG_PS_GATE_OK_RTPM_OFF), "ok (runtime power off)") == 0, "gate name: ok (runtime power off)");
  Check(RkgPsEntryGate(RKG_PS_ENG_SUSPENDED, 0u) == RKG_PS_GATE_REF_STATE,
        "RkgPsEntryGate keeps SUSPENDED + rundown open -> refused (engine not Ready)");

  // 5. 被拒时是否等切换结束再判一次。开发板实测：下电第 2～4 步期间引擎状态 4、rundown 已收掉、RtpmOff 1 → 等；
  //    同一状态而 RtpmOff 0（D3 的挂起）→ 不等；引擎 1（READY）而 rundown 已收掉 → 不等
  Check(RkgGpuRtpmEntryWaitSwitch(4u, 1u, 1u) == 1u, "wait switch: engine 4, rundown closed, RtpmOff 1 -> wait");
  Check(RkgGpuRtpmEntryWaitSwitch(4u, 1u, 0u) == 0u, "wait switch: engine 4, rundown closed, RtpmOff 0 -> no wait");
  Check(RkgGpuRtpmEntryWaitSwitch(1u, 1u, 1u) == 0u, "wait switch: engine 1, rundown closed, RtpmOff 1 -> no wait");
  // 二十四格：只有 RtpmOff 1、SUSPENDED、rundown 已收掉一格要等，它正是 RkgGpuRtpmEntryGate 按运行时电源回 REF_RUNDOWN 的一格
  for (Off = 0u; Off < 2u; Off++) {
    for (St = 0u; St < 6u; St++) {
      for (Cl = 0u; Cl < 2u; Cl++) {
        Want = (Off != 0u && St == RKG_PS_ENG_SUSPENDED && Cl != 0u) ? 1u : 0u;
        Check(RkgGpuRtpmEntryWaitSwitch(St, Cl, Off) == Want, "wait switch: RtpmOff %u, engine %u, rundown %s -> %s", Off,
              St, (Cl != 0u) ? "closed" : "open", (Want != 0u) ? "wait" : "no wait");
      }
    }
  }

  // 5b. F0 -> F1 下电切换窗口（引擎 4、rundown 已收掉、RtpmOff 1）要等 CtlLock；切换做完（rundown 重开、引擎仍 4、
  //     RtpmOff 1）重试放行 OK_RTPM_OFF，不再要等；真实设备停止/不可恢复（OFF 0、RESETTING 2、LOST 3、D3 挂起 RtpmOff 0）
  //     一律不等、仍按原码拒绝（REF_STATE），已在断电完成后的 SUSPENDED 才放行
  Check(RkgGpuRtpmEntryWaitSwitch(4u, 1u, 1u) == 1u && RkgGpuRtpmEntryGate(4u, 1u, 1u) == RKG_PS_GATE_REF_RUNDOWN,
        "switch window: SUSPENDED + rundown closed + RtpmOff 1 -> wait then retry (still refused before switch ends)");
  Check(RkgGpuRtpmEntryWaitSwitch(4u, 0u, 1u) == 0u && RkgGpuRtpmEntryGate(4u, 0u, 1u) == RKG_PS_GATE_OK_RTPM_OFF,
        "after switch: SUSPENDED + rundown reopened + RtpmOff 1 -> retry accepted, no further wait");
  for (St = 0u; St < 6u; St++) {
    if (St == 4u) {
      continue;
    }
    Want = (St == RKG_PS_ENG_READY) ? RKG_PS_GATE_REF_RUNDOWN : RKG_PS_GATE_REF_STATE;
    Check(RkgGpuRtpmEntryWaitSwitch(St, 1u, 1u) == 0u && RkgGpuRtpmEntryGate(St, 1u, 1u) == Want &&
          RkgGpuRtpmEntryWaitSwitch(St, 1u, 0u) == 0u && RkgGpuRtpmEntryGate(St, 1u, 0u) == Want,
          "stopped/unrecoverable engine %u with rundown closed: no wait, refused as before (%s)", St,
          RkgPsEntryGateName(Want));
  }
  Check(RkgGpuRtpmEntryWaitSwitch(4u, 1u, 0u) == 0u && RkgGpuRtpmEntryGate(4u, 1u, 0u) == RKG_PS_GATE_REF_STATE,
        "D3 suspend (SUSPENDED, rundown closed, RtpmOff 0): no wait, refused as before");

  // 6. 建上下文的放行。开发板实测：用户态驱动建设备之后 50 ms 空闲断电，随后的 CreateContext 收到引擎状态 4、RtpmOff 1，
  //    起点按"不是 READY"拒绝（STATUS_DEVICE_NOT_READY），应用收到设备移除；这一格现在放行。D3 的挂起（状态 4、RtpmOff 0）
  //    照旧拒绝
  Check(RkgGpuRtpmCtxCreateOk(4u, 1u) == 1u, "create context: engine 4 (SUSPENDED), RtpmOff 1 (board, F1) -> accepted");
  Check(RkgGpuRtpmCtxCreateOk(4u, 0u) == 0u, "create context: engine 4 (SUSPENDED), RtpmOff 0 (D3) -> refused");
  Check(RkgGpuRtpmCtxCreateOk(1u, 0u) == 1u, "create context: engine 1 (READY), RtpmOff 0 -> accepted");
  // 十二格：OFF 0、READY 1、RESETTING 2、LOST 3、SUSPENDED 4、表外 5 各配 RtpmOff 0 与 1
  for (Off = 0u; Off < 2u; Off++) {
    for (St = 0u; St < 6u; St++) {
      Want = (St == 1u || St == 2u || (St == 4u && Off != 0u)) ? 1u : 0u;
      Check(RkgGpuRtpmCtxCreateOk(St, Off) == Want, "create context: engine %u, RtpmOff %u -> %s", St, Off,
            (Want != 0u) ? "accepted" : "refused");
    }
  }
  Check(RKG_GPU_RTPM_ENG_RESETTING == 2u, "engine RESETTING is 2 (rk3588gpu_uapi.h RKGPU_ENGINE_RESETTING)");
}

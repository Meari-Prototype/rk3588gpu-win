// test_kmd_vidpwr.c：视频电源的寄存器模型（PMU1、CRU 与 IEP2 的窗口）与 IEP2 探测模式 2 的关闭分页失败处理。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 主机上没有视频单元，也没有 PMU 与 CRU：本程序用 kshim_mmio_add 登记三块窗口，把返回的映射地址直接写进
//   Dev->Pmu、Dev->Cru 与 Dev->Vid->Iep2，于是驱动原样执行的步骤表（video_calc.h 的公共段与低速段、一组 IOMMU、
//   video_iep2_calc.h 的上电表、下电表、软复位与 CRU 复位表）读写的就是下面的模型。
// 模型的寄存器语义只取步骤表的轮询与读回条件，不另造硬件行为：
//   * CRU 与 PMU 的写按瑞芯微的协议：高 16 位是写使能，只有使能的位取低 16 位的值（platform.md 的 PMU 与 CRU 两节）。
//   * PMU 的派生位跟着写到位，位号取自 video_calc.h 的 RkgVidPdBits：PWR（0x14C）写 0 上电、写 1 断电；上电把
//     REPAIR（0x290，位号 = PWR 位 - 1）置 1、CHAIN（0x1F0，位号 = PWR 位 + 8）置 1、MEM_STATUS（0x1F8，位号同上）
//     清 0，断电反之；MEMPWR（0x1A0，位号同 PWR）写 1 断内存电、写 0 上内存电，同样推 CHAIN 与 MEM_STATUS；REQ
//     （0x10C）的每一位写什么，ACK（0x118）与 IDLE（0x120）的同一位在下一次读时就是什么——公共段的上电表第 8 步
//     与下电表第 5 步轮询这三位的组合。派生位在写回调里一次推到位，读之间不出现过渡状态。
//   * IEP2 窗口内的写是整字直写（不是写使能协议）：0x004 CONFIG0 的 bit21 启动软复位并自清，STATUS（0x014）的 bit0
//     随之变成 1（软复位表第 2 步轮询这一位）；0x054 VERSION 读开发板实测的 0x20075708（[31:28] 是主版本 2，通路核对
//     要求它）。+0x800 的一组 IOMMU 按 COMMAND（0x808）的码改 STATUS（0x804）的 bit0（分页已打开）与 bit2（已停顿）：
//     0 打开、1 关闭、2 停顿、3 退出停顿、5 页错误已处理、6 强制复位把这一组清空（打开分页表的第 10～13 步先写
//     DTE_ADDR、轮询读回、发命令 6、长轮询 DTE_ADDR 归 0）；DTE_ADDR（0x800）只保存 [31:4]，INT_MASK（0x81C）与
//     AUTO_GATING（0x824）读回存值。CRU 复位不当作清掉这一组（IEP2 没有这一项的开发板读数，模型的语义只到命令行）。
//   * 造失败的开关只在本模型里：关闭分页的命令不生效（STATUS 的 bit0 保持 1），用来走模式 2 的关闭分页失败与
//     下电链的关闭分页失败；GATE_CON(45) 的同值写（0x00700070，上电表第 1 步与下电表第 1 步写的是同一笔）从第 N 次起
//     不生效，用来让 IEP2 的下电表也失败；丢掉下一笔 INT_MASK 的写（数组保持旧值），用来让一组 INT_MASK 的读回不符；
//     丢掉下一笔低速段下电表的写（GATE_CON(44) 的 0x00220022，读回仍是打开值），用来看下电链里放低速段失败的一支；
//     丢掉下一笔 PD_VDPU 空闲请求（0x10C 的 bit8）对 ACK 的推进，用来看公共段下电表轮询等不到位的一支。
//   * 下电链的三处写发生时记下"IEP2 在运行"的取值：一组 INT_MASK ← 0、INT_EN ← 0 与关闭分页的第一笔命令。只在
//     用例打开记录开关之后才记，链上电那一段的写不参与。
// 输入取值：PMU 与 CRU 的初值取开发板实测的"Windows 运行中"一行（docs\video\platform\power-clock\testing.md）：
//   0x10C = 0、0x118 = 0x00000FFE、0x120 = 0x00000FFE、0x14C = 0x0000FFF8、0x180 = 0x0000FFF8、0x1A0 = 0、
//   0x1F0 = 0xFF0007FF、0x1F8 = 0x00FFF800、0x290 = 0xFFFF8003；CLKSEL_CON(89) = 0x8100、(90) = 0x1801、
//   (91) = 0x0001、(98) = 0x0021、(99) = 0x0160；GATE_CON(40)～(45) 与 SOFTRST_CON(40)～(45) 全为 0；GPLL_CON0 =
//   0xC6、GPLL_CON1 = 0x42、GPLL_CON2 = 0xFFFF0000、MODE_CON0 = 0x0544。设想值（开发板没有这些读数）：IEP2 的
//   CONFIG0 与 STATUS 起点为 0、它的一组 IOMMU 除 INT_MASK 外起点全 0、设备级空页目录的物理地址 0x049AC000；一组
//   INT_MASK 的起点取开发板实测的打开值 0x00000003（docs\video\d3d11-video\rga-iep\testing.md 记的
//   `iep2-irq-mask-on iep2 0x81c <= 0x00000003` 一笔），AUTO_GATING 取开发板实测的 0x80000003。
// 单测覆盖到的分支：模式 0 的整条上下电（下面第 1 例）、模式 2 的正常路径（第 2 例，核对日志里探测各段的 I 行与
//   下电表的那一笔）、模式 2 正常路径末尾的关闭分页失败（第 3 例）、关闭分页失败之后下电表也失败（第 4 例）、
//   IEP2 下电链里两笔屏蔽与清"在运行"的先后（第 5 例）、屏蔽读回不符时标志保留到关闭分页之后（第 6 例）、
//   屏蔽读回不符且关闭分页也不生效（第 7 例）、下电链的完成行排在两段放引用之后且计数只在此时加一（第 8 例）、
//   低速段放失败时不计不写完成行并标失效（第 9 例）、公共段放失败时同样如此（第 10 例）、rkjpegd 的窗口门控
//   （第 11 例）。其余六条下电链（AV1、vdec1、VDPU121、VEPU121 每核、RGA3 每核与 rkjpegd）的收尾与第 8 例同一形状，
//   不逐条建模，由核对代码逐条确认。
//   视频单元的三张次序表（video_hw.c 的 RkgVidIsrOrder、RkgVidDpcOrder、RkgVidDownOrder）：F2 段核三张表逐项等于改动前
//   hw.c 与 video_hw.c 的点名序列，各项的槽按名字比对函数指针，不在表里的单元槽为 NULL，ReadCores 只在两族的核 0 上；
//   F3 段在 GPU 断电时经 hw.c 的 RkgDxgkInterruptRoutine 进 RkgVidIsrAll，没有单元在运行时一笔 MMIO 都不读写，只有
//   IEP2（表的最后一项）上电并摆页错误时认领并排 DPC，且全部轨迹落在 IEP2 窗口内（DPC 一侧要引擎队列，不建端到端用例，
//   接线由 F2 的函数指针比对证明）。
//   以下两支没有单测，只能靠核对代码：
//   * 打开分页失败之后的补关（IEP2 探测体里 vidIep2MmuOff 的第一处调用）：模型的打开命令总是成功，要让打开表停在
//     第 8、9 步还得加一个只管打开命令的失败开关，与关闭那一支的两个开关相互牵制，因此没有造这一支。
//   * CRU 复位不当作清掉 IOMMU 组（上面一条写的语义）：模型不模拟复位线对一组 IOMMU 的影响，关闭表读到"分页已关闭"
//     的那一支因此不走 CRU 复位。
// 编码核（探测单元 3、4）没有用例：它的两个核与两组 IOMMU 还要编码核窗口的模型（0x000 的产品号、0x02C 的安全清除与
//   状态轮询位、两组组窗口），属 PMU 与 CRU 之外的模型部件；两个核的标失效也因此只靠核对代码（核 0 与核 1 各取自己的
//   电源单元号，不按"单元号 + 核号"算）。
#include "kmd_test.h"
#include "../../driver/video.h"  // 驱动的 GPU_VIDEO：包含次序里 WDK 的 km\video.h 排在 driver\ 之前（run-kshim.ps1 的 $kshimInc），写 "video.h" 取到 WDK 的头
#include "hwq.h"
#include "rk3588gpu.h"     // RkgDriverObject / RkgSetDriverObject：DriverEntry 登记的本驱动对象（工作项的 IoObject）
#include "vidshadhold.h"   // RKG_VID_SHAD_HELD：RkgVidShadReleaseHeldEng 的扣留项
#include <stdio.h>
#include <string.h>

// 三块窗口的物理地址与长度（驱动里同名：regs.h 的 PMU1_PHYS / PMU1_MAP_SIZE、CRU_PHYS / CRU_MAP_SIZE，
//   video_calc.h 的 RKG_VID_WIN_IEP2_PHYS / RKG_VID_WIN_IEP2_LEN）
#define VIDPWR_PMU_PA   PMU1_PHYS
#define VIDPWR_CRU_PA   CRU_PHYS
#define VIDPWR_IEP2_PA  RKG_VID_WIN_IEP2_PHYS

// 一组 IOMMU 的组内基址（组 0）
#define VIDPWR_MMU_GRP  (RKG_VID_IEP2_MMU_BASE + RKG_VID_IEP2_MMU_GROUP * 0x40u)

// 设备级空页目录的物理地址（设想值：一张清零的表页，两次探测共用；驱动按第 2 版编码后写进 DTE_ADDR）
#define VIDPWR_DIR_PA   0x049AC000ull

typedef struct {
  ULONG Off;
  ULONG Val;
} VIDPWR_SEED;

static ULONG64 g_PmuPa;
static ULONG64 g_CruPa;
static ULONG64 g_Iep2Pa;
static BOOLEAN g_Iep2OffStuck;      // 1 = 关闭分页的命令不生效（STATUS 的 bit0 保持 1）
static ULONG   g_Gate45DeadFrom;    // 0 = 不造；N = GATE_CON(45) 的第 N 次同值写起不生效
static ULONG   g_Gate45Writes;      // 本次用例内 GATE_CON(45) 的 0x00700070 写了几笔（每次上电算一次，见 VidPwrRigUp）
static BOOLEAN g_Iep2MaskDrop;      // 1 = 丢掉下一笔 INT_MASK 的写（读回是旧值），丢过一笔即自动清 0
static ULONG   g_Iep2MaskDropped;   // 本次用例丢掉的 INT_MASK 写笔数
static BOOLEAN g_LowOffDrop;        // 1 = 丢掉下一笔低速段下电表的写（GATE_CON(44) 的 0x00220022），丢过即清 0
static ULONG   g_LowOffDropped;     // 本次用例丢掉低速段下电表的写笔数
static BOOLEAN g_PmuAckDrop;        // 1 = 下一笔 PD_VDPU 空闲请求不推 ACK 的 bit8（下电表第 5 步等不到位）
static BOOLEAN g_Vdec0SoftNoReady;  // 1 = vdec0 软复位置使能后不就绪（软复位轮询超时）
static ULONG   g_Vdec0WrStallUs;    // 非 0 = vdec0 窗口每笔写前忙等这么久（造切换耗时；0 不影响其他用例）
// 下电链的三处写发生时"IEP2 在运行"的取值，各记第一笔；记录开关由用例在下电链之前打开
static PGPU_DEVICE g_Dev;           // 当前用例的被测设备：模型回调用它读"IEP2 在运行"
static BOOLEAN g_Iep2Record;        // 1 = 记下这三处
static BOOLEAN g_Iep2MaskSeen;      // 已经记过第一笔一组 INT_MASK 的写
static BOOLEAN g_Iep2EnSeen;        // 已经记过第一笔 INT_EN 的写
static BOOLEAN g_Iep2CloseSeen;     // 已经记过关闭分页的第一笔命令
static BOOLEAN g_Iep2RunAtMask;     // 第一笔一组 INT_MASK 的写时的"IEP2 在运行"
static BOOLEAN g_Iep2RunAtEn;       // 第一笔 INT_EN 的写时的"IEP2 在运行"
static BOOLEAN g_Iep2RunAtClose;    // 关闭分页的第一笔命令写时的"IEP2 在运行"

// 视频电源的模型窗口与适配器
typedef struct {
  PGPU_DEVICE Dev;
} VIDPWR_RIG;

static ULONG VidPwrPeek(ULONG64 Pa)
{
  return kshim_mmio_peek32(Pa);
}

// 改 PMU 的一个位（派生位由写回调推）：读改写，不经回调也不记轨迹
static VOID VidPwrPmuBit(ULONG Off, ULONG Bit, ULONG Val)
{
  ULONG64 Pa = g_PmuPa + Off;
  ULONG   V = VidPwrPeek(Pa);

  kshim_mmio_poke32(Pa, (Val != 0u) ? (V | (1u << Bit)) : (V & ~(1u << Bit)));
}

// PMU 的写：写使能在高 16 位，只改使能的位；REPAIR、CHAIN、MEM_STATUS、ACK、IDLE 跟着写到位
static BOOLEAN VidPwrPmuWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - g_PmuPa);
  ULONG We  = (ULONG)((Value >> 16) & 0xFFFFu);
  ULONG Dat = (ULONG)Value & 0xFFFFu;
  ULONG Old;
  ULONG B;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "pmu: a %lu-byte access at 0x%03x; the model answers 32-bit accesses only", (ULONG)Width, Off);
  }
  Old = VidPwrPeek(Pa);
  kshim_mmio_poke32(Pa, (Old & ~We) | (Dat & We));
  for (B = 0u; B < 16u; B++) {
    ULONG One;

    if ((We & (1u << B)) == 0u) {
      continue;
    }
    One = (Dat >> B) & 1u;
    if (Off == RKG_VID_PMU_PWR) {                    // 1 = 断电请求，0 = 上电请求
      if (B >= 1u) {
        VidPwrPmuBit(RKG_VID_PMU_REPAIR, B - 1u, One ^ 1u);
      }
      if (B + 8u < 32u) {
        VidPwrPmuBit(RKG_VID_PMU_CHAIN, B + 8u, One ^ 1u);
        VidPwrPmuBit(RKG_VID_PMU_MEMSTATUS, B + 8u, One);
      }
    } else if (Off == RKG_VID_PMU_MEMPWR) {           // 1 = 断内存电
      if (B + 8u < 32u) {
        VidPwrPmuBit(RKG_VID_PMU_MEMSTATUS, B + 8u, One);
        VidPwrPmuBit(RKG_VID_PMU_CHAIN, B + 8u, One ^ 1u);
      }
    } else if (Off == RKG_VID_PMU_REQ) {              // 请求位写什么，应答与空闲的同一位就是什么
      if (g_PmuAckDrop != FALSE && B == 8u) {         // 只推空闲位：公共段下电表第 5 步等 ACK 的 bit8 超时
        g_PmuAckDrop = FALSE;
        VidPwrPmuBit(RKG_VID_PMU_IDLE, B, One);
        continue;
      }
      VidPwrPmuBit(RKG_VID_PMU_ACK, B, One);
      VidPwrPmuBit(RKG_VID_PMU_IDLE, B, One);
    }
  }
  return FALSE;                                      // 值已按写使能合并并写进数组
}

// CRU 的写：写使能在高 16 位，只改使能的位。另有两项：GATE_CON(45) 的 0x00700070 写逐笔计数（与造失败的开关无关，
//   单测据此核对上电表与下电表各写了一笔）；同值写从第 N 次起不生效，用来让下电表失败
static BOOLEAN VidPwrCruWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - g_CruPa);
  ULONG We  = (ULONG)((Value >> 16) & 0xFFFFu);
  ULONG Dat = (ULONG)Value & 0xFFFFu;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "cru: a %lu-byte access at 0x%03x; the model answers 32-bit accesses only", (ULONG)Width, Off);
  }
  if (Off == RKG_VID_CRU_GATE44 && We == 0x0022u && Dat == 0x0022u && g_LowOffDrop != FALSE) {
    g_LowOffDrop = FALSE;
    g_LowOffDropped++;
    return FALSE;                                  // 写没生效：读回仍是打开值（bit1、5 为 0）
  }
  if (Off == RKG_VID_CRU_GATE45 && We == 0x0070u && Dat == 0x0070u) {
    g_Gate45Writes++;
    if (g_Gate45DeadFrom != 0u && g_Gate45Writes >= g_Gate45DeadFrom) {
      return FALSE;                                  // 写没生效：数组保持原值，下一次读回的就是旧值
    }
  }
  kshim_mmio_poke32(Pa, (VidPwrPeek(Pa) & ~We) | (Dat & We));
  return FALSE;
}

// 一组 IOMMU 的 COMMAND：按命令码改 STATUS，强制复位把这一组清空
static VOID VidPwrIep2Command(ULONG Cmd)
{
  ULONG64 Status = g_Iep2Pa + VIDPWR_MMU_GRP + RKG_VID_MMU_STATUS;
  ULONG   V = VidPwrPeek(Status);

  if (g_Iep2Record != FALSE && (Cmd & 0x7u) == RKG_VID_MMU_CMD_OFF && g_Iep2CloseSeen == FALSE) {
    g_Iep2CloseSeen = TRUE;
    g_Iep2RunAtClose = g_Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running;
  }
  switch (Cmd & 0x7u) {
  case RKG_VID_MMU_CMD_ON:
    V |= RKG_VID_MMU_ST_PAGING;
    break;
  case RKG_VID_MMU_CMD_OFF:
    if (g_Iep2OffStuck == FALSE) {
      V &= ~RKG_VID_MMU_ST_PAGING;
    }
    break;
  case RKG_VID_MMU_CMD_STALL:
    V |= RKG_VID_MMU_ST_STALL;
    break;
  case RKG_VID_MMU_CMD_UNSTALL:
    V &= ~RKG_VID_MMU_ST_STALL;
    break;
  case RKG_VID_MMU_CMD_FLT_DONE:
    V &= ~RKG_VID_MMU_ST_FAULT;
    break;
  case RKG_VID_MMU_CMD_FORCE_RST:
    kshim_mmio_poke32(g_Iep2Pa + VIDPWR_MMU_GRP + RKG_VID_MMU_DTE_ADDR, 0u);
    kshim_mmio_poke32(g_Iep2Pa + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_MASK, 0u);
    kshim_mmio_poke32(g_Iep2Pa + VIDPWR_MMU_GRP + RKG_VID_MMU_AUTO_GATING, 0u);
    V = 0u;
    break;
  default:                                           // 4 = 清 TLB：不留状态
    break;
  }
  kshim_mmio_poke32(Status, V);
}

// IEP2 窗口的写：整字直写；CONFIG0 的 bit21 自清并让 STATUS 的 bit0 置 1；DTE_ADDR 只保存 [31:4]；COMMAND 走命令
static BOOLEAN VidPwrIep2Write(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - g_Iep2Pa);
  ULONG Val = (ULONG)Value;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "iep2: a %lu-byte access at 0x%03x; the model answers 32-bit accesses only", (ULONG)Width, Off);
  }
  if (Off == VIDPWR_MMU_GRP + RKG_VID_MMU_INT_MASK) {
    if (g_Iep2Record != FALSE && g_Iep2MaskSeen == FALSE) {
      g_Iep2MaskSeen = TRUE;
      g_Iep2RunAtMask = g_Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running;
    }
    if (g_Iep2MaskDrop != FALSE) {                   // 这一笔没落到数组：写后读回的是旧值
      g_Iep2MaskDrop = FALSE;
      g_Iep2MaskDropped++;
      return FALSE;
    }
  }
  if (Off == RKG_VID_IEP2_INT_EN_REG && Val == 0u) {
    if (g_Iep2Record != FALSE && g_Iep2EnSeen == FALSE) {
      g_Iep2EnSeen = TRUE;
      g_Iep2RunAtEn = g_Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running;
    }
  }
  if (Off == RKG_VID_IEP2_CONFIG0) {
    kshim_mmio_poke32(Pa, Val & ~RKG_VID_IEP2_SOFT_RST_BIT);
    if ((Val & RKG_VID_IEP2_SOFT_RST_BIT) != 0u) {
      ULONG64 Status = g_Iep2Pa + RKG_VID_IEP2_STATUS;

      kshim_mmio_poke32(Status, VidPwrPeek(Status) | RKG_VID_IEP2_STATUS_DONE);
    }
    return FALSE;
  }
  if (Off == VIDPWR_MMU_GRP + RKG_VID_MMU_DTE_ADDR) {
    kshim_mmio_poke32(Pa, Val & RKG_VID_MMU_DTE_RD_MASK);
    return FALSE;
  }
  if (Off == VIDPWR_MMU_GRP + RKG_VID_MMU_COMMAND) {
    VidPwrIep2Command(Val);
    return FALSE;
  }
  kshim_mmio_poke32(Pa, Val);
  return FALSE;
}

static const VIDPWR_SEED k_pmuSeed[] = {
  { RKG_VID_PMU_REQ,       0x00000000u },
  { RKG_VID_PMU_ACK,       0x00000FFEu },
  { RKG_VID_PMU_IDLE,      0x00000FFEu },
  { RKG_VID_PMU_PWR,       0x0000FFF8u },
  { RKG_VID_PMU_STATUS,    0x0000FFF8u },
  { RKG_VID_PMU_MEMPWR,    0x00000000u },
  { RKG_VID_PMU_CHAIN,     0xFF0007FFu },
  { RKG_VID_PMU_MEMSTATUS, 0x00FFF800u },
  { RKG_VID_PMU_REPAIR,    0xFFFF8003u },
};

static const VIDPWR_SEED k_cruSeed[] = {
  { RKG_VID_CRU_SEL89,     0x00008100u },
  { RKG_VID_CRU_SEL90,     0x00001801u },
  { RKG_VID_CRU_SEL91,     0x00000001u },
  { RKG_VID_CRU_SEL98,     0x00000021u },
  { RKG_VID_CRU_SEL99,     0x00000160u },
  { RKG_VID_CRU_GPLL_CON0, 0x000000C6u },
  { RKG_VID_CRU_GPLL_CON1, 0x00000042u },
  { RKG_VID_CRU_GPLL_CON2, 0xFFFF0000u },
  { RKG_VID_CRU_MODE_CON0, 0x00000544u },
};

// 设备级空页目录的表页：驱动只读它、只取它的物理地址，本程序不经过 GPU 的表页缓存
static ULONG g_PageDir[RKG_VID_MMU_DIR_ENTRIES];

// rkjpegd 的假窗口：门控那一例只比较窗口回调给的指针，不解引用它
static ULONG g_JpgdWin[RKG_VID_WIN_JPEGD_LEN / 4u];

static VOID VidPwrRigUp(VIDPWR_RIG *R)
{
  volatile UCHAR *Pmu;
  volatile UCHAR *Cru;
  volatile UCHAR *Iep2;
  PGPU_DEVICE     Dev;
  ULONG           I;

  RtlZeroMemory(R, sizeof(*R));
  g_PmuPa = VIDPWR_PMU_PA;
  g_CruPa = VIDPWR_CRU_PA;
  g_Iep2Pa = VIDPWR_IEP2_PA;
  g_Iep2OffStuck = FALSE;
  g_Gate45DeadFrom = 0u;
  g_Gate45Writes = 0u;
  g_Iep2MaskDrop = FALSE;
  g_Iep2MaskDropped = 0u;
  g_LowOffDrop = FALSE;
  g_LowOffDropped = 0u;
  g_PmuAckDrop = FALSE;
  g_Vdec0SoftNoReady = FALSE;
  g_Vdec0WrStallUs = 0u;
  g_Iep2Record = FALSE;
  g_Iep2MaskSeen = FALSE;
  g_Iep2EnSeen = FALSE;
  g_Iep2CloseSeen = FALSE;
  g_Iep2RunAtMask = FALSE;
  g_Iep2RunAtEn = FALSE;
  g_Iep2RunAtClose = FALSE;
  RtlZeroMemory(g_PageDir, sizeof(g_PageDir));
  Pmu = kshim_mmio_add("pmu1", g_PmuPa, PMU1_MAP_SIZE, NULL, VidPwrPmuWrite, NULL);
  Cru = kshim_mmio_add("cru", g_CruPa, CRU_MAP_SIZE, NULL, VidPwrCruWrite, NULL);
  Iep2 = kshim_mmio_add("iep2", g_Iep2Pa, RKG_VID_WIN_IEP2_LEN, NULL, VidPwrIep2Write, NULL);
  for (I = 0u; I < (ULONG)(sizeof(k_pmuSeed) / sizeof(k_pmuSeed[0])); I++) {
    kshim_mmio_poke32(g_PmuPa + k_pmuSeed[I].Off, k_pmuSeed[I].Val);
  }
  for (I = 0u; I < (ULONG)(sizeof(k_cruSeed) / sizeof(k_cruSeed[0])); I++) {
    kshim_mmio_poke32(g_CruPa + k_cruSeed[I].Off, k_cruSeed[I].Val);
  }
  // 一组 INT_MASK 的起点：开发板实测的打开值（上电链末步的 `iep2-irq-mask-on iep2 0x81c <= 0x00000003`）；
  //   AUTO_GATING 同样取开发板实测的 0x80000003
  kshim_mmio_poke32(g_Iep2Pa + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON);
  kshim_mmio_poke32(g_Iep2Pa + VIDPWR_MMU_GRP + RKG_VID_MMU_AUTO_GATING, 0x80000003u);
  // 版本号：开发板实测的 0x20075708（IEP2 的窗口与它的 IOMMU 在同一窗口，通路核对要求 [31:28] 为 2）
  kshim_mmio_poke32(g_Iep2Pa + RKG_VID_IEP2_VERSION, 0x20075708u);

  Dev = KmdDevAdd();                                 // AddDevice 不碰硬件、不读注册表
  R->Dev = Dev;
  g_Dev = Dev;                                       // 模型的写回调据此读"IEP2 在运行"
  // 资源表的视频中断路数取开发板上二十七路齐全的值：上下电链的前置判定要求它（interrupts/design.md 的路数行）
  Dev->Vid->IrqResCount = (ULONG)RKG_VID_IRQ_RES_IEP2;
  Dev->Pmu = (volatile ULONG *)Pmu;
  Dev->Cru = (volatile ULONG *)Cru;
  Dev->Vid->Iep2 = Iep2;
  Dev->Vid->Iep2Len = RKG_VID_WIN_IEP2_LEN;
  Dev->Vid->Iep2Phys.QuadPart = (LONGLONG)VIDPWR_IEP2_PA;
  Dev->Vid->HaveIep2 = TRUE;
  // 空页目录：主机上不装 GPU 的分页子系统，这里直接给一张清零的表页与它的物理地址（RkgVidMmuDirDte 拿到的就是它）
  Dev->Vid->MmuDirCpu = g_PageDir;
  Dev->Vid->MmuDirPa = VIDPWR_DIR_PA;
  // rkjpegd 的窗口不登记：只有窗口门控那一例临时置上两项，其余用例不碰这个单元
  Dev->Vid->HaveJpegd = FALSE;
  Dev->Vid->Jpegd = NULL;
}

static VOID VidPwrRigDown(VIDPWR_RIG *R)
{
  PGPU_DEVICE Dev = R->Dev;

  // 表页不是驱动分配的：清掉两项，拆除设备时不会被当成表页缓存里的页还回去
  Dev->Vid->MmuDirCpu = NULL;
  Dev->Vid->MmuDirPa = 0ull;
  Dev->Pmu = NULL;
  Dev->Cru = NULL;
  Dev->Vid->Iep2 = NULL;
  Dev->Vid->Iep2Len = 0u;
  Dev->Vid->HaveIep2 = FALSE;
  Dev->Vid->Jpegd = NULL;
  Dev->Vid->HaveJpegd = FALSE;
  g_Dev = NULL;
  KmdDevRemove(Dev);
}

static NTSTATUS VidPwrProbe(PGPU_DEVICE Dev, ULONG Unit, ULONG Mode, rkgpu_esc_video_probe_out *Out)
{
  rkgpu_esc_video_probe_in In;

  In.unit = Unit;
  In.mode = Mode;
  return RkgVidProbe(Dev, &In, Out);
}

// From 起写过寄存器没有（读不算）：拒绝的用例靠它断言一笔都没写
static BOOLEAN VidPwrWroteFrom(ULONG From)
{
  ULONG I;

  for (I = From; I < kshim_mmio_trace_count(); I++) {
    if (kshim_mmio_trace_at(I)->Write != FALSE) {
      return TRUE;
    }
  }
  return FALSE;
}

// ---- 1. 模式 0：取两段、上电表、立即下电、放两段，全程不访问 IEP2 窗口 ------------------------------------------------
static VOID TestIep2ModeOff(VOID)
{
  KmdCaseBegin("iep2-probe-mode0-power-cycle");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  rkgpu_esc_video_probe_out Out;
  ULONG mark = KmdLogMark();
  NTSTATUS st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_IEP2, RKG_VID_PROBE_MODE_OFF, &Out);

  KCHECK(st == STATUS_SUCCESS && Out.Result == 0u && Out.FailStage == 0u && Out.Version == 9u,
    "probe unit 9 mode 0: status 0x%08lx, result 0x%08x stage %lu step %lu, version %lu",
    st, Out.Result, Out.FailStage, Out.FailStep, Out.Version);
  // GATE_CON(45) 的 0x00700070 是本单元三位门控的关闭值，上电表第 1 步与下电表各写一笔：本次用例的两笔都在，才说明
  //   下电表执行过。计数由模型的 CRU 写回调逐笔记，每次 VidPwrRigUp 清 0，因此不扫全程序共享的 MMIO 轨迹
  KCHECK(g_Gate45Writes == 2u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u &&
    Dev->Vid->VdpuRefs == 0u && Dev->Vid->VdpuLows == 0u &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State != RKG_VID_ST_BROKEN,
    "power cycle: GATE_CON(45) 0x00700070 written %lu time(s) (want 2: the up table and the down table), "
    "PMU 0x14C 0x%08x back to 0x0000FFF8 (PD_VDPU off), vdpu refs 0x%02lx lows 0x%02lx, state %lu",
    g_Gate45Writes, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR), Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows,
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State);
  KCHECK(KmdLogFind(mark, "probe unit 9 mode 0 start") != NULL,
    "the probe logs its entry line (found: %s)",
    (KmdLogFind(mark, "probe unit 9 mode 0 start") != NULL) ? "yes" : "no");
  KCHECK(KmdLogFind(mark, "probe unit 9 mode 0 result 00000000") != NULL,
    "the probe writes its result line (found: %s)",
    (KmdLogFind(mark, "probe unit 9 mode 0 result") != NULL) ? "yes" : "no");
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 2. 模式 2 的正常路径：软复位、打开一组分页、复位之后的读数、关闭分页都通过，随后下电并放低速段与公共段；日志
//         里探测各段的 I 行都在（跳过其中一段时这几项检查必有一项失败） --------------------------------------------
static VOID TestIep2ModeResetOk(VOID)
{
  KmdCaseBegin("iep2-mode2-normal-path");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  rkgpu_esc_video_probe_out Out;
  ULONG mark = KmdLogMark();
  NTSTATUS st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_IEP2, RKG_VID_PROBE_MODE_RESET, &Out);

  KCHECK(st == STATUS_SUCCESS && Out.Result == 0u && Out.FailStage == 0u && Out.Version == 9u,
    "probe unit 9 mode 2: status 0x%08lx, result 0x%08x stage %lu step %lu, version %lu",
    st, Out.Result, Out.FailStage, Out.FailStep, Out.Version);
  KCHECK(KmdLogFind(mark, "probe unit 9 mode 2 start") != NULL,
    "the probe logs its entry line");
  KCHECK(KmdLogFind(mark, "iep2 probe mode 2: access guard and path check passed") != NULL,
    "the probe logs the stage line after the path check");
  KCHECK(KmdLogFind(mark, "iep2 probe mode 2 readings:") != NULL,
    "the probe logs its mode 2 readings line (missing when the reading segment is skipped)");
  KCHECK(KmdLogFind(mark, "probe unit 9 mode 2 result 00000000") != NULL,
    "the probe writes its result line");
  KCHECK(g_Gate45Writes == 2u && Dev->Vid->VdpuRefs == 0u && Dev->Vid->VdpuLows == 0u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State != RKG_VID_ST_BROKEN,
    "still turned off after the normal path: GATE_CON(45) 0x00700070 written %lu time(s) (want 2), PMU 0x14C "
    "0x%08x (want 0x0000FFF8), vdpu refs 0x%02lx lows 0x%02lx, state %lu",
    g_Gate45Writes, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR), Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows,
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 3. 模式 2 正常路径末尾的关闭分页不生效：标失效、记分页阶段、照样下电并放两段 --------------------------------
static VOID TestIep2CloseFails(VOID)
{
  KmdCaseBegin("iep2-mode2-close-paging-fails");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  rkgpu_esc_video_probe_out Out;
  rkgpu_esc_video_probe_out Again;
  ULONG mark = KmdLogMark();
  ULONG trace;
  NTSTATUS st;

  g_Iep2OffStuck = TRUE;                             // 关闭分页的命令不生效
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_IEP2, RKG_VID_PROBE_MODE_RESET, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == (uint32_t)STATUS_IO_DEVICE_ERROR &&
    Out.FailStage == RKGPU_VID_PROBE_STAGE_IEP2_MMU && Out.FailStep == 2u,
    "probe unit 9 mode 2 with the paging close not taking effect: status 0x%08lx, result 0x%08x stage %lu step %lu "
    "(want 0x%08x stage %u step 2)", st, Out.Result, Out.FailStage, Out.FailStep,
    (uint32_t)STATUS_IO_DEVICE_ERROR, RKGPU_VID_PROBE_STAGE_IEP2_MMU);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State == RKG_VID_ST_BROKEN,
    "the iep2 unit is marked broken after the failed close (state %lu, want %u)",
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State, RKG_VID_ST_BROKEN);
  KCHECK(KmdLogFind(mark, "probe unit 9 mode 2 start") != NULL,
    "the probe logs its entry line");
  KCHECK(KmdLogFind(mark, "iep2 probe mode 2 readings:") != NULL,
    "the probe logs its mode 2 readings line before the close that fails");
  // 标失效之后照样下电：上电表第 1 步与下电表各写一笔 GATE_CON(45) 的 0x00700070，本次用例的两笔都在，才说明下电表
  //   执行过；两段引用都放回 0，PD_VDPU 断电
  KCHECK(g_Gate45Writes == 2u &&
    Dev->Vid->VdpuRefs == 0u && Dev->Vid->VdpuLows == 0u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u,
    "still turned off after the failure: GATE_CON(45) 0x00700070 written %lu time(s) (want 2: the up table and the "
    "down table), PMU 0x14C 0x%08x (want 0x0000FFF8), vdpu refs 0x%02lx lows 0x%02lx",
    g_Gate45Writes, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR), Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows);
  KCHECK(KmdLogFind(mark, "is marked broken until the device restarts") != NULL,
    "the failure writes its reason line (the broken marking)");
  // 失效之后不再上电：第二次探测按状态拒绝，一笔寄存器都不写
  trace = kshim_mmio_trace_count();
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_IEP2, RKG_VID_PROBE_MODE_RESET, &Again);
  KCHECK(st == STATUS_SUCCESS && Again.Result == (uint32_t)STATUS_INVALID_DEVICE_STATE && VidPwrWroteFrom(trace) == FALSE,
    "probe again while broken: status 0x%08lx, result 0x%08x (want 0x%08x), registers written after the refusal: %u",
    st, Again.Result, (uint32_t)STATUS_INVALID_DEVICE_STATE, (UINT)VidPwrWroteFrom(trace));
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 4. 关闭分页失败之后连 IEP2 的下电表也失败：出参保留分页阶段，PD_VDPU 仍上电 --------------------------------
static VOID TestIep2CloseAndDownFail(VOID)
{
  KmdCaseBegin("iep2-mode2-close-and-down-fail");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  rkgpu_esc_video_probe_out Out;
  NTSTATUS st;

  g_Iep2OffStuck = TRUE;
  g_Gate45DeadFrom = 2u;                             // 上电表第 1 步写同一笔，第 2 笔是下电表那一笔
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_IEP2, RKG_VID_PROBE_MODE_RESET, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == (uint32_t)STATUS_IO_DEVICE_ERROR &&
    Out.FailStage == RKGPU_VID_PROBE_STAGE_IEP2_MMU && Out.FailStep == 2u,
    "close fails and then the down table fails: status 0x%08lx, result 0x%08x stage %lu step %lu (want stage %u "
    "step 2, the paging stage is kept)", st, Out.Result, Out.FailStage, Out.FailStep,
    RKGPU_VID_PROBE_STAGE_IEP2_MMU);
  KCHECK(g_Gate45Writes == 2u && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State == RKG_VID_ST_BROKEN,
    "the second close write to GATE_CON(45) is the down table's (writes %lu, want 2), state %lu",
    g_Gate45Writes, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State);
  // 下电表失败之后不再放两段：PD_VDPU 留上电（开发板实测的同一现象：0x14C = 0x0000FBF8，bit10 = 0）
  KCHECK(VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FBF8u &&
    Dev->Vid->VdpuRefs != 0u && Dev->Vid->VdpuLows != 0u,
    "after the down table failed: PMU 0x14C 0x%08x (want 0x0000FBF8, PD_VDPU still on), vdpu refs 0x%02lx lows 0x%02lx "
    "are not released", VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR), Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 5. 下电链的次序：一组 INT_MASK ← 0 与 INT_EN ← 0 两笔都在"IEP2 在运行"为真时写，两笔都写成之后才清标志；
//         关闭分页的第一笔命令在标志清掉之后 ------------------------------------------------------------------
static VOID TestIep2DownMaskFirst(VOID)
{
  KmdCaseBegin("iep2-down-mask-and-enable-before-running");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  ULONG mark = KmdLogMark();

  RkgVidIep2ChainUp(Dev);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE &&
    VidPwrPeek(VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_MASK) == RKG_VID_IRQ_MASK_ON,
    "the power-on chain leaves the unit running with the paging interrupts open (running %u, INT_MASK 0x%08x)",
    (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running,
    VidPwrPeek(VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_MASK));
  // 只比较下电链自己的写：上电链的打开分页与屏蔽补写也写这两处寄存器
  kshim_mmio_trace_clear();
  g_Iep2Record = TRUE;
  RkgVidIep2ChainDown(Dev);
  KCHECK(g_Iep2MaskSeen != FALSE && g_Iep2RunAtMask != FALSE,
    "the first write of +0x81c happens while the unit is running (write seen %u, running %u)",
    (UINT)g_Iep2MaskSeen, (UINT)g_Iep2RunAtMask);
  KCHECK(g_Iep2EnSeen != FALSE && g_Iep2RunAtEn != FALSE,
    "the first write of 0x020 <- 0 happens while the unit is running (write seen %u, running %u)",
    (UINT)g_Iep2EnSeen, (UINT)g_Iep2RunAtEn);
  KCHECK(g_Iep2CloseSeen != FALSE && g_Iep2RunAtClose == FALSE,
    "the first command write of the paging close happens after the running flag is cleared (close seen %u, "
    "running %u)", (UINT)g_Iep2CloseSeen, (UINT)g_Iep2RunAtClose);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State != RKG_VID_ST_BROKEN &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount == 1u,
    "the chain ends with the unit off (running %u, state %lu, down count %lu)",
    (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State,
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount);
  // 次序：+0x81C ← 0 在 0x020 ← 0 之前，两者都在关闭分页的第一笔 COMMAND 写之前
  kshim_mmio_assert_order(VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_MASK, 0u,
                          VIDPWR_IEP2_PA + RKG_VID_IEP2_INT_EN_REG, 0u);
  kshim_mmio_assert_order(VIDPWR_IEP2_PA + RKG_VID_IEP2_INT_EN_REG, 0u,
                          VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_COMMAND, 0u);
  KCHECK(KmdLogFind(mark, "iep2 power-off chain done") != NULL,
    "the chain writes its completion line");
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 6. 下电链第 1 步的 INT_MASK 读回不符：标志保留到关闭分页之后，关闭分页的第一笔命令仍在标志为真时写 ----
static VOID TestIep2DownMaskFails(VOID)
{
  KmdCaseBegin("iep2-down-mask-readback-fails");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  ULONG mark = KmdLogMark();

  RkgVidIep2ChainUp(Dev);
  kshim_mmio_trace_clear();
  g_Iep2MaskDrop = TRUE;                             // 下一笔 INT_MASK 的写不落到数组：写后读回不符
  g_Iep2Record = TRUE;
  RkgVidIep2ChainDown(Dev);
  KCHECK(g_Iep2MaskDropped == 1u,
    "the model dropped exactly one INT_MASK write (dropped %lu)", g_Iep2MaskDropped);
  KCHECK(KmdLogFind(mark, "iep2 power-off chain step 1 (mask the paging interrupts) failed") != NULL,
    "the chain writes the reason line of the failed mask write");
  KCHECK(g_Iep2CloseSeen != FALSE && g_Iep2RunAtClose != FALSE,
    "the running flag is kept until the paging close (close seen %u, running %u)",
    (UINT)g_Iep2CloseSeen, (UINT)g_Iep2RunAtClose);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State != RKG_VID_ST_BROKEN,
    "the flag is cleared after the paging close succeeded (running %u, state %lu)",
    (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 7. INT_MASK 读回不符且关闭分页也不生效：标失效，标志保留（ISR 继续认领并清源） ----------------------------
static VOID TestIep2DownMaskAndCloseFail(VOID)
{
  KmdCaseBegin("iep2-down-mask-readback-and-close-fail");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  ULONG mark = KmdLogMark();

  RkgVidIep2ChainUp(Dev);
  g_Iep2MaskDrop = TRUE;
  g_Iep2OffStuck = TRUE;                             // 关闭分页的命令不生效
  g_Iep2Record = TRUE;
  RkgVidIep2ChainDown(Dev);
  KCHECK(KmdLogFind(mark, "iep2 power-off chain step 5 (close the paging group) failed") != NULL,
    "the chain writes the reason line of the failed paging close");
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State == RKG_VID_ST_BROKEN &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE,
    "the unit is marked broken and keeps running (state %lu, running %u)",
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running);
  KCHECK(g_Iep2RunAtClose != FALSE,
    "the running flag is still set when the paging close starts (running %u)", (UINT)g_Iep2RunAtClose);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 8. 下电链的收尾次序：两段引用放好之后才计下电次数并写完成行 ------------------------------------------------
// 开发板实测的三行（docs\video\platform\runtime-power\testing.md 的 IEP2 组件一行）按此先后，本用例逐行核对行号：
//   第一行是放低速段的完成行 `vdpu-low put done: unit 13, refs 0x2000 -> 0x00, table down ran`；
//   第二行是公共段的完成行 `video: vdpu power-off done`；第三行是本链的完成行 `iep2 power-off chain done`。
//   单元描述的 ChainDown 是运行时电源的调用入口，本用例经它下电
static VOID TestIep2DownDoneLast(VOID)
{
  KmdCaseBegin("iep2-down-chain-done-last");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2);
  ULONG mark;
  ULONG low;
  ULONG vdpu;
  ULONG done;
  BOOLEAN ok;

  RkgVidIep2ChainUp(Dev);
  mark = KmdLogMark();
  ok = (U != NULL && U->ChainDown != NULL) ? U->ChainDown(Dev) : FALSE;
  low = KmdLogLine(mark, "vdpu-low put done: unit 13");
  vdpu = KmdLogLine(mark, "video: vdpu power-off done");
  done = KmdLogLine(mark, "iep2 power-off chain done");
  KCHECK(ok == TRUE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount == 1u &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State != RKG_VID_ST_BROKEN,
    "the node down reports the unit off and counts one power-off (chain down %u, down count %lu, state %lu)",
    (UINT)ok, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State);
  KCHECK(low != KMD_LOG_NOT_FOUND && vdpu != KMD_LOG_NOT_FOUND && done != KMD_LOG_NOT_FOUND &&
    low < vdpu && vdpu < done,
    "the three lines come in the order low put %lu, common segment %lu, completion %lu (want low < common < completion)",
    low, vdpu, done);
  KCHECK(Dev->Vid->VdpuRefs == 0u && Dev->Vid->VdpuLows == 0u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u,
    "both references are released and PD_VDPU is off: vdpu refs 0x%02lx lows 0x%02lx, PMU 0x14C 0x%08x (want 0x0000FFF8)",
    Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 9. 低速段放失败：不计下电次数、不写完成行、公共段不放、单元标失效，包装返回 FALSE --------------------------
// 模型的 CRU 写回调丢掉这一笔（GATE_CON(44) 的 0x00220022）：低速段下电表的读回不符，掩码仍记在本单元名下，
//   RkgVidVdpuLowPut 返回 _FAILED。下电链写一行 E、标失效并返回，公共段的引用留着（父时钟的状态不明）
static VOID TestIep2DownLowPutFails(VOID)
{
  KmdCaseBegin("iep2-down-low-put-fails");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2);
  ULONG mark;
  BOOLEAN ok;

  RkgVidIep2ChainUp(Dev);
  mark = KmdLogMark();
  g_LowOffDrop = TRUE;                               // 下一笔低速段下电表的写不生效
  ok = (U != NULL && U->ChainDown != NULL) ? U->ChainDown(Dev) : TRUE;
  KCHECK(g_LowOffDropped == 1u,
    "the model dropped exactly one low-speed down-table write (dropped %lu)", g_LowOffDropped);
  KCHECK(ok == FALSE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State == RKG_VID_ST_BROKEN &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount == 0u,
    "the chain reports the failure and does not count a power-off (chain down %u, state %lu, down count %lu)",
    (UINT)ok, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount);
  KCHECK(KmdLogFind(mark, "iep2 power-off chain step 9 (release the low-speed segment) failed") != NULL &&
    KmdLogFind(mark, "iep2 power-off chain done") == NULL,
    "the chain writes the reason line of step 9 and no completion line");
  KCHECK(Dev->Vid->VdpuLows == RKG_VID_VDPU_LOW_BIT(RKG_VID_UNIT_IEP2) &&
    Dev->Vid->VdpuRefs == RKG_VID_VDPU_REF(RKG_VID_UNIT_IEP2) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FBF8u,
    "the low-speed bit stays under this unit and the common segment is kept: vdpu lows 0x%02lx refs 0x%02lx, "
    "PMU 0x14C 0x%08x (want 0x0000FBF8, PD_VDPU still on)",
    Dev->Vid->VdpuLows, Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 10. 公共段放失败：PMU 的空闲握手等不到位，同样不计、不写完成行并标失效 -------------------------------------
// 模型不把 PD_VDPU 空闲请求的 bit8 推进到 ACK：公共段下电表第 5 步轮询超时。RkgVidVdpuPut 已清掉引用位并写了自己
//   的 E 行，下电链补写一行 E，引用位已清而域仍上电（开发板实测的同一现象：0x14C 的 bit10 仍为 0）
static VOID TestIep2DownCommonPutFails(VOID)
{
  KmdCaseBegin("iep2-down-common-put-fails");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2);
  ULONG mark;
  BOOLEAN ok;

  RkgVidIep2ChainUp(Dev);
  mark = KmdLogMark();
  g_PmuAckDrop = TRUE;                               // 公共段下电表的空闲握手等不到位
  ok = (U != NULL && U->ChainDown != NULL) ? U->ChainDown(Dev) : TRUE;
  KCHECK(ok == FALSE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State == RKG_VID_ST_BROKEN &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount == 0u,
    "the chain reports the failure and does not count a power-off (chain down %u, state %lu, down count %lu)",
    (UINT)ok, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount);
  KCHECK(KmdLogFind(mark, "video: vdpu power-off failed") != NULL &&
    KmdLogFind(mark, "iep2 power-off chain step 10 (release the common segment) failed") != NULL &&
    KmdLogFind(mark, "iep2 power-off chain done") == NULL,
    "the common-segment put writes its own reason line, the chain writes the reason line of step 10 and no "
    "completion line");
  KCHECK(Dev->Vid->VdpuRefs == 0u && Dev->Vid->VdpuLows == 0u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FBF8u,
    "the reference bit is cleared while the domain may still be powered: vdpu refs 0x%02lx lows 0x%02lx, "
    "PMU 0x14C 0x%08x (want 0x0000FBF8)",
    Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 11. rkjpegd 的窗口门控：不在运行、HaveJpegd 为 0 或窗口为空时回 NULL ---------------------------------------
// 启动作业的第一道判定读引擎描述的 Window：回 NULL 时一笔寄存器都不写。与 IEP2 的窗口回调同一口径
static VOID TestJpgdWindowGate(VOID)
{
  KmdCaseBegin("jpgd-window-gate");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  volatile UCHAR *Win = (volatile UCHAR *)g_JpgdWin;

  Dev->Vid->Jpegd = Win;                              // 只比较指针，不解引用
  Dev->Vid->HaveJpegd = TRUE;
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_JPEGD, FALSE);
  KCHECK(RkgVidJpgdWindow(Dev) == NULL,
    "the window is refused while the unit is not running (window %p)", RkgVidJpgdWindow(Dev));
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_JPEGD, TRUE);
  Dev->Vid->HaveJpegd = FALSE;
  KCHECK(RkgVidJpgdWindow(Dev) == NULL,
    "the window is refused while HaveJpegd is 0 (window %p)", RkgVidJpgdWindow(Dev));
  Dev->Vid->HaveJpegd = TRUE;
  Dev->Vid->Jpegd = NULL;
  KCHECK(RkgVidJpgdWindow(Dev) == NULL,
    "the window is refused while the mapping is empty (window %p)", RkgVidJpgdWindow(Dev));
  Dev->Vid->Jpegd = Win;
  KCHECK(RkgVidJpgdWindow(Dev) == Win,
    "the registered window is handed out when the unit runs and the mapping is there (window %p, want %p)",
    RkgVidJpgdWindow(Dev), Win);
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_JPEGD, FALSE);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 12. 按需上电中途失败只隔离这个单元 ------------------------------------------------------------------------------
// 上电链由运行时电源的工作项按单元调用（RkgVidRtpmNodeUp → 单元描述的 ChainUp）。IEP2 的上电表第 1 步是打开门控
//   （GATE_CON(45) ← 0x00700070，开发板实测的同一笔，见第 4 例的用例说明）；模型的 g_Gate45DeadFrom 让这一笔从第 N 次
//   同值写起不生效，于是链停在表里的那一步。判据要的三件事：
//   1. 这个单元的结论写成功败的那一笔：Step = power-on chain、链的第几步、期望值与读数（Escape 0xE11 与
//      `gpudiag video units` 读的就是这几个字段）；
//   2. 别的单元不受影响：另一个已经上电的单元（vdec0）的结论、在运行标志与失效状态一个都没动，节点表也不变；
//   3. 组件记一次失败、节点的上电不算完成（ToF0 不加）。
// 输入取值：IEP2 的窗口与 PMU、CRU 的初值同本文件其余用例（开发板实测）；vdec0 的结论取开发板实测的 hwid 0x53813f05
//   （klog-boot 第 366 行）与 214 ms 的上电链用时（普查 2.1 节）；g_Gate45DeadFrom = 1 是设想值（开发板没有这一笔的失败
//   读数，模型只按表里的写序判成败）。
static VOID TestOnDemandChainFailIsolates(VOID)
{
  KmdCaseBegin("vidpwr on-demand chain failure isolates one unit");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  ULONG K;
  ULONG I;
  ULONG mark;
  const char *line0;
  char vdec0Line[RKG_VID_UNIT_LINE_CHARS];

  // 已上电的邻居：单元 0（vdec0）的结论按开发板实测先写一行就绪（这时它不在运行——本装置不装 vdec0 的窗口与 PMU，
  //   真的上电链跑不起来；判的是结论与隔离，不是 vdec0 的寄存器）
  RkgVidUnitReadyLog(Dev, RKG_VID_UNIT_VDEC0, TRUE, 214u, 0x53813f05u, 0u, NULL, 0u, 0u, 0u);
  RtlStringCchCopyA(vdec0Line, ARRAYSIZE(vdec0Line), Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Line);

  // 只有 IEP2 的开关要求上电：节点表因此只有一个视频节点，它的主引擎是 IEP2，组件表按同一个纯函数建
  for (I = 0u; I < (ULONG)RKG_VID_UNIT_COUNT; I++) {
    Dev->Vid->Unit[I].Enable = 0u;
  }
  Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidNodesSet(Dev);
  RkgVidRtpmOnDemandArm(Dev);
  RkgLockRelease(&Dev->CtlLock);
  KCHECK(RkgVidNodes(Dev) == 2u &&
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Have == 1 && strcmp(Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Line, vdec0Line) == 0,
    "the node table holds one video node for the iep2 unit and the on-demand start leaves the vdec0 conclusion "
    "alone: %lu node(s) (want 2: node 0 and the video node), vdec0 conclusion %ld and %s",
    RkgVidNodes(Dev), Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Have,
    (strcmp(Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Line, vdec0Line) == 0) ? "unchanged" : "rewritten");

  // 找 IEP2 的组件：主引擎是 RKG_VID_ENGINE_IEP2 的那个视频节点
  K = MAXULONG;
  for (I = 1u; I < Dev->RtpmHub.Tab.Count; I++) {
    uint32_t E = RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), (uint32_t)Dev->RtpmHub.Tab.Comp[I].Node);

    if (E == (uint32_t)RKG_VID_ENGINE_IEP2) {
      K = I;
      break;
    }
  }
  KCHECK(K != MAXULONG && K < (ULONG)RKG_VID_RTPM_COMP_MAX,
    "the component table has an iep2 component: index %lu of %lu (want one below %u)",
    K, Dev->RtpmHub.Tab.Count, (ULONG)RKG_VID_RTPM_COMP_MAX);
  if (K == MAXULONG || K >= (ULONG)RKG_VID_RTPM_COMP_MAX) {
    VidPwrRigDown(&R);
    KmdCaseEnd();
    return;
  }
  uint32_t tof0 = Dev->RtpmHub.Tab.Comp[K].ToF0;

  mark = KmdLogMark();
  g_Gate45DeadFrom = 1u;                             // 上电表第 1 步（开门控）这一笔不生效
  RkgLockAcquire(&Dev->CtlLock);
  BOOLEAN ok = RkgVidRtpmNodeUp(Dev, K);
  RkgLockRelease(&Dev->CtlLock);

  RKG_VID_UNIT_READY *U = &Dev->Vid->Ready[RKG_VID_UNIT_IEP2];
  RKG_VID_UNIT_ST    *S = &Dev->Vid->Unit[RKG_VID_UNIT_IEP2];
  KCHECK(ok == FALSE && S->Running == FALSE && S->State == RKG_VID_ST_BROKEN &&
    Dev->RtpmHub.Tab.Comp[K].Fail == 1 && Dev->RtpmHub.Tab.Comp[K].ToF0 == tof0,
    "the failed chain is rolled back and only counted for this unit: node up %u, running %u, state %lu (want "
    "broken %u), Fail %u (want 1), ToF0 %u (want %u)", (UINT)ok, (UINT)S->Running, S->State,
    (ULONG)RKG_VID_ST_BROKEN, Dev->RtpmHub.Tab.Comp[K].Fail, Dev->RtpmHub.Tab.Comp[K].ToF0, tof0);
  KCHECK(U->Have == 1 && U->Ready == 0 && U->Powered == 0 && U->Step == (LONG)RKG_VID_UNIT_STEP_CHAIN &&
    U->ChainStep == 1 && U->LastValue != U->LastRead,
    "the conclusion of the failed unit names the chain, the step and the readings of that write: have %ld ready "
    "%ld powered %ld step %ld (want %u), chain step %ld (want 1), expect 0x%08lx read 0x%08lx (want two different "
    "values: the read-back check of that write failed)", U->Have, U->Ready, U->Powered, U->Step,
    (UINT)RKG_VID_UNIT_STEP_CHAIN, U->ChainStep, (ULONG)U->LastValue, (ULONG)U->LastRead);
  line0 = KmdLogFind(mark, "video unit 13: not ready: power-on chain");
  KCHECK(line0 != NULL || U->Line[0] != 0,
    "the conclusion line is recorded and written once: %s", (line0 != NULL) ? line0 : U->Line);

  // 隔离：别的单元与节点表都没动
  KCHECK(Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Have == 1 && Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Ready == 1 &&
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Powered == 1 &&
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].ElapsedMs == 214 &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].State != RKG_VID_ST_BROKEN &&
    strcmp(Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Line, vdec0Line) == 0 && RkgVidNodes(Dev) == 2u,
    "the other unit is left alone: vdec0 conclusion have %ld ready %ld powered %ld elapsed %ld ms (want "
    "1/1/1/214), its state %lu (want not broken), its line %s, %lu node(s) (want 2)",
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Have, Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Ready,
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Powered, Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].ElapsedMs,
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].State,
    (strcmp(Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Line, vdec0Line) == 0) ? "unchanged" : "rewritten", RkgVidNodes(Dev));
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 13. 跨单元乱序上电与共享域下电引用计数：开发板实测序列（RGA0、IEP2 先上电后 vdec0 上电，pmu 0x14c = 0x0000f3f8）----
// 复现开发板实测（VID-ENG-JOB:next-done 的 vaux-klog.txt）：按需上电下 RGA0 与 IEP2 先上电，随后 vdec0 上电。
//   RGA0 持 PD_VDPU 与 PD_RGA30，IEP2 复用 PD_VDPU 并取 vdpu-low（refs 0x00 -> 0x2000），此时 PMU 0x14C 读数是
//   开发板实测的 0x0000F3F8（PD_VDPU bit10 与 PD_RGA30 bit11 为 0、PD_RKVDEC0 bit8 为 1）。旧的五域判定在这里拒绝
//   vdec0；改后 vdec0 核共享父域 PD_VDPU 已上电、走 vdec0 段表只切 PD_RKVDEC0，不重复切 PD_VDPU、不动 RGA0 与
//   IEP2 的时钟；下电反序或任意次序都按 VdpuRefs / VdpuLows 引用计数只在最后一个使用者退出时才断共享域。
static ULONG64 g_Rga0Pa;
static ULONG64 g_Vdec0Pa;
static ULONG64 g_JpegePa;
static BOOLEAN g_JpegeOffStuck;
static DRIVER_OBJECT g_VidPwrDrv;

static VOID VidPwrMmuCmdAtEx(ULONG64 GrpPa, ULONG Cmd, BOOLEAN OffStuck)
{
  ULONG64 Status = GrpPa + RKG_VID_MMU_STATUS;
  ULONG   V = VidPwrPeek(Status);

  switch (Cmd & 0x7u) {
  case RKG_VID_MMU_CMD_ON:
    V |= RKG_VID_MMU_ST_PAGING;
    break;
  case RKG_VID_MMU_CMD_OFF:
    if (OffStuck == FALSE) {
      V &= ~RKG_VID_MMU_ST_PAGING;
    }
    break;
  case RKG_VID_MMU_CMD_STALL:
    V |= RKG_VID_MMU_ST_STALL;
    break;
  case RKG_VID_MMU_CMD_UNSTALL:
    V &= ~RKG_VID_MMU_ST_STALL;
    break;
  case RKG_VID_MMU_CMD_FLT_DONE:
    V &= ~RKG_VID_MMU_ST_FAULT;
    break;
  case RKG_VID_MMU_CMD_FORCE_RST:
    kshim_mmio_poke32(GrpPa + RKG_VID_MMU_DTE_ADDR, 0u);
    kshim_mmio_poke32(GrpPa + RKG_VID_MMU_INT_MASK, 0u);
    kshim_mmio_poke32(GrpPa + RKG_VID_MMU_AUTO_GATING, 0u);
    V = 0u;
    break;
  default:
    break;
  }
  kshim_mmio_poke32(Status, V);
}

static VOID VidPwrMmuCmdAt(ULONG64 GrpPa, ULONG Cmd)
{
  VidPwrMmuCmdAtEx(GrpPa, Cmd, FALSE);
}

static BOOLEAN VidPwrJpegeWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - g_JpegePa);
  ULONG Core = Off / 0x4000u;
  ULONG Reg = Off % 0x4000u;
  ULONG Val = (ULONG)Value;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "jpege: a %lu-byte access at 0x%04x", (ULONG)Width, Off);
  }
  if (Core < RKG_VID_JPEGE_CORES) {
    ULONG64 CorePa = g_JpegePa + (ULONG64)Core * 0x4000ull;

    if (Reg == RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_DTE_ADDR) {
      kshim_mmio_poke32(Pa, Val & RKG_VID_MMU_DTE_RD_MASK);
      return FALSE;
    }
    if (Reg == RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_COMMAND) {
      VidPwrMmuCmdAtEx(CorePa + RKG_VID_JPEGE_MMU_BASE, Val, g_JpegeOffStuck);
      return FALSE;
    }
  }
  kshim_mmio_poke32(Pa, Val);
  return FALSE;
}

static BOOLEAN VidPwrRga0Write(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - g_Rga0Pa);
  ULONG Val = (ULONG)Value;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "rga0: a %lu-byte access at 0x%03x", (ULONG)Width, Off);
  }
  if (Off == RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_DTE_ADDR) {
    kshim_mmio_poke32(Pa, Val & RKG_VID_MMU_DTE_RD_MASK);
    return FALSE;
  }
  if (Off == RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_COMMAND) {
    VidPwrMmuCmdAt(g_Rga0Pa + RKG_VID_RGA3_MMU_BASE, Val);
    return FALSE;
  }
  kshim_mmio_poke32(Pa, Val);
  return FALSE;
}

static BOOLEAN VidPwrVdec0Write(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - g_Vdec0Pa);
  ULONG Val = (ULONG)Value;
  ULONG G;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "vdec0: a %lu-byte access at 0x%03x", (ULONG)Width, Off);
  }
  if (g_Vdec0WrStallUs != 0u) {
    KeStallExecutionProcessor(g_Vdec0WrStallUs);
  }
  if (Off == RKG_VID_VDEC0_SOFT) {
    kshim_mmio_poke32(Pa, Val);
    if ((Val & RKG_VID_VDEC0_SOFT_EN) != 0u && g_Vdec0SoftNoReady == FALSE) {
      kshim_mmio_poke32(g_Vdec0Pa + RKG_VID_VDEC0_RSTS,
                        VidPwrPeek(g_Vdec0Pa + RKG_VID_VDEC0_RSTS) | RKG_VID_VDEC0_SOFT_RDY);
    }
    return FALSE;
  }
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    ULONG Base = RkgVidMmuBase[G];

    if (Off == Base + RKG_VID_MMU_DTE_ADDR) {
      kshim_mmio_poke32(Pa, Val & RKG_VID_MMU_DTE_RD_MASK);
      return FALSE;
    }
    if (Off == Base + RKG_VID_MMU_COMMAND) {
      VidPwrMmuCmdAt(g_Vdec0Pa + Base, Val);
      return FALSE;
    }
  }
  kshim_mmio_poke32(Pa, Val);
  return FALSE;
}

static VOID TestOutOfOrderRgaIepThenVdec0(VOID)
{
  KmdCaseBegin("vidpwr out-of-order rga0 + iep2 then vdec0 (board 0x0000f3f8)");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  const RKG_VID_UNIT_DESC *URga0 = RkgVidUnitDescOf(RKG_VID_UNIT_RGA3_0);
  const RKG_VID_UNIT_DESC *UIep2 = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2);
  const RKG_VID_UNIT_DESC *UVdec0 = RkgVidUnitDescOf(RKG_VID_UNIT_VDEC0);
  volatile UCHAR *Rga0;
  volatile UCHAR *Vdec0;
  BOOLEAN ok;

  // 登记 RGA0 与 vdec0 的窗口模型（版本号与产品号取开发板实测值：RGA0 0x30076831、vdec0 0x53813f05）
  g_Rga0Pa = RKG_VID_WIN_RGA30_PHYS;
  g_Vdec0Pa = RKG_VID_WIN_VDEC0_PHYS;
  Rga0 = kshim_mmio_add("rga0", g_Rga0Pa, RKG_VID_WIN_RGA30_LEN, NULL, VidPwrRga0Write, NULL);
  Vdec0 = kshim_mmio_add("vdec0", g_Vdec0Pa, RKG_VID_WIN_VDEC0_LEN, NULL, VidPwrVdec0Write, NULL);
  kshim_mmio_poke32(g_Rga0Pa + RKG_VID_RGA3_VERSION, 0x30076831u);
  kshim_mmio_poke32(g_Vdec0Pa + RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID], 0x53813F05u);
  Dev->Vid->Rga30 = Rga0;
  Dev->Vid->Rga30Len = RKG_VID_WIN_RGA30_LEN;
  Dev->Vid->Rga30Phys.QuadPart = (LONGLONG)g_Rga0Pa;
  Dev->Vid->HaveRga30 = TRUE;
  Dev->Vid->Vdec0 = Vdec0;
  Dev->Vid->Vdec0Len = RKG_VID_WIN_VDEC0_LEN;
  Dev->Vid->Vdec0Phys.QuadPart = (LONGLONG)g_Vdec0Pa;
  Dev->Vid->HaveWindow = TRUE;
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Enable = 1u;
  Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Enable = 1u;
  Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;

  RkgLockAcquire(&Dev->CtlLock);

  // 1) RGA0 先上电：取得 PD_VDPU（VdpuRefs 0x0000 -> 0x0800）并打开 PD_RGA30，PMU 0x14C = 0x0000F3F8（开发板实测）
  ok = URga0->ChainUp(Dev);
  KCHECK(ok != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Running != FALSE &&
    Dev->Vid->VdpuRefs == RKG_VID_VDPU_REF(RKG_VID_UNIT_RGA3_0) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000F3F8u,
    "step 1 rga0 up: ok %u, refs 0x%04lx (want 0x%04x), pmu 0x14c 0x%08lx (want 0x0000f3f8)",
    (UINT)ok, Dev->Vid->VdpuRefs, (UINT)RKG_VID_VDPU_REF(RKG_VID_UNIT_RGA3_0),
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  // 2) IEP2 接着上电：复用 PD_VDPU（VdpuRefs -> 0x2800），取低速段（VdpuLows 0x0000 -> 0x2000），PMU 0x14C 仍是 0x0000F3F8
  ok = UIep2->ChainUp(Dev);
  KCHECK(ok != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE &&
    Dev->Vid->VdpuRefs == (RKG_VID_VDPU_REF(RKG_VID_UNIT_RGA3_0) | RKG_VID_VDPU_REF(RKG_VID_UNIT_IEP2)) &&
    Dev->Vid->VdpuLows == RKG_VID_VDPU_LOW_BIT(RKG_VID_UNIT_IEP2) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000F3F8u,
    "step 2 iep2 up: ok %u, refs 0x%04lx lows 0x%04lx, pmu 0x14c 0x%08lx (want 0x0000f3f8)",
    (UINT)ok, Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  // 3) 趁 RGA0 与 IEP2 都在电上（pmu 0x14c = 0x0000f3f8），vdec0 上电：复用 PD_VDPU、只切 PD_RKVDEC0（0x14C -> 0x0000F2F8）
  //    且 RGA0（GATE_CON(45) bit10..12）与 IEP2（GATE_CON(44) bit1,5 与 GATE_CON(45) bit4..6）门控全保持打开（为 0），
  //    并写明走复用段表与当前 VdpuRefs（0x2800）
  ULONG segMark = KmdLogMark();
  ok = UVdec0->ChainUp(Dev);
  KCHECK(ok != FALSE && RkgVidIsRunning(Dev) != FALSE &&
    Dev->Vid->VdpuRefs == (RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC0) | RKG_VID_VDPU_REF(RKG_VID_UNIT_RGA3_0) |
                          RKG_VID_VDPU_REF(RKG_VID_UNIT_IEP2)) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000F2F8u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44) & 0x00000027u) == 0u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE45) & 0x00001C70u) == 0u &&
    KmdLogFind(segMark, "video: vdec0 power-on: common segment held (refs 0x2800), segment table") != NULL,
    "step 3 vdec0 up while rga0+iep2 on: ok %u, running %u, refs 0x%04lx, pmu 0x14c 0x%08lx (want 0x0000f2f8), "
    "gate44 0x%08lx gate45 0x%08lx, seg log %u", (UINT)ok, (UINT)RkgVidIsRunning(Dev), Dev->Vid->VdpuRefs,
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR), VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44),
    VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE45),
    (UINT)(KmdLogFind(segMark, "video: vdec0 power-on: common segment held (refs 0x2800), segment table") != NULL));

  // 4) 乱序下电：vdec0 先下电，只断 PD_RKVDEC0，不动 PD_VDPU、RGA0 与 IEP2（pmu 0x14c 回到 0x0000f3f8）
  ok = UVdec0->ChainDown(Dev);
  KCHECK(ok != FALSE && RkgVidIsRunning(Dev) == FALSE &&
    Dev->Vid->VdpuRefs == (RKG_VID_VDPU_REF(RKG_VID_UNIT_RGA3_0) | RKG_VID_VDPU_REF(RKG_VID_UNIT_IEP2)) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000F3F8u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44) & 0x00000027u) == 0u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE45) & 0x00001C70u) == 0u,
    "step 4 vdec0 down first: ok %u, refs 0x%04lx, pmu 0x14c 0x%08lx (want 0x0000f3f8: PD_VDPU & PD_RGA30 stay on)",
    (UINT)ok, Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  // 5) 再次上电 vdec0（验证重复复用公共段），然后依次下电 RGA0 -> IEP2 -> vdec0（vdec0 最后退出时才断 PD_VDPU）
  ok = UVdec0->ChainUp(Dev);
  KCHECK(ok != FALSE && RkgVidIsRunning(Dev) != FALSE && VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000F2F8u,
    "step 5 vdec0 second power-on while rga0+iep2 still on: ok %u, pmu 0x14c 0x%08lx (want 0x0000f2f8)",
    (UINT)ok, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  ok = URga0->ChainDown(Dev);
  KCHECK(ok != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Running == FALSE &&
    Dev->Vid->VdpuRefs == (RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC0) | RKG_VID_VDPU_REF(RKG_VID_UNIT_IEP2)) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FAF8u,
    "step 6 rga0 down: ok %u, refs 0x%04lx, pmu 0x14c 0x%08lx (want 0x0000faf8: PD_RGA30 off, PD_VDPU & PD_RKVDEC0 on)",
    (UINT)ok, Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  ok = UIep2->ChainDown(Dev);
  KCHECK(ok != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE &&
    Dev->Vid->VdpuLows == 0u && Dev->Vid->VdpuRefs == RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC0) &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44) & 0x00000022u) == 0x00000022u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44) & 0x00000005u) == 0u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FAF8u,
    "step 7 iep2 down: ok %u, lows 0x%04lx refs 0x%04lx, gate44 0x%08lx, pmu 0x14c 0x%08lx (want 0x0000faf8)",
    (UINT)ok, Dev->Vid->VdpuLows, Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44),
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  ok = UVdec0->ChainDown(Dev);
  KCHECK(ok != FALSE && RkgVidIsRunning(Dev) == FALSE && Dev->Vid->VdpuRefs == 0u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u,
    "step 8 vdec0 down last: ok %u, refs 0x%04lx (want 0), pmu 0x14c 0x%08lx (want 0x0000fff8: PD_VDPU & PD_RKVDEC0 off)",
    (UINT)ok, Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  RkgLockRelease(&Dev->CtlLock);

  Dev->Vid->Rga30 = NULL;
  Dev->Vid->Rga30Len = 0u;
  Dev->Vid->HaveRga30 = FALSE;
  Dev->Vid->Vdec0 = NULL;
  Dev->Vid->Vdec0Len = 0u;
  Dev->Vid->HaveWindow = FALSE;
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 14. 乱序上电另一种顺序：IEP2 先、vdec0 后，以及 vdec0 先（原表）-> IEP2 后 -> vdec0 先下（段表） ----------------
static VOID TestOutOfOrderIep2AndVdec0(VOID)
{
  KmdCaseBegin("vidpwr out-of-order iep2 first then vdec0, and vdec0 first then iep2");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  const RKG_VID_UNIT_DESC *UIep2 = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2);
  const RKG_VID_UNIT_DESC *UVdec0 = RkgVidUnitDescOf(RKG_VID_UNIT_VDEC0);
  volatile UCHAR *Vdec0;
  BOOLEAN ok;
  ULONG mark;

  g_Vdec0Pa = RKG_VID_WIN_VDEC0_PHYS;
  Vdec0 = kshim_mmio_add("vdec0", g_Vdec0Pa, RKG_VID_WIN_VDEC0_LEN, NULL, VidPwrVdec0Write, NULL);
  kshim_mmio_poke32(g_Vdec0Pa + RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID], 0x53813F05u);
  Dev->Vid->Vdec0 = Vdec0;
  Dev->Vid->Vdec0Len = RKG_VID_WIN_VDEC0_LEN;
  Dev->Vid->Vdec0Phys.QuadPart = (LONGLONG)g_Vdec0Pa;
  Dev->Vid->HaveWindow = TRUE;
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Enable = 1u;
  Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;

  RkgLockAcquire(&Dev->CtlLock);

  // A) IEP2 先上电（无 RGA0），取 PD_VDPU 与低速段；再上 vdec0（必须走复用段表，refs 0x2000）
  ok = UIep2->ChainUp(Dev);
  KCHECK(ok != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE &&
    Dev->Vid->VdpuRefs == RKG_VID_VDPU_REF(RKG_VID_UNIT_IEP2) &&
    Dev->Vid->VdpuLows == RKG_VID_VDPU_LOW_BIT(RKG_VID_UNIT_IEP2) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FBF8u,
    "phase A step 1 iep2 up: ok %u, refs 0x%04lx lows 0x%04lx, pmu 0x14c 0x%08lx (want 0x0000fbf8)",
    (UINT)ok, Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  mark = KmdLogMark();
  ok = UVdec0->ChainUp(Dev);
  KCHECK(ok != FALSE && RkgVidIsRunning(Dev) != FALSE &&
    Dev->Vid->VdpuRefs == (RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC0) | RKG_VID_VDPU_REF(RKG_VID_UNIT_IEP2)) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FAF8u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44) & 0x00000027u) == 0u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE45) & 0x00000070u) == 0u &&
    KmdLogFind(mark, "video: vdec0 power-on: common segment held (refs 0x2000), segment table") != NULL,
    "phase A step 2 vdec0 up after iep2: ok %u, refs 0x%04lx, pmu 0x14c 0x%08lx (want 0x0000faf8), seg log %u",
    (UINT)ok, Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR),
    (UINT)(KmdLogFind(mark, "video: vdec0 power-on: common segment held (refs 0x2000), segment table") != NULL));

  // IEP2 先下电：低速段收回，PD_VDPU 与 PD_RKVDEC0 仍上电
  ok = UIep2->ChainDown(Dev);
  KCHECK(ok != FALSE && Dev->Vid->VdpuLows == 0u && Dev->Vid->VdpuRefs == RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC0) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FAF8u,
    "phase A step 3 iep2 down: ok %u, lows 0x%04lx refs 0x%04lx, pmu 0x14c 0x%08lx (want 0x0000faf8)",
    (UINT)ok, Dev->Vid->VdpuLows, Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  ok = UVdec0->ChainDown(Dev);
  KCHECK(ok != FALSE && Dev->Vid->VdpuRefs == 0u && VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u,
    "phase A step 4 vdec0 down last: ok %u, refs 0x%04lx, pmu 0x14c 0x%08lx (want 0x0000fff8)",
    (UINT)ok, Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  // B) vdec0 先上电（首用原表，refs 0x0000）-> IEP2 后取（不重跑公共段表）-> vdec0 先下（段表，PD_VDPU 保持上电）-> IEP2 最后下
  mark = KmdLogMark();
  ok = UVdec0->ChainUp(Dev);
  KCHECK(ok != FALSE && RkgVidIsRunning(Dev) != FALSE &&
    Dev->Vid->VdpuRefs == RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC0) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FAF8u &&
    KmdLogFind(mark, "video: vdec0 power-on: first user (refs 0x0000), full table") != NULL,
    "phase B step 1 vdec0 first user: ok %u, refs 0x%04lx, pmu 0x14c 0x%08lx (want 0x0000faf8), full log %u",
    (UINT)ok, Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR),
    (UINT)(KmdLogFind(mark, "video: vdec0 power-on: first user (refs 0x0000), full table") != NULL));

  mark = KmdLogMark();
  ok = UIep2->ChainUp(Dev);
  KCHECK(ok != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE &&
    Dev->Vid->VdpuRefs == (RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC0) | RKG_VID_VDPU_REF(RKG_VID_UNIT_IEP2)) &&
    Dev->Vid->VdpuLows == RKG_VID_VDPU_LOW_BIT(RKG_VID_UNIT_IEP2) &&
    KmdLogFind(mark, "vdpu power-on done") == NULL,
    "phase B step 2 iep2 reuses vdpu without re-running vdpu power-on: ok %u, refs 0x%04lx lows 0x%04lx",
    (UINT)ok, Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows);

  ok = UVdec0->ChainDown(Dev);
  KCHECK(ok != FALSE && RkgVidIsRunning(Dev) == FALSE &&
    Dev->Vid->VdpuRefs == RKG_VID_VDPU_REF(RKG_VID_UNIT_IEP2) &&
    Dev->Vid->VdpuLows == RKG_VID_VDPU_LOW_BIT(RKG_VID_UNIT_IEP2) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FBF8u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44) & 0x00000027u) == 0u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE45) & 0x00000070u) == 0u,
    "phase B step 3 vdec0 down first keeps PD_VDPU and iep2 clocks: ok %u, refs 0x%04lx, pmu 0x14c 0x%08lx (want 0x0000fbf8)",
    (UINT)ok, Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  ok = UIep2->ChainDown(Dev);
  KCHECK(ok != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE &&
    Dev->Vid->VdpuLows == 0u && Dev->Vid->VdpuRefs == 0u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u,
    "phase B step 4 iep2 down last powers off PD_VDPU: ok %u, lows 0x%04lx refs 0x%04lx, pmu 0x14c 0x%08lx (want 0x0000fff8)",
    (UINT)ok, Dev->Vid->VdpuLows, Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  RkgLockRelease(&Dev->CtlLock);

  Dev->Vid->Vdec0 = NULL;
  Dev->Vid->Vdec0Len = 0u;
  Dev->Vid->HaveWindow = FALSE;
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 15. 按需上电下 VIDEO_PROBE：OnDemandArm 后（组件 F1、单元未运行）放行，有单元运行/切换/Hold 时仍拒 ---------------
static VOID TestProbeUnderOnDemand(VOID)
{
  KmdCaseBegin("vidpwr probe succeeds after OnDemandArm and refuses while a unit runs");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  rkgpu_esc_video_probe_out Out;
  ULONG I;
  ULONG Comp = MAXULONG;
  NTSTATUS st;
  ULONG trace;
  ULONG mark;

  for (I = 0u; I < (ULONG)RKG_VID_UNIT_COUNT; I++) {
    Dev->Vid->Unit[I].Enable = 0u;
  }
  Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidNodesSet(Dev);
  RkgVidRtpmOnDemandArm(Dev);
  RkgLockRelease(&Dev->CtlLock);
  for (I = 1u; I < Dev->RtpmHub.Tab.Count; I++) {
    if (RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), (uint32_t)Dev->RtpmHub.Tab.Comp[I].Node) ==
        (uint32_t)RKG_VID_ENGINE_IEP2) {
      Comp = I;
      break;
    }
  }
  KCHECK(Comp != MAXULONG && Dev->RtpmHub.Tab.Comp[Comp].Cur == RKG_VID_RTPM_F1 &&
    Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmOff == 1 && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE,
    "armed for on-demand: comp %lu Cur %u (want F1), RtpmOff %ld (want 1), running %u (want 0)",
    Comp, (Comp != MAXULONG) ? Dev->RtpmHub.Tab.Comp[Comp].Cur : 99u,
    Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmOff, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running);

  // 1) 组件在 F1、单元未运行：模式 0 与模式 2 都能探，探测结束后单元仍断电、F1 与 RtpmOff 记账不变
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_IEP2, RKG_VID_PROBE_MODE_OFF, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == 0u && Out.FailStage == 0u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u &&
    Dev->Vid->VdpuRefs == 0u && Dev->Vid->VdpuLows == 0u &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE &&
    Dev->RtpmHub.Tab.Comp[Comp].Cur == RKG_VID_RTPM_F1 &&
    Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmOff == 1 &&
    Dev->Vid->Ready[RKG_VID_UNIT_IEP2].Have == 0,
    "probe mode 0 after OnDemandArm: st 0x%08lx res 0x%08x, pmu 0x14c 0x%08lx, refs 0x%lx lows 0x%lx, Cur %u RtpmOff %ld",
    st, Out.Result, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR), Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows,
    Dev->RtpmHub.Tab.Comp[Comp].Cur, Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmOff);

  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_IEP2, RKG_VID_PROBE_MODE_RESET, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == 0u && Out.FailStage == 0u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u &&
    Dev->RtpmHub.Tab.Comp[Comp].Cur == RKG_VID_RTPM_F1 && Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmOff == 1,
    "probe mode 2 after OnDemandArm: st 0x%08lx res 0x%08x, Cur %u RtpmOff %ld",
    st, Out.Result, Dev->RtpmHub.Tab.Comp[Comp].Cur, Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmOff);

  // 2) 任一单元在运行时仍按 STATUS_DEVICE_BUSY 拒绝且一笔寄存器都不写
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, TRUE);
  mark = KmdLogMark();
  trace = kshim_mmio_trace_count();
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_IEP2, RKG_VID_PROBE_MODE_OFF, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == (uint32_t)STATUS_DEVICE_BUSY &&
    VidPwrWroteFrom(trace) == FALSE && KmdLogFind(mark, "while a video unit is running") != NULL,
    "probe refused while vdec0 runs: st 0x%08lx res 0x%08x (want BUSY), wrote %u",
    st, Out.Result, (UINT)VidPwrWroteFrom(trace));
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);

  // 3) RtpmHold 与 RtpmSwitching 时同样拒绝且不写寄存器
  InterlockedExchange(&Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmHold, 1);
  trace = kshim_mmio_trace_count();
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_IEP2, RKG_VID_PROBE_MODE_OFF, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == (uint32_t)STATUS_DEVICE_BUSY && VidPwrWroteFrom(trace) == FALSE,
    "probe refused on RtpmHold: st 0x%08lx res 0x%08x (want BUSY), wrote %u",
    st, Out.Result, (UINT)VidPwrWroteFrom(trace));
  InterlockedExchange(&Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmHold, 0);

  InterlockedExchange(&Dev->Vid->RtpmSwitchComp, (LONG)Comp);
  InterlockedExchange(&Dev->Vid->RtpmSwitching, 1);
  trace = kshim_mmio_trace_count();
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_IEP2, RKG_VID_PROBE_MODE_OFF, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == (uint32_t)STATUS_DEVICE_BUSY && VidPwrWroteFrom(trace) == FALSE,
    "probe refused while RtpmSwitching: st 0x%08lx res 0x%08x (want BUSY), wrote %u",
    st, Out.Result, (UINT)VidPwrWroteFrom(trace));
  InterlockedExchange(&Dev->Vid->RtpmSwitching, 0);
  InterlockedExchange(&Dev->Vid->RtpmSwitchComp, -1);

  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 16a. JPEGE 上电链回退：LowPut 失败保留公共段引用、PD_VDPU 保持上电并标失效 -------------------------------------
static VOID TestJpegeUnwindLowPutFails(VOID)
{
  KmdCaseBegin("jpege power-on chain unwind keeps common ref on LowPut fail");
  // 通路核对失败进入 Unwind，注入 g_LowOffDrop 让 RkgVidVdpuLowPut 失败。
  //   修前 Unwind 仍调 RkgVidVdpuPut 关掉 PD_VDPU 与 GATE_CON(44) 低速位却把 VdpuLows 留在非 0；
  //   修后必须保留 VdpuRefs、PD_VDPU 保持上电、GATE_CON(44) 低速位保持打开并把本核标失效。
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  volatile UCHAR *Jpe;

  g_JpegePa = RKG_VID_WIN_JPEGE_PHYS;
  g_JpegeOffStuck = FALSE;
  Jpe = kshim_mmio_add("jpege", g_JpegePa, RKG_VID_WIN_JPEGE_LEN, NULL, VidPwrJpegeWrite, NULL);
  kshim_mmio_poke32(g_JpegePa + RKG_VID_JPEGE_INT, 0xFFFFFFFFu);     // 触发 step 6 通路核对失败 -> Unwind
  Dev->Vid->Jpege = Jpe;
  Dev->Vid->JpegeLen = RKG_VID_WIN_JPEGE_LEN;
  Dev->Vid->JpegePhys.QuadPart = (LONGLONG)g_JpegePa;
  Dev->Vid->HaveJpege = TRUE;
  Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Enable = 1u;
  g_LowOffDrop = TRUE;

  RkgLockAcquire(&Dev->CtlLock);
  BOOLEAN ok = RkgVidUnitDescOf(RKG_VID_UNIT_JPEGE0)->ChainUp(Dev);
  RkgLockRelease(&Dev->CtlLock);
  KCHECK(ok == FALSE && g_LowOffDropped == 1u &&
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].State == RKG_VID_ST_BROKEN &&
    Dev->Vid->VdpuLows == RKG_VID_VDPU_LOW_BIT(RKG_VID_UNIT_JPEGE0) &&
    Dev->Vid->VdpuRefs == RKG_VID_VDPU_REF(RKG_VID_UNIT_JPEGE0) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FBF8u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44) & 0x00000022u) == 0u,
    "jpe0 unwind LowPut fail keeps PD_VDPU and low-speed gates: ok %u dropped %lu state %lu refs 0x%04lx lows 0x%04lx "
    "pmu 0x14c 0x%08lx gate44 0x%08lx", (UINT)ok, g_LowOffDropped, Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].State,
    Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR),
    VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44));

  Dev->Vid->Jpege = NULL;
  Dev->Vid->JpegeLen = 0u;
  Dev->Vid->HaveJpege = FALSE;
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 16b. JPEGE 上电链回退：MMU_BROKEN 保留两段引用不关 PD_VDPU -------------------------------------------------------
static VOID TestJpegeUnwindMmuBroken(VOID)
{
  KmdCaseBegin("jpege power-on chain unwind keeps both refs on MMU_BROKEN");
  // 核 0 的 IOMMU 已处于分页打开态且关闭命令不生效，vidJpeMmuCloseIfOpen 失败 -> Stage = MMU_BROKEN。
  //   修前 Unwind 仍下电并放低速段与公共段；修后必须标失效并保留两段引用，PD_VDPU 保持上电。
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  volatile UCHAR *Jpe;

  g_JpegePa = RKG_VID_WIN_JPEGE_PHYS;
  g_JpegeOffStuck = TRUE;
  Jpe = kshim_mmio_add("jpege", g_JpegePa, RKG_VID_WIN_JPEGE_LEN, NULL, VidPwrJpegeWrite, NULL);
  kshim_mmio_poke32(g_JpegePa + RKG_VID_JPEGE_INT, 0u);
  kshim_mmio_poke32(g_JpegePa + RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_STATUS, RKG_VID_MMU_ST_PAGING);
  Dev->Vid->Jpege = Jpe;
  Dev->Vid->JpegeLen = RKG_VID_WIN_JPEGE_LEN;
  Dev->Vid->JpegePhys.QuadPart = (LONGLONG)g_JpegePa;
  Dev->Vid->HaveJpege = TRUE;
  Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Enable = 1u;

  RkgLockAcquire(&Dev->CtlLock);
  BOOLEAN ok = RkgVidUnitDescOf(RKG_VID_UNIT_JPEGE0)->ChainUp(Dev);
  RkgLockRelease(&Dev->CtlLock);
  KCHECK(ok == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].State == RKG_VID_ST_BROKEN &&
    Dev->Vid->VdpuLows == RKG_VID_VDPU_LOW_BIT(RKG_VID_UNIT_JPEGE0) &&
    Dev->Vid->VdpuRefs == RKG_VID_VDPU_REF(RKG_VID_UNIT_JPEGE0) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FBF8u,
    "jpe0 unwind MMU_BROKEN keeps both segment refs: ok %u state %lu refs 0x%04lx lows 0x%04lx pmu 0x14c 0x%08lx",
    (UINT)ok, Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].State, Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows,
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  g_JpegeOffStuck = FALSE;
  Dev->Vid->Jpege = NULL;
  Dev->Vid->JpegeLen = 0u;
  Dev->Vid->HaveJpege = FALSE;
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 17. VEPU121 核掩码只选核 1（VideoJpegeCores = 0x2）：经产品入口走完公共段、低速段上电与下电 -----------------------
static VOID TestJpegeCore1OnlyOnDemand(VOID)
{
  static const WCHAR SvcPathStr[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";
  UNICODE_STRING SvcPath;
  VIDPWR_RIG R;

  KmdCaseBegin("jpege core 1 only (VideoJpegeCores=0x2) powers up and down with common and low-speed segments");
  RtlInitUnicodeString(&SvcPath, SvcPathStr);
  GpuLogInit(&g_VidPwrDrv, &SvcPath);
  KmdRegEnable(TRUE);
  KmdRegClear();
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoJpege", 1u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoJpegeCores", 0x2u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoEnable", 0u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoAv1", 0u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoEnc", 0u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoDec1", 0u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoEnc1", 0u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoLegacy", 0u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoJpeg", 0u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRga", 0u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoIep", 0u);

  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  volatile UCHAR *Jpe;

  g_JpegePa = RKG_VID_WIN_JPEGE_PHYS;
  g_JpegeOffStuck = FALSE;
  Jpe = kshim_mmio_add("jpege", g_JpegePa, RKG_VID_WIN_JPEGE_LEN, NULL, VidPwrJpegeWrite, NULL);
  Dev->Vid->Jpege = Jpe;
  Dev->Vid->JpegeLen = RKG_VID_WIN_JPEGE_LEN;
  Dev->Vid->JpegePhys.QuadPart = (LONGLONG)g_JpegePa;
  Dev->Vid->HaveJpege = TRUE;

  RkgLockAcquire(&Dev->CtlLock);
  RkgVidSwitchesRead(Dev);
  RkgVidNodesSet(Dev);
  RkgVidRtpmOnDemandArm(Dev);
  const RKG_VID_NODE_TABLE *Tab = RkgVidNodeTableGet(Dev);
  ULONG Jpe1Node = (ULONG)RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE1);
  ULONG Jpe1Comp = MAXULONG;
  for (ULONG K = 1u; K < Dev->RtpmHub.Tab.Count; K++) {
    if (Dev->RtpmHub.Tab.Comp[K].Node == Jpe1Node) {
      Jpe1Comp = K;
      break;
    }
  }
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Enable == 0u && Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].Enable == 1u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE0) == 0u && Jpe1Node != 0u && Jpe1Comp != MAXULONG,
    "only core 1 is enabled and mapped to a component: en0 %lu en1 %lu node %lu comp %lu",
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Enable, Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].Enable, Jpe1Node, Jpe1Comp);

  BOOLEAN okUp = (Jpe1Comp != MAXULONG) ? RkgVidRtpmNodeUp(Dev, Jpe1Comp) : FALSE;
  KCHECK(okUp != FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].Running != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].UpCount == 1u &&
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Running == FALSE && Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].UpCount == 0u &&
    Dev->Vid->VdpuRefs == RKG_VID_VDPU_REF(RKG_VID_UNIT_JPEGE1) &&
    Dev->Vid->VdpuLows == RKG_VID_VDPU_LOW_BIT(RKG_VID_UNIT_JPEGE1) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FBF8u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44) & 0x00000027u) == 0u,
    "core 1 up holds only core 1 refs and opens low-speed segment: ok %u run1 %u refs 0x%04lx (want 0x%04x) "
    "lows 0x%04lx (want 0x%04x) pmu 0x14c 0x%08lx gate44 0x%08lx", (UINT)okUp,
    (UINT)Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].Running, Dev->Vid->VdpuRefs, (UINT)RKG_VID_VDPU_REF(RKG_VID_UNIT_JPEGE1),
    Dev->Vid->VdpuLows, (UINT)RKG_VID_VDPU_LOW_BIT(RKG_VID_UNIT_JPEGE1),
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR), VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44));

  BOOLEAN okDown = (Jpe1Comp != MAXULONG) ? RkgVidRtpmNodeDown(Dev, Jpe1Comp) : FALSE;
  KCHECK(okDown != FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].Running == FALSE && Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].DownCount == 1u &&
    Dev->Vid->VdpuRefs == 0u && Dev->Vid->VdpuLows == 0u &&
    (VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44) & 0x00000022u) == 0x00000022u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u,
    "core 1 down releases low-speed and common segments cleanly: ok %u run1 %u down1 %lu refs 0x%04lx lows 0x%04lx "
    "gate44 0x%08lx pmu 0x14c 0x%08lx", (UINT)okDown, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].Running,
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].DownCount, Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows,
    VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44), VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));
  RkgLockRelease(&Dev->CtlLock);

  Dev->Vid->Jpege = NULL;
  Dev->Vid->JpegeLen = 0u;
  Dev->Vid->HaveJpege = FALSE;
  VidPwrRigDown(&R);
  KmdRegClear();
  KmdRegEnable(FALSE);
  KmdCaseEnd();
}

// ---- 19. HwSch=1 下 IEP2 的完整按需上电与下电（真实 PMU/CRU/IEP2 寄存器步骤） ----------------------------
// 在 Eng->HwSch = RKG_HWSCH_ON 且 Eng->HwSchActive = 1 下执行 RkgVidNodesSet -> RkgVidRtpmOnDemandArm ->
//   RkgVidRtpmNodeUp -> RkgVidRtpmNodeDown，核对：
//   1. HwSch=1 不再抑制视频节点与组件表（报 2 个节点，建出 IEP2 运行时电源组件并置 F1）；
//   2. RkgVidRtpmNodeUp 真正执行 RkgVidIep2ChainUp 写通 PMU/CRU/IOMMU 寄存器并置 Running = TRUE、Ready = 1、Powered = 1；
//   3. RkgVidRtpmNodeDown 干净断电回 F1（Running = FALSE、Powered = 0、VdpuRefs = 0、VdpuLows = 0、PMU 断电恢复）。
static VOID
TestHwSchIep2OnDemandPowerCycle (VOID)
{
  VIDPWR_RIG R;
  ULONG      I;
  ULONG      K;

  KmdCaseBegin("hwsch=1 iep2 on-demand power-on and power-off cycle");
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;

  Dev->Eng->HwSch = RKG_HWSCH_ON;
  Dev->Eng->HwSchActive = 1u;
  for (I = 0u; I < (ULONG)RKG_VID_UNIT_COUNT; I++) {
    Dev->Vid->Unit[I].Enable = 0u;
  }
  Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;

  RkgLockAcquire(&Dev->CtlLock);
  RkgVidNodesSet(Dev);
  RkgVidRtpmOnDemandArm(Dev);
  K = MAXULONG;
  for (I = 1u; I < Dev->RtpmHub.Tab.Count; I++) {
    if (RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), (uint32_t)Dev->RtpmHub.Tab.Comp[I].Node) ==
        (uint32_t)RKG_VID_ENGINE_IEP2) {
      K = I;
      break;
    }
  }
  KCHECK(RkgVidNodes(Dev) == 2u && K != MAXULONG &&
    Dev->RtpmHub.Tab.Comp[K].Cur == RKG_VID_RTPM_F1 &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE,
    "HwSch=1 armed IEP2 on-demand: nodes %lu (want 2), comp %lu of %lu, Cur %u (want F1), running %u (want 0)",
    RkgVidNodes(Dev), K, (ULONG)Dev->RtpmHub.Tab.Count, (K != MAXULONG) ? Dev->RtpmHub.Tab.Comp[K].Cur : 99u,
    (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running);

  BOOLEAN okUp = (K != MAXULONG) ? RkgVidRtpmNodeUp(Dev, K) : FALSE;
  KCHECK(okUp != FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].UpCount == 1u &&
    Dev->Vid->Ready[RKG_VID_UNIT_IEP2].Have == 1 &&
    Dev->Vid->Ready[RKG_VID_UNIT_IEP2].Ready == 1 &&
    Dev->Vid->Ready[RKG_VID_UNIT_IEP2].Powered == 1 &&
    Dev->RtpmHub.Tab.Comp[K].Cur == RKG_VID_RTPM_F0 &&
    Dev->Vid->VdpuRefs == RKG_VID_VDPU_REF(RKG_VID_UNIT_IEP2) &&
    Dev->Vid->VdpuLows == RKG_VID_VDPU_LOW_BIT(RKG_VID_UNIT_IEP2) &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FBF8u,
    "HwSch=1 IEP2 NodeUp succeeds: ok %u run %u up %lu ready %ld/%ld pwr %ld cur %u refs 0x%04lx pmu 0x%08lx",
    (UINT)okUp, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].UpCount,
    Dev->Vid->Ready[RKG_VID_UNIT_IEP2].Have, Dev->Vid->Ready[RKG_VID_UNIT_IEP2].Ready,
    Dev->Vid->Ready[RKG_VID_UNIT_IEP2].Powered, Dev->RtpmHub.Tab.Comp[K].Cur,
    Dev->Vid->VdpuRefs, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

  BOOLEAN okDown = (K != MAXULONG) ? RkgVidRtpmNodeDown(Dev, K) : FALSE;
  KCHECK(okDown != FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount == 1u &&
    Dev->Vid->Ready[RKG_VID_UNIT_IEP2].Ready == 1 &&
    Dev->Vid->Ready[RKG_VID_UNIT_IEP2].Powered == 0 &&
    Dev->RtpmHub.Tab.Comp[K].Cur == RKG_VID_RTPM_F1 &&
    Dev->Vid->VdpuRefs == 0u && Dev->Vid->VdpuLows == 0u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u,
    "HwSch=1 IEP2 NodeDown succeeds: ok %u run %u down %lu pwr %ld cur %u refs 0x%04lx lows 0x%04lx pmu 0x%08lx",
    (UINT)okDown, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount,
    Dev->Vid->Ready[RKG_VID_UNIT_IEP2].Powered, Dev->RtpmHub.Tab.Comp[K].Cur,
    Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows, VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));
  RkgLockRelease(&Dev->CtlLock);

  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- 20. POWER_CYCLE 挂起窗口内到来的 F1 唤醒请求在 Unsuspend 后走真实 PMU/CRU/IEP2 上电链回 F0 -------------------------
static DRIVER_OBJECT g_VidPwrDrv;

static VOID
TestSuspendWindowWantOnWakesIep2ToF0 (VOID)
{
  VIDPWR_RIG     R;
  PDRIVER_OBJECT SavedDrv;
  ULONG          I;
  ULONG          K;

  KmdCaseBegin("suspend-window F1 wake request powers on iep2 after unsuspend");
  SavedDrv = RkgDriverObject();
  RkgSetDriverObject(&g_VidPwrDrv);
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;

  for (I = 0u; I < (ULONG)RKG_VID_UNIT_COUNT; I++) {
    Dev->Vid->Unit[I].Enable = 0u;
  }
  Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;

  RkgLockAcquire(&Dev->CtlLock);
  RkgVidRtpmInit(Dev);
  RkgVidNodesSet(Dev);
  RkgVidRtpmOnDemandArm(Dev);
  RkgLockRelease(&Dev->CtlLock);

  K = MAXULONG;
  for (I = 1u; I < Dev->RtpmHub.Tab.Count; I++) {
    if (RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), (uint32_t)Dev->RtpmHub.Tab.Comp[I].Node) ==
        (uint32_t)RKG_VID_ENGINE_IEP2) {
      K = I;
      break;
    }
  }
  KCHECK(K != MAXULONG && Dev->RtpmHub.Tab.Comp[K].Cur == RKG_VID_RTPM_F1 &&
    Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmOff == 1 && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE,
    "IEP2 armed in F1: comp %lu, Cur %u, RtpmOff %ld, running %u",
    K, (K != MAXULONG) ? Dev->RtpmHub.Tab.Comp[K].Cur : 99u,
    Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmOff, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running);

  if (K != MAXULONG) {
    ULONG Node = Dev->RtpmHub.Tab.Comp[K].Node;
    ULONG pendBefore = kshim_work_pending();

    RkgVidRtpmSuspend(Dev);
    BOOLEAN accepted = RkgVidRtpmWantOn(Dev, Node);
    KCHECK(accepted == FALSE && kshim_work_pending() == pendBefore && Dev->Vid->RtpmWantUp[K] == 1 &&
      Dev->RtpmHub.Tab.Comp[K].ArrivedInF1 == 1u,
      "suspend window preserves wantUp without queueing: accepted %u (want 0), pending %lu (want %lu), wantUp %ld (want 1), "
      "arrived %u (want 1)", (UINT)accepted, kshim_work_pending(), pendBefore, Dev->Vid->RtpmWantUp[K],
      Dev->RtpmHub.Tab.Comp[K].ArrivedInF1);

    RkgVidRtpmUnsuspend(Dev);
    ULONG runs = kshim_work_run_all();
    KCHECK(runs >= 1u &&
      Dev->RtpmHub.Tab.Comp[K].Cur == RKG_VID_RTPM_F0 &&
      Dev->RtpmHub.Tab.Comp[K].ToF0 == 1u &&
      Dev->RtpmHub.Tab.Comp[K].Fail == 0u &&
      Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmOff == 0 &&
      Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE &&
      VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FBF8u,
      "unsuspend runs real IEP2 power-on chain to F0: runs %lu, Cur %u (want F0), ToF0 %u (want 1), Fail %u (want 0), "
      "RtpmOff %ld (want 0), running %u (want 1), pmu 0x%08lx (want 0x0000fbf8)",
      runs, Dev->RtpmHub.Tab.Comp[K].Cur, Dev->RtpmHub.Tab.Comp[K].ToF0, Dev->RtpmHub.Tab.Comp[K].Fail,
      Dev->Vid->Eng[RKG_VID_ENGINE_IEP2].RtpmOff, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running,
      VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR));

    RkgLockAcquire(&Dev->CtlLock);
    (VOID)RkgVidRtpmNodeDown(Dev, K);
    RkgLockRelease(&Dev->CtlLock);
  }

  RkgVidRtpmSuspend(Dev);
  (VOID)kshim_work_run_all();
  RkgVidRtpmFree(Dev);
  VidPwrRigDown(&R);
  RkgSetDriverObject(SavedDrv);
  KmdCaseEnd();
}

// =====================================================================================================================
// 补测：vdec0 复位、两组 MMU 关闭与 ISR、影子扣留释放、RGA3 MMU 关闭、IEP2 CRU 填充，
// 以及 VDPU121 / AV1 / rkjpegd 三个独立硬件单元的最小安全网。全部只断言 MMIO 写入轨迹与出参/状态字段。
// =====================================================================================================================

// 从 From 起写 Pa 且 (Value & Mask) == (Want & Mask) 的次数与首个轨迹下标；Mask 为 0 匹配任意写
static ULONG VidPwrWrCount(ULONG From, ULONG64 Pa, ULONG64 Mask, ULONG64 Want)
{
  ULONG I;
  ULONG N = 0u;

  for (I = From; I < kshim_mmio_trace_count(); I++) {
    const KSHIM_MMIO_EVENT *E = kshim_mmio_trace_at(I);

    if (E != NULL && E->Write != FALSE && E->Pa == Pa && (E->Value & Mask) == (Want & Mask)) {
      N++;
    }
  }
  return N;
}

static LONG VidPwrWrAt(ULONG From, ULONG64 Pa, ULONG64 Mask, ULONG64 Want)
{
  ULONG I;

  for (I = From; I < kshim_mmio_trace_count(); I++) {
    const KSHIM_MMIO_EVENT *E = kshim_mmio_trace_at(I);

    if (E != NULL && E->Write != FALSE && E->Pa == Pa && (E->Value & Mask) == (Want & Mask)) {
      return (LONG)I;
    }
  }
  return -1;
}

// 给 vdec0 窗口挂上现有的模型（软复位、两组 MMU 的 DTE/命令）；资源表的 vdec0 窗口与两个前提置上
static volatile UCHAR *VidPwrVdec0Attach(PGPU_DEVICE Dev)
{
  volatile UCHAR *Vdec0;

  g_Vdec0Pa = RKG_VID_WIN_VDEC0_PHYS;
  Vdec0 = kshim_mmio_add("vdec0", g_Vdec0Pa, RKG_VID_WIN_VDEC0_LEN, NULL, VidPwrVdec0Write, NULL);
  kshim_mmio_poke32(g_Vdec0Pa + RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID], 0x53813F05u);
  Dev->Vid->Vdec0 = Vdec0;
  Dev->Vid->Vdec0Len = RKG_VID_WIN_VDEC0_LEN;
  Dev->Vid->Vdec0Phys.QuadPart = (LONGLONG)g_Vdec0Pa;
  Dev->Vid->HaveWindow = TRUE;
  return Vdec0;
}

// ---- A. RkgVidReset：软复位写序列、硬复位拉/放 CRU 复位线并重开一组分页与写回 DTE_ADDR ---------------------------
static VOID TestVdec0ResetSoftAndHard(VOID)
{
  KmdCaseBegin("vdec0 reset soft and hard write sequences");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  uint32_t Dte = RkgVidMmuEnt(VIDPWR_DIR_PA, RKG_VID_MMU_ENT_VALID);
  ULONG64 Grp0;
  ULONG64 Grp1;
  RKG_VID_SEQ_RST Rst;
  RKG_VID_SEQ_FAIL Fail;
  NTSTATUS st;
  ULONG mark;
  LONG a;
  LONG b;

  (VOID)VidPwrVdec0Attach(Dev);
  Grp0 = g_Vdec0Pa + RkgVidMmuBase[0];
  Grp1 = g_Vdec0Pa + RkgVidMmuBase[1];

  // 1) 软复位：清状态两次、启动软复位一笔、轮询到 bit9；不碰 IOMMU 的 DTE/命令/屏蔽
  mark = kshim_mmio_trace_count();
  RtlZeroMemory(&Rst, sizeof(Rst));
  RtlZeroMemory(&Fail, sizeof(Fail));
  st = RkgVidReset(Dev, 0u, &Rst, &Fail);
  a = VidPwrWrAt(mark, g_Vdec0Pa + RKG_VID_VDEC0_RSTS, 0xFFFFFFFFu, 0u);
  b = VidPwrWrAt(mark, g_Vdec0Pa + RKG_VID_VDEC0_SOFT, 0xFFFFFFFFu, RKG_VID_VDEC0_SOFT_EN);
  KCHECK(st == STATUS_SUCCESS && Rst.Stage == 0u && Fail.Step == 0u &&
    VidPwrWrCount(mark, g_Vdec0Pa + RKG_VID_VDEC0_RSTS, 0xFFFFFFFFu, 0u) == 2u &&
    VidPwrWrCount(mark, g_Vdec0Pa + RKG_VID_VDEC0_SOFT, 0xFFFFFFFFu, RKG_VID_VDEC0_SOFT_EN) == 1u &&
    a >= 0 && b >= 0 && a < b,
    "soft reset: status 0x%08lx stage %u fail step %u; RSTS<-0 x%lu (want 2), SOFT<-0x00100000 x%lu (want 1), "
    "first RSTS #%ld before SOFT #%ld", st, Rst.Stage, Fail.Step,
    VidPwrWrCount(mark, g_Vdec0Pa + RKG_VID_VDEC0_RSTS, 0xFFFFFFFFu, 0u),
    VidPwrWrCount(mark, g_Vdec0Pa + RKG_VID_VDEC0_SOFT, 0xFFFFFFFFu, RKG_VID_VDEC0_SOFT_EN), a, b);
  KCHECK(VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_DTE_ADDR, 0u, 0u) == 0u &&
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_COMMAND, 0u, 0u) == 0u &&
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_DTE_ADDR, 0u, 0u) == 0u &&
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_COMMAND, 0u, 0u) == 0u &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].State != RKG_VID_ST_BROKEN,
    "soft reset leaves the two IOMMU groups alone: group0 dte/cmd writes %lu/%lu, group1 %lu/%lu, state %lu",
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_DTE_ADDR, 0u, 0u),
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_COMMAND, 0u, 0u),
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_DTE_ADDR, 0u, 0u),
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_COMMAND, 0u, 0u),
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].State);

  // 2) 硬复位：CRU RST40 先写拉住（0x03980398）再写撤销（0x03980000），随后两组重开分页并写回 DTE_ADDR
  mark = kshim_mmio_trace_count();
  RtlZeroMemory(&Rst, sizeof(Rst));
  RtlZeroMemory(&Fail, sizeof(Fail));
  st = RkgVidReset(Dev, 1u, &Rst, &Fail);
  a = VidPwrWrAt(mark, g_CruPa + RKG_VID_CRU_RST40, 0xFFFFFFFFu, RKG_VID_CRU_RST40_HOLD);
  b = VidPwrWrAt(mark, g_CruPa + RKG_VID_CRU_RST40, 0xFFFFFFFFu, RKG_VID_CRU_RST40_REL);
  KCHECK(st == STATUS_SUCCESS && Rst.Stage == 0u && Fail.Step == 0u &&
    VidPwrWrCount(mark, g_CruPa + RKG_VID_CRU_RST40, 0xFFFFFFFFu, RKG_VID_CRU_RST40_HOLD) == 1u &&
    VidPwrWrCount(mark, g_CruPa + RKG_VID_CRU_RST40, 0xFFFFFFFFu, RKG_VID_CRU_RST40_REL) == 1u &&
    a >= 0 && b >= 0 && a < b && VidPwrPeek(g_CruPa + RKG_VID_CRU_RST40) == 0u,
    "hard reset: status 0x%08lx stage %u fail step %u; RST40 hold x%lu @#%ld, release x%lu @#%ld (want 1 each, hold "
    "first), RST40 now 0x%08x", st, Rst.Stage, Fail.Step,
    VidPwrWrCount(mark, g_CruPa + RKG_VID_CRU_RST40, 0xFFFFFFFFu, RKG_VID_CRU_RST40_HOLD), a,
    VidPwrWrCount(mark, g_CruPa + RKG_VID_CRU_RST40, 0xFFFFFFFFu, RKG_VID_CRU_RST40_REL), b,
    VidPwrPeek(g_CruPa + RKG_VID_CRU_RST40));
  KCHECK((VidPwrPeek(Grp0 + RKG_VID_MMU_STATUS) & RKG_VID_MMU_ST_PAGING) != 0u &&
    (VidPwrPeek(Grp1 + RKG_VID_MMU_STATUS) & RKG_VID_MMU_ST_PAGING) != 0u &&
    VidPwrPeek(Grp0 + RKG_VID_MMU_DTE_ADDR) == (Dte & RKG_VID_MMU_DTE_RD_MASK) &&
    VidPwrPeek(Grp1 + RKG_VID_MMU_DTE_ADDR) == (Dte & RKG_VID_MMU_DTE_RD_MASK) &&
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_DTE_RD_MASK, Dte & RKG_VID_MMU_DTE_RD_MASK) == 1u &&
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_DTE_RD_MASK, Dte & RKG_VID_MMU_DTE_RD_MASK) == 1u &&
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ON) == 1u &&
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ON) == 1u &&
    VidPwrWrAt(mark, g_CruPa + RKG_VID_CRU_RST40, 0xFFFFFFFFu, RKG_VID_CRU_RST40_REL) <
      VidPwrWrAt(mark, Grp0 + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_DTE_RD_MASK, Dte & RKG_VID_MMU_DTE_RD_MASK),
    "hard reset reopens both paging groups after the CRU release: status 0x%08x/0x%08x dte 0x%08x/0x%08x (want "
    "paging bits and dte 0x%08x), DTE writes %lu/%lu, CMD_ON writes %lu/%lu, release #%ld before group0 DTE #%ld",
    VidPwrPeek(Grp0 + RKG_VID_MMU_STATUS), VidPwrPeek(Grp1 + RKG_VID_MMU_STATUS),
    VidPwrPeek(Grp0 + RKG_VID_MMU_DTE_ADDR), VidPwrPeek(Grp1 + RKG_VID_MMU_DTE_ADDR),
    Dte & RKG_VID_MMU_DTE_RD_MASK,
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_DTE_RD_MASK, Dte & RKG_VID_MMU_DTE_RD_MASK),
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_DTE_RD_MASK, Dte & RKG_VID_MMU_DTE_RD_MASK),
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ON),
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ON),
    VidPwrWrAt(mark, g_CruPa + RKG_VID_CRU_RST40, 0xFFFFFFFFu, RKG_VID_CRU_RST40_REL),
    VidPwrWrAt(mark, Grp0 + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_DTE_RD_MASK, Dte & RKG_VID_MMU_DTE_RD_MASK));

  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// 软复位轮询超时：返回 STATUS_IO_DEVICE_ERROR，Fail 填第 4 步、窗口偏移、期望的 bit9 与最后读数 0
static VOID TestVdec0ResetSoftPollFails(VOID)
{
  KmdCaseBegin("vdec0 soft reset poll timeout fills fail");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_SEQ_RST Rst;
  RKG_VID_SEQ_FAIL Fail;
  NTSTATUS st;
  ULONG mark = kshim_mmio_trace_count();

  (VOID)VidPwrVdec0Attach(Dev);
  g_Vdec0SoftNoReady = TRUE;
  RtlZeroMemory(&Rst, sizeof(Rst));
  RtlZeroMemory(&Fail, sizeof(Fail));
  st = RkgVidReset(Dev, 0u, &Rst, &Fail);
  KCHECK(st == STATUS_IO_DEVICE_ERROR && Fail.Step == 4u && Fail.Space == RKG_VID_SP_VDEC0 &&
    Fail.Off == RKG_VID_VDEC0_RSTS && Fail.Expect == RKG_VID_VDEC0_SOFT_RDY && Fail.Last == 0u &&
    Rst.Stage == 0u && Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].State != RKG_VID_ST_BROKEN &&
    VidPwrWrCount(mark, g_Vdec0Pa + RKG_VID_VDEC0_SOFT, 0xFFFFFFFFu, RKG_VID_VDEC0_SOFT_EN) == 1u,
    "soft reset timeout: status 0x%08lx, fail step %u (want 4), space %u (want %u), off 0x%x (want 0x%x), expect 0x%x "
    "(want 0x%x), last 0x%x (want 0), SOFT writes %lu", st, Fail.Step, Fail.Space, (ULONG)RKG_VID_SP_VDEC0,
    Fail.Off, (ULONG)RKG_VID_VDEC0_RSTS, Fail.Expect, (ULONG)RKG_VID_VDEC0_SOFT_RDY, Fail.Last,
    VidPwrWrCount(mark, g_Vdec0Pa + RKG_VID_VDEC0_SOFT, 0xFFFFFFFFu, RKG_VID_VDEC0_SOFT_EN));
  g_Vdec0SoftNoReady = FALSE;
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- B. RkgVidMmuOff：两组先组 1 后组 0，每组写 STALL -> OFF -> INT_MASK(0) -> DTE(0) -> UNSTALL ---------------
static VOID TestVdec0MmuOffWrites(VOID)
{
  KmdCaseBegin("vdec0 iommu off writes close sequence on both groups");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_MMU_RUN Run;
  NTSTATUS st;
  ULONG mark;
  ULONG64 Grp0;
  ULONG64 Grp1;
  LONG s0;
  LONG o0;
  LONG u0;

  (VOID)VidPwrVdec0Attach(Dev);
  Grp0 = g_Vdec0Pa + RkgVidMmuBase[0];
  Grp1 = g_Vdec0Pa + RkgVidMmuBase[1];
  kshim_mmio_poke32(Grp0 + RKG_VID_MMU_STATUS, RKG_VID_MMU_ST_PAGING);
  kshim_mmio_poke32(Grp1 + RKG_VID_MMU_STATUS, RKG_VID_MMU_ST_PAGING);
  kshim_mmio_poke32(Grp0 + RKG_VID_MMU_DTE_ADDR, 0x11111000u);
  kshim_mmio_poke32(Grp1 + RKG_VID_MMU_DTE_ADDR, 0x22222000u);
  kshim_mmio_poke32(Grp0 + RKG_VID_MMU_INT_MASK, 0x00000003u);
  kshim_mmio_poke32(Grp1 + RKG_VID_MMU_INT_MASK, 0x00000003u);

  mark = kshim_mmio_trace_count();
  RtlZeroMemory(&Run, sizeof(Run));
  st = RkgVidMmuOff(Dev, &Run);
  s0 = VidPwrWrAt(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_STALL);
  o0 = VidPwrWrAt(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF);
  u0 = VidPwrWrAt(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_UNSTALL);
  KCHECK(st == STATUS_SUCCESS && VidPwrPeek(Grp0 + RKG_VID_MMU_STATUS) == 0u &&
    VidPwrPeek(Grp1 + RKG_VID_MMU_STATUS) == 0u &&
    VidPwrPeek(Grp0 + RKG_VID_MMU_DTE_ADDR) == 0u && VidPwrPeek(Grp1 + RKG_VID_MMU_DTE_ADDR) == 0u &&
    VidPwrPeek(Grp0 + RKG_VID_MMU_INT_MASK) == 0u && VidPwrPeek(Grp1 + RKG_VID_MMU_INT_MASK) == 0u &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].State != RKG_VID_ST_BROKEN,
    "iommu off: status 0x%08lx, group0 status 0x%08x dte 0x%08x mask 0x%08x; group1 status 0x%08x dte 0x%08x mask "
    "0x%08x; unit state %lu", st, VidPwrPeek(Grp0 + RKG_VID_MMU_STATUS), VidPwrPeek(Grp0 + RKG_VID_MMU_DTE_ADDR),
    VidPwrPeek(Grp0 + RKG_VID_MMU_INT_MASK), VidPwrPeek(Grp1 + RKG_VID_MMU_STATUS),
    VidPwrPeek(Grp1 + RKG_VID_MMU_DTE_ADDR), VidPwrPeek(Grp1 + RKG_VID_MMU_INT_MASK),
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].State);
  KCHECK(VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_STALL) == 1u &&
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF) == 1u &&
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_UNSTALL) == 1u &&
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_STALL) == 1u &&
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF) == 1u &&
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_UNSTALL) == 1u &&
    s0 >= 0 && o0 >= 0 && u0 >= 0 && s0 < o0 && o0 < u0 &&
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_DTE_ADDR, 0xFFFFFFFFu, 0u) == 1u &&
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_DTE_ADDR, 0xFFFFFFFFu, 0u) == 1u &&
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_INT_MASK, 0xFFFFFFFFu, 0u) == 1u &&
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_INT_MASK, 0xFFFFFFFFu, 0u) == 1u &&
    VidPwrWrAt(mark, Grp1 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_STALL) <
      VidPwrWrAt(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_STALL),
    "iommu off command writes: group0 stall/off/unstall x%lu/%lu/%lu @#%ld/#%ld/#%ld, group1 x%lu/%lu/%lu; DTE<-0 "
    "and INT_MASK<-0 once per group; group1 stall starts before group0", 
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_STALL),
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF),
    VidPwrWrCount(mark, Grp0 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_UNSTALL), s0, o0, u0,
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_STALL),
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF),
    VidPwrWrCount(mark, Grp1 + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_UNSTALL));
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- C. RkgVidMmuIsrGroup：页错误中断的认领、清源、故障现场与 DPC 计数（读、写两种 STATUS） ----------------------
static VOID TestMmuIsrGroupPageFault(VOID)
{
  KmdCaseBegin("mmu isr group claims page fault and records iova/write flag");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  static const uint16_t Bases[RKG_VID_MMU_GROUPS] = { VIDPWR_MMU_GRP, VIDPWR_MMU_GRP };
  ULONG64 Status = VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_STATUS;
  ULONG64 Fault = VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_PAGE_FAULT;
  ULONG64 IntSt = VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_STATUS;
  ULONG64 Clr = VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_CLEAR;
  ULONG64 Mask = VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_MASK;
  ULONG64 Cmd = VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_COMMAND;
  volatile LONG Pend = 0;
  ULONG Iova = 0u;
  ULONG St = 0u;
  ULONG mark;
  uint32_t ret;

  // 写访问页错误：INT_STATUS bit0、STATUS bit5 置起；两个 Bases 项都指同一组（与 VDPU121/rkjpegd 的表同形）
  kshim_mmio_poke32(IntSt, RKG_VID_MMU_INT_PAGE);
  kshim_mmio_poke32(Fault, 0x12345000u);
  kshim_mmio_poke32(Status, RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT_WR);
  kshim_mmio_poke32(Mask, 0x00000003u);
  mark = kshim_mmio_trace_count();
  ret = RkgVidMmuIsrGroup(Dev->Vid->Iep2, Bases, RKG_VID_IEP2_MMU_GROUP, &Pend, &Iova, &St);
  KCHECK(ret == 1u && Pend == (LONG)RKG_VID_MMU_INT_PAGE && Iova == 0x12345000u &&
    (St & RKG_VID_MMU_ST_FAULT_WR) != 0u &&
    VidPwrWrCount(mark, Clr, 0xFFFFFFFFu, RKG_VID_MMU_INT_PAGE) == 1u &&
    VidPwrWrCount(mark, Mask, 0xFFFFFFFFu, 0u) == 2u &&
    VidPwrWrCount(mark, Cmd, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ZAP) == 1u &&
    VidPwrPeek(Clr) == RKG_VID_MMU_INT_PAGE && VidPwrPeek(Mask) == 0u,
    "write page fault: ret %lu, pend 0x%lx (want 0x%x), iova 0x%08x (want 0x12345000), status 0x%08x (bit5 set), "
    "INT_CLEAR writes %lu (want 1 value 0x%x), INT_MASK<-0 writes %lu (want 2), ZAP writes %lu (want 1), regs now "
    "0x%08x/0x%08x", ret, (unsigned long)Pend, RKG_VID_MMU_INT_PAGE, Iova, St,
    VidPwrWrCount(mark, Clr, 0xFFFFFFFFu, RKG_VID_MMU_INT_PAGE), RKG_VID_MMU_INT_PAGE,
    VidPwrWrCount(mark, Mask, 0xFFFFFFFFu, 0u),
    VidPwrWrCount(mark, Cmd, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ZAP), VidPwrPeek(Clr), VidPwrPeek(Mask));

  // 把这次认领的读数交给 DPC 路径（与 RkgVidJobDpc 交接 VidJobTakeMmu 同形），核对故障计数递增且读写标志分到写
  Dev->Vid->Eng[RKG_VID_ENGINE_VDEC0].VidJobTakeMmu[0] = Pend;
  Dev->Vid->IrqIova[0] = Iova;
  Dev->Vid->IrqStatus[0] = St;
  RkgVidDpc(Dev);
  KCHECK(Dev->Vid->IrqMmuCount[0][RKG_VID_IRQ_KIND_PAGE_WR] == 1u &&
    Dev->Vid->IrqMmuCount[0][RKG_VID_IRQ_KIND_PAGE_RD] == 0u &&
    Dev->Vid->IrqMmuCount[0][RKG_VID_IRQ_KIND_BUS] == 0u && Dev->Vid->IrqDpcCount == 1u,
    "write page fault is counted as a write fault: page_rd %lu page_wr %lu bus %lu dpc %lu (want 0/1/0/1)",
    Dev->Vid->IrqMmuCount[0][RKG_VID_IRQ_KIND_PAGE_RD], Dev->Vid->IrqMmuCount[0][RKG_VID_IRQ_KIND_PAGE_WR],
    Dev->Vid->IrqMmuCount[0][RKG_VID_IRQ_KIND_BUS], Dev->Vid->IrqDpcCount);

  // 读访问页错误：STATUS 的 bit5 为 0，仍记录故障地址并清源；DPC 计入读
  Pend = 0;
  Iova = 0u;
  St = 0u;
  kshim_mmio_poke32(IntSt, RKG_VID_MMU_INT_PAGE);
  kshim_mmio_poke32(Fault, 0x00ABC000u);
  kshim_mmio_poke32(Status, RKG_VID_MMU_ST_PAGING);
  kshim_mmio_poke32(Mask, 0x00000003u);
  mark = kshim_mmio_trace_count();
  ret = RkgVidMmuIsrGroup(Dev->Vid->Iep2, Bases, RKG_VID_IEP2_MMU_GROUP, &Pend, &Iova, &St);
  KCHECK(ret == 1u && Pend == (LONG)RKG_VID_MMU_INT_PAGE && Iova == 0x00ABC000u &&
    (St & RKG_VID_MMU_ST_FAULT_WR) == 0u &&
    VidPwrWrCount(mark, Clr, 0xFFFFFFFFu, RKG_VID_MMU_INT_PAGE) == 1u &&
    VidPwrWrCount(mark, Mask, 0xFFFFFFFFu, 0u) == 2u,
    "read page fault: ret %lu, pend 0x%lx, iova 0x%08x (want 0x00abc000), status 0x%08x (bit5 clear), clear writes %lu",
    ret, (unsigned long)Pend, Iova, St, VidPwrWrCount(mark, Clr, 0xFFFFFFFFu, RKG_VID_MMU_INT_PAGE));
  Dev->Vid->Eng[RKG_VID_ENGINE_VDEC0].VidJobTakeMmu[0] = Pend;
  Dev->Vid->IrqIova[0] = Iova;
  Dev->Vid->IrqStatus[0] = St;
  RkgVidDpc(Dev);
  KCHECK(Dev->Vid->IrqMmuCount[0][RKG_VID_IRQ_KIND_PAGE_RD] == 1u &&
    Dev->Vid->IrqMmuCount[0][RKG_VID_IRQ_KIND_PAGE_WR] == 1u &&
    Dev->Vid->IrqDpcCount == 2u,
    "read page fault is counted separately: page_rd %lu page_wr %lu dpc %lu (want 1/1/2)",
    Dev->Vid->IrqMmuCount[0][RKG_VID_IRQ_KIND_PAGE_RD], Dev->Vid->IrqMmuCount[0][RKG_VID_IRQ_KIND_PAGE_WR],
    Dev->Vid->IrqDpcCount);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- D. RkgVidShadReleaseHeldEng：只摘本引擎的扣留项，持有进程影子的一份被还，其它引擎不受影响 ----------------
// 与 vmmu.c 里的 RKG_VID_SHAD_VM 同布局的最小外壳（不导出到头文件）：Magic + RKG_VID_SHAD + Dev + ... + AllNext。
typedef struct _TEST_VID_SHAD_VM {
  ULONG                   Magic;
  RKG_VID_SHAD            S;
  PGPU_DEVICE             Dev;
  PRKG_PROCESS            P;
  PPHYSICAL_MEMORY_RANGE  Ram;
  volatile uint32_t      *Pta;
  ULONG64                 PtaPa;
  ULONG                   SramMapped;
  ULONG                   LogMismatch;
  ULONG                   LogReadFail;
  ULONG                   LogPageFail;
  ULONG                   LogPageHigh;
  struct _TEST_VID_SHAD_VM *AllNext;
} TEST_VID_SHAD_VM;

static VOID TestShadReleaseHeldEng(VOID)
{
  KmdCaseBegin("shadow held release frees one engine only");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  TEST_VID_SHAD_VM *X;
  RKG_VID_SHAD_HELD *H1;
  RKG_VID_SHAD_HELD *H2;
  RKG_VID_SHAD_HELD *Head;
  ULONG rel0 = Dev->Vid->ShadRelease;

  X = (TEST_VID_SHAD_VM *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*X), RKG_POOL_TAG);
  H1 = (RKG_VID_SHAD_HELD *)RkgVidShadHoldAlloc();
  H2 = (RKG_VID_SHAD_HELD *)RkgVidShadHoldAlloc();
  KCHECK(X != NULL && H1 != NULL && H2 != NULL, "allocate fake shadow (%p) and two held records (%p, %p)", X, H1, H2);
  if (X == NULL || H1 == NULL || H2 == NULL) {
    if (X != NULL) ExFreePoolWithTag(X, RKG_POOL_TAG);
    RkgVidShadHoldFree(H1);
    RkgVidShadHoldFree(H2);
    VidPwrRigDown(&R);
    KmdCaseEnd();
    return;
  }
  RtlZeroMemory(X, sizeof(*X));
  X->Magic = 0x53475652u;                            // 'RVGS'（vmmu.c 的 RKG_VID_SHAD_MAGIC）
  X->Dev = Dev;
  X->S.Fmt = RKG_VID_SHAD_FMT_V2;                    // 第 2 版：释放只走 PT/DIR 两步，但本对象没有页表页
  (VOID)RkgVidShadHoldPut(Dev, H1, (ULONG)RKG_VID_ENGINE_VDEC0, RKG_VID_HELD_FMT_V2, 0x1111ull, 0x100u, 7u);
  H1->Shad = X;                                      // 进程已经交出的那一份影子由本引擎的项拿着
  (VOID)RkgVidShadHoldPut(Dev, H2, (ULONG)RKG_VID_ENGINE_VENC0, RKG_VID_HELD_FMT_V2, 0x2222ull, 0x200u, 8u);
  KCHECK(Dev->Vid->VidShadHold == 2 && RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_VDEC0) != FALSE &&
    RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_VENC0) != FALSE &&
    RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_AV1) == FALSE,
    "two held records registered on engines 0 and 2: hold %ld, heldOn 0/2/1 %u/%u/%u",
    Dev->Vid->VidShadHold, (UINT)RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_VDEC0),
    (UINT)RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_VENC0),
    (UINT)RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_AV1));

  // 放引擎 0：摘掉它的项、还掉它拿着的影子（ShadRelease 加一），引擎 2 的项原样留着
  RkgVidShadReleaseHeldEng(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  Head = (RKG_VID_SHAD_HELD *)Dev->Vid->VidShadHeldList;
  KCHECK(Dev->Vid->ShadRelease == rel0 + 1u && Dev->Vid->VidShadHold == 1 &&
    RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_VDEC0) == FALSE &&
    RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_VENC0) != FALSE &&
    Head != NULL && Head->EngIx == (ULONG)RKG_VID_ENGINE_VENC0 && Head->Fence == 8u && Head->Shad == NULL,
    "release engine 0 frees one shadow and only its record: ShadRelease %lu (want %lu), hold %ld (want 1), heldOn "
    "0/2 %u/%u, head %p (want engine %u fence 8)",
    Dev->Vid->ShadRelease, rel0 + 1u, Dev->Vid->VidShadHold,
    (UINT)RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_VDEC0),
    (UINT)RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_VENC0), Head,
    (Head != NULL) ? Head->EngIx : 99u);

  // 再放引擎 2：该项没有 Shad（进程未交出），只摘项、不再加 ShadRelease
  RkgVidShadReleaseHeldEng(Dev, (ULONG)RKG_VID_ENGINE_VENC0);
  KCHECK(Dev->Vid->ShadRelease == rel0 + 1u && Dev->Vid->VidShadHold == 0 &&
    RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_VENC0) == FALSE && Dev->Vid->VidShadHeldList == NULL,
    "release engine 2 drops the unowned record without another release: ShadRelease %lu, hold %ld, list %p",
    Dev->Vid->ShadRelease, Dev->Vid->VidShadHold, Dev->Vid->VidShadHeldList);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- E. RkgVidMmuDirDte：首次分配清零的空页目录（4 KiB 对齐），返同一张编码地址，第二次不重分配 ------------
static VOID TestMmuDirDteAlloc(VOID)
{
  KmdCaseBegin("mmu dir dte allocates one empty table and reuses it");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  uint32_t D1 = 0u;
  uint32_t D2 = 0u;
  NTSTATUS st1;
  NTSTATUS st2;
  ULONG mark;

  Dev->Vid->MmuDirCpu = NULL;
  Dev->Vid->MmuDirPa = 0ull;
  mark = kshim_mmio_trace_count();
  st1 = RkgVidMmuDirDte(Dev, &D1);
  KCHECK(NT_SUCCESS(st1) && Dev->Vid->MmuDirCpu != NULL && Dev->Vid->MmuDirPa != 0ull &&
    (Dev->Vid->MmuDirPa & 0xFFFull) == 0ull && D1 != 0u &&
    D1 == RkgVidMmuEnt(Dev->Vid->MmuDirPa, RKG_VID_MMU_ENT_VALID) &&
    RkgVidMmuDirEmpty((const uint32_t *)Dev->Vid->MmuDirCpu) == 0u &&
    VidPwrWrCount(mark, 0ull, 0u, 0u) == 0u,
    "first mmu dir dte: status 0x%08lx dte 0x%08x pa 0x%llx cpu %p, empty check %lu, mmio writes after mark %lu",
    st1, D1, (unsigned long long)Dev->Vid->MmuDirPa, Dev->Vid->MmuDirCpu,
    RkgVidMmuDirEmpty((const uint32_t *)Dev->Vid->MmuDirCpu), VidPwrWrCount(mark, 0ull, 0u, 0u));
  {
    PVOID SavedCpu = Dev->Vid->MmuDirCpu;
    ULONG64 SavedPa = Dev->Vid->MmuDirPa;

    st2 = RkgVidMmuDirDte(Dev, &D2);
    KCHECK(NT_SUCCESS(st2) && D2 == D1 && Dev->Vid->MmuDirCpu == SavedCpu && Dev->Vid->MmuDirPa == SavedPa,
      "second mmu dir dte reuses the table: status 0x%08lx dte 0x%08x pa 0x%llx cpu %p (want 0x%08x / 0x%llx / %p)",
      st2, D2, (unsigned long long)Dev->Vid->MmuDirPa, Dev->Vid->MmuDirCpu, D1,
      (unsigned long long)SavedPa, SavedCpu);
  }
  RkgVidMmuDirFree(Dev);
  KCHECK(Dev->Vid->MmuDirCpu == NULL && Dev->Vid->MmuDirPa == 0ull,
    "RkgVidMmuDirFree clears the table cache entry (cpu %p pa 0x%llx)", Dev->Vid->MmuDirCpu,
    (unsigned long long)Dev->Vid->MmuDirPa);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- F. RkgVidLifeDown：整设备下电链确实关闭 IEP2 单元状态并清两段引用，第二次调用不再写寄存器 -----------
static VOID TestLifeDownPowersOffIep2(VOID)
{
  KmdCaseBegin("life down closes iep2 state and clears active refs");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  ULONG mark;
  ULONG trace;

  Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;
  RkgVidIep2ChainUp(Dev);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE &&
    Dev->Vid->VdpuRefs != 0u && Dev->Vid->VdpuLows != 0u,
    "precondition iep2 running: running %u, refs 0x%04lx lows 0x%04lx",
    (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running, Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows);

  mark = kshim_mmio_trace_count();
  RkgVidLifeDown(Dev);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE && RkgVidIsRunning(Dev) == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount == 1u &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State != RKG_VID_ST_BROKEN &&
    Dev->Vid->VdpuRefs == 0u && Dev->Vid->VdpuLows == 0u &&
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) == 0x0000FFF8u &&
    (VidPwrPeek(VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_STATUS) & RKG_VID_MMU_ST_PAGING) == 0u &&
    VidPwrPeek(VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_MASK) == 0u &&
    VidPwrPeek(VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_DTE_ADDR) == 0u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE45, 0x00000070u, 0x00000070u) >= 1u,
    "after RkgVidLifeDown: iep2 running %u, down count %lu, state %lu, refs 0x%04lx lows 0x%04lx, pmu 0x14c 0x%08x, "
    "mmu status 0x%08x int_mask 0x%08x dte 0x%08x, gate45 0x%08x",
    (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running, Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount,
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State, Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows,
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR),
    VidPwrPeek(VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_STATUS),
    VidPwrPeek(VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_MASK),
    VidPwrPeek(VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_DTE_ADDR),
    VidPwrPeek(VIDPWR_CRU_PA + RKG_VID_CRU_GATE45));

  trace = kshim_mmio_trace_count();
  RkgVidLifeDown(Dev);
  KCHECK(VidPwrWrCount(trace, 0ull, 0u, 0u) == 0u && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount == 1u &&
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE,
    "a second RkgVidLifeDown writes no register and keeps the down count at 1: writes %lu, down count %lu",
    VidPwrWrCount(trace, 0ull, 0u, 0u), Dev->Vid->Unit[RKG_VID_UNIT_IEP2].DownCount);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- F1b. 复位完成行的计数：vid_reset.c 的复位体按引擎描述的 IsrOff / MmuCountOff（GPU_VIDEO 内偏移）
//   从视频状态读 ISR 认领次数与页错误计数，写进完成行。GPU_DEVICE.Vid 由值改指针之后，基址必须取 Dev->Vid 本身：
//   漏改成取 Vid 成员自身的地址（多一个取址符）照样编得过，读的却是 GPU_DEVICE 里 Vid 成员之后的内存。预置几个互不相同、认得出的值，核完成行
//   逐字带出它们。IEP2 只有一组 IOMMU，完成行只写 group 0
static VOID TestIep2RecoverDoneLineCounts(VOID)
{
  KmdCaseBegin("iep2 engine reset done line reports the isr and page fault counts read by offset");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  ULONG mark;
  NTSTATUS st;
  char Want[160];
  const char *Done;

  Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;
  RkgVidIep2ChainUp(Dev);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE,
    "precondition iep2 running: running %u", (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running);
  Dev->Vid->IrqIep2IsrCount = 4951u;
  Dev->Vid->IrqIep2MmuCount[RKG_VID_IRQ_KIND_PAGE_RD] = 607u;
  Dev->Vid->IrqIep2MmuCount[RKG_VID_IRQ_KIND_PAGE_WR] = 1213u;
  mark = KmdLogMark();
  st = RkgVidRecoverEngine(Dev, (ULONG)RKG_VID_ENGINE_IEP2, RKG_VID_RST_WHY_SYSTEM, NULL);
  (VOID)_snprintf_s(Want, sizeof Want, _TRUNCATE, "irq isr %lu, page fault read/write group 0 %lu/%lu", 4951ul, 607ul,
                    1213ul);
  Done = KmdLogFind(mark, "video: iep2 engine reset (system request) done: ");
  KCHECK(NT_SUCCESS(st) && Done != NULL && strstr(Done, Want) != NULL && strstr(Done, "group 1") == NULL,
    "iep2 reset done line: st 0x%08lx, line \"%s\" (want \"%s\" and no group 1)", (ULONG)st,
    (Done != NULL) ? Done : "(missing)", Want);
  Dev->Vid->IrqIep2IsrCount = 0u;
  Dev->Vid->IrqIep2MmuCount[RKG_VID_IRQ_KIND_PAGE_RD] = 0u;
  Dev->Vid->IrqIep2MmuCount[RKG_VID_IRQ_KIND_PAGE_WR] = 0u;
  RkgVidLifeDown(Dev);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- F2. 单元次序表：三张表逐项等于原来 hw.c 与 video_hw.c 的点名序列，槽按名字比对函数指针 -----------------------
// 黄金清单逐项照抄改动前的点名调用：ISR 是 hw.c 的 RkgDxgkInterruptRoutine 里的 11 次调用（RGA3 按核两次），DPC 是
//   RkgDxgkDpcRoutine 里 RkgVidJobDpc 之后的 7 次，下电是 RkgVidLifeDown 开头的 9 次 *LifeDown 与夹在 RGA3、VEPU121 之间
//   的停引擎 0、1。每一项的槽与原来点名的函数相同，新的调用序列就与原来的逐个相同（RkgVidIsrAll、RkgVidDpcAll、
//   RkgVidLifeDown 按表下标描述、调槽，不判 NULL）。反向再核一遍：不在某张表里的单元，对应的槽必须是 NULL
typedef BOOLEAN (*VIDPWR_ISR_FN)(struct _GPU_DEVICE *Dev);
typedef VOID    (*VIDPWR_VOID_FN)(struct _GPU_DEVICE *Dev);

static BOOLEAN VidPwrInOrder(const uint8_t *Order, ULONG Count, ULONG Unit)
{
  ULONG I;

  for (I = 0u; I < Count; I++) {
    if ((ULONG)Order[I] == Unit) {
      return TRUE;
    }
  }
  return FALSE;
}

static VOID TestVidUnitOrderTables(VOID)
{
  KmdCaseBegin("video unit order tables equal the named isr/dpc/life-down sequences they replaced");
  // ISR：原 hw.c 的 11 次调用。RGA3 两项是 video_rga3_hw.c 的 static 适配函数（转调 RkgVidRga3Isr 的核 0、核 1），
  //   这里填 NULL，只核非 NULL 且两核不同
  static const uint8_t WantIsr[RKG_VID_ISR_ORDER_COUNT] = {
    RKG_VID_UNIT_VDEC0, RKG_VID_UNIT_AV1, RKG_VID_UNIT_VENC0, RKG_VID_UNIT_VENC1, RKG_VID_UNIT_VDEC1,
    RKG_VID_UNIT_VDPU121, RKG_VID_UNIT_JPEGD, RKG_VID_UNIT_JPEGE0, RKG_VID_UNIT_RGA3_0, RKG_VID_UNIT_RGA3_1,
    RKG_VID_UNIT_IEP2,
  };
  static const VIDPWR_ISR_FN WantIsrFn[RKG_VID_ISR_ORDER_COUNT] = {
    RkgVidIsr, RkgVidAv1Isr, RkgVidVencIsr, RkgVidVenc1Isr, RkgVidVdec1Isr, RkgVidV121Isr, RkgVidJpgdIsr,
    RkgVidJpegeIsr, NULL, NULL, RkgVidIep2Isr,
  };
  // DPC：原 hw.c 里 RkgVidJobDpc 之后的 7 次调用（RkgVidJobDpc 由 RkgVidDpcAll 自己先调，不在表里）
  static const uint8_t WantDpc[RKG_VID_DPC_ORDER_COUNT] = {
    RKG_VID_UNIT_VDEC0, RKG_VID_UNIT_AV1, RKG_VID_UNIT_VENC0, RKG_VID_UNIT_VENC1, RKG_VID_UNIT_VDPU121,
    RKG_VID_UNIT_JPEGD, RKG_VID_UNIT_JPEGE0,
  };
  static const VIDPWR_VOID_FN WantDpcFn[RKG_VID_DPC_ORDER_COUNT] = {
    RkgVidDpc, RkgVidAv1Dpc, RkgVidVencDpc, RkgVidVenc1Dpc, RkgVidV121Dpc, RkgVidJpgdDpc, RkgVidJpegeDpc,
  };
  // 下电：原 RkgVidLifeDown 开头的次序（停引擎 0、1 夹在 RGA3 与 VEPU121 之间；编码核 1 先于编码核 0）
  static const uint8_t WantDown[RKG_VID_DOWN_ORDER_COUNT] = {
    RKG_VID_UNIT_IEP2, RKG_VID_UNIT_RGA3_0, RKG_VID_ORDER_RST_STOP, RKG_VID_UNIT_JPEGE0, RKG_VID_UNIT_JPEGD,
    RKG_VID_UNIT_VENC1, RKG_VID_UNIT_VENC0, RKG_VID_UNIT_VDPU121, RKG_VID_UNIT_VDEC1, RKG_VID_UNIT_AV1,
  };
  static const VIDPWR_VOID_FN WantDownFn[RKG_VID_DOWN_ORDER_COUNT] = {
    RkgVidIep2LifeDown, RkgVidRga3LifeDown, NULL, RkgVidJpegeLifeDown, RkgVidJpgdLifeDown, RkgVidVenc1LifeDown,
    RkgVidVencLifeDown, RkgVidV121LifeDown, RkgVidVdec1LifeDown, RkgVidAv1LifeDown,
  };
  const RKG_VID_UNIT_DESC *D;
  ULONG I;
  ULONG U;

  // 描述表：下标内都非 NULL 且 Ix 相符，越界回 NULL
  for (U = 0u; U < RKG_VID_UNIT_COUNT; U++) {
    D = RkgVidUnitDescOf(U);
    KCHECK(D != NULL && D->Ix == U, "RkgVidUnitDescOf(%lu): %s, Ix %lu (want non-NULL with Ix %lu)", U,
      D != NULL ? "set" : "NULL", D != NULL ? D->Ix : 0xFFFFFFFFul, U);
  }
  KCHECK(RkgVidUnitDescOf(RKG_VID_UNIT_COUNT) == NULL, "RkgVidUnitDescOf(RKG_VID_UNIT_COUNT) is NULL");

  for (I = 0u; I < RKG_VID_ISR_ORDER_COUNT; I++) {
    U = RkgVidIsrOrder[I];
    D = RkgVidUnitDescOf(U);
    KCHECK(U == (ULONG)WantIsr[I] && D != NULL &&
      (WantIsrFn[I] != NULL ? (D->Isr == WantIsrFn[I]) : (D->Isr != NULL)),
      "RkgVidIsrOrder[%lu] = unit %lu (want %lu), Isr slot %s", I, U, (ULONG)WantIsr[I],
      (D == NULL) ? "no descriptor" : (D->Isr == NULL ? "NULL" :
      (WantIsrFn[I] == NULL || D->Isr == WantIsrFn[I]) ? "matches" : "is another function"));
  }
  KCHECK(RkgVidUnitDescRga3_0.Isr != NULL && RkgVidUnitDescRga3_1.Isr != NULL &&
    RkgVidUnitDescRga3_0.Isr != RkgVidUnitDescRga3_1.Isr,
    "the two rga3 Isr adapters are set and differ (core 0 and core 1)");

  for (I = 0u; I < RKG_VID_DPC_ORDER_COUNT; I++) {
    U = RkgVidDpcOrder[I];
    D = RkgVidUnitDescOf(U);
    KCHECK(U == (ULONG)WantDpc[I] && D != NULL && D->Dpc == WantDpcFn[I],
      "RkgVidDpcOrder[%lu] = unit %lu (want %lu), Dpc slot %s", I, U, (ULONG)WantDpc[I],
      (D == NULL) ? "no descriptor" : (D->Dpc == NULL ? "NULL" : (D->Dpc == WantDpcFn[I] ? "matches" :
      "is another function")));
  }

  for (I = 0u; I < RKG_VID_DOWN_ORDER_COUNT; I++) {
    U = RkgVidDownOrder[I];
    if (WantDown[I] == RKG_VID_ORDER_RST_STOP) {
      KCHECK(U == RKG_VID_ORDER_RST_STOP, "RkgVidDownOrder[%lu] = %lu (want RKG_VID_ORDER_RST_STOP 0x%x)", I, U,
        RKG_VID_ORDER_RST_STOP);
      continue;
    }
    D = RkgVidUnitDescOf(U);
    KCHECK(U == (ULONG)WantDown[I] && D != NULL && D->LifeDown == WantDownFn[I],
      "RkgVidDownOrder[%lu] = unit %lu (want %lu), LifeDown slot %s", I, U, (ULONG)WantDown[I],
      (D == NULL) ? "no descriptor" : (D->LifeDown == NULL ? "NULL" : (D->LifeDown == WantDownFn[I] ? "matches" :
      "is another function")));
  }

  // 反向：不在表里的单元对应的槽为 NULL（在表里的上面已核非 NULL 且相符）；ReadCores 只在两族的核 0 上
  for (U = 0u; U < RKG_VID_UNIT_COUNT; U++) {
    D = RkgVidUnitDescOf(U);
    if (D == NULL) {
      continue;                                      // 上面已报
    }
    KCHECK((D->Isr != NULL) == VidPwrInOrder(RkgVidIsrOrder, RKG_VID_ISR_ORDER_COUNT, U),
      "unit %lu: Isr slot %s, unit %sin RkgVidIsrOrder (want the slot set exactly when listed)", U, D->Isr != NULL ? "set" : "NULL",
      VidPwrInOrder(RkgVidIsrOrder, RKG_VID_ISR_ORDER_COUNT, U) ? "" : "not ");
    KCHECK((D->Dpc != NULL) == VidPwrInOrder(RkgVidDpcOrder, RKG_VID_DPC_ORDER_COUNT, U),
      "unit %lu: Dpc slot %s, unit %sin RkgVidDpcOrder (want the slot set exactly when listed)", U, D->Dpc != NULL ? "set" : "NULL",
      VidPwrInOrder(RkgVidDpcOrder, RKG_VID_DPC_ORDER_COUNT, U) ? "" : "not ");
    KCHECK((D->LifeDown != NULL) == VidPwrInOrder(RkgVidDownOrder, RKG_VID_DOWN_ORDER_COUNT, U),
      "unit %lu: LifeDown slot %s, unit %sin RkgVidDownOrder (want the slot set exactly when listed)", U, D->LifeDown != NULL ? "set" : "NULL",
      VidPwrInOrder(RkgVidDownOrder, RKG_VID_DOWN_ORDER_COUNT, U) ? "" : "not ");
    if (U == RKG_VID_UNIT_JPEGE0) {
      KCHECK(D->ReadCores == RkgVidJpegeCoresRead, "unit %lu (jpege core 0): ReadCores is RkgVidJpegeCoresRead", U);
    } else if (U == RKG_VID_UNIT_RGA3_0) {
      KCHECK(D->ReadCores == RkgVidRgaCoresRead, "unit %lu (rga3 core 0): ReadCores is RkgVidRgaCoresRead", U);
    } else {
      KCHECK(D->ReadCores == NULL, "unit %lu: ReadCores is NULL (only jpege core 0 and rga3 core 0 read a core mask)",
        U);
    }
  }
  KmdCaseEnd();
}

// ---- F3. RkgDxgkInterruptRoutine 经 RkgVidIsrAll 按表走到最后一项（IEP2） ------------------------------------------
// GPU 断电（HwOn 为假）时进 hw.c 的 ISR：没有单元在运行时，按表的 11 个分支都因"在运行"为假立即返回、一笔 MMIO 都不
//   读写，ISR 按"断电时的中断"记 IsrWhileOff 并返回 FALSE；IEP2（表的最后一项）上电并摆一次页错误时，ISR 返回 TRUE、
//   IEP2 的认领计数与排 DPC 各加 1，且从记号起的每一条 MMIO 轨迹都落在 IEP2 的窗口里：前面 10 项都没有读自己的窗口
typedef struct {
  PGPU_DEVICE Dev;
  BOOLEAN     Claimed;
} VIDPWR_ISR_CALL;

static VOID VidPwrIsrAtDirql(PVOID P)
{
  VIDPWR_ISR_CALL *C = (VIDPWR_ISR_CALL *)P;

  C->Claimed = RkgDxgkInterruptRoutine(C->Dev, 0);
}

static VOID TestVidIsrAllDispatch(VOID)
{
  KmdCaseBegin("isr walks the video unit order table: nothing running reads nothing, iep2 (last entry) claims");
  VIDPWR_RIG R;
  VidPwrRigUp(&R);
  PGPU_DEVICE Dev = R.Dev;
  VIDPWR_ISR_CALL C;
  ULONG64 Status = VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_STATUS;
  ULONG64 Fault = VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_PAGE_FAULT;
  ULONG64 IntSt = VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_STATUS;
  ULONG64 Mask = VIDPWR_IEP2_PA + VIDPWR_MMU_GRP + RKG_VID_MMU_INT_MASK;
  LONG  Off0;
  ULONG Isr0;
  ULONG Dpc0;
  ULONG Mark;
  ULONG Outside = 0u;
  ULONG I;

  Dev->HwOn = FALSE;
  // 1. 没有单元在运行：一笔 MMIO 都没有，按断电时的中断记账
  Off0 = Dev->Diag.IsrWhileOff[0];
  Mark = kshim_mmio_trace_count();
  C.Dev = Dev;
  C.Claimed = TRUE;
  kshim_run_at_irql(KSHIM_DIRQL, VidPwrIsrAtDirql, &C);
  KCHECK(C.Claimed == FALSE && kshim_mmio_trace_count() == Mark && Dev->Diag.IsrWhileOff[0] == Off0 + 1,
    "no unit running: claimed %u (want 0), mmio events %lu (want 0), IsrWhileOff[0] %ld -> %ld (want +1)",
    (UINT)C.Claimed, kshim_mmio_trace_count() - Mark, Off0, Dev->Diag.IsrWhileOff[0]);

  // 2. IEP2 上电（与 TestLifeDownPowersOffIep2 同一路径），装上系统回调表（IEP2 认领后要排 DPC），再给它的 IOMMU
  //   组摆一次写访问页错误（与 TestMmuIsrGroupPageFault 同一摆法）
  Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;
  RkgVidIep2ChainUp(Dev);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE, "precondition iep2 running: running %u",
    (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running);
  KmdIfaceInstall(Dev);
  Dpc0 = KmdDpcQueued();
  Isr0 = Dev->Vid->IrqIep2IsrCount;
  kshim_mmio_poke32(IntSt, RKG_VID_MMU_INT_PAGE);
  kshim_mmio_poke32(Fault, 0x12345000u);
  kshim_mmio_poke32(Status, RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT_WR);
  kshim_mmio_poke32(Mask, 0x00000003u);
  Mark = kshim_mmio_trace_count();
  C.Claimed = FALSE;
  kshim_run_at_irql(KSHIM_DIRQL, VidPwrIsrAtDirql, &C);
  for (I = Mark; I < kshim_mmio_trace_count(); I++) {
    const KSHIM_MMIO_EVENT *E = kshim_mmio_trace_at(I);

    if (E->Pa < VIDPWR_IEP2_PA || E->Pa >= VIDPWR_IEP2_PA + RKG_VID_WIN_IEP2_LEN) {
      Outside++;
    }
  }
  KCHECK(C.Claimed != FALSE && Dev->Vid->IrqIep2IsrCount == Isr0 + 1u && KmdDpcQueued() == Dpc0 + 1u &&
    kshim_mmio_trace_count() > Mark && Outside == 0u && Dev->Diag.IsrWhileOff[0] == Off0 + 1 &&
    (Dev->Vid->IrqPendIep2Mmu & (LONG)RKG_VID_MMU_INT_PAGE) != 0,
    "iep2 page fault: claimed %u (want 1), iep2 isr count %lu -> %lu (want +1), dpc queued %lu -> %lu (want +1), "
    "mmio events %lu of which %lu outside the iep2 window (want >0 and 0), IsrWhileOff[0] %ld (want %ld), "
    "pending mmu 0x%lx", (UINT)C.Claimed, Isr0, Dev->Vid->IrqIep2IsrCount, Dpc0, KmdDpcQueued(),
    kshim_mmio_trace_count() - Mark, Outside, Dev->Diag.IsrWhileOff[0], Off0 + 1,
    (unsigned long)Dev->Vid->IrqPendIep2Mmu);

  // 收尾：不留上着电的 IEP2
  RkgVidLifeDown(Dev);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE && Dev->Vid->VdpuRefs == 0u,
    "after RkgVidLifeDown: iep2 running %u, refs 0x%04lx", (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running,
    Dev->Vid->VdpuRefs);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- G. vidRgaMmuOff：RGA3 探针模式 2 收尾确实向本核一组 MMU 写关闭命令序列 --------------------------------------
static ULONG64 g_RgaWinPa;
static BOOLEAN VidPwrRgaWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - g_RgaWinPa);
  ULONG Val = (ULONG)Value;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "rga3: a %lu-byte access at 0x%03x", (ULONG)Width, Off);
  }
  if (Off == RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_DTE_ADDR) {
    kshim_mmio_poke32(Pa, Val & RKG_VID_MMU_DTE_RD_MASK);
    return FALSE;
  }
  if (Off == RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_COMMAND) {
    VidPwrMmuCmdAt(g_RgaWinPa + RKG_VID_RGA3_MMU_BASE, Val);
    return FALSE;
  }
  kshim_mmio_poke32(Pa, Val);
  return FALSE;
}

static VOID TestRgaMmuOffProbeReset(VOID)
{
  static const WCHAR SvcPathStr[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";
  UNICODE_STRING SvcPath;
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  volatile UCHAR *Rga;
  rkgpu_esc_video_probe_out Out;
  NTSTATUS st;
  ULONG64 Grp;
  ULONG mark;
  LONG hold;
  LONG rel;

  KmdCaseBegin("rga3 probe mode 2 writes mmu off control registers");
  RtlInitUnicodeString(&SvcPath, SvcPathStr);
  GpuLogInit(&g_VidPwrDrv, &SvcPath);
  KmdRegEnable(TRUE);
  KmdRegClear();
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRga", 1u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRgaCores", 1u);     // 只选核 0（核 1 的 PMU 第二组不在本模型的 PMU 位推演里）
  VidPwrRigUp(&R);
  Dev = R.Dev;
  g_RgaWinPa = RKG_VID_WIN_RGA30_PHYS;
  Rga = kshim_mmio_add("rga30", g_RgaWinPa, RKG_VID_WIN_RGA30_LEN, NULL, VidPwrRgaWrite, NULL);
  kshim_mmio_poke32(g_RgaWinPa + RKG_VID_RGA3_VERSION, 0x30076831u);
  Dev->Vid->Rga30 = Rga;
  Dev->Vid->Rga30Len = RKG_VID_WIN_RGA30_LEN;
  Dev->Vid->Rga30Phys.QuadPart = (LONGLONG)g_RgaWinPa;
  Dev->Vid->HaveRga30 = TRUE;
  Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Enable = 1u;
  Dev->Vid->Unit[RKG_VID_UNIT_RGA3_1].Enable = 0u;
  Grp = g_RgaWinPa + RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u;

  RtlZeroMemory(&Out, sizeof(Out));
  mark = kshim_mmio_trace_count();
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_RGA3, RKG_VID_PROBE_MODE_RESET, &Out);
  hold = VidPwrWrAt(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST45, 0xFFFFFFFFu, 0x10001000u);
  rel = VidPwrWrAt(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST45, 0xFFFFFFFFu, 0x10000000u);
  KCHECK(st == STATUS_SUCCESS && Out.Result == 0u && Out.FailStage == 0u &&
    Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].State != RKG_VID_ST_BROKEN &&
    hold >= 0 && rel >= 0 && hold < rel &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST45, 0xFFFFFFFFu, 0x10001000u) == 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST45, 0xFFFFFFFFu, 0x08000800u) == 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST45, 0xFFFFFFFFu, 0x04000400u) == 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST45, 0xFFFFFFFFu, 0x10000000u) == 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST45, 0xFFFFFFFFu, 0x08000000u) == 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST45, 0xFFFFFFFFu, 0x04000000u) == 1u,
    "rga3 core0 probe mode 2: status 0x%08lx result 0x%08x stage %lu step %lu; running %u state %lu; CRU RST45 core "
    "hold #%ld release #%ld", st, Out.Result, Out.FailStage, Out.FailStep,
    (UINT)Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Running, Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].State, hold, rel);
  KCHECK(VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_FORCE_RST) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ON) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_STALL) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_UNSTALL) == 1u &&
    VidPwrPeek(Grp + RKG_VID_MMU_STATUS) == 0u && VidPwrPeek(Grp + RKG_VID_MMU_DTE_ADDR) == 0u &&
    VidPwrPeek(Grp + RKG_VID_MMU_INT_MASK) == 0u &&
    VidPwrWrAt(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_STALL) <
      VidPwrWrAt(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF) &&
    VidPwrWrAt(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF) <
      VidPwrWrAt(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_UNSTALL),
    "rga3 iommu off command sequence: FORCE_RST/ON/STALL/OFF/UNSTALL x%lu/%lu/%lu/%lu/%lu, final status 0x%08x dte "
    "0x%08x int_mask 0x%08x",
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_FORCE_RST),
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ON),
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_STALL),
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF),
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_UNSTALL),
    VidPwrPeek(Grp + RKG_VID_MMU_STATUS), VidPwrPeek(Grp + RKG_VID_MMU_DTE_ADDR),
    VidPwrPeek(Grp + RKG_VID_MMU_INT_MASK));
  VidPwrRigDown(&R);
  KmdRegClear();
  KmdRegEnable(FALSE);
  KmdCaseEnd();
}

// ---- H. vidIep2FillCru：CRU 六项按快照字段次序填出且全非零；快照寄存器偏移与门控/复位掩码取自硬件定义 ----
static VOID TestIep2FillCruOrder(VOID)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  rkgpu_esc_video_probe_out Out;
  NTSTATUS st;
  const RKG_VID_SEQ_STEP *Up = RkgVidIep2SeqUp;

  KmdCaseBegin("iep2 fill cru copies six nonzero hardware registers in order");
  VidPwrRigUp(&R);
  Dev = R.Dev;
  // 六项起点取互不相同的非零值；公共段与低速段会改 Sel98/Sel99/Gate44/Gate45，不改 Rst44/Rst45 的这两位
  kshim_mmio_poke32(VIDPWR_CRU_PA + RKG_VID_CRU_SEL98, 0x00008000u);
  kshim_mmio_poke32(VIDPWR_CRU_PA + RKG_VID_CRU_SEL99, 0x00000100u);
  kshim_mmio_poke32(VIDPWR_CRU_PA + RKG_VID_CRU_GATE44, 0x00000350u);
  kshim_mmio_poke32(VIDPWR_CRU_PA + RKG_VID_CRU_GATE45, 0x00004000u);
  kshim_mmio_poke32(VIDPWR_CRU_PA + RKG_VID_CRU_RST44, 0x00000300u);
  kshim_mmio_poke32(VIDPWR_CRU_PA + RKG_VID_CRU_RST45, 0x00000080u);

  RtlZeroMemory(&Out, sizeof(Out));
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_IEP2, RKG_VID_PROBE_MODE_OFF, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == 0u && Out.FailStage == 0u,
    "iep2 probe mode 0 succeeds: status 0x%08lx result 0x%08x stage %lu step %lu", st, Out.Result, Out.FailStage,
    Out.FailStep);
  // 公共段上电表的写值与掩码（硬件定义）核对：Sel98 写 0x07FF0001、Sel99 写 0x007F0001
  KCHECK(Out.Iep2.CruPre[0] == 0x00008001u && Out.Iep2.CruPre[1] == 0x00000101u &&
    Out.Iep2.CruPre[2] == 0x0000FFFAu && Out.Iep2.CruPre[3] == 0x000041BFu &&
    Out.Iep2.CruPre[4] == 0x00000300u && Out.Iep2.CruPre[5] == 0x00000080u &&
    Out.Iep2.CruPre[0] != 0u && Out.Iep2.CruPre[1] != 0u && Out.Iep2.CruPre[2] != 0u &&
    Out.Iep2.CruPre[3] != 0u && Out.Iep2.CruPre[4] != 0u && Out.Iep2.CruPre[5] != 0u,
    "iep2 CruPre fills 6 nonzero registers in order (Sel98,Sel99,Gate44,Gate45,Rst44,Rst45): "
    "0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x (want 0x00008001 0x00000101 0x0000fffa 0x000041bf 0x00000300 "
    "0x00000080)", Out.Iep2.CruPre[0], Out.Iep2.CruPre[1], Out.Iep2.CruPre[2], Out.Iep2.CruPre[3],
    Out.Iep2.CruPre[4], Out.Iep2.CruPre[5]);
  // 快照寄存器表：时钟/复位寄存器的 Space 与偏移逐项等于硬件定义（非零且互不相同）
  KCHECK(RkgVidIep2SnapRegs[2].Space == RKG_VID_SP_CRU && RkgVidIep2SnapRegs[2].Off == RKG_VID_CRU_SEL98 &&
    RkgVidIep2SnapRegs[3].Space == RKG_VID_SP_CRU && RkgVidIep2SnapRegs[3].Off == RKG_VID_CRU_SEL99 &&
    RkgVidIep2SnapRegs[4].Space == RKG_VID_SP_CRU && RkgVidIep2SnapRegs[4].Off == RKG_VID_CRU_GATE44 &&
    RkgVidIep2SnapRegs[5].Space == RKG_VID_SP_CRU && RkgVidIep2SnapRegs[5].Off == RKG_VID_CRU_GATE45 &&
    RkgVidIep2SnapRegs[6].Space == RKG_VID_SP_CRU && RkgVidIep2SnapRegs[6].Off == RKG_VID_CRU_RST44 &&
    RkgVidIep2SnapRegs[7].Space == RKG_VID_SP_CRU && RkgVidIep2SnapRegs[7].Off == RKG_VID_IEP2_RST45 &&
    RKG_VID_CRU_SEL98 != 0u && RKG_VID_CRU_SEL99 != 0u && RKG_VID_CRU_GATE44 != 0u &&
    RKG_VID_CRU_GATE45 != 0u && RKG_VID_CRU_RST44 != 0u && RKG_VID_IEP2_RST45 != 0u &&
    RKG_VID_IEP2_GATE45_BITS != 0u && RKG_VID_IEP2_SEL99_BITS != 0u &&
    RKG_VID_IEP2_RST45_BITS != 0u && RKG_VID_IEP2_ACC_GATE44 != 0u,
    "iep2 snapshot/masks match hardware offsets: snapshot sel98/sel99/gate44/gate45/rst44/rst45 = "
    "0x%x/0x%x/0x%x/0x%x/0x%x/0x%x, masks 0x%x/0x%x/0x%x/0x%x",
    RkgVidIep2SnapRegs[2].Off, RkgVidIep2SnapRegs[3].Off, RkgVidIep2SnapRegs[4].Off, RkgVidIep2SnapRegs[5].Off,
    RkgVidIep2SnapRegs[6].Off, RkgVidIep2SnapRegs[7].Off, RKG_VID_IEP2_GATE45_BITS, RKG_VID_IEP2_SEL99_BITS,
    RKG_VID_IEP2_RST45_BITS, RKG_VID_IEP2_ACC_GATE44);
  // 写入的时序也核对：先 Gate44 close/open 与 Gate45 close/open 再 RST45 撤销
  KCHECK(Up != NULL && Up[0].Off == RKG_VID_CRU_GATE45 && Up[0].Val == RKG_VID_IEP2_GATE45_CLOSE &&
    Up[1].Off == RKG_VID_CRU_SEL99 && Up[1].Val == RKG_VID_IEP2_SEL99_WR &&
    Up[2].Off == RKG_VID_CRU_GATE45 && Up[2].Val == RKG_VID_IEP2_GATE45_OPEN &&
    Up[3].Off == RKG_VID_IEP2_RST45 && Up[3].Val == RKG_VID_IEP2_RST45_REL,
    "iep2 power-on table hardware definitions: gate-close 0x%08x, sel99 0x%08x, gate-open 0x%08x, rst-rel 0x%08x",
    (ULONG)Up[0].Val, (ULONG)Up[1].Val, (ULONG)Up[2].Val, (ULONG)Up[3].Val);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- I. 三个独立视频硬件单元（VDPU121 / AV1 / rkjpegd）的最小安全网 ------------------------------------------------
// 各挂自己的寄存器窗口模型：MMU 一组 Command/DTE/Status 复用 VidPwrMmuCmdAt，软复位按硬件语义自清/置完成位。
static ULONG64 g_V121WinPa;
static BOOLEAN g_V121IntStuck;
static ULONG64 g_JpgdWinPa;
static ULONG64 g_Av1WinPa;
static ULONG64 g_VsiWinPa;

static BOOLEAN VidPwrV121Write(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - g_V121WinPa);
  ULONG Val = (ULONG)Value;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "v121: a %lu-byte access at 0x%03x", (ULONG)Width, Off);
  }
  if (Off == RKG_VID_V121_MMU_BASE + RKG_VID_MMU_DTE_ADDR) {
    kshim_mmio_poke32(Pa, Val & RKG_VID_MMU_DTE_RD_MASK);
    return FALSE;
  }
  if (Off == RKG_VID_V121_MMU_BASE + RKG_VID_MMU_COMMAND) {
    VidPwrMmuCmdAt(g_V121WinPa + RKG_VID_V121_MMU_BASE, Val);
    return FALSE;
  }
  if (Off == RKG_VID_V121_INT && g_V121IntStuck != FALSE) {
    return FALSE;                                    // 总线不应答：写不进、读恒全 1
  }
  if (Off == RKG_VID_V121_SOFT && Val == 1u) {
    kshim_mmio_poke32(Pa, 0u);                       // 软复位自清，读回 0 表示完成
    return FALSE;
  }
  kshim_mmio_poke32(Pa, Val);
  return FALSE;
}

static BOOLEAN VidPwrJpgdWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - g_JpgdWinPa);
  ULONG Val = (ULONG)Value;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "jpgd: a %lu-byte access at 0x%03x", (ULONG)Width, Off);
  }
  if (Off == RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_DTE_ADDR) {
    kshim_mmio_poke32(Pa, Val & RKG_VID_MMU_DTE_RD_MASK);
    return FALSE;
  }
  if (Off == RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_COMMAND) {
    VidPwrMmuCmdAt(g_JpgdWinPa + RKG_VID_JPGD_MMU_BASE, Val);
    return FALSE;
  }
  if (Off == RKG_VID_JPGD_INT) {
    if ((Val & RKG_VID_JPGD_SOFT_EN) != 0u) {
      kshim_mmio_poke32(Pa, Val | RKG_VID_JPGD_SOFT_RDY);
    } else {
      kshim_mmio_poke32(Pa, Val);
    }
    return FALSE;
  }
  kshim_mmio_poke32(Pa, Val);
  return FALSE;
}

static BOOLEAN VidPwrAv1Write(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "av1: a %lu-byte access at 0x%03x", (ULONG)Width, (ULONG)(Pa - g_Av1WinPa));
  }
  kshim_mmio_poke32(Pa, (ULONG)Value);
  return FALSE;
}

static BOOLEAN VidPwrVsiWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "av1 vsi: a %lu-byte access at 0x%03x", (ULONG)Width, (ULONG)(Pa - g_VsiWinPa));
  }
  kshim_mmio_poke32(Pa, (ULONG)Value);               // 0x388 写 1 打开分页，写 0 关闭；读回即数组值
  return FALSE;
}

static volatile UCHAR *VidPwrV121Attach(PGPU_DEVICE Dev)
{
  volatile UCHAR *Win;

  g_V121WinPa = RKG_VID_WIN_VDPU121_PHYS;
  g_V121IntStuck = FALSE;
  Win = kshim_mmio_add("vdpu121", g_V121WinPa, RKG_VID_WIN_VDPU121_LEN, NULL, VidPwrV121Write, NULL);
  kshim_mmio_poke32(g_V121WinPa + RKG_VID_V121_INT, 0u);
  kshim_mmio_poke32(g_V121WinPa + RKG_VID_V121_SOFT, 0u);
  Dev->Vid->Vdpu121 = Win;
  Dev->Vid->Vdpu121Len = RKG_VID_WIN_VDPU121_LEN;
  Dev->Vid->Vdpu121Phys.QuadPart = (LONGLONG)g_V121WinPa;
  Dev->Vid->HaveVdpu121 = TRUE;
  Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Enable = 1u;
  return Win;
}

static volatile UCHAR *VidPwrJpgdAttach(PGPU_DEVICE Dev, ULONG Id)
{
  volatile UCHAR *Win;

  g_JpgdWinPa = RKG_VID_WIN_JPEGD_PHYS;
  Win = kshim_mmio_add("jpgd", g_JpgdWinPa, RKG_VID_WIN_JPEGD_LEN, NULL, VidPwrJpgdWrite, NULL);
  kshim_mmio_poke32(g_JpgdWinPa + RKG_VID_JPGD_ID, Id);
  kshim_mmio_poke32(g_JpgdWinPa + RKG_VID_JPGD_INT, 0u);
  kshim_mmio_poke32(g_JpgdWinPa + RKG_VID_JPGD_SYS, 0u);
  Dev->Vid->Jpegd = Win;
  Dev->Vid->JpegdLen = RKG_VID_WIN_JPEGD_LEN;
  Dev->Vid->JpegdPhys.QuadPart = (LONGLONG)g_JpgdWinPa;
  Dev->Vid->HaveJpegd = TRUE;
  Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Enable = 1u;
  return Win;
}

static volatile UCHAR *VidPwrAv1Attach(PGPU_DEVICE Dev, ULONG Id, volatile UCHAR **VsiOut)
{
  volatile UCHAR *Av1;
  volatile UCHAR *Vsi;

  g_Av1WinPa = RKG_VID_WIN_AV1_DEC_PHYS;
  g_VsiWinPa = RKG_VID_WIN_AV1_MMU_PHYS;
  Av1 = kshim_mmio_add("av1dec", g_Av1WinPa, RKG_VID_WIN_AV1_DEC_LEN, NULL, VidPwrAv1Write, NULL);
  Vsi = kshim_mmio_add("av1vsi", g_VsiWinPa, RKG_VID_WIN_AV1_MMU_LEN, NULL, VidPwrVsiWrite, NULL);
  kshim_mmio_poke32(g_Av1WinPa + RKG_VID_AV1_SW1, 0u);
  kshim_mmio_poke32(g_Av1WinPa, Id);
  kshim_mmio_poke32(g_VsiWinPa + RKG_VID_VSI_CTRL, 0u);
  kshim_mmio_poke32(g_VsiWinPa + RKG_VID_VSI_STATUS, 0u);
  Dev->Vid->Av1 = Av1;
  Dev->Vid->Av1Len = RKG_VID_WIN_AV1_DEC_LEN;
  Dev->Vid->Av1Phys.QuadPart = (LONGLONG)g_Av1WinPa;
  Dev->Vid->HaveAv1 = TRUE;
  Dev->Vid->Av1Mmu = Vsi;
  Dev->Vid->Av1MmuLen = RKG_VID_WIN_AV1_MMU_LEN;
  Dev->Vid->Av1MmuPhys.QuadPart = (LONGLONG)g_VsiWinPa;
  Dev->Vid->HaveAv1Mmu = TRUE;
  Dev->Vid->Unit[RKG_VID_UNIT_AV1].Enable = 1u;
  *VsiOut = Vsi;
  return Av1;
}

// AV1 的 vidAv1MmuDir 会从表页缓存分配 PTA 与目录两页；测试里手动清掉假 MmuDir 再释放这两页
static VOID VidPwrAv1FreeDir(PGPU_DEVICE Dev)
{
  Dev->Vid->MmuDirCpu = NULL;
  Dev->Vid->MmuDirPa = 0ull;
  RkgVidMmuDirFree(Dev);
}

// VDPU121：模式 2 通路核对通过（INT=0），强制复位+打开分页、软复位写入，随后关闭分页并下电
static VOID TestV121ProbeMode2Writes(VOID)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  rkgpu_esc_video_probe_out Out;
  NTSTATUS st;
  uint32_t Dte = RkgVidMmuEnt(VIDPWR_DIR_PA, RKG_VID_MMU_ENT_VALID);
  ULONG64 Grp;
  ULONG mark;
  LONG softAt;
  LONG dteAt;

  KmdCaseBegin("vdpu121 probe mode 2 success and reset/mmu writes");
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrV121Attach(Dev);
  Grp = g_V121WinPa + RKG_VID_V121_MMU_BASE + RKG_VID_V121_MMU_GROUP * 0x40u;

  RtlZeroMemory(&Out, sizeof(Out));
  mark = kshim_mmio_trace_count();
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_VDPU121, RKG_VID_PROBE_MODE_RESET, &Out);
  softAt = VidPwrWrAt(mark, g_V121WinPa + RKG_VID_V121_SOFT, 0xFFFFFFFFu, 1u);
  dteAt = VidPwrWrAt(mark, Grp + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_DTE_RD_MASK, Dte & RKG_VID_MMU_DTE_RD_MASK);
  KCHECK(st == STATUS_SUCCESS && Out.Result == 0u && Out.FailStage == 0u &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].State != RKG_VID_ST_BROKEN,
    "vdpu121 mode 2 valid path: status 0x%08lx result 0x%08x stage %lu step %lu, running %u state %lu",
    st, Out.Result, Out.FailStage, Out.FailStep, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running,
    Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].State);
  KCHECK(softAt >= 0 && dteAt >= 0 && dteAt < softAt &&
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_DTE_RD_MASK, Dte & RKG_VID_MMU_DTE_RD_MASK) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_FORCE_RST) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ON) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ZAP) >= 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF) == 1u &&
    VidPwrPeek(g_V121WinPa + RKG_VID_V121_SOFT) == 0u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE44, 0xFFFFFFFFu, RKG_VID_V121_GATE_CLOSE) == 2u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE44, 0xFFFFFFFFu, RKG_VID_V121_GATE_OPEN) == 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST44, 0xFFFFFFFFu, RKG_VID_V121_RST_REL) == 1u,
    "vdpu121 mode 2 writes: DTE #%ld before SOFT<-1 #%ld; MMU force-rst/on/zap/off x%lu/%lu/%lu/%lu; CRU gate44 "
    "close/open/rst44-rel x%lu/%lu/%lu; soft reg 0x%08x", dteAt, softAt,
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_FORCE_RST),
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ON),
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ZAP),
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF),
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE44, 0xFFFFFFFFu, RKG_VID_V121_GATE_CLOSE),
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE44, 0xFFFFFFFFu, RKG_VID_V121_GATE_OPEN),
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST44, 0xFFFFFFFFu, RKG_VID_V121_RST_REL),
    VidPwrPeek(g_V121WinPa + RKG_VID_V121_SOFT));
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// VDPU121 坏通路（INT 全 1）：探测在通路核对拒收；复位入口在 guard 失败并把 VDPU121 标为失效
static VOID TestV121ProbeBadGuard(VOID)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  rkgpu_esc_video_probe_out Out;
  NTSTATUS st;
  NTSTATUS rst;
  uint32_t Stage = 0u;
  RKG_VID_SEQ_FAIL Fail;

  KmdCaseBegin("vdpu121 bad 0xffffffff guard refused and reset marks broken");
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrV121Attach(Dev);
  g_V121IntStuck = TRUE;
  kshim_mmio_poke32(g_V121WinPa + RKG_VID_V121_INT, 0xFFFFFFFFu);

  RtlZeroMemory(&Out, sizeof(Out));
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_VDPU121, RKG_VID_PROBE_MODE_RESET, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == (uint32_t)STATUS_IO_DEVICE_ERROR &&
    Out.FailStage == RKGPU_VID_PROBE_STAGE_V121_GUARD && Out.FailOffset == RKG_VID_V121_INT &&
    Out.FailValue == 0xFFFFFFFFu && Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running == FALSE,
    "vdpu121 probe with stuck 0xffffffff int: status 0x%08lx result 0x%08x stage %lu (want guard %u) offset 0x%x "
    "value 0x%08x", st, Out.Result, Out.FailStage, (ULONG)RKGPU_VID_PROBE_STAGE_V121_GUARD, Out.FailOffset,
    Out.FailValue);

  RtlZeroMemory(&Fail, sizeof(Fail));
  rst = RkgVidV121Reset(Dev, &Stage, &Fail, NULL);
  KCHECK(rst == STATUS_IO_DEVICE_ERROR && Stage == 3u && Fail.Step == 1u &&
    Fail.Space == RKG_VID_SP_VDPU121 && Fail.Off == RKG_VID_V121_INT && Fail.Last == 0xFFFFFFFFu &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].State == RKG_VID_ST_BROKEN,
    "vdpu121 reset after bad guard: status 0x%08lx stage %u (want 3), fail step %u space %u off 0x%x last 0x%08x, "
    "state %lu (want broken %u)", rst, Stage, Fail.Step, Fail.Space, Fail.Off, Fail.Last,
    Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].State, RKG_VID_ST_BROKEN);
  g_V121IntStuck = FALSE;
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// AV1：模式 2 合法 swreg0 探测成功，复位经 CRU RST68 与 VSI 分页重开，读数后关闭 VSI
static VOID TestAv1ProbeMode2Ok(VOID)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  volatile UCHAR *Vsi;
  rkgpu_esc_video_probe_out Out;
  NTSTATUS st;
  ULONG mark;
  ULONG64 Grp;

  KmdCaseBegin("av1 probe mode 2 success writes reset and vsi paging");
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrVdec0Attach(Dev);
  (VOID)VidPwrAv1Attach(Dev, 0x12345678u, &Vsi);
  Grp = g_VsiWinPa;

  RtlZeroMemory(&Out, sizeof(Out));
  mark = kshim_mmio_trace_count();
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_AV1, RKG_VID_PROBE_MODE_RESET, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == 0u && Out.FailStage == 0u && Out.HwId == 0x12345678u &&
    Dev->Vid->Unit[RKG_VID_UNIT_AV1].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_AV1].State != RKG_VID_ST_BROKEN && Dev->Vid->Av1RstCount == 1u,
    "av1 mode 2 valid hwid: status 0x%08lx result 0x%08x stage %lu step %lu hwid 0x%08x rst count %lu state %lu",
    st, Out.Result, Out.FailStage, Out.FailStep, Out.HwId, Dev->Vid->Av1RstCount,
    Dev->Vid->Unit[RKG_VID_UNIT_AV1].State);
  KCHECK(VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST68, 0xFFFFFFFFu, RKG_VID_AV1_RST68_HOLD) == 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST68, 0xFFFFFFFFu, RKG_VID_AV1_RST68_REL) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_VSI_CTRL, 0xFFFFFFFFu, RKG_VID_VSI_EN_BIT) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_VSI_CTRL, 0xFFFFFFFFu, 0u) >= 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_VSI_PTA, 0u, 0u) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_VSI_STATUS, 0xFFFFFFFFu, 0u) >= 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_VSI_FLUSH, 0xFFFFFFFFu, RKG_VID_VSI_FLUSH_BIT) == 1u &&
    VidPwrPeek(Grp + RKG_VID_VSI_PTA) != 0u && VidPwrPeek(Grp + RKG_VID_VSI_CTRL) == 0u,
    "av1 reset/vsi writes: CRU RST68 hold/rel x%lu/%lu, VSI ctrl<-1 x%lu, ctrl<-0 x%lu, PTA x%lu (now 0x%08x), "
    "status<-0 x%lu, flush x%lu, final ctrl 0x%08x",
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST68, 0xFFFFFFFFu, RKG_VID_AV1_RST68_HOLD),
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST68, 0xFFFFFFFFu, RKG_VID_AV1_RST68_REL),
    VidPwrWrCount(mark, Grp + RKG_VID_VSI_CTRL, 0xFFFFFFFFu, RKG_VID_VSI_EN_BIT),
    VidPwrWrCount(mark, Grp + RKG_VID_VSI_CTRL, 0xFFFFFFFFu, 0u),
    VidPwrWrCount(mark, Grp + RKG_VID_VSI_PTA, 0u, 0u), VidPwrPeek(Grp + RKG_VID_VSI_PTA),
    VidPwrWrCount(mark, Grp + RKG_VID_VSI_STATUS, 0xFFFFFFFFu, 0u),
    VidPwrWrCount(mark, Grp + RKG_VID_VSI_FLUSH, 0xFFFFFFFFu, RKG_VID_VSI_FLUSH_BIT),
    VidPwrPeek(Grp + RKG_VID_VSI_CTRL));
  VidPwrAv1FreeDir(Dev);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// AV1 坏 HWID（0 或 0xFFFFFFFF）：模式 2 复位后的 swreg0 核对失败，AV1 标失效且不进读数
static VOID TestAv1ProbeBadHwid(ULONG Id, const char *Name)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  volatile UCHAR *Vsi;
  rkgpu_esc_video_probe_out Out;
  NTSTATUS st;

  KmdCaseBegin(Name);
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrVdec0Attach(Dev);
  (VOID)VidPwrAv1Attach(Dev, Id, &Vsi);

  RtlZeroMemory(&Out, sizeof(Out));
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_AV1, RKG_VID_PROBE_MODE_RESET, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == (uint32_t)STATUS_IO_DEVICE_ERROR &&
    Out.FailStage == RKGPU_VID_PROBE_STAGE_AV1_RESET && Out.FailOffset == 0u && Out.FailValue == Id &&
    Dev->Vid->Unit[RKG_VID_UNIT_AV1].State == RKG_VID_ST_BROKEN && Dev->Vid->Av1RstCount == 0u &&
    Dev->Vid->Unit[RKG_VID_UNIT_AV1].Running == FALSE,
    "av1 reset refuses hwid 0x%08x: status 0x%08lx result 0x%08x stage %lu (want %u) offset 0x%x value 0x%08x state "
    "%lu (want broken %u) rst count %lu", Id, st, Out.Result, Out.FailStage,
    (ULONG)RKGPU_VID_PROBE_STAGE_AV1_RESET, Out.FailOffset, Out.FailValue, Dev->Vid->Unit[RKG_VID_UNIT_AV1].State,
    RKG_VID_ST_BROKEN, Dev->Vid->Av1RstCount);
  VidPwrAv1FreeDir(Dev);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// rkjpegd：模式 2 合法产品号探测成功，CRU 门控/复位与一组 MMU 强制复位/开关写入，软复位表写 SYS/INT
static VOID TestJpgdProbeMode2Ok(VOID)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  rkgpu_esc_video_probe_out Out;
  NTSTATUS st;
  ULONG64 Grp;
  ULONG mark;

  KmdCaseBegin("jpgd probe mode 2 success and reset/mmu writes");
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrJpgdAttach(Dev, 0xDB1F0005u);
  Grp = g_JpgdWinPa + RKG_VID_JPGD_MMU_BASE + RKG_VID_JPGD_MMU_GROUP * 0x40u;

  RtlZeroMemory(&Out, sizeof(Out));
  mark = kshim_mmio_trace_count();
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_JPEGD, RKG_VID_PROBE_MODE_RESET, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == 0u && Out.FailStage == 0u && Out.JpgdId == 0xDB1F0005u &&
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].State != RKG_VID_ST_BROKEN,
    "jpgd mode 2 valid id: status 0x%08lx result 0x%08x stage %lu step %lu id 0x%08x state %lu",
    st, Out.Result, Out.FailStage, Out.FailStep, Out.JpgdId, Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].State);
  KCHECK(VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_FORCE_RST) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ON) == 1u &&
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF) == 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE44, 0xFFFFFFFFu, RKG_VID_JPGD_GATE44_CLOSE) >= 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE44, 0xFFFFFFFFu, RKG_VID_JPGD_GATE44_OPEN) >= 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE45, 0xFFFFFFFFu, RKG_VID_JPGD_GATE45_CLOSE) >= 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE45, 0xFFFFFFFFu, RKG_VID_JPGD_GATE45_OPEN) >= 1u &&
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST45, 0xFFFFFFFFu, RKG_VID_JPGD_RST45_REL) >= 1u &&
    VidPwrWrCount(mark, g_JpgdWinPa + RKG_VID_JPGD_SYS, 0xFFFFFFFFu, RKG_VID_JPGD_FORCE_RST) == 1u &&
    VidPwrWrCount(mark, g_JpgdWinPa + RKG_VID_JPGD_INT, 0xFFFFFFFFu, RKG_VID_JPGD_SOFT_EN) >= 1u &&
    VidPwrPeek(Grp + RKG_VID_MMU_STATUS) == 0u && VidPwrPeek(g_JpgdWinPa + RKG_VID_JPGD_INT) == 0u,
    "jpgd mode 2 writes: MMU force-rst/on/off x%lu/%lu/%lu, CRU gate44 close/open x%lu/%lu, gate45 x%lu/%lu, "
    "rst45 rel x%lu, SYS force x%lu, INT soft-en x%lu; final mmu status 0x%08x int 0x%08x",
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_FORCE_RST),
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_ON),
    VidPwrWrCount(mark, Grp + RKG_VID_MMU_COMMAND, 0xFFFFFFFFu, RKG_VID_MMU_CMD_OFF),
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE44, 0xFFFFFFFFu, RKG_VID_JPGD_GATE44_CLOSE),
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE44, 0xFFFFFFFFu, RKG_VID_JPGD_GATE44_OPEN),
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE45, 0xFFFFFFFFu, RKG_VID_JPGD_GATE45_CLOSE),
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_GATE45, 0xFFFFFFFFu, RKG_VID_JPGD_GATE45_OPEN),
    VidPwrWrCount(mark, VIDPWR_CRU_PA + RKG_VID_CRU_RST45, 0xFFFFFFFFu, RKG_VID_JPGD_RST45_REL),
    VidPwrWrCount(mark, g_JpgdWinPa + RKG_VID_JPGD_SYS, 0xFFFFFFFFu, RKG_VID_JPGD_FORCE_RST),
    VidPwrWrCount(mark, g_JpgdWinPa + RKG_VID_JPGD_INT, 0xFFFFFFFFu, RKG_VID_JPGD_SOFT_EN),
    VidPwrPeek(Grp + RKG_VID_MMU_STATUS), VidPwrPeek(g_JpgdWinPa + RKG_VID_JPGD_INT));
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// rkjpegd 坏 HWID（0 或 0xFFFFFFFF）：模式 2 通路核对拒收；复位入口在通路核对标失效
static VOID TestJpgdProbeBadHwid(ULONG Id, const char *Name)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  rkgpu_esc_video_probe_out Out;
  NTSTATUS st;
  NTSTATUS rst;
  uint32_t Stage = 0u;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_CHK Chk;

  KmdCaseBegin(Name);
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrJpgdAttach(Dev, Id);

  RtlZeroMemory(&Out, sizeof(Out));
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_JPEGD, RKG_VID_PROBE_MODE_RESET, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == (uint32_t)STATUS_IO_DEVICE_ERROR &&
    Out.FailStage == RKGPU_VID_PROBE_STAGE_JPGD_PATH && Out.FailOffset == RKG_VID_JPGD_ID &&
    Out.FailValue == Id && Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running == FALSE,
    "jpgd probe refuses hwid 0x%08x: status 0x%08lx result 0x%08x stage %lu (want path %u) offset 0x%x value "
    "0x%08x", Id, st, Out.Result, Out.FailStage, (ULONG)RKGPU_VID_PROBE_STAGE_JPGD_PATH, Out.FailOffset,
    Out.FailValue);

  RtlZeroMemory(&Fail, sizeof(Fail));
  RtlZeroMemory(&Chk, sizeof(Chk));
  rst = RkgVidJpgdReset(Dev, &Stage, &Fail, &Chk);
  KCHECK(rst == STATUS_IO_DEVICE_ERROR && Stage == 3u &&
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].State == RKG_VID_ST_BROKEN &&
    Chk.Item == 1u && Chk.Off == RKG_VID_JPGD_ID && Chk.Val == Id,
    "jpgd reset refuses hwid 0x%08x: status 0x%08lx stage %u (want path 3), state %lu (want broken %u), chk item %lu "
    "off 0x%x val 0x%08x", Id, rst, Stage, Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].State, RKG_VID_ST_BROKEN, Chk.Item,
    Chk.Off, Chk.Val);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- J. video_hw.c 的公共回调、失败行、快照行与开关读取 ------------------------------------------------
static VOID TestVideoHwHelpers(VOID)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  RKG_VID_SEQ_CTX Ctx;
  RKG_VID_SEQ_STEP Step;
  RKG_VID_SEQ_FAIL F;
  RKG_VID_CHK Chk;
  RKG_VID_SNAP Snap;
  RKG_VID_GPLL G;
  ULONG mark, mark2;
  ULONG64 t0, t1;
  ULONG n0;
  LONG seq0;

  KmdCaseBegin("video_hw seq callbacks, fail logs, unit chk/ready and snapshot logs");
  VidPwrRigUp(&R);
  Dev = R.Dev;

  // 1) 执行器延时：短延时用 KeStallExecutionProcessor，长延时在 PASSIVE 用 KeDelayExecutionThread；两者都推进虚拟时钟
  t0 = kshim_clock_now();
  RkgVidSeqCb.DelayUs(NULL, 200u);
  t1 = kshim_clock_now();
  KCHECK(t1 - t0 >= 2000ull,
    "vidSeqDelayUs(200) advances the virtual clock by %llu ticks (want >= 2000)",
    (unsigned long long)(t1 - t0));
  t0 = kshim_clock_now();
  RkgVidSeqCb.DelayUs(NULL, 5u);
  t1 = kshim_clock_now();
  KCHECK(t1 - t0 >= 50ull,
    "vidSeqDelayUs(5) advances the virtual clock by %llu ticks (want >= 50)",
    (unsigned long long)(t1 - t0));

  // 2) 写前通知：普通上下文写 D 行（组名经 vidSpaceName），静默上下文不写
  RtlZeroMemory(&Ctx, sizeof(Ctx));
  RtlZeroMemory(&Step, sizeof(Step));
  Ctx.Dev = Dev;
  Ctx.Seq = "selftest";
  Ctx.Up = 1u;
  Step.No = 7u;
  Step.Space = RKG_VID_SP_VENC_MMU;
  Step.Off = 0x040u;
  Step.Val = 0x12345678u;
  mark = KmdLogMark();
  RkgVidSeqCb.BeforeWr(&Ctx, &Step);
  KCHECK(KmdLogFind(mark, "video: selftest step 7 venc iommu 0x040 <= 0x12345678") != NULL,
    "vidSeqBeforeWr writes the step line with the venc iommu group name: %s",
    KmdLogFind(mark, "video: selftest step 7") ? "present" : "missing");
  Step.Space = RKG_VID_SP_PMU;
  Step.Off = 0x14Cu;
  Step.Val = 0x0000FFF8u;
  mark = KmdLogMark();
  RkgVidSeqCb.BeforeWr(&Ctx, &Step);
  KCHECK(KmdLogFind(mark, "video: selftest step 7 pmu 0x14c <= 0x0000fff8") != NULL,
    "vidSeqBeforeWr names the pmu group: %s",
    KmdLogFind(mark, "video: selftest step 7 pmu") ? "present" : "missing");
  Ctx.Quiet = 1u;
  mark = KmdLogMark();
  RkgVidSeqCb.BeforeWr(&Ctx, &Step);
  KCHECK(KmdLogFind(mark, "video: selftest step 7") == NULL,
    "vidSeqBeforeWr is silent when Quiet is set: %s",
    KmdLogFind(mark, "video: selftest step 7") ? "present" : "missing");
  Ctx.Quiet = 0u;

  // 3) 失败行（单组与两组）：组名与字段按格式写出
  RtlZeroMemory(&F, sizeof(F));
  F.Step = 3u;
  F.Space = RKG_VID_SP_VENC_MMU;
  F.Off = 0x123u;
  F.Expect = 0x1u;
  F.Last = 0x2u;
  F.Polls = 5u;
  mark = KmdLogMark();
  RkgVidSeqLogFail("selftest-fail", &F);
  KCHECK(KmdLogFind(mark,
      "video: selftest-fail step 3 failed at venc iommu 0x123: expect 0x00000001 got 0x00000002 (5 polls)") != NULL,
    "RkgVidSeqLogFail writes the exact line: %s",
    KmdLogFind(mark, "video: selftest-fail step 3 failed") ? "present" : "missing");
  mark = KmdLogMark();
  RkgVidSeqLogFailGroup("selftest-group", 1u, &F);
  KCHECK(KmdLogFind(mark,
      "video: selftest-group group 1 step 3 failed at venc iommu 0x123: expect 0x00000001 got 0x00000002 (5 polls)") != NULL,
    "RkgVidSeqLogFailGroup writes the exact group line: %s",
    KmdLogFind(mark, "video: selftest-group group 1 step 3 failed") ? "present" : "missing");

  // 4) 判定拒绝：CheckRefused 计数、CheckLast 保存、同一原因只写一行、原因变化后重写
  RtlZeroMemory(&Chk, sizeof(Chk));
  Chk.Item = 2u;
  Chk.Space = RKG_VID_SP_CRU;
  Chk.Off = RKG_VID_CRU_MODE_CON0;
  Chk.Val = 0x12345678u;
  n0 = Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckRefused;
  mark = KmdLogMark();
  RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VDEC1, "selftest-chk", &Chk);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckRefused == n0 + 1 &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckLast.Off == Chk.Off &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckLast.Val == Chk.Val &&
    KmdLogFind(mark, "video: selftest-chk refused: item 2 cru 0x280 = 0x12345678") != NULL,
    "RkgVidUnitChkLog records and logs the first refusal: refused %lu (was %lu) off 0x%x val 0x%08x log %s",
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckRefused, n0,
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckLast.Off, Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckLast.Val,
    KmdLogFind(mark, "video: selftest-chk refused") ? "present" : "missing");
  mark2 = KmdLogMark();
  RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VDEC1, "selftest-chk", &Chk);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckRefused == n0 + 2 &&
    KmdLogFind(mark2, "video: selftest-chk refused") == NULL,
    "RkgVidUnitChkLog counts a repeat without a second line: refused %lu (want %lu), line %s",
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckRefused, n0 + 2,
    KmdLogFind(mark2, "video: selftest-chk refused") ? "present" : "missing");
  Chk.Val = 0x87654321u;
  mark2 = KmdLogMark();
  RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VDEC1, "selftest-chk", &Chk);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckRefused == n0 + 3 &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckLast.Val == 0x87654321u &&
    KmdLogFind(mark2, "video: selftest-chk refused: item 2 cru 0x280 = 0x87654321") != NULL,
    "RkgVidUnitChkLog logs a changed value: refused %lu (want %lu) val 0x%08x log %s",
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckRefused, n0 + 3,
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckLast.Val,
    KmdLogFind(mark2, "video: selftest-chk refused: item 2 cru 0x280 = 0x87654321") ? "present" : "missing");

  // 5) 单元就绪结论清空：只清目标单元，Seq 前后各加一，别的不动
  Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Have = 1;
  Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Ready = 1;
  Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Powered = 1;
  Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].ElapsedMs = 12;
  Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Hwid = 0x5381;
  Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Step = 3;
  Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].ChainStep = 4;
  Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].LastValue = 0x11;
  Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].LastRead = 0x22;
  (VOID)RtlStringCchCopyA(Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Reason,
                          ARRAYSIZE(Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Reason), "reason");
  (VOID)RtlStringCchCopyA(Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Line,
                          ARRAYSIZE(Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Line), "line");
  Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Have = 1;
  Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Hwid = 0x1234;
  (VOID)RtlStringCchCopyA(Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Line,
                          ARRAYSIZE(Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Line), "other");
  seq0 = Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Seq;
  RkgVidUnitReadyClear(Dev, RKG_VID_UNIT_VDEC1);
  KCHECK(Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Seq == seq0 + 2 &&
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Have == 0 && Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Ready == 0 &&
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Powered == 0 && Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].ElapsedMs == 0 &&
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Hwid == 0 && Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Step == RKG_VID_UNIT_STEP_NONE &&
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].ChainStep == 0 && Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].LastValue == 0 &&
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].LastRead == 0 && Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Reason[0] == 0 &&
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Line[0] == 0 &&
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Have == 1 && Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Hwid == 0x1234 &&
    strcmp(Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Line, "other") == 0,
    "RkgVidUnitReadyClear clears unit 3 only: Seq %ld (was %ld), have %ld ready %ld powered %ld hwid 0x%lx step %ld, "
    "unit 0 have %ld hwid 0x%lx line '%s'",
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Seq, seq0, Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Have,
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Ready, Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Powered,
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Hwid, Dev->Vid->Ready[RKG_VID_UNIT_VDEC1].Step,
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Have, Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Hwid,
    Dev->Vid->Ready[RKG_VID_UNIT_VDEC0].Line);

  // 6) 快照两行日志：PMU/CRU 各字段与 GPLL MHz
  RtlZeroMemory(&Snap, sizeof(Snap));
  Snap.Valid = 1u;
  Snap.Req = 0x00000001u; Snap.Ack = 0x00000002u; Snap.Idle = 0x00000003u; Snap.Pwr = 0x00000004u;
  Snap.Status = 0x00000005u; Snap.MemPwr = 0x00000006u; Snap.Chain = 0x00000007u;
  Snap.MemStatus = 0x00000008u; Snap.Repair = 0x00000009u;
  Snap.Sel89 = 0x00008100u; Snap.Sel90 = 0x00001801u; Snap.Sel91 = 0x00000001u;
  Snap.Sel98 = 0x00000021u; Snap.Sel99 = 0x00000160u;
  Snap.Gate40 = 0x00000011u; Snap.Gate44 = 0x00000022u; Snap.Gate45 = 0x00000033u;
  Snap.Rst40 = 0x00000044u; Snap.Rst44 = 0x00000055u;
  Snap.GpllCon0 = 0xC6u; Snap.GpllCon1 = 0x42u; Snap.GpllCon2 = 0xFFFF0000u; Snap.ModeCon0 = 0x544u;
  RkgVidGpll(&Snap, &G);
  mark = KmdLogMark();
  RkgVidSnapLog(Dev, &Snap);
  KCHECK(KmdLogFind(mark,
      "video: snapshot pmu 10c=00000001 118=00000002 120=00000003 14c=00000004 180=00000005 1a0=00000006 "
      "1f0=00000007 1f8=00000008 290=00000009") != NULL &&
    KmdLogFind(mark,
      "video: snapshot cru sel89=00008100 sel90=00001801 sel91=00000001 sel98=00000021 sel99=00000160 "
      "gate40=00000011 gate44=00000022 gate45=00000033 rst40=00000044 rst44=00000055 gpll=") != NULL,
    "RkgVidSnapLog writes both snapshot lines with gpll=%lu MHz: %s/%s", (ULONG)((G.Khz + 500u) / 1000u),
    KmdLogFind(mark, "video: snapshot pmu") ? "pmu present" : "pmu missing",
    KmdLogFind(mark, "video: snapshot cru") ? "cru present" : "cru missing");

  // 7) SRAM 行缓冲开关：注册表值 1 -> RcbOn=1，0 -> RcbOn=0
  KmdRegEnable(TRUE);
  KmdRegClear();
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoSramRcb", 1u);
  RkgVidSwitchesRead(Dev);
  KCHECK(Dev->Vid->RcbOn == 1u,
    "VideoSramRcb=1 reads into RcbOn: RcbOn %lu (want 1)", Dev->Vid->RcbOn);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoSramRcb", 0u);
  RkgVidSwitchesRead(Dev);
  KCHECK(Dev->Vid->RcbOn == 0u,
    "VideoSramRcb=0 clears RcbOn: RcbOn %lu (want 0)", Dev->Vid->RcbOn);
  KmdRegClear();
  KmdRegEnable(FALSE);

  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// vidReadTable：vdec0 探测模式 1 读 11 个寄存器，出参 HwId 与 Mmu[2][5] 按同一张表填写
static VOID TestVidpwrProbeReadTable(VOID)
{
  static const uint32_t Seeds[11] = {
    0x53813F05u, 0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u, 0x55555555u,
    0x66666666u, 0x77777777u, 0x88888888u, 0x99999999u, 0xAAAAAAAau,
  };
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  rkgpu_esc_video_probe_out Out;
  NTSTATUS st;
  ULONG i;

  KmdCaseBegin("vidReadTable reads all 11 probe registers in order");
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrVdec0Attach(Dev);
  for (i = 0u; i < 11u; i++) {
    kshim_mmio_poke32(g_Vdec0Pa + RkgVidProbeReadOff[i], Seeds[i]);
  }
  RtlZeroMemory(&Out, sizeof(Out));
  st = VidPwrProbe(Dev, RKG_VID_PROBE_UNIT_VDEC0, RKG_VID_PROBE_MODE_READ, &Out);
  KCHECK(st == STATUS_SUCCESS && Out.Result == (uint32_t)STATUS_SUCCESS && Out.FailStage == 0u &&
    Out.HwId == Seeds[RKG_VID_PROBE_READ_HWID] &&
    Out.Mmu[0][0] == Seeds[1] && Out.Mmu[0][1] == Seeds[2] && Out.Mmu[0][2] == Seeds[3] &&
    Out.Mmu[0][3] == Seeds[4] && Out.Mmu[0][4] == Seeds[5] &&
    Out.Mmu[1][0] == Seeds[6] && Out.Mmu[1][1] == Seeds[7] && Out.Mmu[1][2] == Seeds[8] &&
    Out.Mmu[1][3] == Seeds[9] && Out.Mmu[1][4] == Seeds[10] &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Running == FALSE,
    "vdec0 probe mode 1: st 0x%08lx result 0x%08x stage %lu hwid 0x%08x mmu %08x %08x %08x %08x %08x / "
    "%08x %08x %08x %08x %08x, running %lu", st, Out.Result, Out.FailStage, Out.HwId,
    Out.Mmu[0][0], Out.Mmu[0][1], Out.Mmu[0][2], Out.Mmu[0][3], Out.Mmu[0][4],
    Out.Mmu[1][0], Out.Mmu[1][1], Out.Mmu[1][2], Out.Mmu[1][3], Out.Mmu[1][4],
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Running);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- K. 编码核：结果快照（核 0 与核 1 窗口）与两核下电链 ----------------------------------------------
static ULONG64 g_Venc0Pa;
static ULONG64 g_Venc0MmuPa;
static ULONG64 g_Venc1Pa;
static ULONG64 g_Venc1MmuPa;

static BOOLEAN VidPwrVencWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Core = (ULONG)(ULONG_PTR)Ctx;
  ULONG64 CorePa = (Core != 0u) ? g_Venc1Pa : g_Venc0Pa;
  ULONG64 MmuPa = (Core != 0u) ? g_Venc1MmuPa : g_Venc0MmuPa;
  ULONG G;

  if (Width != 4u) {
    kshim_fail("MMIO", "venc%lu: a %lu-byte access at 0x%08llx", Core, (ULONG)Width,
               (unsigned long long)(Pa - CorePa));
  }
  if (Pa >= MmuPa && Pa < MmuPa + 0x80ull) {
    ULONG Off = (ULONG)(Pa - MmuPa);

    for (G = 0u; G < 2u; G++) {
      ULONG Base = (G == 0u) ? 0x00u : 0x40u;

      if (Off == Base + RKG_VID_MMU_DTE_ADDR) {
        kshim_mmio_poke32(Pa, (ULONG)Value & RKG_VID_MMU_DTE_RD_MASK);
        return FALSE;
      }
      if (Off == Base + RKG_VID_MMU_COMMAND) {
        VidPwrMmuCmdAt(MmuPa + Base, (ULONG)Value);
        return FALSE;
      }
    }
    kshim_mmio_poke32(Pa, (ULONG)Value);
    return FALSE;
  }
  kshim_mmio_poke32(Pa, (ULONG)Value);
  return FALSE;
}

static volatile UCHAR *VidPwrVencAttach(PGPU_DEVICE Dev, ULONG Core)
{
  volatile UCHAR *Win;
  volatile UCHAR *Mmu;

  if (Core == 0u) {
    g_Venc0Pa = RKG_VID_WIN_VENC0_PHYS;
    g_Venc0MmuPa = RKG_VID_WIN_VENC0_MMU_PHYS;
    Win = kshim_mmio_add("venc0", g_Venc0Pa, RKG_VID_WIN_VENC0_LEN, NULL, VidPwrVencWrite, NULL);
    Mmu = kshim_mmio_add("venc0mmu", g_Venc0MmuPa, RKG_VID_WIN_VENC0_MMU_LEN, NULL, VidPwrVencWrite, NULL);
    kshim_mmio_poke32(g_Venc0Pa + RKG_VID_VENC_CORE_ID, 0x56454E43u);
    Dev->Vid->Venc0 = Win;
    Dev->Vid->Venc0Len = RKG_VID_WIN_VENC0_LEN;
    Dev->Vid->Venc0Phys.QuadPart = (LONGLONG)g_Venc0Pa;
    Dev->Vid->HaveVenc0 = TRUE;
    Dev->Vid->Venc0Mmu = Mmu;
    Dev->Vid->Venc0MmuLen = RKG_VID_WIN_VENC0_MMU_LEN;
    Dev->Vid->Venc0MmuPhys.QuadPart = (LONGLONG)g_Venc0MmuPa;
    Dev->Vid->HaveVenc0Mmu = TRUE;
    Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Enable = 1u;
  } else {
    g_Venc1Pa = RKG_VID_WIN_VENC1_PHYS;
    g_Venc1MmuPa = RKG_VID_WIN_VENC1_MMU_PHYS;
    Win = kshim_mmio_add("venc1", g_Venc1Pa, RKG_VID_WIN_VENC1_LEN, NULL, VidPwrVencWrite, (PVOID)(ULONG_PTR)1);
    Mmu = kshim_mmio_add("venc1mmu", g_Venc1MmuPa, RKG_VID_WIN_VENC1_MMU_LEN, NULL, VidPwrVencWrite,
                         (PVOID)(ULONG_PTR)1);
    kshim_mmio_poke32(g_Venc1Pa + RKG_VID_VENC_CORE_ID, 0x56454E44u);
    Dev->Vid->Venc1 = Win;
    Dev->Vid->Venc1Len = RKG_VID_WIN_VENC1_LEN;
    Dev->Vid->Venc1Phys.QuadPart = (LONGLONG)g_Venc1Pa;
    Dev->Vid->HaveVenc1 = TRUE;
    Dev->Vid->Venc1Mmu = Mmu;
    Dev->Vid->Venc1MmuLen = RKG_VID_WIN_VENC1_MMU_LEN;
    Dev->Vid->Venc1MmuPhys.QuadPart = (LONGLONG)g_Venc1MmuPa;
    Dev->Vid->HaveVenc1Mmu = TRUE;
    Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Enable = 1u;
  }
  return Win;
}

static VOID TestVencResultSnap(VOID)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  rkgpu_video_enc_result Out;
  ULONG64 Core;
  uint32_t Isr = 0x5A5A1234u;
  const uint32_t Raw[17] = {
    0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u, 0x55555555u, 0x66666666u, 0x77777777u, 0x88888888u,
    0x99999999u, 0xAAAAAAAAu, 0xBBBBBBBBu, 0xCCCCCCCCu, 0xDDDDDDDDu, 0xEEEEEEEEu, 0x01020304u, 0x05060708u,
    0x090A0B0Cu,
  };

  KmdCaseBegin("venc result snapshots read core 0/1 windows or report no read");
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrVencAttach(Dev, 0u);
  (VOID)VidPwrVencAttach(Dev, 1u);
  Core = g_Venc0Pa;
  kshim_mmio_poke32(Core + RKG_VID_VENC_CORE_STATUS, Raw[0]);
  kshim_mmio_poke32(Core + 0x4000u, Raw[1]);
  kshim_mmio_poke32(Core + 0x4004u, Raw[2]);
  kshim_mmio_poke32(Core + 0x4008u, Raw[3]);
  kshim_mmio_poke32(Core + 0x400Cu, Raw[4]);
  kshim_mmio_poke32(Core + 0x4020u, Raw[5]);
  kshim_mmio_poke32(Core + 0x402Cu, Raw[6]);
  kshim_mmio_poke32(Core + 0x4030u, Raw[7]);
  kshim_mmio_poke32(Core + 0x4034u, Raw[8]);
  kshim_mmio_poke32(Core + 0x4100u, Raw[9]);
  kshim_mmio_poke32(Core + 0x4104u, Raw[10]);
  kshim_mmio_poke32(Core + 0x4108u, Raw[11]);
  kshim_mmio_poke32(Core + 0x410Cu, Raw[12]);
  kshim_mmio_poke32(Core + 0x4110u, Raw[13]);
  kshim_mmio_poke32(Core + 0x4114u, Raw[14]);
  kshim_mmio_poke32(Core + 0x4118u, Raw[15]);
  kshim_mmio_poke32(Core + 0x411Cu, Raw[16]);
  Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running = TRUE;
  RtlZeroMemory(&Out, sizeof(Out));
  RkgVidVencResultSnap(Dev, 321u, RKGPU_VID_ENC_RD_DONE, 1u, &Isr, &Out);
  KCHECK(Out.ReadOk == 1u && Out.Status == Isr && Out.BsBytes == Raw[1] && Out.BsHigh == Raw[2] &&
    Out.SseLow == Raw[3] && Out.QpSum == Raw[4] && Out.EncState == Raw[5] && Out.BsPtr == Raw[6] &&
    Out.BusStatus == Raw[7] && Out.Slices == Raw[8] && Out.PnumP64 == Raw[9] && Out.PnumP32 == Raw[10] &&
    Out.PnumP16 == Raw[11] && Out.PnumP8 == Raw[12] && Out.PnumI32 == Raw[13] && Out.PnumI16 == Raw[14] &&
    Out.PnumI8 == Raw[15] && Out.PnumI4 == Raw[16] && Out.Fence == 321u &&
    Out.Verdict == RKGPU_VID_ENC_RD_DONE &&
    Out.Size == (uint32_t)sizeof(Out) && Out.Version == RKGPU_VIDEO_ENC_RESULT_VERSION,
    "venc0 result snapshot: readOk %u status 0x%08x (want isr 0x%08x) bs 0x%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x "
    "pnum %08x %08x %08x %08x %08x %08x %08x %08x fence %u verdict %u size %u version %u",
    Out.ReadOk, Out.Status, Isr, Out.BsBytes, Out.BsHigh, Out.SseLow, Out.QpSum, Out.EncState, Out.BsPtr,
    Out.BusStatus, Out.Slices, Out.PnumP64, Out.PnumP32, Out.PnumP16, Out.PnumP8, Out.PnumI32, Out.PnumI16,
    Out.PnumI8, Out.PnumI4, Out.Fence, Out.Verdict, Out.Size, Out.Version);

  // 没有 ISR 保存的状态时读回窗口原有的 0x02C；核 1 用核 1 的窗口与自己的 Running
  kshim_mmio_poke32(g_Venc1Pa + RKG_VID_VENC_CORE_STATUS, Raw[0]);
  kshim_mmio_poke32(g_Venc1Pa + 0x4000u, Raw[1]);
  Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Running = TRUE;
  RtlZeroMemory(&Out, sizeof(Out));
  RkgVidVenc1ResultSnap(Dev, 322u, RKGPU_VID_ENC_RD_FAIL, 1u, NULL, &Out);
  KCHECK(Out.ReadOk == 1u && Out.Status == Raw[0] && Out.BsBytes == Raw[1] && Out.Fence == 322u &&
    Out.Verdict == RKGPU_VID_ENC_RD_FAIL,
    "venc1 result snapshot reads raw 0x02c when IsrStatus is NULL: readOk %u status 0x%08x (want 0x%08x)",
    Out.ReadOk, Out.Status, Raw[0]);

  // Read=0 / Running=FALSE / 窗口为空：十七个数为 0、ReadOk=0
  RtlZeroMemory(&Out, sizeof(Out));
  RkgVidVencResultSnap(Dev, 7u, RKGPU_VID_ENC_RD_DONE, 0u, &Isr, &Out);
  KCHECK(Out.ReadOk == 0u && Out.Status == 0u && Out.BsBytes == 0u && Out.PnumI4 == 0u && Out.Fence == 7u &&
    Out.Verdict == RKGPU_VID_ENC_RD_DONE && Out.Size == (uint32_t)sizeof(Out),
    "venc result Read=0 fills zeros: readOk %u status 0x%08x bs 0x%08x pnumI4 0x%08x fence %u",
    Out.ReadOk, Out.Status, Out.BsBytes, Out.PnumI4, Out.Fence);
  Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running = FALSE;
  RtlZeroMemory(&Out, sizeof(Out));
  RkgVidVencResultSnap(Dev, 8u, RKGPU_VID_ENC_RD_DONE, 1u, &Isr, &Out);
  KCHECK(Out.ReadOk == 0u && Out.Status == 0u && Out.BsBytes == 0u,
    "venc result Running=FALSE fills zeros: readOk %u status 0x%08x bs 0x%08x",
    Out.ReadOk, Out.Status, Out.BsBytes);
  Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running = TRUE;
  Dev->Vid->Venc0 = NULL;
  RtlZeroMemory(&Out, sizeof(Out));
  RkgVidVencResultSnap(Dev, 9u, RKGPU_VID_ENC_RD_DONE, 1u, &Isr, &Out);
  KCHECK(Out.ReadOk == 0u && Out.Status == 0u && Out.BsBytes == 0u,
    "venc result Win=NULL fills zeros: readOk %u status 0x%08x bs 0x%08x",
    Out.ReadOk, Out.Status, Out.BsBytes);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVencLifeDown(VOID)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  ULONG mark;

  // 核 0
  KmdCaseBegin("venc core 0 LifeDown clears masks, closes paging, powers off and logs");
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrVencAttach(Dev, 0u);
  Dev->Vid->EncOn = TRUE;
  Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State = RKG_VID_ST_OK;
  Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Enable = 1u;
  Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running = TRUE;
  mark = KmdLogMark();
  RkgVidVencLifeDown(Dev);
  KCHECK(Dev->Vid->EncOn == FALSE && Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_VENC0].DownCount == 1u &&
    Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State == RKG_VID_ST_OK &&
    (VidPwrPeek(g_Venc0MmuPa + RKG_VID_MMU_INT_MASK) == 0u) &&
    (VidPwrPeek(g_Venc0MmuPa + 0x40u + RKG_VID_MMU_INT_MASK) == 0u) &&
    (VidPwrPeek(g_Venc0MmuPa + RKG_VID_MMU_DTE_ADDR) == 0u) &&
    (VidPwrPeek(g_Venc0MmuPa + 0x40u + RKG_VID_MMU_DTE_ADDR) == 0u) &&
    (VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) & RKG_VID_VENC0_PWR_BIT) != 0u &&
    KmdLogFind(mark, "video: venc power-off chain done: hwid 0x") != NULL,
    "venc0 down: EncOn %u running %u down %lu state %lu mask %08x/%08x dte %08x/%08x pwr 0x%08x log %s",
    Dev->Vid->EncOn, Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running, Dev->Vid->Unit[RKG_VID_UNIT_VENC0].DownCount,
    Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State,
    VidPwrPeek(g_Venc0MmuPa + RKG_VID_MMU_INT_MASK), VidPwrPeek(g_Venc0MmuPa + 0x40u + RKG_VID_MMU_INT_MASK),
    VidPwrPeek(g_Venc0MmuPa + RKG_VID_MMU_DTE_ADDR), VidPwrPeek(g_Venc0MmuPa + 0x40u + RKG_VID_MMU_DTE_ADDR),
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR),
    KmdLogFind(mark, "video: venc power-off chain done") ? "present" : "missing");
  VidPwrRigDown(&R);
  KmdCaseEnd();

  // 核 1
  KmdCaseBegin("venc core 1 LifeDown clears masks, closes paging, powers off and logs");
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrVencAttach(Dev, 0u);
  (VOID)VidPwrVencAttach(Dev, 1u);
  Dev->Vid->Enc1On = TRUE;
  Dev->Vid->Unit[RKG_VID_UNIT_VENC1].State = RKG_VID_ST_OK;
  Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Enable = 1u;
  Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Running = TRUE;
  mark = KmdLogMark();
  RkgVidVenc1LifeDown(Dev);
  KCHECK(Dev->Vid->Enc1On == FALSE && Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_VENC1].DownCount == 1u &&
    Dev->Vid->Unit[RKG_VID_UNIT_VENC1].State == RKG_VID_ST_OK &&
    (VidPwrPeek(g_Venc1MmuPa + RKG_VID_MMU_INT_MASK) == 0u) &&
    (VidPwrPeek(g_Venc1MmuPa + 0x40u + RKG_VID_MMU_INT_MASK) == 0u) &&
    (VidPwrPeek(g_Venc1MmuPa + RKG_VID_MMU_DTE_ADDR) == 0u) &&
    (VidPwrPeek(g_Venc1MmuPa + 0x40u + RKG_VID_MMU_DTE_ADDR) == 0u) &&
    (VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) & RKG_VID_VENC1_PWR_BIT) != 0u &&
    KmdLogFind(mark, "video: venc1 power-off chain done (chains up") != NULL,
    "venc1 down: Enc1On %u running %u down %lu state %lu mask %08x/%08x dte %08x/%08x pwr 0x%08x log %s",
    Dev->Vid->Enc1On, Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Running, Dev->Vid->Unit[RKG_VID_UNIT_VENC1].DownCount,
    Dev->Vid->Unit[RKG_VID_UNIT_VENC1].State,
    VidPwrPeek(g_Venc1MmuPa + RKG_VID_MMU_INT_MASK), VidPwrPeek(g_Venc1MmuPa + 0x40u + RKG_VID_MMU_INT_MASK),
    VidPwrPeek(g_Venc1MmuPa + RKG_VID_MMU_DTE_ADDR), VidPwrPeek(g_Venc1MmuPa + 0x40u + RKG_VID_MMU_DTE_ADDR),
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR),
    KmdLogFind(mark, "video: venc1 power-off chain done") ? "present" : "missing");
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- L. vdec1 链路：ChainUp 上电（软复位、分页、INT_MASK、RstInit）与 LifeDown 下电 -------------------------
static ULONG64 g_Vdec1Pa;

static BOOLEAN VidPwrVdec1Write(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - g_Vdec1Pa);
  ULONG Val = (ULONG)Value;
  ULONG G;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "vdec1: a %lu-byte access at 0x%03x", (ULONG)Width, Off);
  }
  if (Off == RKG_VID_VDEC1_SOFT) {
    kshim_mmio_poke32(Pa, Val);
    if ((Val & RKG_VID_VDEC1_SOFT_EN) != 0u) {
      kshim_mmio_poke32(g_Vdec1Pa + RKG_VID_VDEC1_RSTS,
                        VidPwrPeek(g_Vdec1Pa + RKG_VID_VDEC1_RSTS) | RKG_VID_VDEC1_SOFT_RDY);
    }
    return FALSE;
  }
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    ULONG Base = RkgVidMmuBase[G];

    if (Off == Base + RKG_VID_MMU_DTE_ADDR) {
      kshim_mmio_poke32(Pa, Val & RKG_VID_MMU_DTE_RD_MASK);
      return FALSE;
    }
    if (Off == Base + RKG_VID_MMU_COMMAND) {
      VidPwrMmuCmdAt(g_Vdec1Pa + Base, Val);
      return FALSE;
    }
  }
  kshim_mmio_poke32(Pa, Val);
  return FALSE;
}

static volatile UCHAR *VidPwrVdec1Attach(PGPU_DEVICE Dev)
{
  volatile UCHAR *Win;

  g_Vdec1Pa = RKG_VID_WIN_VDEC1_PHYS;
  Win = kshim_mmio_add("vdec1", g_Vdec1Pa, RKG_VID_WIN_VDEC1_LEN, NULL, VidPwrVdec1Write, NULL);
  kshim_mmio_poke32(g_Vdec1Pa + RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID], 0x5381F105u);
  Dev->Vid->Vdec1 = Win;
  Dev->Vid->Vdec1Len = RKG_VID_WIN_VDEC1_LEN;
  Dev->Vid->Vdec1Phys.QuadPart = (LONGLONG)g_Vdec1Pa;
  Dev->Vid->HaveVdec1 = TRUE;
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Enable = 1u;
  return Win;
}

static VOID TestVdec1LifeUpDown(VOID)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  const RKG_VID_UNIT_DESC *U;
  uint32_t Dte = RkgVidMmuEnt(VIDPWR_DIR_PA, RKG_VID_MMU_ENT_VALID);
  BOOLEAN up;
  ULONG mark;

  KmdCaseBegin("vdec1 ChainUp brings the unit up and LifeDown powers it off cleanly");
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrVdec1Attach(Dev);
  U = RkgVidUnitDescOf(RKG_VID_UNIT_VDEC1);
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].State = RKG_VID_ST_OK;
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running = FALSE;
  mark = KmdLogMark();
  up = (U != NULL && U->ChainUp != NULL) ? U->ChainUp(Dev) : FALSE;
  KCHECK(up != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running != FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].UpCount == 1u &&
    (Dev->Vid->VdpuRefs & RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC1)) != 0u &&
    (VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_STATUS) & RKG_VID_MMU_ST_PAGING) != 0u &&
    (VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_STATUS) & RKG_VID_MMU_ST_PAGING) != 0u &&
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_DTE_ADDR) == (Dte & RKG_VID_MMU_DTE_RD_MASK) &&
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_DTE_ADDR) == (Dte & RKG_VID_MMU_DTE_RD_MASK) &&
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_INT_MASK) == RKG_VID_IRQ_MASK_ON &&
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_INT_MASK) == RKG_VID_IRQ_MASK_ON &&
    KmdLogFind(mark, "video: vdec1 power-on chain done: hwid 0x5381f105") != NULL,
    "vdec1 up: ChainUp %u running %u upCount %lu refs 0x%04lx status %08x/%08x dte %08x/%08x mask %08x/%08x log %s",
    (UINT)up, Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running, Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].UpCount,
    Dev->Vid->VdpuRefs,
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_STATUS),
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_STATUS),
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_DTE_ADDR),
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_DTE_ADDR),
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_INT_MASK),
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_INT_MASK),
    KmdLogFind(mark, "video: vdec1 power-on chain done") ? "present" : "missing");

  mark = KmdLogMark();
  RkgVidVdec1LifeDown(Dev);
  KCHECK(Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].DownCount == 1u &&
    Dev->Vid->VdpuRefs == 0u &&
    (VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_STATUS) & RKG_VID_MMU_ST_PAGING) == 0u &&
    (VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_STATUS) & RKG_VID_MMU_ST_PAGING) == 0u &&
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_DTE_ADDR) == 0u &&
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_DTE_ADDR) == 0u &&
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_INT_MASK) == 0u &&
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_INT_MASK) == 0u &&
    (VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR) & RKG_VID_VDEC1_PWR_BIT) != 0u &&
    KmdLogFind(mark, "video: vdec1 power-off chain done (chains up 1, down 1") != NULL,
    "vdec1 down: running %u downCount %lu refs 0x%04lx status %08x/%08x dte %08x/%08x mask %08x/%08x pwr 0x%08x log %s",
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running, Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].DownCount,
    Dev->Vid->VdpuRefs,
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_STATUS),
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_STATUS),
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_DTE_ADDR),
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_DTE_ADDR),
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[0] + RKG_VID_MMU_INT_MASK),
    VidPwrPeek(g_Vdec1Pa + RkgVidMmuBase[1] + RKG_VID_MMU_INT_MASK),
    VidPwrPeek(VIDPWR_PMU_PA + RKG_VID_PMU_PWR),
    KmdLogFind(mark, "video: vdec1 power-off chain done") ? "present" : "missing");
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- M. 序列起点落盘按 RkgVidSeqSyncPersist：运行期按需切换一律异步（含第 1 次），冷启动/非运行期同步写穿 ----
#define VIDPWR_PERSIST_POWERON    0u
#define VIDPWR_PERSIST_POWEROFF   1u
#define VIDPWR_PERSIST_VDPUGET    2u
#define VIDPWR_PERSIST_VDPUPUT    3u
#define VIDPWR_PERSIST_VDEC1UP    4u
#define VIDPWR_PERSIST_VENC1UP    5u
#define VIDPWR_PERSIST_VENC0RST   6u
#define VIDPWR_PERSIST_IEP2UP     7u
#define VIDPWR_PERSIST_IEP2DOWN   8u
#define VIDPWR_PERSIST_IEP2UNWIND 9u
#define VIDPWR_PERSIST_IEP2RST    10u
#define VIDPWR_PERSIST_JPEGE0UP   11u
#define VIDPWR_PERSIST_JPEGE0DOWN 12u
#define VIDPWR_PERSIST_JPEGE0RST  13u
#define VIDPWR_PERSIST_RGA0UP     14u
#define VIDPWR_PERSIST_RGA0DOWN   15u
#define VIDPWR_PERSIST_RGA0RST    16u
#define VIDPWR_PERSIST_AV1UP      17u
#define VIDPWR_PERSIST_V121UP     18u
#define VIDPWR_PERSIST_JPGDUP     19u

static const char *const k_persistNames[] = {
  "RkgVidUnitPowerOn", "RkgVidUnitPowerOff", "RkgVidVdpuGet",
  "RkgVidVdpuPut", "RkgVidVdec1LifeUp", "RkgVidVenc1LifeUp",
  "RkgVidVencReset",
  "RkgVidIep2ChainUp", "RkgVidIep2ChainDown", "RkgVidIep2ChainUp(unwind)",
  "RkgVidIep2Reset",
  "vidJpe0ChainUp", "vidJpe0ChainDown", "RkgVidJpegeReset",
  "vidRga0ChainUp", "vidRga0ChainDown", "RkgVidRga3Reset",
  "RkgVidAv1LifeUp",
  "vidV121ChainUp", "vidJpgdChainUp",
};

static DRIVER_OBJECT g_VidPwrPersistDrv;

// 在独立用例（独立装置，KmdCaseEnd 清 MMIO 窗口）上按一种 RTPM 模式调用一条入口，核对同步落盘计数
static VOID vidPwrPersistCheck(const char *Name, LONG Switching, LONG Quiet, ULONG Kind, BOOLEAN Sync)
{
  static const WCHAR kSvcPath[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  UNICODE_STRING SvcPath;
  ULONG creates;
  BOOLEAN chainOk = TRUE;

  KmdCaseBegin(Name);
  // LiveLog=1：同步 GpuLogPersist 每次都试开写穿文件，落到 KmdLogWatch/KmdLogCreates 的桩计数上
  KmdRegEnable(TRUE);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"LiveLog", 1u);
  memset(&g_VidPwrPersistDrv, 0, sizeof(g_VidPwrPersistDrv));
  RtlInitUnicodeString(&SvcPath, kSvcPath);
  GpuLogInit(&g_VidPwrPersistDrv, &SvcPath);
  VidPwrRigUp(&R);
  Dev = R.Dev;
  InterlockedExchange(&Dev->Vid->RtpmSwitching, Switching);
  InterlockedExchange(&Dev->Vid->RtpmQuiet, Quiet);
  // D 行诊断记录的省略判据（两个标志同时置上）与同步写穿判据（只看 RtpmSwitching）分开核对：
  //   运行期第 1 次切换 RtpmSwitching=1/RtpmQuiet=0：Quiet=0（保留 D 行），SyncPersist=0（异步）
  //   运行期第 2 次起静默切换 RtpmSwitching=1/RtpmQuiet=1：Quiet=1（省略 D 行），SyncPersist=0（异步）
  //   冷启动/非运行期 RtpmSwitching=0：SyncPersist=1（同步写穿）
  KCHECK(RkgVidSeqQuiet(Dev) == (((Switching != 0) && (Quiet != 0)) ? 1u : 0u) &&
    RkgVidSeqSyncPersist(Dev) == ((Switching == 0) ? 1u : 0u),
    "%s mode (switching=%ld quiet=%ld): RkgVidSeqQuiet %u, RkgVidSeqSyncPersist %u",
    k_persistNames[Kind], Switching, Quiet, RkgVidSeqQuiet(Dev), RkgVidSeqSyncPersist(Dev));
  RtlZeroMemory(&Fail, sizeof(Fail));
  RtlZeroMemory(&Roll, sizeof(Roll));
  switch (Kind) {
  case VIDPWR_PERSIST_POWERON:
    VidPwrPmuBit(RKG_VID_PMU_REPAIR, 9u, 1u);       // 公共段已上电（判定第 2 项）
    VidPwrPmuBit(RKG_VID_PMU_IDLE, 8u, 0u);         // 公共段总线已撤出空闲
    KmdLogWatch(NULL);
    (VOID)RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_IEP2, &Fail, &Roll);
    break;
  case VIDPWR_PERSIST_POWEROFF:
    KmdLogWatch(NULL);
    (VOID)RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_IEP2, 0u, &Fail);
    break;
  case VIDPWR_PERSIST_VDPUGET:
    KmdLogWatch(NULL);
    (VOID)RkgVidVdpuGet(Dev, RKG_VID_UNIT_VDEC1, &Fail, &Roll);
    break;
  case VIDPWR_PERSIST_VDPUPUT:
    Dev->Vid->VdpuRefs = RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC1);
    KmdLogWatch(NULL);
    (VOID)RkgVidVdpuPut(Dev, RKG_VID_UNIT_VDEC1, &Fail);
    break;
  case VIDPWR_PERSIST_VDEC1UP:
    (VOID)VidPwrVdec1Attach(Dev);
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].State = RKG_VID_ST_OK;
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running = FALSE;
    KmdLogWatch(NULL);
    RkgVidVdec1LifeUp(Dev);
    break;
  case VIDPWR_PERSIST_VENC1UP:
    (VOID)VidPwrVencAttach(Dev, 0u);
    (VOID)VidPwrVencAttach(Dev, 1u);
    Dev->Vid->EncOn = TRUE;
    Dev->Vid->Unit[RKG_VID_UNIT_VENC1].State = RKG_VID_ST_OK;
    Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Running = FALSE;
    VidPwrPmuBit(RKG_VID_PMU_REPAIR, 5u, 1u);       // 核 0 已上电
    VidPwrPmuBit(RKG_VID_PMU_IDLE, 4u, 0u);         // 核 0 不在空闲
    KmdLogWatch(NULL);
    RkgVidVenc1LifeUp(Dev);
    break;
  case VIDPWR_PERSIST_VENC0RST:
    (VOID)VidPwrVencAttach(Dev, 0u);
    Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State = RKG_VID_ST_OK;
    Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running = FALSE;
    VidPwrPmuBit(RKG_VID_PMU_REPAIR, 5u, 1u);       // 核 0 已上电
    VidPwrPmuBit(RKG_VID_PMU_IDLE, 4u, 0u);         // 核 0 不在空闲
    KmdLogWatch(NULL);
    (VOID)RkgVidVencReset(Dev, &Fail, NULL);
    break;
  case VIDPWR_PERSIST_IEP2UP:
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;
    RkgLockAcquire(&Dev->CtlLock);
    KmdLogWatch(NULL);
    chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2)->ChainUp(Dev);
    RkgLockRelease(&Dev->CtlLock);
    KCHECK(chainOk != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE,
      "IEP2 ChainUp must finish cleanly before checking persist count: ok %u run %u",
      (UINT)chainOk, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running);
    break;
  case VIDPWR_PERSIST_IEP2DOWN:
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;
    RkgLockAcquire(&Dev->CtlLock);
    chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2)->ChainUp(Dev);
    KCHECK(chainOk != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE,
      "IEP2 setup ChainUp failed: ok %u run %u", (UINT)chainOk, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running);
    KmdLogWatch(NULL);
    chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2)->ChainDown(Dev);
    RkgLockRelease(&Dev->CtlLock);
    KCHECK(chainOk != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE,
      "IEP2 ChainDown must finish cleanly before checking persist count: ok %u run %u",
      (UINT)chainOk, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running);
    break;
  case VIDPWR_PERSIST_IEP2UNWIND:
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;
    // 版本号非 2.x：第 6 步通路核对失败进入 Unwind -> vidIep2UnitPowerOff(EVEN_BROKEN)，错误回退必须保持同步落盘
    kshim_mmio_poke32(VIDPWR_IEP2_PA + RKG_VID_IEP2_VERSION, 0x00000000u);
    RkgLockAcquire(&Dev->CtlLock);
    KmdLogWatch(NULL);
    chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2)->ChainUp(Dev);
    RkgLockRelease(&Dev->CtlLock);
    KCHECK(chainOk == FALSE && Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE,
      "IEP2 unwind ChainUp must fail at version check: ok %u run %u",
      (UINT)chainOk, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running);
    break;
  case VIDPWR_PERSIST_IEP2RST:
    Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Enable = 1u;
    RkgLockAcquire(&Dev->CtlLock);
    chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2)->ChainUp(Dev);
    KCHECK(chainOk != FALSE, "IEP2 setup ChainUp before reset failed");
    KmdLogWatch(NULL);
    (VOID)RkgVidIep2Reset(Dev, NULL, &Fail, NULL, NULL);
    RkgLockRelease(&Dev->CtlLock);
    break;
  case VIDPWR_PERSIST_JPEGE0UP:
  case VIDPWR_PERSIST_JPEGE0DOWN:
  case VIDPWR_PERSIST_JPEGE0RST:
  {
    volatile UCHAR *Jpe;
    g_JpegePa = RKG_VID_WIN_JPEGE_PHYS;
    g_JpegeOffStuck = FALSE;
    Jpe = kshim_mmio_add("jpege", g_JpegePa, RKG_VID_WIN_JPEGE_LEN, NULL, VidPwrJpegeWrite, NULL);
    Dev->Vid->Jpege = Jpe;
    Dev->Vid->JpegeLen = RKG_VID_WIN_JPEGE_LEN;
    Dev->Vid->JpegePhys.QuadPart = (LONGLONG)g_JpegePa;
    Dev->Vid->HaveJpege = TRUE;
    Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Enable = 1u;
    RkgLockAcquire(&Dev->CtlLock);
    if (Kind == VIDPWR_PERSIST_JPEGE0UP) {
      KmdLogWatch(NULL);
      chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_JPEGE0)->ChainUp(Dev);
      KCHECK(chainOk != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Running != FALSE,
        "JPEGE0 ChainUp must finish cleanly: ok %u run %u",
        (UINT)chainOk, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Running);
    } else if (Kind == VIDPWR_PERSIST_JPEGE0DOWN) {
      chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_JPEGE0)->ChainUp(Dev);
      KCHECK(chainOk != FALSE, "JPEGE0 setup ChainUp failed");
      KmdLogWatch(NULL);
      chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_JPEGE0)->ChainDown(Dev);
      KCHECK(chainOk != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Running == FALSE,
        "JPEGE0 ChainDown must finish cleanly: ok %u run %u",
        (UINT)chainOk, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Running);
    } else {
      chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_JPEGE0)->ChainUp(Dev);
      KCHECK(chainOk != FALSE, "JPEGE0 setup ChainUp before reset failed");
      KmdLogWatch(NULL);
      (VOID)RkgVidJpegeReset(Dev, 0u, NULL, &Fail, NULL);
    }
    RkgLockRelease(&Dev->CtlLock);
    break;
  }
  case VIDPWR_PERSIST_RGA0UP:
  case VIDPWR_PERSIST_RGA0DOWN:
  case VIDPWR_PERSIST_RGA0RST:
  {
    volatile UCHAR *Rga0;
    g_Rga0Pa = RKG_VID_WIN_RGA30_PHYS;
    Rga0 = kshim_mmio_add("rga0", g_Rga0Pa, RKG_VID_WIN_RGA30_LEN, NULL, VidPwrRga0Write, NULL);
    kshim_mmio_poke32(g_Rga0Pa + RKG_VID_RGA3_VERSION, 0x30076831u);
    Dev->Vid->Rga30 = Rga0;
    Dev->Vid->Rga30Len = RKG_VID_WIN_RGA30_LEN;
    Dev->Vid->Rga30Phys.QuadPart = (LONGLONG)g_Rga0Pa;
    Dev->Vid->HaveRga30 = TRUE;
    Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Enable = 1u;
    RkgLockAcquire(&Dev->CtlLock);
    if (Kind == VIDPWR_PERSIST_RGA0UP) {
      KmdLogWatch(NULL);
      chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_RGA3_0)->ChainUp(Dev);
      KCHECK(chainOk != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Running != FALSE,
        "RGA0 ChainUp must finish cleanly: ok %u run %u",
        (UINT)chainOk, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Running);
    } else if (Kind == VIDPWR_PERSIST_RGA0DOWN) {
      chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_RGA3_0)->ChainUp(Dev);
      KCHECK(chainOk != FALSE, "RGA0 setup ChainUp failed");
      KmdLogWatch(NULL);
      chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_RGA3_0)->ChainDown(Dev);
      KCHECK(chainOk != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Running == FALSE,
        "RGA0 ChainDown must finish cleanly: ok %u run %u",
        (UINT)chainOk, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Running);
    } else {
      chainOk = RkgVidUnitDescOf(RKG_VID_UNIT_RGA3_0)->ChainUp(Dev);
      KCHECK(chainOk != FALSE, "RGA0 setup ChainUp before reset failed");
      KmdLogWatch(NULL);
      (VOID)RkgVidRga3Reset(Dev, 0u, NULL, &Fail, NULL);
    }
    RkgLockRelease(&Dev->CtlLock);
    break;
  }
  case VIDPWR_PERSIST_AV1UP:
  {
    volatile UCHAR *Vsi;
    (VOID)VidPwrVdec0Attach(Dev);
    (VOID)VidPwrAv1Attach(Dev, 0x12345678u, &Vsi);
    KmdLogWatch(NULL);
    RkgVidAv1LifeUp(Dev);
    KCHECK(Dev->Vid->Av1On != FALSE && Dev->Vid->Unit[RKG_VID_UNIT_AV1].Running != FALSE,
      "AV1 LifeUp must finish cleanly before checking persist count: on %u running %u state %lu",
      (UINT)Dev->Vid->Av1On, (UINT)Dev->Vid->Unit[RKG_VID_UNIT_AV1].Running, Dev->Vid->Unit[RKG_VID_UNIT_AV1].State);
    break;
  }
  case VIDPWR_PERSIST_V121UP:
  case VIDPWR_PERSIST_JPGDUP:
  {
    // VDPU121 与 rkjpegd 的上电链（运行时电源经 ChainUp 调 RkgVidV121LifeUp / RkgVidJpgdLifeUp）：资源表要带这两个
    //   单元的中断对，否则链在入口拒绝。链必须完整走完（第 6 步 v121-guard / 第 5 步通路核对之前的落盘一定执行过），
    //   这一段的同步写穿只可能来自那一步：别的落盘都走 RkgVidPersistForSeq 与执行器的同一判据
    ULONG Unit = (Kind == VIDPWR_PERSIST_V121UP) ? (ULONG)RKG_VID_UNIT_VDPU121 : (ULONG)RKG_VID_UNIT_JPEGD;

    Dev->Vid->IrqResCount = (ULONG)RKG_VID_IRQ_RES_JPEGD;
    if (Kind == VIDPWR_PERSIST_V121UP) {
      (VOID)VidPwrV121Attach(Dev);
    } else {
      (VOID)VidPwrJpgdAttach(Dev, 0xDB1F0005u);
    }
    Dev->Vid->Unit[Unit].State = RKG_VID_ST_OK;
    Dev->Vid->Unit[Unit].Running = FALSE;
    RkgLockAcquire(&Dev->CtlLock);
    KmdLogWatch(NULL);
    chainOk = RkgVidUnitDescOf(Unit)->ChainUp(Dev);
    RkgLockRelease(&Dev->CtlLock);
    KCHECK(chainOk != FALSE && Dev->Vid->Unit[Unit].Running != FALSE && Dev->Vid->Unit[Unit].UpCount == 1u,
      "%s must finish cleanly before checking persist count: ok %u run %u up %lu state %lu",
      k_persistNames[Kind], (UINT)chainOk, (UINT)Dev->Vid->Unit[Unit].Running, Dev->Vid->Unit[Unit].UpCount,
      Dev->Vid->Unit[Unit].State);
    break;
  }
  default:
    KmdLogWatch(NULL);
    break;
  }
  creates = KmdLogCreates();
  if (Sync != FALSE) {
    KCHECK(creates > 0u, "%s (switching=%ld quiet=%ld) must write synchronously: KmdLogCreates %lu (want > 0)",
           k_persistNames[Kind], Switching, Quiet, creates);
  } else {
    KCHECK(creates == 0u, "%s (switching=%ld quiet=%ld) must not write synchronously: KmdLogCreates %lu (want 0)",
           k_persistNames[Kind], Switching, Quiet, creates);
  }
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_IEP2);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_JPEGE0);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_RGA3_0);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDPU121);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_JPEGD);
  Dev->Vid->Vdpu121 = NULL;
  Dev->Vid->HaveVdpu121 = FALSE;
  Dev->Vid->Jpegd = NULL;
  Dev->Vid->HaveJpegd = FALSE;
  Dev->Vid->Jpege = NULL;
  Dev->Vid->JpegeLen = 0u;
  Dev->Vid->HaveJpege = FALSE;
  Dev->Vid->Rga30 = NULL;
  Dev->Vid->Rga30Len = 0u;
  Dev->Vid->HaveRga30 = FALSE;
  if (Kind == VIDPWR_PERSIST_AV1UP) {
    VidPwrAv1FreeDir(Dev);
  }
  VidPwrRigDown(&R);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"LiveLog", 0u);
  GpuLogInit(&g_VidPwrPersistDrv, &SvcPath);
  KmdCaseEnd();
}

static VOID TestVidpwrSeqPersist(VOID)
{
  // 1) 运行期首次按需切换（RtpmSwitching=1, RtpmQuiet=0，模拟 ToF0 == 0 && ToF1 == 0 的第一次 F1→F0/F0→F1）：
  //    绝不调用同步写穿磁盘 GpuLogPersist（KmdLogCreates == 0），同时 RkgVidSeqQuiet == 0（第 1 次的 D 行诊断记录未丢失，
  //    由 vidPwrPersistCheck 的判据核对）。覆盖 PowerOn / VdpuGet / Vdec1LifeUp / Av1LifeUp 等链
  vidPwrPersistCheck("vidpwr runtime-first persist async: power-on", 1, 0, VIDPWR_PERSIST_POWERON, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: power-off", 1, 0, VIDPWR_PERSIST_POWEROFF, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: vdpu get", 1, 0, VIDPWR_PERSIST_VDPUGET, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: vdpu put", 1, 0, VIDPWR_PERSIST_VDPUPUT, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: vdec1 life up", 1, 0, VIDPWR_PERSIST_VDEC1UP, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: venc1 life up", 1, 0, VIDPWR_PERSIST_VENC1UP, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: venc reset", 1, 0, VIDPWR_PERSIST_VENC0RST, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: iep2 chain up", 1, 0, VIDPWR_PERSIST_IEP2UP, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: iep2 chain down", 1, 0, VIDPWR_PERSIST_IEP2DOWN, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: jpege0 chain up", 1, 0, VIDPWR_PERSIST_JPEGE0UP, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: jpege0 chain down", 1, 0, VIDPWR_PERSIST_JPEGE0DOWN, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: rga0 chain up", 1, 0, VIDPWR_PERSIST_RGA0UP, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: rga0 chain down", 1, 0, VIDPWR_PERSIST_RGA0DOWN, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: av1 life up", 1, 0, VIDPWR_PERSIST_AV1UP, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: v121 chain up", 1, 0, VIDPWR_PERSIST_V121UP, FALSE);
  vidPwrPersistCheck("vidpwr runtime-first persist async: jpgd chain up", 1, 0, VIDPWR_PERSIST_JPGDUP, FALSE);

  // 2) 静默的运行期切换（RtpmSwitching=1 且 RtpmQuiet=1，第 2 次起）：RkgVidSeqQuiet == 1（省略 D 行），同样零同步写穿
  vidPwrPersistCheck("vidpwr seq-start persist async: power-on", 1, 1, VIDPWR_PERSIST_POWERON, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: power-off", 1, 1, VIDPWR_PERSIST_POWEROFF, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: vdpu get", 1, 1, VIDPWR_PERSIST_VDPUGET, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: vdpu put", 1, 1, VIDPWR_PERSIST_VDPUPUT, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: vdec1 life up", 1, 1, VIDPWR_PERSIST_VDEC1UP, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: venc1 life up", 1, 1, VIDPWR_PERSIST_VENC1UP, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: venc reset", 1, 1, VIDPWR_PERSIST_VENC0RST, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: iep2 chain up", 1, 1, VIDPWR_PERSIST_IEP2UP, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: iep2 chain down", 1, 1, VIDPWR_PERSIST_IEP2DOWN, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: jpege0 chain up", 1, 1, VIDPWR_PERSIST_JPEGE0UP, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: jpege0 chain down", 1, 1, VIDPWR_PERSIST_JPEGE0DOWN, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: rga0 chain up", 1, 1, VIDPWR_PERSIST_RGA0UP, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: rga0 chain down", 1, 1, VIDPWR_PERSIST_RGA0DOWN, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: v121 chain up", 1, 1, VIDPWR_PERSIST_V121UP, FALSE);
  vidPwrPersistCheck("vidpwr seq-start persist async: jpgd chain up", 1, 1, VIDPWR_PERSIST_JPGDUP, FALSE);

  // 3) 冷启动 / 非运行期首次切换（RtpmSwitching=0 且 RtpmQuiet=0）：所有上下电链入口照常同步写穿
  vidPwrPersistCheck("vidpwr seq-start persist sync: power-on", 0, 0, VIDPWR_PERSIST_POWERON, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: power-off", 0, 0, VIDPWR_PERSIST_POWEROFF, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: vdpu get", 0, 0, VIDPWR_PERSIST_VDPUGET, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: vdpu put", 0, 0, VIDPWR_PERSIST_VDPUPUT, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: vdec1 life up", 0, 0, VIDPWR_PERSIST_VDEC1UP, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: venc1 life up", 0, 0, VIDPWR_PERSIST_VENC1UP, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: venc reset", 0, 0, VIDPWR_PERSIST_VENC0RST, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: iep2 chain up", 0, 0, VIDPWR_PERSIST_IEP2UP, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: iep2 chain down", 0, 0, VIDPWR_PERSIST_IEP2DOWN, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: jpege0 chain up", 0, 0, VIDPWR_PERSIST_JPEGE0UP, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: jpege0 chain down", 0, 0, VIDPWR_PERSIST_JPEGE0DOWN, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: rga0 chain up", 0, 0, VIDPWR_PERSIST_RGA0UP, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: rga0 chain down", 0, 0, VIDPWR_PERSIST_RGA0DOWN, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: av1 life up", 0, 0, VIDPWR_PERSIST_AV1UP, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: v121 chain up", 0, 0, VIDPWR_PERSIST_V121UP, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist sync: jpgd chain up", 0, 0, VIDPWR_PERSIST_JPGDUP, TRUE);

  // 4) 同步写穿只看 RtpmSwitching：RtpmQuiet 单独置 1 而非运行期切换（RtpmSwitching=0）仍是冷启动同步写穿
  vidPwrPersistCheck("vidpwr seq-start persist needs switching off: quiet only", 0, 1, VIDPWR_PERSIST_POWERON, TRUE);
  vidPwrPersistCheck("vidpwr seq-start persist needs switching off: jpege0 quiet only", 0, 1, VIDPWR_PERSIST_JPEGE0UP, TRUE);

  // 5) 错误回退与独立复位路径：即使 RtpmSwitching=1 且 RtpmQuiet=1 仍保持同步写穿
  vidPwrPersistCheck("vidpwr error unwind stays sync: iep2 unwind", 1, 1, VIDPWR_PERSIST_IEP2UNWIND, TRUE);
  vidPwrPersistCheck("vidpwr reset stays sync: iep2 reset", 1, 1, VIDPWR_PERSIST_IEP2RST, TRUE);
  vidPwrPersistCheck("vidpwr reset stays sync: jpege0 reset", 1, 1, VIDPWR_PERSIST_JPEGE0RST, TRUE);
  vidPwrPersistCheck("vidpwr reset stays sync: rga0 reset", 1, 1, VIDPWR_PERSIST_RGA0RST, TRUE);
}

// ---- M. rtpm 真实上下电链：耗时经 vidRtpmUs，切换行经 vidRtpmLogSwitch ---------------
static VOID TestRtpmChainTiming(VOID)
{
  VIDPWR_RIG R;
  PGPU_DEVICE Dev;
  RKG_RTPM_TAB *Rp;
  ULONG K = MAXULONG;
  ULONG mark;
  ULONG64 t0, t1;
  uint32_t expectUp, expectDown;
  uint32_t tof0;
  BOOLEAN up, down;
  char line[256];

  KmdCaseBegin("rtpm NodeUp/NodeDown real chains measure elapsed time and log switch lines");
  VidPwrRigUp(&R);
  Dev = R.Dev;
  (VOID)VidPwrVdec0Attach(Dev);
  (VOID)VidPwrVdec1Attach(Dev);
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Enable = 1u;
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Enable = 1u;
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].State = RKG_VID_ST_OK;
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].State = RKG_VID_ST_OK;
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Running = FALSE;
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running = FALSE;
  RkgVidInflightReset(Dev);
  RkgVidRtpmInit(Dev);
  RkgVidRstInit(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  RkgVidNodesSet(Dev);
  uint32_t rep = 0u, disp = 0u, inv = 0u;
  uint32_t n = RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_DRIVER, RKG_RTPM_DISPLAY_OFF, &Dev->Vid->NodeTable,
                                   &rep, &disp, &inv, Dev->RtpmHub.Tab.Comp);
  RkgGpuRtpmCompMerge(Dev->GpuRtpm.Mode, &n, &rep, Dev->RtpmHub.Tab.Comp);
  Dev->Vid->RtpmMode = RKG_VID_RTPM_MODE_DRIVER;
  Dev->RtpmHub.Tab.Count = n;
  Dev->RtpmHub.Tab.Reported = rep;
  Rp = &Dev->RtpmHub.Tab;
  for (ULONG i = 1u; i < n; i++) {
    if (Rp->Comp[i].Node == RKG_VID_NODE_DECODE) K = i;
  }
  KCHECK(K != MAXULONG && Rp->Comp[K].StateCount >= 2u,
    "rtpm rig has decode component: K %lu count %u stateCount %u", K, n,
    (K != MAXULONG) ? Rp->Comp[K].StateCount : 0u);

  tof0 = Rp->Comp[K].ToF0;
  mark = KmdLogMark();
  t0 = kshim_clock_now();
  up = RkgVidRtpmNodeUp(Dev, K);
  t1 = kshim_clock_now();
  expectUp = (uint32_t)((t1 - t0) / 10ull);
  (VOID)RtlStringCchPrintfA(line, ARRAYSIZE(line),
    "video: rtpm: component %lu (node %lu VDPU381) F1 -> F0: ok in %lu us (runtime power)",
    K, (ULONG)Rp->Comp[K].Node, (ULONG)expectUp);
  KCHECK(up != FALSE && t1 > t0 && expectUp > 0u && Rp->Comp[K].Cur == RKG_VID_RTPM_F0 &&
    Rp->Comp[K].LastUpUs == expectUp && Rp->Comp[K].MaxUpUs >= expectUp && Rp->Comp[K].ToF0 == tof0 + 1u &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Running != FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running != FALSE &&
    KmdLogFind(mark, line) != NULL,
    "rtpm NodeUp times with vidRtpmUs: up %u ticks %llu expectUs %u lastUpUs %u maxUpUs %u cur %u toF0 %u (want %u) "
    "running %u/%u log '%s' %s", (UINT)up, (unsigned long long)(t1 - t0), expectUp, Rp->Comp[K].LastUpUs,
    Rp->Comp[K].MaxUpUs, Rp->Comp[K].Cur, Rp->Comp[K].ToF0, tof0 + 1u,
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Running, Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running, line,
    KmdLogFind(mark, line) ? "present" : "missing");

  mark = KmdLogMark();
  g_Vdec0WrStallUs = 123u;
  t0 = kshim_clock_now();
  down = RkgVidRtpmNodeDown(Dev, K);
  t1 = kshim_clock_now();
  g_Vdec0WrStallUs = 0u;
  expectDown = (uint32_t)((t1 - t0) / 10ull);
  (VOID)RtlStringCchPrintfA(line, ARRAYSIZE(line),
    "video: rtpm: component %lu (node %lu VDPU381) F0 -> F1: ok in %lu us (runtime power)",
    K, (ULONG)Rp->Comp[K].Node, (ULONG)expectDown);
  KCHECK(down != FALSE && t1 > t0 && expectDown > 0u && Rp->Comp[K].Cur == RKG_VID_RTPM_F1 &&
    Rp->Comp[K].LastDownUs == expectDown && Rp->Comp[K].ToF1 >= 1u &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Running == FALSE &&
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running == FALSE && Dev->Vid->VdpuRefs == 0u &&
    KmdLogFind(mark, line) != NULL,
    "rtpm NodeDown times with vidRtpmUs: down %u ticks %llu expectUs %u lastDownUs %u cur %u toF1 %u running %u/%u "
    "refs 0x%04lx log '%s' %s", (UINT)down, (unsigned long long)(t1 - t0), expectDown,
    Rp->Comp[K].LastDownUs, Rp->Comp[K].Cur, Rp->Comp[K].ToF1,
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Running, Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running,
    Dev->Vid->VdpuRefs, line, KmdLogFind(mark, line) ? "present" : "missing");

  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC1);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  RkgVidRtpmFree(Dev);
  VidPwrRigDown(&R);
  KmdCaseEnd();
}

// ---- N. 整卡复位与停止路径的运行时电源等待 ------------------------------------------------------------------------------
// 整卡复位只在一处等"切换中"：ResetFromTimeout 在取 HwGate 独占之前调 rtpm_hub.c 的 RkgRtpmHubTdrQuiesce，组件 0 与视频
//   两段按同一个截止时刻先后等本域的静默事件（RtpmHub.Quiet[]），按事件醒、不睡眠轮询。停止与拆除路径上组件 0 与视频各两段
//   等"已排队"仍按 GpuNowUs 的截止时刻每 1 ms 读一次，不按"轮数 × GpuSleepMs(1)"计。kshim 的 KeDelayExecutionThread 缺省按
//   请求的时长精确推进虚拟时钟；真机上按时钟中断取整（缺省 15.625 ms，KeQueryTimeIncrement 回的就是 kshim 的 KSHIM_TICK）。
//   下面的钩子在每次睡眠之后把时钟推到下一个节拍边界，复现真机的取整：按事件等的整卡复位两段不受它影响（两种时钟下读数
//   逐项相同），按睡眠轮询的写法会晚到下一个节拍边界；停止路径按轮数计的旧写法在这里放大到约 15.6 倍（1000 轮约 15.6 s）。
//   每个用例都在精确 1 ms 与 15.625 ms 节拍两种时钟下各跑一遍；起点先推 7 ms，截止时刻不落在节拍边界上。用例里的"切换中"
//   一律经 RkgRtpmSwitchingSet 置与清（定时器 DPC 里清也经它），静默事件因此与标志一致。
static BOOLEAN g_WaitTickRound;     // 1 = 睡眠按 15.625 ms 节拍取整

static VOID VidPwrWaitHook(VOID)
{
  if (g_WaitTickRound) {
    ULONG64 Tick = (ULONG64)KeQueryTimeIncrement();
    ULONG64 Rem = kshim_clock_now() % Tick;

    if (Rem != 0ull) {
      kshim_clock_advance_us((Tick - Rem) / 10ull);
    }
  }
}

static VOID VidPwrWaitBegin(PGPU_DEVICE Dev, BOOLEAN TickRound)
{
  UNREFERENCED_PARAMETER(Dev);
  g_WaitTickRound = TickRound;
  kshim_clock_advance_us(7000ull);
  kshim_delay_hook = VidPwrWaitHook;
}

static VOID VidPwrWaitEnd(VOID)
{
  kshim_delay_hook = NULL;
  g_WaitTickRound = FALSE;
}

// 毫秒（虚拟时钟的 100 ns 差值换算，只用于消息）
#define VIDPWR_MS(d100ns) ((unsigned long long)((d100ns) / 10000ull))

// 两段等满共用截止时刻时各自那一行 E 的特有文字：组件 0 一段写"shared adapter reset budget 3000 ms"，视频一段写
//   "the shared adapter reset budget of 3000 ms"；视频一段的 E 行都以下面的 VIDPWR_VID_E 开头
#define VIDPWR_GPU_SHARED_OUT "(shared adapter reset budget 3000 ms) and the component 0 switch to F"
#define VIDPWR_VID_SHARED_OUT "the shared adapter reset budget of 3000 ms (counted from the component 0 wait) is used up"
#define VIDPWR_VID_E          "a runtime power switch (component"

// 两段各自的进出时刻：登记表换成下面这张，两段照旧调真的 RkgGpuRtpmTdrWait / RkgVidRtpmTdrWait，只在前后记一次虚拟时钟
//   与调用次序（g_QsSeq：1 = 组件 0 一段，2 = 视频一段，按调用的先后排成两位十进制数）
static ULONG64 g_QsGpuIn, g_QsGpuOut, g_QsVidIn, g_QsVidOut, g_QsGpuDl, g_QsVidDl;
static ULONG   g_QsSeq;

static VOID VidPwrQsGpuWait(struct _GPU_DEVICE *Dev, ULONG64 DeadlineUs)
{
  g_QsSeq = g_QsSeq * 10u + 1u;
  g_QsGpuDl = DeadlineUs;
  g_QsGpuIn = KeQueryInterruptTime();
  RkgGpuRtpmTdrWait(Dev, DeadlineUs);
  g_QsGpuOut = KeQueryInterruptTime();
}

static VOID VidPwrQsVidWait(struct _GPU_DEVICE *Dev, ULONG64 DeadlineUs)
{
  g_QsSeq = g_QsSeq * 10u + 2u;
  g_QsVidDl = DeadlineUs;
  g_QsVidIn = KeQueryInterruptTime();
  RkgVidRtpmTdrWait(Dev, DeadlineUs);
  g_QsVidOut = KeQueryInterruptTime();
}

static const RKG_RTPM_SINKS g_QsSinks = {
  RkgGpuRtpmSysRequest, VidPwrQsGpuWait, RkgVidRtpmSysRequest, VidPwrQsVidWait, RkgDispPwrFState, RkgDispPwrControl,
};

// 定时器 DPC 经 RkgRtpmSwitchingSet 清一个域的"切换中"（模拟那一次切换在某个时刻做完）
typedef struct _VIDPWR_CLEAR {
  KTIMER      Timer;
  KDPC        Dpc;
  PGPU_DEVICE Dev;
  ULONG       Dom;
  ULONG64     FiredAt;     // DPC 运行时的虚拟时钟（100 ns）；0 = 没有运行
} VIDPWR_CLEAR;
static VIDPWR_CLEAR g_QsClear;

_Function_class_(KDEFERRED_ROUTINE)
static VOID VidPwrClearDpc(PKDPC Dpc, PVOID Context, PVOID Arg1, PVOID Arg2)
{
  VIDPWR_CLEAR *C = (VIDPWR_CLEAR *)Context;

  UNREFERENCED_PARAMETER(Dpc);
  UNREFERENCED_PARAMETER(Arg1);
  UNREFERENCED_PARAMETER(Arg2);
  C->FiredAt = KeQueryInterruptTime();
  RkgRtpmSwitchingSet(C->Dev, C->Dom, (C->Dom == RKG_RTPM_DOM_GPU) ? &C->Dev->GpuRtpm.Switching :
                                                                     &C->Dev->Vid->RtpmSwitching, 0);
}

static VOID VidPwrClearArm(PGPU_DEVICE Dev, ULONG Dom, ULONG64 AfterMs)
{
  LARGE_INTEGER Due;

  RtlZeroMemory(&g_QsClear, sizeof(g_QsClear));
  g_QsClear.Dev = Dev;
  g_QsClear.Dom = Dom;
  KeInitializeTimer(&g_QsClear.Timer);
  KeInitializeDpc(&g_QsClear.Dpc, VidPwrClearDpc, &g_QsClear);
  Due.QuadPart = -(LONGLONG)(AfterMs * 10000ull);
  (VOID)KeSetTimer(&g_QsClear.Timer, Due, &g_QsClear.Dpc);
}

// 起一个整卡复位静默期的夹具：两域的"切换中"按 Gpu / Vid 经 setter 置（0 = 不在切换中），组件 0 的模式按 Mode，登记表
//   换成计时的那一张，进出时刻清零
static PGPU_DEVICE VidPwrQsRigUp(BOOLEAN TickRound, uint32_t Mode, LONG Gpu, LONG Vid, const RKG_RTPM_SINKS **Saved)
{
  PGPU_DEVICE Dev = KmdDevAdd();

  Dev->GpuRtpm.Mode = Mode;
  RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_GPU, &Dev->GpuRtpm.Switching, Gpu);
  RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_VID, &Dev->Vid->RtpmSwitching, Vid);
  *Saved = Dev->RtpmHub.Sinks;
  Dev->RtpmHub.Sinks = &g_QsSinks;
  g_QsGpuIn = g_QsGpuOut = g_QsVidIn = g_QsVidOut = g_QsGpuDl = g_QsVidDl = 0ull;
  g_QsSeq = 0u;
  VidPwrWaitBegin(Dev, TickRound);
  return Dev;
}

static VOID VidPwrQsRigDown(PGPU_DEVICE Dev, const RKG_RTPM_SINKS *Saved)
{
  VidPwrWaitEnd();
  (VOID)KeCancelTimer(&g_QsClear.Timer);
  Dev->RtpmHub.Sinks = Saved;
  RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_GPU, &Dev->GpuRtpm.Switching, 0);
  RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_VID, &Dev->Vid->RtpmSwitching, 0);
  KmdDevRemove(Dev);
}

// 1) 两域都卡住（组件 0 模式 2）：两段共用一个截止时刻，组件 0 一段等满 3000 ms，视频一段一进去就到了截止时刻、只写 E；
//    总耗时恰好 3000 ms（按事件等，不受睡眠取整影响），两行 E 都在
static VOID TestTdrQuiesceBothStuck(BOOLEAN TickRound)
{
  const RKG_RTPM_SINKS *Saved;
  PGPU_DEVICE Dev;
  ULONG mark;
  ULONG64 budget = (ULONG64)RKG_TDR_RTPM_QUIESCE_MS * 10000ull;
  ULONG64 t0, t1, dl;

  KmdCaseBegin(TickRound ? "adapter reset quiesce: both domains stuck share one deadline (15.625 ms clock tick)" :
                           "adapter reset quiesce: both domains stuck share one deadline (1 ms sleeps)");
  Dev = VidPwrQsRigUp(TickRound, RKG_GPU_RTPM_MODE_DRIVER, 1, 1, &Saved);
  mark = KmdLogMark();
  t0 = KeQueryInterruptTime();
  dl = t0 / 10ull + (ULONG64)RKG_TDR_RTPM_QUIESCE_MS * 1000ull;
  RkgRtpmHubTdrQuiesce(Dev, dl);
  t1 = KeQueryInterruptTime();
  KCHECK(g_QsSeq == 12u && g_QsGpuDl == dl && g_QsVidDl == dl,
    "the hub waits component 0 first, then video, with one deadline: order %lu (want 12), deadlines %llu / %llu us (want "
    "%llu)", g_QsSeq, (unsigned long long)g_QsGpuDl, (unsigned long long)g_QsVidDl, (unsigned long long)dl);
  KCHECK(t1 - t0 == budget && g_QsGpuOut - g_QsGpuIn == budget && g_QsVidOut == g_QsVidIn && g_QsGpuIn == t0,
    "both stuck: total %llu ms (want exactly %u), component 0 %llu ms (want %u), video %llu ms (want 0)",
    VIDPWR_MS(t1 - t0), RKG_TDR_RTPM_QUIESCE_MS, VIDPWR_MS(g_QsGpuOut - g_QsGpuIn), RKG_TDR_RTPM_QUIESCE_MS,
    VIDPWR_MS(g_QsVidOut - g_QsVidIn));
  KCHECK(Dev->GpuRtpm.TdrWaits == 1 && Dev->GpuRtpm.TdrWaitTimeout == 1 &&
    KmdLogCount(mark, VIDPWR_GPU_SHARED_OUT) == 1u && KmdLogCount(mark, VIDPWR_VID_SHARED_OUT) == 1u,
    "both segments time out and say so: TdrWaits %ld (want 1), TdrWaitTimeout %ld (want 1), component 0 E lines %lu, "
    "video E lines %lu (want 1 each)", Dev->GpuRtpm.TdrWaits, Dev->GpuRtpm.TdrWaitTimeout,
    KmdLogCount(mark, VIDPWR_GPU_SHARED_OUT), KmdLogCount(mark, VIDPWR_VID_SHARED_OUT));
  VidPwrQsRigDown(Dev, Saved);
  KmdCaseEnd();
}

// 2) 组件 0 的切换在 1 s 时结束（定时器 DPC 经 setter 清）、视频卡住：组件 0 一段恰好在 T0 + 1000 ms 返回（事件唤醒，
//    误差 0），写 W "waited 1000000 us"；视频一段等的是共用截止时刻剩下的 2 s，T0 + 3000 ms 写 E
static VOID TestTdrQuiesceGpuEndsAt1s(BOOLEAN TickRound)
{
  const RKG_RTPM_SINKS *Saved;
  PGPU_DEVICE Dev;
  ULONG mark;
  ULONG64 budget = (ULONG64)RKG_TDR_RTPM_QUIESCE_MS * 10000ull;
  ULONG64 t0, t1;

  KmdCaseBegin(TickRound ? "adapter reset quiesce: component 0 ends at 1 s, video waits the rest (15.625 ms clock tick)" :
                           "adapter reset quiesce: component 0 ends at 1 s, video waits the rest (1 ms sleeps)");
  Dev = VidPwrQsRigUp(TickRound, RKG_GPU_RTPM_MODE_DRIVER, 1, 1, &Saved);
  mark = KmdLogMark();
  t0 = KeQueryInterruptTime();
  VidPwrClearArm(Dev, RKG_RTPM_DOM_GPU, 1000ull);
  RkgRtpmHubTdrQuiesce(Dev, t0 / 10ull + (ULONG64)RKG_TDR_RTPM_QUIESCE_MS * 1000ull);
  t1 = KeQueryInterruptTime();
  KCHECK(g_QsClear.FiredAt == t0 + 10000000ull && g_QsGpuOut - t0 == 10000000ull &&
    Dev->GpuRtpm.TdrWaits == 1 && Dev->GpuRtpm.TdrWaitTimeout == 0 &&
    KmdLogFind(mark, "gpu rtpm: adapter reset waited 1000000 us for the component 0 switch") != NULL,
    "component 0 returns at the event, not at a sleep boundary: cleared at %llu ms, returned at %llu ms (want 1000 "
    "exactly), TdrWaits %ld (want 1), TdrWaitTimeout %ld (want 0), W line 'waited 1000000 us' %s",
    VIDPWR_MS(g_QsClear.FiredAt - t0), VIDPWR_MS(g_QsGpuOut - t0), Dev->GpuRtpm.TdrWaits, Dev->GpuRtpm.TdrWaitTimeout,
    KmdLogFind(mark, "gpu rtpm: adapter reset waited 1000000 us for the component 0 switch") ? "present" : "missing");
  KCHECK(g_QsVidIn == g_QsGpuOut && g_QsVidOut - t0 == budget && t1 - t0 == budget &&
    KmdLogCount(mark, VIDPWR_VID_SHARED_OUT) == 1u && KmdLogCount(mark, VIDPWR_GPU_SHARED_OUT) == 0u,
    "video waits what the component 0 segment left: video %llu ms (want 2000), total %llu ms (want %u), video E lines "
    "%lu (want 1), component 0 E lines %lu (want 0)", VIDPWR_MS(g_QsVidOut - g_QsVidIn), VIDPWR_MS(t1 - t0),
    RKG_TDR_RTPM_QUIESCE_MS, KmdLogCount(mark, VIDPWR_VID_SHARED_OUT), KmdLogCount(mark, VIDPWR_GPU_SHARED_OUT));
  VidPwrQsRigDown(Dev, Saved);
  KmdCaseEnd();
}

// 3) 组件 0 的运行时电源关着（模式 0）：标志即使为 1 也不等（TdrWaits 0）；视频卡住，按截止时刻等满 3000 ms 写 E
static VOID TestTdrQuiesceModeOff(BOOLEAN TickRound)
{
  const RKG_RTPM_SINKS *Saved;
  PGPU_DEVICE Dev;
  ULONG mark;
  ULONG64 budget = (ULONG64)RKG_TDR_RTPM_QUIESCE_MS * 10000ull;
  ULONG64 t0, t1;

  KmdCaseBegin(TickRound ? "adapter reset quiesce: component 0 mode 0 does not wait, video waits to the deadline "
                           "(15.625 ms clock tick)" :
                           "adapter reset quiesce: component 0 mode 0 does not wait, video waits to the deadline "
                           "(1 ms sleeps)");
  Dev = VidPwrQsRigUp(TickRound, RKG_GPU_RTPM_MODE_OFF, 1, 1, &Saved);   // 模式 0 时不看组件 0 的标志
  mark = KmdLogMark();
  t0 = KeQueryInterruptTime();
  RkgRtpmHubTdrQuiesce(Dev, t0 / 10ull + (ULONG64)RKG_TDR_RTPM_QUIESCE_MS * 1000ull);
  t1 = KeQueryInterruptTime();
  KCHECK(g_QsSeq == 12u && g_QsGpuOut == t0 && Dev->GpuRtpm.TdrWaits == 0 && t1 - t0 == budget &&
    KmdLogCount(mark, VIDPWR_VID_SHARED_OUT) == 1u && KmdLogCount(mark, "gpu rtpm: adapter reset waited") == 0u,
    "mode 0: component 0 returns at once (%llu ms, TdrWaits %ld, want 0), video waits to the deadline: total %llu ms "
    "(want %u), video E lines %lu (want 1), component 0 lines %lu (want 0)", VIDPWR_MS(g_QsGpuOut - t0),
    Dev->GpuRtpm.TdrWaits, VIDPWR_MS(t1 - t0), RKG_TDR_RTPM_QUIESCE_MS, KmdLogCount(mark, VIDPWR_VID_SHARED_OUT),
    KmdLogCount(mark, "gpu rtpm: adapter reset waited"));
  VidPwrQsRigDown(Dev, Saved);
  KmdCaseEnd();
}

// 4) 视频的切换在 50 ms 时结束（反证用例）：组件 0 不在切换中，视频由定时器 DPC 经 setter 在 T0 + 50 ms 清。静默期恰好在
//    T0 + 50 ms 返回、没有视频 E 行。节拍时钟下按睡眠轮询的写法要到 T0 + 50 ms 之后的下一个节拍边界才看到 0，因此这一例
//    区分"按事件醒"与"按睡眠轮询"；T0 + 50 ms 碰巧落在节拍边界上时两者分不开，先推 1 ms 再取 T0
static VOID TestTdrQuiesceVidEndsAt50ms(BOOLEAN TickRound)
{
  const RKG_RTPM_SINKS *Saved;
  PGPU_DEVICE Dev;
  ULONG mark;
  ULONG64 tick = (ULONG64)KeQueryTimeIncrement();
  ULONG64 t0, t1;

  KmdCaseBegin(TickRound ? "adapter reset quiesce: video ends at 50 ms and the hub returns at the event (15.625 ms clock "
                           "tick)" :
                           "adapter reset quiesce: video ends at 50 ms and the hub returns at the event (1 ms sleeps)");
  Dev = VidPwrQsRigUp(TickRound, RKG_GPU_RTPM_MODE_DRIVER, 0, 1, &Saved);
  t0 = KeQueryInterruptTime();
  if ((t0 + 500000ull) % tick == 0ull) {
    kshim_clock_advance_us(1000ull);
    t0 = KeQueryInterruptTime();
  }
  mark = KmdLogMark();
  VidPwrClearArm(Dev, RKG_RTPM_DOM_VID, 50ull);
  RkgRtpmHubTdrQuiesce(Dev, t0 / 10ull + (ULONG64)RKG_TDR_RTPM_QUIESCE_MS * 1000ull);
  t1 = KeQueryInterruptTime();
  KCHECK((t0 + 500000ull) % tick != 0ull && g_QsClear.FiredAt == t0 + 500000ull && t1 - t0 == 500000ull &&
    g_QsVidOut - t0 == 500000ull && Dev->GpuRtpm.TdrWaits == 0 && KmdLogCount(mark, VIDPWR_VID_E) == 0u,
    "video ends at 50 ms: cleared at %llu.%04llu ms, the hub returned at %llu.%04llu ms (want 50 exactly, not the next "
    "tick boundary), TdrWaits %ld (want 0), video E lines %lu (want 0)", VIDPWR_MS(g_QsClear.FiredAt - t0),
    (unsigned long long)((g_QsClear.FiredAt - t0) % 10000ull), VIDPWR_MS(t1 - t0),
    (unsigned long long)((t1 - t0) % 10000ull), Dev->GpuRtpm.TdrWaits, KmdLogCount(mark, VIDPWR_VID_E));
  VidPwrQsRigDown(Dev, Saved);
  KmdCaseEnd();
}

// 5) 直接调 RkgVidTdrReset 不再等待：视频置 1 不放，按引擎复位一段立即返回（改前在这里按独立的 1000 ms 上限等满），日志里没有
//    视频一段的 E 行
static VOID TestVidTdrResetNoWait(BOOLEAN TickRound)
{
  PGPU_DEVICE Dev;
  ULONG mark;
  ULONG64 t0, t1;

  KmdCaseBegin(TickRound ? "RkgVidTdrReset no longer waits for a runtime power switch (15.625 ms clock tick)" :
                           "RkgVidTdrReset no longer waits for a runtime power switch (1 ms sleeps)");
  Dev = KmdDevAdd();
  RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_VID, &Dev->Vid->RtpmSwitching, 1);
  VidPwrWaitBegin(Dev, TickRound);
  mark = KmdLogMark();
  t0 = KeQueryInterruptTime();
  RkgVidTdrReset(Dev);
  t1 = KeQueryInterruptTime();
  KCHECK(t1 - t0 < 1000000ull && KmdLogCount(mark, VIDPWR_VID_E) == 0u,
    "a direct RkgVidTdrReset only resets engines: %llu ms (want < 100), video E lines %lu (want 0)", VIDPWR_MS(t1 - t0),
    KmdLogCount(mark, VIDPWR_VID_E));
  VidPwrWaitEnd();
  RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_VID, &Dev->Vid->RtpmSwitching, 0);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 6) 置 0 与置 1 交错不空转（视频域；组件 0 不在切换中）：依次经 setter 写 0、写 1，再手工置一次静默事件，模拟"置 0 的
//    KeSetEvent 晚于下一次置 1"——标志 1、事件有信号。等待一侧醒来看到标志仍为 1 就清事件再等，到截止时刻（200 ms）回
//    FALSE：恰好 1 行 E，虚拟时钟正好推进 200 ms（空转的话要么提前放行、要么不推进时钟一直转下去）
static VOID TestTdrQuiesceInterleave(BOOLEAN TickRound)
{
  const RKG_RTPM_SINKS *Saved;
  PGPU_DEVICE Dev;
  ULONG mark;
  ULONG64 t0, t1;
  LONG sig;

  KmdCaseBegin(TickRound ? "adapter reset quiesce: an early event with the flag still set does not spin (15.625 ms "
                           "clock tick)" :
                           "adapter reset quiesce: an early event with the flag still set does not spin (1 ms sleeps)");
  Dev = VidPwrQsRigUp(TickRound, RKG_GPU_RTPM_MODE_DRIVER, 0, 0, &Saved);
  RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_VID, &Dev->Vid->RtpmSwitching, 0);
  RkgRtpmSwitchingSet(Dev, RKG_RTPM_DOM_VID, &Dev->Vid->RtpmSwitching, 1);
  (VOID)KeSetEvent(&Dev->RtpmHub.Quiet[RKG_RTPM_DOM_VID], IO_NO_INCREMENT, FALSE);
  sig = KeReadStateEvent(&Dev->RtpmHub.Quiet[RKG_RTPM_DOM_VID]);
  mark = KmdLogMark();
  t0 = KeQueryInterruptTime();
  RkgRtpmHubTdrQuiesce(Dev, t0 / 10ull + 200000ull);
  t1 = KeQueryInterruptTime();
  KCHECK(sig != 0 && Dev->Vid->RtpmSwitching == 1 && t1 - t0 == 2000000ull && g_QsVidOut - g_QsVidIn == 2000000ull &&
    KmdLogCount(mark, VIDPWR_VID_E) == 1u && KeReadStateEvent(&Dev->RtpmHub.Quiet[RKG_RTPM_DOM_VID]) == 0,
    "flag 1 with a signaled event: event before %ld (want 1), returned after %llu ms (want 200 exactly), video E lines %lu "
    "(want 1), event after %ld (want 0: cleared by the waiter)", sig, VIDPWR_MS(t1 - t0), KmdLogCount(mark, VIDPWR_VID_E),
    KeReadStateEvent(&Dev->RtpmHub.Quiet[RKG_RTPM_DOM_VID]));
  VidPwrQsRigDown(Dev, Saved);
  KmdCaseEnd();
}

// 7) 停止与拆除路径的四段"等已排队清空"：已排队一直不清，每段都在 1000 ms 加一个节拍之内放弃（改前在 15.625 ms 节拍下
//    约 15.6 s），写一行 W 带实测毫秒，工作项保留；之后清掉已排队再拆一次，工作项照常释放
static VOID TestStopWaitsByTime(BOOLEAN TickRound)
{
  PGPU_DEVICE Dev;
  PDRIVER_OBJECT SavedDrv;
  ULONG mark;
  ULONG64 tick = TickRound ? (ULONG64)KeQueryTimeIncrement() : 10000ull;
  ULONG64 lim = 10000000ull;
  ULONG64 t0, dVs, dVf, dGs, dGf;

  KmdCaseBegin(TickRound ? "stop and free waits for a queued switch are bounded by time (15.625 ms clock tick)" :
                           "stop and free waits for a queued switch are bounded by time (1 ms sleeps)");
  SavedDrv = RkgDriverObject();
  RkgSetDriverObject(&g_VidPwrDrv);
  Dev = KmdDevAdd();
  RkgVidRtpmInit(Dev);
  Dev->GpuRtpm.Mode = RKG_GPU_RTPM_MODE_DRIVER;
  RkgGpuRtpmInit(Dev);
  RkgGpuRtpmIdleCancel(Dev);
  KCHECK(Dev->Vid->RtpmWork != NULL && Dev->GpuRtpmK.Work != NULL,
    "both switch work items are allocated: video %p, component 0 %p", (PVOID)Dev->Vid->RtpmWork,
    (PVOID)Dev->GpuRtpmK.Work);
  InterlockedExchange(&Dev->Vid->RtpmQueued, 1);
  InterlockedExchange(&Dev->GpuRtpm.Queued, 1);
  VidPwrWaitBegin(Dev, TickRound);

  mark = KmdLogMark();
  t0 = KeQueryInterruptTime();
  RkgVidRtpmSuspend(Dev);
  dVs = KeQueryInterruptTime() - t0;
  t0 = KeQueryInterruptTime();
  RkgVidRtpmFree(Dev);
  dVf = KeQueryInterruptTime() - t0;
  t0 = KeQueryInterruptTime();
  RkgGpuRtpmSuspend(Dev, "stop device");
  dGs = KeQueryInterruptTime() - t0;
  t0 = KeQueryInterruptTime();
  RkgGpuRtpmFree(Dev);
  dGf = KeQueryInterruptTime() - t0;
  KCHECK(dVs >= lim && dVs <= lim + tick && dVf >= lim && dVf <= lim + tick,
    "video stop and free give up on the queued work item by time: suspend %llu ms, free %llu ms (want 1000 .. 1000 + "
    "one tick each)", VIDPWR_MS(dVs), VIDPWR_MS(dVf));
  KCHECK(dGs >= lim && dGs <= lim + tick && dGf >= lim && dGf <= lim + tick,
    "component 0 stop and free give up on the queued work item by time: suspend %llu ms, free %llu ms (want 1000 .. "
    "1000 + one tick each)", VIDPWR_MS(dGs), VIDPWR_MS(dGf));
  KCHECK(KmdLogCount(mark, "video: rtpm: a runtime power switch is still queued after") == 1u &&
    KmdLogCount(mark, "video: rtpm: the work item is still queued after") == 1u &&
    KmdLogCount(mark, "gpu rtpm: the switch work item is still queued after") == 2u &&
    KmdLogCount(mark, "ms (limit 1000 ms)") == 4u && Dev->Vid->RtpmWork != NULL && Dev->GpuRtpmK.Work != NULL,
    "each wait writes one W line with the measured time and keeps the work item: video stop %lu, video free %lu, "
    "component 0 %lu (want 1, 1, 2), lines with the limit %lu (want 4), video work %p, component 0 work %p",
    KmdLogCount(mark, "video: rtpm: a runtime power switch is still queued after"),
    KmdLogCount(mark, "video: rtpm: the work item is still queued after"),
    KmdLogCount(mark, "gpu rtpm: the switch work item is still queued after"),
    KmdLogCount(mark, "ms (limit 1000 ms)"), (PVOID)Dev->Vid->RtpmWork, (PVOID)Dev->GpuRtpmK.Work);

  // 已排队清掉之后再拆：不等待，工作项照常释放
  InterlockedExchange(&Dev->Vid->RtpmQueued, 0);
  InterlockedExchange(&Dev->GpuRtpm.Queued, 0);
  t0 = KeQueryInterruptTime();
  RkgVidRtpmFree(Dev);
  RkgGpuRtpmFree(Dev);
  KCHECK(KeQueryInterruptTime() == t0 && Dev->Vid->RtpmWork == NULL && Dev->GpuRtpmK.Work == NULL,
    "with nothing queued both frees return at once and release the work items: %llu ms, video %p, component 0 %p",
    VIDPWR_MS(KeQueryInterruptTime() - t0), (PVOID)Dev->Vid->RtpmWork, (PVOID)Dev->GpuRtpmK.Work);

  VidPwrWaitEnd();
  KmdDevRemove(Dev);
  RkgSetDriverObject(SavedDrv);
  KmdCaseEnd();
}

int main(int argc, char **argv)
{
  if (!KmdInit(argc, argv)) {
    return 2;
  }
  TestIep2ModeOff();
  TestIep2ModeResetOk();
  TestIep2CloseFails();
  TestIep2CloseAndDownFail();
  TestIep2DownMaskFirst();
  TestIep2DownMaskFails();
  TestIep2DownMaskAndCloseFail();
  TestIep2DownDoneLast();
  TestIep2DownLowPutFails();
  TestIep2DownCommonPutFails();
  TestJpgdWindowGate();
  TestOnDemandChainFailIsolates();
  TestOutOfOrderRgaIepThenVdec0();
  TestOutOfOrderIep2AndVdec0();
  TestProbeUnderOnDemand();
  TestJpegeUnwindLowPutFails();
  TestJpegeUnwindMmuBroken();
  TestJpegeCore1OnlyOnDemand();
  TestHwSchIep2OnDemandPowerCycle();
  TestSuspendWindowWantOnWakesIep2ToF0();
  TestVdec0ResetSoftAndHard();
  TestVdec0ResetSoftPollFails();
  TestVdec0MmuOffWrites();
  TestMmuIsrGroupPageFault();
  TestShadReleaseHeldEng();
  TestMmuDirDteAlloc();
  TestLifeDownPowersOffIep2();
  TestIep2RecoverDoneLineCounts();
  TestVidUnitOrderTables();
  TestVidIsrAllDispatch();
  TestRgaMmuOffProbeReset();
  TestIep2FillCruOrder();
  TestV121ProbeMode2Writes();
  TestV121ProbeBadGuard();
  TestAv1ProbeMode2Ok();
  TestAv1ProbeBadHwid(0u, "av1 probe refuses hwid 0 and marks broken");
  TestAv1ProbeBadHwid(0xFFFFFFFFu, "av1 probe refuses hwid 0xffffffff and marks broken");
  TestJpgdProbeMode2Ok();
  TestJpgdProbeBadHwid(0u, "jpgd probe/reset refuses hwid 0 and marks broken");
  TestJpgdProbeBadHwid(0xFFFFFFFFu, "jpgd probe/reset refuses hwid 0xffffffff and marks broken");
  TestVideoHwHelpers();
  TestVidpwrProbeReadTable();
  TestVencResultSnap();
  TestVencLifeDown();
  TestVdec1LifeUpDown();
  TestVidpwrSeqPersist();
  TestRtpmChainTiming();
  TestTdrQuiesceBothStuck(FALSE);
  TestTdrQuiesceBothStuck(TRUE);
  TestTdrQuiesceGpuEndsAt1s(FALSE);
  TestTdrQuiesceGpuEndsAt1s(TRUE);
  TestTdrQuiesceModeOff(FALSE);
  TestTdrQuiesceModeOff(TRUE);
  TestTdrQuiesceVidEndsAt50ms(FALSE);
  TestTdrQuiesceVidEndsAt50ms(TRUE);
  TestVidTdrResetNoWait(FALSE);
  TestVidTdrResetNoWait(TRUE);
  TestTdrQuiesceInterleave(FALSE);
  TestTdrQuiesceInterleave(TRUE);
  TestStopWaitsByTime(FALSE);
  TestStopWaitsByTime(TRUE);
  return KmdFinish("test_kmd_vidpwr");
}

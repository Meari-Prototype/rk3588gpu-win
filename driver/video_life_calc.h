// video_life_calc.h：视频单元的生命周期接线与中断分派（原在 video_calc.h，S5-11 按节原样搬出）——开关 VideoEnable 的计划与上电链
//   失败之后要关什么（RkgVidSwitchPlan～RkgVidUpFailPlan），vdec0 状态位的解码、两组 INT_MASK 的开关表与"屏蔽与标志
//   的先后"状态表（RkgVidIrqResCount～RkgVidIrqOrderStep）。
//   只计算、不访问硬件；自足：只包含用到的叶子头与前置主题头，可以单独包含。驱动与主机单测照旧经 video_calc.h 取得。
// 文档：VID-PLAT-PWR、VID-PLAT-IRQ
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_seq_calc.h" // 定宽整数；RKG_VID_REC_COUNT、RKG_VID_REC_RKVDEC0、RKG_VID_REC_VDPU、RKG_VID_SEQ_CB 等
#include "rk_iommu_v2.h"    // RKG_VID_MMU_FAULT、RKG_VID_MMU_FLT_BUS、RKG_VID_MMU_FLT_PAGE、RKG_VID_MMU_GROUPS 等

// ---- 生命周期接线：开关 VideoEnable 与上电链失败之后要关什么 ----------------------------------------------------------
// 开关与上电链、下电链的规则见 docs\video\platform\power-clock\design.md 的 VID-PLAT-PWR-EN 一节，调用点在
//   driver/device.c（启动设备与 D0 只读开关，停止设备、关机与 D3 下电）。本段是两件纯判定：注册表值换算成"这一次
//   要不要上电"，以及上电链某一步失败之后要从哪一步往回关。两件都在主机单测里逐值核对。

// 注册表 Parameters\VideoEnable 的取值（DWORD）：0 = 这个单元不按需上电；1 = 允许按需上电（打开节点或第一笔作业时）；
//   2 = 一次性的 1（先把值写回 0 并刷新，两步都成功才算这一次能上电）；其余取值按 0 处理。没有这个值时按单元的缺省
//   （RKG_VID_UNIT_DESC 的 SwDefaultOn：十四个单元都是 1，即缺省可按需上电；RkgVidSwitchPlanDef）
#define RKG_VID_SW_REG_OFF    0u
#define RKG_VID_SW_REG_ON     1u
#define RKG_VID_SW_REG_ONCE   2u
#define RKG_VID_SW_EN_REG_NAME L"VideoEnable"

// 换算结果的原因。只有 ON 与 ONCE_ON 会上电
#define RKG_VID_SW_R_OFF        0u   // 没有这个值或为 0：不上电，一句日志都不记（日志与没有这个开关时相同）
#define RKG_VID_SW_R_ON         1u   // 1：上电
#define RKG_VID_SW_R_ONCE_ON    2u   // 2，写回 0 与 ZwFlushKey 都成功：本次上电
#define RKG_VID_SW_R_ONCE_SET   3u   // 2，写回 0 失败：本次不上电
#define RKG_VID_SW_R_ONCE_FLUSH 4u   // 2，写回成功而 ZwFlushKey 失败：本次不上电
#define RKG_VID_SW_R_BAD        5u   // 0、1、2 以外的取值：按 0 处理
// 值读不出来或不是 REG_DWORD：按 0 处理。RkgVidSwitchPlan 不返回本值，由调用方在换算之前判（读失败时
//   RegValue 没有意义，不进本判定的入参）
#define RKG_VID_SW_R_READ       6u
#define RKG_VID_SW_R_DEFAULT_ON 7u   // 没有这个值、单元缺省开：上电，写一行 I（只由 RkgVidSwitchPlanDef 返回）

typedef struct _RKG_VID_SW {
  uint32_t WriteBack;   // 1 = 调用方要先把注册值写回 0 并刷新，再带着两步的结果重新换算一次
  uint32_t On;          // 1 = 这一次要执行上电链
  uint32_t Reason;      // RKG_VID_SW_R_*
} RKG_VID_SW;

// 注册表原值换算成"这一次要不要上电"。Present = 注册表里有没有这个值；RegValue 是原值；取值 2 时看两步的结果：
//   SetOk = 写回 0 是否成功、FlushOk = ZwFlushKey 是否成功（两步都成功才上电）。调用顺序：先按 SetOk = 1、
//   FlushOk = 1 换算一次，WriteBack 为 1 时写回并刷新，再按实际结果换算一次取最终值。返回 Out->Reason。
static __inline uint32_t
RkgVidSwitchPlan (uint32_t Present, uint32_t RegValue, uint32_t SetOk, uint32_t FlushOk, RKG_VID_SW *Out)
{
  RKG_VID_SW S;

  S.WriteBack = 0u;
  S.On = 0u;
  S.Reason = RKG_VID_SW_R_OFF;
  if (Present != 0u && RegValue == RKG_VID_SW_REG_ON) {
    S.On = 1u;
    S.Reason = RKG_VID_SW_R_ON;
  } else if (Present != 0u && RegValue == RKG_VID_SW_REG_ONCE) {
    S.WriteBack = 1u;
    if (SetOk == 0u) {
      S.Reason = RKG_VID_SW_R_ONCE_SET;
    } else if (FlushOk == 0u) {
      S.Reason = RKG_VID_SW_R_ONCE_FLUSH;
    } else {
      S.On = 1u;
      S.Reason = RKG_VID_SW_R_ONCE_ON;
    }
  } else if (Present != 0u && RegValue != RKG_VID_SW_REG_OFF) {
    S.Reason = RKG_VID_SW_R_BAD;
  }
  if (Out != NULL) {
    *Out = S;
  }
  return S.Reason;
}

// RkgVidSwitchPlan 加上单元的缺省：没有这个值（Present 为 0）且 DefaultOn 为 1 时按 1 上电，原因 RKG_VID_SW_R_DEFAULT_ON；
//   DefaultOn 为 0 时与 RkgVidSwitchPlan 相同。值存在时不看 DefaultOn：显式 0 仍不上电，0、1、2 以外的取值与取值 2 的
//   写回或刷新失败也不上电（读不出来的值由调用者在换算之前判，同样不上电）。
static __inline uint32_t
RkgVidSwitchPlanDef (uint32_t Present, uint32_t RegValue, uint32_t DefaultOn, uint32_t SetOk, uint32_t FlushOk,
                     RKG_VID_SW *Out)
{
  RKG_VID_SW S;

  (void)RkgVidSwitchPlan(Present, RegValue, SetOk, FlushOk, &S);
  if (Present == 0u && DefaultOn != 0u) {
    S.WriteBack = 0u;
    S.On = 1u;
    S.Reason = RKG_VID_SW_R_DEFAULT_ON;
  }
  if (Out != NULL) {
    *Out = S;
  }
  return S.Reason;
}

// 注册表 Parameters\VideoJpegeCores 的换算（四位掩码，缺省 0xF）。Present = 注册表里有没有这个值；Value 是原值。
//
//   没有这个值：0xF（四个核都选）；
//   有 bit4 及以上：取低 4 位（Warn 置 RKG_VID_JPEGE_CORES_W_EXCESS）；
//   低 4 位为 0：不选任何核（Warn 置 RKG_VID_JPEGE_CORES_W_ZERO；原值同时有高位时两位都置）。
//
// 只做换算与原因判定，不写日志：调用者按 Warn 的两位各写一行 W（同一原因只在第一次写，值变化时重写）。
// 探测与上电链读的是同一份结果，判据里一处设置管两处。
#define RKG_VID_JPEGE_CORES_ALL     0x0000000Fu   // 值不存在时的缺省：四个核
#define RKG_VID_JPEGE_CORES_MASK    0x0000000Fu   // 有效的四位
#define RKG_VID_JPEGE_CORES_W_EXCESS 0x00000001u  // 写了 bit4 及以上：取低 4 位
#define RKG_VID_JPEGE_CORES_W_ZERO   0x00000002u  // 低 4 位为 0：不选任何核
#define RKG_VID_JPEGE_CORES_W_READ   0x00000004u  // 注册表值读不出来（不是 REG_DWORD）：按缺省 0xF（只用于去重，
                                                  //   不在 RkgVidJpegeCoresPlan 的 Warn 里）

static __inline uint32_t
RkgVidJpegeCoresPlan (uint32_t Present, uint32_t Value, uint32_t *Warn)
{
  uint32_t Mask;
  uint32_t W = 0u;

  if (Present == 0u) {
    Mask = RKG_VID_JPEGE_CORES_ALL;
  } else {
    Mask = Value & RKG_VID_JPEGE_CORES_MASK;
    if ((Value & ~RKG_VID_JPEGE_CORES_MASK) != 0u) {
      W |= RKG_VID_JPEGE_CORES_W_EXCESS;
    }
    if (Mask == 0u) {
      W |= RKG_VID_JPEGE_CORES_W_ZERO;
    }
  }
  if (Warn != NULL) {
    *Warn = W;
  }
  return Mask;
}

// 注册表 Parameters\VideoRgaCores 的换算（两位掩码，缺省 0x3）。Present = 注册表里有没有这个值；Value 是原值。
//
//   没有这个值：0x3（两个核都选）；
//   有这个值：只取低两位（bit2 及以上忽略，不写原因行）；
//   低两位为 0：按 0x3（Warn 置 RKG_VID_RGA_CORES_W_ZERO；探测与上电链写一行 W）。
//
// 只做换算与原因判定，不写日志：调用者按 Warn 写一行 W（同一原因只在第一次写，值变化时重写）。探测与上电链读的是
// 同一份结果，判据里一处设置管两处。
#define RKG_VID_RGA_CORES_ALL     0x00000003u   // 值不存在时与低两位为 0 时的缺省：两个核
#define RKG_VID_RGA_CORES_MASK    0x00000003u   // 有效的两位
#define RKG_VID_RGA_CORES_W_ZERO  0x00000001u   // 低两位为 0：按缺省 0x3
#define RKG_VID_RGA_CORES_W_READ  0x00000002u   // 注册表值读不出来（不是 REG_DWORD）：按缺省 0x3（只用于去重，
                                                //   不在 RkgVidRgaCoresPlan 的 Warn 里）

static __inline uint32_t
RkgVidRgaCoresPlan (uint32_t Present, uint32_t Value, uint32_t *Warn)
{
  uint32_t Mask;
  uint32_t W = 0u;

  if (Present == 0u) {
    Mask = RKG_VID_RGA_CORES_ALL;
  } else {
    Mask = Value & RKG_VID_RGA_CORES_MASK;
    if (Mask == 0u) {
      Mask = RKG_VID_RGA_CORES_ALL;
      W |= RKG_VID_RGA_CORES_W_ZERO;
    }
  }
  if (Warn != NULL) {
    *Warn = W;
  }
  return Mask;
}

// 共用开关与核掩码合算每核的 Enable（VEPU121 四核共用 VideoJpege + VideoJpegeCores，RGA3 两核共用
//   VideoRga + VideoRgaCores）：只有共用开关非 0 且核掩码选中第 Core 位时返回 1，其余返回 0。
//   RkgVidSwitchesRead 逐核写进 Unit[...].Enable，节点建表（qai.c）、运行时按需上电（video_rtpm.c）与
//   0xE11 VIDEO_UNITS 的 switch-off 标志因此共享同一份按核生效值。
static __inline uint32_t
RkgVidCoreEnable (uint32_t GroupEnable, uint32_t CoreMask, uint32_t Core)
{
  return (GroupEnable != 0u && Core < 32u && ((CoreMask & (1u << Core)) != 0u)) ? 1u : 0u;
}

// 开关 VideoJpegeClrCache 的换算（适配器键 Parameters\VideoJpegeClrCache 的 DWORD）：1 = 每作业写清缓存一笔（用
//   RkgVidJobJpege），0 = 不写（用 RkgVidJobJpegeNoClr，两份描述只差清缓存那一笔，照 VDPU121 的同一做法）。值不存在
//   （Have 为 0）或为 1 时按 1；其它值按 1 并在第一次写一行 W（Warn 出参为 1，同一取值只在第一次写行由调用者判）。
//   每核的上电链读一次存进本核的单元状态，作业期间不变
static __inline uint32_t
RkgVidJpegeClrCachePlan (uint32_t Have, uint32_t Value, uint32_t *Warn)
{
  if (Warn != NULL) {
    *Warn = 0u;
  }
  if (Have == 0u) {
    return 1u;
  }
  if (Value == 0u) {
    return 0u;
  }
  if (Value != 1u) {
    if (Warn != NULL) {
      *Warn = 1u;
    }
  }
  return 1u;
}

// 上电链的失败阶段，等于 design.md"上电链"表的步号。第 9 步（两组 INT_MASK 写页错误与总线错两位）由
//   RKG_VID_UP_STAGE_IRQ 表示
#define RKG_VID_UP_STAGE_NONE    0u   // 没有失败
#define RKG_VID_UP_STAGE_PWRCHK  1u   // 第 1 步"能否上电"判定：一笔寄存器都不写
#define RKG_VID_UP_STAGE_PWRSEQ  2u   // 第 2 步上电序列：序列自带回退，回到断电
#define RKG_VID_UP_STAGE_ACCCHK  3u   // 第 3 步"能否访问"判定：已上电，不读也不写 vdec0 窗口
#define RKG_VID_UP_STAGE_RESET   4u   // 第 4 步软复位
#define RKG_VID_UP_STAGE_HARD    5u   // 第 5 步硬复位：失败时复位线已撤销，分页没有打开
#define RKG_VID_UP_STAGE_MMU     6u   // 第 6 步打开两组分页：已打开的分组由复位入口倒序关掉
#define RKG_VID_UP_STAGE_READ    7u   // 第 7 步读产品号与两组的 STATUS、DTE_ADDR
#define RKG_VID_UP_STAGE_IRQ     8u   // 第 9 步两组 INT_MASK ← 页错误与总线错两位
// 第 8 步（经同步例程置"视频在运行"）没有失败阶段：同步例程取不到时直接置，照 HwOn 的做法，置标志不会失败

// 上电链失败之后要关什么（design.md 的"失败只关视频"）。只关已经打开的部分：先清标志，再关闭 Groups 组
//   分页，最后执行下电序列
typedef struct _RKG_VID_UP_FAIL {
  uint32_t Stage;     // RKG_VID_UP_STAGE_*
  uint32_t Groups;    // 要关闭的分页组数：0 = 没有打开，RKG_VID_MMU_GROUPS = 两组都已打开
  uint32_t PowerOff;  // 1 = 已上电，要执行下电序列
} RKG_VID_UP_FAIL;

// 失败阶段换算成要关什么。第 5、6 步失败时没有打开的分页可关：硬复位的失败处理自己撤销复位线，重新打开
//   分页失败时由复位入口把已打开的分组倒序关掉。第 9 步失败时两组分页仍是打开的，要按"关闭分页"关掉。返回
//   Out->Stage。
static __inline uint32_t
RkgVidUpFailPlan (uint32_t Stage, RKG_VID_UP_FAIL *Out)
{
  RKG_VID_UP_FAIL P;

  P.Stage = Stage;
  P.Groups = 0u;
  P.PowerOff = 0u;
  if (Stage == RKG_VID_UP_STAGE_READ || Stage == RKG_VID_UP_STAGE_IRQ) {
    P.Groups = RKG_VID_MMU_GROUPS;                    // 两组的 DTE_ADDR 已写进去，要按"关闭分页"关掉
  }
  // 第 3 步起视频单元已上电；第 1、2 步失败时序列自己回退到断电，不必再下电一次
  if (Stage != RKG_VID_UP_STAGE_NONE && Stage != RKG_VID_UP_STAGE_PWRCHK && Stage != RKG_VID_UP_STAGE_PWRSEQ) {
    P.PowerOff = 1u;
  }
  if (Out != NULL) {
    *Out = P;
  }
  return P.Stage;
}

// ---- 中断分派：vdec0 状态位的解码、两组 INT_MASK 的开关表与"屏蔽与标志的先后"状态表 --------------------------------
// 按 docs\video\platform\interrupts\design.md：ISR 只在"视频在运行"为真时读视频寄存器，读 vdec0 的 function 段 0x380
//   与两组的 INT_STATUS 并按 rk_iommu_irq 的顺序清源，把读数用原子操作并进待处理位；DPC 解码并按原因写日志与计数，
//   同一原因只写第一次。上电链的最后一步把两组 INT_MASK 写成页错误与总线错两位，下电链的第一步写回 0。硬件侧的
//   ISR 与 DPC 在 video_hw.c（RkgVidIsr、RkgVidDpc），本段是它们共用的纯代码：位解码、计数项、两张单笔写表与
//   顺序的书面形式。

// 视频中断的资源登记：video_hw.c 的 RkgVidIrqResource 按索引逐路记下 GSIV、触发方式与翻译后向量，路数取已登记的
//   最大索引加 1。登记完，video_hw.c 的 RkgVidIrqResReport 用 RkgVidIrqResLine 按路数判定这张表属于哪一种登记，再决定是否写登记
//   日志：合法时由 vidIrqResLog 先写一行路数，再按单元各写一行。路数只计视频中断的槽位，因此五张表现出的路数
//   是固定的八个值：旧表（vdec0 的解码核与它的 IOMMU 各一路）2、并入编码核之前的表（再加 AV1 与其 VSI IOMMU）4、
//   十路齐全（再加编码核 0/1 各一路与各自 IOMMU 组 0/1 的两路）10、十二路齐全（再加 vdec1 的解码核与它的
//   IOMMU 各一路，接在编码核之后）12、十六路齐全（再加 VDPU121 与 rkjpegd 的解码器与各自 IOMMU 各一路，接在
//   vdec1 之后）16、二十四路齐全（再加 VEPU121 四个核与各自 IOMMU 的八路，接在 rkjpegd 之后）24、二十六路齐全
//   （再加 RGA3 两个核各一路，接在 VEPU121 之后；每路同时是该核与它的 IOMMU 的中断）26、二十七路齐全（再加 IEP2
//   一路，接在 RGA3 之后；这一路同时是 IEP2 与它的 IOMMU 的中断）27。
#define RKG_VID_IRQ_RES_VDEC0  2u   // 只有 vdec0 的一对
#define RKG_VID_IRQ_RES_AV1    4u   // vdec0 与 AV1 各一对
#define RKG_VID_IRQ_RES_ALL   10u   // 十路齐全
#define RKG_VID_IRQ_RES_VDEC1 12u   // 十二路齐全：再加 vdec1 的一对（第 11、12 路视频中断）
#define RKG_VID_IRQ_RES_VDPU121 14u // 十二路齐全：再加 VDPU121 的一对（第 13、14 路视频中断）
#define RKG_VID_IRQ_RES_JPEGD 16u   // 十六路齐全：再加 VDPU121 与 rkjpegd 各一对（第 13～16 路视频中断）
#define RKG_VID_IRQ_RES_JPEGE 24u   // 二十四路齐全：再加 VEPU121 四个核与各自 IOMMU 的八路（第 17～24 路视频中断）
#define RKG_VID_IRQ_RES_RGA3  26u   // 二十六路齐全：再加 RGA3 两个核各一路（第 25、26 路视频中断，每路同时是单元与 IOMMU 的）
#define RKG_VID_IRQ_RES_IEP2  27u   // 二十七路齐全：再加 IEP2 一路（第 27 路视频中断，同时是单元与 IOMMU 的）
// 登记的种类。合法的八种都写一行路数，再按下列单元各写一行
#define RKG_VID_IRQ_LINE_NONE  0u   // 表中没有视频中断：不写登记日志
#define RKG_VID_IRQ_LINE_VDEC0 1u   // 两路：写 vdec0 一个单元
#define RKG_VID_IRQ_LINE_AV1   2u   // 四路：写 vdec0、AV1 两个单元
#define RKG_VID_IRQ_LINE_ALL   3u   // 十路：写 vdec0、AV1、编码核 0、编码核 1 四个单元
#define RKG_VID_IRQ_LINE_VDEC1 4u   // 十二路：十路的四个单元之后再写 vdec1 一个单元
#define RKG_VID_IRQ_LINE_JPEGD 5u   // 十六路：十二路的五个单元之后再写 VDPU121、rkjpegd 两个单元
#define RKG_VID_IRQ_LINE_JPEGE 6u   // 二十四路：十六路的七个单元之后再写 VEPU121 四个核（jpe0～jpe3）各一个单元
#define RKG_VID_IRQ_LINE_RGA3  7u   // 二十六路：二十四路的十一个单元之后再写 RGA3 一个单元（两核各一路）
#define RKG_VID_IRQ_LINE_IEP2  8u   // 二十七路：二十六路的十二个单元之后再写 IEP2 一个单元（单元与 IOMMU 共用一路）
#define RKG_VID_IRQ_LINE_BAD   9u   // 路数不是 0、2、4、10、12、16、24、26、27：ACPI 表遗漏了视频中断，只写一行 W，不写各单元

// 登记一路之后的路数：描述符按 _CRS 顺序来，后一路的索引比已登记的路数大，取两者的大值
static __inline uint32_t
RkgVidIrqResCount (uint32_t Cur, uint32_t Index)
{
  return (Cur < Index + 1u) ? (Index + 1u) : Cur;
}

// 按路数判定登记的种类，返回 RKG_VID_IRQ_LINE_*。调用方据此决定写路数与哪几个单元的登记行，或写一行 W
static __inline uint32_t
RkgVidIrqResLine (uint32_t Count)
{
  if (Count == 0u) {
    return RKG_VID_IRQ_LINE_NONE;
  }
  if (Count == RKG_VID_IRQ_RES_IEP2) {
    return RKG_VID_IRQ_LINE_IEP2;
  }
  if (Count == RKG_VID_IRQ_RES_RGA3) {
    return RKG_VID_IRQ_LINE_RGA3;
  }
  if (Count == RKG_VID_IRQ_RES_JPEGE) {
    return RKG_VID_IRQ_LINE_JPEGE;
  }
  if (Count == RKG_VID_IRQ_RES_JPEGD) {
    return RKG_VID_IRQ_LINE_JPEGD;
  }
  if (Count == RKG_VID_IRQ_RES_VDEC1) {
    return RKG_VID_IRQ_LINE_VDEC1;
  }
  if (Count == RKG_VID_IRQ_RES_ALL) {
    return RKG_VID_IRQ_LINE_ALL;
  }
  if (Count == RKG_VID_IRQ_RES_AV1) {
    return RKG_VID_IRQ_LINE_AV1;
  }
  if (Count == RKG_VID_IRQ_RES_VDEC0) {
    return RKG_VID_IRQ_LINE_VDEC0;
  }
  return RKG_VID_IRQ_LINE_BAD;
}

// vdec0 的 function 段 0x380（窗口内 0x480）的位：bit0 是中断、bit1 是中断原状态，bit2～bit9 是解码核的完成与出错
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.h]。DPC 按 bit2～bit9 逐位
//   解码与计数，bit0、bit1 只用来认领
#define RKG_VID_VDEC0_ST_FIRST   2u            // 第一项是 bit2（就绪）
#define RKG_VID_VDEC0_ST_COUNT   8u            // bit2～bit9
#define RKG_VID_VDEC0_ST_MASK    0x000003FCu   // 上面八位的掩码

// 把 0x380 的读数解成置起的项：把各项的序号（0 = bit2）写进 Idx，返回项数。DPC 用它与 GPU_VIDEO 的
//   IrqVdec0Count、IrqVdec0Shown 逐项计数与写行
static __inline uint32_t
RkgVidVdec0StBits (uint32_t Reg, uint32_t *Idx)
{
  uint32_t N = 0u;
  uint32_t I;

  for (I = 0u; I < RKG_VID_VDEC0_ST_COUNT; I++) {
    if ((Reg & (1u << (I + RKG_VID_VDEC0_ST_FIRST))) != 0u) {
      Idx[N++] = I;
    }
  }
  return N;
}

// 一次故障要加的计数项（design.md"DPC 的步骤"第 5 步的计数）：按位给出，页错误与总线读错误可能同时置起。
//   页错误按 STATUS 的 bit5 分成读与写两项，总线读错误总是一项
#define RKG_VID_IRQ_KIND_PAGE_RD  0u     // 页错误、读访问
#define RKG_VID_IRQ_KIND_PAGE_WR  1u     // 页错误、写访问
#define RKG_VID_IRQ_KIND_BUS      2u     // 总线读错误
#define RKG_VID_IRQ_KIND_COUNT    3u

static __inline uint32_t
RkgVidIrqFaultKinds (const RKG_VID_MMU_FAULT *F)
{
  uint32_t Bits = 0u;

  if ((F->Kind & RKG_VID_MMU_FLT_PAGE) != 0u) {
    Bits |= (F->Write != 0u) ? (1u << RKG_VID_IRQ_KIND_PAGE_WR) : (1u << RKG_VID_IRQ_KIND_PAGE_RD);
  }
  if ((F->Kind & RKG_VID_MMU_FLT_BUS) != 0u) {
    Bits |= 1u << RKG_VID_IRQ_KIND_BUS;
  }
  return Bits;
}

// ISR 的故障现场先到先留（第 2 版 IOMMU 的每一组一份）：一组连续两次中断时，第二次的 ISR 可能早于 DPC 取走第一次的
//   读数，后写的一方会把 `PAGE_FAULT_ADDR` 与 `STATUS` 换成第二次的值，而待处理位里第一次的页错误位还在——DPC 于是拿
//   第一次的故障种类配上第二次的地址与状态。这两个读数是上报给系统的故障地址与读写标志（DPC 经引擎描述的 FaultDecode
//   解出，vidPfScene 拷下、vidPfReport 上报），不是只给日志与计数用的：待处理位里已经有页错误位时不覆写，保留第一次的
//   那一份。
//   PendNow 是 `IrqPendMmu[组]` 的当前读数，Ist 是本次认领到的 INT_STATUS。返回 1 = 保留已有的现场、不写；
//   0 = 照常写入。本组没有认领到中断时不问这个问题（调用点已提前返回），因此 Ist 只参与"这一次到底有没有中断"的判断
static __inline uint32_t
RkgVidMmuIsrKeepScene (uint32_t PendNow, uint32_t Ist)
{
  if ((PendNow & RKG_VID_MMU_INT_PAGE) == 0u) {
    return 0u;
  }
  return ((Ist & RKG_VID_MMU_INT_BOTH) != 0u) ? 1u : 0u;
}

// 两组 INT_MASK 的两个写值（design.md 的"屏蔽与标志的先后"）。0 是两位都屏蔽，3 是页错误与总线读错误两位
#define RKG_VID_IRQ_MASK_OFF      0x00000000u
#define RKG_VID_IRQ_MASK_ON       RKG_VID_MMU_INT_BOTH

// 两组 INT_MASK 的开关表：上电链的第 9 步写两位、下电链的第 1 步写 0。每笔读回核对整字。组 0 在窗口的 0x71C、
//   组 1 在 0x75C（组基址 +0x1C）。两张表各两笔，先组 0 后组 1
#define RKG_VID_SEQ_IRQ_MASK_STEPS  2u

static const RKG_VID_SEQ_STEP RkgVidSeqIrqOn[RKG_VID_SEQ_IRQ_MASK_STEPS] = {
  { 9, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDEC0, 0u, 0x71Cu, RKG_VID_IRQ_MASK_ON, 0xFFFFFFFFu, RKG_VID_IRQ_MASK_ON, 0u },
  { 9, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDEC0, 0u, 0x75Cu, RKG_VID_IRQ_MASK_ON, 0xFFFFFFFFu, RKG_VID_IRQ_MASK_ON, 0u },
};

static const RKG_VID_SEQ_STEP RkgVidSeqIrqOff[RKG_VID_SEQ_IRQ_MASK_STEPS] = {
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDEC0, 0u, 0x71Cu, RKG_VID_IRQ_MASK_OFF, 0xFFFFFFFFu, 0u, 0u },
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDEC0, 0u, 0x75Cu, RKG_VID_IRQ_MASK_OFF, 0xFFFFFFFFu, 0u, 0u },
};

// 打开屏蔽（上电链的第 9 步）：返回 1 = 两笔都写好并读回，0 = 停在失败步，Fail 填步号、偏移与读数
static __inline uint32_t
RkgVidSeqIrqMaskOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  return RkgVidSeqRun(RkgVidSeqIrqOn, RKG_VID_SEQ_IRQ_MASK_STEPS, Cb, Ctx, Rec, Fail);
}

// 屏蔽（下电链的第 1 步与上电链失败时的回退）：返回值与 RkgVidSeqIrqMaskOn 相同
static __inline uint32_t
RkgVidSeqIrqMaskOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  return RkgVidSeqRun(RkgVidSeqIrqOff, RKG_VID_SEQ_IRQ_MASK_STEPS, Cb, Ctx, Rec, Fail);
}

// "屏蔽与标志的先后"的状态表（design.md 那一节）：每一步之后的不变量是"两组 INT_MASK 非 0 时标志必为真"。
//   上电链：屏蔽写 0 → 置标志 → 屏蔽写两位；下电链：屏蔽写 0 → 清标志 → 关闭分页 → 下电。硬件入口
//   （video_hw.c 的 vidBringUp 与 RkgVidLifeDown）按这个顺序调用，主机单测按同一张表核对，顺序错的组合由本函数
//   判为 0
#define RKG_VID_IRQ_EV_OPEN_PAGING    0u   // 打开分页：两组 INT_MASK ← 0（打开分页表的第 6 子步）
#define RKG_VID_IRQ_EV_SET_RUNNING    1u   // 经同步例程置"视频在运行"
#define RKG_VID_IRQ_EV_UNMASK         2u   // 上电链第 9 步：两组 INT_MASK ← 页错误与总线错两位
#define RKG_VID_IRQ_EV_MASK           3u   // 下电链第 1 步：两组 INT_MASK ← 0
#define RKG_VID_IRQ_EV_CLEAR_RUNNING  4u   // 经同步例程清"视频在运行"

typedef struct _RKG_VID_IRQ_ORDER {
  uint32_t Running;   // 1 = 视频在运行
  uint32_t Mask;      // 两组 INT_MASK 的当前写值：0 或 RKG_VID_IRQ_MASK_ON
} RKG_VID_IRQ_ORDER;

// 走一步：返回 1 = 顺序正确并已更新 Out；0 = 这一步会破坏不变量（Out 不变）
static __inline uint32_t
RkgVidIrqOrderStep (const RKG_VID_IRQ_ORDER *In, uint32_t Ev, RKG_VID_IRQ_ORDER *Out)
{
  RKG_VID_IRQ_ORDER S = *In;

  switch (Ev) {
  case RKG_VID_IRQ_EV_OPEN_PAGING:
    if (S.Mask != RKG_VID_IRQ_MASK_OFF) {
      return 0u;                                  // 重新打开分页之前屏蔽一定已经写回 0
    }
    break;
  case RKG_VID_IRQ_EV_SET_RUNNING:
    S.Running = 1u;
    break;
  case RKG_VID_IRQ_EV_UNMASK:
    if (S.Running == 0u) {
      return 0u;                                  // 标志还没置就开屏蔽：中断到来时 ISR 不读、不认领
    }
    S.Mask = RKG_VID_IRQ_MASK_ON;
    break;
  case RKG_VID_IRQ_EV_MASK:
    S.Mask = RKG_VID_IRQ_MASK_OFF;
    break;
  case RKG_VID_IRQ_EV_CLEAR_RUNNING:
    if (S.Mask != RKG_VID_IRQ_MASK_OFF) {
      return 0u;                                  // 先清标志再屏蔽：屏蔽之前的最后一路中断被丢掉
    }
    S.Running = 0u;
    break;
  default:
    return 0u;
  }
  if (Out != NULL) {
    *Out = S;
  }
  return 1u;
}

// video_vsi_calc.h：AV1 解码器的 Verisilicon IOMMU 1.2（VSI）的纯逻辑——页表项、目录项与 PTA 项的编码与反解、
//   IOVA 的两级下标、打开分页、关闭分页、刷 TLB 与切换目录四张步骤表（执行器 RkgVidSeqRun 原样复用）、
//   中断状态与故障的解码。寄存器偏移与页表格式见 docs\video\iommu\vsi-iommu\platform.md，四张表的设计与
//   选择见同目录 design.md。只计算、不访问硬件：输入是调用方算好的表页物理地址与执行器回调读到的值，输出
//   编码结果、要写的寄存器内容与故障的解读；打开与切换分页的硬件入口在 video_av1_hw.c（上电链与作业路径），
//   影子表按本文件的编码写（shadow 路径）；test\hosttest_core.c 直接包含本文件做单测（run-core.ps1 只链接
//   固定的几份 .c，所以纯函数一律放头文件）。写法对照 video_calc.h 的同类各节（瑞芯微 IOMMU 第 2 版）。
// 文档：VID-MMU-VSI
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

// 基础类型 uint32_t / uint64_t：本头可以作为翻译单元的第一个头包含，编码一节在 include video_calc.h 之前就要
//   用到它们，不能靠 video_calc.h 带入（rk3588gpu_wddm.h 在内核态用编译器内建类型、在用户态用 <stdint.h>）。
#include "rk3588gpu_wddm.h"

// 本文件与 video_calc.h 互相引用：本文件的编码一节在前、四张步骤表在后，video_calc.h 在它的影子页表一节
//   include 本文件（见下面"四张步骤表"之前）。编码一节只用到本文件自己的常量与编码函数，必须在 include
//   video_calc.h 之前——影子同步按本文件的编码写 VSI 格式的表；步骤表要 RKG_VID_SEQ_STEP / RKG_VID_SEQ_CB /
//   RkgVidSeqRun（定义在 video_calc.h 的前半），必须在 include 之后。`#pragma once` 让后进入的一方跳过，因此
//   无论哪个头先被包含，编码的定义都先于影子节、执行器的类型都先于步骤表。改这两个头时保持这个次序。

// ---- MMIO 空间与寄存器偏移 -------------------------------------------------------------------------------------------
// RKG_VID_SP_VSI 是执行器 Space 的第 4 个取值（PMU 0、CRU 1、vdec0 窗口 2 之后）：偏移是 AV1 的 VSI IOMMU
//   窗口（0xFDCA0000，RKG_VID_WIN_AV1_MMU_*）内的偏移。执行器的写前通知（RkgVidSeqLogBefore）只覆盖 PMU 与
//   vdec0 两个空间；本空间的写前日志与落盘由驱动的 MMIO 写回调做（回调收到 Space 与偏移，写寄存器之前写一行
//   D 级日志并落盘，规则与第 2 版相同，接入的路径落实），模拟寄存器的单测同时核对通知次数为 0。
#define RKG_VID_SP_VSI           3u

// 寄存器偏移（窗口内）。没有 ID、屏蔽与命令寄存器，没有停顿；`0x390`（PTA 高半）与 `0x3B4` 两份都不写
#define RKG_VID_VSI_FLUSH        0x184u  // 刷 TLB：写 BIT4 启动整表清除，再写 0 结束
#define RKG_VID_VSI_CONFIG1      0x1ACu  // 打开分页时写 BIT28（out of bound 位）
#define RKG_VID_VSI_EXC          0x380u  // 写：AHB 异常控制（打开分页时写 BIT0）；读：故障 IOVA
#define RKG_VID_VSI_STATUS       0x384u  // 中断状态：低 3 位，写 0 清除
#define RKG_VID_VSI_CTRL         0x388u  // bit0 = 分页打开；写 0 关闭。可读（厂商驱动读过它再决定写不写打开序列）
#define RKG_VID_VSI_PTA          0x38Cu  // PTA 的物理地址（编码同 PTA[0]，见下）

#define RKG_VID_VSI_EN_BIT       0x00000001u   // 0x388 与 0x380 的 BIT0
#define RKG_VID_VSI_FLUSH_BIT    0x00000010u   // 0x184 的 BIT4
#define RKG_VID_VSI_OOB_BIT      0x10000000u   // 0x1AC 的 BIT28：主线打开分页时写 1，确切语义没有资料
#define RKG_VID_VSI_IRQ_MASK     0x00000007u   // 0x384 的低 3 位：三个状态位，含义未查到，原样记录

// ---- 页表：PTA（只用第 0 项）→ 目录 1024 × u32 → 页表 1024 × u32，各 4 KiB -------------------------------------------
// 编码依据：主线 vsi_mk_pta / vsi_mk_dte / vsi_mk_pte 与它们的解码 [参考: ext-src/linux-mainline-video/drivers/
//   iommu/vsi-iommu.c:91-127、:146-175]。IOVA 是 32 位：[31:22] 选目录项、[21:12] 选页表项、[11:0] 页内偏移。
//   目录项与 PTA 项只存 32 位，表页必须在 4 GiB 以下（主线两表都用 GFP_DMA32 分配）；页表项能表示 40 位。
//   与瑞芯微第 2 版的差异：两级变三级（PTA 在前）；页表项高 8 位的两个半字节次序相反（第 2 版 [11:8] 放
//   PA[35:32]、[7:4] 放 PA[39:36]，VSI 合成一个半字节放 [11:4]）；PA < 4 GiB 时两者只差 bit1（第 2 版的可读位，
//   VSI 没有这一位，硬件是否忽略它未确认）；目录项只存 32 位；切换目录不能用停顿（没有停顿与命令寄存器）。
//   编码函数不判页表项 PA 的上限，40 位以上静默截断（与第 2 版一致）；目录项与 PTA 项为 0、低 12 位不为 0 或
//   ≥ 4 GiB 时返回失败。

#define RKG_VID_VSI_PA_32        0x00000000FFFFFFFFull   // 目录项与 PTA 项的 32 位上限（表页 < 4 GiB）

// 页表项的属性位：只有有效与可写，没有第 2 版的 bit1 可读（一律写 0，见上面的差异）
#define RKG_VID_VSI_PTE_VALID    0x00000001u
#define RKG_VID_VSI_PTE_WRITE    0x00000004u
#define RKG_VID_VSI_PTE_FLAGS    (RKG_VID_VSI_PTE_VALID | RKG_VID_VSI_PTE_WRITE)

// 页表项：PA[31:12] 放 [31:12]、PA[39:32] 放 [11:4]，[3:0] 放属性位。编码之后 RkgVidVsiPtePa 解回原物理地址
static __inline uint32_t
RkgVidVsiPte (uint64_t Pa, uint32_t Flags)
{
  return (uint32_t)(Pa & 0xFFFFF000u) |
         (uint32_t)((Pa & 0x000000FF00000000ull) >> 28) |   // 物理地址 [39:32] → 表项 [11:4]
         (Flags & RKG_VID_VSI_PTE_FLAGS);
}

static __inline uint64_t
RkgVidVsiPtePa (uint32_t Pte)
{
  return ((uint64_t)((Pte >> 4) & 0xFFu) << 32) | (uint64_t)(Pte & 0xFFFFF000u);
}

// 目录项：页表页的物理地址 & 0xFFFFFFC0（硬件只保存 [31:6]，页表页按 4 KiB 对齐）加 bit0 有效。
//   三种情形编不出，返回 0，*Ent 不写：地址为 0、低 12 位不为 0、页表页 ≥ 4 GiB（编码只存 32 位）。
//   前两种同样要拒：硬件只保存 [31:6]，非 4 KiB 对齐的地址会被截成另一页；地址 0 会让单元按物理地址 0 走表。
//   无效项的整字为 0，由调用者直接写 0
#define RKG_VID_VSI_DTE_VALID    0x00000001u
#define RKG_VID_VSI_DTE_MASK     0xFFFFFFC0u

static __inline uint32_t
RkgVidVsiDte (uint64_t PtPa, uint32_t *Ent)
{
  if (PtPa == 0ull || (PtPa & 0xFFFull) != 0ull || PtPa > RKG_VID_VSI_PA_32) {
    return 0u;
  }
  *Ent = (uint32_t)(PtPa & RKG_VID_VSI_DTE_MASK) | RKG_VID_VSI_DTE_VALID;
  return 1u;
}

static __inline uint64_t
RkgVidVsiDtePa (uint32_t Dte)
{
  return (uint64_t)(Dte & RKG_VID_VSI_DTE_MASK);
}

// PTA 的第 0 项：目录的物理地址 & 0xFFFFFC00（硬件只保存 [31:10]），低位 0 = 4 KiB 页。
//   与目录项同一判定次序（地址为 0、低 12 位不为 0、≥ 4 GiB）编不出时返回 0，*Ent 不写：硬件只保存 [31:10]，
//   非 4 KiB 对齐的地址会被截成另一页，地址 0 会让单元按物理地址 0 找目录
#define RKG_VID_VSI_PTA_4K       0x00000000u   // 模式 0 = 4 KiB 页
#define RKG_VID_VSI_PTA_MASK     0xFFFFFC00u

static __inline uint32_t
RkgVidVsiPta (uint64_t DirPa, uint32_t *Ent)
{
  if (DirPa == 0ull || (DirPa & 0xFFFull) != 0ull || DirPa > RKG_VID_VSI_PA_32) {
    return 0u;
  }
  *Ent = (uint32_t)(DirPa & RKG_VID_VSI_PTA_MASK) | RKG_VID_VSI_PTA_4K;
  return 1u;
}

static __inline uint64_t
RkgVidVsiPtaPa (uint32_t Pta)
{
  return (uint64_t)(Pta & RKG_VID_VSI_PTA_MASK);
}

// 一个 IOVA 在页表里的位置：目录项下标与页表项下标。影子同步与页错误的读回诊断按它定位（影子的两个下标与
//   第 2 版相同：[31:22] 与 [21:12]）
typedef struct _RKG_VID_VSI_SLOT {
  uint32_t Dir;   // (Iova >> 22) & 0x3FF
  uint32_t Pte;   // (Iova >> 12) & 0x3FF
} RKG_VID_VSI_SLOT;

static __inline RKG_VID_VSI_SLOT
RkgVidVsiSlot (uint32_t Iova)
{
  RKG_VID_VSI_SLOT S;

  S.Dir = (Iova >> 22) & 0x3FFu;
  S.Pte = (Iova >> 12) & 0x3FFu;
  return S;
}

// ---- 中断状态与故障的解读 --------------------------------------------------------------------------------------------
// ISR 读 0x384，& 7 非 0 时读 0x380 得故障 IOVA，写 0x384 ← 0 清源 [参考: ext-src/linux-mainline-video/drivers/
//   iommu/vsi-iommu.c:192-216]。不复位，没有"已处理"命令与读写方向位，三个状态位的含义未查到——原样记下，
//   交给 DPC 写日志。Kind 为 0 时没有中断，调用者跳过 0x380 与清源。
typedef struct _RKG_VID_VSI_FAULT {
  uint32_t Status;   // 0x384 的原值（低 3 位有效）
  uint32_t Kind;     // 原值 & 0x7；0 = 没有中断
  uint32_t Iova;     // 0x380 的读数：故障 IOVA
  uint32_t Clear;    // 写给 0x384 的清源值，恒为 0
} RKG_VID_VSI_FAULT;

static __inline void
RkgVidVsiFault (uint32_t Status, uint32_t Iova, RKG_VID_VSI_FAULT *Out)
{
  Out->Status = Status;
  Out->Kind = Status & RKG_VID_VSI_IRQ_MASK;
  Out->Iova = Iova;
  Out->Clear = 0u;
}

// ---- 四张步骤表（打开分页、关闭分页、刷 TLB、切换目录） --------------------------------------------------------------
// 执行器 RkgVidSeqRun 与步骤结构在 video_calc.h 的前半，两节互相引用，include 放在这里（次序见文件开头）。
#include "video_calc.h"
// 表按 docs\video\iommu\vsi-iommu\design.md 逐值生成，是纯代码，执行器 RkgVidSeqRun 原样复用（video_calc.h）：
//   经 RKG_VID_SEQ_CB 的四个回调访问寄存器，主机单测用模拟寄存器运行同一份代码。Space 恒为 RKG_VID_SP_VSI，
//   偏移是 VSI 窗口内的偏移，写都是整字直写，不读改写。没有停顿与命令寄存器，所以没有 RKG_VID_SEQ_CMDWAIT
//   与重发；轮询只有读回 0x388 bit0 的一个点（打开与切换的末步）。Pta 参数是写进 0x38C 的 PTA 页物理地址；
//   PTA[0] 里写目录的编码地址（RkgVidVsiPta），目录编不出（0、非 4 KiB 对齐或 ≥ 4 GiB）时调用者先失败，不进表。

// 步骤表的一行：Space 恒为 VSI 窗口，没有条件子步
static __inline void
RkgVidVsiStep (RKG_VID_SEQ_STEP *S, uint32_t No, uint32_t Op, uint32_t Off, uint32_t Val,
               uint32_t Mask, uint32_t Expect)
{
  S->No = (uint8_t)No;
  S->Op = (uint8_t)Op;
  S->Space = (uint8_t)RKG_VID_SP_VSI;
  S->IfRec0 = 0u;
  S->Off = Off;
  S->Val = Val;
  S->Mask = Mask;
  S->Expect = Expect;
  S->RdOff = 0u;
}

// 刷 TLB（design.md"刷 TLB"）：写 0x184 ← BIT4，再写 0。写 0 结束清除，两次写之间不轮询（主线与厂商刷完
//   都不等待）。返回写进去的子步数，恒为 2。打开分页与切换目录的中间一步用它；单独调用走 RkgVidVsiFlush
#define RKG_VID_VSI_FLUSH_STEPS  2u

static __inline uint32_t
RkgVidVsiFlushTable (uint32_t No, RKG_VID_SEQ_STEP *T)
{
  RkgVidVsiStep(&T[0], No, RKG_VID_SEQ_WRITE, RKG_VID_VSI_FLUSH, RKG_VID_VSI_FLUSH_BIT, 0u, 0u);
  RkgVidVsiStep(&T[1], No, RKG_VID_SEQ_WRITE, RKG_VID_VSI_FLUSH, 0u, 0u, 0u);
  return 2u;
}

// 打开分页（design.md"打开分页"；Pta 是写进 0x38C 的 PTA 页物理地址，PTA[0] 里写目录的编码地址，见
//   RkgVidVsiPta）。6 个设计步 7 个子步：按主线挂接路径的次序
//   无条件写四笔（PTA、BIT28、AHB 异常、打开分页），随后刷 TLB，读回 0x388 bit0 为 1。调用前提是分页已经关闭
//   （上电链在单元刚上电时、复位在 0x388 ← 0 之后、下面的切换目录在先关闭分页之后执行这张表）：开发板实测分页打开时改写 0x38C
//   不生效，PTA 只在分页由关到开时生效，与厂商只在 bit0 为 0 时才写打开序列的做法一致（见下面切换目录的说明与
//   design.md 的"设计选择"）。另一个前提是"能否访问 AV1"判定已通过
#define RKG_VID_VSI_ON_STEPS     7u

static __inline void
RkgVidVsiOnTable (uint32_t Pta, RKG_VID_SEQ_STEP *T)
{
  uint32_t N = 0u;

  /* 1 写 PTA 的物理地址（设备级空目录或本进程的 PTA 页，编码见 RkgVidVsiPta） */
  RkgVidVsiStep(&T[N++], 1u, RKG_VID_SEQ_WRITE, RKG_VID_VSI_PTA, Pta, 0u, 0u);
  /* 2 写 0x1AC ← BIT28（out of bound 位，主线打开分页时写 1） */
  RkgVidVsiStep(&T[N++], 2u, RKG_VID_SEQ_WRITE, RKG_VID_VSI_CONFIG1, RKG_VID_VSI_OOB_BIT, 0u, 0u);
  /* 3 写 0x380 ← BIT0（AHB 异常控制：故障时按异常应答而不是挂死总线） */
  RkgVidVsiStep(&T[N++], 3u, RKG_VID_SEQ_WRITE, RKG_VID_VSI_EXC, RKG_VID_VSI_EN_BIT, 0u, 0u);
  /* 4 写 0x388 ← BIT0（打开分页） */
  RkgVidVsiStep(&T[N++], 4u, RKG_VID_SEQ_WRITE, RKG_VID_VSI_CTRL, RKG_VID_VSI_EN_BIT, 0u, 0u);
  /* 5 刷 TLB：打开之前留下的表项作废 */
  N += RkgVidVsiFlushTable(5u, &T[N]);
  /* 6 读回 0x388，bit0 为 1（分页已打开） */
  RkgVidVsiStep(&T[N++], 6u, RKG_VID_SEQ_POLL, RKG_VID_VSI_CTRL, RKG_VID_VSI_EN_BIT, RKG_VID_VSI_EN_BIT, 0u);
}

// 关闭分页（design.md"关闭分页"）：0x388 ← 0，一笔写，没有读回核对。寄存器写即时生效，调用点（下电链与
//   探测的下电阶段）随后断开电源域，断电把寄存器清回 0；这一笔之前视频中断已经屏蔽，不会与 ISR 交错
#define RKG_VID_VSI_OFF_STEPS    1u

static __inline void
RkgVidVsiOffTable (RKG_VID_SEQ_STEP *T)
{
  RkgVidVsiStep(&T[0], 1u, RKG_VID_SEQ_WRITE, RKG_VID_VSI_CTRL, 0u, 0u, 0u);
}

// 切换目录（design.md"切换页目录"；Pta 是本进程写进 0x38C 的 PTA 页物理地址，PTA[0] 里写目录的编码地址，见
//   RkgVidVsiPta）。7 个设计步 8 个子步：先关闭分页（0x388 ← 0），再按打开分页的整张表写 PTA、BIT28、AHB 异常、
//   打开分页、刷 TLB，读回 0x388 bit0 为 1。
//   为什么先关闭：开发板实测，分页打开时只改写 0x38C 再刷 TLB，单元仍按改写之前的目录翻译——作业指向设备级
//   空目录，第一笔访问就报总线错误（swreg1 bit13）。PTA 只在分页由关到开时生效，与厂商驱动只在 0x388 bit0 为 0
//   时写 0x38C 的做法一致；上电链与复位的重新打开都在分页关闭之后写 0x38C，开发板上 PTA 生效。
//   与第 2 版不同：不进停顿——VSI 没有停顿与命令寄存器。只在单元空闲时切换（队首作业开始之前，上一个作业已报
//   完成），由调用者保证；分页关闭的几笔写之间单元不发起访问。
#define RKG_VID_VSI_SW_STEPS     (RKG_VID_VSI_OFF_STEPS + RKG_VID_VSI_ON_STEPS)

static __inline void
RkgVidVsiSwitchTable (uint32_t Pta, RKG_VID_SEQ_STEP *T)
{
  uint32_t I;

  /* 1 关闭分页（0x388 ← 0）：PTA 的改写要在分页关闭之后才生效 */
  RkgVidVsiOffTable(&T[0]);
  /* 2～7 打开分页的整张表：写本进程 PTA、BIT28、AHB 异常、打开分页、刷 TLB、读回 bit0 为 1。设计步号接在
     关闭的一步之后，失败行的步号与 RkgVidAv1VsiStepName 的名称按这个编号 */
  RkgVidVsiOnTable(Pta, &T[RKG_VID_VSI_OFF_STEPS]);
  for (I = RKG_VID_VSI_OFF_STEPS; I < RKG_VID_VSI_SW_STEPS; I++) {
    T[I].No = (uint8_t)(T[I].No + 1u);
  }
}

// 四张表的执行入口：填表、跑 RkgVidSeqRun。表都没有条件子步，Rec 用一个元素清零即可。
//   返回 1 = 完成；0 = 失败（Fail 填步号、Space、偏移、期望值与最后读数；唯一的轮询点是 0x388 的读回，
//   每 1 µs 读一次、超时 10 ms，没有命令重发）
static __inline uint32_t
RkgVidVsiOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Pta, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_STEP T[RKG_VID_VSI_ON_STEPS];
  uint32_t Rec[1] = { 0u };

  RkgVidVsiOnTable(Pta, T);
  return RkgVidSeqRun(T, RKG_VID_VSI_ON_STEPS, Cb, Ctx, Rec, Fail);
}

static __inline uint32_t
RkgVidVsiOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_STEP T[RKG_VID_VSI_OFF_STEPS];
  uint32_t Rec[1] = { 0u };

  RkgVidVsiOffTable(T);
  return RkgVidSeqRun(T, RKG_VID_VSI_OFF_STEPS, Cb, Ctx, Rec, Fail);
}

static __inline uint32_t
RkgVidVsiFlush (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_STEP T[RKG_VID_VSI_FLUSH_STEPS];
  uint32_t Rec[1] = { 0u };

  RkgVidVsiFlushTable(1u, T);
  return RkgVidSeqRun(T, RKG_VID_VSI_FLUSH_STEPS, Cb, Ctx, Rec, Fail);
}

static __inline uint32_t
RkgVidVsiSwitch (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Pta, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_STEP T[RKG_VID_VSI_SW_STEPS];
  uint32_t Rec[1] = { 0u };

  RkgVidVsiSwitchTable(Pta, T);
  return RkgVidSeqRun(T, RKG_VID_VSI_SW_STEPS, Cb, Ctx, Rec, Fail);
}

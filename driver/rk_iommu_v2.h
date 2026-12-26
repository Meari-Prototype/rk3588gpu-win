// rk_iommu_v2.h：瑞芯微 IOMMU 第 2 版的纯逻辑——各单元 IOMMU 的 Bank、组内寄存器偏移与位、表项编码、空页目录、
//   故障解码，打开分页、关闭分页、清 TLB 与切换页目录的步骤表，以及按 Bank 执行这些表的入口。视频单元（vdec0、
//   编码核、vdec1、VDPU121、rkjpegd 等）与 VOP2 的 vop_mmu 共用同一份：video_calc.h 在开头包含本头，vopmmu.c 与
//   vopmmu_calc.c 直接包含本头，不借视频的整个私有头。只依赖执行器头 video_seq_calc.h（步骤结构、回调与
//   RkgVidSeqRun）。寄存器偏移与位的依据见 docs\video\iommu\rk-iommu\platform.md，步骤表见同目录 design.md。
// 文档：VID-MMU-RKMMU、KMD-MEM-SCAN
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_seq_calc.h"   // RKG_VID_SEQ_STEP / RKG_VID_SEQ_CB / RKG_VID_SEQ_FAIL、RKG_VID_SP_VDEC0 与执行器 RkgVidSeqRun

// ---- 瑞芯微 IOMMU 第 2 版（vdec0 与编码核各两组）：表项编码、故障解码与三张步骤表 -------------------------------------
// 按 docs\video\iommu\rk-iommu\design.md 与同目录 platform.md：寄存器偏移、状态位与命令码见 platform.md，步骤表、
//   超时与命令重发、故障的读取与清除见 design.md。两组的组内偏移相同，组基址与寄存器组按单元给出（RKG_VID_MMU_BANK）：
//    vdec0 的两组在窗口内 +0x700 与 +0x740，寄存器组 RKG_VID_SP_VDEC0（RkgVidMmuBankVdec0）；
//    编码核的两组在它的 IOMMU 组窗口内 +0x00 与 +0x40，寄存器组 RKG_VID_SP_VENC_MMU（首址表在 video_venc_calc.h）。
//   每组 0x40 字节。打开分页先组 0 后组 1，关闭分页相反。步骤表的 Off 是窗口内偏移（组基址 + 组内偏移）。本段只有
//   纯代码：寄存器由 RKG_VID_SEQ_CB 的四个回调访问，主机单测用模拟寄存器运行同一份表，video_hw.c 与
//   video_venc_hw.c 的硬件入口提供 MMIO 回调。三个不带 Bank 参数的入口固定用 vdec0 的两组，vdec0 的调用点不传基址。
// RKG_VID_MMU_GROUPS 是一个 IOMMU 的组数上限：按组定长的数组都按它取长度。按 Bank 走的入口（打开、关闭、切换）
//   按 Bank->Groups 循环，VDPU121 与 rkjpegd 的 IOMMU 各只有 1 组
#define RKG_VID_MMU_GROUPS        2u
static const uint16_t RkgVidMmuBase[RKG_VID_MMU_GROUPS] = { 0x700u, 0x740u };

// 一个单元的 IOMMU：各组的组基址（窗口内偏移）、执行器的寄存器组取值、组数与是否强制复位。几项总是一起用，三个 Bank
//   入口按它区分单元。
//   ForceReset：打开分页之前是否发强制复位（命令 6），照厂商 rk_iommu_force_reset 的条件——IOMMU 节点没有
//   rockchip,disable-mmu-reset 时发。vdec0、编码核与 vdec1 的节点带这个属性，填 0；VDPU121 与 rkjpegd 的节点没有，填 1
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:585-592、:1654-1655]
typedef struct _RKG_VID_MMU_BANK {
  const uint16_t *Base;       // 各组的组基址，Groups 项
  uint8_t         Space;      // RKG_VID_SP_VDEC0（vdec0）、RKG_VID_SP_VENC_MMU（编码核）等寄存器组
  uint8_t         Groups;     // 组数：1 或 2（不大于 RKG_VID_MMU_GROUPS）
  uint8_t         ForceReset; // 1 = 每组的打开步骤之前插强制复位四步（RkgVidMmuOnTable）；0 = 不发命令 6
  uint8_t         GateNoCheck; // 1 = 打开步骤第 7 步只写 AUTO_GATING 的 bit31、不按读回判失败（VOP 的 Bank）；
                               //   0 = 照视频的读回核对 bit31。其余单元的 Bank 不写这一项，取 0
} RKG_VID_MMU_BANK;

// vdec0 的两组：RkgVidMmuOnRun、RkgVidMmuOffRun、RkgVidMmuSwitchRun 三个不带 Bank 参数的入口用这一份
static const RKG_VID_MMU_BANK RkgVidMmuBankVdec0 = { RkgVidMmuBase, RKG_VID_SP_VDEC0, 2u, 0u };

// 组内偏移
#define RKG_VID_MMU_DTE_ADDR      0x00u   // 页目录的物理地址（第 2 版编码）
#define RKG_VID_MMU_STATUS        0x04u   // 状态位
#define RKG_VID_MMU_COMMAND       0x08u   // 写命令码
#define RKG_VID_MMU_PAGE_FAULT    0x0Cu   // 最近一次页错误的 IOVA
#define RKG_VID_MMU_INT_RAWSTAT   0x14u   // 不经屏蔽的中断状态：只读，作业失败与复位时作诊断读数
                                          //   [参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:38]
#define RKG_VID_MMU_INT_CLEAR     0x18u   // 写 1 清中断
#define RKG_VID_MMU_INT_MASK      0x1Cu   // 中断屏蔽，0 = 全部屏蔽
#define RKG_VID_MMU_INT_STATUS    0x20u   // 屏蔽后的中断状态
#define RKG_VID_MMU_AUTO_GATING   0x24u   // bit31 置 1 关闭取页目录的时限

// DTE_ADDR 读回核对的掩码。硬件仅保存写入值的 [31:4]，低 4 位读回为 0：当第 4 步按整字比较写值与读回值时，编码
//   写在 bit0 的有效位无法读出，核对必然判为失败，因此按本掩码仅比较 [31:4]，写入值不变。
//   依据：主线的地址掩码 RK_DTE_PT_ADDRESS_MASK_V2 = GENMASK_ULL(31, 4)；主线写 DTE_ADDR 用 mk_dtentries
//   （即 rk_mk_dte_v2，带有效位），读回核对用 pt_address 得到的地址形式、不带有效位
//   [参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:198、:233、:524-527、:959]。
//   开发板实测：写 0x4BF1D401 读回 0x4BF1D400、写 0x08E67101 读回 0x08E67100，读回的其余各位正确。
#define RKG_VID_MMU_DTE_RD_MASK   0xFFFFFFF0u

// STATUS 的位
#define RKG_VID_MMU_ST_PAGING     0x00000001u   // 分页已打开
#define RKG_VID_MMU_ST_FAULT      0x00000002u   // 有未处理的页错误
#define RKG_VID_MMU_ST_STALL      0x00000004u   // 已停顿
#define RKG_VID_MMU_ST_FAULT_WR   0x00000020u   // 页错误由写访问引起

// COMMAND 的命令码
#define RKG_VID_MMU_CMD_ON        0u      // 打开分页
#define RKG_VID_MMU_CMD_OFF       1u      // 关闭分页
#define RKG_VID_MMU_CMD_STALL     2u      // 进入停顿
#define RKG_VID_MMU_CMD_UNSTALL   3u      // 退出停顿
#define RKG_VID_MMU_CMD_ZAP       4u      // 清除整个 TLB
#define RKG_VID_MMU_CMD_FLT_DONE  5u      // 页错误已处理
#define RKG_VID_MMU_CMD_FORCE_RST 6u      // 强制复位：清这个 IOMMU 的全部寄存器，完成后各组 DTE_ADDR 读 0
                                          //   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:70]

// INT_STATUS、INT_CLEAR、INT_MASK 的位
#define RKG_VID_MMU_INT_PAGE      0x00000001u   // 页错误
#define RKG_VID_MMU_INT_BUS       0x00000002u   // 总线读错误
#define RKG_VID_MMU_INT_BOTH      (RKG_VID_MMU_INT_PAGE | RKG_VID_MMU_INT_BUS)

// AUTO_GATING 的 bit31（关闭取页目录的时限）与 bit1（mmu_cfg_mode：1 = 配置立即生效）
#define RKG_VID_MMU_GATE_B31      0x80000000u
#define RKG_VID_MMU_GATE_B1       0x00000002u

// 表项的属性位与物理地址的掩码。可读与可写两位属于影子页表（VID-MMU-SHAD），空页目录没有有效项
#define RKG_VID_MMU_ENT_VALID     0x00000001u   // 有效
#define RKG_VID_MMU_ENT_READ      0x00000002u   // 页表项：可读
#define RKG_VID_MMU_ENT_WRITE     0x00000004u   // 页表项：可写
#define RKG_VID_MMU_ENT_FLAGS     0x0000000Fu
#define RKG_VID_MMU_PA_40         0x000000FFFFFFFFFFull   // 40 位物理地址

// 第 2 版编码：物理地址 [31:12] 放 [31:12]、[35:32] 放 [11:8]、[39:36] 放 [7:4]，[3:0] 放属性位。目录项、页表项
//   与 DTE_ADDR 用同一编码（design.md"表项编码"）；编码之后 RkgVidMmuEntPa 解回原物理地址。
//   依据：主线 rk_mk_dte_v2 与 rk_mk_pte_v2 同一套移位 [参考: ext-src/linux-mainline-video/drivers/iommu/
//   rockchip-iommu.c:214-234]
static __inline uint32_t
RkgVidMmuEnt (uint64_t Pa, uint32_t Flags)
{
  uint64_t V = (Pa & 0x00000000FFFFF000ull) |
               ((Pa & 0x0000000F00000000ull) >> 24) |   // 物理地址 [35:32] → 表项 [11:8]
               ((Pa & 0x000000F000000000ull) >> 32);   // 物理地址 [39:36] → 表项 [7:4]

  return (uint32_t)(V & 0xFFFFFFF0ull) | (Flags & RKG_VID_MMU_ENT_FLAGS);
}

// 解码：去掉属性位，物理地址补齐 40 位
static __inline uint64_t
RkgVidMmuEntPa (uint32_t Ent)
{
  return (((uint64_t)(Ent & 0x000000F0u) << 32) |     // 表项 [7:4] → 物理地址 [39:36]
          ((uint64_t)(Ent & 0x00000F00u) << 24) |     // 表项 [11:8] → 物理地址 [35:32]
          (uint64_t)(Ent & 0xFFFFF000u)) & RKG_VID_MMU_PA_40;
}

// 设备级的空页目录（design.md"空页目录"）：1024 项 × 4 字节 = 4 KiB，全部为 0（所有项无效）。当前没有视频上下文，
//   打开分页时两组都写这张页的地址，视频单元一旦发起访问就会触发页错误——这是预期的保护。分配与映射照 GPU 页表
//   预留区叶表的做法（gem.c 的表页缓存，写合并映射、发出前已清零），清零之后只做一次 dsb、不做 DC 清理。
#define RKG_VID_MMU_DIR_ENTRIES   1024u
#define RKG_VID_MMU_DIR_BYTES     (RKG_VID_MMU_DIR_ENTRIES * 4u)

// 检查一张空页目录：返回 0 = 1024 项全部为 0（可用）；否则返回第一个非 0 项的下标 + 1。表页缓存交出来的页必须
//   已清零，写进 DTE_ADDR 之前用它核对；主机单测按全 0、中间一项非 0 与表项有效位三种输入核对
static __inline uint32_t
RkgVidMmuDirEmpty (const uint32_t *Ent)
{
  uint32_t N;

  for (N = 0u; N < RKG_VID_MMU_DIR_ENTRIES; N++) {
    if (Ent[N] != 0u) {
      return N + 1u;
    }
  }
  return 0u;
}

// 故障的种类。取值与 INT_STATUS 低两位的组合相同，写日志时不必再换算
#define RKG_VID_MMU_FLT_NONE      0u   // 两位都为 0：本组没有中断
#define RKG_VID_MMU_FLT_PAGE      1u   // 页错误
#define RKG_VID_MMU_FLT_BUS       2u   // 总线读错误
#define RKG_VID_MMU_FLT_BOTH      3u   // 页错误与总线读错误同时置起

// 一组中断的解读结果（design.md"页错误与总线错误的读取与清除"的六步之后交给 DPC 写日志的内容）
typedef struct _RKG_VID_MMU_FAULT {
  uint32_t Kind;      // RKG_VID_MMU_FLT_*
  uint32_t Write;     // 1 = 页错误由写访问引起；0 = 读（总线读错误总是 0）
  uint32_t Iova;      // PAGE_FAULT_ADDR 的读数，对总线读错误同样有效
  uint32_t Clear;     // 写给 INT_CLEAR 的值 = 读到的 INT_STATUS 原值，只清这一次认领的位
} RKG_VID_MMU_FAULT;

// 按 ISR 读到的三个寄存器解码：INT_STATUS 决定种类与要清哪些位，STATUS 的 bit5 决定读还是写
static __inline void
RkgVidMmuFault (uint32_t IntStatus, uint32_t Status, uint32_t PageFault, RKG_VID_MMU_FAULT *Out)
{
  Out->Kind = IntStatus & RKG_VID_MMU_INT_BOTH;
  Out->Write = ((IntStatus & RKG_VID_MMU_INT_PAGE) != 0u && (Status & RKG_VID_MMU_ST_FAULT_WR) != 0u) ? 1u : 0u;
  Out->Iova = PageFault;
  Out->Clear = IntStatus;
}

// 进入一组时的两个记录。RECZ 在掩码内的位全为 0 时记 1，而条件步的规则是"记录为 0 才执行"，因此这两个记录
//   记的是反面：分页没打开时 REC_NOPAGING 为 1，第 3、9 步跳过；没有未处理的页错误时 REC_NOFAULT 为 1，
//   第 2 步跳过（design.md"打开分页"第 2、3、9 步）
#define RKG_VID_MMU_REC_NOPAGING  1u
#define RKG_VID_MMU_REC_NOFAULT   2u
#define RKG_VID_MMU_REC_COUNT     2u

// 步骤表的一行：Space 先按 vdec0 窗口填，建表函数在末尾按 Bank 重写为该单元的寄存器组（RkgVidMmuSetSpace）
static __inline void
RkgVidMmuStep (RKG_VID_SEQ_STEP *S, uint32_t No, uint32_t Op, uint32_t Rec,
               uint32_t Off, uint32_t Val, uint32_t Mask, uint32_t Expect, uint32_t RdOff)
{
  S->No = (uint8_t)No;
  S->Op = (uint8_t)Op;
  S->Space = (uint8_t)RKG_VID_SP_VDEC0;
  S->IfRec0 = (uint8_t)Rec;
  S->Off = Off;
  S->Val = Val;
  S->Mask = Mask;
  S->Expect = Expect;
  S->RdOff = RdOff;
}

// 把一张表各行的寄存器组换为 Bank 的：组基址与组内偏移的算法对两个单元的相同，只有寄存器组与组基址不同
static __inline void
RkgVidMmuSetSpace (const RKG_VID_MMU_BANK *Bank, RKG_VID_SEQ_STEP *T, uint32_t Count)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    T[I].Space = Bank->Space;
  }
}

// 清除 TLB 的步骤表（design.md"清除 TLB"）：写命令 4 清整表，命令写入即完成、不轮询。返回写进去的子步数，
//   恒为 1。打开分页的第 5 步用它；页错误的 ISR 直接写同一笔、不等待
static __inline uint32_t
RkgVidMmuZapTable (const RKG_VID_MMU_BANK *Bank, uint32_t Group, uint32_t No, RKG_VID_SEQ_STEP *T)
{
  RkgVidMmuStep(&T[0], No, RKG_VID_SEQ_WRITE, 0u, Bank->Base[Group] + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ZAP, 0u, 0u,
                0u);
  RkgVidMmuSetSpace(Bank, T, 1u);
  return 1u;
}

// 打开分页的步骤表（design.md"打开分页"，Bank 的一组 Group；Dte 是空页目录物理地址的编码）。步号按 design.md 的表。
//   第 2 步只在进入时有未处理的页错误时执行，第 3、9 步只在进入时分页已打开时执行。
//   Bank->ForceReset 为 1 时，这一组的第 1 步之前先插强制复位四步（design.md"强制复位"，步号 10～13）；为 0 时表与
//   不带强制复位时逐笔相同。返回写进 T 的子步数：RKG_VID_MMU_ON_STEPS，或加上 RKG_VID_MMU_FR_STEPS。T 至少要有
//   RKG_VID_MMU_ON_STEPS_MAX 项（ForceReset 为 0 的 Bank 可以只给 RKG_VID_MMU_ON_STEPS 项）
#define RKG_VID_MMU_ON_STEPS      11u
#define RKG_VID_MMU_FR_STEPS      4u
#define RKG_VID_MMU_ON_STEPS_MAX  (RKG_VID_MMU_ON_STEPS + RKG_VID_MMU_FR_STEPS)

// 强制复位四步的步号：接在 design.md"打开分页"表的第 1～9 步之后编号，失败行按步号就能分出是哪一步
#define RKG_VID_MMU_FR_NO_DUMMY   10u     // 写 DTE_ADDR_DUMMY 换算后的值
#define RKG_VID_MMU_FR_NO_CHECK   11u     // 轮询 DTE_ADDR 读回该值（确认 DTE_ADDR 可写）
#define RKG_VID_MMU_FR_NO_CMD     12u     // 写命令 6
#define RKG_VID_MMU_FR_NO_DONE    13u     // 长轮询 DTE_ADDR 读回 0（复位完成）

// 强制复位写进 DTE_ADDR 的值：厂商与主线写的是 pt_address(DTE_ADDR_DUMMY)，DTE_ADDR_DUMMY = 0xCAFEBABE。第 2 版的
//   rk_dte_pt_address_v2 把 [31:12] 原样保留、把 [11:8] 与 [7:4] 移到物理地址的 [35:32] 与 [39:36]，得到
//   0xBACAFEB000；rk_iommu_write 按 32 位写，寄存器收到低 32 位 0xCAFEB000，读回核对也按 32 位比较这个值
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:48、:232-241、:599-617]。低 12 位为 0，
//   本树"DTE_ADDR 只保存 [31:4]"的读回规则不影响它，读回核对仍按 RKG_VID_MMU_DTE_RD_MASK 比较
#define RKG_VID_MMU_FR_DUMMY      0xCAFEB000u

static __inline uint32_t
RkgVidMmuOnTable (const RKG_VID_MMU_BANK *Bank, uint32_t Group, uint32_t Dte, RKG_VID_SEQ_STEP *T)
{
  uint32_t Base = Bank->Base[Group];
  uint32_t N = 0u;

  if (Bank->ForceReset != 0u) {
    /* 10～13 强制复位（rk_iommu_force_reset）：先确认 DTE_ADDR 可写，再发命令 6，等 DTE_ADDR 归 0。厂商在打开分页
       之前对没有 rockchip,disable-mmu-reset 的节点调用它。第一次轮询用 10 ms 的 POLL（厂商 1 ms）；复位完成的
       轮询用长轮询，上限约 100 ms（厂商 RK_MMU_FORCE_RESET_TIMEOUT_US） */
    RkgVidMmuStep(&T[N++], RKG_VID_MMU_FR_NO_DUMMY, RKG_VID_SEQ_WRITE, 0u,
                  Base + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_FR_DUMMY, 0u, 0u, 0u);
    RkgVidMmuStep(&T[N++], RKG_VID_MMU_FR_NO_CHECK, RKG_VID_SEQ_POLL, 0u,
                  Base + RKG_VID_MMU_DTE_ADDR, RKG_VID_MMU_FR_DUMMY, RKG_VID_MMU_DTE_RD_MASK, 0u, 0u);
    RkgVidMmuStep(&T[N++], RKG_VID_MMU_FR_NO_CMD, RKG_VID_SEQ_WRITE, 0u,
                  Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_FORCE_RST, 0u, 0u, 0u);
    RkgVidMmuStep(&T[N++], RKG_VID_MMU_FR_NO_DONE, RKG_VID_SEQ_POLL_LONG, 0u,
                  Base + RKG_VID_MMU_DTE_ADDR, 0u, 0xFFFFFFFFu, 0u, 0u);
  }
  /* 1 读 STATUS：记下分页是否已打开，第 3、9 步按它决定要不要进停顿 */
  RkgVidMmuStep(&T[N++], 1u, RKG_VID_SEQ_RECZ, RKG_VID_MMU_REC_NOPAGING,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_PAGING, 0u, 0u);
  /* 2 读 STATUS 的页错误位：开机固件可能留下未处理的页错误，这样的组会忽略进入停顿的命令 */
  RkgVidMmuStep(&T[N++], 2u, RKG_VID_SEQ_RECZ, RKG_VID_MMU_REC_NOFAULT,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_FAULT, 0u, 0u);
  RkgVidMmuStep(&T[N++], 2u, RKG_VID_SEQ_WRITE, RKG_VID_MMU_REC_NOFAULT,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_FLT_DONE, 0u, 0u, 0u);
  RkgVidMmuStep(&T[N++], 2u, RKG_VID_SEQ_POLL, RKG_VID_MMU_REC_NOFAULT,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_FAULT, 0u, 0u);
  /* 3 进入停顿（只在分页已打开时）：等停顿位，超时重发命令 2 */
  RkgVidMmuStep(&T[N++], 3u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_REC_NOPAGING,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_STALL, RKG_VID_MMU_ST_STALL, RKG_VID_MMU_ST_STALL,
                Base + RKG_VID_MMU_STATUS);
  /* 4 写空页目录的地址，读回仅核对硬件保存的 [31:4]（掩码见 RKG_VID_MMU_DTE_RD_MASK） */
  RkgVidMmuStep(&T[N++], 4u, RKG_VID_SEQ_WRITE, 0u,
                Base + RKG_VID_MMU_DTE_ADDR, Dte, RKG_VID_MMU_DTE_RD_MASK,
                Dte & RKG_VID_MMU_DTE_RD_MASK, 0u);
  /* 5 清除整个 TLB */
  N += RkgVidMmuZapTable(Bank, Group, 5u, &T[N]);
  /* 6 中断屏蔽写 0：打开分页不开页错误与总线错两位，这两位由上电链的末步在置标志之后打开；读回为 0 */
  RkgVidMmuStep(&T[N++], 6u, RKG_VID_SEQ_WRITE, 0u,
                Base + RKG_VID_MMU_INT_MASK, 0u, 0xFFFFFFFFu, 0u, 0u);
  /* 7 读 AUTO_GATING，置 bit31 后写回。视频各组读回该位为 1；VOP 的 Bank（GateNoCheck）只写不核：VOP2 的 MMU 在
       厂商系统上读回 bit31 为 1、Windows 下固件交来时读回 0x00000003（开发板实测），按读回判失败会把正确的打开
       判成失败。写值不变，读的是寄存器现值再置 bit31，bit1:0 保持原值 */
  RkgVidMmuStep(&T[N++], 7u, RKG_VID_SEQ_WROR, 0u, Base + RKG_VID_MMU_AUTO_GATING,
                RKG_VID_MMU_GATE_B31, (Bank->GateNoCheck != 0u) ? 0u : RKG_VID_MMU_GATE_B31,
                RKG_VID_MMU_GATE_B31, 0u);
  /* 8 打开分页：等分页位，超时重发命令 0 */
  RkgVidMmuStep(&T[N++], 8u, RKG_VID_SEQ_CMDWAIT, 0u,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ON, RKG_VID_MMU_ST_PAGING, RKG_VID_MMU_ST_PAGING,
                Base + RKG_VID_MMU_STATUS);
  /* 9 退出停顿（第 3 步进过停顿才做）：等停顿位清 0，超时重发命令 3 */
  RkgVidMmuStep(&T[N++], 9u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_REC_NOPAGING,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_UNSTALL, RKG_VID_MMU_ST_STALL, 0u,
                Base + RKG_VID_MMU_STATUS);
  RkgVidMmuSetSpace(Bank, T, N);
  return N;
}

// 关闭分页的步骤表（design.md"关闭分页"，Bank 的一组 Group）：子步数见 RKG_VID_MMU_OFF_STEPS。关闭时先组 1 后
//   组 0。照主线 rk_iommu_disable 的次序与各函数开头的提前返回：rk_iommu_enable_stall（停顿已生效时不再请求；分页
//   没开时不请求——停顿只在分页已开时生效；请求之前先应答残留的页错误）→ rk_iommu_disable_paging（分页没开时不发
//   命令）→ 写 INT_MASK 与 DTE_ADDR → rk_iommu_disable_stall（停顿没生效时不发命令）。每个判断都在该步之前重读
//   一次 STATUS，与主线每个函数开头重读同一做法。进入时分页没开（例如单元刚经 CRU 复位，开发板实测 STATUS 为
//   0x18）的组不写 COMMAND，只写 INT_MASK 与 DTE_ADDR 两笔，按"已关闭"返回成功；第 1 步的说明步经回调写一行
//   [参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:409-466、:489-508、:922-936]
#define RKG_VID_MMU_OFF_STEPS          11u
#define RKG_VID_MMU_OFF_REC_NOPAGING   1u   // 第 2 步之前读：分页没开时记 1，命令 1 跳过
#define RKG_VID_MMU_OFF_REC_NOSTALLCMD 2u   // 第 1 步之前读：不是"分页已开且没有停顿"时记 1，命令 2 跳过
#define RKG_VID_MMU_OFF_REC_NOACK      3u   // 第 1 步之前读：不是"分页已开、没有停顿、有残留页错误"时记 1，命令 5 跳过
#define RKG_VID_MMU_OFF_REC_NOSTALL    4u   // 第 5 步之前读：停顿没有生效时记 1，命令 3 跳过
#define RKG_VID_MMU_OFF_REC_COUNT      4u

static __inline void
RkgVidMmuOffTable (const RKG_VID_MMU_BANK *Bank, uint32_t Group, RKG_VID_SEQ_STEP *T)
{
  uint32_t Base = Bank->Base[Group];
  uint32_t N = 0u;

  /* 1 进入停顿（rk_iommu_enable_stall）。先读 STATUS：分页没开时写一行说明（这一组视为已关闭，两条命令都不发）；
       再记两个条件：分页已开、没有停顿时才写命令 2，此时有残留页错误先写命令 5（这样的组忽略进入停顿的命令，
       主线写完命令 5 不等待）。命令 2 之后等停顿位，超时重发 */
  RkgVidMmuStep(&T[N++], 1u, RKG_VID_SEQ_NOTE, 0u,
                Base + RKG_VID_MMU_STATUS, RKG_VID_SEQ_NOTE_MMU_CLOSED, RKG_VID_MMU_ST_PAGING, 0u, 0u);
  RkgVidMmuStep(&T[N++], 1u, RKG_VID_SEQ_RECNE, RKG_VID_MMU_OFF_REC_NOSTALLCMD,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_STALL, RKG_VID_MMU_ST_PAGING, 0u);
  RkgVidMmuStep(&T[N++], 1u, RKG_VID_SEQ_RECNE, RKG_VID_MMU_OFF_REC_NOACK,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_STALL | RKG_VID_MMU_ST_FAULT,
                RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT, 0u);
  RkgVidMmuStep(&T[N++], 1u, RKG_VID_SEQ_WRITE, RKG_VID_MMU_OFF_REC_NOACK,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_FLT_DONE, 0u, 0u, 0u);
  RkgVidMmuStep(&T[N++], 1u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_OFF_REC_NOSTALLCMD,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_STALL, RKG_VID_MMU_ST_STALL, RKG_VID_MMU_ST_STALL,
                Base + RKG_VID_MMU_STATUS);
  /* 2 关闭分页（rk_iommu_disable_paging）：分页已开时写命令 1，等分页位清 0，超时重发 */
  RkgVidMmuStep(&T[N++], 2u, RKG_VID_SEQ_RECZ, RKG_VID_MMU_OFF_REC_NOPAGING,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_PAGING, 0u, 0u);
  RkgVidMmuStep(&T[N++], 2u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_OFF_REC_NOPAGING,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_OFF, RKG_VID_MMU_ST_PAGING, 0u,
                Base + RKG_VID_MMU_STATUS);
  /* 3 中断屏蔽写 0，读回为 0（分页没开时同样写） */
  RkgVidMmuStep(&T[N++], 3u, RKG_VID_SEQ_WRITE, 0u, Base + RKG_VID_MMU_INT_MASK, 0u, 0xFFFFFFFFu, 0u, 0u);
  /* 4 页目录地址写 0，读回为 0（分页没开时同样写） */
  RkgVidMmuStep(&T[N++], 4u, RKG_VID_SEQ_WRITE, 0u, Base + RKG_VID_MMU_DTE_ADDR, 0u, 0xFFFFFFFFu, 0u, 0u);
  /* 5 退出停顿（rk_iommu_disable_stall）：停顿已生效时写命令 3，等停顿位清 0，超时重发 */
  RkgVidMmuStep(&T[N++], 5u, RKG_VID_SEQ_RECZ, RKG_VID_MMU_OFF_REC_NOSTALL,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_STALL, 0u, 0u);
  RkgVidMmuStep(&T[N++], 5u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_OFF_REC_NOSTALL,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_UNSTALL, RKG_VID_MMU_ST_STALL, 0u,
                Base + RKG_VID_MMU_STATUS);
  RkgVidMmuSetSpace(Bank, T, N);
}

// 打开与关闭分页的结果
#define RKG_VID_MMU_OK            0u   // 两组的表都执行完
#define RKG_VID_MMU_FAILED        1u   // 失败，没有已经打开的组要关（组 0 自己失败）
#define RKG_VID_MMU_ROLLED        2u   // 失败，已打开的一组已按"关闭分页"倒序关掉
#define RKG_VID_MMU_BROKEN        3u   // 失败，关闭已打开的一组也失败

typedef struct _RKG_VID_MMU_RUN {
  uint32_t Group;         // 失败的一组；成功时是最后执行的一组（Bank->Groups - 1）。回退失败时仍是打开失败的那一组
  uint32_t RollGroup;     // 打开失败后回退时，关不掉的那一组的序号（RkgVidMmuOnRun 返回 BROKEN 时有效；
                          //   RkgVidMmuOffRun 不动本字段）
  RKG_VID_SEQ_FAIL Seq;   // 失败停在哪一个子步（返回非 OK 时有效）
  RKG_VID_SEQ_FAIL Roll;  // 已打开的一组关掉时失败在哪一个子步（返回 BROKEN 时有效）
} RKG_VID_MMU_RUN;

// 关闭一组的分页（design.md"关闭分页"，Bank 的一组 Group）：返回 1 = 关掉了（含进入时分页没开、按已关闭处理的
//   一组），0 = 失败，Fail 填停在哪一个子步
static __inline uint32_t
RkgVidMmuOffGroupBank (const RKG_VID_SEQ_CB *Cb, void *Ctx, const RKG_VID_MMU_BANK *Bank, uint32_t Group,
                       RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_OFF_STEPS];
  uint32_t Rec[RKG_VID_MMU_OFF_REC_COUNT + 1u];

  RkgVidMmuOffTable(Bank, Group, T);
  Rec[0] = 0u;
  Rec[RKG_VID_MMU_OFF_REC_NOPAGING] = 0u;
  Rec[RKG_VID_MMU_OFF_REC_NOSTALLCMD] = 0u;
  Rec[RKG_VID_MMU_OFF_REC_NOACK] = 0u;
  Rec[RKG_VID_MMU_OFF_REC_NOSTALL] = 0u;
  return RkgVidSeqRun(T, RKG_VID_MMU_OFF_STEPS, Cb, Ctx, Rec, Fail);
}

// 打开 Bank 各组的分页（design.md"打开分页"）：先组 0 后组 1，Dte 是空页目录物理地址的编码
//   （RkgVidMmuEnt(Pa, RKG_VID_MMU_ENT_VALID)）。任一组失败时停在那一组的失败步，已打开的组按"关闭分页"
//   倒序关掉（design.md"超时与命令重发"末条）。调用前提是"能否访问"判定已通过。
//   Bank->ForceReset 为 1 时每组的表含强制复位的长轮询（最长约 100 ms 的等待），调用者必须在 PASSIVE 级
static __inline uint32_t
RkgVidMmuOnRunBank (const RKG_VID_SEQ_CB *Cb, void *Ctx, const RKG_VID_MMU_BANK *Bank, uint32_t Dte,
                    RKG_VID_MMU_RUN *Run)
{
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_ON_STEPS_MAX];
  uint32_t Rec[RKG_VID_MMU_REC_COUNT + 1u];
  uint32_t Count;
  uint32_t G;
  uint32_t H;

  Run->RollGroup = 0u;
  for (G = 0u; G < Bank->Groups; G++) {
    Count = RkgVidMmuOnTable(Bank, G, Dte, T);
    Rec[0] = 0u;
    Rec[RKG_VID_MMU_REC_NOPAGING] = 0u;
    Rec[RKG_VID_MMU_REC_NOFAULT] = 0u;
    if (RkgVidSeqRun(T, Count, Cb, Ctx, Rec, &Run->Seq)) {
      continue;
    }
    Run->Group = G;
    for (H = G; H > 0u; H--) {                 // 已打开的组倒序关掉；组 0 失败时没有要关的组
      if (RkgVidMmuOffGroupBank(Cb, Ctx, Bank, H - 1u, &Run->Roll) == 0u) {
        Run->RollGroup = H - 1u;               // 不覆盖 Group：Seq 仍是组 G 的打开失败步
        return RKG_VID_MMU_BROKEN;
      }
    }
    return (G == 0u) ? RKG_VID_MMU_FAILED : RKG_VID_MMU_ROLLED;
  }
  Run->Group = (uint32_t)Bank->Groups - 1u;
  return RKG_VID_MMU_OK;
}

// 打开 vdec0 两组的分页：RkgVidMmuOnRunBank 用 RkgVidMmuBankVdec0 的那一份
static __inline uint32_t
RkgVidMmuOnRun (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Dte, RKG_VID_MMU_RUN *Run)
{
  return RkgVidMmuOnRunBank(Cb, Ctx, &RkgVidMmuBankVdec0, Dte, Run);
}

// 关闭 Bank 各组的分页（design.md"关闭分页"）：先组 1 后组 0。任一组失败时不再继续，返回 BROKEN（调用者按各自
//   的失败处理）。分页没开的组按已关闭处理、不发命令，因此复位之后分页状态不明时也可以直接调用
static __inline uint32_t
RkgVidMmuOffRunBank (const RKG_VID_SEQ_CB *Cb, void *Ctx, const RKG_VID_MMU_BANK *Bank, RKG_VID_MMU_RUN *Run)
{
  uint32_t H;

  for (H = Bank->Groups; H > 0u; H--) {
    if (RkgVidMmuOffGroupBank(Cb, Ctx, Bank, H - 1u, &Run->Seq) == 0u) {
      Run->Group = H - 1u;
      return RKG_VID_MMU_BROKEN;
    }
  }
  Run->Group = 0u;
  return RKG_VID_MMU_OK;
}

// 关闭 vdec0 两组的分页：RkgVidMmuOffRunBank 用 RkgVidMmuBankVdec0 的那一份
static __inline uint32_t
RkgVidMmuOffRun (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_MMU_RUN *Run)
{
  return RkgVidMmuOffRunBank(Cb, Ctx, &RkgVidMmuBankVdec0, Run);
}

// DTE_ADDR 的读回与写值是否指向同一张页目录：硬件只保存 [31:4]（见 RKG_VID_MMU_DTE_RD_MASK），按这个掩码比较。
//   返回 1 = 一致。作业开始时切换页目录的第 4 步（读回核对）与页错误的读回诊断用同一规则。
//   开发板实测：写 0x4BF1D401 读回 0x4BF1D400、写 0x08E67101 读回 0x08E67100，都判一致。
static __inline uint32_t
RkgVidMmuDteSame (uint32_t Written, uint32_t ReadBack)
{
  return ((Written & RKG_VID_MMU_DTE_RD_MASK) == (ReadBack & RKG_VID_MMU_DTE_RD_MASK)) ? 1u : 0u;
}

// 页错误读回诊断的"DTE_ADDR 是本作业的目录"一项：单元实有的每一组的读回都与写值一致（RkgVidMmuDteSame）才返回 1。
//   Groups 是单元实有的组数：只有一组的单元（VDPU121、rkjpegd、四个 JPEG 编码核、RGA3 两核、IEP2）没有第二组，快照把
//   第二组的读数填成 0xFFFFFFFF，这一项不能计入，否则判定恒停在"切换页目录"一层。
//   开发板实测：RGA3 核 0 写 0xF85A4401、组 0 读回 0xF85A4400、组 1 填 0xFFFFFFFF；IEP2 写 0xF85A6401、读回 0xF85A6400。
static __inline uint32_t
RkgVidPfDteOk (uint32_t Written, uint32_t ReadBack0, uint32_t ReadBack1, uint32_t Groups)
{
  if (RkgVidMmuDteSame(Written, ReadBack0) == 0u) {
    return 0u;
  }
  if (Groups >= 2u && RkgVidMmuDteSame(Written, ReadBack1) == 0u) {
    return 0u;
  }
  return 1u;
}

// 作业开始时切换页目录（design.md"切换页目录"，Bank 的一组 Group；Dte 是本作业影子目录物理地址的编码）。
//   分页已打开时先进入停顿，在停顿中写 DTE_ADDR、读回核对 [31:4]、清除整个 TLB，再退出停顿。分页打开、没有停顿时
//   改写 DTE_ADDR 不能保证单元换到新目录：主线只在停顿中或分页关闭时写这个寄存器——rk_iommu_enable 先
//   rk_iommu_enable_stall 再写地址与命令 4，挂接新域之前 rk_iommu_attach_device 先经 rk_iommu_identity_attach 关闭分页
//   [参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:922-977、:1025-1062]；厂商驱动换域也是先关闭
//   再打开 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iommu.c:611-624]。
//   进入时分页没有打开（上电链与复位都会打开分页，出现即异常）时不进停顿，写地址、清 TLB 之后打开分页：分页关闭时
//   单元按物理地址直接访存，不能这样启动作业。进入时有未处理的页错误时先写命令 5：这样的组忽略进入停顿的命令。
//   不写 INT_MASK 与 AUTO_GATING：两者由上电链与复位设好，作业之间不变。子步数见 RKG_VID_MMU_SW_STEPS。
#define RKG_VID_MMU_REC_PAGING    3u      // 进入时分页已打开时记 1；第 6 步（打开分页）挂它，只在分页没打开时执行
#define RKG_VID_MMU_SW_REC_COUNT  3u
#define RKG_VID_MMU_SW_STEPS      10u

static __inline void
RkgVidMmuSwitchTable (const RKG_VID_MMU_BANK *Bank, uint32_t Group, uint32_t Dte, RKG_VID_SEQ_STEP *T)
{
  uint32_t Base = Bank->Base[Group];
  uint32_t N = 0u;

  /* 1 读 STATUS 的分页位两次：分页没打开时 REC_NOPAGING 记 1（第 3、7 步跳过）；分页已打开时 REC_PAGING 记 1
     （第 6 步跳过） */
  RkgVidMmuStep(&T[N++], 1u, RKG_VID_SEQ_RECZ, RKG_VID_MMU_REC_NOPAGING,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_PAGING, 0u, 0u);
  RkgVidMmuStep(&T[N++], 1u, RKG_VID_SEQ_REC, RKG_VID_MMU_REC_PAGING,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_PAGING, 0u, 0u);
  /* 2 未处理的页错误：写命令 5，再等页错误位清 0 */
  RkgVidMmuStep(&T[N++], 2u, RKG_VID_SEQ_RECZ, RKG_VID_MMU_REC_NOFAULT,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_FAULT, 0u, 0u);
  RkgVidMmuStep(&T[N++], 2u, RKG_VID_SEQ_WRITE, RKG_VID_MMU_REC_NOFAULT,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_FLT_DONE, 0u, 0u, 0u);
  RkgVidMmuStep(&T[N++], 2u, RKG_VID_SEQ_POLL, RKG_VID_MMU_REC_NOFAULT,
                Base + RKG_VID_MMU_STATUS, 0u, RKG_VID_MMU_ST_FAULT, 0u, 0u);
  /* 3 进入停顿（分页已打开时）：等停顿位，超时重发命令 2 */
  RkgVidMmuStep(&T[N++], 3u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_REC_NOPAGING,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_STALL, RKG_VID_MMU_ST_STALL, RKG_VID_MMU_ST_STALL,
                Base + RKG_VID_MMU_STATUS);
  /* 4 写本作业的页目录地址，读回仅核对硬件保存的 [31:4]：不一致时停在这一步，作业不启动 */
  RkgVidMmuStep(&T[N++], 4u, RKG_VID_SEQ_WRITE, 0u,
                Base + RKG_VID_MMU_DTE_ADDR, Dte, RKG_VID_MMU_DTE_RD_MASK,
                Dte & RKG_VID_MMU_DTE_RD_MASK, 0u);
  /* 5 清除整个 TLB（仍在停顿中） */
  N += RkgVidMmuZapTable(Bank, Group, 5u, &T[N]);
  /* 6 打开分页（进入时分页没打开才做）：等分页位，超时重发命令 0 */
  RkgVidMmuStep(&T[N++], 6u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_REC_PAGING,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ON, RKG_VID_MMU_ST_PAGING, RKG_VID_MMU_ST_PAGING,
                Base + RKG_VID_MMU_STATUS);
  /* 7 退出停顿（第 3 步进过停顿才做）：等停顿位清 0，超时重发命令 3 */
  RkgVidMmuStep(&T[N++], 7u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_REC_NOPAGING,
                Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_UNSTALL, RKG_VID_MMU_ST_STALL, 0u,
                Base + RKG_VID_MMU_STATUS);
  RkgVidMmuSetSpace(Bank, T, N);
}

// 切换页目录各步的名字（作业开始失败的原因行里写它；步号见 RkgVidMmuSwitchTable）
static __inline const char *
RkgVidMmuSwitchStepName (uint32_t No)
{
  switch (No) {
  case 1u: return "read STATUS";
  case 2u: return "acknowledge a pending page fault";
  case 3u: return "enter stall";
  case 4u: return "DTE_ADDR read-back";
  case 5u: return "zap TLB";
  case 6u: return "enable paging";
  case 7u: return "leave stall";
  default: return "?";
  }
}

// 切换页目录的结果。PagingOff 与 FaultAck 是按组的位图（bit0 = 组 0），失败时也填已经执行过的组
typedef struct _RKG_VID_MMU_SW_RUN {
  uint32_t Group;          // 失败的一组；成功时是最后执行的一组（Bank->Groups - 1）
  uint32_t PagingOff;      // 位 G = 第 G 组进入时分页没有打开（第 6 步打开了它）
  uint32_t FaultAck;       // 位 G = 第 G 组进入时有未处理的页错误（第 2 步写过命令 5）
  uint32_t Why;            // 写寄存器之前就失败的原因（AV1 的 VSI 切换用 RKG_VID_AV1_VSI_WHY_*；0 = 没有）
  RKG_VID_SEQ_FAIL Seq;    // 失败停在哪一个子步（返回 0 时有效）
} RKG_VID_MMU_SW_RUN;

// Bank 的各组先组 0 后组 1 各执行一遍切换页目录的表（不含强制复位：作业开始时可能在 DISPATCH 级）。返回 1 = 各组
//   都换到了 Dte（读回核对通过），0 = 失败，停在 Run->Group 的 Run->Seq 那一步，后面的组不再执行。失败时不回退：
//   调用者不写启动位，下一个作业开始时按同一张表从头再切换一次（停在停顿中的组，第 3 步读到停顿位已经是 1 即通过）。执行器的写前回调对每一笔写调用一次。
static __inline uint32_t
RkgVidMmuSwitchRunBank (const RKG_VID_SEQ_CB *Cb, void *Ctx, const RKG_VID_MMU_BANK *Bank, uint32_t Dte,
                        RKG_VID_MMU_SW_RUN *Run)
{
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_SW_STEPS];
  uint32_t Rec[RKG_VID_MMU_SW_REC_COUNT + 1u];
  uint32_t G;
  uint32_t Ok;

  Run->Group = 0u;
  Run->PagingOff = 0u;
  Run->FaultAck = 0u;
  Run->Why = 0u;
  for (G = 0u; G < Bank->Groups; G++) {
    RkgVidMmuSwitchTable(Bank, G, Dte, T);
    Rec[0] = 0u;                                   // 三个记录都由第 1、2 步的读写下（读记录的子步不会失败）
    Rec[RKG_VID_MMU_REC_NOPAGING] = 0u;
    Rec[RKG_VID_MMU_REC_NOFAULT] = 0u;
    Rec[RKG_VID_MMU_REC_PAGING] = 0u;
    Run->Group = G;
    Ok = RkgVidSeqRun(T, RKG_VID_MMU_SW_STEPS, Cb, Ctx, Rec, &Run->Seq);
    if (Rec[RKG_VID_MMU_REC_PAGING] == 0u) {
      Run->PagingOff |= 1u << G;
    }
    if (Rec[RKG_VID_MMU_REC_NOFAULT] == 0u) {
      Run->FaultAck |= 1u << G;
    }
    if (Ok == 0u) {
      return 0u;
    }
  }
  return 1u;
}

// 切换 vdec0 两组的页目录：RkgVidMmuSwitchRunBank 用 RkgVidMmuBankVdec0 的那一份
static __inline uint32_t
RkgVidMmuSwitchRun (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Dte, RKG_VID_MMU_SW_RUN *Run)
{
  return RkgVidMmuSwitchRunBank(Cb, Ctx, &RkgVidMmuBankVdec0, Dte, Run);
}

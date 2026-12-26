// video_calc.h：视频单元平台的纯逻辑——已知视频窗口表与资源识别、PMU 与 CRU 快照的解码与两项判定、vdec0 上电与
//   下电的步骤表、软复位与硬复位的步骤表。执行器、瑞芯微 IOMMU 第 2 版（表项编码与分页步骤表）、引擎号与节点序分别在
//   video_seq_calc.h、rk_iommu_v2.h 与 vid_ids.h，本文件在开头包含它们。只计算、不访问硬件：
//   输入是 ACPI 翻译后的资源表、寄存器快照里的值与执行器回调读到的值，输出判定结果与要写的寄存器内容，device.c
//   与 video_hw.c 调用；test\hosttest_core.c 直接包含本文件做单测（run-core.ps1 只链接固定的几份 .c，所以纯函数
//   一律放头文件）。寄存器偏移与位的依据见 docs\video\platform\power-clock\platform.md 与
//   docs\video\iommu\rk-iommu\platform.md，判定项与步骤表见两者的 design.md；
//   作业校验（VID-ENG-VALID，寄存器写表的白名单与地址范围）的判定顺序、原因码与日志逐项见
//   docs\video\engine\validation\{design,reference}.md。
//   影子页表（VID-MMU-SHAD，范围判定、槽号、同步计划、走表写影子，表格式两种：第 2 版与 VSI）见
//   docs\video\iommu\shadow-tables\{design,reference}.md，
//   表页与 GPU 页表的访问由调用者给的回调完成，vmmu.c 接表页缓存与按物理地址读表。
//   节点与上下文（VID-ENG-NODE，节点数、视频上下文私有数据的受理、依赖引擎组、引擎状态、按节点的时钟标定）见
//   docs\video\engine\nodes\{design,reference}.md，qai.c 与 ddi.c 调用。
//   主题段按节原样搬进 6 个自足的主题头（S5-11）：生命周期接线与中断分派在 video_life_calc.h，作业执行与 vdec0 的
//   作业描述在 video_job_calc.h，影子页表与按 IOVA 清 TLB 在 video_shad_calc.h，超时、复位与页错误（含引擎号与两引擎
//   节点的复位）在 video_rst_calc.h，作业校验在 video_valid_calc.h，节点与上下文在 video_node_calc.h。本文件在复位段
//   之后按这个次序包含它们，包含方照旧只包含本文件；本文件留下基础段、复位段与末尾的"每个视频单元的上电结论"。
// 文档：VID-PLAT、VID-MMU-SHAD、VID-ENG-NODE、VID-ENG-VALID
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include <intrin.h>         // _InterlockedOr、_InterlockedExchange、_InterlockedIncrement：拒绝原因去重表（RkgVidRejClaim）
#include "video_seq_calc.h" // 执行器：RKG_VID_SP_PMU / CRU / VDEC0、RKG_VID_SEQ_STEP / RKG_VID_SEQ_CB / RKG_VID_SEQ_FAIL 与 RkgVidSeqRun
#include "rk_iommu_v2.h"    // 瑞芯微 IOMMU 第 2 版：RKG_VID_MMU_*、RkgVidMmuEnt 与分页步骤表（影子页表与复位之后重新打开分页用）
#include "video_vsi_calc.h" // VSI 的编码 RkgVidVsiPte / RkgVidVsiDte / RkgVidVsiSlot：影子页表按格式写 VSI 的表
#include "rk_res_desc.h"    // RKG_DISP_RES / RKG_DISP_RES_MEMORY / RKG_DISP_RES_WIN_TOTAL：与显示窗口判定共用同一份描述符数组
#include "rk_hw_map.h"      // RKG_DISP_DP_WIN_PHYS、RKG_VOPMMU_WIN_PHYS：视频窗口识别把 DP0 与 vop_mmu 的窗口视为已知块
#include "vid_ids.h"        // 引擎号 RKG_VID_ENGINE_*、节点序 RKG_VID_NODE_3D / _DECODE / _AV1 与节点序上限
#include "video_wtab.h"    // 写表核对（三个单元的可写表、地址表与 RkgVidValidSubmit），与用户态的写表库共用

// ---- 已知视频窗口表 ------------------------------------------------------------------------------------------------
// GPU0 _CRS 的内存块多于 7 块时，前 7 块按显示窗口的规则判定（dispout_regs.h 的 RkgDispCalcWinFromRes），
// 第 8 块内存起按基址查本表。每个窗口给物理基址与最小资源长度；后续批次把 vdec1 等单元加进来。
// vdec0（VDPU381 解码核 0）：窗口内 link 段 +0x000/0x100、function 段 +0x100、cache 段 +0x600/0x100、
// 两组 IOMMU +0x700 与 +0x740 各 0x40，0x800 盖住全部段。
// 依据：设备树 vdec0 的 reg [参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1400-1430]
#define RKG_VID_WIN_VDEC0_PHYS   0xFDC38000ull
#define RKG_VID_WIN_VDEC0_LEN    0x00000800u
// vdec1（VDPU381 解码核 1）：窗口内 link 段 +0x000/0x100、function 段 +0x100、两组 IOMMU +0x700 与 +0x740 各 0x40，
// 0x800 盖住全部段（各段与 vdec0 同布局；厂商设备树的 function 段长 0x400，没有单独的 cache 段）。主线设备树的
// vdec1 基址 0xFDC40000 不是本板的地址，不登记（开发板实测 /proc/iomem 有 0xFDC48700 起的两组 IOMMU）。
// 依据：设备树 rkvdec1 与 rkvdec1_mmu 的 reg [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5097-5149]
#define RKG_VID_WIN_VDEC1_PHYS   0xFDC48000ull
#define RKG_VID_WIN_VDEC1_LEN    0x00000800u
// AV1 解码单元（VDPU981）：解码器窗口与它的 Verisilicon IOMMU（VSI）窗口各一块。两块的识别函数在
// video_av1_calc.h（RkgVidAv1CalcWinFromRes），本表只登记基址：RkgVidCalcWinFromRes 把这两块视为已知，
// 不记为未知块。
// 依据：设备树 av1d 与 av1-iommu 的 reg [参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1464-1486]
#define RKG_VID_WIN_AV1_DEC_PHYS  0xFDC70000ull
#define RKG_VID_WIN_AV1_DEC_LEN   0x00000800u
#define RKG_VID_WIN_AV1_MMU_PHYS  0xFDCA0000ull
#define RKG_VID_WIN_AV1_MMU_LEN   0x00000600u
// 编码核 0/1（VEPU580）：每台编码核一块窗口，另有它的 IOMMU 组窗口一块（组 0 与组 1 在 +0x00 与 +0x40，0x80 盖住
// 两组）。四块的识别函数在 video_venc_calc.h（RkgVidVencCalcWinFromRes），本表只登记基址：RkgVidCalcWinFromRes
// 把这四块视为已知，不记为未知块。
// 依据：厂商内核设备树 rk3588s.dtsi 里 rkvenc0、rkvenc1 与各自 iommu 节点的 reg；行号见
// docs\video\encode\kernel\platform.md 的"窗口与 IOMMU"一节。
#define RKG_VID_WIN_VENC0_PHYS      0xFDBD0000ull
#define RKG_VID_WIN_VENC0_LEN       0x00006000u
#define RKG_VID_WIN_VENC0_MMU_PHYS  0xFDBDF000ull
#define RKG_VID_WIN_VENC0_MMU_LEN   0x00000080u
#define RKG_VID_WIN_VENC1_PHYS      0xFDBE0000ull
#define RKG_VID_WIN_VENC1_LEN       0x00006000u
#define RKG_VID_WIN_VENC1_MMU_PHYS  0xFDBEF000ull
#define RKG_VID_WIN_VENC1_MMU_LEN   0x00000080u
// VDPU121（旧格式解码）：一块窗口里有 VEPU2 编码段 +0x000、VDPU121 解码段 +0x400、IOMMU +0x800（一组，0x40）与
// 清缓存寄存器 +0xC10，0x1000 盖住全部。rkjpegd（JPEG 解码）：寄存器 +0x000～+0x0A4 与 IOMMU +0x480～+0x4BF，
// 0x500 盖住两者（设备树 jpegd 的 reg 只有 0x400，IOMMU 落在它之外）。两块在本函数里识别，调用者只建映射：
// 两个单元的上电与寄存器访问不在本驱动的现有路径里，映射之后不读写。
// 依据：厂商设备树 vepu、vdpu、vdpu_mmu 与 jpegd、jpegd_mmu 节点的 reg
// [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4578-4625]、
// [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4715-4738]
#define RKG_VID_WIN_VDPU121_PHYS    0xFDB50000ull
#define RKG_VID_WIN_VDPU121_LEN     0x00001000u
#define RKG_VID_WIN_JPEGD_PHYS      0xFDB90000ull
#define RKG_VID_WIN_JPEGD_LEN       0x00000500u
// VEPU121（JPEG 编码，四个核）：一块 0xFDBA0000 长 0x10000 的窗口盖住四个核。核 n 的寄存器组在 +n×0x4000（组内
// +0x000～+0x2DC 是 184 个寄存器）、IOMMU 组在 +0x800（0x40）、清缓存寄存器在 +0xC10；末端正好到 IEP 的
// 0xFDBB0000。四个核共用一块，本表只有这一个基址，按核的偏移在四个核自己的纯逻辑头里。
// 依据：厂商设备树 jpege0～3 与各自 jpege0_mmu～jpege3_mmu 节点的 reg
// [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4747-4881]；
// 清缓存寄存器 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vepu2.c:79]
#define RKG_VID_WIN_JPEGE_PHYS      0xFDBA0000ull
#define RKG_VID_WIN_JPEGE_LEN       0x00010000u
// RGA3（二维加速，两个核）：每核一块 0x1000 的窗口，盖住该核的单元与它内部 +0xF00 的瑞芯微 IOMMU（长 0x100）。
// 两块基址取自两份设备树的 rga3_core0/rga3_core1 节点：厂商声明完整的 0x1000，主线只声明 0x200 的单元段；
// 两份设备树的 IOMMU 节点都在 0xFDB60F00、0xFDB70F00，落在各自块内，所以一核一块、不另列 IOMMU 内存块。
// 依据 [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4656-4703]、
// [参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1265-1307]
#define RKG_VID_WIN_RGA30_PHYS      0xFDB60000ull
#define RKG_VID_WIN_RGA30_LEN       0x00001000u
#define RKG_VID_WIN_RGA31_PHYS      0xFDB70000ull
#define RKG_VID_WIN_RGA31_LEN       0x00001000u
// IEP2（去隔行与图像增强）：一块窗口盖住单元（设备树 reg 长 0x500）、性能计数 0x600～0x61C 与 IOMMU
// （+0x800，长 0x100；手册的寄存器到 0x828）。测试 ACPI 表声明 0x1000，识别与映射要求不小于 0x1000。
// 依据：厂商设备树 iep 与 iep_mmu 的 reg
// [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4883-4915]
#define RKG_VID_WIN_IEP2_PHYS       0xFDBB0000ull
#define RKG_VID_WIN_IEP2_LEN        0x00001000u
// DP0（USB-C 口的 DP 输出控制器，RKG_DISP_DP_WIN_PHYS 0xFDE50000、RKG_DISP_DP_WIN_LEN 0x4000）不是视频单元
// 窗口：资源识别把它视为已知块，不报未知块，也不识别、不建映射；DP0 的识别与映射归显示目标接入
// （dispout_regs.h 的 RkgDispCalcDpWinFromRes、dispout_core.c 的映射），不参与前 7 块内存的窗口判定。

// 识别的输出。序号按资源描述符顺序从 1 起，与显示窗口日志里的 "resource %u" 同一计法。
typedef struct _RKG_VID_WIN_RES {
  uint32_t HaveWindow;   // 1 = 认出 vdec0（第一块基址与长度都满足的内存），Pa/Len 有效
  uint32_t HaveVdec1;    // 1 = 认出 vdec1（第一块基址与长度都满足的内存），Vdec1Pa/Vdec1Len 有效
  uint32_t MemCount;     // 资源表里内存块总数
  uint32_t BadIndex;     // 第一个基址不在表里的内存块的序号；0 = 没有
  uint32_t ShortIndex;   // 第一个基址在表里但长度不足的内存块的序号（vdec0、vdec1、VDPU121、rkjpegd、VEPU121
                         //   与 RGA3 两核合计）；0 = 没有
  uint64_t Pa;           // 认出的 vdec0 基址
  uint32_t Len;          // 认出的 vdec0 长度
  uint64_t Vdec1Pa;      // 认出的 vdec1 基址
  uint32_t Vdec1Len;     // 认出的 vdec1 长度
  uint32_t HaveVdpu121;  // 1 = 认出 VDPU121 窗口（第一块基址与长度都满足的内存），Vdpu121Pa/Vdpu121Len 有效
  uint32_t HaveJpegd;    // 1 = 认出 rkjpegd 窗口（第一块基址与长度都满足的内存），JpegdPa/JpegdLen 有效
  uint64_t Vdpu121Pa;    // 认出的 VDPU121 基址
  uint32_t Vdpu121Len;   // 认出的 VDPU121 长度
  uint64_t JpegdPa;      // 认出的 rkjpegd 基址
  uint32_t JpegdLen;     // 认出的 rkjpegd 长度
  uint32_t HaveJpege;    // 1 = 认出 VEPU121 窗口（第一块基址与长度都满足的内存），JpegePa/JpegeLen 有效
  uint64_t JpegePa;      // 认出的 VEPU121 基址
  uint32_t JpegeLen;     // 认出的 VEPU121 长度
  uint32_t HaveRga30;    // 1 = 认出 RGA3 核 0 的窗口（第一块基址与长度都满足的内存），Rga30Pa/Rga30Len 有效
  uint32_t HaveRga31;    // 1 = 认出 RGA3 核 1 的窗口（同上）
  uint64_t Rga30Pa;      // 认出的 RGA3 核 0 基址（块内 +0xF00 是它的 IOMMU）
  uint32_t Rga30Len;     // 认出的 RGA3 核 0 长度
  uint64_t Rga31Pa;      // 认出的 RGA3 核 1 基址
  uint32_t Rga31Len;     // 认出的 RGA3 核 1 长度
  uint32_t HaveIep2;     // 1 = 认出 IEP2 的窗口（第一块基址与长度都满足的内存），Iep2Pa/Iep2Len 有效
  uint64_t Iep2Pa;       // 认出的 IEP2 基址（块内 +0x800 是它的 IOMMU）
  uint32_t Iep2Len;      // 认出的 IEP2 长度
} RKG_VID_WIN_RES;

// 按已知基址认一块窗口：基址相等时返回 1（不论认出与否，这一块都已处理，调用者不再按未知块报）。已认出过的重复块
// 忽略；长度不足时不认出，只在 ShortIndex 为 0 时记下序号（Index 从 1 起）。
static __inline uint32_t
RkgVidWinTake (const RKG_DISP_RES *Res, uint32_t Index, uint64_t Phys, uint32_t MinLen, uint32_t *Have,
               uint64_t *Pa, uint32_t *Len, uint32_t *ShortIndex)
{
  if (Res->Pa != Phys) {
    return 0;
  }
  if (*Have != 0) {
    return 1;                                // 重复出现：已认出长度足够的一块，重复的忽略
  }
  if (Res->Len < MinLen) {
    if (*ShortIndex == 0) {
      *ShortIndex = Index;                   // 基址对上但长度不足：不识别，写出位置
    }
    return 1;
  }
  *Have = 1;
  *Pa = Res->Pa;
  *Len = Res->Len;
  return 1;
}

// 从第 8 块内存起按基址查已知视频窗口表。返回 1 = 认出 vdec0，Pa/Len 已填；返回 0 = 没有认出 vdec0。
// 两种情况下 Win 都写出内存块总数、第一个未知块与长度不足块的序号，调用者据此各记一行日志：
// 未知块与长度不足的块都忽略，不建映射；同一基址出现多块时取第一块长度足够的；第 8 块之前的内存块不参与识别
// （前 7 块归显示判定）。AV1 的两块基址（RKG_VID_WIN_AV1_*）与编码核的四块基址（RKG_VID_WIN_VENC*）视为已知、
// 由 video_av1_calc.h 与 video_venc_calc.h 识别，本函数不报它们；DP0 的基址（RKG_DISP_DP_WIN_PHYS）同样视为已知，
// 由显示目标接入识别与映射，本函数不报、也不建映射；vdec1 的基址（RKG_VID_WIN_VDEC1_*）在本函数
// 里识别，认出时写 HaveVdec1 与 Vdec1Pa/Vdec1Len，调用者照 vdec0 的做法建映射；VDPU121、rkjpegd、VEPU121 与 RGA3
// 两核的基址（RKG_VID_WIN_VDPU121_*、RKG_VID_WIN_JPEGD_*、RKG_VID_WIN_JPEGE_*、RKG_VID_WIN_RGA3*_*）同样在本函数里
// 识别，写 HaveVdpu121、HaveJpegd、HaveJpege、HaveRga30、HaveRga31 与各自的基址与长度；IEP2 的基址
// （RKG_VID_WIN_IEP2_*）同样在本函数里识别，写 HaveIep2 与 Iep2Pa/Iep2Len。
// ShortIndex 是 vdec0、vdec1、VDPU121、rkjpegd、VEPU121、RGA3 两核与 IEP2 合计的第一个长度不足块。
// 调用条件：与 RkgDispCalcWinFromRes 相同，输入是翻译后资源表的原样副本；
// 数组为空或个数为 0 时返回 0，不越界读。
static __inline uint32_t
RkgVidCalcWinFromRes (uint32_t Count, const RKG_DISP_RES *Res, RKG_VID_WIN_RES *Win)
{
  uint32_t I;
  uint32_t Mem = 0;

  Win->HaveWindow = 0;
  Win->HaveVdec1 = 0;
  Win->MemCount = 0;
  Win->BadIndex = 0;
  Win->ShortIndex = 0;
  Win->Pa = 0;
  Win->Len = 0;
  Win->Vdec1Pa = 0;
  Win->Vdec1Len = 0;
  Win->HaveVdpu121 = 0;
  Win->HaveJpegd = 0;
  Win->Vdpu121Pa = 0;
  Win->Vdpu121Len = 0;
  Win->JpegdPa = 0;
  Win->JpegdLen = 0;
  Win->HaveJpege = 0;
  Win->JpegePa = 0;
  Win->JpegeLen = 0;
  Win->HaveRga30 = 0;
  Win->HaveRga31 = 0;
  Win->Rga30Pa = 0;
  Win->Rga30Len = 0;
  Win->Rga31Pa = 0;
  Win->Rga31Len = 0;
  Win->HaveIep2 = 0;
  Win->Iep2Pa = 0;
  Win->Iep2Len = 0;
  if (Res == 0 || Count == 0) {
    return 0;
  }
  for (I = 0; I < Count; I++) {
    if (Res[I].Type != RKG_DISP_RES_MEMORY) {
      continue;                              // 中断等描述符不占内存块号
    }
    Mem++;
    if (Mem <= 1 + RKG_DISP_RES_WIN_TOTAL) {
      continue;                              // 前 7 块是 GPU 寄存器与显示窗口，归显示判定
    }
    if (Res[I].Pa == RKG_VID_WIN_AV1_DEC_PHYS || Res[I].Pa == RKG_VID_WIN_AV1_MMU_PHYS ||
        Res[I].Pa == RKG_VID_WIN_VENC0_PHYS || Res[I].Pa == RKG_VID_WIN_VENC0_MMU_PHYS ||
        Res[I].Pa == RKG_VID_WIN_VENC1_PHYS || Res[I].Pa == RKG_VID_WIN_VENC1_MMU_PHYS) {
      continue;                              // AV1 与编码核的窗口由各自的识别函数处理，这里只视为已知
    }
    if (Res[I].Pa == RKG_DISP_DP_WIN_PHYS) {
      continue;                              // DP0 不是视频单元窗口：显示目标接入按基址识别与映射，这里只视为已知
    }
    if (Res[I].Pa == RKG_VOPMMU_WIN_PHYS) {
      continue;                              // vop_mmu 不是视频单元窗口：vopmmu.h 按基址与长度识别，这里只视为已知
    }
    if (Res[I].Pa == RKG_VID_WIN_VDEC1_PHYS) {
      if (Win->HaveVdec1 != 0) {
        continue;                            // vdec1 重复出现：已认出长度足够的一块，重复的忽略
      }
      if (Res[I].Len < RKG_VID_WIN_VDEC1_LEN) {
        if (Win->ShortIndex == 0) {
          Win->ShortIndex = I + 1;           // 基址对上但长度不足：不识别，写出位置
        }
        continue;
      }
      Win->HaveVdec1 = 1;
      Win->Vdec1Pa = Res[I].Pa;
      Win->Vdec1Len = Res[I].Len;
      continue;
    }
    if (RkgVidWinTake(&Res[I], I + 1, RKG_VID_WIN_VDPU121_PHYS, RKG_VID_WIN_VDPU121_LEN, &Win->HaveVdpu121,
                      &Win->Vdpu121Pa, &Win->Vdpu121Len, &Win->ShortIndex) != 0 ||
        RkgVidWinTake(&Res[I], I + 1, RKG_VID_WIN_JPEGD_PHYS, RKG_VID_WIN_JPEGD_LEN, &Win->HaveJpegd,
                      &Win->JpegdPa, &Win->JpegdLen, &Win->ShortIndex) != 0 ||
        RkgVidWinTake(&Res[I], I + 1, RKG_VID_WIN_JPEGE_PHYS, RKG_VID_WIN_JPEGE_LEN, &Win->HaveJpege,
                      &Win->JpegePa, &Win->JpegeLen, &Win->ShortIndex) != 0 ||
        RkgVidWinTake(&Res[I], I + 1, RKG_VID_WIN_RGA30_PHYS, RKG_VID_WIN_RGA30_LEN, &Win->HaveRga30,
                      &Win->Rga30Pa, &Win->Rga30Len, &Win->ShortIndex) != 0 ||
        RkgVidWinTake(&Res[I], I + 1, RKG_VID_WIN_RGA31_PHYS, RKG_VID_WIN_RGA31_LEN, &Win->HaveRga31,
                      &Win->Rga31Pa, &Win->Rga31Len, &Win->ShortIndex) != 0 ||
        RkgVidWinTake(&Res[I], I + 1, RKG_VID_WIN_IEP2_PHYS, RKG_VID_WIN_IEP2_LEN, &Win->HaveIep2,
                      &Win->Iep2Pa, &Win->Iep2Len, &Win->ShortIndex) != 0) {
      continue;                              // VDPU121、rkjpegd、VEPU121、RGA3 两核与 IEP2 的窗口：认出、长度不足或重复，都不算未知块
    }
    if (Res[I].Pa != RKG_VID_WIN_VDEC0_PHYS) {
      if (Win->BadIndex == 0) {
        Win->BadIndex = I + 1;               // 第一个未知基址
      }
      continue;
    }
    if (Win->HaveWindow != 0) {
      continue;                              // vdec0 重复出现：已认出长度足够的一块，重复的忽略
    }
    if (Res[I].Len < RKG_VID_WIN_VDEC0_LEN) {
      if (Win->ShortIndex == 0) {
        Win->ShortIndex = I + 1;             // 基址对上但长度不足：不识别，写出位置
      }
      continue;
    }
    Win->HaveWindow = 1;
    Win->Pa = Res[I].Pa;
    Win->Len = Res[I].Len;
  }
  Win->MemCount = Mem;
  return Win->HaveWindow;
}

// ---- PMU 与 CRU 的寄存器偏移 ----------------------------------------------------------------------------------------
// PMU1 基址 0xFD8D8000、CRU 基址 0xFD7C0000 由 GPU 内核驱动映射（rk3588gpu.h 的 Dev->Pmu / Dev->Cru），
// 两组寄存器都在常开域。偏移与位的依据：docs\video\platform\power-clock\platform.md 的 PMU 与 CRU 两节。
#define RKG_VID_PMU_REQ          0x10Cu  // 1 = 请求总线空闲
#define RKG_VID_PMU_ACK          0x118u  // 1 = 空闲请求已应答
#define RKG_VID_PMU_IDLE         0x120u  // 1 = 总线已空闲
#define RKG_VID_PMU_PWR          0x14Cu  // 写 1 断电、写 0 上电（第二组在 0x150，快照不含）
#define RKG_VID_PMU_STATUS       0x180u  // 1 = 已断电（仅 PD_VCODEC 用它判断）
#define RKG_VID_PMU_MEMPWR       0x1A0u  // 内存电源，位号同 PWR；写 1 断电
#define RKG_VID_PMU_CHAIN        0x1F0u  // 1 = 内存电源链已上电
#define RKG_VID_PMU_MEMSTATUS    0x1F8u  // 0 = 内存已上电、1 = 已断电
#define RKG_VID_PMU_REPAIR       0x290u  // 1 = 已上电且修复完成（有 repair 位的域用它判断）

// CRU 地址公式：CLKSEL_CON(n) = 0x300 + 4n、GATE_CON(n) = 0x800 + 4n、SOFTRST_CON(n) = 0xA00 + 4n、
// PLL_CON(n) = 4n、MODE_CON0 = 0x280（platform.md 引 ref/linux/soc/clk.h）。本文件把 CLKGATE_CON 简写为 GATE。
#define RKG_VID_CRU_SEL89        0x464u  // hclk_rkvdec0_root、aclk_rkvdec0_root、aclk_rkvdec_ccu 的选源与分频
#define RKG_VID_CRU_SEL90        0x468u  // clk_rkvdec0_ca、clk_rkvdec0_hevc_ca
#define RKG_VID_CRU_SEL91        0x46Cu  // clk_rkvdec0_core
#define RKG_VID_CRU_SEL98        0x488u  // aclk_vdpu_root、aclk_vdpu_low_root、hclk_vdpu_root
#define RKG_VID_CRU_SEL99        0x48Cu  // aclk_jpeg_decoder_root
#define RKG_VID_CRU_GATE40       0x8A0u  // vdec0 的十个门控（bit0～9，位为 1 = 时钟停止）
#define RKG_VID_CRU_GATE44       0x8B0u  // VDPU 根时钟的门控（bit0～3 为本模块检查的四个）
#define RKG_VID_CRU_GATE45       0x8B4u  // PD_VDPU 下其余单元的门控（快照带上，序列要用）
#define RKG_VID_CRU_RST40        0xAA0u  // vdec0 的七根复位线（bit3～9，位为 1 = 复位保持）
#define RKG_VID_CRU_RST44        0xAB0u  // VDPU 的三根 BIU 复位线（bit4～6）
#define RKG_VID_CRU_GPLL_CON0    0x1C0u  // [9:0] = m
#define RKG_VID_CRU_GPLL_CON1    0x1C4u  // [5:0] = p、[8:6] = s
#define RKG_VID_CRU_GPLL_CON2    0x1C8u  // [15:0] = k（小数部分）
#define RKG_VID_CRU_MODE_CON0    0x280u  // [3:2] = GPLL 模式：0 晶振、1 PLL

// ---- 快照：23 个 32 位寄存器，顺序固定 --------------------------------------------------------------------------------
// 顺序按 design.md 的快照表：PMU 9 个、CRU 选源与分频 5 个、CRU 门控 3 个、CRU 复位 2 个、CRU GPLL 4 个。
// Escape 出参的 Snap[3][23] 按 Pmu、Sel、Gate、Rst、Gpll 的声明顺序平铺（rk3588gpu_wddm.h）。
typedef struct _RKG_VID_SNAP {
  uint32_t Valid;               // 1 = 已从硬件读出；0 = PMU 或 CRU 没有映射，其余字段无意义
  /* PMU（9 个） */
  uint32_t Req;                 // 0x10C
  uint32_t Ack;                 // 0x118
  uint32_t Idle;                // 0x120
  uint32_t Pwr;                 // 0x14C
  uint32_t Status;              // 0x180
  uint32_t MemPwr;              // 0x1A0
  uint32_t Chain;               // 0x1F0
  uint32_t MemStatus;           // 0x1F8
  uint32_t Repair;              // 0x290
  /* CRU 选源与分频（5 个） */
  uint32_t Sel89;               // CLKSEL_CON(89)
  uint32_t Sel90;               // CLKSEL_CON(90)
  uint32_t Sel91;               // CLKSEL_CON(91)
  uint32_t Sel98;               // CLKSEL_CON(98)
  uint32_t Sel99;               // CLKSEL_CON(99)
  /* CRU 门控（3 个） */
  uint32_t Gate40;              // GATE_CON(40)
  uint32_t Gate44;              // GATE_CON(44)
  uint32_t Gate45;              // GATE_CON(45)
  /* CRU 复位（2 个） */
  uint32_t Rst40;               // SOFTRST_CON(40)
  uint32_t Rst44;               // SOFTRST_CON(44)
  /* CRU GPLL（4 个） */
  uint32_t GpllCon0;            // GPLL_CON0
  uint32_t GpllCon1;            // GPLL_CON1
  uint32_t GpllCon2;            // GPLL_CON2
  uint32_t ModeCon0;            // MODE_CON0
} RKG_VID_SNAP;

// 快照 → Escape 出参一行的平铺（diagnostics/reference.md 的 Snap[3][23]）：23 个寄存器按上面的声明顺序逐个拷出，
// Valid 不拷（它是读侧的标记，出参用"行全 0"表示没执行到）。Out 是 uint32_t[RKG_VID_SNAP_REGS]（下一行定义；
// rk3588gpu_wddm.h 另有同值的 RKGPU_VID_PROBE_SNAP_REGS，两边不一致时主机单测点名）。主机单测用它核对
// 平铺顺序与快照字段一致。
#define RKG_VID_SNAP_REGS       23u

static __inline void
RkgVidSnapFlatten (const RKG_VID_SNAP *Snap, uint32_t *Out)
{
  Out[0] = Snap->Req;            Out[1] = Snap->Ack;         Out[2] = Snap->Idle;
  Out[3] = Snap->Pwr;            Out[4] = Snap->Status;      Out[5] = Snap->MemPwr;
  Out[6] = Snap->Chain;          Out[7] = Snap->MemStatus;   Out[8] = Snap->Repair;
  Out[9] = Snap->Sel89;          Out[10] = Snap->Sel90;      Out[11] = Snap->Sel91;
  Out[12] = Snap->Sel98;         Out[13] = Snap->Sel99;
  Out[14] = Snap->Gate40;        Out[15] = Snap->Gate44;     Out[16] = Snap->Gate45;
  Out[17] = Snap->Rst40;         Out[18] = Snap->Rst44;
  Out[19] = Snap->GpllCon0;      Out[20] = Snap->GpllCon1;   Out[21] = Snap->GpllCon2;
  Out[22] = Snap->ModeCon0;
}

// ---- 九个视频电源域的位 ----------------------------------------------------------------------------------------------
// 位号见 platform.md 的"视频电源域的位"。0xFF = 快照里读不到这一位（没有该类位，或 pwr 位在快照外的寄存器）。
// PD_RGA31 的 pwr 位在 PMU 0x150 bit0（RKG_VID_PD_RGA31_PWR），快照没有这个寄存器，解码只用 repair 位。
#define RKG_VID_PD_VCODEC        0u      // 需要外部电源 vdd_vdenc_s0；没有 repair 位，用 STATUS 判断
#define RKG_VID_PD_VENC0         1u
#define RKG_VID_PD_VENC1         2u
#define RKG_VID_PD_RKVDEC0       3u
#define RKG_VID_PD_RKVDEC1       4u
#define RKG_VID_PD_VDPU          5u
#define RKG_VID_PD_RGA30         6u
#define RKG_VID_PD_AV1           7u
#define RKG_VID_PD_RGA31         8u
#define RKG_VID_PD_COUNT         9u
#define RKG_VID_PD_NONE          0xFFu
#define RKG_VID_PD_RGA31_PWR     0u      // PD_RGA31 的 pwr 位在 PMU 0x150 bit0；快照没有 0x150，上电序列（后续批次）用

// 域状态：上电、断电、过渡中。过渡中 = 请求的方向与状态位不一致（正在切换）
#define RKG_VID_PD_OFF           0u
#define RKG_VID_PD_ON            1u
#define RKG_VID_PD_TRANS         2u

typedef struct _RKG_VID_PD_BITS {
  uint8_t Pwr;      // PWR 0x14C 的位号：写 1 断电、写 0 上电
  uint8_t Status;   // STATUS 0x180 的位号：1 = 已断电（仅 PD_VCODEC 有）
  uint8_t Repair;   // REPAIR 0x290 的位号：1 = 已上电且修复完成
  uint8_t Idle;     // REQ 0x10C / ACK 0x118 / IDLE 0x120 的公共位号（PD_VCODEC、PD_RGA30 没有握手）
  uint8_t Mem;      // CHAIN 0x1F0 / MEM_STATUS 0x1F8 的位号（PD_VCODEC 没有内存位）
} RKG_VID_PD_BITS;

static const RKG_VID_PD_BITS RkgVidPdBits[RKG_VID_PD_COUNT] = {
  /* PD_VCODEC  */ {  2u,  2u, RKG_VID_PD_NONE, RKG_VID_PD_NONE, RKG_VID_PD_NONE },
  /* PD_VENC0   */ {  6u, RKG_VID_PD_NONE,  5u,  4u, 14u },
  /* PD_VENC1   */ {  7u, RKG_VID_PD_NONE,  6u,  5u, 15u },
  /* PD_RKVDEC0 */ {  8u, RKG_VID_PD_NONE,  7u,  6u, 16u },
  /* PD_RKVDEC1 */ {  9u, RKG_VID_PD_NONE,  8u,  7u, 17u },
  /* PD_VDPU    */ { 10u, RKG_VID_PD_NONE,  9u,  8u, 18u },
  /* PD_RGA30   */ { 11u, RKG_VID_PD_NONE, 10u, RKG_VID_PD_NONE, 19u },
  /* PD_AV1     */ { 12u, RKG_VID_PD_NONE, 11u,  9u, 20u },
  /* PD_RGA31   */ { RKG_VID_PD_NONE, RKG_VID_PD_NONE, 15u, 12u, 24u },   // pwr 位在 0x150，快照没有它
};

// 一个域的状态（RKG_VID_PD_*）。有 repair 位的域按 repair 判断；repair 为 0 且快照读得到 pwr 位时，按 pwr 的
// 请求方向区分已断电与过渡中。PD_VCODEC 按 STATUS 判断，PWR 与 STATUS 不一致即过渡中。PD_RGA31 的快照没有
// pwr 位，repair 为 1 即按已上电算、为 0 按已断电算。Valid 为 0 时全部按断电算。
static __inline uint32_t
RkgVidPdState (const RKG_VID_SNAP *Snap, uint32_t Dom)
{
  const RKG_VID_PD_BITS *B = &RkgVidPdBits[Dom];
  uint32_t Pwr1;
  uint32_t Stat1;

  if (Snap->Valid == 0u) {
    return RKG_VID_PD_OFF;
  }
  if (B->Repair != RKG_VID_PD_NONE) {
    if (((Snap->Repair >> B->Repair) & 1u) != 0u) {
      return RKG_VID_PD_ON;
    }
    if (B->Pwr == RKG_VID_PD_NONE) {
      return RKG_VID_PD_OFF;               // pwr 位不在快照里（PD_RGA31）：repair 为 0 即已断电
    }
    Pwr1 = (Snap->Pwr >> B->Pwr) & 1u;
    return (Pwr1 != 0u) ? RKG_VID_PD_OFF : RKG_VID_PD_TRANS;
  }
  Pwr1 = (Snap->Pwr >> B->Pwr) & 1u;
  Stat1 = (Snap->Status >> B->Status) & 1u;
  if (Pwr1 == Stat1) {
    return (Stat1 != 0u) ? RKG_VID_PD_OFF : RKG_VID_PD_ON;
  }
  return RKG_VID_PD_TRANS;
}

// 一个域的总线空闲状态。返回 0 = 没有空闲请求或未应答、1 = 空闲请求（Req）或已应答（Ack）、
// 0xFFFFFFFF = 没有握手位。Ack 为 1 表示这个域的总线接口已停下来。
static __inline uint32_t
RkgVidPdIdleReq (const RKG_VID_SNAP *Snap, uint32_t Dom)
{
  const RKG_VID_PD_BITS *B = &RkgVidPdBits[Dom];

  if (Snap->Valid == 0u || B->Idle == RKG_VID_PD_NONE) {
    return 0xFFFFFFFFu;
  }
  return (Snap->Req >> B->Idle) & 1u;
}

static __inline uint32_t
RkgVidPdIdleAck (const RKG_VID_SNAP *Snap, uint32_t Dom)
{
  const RKG_VID_PD_BITS *B = &RkgVidPdBits[Dom];

  if (Snap->Valid == 0u || B->Idle == RKG_VID_PD_NONE) {
    return 0xFFFFFFFFu;
  }
  return (Snap->Ack >> B->Idle) & 1u;
}

// 一个域的内存状态。返回 1 = 内存已上电（MEM_STATUS 位为 0）、0 = 已断电、0xFFFFFFFF = 没有内存位。
// 上电序列只在内存仍上电（返回 1，即 MEM_STATUS 位为 0）时做内存复位（design.md 上电表第 4、6、10、12 步）。
static __inline uint32_t
RkgVidPdMemOn (const RKG_VID_SNAP *Snap, uint32_t Dom)
{
  const RKG_VID_PD_BITS *B = &RkgVidPdBits[Dom];

  if (Snap->Valid == 0u || B->Mem == RKG_VID_PD_NONE) {
    return 0xFFFFFFFFu;
  }
  return ((Snap->MemStatus >> B->Mem) & 1u) ^ 1u;
}

// ---- vdec0 的十个门控与七根复位线 ------------------------------------------------------------------------------------
// 十个门控是 GATE_CON(40) bit0～9（platform.md 的 vdec0 与 VDPU 根时钟表）；七个门控位 0、1、3～9 加上
// GATE_CON(44) 的 bit0、2 在"能否访问"里检查。七根复位线是 SOFTRST_CON(40) bit3～9。
#define RKG_VID_GATE_COUNT       10u
#define RKG_VID_RST_COUNT        7u

// 门控第 Idx 位（0～9 对应 GATE_CON(40) bit0～9）的时钟是否打开：门控位为 0 = 打开
static __inline uint32_t
RkgVidGateOn (const RKG_VID_SNAP *Snap, uint32_t Idx)
{
  if (Snap->Valid == 0u) {
    return 0u;
  }
  return (~Snap->Gate40 >> Idx) & 1u;
}

// 复位线第 Idx 根（0～6 对应 SOFTRST_CON(40) bit3～9）是否保持着
static __inline uint32_t
RkgVidRstHeld (const RKG_VID_SNAP *Snap, uint32_t Idx)
{
  if (Snap->Valid == 0u) {
    return 1u;
  }
  return (Snap->Rst40 >> (Idx + 3u)) & 1u;
}

// ---- GPLL：频率与核对 ------------------------------------------------------------------------------------------------
// 输出 = 24 MHz × m / p >> s，k ≠ 0 时另有小数部分（platform.md 的 GPLL 表；算法与 gpuclk.h 的 GpuClkPllKhz 相同）。
// Ok = 1 是"能否上电"的 GPLL 项：PLL 模式、没有小数部分、正好 1188 MHz。
#define RKG_VID_XIN24M_KHZ       24000u
#define RKG_VID_GPLL_KHZ         1188000u   // 开发板实测（TF-A rk3588_clk.c 的 GPLL_RATE）
#define RKG_VID_GPLL_MODE_XIN    0u
#define RKG_VID_GPLL_MODE_PLL    1u

typedef struct _RKG_VID_GPLL {
  uint32_t Khz;     // 按 m、p、s 算出的频率，不含小数部分；p 为 0 时为 0
  uint32_t Mode;    // MODE_CON0 [3:2]：0 晶振、1 PLL
  uint32_t Ok;      // 1 = PLL 模式、k 为 0、正好 1188 MHz
} RKG_VID_GPLL;

static __inline void
RkgVidGpll (const RKG_VID_SNAP *Snap, RKG_VID_GPLL *Out)
{
  uint32_t M = Snap->GpllCon0 & 0x3FFu;
  uint32_t P = Snap->GpllCon1 & 0x3Fu;
  uint32_t S = (Snap->GpllCon1 >> 6u) & 7u;

  Out->Mode = (Snap->ModeCon0 >> 2u) & 3u;
  Out->Khz = (P == 0u) ? 0u : (RKG_VID_XIN24M_KHZ * M / P) >> S;
  Out->Ok = (Out->Mode == RKG_VID_GPLL_MODE_PLL && (Snap->GpllCon2 & 0xFFFFu) == 0u &&
             Out->Khz == RKG_VID_GPLL_KHZ) ? 1u : 0u;
}

// ---- 十个时钟：源、分频与频率 ----------------------------------------------------------------------------------------
// 源与分频字段见 platform.md 的"vdec0 与 VDPU 根时钟"表。固定源按开发板 Linux 下的读数计（design.md 的快照一节）；
// 固定源在 Windows 下的实际频率未确认，CPLL 之外（NPLL、SPLL）的频率未查到，解码为 0——结果仅用于日志，不用于判定。
#define RKG_VID_CLKSRC_GPLL      0u       // 按 GPLL_CON0/1 计算
#define RKG_VID_CLKSRC_CPLL      1u       // 1500 MHz（gpuclk.h 的 CPLL_RATE，开发板读数相同）
#define RKG_VID_CLKSRC_AUPLL     2u       // 786 MHz（开发板 Linux clk_summary）
#define RKG_VID_CLKSRC_NPLL      3u       // 未确认 → 0
#define RKG_VID_CLKSRC_SPLL      4u       // 未确认 → 0
#define RKG_VID_CLKSRC_1000M     5u       // clk_1000m_src 1000 MHz
#define RKG_VID_CLKSRC_400M      6u       // clk_400m_src 396 MHz
#define RKG_VID_CLKSRC_200M      7u       // clk_200m_src 198 MHz
#define RKG_VID_CLKSRC_100M      8u       // clk_100m_src 100 MHz
#define RKG_VID_CLKSRC_50M       9u       // clk_50m_src 50 MHz
#define RKG_VID_CLKSRC_XIN24M    10u      // xin24m 24 MHz
#define RKG_VID_CLKSRC_UNKNOWN   11u      // 表里没有的源（例如 aclk_vdpu_root 的第 4 种编码）→ 0
#define RKG_VID_CLK_COUNT        10u

typedef struct _RKG_VID_CLK {
  const char *Name;   // Linux 的时钟名，日志用
  uint32_t    Src;    // RKG_VID_CLKSRC_*
  uint32_t    Div;    // 读数里的分频值 + 1（÷Div）；没有分频位的时钟为 1
  uint32_t    Khz;    // 源频率 ÷ Div；源频率未确认时为 0
  uint32_t    GateOn; // 1 = 门控打开（门控位为 0）
} RKG_VID_CLK;

// 每个时钟的寄存器位置。SelIdx：0 = Sel89、1 = Sel90、2 = Sel91、3 = Sel98、4 = Sel99。GateReg：0 = GATE_CON(40)、
// 1 = GATE_CON(44)。SrcLo/SrcW、DivLo/DivW 是选源与分频字段在选源寄存器里的最低位与位数。
typedef struct _RKG_VID_CLK_DESC {
  const char *Name;
  uint8_t  SelIdx;
  uint8_t  SrcLo;
  uint8_t  SrcW;
  uint8_t  DivLo;
  uint8_t  DivW;
  uint8_t  GateReg;
  uint8_t  GateBit;
} RKG_VID_CLK_DESC;

static const RKG_VID_CLK_DESC RkgVidClkDesc[RKG_VID_CLK_COUNT] = {
  /* 0 hclk_rkvdec0_root      */ { "hclk_rkvdec0_root",       0u,  0u, 2u,  0u, 0u, 0u, 0u },
  /* 1 aclk_rkvdec0_root      */ { "aclk_rkvdec0_root",       0u,  7u, 2u,  2u, 5u, 0u, 1u },
  /* 2 aclk_rkvdec_ccu        */ { "aclk_rkvdec_ccu",         0u, 14u, 2u,  9u, 5u, 0u, 2u },
  /* 3 clk_rkvdec0_ca         */ { "clk_rkvdec0_ca",          1u,  5u, 1u,  0u, 5u, 0u, 7u },
  /* 4 clk_rkvdec0_hevc_ca    */ { "clk_rkvdec0_hevc_ca",     1u, 11u, 2u,  6u, 5u, 0u, 8u },
  /* 5 clk_rkvdec0_core       */ { "clk_rkvdec0_core",        2u,  5u, 1u,  0u, 5u, 0u, 9u },
  /* 6 aclk_vdpu_root         */ { "aclk_vdpu_root",          3u,  5u, 2u,  0u, 5u, 1u, 0u },
  /* 7 aclk_vdpu_low_root     */ { "aclk_vdpu_low_root",      3u,  7u, 2u,  0u, 0u, 1u, 1u },
  /* 8 hclk_vdpu_root         */ { "hclk_vdpu_root",          3u,  9u, 2u,  0u, 0u, 1u, 2u },
  /* 9 aclk_jpeg_decoder_root */ { "aclk_jpeg_decoder_root",  4u,  5u, 2u,  0u, 5u, 1u, 3u },
};

// 选源编码 → RKG_VID_CLKSRC_*，每行按该时钟选源字段的取值顺序（platform.md 的表）。
static const uint8_t RkgVidClkMux[RKG_VID_CLK_COUNT][4] = {
  /* 0 hclk_rkvdec0_root      */ { RKG_VID_CLKSRC_200M,  RKG_VID_CLKSRC_100M, RKG_VID_CLKSRC_50M,  RKG_VID_CLKSRC_XIN24M },
  /* 1 aclk_rkvdec0_root      */ { RKG_VID_CLKSRC_GPLL,  RKG_VID_CLKSRC_CPLL, RKG_VID_CLKSRC_AUPLL, RKG_VID_CLKSRC_SPLL },
  /* 2 aclk_rkvdec_ccu        */ { RKG_VID_CLKSRC_GPLL,  RKG_VID_CLKSRC_CPLL, RKG_VID_CLKSRC_AUPLL, RKG_VID_CLKSRC_SPLL },
  /* 3 clk_rkvdec0_ca         */ { RKG_VID_CLKSRC_GPLL,  RKG_VID_CLKSRC_CPLL, RKG_VID_CLKSRC_UNKNOWN, RKG_VID_CLKSRC_UNKNOWN },
  /* 4 clk_rkvdec0_hevc_ca    */ { RKG_VID_CLKSRC_GPLL,  RKG_VID_CLKSRC_CPLL, RKG_VID_CLKSRC_NPLL,  RKG_VID_CLKSRC_1000M },
  /* 5 clk_rkvdec0_core       */ { RKG_VID_CLKSRC_GPLL,  RKG_VID_CLKSRC_CPLL, RKG_VID_CLKSRC_UNKNOWN, RKG_VID_CLKSRC_UNKNOWN },
  /* 6 aclk_vdpu_root         */ { RKG_VID_CLKSRC_GPLL,  RKG_VID_CLKSRC_CPLL, RKG_VID_CLKSRC_AUPLL, RKG_VID_CLKSRC_UNKNOWN },
  /* 7 aclk_vdpu_low_root     */ { RKG_VID_CLKSRC_400M,  RKG_VID_CLKSRC_200M, RKG_VID_CLKSRC_100M,  RKG_VID_CLKSRC_XIN24M },
  /* 8 hclk_vdpu_root         */ { RKG_VID_CLKSRC_200M,  RKG_VID_CLKSRC_100M, RKG_VID_CLKSRC_50M,   RKG_VID_CLKSRC_XIN24M },
  /* 9 aclk_jpeg_decoder_root */ { RKG_VID_CLKSRC_GPLL,  RKG_VID_CLKSRC_CPLL, RKG_VID_CLKSRC_AUPLL, RKG_VID_CLKSRC_SPLL },
};

// 固定源频率（kHz）；GPLL 与 UNKNOWN 在 RkgVidClks 里另算
static const uint32_t RkgVidClkSrcKhz[12] = {
  0u,                    /* GPLL：按快照算 */   1500000u,            /* CPLL  */
  786000u,               /* AUPLL */            0u,                  /* NPLL 未确认 */
  0u,                    /* SPLL 未确认 */      1000000u,            /* clk_1000m_src */
  396000u,               /* clk_400m_src */     198000u,             /* clk_200m_src */
  100000u,               /* clk_100m_src */     50000u,              /* clk_50m_src */
  24000u,                /* xin24m */           0u,                  /* UNKNOWN */
};

static __inline uint32_t
RkgVidClkField (uint32_t V, uint32_t Lo, uint32_t W)
{
  return (W == 0u) ? 0u : ((V >> Lo) & ((1u << W) - 1u));
}

// 解码十个时钟。Gpll 传 RkgVidGpll 的结果（GPLL 的频率按寄存器算，其余源用固定值）。
// Clks 是 RKG_VID_CLK[RKG_VID_CLK_COUNT]，顺序与 RkgVidClkDesc 相同。
static __inline void
RkgVidClks (const RKG_VID_SNAP *Snap, const RKG_VID_GPLL *Gpll, RKG_VID_CLK *Clks)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_CLK_COUNT; I++) {
    const RKG_VID_CLK_DESC *D = &RkgVidClkDesc[I];
    uint32_t Sel = (&Snap->Sel89)[D->SelIdx];
    uint32_t Src = RkgVidClkMux[I][RkgVidClkField(Sel, D->SrcLo, D->SrcW)];
    uint32_t Khz = (Src == RKG_VID_CLKSRC_GPLL) ? Gpll->Khz : RkgVidClkSrcKhz[Src];
    uint32_t Gate = (D->GateReg == 0u) ? Snap->Gate40 : Snap->Gate44;

    Clks[I].Name = D->Name;
    Clks[I].Src = Src;
    Clks[I].Div = RkgVidClkField(Sel, D->DivLo, D->DivW) + 1u;
    Clks[I].Khz = Khz / Clks[I].Div;
    Clks[I].GateOn = (Snap->Valid == 0u) ? 0u : ((~Gate >> D->GateBit) & 1u);
  }
}

// ---- "能否上电"与"能否访问"两项判定 ----------------------------------------------------------------------------------
// 判定项与顺序按 design.md。返回 1 = 全部满足，可以执行上电序列（或读 vdec0 的寄存器）；返回 0 = Fail 填第一个
// 不满足的项：序号、寄存器在哪一组、偏移与读数，调用者写一行原因（对象、寄存器与读数），不写任何寄存器。
typedef struct _RKG_VID_CHK {
  uint32_t Item;    // 第一个不满足的项，从 1 起；返回 1 时为 0。"能否上电"的项：1 快照有效、2 PD_VCODEC 已上电、
                    //   3 五个域已断电、4 GPLL 可用。"能否访问"的项：1 两个域已上电、2 总线已撤出空闲、
                    //   3 九个门控已打开、4 两个根时钟已打开、5 复位线已撤销。模式 1 读数判定的项：
                    //   1 产品号、2 组 0 STATUS、3 组 1 STATUS
  uint32_t Space;   // RKG_VID_SP_*；项 1（快照无效）没有寄存器，保持 RKG_VID_SP_PMU、Off 与 Val 为 0
  uint32_t Off;     // 寄存器在 PMU、CRU 或 vdec0 窗口内的偏移（按 Space）
  uint32_t Val;     // 该寄存器的读数
} RKG_VID_CHK;

static __inline uint32_t
RkgVidChkFail (RKG_VID_CHK *Fail, uint32_t Item, uint32_t Space, uint32_t Off, uint32_t Val)
{
  Fail->Item = Item;
  Fail->Space = Space;
  Fail->Off = Off;
  Fail->Val = Val;
  return 0u;
}

// 判定拒绝的原因行这次要不要写：同一原因（项、寄存器组、偏移与读数都不变）只在第一次写行，之后只计数，
// 原因变化时重写一行，避免反复探测时日志被同一行占满。Refused 是含本次的累计拒绝次数，Last 是上次写行时
// 记录的原因；返回 1 = 写行，写行后调用者把本次原因存进 Last。上电入口（video_hw.c）与主机单测共用。
static __inline uint32_t
RkgVidChkLogAgain (const RKG_VID_CHK *Last, uint32_t Refused, const RKG_VID_CHK *Chk)
{
  return (Refused == 1u || Last->Item != Chk->Item || Last->Space != Chk->Space ||
          Last->Off != Chk->Off || Last->Val != Chk->Val) ? 1u : 0u;
}

// "能否为 VDPU 公共段上电"（RkgVidVdpuGet 在 VdpuRefs == 0、准备执行公共段上电表 RkgVidVdpuSeqUp 时调用）：
//   只检查本段自己要切换的 PD_VDPU（以及公共前提 PD_VCODEC 与 GPLL），不要求同级的其余子域断电：
//   1. 快照有效；2. PD_VCODEC 已上电（0x14C bit2 与 0x180 bit2 都为 0）；
//   3. PD_VDPU 已断电（0x14C bit10 为 1，且 0x290 bit9 为 0）；4. GPLL 可用（PLL 模式、k 为 0、1188 MHz）。
static __inline uint32_t
RkgVidVdpuCanPowerOn (const RKG_VID_SNAP *Snap, RKG_VID_CHK *Fail)
{
  RKG_VID_GPLL G;

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Pwr & 0x00000004u) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Status & 0x00000004u) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_STATUS, Snap->Status);
  }
  if ((Snap->Pwr & 0x00000400u) == 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Repair & 0x00000200u) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  RkgVidGpll(Snap, &G);
  if (G.Mode != RKG_VID_GPLL_MODE_PLL) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0, Snap->ModeCon0);
  }
  if ((Snap->GpllCon2 & 0xFFFFu) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2, Snap->GpllCon2);
  }
  if (G.Khz != RKG_VID_GPLL_KHZ) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0, Snap->GpllCon0);
  }
  return 1u;
}

// "能否为 vdec0 上电"（VdpuHeld = 公共段是否已由别的单元占着，即 Dev->Vid->VdpuRefs != 0）：
//   只检查本链自己要切换的域，不要求无关的同级域（PD_RKVDEC1、PD_AV1、PD_RGA30）断电：
//   1. 快照有效；2. PD_VCODEC 已上电（0x14C bit2 与 0x180 bit2 都为 0）；
//   3. VdpuHeld == 0（走原表，切换 PD_VDPU 与 PD_RKVDEC0）：要求 PD_VDPU 与 PD_RKVDEC0 都已断电；
//      VdpuHeld != 0（走 vdec0 段表，只切换 PD_RKVDEC0）：共享父域 PD_VDPU 按"已满足"核对已上电、撤出空闲且两个
//      根时钟打开（0x14C bit10 为 0、0x290 bit9 为 1、0x120 bit8 为 0、GATE_CON(44) bit0 与 bit2 为 0），且
//      PD_RKVDEC0 已断电（0x14C bit8 为 1、0x290 bit7 为 0）；
//   4. GPLL 可用（PLL 模式、k 为 0、1188 MHz）。
static __inline uint32_t
RkgVidVdec0CanPowerOn (const RKG_VID_SNAP *Snap, uint32_t VdpuHeld, RKG_VID_CHK *Fail)
{
  RKG_VID_GPLL G;

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Pwr & 0x00000004u) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Status & 0x00000004u) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_STATUS, Snap->Status);
  }
  if (VdpuHeld == 0u) {
    if ((Snap->Pwr & 0x00000400u) == 0u) {
      return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
    }
    if ((Snap->Repair & 0x00000200u) != 0u) {
      return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
    }
  } else {
    if ((Snap->Pwr & 0x00000400u) != 0u) {
      return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
    }
    if ((Snap->Repair & 0x00000200u) == 0u) {
      return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
    }
    if ((Snap->Idle & 0x00000100u) != 0u) {
      return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
    }
    if ((Snap->Gate44 & 0x00000005u) != 0u) {
      return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
    }
  }
  if ((Snap->Pwr & 0x00000100u) == 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Repair & 0x00000080u) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  RkgVidGpll(Snap, &G);
  if (G.Mode != RKG_VID_GPLL_MODE_PLL) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0, Snap->ModeCon0);
  }
  if ((Snap->GpllCon2 & 0xFFFFu) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2, Snap->GpllCon2);
  }
  if (G.Khz != RKG_VID_GPLL_KHZ) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0, Snap->GpllCon0);
  }
  return 1u;
}

// "能否上电"（design.md 的 VID-PLAT-PWR-REG 一节，不带引用掩码的纯快照判定）。任一项不满足时不写任何寄存器：
//   1. 快照有效；2. PD_VCODEC 已上电（0x14C bit2 与 0x180 bit2 都为 0）；
//   3. PD_RKVDEC0 已断电（0x14C bit8 为 1、0x290 bit7 为 0），共享父域 PD_VDPU 要么已断电（由本链上电），要么已由
//      别的单元上电且撤出空闲、两个根时钟打开（按"已满足"处理，不查同级的 PD_RKVDEC1、PD_AV1、PD_RGA30）；
//   4. GPLL 可用（PLL 模式、k 为 0、1188 MHz）。
static __inline uint32_t
RkgVidCanPowerOn (const RKG_VID_SNAP *Snap, RKG_VID_CHK *Fail)
{
  uint32_t VdpuOn = ((Snap->Valid != 0u) && ((Snap->Pwr & 0x00000400u) == 0u) &&
                     ((Snap->Repair & 0x00000200u) != 0u)) ? 1u : 0u;

  return RkgVidVdec0CanPowerOn(Snap, VdpuOn, Fail);
}

// "能否访问"（design.md 的 VID-PLAT-PWR-REG 一节）。上电序列完成后、读 vdec0 的任何寄存器之前重读快照做本判定，
// 不通过时不读，按失败处理并执行下电序列：
//   1. 0x290 bit9 与 bit7 为 1（PD_VDPU、PD_RKVDEC0 已上电）；2. 0x120 bit8 与 bit6 为 0（总线已撤出空闲）；
//   3. GATE_CON(40) 的 bit0、1、3～9 为 0（九个门控已打开，bit2 的 CCU 保持关闭）；
//   4. GATE_CON(44) 的 bit0 与 bit2 为 0（两个根时钟已打开）；5. SOFTRST_CON(40) bit3～9 与 SOFTRST_CON(44)
//   bit4～6 为 0（没有复位线拉着）。
static __inline uint32_t
RkgVidCanAccess (const RKG_VID_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if ((Snap->Valid == 0u) || ((Snap->Repair & 0x00000280u) != 0x00000280u)) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & 0x00000140u) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate40 & 0x000003FBu) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, Snap->Gate40);
  }
  if ((Snap->Gate44 & 0x00000005u) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  if ((Snap->Rst40 & 0x000003F8u) != 0u) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_CRU, RKG_VID_CRU_RST40, Snap->Rst40);
  }
  if ((Snap->Rst44 & 0x00000070u) != 0u) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, Snap->Rst44);
  }
  return 1u;
}

// ---- 探测入口的入参判定 ----------------------------------------------------------------------------------------------
// 入参 8 字节（rk3588gpu_wddm.h 的 rkgpu_esc_video_probe_in）：unit 在偏移 0、mode 在偏移 4。
// VIDEO_PROBE 不带 RKGPU_ESCF_INPLACE：出参从缓冲偏移 32 写起，与入参是同一块内存。因此入口判定
// 只能对着"调用方送来的那 8 字节"做——探测入口随后就清空出参并把 Version 写 2，而 Version 正好压在 unit 上，对着清过的
// 缓冲判定会读到 2，把任何请求都按 unit 2 拒绝（开发板实测，见 diagnostics/reference.md 的"入参与出参同址"）。
// 判据与拒绝取值（每一行拒绝日志要写出收到的值，见 PRJ-STY 第 8 节）：
//   unit 必须是 0（vdec0）、1（vdec1，探测体在 video_vdec1_hw.c）、2（AV1 与它的 VSI IOMMU，探测体在
//   video_av1_hw.c）、3（编码核 0）、4（编码核 1，它的探测先执行核 0 的上电表，探测体在 video_venc_hw.c）、
//   5（VDPU121，探测体在 video_v121_hw.c）、6（rkjpegd，探测体在 video_jpgd_hw.c）、7（VEPU121 的四个核，
//   一次探测按 Parameters\VideoJpegeCores 选中的核依次做，探测体在 video_jpege_hw.c）、8（RGA3 的两个核，
//   一次探测按 Parameters\VideoRgaCores 选中的核依次做，探测体在 video_rga3_hw.c）或 9（IEP2，探测体在
//   video_iep2_hw.c）；mode 必须是 0、1 或 2
//   （0 = 上电后立即下电，1 = 上电、读寄存器、下电，2 = 上电、软复位、硬复位并重新打开分页、读寄存器、
//   关闭分页、下电——单元 2 的模式 2 由它的探测体执行 AV1 复位与 VSI 分页的关闭再打开，见 video_av1_calc.h；
//   单元 3、4 的模式 2 由编码的探测体另判，见 video_venc_hw.c；单元 1 的模式 2 是 vdec1 的软复位与两组分页的
//   打开与关闭，见 video_vdec1_hw.c；单元 6 的模式 2 是强制复位、一组分页的打开与关闭和逐笔做的软复位，
//   见 video_jpgd_hw.c；单元 7 的模式 2 是每核的通路核对、强制复位与打开一组分页、CRU 复位，见
//   video_jpege_hw.c；单元 9 的模式 2 是通路核对、强制复位与打开一组分页、软复位与 CRU 复位，见
//   video_iep2_hw.c）。
#define RKG_VID_PROBE_UNIT_VDEC0 0u     // 单元 0：vdec0（VDPU381）
#define RKG_VID_PROBE_UNIT_VDEC1 1u     // 单元 1：vdec1（VDPU381，第二个解码核）与它的两组 IOMMU
#define RKG_VID_PROBE_UNIT_AV1   2u     // 单元 2：AV1（VDPU981）与它的 VSI IOMMU
#define RKG_VID_PROBE_UNIT_VENC0 3u     // 单元 3：编码核 0（VEPU580）与它的两组 IOMMU
#define RKG_VID_PROBE_UNIT_VENC1 4u     // 单元 4：编码核 1，上电与下电都经过核 0
#define RKG_VID_PROBE_UNIT_VDPU121 5u   // 单元 5：VDPU121（旧格式解码）与它的一组 IOMMU
#define RKG_VID_PROBE_UNIT_JPEGD 6u     // 单元 6：rkjpegd（JPEG 解码）与它的一组 IOMMU
#define RKG_VID_PROBE_UNIT_JPEGE 7u     // 单元 7：VEPU121 的四个核与各自的 IOMMU（一次探测读选中的核）
#define RKG_VID_PROBE_UNIT_RGA3  8u     // 单元 8：RGA3 的两个核与各自的 IOMMU（一次探测读选中的核）
#define RKG_VID_PROBE_UNIT_IEP2  9u     // 单元 9：IEP2（去隔行）与它的一组 IOMMU
#define RKG_VID_PROBE_MODE_OFF   0u     // 上电后立即下电，不访问该单元的寄存器
#define RKG_VID_PROBE_MODE_READ  1u     // 上电、读寄存器、下电（只读）
#define RKG_VID_PROBE_MODE_RESET 2u     // 上电、复位、打开与关闭分页、读寄存器、下电（单元 2 的复位是 AV1 复位）
#define RKG_VID_PROBE_REF_UNIT   0u     // 单元号不是 0、1、2、3、4、5、6、7、8 或 9
#define RKG_VID_PROBE_REF_MODE   1u     // 模式不是 0、1 或 2

// 返回 1 = 入口通过（Why 与 Val 清 0）；返回 0 = 拒绝，Why 是 RKG_VID_PROBE_REF_*、Val 是收到的取值。
static __inline uint32_t
RkgVidProbeInOk (const rkgpu_esc_video_probe_in *In, uint32_t *Why, uint32_t *Val)
{
  *Why = 0u;
  *Val = 0u;
  if (In->unit != RKG_VID_PROBE_UNIT_VDEC0 && In->unit != RKG_VID_PROBE_UNIT_VDEC1 &&
      In->unit != RKG_VID_PROBE_UNIT_AV1 && In->unit != RKG_VID_PROBE_UNIT_VENC0 &&
      In->unit != RKG_VID_PROBE_UNIT_VENC1 && In->unit != RKG_VID_PROBE_UNIT_VDPU121 &&
      In->unit != RKG_VID_PROBE_UNIT_JPEGD && In->unit != RKG_VID_PROBE_UNIT_JPEGE &&
      In->unit != RKG_VID_PROBE_UNIT_RGA3 && In->unit != RKG_VID_PROBE_UNIT_IEP2) {
    *Why = RKG_VID_PROBE_REF_UNIT;
    *Val = In->unit;
    return 0u;
  }
  if (In->mode > RKG_VID_PROBE_MODE_RESET) {
    *Why = RKG_VID_PROBE_REF_MODE;
    *Val = In->mode;
    return 0u;
  }
  return 1u;
}

// ---- 模式 1 只读探测的寄存器与读数判定 --------------------------------------------------------------------------------
// vdec0 上电、"能否访问"判定通过之后，探测（Escape VIDEO_PROBE）的模式 1 读下表的 11 个寄存器再下电；只读，
// 不写 vdec0 窗口内的任何寄存器。寄存器表见 docs\video\iommu\rk-iommu\README.md 的"只读探测"一节：产品号在
// function 段偏移 0（窗口基址 0xFDC38000，物理 0xFDC38100），两组 IOMMU 从 0xFDC38700 与 0xFDC38740 起。
// 不读表外的寄存器（INT_RAWSTAT、INT_MASK、link 段与 cache 段），依据同 README 的"只读探测"一节。
#define RKG_VID_PROBE_READ_COUNT 11u     // 产品号 1 个 + 两组 IOMMU 各 5 个
#define RKG_VID_PROBE_READ_HWID  0u      // Val 里的下标：产品号
#define RKG_VID_PROBE_READ_DTE0  1u      // 组 0 的 DTE_ADDR（上电链与下电链的 I 行写它）
#define RKG_VID_PROBE_READ_ST0   2u      // 组 0 的 STATUS
#define RKG_VID_PROBE_READ_DTE1  6u      // 组 1 的 DTE_ADDR
#define RKG_VID_PROBE_READ_ST1   7u      // 组 1 的 STATUS

// 读出顺序与 vdec0 窗口内的偏移：Val[0] 产品号，Val[1..5] 与 Val[6..10] 是两组的 DTE_ADDR、STATUS、
// PAGE_FAULT_ADDR、INT_STATUS、AUTO_GATING（每组内偏移不均匀，逐个列出；Escape 出参的 Mmu[2][5] 按
// 2 组 × 这 5 个的顺序平铺，rk3588gpu_wddm.h）
static const uint16_t RkgVidProbeReadOff[RKG_VID_PROBE_READ_COUNT] = {
  0x100u,                                  // 产品号（function 段偏移 0）
  0x700u, 0x704u, 0x70Cu, 0x720u, 0x724u,  // 组 0 IOMMU
  0x740u, 0x744u, 0x74Cu, 0x760u, 0x764u,  // 组 1 IOMMU
};

// 模式 1 读数的判定（判据是 rk-iommu/README.md"只读探测"一节的：产品号为 0 或 0xFFFFFFFF、任一组 STATUS 为
// 0xFFFFFFFF 时读数无效；其余八个寄存器不判——复位后的期望值没有资料，板上读数取得后记进 power-clock 的
// testing.md 验证记录再定判据）。返回 1 = 有效；返回 0 = Fail 填第一个无效的读数：项（1 产品号、
// 2 组 0 STATUS、3 组 1 STATUS）、Space 恒 RKG_VID_SP_VDEC0、窗口内偏移与读数。
static __inline uint32_t
RkgVidProbeReadsOk (const uint32_t *Val, RKG_VID_CHK *Fail)
{
  static const uint8_t Judged[3] = { RKG_VID_PROBE_READ_HWID, RKG_VID_PROBE_READ_ST0, RKG_VID_PROBE_READ_ST1 };
  uint32_t I;
  uint32_t V;

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_VDEC0;
  Fail->Off = 0u;
  Fail->Val = 0u;
  for (I = 0u; I < 3u; I++) {
    V = Val[Judged[I]];
    if (I == 0u) {
      if (V == 0u || V == 0xFFFFFFFFu) {
        return RkgVidChkFail(Fail, 1u, RKG_VID_SP_VDEC0, RkgVidProbeReadOff[Judged[I]], V);
      }
    } else if (V == 0xFFFFFFFFu) {
      return RkgVidChkFail(Fail, I + 1u, RKG_VID_SP_VDEC0, RkgVidProbeReadOff[Judged[I]], V);
    }
  }
  return 1u;
}

// ---- 快照的读：三个单元同一份读法，各自一张寄存器表 ------------------------------------------------------------------
// 三个单元的快照结构（RKG_VID_SNAP、video_av1_calc.h 的 RKG_VID_AV1_SNAP、video_venc_calc.h 的 RKG_VID_VENC_SNAP）
//   都是"Valid 加若干个 32 位寄存器"、全部字段为 uint32_t。读法是按单元的寄存器表逐项经 Cb->Rd 读进 Regs[1..N]、
//   Regs[0]（Valid）置 1，读的次序就是表的次序，也就是结构的声明次序。PMU 与 CRU 在常开域，任何 IRQL 下读都安全；
//   PMU 或 CRU 没有映射时由调用者判（整块清零、Valid = 0），本函数不判。表与结构的条数由每张表之后的静态断言核对，
//   次序由主机单测核对
typedef struct _RKG_VID_SNAP_REG {
  uint32_t Space;     // RKG_VID_SP_PMU 或 RKG_VID_SP_CRU
  uint32_t Off;       // PMU 或 CRU 内的偏移
} RKG_VID_SNAP_REG;

static __inline void
RkgVidSnapRdTab (const RKG_VID_SEQ_CB *Cb, void *Ctx, const RKG_VID_SNAP_REG *T, uint32_t Count, uint32_t *Regs)
{
  uint32_t I;

  Regs[0] = 1u;
  for (I = 0u; I < Count; I++) {
    Regs[1u + I] = Cb->Rd(Ctx, T[I].Space, T[I].Off);
  }
}

// vdec0 快照的 23 个寄存器，次序同 RKG_VID_SNAP 的字段（PMU 9 个、CRU 选源与分频 5 个、门控 3 个、复位 2 个、GPLL 4 个）
static const RKG_VID_SNAP_REG RkgVidSnapRegs[RKG_VID_SNAP_REGS] = {
  { RKG_VID_SP_PMU, RKG_VID_PMU_REQ },       { RKG_VID_SP_PMU, RKG_VID_PMU_ACK },
  { RKG_VID_SP_PMU, RKG_VID_PMU_IDLE },      { RKG_VID_SP_PMU, RKG_VID_PMU_PWR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_STATUS },    { RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN },     { RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS },
  { RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL89 },     { RKG_VID_SP_CRU, RKG_VID_CRU_SEL90 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL91 },     { RKG_VID_SP_CRU, RKG_VID_CRU_SEL98 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL99 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE40 },    { RKG_VID_SP_CRU, RKG_VID_CRU_GATE44 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE45 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_RST40 },     { RKG_VID_SP_CRU, RKG_VID_CRU_RST44 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0 }, { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON1 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2 }, { RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0 },
};
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_SNAP) == (1u + RKG_VID_SNAP_REGS) * sizeof(uint32_t),
                      "RkgVidSnapRegs lists every register of RKG_VID_SNAP in field order");

// ---- vdec0 的上电表与下电表（执行器在 video_seq_calc.h） ------------------------------------------------------
// 上电表（design.md"上电"，第 2 步 = "选源与分频"表的五行）。第 6、12 步的内存复位子步挂第 4、10 步的记录。
//   读回核对按"判定"列：第 1 步核对写使能覆盖的位全为 1，第 2 步核对写使能内的字段等于目标，第 3 步与第 9 步
//   核对写使能覆盖的位全为 0，第 15 步只核对表上写明的两处（GATE_CON(40) 低 10 位为 0x004、GATE_CON(44) bit0、2 为 0）
static const RKG_VID_SEQ_STEP RkgVidSeqUp[] = {
  /* 1 关闭将要改动的门控：读回这些位全为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE40, 0x03FF03FFu, 0x03FFu, 0x03FFu },
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0xFCAFFCAFu, 0xFCAFu, 0xFCAFu },
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x01BF01BFu, 0x01BFu, 0x01BFu },
  /* 2 写选源与分频（design.md"选源与分频"表）：读回写使能内的字段等于目标 */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL98, 0x07FF0001u, 0x07FFu, 0x0001u },
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL99, 0x007F0001u, 0x007Fu, 0x0001u },
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL89, 0xFFFF0204u, 0xFFFFu, 0x0204u },
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL90, 0x1FFF0041u, 0x1FFFu, 0x0041u },
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL91, 0x003F0001u, 0x003Fu, 0x0001u },
  /* 3 打开 PD_VDPU 切换期间的时钟：读回这些位全为 0 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0xFCAF0000u, 0xFCAFu, 0x0000u },
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x01BF0000u, 0x01BFu, 0x0000u },
  /* 4 记录 PD_VDPU 的内存状态：0x1F8 bit18 为 0（内存仍上电）时执行第 6 步 */
  {  4, RKG_VID_SEQ_REC,   RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_MEMSTATUS, 0u, 0x00040000u, 0u },
  /* 5 PD_VDPU 上电（判定列无） */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, 0x04000000u, 0u, 0u },
  /* 6 PD_VDPU 内存复位：等链上电、延时 20 µs、断内存电再上电，各 10 ms */
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_CHAIN,     0x00040000u, 0x00040000u, 0u },
  {  6, RKG_VID_SEQ_DELAY, RKG_VID_SP_PMU, RKG_VID_REC_VDPU, 0u,                    20u,         0u,          0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_MEMPWR,    0x04000400u, 0u,          0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_MEMSTATUS, 0x00040000u, 0x00040000u, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_MEMPWR,    0x04000000u, 0u,          0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_MEMSTATUS, 0u,          0x00040000u, 0u },
  /* 7 等 PD_VDPU 上电：0x290 bit9 为 1，10 ms */
  {  7, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0x00000200u, 0x00000200u, 0u },
  /* 8 撤销 PD_VDPU 的空闲请求：等 0x118 bit8 为 0，再等 0x120 bit8 为 0，各 10 ms */
  {  8, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, 0x01000000u, 0u, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK,  0u,          0x00000100u, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0u,          0x00000100u, 0u },
  /* 9 打开 PD_RKVDEC0 切换期间的时钟：读回 bit0～6 为 0 */
  {  9, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE40, 0x007F0000u, 0x007Fu, 0x0000u },
  /* 10 记录 PD_RKVDEC0 的内存状态：0x1F8 bit16 为 0 时执行第 12 步 */
  { 10, RKG_VID_SEQ_REC,   RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_MEMSTATUS, 0u, 0x00010000u, 0u },
  /* 11 PD_RKVDEC0 上电（判定列无） */
  { 11, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, 0x01000000u, 0u, 0u },
  /* 12 PD_RKVDEC0 内存复位：同第 6 步，位换成 bit16，0x1A0 写 0x01000100 与 0x01000000 */
  { 12, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_CHAIN,     0x00010000u, 0x00010000u, 0u },
  { 12, RKG_VID_SEQ_DELAY, RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, 0u,                    20u,         0u,          0u },
  { 12, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_MEMPWR,    0x01000100u, 0u,          0u },
  { 12, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_MEMSTATUS, 0x00010000u, 0x00010000u, 0u },
  { 12, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_MEMPWR,    0x01000000u, 0u,          0u },
  { 12, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_MEMSTATUS, 0u,          0x00010000u, 0u },
  /* 13 等 PD_RKVDEC0 上电：0x290 bit7 为 1，10 ms */
  { 13, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0x00000080u, 0x00000080u, 0u },
  /* 14 撤销 PD_RKVDEC0 的空闲请求：等 0x118 bit6 为 0，再等 0x120 bit6 为 0，各 10 ms */
  { 14, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, 0x00400000u, 0u, 0u },
  { 14, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK,  0u,          0x00000040u, 0u },
  { 14, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0u,          0x00000040u, 0u },
  /* 15 关闭切换期间的时钟、打开 vdec0 的设备时钟：读回 GATE_CON(40) 低 10 位为 0x004、GATE_CON(44) bit0、2 为 0 */
  { 15, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0xFCAAFCAAu, 0x0005u, 0x0000u },
  { 15, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x01BF01BFu, 0u,      0u },
  { 15, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE40, 0x03840004u, 0x03FFu, 0x0004u },
};

// 下电表（design.md"下电"）。读回核对只做第 7 步的（"判定"列写"读回"，与上电第 1 步同一含义）；
//   第 2、5 步等不到空闲时不断电（返回失败、保留现场），按"失败与回退"整条下电不再继续
static const RKG_VID_SEQ_STEP RkgVidSeqDown[] = {
  /* 1 打开 PD_RKVDEC0 切换期间的时钟（判定列无） */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE40, 0x007F0000u, 0u, 0u },
  /* 2 请求 PD_RKVDEC0 总线空闲：等 0x118 bit6 为 1，再等 0x120 bit6 为 1，各 10 ms */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, 0x00400040u, 0u, 0u },
  {  2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK, 0x00000040u, 0x00000040u, 0u },
  {  2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0x00000040u, 0x00000040u, 0u },
  /* 3 PD_RKVDEC0 断电：等 0x290 bit7 为 0，10 ms */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, 0x01000100u, 0u, 0u },
  {  3, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0u, 0x00000080u, 0u },
  /* 4 打开 PD_VDPU 切换期间的时钟（判定列无） */
  {  4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0xFCAF0000u, 0u, 0u },
  {  4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x01BF0000u, 0u, 0u },
  /* 5 请求 PD_VDPU 总线空闲：等 0x118 bit8 为 1，再等 0x120 bit8 为 1，各 10 ms */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, 0x01000100u, 0u, 0u },
  {  5, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK, 0x00000100u, 0x00000100u, 0u },
  {  5, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0x00000100u, 0x00000100u, 0u },
  /* 6 PD_VDPU 断电：等 0x290 bit9 为 0，10 ms（上电第 5～8 步失败的回退从这里起） */
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, 0x04000400u, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0u, 0x00000200u, 0u },
  /* 7 关闭全部门控：读回写使能覆盖的位全为 1（上电第 1～3 步失败的回退只执行本步） */
  {  7, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE40, 0x03FF03FFu, 0x03FFu, 0x03FFu },
  {  7, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0xFCAFFCAFu, 0xFCAFu, 0xFCAFu },
  {  7, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x01BF01BFu, 0x01BFu, 0x01BFu },
};

#define RKG_VID_SEQ_UP_COUNT     ((uint32_t)(sizeof(RkgVidSeqUp) / sizeof(RkgVidSeqUp[0])))       // 38 个子步
#define RKG_VID_SEQ_DOWN_COUNT   ((uint32_t)(sizeof(RkgVidSeqDown) / sizeof(RkgVidSeqDown[0])))   // 16 个子步

// 下电表中设计步号不小于 No 的第一个子步的下标（No 一定在 1～7 内；表按步号不减排列）
static __inline uint32_t
RkgVidSeqDownFrom (uint32_t No)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_SEQ_DOWN_COUNT; I++) {
    if (RkgVidSeqDown[I].No >= No) {
      return I;
    }
  }
  return 0u;
}

// 上电（含失败与回退，design.md"失败与回退"表）：先跑上电表；失败时按失败步号取下电表的切片回退——
//   第 1～3 步失败只补下电第 7 步，第 5～8 步失败从下电第 6 步起（先断 PD_VDPU 的电再关门控），
//   第 9～15 步失败执行整条下电。回退也失败时返回 BROKEN，调用者把状态记为"失效"。
//   第 4、10 步是纯读不会失败；调用前提是"能否上电"判定已通过
static __inline uint32_t
RkgVidSeqPowerOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t Beg;

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidSeqUp, RKG_VID_SEQ_UP_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  Beg = (Fail->Step <= 3u) ? RkgVidSeqDownFrom(7u)
      : (Fail->Step <= 8u) ? RkgVidSeqDownFrom(6u)
      : 0u;
  if (RkgVidSeqRun(&RkgVidSeqDown[Beg], RKG_VID_SEQ_DOWN_COUNT - Beg, Cb, Ctx, Rec, Roll)) {
    return RKG_VID_SEQ_FAILED;
  }
  return RKG_VID_SEQ_BROKEN;
}

// 下电："失败与回退"表——下电任一步失败不再继续，状态记为"失效"；返回 FAILED 不会出现
static __inline uint32_t
RkgVidSeqPowerOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidSeqDown, RKG_VID_SEQ_DOWN_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  return RKG_VID_SEQ_BROKEN;
}

// ---- VDPU 公共段与 vdec0 段（原上电表与下电表的拆分，公共段的引用计数用） --------------------------------------------
// PD_VDPU 加两个根时钟是 vdec0、vdec1、AV1（以及以后的单元）的共同父域；它们的子步从原表（RkgVidSeqUp、
//   RkgVidSeqDown）拆出来单独成表：公共段的取与放（video_hw.c 的 RkgVidVdpuGet / RkgVidVdpuPut）执行公共段的两张，
//   vdec0 的链在公共段已有别的使用者时执行 vdec0 段的两张。原表原样保留：vdec0 上电时公共段的引用为 0（首用）与
//   vdec0 下电时它是最后一个使用者都走原表，写序与起点逐笔相同；拆分表只服务"公共段单独上电"与"vdec0 后到、
//   先走"这两条新路径。每张拆分表都是原表的子序列（子步原样搬动，不改写值与次序），主机单测核
//   "原表 = 公共段表 ∪ vdec0 段表"（写值集合与条数相同、各自保持原表里的相对次序）。
// 第 1、2、15 步各有两边的子步（第 1 步关门控、第 2 步写选源与分频、第 15 步关切换时钟），因此两边串接出的写序与
//   原表不同——这正是保留原表的理由。No 沿用原表的设计步号，失败行与日志里的步号在两张表里含义一致。

// 公共段的上电表（原表属于 VDPU 的子步：GATE_CON(44)、(45)、CLKSEL_CON(98)、(99)、PD_VDPU 的上电、内存复位与
//   撤销空闲；20 个子步，步号 1～8、15）
static const RKG_VID_SEQ_STEP RkgVidVdpuSeqUp[] = {
  /* 1 关闭将要改动的门控（VDPU 的两个）：读回这些位全为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0xFCAFFCAFu, 0xFCAFu, 0xFCAFu },
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x01BF01BFu, 0x01BFu, 0x01BFu },
  /* 2 写选源与分频（CLKSEL_CON(98)、(99)）：读回写使能内的字段等于目标 */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL98, 0x07FF0001u, 0x07FFu, 0x0001u },
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL99, 0x007F0001u, 0x007Fu, 0x0001u },
  /* 3 打开 PD_VDPU 切换期间的时钟：读回这些位全为 0 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0xFCAF0000u, 0xFCAFu, 0x0000u },
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x01BF0000u, 0x01BFu, 0x0000u },
  /* 4 记录 PD_VDPU 的内存状态：0x1F8 bit18 为 0（内存仍上电）时执行第 6 步 */
  {  4, RKG_VID_SEQ_REC,   RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_MEMSTATUS, 0u, 0x00040000u, 0u },
  /* 5 PD_VDPU 上电（判定列无） */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, 0x04000000u, 0u, 0u },
  /* 6 PD_VDPU 内存复位：等链上电、延时 20 µs、断内存电再上电，各 10 ms */
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_CHAIN,     0x00040000u, 0x00040000u, 0u },
  {  6, RKG_VID_SEQ_DELAY, RKG_VID_SP_PMU, RKG_VID_REC_VDPU, 0u,                    20u,         0u,          0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_MEMPWR,    0x04000400u, 0u,          0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_MEMSTATUS, 0x00040000u, 0x00040000u, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_MEMPWR,    0x04000000u, 0u,          0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VDPU, RKG_VID_PMU_MEMSTATUS, 0u,          0x00040000u, 0u },
  /* 7 等 PD_VDPU 上电：0x290 bit9 为 1，10 ms */
  {  7, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0x00000200u, 0x00000200u, 0u },
  /* 8 撤销 PD_VDPU 的空闲请求：等 0x118 bit8 为 0，再等 0x120 bit8 为 0，各 10 ms */
  {  8, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, 0x01000000u, 0u, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK,  0u,          0x00000100u, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0u,          0x00000100u, 0u },
  /* 15 关闭切换期间的时钟：两个根时钟保持打开（读回 GATE_CON(44) bit0、2 为 0） */
  { 15, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0xFCAAFCAAu, 0x0005u, 0x0000u },
  { 15, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x01BF01BFu, 0u,      0u },
};

// 公共段的下电表（原表属于 VDPU 的子步：9 个子步，步号 4～7。第 7 步只有 VDPU 的两个门控写，GATE_CON(40) 属于
//   vdec0 段）
static const RKG_VID_SEQ_STEP RkgVidVdpuSeqDown[] = {
  /* 4 打开 PD_VDPU 切换期间的时钟（判定列无） */
  { 4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0xFCAF0000u, 0u, 0u },
  { 4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x01BF0000u, 0u, 0u },
  /* 5 请求 PD_VDPU 总线空闲：等 0x118 bit8 为 1，再等 0x120 bit8 为 1，各 10 ms */
  { 5, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, 0x01000100u, 0u, 0u },
  { 5, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK, 0x00000100u, 0x00000100u, 0u },
  { 5, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0x00000100u, 0x00000100u, 0u },
  /* 6 PD_VDPU 断电：等 0x290 bit9 为 0，10 ms */
  { 6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, 0x04000400u, 0u, 0u },
  { 6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0u, 0x00000200u, 0u },
  /* 7 关闭 VDPU 的门控：读回写使能覆盖的位全为 1 */
  { 7, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0xFCAFFCAFu, 0xFCAFu, 0xFCAFu },
  { 7, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x01BF01BFu, 0x01BFu, 0x01BFu },
};

#define RKG_VID_VDPU_SEQ_UP_COUNT   ((uint32_t)(sizeof(RkgVidVdpuSeqUp) / sizeof(RkgVidVdpuSeqUp[0])))     // 20 个子步
#define RKG_VID_VDPU_SEQ_DOWN_COUNT ((uint32_t)(sizeof(RkgVidVdpuSeqDown) / sizeof(RkgVidVdpuSeqDown[0]))) // 9 个子步

// vdec0 段的上电表（原表属于 vdec0 的子步：GATE_CON(40)、CLKSEL_CON(89)～(91)、PD_RKVDEC0；18 个子步，
//   步号 1、2、9～15）
static const RKG_VID_SEQ_STEP RkgVidVdec0SegUp[] = {
  /* 1 关闭将要改动的门控：读回这些位全为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE40, 0x03FF03FFu, 0x03FFu, 0x03FFu },
  /* 2 写选源与分频（CLKSEL_CON(89)～(91)）：读回写使能内的字段等于目标 */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL89, 0xFFFF0204u, 0xFFFFu, 0x0204u },
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL90, 0x1FFF0041u, 0x1FFFu, 0x0041u },
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL91, 0x003F0001u, 0x003Fu, 0x0001u },
  /* 9 打开 PD_RKVDEC0 切换期间的时钟：读回 bit0～6 为 0 */
  {  9, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE40, 0x007F0000u, 0x007Fu, 0x0000u },
  /* 10 记录 PD_RKVDEC0 的内存状态：0x1F8 bit16 为 0 时执行第 12 步 */
  { 10, RKG_VID_SEQ_REC,   RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_MEMSTATUS, 0u, 0x00010000u, 0u },
  /* 11 PD_RKVDEC0 上电（判定列无） */
  { 11, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, 0x01000000u, 0u, 0u },
  /* 12 PD_RKVDEC0 内存复位：同公共段的第 6 步，位换成 bit16，0x1A0 写 0x01000100 与 0x01000000 */
  { 12, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_CHAIN,     0x00010000u, 0x00010000u, 0u },
  { 12, RKG_VID_SEQ_DELAY, RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, 0u,                    20u,         0u,          0u },
  { 12, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_MEMPWR,    0x01000100u, 0u,          0u },
  { 12, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_MEMSTATUS, 0x00010000u, 0x00010000u, 0u },
  { 12, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_MEMPWR,    0x01000000u, 0u,          0u },
  { 12, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_RKVDEC0, RKG_VID_PMU_MEMSTATUS, 0u,          0x00010000u, 0u },
  /* 13 等 PD_RKVDEC0 上电：0x290 bit7 为 1，10 ms */
  { 13, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0x00000080u, 0x00000080u, 0u },
  /* 14 撤销 PD_RKVDEC0 的空闲请求：等 0x118 bit6 为 0，再等 0x120 bit6 为 0，各 10 ms */
  { 14, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, 0x00400000u, 0u, 0u },
  { 14, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK,  0u,          0x00000040u, 0u },
  { 14, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0u,          0x00000040u, 0u },
  /* 15 打开 vdec0 的设备时钟：读回 GATE_CON(40) 低 10 位为 0x004 */
  { 15, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE40, 0x03840004u, 0x03FFu, 0x0004u },
};

// vdec0 段的下电表（按子步排列：7 个子步，步号 1～3、7。第 7 步只有 GATE_CON(40) 的写）
static const RKG_VID_SEQ_STEP RkgVidVdec0SegDown[] = {
  /* 1 打开 PD_RKVDEC0 切换期间的时钟（判定列无） */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE40, 0x007F0000u, 0u, 0u },
  /* 2 请求 PD_RKVDEC0 总线空闲：等 0x118 bit6 为 1，再等 0x120 bit6 为 1，各 10 ms */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, 0x00400040u, 0u, 0u },
  { 2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK, 0x00000040u, 0x00000040u, 0u },
  { 2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0x00000040u, 0x00000040u, 0u },
  /* 3 PD_RKVDEC0 断电：等 0x290 bit7 为 0，10 ms */
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, 0x01000100u, 0u, 0u },
  { 3, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0u, 0x00000080u, 0u },
  /* 7 关闭 vdec0 的门控：读回写使能覆盖的位全为 1 */
  { 7, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE40, 0x03FF03FFu, 0x03FFu, 0x03FFu },
};

#define RKG_VID_VDEC0_SEG_UP_COUNT   ((uint32_t)(sizeof(RkgVidVdec0SegUp) / sizeof(RkgVidVdec0SegUp[0])))     // 18 个子步
#define RKG_VID_VDEC0_SEG_DOWN_COUNT ((uint32_t)(sizeof(RkgVidVdec0SegDown) / sizeof(RkgVidVdec0SegDown[0]))) // 7 个子步

// 拆分表的下电表中设计步号不小于 No 的第一个子步的下标（与 RkgVidSeqDownFrom 同一写法；No 在各表的步号内，
//   表按步号不减排列）
static __inline uint32_t
RkgVidVdpuSeqDownFrom (uint32_t No)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_VDPU_SEQ_DOWN_COUNT; I++) {
    if (RkgVidVdpuSeqDown[I].No >= No) {
      return I;
    }
  }
  return 0u;
}

static __inline uint32_t
RkgVidVdec0SegDownFrom (uint32_t No)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_VDEC0_SEG_DOWN_COUNT; I++) {
    if (RkgVidVdec0SegDown[I].No >= No) {
      return I;
    }
  }
  return 0u;
}

// 公共段的上电（含失败与回退）：回退规则与原表同一张"失败与回退"表按 VDPU 的子步收窄——第 1～3 步失败只补下电
//   第 7 步的两个门控写，第 5～8 步失败从下电第 6 步起（先断 PD_VDPU 的电再关它的门控），第 15 步失败执行整条
//   公共段下电（从下电第 4 步起）。回退也失败时返回 BROKEN。第 4 步是纯读不会失败；调用前提是"能否上电"判定已通过
static __inline uint32_t
RkgVidVdpuSeqPowerOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t Beg;

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidVdpuSeqUp, RKG_VID_VDPU_SEQ_UP_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  Beg = (Fail->Step <= 3u) ? RkgVidVdpuSeqDownFrom(7u)
      : (Fail->Step <= 8u) ? RkgVidVdpuSeqDownFrom(6u)
      : RkgVidVdpuSeqDownFrom(4u);
  if (RkgVidSeqRun(&RkgVidVdpuSeqDown[Beg], RKG_VID_VDPU_SEQ_DOWN_COUNT - Beg, Cb, Ctx, Rec, Roll)) {
    return RKG_VID_SEQ_FAILED;
  }
  return RKG_VID_SEQ_BROKEN;
}

// 公共段的下电：下电任一步失败不再继续，状态记为"失效"；返回 FAILED 不会出现
static __inline uint32_t
RkgVidVdpuSeqPowerOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidVdpuSeqDown, RKG_VID_VDPU_SEQ_DOWN_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  return RKG_VID_SEQ_BROKEN;
}

// vdec0 段的上电（含失败与回退）：第 1、2 步失败只补下电第 7 步的 GATE_CON(40) 写，第 9 步起失败执行整条 vdec0 段
//   下电（从下电第 1 步起；第 3～8 步不属于本表，落到这一分支按同一规则整条回退）
static __inline uint32_t
RkgVidVdec0SegPowerOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t Beg;

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidVdec0SegUp, RKG_VID_VDEC0_SEG_UP_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  Beg = (Fail->Step <= 2u) ? RkgVidVdec0SegDownFrom(7u) : RkgVidVdec0SegDownFrom(1u);
  if (RkgVidSeqRun(&RkgVidVdec0SegDown[Beg], RKG_VID_VDEC0_SEG_DOWN_COUNT - Beg, Cb, Ctx, Rec, Roll)) {
    return RKG_VID_SEQ_FAILED;
  }
  return RKG_VID_SEQ_BROKEN;
}

// vdec0 段的下电：下电任一步失败不再继续，状态记为"失效"；返回 FAILED 不会出现
static __inline uint32_t
RkgVidVdec0SegPowerOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidVdec0SegDown, RKG_VID_VDEC0_SEG_DOWN_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  return RKG_VID_SEQ_BROKEN;
}

// 公共段引用计数的一步换算（纯函数，video_hw.c 的 RkgVidVdpuGet / RkgVidVdpuPut 与主机单测用同一份）。掩码按单元号
//   置位：取引用时置本单元的位，掩码由 0 变非 0 时要执行公共段上电（PowerUp = 1）；放引用时清位，变 0 时要执行
//   公共段下电（PowerDown = 1）。同一单元重复取放掩码不变、不产生写
static __inline uint32_t
RkgVidVdpuGetPlan (uint32_t Refs, uint32_t Unit, uint32_t *PowerUp)
{
  *PowerUp = (Refs == 0u) ? 1u : 0u;
  return Refs | (1u << (Unit & 31u));
}

static __inline uint32_t
RkgVidVdpuPutPlan (uint32_t Refs, uint32_t Unit, uint32_t *PowerDown)
{
  uint32_t New = Refs & ~(1u << (Unit & 31u));

  *PowerDown = (New == 0u && Refs != 0u) ? 1u : 0u;
  return New;
}

// 写前通知的序列名（RkgVidSeqStepName 按它取）：vdec0 描述引用这一张——原下电表与 vdec0 段的下电表在上电这一趟
//   里都改称 rollback；其余步骤表（上电、复位、两组分页、屏蔽）用上下文的序列名
static const RKG_VID_SEQ_NAME RkgVidVdec0SeqNames[] = {
  { RkgVidSeqDown,      RKG_VID_SEQ_DOWN_COUNT,       NULL, "rollback" },
  { RkgVidVdec0SegDown, RKG_VID_VDEC0_SEG_DOWN_COUNT, NULL, "rollback" },
};
#define RKG_VID_VDEC0_SEQ_NAMES ((uint32_t)(sizeof(RkgVidVdec0SeqNames) / sizeof(RkgVidVdec0SeqNames[0])))

// 公共段取与放的写前通知序列名（video_hw.c 的 RkgVidVdpuGet 用上下文的 AltNames 指到这一张；公共段下电表在取引用
//   的上电这一趟里改称 vdpu-rollback）。单元描述的 Names 不含公共段的表：公共段由哪个单元取就按那个单元的上下文
//   执行，本表经 AltNames 覆盖它
static const RKG_VID_SEQ_NAME RkgVidVdpuSeqNames[] = {
  { RkgVidVdpuSeqDown, RKG_VID_VDPU_SEQ_DOWN_COUNT, NULL, "vdpu-rollback" },
};
#define RKG_VID_VDPU_SEQ_NAMES ((uint32_t)(sizeof(RkgVidVdpuSeqNames) / sizeof(RkgVidVdpuSeqNames[0])))

// ---- 低速段的引用计数（aclk_vdpu_low_root 与 aclk_vdpu_low_pre） --------------------------------------------------------
// 这两个门控（GATE_CON(44) bit1、bit5）是 VDPU121、IEP2 与四个 JPEG 编码核的共同父时钟：谁先下电谁就会关掉别人的
//   父时钟，访问即挂总线。因此它们不归任何一个单元的上电表与下电表，改由本段按单元位掩码计数：
//   接口 RkgVidVdpuLowGet(Dev, Unit) / RkgVidVdpuLowPut(Dev, Unit) 在 video_hw.c，与公共段同一形状——按电源单元号
//   （RKG_VID_UNIT_*）的位掩码，掩码字段放 GPU_VIDEO（公共段掩码旁边），只在持 CtlLock 的 PASSIVE 路径上改；
//   掩码由 0 变非 0 时执行上电表，由非 0 变 0 时执行下电表。调用者先取公共段、再取本段（取本段的写要求公共段已上电、
//   CLKSEL_CON(98)[8:7] 已选 400M 源，即"能否上电"核的内容），放的次序相反。
// 上电表只写一笔开、不先关后开：掩码为 0 时这两位必然是关的——公共段的上电表第 15 步关掉它们，上一次放本段也关掉
//   它们，多一笔关没有用；VDPU121 自己的 bit8、9 仍先关后开。
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1680-1682、:2431]
#define RKG_VID_VDPU_LOW_BIT(Unit)   (1u << (Unit))     // 掩码里一个单元的位

static const RKG_VID_SEQ_STEP RkgVidVdpuLowSeqUp[] = {
  /* 1 打开两个低速段门控：写使能 0x0022、数据 0；读回这两位为 0 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0x00220000u, 0x0022u, 0x0000u },
};

static const RKG_VID_SEQ_STEP RkgVidVdpuLowSeqDown[] = {
  /* 1 关闭两个低速段门控：写使能 0x0022、数据 0x0022；读回这两位为 1 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, 0x00220022u, 0x0022u, 0x0022u },
};

#define RKG_VID_VDPU_LOW_SEQ_UP_COUNT   ((uint32_t)(sizeof(RkgVidVdpuLowSeqUp) / sizeof(RkgVidVdpuLowSeqUp[0])))
#define RKG_VID_VDPU_LOW_SEQ_DOWN_COUNT ((uint32_t)(sizeof(RkgVidVdpuLowSeqDown) / sizeof(RkgVidVdpuLowSeqDown[0])))

// 取放的一步换算（纯函数，video_hw.c 的 RkgVidVdpuLowGet / RkgVidVdpuLowPut 与主机单测用同一份）。返回要执行哪张表：
//   RKG_VID_VDPU_LOW_UP   掩码由 0 变非 0，执行上电表
//   RKG_VID_VDPU_LOW_DOWN 掩码由非 0 变 0，执行下电表
//   RKG_VID_VDPU_LOW_NONE 同一单元重复取、放一个没有持有的单元、掩码里还有别的单元：都不写
// NewMask 总是填置位或清位之后的新掩码；UnitBit 是 RKG_VID_VDPU_LOW_BIT(单元号) 的一位
#define RKG_VID_VDPU_LOW_NONE   0u
#define RKG_VID_VDPU_LOW_UP     1u
#define RKG_VID_VDPU_LOW_DOWN   2u

static __inline uint32_t
RkgVidVdpuLowStep (uint32_t Mask, uint32_t UnitBit, uint32_t Get, uint32_t *NewMask)
{
  uint32_t New;

  if (Get != 0u) {
    New = Mask | UnitBit;
    *NewMask = New;
    return (Mask == 0u && New != 0u) ? RKG_VID_VDPU_LOW_UP : RKG_VID_VDPU_LOW_NONE;
  }
  New = Mask & ~UnitBit;
  *NewMask = New;
  return (Mask != 0u && New == 0u) ? RKG_VID_VDPU_LOW_DOWN : RKG_VID_VDPU_LOW_NONE;
}

// 一次取或放的结果：Action 是要不要执行表（RKG_VID_VDPU_LOW_*），Mask 是成功之后要写回 GPU_VIDEO 的新掩码
//   （表失败时保持调用者传入的原值），Seq 是表失败的步骤。取与放的入口（video_hw.c 的 RkgVidVdpuLowGet /
//   RkgVidVdpuLowPut）与主机单测用同一份
typedef struct _RKG_VID_VDPU_LOW_RUN {
  uint32_t         Action;
  uint32_t         Mask;
  RKG_VID_SEQ_FAIL Seq;
} RKG_VID_VDPU_LOW_RUN;

// 执行一步取或放：按掩码与单元位算出动作，动作是执行表时经执行器跑对应的表。返回 1 = 完成（含不执行表的两种），
//   0 = 表失败。Ctx 的序列名由调用者用 AltNames 指到 RkgVidVdpuLowSeqNames
static __inline uint32_t
RkgVidVdpuLowRun (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Mask, uint32_t UnitBit, uint32_t Get,
                  RKG_VID_VDPU_LOW_RUN *Run)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t New;

  Run->Action = RkgVidVdpuLowStep(Mask, UnitBit, Get, &New);
  Run->Mask = Mask;                              // 表失败时掩码不变
  if (Run->Action == RKG_VID_VDPU_LOW_NONE) {
    Run->Mask = New;
    return 1u;
  }
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (Run->Action == RKG_VID_VDPU_LOW_UP) {
    if (RkgVidSeqRun(RkgVidVdpuLowSeqUp, RKG_VID_VDPU_LOW_SEQ_UP_COUNT, Cb, Ctx, Rec, &Run->Seq) == 0u) {
      return 0u;
    }
  } else {
    if (RkgVidSeqRun(RkgVidVdpuLowSeqDown, RKG_VID_VDPU_LOW_SEQ_DOWN_COUNT, Cb, Ctx, Rec, &Run->Seq) == 0u) {
      return 0u;
    }
  }
  Run->Mask = New;
  return 1u;
}

// 写前通知的序列名（video_hw.c 的取与放按各自的表经上下文的 AltNames 指到这一张）：取时执行上电表、放时执行下电表，
//   两张表各有名字，日志里能分出是取还是放
#define RKG_VID_VDPU_LOW_SEQ_GET   "vdpu-low-get"
#define RKG_VID_VDPU_LOW_SEQ_PUT   "vdpu-low-put"

static const RKG_VID_SEQ_NAME RkgVidVdpuLowSeqNames[] = {
  { RkgVidVdpuLowSeqUp,   RKG_VID_VDPU_LOW_SEQ_UP_COUNT,   RKG_VID_VDPU_LOW_SEQ_GET, NULL },
  { RkgVidVdpuLowSeqDown, RKG_VID_VDPU_LOW_SEQ_DOWN_COUNT, RKG_VID_VDPU_LOW_SEQ_PUT, NULL },
};
#define RKG_VID_VDPU_LOW_SEQ_NAMES ((uint32_t)(sizeof(RkgVidVdpuLowSeqNames) / sizeof(RkgVidVdpuLowSeqNames[0])))

// ---- 复位：软复位、经复位线的硬复位与复位之后重新打开分页 ------------------------------------------------------------
// 步骤表按 docs\video\platform\reset\design.md 逐值生成，是纯代码：寄存器经 RKG_VID_SEQ_CB 的四个回调访问，主机单测
//   用模拟寄存器运行同一份代码，video_hw.c 的复位入口提供 MMIO 回调。软复位只写 vdec0 窗口的两处，
//   不动 IOMMU 的分页；硬复位整字直写 CRU 的 SOFTRST_CON(40)，拉住与撤销之间延时 5 µs，不发 PMU 的空闲请求，
//   不复位 BIU 的两位（bit5、bit6）与 CCU 的 bit2；硬复位之后按 IOMMU 的"打开分页"表重新打开两组分页。
// 调用前提是 design.md"复位之前的条件"三条都成立：上电序列已执行、重读快照后"能否访问"判定通过、窗口已映射。

// vdec0 窗口内的复位寄存器与其位（platform.md 的"软复位的寄存器"表）。function 段从窗口基址 0xFDC38000 的 0x100
//   起，段内 0x2C 与 0x380 就是窗口的 0x12C 与 0x480
#define RKG_VID_VDEC0_SOFT     0x12Cu          // function 段 0x2C：写 bit20 启动软复位
#define RKG_VID_VDEC0_RSTS     0x480u          // function 段 0x380：bit9 软复位就绪，bit0、1 中断与中断原状态
#define RKG_VID_VDEC0_SOFT_EN  0x00100000u     // 0x2C 的 bit20（RKVDEC_SOFTREST_EN）
#define RKG_VID_VDEC0_SOFT_RDY 0x00000200u     // 0x380 的 bit9（RKVDEC_SOFT_RESET_READY）

// SOFTRST_CON(40) 的五根复位线：bit3 H_RKVDEC0、bit4 A_RKVDEC0、bit7 RKVDEC0_CA、bit8 RKVDEC0_HEVC_CA、
//   bit9 RKVDEC0_CORE，即设备树的 video_h、video_a、video_cabac、video_hevc_cabac、video_core。高 16 位是逐位
//   写使能：拉住时写"写使能 | 复位位"，撤销时只写写使能。bit2（A_RKVDEC_CCU）与 BIU 的 bit5、bit6 不写。
//   依据：ext-src\linux-mainline-video\drivers\clk\rockchip\softrst.c 的写协议与 rst-rk3588.c 的位定义
#define RKG_VID_CRU_RST40_LINES  0x0398u       // 五根复位线在位图里的位置
#define RKG_VID_CRU_RST40_HOLD   0x03980398u   // 拉住五根：写使能 0x0398、数据 0x0398
#define RKG_VID_CRU_RST40_REL    0x03980000u   // 撤销五根：只写写使能，数据为 0

// 软复位的步骤表（design.md"软复位的步骤表"，5 步）。第 4 步等不到 bit9 时按失败返回，不执行第 5 步
#define RKG_VID_SEQ_SOFT_RST_STEPS  5u

static const RKG_VID_SEQ_STEP RkgVidSeqSoftRst[RKG_VID_SEQ_SOFT_RST_STEPS] = {
  /* 1 先清掉上一次留下的中断与就绪位，不读回 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDEC0, 0u, RKG_VID_VDEC0_RSTS, 0x00000000u, 0u, 0u, 0u },
  /* 2 启动软复位：bit20 整字直写 */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDEC0, 0u, RKG_VID_VDEC0_SOFT, RKG_VID_VDEC0_SOFT_EN, 0u, 0u, 0u },
  /* 3 延时 5 µs */
  { 3, RKG_VID_SEQ_DELAY, RKG_VID_SP_VDEC0, 0u, 0u, 5u, 0u, 0u, 0u },
  /* 4 等软复位就绪：0x380 的 bit9，超时 10 ms */
  { 4, RKG_VID_SEQ_POLL, RKG_VID_SP_VDEC0, 0u, RKG_VID_VDEC0_RSTS, RKG_VID_VDEC0_SOFT_RDY, RKG_VID_VDEC0_SOFT_RDY,
    0u, 0u },
  /* 5 清就绪位与中断，不读回 */
  { 5, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDEC0, 0u, RKG_VID_VDEC0_RSTS, 0x00000000u, 0u, 0u, 0u },
};

// 硬复位的步骤表（design.md"硬复位的步骤表"，4 步）。第 2、4 步整字直写 CRU 的 SOFTRST_CON(40) 并读回核对写使能
//   覆盖的五位；第 3 步的 5 µs 是拉住与撤销之间的延时
#define RKG_VID_SEQ_HARD_RST_STEPS  4u

static const RKG_VID_SEQ_STEP RkgVidSeqHardRst[RKG_VID_SEQ_HARD_RST_STEPS] = {
  /* 1 清中断与状态位（vdec0 窗口） */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDEC0, 0u, RKG_VID_VDEC0_RSTS, 0x00000000u, 0u, 0u, 0u },
  /* 2 拉住五根复位线，读回这五位为 1 */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST40, RKG_VID_CRU_RST40_HOLD, RKG_VID_CRU_RST40_LINES,
    RKG_VID_CRU_RST40_LINES, 0u },
  /* 3 延时 5 µs */
  { 3, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 5u, 0u, 0u, 0u },
  /* 4 撤销五根复位线（只写写使能），读回这五位为 0 */
  { 4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST40, RKG_VID_CRU_RST40_REL, RKG_VID_CRU_RST40_LINES,
    0u, 0u },
};

// 硬复位之后、打开分页之前：读一次 0x380 确认解码核已退出复位。读出 0xFFFFFFFF 表示读写通路不通（端口没有应答，
//   单元仍在复位或没有时钟），按失败处理，不打开分页
#define RKG_VID_SEQ_RST_GUARD_STEPS  1u

static const RKG_VID_SEQ_STEP RkgVidSeqRstGuard[RKG_VID_SEQ_RST_GUARD_STEPS] = {
  { 1, RKG_VID_SEQ_RDNEQ, RKG_VID_SP_VDEC0, 0u, RKG_VID_VDEC0_RSTS, 0xFFFFFFFFu, 0u, 0xFFFFFFFFu, 0u },
};

// 打开两组分页之后读两组 STATUS 的 bit0：为 1 即分页已打开（组 0 的 0x704、组 1 的 0x744）
#define RKG_VID_SEQ_ON_CHECK_STEPS   2u

static const RKG_VID_SEQ_STEP RkgVidSeqMmuOnCheck[RKG_VID_SEQ_ON_CHECK_STEPS] = {
  { 3, RKG_VID_SEQ_POLL, RKG_VID_SP_VDEC0, 0u, 0x704u, RKG_VID_MMU_ST_PAGING, RKG_VID_MMU_ST_PAGING, 0u, 0u },
  { 3, RKG_VID_SEQ_POLL, RKG_VID_SP_VDEC0, 0u, 0x744u, RKG_VID_MMU_ST_PAGING, RKG_VID_MMU_ST_PAGING, 0u, 0u },
};

// 软复位（design.md"软复位的步骤表"）：返回 1 = 完成；返回 0 = 停在失败步，Fail 填步号、窗口内偏移、期望的位与
//   最后读数。软复位之后不重新打开分页：IOMMU 的寄存器不在软复位写的两个偏移内
static __inline uint32_t
RkgVidSeqSoftReset (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  return RkgVidSeqRun(RkgVidSeqSoftRst, RKG_VID_SEQ_SOFT_RST_STEPS, Cb, Ctx, Rec, Fail);
}

// 硬复位与随后重新打开分页的结果：失败发生在哪一段、那一段失败在哪一个子步、打开分页的结果
typedef struct _RKG_VID_SEQ_RST {
  uint32_t Stage;          // 失败的一段：1 硬复位的步骤表、2 退出复位的确认、3 打开分页、4 打开之后的确认；
                           //   返回 RKG_VID_MMU_OK 时为 0
  RKG_VID_SEQ_FAIL Seq;    // 第 1、2、4 段失败停在哪个子步；第 3 段的子步见 Mmu.Seq
  RKG_VID_MMU_RUN Mmu;     // 第 3 段的结果（失败的一组与回退的一组）；第 4 段失败时是关闭两组的结果
} RKG_VID_SEQ_RST;

// 硬复位与随后重新打开分页（design.md"硬复位的步骤表""复位之后重新打开分页"两节）。返回 RkgVidMmuOnRun 的同一套
//   结果码：RKG_VID_MMU_OK 两组分页都已打开；FAILED 一组都没有打开（复位步骤表、退出复位的确认或组 0 自己失败）；
//   ROLLED 打开失败时已打开的一组已关掉，或打开之后的确认失败而两组都关掉了；BROKEN 关闭也失败，视频状态记为
//   "失效"。复位线拉住过而复位失败时，先按第 4 步的写值撤销一次再返回（design.md"失败处理"表）
static __inline uint32_t
RkgVidSeqResetHard (const RKG_VID_SEQ_CB *Cb, void *Ctx, uint32_t Dte, RKG_VID_SEQ_RST *Run)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t Res;

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  Run->Stage = 1u;
  Run->Mmu.Group = 0u;
  Run->Mmu.RollGroup = 0u;
  if (RkgVidSeqRun(RkgVidSeqHardRst, RKG_VID_SEQ_HARD_RST_STEPS, Cb, Ctx, Rec, &Run->Seq) == 0u) {
    if (Run->Seq.Step >= 2u) {                   // 第 2 步之后复位线可能还拉着：先撤销，不留单元在复位保持
      Cb->Wr(Ctx, RKG_VID_SP_CRU, RKG_VID_CRU_RST40, RKG_VID_CRU_RST40_REL);
    }
    return RKG_VID_MMU_FAILED;
  }
  Run->Stage = 2u;
  if (RkgVidSeqRun(RkgVidSeqRstGuard, RKG_VID_SEQ_RST_GUARD_STEPS, Cb, Ctx, Rec, &Run->Seq) == 0u) {
    return RKG_VID_MMU_FAILED;
  }
  Run->Stage = 3u;
  Res = RkgVidMmuOnRun(Cb, Ctx, Dte, &Run->Mmu);
  if (Res != RKG_VID_MMU_OK) {
    return Res;
  }
  Run->Stage = 4u;
  if (RkgVidSeqRun(RkgVidSeqMmuOnCheck, RKG_VID_SEQ_ON_CHECK_STEPS, Cb, Ctx, Rec, &Run->Seq) != 0u) {
    Run->Stage = 0u;
    return RKG_VID_MMU_OK;
  }
  return (RkgVidMmuOffRun(Cb, Ctx, &Run->Mmu) == RKG_VID_MMU_OK) ? RKG_VID_MMU_ROLLED : RKG_VID_MMU_BROKEN;
}

#include "video_life_calc.h"  // 生命周期接线与中断分派
#include "video_job_calc.h"   // 作业执行与完成、vdec0 的作业描述
#include "video_shad_calc.h"  // 影子页表、清项之后按 IOVA 清 TLB
#include "video_rst_calc.h"   // 超时、复位与页错误，引擎号，两引擎节点的复位与清队列
#include "video_valid_calc.h" // 作业校验
#include "video_node_calc.h"  // 节点与上下文

// ---- 每个视频单元的上电结论（RkgVidCalcUnitLine） --------------------------------------------------------------------
// 按需上电之后，每个单元的上电结论写成一行，判据读这一行与 Escape 0xE11（gpudiag video units），不解析整份日志去
//   推断。格式（docs/video/platform/power-clock/design.md 的"结论行"）：
//     就绪：  video unit <n>: ready in <ms> ms (<要点>)
//     未就绪：video unit <n>: not ready: <步骤> <原因> (<读数>)
//   对象名是 "video unit"，编号是单元号（RKG_VID_UNIT_*，与探测的单元号一致）；要点写单元名、上电链完成的次数与产品号，
//   步骤写停在哪一段，读数写开关的换算结果、单元状态与上下电次数。组装是纯函数：输入全部是已经读到的字段，不判硬件。
#define RKG_VID_UNIT_LINE_CHARS    192u
#define RKG_VID_UNIT_REASON_CHARS  48u

// 未就绪停在的步骤（结论行、gpudiag video units 与 Escape 0xE11 的 Step 字段共用）
#define RKG_VID_UNIT_STEP_NONE     0u   // 没有结论
#define RKG_VID_UNIT_STEP_SWITCH   1u   // 单元开关读到的取值不允许上电
#define RKG_VID_UNIT_STEP_HWSCH    2u   // 保留常量（协议 ABI 兼容）：原用于硬件调度互斥，混合调度开放后各上电链不再产生此步
#define RKG_VID_UNIT_STEP_PREREQ   3u   // 前置条件（窗口没有映射、视频中断路数不足）
#define RKG_VID_UNIT_STEP_CHAIN    4u   // 上电链停在上电表、复位或打开分页的某一步
#define RKG_VID_UNIT_STEP_STATE    5u   // 单元在前面已经标为失效，本次没有执行

// 单元表下标（RKG_VID_UNIT_*）→ 硬件块名（结论行、gpudiag video units 与日志共用的写法）。两个解码核与两个编码核
//   各带核号后缀，四个 VEPU121 核与 RGA3 两核同样。表外的下标回 "?"。名字不长于 11 字节（Escape 出参的 name[24]）
static __inline const char *
RkgVidCalcUnitName (uint32_t Unit)
{
  switch (Unit) {
  case 0u:  return "VDPU381";
  case 1u:  return "VDPU981";
  case 2u:  return "VEPU580";
  case 3u:  return "VDPU381-1";
  case 4u:  return "VEPU580-1";
  case 5u:  return "VDPU121";
  case 6u:  return "RKJPEGD";
  case 7u:  return "VEPU121-0";
  case 8u:  return "VEPU121-1";
  case 9u:  return "VEPU121-2";
  case 10u: return "VEPU121-3";
  case 11u: return "RGA3-0";
  case 12u: return "RGA3-1";
  case 13u: return "IEP2";
  default:  return "?";
  }
}

static __inline const char *
RkgVidCalcUnitStepName (uint32_t Step)
{
  switch (Step) {
  case RKG_VID_UNIT_STEP_NONE:   return "none";
  case RKG_VID_UNIT_STEP_SWITCH: return "switch";
  case RKG_VID_UNIT_STEP_HWSCH:  return "hardware scheduling";
  case RKG_VID_UNIT_STEP_PREREQ: return "prerequisite";
  case RKG_VID_UNIT_STEP_CHAIN:  return "power-on chain";
  case RKG_VID_UNIT_STEP_STATE:  return "state";
  default:                       return "unknown";
  }
}

// 十进制无符号数追加（结论行里只有毫秒与计数两类数字，不需要前导零与对齐）
static __inline void
RkgVidCalcStrAppendU (char *Out, uint32_t Cap, uint32_t *Len, uint32_t Value)
{
  char     Digits[11];
  uint32_t N = 0u;

  do {
    Digits[N++] = (char)('0' + (Value % 10u));
    Value /= 10u;
  } while (Value != 0u && N < (uint32_t)sizeof(Digits));
  while (N != 0u) {
    N--;
    if (*Len + 1u < Cap) {
      Out[*Len] = Digits[N];
      (*Len)++;
    }
  }
  if (Cap != 0u) {
    Out[(*Len < Cap) ? *Len : (Cap - 1u)] = '\0';
  }
}

static __inline void
RkgVidCalcStrAppend (char *Out, uint32_t Cap, uint32_t *Len, const char *Text)
{
  if (Text == NULL) {
    return;
  }
  while (*Text != '\0') {
    if (*Len + 1u < Cap) {
      Out[*Len] = *Text;
      (*Len)++;
    }
    Text++;
  }
  if (Cap != 0u) {
    Out[(*Len < Cap) ? *Len : (Cap - 1u)] = '\0';
  }
}

// 四个十六进制小写位（产品号与读数）
static __inline void
RkgVidCalcStrAppendHex (char *Out, uint32_t Cap, uint32_t *Len, uint32_t Value)
{
  static const char Hex[16] = { '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f' };
  uint32_t         Shift;
  char             One[2];

  One[1] = '\0';
  RkgVidCalcStrAppend(Out, Cap, Len, "0x");
  for (Shift = 0u; Shift < 8u; Shift++) {
    One[0] = Hex[(Value >> ((7u - Shift) * 4u)) & 15u];
    RkgVidCalcStrAppend(Out, Cap, Len, One);
  }
}

// 结论行：按已经读到的事实组装一行，返回写出的字符数（不含 NUL）。Out 为空或 OutChars 为 0 时只返回 0；缓冲不够时截断
//   并仍以 NUL 结尾。Ready 为 1 时写"就绪"那一支（ElapsedMs 是用时、Hwid 是上电链读到的产品号），否则写"未就绪"
//   那一支（Step、Reason、ChainStep 与读数）。Enable、State、UpCount、DownCount 是读数，两支都写。
static __inline uint32_t
RkgVidCalcUnitLine (uint32_t Unit, const char *UnitName, uint32_t Ready, uint32_t ElapsedMs, uint32_t Hwid,
                    uint32_t Step, const char *Reason, uint32_t ChainStep, uint32_t Enable, uint32_t State,
                    uint32_t UpCount, uint32_t DownCount, char *Out, uint32_t OutChars)
{
  uint32_t Len = 0u;

  if (Out == NULL || OutChars == 0u) {
    return 0u;
  }
  Out[0] = '\0';
  RkgVidCalcStrAppend(Out, OutChars, &Len, "video unit ");
  RkgVidCalcStrAppendU(Out, OutChars, &Len, Unit);
  if (Ready != 0u) {
    RkgVidCalcStrAppend(Out, OutChars, &Len, ": ready in ");
    RkgVidCalcStrAppendU(Out, OutChars, &Len, ElapsedMs);
    RkgVidCalcStrAppend(Out, OutChars, &Len, " ms (");
  } else {
    RkgVidCalcStrAppend(Out, OutChars, &Len, ": not ready: ");
    RkgVidCalcStrAppend(Out, OutChars, &Len, RkgVidCalcUnitStepName(Step));
    if (ChainStep != 0u) {
      RkgVidCalcStrAppend(Out, OutChars, &Len, " step ");
      RkgVidCalcStrAppendU(Out, OutChars, &Len, ChainStep);
    }
    RkgVidCalcStrAppend(Out, OutChars, &Len, " ");
    RkgVidCalcStrAppend(Out, OutChars, &Len, (Reason != NULL) ? Reason : "no reason recorded");
    RkgVidCalcStrAppend(Out, OutChars, &Len, " (enable ");
    RkgVidCalcStrAppendU(Out, OutChars, &Len, Enable);
    RkgVidCalcStrAppend(Out, OutChars, &Len, ", state ");
    RkgVidCalcStrAppendU(Out, OutChars, &Len, State);
    RkgVidCalcStrAppend(Out, OutChars, &Len, ", up ");
    RkgVidCalcStrAppendU(Out, OutChars, &Len, UpCount);
    RkgVidCalcStrAppend(Out, OutChars, &Len, ", down ");
    RkgVidCalcStrAppendU(Out, OutChars, &Len, DownCount);
    RkgVidCalcStrAppend(Out, OutChars, &Len, ")");
    return Len;
  }
  RkgVidCalcStrAppend(Out, OutChars, &Len, (UnitName != NULL) ? UnitName : "unit");
  if (Hwid != 0u) {
    RkgVidCalcStrAppend(Out, OutChars, &Len, ", hwid ");
    RkgVidCalcStrAppendHex(Out, OutChars, &Len, Hwid);
  }
  RkgVidCalcStrAppend(Out, OutChars, &Len, ", up ");
  RkgVidCalcStrAppendU(Out, OutChars, &Len, UpCount);
  RkgVidCalcStrAppend(Out, OutChars, &Len, ", down ");
  RkgVidCalcStrAppendU(Out, OutChars, &Len, DownCount);
  RkgVidCalcStrAppend(Out, OutChars, &Len, ")");
  return Len;
}

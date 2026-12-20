// video_calc.h：视频单元平台的纯逻辑——已知视频窗口表与资源识别、PMU 与 CRU 快照的解码与两项判定、上电与下电的
//   步骤表与执行器、瑞芯微 IOMMU 第 2 版的表项编码与分页步骤表、软复位与硬复位的步骤表。只计算、不访问硬件：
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
// 文档：VID-PLAT、VID-MMU-SHAD、VID-ENG-NODE、VID-ENG-VALID
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include <intrin.h>         // _InterlockedOr、_InterlockedExchange、_InterlockedIncrement：拒绝原因去重表（RkgVidRejClaim）
#include "dispout_regs.h"  // RKG_DISP_RES / RKG_DISP_RES_MEMORY / RKG_DISP_RES_WIN_TOTAL：与显示窗口判定共用同一份描述符数组
#include "vopmmu.h"        // RKG_VOPMMU_WIN_PHYS：视频窗口识别把 vop_mmu 的窗口视为已知块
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
#define RKG_VID_SP_PMU           0u      // 偏移是 PMU 内的偏移
#define RKG_VID_SP_CRU           1u      // 偏移是 CRU 内的偏移
#define RKG_VID_SP_VDEC0         2u      // 偏移是 vdec0 窗口内的偏移（执行器的 vdec0 窗口步骤与模式 1 的读数判定都用这一组，下文 RkgVidProbeReadsOk）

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

// "能否为 vdec0 上电"（VdpuHeld = 公共段是否已由别的单元占着，即 Dev->Vid.VdpuRefs != 0）：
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

// ---- 上电与下电的步骤表与执行器 --------------------------------------------------------------------------------------
// 表与执行器按 docs\video\platform\power-clock\design.md 的"选源与分频""上电""下电""失败与回退"四张表逐值生成，
//   是纯代码：经 RKG_VID_SEQ_CB 的四个回调（读、写、延时 1 µs、写前通知）访问寄存器，主机单测用模拟寄存器运行
//   同一份代码。每笔写都是整字直写（CRU 的高 16 位是写使能，PMU 的写值自带写使能位），不读改写，不写表外的位。
// 上电入口 RkgVidUnitPowerOn、下电入口 RkgVidUnitPowerOff 在 video_hw.c：做两项判定、提供 MMIO 回调、写前落盘并维护
//   "失效"状态，本文件不管设备。
#define RKG_VID_SEQ_WRITE        0u      // 写一笔；Mask 非 0 时读回核对
#define RKG_VID_SEQ_POLL         1u      // 轮询：每 1 µs 读一次，(读数 & Mask) == Val 通过
#define RKG_VID_SEQ_DELAY        2u      // 延时（Val = 微秒数）
#define RKG_VID_SEQ_REC          3u      // 读一位记下来（RecId = IfRec0），供 IfRec0 条件步判断
#define RKG_VID_SEQ_WROR         4u      // 读改写：写 (读到的值 | Val)；Mask 非 0 时读回核对
#define RKG_VID_SEQ_CMDWAIT      5u      // 写命令 Val 到 Off，等 (读 RdOff & Mask) == Expect；超时之后重发命令
#define RKG_VID_SEQ_RECZ         6u      // 读一位记下来：掩码内的位全为 0 时记 1，否则记 0
#define RKG_VID_SEQ_RDNEQ        7u      // 读一笔，读数等于 Val 时失败（确认读写通路：读出全 1 表示单元不可访问）
#define RKG_VID_SEQ_POLL_LONG    8u      // 长轮询：每 100 µs 读一次，(读数 & Mask) == Val 通过，最多读 RKG_VID_SEQ_POLLS_LONG 次
#define RKG_VID_SEQ_RECNE        9u      // 读一笔记下来：(读数 & Mask) != Expect 时记 1，否则记 0（一个记录核几位的组合）
#define RKG_VID_SEQ_NOTE         10u     // 读一笔：(读数 & Mask) == Expect 时经回调的 Note 写一行说明（Val 是说明的
                                         //   编号，见 RKG_VID_SEQ_NOTE_*）；不记录、不写寄存器、不会失败

// 轮询点每 1 µs 读一次，超时取 10 ms（与 Linux 相同）：最多读 10000 次
#define RKG_VID_SEQ_POLLS        10000u

// 长轮询（RKG_VID_SEQ_POLL_LONG）：两次读之间延时 100 µs，最多读 1000 次，合计约 100 ms。用于瑞芯微 IOMMU 的强制复位
//   （等各组 DTE_ADDR 归 0），厂商与主线的上限都是 RK_MMU_FORCE_RESET_TIMEOUT_US = 100000 µs。上限按读的次数计、
//   不读系统时间：执行器是纯代码，主机单测按次数核对。硬件的延时回调在 PASSIVE 级用 KeDelayExecutionThread，每次
//   至少等到下一个时钟节拍，等不到时整条长轮询会拉长到秒级（只在失败时发生）；更高的级上拆成每次不超过 50 µs 的忙等，
//   因此只许用在 PASSIVE 级的路径上（video_hw.c 的 vidSeqDelayUs）
#define RKG_VID_SEQ_POLLS_LONG   1000u
#define RKG_VID_SEQ_POLL_LONG_US 100u

// 命令没有生效时重发同一条命令的次数上限（RKG_VID_SEQ_CMDWAIT 用）：每次重发之后重新按 10 ms 超时轮询。
// 瑞芯微 IOMMU 的命令轮询点都取这个上限，见 docs\video\iommu\rk-iommu\design.md 的"超时与命令重发"
#define RKG_VID_SEQ_RETRY        3u

// 记录号。记录的是 0x1F8 的内存状态位原值：0 = 内存仍上电（要做内存复位），1 = 已断电（跳过）
#define RKG_VID_REC_VDPU         1u      // 上电第 4 步记录：0x1F8 bit18
#define RKG_VID_REC_RKVDEC0      2u      // 上电第 10 步记录：0x1F8 bit16
#define RKG_VID_REC_COUNT        2u

// 执行器的一个子步。No 是 design.md 步骤表里的步号（同一设计步的多个子步同号），失败时按它回报；
//   IfRec0 非 0 时仅当对应记录为 0 才执行（上电的内存复位子步整组挂第 4、10 步的记录上，IOMMU 的第 2、3、9 步
//   挂进入一组时的两个记录上）
typedef struct _RKG_VID_SEQ_STEP {
  uint8_t  No;        // design.md 步骤表的步号
  uint8_t  Op;        // RKG_VID_SEQ_*：写、读改写、轮询、等命令、延时、记录、读并比较、说明
  uint8_t  Space;     // RKG_VID_SP_PMU / RKG_VID_SP_CRU / RKG_VID_SP_VDEC0
  uint8_t  IfRec0;    // REC、RECZ、RECNE：记录号；其余：仅当该记录为 0 才执行（0 = 无条件）
  uint32_t Off;       // PMU、CRU 或 vdec0 窗口内的寄存器偏移；CMDWAIT 是写命令的偏移
  uint32_t Val;       // WRITE、WROR：整字写值 / 要置 1 的位；POLL：掩码下的目标位值；DELAY：微秒数；CMDWAIT：命令码；
                      //   RDNEQ：禁止的读数；NOTE：说明编号（RKG_VID_SEQ_NOTE_*）
  uint32_t Mask;      // WRITE、WROR：读回核对掩码（0 = 不核对）；POLL、REC、RECZ、RECNE、NOTE、CMDWAIT：判定掩码
  uint32_t Expect;    // WRITE、WROR：读回的期望值（掩码内）；CMDWAIT：轮询的期望值（掩码内）；RDNEQ：禁止的读数；
                      //   RECNE：掩码内不等于它时记 1；NOTE：掩码内等于它时写说明
  uint32_t RdOff;     // CMDWAIT：轮询读的寄存器偏移（Off 是写命令的偏移）；其余操作不用，写 0
} RKG_VID_SEQ_STEP;

// 执行器的回调。BeforeWr 只在步骤的寄存器组在 BeforeMask 里时调用：默认只有 PMU 与 vdec0 窗口（两处的
//   "写日志与落盘"：上电与下电见 power-clock/design.md，打开与关闭分页见 rk-iommu/design.md），驱动在这里写一行
//   日志并落盘。VDPU121 的表用 RkgVidSeqCbCru（BeforeMask 多一位 CRU）：它的门控与复位位也在每笔写之前写一行 D，
//   其它单元的表仍只对 PMU 与 vdec0 写。
//   Note 只由 RKG_VID_SEQ_NOTE 步调用：Step 是这一步（步号、寄存器组、偏移与说明编号 Val），Val 是读数；驱动写一行 D
//   说明为什么跳过了后面的命令。放在最后一项：不写它的初始化（主机单测的几份）为 NULL，执行器只读不调
#define RKG_VID_SEQ_BEFORE_MASK ((1u << RKG_VID_SP_PMU) | (1u << RKG_VID_SP_VDEC0))
#define RKG_VID_SEQ_BEFORE_CRU  (RKG_VID_SEQ_BEFORE_MASK | (1u << RKG_VID_SP_CRU))
typedef struct _RKG_VID_SEQ_CB {
  uint32_t (*Rd)     (void *Ctx, uint32_t Space, uint32_t Off);
  void     (*Wr)     (void *Ctx, uint32_t Space, uint32_t Off, uint32_t Val);
  void     (*DelayUs)(void *Ctx, uint32_t Us);
  void     (*BeforeWr)(void *Ctx, const RKG_VID_SEQ_STEP *Step);
  uint32_t   BeforeMask;   // 哪些寄存器组的写之前调 BeforeWr（RKG_VID_SEQ_BEFORE_*）
  void     (*Note)   (void *Ctx, const RKG_VID_SEQ_STEP *Step, uint32_t Val);
} RKG_VID_SEQ_CB;

// RKG_VID_SEQ_NOTE 步的说明编号（步的 Val）与说明文字。文字进驱动的 D 行，用英文（日志经 ssh 传回）
#define RKG_VID_SEQ_NOTE_MMU_CLOSED  1u   // IOMMU 一组的分页没开：关闭分页不发停顿与关闭两条命令，这一组视为已关闭

static __inline const char *
RkgVidSeqNoteText (uint32_t Code)
{
  switch (Code) {
  case RKG_VID_SEQ_NOTE_MMU_CLOSED:
    return "paging is not enabled; the stall and paging-off commands are skipped and the group counts as closed";
  default:
    return "?";
  }
}

// 这一组窗口的写是否已由执行器的写前通知写过一行：PMU 与 vdec0 窗口的写由 RkgVidSeqCb 的 BeforeWr 写（VDPU121 的
//   CRU 写由 RkgVidSeqCbCru 的 BeforeWr 写），vidSeqWr 对这两组不再重复；其余窗口（AV1 的 VSI、编码核与它的 IOMMU 组
//   窗口、vdec1 与 VDPU121 的窗口）的 D 行由 vidSeqWr 自己写
static __inline uint32_t
RkgVidSeqLogBefore (uint32_t Space)
{
  return (Space == RKG_VID_SP_PMU || Space == RKG_VID_SP_VDEC0) ? 1u : 0u;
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

// 失败时停在哪一步：步号、寄存器、掩码下的期望值与最后读数（Polls 为轮询点的已读次数）
typedef struct _RKG_VID_SEQ_FAIL {
  uint32_t Step;      // design.md 步骤表的步号
  uint32_t Space;     // RKG_VID_SP_PMU / RKG_VID_SP_CRU / RKG_VID_SP_VDEC0
  uint32_t Off;
  uint32_t Expect;
  uint32_t Last;      // 最后读数（原样）
  uint32_t Polls;
} RKG_VID_SEQ_FAIL;

// 写前通知那一行 D 日志里的序列名（"video: <序列名> step <n> ..."）。三个单元的写前通知同一份（video_hw.c 的
//   RkgVidSeqCb），按单元描述里的一张"步骤表 → 序列名"表取名：步骤落在表里某一张步骤表之内时取那一项的名字，上电
//   这一趟（含失败后的回退，回退的子步取自下电表）里执行到的下电表取它的回退名；不在任何一张表里时用调用者给的
//   序列名 Seq（上下文里的那一个）。Name 为 NULL 的项只用来认出回退。按指针区间比较：步骤表是各单元头文件里的静态
//   数组，每个翻译单元一份，表的地址要取自执行这张表的那个翻译单元（单元描述与执行序列的函数在同一个文件里）
typedef struct _RKG_VID_SEQ_NAME {
  const RKG_VID_SEQ_STEP *Steps;    // 步骤表的首项
  uint32_t                Count;    // 子步数
  const char             *Name;     // 序列名；NULL = 用上下文的序列名
  const char             *RollName; // 上电这一趟里执行这张表时的名字（回退）；NULL = 不区分
} RKG_VID_SEQ_NAME;

static __inline const char *
RkgVidSeqStepName (const RKG_VID_SEQ_NAME *T, uint32_t Count, const RKG_VID_SEQ_STEP *Step, uint32_t Up,
                   const char *Seq)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    if (Step >= T[I].Steps && Step < T[I].Steps + T[I].Count) {
      if (Up != 0u && T[I].RollName != NULL) {
        return T[I].RollName;
      }
      return (T[I].Name != NULL) ? T[I].Name : Seq;
    }
  }
  return Seq;
}

// 序列的结果：完成；失败但回退完成；失败且回退也失败（下电失败同此），状态记为"失效"
#define RKG_VID_SEQ_DONE         0u
#define RKG_VID_SEQ_FAILED       1u
#define RKG_VID_SEQ_BROKEN       2u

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

// 执行器：按表逐步执行，失败时停在该步并填 Fail（步号、组、偏移、期望值、最后读数、轮询次数）。
//   返回 1 = 表执行完，0 = 失败。Rec 是记录数组（REC、RECZ 写，条件步读），调用者按表清零。
//   写 PMU 与 vdec0 窗口的步骤之前先调 BeforeWr（"写日志与落盘"）；轮询每 1 µs 读一次，最多 Polls 次；
//   CMDWAIT 等不到时重发命令，最多 RKG_VID_SEQ_RETRY 次；长轮询每 100 µs 读一次，最多 RKG_VID_SEQ_POLLS_LONG 次
static __inline uint32_t
RkgVidSeqRunPolls (const RKG_VID_SEQ_STEP *T, uint32_t Count, const RKG_VID_SEQ_CB *Cb, void *Ctx,
                   uint32_t *Rec, RKG_VID_SEQ_FAIL *Fail, uint32_t Polls)
{
  uint32_t I;
  uint32_t N;
  uint32_t R;
  uint32_t V;

  for (I = 0u; I < Count; I++) {
    const RKG_VID_SEQ_STEP *S = &T[I];

    if (S->IfRec0 != 0u && S->Op != RKG_VID_SEQ_REC && S->Op != RKG_VID_SEQ_RECZ && S->Op != RKG_VID_SEQ_RECNE &&
        Rec[S->IfRec0] != 0u) {
      continue;                            // 挂条件的子步：记录不为 0（内存已断电、分页未打开等）时跳过
    }
    Fail->Step = S->No;
    Fail->Space = S->Space;
    Fail->Off = S->Off;
    Fail->Expect = 0u;
    Fail->Last = 0u;
    Fail->Polls = 0u;
    if (S->Op == RKG_VID_SEQ_WRITE) {
      if ((Cb->BeforeMask & (1u << (S->Space & 31u))) != 0u) {
        Cb->BeforeWr(Ctx, S);
      }
      Cb->Wr(Ctx, S->Space, S->Off, S->Val);
      if (S->Mask != 0u) {
        V = Cb->Rd(Ctx, S->Space, S->Off);
        Fail->Polls = 1u;
        Fail->Last = V;
        if ((V & S->Mask) != S->Expect) {
          Fail->Expect = S->Expect;
          return 0u;
        }
      }
    } else if (S->Op == RKG_VID_SEQ_WROR) {
      if ((Cb->BeforeMask & (1u << (S->Space & 31u))) != 0u) {
        Cb->BeforeWr(Ctx, S);
      }
      V = Cb->Rd(Ctx, S->Space, S->Off);
      Cb->Wr(Ctx, S->Space, S->Off, V | S->Val);      // 读改写：只置 Val 里的位，其余位保持读到的值
      if (S->Mask != 0u) {
        V = Cb->Rd(Ctx, S->Space, S->Off);
        Fail->Polls = 1u;
        Fail->Last = V;
        if ((V & S->Mask) != S->Expect) {
          Fail->Expect = S->Expect;
          return 0u;
        }
      }
    } else if (S->Op == RKG_VID_SEQ_CMDWAIT) {
      V = 0u;
      for (R = 0u; R <= RKG_VID_SEQ_RETRY; R++) {
        if ((Cb->BeforeMask & (1u << (S->Space & 31u))) != 0u) {
          Cb->BeforeWr(Ctx, S);
        }
        Cb->Wr(Ctx, S->Space, S->Off, S->Val);
        for (N = 0u; N < Polls; N++) {
          V = Cb->Rd(Ctx, S->Space, S->RdOff);
          if ((V & S->Mask) == S->Expect) {
            break;
          }
          Cb->DelayUs(Ctx, 1u);
        }
        Fail->Last = V;
        if (N != Polls) {
          break;                           // 命令生效
        }
      }
      if (R > RKG_VID_SEQ_RETRY) {         // 重发到上限仍等不到：停在失败步，Polls 是四次轮询的读数之和
        Fail->Expect = S->Expect;
        Fail->Polls = (RKG_VID_SEQ_RETRY + 1u) * Polls;
        return 0u;
      }
    } else if (S->Op == RKG_VID_SEQ_POLL) {
      V = 0u;
      for (N = 0u; N < Polls; N++) {
        V = Cb->Rd(Ctx, S->Space, S->Off);
        if ((V & S->Mask) == S->Val) {
          break;
        }
        Cb->DelayUs(Ctx, 1u);
      }
      Fail->Polls = (N == Polls) ? Polls : N + 1u;
      Fail->Last = V;
      if (N == Polls) {
        Fail->Expect = S->Val;
        return 0u;                         // 10 ms 超时
      }
    } else if (S->Op == RKG_VID_SEQ_POLL_LONG) {
      V = 0u;                              // 与 POLL 同一判定，间隔与上限不随 Polls 参数变
      for (N = 0u; N < RKG_VID_SEQ_POLLS_LONG; N++) {
        V = Cb->Rd(Ctx, S->Space, S->Off);
        if ((V & S->Mask) == S->Val) {
          break;
        }
        Cb->DelayUs(Ctx, RKG_VID_SEQ_POLL_LONG_US);
      }
      Fail->Polls = (N == RKG_VID_SEQ_POLLS_LONG) ? RKG_VID_SEQ_POLLS_LONG : N + 1u;
      Fail->Last = V;
      if (N == RKG_VID_SEQ_POLLS_LONG) {
        Fail->Expect = S->Val;
        return 0u;                         // 约 100 ms 超时
      }
    } else if (S->Op == RKG_VID_SEQ_DELAY) {
      Cb->DelayUs(Ctx, S->Val);
    } else if (S->Op == RKG_VID_SEQ_RDNEQ) {
      V = Cb->Rd(Ctx, S->Space, S->Off);
      Fail->Polls = 1u;
      Fail->Last = V;
      if (V == S->Val) {                   // 读数等于禁止值（全 1 = 单元不可访问）：停在失败步
        Fail->Expect = S->Val;
        return 0u;
      }
    } else if (S->Op == RKG_VID_SEQ_RECZ) {
      V = Cb->Rd(Ctx, S->Space, S->Off);
      Rec[S->IfRec0] = ((V & S->Mask) == 0u) ? 1u : 0u;
    } else if (S->Op == RKG_VID_SEQ_RECNE) {
      V = Cb->Rd(Ctx, S->Space, S->Off);
      Rec[S->IfRec0] = ((V & S->Mask) != S->Expect) ? 1u : 0u;
    } else if (S->Op == RKG_VID_SEQ_NOTE) {
      V = Cb->Rd(Ctx, S->Space, S->Off);
      if ((V & S->Mask) == S->Expect && Cb->Note != NULL) {
        Cb->Note(Ctx, S, V);               // 只写一行说明：后面的条件步按各自的记录跳过
      }
    } else {                               // RKG_VID_SEQ_REC
      V = Cb->Rd(Ctx, S->Space, S->Off);
      Rec[S->IfRec0] = ((V & S->Mask) != 0u) ? 1u : 0u;
    }
  }
  return 1u;
}

// 执行器：轮询上限取 RKG_VID_SEQ_POLLS（10 ms）的那一份，复位、上电、下电与 IOMMU 的表都用它
static __inline uint32_t
RkgVidSeqRun (const RKG_VID_SEQ_STEP *T, uint32_t Count, const RKG_VID_SEQ_CB *Cb, void *Ctx,
              uint32_t *Rec, RKG_VID_SEQ_FAIL *Fail)
{
  return RkgVidSeqRunPolls(T, Count, Cb, Ctx, Rec, Fail, RKG_VID_SEQ_POLLS);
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

// 视频中断的资源登记：device.c 的 GpuVidIrqResource 按索引逐路记下 GSIV、触发方式与翻译后向量，路数取已登记的
//   最大索引加 1。登记完，GpuParseResources 用 RkgVidIrqResLine 按路数判定这张表属于哪一种登记，再决定是否写登记
//   日志：合法时由 GpuVidIrqResLog 先写一行路数，再按单元各写一行。路数只计视频中断的槽位，因此五张表现出的路数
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

// ---- 作业执行与完成：启动序列的逐笔生成、完成判定与启动前的五道判定 ----------------------------------------------
// 按 docs\video\engine\jobs\{design,reference}.md：视频单元没有命令处理器，作业由内核直接写寄存器启动。三个引擎（vdec0、
//   AV1、编码核 0）的启动序列同形：第一段切换本进程的页目录（失败时第二段一笔都不写）；第二段是固定笔 → 各地址高半写 0
//   （只有 AV1）→ 用户条目 → 内存屏障 → 启动位，启动位永远是最后一笔，它之前必有一笔屏障。完成判定是同一套规则。
//   按引擎不同的只有数据，放在每个引擎一份的作业描述 RKG_VID_JOB_DESC 里：固定笔、要写 0 的地址高半、用户条目的窗口
//   前缀、启动位、结束作业的位、就绪位、错误掩码与硬件超时位。逐笔生成、判定与补写都只有一份，以描述为参数。
//   vdec0 的描述在本节（RkgVidJobVdec0），AV1 的在 video_av1_calc.h（RkgVidJobAv1），编码核 0 的在 video_venc_calc.h
//   （RkgVidJobVenc）。
//   ISR 只搬读数（读状态寄存器、清源、读 IOMMU 的故障寄存器、排 DPC），完成判定与启动下一个作业都在 DPC。
//   本段只算：不写寄存器、不写日志、不分配内存。

// 一笔启动写：Kind 为 0 时是写寄存器（Off 是窗口偏移、Val 是写值），为 1 时是内存屏障（Off、Val 无意义），
//   为 2 时是延时（Val 是微秒数，Off 无意义），为 3 时是跳过笔（Off、Val 是那一条用户条目的窗口偏移与值，不写）。
//   延时只出现在编码核 0 的启动步骤里：厂商在 0x014 ← 2 之后等 5 µs 再写 0x014 ← 0，这两笔之间不能插别的寄存器写。
//   跳过笔只出现在用户条目一段：描述的 StartUserReg 指明的那个寄存器同时带启动位，它的用户值并进最后的启动笔写出，
//   按条目原位写一次就可能提前启动单元
#define RKG_VID_JOB_ST_WRITE      0u
#define RKG_VID_JOB_ST_BARRIER    1u
#define RKG_VID_JOB_ST_DELAY      2u
#define RKG_VID_JOB_ST_SKIP       3u

typedef struct _RKG_VID_JOB_STEP {
  uint32_t Kind;    // RKG_VID_JOB_ST_*
  uint32_t Off;     // 窗口偏移：vdec0 是 0x100 + 单元内的寄存器号，AV1 与编码核 0 就是寄存器号；延时与屏障不用
  uint32_t Val;     // 写值（延时时是微秒数）
} RKG_VID_JOB_STEP;

// 一个引擎的作业描述。第二段的笔序：Fixed[0..FixedCount) → 对 HighOf 的每一项写 (HighOf[i] − 4) ← 0 → 用户条目
//   （窗口偏移 = UserBase + 条目的 Reg）→ 屏障 → StartOff ← StartVal。
//   启动寄存器取用户值（StartUserReg 不是 RKG_VID_JOB_NO_USER_START）：Reg 等于它的每一条用户条目生成为跳过笔（笔数
//   不变，笔号与下标仍一一对应），启动笔写 (最后一条这样的条目的值 & StartUserMask) | StartVal；没有这样的条目时写
//   StartVal。照厂商：mpp_write_req 跳过带启动位的那个寄存器，run 的最后写 reg[en] | START。
//   作业后补软复位（AfterResetIfClear 非 0）：判定为完成、且状态读数与它相与为 0 时，启动下一个作业之前由引擎描述的
//   软复位入口复位一次单元（RkgVidJobAfterReset 判；厂商 rkjpegd 的 jpgdec_finish 在 soft_rest_rdy 为 0 时补软复位）。
//   判定只看 ISR 交来的状态寄存器读数与 IOMMU 的故障位：先页错误；读数与 EndMask 相与为 0 时这一批位不结束作业；
//   就绪位 DoneBit 置起且错误掩码 ErrMask 内没有位时为完成；其余一律失败，其中 TimeoutBit 置起的单列为硬件超时
typedef struct _RKG_VID_JOB_DESC {
  const RKG_VID_JOB_STEP *Fixed;        // 第二段开头的固定笔
  uint32_t                FixedCount;
  const uint16_t         *HighOf;       // 地址表（低半的偏移）：每项的高半在固定笔之后写 0；NULL = 没有这一组
  uint32_t                HighCount;
  uint32_t                UserBase;     // 用户条目的窗口前缀：vdec0 的 function 段在 0x100，AV1 与编码核 0 为 0
  uint32_t                StartOff;     // 启动位的窗口偏移
  uint32_t                StartVal;     // 启动位的写值
  uint32_t                EndMask;      // 结束作业的位
  uint32_t                DoneBit;      // 就绪位
  uint32_t                ErrMask;      // 错误掩码（含硬件超时位）
  uint32_t                TimeoutBit;   // 硬件超时位
  // 失败作业补写写表的限次：前这么多个失败的作业补写整张写表，之后只计数（RkgVidJobDumpFull 判）。解码两个引擎的
  //   一张写表 174 笔（22 行），限 16 个；编码核 0 的一张写表 1351 笔（169 行，可写区段 1341 条加固定段与启动位），
  //   16 个要 2704 行，因此限 2 个（338 行），与解码的 16 × 22 = 352 行相当
  uint32_t                DumpFirst;
  uint32_t                StartUserReg;      // 带启动位、取用户值的寄存器（单元内偏移）；RKG_VID_JOB_NO_USER_START = 没有
  uint32_t                StartUserMask;     // 用户值里可以并进启动笔的位
  uint32_t                AfterResetIfClear; // 完成时这些位全为 0 就补一次软复位；0 = 不补
} RKG_VID_JOB_DESC;

#define RKG_VID_JOB_DUMP_FIRST_DEC   16u   // vdec0 与 AV1 的作业描述填的补写限次
#define RKG_VID_JOB_DUMP_FIRST_VENC  2u    // 编码核 0 的作业描述填的补写限次
// StartUserReg 的"没有"：条目的 Reg 按 0xFFFC 取低位之后比较，永远等不到 0xFFFF
#define RKG_VID_JOB_NO_USER_START    0xFFFFu

// 第二段的笔数（页目录切换不在其中）：固定笔 + 高半 + Count 笔用户条目 + 屏障 + 启动位。启动寄存器的用户条目生成
//   跳过笔，不减笔数
static __inline uint32_t
RkgVidJobSteps (const RKG_VID_JOB_DESC *D, uint32_t Count)
{
  return D->FixedCount + D->HighCount + Count + 2u;
}

// 用户条目是不是启动寄存器的那一条（是则生成跳过笔）
static __inline uint32_t
RkgVidJobIsStartUser (const RKG_VID_JOB_DESC *D, const RKG_VID_REG_ENTRY *E)
{
  return ((uint32_t)(E->Reg & 0xFFFCu) == D->StartUserReg) ? 1u : 0u;
}

// 启动笔的写值：有启动寄存器的用户条目时取最后一条的值（与按次序逐条写的语义一致，后写的覆盖先写的）& StartUserMask，
//   再并上 StartVal；没有时就是 StartVal。一次作业只在生成启动笔时扫一遍条目
static __inline uint32_t
RkgVidJobStartValue (const RKG_VID_JOB_DESC *D, const RKG_VID_REG_ENTRY *Ent, uint32_t Count)
{
  uint32_t I = Count;

  while (I != 0u) {
    I--;
    if (RkgVidJobIsStartUser(D, &Ent[I]) != 0u) {
      return (Ent[I].Value & D->StartUserMask) | D->StartVal;
    }
  }
  return D->StartVal;
}

// 判定为完成之后要不要在启动下一个作业之前补一次软复位：AfterResetIfClear 非 0、且状态读数在这些位上全为 0 时返回 1。
//   rkjpegd 的位是 bit14 soft_rest_rdy：为 0 说明上一帧的软复位没有完成，厂商在 jpgdec_finish 里补一次
static __inline uint32_t
RkgVidJobAfterReset (const RKG_VID_JOB_DESC *D, uint32_t Status)
{
  return ((D->AfterResetIfClear != 0u) && ((Status & D->AfterResetIfClear) == 0u)) ? 1u : 0u;
}

// 生成第 Index 笔。返回 1 = 有这一笔并填进 Out，0 = 越界（Index 不小于 RkgVidJobSteps）。Ent 是用户条目数组，Count
//   是条目数（条目的 Reg 已由校验保证是 4 的倍数、在本单元的可写表里）。调用顺序即写入顺序。调用前提：本进程的页目录
//   已经切换好
static __inline uint32_t
RkgVidJobStep (const RKG_VID_JOB_DESC *D, uint32_t Index, const RKG_VID_REG_ENTRY *Ent, uint32_t Count,
               RKG_VID_JOB_STEP *Out)
{
  RKG_VID_JOB_STEP S;
  uint32_t         User = D->FixedCount + D->HighCount;

  if (Index >= RkgVidJobSteps(D, Count)) {
    return 0u;
  }
  if (Index < D->FixedCount) {
    S = D->Fixed[Index];
  } else if (Index < User) {
    S.Kind = RKG_VID_JOB_ST_WRITE;
    S.Off = (uint32_t)D->HighOf[Index - D->FixedCount] - 4u;   // 64 位地址的高半：VSI 的 IOVA 是 32 位，写 0
    S.Val = 0u;
  } else if (Index < User + Count) {
    // 启动寄存器的用户条目：笔号不变，只是不写（它的值并进启动笔）
    S.Kind = (RkgVidJobIsStartUser(D, &Ent[Index - User]) != 0u) ? RKG_VID_JOB_ST_SKIP : RKG_VID_JOB_ST_WRITE;
    S.Off = D->UserBase + (uint32_t)(Ent[Index - User].Reg & 0xFFFCu);
    S.Val = Ent[Index - User].Value;
  } else if (Index == User + Count) {
    S.Kind = RKG_VID_JOB_ST_BARRIER;                            // 启动位之前必须把前面的写出去
    S.Off = 0u;
    S.Val = 0u;
  } else {
    S.Kind = RKG_VID_JOB_ST_WRITE;
    S.Off = D->StartOff;
    S.Val = RkgVidJobStartValue(D, Ent, Count);
  }
  if (Out != NULL) {
    *Out = S;
  }
  return 1u;
}

// 两组 INT_STATUS 里与作业有关的两位（RKG_VID_MMU_INT_PAGE / RKG_VID_MMU_INT_BUS）；AV1 的 VSI 三个状态位任一置起时
//   调用者同样传这两位
#define RKG_VID_JOB_MMU_FAULT     RKG_VID_MMU_INT_BOTH

// 判定结果
#define RKG_VID_JOB_NONE          0u   // 这一批位不结束作业（读数与 EndMask 相与为 0）：作业继续跑
#define RKG_VID_JOB_DONE          1u   // 完成：上报 DMA_COMPLETED，启动下一个
#define RKG_VID_JOB_FAIL          2u   // 失败：上报完成，写 E 行，复位视频引擎
#define RKG_VID_JOB_TIMEOUT       3u   // 硬件超时：与失败同一处理，日志写出是超时
#define RKG_VID_JOB_FAULT         4u   // IOMMU 有页错误或总线错：按视频页错误处理
#define RKG_VID_JOB_VERDICT_COUNT 5u

typedef struct _RKG_VID_JOB_JUDGE {
  uint32_t Verdict;    // RKG_VID_JOB_*
  uint32_t Watched;    // 读数与 EndMask 相与
  uint32_t FailBits;   // 读数与 ErrMask 相与（日志写出哪几位置起）
  uint32_t DoneAlso;   // 1 = 就绪位置起（与错误位或页错误同时置起时：先报完成，再按故障处理）
} RKG_VID_JOB_JUDGE;

// 完成判定：输入是 ISR 搬进待处理位的状态寄存器读数与 IOMMU 的故障位，返回判定并填 Out（可为 NULL）。
//   次序：页错误 → 不结束作业 → 完成（就绪且没有错误位）→ 硬件超时 → 失败。页错误排在最前：单元已经读到不该读的地址，
//   之后无论它有没有报就绪都要先复位。依据：主线在中断里只要就绪位置起就完成、否则失败
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1460-1476]
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:423-438]；厂商内核在中断之后
//   无条件结束作业，读数与错误掩码相交时另请求复位
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:650-717]。
//   两家都没有"中断之后继续等"，vdec0 与 AV1 的 EndMask 因此取全部位。编码核 0 的厂商中断只在帧完成位或错误位置起时
//   结束作业，片完成等其余位不结束 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1766-1796]，
//   它的 EndMask 是这两类位
static __inline uint32_t
RkgVidJobJudge (const RKG_VID_JOB_DESC *D, uint32_t Status, uint32_t FaultBits, RKG_VID_JOB_JUDGE *Out)
{
  RKG_VID_JOB_JUDGE J;

  J.Watched = Status & D->EndMask;
  J.FailBits = Status & D->ErrMask;
  J.DoneAlso = ((Status & D->DoneBit) != 0u) ? 1u : 0u;
  if ((FaultBits & RKG_VID_JOB_MMU_FAULT) != 0u) {
    J.Verdict = RKG_VID_JOB_FAULT;
  } else if (J.Watched == 0u) {
    J.Verdict = RKG_VID_JOB_NONE;
  } else if ((J.DoneAlso != 0u) && (J.FailBits == 0u)) {
    J.Verdict = RKG_VID_JOB_DONE;
  } else if ((Status & D->TimeoutBit) != 0u) {
    J.Verdict = RKG_VID_JOB_TIMEOUT;
  } else {
    J.Verdict = RKG_VID_JOB_FAIL;
  }
  if (Out != NULL) {
    *Out = J;
  }
  return J.Verdict;
}

// ---- vdec0 的作业描述 --------------------------------------------------------------------------------------------
// 第二段：0x02C ← 0x01000062 → 0x380 ← 0（清上一个作业留下的状态位）→ 三笔 cache 尺寸 0x13 → 三笔清 cache 1 →
//   用户条目 → 屏障 → 0x028 ← 1。寄存器号是单元内的字节偏移，窗口偏移 = 0x100 + 寄存器号（vdec0 的 function 段从窗口
//   0x100 起）。两组 IOMMU 的页目录切换不在这张表里：它要进停顿、轮询与读回核对，由 RkgVidMmuSwitchRun 在这之前执行。
#define RKG_VID_JOB_REG_START     0x028u    // 启动位：写 1 单元立即开始按现有寄存器解码
#define RKG_VID_JOB_REG_IRQ_EN    0x02Cu    // 中断屏蔽、时钟门控、硬件超时、缓冲空与像素范围检测的使能
#define RKG_VID_JOB_REG_STATUS    0x380u    // 状态寄存器：启动前写 0，清上一个作业留下的状态位（ISR 也读它）
#define RKG_VID_JOB_WIN           0x100u    // function 段在窗口里的起点

// 0x02C 的写值 0x01000062：bit1 dec_clkgate_e（时钟门控）、bit5 dec_timeout_e（硬件超时）、bit6 buf_empty_en（缓冲空
//   状态）、bit24 pix_range_detection_e（像素范围检测）；bit4 dec_irq_dis 为 0，中断不屏蔽
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-regs.h]。三种格式
//   MPP 都置 bit1 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:480]
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1044]
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:794]，统计设置置 bit24
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:177]；主线同样置 bit1、5、6、24
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:235-238]。
//   0x380 写 0 = 清上一个作业留下的状态位；0x380 是状态寄存器，没有使能位，写非 0 可能直接置起错误位
#define RKG_VID_JOB_IRQ_EN        0x01000062u
#define RKG_VID_JOB_STATUS_CLR    0x00000000u

// 三组 cache 寄存器：尺寸（单元内 0x51C、0x55C、0x59C）写 0x13，清 cache（0x510、0x550、0x590）写 1。
//   0x13 = 允许可缓存访问 + 允许读时分配 + 64 字节行
#define RKG_VID_JOB_CACHE_GROUPS  3u
#define RKG_VID_JOB_CACHE_SIZE    0x00000013u
#define RKG_VID_JOB_CACHE_CLEAR   0x00000001u

// 启动位的写值：只写 1（bit0）
#define RKG_VID_JOB_START_VAL     0x00000001u

// 固定的前 8 笔（用户条目从第 8 笔起）
#define RKG_VID_JOB_FIXED         8u

static const RKG_VID_JOB_STEP RkgVidJobVdec0Fixed[RKG_VID_JOB_FIXED] = {
  { RKG_VID_JOB_ST_WRITE, RKG_VID_JOB_WIN + RKG_VID_JOB_REG_IRQ_EN, RKG_VID_JOB_IRQ_EN },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_JOB_WIN + RKG_VID_JOB_REG_STATUS, RKG_VID_JOB_STATUS_CLR },
  { RKG_VID_JOB_ST_WRITE, 0x61Cu, RKG_VID_JOB_CACHE_SIZE },     // cache 尺寸 0x51C、0x55C、0x59C
  { RKG_VID_JOB_ST_WRITE, 0x65Cu, RKG_VID_JOB_CACHE_SIZE },
  { RKG_VID_JOB_ST_WRITE, 0x69Cu, RKG_VID_JOB_CACHE_SIZE },
  { RKG_VID_JOB_ST_WRITE, 0x610u, RKG_VID_JOB_CACHE_CLEAR },    // 清 cache 0x510、0x550、0x590
  { RKG_VID_JOB_ST_WRITE, 0x650u, RKG_VID_JOB_CACHE_CLEAR },
  { RKG_VID_JOB_ST_WRITE, 0x690u, RKG_VID_JOB_CACHE_CLEAR },
};

// 0x380 的位。位序是厂商驱动的 RKVDEC2_INT_*（bit0 中断、bit1 中断原状态、bit2 就绪、bit3 总线错、bit4 错误、bit5 超时、
//   bit6 缓冲空、bit7 colmv 参考错、bit8 cabac 结束、bit9 软复位就绪）
#define RKG_VID_JOB_ST_DONE       0x00000004u   // bit2 就绪：解码完成
#define RKG_VID_JOB_ST_BUS        0x00000008u   // bit3 总线错
#define RKG_VID_JOB_ST_ERROR      0x00000010u   // bit4 错误
#define RKG_VID_JOB_ST_TIMEOUT    0x00000020u   // bit5 硬件超时
#define RKG_VID_JOB_ST_BUFEMPTY   0x00000040u   // bit6 缓冲空：不在错误掩码里（MPP 用户态把它当作帧错误，见 jobs/design.md）
#define RKG_VID_JOB_ST_COLMVERR   0x00000080u   // bit7 colmv 参考错
#define RKG_VID_JOB_ST_CABACEND   0x00000100u   // bit8 cabac 结束
#define RKG_VID_JOB_ST_SOFTRDY    0x00000200u   // bit9 软复位就绪：与作业无关，复位流程用它
#define RKG_VID_JOB_ST_FAIL       (RKG_VID_JOB_ST_BUS | RKG_VID_JOB_ST_ERROR | RKG_VID_JOB_ST_COLMVERR)

static const RKG_VID_JOB_DESC RkgVidJobVdec0 = {
  RkgVidJobVdec0Fixed, RKG_VID_JOB_FIXED, NULL, 0u, RKG_VID_JOB_WIN,
  RKG_VID_JOB_WIN + RKG_VID_JOB_REG_START, RKG_VID_JOB_START_VAL,
  0xFFFFFFFFu, RKG_VID_JOB_ST_DONE, RKG_VID_JOB_ST_FAIL | RKG_VID_JOB_ST_TIMEOUT, RKG_VID_JOB_ST_TIMEOUT,
  RKG_VID_JOB_DUMP_FIRST_DEC,
  RKG_VID_JOB_NO_USER_START, 0u, 0u,     // 启动位 0x028 不在可写表里，没有用户值；作业后不补软复位
};

// 解码核在 0x380 之后的七个状态字：reg225～reg231
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h]。完成判定只看 0x380；这七个字只进作业的
//   失败行与完成行，用来定位码流解析在哪个宏块出错、这一帧解过几个片。作业结束、下一个作业启动之前由 DPC 读，只读：
//   厂商用户态在启动前登记读回 reg224 起的状态字，作业结束后由内核驱动读回，再用其中的 reg225～reg227 判硬件出错
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:878-886]
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:930-935]。
//     0x384 reg225：bit0 all_frame_error_flag（整帧出错），bit1 strmd_detect_error_flag（码流解析单元检测到错误）
//     0x388 reg226：[27:0] strmd_error_status（码流解析单元的出错状态）
//     0x38C reg227：[3:0] colmv_error_ref_picidx（colmv 出错的参考序号）
//     0x390 reg228：[11:0] cabac_error_ctu_offset_x、[27:16] cabac_error_ctu_offset_y（出错宏块的列与行）
//     0x394 reg229：SAO 写出的位置（H.264 没有 SAO，照原值打印）
//     0x398 reg230：[24:0] slicedec_num（这一帧解过的片数）
//     0x39C reg231：frame_ctu_err_num（这一帧出错的宏块数）
#define RKG_VID_JOB_REG_ERRINFO   0x384u    // 第一个状态字（reg225），其后按 4 字节连续
#define RKG_VID_JOB_ERRINFO_WORDS 7u        // reg225～reg231

typedef struct _RKG_VID_DEC_ERR {
  uint32_t Raw[RKG_VID_JOB_ERRINFO_WORDS];   // 原值：0x384、0x388 … 0x39C；没有读（视频不在运行）时全为 0xFFFFFFFF
  uint32_t FrameError;    // reg225 bit0
  uint32_t StrmdDetect;   // reg225 bit1
  uint32_t StrmdStatus;   // reg226 [27:0]
  uint32_t ColmvRefIdx;   // reg227 [3:0]
  uint32_t ErrMbX;        // reg228 [11:0]
  uint32_t ErrMbY;        // reg228 [27:16]
  uint32_t SliceCount;    // reg230 [24:0]
  uint32_t ErrMbCount;    // reg231
} RKG_VID_DEC_ERR;

// 把七个原值拆成字段，填 Out。Raw 按 0x384 起的次序给出
static __inline void
RkgVidDecErrDecode (const uint32_t *Raw, RKG_VID_DEC_ERR *Out)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
    Out->Raw[I] = Raw[I];
  }
  Out->FrameError  = Raw[0] & 0x1u;
  Out->StrmdDetect = (Raw[0] >> 1) & 0x1u;
  Out->StrmdStatus = Raw[1] & 0x0FFFFFFFu;
  Out->ColmvRefIdx = Raw[2] & 0xFu;
  Out->ErrMbX      = Raw[3] & 0xFFFu;
  Out->ErrMbY      = (Raw[3] >> 16) & 0xFFFu;
  Out->SliceCount  = Raw[5] & 0x01FFFFFFu;
  Out->ErrMbCount  = Raw[6];
}

// 判定名（日志行里写它）
static __inline const char *
RkgVidJobVerdictName (uint32_t Verdict)
{
  switch (Verdict) {
  case RKG_VID_JOB_NONE:    return "none";
  case RKG_VID_JOB_DONE:    return "done";
  case RKG_VID_JOB_FAIL:    return "fail";
  case RKG_VID_JOB_TIMEOUT: return "timeout";
  case RKG_VID_JOB_FAULT:   return "page fault";
  default:                  return "?";
  }
}

// 完成行（"vdec: job N done (…)"）写不写。Nth 是本引擎第几个完成（从 1 起），First 是限次。
//   前 First 个完成各写一行，之后不写：正常解码每帧一行会占满日志。
//   例外：本引擎上一个完成的作业判为失败、超时或页错误（PrevVerdict）时，这一个完成行照写。它带写表条数、耗时与
//   解码核状态字，是故障与引擎复位之后下一个作业有没有照常执行的读数；故障行本身不限次，这一行与它同量。
static __inline uint32_t
RkgVidJobDoneLogs (uint32_t Nth, uint32_t First, uint32_t PrevVerdict)
{
  if (Nth <= First) {
    return 1u;
  }
  return (PrevVerdict == RKG_VID_JOB_FAIL || PrevVerdict == RKG_VID_JOB_TIMEOUT || PrevVerdict == RKG_VID_JOB_FAULT) ? 1u : 0u;
}

// 启动作业之前的五道判定（design.md 的"启动作业"与并发一节）。顺序固定：先看"视频在运行"与"标为失效"，再看要不要
//   复位，再看队列有没有作业，最后看进程有没有影子目录。"标为失效"与"没有在运行"分成两档：两者的处理相同（一笔寄存器
//   都不写），日志不同——板上一行 "video not running" 会让人去查上电链，而实际是复位失败判死。
//   第一道排在最前：视频关闭时启动作业会写断电单元的寄存器，而寄存器访问只允许在"视频在运行"为真时发生。
//   第四道拒绝写 0：DTE_ADDR 写 0 等于打开分页却指向物理 0，单元会按地址 0 访存。
#define RKG_VID_JOB_GO_OK         0u   // 可以启动
#define RKG_VID_JOB_GO_NOTRUNNING 1u   // "视频在运行"为假：一笔寄存器都不读
#define RKG_VID_JOB_GO_BROKEN     2u   // 视频标为失效（上电链、复位或整卡复位失败）：单元停在哪里不知道，同样不写
#define RKG_VID_JOB_GO_BLOCKED    3u   // 上一个作业有错误位或页错误，等复位：不再启动
#define RKG_VID_JOB_GO_IDLE       4u   // 队列里没有要执行的作业
#define RKG_VID_JOB_GO_NODIR      5u   // 进程的影子目录没有建立（VidShadPa = 0）
#define RKG_VID_JOB_GO_TOTAL      6u

// 在途作业数的最大值：入队之后的队列深度 Depth（InterlockedIncrement 的返回值）比记下的最大值 Max 大时返回 Depth，
//   否则返回 Max。Depth 为负（计数出错，不该出现）按 0 处理，最大值不因此改变。
static __inline uint32_t
RkgVidInflightMaxNext (uint32_t Max, int32_t Depth)
{
  uint32_t D = (Depth > 0) ? (uint32_t)Depth : 0u;

  return (D > Max) ? D : Max;
}

static __inline uint32_t
RkgVidJobStartCheck (uint32_t Running, uint32_t Broken, uint32_t Blocked, uint32_t HaveJob, uint64_t ShadPa)
{
  if (Running == 0u) {
    return RKG_VID_JOB_GO_NOTRUNNING;
  }
  if (Broken != 0u) {
    return RKG_VID_JOB_GO_BROKEN;
  }
  if (Blocked != 0u) {
    return RKG_VID_JOB_GO_BLOCKED;
  }
  if (HaveJob == 0u) {
    return RKG_VID_JOB_GO_IDLE;
  }
  if (ShadPa == 0ull) {
    return RKG_VID_JOB_GO_NODIR;
  }
  return RKG_VID_JOB_GO_OK;
}

// 判定名（拒绝启动的原因行里写它）。第 5 道按引擎给出名称：vdec0 与编码核 0 的目录写在 DTE_ADDR（0x700/0x740 与
//   编码的两组 0x00/0x40），AV1 的 VSI 目录写在 PTA（0x38C）。引擎 0 与引擎 1 的行文逐字不变
static __inline const char *
RkgVidJobGoName (uint32_t Go, uint32_t EngIx)
{
  switch (Go) {
  case RKG_VID_JOB_GO_OK:         return "ok";
  case RKG_VID_JOB_GO_NOTRUNNING: return "video not running";
  case RKG_VID_JOB_GO_BROKEN:     return "the video unit is marked broken";
  case RKG_VID_JOB_GO_BLOCKED:    return "waiting for the engine reset";
  case RKG_VID_JOB_GO_IDLE:       return "queue empty";
  case RKG_VID_JOB_GO_NODIR:      return (EngIx == 1u)   /* 1 = AV1，见本文件末尾的 RKG_VID_ENGINE_* */
                                         ? "no vsi page directory (writing 0 to PTA (0x38C) would open paging at "
                                           "physical address 0)"
                                         : "no shadow page directory (writing 0 to DTE_ADDR would open paging at "
                                           "physical address 0)";
  default:                        return "?";
  }
}

// 清队列与"正在写寄存器的那一次启动"的关系（docs\video\engine\jobs\design.md 的"下电与进程销毁时的清队列"）。启动在
//   VidJobLock 之外写寄存器，读的是它自己那个作业里的写表副本；清队列要释放的作业若正被它读着，就是释放后使用。
//   输入：StartRef 是正在写寄存器的启动数（VidJobStartRef，正常为 0 或 1），All 为非 0 时清整个队列（下电、上电、复位），
//   StartKey 是那一次启动所属进程的归属键（VidJobStartVmSeq：进程 VM 的 RKG_VM.Seq），Key 是按进程清时被销毁进程的
//   归属键。归属键不用进程号：虚拟机的全部进程在宿主上共用 vmmem 的进程号。三种结论：
//   没有启动在写——直接清；按进程清、启动属于别的进程——不等、不标记复位：那个作业不在本次范围里，不会被摘下或释放，
//   它写进 DTE_ADDR 的也是它自己进程的影子目录，与被销毁的进程无关；其余——等它写完再清：整队清时它的作业一定在范围里，
//   属于被销毁的进程时它正把该进程的影子目录写进 DTE_ADDR，计数大于 1（不应出现）时不知道是哪个进程，按最保守的处理。
//   等待不设上限：一次启动的时长有上限（切换页目录的轮询超时两组合计 180 ms，加至多 394 笔寄存器写），固定的短上限
//   只会在启动偏慢时误判。
#define RKG_VID_PURGE_GO          0u   // 没有启动在写寄存器：直接清
#define RKG_VID_PURGE_OTHER       1u   // 启动属于别的进程：不等，直接清被销毁进程的作业
#define RKG_VID_PURGE_WAIT        2u   // 启动在本次范围里：等它写完再清

static __inline uint32_t
RkgVidPurgeStartPlan (uint32_t StartRef, uint32_t All, uint64_t StartKey, uint64_t Key)
{
  if (StartRef == 0u) {
    return RKG_VID_PURGE_GO;
  }
  if ((All == 0u) && (StartRef == 1u) && (StartKey != Key)) {
    return RKG_VID_PURGE_OTHER;
  }
  return RKG_VID_PURGE_WAIT;
}
// 清队列时一个作业在不在本次范围里：整队清（All 非 0）时都在；按进程清时只看归属键（作业提交进程 VM 的 RKG_VM.Seq）
//   与被销毁进程的归属键是否相同。归属键不用进程号：虚拟机的全部进程在宿主上共用 vmmem 的进程号，按进程号认会把同一台
//   虚拟机里别的来宾的作业一并清掉。键 0 表示作业不属于任何进程，只有整队清会清它。
static __inline uint32_t
RkgVidJobInPurge (uint32_t All, uint64_t JobKey, uint64_t Key)
{
  return ((All != 0u) || (JobKey == Key)) ? 1u : 0u;
}

// 失败作业的写表补写（docs\video\engine\jobs\reference.md）。作业开始不逐笔写日志：vdec0 一次启动最多 394 笔，
//   逐笔写行并落盘时一次启动要数百毫秒，清队列等启动写完也要等这么久。作业失败之后（错误位、硬件超时、软件超时、
//   页错误、切换页目录失败）驱动从作业里的写表副本按 RkgVidJobStep 的次序把第二段的全部笔补写一次，三个引擎同一写法，
//   每行 RKG_VID_JOB_DUMP_PER_LINE 笔，步号从 1 起，一笔的写法与寄存器写入的次序都与启动时相同：
//     "steps <首>-<末>/<总笔数>: [0x<窗口偏移>] <- 0x<写值>, ..., barrier, [0x128] <- 0x00000001"
//   窗口偏移按十六进制小写、不补 0，写值补足 8 位，屏障那一笔写 "barrier"，延时那一笔写 "delay <微秒> us"，跳过笔写
//   "skip [0x<窗口偏移>] 0x<条目的值>"（一笔至多 30 字符，8 笔仍在行缓冲之内）。本段只生成
//   文字，行首的 "vdec: job <栅栏号> " 与日志级别由调用者加；不写日志、不分配内存。
#define RKG_VID_JOB_DUMP_PER_LINE 8u
// 一行正文的缓冲（含结尾 0）：一笔至多 30 字符（跳过笔 "skip [0x" + 8 位 + "] 0x" + 8 位 + ", "；写入笔
//   "[0x" + 8 位 + "] <- 0x" + 8 位 + ", " 是 28 字符），8 笔 240 字符，加至多 40 字符的 "steps <首>-<末>/<总笔数>: "
//   共 280 字符。日志一行的上限是 512 字节（时间前缀约 17 字节，"vdec: job <栅栏号> " 至多 21 字节）
#define RKG_VID_JOB_DUMP_LINE_MAX 320u

// 补写一张写表要多少行：总笔数按每行 RKG_VID_JOB_DUMP_PER_LINE 笔向上取整（vdec0 空写表 10 笔是 2 行，164 条 174 笔是
//   22 行，384 条 394 笔是 50 行）
static __inline uint32_t
RkgVidJobDumpLines (const RKG_VID_JOB_DESC *D, uint32_t Count)
{
  return (RkgVidJobSteps(D, Count) + RKG_VID_JOB_DUMP_PER_LINE - 1u) / RKG_VID_JOB_DUMP_PER_LINE;
}

// 往 Buf 的第 At 个字符起追加字符串，返回追加之后的位置。放不下（要给结尾 0 留一个字符）时返回 Cap，之后的追加都不再写
static __inline uint32_t
RkgVidTxtStr (char *Buf, uint32_t Cap, uint32_t At, const char *S)
{
  for (; *S != '\0'; S++) {
    if (At + 1u >= Cap) {
      return Cap;
    }
    Buf[At++] = *S;
  }
  return At;
}

// 追加一个无符号数：Base 为 10 或 16（十六进制用小写），不足 MinDigits 位时前面补 0。放不下时同上返回 Cap
static __inline uint32_t
RkgVidTxtNum (char *Buf, uint32_t Cap, uint32_t At, uint32_t V, uint32_t Base, uint32_t MinDigits)
{
  char     D[12];
  uint32_t N = 0u;

  do {
    uint32_t R = V % Base;

    D[N++] = (char)((R < 10u) ? ((uint32_t)'0' + R) : ((uint32_t)'a' + R - 10u));
    V /= Base;
  } while (((V != 0u) || (N < MinDigits)) && (N < (uint32_t)sizeof(D)));
  while (N != 0u) {
    if (At + 1u >= Cap) {
      return Cap;
    }
    Buf[At++] = D[--N];
  }
  return At;
}

// 生成补写的第 Line 行（从 0 起）的正文，写进 Buf（Cap 个字符，含结尾 0）。D、Ent 与 Count 同 RkgVidJobStep。
//   返回正文的字符数（不含结尾 0）；0 = 行号越界或缓冲放不下（此时 Buf 是空串）
static __inline uint32_t
RkgVidJobDumpLine (const RKG_VID_JOB_DESC *D, uint32_t Line, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, char *Buf,
                   uint32_t Cap)
{
  RKG_VID_JOB_STEP St;
  uint32_t         Total = RkgVidJobSteps(D, Count);
  uint32_t         First;
  uint32_t         Last;
  uint32_t         I;
  uint32_t         At = 0u;

  if ((Buf == NULL) || (Cap == 0u)) {
    return 0u;
  }
  Buf[0] = '\0';
  if (Line >= RkgVidJobDumpLines(D, Count)) {
    return 0u;
  }
  First = Line * RKG_VID_JOB_DUMP_PER_LINE;
  Last = First + RKG_VID_JOB_DUMP_PER_LINE;
  if (Last > Total) {
    Last = Total;
  }
  At = RkgVidTxtStr(Buf, Cap, At, "steps ");
  At = RkgVidTxtNum(Buf, Cap, At, First + 1u, 10u, 1u);
  At = RkgVidTxtStr(Buf, Cap, At, "-");
  At = RkgVidTxtNum(Buf, Cap, At, Last, 10u, 1u);
  At = RkgVidTxtStr(Buf, Cap, At, "/");
  At = RkgVidTxtNum(Buf, Cap, At, Total, 10u, 1u);
  At = RkgVidTxtStr(Buf, Cap, At, ":");
  for (I = First; I < Last; I++) {
    At = RkgVidTxtStr(Buf, Cap, At, (I == First) ? " " : ", ");
    (void)RkgVidJobStep(D, I, Ent, Count, &St);
    if (St.Kind == RKG_VID_JOB_ST_BARRIER) {
      At = RkgVidTxtStr(Buf, Cap, At, "barrier");
      continue;
    }
    if (St.Kind == RKG_VID_JOB_ST_DELAY) {
      At = RkgVidTxtStr(Buf, Cap, At, "delay ");
      At = RkgVidTxtNum(Buf, Cap, At, St.Val, 10u, 1u);
      At = RkgVidTxtStr(Buf, Cap, At, " us");
      continue;
    }
    if (St.Kind == RKG_VID_JOB_ST_SKIP) {
      // 跳过笔：写出没有写进去的那一条，它的值并进了启动笔
      At = RkgVidTxtStr(Buf, Cap, At, "skip [0x");
      At = RkgVidTxtNum(Buf, Cap, At, St.Off, 16u, 1u);
      At = RkgVidTxtStr(Buf, Cap, At, "] 0x");
      At = RkgVidTxtNum(Buf, Cap, At, St.Val, 16u, 8u);
      continue;
    }
    At = RkgVidTxtStr(Buf, Cap, At, "[0x");
    At = RkgVidTxtNum(Buf, Cap, At, St.Off, 16u, 1u);
    At = RkgVidTxtStr(Buf, Cap, At, "] <- 0x");
    At = RkgVidTxtNum(Buf, Cap, At, St.Val, 16u, 8u);
  }
  if (At >= Cap) {
    Buf[0] = '\0';
    return 0u;
  }
  Buf[At] = '\0';
  return At;
}

// ---- 影子页表（VID-MMU-SHAD）：范围判定、槽号换算、同步计划与同步引擎 --------------------------------------------------
// 按 docs\video\iommu\shadow-tables\{design,reference}.md：每进程一张 1024 项的目录（一张目录覆盖 4 GiB），页表页
//   1024 项、每项映射 4 KiB，按需分配。影子只同步同时满足三条的映射：4 GiB 以下、不在本进程的内核预留区、
//   小于 0xFFE00000（最上面 2 MiB 由 SRAM 行缓冲的两个窗口占用，见 video_rcb_calc.h；同步与清除都不碰这一段）。
// 表格式两种：vdec0 的第 2 版（RKG_VID_SHAD_FMT_V2，默认）与 AV1 的 VSI 1.2（RKG_VID_SHAD_FMT_VSI）。叶级与上级
//   写入按格式调第 2 版的 RkgVidMmuEnt 或 video_vsi_calc.h 的 RkgVidVsiPte / RkgVidVsiDte；VSI 的页表页必须走
//   4 GiB 以下的取页回调——目录项只存 32 位，页表页 ≥ 4 GiB 时那一项不写、经 RKG_VID_SHAD_RES 计数并记下原因。
// 地址范围的后两条由作业校验的第 7 步与本段共用（video_wtab.h 的 RkgVidShadTopOk / RkgVidShadResvOk），同一地址
//   在提交时判为合法、在执行时却没有映射，会让用户态无法理解失败的原因。
// 本段只算：影子表页与 GPU 页表的访问都经调用者给的回调（RKG_VID_SHAD_OPS），不写日志、不分配内存——表页由调用者
//   分配，日志由调用者按返回的 RKG_VID_SHAD_RES 写。主机单测直接包含本文件，用模拟回调运行同一份代码。
// 两个头互相引用（本文件这里 include video_vsi_calc.h，它把 include video_calc.h 放在编码一节之后）：编码的定义
//   先于本节、步骤表的执行器类型先于它的步骤表，无论哪个头先被包含都成立。改两个头时保持这个次序。
#include "video_vsi_calc.h"

#define RKG_VID_SHAD_DIR_SHIFT    22u                            // 目录项的下标位：4 KiB << 10 = 4 MiB 一段
#define RKG_VID_SHAD_PAGE_SHIFT   12u
#define RKG_VID_SHAD_PAGE         0x1000ull                      // 一页 4 KiB
#define RKG_VID_SHAD_DIR_ENTRIES  1024u                          // 目录项数：一张目录覆盖 4 GiB / 4 MiB
#define RKG_VID_SHAD_PT_ENTRIES   1024u                          // 一张页表页的项数
#define RKG_VID_SHAD_PT_SPAN      (RKG_VID_SHAD_PT_ENTRIES * RKG_VID_SHAD_PAGE)    // 一张页表页覆盖 4 MiB
#define RKG_VID_SHAD_LIMIT        0x100000000ull                 // 4 GiB：目录覆盖到这里
#define RKG_VID_SHAD_TOP          0xFFE00000ull                  // 最上面 2 MiB 留给 SRAM 行缓冲
#define RKG_VID_SHAD_GPU_ENTRIES  512u                           // GPU 页表每级 512 项（9 位下标）
#define RKG_VID_SHAD_GPU_LEVELS   4u                             // GPU 页表四级：根、1 GiB、2 MiB、叶

// 表格式。两种格式的两级下标相同（[31:22] 目录、[21:12] 页表项），差别在页表项的高 8 位与目录项能存的宽度：
//   V2（第 2 版）：页表项把 40 位物理地址拆成三个半字节（[11:8] 放 [35:32]、[7:4] 放 [39:36]），属性位 bit0 有效、
//     bit1 可读、bit2 可写；目录项与页表项用同一编码，能表示 40 位。
//   VSI（AV1 的 Verisilicon IOMMU 1.2）：页表项把 [39:32] 合成一个半字节放 [11:4]，属性位只有 bit0 有效与 bit2
//     可写（没有可读位）；目录项只存 32 位，页表页 ≥ 4 GiB 时编不出。
//   编码依据：docs\video\iommu\vsi-iommu\design.md 的"表项编码"与 rk-iommu\design.md 的对应一节。
#define RKG_VID_SHAD_FMT_V2       0u
#define RKG_VID_SHAD_FMT_VSI      1u

// GPU 页表描述符（LPAE，8 字节）：低 2 位 = 3 表示表描述符，或在叶表里表示页描述符；输出地址在 [47:12]。
//   与 driver\mcupt.h 的 MCUPT_DESC_TABLE / MCUPT_PA_MASK 同值。本文件不引内核头（主机单测直接包含），vmmu.c 另用
//   C_ASSERT 核对两份相同。
#define RKG_VID_SHAD_DESC_TYPE    0x3ull
#define RKG_VID_SHAD_DESC_PA      0x0000FFFFFFFFF000ull

// 一条表项在影子页表里的位置：目录下标与页表下标
typedef struct _RKG_VID_SHAD_SLOT {
  uint32_t Dir;      // (Va >> 22) & 0x3FF
  uint32_t Pte;      // (Va >> 12) & 0x3FF
  uint32_t Ok;       // 1 = Va 落在 4 GiB 以下，两个下标有效
} RKG_VID_SHAD_SLOT;

// 一段叶级写入要同步的连续页：预留区把范围切成前后两段，各自连续。Index 相对于本次写入的首项
#define RKG_VID_SHAD_PARTS        2u
typedef struct _RKG_VID_SHAD_PART {
  uint32_t Index;
  uint32_t Count;
} RKG_VID_SHAD_PART;

typedef struct _RKG_VID_SHAD_PLAN {
  uint32_t         Parts;                          // 0～2
  RKG_VID_SHAD_PART Part[RKG_VID_SHAD_PARTS];
  uint32_t         Clipped;                        // 1 = 范围越过 0xFFE00000 或 4 GiB，已截断
} RKG_VID_SHAD_PLAN;

// 小于 0xFFE00000 与不在预留区这两条（RkgVidShadTopOk、RkgVidShadResvOk）在 video_wtab.h，作业校验与影子页表共用；
//   两处的上限是同一个值
RKGPU_W_STATIC_ASSERT(RKG_VID_SHAD_TOP == (uint64_t)RKG_VID_VALID_IOVA_LIMIT,
                      "the shadow table and the write-table check use the same address limit");

// 三条范围条件：1 = 这个 GPU VA 进影子页表
static __inline uint32_t
RkgVidShadAllow (uint64_t Va, uint64_t ResvStart, uint64_t ResvSize)
{
  if (Va >= RKG_VID_SHAD_LIMIT) {
    return 0u;                                     // 一张目录只覆盖 4 GiB
  }
  if (RkgVidShadTopOk(Va) == 0u) {
    return 0u;
  }
  return RkgVidShadResvOk(Va, ResvStart, ResvSize);
}

// 一个 GPU VA 在影子页表里的位置
static __inline RKG_VID_SHAD_SLOT
RkgVidShadSlot (uint64_t Va)
{
  RKG_VID_SHAD_SLOT S;

  S.Ok = (Va < RKG_VID_SHAD_LIMIT) ? 1u : 0u;
  S.Dir = (uint32_t)((Va >> RKG_VID_SHAD_DIR_SHIFT) & (RKG_VID_SHAD_DIR_ENTRIES - 1u));
  S.Pte = (uint32_t)((Va >> RKG_VID_SHAD_PAGE_SHIFT) & (RKG_VID_SHAD_PT_ENTRIES - 1u));
  return S;
}

// 一段叶级写入要同步哪几段。Count 是记录的项数，每项 4 KiB；范围越过 0xFFE00000 或 4 GiB 时截断并置 Clipped。
//   返回 Plan->Parts。
static __inline uint32_t
RkgVidShadPlan (uint64_t FirstVa, uint32_t Count, uint64_t ResvStart, uint64_t ResvSize, RKG_VID_SHAD_PLAN *Plan)
{
  uint32_t N = Count;
  uint32_t I;
  uint32_t Clipped = 0u;

  Plan->Parts = 0u;
  Plan->Clipped = 0u;
  Plan->Part[0].Index = 0u;
  Plan->Part[0].Count = 0u;
  Plan->Part[1].Index = 0u;
  Plan->Part[1].Count = 0u;
  if (Count == 0u) {
    return 0u;
  }
  if (FirstVa >= RKG_VID_SHAD_TOP) {
    Plan->Clipped = 1u;                            // 整段都在最上面 2 MiB 或 4 GiB 以上
    return 0u;
  }
  if (FirstVa + (uint64_t)N * RKG_VID_SHAD_PAGE > RKG_VID_SHAD_TOP) {
    N = (uint32_t)((RKG_VID_SHAD_TOP - FirstVa) / RKG_VID_SHAD_PAGE);
    Clipped = 1u;
  }
  for (I = 0u; I < N; I++) {
    if (RkgVidShadAllow(FirstVa + (uint64_t)I * RKG_VID_SHAD_PAGE, ResvStart, ResvSize) == 0u) {
      continue;                                    // 不同步的页把范围切开，下一段从后面重新起
    }
    if (Plan->Parts != 0u &&
        Plan->Part[Plan->Parts - 1u].Index + Plan->Part[Plan->Parts - 1u].Count == I) {
      Plan->Part[Plan->Parts - 1u].Count++;
      continue;
    }
    if (Plan->Parts == RKG_VID_SHAD_PARTS) {
      Clipped = 1u;                                // 两条界限只切出两段，防御
      break;
    }
    Plan->Part[Plan->Parts].Index = I;
    Plan->Part[Plan->Parts].Count = 1u;
    Plan->Parts++;
  }
  Plan->Clipped = Clipped;
  return Plan->Parts;
}

// 记录的首项地址与该级表内的起始下标是否自洽：GPU 页表的下标是 (Va >> (12 + 9 × Level)) & 0x1FF。
//   不一致时按首项地址定位与按起始下标定位会写到不同的项，整条跳过（GPU 页表执行路径对预留区有同款防御）。
static __inline uint32_t
RkgVidShadIdxOk (uint64_t FirstVa, uint32_t Level, uint32_t StartIndex)
{
  if (Level >= RKG_VID_SHAD_GPU_LEVELS) {
    return 0u;
  }
  return (((FirstVa >> (RKG_VID_SHAD_PAGE_SHIFT + 9u * Level)) & (RKG_VID_SHAD_GPU_ENTRIES - 1u)) ==
          (uint64_t)StartIndex) ? 1u : 0u;
}

// 一次同步的结果（调用者据此写日志：前几项是页数，后几项是失败的位置与"整条跳过"的标记）
typedef struct _RKG_VID_SHAD_RES {
  uint32_t Pages;          // 写进影子的有效页数
  uint32_t Cleared;        // 清成 0 的项数
  uint32_t Walked;         // 重走处理过的页数（含按不映射处理的）
  uint32_t ReadFail;       // 按物理地址读表失败的次数
  uint32_t PageFail;       // 页表页分配失败的次数
  uint32_t PageHigh;       // 分配到的页表页 ≥ 4 GiB、编不进目录项的次数（只有 VSI 格式会出现）
  uint32_t Mismatch;       // 1 = 首项地址与起始下标不一致，整条跳过
  uint32_t Clipped;        // 1 = 范围被截断
  uint32_t NoRoot;         // 1 = 根表物理地址未知，首次填充跳过
  uint64_t ReadFailPa;     // 第一次读失败的表页物理地址
  uint64_t PageFailVa;     // 第一次分配失败时正在写的 GPU VA
  int32_t  PageFailSt;     // 第一次分配失败的返回码（NTSTATUS；只有 PageFail 非 0 时有意义）
  uint64_t PageHighPa;     // 第一次编不进目录项的页表页物理地址（只有 PageHigh 非 0 时有意义）
  uint64_t PageHighVa;     // 第一次编不进目录项时正在写的 GPU VA
} RKG_VID_SHAD_RES;

// 三个回调：分配与释放一张影子表页（4 KiB，已清零）、按物理地址读一张 GPU 页表（4 KiB，512 个 8 字节描述符）。
//   主机单测用模拟表替换 TableRead，vmmu.c 接表页缓存、MmCopyMemory 与物理内存表。分配失败时把返回码写进 *Status
//   （日志要写出原因），成功时不写。
typedef struct _RKG_VID_SHAD_OPS {
  void     *Ctx;
  uint32_t (*PageAlloc)(void *Ctx, volatile uint32_t **Cpu, uint64_t *Pa, int32_t *Status);   // 1 = 成功
  void     (*PageFree)(void *Ctx, volatile uint32_t *Cpu, uint64_t Pa);
  uint32_t (*TableRead)(void *Ctx, uint64_t Pa, void *Buf);                                   // 1 = 读到整张表
} RKG_VID_SHAD_OPS;

// 影子页表对象（每进程一个）：目录页一张、页表页按需，走表时每级一张 4 KiB 缓冲。
//   目录项指向页表页的表描述符在页表页分配时写一次；清空只清页表项，页表页留着供再次分配。
//   目录与页表页来自表页缓存，是写合并映射：只用对齐的 32 位 volatile 写（与 render.h 的 LeafCpu、KmdL1Cpu
//   同一约定，整片清零也不交给 memset——它可能合成 16 字节存储）。累计计数（Shad*）在 GPU_VIDEO，本对象只留
//   一次同步要用的状态；一次同步的数字由 RKG_VID_SHAD_RES 带回给调用者。
typedef struct _RKG_VID_SHAD {
  volatile uint32_t *Dir;                                  // 目录页（1024 项，4 KiB）
  uint64_t           DirPa;                                // 目录的物理地址（V2 写进 DTE_ADDR，VSI 写进 PTA[0]）
  volatile uint32_t *Pt[RKG_VID_SHAD_DIR_ENTRIES];         // 页表页，NULL = 还没分配
  uint64_t           PtPa[RKG_VID_SHAD_DIR_ENTRIES];
  uint64_t           Buf[RKG_VID_SHAD_GPU_LEVELS][RKG_VID_SHAD_GPU_ENTRIES];   // 走表缓冲（每级一张 4 KiB）
  RKG_VID_SHAD_OPS   Ops;
  // 清掉一项时的通知（NULL = 不清 TLB）：表项写成 0 之后调用，Va 是那一页的首地址。vmmu.c 在这里攒批、按 IOVA
  //   清正在用这份影子的单元的 TLB；本引擎不写日志、不分配、不取锁
  void             (*Zap) (void *Ctx, uint64_t Va);
  void              *ZapCtx;
  uint32_t           Fmt;          // RKG_VID_SHAD_FMT_V2 / RKG_VID_SHAD_FMT_VSI：决定表项与目录项的编码
  uint32_t           PtCount;      // 已分配的页表页数（释放时按它写日志）
} RKG_VID_SHAD;

// 一个进程最多两份影子页表：vdec0 的第 2 版与 AV1 的 VSI。两种格式的两级下标与范围条件相同，分页记录是同一份
//   GPU 页表的改写，因此钩子对存在的每一份各同步一次；释放同样按这一份清单逐份还页。次序固定：第 2 版在前、
//   VSI 在后（vdec0 的日志行因此排在前面，与只有第 2 版时逐字相同）。本函数只排序，不碰表页。
#define RKG_VID_SHAD_SET_V2       0u     // 第 2 版（vdec0）
#define RKG_VID_SHAD_SET_VSI      1u     // VSI 1.2（AV1）
#define RKG_VID_SHAD_SETS         2u

typedef struct _RKG_VID_SHAD_SET_PLAN {
  uint32_t Count;                        // 0～2：这次要处理的份数
  uint32_t Set[RKG_VID_SHAD_SETS];       // 按处理次序的份（RKG_VID_SHAD_SET_*）
} RKG_VID_SHAD_SET_PLAN;

static __inline RKG_VID_SHAD_SET_PLAN
RkgVidShadSetPlan (uint32_t HaveV2, uint32_t HaveVsi)
{
  RKG_VID_SHAD_SET_PLAN P;

  P.Count = 0u;
  P.Set[0] = RKG_VID_SHAD_SET_V2;
  P.Set[1] = RKG_VID_SHAD_SET_V2;
  if (HaveV2 != 0u) {
    P.Set[P.Count] = RKG_VID_SHAD_SET_V2;
    P.Count++;
  }
  if (HaveVsi != 0u) {
    P.Set[P.Count] = RKG_VID_SHAD_SET_VSI;
    P.Count++;
  }
  return P;
}

// 释放一份影子的步骤：先逐张还页表页，再还目录页；VSI 的影子最后还 PTA 页（PTA 页由 0x38C 指向，PTA[0]
//   指向目录，所以排在目录之后）。第 2 版的影子没有 PTA 页，只有前两步。
#define RKG_VID_SHAD_STEP_PT    0u     // 还全部页表页（逐张）
#define RKG_VID_SHAD_STEP_DIR   1u     // 还目录页
#define RKG_VID_SHAD_STEP_PTA   2u     // 还 PTA 页（只有 VSI 的影子有）
#define RKG_VID_SHAD_STEPS      3u     // 上面三种步骤的数目

// 释放次序表：每一步作用于哪一份影子、还哪一页。vmmu.c 的释放循环逐步执行这张表，次序只在这里定义；
//   主机自测核对同一张表，不再复制释放循环。
typedef struct _RKG_VID_SHAD_REL_PLAN {
  uint32_t Count;                                         // 步骤数：没有影子 0，第 2 版 2，VSI 3，两份 5
  uint32_t Set[RKG_VID_SHAD_SETS * RKG_VID_SHAD_STEPS];    // 每一步的份（RKG_VID_SHAD_SET_*）
  uint32_t Stage[RKG_VID_SHAD_SETS * RKG_VID_SHAD_STEPS];  // 每一步的动作（RKG_VID_SHAD_STEP_*）
} RKG_VID_SHAD_REL_PLAN;

static __inline RKG_VID_SHAD_REL_PLAN
RkgVidShadRelPlan (uint32_t HaveV2, uint32_t HaveVsi)
{
  RKG_VID_SHAD_REL_PLAN  R;
  RKG_VID_SHAD_SET_PLAN  S = RkgVidShadSetPlan(HaveV2, HaveVsi);
  uint32_t               I;

  for (I = 0u; I < RKG_VID_SHAD_SETS * RKG_VID_SHAD_STEPS; I++) {
    R.Set[I] = 0u;
    R.Stage[I] = 0u;
  }
  R.Count = 0u;
  for (I = 0u; I < S.Count; I++) {
    R.Set[R.Count] = S.Set[I];
    R.Stage[R.Count] = RKG_VID_SHAD_STEP_PT;
    R.Count++;
    R.Set[R.Count] = S.Set[I];
    R.Stage[R.Count] = RKG_VID_SHAD_STEP_DIR;
    R.Count++;
    if (S.Set[I] == RKG_VID_SHAD_SET_VSI) {
      R.Set[R.Count] = S.Set[I];
      R.Stage[R.Count] = RKG_VID_SHAD_STEP_PTA;
      R.Count++;
    }
  }
  return R;
}

// 执行释放次序表的一步：还全部页表页、还目录页或还 PTA 页。Pta 指向外壳里的 PTA 页字段（第 2 版的影子为 NULL，
//   也没有 PTA 步）；PtaPa 是那张 PTA 页的物理地址。每还一张页表页，*Freed 加一。调用者按 RkgVidShadRelPlan 的
//   步骤逐个调用，次序只由那张表决定。
static __inline void
RkgVidShadFreeStep (RKG_VID_SHAD *S, volatile uint32_t **Pta, uint64_t PtaPa, uint32_t Stage, uint32_t *Freed)
{
  uint32_t D;

  switch (Stage) {
  case RKG_VID_SHAD_STEP_PT:
    for (D = 0u; D < RKG_VID_SHAD_DIR_ENTRIES; D++) {
      if (S->Pt[D] != NULL) {
        S->Ops.PageFree(S->Ops.Ctx, S->Pt[D], S->PtPa[D]);
        S->Pt[D] = NULL;
        S->PtPa[D] = 0ull;
        (*Freed)++;
      }
    }
    break;
  case RKG_VID_SHAD_STEP_DIR:
    if (S->Dir != NULL) {
      S->Ops.PageFree(S->Ops.Ctx, S->Dir, S->DirPa);
      S->Dir = NULL;
    }
    break;
  case RKG_VID_SHAD_STEP_PTA:
    if (Pta != NULL && *Pta != NULL) {
      S->Ops.PageFree(S->Ops.Ctx, *Pta, PtaPa);
      *Pta = NULL;
    }
    break;
  default:
    break;
  }
}

// 一项有映射的页表项：V2 置有效、可读、可写（两位都置的理由见 design.md 的"叶级同步"）；VSI 没有可读位，
//   置有效与可写。编码调两边的编码函数（V2 在本文件，VSI 在 video_vsi_calc.h），不在这里重写。
static __inline uint32_t
RkgVidShadEnt (const RKG_VID_SHAD *S, uint64_t Pa)
{
  if (S->Fmt == RKG_VID_SHAD_FMT_VSI) {
    return RkgVidVsiPte(Pa, RKG_VID_VSI_PTE_VALID | RKG_VID_VSI_PTE_WRITE);
  }
  return RkgVidMmuEnt(Pa, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE);
}

// 指向一张页表页的目录项。V2 都能编（40 位）；VSI 的目录项只存 32 位，页表页为 0、非 4 KiB 对齐或 ≥ 4 GiB 时编不出。
//   返回 1 = *Ent 已写；0 = 编不出（调用者不写这一项、计数并记下原因）。
static __inline uint32_t
RkgVidShadDirEnt (const RKG_VID_SHAD *S, uint64_t Pa, uint32_t *Ent)
{
  if (S->Fmt == RKG_VID_SHAD_FMT_VSI) {
    return RkgVidVsiDte(Pa, Ent);
  }
  *Ent = RkgVidMmuEnt(Pa, RKG_VID_MMU_ENT_VALID);
  return 1u;
}

// 影子页表里这个 GPU VA 有没有映射：1 = 有，0 = 没有（页表页还没分配，或这一项是 0），4 GiB 以上同样是 0。
//   只读：不分配、不写表项、不通知清 TLB。32 位对齐的读是原子的，与分页钩子并发时最多读到"这一页还没写进去"。
//   用途是提交时的核对（下面的 RkgVidShadUnmapped）：单元只能按这张 4 GiB 的目录寻址，影子里没有的地址执行时读到的是
//   没有映射的页。
static __inline uint32_t
RkgVidShadMapped (const RKG_VID_SHAD *S, uint64_t Va)
{
  RKG_VID_SHAD_SLOT Slot;

  if (S == 0) {
    return 0u;
  }
  Slot = RkgVidShadSlot(Va);
  if (Slot.Ok == 0u || S->Pt[Slot.Dir] == 0) {
    return 0u;
  }
  return (S->Pt[Slot.Dir][Slot.Pte] != 0u) ? 1u : 0u;
}

// 写表里第一个"标了地址、影子里却没有映射"的条目：1 = 找到（*Idx、*Reg、*Va 已填），0 = 没有（或调用者给的影子、写表
//   为 NULL）。判定与 RkgVidValidSubmit 第 7 步同一口径（只有本格式地址表里的寄存器参与，写了 0 的那一路跳过），只是把
//   "小于 0xFFE00000、不在预留区"换成"影子里有映射"——前两条提交时就能判，这一条要看进程的影子页表，只有内核侧能判。
//   命中时这一笔就不该执行：单元读没映射的页，要么 IOMMU 页错误，要么停在那里，用户态一直等到超时也拿不到原因。
//   写 0 的地址寄存器一律跳过（不论有没有标 IOVA）：那是"这一路缓冲不用"的写法，行缓冲地址由内核在启动时换成窗口，
//   这些值的用途在提交时定不下来，跳过它不会漏掉真会读的地址。
static __inline uint32_t
RkgVidShadUnmapped (const RKG_VID_SHAD *S, uint32_t Unit, const RKG_VID_SUB_PRIV *Priv,
                    const RKG_VID_REG_ENTRY *Entry, uint32_t MaxEntries, uint32_t *Idx, uint32_t *Reg, uint32_t *Va)
{
  const RKG_VID_VALID_UNIT *U = RkgVidValidUnitOf(Unit);
  uint32_t                  I;
  uint32_t                  Count;

  if ((S == 0) || (Priv == 0) || (Entry == 0) || (U == 0) || (U->Address == 0)) {
    return 0u;
  }
  Count = (uint32_t)Priv->Count;
  if (Count > MaxEntries) {
    Count = MaxEntries;                            // 与核对同一条防御：不越界读副本里的条目数组
  }
  for (I = 0u; I < Count; I++) {
    uint32_t Rg = (uint32_t)Entry[I].Reg;

    if (U->Address((uint32_t)Priv->Format, Rg) == 0u) {
      continue;                                    // 不是地址寄存器：值不参与判定
    }
    if (Entry[I].Value == 0u) {
      continue;                                    // 地址寄存器写 0：这一路缓冲不用
    }
    if (RkgVidShadMapped(S, (uint64_t)Entry[I].Value) != 0u) {
      continue;
    }
    if (Idx != 0) {
      *Idx = I;
    }
    if (Reg != 0) {
      *Reg = Rg;
    }
    if (Va != 0) {
      *Va = Entry[I].Value;
    }
    return 1u;
  }
  return 0u;
}

// 初始化：目录页由调用者分配（已清零），三个回调由调用者填；表格式缺省为第 2 版，建 VSI 影子时由调用者把
//   Fmt 置为 RKG_VID_SHAD_FMT_VSI（页表页的取页回调同时换成 gem.c 的 4 GiB 以下入口）。累计计数在 GPU_VIDEO，
//   由调用者按每次的 RKG_VID_SHAD_RES 累加。
static __inline void
RkgVidShadInit (RKG_VID_SHAD *S, volatile uint32_t *Dir, uint64_t DirPa, const RKG_VID_SHAD_OPS *Ops)
{
  uint32_t D;

  S->Dir = Dir;
  S->DirPa = DirPa;
  for (D = 0u; D < RKG_VID_SHAD_DIR_ENTRIES; D++) {
    S->Pt[D] = 0;
    S->PtPa[D] = 0ull;
  }
  S->Ops = *Ops;
  S->Zap = 0;
  S->ZapCtx = 0;
  S->Fmt = RKG_VID_SHAD_FMT_V2;
  S->PtCount = 0u;
}

// 清掉一项之后通知调用者（vmmu.c 攒批之后按 IOVA 清 TLB）。在把表项写成 0 之后调用：单元重新走表时读到的必须
//   已经是清掉之后的项。没有通知者（主机单测、释放路径）时什么也不做
static __inline void
RkgVidShadZapNotify (RKG_VID_SHAD *S, uint64_t Va)
{
  if (S != 0 && S->Zap != 0) {
    S->Zap(S->ZapCtx, Va);
  }
}

// 一项写进影子：按 Va 定位，页表页按需分配。返回 1 = 已处理（含 4 GiB 以上而跳过），0 = 页表页分配失败或
//   分配到的页表页编不进目录项（VSI 格式、物理地址 ≥ 4 GiB：这一页还回去，目录项与页表项都不写）
static __inline uint32_t
RkgVidShadPut (RKG_VID_SHAD *S, uint64_t Va, uint32_t Ent, RKG_VID_SHAD_RES *Res)
{
  RKG_VID_SHAD_SLOT Slot = RkgVidShadSlot(Va);

  if (Slot.Ok == 0u) {
    return 1u;
  }
  if (S->Pt[Slot.Dir] == 0) {
    volatile uint32_t *Cpu = 0;
    uint64_t           Pa = 0ull;
    uint32_t           Dte = 0u;
    int32_t            St = 0;

    if (S->Ops.PageAlloc == 0 || S->Ops.PageAlloc(S->Ops.Ctx, &Cpu, &Pa, &St) == 0u || Cpu == 0) {
      Res->PageFail++;
      if (Res->PageFail == 1u) {
        Res->PageFailVa = Va;
        Res->PageFailSt = St;
      }
      return 0u;
    }
    if (RkgVidShadDirEnt(S, Pa, &Dte) == 0u) {
      /* 目录项编不出这个页表页的物理地址：这一页不能用，还回去（不还就漏一张页），目录项与页表项都不写。
         日志由调用者按 Res->PageHigh / PageHighPa / PageHighVa 写 */
      if (S->Ops.PageFree != 0) {
        S->Ops.PageFree(S->Ops.Ctx, Cpu, Pa);
      }
      Res->PageHigh++;
      if (Res->PageHigh == 1u) {
        Res->PageHighPa = Pa;
        Res->PageHighVa = Va;
      }
      return 0u;
    }
    S->Pt[Slot.Dir] = Cpu;
    S->PtPa[Slot.Dir] = Pa;
    S->PtCount++;
    S->Dir[Slot.Dir] = Dte;                          // 目录项指向这张页表页
  }
  {
    uint32_t Old = S->Pt[Slot.Dir][Slot.Pte];

    S->Pt[Slot.Dir][Slot.Pte] = Ent;
    if (Ent == 0u && Old != 0u) {
      RkgVidShadZapNotify(S, Va);                    // 这一项此前有映射：清掉之后它那一页的 TLB 行要清
    }
  }
  return 1u;
}

// 把 [Va, Va + Span) 落在 0xFFE00000 以下的影子表项清 0（页表页保留）；返回清掉的项数。
//   终点截在 RKG_VID_SHAD_TOP：最上面 2 MiB 是 SRAM 行缓冲的两个窗口，同步从不写这一段（RkgVidShadAllow 已排除），
//   清除同样不碰，否则上级项同步或复制页表项会在进程运行中把正在用的窗口清掉
static __inline uint32_t
RkgVidShadClearSpan (RKG_VID_SHAD *S, uint64_t Va, uint64_t Span, RKG_VID_SHAD_RES *Res)
{
  uint64_t End;
  uint32_t Cleared = 0u;
  uint32_t D;

  if (Va >= RKG_VID_SHAD_TOP || Span == 0ull) {
    return 0u;
  }
  End = Va + Span;
  if (End > RKG_VID_SHAD_TOP || End < Va) {
    End = RKG_VID_SHAD_TOP;
  }
  for (D = (uint32_t)(Va >> RKG_VID_SHAD_DIR_SHIFT);
       D < RKG_VID_SHAD_DIR_ENTRIES && (uint64_t)D * RKG_VID_SHAD_PT_SPAN < End; D++) {
    uint64_t           Base = (uint64_t)D * RKG_VID_SHAD_PT_SPAN;
    volatile uint32_t *Pt = S->Pt[D];
    uint32_t           First;
    uint32_t           Last;
    uint32_t           I;

    if (Pt == 0) {
      continue;                                    // 还没分配：这一段本来就没有影子项
    }
    First = (Va > Base) ? (uint32_t)((Va - Base) >> RKG_VID_SHAD_PAGE_SHIFT) : 0u;
    Last = (End >= Base + RKG_VID_SHAD_PT_SPAN) ? (RKG_VID_SHAD_PT_ENTRIES - 1u)
                                                : (uint32_t)((End - Base - 1ull) >> RKG_VID_SHAD_PAGE_SHIFT);
    for (I = First; I <= Last && I < RKG_VID_SHAD_PT_ENTRIES; I++) {
      if (Pt[I] != 0u) {
        Pt[I] = 0u;
        Cleared++;
        RkgVidShadZapNotify(S, Base + (uint64_t)I * RKG_VID_SHAD_PAGE);
      }
    }
  }
  if (Res != 0) {
    Res->Cleared += Cleared;
  }
  return Cleared;
}

// 从一张 GPU 页表起往下走到叶，把范围内的映射写进影子，范围外的清 0 或跳过。
//   Lvl 是这张表在 GPU 页表的级（3 = 根，0 = 叶表），BaseVa 是它的首项覆盖的 GPU VA，每项覆盖 4 KiB << (9 × Lvl)。
//   读失败的表按不映射处理：清掉它覆盖的范围、计数，不判整次失败。
static __inline void
RkgVidShadWalk (RKG_VID_SHAD *S, uint32_t Lvl, uint64_t TabPa, uint64_t BaseVa, uint64_t ResvStart, uint64_t ResvSize,
                RKG_VID_SHAD_RES *Res)
{
  const uint64_t *T;
  uint64_t        Span;
  uint32_t        I;

  if (Lvl >= RKG_VID_SHAD_GPU_LEVELS || BaseVa >= RKG_VID_SHAD_LIMIT) {
    return;
  }
  Span = RKG_VID_SHAD_PAGE << (9u * Lvl);
  if (S->Ops.TableRead == 0 ||
      S->Ops.TableRead(S->Ops.Ctx, TabPa, S->Buf[RKG_VID_SHAD_GPU_LEVELS - 1u - Lvl]) == 0u) {
    Res->ReadFail++;
    if (Res->ReadFail == 1u) {
      Res->ReadFailPa = TabPa;
    }
    RkgVidShadClearSpan(S, BaseVa, Span, Res);     // 读不到的表：这一段按不映射处理
    return;
  }
  T = S->Buf[RKG_VID_SHAD_GPU_LEVELS - 1u - Lvl];
  for (I = 0u; I < RKG_VID_SHAD_GPU_ENTRIES; I++) {
    uint64_t SubVa = BaseVa + (uint64_t)I * Span;
    uint64_t Desc;

    if (SubVa >= RKG_VID_SHAD_LIMIT) {
      break;                                       // 4 GiB 以上不进影子
    }
    Desc = T[I];
    if (Lvl == 0u) {
      uint32_t Ent = 0u;

      Res->Walked++;
      if (RkgVidShadAllow(SubVa, ResvStart, ResvSize) == 0u) {
        continue;                                  // 预留区与最上面 2 MiB：本就不该有影子项
      }
      if ((Desc & RKG_VID_SHAD_DESC_TYPE) == RKG_VID_SHAD_DESC_TYPE) {
        Ent = RkgVidShadEnt(S, Desc & RKG_VID_SHAD_DESC_PA);
      }
      if (RkgVidShadPut(S, SubVa, Ent, Res) != 0u) {
        if (Ent != 0u) {
          Res->Pages++;
        } else {
          Res->Cleared++;
        }
      }
    } else if ((Desc & RKG_VID_SHAD_DESC_TYPE) != RKG_VID_SHAD_DESC_TYPE) {
      RkgVidShadClearSpan(S, SubVa, Span, Res);    // 无效项或块描述符：这一段按不映射处理
    } else {
      RkgVidShadWalk(S, Lvl - 1u, Desc & RKG_VID_SHAD_DESC_PA, SubVa, ResvStart, ResvSize, Res);
    }
  }
}

// 首次填充：从根表起走一遍，只写范围内（三条条件）的映射。根表物理地址为 0 时跳过并置 NoRoot。
//   返回 1 = 走过表，0 = 没有根表。
static __inline uint32_t
RkgVidShadFill (RKG_VID_SHAD *S, uint64_t RootPa, uint64_t ResvStart, uint64_t ResvSize, RKG_VID_SHAD_RES *Res)
{
  if (RootPa == 0ull) {
    Res->NoRoot = 1u;
    return 0u;
  }
  RkgVidShadWalk(S, RKG_VID_SHAD_GPU_LEVELS - 1u, RootPa & RKG_VID_SHAD_DESC_PA, 0ull, ResvStart, ResvSize, Res);
  return 1u;
}

// 叶级同步：Tab 是刚写完的叶表，Tab[StartIndex + i] 是第 i 项的描述符（GPU 页表里已经写好的值，含预留区改写）。
//   起始下标与项数相加超过叶表的 512 项时按 512 截断并置 Clipped（防御：分页记录的生成端已拒绝这种记录）。
//   返回 1 = 已同步，0 = 首项地址与起始下标不一致（整条跳过）或入参无效。
static __inline uint32_t
RkgVidShadLeaf (RKG_VID_SHAD *S, uint64_t FirstVa, uint32_t StartIndex, uint32_t Count, const volatile uint64_t *Tab,
                uint64_t ResvStart, uint64_t ResvSize, RKG_VID_SHAD_RES *Res)
{
  RKG_VID_SHAD_PLAN Plan;
  uint32_t          P;
  uint32_t          I;
  uint32_t          Clipped = 0u;

  if (S == 0 || Res == 0 || Tab == 0 || Count == 0u) {
    return 0u;
  }
  if (RkgVidShadIdxOk(FirstVa, 0u, StartIndex) == 0u) {
    Res->Mismatch = 1u;
    return 0u;                                     // 两种定位方式得到不同的项：一个都不写
  }
  if (StartIndex >= RKG_VID_SHAD_GPU_ENTRIES) {
    return 0u;                                     // 起始下标越出叶表：没有可同步的项
  }
  if (Count > RKG_VID_SHAD_GPU_ENTRIES - StartIndex) {
    Count = RKG_VID_SHAD_GPU_ENTRIES - StartIndex;
    Clipped = 1u;                                  // 超出叶表的项直接丢掉
  }
  if (RkgVidShadPlan(FirstVa, Count, ResvStart, ResvSize, &Plan) == 0u) {
    if (Plan.Clipped != 0u) {
      Res->Clipped = 1u;
    }
    return 1u;
  }
  if (Plan.Clipped != 0u || Clipped != 0u) {
    Res->Clipped = 1u;
  }
  for (P = 0u; P < Plan.Parts; P++) {
    for (I = 0u; I < Plan.Part[P].Count; I++) {
      uint32_t Idx = Plan.Part[P].Index + I;
      uint64_t Desc = Tab[StartIndex + Idx];
      uint32_t Ent = 0u;

      if ((Desc & RKG_VID_SHAD_DESC_TYPE) == RKG_VID_SHAD_DESC_TYPE) {
        Ent = RkgVidShadEnt(S, Desc & RKG_VID_SHAD_DESC_PA);
      }
      if (RkgVidShadPut(S, FirstVa + (uint64_t)Idx * RKG_VID_SHAD_PAGE, Ent, Res) == 0u) {
        continue;
      }
      if (Ent != 0u) {
        Res->Pages++;
      } else {
        Res->Cleared++;
      }
    }
  }
  return 1u;
}

// 上级项同步（Level 1～3）：置无效的项清掉覆盖范围，置有效的项从 Ptes[i] & MCUPT_PA_MASK 起按 GPU 页表重走。
//   Tab[StartIndex + i] 是刚写进上级表的描述符。返回 1 = 已同步，0 = 整条跳过或入参无效。
static __inline uint32_t
RkgVidShadUpper (RKG_VID_SHAD *S, uint64_t FirstVa, uint32_t StartIndex, uint32_t Count, uint32_t Level,
                 const volatile uint64_t *Tab, uint64_t ResvStart, uint64_t ResvSize, RKG_VID_SHAD_RES *Res)
{
  uint64_t Span;
  uint32_t I;

  if (S == 0 || Res == 0 || Tab == 0 || Count == 0u || Level == 0u || Level >= RKG_VID_SHAD_GPU_LEVELS) {
    return 0u;
  }
  if (RkgVidShadIdxOk(FirstVa, Level, StartIndex) == 0u) {
    Res->Mismatch = 1u;
    return 0u;
  }
  Span = RKG_VID_SHAD_PAGE << (9u * Level);
  for (I = 0u; I < Count; I++) {
    uint64_t Va = FirstVa + (uint64_t)I * Span;
    uint64_t Desc = Tab[StartIndex + I];

    if (Va >= RKG_VID_SHAD_LIMIT) {
      break;
    }
    if ((Desc & RKG_VID_SHAD_DESC_TYPE) != RKG_VID_SHAD_DESC_TYPE) {
      RkgVidShadClearSpan(S, Va, Span, Res);       // 置无效：不留过期映射
      continue;
    }
    RkgVidShadWalk(S, Level - 1u, Desc & RKG_VID_SHAD_DESC_PA, Va, ResvStart, ResvSize, Res);
  }
  return 1u;
}

// 清空整张影子（只清页表项，页表页与目录项留着）。复制页表项的记录没有 VA 也没有级，定位不到槽号，
//   只能整张清空；只清 VA 小于 RKG_VID_SHAD_TOP 的项，最上面 2 MiB 的 SRAM 行缓冲窗口留着。返回清掉的项数。
static __inline uint32_t
RkgVidShadClearAll (RKG_VID_SHAD *S, RKG_VID_SHAD_RES *Res)
{
  uint32_t Cleared = 0u;
  uint32_t D;

  if (S == 0) {
    return 0u;
  }
  for (D = 0u; D < RKG_VID_SHAD_DIR_ENTRIES; D++) {
    uint64_t Base = (uint64_t)D * RKG_VID_SHAD_PT_SPAN;
    uint32_t Last;
    uint32_t I;

    if (S->Pt[D] == 0 || Base >= RKG_VID_SHAD_TOP) {
      continue;
    }
    Last = (RKG_VID_SHAD_TOP >= Base + RKG_VID_SHAD_PT_SPAN) ? (RKG_VID_SHAD_PT_ENTRIES - 1u)
                                                           : (uint32_t)((RKG_VID_SHAD_TOP - Base - 1ull) >>
                                                                        RKG_VID_SHAD_PAGE_SHIFT);
    for (I = 0u; I <= Last; I++) {
      if (S->Pt[D][I] != 0u) {
        S->Pt[D][I] = 0u;
        Cleared++;
        RkgVidShadZapNotify(S, Base + (uint64_t)I * RKG_VID_SHAD_PAGE);
      }
    }
  }
  if (Res != 0) {
    Res->Cleared += Cleared;
  }
  return Cleared;
}

// ---- 清项之后按 IOVA 清视频 IOMMU 的 TLB ------------------------------------------------------------------------------
// 影子清掉一项之后，正在用这份影子执行作业的单元可能还缓存着那一页的旧映射：系统随后可以复用这些物理页，
//   而参考把"释放之后不再访问"的义务放在用户态驱动上，没有一处说系统会等在途作业做完
//   [参考: ext-src/ms-ddi-gpuva-evict/nc-d3dumddi-pfnd3dddi_freegpuvirtualaddresscb.md:50-52]
//   [参考: ext-src/ms-ddi-gpuva-evict/nc-d3dumddi-pfnd3dddi_evictcb.md:68]，因此要在分页钩子返回之前（这条分页
//   记录报完成之前）让单元看不到旧映射。做法照主线 rk_iommu_zap_lines：对每个用这份影子的单元的每一组 IOMMU，
//   逐个 IOVA 往组内偏移 0x10 写那个 IOVA（RK_MMU_ZAP_ONE_LINE）[参考: ext-src/linux-mainline-video/drivers/iommu/
//   rockchip-iommu.c:366-371]。是否要清由 RkgVidShadZapPick 在引擎的 VidJobLock 内判定：没有在执行的作业时不清，
//   下一次作业开始时整表清 TLB。
// 本段只算：判定、攒批与写序。寄存器写在 vmmu.c（ClearSpan / Put / ClearAll 经 RKG_VID_SHAD.Zap 通知过来），
//   锁在 vdec.c 的引擎队列上。
#define RKG_VID_SHAD_ZAP_MAX      64u     // 一次持锁最多清多少个 IOVA：超过时分批，每批重新取锁、重新判定
#define RKG_VID_SHAD_ZAP_LINE     0x10u   // 组内偏移：写一个 IOVA 清它那一行（主线 RK_MMU_ZAP_ONE_LINE）
                                          //   [参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:37]

// 判定结果。取值就是计数数组的下标
#define RKG_VID_SHAD_ZAP_YES      0u      // 清：队首作业用的就是这份影子、单元在运行、组窗口已映射
#define RKG_VID_SHAD_ZAP_IDLE     1u      // 没有在执行的作业：下一次作业开始时整表清 TLB
#define RKG_VID_SHAD_ZAP_OTHER    2u      // 在执行的作业用的不是这份影子
#define RKG_VID_SHAD_ZAP_OFF      3u      // 单元不在运行（下电链清了这个标志，随后关闭分页）
#define RKG_VID_SHAD_ZAP_NOWIN    4u      // 组窗口没有映射
#define RKG_VID_SHAD_ZAP_TOTAL    5u      // 上面五种的数目（计数数组按它定长）

// 要不要清、为什么不清。Key 是这份影子的标识，与作业入队时记下的 ShadPa 同一口径：第 2 版是目录物理地址，
//   VSI 是 PTA 页物理地址。
//   判定次序固定（先判的赢）：Key 为 0 → OTHER；没有在执行的作业 → IDLE；队首作业用的不是这份影子 → OTHER；
//   单元不在运行 → OFF；组窗口没有映射 → NOWIN；否则清
static __inline uint32_t
RkgVidShadZapPick (uint32_t Busy, uint64_t HeadShadPa, uint64_t Key, uint32_t Running, uint32_t HaveWin)
{
  if (Key == 0ull) {
    return RKG_VID_SHAD_ZAP_OTHER;
  }
  if (Busy == 0u) {
    return RKG_VID_SHAD_ZAP_IDLE;
  }
  if (HeadShadPa != Key) {
    return RKG_VID_SHAD_ZAP_OTHER;
  }
  if (Running == 0u) {
    return RKG_VID_SHAD_ZAP_OFF;
  }
  if (HaveWin == 0u) {
    return RKG_VID_SHAD_ZAP_NOWIN;
  }
  return RKG_VID_SHAD_ZAP_YES;
}

// 攒批：清项时把 IOVA 交给它，满 RKG_VID_SHAD_ZAP_MAX 个就是一批；持锁清完这一批再把 Count 清 0 接着收。
//   Iova 存 32 位：影子的 IOVA 都在 4 GiB 以下（一张目录只覆盖 4 GiB），写进寄存器的也是 32 位
typedef struct _RKG_VID_SHAD_ZAP_RUN {
  uint32_t Iova[RKG_VID_SHAD_ZAP_MAX];   // 本批的 IOVA（页首地址）
  uint32_t Count;                        // 本批已收下的个数
} RKG_VID_SHAD_ZAP_RUN;

// 收一个 IOVA（按页首对齐取值）。返回 1 = 这一批满了，调用者现在清这一批；0 = 还可以接着收
static __inline uint32_t
RkgVidShadZapPush (RKG_VID_SHAD_ZAP_RUN *R, uint64_t Va)
{
  if (R->Count >= RKG_VID_SHAD_ZAP_MAX) {
    return 1u;                                     // 防御：调用者没有清就接着收
  }
  R->Iova[R->Count] = (uint32_t)(Va & ~(uint64_t)0xFFFull);
  R->Count++;
  return (R->Count == RKG_VID_SHAD_ZAP_MAX) ? 1u : 0u;
}

// 一批 IOVA 的一笔写：组优先、组内按 IOVA 先后（与主线 rk_iommu_zap_lines 的两个循环同序）。N 从 0 起，
//   共 Bank->Groups × Count 笔；N 越界时 Off 与 Iova 都为 0，调用者不再往下写
typedef struct _RKG_VID_SHAD_ZAP_WR {
  uint32_t Off;      // 窗口内偏移：组基址 + RKG_VID_SHAD_ZAP_LINE
  uint32_t Iova;     // 写进去的 IOVA
} RKG_VID_SHAD_ZAP_WR;

static __inline RKG_VID_SHAD_ZAP_WR
RkgVidShadZapWrite (const RKG_VID_MMU_BANK *Bank, const uint32_t *Iova, uint32_t Count, uint32_t N)
{
  RKG_VID_SHAD_ZAP_WR W;
  uint32_t            Group;
  uint32_t            At;

  W.Off = 0u;
  W.Iova = 0u;
  if (Bank == 0 || Iova == 0 || Count == 0u || Count > RKG_VID_SHAD_ZAP_MAX || Bank->Groups == 0u) {
    return W;
  }
  Group = N / Count;
  At = N % Count;
  if (Group >= (uint32_t)Bank->Groups) {
    return W;
  }
  W.Off = (uint32_t)Bank->Base[Group] + RKG_VID_SHAD_ZAP_LINE;
  W.Iova = Iova[At];
  return W;
}

// ---- 超时、复位与页错误（VID-ENG-RST、VID-MMU-PF） ---------------------------------------------------------------------
// 按 docs\video\engine\engine-reset\{design,reference}.md 与 docs\video\iommu\page-faults\{design,reference}.md：
//   每作业一个软件看门狗（只看启动时刻）、复位按固定顺序执行、复位期间不接受新作业、页错误归属到正在执行的作业。
//   本段只算：不写寄存器、不写日志、不计数、不分配内存，也不碰定时器与工作项（它们在 vdec.c）。

// 系统的 TDR 窗口：dxgkrnl 的 TdrDelay 缺省是 2 秒（HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers，客户端
//   与工作站同值）。它一旦先到，视频节点就被系统当作整卡挂死：系统复位、提交它的设备被置为出错，之后的 D3DKMT
//   调用读到 0x887a0005（DEVICE_REMOVED）。**驱动的每作业预算与单元看门狗都必须早于它**，因此把它写成独立常量，
//   由下面的静态断言与宿主单测守住 floor < 预算 < TDR 这个次序（VID-D12V-QUE）。
#define RKG_VID_JOB_TDR_US   (2ull * 1000ull * 1000ull)

// 每作业的超时（软件看门狗）：从启动位写完之后起算的微秒数。一帧 8K 的解码在 600 MHz 下约 10 ms 到 30 ms，1.2 秒
//   仍给出两个数量级以上的余量（engine-reset/design.md 的设计选择表按 2 秒写的余量，改短不减这一条）。
//   取 TDR 的 60%：留给定时器 DPC、复位工作项与清队列 0.8 秒的调度余量。原值是 2 秒、与 TDR 的缺省值同窗——板上
//   VID-D12V-QUE 的坏帧跑满 2.03 秒（reg032 的下限钳到 2 秒预算）之后，软件定时器与 TDR 抢同一个时刻，某一轮整卡
//   复位把设备移除了。预算必须严格小于 TDR，不能改成"相等、靠先后次序"。
#define RKG_VID_JOB_TIMEOUT_US   (1200000ull)

RKGPU_W_STATIC_ASSERT(RKG_VID_JOB_TIMEOUT_US < RKG_VID_JOB_TDR_US,
                      "the per-job software budget must stay inside the TDR window");

// 同一个预算折成 KeSetTimer 的相对时间单位：100 ns。1 µs = 10 个 100 ns，因此是微秒乘 10（不是除 10）：
//   1.2 s = 1200000 µs × 10 = 12000000。与 GPU 看门狗的写法同源：12 s 是 -10000LL * Ms（reset.c 的 RkgWatchdogStart）。
#define RKG_VID_JOB_TIMEOUT_100NS  (RKG_VID_JOB_TIMEOUT_US * 10ull)

// 一个作业是否超时：T0 是启动时刻、NowUs 是当前时刻，两者都取 GpuNowUs() 的微秒数。
//   仅比 T0：不读 0x380 的待处理位、不看中断。T0 为 0（作业尚未启动）时不超时——队列里排着但未启动的作业没有在运行，
//   复位它没有意义；NowUs 不大于 T0（时钟读数的次序被抢过一次）时也不超时。
//   返回 1 = 超过 RKG_VID_JOB_TIMEOUT_US。
static __inline uint32_t
RkgVidJobTimedOut (uint64_t T0, uint64_t NowUs)
{
  if (T0 == 0ull || NowUs <= T0) {
    return 0u;
  }
  return ((NowUs - T0) >= RKG_VID_JOB_TIMEOUT_US) ? 1u : 0u;
}

// 定时器早于预算到期时还差多少微秒（vdec.c 的 vidRstDpc 按它重新布置）：返回 0 = 已经超时或不该再布置（T0 为 0），
//   否则是剩余的微秒数。时钟读数的次序被抢过一次（NowUs 不大于 T0）时回整个预算。定时器的到期时刻由系统的时钟粒度
//   取整，可能早于布置时的预算，这时不重新布置，作业就失去了驱动侧的超时。剩余不足 1 ms 时按 1 ms 布置：更短的相对
//   时间同样按时钟粒度取整，只会让定时器连续早到几次
#define RKG_VID_JOB_REARM_MIN_US  1000ull

static __inline uint64_t
RkgVidJobTimeoutLeftUs (uint64_t T0, uint64_t NowUs)
{
  if (T0 == 0ull) {
    return 0ull;
  }
  if (NowUs <= T0) {
    return RKG_VID_JOB_TIMEOUT_US;
  }
  if ((NowUs - T0) >= RKG_VID_JOB_TIMEOUT_US) {
    return 0ull;
  }
  return ((RKG_VID_JOB_TIMEOUT_US - (NowUs - T0)) < RKG_VID_JOB_REARM_MIN_US) ? RKG_VID_JOB_REARM_MIN_US :
         (RKG_VID_JOB_TIMEOUT_US - (NowUs - T0));
}

// ---- 硬件超时（0x380 的 bit5）的归属读数（VID-ENG-RST） ------------------------------------------------
//   与上面的软件预算分开的一档：这一档不是驱动判的，是单元自己把 0x380 的 bit5（RKG_VID_JOB_ST_TIMEOUT）置起来
//   结束作业。阈值是 reg032（公共段 0x080），**内核不写它**——它在调用方给的写表里
//   [参考: docs\video\decode-regs\common\reference.md 第 1 节的 vdpu381_timeout_threshold，四档 0x00EFFFFF～0xFFFFFFFF]，
//   因此"驱动没等够"与"单元没回"只能靠三个数分开，判据是下面的 RkgVidJobTmoVerdict：实测从启动位写完之后到读到
//   bit5 的微秒数、写表里 reg032 的取值、以及本引擎自 start device 起来完成过多少作业。
//   这几个读数全部来自已经在手里的东西（J->T0、写表副本 Priv、E->VidJobDone），这里只判，不写寄存器、不改行为。
#define RKG_VID_JOB_REG_TIMEOUT        0x080u           // reg032：解码核硬件超时的阈值，单元 1、2 公共段的最后一格
#define RKG_VID_JOB_TMO_NO_THRESHOLD   0xFFFFFFFFu      // 写表里没有 reg032：阈值是单元的复位值，不是调用方给的
#define RKG_VID_JOB_TMO_LATE      0u   // 实测已到软件预算（RKG_VID_JOB_TIMEOUT_US）：软件的定时器本该先结束它
#define RKG_VID_JOB_TMO_NOWATCH   1u   // 写表里没有 reg032
#define RKG_VID_JOB_TMO_COLD      2u   // 本次上电以来这个引擎一帧都没有完成过
#define RKG_VID_JOB_TMO_STALLED   3u   // 之前完成过作业，这一帧停在硬件侧
#define RKG_VID_JOB_TMO_COUNT     4u

// 硬件超时这一档的归属判定。ElapsedUs 是启动位写完之后到读到 bit5 的实测微秒（拿不到时传 0）、Reg032 是写表里
//   reg032 的值（没有这一条时传 RKG_VID_JOB_TMO_NO_THRESHOLD）、Done 是本引擎自 start device 起完成的作业数。
//   次序即优先次序：软件预算先到 → 写表没给阈值 → 引擎根本没跑起来 → 核停在硬件侧。LATE 说明驱动的每作业定时器
//   没有布置或没有生效，与单元无关；NOWATCH 说明超时阈值不是应用给的，不能用"阈值太小"解释；COLD 说明这一次上电
//   之后核一帧都没完成过，先查上电与写表；STALLED 是核在跑得动的前提下停在这一帧里，方向在码流与访存一侧。
//   单元自己的看门狗（reg032 的钳后值，见下面的下限）按点在 RKG_VID_JOB_TMO_FLOOR_US（1.0 s），比软件预算早 0.2 s、
//   比 TDR 早 1 s，因此"看门狗准时到"落在 COLD/STALLED，只有定时器没生效才会出现 LATE（VID-D12V-QUE）。
static __inline uint32_t
RkgVidJobTmoVerdict (uint64_t ElapsedUs, uint32_t Reg032, uint32_t Done)
{
  if (ElapsedUs >= RKG_VID_JOB_TIMEOUT_US) {
    return RKG_VID_JOB_TMO_LATE;
  }
  if (Reg032 == RKG_VID_JOB_TMO_NO_THRESHOLD) {
    return RKG_VID_JOB_TMO_NOWATCH;
  }
  return (Done == 0u) ? RKG_VID_JOB_TMO_COLD : RKG_VID_JOB_TMO_STALLED;
}

// 上面四个判定的短名（读数行里写它）。未知码写 "?"
static __inline const char *
RkgVidJobTmoName (uint32_t Kind)
{
  switch (Kind) {
  case RKG_VID_JOB_TMO_LATE:    return "late (the software budget should have ended it first)";
  case RKG_VID_JOB_TMO_NOWATCH: return "no threshold (the write table carries no reg032)";
  case RKG_VID_JOB_TMO_COLD:    return "cold (no job has completed on this engine since the start device)";
  case RKG_VID_JOB_TMO_STALLED: return "stalled (the engine completed jobs before this one)";
  default:                      return "?";
  }
}

// 在调用方的写表里找一条寄存器（按字节偏移）：返回 1 = 找到并把值写进 *Val（Val 可省），0 = 没有这一条。
//   Ent 为 NULL 或 Count 为 0 时返回 0。同一偏移出现多条时取最后一条（写表按次序写，后写的覆盖先写的），与
//   RkgVidJobStartValue 的取法一致。任意 IRQL 无锁纯函数，只读条目数组
static __inline uint32_t
RkgVidWtabValue (const RKG_VID_REG_ENTRY *Ent, uint32_t Count, uint32_t Off, uint32_t *Val)
{
  uint32_t I = Count;

  if (Ent == NULL) {
    return 0u;
  }
  while (I != 0u) {
    I--;
    if ((uint32_t)Ent[I].Reg == Off) {
      if (Val != NULL) {
        *Val = Ent[I].Value;
      }
      return 1u;
    }
  }
  return 0u;
}

// 由实测微秒与 reg032 反推解码核的时钟（MHz = 阈值周期数 ÷ 实测微秒）：超过 0 说明超时位是"到点"置起来的——
//   计数从启动位写完之后起算，实测正好等于 reg032 个核周期；各行给出同一个数（开发板上是 590）才说明阈值确实是
//   核周期数。ElapsedUs 为 0、Reg032 为 RKG_VID_JOB_TMO_NO_THRESHOLD 或 0、或商不在 1～65535 之间时返回 0
//   （推不出来：不判，也不写一个假的数）。任意 IRQL 无锁纯函数
#define RKG_VID_JOB_TMO_CLK_MAX_MHZ  65535u
static __inline uint32_t
RkgVidJobTmoClockMhz (uint64_t ElapsedUs, uint32_t Reg032)
{
  uint64_t Mhz;

  if ((ElapsedUs == 0ull) || (Reg032 == 0u) || (Reg032 == RKG_VID_JOB_TMO_NO_THRESHOLD)) {
    return 0u;
  }
  Mhz = (uint64_t)Reg032 / ElapsedUs;
  return (Mhz == 0ull || Mhz > (uint64_t)RKG_VID_JOB_TMO_CLK_MAX_MHZ) ? 0u : (uint32_t)Mhz;
}

// ---- reg032 的下限钳制（下限的取值按 VID-D12V-QUE 改）---------------------------------------------------
//   reg032 是调用方的写表给的，内核原本一个字节都不改，于是这一格同时是"一帧最多能跑多久"：单元到点就把
//   0x380 的 bit5 置起来结束作业，驱动只看到硬件超时。开发板实测的 21 条硬件超时里，四档中的前两档
//   （0x00EFFFFF = 26.2 ms、0x02CFFFFF = 78.6 ms，600 MHz 折算）各占 12 与 9 条，实测 µs 各自恰好贴着阈值
//   （26545～26950、79962～81704），同期 183 个完成作业最慢 14545 µs——阈值确实"到点"，但两档都短于驱动自己的
//   每作业上限：合法而慢的一帧在上限之前就被单元掐断，驱动无从分辨"核停了"与"阈值太小"。因此对低于下限的取值
//   不采用、改用下限。
//   单位与 reg032 相同：计数时钟的周期数。主线用 AXI 时钟把这一格折成时间（rkvdec.c 的 rkvdec_schedule_watchdog：
//   watchdog = 2 × Threshold ÷ axi_rate），可见它是 AXI 周期的计数；板上 21 条反推的时钟是 577～592 MHz，故取
//   600 MHz 折算下限。高于下限的取值照用：四档里的第四档（0xFFFFFFFF ≈ 7.2 s）比预算长，调用方要看门狗看得更松
//   时不替它缩短——这一档由驱动的软件看门狗在 1.2 s 收尾，不会落进 TDR。
//   **下限必须严格小于软件预算，不能等于它**（VID-D12V-QUE）：下限曾经取的就是 RKG_VID_JOB_TIMEOUT_US（2 秒，
//   1.2e9 个周期 ≈ 2.03 s），理由曾是"让驱动的每作业定时器先到、硬件这一档只作兜底"。这条理由在板上不成立：坏帧
//   跑满 2.03 s 恰好落在 TDR（2 s）窗口内，软件定时器与 TDR 在同一个时刻到，某一轮系统按整卡挂死复位、设备被移除。
//   坏帧应当由单元自己的看门狗在 TDR 与软件预算**之前**结束并报 Status = 3（RKG_VID_JOB_TIMEOUT），驱动只复位出
//   超时的那个引擎、后续帧照常启动。因此下限取 1.0 s：在板上反推的 577～592 MHz 下是 1.01～1.04 s，比 1.2 s 的
//   软件预算早 0.16 s 以上、比 TDR 早近 1 s；它不是预算的替代品，只是"太短的阈值"的下界。
#define RKG_VID_JOB_TMO_AXI_MHZ    600u            // reg032 的计数时钟（主线按 AXI 时钟折算；板上反推 577～592 MHz）
#define RKG_VID_JOB_TMO_FLOOR_US   1000000u        // 下限的时长：1.0 s，严格小于 RKG_VID_JOB_TIMEOUT_US
#define RKG_VID_JOB_TMO_FLOOR_MAX  0xFFFFFFFFu     // 折算结果的上界：reg032 是 32 位

// 次序是硬约束：下限 → 软件预算 → TDR。审阅与宿主单测都按这三个刻度判（floor < 预算 < TDR）
RKGPU_W_STATIC_ASSERT((RKG_VID_JOB_TMO_FLOOR_US < RKG_VID_JOB_TIMEOUT_US) &&
                      (RKG_VID_JOB_TIMEOUT_US < RKG_VID_JOB_TDR_US),
                      "the reg032 floor must be shorter than the per-job budget, which must be shorter than TDR");

// 下限本身：下限时长折算成 reg032 的计数。微秒 × MHz 就是周期数（1 s = 1e6 us，× 600 = 6e8，32 位放得下），
//   不必再除 1e6。无参、任意 IRQL
static __inline uint32_t
RkgVidJobTmoFloor (void)
{
  uint64_t Cycles = (uint64_t)RKG_VID_JOB_TMO_FLOOR_US * (uint64_t)RKG_VID_JOB_TMO_AXI_MHZ;

  return (Cycles > (uint64_t)RKG_VID_JOB_TMO_FLOOR_MAX) ? RKG_VID_JOB_TMO_FLOOR_MAX : (uint32_t)Cycles;
}

// 实际写进 reg032 的值。Have 为 1 且调用方给的 Caller 不低于下限时照用；Have 为 0（写表里没有这一格）或
//   Caller 低于下限时用下限。返回 1 = 钳过（写的不是调用方给的那个数），0 = 照用。
//   Caller 为 RKG_VID_JOB_TMO_NO_THRESHOLD 时不必先判：它大于下限，只有 Have 为 0 才走到下限这一支。
//   Have 为 0 也算钳过——这一格不由调用方决定（不补写的话它会留着上一个作业的值，那可能正是被钳掉的小阈值），
//   于是"调用方给的值 / 实际用的值"一行里的两个数总能对上。任意 IRQL 无锁纯函数
static __inline uint32_t
RkgVidJobTmoClamp (uint32_t Caller, uint32_t Have, uint32_t *Use)
{
  uint32_t Floor = RkgVidJobTmoFloor();
  uint32_t Val = ((Have == 0u) || (Caller < Floor)) ? Floor : Caller;

  if (Use != NULL) {
    *Use = Val;
  }
  return (Val == Caller) ? 0u : 1u;
}

// 逐笔写之前对 reg032 这一笔的取值：本笔就是那格（窗口偏移 = 用户段前缀 + 0x080）时换成钳过的值 Use，其余原样返回
//   St->Val。Clamp 为 0（本单元没有这一格的含义，或这一笔不由写表给）时一律原样。屏障、跳过、启动位与别的条目都不动，
//   笔数、笔序与其余偏移因此一个字都不变。任意 IRQL 无锁纯函数
static __inline uint32_t
RkgVidJobTmoStepVal (const RKG_VID_JOB_STEP *St, uint32_t UserBase, uint32_t Clamp, uint32_t Use)
{
  if ((Clamp != 0u) && (St->Kind == RKG_VID_JOB_ST_WRITE) && (St->Off == (UserBase + RKG_VID_JOB_REG_TIMEOUT))) {
    return Use;
  }
  return St->Val;
}

// "调用方给的值 / 实际用的值"一行的正文（启动作业处与硬件超时的归属读数各写一次；行首由调用者加）。两个数各自
//   独立写：Have 为 0 时调用方那一栏写 none（写表里没有这一格，值不是应用给的），实际用的那一栏永远是写进窗口的
//   那个数；末段一句话说明是抬到下限、补写下限还是照用。写进 Buf（Cap 个字符，含结尾 0），返回正文长度；
//   0 = 缓冲放不下或给的是空缓冲（此时 Buf 是空串）。任意 IRQL 无锁纯函数，只用 RkgVidTxtStr/RkgVidTxtNum
#define RKG_VID_JOB_TMO_TXT_MAX  224u
static __inline uint32_t
RkgVidJobTmoText (uint32_t Caller, uint32_t Have, uint32_t Use, char *Buf, uint32_t Cap)
{
  uint32_t Floor = RkgVidJobTmoFloor();
  uint32_t At = 0u;

  if ((Buf == NULL) || (Cap == 0u)) {
    return 0u;
  }
  Buf[0] = '\0';
  At = RkgVidTxtStr(Buf, Cap, At, "caller ");
  if (Have == 0u) {
    At = RkgVidTxtStr(Buf, Cap, At, "none (the write table carries no reg032)");
  } else {
    At = RkgVidTxtStr(Buf, Cap, At, "0x");
    At = RkgVidTxtNum(Buf, Cap, At, Caller, 16u, 8u);
  }
  At = RkgVidTxtStr(Buf, Cap, At, " / used 0x");
  At = RkgVidTxtNum(Buf, Cap, At, Use, 16u, 8u);
  At = RkgVidTxtStr(Buf, Cap, At, ", floor 0x");
  At = RkgVidTxtNum(Buf, Cap, At, Floor, 16u, 8u);
  if (Have == 0u) {
    At = RkgVidTxtStr(Buf, Cap, At, ": the floor is written instead (no threshold in the table, so the floor bounds "
                                    "the unit's watchdog)");
  } else if (Caller < Floor) {
    At = RkgVidTxtStr(Buf, Cap, At, ": raised to the floor (the caller's threshold is shorter than the floor, which "
                                    "is already shorter than the driver's per-job budget)");
  } else {
    At = RkgVidTxtStr(Buf, Cap, At, ": kept (at or above the floor)");
  }
  if ((At == 0u) || (At + 1u >= Cap)) {
    Buf[0] = '\0';                                 /* 放不下：当没写，调用者不据此判定 */
    return 0u;
  }
  Buf[At] = '\0';                                  /* RkgVidTxtStr 只追加字符：结尾 0 在这里补，复用缓冲时不带出上一次的尾巴 */
  return At;
}

// 复位要做哪几步。输入是软复位的结果与"允许硬复位"（视频引擎的复位恒传 1）。
//   Soft 恒为 1：软复位先让解码核停下，之后的硬复位不会截断解码核正在发出的访存。Hard 在允许时恒为 1，与软复位
//   成败无关：软复位只写解码核的两个寄存器，不动两组 IOMMU；作业出错或页错误之后 IOMMU 可能停在页错误或停顿
//   状态，只有硬复位（复位线覆盖整个单元，含两组 IOMMU）并重新打开分页才能把它带回初始状态。开发板实测：一次页
//   错误之后连做七次软复位，之后每个作业都以 0x380 = 0x23（硬件超时）结束，IOMMU 不再报任何中断。厂商驱动每次复位
//   之后同样重新初始化 IOMMU [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:712-719]。
//   Fail 为 1 表示软复位没有完成；这时硬复位是唯一的退路，Hard 为 0（不允许）时直接把视频标为失效。
typedef struct _RKG_VID_RESET_PLAN {
  uint32_t Soft;     // 1 = 做软复位
  uint32_t Hard;     // 1 = 软复位之后做硬复位并重新打开两组分页
  uint32_t Fail;     // 1 = 软复位没有完成
} RKG_VID_RESET_PLAN;

static __inline RKG_VID_RESET_PLAN
RkgVidResetPlan (uint32_t SoftOk, uint32_t HardAllowed)
{
  RKG_VID_RESET_PLAN P;

  P.Soft = 1u;
  P.Fail = (SoftOk == 0u) ? 1u : 0u;
  P.Hard = (HardAllowed != 0u) ? 1u : 0u;
  return P;
}

// vdec1 的复位要做哪几步（复位入口 RkgVidVdec1Reset 按它决定是否拉 CRU 复位线；Hard 在这里指 CRU 复位）。输入是软复位
//   的结果与复位的用途：
//   - 上电链与探测模式 2（RKG_VID_VDEC1_RST_UP）：单元刚上电，软复位完成即可；等不到就绪位时 CRU 复位是退路。
//   - 引擎复位体（RKG_VID_VDEC1_RST_ERROR，页错误、错误位与超时之后）：软复位之后一律拉 CRU 复位线，与 vdec0 的软复位
//     加硬复位同一做法。厂商驱动在 RK3588 上每次复位都走 CRU 复位（经固件），双核调度时先软复位、再 CRU 复位
//     [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1839-1859]
//     [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1487-1503、:1591-1597]。开发板
//     实测：页错误之后只做软复位时，就绪位仍然置起（0x380 读到 0x00000202），但之后 vdec1 上的第一个作业在 26.7 ms 时以
//     0x380 = 0x00000023（硬件超时）结束，一个像素都没有写出；vdec0 软复位加硬复位之后的作业都正常完成。
//   用途取未定义的值时按引擎复位体处理：多做一次 CRU 复位不会让单元停在错误状态。Fail 为 1 表示软复位没有完成。
#define RKG_VID_VDEC1_RST_UP     0u   // 上电链与探测模式 2
#define RKG_VID_VDEC1_RST_ERROR  1u   // 引擎复位体（页错误、错误位与超时之后）

#define RKG_VID_VDEC1_DONE_SOFT  1u   // 复位入口的出参：软复位完成
#define RKG_VID_VDEC1_DONE_CRU   2u   // 复位入口的出参：CRU 复位完成

static __inline RKG_VID_RESET_PLAN
RkgVidVdec1ResetPlan (uint32_t SoftOk, uint32_t Mode)
{
  RKG_VID_RESET_PLAN P;

  P.Soft = 1u;
  P.Fail = (SoftOk == 0u) ? 1u : 0u;
  P.Hard = ((Mode != RKG_VID_VDEC1_RST_UP) || (SoftOk == 0u)) ? 1u : 0u;
  return P;
}

// 一次复位执行的动作，按顺序。三个视频引擎是同一张清单：第 1 步在复位之前，第 2 步动硬件，之后的几步只在复位成功
//   之后做。第 2、3 步做什么由 vdec.c 的引擎描述给出：单元复位是 vdec0 的软复位加硬复位并重新打开两组分页、AV1 的
//   复位表加 swreg0 核对与 VSI 分页的关闭再打开、编码核 0 的软复位（等不到 0x02C 的 bit2 时 CRU 复位）加两组分页的
//   重新打开；屏蔽补写只有 vdec0 有（编码核的复位自己补写两组 INT_MASK，AV1 的 VSI 没有屏蔽寄存器），没有时是空操作。
#define RKG_VID_RST_ACT_QUEUE    0u   // 停队列：清空队列，队首起连续的那一段补报完成
#define RKG_VID_RST_ACT_UNIT     1u   // 本引擎的单元复位（引擎描述的 UnitReset）
#define RKG_VID_RST_ACT_MASK     2u   // 补写本引擎 IOMMU 的 INT_MASK（引擎描述的 MaskOn；没有时跳过）
#define RKG_VID_RST_ACT_SHAD     3u   // 还本引擎扣住的影子页表：单元已经停下
#define RKG_VID_RST_ACT_UNBLOCK  4u   // 清"等复位"：故障作业已经上报并出队
#define RKG_VID_RST_ACT_PUMP     5u   // 推队列：下一个作业开始执行
#define RKG_VID_RST_ACT_TOTAL    6u   // 动作数（三个引擎相同）
#define RKG_VID_RST_ACT_SLOTS    6u   // 动作数组的容量

// 为什么要复位。整卡复位与慢复位不改动作的次序，只改日志与"要不要上报页错误"。
#define RKG_VID_RST_WHY_TIMEOUT  0u   // 作业超过软件预算（RKG_VID_JOB_TIMEOUT_US，1.2 s）没有完成
#define RKG_VID_RST_WHY_FAULT    1u   // 作业遇到 IOMMU 页错误或总线错
#define RKG_VID_RST_WHY_SYSTEM   2u   // 系统的单引擎复位（ResetEngine）
#define RKG_VID_RST_WHY_ADAPTER  3u   // 整卡复位（TDR 的 ResetFromTimeout）
#define RKG_VID_RST_WHY_SLOW     4u   // 慢复位（原因 7，诊断与验收用）
#define RKG_VID_RST_WHY_ERROR    5u   // 解码核置起错误位或硬件超时位（0x380 的 bit3、4、5、7），作业已按失败上报
#define RKG_VID_RST_WHY_PURGE    6u   // 进程销毁清掉了正在执行的队首：单元可能还在按那张影子目录访存，复位之后才能放开队列
#define RKG_VID_RST_WHY_COUNT    7u

typedef struct _RKG_VID_RST_RUN {
  uint32_t Steps;                       // 动作个数（引擎 0 是 RKG_VID_RST_ACT_TOTAL）
  uint32_t Act[RKG_VID_RST_ACT_SLOTS];  // 按执行顺序排列的动作
  uint32_t Pf;                          // 1 = 复位之前上报一次页错误（只有 RKG_VID_RST_WHY_FAULT）
} RKG_VID_RST_RUN;

// 一次复位的动作序列。每一次复位、每一个引擎都走同一条：先停队列、再做单元复位、补写屏蔽、还扣住的影子页表、清
//   "等复位"、推队列。Why 只决定要不要上报页错误（Pf；复位体另按 RkgVidRstPf 把等着上报的页错误一并报掉）。
//   返回 Steps（Out 可为 NULL）。
static __inline uint32_t
RkgVidRstActions (uint32_t Why, RKG_VID_RST_RUN *Out)
{
  RKG_VID_RST_RUN R;

  R.Steps = RKG_VID_RST_ACT_TOTAL;
  R.Act[0] = RKG_VID_RST_ACT_QUEUE;
  R.Act[1] = RKG_VID_RST_ACT_UNIT;
  R.Act[2] = RKG_VID_RST_ACT_MASK;
  R.Act[3] = RKG_VID_RST_ACT_SHAD;
  R.Act[4] = RKG_VID_RST_ACT_UNBLOCK;
  R.Act[5] = RKG_VID_RST_ACT_PUMP;
  R.Pf = (Why == RKG_VID_RST_WHY_FAULT) ? 1u : 0u;
  if (Out != NULL) {
    *Out = R;
  }
  return R.Steps;
}

// ---- 引擎号 ----------------------------------------------------------------------------------------------------
// 作业队列按引擎（VID-ENG-JOB）：引擎号是 GPU_VIDEO 的 Eng 下标，每个视频引擎一套队列、锁与计数。节点表把节点序换成
//   引擎号，提交分流（vdec.c 按上下文的节点序选队列）、拒绝日志（按单元的单元号改写句子）与完成上报（节点序）都按表取值。
//   编码核 0 的队列 Eng[2] 与 vdec0、AV1 的两套同形：引擎 2 只在编码核 0 在运行时启动作业（节点表里有没有编码节点由
//   编码的上电链决定，见 RkgVidNodeLayout）。按引擎取值的地方一律先判 EngIx < RKG_VID_ENGINE_COUNT 再用
//   两核调度（docs\video\engine\multicore\design.md）：vdec1 与编码核 1 是各自节点的第二引擎——它们是引擎，不是节点，
//   有自己的队列与描述（vdec.c 的 vidEngDesc），提交按上下文分派到它们
#define RKG_VID_ENGINE_VDEC0       0u   // vdec0：VDPU381，节点 1 的主引擎
#define RKG_VID_ENGINE_AV1         1u   // AV1：VDPU981
#define RKG_VID_ENGINE_VENC0       2u   // 编码核 0：VEPU580
#define RKG_VID_ENGINE_VDEC1       3u   // vdec1：VDPU381 的第二个解码核（与 vdec0 同一节点 1，主引擎 vdec0）
#define RKG_VID_ENGINE_VENC1       4u   // 编码核 1：VEPU580 的第二个编码核（与编码核 0 同一编码节点，主引擎编码核 0）
#define RKG_VID_ENGINE_VDPU121     5u   // VDPU121：MPEG-1/2、MPEG-4、H.263、VP8 解码（旧格式解码单元，节点在编码节点之后）
#define RKG_VID_ENGINE_JPEGD       6u   // rkjpegd：JPEG 解码（节点接在 VDPU121 节点之后）
#define RKG_VID_ENGINE_JPEGE0      7u   // VEPU121 的核 0：JPEG 编码，主引擎是它自己（节点接在 rkjpegd 节点之后）
#define RKG_VID_ENGINE_JPEGE1      8u   // VEPU121 的核 1：与核 0 同一开关、同一 IP，每核一个引擎与一个节点
#define RKG_VID_ENGINE_JPEGE2      9u   // VEPU121 的核 2
#define RKG_VID_ENGINE_JPEGE3      10u  // VEPU121 的核 3
#define RKG_VID_ENGINE_RGA3_0      11u  // RGA3 的核 0：二维加速，"RGA3" 视频处理节点的主引擎（节点接在 VEPU121 四核之后）
#define RKG_VID_ENGINE_RGA3_1      12u  // RGA3 的核 1：同一节点的第二引擎（主引擎核 0；单独上电时不自成节点，不收作业）
#define RKG_VID_ENGINE_IEP2        13u  // IEP2：去隔行，"IEP2" 视频处理节点的主引擎（节点接在 RGA3 节点之后）
#define RKG_VID_ENGINE_COUNT       14u  // 有引擎描述（vdec.c 的 vidEngDesc）的引擎数：Eng[] 的长度与按引擎号遍历的上界

// 主引擎数：有引擎描述、且自己是自己主引擎的引擎数（见下面 RkgVidMcoreMaster）。第二引擎不产生自己的节点，节点上限
//   （RKG_VID_NODE_MAX）与有中断上报器的节点数（rk3588gpu.h 的 RKG_REPORT_NODES）跟随它，不再跟随 RKG_VID_ENGINE_COUNT。
//   单元的包加一个主引擎的引擎描述时把它加 1；加第二引擎（编码核 1、RGA3 核 1）的描述时不改
#define RKG_VID_ENGINE_MASTER_COUNT 11u
// 引擎号的上界：按引擎号的"已上电"数组（RkgVidNodeLayoutEng 的入参）与节点表（RKG_VID_NODE_TABLE）都按它定长，
//   已定下号的引擎都在它之内。加一个新引擎号时把它加 1
#define RKG_VID_ENGINE_SLOTS       14u

RKGPU_W_STATIC_ASSERT(RKG_VID_ENGINE_COUNT <= RKG_VID_ENGINE_SLOTS && RKG_VID_ENGINE_VDEC1 == RKG_VID_ENGINE_VENC0 + 1u &&
                      RKG_VID_ENGINE_VENC1 == RKG_VID_ENGINE_VDEC1 + 1u &&
                      RKG_VID_ENGINE_VDPU121 == RKG_VID_ENGINE_VENC1 + 1u && RKG_VID_ENGINE_JPEGD == RKG_VID_ENGINE_VDPU121 + 1u &&
                      RKG_VID_ENGINE_JPEGE0 == RKG_VID_ENGINE_JPEGD + 1u && RKG_VID_ENGINE_JPEGE3 == RKG_VID_ENGINE_JPEGE0 + 3u &&
                      RKG_VID_ENGINE_RGA3_0 == RKG_VID_ENGINE_JPEGE3 + 1u && RKG_VID_ENGINE_RGA3_1 == RKG_VID_ENGINE_RGA3_0 + 1u &&
                      RKG_VID_ENGINE_IEP2 == RKG_VID_ENGINE_RGA3_1 + 1u && RKG_VID_ENGINE_IEP2 < RKG_VID_ENGINE_SLOTS &&
                      RKG_VID_ENGINE_MASTER_COUNT <= RKG_VID_ENGINE_COUNT &&
                      RKG_VID_ENGINE_VENC1 < RKG_VID_ENGINE_COUNT && RKG_VID_ENGINE_VDPU121 < RKG_VID_ENGINE_COUNT &&
                      RKG_VID_ENGINE_JPEGE3 < RKG_VID_ENGINE_COUNT && RKG_VID_ENGINE_RGA3_1 < RKG_VID_ENGINE_COUNT &&
                      RKG_VID_ENGINE_IEP2 < RKG_VID_ENGINE_COUNT,
                      "engine numbers are dense: vdec1 follows encoder core 0, encoder core 1 follows vdec1, VDPU121, "
                      "rkjpegd and the four VEPU121 cores follow encoder core 1 in order, the two RGA3 cores follow them "
                      "(core 0 is the master, core 1 the second engine), IEP2 follows RGA3 core 1, and masters fit in the "
                      "described engines (encoder core 1 is a described engine: its power-on chain establishes its "
                      "timeout timer and reset work item)");

// 主引擎表（两核调度，docs\video\engine\multicore\design.md 的概述）：每个引擎的主引擎，下标是引擎号。第二引擎的
//   主引擎是同一节点的第一个引擎——vdec1 的是 vdec0、编码核 1 的是编码核 0、RGA3 核 1 的是核 0；其余引擎是它自己。
//   节点由主引擎产生（RkgVidNodeLayoutEng 只为 MasterOf(E) == E 的引擎编节点序），一个节点的引擎集合是主引擎与以它
//   为主引擎、建表时在运行的引擎（RKG_VID_NODE.Set）。第二引擎的引擎号总在它的主引擎之后：
//   RkgVidNodeLayoutEng 按引擎号次序编表，主引擎先拿到节点序，第二引擎才找得到它
static const uint32_t RkgVidMcoreMaster[RKG_VID_ENGINE_SLOTS] = {
  RKG_VID_ENGINE_VDEC0,    // vdec0：主引擎是它自己
  RKG_VID_ENGINE_AV1,      // AV1：主引擎是它自己
  RKG_VID_ENGINE_VENC0,    // 编码核 0：主引擎是它自己
  RKG_VID_ENGINE_VDEC0,    // vdec1：主引擎是 vdec0，vdec1 是节点 1 的第二引擎
  RKG_VID_ENGINE_VENC0,    // 编码核 1：主引擎是编码核 0，编码核 1 是编码节点的第二引擎
  RKG_VID_ENGINE_VDPU121,  // VDPU121：主引擎是它自己（节点接在编码节点之后）
  RKG_VID_ENGINE_JPEGD,    // rkjpegd：主引擎是它自己（节点接在 VDPU121 节点之后）
  RKG_VID_ENGINE_JPEGE0,   // VEPU121 的核 0：主引擎是它自己（四个核各是一个节点，接在 rkjpegd 节点之后）
  RKG_VID_ENGINE_JPEGE1,   // VEPU121 的核 1：主引擎是它自己
  RKG_VID_ENGINE_JPEGE2,   // VEPU121 的核 2：主引擎是它自己
  RKG_VID_ENGINE_JPEGE3,   // VEPU121 的核 3：主引擎是它自己
  RKG_VID_ENGINE_RGA3_0,   // RGA3 的核 0：主引擎是它自己（"RGA3" 节点，接在 VEPU121 四核之后）
  RKG_VID_ENGINE_RGA3_0,   // RGA3 的核 1：主引擎是核 0，核 1 是 "RGA3" 节点的第二引擎
  RKG_VID_ENGINE_IEP2,     // IEP2：主引擎是它自己（"IEP2" 节点，接在 RGA3 节点之后）
};

// 引擎的主引擎（查主引擎表）：引擎号越界时返回它自己——越界的号没有"第二引擎"可言，调用点按 MasterOf(E) == E 判主引擎
static __inline uint32_t
RkgVidMcoreMasterOf (uint32_t EngIx)
{
  return (EngIx < RKG_VID_ENGINE_SLOTS) ? RkgVidMcoreMaster[EngIx] : EngIx;
}

// 按引擎的复位动作清单（vdec.c 的复位体 vidRecoverRun 按它执行）。有引擎描述的引擎（引擎号小于 RKG_VID_ENGINE_COUNT）
//   都是 RkgVidRstActions 的同一张清单，单元复位与屏蔽补写的差别在引擎描述里。越界的引擎号只清队列、清"等复位"、推队列
//   （三步，不写寄存器）。
static __inline uint32_t
RkgVidRstActionsEng (uint32_t EngIx, uint32_t Why, RKG_VID_RST_RUN *Out)
{
  RKG_VID_RST_RUN R = { 0u, { 0u }, 0u };

  if (EngIx < RKG_VID_ENGINE_COUNT) {
    return RkgVidRstActions(Why, Out);
  }
  R.Steps = 3u;
  R.Act[0] = RKG_VID_RST_ACT_QUEUE;
  R.Act[1] = RKG_VID_RST_ACT_UNBLOCK;
  R.Act[2] = RKG_VID_RST_ACT_PUMP;
  R.Pf = (Why == RKG_VID_RST_WHY_FAULT) ? 1u : 0u;
  if (Out != NULL) {
    *Out = R;
  }
  return R.Steps;
}

// 复位要不要上报一次页错误：原因是页错误，或本引擎还有一次页错误的现场等着上报（编码核故障之后作业先由看门狗或
//   软件超时结束，复位的原因因此是超时或错误位；其他引擎的复位与一次页错误的复位并进时同理）。现场留到下一次复位
//   才报会排在别的作业的完成之后、栅栏号也不再是肇事作业的。PendingFault 是本引擎 VidPfPending 的读数
static __inline uint32_t
RkgVidRstPf (uint32_t Why, uint32_t PendingFault)
{
  return (((Why == RKG_VID_RST_WHY_FAULT) || (PendingFault != 0u)) ? 1u : 0u);
}

// 复位完成行要的页错误计数（按单元实有的 IOMMU 组数读）：计数按组定长排（`IrqMmuCount[组][种类]` 一类），只有一组
//   的单元把计数当两组读会读出数组之外相邻成员的值。Counts 指向第一组的第一格，只读 Groups 组这么多格；Out 按
//   RKG_VID_MMU_GROUPS 组填页错误读与页错误写，没有的那一组填 0。Groups 为 0（单元没有第 2 版的 IOMMU，AV1 的 VSI）
//   时 Out 两组全 0，调用点按描述不读计数（MmuSnap 为 NULL）
static __inline void
RkgVidRstPfCounts (const uint32_t *Counts, uint32_t Groups, uint32_t Out[RKG_VID_MMU_GROUPS][2])
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    Out[G][0] = 0u;
    Out[G][1] = 0u;
  }
  for (G = 0u; G < Groups && G < RKG_VID_MMU_GROUPS; G++) {
    Out[G][0] = Counts[G * RKG_VID_IRQ_KIND_COUNT + RKG_VID_IRQ_KIND_PAGE_RD];
    Out[G][1] = Counts[G * RKG_VID_IRQ_KIND_COUNT + RKG_VID_IRQ_KIND_PAGE_WR];
  }
}

// 复位原因的名字（复位开始、清队列、复位完成各行里写它）。各引擎只有错误位一档（RKG_VID_RST_WHY_ERROR：作业带错误位
//   或硬件超时位，或作业后补的软复位失败）的写法不同，由调用者按引擎给出 Err；其余原因各引擎同名
static __inline const char *
RkgVidRstWhyNameErr (uint32_t Why, const char *Err)
{
  switch (Why) {
  case RKG_VID_RST_WHY_TIMEOUT: return "timeout";
  case RKG_VID_RST_WHY_FAULT:   return "page fault";
  case RKG_VID_RST_WHY_SYSTEM:  return "system request";
  case RKG_VID_RST_WHY_ADAPTER: return "adapter reset";
  case RKG_VID_RST_WHY_SLOW:    return "slow reset";
  case RKG_VID_RST_WHY_ERROR:   return Err;
  case RKG_VID_RST_WHY_PURGE:   return "process destroy";
  default:                      return "?";
  }
}

// 解码单元（vdec0、AV1、vdec1、VDPU121、rkjpegd）与沿用同一张表的引擎的复位原因名：错误位一档写 decoder error
static __inline const char *
RkgVidRstWhyName (uint32_t Why)
{
  return RkgVidRstWhyNameErr(Why, "decoder error");
}

// 视频处理单元（IEP2、RGA3 两核）的复位原因名：错误位一档写 unit error（单元的中断状态报错误位或硬件超时位，
//   它们不是解码单元）
static __inline const char *
RkgVidProcRstWhyName (uint32_t Why)
{
  return RkgVidRstWhyNameErr(Why, "unit error");
}

// VEPU121 四个 JPEG 编码核的复位原因名：错误位一档写 encoder error（0x1B4 的总线错与硬件超时位，它们是编码核）
static __inline const char *
RkgVidJpeRstWhyName (uint32_t Why)
{
  return RkgVidRstWhyNameErr(Why, "encoder error");
}

// 复位开始一行要不要写出 IOMMU 原始中断状态里的故障位：这一次复位不上报页错误（RkgVidRstPf 为 0），而某一组的
//   INT_RAWSTAT 有页错误或总线错位时，返回各组这两位的并集，否则返回 0。这种读数说明 IOMMU 记下了故障，但屏蔽
//   （INT_MASK）没有打开、中断服务没有收到，所以没有计入页错误次数；复位行只写出读数，不另计数（页错误只经中断
//   服务计一次）。Raw 为 0xFFFFFFFF 的组是"未读到"（这一组不存在或单元不在运行），不参与
static __inline uint32_t
RkgVidRstRawFault (uint32_t Pf, const uint32_t *Raw, uint32_t Groups)
{
  uint32_t Bits = 0u;
  uint32_t G;

  if (Pf != 0u || Raw == NULL) {
    return 0u;
  }
  for (G = 0u; G < Groups; G++) {
    if (Raw[G] != 0xFFFFFFFFu) {
      Bits |= Raw[G] & RKG_VID_MMU_INT_BOTH;
    }
  }
  return Bits;
}

// 下电链关闭分页之前要不要先复位单元（vdec.c 的 RkgVidEngPowerDownStop）：清队列清掉了已经启动、还没报完成的
//   队首（单元可能还在执行它），或本引擎还有扣留的影子页表（进程销毁清掉了队首、排的复位没有执行）时复位；
//   复位失败时不关闭分页、不下电、不还扣留
#define RKG_VID_DOWN_IDLE   0u   // 没有在执行的作业、没有扣留：直接关闭分页
#define RKG_VID_DOWN_RESET  1u   // 先复位单元（成功后关闭分页、还扣留）
#define RKG_VID_DOWN_FAIL   2u   // 单元复位失败（RkgVidEngPowerDownStop 的返回值，不是本函数的）

static __inline uint32_t
RkgVidDownStopPlan (uint32_t DroppedBusy, uint32_t Held)
{
  return ((DroppedBusy != 0u) || (Held != 0u)) ? RKG_VID_DOWN_RESET : RKG_VID_DOWN_IDLE;
}

// 提交入口（vdec.c 的 RkgVidSubmit）对一个新提交的处理。Resetting = 本引擎"复位待处理"（VidResetAsk），
//   TdrActive = 整卡复位进行中。判定次序：
//   1 TdrActive 非 0 → DEFER：作业不校验、不执行，入队并登记一次延迟完成，由 RestartFromTimeout 按序报掉。系统按
//     提交栅栏号等完成通知，返回失败会判 0x119，不入队又不登记会让进程的等待永不结束。
//   2 Resetting 非 0 → HOLD：作业照常校验、入队，推队列在"复位待处理"为真时不启动它（vidJobPump），复位成功之后按序
//     执行、按真实结果报完成；复位失败时由复位体按失败补报。入队本身不写寄存器，因此不会写进正在复位的单元。
//   3 其余 → RUN：照常校验、入队、推队列。
//   理由：厂商内核在作业失败之后只置"要复位"、复位单元，然后工作线程照常从待执行链表取下一个任务执行，只有被标为
//   中止的任务才被移除；失败只影响失败的那一个任务
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:708-715]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2020-2034]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:917-975]。
//   复位窗口里到达的提交登记不执行的延迟完成时，失败帧之后的下一帧没有执行，用户态读到的是驱动填的失败，不是
//   硬件的读数。整卡复位一档不改：那一条由系统的 ResetFromTimeout / RestartFromTimeout 两步定界。
#define RKG_VID_SUB_RUN    0u   // 照常校验、入队、推队列
#define RKG_VID_SUB_HOLD   1u   // 照常校验、入队；复位成功之后才启动
#define RKG_VID_SUB_DEFER  2u   // 整卡复位期间：入队并登记延迟完成，不校验、不执行

static __inline uint32_t
RkgVidSubmitPlan (uint32_t Resetting, uint32_t TdrActive)
{
  if (TdrActive != 0u) {
    return RKG_VID_SUB_DEFER;
  }
  return (Resetting != 0u) ? RKG_VID_SUB_HOLD : RKG_VID_SUB_RUN;
}

// 复位第 1 步（清队列）要不要留下排着的作业。返回 1 = 留下：驱动自己因一个作业排的复位（超时、页错误、错误位、
//   进程销毁清掉了正在执行的队首），失败的或已判故障的那一个作业之外，排着的作业都没有启动过，复位成功之后照常执行
//   （厂商内核同样只移除被标为中止的任务 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/
//   mpp_common.c:917-975]）。返回 0 = 整队清：系统的单引擎复位、整卡复位与慢复位，以及越界的原因。系统在单引擎复位
//   之后按 LastAbortedFenceId 判定中止的范围，并以新的栅栏号重新提交受影响的包 [参考: ext-src/windows-driver-docs/
//   windows-driver-docs-pr/display/tdr-changes-in-windows-8.md:62-67]；慢复位是诊断要求的整引擎恢复。
static __inline uint32_t
RkgVidRstKeepQueued (uint32_t Why)
{
  switch (Why) {
  case RKG_VID_RST_WHY_TIMEOUT:
  case RKG_VID_RST_WHY_FAULT:
  case RKG_VID_RST_WHY_ERROR:
  case RKG_VID_RST_WHY_PURGE:
    return 1u;
  default:
    return 0u;
  }
}

// 复位第 1 步对队列里的一个作业：返回 1 = 清掉、按失败补报完成，0 = 留在队列里。KeepQueued 是 RkgVidRstKeepQueued 的
//   结果；IsHead = 这个作业是队首；HeadBusy = 队首已经启动、还没有报完成（VidJobBusy）；Faulted = 作业带
//   RKG_VID_JOB_F_FAULT（已判页错误或总线错）。KeepQueued 为 0 时一律清掉（整队清）。为 1 时只清正在执行或已判故障的
//   队首：它们执行过，留下会让放开"等复位"之后的推队列按 DTE_ADDR 再启动一遍；排在后面的作业一定没有启动过
//   （一个引擎同一时刻只执行队首）
static __inline uint32_t
RkgVidRstPurgeJob (uint32_t KeepQueued, uint32_t IsHead, uint32_t HeadBusy, uint32_t Faulted)
{
  if (KeepQueued == 0u) {
    return 1u;
  }
  return ((IsHead != 0u) && ((HeadBusy != 0u) || (Faulted != 0u))) ? 1u : 0u;
}

// 复位工作项返回之前要不要再排一次（vdec.c 的 vidRstWorkRoutine，在 VidRstLock 内判）。Again = 工作项开始执行之后
//   又来了一次复位请求（VidRstAgain）；Stopping = 正在下电（VidRstStopping）；WorkNull = 工作项指针为 NULL。
//   返回 1：Again 非 0、不在下电、工作项还在。复位体第 6 步推队列会在工作项里启动留队的作业，它在工作项清"已排队"
//   之前失败或遇到页错误时，DPC 的复位请求见"已排队"仍为 1 而排不进；不重排的话这次复位丢失，"等复位"没有人清，
//   节点停到系统的 TDR。下电置"停止中"之后不再重排，下电链轮询"已排队"归 0 因此一定等得到
static __inline uint32_t
RkgVidRstRequeue (uint32_t Again, uint32_t Stopping, uint32_t WorkNull)
{
  return ((Again != 0u) && (Stopping == 0u) && (WorkNull == 0u)) ? 1u : 0u;
}

// 工作项已在队列里或正在执行时到达的一次复位请求要不要记下"又来了一次"（vdec.c 的 vidRstRequest，在 VidRstLock 内判）。
//   Queued = "已排队"（VidRstQueued）；Resetting = "复位待处理"（VidResetAsk）。返回 1：Queued 非 0 且 Resetting 为 0，
//   即复位体已过第 5 步。推队列只在"复位待处理"为 0 时启动作业，因此需要重排的请求（第 6 步启动的作业失败或遇到
//   页错误）一定在第 5 步之后到达。Resetting 为 1 时请求并进当次执行、什么都不改：此时重排会让第二次复位把第 6 步
//   刚启动的正常作业当作正在执行的队首清掉。Queued 为 0 时返回 0（那时 vidRstRequest 直接排工作项）
static __inline uint32_t
RkgVidRstNoteAgain (uint32_t Queued, uint32_t Resetting)
{
  return ((Queued != 0u) && (Resetting == 0u)) ? 1u : 0u;
}

// 复位之后要不要把本引擎队列里剩下的作业整队清掉、按失败补报完成。UnitOk = 单元复位成功。
//   返回 1：单元复位失败，不论复位原因。复位失败之后引擎不可用、节点随即停住，队列里剩下的作业（第 1 步留下的，
//   以及复位期间按 RkgVidSubmitPlan 的 HOLD 入队的——整队清的复位也会有后者）不再有启动的机会，必须带错完成，
//   不报完成会让进程的等待永不结束。返回 0：复位成功，剩下的作业由第 6 步推队列启动
static __inline uint32_t
RkgVidRstFailPurgeRest (uint32_t UnitOk)
{
  return (UnitOk == 0u) ? 1u : 0u;
}

// 失败作业在上报完成之前、在 DPC 里先做一次同步软复位（vdec.c 的 vidJobDpcRun；引擎描述有 FailSoftReset 的只有两个
//   编码核）。返回 1 = 做：软复位成功时作业照常报失败，之后直接推队列，不排复位工作项、不置"复位待处理"，紧随其后到达的
//   提交照常入队执行；软复位失败时退回"置等复位、报完成、排复位工作项"。返回 0 = 不做，走那条异步复位路径。
//   要做的条件：本引擎有这一入口（HasEntry）；判定是失败或硬件超时（错误位、看门狗）；本引擎没有复位在排队或执行
//   （Resetting，即"复位待处理"）、整卡复位没有进行（TdrActive）、本引擎也不在"等复位"（Blocked：那是别的原因要的复位，
//   例如进程销毁清掉了正在执行的队首、留下扣住的影子页表，要由完整复位归还）。页错误（判定 4）不在此列：它要重新打开
//   IOMMU 分页，由复位工作项做。
//   理由：异步复位从排上到做完之间，提交按 RkgVidSubmitPlan 留在队列里，要等复位工作项做完才启动；用户态在失败帧的
//   栅栏完成之后立即提交下一帧，正好落在这一段里，同步软复位省掉这一段等待。厂商内核在失败任务收尾时先同步复位、再标完成
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2020-2034]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1837-1850]。厂商的复位在任务
//   队列的内核线程里做（可以睡眠），含 IOMMU 重新挂接，安全清除超时时还有 CRU 复位；DPC 里只做软复位（寄存器写与约 5 µs 的轮询），CRU 复位只在软复位
//   等不到安全清除时才要（厂商 rkvenc_reset 同一取舍），那时退回复位工作项
static __inline uint32_t
RkgVidFailSoftRst (uint32_t HasEntry, uint32_t Verdict, uint32_t Resetting, uint32_t TdrActive, uint32_t Blocked)
{
  if (HasEntry == 0u) {
    return 0u;
  }
  if ((Verdict != RKG_VID_JOB_FAIL) && (Verdict != RKG_VID_JOB_TIMEOUT)) {
    return 0u;
  }
  return ((Resetting == 0u) && (TdrActive == 0u) && (Blocked == 0u)) ? 1u : 0u;
}

// 失败作业（判为失败或硬件超时）的收尾动作（vdec.c 的 vidJobDpcRun）。Tried = RkgVidFailSoftRst 为 1、调过同步软复位；
//   SoftOk = 那次软复位成功。返回下列位的组合：
//   - PUMP：放锁、报完成之后直接推队列。
//   - DROP：在同一段 VidJobLock 里丢掉本引擎残留的状态待处理位（ISR 记下、DPC 还没有取走的 0x02C 读数）。DPC 取走待处理位
//     到软复位第 1 步屏蔽中断之间，硬件可能对失败的那一帧再报一次位，ISR 把它记进待处理位；不丢掉时，推队列启动的下一个
//     作业会在下一次 DPC 里被这批位判成失败或完成。异步复位那条路上，这批位到达时队列已清空、没有正在执行的作业，由 DPC 的
//     "没有正在执行的作业"一支丢弃，因此两条路的结果相同：新作业从没有残留位的状态开始。
//   - BLOCK：置"等复位"；RESET：放锁、报完成之后排复位工作项（置"复位待处理"，其后的提交按 RkgVidSubmitPlan 留队，复位成功之后才启动）。
//   软复位成功时只有 PUMP 与 DROP，"复位待处理"保持 0；没有调或不成功时是 BLOCK 与 RESET，与没有同步软复位时相同
#define RKG_VID_FAIL_END_PUMP   0x1u
#define RKG_VID_FAIL_END_DROP   0x2u
#define RKG_VID_FAIL_END_BLOCK  0x4u
#define RKG_VID_FAIL_END_RESET  0x8u

static __inline uint32_t
RkgVidFailEnd (uint32_t Tried, uint32_t SoftOk)
{
  if ((Tried != 0u) && (SoftOk != 0u)) {
    return RKG_VID_FAIL_END_PUMP | RKG_VID_FAIL_END_DROP;
  }
  return RKG_VID_FAIL_END_BLOCK | RKG_VID_FAIL_END_RESET;
}

// 视频节点的抢占请求怎样影响队列推进（vdec.c 的 vidJobPump、vidJobAnswerPreempt 与 RkgVidPreempt；单引擎节点与
//   两引擎节点同一份判定）。系统的要求：引擎被要求抢占时，必须让已经开始的 DMA 缓冲执行完，并取消全部还没有开始的
//   DMA 缓冲 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/mcdm-architecture.md:58]；上报
//   DMA_PREEMPTED 之后，系统把 LastCompletedFenceId 之后的提交都当作已被抢占 [参考: ext-src/windows-driver-docs-ddi/
//   wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkargcb_notify_interrupt_data.md:90]，并以新的栅栏号重新提交
//   [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-preemption.md:63]。因此应答之后再启动或
//   再上报应答时尚未开始的作业，报出的是系统已经撤回的栅栏号（蓝屏 0x119，子类型 1）。
//   入参：Ask = 有等着应答的抢占请求；Busy = 有作业正在执行，或有已经出队、还没有上报完成的作业（两引擎节点是
//   两个引擎之一）；WaitReset = 引擎在等复位（"等复位"标志非 0）；NotStarted = 队列里还没有开始的作业数（两引擎
//   节点含上报表里已有结果、排在未上报作业之后的暂存项）。判定次序：
//   1 没有请求 → 照常启动；
//   2 有请求、Busy → 不启动、不应答，等它结束（解码帧不能中途停下）；
//   3 有请求、在等复位、还有未开始的作业 → 不启动、不应答，复位完成后推队列时再判（复位的清队列会把它们按失败
//     上报，之后队列为空）；
//   4 其余 → 现在应答，未开始的作业全部摘下、释放、不报完成。在等复位但没有未开始的作业时同样现在应答：没有要
//     上报的作业，等下去只会让节点停到系统的抢占超时
#define RKG_VID_PRE_START   0u   // 没有请求：照常启动队首
#define RKG_VID_PRE_WAIT    1u   // 有请求：不启动、不应答
#define RKG_VID_PRE_ANSWER  2u   // 有请求：不启动、现在应答，摘下 Drop 个未开始的作业

typedef struct _RKG_VID_PRE_PLAN {
  uint32_t Act;       // RKG_VID_PRE_*
  uint32_t Start;     // 1 = 可以启动下一个作业
  uint32_t Answer;    // 1 = 现在上报 DMA_PREEMPTED
  uint32_t Drop;      // 应答时摘下的未开始作业数（只在 Answer 为 1 时非 0）
} RKG_VID_PRE_PLAN;

static __inline uint32_t
RkgVidPreemptPlan (uint32_t Ask, uint32_t Busy, uint32_t WaitReset, uint32_t NotStarted, RKG_VID_PRE_PLAN *Out)
{
  RKG_VID_PRE_PLAN P;

  P.Act = RKG_VID_PRE_ANSWER;
  if (Ask == 0u) {
    P.Act = RKG_VID_PRE_START;
  } else if (Busy != 0u) {
    P.Act = RKG_VID_PRE_WAIT;
  } else if ((WaitReset != 0u) && (NotStarted != 0u)) {
    P.Act = RKG_VID_PRE_WAIT;
  }
  P.Start = (P.Act == RKG_VID_PRE_START) ? 1u : 0u;
  P.Answer = (P.Act == RKG_VID_PRE_ANSWER) ? 1u : 0u;
  P.Drop = (P.Answer != 0u) ? NotStarted : 0u;
  if (Out != NULL) {
    *Out = P;
  }
  return P.Act;
}

// 整卡复位与慢复位对一个引擎做什么（vdec.c 的 RkgVidTdrReset、RkgVidSlowReset 按引擎循环调用）：这个引擎的计时器与
//   工作项建立过（RstInit，该单元的上电链建立，vdec1 在第一次提交之前补建）并且单元在运行时走它自己的复位体，否则只清
//   它的队列。四个引擎各判各的，不看别的引擎：只开编码、vdec0 不在运行时编码照样复位
#define RKG_VID_ADAPTER_PURGE    0u   // 只清队列与标志，不写寄存器（扣住的影子页表留给下电链或复位体还）
#define RKG_VID_ADAPTER_RECOVER  1u   // 走该引擎的复位体（经它的复位互斥）

static __inline uint32_t
RkgVidAdapterPlan (uint32_t RstInit, uint32_t Running)
{
  return ((RstInit != 0u) && (Running != 0u)) ? RKG_VID_ADAPTER_RECOVER : RKG_VID_ADAPTER_PURGE;
}

// 整卡复位的第二条入口（RestartFromTimeout）对一个引擎做什么（vdec.c 的 RkgVidTdrRestart 按引擎循环调用）。每一档都
//   先清这个引擎的"复位待处理"：窗口里到期的超时会置它，而工作项见整卡复位进行中直接退出、不清它
#define RKG_VID_RESTART_PURGE    0u   // 单元不在运行：清队列与标志
#define RKG_VID_RESTART_FAIL     1u   // 整卡复位失败：单元标为失效，置"等复位"并清队列（作业按失败上报）
#define RKG_VID_RESTART_KEEP     2u   // 单元已失效，或窗口里它的复位体没有完成："等复位"留着，推队列只报登记的延迟完成
#define RKG_VID_RESTART_RESUME   3u   // 清"等复位"并推队列：窗口期间登记的延迟完成按序报掉

// RstFail：本次整卡复位窗口里这个引擎的复位体没有完成（RKG_VID_JOB_ENG 的 VidRstLastFail）。复位体失败而不标失效的
//   两种情形（能否访问判定不通过、空页目录分配失败）单元没有复位过，与已失效一样不能放开"等复位"
static __inline uint32_t
RkgVidRestartPlan (uint32_t Running, uint32_t Failed, uint32_t Broken, uint32_t RstFail)
{
  if (Running == 0u) {
    return RKG_VID_RESTART_PURGE;
  }
  if (Failed != 0u) {
    return RKG_VID_RESTART_FAIL;
  }
  return ((Broken != 0u) || (RstFail != 0u)) ? RKG_VID_RESTART_KEEP : RKG_VID_RESTART_RESUME;
}

// ---- 两引擎节点的复位与清队列（VID-ENG-MCORE-FAULT） ----------------------------------------------------------------
// 系统要求的节点复位要动哪些引擎（vdec.c 的 RkgVidRecoverEngine）：节点的引擎集合里主引擎与第二引擎各一次，按引擎号
//   小的先（两个单元的复位互不依赖，依次执行便于在日志里分开两段）。返回个数（1 = 单引擎节点，2 = 两引擎节点），
//   Out 按次序填全局引擎号。集合为空（节点表还没发布、节点 0、主引擎没有在运行）时按单引擎：只有调用者给的主引擎；
//   主引擎不在集合里（防御路径）同样只有一个。第二引擎至多一个，因此找到第一个即止
static __inline uint32_t
RkgVidMcNodeResetEngines (uint32_t Set, uint32_t Master, uint32_t Out[2])
{
  uint32_t E;

  Out[0] = Master;
  Out[1] = Master;
  for (E = 0u; E < 32u; E++) {
    if (E == Master || (Set & (1u << E)) == 0u) {
      continue;
    }
    if (E < Master) {
      Out[0] = E;
      Out[1] = Master;
    } else {
      Out[1] = E;
    }
    return 2u;
  }
  return 1u;
}

// 系统要求的节点复位（DxgkDdiResetEngine）返回的 LastAbortedFenceId。系统把它与超时那一刻的快照比较：小于最后完成值
//   或大于最后提交值时蓝屏 0x119（子类型 0xA）；文档同时允许它取"硬件队列里的一个栅栏号"或"GPU 上最后完成的栅栏号"
//   （硬件队列在超时之后、复位回调之前已经排空的情形）[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/
//   display/tdr-changes-in-windows-8.md:88-96]。
//   两引擎节点里被中止的作业分属两个队列、栅栏号不连续；复位期间两个引擎的完成按提交次序上报，被中止的作业与
//   已经完成而暂存的作业都在这一轮里报出。因此取三者的最大：各引擎最后中止的栅栏号与节点最后上报的完成值。
//   只取"被中止的作业里最大的一个"时，它后面若还有暂存的完成在本轮报出，返回值会小于节点的最后完成值（系统判
//   0x119）；最大值一定不小于最后完成值、不大于最后提交值（中止的栅栏号都是提交过的）。没有中止的作业时它就是
//   最后完成值。
//   "最大"按 32 位栅栏号的回绕比较（(int32_t)(A - B) > 0，与 RkgVidMcAbortInRange 和 wddmif.h 的完成上报同一口径）：
//   栅栏号回绕之后，回绕前的大数在序上早于回绕后的小数，按无符号比较会选错。取值 0 表示"没有"：中止号为 0 时不参与，
//   最后上报值为 0（这个节点还没有报过完成）时取中止号
static __inline uint32_t
RkgVidMcAbortFence (uint32_t AbortMaster, uint32_t AbortSecond, uint32_t LastReported)
{
  uint32_t R = LastReported;

  if ((AbortMaster != 0u) && ((R == 0u) || ((int32_t)(AbortMaster - R) > 0))) {
    R = AbortMaster;
  }
  if ((AbortSecond != 0u) && ((R == 0u) || ((int32_t)(AbortSecond - R) > 0))) {
    R = AbortSecond;
  }
  return R;
}

// LastAbortedFenceId 在系统快照的"已完成、已提交"区间内：1 = 在区间内。单测用它证明本模块给出的值不会落在区间外
static __inline uint32_t
RkgVidMcAbortInRange (uint32_t Aborted, uint32_t LastCompleted, uint32_t LastSubmitted)
{
  return (((int32_t)(Aborted - LastCompleted) >= 0) && ((int32_t)(Aborted - LastSubmitted) <= 0)) ? 1u : 0u;
}

// QueryEngineStatus 对节点的回答（ddi.c 的 RkgVidEngineStatus 之前）：节点的任一引擎复位进行中时报告不响应（一小段
//   时间里的不响应只会让系统等一等；长期不响应会让系统做整卡恢复，而视频是可选功能），StallMs 取各引擎执行中作业的
//   较大者。单引擎节点与起点同一取值。返回 1 = 节点有引擎在复位
static __inline uint32_t
RkgVidMcNodeQuery (const uint32_t Reset[2], const uint32_t Stall[2], uint32_t *StallOut)
{
  if (StallOut != NULL) {
    *StallOut = (Stall[0] > Stall[1]) ? Stall[0] : Stall[1];
  }
  return ((Reset[0] != 0u) || (Reset[1] != 0u)) ? 1u : 0u;
}

// 清队列的补报段：从队首起连续属于本次清理的那一段才补报完成（InScope 是这一项属于本次清理，KeepSeen 是它之前
//   出现过不属于本次清理的作业）。遇到第一项不在范围里的即停：补报会越过还在执行的栅栏号，让它的真实完成被单调性
//   检查丢掉，而单元还在为它写内存。进程销毁时被清出的作业分属节点上的两个引擎，每套队列各判各的
static __inline uint32_t
RkgVidPurgeReports (uint32_t InScope, uint32_t KeepSeen)
{
  return (((InScope != 0u) && (KeepSeen == 0u)) ? 1u : 0u);
}

// DPC 里一次故障读数的动作（四个视频引擎同一个判定，vdec.c 的 vidJobDpcRun）。两种时机由引擎描述的 WaitEnd 给出：
//   WaitEnd 为 0（vdec0、AV1 与 vdec1）时第一次故障记录现场、上报并立刻复位；为 1（编码核 0）时照厂商，故障的中断里把该
//   IOMMU 的两组 INT_MASK 写 0（不发"页错误已处理"，同一个故障不会反复进 ISR；本驱动在 ISR 的 RkgVidMmuIsrGroup 里做），
//   作业照常执行到硬件看门狗（0x02C 的 bit8）或软件超时（RKG_VID_JOB_TIMEOUT_US，1.2 s，严格早于 TDR 的 2 s）为止，
//   之后才复位
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iommu.c:480-485]。
#define RKG_VID_PFA_IGNORE  0u   // 不动作：没有中断，或解码引擎的作业已判过故障（等复位，迟到的读数不算）
#define RKG_VID_PFA_LOG     1u   // 故障而没有在飞的作业：只记日志与计数（没有可填的栅栏号）
#define RKG_VID_PFA_COUNT   2u   // 复位期间，或作业已判过故障之后的又一个故障：只计数，不读也不写 MMIO
#define RKG_VID_PFA_REPORT  3u   // 第一次故障：记录现场；WaitEnd 为 0 时随即复位，为 1 时等看门狗或软件超时
#define RKG_VID_PFA_END     4u   // WaitEnd 为 1、已判过故障的作业遇到硬件看门狗：按失败上报，随后复位（页错误那一档）

// HaveJob 是"本引擎队首非空且正在执行"，Resetting 是本引擎的复位待处理标志，Kind 是故障解码出的种类，Faulted 是
//   队首带不带"已判故障"，Watchdog 是这一次状态读数里的硬件超时位。已判故障的作业等看门狗时，ISR 已把两组屏蔽写 0，
//   看门狗那一次中断不带 IOMMU 读数（Kind 为 0），因此看门狗的判定排在"没有中断"之前；复位期间不收尾，交给复位
static __inline uint32_t
RkgVidPfAction (uint32_t WaitEnd, uint32_t HaveJob, uint32_t Resetting, uint32_t Kind, uint32_t Faulted,
                uint32_t Watchdog)
{
  if (Faulted != 0u) {
    if (WaitEnd == 0u) {
      return RKG_VID_PFA_IGNORE;
    }
    if ((Resetting == 0u) && (Watchdog != 0u)) {
      return RKG_VID_PFA_END;
    }
    return (Kind == RKG_VID_MMU_FLT_NONE) ? RKG_VID_PFA_IGNORE : RKG_VID_PFA_COUNT;
  }
  if (Kind == RKG_VID_MMU_FLT_NONE) {
    return RKG_VID_PFA_IGNORE;
  }
  if (Resetting != 0u) {
    return RKG_VID_PFA_COUNT;
  }
  return (HaveJob == 0u) ? RKG_VID_PFA_LOG : RKG_VID_PFA_REPORT;
}

// 页错误上报的栅栏号：肇事作业的栅栏号不低于节点 1 的最后上报值（系统的完成值按它抬，报低了判 0x119 子类型 1），
//   低于时改报最后上报值。返回要报的编号；Raised 非空时填 1 表示改报过。
//   "低于"按 32 位栅栏号的回绕比较（(int32_t)(A - B) < 0），最后上报值为 0（还没有报过完成）时不改报：与 wddmif.h 的
//   RkgFenceReportFaulted 同一口径
static __inline uint32_t
RkgVidPfFence (uint32_t JobFenceId, uint32_t LastFenceId, uint32_t *Raised)
{
  uint32_t Low = ((LastFenceId != 0u) && ((int32_t)(JobFenceId - LastFenceId) < 0)) ? 1u : 0u;

  if (Raised != NULL) {
    *Raised = Low;
  }
  return (Low != 0u) ? LastFenceId : JobFenceId;
}

// 故障地址本应有没有映射：1 = 本应有（4 GiB 以下、预留区之外、0xFFE00000 以下三条都成立），0 = 本就没有。
//   两种都按页错误上报，系统的处理相同，差别只在日志（影子页表被改写之后没有同步，还是用户态给了越界的地址）。
static __inline uint32_t
RkgVidPfShouldMap (uint64_t Iova, uint64_t ResvStart, uint64_t ResvSize)
{
  return RkgVidShadAllow(Iova, ResvStart, ResvSize);
}

// 页错误的读回诊断（docs\video\iommu\shadow-tables\design.md"出错时的读回诊断"）：故障地址在三处的样子——两组
//   DTE_ADDR 的读回、影子目录项与它指向的影子页表项、GPU 页表的叶描述符。解码与判定写成纯函数；读表在 vdec.c
//   （PASSIVE，按物理地址读），本段不访问内存。
typedef struct _RKG_VID_PF_WALK {
  uint32_t Iova;          // 故障地址（PAGE_FAULT_ADDR 的读数）
  uint32_t DirIdx;        // 影子目录项的下标 = Iova [31:22]
  uint32_t PteIdx;        // 影子页表项的下标 = Iova [21:12]
  uint32_t DirValid;      // 影子目录项的 bit0
  uint64_t PtPa;          // 影子目录项解出的页表页物理地址（无效项也照位解出，只进日志）
  uint32_t PteValid;      // 影子页表项的 bit0（目录项无效时为 0）
  uint32_t PteFlags;      // 影子页表项的 [3:0]：bit0 有效、bit1 可读、bit2 可写、bit3 安全位
  uint64_t ShadPa;        // 影子页表项解出的物理地址加页内偏移；页表项无效时为 0
  uint32_t GpuMapped;     // GPU 页表的叶描述符低 2 位为 3
  uint64_t GpuPa;         // 叶描述符的 [47:12] 加页内偏移；没有映射时为 0
  uint32_t Same;          // 1 = 两边都有映射且物理地址相同
} RKG_VID_PF_WALK;

// 解码。DirEnt、PteEnt 是读到的影子目录项与页表项原值（目录项无效时调用者不读页表项，传 0）；GpuLeaf 是 GPU 页表在
//   该地址的叶描述符（走表没有走到叶时传 0）。影子表项的编码见 RkgVidMmuEnt，GPU 描述符的格式见 RKG_VID_SHAD_DESC_*。
static __inline void
RkgVidPfWalkDecode (uint32_t Iova, uint32_t DirEnt, uint32_t PteEnt, uint64_t GpuLeaf, RKG_VID_PF_WALK *Out)
{
  RKG_VID_PF_WALK W;
  uint64_t        Off = (uint64_t)(Iova & 0xFFFu);

  W.Iova = Iova;
  W.DirIdx = Iova >> RKG_VID_SHAD_DIR_SHIFT;
  W.PteIdx = (Iova >> RKG_VID_SHAD_PAGE_SHIFT) & (RKG_VID_SHAD_PT_ENTRIES - 1u);
  W.DirValid = DirEnt & RKG_VID_MMU_ENT_VALID;
  W.PtPa = RkgVidMmuEntPa(DirEnt);
  W.PteValid = (W.DirValid != 0u) ? (PteEnt & RKG_VID_MMU_ENT_VALID) : 0u;
  W.PteFlags = (W.DirValid != 0u) ? (PteEnt & RKG_VID_MMU_ENT_FLAGS) : 0u;
  W.ShadPa = (W.PteValid != 0u) ? (RkgVidMmuEntPa(PteEnt) | Off) : 0ull;
  W.GpuMapped = ((GpuLeaf & RKG_VID_SHAD_DESC_TYPE) == RKG_VID_SHAD_DESC_TYPE) ? 1u : 0u;
  W.GpuPa = (W.GpuMapped != 0u) ? ((GpuLeaf & RKG_VID_SHAD_DESC_PA) | Off) : 0ull;
  W.Same = ((W.PteValid != 0u) && (W.GpuMapped != 0u) && (W.ShadPa == W.GpuPa)) ? 1u : 0u;
  *Out = W;
}

// 判定是哪一层出错。按下面的次序取第一条成立的：
//   DTE_ADDR 不是本作业的目录（切换页目录那一层）→ 有一张表读不到（诊断不完整）→ GPU 页表在这个地址没有映射
//   （驻留与 GPU 页表那一层；影子按设计也没有映射）→ 影子目录项无效 → 影子页表项无效 → 影子与 GPU 页表的物理地址
//   不同（这三条是影子同步那一层）→ 影子页表项缺这次访问要的可读或可写位 → 都一致（寄存器与内存里的表都对，
//   单元用的却不是这份表：TLB、切换顺序或表写入对 IOMMU 的可见性）。
//   DteOk 为 1 表示两组的读回都与本作业的写值一致（RkgVidMmuDteSame）；ReadOk 为 0 表示影子或 GPU 页表有一处读不到；
//   Write 为 1 表示故障是写访问。
#define RKG_VID_PFW_DTE           0u
#define RKG_VID_PFW_READ          1u
#define RKG_VID_PFW_GPU           2u
#define RKG_VID_PFW_SHAD_DIR      3u
#define RKG_VID_PFW_SHAD_PTE      4u
#define RKG_VID_PFW_SHAD_PA       5u
#define RKG_VID_PFW_PERM          6u
#define RKG_VID_PFW_AGREE         7u
#define RKG_VID_PFW_COUNT         8u

static __inline uint32_t
RkgVidPfWalkJudge (uint32_t DteOk, uint32_t ReadOk, uint32_t Write, const RKG_VID_PF_WALK *W)
{
  uint32_t Need = (Write != 0u) ? RKG_VID_MMU_ENT_WRITE : RKG_VID_MMU_ENT_READ;

  if (DteOk == 0u) {
    return RKG_VID_PFW_DTE;
  }
  if (ReadOk == 0u) {
    return RKG_VID_PFW_READ;
  }
  if (W->GpuMapped == 0u) {
    return RKG_VID_PFW_GPU;
  }
  if (W->DirValid == 0u) {
    return RKG_VID_PFW_SHAD_DIR;
  }
  if (W->PteValid == 0u) {
    return RKG_VID_PFW_SHAD_PTE;
  }
  if (W->Same == 0u) {
    return RKG_VID_PFW_SHAD_PA;
  }
  if ((W->PteFlags & Need) == 0u) {
    return RKG_VID_PFW_PERM;
  }
  return RKG_VID_PFW_AGREE;
}

// 判定名（诊断行的 layer 字段写它）
static __inline const char *
RkgVidPfWalkName (uint32_t Verdict)
{
  switch (Verdict) {
  case RKG_VID_PFW_DTE:      return "directory switch: DTE_ADDR does not hold this job's directory";
  case RKG_VID_PFW_READ:     return "incomplete: a table could not be read";
  case RKG_VID_PFW_GPU:      return "GPU page table: no mapping at this address (residency)";
  case RKG_VID_PFW_SHAD_DIR: return "shadow sync: directory entry invalid";
  case RKG_VID_PFW_SHAD_PTE: return "shadow sync: page table entry invalid";
  case RKG_VID_PFW_SHAD_PA:  return "shadow sync: shadow and GPU page table point to different pages";
  case RKG_VID_PFW_PERM:     return "shadow entry: the read or write bit for this access is clear";
  case RKG_VID_PFW_AGREE:    return "registers and tables agree: TLB, switch order or table visibility";
  default:                   return "?";
  }
}

// VSI 影子表的读回诊断解码（AV1 的页错误）：PTA 页 → 目录项 → 页表项 → GPU 页表的叶描述符。与第 2 版的三处不同：
//   目录项只存 32 位页表页地址（RkgVidVsiDtePa），页表项的高 8 位在 [11:4]（RkgVidVsiPtePa），没有可读位。
//   PtaEnt 是 PTA 页第 0 项（只用于日志，不参与判定），DirEnt 与 PteEnt 是读到的原值；目录项无效时调用者不读页表项，
//   传 0。GpuLeaf 与第 2 版相同（GPU 页表在该地址的叶描述符，走表没有走到叶时传 0）。
static __inline void
RkgVidPfWalkDecodeVsi (uint32_t Iova, uint32_t DirEnt, uint32_t PteEnt, uint64_t GpuLeaf, RKG_VID_PF_WALK *Out)
{
  RKG_VID_PF_WALK  W;
  RKG_VID_VSI_SLOT S = RkgVidVsiSlot(Iova);
  uint64_t         Off = (uint64_t)(Iova & 0xFFFu);

  W.Iova = Iova;
  W.DirIdx = S.Dir;
  W.PteIdx = S.Pte;
  W.DirValid = DirEnt & RKG_VID_VSI_DTE_VALID;
  W.PtPa = RkgVidVsiDtePa(DirEnt);
  W.PteValid = (W.DirValid != 0u) ? (PteEnt & RKG_VID_VSI_PTE_VALID) : 0u;
  W.PteFlags = (W.DirValid != 0u) ? (PteEnt & (RKG_VID_VSI_PTE_VALID | RKG_VID_VSI_PTE_WRITE)) : 0u;
  W.ShadPa = (W.PteValid != 0u) ? (RkgVidVsiPtePa(PteEnt) | Off) : 0ull;
  W.GpuMapped = ((GpuLeaf & RKG_VID_SHAD_DESC_TYPE) == RKG_VID_SHAD_DESC_TYPE) ? 1u : 0u;
  W.GpuPa = (W.GpuMapped != 0u) ? ((GpuLeaf & RKG_VID_SHAD_DESC_PA) | Off) : 0ull;
  W.Same = ((W.PteValid != 0u) && (W.GpuMapped != 0u) && (W.ShadPa == W.GpuPa)) ? 1u : 0u;
  *Out = W;
}

// VSI 的判定：与第 2 版同一层次序，但没有读写方向位（0x384 的三个状态位不区分读与写），也没有可读位，因此不判
//   "这一位访问要的权限位"。DteOk 为 1 表示 0x38C 的读回与本作业写进去的 PTA 页地址相同。
static __inline uint32_t
RkgVidPfWalkJudgeVsi (uint32_t DteOk, uint32_t ReadOk, const RKG_VID_PF_WALK *W)
{
  if (DteOk == 0u) {
    return RKG_VID_PFW_DTE;
  }
  if (ReadOk == 0u) {
    return RKG_VID_PFW_READ;
  }
  if (W->GpuMapped == 0u) {
    return RKG_VID_PFW_GPU;
  }
  if (W->DirValid == 0u) {
    return RKG_VID_PFW_SHAD_DIR;
  }
  if (W->PteValid == 0u) {
    return RKG_VID_PFW_SHAD_PTE;
  }
  if (W->Same == 0u) {
    return RKG_VID_PFW_SHAD_PA;
  }
  return RKG_VID_PFW_AGREE;
}

// ---- 作业校验：提交私有数据的长度、条目上限与标了地址的条数 -----------------------------------------------------
// 一条提交的逐条核对（七步、三个单元的可写表与地址表、原因码与出参）在 video_wtab.h，与用户态的写表库共用一份。本段只
//   放内核提交入口要的三件事：按单元取私有数据的长度与条目上限、按用户态私有数据的长度决定拷多少字节、数标了地址的条数。
//   条目的编码 RKG_VID_REG_ENTRY 与头的字段 RKG_VID_SUB_PRIV 在 rk3588gpu_wddm.h。

// 提交私有数据按单元取长度、条目上限与要拷进队列的字节数。单元 3（VEPU580）是编码核，每帧整套写七段寄存器，用的是
//   大的一份（2048 条的写表 16400 B，再接 8 字节的用户序号，共 16408 B）；单元 6（VEPU121）的私有数据与单元 3 同一份
//   （写表之后接 8 字节的用户序号，16408 B；每帧 184 条，条目上限按校验的 384 收，不用写表能放下的 2048）；单元 8（IEP2）
//   也按这一份 16408 B。单元 1、2、
//   4（VDPU121）、5（rkjpegd）与 7（RGA3，一张写表 48 条）是按 384 条、3088 B 的那一份收（VDPU121 一帧约 107 条、
//   rkjpegd 约 17 条、RGA3 恰 48 条，都在 384 之内）。单元号不认识时（含 0：节点表还没发布，提交路径沿用改动前的长度）
//   按解码的那一份——编码、单元 6 与单元 8 的格式要对应的节点在节点表里才受理，那一支不会走到这里。三个纯函数与
//   rk3588gpu_wddm.h 的结构一一对应，vdec.c 的提交入口（取长度、分配副本）与 ddi.c 的建上下文（报
//   DmaBufferPrivateDataSize）都只查这里，不另写数字。
static __inline uint32_t
RkgVidSubPrivSize (uint32_t Unit)
{
  return ((RkgpuVidIsEncUnit(Unit) != 0u) || (Unit == RKG_VID_SUB_UNIT_IEP2))
             ? RKG_VID_SUB_ENC_PRIV_SIZE : RKG_VID_SUB_PRIV_SIZE;
}

static __inline uint32_t
RkgVidSubMaxEntries (uint32_t Unit)
{
  if (Unit == RKG_VID_SUB_UNIT_VEPU580) {
    return RKG_VID_SUB_MAX_ENTRIES_VEPU580;
  }
  return (Unit == RKG_VID_SUB_UNIT_VEPU121) ? RKG_VID_SUB_MAX_ENTRIES_VEPU121 : RKG_VID_SUB_MAX_ENTRIES;
}

// 提交私有数据长度的判定结果：区分受理、无用户态私有数据、缓冲容量不足与用户态私有数据长度不合法。
#define RKG_VID_SUB_LEN_OK     0u   // 长度合法，按 CopySize 复制写表（包含用户序号时 HasUserSeq 为 1）
#define RKG_VID_SUB_LEN_EMPTY  1u   // DmaBufferUmdPrivateDataSize 为 0（无用户态私有数据）
#define RKG_VID_SUB_LEN_BUF    2u   // 整块缓冲 DmaBufferPrivateDataSize 小于用户态私有数据长度
#define RKG_VID_SUB_LEN_SIZE   3u   // 用户态私有数据长度不等于本单元允许的长度

typedef struct _RKG_VID_SUB_PRIV_PLAN {
  uint32_t Reason;       // RKG_VID_SUB_LEN_*
  uint32_t CopySize;     // 要复制进队列副本的字节数；拒绝时为 0
  uint32_t HasUserSeq;   // 1 = 尾部包含 8 字节用户序号（解码 3096 字节，编码与 IEP2 16408 字节）；0 = 不包含
  uint32_t UserSeqOff;   // 用户序号在副本中的字节偏移；HasUserSeq 为 0 时为 0
} RKG_VID_SUB_PRIV_PLAN;

// 判定提交私有数据长度并计算副本大小与用户序号位置；任意 IRQL 无锁纯函数；返回 CopySize，Out 非空时写入完整判定结果。
//   解码单元（单元 1、2、4、5）受理 3088 字节（无用户序号）与 3096 字节（含 8 字节用户序号）两种长度；
//   编码单元与 IEP2（单元 3、6、8）仅受理 16408 字节；RGA3（单元 7）与未知单元仅受理 3088 字节；其余长度一律拒绝。
static __inline uint32_t
RkgVidSubPrivPlan (uint32_t Unit, uint32_t UmdSize, uint32_t BufSize, RKG_VID_SUB_PRIV_PLAN *Out)
{
  RKG_VID_SUB_PRIV_PLAN P;

  P.Reason = RKG_VID_SUB_LEN_OK;
  P.CopySize = 0u;
  P.HasUserSeq = 0u;
  P.UserSeqOff = 0u;
  if (UmdSize == 0u) {
    P.Reason = RKG_VID_SUB_LEN_EMPTY;
  } else if (BufSize < UmdSize) {
    P.Reason = RKG_VID_SUB_LEN_BUF;
  } else if (RkgpuVidIsDecUnit(Unit) != 0u) {
    if (UmdSize == RKG_VID_SUB_PRIV_SIZE) {
      P.CopySize = RKG_VID_SUB_PRIV_SIZE;
    } else if (UmdSize == RKG_VID_SUB_DEC_PRIV_SIZE) {
      P.CopySize = RKG_VID_SUB_DEC_PRIV_SIZE;
      P.HasUserSeq = 1u;
      P.UserSeqOff = RKG_VID_SUB_PRIV_SIZE;
    } else {
      P.Reason = RKG_VID_SUB_LEN_SIZE;
    }
  } else if ((RkgpuVidIsEncUnit(Unit) != 0u) || (Unit == RKG_VID_SUB_UNIT_IEP2)) {
    if (UmdSize == RKG_VID_SUB_ENC_PRIV_SIZE) {
      P.CopySize = RKG_VID_SUB_ENC_PRIV_SIZE;
      P.HasUserSeq = 1u;
      P.UserSeqOff = RKG_VID_SUB_PRIV_SIZE_VEPU580;
    } else {
      P.Reason = RKG_VID_SUB_LEN_SIZE;
    }
  } else {
    if (UmdSize == RKG_VID_SUB_PRIV_SIZE) {
      P.CopySize = RKG_VID_SUB_PRIV_SIZE;
    } else {
      P.Reason = RKG_VID_SUB_LEN_SIZE;
    }
  }
  if (Out != NULL) {
    *Out = P;
  }
  return P.CopySize;
}

// 返回提交私有数据长度判定的原因说明串（英文，供内核日志输出）；任意 IRQL 无锁纯函数。
static __inline const char *
RkgVidSubPrivReasonName (uint32_t Reason)
{
  switch (Reason) {
  case RKG_VID_SUB_LEN_OK:    return "ok";
  case RKG_VID_SUB_LEN_EMPTY: return "umd private data length is 0";
  case RKG_VID_SUB_LEN_BUF:   return "umd private data length exceeds buffer length";
  default:                    return "invalid umd private data length";
  }
}

// 返回本单元允许的提交私有数据长度说明串（英文，供拒绝日志输出期望长度）；任意 IRQL 无锁纯函数。
static __inline const char *
RkgVidSubPrivWantText (uint32_t Unit)
{
  if (RkgpuVidIsDecUnit(Unit) != 0u) {
    return "3088- or 3096-byte";
  }
  if ((RkgpuVidIsEncUnit(Unit) != 0u) || (Unit == RKG_VID_SUB_UNIT_IEP2)) {
    return "16408-byte";
  }
  return "3088-byte";
}

// 计算提交入口应复制的写表副本字节数；任意 IRQL 无锁纯函数；合法时返回要复制的字节数，拒绝时返回 0。
static __inline uint32_t
RkgVidSubCopySize (uint32_t Unit, uint32_t UmdSize, uint32_t BufSize)
{
  return RkgVidSubPrivPlan(Unit, UmdSize, BufSize, NULL);
}

// 判定解码作业结束时是否写入结果环并生成结果项；任意 IRQL 无锁纯函数；
//   返回 1 表示应将 Out 写入本解码上下文的结果环，0 表示不写环（未携带用户序号或 UserSeq 为 0）。
//   当 HasFault 非 0 时（DPC 已判定页错误或 IOMMU 总线错，随后由清队列或超时路径完成），判定固定记为 RKG_VID_JOB_FAULT，
//   状态读数取 DPC 记录的 FaultStatus 与 FaultMmu（ReadOk = 1）。
static __inline uint32_t
RkgVidDecResultBuild (uint32_t HasUserSeq, uint64_t UserSeq, uint32_t Fence, uint32_t HasFault, uint32_t Verdict,
                      uint32_t Read, const uint32_t *IsrStatus, uint32_t FaultStatus, uint32_t FaultMmu,
                      rkgpu_video_dec_result *Out)
{
  if ((HasUserSeq == 0u) || (UserSeq == 0ull)) {
    return 0u;
  }
  if (HasFault != 0u) {
    RkgpuVdecResultFill(Out, Fence, RKG_VID_JOB_FAULT, 1u, FaultStatus, FaultMmu);
  } else if ((Read != 0u) && (IsrStatus != NULL)) {
    RkgpuVdecResultFill(Out, Fence, Verdict, 1u, *IsrStatus, 0u);
  } else {
    RkgpuVdecResultFill(Out, Fence, Verdict, 0u, 0u, 0u);
  }
  return 1u;
}

// 解码核出错状态字是否读到：视频不在运行或窗口没有映射时 vidDecErrSnap 一笔不读，七个原值全填 0xFFFFFFFF。
//   返回 1 = 读到；任意 IRQL 无锁纯函数
static __inline uint32_t
RkgVidDecErrRead (const RKG_VID_DEC_ERR *E)
{
  uint32_t I;

  if (E == NULL) {
    return 0u;
  }
  for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
    if (E->Raw[I] != 0xFFFFFFFFu) {
      return 1u;
    }
  }
  return 0u;
}

// 把解码核的出错状态字与判定所用的 0x380 读数归成 RKGPU_VDEC_SERR_* 位（含义与出处见 rk3588gpu_wddm.h）。
//   没有读到时返回 0。任意 IRQL 无锁纯函数
static __inline uint32_t
RkgVidDecStreamErr (const RKG_VID_DEC_ERR *E, uint32_t Sta)
{
  uint32_t Bits = 0u;

  if (RkgVidDecErrRead(E) == 0u) {
    return 0u;
  }
  if (E->FrameError != 0u) {
    Bits |= RKGPU_VDEC_SERR_FRAME;
  }
  if (E->StrmdDetect != 0u) {
    Bits |= RKGPU_VDEC_SERR_DETECT;
  }
  if (E->StrmdStatus != 0u) {
    Bits |= RKGPU_VDEC_SERR_STRMD;
  }
  if (E->ColmvRefIdx != 0u) {
    Bits |= RKGPU_VDEC_SERR_COLMV;
  }
  if ((Sta & RKG_VID_JOB_ST_BUFEMPTY) != 0u) {
    Bits |= RKGPU_VDEC_SERR_BUFEMPTY;
  }
  if (E->ErrMbCount != 0u) {
    Bits |= RKGPU_VDEC_SERR_ERRMBS;
  }
  return Bits;
}

// 把作业锁存的码流错误写进结果项（RkgVidDecResultBuild 之后调用）。只在作业有解码核读数（HaveErr 非 0）、结果项来自
//   硬件判定（ReadOk 为 1）且不是页错误时写；其余情形三个字段保持 0。任意 IRQL 无锁纯函数
static __inline void
RkgVidDecResultErrSet (rkgpu_video_dec_result *Out, uint32_t HaveErr, uint32_t StreamErr, uint32_t ErrMbs)
{
  if ((Out == NULL) || (HaveErr == 0u) || (Out->ReadOk == 0u) || (Out->Verdict == RKG_VID_JOB_FAULT)) {
    return;
  }
  Out->ErrRead = 1u;
  Out->StreamErr = StreamErr;
  Out->ErrMbs = ErrMbs;
}

// 编码单元的纯逻辑（作业步骤、复位、电源链）。放在这里：它用到本节之前的取值
#include "video_venc_calc.h"

// 通过校验的提交里标了地址的条数：提交通过那一行日志的第四个字段。越界的条目数按本单元的
//   条目上限读，只为不越界（越界的提交在校验的第 2 步就被拒，不会走到写日志这一步）。上限由调用者给
//   （RkgVidSubMaxEntries：单元 1、2、4、5、6、7 是 384，单元 3 是 2048）：队列副本按本单元的长度分配，读满上限之外的条目不合法
static __inline uint32_t
RkgVidValidIovaCountMax (const RKG_VID_SUB_PRIV *Priv, uint32_t MaxEntries)
{
  uint32_t Count;
  uint32_t N = 0u;
  uint32_t I;

  if (Priv == NULL) {
    return 0u;
  }
  Count = Priv->Count;
  if (Count > MaxEntries) {
    Count = MaxEntries;
  }
  for (I = 0u; I < Count; I++) {
    if ((Priv->Entry[I].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      N++;
    }
  }
  return N;
}

// 解码单元（条目上限 384）的同一计数：单测与解码的调用点用它，行为与加编码单元之前相同
static __inline uint32_t
RkgVidValidIovaCount (const RKG_VID_SUB_PRIV *Priv)
{
  return RkgVidValidIovaCountMax(Priv, RKG_VID_SUB_MAX_ENTRIES);
}

// ---- 节点与上下文：节点表、节点数、视频上下文私有数据的受理、依赖引擎组与引擎状态 ----------------------------------------
// 依据 docs\video\engine\nodes\{design,reference}.md。视频单元不是独立的适配器，而是 GPU 适配器上的第二到第五个
//   节点：节点 0 是 3D（只计算变体报 OTHER），节点 1 起是在运行的视频单元——vdec0（VDPU381）、AV1（VDPU981）、编码核 0
//   （VEPU580）、VDPU121 与 rkjpegd，即按引擎号的次序编成连续的节点序，跳过的单元不占号。第二引擎（vdec1，与编码核 1）
//   不产生自己的节点：节点由主引擎产生（只为主引擎
//   编号），一个节点的引擎集合是主引擎与以它为主引擎、建表时在运行的引擎（RKG_VID_NODE.Set，取法 RkgVidNodeEngines）。
//   节点表（RKG_VID_NODE_TABLE）给出每个节点序对应的主引擎号、单元号、引擎类型、名字与引擎集合；它由启动设备算一次
//   （qai.c 的 RkgVidNodesSet），停止设备清零，其间只读。本段只有判定，
//   不引用显存与寄存器的任何结构：调用点（qai.c 的 RkgVidNodesSet、ddi.c 的四个查询入口与建上下文、vdec.c 的提交与上报）
//   负责取输入、写字段与写日志；按节点序回答的查询一律查节点表，不按节点序写死。各项都在主机单测里逐值核对。

// 节点序。vdec0 排在最前、AV1 排在 vdec0 之后，两者可用时总是节点 1 与节点 2；编码核 0、VDPU121、rkjpegd 依次排在
//   其后，可用时取前面单元之后的下一个节点序（前面有哪个单元没起来就往前移）。节点序不小于 RKG_VID_NODE_COUNT_MAX 的请求一律按"超出节点数"拒绝
#define RKG_VID_NODE_3D            0u   // 节点 0：3D，不走节点表（元数据由 ddi.c 原有的分支给）
#define RKG_VID_NODE_DECODE        1u   // vdec0（VDPU381）的节点序；vdec1 在运行时是这一节点的第二引擎，不占节点序
#define RKG_VID_NODE_AV1           2u   // AV1（VDPU981）的节点序
// 视频节点的最大节点序：每个主引擎最多一个节点，因此等于主引擎数（RKG_VID_ENGINE_MASTER_COUNT）。它是上限，不是报出的
//   节点数（报出的节点数是节点表的 Count，按哪些单元在运行算出）；主引擎数加 1 时上限随之加 1，单元没有起来时报出的
//   节点数不变。第二引擎（vdec1 与编码核 1）不占节点序，加它们的描述不改这个上限
#define RKG_VID_NODE_MAX           RKG_VID_ENGINE_MASTER_COUNT
#define RKG_VID_NODE_COUNT_MAX     (RKG_VID_NODE_MAX + 1u)   // 报出的节点数上限（含节点 0）

// 引擎号（RKG_VID_ENGINE_*）在本文件"按引擎的复位动作清单"之前定义：复位动作清单要按引擎数判越界

// 节点的引擎类型。ddi.c 把它们映射到 DXGK_ENGINE_TYPE_VIDEO_DECODE / DXGK_ENGINE_TYPE_VIDEO_ENCODE /
//   DXGK_ENGINE_TYPE_VIDEO_PROCESSING（SDK 的 DXGK_ENGINE_TYPE 枚举：VIDEO_DECODE 2、VIDEO_ENCODE 3、VIDEO_PROCESSING 4）
#define RKG_VID_NODE_TYPE_NONE     0u
#define RKG_VID_NODE_TYPE_DECODE   1u
#define RKG_VID_NODE_TYPE_ENCODE   2u
#define RKG_VID_NODE_TYPE_PROC     3u   // 视频处理节点（RGA3 的二维加速与 IEP2 的去隔行）：ddi.c 映射到 DXGK_ENGINE_TYPE_VIDEO_PROCESSING

// 节点的名字编号：经 RkgVidNodeNameText 映射为共享头的节点名串，供元数据的 FriendlyName 与日志行共用
#define RKG_VID_NODE_NAME_NONE     0u
#define RKG_VID_NODE_NAME_VDPU381  1u
#define RKG_VID_NODE_NAME_VDPU981  2u
#define RKG_VID_NODE_NAME_VEPU580  3u
#define RKG_VID_NODE_NAME_VDPU121  4u
#define RKG_VID_NODE_NAME_RKJPEGD  5u
// VEPU121 的四个节点各是一个编码核（每核一个引擎、一个节点），名字串在共享头（RKG_VID_NODE_NAME_STR_VEPU121_0～3）；
//   四个节点接在 rkjpegd 节点之后，节点序按引擎号次序（RkgVidNodeLayoutEng）
#define RKG_VID_NODE_NAME_VEPU121_0 6u
#define RKG_VID_NODE_NAME_VEPU121_1 7u
#define RKG_VID_NODE_NAME_VEPU121_2 8u
#define RKG_VID_NODE_NAME_VEPU121_3 9u
// RGA3（两核一个视频处理节点，名字串在共享头 RKG_VID_NODE_NAME_STR_RGA3）：名字编号接在 VEPU121 四个之后；节点接在
//   VEPU121 四个节点之后（RkgVidNodeLayoutEng 的同一规则，节点表的两项随两核的引擎描述一起加）
#define RKG_VID_NODE_NAME_RGA3     10u
// IEP2（去隔行，一个视频处理节点，名字串在共享头 RKG_VID_NODE_NAME_STR_IEP2）：名字编号接在 RGA3 之后；节点接在
//   RGA3 节点之后（同一规则，节点表的一项随它的引擎描述一起加）
#define RKG_VID_NODE_NAME_IEP2     11u

// 节点表的一项：节点序 → 主引擎号、单元号、引擎类型、名字与引擎集合。空项的引擎号是 RKG_VID_ENGINE_COUNT、单元号是 0，
//   查表得到的"没有引擎""没有单元"因此与越界的节点序同一个答案
typedef struct _RKG_VID_NODE {
  uint32_t EngIx;   // 主引擎的引擎号（RKG_VID_ENGINE_*）；RKG_VID_ENGINE_COUNT = 这一项不是视频节点
  uint32_t Unit;    // 提交私有数据必须写的单元号（RKG_VID_SUB_UNIT_*）；0 = 没有单元
  uint32_t Type;    // RKG_VID_NODE_TYPE_*
  uint32_t Name;    // RKG_VID_NODE_NAME_*
  uint32_t Set;     // 引擎集合：位掩码，bit E = 引擎号 E 在本节点（主引擎与建表时在运行的第二引擎）；空项为 0
} RKG_VID_NODE;

// 节点表：下标是节点序，Node[0] 不使用（节点 0 是 3D）。Count 是报给系统的节点数，含节点 0；按引擎号定长，每个已定下号
//   的引擎都有一个位置（Node[1..RKG_VID_ENGINE_SLOTS]）。调用点只给有引擎描述的引擎填"已上电"，因此 Count 不超过
//   RKG_VID_NODE_COUNT_MAX；按节点序回答的查询只认不大于 RKG_VID_NODE_MAX 的节点序。第二引擎不占位置：
//   它在主引擎那一项的 Set 里（引擎集合随表建立，停止设备随表清零）
#define RKG_VID_NODE_EMPTY  { RKG_VID_ENGINE_COUNT, 0u, RKG_VID_NODE_TYPE_NONE, RKG_VID_NODE_NAME_NONE, 0u }

typedef struct _RKG_VID_NODE_TABLE {
  uint32_t     Count;                             // 1～RKG_VID_NODE_COUNT_MAX
  RKG_VID_NODE Node[RKG_VID_ENGINE_SLOTS + 1u];   // Node[1..Count-1] 是主引擎的视频节点；Count 及之后的项是空项
} RKG_VID_NODE_TABLE;

// 节点表：按引擎号的"可用"数组与两项判定 → 节点序、主引擎号、单元号、引擎类型、名字与引擎集合，返回节点数。
//   次序是引擎号的次序：vdec0、AV1、编码核 0、vdec1、编码核 1、VDPU121、rkjpegd、四个 VEPU121 核、RGA3 两核、IEP2；
//   可用的主引擎依次编成节点 1、2、3……，跳过的单元不占号（前面没有的就前移）。可用的第二引擎（主引擎不可用时
//   它可用也一样）不占节点序，只进主引擎那一项的引擎集合。
//   UpDone[引擎号]  该引擎的单元能不能收作业（开关要求上电、且没有标为失效；是否已经上电不影响这一项——单元按需上电，
//                   报节点的时候一个单元都还没上电）。长度 RKG_VID_ENGINE_SLOTS；引擎号不小于 RKG_VID_ENGINE_COUNT
//                   的项（没有引擎描述的单元）调用点填 0。UpDone 为 NULL 按全 0。调用点照填全部引擎，不区分主引擎与
//                   第二引擎。vdec0（UpDone[0]）为 0 时 AV1 不进表：AV1 的电源域挂在 PD_VDPU 下，vdec0 不上电时它的
//                   上电链也不执行；vdec1 同理不进任何集合（VideoEnable 为 0 而它的开关为 1 的独立路径里它能上电，
//                   但节点 1 不存在）。编码核 0 走自己的电源域，与 vdec0、AV1 互不依赖；VDPU121 与 rkjpegd 挂在第二
//                   个解码核拆出的 PD_VDPU 公共段上（它们的上电链自己取用），也不看 vdec0
//   HwSchActive     硬件调度是否生效（参数 HwSch 为 1；保留参数兼容调用点与单测——WDDM 混合调度下节点 0 走硬件队列，
//                   视频节点在 GetNodeMetadata 中报 ContextSchedulingSupported = 0 仍走驱动软件调度，此标志不再抑制视频节点）
//   Mcdm            是否只计算变体（编译期 RKG_MCDM）
//   只计算变体或 UpDone 为 NULL 时不报任何视频节点，节点数为 1（只计算变体不提供 3D 与呈现的 DDI）。Out 为 NULL 时只算节点数。
static __inline uint32_t
RkgVidNodeLayoutEng (const uint32_t *UpDone, uint32_t HwSchActive, uint32_t Mcdm, RKG_VID_NODE_TABLE *Out)
{
  // 按引擎号的节点项：下标是引擎号。加一个主引擎时在这里加一项；第二引擎的项只是占位，节点表不会引用它
  //   （第二引擎只进主引擎那一项的引擎集合）
  const RKG_VID_NODE Desc[RKG_VID_ENGINE_SLOTS] = {
    { RKG_VID_ENGINE_VDEC0,   RKG_VID_SUB_UNIT_VDPU381, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_VDPU381 },
    { RKG_VID_ENGINE_AV1,     RKG_VID_SUB_UNIT_VDPU981, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_VDPU981 },
    { RKG_VID_ENGINE_VENC0,   RKG_VID_SUB_UNIT_VEPU580, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU580 },
    { RKG_VID_ENGINE_VDEC1,   RKG_VID_SUB_UNIT_VDPU381, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_VDPU381 },
    { RKG_VID_ENGINE_VENC1,   RKG_VID_SUB_UNIT_VEPU580, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU580 },
    { RKG_VID_ENGINE_VDPU121, RKG_VID_SUB_UNIT_VDPU121, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_VDPU121 },
    { RKG_VID_ENGINE_JPEGD,   RKG_VID_SUB_UNIT_RKJPEGD, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_RKJPEGD },
    { RKG_VID_ENGINE_JPEGE0,  RKG_VID_SUB_UNIT_VEPU121, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU121_0 },
    { RKG_VID_ENGINE_JPEGE1,  RKG_VID_SUB_UNIT_VEPU121, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU121_1 },
    { RKG_VID_ENGINE_JPEGE2,  RKG_VID_SUB_UNIT_VEPU121, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU121_2 },
    { RKG_VID_ENGINE_JPEGE3,  RKG_VID_SUB_UNIT_VEPU121, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU121_3 },
    { RKG_VID_ENGINE_RGA3_0,  RKG_VID_SUB_UNIT_RGA3,    RKG_VID_NODE_TYPE_PROC,   RKG_VID_NODE_NAME_RGA3 },
    { RKG_VID_ENGINE_RGA3_1,  RKG_VID_SUB_UNIT_RGA3,    RKG_VID_NODE_TYPE_PROC,   RKG_VID_NODE_NAME_RGA3 },
    { RKG_VID_ENGINE_IEP2,    RKG_VID_SUB_UNIT_IEP2,    RKG_VID_NODE_TYPE_PROC,   RKG_VID_NODE_NAME_IEP2 },
  };
  RKG_VID_NODE_TABLE T;
  RKG_VID_NODE       Empty = RKG_VID_NODE_EMPTY;
  uint32_t           NodeOf[RKG_VID_ENGINE_SLOTS];    // 已编节点的主引擎的节点序：第二引擎按它找到主引擎的那一项
  uint32_t           Ord;
  uint32_t           I;

  (void)HwSchActive;
  for (I = 0u; I <= RKG_VID_ENGINE_SLOTS; I++) {
    T.Node[I] = Empty;
  }
  T.Count = 1u;                                       // 只有节点 0
  if (Mcdm != 0u || UpDone == NULL) {
    goto Done;
  }
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    NodeOf[I] = 0u;
  }
  Ord = RKG_VID_NODE_DECODE;
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    uint32_t Master = RkgVidMcoreMasterOf(I);

    if (UpDone[I] == 0u) {
      continue;
    }
    if (Master == I) {
      if (I == RKG_VID_ENGINE_AV1 && UpDone[RKG_VID_ENGINE_VDEC0] == 0u) {
        continue;                                       // AV1 排在 vdec0 之后，vdec0 没有运行时不计
      }
      T.Node[Ord] = Desc[I];
      T.Node[Ord].Set = 1u << I;
      NodeOf[I] = Ord;
      Ord++;
    } else if (NodeOf[Master] != 0u) {
      /* 第二引擎：只进主引擎节点的引擎集合。主引擎没有节点（没有运行，或它的建表条件不成立）时它不属于任何节点，
         不收作业（提交与上报都按节点表走主引擎） */
      T.Node[NodeOf[Master]].Set |= 1u << I;
    }
  }
  T.Count = Ord;

Done:
  if (Out != NULL) {
    *Out = T;
  }
  return T.Count;
}

// 节点表的三单元写法：vdec0、AV1、编码核 0 三项填进按引擎号的数组，其余引擎（含第二引擎）填 0，结果与
//   RkgVidNodeLayoutEng 相同。PowerUpDone 是视频的上电链（GPU_VIDEO.Running），Av1UpDone、EncUpDone 是 AV1 与
//   编码核 0 的上电链。主机单测的三单元组合按这个写法核对；内核的调用点（qai.c 的 RkgVidNodesSet）直接填数组
static __inline uint32_t
RkgVidNodeLayout (uint32_t PowerUpDone, uint32_t Av1UpDone, uint32_t EncUpDone, uint32_t HwSchActive, uint32_t Mcdm,
                  RKG_VID_NODE_TABLE *Out)
{
  uint32_t Up[RKG_VID_ENGINE_SLOTS] = { 0u };

  Up[RKG_VID_ENGINE_VDEC0] = PowerUpDone;
  Up[RKG_VID_ENGINE_AV1] = Av1UpDone;
  Up[RKG_VID_ENGINE_VENC0] = EncUpDone;
  return RkgVidNodeLayoutEng(Up, HwSchActive, Mcdm, Out);
}

// 节点数：RkgVidNodeLayout 的同一个结果，不建表。1 = 只有节点 0（视频不可用或只计算变体；硬件调度不再抑制视频节点）；
//   2～RKG_VID_NODE_COUNT_MAX = 节点 0 加上可用的主引擎个数（第二引擎不占号）
static __inline uint32_t
RkgVidNodeCount (uint32_t PowerUpDone, uint32_t Av1UpDone, uint32_t EncUpDone, uint32_t HwSchActive, uint32_t Mcdm)
{
  return RkgVidNodeLayout(PowerUpDone, Av1UpDone, EncUpDone, HwSchActive, Mcdm, NULL);
}

// 节点序 → 引擎号（查节点表）：节点 0、超出节点数的节点序与空项都返回 RKG_VID_ENGINE_COUNT（没有引擎）
static __inline uint32_t
RkgVidJobEngineOfNode (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  if (T == NULL || NodeOrdinal == RKG_VID_NODE_3D || NodeOrdinal > RKG_VID_NODE_MAX) {
    return RKG_VID_ENGINE_COUNT;
  }
  return T->Node[NodeOrdinal].EngIx;
}

// 引擎号 → 节点序（查节点表）：第二引擎没有自己的节点项，先换成它的主引擎再查；越界的引擎号与没有节点的引擎
//   返回 RKG_VID_NODE_3D（0；提交与上报只在视频节点上发生）。主引擎没有节点时，以它为主引擎的第二引擎同样返回 0——
//   vdec1 在运行而 vdec0 不在运行（VideoEnable 为 0 的独立路径）时它不收作业，提交与上报都到不了它
static __inline uint32_t
RkgVidJobNodeOfEngine (const RKG_VID_NODE_TABLE *T, uint32_t EngIx)
{
  uint32_t Ord;

  if (T == NULL) {
    return RKG_VID_NODE_3D;
  }
  EngIx = RkgVidMcoreMasterOf(EngIx);
  for (Ord = RKG_VID_NODE_DECODE; Ord <= RKG_VID_NODE_MAX; Ord++) {
    if (Ord < T->Count && T->Node[Ord].Unit != 0u && T->Node[Ord].EngIx == EngIx) {
      return Ord;
    }
  }
  return RKG_VID_NODE_3D;
}

// Escape 0xE08 VIDEO_STATE 的 Running 字段（vdec0 能否接作业）：开关要求上电、没有被判失效且节点表里有 vdec0 的节点
//   时返回 1。按需上电下单元当前未上电（开机后尚未用到或空闲下电之后）同样返回 1：用户态的能力查询按 VideoEnable 与它
//   判定要不要报解码 profile；真实的上下电状态由 0xE11 VIDEO_UNITS（gpudiag video units）读。硬件调度生效、只计算
//   变体、启动设备尚未建表或停止设备清零时 Vdec0Node 为 0（RKG_VID_NODE_3D），本函数返回 0。
static __inline uint32_t
RkgVidVdec0AcceptsJobs (uint32_t Enable, uint32_t Broken, uint32_t Vdec0Node)
{
  return (Enable != 0u && Broken == 0u && Vdec0Node != RKG_VID_NODE_3D) ? 1u : 0u;
}

// 节点序 → 该节点的引擎集合（位掩码，bit E = 引擎号 E）：主引擎与以它为主引擎、建表时在运行的第二引擎。单引擎节点
//   的集合只有主引擎一位，两引擎节点（节点 1 的 vdec0 与 vdec1、编码节点在编码核 1 接入之后）有两位。节点 0、超出
//   节点数的节点序与空项返回 0。两核调度按它判"这个节点有没有第二引擎"并把集合排成节点内引擎序（主引擎在前）；
//   集合随节点表建立，停止设备清零
static __inline uint32_t
RkgVidNodeEngines (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  if (T == NULL || NodeOrdinal == RKG_VID_NODE_3D || NodeOrdinal > RKG_VID_NODE_MAX) {
    return 0u;
  }
  return T->Node[NodeOrdinal].Set;
}

// 引擎号 → 提交私有数据里的单元号（查节点表）：越界的引擎号与没有节点的引擎返回 0（没有单元）
static __inline uint32_t
RkgVidJobUnitOfEngine (const RKG_VID_NODE_TABLE *T, uint32_t EngIx)
{
  uint32_t Ord = RkgVidJobNodeOfEngine(T, EngIx);

  return (Ord == RKG_VID_NODE_3D) ? 0u : T->Node[Ord].Unit;
}

// 单元号的名字（拒绝日志里写它）：1 = VDPU381、2 = VDPU981、3 = VEPU580、4 = VDPU121、5 = RKJPEGD、6 = VEPU121、
//   7 = RGA3、8 = IEP2，其余回 "?"。文字取共享头的节点名串（rk3588gpu_wddm.h）；单元 6 的四个节点名各带核号
//   后缀（"VEPU121-0"～"VEPU121-3"），单元名不带，共享头没有这一串，在这里写
static __inline const char *
RkgVidJobUnitName (uint32_t Unit)
{
  switch (Unit) {
  case RKG_VID_SUB_UNIT_VDPU381: return RKG_VID_NODE_NAME_STR_VDPU381;
  case RKG_VID_SUB_UNIT_VDPU981: return RKG_VID_NODE_NAME_STR_VDPU981;
  case RKG_VID_SUB_UNIT_VEPU580: return RKG_VID_NODE_NAME_STR_VEPU580;
  case RKG_VID_SUB_UNIT_VDPU121: return RKG_VID_NODE_NAME_STR_VDPU121;
  case RKG_VID_SUB_UNIT_RKJPEGD: return RKG_VID_NODE_NAME_STR_RKJPEGD;
  case RKG_VID_SUB_UNIT_VEPU121: return "VEPU121";
  case RKG_VID_SUB_UNIT_RGA3:    return RKG_VID_NODE_NAME_STR_RGA3;
  case RKG_VID_SUB_UNIT_IEP2:    return RKG_VID_NODE_NAME_STR_IEP2;
  default:                       return "?";
  }
}

// 视频引擎在系统接口日志里的写法（ddi.c 的 QueryEngineStatus 与 ResetEngine 两行）。每个引擎一份，vdec.c 的引擎描述
//   经字段 Sys 引用，ddi.c 经 RkgVidEngSys 按引擎号取，因此不按单元号分支；行里的单元名仍按节点表的单元号取
//   （RkgVidJobUnitName）。新增一个引擎时在这里加一份
typedef struct _RKG_VID_ENG_SYS {
  const char *Kind;        // 编解码字样："decode"、"encode" 或 "process"（RGA3 的视频处理节点）
  uint32_t    StatusUnit;  // 1 = QueryEngineStatus 一行在节点序之后写单元名；0 = 不写（vdec0 的这一行先于另两个单元定型，逐字保留）
} RKG_VID_ENG_SYS;

static const RKG_VID_ENG_SYS RkgVidEngSysVdec0 = { "decode", 0u };
static const RKG_VID_ENG_SYS RkgVidEngSysAv1   = { "decode", 1u };
static const RKG_VID_ENG_SYS RkgVidEngSysVenc0 = { "encode", 1u };
static const RKG_VID_ENG_SYS RkgVidEngSysVdec1 = { "decode", 1u };   // vdec1：节点 1 的第二引擎（查询按节点取主引擎，这一份只是描述齐备）
static const RKG_VID_ENG_SYS RkgVidEngSysVenc1 = { "encode", 1u };   // 编码核 1：编码节点的第二引擎（同上）
static const RKG_VID_ENG_SYS RkgVidEngSysVdp121 = { "decode", 1u };  // VDPU121：解码节点，查询一行写单元名 VDPU121
static const RKG_VID_ENG_SYS RkgVidEngSysJpgd   = { "decode", 1u };  // rkjpegd：解码节点，查询一行写单元名 RKJPEGD
static const RKG_VID_ENG_SYS RkgVidEngSysJpege  = { "encode", 1u };  // VEPU121 四核：每核一个编码节点，四个引擎共用这一份（查询一行写单元名 VEPU121）
static const RKG_VID_ENG_SYS RkgVidEngSysRga3_0 = { "process", 1u }; // RGA3 核 0：视频处理节点（两核的引擎描述引用它）
static const RKG_VID_ENG_SYS RkgVidEngSysRga3_1 = { "process", 1u }; // RGA3 核 1：视频处理节点的第二引擎（同 vdec1、编码核 1，描述齐备）
static const RKG_VID_ENG_SYS RkgVidEngSysIep2   = { "process", 1u }; // IEP2：视频处理节点（查询一行写单元名 IEP2）

// 引擎号越界、没有描述时的写法：解码、不写单元名。ResetEngine 一行按引擎描述的 Kind 写（vdec0 一族 decode、编码核
//   encode、RGA3 两核 process），越界缺省的 decode 只在没有描述时出现
static __inline const RKG_VID_ENG_SYS *
RkgVidEngSysOr (const RKG_VID_ENG_SYS *S)
{
  return (S != NULL) ? S : &RkgVidEngSysVdec0;
}

// QueryEngineStatus 一行节点序之后的单元段：StatusUnit 为 1 时分隔符回 " "、文字回单元名；为 0 时两者都回 ""
static __inline const char *
RkgVidEngStatusUnitSep (const RKG_VID_ENG_SYS *S)
{
  return (S->StatusUnit != 0u) ? " " : "";
}

static __inline const char *
RkgVidEngStatusUnitText (const RKG_VID_ENG_SYS *S, uint32_t Unit)
{
  return (S->StatusUnit != 0u) ? RkgVidJobUnitName(Unit) : "";
}

#define RKG_VID_NODE_3D_NAME_STR   "GPU CSF"

// 按名字编号取视频节点的窄字符名字；任意 IRQL 无锁纯函数；已定义编号返回共享头的节点名串，其余返回 "?"。
//   作为视频节点名字的唯一文本表，供启动日志、元数据 FriendlyName、GetNodeMetadata 日志与电源组件名共同使用。
static __inline const char *
RkgVidNodeNameText (uint32_t Name)
{
  switch (Name) {
  case RKG_VID_NODE_NAME_VDPU381: return RKG_VID_NODE_NAME_STR_VDPU381;
  case RKG_VID_NODE_NAME_VDPU981: return RKG_VID_NODE_NAME_STR_VDPU981;
  case RKG_VID_NODE_NAME_VEPU580: return RKG_VID_NODE_NAME_STR_VEPU580;
  case RKG_VID_NODE_NAME_VDPU121: return RKG_VID_NODE_NAME_STR_VDPU121;
  case RKG_VID_NODE_NAME_RKJPEGD: return RKG_VID_NODE_NAME_STR_RKJPEGD;
  case RKG_VID_NODE_NAME_VEPU121_0: return RKG_VID_NODE_NAME_STR_VEPU121_0;
  case RKG_VID_NODE_NAME_VEPU121_1: return RKG_VID_NODE_NAME_STR_VEPU121_1;
  case RKG_VID_NODE_NAME_VEPU121_2: return RKG_VID_NODE_NAME_STR_VEPU121_2;
  case RKG_VID_NODE_NAME_VEPU121_3: return RKG_VID_NODE_NAME_STR_VEPU121_3;
  case RKG_VID_NODE_NAME_RGA3:      return RKG_VID_NODE_NAME_STR_RGA3;
  case RKG_VID_NODE_NAME_IEP2:      return RKG_VID_NODE_NAME_STR_IEP2;
  default:                        return "?";
  }
}

// 第 Nth 个失败的作业补不补写写表（1 = 补写整张表，0 = 只计数）：Nth 从 1 数起（调用点取 InterlockedIncrement 的返回值），
//   前 D->DumpFirst 个补写——解码两个引擎是前 16 个，编码核 0 是前 2 个（第 3 个起只计数）。Nth = 0 与 D 为 NULL 不补写。
//   调用点：vdec.c 的 vidJobDump，D 取引擎描述的作业描述（每个引擎各一份 VidJobDumped 计数；限次的判定只有这一处）
static __inline uint32_t
RkgVidJobDumpFull (const RKG_VID_JOB_DESC *D, uint32_t Nth)
{
  return ((D != NULL) && (Nth != 0u) && (Nth <= D->DumpFirst)) ? 1u : 0u;
}

// 拒绝原因行（校验拒绝与拒绝启动）的去重表：按（进程键，单元号）占槽。只有一种字段的原因记在每槽一张位图里（低 16 位
//   RKG_VID_REJ_*，高 16 位 RKG_VID_JOB_GO_*）；同一原因码下有几种字段的（原因码 3、7、9，字段名由 video_wtab.h 的
//   RkgVidValidRejField 给出）按（原因位，字段名）记在每槽的字段表里，每种字段名第一次各写一行。字段表满时，新的
//   字段只计数，这一槽只写一次"表已满"的行。槽满按轮换挤掉一槽，被挤的进程下次出现同一原因时再写一行。
//   vdec.c 持整个驱动一份（vidJobClaimBit），单测给自己的表。原子操作用编译器内建的 _Interlocked*（内核与主机单测
//   同一份）：已在册的进程用 _InterlockedOr 认领位图，两个 CPU 同时拒绝同一进程的同一原因时恰好一个写行；字段表的
//   一项先取下标（_InterlockedIncrement）、写原因位，最后发布字段名，两个 CPU 同时第一次遇到同一字段时可能各写一行。
//   不在册的进程占槽（找空槽、轮换、清位与字段表、发布单元号与进程键）不是原子的，并发时最坏多写或少写一行，
//   对诊断日志可以接受。
#define RKG_VID_REJ_SLOT_COUNT 16u
// 每槽的字段表项数。一槽是一个进程的一个单元，各单元都有的字段：头的格式号 1 种、原因码 9 的头与条目两源 2 种、
//   提交私有数据的原因 4 种（RkgVidSubPrivReasonName 的三种与"缓冲为空或不可读"）。各单元另有的字段：单元 1 的原因码 7
//   按种类名分 8 种（RKG_VID_KNOWN_COUNT；其余单元只有 not-writable、not-address 两种），整表齐备 1 种，共 16 种；
//   单元 6 的整表核对 5 种、整表齐备 1 种加原因码 7 的两种，共 15 种。取 24：留出余量，新增几种字段时不必同时改表长
#define RKG_VID_REJ_FIELD_WORST 16u   // 现有各单元中最多的一种（单元 1），单测按它核对不会写出"表已满"
#define RKG_VID_REJ_FIELD_COUNT 24u

// 认领的结果：0 = 已写过（只计数）；1 = 写原因行；2 = 字段表已满，写一次"表已满"的行（只在第一次满时返回 2）
#define RKG_VID_REJ_CLAIM_COUNT 0u
#define RKG_VID_REJ_CLAIM_LINE  1u
#define RKG_VID_REJ_CLAIM_FULL  2u

typedef struct _RKG_VID_REJ_FIELD {
  volatile long       BitNo;  // 原因位（与位图同一编号）
  const char *volatile Name;  // 字段名（静态字符串；NULL = 这一项还没有发布）
} RKG_VID_REJ_FIELD;

typedef struct _RKG_VID_REJ_SLOT {
  volatile long long Key;   // 占用该槽的进程键（RkgVidRejKey；0 = 空槽）
  volatile long      Unit;  // 占用该槽的单元号（RKG_VID_SUB_UNIT_*；与 Key 一起作键）
  volatile long      Shown; // 已写过的原因位（只有一种字段的原因）
  volatile long      FieldUsed;                       // 字段表已取走的项数（不超过 RKG_VID_REJ_FIELD_COUNT）
  volatile long      FieldFull;                       // 1 = "表已满"的行已写
  RKG_VID_REJ_FIELD  Field[RKG_VID_REJ_FIELD_COUNT];  // 已写过的（原因位，字段名）
} RKG_VID_REJ_SLOT;

typedef struct _RKG_VID_REJ_TABLE {
  RKG_VID_REJ_SLOT Slot[RKG_VID_REJ_SLOT_COUNT];
  volatile long    Roam;  // 槽满时的轮换计数
} RKG_VID_REJ_TABLE;

// 去重表的进程键：提交进程 VM 的 RKG_VM.Seq（全设备单调、从 1 起、不复用）。不用进程号：同一台虚拟机的来宾进程在
//   宿主上共用 vmmem 的进程号，按进程号去重会让一个来宾吞掉另一个来宾的第一行原因。没有 VM 的作业（VmSeq 为 0）
//   退回按进程号认，键的最高位置 1，与 VM 序号不相交，也不会是表示空槽的 0
#define RKG_VID_REJ_KEY_PID  0x8000000000000000ull

static __inline uint64_t
RkgVidRejKey (uint64_t VmSeq, uint32_t Pid)
{
  return (VmSeq != 0ull) ? (VmSeq & ~RKG_VID_REJ_KEY_PID) : (RKG_VID_REJ_KEY_PID | (uint64_t)Pid);
}

// 两个字段名按内容比较（同一个字段名的字面量在不同的编译单元里地址可能不同）：1 = 相同
static __inline uint32_t
RkgVidRejNameEq (const char *A, const char *B)
{
  if (A == B) {
    return 1u;
  }
  if (A == NULL || B == NULL) {
    return 0u;
  }
  while (*A != '\0' && *A == *B) {
    A++;
    B++;
  }
  return (*A == *B) ? 1u : 0u;
}

// 在一槽的字段表里认领（原因位，字段名）：已有 → 0；新的一项 → 1；表满 → 第一次返回 2，之后返回 0。
//   只读已发布的项（Name 非 NULL）；下标先取后填，读到的项数超过表长时按表长截
static __inline uint32_t
RkgVidRejFieldClaim (RKG_VID_REJ_SLOT *S, uint32_t BitNo, const char *Name)
{
  long     Used = S->FieldUsed;
  long     I;

  if (Used > (long)RKG_VID_REJ_FIELD_COUNT) {
    Used = (long)RKG_VID_REJ_FIELD_COUNT;
  }
  for (I = 0; I < Used; I++) {
    if (S->Field[I].Name != NULL && S->Field[I].BitNo == (long)BitNo &&
        RkgVidRejNameEq(S->Field[I].Name, Name) != 0u) {
      return RKG_VID_REJ_CLAIM_COUNT;
    }
  }
  if (Used >= (long)RKG_VID_REJ_FIELD_COUNT) {
    I = (long)RKG_VID_REJ_FIELD_COUNT;             // 已满：不再取下标，FieldUsed 不随拒绝次数增长
  } else {
    I = _InterlockedIncrement(&S->FieldUsed) - 1;
  }
  if (I >= (long)RKG_VID_REJ_FIELD_COUNT) {
    return (_InterlockedExchange(&S->FieldFull, 1) == 0) ? RKG_VID_REJ_CLAIM_FULL : RKG_VID_REJ_CLAIM_COUNT;
  }
  (void)_InterlockedExchange(&S->Field[I].BitNo, (long)BitNo);
  (void)_InterlockedExchangePointer((void *volatile *)&S->Field[I].Name, (void *)Name);
  return RKG_VID_REJ_CLAIM_LINE;
}

// 认领"给这个进程、这个单元第一次写这个原因（这种字段）"：Name 为 NULL 时按原因位认领（位图），非 NULL 时按
//   （原因位，字段名）认领（字段表）。返回 RKG_VID_REJ_CLAIM_*：BitNo 不小于 32 或 Key 为 0 时返回 0。
//   不在册时位图、字段表与单元号先写、进程键最后写：按（进程键，单元号）查到这一槽时位图与字段表已是新进程的
//   （前几笔是带屏障的原子交换，进程键在它们之后写）
static __inline uint32_t
RkgVidRejClaimField (RKG_VID_REJ_TABLE *T, uint64_t Key, uint32_t Unit, uint32_t BitNo, const char *Name)
{
  RKG_VID_REJ_SLOT *S;
  long              Bit;
  uint32_t          I;
  uint32_t          F;

  if ((BitNo >= 32u) || (Key == 0ull)) {
    return RKG_VID_REJ_CLAIM_COUNT;
  }
  Bit = (long)(1u << BitNo);
  for (I = 0u; I < RKG_VID_REJ_SLOT_COUNT; I++) {
    S = &T->Slot[I];
    if (((uint64_t)S->Key == Key) && (S->Unit == (long)Unit)) {
      if (Name != NULL) {
        return RkgVidRejFieldClaim(S, BitNo, Name);
      }
      return ((_InterlockedOr(&S->Shown, Bit) & Bit) == 0) ? RKG_VID_REJ_CLAIM_LINE : RKG_VID_REJ_CLAIM_COUNT;
    }
  }
  for (I = 0u; I < RKG_VID_REJ_SLOT_COUNT; I++) {
    if (T->Slot[I].Key == 0) {
      break;
    }
  }
  if (I == RKG_VID_REJ_SLOT_COUNT) {
    I = (uint32_t)_InterlockedIncrement(&T->Roam) % RKG_VID_REJ_SLOT_COUNT;
  }
  S = &T->Slot[I];
  for (F = 0u; F < RKG_VID_REJ_FIELD_COUNT; F++) {
    (void)_InterlockedExchangePointer((void *volatile *)&S->Field[F].Name, NULL);
  }
  (void)_InterlockedExchange(&S->FieldFull, 0);
  (void)_InterlockedExchange(&S->FieldUsed, 0);
  (void)_InterlockedExchange(&S->Shown, (Name != NULL) ? 0 : Bit);
  if (Name != NULL) {
    (void)RkgVidRejFieldClaim(S, BitNo, Name);     // 空表的第一项：必定返回 1
  }
  (void)_InterlockedExchange(&S->Unit, (long)Unit);
  S->Key = (long long)Key;
  return RKG_VID_REJ_CLAIM_LINE;
}

// 只按原因位认领（拒绝启动的原因与只有一种字段的校验拒绝）：1 = 写原因行，0 = 只计数
static __inline uint32_t
RkgVidRejClaim (RKG_VID_REJ_TABLE *T, uint64_t Key, uint32_t Unit, uint32_t BitNo)
{
  return RkgVidRejClaimField(T, Key, Unit, BitNo, NULL);
}

// 节点序 → 该节点的视频上下文私有数据里应填的单元号（查节点表）：节点 1、2、3 按表取。节点 0、超出节点数的节点序
//   与空项返回 0，受理按单元号不合格拒绝：节点 0 不建视频上下文，本函数只防调用点漏判。
#define RKG_VID_NODE_UNIT_NONE   0u

static __inline uint32_t
RkgVidNodeUnit (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  if (T == NULL || NodeOrdinal == RKG_VID_NODE_3D || NodeOrdinal > RKG_VID_NODE_MAX) {
    return RKG_VID_NODE_UNIT_NONE;
  }
  return T->Node[NodeOrdinal].Unit;
}

// 计算创建视频上下文时报告给系统的 DmaBufferPrivateDataSize；任意 IRQL 无锁纯函数；返回字节数。
//   解码节点（单元 1、2、4、5）报告 3096 字节（容纳可选的 8 字节用户序号，3088 字节的旧调用方仍在限度之内）；
//   编码节点与 IEP2（单元 3、6、8）报告 16408 字节；RGA3（单元 7）与节点表未发布时的回退路径报告 3088 字节。
static __inline uint32_t
RkgVidCtxPrivDataSize (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  uint32_t Unit = RkgVidNodeUnit(T, NodeOrdinal);

  if (RkgpuVidIsDecUnit(Unit) != 0u) {
    return RKG_VID_SUB_DEC_PRIV_SIZE;
  }
  return RkgVidSubPrivSize(Unit);
}

// 建视频上下文时该建哪一份影子页表：AV1（单元 2）用 VSI 的那一份，vdec0、编码节点、VDPU121、rkjpegd、VEPU121、RGA3
//   与 IEP2（单元 1、3、4、5、6、7、8）共用每进程第 2 版的那一份（这些单元的 IOMMU 都是第 2 版，即扣留链上的
//   RKG_VID_HELD_FMT_V2）。
//   节点不是视频节点时同样回第 2 版——那种节点在建上下文的那一步已被拒绝，这一支只防漏判。
//   调用点：ddi.c 的 RkgCreateVideoContext（建表与记 C->VidShadow）
#define RKG_VID_SHAD_PICK_V2   0u   // RkgVidShadCreate（第 2 版）
#define RKG_VID_SHAD_PICK_VSI  1u   // RkgVidShadCreateVsi（VSI）

static __inline uint32_t
RkgVidNodeShadowSet (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  return (RkgVidNodeUnit(T, NodeOrdinal) == RKG_VID_SUB_UNIT_VDPU981) ? RKG_VID_SHAD_PICK_VSI : RKG_VID_SHAD_PICK_V2;
}

// 视频节点的元数据（ddi.c 的 GetNodeMetadata 用；主机单测按同一份核对）：节点序给出引擎类型与名字，其余字段对
//   三个视频节点相同。GpuMmuSupported 为 TRUE、IoMmuSupported 为 FALSE、三个调度标志位都为 0。节点 0 走 ddi.c 原有
//   的分支（3D 或只计算变体的 OTHER），本函数对它返回 0，不改它的取值。
// 三个调度标志位在 Meta.SchedFlags 里的位置：视频节点三个都不报（报非 0 会让系统为该节点建硬件队列）
#define RKG_VID_NODE_META_SCHED_CONTEXT  0x1u   // Flags.ContextSchedulingSupported
#define RKG_VID_NODE_META_SCHED_RING     0x2u   // Flags.RingBufferFenceRelease
#define RKG_VID_NODE_META_SCHED_INFLIGHT 0x4u   // Flags.MaxInFlightHwQueueBuffers

typedef struct _RKG_VID_NODE_META {
  uint32_t Type;        // RKG_VID_NODE_TYPE_DECODE / _ENCODE / _PROC
  uint32_t Name;        // RKG_VID_NODE_NAME_*
  uint32_t GpuMmu;      // 1 = GpuMmuSupported
  uint32_t IoMmu;       // 0 = IoMmuSupported
  uint32_t SchedFlags;  // RKG_VID_NODE_META_SCHED_*；视频节点为 0
} RKG_VID_NODE_META;

static __inline uint32_t
RkgVidNodeMetaVideo (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal, RKG_VID_NODE_META *Out)
{
  RKG_VID_NODE_META M;

  M.Type = RKG_VID_NODE_TYPE_NONE;
  M.Name = RKG_VID_NODE_NAME_NONE;
  M.GpuMmu = 0u;
  M.IoMmu = 0u;
  M.SchedFlags = 0u;
  if (RkgVidNodeUnit(T, NodeOrdinal) == RKG_VID_NODE_UNIT_NONE) {
    if (Out != NULL) {
      *Out = M;
    }
    return 0u;
  }
  M.Type = T->Node[NodeOrdinal].Type;
  M.Name = T->Node[NodeOrdinal].Name;
  M.GpuMmu = 1u;
  if (Out != NULL) {
    *Out = M;
  }
  return 1u;
}

// 按节点表与节点序取节点的窄字符名字；任意 IRQL 无锁纯函数；返回以 0 结尾的 ASCII 字符串。
//   节点 0 固定返回 RKG_VID_NODE_3D_NAME_STR；视频节点经 RkgVidNodeMetaVideo 取节点表的名字编号并转成
//   RkgVidNodeNameText 的文本，不存在的视频节点或越界节点序返回 "?"。
static __inline const char *
RkgVidNodeOrdinalNameText (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  RKG_VID_NODE_META M;

  if (NodeOrdinal == RKG_VID_NODE_3D) {
    return RKG_VID_NODE_3D_NAME_STR;
  }
  if (RkgVidNodeMetaVideo(T, NodeOrdinal, &M) == 0u) {
    return "?";
  }
  return RkgVidNodeNameText(M.Name);
}

// 按节点表与节点序将节点名字写成宽字符串（填入 DXGK_NODEMETADATA.FriendlyName）；任意 IRQL 无锁纯函数；
//   返回写入的宽字符数（不含结尾 0）。
//   当 FriendlyName 与启动日志各自维护名字映射时，新增节点遗漏其中一处会导致上报给系统的节点名落入默认分支。
//   因此，直接由 RkgVidNodeOrdinalNameText 的单一窄字符串逐字节扩展为宽字符写入目标缓冲，使两侧输出始终一致。
static __inline uint32_t
RkgVidNodeFriendlyNameWrite (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal, wchar_t *Out, uint32_t Cap)
{
  const char *Src = RkgVidNodeOrdinalNameText(T, NodeOrdinal);
  uint32_t    I = 0u;

  if ((Out == NULL) || (Cap == 0u)) {
    return 0u;
  }
  while ((Src[I] != '\0') && (I + 1u < Cap)) {
    Out[I] = (wchar_t)(uint8_t)Src[I];
    I++;
  }
  Out[I] = L'\0';
  return I;
}

// 将宽字符节点名缓冲转成以 0 结尾的 ASCII 窄字符串（供日志输出与单元测试核对）；任意 IRQL 无锁纯函数；
//   返回写入的字符数（不含结尾 0）。非 ASCII 宽字符替换为 '?'。
static __inline uint32_t
RkgVidNodeFriendlyNameRead (const wchar_t *In, uint32_t InCap, char *Out, uint32_t OutCap)
{
  uint32_t I = 0u;

  if ((Out == NULL) || (OutCap == 0u)) {
    return 0u;
  }
  if ((In == NULL) || (InCap == 0u)) {
    Out[0] = '\0';
    return 0u;
  }
  while ((I < InCap) && (I + 1u < OutCap) && (In[I] != L'\0')) {
    Out[I] = ((uint32_t)In[I] < 0x80u) ? (char)(In[I] & 0x7Fu) : '?';
    I++;
  }
  Out[I] = '\0';
  return I;
}

// 视频上下文私有数据（RKG_VID_CTX_PRIV，16 字节，rk3588gpu_wddm.h）的受理原因。五项按顺序判：
//   长度 → 指针 → magic → 版本 → 单元号，第一项不合格就停，出参留着这一项的取值供调用点写日志。
//   单元号必须与节点序一致：单元号取自节点表（节点 1 收 VDPU381 或编码核 0 的单元号，视它们编在哪个节点序）。照着
//   节点序写错单元号的用户态就建不出别的节点的上下文。
//   长度排在最前面：长度不足时调用点没有把字段拷出来，本函数也不读 Priv 指向的内容。
//   Flags 目前没有定义位：非 0 时照样受理，由调用点写一行 D 记下取值——后续批次在这里加位，此时拒绝会使
//   旧用户态驱动建不出上下文。
#define RKG_VID_CTX_R_OK       0u   // 受理
#define RKG_VID_CTX_R_NULL     1u   // 没有私有数据指针
#define RKG_VID_CTX_R_SIZE     2u   // 长度小于 sizeof(RKG_VID_CTX_PRIV)
#define RKG_VID_CTX_R_MAGIC    3u   // magic 不是 'VKGR'
#define RKG_VID_CTX_R_VERSION  4u   // 版本不是 1
#define RKG_VID_CTX_R_UNIT     5u   // 单元号与节点表给的单元号不一致
#define RKG_VID_CTX_R_TOTAL    6u   // GPU_VIDEO 的 CtxRefused[] 的长度

typedef struct _RKG_VID_CTX_RES {
  uint32_t Reason;    // RKG_VID_CTX_R_*
  uint32_t Size;      // 收到的长度（Reason 为 R_SIZE 时日志要的值）
  uint32_t Magic;     // 收到的 magic（R_MAGIC 时）
  uint32_t Version;   // 收到的版本（R_VERSION 时）
  uint32_t Unit;      // 收到的单元号（R_UNIT 时）
  uint32_t Flags;     // 私有数据的标志位：受理时也回填，非 0 由调用点写一行 D
} RKG_VID_CTX_RES;

// 受理判定。Priv 为空或长度不足时连字段都不读：长度不足的那份数据里后面的字段不在调用者给的缓冲里。
//   T 是节点表，节点序决定期望的单元号（RkgVidNodeUnit）。返回 Out->Reason（Out 可为 NULL）。
static __inline uint32_t
RkgVidCtxAccept (uint32_t Size, const RKG_VID_CTX_PRIV *Priv, const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal,
                 RKG_VID_CTX_RES *Out)
{
  RKG_VID_CTX_RES R;
  uint32_t         Expected;

  R.Reason = RKG_VID_CTX_R_OK;
  R.Size = Size;
  R.Magic = 0u;
  R.Version = 0u;
  R.Unit = 0u;
  R.Flags = 0u;
  if (Size < (uint32_t)sizeof(RKG_VID_CTX_PRIV)) {
    R.Reason = RKG_VID_CTX_R_SIZE;
    goto Done;
  }
  if (Priv == NULL) {
    R.Reason = RKG_VID_CTX_R_NULL;
    goto Done;
  }
  R.Magic = Priv->Magic;
  R.Version = Priv->Version;
  R.Unit = Priv->Unit;
  R.Flags = Priv->Flags;
  if (R.Magic != (uint32_t)RKG_VID_CTX_PRIV_MAGIC) {
    R.Reason = RKG_VID_CTX_R_MAGIC;
    goto Done;
  }
  if (R.Version != (uint32_t)RKG_VID_CTX_PRIV_VERSION) {
    R.Reason = RKG_VID_CTX_R_VERSION;
    goto Done;
  }
  Expected = RkgVidNodeUnit(T, NodeOrdinal);
  if (Expected == RKG_VID_NODE_UNIT_NONE || R.Unit != Expected) {
    R.Reason = RKG_VID_CTX_R_UNIT;
    goto Done;
  }

Done:
  if (Out != NULL) {
    *Out = R;
  }
  return R.Reason;
}

// 依赖引擎组的掩码：节点 0 为 0x1，视频节点为 1 << 节点序（0x2、0x4、0x8）。复位分组与超时的处理一致——作业超时只
//   复位出事的那个视频引擎，3D 与其余视频节点的作业和状态不变（docs\video\engine\engine-reset\design.md）
static __inline uint32_t
RkgVidDepGroupMask (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  if (NodeOrdinal == RKG_VID_NODE_3D || RkgVidNodeUnit(T, NodeOrdinal) == RKG_VID_NODE_UNIT_NONE) {
    return 0x1u;
  }
  return 1u << NodeOrdinal;
}

// 节点序在不在报给系统的节点里：1 = 这个节点存在，0 = 按参数无效拒绝。节点 0 恒存在（只计算变体把它报成 OTHER，
//   编号不变）。视频节点的节点序连续（1 起到节点数减一），因此判据就是"节点序小于节点数"与"不超过节点序上限"，
//   不需要查节点表。视频不可用（上电链没有完成、硬件调度生效、只计算变体）时系统拿到 1 个节点，此后对视频节点的
//   任何请求——建上下文与四个按节点的查询接口——都在这里被拒，不落到视频的代码上，也一笔视频寄存器都不读。
static __inline uint32_t
RkgVidNodeExists (uint32_t NodeOrdinal, uint32_t NodeCount)
{
  if (NodeOrdinal == RKG_VID_NODE_3D) {
    return 1u;
  }
  return (NodeOrdinal < NodeCount && NodeOrdinal <= RKG_VID_NODE_MAX) ? 1u : 0u;
}

typedef struct _RKG_VID_ENG {
  uint32_t Responsive;   // 1 = 系统认为这个节点在响应
  uint32_t StallMs;      // 有作业正在执行时该作业已执行的毫秒数；没有作业时 0
} RKG_VID_ENG;

// 视频节点的引擎状态，三个视频节点用同一份判定。调用点按节点表取该节点的"在运行"标志、引擎号与复位状态作为入参。
//   视频单元没有运行固件，无法 ping：在运行时报响应（报不响应会让系统启动整卡恢复，而视频是可选功能），复位进行中
//   报不响应。StallMs 只在"该引擎在运行且有作业在执行"时非 0，超过每作业超时的一半时系统会提前安排检查。
//   返回 Out->Responsive（Out 可为 NULL）。
static __inline uint32_t
RkgVidEngineStatus (uint32_t VideoRunning, uint32_t JobActive, uint32_t JobElapsedMs, uint32_t ResetInProgress,
                    RKG_VID_ENG *Out)
{
  RKG_VID_ENG E;

  E.Responsive = 1u;
  E.StallMs = 0u;
  if (ResetInProgress != 0u) {
    E.Responsive = 0u;
  } else if (VideoRunning != 0u && JobActive != 0u) {
    E.StallMs = JobElapsedMs;
  }
  if (Out != NULL) {
    *Out = E;
  }
  return E.Responsive;
}

// 时钟标定（DxgkDdiCalibrateGpuClock）入参判定结果。
// 视频单元自身均无按节点的时钟计数器，视频队列的时间戳由伴随的 Mali 队列写入，计数器即为节点 0 的 GPU_TIMESTAMP。
// 当节点序在当前已报告的节点范围内且引擎序为 0 时，节点 0 与所有已报告的视频节点均受理并返回节点 0 的同一组读数。
// 判定次序：设备句柄 → 输出缓冲指针 → 节点序范围（复用 RkgVidNodeExists）→ 引擎序（单物理适配器仅报告引擎 0）。
#define RKG_VID_CAL_R_OK       0u   // 受理：读取节点 0 的时钟标定读数
#define RKG_VID_CAL_R_ADAPTER  1u   // 设备句柄为空
#define RKG_VID_CAL_R_OUT      2u   // 输出结构指针为空
#define RKG_VID_CAL_R_NODE     3u   // 节点序不在当前已报告的节点范围内
#define RKG_VID_CAL_R_ENGINE   4u   // 引擎序不为 0

// 判定按节点的时钟标定请求是否可受理；任意 IRQL 无锁纯函数；返回 1 表示受理，0 表示拒绝，ReasonOut 非空时写入原因码。
static __inline uint32_t
RkgVidCalibrateSupported (uint32_t HasAdapter, uint32_t HasOut, uint32_t NodeOrdinal, uint32_t NodeCount,
                          uint32_t EngineOrdinal, uint32_t *ReasonOut)
{
  uint32_t Reason = RKG_VID_CAL_R_OK;

  if (HasAdapter == 0u) {
    Reason = RKG_VID_CAL_R_ADAPTER;
  } else if (HasOut == 0u) {
    Reason = RKG_VID_CAL_R_OUT;
  } else if (RkgVidNodeExists(NodeOrdinal, NodeCount) == 0u) {
    Reason = RKG_VID_CAL_R_NODE;
  } else if (EngineOrdinal != 0u) {
    Reason = RKG_VID_CAL_R_ENGINE;
  }
  if (ReasonOut != NULL) {
    *ReasonOut = Reason;
  }
  return (Reason == RKG_VID_CAL_R_OK) ? 1u : 0u;
}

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

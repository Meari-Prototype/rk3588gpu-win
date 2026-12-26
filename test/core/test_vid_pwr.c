// test_vid_pwr.c：hosttest_core 的用例之一，覆盖视频的资源窗口与电源——视频与编码核窗口并入 GPU 节点、
//   电源域与时钟的快照与步骤表、vdpu、AV1、vdec1、编码核的上下电与复位表、电源开关。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// =====================================================================================================================
// INS-ACPI-MVID vid-window（视频资源并入 GPU 节点）：GPU0 _CRS 第 8 块内存起的视频窗口识别（header-only video_calc.h，
//   video_hw.c 的 RkgVidWinMapFromRes 用同一份）与显示判定的新规则，以及 AV1 两块窗口的识别（header-only video_av1_calc.h）。
//   真实输入按 acpi/gpu0-ssdt.asl 的 _CRS 顺序：GPU 0xFB000000/0x200000、VOP2 0xFDD90000/0x4200、HDMI0、HDMI1、
//   PHY0、PHY1、Gamma 0xFDD95000/0x1000，随后 4 个中断（GSIV 124/125/126/188）。板上现行的表是 7 块内存 + 4 个中断
//   （开发板实测启动日志）；第 8 块 vdec0 0xFDC38000/0x800 已写入测试 ACPI 表（acpi/gpu0-ssdt.asl 的 _CRS 段），
//   开发板待验证；基址 0xFDC40000 是主线设备树 vdec1 的地址，不是本板的地址，不在表里，识别仍报未知块。
//   AV1 的两块窗口是测试 ACPI 表（acpi/gpu0-ssdt.asl）的第 9、10 块：第 9 块
//   AV1 解码器 0xFDC70000/0x800、第 10 块
//   AV1 的 VSI IOMMU 0xFDCA0000/0x600，随后 GSIV 140/141；它们的识别在 RkgVidAv1CalcWinFromRes，vdec0 的识别把
//   这两个基址视为已知。厂商另有的 cache 0xFDC80000 与 afbc 0xFDC90000 主线不用，测试表不放，两个识别都当未知。
//   vdec1 的窗口是同一张表的第 15 块（0xFDC48000/0x800，随后 GSIV 129/130）：识别在 vdec0 用的同一函数里完成
//   （RKG_VID_WIN_RES 的 HaveVdec1/Vdec1Pa/Vdec1Len），编码核的四块并入后整表 15 块内存 16 路中断。
// =====================================================================================================================

// 与 hosttest_disp.c 的 D49Fill 同一写法：按描述符顺序填一份资源表（Type 用 CM_RESOURCE_TYPE 的值，3 = 内存、2 = 中断）
void
VidFill (RKG_DISP_RES *R, uint32_t I, uint32_t Type, uint64_t Pa, uint32_t Len)
{
  R[I].Type = Type;
  R[I].Pa = Pa;
  R[I].Len = Len;
}

// 起点 14 块测试表的 28 个描述符（14 块内存 + 14 个中断，acpi/gpu0-ssdt.asl 的 _CRS 原样），函数体在下面
static void
VidFillFullCrs (RKG_DISP_RES *R);

// VDPU121 与 rkjpegd 的两块窗口与四路中断并入之后的识别与路数（函数体在 VidFillFullCrs 之后）
static void
TestVidWindowV121Jpegd (void);

// VEPU121 的窗口与八路中断并入之后的识别与路数（函数体在 TestVidWindowV121Jpegd 之后）
static void
TestVidWindowJpege (void);

// RGA3 两核的两块窗口与两路中断并入之后的识别与路数（函数体在 TestVidWindowJpege 之后）
static void
TestVidWindowRga3 (void);

// IEP2 的窗口与一路中断并入之后的识别与路数（函数体在 TestVidWindowRga3 之后）
static void
TestVidWindowIep2 (void);

void
TestVidWindow (void)
{
  RKG_DISP_RES    R[32];
  RKG_DISP_WIN_RES Win;
  RKG_VID_WIN_RES V;
  RKG_VID_AV1_WIN_RES A;
  RKG_VID_VENC_WIN_RES E;
  uint32_t        I;

  Section("INS-ACPI-MVID vid-window");

  // 1. 真实的 8 块内存表：第 8 块 vdec0 0xFDC38000/0x800，识别成立；同一份输入的显示判定不变。
  VidFill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  VidFill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  VidFill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  VidFill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  VidFill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  VidFill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  VidFill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  VidFill(R, 7, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000800u);
  for (I = 8u; I < 12u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidCalcWinFromRes(12u, R, &V) == 1u && V.HaveWindow == 1u && V.MemCount == 8u &&
        V.Pa == 0xFDC38000ull && V.Len == 0x800u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "[board + test table] 8 memories with vdec0 0xfdc38000/800 at resource 8: recognized, nothing unknown or short");
  Check(RkgDispCalcWinFromRes(12u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 7u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u,
        "the same table: display judgement unchanged, six windows from the first 7 memories");

  // 2. 长度不足：vdec0 只给 0x400（盖不住 +0x700 起的两组 IOMMU），不识别，报第 8 块。
  VidFill(R, 7, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000400u);
  Check(RkgVidCalcWinFromRes(12u, R, &V) == 0u && V.HaveWindow == 0u && V.MemCount == 8u &&
        V.ShortIndex == 8u && V.BadIndex == 0u,
        "vdec0 shorter than 0x800 (resource 8 length 0x400): not recognized, resource 8 reported as short");

  // 3. 基址不在表里：0xFDC40000 是主线设备树 vdec1 的地址，与本板不符（本板的 vdec1 是 0xFDC48000），仍当未知块，
  //    报第 8 块未知。
  VidFill(R, 7, RKG_DISP_RES_MEMORY, 0xFDC40000ull, 0x00000800u);
  Check(RkgVidCalcWinFromRes(12u, R, &V) == 0u && V.HaveWindow == 0u && V.HaveVdec1 == 0u &&
        V.BadIndex == 8u && V.ShortIndex == 0u,
        "base 0xfdc40000 (the mainline vdec1 address, not this board's 0xfdc48000) is not in the table: "
        "resource 8 reported as unknown");

  // 4. vdec0 出现两次：取第一块（第 8 块），重复的第二块不报未知也不报长度不足。
  VidFill(R, 7, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000800u);
  VidFill(R, 8, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000800u);
  for (I = 9u; I < 12u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidCalcWinFromRes(12u, R, &V) == 1u && V.Pa == 0xFDC38000ull && V.Len == 0x800u &&
        V.BadIndex == 0u && V.ShortIndex == 0u,
        "vdec0 listed twice (resources 8 and 9): the first one is taken, the duplicate is not reported");

  // 5. vdec0 排在 Gamma 之前：第 7 块是 vdec0 0xFDC38000/0x800、第 8 块是 Gamma。显示判定按现有规则回固定地址
  //    （第 7 块长度不足 0x1000，报资源 7）；视频识别只看第 8 块起，vdec0 不参与，Gamma 是未知块。
  VidFill(R, 6, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000800u);
  VidFill(R, 7, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  for (I = 8u; I < 12u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcWinFromRes(12u, R, &Win) == 0u && Win.UseResource == 0u && Win.BadIndex == 7u &&
        Win.BadType == RKG_DISP_RES_MEMORY && Win.BadLen == 0x800u,
        "vdec0 placed before gamma: display windows fall back to fixed addresses, resource 7 reported");
  Check(RkgVidCalcWinFromRes(12u, R, &V) == 0u && V.HaveWindow == 0u && V.MemCount == 8u &&
        V.BadIndex == 8u && V.ShortIndex == 0u,
        "the same table: vdec0 at memory 7 is outside the video scan, gamma at memory 8 is the unknown block");

  // 6. vdec0 之后还有一块不在表里的窗口（厂商的 afbc 窗口 0xFDC90000，主线不用，测试表不放）：vdec0 照常识别，
  //    未知块单独报出。
  VidFill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  VidFill(R, 7, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000800u);
  VidFill(R, 8, RKG_DISP_RES_MEMORY, 0xFDC90000ull, 0x00000800u);
  for (I = 9u; I < 13u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidCalcWinFromRes(13u, R, &V) == 1u && V.Pa == 0xFDC38000ull && V.Len == 0x800u && V.BadIndex == 9u,
        "vdec0 at resource 8 plus an unknown window at resource 9: vdec0 recognized, resource 9 reported");

  // 7. 板上现行的表（7 块内存 + 4 个中断）与旧表（1 块内存）：没有第 8 块内存，不识别、不报未知。
  VidFill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  VidFill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  VidFill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  VidFill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  VidFill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  VidFill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  VidFill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  for (I = 7u; I < 11u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidCalcWinFromRes(11u, R, &V) == 0u && V.HaveWindow == 0u && V.MemCount == 7u &&
        V.BadIndex == 0u && V.ShortIndex == 0u,
        "[board] current 7-memory table: no video scan, nothing recognized, nothing reported");
  VidFill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  for (I = 1u; I < 5u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidCalcWinFromRes(5u, R, &V) == 0u && V.HaveWindow == 0u && V.MemCount == 1u &&
        V.BadIndex == 0u && V.ShortIndex == 0u,
        "older table (1 memory + 4 interrupts): no video scan, nothing reported");

  // 8. 空表与空数组：不识别，不越界读。
  Check(RkgVidCalcWinFromRes(0u, R, &V) == 0u && V.HaveWindow == 0u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "empty resource list: nothing recognized, no read past the array");
  Check(RkgVidCalcWinFromRes(4u, NULL, &V) == 0u && V.HaveWindow == 0u,
        "NULL resource array: nothing recognized, no read");

  // 9. 并入编码核之前的表：10 块内存 + 8 路中断（现行测试表的子集）：vdec0 与 AV1 的两块
  //    都识别，vdec0 的识别
  //    不把 AV1 的两块报为未知；同一份输入的显示判定不变。中断取值取自 acpi/gpu0-ssdt.asl（GSIV 140/141）。
  VidFill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  VidFill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  VidFill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  VidFill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  VidFill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  VidFill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  VidFill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  VidFill(R, 7, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000800u);
  VidFill(R, 8, RKG_DISP_RES_MEMORY, 0xFDC70000ull, 0x00000800u);
  VidFill(R, 9, RKG_DISP_RES_MEMORY, 0xFDCA0000ull, 0x00000600u);
  for (I = 10u; I < 18u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidCalcWinFromRes(18u, R, &V) == 1u && V.HaveWindow == 1u && V.MemCount == 10u &&
        V.Pa == 0xFDC38000ull && V.Len == 0x800u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "[test table] 10 memories with av1 0xfdc70000/800 and its iommu 0xfdca0000/600: vdec0 recognized, "
        "the two av1 bases are not reported as unknown");
  Check(RkgVidAv1CalcWinFromRes(18u, R, &A) == 1u && A.HaveDecoder == 1u && A.HaveMmu == 1u &&
        A.Pa == 0xFDC70000ull && A.Len == 0x800u && A.MmuPa == 0xFDCA0000ull && A.MmuLen == 0x600u &&
        A.MemCount == 10u && A.ShortIndex == 0u,
        "[test table] 10 memories: both av1 windows recognized with the table's base addresses and lengths");
  Check(RkgDispCalcWinFromRes(18u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 9u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u,
        "[test table] the same table: display judgement unchanged, six windows from the first 7 memories");

  // 10. 解码器窗口长度不足：只给 0x400（盖不住 swreg 段），不识别，报第 9 块；vdec0 的识别把这个基址视为已知，
  //     不报未知。
  VidFill(R, 8, RKG_DISP_RES_MEMORY, 0xFDC70000ull, 0x00000400u);
  Check(RkgVidAv1CalcWinFromRes(18u, R, &A) == 1u && A.HaveDecoder == 0u && A.HaveMmu == 1u &&
        A.MmuPa == 0xFDCA0000ull && A.MmuLen == 0x600u && A.ShortIndex == 9u,
        "av1 decoder shorter than 0x800 (resource 9 length 0x400): not recognized, resource 9 reported as short");
  Check(RkgVidCalcWinFromRes(18u, R, &V) == 1u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "the same table: the vdec0 scan does not report the short av1 decoder as unknown");

  // 11. VSI IOMMU 窗口长度不足：只给 0x400（页目录、页表与 PTA 各 4 KiB 盖不住），不识别，报第 10 块。
  VidFill(R, 8, RKG_DISP_RES_MEMORY, 0xFDC70000ull, 0x00000800u);
  VidFill(R, 9, RKG_DISP_RES_MEMORY, 0xFDCA0000ull, 0x00000400u);
  Check(RkgVidAv1CalcWinFromRes(18u, R, &A) == 1u && A.HaveDecoder == 1u && A.Pa == 0xFDC70000ull &&
        A.Len == 0x800u && A.HaveMmu == 0u && A.ShortIndex == 10u,
        "av1 iommu shorter than 0x600 (resource 10 length 0x400): not recognized, resource 10 reported as short");

  // 12. 只有解码器一块（表里没有 VSI IOMMU）与只有 VSI IOMMU 一块：各认出一块，另一块不认出、不报。
  VidFill(R, 9, 2u, 0, 0);
  VidFill(R, 10, 2u, 0, 0);
  Check(RkgVidAv1CalcWinFromRes(18u, R, &A) == 1u && A.HaveDecoder == 1u && A.HaveMmu == 0u &&
        A.Pa == 0xFDC70000ull && A.Len == 0x800u && A.ShortIndex == 0u,
        "only the av1 decoder in the table: decoder recognized, no iommu, nothing reported");
  VidFill(R, 8, 2u, 0, 0);
  VidFill(R, 9, RKG_DISP_RES_MEMORY, 0xFDCA0000ull, 0x00000600u);
  VidFill(R, 10, 2u, 0, 0);
  Check(RkgVidAv1CalcWinFromRes(18u, R, &A) == 1u && A.HaveDecoder == 0u && A.HaveMmu == 1u &&
        A.MmuPa == 0xFDCA0000ull && A.MmuLen == 0x600u && A.ShortIndex == 0u,
        "only the av1 iommu in the table: iommu recognized, no decoder, nothing reported");

  // 13. 解码器窗口出现两次：取第一块，重复的第二块不报未知也不报长度不足。
  VidFill(R, 8, RKG_DISP_RES_MEMORY, 0xFDC70000ull, 0x00000800u);
  VidFill(R, 9, RKG_DISP_RES_MEMORY, 0xFDC70000ull, 0x00000800u);
  VidFill(R, 10, 2u, 0, 0);
  Check(RkgVidAv1CalcWinFromRes(18u, R, &A) == 1u && A.HaveDecoder == 1u && A.Pa == 0xFDC70000ull &&
        A.Len == 0x800u && A.HaveMmu == 0u && A.ShortIndex == 0u,
        "av1 decoder listed twice (resources 9 and 10): the first one is taken, the duplicate is not reported");

  // 14. 旧测试表（8 块内存 + 6 路中断，并入 AV1 之前的表，只到 vdec0）与旧表（1 块内存）：AV1 的两块都不认出、不报。
  VidFill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  VidFill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  VidFill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  VidFill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  VidFill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  VidFill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  VidFill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  VidFill(R, 7, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000800u);
  for (I = 8u; I < 14u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidAv1CalcWinFromRes(14u, R, &A) == 0u && A.HaveDecoder == 0u && A.HaveMmu == 0u &&
        A.MemCount == 8u && A.ShortIndex == 0u,
        "[test table before av1] 8 memories with vdec0 only: no av1 window, nothing recognized, nothing reported");
  VidFill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  for (I = 1u; I < 5u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidAv1CalcWinFromRes(5u, R, &A) == 0u && A.HaveDecoder == 0u && A.HaveMmu == 0u &&
        A.MemCount == 1u && A.ShortIndex == 0u,
        "older table (1 memory + 4 interrupts): no av1 window, nothing reported");

  // 15. 空表与空数组：不识别，不越界读。
  Check(RkgVidAv1CalcWinFromRes(0u, R, &A) == 0u && A.HaveDecoder == 0u && A.HaveMmu == 0u &&
        A.ShortIndex == 0u,
        "empty resource list: nothing recognized, no read past the array");
  Check(RkgVidAv1CalcWinFromRes(4u, NULL, &A) == 0u && A.HaveDecoder == 0u && A.HaveMmu == 0u,
        "NULL resource array: nothing recognized, no read");

  // 16. 并入 vdec1 之后的测试表：起点 14 块（VidFillFullCrs）加第 15 块 vdec1 0xFDC48000/0x800，随后 GSIV 129/130
  //     （acpi/gpu0-ssdt.asl 原样，共 15 块内存 + 16 路中断）。vdec1 识别为已知（HaveVdec1 为真，基址与长度取自表），
  //     vdec0 照常识别；AV1 与编码核的识别不把这个基址报为未知；同一份输入的显示判定不变。
  VidFillFullCrs(R);
  VidFill(R, 14, RKG_DISP_RES_MEMORY, 0xFDC48000ull, 0x00000800u);
  for (I = 15u; I < 31u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidCalcWinFromRes(31u, R, &V) == 1u && V.HaveWindow == 1u && V.HaveVdec1 == 1u &&
        V.Pa == 0xFDC38000ull && V.Len == 0x800u && V.Vdec1Pa == 0xFDC48000ull && V.Vdec1Len == 0x800u &&
        V.MemCount == 15u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "[test table] 15 memories with vdec1 0xfdc48000/800 at resource 15: both vdec0 and vdec1 recognized, "
        "nothing unknown or short");
  Check(RkgVidAv1CalcWinFromRes(31u, R, &A) == 1u && A.HaveDecoder == 1u && A.HaveMmu == 1u &&
        A.MemCount == 15u && A.ShortIndex == 0u,
        "the same table: both av1 windows still recognized, the vdec1 base is not reported");
  Check(RkgVidVencCalcWinFromRes(31u, R, &E) == 1u && E.HaveCore0 == 1u && E.HaveMmu0 == 1u &&
        E.HaveCore1 == 1u && E.HaveMmu1 == 1u && E.MemCount == 15u && E.ShortIndex == 0u,
        "the same table: all four encoder windows still recognized, the vdec1 base is not reported");
  Check(RkgDispCalcWinFromRes(31u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 14u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u,
        "the same table: display judgement unchanged, six windows from the first 7 memories");

  // 17. vdec1 长度不足：只给 0x400（盖不住 +0x700 起的两组 IOMMU），不识别，报第 15 块；vdec0 照常识别，
  //     未知块仍为 0。
  VidFill(R, 14, RKG_DISP_RES_MEMORY, 0xFDC48000ull, 0x00000400u);
  Check(RkgVidCalcWinFromRes(31u, R, &V) == 1u && V.HaveWindow == 1u && V.HaveVdec1 == 0u &&
        V.Vdec1Pa == 0u && V.Vdec1Len == 0u && V.ShortIndex == 15u && V.BadIndex == 0u,
        "vdec1 shorter than 0x800 (resource 15 length 0x400): not recognized, resource 15 reported as short");

  // 18. vdec1 出现两次：取第一块（第 15 块），重复的第二块不报未知也不报长度不足。
  VidFill(R, 14, RKG_DISP_RES_MEMORY, 0xFDC48000ull, 0x00000800u);
  VidFill(R, 15, RKG_DISP_RES_MEMORY, 0xFDC48000ull, 0x00000800u);
  for (I = 16u; I < 31u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidCalcWinFromRes(31u, R, &V) == 1u && V.HaveVdec1 == 1u && V.Vdec1Pa == 0xFDC48000ull &&
        V.Vdec1Len == 0x800u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "vdec1 listed twice (resources 15 and 16): the first one is taken, the duplicate is not reported");

  // 19. 起点的 14 块、14 路测试表（VidFillFullCrs，并入 vdec1 之前的表）：HaveVdec1 为假，不报未知也不报长度不足；
  //     返回值与原有字段不变。
  VidFillFullCrs(R);
  Check(RkgVidCalcWinFromRes(28u, R, &V) == 1u && V.HaveWindow == 1u && V.HaveVdec1 == 0u &&
        V.Vdec1Pa == 0u && V.Vdec1Len == 0u && V.MemCount == 14u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "[test table before vdec1] 14 memories: no vdec1 window, nothing reported, vdec0 unchanged");

  TestVidWindowV121Jpegd();
  TestVidWindowJpege();
  TestVidWindowRga3();
  TestVidWindowIep2();
}

// =====================================================================================================================
// INS-ACPI-MVID venc-window（编码核 0/1 的四块窗口并入 GPU 节点）：第 11～14 块内存的识别（header-only
//   video_venc_calc.h，video_hw.c 的 RkgVidWinMapFromRes 用同一份）。真实输入按起点测试表（并入 vdec1 之前）的 _CRS 顺序：
//   前 10 块（GPU、六块显示窗口、vdec0 0xFDC38000/0x800、AV1 的两块）之后是编码核 0 0xFDBD0000/0x6000、编码核 0 的
//   IOMMU 组 0xFDBDF000/0x80（+0x00 与 +0x40 两组）、编码核 1 0xFDBE0000/0x6000、编码核 1 的 IOMMU 组
//   0xFDBEF000/0x80，随后 14 个中断（GSIV 124/125/126/188/127/128/140/141/133/131/132/136/134/135）；
//   现行表在此之后还有第 15 块 vdec1 0xFDC48000/0x800 与 GSIV 129/130（用例见 TestVidWindow 的第 16 组）。
// =====================================================================================================================

// 起点测试表（并入 vdec1 之前）的 28 个描述符（14 块内存 + 14 个中断）
static void
VidFillFullCrs (RKG_DISP_RES *R)
{
  uint32_t I;

  VidFill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  VidFill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  VidFill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  VidFill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  VidFill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  VidFill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  VidFill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  VidFill(R, 7, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000800u);
  VidFill(R, 8, RKG_DISP_RES_MEMORY, 0xFDC70000ull, 0x00000800u);
  VidFill(R, 9, RKG_DISP_RES_MEMORY, 0xFDCA0000ull, 0x00000600u);
  VidFill(R, 10, RKG_DISP_RES_MEMORY, 0xFDBD0000ull, 0x00006000u);
  VidFill(R, 11, RKG_DISP_RES_MEMORY, 0xFDBDF000ull, 0x00000080u);
  VidFill(R, 12, RKG_DISP_RES_MEMORY, 0xFDBE0000ull, 0x00006000u);
  VidFill(R, 13, RKG_DISP_RES_MEMORY, 0xFDBEF000ull, 0x00000080u);
  for (I = 14u; I < 28u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
}

// 现行测试表的 37 个描述符：起点 14 块（VidFillFullCrs）加第 15 块 vdec1 0xFDC48000/0x800、第 16 块 VDPU121
//   0xFDB50000/0x1000、第 17 块 rkjpegd 0xFDB90000/0x500，随后 20 个中断（GSIV 124/125/126/188/127/128/140/141/
//   133/131/132/136/134/135/129/130/151/150/161/162，acpi/gpu0-ssdt.asl 的 _CRS 原样）。
static void
VidFillV121JpegdCrs (RKG_DISP_RES *R)
{
  uint32_t I;

  VidFillFullCrs(R);
  VidFill(R, 14, RKG_DISP_RES_MEMORY, 0xFDC48000ull, 0x00000800u);
  VidFill(R, 15, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00001000u);
  VidFill(R, 16, RKG_DISP_RES_MEMORY, 0xFDB90000ull, 0x00000500u);
  for (I = 17u; I < 37u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
}

// INS-ACPI-MVID vid-window（续）：VDPU121 与 rkjpegd 的窗口在 RkgVidCalcWinFromRes 里识别（基址 0xFDB50000、长度
//   不小于 0x1000；基址 0xFDB90000、长度不小于 0x500），视频中断路数收 16。两个单元还没有在开发板上运行过，真实
//   输入取现行测试表（acpi/gpu0-ssdt.asl）与厂商设备树的地址。
static void
TestVidWindowV121Jpegd (void)
{
  RKG_DISP_RES         R[40];
  RKG_DISP_WIN_RES     Win;
  RKG_VID_WIN_RES      V;
  RKG_VID_AV1_WIN_RES  A;
  RKG_VID_VENC_WIN_RES E;
  uint32_t             N;
  uint32_t             I;

  Section("INS-ACPI-MVID vid-window vdpu121 jpegd");

  // 1. 现行测试表 17 块内存 + 20 路中断：VDPU121 与 rkjpegd 都识别，基址与长度取自表；vdec0、vdec1 照常识别；
  //    AV1 与编码核的识别不把两个新基址报为未知；同一份输入的显示判定不变。
  VidFillV121JpegdCrs(R);
  Check(RkgVidCalcWinFromRes(37u, R, &V) == 1u && V.HaveWindow == 1u && V.HaveVdec1 == 1u &&
        V.HaveVdpu121 == 1u && V.Vdpu121Pa == 0xFDB50000ull && V.Vdpu121Len == 0x1000u &&
        V.HaveJpegd == 1u && V.JpegdPa == 0xFDB90000ull && V.JpegdLen == 0x500u &&
        V.MemCount == 17u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "[test table] 17 memories: vdpu121 0xfdb50000/1000 (resource 16) and jpegd 0xfdb90000/500 (resource 17) "
        "recognized, vdec0 and vdec1 too, nothing unknown or short");
  Check(V.Pa == 0xFDC38000ull && V.Len == 0x800u && V.Vdec1Pa == 0xFDC48000ull && V.Vdec1Len == 0x800u,
        "the same table: vdec0 0xfdc38000/800 and vdec1 0xfdc48000/800 unchanged");
  Check(RkgVidAv1CalcWinFromRes(37u, R, &A) == 1u && A.HaveDecoder == 1u && A.HaveMmu == 1u &&
        A.MemCount == 17u && A.ShortIndex == 0u,
        "the same table: both av1 windows still recognized, the two new bases are not reported");
  Check(RkgVidVencCalcWinFromRes(37u, R, &E) == 1u && E.HaveCore0 == 1u && E.HaveMmu0 == 1u &&
        E.HaveCore1 == 1u && E.HaveMmu1 == 1u && E.MemCount == 17u && E.ShortIndex == 0u,
        "the same table: all four encoder windows still recognized, the two new bases are not reported");
  Check(RkgDispCalcWinFromRes(37u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 16u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u,
        "the same table: display judgement unchanged, six windows from the first 7 memories");

  // 2. VDPU121 只给 0x800（盖不住 +0x800 的 IOMMU 与 +0xC10 的清缓存寄存器）：不识别，报第 16 块长度不足；
  //    rkjpegd 照常识别。
  VidFill(R, 15, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00000800u);
  Check(RkgVidCalcWinFromRes(37u, R, &V) == 1u && V.HaveVdpu121 == 0u && V.Vdpu121Pa == 0u &&
        V.Vdpu121Len == 0u && V.HaveJpegd == 1u && V.ShortIndex == 16u && V.BadIndex == 0u,
        "vdpu121 shorter than 0x1000 (resource 16 length 0x800): not recognized, resource 16 reported as short");

  // 3. rkjpegd 只给 0x400（设备树 jpegd 的 reg 长度，盖不住 +0x480 的 IOMMU）：不识别，报第 17 块长度不足。
  VidFill(R, 15, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00001000u);
  VidFill(R, 16, RKG_DISP_RES_MEMORY, 0xFDB90000ull, 0x00000400u);
  Check(RkgVidCalcWinFromRes(37u, R, &V) == 1u && V.HaveVdpu121 == 1u && V.HaveJpegd == 0u &&
        V.JpegdPa == 0u && V.JpegdLen == 0u && V.ShortIndex == 17u && V.BadIndex == 0u,
        "jpegd shorter than 0x500 (resource 17 length 0x400): not recognized, resource 17 reported as short");

  // 4. 两块都不够长：两块都不识别，只报第一块（第 16 块）。
  VidFill(R, 15, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00000800u);
  Check(RkgVidCalcWinFromRes(37u, R, &V) == 1u && V.HaveVdpu121 == 0u && V.HaveJpegd == 0u &&
        V.ShortIndex == 16u && V.BadIndex == 0u,
        "both new windows too short: neither recognized, the first one (resource 16) reported");

  // 5. 0xFDB50400/0x400（设备树 vdpu 节点的 reg，即解码段起点）：不是已知基址，按未知块报第 16 块。
  VidFill(R, 15, RKG_DISP_RES_MEMORY, 0xFDB50400ull, 0x00000400u);
  VidFill(R, 16, RKG_DISP_RES_MEMORY, 0xFDB90000ull, 0x00000500u);
  Check(RkgVidCalcWinFromRes(37u, R, &V) == 1u && V.HaveVdpu121 == 0u && V.HaveJpegd == 1u &&
        V.BadIndex == 16u && V.ShortIndex == 0u,
        "base 0xfdb50400 (the vdpu decoder segment, not the window base) is unknown: resource 16 reported");

  // 6. 两块各再出现一次（第 18、19 块，长度不足）：各取第一块，重复的不报未知也不报长度不足。
  VidFill(R, 15, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00001000u);
  VidFill(R, 17, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00000400u);
  VidFill(R, 18, RKG_DISP_RES_MEMORY, 0xFDB90000ull, 0x00000100u);
  Check(RkgVidCalcWinFromRes(37u, R, &V) == 1u && V.HaveVdpu121 == 1u && V.Vdpu121Len == 0x1000u &&
        V.HaveJpegd == 1u && V.JpegdLen == 0x500u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "vdpu121 and jpegd listed twice (resources 18 and 19 shorter): the first ones taken, duplicates not reported");

  // 7. 并入之前的表（15 块内存 + 16 路中断，到 vdec1 为止）与起点的 14 块表：两个新字段为假，原有字段不变。
  VidFillFullCrs(R);
  VidFill(R, 14, RKG_DISP_RES_MEMORY, 0xFDC48000ull, 0x00000800u);
  for (I = 15u; I < 31u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidCalcWinFromRes(31u, R, &V) == 1u && V.HaveVdec1 == 1u && V.HaveVdpu121 == 0u &&
        V.HaveJpegd == 0u && V.Vdpu121Pa == 0u && V.JpegdPa == 0u && V.MemCount == 15u &&
        V.BadIndex == 0u && V.ShortIndex == 0u,
        "[test table before vdpu121] 15 memories: no vdpu121 or jpegd window, nothing reported");
  VidFillFullCrs(R);
  Check(RkgVidCalcWinFromRes(28u, R, &V) == 1u && V.HaveVdec1 == 0u && V.HaveVdpu121 == 0u &&
        V.HaveJpegd == 0u && V.MemCount == 14u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "[test table before vdec1] 14 memories: no vdpu121 or jpegd window, nothing reported");

  // 8. 十六路齐全的路数（视频中断 16 路；video.h 的中断索引 12～15 与 GSIV 只在内核头里，主机单测看不到）。
  Check(RKG_VID_IRQ_RES_JPEGD == 16u && RKG_VID_IRQ_RES_VDEC1 == 12u,
        "irq resources: 16 video lines with vdpu121 and jpegd, 12 without them");

  // 9. 路数：按 _CRS 顺序逐路登记到第 16 路得 16，选十六路的行；16、12、10、4、2 都合法，13、14、15、17 写 W。
  N = 0u;
  for (I = 0u; I < 16u; I++) {
    N = RkgVidIrqResCount(N, I);
  }
  Check(N == 16u && RkgVidIrqResLine(N) == RKG_VID_IRQ_LINE_JPEGD,
        "irq resources: resources 1 through 16 (the current table) -> 16 entries, the sixteen-way line");
  Check(RkgVidIrqResLine(12u) == RKG_VID_IRQ_LINE_VDEC1 && RkgVidIrqResLine(10u) == RKG_VID_IRQ_LINE_ALL &&
        RkgVidIrqResLine(4u) == RKG_VID_IRQ_LINE_AV1 && RkgVidIrqResLine(2u) == RKG_VID_IRQ_LINE_VDEC0,
        "irq resources: 12, 10, 4 and 2 still pick their own lines");
  Check(RkgVidIrqResLine(13u) == RKG_VID_IRQ_LINE_BAD && RkgVidIrqResLine(14u) == RKG_VID_IRQ_LINE_BAD &&
        RkgVidIrqResLine(15u) == RKG_VID_IRQ_LINE_BAD && RkgVidIrqResLine(17u) == RKG_VID_IRQ_LINE_BAD,
        "irq resources: 13, 14, 15 and 17 are reported as a misconfigured table");
  Check(RkgVidIrqResCount(16u, 13u) == 16u && RKG_VID_IRQ_LINE_JPEGD != RKG_VID_IRQ_LINE_BAD &&
        RKG_VID_IRQ_LINE_JPEGD != RKG_VID_IRQ_LINE_VDEC1,
        "irq resources: a later lower index does not shrink 16; the sixteen-way line is its own value");
}

// VEPU121 并入后的表共 46 个描述符：18 块内存（起点 14 块加 vdec1、VDPU121、rkjpegd 三块，再加 VEPU121 0xFDBA0000/0x10000）
// 在前，28 路中断（GSIV 124/125/126/188/127/128/140/141/133/131/132/136/134/135/129/130/151/150/161/162/
// 154/153/156/155/158/157/160/159，acpi/gpu0-ssdt.asl 的 _CRS 原样）在后。
void
VidFillJpegeCrs (RKG_DISP_RES *R)
{
  uint32_t I;

  VidFill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  VidFill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  VidFill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  VidFill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  VidFill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  VidFill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  VidFill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  VidFill(R, 7, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000800u);
  VidFill(R, 8, RKG_DISP_RES_MEMORY, 0xFDC70000ull, 0x00000800u);
  VidFill(R, 9, RKG_DISP_RES_MEMORY, 0xFDCA0000ull, 0x00000600u);
  VidFill(R, 10, RKG_DISP_RES_MEMORY, 0xFDBD0000ull, 0x00006000u);
  VidFill(R, 11, RKG_DISP_RES_MEMORY, 0xFDBDF000ull, 0x00000080u);
  VidFill(R, 12, RKG_DISP_RES_MEMORY, 0xFDBE0000ull, 0x00006000u);
  VidFill(R, 13, RKG_DISP_RES_MEMORY, 0xFDBEF000ull, 0x00000080u);
  VidFill(R, 14, RKG_DISP_RES_MEMORY, 0xFDC48000ull, 0x00000800u);
  VidFill(R, 15, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00001000u);
  VidFill(R, 16, RKG_DISP_RES_MEMORY, 0xFDB90000ull, 0x00000500u);
  VidFill(R, 17, RKG_DISP_RES_MEMORY, 0xFDBA0000ull, 0x00010000u);
  for (I = 18u; I < 46u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
}

// INS-ACPI-MVID vid-window（续）：VEPU121 的窗口在 RkgVidCalcWinFromRes 里识别（基址 0xFDBA0000、长度不小于
//   0x10000，四个核共用一块），视频中断路数收 24。四个核还没有在开发板上运行过，真实输入取现行测试表
//   （acpi/gpu0-ssdt.asl 的 _CRS 顺序）与厂商设备树的地址。
static void
TestVidWindowJpege (void)
{
  RKG_DISP_RES    R[48];
  RKG_VID_WIN_RES V;
  uint32_t        N;
  uint32_t        I;

  Section("INS-ACPI-MVID vid-window jpege");

  // 1. 现行测试表 18 块内存 + 28 路中断：VEPU121 识别，基址与长度取自表；前面五种窗口照常识别，没有未知块与
  //    长度不足块。
  VidFillJpegeCrs(R);
  Check(RkgVidCalcWinFromRes(46u, R, &V) == 1u && V.HaveJpege == 1u && V.JpegePa == 0xFDBA0000ull &&
        V.JpegeLen == 0x10000u && V.MemCount == 18u && V.BadIndex == 0u && V.ShortIndex == 0u &&
        V.HaveWindow == 1u && V.HaveVdec1 == 1u && V.HaveVdpu121 == 1u && V.HaveJpegd == 1u,
        "[test table] 18 memories: VEPU121 0xfdba0000/10000 (resource 18) recognized with the table's values, "
        "the five windows before it too, nothing unknown or short");

  // 2. 只给 0x8000（盖不住 +0xC10 的清缓存寄存器）：不识别，报第 18 块长度不足。
  VidFillJpegeCrs(R);
  VidFill(R, 17, RKG_DISP_RES_MEMORY, 0xFDBA0000ull, 0x00008000u);
  Check(RkgVidCalcWinFromRes(46u, R, &V) == 1u && V.HaveJpege == 0u && V.JpegePa == 0u && V.JpegeLen == 0u &&
        V.ShortIndex == 18u && V.BadIndex == 0u,
        "vepu121 shorter than 0x10000 (resource 18 length 0x8000): not recognized, resource 18 reported as short");

  // 3. 核 1 的起点 0xFDBA4000/0x4000（设备树的第二个核，不是窗口基址）：不是已知基址，按未知块报第 18 块。
  VidFillJpegeCrs(R);
  VidFill(R, 17, RKG_DISP_RES_MEMORY, 0xFDBA4000ull, 0x00004000u);
  Check(RkgVidCalcWinFromRes(46u, R, &V) == 1u && V.HaveJpege == 0u && V.BadIndex == 18u && V.ShortIndex == 0u,
        "base 0xfdba4000 (the second core's register group, not the window base) is unknown: resource 18 reported");

  // 4. 并入 VEPU121 之前的表（17 块内存 + 20 路中断）与更早的 14 块表：新字段为假，原有字段不变。
  VidFillV121JpegdCrs(R);
  Check(RkgVidCalcWinFromRes(37u, R, &V) == 1u && V.HaveJpege == 0u && V.JpegePa == 0u && V.JpegeLen == 0u &&
        V.HaveWindow == 1u && V.HaveVdpu121 == 1u && V.HaveJpegd == 1u && V.MemCount == 17u &&
        V.BadIndex == 0u && V.ShortIndex == 0u,
        "[test table before vepu121] 17 memories: no VEPU121 window, the five earlier windows unchanged");
  VidFillFullCrs(R);
  Check(RkgVidCalcWinFromRes(28u, R, &V) == 1u && V.HaveJpege == 0u && V.JpegePa == 0u && V.MemCount == 14u &&
        V.BadIndex == 0u && V.ShortIndex == 0u,
        "[test table before vdec1] 14 memories: no VEPU121 window, nothing reported");

  // 5. 现行测试表加 DP0 之后的 19 块内存（第 18 块 VEPU121，第 19 块 DP0 0xFDE50000/0x4000，取自
  //    acpi/gpu0-ssdt.asl 的 _CRS 顺序）+ 28 路中断：VEPU121 照常识别；DP0 视为已知，不报未知块、不报长度不足，
  //    也不改任何一种视频窗口的结果。
  VidFillJpegeCrs(R);
  for (I = 46u; I > 18u; I--) {
    R[I] = R[I - 1u];                          // 28 路中断后移一格，第 19 块内存插在它们之前
  }
  VidFill(R, 18, RKG_DISP_RES_MEMORY, 0xFDE50000ull, 0x00004000u);
  Check(RKG_DISP_DP_WIN_PHYS == 0xFDE50000ull &&
        RkgVidCalcWinFromRes(47u, R, &V) == 1u && V.HaveJpege == 1u && V.JpegePa == 0xFDBA0000ull &&
        V.JpegeLen == 0x10000u && V.MemCount == 19u && V.BadIndex == 0u && V.ShortIndex == 0u &&
        V.HaveWindow == 1u && V.HaveVdec1 == 1u && V.HaveVdpu121 == 1u && V.HaveJpegd == 1u,
        "[test table with dp0] 19 memories: VEPU121 (resource 18) recognized, DP0 0xfde50000/4000 (resource 19) "
        "known and not reported, unknown count 0");

  // 6. 二十四路齐全的路数（视频中断 24 路）：24、16、12、10、4、2 都合法，23、25 与 17 写 W。
  Check(RKG_VID_IRQ_RES_JPEGE == 24u && RKG_VID_IRQ_RES_JPEGD == 16u &&
        RKG_VID_WIN_JPEGE_PHYS == 0xFDBA0000ull && RKG_VID_WIN_JPEGE_LEN == 0x00010000u,
        "irq resources: 24 video lines with the four VEPU121 cores; the window is 0xfdba0000/10000");
  N = 0u;
  for (I = 0u; I < 24u; I++) {
    N = RkgVidIrqResCount(N, I);
  }
  Check(N == 24u && RkgVidIrqResLine(N) == RKG_VID_IRQ_LINE_JPEGE,
        "irq resources: resources 1 through 24 (the current table) -> 24 entries, the twenty-four-way line");
  Check(RkgVidIrqResLine(16u) == RKG_VID_IRQ_LINE_JPEGD && RkgVidIrqResLine(12u) == RKG_VID_IRQ_LINE_VDEC1 &&
        RkgVidIrqResLine(10u) == RKG_VID_IRQ_LINE_ALL && RkgVidIrqResLine(4u) == RKG_VID_IRQ_LINE_AV1 &&
        RkgVidIrqResLine(2u) == RKG_VID_IRQ_LINE_VDEC0,
        "irq resources: 16, 12, 10, 4 and 2 still pick their own lines");
  Check(RkgVidIrqResLine(17u) == RKG_VID_IRQ_LINE_BAD && RkgVidIrqResLine(23u) == RKG_VID_IRQ_LINE_BAD &&
        RkgVidIrqResLine(25u) == RKG_VID_IRQ_LINE_BAD,
        "irq resources: 17, 23 and 25 are reported as a misconfigured table");
  Check(RKG_VID_IRQ_LINE_JPEGE != RKG_VID_IRQ_LINE_JPEGD && RKG_VID_IRQ_LINE_JPEGE != RKG_VID_IRQ_LINE_BAD &&
        RkgVidIrqResCount(24u, 15u) == 24u,
        "irq resources: the twenty-four-way line is its own value; a later lower index does not shrink 24");
}

// INS-ACPI-MVID vid-window（续）：RGA3 两核的窗口在 RkgVidCalcWinFromRes 里识别（核 0 0xFDB60000、核 1 0xFDB70000，
//   各不小于 0x1000，块内 +0xF00 起 0x100 是这一核的 IOMMU），视频中断路数收 26。两个核还没有在开发板上运行过，
//   真实输入取现行测试表（acpi/gpu0-ssdt.asl 的 _CRS 顺序：第 21、22 块内存，第 29、30 路中断；第 20 块是 vop_mmu）与厂商设备树
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4656-4703]。

// 现行测试表的 52 个描述符：22 块内存（前 18 块与 `VidFillJpegeCrs` 相同，第 19 块是 DP0 0xFDE50000/0x4000，
// 第 20 块是 vop_mmu 0xFDD97E00/0x200，第 21、22 块是 RGA3 两核）在前，30 路中断（前 28 路相同，随后 GSIV 146、147）
// 在后（acpi/gpu0-ssdt.asl 的 _CRS 原样）。
void
VidFillRga3Crs (RKG_DISP_RES *R)
{
  uint32_t I;

  VidFillJpegeCrs(R);                        // 18 块内存 + 28 路中断（第 18 块 VEPU121）
  for (I = 45u; I >= 18u; I--) {
    R[I + 4u] = R[I];                        // 28 路中断后移四格，第 19～22 块内存插在它们之前
  }
  VidFill(R, 18, RKG_DISP_RES_MEMORY, 0xFDE50000ull, 0x00004000u);   // 第 19 块 DP0
  VidFill(R, 19, RKG_DISP_RES_MEMORY, 0xFDD97E00ull, 0x00000200u);   // 第 20 块 vop_mmu
  VidFill(R, 20, RKG_DISP_RES_MEMORY, 0xFDB60000ull, 0x00001000u);   // 第 21 块 RGA3 核 0
  VidFill(R, 21, RKG_DISP_RES_MEMORY, 0xFDB70000ull, 0x00001000u);   // 第 22 块 RGA3 核 1
  for (I = 50u; I < 52u; I++) {
    VidFill(R, I, 2u, 0, 0);                 // 第 29、30 路中断（GSIV 146、147）
  }
}

static void
TestVidWindowRga3 (void)
{
  RKG_DISP_RES    R[56];
  RKG_VID_WIN_RES V;
  uint32_t        N;
  uint32_t        I;

  Section("INS-ACPI-MVID vid-window rga3");

  // 1. 现行测试表 22 块内存 + 30 路中断：RGA3 两核都识别，基址与长度取自表；前面六种窗口照常识别，没有未知块与
  //    长度不足块。
  VidFillRga3Crs(R);
  Check(RkgVidCalcWinFromRes(52u, R, &V) == 1u && V.HaveRga30 == 1u && V.Rga30Pa == 0xFDB60000ull &&
        V.Rga30Len == 0x1000u && V.HaveRga31 == 1u && V.Rga31Pa == 0xFDB70000ull && V.Rga31Len == 0x1000u &&
        V.MemCount == 22u && V.BadIndex == 0u && V.ShortIndex == 0u &&
        V.HaveWindow == 1u && V.HaveVdec1 == 1u && V.HaveVdpu121 == 1u && V.HaveJpegd == 1u && V.HaveJpege == 1u,
        "[test table] 22 memories: RGA3 core 0 0xfdb60000/1000 (resource 21) and core 1 0xfdb70000/1000 (resource 22) "
        "recognized with the table's values, the six windows before them too, vop_mmu (resource 20) known, "
        "nothing unknown or short");

  // 2. 核 0 只给 0x800（小于 0x1000，盖不住 +0xF00 的 IOMMU）：不识别，报第 21 块长度不足。
  VidFillRga3Crs(R);
  VidFill(R, 20, RKG_DISP_RES_MEMORY, 0xFDB60000ull, 0x00000800u);
  Check(RkgVidCalcWinFromRes(52u, R, &V) == 1u && V.HaveRga30 == 0u && V.Rga30Pa == 0u && V.Rga30Len == 0u &&
        V.HaveRga31 == 1u && V.ShortIndex == 21u && V.BadIndex == 0u,
        "rga3 core 0 shorter than 0x1000 (resource 21 length 0x800): not recognized, resource 21 reported as short");

  // 3. IOMMU 的起点 0xFDB60F00/0x100 不是窗口基址：按未知块报第 21 块。
  VidFillRga3Crs(R);
  VidFill(R, 20, RKG_DISP_RES_MEMORY, 0xFDB60F00ull, 0x00000100u);
  Check(RkgVidCalcWinFromRes(52u, R, &V) == 1u && V.HaveRga30 == 0u && V.BadIndex == 21u && V.ShortIndex == 0u,
        "base 0xfdb60f00 (the core 0 iommu, not the window base) is unknown: resource 21 reported");

  // 4. 只有核 1 一块（核 0 的位置是中断描述符）：核 1 为真、核 0 为假。
  VidFillRga3Crs(R);
  VidFill(R, 20, 2u, 0, 0);
  Check(RkgVidCalcWinFromRes(52u, R, &V) == 1u && V.HaveRga30 == 0u && V.Rga30Pa == 0u &&
        V.HaveRga31 == 1u && V.Rga31Pa == 0xFDB70000ull && V.Rga31Len == 0x1000u && V.MemCount == 21u &&
        V.BadIndex == 0u && V.ShortIndex == 0u,
        "only the RGA3 core 1 window in the table: core 1 recognized, core 0 not, nothing reported");

  // 5. 二十六路齐全的路数：26、24、16、12、10、4、2 都合法，25、27 与 17 写 W。索引 24、25 与 GSIV 146、147
  //    取 video.h（本文件不包含内核头）：核 0 的 SPI 114、核 1 的 SPI 115，每路同时是单元与它的 IOMMU 的中断。
  Check(RKG_VID_IRQ_RES_RGA3 == 26u && RKG_VID_IRQ_RES_JPEGE == 24u && RKG_VID_IRQ_RES_JPEGD == 16u &&
        RKG_VID_WIN_RGA30_PHYS == 0xFDB60000ull && RKG_VID_WIN_RGA30_LEN == 0x00001000u &&
        RKG_VID_WIN_RGA31_PHYS == 0xFDB70000ull && RKG_VID_WIN_RGA31_LEN == 0x00001000u,
        "irq resources: 26 video lines with the two RGA3 cores; each window is 0xfdb60000/1000 and 0xfdb70000/1000");
  N = 0u;
  for (I = 0u; I < 26u; I++) {
    N = RkgVidIrqResCount(N, I);
  }
  Check(N == 26u && RkgVidIrqResLine(N) == RKG_VID_IRQ_LINE_RGA3,
        "irq resources: resources 1 through 26 (the current table) -> 26 entries, the twenty-six-way line");
  Check(RkgVidIrqResLine(24u) == RKG_VID_IRQ_LINE_JPEGE && RkgVidIrqResLine(16u) == RKG_VID_IRQ_LINE_JPEGD &&
        RkgVidIrqResLine(12u) == RKG_VID_IRQ_LINE_VDEC1 && RkgVidIrqResLine(10u) == RKG_VID_IRQ_LINE_ALL &&
        RkgVidIrqResLine(4u) == RKG_VID_IRQ_LINE_AV1 && RkgVidIrqResLine(2u) == RKG_VID_IRQ_LINE_VDEC0,
        "irq resources: 24, 16, 12, 10, 4 and 2 still pick their own lines");
  Check(RkgVidIrqResLine(17u) == RKG_VID_IRQ_LINE_BAD && RkgVidIrqResLine(25u) == RKG_VID_IRQ_LINE_BAD &&
        RkgVidIrqResLine(28u) == RKG_VID_IRQ_LINE_BAD,
        "irq resources: 17, 25 and 28 are reported as a misconfigured table");
  Check(RKG_VID_IRQ_LINE_RGA3 != RKG_VID_IRQ_LINE_JPEGE && RKG_VID_IRQ_LINE_RGA3 != RKG_VID_IRQ_LINE_BAD &&
        RkgVidIrqResCount(26u, 15u) == 26u,
        "irq resources: the twenty-six-way line is its own value; a later lower index does not shrink 26");
}

// INS-ACPI-MVID vid-window（续）：IEP2 的窗口在 RkgVidCalcWinFromRes 里识别（0xFDBB0000，长度不小于 0x1000，块内
//   +0x800 起 0x100 是它的 IOMMU），视频中断路数收 27。真实输入取现行测试表（acpi/gpu0-ssdt.asl 的 _CRS 顺序：第 23
//   块内存，第 31 路中断）与厂商设备树
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4883-4915]。

// 现行测试表的 54 个描述符：23 块内存（前 22 块与 `VidFillRga3Crs` 相同，第 23 块是 IEP2 0xFDBB0000/0x1000）在前，
// 31 路中断（前 30 路相同，随后 GSIV 149）在后（acpi/gpu0-ssdt.asl 的 _CRS 原样）。
static void
VidFillIep2Crs (RKG_DISP_RES *R)
{
  uint32_t I;

  VidFillRga3Crs(R);                         // 22 块内存 + 30 路中断（第 22 块 RGA3 核 1）
  for (I = 51u; I >= 22u; I--) {
    R[I + 1u] = R[I];                        // 30 路中断后移一格，第 23 块 IEP2 插在它们之前
  }
  VidFill(R, 22, RKG_DISP_RES_MEMORY, 0xFDBB0000ull, 0x00001000u);   // 第 23 块 IEP2
  VidFill(R, 53, 2u, 0, 0);                  // 第 31 路中断（GSIV 149）
}

static void
TestVidWindowIep2 (void)
{
  RKG_DISP_RES    R[56];
  RKG_VID_WIN_RES V;
  uint32_t        N;
  uint32_t        I;

  Section("INS-ACPI-MVID vid-window iep2");

  // 1. 现行测试表 23 块内存 + 31 路中断：IEP2 识别，基址与长度取自表；前面七种窗口照常识别，没有未知块与
  //    长度不足块。
  VidFillIep2Crs(R);
  Check(RkgVidCalcWinFromRes(54u, R, &V) == 1u && V.HaveIep2 == 1u && V.Iep2Pa == 0xFDBB0000ull &&
        V.Iep2Len == 0x1000u && V.MemCount == 23u && V.BadIndex == 0u && V.ShortIndex == 0u &&
        V.HaveWindow == 1u && V.HaveVdec1 == 1u && V.HaveVdpu121 == 1u && V.HaveJpegd == 1u &&
        V.HaveJpege == 1u && V.HaveRga30 == 1u && V.HaveRga31 == 1u,
        "[test table] 23 memories: IEP2 0xfdbb0000/1000 (resource 23) recognized with the table's values, "
        "the seven windows before it too, nothing unknown or short");

  // 2. 只给设备树单元的长度 0x500（盖不住 +0x800 的 IOMMU）：不识别，报第 23 块长度不足。
  VidFillIep2Crs(R);
  VidFill(R, 22, RKG_DISP_RES_MEMORY, 0xFDBB0000ull, 0x00000500u);
  Check(RkgVidCalcWinFromRes(54u, R, &V) == 1u && V.HaveIep2 == 0u && V.Iep2Pa == 0u && V.Iep2Len == 0u &&
        V.ShortIndex == 23u && V.BadIndex == 0u,
        "iep2 shorter than 0x1000 (resource 23 length 0x500, the device tree unit length): not recognized, "
        "resource 23 reported as short");

  // 3. IOMMU 的起点 0xFDBB0800/0x100 不是窗口基址：按未知块报第 23 块。
  VidFillIep2Crs(R);
  VidFill(R, 22, RKG_DISP_RES_MEMORY, 0xFDBB0800ull, 0x00000100u);
  Check(RkgVidCalcWinFromRes(54u, R, &V) == 1u && V.HaveIep2 == 0u && V.BadIndex == 23u && V.ShortIndex == 0u,
        "base 0xfdbb0800 (the iep2 iommu, not the window base) is unknown: resource 23 reported");

  // 4. 停在 RGA3 的 22 块内存 + 30 路中断表：IEP2 不识别，不报未知也不报长度不足，其余字段不变。
  VidFillRga3Crs(R);
  Check(RkgVidCalcWinFromRes(52u, R, &V) == 1u && V.HaveIep2 == 0u && V.Iep2Pa == 0u && V.Iep2Len == 0u &&
        V.MemCount == 22u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "[test table before iep2] 22 memories: no iep2 window, nothing reported");

  // 5. 二十七路齐全的路数：27、26、24、16、12、10、4、2 都合法，25、28 与 17 写 W。索引 26 与 GSIV 149 取
  //    video.h（本文件不包含内核头）：SPI 117，这一路同时是单元与它的 IOMMU 的中断。
  Check(RKG_VID_IRQ_RES_IEP2 == 27u && RKG_VID_IRQ_RES_RGA3 == 26u && RKG_VID_WIN_IEP2_PHYS == 0xFDBB0000ull &&
        RKG_VID_WIN_IEP2_LEN == 0x00001000u,
        "irq resources: 27 video lines with IEP2; its window is 0xfdbb0000/1000");
  N = 0u;
  for (I = 0u; I < 27u; I++) {
    N = RkgVidIrqResCount(N, I);
  }
  Check(N == 27u && RkgVidIrqResLine(N) == RKG_VID_IRQ_LINE_IEP2,
        "irq resources: resources 1 through 27 (the current table) -> 27 entries, the twenty-seven-way line");
  Check(RkgVidIrqResLine(26u) == RKG_VID_IRQ_LINE_RGA3 && RkgVidIrqResLine(24u) == RKG_VID_IRQ_LINE_JPEGE &&
        RkgVidIrqResLine(16u) == RKG_VID_IRQ_LINE_JPEGD && RkgVidIrqResLine(12u) == RKG_VID_IRQ_LINE_VDEC1 &&
        RkgVidIrqResLine(10u) == RKG_VID_IRQ_LINE_ALL && RkgVidIrqResLine(4u) == RKG_VID_IRQ_LINE_AV1 &&
        RkgVidIrqResLine(2u) == RKG_VID_IRQ_LINE_VDEC0,
        "irq resources: 26, 24, 16, 12, 10, 4 and 2 still pick their own lines");
  Check(RkgVidIrqResLine(17u) == RKG_VID_IRQ_LINE_BAD && RkgVidIrqResLine(25u) == RKG_VID_IRQ_LINE_BAD &&
        RkgVidIrqResLine(28u) == RKG_VID_IRQ_LINE_BAD,
        "irq resources: 17, 25 and 28 are reported as a misconfigured table");
  Check(RKG_VID_IRQ_LINE_IEP2 != RKG_VID_IRQ_LINE_RGA3 && RKG_VID_IRQ_LINE_IEP2 != RKG_VID_IRQ_LINE_BAD &&
        RkgVidIrqResCount(27u, 15u) == 27u,
        "irq resources: the twenty-seven-way line is its own value; a later lower index does not shrink 27");
}

void
TestVidVencWindow (void)
{
  RKG_DISP_RES         R[32];
  RKG_DISP_WIN_RES     Win;
  RKG_VID_WIN_RES      V;
  RKG_VID_AV1_WIN_RES  A;
  RKG_VID_VENC_WIN_RES E;
  uint32_t             I;

  Section("INS-ACPI-MVID venc-window");

  // 1. 起点测试表的 14 块内存 + 14 路中断：四块都识别，基址与长度取自表；vdec0 与 AV1 的识别不把这四个基址报为未知；
  //    显示判定不变（前 7 块照旧，MemCount 是去掉第 1 块 GPU 寄存器窗口之后的 13 块）。
  VidFillFullCrs(R);
  Check(RkgVidVencCalcWinFromRes(28u, R, &E) == 1u && E.HaveCore0 == 1u && E.HaveMmu0 == 1u &&
        E.HaveCore1 == 1u && E.HaveMmu1 == 1u && E.Core0Pa == 0xFDBD0000ull && E.Core0Len == 0x6000u &&
        E.Mmu0Pa == 0xFDBDF000ull && E.Mmu0Len == 0x80u && E.Core1Pa == 0xFDBE0000ull && E.Core1Len == 0x6000u &&
        E.Mmu1Pa == 0xFDBEF000ull && E.Mmu1Len == 0x80u && E.MemCount == 14u && E.ShortIndex == 0u,
        "[test table] 14 memories: venc0, venc0 iommu, venc1 and venc1 iommu recognized with the table's values");
  Check(RkgVidCalcWinFromRes(28u, R, &V) == 1u && V.HaveWindow == 1u && V.Pa == 0xFDC38000ull &&
        V.MemCount == 14u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "the same table: vdec0 recognized, none of the four encoder bases reported as unknown");
  Check(RkgVidAv1CalcWinFromRes(28u, R, &A) == 1u && A.HaveDecoder == 1u && A.HaveMmu == 1u &&
        A.MemCount == 14u && A.ShortIndex == 0u,
        "the same table: both av1 windows still recognized, the encoder bases are not reported");
  Check(RkgDispCalcWinFromRes(28u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 13u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u,
        "[test table] the same table: display judgement unchanged, six windows from the first 7 memories");

  // 2. 编码核 0 的长度不足：只给 0x4000（小于 0x6000），不识别，报第 11 块；其余三块照常识别，vdec0 的识别把这个
  //    基址视为已知、不报未知。
  VidFill(R, 10, RKG_DISP_RES_MEMORY, 0xFDBD0000ull, 0x00004000u);
  Check(RkgVidVencCalcWinFromRes(28u, R, &E) == 1u && E.HaveCore0 == 0u && E.HaveMmu0 == 1u &&
        E.HaveCore1 == 1u && E.HaveMmu1 == 1u && E.ShortIndex == 11u && E.MemCount == 14u,
        "venc0 shorter than 0x6000 (resource 11 length 0x4000): not recognized, resource 11 reported as short");
  Check(RkgVidCalcWinFromRes(28u, R, &V) == 1u && V.BadIndex == 0u && V.ShortIndex == 0u,
        "the same table: the vdec0 scan does not report the short encoder core as unknown");

  // 3. 只有编码核 0 一块（表里没有它的 IOMMU 组）与只有 IOMMU 组一块：各认出一块，另一块不认出、不报。
  VidFillFullCrs(R);
  VidFill(R, 11, 2u, 0, 0);
  Check(RkgVidVencCalcWinFromRes(28u, R, &E) == 1u && E.HaveCore0 == 1u && E.HaveMmu0 == 0u &&
        E.HaveCore1 == 1u && E.HaveMmu1 == 1u && E.ShortIndex == 0u,
        "only the venc0 core in the table: recognized, no iommu group, nothing reported");
  VidFill(R, 10, 2u, 0, 0);
  VidFill(R, 11, RKG_DISP_RES_MEMORY, 0xFDBDF000ull, 0x00000080u);
  Check(RkgVidVencCalcWinFromRes(28u, R, &E) == 1u && E.HaveCore0 == 0u && E.HaveMmu0 == 1u &&
        E.Mmu0Pa == 0xFDBDF000ull && E.Mmu0Len == 0x80u && E.HaveCore1 == 1u && E.ShortIndex == 0u,
        "only the venc0 iommu group in the table: recognized, no core, nothing reported");

  // 4. 编码核 0 出现两次（第 15 块重复、长度不足）：取第一块，重复的第二块既不报未知也不报长度不足。
  VidFillFullCrs(R);
  VidFill(R, 28, RKG_DISP_RES_MEMORY, 0xFDBD0000ull, 0x00001000u);
  Check(RkgVidVencCalcWinFromRes(29u, R, &E) == 1u && E.HaveCore0 == 1u && E.Core0Pa == 0xFDBD0000ull &&
        E.Core0Len == 0x6000u && E.HaveMmu0 == 1u && E.MemCount == 15u && E.ShortIndex == 0u,
        "venc0 listed twice (resources 11 and 15): the first length is taken, the short duplicate is not reported");

  // 5. 旧表：并入编码之前的 8 块内存 + 6 路中断（只到 vdec0）与 10 块内存 + 8 路中断（vdec0 与 AV1），以及旧表
  //    （1 块内存）：四块都不认出、不报，行为与并入前相同。
  VidFillFullCrs(R);
  for (I = 8u; I < 14u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidVencCalcWinFromRes(14u, R, &E) == 0u && E.HaveCore0 == 0u && E.HaveMmu0 == 0u &&
        E.HaveCore1 == 0u && E.HaveMmu1 == 0u && E.MemCount == 8u && E.ShortIndex == 0u,
        "[test table before av1] 8 memories with vdec0 only: no encoder window, nothing recognized or reported");
  VidFillFullCrs(R);
  for (I = 10u; I < 18u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidVencCalcWinFromRes(18u, R, &E) == 0u && E.HaveCore0 == 0u && E.HaveMmu0 == 0u &&
        E.HaveCore1 == 0u && E.HaveMmu1 == 0u && E.MemCount == 10u && E.ShortIndex == 0u,
        "[test table before encoders] 10 memories with vdec0 and av1: no encoder window, nothing reported");
  VidFill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  for (I = 1u; I < 5u; I++) {
    VidFill(R, I, 2u, 0, 0);
  }
  Check(RkgVidVencCalcWinFromRes(5u, R, &E) == 0u && E.HaveCore0 == 0u && E.HaveMmu0 == 0u &&
        E.MemCount == 1u && E.ShortIndex == 0u,
        "older table (1 memory + 4 interrupts): no encoder window, nothing reported");

  // 6. 空表与空数组：不识别，不越界读。
  Check(RkgVidVencCalcWinFromRes(0u, R, &E) == 0u && E.HaveCore0 == 0u && E.MemCount == 0u &&
        E.ShortIndex == 0u,
        "empty resource list: nothing recognized, no read past the array");
  Check(RkgVidVencCalcWinFromRes(4u, NULL, &E) == 0u && E.HaveCore0 == 0u && E.HaveMmu0 == 0u,
        "NULL resource array: nothing recognized, no read");
}

// =====================================================================================================================
// VID-PLAT-PWR snap（电源域与时钟）：PMU 与 CRU 快照的解码与"能否上电""能否访问"两项判定（header-only video_calc.h，
//   video_hw.c 的 RkgVidUnitSnapRead 读同一份结构）。输入按 docs\video\platform\power-clock\testing.md 的表输入开发板
//   实测读数，另加全开、全关两组设想值：
//   - Windows 冷启动的 PMU（platform.md"Windows 冷启动时"）：0x10C=0、0x118/0x120=0xFFF、0x14C/0x180=0xFFF9、
//     0x290=0xFFFF8001；0x1A0、0x1F0、0x1F8 还没取到读数，先按 Linux 空闲时的一组占位，判定不用这三个寄存器。
//     CRU 配 Linux 空闲时的一组（testing.md 输入表第 1 行的配法）。
//   - Linux 空闲时的 PMU 与 CRU（platform.md"Linux 空闲时"）：PD_VCODEC 也断电。
//   - Windows 运行中的 rphys 读数（platform.md"Windows 运行中"）：
//     vdec0 的门控都未关闭（GATE_CON(40)～(45) 都是 0），aclk_jpeg_decoder_root 的源是 SPLL。
//   结构固定 23 个寄存器：9 个 PMU + 5 个选源 + 3 个门控 + 2 个复位 + 4 个 GPLL，字段顺序 = 诊断出参的平铺顺序。
// =====================================================================================================================

// 一组输入的 23 个读数，按 RKG_VID_SNAP 的字段顺序；VidSnapSet 搬进快照
static void
VidSnapSet (RKG_VID_SNAP *S, const VID_SNAP_IN *In)
{
  memset(S, 0, sizeof(*S));
  S->Valid = 1u;
  S->Req = In->Req;
  S->Ack = In->Ack;
  S->Idle = In->Idle;
  S->Pwr = In->Pwr;
  S->Status = In->Status;
  S->MemPwr = In->MemPwr;
  S->Chain = In->Chain;
  S->MemStatus = In->MemStatus;
  S->Repair = In->Repair;
  S->Sel89 = In->Sel89;
  S->Sel90 = In->Sel90;
  S->Sel91 = In->Sel91;
  S->Sel98 = In->Sel98;
  S->Sel99 = In->Sel99;
  S->Gate40 = In->Gate40;
  S->Gate44 = In->Gate44;
  S->Gate45 = In->Gate45;
  S->Rst40 = In->Rst40;
  S->Rst44 = In->Rst44;
  S->GpllCon0 = In->GpllCon0;
  S->GpllCon1 = In->GpllCon1;
  S->GpllCon2 = In->GpllCon2;
  S->ModeCon0 = In->ModeCon0;
}

const VID_SNAP_IN VidSnapColdPmuLxCru = {
  /* Windows 冷启动的 PMU（0x1A0/0x1F0/0x1F8 按 Linux 空闲时占位）+ Linux 空闲时的 CRU */
  0x00000000u, 0x00000FFFu, 0x00000FFFu, 0x0000FFF9u, 0x0000FFF9u, 0x00000000u, 0xBE0000F1u, 0x41FFFF0Eu, 0xFFFF8001u,
  0x00000300u, 0x00001801u, 0x00000001u, 0x00000021u, 0x00000101u,
  0x000003FFu, 0x0000FFAAu, 0x00001FFFu, 0x00000000u, 0x00000000u,
  0x000000C6u, 0x00000042u, 0xFFFF0000u, 0x00000544u,
};

static const VID_SNAP_IN VidSnapLinuxIdle = {
  /* Linux 空闲时（PMU 与 CRU 同一组；PD_VCODEC 也断电） */
  0x000013FFu, 0x00081FFFu, 0x00081FFFu, 0x0000FFFFu, 0x0441FFFFu, 0x00000000u, 0xBE0000F1u, 0x41FFFF0Eu, 0xFEDF0001u,
  0x00000300u, 0x00001801u, 0x00000001u, 0x00000021u, 0x00000101u,
  0x000003FFu, 0x0000FFAAu, 0x00001FFFu, 0x00000000u, 0x00000000u,
  0x000000C6u, 0x00000042u, 0xFFFF0000u, 0x00000544u,
};

const VID_SNAP_IN VidSnapWinRunning = {
  /* Windows 运行中（rphys）：门控都未关闭，aclk_jpeg_decoder_root 的源是 SPLL */
  0x00000000u, 0x00000FFEu, 0x00000FFEu, 0x0000FFF8u, 0x0000FFF8u, 0x00000000u, 0xFF0007FFu, 0x00FFF800u, 0xFFFF8003u,
  0x00008100u, 0x00001801u, 0x00000001u, 0x00000021u, 0x00000160u,
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
  0x000000C6u, 0x00000042u, 0xFFFF0000u, 0x00000544u,
};

static const VID_SNAP_IN VidSnapAllOn = {
  /* 全开（设想值）：九个域都上电、门控全开、复位撤销、总线不空闲；GPLL 与 Linux 空闲时相同 */
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00009FE3u,
  0x00000300u, 0x00001801u, 0x00000001u, 0x00000021u, 0x00000101u,
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
  0x000000C6u, 0x00000042u, 0xFFFF0000u, 0x00000544u,
};

static const VID_SNAP_IN VidSnapAllOff = {
  /* 全关（设想值）：PD_VCODEC 也断电（0x14C bit2～12 为 1）、门控全关、七根复位线保持 */
  0x000013FFu, 0x00081FFFu, 0x00081FFFu, 0x00001FFCu, 0x00001FFCu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000003u,
  0x00000300u, 0x00001801u, 0x00000001u, 0x00000021u, 0x00000101u,
  0x000003FFu, 0x0000FFAAu, 0x00001FFFu, 0x000003F8u, 0x00000070u,
  0x000000C6u, 0x00000042u, 0xFFFF0000u, 0x00000544u,
};

// Linux 空闲时（与冷启动共用）CRU 的十个时钟期望值：{源, 分频, kHz, 门控}；门控 0 = 关闭、1 = 打开
static const RKG_VID_CLK VidLxClk[RKG_VID_CLK_COUNT] = {
  /* hclk_rkvdec0_root      */ { "hclk_rkvdec0_root",       RKG_VID_CLKSRC_200M,  1u,  198000u, 0u },
  /* aclk_rkvdec0_root      */ { "aclk_rkvdec0_root",       RKG_VID_CLKSRC_AUPLL, 1u,  786000u, 0u },
  /* aclk_rkvdec_ccu        */ { "aclk_rkvdec_ccu",         RKG_VID_CLKSRC_GPLL,  2u,  594000u, 0u },
  /* clk_rkvdec0_ca         */ { "clk_rkvdec0_ca",          RKG_VID_CLKSRC_GPLL,  2u,  594000u, 0u },
  /* clk_rkvdec0_hevc_ca    */ { "clk_rkvdec0_hevc_ca",     RKG_VID_CLKSRC_1000M, 1u, 1000000u, 0u },
  /* clk_rkvdec0_core       */ { "clk_rkvdec0_core",        RKG_VID_CLKSRC_GPLL,  2u,  594000u, 0u },
  /* aclk_vdpu_root         */ { "aclk_vdpu_root",          RKG_VID_CLKSRC_CPLL,  2u,  750000u, 1u },
  /* aclk_vdpu_low_root     */ { "aclk_vdpu_low_root",      RKG_VID_CLKSRC_400M,  1u,  396000u, 0u },
  /* hclk_vdpu_root         */ { "hclk_vdpu_root",          RKG_VID_CLKSRC_200M,  1u,  198000u, 1u },
  /* aclk_jpeg_decoder_root */ { "aclk_jpeg_decoder_root",  RKG_VID_CLKSRC_GPLL,  2u,  594000u, 0u },
};

// 解码九个域的状态与十门的开关，与期望逐项比对；返回不一致的条数
static int
VidCheckPdAndGates (const RKG_VID_SNAP *S, const uint32_t *Pd, const uint32_t *GateOn)
{
  uint32_t I;
  int Bad = 0;

  for (I = 0u; I < RKG_VID_PD_COUNT; I++) {
    if (RkgVidPdState(S, I) != Pd[I]) {
      Bad++;
    }
  }
  for (I = 0u; I < RKG_VID_GATE_COUNT; I++) {
    if (RkgVidGateOn(S, I) != GateOn[I]) {
      Bad++;
    }
  }
  return Bad;
}

// 按域序号填九个域的期望状态（Windows 冷启动与 Windows 运行中共用：除 PD_VCODEC、PD_RGA31 外都断电）
static void
VidPdExpect (uint32_t *Pd)
{
  Pd[RKG_VID_PD_VCODEC] = RKG_VID_PD_ON;
  Pd[RKG_VID_PD_VENC0] = RKG_VID_PD_OFF;
  Pd[RKG_VID_PD_VENC1] = RKG_VID_PD_OFF;
  Pd[RKG_VID_PD_RKVDEC0] = RKG_VID_PD_OFF;
  Pd[RKG_VID_PD_RKVDEC1] = RKG_VID_PD_OFF;
  Pd[RKG_VID_PD_VDPU] = RKG_VID_PD_OFF;
  Pd[RKG_VID_PD_RGA30] = RKG_VID_PD_OFF;
  Pd[RKG_VID_PD_AV1] = RKG_VID_PD_OFF;
  Pd[RKG_VID_PD_RGA31] = RKG_VID_PD_ON;              // 0x290 bit15 = 1：固件把它留在上电状态
}

void
TestVidPower (void)
{
  const VID_SNAP_IN *In;
  RKG_VID_SNAP S;
  RKG_VID_GPLL G;
  RKG_VID_CHK Chk;
  RKG_VID_CHK ChkLast;
  RKG_VID_CLK Clk[RKG_VID_CLK_COUNT];
  uint32_t Pd[RKG_VID_PD_COUNT];
  uint32_t GateOn[RKG_VID_GATE_COUNT];
  uint32_t I;
  int Bad;

  Section("VID-PLAT-PWR snap");

  // 0. 结构：23 个寄存器 + Valid，字段顺序就是诊断出参 Snap[3][23] 的平铺顺序（后续批次按它拷出参）。
  Check(sizeof(RKG_VID_SNAP) == 96u && offsetof(RKG_VID_SNAP, Req) == 4u && offsetof(RKG_VID_SNAP, Sel89) == 40u &&
        offsetof(RKG_VID_SNAP, Gate40) == 60u && offsetof(RKG_VID_SNAP, Rst40) == 72u &&
        offsetof(RKG_VID_SNAP, GpllCon0) == 80u && offsetof(RKG_VID_SNAP, ModeCon0) == 92u,
        "snapshot struct: Valid + 23 registers in the fixed order (pmu 9, sel 5, gate 3, rst 2, gpll 4)");

  // 1. [board] Windows 冷启动的 PMU + Linux 空闲时的 CRU：PD_VCODEC 与 PD_RGA31 上电、其余域断电；门控全关；
  //    GPLL 1188 MHz；"能否上电"通过；"能否访问"不通过（两个域还没上电）。
  VidSnapSet(&S, &VidSnapColdPmuLxCru);
  VidPdExpect(Pd);
  for (I = 0u; I < RKG_VID_GATE_COUNT; I++) {
    GateOn[I] = 0u;                                  // GATE_CON(40) = 0x3FF：十个门控都关闭
  }
  Bad = VidCheckPdAndGates(&S, Pd, GateOn);
  Check(Bad == 0, "[board] windows-cold PMU + linux-idle CRU: all nine domain states and ten gates decode as expected (%d mismatches)", Bad);
  RkgVidGpll(&S, &G);
  Check(G.Khz == 1188000u && G.Mode == 1u && G.Ok == 1u,
        "GPLL 0xc6/0x42/0xffff0000 mode 0x544: 1188 MHz in PLL mode, check ok");
  Check(RkgVidCanPowerOn(&S, &Chk) == 1u,
        "power-on check passes: PD_VCODEC on, the five domains off, GPLL 1188 MHz");
  Check(RkgVidCanAccess(&S, &Chk) == 0u && Chk.Item == 1u && Chk.Space == RKG_VID_SP_PMU &&
        Chk.Off == 0x290u && Chk.Val == 0xFFFF8001u,
        "access check fails at item 1: repair 0x290=0xffff8001 has PD_VDPU/PD_RKVDEC0 off (bits 9, 7)");

  // 2. [board] 同一组 CRU 的十个时钟：固定源 198/786/1000/396，GPLL 分频 594，CPLL 分频 750；GATE_CON(40)
  //    全关、GATE_CON(44)=0xFFAA 的 bit1、3 关闭（其余打开）。
  RkgVidGpll(&S, &G);
  RkgVidClks(&S, &G, Clk);
  for (I = 0u; I < RKG_VID_CLK_COUNT; I++) {
    Check(Clk[I].Src == VidLxClk[I].Src && Clk[I].Div == VidLxClk[I].Div && Clk[I].Khz == VidLxClk[I].Khz &&
          Clk[I].GateOn == VidLxClk[I].GateOn,
          "clock %u %s: src %u div %u %u kHz gate %u (linux-idle CRU)",
          I, VidLxClk[I].Name, VidLxClk[I].Src, VidLxClk[I].Div, VidLxClk[I].Khz, VidLxClk[I].GateOn);
  }

  // 3. [board] 空闲与内存状态（仍是冷启动 PMU + Linux CRU 一组）：0x10C 没有空闲请求、0x118 的应答位为 1、
  //    0x1F8 的 bit16/18 为 1（内存断电）；PD_VCODEC 没有握手与内存位。
  Check(RkgVidPdIdleReq(&S, RKG_VID_PD_VDPU) == 0u && RkgVidPdIdleAck(&S, RKG_VID_PD_VDPU) == 1u &&
        RkgVidPdIdleAck(&S, RKG_VID_PD_VENC0) == 1u && RkgVidPdMemOn(&S, RKG_VID_PD_VDPU) == 0u &&
        RkgVidPdMemOn(&S, RKG_VID_PD_RKVDEC0) == 0u,
        "idle and memory states: no idle request, ack set, memory off for PD_VDPU/PD_RKVDEC0");
  Check(RkgVidPdIdleReq(&S, RKG_VID_PD_VCODEC) == 0xFFFFFFFFu && RkgVidPdMemOn(&S, RKG_VID_PD_VCODEC) == 0xFFFFFFFFu,
        "PD_VCODEC has no idle handshake and no memory bit");

  // 4. [board] Linux 空闲时：PD_VCODEC 与 PD_RGA31 也断电；"能否上电"在项 2 拒绝（0x14C = 0xFFFF），
  //    "能否访问"在项 1 拒绝（0x290 = 0xFEDF0001）。
  VidSnapSet(&S, &VidSnapLinuxIdle);
  Check(RkgVidPdState(&S, RKG_VID_PD_VCODEC) == RKG_VID_PD_OFF &&
        RkgVidPdState(&S, RKG_VID_PD_RGA31) == RKG_VID_PD_OFF,
        "linux idle: PD_VCODEC and PD_RGA31 both off");
  Check(RkgVidCanPowerOn(&S, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_PMU &&
        Chk.Off == 0x14Cu && Chk.Val == 0x0000FFFFu,
        "power-on check refused at item 2: PD_VCODEC is off, 0x14c=0xffff");
  Check(RkgVidCanAccess(&S, &Chk) == 0u && Chk.Item == 1u && Chk.Val == 0xFEDF0001u,
        "access check still fails at item 1: repair 0x290=0xfedf0001");

  // 5. [board] Windows 运行中（rphys）：门控都未关闭（十门全开），域状态与冷启动相同；jpeg 根时钟的源是
  //    SPLL（频率未确认，解码为 0）；"能否上电"通过，"能否访问"在项 1 拒绝。
  VidSnapSet(&S, &VidSnapWinRunning);
  VidPdExpect(Pd);
  for (I = 0u; I < RKG_VID_GATE_COUNT; I++) {
    GateOn[I] = 1u;                                  // GATE_CON(40) = 0：Windows 下都未关闭
  }
  Bad = VidCheckPdAndGates(&S, Pd, GateOn);
  Check(Bad == 0, "[board] windows-running rphys: ten gates all open, domain states unchanged (%d mismatches)", Bad);
  RkgVidGpll(&S, &G);
  RkgVidClks(&S, &G, Clk);
  Check(Clk[0].Khz == 198000u && Clk[1].Khz == 786000u && Clk[2].Khz == 786000u && Clk[6].Khz == 750000u &&
        Clk[9].Src == RKG_VID_CLKSRC_SPLL && Clk[9].Khz == 0u,
        "windows-running clocks: 198/786/786/750 kHz, jpeg root on SPLL decodes to 0 (unknown)");
  Check(RkgVidCanPowerOn(&S, &Chk) == 1u,
        "power-on check passes on the windows-running start state (gates open)");
  Check(RkgVidCanAccess(&S, &Chk) == 0u && Chk.Item == 1u && Chk.Val == 0xFFFF8003u,
        "access check fails at item 1: the two domains are still off");

  // 6. 全开（设想值）：九个域都上电。"能否上电"在项 3 拒绝（PD_VDPU 未断电，0x14C 的读数）；
  //    "能否访问"全部通过（域上电、总线不空闲、门控全开、复位撤销）；内存与应答位全 0。
  VidSnapSet(&S, &VidSnapAllOn);
  Check(RkgVidCanPowerOn(&S, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_PMU &&
        Chk.Off == 0x14Cu && Chk.Val == 0x00000000u,
        "all-on: power-on check refused at item 3 (PD_VDPU not off), 0x14c=0");
  Check(RkgVidCanAccess(&S, &Chk) == 1u,
        "all-on: access check passes (domains on, buses out of idle, gates open, resets released)");
  Check(RkgVidPdMemOn(&S, RKG_VID_PD_VDPU) == 1u && RkgVidPdIdleAck(&S, RKG_VID_PD_VDPU) == 0u &&
        RkgVidGateOn(&S, 0u) == 1u && RkgVidRstHeld(&S, 0u) == 0u,
        "all-on: memory on, no ack, gates open, no reset held");

  // 7. 全关（设想值）：PD_VCODEC 也断电、门控全关、七根复位线保持。"能否上电"在项 2 拒绝、"能否访问"在
  //    项 1 拒绝；十门全关、七根复位线全保持。
  VidSnapSet(&S, &VidSnapAllOff);
  Check(RkgVidCanPowerOn(&S, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x14Cu && Chk.Val == 0x00001FFCu,
        "all-off: power-on check refused at item 2 (PD_VCODEC off), 0x14c=0x1ffc");
  Check(RkgVidCanAccess(&S, &Chk) == 0u && Chk.Item == 1u && Chk.Val == 0x00000003u,
        "all-off: access check refused at item 1");
  Check(RkgVidPdState(&S, RKG_VID_PD_VCODEC) == RKG_VID_PD_OFF &&
        RkgVidGateOn(&S, 0u) == 0u && RkgVidGateOn(&S, 9u) == 0u &&
        RkgVidRstHeld(&S, 0u) == 1u && RkgVidRstHeld(&S, 6u) == 1u,
        "all-off: PD_VCODEC off, ten gates closed, first and last reset lines held");

  // 8. "能否上电"逐项：从冷启动组出发，每次只破坏一项，核对项号、寄存器与读数；靠后的项保持完好。
  In = &VidSnapColdPmuLxCru;
  VidSnapSet(&S, In);
  S.Valid = 0u;
  Check(RkgVidCanPowerOn(&S, &Chk) == 0u && Chk.Item == 1u && Chk.Off == 0u && Chk.Val == 0u,
        "item 1: invalid snapshot is refused first");
  VidSnapSet(&S, In);
  S.Status = 0x0000FFFDu;                            // 0x180 bit2 = 1：PD_VCODEC 的状态位说断电
  Check(RkgVidCanPowerOn(&S, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x180u && Chk.Val == 0x0000FFFDu,
        "item 2: PD_VCODEC refused via 0x180 bit2 (status), 0x180=0xfffd");
  VidSnapSet(&S, In);
  S.Pwr = 0x0000FBF9u;                               // bit10 清零而 repair bit9 仍为 0：PD_VDPU 过渡中，拒绝
  Check(RkgVidCanPowerOn(&S, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x14Cu && Chk.Val == 0x0000FBF9u,
        "item 3: PD_VDPU transitioning via 0x14c bit10, 0x14c=0xfbf9");
  VidSnapSet(&S, In);
  S.Pwr = 0x0000FEF9u;                               // bit8 清零：PD_RKVDEC0 本身未断电，拒绝
  Check(RkgVidCanPowerOn(&S, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x14Cu && Chk.Val == 0x0000FEF9u,
        "item 3: PD_RKVDEC0 not off via 0x14c bit8, 0x14c=0xfef9");
  VidSnapSet(&S, In);
  S.Repair = 0xFFFF8081u;                            // bit7 置 1：pwr 位完好，PD_RKVDEC0 的 repair 位说已上电
  Check(RkgVidCanPowerOn(&S, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x290u && Chk.Val == 0xFFFF8081u,
        "item 3: PD_RKVDEC0 refused via repair 0x290 bit7, 0x290=0xffff8081");
  // 开发板实测（VID-ENG-JOB:next-done 的 vaux-klog.txt）：RGA0 与 IEP2 先上电后 vdec0 上电，只有 0x14C = 0x0000f3f8
  //   是开发板实测读数（PD_VDPU bit10 与 PD_RGA30 bit11 为 0、PD_RKVDEC0 bit8 为 1），下面 Repair / Idle / Gate44
  //   是由该域状态推出的构造值（共享父域已上电且撤出空闲、两个根时钟打开）。
  //   旧的五域判定在这里拒绝；改为只核本链要切换的域、已上电的共享父域按已满足处理后应当放行；
  //   而 VdpuHeld == 0 的首用判定（RkgVidVdec0CanPowerOn(..., 0) / RkgVidVdpuCanPowerOn）仍拒绝已上电的 PD_VDPU。
  VidSnapSet(&S, &VidSnapWinRunning);
  S.Pwr = 0x0000F3F8u;                               // 开发板实测：0xFFF8 清掉 bit10（PD_VDPU）与 bit11（PD_RGA30）
  S.Repair = 0xFFFF8603u;                            // 构造值：bit9（PD_VDPU）与 bit10（PD_RGA30）置 1，bit7（PD_RKVDEC0）为 0
  S.Idle = 0x00000EFEu;                              // 构造值：bit8（PD_VDPU）撤出空闲为 0
  S.Gate44 = 0x0000FC88u;                            // 构造值：bit0、bit2（VDPU 根时钟）与低速段 bit1、5 打开（为 0）
  Check(RkgVidCanPowerOn(&S, &Chk) == 1u && RkgVidVdec0CanPowerOn(&S, 1u, &Chk) == 1u,
        "[board] RGA0+IEP2 already powered (pmu 0x14c=0x0000f3f8): vdec0 power-on check passes with PD_VDPU satisfied");
  Check(RkgVidVdec0CanPowerOn(&S, 0u, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x14Cu && Chk.Val == 0x0000F3F8u,
        "[board] VdpuHeld=0 still refuses PD_VDPU already on (0x14c=0x0000f3f8) so full table never double-powers it");
  Check(RkgVidVdpuCanPowerOn(&S, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x14Cu && Chk.Val == 0x0000F3F8u,
        "[board] RkgVidVdpuCanPowerOn refuses PD_VDPU already on when VdpuRefs is 0 (0x14c=0x0000f3f8)");
  S.Idle = 0x00000FFEu;                              // PD_VDPU 仍在总线空闲：共享父域未就绪，拒绝
  Check(RkgVidVdec0CanPowerOn(&S, 1u, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x120u && Chk.Val == 0x00000FFEu,
        "item 3: VdpuHeld=1 refuses PD_VDPU still idle (0x120=0x0ffe)");
  S.Idle = 0x00000EFEu;
  S.Gate44 = 0x0000FC89u;                            // GATE_CON(44) bit0 关闭：VDPU 根时钟未开，拒绝
  Check(RkgVidVdec0CanPowerOn(&S, 1u, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x8B0u && Chk.Val == 0x0000FC89u,
        "item 3: VdpuHeld=1 refuses closed VDPU root clock (gate44=0xfc89)");
  // 同级域（PD_AV1 / PD_RKVDEC1 / PD_RGA30）不在检查之列：公共段首用判定只核 PD_VDPU 断电
  VidSnapSet(&S, In);
  S.Pwr = 0x0000EFF9u;                               // bit12 清零（PD_AV1），PD_VDPU 与 PD_RKVDEC0 仍断电
  Check(RkgVidCanPowerOn(&S, &Chk) == 1u && RkgVidVdpuCanPowerOn(&S, &Chk) == 1u,
        "item 3: sibling domain PD_AV1 does not block vdec0 or common-segment check");
  VidSnapSet(&S, In);
  S.ModeCon0 = 0x00000540u;                          // [3:2] = 0：GPLL 在晶振模式
  Check(RkgVidCanPowerOn(&S, &Chk) == 0u && Chk.Item == 4u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x280u && Chk.Val == 0x00000540u,
        "item 4: GPLL not in PLL mode, mode_con0 0x280=0x540");
  VidSnapSet(&S, In);
  S.GpllCon2 = 0xFFFF0001u;                          // k = 1：有小数部分
  Check(RkgVidCanPowerOn(&S, &Chk) == 0u && Chk.Item == 4u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x1C8u && Chk.Val == 0xFFFF0001u,
        "item 4: GPLL has a fractional part, gpll_con2 0x1c8=0xffff0001");
  VidSnapSet(&S, In);
  S.GpllCon0 = 0x000000C5u;                          // m = 197：算出 1182 MHz，不是 1188
  Check(RkgVidCanPowerOn(&S, &Chk) == 0u && Chk.Item == 4u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x1C0u && Chk.Val == 0x000000C5u,
        "item 4: GPLL computes to 1182 MHz (m=197), gpll_con0 0x1c0=0xc5");

  // 9. "能否访问"逐项：从全开组出发（它通过全部五项），每次只破坏一项。
  In = &VidSnapAllOn;
  VidSnapSet(&S, In);
  S.Repair = 0x00009DE3u;                            // bit9 清零：PD_VDPU 没上电
  Check(RkgVidCanAccess(&S, &Chk) == 0u && Chk.Item == 1u && Chk.Off == 0x290u && Chk.Val == 0x00009DE3u,
        "access item 1: PD_VDPU off, 0x290=0x9de3");
  VidSnapSet(&S, In);
  S.Repair = 0x00009DE3u;
  S.Gate40 = 0x00000008u;                            // 项 1 与项 3 同时坏：报第一项
  Check(RkgVidCanAccess(&S, &Chk) == 0u && Chk.Item == 1u,
        "access: item 1 is reported even when item 3 also fails");
  VidSnapSet(&S, In);
  S.Idle = 0x00000100u;                              // bit8 = 1：PD_VDPU 的总线还在空闲
  Check(RkgVidCanAccess(&S, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x120u && Chk.Val == 0x00000100u,
        "access item 2: bus still idle, 0x120=0x100");
  VidSnapSet(&S, In);
  S.Gate40 = 0x00000008u;                            // bit3 = 1：clk_rkvdec0_ca 的门控关着
  Check(RkgVidCanAccess(&S, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x8A0u && Chk.Val == 0x00000008u,
        "access item 3: gate40 0x8a0=0x8 (a vdec0 gate closed)");
  VidSnapSet(&S, In);
  S.Gate40 = 0x00000004u;                            // bit2 = 1：CCU 的门控不在检查内，不算不合格
  Check(RkgVidCanAccess(&S, &Chk) == 1u,
        "access item 3: the CCU gate (bit2) is allowed to stay closed");
  VidSnapSet(&S, In);
  S.Gate44 = 0x00000001u;                            // bit0 = 1：aclk_vdpu_root 关着
  Check(RkgVidCanAccess(&S, &Chk) == 0u && Chk.Item == 4u && Chk.Off == 0x8B0u && Chk.Val == 0x00000001u,
        "access item 4: gate44 0x8b0=0x1 (aclk_vdpu_root closed)");
  VidSnapSet(&S, In);
  S.Rst40 = 0x00000008u;                             // bit3 = 1：H_RKVDEC0 的复位线拉着
  Check(RkgVidCanAccess(&S, &Chk) == 0u && Chk.Item == 5u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0xAA0u && Chk.Val == 0x00000008u,
        "access item 5: rst40 0xaa0=0x8 (H_RKVDEC0 held in reset)");
  VidSnapSet(&S, In);
  S.Rst44 = 0x00000010u;                             // bit4 = 1：A_VDPU_BIU 的复位线拉着
  Check(RkgVidCanAccess(&S, &Chk) == 0u && Chk.Item == 5u && Chk.Off == 0xAB0u && Chk.Val == 0x00000010u,
        "access item 5: rst44 0xab0=0x10 (A_VDPU_BIU held in reset)");

  // 10. 拒绝原因行只记第一次的判定（RkgVidChkLogAgain，video_hw.c 写拒绝行前用它决定写行还是只计数）：
  //     第一次拒绝写行；同一原因（项、寄存器组、偏移与读数都不变）第二次只计数不写行；项或读数变化后
  //     重写一行。各原因都取自上面板读数组的真实判定输出。
  VidSnapSet(&S, &VidSnapLinuxIdle);
  RkgVidCanPowerOn(&S, &Chk);                        // 板读数的真实拒绝：项 2，pmu 0x14C = 0xFFFF
  ChkLast = Chk;
  Check(RkgVidChkLogAgain(&ChkLast, 1u, &Chk) == 1u,
        "refusal log: first refusal writes the reason line (item 2, 0x14c=0xffff)");
  Check(RkgVidChkLogAgain(&ChkLast, 2u, &Chk) == 0u,
        "refusal log: same reason on the 2nd refusal counts only, no line");
  VidSnapSet(&S, &VidSnapAllOn);
  RkgVidCanPowerOn(&S, &Chk);                        // 原因变化：项 2 -> 项 3（pmu 0x14C = 0）
  Check(RkgVidChkLogAgain(&ChkLast, 3u, &Chk) == 1u,
        "refusal log: changed item (2 -> 3, 0x14c=0) rewrites the reason line");
  ChkLast = Chk;
  VidSnapSet(&S, &VidSnapColdPmuLxCru);
  S.ModeCon0 = 0x00000540u;                          // 原因再变化：换寄存器组，项 4，cru 0x280 = 0x540
  RkgVidCanPowerOn(&S, &Chk);
  Check(RkgVidChkLogAgain(&ChkLast, 4u, &Chk) == 1u,
        "refusal log: changed register group (item 4, cru 0x280=0x540) rewrites the reason line");
}

// =====================================================================================================================
// VID-PLAT-PWR seq（电源域与时钟）：上电与下电的步骤表、执行器与回退（header-only video_calc.h 与 video_seq_calc.h，video_hw.c 的
//   RkgVidUnitPowerOn / RkgVidUnitPowerOff 经 MMIO 回调跑同一份表与执行器）。模拟寄存器按 PMU 与 CRU 的写协议应答：
//   写 0x14C 写使能内的位 0 = 上电（repair、chain 位置 1）、1 = 断电（清 0）；写 0x1A0 的数据位镜像到 0x1F8
//   （内存位号 = pwr 位号 + 8，platform.md 的表）；写 0x10C 的数据位 1 = 请求空闲（0x118、0x120 同号位置 1）、
//   0 = 撤销（清 0）；CRU 只存低 16 位（高 16 位是写使能）。故障注入两种：第 N 笔写末位翻转（读回核对失败）、
//   冻结一个寄存器的读数（轮询超时）。起始状态用 TestVidPower 同一组板读数（testing.md 的表）。
//   覆盖：上电成功（内存复位走到与不走到各一例）、下电成功、上电 18 笔与下电 10 笔写的偏移/写值/写使能逐笔核对、
//   上电 12 个与下电 6 个轮询点的超时各一例并核对回退写序列、读回核对失败与三种回退范围、回退失败记为"失效"。
// =====================================================================================================================

void
VidSimInit (VID_SIM *S, const VID_SNAP_IN *In)
{
  memset(S, 0, sizeof(*S));
  S->Pmu[RKG_VID_PMU_REQ / 4u] = In->Req;
  S->Pmu[RKG_VID_PMU_ACK / 4u] = In->Ack;
  S->Pmu[RKG_VID_PMU_IDLE / 4u] = In->Idle;
  S->Pmu[RKG_VID_PMU_PWR / 4u] = In->Pwr;
  S->Pmu[RKG_VID_PMU_STATUS / 4u] = In->Status;
  S->Pmu[RKG_VID_PMU_MEMPWR / 4u] = In->MemPwr;
  S->Pmu[RKG_VID_PMU_CHAIN / 4u] = In->Chain;
  S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u] = In->MemStatus;
  S->Pmu[RKG_VID_PMU_REPAIR / 4u] = In->Repair;
  S->Cru[RKG_VID_CRU_SEL89 / 4u] = In->Sel89;
  S->Cru[RKG_VID_CRU_SEL90 / 4u] = In->Sel90;
  S->Cru[RKG_VID_CRU_SEL91 / 4u] = In->Sel91;
  S->Cru[RKG_VID_CRU_SEL98 / 4u] = In->Sel98;
  S->Cru[RKG_VID_CRU_SEL99 / 4u] = In->Sel99;
  S->Cru[RKG_VID_CRU_GATE40 / 4u] = In->Gate40;
  S->Cru[RKG_VID_CRU_GATE44 / 4u] = In->Gate44;
  S->Cru[RKG_VID_CRU_GATE45 / 4u] = In->Gate45;
  S->Cru[RKG_VID_CRU_RST40 / 4u] = In->Rst40;
  S->Cru[RKG_VID_CRU_RST44 / 4u] = In->Rst44;
}

// 执行器的四个回调（video_hw.c 的 vidSeqRd/vidSeqWr/vidSeqDelayUs/vidSeqBeforeWr 的模拟版）
uint32_t
VidSimRd (void *Ctx, uint32_t Space, uint32_t Off)
{
  VID_SIM *S = (VID_SIM *)Ctx;

  if (S->FrLeft != 0u && S->FrSpace == Space && S->FrOff == Off) {
    if (S->FrSkip != 0u) {
      S->FrSkip--;                       // 冻结还没开始：这一读按真值返回
    } else {
      S->FrLeft--;
      return S->FrVal;
    }
  }
  if (Space == RKG_VID_SP_PMU) {
    return S->Pmu[Off / 4u];
  }
  if (Space == RKG_VID_SP_AV1DEC) {
    return S->Av1[Off / 4u];
  }
  if (Space == RKG_VID_SP_VSI) {
    return S->Vsi[Off / 4u];
  }
  if (Space == RKG_VID_SP_VENC) {
    return (Off / 4u < (uint32_t)(sizeof(S->Vec) / sizeof(S->Vec[0]))) ? S->Vec[Off / 4u] : 0xFFFFFFFFu;
  }
  if (Space == RKG_VID_SP_VENC_MMU) {
    return (Off / 4u < (uint32_t)(sizeof(S->VecMmu) / sizeof(S->VecMmu[0]))) ? S->VecMmu[Off / 4u] : 0xFFFFFFFFu;
  }
  if (Space == RKG_VID_SP_VDEC1) {
    return S->Vd1[Off / 4u];
  }
  if (Space == RKG_VID_SP_VDPU121) {
    return S->V121[Off / 4u];
  }
  if (Space == RKG_VID_SP_JPEGD) {
    return S->Jpg[Off / 4u];
  }
  if (Space >= RKG_VID_SP_JPEGE0 && Space <= RKG_VID_SP_JPEGE3) {
    return S->Jpe[Space - RKG_VID_SP_JPEGE0][Off / 4u];
  }
  if (Space == RKG_VID_SP_RGA3_0 || Space == RKG_VID_SP_RGA3_1) {
    uint32_t W = Space - RKG_VID_SP_RGA3_0;

    return (Off / 4u < (uint32_t)(sizeof(S->Rga3[0]) / sizeof(S->Rga3[0][0]))) ? S->Rga3[W][Off / 4u] : 0xFFFFFFFFu;
  }
  if (Space == RKG_VID_SP_IEP2) {
    S->IepReads++;
    return S->Iep[Off / 4u];
  }
  return (Space == RKG_VID_SP_CRU) ? S->Cru[Off / 4u] : S->Vd[Off / 4u];
}

// vdec0 窗口的写模型（IOMMU 的步骤表与复位表用）：寄存器直存；写 COMMAND 按命令码改同一组 STATUS 的位，取值为
//   design.md 各表的"判定"列。组内偏移 = 窗口偏移 & 0x3F（组 0 是 0x700～0x73F、组 1 是 0x740～0x77F）。
//   写 function 段的 0x2C 带 bit20 时硬件开始软复位，复位完成后 0x380 的 bit9（软复位就绪）置 1。
//   DTE_ADDR（组 0 的 0x700、组 1 的 0x740）按开发板实测行为仅保存写入值的 [31:4]，低 4 位读回为 0；其余寄存器
//   不受这条影响
// IOMMU 组的命令模型（vdec0 与编码核的组窗口共用）：写 COMMAND 按命令码改同一组 STATUS 的位，取值为 design.md
//   各表的"判定"列。组内偏移 = 窗口偏移 & 0x3F；Words 是 Regs 数组的字数，越界时不写
void
VidSimMmuCmd (uint32_t *Regs, uint32_t Words, uint32_t Off, uint32_t Val)
{
  uint32_t St = (Off & ~0x3Fu) + RKG_VID_MMU_STATUS;

  if ((Off & 0x3Fu) != RKG_VID_MMU_COMMAND || St / 4u >= Words) {
    return;
  }
  switch (Val) {
  case RKG_VID_MMU_CMD_ON:         Regs[St / 4u] |= RKG_VID_MMU_ST_PAGING;  break;
  case RKG_VID_MMU_CMD_OFF:        Regs[St / 4u] &= ~RKG_VID_MMU_ST_PAGING; break;
  case RKG_VID_MMU_CMD_STALL:      Regs[St / 4u] |= RKG_VID_MMU_ST_STALL;   break;
  case RKG_VID_MMU_CMD_UNSTALL:    Regs[St / 4u] &= ~RKG_VID_MMU_ST_STALL;  break;
  case RKG_VID_MMU_CMD_FLT_DONE:   Regs[St / 4u] &= ~RKG_VID_MMU_ST_FAULT;  break;
  default:                         break;      // 命令 4（清除 TLB）不改状态位
  }
}

static void
VidSimVdecWr (VID_SIM *S, uint32_t Off, uint32_t Val)
{
  uint32_t Rel = Off & 0x3Fu;
  uint32_t St = (Off & ~0x3Fu) + RKG_VID_MMU_STATUS;

  if (Off == RKG_VID_MMU_DTE_ADDR + RkgVidMmuBase[0] || Off == RKG_VID_MMU_DTE_ADDR + RkgVidMmuBase[1]) {
    Val &= 0xFFFFFFF0u;                // 硬件不保存低 4 位（开发板实测：写 0x4BF1D401 读回 0x4BF1D400）
    if (S->DteGate != 0u &&
        (S->Vd[St / 4u] & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_STALL)) == RKG_VID_MMU_ST_PAGING) {
      S->DteDropped++;                 // 分页打开、不在停顿中：寄存器保持旧值
      return;
    }
  }
  if (Off / 4u < (uint32_t)(sizeof(S->Vd) / sizeof(S->Vd[0]))) {
    S->Vd[Off / 4u] = Val;
  }
  if (Off == RKG_VID_VDEC0_SOFT && (Val & RKG_VID_VDEC0_SOFT_EN) != 0u) {
    S->Vd[RKG_VID_VDEC0_RSTS / 4u] |= RKG_VID_VDEC0_SOFT_RDY;
    return;
  }
  if (Rel != RKG_VID_MMU_COMMAND) {
    return;
  }
  VidSimMmuCmd(S->Vd, (uint32_t)(sizeof(S->Vd) / sizeof(S->Vd[0])), Off, Val);
}

// 编码核窗口的写模型（软复位的步骤表用）：寄存器直存；写 0x014（清除请求）按值改 0x02C 的 bit2——1 = 请求安全
//   清除，写入即完成（bit2 置 1）；2 与 0 清 bit2。写 0x02C 直接覆盖。开发板上这些寄存器的行为没有资料，模型取
//   厂商序列的完成条件
static void
VidSimVencWr (VID_SIM *S, uint32_t Off, uint32_t Val)
{
  if (Off / 4u >= (uint32_t)(sizeof(S->Vec) / sizeof(S->Vec[0]))) {
    return;
  }
  S->Vec[Off / 4u] = Val;
  if (Off == RKG_VID_VENC_CLEAR) {
    if (Val == RKG_VID_VENC_CLR_SAFE) {
      S->Vec[RKG_VID_VENC_CORE_STATUS / 4u] |= RKG_VID_VENC_ST_SAFE;
    } else {
      S->Vec[RKG_VID_VENC_CORE_STATUS / 4u] &= ~RKG_VID_VENC_ST_SAFE;
    }
  }
}

// 编码核的 IOMMU 组窗口的写模型：与 vdec0 同一套命令模型，组 0 在 +0x00、组 1 在 +0x40，DTE_ADDR 同样只保存 [31:4]
static void
VidSimVencMmuWr (VID_SIM *S, uint32_t Off, uint32_t Val)
{
  if (Off == RKG_VID_MMU_DTE_ADDR + RkgVidVencMmuBase[0] || Off == RKG_VID_MMU_DTE_ADDR + RkgVidVencMmuBase[1]) {
    Val &= 0xFFFFFFF0u;
  }
  if (Off / 4u < (uint32_t)(sizeof(S->VecMmu) / sizeof(S->VecMmu[0]))) {
    S->VecMmu[Off / 4u] = Val;
  }
  VidSimMmuCmd(S->VecMmu, (uint32_t)(sizeof(S->VecMmu) / sizeof(S->VecMmu[0])), Off, Val);
}

// vdec1 窗口的写模型（软复位的步骤表与上电链、下电链的两组分页用）：寄存器直存；写 0x12C 带 bit20 时硬件开始软
//   复位，复位完成后 0x480 的 bit9（软复位就绪）置 1；两组 IOMMU（+0x700、+0x740）与 vdec0 窗口的同一套命令模型
//   （DTE_ADDR 只保存 [31:4]，COMMAND 按命令码改同组 STATUS 的位），布局与 vdec0 窗口相同
static void
VidSimVdec1Wr (VID_SIM *S, uint32_t Off, uint32_t Val)
{
  uint32_t Rel = Off & 0x3Fu;
  uint32_t St = (Off & ~0x3Fu) + RKG_VID_MMU_STATUS;

  if (Off == RKG_VID_MMU_DTE_ADDR + RkgVidMmuBase[0] || Off == RKG_VID_MMU_DTE_ADDR + RkgVidMmuBase[1]) {
    Val &= 0xFFFFFFF0u;                // 硬件不保存低 4 位（与 vdec0 窗口同一行为）
  }
  if (Off / 4u < (uint32_t)(sizeof(S->Vd1) / sizeof(S->Vd1[0]))) {
    S->Vd1[Off / 4u] = Val;
  }
  if (Off == RKG_VID_VDEC1_SOFT && (Val & RKG_VID_VDEC1_SOFT_EN) != 0u) {
    S->Vd1[RKG_VID_VDEC1_RSTS / 4u] |= RKG_VID_VDEC1_SOFT_RDY;
    return;
  }
  if (Rel != RKG_VID_MMU_COMMAND) {
    return;
  }
  VidSimMmuCmd(S->Vd1, (uint32_t)(sizeof(S->Vd1) / sizeof(S->Vd1[0])), Off, Val);
  (void)St;
}

void
VidSimWr (void *Ctx, uint32_t Space, uint32_t Off, uint32_t Val)
{
  VID_SIM *S = (VID_SIM *)Ctx;
  uint32_t Xor = (S->CorruptXor != 0u) ? S->CorruptXor : 1u;
  uint32_t En;
  uint32_t Data;
  uint32_t B;

  if (S->NWr < VID_SIM_JOURNAL) {
    S->J[S->NWr].Space = (uint8_t)Space;
    S->J[S->NWr].Off = Off;
    S->J[S->NWr].Val = Val;
  }
  S->NWr++;
  if (S->CorruptWr != 0u && S->NWr == S->CorruptWr) {
    Val ^= Xor;                      // 注入：按掩码翻转，读回核对或后续轮询按翻转后的状态失败
  }
  if (Space == RKG_VID_SP_AV1DEC) {
    S->Av1[Off / 4u] = Val;          // 解码器窗口的寄存器直存（swreg1 ← 0 之类的用例核对终值）
    return;
  }
  if (Space == RKG_VID_SP_VSI) {
    S->Vsi[Off / 4u] = Val;          // VSI 窗口的寄存器直存（打开分页的读回按写入值回，0x388 的轮询随之通过）
    return;
  }
  if (Space == RKG_VID_SP_VDEC0) {
    VidSimVdecWr(S, Off, Val);
    return;
  }
  if (Space == RKG_VID_SP_VENC) {
    VidSimVencWr(S, Off, Val);
    return;
  }
  if (Space == RKG_VID_SP_VENC_MMU) {
    VidSimVencMmuWr(S, Off, Val);
    return;
  }
  if (Space == RKG_VID_SP_VDEC1) {
    VidSimVdec1Wr(S, Off, Val);
    return;
  }
  if (Space == RKG_VID_SP_VDPU121) {
    // VDPU121 窗口的写模型：寄存器直存；写软复位（0x4E8）写 1 之后读回 0，即厂商轮询 !val 的完成条件。一组 IOMMU
    //   的命令按命令码改同组的 STATUS 位（打开与关闭分页的判定列）；写命令 6（强制复位）清掉该组的 DTE_ADDR 与 STATUS
    //   （强制复位的完成条件是 DTE_ADDR 读回 0，见 rk_iommu_v2.h 的 RkgVidMmuOnTable 第 13 步）
    uint32_t Rel = Off & 0x3Fu;

    if (Rel == RKG_VID_MMU_COMMAND && Val == RKG_VID_MMU_CMD_FORCE_RST) {
      uint32_t DteOff = (Off & ~0x3Fu) + RKG_VID_MMU_DTE_ADDR;

      S->V121[DteOff / 4u] = 0u;
      S->V121[(DteOff + RKG_VID_MMU_STATUS - RKG_VID_MMU_DTE_ADDR) / 4u] = 0u;
      return;
    }
    if (Off / 4u < (uint32_t)(sizeof(S->V121) / sizeof(S->V121[0]))) {
      S->V121[Off / 4u] = Val;
    }
    if (Off == RKG_VID_V121_SOFT && Val == 1u) {
      S->V121[Off / 4u] = 0u;
    }
    VidSimMmuCmd(S->V121, (uint32_t)(sizeof(S->V121) / sizeof(S->V121[0])), Off, Val);
    return;
  }
  if (Space == RKG_VID_SP_JPEGD) {
    // rkjpegd 窗口的写模型：寄存器直存。软复位的完成位（0x004 bit14）不自动置起：板上它何时置起要开发板上的
    //   探测才知道，用例用 VidSimFreezeSkip 给出轮询的读数，成功与超时两种都能构造。一组 IOMMU（+0x480）的命令按
    //   命令码改同组的 STATUS 位（打开与关闭分页的判定列）；写命令 6（强制复位）清掉该组的 DTE_ADDR 与 STATUS
    //   （强制复位的完成条件是 DTE_ADDR 读回 0，见 rk_iommu_v2.h 的 RkgVidMmuOnTable 第 13 步）
    uint32_t Rel = Off & 0x3Fu;

    if (Off >= RKG_VID_JPGD_MMU_BASE && Rel == RKG_VID_MMU_COMMAND && Val == RKG_VID_MMU_CMD_FORCE_RST) {
      uint32_t DteOff = (Off & ~0x3Fu) + RKG_VID_MMU_DTE_ADDR;

      S->Jpg[DteOff / 4u] = 0u;
      S->Jpg[(DteOff + RKG_VID_MMU_STATUS - RKG_VID_MMU_DTE_ADDR) / 4u] = 0u;
      return;
    }
    if (Off / 4u < (uint32_t)(sizeof(S->Jpg) / sizeof(S->Jpg[0]))) {
      S->Jpg[Off / 4u] = Val;
    }
    if (Off >= RKG_VID_JPGD_MMU_BASE) {
      VidSimMmuCmd(S->Jpg, (uint32_t)(sizeof(S->Jpg) / sizeof(S->Jpg[0])), Off, Val);
    }
    return;
  }
  if (Space >= RKG_VID_SP_JPEGE0 && Space <= RKG_VID_SP_JPEGE3) {
    // VEPU121 四个核的窗口模型：寄存器直存。一组 IOMMU 在 +0x800，写命令 6（强制复位）清掉该组的 DTE_ADDR 与
    //   STATUS（与 rkjpegd 的同一支）；其余命令按命令码改同组的 STATUS 位（上电链与下电链打开、关闭分页之后的用例
    //   需要）。四个核的寄存器组共用这一张模型，按 Space 选核
    uint32_t *W = S->Jpe[Space - RKG_VID_SP_JPEGE0];
    uint32_t  Rel = Off & 0x3Fu;

    if (Off >= RKG_VID_JPEGE_MMU_BASE && Rel == RKG_VID_MMU_COMMAND && Val == RKG_VID_MMU_CMD_FORCE_RST) {
      uint32_t DteOff = (Off & ~0x3Fu) + RKG_VID_MMU_DTE_ADDR;

      W[DteOff / 4u] = 0u;
      W[(DteOff + RKG_VID_MMU_STATUS - RKG_VID_MMU_DTE_ADDR) / 4u] = 0u;
      return;
    }
    if (Off / 4u < (uint32_t)(sizeof(S->Jpe[0]) / sizeof(S->Jpe[0][0]))) {
      W[Off / 4u] = Val;
    }
    if (Off >= RKG_VID_JPEGE_MMU_BASE) {
      VidSimMmuCmd(W, (uint32_t)(sizeof(S->Jpe[0]) / sizeof(S->Jpe[0][0])), Off, Val);
    }
    return;
  }
  if (Space == RKG_VID_SP_RGA3_0 || Space == RKG_VID_SP_RGA3_1) {
    // RGA3 两个核的窗口模型：寄存器直存（本包只写中断的 INT_CLR 与 INT_EN 两笔）。一组 IOMMU 在 +0xF00，
    //   命令模型与 VEPU121 各核的同一支，留给后续小单的分页用例
    uint32_t *W = S->Rga3[Space - RKG_VID_SP_RGA3_0];
    uint32_t  Rel = Off & 0x3Fu;

    if (Off >= RKG_VID_RGA3_MMU_BASE && Rel == RKG_VID_MMU_COMMAND && Val == RKG_VID_MMU_CMD_FORCE_RST) {
      uint32_t DteOff = (Off & ~0x3Fu) + RKG_VID_MMU_DTE_ADDR;

      W[DteOff / 4u] = 0u;
      W[(DteOff + RKG_VID_MMU_STATUS - RKG_VID_MMU_DTE_ADDR) / 4u] = 0u;
      return;
    }
    if (Off / 4u < (uint32_t)(sizeof(S->Rga3[0]) / sizeof(S->Rga3[0][0]))) {
      W[Off / 4u] = Val;
    }
    if (Off >= RKG_VID_RGA3_MMU_BASE) {
      VidSimMmuCmd(W, (uint32_t)(sizeof(S->Rga3[0]) / sizeof(S->Rga3[0][0])), Off, Val);
    }
    return;
  }
  if (Space == RKG_VID_SP_IEP2) {
    // IEP2 窗口的写模型：寄存器直存；写软复位（0x004 的 bit21）之后置 STATUS 的 bit0（复位完成位，厂商的完成条件
    //   arst_finish_done 置 1），软复位的轮询随即通过。一组 IOMMU 在 +0x800，命令模型与 RGA3 各核的同一支
    uint32_t Rel = Off & 0x3Fu;

    if (Off >= RKG_VID_IEP2_MMU_BASE && Rel == RKG_VID_MMU_COMMAND && Val == RKG_VID_MMU_CMD_FORCE_RST) {
      uint32_t DteOff = (Off & ~0x3Fu) + RKG_VID_MMU_DTE_ADDR;

      S->Iep[DteOff / 4u] = 0u;
      S->Iep[(DteOff + RKG_VID_MMU_STATUS - RKG_VID_MMU_DTE_ADDR) / 4u] = 0u;
      return;
    }
    if (Off / 4u < (uint32_t)(sizeof(S->Iep) / sizeof(S->Iep[0]))) {
      S->Iep[Off / 4u] = Val;
    }
    if (Off == RKG_VID_IEP2_CONFIG0 && (Val & RKG_VID_IEP2_SOFT_RST_BIT) != 0u) {
      S->Iep[RKG_VID_IEP2_STATUS / 4u] |= RKG_VID_IEP2_STATUS_DONE;
    }
    if (Off >= RKG_VID_IEP2_MMU_BASE) {
      VidSimMmuCmd(S->Iep, (uint32_t)(sizeof(S->Iep) / sizeof(S->Iep[0])), Off, Val);
    }
    return;
  }

  En = Val >> 16;
  Data = Val & 0xFFFFu;
  if (Space != RKG_VID_SP_PMU) {
    if (S->CruEn != 0u) {
      S->Cru[Off / 4u] = (S->Cru[Off / 4u] & ~En) | (Data & En);   // 写使能只改高 16 位覆盖的低半位
    } else {
      S->Cru[Off / 4u] = Data;       // CRU 读数只有低 16 位：高 16 位是写使能，读出为 0
    }
    return;
  }
  // PMU 同一写协议：仅写使能（高 16 位）覆盖的低 16 位改变，其余位与高 16 位保留旧值
  S->Pmu[Off / 4u] = (S->Pmu[Off / 4u] & ~En) | (Data & En);
  if (Off == RKG_VID_PMU_PWR) {
    for (B = 0u; B < 16u; B++) {     // 写使能内的位：0 = 上电（repair、chain 置 1），1 = 断电（清 0）
      uint32_t M = 1u << B;
      uint32_t Mem = 1u << (B + 8u); // chain / mem_status 位号 = pwr 位号 + 8（platform.md 的表）
      uint32_t Rep = (B >= 6u && B <= 12u) ? (1u << (B - 1u)) : 0u;   // repair 位号 = pwr 位号 - 1（六个有 repair 位的域）

      if ((En & M) == 0u) {
        continue;
      }
      if (Data & M) {
        S->Pmu[RKG_VID_PMU_REPAIR / 4u] &= ~Rep;
        S->Pmu[RKG_VID_PMU_CHAIN / 4u] &= ~Mem;
      } else {
        S->Pmu[RKG_VID_PMU_REPAIR / 4u] |= Rep;
        S->Pmu[RKG_VID_PMU_CHAIN / 4u] |= Mem;
      }
    }
  } else if (Off == RKG_VID_PMU_MEMPWR) {
    for (B = 0u; B < 16u; B++) {     // 内存电源：数据位镜像到 mem_status（位号 = pwr 位号 + 8）
      uint32_t M = 1u << B;
      uint32_t Mem = 1u << (B + 8u);

      if ((En & M) == 0u) {
        continue;
      }
      if (Data & M) {
        S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u] |= Mem;
      } else {
        S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u] &= ~Mem;
      }
    }
  } else if (Off == RKG_VID_PMU_REQ) {
    for (B = 0u; B < 16u; B++) {     // 空闲请求：数据 1 = 请求 → ack、idle 同号位置 1；0 = 撤销 → 清 0
      uint32_t M = 1u << B;

      if ((En & M) == 0u) {
        continue;
      }
      if (Data & M) {
        S->Pmu[RKG_VID_PMU_ACK / 4u] |= M;
        S->Pmu[RKG_VID_PMU_IDLE / 4u] |= M;
      } else {
        S->Pmu[RKG_VID_PMU_ACK / 4u] &= ~M;
        S->Pmu[RKG_VID_PMU_IDLE / 4u] &= ~M;
      }
    }
  } else if (Off == RKG_VID_PMU_PWR1) {
    for (B = 0u; B < 16u; B++) {     // 第二组：pwr bit0 对应 repair bit15 与 chain bit24（PD_RGA31 的位号）
      uint32_t M = 1u << B;
      uint32_t Rep = (B == 0u) ? RKG_VID_RGA3_PD31_REPAIR : 0u;
      uint32_t Mem = (B == 0u) ? RKG_VID_RGA3_MEM31 : 0u;

      if ((En & M) == 0u) {
        continue;
      }
      if (Data & M) {
        S->Pmu[RKG_VID_PMU_REPAIR / 4u] &= ~Rep;
        S->Pmu[RKG_VID_PMU_CHAIN / 4u] &= ~Mem;
      } else {
        S->Pmu[RKG_VID_PMU_REPAIR / 4u] |= Rep;
        S->Pmu[RKG_VID_PMU_CHAIN / 4u] |= Mem;
      }
    }
  } else if (Off == RKG_VID_PMU_MEMPWR1) {
    for (B = 0u; B < 16u; B++) {     // 第二组的内存电源：mem_pwr bit0 镜像到 mem_status bit24
      uint32_t M = 1u << B;
      uint32_t Mem = (B == 0u) ? RKG_VID_RGA3_MEM31 : 0u;

      if ((En & M) == 0u) {
        continue;
      }
      if (Data & M) {
        S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u] |= Mem;
      } else {
        S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u] &= ~Mem;
      }
    }
  }
}

void
VidSimDelayUs (void *Ctx, uint32_t Us)
{
  VID_SIM *S = (VID_SIM *)Ctx;

  if (Us == 20u) {
    S->Delay20++;
  } else if (Us == 5u) {
    S->Delay5++;
  } else if (Us == 1u) {
    S->Delay1++;
  }
}

void
VidSimNotify (void *Ctx, const RKG_VID_SEQ_STEP *Step)
{
  VID_SIM *S = (VID_SIM *)Ctx;

  (void)Step;
  if (S->Notify < (uint32_t)(sizeof(S->NotifyPos) / sizeof(S->NotifyPos[0]))) {
    S->NotifyPos[S->Notify] = S->NWr;          // 通知发生在写之前时，这里是这次之前已完成的写数
  }
  S->Notify++;
}

const RKG_VID_SEQ_CB VidSimCb = { VidSimRd, VidSimWr, VidSimDelayUs, VidSimNotify, RKG_VID_SEQ_BEFORE_MASK };
// 冻结一个寄存器的读数。FrLeft 是还能冻结的读数次数：0xFFFFFFFF = 直到用例结束；
//   同一寄存器先被更早的轮询点读过的（如上电第 8 步与第 14 步都轮询 0x118/0x120），把 FrLeft 定为
//   1 + RKG_VID_SEQ_POLLS——第 8 步的首轮读消耗 1 次，剩下的盖住第 14 步的整个轮询
void
VidSimFreezeN (VID_SIM *S, uint32_t Space, uint32_t Off, uint32_t Val, uint32_t FrLeft)
{
  S->FrSpace = Space;
  S->FrOff = Off;
  S->FrVal = Val;
  S->FrLeft = FrLeft;
  S->FrSkip = 0u;
}

void
VidSimFreeze (VID_SIM *S, uint32_t Space, uint32_t Off, uint32_t Val)
{
  VidSimFreezeN(S, Space, Off, Val, 0xFFFFFFFFu);
}

// 第 I 笔写（从 0 起）与期望一致；超出日志容量按不一致算
int
VidWrIs (const VID_SIM *S, uint32_t I, uint32_t Space, uint32_t Off, uint32_t Val)
{
  if (I >= VID_SIM_JOURNAL || I >= S->NWr) {
    return 0;
  }
  return S->J[I].Space == (uint8_t)Space && S->J[I].Off == Off && S->J[I].Val == Val;
}

// 写日志里写 PMU 的笔数（与写前通知次数应相等：通知只对写 PMU 与 vdec0 窗口的步骤，是驱动的落盘点）
static uint32_t
VidJrnlPmu (const VID_SIM *S)
{
  uint32_t I;
  uint32_t N = 0u;

  for (I = 0u; I < S->NWr && I < VID_SIM_JOURNAL; I++) {
    if (S->J[I].Space == (uint8_t)RKG_VID_SP_PMU) {
      N++;
    }
  }
  return N;
}

// 把模拟寄存器读回一份快照（成功序列之后用上一组的两项判定做端到端核对）
void
VidSimSnap (const VID_SIM *S, RKG_VID_SNAP *Out)
{
  memset(Out, 0, sizeof(*Out));
  Out->Valid = 1u;
  Out->Req = S->Pmu[RKG_VID_PMU_REQ / 4u];
  Out->Ack = S->Pmu[RKG_VID_PMU_ACK / 4u];
  Out->Idle = S->Pmu[RKG_VID_PMU_IDLE / 4u];
  Out->Pwr = S->Pmu[RKG_VID_PMU_PWR / 4u];
  Out->Status = S->Pmu[RKG_VID_PMU_STATUS / 4u];
  Out->MemPwr = S->Pmu[RKG_VID_PMU_MEMPWR / 4u];
  Out->Chain = S->Pmu[RKG_VID_PMU_CHAIN / 4u];
  Out->MemStatus = S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u];
  Out->Repair = S->Pmu[RKG_VID_PMU_REPAIR / 4u];
  Out->Sel89 = S->Cru[RKG_VID_CRU_SEL89 / 4u];
  Out->Sel90 = S->Cru[RKG_VID_CRU_SEL90 / 4u];
  Out->Sel91 = S->Cru[RKG_VID_CRU_SEL91 / 4u];
  Out->Sel98 = S->Cru[RKG_VID_CRU_SEL98 / 4u];
  Out->Sel99 = S->Cru[RKG_VID_CRU_SEL99 / 4u];
  Out->Gate40 = S->Cru[RKG_VID_CRU_GATE40 / 4u];
  Out->Gate44 = S->Cru[RKG_VID_CRU_GATE44 / 4u];
  Out->Gate45 = S->Cru[RKG_VID_CRU_GATE45 / 4u];
  Out->Rst40 = S->Cru[RKG_VID_CRU_RST40 / 4u];
  Out->Rst44 = S->Cru[RKG_VID_CRU_RST44 / 4u];
  Out->GpllCon0 = 0x000000C6u;
  Out->GpllCon1 = 0x00000042u;
  Out->GpllCon2 = 0xFFFF0000u;
  Out->ModeCon0 = 0x00000544u;
}

// 上电（内存复位不走到，板冷启动状态）期望的 18 笔写，按 design.md"上电"表逐行
static const VID_WR_EXP VidUpWr0[18] = {
  {  1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03FF03FFu },
  {  1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAFFCAFu },
  {  1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL98,  0x07FF0001u },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL99,  0x007F0001u },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL89,  0xFFFF0204u },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL90,  0x1FFF0041u },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL91,  0x003F0001u },
  {  3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u },
  {  3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF0000u },
  {  5, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x04000000u },
  {  8, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x01000000u },
  {  9, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u },
  { 11, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x01000000u },
  { 14, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00400000u },
  { 15, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAAFCAAu },
  { 15, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu },
  { 15, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03840004u },
};

// 上电（内存复位走到）期望的 22 笔写 = 上表 + 第 6、12 步的内存电源写
static const VID_WR_EXP VidUpWr1[22] = {
  {  1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03FF03FFu },
  {  1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAFFCAFu },
  {  1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL98,  0x07FF0001u },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL99,  0x007F0001u },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL89,  0xFFFF0204u },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL90,  0x1FFF0041u },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL91,  0x003F0001u },
  {  3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u },
  {  3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF0000u },
  {  5, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x04000000u },
  {  6, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x04000400u },
  {  6, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x04000000u },
  {  8, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x01000000u },
  {  9, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u },
  { 11, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x01000000u },
  { 12, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x01000100u },
  { 12, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x01000000u },
  { 14, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00400000u },
  { 15, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAAFCAAu },
  { 15, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu },
  { 15, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03840004u },
};

// 下电成功期望的 10 笔写，按 design.md"下电"表逐行
const VID_WR_EXP VidDownWr[10] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u },
  { 2, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00400040u },
  { 3, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x01000100u },
  { 4, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u },
  { 4, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF0000u },
  { 5, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x01000100u },
  { 6, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x04000400u },
  { 7, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03FF03FFu },
  { 7, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAFFCAFu },
  { 7, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu },
};

// 逐笔核对一段写日志与期望表
void
VidCheckWr (const VID_SIM *S, uint32_t From, const VID_WR_EXP *Exp, uint32_t Count, const char *What)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    Check(VidWrIs(S, From + I, Exp[I].Space, Exp[I].Off, Exp[I].Val),
          "%s write %u = step %u: %s 0x%03x <= 0x%08x (write-enable 0x%04x)",
          What, From + I + 1u, Exp[I].No, (Exp[I].Space == RKG_VID_SP_PMU) ? "pmu" : "cru",
          Exp[I].Off, Exp[I].Val, Exp[I].Val >> 16);
  }
}

// 上电超时用例：从 In 出发（MemOn 版的调用者另传），冻结 Fr 的读数（FrLeft 次后放行，0xFFFFFFFF = 不放行）
//   后跑上电；断言失败点与回退首笔，RollWr 是回退切片的写数（下电第 7 步 3 笔、第 6～7 步 4 笔、第 1～7 步 10 笔）
static void
VidCaseUpTimeout (const char *Name, const VID_SNAP_IN *In, uint32_t FrSpace, uint32_t FrOff, uint32_t FrVal,
                  uint32_t FrLeft, uint32_t ExpStep, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast,
                  uint32_t ExpNWr, uint32_t RollWr, uint32_t RollSpace, uint32_t RollOff, uint32_t RollVal)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;

  VidSimInit(&Sim, In);
  VidSimFreezeN(&Sim, FrSpace, FrOff, FrVal, FrLeft);
  Res = RkgVidSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_FAILED, "%s: power-on fails and the rollback completes (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == FrSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == RKG_VID_SEQ_POLLS,
        "%s: fails at step %u: %s 0x%03x expect 0x%08x last 0x%08x (%u polls)",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last, Fail.Polls);
  Check(Sim.NWr == ExpNWr, "%s: %u writes total (sequence stops at the failure, then the rollback slice)",
        Name, Sim.NWr);
  Check(VidWrIs(&Sim, Sim.NWr - RollWr, RollSpace, RollOff, RollVal),
        "%s: rollback starts with %s 0x%03x <= 0x%08x",
        Name, (RollSpace == RKG_VID_SP_PMU) ? "pmu" : "cru", RollOff, RollVal);
}

// 上电失败用例（写注入）：第 Corrupt 笔写按 Xor 翻转。读回核对失败（Space = CRU、Polls = 1、Xor = 1）、
//   "链未上电"与内存复位的"等内存上电"轮询超时（Space = PMU、Polls = 10000：第 6e、12e 笔翻回"断内存电"、
//   第 11 笔翻成不断电后链不充电）都走这里；这几例不能用冻结注入——冻结 0x1F8 会把第 4、10 步的记录读也冻结，
//   冻结 0x1F0、0x290 会先砸中更早的轮询点
static void
VidCaseUpCorrupt (const char *Name, const VID_SNAP_IN *In, uint32_t CorruptWr, uint32_t Xor,
                  uint32_t ExpStep, uint32_t ExpSpace, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast,
                  uint32_t ExpPolls, uint32_t ExpNWr, uint32_t RollWr, uint32_t RollSpace, uint32_t RollOff,
                  uint32_t RollVal)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;

  VidSimInit(&Sim, In);
  Sim.CorruptWr = CorruptWr;
  Sim.CorruptXor = Xor;
  Res = RkgVidSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_FAILED, "%s: power-on fails and the rollback completes (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == ExpSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == ExpPolls,
        "%s: fails at step %u: %s 0x%03x expect 0x%08x last 0x%08x (%u polls)",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last, Fail.Polls);
  Check(Sim.NWr == ExpNWr, "%s: %u writes total", Name, Sim.NWr);
  Check(VidWrIs(&Sim, Sim.NWr - RollWr, RollSpace, RollOff, RollVal),
        "%s: rollback starts with %s 0x%03x <= 0x%08x",
        Name, (RollSpace == RKG_VID_SP_PMU) ? "pmu" : "cru", RollOff, RollVal);
}

// 下电超时用例：先从板冷启动状态成功上电，再冻结 Fr 的读数跑下电；断言 BROKEN（下电任一步失败不再继续），
//   写数止于失败步（ExpNWr 含上电的 18 笔），无回退
static void
VidCaseDownTimeout (const char *Name, uint32_t FrSpace, uint32_t FrOff, uint32_t FrVal,
                    uint32_t ExpStep, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast, uint32_t ExpNWr)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  int Ok;

  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  Res = RkgVidSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Ok = (Res == RKG_VID_SEQ_DONE);
  Check(Ok, "%s: setup power-on completes (res %u)", Name, Res);
  if (!Ok) {
    return;
  }
  VidSimFreeze(&Sim, FrSpace, FrOff, FrVal);
  Res = RkgVidSeqPowerOff(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_SEQ_BROKEN, "%s: power-off stops and reports broken (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == FrSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == RKG_VID_SEQ_POLLS,
        "%s: fails at down step %u: %s 0x%03x expect 0x%08x last 0x%08x (%u polls)",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last, Fail.Polls);
  Check(Sim.NWr == ExpNWr, "%s: writes stop at %u, no rollback after a failed power-off", Name, Sim.NWr);
}

void
TestVidSeq (void)
{
  VID_SNAP_IN MemOn;
  VID_SIM Sim;
  RKG_VID_SNAP Snap;
  RKG_VID_CHK Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;

  Section("VID-PLAT-PWR seq");

  // 0. 表的形状与回退切片：上电 38 个子步（步号 1～15）、下电 16 个子步（步号 1～7）；
  //    回退从下电第 7、6、1 步起，切片下标由 RkgVidSeqDownFrom 找出
  Check(sizeof(RKG_VID_SEQ_STEP) == 24u,
        "sequence step: four byte fields + five word fields = 24 bytes");
  Check(RKG_VID_SEQ_UP_COUNT == 38u && RkgVidSeqUp[0].No == 1u &&
        RkgVidSeqUp[RKG_VID_SEQ_UP_COUNT - 1u].No == 15u,
        "power-on table: 38 sub-steps, design steps 1..15");
  Check(RKG_VID_SEQ_DOWN_COUNT == 16u && RkgVidSeqDown[0].No == 1u &&
        RkgVidSeqDown[RKG_VID_SEQ_DOWN_COUNT - 1u].No == 7u,
        "power-off table: 16 sub-steps, design steps 1..7");
  Check(RkgVidSeqDownFrom(1u) == 0u && RkgVidSeqDownFrom(6u) == 11u && RkgVidSeqDownFrom(7u) == 13u,
        "rollback slices: down step 6 starts at sub-step 12, step 7 at sub-step 14");

  // 1. 上电成功（板冷启动状态：内存已断电，第 6、12 步整组跳过）；18 笔写逐笔对照 design.md 的表
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  Res = RkgVidSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 18u,
        "[board] power-on from the windows-cold state completes with 18 writes (memory reset skipped, res %u)", Res);
  VidCheckWr(&Sim, 0u, VidUpWr0, 18u, "power-on");
  Check(Sim.Notify == 4u && Sim.Notify == VidJrnlPmu(&Sim),
        "before-write notify = the 4 PMU writes (steps 5, 8, 11, 14): the driver's log-persist points");
  Check(Sim.Delay20 == 0u && Sim.Delay1 == 0u,
        "no delay: the memory-reset sub-steps are skipped and every poll matches on the first read");
  VidSimSnap(&Sim, &Snap);
  Check(RkgVidCanAccess(&Snap, &Chk) == 1u,
        "after power-on the simulated registers pass RkgVidCanAccess (both domains on, buses out of idle, nine gates open, resets released)");

  // 2. 下电成功（接着上一例的上电状态跑）：10 笔写逐笔对照；下电后回到"能否上电"通过的状态
  Res = RkgVidSeqPowerOff(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 18u + 10u,
        "power-off from the powered state completes with 10 more writes (res %u)", Res);
  VidCheckWr(&Sim, 18u, VidDownWr, 10u, "power-off");
  Check(Sim.Notify == 8u && Sim.Notify == VidJrnlPmu(&Sim),
        "before-write notify now covers the 4 power-off PMU writes (down steps 2, 3, 5, 6)");
  VidSimSnap(&Sim, &Snap);
  Check(RkgVidCanPowerOn(&Snap, &Chk) == 1u,
        "after power-off the state passes RkgVidCanPowerOn again (both domains off, idle requests held)");

  // 3. 上电成功（内存仍上电：第 6、12 步的内存复位整组走到）；22 笔写逐笔对照
  MemOn = VidSnapColdPmuLxCru;
  MemOn.MemStatus = VidSnapColdPmuLxCru.MemStatus & ~0x00050000u;   // 0x1F8 bit16、bit18 清 0：内存已上电
  VidSimInit(&Sim, &MemOn);
  Res = RkgVidSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 22u,
        "power-on with the memory still on runs both reset blocks, 22 writes (res %u)", Res);
  VidCheckWr(&Sim, 0u, VidUpWr1, 22u, "power-on(mem-on)");
  Check(Sim.Notify == 8u && Sim.Notify == VidJrnlPmu(&Sim),
        "before-write notify = the 8 PMU writes (steps 5, 6, 8, 11, 12, 14)");
  Check(Sim.Delay20 == 2u && Sim.Delay1 == 0u,
        "one 20us delay per memory reset (steps 6 and 12); polls still match on the first read");
  VidSimSnap(&Sim, &Snap);
  Check(RkgVidCanAccess(&Snap, &Chk) == 1u,
        "after power-on with the memory reset the registers still pass RkgVidCanAccess");

  // 4. 上电 12 个轮询点逐点超时：冻结被轮询的寄存器（第 14 步两例的寄存器在第 8 步已轮询过，
  //    FrLeft = 1 + 10000 让第 8 步的首轮读消耗冻结、第 14 步的整个轮询吃到冻结），
  //    核对失败点（10 ms = 10000 次 1 µs 读）与回退首笔。第 6、12 步的用例从内存上电的起始状态出发
  MemOn.MemStatus = VidSnapColdPmuLxCru.MemStatus & ~0x00050000u;
  VidCaseUpTimeout("up step 6 poll chain off", &MemOn, RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN, 0xBE0000F1u, 0xFFFFFFFFu,
                   6u, RKG_VID_PMU_CHAIN, 0x00040000u, 0xBE0000F1u, 15u, 4u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x04000400u);
  VidCaseUpTimeout("up step 6 poll mem off", &MemOn, RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS, 0x41FAFF0Eu, 0xFFFFFFFFu,
                   6u, RKG_VID_PMU_MEMSTATUS, 0x00040000u, 0x41FAFF0Eu, 16u, 4u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x04000400u);
  VidCaseUpTimeout("up step 7 poll repair on", &VidSnapColdPmuLxCru, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0xFFFF8001u, 0xFFFFFFFFu,
                   7u, RKG_VID_PMU_REPAIR, 0x00000200u, 0xFFFF8001u, 15u, 4u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x04000400u);
  VidCaseUpTimeout("up step 8 poll ack off", &VidSnapColdPmuLxCru, RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0x00000FFFu, 0xFFFFFFFFu,
                   8u, RKG_VID_PMU_ACK, 0u, 0x00000FFFu, 16u, 4u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x04000400u);
  VidCaseUpTimeout("up step 8 poll idle off", &VidSnapColdPmuLxCru, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0x00000FFFu, 0xFFFFFFFFu,
                   8u, RKG_VID_PMU_IDLE, 0u, 0x00000FFFu, 16u, 4u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x04000400u);
  VidCaseUpTimeout("up step 12 poll mem off", &MemOn, RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS, 0x41FEFF0Eu, 0xFFFFFFFFu,
                   12u, RKG_VID_PMU_MEMSTATUS, 0x00010000u, 0x41FEFF0Eu, 25u, 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u);
  VidCaseUpTimeout("up step 14 poll ack off", &VidSnapColdPmuLxCru, RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0x00000040u,
                   1u + RKG_VID_SEQ_POLLS,
                   14u, RKG_VID_PMU_ACK, 0u, 0x00000040u, 25u, 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u);
  VidCaseUpTimeout("up step 14 poll idle off", &VidSnapColdPmuLxCru, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0x00000040u,
                   1u + RKG_VID_SEQ_POLLS,
                   14u, RKG_VID_PMU_IDLE, 0u, 0x00000040u, 25u, 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u);

  // 5. 剩下三个轮询点用写注入（冻结会先砸中更早的轮询点或把第 4、10 步的记录读一并冻结）：
  //    第 6f、12f（等内存上电）：第 6e、12e 笔（第 13、18 笔写）翻回"断内存电"，内存回不到上电；
  //    第 12a（等链上电）：第 11 笔（PD_RKVDEC0 上电）翻成不断电，链不充电
  VidCaseUpCorrupt("up step 6 poll mem on", &MemOn, 13u, 0x00000400u, 6u, RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS,
                   0u, 0x41FEFF0Eu, RKG_VID_SEQ_POLLS, 17u, 4u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x04000400u);
  VidCaseUpCorrupt("up step 12 poll mem on", &MemOn, 18u, 0x00000100u, 12u, RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS,
                   0u, 0x41FBFF0Eu, RKG_VID_SEQ_POLLS, 28u, 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u);
  VidCaseUpCorrupt("up step 12 poll chain off", &MemOn, 16u, 0x00000100u, 12u, RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN,
                   0x00010000u, 0xBE0400F1u, RKG_VID_SEQ_POLLS, 26u, 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u);

  // 6. 第 13 步的超时：冻结 0x290（bit9=1 让第 7 步通过、bit7=0 让第 13 步超时）后，整条下电回退也在下电第 6 步
  //    等不到（冻结的 bit9 仍为 1）——回退失败，状态记为"失效"
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  VidSimFreeze(&Sim, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0xFFFF8200u);
  Res = RkgVidSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_BROKEN, "up step 13: the rollback cannot clear the frozen repair register either (res %u)", Res);
  Check(Fail.Step == 13u && Fail.Space == RKG_VID_SP_PMU && Fail.Off == RKG_VID_PMU_REPAIR &&
        Fail.Expect == 0x00000080u && Fail.Last == 0xFFFF8200u && Fail.Polls == RKG_VID_SEQ_POLLS,
        "up step 13: fails waiting for repair 0x290 bit7 (frozen at 0xffff8200)");
  Check(Roll.Step == 6u && Roll.Space == RKG_VID_SP_PMU && Roll.Off == RKG_VID_PMU_REPAIR &&
        Roll.Expect == 0u && Roll.Last == 0xFFFF8200u && Roll.Polls == RKG_VID_SEQ_POLLS,
        "the rollback fails at down step 6: the frozen 0x290 still reads bit9 = 1");
  Check(Sim.NWr == 21u, "21 writes: 14 through up step 11, then the 7 rollback writes through down step 6");

  // 7. 轮询的 1 µs 间隔：上一组任一超时例已核对 Polls = 10000，这里再核对超时例中每个读之后都有一次 1 µs 延时
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  VidSimFreeze(&Sim, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0xFFFF8001u);
  (void)RkgVidSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Sim.Delay1 == RKG_VID_SEQ_POLLS,
        "a timed-out poll reads every 1us: %u delays after 10000 reads", Sim.Delay1);

  // 8. 上电读回核对失败与三种回退范围：第 1～3 步失败只补下电第 7 步（3 笔），第 9、15 步失败执行整条下电（10 笔）
  VidCaseUpCorrupt("up step 1 gate40 read-back", &VidSnapColdPmuLxCru, 1u, 1u, 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40,
                   0x03FFu, 0x03FEu, 1u, 4u, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03FF03FFu);
  VidCaseUpCorrupt("up step 2 sel99 read-back", &VidSnapColdPmuLxCru, 5u, 1u, 2u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL99,
                   0x0001u, 0x0000u, 1u, 8u, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03FF03FFu);
  VidCaseUpCorrupt("up step 3 gate44 read-back", &VidSnapColdPmuLxCru, 9u, 1u, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44,
                   0x0000u, 0x0001u, 1u, 12u, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03FF03FFu);
  VidCaseUpCorrupt("up step 9 gate40 read-back", &VidSnapColdPmuLxCru, 13u, 1u, 9u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40,
                   0x0000u, 0x0001u, 1u, 23u, 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u);
  VidCaseUpCorrupt("up step 15 gate40 read-back", &VidSnapColdPmuLxCru, 18u, 1u, 15u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40,
                   0x0004u, 0x0005u, 1u, 28u, 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u);

  // 9. 回退本身失败记为"失效"：第 9 步读回失败 + 冻结 0x118 → 整条下电在下电第 2 步的 ack 轮询超时
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  Sim.CorruptWr = 13u;                                 // 上电第 9 步的 GATE_CON(40) 写
  VidSimFreeze(&Sim, RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0u);
  Res = RkgVidSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_BROKEN, "a failed rollback reports broken (res %u)", Res);
  Check(Fail.Step == 9u && Fail.Off == RKG_VID_CRU_GATE40,
        "the sequence still fails at up step 9 first (gate40 read-back)");
  Check(Roll.Step == 2u && Roll.Space == RKG_VID_SP_PMU && Roll.Off == RKG_VID_PMU_ACK &&
        Roll.Expect == 0x00000040u && Roll.Last == 0u && Roll.Polls == RKG_VID_SEQ_POLLS,
        "the rollback fails at down step 2: ack 0x118 frozen at 0 while 0x40 is wanted (%u polls)", Roll.Polls);
  Check(Sim.NWr == 15u, "15 writes: 13 up to the failed read-back, then down steps 1 and 2a");

  // 10. 下电 6 个轮询点逐点超时：冻结被轮询的寄存器，断言 BROKEN、失败点与"写止于失败步、无回退"
  VidCaseDownTimeout("down step 2 poll ack on", RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0u,
                     2u, RKG_VID_PMU_ACK, 0x00000040u, 0u, 20u);
  VidCaseDownTimeout("down step 2 poll idle on", RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0u,
                     2u, RKG_VID_PMU_IDLE, 0x00000040u, 0u, 20u);
  VidCaseDownTimeout("down step 3 poll repair off", RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0x00000080u,
                     3u, RKG_VID_PMU_REPAIR, 0u, 0x00000080u, 21u);
  VidCaseDownTimeout("down step 5 poll ack on", RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0x00000040u,
                     5u, RKG_VID_PMU_ACK, 0x00000100u, 0x00000040u, 24u);
  VidCaseDownTimeout("down step 5 poll idle on", RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0x00000040u,
                     5u, RKG_VID_PMU_IDLE, 0x00000100u, 0x00000040u, 24u);
  VidCaseDownTimeout("down step 6 poll repair off", RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0x00000200u,
                     6u, RKG_VID_PMU_REPAIR, 0u, 0x00000200u, 25u);
}

// =====================================================================================================================
// VID-PLAT-PWR vdpu（VDPU 公共段与 vdec0 段，header-only video_calc.h，video_hw.c 的 RkgVidVdpuGet / RkgVidVdpuPut 与
//   vdec0 的上电、下电包装用同一份表与换算）：
//   原上电表（38 子步）与下电表（16 子步）拆出的公共段表（上电 20、下电 9）与 vdec0 段表（上电 18、下电 7）：
//   "原表 = 公共段 ∪ vdec0 段"按全字段逐行合并核对（写值集合相同、条数相同、两张表各自保持原表里的相对次序）；
//   掩码换算 RkgVidVdpuGetPlan / RkgVidVdpuPutPlan（首用要上电、后到只置位、最后一个使用者要下电、重复取放不变）；
//   公共段上电 10 笔与下电 6 笔、vdec0 段上电 8 笔与下电 4 笔写的偏移与写值逐笔对照（上表与 vdec0 表同一组板读数）；
//   两条完整场景：单元 3（vdec1 的 RKG_VID_UNIT 下标）从掩码 0 取放到掩码回 0；掩码已有单元 3 时
//   vdec0 取放走 vdec0 段的表；公共段上电第 2、7 步失败的回退切片与回退也失败的"失效"。
//   模拟寄存器与起始状态用 VID-PLAT-PWR seq 的 VID_SIM 与 VidSnapColdPmuLxCru（Windows 冷启动的 PMU、Linux 空闲的
//   CRU）。vdec0 首用与最后使用者仍走原表由 VID-PLAT-PWR seq 的第 1～3 例覆盖（写序逐笔不变），这里只核掩码换算。
// =====================================================================================================================

// 两行步骤表的全字段相等（拆分表是原表逐行搬动，九个字段都不改）
static int
VidSeqStepEq (const RKG_VID_SEQ_STEP *X, const RKG_VID_SEQ_STEP *Y)
{
  return X->No == Y->No && X->Op == Y->Op && X->Space == Y->Space && X->IfRec0 == Y->IfRec0 &&
         X->Off == Y->Off && X->Val == Y->Val && X->Mask == Y->Mask && X->Expect == Y->Expect &&
         X->RdOff == Y->RdOff;
}

// "原表 = A 表 ∪ B 表"：原表的每一行依次与 A、B 中尚未消耗的下一行全字段一致（证明写值集合相同、条数相同，
//   且 A、B 各自保持原表里的相对次序）；两表恰好都消耗完才通过
static int
VidSeqMergeIs (const RKG_VID_SEQ_STEP *Full, uint32_t FullCount,
               const RKG_VID_SEQ_STEP *A, uint32_t ACount,
               const RKG_VID_SEQ_STEP *B, uint32_t BCount)
{
  uint32_t I = 0u;
  uint32_t J = 0u;
  uint32_t K;

  for (K = 0u; K < FullCount; K++) {
    if (I < ACount && VidSeqStepEq(&Full[K], &A[I])) {
      I++;
      continue;
    }
    if (J < BCount && VidSeqStepEq(&Full[K], &B[J])) {
      J++;
      continue;
    }
    return 0;
  }
  return (I == ACount && J == BCount) ? 1 : 0;
}

// 公共段上电表期望的 10 笔写（板冷启动：内存已断电，第 6 步跳过），按原表属于 VDPU 的子步逐行
static const VID_WR_EXP VidVdpuUpWr[10] = {
  {  1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAFFCAFu },
  {  1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL98,  0x07FF0001u },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL99,  0x007F0001u },
  {  3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u },
  {  3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF0000u },
  {  5, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x04000000u },
  {  8, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x01000000u },
  { 15, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAAFCAAu },
  { 15, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu },
};

// 公共段下电表期望的 6 笔写，按原表属于 VDPU 的子步逐行
static const VID_WR_EXP VidVdpuDownWr[6] = {
  { 4, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u },
  { 4, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF0000u },
  { 5, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x01000100u },
  { 6, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x04000400u },
  { 7, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAFFCAFu },
  { 7, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu },
};

// vdec0 段上电表期望的 8 笔写（内存已断电，第 12 步跳过），按原表属于 vdec0 的子步逐行
static const VID_WR_EXP VidVdec0SegUpWr[8] = {
  {  1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03FF03FFu },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL89,  0xFFFF0204u },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL90,  0x1FFF0041u },
  {  2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL91,  0x003F0001u },
  {  9, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u },
  { 11, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x01000000u },
  { 14, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00400000u },
  { 15, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03840004u },
};

// vdec0 段下电表期望的 4 笔写，按原表属于 vdec0 的子步逐行
static const VID_WR_EXP VidVdec0SegDownWr[4] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x007F0000u },
  { 2, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00400040u },
  { 3, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x01000100u },
  { 7, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03FF03FFu },
};

void
TestVidVdpu (void)
{
  /* 单元号取 video.h 的 RKG_VID_UNIT_*（本文件不包含它，内核态头）：0 = vdec0、1 = av1、3 = vdec1 起的下标 */
  const uint32_t    UDec0 = 0u;
  const uint32_t    UAv1 = 1u;
  const uint32_t    UDec1 = 3u;
  const uint32_t    Bit0 = 1u << UDec0;
  const uint32_t    Bit1 = 1u << UAv1;
  VID_SIM           Sim;
  RKG_VID_SNAP      Snap;
  RKG_VID_CHK       Chk;
  RKG_VID_SEQ_FAIL  Fail;
  RKG_VID_SEQ_FAIL  Roll;
  uint32_t          Pu;
  uint32_t          Pd;
  uint32_t          Res;

  Section("VID-PLAT-PWR vdpu");

  // 1. 表的形状与"原表 = 公共段 ∪ vdec0 段"：子步条数 20+18 = 38、9+7 = 16，两张表各自保持原表里的相对次序
  Check(RKG_VID_VDPU_SEQ_UP_COUNT == 20u && RKG_VID_VDPU_SEQ_DOWN_COUNT == 9u &&
        RKG_VID_VDEC0_SEG_UP_COUNT == 18u && RKG_VID_VDEC0_SEG_DOWN_COUNT == 7u &&
        RKG_VID_VDPU_SEQ_UP_COUNT + RKG_VID_VDEC0_SEG_UP_COUNT == RKG_VID_SEQ_UP_COUNT &&
        RKG_VID_VDPU_SEQ_DOWN_COUNT + RKG_VID_VDEC0_SEG_DOWN_COUNT == RKG_VID_SEQ_DOWN_COUNT,
        "split tables: common 20+9, vdec0 segment 18+7, sums equal the original 38+16");
  Check(VidSeqMergeIs(RkgVidSeqUp, RKG_VID_SEQ_UP_COUNT, RkgVidVdpuSeqUp, RKG_VID_VDPU_SEQ_UP_COUNT,
                      RkgVidVdec0SegUp, RKG_VID_VDEC0_SEG_UP_COUNT),
        "power-on: original table = common segment union vdec0 segment, all fields, in order");
  Check(VidSeqMergeIs(RkgVidSeqDown, RKG_VID_SEQ_DOWN_COUNT, RkgVidVdpuSeqDown, RKG_VID_VDPU_SEQ_DOWN_COUNT,
                      RkgVidVdec0SegDown, RKG_VID_VDEC0_SEG_DOWN_COUNT),
        "power-off: original table = common segment union vdec0 segment, all fields, in order");
  Check(RkgVidVdpuSeqDownFrom(4u) == 0u && RkgVidVdpuSeqDownFrom(6u) == 5u && RkgVidVdpuSeqDownFrom(7u) == 7u &&
        RkgVidVdec0SegDownFrom(1u) == 0u && RkgVidVdec0SegDownFrom(7u) == 6u,
        "rollback slices: common down step 6 starts at sub-step 6 and step 7 at sub-step 8; "
        "vdec0-segment down step 7 starts at sub-step 7");

  // 2. 掩码换算（RkgVidVdpuGetPlan / RkgVidVdpuPutPlan，与 video_hw.c 的取放同一份）：
  //    首用要上电、后到只置位、最后一个使用者要下电、重复取放不变；掩码位按单元号置位
  Check(Bit0 == 1u && Bit1 == 2u, "reference bits follow the unit index: vdec0 = bit0, av1 = bit1");
  Res = RkgVidVdpuGetPlan(0u, UDec0, &Pu);
  Check(Res == Bit0 && Pu == 1u,
        "mask 0 -> vdec0 get: power-up wanted, mask = vdec0 bit");
  Res = RkgVidVdpuGetPlan(Bit0, UAv1, &Pu);
  Check(Res == (Bit0 | Bit1) && Pu == 0u,
        "mask vdec0 -> av1 get: no write, mask gains the av1 bit");
  Res = RkgVidVdpuGetPlan(Bit0 | Bit1, UAv1, &Pu);
  Check(Res == (Bit0 | Bit1) && Pu == 0u,
        "the same unit taking again: no write, mask unchanged");
  Res = RkgVidVdpuGetPlan(0u, UDec1, &Pu);
  Check(Res == 0x8u && Pu == 1u,
        "mask 0 -> unit 3 (vdec1's index from T20 on) get: power-up wanted, mask = bit3");
  Res = RkgVidVdpuPutPlan(Bit0 | Bit1, UAv1, &Pd);
  Check(Res == Bit0 && Pd == 0u,
        "mask vdec0+av1 -> av1 put: no write, mask keeps the vdec0 bit");
  Res = RkgVidVdpuPutPlan(Bit0, UDec0, &Pd);
  Check(Res == 0u && Pd == 1u,
        "vdec0 is the last user: power-down wanted, mask 0");
  Res = RkgVidVdpuPutPlan(0x8u, UDec1, &Pd);
  Check(Res == 0u && Pd == 1u,
        "unit 3 put from mask bit3: power-down wanted, mask 0");
  Res = RkgVidVdpuPutPlan(0u, UDec0, &Pd);
  Check(Res == 0u && Pd == 0u,
        "put without holding: no write, mask 0");

  // 3. 场景一（单元 3 从掩码 0 取放，公共段单独走一张表）：公共段上电 10 笔逐笔对照；此后 vdec0 还没上电
  //    （"能否访问"第 1 项拒绝、PD_VDPU 上电而 PD_RKVDEC0 断电）；放引用走公共段下电 6 笔，回到可上电状态
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  Res = RkgVidVdpuSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 10u,
        "[board] common-segment power-on from the windows-cold state completes with 10 writes (res %u)", Res);
  VidCheckWr(&Sim, 0u, VidVdpuUpWr, 10u, "vdpu power-on");
  Check(Sim.Notify == 2u && Sim.Notify == VidJrnlPmu(&Sim),
        "before-write notify = the 2 PMU writes (steps 5, 8): the driver's log-persist points");
  Check(Sim.Delay20 == 0u && Sim.Delay1 == 0u,
        "no delay: the memory-reset sub-steps are skipped and every poll matches on the first read");
  VidSimSnap(&Sim, &Snap);
  Check(RkgVidPdState(&Snap, RKG_VID_PD_VDPU) == RKG_VID_PD_ON &&
        RkgVidPdState(&Snap, RKG_VID_PD_RKVDEC0) == RKG_VID_PD_OFF,
        "after the common segment alone: PD_VDPU on, PD_RKVDEC0 still off");
  Check(RkgVidCanAccess(&Snap, &Chk) == 0u && Chk.Item == 1u,
        "the common segment alone does not open vdec0: access check fails at item 1 (PD_RKVDEC0 off)");
  Res = RkgVidVdpuSeqPowerOff(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 10u + 6u,
        "common-segment power-off from the powered state completes with 6 more writes (res %u)", Res);
  VidCheckWr(&Sim, 10u, VidVdpuDownWr, 6u, "vdpu power-off");
  Check(Sim.Notify == 4u && Sim.Notify == VidJrnlPmu(&Sim),
        "before-write notify now covers the 4 common-segment PMU writes (steps 5, 8, 5, 6)");
  VidSimSnap(&Sim, &Snap);
  Check(RkgVidCanPowerOn(&Snap, &Chk) == 1u,
        "after the common segment powers off the state passes RkgVidCanPowerOn again");

  // 4. 场景二（掩码已有单元 3 时 vdec0 取放走 vdec0 段的表）：公共段先上电（10 笔），vdec0 段上电 8 笔逐笔对照
  //    （此后"能否访问"通过）；vdec0 段下电 4 笔逐笔对照（PD_RKVDEC0 断电、PD_VDPU 仍上电）；最后公共段下电
  //    6 笔（掩码回 0），回到可上电状态
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  Res = RkgVidVdpuSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 10u, "setup: the common segment is up (as if unit 3 took it)");
  if (Res != RKG_VID_SEQ_DONE) {
    return;
  }
  Res = RkgVidVdec0SegPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 10u + 8u,
        "vdec0-segment power-on with the common segment held completes with 8 writes (res %u)", Res);
  VidCheckWr(&Sim, 10u, VidVdec0SegUpWr, 8u, "vdec0-seg power-on");
  Check(Sim.Notify == 4u && Sim.Notify == VidJrnlPmu(&Sim),
        "notify = the 4 PMU writes of both tables (steps 5, 8, 11, 14)");
  VidSimSnap(&Sim, &Snap);
  Check(RkgVidCanAccess(&Snap, &Chk) == 1u,
        "after the split power-on the registers pass RkgVidCanAccess (same end state as the original table)");
  Res = RkgVidVdec0SegPowerOff(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 10u + 8u + 4u,
        "vdec0-segment power-off with the common segment still held completes with 4 writes (res %u)", Res);
  VidCheckWr(&Sim, 18u, VidVdec0SegDownWr, 4u, "vdec0-seg power-off");
  VidSimSnap(&Sim, &Snap);
  Check(RkgVidPdState(&Snap, RKG_VID_PD_VDPU) == RKG_VID_PD_ON &&
        RkgVidPdState(&Snap, RKG_VID_PD_RKVDEC0) == RKG_VID_PD_OFF,
        "after the vdec0-segment power-off: PD_VDPU still on for unit 3, PD_RKVDEC0 off");
  Res = RkgVidVdpuSeqPowerOff(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 10u + 8u + 4u + 6u,
        "the last put runs the common-segment power-off, 6 writes (res %u)", Res);
  VidCheckWr(&Sim, 22u, VidVdpuDownWr, 6u, "vdpu power-off");
  Check(Sim.Notify == 8u && Sim.Notify == VidJrnlPmu(&Sim),
        "notify = the 8 PMU writes of the whole scenario");
  VidSimSnap(&Sim, &Snap);
  Check(RkgVidCanPowerOn(&Snap, &Chk) == 1u,
        "after the last put the state passes RkgVidCanPowerOn again");

  // 5. 公共段上电的失败与回退（回退规则与原表同一张"失败与回退"表收窄到 VDPU 的子步）：
  //    第 2 步读回核对失败只补下电第 7 步的两个门控写；第 7 步等 0x290 超时从下电第 6 步起（先断 PD_VDPU 的电
  //    再关门控）；第 1 步的读回冻结到底时，回退的同一笔写也失败，记"失效"
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  Sim.CorruptWr = 3u;                                  // 公共段上电第 2 步的 SEL98 写
  Res = RkgVidVdpuSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_FAILED && Fail.Step == 2u && Fail.Space == RKG_VID_SP_CRU &&
        Fail.Off == RKG_VID_CRU_SEL98 && Fail.Expect == 0x0001u && Fail.Polls == 1u,
        "common-segment up step 2 read-back fails at SEL98 (res %u)", Res);
  Check(Sim.NWr == 5u && VidWrIs(&Sim, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAFFCAFu),
        "rollback = down step 7 only: 2 gate writes, starting with GATE_CON(44) (3+2 writes)");
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  VidSimFreezeN(&Sim, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0xFFFF8001u, 1u + RKG_VID_SEQ_POLLS);
  Res = RkgVidVdpuSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_FAILED && Fail.Step == 7u && Fail.Space == RKG_VID_SP_PMU &&
        Fail.Off == RKG_VID_PMU_REPAIR && Fail.Expect == 0x00000200u && Fail.Last == 0xFFFF8001u &&
        Fail.Polls == RKG_VID_SEQ_POLLS,
        "common-segment up step 7 times out waiting for 0x290 bit9 (%u polls)", Fail.Polls);
  Check(Sim.NWr == 10u && VidWrIs(&Sim, 7u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x04000400u),
        "rollback = down steps 6..7: PD_VDPU off first, then the two gate writes (7+3 writes)");
  //    第 1 步的 GATE_CON(44) 读回被冻结在 0：上电失败在它，回退的下电第 7 步的同一笔写也失败——回退也失败，
  //    记"失效"
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  VidSimFreeze(&Sim, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0u);
  Res = RkgVidVdpuSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_BROKEN && Roll.Step == 7u && Roll.Space == RKG_VID_SP_CRU &&
        Roll.Off == RKG_VID_CRU_GATE44 && Roll.Expect == 0xFCAFu && Roll.Last == 0u && Roll.Polls == 1u,
        "a frozen GATE_CON(44) read breaks the rollback too: broken at down step 7 (res %u)", Res);
  Check(Sim.NWr == 2u, "2 writes: up step 1's GATE_CON(44) write, then the rollback's same write");
}

// =====================================================================================================================
// VID-PLAT-PWR av1 + VID-PLAT-RST av1（AV1 电源域与时钟、复位的纯逻辑，header-only video_av1_calc.h；后续小单的
//   硬件入口用同一份表与执行器 RkgVidSeqRun）：
//   快照结构 RKG_VID_AV1_SNAP（Valid + 17 个寄存器：PMU 9 个与 vdec0 同名同义、AV1 的 CRU 4 个、GPLL 4 个）、
//   平铺、GPLL 核对、六个门控与四根复位线的解码、两个根时钟的解码、"能否为 AV1 上电"与"能否访问 AV1"两项判定、
//   上电 15 子步 / 下电 6 子步 / 复位 9 子步三张步骤表与回退切片。
//   模拟寄存器用 VID-PLAT-PWR seq 的 VID_SIM，AV1 用例的起点是先跑完 vdec0 的上电链（板冷启动状态、18 笔写）。
//   真实输入：PMU 取 vdec0 快照日志的开发板读数（TestVidPower 同一组），GPLL 取 Linux 空闲时的读数；AV1 专用的
//   CRU（CLKSEL_CON(163)、GATE_CON(68)、SOFTRST_CON(68)）开发板还没有读数，按断电（门控全
//   关、复位撤销）与上电（门控全开、选源已按目标分频写好，即本驱动上电表第 2 步的值）两种组合。
//   覆盖：三张表逐行与手算相同、上电 6 个轮询点的超时、读回核对失败与两种回退切片、下电 3 个与复位 5 个失败分支、
//   两项判定的逐项拒绝、上电 5 笔 / 内存复位 7 笔 / 下电 3 笔 / 复位 4 笔写的偏移与写值逐笔核对。
// =====================================================================================================================

// AV1 步骤表一行：寄存器组、设计步号、操作、条件记录、偏移、写值（或轮询的目标位）、判定掩码、期望值
typedef struct _VID_AV1_EXP {
  uint32_t Space;
  uint32_t No;
  uint32_t Op;
  uint32_t Rec;
  uint32_t Off;
  uint32_t Val;
  uint32_t Mask;
  uint32_t Expect;
} VID_AV1_EXP;

// 逐行核对一张 AV1 步骤表（行数、顺序、每行的七个字段与 RdOff = 0）
static void
VidAv1CheckTable (const char *What, const VID_AV1_EXP *Exp, uint32_t Count, const RKG_VID_SEQ_STEP *T)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    Check((uint32_t)T[I].No == Exp[I].No && (uint32_t)T[I].Op == Exp[I].Op && (uint32_t)T[I].Space == Exp[I].Space &&
          T[I].IfRec0 == Exp[I].Rec && T[I].Off == Exp[I].Off && T[I].Val == Exp[I].Val &&
          T[I].Mask == Exp[I].Mask && T[I].Expect == Exp[I].Expect && T[I].RdOff == 0u,
          "%s row %u: step %u op %u space %u rec %u off 0x%03x val 0x%08x mask 0x%08x expect 0x%08x",
          What, I + 1u, Exp[I].No, Exp[I].Op, Exp[I].Space, Exp[I].Rec, Exp[I].Off, Exp[I].Val, Exp[I].Mask,
          Exp[I].Expect);
  }
}

// 上电表 15 个子步逐行对照 power-clock/design.md 的"AV1 上电"
static const VID_AV1_EXP VidAv1UpExp[15] = {
  { RKG_VID_SP_CRU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE68, RKG_VID_AV1_GATE68_CLOSE, RKG_VID_AV1_GATES,
    RKG_VID_AV1_GATES },
  { RKG_VID_SP_CRU, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_SEL163, RKG_VID_AV1_SEL163_WR, RKG_VID_AV1_SEL163_MASK,
    RKG_VID_AV1_SEL163_VAL },
  { RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE68, RKG_VID_AV1_GATE68_OPEN, RKG_VID_AV1_GATES, 0u },
  { RKG_VID_SP_PMU, 4u, RKG_VID_SEQ_REC, RKG_VID_REC_AV1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_AV1_MEM_BIT, 0u },
  { RKG_VID_SP_PMU, 5u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_PWR, RKG_VID_AV1_PWR_ON, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, RKG_VID_REC_AV1, RKG_VID_PMU_CHAIN, RKG_VID_AV1_MEM_BIT,
    RKG_VID_AV1_MEM_BIT, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_DELAY, RKG_VID_REC_AV1, 0u, 20u, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_WRITE, RKG_VID_REC_AV1, RKG_VID_PMU_MEMPWR, RKG_VID_AV1_PWR_OFF, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, RKG_VID_REC_AV1, RKG_VID_PMU_MEMSTATUS, RKG_VID_AV1_MEM_BIT,
    RKG_VID_AV1_MEM_BIT, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_WRITE, RKG_VID_REC_AV1, RKG_VID_PMU_MEMPWR, RKG_VID_AV1_PWR_ON, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, RKG_VID_REC_AV1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_AV1_MEM_BIT, 0u },
  { RKG_VID_SP_PMU, 7u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_REPAIR, RKG_VID_AV1_REPAIR_BIT, RKG_VID_AV1_REPAIR_BIT,
    0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REL, 0u, 0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_ACK, 0u, RKG_VID_AV1_REQ_BIT, 0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_IDLE, 0u, RKG_VID_AV1_REQ_BIT, 0u },
};

// 下电表 6 个子步逐行对照 power-clock/design.md 的"AV1 下电"
static const VID_AV1_EXP VidAv1DownExp[6] = {
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REQ, 0u, 0u },
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_ACK, RKG_VID_AV1_REQ_BIT, RKG_VID_AV1_REQ_BIT, 0u },
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_IDLE, RKG_VID_AV1_REQ_BIT, RKG_VID_AV1_REQ_BIT, 0u },
  { RKG_VID_SP_PMU, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_PWR, RKG_VID_AV1_PWR_OFF, 0u, 0u },
  { RKG_VID_SP_PMU, 2u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_REPAIR, 0u, RKG_VID_AV1_REPAIR_BIT, 0u },
  { RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE68, RKG_VID_AV1_GATE68_CLOSE, RKG_VID_AV1_GATES,
    RKG_VID_AV1_GATES },
};

// 复位表 9 个子步逐行对照 reset/design.md 的 AV1 一节
static const VID_AV1_EXP VidAv1RstExp[9] = {
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REQ, 0u, 0u },
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_ACK, RKG_VID_AV1_REQ_BIT, RKG_VID_AV1_REQ_BIT, 0u },
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_IDLE, RKG_VID_AV1_REQ_BIT, RKG_VID_AV1_REQ_BIT, 0u },
  { RKG_VID_SP_CRU, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_HOLD, RKG_VID_AV1_RST_LINES,
    RKG_VID_AV1_RST_LINES },
  { RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_DELAY, 0u, 0u, 5u, 0u, 0u },
  { RKG_VID_SP_CRU, 4u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_REL, RKG_VID_AV1_RST_LINES,
    0u },
  { RKG_VID_SP_PMU, 5u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REL, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_ACK, 0u, RKG_VID_AV1_REQ_BIT, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_IDLE, 0u, RKG_VID_AV1_REQ_BIT, 0u },
};

// 上电（内存断电，板冷启动状态）期望的 5 笔写，按 design.md"AV1 上电"表逐行
const VID_WR_EXP VidAv1UpWr0[5] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68, 0x003F003Fu },
  { 2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL163, 0x01FF0002u },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68, 0x003F0000u },
  { 5, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x10000000u },
  { 8, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x02000000u },
};

// 下电成功期望的 3 笔写，按 design.md"AV1 下电"表逐行
const VID_WR_EXP VidAv1DownWr[3] = {
  { 1, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x02000200u },
  { 2, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x10001000u },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68, 0x003F003Fu },
};

// 复位成功期望的 4 笔写，按 reset/design.md 的 AV1 表逐行
const VID_WR_EXP VidAv1RstWr[4] = {
  { 1, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x02000200u },
  { 2, RKG_VID_SP_CRU, RKG_VID_CRU_RST68, 0x00240024u },
  { 4, RKG_VID_SP_CRU, RKG_VID_CRU_RST68, 0x00240000u },
  { 5, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x02000000u },
};

// AV1 用例的起点：模拟寄存器按给定的板读数组初始化，先跑完 vdec0 的上电链。返回 1 = 就绪（vdec0 上电链
//   以 18 笔写完成）；0 = 失败（Check 已记错，调用者直接返回）
static int
VidAv1InitIn (VID_SIM *S, const VID_SNAP_IN *In)
{
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;

  VidSimInit(S, In);
  Res = RkgVidSeqPowerOn(&VidSimCb, S, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE || S->NWr != 18u) {
    Check(0, "av1 setup: the vdec0 chain completes with 18 writes first (res %u, nwr %u)", Res, S->NWr);
    return 0;
  }
  return 1;
}

int
VidAv1Init (VID_SIM *S)
{
  return VidAv1InitIn(S, &VidSnapColdPmuLxCru);
}

// 模拟寄存器 → AV1 快照（GPLL 的四个寄存器按 Linux 空闲时的开发板读数，与 VidSimSnap 相同）
void
VidAv1SimSnap (const VID_SIM *S, RKG_VID_AV1_SNAP *Out)
{
  memset(Out, 0, sizeof(*Out));
  Out->Valid = 1u;
  Out->Req = S->Pmu[RKG_VID_PMU_REQ / 4u];
  Out->Ack = S->Pmu[RKG_VID_PMU_ACK / 4u];
  Out->Idle = S->Pmu[RKG_VID_PMU_IDLE / 4u];
  Out->Pwr = S->Pmu[RKG_VID_PMU_PWR / 4u];
  Out->Status = S->Pmu[RKG_VID_PMU_STATUS / 4u];
  Out->MemPwr = S->Pmu[RKG_VID_PMU_MEMPWR / 4u];
  Out->Chain = S->Pmu[RKG_VID_PMU_CHAIN / 4u];
  Out->MemStatus = S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u];
  Out->Repair = S->Pmu[RKG_VID_PMU_REPAIR / 4u];
  Out->Sel163 = S->Cru[RKG_VID_CRU_SEL163 / 4u];
  Out->Gate44 = S->Cru[RKG_VID_CRU_GATE44 / 4u];
  Out->Gate68 = S->Cru[RKG_VID_CRU_GATE68 / 4u];
  Out->Rst68 = S->Cru[RKG_VID_CRU_RST68 / 4u];
  Out->GpllCon0 = 0x000000C6u;
  Out->GpllCon1 = 0x00000042u;
  Out->GpllCon2 = 0xFFFF0000u;
  Out->ModeCon0 = 0x00000544u;
}

// AV1 上电超时用例：起点跑完 vdec0 上电链后冻结 Fr 的读数再跑 AV1 上电；断言失败点、AV1 段的总写数
//   （Av1Wr，含回退）与回退首笔
static void
VidAv1CaseUpTimeout (const char *Name, uint32_t FrSpace, uint32_t FrOff, uint32_t FrVal,
                     uint32_t ExpStep, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast,
                     uint32_t Av1Wr, uint32_t RollWr, uint32_t RollSpace, uint32_t RollOff, uint32_t RollVal)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  uint32_t Base;

  if (!VidAv1Init(&Sim)) {
    return;
  }
  Base = Sim.NWr;
  VidSimFreeze(&Sim, FrSpace, FrOff, FrVal);
  Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_FAILED, "%s: power-on fails and the rollback completes (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == FrSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == RKG_VID_SEQ_POLLS,
        "%s: fails at step %u: %s 0x%03x expect 0x%08x last 0x%08x (%u polls)",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last,
        Fail.Polls);
  Check(Sim.NWr - Base == Av1Wr, "%s: %u av1 writes total (sequence stops at the failure, then the rollback slice)",
        Name, Sim.NWr - Base);
  Check(VidWrIs(&Sim, Sim.NWr - RollWr, RollSpace, RollOff, RollVal),
        "%s: rollback starts with %s 0x%03x <= 0x%08x",
        Name, (RollSpace == RKG_VID_SP_PMU) ? "pmu" : "cru", RollOff, RollVal);
}

// AV1 上电写注入用例：CorruptAv1Wr 是 AV1 段的第 N 笔写（从 1 起）按 Xor 翻转。读回核对失败（Polls = 1）与
//   内存复位子步的轮询超时都走这里；这几例不能用冻结注入——冻结 0x1F8 会把第 4 步的记录读一并冻结，
//   冻结 0x1F0、0x290 会先砸中上电第 7 步的轮询点或回退里的轮询点
static void
VidAv1CaseUpCorrupt (const char *Name, const VID_SNAP_IN *In, uint32_t CorruptAv1Wr, uint32_t Xor,
                     uint32_t ExpStep, uint32_t ExpSpace, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast,
                     uint32_t Av1Wr, uint32_t RollWr, uint32_t RollSpace, uint32_t RollOff, uint32_t RollVal)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  uint32_t Base;

  if (!VidAv1InitIn(&Sim, In)) {
    return;
  }
  Base = Sim.NWr;
  Sim.CorruptWr = Base + CorruptAv1Wr;
  Sim.CorruptXor = Xor;
  Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_FAILED, "%s: power-on fails and the rollback completes (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == ExpSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == ((ExpSpace == RKG_VID_SP_CRU) ? 1u : RKG_VID_SEQ_POLLS),
        "%s: fails at step %u: %s 0x%03x expect 0x%08x last 0x%08x (%u polls)",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last,
        Fail.Polls);
  Check(Sim.NWr - Base == Av1Wr, "%s: %u av1 writes total", Name, Sim.NWr - Base);
  Check(VidWrIs(&Sim, Sim.NWr - RollWr, RollSpace, RollOff, RollVal),
        "%s: rollback starts with %s 0x%03x <= 0x%08x",
        Name, (RollSpace == RKG_VID_SP_PMU) ? "pmu" : "cru", RollOff, RollVal);
}

// AV1 下电超时用例：起点跑完 vdec0 上电链与 AV1 上电（内存断电、5 笔写）后冻结 Fr 的读数跑 AV1 下电；
//   断言 BROKEN（下电任一步失败不再继续）与"下电段写止于失败步"（DownWr 含失败步的那一笔）
static void
VidAv1CaseDownTimeout (const char *Name, uint32_t FrSpace, uint32_t FrOff, uint32_t FrVal,
                       uint32_t ExpStep, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast, uint32_t DownWr)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  uint32_t Base;
  int Ok;

  if (!VidAv1Init(&Sim)) {
    return;
  }
  Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Ok = (Res == RKG_VID_SEQ_DONE);
  Check(Ok, "%s: setup av1 power-on completes (res %u)", Name, Res);
  if (!Ok) {
    return;
  }
  Base = Sim.NWr;
  VidSimFreeze(&Sim, FrSpace, FrOff, FrVal);
  Res = RkgVidAv1SeqPowerOff(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_SEQ_BROKEN, "%s: power-off stops and reports broken (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == FrSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == RKG_VID_SEQ_POLLS,
        "%s: fails at down step %u: %s 0x%03x expect 0x%08x last 0x%08x (%u polls)",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last,
        Fail.Polls);
  Check(Sim.NWr - Base == DownWr, "%s: writes stop at %u, no rollback after a failed power-off", Name,
        Sim.NWr - Base);
}

// AV1 下电写注入用例（下电第 3 步的读回核对）：CorruptDownWr 是下电段的第 N 笔写（从 1 起）
static void
VidAv1CaseDownCorrupt (const char *Name, uint32_t CorruptDownWr, uint32_t Xor, uint32_t ExpStep, uint32_t ExpOff,
                       uint32_t ExpExpect, uint32_t ExpLast, uint32_t DownWr)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  uint32_t Base;
  int Ok;

  if (!VidAv1Init(&Sim)) {
    return;
  }
  Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Ok = (Res == RKG_VID_SEQ_DONE);
  Check(Ok, "%s: setup av1 power-on completes (res %u)", Name, Res);
  if (!Ok) {
    return;
  }
  Base = Sim.NWr;
  Sim.CorruptWr = Base + CorruptDownWr;
  Sim.CorruptXor = Xor;
  Res = RkgVidAv1SeqPowerOff(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_SEQ_BROKEN, "%s: power-off stops and reports broken (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == RKG_VID_SP_CRU && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == 1u,
        "%s: fails at down step %u: cru 0x%03x expect 0x%08x last 0x%08x (1 poll)",
        Name, Fail.Step, Fail.Off, Fail.Expect, Fail.Last);
  Check(Sim.NWr - Base == DownWr, "%s: writes stop at %u", Name, Sim.NWr - Base);
}

// AV1 复位超时用例：起点跑完 vdec0 上电链与 AV1 上电后冻结 Fr 的读数跑复位表；断言失败点与复位段的写数
static void
VidAv1CaseRstTimeout (const char *Name, uint32_t FrSpace, uint32_t FrOff, uint32_t FrVal,
                      uint32_t ExpStep, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast, uint32_t RstWr)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  uint32_t Base;
  int Ok;

  if (!VidAv1Init(&Sim)) {
    return;
  }
  Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Ok = (Res == RKG_VID_SEQ_DONE);
  Check(Ok, "%s: setup av1 power-on completes (res %u)", Name, Res);
  if (!Ok) {
    return;
  }
  Base = Sim.NWr;
  VidSimFreeze(&Sim, FrSpace, FrOff, FrVal);
  Res = RkgVidAv1SeqReset(&VidSimCb, &Sim, &Fail);
  Check(Res == 0u, "%s: the reset sequence reports the failure (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == FrSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == RKG_VID_SEQ_POLLS,
        "%s: fails at step %u: %s 0x%03x expect 0x%08x last 0x%08x (%u polls)",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last,
        Fail.Polls);
  Check(Sim.NWr - Base == RstWr, "%s: %u reset writes total", Name, Sim.NWr - Base);
  // 第 1～4 步失败：最后一笔是补写的撤销空闲请求，0x10C 的 bit9 回到 0；第 6 步失败时第 5 步已撤销，不再补写
  if (ExpStep <= 4u) {
    Check(VidWrIs(&Sim, Sim.NWr - 1u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REL) &&
          (Sim.Pmu[RKG_VID_PMU_REQ / 4u] & RKG_VID_AV1_REQ_BIT) == 0u,
          "%s: the last write withdraws the idle request (0x10c bit9 back to 0)", Name);
  }
}

// AV1 复位写注入用例（第 2、4 步的读回核对）：CorruptRstWr 是复位段的第 N 笔写（从 1 起）；Xor 取 0x24，
//   翻转掩码内的复位位（bit0 不在 RKG_VID_AV1_RST_LINES 里，翻它核对不出错）
static void
VidAv1CaseRstCorrupt (const char *Name, uint32_t CorruptRstWr, uint32_t ExpStep, uint32_t ExpExpect,
                      uint32_t ExpLast, uint32_t RstWr)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  uint32_t Base;
  int Ok;

  if (!VidAv1Init(&Sim)) {
    return;
  }
  Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Ok = (Res == RKG_VID_SEQ_DONE);
  Check(Ok, "%s: setup av1 power-on completes (res %u)", Name, Res);
  if (!Ok) {
    return;
  }
  Base = Sim.NWr;
  Sim.CorruptWr = Base + CorruptRstWr;
  Sim.CorruptXor = RKG_VID_AV1_RST_LINES;
  Res = RkgVidAv1SeqReset(&VidSimCb, &Sim, &Fail);
  Check(Res == 0u, "%s: the reset sequence reports the failure (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == RKG_VID_SP_CRU && Fail.Off == RKG_VID_CRU_RST68 &&
        Fail.Expect == ExpExpect && Fail.Last == ExpLast && Fail.Polls == 1u,
        "%s: fails at step %u: cru 0x%03x expect 0x%08x last 0x%08x (1 poll)",
        Name, Fail.Step, Fail.Off, Fail.Expect, Fail.Last);
  Check(Sim.NWr - Base == RstWr, "%s: %u reset writes total", Name, Sim.NWr - Base);
  Check(Sim.Cru[RKG_VID_CRU_RST68 / 4u] == 0u,
        "%s: the release-on-failure write puts both reset lines back to 0 (the unit is not left held)", Name);
  Check(VidWrIs(&Sim, Sim.NWr - 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_REL) &&
        VidWrIs(&Sim, Sim.NWr - 1u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REL) &&
        (Sim.Pmu[RKG_VID_PMU_REQ / 4u] & RKG_VID_AV1_REQ_BIT) == 0u,
        "%s: the reset lines are released first, then the idle request is withdrawn (0x10c bit9 back to 0)", Name);
}

void
TestVidAv1 (void)
{
  VID_SNAP_IN MemOn;
  VID_SIM Sim;
  RKG_VID_AV1_SNAP Snap;
  RKG_VID_GPLL G;
  RKG_VID_CHK Chk;
  RKG_VID_CLK Clk[RKG_VID_AV1_CLK_COUNT];
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Flat[RKG_VID_AV1_SNAP_REGS];
  uint32_t *P;
  uint32_t Bad;
  uint32_t Res;
  uint32_t Base;
  uint32_t I;

  Section("VID-PLAT-PWR av1");

  // 1. 快照结构：Valid + 17 个寄存器（PMU 9、CRU 4、GPLL 4），平铺顺序与声明顺序一致
  Check(sizeof(RKG_VID_AV1_SNAP) == 72u && offsetof(RKG_VID_AV1_SNAP, Sel163) == 40u &&
        offsetof(RKG_VID_AV1_SNAP, Gate44) == 44u && offsetof(RKG_VID_AV1_SNAP, Gate68) == 48u &&
        offsetof(RKG_VID_AV1_SNAP, Rst68) == 52u && offsetof(RKG_VID_AV1_SNAP, GpllCon0) == 56u,
        "av1 snapshot struct: Valid + 17 registers in the fixed order (pmu 9, cru 4, gpll 4)");
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 1u;
  P = &Snap.Req;
  for (I = 0u; I < RKG_VID_AV1_SNAP_REGS; I++) {
    P[I] = (I + 1u) * 0x01000000u;                   // 17 个寄存器各填一个可识别的值
  }
  RkgVidAv1SnapFlatten(&Snap, Flat);
  Bad = 0u;
  for (I = 0u; I < RKG_VID_AV1_SNAP_REGS; I++) {
    if (Flat[I] != (I + 1u) * 0x01000000u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "av1 snapshot flatten: the 17 registers keep the declaration order (%u mismatches)", Bad);

  // 2. [board] 断电组合（PMU 取冷启动读数；SEL163/GATE68/RST68 板上还没有读数，按断电组合：门控全关、复位撤销、
  //    选源未知取 0）：六个门控关闭、四根复位线撤销；GPLL 1188 MHz；两个根时钟按 SEL163 = 0 解码；"能否为 AV1
  //    上电"在项 2 拒绝（PD_VDPU 还没上电），"能否访问 AV1"在项 1 拒绝。
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 1u;
  Snap.Req = 0x00000000u;                            // 开发板实测（Windows 冷启动）
  Snap.Ack = 0x00000FFFu;
  Snap.Idle = 0x00000FFFu;
  Snap.Pwr = 0x0000FFF9u;
  Snap.Status = 0x0000FFF9u;
  Snap.Chain = 0xBE0000F1u;
  Snap.MemStatus = 0x41FFFF0Eu;
  Snap.Repair = 0xFFFF8001u;
  Snap.Gate44 = 0x0000FFAAu;                         // Linux 空闲时（开发板实测）
  Snap.Gate68 = RKG_VID_AV1_GATES;                   // 断电组合（设想值）：六个门控全关
  Snap.GpllCon0 = 0x000000C6u;                       // GPLL 按 Linux 空闲时的读数（开发板实测）
  Snap.GpllCon1 = 0x00000042u;
  Snap.GpllCon2 = 0xFFFF0000u;
  Snap.ModeCon0 = 0x00000544u;
  RkgVidAv1Gpll(&Snap, &G);
  Check(G.Khz == 1188000u && G.Mode == 1u && G.Ok == 1u,
        "av1 snapshot GPLL 0xc6/0x42/0xffff0000 mode 0x544: 1188 MHz in PLL mode, check ok");
  Bad = 0u;
  for (I = 0u; I < 6u; I++) {
    if (RkgVidAv1GateOn(&Snap, I) != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "off combination: the six gates of GATE_CON(68) are all closed");
  Bad = 0u;
  for (I = 0u; I < 4u; I++) {
    if (RkgVidAv1RstHeld(&Snap, I) != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "off combination: the four reset lines of SOFTRST_CON(68) are all released");
  RkgVidAv1Clks(&Snap, &G, Clk);
  Check(Clk[0].Src == RKG_VID_CLKSRC_GPLL && Clk[0].Div == 1u && Clk[0].Khz == 1188000u && Clk[0].GateOn == 0u &&
        Clk[1].Src == RKG_VID_CLKSRC_200M && Clk[1].Div == 1u && Clk[1].Khz == 198000u && Clk[1].GateOn == 0u,
        "off combination clocks: aclk_av1_root GPLL 1188 MHz, pclk_av1_root clk_200m_src 198 MHz, both gated off");
  Check(RkgVidAv1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_PMU &&
        Chk.Off == 0x290u && Chk.Val == 0xFFFF8001u,
        "off combination: power-on check refused at item 2 (PD_VDPU off), 0x290=0xffff8001");
  Check(RkgVidAv1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 1u && Chk.Off == 0x290u &&
        Chk.Val == 0xFFFF8001u,
        "off combination: access check refused at item 1 (PD_AV1 off)");

  // 3. [board] 上电组合（设想值：门控全开、SEL163 已按目标分频写好——上电表第 2 步写出的 0x002；PMU 的状态位
  //    换成 AV1 已上电）：六个门控打开、aclk_av1_root = GPLL÷3 = 396 MHz、pclk_av1_root = 198 MHz；"能否访问 AV1"
  //    通过。另取选源编码的边界：CPLL÷3、AUPLL÷3、aclk 第 4 种编码、pclk 的 100M 与 xin24m。
  Snap.Gate68 = 0u;
  Snap.Sel163 = 0x00000002u;
  Snap.Repair = 0xFFFF8A81u;                         // bit9（PD_VDPU）与 bit11（PD_AV1）为 1：两个域都上电
  Snap.Idle = 0x00000000u;                           // 两个域的总线都撤出空闲
  Bad = 0u;
  for (I = 0u; I < 6u; I++) {
    if (RkgVidAv1GateOn(&Snap, I) != 1u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "on combination: the six gates are all open");
  RkgVidAv1Clks(&Snap, &G, Clk);
  Check(Clk[0].Khz == 396000u && Clk[0].GateOn == 1u && Clk[1].Khz == 198000u && Clk[1].GateOn == 1u,
        "on combination clocks: aclk_av1_root 396 MHz and pclk_av1_root 198 MHz, both on, under the 400 MHz limit");
  Check(RKG_VID_AV1_ACLK_KHZ == 396000u && RKG_VID_AV1_ACLK_KHZ <= 400000u && RKG_VID_AV1_PCLK_KHZ <= 400000u,
        "target dividers: aclk 396 MHz (GPLL/3) and pclk 198 MHz stay under the device-tree 400 MHz limit");
  Check(RkgVidAv1CanAccess(&Snap, &Chk) == 1u,
        "on combination: access check passes (AV1 on, bus out of idle, gates open, VDPU roots on, resets released)");
  Snap.Sel163 = 0x00000022u;                         // aclk 选源 1 = CPLL，分频仍 2：1500÷3 = 500 MHz
  RkgVidAv1Clks(&Snap, &G, Clk);
  Check(Clk[0].Src == RKG_VID_CLKSRC_CPLL && Clk[0].Khz == 500000u, "aclk source 1 = CPLL 500 MHz");
  Snap.Sel163 = 0x00000042u;                         // aclk 选源 2 = AUPLL：786÷3 = 262 MHz
  RkgVidAv1Clks(&Snap, &G, Clk);
  Check(Clk[0].Src == RKG_VID_CLKSRC_AUPLL && Clk[0].Khz == 262000u, "aclk source 2 = AUPLL 262 MHz");
  Snap.Sel163 = 0x00000062u;                         // aclk 选源 3：时钟驱动没有定义，解码为 UNKNOWN
  RkgVidAv1Clks(&Snap, &G, Clk);
  Check(Clk[0].Src == RKG_VID_CLKSRC_UNKNOWN && Clk[0].Khz == 0u, "aclk source 3 is unknown and decodes to 0");
  Snap.Sel163 = 0x00000082u;                         // pclk 选源 1 = clk_100m_src
  RkgVidAv1Clks(&Snap, &G, Clk);
  Check(Clk[1].Src == RKG_VID_CLKSRC_100M && Clk[1].Khz == 100000u, "pclk source 1 = clk_100m_src 100 MHz");
  Snap.Sel163 = 0x00000182u;                         // pclk 选源 3 = xin24m
  RkgVidAv1Clks(&Snap, &G, Clk);
  Check(Clk[1].Src == RKG_VID_CLKSRC_XIN24M && Clk[1].Khz == 24000u, "pclk source 3 = xin24m 24 MHz");

  // 4. "能否为 AV1 上电"逐项：从上电组合出发，每次只破坏一项，核对项号、寄存器与读数
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 0u;
  Check(RkgVidAv1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 1u && Chk.Off == 0u && Chk.Val == 0u,
        "item 1: invalid snapshot is refused first");
  // 4a. PD_VDPU 的空闲未撤出（0x120 bit8 = 1）
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 1u;
  Snap.Repair = 0xFFFF8201u;                         // bit9 = 1：PD_VDPU 已上电
  Snap.Idle = 0x00000100u;                           // bit8 = 1：空闲请求还在
  Snap.Pwr = 0x0000FFF9u;                            // bit12 = 1：PD_AV1 断电
  Check(RkgVidAv1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x120u && Chk.Val == 0x00000100u,
        "item 2: PD_VDPU idle request still set (0x120 bit8), 0x120=0x100");
  // 4b. PD_AV1 的 pwr 位不是断电
  Snap.Idle = 0x00000000u;
  Snap.Pwr = 0x0000EFF9u;                            // bit12 清零：pwr 请求不是断电（过渡中）
  Check(RkgVidAv1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x14Cu && Chk.Val == 0x0000EFF9u,
        "item 3: PD_AV1 not off via 0x14c bit12, 0x14c=0xeff9");
  // 4c. PD_AV1 的 repair 位说已上电
  Snap.Pwr = 0x0000FFF9u;
  Snap.Repair = 0xFFFF8A01u;                         // bit11 = 1：PD_AV1 已上电
  Check(RkgVidAv1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x290u &&
        Chk.Val == 0xFFFF8A01u,
        "item 3: PD_AV1 refused via repair 0x290 bit11, 0x290=0xffff8a01");
  // 4d. GPLL 三项：模式、小数位、频率
  Snap.Repair = 0xFFFF8201u;
  Snap.GpllCon0 = 0x000000C6u;                       // GPLL 按 Linux 空闲时的读数
  Snap.GpllCon1 = 0x00000042u;
  Snap.GpllCon2 = 0xFFFF0000u;
  Snap.ModeCon0 = 0x00000540u;                       // [3:2] = 0：晶振模式
  Check(RkgVidAv1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x280u && Chk.Val == 0x00000540u,
        "item 4: GPLL refused via mode 0x280=0x540 (xin24m)");
  Snap.ModeCon0 = 0x00000544u;
  Snap.GpllCon2 = 0xFFFF0001u;                       // k 的低 16 位非 0
  Check(RkgVidAv1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Off == 0x1C8u &&
        Chk.Val == 0xFFFF0001u,
        "item 4: GPLL refused via k 0x1c8=0xffff0001");
  Snap.GpllCon2 = 0xFFFF0000u;
  Snap.GpllCon0 = 0x000000C5u;                       // m = 197：1179 MHz，不是 1188
  Check(RkgVidAv1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Off == 0x1C0u &&
        Chk.Val == 0x000000C5u,
        "item 4: GPLL refused via m 0x1c0=0xc5 (1179 MHz)");
  Snap.GpllCon0 = 0x000000C6u;
  Check(RkgVidAv1CanPowerOn(&Snap, &Chk) == 1u,
        "all four items repaired: can-power-on passes (VDPU on and out of idle, AV1 off, GPLL 1188 MHz)");

  // 5. "能否访问 AV1"逐项：从上电组合出发（它通过全部五项），每次只破坏一项，核对项号、寄存器与读数。
  //    第 5 项取 BIU 的两根线（bit1、bit4）：它们不在复位表读回掩码 RKG_VID_AV1_RST_LINES 里，本判定查四根
  //    （RKG_VID_AV1_RST_ALL），只拉 BIU 线也必须拒绝
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 1u;
  Snap.Repair = 0xFFFF8A81u;                         // bit9、bit11 = 1：PD_VDPU 与 PD_AV1 都已上电
  Snap.Idle = 0x00000000u;
  Snap.Gate44 = 0x0000FFAAu;                         // Linux 空闲时（开发板实测）：bit0、bit2 已打开
  Snap.Gate68 = 0u;
  Snap.Rst68 = 0u;
  Check(RkgVidAv1CanAccess(&Snap, &Chk) == 1u, "access setup: the on combination passes all five items");
  Snap.Idle = RKG_VID_AV1_REQ_BIT;                   // 0x120 bit9 = 1：总线还在空闲
  Check(RkgVidAv1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_PMU &&
        Chk.Off == 0x120u && Chk.Val == 0x00000200u,
        "access item 2: bus still idle (0x120 bit9), 0x120=0x200");
  Snap.Idle = 0u;
  Snap.Gate68 = 0x00000008u;                         // bit3 = 1：pclk_av1_pre 的门控关着
  Check(RkgVidAv1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x910u && Chk.Val == 0x00000008u,
        "access item 3: gate68 0x910=0x8 (one of the six AV1 gates closed)");
  Snap.Gate68 = 0u;
  Snap.Gate44 = 0x0000FFABu;                         // bit0 = 1：aclk_vdpu_root 关着
  Check(RkgVidAv1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x8B0u && Chk.Val == 0x0000FFABu,
        "access item 4: gate44 0x8b0=0xffab (aclk_vdpu_root closed)");
  Snap.Gate44 = 0x0000FFAAu;
  Snap.Rst68 = 0x00000012u;                          // BIU 两根线 bit1、bit4 = 1：复位表不查它们，本判定查四根
  Check(RkgVidAv1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 5u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0xB10u && Chk.Val == 0x00000012u,
        "access item 5: the two BIU lines a_av1_biu/p_av1_biu (bit1, bit4) are refused, 0xb10=0x12");
  Snap.Rst68 = 0u;
  // 过渡中的 CRU 组合（第三种组合）：GATE_CON(68) 半开——aclk 组的三个门控已打开、
  //   pclk 组的三个还关着，"能否访问 AV1"在第 3 项拒绝
  Snap.Gate68 = 0x00000038u;
  Check(RkgVidAv1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x910u && Chk.Val == 0x00000038u,
        "transition combination: gate68 half open (0x910=0x38) is refused at item 3");
  Snap.Gate68 = 0u;

  Section("VID-PLAT-PWR av1 seq");

  // 6. 三张表的形状与回退切片
  Check(RKG_VID_AV1_SEQ_UP_COUNT == 15u && RkgVidAv1SeqUp[0].No == 1u &&
        RkgVidAv1SeqUp[RKG_VID_AV1_SEQ_UP_COUNT - 1u].No == 8u,
        "av1 power-on table: 15 sub-steps, design steps 1..8");
  Check(RKG_VID_AV1_SEQ_DOWN_COUNT == 6u && RkgVidAv1SeqDown[0].No == 1u &&
        RkgVidAv1SeqDown[RKG_VID_AV1_SEQ_DOWN_COUNT - 1u].No == 3u,
        "av1 power-off table: 6 sub-steps, design steps 1..3");
  Check(RKG_VID_AV1_SEQ_RST_STEPS == 9u && RkgVidAv1SeqRst[0].No == 1u &&
        RkgVidAv1SeqRst[RKG_VID_AV1_SEQ_RST_STEPS - 1u].No == 6u,
        "av1 reset table: 9 sub-steps, design steps 1..6");
  Check(RkgVidAv1SeqDownFrom(1u) == 0u && RkgVidAv1SeqDownFrom(2u) == 3u && RkgVidAv1SeqDownFrom(3u) == 5u,
        "av1 rollback slices: down step 2 starts at sub-step 4, step 3 at sub-step 6");
  VidAv1CheckTable("av1 up", VidAv1UpExp, 15u, RkgVidAv1SeqUp);
  VidAv1CheckTable("av1 down", VidAv1DownExp, 6u, RkgVidAv1SeqDown);
  VidAv1CheckTable("av1 reset", VidAv1RstExp, 9u, RkgVidAv1SeqRst);

  // 7. [board] 上电成功（板冷启动 → vdec0 上电链 18 笔 → AV1 上电 5 笔，内存复位跳过）；5 笔写逐笔对照
  //    design.md 的表；写前通知只对 PMU 的两笔（第 5、8 步）；随后"能否访问 AV1"通过
  if (VidAv1Init(&Sim)) {
    Base = Sim.NWr;
    Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr - Base == 5u,
          "[board] av1 power-on after the vdec0 chain completes with 5 writes (memory reset skipped, res %u)", Res);
    VidCheckWr(&Sim, Base, VidAv1UpWr0, 5u, "av1 power-on");
    Check(Sim.Notify == 6u && Sim.Notify == VidJrnlPmu(&Sim),
          "before-write notify = the 6 PMU writes (vdec0 4 + av1 2): the driver's log-persist points");
    VidAv1SimSnap(&Sim, &Snap);
    Check(RkgVidAv1CanAccess(&Snap, &Chk) == 1u, "after the av1 chain: can-access passes");
    Check(Sim.Cru[RKG_VID_CRU_SEL163 / 4u] == 0x0002u && Sim.Cru[RKG_VID_CRU_GATE68 / 4u] == 0u &&
          (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_AV1_REPAIR_BIT) != 0u &&
          (Sim.Pmu[RKG_VID_PMU_PWR / 4u] & RKG_VID_AV1_PWR_BIT) == 0u &&
          (Sim.Pmu[RKG_VID_PMU_IDLE / 4u] & RKG_VID_AV1_REQ_BIT) == 0u,
          "state after power-on: sel 0x002, six gates open, AV1 on, bus out of idle");

    // 8. [board] 下电成功：3 笔写逐笔对照；下电后空闲请求保持（对照 vdec0）、六个门控关闭、"能否为 AV1 上电"重新通过
    Base = Sim.NWr;
    Res = RkgVidAv1SeqPowerOff(&VidSimCb, &Sim, &Fail);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr - Base == 3u, "[board] av1 power-off completes with 3 writes (res %u)",
          Res);
    VidCheckWr(&Sim, Base, VidAv1DownWr, 3u, "av1 power-off");
    Check((Sim.Pmu[RKG_VID_PMU_REQ / 4u] & RKG_VID_AV1_REQ_BIT) != 0u &&
          (Sim.Cru[RKG_VID_CRU_GATE68 / 4u] & RKG_VID_AV1_GATES) == RKG_VID_AV1_GATES,
          "after power-off: the idle request stays (like vdec0) and the six gates are closed");
    VidAv1SimSnap(&Sim, &Snap);
    Check(RkgVidAv1CanPowerOn(&Snap, &Chk) == 1u, "after power-off: can-power-on passes again");

    // 9. [board] 复位成功：4 笔写逐笔对照；复位之后两根复位线撤销、总线撤出空闲
    Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    if (Res != RKG_VID_SEQ_DONE) {
      Check(0, "setup: av1 powers on again for the reset case (res %u)", Res);
      return;
    }
    Base = Sim.NWr;
    Res = RkgVidAv1SeqReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 1u && Sim.NWr - Base == 4u, "[board] av1 reset completes with 4 writes (res %u)", Res);
    VidCheckWr(&Sim, Base, VidAv1RstWr, 4u, "av1 reset");
    Check(Sim.Delay5 == 1u, "av1 reset: one 5us delay between the hold and the release");
    Check(Sim.Cru[RKG_VID_CRU_RST68 / 4u] == 0u &&
          (Sim.Pmu[RKG_VID_PMU_IDLE / 4u] & RKG_VID_AV1_REQ_BIT) == 0u,
          "after reset: both reset lines released and the bus out of idle");
  }

  // 10. 内存仍上电的变体（0x1F8 bit20 清零，其余保持冷启动读数）：上电第 6 步的六个子步走到，7 笔写
  MemOn = VidSnapColdPmuLxCru;
  MemOn.MemStatus = 0x41EFFFFEu;                     // bit20 清零：PD_AV1 的内存仍上电（bit16、18 保持断电）
  if (VidAv1InitIn(&Sim, &MemOn)) {
    Base = Sim.NWr;
    Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr - Base == 7u,
          "av1 power-on with the memory still on runs the reset sub-steps (7 writes, res %u)", Res);
    Check(VidWrIs(&Sim, Base + 4u, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x10001000u) &&
          VidWrIs(&Sim, Base + 5u, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x10000000u),
          "memory reset: 0x1a0 writes 0x10001000 (memory off) then 0x10000000 (memory on)");
    Check(Sim.Delay20 == 1u, "memory reset delays 20us once");
  }

  // 11. 上电读回核对失败与两种回退切片：第 1～3 步失败只补下电第 3 步（1 笔），第 5～8 步失败从下电第 2 步起
  //     （断电 + 关门控，2 笔；刚上电、还没有访问者，不做空闲握手，对照 vdec0 的同一规则）
  VidAv1CaseUpCorrupt("av1 up step 1 gate68 read-back", &VidSnapColdPmuLxCru, 1u, 1u, 1u, RKG_VID_SP_CRU,
                      RKG_VID_CRU_GATE68, RKG_VID_AV1_GATES, 0x0000003Eu, 2u, 1u, RKG_VID_SP_CRU,
                      RKG_VID_CRU_GATE68, RKG_VID_AV1_GATE68_CLOSE);
  VidAv1CaseUpCorrupt("av1 up step 2 sel163 read-back", &VidSnapColdPmuLxCru, 2u, 1u, 2u, RKG_VID_SP_CRU,
                      RKG_VID_CRU_SEL163, RKG_VID_AV1_SEL163_VAL, 0x00000003u, 3u, 1u, RKG_VID_SP_CRU,
                      RKG_VID_CRU_GATE68, RKG_VID_AV1_GATE68_CLOSE);
  VidAv1CaseUpCorrupt("av1 up step 3 gate68 read-back", &VidSnapColdPmuLxCru, 3u, 1u, 3u, RKG_VID_SP_CRU,
                      RKG_VID_CRU_GATE68, 0u, 0x00000001u, 4u, 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68,
                      RKG_VID_AV1_GATE68_CLOSE);
  VidAv1CaseUpTimeout("av1 up step 7 poll repair on", RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0xFFFF8001u,
                      7u, RKG_VID_PMU_REPAIR, RKG_VID_AV1_REPAIR_BIT, 0xFFFF8001u, 6u, 2u, RKG_VID_SP_PMU,
                      RKG_VID_PMU_PWR, RKG_VID_AV1_PWR_OFF);
  VidAv1CaseUpTimeout("av1 up step 8 poll ack off", RKG_VID_SP_PMU, RKG_VID_PMU_ACK, RKG_VID_AV1_REQ_BIT,
                      8u, RKG_VID_PMU_ACK, 0u, RKG_VID_AV1_REQ_BIT, 7u, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,
                      RKG_VID_AV1_PWR_OFF);
  VidAv1CaseUpTimeout("av1 up step 8 poll idle off", RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, RKG_VID_AV1_REQ_BIT,
                      8u, RKG_VID_PMU_IDLE, 0u, RKG_VID_AV1_REQ_BIT, 7u, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,
                      RKG_VID_AV1_PWR_OFF);

  // 12. 内存复位的四个超时分支（内存仍上电的起点）：等链上电、等内存断电、等内存上电三处轮询与"链不充电"的
  //     写注入（上电写翻转成 0，repair 与 chain 都不置位）
  VidAv1CaseUpCorrupt("av1 up step 6 poll chain on", &MemOn, 4u, RKG_VID_AV1_PWR_ON, 6u, RKG_VID_SP_PMU,
                      RKG_VID_PMU_CHAIN, RKG_VID_AV1_MEM_BIT, 0xBE0500F1u, 6u, 2u, RKG_VID_SP_PMU,
                      RKG_VID_PMU_PWR, RKG_VID_AV1_PWR_OFF);
  VidAv1CaseUpCorrupt("av1 up step 6 poll mem off", &MemOn, 5u, RKG_VID_AV1_PWR_BIT, 6u, RKG_VID_SP_PMU,
                      RKG_VID_PMU_MEMSTATUS, RKG_VID_AV1_MEM_BIT, 0x41EFFFFEu, 7u, 2u, RKG_VID_SP_PMU,
                      RKG_VID_PMU_PWR, RKG_VID_AV1_PWR_OFF);
  VidAv1CaseUpCorrupt("av1 up step 6 poll mem on", &MemOn, 6u, RKG_VID_AV1_PWR_BIT, 6u, RKG_VID_SP_PMU,
                      RKG_VID_PMU_MEMSTATUS, 0u, 0x41FFFFFEu, 8u, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,
                      RKG_VID_AV1_PWR_OFF);

  // 13. 下电的三个轮询点与读回核对失败：冻结被轮询的寄存器断言 BROKEN，写止于失败步、无回退
  VidAv1CaseDownTimeout("av1 down step 1 poll ack on", RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0u,
                        1u, RKG_VID_PMU_ACK, RKG_VID_AV1_REQ_BIT, 0u, 1u);
  VidAv1CaseDownTimeout("av1 down step 1 poll idle on", RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0u,
                        1u, RKG_VID_PMU_IDLE, RKG_VID_AV1_REQ_BIT, 0u, 1u);
  VidAv1CaseDownTimeout("av1 down step 2 poll repair off", RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0xFFFF8A81u,
                        2u, RKG_VID_PMU_REPAIR, 0u, 0xFFFF8A81u, 2u);
  VidAv1CaseDownCorrupt("av1 down step 3 gate68 read-back", 3u, 1u, 3u, RKG_VID_CRU_GATE68,
                        RKG_VID_AV1_GATES, 0x0000003Eu, 3u);

  // 14. 复位的两个轮询点、两处读回核对与等撤出的两个轮询点
  VidAv1CaseRstTimeout("av1 reset step 1 poll ack on", RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0u,
                       1u, RKG_VID_PMU_ACK, RKG_VID_AV1_REQ_BIT, 0u, 2u);
  VidAv1CaseRstTimeout("av1 reset step 1 poll idle on", RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0u,
                       1u, RKG_VID_PMU_IDLE, RKG_VID_AV1_REQ_BIT, 0u, 2u);
  VidAv1CaseRstCorrupt("av1 reset step 2 rst68 read-back", 2u, 2u, RKG_VID_AV1_RST_LINES, 0u, 4u);
  VidAv1CaseRstCorrupt("av1 reset step 4 rst68 read-back", 3u, 4u, 0u, RKG_VID_AV1_RST_LINES, 5u);
  VidAv1CaseRstTimeout("av1 reset step 6 poll ack off", RKG_VID_SP_PMU, RKG_VID_PMU_ACK, RKG_VID_AV1_REQ_BIT,
                       6u, RKG_VID_PMU_ACK, 0u, RKG_VID_AV1_REQ_BIT, 4u);
  VidAv1CaseRstTimeout("av1 reset step 6 poll idle off", RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, RKG_VID_AV1_REQ_BIT,
                       6u, RKG_VID_PMU_IDLE, 0u, RKG_VID_AV1_REQ_BIT, 4u);
}

// =====================================================================================================================
// VID-PLAT-PWR vdec1 + VID-PLAT-RST vdec1（第二个解码核的电源域与时钟、复位的纯逻辑，header-only
//   video_vdec1_calc.h；后续小单的硬件入口用同一份表与执行器 RkgVidSeqRun）：
//   快照结构 RKG_VID_VDEC1_SNAP（Valid + 17 个寄存器：PMU 9 个与 vdec0 同名同义、vdec1 的 CRU 4 个、GPLL 4 个）、
//   平铺、GPLL 核对、九个门控与七根复位线的解码、"能否为 vdec1 上电"与"能否访问 vdec1"两项判定、
//   上电 17 子步 / 下电 7 子步 / 软复位 5 子步 / CRU 复位 3 子步四张步骤表与回退切片、写前通知的序列名表。
//   模拟寄存器用 VID-PLAT-PWR seq 的 VID_SIM（Space RKG_VID_SP_VDEC1 的读写是 vdec0 窗口的同一模型），
//   vdec1 用例的起点是先跑完公共段的上电表（板冷启动状态、10 笔写；公共段的表已由 VID-PLAT-PWR vdpu 核对）。
//   真实输入：PMU 取 Windows 冷启动的开发板读数（TestVidPower 同一组），GPLL 取 Linux 空闲时的读数；vdec1 专有的
//   四个 CRU 寄存器（CLKSEL_CON(93)、(94)、GATE_CON(41)、SOFTRST_CON(41)）的专有读数待开发板实测后补，
//   照"单测要使用真实输入"取两组开发板实测读数的组合：断电组合的选源取 Windows 运行中 rphys 的读数
//   （power-clock/platform.md"Windows 运行中"表：SEL93 = 0x300、SEL94 = 0xE0）、门控取 Linux 空闲时的全关
//   0x1FF、复位取同一表的 0；上电组合的门控与复位取 Windows 运行中 rphys 的 0、选源换成本驱动上电表第 2 步
//   写出的目标值。
//   覆盖：四张表逐行与手算相同、上电第 7、8 步的轮询超时、读回核对失败与两种回退切片、内存复位的三个失败分支、
//   下电的三个轮询点与读回核对、软复位与 CRU 复位的成功与失败、两项判定的逐项拒绝、
//   上电 7 笔 / 内存复位走到时 9 笔 / 下电 4 笔 / 软复位 3 笔 / CRU 复位 2 笔写的偏移与写值逐笔核对。
// =====================================================================================================================

// vdec1 步骤表期望的一行与逐行核对复用 AV1 一节的 VID_AV1_EXP 与 VidAv1CheckTable（行结构是步骤表通用的七字段）

// 上电表 17 个子步逐行对照 power-clock/design.md 的"vdec1 上电"
static const VID_AV1_EXP VidVdec1UpExp[17] = {
  { RKG_VID_SP_CRU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_CLOSE, RKG_VID_VDEC1_GATES,
    RKG_VID_VDEC1_GATES },
  { RKG_VID_SP_CRU, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_SEL93, RKG_VID_VDEC1_SEL93_WR, RKG_VID_VDEC1_SEL93_MASK,
    RKG_VID_VDEC1_SEL93_VAL },
  { RKG_VID_SP_CRU, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_SEL94, RKG_VID_VDEC1_SEL94_WR, RKG_VID_VDEC1_SEL94_MASK,
    RKG_VID_VDEC1_SEL94_VAL },
  { RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_SW, RKG_VID_VDEC1_SW_GATES,
    0u },
  { RKG_VID_SP_PMU, 4u, RKG_VID_SEQ_REC, RKG_VID_REC_VDEC1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_VDEC1_MEM_BIT, 0u },
  { RKG_VID_SP_PMU, 5u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_PWR, RKG_VID_VDEC1_PWR_ON, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, RKG_VID_REC_VDEC1, RKG_VID_PMU_CHAIN, RKG_VID_VDEC1_MEM_BIT,
    RKG_VID_VDEC1_MEM_BIT, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_DELAY, RKG_VID_REC_VDEC1, 0u, 20u, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_WRITE, RKG_VID_REC_VDEC1, RKG_VID_PMU_MEMPWR, RKG_VID_VDEC1_PWR_OFF, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, RKG_VID_REC_VDEC1, RKG_VID_PMU_MEMSTATUS, RKG_VID_VDEC1_MEM_BIT,
    RKG_VID_VDEC1_MEM_BIT, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_WRITE, RKG_VID_REC_VDEC1, RKG_VID_PMU_MEMPWR, RKG_VID_VDEC1_PWR_ON, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, RKG_VID_REC_VDEC1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_VDEC1_MEM_BIT, 0u },
  { RKG_VID_SP_PMU, 7u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_REPAIR, RKG_VID_VDEC1_REPAIR_BIT,
    RKG_VID_VDEC1_REPAIR_BIT, 0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_REQ, RKG_VID_VDEC1_REQ_REL, 0u, 0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_ACK, 0u, RKG_VID_VDEC1_REQ_BIT, 0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_IDLE, 0u, RKG_VID_VDEC1_REQ_BIT, 0u },
  { RKG_VID_SP_CRU, 9u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_OPEN, RKG_VID_VDEC1_GATES,
    0u },
};

// 下电表 7 个子步逐行对照 power-clock/design.md 的"vdec1 下电"
static const VID_AV1_EXP VidVdec1DownExp[7] = {
  { RKG_VID_SP_CRU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_SW, 0u, 0u },
  { RKG_VID_SP_PMU, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_REQ, RKG_VID_VDEC1_REQ_REQ, 0u, 0u },
  { RKG_VID_SP_PMU, 2u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_ACK, RKG_VID_VDEC1_REQ_BIT, RKG_VID_VDEC1_REQ_BIT, 0u },
  { RKG_VID_SP_PMU, 2u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_IDLE, RKG_VID_VDEC1_REQ_BIT, RKG_VID_VDEC1_REQ_BIT, 0u },
  { RKG_VID_SP_PMU, 3u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_PWR, RKG_VID_VDEC1_PWR_OFF, 0u, 0u },
  { RKG_VID_SP_PMU, 3u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_REPAIR, 0u, RKG_VID_VDEC1_REPAIR_BIT, 0u },
  { RKG_VID_SP_CRU, 4u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_CLOSE, RKG_VID_VDEC1_GATES,
    RKG_VID_VDEC1_GATES },
};

// 软复位表 5 个子步逐行对照 reset/design.md 的 vdec1 一节（写 vdec1 窗口，Space 为 RKG_VID_SP_VDEC1）
static const VID_AV1_EXP VidVdec1SoftExp[5] = {
  { RKG_VID_SP_VDEC1, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_VDEC1_RSTS, 0x00000000u, 0u, 0u },
  { RKG_VID_SP_VDEC1, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_VDEC1_SOFT, RKG_VID_VDEC1_SOFT_EN, 0u, 0u },
  { RKG_VID_SP_VDEC1, 3u, RKG_VID_SEQ_DELAY, 0u, 0u, 5u, 0u, 0u },
  { RKG_VID_SP_VDEC1, 4u, RKG_VID_SEQ_POLL, 0u, RKG_VID_VDEC1_RSTS, RKG_VID_VDEC1_SOFT_RDY,
    RKG_VID_VDEC1_SOFT_RDY, 0u },
  { RKG_VID_SP_VDEC1, 5u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_VDEC1_RSTS, 0x00000000u, 0u, 0u },
};

// CRU 复位表 3 个子步逐行对照 reset/design.md 的 vdec1 一节（拉住五根 bit2、3、6、7、8，BIU 的两根不拉）
static const VID_AV1_EXP VidVdec1CruRstExp[3] = {
  { RKG_VID_SP_CRU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_RST41, RKG_VID_VDEC1_RST41_HOLD,
    RKG_VID_VDEC1_RST_LINES, RKG_VID_VDEC1_RST_LINES },
  { RKG_VID_SP_CRU, 2u, RKG_VID_SEQ_DELAY, 0u, 0u, 5u, 0u, 0u },
  { RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_RST41, RKG_VID_VDEC1_RST41_REL,
    RKG_VID_VDEC1_RST_LINES, 0u },
};

// 上电（内存断电，板冷启动状态）期望的 7 笔写，按 design.md"vdec1 上电"表逐行。写值的推出（写使能在高 16 位）：
//   SEL93 ← 0x7FFF0204：字段到 bit14（写使能 0x7FFF），数据 bit2、bit9 是 aclk_rkvdec1_root 与 clk_rkvdec1_ca 的
//   分频字段写 1（÷2）；SEL94 ← 0x1FFF0081：字段到 bit12（0x1FFF），数据 bit0、bit7 是 clk_rkvdec1_hevc_ca 与
//   clk_rkvdec1_core 的分频字段写 1（对照 vdec0 的 SEL89 0xFFFF0204 与 SEL90 0x1FFF0041）；
//   GATE_CON(41) 的三笔写使能 0x01FF／0x003F 盖住九个门控／切换期间六个；0x14C ← 0x02000000 与 0x10C ←
//   0x00800000 的写使能分别是 bit25（pwr bit9 + 16）与 bit23（req bit7 + 16），数据为 0（上电、撤销空闲）
static const VID_WR_EXP VidVdec1UpWr0[7] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, 0x01FF01FFu },
  { 2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL93,  0x7FFF0204u },
  { 2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL94,  0x1FFF0081u },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, 0x003F0000u },
  { 5, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x02000000u },
  { 8, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00800000u },
  { 9, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, 0x01FF0000u },
};

// 下电成功期望的 4 笔写，按 design.md"vdec1 下电"表逐行
static const VID_WR_EXP VidVdec1DownWr[4] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, 0x003F0000u },
  { 2, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00800080u },
  { 3, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x02000200u },
  { 4, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, 0x01FF01FFu },
};

// 软复位成功期望的 3 笔写（写 vdec1 窗口），按 reset/design.md 的 vdec1 表逐行
static const VID_WR_EXP VidVdec1SoftWr[3] = {
  { 1, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_RSTS, 0x00000000u },
  { 2, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_SOFT, RKG_VID_VDEC1_SOFT_EN },
  { 5, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_RSTS, 0x00000000u },
};

// CRU 复位成功期望的 2 笔写：SOFTRST_CON(41) ← 0x01CC01CC 拉住五根、← 0x01CC0000 撤销
static const VID_WR_EXP VidVdec1CruRstWr[2] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_RST41, 0x01CC01CCu },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_RST41, 0x01CC0000u },
};

// vdec1 用例的起点：模拟寄存器按给定的板读数组初始化，先跑完公共段的上电表。返回 1 = 就绪（公共段以 10 笔写
//   完成）；0 = 失败（Check 已记错，调用者直接返回）
static int
VidVdec1InitIn (VID_SIM *S, const VID_SNAP_IN *In)
{
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;

  VidSimInit(S, In);
  Res = RkgVidVdpuSeqPowerOn(&VidSimCb, S, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE || S->NWr != 10u) {
    Check(0, "vdec1 setup: the common segment completes with 10 writes first (res %u, nwr %u)", Res, S->NWr);
    return 0;
  }
  return 1;
}

static int
VidVdec1Init (VID_SIM *S)
{
  return VidVdec1InitIn(S, &VidSnapColdPmuLxCru);
}

// 模拟寄存器 → vdec1 快照（GPLL 的四个寄存器按 Linux 空闲时的开发板读数，与 VidAv1SimSnap 相同）
void
VidVdec1SimSnap (const VID_SIM *S, RKG_VID_VDEC1_SNAP *Out)
{
  memset(Out, 0, sizeof(*Out));
  Out->Valid = 1u;
  Out->Req = S->Pmu[RKG_VID_PMU_REQ / 4u];
  Out->Ack = S->Pmu[RKG_VID_PMU_ACK / 4u];
  Out->Idle = S->Pmu[RKG_VID_PMU_IDLE / 4u];
  Out->Pwr = S->Pmu[RKG_VID_PMU_PWR / 4u];
  Out->Status = S->Pmu[RKG_VID_PMU_STATUS / 4u];
  Out->MemPwr = S->Pmu[RKG_VID_PMU_MEMPWR / 4u];
  Out->Chain = S->Pmu[RKG_VID_PMU_CHAIN / 4u];
  Out->MemStatus = S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u];
  Out->Repair = S->Pmu[RKG_VID_PMU_REPAIR / 4u];
  Out->Sel93 = S->Cru[RKG_VID_CRU_SEL93 / 4u];
  Out->Sel94 = S->Cru[RKG_VID_CRU_SEL94 / 4u];
  Out->Gate41 = S->Cru[RKG_VID_CRU_GATE41 / 4u];
  Out->Rst41 = S->Cru[RKG_VID_CRU_RST41 / 4u];
  Out->GpllCon0 = 0x000000C6u;
  Out->GpllCon1 = 0x00000042u;
  Out->GpllCon2 = 0xFFFF0000u;
  Out->ModeCon0 = 0x00000544u;
}

// vdec1 上电超时用例：起点跑完公共段上电表后冻结 Fr 的读数再跑 vdec1 上电；断言失败点、vdec1 段的总写数
//   （Vd1Wr，含回退）与回退首笔
static void
VidVdec1CaseUpTimeout (const char *Name, uint32_t FrSpace, uint32_t FrOff, uint32_t FrVal,
                       uint32_t ExpStep, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast,
                       uint32_t Vd1Wr, uint32_t RollWr, uint32_t RollSpace, uint32_t RollOff, uint32_t RollVal)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  uint32_t Base;

  if (!VidVdec1Init(&Sim)) {
    return;
  }
  Base = Sim.NWr;
  VidSimFreeze(&Sim, FrSpace, FrOff, FrVal);
  Res = RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_FAILED, "%s: power-on fails and the rollback completes (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == FrSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == RKG_VID_SEQ_POLLS,
        "%s: fails at step %u: %s 0x%03x expect 0x%08x last 0x%08x (%u polls)",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last,
        Fail.Polls);
  Check(Sim.NWr - Base == Vd1Wr, "%s: %u vdec1 writes total (sequence stops at the failure, then the rollback slice)",
        Name, Sim.NWr - Base);
  Check(VidWrIs(&Sim, Sim.NWr - RollWr, RollSpace, RollOff, RollVal),
        "%s: rollback starts with %s 0x%03x <= 0x%08x",
        Name, (RollSpace == RKG_VID_SP_PMU) ? "pmu" : "cru", RollOff, RollVal);
}

// vdec1 上电写注入用例：CorruptWr 是 vdec1 段的第 N 笔写（从 1 起）按 Xor 翻转。读回核对失败（Polls = 1）与
//   内存复位子步的轮询超时都走这里；这几例不能用冻结注入——冻结 0x1F8 会把第 4 步的记录读一并冻结，
//   冻结 0x1F0、0x290 会先砸中上电第 7 步的轮询点或回退里的轮询点
static void
VidVdec1CaseUpCorrupt (const char *Name, const VID_SNAP_IN *In, uint32_t CorruptWr, uint32_t Xor,
                       uint32_t ExpStep, uint32_t ExpSpace, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast,
                       uint32_t Vd1Wr, uint32_t RollWr, uint32_t RollSpace, uint32_t RollOff, uint32_t RollVal)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  uint32_t Base;

  if (!VidVdec1InitIn(&Sim, In)) {
    return;
  }
  Base = Sim.NWr;
  Sim.CorruptWr = Base + CorruptWr;
  Sim.CorruptXor = Xor;
  Res = RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Res == RKG_VID_SEQ_FAILED, "%s: power-on fails and the rollback completes (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == ExpSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == ((ExpSpace == RKG_VID_SP_CRU) ? 1u : RKG_VID_SEQ_POLLS),
        "%s: fails at step %u: %s 0x%03x expect 0x%08x last 0x%08x (%u polls)",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last,
        Fail.Polls);
  Check(Sim.NWr - Base == Vd1Wr, "%s: %u vdec1 writes total", Name, Sim.NWr - Base);
  Check(VidWrIs(&Sim, Sim.NWr - RollWr, RollSpace, RollOff, RollVal),
        "%s: rollback starts with %s 0x%03x <= 0x%08x",
        Name, (RollSpace == RKG_VID_SP_PMU) ? "pmu" : "cru", RollOff, RollVal);
}

// vdec1 下电超时用例：起点跑完公共段与 vdec1 的上电后冻结 Fr 的读数跑 vdec1 下电；断言 BROKEN（下电任一步
//   失败不再继续）与"下电段写止于失败步"（DownWr 含失败步的那一笔）
static void
VidVdec1CaseDownTimeout (const char *Name, uint32_t FrSpace, uint32_t FrOff, uint32_t FrVal,
                         uint32_t ExpStep, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast, uint32_t DownWr)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  uint32_t Base;
  int Ok;

  if (!VidVdec1Init(&Sim)) {
    return;
  }
  Res = RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Ok = (Res == RKG_VID_SEQ_DONE);
  Check(Ok, "%s: setup vdec1 power-on completes (res %u)", Name, Res);
  if (!Ok) {
    return;
  }
  Base = Sim.NWr;
  VidSimFreeze(&Sim, FrSpace, FrOff, FrVal);
  Res = RkgVidVdec1SeqPowerOff(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_SEQ_BROKEN, "%s: power-off stops and reports broken (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == FrSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == RKG_VID_SEQ_POLLS,
        "%s: fails at down step %u: %s 0x%03x expect 0x%08x last 0x%08x (%u polls)",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last,
        Fail.Polls);
  Check(Sim.NWr - Base == DownWr, "%s: writes stop at %u, no rollback after a failed power-off", Name,
        Sim.NWr - Base);
}

// vdec1 下电写注入用例（下电第 4 步的读回核对）：CorruptDownWr 是下电段的第 N 笔写（从 1 起）
static void
VidVdec1CaseDownCorrupt (const char *Name, uint32_t CorruptDownWr, uint32_t Xor, uint32_t ExpStep, uint32_t ExpOff,
                         uint32_t ExpExpect, uint32_t ExpLast, uint32_t DownWr)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  uint32_t Base;
  int Ok;

  if (!VidVdec1Init(&Sim)) {
    return;
  }
  Res = RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Ok = (Res == RKG_VID_SEQ_DONE);
  Check(Ok, "%s: setup vdec1 power-on completes (res %u)", Name, Res);
  if (!Ok) {
    return;
  }
  Base = Sim.NWr;
  Sim.CorruptWr = Base + CorruptDownWr;
  Sim.CorruptXor = Xor;
  Res = RkgVidVdec1SeqPowerOff(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_SEQ_BROKEN, "%s: power-off stops and reports broken (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == RKG_VID_SP_CRU && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == 1u,
        "%s: fails at down step %u: cru 0x%03x expect 0x%08x last 0x%08x (1 poll)",
        Name, Fail.Step, Fail.Off, Fail.Expect, Fail.Last);
  Check(Sim.NWr - Base == DownWr, "%s: writes stop at %u", Name, Sim.NWr - Base);
}

// vdec1 CRU 复位写注入用例（第 1、3 步的读回核对）：CorruptRstWr 是复位段的第 N 笔写（从 1 起）；Xor 取 0x1CC，
//   翻转掩码内的复位位。两种失败都补一笔撤销（RkgVidVdec1SeqCruReset 的失败处理），不留复位线拉着
static void
VidVdec1CaseCruRstCorrupt (const char *Name, uint32_t CorruptRstWr, uint32_t ExpStep, uint32_t ExpExpect,
                           uint32_t ExpLast, uint32_t RstWr)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Res;
  uint32_t Base;
  int Ok;

  if (!VidVdec1Init(&Sim)) {
    return;
  }
  Res = RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Ok = (Res == RKG_VID_SEQ_DONE);
  Check(Ok, "%s: setup vdec1 power-on completes (res %u)", Name, Res);
  if (!Ok) {
    return;
  }
  Base = Sim.NWr;
  Sim.CorruptWr = Base + CorruptRstWr;
  Sim.CorruptXor = RKG_VID_VDEC1_RST_LINES;
  Res = RkgVidVdec1SeqCruReset(&VidSimCb, &Sim, &Fail);
  Check(Res == 0u, "%s: the reset sequence reports the failure (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == RKG_VID_SP_CRU && Fail.Off == RKG_VID_CRU_RST41 &&
        Fail.Expect == ExpExpect && Fail.Last == ExpLast && Fail.Polls == 1u,
        "%s: fails at step %u: cru 0x%03x expect 0x%08x last 0x%08x (1 poll)",
        Name, Fail.Step, Fail.Off, Fail.Expect, Fail.Last);
  Check(Sim.NWr - Base == RstWr, "%s: %u reset writes total (the release-on-failure write included)", Name,
        Sim.NWr - Base);
  Check(Sim.Cru[RKG_VID_CRU_RST41 / 4u] == 0u,
        "%s: the release-on-failure write puts the five reset lines back to 0 (the unit is not left held)", Name);
}

void
TestVidVdec1 (void)
{
  VID_SNAP_IN MemOn;
  VID_SIM Sim;
  RKG_VID_VDEC1_SNAP Snap;
  RKG_VID_GPLL G;
  RKG_VID_CHK Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t Flat[RKG_VID_VDEC1_SNAP_REGS];
  uint32_t *P;
  uint32_t Bad;
  uint32_t Res;
  uint32_t Base;
  uint32_t I;

  Section("VID-PLAT-PWR vdec1");

  // 1. 快照结构：Valid + 17 个寄存器（PMU 9、CRU 4、GPLL 4），平铺顺序与声明顺序一致
  Check(sizeof(RKG_VID_VDEC1_SNAP) == 72u && offsetof(RKG_VID_VDEC1_SNAP, Sel93) == 40u &&
        offsetof(RKG_VID_VDEC1_SNAP, Sel94) == 44u && offsetof(RKG_VID_VDEC1_SNAP, Gate41) == 48u &&
        offsetof(RKG_VID_VDEC1_SNAP, Rst41) == 52u && offsetof(RKG_VID_VDEC1_SNAP, GpllCon0) == 56u,
        "vdec1 snapshot struct: Valid + 17 registers in the fixed order (pmu 9, cru 4, gpll 4)");
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 1u;
  P = &Snap.Req;
  for (I = 0u; I < RKG_VID_VDEC1_SNAP_REGS; I++) {
    P[I] = (I + 1u) * 0x01000000u;                   // 17 个寄存器各填一个可识别的值
  }
  RkgVidVdec1SnapFlatten(&Snap, Flat);
  Bad = 0u;
  for (I = 0u; I < RKG_VID_VDEC1_SNAP_REGS; I++) {
    if (Flat[I] != (I + 1u) * 0x01000000u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "vdec1 snapshot flatten: the 17 registers keep the declaration order (%u mismatches)", Bad);

  // 2. [board] 断电组合（PMU 取冷启动读数；SEL93 = 0x300 与 SEL94 = 0xE0 是 Windows 运行中 rphys 的读数，
  //    GATE41 = 0x1FF 是 Linux 空闲时的读数，RST41 = 0 是 Windows 运行中 rphys 的读数）：九个门控关闭、
  //    七根复位线撤销；GPLL 1188 MHz；"能否为 vdec1 上电"在项 2 拒绝（PD_VDPU 还没上电），"能否访问 vdec1"
  //    在项 1 拒绝。
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 1u;
  Snap.Req = 0x00000000u;                            // 开发板实测（Windows 冷启动）
  Snap.Ack = 0x00000FFFu;
  Snap.Idle = 0x00000FFFu;
  Snap.Pwr = 0x0000FFF9u;
  Snap.Status = 0x0000FFF9u;
  Snap.Chain = 0xBE0000F1u;
  Snap.MemStatus = 0x41FFFF0Eu;
  Snap.Repair = 0xFFFF8001u;
  Snap.Sel93 = 0x00000300u;                          // 开发板实测（Windows 运行中 rphys）
  Snap.Sel94 = 0x000000E0u;                          // 开发板实测（Windows 运行中 rphys）
  Snap.Gate41 = 0x000001FFu;                         // 开发板实测（Linux 空闲时）：九个门控全关
  Snap.Rst41 = 0x00000000u;                          // 开发板实测（Windows 运行中 rphys）：没有复位线拉着
  Snap.GpllCon0 = 0x000000C6u;                       // GPLL 按 Linux 空闲时的读数（开发板实测）
  Snap.GpllCon1 = 0x00000042u;
  Snap.GpllCon2 = 0xFFFF0000u;
  Snap.ModeCon0 = 0x00000544u;
  RkgVidVdec1Gpll(&Snap, &G);
  Check(G.Khz == 1188000u && G.Mode == 1u && G.Ok == 1u,
        "vdec1 snapshot GPLL 0xc6/0x42/0xffff0000 mode 0x544: 1188 MHz in PLL mode, check ok");
  Bad = 0u;
  for (I = 0u; I < 9u; I++) {
    if (RkgVidVdec1GateOn(&Snap, I) != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "off combination: the nine gates of GATE_CON(41) are all closed");
  Bad = 0u;
  for (I = 0u; I < 7u; I++) {
    if (RkgVidVdec1RstHeld(&Snap, I) != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "off combination: the seven reset lines of SOFTRST_CON(41) are all released");
  Check(RkgVidVdec1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_PMU &&
        Chk.Off == 0x290u && Chk.Val == 0xFFFF8001u,
        "off combination: power-on check refused at item 2 (PD_VDPU off), 0x290=0xffff8001");
  Check(RkgVidVdec1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 1u && Chk.Off == 0x290u &&
        Chk.Val == 0xFFFF8001u,
        "off combination: access check refused at item 1 (PD_RKVDEC1 off)");

  // 3. [board] 公共段已上电的组合（冷启动读数换 PD_VDPU 的两位：0x290 bit9 置 1、0x120 bit8 清 0——公共段
  //    上电表第 7、8 步写出的状态；0x120 bit7 保持 1：PD_RKVDEC1 还没上电）：目标组合通过"能否为 vdec1 上电"。
  Snap.Gate41 = 0u;                                  // 开发板实测（Windows 运行中 rphys）：九个门控都未关闭
  Snap.Repair = 0xFFFF8201u;                         // bit9（PD_VDPU）为 1：公共段已上电
  Snap.Idle = 0x00000EFFu;                           // bit8 清 0（公共段撤销空闲）
  Check(RkgVidVdec1CanPowerOn(&Snap, &Chk) == 1u,
        "common-segment-on combination: power-on check passes (PD_VDPU on and out of idle, PD_RKVDEC1 off, "
        "GPLL 1188 MHz)");

  // 4. "能否为 vdec1 上电"逐项：从上电组合出发，每次只破坏一项，核对项号、寄存器与读数
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 0u;
  Check(RkgVidVdec1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 1u && Chk.Off == 0u && Chk.Val == 0u,
        "item 1: invalid snapshot is refused first");
  // 4a. PD_VDPU 的空闲未撤出（0x120 bit8 = 1）
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 1u;
  Snap.Repair = 0xFFFF8201u;                         // bit9 = 1：PD_VDPU 已上电
  Snap.Idle = 0x00000100u;                           // bit8 = 1：空闲请求还在
  Snap.Pwr = 0x0000FFF9u;                            // bit9 = 1：PD_RKVDEC1 断电
  Check(RkgVidVdec1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x120u && Chk.Val == 0x00000100u,
        "item 2: PD_VDPU idle request still set (0x120 bit8), 0x120=0x100");
  // 4b. PD_RKVDEC1 的 pwr 位不是断电
  Snap.Idle = 0x00000000u;
  Snap.Pwr = 0x0000EDF9u;                            // bit9 清零：pwr 请求不是断电（过渡中）
  Check(RkgVidVdec1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x14Cu && Chk.Val == 0x0000EDF9u,
        "item 3: PD_RKVDEC1 not off via 0x14c bit9, 0x14c=0xedf9");
  // 4c. PD_RKVDEC1 的 repair 位说已上电
  Snap.Pwr = 0x0000FFF9u;
  Snap.Repair = 0xFFFF8301u;                         // bit8 = 1：PD_RKVDEC1 已上电
  Check(RkgVidVdec1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x290u &&
        Chk.Val == 0xFFFF8301u,
        "item 3: PD_RKVDEC1 refused via repair 0x290 bit8, 0x290=0xffff8301");
  // 4d. GPLL 三项：模式、小数位、频率
  Snap.Repair = 0xFFFF8201u;
  Snap.GpllCon0 = 0x000000C6u;                       // GPLL 按 Linux 空闲时的读数
  Snap.GpllCon1 = 0x00000042u;
  Snap.GpllCon2 = 0xFFFF0000u;
  Snap.ModeCon0 = 0x00000540u;                       // [3:2] = 0：晶振模式
  Check(RkgVidVdec1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x280u && Chk.Val == 0x00000540u,
        "item 4: GPLL refused via mode 0x280=0x540 (xin24m)");
  Snap.ModeCon0 = 0x00000544u;
  Snap.GpllCon2 = 0xFFFF0001u;                       // k 的低 16 位非 0
  Check(RkgVidVdec1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Off == 0x1C8u &&
        Chk.Val == 0xFFFF0001u,
        "item 4: GPLL refused via k 0x1c8=0xffff0001");
  Snap.GpllCon2 = 0xFFFF0000u;
  Snap.GpllCon0 = 0x000000C5u;                       // m = 197：1179 MHz，不是 1188
  Check(RkgVidVdec1CanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Off == 0x1C0u &&
        Chk.Val == 0x000000C5u,
        "item 4: GPLL refused via m 0x1c0=0xc5 (1179 MHz)");
  Snap.GpllCon0 = 0x000000C6u;
  Check(RkgVidVdec1CanPowerOn(&Snap, &Chk) == 1u,
        "all four items repaired: can-power-on passes (VDPU on and out of idle, PD_RKVDEC1 off, GPLL 1188 MHz)");

  // 5. "能否访问 vdec1"逐项：从上电后的快照出发（它通过全部四项），每次只破坏一项，核对项号、寄存器与读数。
  //    第 4 项取 BIU 的两根线（bit4、bit5）：它们不在复位表读回掩码 RKG_VID_VDEC1_RST_LINES 里，本判定查七根
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 1u;
  Snap.Repair = 0xFFFF8301u;                         // bit8（PD_RKVDEC1）与 bit9（PD_VDPU）为 1：两个域都上电
  Snap.Idle = 0x00000000u;
  Snap.Gate41 = 0u;
  Snap.Rst41 = 0u;
  Check(RkgVidVdec1CanAccess(&Snap, &Chk) == 1u, "access setup: the on combination passes all four items");
  Snap.Idle = RKG_VID_VDEC1_REQ_BIT;                 // 0x120 bit7 = 1：总线还在空闲
  Check(RkgVidVdec1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_PMU &&
        Chk.Off == 0x120u && Chk.Val == 0x00000080u,
        "access item 2: bus still idle (0x120 bit7), 0x120=0x80");
  Snap.Idle = 0u;
  Snap.Gate41 = 0x00000001u;                         // bit0 = 1：hclk_rkvdec1_root 的门控关着
  Check(RkgVidVdec1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x8A4u && Chk.Val == 0x00000001u,
        "access item 3: gate41 0x8a4=0x1 (one of the nine vdec1 gates closed)");
  Snap.Gate41 = 0x000001FFu;                         // 九个全关也拒绝（写出整个掩码）
  Check(RkgVidVdec1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Val == 0x000001FFu,
        "access item 3: gate41 0x8a4=0x1ff (all nine vdec1 gates closed)");
  Snap.Gate41 = 0u;
  Snap.Rst41 = 0x00000030u;                          // BIU 两根线 bit4、bit5 = 1：复位表不拉它们，本判定查七根
  Check(RkgVidVdec1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0xAA4u && Chk.Val == 0x00000030u,
        "access item 4: the two BIU lines h_rkvdec1_biu/a_rkvdec1_biu (bit4, bit5) are refused, 0xaa4=0x30");
  Snap.Rst41 = 0u;
  Snap.Repair = 0xFFFF8201u;                         // bit8 清 0：PD_RKVDEC1 未上电
  Check(RkgVidVdec1CanAccess(&Snap, &Chk) == 0u && Chk.Item == 1u && Chk.Off == 0x290u &&
        Chk.Val == 0xFFFF8201u,
        "access item 1: PD_RKVDEC1 off (0x290 bit8), 0x290=0xffff8201");
  Snap.Repair = 0xFFFF8301u;
  Check(RkgVidVdec1CanAccess(&Snap, &Chk) == 1u, "access setup again: the on combination passes all four items");

  Section("VID-PLAT-PWR vdec1 seq");

  // 6. 四张表的形状、回退切片与写前通知的序列名
  Check(RKG_VID_VDEC1_SEQ_UP_COUNT == 17u && RkgVidVdec1SeqUp[0].No == 1u &&
        RkgVidVdec1SeqUp[RKG_VID_VDEC1_SEQ_UP_COUNT - 1u].No == 9u,
        "vdec1 power-on table: 17 sub-steps, design steps 1..9");
  Check(RKG_VID_VDEC1_SEQ_DOWN_COUNT == 7u && RkgVidVdec1SeqDown[0].No == 1u &&
        RkgVidVdec1SeqDown[RKG_VID_VDEC1_SEQ_DOWN_COUNT - 1u].No == 4u,
        "vdec1 power-off table: 7 sub-steps, design steps 1..4");
  Check(RKG_VID_VDEC1_SOFT_RST_STEPS == 5u && RkgVidVdec1SeqSoftRst[0].No == 1u &&
        RkgVidVdec1SeqSoftRst[RKG_VID_VDEC1_SOFT_RST_STEPS - 1u].No == 5u,
        "vdec1 soft reset table: 5 sub-steps, design steps 1..5");
  Check(RKG_VID_VDEC1_CRU_RST_STEPS == 3u && RkgVidVdec1SeqCruRst[0].No == 1u &&
        RkgVidVdec1SeqCruRst[RKG_VID_VDEC1_CRU_RST_STEPS - 1u].No == 3u,
        "vdec1 cru reset table: 3 sub-steps, design steps 1..3");
  Check(RkgVidVdec1SeqDownFrom(1u) == 0u && RkgVidVdec1SeqDownFrom(3u) == 4u && RkgVidVdec1SeqDownFrom(4u) == 6u,
        "vdec1 rollback slices: down step 3 starts at sub-step 5, step 4 at sub-step 7");
  VidAv1CheckTable("vdec1 up", VidVdec1UpExp, 17u, RkgVidVdec1SeqUp);
  VidAv1CheckTable("vdec1 down", VidVdec1DownExp, 7u, RkgVidVdec1SeqDown);
  VidAv1CheckTable("vdec1 soft reset", VidVdec1SoftExp, 5u, RkgVidVdec1SeqSoftRst);
  VidAv1CheckTable("vdec1 cru reset", VidVdec1CruRstExp, 3u, RkgVidVdec1SeqCruRst);
  Check(strcmp(RkgVidSeqStepName(RkgVidVdec1SeqNames, RKG_VID_VDEC1_SEQ_NAMES, &RkgVidVdec1SeqDown[0], 1u,
                 "vdec1-power-on"), "vdec1-rollback") == 0 &&
        strcmp(RkgVidSeqStepName(RkgVidVdec1SeqNames, RKG_VID_VDEC1_SEQ_NAMES, &RkgVidVdec1SeqDown[0], 0u,
                 "vdec1-power-off"), "vdec1-power-off") == 0 &&
        strcmp(RkgVidSeqStepName(RkgVidVdec1SeqNames, RKG_VID_VDEC1_SEQ_NAMES, &RkgVidVdec1SeqUp[0], 1u,
                 "vdec1-power-on"), "vdec1-power-on") == 0,
        "vdec1 step names: the power-off table is \"vdec1-rollback\" while powering on, the context name otherwise");

  // 7. [board] 上电成功（板冷启动 → 公共段上电表 10 笔 → vdec1 上电表 7 笔，内存复位跳过）；7 笔写逐笔对照
  //    design.md 的表；写前通知只对 PMU 的两笔（第 5、8 步）；随后"能否访问 vdec1"通过
  if (VidVdec1Init(&Sim)) {
    Base = Sim.NWr;
    Res = RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr - Base == 7u,
          "[board] vdec1 power-on after the common segment completes with 7 writes (memory reset skipped, res %u)",
          Res);
    VidCheckWr(&Sim, Base, VidVdec1UpWr0, 7u, "vdec1 power-on");
    Check(Sim.Notify == 4u && Sim.Notify == VidJrnlPmu(&Sim),
          "before-write notify = the 4 PMU writes (common segment 2 + vdec1 2): the driver's log-persist points");
    Check(Sim.Delay20 == 0u && Sim.Delay1 == 0u,
          "no delay: the memory-reset sub-steps are skipped and every poll matches on the first read");
    VidVdec1SimSnap(&Sim, &Snap);
    Check(RkgVidVdec1CanAccess(&Snap, &Chk) == 1u, "after the vdec1 table: can-access passes");
    Check(Sim.Cru[RKG_VID_CRU_SEL93 / 4u] == 0x0204u && Sim.Cru[RKG_VID_CRU_SEL94 / 4u] == 0x0081u &&
          Sim.Cru[RKG_VID_CRU_GATE41 / 4u] == 0u &&
          (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_VDEC1_REPAIR_BIT) != 0u &&
          (Sim.Pmu[RKG_VID_PMU_PWR / 4u] & RKG_VID_VDEC1_PWR_BIT) == 0u &&
          (Sim.Pmu[RKG_VID_PMU_IDLE / 4u] & RKG_VID_VDEC1_REQ_BIT) == 0u,
          "state after power-on: sel93 0x204, sel94 0x081, nine gates open, PD_RKVDEC1 on, bus out of idle");

    // 8. [board] 下电成功：4 笔写逐笔对照；下电后空闲请求保持（对照 vdec0）、九个门控关闭、
    //    "能否为 vdec1 上电"重新通过
    Base = Sim.NWr;
    Res = RkgVidVdec1SeqPowerOff(&VidSimCb, &Sim, &Fail);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr - Base == 4u,
          "[board] vdec1 power-off completes with 4 writes (res %u)", Res);
    VidCheckWr(&Sim, Base, VidVdec1DownWr, 4u, "vdec1 power-off");
    Check((Sim.Pmu[RKG_VID_PMU_REQ / 4u] & RKG_VID_VDEC1_REQ_BIT) != 0u &&
          (Sim.Cru[RKG_VID_CRU_GATE41 / 4u] & RKG_VID_VDEC1_GATES) == RKG_VID_VDEC1_GATES,
          "after power-off: the idle request stays (like vdec0) and the nine gates are closed");
    VidVdec1SimSnap(&Sim, &Snap);
    Check(RkgVidVdec1CanPowerOn(&Snap, &Chk) == 1u, "after power-off: can-power-on passes again");

    // 9. [board] 软复位成功：3 笔写（vdec1 窗口的 0x480 与 0x12C），拉住与撤销之间没有 CRU 写；就绪位在表末尾清掉
    Base = Sim.NWr;
    Res = RkgVidVdec1SeqSoftReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 1u && Sim.NWr - Base == 3u, "[board] vdec1 soft reset completes with 3 writes (res %u)", Res);
    VidCheckWr(&Sim, Base, VidVdec1SoftWr, 3u, "vdec1 soft reset");
    Check(Sim.Delay5 == 1u, "vdec1 soft reset: one 5us delay before the ready poll");
    Check(Sim.Vd1[RKG_VID_VDEC1_RSTS / 4u] == 0u && Sim.Vd1[RKG_VID_VDEC1_SOFT / 4u] == RKG_VID_VDEC1_SOFT_EN,
          "state after soft reset: 0x480 back to 0, the soft-reset start bit stays in 0x12c");

    // 10. [board] CRU 复位成功：2 笔写（SOFTRST_CON(41) ← 0x01CC01CC 拉住五根、← 0x01CC0000 撤销）；复位线回 0
    Base = Sim.NWr;
    Res = RkgVidVdec1SeqCruReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 1u && Sim.NWr - Base == 2u, "[board] vdec1 cru reset completes with 2 writes (res %u)", Res);
    VidCheckWr(&Sim, Base, VidVdec1CruRstWr, 2u, "vdec1 cru reset");
    Check(Sim.Delay5 == 2u, "vdec1 cru reset: one more 5us delay between the hold and the release");
    Check(Sim.Cru[RKG_VID_CRU_RST41 / 4u] == 0u, "after the cru reset: the five reset lines are released");
  }

  // 11. 内存仍上电的变体（0x1F8 bit17 清零，其余保持冷启动读数）：上电第 6 步的六个子步走到，9 笔写
  MemOn = VidSnapColdPmuLxCru;
  MemOn.MemStatus = 0x41FDFF0Eu;                     // bit17 清零：PD_RKVDEC1 的内存仍上电（bit16、18 保持断电）
  if (VidVdec1InitIn(&Sim, &MemOn)) {
    Base = Sim.NWr;
    Res = RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr - Base == 9u,
          "vdec1 power-on with the memory still on runs the reset sub-steps (9 writes, res %u)", Res);
    Check(VidWrIs(&Sim, Base + 5u, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x02000200u) &&
          VidWrIs(&Sim, Base + 6u, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x02000000u),
          "memory reset: 0x1a0 writes 0x02000200 (memory off) then 0x02000000 (memory on)");
    Check(Sim.Delay20 == 1u, "memory reset delays 20us once");
  }

  // 12. 上电读回核对失败与两种回退切片：第 1～3 步失败只补下电第 4 步（关门控，1 笔），第 5～9 步失败从下电
  //     第 3 步起（断电 + 关门控，2 笔；刚上电、还没有访问者，不做空闲握手，对照 vdec0 段与 AV1 的同一规则）
  VidVdec1CaseUpCorrupt("vdec1 up step 1 gate41 read-back", &VidSnapColdPmuLxCru, 1u, 1u, 1u, RKG_VID_SP_CRU,
                        RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATES, 0x000001FEu, 2u, 1u, RKG_VID_SP_CRU,
                        RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_CLOSE);
  VidVdec1CaseUpCorrupt("vdec1 up step 2 sel93 read-back", &VidSnapColdPmuLxCru, 2u, 1u, 2u, RKG_VID_SP_CRU,
                        RKG_VID_CRU_SEL93, RKG_VID_VDEC1_SEL93_VAL, 0x00000205u, 3u, 1u, RKG_VID_SP_CRU,
                        RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_CLOSE);
  VidVdec1CaseUpCorrupt("vdec1 up step 2 sel94 read-back", &VidSnapColdPmuLxCru, 3u, 1u, 2u, RKG_VID_SP_CRU,
                        RKG_VID_CRU_SEL94, RKG_VID_VDEC1_SEL94_VAL, 0x00000080u, 4u, 1u, RKG_VID_SP_CRU,
                        RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_CLOSE);
  VidVdec1CaseUpCorrupt("vdec1 up step 3 gate41 read-back", &VidSnapColdPmuLxCru, 4u, 1u, 3u, RKG_VID_SP_CRU,
                        RKG_VID_CRU_GATE41, 0u, 0x00000001u, 5u, 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41,
                        RKG_VID_VDEC1_GATE41_CLOSE);
  VidVdec1CaseUpTimeout("vdec1 up step 7 poll repair on", RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0xFFFF8001u,
                        7u, RKG_VID_PMU_REPAIR, RKG_VID_VDEC1_REPAIR_BIT, 0xFFFF8001u, 7u, 2u, RKG_VID_SP_PMU,
                        RKG_VID_PMU_PWR, RKG_VID_VDEC1_PWR_OFF);
  VidVdec1CaseUpTimeout("vdec1 up step 8 poll ack off", RKG_VID_SP_PMU, RKG_VID_PMU_ACK, RKG_VID_VDEC1_REQ_BIT,
                        8u, RKG_VID_PMU_ACK, 0u, RKG_VID_VDEC1_REQ_BIT, 8u, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,
                        RKG_VID_VDEC1_PWR_OFF);
  VidVdec1CaseUpTimeout("vdec1 up step 8 poll idle off", RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, RKG_VID_VDEC1_REQ_BIT,
                        8u, RKG_VID_PMU_IDLE, 0u, RKG_VID_VDEC1_REQ_BIT, 8u, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,
                        RKG_VID_VDEC1_PWR_OFF);

  // 13. 内存复位的三个失败分支（内存仍上电的起点）：写使能翻转（"链不充电"）与两处内存轮询的超时
  VidVdec1CaseUpCorrupt("vdec1 up step 6 poll chain on", &MemOn, 5u, RKG_VID_VDEC1_PWR_ON, 6u, RKG_VID_SP_PMU,
                        RKG_VID_PMU_CHAIN, RKG_VID_VDEC1_MEM_BIT, 0xBE0400F1u, 7u, 2u, RKG_VID_SP_PMU,
                        RKG_VID_PMU_PWR, RKG_VID_VDEC1_PWR_OFF);
  VidVdec1CaseUpCorrupt("vdec1 up step 6 poll mem off", &MemOn, 6u, RKG_VID_VDEC1_PWR_BIT, 6u, RKG_VID_SP_PMU,
                        RKG_VID_PMU_MEMSTATUS, RKG_VID_VDEC1_MEM_BIT, 0x41FDFF0Eu, 8u, 2u, RKG_VID_SP_PMU,
                        RKG_VID_PMU_PWR, RKG_VID_VDEC1_PWR_OFF);
  VidVdec1CaseUpCorrupt("vdec1 up step 6 poll mem on", &MemOn, 7u, RKG_VID_VDEC1_PWR_BIT, 6u, RKG_VID_SP_PMU,
                        RKG_VID_PMU_MEMSTATUS, 0u, 0x41FFFF0Eu, 9u, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,
                        RKG_VID_VDEC1_PWR_OFF);

  // 14. 下电的三个轮询点与读回核对失败：冻结被轮询的寄存器断言 BROKEN，写止于失败步、无回退
  VidVdec1CaseDownTimeout("vdec1 down step 2 poll ack on", RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0u,
                          2u, RKG_VID_PMU_ACK, RKG_VID_VDEC1_REQ_BIT, 0u, 2u);
  VidVdec1CaseDownTimeout("vdec1 down step 2 poll idle on", RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0u,
                          2u, RKG_VID_PMU_IDLE, RKG_VID_VDEC1_REQ_BIT, 0u, 2u);
  VidVdec1CaseDownTimeout("vdec1 down step 3 poll repair off", RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0xFFFF8301u,
                          3u, RKG_VID_PMU_REPAIR, 0u, 0xFFFF8301u, 3u);
  VidVdec1CaseDownCorrupt("vdec1 down step 4 gate41 read-back", 4u, 1u, 4u, RKG_VID_CRU_GATE41,
                          RKG_VID_VDEC1_GATES, 0x000001FEu, 4u);

  // 15. 上电第 1 步的 GATE_CON(41) 读回被冻结在 0：上电失败在它，回退的下电第 4 步的同一笔写也失败——
  //     回退也失败，记"失效"
  if (VidVdec1Init(&Sim)) {
    VidSimFreeze(&Sim, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, 0u);
    Res = RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_BROKEN && Roll.Step == 4u && Roll.Space == RKG_VID_SP_CRU &&
          Roll.Off == RKG_VID_CRU_GATE41 && Roll.Expect == 0x01FFu && Roll.Last == 0u && Roll.Polls == 1u,
          "a frozen GATE_CON(41) read breaks the rollback too: broken at down step 4 (res %u)", Res);
    Check(Sim.NWr == 10u + 2u,
          "12 writes: the common segment's 10, up step 1's gate write, then the rollback's same write");
  }

  Section("VID-PLAT-RST vdec1");

  // 16. 软复位等不到就绪位（冻结 0x480 的读数）：失败在表内第 4 步，第 5 步不执行
  if (VidVdec1Init(&Sim)) {
    if (RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll) == RKG_VID_SEQ_DONE) {
      Base = Sim.NWr;
      VidSimFreeze(&Sim, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_RSTS, 0u);
      Res = RkgVidVdec1SeqSoftReset(&VidSimCb, &Sim, &Fail);
      Check(Res == 0u && Fail.Step == 4u && Fail.Space == RKG_VID_SP_VDEC1 && Fail.Off == RKG_VID_VDEC1_RSTS &&
            Fail.Expect == RKG_VID_VDEC1_SOFT_RDY && Fail.Last == 0u && Fail.Polls == RKG_VID_SEQ_POLLS,
            "soft reset times out waiting for the ready bit (0x480 bit9): fails at step 4 (%u polls)", Fail.Polls);
      Check(Sim.NWr - Base == 2u,
            "writes stop at step 2: the ready poll never passes, the final clear is not written");
    } else {
      Check(0, "soft reset timeout setup: vdec1 powers on");
    }

    // 17. CRU 复位的两处读回核对失败：拉住读回失败与撤销读回失败都补一笔撤销，五根回到 0
    //     （拉住失败时表停在第一步：拉住 + 撤销共 2 笔；撤销失败时表走了两步：拉住 + 撤销 + 补的撤销共 3 笔）
    VidVdec1CaseCruRstCorrupt("vdec1 cru reset step 1 hold read-back", 1u, 1u, RKG_VID_VDEC1_RST_LINES,
                              0x00000000u, 2u);
    VidVdec1CaseCruRstCorrupt("vdec1 cru reset step 3 release read-back", 2u, 3u, 0u, 0x000001CCu, 3u);
  }
}

// 复位入口 RkgVidVdec1Reset 的寄存器一段（video_vdec1_hw.c 的第 1、2 段）的模拟：软复位表 → 按 RkgVidVdec1ResetPlan
//   决定是否接 CRU 复位表。Done 回 RKG_VID_VDEC1_DONE_* 的组合。返回 1 = 执行的各段都完成；0 = CRU 复位表失败
static uint32_t
VidVdec1RstSim (VID_SIM *S, uint32_t Mode, uint32_t *Done)
{
  RKG_VID_SEQ_FAIL   Fail;
  RKG_VID_RESET_PLAN Plan;
  uint32_t           SoftOk;

  *Done = 0u;
  memset(&Fail, 0, sizeof(Fail));
  SoftOk = RkgVidVdec1SeqSoftReset(&VidSimCb, S, &Fail);
  if (SoftOk != 0u) {
    *Done |= RKG_VID_VDEC1_DONE_SOFT;
  }
  Plan = RkgVidVdec1ResetPlan(SoftOk, Mode);
  if (Plan.Hard == 0u) {
    return 1u;
  }
  memset(&Fail, 0, sizeof(Fail));
  if (RkgVidVdec1SeqCruReset(&VidSimCb, S, &Fail) == 0u) {
    return 0u;
  }
  *Done |= RKG_VID_VDEC1_DONE_CRU;
  return 1u;
}

// vdec1 复位入口的两种用途：上电链与探测模式 2（单元刚上电）只做软复位，等不到就绪位才拉 CRU 复位线；引擎复位体
//   （页错误、错误位与超时之后）软复位之后一律拉 CRU 复位线，与 vdec0 的软复位加硬复位、厂商驱动每次复位都走 CRU
//   复位相同。开发板实测：vdec1 五次页错误复位都只做了软复位（0x380 读到 0x00000202，就绪位置起），之后 vdec1 上的
//   第一个作业每次都在 26.7 ms 时以 0x380 = 0x00000023（硬件超时）结束、一个像素都没有写出
void
TestVidVdec1RstPlan (void)
{
  static const VID_WR_EXP SoftCru[5] = {
    { 1, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_RSTS, 0x00000000u },
    { 2, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_SOFT, RKG_VID_VDEC1_SOFT_EN },
    { 5, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_RSTS, 0x00000000u },
    { 1, RKG_VID_SP_CRU,   RKG_VID_CRU_RST41,  0x01CC01CCu },
    { 3, RKG_VID_SP_CRU,   RKG_VID_CRU_RST41,  0x01CC0000u },
  };
  VID_SIM            Sim;
  RKG_VID_SEQ_FAIL   Fail;
  RKG_VID_SEQ_FAIL   Roll;
  RKG_VID_RESET_PLAN Plan;
  uint32_t           Base;
  uint32_t           Done;
  uint32_t           Res;

  Section("VID-PLAT-RST vdec1 reset plan");

  // 1. 纯函数：两种用途 × 软复位成败；未定义的用途按复位体处理（多做一次 CRU 复位不会让单元停在错误状态）
  Plan = RkgVidVdec1ResetPlan(1u, RKG_VID_VDEC1_RST_ERROR);
  Check(Plan.Soft == 1u && Plan.Hard == 1u && Plan.Fail == 0u,
        "[board] reset after an error, soft reset completed (0x380 = 0x00000202): the cru reset still follows");
  Plan = RkgVidVdec1ResetPlan(0u, RKG_VID_VDEC1_RST_ERROR);
  Check(Plan.Soft == 1u && Plan.Hard == 1u && Plan.Fail == 1u,
        "reset after an error, soft reset timed out: the cru reset follows");
  Plan = RkgVidVdec1ResetPlan(1u, RKG_VID_VDEC1_RST_UP);
  Check(Plan.Soft == 1u && Plan.Hard == 0u && Plan.Fail == 0u,
        "power-on reset, soft reset completed: no cru reset (the unit has just been powered on)");
  Plan = RkgVidVdec1ResetPlan(0u, RKG_VID_VDEC1_RST_UP);
  Check(Plan.Soft == 1u && Plan.Hard == 1u && Plan.Fail == 1u,
        "power-on reset, soft reset timed out: the cru reset is the fallback");
  Plan = RkgVidVdec1ResetPlan(1u, 2u);
  Check(Plan.Hard == 1u && Plan.Fail == 0u, "an undefined use (2) is handled like the reset after an error");
  Plan = RkgVidVdec1ResetPlan(1u, 0xFFFFFFFFu);
  Check(Plan.Hard == 1u, "an undefined use (0xFFFFFFFF) is handled like the reset after an error");
  Check(RKG_VID_VDEC1_DONE_SOFT == 1u && RKG_VID_VDEC1_DONE_CRU == 2u,
        "done flags: soft reset completed = bit0, cru reset completed = bit1");

  // 2. [board] 复位体、软复位读到开发板的 0x00000202：5 笔写，软复位 3 笔之后接 CRU 复位 2 笔，复位线回到 0
  if (VidVdec1Init(&Sim)) {
    if (RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll) == RKG_VID_SEQ_DONE) {
      Base = Sim.NWr;
      VidSimFreeze(&Sim, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_RSTS, 0x00000202u);
      Res = VidVdec1RstSim(&Sim, RKG_VID_VDEC1_RST_ERROR, &Done);
      Check(Res == 1u && Done == (RKG_VID_VDEC1_DONE_SOFT | RKG_VID_VDEC1_DONE_CRU) && Sim.NWr - Base == 5u,
            "[board] reset after an error with 0x380 = 0x00000202: soft then cru, 5 writes (done %u, nwr %u)", Done,
            Sim.NWr - Base);
      VidCheckWr(&Sim, Base, SoftCru, 5u, "vdec1 reset after an error");
      Check(Sim.Delay5 == 2u, "two 5 us delays: before the ready poll and between the hold and the release");
      Check(Sim.Cru[RKG_VID_CRU_RST41 / 4u] == 0u, "after the reset the five vdec1 reset lines are released");
    } else {
      Check(0, "vdec1 reset plan setup: vdec1 powers on");
    }
  }

  // 3. [board] 上电链与探测模式 2、同一读数：只有软复位的 3 笔，没有 CRU 写
  if (VidVdec1Init(&Sim)) {
    if (RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll) == RKG_VID_SEQ_DONE) {
      Base = Sim.NWr;
      VidSimFreeze(&Sim, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_RSTS, 0x00000202u);
      Res = VidVdec1RstSim(&Sim, RKG_VID_VDEC1_RST_UP, &Done);
      Check(Res == 1u && Done == RKG_VID_VDEC1_DONE_SOFT && Sim.NWr - Base == 3u,
            "[board] power-on reset with 0x380 = 0x00000202: soft reset only, 3 writes (done %u, nwr %u)", Done,
            Sim.NWr - Base);
      VidCheckWr(&Sim, Base, SoftCru, 3u, "vdec1 power-on reset");
      Check(Sim.Delay5 == 1u, "one 5 us delay: the cru reset does not run");
    } else {
      Check(0, "vdec1 reset plan setup: vdec1 powers on");
    }
  }

  // 4. 就绪位等不到（0x480 冻结为 0）：两种用途都是软复位停在第 4 步（2 笔）之后接 CRU 复位（2 笔）
  if (VidVdec1Init(&Sim)) {
    if (RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll) == RKG_VID_SEQ_DONE) {
      Base = Sim.NWr;
      VidSimFreeze(&Sim, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_RSTS, 0u);
      Res = VidVdec1RstSim(&Sim, RKG_VID_VDEC1_RST_ERROR, &Done);
      Check(Res == 1u && Done == RKG_VID_VDEC1_DONE_CRU && Sim.NWr - Base == 4u &&
            VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST41, 0x01CC01CCu) &&
            VidWrIs(&Sim, Base + 3u, RKG_VID_SP_CRU, RKG_VID_CRU_RST41, 0x01CC0000u),
            "reset after an error, ready bit never set: 2 soft writes, then hold and release (done %u, nwr %u)", Done,
            Sim.NWr - Base);
      Base = Sim.NWr;
      Res = VidVdec1RstSim(&Sim, RKG_VID_VDEC1_RST_UP, &Done);
      Check(Res == 1u && Done == RKG_VID_VDEC1_DONE_CRU && Sim.NWr - Base == 4u,
            "power-on reset, ready bit never set: the cru reset is the fallback, 4 writes (done %u, nwr %u)", Done,
            Sim.NWr - Base);
    } else {
      Check(0, "vdec1 reset plan setup: vdec1 powers on");
    }
  }

  // 5. 复位体、CRU 复位的拉住读回不符（SOFTRST_CON(41) 冻结为 0）：返回失败，Done 只有软复位一位，补一笔撤销
  if (VidVdec1Init(&Sim)) {
    if (RkgVidVdec1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll) == RKG_VID_SEQ_DONE) {
      Base = Sim.NWr;
      VidSimFreeze(&Sim, RKG_VID_SP_CRU, RKG_VID_CRU_RST41, 0u);
      Res = VidVdec1RstSim(&Sim, RKG_VID_VDEC1_RST_ERROR, &Done);
      Check(Res == 0u && Done == RKG_VID_VDEC1_DONE_SOFT && Sim.NWr - Base == 5u &&
            VidWrIs(&Sim, Base + 4u, RKG_VID_SP_CRU, RKG_VID_CRU_RST41, 0x01CC0000u),
            "reset after an error, cru hold read-back fails: failure, soft done only, one release written (nwr %u)",
            Sim.NWr - Base);
    } else {
      Check(0, "vdec1 reset plan setup: vdec1 powers on");
    }
  }
}

// =====================================================================================================================
// VID-PLAT-PWR venc + VID-PLAT-RST venc（编码核 0/1 的电源域、时钟与复位）：编码快照与解码、三个时钟、三项判定
//   （"能否为编码单元上电""能否访问编码核 0""能否访问编码核 1"，另有核 1 上电的"核 0 已上电"前提），以及两核的
//   上电、下电与 CRU 复位六张步骤表（header-only video_venc_calc.h；video_venc_hw.c 用同一份结构与表）。
//   真实输入取 Windows 运行中的一组读数（platform.md 的"Windows 运行中"）：PMU 0x10C、0x118、0x120 为
//   0x00000000、0x00000FFE、0x00000FFE，0x14C 与 0x180 为 0x0000FFF8，0x1A0 为 0，0x1F0～0x1F8 为
//   0xFF0007FF、0x000003FF、0x00FFF800，0x290 为 0xFFFF8003；CRU 的 CLKSEL_CON(102)/(104) 都是 0x00008088，
//   GATE_CON(47)/(48) 与 SOFTRST_CON(47)/(48) 都是 0；GPLL 的四个寄存器是 0xC6、0x42、0xFFFF0000、0x544。
//   另取 CRU 的三类组合（全 0、全 1、编码核自己的位为 1 其余为 0）与 PMU 的三种域状态。
//   模拟寄存器复用 VID_SIM（PMU 与 CRU 的写协议相同，编码核的六个 CRU 寄存器落进同一块 CRU 空间）。
// =====================================================================================================================

// 编码核用例的板读数组：Windows 运行中、视频单元都未使用（platform.md 的"Windows 运行中"一表）。
//   PD_VCODEC 上电、PD_VENC0 与 PD_VENC1 断电、两核的内存断电；编码核的门控都未关闭、复位都没保持，
//   选源是 Windows 下的初值（hclk = clk_200m_src、aclk = CPLL÷3 = 500 MHz、core = AUPLL÷1 = 786 MHz）
void
VidVencBoardIn (RKG_VID_VENC_SNAP *S)
{
  memset(S, 0, sizeof(*S));
  S->Valid = 1u;
  S->Req = 0x00000000u;
  S->Ack = 0x00000FFEu;
  S->Idle = 0x00000FFEu;
  S->Pwr = 0x0000FFF8u;
  S->Status = 0x0000FFF8u;
  S->MemPwr = 0x00000000u;
  S->Chain = 0xFF0007FFu;
  S->MemStatus = 0x00FFF800u;
  S->Repair = 0xFFFF8003u;
  S->Sel102 = 0x00008088u;
  S->Sel104 = 0x00008088u;
  S->Gate47 = 0x00000000u;
  S->Gate48 = 0x00000000u;
  S->Rst47 = 0x00000000u;
  S->Rst48 = 0x00000000u;
  S->GpllCon0 = 0x000000C6u;
  S->GpllCon1 = 0x00000042u;
  S->GpllCon2 = 0xFFFF0000u;
  S->ModeCon0 = 0x00000544u;
}

// 模拟寄存器按编码快照的 19 个读数初始化（PMU 的 9 个、编码核的 6 个 CRU 寄存器、GPLL 的 4 个）
void
VidVencSimInit (VID_SIM *S, const RKG_VID_VENC_SNAP *In)
{
  memset(S, 0, sizeof(*S));
  S->Pmu[RKG_VID_PMU_REQ / 4u] = In->Req;
  S->Pmu[RKG_VID_PMU_ACK / 4u] = In->Ack;
  S->Pmu[RKG_VID_PMU_IDLE / 4u] = In->Idle;
  S->Pmu[RKG_VID_PMU_PWR / 4u] = In->Pwr;
  S->Pmu[RKG_VID_PMU_STATUS / 4u] = In->Status;
  S->Pmu[RKG_VID_PMU_MEMPWR / 4u] = In->MemPwr;
  S->Pmu[RKG_VID_PMU_CHAIN / 4u] = In->Chain;
  S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u] = In->MemStatus;
  S->Pmu[RKG_VID_PMU_REPAIR / 4u] = In->Repair;
  S->Cru[RKG_VID_CRU_SEL102 / 4u] = In->Sel102;
  S->Cru[RKG_VID_CRU_SEL104 / 4u] = In->Sel104;
  S->Cru[RKG_VID_CRU_GATE47 / 4u] = In->Gate47;
  S->Cru[RKG_VID_CRU_GATE48 / 4u] = In->Gate48;
  S->Cru[RKG_VID_CRU_RST47 / 4u] = In->Rst47;
  S->Cru[RKG_VID_CRU_RST48 / 4u] = In->Rst48;
  S->Cru[RKG_VID_CRU_GPLL_CON0 / 4u] = In->GpllCon0;
  S->Cru[RKG_VID_CRU_GPLL_CON1 / 4u] = In->GpllCon1;
  S->Cru[RKG_VID_CRU_GPLL_CON2 / 4u] = In->GpllCon2;
  S->Cru[RKG_VID_CRU_MODE_CON0 / 4u] = In->ModeCon0;
}

// 模拟寄存器 → 编码快照（成功序列之后用三项判定做端到端核对）
void
VidVencSimSnap (const VID_SIM *S, RKG_VID_VENC_SNAP *Out)
{
  memset(Out, 0, sizeof(*Out));
  Out->Valid = 1u;
  Out->Req = S->Pmu[RKG_VID_PMU_REQ / 4u];
  Out->Ack = S->Pmu[RKG_VID_PMU_ACK / 4u];
  Out->Idle = S->Pmu[RKG_VID_PMU_IDLE / 4u];
  Out->Pwr = S->Pmu[RKG_VID_PMU_PWR / 4u];
  Out->Status = S->Pmu[RKG_VID_PMU_STATUS / 4u];
  Out->MemPwr = S->Pmu[RKG_VID_PMU_MEMPWR / 4u];
  Out->Chain = S->Pmu[RKG_VID_PMU_CHAIN / 4u];
  Out->MemStatus = S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u];
  Out->Repair = S->Pmu[RKG_VID_PMU_REPAIR / 4u];
  Out->Sel102 = S->Cru[RKG_VID_CRU_SEL102 / 4u];
  Out->Sel104 = S->Cru[RKG_VID_CRU_SEL104 / 4u];
  Out->Gate47 = S->Cru[RKG_VID_CRU_GATE47 / 4u];
  Out->Gate48 = S->Cru[RKG_VID_CRU_GATE48 / 4u];
  Out->Rst47 = S->Cru[RKG_VID_CRU_RST47 / 4u];
  Out->Rst48 = S->Cru[RKG_VID_CRU_RST48 / 4u];
  Out->GpllCon0 = S->Cru[RKG_VID_CRU_GPLL_CON0 / 4u];
  Out->GpllCon1 = S->Cru[RKG_VID_CRU_GPLL_CON1 / 4u];
  Out->GpllCon2 = S->Cru[RKG_VID_CRU_GPLL_CON2 / 4u];
  Out->ModeCon0 = S->Cru[RKG_VID_CRU_MODE_CON0 / 4u];
}

// 编码核步骤表一行：寄存器组、设计步号、操作、条件记录、偏移、写值（或轮询的目标位）、判定掩码、期望值
typedef struct _VID_VENC_EXP {
  uint32_t Space;
  uint32_t No;
  uint32_t Op;
  uint32_t Rec;
  uint32_t Off;
  uint32_t Val;
  uint32_t Mask;
  uint32_t Expect;
} VID_VENC_EXP;

// 逐行核对一张编码核步骤表（行数、顺序、每行的七个字段与 RdOff = 0）
static void
VidVencCheckTable (const char *What, const VID_VENC_EXP *Exp, uint32_t Count, const RKG_VID_SEQ_STEP *T)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    Check((uint32_t)T[I].No == Exp[I].No && (uint32_t)T[I].Op == Exp[I].Op && (uint32_t)T[I].Space == Exp[I].Space &&
          T[I].IfRec0 == Exp[I].Rec && T[I].Off == Exp[I].Off && T[I].Val == Exp[I].Val &&
          T[I].Mask == Exp[I].Mask && T[I].Expect == Exp[I].Expect && T[I].RdOff == 0u,
          "%s row %u: step %u op %u space %u rec %u off 0x%03x val 0x%08x mask 0x%08x expect 0x%08x",
          What, I + 1u, Exp[I].No, Exp[I].Op, Exp[I].Space, Exp[I].Rec, Exp[I].Off, Exp[I].Val, Exp[I].Mask,
          Exp[I].Expect);
  }
}

// 核 0 上电表 16 个子步逐行对照手算的核 0 上电表。写值、记录号、读回的掩码与期望值都手算后写成
//   字面值，不从被测的 RKG_VID_VENC* 宏抄：宏写错时这里才失败得出。组、操作与寄存器偏移照旧用宏。
static const VID_VENC_EXP VidVencUpExp0[16] = {
  { RKG_VID_SP_CRU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE47, 0x00730073u, 0x00000073u, 0x00000073u },
  { RKG_VID_SP_CRU, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_SEL102, 0xFFFF0208u, 0x0000FFFFu, 0x00000208u },
  { RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE47, 0x00330000u, 0x00000033u, 0u },
  { RKG_VID_SP_PMU, 4u, RKG_VID_SEQ_REC, 4u, RKG_VID_PMU_MEMSTATUS, 0u, 0x00004000u, 0u },
  { RKG_VID_SP_PMU, 5u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_PWR, 0x00400000u, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, 4u, RKG_VID_PMU_CHAIN, 0x00004000u, 0x00004000u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_DELAY, 4u, 0u, 20u, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_WRITE, 4u, RKG_VID_PMU_MEMPWR, 0x00400040u, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, 4u, RKG_VID_PMU_MEMSTATUS, 0x00004000u, 0x00004000u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_WRITE, 4u, RKG_VID_PMU_MEMPWR, 0x00400000u, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, 4u, RKG_VID_PMU_MEMSTATUS, 0u, 0x00004000u, 0u },
  { RKG_VID_SP_PMU, 7u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_REPAIR, 0x00000020u, 0x00000020u, 0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_REQ, 0x00100000u, 0u, 0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_ACK, 0u, 0x00000010u, 0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_IDLE, 0u, 0x00000010u, 0u },
  { RKG_VID_SP_CRU, 9u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE47, 0x00400000u, 0x00000073u, 0u },
};

// 核 1 上电表 16 个子步（同一形状：GATE_CON(48) 的七位、CLKSEL_CON(104)、pwr bit7、握手 bit5、内存 bit15、
//   repair bit6）。写值与掩码同样手算：0x7f 是七个门控、0x3f 是切换期间的六个（含两个链接门控）、
//   pwr 的写使能与数据是 0x0080、内存的位号 15 对应 0x00008000
static const VID_VENC_EXP VidVencUpExp1[16] = {
  { RKG_VID_SP_CRU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE48, 0x007F007Fu, 0x0000007Fu, 0x0000007Fu },
  { RKG_VID_SP_CRU, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_SEL104, 0xFFFF0208u, 0x0000FFFFu, 0x00000208u },
  { RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE48, 0x003F0000u, 0x0000003Fu, 0u },
  { RKG_VID_SP_PMU, 4u, RKG_VID_SEQ_REC, 5u, RKG_VID_PMU_MEMSTATUS, 0u, 0x00008000u, 0u },
  { RKG_VID_SP_PMU, 5u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_PWR, 0x00800000u, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, 5u, RKG_VID_PMU_CHAIN, 0x00008000u, 0x00008000u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_DELAY, 5u, 0u, 20u, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_WRITE, 5u, RKG_VID_PMU_MEMPWR, 0x00800080u, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, 5u, RKG_VID_PMU_MEMSTATUS, 0x00008000u, 0x00008000u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_WRITE, 5u, RKG_VID_PMU_MEMPWR, 0x00800000u, 0u, 0u },
  { RKG_VID_SP_PMU, 6u, RKG_VID_SEQ_POLL, 5u, RKG_VID_PMU_MEMSTATUS, 0u, 0x00008000u, 0u },
  { RKG_VID_SP_PMU, 7u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_REPAIR, 0x00000040u, 0x00000040u, 0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_REQ, 0x00200000u, 0u, 0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_ACK, 0u, 0x00000020u, 0u },
  { RKG_VID_SP_PMU, 8u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_IDLE, 0u, 0x00000020u, 0u },
  { RKG_VID_SP_CRU, 9u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE48, 0x00400000u, 0x0000007Fu, 0u },
};

// 核 0 下电表 6 个子步（3 个设计步）：请求空闲 0x00100010、断电 0x00400040、关门控 0x00730073
static const VID_VENC_EXP VidVencDownExp0[6] = {
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_REQ, 0x00100010u, 0u, 0u },
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_ACK, 0x00000010u, 0x00000010u, 0u },
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_IDLE, 0x00000010u, 0x00000010u, 0u },
  { RKG_VID_SP_PMU, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_PWR, 0x00400040u, 0u, 0u },
  { RKG_VID_SP_PMU, 2u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_REPAIR, 0u, 0x00000020u, 0u },
  { RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE47, 0x00730073u, 0x00000073u, 0x00000073u },
};

// 核 1 下电表 6 个子步（pwr bit7、握手 bit5、七个门控）
static const VID_VENC_EXP VidVencDownExp1[6] = {
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_REQ, 0x00200020u, 0u, 0u },
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_ACK, 0x00000020u, 0x00000020u, 0u },
  { RKG_VID_SP_PMU, 1u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_IDLE, 0x00000020u, 0x00000020u, 0u },
  { RKG_VID_SP_PMU, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_PMU_PWR, 0x00800080u, 0u, 0u },
  { RKG_VID_SP_PMU, 2u, RKG_VID_SEQ_POLL, 0u, RKG_VID_PMU_REPAIR, 0u, 0x00000040u, 0u },
  { RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_GATE48, 0x007F007Fu, 0x0000007Fu, 0x0000007Fu },
};

// 核 0 的 CRU 复位表 3 个子步（拉住 A、H、CORE 三根：写使能 0x0070、数据 0x0070，5 µs，撤销只留写使能）
static const VID_VENC_EXP VidVencRstExp0[3] = {
  { RKG_VID_SP_CRU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_RST47, 0x00700070u, 0x00000070u, 0x00000070u },
  { RKG_VID_SP_CRU, 2u, RKG_VID_SEQ_DELAY, 0u, 0u, 5u, 0u, 0u },
  { RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_RST47, 0x00700000u, 0x00000070u, 0u },
};

// 编码核软复位的步骤表 8 个子步：0x024 ← 0x3FF、0x014 ← 1、等 0x02C 的 bit2、0x014 ← 2、
//   延时 5 µs、0x014 ← 0、0x028 ← 0xFFFFFFFF、0x02C ← 0。六笔写不读回（掩码 0），写值手算
static const VID_VENC_EXP VidVencSoftRstExp[8] = {
  { RKG_VID_SP_VENC, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_VENC_INTMASK, 0x000003FFu, 0u, 0u },
  { RKG_VID_SP_VENC, 2u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_VENC_CLEAR, 0x00000001u, 0u, 0u },
  { RKG_VID_SP_VENC, 3u, RKG_VID_SEQ_POLL, 0u, RKG_VID_VENC_CORE_STATUS, 0x00000004u, 0x00000004u, 0u },
  { RKG_VID_SP_VENC, 4u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_VENC_CLEAR, 0x00000002u, 0u, 0u },
  { RKG_VID_SP_VENC, 5u, RKG_VID_SEQ_DELAY, 0u, 0u, 5u, 0u, 0u },
  { RKG_VID_SP_VENC, 6u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_VENC_CLEAR, 0x00000000u, 0u, 0u },
  { RKG_VID_SP_VENC, 7u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_VENC_INTCLR, 0xFFFFFFFFu, 0u, 0u },
  { RKG_VID_SP_VENC, 8u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_VENC_CORE_STATUS, 0x00000000u, 0u, 0u },
};

// 核 1 的 CRU 复位表 3 个子步
static const VID_VENC_EXP VidVencRstExp1[3] = {
  { RKG_VID_SP_CRU, 1u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_RST48, 0x00700070u, 0x00000070u, 0x00000070u },
  { RKG_VID_SP_CRU, 2u, RKG_VID_SEQ_DELAY, 0u, 0u, 5u, 0u, 0u },
  { RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_WRITE, 0u, RKG_VID_CRU_RST48, 0x00700000u, 0x00000070u, 0u },
};

// 核 0 上电（板读数、内存复位跳过）期望的 6 笔写，写值手算
const VID_WR_EXP VidVencUp0Wr[6] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE47, 0x00730073u },
  { 2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL102, 0xFFFF0208u },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE47, 0x00330000u },
  { 5, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x00400000u },
  { 8, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00100000u },
  { 9, RKG_VID_SP_CRU, RKG_VID_CRU_GATE47, 0x00400000u },
};

// 核 0 上电（内存仍上电、走内存复位）期望的 8 笔写 = 上表 + 第 6 步的两笔内存电源写
static const VID_WR_EXP VidVencUp0WrMem[8] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE47, 0x00730073u },
  { 2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL102, 0xFFFF0208u },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE47, 0x00330000u },
  { 5, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x00400000u },
  { 6, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x00400040u },
  { 6, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x00400000u },
  { 8, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00100000u },
  { 9, RKG_VID_SP_CRU, RKG_VID_CRU_GATE47, 0x00400000u },
};

// 核 1 上电（内存复位跳过）期望的 6 笔写：七个门控的写使能与数据都是 0x7f，切换期间是 0x3f
const VID_WR_EXP VidVencUp1Wr[6] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE48, 0x007F007Fu },
  { 2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL104, 0xFFFF0208u },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE48, 0x003F0000u },
  { 5, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x00800000u },
  { 8, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00200000u },
  { 9, RKG_VID_SP_CRU, RKG_VID_CRU_GATE48, 0x00400000u },
};

// 核 1 上电（内存仍上电）期望的 8 笔写：内存的位号 15，写使能与数据是 0x0080
static const VID_WR_EXP VidVencUp1WrMem[8] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_GATE48, 0x007F007Fu },
  { 2, RKG_VID_SP_CRU, RKG_VID_CRU_SEL104, 0xFFFF0208u },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE48, 0x003F0000u },
  { 5, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x00800000u },
  { 6, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x00800080u },
  { 6, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x00800000u },
  { 8, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00200000u },
  { 9, RKG_VID_SP_CRU, RKG_VID_CRU_GATE48, 0x00400000u },
};

// 核 0 下电期望的 3 笔写
const VID_WR_EXP VidVencDown0Wr[3] = {
  { 1, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00100010u },
  { 2, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x00400040u },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE47, 0x00730073u },
};

// 核 1 下电期望的 3 笔写
const VID_WR_EXP VidVencDown1Wr[3] = {
  { 1, RKG_VID_SP_PMU, RKG_VID_PMU_REQ,    0x00200020u },
  { 2, RKG_VID_SP_PMU, RKG_VID_PMU_PWR,    0x00800080u },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_GATE48, 0x007F007Fu },
};

// 核 0 复位期望的 2 笔写（拉住 0x00700070、撤销 0x00700000）
static const VID_WR_EXP VidVencRstWr0[2] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_RST47, 0x00700070u },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_RST47, 0x00700000u },
};

// 核 1 复位期望的 2 笔写
static const VID_WR_EXP VidVencRstWr1[2] = {
  { 1, RKG_VID_SP_CRU, RKG_VID_CRU_RST48, 0x00700070u },
  { 3, RKG_VID_SP_CRU, RKG_VID_CRU_RST48, 0x00700000u },
};

// 编码核上电失败用例：从 In 初始化模拟寄存器，注入 CorruptWr（从 1 起，0 = 不注入）或冻结 Fr 的读数（FrOff = 0
//   表示不冻结），跑核 Core 的上电表；断言失败点、该表的写数与"失败后没有回退"（上电表的回退归上电链）
static void
VidVencCaseUp (const char *Name, const RKG_VID_VENC_SNAP *In, uint32_t Core, uint32_t CorruptWr, uint32_t Xor,
               uint32_t FrSpace, uint32_t FrOff, uint32_t FrVal,
               uint32_t ExpStep, uint32_t ExpSpace, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast,
               uint32_t Wr)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  uint32_t Res;

  VidVencSimInit(&Sim, In);
  if (CorruptWr != 0u) {
    Sim.CorruptWr = CorruptWr;
    Sim.CorruptXor = Xor;
  }
  if (FrOff != 0u) {
    VidSimFreeze(&Sim, FrSpace, FrOff, FrVal);
  }
  Res = RkgVidVencSeqPowerOn(Core, &VidSimCb, &Sim, &Fail);
  Check(Res == 0u, "%s: power-on reports the failure (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == ExpSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == ((ExpSpace == RKG_VID_SP_CRU) ? 1u : RKG_VID_SEQ_POLLS),
        "%s: fails at step %u: %s 0x%03x expect 0x%08x last 0x%08x",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last);
  Check(Sim.NWr == Wr, "%s: %u writes, no rollback inside the table runner", Name, Sim.NWr);
}

// 编码核下电失败用例：先把核 0（Core = 1 时连同核 1）上电，再注入故障跑下电表；断言 BROKEN 语义（返回 0）、
//   失败点与"写止于失败步、不回退"
static void
VidVencCaseDown (const char *Name, uint32_t Core, uint32_t CorruptWr, uint32_t Xor,
                 uint32_t FrSpace, uint32_t FrOff, uint32_t FrVal,
                 uint32_t ExpStep, uint32_t ExpSpace, uint32_t ExpOff, uint32_t ExpExpect, uint32_t ExpLast,
                 uint32_t Wr)
{
  RKG_VID_VENC_SNAP In;
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  uint32_t Res;
  uint32_t Base;
  int Ok;

  VidVencBoardIn(&In);
  VidVencSimInit(&Sim, &In);
  Res = RkgVidVencSeqPowerOn(0u, &VidSimCb, &Sim, &Fail);
  Ok = (Res == 1u);
  if (Ok && Core != 0u) {
    Res = RkgVidVencSeqPowerOn(1u, &VidSimCb, &Sim, &Fail);
    Ok = (Res == 1u);
  }
  Check(Ok, "%s: setup powers the core(s) on first (res %u)", Name, Res);
  if (!Ok) {
    return;
  }
  Base = Sim.NWr;
  if (CorruptWr != 0u) {
    Sim.CorruptWr = Base + CorruptWr;
    Sim.CorruptXor = Xor;
  }
  if (FrOff != 0u) {
    VidSimFreeze(&Sim, FrSpace, FrOff, FrVal);
  }
  Res = RkgVidVencSeqPowerOff(Core, &VidSimCb, &Sim, &Fail);
  Check(Res == 0u, "%s: power-off reports the failure (res %u)", Name, Res);
  Check(Fail.Step == ExpStep && Fail.Space == ExpSpace && Fail.Off == ExpOff && Fail.Expect == ExpExpect &&
        Fail.Last == ExpLast && Fail.Polls == ((ExpSpace == RKG_VID_SP_CRU) ? 1u : RKG_VID_SEQ_POLLS),
        "%s: fails at down step %u: %s 0x%03x expect 0x%08x last 0x%08x",
        Name, Fail.Step, (Fail.Space == RKG_VID_SP_PMU) ? "pmu" : "cru", Fail.Off, Fail.Expect, Fail.Last);
  Check(Sim.NWr - Base == Wr, "%s: writes stop at %u, no rollback after a failed power-off", Name, Sim.NWr - Base);
}

void
TestVidVenc (void)
{
  RKG_VID_VENC_SNAP In;
  RKG_VID_VENC_SNAP Snap;
  VID_SIM Sim;
  RKG_VID_GPLL G;
  RKG_VID_CHK Chk;
  RKG_VID_CLK Clk[RKG_VID_VENC_CLK_COUNT];
  RKG_VID_SEQ_FAIL Fail;
  uint32_t Flat[RKG_VID_VENC_CRU_REGS];
  uint32_t *P;
  uint32_t Bad;
  uint32_t Res;
  uint32_t Base;
  uint32_t I;

  Section("VID-PLAT-PWR venc");

  // 1. 快照结构：Valid + 19 个寄存器（PMU 9、编码核的 CRU 6、GPLL 4）；探测出参只平铺编码核的六个 CRU 寄存器
  Check(sizeof(RKG_VID_VENC_SNAP) == 80u && offsetof(RKG_VID_VENC_SNAP, Sel102) == 40u &&
        offsetof(RKG_VID_VENC_SNAP, Sel104) == 44u && offsetof(RKG_VID_VENC_SNAP, Gate47) == 48u &&
        offsetof(RKG_VID_VENC_SNAP, Gate48) == 52u && offsetof(RKG_VID_VENC_SNAP, Rst47) == 56u &&
        offsetof(RKG_VID_VENC_SNAP, Rst48) == 60u && offsetof(RKG_VID_VENC_SNAP, GpllCon0) == 64u,
        "venc snapshot struct: Valid + 19 registers in the fixed order (pmu 9, cru 6, gpll 4)");
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 1u;
  P = &Snap.Req;
  for (I = 0u; I < 19u; I++) {
    P[I] = (I + 1u) * 0x01000000u;                   // 19 个寄存器各填一个可识别的值
  }
  RkgVidVencCruFlatten(&Snap, Flat);
  Bad = 0u;
  for (I = 0u; I < RKG_VID_VENC_CRU_REGS; I++) {
    if (Flat[I] != (I + 10u) * 0x01000000u) {          // Sel102 是第 10 个寄存器
      Bad++;
    }
  }
  Check(Bad == 0u, "venc cru flatten: the six encoder cru registers keep the declaration order (%u mismatches)", Bad);

  // 2. [board] Windows 运行中的一组读数（PMU 与 CRU 都是开发板实测）：两个核的门控都未关闭、复位都没保持、
  //    门控与复位解码全开/全撤；GPLL 1188 MHz；两核的三个时钟按 0x00008088 解码（aclk = CPLL÷3 = 500 MHz、
  //    core = AUPLL÷1 = 786 MHz）；"能否为编码单元上电"通过（VCODEC 上电、两核断电、GPLL 可用）；
  //    "能否访问编码核 0/1"都在项 1 拒绝（两个域都断电）；核 1 上电的前提在项 5 拒绝（核 0 未上电）。
  VidVencBoardIn(&In);
  RkgVidVencGpll(&In, &G);
  Check(G.Khz == 1188000u && G.Mode == 1u && G.Ok == 1u,
        "[board] venc GPLL 0xc6/0x42/0xffff0000 mode 0x544: 1188 MHz in PLL mode, check ok");
  Bad = 0u;
  for (I = 0u; I < 7u; I++) {
    if (RkgVidVencGateOn(&In, 0u, I) != 1u || RkgVidVencGateOn(&In, 1u, I) != 1u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "[board] gate47=0 and gate48=0: the seven gates of both cores read open");
  Bad = 0u;
  for (I = 0u; I < 5u; I++) {
    if (RkgVidVencRstHeld(&In, 0u, I) != 0u || RkgVidVencRstHeld(&In, 1u, I) != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "[board] rst47=0 and rst48=0: the five reset lines of both cores read released");
  RkgVidVencClks(0u, &In, &G, Clk);
  Check(Clk[0].Src == RKG_VID_CLKSRC_200M && Clk[0].Div == 1u && Clk[0].Khz == 198000u && Clk[0].GateOn == 1u &&
        Clk[1].Src == RKG_VID_CLKSRC_CPLL && Clk[1].Div == 3u && Clk[1].Khz == 500000u && Clk[1].GateOn == 1u &&
        Clk[2].Src == RKG_VID_CLKSRC_AUPLL && Clk[2].Div == 1u && Clk[2].Khz == 786000u && Clk[2].GateOn == 1u,
        "[board] sel102=0x8088: hclk 198 MHz, aclk CPLL/3 500 MHz, core AUPLL/1 786 MHz, all gated on");
  Check(strcmp(Clk[0].Name, "hclk_rkvenc0_root") == 0 && strcmp(Clk[1].Name, "aclk_rkvenc0_root") == 0 &&
        strcmp(Clk[2].Name, "clk_rkvenc0_core") == 0,
        "[board] core 0 clock names are the linux names");
  RkgVidVencClks(1u, &In, &G, Clk);
  Check(Clk[1].Khz == 500000u && Clk[2].Khz == 786000u && strcmp(Clk[1].Name, "aclk_rkvenc1_root") == 0 &&
        strcmp(Clk[2].Name, "clk_rkvenc1_core") == 0,
        "[board] sel104=0x8088: core 1 decodes the same way with its own clock names");
  Check(RkgVidVencCanPowerOn(&In, &Chk) == 1u,
        "[board] can-power-on passes: PD_VCODEC on, both venc domains off, GPLL 1188 MHz");
  Check(RkgVidVencCanAccess0(&In, &Chk) == 0u && Chk.Item == 1u && Chk.Space == RKG_VID_SP_PMU &&
        Chk.Off == 0x290u && Chk.Val == 0xFFFF8003u,
        "[board] can-access core 0 refused at item 1: 0x290=0xffff8003 (domain off)");
  Check(RkgVidVencCanAccess1(&In, &Chk) == 0u && Chk.Item == 1u && Chk.Val == 0xFFFF8003u,
        "[board] can-access core 1 refused at item 1 (domain off)");
  Check(RkgVidVencCanPowerOn1(&In, &Chk) == 0u && Chk.Item == 5u && Chk.Space == RKG_VID_SP_PMU &&
        Chk.Off == 0x290u,
        "[board] core 1 power-on refused at item 5: core 0 is not powered");

  // 3. 目标分频：0xFFFF0208 的字段按 CLKSEL_CON(102) 的位定义手算（power-clock/platform.md 的"编码核的时钟"
  //    一节）——hclk 选源 0（200M）、aclk 选源 0（GPLL）分频字段 2、core 选源 0（GPLL）分频字段 1；写到一个门控全关、复位全撤的快照上解码，得到 198/396/594 MHz
  Check(RKG_VID_VENC_SEL_WR == 0xFFFF0208u && RKG_VID_VENC_SEL_MASK == 0x0000FFFFu &&
        RKG_VID_VENC_SEL_VAL == 0x00000208u && RKG_VID_VENC_ACLK_DIV == 2u && RKG_VID_VENC_CORE_DIV == 1u,
        "target divider write value: write-enable 0xffff, fields 0x0208 (aclk div field 2, core div field 1)");
  Check(RKG_VID_VENC_HCLK_KHZ == 198000u && RKG_VID_VENC_ACLK_KHZ == 396000u &&
        RKG_VID_VENC_CORE_KHZ == 594000u && RKG_VID_VENC_ACLK_KHZ <= 500000u &&
        RKG_VID_VENC_CORE_KHZ <= 800000u,
        "target frequencies: hclk 198, aclk 396, core 594 MHz; under the device-tree 500/800 MHz limits");
  Snap = In;
  Snap.Sel102 = RKG_VID_VENC_SEL_VAL;
  Snap.Sel104 = RKG_VID_VENC_SEL_VAL;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[0].Src == RKG_VID_CLKSRC_200M && Clk[0].Khz == 198000u &&
        Clk[1].Src == RKG_VID_CLKSRC_GPLL && Clk[1].Div == 3u && Clk[1].Khz == 396000u &&
        Clk[2].Src == RKG_VID_CLKSRC_GPLL && Clk[2].Div == 2u && Clk[2].Khz == 594000u,
        "sel 0x0208 decodes to hclk 198 MHz, aclk GPLL/3 396 MHz, core GPLL/2 594 MHz (hand calculation)");

  // 4. 时钟选源与分频的边界：hclk 的四个源、aclk 的四个编码（第 4 种未定义）、core 的四个编码、aclk 的分频
  Snap = In;
  Snap.Sel102 = 0x00000001u;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[0].Src == RKG_VID_CLKSRC_100M && Clk[0].Khz == 100000u, "hclk source 1 = clk_100m_src 100 MHz");
  Snap.Sel102 = 0x00000002u;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[0].Src == RKG_VID_CLKSRC_50M && Clk[0].Khz == 50000u, "hclk source 2 = clk_50m_src 50 MHz");
  Snap.Sel102 = 0x00000003u;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[0].Src == RKG_VID_CLKSRC_XIN24M && Clk[0].Khz == 24000u, "hclk source 3 = xin24m 24 MHz");
  Snap.Sel102 = 0x00000080u;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[1].Src == RKG_VID_CLKSRC_CPLL && Clk[1].Div == 1u && Clk[1].Khz == 1500000u,
        "aclk source 1 = CPLL 1500 MHz with a zero divider field");
  Snap.Sel102 = 0x00000100u;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[1].Src == RKG_VID_CLKSRC_NPLL && Clk[1].Khz == 0u, "aclk source 2 = NPLL (unknown rate) decodes to 0");
  Snap.Sel102 = 0x00000180u;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[1].Src == RKG_VID_CLKSRC_UNKNOWN && Clk[1].Khz == 0u,
        "aclk source 3 is not defined by the clock driver and decodes to unknown");
  Snap.Sel102 = 0x00000014u;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[1].Src == RKG_VID_CLKSRC_GPLL && Clk[1].Div == 6u && Clk[1].Khz == 198000u,
        "aclk GPLL with divider field 5 = 1188/6 = 198 MHz");
  Snap.Sel102 = 0x00004000u;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[2].Src == RKG_VID_CLKSRC_CPLL && Clk[2].Khz == 1500000u, "core source 1 = CPLL 1500 MHz");
  Snap.Sel102 = 0x00008000u;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[2].Src == RKG_VID_CLKSRC_AUPLL && Clk[2].Khz == 786000u, "core source 2 = AUPLL 786 MHz");
  Snap.Sel102 = 0x0000C000u;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[2].Src == RKG_VID_CLKSRC_NPLL && Clk[2].Khz == 0u, "core source 3 = NPLL decodes to 0");

  // 5. CRU 的三类组合。全 0（PMU 也全 0：所有域都上电）：时钟按选源 0 解码，
  //    "能否为编码单元上电"在项 3 拒绝（两核的 pwr 位不是断电）、"能否访问编码核 0"在项 1 拒绝
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 1u;
  Snap.GpllCon0 = 0x000000C6u;                       // GPLL 的四个寄存器两组共用（开发板实测）
  Snap.GpllCon1 = 0x00000042u;
  Snap.GpllCon2 = 0xFFFF0000u;
  Snap.ModeCon0 = 0x00000544u;
  RkgVidVencGpll(&Snap, &G);
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[0].Khz == 198000u && Clk[1].Khz == 1188000u && Clk[2].Khz == 1188000u && Clk[0].GateOn == 1u,
        "all-zero CRU: hclk 198 MHz, aclk and core on GPLL/1 = 1188 MHz, gates open");
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x14Cu && Chk.Val == 0u,
        "all-zero PMU: can-power-on refused at item 3 (neither venc domain is off), 0x14c=0");
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 0u && Chk.Item == 1u && Chk.Off == 0x290u,
        "all-zero PMU: can-access core 0 refused at item 1, 0x290=0");
  // 全 1：选源的三个字段都取 3（hclk = xin24m、aclk 的第 4 种未定义、core = NPLL），门控全关、复位全保持；
  //    PMU 全 1 时 PD_VCODEC 断电、"能否访问"在项 2 拒绝（总线还在空闲）
  Snap.Sel102 = 0x0000FFFFu;
  Snap.Sel104 = 0x0000FFFFu;
  Snap.Gate47 = 0x0000007Fu;                         // 七位全 1（含掩码外的 bit2、bit3）
  Snap.Gate48 = RKG_VID_VENC1_GATES;
  Snap.Rst47 = RKG_VID_VENC_RST_LINES;
  Snap.Rst48 = RKG_VID_VENC_RST_LINES;
  RkgVidVencClks(0u, &Snap, &G, Clk);
  Check(Clk[0].Src == RKG_VID_CLKSRC_XIN24M && Clk[0].Khz == 24000u && Clk[1].Src == RKG_VID_CLKSRC_UNKNOWN &&
        Clk[1].Khz == 0u && Clk[2].Src == RKG_VID_CLKSRC_NPLL && Clk[2].Khz == 0u,
        "all-one CRU: hclk xin24m 24 MHz, aclk unknown, core NPLL - all decode to the top of their field");
  Bad = 0u;
  for (I = 0u; I < 7u; I++) {
    if (RkgVidVencGateOn(&Snap, 0u, I) != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "all-one gates: the seven gate bits of core 0 read closed");
  Bad = 0u;
  for (I = 0u; I < 5u; I++) {
    if (RkgVidVencRstHeld(&Snap, 0u, I) != 1u || RkgVidVencRstHeld(&Snap, 1u, I) != 1u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "all-one resets: the five lines of both cores read held");
  Snap.Pwr = 0xFFFFFFFFu;
  Snap.Status = 0xFFFFFFFFu;
  Snap.Idle = 0xFFFFFFFFu;
  Snap.Repair = 0xFFFFFFFFu;
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x14Cu &&
        Chk.Val == 0xFFFFFFFFu,
        "all-one PMU: can-power-on refused at item 2 (PD_VCODEC off), 0x14c=0xffffffff");
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x120u,
        "all-one PMU: can-access core 0 refused at item 2 (bus still idle), 0x120=0xffffffff");
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x120u,
        "all-one PMU: can-access core 1 refused at item 2 as well");
  // 编码核自己的位为 1、其余为 0：选源取满字段（16 位都是编码核的）、门控取 0x73/0x7F、复位取 0x7C；PMU 取
  //    "两核都已上电、总线已撤出空闲"，让前两项通过，好核对第 3 项读的是门控。门控的 bit2、bit3 不在掩码里
  //    （未定义位），即使写 1 也读出来是"开"，不影响判定
  Snap = In;
  Snap.Sel102 = 0x0000FFFFu;
  Snap.Sel104 = 0x0000FFFFu;
  Snap.Gate47 = RKG_VID_VENC0_GATES;
  Snap.Gate48 = RKG_VID_VENC1_GATES;
  Snap.Rst47 = RKG_VID_VENC_RST_LINES;
  Snap.Rst48 = RKG_VID_VENC_RST_LINES;
  Check(RkgVidVencGateOn(&Snap, 0u, 2u) == 1u && RkgVidVencGateOn(&Snap, 0u, 3u) == 1u,
        "encoder-bits-only: gate47 bit2 and bit3 are outside the mask and read open (undefined)");
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 1u,
        "encoder-bits-only: the CRU combination does not affect can-power-on (pmu only)");
  Snap.Repair = 0xFFFF8063u;                         // 换成"两核都已上电、总线已撤出空闲"
  Snap.Idle = 0u;
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x8BCu &&
        Chk.Val == RKG_VID_VENC0_GATES,
        "encoder-bits-only: can-access core 0 refused at item 3, gate47 0x8bc=0x73");
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x8C0u &&
        Chk.Val == RKG_VID_VENC1_GATES,
        "encoder-bits-only: can-access core 1 refused at item 3, gate48 0x8c0=0x7f");

  // 6. "能否为编码单元上电"逐项：从板读数组出发，每次只破坏一项，核对项号、寄存器与读数
  Snap = In;
  Snap.Valid = 0u;
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 1u && Chk.Off == 0u && Chk.Val == 0u,
        "power item 1: invalid snapshot is refused first");
  Snap = In;
  Snap.Pwr = 0x0000FFFCu;                            // bit2 = 1：PD_VCODEC 的 pwr 请求是断电
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x14Cu &&
        Chk.Val == 0x0000FFFCu,
        "power item 2: PD_VCODEC off via 0x14c bit2, 0x14c=0xfffc");
  Snap = In;
  Snap.Status = 0x0000FFFCu;                         // bit2 = 1：状态位也说断电（两者不一致时按 status 拒）
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x180u &&
        Chk.Val == 0x0000FFFCu,
        "power item 2: PD_VCODEC off via 0x180 bit2, 0x180=0xfffc");
  Snap = In;
  Snap.Pwr = 0x0000FFB8u;                            // bit6 清零：PD_VENC0 的 pwr 请求不是断电
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x14Cu &&
        Chk.Val == 0x0000FFB8u,
        "power item 3: PD_VENC0 not off via 0x14c bit6, 0x14c=0xffb8");
  Snap = In;
  Snap.Pwr = 0x0000FF78u;                            // bit7 清零：PD_VENC1 不合格；VENC0 先过
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Val == 0x0000FF78u,
        "power item 3: order VENC0 then VENC1 - VENC1 reported when VENC0 passes");
  Snap = In;
  Snap.Repair = 0xFFFF8023u;                         // bit5 = 1：PD_VENC0 的 repair 位说已上电
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x290u &&
        Chk.Val == 0xFFFF8023u,
        "power item 3: PD_VENC0 refused via repair 0x290 bit5, 0x290=0xffff8023");
  Snap = In;
  Snap.Repair = 0xFFFF8043u;                         // bit6 = 1：PD_VENC1 的 repair 位
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Val == 0xFFFF8043u,
        "power item 3: PD_VENC1 refused via repair 0x290 bit6, 0x290=0xffff8043");
  Snap = In;
  Snap.ModeCon0 = 0x00000540u;                       // [3:2] = 0：GPLL 在晶振模式
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x280u && Chk.Val == 0x00000540u,
        "power item 4: GPLL not in PLL mode, mode_con0 0x280=0x540");
  Snap = In;
  Snap.GpllCon2 = 0xFFFF0001u;                       // k = 1：有小数部分
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Off == 0x1C8u,
        "power item 4: GPLL has a fractional part, gpll_con2 0x1c8=0xffff0001");
  Snap = In;
  Snap.GpllCon0 = 0x000000C5u;                       // m = 197：算出 1182 MHz
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Off == 0x1C0u,
        "power item 4: GPLL computes to 1182 MHz (m=197), gpll_con0 0x1c0=0xc5");

  // 7. 核 1 上电的前提（第 5 项）：核 0 已上电且撤出空闲才通过；核 0 未上电或还在空闲时拒绝
  Snap = In;
  Snap.Repair = 0xFFFF8023u;                         // PD_VENC0 已上电
  Snap.Idle = 0x00000000u;
  Check(RkgVidVencCanPowerOn1(&Snap, &Chk) == 1u,
        "core 1 power-on: passes once core 0 is powered and out of idle");
  Snap.Idle = 0x00000010u;                           // 0x120 bit4 = 1：核 0 的总线还在空闲
  Check(RkgVidVencCanPowerOn1(&Snap, &Chk) == 0u && Chk.Item == 5u && Chk.Off == 0x120u &&
        Chk.Val == 0x00000010u,
        "core 1 power-on: refused at item 5 while core 0 is still idle, 0x120=0x10");
  Snap = In;
  Snap.Pwr = 0x0000FF78u;                            // PD_VENC1 的 pwr 位不是断电
  Check(RkgVidVencCanPowerOn1(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x14Cu,
        "core 1 power-on: refused at item 3 when PD_VENC1 is not off");
  Snap = In;
  Snap.Valid = 0u;
  Check(RkgVidVencCanPowerOn1(&Snap, &Chk) == 0u && Chk.Item == 1u, "core 1 power-on: invalid snapshot first");

  // 8. "能否访问编码核 0"逐项：从板读数组换到已上电的状态（0x290 bit5 为 1、0x120 bit4 为 0）
  Snap = In;
  Snap.Repair = 0xFFFF8023u;
  Snap.Idle = 0u;
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 1u, "access core 0: passes (domain on, bus free, gates open)");
  Snap.Repair = 0xFFFF8003u;
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 0u && Chk.Item == 1u && Chk.Off == 0x290u,
        "access core 0 item 1: domain off, 0x290=0xffff8003");
  Snap.Repair = 0xFFFF8023u;
  Snap.Idle = 0x00000010u;
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x120u && Chk.Val == 0x10u,
        "access core 0 item 2: bus still idle, 0x120=0x10");
  Snap.Idle = 0u;
  Snap.Gate47 = 0x00000040u;                         // bit6 = 1：核心时钟关着
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_CRU &&
        Chk.Off == 0x8BCu && Chk.Val == 0x00000040u,
        "access core 0 item 3: gate47 0x8bc=0x40 (core clock closed)");
  Snap.Gate47 = 0x00000008u;                         // bit3 = 1：不在掩码里（未定义位），不算不合格
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 1u,
        "access core 0 item 3: gate47 bit3 is outside the mask and does not refuse");
  Snap.Gate47 = 0u;
  Snap.Rst47 = 0x00000040u;                          // bit6 = 1：RKVENC0_CORE 的复位线拉着
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Off == 0xABCu &&
        Chk.Val == 0x00000040u,
        "access core 0 item 4: rst47 0xabc=0x40 (core reset held)");
  Snap.Rst47 = 0x00000003u;                          // bit0、bit1：复位表的掩码不含它们
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 1u,
        "access core 0 item 4: rst47 bit0 and bit1 are outside the mask and do not refuse");
  Snap.Rst47 = 0u;
  Snap.Valid = 0u;
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 0u && Chk.Item == 1u, "access core 0: invalid snapshot first");

  // 9. "能否访问编码核 1"逐项：五项，第 5 项要核 0 的四个根时钟与设备时钟（GATE_CON(47) bit0、1、4、5）打开
  Snap = In;
  Snap.Repair = 0xFFFF8063u;                         // bit5、bit6 都为 1：两核都已上电
  Snap.Idle = 0u;
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 1u, "access core 1: passes (both domains on, bus free)");
  Snap.Repair = 0xFFFF8023u;
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 0u && Chk.Item == 1u && Chk.Off == 0x290u,
        "access core 1 item 1: own domain off, 0x290=0xffff8023");
  Snap.Repair = 0xFFFF8063u;
  Snap.Idle = 0x00000020u;                           // 0x120 bit5 = 1
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Off == 0x120u && Chk.Val == 0x20u,
        "access core 1 item 2: bus still idle, 0x120=0x20");
  Snap.Idle = 0u;
  Snap.Gate48 = 0x00000001u;
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x8C0u,
        "access core 1 item 3: gate48 0x8c0=0x1");
  Snap.Gate48 = 0u;
  Snap.Rst48 = 0x00000010u;                          // bit4 = 1：H_RKVENC1
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 0u && Chk.Item == 4u && Chk.Off == 0xAC0u &&
        Chk.Val == 0x00000010u,
        "access core 1 item 4: rst48 0xac0=0x10");
  Snap.Rst48 = 0u;
  Snap.Gate47 = 0x00000020u;                         // bit5 = 1：核 0 的 aclk 关着，核 1 的链接门控挂在上头
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 0u && Chk.Item == 5u && Chk.Off == 0x8BCu &&
        Chk.Val == 0x00000020u,
        "access core 1 item 5: gate47 0x8bc=0x20 (core 0 aclk closed, core 1 links under it)");
  Snap.Gate47 = 0x00000040u;                         // 只关核 0 的核心时钟：核 1 不用它，不算不合格
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 1u,
        "access core 1 item 5: gate47 bit6 (core 0 core clock) is not required by core 1");
  Snap.Gate47 = 0u;

  // 9a. 核 0 能否下电：核 1 已断电（0x14C bit7 为 1、0x290 bit6 为 0）才通过；核 1 仍带电时拒绝。PD_VENC1 在
  //     PD_VENC0 下，核 1 的下电链没有走完时不能给核 0 断电
  Snap = In;
  Snap.Pwr = 0x0000FFB8u;                            // bit6 = 0：核 0 上电；bit7 = 1：核 1 断电
  Snap.Repair = 0xFFFF8023u;                         // bit5 = 1、bit6 = 0：只有核 0 上电
  Check(RkgVidVencCanPowerOff0(&Snap, &Chk) == 1u,
        "core 0 power-off: passes when core 1 is off (0x14c=0xffb8, 0x290=0xffff8023)");
  Snap.Pwr = 0x0000FF38u;                            // bit7 = 0：核 1 的断电请求没有置（核 1 仍上电）
  Snap.Repair = 0xFFFF8063u;                         // bit6 = 1：核 1 已上电
  Check(RkgVidVencCanPowerOff0(&Snap, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_PMU &&
        Chk.Off == 0x14Cu && Chk.Val == 0x0000FF38u,
        "core 0 power-off: refused at item 2 while core 1 is powered, 0x14c=0xff38");
  Snap.Pwr = 0x0000FFB8u;                            // 断电请求已置而 repair 位还是 1（核 1 的下电表没有走完）
  Check(RkgVidVencCanPowerOff0(&Snap, &Chk) == 0u && Chk.Item == 3u && Chk.Off == 0x290u &&
        Chk.Val == 0xFFFF8063u,
        "core 0 power-off: refused at item 3 while the core 1 repair bit is still set, 0x290=0xffff8063");
  Snap.Valid = 0u;
  Check(RkgVidVencCanPowerOff0(&Snap, &Chk) == 0u && Chk.Item == 1u,
        "core 0 power-off: invalid snapshot is refused first");

  Section("VID-PLAT-PWR venc seq");

  // 10. 六张表的形状与逐行内容
  Check(RKG_VID_VENC0_SEQ_UP_COUNT == 16u && RkgVidVenc0SeqUp[0].No == 1u &&
        RkgVidVenc0SeqUp[RKG_VID_VENC0_SEQ_UP_COUNT - 1u].No == 9u,
        "venc0 power-on table: 16 sub-steps, design steps 1..9");
  Check(RKG_VID_VENC0_SEQ_DOWN_COUNT == 6u && RkgVidVenc0SeqDown[0].No == 1u &&
        RkgVidVenc0SeqDown[RKG_VID_VENC0_SEQ_DOWN_COUNT - 1u].No == 3u,
        "venc0 power-off table: 6 sub-steps, design steps 1..3");
  Check(RKG_VID_VENC1_SEQ_UP_COUNT == 16u && RKG_VID_VENC1_SEQ_DOWN_COUNT == 6u &&
        RKG_VID_VENC_SEQ_RST_STEPS == 3u,
        "venc1 tables have the same shape; the reset table is 3 sub-steps");
  // 两核的五根复位线写成一个字面值：SOFTRST_CON(47)/(48) 的 bit2～6（H_RKVENCx_BIU、A_RKVENCx_BIU、H、A、
  //   CORE），不从被测的宏抄（宏写错时这里才失败得出）
  Check(RKG_VID_VENC_RST_LINES == 0x0000007Cu, "RKG_VID_VENC_RST_LINES is the literal 0x0000007c (bits 2..6)");
  VidVencCheckTable("venc0 up", VidVencUpExp0, 16u, RkgVidVenc0SeqUp);
  VidVencCheckTable("venc1 up", VidVencUpExp1, 16u, RkgVidVenc1SeqUp);
  VidVencCheckTable("venc0 down", VidVencDownExp0, 6u, RkgVidVenc0SeqDown);
  VidVencCheckTable("venc1 down", VidVencDownExp1, 6u, RkgVidVenc1SeqDown);
  VidVencCheckTable("venc0 reset", VidVencRstExp0, 3u, RkgVidVenc0SeqRst);
  VidVencCheckTable("venc1 reset", VidVencRstExp1, 3u, RkgVidVenc1SeqRst);

  // 11. [board] 两核依次上电、再反序下电：核 0 上电 6 笔（内存复位跳过）、核 1 上电 6 笔、核 1 下电 3 笔、
  //     核 0 下电 3 笔；每步之后用三项判定核对，最后回到"能否为编码单元上电"通过
  VidVencBoardIn(&In);
  VidVencSimInit(&Sim, &In);
  Base = Sim.NWr;
  Res = RkgVidVencSeqPowerOn(0u, &VidSimCb, &Sim, &Fail);
  Check(Res == 1u && Sim.NWr - Base == 6u,
        "[board] venc0 power-on completes with 6 writes (memory reset skipped, res %u)", Res);
  VidCheckWr(&Sim, Base, VidVencUp0Wr, 6u, "venc0 power-on");
  Check(Sim.Delay20 == 0u, "venc0 power-on: the memory reset sub-steps are skipped (0x1f8 bit14 was 1)");
  Check(Sim.Notify == 2u && Sim.Notify == VidJrnlPmu(&Sim),
        "before-write notify = the 2 PMU writes of the venc0 table: the driver's log-persist points");
  VidVencSimSnap(&Sim, &Snap);
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 1u, "[board] after the venc0 chain: can-access core 0 passes");
  Check(Sim.Cru[RKG_VID_CRU_SEL102 / 4u] == 0x0208u && Sim.Cru[RKG_VID_CRU_GATE47 / 4u] == 0u &&
        (Sim.Pmu[RKG_VID_PMU_PWR / 4u] & RKG_VID_VENC0_PWR_BIT) == 0u &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_VENC0_REPAIR_BIT) != 0u &&
        (Sim.Pmu[RKG_VID_PMU_IDLE / 4u] & RKG_VID_VENC0_IDLE_BIT) == 0u,
        "[board] state after venc0 power-on: sel 0x0208, five gates open, domain on, bus out of idle");
  Base = Sim.NWr;
  Res = RkgVidVencSeqPowerOn(1u, &VidSimCb, &Sim, &Fail);
  Check(Res == 1u && Sim.NWr - Base == 6u, "[board] venc1 power-on completes with 6 writes (res %u)", Res);
  VidCheckWr(&Sim, Base, VidVencUp1Wr, 6u, "venc1 power-on");
  VidVencSimSnap(&Sim, &Snap);
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 1u, "[board] after the venc1 chain: can-access core 1 passes");
  Check(Sim.Cru[RKG_VID_CRU_SEL104 / 4u] == 0x0208u && Sim.Cru[RKG_VID_CRU_GATE48 / 4u] == 0u &&
        (Sim.Pmu[RKG_VID_PMU_PWR / 4u] & RKG_VID_VENC1_PWR_BIT) == 0u &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_VENC1_REPAIR_BIT) != 0u,
        "[board] state after venc1 power-on: sel104 0x0208, seven gates open, domain on");
  Base = Sim.NWr;
  Res = RkgVidVencSeqPowerOff(1u, &VidSimCb, &Sim, &Fail);
  Check(Res == 1u && Sim.NWr - Base == 3u, "[board] venc1 power-off completes with 3 writes (res %u)", Res);
  VidCheckWr(&Sim, Base, VidVencDown1Wr, 3u, "venc1 power-off");
  VidVencSimSnap(&Sim, &Snap);
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 0u && (Snap.Pwr & RKG_VID_VENC1_PWR_BIT) != 0u &&
        Snap.Gate48 == RKG_VID_VENC1_GATES && (Snap.Idle & RKG_VID_VENC1_IDLE_BIT) != 0u,
        "[board] after venc1 power-off: domain off, seven gates closed, idle request stays (like vdec0)");
  Base = Sim.NWr;
  Res = RkgVidVencSeqPowerOff(0u, &VidSimCb, &Sim, &Fail);
  Check(Res == 1u && Sim.NWr - Base == 3u, "[board] venc0 power-off completes with 3 writes (res %u)", Res);
  VidCheckWr(&Sim, Base, VidVencDown0Wr, 3u, "venc0 power-off");
  VidVencSimSnap(&Sim, &Snap);
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 1u && (Snap.Pwr & RKG_VID_VENC0_PWR_BIT) != 0u &&
        Snap.Gate47 == RKG_VID_VENC0_GATES,
        "[board] after venc0 power-off: can-power-on passes again, five gates closed");

  // 12. 内存仍上电的变体（0x1F8 的 bit14、bit15 清零）：两核的上电各走到内存复位的六个子步（8 笔写、一次 20 µs）
  VidVencBoardIn(&In);
  In.MemStatus = 0x00FF3800u;
  VidVencSimInit(&Sim, &In);
  Base = Sim.NWr;
  Res = RkgVidVencSeqPowerOn(0u, &VidSimCb, &Sim, &Fail);
  Check(Res == 1u && Sim.NWr - Base == 8u && Sim.Delay20 == 1u,
        "venc0 power-on with the memory still on runs the reset sub-steps (8 writes, one 20us delay, res %u)", Res);
  VidCheckWr(&Sim, Base, VidVencUp0WrMem, 8u, "venc0 power-on(mem-on)");
  Base = Sim.NWr;
  Res = RkgVidVencSeqPowerOn(1u, &VidSimCb, &Sim, &Fail);
  Check(Res == 1u && Sim.NWr - Base == 8u && Sim.Delay20 == 2u,
        "venc1 power-on with the memory still on also runs the reset sub-steps (res %u)", Res);
  VidCheckWr(&Sim, Base, VidVencUp1WrMem, 8u, "venc1 power-on(mem-on)");

  // 13. 上电的每个失败分支：三处读回核对（第 1、2、3、9 步）、三处轮询超时（repair、ack、idle）与内存复位的
  //     四处（等链、等断电、等上电、上电写被翻转）。上电表内部的失败不回退（回退归上电链）。期望的读回值
  //     与最后读数同样写成字面值（0x73 五个门控、0xffff/0x0208 选源、0x4000 内存位、0x20/0x10 核 0 的 repair 与空闲位）
  VidVencBoardIn(&In);
  VidVencCaseUp("venc0 up step 1 gate47 read-back", &In, 0u, 1u, 1u, 0u, 0u, 0u, 1u, RKG_VID_SP_CRU,
                RKG_VID_CRU_GATE47, 0x00000073u, 0x00000072u, 1u);
  VidVencCaseUp("venc0 up step 2 sel102 read-back", &In, 0u, 2u, 1u, 0u, 0u, 0u, 2u, RKG_VID_SP_CRU,
                RKG_VID_CRU_SEL102, 0x00000208u, 0x00000209u, 2u);
  VidVencCaseUp("venc0 up step 3 gate47 read-back", &In, 0u, 3u, 1u, 0u, 0u, 0u, 3u, RKG_VID_SP_CRU,
                RKG_VID_CRU_GATE47, 0u, 0x00000001u, 3u);
  VidVencCaseUp("venc0 up step 7 poll repair on", &In, 0u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR,
                0xFFFF8003u, 7u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0x00000020u, 0xFFFF8003u, 4u);
  VidVencCaseUp("venc0 up step 8 poll ack off", &In, 0u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_ACK,
                0x00000FFEu, 8u, RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0u, 0x00000FFEu, 5u);
  VidVencCaseUp("venc0 up step 8 poll idle off", &In, 0u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE,
                0x00000FFEu, 8u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0u, 0x00000FFEu, 5u);
  VidVencCaseUp("venc0 up step 9 gate47 read-back", &In, 0u, 6u, 1u, 0u, 0u, 0u, 9u, RKG_VID_SP_CRU,
                RKG_VID_CRU_GATE47, 0u, 0x00000001u, 6u);
  In.MemStatus = 0x00FF3800u;
  VidVencCaseUp("venc0 up step 6 poll chain on", &In, 0u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN, 0u,
                6u, RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN, 0x00004000u, 0x00000000u, 4u);
  VidVencCaseUp("venc0 up step 6 poll mem off", &In, 0u, 5u, 0x40u, 0u, 0u, 0u, 6u, RKG_VID_SP_PMU,
                RKG_VID_PMU_MEMSTATUS, 0x00004000u, 0x00FF3800u, 5u);
  VidVencCaseUp("venc0 up step 6 poll mem on", &In, 0u, 6u, 0x40u, 0u, 0u, 0u, 6u, RKG_VID_SP_PMU,
                RKG_VID_PMU_MEMSTATUS, 0u, 0x00FF7800u, 6u);
  VidVencCaseUp("venc0 up step 6 power write flipped", &In, 0u, 4u, 0x40u, 0u, 0u, 0u, 6u, RKG_VID_SP_PMU,
                RKG_VID_PMU_CHAIN, 0x00004000u, 0xFF0007FFu, 4u);
  // 核 1 的同一组失败分支（位号：七个门控 0x7f、repair 0x40、空闲 0x20、内存 0x8000）
  VidVencBoardIn(&In);
  VidVencCaseUp("venc1 up step 1 gate48 read-back", &In, 1u, 1u, 1u, 0u, 0u, 0u, 1u, RKG_VID_SP_CRU,
                RKG_VID_CRU_GATE48, 0x0000007Fu, 0x0000007Eu, 1u);
  VidVencCaseUp("venc1 up step 2 sel104 read-back", &In, 1u, 2u, 1u, 0u, 0u, 0u, 2u, RKG_VID_SP_CRU,
                RKG_VID_CRU_SEL104, 0x00000208u, 0x00000209u, 2u);
  VidVencCaseUp("venc1 up step 3 gate48 read-back", &In, 1u, 3u, 1u, 0u, 0u, 0u, 3u, RKG_VID_SP_CRU,
                RKG_VID_CRU_GATE48, 0u, 0x00000001u, 3u);
  VidVencCaseUp("venc1 up step 7 poll repair on", &In, 1u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR,
                0xFFFF8023u, 7u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0x00000040u, 0xFFFF8023u, 4u);
  VidVencCaseUp("venc1 up step 8 poll ack off", &In, 1u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_ACK,
                0x00000FFEu, 8u, RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0u, 0x00000FFEu, 5u);
  VidVencCaseUp("venc1 up step 8 poll idle off", &In, 1u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE,
                0x00000FFEu, 8u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0u, 0x00000FFEu, 5u);
  VidVencCaseUp("venc1 up step 9 gate48 read-back", &In, 1u, 6u, 1u, 0u, 0u, 0u, 9u, RKG_VID_SP_CRU,
                RKG_VID_CRU_GATE48, 0u, 0x00000001u, 6u);
  In.MemStatus = 0x00FF3800u;
  VidVencCaseUp("venc1 up step 6 poll chain on", &In, 1u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN, 0u,
                6u, RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN, 0x00008000u, 0x00000000u, 4u);
  VidVencCaseUp("venc1 up step 6 poll mem off", &In, 1u, 5u, 0x80u, 0u, 0u, 0u, 6u, RKG_VID_SP_PMU,
                RKG_VID_PMU_MEMSTATUS, 0x00008000u, 0x00FF3800u, 5u);
  VidVencCaseUp("venc1 up step 6 poll mem on", &In, 1u, 6u, 0x80u, 0u, 0u, 0u, 6u, RKG_VID_SP_PMU,
                RKG_VID_PMU_MEMSTATUS, 0u, 0x00FFB800u, 6u);

  // 14. 下电的每个失败分支：两处轮询超时（ack、idle、repair）与第 3 步的读回核对；下电任一步失败不再继续
  VidVencCaseDown("venc0 down step 1 poll ack on", 0u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0u,
                  1u, RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0x00000010u, 0x00000000u, 1u);
  VidVencCaseDown("venc0 down step 1 poll idle on", 0u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0u,
                  1u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0x00000010u, 0x00000000u, 1u);
  VidVencCaseDown("venc0 down step 2 poll repair off", 0u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR,
                  0xFFFF8023u, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0u, 0xFFFF8023u, 2u);
  VidVencCaseDown("venc0 down step 3 gate47 read-back", 0u, 3u, 1u, 0u, 0u, 0u, 3u, RKG_VID_SP_CRU,
                  RKG_VID_CRU_GATE47, 0x00000073u, 0x00000072u, 3u);
  VidVencCaseDown("venc1 down step 1 poll ack on", 1u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0u,
                  1u, RKG_VID_SP_PMU, RKG_VID_PMU_ACK, 0x00000020u, 0x00000000u, 1u);
  VidVencCaseDown("venc1 down step 1 poll idle on", 1u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0u,
                  1u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0x00000020u, 0x00000000u, 1u);
  VidVencCaseDown("venc1 down step 2 poll repair off", 1u, 0u, 0u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR,
                  0xFFFF8063u, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0u, 0xFFFF8063u, 2u);

  Section("VID-PLAT-RST venc");

  // 15. [board] 两核的 CRU 复位：各 2 笔写（拉住、撤销）与一次 5 µs 延时，复位之后 SOFTRST_CON 回到 0
  VidVencBoardIn(&In);
  VidVencSimInit(&Sim, &In);
  Base = Sim.NWr;
  Res = RkgVidVencSeqReset(0u, &VidSimCb, &Sim, &Fail);
  Check(Res == 1u && Sim.NWr - Base == 2u && Sim.Delay5 == 1u,
        "[board] venc0 cru reset completes with 2 writes and one 5us delay (res %u)", Res);
  VidCheckWr(&Sim, Base, VidVencRstWr0, 2u, "venc0 reset");
  Check(Sim.Cru[RKG_VID_CRU_RST47 / 4u] == 0u, "[board] after venc0 reset: rst47 back to 0");
  Base = Sim.NWr;
  Res = RkgVidVencSeqReset(1u, &VidSimCb, &Sim, &Fail);
  Check(Res == 1u && Sim.NWr - Base == 2u && Sim.Delay5 == 2u,
        "[board] venc1 cru reset completes with 2 writes and one 5us delay (res %u)", Res);
  VidCheckWr(&Sim, Base, VidVencRstWr1, 2u, "venc1 reset");
  Check(Sim.Cru[RKG_VID_CRU_RST48 / 4u] == 0u, "[board] after venc1 reset: rst48 back to 0");

  // 16. 复位表的两个失败分支：拉住那一笔读回不过、撤销那一笔读回不过；两种都补一笔撤销，最终 SOFTRST_CON(47)
  //     回到 0（单元不留在复位保持）
  VidVencBoardIn(&In);
  VidVencSimInit(&Sim, &In);
  Base = Sim.NWr;
  Sim.CorruptWr = Base + 1u;
  Sim.CorruptXor = 0x70u;
  Res = RkgVidVencSeqReset(0u, &VidSimCb, &Sim, &Fail);
  Check(Res == 0u && Fail.Step == 1u && Fail.Space == RKG_VID_SP_CRU && Fail.Off == RKG_VID_CRU_RST47 &&
        Fail.Expect == 0x70u && Fail.Last == 0u && Fail.Polls == 1u,
        "venc reset step 1 read-back: fails at step 1 (cru 0xabc expect 0x70 last 0)");
  Check(Sim.NWr - Base == 2u && Sim.Cru[RKG_VID_CRU_RST47 / 4u] == 0u && Sim.Delay5 == 0u,
        "venc reset step 1 failure: the compensation release puts rst47 back to 0 (2 writes)");
  VidVencSimInit(&Sim, &In);
  Base = Sim.NWr;
  Sim.CorruptWr = Base + 2u;
  Sim.CorruptXor = 0x70u;
  Res = RkgVidVencSeqReset(0u, &VidSimCb, &Sim, &Fail);
  Check(Res == 0u && Fail.Step == 3u && Fail.Off == RKG_VID_CRU_RST47 && Fail.Expect == 0u &&
        Fail.Last == 0x70u && Fail.Polls == 1u,
        "venc reset step 3 read-back: fails at step 3 (cru 0xabc expect 0 last 0x70)");
  Check(Sim.NWr - Base == 3u && Sim.Cru[RKG_VID_CRU_RST47 / 4u] == 0u && Sim.Delay5 == 1u,
        "venc reset step 3 failure: the compensation release puts rst47 back to 0 (3 writes)");

  // 17. 软复位的步骤表：8 个子步逐行对照厂商 rkvenc_soft_reset 的写序；成功时 6 笔写、一次 5 µs 延时，结束时 0x014
  //     回到 0、0x028 写过 0xFFFFFFFF、0x02C 为 0；第 3 步等不到 bit2 时（轮询上限 5 次，约 5 µs，厂商的上限 5 µs）
  //     结果为"超时"而不是失败：后五步照样执行，写序与成功时逐笔相同
  VidVencCheckTable("venc soft reset", VidVencSoftRstExp, RKG_VID_VENC_SOFT_RST_STEPS, RkgVidVencSeqSoftRst);
  Check(RKG_VID_VENC_RST_POLLS == 5u && RKG_VID_VENC_SOFT_RST_STEPS == 8u && RKG_VID_VENC_SOFT_WAIT_STEPS == 3u &&
        RKG_VID_VENC_SOFT_WAIT_STEP == 3u,
        "venc soft reset: 8 sub-steps, the safe-clear wait (step 3) polls 5 times of 1 us (the vendor waits 5 us)");
  Check(RKG_VID_VENC_SOFT_FAILED == 0u && RKG_VID_VENC_SOFT_DONE == 1u && RKG_VID_VENC_SOFT_TIMEOUT == 2u,
        "venc soft reset results: 0 failed, 1 done, 2 timeout (a timeout is not a failure)");
  VidVencBoardIn(&In);
  VidVencSimInit(&Sim, &In);
  Base = Sim.NWr;
  Res = RkgVidVencSeqSoftReset(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_VENC_SOFT_DONE && Sim.NWr - Base == 6u && Sim.Delay5 == 1u,
        "[board] soft reset: six writes and one 5 us delay, no read-back (res %u)", Res);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_VENC, 0x024u, 0x000003FFu) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_VENC, 0x014u, 0x00000001u) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_VENC, 0x014u, 0x00000002u) &&
        VidWrIs(&Sim, Base + 3u, RKG_VID_SP_VENC, 0x014u, 0x00000000u) &&
        VidWrIs(&Sim, Base + 4u, RKG_VID_SP_VENC, 0x028u, 0xFFFFFFFFu) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_VENC, 0x02Cu, 0x00000000u),
        "venc soft reset: mask 0x3ff, 0x014 = 1/2/0, clear 0xffffffff, status 0");
  Check(Sim.Vec[0x014u / 4u] == 0u && Sim.Vec[0x024u / 4u] == 0x000003FFu && Sim.Vec[0x02Cu / 4u] == 0u,
        "venc soft reset: the core ends idle with all interrupts masked and its status cleared");
  // 开发板实测：编码核刚上电时 0x02C 恒为 0x00000000（1000 次轮询 bit2 都不置起）。冻结 0x02C 为这个读数：
  //   结果为超时，Fail 留第 3 步（偏移 0x02C、期望 bit2、最后读数 0、轮询 5 次），六笔写与 5 µs 延时都照样执行
  VidVencSimInit(&Sim, &In);
  Base = Sim.NWr;
  VidSimFreeze(&Sim, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0x00000000u);
  Res = RkgVidVencSeqSoftReset(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_VENC_SOFT_TIMEOUT && Fail.Step == 3u && Fail.Space == RKG_VID_SP_VENC &&
        Fail.Off == RKG_VID_VENC_CORE_STATUS && Fail.Expect == RKG_VID_VENC_ST_SAFE && Fail.Last == 0u &&
        Fail.Polls == RKG_VID_VENC_RST_POLLS && Sim.Delay1 == RKG_VID_VENC_RST_POLLS,
        "[board] venc soft reset: 0x02c stays 0x00000000 (board) -> timeout at step 3 after 5 polls of 1 us (res %u)",
        Res);
  Check(Sim.NWr - Base == 6u && Sim.Delay5 == 1u && Sim.Vec[0x014u / 4u] == RKG_VID_VENC_CLR_IDLE &&
        Sim.Vec[0x028u / 4u] == 0xFFFFFFFFu,
        "[board] venc soft reset timeout: the remaining steps still run (six writes, one 5 us delay, 0x014 back to 0)");
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_VENC, 0x024u, 0x000003FFu) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_VENC, 0x014u, 0x00000001u) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_VENC, 0x014u, 0x00000002u) &&
        VidWrIs(&Sim, Base + 3u, RKG_VID_SP_VENC, 0x014u, 0x00000000u) &&
        VidWrIs(&Sim, Base + 4u, RKG_VID_SP_VENC, 0x028u, 0xFFFFFFFFu) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_VENC, 0x02Cu, 0x00000000u),
        "venc soft reset timeout: the write order equals the vendor's (0x024, 0x014 = 1, poll, 0x014 = 2, 0, 0x028, "
        "0x02c)");
  VidVencSimInit(&Sim, &In);
  Base = Sim.NWr;
  Sim.CorruptWr = Base + 2u;
  Sim.CorruptXor = 0x00000004u;
  Res = RkgVidVencSeqSoftReset(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_VENC_SOFT_TIMEOUT && Fail.Step == 3u && Fail.Polls == RKG_VID_VENC_RST_POLLS &&
        Sim.NWr - Base == 6u,
        "venc soft reset: a status read that never shows bit2 times out the same way (injected 0x02c)");
  // 第 3 步读到 0x00000004（bit2 置起）：第一次读即通过，结果为完成，轮询 1 次、没有 1 µs 等待
  VidVencSimInit(&Sim, &In);
  Base = Sim.NWr;
  VidSimFreeze(&Sim, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0x00000004u);
  Res = RkgVidVencSeqSoftReset(&VidSimCb, &Sim, &Fail);
  Check(Res == RKG_VID_VENC_SOFT_DONE && Fail.Step == 3u && Fail.Polls == 1u && Sim.Delay1 == 0u &&
        Sim.NWr - Base == 6u,
        "venc soft reset: 0x02c reads 0x00000004 on the first poll -> done, no wait (res %u)", Res);

  // 18. 两核上电表的执行器入口在核 0 未上电时并不断言（前提由调用者按"能否为编码核 1 上电"判定），
  //     核 1 的拒绝在判定一侧——这里只核对入参 Core 的取值把表选对：Core = 0 不写 GATE_CON(48)。
  VidVencSimInit(&Sim, &In);
  Res = RkgVidVencSeqPowerOn(0u, &VidSimCb, &Sim, &Fail);
  Check(Res == 1u && Sim.Cru[RKG_VID_CRU_GATE48 / 4u] == 0u && Sim.Cru[RKG_VID_CRU_SEL104 / 4u] == 0x8088u,
        "venc0 power-on never touches gate48 or sel104 (the core 1 registers)");
  Check(Sim.Cru[RKG_VID_CRU_SEL102 / 4u] == 0x0208u && Sim.Cru[RKG_VID_CRU_GATE47 / 4u] == 0u,
        "venc0 power-on writes sel102 0x0208 and leaves gate47 open");
}

// =====================================================================================================================
// VID-PLAT-PWR switch（电源域与时钟的开关与接线）：Parameters\VideoEnable 的取值换算成"这一次要不要上电"
//   （RkgVidSwitchPlan，video_hw.c 的 vidSwitchRead 用同一份）与上电链某一步失败之后要关什么
//   （RkgVidUpFailPlan，vidBringUp 用同一份）。规则见 docs\video\platform\power-clock\design.md 的"开关
//   VideoEnable"与"失败只关视频"两节。值 2 的两个失败分支里，刷新失败的输入取开发板实测的状态码；其余取值按
//   DWORD 语义输入 0、1、2、3 与"未指定"0xFFFFFFFF。
// =====================================================================================================================

void
TestVidSwitch (void)
{
  RKG_VID_SW      Sw;
  RKG_VID_UP_FAIL Plan;
  const wchar_t  *Name = RKG_VID_SW_EN_REG_NAME;
  static const wchar_t Want[] = L"VideoEnable";
  uint32_t        FlushSt;
  uint32_t        I;
  uint32_t        Same;
  uint32_t        Bad;

  Section("VID-PLAT-PWR switch");

  // 1. 开关名与三个取值：注册表 Parameters 子键下的 DWORD，启动设备与每次回到 D0 时读
  Same = 1u;
  for (I = 0u; I < sizeof(Want) / sizeof(Want[0]); I++) {
    if (Name[I] != Want[I]) {
      Same = 0u;
      break;
    }
  }
  Check(Same == 1u, "switch name is Parameters\\VideoEnable (DWORD, read at start device and at every D0)");
  Check(RKG_VID_SW_REG_OFF == 0u && RKG_VID_SW_REG_ON == 1u && RKG_VID_SW_REG_ONCE == 2u,
        "switch values: 0 = off, 1 = on, 2 = one-shot on (write 0 back and flush, both must succeed)");

  // 2. 没有这个值、值为 0：不上电，不写注册表，也不写日志（缺省路径的日志与没有这个开关时相同）
  Check(RkgVidSwitchPlan(0u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "no value: the video unit stays off, nothing is written back and no line is logged");
  Check(RkgVidSwitchPlan(1u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "value 0: the video unit stays off, nothing is written back, no line is logged");

  // 3. 值 1：上电，不动注册表
  Check(RkgVidSwitchPlan(1u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_ON && Sw.On == 1u && Sw.WriteBack == 0u,
        "value 1: power the video unit at start device and at every D0, the registry value is left alone");

  // 4. 值 2：先写回 0 并刷新，两步都成功才上电；任一步失败时本次不上电
  Check(RkgVidSwitchPlan(1u, 2u, 1u, 1u, &Sw) == RKG_VID_SW_R_ONCE_ON && Sw.On == 1u && Sw.WriteBack == 1u,
        "value 2: write 0 back and flush first, then power the video unit once");
  // 开发板实测：开机早期（会话管理器之前）ZwFlushKey 回 STATUS_REGISTRY_IO_FAILED 0xC000014D。驱动按 NT_SUCCESS
  //   判两步，这里用同一个判据把状态码换成布尔值：写回成功、刷新失败 -> 本次不上电
  FlushSt = 0xC000014Du;
  Check(RkgVidSwitchPlan(1u, 2u, 1u, (uint32_t)((FlushSt & 0x80000000u) == 0u) ? 1u : 0u, &Sw) ==
        RKG_VID_SW_R_ONCE_FLUSH && Sw.On == 0u && Sw.WriteBack == 1u,
        "[board] value 2 with ZwFlushKey = STATUS_REGISTRY_IO_FAILED (0xc000014d): the video unit stays off this time");
  Check(RkgVidSwitchPlan(1u, 2u, 0u, 0u, &Sw) == RKG_VID_SW_R_ONCE_SET && Sw.On == 0u && Sw.WriteBack == 1u,
        "value 2 with the write-back of 0 failed: the video unit stays off and the failed step is the write-back");

  // 5. 非法值按 0 处理：3 与"未指定"0xFFFFFFFF 各判一次（原因行要写收到的取值）
  Check(RkgVidSwitchPlan(1u, 3u, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u && Sw.WriteBack == 0u,
        "value 3 is not 0, 1 or 2: treated as 0, the video unit stays off");
  Check(RkgVidSwitchPlan(1u, 0xFFFFFFFFu, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "value 0xffffffff (unspecified) is treated as 0, the video unit stays off");
  // 值读不出来或不是 REG_DWORD：按 0 处理，原因由调用方写（RkgVidSwitchPlan 不返回 RKG_VID_SW_R_READ）
  // 只有 1 与 2 会上电；换算不会返回"值读不出来"那个原因——它由调用方在换算之前判
  Bad = 0u;
  for (I = 0u; I < 8u; I++) {
    (void)RkgVidSwitchPlan(1u, I, 1u, 1u, &Sw);
    if (Sw.Reason == RKG_VID_SW_R_READ ||
        (Sw.On != 0u && I != RKG_VID_SW_REG_ON && I != RKG_VID_SW_REG_ONCE)) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u, "only values 1 and 2 switch the unit on, and the read-failure reason never comes from the mapping");

  // 6. 上电链各阶段失败之后要关什么（design.md"失败只关视频"）：第 1、2 步没有电源与分页要收，第 3～6 步只下电，
  //    第 7 步还要关闭两组分页
  Check(RkgVidUpFailPlan(RKG_VID_UP_STAGE_NONE, &Plan) == RKG_VID_UP_STAGE_NONE && Plan.Groups == 0u &&
        Plan.PowerOff == 0u, "stage 0 (no failure): nothing to turn off");
  Check(RkgVidUpFailPlan(RKG_VID_UP_STAGE_PWRCHK, &Plan) == RKG_VID_UP_STAGE_PWRCHK && Plan.Groups == 0u &&
        Plan.PowerOff == 0u, "stage 1 (power-on check refused): no register was written, nothing to turn off");
  Check(RkgVidUpFailPlan(RKG_VID_UP_STAGE_PWRSEQ, &Plan) == RKG_VID_UP_STAGE_PWRSEQ && Plan.Groups == 0u &&
        Plan.PowerOff == 0u, "stage 2 (power-on sequence): it has rolled back to off, no second power-off");
  Check(RkgVidUpFailPlan(RKG_VID_UP_STAGE_ACCCHK, &Plan) == RKG_VID_UP_STAGE_ACCCHK && Plan.Groups == 0u &&
        Plan.PowerOff == 1u, "stage 3 (access check refused): only the power-off sequence is left to run");
  Check(RkgVidUpFailPlan(RKG_VID_UP_STAGE_RESET, &Plan) == RKG_VID_UP_STAGE_RESET && Plan.Groups == 0u &&
        Plan.PowerOff == 1u, "stage 4 (soft reset): power off again, no paging to close");
  Check(RkgVidUpFailPlan(RKG_VID_UP_STAGE_HARD, &Plan) == RKG_VID_UP_STAGE_HARD && Plan.Groups == 0u &&
        Plan.PowerOff == 1u, "stage 5 (hard reset): the reset lines were released, no paging to close");
  Check(RkgVidUpFailPlan(RKG_VID_UP_STAGE_MMU, &Plan) == RKG_VID_UP_STAGE_MMU && Plan.Groups == 0u &&
        Plan.PowerOff == 1u, "stage 6 (paging on): the reset entry already closed the groups it opened");
  Check(RkgVidUpFailPlan(RKG_VID_UP_STAGE_READ, &Plan) == RKG_VID_UP_STAGE_READ &&
        Plan.Groups == RKG_VID_MMU_GROUPS && Plan.PowerOff == 1u,
        "stage 7 (readings): close both paging groups first, then power off");
  Check(RkgVidUpFailPlan(RKG_VID_UP_STAGE_IRQ, &Plan) == RKG_VID_UP_STAGE_IRQ &&
        Plan.Groups == RKG_VID_MMU_GROUPS && Plan.PowerOff == 1u,
        "stage 9 (interrupt mask opened): mask first, then close both paging groups and power off");
}

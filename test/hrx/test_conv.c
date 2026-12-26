// test_conv.c：hosttest_hrx 的用例之一，覆盖格式转换——转换计划与整帧转换、分段耗时直方图、选核、BGR24 NEON
//   逐字节等价、分带、转换线程池的停止与专用线程的排空。
// 各组的说明见下面"单测组"一段。本文件单独编译，同 test/hosttest_hrx.c、其余 test/hrx/test_*.c 与 hdmirx、driver
//   下的 4 份源文件链接成 hosttest_hrx.exe（test/run-hrx.ps1）；节的先后由 hosttest_hrx.c 的 main 决定。
//   跨文件共用的类型、夹具与各节入口在 hosttest_hrx.h 声明；只在本文件用到的辅助保持 static。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（原 test/hosttest_hrx.c 文件头的对应段落）：
// - HRX-CAP-FDMA-CONV（格式转换，hrx_conv.h / hrx_conv.c 的 HrxConvPlanInit、HrxConvFrame 与
//   HrxConvFillBlack）：色度与缩放规则按 frame-dma/design.md 的"格式转换"一节，
//   平均的取整 2 个 (a+b+1)>>1、4 个 (a+b+c+d+2)>>2；YCbCr 到 RGB32 与 RGB 到 YCbCr 的公式
//   与系数见 design.md"色彩"一节。覆盖：NV16 到 NV12 的上下两行平均（4×2 的源，UV 第 0 行
//   (10, 200)、第 1 行 (13, 203) → (12, 202)）、NV24 到 NV12 的 2×2 平均（2×2 块的 Cb 为
//   10、11、12、13 → 12）、NV12 到 NV12 不缩放逐字节相同（源行距 1920，输出行距 1920 与 2048
//   两种，行距填充不写）、NV12 到 YUY2 的交织与第 0、1 行用同一行色度、缩放映射表
//   （1920×1080→1280×720 的 MapX[1279] = 1918、MapY[719] = 1078，1280×720→1920×1080 的
//   MapX[1919] = 1279、MapY[1079] = 719）与 4×2→2×2、2×2→4×2 的整帧缩放、黑帧三种输出的
//   首 8 字节与 RGB32 自下而上（第 0 行写在末行）、YCbCr 到 RGB32 的有限/全范围与两种标准
//   （design.md"色彩"一节表的再转回值与全范围三条，NV24 逐像素色度一行核四个值）、BGR24 输入
//   的三个输出（九行色彩值表两种标准的 RGB 到 YCbCr 与再转回 RGB、有限范围展开 16 → 0、
//   235 → 255、126 → 128、10 → 0、240 → 255、到 RGB32 自下而上 2×2 的逐字节结果、到 NV12
//   与 YUY2 的 2×2 与水平色度平均）、输出宽 1919 等七条拒绝。真实输入：开发板实测的 1080p
//   读数（BoardRawDiag）解码出的信号描述——源是 BGR24，计划生成选到 BT.709、全范围不展开
//   的一组；同一时序按 4:2:0 反推一份（宽高取开发板读数，色彩格式改 4:2:0，不是开发板读数）
//   用于缩放计划。
#include "hosttest_hrx.h"

__declspec(dllimport) int __stdcall QueryPerformanceCounter(long long *lpPerformanceCount);
__declspec(dllimport) int __stdcall QueryPerformanceFrequency(long long *lpFrequency);

// =====================================================================================================================
// 格式转换（HRX-CAP-FDMA-CONV，hrx_conv.h / hrx_conv.c 的 HrxConvPlanInit、HrxConvFrame 与
// HrxConvFillBlack）。色度与缩放规则按 frame-dma/design.md 的"格式转换"一节，
// 平均的取整 2 个 (a+b+1)>>1、4 个 (a+b+c+d+2)>>2；YCbCr 到 RGB32 与 RGB 到 YCbCr 的公式
// 与系数见 design.md"色彩"一节。真实输入见文件头的本组说明：开发板实测的 1080p 读数解码出
// 的信号描述（BGR24 源，计划生成选到 BT.709、全范围不展开的一组）与同一时序按 4:2:0 反推的
// 信号描述。
// =====================================================================================================================
void
TestConv (void)
{
  HRX_SIGNAL sig;
  HRX_SIGNAL boardSig;
  HRX_FRAME_LAYOUT lay;
  HRX_CONV_PLAN plan;
  uint32_t status;
  uint32_t i;
  uint32_t j;
  uint32_t y;
  uint32_t u;
  uint32_t v;
  int same;

  // 全尺寸的缓冲与映射表（NV12 1920×1080：源与紧密输出各 3 110 400 字节，行距 2048 的输出
  // 3 317 760 字节）：静态数组不占栈。映射表 4 × (1920 + 1080) = 12 000 字节。
  static uint8_t  SrcNv12Full[3110400u];
  static uint8_t  DstNv12Full[3110400u];
  static uint8_t  DstNv12Pad[3317760u];
  static uint8_t  SrcRgbFull[6225920u];
  static uint8_t  DstRgbFull[8294408u];
  static uint32_t MapFull[3000u];
  static uint32_t MapS[16u];
  static uint8_t  SrcS[1024u];  // 小情形的源（最大的是 8×4 的 NV12：Y 平面 256 字节 + UV 128）
  static uint8_t  DstS[64u];
  // 九行色彩值表（design.md"色彩"一节；期望值由脚本按同一公式算出）：每行 = 输入的 B、G、R；
  // BT.601 的 Y、Cb、Cr 与再转回 RGB 的 B、G、R；BT.709 同。
  static const uint32_t ColorTable[9][15] = {
      { 255, 255, 255,  235, 128, 128,  255, 255, 255,  235, 128, 128,  255, 255, 255 },
      { 191, 191, 191,  180, 128, 128,  191, 191, 191,  180, 128, 128,  191, 191, 191 },
      {   0, 191, 191,  161,  44, 141,    0, 191, 190,  168,  44, 135,    0, 191, 189 },
      { 191, 191,   0,  131, 156,  44,  190, 191,   0,  145, 147,  44,  190, 191,   0 },
      {   0, 191,   0,  112,  73,  58,    1, 190,   0,  133,  64,  52,    1, 190,   0 },
      { 191,   0, 191,   84, 183, 198,  190,   1, 191,   63, 192, 204,  190,   1, 191 },
      {   0,   0, 191,   65, 100, 212,    1,   0, 191,   51, 109, 212,    1,   0, 191 },
      { 191,   0,   0,   35, 212, 115,  191,   0,   1,   28, 212, 121,  191,   0,   1 },
      {   0,   0,   0,   16, 128, 128,    0,   0,   0,   16, 128, 128,    0,   0,   0 },
  };

  Section ("conv");

  // ---- 情形 3（NV12 到 NV12 不缩放）：源行距 1920（1920 按 64 取整不变），全部字节填确定性
  // 图案。输出行距 1920 的转换逐字节相同；输出行距 2048 的可见字节相同、每行的填充不动。
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.YStride == 1920u &&
         lay.UvOffset == 2073600u && lay.UvStride == 1920u && lay.UvRows == 540u,
         "1920x1080 4:2:0 layout: y stride 1920, uv at 2073600 stride 1920 rows 540");
  for (i = 0u; i < 3110400u; i++) {
    SrcNv12Full[i] = (uint8_t)(i * 7u + 13u);
  }
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                            MapFull, sizeof (MapFull));
  Check (status == HRX_CONV_OK, "plan for 1920x1080 NV12 -> NV12 stride 1920 (status %u)", status);
  memset (DstNv12Full, 0xA5, sizeof (DstNv12Full));
  HrxConvFrame (&plan, SrcNv12Full, SrcNv12Full + lay.UvOffset, DstNv12Full);
  Check (memcmp (DstNv12Full, SrcNv12Full, 3110400u) == 0,
         "NV12 -> NV12 without scaling, stride 1920: the output is byte-identical");

  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 2048u, 0u,
                            MapFull, sizeof (MapFull));
  Check (status == HRX_CONV_OK, "plan for NV12 -> NV12 with output stride 2048 (status %u)", status);
  memset (DstNv12Pad, 0xA5, sizeof (DstNv12Pad));
  HrxConvFrame (&plan, SrcNv12Full, SrcNv12Full + lay.UvOffset, DstNv12Pad);
  same = 1;
  for (y = 0u; y < 1080u; y++) {
    if (memcmp (DstNv12Pad + y * 2048u, SrcNv12Full + y * 1920u, 1920u) != 0) {
      same = 0;
    }
    for (j = 1920u; j < 2048u; j++) {
      if (DstNv12Pad[y * 2048u + j] != 0xA5u) {
        same = 0;
      }
    }
  }
  for (v = 0u; v < 540u; v++) {
    if (memcmp (DstNv12Pad + 2211840u + v * 2048u, SrcNv12Full + 2073600u + v * 1920u, 1920u) != 0) {
      same = 0;
    }
    for (j = 1920u; j < 2048u; j++) {
      if (DstNv12Pad[2211840u + v * 2048u + j] != 0xA5u) {
        same = 0;
      }
    }
  }
  Check (same == 1,
         "NV12 -> NV12 with output stride 2048: the visible bytes match and the stride padding stays 0xA5");

  // ---- 情形 1（NV16 到 NV12：UV 取上下两行的平均）。4×2 的源，Y 全 100，UV 第 0 行的两个
  // 样本都是 (Cb, Cr) = (10, 200)、第 1 行都是 (13, 203)：输出 4×2 NV12 的两个样本都是
  // (12, 202)（(10 + 13 + 1) >> 1 = 12，(200 + 203 + 1) >> 1 = 202）。
  MakeSignal (&sig, 1u, 4u, 2u, 0u, HRX_COLOR_FMT_422, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.YStride == 64u &&
         lay.UvOffset == 128u && lay.UvStride == 64u && lay.UvRows == 2u,
         "4x2 4:2:2 layout: y stride 64, uv at 128 stride 64 rows 2");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 100, 128u);
  SrcS[128] = 10u;
  SrcS[129] = 200u;
  SrcS[130] = 10u;
  SrcS[131] = 200u;
  SrcS[192] = 13u;
  SrcS[193] = 203u;
  SrcS[194] = 13u;
  SrcS[195] = 203u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 4u, 2u, 4u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.MapXLen == 4u && plan.MapYLen == 2u,
         "plan for 4x2 NV16 -> NV12 (status %u)", status);
  memset (DstS, 0xA5, 8u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 100u && DstS[1] == 100u && DstS[2] == 100u && DstS[3] == 100u &&
         DstS[4] == 100u && DstS[5] == 100u && DstS[6] == 100u && DstS[7] == 100u,
         "NV16 -> NV12: Y is copied row by row (all 100)");
  Check (DstS[8] == 12u && DstS[9] == 202u && DstS[10] == 12u && DstS[11] == 202u,
         "NV16 -> NV12: UV is the average of the two source chroma rows, (10+13+1)>>1 = 12, (200+203+1)>>1 = 202");

  // ---- 情形 2（NV24 到 NV12：UV 取 2×2 的平均）。4×2 的源，两个 2×2 块的 Cb 都是
  // 10、11、12、13：输出 NV12 的两个样本的 Cb 都是 12（(10 + 11 + 12 + 13 + 2) >> 2 = 12）；
  // Cr 200、201、202、203 → 202。
  MakeSignal (&sig, 1u, 4u, 2u, 0u, HRX_COLOR_FMT_444, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u &&
         lay.UvStride == 64u && lay.UvRows == 2u,
         "4x2 4:4:4 layout: uv at 128 stride 64 rows 2");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 90, 128u);
  SrcS[128] = 10u;
  SrcS[129] = 200u;
  SrcS[130] = 11u;
  SrcS[131] = 201u;
  SrcS[132] = 10u;
  SrcS[133] = 200u;
  SrcS[134] = 11u;
  SrcS[135] = 201u;
  SrcS[192] = 12u;
  SrcS[193] = 202u;
  SrcS[194] = 13u;
  SrcS[195] = 203u;
  SrcS[196] = 12u;
  SrcS[197] = 202u;
  SrcS[198] = 13u;
  SrcS[199] = 203u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 4u, 2u, 4u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK, "plan for 4x2 NV24 -> NV12 (status %u)", status);
  memset (DstS, 0xA5, 12u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 90u && DstS[3] == 90u && DstS[7] == 90u,
         "NV24 -> NV12: Y is copied (all 90)");
  Check (DstS[8] == 12u && DstS[9] == 202u && DstS[10] == 12u && DstS[11] == 202u,
         "NV24 -> NV12: UV is the 2x2 average, (10+11+12+13+2)>>2 = 12, (200+201+202+203+2)>>2 = 202");

  // ---- 情形 4（NV12 到 YUY2）：Y 与 Cb、Cr 交织，第 0、1 行用同一行色度（UV 第 0 行的
  // 四个样本都是 (30, 40)），第 2、3 行用 UV 第 1 行（都是 (50, 60)）。Y(x, y) = 50 + 64y + x。
  MakeSignal (&sig, 1u, 8u, 4u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.YStride == 64u &&
         lay.UvOffset == 256u && lay.UvRows == 2u,
         "8x4 4:2:0 layout: y stride 64, uv at 256 rows 2");
  memset (SrcS, 0, sizeof (SrcS));
  for (i = 0u; i < 256u; i++) {
    SrcS[i] = (uint8_t)(50u + i);
  }
  for (u = 0u; u < 4u; u++) {
    SrcS[256u + 2u * u] = 30u;
    SrcS[257u + 2u * u] = 40u;
    SrcS[320u + 2u * u] = 50u;
    SrcS[321u + 2u * u] = 60u;
  }
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_YUY2, 8u, 4u, 16u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK, "plan for 8x4 NV12 -> YUY2 (status %u)", status);
  memset (DstS, 0xA5, 64u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 50u && DstS[2] == 51u && DstS[4] == 52u && DstS[48] == 242u && DstS[50] == 243u,
         "NV12 -> YUY2: Y0 and Y1 interleave with Cb and Cr (Y(x, y) = 50 + 64y + x)");
  same = 1;
  for (y = 0u; y < 4u; y++) {
    uint32_t cb = (y < 2u) ? 30u : 50u;
    uint32_t cr = (y < 2u) ? 40u : 60u;

    for (u = 0u; u < 4u; u++) {
      if (DstS[y * 16u + 4u * u + 1u] != cb || DstS[y * 16u + 4u * u + 3u] != cr) {
        same = 0;
      }
    }
  }
  Check (same == 1, "NV12 -> YUY2: rows 0 and 1 use chroma row 0 (30, 40), rows 2 and 3 row 1 (50, 60)");

  // ---- 情形 5（缩放）：映射表按最近邻（MapX[x] = floor(x × 源宽 ÷ 输出宽)，MapY 同理）。
  // 真实输入的反推值：开发板实测的 1080p 读数（BoardRawDiag）的宽高按 4:2:0 反推，1920×1080
  // → 1280×720 的 MapX[1279] = 1918、MapY[719] = 1078；1280×720 → 1920×1080 的 MapX[1919] =
  // 1279、MapY[1079] = 719。
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "1920x1080 4:2:0 layout ok");
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1280u, 720u, 1280u, 0u,
                            MapFull, sizeof (MapFull));
  Check (status == HRX_CONV_OK && plan.MapXLen == 1280u && plan.MapYLen == 720u &&
         plan.MapX[0] == 0u && plan.MapY[0] == 0u &&
         plan.MapX[1279] == 1918u && plan.MapY[719] == 1078u,
         "1920x1080 -> 1280x720: MapX[1279] = 1918, MapY[719] = 1078 (floor(x * 1920 / 1280))");
  MakeSignal (&sig, 1u, 1280u, 720u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "1280x720 4:2:0 layout ok");
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                            MapFull, sizeof (MapFull));
  Check (status == HRX_CONV_OK && plan.MapX[1919] == 1279u && plan.MapY[1079] == 719u,
         "1280x720 -> 1920x1080: MapX[1919] = 1279, MapY[1079] = 719 (floor(x * 1280 / 1920))");

  // 缩放的整帧核对（缩小两向）：源 4×2 NV12 → 输出 2×2 NV12。MapX = 0、2，MapY = 0、1：
  // 输出像素 (0,0)、(1,0)、(0,1)、(1,1) 取源 (0,0)、(2,0)、(0,1)、(2,1)；色度样本是四个映射
  // 像素的色度的平均，Cb 为 (10, 13, 10, 13) → 12、Cr 为 (200, 203, 200, 203) → 202。
  MakeSignal (&sig, 1u, 4u, 2u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u && lay.UvRows == 1u,
         "4x2 4:2:0 layout: uv at 128 rows 1");
  memset (SrcS, 0, sizeof (SrcS));
  for (i = 0u; i < 128u; i++) {
    SrcS[i] = (uint8_t)(60u + i);
  }
  SrcS[128] = 10u;
  SrcS[129] = 200u;
  SrcS[130] = 13u;
  SrcS[131] = 203u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 2u, 2u, 2u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.MapX[0] == 0u && plan.MapX[1] == 2u && plan.MapY[1] == 1u,
         "plan for 4x2 -> 2x2: MapX = 0, 2; MapY = 0, 1");
  memset (DstS, 0xA5, 8u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 60u && DstS[1] == 62u && DstS[2] == 124u && DstS[3] == 126u,
         "4x2 -> 2x2 NV12: Y of the mapped source pixels (60, 62, 124, 126)");
  Check (DstS[4] == 12u && DstS[5] == 202u,
         "4x2 -> 2x2 NV12: chroma is the average of the four mapped pixels, Cb 12, Cr 202");

  // 放大一向：源 2×2 NV12 → 输出 4×2 NV12。MapX = 0、0、1、1，MapY = 0、1：Y 行为
  // 70、70、71、71 与 134、134、135、135；源只有一个色度样本 (10, 200)，四个输出像素都映射
  // 到它，输出 UV 的两个样本都是 (10, 200)。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u && lay.UvRows == 1u,
         "2x2 4:2:0 layout: uv at 128 rows 1");
  memset (SrcS, 0, sizeof (SrcS));
  SrcS[0] = 70u;
  SrcS[1] = 71u;
  SrcS[64] = 134u;
  SrcS[65] = 135u;
  SrcS[128] = 10u;
  SrcS[129] = 200u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 4u, 2u, 4u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.MapX[0] == 0u && plan.MapX[2] == 1u && plan.MapY[1] == 1u,
         "plan for 2x2 -> 4x2: MapX = 0, 0, 1, 1; MapY = 0, 1");
  memset (DstS, 0xA5, 12u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 70u && DstS[1] == 70u && DstS[2] == 71u && DstS[3] == 71u &&
         DstS[4] == 134u && DstS[5] == 134u && DstS[6] == 135u && DstS[7] == 135u,
         "2x2 -> 4x2 NV12: each source pixel fills the output pixels mapped to it");
  Check (DstS[8] == 10u && DstS[9] == 200u && DstS[10] == 10u && DstS[11] == 200u,
         "2x2 -> 4x2 NV12: both output chroma samples repeat the one source sample they cover");

  // ---- 情形 6（黑帧）：NV12 为 Y = 16、UV = 128；YUY2 为 16、128 交织；RGB32 为 0、0、0、
  // 0xFF。RGB32 自下而上：第 0 行写在缓冲的最后一行（两种行序内容相同，核对全部字节都写了）。
  memset (DstS, 0xA5, 64u);
  HrxConvFillBlack (HRX_CONV_OUT_NV12, 8u, 4u, 8u, 0u, DstS);
  Check (DstS[0] == 16u && DstS[1] == 16u && DstS[2] == 16u && DstS[3] == 16u &&
         DstS[4] == 16u && DstS[5] == 16u && DstS[6] == 16u && DstS[7] == 16u,
         "NV12 black frame: the first 8 bytes are Y = 16");
  same = 1;
  for (i = 8u; i < 32u; i++) {
    if (DstS[i] != 16u) { same = 0; }
  }
  for (i = 32u; i < 48u; i++) {
    if (DstS[i] != 128u) { same = 0; }
  }
  Check (same == 1 && DstS[48] == 0xA5u && DstS[63] == 0xA5u,
         "NV12 black frame: the Y plane is 16, the UV plane (at 4 x stride) is 128, bytes past the frame stay");
  // 输出缓冲为 NULL：直接返回，不写（能运行到下一句即通过）
  HrxConvFillBlack (HRX_CONV_OUT_NV12, 8u, 4u, 8u, 0u, NULL);
  Check (1, "NV12 black frame with a NULL output buffer returns without writing");
  memset (DstS, 0xA5, 64u);
  HrxConvFillBlack (HRX_CONV_OUT_YUY2, 8u, 4u, 16u, 0u, DstS);
  Check (DstS[0] == 16u && DstS[1] == 128u && DstS[2] == 16u && DstS[3] == 128u &&
         DstS[4] == 16u && DstS[5] == 128u && DstS[6] == 16u && DstS[7] == 128u,
         "YUY2 black frame: the first 8 bytes are 16, 128, 16, 128, 16, 128, 16, 128");
  same = 1;
  for (i = 8u; i < 64u; i++) {
    if (DstS[i] != (((i & 1u) == 0u) ? 16u : 128u)) { same = 0; }
  }
  Check (same == 1, "YUY2 black frame: every row is 16, 128 alternating (Cb = Cr = 128)");
  memset (DstS, 0xA5, 64u);
  HrxConvFillBlack (HRX_CONV_OUT_RGB32, 2u, 4u, 8u, 1u, DstS);
  Check (DstS[0] == 0u && DstS[1] == 0u && DstS[2] == 0u && DstS[3] == 0xFFu &&
         DstS[4] == 0u && DstS[5] == 0u && DstS[6] == 0u && DstS[7] == 0xFFu,
         "RGB32 black frame: the first 8 bytes are 0, 0, 0, 0xFF twice");
  same = 1;
  for (i = 8u; i < 32u; i++) {
    if (DstS[i] != (((i & 3u) == 3u) ? 0xFFu : 0u)) { same = 0; }
  }
  Check (same == 1 && DstS[32] == 0xA5u,
         "RGB32 black frame bottom-up: all four rows written, bytes past the 4 x stride frame stay");

  // RGB32 自下而上（转换，非黑帧）：源 2×2 NV16，第 0 行 Y = 161、UV 第 0 行 = (44, 141)
  // （黄），第 1 行 Y = 16、UV 第 1 行 = (128, 128)（黑）；BottomUp = 1 时输出第 0 行（黄）
  // 写在缓冲的末 8 字节，第 1 行（黑）写在首 8 字节。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_422, 24u);
  sig.QuantRange = HRX_RANGE_LIMITED;
  sig.ChromaStandard = HRX_CHROMA_BT601;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u && lay.UvRows == 2u,
         "2x2 4:2:2 layout: uv at 128 rows 2");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 161u, 64u);
  memset (SrcS + 64u, 16u, 64u);
  SrcS[128] = 44u;
  SrcS[129] = 141u;
  SrcS[192] = 128u;
  SrcS[193] = 128u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 1u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.BottomUp == 1u, "plan for RGB32 bottom-up (status %u)", status);
  memset (DstS, 0xA5, 16u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 0u && DstS[2] == 0u && DstS[3] == 0xFFu &&
         DstS[4] == 0u && DstS[5] == 0u && DstS[6] == 0u && DstS[7] == 0xFFu &&
         DstS[8] == 0u && DstS[9] == 191u && DstS[10] == 190u && DstS[11] == 0xFFu &&
         DstS[12] == 0u && DstS[13] == 191u && DstS[14] == 190u && DstS[15] == 0xFFu,
         "RGB32 bottom-up: output row 0 (yellow, B G R = 0 191 190) is written to the last 8 bytes, row 1 (black) to the first");

  // ---- YCbCr 到 RGB32（design.md"色彩"一节的公式与系数表）。有限范围 BT.601：
  // 白 (235, 128, 128) → (255, 255, 255)、黑 (16, 128, 128) → (0, 0, 0)、黄 (161, 44, 141) →
  // (190, 191, 0)（表"BT.601 再转回 RGB"列的三个值）。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_420, 24u);
  sig.QuantRange = HRX_RANGE_LIMITED;
  sig.ChromaStandard = HRX_CHROMA_BT601;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "2x2 4:2:0 layout ok");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 235u, 128u);
  SrcS[128] = 128u;
  SrcS[129] = 128u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.ChromaStandard == HRX_CHROMA_BT601 &&
         plan.QuantRange == HRX_RANGE_LIMITED,
         "plan carries the color info of the signal (BT.601, limited)");
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 255u && DstS[1] == 255u && DstS[2] == 255u && DstS[3] == 0xFFu &&
         DstS[4] == 255u && DstS[5] == 255u && DstS[6] == 255u && DstS[7] == 0xFFu,
         "limited BT.601 (235, 128, 128) -> RGB 255, 255, 255 (white)");
  memset (SrcS, 16u, 128u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 0u && DstS[2] == 0u && DstS[3] == 0xFFu &&
         DstS[4] == 0u && DstS[5] == 0u && DstS[6] == 0u && DstS[7] == 0xFFu,
         "limited BT.601 (16, 128, 128) -> RGB 0, 0, 0 (black)");
  memset (SrcS, 161u, 128u);
  SrcS[128] = 44u;
  SrcS[129] = 141u;
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 191u && DstS[2] == 190u && DstS[3] == 0xFFu,
         "limited BT.601 (161, 44, 141) -> RGB 190, 191, 0 (yellow 75%)");

  // 有限范围 BT.709：黄 (168, 44, 135) → (189, 191, 0)（"BT.709 再转回 RGB"列）。
  sig.ChromaStandard = HRX_CHROMA_BT709;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.ChromaStandard == HRX_CHROMA_BT709,
         "plan re-initialized with BT.709");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 168u, 128u);
  SrcS[128] = 44u;
  SrcS[129] = 135u;
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 191u && DstS[2] == 189u && DstS[3] == 0xFFu,
         "limited BT.709 (168, 44, 135) -> RGB 189, 191, 0 (yellow 75%)");

  // 全范围 BT.709（t = 256 × Y，"全范围"一列）：白 (255, 128, 128) → (255, 255, 255)、
  // 黑 (0, 128, 128) → (0, 0, 0)、灰 (128, 128, 128) → (128, 128, 128)。
  sig.QuantRange = HRX_RANGE_FULL;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.QuantRange == HRX_RANGE_FULL, "plan with full range");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 255u, 128u);
  SrcS[128] = 128u;
  SrcS[129] = 128u;
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 255u && DstS[1] == 255u && DstS[2] == 255u && DstS[3] == 0xFFu,
         "full-range BT.709 (255, 128, 128) -> RGB 255, 255, 255");
  memset (SrcS, 0u, 128u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 0u && DstS[2] == 0u && DstS[3] == 0xFFu,
         "full-range BT.709 (0, 128, 128) -> RGB 0, 0, 0");
  memset (SrcS, 128u, 128u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 128u && DstS[1] == 128u && DstS[2] == 128u && DstS[3] == 0xFFu,
         "full-range BT.709 (128, 128, 128) -> RGB 128, 128, 128");

  // 量化范围为 DEFAULT（枚举的其余取值，按有限范围处理）：Y = 161、(44, 141)、BT.601 的结果
  // 与有限范围相同。
  sig.QuantRange = HRX_RANGE_DEFAULT;
  sig.ChromaStandard = HRX_CHROMA_BT601;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.QuantRange == HRX_RANGE_DEFAULT, "plan with the default range");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 161u, 128u);
  SrcS[128] = 44u;
  SrcS[129] = 141u;
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 191u && DstS[2] == 190u && DstS[3] == 0xFFu,
         "default range is treated as limited: (161, 44, 141) -> RGB 190, 191, 0");

  // NV24（4:4:4）源到 RGB32：逐像素取自己的色度。2×2 的四个像素按 design.md"色彩"一节表的
  // 四行再转回值核对：黄 (161, 44, 141) → (190, 191, 0)、青 (131, 156, 44) → (0, 191, 190)、
  // 红 (65, 100, 212) → (191, 0, 1)、蓝 (35, 212, 115) → (1, 0, 191)（有限范围 BT.601）。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_444, 24u);
  sig.QuantRange = HRX_RANGE_LIMITED;
  sig.ChromaStandard = HRX_CHROMA_BT601;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u &&
         lay.UvStride == 64u && lay.UvRows == 2u,
         "2x2 4:4:4 layout: uv at 128 stride 64 rows 2");
  memset (SrcS, 0, sizeof (SrcS));
  SrcS[0] = 161u;
  SrcS[1] = 131u;
  SrcS[64] = 65u;
  SrcS[65] = 35u;
  SrcS[128] = 44u;
  SrcS[129] = 141u;
  SrcS[130] = 156u;
  SrcS[131] = 44u;
  SrcS[192] = 100u;
  SrcS[193] = 212u;
  SrcS[194] = 212u;
  SrcS[195] = 115u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK, "plan for 2x2 NV24 -> RGB32 (status %u)", status);
  memset (DstS, 0xA5, 16u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 191u && DstS[2] == 190u && DstS[3] == 0xFFu &&
         DstS[4] == 190u && DstS[5] == 191u && DstS[6] == 0u && DstS[7] == 0xFFu &&
         DstS[8] == 1u && DstS[9] == 0u && DstS[10] == 191u && DstS[11] == 0xFFu &&
         DstS[12] == 191u && DstS[13] == 0u && DstS[14] == 1u && DstS[15] == 0xFFu,
         "NV24 -> RGB32: every pixel takes its own chroma (yellow, cyan, red, blue of the design.md color table)");

  // ---- BGR24 输入（design.md"色彩"一节的公式与系数表；期望值由脚本按同一公式算出）。
  // 2×2 的 BGR24 源：存储格式 0，YStride = 64，每像素 B、G、R 三字节，没有 UV 平面。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_RGB, 24u);
  sig.QuantRange = HRX_RANGE_FULL;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.StoreFormat == 0u &&
         lay.YStride == 64u && lay.UvOffset == 0u && lay.UvRows == 0u,
         "2x2 RGB layout: store 0, y stride 64, no uv plane");

  // 到 RGB32：B、G、R 原样，第 4 字节 0xFF；自下而上 2×2 的逐字节结果——源四像素的
  // BGR = (1,2,3)、(4,5,6)、(7,8,9)、(10,11,12)，输出第 0 行写在缓冲的末 8 字节。
  memset (SrcS, 0, sizeof (SrcS));
  SrcS[0] = 1u; SrcS[1] = 2u; SrcS[2] = 3u;
  SrcS[3] = 4u; SrcS[4] = 5u; SrcS[5] = 6u;
  SrcS[64] = 7u; SrcS[65] = 8u; SrcS[66] = 9u;
  SrcS[67] = 10u; SrcS[68] = 11u; SrcS[69] = 12u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 1u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.BottomUp == 1u,
         "plan for 2x2 BGR24 -> RGB32 bottom-up (status %u)", status);
  memset (DstS, 0xA5, 16u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 7u && DstS[1] == 8u && DstS[2] == 9u && DstS[3] == 0xFFu &&
         DstS[4] == 10u && DstS[5] == 11u && DstS[6] == 12u && DstS[7] == 0xFFu &&
         DstS[8] == 1u && DstS[9] == 2u && DstS[10] == 3u && DstS[11] == 0xFFu &&
         DstS[12] == 4u && DstS[13] == 5u && DstS[14] == 6u && DstS[15] == 0xFFu,
         "BGR24 -> RGB32 bottom-up: source row 1 (B G R 0xFF per pixel) lands in the first 8 bytes, row 0 in the last");

  // 有限范围展开：分量小于 16 取 0，否则 min(255, ((v − 16) × 298 + 128) >> 8)。
  // 输入 16 → 0、235 → 255、126 → 128、10 → 0、240 → 255（另核 0、17、255）。
  sig.QuantRange = HRX_RANGE_LIMITED;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.QuantRange == HRX_RANGE_LIMITED,
         "plan for limited-range BGR24 -> RGB32 (status %u)", status);
  memset (SrcS, 0, sizeof (SrcS));
  SrcS[0] = 16u; SrcS[1] = 235u; SrcS[2] = 126u;    // → 0、255、128
  SrcS[3] = 10u; SrcS[4] = 240u; SrcS[5] = 255u;    // → 0、255、255
  SrcS[65] = 17u; SrcS[66] = 235u;                  // → 1、255（B = 0 → 0）
  SrcS[67] = 126u; SrcS[68] = 16u; SrcS[69] = 10u;  // → 128、0、0
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 255u && DstS[2] == 128u && DstS[3] == 0xFFu &&
         DstS[4] == 0u && DstS[5] == 255u && DstS[6] == 255u && DstS[7] == 0xFFu &&
         DstS[8] == 0u && DstS[9] == 1u && DstS[10] == 255u && DstS[11] == 0xFFu &&
         DstS[12] == 128u && DstS[13] == 0u && DstS[14] == 0u && DstS[15] == 0xFFu,
         "limited RGB expands to full range: 16->0, 235->255, 126->128, 10->0, 240->255 (0->0, 17->1)");

  // 九行色彩值表（全范围 RGB 输入）：2×2 的源四像素同色到 NV12，Y 平面与 UV 样本即
  // "BT.601 YCbCr"与"BT.709 YCbCr"两列，设信号描述的色度标准后各生成一次计划；
  // 同一组 Y、Cb、Cr 经 NV24 源到 RGB32 给出"再转回 RGB"列。
  sig.QuantRange = HRX_RANGE_FULL;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "2x2 RGB layout ok");
  for (j = 0u; j < 2u; j++) {
    uint32_t col = 3u + j * 6u;
    sig.ChromaStandard = (j == 0u) ? HRX_CHROMA_BT601 : HRX_CHROMA_BT709;
    status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 2u, 2u, 2u, 0u, MapS, sizeof (MapS));
    Check (status == HRX_CONV_OK && plan.ChromaStandard == sig.ChromaStandard &&
           plan.QuantRange == HRX_RANGE_FULL,
           "plan for the color table std %u: BGR24 -> NV12, full range (status %u)", j, status);
    for (i = 0u; i < 9u; i++) {
      uint32_t yv = ColorTable[i][col];
      uint32_t cbv = ColorTable[i][col + 1u];
      uint32_t crv = ColorTable[i][col + 2u];

      SrcS[0] = (uint8_t)ColorTable[i][0];
      SrcS[1] = (uint8_t)ColorTable[i][1];
      SrcS[2] = (uint8_t)ColorTable[i][2];
      SrcS[3] = SrcS[0]; SrcS[4] = SrcS[1]; SrcS[5] = SrcS[2];
      SrcS[64] = SrcS[0]; SrcS[65] = SrcS[1]; SrcS[66] = SrcS[2];
      SrcS[67] = SrcS[0]; SrcS[68] = SrcS[1]; SrcS[69] = SrcS[2];
      memset (DstS, 0xA5, 8u);
      HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
      Check (DstS[0] == yv && DstS[1] == yv && DstS[2] == yv && DstS[3] == yv &&
             DstS[4] == cbv && DstS[5] == crv,
             "color row %u std %u: BGR24 (%u,%u,%u) -> BT.%s YCbCr (%u,%u,%u)",
             i, j, ColorTable[i][0], ColorTable[i][1], ColorTable[i][2],
             (j == 0u) ? "601" : "709", yv, cbv, crv);
    }
  }
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_444, 24u);
  sig.QuantRange = HRX_RANGE_LIMITED;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u &&
         lay.UvStride == 64u && lay.UvRows == 2u,
         "2x2 4:4:4 layout for the roundtrip: uv at 128 stride 64 rows 2");
  for (i = 0u; i < 9u; i++) {
    for (j = 0u; j < 2u; j++) {
      uint32_t col = 3u + j * 6u;
      uint32_t yv = ColorTable[i][col];
      uint32_t cbv = ColorTable[i][col + 1u];
      uint32_t crv = ColorTable[i][col + 2u];

      sig.ChromaStandard = (j == 0u) ? HRX_CHROMA_BT601 : HRX_CHROMA_BT709;
      memset (SrcS, 0, sizeof (SrcS));
      SrcS[0] = (uint8_t)yv; SrcS[1] = (uint8_t)yv;
      SrcS[64] = (uint8_t)yv; SrcS[65] = (uint8_t)yv;
      SrcS[128] = (uint8_t)cbv; SrcS[129] = (uint8_t)crv;
      SrcS[130] = (uint8_t)cbv; SrcS[131] = (uint8_t)crv;
      SrcS[192] = (uint8_t)cbv; SrcS[193] = (uint8_t)crv;
      SrcS[194] = (uint8_t)cbv; SrcS[195] = (uint8_t)crv;
      status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
      Check (status == HRX_CONV_OK, "color row %u std %u: plan for NV24 -> RGB32 (status %u)", i, j, status);
      memset (DstS, 0xA5, 16u);
      HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
      Check (DstS[0] == ColorTable[i][col + 3u] && DstS[1] == ColorTable[i][col + 4u] &&
             DstS[2] == ColorTable[i][col + 5u] && DstS[3] == 0xFFu &&
             DstS[4] == ColorTable[i][col + 3u] && DstS[5] == ColorTable[i][col + 4u] &&
             DstS[6] == ColorTable[i][col + 5u] && DstS[7] == 0xFFu &&
             DstS[8] == ColorTable[i][col + 3u] && DstS[9] == ColorTable[i][col + 4u] &&
             DstS[10] == ColorTable[i][col + 5u] && DstS[11] == 0xFFu &&
             DstS[12] == ColorTable[i][col + 3u] && DstS[13] == ColorTable[i][col + 4u] &&
             DstS[14] == ColorTable[i][col + 5u] && DstS[15] == 0xFFu,
             "color row %u: limited BT.%s YCbCr (%u,%u,%u) converts back to RGB (R %u, G %u, B %u)",
             i, (j == 0u) ? "601" : "709", yv, cbv, crv,
             ColorTable[i][col + 5u], ColorTable[i][col + 4u], ColorTable[i][col + 3u]);
    }
  }

  // BGR24 到 NV12、YUY2 的色度平均（"组合"一节：RGB 源的色度是它自己的；NV12 输出取 2×2
  // 平均，YUY2 取水平 2 个）。四像素为黑 (0,0,0)、红 (255,0,0)、绿 (0,255,0)、蓝 (0,0,255)
  // （BGR24 按 B、G、R 存），全范围 BT.601 的逐像素 YCbCr = (16,128,128)、(82,90,240)、
  // (144,54,34)、(41,240,110)（脚本算出）。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_RGB, 24u);
  sig.QuantRange = HRX_RANGE_FULL;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "2x2 RGB layout ok");
  memset (SrcS, 0, sizeof (SrcS));
  SrcS[5] = 255u;    // 像素 (1,0) 红：BGR = 0、0、255
  SrcS[65] = 255u;   // 像素 (0,1) 绿：BGR = 0、255、0
  SrcS[67] = 255u;   // 像素 (1,1) 蓝：BGR = 255、0、0
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 2u, 2u, 2u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK, "plan for 2x2 BGR24 -> NV12 averaging (status %u)", status);
  memset (DstS, 0xA5, 8u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 16u && DstS[1] == 82u && DstS[2] == 144u && DstS[3] == 41u,
         "BGR24 -> NV12: Y of black, red, green, blue is 16, 82, 144, 41");
  Check (DstS[4] == 128u && DstS[5] == 128u,
         "BGR24 -> NV12: the UV sample is the 2x2 average of the four per-pixel chromas (128, 128)");
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_YUY2, 2u, 2u, 4u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK, "plan for 2x2 BGR24 -> YUY2 (status %u)", status);
  memset (DstS, 0xA5, 8u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 16u && DstS[1] == 109u && DstS[2] == 82u && DstS[3] == 184u &&
         DstS[4] == 144u && DstS[5] == 147u && DstS[6] == 41u && DstS[7] == 72u,
         "BGR24 -> YUY2: each row carries Y0, Cb, Y1, Cr with the horizontal chroma average (109, 184; 147, 72)");

  // ---- 情形 7 与各条拒绝：输出宽 1919（奇数）、输出高奇数、宽高为 0、输出格式不在三种之内、
  // 行距小于该格式的最小行距、映射表内存不足（差一字节）、映射表为 NULL；信号描述与布局的
  // 色彩格式不一致判 HRX_CONV_SRC_MISMATCH；真实输入：开发板实测的 1080p 读数解码出的信号
  // 描述（BGR24 源）三种输出的计划都能生成，选到 BT.709、全范围不展开的一组。
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "1920x1080 4:2:0 layout ok");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1919u, 1080u, 1919u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_DIMS,
         "output width 1919 (odd) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1081u, 1920u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_DIMS,
         "output height 1081 (odd) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 0u, 0u, 0u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_DIMS,
         "output width and height 0 are rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, 99u, 1920u, 1080u, 1920u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_FORMAT,
         "output format 99 is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1919u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_STRIDE,
         "NV12 stride 1919 (below the width) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_YUY2, 1920u, 1080u, 3839u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_STRIDE,
         "YUY2 stride 3839 (below 2 x width) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 1920u, 1080u, 7679u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_STRIDE,
         "RGB32 stride 7679 (below 4 x width) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                          MapFull, 11999u) == HRX_CONV_MAP_SPACE,
         "map storage 11999 bytes (one short of 4 x (1920 + 1080)) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                          NULL, 12000u) == HRX_CONV_MAP_SPACE,
         "a null map storage is rejected");
  HrxSignalDecode (&BoardRawDiag, &boardSig);
  Check (boardSig.Locked == 1u && boardSig.Width == 1920u && boardSig.Height == 1080u &&
         boardSig.ColorFormat == HRX_COLOR_FMT_RGB && boardSig.QuantRange == HRX_RANGE_FULL &&
         boardSig.ChromaStandard == HRX_CHROMA_BT709,
         "board reading decodes to locked 1920x1080 RGB, full range, BT.709 (the real input)");
  Check (HrxFrameLayoutCompute (&boardSig, &lay) == HRX_UNSUPPORTED_NONE && lay.StoreFormat == 0u,
         "board signal layout: BGR24 (store 0)");
  Check (HrxConvPlanInit (&plan, &boardSig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OK &&
         plan.ChromaStandard == HRX_CHROMA_BT709 && plan.QuantRange == HRX_RANGE_FULL,
         "board RGB source: the NV12 plan is built and selects BT.709 without expansion");
  Check (HrxConvPlanInit (&plan, &boardSig, &lay, HRX_CONV_OUT_YUY2, 1920u, 1080u, 3840u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OK &&
         HrxConvPlanInit (&plan, &boardSig, &lay, HRX_CONV_OUT_RGB32, 1920u, 1080u, 7680u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OK,
         "board RGB source: YUY2 and RGB32 plans are built as well");
  // 开发板实测的 1920×1080 全范围 BT.709 BGR24 布局；画面是合成的八条静态 75% 彩条。
  // 三种格式逐像素核对既有 ColorTable，帧尾的哨兵同时检查写入没有超过协商的大小。
  for (y = 0u; y < 1080u; y++) {
    for (i = 0u; i < 1920u; i++) {
      uint32_t bar = i / 240u + 1u;
      uint8_t *p = SrcRgbFull + y * lay.YStride + i * 3u;

      p[0] = (uint8_t)ColorTable[bar][0];
      p[1] = (uint8_t)ColorTable[bar][1];
      p[2] = (uint8_t)ColorTable[bar][2];
    }
  }
  for (j = 0u; j < 3u; j++) {
    static const uint32_t ImageBytes[3] = { 3110400u, 4147200u, 8294400u };
    uint32_t stride = HrxPinStride (0, j, 1920u);

    status = HrxConvPlanInit (&plan, &boardSig, &lay, j, 1920u, 1080u, stride,
                              (j == HRX_CONV_OUT_RGB32) ? 1u : 0u, MapFull, sizeof (MapFull));
    Check (status == HRX_CONV_OK && HrxModeImageBytes (j, 1920u, 1080u) == ImageBytes[j],
           "1080p RGB bars format %u: plan ok, negotiated DataUsed %u", j, ImageBytes[j]);
    memset (DstRgbFull, 0xA5, sizeof (DstRgbFull));
    HrxConvFrame (&plan, SrcRgbFull, SrcRgbFull, DstRgbFull);
    same = 1;
    for (y = 0u; y < 1080u; y++) {
      for (i = 0u; i < 1920u; i++) {
        uint32_t bar = i / 240u + 1u;
        const uint32_t *color = ColorTable[bar];
        const uint8_t *p = DstRgbFull + y * stride;

        if (j == HRX_CONV_OUT_NV12) {
          const uint8_t *uv = DstRgbFull + 2073600u + (y / 2u) * stride + (i & ~1u);

          if (p[i] != color[9] || uv[0] != color[10] || uv[1] != color[11]) { same = 0; }
        } else if (j == HRX_CONV_OUT_YUY2) {
          const uint8_t *pair = p + (i & ~1u) * 2u;

          if (p[i * 2u] != color[9] || pair[1] != color[10] || pair[3] != color[11]) { same = 0; }
        } else {
          p += i * 4u;
          if (p[0] != color[0] || p[1] != color[1] || p[2] != color[2] || p[3] != 255u) { same = 0; }
        }
      }
    }
    Check (same && DstRgbFull[ImageBytes[j]] == 0xA5u,
           "1080p RGB bars format %u: all pixels match the existing color table, frame tail intact", j);
    {
      // 对照验证：按 64 位整块复制到独立池缓冲后转换（模拟旧池副本路径），以及直接读帧缓冲分四段
      // 行范围转换（HrxConvRows：[0,270)、[270,540)、[540,810)、[810,1080)），三者输出逐字节相同。
      static uint64_t StageWords[6225920u / 8u];
      static uint8_t  DstStaged[8294408u];
      static uint8_t  DstBands[8294408u];
      const uint64_t *srcWords = (const uint64_t *)(const void *)SrcRgbFull;
      uint32_t        w;

      for (w = 0u; w < 6225920u / 8u; w++) {
        StageWords[w] = srcWords[w];
      }
      memset (DstStaged, 0xA5, sizeof (DstStaged));
      HrxConvFrame (&plan, StageWords, StageWords, DstStaged);
      Check (memcmp (DstStaged, DstRgbFull, ImageBytes[j] + 8u) == 0,
             "1080p RGB bars format %u: staged pool copy vs direct frame buffer is byte-identical (%u bytes)",
             j, ImageBytes[j]);

      memset (DstBands, 0xA5, sizeof (DstBands));
      HrxConvRows (&plan, SrcRgbFull, SrcRgbFull, DstBands, 0u, 270u);
      HrxConvRows (&plan, SrcRgbFull, SrcRgbFull, DstBands, 270u, 540u);
      HrxConvRows (&plan, SrcRgbFull, SrcRgbFull, DstBands, 540u, 810u);
      HrxConvRows (&plan, SrcRgbFull, SrcRgbFull, DstBands, 810u, 1080u);
      Check (memcmp (DstBands, DstRgbFull, ImageBytes[j] + 8u) == 0,
             "1080p RGB bars format %u: 4-band HrxConvRows matches full-frame HrxConvFrame byte-for-byte",
             j);
    }
  }
  // 行范围边界检查与主机转换耗时测量（供参考，不作为通过阈值）。
  {
    static uint8_t GuardDst[64u];
    long long      freq = 0, t0 = 0, t1 = 0;
    double         us[3] = { 0.0, 0.0, 0.0 };
    uint32_t       fmt, iter;

    MakeSignal (&sig, 1u, 4u, 4u, 0u, HRX_COLOR_FMT_420, 24u);
    HrxFrameLayoutCompute (&sig, &lay);
    HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 4u, 4u, 4u, 0u, MapS, sizeof (MapS));
    memset (GuardDst, 0x5Au, sizeof (GuardDst));
    HrxConvRows (&plan, SrcS, SrcS + lay.UvOffset, GuardDst, 2u, 2u);
    HrxConvRows (&plan, SrcS, SrcS + lay.UvOffset, GuardDst, 3u, 1u);
    HrxConvRows (&plan, SrcS, SrcS + lay.UvOffset, GuardDst, 1u, 3u);
    same = 1;
    for (i = 0u; i < sizeof (GuardDst); i++) {
      if (GuardDst[i] != 0x5Au) { same = 0; }
    }
    Check (same == 1, "HrxConvRows: empty ranges and odd NV12 row bounds leave Dst untouched");

    QueryPerformanceFrequency (&freq);
    for (fmt = 0u; fmt < 3u; fmt++) {
      uint32_t stride = HrxPinStride (0, fmt, 1920u);

      HrxFrameLayoutCompute (&boardSig, &lay);
      HrxConvPlanInit (&plan, &boardSig, &lay, fmt, 1920u, 1080u, stride,
                       (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, MapFull, sizeof (MapFull));
      QueryPerformanceCounter (&t0);
      for (iter = 0u; iter < 16u; iter++) {
        HrxConvFrame (&plan, SrcRgbFull, SrcRgbFull, DstRgbFull);
      }
      QueryPerformanceCounter (&t1);
      if (freq > 0) {
        us[fmt] = ((double)(t1 - t0) * 1000000.0) / ((double)freq * 16.0);
      }
    }
    printf ("  note  host 1920x1080 BGR24 conv avg (16 runs): NV12 %.1f us, YUY2 %.1f us, RGB32 %.1f us\n",
            us[0], us[1], us[2]);
  }
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_SRC_MISMATCH,
         "a 4:2:0 signal with the RGB layout of the board reading is rejected (color format mismatch)");
}

// =====================================================================================================================
// 分段耗时五档直方图、BGR24 NEON 逐字节等价性与专用高优先级线程排空状态机
// =====================================================================================================================
void
TestStageTimingHist (void)
{
  HRX_STAGE_TIMING conv;
  HRX_STAGE_TIMING cache;
  HRX_STAGE_TIMING waitSt;
  // 开发板实测三组格式采集停止汇总行的真实耗时读数（微秒）：
  // NV12 conv avg 13124 / max 48098, cache avg 99 / max 285；
  // YUY2 conv avg 13592 / max 46866, cache avg 101 / max 276；
  // BGR0 conv avg 8185 / max 17946, cache avg 133 / max 345。
  static const uint32_t boardConvUs[6] = { 8185u, 13124u, 13592u, 17946u, 46866u, 48098u };
  static const uint32_t boardCacheUs[6] = { 99u, 285u, 101u, 276u, 133u, 345u };
  uint32_t i;

  Section ("stage timing");
  Check (HrxPinStageBinIndex (0u) == 0u && HrxPinStageBinIndex (7999u) == 0u &&
         HrxPinStageBinIndex (8000u) == 1u && HrxPinStageBinIndex (11999u) == 1u &&
         HrxPinStageBinIndex (12000u) == 2u && HrxPinStageBinIndex (15999u) == 2u &&
         HrxPinStageBinIndex (16000u) == 3u && HrxPinStageBinIndex (23999u) == 3u &&
         HrxPinStageBinIndex (24000u) == 4u && HrxPinStageBinIndex (48098u) == 4u,
         "5-bin boundaries: [0,8000)->0, [8000,12000)->1, [12000,16000)->2, [16000,24000)->3, >=24000->4");

  HrxPinStageTimingReset (&conv);
  HrxPinStageTimingReset (&cache);
  HrxPinStageTimingReset (&waitSt);
  Check (conv.Count == 0u && conv.TotalUs == 0ull && conv.MaxUs == 0u &&
         HrxPinStageTimingAvgUs (&conv) == 0u,
         "empty stage timing reports avg 0, max 0, count 0");

  for (i = 0u; i < 6u; i++) {
    HrxPinStageTimingRecord (&conv, boardConvUs[i]);
    HrxPinStageTimingRecord (&cache, boardCacheUs[i]);
  }
  Check (conv.Count == 6u && conv.MaxUs == 48098u &&
         HrxPinStageTimingAvgUs (&conv) ==
         (8185u + 13124u + 13592u + 17946u + 46866u + 48098u) / 6u &&
         conv.Bins[0] == 0u && conv.Bins[1] == 1u && conv.Bins[2] == 2u &&
         conv.Bins[3] == 1u && conv.Bins[4] == 2u,
         "board measured conv samples -> bins [0/1/2/1/2], max 48098 us");
  Check (cache.Count == 6u && cache.MaxUs == 345u &&
         HrxPinStageTimingAvgUs (&cache) == (99u + 285u + 101u + 276u + 133u + 345u) / 6u &&
         cache.Bins[0] == 6u && cache.Bins[1] == 0u && cache.Bins[2] == 0u &&
         cache.Bins[3] == 0u && cache.Bins[4] == 0u,
         "board measured cache samples (99..345 us) -> all 6 in [0,8000) bin, max 345 us");

  // 同一轮 HrxPinProcess 连续交出两帧：第 1 帧起点为函数入口，第 2 帧起点更新为第 1 帧
  // KsStreamPointerAdvance 返回时刻，不把第 1 帧转换耗时（3200 us）重复算进第 2 帧等待。
  {
    const uint64_t procEntry100ns = 14543978310ull;
    const uint64_t f0C0 = procEntry100ns + 350ull;        // 第 1 帧等待 35 us
    const uint64_t f0AdvanceDone = f0C0 + 990ull + 32000ull + 120ull; // cache 99 us + conv 3200 us + advance 12 us
    const uint64_t f1C0 = f0AdvanceDone + 180ull;         // 第 2 帧等待 18 us

    HrxPinStageTimingRecord (&waitSt, HrxElapsedUs32 (procEntry100ns, f0C0));
    HrxPinStageTimingRecord (&waitSt, HrxElapsedUs32 (f0AdvanceDone, f1C0));
    Check (waitSt.Count == 2u && waitSt.MaxUs == 35u &&
           HrxPinStageTimingAvgUs (&waitSt) == 26u && waitSt.Bins[0] == 2u,
           "loop multi-frame wait uses post-Advance timestamp (35 us and 18 us, excluding frame 0 conv)");
    Check (HrxElapsedUs32 (1000ull, 500ull) == 0u && HrxElapsedUs32 (1000ull, 1000ull) == 0u,
           "HrxElapsedUs32 clamps equal or reversed timestamps to 0");
  }

  // ACQUIRE 开流清零复位：计数、总和、最大值与全部五档桶均归零。
  HrxPinStageTimingReset (&conv);
  Check (conv.TotalUs == 0ull && conv.Count == 0u && conv.MaxUs == 0u &&
         conv.Bins[0] == 0u && conv.Bins[1] == 0u && conv.Bins[2] == 0u &&
         conv.Bins[3] == 0u && conv.Bins[4] == 0u,
         "HrxPinStageTimingReset clears total, count, max and all 5 histogram bins");
}

// 专用处理线程的处理器选择与每帧转换所在处理器的计数（hrx_calc.h 的 HrxCpuPickFastest、
// HrxCpuClassMap、HrxConvCpuCountRecord）。输入取自本板固件 MADT 的 GICC 项（edk2-rk3588
// Silicon/Rockchip/RK3588/AcpiTables/Madt.aslc）：处理器 0～3 为 Cortex-A55、能效等级 0，
// 处理器 4～7 为 Cortex-A76、能效等级 1。
void
TestCpuPick (void)
{
  static const uint8_t rk3588[HRX_CPU_TABLE_MAX] = { 0u, 0u, 0u, 0u, 1u, 1u, 1u, 1u };
  static const uint8_t uniform[HRX_CPU_TABLE_MAX] = { 0u };
  static const uint8_t three[HRX_CPU_TABLE_MAX] = { 0u, 0u, 2u, 2u, 1u, 1u, 2u, 1u };
  HRX_CPU_PICK pick;
  HRX_CONV_CPU_COUNT cnt;

  Section ("cpu pick");
  HrxCpuPickFastest (rk3588, 0xFFull, &pick);
  Check (pick.FastMask == 0xF0ull && pick.FastClass == 1u && pick.MinClass == 0u && pick.Present == 8u,
         "RK3588 MADT classes A55=0 x4, A76=1 x4 -> affinity 0xF0 (processors 4..7), classes 0..1");
  Check (HrxCpuClassMap (rk3588, 0xFFull) == 0xFFFFFFFF11110000ull,
         "RK3588 class map for the log line -> 0xFFFFFFFF11110000 (0xF = no reading)");

  // 固件不填能效等级（全为 0）或没有大小核之分：不限制亲和性。
  HrxCpuPickFastest (uniform, 0xFFull, &pick);
  Check (pick.FastMask == 0ull && pick.FastClass == 0u && pick.MinClass == 0u && pick.Present == 8u,
         "all 8 processors class 0 -> affinity 0 (no restriction)");
  // 查询失败（没有任何读数）：不限制亲和性。
  HrxCpuPickFastest (rk3588, 0ull, &pick);
  Check (pick.FastMask == 0ull && pick.Present == 0u && pick.FastClass == 0u && pick.MinClass == 0u,
         "no processor reading -> affinity 0, present 0");
  // 只读到处理器 4～7（同一等级）：不限制亲和性。
  HrxCpuPickFastest (rk3588, 0xF0ull, &pick);
  Check (pick.FastMask == 0ull && pick.Present == 4u && pick.FastClass == 1u && pick.MinClass == 1u,
         "readings only for processors 4..7 (all class 1) -> affinity 0");
  // 三档等级：只取最高的一档。
  HrxCpuPickFastest (three, 0xFFull, &pick);
  Check (pick.FastMask == 0x4Cull && pick.FastClass == 2u && pick.MinClass == 0u,
         "classes 0,0,2,2,1,1,2,1 -> affinity 0x4C (class 2 only)");

  // 每帧计数：按结束时所在处理器的等级判定，起止编号不同计一次换核。
  HrxCpuPickFastest (rk3588, 0xFFull, &pick);
  HrxConvCpuCountReset (&cnt);
  HrxConvCpuCountRecord (&cnt, rk3588, 0xFFull, pick.FastClass, 5u, 5u);
  HrxConvCpuCountRecord (&cnt, rk3588, 0xFFull, pick.FastClass, 1u, 1u);
  HrxConvCpuCountRecord (&cnt, rk3588, 0xFFull, pick.FastClass, 6u, 2u);
  HrxConvCpuCountRecord (&cnt, rk3588, 0xFFull, pick.FastClass, 2u, 7u);
  HrxConvCpuCountRecord (&cnt, rk3588, 0xFFull, pick.FastClass, HRX_CPU_TABLE_MAX, HRX_CPU_TABLE_MAX);
  Check (cnt.Fast == 2u && cnt.Slow == 3u && cnt.Migrated == 2u,
         "frames on 5->5, 1->1, 6->2, 2->7, outside group 0 -> fast 2, slow 3, migrated 2");
  // 能效表为空（线程没有启动过、表未填）：全部计为 slow，不误报 fast。
  HrxConvCpuCountReset (&cnt);
  HrxConvCpuCountRecord (&cnt, rk3588, 0ull, 0u, 4u, 4u);
  Check (cnt.Fast == 0u && cnt.Slow == 1u && cnt.Migrated == 0u,
         "empty class table -> counted slow");
  HrxConvCpuCountReset (&cnt);
  Check (cnt.Fast == 0u && cnt.Slow == 0u && cnt.Migrated == 0u, "HrxConvCpuCountReset clears all counts");
}

// 构造直接比对标量与 NEON 的 BGR24 转换计划（支持奇偶任意宽高与非紧致行距）。
static void
BuildDirectBgrPlan (HRX_CONV_PLAN *Plan, uint32_t SrcW, uint32_t SrcH, uint32_t SrcYStride,
                    uint32_t OutFmt, uint32_t OutW, uint32_t OutH, uint32_t OutStride,
                    uint32_t Chroma, uint32_t Range, uint32_t BottomUp,
                    uint32_t *MapBuf)
{
  uint32_t x, y;

  memset (Plan, 0, sizeof (*Plan));
  Plan->SrcLayout.StoreFormat = 0u;
  Plan->SrcLayout.UvSwapEn = 1u;
  Plan->SrcLayout.YStride = SrcYStride;
  Plan->SrcLayout.BufferBytes = SrcYStride * SrcH;
  Plan->SrcLayout.Width = SrcW;
  Plan->SrcLayout.Height = SrcH;
  Plan->SrcLayout.ColorFormat = HRX_COLOR_FMT_RGB;
  Plan->SrcWidth = SrcW;
  Plan->SrcHeight = SrcH;
  Plan->ChromaStandard = Chroma;
  Plan->QuantRange = Range;
  Plan->OutFormat = OutFmt;
  Plan->OutWidth = OutW;
  Plan->OutHeight = OutH;
  Plan->OutStride = OutStride;
  Plan->BottomUp = BottomUp;
  Plan->MapX = MapBuf;
  Plan->MapXLen = OutW;
  Plan->MapY = MapBuf + OutW;
  Plan->MapYLen = OutH;
  for (x = 0u; x < OutW; x++) {
    MapBuf[x] = (uint32_t)((uint64_t)x * (uint64_t)SrcW / (uint64_t)OutW);
  }
  for (y = 0u; y < OutH; y++) {
    MapBuf[OutW + y] = (uint32_t)((uint64_t)y * (uint64_t)SrcH / (uint64_t)OutH);
  }
}

static uint32_t
NextXorShift32 (uint32_t *State)
{
  uint32_t x = *State;

  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *State = x;
  return x;
}

void
TestConvNeon (void)
{
  static uint8_t  NeonSrc[6225920u];
  static uint8_t  NeonSrcBackup[6225920u];
  static uint8_t  DstRef[8600000u];
  static uint8_t  DstVec[8600000u];
  static uint32_t NeonMap[8192u];
  HRX_SIGNAL       boardSig;
  HRX_FRAME_LAYOUT lay;
  HRX_CONV_PLAN    plan;
  long long        freq = 0, t0 = 0, t1 = 0;
  double           cUs[3] = { 0.0, 0.0, 0.0 };
  double           nUs[3] = { 0.0, 0.0, 0.0 };
  uint32_t         fmt, stdIdx, rngIdx, x, y, i;

  Section ("conv neon");

  // 1) 有限范围展开覆盖全部 256 个输入字节值（0..255）：32x2 帧在三种输出与两种色度标准下逐字节一致。
  {
    uint32_t allMatch = 1u;

    for (i = 0u; i < 256u; i++) {
      NeonSrc[i * 3u + 0u] = (uint8_t)i;
      NeonSrc[i * 3u + 1u] = (uint8_t)(255u - i);
      NeonSrc[i * 3u + 2u] = (uint8_t)((i * 73u + 19u) & 0xFFu);
    }
    memcpy (NeonSrcBackup, NeonSrc, 256u * 3u);
    for (stdIdx = 0u; stdIdx < 2u; stdIdx++) {
      uint32_t chroma = (stdIdx == 0u) ? HRX_CHROMA_BT601 : HRX_CHROMA_BT709;

      for (fmt = 0u; fmt < 3u; fmt++) {
        uint32_t stride = (fmt == HRX_CONV_OUT_NV12) ? 128u
                        : (fmt == HRX_CONV_OUT_YUY2) ? 256u : 512u;
        size_t   totalBytes = (fmt == HRX_CONV_OUT_NV12) ? (size_t)stride * 3u + 16u
                                                         : (size_t)stride * 2u + 16u;

        BuildDirectBgrPlan (&plan, 128u, 2u, 384u, fmt, 128u, 2u, stride,
                            chroma, HRX_RANGE_LIMITED, (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, NeonMap);
        memset (DstRef, 0x5Au, totalBytes);
        memset (DstVec, 0x5Au, totalBytes);
        HrxConvFrameScalar (&plan, NeonSrc, NeonSrc, DstRef);
        HrxConvFrameNeon (&plan, NeonSrc, NeonSrc, DstVec);
        if (memcmp (DstRef, DstVec, totalBytes) != 0 ||
            memcmp (NeonSrc, NeonSrcBackup, 256u * 3u) != 0) {
          allMatch = 0u;
        }
      }
    }
    Check (allMatch == 1u,
           "limited-range BGR24 covering all 256 byte values: NEON == scalar across NV12/YUY2/RGB32 & BT.601/709, src untouched");
  }

  // 2) 开发板实测 1920x1080 BGR24 布局（YStride = 5760，BufferBytes = 6,225,920）八条静态彩条：
  //    三种输出、全范围与有限范围、BT.709 与 BT.601 全组合逐字节比对，并测量主机耗时。
  HrxSignalDecode (&BoardRawDiag, &boardSig);
  HrxFrameLayoutCompute (&boardSig, &lay);
  memset (NeonSrc, 0x3Cu, lay.BufferBytes);
  for (y = 0u; y < 1080u; y++) {
    static const uint8_t bars[8][3] = {
      { 191u, 191u, 191u }, { 0u, 191u, 191u }, { 191u, 191u, 0u }, { 0u, 191u, 0u },
      { 191u, 0u, 191u },   { 0u, 0u, 191u },   { 191u, 0u, 0u },   { 0u, 0u, 0u },
    };
    for (x = 0u; x < 1920u; x++) {
      uint32_t bIdx = x / 240u;
      uint8_t *p = NeonSrc + (size_t)y * lay.YStride + (size_t)x * 3u;

      p[0] = bars[bIdx][0];
      p[1] = bars[bIdx][1];
      p[2] = bars[bIdx][2];
    }
  }
  memcpy (NeonSrcBackup, NeonSrc, lay.BufferBytes);

  QueryPerformanceFrequency (&freq);
  for (fmt = 0u; fmt < 3u; fmt++) {
    uint32_t stride = HrxPinStride (0, fmt, 1920u);
    uint32_t imgBytes = HrxModeImageBytes (fmt, 1920u, 1080u);
    uint32_t allCombOk = 1u;
    uint32_t iter;

    for (stdIdx = 0u; stdIdx < 2u; stdIdx++) {
      for (rngIdx = 0u; rngIdx < 2u; rngIdx++) {
        HRX_SIGNAL sigVar = boardSig;

        sigVar.ChromaStandard = (stdIdx == 0u) ? HRX_CHROMA_BT709 : HRX_CHROMA_BT601;
        sigVar.QuantRange = (rngIdx == 0u) ? HRX_RANGE_FULL : HRX_RANGE_LIMITED;
        HrxConvPlanInit (&plan, &sigVar, &lay, fmt, 1920u, 1080u, stride,
                         (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, NeonMap, sizeof (NeonMap));
        memset (DstRef, 0xA5u, (size_t)imgBytes + 16u);
        memset (DstVec, 0xA5u, (size_t)imgBytes + 16u);
        HrxConvFrameScalar (&plan, NeonSrc, NeonSrc, DstRef);
        HrxConvFrameNeon (&plan, NeonSrc, NeonSrc, DstVec);
        if (memcmp (DstRef, DstVec, (size_t)imgBytes + 16u) != 0) {
          allCombOk = 0u;
        }
      }
    }
    Check (allCombOk == 1u && memcmp (NeonSrc, NeonSrcBackup, lay.BufferBytes) == 0,
           "1920x1080 BGR24 8-bar format %u: NEON == scalar across BT.709/601 x full/limited (%u bytes), src untouched",
           fmt, imgBytes);

    HrxConvPlanInit (&plan, &boardSig, &lay, fmt, 1920u, 1080u, stride,
                     (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, NeonMap, sizeof (NeonMap));
    QueryPerformanceCounter (&t0);
    for (iter = 0u; iter < 8u; iter++) {
      HrxConvFrameScalar (&plan, NeonSrc, NeonSrc, DstRef);
    }
    QueryPerformanceCounter (&t1);
    if (freq > 0) {
      cUs[fmt] = ((double)(t1 - t0) * 1000000.0) / ((double)freq * 8.0);
    }
    QueryPerformanceCounter (&t0);
    for (iter = 0u; iter < 8u; iter++) {
      HrxConvFrameNeon (&plan, NeonSrc, NeonSrc, DstVec);
    }
    QueryPerformanceCounter (&t1);
    if (freq > 0) {
      nUs[fmt] = ((double)(t1 - t0) * 1000000.0) / ((double)freq * 8.0);
    }
  }
  printf ("  note  host 1920x1080 BGR24 scalar C avg (8 runs): NV12 %.1f us, YUY2 %.1f us, RGB32 %.1f us"
          " (x64 lane-emulated NEON: NV12 %.1f us, YUY2 %.1f us, RGB32 %.1f us)\n",
          cUs[0], cUs[1], cUs[2], nUs[0], nUs[1], nUs[2]);

  // 3) 1920x1080 BGR24 伪随机内容一帧：覆盖任意像素配对平均与舍入边界，三种输出逐字节比对。
  {
    uint32_t rng = 0x9E3779B9u;

    for (y = 0u; y < 1080u; y++) {
      uint8_t *row = NeonSrc + (size_t)y * lay.YStride;

      for (x = 0u; x < 1920u; x++) {
        uint32_t r = NextXorShift32 (&rng);

        row[x * 3u + 0u] = (uint8_t)(r & 0xFFu);
        row[x * 3u + 1u] = (uint8_t)((r >> 8) & 0xFFu);
        row[x * 3u + 2u] = (uint8_t)((r >> 16) & 0xFFu);
      }
    }
    memcpy (NeonSrcBackup, NeonSrc, lay.BufferBytes);
    for (fmt = 0u; fmt < 3u; fmt++) {
      uint32_t stride = HrxPinStride (0, fmt, 1920u);
      uint32_t imgBytes = HrxModeImageBytes (fmt, 1920u, 1080u);
      uint32_t randOk = 1u;

      for (rngIdx = 0u; rngIdx < 2u; rngIdx++) {
        HRX_SIGNAL sigVar = boardSig;

        sigVar.QuantRange = (rngIdx == 0u) ? HRX_RANGE_FULL : HRX_RANGE_LIMITED;
        HrxConvPlanInit (&plan, &sigVar, &lay, fmt, 1920u, 1080u, stride,
                         (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, NeonMap, sizeof (NeonMap));
        memset (DstRef, 0x5Au, (size_t)imgBytes + 16u);
        memset (DstVec, 0x5Au, (size_t)imgBytes + 16u);
        HrxConvFrameScalar (&plan, NeonSrc, NeonSrc, DstRef);
        HrxConvFrameNeon (&plan, NeonSrc, NeonSrc, DstVec);
        if (memcmp (DstRef, DstVec, (size_t)imgBytes + 16u) != 0) {
          randOk = 0u;
        }
      }
      Check (randOk == 1u && memcmp (NeonSrc, NeonSrcBackup, lay.BufferBytes) == 0,
             "1920x1080 BGR24 pseudo-random frame format %u: NEON == scalar (full & limited, 0 byte diff)",
             fmt);
    }
  }

  // 4) 奇数宽高、非 16 倍数尾部边界、非紧致源/目标行距及水平垂直缩放：
  //    覆盖 1919x1079、33x17、18x19、1x1、1918x1078、34x18 及 1280x720->1920x1080。
  {
    static const struct {
      uint32_t SrcW, SrcH, SrcPad, OutW, OutH, OutPad;
    } cases[] = {
      { 1919u, 1079u, 37u, 1919u, 1079u, 32u },
      {   33u,   17u, 19u,   33u,   17u, 16u },
      {   18u,   19u, 11u,   18u,   19u, 20u },
      {    1u,    1u,  5u,    1u,    1u,  8u },
      { 1918u, 1078u, 64u, 1918u, 1078u, 64u },
      {   34u,   18u,  0u,   34u,   18u,  0u },
      { 1280u,  720u, 64u, 1920u, 1080u, 64u },
    };
    uint32_t c;

    for (c = 0u; c < (uint32_t)(sizeof (cases) / sizeof (cases[0])); c++) {
      uint32_t srcStride = cases[c].SrcW * 3u + cases[c].SrcPad;
      uint32_t caseOk = 1u;

      for (fmt = 0u; fmt < 3u; fmt++) {
        uint32_t minOut = (fmt == HRX_CONV_OUT_NV12) ? ((cases[c].OutW + 1u) & ~1u)
                        : (fmt == HRX_CONV_OUT_YUY2) ? (cases[c].OutW * 2u)
                                                     : (cases[c].OutW * 4u);
        uint32_t outStride = minOut + cases[c].OutPad;
        uint32_t outRows = (fmt == HRX_CONV_OUT_NV12)
                         ? (cases[c].OutH + (cases[c].OutH + 1u) / 2u)
                         : cases[c].OutH;
        size_t totalBytes = (size_t)outStride * outRows + 32u;

        for (rngIdx = 0u; rngIdx < 2u; rngIdx++) {
          BuildDirectBgrPlan (&plan, cases[c].SrcW, cases[c].SrcH, srcStride,
                              fmt, cases[c].OutW, cases[c].OutH, outStride,
                              (c & 1u) ? HRX_CHROMA_BT601 : HRX_CHROMA_BT709,
                              (rngIdx == 0u) ? HRX_RANGE_FULL : HRX_RANGE_LIMITED,
                              (fmt == HRX_CONV_OUT_RGB32 && (c & 1u) == 0u) ? 1u : 0u,
                              NeonMap);
          memset (DstRef, 0xC3u, totalBytes);
          memset (DstVec, 0xC3u, totalBytes);
          HrxConvFrameScalar (&plan, NeonSrc, NeonSrc, DstRef);
          HrxConvFrameNeon (&plan, NeonSrc, NeonSrc, DstVec);
          if (memcmp (DstRef, DstVec, totalBytes) != 0) {
            caseOk = 0u;
          }
        }
      }
      Check (caseOk == 1u,
             "boundary %ux%u (srcStride+%u) -> %ux%u (outStride+%u): NEON == scalar across NV12/YUY2/RGB32 & padding",
             cases[c].SrcW, cases[c].SrcH, cases[c].SrcPad,
             cases[c].OutW, cases[c].OutH, cases[c].OutPad);
    }
  }
}

// 整帧转换一次写到 Ref，再按 n = NFrom..NTo 逐条带转换（顺序执行）写到 Out，核对两块缓冲的前
// Total 字节逐字节相同（两块缓冲先填 0x5A，含行距填充区与缓冲尾）。Engine 0 = 标量入口，1 = 驱动在
// ARM64 上走的 NEON 入口。全部一致返回 1；不一致的 n 写一行 info。
static uint32_t
ConvBandsMatchWhole (const HRX_CONV_PLAN *Plan, const uint8_t *Src, size_t Total, uint32_t NFrom,
                     uint32_t NTo, uint32_t Engine, uint8_t *Ref, uint8_t *Out)
{
  uint32_t ok = 1u;
  uint32_t n, i, s, e;

  memset (Ref, 0x5Au, Total);
  if (Engine == 0u) {
    HrxConvFrame (Plan, Src, Src, Ref);
  } else {
    HrxConvFrameNeon (Plan, Src, Src, Ref);
  }
  for (n = NFrom; n <= NTo; n++) {
    memset (Out, 0x5Au, Total);
    for (i = 0u; i < n; i++) {
      (void)HrxConvBandRange (Plan->OutHeight, n, i, &s, &e);
      if (s >= e) {
        continue;
      }
      if (Engine == 0u) {
        HrxConvRows (Plan, Src, Src, Out, s, e);
      } else {
        HrxConvRowsNeon (Plan, Src, Src, Out, s, e);
      }
    }
    if (memcmp (Ref, Out, Total) != 0) {
      ok = 0u;
      printf ("  info  format %u, %ux%u, engine %u: %u bands differ from the whole frame\n",
              Plan->OutFormat, Plan->OutWidth, Plan->OutHeight, Engine, n);
    }
  }
  return ok;
}

// 分带并行转换（hrx_conv.h 的 HrxConvBandRange、hrx_calc.h 的 HrxConvBandCount 与
// HrxCpuFastCount；frame-dma/design.md 的"性能"一节）。条带期望值由脚本按规则算出：起点
// floor(H × i ÷ n) 向下取偶数，末条终点 H，其余终点 floor(H × (i + 1) ÷ n) 向下取偶数。
// 逐字节一致的真实输入是开发板实测的 1080p 读数（BoardRawDiag）解码出的信号描述（BGR24、
// BT.709、全范围，与 conv 组同一份），处理器等级取本板 MADT（A55 = 0 x4、A76 = 1 x4，
// 开发板实测亲和性 0xF0）。
void
TestConvBands (void)
{
  static const struct {
    uint32_t H, N;
    uint32_t S[4], E[4];
  } table[] = {
    { 1080u, 2u, { 0u, 540u }, { 540u, 1080u } },
    { 1080u, 3u, { 0u, 360u, 720u }, { 360u, 720u, 1080u } },
    { 1080u, 4u, { 0u, 270u, 540u, 810u }, { 270u, 540u, 810u, 1080u } },
    {  720u, 2u, { 0u, 360u }, { 360u, 720u } },
    {  720u, 4u, { 0u, 180u, 360u, 540u }, { 180u, 360u, 540u, 720u } },
    { 1082u, 4u, { 0u, 270u, 540u, 810u }, { 270u, 540u, 810u, 1082u } },
    {    2u, 4u, { 0u, 0u, 0u, 0u }, { 0u, 0u, 0u, 2u } },
    {    4u, 4u, { 0u, 0u, 2u, 2u }, { 0u, 2u, 2u, 4u } },
  };
  static const uint32_t switches[] = { 0u, 1u, 2u, 3u, 4u, 5u, 0xFFFFFFFFu };
  static const uint32_t cores[] = { 0u, 1u, 2u, 4u };
  static const uint8_t rk3588[HRX_CPU_TABLE_MAX] = { 0u, 0u, 0u, 0u, 1u, 1u, 1u, 1u };
  static const uint8_t uniform[HRX_CPU_TABLE_MAX] = { 0u };
  static uint8_t  BandSrc[6225920u];
  static uint8_t  BandRef[8400000u];
  static uint8_t  BandOut[8400000u];
  static uint32_t BandMap[8192u];
  HRX_SIGNAL       boardSig;
  HRX_FRAME_LAYOUT lay;
  HRX_CONV_PLAN    plan;
  HRX_CPU_PICK     pick;
  uint32_t         c, i, h, n, s, e, x, y;
  uint32_t         ok;
  uint32_t         rng = 0x9E3779B9u;

  Section ("conv bands");

  // 1) 条带切分：期望值表 8 组逐条核对。
  for (c = 0u; c < (uint32_t)(sizeof (table) / sizeof (table[0])); c++) {
    ok = 1u;
    for (i = 0u; i < table[c].N; i++) {
      if (HrxConvBandRange (table[c].H, table[c].N, i, &s, &e) != HRX_CONV_BAND_OK ||
          s != table[c].S[i] || e != table[c].E[i]) {
        ok = 0u;
      }
    }
    Check (ok == 1u, "band range H %u, n %u: [%u,%u) [%u,%u) [%u,%u) [%u,%u) (first n bands)",
           table[c].H, table[c].N, table[c].S[0], table[c].E[0], table[c].S[1], table[c].E[1],
           table[c].S[2], table[c].E[2], table[c].S[3], table[c].E[3]);
  }
  s = 7u;
  e = 7u;
  Check (HrxConvBandRange (1080u, 0u, 0u, &s, &e) == HRX_CONV_BAND_INVALID && s == 0u && e == 0u,
         "band range with Bands 0 -> invalid, outputs 0");
  s = 7u;
  e = 7u;
  Check (HrxConvBandRange (1080u, 2u, 2u, &s, &e) == HRX_CONV_BAND_INVALID && s == 0u && e == 0u,
         "band range with Index 2 >= Bands 2 -> invalid, outputs 0");
  s = 7u;
  e = 7u;
  Check (HrxConvBandRange (1080u, 4u, 9u, &s, &e) == HRX_CONV_BAND_INVALID && s == 0u && e == 0u,
         "band range with Index 9 >= Bands 4 -> invalid, outputs 0");

  // 每个偶数 H（2..2160）与 n = 1..4：首尾相接、覆盖 [0, H)、非末条的起止都是偶数。
  ok = 1u;
  for (h = 2u; h <= 2160u; h += 2u) {
    for (n = 1u; n <= 4u; n++) {
      uint32_t prevEnd = 0u;

      for (i = 0u; i < n; i++) {
        if (HrxConvBandRange (h, n, i, &s, &e) != HRX_CONV_BAND_OK || s != prevEnd || e < s) {
          ok = 0u;
        }
        if (i + 1u < n && ((s & 1u) != 0u || (e & 1u) != 0u)) {
          ok = 0u;
        }
        prevEnd = e;
      }
      if (prevEnd != h) {
        ok = 0u;
      }
    }
  }
  Check (ok == 1u, "every even H 2..2160 x n 1..4: bands are contiguous, cover [0,H), non-last bounds even");

  // 每个奇数 H（1..2161）与 n = 1..4：同上，并核对末条起点为偶数、终点为 H（奇数行只落在末条，
  // NV12 的最后一个色度行只由末条写）。
  ok = 1u;
  for (h = 1u; h <= 2161u; h += 2u) {
    for (n = 1u; n <= 4u; n++) {
      uint32_t prevEnd = 0u;

      for (i = 0u; i < n; i++) {
        if (HrxConvBandRange (h, n, i, &s, &e) != HRX_CONV_BAND_OK || s != prevEnd || e < s ||
            (s & 1u) != 0u) {
          ok = 0u;
        }
        if (i + 1u < n && (e & 1u) != 0u) {
          ok = 0u;
        }
        if (i + 1u == n && e != h) {
          ok = 0u;
        }
        prevEnd = e;
      }
    }
  }
  Check (ok == 1u,
         "every odd H 1..2161 x n 1..4: bands contiguous, all starts and non-last ends even, last band ends at H");
  ok = 1u;
  for (i = 0u; i < 3u; i++) {
    (void)HrxConvBandRange (1081u, 3u, i, &s, &e);
    if (s != ((i == 0u) ? 0u : (i == 1u) ? 360u : 720u) || e != ((i == 0u) ? 360u : (i == 1u) ? 720u : 1081u)) {
      ok = 0u;
    }
  }
  Check (ok == 1u, "band range H 1081, n 3: [0,360) [360,720) [720,1081)");

  // 2) 条带数选择：开关 x 大核个数的全部组合。
  ok = 1u;
  for (c = 0u; c < (uint32_t)(sizeof (switches) / sizeof (switches[0])); c++) {
    for (i = 0u; i < (uint32_t)(sizeof (cores) / sizeof (cores[0])); i++) {
      uint32_t invalid = 7u;
      uint32_t got = HrxConvBandCount (switches[c], cores[i], &invalid);
      uint32_t wantInvalid = (switches[c] < 1u || switches[c] > 4u) ? 1u : 0u;
      uint32_t eff = (wantInvalid != 0u) ? 2u : switches[c];
      uint32_t cap = (cores[i] == 0u) ? 1u : cores[i];
      uint32_t want = (eff < cap) ? eff : cap;

      if (got != want || invalid != wantInvalid || got < 1u) {
        ok = 0u;
        printf ("  info  ConvBands %u, fast cores %u -> %u (invalid %u), want %u (invalid %u)\n",
                switches[c], cores[i], got, invalid, want, wantInvalid);
      }
    }
  }
  Check (ok == 1u,
         "band count: switches 0,1,2,3,4,5,0xFFFFFFFF x fast cores 0,1,2,4 -> min(valid switch, cores), at least 1;"
         " 0, 5, 0xFFFFFFFF flagged invalid and counted as 2");
  {
    uint32_t invalid = 7u;

    Check (HrxConvBandCount (0u, 4u, &invalid) == 2u && invalid == 1u &&
           HrxConvBandCount (4u, 4u, &invalid) == 4u && invalid == 0u &&
           HrxConvBandCount (4u, 0u, &invalid) == 1u && invalid == 0u,
           "band count spot checks: (0, 4) -> 2 invalid; (4, 4) -> 4; (4, 0) -> 1");
  }
  HrxCpuPickFastest (rk3588, 0xFFull, &pick);
  Check (pick.FastMask == 0xF0ull && HrxCpuFastCount (&pick) == 4u,
         "RK3588 MADT classes (board affinity 0xF0) -> 4 processors in the fastest class");
  HrxCpuPickFastest (uniform, 0xFFull, &pick);
  Check (HrxCpuFastCount (&pick) == 8u, "8 processors of one class -> all 8 are the fastest class");
  HrxCpuPickFastest (rk3588, 0ull, &pick);
  Check (HrxCpuFastCount (&pick) == 0u && HrxConvBandCount (2u, HrxCpuFastCount (&pick), &n) == 1u,
         "no processor reading -> 0 fast processors -> 1 band");

  // 3) 逐字节一致：整帧转换一次，再按 n = 2、3、4 逐条带转换到另一块缓冲（顺序执行），两块缓冲
  //    逐字节相同（含行距填充区保持 0x5A）。标量入口与驱动在 ARM64 上走的 NEON 入口各核对一遍。
  HrxSignalDecode (&BoardRawDiag, &boardSig);
  HrxFrameLayoutCompute (&boardSig, &lay);
  for (y = 0u; y < 1080u; y++) {
    uint8_t *row = BandSrc + (size_t)y * lay.YStride;

    for (x = 0u; x < lay.YStride; x++) {
      row[x] = (uint8_t)(NextXorShift32 (&rng) & 0xFFu);
    }
  }
  for (c = 0u; c < 4u; c++) {
    // 计划 0～2：开发板实测 1080p BGR24 到 NV12、YUY2、RGB32（自下而上）；计划 3：720p BGR24
    // 缩放到 1080p NV12。输出行距比最小行距多 64 字节，核对填充区不被改写。
    uint32_t fmt = (c == 3u) ? HRX_CONV_OUT_NV12 : c;
    uint32_t minStride = (fmt == HRX_CONV_OUT_NV12) ? 1920u : (fmt == HRX_CONV_OUT_YUY2) ? 3840u : 7680u;
    uint32_t stride = minStride + 64u;
    uint32_t rows = (fmt == HRX_CONV_OUT_NV12) ? 1620u : 1080u;
    size_t   total = (size_t)stride * rows + 64u;
    uint32_t engine;

    if (c < 3u) {
      Check (HrxConvPlanInit (&plan, &boardSig, &lay, fmt, 1920u, 1080u, stride,
                              (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, BandMap, sizeof (BandMap)) == HRX_CONV_OK,
             "plan for board 1080p BGR24 -> format %u stride %u", fmt, stride);
    } else {
      BuildDirectBgrPlan (&plan, 1280u, 720u, 3840u, fmt, 1920u, 1080u, stride,
                          HRX_CHROMA_BT709, HRX_RANGE_FULL, 0u, BandMap);
    }
    for (engine = 0u; engine < 2u; engine++) {
      ok = 1u;
      memset (BandRef, 0x5Au, total);
      if (engine == 0u) {
        HrxConvFrame (&plan, BandSrc, BandSrc, BandRef);
      } else {
        HrxConvFrameNeon (&plan, BandSrc, BandSrc, BandRef);
      }
      for (n = 2u; n <= 4u; n++) {
        memset (BandOut, 0x5Au, total);
        for (i = 0u; i < n; i++) {
          (void)HrxConvBandRange (plan.OutHeight, n, i, &s, &e);
          if (s >= e) {
            continue;
          }
          if (engine == 0u) {
            HrxConvRows (&plan, BandSrc, BandSrc, BandOut, s, e);
          } else {
            HrxConvRowsNeon (&plan, BandSrc, BandSrc, BandOut, s, e);
          }
        }
        if (memcmp (BandRef, BandOut, total) != 0) {
          ok = 0u;
          printf ("  info  plan %u engine %u: %u bands differ from the whole frame\n", c, engine, n);
        }
      }
      Check (ok == 1u,
             "%s %s: bands n = 2, 3, 4 byte-identical to the whole-frame conversion (%u bytes incl. stride padding)",
             (c == 0u) ? "board 1080p -> NV12" : (c == 1u) ? "board 1080p -> YUY2"
             : (c == 2u) ? "board 1080p -> RGB32 bottom-up" : "720p -> 1080p NV12 scaled",
             (engine == 0u) ? "HrxConvRows" : "HrxConvRowsNeon", (uint32_t)total);
    }
  }

  // 4) 输出高不能被条带数整除（1082、726，n = 3、4）与输出高为奇数（1081、725，n = 2、3、4）：
  //    开发板实测 1080p BGR24 源纵向缩放到这些高度，条带转换逐字节等于整帧转换。HrxConvPlanInit
  //    拒绝奇数输出高，驱动不会建出奇数高的计划；奇数高的计划由 BuildDirectBgrPlan 直接构造，
  //    核对 HrxConvBandRange 与 HrxConvRows 在奇数高上的约定本身（末条独占奇数行）。
  {
    static const uint32_t heights[] = { 1082u, 726u, 1081u, 725u };
    static const uint32_t fmts[] = { HRX_CONV_OUT_NV12, HRX_CONV_OUT_RGB32, HRX_CONV_OUT_YUY2 };
    uint32_t hi, fi, engine;

    for (hi = 0u; hi < 4u; hi++) {
      uint32_t oh = heights[hi];
      uint32_t odd = oh & 1u;

      for (fi = 0u; fi < 3u; fi++) {
        uint32_t fmt = fmts[fi];
        uint32_t stride = ((fmt == HRX_CONV_OUT_NV12) ? 1920u : (fmt == HRX_CONV_OUT_YUY2) ? 3840u : 7680u) + 64u;
        uint32_t rows = (fmt == HRX_CONV_OUT_NV12) ? (oh + (oh + 1u) / 2u) : oh;
        size_t   total = (size_t)stride * rows + 64u;

        // 偶数高只核对 NV12 与 RGB32（自下而上）；奇数高三种格式都核对。
        if (odd == 0u && fmt == HRX_CONV_OUT_YUY2) {
          continue;
        }
        BuildDirectBgrPlan (&plan, 1920u, 1080u, lay.YStride, fmt, 1920u, oh, stride,
                            HRX_CHROMA_BT709, HRX_RANGE_FULL, (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, BandMap);
        for (engine = 0u; engine < 2u; engine++) {
          ok = ConvBandsMatchWhole (&plan, BandSrc, total, (odd != 0u) ? 2u : 3u, 4u, engine, BandRef, BandOut);
          Check (ok == 1u,
                 "board 1080p -> %s 1920x%u (%s height) %s: bands n = %s byte-identical to the whole frame",
                 (fmt == HRX_CONV_OUT_NV12) ? "NV12" : (fmt == HRX_CONV_OUT_YUY2) ? "YUY2" : "RGB32 bottom-up",
                 oh, (odd != 0u) ? "odd" : "even, bands of unequal size",
                 (engine == 0u) ? "HrxConvRows" : "HrxConvRowsNeon", (odd != 0u) ? "2, 3, 4" : "3, 4");
        }
      }
    }
  }

  // 5) NV12 奇数高的末行：最后一个色度行只有一行亮度，色度取该行样本自身（纵向复用末行样本）。
  //    对照：高 H + 1 的计划，第 H 行映射到与第 H - 1 行相同的源行；两者的亮度前 H 行与全部色度行
  //    应逐字节相同（色度平面的起点分别在 H 行与 H + 1 行之后）。
  {
    static uint32_t BandMap2[8192u];
    static const uint32_t oddH[] = { 1081u, 725u };
    HRX_CONV_PLAN plan2;
    uint32_t hi, engine;

    for (hi = 0u; hi < 2u; hi++) {
      uint32_t oh = oddH[hi];
      uint32_t stride = 1920u + 64u;
      uint32_t uvRows = (oh + 1u) / 2u;
      size_t   total = (size_t)stride * (oh + 1u + uvRows) + 64u;

      BuildDirectBgrPlan (&plan, 1920u, 1080u, lay.YStride, HRX_CONV_OUT_NV12, 1920u, oh, stride,
                          HRX_CHROMA_BT709, HRX_RANGE_FULL, 0u, BandMap);
      BuildDirectBgrPlan (&plan2, 1920u, 1080u, lay.YStride, HRX_CONV_OUT_NV12, 1920u, oh + 1u, stride,
                          HRX_CHROMA_BT709, HRX_RANGE_FULL, 0u, BandMap2);
      // BuildDirectBgrPlan 把纵向映射放在 MapBuf + OutW 处。
      for (y = 0u; y < oh; y++) {
        BandMap2[1920u + y] = BandMap[1920u + y];
      }
      BandMap2[1920u + oh] = BandMap[1920u + oh - 1u];
      for (engine = 0u; engine < 2u; engine++) {
        memset (BandRef, 0x5Au, total);
        memset (BandOut, 0x5Au, total);
        if (engine == 0u) {
          HrxConvFrame (&plan, BandSrc, BandSrc, BandRef);
          HrxConvFrame (&plan2, BandSrc, BandSrc, BandOut);
        } else {
          HrxConvFrameNeon (&plan, BandSrc, BandSrc, BandRef);
          HrxConvFrameNeon (&plan2, BandSrc, BandSrc, BandOut);
        }
        Check (memcmp (BandRef, BandOut, (size_t)stride * oh) == 0 &&
               memcmp (BandRef + (size_t)stride * oh, BandOut + (size_t)stride * (oh + 1u),
                       (size_t)stride * uvRows) == 0,
               "NV12 1920x%u %s: last chroma row reuses the last luma row's samples (equals height %u with"
               " row %u mapped like row %u)", oh, (engine == 0u) ? "HrxConvFrame" : "HrxConvFrameNeon",
               oh + 1u, oh, oh - 1u);
      }
    }
  }
}

// 格式转换工作线程池的派发与停止判定（hrx_calc.h 的 HrxConvDispatchBands、HrxConvStopRequestSince、
// HrxConvStopAfterDrain，配合 HrxPollStep）。时刻是模拟时钟（毫秒），时限 HRX_PIN_KICK_WAIT_MS。
// 重点是"第一次停止等不到派发权、之后再停止"：第二次停止置退出事件时，等线程退出的时限必须从
// 置位时刻起算，不能沿用第一次停止请求的时刻（否则一开始就已超时，线程与设备上下文被白白保留）。
// 条带数取开发板实测的缺省 2 条带（1 个工作线程）与开关 4（3 个工作线程）。
void
TestConvPoolStop (void)
{
  uint32_t since, poll, setExit = 7u, exitSince = 7u, t, exitAt;

  Section ("conv pool stop");

  // 派发：没有工作线程、没取到派发权、池不可派发、条带数 1 时都整帧单线程；条带数不超过线程数 + 1。
  Check (HrxConvDispatchBands (0u, 1u, 1u, 2u) == 1u && HrxConvDispatchBands (3u, 0u, 1u, 4u) == 1u &&
         HrxConvDispatchBands (3u, 1u, 0u, 4u) == 1u && HrxConvDispatchBands (3u, 1u, 1u, 1u) == 1u,
         "dispatch: no worker, dispatch flag not acquired, pool not ready or 1 band -> whole frame on the kick thread");
  Check (HrxConvDispatchBands (1u, 1u, 1u, 2u) == 2u && HrxConvDispatchBands (3u, 1u, 1u, 4u) == 4u &&
         HrxConvDispatchBands (1u, 1u, 1u, 4u) == 2u,
         "dispatch: board default 1 worker / 2 bands -> 2; 3 workers / 4 bands -> 4; 1 worker / 4 bands -> 2");

  // 停止请求的时刻：第一次停止（清掉 ConvPoolReady）或从未记过时取当前时刻，否则沿用。
  Check (HrxConvStopRequestSince (1u, 0u, 500u) == 500u && HrxConvStopRequestSince (1u, 400u, 500u) == 500u &&
         HrxConvStopRequestSince (0u, 0u, 700u) == 700u && HrxConvStopRequestSince (0u, 1000u, 9000u) == 1000u,
         "stop request time: first stop or unset -> now; a later stop keeps the first request time");

  // 正常停止：派发权立即回收，退出事件本次才置，等线程退出从置位时刻（503 ms）起算。
  Check (HrxConvStopAfterDrain (HRX_POLL_DONE, 0u, 500u, 503u, &setExit, &exitSince) == HRX_CONV_STOP_EXIT &&
         setExit == 1u && exitSince == 503u,
         "normal stop: dispatch drained -> set the exit event now, exit wait counted from 503 ms");

  // 第一次停止（1000 ms）：一帧卡在派发中，派发权一直未回收，在 3000 ms 超时；不置退出事件。
  since = HrxConvStopRequestSince (1u, 0u, 1000u);
  for (t = since;; t++) {
    poll = HrxPollStep (0u, t, since, HRX_PIN_KICK_WAIT_MS);
    if (poll != HRX_POLL_AGAIN) {
      break;
    }
  }
  Check (poll == HRX_POLL_TIMEOUT && t == 3000u &&
         HrxConvStopAfterDrain (poll, 0u, since, t, &setExit, &exitSince) == HRX_CONV_STOP_KEEP &&
         setExit == 0u && exitSince == 1000u,
         "first stop at 1000 ms: dispatch still held at 3000 ms -> keep, exit event not set");

  // 那一帧在 4000 ms 做完、放开派发权；第二次停止在 10000 ms：请求时刻仍是 1000 ms，派发权已回收，
  // 本次置退出事件，等线程退出从 10000 ms 起算。工作线程在置位后 5 ms 退出，判定为退出完成。
  since = HrxConvStopRequestSince (0u, since, 10000u);
  poll = HrxPollStep (1u, 10000u, since, HRX_PIN_KICK_WAIT_MS);
  Check (since == 1000u && poll == HRX_POLL_DONE &&
         HrxConvStopAfterDrain (poll, 0u, since, 10000u, &setExit, &exitSince) == HRX_CONV_STOP_EXIT &&
         setExit == 1u && exitSince == 10000u,
         "second stop at 10000 ms: dispatch drained -> set the exit event, exit wait counted from 10000 ms");
  exitAt = 0u;
  for (t = exitSince;; t++) {
    poll = HrxPollStep ((t >= exitSince + 5u) ? 1u : 0u, t, exitSince, HRX_PIN_KICK_WAIT_MS);
    if (poll != HRX_POLL_AGAIN) {
      exitAt = t;
      break;
    }
  }
  Check (poll == HRX_POLL_DONE && exitAt == 10005u && HrxAsyncMayRelease (poll) == 1u,
         "second stop: worker exits 5 ms after the exit event -> DONE, thread reference released");
  Check (HrxPollStep (0u, 10000u, 1000u, HRX_PIN_KICK_WAIT_MS) == HRX_POLL_TIMEOUT,
         "counting the exit wait from the first request (1000 ms) would time out at once at 10000 ms");

  // 退出事件已置（上一次停止置过而线程未在时限内退出，或建池失败的分支置过）：不再置，沿用置位时刻。
  Check (HrxConvStopAfterDrain (HRX_POLL_DONE, 1u, 10000u, 15000u, &setExit, &exitSince) == HRX_CONV_STOP_EXIT &&
         setExit == 0u && exitSince == 10000u,
         "exit event already set at 10000 ms -> not set again, exit wait keeps 10000 ms");
  Check (HrxConvStopAfterDrain (HRX_POLL_TIMEOUT, 1u, 10000u, 15000u, &setExit, &exitSince) == HRX_CONV_STOP_KEEP &&
         setExit == 0u && exitSince == 10000u,
         "dispatch not drained -> keep regardless of the exit event");
}

void
TestPinKickDrain (void)
{
  HRX_PIN_KICK_STATE ks;
  uint64_t           counter = 0ull, s1, s2, wrapCounter = ~0ull, active = 0ull;
  uint32_t           elapsed = 0u, steps = 0u;

  Section ("pin kick drain");
  s1 = HrxPinNextSerial (&counter);
  s2 = HrxPinNextSerial (&counter);
  Check (s1 == 1ull && s2 == 2ull && HrxPinNextSerial (&wrapCounter) == 1ull,
         "pin serial increments monotonically from 1 and skips 0 across 64-bit wraparound");

  HrxPinKickStateInit (&ks);
  Check (ks.RunningSerial == 0ull && ks.ActiveSerial == 0ull &&
         HrxPinKickAcquire (&ks, &active) == 0u && active == 0ull,
         "idle kick state refuses acquire when no pin is registered");

  // Pin 1 进入 ACQUIRE 登记；唤醒线程取走占用；STOP 在持 Processing Mutex 期间只解除登记、不阻塞。
  HrxPinKickRegister (&ks, s1);
  Check (HrxPinKickAcquire (&ks, &active) == 1u && active == s1 &&
         HrxPinKickIsActiveFor (&ks, s1) == 1u &&
         HrxPinKickAcquire (&ks, &active) == 0u,
         "registered pin 1 acquired once by kick thread; re-entrant acquire refused while active");

  HrxPinKickUnregister (&ks, s1);
  Check (ks.RunningSerial == 0ull && HrxPinKickIsActiveFor (&ks, s1) == 1u,
         "STOP unregisters RunningSerial immediately without blocking while kick thread is active");

  // Pin 1 进入 Close（仅持 Filter Control Mutex），而 Pin 2 同时请求登记时：Pin 1 的排空精确跟踪 s1，
  // 唤醒线程在 12 ms 返回释放 s1 后，Close 的 HrxPollStep 立即判定 DONE。
  HrxPinKickRegister (&ks, s2);
  for (elapsed = 0u, steps = 0u;; elapsed += 1u, steps++) {
    uint32_t busy, poll;

    if (elapsed == 12u) {
      Check (HrxPinKickRelease (&ks, s1) == 1u, "kick thread releases pin 1 serial at 12 ms");
    }
    busy = HrxPinKickIsActiveFor (&ks, s1);
    poll = HrxPollStep ((busy == 0u) ? 1u : 0u, 1000u + elapsed, 1000u, HRX_PIN_KICK_DRAIN_WAIT_MS);
    if (poll != HRX_POLL_AGAIN) {
      Check (poll == HRX_POLL_DONE && elapsed == 12u && ks.RunningSerial == s2,
             "Close drains pin 1 in 12 ms via HrxPollStep without disturbing pin 2 registration");
      break;
    }
  }

  // 唤醒线程随后可以继续取走 Pin 2；若内核调用卡住不归还，Close 与设备停止都在 2000 ms 有界超时。
  Check (HrxPinKickAcquire (&ks, &active) == 1u && active == s2,
         "kick thread acquires pin 2 after pin 1 drain completes");
  Check (PollRun (500u, 1u, HRX_PIN_KICK_DRAIN_WAIT_MS, 0xFFFFFFFFu, &elapsed) == HRX_POLL_TIMEOUT &&
         elapsed == HRX_PIN_KICK_DRAIN_WAIT_MS && HRX_PIN_KICK_WAIT_MS == 2000u,
         "stuck kick dispatch times out cleanly at 2000 ms in both pin Close and device Stop");
  Check (HrxPinKickRelease (&ks, s2) == 1u && HrxPinKickIsActiveFor (&ks, s2) == 0u,
         "releasing pin 2 clears ActiveSerial back to idle");
}


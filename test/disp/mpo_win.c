// mpo_win.c：hosttest_mpo 的用例之一，覆盖叠加窗口——写表与启用、路径映射、YUV 平面的格式/矩阵/写表/核对/
//   翻页、滤波与拉伸质量（DSP-MPO-FLIP win，DSP-MPO-POOL enable，DSP-MPO-CHECK path map，DSP-MPO-YUV 五节，
//   DSP-MPO-FILT 三节）。
// 各节的说明见 test/hosttest_mpo.c 开头。本文件单独编译，同 test/hosttest_mpo.c、其余 test/disp/mpo_*.c 与
//   driver\dispout_mpo_calc.c、driver\dispout_calc.c 链接成 hosttest_mpo.exe（test/run-disp.ps1 第 4 节）；节的先后由
//   hosttest_mpo.c 的 main 决定。跨文件共用的板上读数宏、影子寄存器夹具与各节入口在 hosttest_mpo.h 声明；只在本文件
//   用到的辅助保持 static。
// 文档：DSP-MPO
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_mpo.h"

// =====================================================================================================================
// DSP-MPO-FLIP win：叠加窗口的写表
// =====================================================================================================================
// 输入按开发板实际收到的值：几何取第二个口 1920×1080 的桌面（行距 7680），地址取第 3 版翻页那一次的段 2、
// 0xdf409000，读通道号取 ESMART1 的 CTRL1 读数
// 0x000010C0（YRGB 0x0C、UV 0x01），
// 1:1 的 SCL_CTRL 取板上 EDK2 写的 0x44。
// 一组窗口一个 1:1 的基准，其余各组只改一个字段：2 倍放大、4 倍缩小、奇宽降采样、左上负坐标、右下越界。
void
WinBase (RKG_DISP_MPO_WIN_IN *In)
{
  memset(In, 0, sizeof(*In));
  In->Window = RKG_DISP_WIN_ESMART1;              // 第二个口的叠加窗口（0x1A00）
  In->Format = RKG_DISP_FMT_A8R8G8B8;             // 板上那一次翻页的格式 21
  In->YrgbId = 0x0Cu;                             // ESMART1 的板上读数
  In->UvId = 0x01u;
  In->Pitch = 7680u;                              // 1920 × 4 字节
  In->ScreenW = 1920u;
  In->ScreenH = 1080u;
  In->SrcRight = 1920;
  In->SrcBottom = 1080;
  In->DstRight = 1920;
  In->DstBottom = 1080;
  In->Pa = 0xdf409000ull;                         // 段 2 的地址（分配首地址）
  In->BufW = 1920u;                               // 分配宽高：板上那一次翻页的分配就是整幅
  In->BufH = 1080u;
  In->Bus = 1u;                                   // ESMART1 在总线 1（读通道号表）
}

void
TestMpoWin (void)
{
  RKG_DISP_MPO_WIN_IN    In;
  RKG_DISP_MPO_WIN_PLAN  Plan;
  RKG_DISP_WIN_WRITE     Mix[4];
  RKG_DISP_WIN_WRITE     Close[2];
  uint32_t               Bad;
  uint32_t               First;
  uint32_t               R;

  Section("DSP-MPO-FLIP win");

  // ---- 1:1：11 笔的偏移、掩码与值逐笔核对 ----
  WinBase(&In);
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.Writes == RKG_DISP_MPO_WIN_WRITES,
        "1:1 esmart1 1920x1080: ok, %u writes", Plan.Writes);
  Check(Plan.W[0].Off == 0x1A34u && Plan.W[1].Off == 0x1A30u && Plan.W[2].Off == 0x1A04u &&
            Plan.W[3].Off == 0x1A10u && Plan.W[4].Off == 0x1A1Cu && Plan.W[5].Off == 0x1A14u &&
            Plan.W[6].Off == 0x1A20u && Plan.W[7].Off == 0x1A24u && Plan.W[8].Off == 0x1A28u &&
            Plan.W[9].Off == 0x1A10u && Plan.W[10].Off == 0x1A00u && Plan.W[11].Off == 0x1A08u,
        "write order: scl_factor, scl_ctrl, ctrl1, fmt, vir, mst, act, dsp_info, dsp_st, win_en, ctrl0, axi_ctrl");
  // 总线号每帧写：AXI_CTRL bit1（主线的 VOP2_WIN_AXI_BUS_ID），ESMART1 在总线 1
  Check(Plan.W[11].Mask == 0x00000002u && Plan.W[11].Val == 0x00000002u,
        "axi_ctrl write mask 0x%08X value 0x%08X: bus 1 in bit1", Plan.W[11].Mask, Plan.W[11].Val);
  Check(Plan.W[0].Mask == 0xFFFFFFFFu && Plan.W[0].Val == 0u && Plan.SclFactor == 0u && Plan.W[1].Val == 0x44u &&
            Plan.W[1].Mask == 0x000FFFFFu && Plan.SclCtrl == 0x44u,
        "1:1 scale: SCL_FACTOR 0x%08X (whole word), SCL_CTRL 0x%02X (mode none, bilinear filter; the mask covers the "
        "chroma pair and both bicubic coefficient pairs)", Plan.W[0].Val, Plan.W[1].Val);
  // 读通道号与 YMIRROR 并成一笔：0x01 << 12 | 0x0C << 4 = 0x10C0，与 ESMART1 的板上读数一致
  Check(Plan.W[2].Mask == 0x8001F1F0u && Plan.W[2].Val == 0x000010C0u,
        "ctrl1 write 0x%08X (mask 0x%08X): ymirror 0, yrgb 0x%02X, uv 0x%02X, the board reads 0x000010C0",
        Plan.W[2].Val, Plan.W[2].Mask, In.YrgbId, In.UvId);
  Check(Plan.W[3].Mask == 0x00014F3Eu && Plan.W[3].Val == 0u && Plan.FormatCode == 0u,
        "region0_ctrl format write: mask 0x%04X (format, rb swap bit14 and the three yuv-only bits), value 0x%08X "
        "(argb8888, no swap, uv swap and both chroma interlace bits 0)", Plan.W[3].Mask, Plan.W[3].Val);
  Check(Plan.W[4].Val == 0x780u && Plan.W[4].Mask == 0xFFFFFFFFu, "vir 0x%X = 7680 pitch / 4", Plan.W[4].Val);
  Check(Plan.W[5].Val == 0xdf409000u && Plan.Mst == 0xdf409000u, "yrgb_mst 0x%08X (no clipping)", Plan.W[5].Val);
  Check(Plan.W[6].Val == 0x0437077Fu && Plan.W[7].Val == 0x0437077Fu && Plan.ActInfo == 0x0437077Fu,
        "act_info and dsp_info 0x%08X = (1080-1) << 16 | (1920-1), the board value", Plan.W[6].Val);
  Check(Plan.W[8].Val == 0u && Plan.DspSt == 0u, "dsp_st 0 (window at the top left corner)");
  Check(Plan.W[9].Mask == RKG_DISP_LAYER_WIN_EN && Plan.W[9].Val == RKG_DISP_LAYER_WIN_EN,
        "region0_ctrl win_en written last, mask 0x%08X value 0x%08X", Plan.W[9].Mask, Plan.W[9].Val);
  Check(Plan.W[10].Mask == 0x0000000Fu && Plan.W[10].Val == 0x00000004u,
        "ctrl0 write mask 0x%08X value 0x%08X: rgb output, y2r and r2y 0, csc bt709l", Plan.W[10].Mask,
        Plan.W[10].Val);
  WinBase(&In);

  // ---- 2 倍放大：源 100×100、目标 200×200，位置 (100, 50) ----
  WinBase(&In);
  In.SrcRight = 100;
  In.SrcBottom = 100;
  In.DstLeft = 100;
  In.DstTop = 50;
  In.DstRight = 300;
  In.DstBottom = 250;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  // 因子照 vop2_scale_factor——放大 ((99) << 16) / 199 = 0x7F5B，校验一步即停
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SclFactor == 0x7F5B7F5Bu && Plan.SclCtrl == 0x55u,
        "2x stretch: scl_factor 0x%08X (0x7F5B per axis = ((100-1) << 16) / (200-1)), scl_ctrl 0x%02X (up, bilinear)",
        Plan.SclFactor, Plan.SclCtrl);
  Check(Plan.ActInfo == 0x00630063u && Plan.DspInfo == 0x00C700C7u && Plan.DspSt == 0x00320064u,
        "2x stretch: act 0x%08X (100x100), dsp 0x%08X (200x200), dsp_st 0x%08X (100, 50)", Plan.ActInfo,
        Plan.DspInfo, Plan.DspSt);

  // ---- 4 倍缩小：源 400×300、目标 100×100（源宽是偶数才许缩） ----
  WinBase(&In);
  In.SrcRight = 400;
  In.SrcBottom = 300;
  In.DstRight = 100;
  In.DstBottom = 100;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  // 双线性缩小 ((源 − 1) << 12) / (目标 − 1) 再校准——x ((399) << 12) / 99 = 0x407C、
  // y ((299) << 12) / 99 = 0x3052，各自校验一步即停
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SclFactor == 0x3052407Cu && Plan.SclCtrl == 0x66u,
        "4x shrink: scl_factor 0x%08X (x 0x407C = ((400-1) << 12) / (100-1), y 0x3052 = ((300-1) << 12) / (100-1)), "
        "scl_ctrl 0x%02X (down, bilinear)",
        Plan.SclFactor, Plan.SclCtrl);
  Check(Plan.ActInfo == 0x012B018Fu && Plan.DspInfo == 0x00630063u,
        "4x shrink: act 0x%08X (400x300) stays the source, dsp 0x%08X (100x100)", Plan.ActInfo, Plan.DspInfo);

  // ---- 奇宽降采样：源宽 401、目标 100，拒，一笔不写 ----
  WinBase(&In);
  In.SrcRight = 401;
  In.SrcBottom = 300;
  In.DstRight = 100;
  In.DstBottom = 100;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_REJ_ODD && Plan.Writes == 0u,
        "odd source width 401 in a 4x shrink: rejected (%s), no write", RkgDispCalcMpoWinName(R));

  // ---- 左上负坐标：目标 (−100, −50) 起、800×800，源按同一比例前移 ----
  WinBase(&In);
  In.Pitch = 3200u;                               // 800 × 4 字节
  In.SrcRight = 800;
  In.SrcBottom = 800;
  In.DstLeft = -100;
  In.DstTop = -50;
  In.DstRight = 700;
  In.DstBottom = 750;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.DstX == 0u && Plan.DstY == 0u && Plan.DstW == 700u && Plan.DstH == 750u,
        "dst rect from (-100, -50): clipped to (%u, %u) %ux%u", Plan.DstX, Plan.DstY, Plan.DstW, Plan.DstH);
  Check(Plan.SrcX == 100u && Plan.SrcY == 50u && Plan.SrcW == 700u && Plan.SrcH == 750u,
        "src rect moved by the clipped pixels: (%u, %u) %ux%u", Plan.SrcX, Plan.SrcY, Plan.SrcW, Plan.SrcH);
  Check(Plan.Mst == 0xdf409000u + 50u * 3200u + 100u * 4u && Plan.W[5].Val == Plan.Mst,
        "scan address moved to 0x%08X (+ 50 rows x 3200 + 100 pixels x 4)", Plan.Mst);
  Check(Plan.DspSt == 0u && Plan.ActInfo == 0x02ED02BBu,
        "dsp_st 0x%08X (no negative coordinate in the register), act_info 0x%08X (700x750)", Plan.DspSt, Plan.ActInfo);

  // ---- 右下越界：目标 (1800, 1000) 起、200×200，裁到 1920×1080 里 ----
  WinBase(&In);
  In.Pitch = 800u;                                // 200 × 4 字节
  In.SrcRight = 200;
  In.SrcBottom = 200;
  In.DstLeft = 1800;
  In.DstTop = 1000;
  In.DstRight = 2000;
  In.DstBottom = 1200;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.DstX == 1800u && Plan.DstY == 1000u && Plan.DstW == 120u && Plan.DstH == 80u,
        "dst rect past the bottom right corner: clipped to (%u, %u) %ux%u", Plan.DstX, Plan.DstY, Plan.DstW,
        Plan.DstH);
  Check(Plan.SrcX == 0u && Plan.SrcY == 0u && Plan.SrcW == 120u && Plan.SrcH == 80u && Plan.Mst == 0xdf409000u,
        "src rect shrunk to %ux%u at (%u, %u), address unchanged 0x%08X", Plan.SrcW, Plan.SrcH, Plan.SrcX, Plan.SrcY,
        Plan.Mst);
  Check(Plan.DspSt == 0x03E80708u && Plan.DspInfo == 0x004F0077u,
        "dsp_st 0x%08X (1800, 1000), dsp_info 0x%08X (120x80)", Plan.DspSt, Plan.DspInfo);
  // 整块在左边界之外：拒
  WinBase(&In);
  In.DstLeft = -1000;
  In.DstRight = -200;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_REJ_OUT && Plan.Writes == 0u, "dst rect entirely left of the mode: rejected (%s)",
        RkgDispCalcMpoWinName(R));

  // ---- 关窗口：两笔，清 WIN_EN 与 UV 交换，再清 Y2R（同一个窗口会在相邻两帧承载 RGB 与 YUV 平面） ----
  R = RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_ESMART1, Close, 2u);
  Check(R == 2u && Close[0].Off == 0x1A10u && Close[0].Mask == 0x00010001u && Close[0].Val == 0u &&
            Close[1].Off == 0x1A00u && Close[1].Mask == 0x00000001u && Close[1].Val == 0u,
        "close esmart1: %u write(s): region0_ctrl 0x%04X mask 0x%08X, ctrl0 0x%04X mask 0x%08X (y2r 0)",
        R, Close[0].Off, Close[0].Mask, Close[1].Off, Close[1].Mask);
  R = RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_ESMART3, Close, 2u);
  Check(R == 2u && Close[0].Off == 0x1E10u && Close[1].Off == 0x1E00u,
        "close esmart3: two writes at 0x%04X and 0x%04X", Close[0].Off, Close[1].Off);
  Check(RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_CLUSTER2, Close, 2u) == 0u,
        "close cluster2: not an esmart window, no write");
  Check(RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_ESMART1, NULL, 2u) == 0u &&
            RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_ESMART1, Close, 1u) == 0u,
        "close with a null buffer or room for one write only: no write (the two writes go together)");

  // ---- 混合器的两种写法各四个值 ----
  // 取值照 Linux vop2_parse_alpha：不透明是"源不用像素 Alpha、全局 Alpha 0xFF"那一组
  R = RkgDispCalcMpoMixerWrites(0x670u, 0u, Mix, 4u);
  Check(R == 4u && Mix[0].Off == 0x670u && Mix[1].Off == 0x674u && Mix[2].Off == 0x678u && Mix[3].Off == 0x67Cu &&
            Mix[0].Val == 0x00FF01A0u && Mix[1].Val == 0x00FF0060u && Mix[2].Val == 0x00000020u &&
            Mix[3].Val == 0x00000074u,
        "opaque mixer at 0x670: 0x%08X 0x%08X 0x%08X 0x%08X", Mix[0].Val, Mix[1].Val, Mix[2].Val, Mix[3].Val);
  R = RkgDispCalcMpoMixerWrites(0x6B0u, RKG_DISP_MPO_BLEND_ALPHA, Mix, 4u);
  Check(R == 4u && Mix[0].Val == 0x00FF0124u && Mix[1].Val == 0x00FF0060u && Mix[2].Val == 0x00000024u &&
            Mix[3].Val == 0x00000074u,
        "premultiplied mixer at 0x6B0: 0x%08X 0x%08X 0x%08X 0x%08X (the board values)", Mix[0].Val, Mix[1].Val,
        Mix[2].Val, Mix[3].Val);
  Check(Mix[0].Mask == 0xFFFFFFFFu, "mixer writes are whole words (mask 0x%08X)", Mix[0].Mask);
  Check(RkgDispCalcMpoMixerWrites(0u, 0u, Mix, 4u) == 0u,
        "mixer offset 0 (window at the port's lowest slot): nothing to write");
  Check(RkgDispCalcMpoMixerWrites(0x65Cu, 0u, Mix, 4u) == 0u && RkgDispCalcMpoMixerWrites(0x6C0u, 0u, Mix, 4u) == 0u,
        "mixer offset outside 0x650..0x6BC or not a group of 0x10: rejected");
  Check(RkgDispCalcMpoMixerWrites(0x670u, 3u, Mix, 4u) == 0u && RkgDispCalcMpoMixerWrites(0x670u, 0u, Mix, 3u) == 0u,
        "blend 3 or a buffer shorter than four writes: rejected");

  // ---- 格式与 RB 交换：21、22 同序，32 要换 R 与 B ----
  WinBase(&In);
  In.Format = RKG_DISP_FMT_X8R8G8B8;
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(Plan.RbSwap == 0u && Plan.W[3].Val == 0u && Plan.W[10].Val == 0x00000004u,
        "format 22 (X8R8G8B8): no rb swap, region0_ctrl 0x%08X, ctrl0 0x%08X", Plan.W[3].Val, Plan.W[10].Val);
  WinBase(&In);
  In.Format = RKG_DISP_MPO_FMT_A8B8G8R8;
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  // 主线的 Esmart 字段表：RB 交换在 REGION0_CTRL bit14，CTRL0 没有这一位
  Check(Plan.RbSwap == 1u && Plan.W[3].Val == 0x00004000u && Plan.W[3].Mask == 0x00014F3Eu &&
            Plan.W[10].Val == 0x00000004u && Plan.W[10].Mask == 0x0000000Fu,
        "format 32 (A8B8G8R8, memory R,G,B,A): rb swap in region0_ctrl 0x%08X, ctrl0 0x%08X untouched by the swap",
        Plan.W[3].Val, Plan.W[10].Val);
  In.Format = 23u;                                // D3DDDIFMT_R5G6B5
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_REJ_FORMAT && Plan.Writes == 0u, "format 23 (R5G6B5): rejected (%s)",
        RkgDispCalcMpoWinName(R));

  // ---- YMIRROR：垂直翻转写 CTRL1 的 bit31 ----
  WinBase(&In);
  In.FlipVertical = 1u;
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(Plan.W[2].Val == 0x800010C0u, "vertical flip: ctrl1 0x%08X (ymirror + the ids)", Plan.W[2].Val);
  // 主线 vop2_plane_atomic_update：翻转时首行是要扫区域的最后一行。整幅 1080 行、不裁剪时首行是第 1079 行
  Check(Plan.Mst == 0xdf409000u + 1079u * 7680u && Plan.SrcY == 0u && Plan.SrcH == 1080u,
        "vertical flip, no clipping: mst 0x%08X = pa + 1079 rows (the last row first)", Plan.Mst);
  // 翻转 + 目标上边被裁 50 行：屏上被裁掉的是源的下边，要扫的区域是源的 [0, 150)，首行 149
  WinBase(&In);
  In.FlipVertical = 1u;
  In.SrcRight = 100;
  In.SrcBottom = 200;
  In.DstTop = -50;
  In.DstRight = 100;
  In.DstBottom = 150;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcY == 0u && Plan.SrcH == 150u && Plan.DstY == 0u &&
            Plan.Mst == 0xdf409000u + 149u * 7680u,
        "flip with the top 50 destination rows clipped: scans source rows %u..%u, mst 0x%08X (row 149)", Plan.SrcY,
        Plan.SrcY + Plan.SrcH - 1u, Plan.Mst);
  // 同一平面不翻转：被裁掉的是源的上边，首行 50
  In.FlipVertical = 0u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcY == 50u && Plan.Mst == 0xdf409000u + 50u * 7680u,
        "no flip with the top 50 destination rows clipped: first row %u, mst 0x%08X", Plan.SrcY, Plan.Mst);
  // 翻转 + 目标下边被裁（屏高 150）：屏上被裁掉的是源的上边，要扫 [50, 200)，首行 199
  WinBase(&In);
  In.FlipVertical = 1u;
  In.SrcRight = 100;
  In.SrcBottom = 200;
  In.DstRight = 100;
  In.DstBottom = 200;
  In.ScreenH = 150u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcY == 50u && Plan.SrcH == 150u &&
            Plan.Mst == 0xdf409000u + 199u * 7680u,
        "flip with the bottom 50 destination rows clipped: scans source rows %u..%u, mst 0x%08X (row 199)", Plan.SrcY,
        Plan.SrcY + Plan.SrcH - 1u, Plan.Mst);

  // ---- 源矩形起点不是 0：地址从分配首地址按源矩形左上算 ----
  WinBase(&In);
  In.SrcLeft = 100;
  In.SrcTop = 40;
  In.SrcRight = 300;
  In.SrcBottom = 240;
  In.DstRight = 200;
  In.DstBottom = 200;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcX == 100u && Plan.SrcY == 40u &&
            Plan.Mst == 0xdf409000u + 40u * 7680u + 100u * 4u && Plan.ActInfo == 0x00C700C7u,
        "source rect from (100, 40): mst 0x%08X = pa + 40 rows + 100 pixels, act_info 0x%08X (200x200)", Plan.Mst,
        Plan.ActInfo);
  // 同一源矩形左边裁 20 列（目标从 -20 起）：列 = 源左 100 + 20
  In.DstLeft = -20;
  In.DstRight = 180;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcX == 120u && Plan.Mst == 0xdf409000u + 40u * 7680u + 120u * 4u,
        "source rect from (100, 40) with 20 columns clipped: first column %u, mst 0x%08X", Plan.SrcX, Plan.Mst);
  // 源矩形越出分配：右边 1921 > 分配宽 1920，下边 1081 > 分配高 1080；分配宽高为 0 也拒
  WinBase(&In);
  In.SrcLeft = 1;
  In.SrcRight = 1921;
  In.Pitch = 7688u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_REJ_ALLOC && Plan.Writes == 0u, "source right 1921 past the 1920 allocation: %s",
        RkgDispCalcMpoWinName(R));
  (void)RkgDispCalcMpoWinRejectField(&In, R, &Bad, (int32_t *)&First);
  Check(Bad == RKG_DISP_MPO_WF_ALLOC && First == 1921u, "the reject field is %s, value %u",
        RkgDispCalcMpoWinFieldName(Bad), First);
  WinBase(&In);
  In.SrcTop = 1;
  In.SrcBottom = 1081;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_ALLOC,
        "source bottom 1081 past the 1080 allocation: rejected");
  WinBase(&In);
  In.BufW = 0u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_ALLOC, "allocation width 0: rejected");
  // 行距要装得下从分配左边到源矩形右边：源 (1000, 0)～(1920, 1080) 时行距 920 × 4 不够
  WinBase(&In);
  In.SrcLeft = 1000;
  In.Pitch = 3680u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PITCH,
        "pitch 3680 covers the source width 920 but not the row up to column 1920: rejected");

  // ---- 线路编码：输出 YCbCr 时 CTRL0 置 R2Y 与 CSC，与写表同一笔 ----
  WinBase(&In);
  In.Encoding = 2u;                               // RKG_DISP_WIRE_YUV444
  In.Csc = 1u;                                    // RKG_DISP_CSC_BT709L
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(Plan.W[10].Mask == 0x0000000Fu && Plan.W[10].Val == 0x00000006u,
        "yuv444 output, bt709l: ctrl0 0x%08X (r2y bit1 + csc 1 in [3:2])", Plan.W[10].Val);
  In.Csc = 3u;                                    // RKG_DISP_CSC_BT2020（输出色彩空间 G2084_P2020）
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(Plan.W[10].Val == 0x0000000Eu, "yuv444 output, bt2020: ctrl0 0x%08X", Plan.W[10].Val);
  In.Encoding = 0u;
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(Plan.W[10].Val == 0x00000004u, "rgb output: ctrl0 0x%08X (r2y cleared, csc bt709l)", Plan.W[10].Val);

  // ---- 线性 Cluster：源矩形起点不是 0 照算地址；越出分配与转换位 ----
  {
    RKG_DISP_MPO_CL_IN   Cl;
    RKG_DISP_MPO_CL_PLAN ClPlan;

    memset(&Cl, 0, sizeof(Cl));
    Cl.Window = RKG_DISP_WIN_CLUSTER3;
    Cl.Format = RKG_DISP_FMT_A8R8G8B8;
    Cl.YrgbId = 6u;
    Cl.UvId = 7u;
    Cl.Pitch = 7680u;
    Cl.ScreenW = 1920u;
    Cl.ScreenH = 1080u;
    Cl.SrcLeft = 64;
    Cl.SrcTop = 32;
    Cl.SrcRight = 64 + 640;
    Cl.SrcBottom = 32 + 480;
    Cl.DstLeft = 100;
    Cl.DstTop = 100;
    Cl.DstRight = 740;
    Cl.DstBottom = 580;
    Cl.Pa = 0xe0000000ull;
    Cl.SysStatus0 = 0x00001002u;                  // 板上实值，Cluster 电源位全 0
    Cl.BufW = 1920u;
    Cl.BufH = 1080u;
    R = RkgDispCalcMpoClusterOpenWrites(&Cl, &ClPlan);
    Check(R == RKG_DISP_MPO_CL_OK && ClPlan.Mst == 0xe0000000u + 32u * 7680u + 64u * 4u &&
              ClPlan.W[3].Val == ClPlan.Mst && ClPlan.ActInfo == 0x01DF027Fu,
          "linear cluster3 source from (64, 32): ok, mst 0x%08X, act_info 0x%08X (640x480)", ClPlan.Mst,
          ClPlan.ActInfo);
    Check(ClPlan.W[0].Mask == 0x0000003Eu, "the desktop form (CscWrite 0) leaves r2y and csc alone: mask 0x%08X",
          ClPlan.W[0].Mask);
    Cl.CscWrite = 1u;
    Cl.Encoding = 2u;                             // RKG_DISP_WIRE_YUV444
    Cl.Csc = 1u;                                  // RKG_DISP_CSC_BT709L
    RkgDispCalcMpoClusterOpenWrites(&Cl, &ClPlan);
    Check(ClPlan.W[0].Mask == 0x00000E3Eu && ClPlan.W[0].Val == 0x00000600u,
          "yuv444 cluster overlay: win_ctrl0 first write 0x%08X (r2y bit9 + csc 1 in [11:10]), mask 0x%08X",
          ClPlan.W[0].Val, ClPlan.W[0].Mask);
    Cl.SrcRight = 1921;
    Cl.Pitch = 7684u;
    R = RkgDispCalcMpoClusterOpenWrites(&Cl, &ClPlan);
    Check(R == RKG_DISP_MPO_CL_REJ_LAYOUT && ClPlan.Writes == 0u,
          "linear cluster source right 1921 past the 1920 allocation: rejected (%s)", RkgDispCalcMpoClName(R));
  }

  // ---- 拒绝：窗口、矩形、行距、地址、读通道号、倍率、4×4 下限 ----
  WinBase(&In);
  In.Window = RKG_DISP_WIN_CLUSTER2;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_WINDOW && Plan.Writes == 0u,
        "cluster2 is not an esmart window: rejected");
  WinBase(&In);
  In.SrcLeft = -1;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_RECT, "negative source left: rejected");
  WinBase(&In);
  In.SrcTop = -1;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_RECT, "negative source top: rejected");
  WinBase(&In);
  In.SrcRight = 0;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_RECT, "empty source rect: rejected");
  WinBase(&In);
  In.ScreenW = 0u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_RECT, "empty mode: rejected");
  WinBase(&In);
  In.SrcRight = 4097;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_RECT,
        "source wider than 4096: rejected");
  WinBase(&In);
  In.Pitch = 0u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PITCH, "pitch 0: rejected");
  WinBase(&In);
  In.Pitch = 7678u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PITCH,
        "pitch not a multiple of 4: rejected");
  WinBase(&In);
  In.Pitch = 4096u;                               // 装不下 1920 像素一行
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PITCH,
        "pitch shorter than one 1920 pixel row: rejected");
  WinBase(&In);
  In.Pa = 0u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PA, "address 0: rejected");
  WinBase(&In);
  In.Pa = 0xdf409800ull;                          // 没页对齐
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PA, "address not page aligned: rejected");
  WinBase(&In);
  In.Pa = 0xFFFFFF000ull;                         // 最后一行越过 4 GiB
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PA,
        "the window runs past 4 GiB: rejected");
  WinBase(&In);
  In.YrgbId = 0u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_IDS, "read channel id 0: rejected");
  WinBase(&In);
  In.UvId = 0x0Fu;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_IDS, "read channel id 0x0F: rejected");
  WinBase(&In);
  In.UvId = In.YrgbId;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_IDS,
        "the two read channel ids equal: rejected");
  WinBase(&In);
  In.SrcRight = 100;
  In.SrcBottom = 100;
  In.Pitch = 400u;
  In.DstLeft = 1918;                              // 只剩 2 列在屏内
  In.DstRight = 2018;
  In.DstBottom = 100;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_MIN && Plan.Writes == 0u,
        "only 2 of 100 columns inside the mode: rejected as smaller than 4x4 (%s)",
        RkgDispCalcMpoWinName(RKG_DISP_MPO_WIN_REJ_MIN));
  WinBase(&In);
  In.SrcRight = 100;
  In.SrcBottom = 100;
  In.DstRight = 1200;                             // 12 倍：超出 8 倍上限
  In.DstBottom = 100;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_SCALE,
        "a 12x stretch: rejected (%s)", RkgDispCalcMpoWinName(RKG_DISP_MPO_WIN_REJ_SCALE));

  // ---- 空指针与原因码的英文名 ----
  Check(RkgDispCalcMpoWindowWrites(NULL, &Plan) == RKG_DISP_MPO_WIN_REJ_PARAM, "null input: rejected");
  WinBase(&In);
  Check(RkgDispCalcMpoWindowWrites(&In, NULL) == RKG_DISP_MPO_WIN_REJ_PARAM, "null output: rejected");
  Check(strcmp(RkgDispCalcMpoWinName(RKG_DISP_MPO_WIN_OK), "ok") == 0 &&
            strcmp(RkgDispCalcMpoWinName(RKG_DISP_MPO_WIN_REJ_ODD), "the source width is odd in a downscale") == 0 &&
            strcmp(RkgDispCalcMpoWinName(0xFFu), "unknown") == 0,
        "reason names for the log: ok / odd width / unknown");

  // ---- 窗口编号的英文名（关叠加窗口那一行日志用） ----
  // 开发板实测：关窗日志的窗口是编号 7（ctrl @0x1600，即 CLUSTER3）。7 同时是结果码 REJ_PITCH，取名用成结果码那个函数
  // 会打出 "overlay the pitch is 0, ... closed"；本条用这个实测值把两个函数区分开。
  Check(strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_CLUSTER0), "CLUSTER0") == 0 && RKG_DISP_WIN_CLUSTER0 == 0u &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_CLUSTER3), "CLUSTER3") == 0 && RKG_DISP_WIN_CLUSTER3 == 7u &&
            strcmp(RkgDispCalcMpoWinLabel(7u), RkgDispCalcMpoWinName(7u)) != 0,
        "window 7 (board: overlay closed at ctrl @0x1600) is named %s, not the reason code text \"%s\"",
        RkgDispCalcMpoWinLabel(7u), RkgDispCalcMpoWinName(7u));
  Check(strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_CLUSTER1), "CLUSTER1") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_CLUSTER2), "CLUSTER2") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_ESMART0), "ESMART0") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_ESMART1), "ESMART1") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_ESMART2), "ESMART2") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_ESMART3), "ESMART3") == 0,
        "pool windows: CLUSTER0..3 and ESMART0..3 named by their window number (window 0 is CLUSTER0)");
  Check(strcmp(RkgDispCalcMpoWinLabel(0u), "CLUSTER0") == 0 && strcmp(RkgDispCalcMpoWinLabel(4u), "none") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(5u), "none") == 0 && strcmp(RkgDispCalcMpoWinLabel(0xFFFFFFFFu), "none") == 0,
        "4, 5 (no window on RK3588) and 0xFFFFFFFF: \"none\" (window 0 is CLUSTER0, not \"no window\")");
}

// 启用时的三道核对与三笔读改写都在驱动里（RkgDispCalcMpoPoolOpen、RkgDispCalcMpoEnableIds），这里调它们。
// 理由：测试自己再写一份算式，测的是测试的式子，驱动真正写下去的值没人核对。
void
TestMpoEnable (void)
{
  RKG_DISP_MPO_POOL_IN    In;
  RKG_DISP_MPO_POOL       Pool;
  RKG_DISP_MPO_ENABLE_IN  En;
  RKG_DISP_MPO_ENABLE_OUT Out;
  RKG_DISP_MPO_OPEN_IN    Open;
  RKG_DISP_WIN_WRITE      W[4];
  uint32_t                N;
  uint32_t                State;
  uint32_t                Y = 0u;
  uint32_t                U = 0u;

  Section("DSP-MPO-POOL enable");
  memset(W, 0, sizeof(W));

  // ---- ESMART1（总线 0，读通道号 0x0C/0x01）：启用的三笔按窗口表算。上下次序为层 0 在最上，ESMART1 只当第二个
  // 口的光标窗口，不在任何一张池布局里；这里只核对纯函数对这一窗口的算法 ----
  memset(&In, 0, sizeof(In));
  In.LayerSel = MPO_LS_A;
  In.PortSel = MPO_PS_A;
  In.Port = RKG_DISP_PORT1;
  In.Mpo = 1u;
  memset(&Pool, 0, sizeof(Pool));
  Pool.Overlay.Win = RKG_DISP_WIN_ESMART1;
  (void)RkgDispCalcMpoWinIds(Pool.Overlay.Win, &Pool.Overlay.Bus, &Pool.Overlay.YrgbId, &Pool.Overlay.UvId);
  // 三笔的输入是开发板实测的三个整字：ESMART1 的 CTRL1 0x000010C0、AXI_CTRL 0x0、SMART_DLY_NUM 0x17171717。
  memset(&En, 0, sizeof(En));
  En.Win = Pool.Overlay.Win;
  En.Ctrl1 = 0x000010C0u;
  En.Axi = 0x00000000u;
  En.Dly = 0x17171717u;
  En.YrgbId = Pool.Overlay.YrgbId;
  En.UvId = Pool.Overlay.UvId;
  En.Bus = Pool.Overlay.Bus;
  N = RkgDispCalcMpoEnableIds(&En, &Out);
  Check(N == RKG_DISP_MPO_R_OK && Out.Byte == 1u,
        "port 1 overlay esmart1: the three writes are computed, the delay byte is %u", Out.Byte);
  Check(Out.New1 == 0x000010C0u && RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_ESMART1, Out.New1, &Y, &U) == 1u &&
            Y == 0x0Cu && U == 0x01u,
        "port 1 overlay esmart1: the board ctrl1 0x000010C0 already carries 0x%02X/0x%02X, so the enable writes the "
        "same value", Pool.Overlay.YrgbId, Pool.Overlay.UvId);
  Check(Out.NewAxi == 0x00000000u && Out.AxiWrite == 0u,
        "port 1 overlay: axi_ctrl stays 0x0 for bus %u (the board reads 0x0, no write)", Pool.Overlay.Bus);
  // 窗口延迟 ESMART1 落在 SMART_DLY_NUM 的 [15:8]：板上 0x17171717 已经是 23，那一笔不写；从 0 起写一次得 0x00001700。
  Check(Out.NewDly == 0x17171717u && Out.DlyWrite == 0u,
        "port 1 overlay: smart_dly 0x%08X already holds 23 in byte 1 (no write)", Out.NewDly);
  En.Dly = 0x00000000u;
  RkgDispCalcMpoEnableIds(&En, &Out);
  Check(Out.NewDly == 0x00001700u && Out.DlyWrite == 1u,
        "port 1 overlay: an empty smart_dly becomes 0x%08X, one byte written", Out.NewDly);

  // ---- DeskCluster bit1 = 1，叠加窗口换成 ESMART0；三笔全是"已是这个值" ----
  // 开发板 ESMART0 的 CTRL1 读回 0x0000B0A0（0x0A/0x0B）、AXI_CTRL 0x0、SMART_DLY_NUM 字节 0 = 0x17。
  In.DeskCluster = RKG_DISP_DESK_CL_VP1;
  In.LayerSel = MPO_LS_P1_CL1;
  RkgDispCalcMpoPool(&In, &Pool);
  Check(Pool.Desktop.Win == RKG_DISP_WIN_CLUSTER1 && Pool.Overlay.Win == RKG_DISP_WIN_ESMART0,
        "port 1 with DeskCluster bit1: desktop cluster1, overlay esmart0");
  En.Win = Pool.Overlay.Win;
  En.Ctrl1 = 0x0000B0A0u;
  En.Axi = 0x00000000u;
  En.Dly = 0x17171717u;
  En.YrgbId = Pool.Overlay.YrgbId;
  En.UvId = Pool.Overlay.UvId;
  En.Bus = Pool.Overlay.Bus;
  N = RkgDispCalcMpoEnableIds(&En, &Out);
  Check(N == RKG_DISP_MPO_R_OK && Out.Byte == 0u && Out.New1 == 0x0000B0A0u && Out.NewAxi == 0x00000000u &&
            Out.AxiWrite == 0u && Out.NewDly == 0x17171717u && Out.DlyWrite == 0u,
        "port 1 overlay esmart0: the board values already carry ids 0x0A/0x0B, bus 0 and delay 23 in byte 0; the "
        "enable writes the same ctrl1 and skips the other two (axi_write %u, dly_write %u)", Out.AxiWrite,
        Out.DlyWrite);
  In.DeskCluster = 0u;
  In.LayerSel = MPO_LS_A;

  // ---- ESMART3（总线 1，读通道号 0x0A/0x0B）：第一个口的光标窗口，同上只核对纯函数的算法 ----
  In.Port = RKG_DISP_PORT0;
  memset(&Pool, 0, sizeof(Pool));
  Pool.Overlay.Win = RKG_DISP_WIN_ESMART3;
  (void)RkgDispCalcMpoWinIds(Pool.Overlay.Win, &Pool.Overlay.Bus, &Pool.Overlay.YrgbId, &Pool.Overlay.UvId);
  En.Win = Pool.Overlay.Win;
  En.Ctrl1 = 0x0000D0C0u;
  En.Axi = 0x00000002u;
  En.Dly = 0x17171717u;
  En.YrgbId = Pool.Overlay.YrgbId;
  En.UvId = Pool.Overlay.UvId;
  En.Bus = Pool.Overlay.Bus;
  RkgDispCalcMpoEnableIds(&En, &Out);
  Check(Pool.Overlay.Win == RKG_DISP_WIN_ESMART3 && Out.New1 == 0x0000B0A0u &&
            RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_ESMART3, Out.New1, &Y, &U) == 1u && Y == 0x0Au && U == 0x0Bu,
        "port 0 overlay esmart3: the board ctrl1 0x0000D0C0 becomes 0x%08X (0x%02X/0x%02X), the same value the cursor "
        "bind wrote on the board", Out.New1, Pool.Overlay.YrgbId, Pool.Overlay.UvId);
  Check(Out.NewAxi == 0x00000002u && Out.AxiWrite == 0u && Out.Byte == 3u,
        "port 0 overlay: axi_ctrl stays 0x2 for bus %u (the board reads 0x2, esmart2 does too), the delay byte is %u",
        Pool.Overlay.Bus, Out.Byte);
  En.Dly = 0x00000000u;
  RkgDispCalcMpoEnableIds(&En, &Out);
  Check(Out.NewDly == 0x17000000u && Out.DlyWrite == 1u,
        "port 0 overlay: an empty smart_dly becomes 0x%08X, one byte written", Out.NewDly);
  // 不是 Esmart 窗口的号码没有这一字节：一笔不写。池只给 Esmart，这条只核对纯函数的拒绝。
  En.Win = RKG_DISP_WIN_CLUSTER0;
  Check(RkgDispCalcMpoEnableIds(&En, &Out) == RKG_DISP_MPO_R_PARAM && Out.New1 == 0u && Out.DlyWrite == 0u,
        "a cluster window has no byte in smart_dly_num: rejected");
  Check(RkgDispCalcMpoEnableIds(NULL, NULL) == RKG_DISP_MPO_R_PARAM, "null input and output: rejected");

  // ---- 图层池启用的一次性写：只出窗口延迟一笔（读通道号与总线号归每帧写表） ----
  {
    RKG_DISP_MPO_POOL_INIT Init;

    // 板上 SMART_DLY_NUM 是 0x17171717，四个字节都已是 23：0 笔
    Check(RkgDispCalcMpoPoolInit(RKG_DISP_WIN_ESMART1, 0x17171717u, &Init) == RKG_DISP_MPO_R_OK && Init.Writes == 0u &&
              Init.Byte == 1u,
          "pool init esmart1 on the board smart_dly 0x17171717: %u write(s), byte %u", Init.Writes, Init.Byte);
    Check(RkgDispCalcMpoPoolInit(RKG_DISP_WIN_ESMART3, 0x00171717u, &Init) == RKG_DISP_MPO_R_OK && Init.Writes == 1u &&
              Init.W[0].Off == 0x6F8u && Init.W[0].Mask == 0xFFFFFFFFu && Init.W[0].Val == 0x17171717u,
          "pool init esmart3 with byte 3 at 0: one write 0x%08X at 0x%03X (the only write at enable)", Init.W[0].Val,
          Init.W[0].Off);
    Check(RkgDispCalcMpoPoolInit(RKG_DISP_WIN_CLUSTER3, 0u, &Init) == RKG_DISP_MPO_R_OK && Init.Writes == 0u,
          "pool init cluster3: nothing to write (the window delay keeps the boot value)");
    Check(RkgDispCalcMpoPoolInit(RKG_DISP_WIN_CLUSTER0, 0u, &Init) == RKG_DISP_MPO_R_OK && Init.Writes == 0u &&
              RkgDispCalcMpoPoolInit(0xFFFFFFFFu, 0u, &Init) == RKG_DISP_MPO_R_PARAM &&
              RkgDispCalcMpoPoolInit(RKG_DISP_WIN_ESMART1, 0u, NULL) == RKG_DISP_MPO_R_PARAM,
          "pool init cluster0 (a cluster block: the second port's second overlay when cluster0 belongs to it, and a cluster "
          "window has no window delay to write): no one-time write; an unknown window and a "
          "null output: rejected");
  }

  // ---- 启用前的三条只读核对：板上读数各一遍（两口），电源域关、窗口已开、号相同各一遍 ----
  // 开发板 SYS_PD_CTRL = 0、SYS_STATUS0 = 0x00001002（bit15 为 0，Esmart 电源域开着）；两个口的读通道号见同一份读数的窗口表。
  memset(&Open, 0, sizeof(Open));
  Open.SysPdCtrl = 0x00000000u;
  Open.SysStatus0 = 0x00001002u;
  // 第二个口：桌面 ESMART0 在总线 0、0x0A/0x0B；叠加 ESMART1 在总线 0、0x0C/0x01
  Open.DeskBus = 0u;
  Open.DeskYrgbId = 0x0Au;
  Open.DeskUvId = 0x0Bu;
  Open.OverBus = 0u;
  Open.OverYrgbId = 0x0Cu;
  Open.OverUvId = 0x01u;
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_OK,
        "port 1 on the board readings: the pool may enable (win_en 0, power on, ids 0x%02X/0x%02X vs 0x%02X/0x%02X)",
        Open.OverYrgbId, Open.OverUvId, Open.DeskYrgbId, Open.DeskUvId);
  // 第一个口：桌面 ESMART2 在总线 1、0x0C/0x0D；叠加 ESMART3 在总线 1、0x0A/0x0B
  Open.DeskBus = 1u;
  Open.DeskYrgbId = 0x0Cu;
  Open.DeskUvId = 0x0Du;
  Open.OverBus = 1u;
  Open.OverYrgbId = 0x0Au;
  Open.OverUvId = 0x0Bu;
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_OK,
        "port 0 on the board readings: the pool may enable (win_en 0, power on, ids 0x%02X/0x%02X vs 0x%02X/0x%02X)",
        Open.OverYrgbId, Open.OverUvId, Open.DeskYrgbId, Open.DeskUvId);
  Open.WinEn = RKG_DISP_LAYER_WIN_EN;
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_WIN_EN,
        "the overlay window is already on (win_en %u): not enabled", Open.WinEn);
  Open.WinEn = 0u;
  Open.SysPdCtrl = 0x00000080u;                   // bit7 = 1，PD_ESMART 关电
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_PD,
        "sys_pd_ctrl 0x%08X bit7 is 1: the esmart power domain is off, not enabled", Open.SysPdCtrl);
  Open.SysPdCtrl = 0x00000000u;
  Open.SysStatus0 = 0x00009002u;                  // bit15 = 1，状态寄存器报关电
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_PD,
        "sys_status0 0x%08X bit15 is 1: the esmart power domain is off, not enabled", Open.SysStatus0);
  Open.SysStatus0 = 0x00001002u;
  Open.OverYrgbId = 0x0Cu;                        // 与桌面窗口同号（同总线）
  Open.OverUvId = 0x0Du;
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_IDS,
        "read ids 0x%02X/0x%02X are the same as the desktop window on bus %u: not enabled", Open.OverYrgbId,
        Open.OverUvId, Open.OverBus);
  Open.OverYrgbId = 0x0Du;                        // 交叉相同也算重叠
  Open.OverUvId = 0x0Cu;
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_IDS,
        "the overlay yrgb 0x%02X equals the desktop uv: not enabled", Open.OverYrgbId);
  Open.OverBus = 0u;                              // 不同总线：同号也放行
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_OK,
        "the same ids on another bus (%u) are allowed", Open.OverBus);
  Check(RkgDispCalcMpoPoolOpen(NULL) == RKG_DISP_MPO_OPEN_PARAM, "null input: rejected");

  // 按读通道号掩码读改写 CTRL1 只动 [8:4]/[16:12]，其它位（YMIRROR）保持现值。
  Check(RkgDispCalcVop2Masked(0x0000B0A0u, RKG_DISP_MPO_READ_ID_MASK, 0x0000D0C0u) == 0x0000D0C0u &&
            RkgDispCalcVop2Masked(0x8000B0A0u, RKG_DISP_MPO_READ_ID_MASK, 0x0000D0C0u) == 0x8000D0C0u &&
            RkgDispCalcVop2Masked(0x0000B0A0u, RKG_DISP_MPO_READ_ID_MASK, 0x0000B0A0u) == 0x0000B0A0u,
        "the write back restores only ctrl1 [8:4]/[16:12] to 0x0000D0C0 and keeps ymirror");
  // 光标绑定核对同一总线上开着的窗口时读它们现在用着的号（RkgDispCalcMpoWinLiveIds）：Esmart 在 CTRL1 的 [8:4]/[16:12]，
  // Cluster 在 CTRL2 的 [3:0]/[8:5]。ESMART2 固件值 0xD0C0；
  // CLUSTER2 的 2/3 取读通道号表（读数时板上 CLUSTER2 关着，没有寄存器读数）[推断]。
  {
    uint32_t IdOff = 0xEEu;

    Check(RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_ESMART2, 0x0000D0C0u, &Y, &U) == 1u && Y == 0x0Cu && U == 0x0Du &&
              RkgDispCalcMpoWinIdOff(RKG_DISP_WIN_ESMART2, &IdOff) == 1u && IdOff == 0x04u,
          "esmart2 ids come from ctrl1 (+0x04) [8:4]/[16:12]: the board firmware value 0xd0c0 -> 0x0c/0x0d");
    Check(RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_CLUSTER2, 0x00000062u, &Y, &U) == 1u && Y == 2u && U == 3u &&
              RkgDispCalcMpoWinIdOff(RKG_DISP_WIN_CLUSTER2, &IdOff) == 1u && IdOff == RKG_DISP_MPO_CL_CTRL2_OFF,
          "cluster2 ids come from ctrl2 (+0x08) [3:0]/[8:5]: 0x62 -> 2/3 (the table)");
    Check(RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_CLUSTER2, 0x0000016Au, &Y, &U) == 1u && Y == 0x0Au && U == 0x0Bu,
          "ctrl2 fields are [3:0]/[8:5]: a synthetic 0x0a/0x0b pair reads back as such (the esmart layout would misread it)");
    Open.WinEn = 0u;
    Open.SysPdCtrl = 0u;
    Open.SysStatus0 = 0u;
    Open.OverBus = 1u;
    Open.OverYrgbId = 0x0Au;
    Open.OverUvId = 0x0Bu;
    Open.DeskBus = 1u;
    Open.DeskYrgbId = Y;
    Open.DeskUvId = U;
    Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_IDS,
          "esmart3 0x0a/0x0b against an open bus-1 window that reads with 0x0a/0x0b: rejected");
    (void)RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_CLUSTER2, 0x00000062u, &Y, &U);
    Open.DeskYrgbId = Y;
    Open.DeskUvId = U;
    Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_OK,
          "esmart3 0x0a/0x0b against the cluster2 desktop's 2/3: allowed");
    Y = 0xEEu;
    U = 0xEEu;
    Check(RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_CLUSTER0, 0x62u, &Y, &U) == 1u && Y == 2u && U == 3u &&
              RkgDispCalcMpoWinIdOff(RKG_DISP_WIN_CLUSTER0, &IdOff) == 1u && IdOff == RKG_DISP_MPO_CL_CTRL2_OFF,
          "cluster0 ids come from ctrl2 (+0x08) [3:0]/[8:5] too: the table's bus 0, 2/3 for the target 2 desktop");
    Y = 0xEEu;
    U = 0xEEu;
    Check(RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_ESMART2, 0xD0C0u, NULL, &U) == 0u && U == 0u &&
              RkgDispCalcMpoWinIdOff(0xFFFFFFFFu, &IdOff) == 0u && IdOff == 0u &&
              RkgDispCalcMpoWinIdOff(RKG_DISP_WIN_ESMART2, NULL) == 0u,
          "unknown window and NULL outputs: 0, outputs cleared");
  }
  // 撤回的两笔：关窗口清 WIN_EN 与 UV 交换，再清 Y2R，格式位保持现值（顺序与绑定相反）。
  N = RkgDispCalcMpoWinCloseWrites(Pool.Overlay.Win, W, 4u);
  Check(N == 2u && W[0].Off == 0x1E10u && W[0].Mask == 0x00010001u && W[0].Val == 0u && W[1].Off == 0x1E00u &&
            W[1].Mask == 0x00000001u,
        "port 0 overlay: closing esmart3 takes %u writes at 0x%04X (win_en 0 and uv swap 0, format bits kept) and 0x%04X "
        "(y2r 0)", N, W[0].Off, W[1].Off);
  N = RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_ESMART1, W, 4u);
  Check(N == 2u && W[0].Off == 0x1A10u && W[1].Off == 0x1A00u, "port 1 overlay: closing esmart1 takes %u writes at "
        "0x%04X and 0x%04X", N, W[0].Off, W[1].Off);

  // ---- 硬件光标开着不影响池（光标窗口在最上面一格，不在布局里）；状态 B 的布局没有可启用的窗口 ----
  // 池的结论按返回值判，State 也由纯函数一并填好：驱动启动日志与两平面拒绝的日志按 State 写结论。
  In.HwCursor = 1u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.State == State && Pool.Planes == 3u &&
            Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3 && Pool.Overlay2.Win == RKG_DISP_WIN_CLUSTER2,
        "port 0 with the hardware cursor: overlays cluster3 and cluster2 (state %u, planes %u): %s",
        State, Pool.Planes, RkgDispCalcMpoPoolName(Pool.Reason));
  In.HwCursor = 0u;
  In.LayerSel = 0x75643120u;
  In.PortSel = 0xE4E47531u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.State == State && Pool.Overlay.Win == 0u,
        "state B: port 0 has no overlay window to enable (state %u, planes %u, overlay %u): %s",
        State, Pool.Planes, Pool.Overlay.Win, RkgDispCalcMpoPoolName(Pool.Reason));

}

// =====================================================================================================================
// DSP-MPO-CHECK path map：叠加层的 ClipRect、路径缩放与复制模式回退
// =====================================================================================================================
static void
MpoTestRect (RKG_DISP_MPO_RECT *R, int32_t Left, int32_t Top, int32_t Right, int32_t Bottom)
{
  R->Left = Left;
  R->Top = Top;
  R->Right = Right;
  R->Bottom = Bottom;
}

void
TestMpoPathMap (void)
{
  RKG_DISP_MPO_PATH_IN  In;
  RKG_DISP_MPO_PATH_OUT Out;
  RKG_DISP_WIN_GEOM     Geom;
  RKG_DISP_MPO_RECT     Src;
  RKG_DISP_MPO_RECT     Dst;
  uint32_t              R;

  Section("DSP-MPO-CHECK path map");
  R = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 7680u,
                           3840u, 2160u, &Geom);
  Check(R == 1u && Geom.Plan.DstW == 3840u && Geom.Plan.DstH == 2160u,
        "path plan: desktop 1920x1080 to target 3840x2160");

  // 开发板实测：全屏视频 src/dst 0,0,1920,1080，目标 0 的有效区是 3840x2160。
  memset(&In, 0, sizeof(In));
  MpoTestRect(&In.Src, 0, 0, 1920, 1080);
  MpoTestRect(&In.Dst, 0, 0, 1920, 1080);
  In.ModeW = 1920u;
  In.ModeH = 1080u;
  In.Geom = &Geom;
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && Out.ScreenW == 3840u && Out.ScreenH == 2160u,
        "board fullscreen: path map accepted, target screen %ux%u", Out.ScreenW, Out.ScreenH);
  Check(Out.Src.Left == 0 && Out.Src.Top == 0 && Out.Src.Right == 1920 && Out.Src.Bottom == 1080 &&
            Out.Dst.Left == 0 && Out.Dst.Top == 0 && Out.Dst.Right == 3840 && Out.Dst.Bottom == 2160,
        "board fullscreen: dst 0,0,3840,2160 (got %d,%d,%d,%d)", Out.Dst.Left, Out.Dst.Top, Out.Dst.Right,
        Out.Dst.Bottom);
  Check(Out.FactorX == 0x7FF7u && Out.FactorY == 0x7FF0u && Out.ModeX == RKG_DISP_SCALE_MODE_UP &&
            Out.ModeY == RKG_DISP_SCALE_MODE_UP,
        "board fullscreen: scale 0x7FF7 0x7FF0 (got 0x%04X 0x%04X)", Out.FactorX, Out.FactorY);

  // 开发板实测：浏览器窗口 src 0,0,1535,1004，dst 93,0,1628,1004。
  MpoTestRect(&In.Src, 0, 0, 1535, 1004);
  MpoTestRect(&In.Dst, 93, 0, 1628, 1004);
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && Out.Dst.Left == 186 && Out.Dst.Top == 0 && Out.Dst.Right == 3256 &&
            Out.Dst.Bottom == 2008,
        "board browser window: dst 186,0,3256,2008 (got %d,%d,%d,%d)", Out.Dst.Left, Out.Dst.Top, Out.Dst.Right,
        Out.Dst.Bottom);
  Check(Out.Src.Left == 0 && Out.Src.Top == 0 && Out.Src.Right == 1535 && Out.Src.Bottom == 1004 &&
            Out.FactorX == 0x7FF5u && Out.FactorY == 0x7FEFu,
        "board browser window: source unchanged, scale 0x7FF5 0x7FEF (got 0x%04X 0x%04X)", Out.FactorX,
        Out.FactorY);

  // 源与目标相同，且没有附加裁剪：输出与输入相同，两个轴都不缩放。
  RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &Geom);
  MpoTestRect(&In.Src, 0, 0, 1920, 1080);
  MpoTestRect(&In.Dst, 0, 0, 1920, 1080);
  In.Geom = &Geom;
  Src = In.Src;
  Dst = In.Dst;
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && memcmp(&Out.Src, &Src, sizeof(Src)) == 0 &&
            memcmp(&Out.Dst, &Dst, sizeof(Dst)) == 0 && Out.FactorX == 0u && Out.FactorY == 0u &&
            Out.ModeX == RKG_DISP_SCALE_MODE_NONE && Out.ModeY == RKG_DISP_SCALE_MODE_NONE,
        "same source and target: input rectangles and 1:1 modes are unchanged");

  // 1 像素源按参考算式回因子 0，不在既有因子函数的减 1 校准里下溢；窗口写表仍按最小尺寸拒绝。
  MpoTestRect(&In.Src, 0, 0, 1, 1);
  MpoTestRect(&In.Dst, 0, 0, 2, 2);
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && Out.FactorX == 0u && Out.FactorY == 0u &&
            Out.ModeX == RKG_DISP_SCALE_MODE_UP && Out.ModeY == RKG_DISP_SCALE_MODE_UP,
        "one-pixel source: scale factors are zero instead of underflowing");

  // ClipRect 先在源模式里裁源与目标，再套本路径的 2 倍映射。
  MpoTestRect(&In.Src, 0, 0, 1920, 1080);
  MpoTestRect(&In.Dst, 0, 0, 1920, 1080);
  R = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 7680u,
                           3840u, 2160u, &Geom);
  In.Geom = &Geom;
  MpoTestRect(&In.Clip, 480, 270, 1440, 810);
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && Out.Src.Left == 480 && Out.Src.Top == 270 && Out.Src.Right == 1440 &&
            Out.Src.Bottom == 810 && Out.Dst.Left == 960 && Out.Dst.Top == 540 && Out.Dst.Right == 2880 &&
            Out.Dst.Bottom == 1620,
        "clip before path mapping: src 480,270,1440,810 -> dst 960,540,2880,1620");

  // 垂直翻转时，屏上上边的裁剪对应源的下边；非对称裁剪能区分两种方向。
  MpoTestRect(&In.Clip, 0, 100, 1920, 700);
  In.FlipVertical = 1u;
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && Out.Src.Top == 380 && Out.Src.Bottom == 980 && Out.Dst.Top == 200 &&
            Out.Dst.Bottom == 1400,
        "vertical flip clip: source uses the opposite rows (got src top/bottom %d/%d)", Out.Src.Top,
        Out.Src.Bottom);

  // 裁剪后为空：原因名 clip。
  In.FlipVertical = 0u;
  MpoTestRect(&In.Clip, 2000, 0, 2100, 100);
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_REJ_CLIP && strcmp(RkgDispCalcMpoPathName(R), "clip") == 0,
        "empty clip: rejected with reason clip");

  // 平面自身 5 倍，再经路径 2 倍，合计 10 倍：超过硬件 8 倍，原因名 scale。
  MpoTestRect(&In.Src, 0, 0, 100, 100);
  MpoTestRect(&In.Dst, 0, 0, 500, 500);
  memset(&In.Clip, 0, sizeof(In.Clip));
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_REJ_SCALE && Out.Value == 10000u &&
            strcmp(RkgDispCalcMpoPathName(R), "scale") == 0,
        "10x combined scale: rejected with reason scale and value %u", Out.Value);

  // 复制源（掩码 0x3、0x5、0x6、0x7）多于 1 个平面或含叠加层时拒绝，原因名 clone，单平面桌面层放行；
  // 单目标 HDMI（0x1、0x2）、空掩码（0x0）与越界单目标不因复制拒绝。开发板实测双 HDMI 复制拒绝行为 value 3 (0x00000003)、
  // targets 0 and 1。
  Check(RkgDispCalcMpoCloneReject(0x3u, 1u) == 1u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x3u), "targets 0 and 1") == 0,
        "clone 0x3 with overlay: rejected with reason clone and \"%s\"", RkgDispCalcMpoCloneTargetsName(0x3u));
  Check(RkgDispCalcMpoCloneReject(0x5u, 1u) == 1u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x5u), "targets 0 and 2") == 0,
        "clone 0x5 with overlay: rejected with reason clone and \"%s\"", RkgDispCalcMpoCloneTargetsName(0x5u));
  Check(RkgDispCalcMpoCloneReject(0x6u, 1u) == 1u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x6u), "targets 1 and 2") == 0,
        "clone 0x6 with overlay: rejected with reason clone and \"%s\"", RkgDispCalcMpoCloneTargetsName(0x6u));
  Check(RkgDispCalcMpoCloneReject(0x7u, 1u) == 1u && RkgDispCalcMpoCloneReject(0x7u, 2u) == 1u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x7u), "targets 0, 1 and 2") == 0,
        "clone 0x7 with overlay: rejected with reason clone and \"%s\"", RkgDispCalcMpoCloneTargetsName(0x7u));
  Check(RkgDispCalcMpoCloneReject(0x3u, 0u) == 0u && RkgDispCalcMpoCloneReject(0x5u, 0u) == 0u &&
            RkgDispCalcMpoCloneReject(0x6u, 0u) == 0u && RkgDispCalcMpoCloneReject(0x7u, 0u) == 0u,
        "clone 0x3/0x5/0x6/0x7 primary plane only: accepted");
  Check(RkgDispCalcMpoCloneReject(0x0u, 0u) == 0u && RkgDispCalcMpoCloneReject(0x0u, 1u) == 0u &&
            RkgDispCalcMpoCloneReject(0x1u, 1u) == 0u && RkgDispCalcMpoCloneReject(0x2u, 1u) == 0u &&
            RkgDispCalcMpoCloneReject(0x4u, 1u) == 0u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x0u), "none") == 0 &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x4u), "none") == 0,
        "masks 0x0/0x1/0x2/0x4: not rejected as clone");
  Check(RkgDispCalcMpoCloneReject(0x8u, 1u) == 0u && RkgDispCalcMpoCloneReject(0x9u, 1u) == 0u &&
            RkgDispCalcMpoCloneReject(0xAu, 1u) == 0u && RkgDispCalcMpoCloneReject(0xCu, 1u) == 0u &&
            RkgDispCalcMpoCloneReject(0xBu, 1u) == 1u && RkgDispCalcMpoCloneReject(0xDu, 1u) == 1u &&
            RkgDispCalcMpoCloneReject(0xEu, 1u) == 1u && RkgDispCalcMpoCloneReject(0xFFFFFFFFu, 1u) == 1u &&
            RkgDispCalcMpoCloneReject(0xFFFFFFFFu, 0u) == 0u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0xBu), "targets 0 and 1") == 0 &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0xFFFFFFFFu), "targets 0, 1 and 2") == 0,
        "out-of-range mask bits: masked to valid targets 0..2");

  // 源单独接目标 2（掩码 0x4，含源 2 及单屏/扩展下的源 0、源 1）：VP0 仅分配 CLUSTER0 作 1:1 桌面扫描，无叠加窗口。
  {
    RKG_DISP_MPO_SRC_PORT_IN SpIn;
    RKG_DISP_MPO_SRC_PORT    SpOut;
    RKG_DISP_MPO_PLANE_IN    DpP;
    RKG_DISP_MPO_CHECK3      DpOut;
    uint32_t                 s;

    // 源 0 单屏驱动目标 2（Feed 全未命中 HDMI 口、TargetMask = 0x4）与双屏扩展（源 0 -> 口 0，源 1 -> 目标 2）：
    // RkgDispCalcMpoSourcePort 对单接目标 2 的源返回 NOPORT，不误分配 HDMI 口的叠加池。
    memset(&SpIn, 0, sizeof(SpIn));
    SpIn.Source = 0u;
    SpIn.Feed[0] = RKG_DISP_FEED_NONE;
    SpIn.Feed[1] = RKG_DISP_FEED_NONE;
    SpIn.TargetMask = 0x4u;
    R = RkgDispCalcMpoSourcePort(&SpIn, &SpOut);
    Check(R == RKG_DISP_MPO_SRC_PORT_NOPORT && SpOut.Port == RKG_DISP_MPO_PORT_NONE && SpOut.FromFeed == 0u,
          "source 0 feeding target 2 only (mask 0x4): no hdmi port pool");
    SpIn.Source = 1u;
    SpIn.Feed[0] = 0u;
    SpIn.Feed[1] = RKG_DISP_FEED_NONE;
    SpIn.TargetMask = 0x4u;
    R = RkgDispCalcMpoSourcePort(&SpIn, &SpOut);
    Check(R == RKG_DISP_MPO_SRC_PORT_NOPORT && SpOut.Port == RKG_DISP_MPO_PORT_NONE,
          "extend hdmi0 + dp2 (source 1 mask 0x4): source 1 has no hdmi port pool");

    // RkgDispCalcMpoDpOnlySource：源 2 恒为 1；源 0、1 仅在有效掩码为 0x4 时为 1；越界源号为 0。
    Check(RkgDispCalcMpoDpOnlySource(2u, 0x4u) == 1u && RkgDispCalcMpoDpOnlySource(2u, 0x0u) == 1u &&
              RkgDispCalcMpoDpOnlySource(0u, 0x4u) == 1u && RkgDispCalcMpoDpOnlySource(1u, 0x4u) == 1u &&
              RkgDispCalcMpoDpOnlySource(0u, 0xCu) == 1u,
          "dp-only source: sources 0, 1 (mask 0x4) and source 2 recognized");
    Check(RkgDispCalcMpoDpOnlySource(0u, 0x0u) == 0u && RkgDispCalcMpoDpOnlySource(0u, 0x1u) == 0u &&
              RkgDispCalcMpoDpOnlySource(1u, 0x2u) == 0u && RkgDispCalcMpoDpOnlySource(0u, 0x3u) == 0u &&
              RkgDispCalcMpoDpOnlySource(0u, 0x5u) == 0u && RkgDispCalcMpoDpOnlySource(1u, 0x6u) == 0u &&
              RkgDispCalcMpoDpOnlySource(0u, 0x7u) == 0u && RkgDispCalcMpoDpOnlySource(0u, 0xDu) == 0u &&
              RkgDispCalcMpoDpOnlySource(3u, 0x4u) == 0u && RkgDispCalcMpoDpOnlySource(0xFFFFFFFFu, 0x4u) == 0u,
          "dp-only source: hdmi, clone, empty and out-of-range sources return 0");

    // RkgDispCalcMpoDpTargetReject：源 0、1、2 接 0x4 时单平面层 0 放行，多平面返回 REJ_COUNT，非 0 层返回 REJ_LAYER。
    for (s = 0u; s < RKG_DISP_SRC_COUNT; s++) {
      Check(RkgDispCalcMpoDpTargetReject(s, 0x4u, 1u, 0u) == RKG_DISP_MPO_DP_OK &&
                RkgDispCalcMpoDpTargetReject(s, 0x4u, 0u, 0u) == RKG_DISP_MPO_DP_OK,
            "source %u mask 0x4: 0/1 plane on layer 0 passes target-2 gate", (unsigned)s);
      Check(RkgDispCalcMpoDpTargetReject(s, 0x4u, 2u, 0u) == RKG_DISP_MPO_DP_REJ_COUNT &&
                RkgDispCalcMpoDpTargetReject(s, 0x4u, 2u, 1u) == RKG_DISP_MPO_DP_REJ_COUNT &&
                RkgDispCalcMpoDpTargetReject(s, 0x4u, 3u, 2u) == RKG_DISP_MPO_DP_REJ_COUNT,
            "source %u mask 0x4: 2..3 planes rejected (REJ_COUNT)", (unsigned)s);
      Check(RkgDispCalcMpoDpTargetReject(s, 0x4u, 1u, 1u) == RKG_DISP_MPO_DP_REJ_LAYER &&
                RkgDispCalcMpoDpTargetReject(s, 0x4u, 1u, 2u) == RKG_DISP_MPO_DP_REJ_LAYER,
            "source %u mask 0x4: single plane on layer 1/2 rejected (REJ_LAYER)", (unsigned)s);
    }
    Check(RkgDispCalcMpoDpTargetReject(0u, 0x1u, 2u, 1u) == RKG_DISP_MPO_DP_OK &&
              RkgDispCalcMpoDpTargetReject(1u, 0x2u, 2u, 1u) == RKG_DISP_MPO_DP_OK &&
              strcmp(RkgDispCalcMpoDpTargetRejectWhy(RKG_DISP_MPO_DP_REJ_COUNT),
                     "target 2 (displayport) has no overlay plane: only the primary plane is accepted") == 0 &&
              strcmp(RkgDispCalcMpoDpTargetRejectWhy(RKG_DISP_MPO_DP_REJ_LAYER),
                     "target 2 (displayport) has no overlay plane: layer 0 is the only layer") == 0 &&
              strcmp(RkgDispCalcMpoDpTargetRejectWhy(99u), "unknown") == 0,
          "target-2 reject strings and non-dp masks verified");

    // RkgDispCalcMpoDpPrimaryCheck：按开发板实测桌面平面原值（1920x1080、格式 21、旋转 1、拉伸质量 2、白点 0、
    // 混合 1、翻转 0）逐源核对 CLUSTER0 的 1:1 放行与越界/缩放/旋转/未指定枚举值拒绝，并核对 HDR 输出色彩空间 12。
    for (s = 0u; s < RKG_DISP_SRC_COUNT; s++) {
      PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
      DpP.Layout = RKG_DISP_MPO_LAYOUT_AFBC;
      DpP.Blend = RKG_DISP_MPO_BLEND_ALPHA;
      DpP.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
      DpP.SdrWhiteLevel = 0u;
      R = RkgDispCalcMpoDpPrimaryCheck(s, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut);
      Check(R == RKG_DISP_MPO_CHK_OK && DpOut.Planes == 1u,
            "source %u target 2 primary (board 1920x1080 AFBC): accepted", (unsigned)s);
    }
    // 线性 8 位与 10 位 AFBC 放行；10 位线性拒绝；输出色彩空间 12（HDR）时 10 位 AFBC 配平面 12 放行、平面 0 拒绝。
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.StretchQuality = 0u;                        // 1:1 下未指定拉伸质量 0 放行
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_OK,
          "target 2 primary linear 32-bit with StretchQuality 0: accepted");
    DpP.Format = RKG_DISP_MPO_FMT_A2B10G10R10;
    DpP.Layout = RKG_DISP_MPO_LAYOUT_AFBC;
    Check(RkgDispCalcMpoDpPrimaryCheck(2u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_OK,
          "target 2 primary 10-bit AFBC on cluster0 (SDR): accepted");
    DpP.ColorSpace = 12u;
    Check(RkgDispCalcMpoDpPrimaryCheck(2u, 1920u, 1080u, 12u, &DpP, &DpOut) == RKG_DISP_MPO_CHK_OK,
          "target 2 primary 10-bit AFBC on cluster0 (HDR output 12, plane 12): accepted");
    DpP.ColorSpace = RKG_DISP_MPO_CS_RGB_FULL_G22_P709;
    Check(RkgDispCalcMpoDpPrimaryCheck(2u, 1920u, 1080u, 12u, &DpP, &DpOut) == RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_COLOR_SPACE && DpOut.Value == 0u,
          "target 2 primary HDR output 12 with SDR plane 0: rejected");
    DpP.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
    Check(RkgDispCalcMpoDpPrimaryCheck(2u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_FORMAT && DpOut.Value == RKG_DISP_MPO_FMT_A2B10G10R10,
          "target 2 primary 10-bit linear: rejected (Format %u)", DpOut.Value);

    // 层 0 裁剪、缩放、偏移与附加裁剪：CLUSTER0 仅整幅 1:1 写，一律拒绝。
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.SrcRight = 1280;
    DpP.SrcBottom = 720;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_SRC_RIGHT && DpOut.Value == 1280u,
          "target 2 primary cropped SrcRect: rejected (field %s, value %u)",
          RkgDispCalcMpoFieldName(DpOut.Field), DpOut.Value);
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.AllocWidth = 1280u;
    DpP.AllocHeight = 720u;
    DpP.SrcRight = 1280;
    DpP.SrcBottom = 720;
    Check(RkgDispCalcMpoDpPrimaryCheck(1u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_SCALE && DpOut.Value == 1500u,
          "target 2 primary 1280x720 -> 1920x1080 stretch: rejected (scale %u/1000)", DpOut.Value);
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.ClipRight = 960;
    DpP.ClipBottom = 540;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_DST_RIGHT && DpOut.Value == 960u,
          "target 2 primary sub-rect ClipRect: rejected (value %u)", DpOut.Value);
    DpP.ClipRight = 1920;
    DpP.ClipBottom = 1080;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_OK,
          "target 2 primary full-mode ClipRect: accepted");

    // SDK 枚举未定/未指定值与边界：旋转 0、翻转 1、混合 2、颜色空间 12/0xFFFFFFFF（在 SDR 输出 0 下）、拉伸质量 3、关平面与空指针。
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.Rotation = 0u;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_ROTATION && DpOut.Value == 0u,
          "target 2 primary uninitialized rotation 0: rejected");
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.FlipFlags = RKG_DISP_MPO_FLIP_VERTICAL;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_FLIP,
          "target 2 primary vertical flip: rejected");
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.Blend = 2u;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_BLEND && DpOut.Value == 2u,
          "target 2 primary blend 2: rejected");
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.ColorSpace = 12u;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_COLOR_SPACE && DpOut.Value == 12u,
          "target 2 primary HDR color space 12 on SDR output: rejected");
    DpP.ColorSpace = 0xFFFFFFFFu;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_COLOR_SPACE,
          "target 2 primary color space 0xFFFFFFFF: rejected");
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.StretchQuality = 3u;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_STRETCH && DpOut.Value == 3u,
          "target 2 primary StretchQuality 3: rejected");
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.Enabled = 0u;
    Check(RkgDispCalcMpoDpPrimaryCheck(2u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_OFF && DpOut.Planes == 0u,
          "target 2 primary disabled plane: returns CHK_OFF");
    Check(RkgDispCalcMpoDpPrimaryCheck(3u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_SOURCE &&
              RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, NULL, &DpOut) ==
                  RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_PARAM &&
              RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, NULL) ==
                  RKG_DISP_MPO_CHK_REJECT,
          "target 2 primary out-of-range source and null pointers: rejected");
  }

  // 两组开发板实测输入再过一遍核对与 AFBC Cluster 写表，检查最终寄存器而非仅检查映射输出。
  {
    static const struct {
      int32_t  SrcW;
      int32_t  SrcH;
      int32_t  DstLeft;
      int32_t  WantLeft;
      int32_t  WantRight;
      uint32_t FactorX;
      uint32_t FactorY;
    } Cases[2] = {
      { 1920, 1080, 0, 0, 3840, 0x7FF7u, 0x7FF0u },
      { 1535, 1004, 93, 186, 3256, 0x7FF5u, 0x7FEFu },
    };
    RKG_DISP_MPO_POOL_IN   PoolIn;
    RKG_DISP_MPO_POOL      Pool;
    RKG_DISP_MPO_CHECK3_IN CheckIn;
    RKG_DISP_MPO_CHECK3    CheckOut;
    RKG_DISP_MPO_PLANE_IN  Plane;
    RKG_DISP_MPO_PLANE_IN  Mapped;
    RKG_DISP_MPO_CL_AFBC_IN AfIn;
    RKG_DISP_MPO_OV_PLAN   Plan;
    uint32_t               ScreenW = 0u;
    uint32_t               ScreenH = 0u;
    uint32_t               WantSt;
    uint32_t               WantInfo;
    uint32_t               i;

    memset(&PoolIn, 0, sizeof(PoolIn));
    PoolIn.LayerSel = MPO_LS_P0_CL2;
    PoolIn.PortSel = MPO_PS_A;
    PoolIn.Port = RKG_DISP_PORT0;
    PoolIn.Mpo = 1u;
    PoolIn.DeskCluster = RKG_DISP_DESK_CL_VP0;
    PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
    RkgDispCalcMpoPool(&PoolIn, &Pool);
    for (i = 0u; i < 2u; i++) {
      PlaneDefault(&Plane, 1u, Pool.Overlay.Win);
      Plane.Layout = RKG_DISP_MPO_LAYOUT_AFBC;
      Plane.AllocWidth = (uint32_t)Cases[i].SrcW;
      Plane.AllocHeight = (uint32_t)Cases[i].SrcH;
      Plane.Pitch = (uint32_t)Cases[i].SrcW * 4u;
      Plane.SrcRight = Cases[i].SrcW;
      Plane.SrcBottom = Cases[i].SrcH;
      Plane.DstLeft = Cases[i].DstLeft;
      Plane.DstRight = Cases[i].DstLeft + Cases[i].SrcW;
      Plane.DstBottom = Cases[i].SrcH;
      Plane.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
      Plane.SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED;
      memset(&CheckIn, 0, sizeof(CheckIn));
      CheckIn.Source = 0u;
      CheckIn.ModeWidth = 1920u;
      CheckIn.ModeHeight = 1080u;
      CheckIn.OutputColorSpace = RKG_DISP_MPO_CS_RGB_FULL_G22_P709;
      CheckIn.PlaneCount = 1u;
      CheckIn.Planes = &Plane;
      CheckIn.Pool = &Pool;
      CheckIn.DeskGeom = &Geom;
      R = RkgDispCalcMpoCheck3(&CheckIn, &CheckOut);
      Check(R == RKG_DISP_MPO_CHK_OK && CheckOut.Planes == 1u,
            "board case %u: check accepts the scaled AFBC overlay", (unsigned)i);
      R = RkgDispCalcMpoOverlayPath(&Plane, &Geom, 1920u, 1080u, &Mapped, &ScreenW, &ScreenH);
      Check(R == RKG_DISP_MPO_PATH_OK && Mapped.DstLeft == Cases[i].WantLeft &&
                Mapped.DstRight == Cases[i].WantRight && Mapped.DstBottom == Cases[i].SrcH * 2,
            "board case %u: mapped dst %d,0,%d,%d", (unsigned)i, Mapped.DstLeft, Mapped.DstRight,
            Mapped.DstBottom);
      memset(&AfIn, 0, sizeof(AfIn));
      AfIn.Window = Pool.Overlay.Win;
      AfIn.Format = Mapped.Format;
      AfIn.YrgbId = Pool.Overlay.YrgbId;
      AfIn.UvId = Pool.Overlay.UvId;
      AfIn.BufW = Mapped.AllocWidth;
      AfIn.BufH = Mapped.AllocHeight;
      AfIn.SrcLeft = Mapped.SrcLeft;
      AfIn.SrcTop = Mapped.SrcTop;
      AfIn.SrcW = (uint32_t)(Mapped.SrcRight - Mapped.SrcLeft);
      AfIn.SrcH = (uint32_t)(Mapped.SrcBottom - Mapped.SrcTop);
      AfIn.ScreenW = ScreenW;
      AfIn.ScreenH = ScreenH;
      AfIn.DstLeft = Mapped.DstLeft;
      AfIn.DstTop = Mapped.DstTop;
      AfIn.DstRight = Mapped.DstRight;
      AfIn.DstBottom = Mapped.DstBottom;
      AfIn.Pa = RKG_DISP_MPO_CHECK_PA;
      AfIn.Encoding = RKG_DISP_MPO_WIRE_RGB;
      R = RkgDispCalcMpoClusterAfbcWrites(&AfIn, &Plan.A);
      WantSt = (uint32_t)Cases[i].WantLeft;
      WantInfo = (uint32_t)(Cases[i].WantRight - Cases[i].WantLeft - 1) |
                 ((uint32_t)(Cases[i].SrcH * 2 - 1) << 16);
      Check(R == RKG_DISP_MPO_CL_OK && Plan.A.DspSt == WantSt && Plan.A.DspInfo == WantInfo,
            "board case %u: AFBC DSP_ST 0x%08X DSP_INFO 0x%08X", (unsigned)i, Plan.A.DspSt, Plan.A.DspInfo);
      Check(Plan.A.SclFactor == (Cases[i].FactorX | (Cases[i].FactorY << 16)),
            "board case %u: AFBC scale 0x%08X", (unsigned)i, Plan.A.SclFactor);
    }
  }
}

// =====================================================================================================================
// DSP-MPO-YUV yuv format：YUV 平面的格式表
// =====================================================================================================================
// 期望值取自"分配格式 → 格式码、抽样倍数、平面数、亮度每像素字节、UV 交换"的表：NV12 与 YUY2 是 Windows 有的两种
// 分配格式，格式码与 UV 交换取主线 vop2_convert_format 与 vop2_win_uv_swap 的取值。
void
TestMpoYuvFormat (void)
{
  RKG_DISP_MPO_YUV_FMT F;
  uint32_t             R;
  uint32_t             I;
  static const uint32_t NotYuv[] = { 21u, 22u, 32u, 31u, 0x59565955u, 100u, 0u };

  Section("DSP-MPO-YUV yuv format");

  R = RkgDispCalcMpoYuvFormat(RKG_DISP_MPO_FMT_NV12, &F);
  Check(R == 1u && F.Format == 0x3231564Eu && F.Code == 0x04u && F.HSub == 2u && F.VSub == 2u && F.Planes == 2u &&
            F.LumaBytes == 1u && F.UvSwap == 1u && strcmp(F.Name, "NV12") == 0 && F.Why == NULL,
        "NV12 (0x3231564E): code 0x%02X, hsub %u, vsub %u, %u plane(s), %u luma byte(s), uv swap %u, name \"%s\"",
        F.Code, F.HSub, F.VSub, F.Planes, F.LumaBytes, F.UvSwap, F.Name);
  R = RkgDispCalcMpoYuvFormat(RKG_DISP_MPO_FMT_YUY2, &F);
  Check(R == 1u && F.Format == 0x32595559u && F.Code == 0x0Au && F.HSub == 2u && F.VSub == 1u && F.Planes == 1u &&
            F.LumaBytes == 2u && F.UvSwap == 1u && strcmp(F.Name, "YUY2") == 0 && F.Why == NULL,
        "YUY2 (0x32595559): code 0x%02X, hsub %u, vsub %u, %u plane(s), %u luma byte(s), uv swap %u, name \"%s\"",
        F.Code, F.HSub, F.VSub, F.Planes, F.LumaBytes, F.UvSwap, F.Name);
  // P010 收不了，原因写样点的位宽与窗口能读的格式
  R = RkgDispCalcMpoYuvFormat(RKG_DISP_MPO_FMT_P010, &F);
  Check(R == 0u && F.Why != NULL &&
            strcmp(F.Why, "p010 has 16-bit samples; the esmart window reads 8-bit or packed 10-bit yuv only") == 0,
        "P010: rejected, reason \"%s\"", (F.Why != NULL) ? F.Why : "");
  // 不是 YUV 的格式（21、22、32 三种 RGB、31、UYVY、AYUV 的 DXGI 值 100、0）：回 0 且不给原因，调用方按"格式"一条拒
  for (I = 0u; I < (uint32_t)(sizeof(NotYuv) / sizeof(NotYuv[0])); I++) {
    R = RkgDispCalcMpoYuvFormat(NotYuv[I], &F);
    Check(R == 0u && F.Why == NULL, "format %u (0x%08X) is not a YUV table entry: rejected without a reason",
          NotYuv[I], NotYuv[I]);
  }
  Check(RkgDispCalcMpoYuvFormat(RKG_DISP_MPO_FMT_NV12, NULL) == 0u, "a null output: rejected without a crash");
}

// =====================================================================================================================
// DSP-MPO-YUV yuv csc：平面颜色空间到窗口矩阵的选择
// =====================================================================================================================
// 输出 SDR 时颜色空间 0～24 的结论。收下的四项对应四个矩阵：5、7 BT601F、6 BT601L、8 BT709L；9、10、11、13、15、16
// 各有原因，18、19 是 HLG，22～24 是 G24；RGB 的三项与 4 是"不是 YCbCr"。
#define M30_WHY_RGB   "a yuv plane needs a ycbcr color space"
#define M30_WHY_709F  "full-range bt.709 has no esmart matrix"
#define M30_WHY_2020  "bt.2020 primaries need a gamut conversion"
#define M30_WHY_2084  "an st 2084 plane needs an hdr output"
#define M30_WHY_HLG   "hlg has no conversion in the esmart window"
#define M30_WHY_G24   "a gamma 2.4 plane differs from the output transfer function"
#define M30_WHY_SDR   "an sdr plane on an hdr output needs tone mapping"
#define M30_WHY_WIRE  "the plane matrix differs from the ycbcr wire matrix"
#define M30_WHY_OUT   "output color space takes no yuv plane"

void
TestMpoYuvCsc (void)
{
  static const struct {
    uint32_t    Cs;
    uint32_t    Ok;
    uint32_t    Csc;      // 收下时写进 CTRL0 [3:2] 的矩阵
    const char *Why;
  } Sdr[25] = {
      { 0u, 0u, 0u, M30_WHY_RGB },  { 1u, 0u, 0u, M30_WHY_RGB },  { 2u, 0u, 0u, M30_WHY_RGB },
      { 3u, 0u, 0u, M30_WHY_RGB },  { 4u, 0u, 0u, M30_WHY_RGB },  { 5u, 1u, 2u, NULL },
      { 6u, 1u, 0u, NULL },         { 7u, 1u, 2u, NULL },         { 8u, 1u, 1u, NULL },
      { 9u, 0u, 0u, M30_WHY_709F }, { 10u, 0u, 0u, M30_WHY_2020 }, { 11u, 0u, 0u, M30_WHY_2020 },
      { 12u, 0u, 0u, M30_WHY_RGB }, { 13u, 0u, 0u, M30_WHY_2084 }, { 14u, 0u, 0u, M30_WHY_RGB },
      { 15u, 0u, 0u, M30_WHY_2020 }, { 16u, 0u, 0u, M30_WHY_2084 }, { 17u, 0u, 0u, M30_WHY_RGB },
      { 18u, 0u, 0u, M30_WHY_HLG }, { 19u, 0u, 0u, M30_WHY_HLG }, { 20u, 0u, 0u, M30_WHY_RGB },
      { 21u, 0u, 0u, M30_WHY_RGB }, { 22u, 0u, 0u, M30_WHY_G24 }, { 23u, 0u, 0u, M30_WHY_G24 },
      { 24u, 0u, 0u, M30_WHY_G24 },
  };
  RKG_DISP_MPO_YUV_CSC_IN In;
  RKG_DISP_MPO_YUV_CSC    Out;
  uint32_t                Ctrl0;
  uint32_t                I;
  uint32_t                Bad;
  uint32_t                R;

  Section("DSP-MPO-YUV yuv csc");

  // ---- 输出 SDR（0）、线路 RGB：0～24 逐个核结论、原因串与 CTRL0 ----
  memset(&In, 0, sizeof(In));
  In.OutputColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In.Encoding = RKG_DISP_MPO_WIRE_RGB;
  Bad = 0u;
  for (I = 0u; I < 25u; I++) {
    In.ColorSpace = Sdr[I].Cs;
    R = RkgDispCalcMpoYuvCsc(&In, &Out);
    Ctrl0 = (Out.Y2r != 0u) ? (0x1u | (Out.Csc << RKG_DISP_WIN_CTRL0_CSC_SHIFT)) : 0u;
    if ((Sdr[I].Ok != 0u) ? (R != RKG_DISP_MPO_YUV_OK || Out.Y2r != 1u || Out.Csc != Sdr[I].Csc || Out.Why != NULL ||
                             Ctrl0 != (0x1u | (Sdr[I].Csc << 2)))
                          : (R != RKG_DISP_MPO_YUV_REJ || Out.Y2r != 0u || Out.Why == NULL ||
                             strcmp(Out.Why, Sdr[I].Why) != 0)) {
      Bad++;
      printf("        cs %u: result %u, y2r %u, csc %u, ctrl0 0x%08X, reason \"%s\"\n", Sdr[I].Cs, R, Out.Y2r, Out.Csc,
             Ctrl0, (Out.Why != NULL) ? Out.Why : "");
    }
  }
  Check(Bad == 0u, "output 0 (SDR) on an RGB wire: color spaces 0..24 take the four esmart matrices or give their "
        "reason (%u wrong)", Bad);
  // CUSTOM（0xFFFFFFFF）与大于 24 的值：不是 YCbCr
  In.ColorSpace = 0xFFFFFFFFu;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_RGB) == 0,
        "CUSTOM color space (0xFFFFFFFF): rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  In.ColorSpace = 30u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_RGB) == 0,
        "color space 30 (above the enum): rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  // CTRL0 的四个值：BT601L 0x1、BT709L 0x5、BT601F 0x9、BT2020 0xD（CTRL0 = 1 | (CSC << 2)，CSC 取 RKG_DISP_CSC_*）
  Check((0x1u | (RKG_DISP_CSC_BT601L << 2)) == 0x00000001u && (0x1u | (RKG_DISP_CSC_BT709L << 2)) == 0x00000005u &&
            (0x1u | (RKG_DISP_CSC_BT601F << 2)) == 0x00000009u && (0x1u | (RKG_DISP_CSC_BT2020 << 2)) == 0x0000000Du,
        "ctrl0 values: bt601l 0x1, bt709l 0x5, bt601f 0x9, bt2020 0xD");

  // ---- 输出 HDR10（12）、线路 RGB：收 13 与 16（BT2020），SDR 的平面拒 ----
  In.OutputColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
  In.ColorSpace = 13u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Ctrl0 = (Out.Y2r != 0u) ? (0x1u | (Out.Csc << 2)) : 0u;
  Check(R == RKG_DISP_MPO_YUV_OK && Out.Y2r == 1u && Out.Csc == RKG_DISP_CSC_BT2020 && Ctrl0 == 0x0000000Du,
        "output 12, color space 13: ctrl0 0x%08X (bt2020)", Ctrl0);
  In.ColorSpace = 16u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_OK && Out.Csc == RKG_DISP_CSC_BT2020, "output 12, color space 16: bt2020");
  In.ColorSpace = 8u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_SDR) == 0,
        "output 12, color space 8: rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  In.ColorSpace = 5u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_SDR) == 0,
        "output 12, color space 5: rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");

  // ---- 线路 YCbCr：矩阵相同才直通（CTRL0 写 0），不同就拒 ----
  In.OutputColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In.Encoding = RKG_DISP_WIRE_YUV444;
  In.WireCsc = RKG_DISP_CSC_BT709L;
  In.ColorSpace = 8u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Ctrl0 = (Out.Y2r != 0u) ? (0x1u | (Out.Csc << 2)) : 0u;
  Check(R == RKG_DISP_MPO_YUV_OK && Out.Y2r == 0u && Out.Csc == 0u && Ctrl0 == 0u,
        "yuv444 wire (bt709l), color space 8: passed through (ctrl0 0x%08X)", Ctrl0);
  In.ColorSpace = 6u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_WIRE) == 0,
        "yuv444 wire (bt709l), color space 6 (bt601l): rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  In.OutputColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
  In.Encoding = RKG_DISP_WIRE_YUV420;
  In.WireCsc = RKG_DISP_CSC_BT2020;
  In.ColorSpace = 16u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_OK && Out.Y2r == 0u && Out.Csc == 0u,
        "yuv420 wire (bt2020), color space 16: passed through");

  // ---- 输出既不是 0 也不是 12：拒 ----
  In.OutputColorSpace = 1u;
  In.Encoding = RKG_DISP_MPO_WIRE_RGB;
  In.WireCsc = 0u;
  In.ColorSpace = 8u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_OUT) == 0,
        "output color space 1: rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  Check(RkgDispCalcMpoYuvCsc(NULL, &Out) == RKG_DISP_MPO_YUV_REJ && RkgDispCalcMpoYuvCsc(&In, NULL) ==
            RKG_DISP_MPO_YUV_REJ,
        "a null input or output: rejected without a crash");

  // ---- 开发板实测的两组输入 ----
  // 两个口的线路编码与输出色彩空间（扩展模式）：
  //   日志原文：wire port1: rgb 8-bit, cs 0 (g22_p709)    /  wire port0: not written by the driver, cs 0 (g22_p709)
  // 平面颜色空间 0（现有 RGB 叠加平面的值）在 YUV 函数里按第 1 条拒；换成 8（H.264 的限幅 BT.709）收下。
  In.OutputColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In.Encoding = RKG_DISP_MPO_WIRE_RGB;
  In.ColorSpace = 0u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_RGB) == 0,
        "board wire (rgb 8-bit, cs 0), plane color space 0: rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  In.ColorSpace = 8u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Ctrl0 = (Out.Y2r != 0u) ? (0x1u | (Out.Csc << 2)) : 0u;
  Check(R == RKG_DISP_MPO_YUV_OK && Ctrl0 == 0x00000005u,
        "board wire (rgb 8-bit, cs 0), plane color space 8: ctrl0 0x%08X (bt709l, the board value)", Ctrl0);
}

// =====================================================================================================================
// DSP-MPO-YUV yuv win：Esmart 窗口扫 YUV 平面时的 14 笔写表
// =====================================================================================================================
// 期望值按下面的规则推出：缩放因子照 RkgDispCalcScaleFactor，色度一组照主线 vop2_setup_scale 的
// cbcr 分支，色度地址照厂商内核 vop2_plane_atomic_update。
static void
YuvWinBase (RKG_DISP_MPO_WIN_IN *In)
{
  memset(In, 0, sizeof(*In));
  In->Window = RKG_DISP_WIN_ESMART0;               // 第二个口的叠加窗口（0x1800），总线 0
  In->Format = RKG_DISP_MPO_FMT_NV12;
  In->YrgbId = 0x0Au;                              // ESMART0 的读通道号（池的读通道号表）
  In->UvId = 0x0Bu;
  In->Bus = 0u;
  In->Y2r = 1u;
  In->YuvCsc = RKG_DISP_CSC_BT709L;                // 输出 SDR、平面颜色空间 8
  In->Pitch = 2048u;                               // 解码表面：行距 2048，高度按 64 对齐（1088 行）
  In->ChromaOffset = 0x220000ull;                  // 2048 × 1088
  In->Pa = 0xDF409000ull;
  In->ScreenW = 1920u;
  In->ScreenH = 1080u;
  In->SrcRight = 1920;
  In->SrcBottom = 1080;
  In->DstRight = 1920;
  In->DstBottom = 1080;
  In->BufW = 1920u;
  In->BufH = 1080u;
}

// 一笔写是不是（偏移、掩码、值）三样都对
static uint32_t
YuvWriteIs (const RKG_DISP_MPO_WIN_PLAN *P, uint32_t I, uint32_t Off, uint32_t Mask, uint32_t Val)
{
  return (P->W[I].Off == Off && P->W[I].Mask == Mask && P->W[I].Val == Val) ? 1u : 0u;
}

void
TestMpoYuvWin (void)
{
  static const uint32_t      OffA[RKG_DISP_MPO_WIN_YUV_WRITES] = {
      0x1834u, 0x1838u, 0x1830u, 0x1804u, 0x1810u, 0x181Cu, 0x1814u,
      0x1818u, 0x1820u, 0x1824u, 0x1828u, 0x1810u, 0x1800u, 0x1808u,
  };
  // 手写的 NV16 与 NV24 描述：Windows 没有这两种分配格式，只用来核对写表按描述工作
  static const RKG_DISP_MPO_YUV_FMT Nv16 = { 0u, 0x05u, 2u, 1u, 2u, 1u, 1u, "NV16", NULL };
  static const RKG_DISP_MPO_YUV_FMT Nv24 = { 0u, 0x06u, 1u, 1u, 2u, 1u, 1u, "NV24", NULL };
  RKG_DISP_MPO_WIN_IN    In;
  RKG_DISP_MPO_WIN_PLAN  Plan;
  RKG_DISP_MPO_YUV_FMT   Fmt;
  uint64_t               Span;
  uint32_t               Field;
  int32_t                Value;
  uint32_t               R;
  uint32_t               I;
  uint32_t               Bad;

  Section("DSP-MPO-YUV yuv win");

  // ---- A：NV12 1920×1080、行距 2048、解码表面、ESMART0、1:1 ----
  YuvWinBase(&In);
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.Writes == RKG_DISP_MPO_WIN_YUV_WRITES,
        "A nv12 1920x1080 on esmart0: ok, %u writes", Plan.Writes);
  Bad = 0u;
  for (I = 0u; I < RKG_DISP_MPO_WIN_YUV_WRITES; I++) {
    Bad += (Plan.W[I].Off == OffA[I]) ? 0u : 1u;
  }
  Check(Bad == 0u, "A write order: scl_factor_yrgb, scl_factor_cbcr, scl_ctrl, ctrl1, fmt, vir, yrgb_mst, "
        "cbcr_mst, act, dsp_info, dsp_st, win_en, ctrl0, axi_ctrl (%u wrong)", Bad);
  Check(YuvWriteIs(&Plan, 0u, 0x1834u, RKG_DISP_LAYER_ANY, 0x00000000u),
        "A scl_factor_yrgb 0x%08X (1:1)", Plan.W[0].Val);
  Check(YuvWriteIs(&Plan, 1u, 0x1838u, RKG_DISP_LAYER_ANY, 0x7FE17FEEu),
        "A scl_factor_cbcr 0x%08X (cfy 32737, cfx 32750; chroma src 960x540)", Plan.W[1].Val);
  Check(YuvWriteIs(&Plan, 2u, 0x1830u, 0x000FFFFFu, 0x00005544u),
        "A scl_ctrl 0x%08X (yrgb 1:1, cbcr 2x up, bilinear both)", Plan.W[2].Val);
  Check(YuvWriteIs(&Plan, 3u, 0x1804u, 0x8001F1F0u, 0x0000B0A0u),
        "A ctrl1 0x%08X (no mirror, yrgb 0x0A, uv 0x0B)", Plan.W[3].Val);
  Check(YuvWriteIs(&Plan, 4u, 0x1810u, 0x00014F3Eu, 0x00010008u) && Plan.FormatCode == 0x04u,
        "A region0_ctrl format 0x%08X (code 0x%02X, uv swap, no cbcr interlace, no rb swap)", Plan.W[4].Val,
        Plan.FormatCode);
  Check(YuvWriteIs(&Plan, 5u, 0x181Cu, RKG_DISP_LAYER_ANY, 0x02000200u),
        "A vir 0x%08X (yrgb 2048 / 4, cbcr 2048 / 4)", Plan.W[5].Val);
  Check(YuvWriteIs(&Plan, 6u, 0x1814u, RKG_DISP_LAYER_ANY, 0xDF409000u) && Plan.Mst == 0xDF409000u,
        "A yrgb_mst 0x%08X (row 0, column 0)", Plan.W[6].Val);
  Check(YuvWriteIs(&Plan, 7u, 0x1818u, RKG_DISP_LAYER_ANY, 0xDF629000u),
        "A cbcr_mst 0x%08X (first address + chroma offset 0x220000)", Plan.W[7].Val);
  Check(YuvWriteIs(&Plan, 8u, 0x1820u, RKG_DISP_LAYER_ANY, 0x0437077Fu) && Plan.ActInfo == 0x0437077Fu,
        "A act_info 0x%08X (1920x1080)", Plan.W[8].Val);
  Check(YuvWriteIs(&Plan, 9u, 0x1824u, RKG_DISP_LAYER_ANY, 0x0437077Fu) && Plan.DspInfo == 0x0437077Fu,
        "A dsp_info 0x%08X (1920x1080)", Plan.W[9].Val);
  Check(YuvWriteIs(&Plan, 10u, 0x1828u, RKG_DISP_LAYER_ANY, 0x00000000u) && Plan.DspSt == 0u,
        "A dsp_st 0 (top left corner)");
  Check(YuvWriteIs(&Plan, 11u, 0x1810u, RKG_DISP_LAYER_WIN_EN, RKG_DISP_LAYER_WIN_EN),
        "A win_en written last, mask 0x%08X", Plan.W[11].Mask);
  Check(YuvWriteIs(&Plan, 12u, 0x1800u, 0x0000000Fu, 0x00000005u),
        "A ctrl0 0x%08X (y2r 1, bt709l)", Plan.W[12].Val);
  Check(YuvWriteIs(&Plan, 13u, 0x1808u, 0x00000002u, 0x00000000u), "A axi_ctrl 0x%08X (bus 0)", Plan.W[13].Val);

  // ---- B：NV12 1280×720 放大到 1920×1080、ESMART2、总线 1 ----
  YuvWinBase(&In);
  In.Window = RKG_DISP_WIN_ESMART2;
  In.YrgbId = 0x0Cu;
  In.UvId = 0x0Du;
  In.Bus = 1u;
  In.YuvCsc = RKG_DISP_CSC_BT601L;                 // 与 yuv_expect 的 B 组同一份几何，矩阵只影响 CTRL0
  In.Pitch = 1280u;
  In.ChromaOffset = 0xE1000ull;                    // 1280 × 720
  In.Pa = 0xE0000000ull;
  In.SrcRight = 1280;
  In.SrcBottom = 720;
  In.DstRight = 1920;
  In.DstBottom = 1080;
  In.BufW = 1280u;
  In.BufH = 720u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.W[0].Val == 0xAA96AA9Fu && Plan.W[1].Val == 0x552C553Eu,
        "B nv12 1280x720 up to 1920x1080: scl_factor 0x%08X, cbcr 0x%08X", Plan.W[0].Val, Plan.W[1].Val);
  Check(Plan.W[2].Val == 0x00005555u && Plan.W[5].Val == 0x01400140u && Plan.W[7].Val == 0xE00E1000u &&
            Plan.W[8].Val == 0x02CF04FFu,
        "B scl_ctrl 0x%08X, vir 0x%08X, cbcr_mst 0x%08X, act 0x%08X", Plan.W[2].Val, Plan.W[5].Val, Plan.W[7].Val,
        Plan.W[8].Val);
  Check(Plan.W[3].Val == 0x0000D0C0u && Plan.W[13].Val == 0x00000002u,
        "B ctrl1 0x%08X (esmart2 ids), axi_ctrl 0x%08X (bus 1)", Plan.W[3].Val, Plan.W[13].Val);

  // ---- C：YUY2 1920×1080、行距 3840、ESMART2、1:1 ----
  YuvWinBase(&In);
  In.Window = RKG_DISP_WIN_ESMART2;
  In.YrgbId = 0x0Cu;
  In.UvId = 0x0Du;
  In.Bus = 1u;
  In.Format = RKG_DISP_MPO_FMT_YUY2;
  In.Pitch = 3840u;
  In.ChromaOffset = 0u;
  In.Pa = 0xE0000000ull;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.W[4].Val == 0x00010014u && Plan.FormatCode == 0x0Au,
        "C yuy2 1920x1080: format 0x%08X (code 0x%02X, uv swap)", Plan.W[4].Val, Plan.FormatCode);
  Check(Plan.W[1].Val == 0x00007FEEu && Plan.W[2].Val == 0x00004544u && Plan.W[5].Val == 0x000003C0u &&
            Plan.W[6].Val == 0xE0000000u && Plan.W[7].Val == 0xE0000000u && Plan.W[8].Val == 0x0437077Fu,
        "C cbcr 0x%08X (2x up), scl_ctrl 0x%08X, vir 0x%08X (no cbcr stride), both addresses 0x%08X, act 0x%08X",
        Plan.W[1].Val, Plan.W[2].Val, Plan.W[5].Val, Plan.W[7].Val, Plan.W[8].Val);

  // ---- D：A 的目标矩形 (-101,-51,1819,1029)，源按色度抽样取整 ----
  YuvWinBase(&In);
  In.DstLeft = -101;
  In.DstTop = -51;
  In.DstRight = 1819;
  In.DstBottom = 1029;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcX == 102u && Plan.SrcY == 52u && Plan.SrcW == 1818u &&
            Plan.SrcH == 1028u && Plan.DstW == 1819u && Plan.DstH == 1029u,
        "D clipped: src (%u, %u) %ux%u, dst %ux%u", Plan.SrcX, Plan.SrcY, Plan.SrcW, Plan.SrcH, Plan.DstW, Plan.DstH);
  Check(Plan.W[0].Val == 0xFFC0FFDBu && Plan.W[1].Val == 0x7FC07FDBu && Plan.W[2].Val == 0x00005555u,
        "D scl_factor 0x%08X, cbcr 0x%08X, scl_ctrl 0x%08X", Plan.W[0].Val, Plan.W[1].Val, Plan.W[2].Val);
  Check(Plan.W[6].Val == 0xDF423066u && Plan.W[7].Val == 0xDF636066u && Plan.W[8].Val == 0x04030719u &&
            Plan.W[9].Val == 0x0404071Au,
        "D yrgb_mst 0x%08X, cbcr_mst 0x%08X, act 0x%08X, dsp_info 0x%08X", Plan.W[6].Val, Plan.W[7].Val,
        Plan.W[8].Val, Plan.W[9].Val);

  // ---- E：A 加垂直翻转：两个地址都取要扫区域的最后一行 ----
  YuvWinBase(&In);
  In.FlipVertical = 1u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.W[6].Val == 0xDF624800u && Plan.W[7].Val == 0xDF736800u &&
            Plan.W[3].Val == 0x8000B0A0u,
        "E vertical flip: yrgb_mst 0x%08X, cbcr_mst 0x%08X, ctrl1 0x%08X (bit31)", Plan.W[6].Val, Plan.W[7].Val,
        Plan.W[3].Val);

  // ---- G、H：手写的 NV16 与 NV24 描述，写表按描述工作 ----
  YuvWinBase(&In);
  In.Format = 0u;                                  // 描述自己带格式码，写表不看分配格式
  In.Pitch = 1280u;
  In.ChromaOffset = 921600ull;                     // 1280 × 720
  In.Pa = 0xE0000000ull;
  In.SrcRight = 1280;
  In.SrcBottom = 720;
  In.BufW = 1280u;
  In.BufH = 720u;
  In.DstRight = 1280;
  In.DstBottom = 720;
  R = RkgDispCalcMpoYuvWrites(&In, &Nv16, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.Writes == 14u && Plan.W[4].Val == 0x0001000Au && Plan.FormatCode == 0x05u,
        "G nv16 1280x720: format 0x%08X (code 0x%02X)", Plan.W[4].Val, Plan.FormatCode);
  Check(Plan.W[1].Val == 0x00007FE6u && Plan.W[2].Val == 0x00004544u && Plan.W[5].Val == 0x01400140u &&
            Plan.W[7].Val == 0xE00E1000u,
        "G cbcr 0x%08X (chroma 640x720), scl_ctrl 0x%08X, vir 0x%08X, cbcr_mst 0x%08X", Plan.W[1].Val, Plan.W[2].Val,
        Plan.W[5].Val, Plan.W[7].Val);

  YuvWinBase(&In);
  In.Window = RKG_DISP_WIN_ESMART2;
  In.YrgbId = 0x0Cu;
  In.UvId = 0x0Du;
  In.Bus = 1u;
  In.Format = 0u;
  In.Pitch = 800u;
  In.ChromaOffset = 480000ull;                     // 800 × 600
  In.Pa = 0xE0000000ull;
  In.SrcLeft = 8;
  In.SrcRight = 408;
  In.SrcBottom = 300;
  In.DstLeft = 8;
  In.DstRight = 408;
  In.DstBottom = 300;
  In.BufW = 800u;
  In.BufH = 600u;
  R = RkgDispCalcMpoYuvWrites(&In, &Nv24, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.W[4].Val == 0x0001000Cu && Plan.FormatCode == 0x06u,
        "H nv24 800x600: format 0x%08X (code 0x%02X)", Plan.W[4].Val, Plan.FormatCode);
  Check(Plan.W[5].Val == 0x019000C8u && Plan.W[6].Val == 0xE0000008u &&
            Plan.W[7].Val == 0xE0000000u + 480000u + 16u && Plan.W[2].Val == 0x00004444u,
        "H vir 0x%08X (cbcr stride 2x the luma stride), yrgb_mst 0x%08X, cbcr_mst 0x%08X (column 8 x 2 bytes), "
        "scl_ctrl 0x%08X", Plan.W[5].Val, Plan.W[6].Val, Plan.W[7].Val, Plan.W[2].Val);

  // ---- 拒绝：每一格同时核字段名 ----
  YuvWinBase(&In);
  In.ChromaOffset = 0u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PARAM && Plan.Writes == 0u && Field == RKG_DISP_MPO_WF_CHROMA_OFFSET &&
            Value == 0,
        "A with chroma offset 0: rejected (%s), field %s value %d, no write", RkgDispCalcMpoWinName(R),
        RkgDispCalcMpoWinFieldName(Field), Value);
  YuvWinBase(&In);
  In.SrcBottom = 1082;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_ALLOC && Field == RKG_DISP_MPO_WF_ALLOC && Value == 1082,
        "A with src bottom 1082 past the allocation height 1080: rejected, field %s value %d",
        RkgDispCalcMpoWinFieldName(Field), Value);
  YuvWinBase(&In);
  In.Pitch = 1918u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PITCH && Field == RKG_DISP_MPO_WF_PITCH && Value == 1918,
        "A with pitch 1918 (not a multiple of 4): rejected, field %s value %d", RkgDispCalcMpoWinFieldName(Field),
        Value);
  YuvWinBase(&In);
  In.Format = RKG_DISP_MPO_FMT_YUY2;
  In.Pitch = 3836u;
  In.ChromaOffset = 0u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PITCH && Field == RKG_DISP_MPO_WF_PITCH && Value == 3836,
        "yuy2 with pitch 3836 (below 1920 x 2): rejected, field %s value %d", RkgDispCalcMpoWinFieldName(Field), Value);
  YuvWinBase(&In);
  In.Pa = 0xDF409800ull;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PA && Field == RKG_DISP_MPO_WF_PA && (uint32_t)Value == 0xDF409800u,
        "A with an address that is not page aligned: rejected, field %s", RkgDispCalcMpoWinFieldName(Field));
  YuvWinBase(&In);
  In.Pa = 0xFFE00000ull;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PA && Field == RKG_DISP_MPO_WF_PA,
        "A with the luma last row past 4 GiB: rejected, field %s", RkgDispCalcMpoWinFieldName(Field));
  YuvWinBase(&In);
  In.Pa = 0xFFD00000ull;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PA && Field == RKG_DISP_MPO_WF_PA,
        "A with the luma last byte inside 4 GiB and the chroma last byte (0x10002DF7F) past it: rejected, field %s",
        RkgDispCalcMpoWinFieldName(Field));
  YuvWinBase(&In);
  In.SrcRight = 200;
  In.SrcBottom = 120;
  In.Pitch = 256u;
  In.ChromaOffset = 0x10000ull;
  In.BufW = 200u;
  In.BufH = 120u;
  In.DstRight = 1800;
  In.DstBottom = 1080;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_SCALE && Field == RKG_DISP_MPO_WF_SCALE,
        "A 200x120 stretched to 1800x1080 (9x): rejected, field %s value %d", RkgDispCalcMpoWinFieldName(Field),
        Value);
  // P010 的写表按"格式"一条拒
  YuvWinBase(&In);
  In.Format = RKG_DISP_MPO_FMT_P010;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_FORMAT && Field == RKG_DISP_MPO_WF_FORMAT && (uint32_t)Value == 0x30313050u,
        "P010: rejected as a format (%s)", RkgDispCalcMpoWinName(R));

  // ---- 整块长度 ----
  YuvWinBase(&In);
  Check(RkgDispCalcMpoPlaneSpan(In.Format, RKG_DISP_MPO_LAYOUT_LINEAR, 2048u, 1080u, In.ChromaOffset, &Span) == 1u &&
            Span == 3334144u,
        "A span %llu (0x%llX = chroma offset 0x220000 + 2048 x 540)", (unsigned long long)Span,
        (unsigned long long)Span);
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_NV12, RKG_DISP_MPO_LAYOUT_LINEAR, 1280u, 720u, 0xE1000u, &Span) == 1u &&
            Span == 1382400u,
        "B span %llu", (unsigned long long)Span);
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_YUY2, RKG_DISP_MPO_LAYOUT_LINEAR, 3840u, 1080u, 0u, &Span) == 1u &&
            Span == 4147200u,
        "C span %llu (packed: pitch x height)", (unsigned long long)Span);
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_FMT_A8R8G8B8, RKG_DISP_MPO_LAYOUT_LINEAR, 7680u, 1080u, 0u, &Span) == 1u &&
            Span == 8294400u,
        "linear rgb 1920x1080 pitch 7680: span %llu", (unsigned long long)Span);
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_A8B8G8R8, RKG_DISP_MPO_LAYOUT_AFBC, 7680u, 1080u, 0u, &Span) == 1u &&
            Span == 8486400u,
        "afbc 1920x1080 (pitch 120 x 64): span %llu", (unsigned long long)Span);
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_NV12, RKG_DISP_MPO_LAYOUT_LINEAR, 2048u, 1080u, 0u, &Span) == 0u &&
            Span == 0u,
        "nv12 without a chroma offset: no span");
  Check(RkgDispCalcMpoPlaneSpan(100u, RKG_DISP_MPO_LAYOUT_LINEAR, 2048u, 1080u, 0u, &Span) == 0u &&
            RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_NV12, RKG_DISP_MPO_LAYOUT_LINEAR, 2048u, 1080u, 0x220000u, NULL) ==
                0u,
        "an unknown format or a null length: no span");
  YuvWinBase(&In);
  RkgDispCalcMpoYuvFormat(In.Format, &Fmt);
  Check(RkgDispCalcMpoYuvWrites(NULL, &Fmt, &Plan) == RKG_DISP_MPO_WIN_REJ_PARAM &&
            RkgDispCalcMpoYuvWrites(&In, NULL, &Plan) == RKG_DISP_MPO_WIN_REJ_PARAM &&
            RkgDispCalcMpoYuvWrites(&In, &Fmt, NULL) == RKG_DISP_MPO_WIN_REJ_PARAM,
        "a null input, description or output: rejected without a crash");
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.FormatCode == Fmt.Code,
        "the nv12 description of the table drives the same table as the format lookup (code 0x%02X)", Fmt.Code);

  // ---- 色度起点与格式名供日志用 ----
  R = RkgDispCalcMpoYuvFormat(RKG_DISP_MPO_FMT_NV12, &Fmt);
  Check(R == 1u && In.ChromaOffset == 0x220000ull, "nv12 name \"%s\", the decoder chroma offset 0x%llX", Fmt.Name,
        (unsigned long long)In.ChromaOffset);
}

// =====================================================================================================================
// DSP-MPO-YUV yuv check：核对里的 YUV 平面判据
// =====================================================================================================================
// 开发板实测的叠加平面（层 1、src 0,0,1920,1080 dst 0,0,1920,1080、StretchQuality 2、ColorSpaceType 0、
// SDRWhiteLevel 0、Blend 0x0、Flags 0x0）把格式换成 NV12：
// 分配取解码表面的形状（行距 2048、色度起点 0x220000），颜色空间换成 H.264 的限幅 BT.709（8）。
static void
M33Plane (RKG_DISP_MPO_PLANE_IN *P, uint32_t Win, uint32_t Format)
{
  memset(P, 0, sizeof(*P));
  P->LayerIndex = 1u;
  P->Window = Win;
  P->Enabled = 1u;
  P->Format = Format;
  P->Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  P->AllocWidth = 1920u;
  P->AllocHeight = 1080u;
  P->Pitch = 2048u;
  P->ChromaOffset = 0x220000ull;
  P->SegScannable = 1u;
  P->SegSet = 0x2u;
  P->SrcRight = 1920;
  P->SrcBottom = 1080;
  P->DstRight = 1920;
  P->DstBottom = 1080;
  P->Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  P->FlipFlags = 0u;
  P->Blend = 0u;
  P->ColorSpace = 8u;
  P->StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  P->SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED;
}

static void
M33Base (RKG_DISP_MPO_CHECK3_IN *In, RKG_DISP_MPO_PLANE_IN *Planes, const RKG_DISP_MPO_POOL *Pool)
{
  RKG_DISP_MPO_ASSIGN Asg;

  memset(In, 0, sizeof(*In));
  In->Source = 1u;
  In->ModeWidth = 1920u;
  In->ModeHeight = 1080u;
  In->OutputColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In->Encoding = RKG_DISP_MPO_WIRE_RGB;           // 开发板实测：两个口都是 rgb 8-bit
  In->WireCsc = RKG_DISP_CSC_BT709L;
  In->PlaneCount = 2u;
  In->Planes = Planes;
  In->Pool = Pool;
  PlaneDefault(&Planes[0], 0u, Pool->Desktop.Win);
  M33Plane(&Planes[1], Pool->Overlay.Win, RKG_DISP_MPO_FMT_NV12);
  // 层 1 的窗口取分派结果（核对核"层号与分到的窗口对得上"）：第一个口 CLUSTER2 桌面的池里是 ESMART2
  if (RkgDispCalcMpoAssignPlanes(Pool, Planes, 2u, &Asg) == RKG_DISP_MPO_AS_OK && Asg.Win[0] != 0u) {
    Planes[1].Window = Asg.Win[0];
  }
}

void
TestMpoYuvCheck (void)
{
  RKG_DISP_MPO_POOL      Pool;
  RKG_DISP_MPO_POOL_IN   PoolIn;
  RKG_DISP_MPO_CHECK3_IN In;
  RKG_DISP_MPO_CHECK3    Out;
  RKG_DISP_MPO_PLANE_IN  Planes[2];
  RKG_DISP_MPO_WIN_IN    Wi;
  RKG_DISP_MPO_WIN_PLAN  Wp;
  uint32_t               R;

  Section("DSP-MPO-YUV yuv check");

  // 第一个口 CLUSTER2 桌面：上窗口 CLUSTER3、下窗口 ESMART2，层 1 的 NV12 因此分到 ESMART2
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_P0_CL2;
  PoolIn.PortSel = MPO_PS_A;
  PoolIn.Mpo = 1u;
  PoolIn.Port = RKG_DISP_PORT0;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  (void)RkgDispCalcMpoPool(&PoolIn, &Pool);

  // ---- 开发板的那一组：平面颜色空间 0（RGB 平面的值）在 YUV 函数里按"不是 YCbCr"拒 ----
  M33Base(&In, Planes, &Pool);
  Planes[1].ColorSpace = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 0u, "a yuv plane needs a ycbcr color space",
                 "board plane as nv12 with color space 0");
  Check(R == RKG_DISP_MPO_CHK_REJECT && strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_COLOR_SPACE),
                                               "ColorSpaceType") == 0,
        "the reject names the plane field ColorSpaceType");

  // ---- 限幅 BT.709（8）：收下，层 1 分到 ESMART2 ----
  M33Base(&In, Planes, &Pool);
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u && Out.Win == 0u &&
            RkgDispCalcMpoWinIsCluster(Pool.Overlay2.Win) == 0u,
        "nv12 on layer 1 (cs 8): ok, %u plane(s); the lower overlay window is %s", Out.Planes,
        RkgDispCalcMpoWinLabel(Pool.Overlay2.Win));

  // 同一平面加垂直翻转（开发板的 Flags 取值 0 与 1）：收
  M33Base(&In, Planes, &Pool);
  Planes[1].FlipFlags = RKG_DISP_MPO_FLIP_VERTICAL;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u, "nv12 with Flags 1 (vertical flip): ok");

  // ---- 层 0 给 NV12：拒（桌面窗口只按 32 位 RGB 填） ----
  M33Base(&In, Planes, &Pool);
  Planes[0].Format = RKG_DISP_MPO_FMT_NV12;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_FORMAT, RKG_DISP_MPO_FMT_NV12, "nv12 on layer 0");

  // ---- P010：拒，原因写样点的位宽（P010 不是本表接的 YUV 格式，分派按不认识的格式给缺省窗口 CLUSTER3） ----
  M33Base(&In, Planes, &Pool);
  Planes[1].Format = RKG_DISP_MPO_FMT_P010;
  Planes[1].Window = RKG_DISP_WIN_CLUSTER3;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_FORMAT, RKG_DISP_MPO_FMT_P010,
                 "p010 has 16-bit samples; the esmart window reads 8-bit or packed 10-bit yuv only",
                 "p010 on layer 1");

  // ---- 分配不在可扫描段（段集合 0x1）：拒，取值是段集合 ----
  M33Base(&In, Planes, &Pool);
  Planes[1].SegScannable = 0u;
  Planes[1].SegSet = 0x1u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_ALLOC_SEGMENT, 0x1u, "a yuv plane must be in a scanout segment",
                 "nv12 in segment 1");
  Check(strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_ALLOC_SEGMENT), "allocation segment") == 0,
        "the field name of the segment reject is allocation segment");

  // ---- 色度起点为 0：写表按参数拒，核对的字段是色度起点、取值 0 ----
  M33Base(&In, Planes, &Pool);
  Planes[1].ChromaOffset = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_CHROMA_OFFSET, 0u, "nv12 without a chroma offset");
  Check(strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_CHROMA_OFFSET), "allocation chroma offset") == 0,
        "the field name of the chroma offset reject is allocation chroma offset");

  // ---- 本源的输出色彩空间既不是 0 也不是 12：字段与取值都是本源的输出色彩空间 ----
  M33Base(&In, Planes, &Pool);
  In.OutputColorSpace = 1u;
  Planes[0].ColorSpace = 1u;                      // 桌面平面跟着输出色彩空间，好让 YUV 平面走到矩阵选择
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_OUTPUT_CS, 1u, "output color space takes no yuv plane",
                 "nv12 on an output color space 1");
  Check(strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_OUTPUT_CS), "output color space") == 0,
        "the field name is output color space, and the value is the source's output color space");

  // ---- 线路是 YCbCr：矩阵相同才直通（开发板两个口都是 RGB 线路，这一组按平台事实输入） ----
  M33Base(&In, Planes, &Pool);
  In.Encoding = RKG_DISP_WIRE_YUV444;
  In.WireCsc = RKG_DISP_CSC_BT709L;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK, "nv12 (cs 8) on a yuv444 wire with bt709l: passed through");
  M33Base(&In, Planes, &Pool);
  In.Encoding = RKG_DISP_WIRE_YUV444;
  In.WireCsc = RKG_DISP_CSC_BT2020;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 8u, "the plane matrix differs from the ycbcr wire matrix",
                 "nv12 (cs 8) on a yuv444 wire with bt2020");

  // ---- 拉伸质量：不缩放时 0 放行；缩放时 0 拒（与 RGB 同一条） ----
  M33Base(&In, Planes, &Pool);
  Planes[1].StretchQuality = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK, "nv12 at 1:1 with StretchQuality 0 (the enum's unset value): ok");
  M33Base(&In, Planes, &Pool);
  Planes[1].StretchQuality = 0u;
  Planes[1].SrcRight = 960;
  Planes[1].SrcBottom = 540;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_STRETCH, 0u, "nv12 (cs 8) scaled 2x with StretchQuality 0");

  // ---- 旋转 0（未定）与颜色空间 4、CUSTOM：各一格 ----
  M33Base(&In, Planes, &Pool);
  Planes[1].Rotation = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_ROTATION, 0u, "nv12 with Rotation 0 (unset)");
  M33Base(&In, Planes, &Pool);
  Planes[1].ColorSpace = 4u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 4u, "a yuv plane needs a ycbcr color space",
                 "nv12 with ColorSpaceType 4 (reserved)");
  M33Base(&In, Planes, &Pool);
  Planes[1].ColorSpace = 0xFFFFFFFFu;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 0xFFFFFFFFu, "a yuv plane needs a ycbcr color space",
                 "nv12 with ColorSpaceType CUSTOM");

  // ---- 源矩形左边 1（奇数）：收，试算后源 x 为 2（厂商内核的取整） ----
  M33Base(&In, Planes, &Pool);
  Planes[1].SrcLeft = 1;
  Planes[1].SrcRight = 1920;
  Planes[1].DstRight = 1919;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK, "nv12 with src left 1 (odd): accepted");
  RkgDispCalcMpoPlaneWinIn(&Planes[1], &Pool.Overlay2, 1920u, 1080u, RKG_DISP_MPO_CHECK_PA,
                           RKG_DISP_MPO_WIRE_RGB, 0u, &Wi);
  Wi.ChromaOffset = Planes[1].ChromaOffset;
  Wi.Y2r = 1u;
  Wi.YuvCsc = RKG_DISP_CSC_BT709L;
  R = RkgDispCalcMpoWindowWrites(&Wi, &Wp);
  Check(R == RKG_DISP_MPO_WIN_OK && Wp.SrcX == 2u && Wp.SrcW == 1918u,
        "the trial table with src left 1: x = %u, width %u", Wp.SrcX, Wp.SrcW);

  // ---- 放大 8.01 倍：拒，倍率按 1/1000 报 8010 ----
  M33Base(&In, Planes, &Pool);
  Planes[1].SrcRight = 200;
  Planes[1].SrcBottom = 120;
  Planes[1].DstRight = 1602;
  Planes[1].DstBottom = 960;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_SCALE, 8010u, "nv12 200x120 stretched 8.01x");

  // ---- 开关 0（没有池）时平面数上限是 1：两个平面在层号归位之前就拒（池的平面数） ----
  M33Base(&In, Planes, &Pool);
  In.Pool = NULL;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_POOL, 1u, "nv12 with layer 1 and no pool (Mpo 0)");
}

// =====================================================================================================================
// DSP-MPO-YUV yuv flip：翻页按分派写窗口、让出窗口时同一笔关掉、YUV 平面的色度地址
// =====================================================================================================================
// 第一个口的池取板上布局：CLUSTER2 桌面、层 1 的 CLUSTER3、层 2 的 ESMART2（与 M20 的池同值）；SYS_STATUS0 取开发板
// 实测的 0x00001002（Cluster 电源位全 0）；YUV 平面的几何与地址取 yuv_expect.out 的 A 组（NV12 1920×1080、行距 2048
// 的解码表面、色度起点 0x220000、首地址 0xDF409000），窗口换成 ESMART2 之后读通道号 0x0C/0x0D、总线 1（池的读通道号
// 表）、色度地址 0xDF629000。分到的窗口由用例按 RkgDispMpoFlipPrepare 的填法写进 In.OverWin/Over2Win 与
// Over.Window（那一处要读记录，纯函数的入参由驱动程序填）；"没列出而开着"的层与分派拒绝在驱动与 M32 里，这里只用
// 分派函数核一份拒绝的结论。
static void
M34Base (RKG_DISP_MPO_POOL *Pool, RKG_DISP_MPO_FLIP_IN *In)
{
  RKG_DISP_MPO_POOL_IN PoolIn;

  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_P0_CL2;
  PoolIn.PortSel = MPO_PS_A;
  PoolIn.Port = RKG_DISP_PORT0;
  PoolIn.HwCursor = 0u;
  PoolIn.Mpo = 1u;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  (void)RkgDispCalcMpoPool(&PoolIn, Pool);

  memset(In, 0, sizeof(*In));
  In->Port = RKG_DISP_PORT0;
  In->Planes = 2u;
  In->MaxPlanes = 3u;
  In->PoolPlanes = Pool->Planes;
  In->DeskWin = Pool->Desktop.Win;
  In->ScreenW = 1920u;
  In->ScreenH = 1080u;
  In->DeskPa = 0xdf409000ull;
  In->SysStatus0 = 0x00001002u;                 // 开发板实测（Cluster 电源位全 0）
  In->DeskMixerOff = Pool->Desktop.MixerOff;    // 本口是 CLUSTER2 桌面：槽 6，0x6A0
  In->DeskBlend = 0u;
}

// A 组的 YUV 平面写进 ESMART2（分派的结果）：窗口、读通道号与总线号取池的 ESMART2 那一项。
static void
M34Yuv (const RKG_DISP_MPO_POOL *Pool, RKG_DISP_MPO_WIN_IN *W)
{
  memset(W, 0, sizeof(*W));
  W->Window = Pool->Overlay2.Win;
  W->Format = RKG_DISP_MPO_FMT_NV12;
  W->YrgbId = Pool->Overlay2.YrgbId;
  W->UvId = Pool->Overlay2.UvId;
  W->Bus = Pool->Overlay2.Bus;
  W->Encoding = RKG_DISP_MPO_WIRE_RGB;
  W->Pitch = 2048u;                             // 解码表面：行距 2048，高度按 64 对齐（1088 行）
  W->ScreenW = 1920u;
  W->ScreenH = 1080u;
  W->SrcRight = 1920;
  W->SrcBottom = 1080;
  W->DstRight = 1920;
  W->DstBottom = 1080;
  W->Pa = 0xDF409000ull;
  W->Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  W->BufW = 1920u;
  W->BufH = 1080u;
  W->ChromaOffset = 0x220000ull;
  W->Y2r = 1u;
  W->YuvCsc = RKG_DISP_CSC_BT709L;
}

// RGB 平面写进池的某一项（CLUSTER3 是线性 Cluster 13 笔，ESMART2 是 12 笔）。
static void
M34Rgb (const RKG_DISP_MPO_WIN *Item, RKG_DISP_MPO_WIN_IN *W)
{
  memset(W, 0, sizeof(*W));
  W->Window = Item->Win;
  W->Format = RKG_DISP_FMT_A8R8G8B8;
  W->YrgbId = Item->YrgbId;
  W->UvId = Item->UvId;
  W->Bus = Item->Bus;
  W->Encoding = RKG_DISP_MPO_WIRE_RGB;
  W->Pitch = 7680u;
  W->ScreenW = 1920u;
  W->ScreenH = 1080u;
  W->SrcRight = 1920;
  W->SrcBottom = 1080;
  W->DstRight = 1920;
  W->DstBottom = 1080;
  W->Pa = 0xe0000000ull;                        // [推断] 叠加平面还没在板上出现过，取段 2 内一个页对齐值
  W->Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  W->BufW = 1920u;
  W->BufH = 1080u;
}

// 写清单里落在 [Lo, Hi) 的笔数（与 M20 的 M20InBlock 同一个算法；本文件里叫另一个名字）
static uint32_t
M34InBlock (const RKG_DISP_MPO_FLIP *T, uint32_t Lo, uint32_t Hi)
{
  uint32_t i;
  uint32_t N = 0u;

  for (i = 0u; i < T->Count; i++) {
    if (T->W[i].Off >= Lo && T->W[i].Off < Hi) {
      N++;
    }
  }
  return N;
}

void
TestMpoYuvFlip (void)
{
  RKG_DISP_MPO_POOL       Pool;
  RKG_DISP_MPO_FLIP_IN    In;
  RKG_DISP_MPO_FLIP       Table;
  RKG_DISP_MPO_ASSIGN_IN  AsgIn;
  RKG_DISP_MPO_ASSIGN     Asg;
  uint64_t                Span = 0u;
  uint32_t                R;

  Section("DSP-MPO-YUV yuv flip");

  M34Base(&Pool, &In);
  Check(Pool.Planes == 3u && Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3 &&
            Pool.Overlay2.Win == RKG_DISP_WIN_ESMART2 && Pool.Desktop.Win == RKG_DISP_WIN_CLUSTER2,
        "port 0 pool as on the board: cluster2 desktop, cluster3 on layer 1, esmart2 on layer 2");
  Check(Pool.Overlay2.YrgbId == 0x0Cu && Pool.Overlay2.UvId == 0x0Du && Pool.Overlay2.Bus == 1u,
        "esmart2 reads with 0x%02X/0x%02X on bus %u (the board reading 0x0000D0C0)",
        Pool.Overlay2.YrgbId, Pool.Overlay2.UvId, Pool.Overlay2.Bus);

  // ---- 1. 单层 1 NV12：线性 YUV 只能进 Esmart，分派给 ESMART2。清单 1 + 14 + 桌面混合器 4 ----
  In.Layer = 1u;
  In.OverWin = RKG_DISP_WIN_ESMART2;
  In.OverMixerOff = Pool.Overlay2.MixerOff;     // ESMART2 在本口首槽：0，不经混合器
  M34Yuv(&Pool, &In.Over);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 19u && Table.OvPresent[0] == 1u && Table.OvIsCl[0] == 0u &&
            Table.OvWin[0] == RKG_DISP_WIN_ESMART2 && Table.OvMst[0] == 0xDF409000u,
        "layer 1 nv12 takes esmart2: ok, %u writes (1 desktop address + 14 esmart + 4 desktop mixer, no mixer of its "
        "own), mst 0x%08X", Table.Count, Table.OvMst[0]);
  Check(Table.W[0].Off == 0x1410u && Table.W[0].Val == 0xdf409000u,
        "write 0 is the desktop address at 0x%04X (cluster2 yrgb_mst)", Table.W[0].Off);
  Check(Table.W[1].Off == 0x1C34u && Table.W[1].Val == 0x00000000u && Table.W[2].Off == 0x1C38u &&
            Table.W[2].Val == 0x7FE17FEEu && Table.W[3].Off == 0x1C30u && Table.W[3].Val == 0x00005544u &&
            Table.W[4].Off == 0x1C04u && Table.W[4].Val == 0x0000D0C0u,
        "esmart2 yuv table: scl_factor 0x%08X, cbcr factor 0x%08X, scl_ctrl 0x%08X, ctrl1 0x%08X (0x0C/0x0D)",
        Table.W[1].Val, Table.W[2].Val, Table.W[3].Val, Table.W[4].Val);
  Check(Table.W[5].Off == 0x1C10u && Table.W[5].Mask == 0x00014F3Eu && Table.W[5].Val == 0x00010008u &&
            Table.W[6].Off == 0x1C1Cu && Table.W[6].Val == 0x02000200u,
        "format write 0x%08X (code 0x04, uv swap) and vir 0x%08X (luma and chroma stride 2048 / 4)",
        Table.W[5].Val, Table.W[6].Val);
  Check(Table.W[7].Off == 0x1C14u && Table.W[7].Val == 0xDF409000u && Table.W[8].Off == 0x1C18u &&
            Table.W[8].Val == 0xDF629000u,
        "luma 0x%08X, chroma 0x%08X = first address + chroma offset 0x220000 (yuv_expect A)", Table.W[7].Val,
        Table.W[8].Val);
  Check(Table.W[12].Off == 0x1C10u && Table.W[12].Mask == RKG_DISP_LAYER_WIN_EN &&
            Table.W[12].Val == RKG_DISP_LAYER_WIN_EN && Table.W[13].Off == 0x1C00u && Table.W[13].Val == 0x00000005u &&
            Table.W[14].Off == 0x1C08u && Table.W[14].Val == 0x00000002u,
        "win_en last, ctrl0 0x%08X (y2r 1, bt709l), axi_ctrl 0x%08X (bus 1)", Table.W[13].Val, Table.W[14].Val);
  Check(Table.W[15].Off == 0x6A0u && Table.W[15].Val == 0x00FF01A0u && Table.W[18].Off == 0x6ACu &&
            Table.W[18].Val == 0x00000074u,
        "the desktop mixer follows at 0x%03X (opaque values)", Table.W[15].Off);

  // ---- 2. 上一帧层 1 RGB 在 CLUSTER3，这一帧 NV12：分派让出 CLUSTER3，先关它的两笔再写 ESMART2 ----
  In.Layer = 1u;
  In.OverWin = RKG_DISP_WIN_ESMART2;
  In.CloseWin[0] = RKG_DISP_WIN_CLUSTER3;
  In.CloseOn = 1u;
  M34Yuv(&Pool, &In.Over);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 21u && Table.W[1].Off == 0x1600u &&
            Table.W[1].Mask == RKG_DISP_MPO_CL_ENABLE && Table.W[1].Val == 0u && Table.W[2].Off == 0x1700u &&
            Table.W[2].Val == 0u,
        "the layer moved off cluster3: %u writes, cluster3 closes first (0x%04X and 0x%04X), then the esmart table",
        Table.Count, Table.W[1].Off, Table.W[2].Off);
  Check(Table.W[3].Off == 0x1C34u && M34InBlock(&Table, 0x1600u, 0x1800u) == 2u,
        "after the two close writes the esmart2 table starts at 0x%04X; the cluster3 block has exactly the two close "
        "writes", Table.W[3].Off);

  // ---- 3. 再下一帧层 1 回到 CLUSTER3（线性 RGB 取缺省窗口）：先关 ESMART2 的两笔，再写 CLUSTER3 的 13 笔 ----
  In.OverWin = RKG_DISP_WIN_CLUSTER3;
  In.OverMixerOff = Pool.Overlay.MixerOff;
  In.CloseWin[0] = RKG_DISP_WIN_ESMART2;
  In.CloseOn = 1u;
  M34Rgb(&Pool.Overlay, &In.Over);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 28u && Table.W[1].Off == 0x1C10u &&
            Table.W[1].Mask == 0x00010001u && Table.W[1].Val == 0u && Table.W[2].Off == 0x1C00u &&
            Table.W[2].Mask == 0x00000001u,
        "the layer moved back to cluster3: %u writes, esmart2 closes first (region0_ctrl 0x%08X, ctrl0 0x%08X)",
        Table.Count, Table.W[1].Mask, Table.W[2].Mask);
  Check(Table.W[3].Off == 0x1600u && Table.W[3].Mask == 0x00000E3Eu && Table.OvIsCl[0] == 1u &&
            M34InBlock(&Table, 0x1C00u, 0x1E00u) == 2u,
        "then the cluster3 table (win_ctrl0 at 0x%04X) and the two esmart2 close writes: no yuv write is left",
        Table.W[3].Off);

  // ---- 4. 层 1 AFBC 没列出（留在 CLUSTER3），这一帧只列层 2 的 NV12：CLUSTER3 一笔不写 ----
  M34Base(&Pool, &In);
  In.Layer2 = 2u;
  In.Over2Win = RKG_DISP_WIN_ESMART2;
  In.Over2MixerOff = Pool.Overlay2.MixerOff;
  M34Yuv(&Pool, &In.Over2);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 19u && Table.OvPresent[0] == 0u && Table.OvPresent[1] == 1u &&
            Table.OvWin[1] == RKG_DISP_WIN_ESMART2 && M34InBlock(&Table, 0x1600u, 0x1800u) == 0u,
        "layer 2 nv12 on esmart2 while layer 1 stays on cluster3: %u writes, nothing written to the cluster3 block",
        Table.Count);

  // ---- 5. 分派拒绝的那一组：层 1 NV12 没列出而开着在 ESMART2，这一帧列层 2 的 RGB ----
  // 翻页的准备按记录交状态；分派拒了就不排表（RkgDispMpoFlipPrepare 在排表之前返回），这里只核分派的结论与原文。
  memset(&AsgIn, 0, sizeof(AsgIn));
  memset(&Asg, 0, sizeof(Asg));
  AsgIn.Pool = &Pool;
  AsgIn.Layer[0].State = RKG_DISP_MPO_AS_OPEN;
  AsgIn.Layer[0].Need = RKG_DISP_MPO_NEED_ESMART;
  AsgIn.Layer[0].WasWin = RKG_DISP_WIN_ESMART2;
  AsgIn.Layer[0].WasOn = 1u;                     // 记录里这一层有窗口（编号 0 是 CLUSTER0，有没有看这一位）
  AsgIn.Layer[1].State = RKG_DISP_MPO_AS_ON;
  AsgIn.Layer[1].Need = RKG_DISP_MPO_NEED_ANY;
  R = RkgDispCalcMpoAssign(&AsgIn, &Asg);
  Check(R == RKG_DISP_MPO_AS_ORDER && Asg.Layer == 1u &&
            strcmp(Asg.Why, "layer 1 is not in this call and sits on ESMART2; the layer order needs it on CLUSTER3") == 0,
        "layer 1 open on esmart2 while only layer 2 is listed: the assignment rejects (%s); the flip writes nothing",
        Asg.Why);

  // ---- 6. 层 1 NV12 在 ESMART2，这一帧列层 1 关、层 2 RGB：ESMART2 直接改写，不先关 ----
  M34Base(&Pool, &In);
  In.CloseMask = 1u;                            // 提了而关着：层 1
  In.Layer2 = 2u;
  In.Over2Win = RKG_DISP_WIN_ESMART2;
  In.Over2MixerOff = Pool.Overlay2.MixerOff;
  M34Rgb(&Pool.Overlay2, &In.Over2);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 17u && Table.OvClose[0] == 1u && Table.OvPresent[1] == 1u &&
            Table.OvWin[1] == RKG_DISP_WIN_ESMART2 && Table.W[1].Off == 0x1C34u && Table.W[4].Off == 0x1C10u &&
            Table.W[4].Mask == 0x00014F3Eu && Table.W[10].Off == 0x1C10u &&
            Table.W[10].Mask == RKG_DISP_LAYER_WIN_EN,
        "layer 1 off and layer 2 rgb on the same esmart2: %u writes, the window is rewritten (region0_ctrl format "
        "0x%08X then win_en), not closed first", Table.Count, Table.W[4].Mask);

  // ---- 7. 层 1 提了而关着、没有别的层：只关窗口的一笔（没有层落在叠加窗口上），关窗笔加桌面混合器 ----
  M34Base(&Pool, &In);
  In.CloseMask = 1u;
  In.CloseWin[0] = RKG_DISP_WIN_ESMART2;
  In.CloseOn = 1u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 7u && Table.OvClose[0] == 1u && Table.OvPresent[0] == 0u &&
            Table.W[1].Off == 0x1C10u && Table.W[1].Mask == 0x00010001u && Table.W[2].Off == 0x1C00u &&
            Table.W[3].Off == 0x6A0u,
        "a close-only flip (no layer lands on an overlay window): %u writes, esmart2 closes at 0x%04X and 0x%04X, "
        "then the desktop mixer", Table.Count, Table.W[1].Off, Table.W[2].Off);
  // 同一个窗口既分给开着的一层又要关：拒（分派不会给出这种组合，表函数再核一次）
  M34Base(&Pool, &In);
  In.Layer = 1u;
  In.OverWin = RKG_DISP_WIN_ESMART2;
  M34Yuv(&Pool, &In.Over);
  In.CloseWin[0] = RKG_DISP_WIN_ESMART2;
  In.CloseOn = 1u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_LAYER && Table.Count == 0u,
        "esmart2 both carries layer 1 and sits in the close list: rejected (%s), %u writes",
        RkgDispCalcMpoFlipName(R), Table.Count);

  // ---- 8. 整块长度：NV12 解码表面 1920×1080 的 3334144 字节（色度起点 0x220000 加色度平面） ----
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_NV12, RKG_DISP_MPO_LAYOUT_LINEAR, 2048u, 1080u, 0x220000ull, &Span) ==
                1u &&
            Span == 3334144ull,
        "the decoder surface spans %llu bytes (chroma offset 0x220000 + 540 chroma rows of 2048): the flip checks the "
        "segment against this length", (unsigned long long)Span);
}

// =====================================================================================================================
// DSP-MPO-FILT scl filter：能力位、滤波选择与两类窗口的滤波位
// =====================================================================================================================
// 期望值按 docs/display/mpo/filter/design.md 的规则由下面的输入推出。
// 几何取三组真实输入：探针 -mpo -scaled 的 480×270 -> 960×540（交换链是窗口的一半）、YUV 平面的 A/B/C
// 三组、开发板实测的叠加平面（层 1、src 0,0,960,540、StretchQuality 2，第一个口在 CLUSTER3，1:1 与目标放大 2 倍）
// 与层 0 的桌面 1280×720 -> 1920×1080（虚拟模式下系统让平面 0 自己放大）。
void
TestMpoSclFilter (void)
{
  static const uint32_t Modes[3] = { RKG_DISP_SCALE_MODE_NONE, RKG_DISP_SCALE_MODE_UP, RKG_DISP_SCALE_MODE_DOWN };
  static const uint32_t Quals[3] = { 0u, RKG_DISP_MPO_SQ_BILINEAR, RKG_DISP_MPO_SQ_HIGH };
  RKG_DISP_MPO_CAPS            Caps;
  RKG_DISP_MPO_WIN_IN          In;
  RKG_DISP_MPO_WIN_IN          ChkWin;
  RKG_DISP_MPO_WIN_IN          FlipWin;
  RKG_DISP_MPO_WIN_PLAN        Up1;
  RKG_DISP_MPO_WIN_PLAN        Up2;
  RKG_DISP_MPO_CL_IN           Cl;
  RKG_DISP_MPO_CL_PLAN         ClPlan;
  RKG_DISP_MPO_POOL            Pool;
  RKG_DISP_MPO_POOL_IN         PoolIn;
  RKG_DISP_MPO_CHECK3_IN       ChkIn;
  RKG_DISP_MPO_CHECK3          ChkOut;
  RKG_DISP_MPO_PLANE_IN        Plane;
  RKG_DISP_MPO_PLANE_IN        Planes[2];
  RKG_DISP_MPO_WIN             Item;
  RKG_DISP_MPO_LAYER0_GEOM     L0;
  RKG_DISP_MPO_LAYER0_TABLE_IN Tin;
  RKG_DISP_MPO_OV_PLAN         LPlan;
  RKG_DISP_WIN_GEOM            Geom;
  RKG_DISP_WIN_WRITE           Copy[RKG_DISP_LAYER_WRITES];
  uint32_t                     LKind;
  uint32_t                     LField;
  int32_t                      LValue;
  uint32_t                     M;
  uint32_t                     H;
  uint32_t                     Q;
  uint32_t                     I;
  uint32_t                     N;
  uint32_t                     Bad;
  uint32_t                     R;
  uint32_t                     Val;
  uint32_t                     Mask;
  uint32_t                     Reg;

  Section("DSP-MPO-FILT scl filter");

  // ---- 滤波选择：模式 0、1、2 × 横向、竖向 × 拉伸质量 0、1、2 共 18 格 ----
  // 只有"放大、横向、拉伸质量 2"一格回 2（双三次），其余 17 格回 1（双线性）。
  Bad = 0u;
  for (M = 0u; M < 3u; M++) {
    for (H = 0u; H < 2u; H++) {
      for (Q = 0u; Q < 3u; Q++) {
        R = RkgDispCalcMpoSclFilter(Modes[M], H, Quals[Q]);
        Bad += (R == (((Modes[M] == RKG_DISP_SCALE_MODE_UP) && (H == 1u) &&
                       (Quals[Q] == RKG_DISP_MPO_SQ_HIGH)) ? 2u : 1u))
                   ? 0u
                   : 1u;
      }
    }
  }
  Check(Bad == 0u, "18 cells (mode none/up/down x horizontal/vertical x quality 0/1/2): only mode up, horizontal, "
        "quality 2 gives 2, the other 17 give 1 (%u wrong)", Bad);

  // ---- 能力位：报双线性的分支同时报高于双线性的滤波 ----
  R = RkgDispCalcMpoCaps(0u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 0u && Caps.Caps == 0u && Caps.MaxStretchBits == 0u &&
            Caps.MaxShrinkBits == 0u,
        "caps for 0 planes: every field 0 (no plane, no filter at all)");
  R = RkgDispCalcMpoCaps(1u, RKG_DISP_WIN_CLUSTER2, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 1u && Caps.Caps == 0x000000D0u &&
            Caps.MaxStretchBits == RKG_DISP_MPO_STRETCH_4_BITS,
        "caps for 1 plane on the cluster2 desktop: %u plane(s), caps 0x%08X (stretch rgb, bilinear, high filter), "
        "stretch 4.0", Caps.MaxPlanes, Caps.Caps);
  R = RkgDispCalcMpoCaps(1u, RKG_DISP_WIN_ESMART2, 0u, &Caps);
  Check(R == 1u && Caps.Caps == 0x000000D0u && Caps.MaxStretchBits == RKG_DISP_MPO_STRETCH_8_BITS,
        "caps for 1 plane on the esmart2 desktop: caps 0x%08X, stretch 8.0", Caps.Caps);
  R = RkgDispCalcMpoCaps(1u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.Caps == 0x000000D0u && Caps.MaxStretchBits == RKG_DISP_MPO_SHRINK_1_BITS,
        "caps for 1 plane with the port unknown: caps 0x%08X, stretch 1.0", Caps.Caps);
  R = RkgDispCalcMpoCaps(2u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 2u && Caps.MaxRgbPlanes == 2u && Caps.MaxYuvPlanes == 0u &&
            Caps.Caps == 0x000000D4u && Caps.MaxStretchBits == RKG_DISP_MPO_STRETCH_8_BITS,
        "caps for 2 planes: %u plane(s), %u rgb, %u yuv, caps 0x%08X", Caps.MaxPlanes, Caps.MaxRgbPlanes,
        Caps.MaxYuvPlanes, Caps.Caps);
  R = RkgDispCalcMpoCaps(2u, 0u, 1u, &Caps);
  Check(R == 1u && Caps.MaxYuvPlanes == 1u && Caps.Caps == 0x000000F4u,
        "caps for 2 planes with one esmart overlay window: %u yuv plane(s), caps 0x%08X (stretch yuv added)",
        Caps.MaxYuvPlanes, Caps.Caps);
  R = RkgDispCalcMpoCaps(3u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 3u && Caps.MaxRgbPlanes == 3u && Caps.MaxYuvPlanes == 0u &&
            Caps.Caps == 0x000000D4u,
        "caps for 3 planes: %u plane(s), %u rgb, caps 0x%08X", Caps.MaxPlanes, Caps.MaxRgbPlanes, Caps.Caps);
  R = RkgDispCalcMpoCaps(3u, 0u, 2u, &Caps);
  Check(R == 1u && Caps.MaxYuvPlanes == 2u && Caps.Caps == 0x000000F4u,
        "caps for 3 planes with two esmart overlay windows: %u yuv plane(s), caps 0x%08X", Caps.MaxYuvPlanes,
        Caps.Caps);

  // ---- Esmart RGB：480×270 -> 960×540，拉伸质量 2 与 1 各一次，其余各笔逐笔相同 ----
  WinBase(&In);
  In.Pitch = 1920u;                               // 480 × 4 字节
  In.BufW = 480u;
  In.BufH = 270u;
  In.SrcRight = 480;
  In.SrcBottom = 270;
  In.DstRight = 960;
  In.DstBottom = 540;
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoWindowWrites(&In, &Up2);
  In.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  Check(R == RKG_DISP_MPO_WIN_OK && RkgDispCalcMpoWindowWrites(&In, &Up1) == RKG_DISP_MPO_WIN_OK &&
            Up2.W[1].Mask == 0x000FFFFFu && Up2.W[1].Val == 0x00000059u && Up1.W[1].Val == 0x00000055u,
        "480x270 -> 960x540: scl_ctrl 0x%02X at quality 2 (horizontal up bicubic, vertical up bilinear), 0x%02X at "
        "quality 1, mask 0x%08X",
        Up2.W[1].Val, Up1.W[1].Val, Up2.W[1].Mask);
  Bad = 0u;
  for (I = 0u; I < RKG_DISP_MPO_WIN_WRITES; I++) {
    if (I != 1u) {
      Bad += ((Up2.W[I].Off == Up1.W[I].Off) && (Up2.W[I].Mask == Up1.W[I].Mask) && (Up2.W[I].Val == Up1.W[I].Val))
                 ? 0u
                 : 1u;
    }
  }
  Check(Bad == 0u, "480x270 -> 960x540: the other %u writes are the same at quality 1 and 2 (%u differ)",
        RKG_DISP_MPO_WIN_WRITES - 1u, Bad);

  // ---- Esmart RGB 单轴放大与 1:1，拉伸质量 2：只有横向放大写双三次 ----
  WinBase(&In);
  In.Pitch = 5120u;                               // 1280 × 4 字节
  In.BufW = 1280u;
  In.BufH = 1080u;
  In.SrcRight = 1280;
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  Check(R == RKG_DISP_MPO_WIN_OK && Up1.W[1].Val == 0x00000049u,
        "horizontal 1280 -> 1920 only: scl_ctrl 0x%02X (horizontal up bicubic, vertical 1:1 bilinear)", Up1.W[1].Val);
  WinBase(&In);
  In.BufH = 720u;
  In.SrcBottom = 720;
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  Check(R == RKG_DISP_MPO_WIN_OK && Up1.W[1].Val == 0x00000054u,
        "vertical 720 -> 1080 only: scl_ctrl 0x%02X (vertical up stays bilinear)", Up1.W[1].Val);
  WinBase(&In);
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  Check(R == RKG_DISP_MPO_WIN_OK && Up1.W[1].Val == 0x00000044u,
        "1:1 1920x1080 at quality 2: scl_ctrl 0x%02X (no scaling, both axes bilinear)", Up1.W[1].Val);

  // ---- Esmart YUV：YUV 平面的三组原样输入（A 1:1、B 放大、C 打包格式），各以拉伸质量 1 与 2 ----
  // A：NV12 1920×1080 1:1，色度一组 2 倍放大
  YuvWinBase(&In);
  In.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Check(R == RKG_DISP_MPO_WIN_OK && RkgDispCalcMpoWindowWrites(&In, &Up2) == RKG_DISP_MPO_WIN_OK &&
            Up1.W[2].Val == 0x00005544u && Up2.W[2].Val == 0x00005944u,
        "A nv12 1:1 1920x1080: scl_ctrl 0x%08X at quality 1, 0x%08X at quality 2 (chroma horizontal up bicubic)",
        Up1.W[2].Val, Up2.W[2].Val);
  // B：NV12 1280×720 放大到 1920×1080
  YuvWinBase(&In);
  In.Window = RKG_DISP_WIN_ESMART2;
  In.YrgbId = 0x0Cu;
  In.UvId = 0x0Du;
  In.Bus = 1u;
  In.YuvCsc = RKG_DISP_CSC_BT601L;
  In.Pitch = 1280u;
  In.ChromaOffset = 0xE1000ull;
  In.Pa = 0xE0000000ull;
  In.SrcRight = 1280;
  In.SrcBottom = 720;
  In.DstRight = 1920;
  In.DstBottom = 1080;
  In.BufW = 1280u;
  In.BufH = 720u;
  In.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Check(R == RKG_DISP_MPO_WIN_OK && RkgDispCalcMpoWindowWrites(&In, &Up2) == RKG_DISP_MPO_WIN_OK &&
            Up1.W[2].Val == 0x00005555u && Up2.W[2].Val == 0x00005959u,
        "B nv12 1280x720 -> 1920x1080: scl_ctrl 0x%08X at quality 1, 0x%08X at quality 2 (brightness both axes and "
        "chroma horizontal up bicubic)", Up1.W[2].Val, Up2.W[2].Val);
  // C：YUY2 1920×1080 1:1
  YuvWinBase(&In);
  In.Window = RKG_DISP_WIN_ESMART2;
  In.YrgbId = 0x0Cu;
  In.UvId = 0x0Du;
  In.Bus = 1u;
  In.Format = RKG_DISP_MPO_FMT_YUY2;
  In.Pitch = 3840u;
  In.ChromaOffset = 0u;
  In.Pa = 0xE0000000ull;
  In.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Check(R == RKG_DISP_MPO_WIN_OK && RkgDispCalcMpoWindowWrites(&In, &Up2) == RKG_DISP_MPO_WIN_OK &&
            Up1.W[2].Val == 0x00004544u && Up2.W[2].Val == 0x00004944u,
        "C yuy2 1:1 1920x1080: scl_ctrl 0x%08X at quality 1, 0x%08X at quality 2",
        Up1.W[2].Val, Up2.W[2].Val);

  // ---- Cluster：开发板实测的叠加平面（层 1、src 0,0,960,540、StretchQuality 2、CLUSTER3），1:1 与目标放大 2 倍 ----
  ClBase(&Cl, RKG_DISP_WIN_CLUSTER3);
  Cl.YrgbId = 0x06u;                              // CLUSTER3 的读通道号（池的读通道号表）
  Cl.UvId = 0x07u;
  Cl.Pitch = 3840u;                               // 960 × 4 字节
  Cl.SrcRight = 960;
  Cl.SrcBottom = 540;
  Cl.DstLeft = 480;
  Cl.DstTop = 270;
  Cl.DstRight = 1440;
  Cl.DstBottom = 810;
  R = RkgDispCalcMpoClusterOpenWrites(&Cl, &ClPlan);
  Check(R == RKG_DISP_MPO_CL_OK && ClPlan.W[1].Off == 0x1604u && ClPlan.W[1].Mask == 0x3000F00Cu &&
            ClPlan.W[1].Val == 0x00000000u && (ClPlan.W[1].Val & RKG_DISP_MPO_CL_CTRL1_BIC_COE) == 0u,
        "board overlay 960x540 at (480,270) 1:1: ctrl1 mask 0x%08X value 0x%08X (modes none, bic_coe_sel 0)",
        ClPlan.W[1].Mask, ClPlan.W[1].Val);
  Cl.DstLeft = 0;
  Cl.DstTop = 0;
  Cl.DstRight = 1920;
  Cl.DstBottom = 1080;
  R = RkgDispCalcMpoClusterOpenWrites(&Cl, &ClPlan);
  Check(R == RKG_DISP_MPO_CL_OK && ClPlan.W[1].Mask == 0x3000F00Cu && ClPlan.W[1].Val == 0x00005000u &&
            (ClPlan.W[1].Val & RKG_DISP_MPO_CL_CTRL1_BIC_COE) == 0u,
        "the same plane 960x540 -> 1920x1080: ctrl1 0x%08X (both axes up; horizontal up is fixed bicubic in hardware, "
        "bic_coe_sel 0)", ClPlan.W[1].Val);

  // ---- 读改写：寄存器现值带着系数位（0x0C）或 GT2（0x10000000）时，按新掩码合成后都被清掉 ----
  Bad = 0u;
  for (I = 0u; I < 2u; I++) {
    static const uint32_t Before[2] = { 0x0000000Cu, 0x1000500Cu };

    Reg = (Before[I] & ~0x3000F00Cu) | (0x00005000u & 0x3000F00Cu);
    Bad += (Reg == 0x00005000u) ? 0u : 1u;
  }
  Check(Bad == 0u, "read-modify-write over ctrl1 0x0000000C and 0x1000500C with mask 0x3000F00C: both end at "
        "0x00005000 (bic_coe_sel and gt2 cleared)");

  // ---- 核对试算与翻页排表：同一个 ESMART0 平面（NV12 1280×720 -> 1920×1080、拉伸质量 2）两次的 SCL_CTRL 相同 ----
  memset(&Plane, 0, sizeof(Plane));
  Plane.LayerIndex = 1u;
  Plane.Window = RKG_DISP_WIN_ESMART0;
  Plane.Enabled = 1u;
  Plane.Format = RKG_DISP_MPO_FMT_NV12;
  Plane.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  Plane.AllocWidth = 1280u;
  Plane.AllocHeight = 720u;
  Plane.Pitch = 1280u;
  Plane.ChromaOffset = 0xE1000ull;
  Plane.SegScannable = 1u;
  Plane.SrcRight = 1280;
  Plane.SrcBottom = 720;
  Plane.DstRight = 1920;
  Plane.DstBottom = 1080;
  Plane.Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  Plane.ColorSpace = 8u;
  Plane.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Plane.SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED;
  memset(&Item, 0, sizeof(Item));
  Item.Win = RKG_DISP_WIN_ESMART0;
  Item.YrgbId = 0x0Au;
  Item.UvId = 0x0Bu;
  Item.Bus = 0u;
  // 核对一侧用占位地址（RKG_DISP_MPO_CHECK_PA），翻页一侧用真实地址；两处之后补的 YUV 三项相同
  RkgDispCalcMpoPlaneWinIn(&Plane, &Item, 1920u, 1080u, RKG_DISP_MPO_CHECK_PA, RKG_DISP_MPO_WIRE_RGB, 0u, &ChkWin);
  ChkWin.ChromaOffset = Plane.ChromaOffset;
  ChkWin.Y2r = 1u;
  ChkWin.YuvCsc = RKG_DISP_CSC_BT709L;
  RkgDispCalcMpoPlaneWinIn(&Plane, &Item, 1920u, 1080u, 0xE0000000ull, RKG_DISP_MPO_WIRE_RGB, 0u, &FlipWin);
  FlipWin.ChromaOffset = Plane.ChromaOffset;
  FlipWin.Y2r = 1u;
  FlipWin.YuvCsc = RKG_DISP_CSC_BT709L;
  R = RkgDispCalcMpoWindowWrites(&ChkWin, &Up1);
  Check(R == RKG_DISP_MPO_WIN_OK && RkgDispCalcMpoWindowWrites(&FlipWin, &Up2) == RKG_DISP_MPO_WIN_OK &&
            ChkWin.StretchQuality == RKG_DISP_MPO_SQ_HIGH && FlipWin.StretchQuality == ChkWin.StretchQuality &&
            Up1.SclCtrl == 0x00005959u && Up2.SclCtrl == Up1.SclCtrl,
        "check trial (placeholder address) and flip (real address) on the same plane: stretch %u in both inputs, "
        "scl_ctrl 0x%08X in both", ChkWin.StretchQuality, Up1.SclCtrl);

  // ---- 层 0 的 Esmart 桌面：ESMART2、1280×720 -> 1920×1080，拉伸质量 2 与 1；复制第二个口的同一缩放不填滤波 ----
  memset(&Plane, 0, sizeof(Plane));
  Plane.LayerIndex = 0u;
  Plane.Window = RKG_DISP_WIN_ESMART2;
  Plane.Enabled = 1u;
  Plane.Format = RKG_DISP_FMT_A8R8G8B8;
  Plane.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  Plane.AllocWidth = 1280u;
  Plane.AllocHeight = 720u;
  Plane.Pitch = 5120u;
  Plane.SrcRight = 1280;
  Plane.SrcBottom = 720;
  Plane.DstRight = 1920;
  Plane.DstBottom = 1080;
  Plane.Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  Plane.ColorSpace = RKG_DISP_MPO_CS_RGB_FULL_G22_P709;
  Plane.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Plane.SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_DEFAULT;
  RkgDispCalcMpoLayer0Geom(&Plane, NULL, 1920u, 1080u, &L0);
  memset(&Tin, 0, sizeof(Tin));
  Tin.Window = RKG_DISP_WIN_ESMART2;
  Tin.Format = Plane.Format;
  Tin.Layout = Plane.Layout;
  Tin.BufW = Plane.AllocWidth;
  Tin.BufH = Plane.AllocHeight;
  Tin.Pitch = Plane.Pitch;
  Tin.Pa = RKG_DISP_MPO_CHECK_PA;
  Tin.SysStatus0 = 0u;
  Tin.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Tin.L0 = &L0;
  Val = 0xFFFFFFFFu;
  Mask = 0u;
  N = 0u;
  R = RkgDispMpoLayer0Table(&Tin, &LPlan, &LKind, &LField, &LValue);
  for (I = 0u; I < LPlan.E.Writes; I++) {
    if (LPlan.E.W[I].Off == 0x1C30u) {
      Val = LPlan.E.W[I].Val;
      Mask = LPlan.E.W[I].Mask;
      N++;
    }
  }
  Check(R == RKG_DISP_MPO_FL_OK && LKind == RKG_DISP_MPO_KIND_ESMART && N == 1u && Val == 0x00000059u &&
            Mask == RKG_DISP_LAYER_SCL_CTRL_MASK,
        "layer 0 esmart2 1280x720 -> 1920x1080 at quality 2: scl_ctrl 0x%02X, mask 0x%02X (%u write(s) at 0x1C30)",
        Val, Mask, N);
  // 复合几何带上层 0 平面的拉伸质量：翻页一侧按它与核对调同一个滤波函数（RkgDispCalcMpoSclFilter），
  // 桌面写表得到的 SCL_CTRL 与核对试算的值相同（开发板实测的层 0 平面：源 1280×720 → 1920×1080、拉伸质量 2）
  Check(L0.StretchQuality == RKG_DISP_MPO_SQ_HIGH && L0.ModeX == RKG_DISP_SCALE_MODE_UP &&
            RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality) == 2u,
        "the layer 0 geometry at quality 2 carries %u, horizontal mode %u, filter code %u (want 2)",
        L0.StretchQuality, L0.ModeX, RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality));
  RkgDispCalcMpoLayer0WinIn(&L0, Plane.Format, Plane.Pitch, &Geom, NULL, NULL);
  N = RkgDispCalcLayerWindowWritesFilter(RKG_DISP_WIN_ESMART2, 0x10000000ull, &Geom,
                                         RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality), Copy,
                                         RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && Copy[1].Off == 0x1C30u && Copy[1].Val == Val,
        "the flip side table on the same layer 0 geometry at quality 2: scl_ctrl 0x%02X (the check trial wrote 0x%02X)",
        Copy[1].Val, Val);
  Tin.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  R = RkgDispMpoLayer0Table(&Tin, &LPlan, &LKind, &LField, &LValue);
  Val = 0xFFFFFFFFu;
  for (I = 0u; I < LPlan.E.Writes; I++) {
    if (LPlan.E.W[I].Off == 0x1C30u) {
      Val = LPlan.E.W[I].Val;
    }
  }
  Check(R == RKG_DISP_MPO_FL_OK && Val == 0x00000055u,
        "the same layer 0 at quality 1: scl_ctrl 0x%02X (bilinear)", Val);
  // 质量 1 的复合几何带 1，翻页一侧的滤波码是 1：两处都是双线性
  Plane.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  RkgDispCalcMpoLayer0Geom(&Plane, NULL, 1920u, 1080u, &L0);
  Check(L0.StretchQuality == RKG_DISP_MPO_SQ_BILINEAR &&
            RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality) == 1u,
        "the same layer 0 plane at quality 1: geometry carries %u, filter code %u", L0.StretchQuality,
        RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality));
  RkgDispCalcMpoLayer0WinIn(&L0, Plane.Format, Plane.Pitch, &Geom, NULL, NULL);
  N = RkgDispCalcLayerWindowWritesFilter(RKG_DISP_WIN_ESMART2, 0x10000000ull, &Geom,
                                         RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality), Copy,
                                         RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && Copy[1].Off == 0x1C30u && Copy[1].Val == Val,
        "the flip side table on the same layer 0 geometry at quality 1: scl_ctrl 0x%02X (the check trial wrote 0x%02X)",
        Copy[1].Val, Val);
  // 复制第二个口的同一缩放走 RkgDispCalcLayerWindowWrites（不填横向滤波）：仍是双线性，与改动前相同
  RkgDispCalcMpoLayer0WinIn(&L0, Plane.Format, Plane.Pitch, &Geom, NULL, NULL);
  N = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART2, 0x10000000ull, &Geom, Copy, RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && Copy[1].Off == 0x1C30u && Copy[1].Val == 0x00000055u &&
            Copy[1].Mask == RKG_DISP_LAYER_SCL_CTRL_MASK,
        "the copy path (no filter argument) on the same geometry: scl_ctrl 0x%02X, mask 0x%02X", Copy[1].Val,
        Copy[1].Mask);

  // ---- 枚举的未定值：拉伸质量 0 在 1:1 下写 0x44；0xFFFFFFFF 核对拒，字段与取值与改动前相同 ----
  WinBase(&In);
  In.StretchQuality = 0u;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  Check(R == RKG_DISP_MPO_WIN_OK && Up1.W[1].Val == 0x00000044u,
        "1:1 at stretch quality 0 (the enum's unset value): scl_ctrl 0x%02X, written and accepted", Up1.W[1].Val);
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_P0_CL2;
  PoolIn.PortSel = MPO_PS_A;
  PoolIn.Port = RKG_DISP_PORT0;
  PoolIn.Mpo = 1u;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  (void)RkgDispCalcMpoPool(&PoolIn, &Pool);
  M33Base(&ChkIn, Planes, &Pool);
  Planes[1].Window = Pool.Overlay2.Win;
  Planes[1].StretchQuality = 0xFFFFFFFFu;
  R = RkgDispCalcMpoCheck3(&ChkIn, &ChkOut);
  Check(R == RKG_DISP_MPO_CHK_REJECT && ChkOut.Plane == 1u && ChkOut.Field == RKG_DISP_MPO_F_STRETCH &&
            ChkOut.Value == 0xFFFFFFFFu && ChkOut.SrcW == 1920u && ChkOut.SrcH == 1080u && ChkOut.DstW == 1920u &&
            ChkOut.DstH == 1080u,
        "stretch quality 0xFFFFFFFF (outside the enum): rejected at plane %u, field %s, value 0x%08X, src %ux%u "
        "dst %ux%u", ChkOut.Plane, RkgDispCalcMpoFieldName(ChkOut.Field), ChkOut.Value, ChkOut.SrcW, ChkOut.SrcH,
        ChkOut.DstW, ChkOut.DstH);
}

// =====================================================================================================================
// DSP-MPO-FILT scl flip chain：开发板第二个口的 NV12 叠加平面按翻页的纯函数链算 ESMART0 的 SCL_CTRL
// =====================================================================================================================
// 链与翻页一侧（RkgDispMpoFlipPrepare）相同：平面属性搬进纯结构（照 RkgDispMpoPlaneFromAttr 的填法）→
// RkgDispCalcMpoOverlayPath → RkgDispCalcMpoAssign → RkgDispCalcMpoPlaneWinIn → RkgDispCalcMpoYuvCsc →
// RkgDispCalcMpoFlipTable，取清单里写 ESMART0 +0x30（0x1830）的那一笔。
// 开发板实测输入：层序 0x76543120、归属 0xA5A47730，CLUSTER1 桌面、ESMART0 叠加；屏 1920×1080；
// 放大一例 NV12 480×270、行距 512、色度起点 0x21C00、亮度 0x43786000，目标 480,270,1440,810；
// 1:1 一例 NV12 960×540、行距 1024、色度起点 0x87000、亮度 0x437EC000，目标同上；ColorSpaceType 8。
// 稳态的翻页只提层 1（1 个平面，桌面地址不换），开窗那一次提层 0 与层 1（2 个平面），两种都核。
// 搬进纯结构之后与驱动一样经 RkgDispCalcMpoFlipQuality 换算拉伸质量。开发板实测：系统翻页给的拉伸质量是 0。
// 期望值按 docs/display/mpo/filter/testing.md 的期望表：拉伸质量 2 与 0 为 0x5959 / 0x5944，1 为 0x5555 / 0x5544。
static uint32_t
SclChainFlip (const RKG_DISP_MPO_POOL *Pool, int32_t SrcW, int32_t SrcH, uint32_t Pitch, uint64_t Chroma, uint64_t Pa,
              uint32_t Quality, uint32_t Planes, uint64_t DeskPa, uint32_t *Mask, uint32_t *Win)
{
  static RKG_DISP_MPO_FLIP    Table;
  static RKG_DISP_MPO_FLIP_IN Fin;
  RKG_DISP_MPO_PLANE_IN       Pl;
  RKG_DISP_MPO_PLANE_IN       Mapped;
  RKG_DISP_MPO_ASSIGN_IN      AsgIn;
  RKG_DISP_MPO_ASSIGN         Asg;
  RKG_DISP_MPO_YUV_CSC_IN     CscIn;
  RKG_DISP_MPO_YUV_CSC        CscOut;
  uint32_t                    ScreenW = 0u;
  uint32_t                    ScreenH = 0u;
  uint32_t                    Val = 0xFFFFFFFFu;
  uint32_t                    I;

  *Mask = 0u;
  *Win = 0u;
  memset(&Pl, 0, sizeof(Pl));
  Pl.LayerIndex = 1u;
  Pl.Enabled = 1u;
  Pl.Format = RKG_DISP_MPO_FMT_NV12;
  Pl.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  Pl.AllocWidth = (uint32_t)SrcW;
  Pl.AllocHeight = (uint32_t)SrcH;
  Pl.Pitch = Pitch;
  Pl.ChromaOffset = Chroma;
  Pl.SegScannable = 1u;
  Pl.SrcRight = SrcW;
  Pl.SrcBottom = SrcH;
  Pl.DstLeft = 480;
  Pl.DstTop = 270;
  Pl.DstRight = 1440;
  Pl.DstBottom = 810;
  Pl.Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  Pl.ColorSpace = 8u;
  Pl.StretchQuality = RkgDispCalcMpoFlipQuality(Quality);
  if (RkgDispCalcMpoOverlayPath(&Pl, NULL, 1920u, 1080u, &Mapped, &ScreenW, &ScreenH) != RKG_DISP_MPO_PATH_OK) {
    return Val;
  }
  memset(&AsgIn, 0, sizeof(AsgIn));
  AsgIn.Pool = Pool;
  AsgIn.Layer[0].State = RKG_DISP_MPO_AS_ON;
  AsgIn.Layer[0].Need = RkgDispCalcMpoPlaneNeed(Mapped.Format, Mapped.Layout);
  if (RkgDispCalcMpoAssign(&AsgIn, &Asg) != RKG_DISP_MPO_AS_OK) {
    return Val;
  }
  memset(&Fin, 0, sizeof(Fin));
  Fin.Port = RKG_DISP_PORT1;
  Fin.Planes = Planes;
  Fin.MaxPlanes = Pool->Planes;
  Fin.PoolPlanes = Pool->Planes;
  Fin.Layer = 1u;
  Fin.DeskWin = Pool->Desktop.Win;
  Fin.OverWin = Asg.Win[0];
  Fin.OverMixerOff = Asg.Item[0].MixerOff;
  Fin.DeskMixerOff = Pool->Desktop.MixerOff;
  Fin.DeskBlend = RKG_DISP_MPO_BLEND_ALPHA;
  Fin.ScreenW = ScreenW;
  Fin.ScreenH = ScreenH;
  Fin.DeskPa = DeskPa;
  Fin.SysStatus0 = 0x00001002u;
  Mapped.Window = Asg.Win[0];
  RkgDispCalcMpoPlaneWinIn(&Mapped, &Asg.Item[0], ScreenW, ScreenH, Pa, RKG_DISP_MPO_WIRE_RGB, 0u, &Fin.Over);
  memset(&CscIn, 0, sizeof(CscIn));
  memset(&CscOut, 0, sizeof(CscOut));
  CscIn.ColorSpace = Mapped.ColorSpace;
  CscIn.OutputColorSpace = 0u;
  CscIn.Encoding = RKG_DISP_MPO_WIRE_RGB;
  CscIn.WireCsc = 0u;
  if (RkgDispCalcMpoYuvCsc(&CscIn, &CscOut) != RKG_DISP_MPO_YUV_OK) {
    return Val;
  }
  Fin.Over.ChromaOffset = Mapped.ChromaOffset;
  Fin.Over.Y2r = CscOut.Y2r;
  Fin.Over.YuvCsc = CscOut.Csc;
  if (RkgDispCalcMpoFlipTable(&Fin, &Table) != RKG_DISP_MPO_FL_OK) {
    return Val;
  }
  *Win = Table.OvWin[0];
  for (I = 1u; I < Table.Count; I++) {
    if (Table.W[I].Off == 0x1830u) {
      Val = Table.W[I].Val;
      *Mask = Table.W[I].Mask;
    }
  }
  return Val;
}

void
TestMpoSclFlipChain (void)
{
  static const struct {
    int32_t     SrcW;
    int32_t     SrcH;
    uint32_t    Pitch;
    uint64_t    Chroma;
    uint64_t    Pa;
    uint32_t    Quality;
    uint32_t    Expect;
    const char *What;
  } Cases[] = {
    { 480, 270, 512u, 0x21C00ull, 0x43786000ull, RKG_DISP_MPO_SQ_HIGH, 0x00005959u, "480x270 -> 960x540 quality 2" },
    { 960, 540, 1024u, 0x87000ull, 0x437EC000ull, RKG_DISP_MPO_SQ_HIGH, 0x00005944u, "960x540 1:1 quality 2" },
    { 480, 270, 512u, 0x21C00ull, 0x43786000ull, RKG_DISP_MPO_SQ_BILINEAR, 0x00005555u, "480x270 -> 960x540 quality 1" },
    { 960, 540, 1024u, 0x87000ull, 0x437EC000ull, RKG_DISP_MPO_SQ_BILINEAR, 0x00005544u, "960x540 1:1 quality 1" },
    { 480, 270, 512u, 0x21C00ull, 0x43786000ull, 0u, 0x00005959u, "480x270 -> 960x540 quality 0 (board flip value)" },
    { 960, 540, 1024u, 0x87000ull, 0x437EC000ull, 0u, 0x00005944u, "960x540 1:1 quality 0 (board flip value)" },
  };
  RKG_DISP_MPO_POOL_IN PoolIn;
  RKG_DISP_MPO_POOL    Pool;
  uint32_t             Val;
  uint32_t             Mask;
  uint32_t             Win;
  uint32_t             I;

  Section("DSP-MPO-FILT scl flip chain");
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = 0x76543120u;
  PoolIn.PortSel = 0xA5A47730u;
  PoolIn.Port = RKG_DISP_PORT1;
  PoolIn.HwCursor = 1u;
  PoolIn.Mpo = 1u;
  PoolIn.DeskCluster = RKG_DISP_DESK_CL_VP0 | RKG_DISP_DESK_CL_VP1;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER1;
  (void)RkgDispCalcMpoPool(&PoolIn, &Pool);
  Check(Pool.Planes == 2u && Pool.Desktop.Win == RKG_DISP_WIN_CLUSTER1 && Pool.Overlay.Win == RKG_DISP_WIN_ESMART0,
        "board port 1 pool (layer sel 0x76543120, port sel 0xA5A47730): %u planes, cluster1 desktop, esmart0 overlay",
        Pool.Planes);
  for (I = 0u; I < sizeof(Cases) / sizeof(Cases[0]); I++) {
    Val = SclChainFlip(&Pool, Cases[I].SrcW, Cases[I].SrcH, Cases[I].Pitch, Cases[I].Chroma, Cases[I].Pa,
                       Cases[I].Quality, 1u, 0ull, &Mask, &Win);
    Check(Val == Cases[I].Expect && Mask == 0x000FFFFFu && Win == RKG_DISP_WIN_ESMART0,
          "steady flip (layer 1 only) %s: esmart0 scl_ctrl 0x%08X mask 0x%08X (expect 0x%08X)", Cases[I].What, Val,
          Mask, Cases[I].Expect);
    Val = SclChainFlip(&Pool, Cases[I].SrcW, Cases[I].SrcH, Cases[I].Pitch, Cases[I].Chroma, Cases[I].Pa,
                       Cases[I].Quality, 2u, 0x42F9D000ull, &Mask, &Win);
    Check(Val == Cases[I].Expect && Mask == 0x000FFFFFu && Win == RKG_DISP_WIN_ESMART0,
          "opening flip (layers 0 and 1) %s: esmart0 scl_ctrl 0x%08X mask 0x%08X (expect 0x%08X)", Cases[I].What, Val,
          Mask, Cases[I].Expect);
  }
}

// 翻页给的拉伸质量的换算（RkgDispCalcMpoFlipQuality）：1 照用，0（开发板实测的翻页值，枚举没有定义）、2 与 3 起按 2；
// 桌面层（层 0 的 Esmart 桌面窗口）翻页一侧同样先换算：开发板实测的翻页值 0 经换算后横向放大写双三次。
void
TestMpoFlipQuality (void)
{
  static const struct {
    uint32_t In;
    uint32_t Expect;
  } Cases[] = {
    { 0u, RKG_DISP_MPO_SQ_HIGH },
    { RKG_DISP_MPO_SQ_BILINEAR, RKG_DISP_MPO_SQ_BILINEAR },
    { RKG_DISP_MPO_SQ_HIGH, RKG_DISP_MPO_SQ_HIGH },
    { 3u, RKG_DISP_MPO_SQ_HIGH },
    { 0xFFFFFFFFu, RKG_DISP_MPO_SQ_HIGH },
  };
  RKG_DISP_MPO_PLANE_IN    Plane;
  RKG_DISP_MPO_LAYER0_GEOM L0;
  RKG_DISP_WIN_GEOM        Geom;
  RKG_DISP_WIN_WRITE       Copy[RKG_DISP_LAYER_WRITES];
  uint32_t                 N;
  uint32_t                 I;

  Section("DSP-MPO-FILT flip stretch quality");
  for (I = 0u; I < sizeof(Cases) / sizeof(Cases[0]); I++) {
    Check(RkgDispCalcMpoFlipQuality(Cases[I].In) == Cases[I].Expect,
          "flip stretch quality %u -> %u (expect %u)", Cases[I].In, RkgDispCalcMpoFlipQuality(Cases[I].In),
          Cases[I].Expect);
  }
  // 桌面层：ESMART2、1280×720 -> 1920×1080，翻页给 0，与驱动一样先换算再进复合几何
  memset(&Plane, 0, sizeof(Plane));
  Plane.LayerIndex = 0u;
  Plane.Window = RKG_DISP_WIN_ESMART2;
  Plane.Enabled = 1u;
  Plane.Format = RKG_DISP_FMT_A8R8G8B8;
  Plane.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  Plane.AllocWidth = 1280u;
  Plane.AllocHeight = 720u;
  Plane.Pitch = 5120u;
  Plane.SrcRight = 1280;
  Plane.SrcBottom = 720;
  Plane.DstRight = 1920;
  Plane.DstBottom = 1080;
  Plane.Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  Plane.StretchQuality = RkgDispCalcMpoFlipQuality(0u);
  RkgDispCalcMpoLayer0Geom(&Plane, NULL, 1920u, 1080u, &L0);
  RkgDispCalcMpoLayer0WinIn(&L0, Plane.Format, Plane.Pitch, &Geom, NULL, NULL);
  N = RkgDispCalcLayerWindowWritesFilter(RKG_DISP_WIN_ESMART2, 0x10000000ull, &Geom,
                                         RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality), Copy,
                                         RKG_DISP_LAYER_WRITES);
  Check(L0.StretchQuality == RKG_DISP_MPO_SQ_HIGH && N == RKG_DISP_LAYER_WRITES && Copy[1].Off == 0x1C30u &&
            Copy[1].Val == 0x00000059u,
        "desktop esmart2 1280x720 -> 1920x1080, flip quality 0 (board value): geometry carries %u, scl_ctrl 0x%02X "
        "(expect 0x59)", L0.StretchQuality, Copy[1].Val);
}

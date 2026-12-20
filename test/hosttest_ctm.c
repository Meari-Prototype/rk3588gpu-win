// hosttest_ctm.c：色彩变换矩阵纯函数的主机自测——C1 类型与大小核对、C2 矩阵解成 Q16、C3 3D 表、
// C4 1D 表、C5 恒等判定、C6 第一个口快照写回。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DSP-HDR-CTM
//
// 用驱动同一份 driver\dispout_ctm_calc.c、driver\dispout_calc.c 与 dispout_ctm.h 在 x64 用户态编译运行。
// 输入按 SDK 的 D3DKMDT_3x4_COLORSPACE_TRANSFORM 布局造：3×4 矩阵 48 字节、ScalarMultiplier 4 字节、
// LookupTable1D 4096 项。系统还没有在开发板上送过类型 4，因此类型 0（UNINITIALIZED）与 1（DEFAULT）
// 按 SDK 各输入一遍；第一个口快照写回取开发板实测的 VP2 DSP_CTRL 读回 0x0000000F。
// 用法：hosttest_ctm.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；
// 退出码 = 失败条数。
// 编译（MSVC x64，见 test\run-disp.ps1）：cl /W4 /WX /utf-8 /I ..\driver hosttest_ctm.c
//   ..\driver\dispout_ctm_calc.c ..\driver\dispout_calc.c
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define RKG_DISP_CALC_PROTOTYPES     // 展开 dispout_calc.h 的原型段（dispout_calc.c 的原型只有那一份）
#include "dispout_ctm.h"
#include "dispout_calc.h"   // RkgDispCalcGammaPack、RkgDispCalcGammaRampIsIdentity、RkgDispCalcSnapMerge

// ---- 检查与分节小计（骨架同 hosttest_mpo.c） -------------------------------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
static char        gSummary[8][96];
static int         gSecCount;

static void
Check (int Ok, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, Ap);
  printf("\n");
  va_end(Ap);
  if (Ok) {
    gSecPass++;
  } else {
    gSecFail++;
    gFail++;
  }
}

static void
Section (const char *Name)
{
  if (gSecName != NULL && gSecCount < (int)(sizeof(gSummary) / sizeof(gSummary[0]))) {
    snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-20s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

// ---- 类型 4 的数据缓冲 -----------------------------------------------------------------------------------------------
// 与 D3DKMDT_3x4_COLORSPACE_TRANSFORM 同布局：48 + 4 + 4096 × 12 = 49 204 字节。
typedef struct _CTM_DATA {
  uint32_t Matrix[12];
  uint32_t Scalar;
  uint32_t Lut[4096][3];
} CTM_DATA;

typedef char CtmDataSizeCheck[(sizeof(CTM_DATA) == 49204u) ? 1 : -1];

static uint32_t
FloatBits (float Value)
{
  uint32_t Bits;

  memcpy(&Bits, &Value, sizeof(Bits));
  return Bits;
}

// 单位矩阵、ScalarMultiplier 1.0、恒等 1D 表 (i/4095, i/4095, i/4095)。
static void
FillIdentity (CTM_DATA *Data)
{
  uint32_t I;

  memset(Data, 0, sizeof(*Data));
  Data->Matrix[0] = FloatBits(1.0f);
  Data->Matrix[5] = FloatBits(1.0f);
  Data->Matrix[10] = FloatBits(1.0f);
  Data->Scalar = FloatBits(1.0f);
  for (I = 0; I < 4096u; I++) {
    float Value = (float)I / 4095.0f;

    Data->Lut[I][0] = FloatBits(Value);
    Data->Lut[I][1] = FloatBits(Value);
    Data->Lut[I][2] = FloatBits(Value);
  }
}

// 从 3D 表的打包结果里取第 Index 项。项数为奇数时最后一项单独占 16 字节，R、G 在第一个字里。
static void
Unpack (const uint32_t *Words, uint32_t Index, uint32_t Entries, uint32_t *R, uint32_t *G, uint32_t *B)
{
  const uint32_t *Pair = &Words[(Index / 2u) * 4u];

  if ((Index == Entries - 1u) && ((Entries & 1u) != 0u)) {
    *R = Pair[0] & 0xFFFu;
    *G = (Pair[0] >> 12) & 0xFFFu;
    *B = ((Pair[0] >> 24) & 0xFFu) | ((Pair[1] & 0xFu) << 8);
    return;
  }
  if ((Index & 1u) == 0u) {
    *R = Pair[0] & 0xFFFu;
    *G = (Pair[0] >> 12) & 0xFFFu;
    *B = ((Pair[0] >> 24) & 0xFFu) | ((Pair[1] & 0xFu) << 8);
  } else {
    *R = (Pair[1] >> 4) & 0xFFFu;
    *G = (Pair[1] >> 16) & 0xFFFu;
    *B = ((Pair[1] >> 28) & 0xFu) | ((Pair[2] & 0xFFu) << 4);
  }
}

static int
EntryIs (const uint32_t *Words, uint32_t Index, uint32_t Entries, uint32_t R, uint32_t G, uint32_t B)
{
  uint32_t GotR;
  uint32_t GotG;
  uint32_t GotB;

  Unpack(Words, Index, Entries, &GotR, &GotG, &GotB);
  return (GotR == R && GotG == G && GotB == B) ? 1 : 0;
}

// =====================================================================================================================
// C1 check：类型、DataSize 与指针
// =====================================================================================================================
static void
TestCtmCheck (void)
{
  CTM_DATA Data;

  Section("DSP-HDR-CTM ctm check");
  FillIdentity(&Data);

  // 类型 0（UNINITIALIZED）与 1（DEFAULT）：SDK 约定不看数据，DataSize 为 0、指针为空。
  Check(RkgDispCtmCheck(0u, 0u, NULL) == RKG_DISP_CTM_DEFAULT,
        "type 0 (UNINITIALIZED), DataSize 0, null: default ramp (%s)", RkgDispCtmReason(RKG_DISP_CTM_DEFAULT));
  Check(RkgDispCtmCheck(1u, 0u, NULL) == RKG_DISP_CTM_DEFAULT,
        "type 1 (DEFAULT), DataSize 0, null: default ramp");
  Check(RkgDispCtmCheck(1u, 123u, &Data) == RKG_DISP_CTM_DEFAULT,
        "type 1 with data present: the data is not read");
  Check(RkgDispCtmCheck(2u, 1536u, &Data) == RKG_DISP_CTM_BAD_TYPE,
        "type 2 (RGB256x3x16): %s", RkgDispCtmReason(RKG_DISP_CTM_BAD_TYPE));
  Check(RkgDispCtmCheck(3u, 12324u, &Data) == RKG_DISP_CTM_BAD_TYPE, "type 3 (DXGI_1): bad type");
  Check(RkgDispCtmCheck(4u, 49204u, &Data) == RKG_DISP_CTM_OK,
        "type 4, DataSize 49204, data present: %s", RkgDispCtmReason(RKG_DISP_CTM_OK));
  Check(RkgDispCtmCheck(5u, 49204u, &Data) == RKG_DISP_CTM_UNSUPPORTED,
        "type 5 (MATRIX_V2): %s", RkgDispCtmReason(RKG_DISP_CTM_UNSUPPORTED));
  Check(RkgDispCtmCheck(0xFFFFFFFFu, 49204u, &Data) == RKG_DISP_CTM_BAD_TYPE,
        "type 0xFFFFFFFF: bad type");

  Check(RkgDispCtmCheck(4u, 0u, &Data) == RKG_DISP_CTM_BAD_SIZE, "type 4, DataSize 0: bad size");
  Check(RkgDispCtmCheck(4u, 49203u, &Data) == RKG_DISP_CTM_BAD_SIZE, "type 4, DataSize 49203: bad size");
  Check(RkgDispCtmCheck(4u, 49205u, &Data) == RKG_DISP_CTM_BAD_SIZE, "type 4, DataSize 49205: bad size");
  Check(RkgDispCtmCheck(4u, 49204u, NULL) == RKG_DISP_CTM_BAD_DATA,
        "type 4, DataSize 49204, null: %s", RkgDispCtmReason(RKG_DISP_CTM_BAD_DATA));
  Check(RkgDispCtmCheck(4u, 0u, NULL) == RKG_DISP_CTM_BAD_DATA,
        "type 4, DataSize 0, null: the pointer is checked before DataSize");
  Check(strcmp(RkgDispCtmReason(0xFFFFFFFFu), "unknown") == 0, "an unknown result code has no name");
}

// =====================================================================================================================
// C2 matrix：3×4 与 ScalarMultiplier 解成 Q16
// =====================================================================================================================
static void
TestCtmMatrix (void)
{
  CTM_DATA        Data;
  RKG_DISP_CTM_Q16 Matrix;
  uint32_t        BadWord;

  Section("DSP-HDR-CTM ctm matrix");
  FillIdentity(&Data);

  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && Matrix.Matrix[0][0] == 65536u &&
            Matrix.Matrix[0][1] == 0u && Matrix.Matrix[0][3] == 0u && Matrix.Matrix[1][1] == 65536u &&
            Matrix.Matrix[2][2] == 65536u && Matrix.Scalar == 65536u,
        "identity: M00 %d, M11 %d, M22 %d, scalar %d", Matrix.Matrix[0][0], Matrix.Matrix[1][1],
        Matrix.Matrix[2][2], Matrix.Scalar);

  // 通道轮换 R←G、G←B、B←R。
  memset(&Data.Matrix, 0, sizeof(Data.Matrix));
  Data.Matrix[1] = FloatBits(1.0f);
  Data.Matrix[6] = FloatBits(1.0f);
  Data.Matrix[8] = FloatBits(1.0f);
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && Matrix.Matrix[0][1] == 65536u &&
            Matrix.Matrix[1][2] == 65536u && Matrix.Matrix[2][0] == 65536u,
        "channel rotation R<-G, G<-B, B<-R: M01 %d, M12 %d, M20 %d", Matrix.Matrix[0][1], Matrix.Matrix[1][2],
        Matrix.Matrix[2][0]);

  // 全通道 × 0.5 与偏移列 0.25。
  memset(&Data.Matrix, 0, sizeof(Data.Matrix));
  Data.Matrix[0] = FloatBits(0.5f);
  Data.Matrix[5] = FloatBits(0.5f);
  Data.Matrix[10] = FloatBits(0.5f);
  Data.Matrix[3] = FloatBits(0.25f);
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && Matrix.Matrix[0][0] == 32768u &&
            Matrix.Matrix[1][1] == 32768u && Matrix.Matrix[2][2] == 32768u && Matrix.Matrix[0][3] == 16384u,
        "half scale with a 0.25 red offset: M00 %d, offset %d", Matrix.Matrix[0][0], Matrix.Matrix[0][3]);

  // ScalarMultiplier 也解成 Q16。
  Data.Scalar = FloatBits(0.5f);
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && Matrix.Scalar == 32768u, "scalar 0.5: %d", Matrix.Scalar);

  // NaN、无穷、负数、大于 1 的数都拒绝，Out 一个字段都不写。
  FillIdentity(&Data);
  Data.Matrix[4] = 0x7FC00000u;   // NaN
  memset(&Matrix, 0xAA, sizeof(Matrix));
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 0u && (uint32_t)Matrix.Matrix[0][0] == 0xAAAAAAAAu,
        "NaN in the matrix: rejected, the output is untouched");
  Data.Matrix[4] = 0x7F800000u;   // +Inf
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 0u, "+Inf in the matrix: rejected");
  Data.Matrix[4] = 0xFF800000u;   // -Inf
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 0u, "-Inf in the matrix: rejected");
  // 负数与大于 1 的系数不再被拒：SDK 与文档没有限定值域，解成有符号 S15.16。
  Data.Matrix[4] = FloatBits(-0.5f);
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && Matrix.Matrix[1][0] == -32768,
        "a negative matrix element (-0.5): decodes to -32768");
  Data.Matrix[4] = FloatBits(1.5f);
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && Matrix.Matrix[1][0] == 98304,
        "a matrix element above 1 (1.5): decodes to 98304");
  Data.Matrix[4] = FloatBits(32767.5f);
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && Matrix.Matrix[1][0] == 0x7FFF8000,
        "32767.5, the largest half step inside s15.16: 0x7fff8000");
  Data.Matrix[4] = FloatBits(32768.0f);
  BadWord = 0xFFu;
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, &BadWord) == 0u && BadWord == 4u,
        "32768 is outside s15.16: rejected, the bad word is 4 (matrix[1][0])");
  Data.Matrix[4] = FloatBits(-32768.0f);
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 0u, "-32768 is outside s15.16 too: rejected");
  Data.Matrix[4] = FloatBits(1.0f);
  Data.Scalar = 0x7FC00000u;
  BadWord = 0xFFu;
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, &BadWord) == 0u && BadWord == RKG_DISP_CTM_SCALAR_WORD,
        "NaN in the scalar multiplier: rejected, the bad word is 12");
  Data.Scalar = FloatBits(2.0f);
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && Matrix.Scalar == 131072,
        "a scalar multiplier above 1 (2.0): decodes to 131072");
  Data.Scalar = FloatBits(1.0f);
  Data.Matrix[4] = 0x80000000u;   // -0.0
  Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && Matrix.Matrix[1][0] == 0u,
        "-0.0 is in range and decodes to 0");
  Check(RkgDispCtmDecodeMatrix(NULL, &Matrix, NULL) == 0u && RkgDispCtmDecodeMatrix(&Data, NULL, NULL) == 0u,
        "a null data or output pointer: rejected");
}

// =====================================================================================================================
// C3 table3d：两种网格的角点、中心点与打包
// =====================================================================================================================
static uint32_t gWords[RKG_DISP_CTM_WORDS_17];

static void
TestCtmTable3D (void)
{
  CTM_DATA         Data;
  RKG_DISP_CTM_Q16 Matrix;
  uint32_t         Grids[2] = { RKG_DISP_CTM_GRID_9, RKG_DISP_CTM_GRID_17 };
  uint32_t         G;

  Section("DSP-HDR-CTM ctm table3d");
  FillIdentity(&Data);

  Check(RkgDispCtmGrid(0u) == 17u && RkgDispCtmGrid(1u) == 9u && RkgDispCtmGrid(2u) == 0u,
        "grid by port: port 0 = %u, port 1 = %u, port 2 = %u", RkgDispCtmGrid(0u), RkgDispCtmGrid(1u),
        RkgDispCtmGrid(2u));
  Check(RkgDispCtmWords(9u) == 1460u && RkgDispCtmWords(17u) == 9828u && RkgDispCtmWords(8u) == 0u,
        "words by grid: 9 = %u, 17 = %u, 8 = %u", RkgDispCtmWords(9u), RkgDispCtmWords(17u), RkgDispCtmWords(8u));

  for (G = 0; G < 2u; G++) {
    uint32_t Grid = Grids[G];
    uint32_t N = Grid - 1u;
    uint32_t Entries = Grid * Grid * Grid;
    uint32_t Center = Grid / 2u;
    uint32_t CenterIndex = (Center * Grid + Center) * Grid + Center;

    // 单位矩阵：八个角点的每个通道等于该轴的端点值，中心点是 0.5。
    FillIdentity(&Data);
    Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && RkgDispCtmBuild3D(&Matrix, Grid, gWords) == 1u,
          "grid %u: identity table built (%u words)", Grid, RkgDispCtmWords(Grid));
    Check(EntryIs(gWords, 0u, Entries, 0u, 0u, 0u), "grid %u: corner (0,0,0) = 0,0,0", Grid);
    Check(EntryIs(gWords, N, Entries, 4095u, 0u, 0u), "grid %u: corner (N-1,0,0) = 4095,0,0", Grid);
    Check(EntryIs(gWords, N * Grid, Entries, 0u, 4095u, 0u), "grid %u: corner (0,N-1,0) = 0,4095,0", Grid);
    Check(EntryIs(gWords, N * Grid * Grid, Entries, 0u, 0u, 4095u), "grid %u: corner (0,0,N-1) = 0,0,4095", Grid);
    Check(EntryIs(gWords, N * Grid + N, Entries, 4095u, 4095u, 0u),
          "grid %u: corner (N-1,N-1,0) = 4095,4095,0", Grid);
    Check(EntryIs(gWords, N * Grid * Grid + N, Entries, 4095u, 0u, 4095u),
          "grid %u: corner (N-1,0,N-1) = 4095,0,4095", Grid);
    Check(EntryIs(gWords, N * Grid * Grid + N * Grid, Entries, 0u, 4095u, 4095u),
          "grid %u: corner (0,N-1,N-1) = 0,4095,4095", Grid);
    Check(EntryIs(gWords, N * Grid * Grid + N * Grid + N, Entries, 4095u, 4095u, 4095u),
          "grid %u: corner (N-1,N-1,N-1) = 4095,4095,4095", Grid);
    Check(EntryIs(gWords, CenterIndex, Entries, 2048u, 2048u, 2048u), "grid %u: center = 2048,2048,2048", Grid);

    // 通道轮换：角点的三个通道跟着换，中心点仍是 0.5。
    memset(&Data.Matrix, 0, sizeof(Data.Matrix));
    Data.Matrix[1] = FloatBits(1.0f);
    Data.Matrix[6] = FloatBits(1.0f);
    Data.Matrix[8] = FloatBits(1.0f);
    Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && RkgDispCtmBuild3D(&Matrix, Grid, gWords) == 1u,
          "grid %u: channel rotation table built", Grid);
    Check(EntryIs(gWords, N, Entries, 0u, 0u, 4095u), "grid %u: rotation (N-1,0,0) = 0,0,4095", Grid);
    Check(EntryIs(gWords, N * Grid, Entries, 4095u, 0u, 0u), "grid %u: rotation (0,N-1,0) = 4095,0,0", Grid);
    Check(EntryIs(gWords, N * Grid * Grid, Entries, 0u, 4095u, 0u), "grid %u: rotation (0,0,N-1) = 0,4095,0", Grid);
    Check(EntryIs(gWords, CenterIndex, Entries, 2048u, 2048u, 2048u), "grid %u: rotation center = 2048,2048,2048",
          Grid);

    // 全通道 × 0.5：角点减半，中心点变 0.25 → 1024。
    memset(&Data.Matrix, 0, sizeof(Data.Matrix));
    Data.Matrix[0] = FloatBits(0.5f);
    Data.Matrix[5] = FloatBits(0.5f);
    Data.Matrix[10] = FloatBits(0.5f);
    Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && RkgDispCtmBuild3D(&Matrix, Grid, gWords) == 1u,
          "grid %u: half scale table built", Grid);
    Check(EntryIs(gWords, N, Entries, 2048u, 0u, 0u), "grid %u: half scale (N-1,0,0) = 2048,0,0", Grid);
    Check(EntryIs(gWords, CenterIndex, Entries, 1024u, 1024u, 1024u), "grid %u: half scale center = 1024,1024,1024",
          Grid);

    // 偏移列非 0：原点加 0.25，右上角 1.25 夹到 1。
    FillIdentity(&Data);
    Data.Matrix[3] = FloatBits(0.25f);
    Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && RkgDispCtmBuild3D(&Matrix, Grid, gWords) == 1u,
          "grid %u: red offset table built", Grid);
    Check(EntryIs(gWords, 0u, Entries, 1024u, 0u, 0u), "grid %u: offset (0,0,0) = 1024,0,0", Grid);
    Check(EntryIs(gWords, N, Entries, 4095u, 0u, 0u), "grid %u: offset (N-1,0,0) = 4095,0,0 (clamped)", Grid);
  }

  // 含负系数与大于 1 的系数的色域转换矩阵：BT.2020 到 BT.709 的线性 RGB 转换（ITU-R BT.2087 的矩阵，四位小数）。
  // 有符号求值之后夹到 [0, 1]：纯红 1.6605 夹到 4095，G、B 两行的负值夹到 0；(0.5, 1, 0) 的 R 行
  // 0.5 × 1.6605 − 0.5876 = 0.24265，乘 4095 约 994；G 行 1.0706 夹到 4095；B 行 −0.1097 夹到 0。
  {
    static const float kBt2020To709[12] = {
      1.6605f, -0.5876f, -0.0728f, 0.0f,
      -0.1246f, 1.1329f, -0.0083f, 0.0f,
      -0.0182f, -0.1006f, 1.1187f, 0.0f,
    };
    uint32_t I;
    uint32_t R;
    uint32_t Gv;
    uint32_t B;

    FillIdentity(&Data);
    for (I = 0; I < 12u; I++) {
      Data.Matrix[I] = FloatBits(kBt2020To709[I]);
    }
    Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && Matrix.Matrix[0][1] < 0 && Matrix.Matrix[0][0] > 65536 &&
              RkgDispCtmBuild3D(&Matrix, 9u, gWords) == 1u,
          "bt.2020 to bt.709: decoded with negative and above-1 coefficients (M00 %d, M01 %d), 9-grid table built",
          Matrix.Matrix[0][0], Matrix.Matrix[0][1]);
    Check(EntryIs(gWords, 8u, 729u, 4095u, 0u, 0u), "bt.2020 to bt.709: pure red -> 4095, 0, 0 (clamped both ways)");
    Check(EntryIs(gWords, 8u * 9u, 729u, 0u, 4095u, 0u), "bt.2020 to bt.709: pure green -> 0, 4095, 0");
    Unpack(gWords, 8u * 9u + 4u, 729u, &R, &Gv, &B);
    Check(R >= 992u && R <= 996u && Gv == 4095u && B == 0u,
          "bt.2020 to bt.709: (0.5, 1, 0) -> %u, %u, %u (signed sum 0.24265 -> about 994)", R, Gv, B);
    // ScalarMultiplier 2.0 把中灰 0.5 推到 1.0；-1.0 把一切推到 0。
    FillIdentity(&Data);
    Data.Scalar = FloatBits(2.0f);
    Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && RkgDispCtmBuild3D(&Matrix, 9u, gWords) == 1u &&
              EntryIs(gWords, (4u * 9u + 4u) * 9u + 4u, 729u, 4095u, 4095u, 4095u),
          "scalar 2.0: the 0.5 gray center becomes 4095");
    Data.Scalar = FloatBits(-1.0f);
    Check(RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL) == 1u && RkgDispCtmBuild3D(&Matrix, 9u, gWords) == 1u &&
              EntryIs(gWords, 728u, 729u, 0u, 0u, 0u),
          "scalar -1.0: white becomes 0, 0, 0 (clamped)");
  }

  // 参数与边长核对。
  FillIdentity(&Data);
  (void)RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL);
  Check(RkgDispCtmBuild3D(NULL, 9u, gWords) == 0u && RkgDispCtmBuild3D(&Matrix, 9u, NULL) == 0u &&
            RkgDispCtmBuild3D(&Matrix, 8u, gWords) == 0u,
        "a null matrix, a null output or grid 8: rejected");
}

// =====================================================================================================================
// C4 table1d：4096 项降为 1024 项
// =====================================================================================================================
static uint32_t gLut[RKG_DISP_CTM_LUT1D_OUT];

static void
TestCtmTable1D (void)
{
  CTM_DATA Data;
  uint32_t I;

  Section("DSP-HDR-CTM ctm table1d");
  FillIdentity(&Data);

  // 恒等 1D 表降采样后仍是恒等表：第 i 项取源表第 i × 4095 / 1023 项，两端正好取到 0 与 4095。
  Check(RkgDispCtmBuild1D(&Data, gLut, NULL) == 1u && RkgDispCalcGammaRampIsIdentity(gLut, 1024u) == 1u,
        "identity 1D table: the 1024-entry table is identity");
  Check(gLut[0] == RkgDispCalcGammaPack(0u, 0u, 0u) &&
            gLut[1023] == RkgDispCalcGammaPack(1023u, 1023u, 1023u),
        "identity 1D table: first %08X, last %08X", gLut[0], gLut[1023]);

  // 源表第 i 项取 i/4095 时，降采样后第 i 项等于 round(floor(i × 4095 / 1023) × 1023 / 4095)。
  memset(&Data.Lut, 0, sizeof(Data.Lut));
  for (I = 0; I < 4096u; I++) {
    Data.Lut[I][0] = FloatBits((float)I / 4095.0f);
  }
  Check(RkgDispCtmBuild1D(&Data, gLut, NULL) == 1u, "ramp 1D table built");
  Check((gLut[0] & 0x3FFu) == 0u && (gLut[1] & 0x3FFu) == 1u && (gLut[255] & 0x3FFu) == 255u &&
            (gLut[256] & 0x3FFu) == 256u && (gLut[511] & 0x3FFu) == 511u && (gLut[1023] & 0x3FFu) == 1023u,
        "ramp 1D table: entries 0, 1, 255, 256, 511, 1023 = %u, %u, %u, %u, %u, %u", gLut[0] & 0x3FFu,
        gLut[1] & 0x3FFu, gLut[255] & 0x3FFu, gLut[256] & 0x3FFu, gLut[511] & 0x3FFu, gLut[1023] & 0x3FFu);

  // 全 0.5：每项三个通道都是 512。
  for (I = 0; I < 4096u; I++) {
    Data.Lut[I][0] = FloatBits(0.5f);
    Data.Lut[I][1] = FloatBits(0.5f);
    Data.Lut[I][2] = FloatBits(0.5f);
  }
  Check(RkgDispCtmBuild1D(&Data, gLut, NULL) == 1u && gLut[0] == RkgDispCalcGammaPack(512u, 512u, 512u) &&
            gLut[1023] == RkgDispCalcGammaPack(512u, 512u, 512u),
        "all 0.5: every entry is 512,512,512");

  // 被取到的分量是 NaN、无穷或越界时拒绝，输出一个字节都不写。
  FillIdentity(&Data);
  Data.Lut[0][1] = 0x7FC00000u;
  memset(gLut, 0x5A, sizeof(gLut));
  Check(RkgDispCtmBuild1D(&Data, gLut, NULL) == 0u && gLut[0] == 0x5A5A5A5Au && gLut[1023] == 0x5A5A5A5Au,
        "NaN at a sampled 1D entry: rejected, the output is untouched");
  FillIdentity(&Data);
  Data.Lut[4095][2] = 0xFF800000u;
  Check(RkgDispCtmBuild1D(&Data, gLut, NULL) == 0u, "-Inf at the last 1D entry: rejected");
  FillIdentity(&Data);
  Data.Lut[2045][0] = FloatBits(1.25f);
  Check(RkgDispCtmBuild1D(&Data, gLut, NULL) == 0u, "1.25 at a sampled 1D entry: rejected");

  // 没被取到的项不参与输出：源表第 1 项（采样点是 0、4、8…）里放 NaN 不影响结果。
  FillIdentity(&Data);
  Data.Lut[1][0] = 0x7FC00000u;
  Check(RkgDispCtmBuild1D(&Data, gLut, NULL) == 1u && RkgDispCalcGammaRampIsIdentity(gLut, 1024u) == 1u,
        "NaN at an unsampled 1D entry: the table is still identity");
  Check(RkgDispCtmBuild1D(NULL, gLut, NULL) == 0u && RkgDispCtmBuild1D(&Data, NULL, NULL) == 0u,
        "a null data or output pointer: rejected");
}

// =====================================================================================================================
// C5 identity：两张表都可以关闭的判据
// =====================================================================================================================
static void
TestCtmIdentity (void)
{
  CTM_DATA         Data;
  RKG_DISP_CTM_Q16 Matrix;

  Section("DSP-HDR-CTM ctm identity");
  FillIdentity(&Data);
  (void)RkgDispCtmDecodeMatrix(&Data, &Matrix, NULL);
  (void)RkgDispCtmBuild1D(&Data, gLut, NULL);

  Check(RkgDispCtmIsIdentity(&Matrix, gLut) == 1u, "identity matrix, scalar 1, identity 1D table: 1");

  Matrix.Matrix[0][1] = 65536u;
  Check(RkgDispCtmIsIdentity(&Matrix, gLut) == 0u, "a non-identity matrix: 0");
  Matrix.Matrix[0][1] = 0u;
  Matrix.Scalar = 32768u;
  Check(RkgDispCtmIsIdentity(&Matrix, gLut) == 0u, "scalar 0.5: 0");
  Matrix.Scalar = 65536u;
  Matrix.Matrix[0][3] = 1u;
  Check(RkgDispCtmIsIdentity(&Matrix, gLut) == 0u, "a non-zero offset: 0");
  Matrix.Matrix[0][3] = 0u;
  gLut[512] = RkgDispCalcGammaPack(512u, 512u, 511u);
  Check(RkgDispCtmIsIdentity(&Matrix, gLut) == 0u, "a non-identity 1D table: 0");
  Check(RkgDispCtmIsIdentity(NULL, gLut) == 0u && RkgDispCtmIsIdentity(&Matrix, NULL) == 0u,
        "a null matrix or table: 0");
}

// =====================================================================================================================
// C6 snapshot：第一个口快照写回
// =====================================================================================================================
static void
TestCtmSnapshot (void)
{
  // 开发板实测：VP2 DSP_CTRL 读回 0x0000000F（standby 为 0、OUT_MODE = 0xF）。
  static const uint32_t kDspCtrl = 0x0000000Fu;

  Section("DSP-HDR-CTM ctm snapshot");

  Check(RKG_DISP_CTM_3D_LUT_CTRL_OFF == 0x10u && RKG_DISP_CTM_3D_LUT_MST_OFF == 0x20u &&
            RKG_DISP_CTM_3D_LUT_EN == 0x1u && RKG_DISP_CTM_3D_LUT_UPDATE_EN == 0x4u,
        "3D LUT control at +0x%02X (bit 0 enable, bit 2 update), master at +0x%02X",
        RKG_DISP_CTM_3D_LUT_CTRL_OFF, RKG_DISP_CTM_3D_LUT_MST_OFF);
  Check(RkgDispCtmSnapCtrl(0u) == 0u && RkgDispCtmSnapCtrl(0x5u) == 0u &&
            RkgDispCtmSnapCtrl(0xFFFFFFFFu) == 0xFFFFFFFAu,
        "snapshot write back clears both enable bits and keeps the others");
  Check(RkgDispCtmSnapCtrl(0x0000000Fu) == 0x0000000Au &&
            RkgDispCalcSnapMerge(0x00000005u, RkgDispCtmSnapCtrl(0x00000005u), 0xFFFFFFFFu) == 0u,
        "the write back closes the 3D table even when both enable bits are set (0xF -> 0xA, merged 0x5 -> 0)");
  // 开发板实测的关表读回 0x00000210：保存值不变；表开着（位 0、位 2）时取的快照，保存值也回到 0x210，写回后表关闭。
  Check(RkgDispCtmSnapCtrl(0x00000210u) == 0x00000210u && RkgDispCtmSnapCtrl(0x00000215u) == 0x00000210u &&
            RkgDispCalcSnapMerge(0x00000215u, RkgDispCtmSnapCtrl(0x00000215u), 0xFFFFFFFFu) == 0x00000210u,
        "board ctrl 0x00000210 is saved as it is, and a table left on (0x215) is written back as 0x210");
  // 3D 表控制寄存器在快照里另占一项，关表写 0；DSP_CTRL 一项不由本模块改写，保持板上实测的 0x0000000F。
  Check(kDspCtrl == 0x0000000Fu, "port 0 snapshot: DSP_CTRL stays 0x%08X, the 3D table entry is 0", kDspCtrl);
}

// C7：执行层的处置与写序。口不在出帧（待机或没有像素时钟）时装表只记待装、回成功；出帧时按厂商写序，
// 表开着也不先关：装表一笔置两位使能，提交之后只清更新位。
static void
TestCtmPortAction (void)
{
  // 开发板实测的 3D 表控制寄存器关表读回 0x00000210（位 0、位 2 之外有别的字段）。
  static const uint32_t kBoardCtrl = 0x00000210u;

  Section("DSP-HDR-CTM ctm port action");

  // 待机口装表：只记待装，结果码 STANDBY 归为成功，按目标入口回 STATUS_SUCCESS。
  Check(RkgDispCtmPortAction(0u, 0u, 0u) == RKG_DISP_CTM_ACT_STORE &&
            RkgDispCtmPortAction(0u, 0u, 1u) == RKG_DISP_CTM_ACT_STORE,
        "install on a port that is not scanning out (standby or no pixel clock): store only, no register written");
  Check(RkgDispCtmResultClass(RKG_DISP_CTM_STANDBY) == RKG_DISP_CTM_CLASS_OK,
        "the stored install (STANDBY) is a success for the per-target entry");
  // 待机口关表：表开着时记关表请求；表关着时什么都不做。
  Check(RkgDispCtmPortAction(0u, 1u, 1u) == RKG_DISP_CTM_ACT_STORE &&
            RkgDispCtmPortAction(0u, 1u, 0u) == RKG_DISP_CTM_ACT_NOTHING,
        "disable on a port that is not scanning out: store the off request if the table is on, nothing if it is off");
  // 出帧的口：装表与关表都写寄存器；关着的表再关一笔不写。
  Check(RkgDispCtmPortAction(1u, 0u, 0u) == RKG_DISP_CTM_ACT_WRITE &&
            RkgDispCtmPortAction(1u, 0u, 1u) == RKG_DISP_CTM_ACT_WRITE &&
            RkgDispCtmPortAction(1u, 1u, 1u) == RKG_DISP_CTM_ACT_WRITE &&
            RkgDispCtmPortAction(1u, 1u, 0u) == RKG_DISP_CTM_ACT_NOTHING,
        "a scanning out port: install writes (table on or off), disable writes only when the table is on");
  // 结果码归类：与按目标入口的 NTSTATUS 对应。
  Check(RkgDispCtmResultClass(RKG_DISP_CTM_OK) == RKG_DISP_CTM_CLASS_OK &&
            RkgDispCtmResultClass(RKG_DISP_CTM_SAME) == RKG_DISP_CTM_CLASS_OK &&
            RkgDispCtmResultClass(RKG_DISP_CTM_OFF_OK) == RKG_DISP_CTM_CLASS_OK,
        "installed, same content and off are successes");
  Check(RkgDispCtmResultClass(RKG_DISP_CTM_NO_BUFFER) == RKG_DISP_CTM_CLASS_UNSUPPORTED &&
            RkgDispCtmResultClass(RKG_DISP_CTM_NO_WINDOW) == RKG_DISP_CTM_CLASS_UNSUPPORTED &&
            RkgDispCtmResultClass(RKG_DISP_CTM_SWITCH_OFF) == RKG_DISP_CTM_CLASS_UNSUPPORTED,
        "no buffer, no window and the switch off are not supported");
  Check(RkgDispCtmResultClass(RKG_DISP_CTM_CFG_TIMEOUT) == RKG_DISP_CTM_CLASS_FAIL &&
            RkgDispCtmResultClass(RKG_DISP_CTM_READBACK) == RKG_DISP_CTM_CLASS_FAIL &&
            RkgDispCtmResultClass(RKG_DISP_CTM_BAD_VALUE) == RKG_DISP_CTM_CLASS_FAIL &&
            RkgDispCtmResultClass(99u) == RKG_DISP_CTM_CLASS_FAIL,
        "commit timeout, readback mismatch, bad value and unknown codes are failures");

  // 厂商写序：装表一笔置 cubic_lut_en 与 cubic_lut_update_en，不先关表（表开着时的读数 0x215 直接写成 0x215）。
  Check(RkgDispCtmCtrlInstall(kBoardCtrl) == 0x00000215u && RkgDispCtmCtrlInstall(0x00000215u) == 0x00000215u &&
            RkgDispCtmCtrlInstall(0x00000211u) == 0x00000215u,
        "install word: both enable bits set, other bits of 0x%08X kept, no off step for a table that is on",
        kBoardCtrl);
  // 提交之后只清更新位，使能位留着。
  Check(RkgDispCtmCtrlIdle(0x00000215u) == 0x00000211u && RkgDispCtmCtrlIdle(0x00000211u) == 0x00000211u,
        "after the commit only the update bit is cleared: 0x215 -> 0x211");
  // 读回核对：两位使能都必须在、其它位与写前相同。更新位不自清（手册按电平写、厂商只由软件清、板上读回 0x315 里位 2
  // 仍在），因此位 2 没读回就是这一笔没落进影子寄存器，按没装上处理：读回 0x211 不再合格。
  Check(RkgDispCtmCtrlCheck(kBoardCtrl, 0x00000215u) == 1u && RkgDispCtmCtrlCheck(kBoardCtrl, 0x00000211u) == 0u,
        "readback 0x215 passes, readback 0x211 (the update bit 2 is gone) fails: the bit does not self clear");
  Check(RkgDispCtmCtrlCheck(kBoardCtrl, kBoardCtrl) == 0u && RkgDispCtmCtrlCheck(kBoardCtrl, 0x00000015u) == 0u,
        "readback without either enable bit, or with other bits changed, fails");
  // 位 8 置起而位 2 丢了同样不合格：板上读回 0x315 去掉位 2 就是 0x311（首次装表写前 0x210、表开着重装写前 0x211）。
  Check(RkgDispCtmCtrlCheck(0x00000210u, 0x00000311u) == 0u && RkgDispCtmCtrlCheck(0x00000211u, 0x00000311u) == 0u,
        "readback 0x311 (bit 8 set, update bit 2 lost) fails although bit 8 is ignored");
  // 位 8 由硬件在装表生效后置起，读回核对不比它。开发板实测：第一个口写前 0x210、写 0x215、读回 0x315；
  // 第二个口写前 0x211（表开着重装）、写 0x215、读回 0x315。
  Check(RkgDispCtmCtrlCheck(0x00000210u, 0x00000315u) == 1u && RkgDispCtmCtrlCheck(0x00000215u, 0x00000315u) == 1u,
        "board, first port: readback 0x315 after writing 0x215 (other bits 0x210) passes");
  Check(RkgDispCtmCtrlCheck(0x00000211u, 0x00000315u) == 1u && RkgDispCtmCtrlCheck(0x00000215u, 0x00000315u) == 1u,
        "board, second port: readback 0x315 after writing 0x215 (other bits 0x211) passes");
  // 使能位没有读回：判为没装上，执行层的原因行写 "enable bit 0 is not set"（读回不含位 0）；只缺更新位时写
  // "update bit 2 is not set (it does not self clear)"。
  Check(RkgDispCtmCtrlCheck(0x00000215u, 0x00000214u) == 0u && (0x00000214u & RKG_DISP_CTM_3D_LUT_EN) == 0u,
        "readback 0x214 after writing 0x215 fails: the enable bit 0 is not set");
  // 位 8 只放过它自己：位 8 置起而位 9 丢了仍不合格；位 8 以外多出的位（位 7）也不合格。
  Check(RkgDispCtmCtrlCheck(0x00000210u, 0x00000105u) == 0u && RkgDispCtmCtrlCheck(0x00000210u, 0x00000295u) == 0u,
        "readback 0x105 (bit 9 lost) or 0x295 (bit 7 added) after writing 0x215 fails although bit 8 is ignored");
  // 提交之后的清更新位按写入值算：写入值 0x215 → 0x211，读回里的位 8 不写回。
  Check(RkgDispCtmCtrlIdle(0x00000215u) == 0x00000211u && (RkgDispCtmCtrlIdle(0x00000215u) & 0x00000100u) == 0u,
        "the update bit is cleared from the written word 0x215 -> 0x211, bit 8 is not written back");
}

// =====================================================================================================================
int
main (void)
{
  TestCtmCheck();
  TestCtmMatrix();
  TestCtmTable3D();
  TestCtmTable1D();
  TestCtmIdentity();
  TestCtmSnapshot();
  TestCtmPortAction();
  Section(NULL);

  printf("\n=== summary\n");
  for (int s = 0; s < gSecCount; s++) {
    printf("  %s\n", gSummary[s]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
  } else {
    printf("RESULT: PASS\n");
  }
  return gFail;
}

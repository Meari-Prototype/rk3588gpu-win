/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_conf.c：一致性公共层组：逐帧/整段 MD5、清单、嗅探、WebM 拆包与簇时间戳、共用帧循环与 -via d3d11 纯逻辑
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunConf 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * 一致性码流测试的公共层（vdecprobe_conf.h）覆盖逐帧 MD5 的三种输出布局（NV12、P010、
 * RK 紧凑 10 位，含开发板实测的关键帧输出面字节）、奇数尺寸的色度取法、整段 MD5、
 * 逐帧与整段的对照（次序线索、帧数、整段）、整段摘要的十六进制读入、两种真实清单行、
 * 逐帧清单按实际行数分配（开发板实测的 90 行清单、400 行合成清单、格式错的三行）、
 * 容器嗅探、段名、IVF 任意 fourcc 的帧表；WebM 拆包（vdecprobe_webm.h）用测试里手拼的
 * 最小 WebM 拆出两帧，另有一段 100 帧的合成 WebM（文件里的时间戳逆序）核对按实际帧数
 * 分配与排序。块的绝对时间戳按"簇时间戳加块内时间戳"排，用两个簇的手拼文件（含 BlockGroup、
 * 和越界与 Timecode 在块之后两条拒绝）与 6 簇、3 簇的真实码流核对。
 * 另含一致性码流的共用帧循环（vdecprobe_confrun.h）与 -via d3d11 后端的纯逻辑
 * （vdecprobe_d3d11_conf.h）：读回口径、profile 选择、假后端真实码流、GUID 与格式映射。
 */
#include "vdecprobe_test_priv.h"
#include "vdecprobe_test_conf_priv.h"

/* ---- 一致性码流测试的公共层（vdecprobe_conf.h、vdecprobe_webm.h） ---------------------------------------------- */

/*
 * 逐帧 MD5 的三种布局用参考脚本算过（合成用例）。三个用例的样值相同：
 *   亮度 0、1、2、3、512、1023、64、940（4x2），色度 U 512、V 960、U 64、V 448。
 * NV12 的字节是 000102030405060780108111（亮度 8 字节、色度 U0 V0 U1 V1）：按 I420
 * 拆开算得 728ff8ba…，把 NV12 原样算得 192b6e66…（后者是错的口径，用例核对两者不同）。
 * P010 的字节是 0000 4000 8000 c000 0080 c0ff 0010 00eb 与 0080 00f0 0010 0070，
 * 右移 6 位之后算得 2b01a346…；不右移算得 70fa75ae…（同样是错的）。
 * RK 紧凑 10 位的字节是上面同样的样值按低位在前连续 10 位排出的：亮度第 0 行
 * 00 04 20 c0 00、第 1 行 00 fe 0f 04 eb、色度一行 00 02 0f 04 70，算得同一个
 * 2b01a346…，三种布局因此互相对得上。
 */
static void
TestConfMd5Nv12 (void)
{
  static const uint8_t k_y[8] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u };
  static const uint8_t k_uv[4] = { 0x80u, 0x10u, 0x81u, 0x11u };
  VDC_HASH H;
  VDC_FRAME F;
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  char Hex[VPA_MD5_HEX_BYTES];
  int Ok = 1;

  g_why[0] = '\0';
  memset (&F, 0, sizeof (F));
  F.Luma   = k_y;
  F.Chroma = k_uv;
  F.Stride = 4u;
  F.Width  = 4u;
  F.Height = 2u;
  F.Layout = VDC_LAYOUT_NV12;
  VdcHashInit (&H);
  VdcHashFrame (&H, &F, Digest);
  VdcHex (Digest, Hex);
  Ok = Ok && ExpectAv1Str ("i420 md5", Hex, "728ff8baa06524009c96451a2b225637");
  Ok = Ok && ExpectU32 ("not the interleaved md5",
                        (uint32_t)(strcmp (Hex, "192b6e6617952855a88f93763a308cc6") != 0), 1u);
  Expect ("conf-md5-nv12", Ok);
}

static void
TestConfMd5P010 (void)
{
  static const uint8_t k_y[16] = {
    0x00u, 0x00u, 0x40u, 0x00u, 0x80u, 0x00u, 0xC0u, 0x00u,
    0x00u, 0x80u, 0xC0u, 0xFFu, 0x00u, 0x10u, 0x00u, 0xEBu
  };
  static const uint8_t k_uv[8] = { 0x00u, 0x80u, 0x00u, 0xF0u, 0x00u, 0x10u, 0x00u, 0x70u };
  VDC_HASH H;
  VDC_FRAME F;
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  char Hex[VPA_MD5_HEX_BYTES];
  int Ok = 1;

  g_why[0] = '\0';
  memset (&F, 0, sizeof (F));
  F.Luma   = k_y;
  F.Chroma = k_uv;
  F.Stride = 8u;
  F.Width  = 4u;
  F.Height = 2u;
  F.Layout = VDC_LAYOUT_P010;
  VdcHashInit (&H);
  VdcHashFrame (&H, &F, Digest);
  VdcHex (Digest, Hex);
  Ok = Ok && ExpectAv1Str ("p010 md5", Hex, "2b01a346aeed5bd9b6c0376fb208fd11");
  Ok = Ok && ExpectU32 ("not the unshifted md5",
                        (uint32_t)(strcmp (Hex, "70fa75ae30ad9088911ba67f7fc24ad7") != 0), 1u);
  Expect ("conf-md5-p010", Ok);
}

static void
TestConfMd5Rk10 (void)
{
  static const uint8_t k_y[10] = {
    0x00u, 0x04u, 0x20u, 0xC0u, 0x00u,
    0x00u, 0xFEu, 0x0Fu, 0x04u, 0xEBu
  };
  static const uint8_t k_uv[5] = { 0x00u, 0x02u, 0x0Fu, 0x04u, 0x70u };
  VDC_HASH H;
  VDC_FRAME F;
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  char Hex[VPA_MD5_HEX_BYTES];
  int Ok = 1;

  g_why[0] = '\0';
  memset (&F, 0, sizeof (F));
  F.Luma   = k_y;
  F.Chroma = k_uv;
  F.Stride = 5u;
  F.Width  = 4u;
  F.Height = 2u;
  F.Layout = VDC_LAYOUT_RK10;
  VdcHashInit (&H);
  VdcHashFrame (&H, &F, Digest);
  VdcHex (Digest, Hex);
  Ok = Ok && ExpectAv1Str ("rk10 md5", Hex, "2b01a346aeed5bd9b6c0376fb208fd11");
  Expect ("conf-md5-rk10", Ok);
}

/* 开发板实测：vp9-conf-10bit-yuv420（160x90、profile 2）关键帧输出面亮度第 0 行与色度
   第 0 行的前 32 字节（硬件写出的原样字节，32 字节装 25 个完整样本，见 vp9-unpack10）。
   这里拼成 24x2 的一帧：亮度两行都用实测的第 0 行（各行 30 字节、行距 32），色度一行
   取前 24 个样本（U、V 交错 12 对）。期望 MD5 是参考脚本按同一口径算出的值。 */
static void
TestConfMd5Rk10Board (void)
{
  static const uint8_t k_board_y[32] = {
    0xB6u, 0x11u, 0x69u, 0xE9u, 0x6Du, 0x64u, 0x65u, 0x67u, 0xABu, 0xCBu, 0x06u, 0x57u, 0x7Bu, 0x9Cu, 0x28u, 0x94u,
    0x38u, 0x52u, 0x88u, 0x1Fu, 0x78u, 0xD0u, 0xF1u, 0x06u, 0x1Bu, 0x6Cu, 0xBCu, 0x41u, 0x87u, 0x1Cu, 0x6Au, 0x94u
  };
  static const uint8_t k_board_uv[32] = {
    0x53u, 0xCDu, 0x27u, 0x15u, 0x79u, 0x5Au, 0x91u, 0x87u, 0x54u, 0x7Cu, 0x49u, 0xE1u, 0x07u, 0x19u, 0x7Fu, 0xEAu,
    0x15u, 0x88u, 0x1Eu, 0x82u, 0xF1u, 0x19u, 0x18u, 0x1Fu, 0x81u, 0xF1u, 0x11u, 0x18u, 0x1Fu, 0x81u, 0xF1u, 0x11u
  };
  uint8_t Luma[64];
  uint8_t Chroma[32];
  VDC_HASH H;
  VDC_FRAME F;
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  char Hex[VPA_MD5_HEX_BYTES];
  int Ok = 1;

  g_why[0] = '\0';
  memset (Luma, 0, sizeof (Luma));
  memset (Chroma, 0, sizeof (Chroma));
  memcpy (Luma, k_board_y, 30u);
  memcpy (Luma + 32u, k_board_y, 30u);
  memcpy (Chroma, k_board_uv, 30u);
  memset (&F, 0, sizeof (F));
  F.Luma   = Luma;
  F.Chroma = Chroma;
  F.Stride = 32u;
  F.Width  = 24u;
  F.Height = 2u;
  F.Layout = VDC_LAYOUT_RK10;
  VdcHashInit (&H);
  VdcHashFrame (&H, &F, Digest);
  VdcHex (Digest, Hex);
  Ok = Ok && ExpectAv1Str ("board rk10 md5", Hex, "69a58f69df9938720768e34a850201b3");
  Expect ("conf-md5-rk10-board", Ok);
}

/* 单色 4:0:0：单元按 YUV400 只写亮度，表面里色度那一块还是提交前的填充值。摘要只算亮度，
   因此这一帧的摘要与同一组亮度字节按 NV12 口径算出的亮度部分相同：亮度 0、1、2、3、4、5、6、7
   （4x2），色度整块填 0xCD 也不进摘要。期望值是标准 MD5 工具算的这 8 个字节的摘要。 */
static void
TestConfMd5Mono (void)
{
  static const uint8_t k_y[8] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u };
  static const uint8_t k_uv[4] = { 0xCDu, 0xCDu, 0xCDu, 0xCDu };
  VDC_HASH H;
  VDC_FRAME F;
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  char Hex[VPA_MD5_HEX_BYTES];
  int Ok = 1;

  g_why[0] = '\0';
  memset (&F, 0, sizeof (F));
  F.Luma   = k_y;
  F.Chroma = k_uv;
  F.Stride = 4u;
  F.Width  = 4u;
  F.Height = 2u;
  F.Layout = VDC_LAYOUT_MONO;
  VdcHashInit (&H);
  VdcHashFrame (&H, &F, Digest);
  VdcHex (Digest, Hex);
  Ok = Ok && ExpectAv1Str ("mono md5", Hex, "3677509751ccf61539174d2b9635a7bf");
  Ok = Ok && ExpectU32 ("mono md5 is not the nv12 one",
                        (uint32_t)(strcmp (Hex, "728ff8baa06524009c96451a2b225637") != 0), 1u);
  Expect ("conf-md5-mono", Ok);
}

/* -grid 的块边长：从 4 起翻倍到格数不超过 2048。352x288 取 8（44 × 36 = 1584 格），1920x1080 取 32
   （60 × 34 = 2040 格；16 时 120 × 68 = 8160 格），4096x2176 取 128（64 时 64 × 34 = 2176 格，超了）。 */
static void
TestConfGridBlock (void)
{
  int Ok = 1;

  g_why[0] = '\0';
  Ok = Ok && ExpectU32 ("grid block 16x16", VdcGridBlock (16u, 16u), 4u);
  Ok = Ok && ExpectU32 ("grid block 352x288", VdcGridBlock (352u, 288u), 8u);
  Ok = Ok && ExpectU32 ("grid block 1920x1080", VdcGridBlock (1920u, 1080u), 32u);
  Ok = Ok && ExpectU32 ("grid block 4096x2176", VdcGridBlock (4096u, 2176u), 128u);
  Expect ("conf-grid-block", Ok);
}

/* -grid 的 8 位网格：6x4 的 NV12（行距 8），亮度 Y[y][x] = 16y + 3x，色度 U = 0x80 + 4y + x、
   V = 0x10 + 8y + 2x。期望串由电脑上同口径的脚本（逐样本 32 位 FNV-1a、高低两半异或）算出：
   亮度块 4 时一行两格（第二格只有 2 列宽），块 2 时 3 × 2 格；色度块 2 与块 1。Cap 不够时返回 0、
   输出为空串。 */
static void
TestConfGridNv12 (void)
{
  uint8_t   Luma[8u * 4u];
  uint8_t   Chroma[8u * 2u];
  VDC_FRAME F;
  char      Out[64];
  uint32_t  X;
  uint32_t  Y;
  int       Ok = 1;

  g_why[0] = '\0';
  memset (Luma, 0xEE, sizeof (Luma));
  memset (Chroma, 0xEE, sizeof (Chroma));
  for (Y = 0u; Y < 4u; Y++) {
    for (X = 0u; X < 6u; X++) {
      Luma[Y * 8u + X] = (uint8_t)(Y * 16u + X * 3u);
    }
  }
  for (Y = 0u; Y < 2u; Y++) {
    for (X = 0u; X < 3u; X++) {
      Chroma[Y * 8u + 2u * X] = (uint8_t)(0x80u + Y * 4u + X);
      Chroma[Y * 8u + 2u * X + 1u] = (uint8_t)(0x10u + Y * 8u + X * 2u);
    }
  }
  memset (&F, 0, sizeof (F));
  F.Luma   = Luma;
  F.Chroma = Chroma;
  F.Stride = 8u;
  F.Width  = 6u;
  F.Height = 4u;
  F.Layout = VDC_LAYOUT_NV12;
  Ok = Ok && ExpectU32 ("grid y4 len", (uint32_t)VdcGridLine (&F, 0u, 4u, Out, sizeof (Out)), 8u);
  Ok = Ok && ExpectAv1Str ("grid y4", Out, "5b97088a");
  Ok = Ok && ExpectU32 ("grid y2 len", (uint32_t)VdcGridLine (&F, 0u, 2u, Out, sizeof (Out)), 25u);
  Ok = Ok && ExpectAv1Str ("grid y2", Out, "1337a439995c/ecb79587d34d");
  (void)VdcGridLine (&F, 1u, 2u, Out, sizeof (Out));
  Ok = Ok && ExpectAv1Str ("grid u2", Out, "a2335144");
  (void)VdcGridLine (&F, 2u, 2u, Out, sizeof (Out));
  Ok = Ok && ExpectAv1Str ("grid v2", Out, "64e67559");
  (void)VdcGridLine (&F, 1u, 1u, Out, sizeof (Out));
  Ok = Ok && ExpectAv1Str ("grid u1", Out, "1694160711ce/0c580bcb1372");
  Ok = Ok && ExpectU32 ("grid short cap", (uint32_t)VdcGridLine (&F, 0u, 2u, Out, 25u), 0u);
  Ok = Ok && ExpectAv1Str ("grid short cap out", Out, "");
  Ok = Ok && ExpectU32 ("grid exact cap", (uint32_t)VdcGridLine (&F, 0u, 2u, Out, 26u), 25u);
  Luma[3u * 8u + 5u] ^= 1u;
  (void)VdcGridLine (&F, 0u, 2u, Out, sizeof (Out));
  Ok = Ok && ExpectAv1Str ("grid y2 one sample", Out, "1337a439995c/ecb79587d0da");
  Expect ("conf-grid-nv12", Ok);
}

/* -grid 的 10 位网格：沿用 conf-md5-p010 与 conf-md5-rk10 的 4x2 字节（同一组 10 位样值的两种排法），
   每个样值按 16 位小端的两个字节进摘要，两种排法的网格逐字相同；只吃低字节时（当 8 位算）亮度块 2
   会得 b20c515a，不是这个值。 */
static void
TestConfGridTenBit (void)
{
  static const uint8_t k_p010_y[16] = {
    0x00u, 0x00u, 0x40u, 0x00u, 0x80u, 0x00u, 0xC0u, 0x00u,
    0x00u, 0x80u, 0xC0u, 0xFFu, 0x00u, 0x10u, 0x00u, 0xEBu
  };
  static const uint8_t k_p010_uv[8] = { 0x00u, 0x80u, 0x00u, 0xF0u, 0x00u, 0x10u, 0x00u, 0x70u };
  static const uint8_t k_rk10_y[10] = {
    0x00u, 0x04u, 0x20u, 0xC0u, 0x00u,
    0x00u, 0xFEu, 0x0Fu, 0x04u, 0xEBu
  };
  static const uint8_t k_rk10_uv[5] = { 0x00u, 0x02u, 0x0Fu, 0x04u, 0x70u };
  VDC_FRAME F;
  char      Out[32];
  uint32_t  L;
  int       Ok = 1;

  g_why[0] = '\0';
  for (L = 0u; L < 2u; L++) {
    memset (&F, 0, sizeof (F));
    F.Luma   = (L == 0u) ? k_p010_y : k_rk10_y;
    F.Chroma = (L == 0u) ? k_p010_uv : k_rk10_uv;
    F.Stride = (L == 0u) ? 8u : 5u;
    F.Width  = 4u;
    F.Height = 2u;
    F.Layout = (L == 0u) ? VDC_LAYOUT_P010 : VDC_LAYOUT_RK10;
    (void)VdcGridLine (&F, 0u, 2u, Out, sizeof (Out));
    Ok = Ok && ExpectAv1Str ((L == 0u) ? "p010 grid y2" : "rk10 grid y2", Out, "94821fe8");
    (void)VdcGridLine (&F, 0u, 4u, Out, sizeof (Out));
    Ok = Ok && ExpectAv1Str ((L == 0u) ? "p010 grid y4" : "rk10 grid y4", Out, "c9b7");
    (void)VdcGridLine (&F, 1u, 1u, Out, sizeof (Out));
    Ok = Ok && ExpectAv1Str ((L == 0u) ? "p010 grid u1" : "rk10 grid u1", Out, "9bd16d5a");
    (void)VdcGridLine (&F, 2u, 1u, Out, sizeof (Out));
    Ok = Ok && ExpectAv1Str ((L == 0u) ? "p010 grid v1" : "rk10 grid v1", Out, "48ce49e0");
  }
  Expect ("conf-grid-10bit", Ok);
}

/* -rect 的取值与样值行。解析：Argon test9228 输出 2 的色度一块（"2:u:0,32,16,13"）各字段照写；宽 0、宽 129、
   高 257、平面 w、少一个逗号、末尾多字符、空值都拒绝；宽 128、高 256 收下。样值行：conf-grid-nv12 的 6x4
   NV12（Y[y][x] = 16y + 3x，U = 0x80 + 4y + x，V = 0x10 + 8y + 2x）亮度第 1 行从 x 2 起取 3 个是 22 25 28
   （十六进制 016 019 01c）；宽超出平面时裁到第 5 列；色度第 1 行 U 取 2 个是 084 085，V 第 0 行从 x 1 起是 012 014；
   起点在平面外（x 6、色度 y 2）返回 0；Cap 恰好 4 × 宽时写得下，少 1 时返回 0。10 位取 conf-grid-10bit
   的 P010 与 RK 紧凑两种排法：亮度第 1 行 200 3ff 040 3ac，U 200 040、V 3c0 1c0，两种排法相同。 */
static void
TestConfRect (void)
{
  static const uint8_t k_p010_y[16] = {
    0x00u, 0x00u, 0x40u, 0x00u, 0x80u, 0x00u, 0xC0u, 0x00u,
    0x00u, 0x80u, 0xC0u, 0xFFu, 0x00u, 0x10u, 0x00u, 0xEBu
  };
  static const uint8_t k_p010_uv[8] = { 0x00u, 0x80u, 0x00u, 0xF0u, 0x00u, 0x10u, 0x00u, 0x70u };
  static const uint8_t k_rk10_y[10] = {
    0x00u, 0x04u, 0x20u, 0xC0u, 0x00u,
    0x00u, 0xFEu, 0x0Fu, 0x04u, 0xEBu
  };
  static const uint8_t k_rk10_uv[5] = { 0x00u, 0x02u, 0x0Fu, 0x04u, 0x70u };
  uint8_t   Luma[8u * 4u];
  uint8_t   Chroma[8u * 2u];
  VDC_FRAME F;
  VDC_SAMPLE_RECT R;
  char      Out[64];
  uint32_t  X;
  uint32_t  Y;
  uint32_t  L;
  int       Ok = 1;

  g_why[0] = '\0';
  memset (&R, 0, sizeof (R));
  Ok = Ok && ExpectU32 ("rect parse", (uint32_t)VdcRectParse ("2:u:0,32,16,13", &R), 1u);
  Ok = Ok && ExpectU32 ("rect out", R.Out, 2u);
  Ok = Ok && ExpectU32 ("rect plane", R.Plane, 1u);
  Ok = Ok && ExpectU32 ("rect x", R.X, 0u);
  Ok = Ok && ExpectU32 ("rect y", R.Y, 32u);
  Ok = Ok && ExpectU32 ("rect w", R.W, 16u);
  Ok = Ok && ExpectU32 ("rect h", R.H, 13u);
  Ok = Ok && ExpectU32 ("rect output index", R.Dec, 0u);
  Ok = Ok && ExpectU32 ("rect dec parse", (uint32_t)VdcRectParse ("d4:y:120,136,24,24", &R), 1u);
  Ok = Ok && ExpectU32 ("rect dec flag", R.Dec, 1u);
  Ok = Ok && ExpectU32 ("rect dec index", R.Out, 4u);
  Ok = Ok && ExpectU32 ("rect dec x", R.X, 120u);
  Ok = Ok && ExpectU32 ("rect dec no number", (uint32_t)VdcRectParse ("d:y:0,0,4,4", &R), 0u);
  Ok = Ok && ExpectU32 ("rect dec twice", (uint32_t)VdcRectParse ("dd1:y:0,0,4,4", &R), 0u);
  Ok = Ok && ExpectU32 ("rect max", (uint32_t)VdcRectParse ("0:v:7,9,128,256", &R), 1u);
  Ok = Ok && ExpectU32 ("rect max plane", R.Plane, 2u);
  Ok = Ok && ExpectU32 ("rect max output index", R.Dec, 0u);
  Ok = Ok && ExpectU32 ("rect w0", (uint32_t)VdcRectParse ("0:y:0,0,0,4", &R), 0u);
  Ok = Ok && ExpectU32 ("rect w129", (uint32_t)VdcRectParse ("0:y:0,0,129,4", &R), 0u);
  Ok = Ok && ExpectU32 ("rect h257", (uint32_t)VdcRectParse ("0:y:0,0,4,257", &R), 0u);
  Ok = Ok && ExpectU32 ("rect plane w", (uint32_t)VdcRectParse ("0:w:0,0,4,4", &R), 0u);
  Ok = Ok && ExpectU32 ("rect three numbers", (uint32_t)VdcRectParse ("0:y:0,0,4", &R), 0u);
  Ok = Ok && ExpectU32 ("rect trailing", (uint32_t)VdcRectParse ("0:y:0,0,4,4x", &R), 0u);
  Ok = Ok && ExpectU32 ("rect empty", (uint32_t)VdcRectParse ("", &R), 0u);
  Ok = Ok && ExpectU32 ("rect kept", R.Plane, 2u);

  memset (Luma, 0xEE, sizeof (Luma));
  memset (Chroma, 0xEE, sizeof (Chroma));
  for (Y = 0u; Y < 4u; Y++) {
    for (X = 0u; X < 6u; X++) {
      Luma[Y * 8u + X] = (uint8_t)(Y * 16u + X * 3u);
    }
  }
  for (Y = 0u; Y < 2u; Y++) {
    for (X = 0u; X < 3u; X++) {
      Chroma[Y * 8u + 2u * X] = (uint8_t)(0x80u + Y * 4u + X);
      Chroma[Y * 8u + 2u * X + 1u] = (uint8_t)(0x10u + Y * 8u + X * 2u);
    }
  }
  memset (&F, 0, sizeof (F));
  F.Luma   = Luma;
  F.Chroma = Chroma;
  F.Stride = 8u;
  F.Width  = 6u;
  F.Height = 4u;
  F.Layout = VDC_LAYOUT_NV12;
  Ok = Ok && ExpectU32 ("rect y len", (uint32_t)VdcRectLine (&F, 0u, 2u, 1u, 3u, Out, sizeof (Out)), 11u);
  Ok = Ok && ExpectAv1Str ("rect y", Out, "016 019 01c");
  (void)VdcRectLine (&F, 0u, 4u, 3u, 9u, Out, sizeof (Out));
  Ok = Ok && ExpectAv1Str ("rect y clipped", Out, "03c 03f");
  (void)VdcRectLine (&F, 1u, 0u, 1u, 2u, Out, sizeof (Out));
  Ok = Ok && ExpectAv1Str ("rect u", Out, "084 085");
  (void)VdcRectLine (&F, 2u, 1u, 0u, 5u, Out, sizeof (Out));
  Ok = Ok && ExpectAv1Str ("rect v", Out, "012 014");
  Ok = Ok && ExpectU32 ("rect x outside", (uint32_t)VdcRectLine (&F, 0u, 6u, 0u, 1u, Out, sizeof (Out)), 0u);
  Ok = Ok && ExpectU32 ("rect chroma y outside", (uint32_t)VdcRectLine (&F, 1u, 0u, 2u, 1u, Out, sizeof (Out)), 0u);
  Ok = Ok && ExpectU32 ("rect exact cap", (uint32_t)VdcRectLine (&F, 0u, 0u, 0u, 3u, Out, 12u), 11u);
  Ok = Ok && ExpectU32 ("rect short cap", (uint32_t)VdcRectLine (&F, 0u, 0u, 0u, 3u, Out, 11u), 0u);
  Ok = Ok && ExpectAv1Str ("rect short cap out", Out, "");

  for (L = 0u; L < 2u; L++) {
    memset (&F, 0, sizeof (F));
    F.Luma   = (L == 0u) ? k_p010_y : k_rk10_y;
    F.Chroma = (L == 0u) ? k_p010_uv : k_rk10_uv;
    F.Stride = (L == 0u) ? 8u : 5u;
    F.Width  = 4u;
    F.Height = 2u;
    F.Layout = (L == 0u) ? VDC_LAYOUT_P010 : VDC_LAYOUT_RK10;
    (void)VdcRectLine (&F, 0u, 0u, 1u, 4u, Out, sizeof (Out));
    Ok = Ok && ExpectAv1Str ((L == 0u) ? "p010 rect y" : "rk10 rect y", Out, "200 3ff 040 3ac");
    (void)VdcRectLine (&F, 1u, 0u, 0u, 2u, Out, sizeof (Out));
    Ok = Ok && ExpectAv1Str ((L == 0u) ? "p010 rect u" : "rk10 rect u", Out, "200 040");
    (void)VdcRectLine (&F, 2u, 0u, 0u, 2u, Out, sizeof (Out));
    Ok = Ok && ExpectAv1Str ((L == 0u) ? "p010 rect v" : "rk10 rect v", Out, "3c0 1c0");
  }
  Expect ("conf-rect", Ok);
}

/* AV1 组的表面摘要（Vpda1OutputMd5 的正文 Vpda1SurfaceMd5）与公共层的帧哈希对同一块表面
   逐字节相同。表面按 AV1 后处理器输出的排法拼：亮度在表面起点、色度在它的色度偏移，
   两个平面共用行距。8 位取 conf-md5-nv12 的 4x2 字节（行距 4、色度在第 8 字节），10 位取
   conf-md5-p010 的 4x2 字节（行距 8、色度在第 16 字节）。 */
static void
TestConfAv1Md5 (void)
{
  static const uint8_t k_nv12[12] = {
    0x00u, 0x01u, 0x02u, 0x03u, 0x04u, 0x05u, 0x06u, 0x07u,
    0x80u, 0x10u, 0x81u, 0x11u
  };
  static const uint8_t k_p010[24] = {
    0x00u, 0x00u, 0x40u, 0x00u, 0x80u, 0x00u, 0xC0u, 0x00u,
    0x00u, 0x80u, 0xC0u, 0xFFu, 0x00u, 0x10u, 0x00u, 0xEBu,
    0x00u, 0x80u, 0x00u, 0xF0u, 0x00u, 0x10u, 0x00u, 0x70u
  };
  VDC_HASH H;
  VDC_FRAME F;
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  char HexAv1[VPA_MD5_HEX_BYTES];
  char HexConf[VPA_MD5_HEX_BYTES];
  int Ok = 1;

  g_why[0] = '\0';

  /* 8 位：AV1 的 NV12 表面是亮度在起点、色度在色度偏移，两个平面共用行距。 */
  memset (&F, 0, sizeof (F));
  F.Luma = k_nv12;
  F.Chroma = k_nv12 + 8u;
  F.Stride = 4u;
  F.Width = 4u;
  F.Height = 2u;
  F.Layout = VDC_LAYOUT_NV12;
  Vpda1SurfaceMd5 (k_nv12, 4u, 8u, 4u, 2u, 8u, HexAv1);
  Ok = Ok && ExpectAv1Str ("av1 nv12 md5", HexAv1, "728ff8baa06524009c96451a2b225637");
  VdcHashInit (&H);
  VdcHashFrame (&H, &F, Digest);
  VdcHex (Digest, HexConf);
  Ok = Ok && ExpectAv1Str ("av1 nv12 equals the conf md5", HexAv1, HexConf);

  /* 10 位：AV1 的 P010 表面，16 位样本、10 位在高端。 */
  memset (&F, 0, sizeof (F));
  F.Luma = k_p010;
  F.Chroma = k_p010 + 16u;
  F.Stride = 8u;
  F.Width = 4u;
  F.Height = 2u;
  F.Layout = VDC_LAYOUT_P010;
  Vpda1SurfaceMd5 (k_p010, 8u, 16u, 4u, 2u, 10u, HexAv1);
  Ok = Ok && ExpectAv1Str ("av1 p010 md5", HexAv1, "2b01a346aeed5bd9b6c0376fb208fd11");
  VdcHashInit (&H);
  VdcHashFrame (&H, &F, Digest);
  VdcHex (Digest, HexConf);
  Ok = Ok && ExpectAv1Str ("av1 p010 equals the conf md5", HexAv1, HexConf);

  Expect ("conf-av1-md5", Ok);
}

/* VP9 组的取样本函数 Vpp9Sample10（Vpd9CrcRow10 也用它）从开发板实测的 RK 紧凑 10 位行
   取样本，再按 I420 的 U、V 次序排成 P010 的 16 位样值、由公共层的帧哈希算，得与
   conf-md5-rk10-board 同一个摘要。表面与那个用例相同：亮度两行各 30 字节（行距 32）、
   色度一行 30 字节，宽 24、高 2。 */
static void
TestConfVp9Rk10Md5 (void)
{
  static const uint8_t k_board_y[32] = {
    0xB6u, 0x11u, 0x69u, 0xE9u, 0x6Du, 0x64u, 0x65u, 0x67u, 0xABu, 0xCBu, 0x06u, 0x57u, 0x7Bu, 0x9Cu, 0x28u, 0x94u,
    0x38u, 0x52u, 0x88u, 0x1Fu, 0x78u, 0xD0u, 0xF1u, 0x06u, 0x1Bu, 0x6Cu, 0xBCu, 0x41u, 0x87u, 0x1Cu, 0x6Au, 0x94u
  };
  static const uint8_t k_board_uv[32] = {
    0x53u, 0xCDu, 0x27u, 0x15u, 0x79u, 0x5Au, 0x91u, 0x87u, 0x54u, 0x7Cu, 0x49u, 0xE1u, 0x07u, 0x19u, 0x7Fu, 0xEAu,
    0x15u, 0x88u, 0x1Eu, 0x82u, 0xF1u, 0x19u, 0x18u, 0x1Fu, 0x81u, 0xF1u, 0x11u, 0x18u, 0x1Fu, 0x81u, 0xF1u, 0x11u
  };
  uint8_t Luma[64];
  uint8_t Chroma[32];
  uint8_t P010Luma[2u * 24u * 2u];
  uint8_t P010Chroma[12u * 2u * 2u];
  VDC_HASH H;
  VDC_FRAME F;
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  char HexVp9[VPA_MD5_HEX_BYTES];
  char HexConf[VPA_MD5_HEX_BYTES];
  uint32_t Row;
  uint32_t S;
  int Ok = 1;

  g_why[0] = '\0';
  memset (Luma, 0, sizeof (Luma));
  memset (Chroma, 0, sizeof (Chroma));
  memcpy (Luma, k_board_y, 30u);
  memcpy (Luma + 32u, k_board_y, 30u);
  memcpy (Chroma, k_board_uv, 30u);

  /* 经 VP9 组的取样本函数读出每一行的 24 个样本（已是 P010 的 16 位样值，左移 6 位），
     按行排进 P010 的字节。 */
  for (Row = 0u; Row < 2u; Row++) {
    for (S = 0u; S < 24u; S++) {
      uint16_t V = Vpp9Sample10 (Luma + (size_t)Row * 32u, S);

      P010Luma[((size_t)Row * 24u + S) * 2u] = (uint8_t)(V & 0xFFu);
      P010Luma[((size_t)Row * 24u + S) * 2u + 1u] = (uint8_t)(V >> 8);
    }
  }
  for (S = 0u; S < 12u; S++) {
    uint16_t U = Vpp9Sample10 (Chroma, 2u * S);
    uint16_t V = Vpp9Sample10 (Chroma, 2u * S + 1u);

    P010Chroma[S * 4u] = (uint8_t)(U & 0xFFu);
    P010Chroma[S * 4u + 1u] = (uint8_t)(U >> 8);
    P010Chroma[S * 4u + 2u] = (uint8_t)(V & 0xFFu);
    P010Chroma[S * 4u + 3u] = (uint8_t)(V >> 8);
  }

  memset (&F, 0, sizeof (F));
  F.Luma = P010Luma;
  F.Chroma = P010Chroma;
  F.Stride = 48u;
  F.Width = 24u;
  F.Height = 2u;
  F.Layout = VDC_LAYOUT_P010;
  VdcHashInit (&H);
  VdcHashFrame (&H, &F, Digest);
  VdcHex (Digest, HexVp9);
  Ok = Ok && ExpectAv1Str ("vp9 rk10 md5", HexVp9, "69a58f69df9938720768e34a850201b3");

  /* 同一块表面直接按 RK 紧凑 10 位交给公共层，摘要相同。 */
  memset (&F, 0, sizeof (F));
  F.Luma = Luma;
  F.Chroma = Chroma;
  F.Stride = 32u;
  F.Width = 24u;
  F.Height = 2u;
  F.Layout = VDC_LAYOUT_RK10;
  VdcHashInit (&H);
  VdcHashFrame (&H, &F, Digest);
  VdcHex (Digest, HexConf);
  Ok = Ok && ExpectAv1Str ("vp9 rk10 equals the conf md5", HexVp9, HexConf);

  Expect ("conf-vp9-rk10-md5", Ok);
}

/* 奇数尺寸：3x3 的 NV12，色度按 (3 + 1) / 2 = 2 列、(3 + 1) / 2 = 2 行取。亮度行距 4、
   每行第 4 字节填 0xEE，色度行距 4；0xEE 与色度第 2 行之后的字节不进 MD5。 */
static void
TestConfMd5OddSize (void)
{
  static const uint8_t k_y[12] = {
    10u, 11u, 12u, 0xEEu,
    13u, 14u, 15u, 0xEEu,
    16u, 17u, 18u, 0xEEu
  };
  static const uint8_t k_uv[8] = { 100u, 200u, 101u, 201u, 102u, 202u, 103u, 203u };
  VDC_HASH H;
  VDC_FRAME F;
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  char Hex[VPA_MD5_HEX_BYTES];
  int Ok = 1;

  g_why[0] = '\0';
  memset (&F, 0, sizeof (F));
  F.Luma   = k_y;
  F.Chroma = k_uv;
  F.Stride = 4u;
  F.Width  = 3u;
  F.Height = 3u;
  F.Layout = VDC_LAYOUT_NV12;
  VdcHashInit (&H);
  VdcHashFrame (&H, &F, Digest);
  VdcHex (Digest, Hex);
  Ok = Ok && ExpectAv1Str ("odd size md5", Hex, "cc4e132c1af46c286dd1e6421796e118");
  Expect ("conf-md5-odd-size", Ok);
}

/* 整段摘要：同一帧送两遍，整段上下文里的字节是这帧的字节接一遍，摘要与两帧首尾相接
   的 MD5 相同；逐帧摘要两遍相同。 */
static void
TestConfMd5Stream (void)
{
  static const uint8_t k_y[8] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u };
  static const uint8_t k_uv[4] = { 0x80u, 0x10u, 0x81u, 0x11u };
  VDC_HASH H;
  VDC_FRAME F;
  uint8_t First[VPA_MD5_DIGEST_BYTES];
  uint8_t Second[VPA_MD5_DIGEST_BYTES];
  uint8_t Whole[VPA_MD5_DIGEST_BYTES];
  char Hex[VPA_MD5_HEX_BYTES];
  int Ok = 1;

  g_why[0] = '\0';
  memset (&F, 0, sizeof (F));
  F.Luma   = k_y;
  F.Chroma = k_uv;
  F.Stride = 4u;
  F.Width  = 4u;
  F.Height = 2u;
  F.Layout = VDC_LAYOUT_NV12;
  VdcHashInit (&H);
  VdcHashFrame (&H, &F, First);
  VdcHashFrame (&H, &F, Second);
  VdcHashStreamFinal (&H, Whole);
  Ok = Ok && ExpectU32 ("frame digests equal", (uint32_t)(memcmp (First, Second, sizeof (First)) == 0), 1u);
  VdcHex (Whole, Hex);
  Ok = Ok && ExpectAv1Str ("stream md5", Hex, "5cedc2c9a2db2746c56e5a25bbd75673");
  Expect ("conf-md5-stream", Ok);
}

/* 把 32 位十六进制读进一条期望（用整段摘要的读入，顺带核它）。 */
static void
ConfEntryFromHex (VPA_MD5_ENTRY *Entry, const char *Hex)
{
  VDC_DIGEST D;
  size_t     Pos = 0u;

  memset (&D, 0, sizeof (D));
  if (VdcParseWholeDigest (Hex, strlen (Hex), &D, &Pos) != VDC_OK) {
    memset (Entry, 0, sizeof (*Entry));
    return;
  }
  memcpy (Entry->Digest, D.Digest, VPA_MD5_DIGEST_BYTES);
  memcpy (Entry->Hex, D.Hex, VPA_MD5_HEX_BYTES);
}

/* 对照：期望 [A、B、C]，送入 [A、C、B]。第一张错帧是 1，线索是这张帧的摘要在期望表里的
   第 2 项（次序被交换），结论 fail。 */
static void
TestConfVerdictOrder (void)
{
  static const char *const k_hex[3] = {
    "728ff8baa06524009c96451a2b225637",
    "2b01a346aeed5bd9b6c0376fb208fd11",
    "69a58f69df9938720768e34a850201b3"
  };
  VPA_MD5_ENTRY Entries[3];
  VDC_EXPECT E;
  VDC_VERDICT V;
  uint8_t Whole[VPA_MD5_DIGEST_BYTES];
  int Ok = 1;

  g_why[0] = '\0';
  memset (Entries, 0, sizeof (Entries));
  ConfEntryFromHex (&Entries[0], k_hex[0]);
  ConfEntryFromHex (&Entries[1], k_hex[1]);
  ConfEntryFromHex (&Entries[2], k_hex[2]);
  VdcExpectInit (&E);
  E.Entries = Entries;
  E.Count   = 3u;
  E.HasList = 1;
  VdcVerdictBegin (&V, &E);
  VdcVerdictFrame (&V, &E, Entries[0].Digest);
  VdcVerdictFrame (&V, &E, Entries[2].Digest);
  VdcVerdictFrame (&V, &E, Entries[1].Digest);
  VdcVerdictEnd (&V, &E, Whole);
  Ok = Ok && ExpectU32 ("output frames", V.OutputFrames, 3u);
  Ok = Ok && ExpectU32 ("expected frames", V.ExpectedFrames, 3u);
  Ok = Ok && ExpectU32 ("first bad", V.FirstBad, 1u);
  Ok = Ok && ExpectU32 ("clue index", V.FirstBadInWhole, 2u);
  Ok = Ok && ExpectU32 ("frames match", (uint32_t)V.FramesMatch, 0u);
  Ok = Ok && ExpectU32 ("whole no reference", (uint32_t)V.WholeMatches, (uint32_t)-1);
  Ok = Ok && ExpectU32 ("result fail", (uint32_t)VdcVerdictResult (&V), 0u);
  Expect ("conf-verdict-order", Ok);
}

/* 对照：期望 [A、B、C]，送入 [A、B]。帧数 2/3，结论 fail，第一张错帧为空。 */
static void
TestConfVerdictCount (void)
{
  VPA_MD5_ENTRY Entries[3];
  VDC_EXPECT E;
  VDC_VERDICT V;
  uint8_t Whole[VPA_MD5_DIGEST_BYTES];
  int Ok = 1;

  g_why[0] = '\0';
  memset (Entries, 0, sizeof (Entries));
  ConfEntryFromHex (&Entries[0], "728ff8baa06524009c96451a2b225637");
  ConfEntryFromHex (&Entries[1], "2b01a346aeed5bd9b6c0376fb208fd11");
  ConfEntryFromHex (&Entries[2], "69a58f69df9938720768e34a850201b3");
  VdcExpectInit (&E);
  E.Entries = Entries;
  E.Count   = 3u;
  E.HasList = 1;
  VdcVerdictBegin (&V, &E);
  VdcVerdictFrame (&V, &E, Entries[0].Digest);
  VdcVerdictFrame (&V, &E, Entries[1].Digest);
  VdcVerdictEnd (&V, &E, Whole);
  Ok = Ok && ExpectU32 ("output frames", V.OutputFrames, 2u);
  Ok = Ok && ExpectU32 ("expected frames", V.ExpectedFrames, 3u);
  Ok = Ok && ExpectU32 ("no bad frame", V.FirstBad, VDC_NO_INDEX);
  Ok = Ok && ExpectU32 ("frames match", (uint32_t)V.FramesMatch, 0u);
  Ok = Ok && ExpectU32 ("result fail", (uint32_t)VdcVerdictResult (&V), 0u);
  Expect ("conf-verdict-count", Ok);
}

/* 对照：整段。送入第 1 行的帧两遍，整段期望取对的那个摘要时相符、改掉末一位时不相符。
   没有逐帧清单时 FramesMatch 为 -1，结论只看整段。 */
static void
TestConfVerdictWhole (void)
{
  static const uint8_t k_y[8] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u };
  static const uint8_t k_uv[4] = { 0x80u, 0x10u, 0x81u, 0x11u };
  VDC_HASH H;
  VDC_FRAME F;
  VDC_EXPECT E;
  VDC_VERDICT V;
  VDC_DIGEST Want;
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  uint8_t Whole[VPA_MD5_DIGEST_BYTES];
  size_t Pos = 0u;
  int Ok = 1;

  g_why[0] = '\0';
  memset (&F, 0, sizeof (F));
  F.Luma   = k_y;
  F.Chroma = k_uv;
  F.Stride = 4u;
  F.Width  = 4u;
  F.Height = 2u;
  F.Layout = VDC_LAYOUT_NV12;

  VdcHashInit (&H);
  VdcHashFrame (&H, &F, Digest);
  VdcHashFrame (&H, &F, Digest);
  VdcHashStreamFinal (&H, Whole);

  memset (&Want, 0, sizeof (Want));
  Ok = Ok && ExpectU32 ("read whole",
                        (uint32_t)VdcParseWholeDigest ("5cedc2c9a2db2746c56e5a25bbd75673", 32u,
                                                       &Want, &Pos), (uint32_t)VDC_OK);
  VdcExpectInit (&E);
  E.Whole    = Want;
  E.HasWhole = 1;
  VdcVerdictBegin (&V, &E);
  VdcVerdictFrame (&V, &E, Digest);
  VdcVerdictFrame (&V, &E, Digest);
  VdcVerdictEnd (&V, &E, Whole);
  Ok = Ok && ExpectAv1Str ("computed whole", V.WholeHex, "5cedc2c9a2db2746c56e5a25bbd75673");
  Ok = Ok && ExpectU32 ("whole matches", (uint32_t)V.WholeMatches, 1u);
  Ok = Ok && ExpectU32 ("frames no reference", (uint32_t)V.FramesMatch, (uint32_t)-1);
  Ok = Ok && ExpectU32 ("result pass", (uint32_t)VdcVerdictResult (&V), 1u);

  /* 改掉末一位：不符。 */
  Ok = Ok && ExpectU32 ("read changed whole",
                        (uint32_t)VdcParseWholeDigest ("5cedc2c9a2db2746c56e5a25bbd75674", 32u,
                                                       &E.Whole, &Pos), (uint32_t)VDC_OK);
  VdcVerdictBegin (&V, &E);
  VdcVerdictFrame (&V, &E, Digest);
  VdcVerdictFrame (&V, &E, Digest);
  VdcVerdictEnd (&V, &E, Whole);
  Ok = Ok && ExpectU32 ("whole differs", (uint32_t)V.WholeMatches, 0u);
  Ok = Ok && ExpectU32 ("result fail", (uint32_t)VdcVerdictResult (&V), 0u);

  /* 一项参照都没有：结论 decoded（-1）。 */
  VdcExpectInit (&E);
  VdcVerdictBegin (&V, &E);
  VdcVerdictFrame (&V, &E, Digest);
  VdcVerdictEnd (&V, &E, Whole);
  Ok = Ok && ExpectU32 ("result decoded", (uint32_t)VdcVerdictResult (&V), (uint32_t)-1);
  Expect ("conf-verdict-whole", Ok);
}

/* 整段摘要的读入：大小写都收，写成小写；31 位与含非十六进制字符各报一个原因码，
   并写出出错处的偏移（从 0 计）。 */
static void
TestConfHex (void)
{
  VDC_DIGEST D;
  size_t Pos = 0u;
  int Ok = 1;

  g_why[0] = '\0';
  memset (&D, 0, sizeof (D));
  Ok = Ok && ExpectU32 ("upper accepted",
                        (uint32_t)VdcParseWholeDigest ("CD7E815EB47E8138FEC2185D4DE84304", 32u,
                                                       &D, &Pos), (uint32_t)VDC_OK);
  Ok = Ok && ExpectAv1Str ("lowercase", D.Hex, "cd7e815eb47e8138fec2185d4de84304");
  Ok = Ok && ExpectU32 ("short length",
                        (uint32_t)VdcParseWholeDigest ("CD7E815EB47E8138FEC2185D4DE8430", 31u,
                                                       &D, &Pos), (uint32_t)VDC_ERR_HEX_LEN);
  Ok = Ok && ExpectU32 ("bad char",
                        (uint32_t)VdcParseWholeDigest ("CD7Eg15EB47E8138FEC2185D4DE84304", 32u,
                                                       &D, &Pos), (uint32_t)VDC_ERR_HEX_CHAR);
  Ok = Ok && ExpectU32 ("bad char at 4", (uint32_t)Pos, 4u);
  Expect ("conf-hex", Ok);
}

/* 两种真实清单行：libvpx 的 .webm.md5 与 libaom 的 .md5 各一行（摘要、两个空格、文件名）。 */
static void
TestConfMd5Lines (void)
{
  static const char k_list[] =
    "69f9028d52f95d2e7f986c57b19fc018  vp90-2-02-size-66x66-66x66-0001.i420\n"
    "0fb188f9f479022efebd0099578906b6  av1-1-b8-01-size-66x66.ivf-66x66-0001.i420\n";
  VPA_MD5_ENTRY Entries[4];
  uint32_t Count = 0u;
  int Ok = 1;

  g_why[0] = '\0';
  memset (Entries, 0, sizeof (Entries));
  Ok = Ok && ExpectU32 ("parse lines",
                        (uint32_t)VdcParseFrameList (k_list, strlen (k_list), Entries, 4u, &Count),
                        (uint32_t)VDC_OK);
  Ok = Ok && ExpectU32 ("line count", Count, 2u);
  Ok = Ok && ExpectAv1Str ("libvpx digest", Entries[0].Hex, "69f9028d52f95d2e7f986c57b19fc018");
  Ok = Ok && ExpectAv1Str ("libaom digest", Entries[1].Hex, "0fb188f9f479022efebd0099578906b6");
  /* 容量不足时转成 VDC_ERR_CAPACITY。 */
  Ok = Ok && ExpectU32 ("capacity",
                        (uint32_t)VdcParseFrameList (k_list, strlen (k_list), Entries, 1u, &Count),
                        (uint32_t)VDC_ERR_CAPACITY);
  Expect ("conf-md5-lines", Ok);
}

/*
 * 逐帧清单按文件的实际行数分配，不设固定上限（VdcCountFrameLines 与 VdcLoadFrameList）。
 * 三段的输入：
 *   - CVPA1_TOSHIBA_B 的逐帧清单原样嵌入（开发板实测：352x288 90 帧；按 64 项的表读它时
 *     这一段报 "more lines than the table holds"）。第 1 项与第 90 项的摘要与文件第 1、90 行相同。
 *   - 400 行合成清单，摘要取帧号的十六进制补零到 32 位。
 *   - 三行、第二行是 xyz：回 VDC_ERR_TEXT，且不留表。
 */
static void
TestConfFrameList (void)
{
  /* 开发板实测：CVPA1_TOSHIBA_B.md5 的 90 行，原样嵌入。 */
  static const char k_board90[] =
    "031352e8f142ba6839551c0e35ac21f7  CVPA1_TOSHIBA_B-352x288-0001.i420\n"
    "55812a168b3fd138c0ec66e28d95b2c4  CVPA1_TOSHIBA_B-352x288-0002.i420\n"
    "fe6dc8c16b2f37415083b67fc64d7473  CVPA1_TOSHIBA_B-352x288-0003.i420\n"
    "bada1748a8fb7d0beb74d817c5589825  CVPA1_TOSHIBA_B-352x288-0004.i420\n"
    "d31ebe7175b7988c4486befe113a8879  CVPA1_TOSHIBA_B-352x288-0005.i420\n"
    "29de96c623779ff1c69000d4ea4c8409  CVPA1_TOSHIBA_B-352x288-0006.i420\n"
    "f0e6ffcbba34bd306344c96f28a5967f  CVPA1_TOSHIBA_B-352x288-0007.i420\n"
    "3b9a6549c05b4060f05ee3c591d450e9  CVPA1_TOSHIBA_B-352x288-0008.i420\n"
    "1879feb61de0973881a906ac621aecf0  CVPA1_TOSHIBA_B-352x288-0009.i420\n"
    "f6e79bf9ce6d84d00d88f992608417b4  CVPA1_TOSHIBA_B-352x288-0010.i420\n"
    "94914688b963533ae3159b80affa679a  CVPA1_TOSHIBA_B-352x288-0011.i420\n"
    "d9dcb35d988af4164a8daa3c62e86a97  CVPA1_TOSHIBA_B-352x288-0012.i420\n"
    "56b7c69e5e83ce85b24697e1bdd66081  CVPA1_TOSHIBA_B-352x288-0013.i420\n"
    "0bac9ca8379d1633d95de5f2322ca542  CVPA1_TOSHIBA_B-352x288-0014.i420\n"
    "bee62a11fe41e76c7a43425105905253  CVPA1_TOSHIBA_B-352x288-0015.i420\n"
    "6a6da2d6ad17aa210128dd345fdf6d1e  CVPA1_TOSHIBA_B-352x288-0016.i420\n"
    "a12b01bbc46ed2546b75f78f1a17231a  CVPA1_TOSHIBA_B-352x288-0017.i420\n"
    "9c4b1af302566c034c3f788892d4d561  CVPA1_TOSHIBA_B-352x288-0018.i420\n"
    "61b00dc66461b5e252f8225868ac6e59  CVPA1_TOSHIBA_B-352x288-0019.i420\n"
    "fc985e328c67a1f078e2fc82048964bf  CVPA1_TOSHIBA_B-352x288-0020.i420\n"
    "d014bfd3d47008f41f0e6ee5adc325f4  CVPA1_TOSHIBA_B-352x288-0021.i420\n"
    "e0d06a5d905871fec88687f8e00162ac  CVPA1_TOSHIBA_B-352x288-0022.i420\n"
    "2ffadbcf4d61d4c11d9304a0cb14bbef  CVPA1_TOSHIBA_B-352x288-0023.i420\n"
    "82689d0da251afa31cefd9c6a2060ad7  CVPA1_TOSHIBA_B-352x288-0024.i420\n"
    "e0ef88cb8cb3d10cc16f78e6a2e671dd  CVPA1_TOSHIBA_B-352x288-0025.i420\n"
    "bd371a6820e9a27f82cc60bd350c2411  CVPA1_TOSHIBA_B-352x288-0026.i420\n"
    "701613fd7af99e2cc562868cb73d4d34  CVPA1_TOSHIBA_B-352x288-0027.i420\n"
    "39b14272ee89e9eaf85683104c042dff  CVPA1_TOSHIBA_B-352x288-0028.i420\n"
    "9b50c23cb6feb612451e8e0b456d6512  CVPA1_TOSHIBA_B-352x288-0029.i420\n"
    "76e095cdc7676824698834614c7c532c  CVPA1_TOSHIBA_B-352x288-0030.i420\n"
    "8e6ec8f592c541fce2112416247b3a11  CVPA1_TOSHIBA_B-352x288-0031.i420\n"
    "ab42fefbe7a7bf1c2c249f75aab79269  CVPA1_TOSHIBA_B-352x288-0032.i420\n"
    "d79b2a63f89c10f2a6def98692e3d228  CVPA1_TOSHIBA_B-352x288-0033.i420\n"
    "4ec5180b42f4bfb47ff9c23976fcd748  CVPA1_TOSHIBA_B-352x288-0034.i420\n"
    "6f8bac10448296f5642e20e4b73ab558  CVPA1_TOSHIBA_B-352x288-0035.i420\n"
    "5301ea8eb47ac19b6a7c6387d52a486f  CVPA1_TOSHIBA_B-352x288-0036.i420\n"
    "5407762ed862d1d6d896bb9e9cd980ed  CVPA1_TOSHIBA_B-352x288-0037.i420\n"
    "3c16907b730c8fa53d5b0de33ed077e1  CVPA1_TOSHIBA_B-352x288-0038.i420\n"
    "31a5b56f3c8127709818b8f3268983e7  CVPA1_TOSHIBA_B-352x288-0039.i420\n"
    "4275e58b20e3f3b9c5af6acd642b9665  CVPA1_TOSHIBA_B-352x288-0040.i420\n"
    "adef5cee7580eaf6f32dd0413e445e5f  CVPA1_TOSHIBA_B-352x288-0041.i420\n"
    "1ae4755c8540ba4f213e5bf829883da0  CVPA1_TOSHIBA_B-352x288-0042.i420\n"
    "0ca8b567f595a30bfe036124266af73d  CVPA1_TOSHIBA_B-352x288-0043.i420\n"
    "33974a48384cfbc0ce1f11d6fee01f02  CVPA1_TOSHIBA_B-352x288-0044.i420\n"
    "f7b5a7ac073f14bf2a65865025a7a1f6  CVPA1_TOSHIBA_B-352x288-0045.i420\n"
    "cc12067a8d933ec4967d876e4d89bb53  CVPA1_TOSHIBA_B-352x288-0046.i420\n"
    "b0452f45d9ab77fd7f7bf2bd578029d3  CVPA1_TOSHIBA_B-352x288-0047.i420\n"
    "ba0a1035a5a1f5b976b9bcae27e7ca30  CVPA1_TOSHIBA_B-352x288-0048.i420\n"
    "e5cb992d431eaff034ab2fe05cd16429  CVPA1_TOSHIBA_B-352x288-0049.i420\n"
    "6ab6f8acf1fd1988f60733d79828bb3a  CVPA1_TOSHIBA_B-352x288-0050.i420\n"
    "933da8f4312c1210425bdcf0b5a6f781  CVPA1_TOSHIBA_B-352x288-0051.i420\n"
    "a7466211be8ea6f205a87ffe28924d2c  CVPA1_TOSHIBA_B-352x288-0052.i420\n"
    "8674b4562df61cc3c82d30f34495657f  CVPA1_TOSHIBA_B-352x288-0053.i420\n"
    "75a62af636278dad6b8addb296fd1a5e  CVPA1_TOSHIBA_B-352x288-0054.i420\n"
    "1855e6377578c79f1493bec5e4558558  CVPA1_TOSHIBA_B-352x288-0055.i420\n"
    "26f37d16cb6961a55299986e7df82041  CVPA1_TOSHIBA_B-352x288-0056.i420\n"
    "ea7891b921b4588c3ef8059c272461e1  CVPA1_TOSHIBA_B-352x288-0057.i420\n"
    "c0fce8671fc28c05b1eb9ac9be158be8  CVPA1_TOSHIBA_B-352x288-0058.i420\n"
    "08e6578e34dc154460599d3fc9512bfd  CVPA1_TOSHIBA_B-352x288-0059.i420\n"
    "583f220bb09df17e56e47835531697c4  CVPA1_TOSHIBA_B-352x288-0060.i420\n"
    "be3964e2a86f90ce5e9f024c73472cec  CVPA1_TOSHIBA_B-352x288-0061.i420\n"
    "d79a6d0aa6c49d7600109bf31c4d1396  CVPA1_TOSHIBA_B-352x288-0062.i420\n"
    "2b03e3027375487dfe53e58afcd3fb5d  CVPA1_TOSHIBA_B-352x288-0063.i420\n"
    "15ef726c6be904422bfb4b9c90e95c03  CVPA1_TOSHIBA_B-352x288-0064.i420\n"
    "11e303544c9ec140ab289adefa3874fa  CVPA1_TOSHIBA_B-352x288-0065.i420\n"
    "535fff86ffaa530fb8364b633e44a702  CVPA1_TOSHIBA_B-352x288-0066.i420\n"
    "ca856d602daed704bca3b1939da31798  CVPA1_TOSHIBA_B-352x288-0067.i420\n"
    "eca5be3dbf4d2c79b986e87a6ac586ed  CVPA1_TOSHIBA_B-352x288-0068.i420\n"
    "fac8b298c8c3ddf207c70be1cba1edd9  CVPA1_TOSHIBA_B-352x288-0069.i420\n"
    "717c1530aad3c3251a58d1e6a3e8abb0  CVPA1_TOSHIBA_B-352x288-0070.i420\n"
    "008e6c3a78927d0c5850cdd07d5e0d54  CVPA1_TOSHIBA_B-352x288-0071.i420\n"
    "9a7ef18769201db4a0795f6fec89e622  CVPA1_TOSHIBA_B-352x288-0072.i420\n"
    "17c77b50ebcb541fa2dbab263d281f31  CVPA1_TOSHIBA_B-352x288-0073.i420\n"
    "bcc776a5d8e88d8176ee1f74dd28edc0  CVPA1_TOSHIBA_B-352x288-0074.i420\n"
    "8fd776d72336cbcde131c512fc92207e  CVPA1_TOSHIBA_B-352x288-0075.i420\n"
    "41fb0d661734eeabd77b6dfca4a85bf1  CVPA1_TOSHIBA_B-352x288-0076.i420\n"
    "9fd6d870c7ef36aa7d637bddc31457cd  CVPA1_TOSHIBA_B-352x288-0077.i420\n"
    "a79b22d288903a09ff84cbdff715ab91  CVPA1_TOSHIBA_B-352x288-0078.i420\n"
    "c93019d80f0d8f3847ac82729eb5ca3e  CVPA1_TOSHIBA_B-352x288-0079.i420\n"
    "30179b995de935b89dcc38b389f87d08  CVPA1_TOSHIBA_B-352x288-0080.i420\n"
    "438291de24ce0fc13b79baac16022ef8  CVPA1_TOSHIBA_B-352x288-0081.i420\n"
    "a872d53ec652be746c809f13c1788e01  CVPA1_TOSHIBA_B-352x288-0082.i420\n"
    "b3871de59d11039c4083c21b12d14457  CVPA1_TOSHIBA_B-352x288-0083.i420\n"
    "b7b490e9793a94a801ec45e89fdb3acf  CVPA1_TOSHIBA_B-352x288-0084.i420\n"
    "8a8f84f12fb9b7328af406f9c0ad0df4  CVPA1_TOSHIBA_B-352x288-0085.i420\n"
    "c7d0493d8d2c9f1dbab90c332b7fc108  CVPA1_TOSHIBA_B-352x288-0086.i420\n"
    "8341271164cad7c60b24d332bcd19ec9  CVPA1_TOSHIBA_B-352x288-0087.i420\n"
    "b38cb3cd438a21293e462bd8ddd952c0  CVPA1_TOSHIBA_B-352x288-0088.i420\n"
    "bd372d33cdfd70fe65d425fff1f67b47  CVPA1_TOSHIBA_B-352x288-0089.i420\n"
    "6f97166c62a34ac750cbb979beff947b  CVPA1_TOSHIBA_B-352x288-0090.i420\n";
  static const char k_bad[] =
    "031352e8f142ba6839551c0e35ac21f7  CVPA1_TOSHIBA_B-352x288-0001.i420\n"
    "xyz\n"
    "6f97166c62a34ac750cbb979beff947b  CVPA1_TOSHIBA_B-352x288-0090.i420\n";
  VPA_MD5_ENTRY  Small[VPA_MD5_TEXT_MAX_ENTRIES];
  VPA_MD5_ENTRY *Entries = NULL;
  char          *Synth = NULL;
  size_t         Cap = 400u * 64u;
  size_t         Len = 0u;
  uint32_t       Count = 0u;
  uint32_t       I;
  int            Rc;
  int            Ok;

  g_why[0] = '\0';

  /* 90 行：数行数、按行数分配、解析，第 1 项与第 90 项对上文件的首末行。 */
  Ok = ExpectU32 ("board lines", (uint32_t)VdcCountFrameLines (k_board90, sizeof (k_board90) - 1u), 90u);
  Rc = VdcLoadFrameList (k_board90, sizeof (k_board90) - 1u, "CVPA1_TOSHIBA_B.md5", &Entries, &Count,
                         g_why, sizeof (g_why));
  Ok = Ok && ExpectU32 ("board rc", (uint32_t)Rc, (uint32_t)VDC_OK);
  Ok = Ok && ExpectU32 ("board entries", Count, 90u);
  if (Entries == NULL) {
    Why ("no table was returned for the 90-line list");
    Ok = 0;
  } else {
    Ok = Ok && ExpectAv1Str ("board first", Entries[0].Hex, "031352e8f142ba6839551c0e35ac21f7");
    Ok = Ok && ExpectAv1Str ("board last", Entries[89].Hex, "6f97166c62a34ac750cbb979beff947b");
  }
  VdcFrameListFree (Entries);
  /* 64 项定长表在这份清单上容纳不下（这一段在开发板上报的就是这一条）。 */
  Ok = Ok && ExpectU32 ("64-entry table",
                        (uint32_t)VdcParseFrameList (k_board90, sizeof (k_board90) - 1u, Small,
                                                     VPA_MD5_TEXT_MAX_ENTRIES, &Count),
                        (uint32_t)VDC_ERR_CAPACITY);
  Expect ("conf-list-90", Ok);

  /* 400 行合成清单：摘要是帧号补零到 32 位的十六进制。 */
  g_why[0] = '\0';
  Ok = 1;
  Synth = (char *)malloc (Cap);
  if (Synth == NULL) {
    Why ("malloc failed for the 400-line list");
    Expect ("conf-list-400", 0);
  } else {
    for (I = 0u; I < 400u; I++) {
      int N = snprintf (Synth + Len, Cap - Len, "%032x  frame-%04u.i420\n", (unsigned)I, (unsigned)I);

      if ((N <= 0) || ((size_t)N >= (Cap - Len))) {
        break;
      }
      Len += (size_t)N;
    }
    Ok = ExpectU32 ("synthetic lines", (uint32_t)VdcCountFrameLines (Synth, Len), 400u);
    Ok = Ok && ExpectU32 ("synthetic size", (uint32_t)Len, 400u * 50u);
    Rc = VdcLoadFrameList (Synth, Len, "conf-400.md5", &Entries, &Count, g_why, sizeof (g_why));
    Ok = Ok && ExpectU32 ("synthetic rc", (uint32_t)Rc, (uint32_t)VDC_OK);
    Ok = Ok && ExpectU32 ("synthetic entries", Count, 400u);
    if (Entries == NULL) {
      Why ("no table was returned for the 400-line list");
      Ok = 0;
    } else {
      Ok = Ok && ExpectAv1Str ("synthetic first", Entries[0].Hex, "00000000000000000000000000000000");
      Ok = Ok && ExpectAv1Str ("synthetic last", Entries[399].Hex, "0000000000000000000000000000018f");
    }
    VdcFrameListFree (Entries);
    free (Synth);
    Expect ("conf-list-400", Ok);
  }

  /* 三行、第二行是 xyz：格式错，回 VDC_ERR_TEXT，且不留表。 */
  g_why[0] = '\0';
  Ok = ExpectU32 ("bad lines", (uint32_t)VdcCountFrameLines (k_bad, sizeof (k_bad) - 1u), 3u);
  Rc = VdcLoadFrameList (k_bad, sizeof (k_bad) - 1u, "conf-bad.md5", &Entries, &Count, g_why, sizeof (g_why));
  Ok = Ok && ExpectU32 ("bad rc", (uint32_t)Rc, (uint32_t)VDC_ERR_TEXT);
  Ok = Ok && ExpectU32 ("bad count", Count, 0u);
  Ok = Ok && ExpectU32 ("bad table", (uint32_t)(Entries == NULL), 1u);
  Expect ("conf-list-bad", Ok);
}

/* 容器嗅探与段名。 */
static void
TestConfSniff (void)
{
  static const uint8_t k_ivf[8]  = { 0x44u, 0x4Bu, 0x49u, 0x46u, 0u, 0u, 0u, 0u };
  static const uint8_t k_webm[8] = { 0x1Au, 0x45u, 0xDFu, 0xA3u, 0x84u, 0x42u, 0x86u, 0x81u };
  static const uint8_t k_avc4[5] = { 0x00u, 0x00u, 0x00u, 0x01u, 0x67u };
  static const uint8_t k_avc3[4] = { 0x00u, 0x00u, 0x01u, 0x40u };
  static const uint8_t k_none[4] = { 0x12u, 0x34u, 0x56u, 0x78u };
  /* JPEG：SOI 之后的一段量化表里带着 00 00 01（真实码流的 DQT 常有这样的值）：仍按 SOI 认 JPEG，
     不当成 Annex B。 */
  static const uint8_t k_jpeg[8] = { 0xFFu, 0xD8u, 0xFFu, 0xDBu, 0x00u, 0x00u, 0x01u, 0x43u };
  char Name[64];
  int Ok = 1;

  g_why[0] = '\0';
  Ok = Ok && ExpectU32 ("ivf", (uint32_t)VdcSniffContainer (k_ivf, sizeof (k_ivf)), (uint32_t)VDC_CONTAINER_IVF);
  Ok = Ok && ExpectU32 ("webm", (uint32_t)VdcSniffContainer (k_webm, sizeof (k_webm)), (uint32_t)VDC_CONTAINER_WEBM);
  Ok = Ok && ExpectU32 ("annexb 4-byte", (uint32_t)VdcSniffContainer (k_avc4, sizeof (k_avc4)), (uint32_t)VDC_CONTAINER_ANNEXB);
  Ok = Ok && ExpectU32 ("annexb 3-byte", (uint32_t)VdcSniffContainer (k_avc3, sizeof (k_avc3)), (uint32_t)VDC_CONTAINER_ANNEXB);
  Ok = Ok && ExpectU32 ("jpeg", (uint32_t)VdcSniffContainer (k_jpeg, sizeof (k_jpeg)), (uint32_t)VDC_CONTAINER_JPEG);
  Ok = Ok && ExpectU32 ("unknown", (uint32_t)VdcSniffContainer (k_none, sizeof (k_none)), (uint32_t)VDC_CONTAINER_UNKNOWN);
  Ok = Ok && ExpectAv1Str ("ivf name", VdcContainerName (VDC_CONTAINER_IVF), "ivf");
  Ok = Ok && ExpectAv1Str ("jpeg name", VdcContainerName (VDC_CONTAINER_JPEG), "jpeg");
  VdcSegmentName ("C:\\streams\\ext-src\\aom-test-data\\av1-1-b8-01-size-66x66.ivf", Name, sizeof (Name));
  Ok = Ok && ExpectAv1Str ("segment name", Name, "av1-1-b8-01-size-66x66");
  VdcSegmentName ("vp90-2-02-size-66x66.webm", Name, sizeof (Name));
  Ok = Ok && ExpectAv1Str ("segment name without directory", Name, "vp90-2-02-size-66x66");
  Expect ("conf-sniff", Ok);
}

/* IVF 任意 fourcc：VP9 的 .ivf 是 VP90，同一个 32 字节文件头与 12 字节帧头。按 VP90 读出
   一帧；VpaIvfParseFrames 以 AV01 读它时报 fourcc 不符，原因码与字段名照旧。 */
static void
TestConfIvfFourCc (void)
{
  uint8_t Buf[128];
  VPA_IVF Head;
  VPA_IVF_FRAME Frames[4];
  uint32_t Count = 0u;
  size_t Len;
  int Ok = 1;
  int Rc;

  g_why[0] = '\0';
  Len = Av1IvfBuild (Buf, sizeof (Buf), 32u, 1u);
  memcpy (Buf + 8, "VP90", 4);
  memset (&Head, 0, sizeof (Head));
  memset (Frames, 0, sizeof (Frames));
  Rc = VpaIvfParseFramesFourCc (Buf, Len, (const uint8_t *)"VP90", &Head, Frames, 4u, &Count);
  Ok = Ok && ExpectU32 ("vp90 rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("vp90 frames", Count, 1u);
  Ok = Ok && ExpectU32 ("vp90 frame bytes", Frames[0].Bytes, 1u);
  Ok = Ok && ExpectU32 ("vp90 frame data", Frames[0].Data[0], (uint32_t)'A');
  Ok = Ok && ExpectU32 ("vp90 fourcc", (uint32_t)(memcmp (Head.FourCc, "VP90", 4) == 0), 1u);
  Rc = VpaIvfParseFrames (Buf, Len, &Head, Frames, 4u, &Count);
  Ok = Ok && ExpectU32 ("av01 rejects vp90", (uint32_t)Rc, (uint32_t)VPA_ERR_MAGIC);
  Ok = Ok && ExpectAv1Str ("av01 fourcc field", Head.Err.Field, "ivf.fourcc");
  Ok = Ok && ExpectU32 ("av01 fourcc value", Head.Err.Value, VpaLe32 ((const uint8_t *)"VP90"));
  Expect ("conf-ivf-fourcc", Ok);
}

/* 手拼的最小 WebM：EBML 头、Segment、Tracks 一条 V_VP9（轨道号 1、类型 1）、Cluster 带两个
   SimpleBlock（时间戳 0 与 33，各 3 与 2 字节载荷）。拆出 2 帧，字节与时间戳与拼入的相同。
   另把第二个块的标志置成带 lacing 的值，拆包失败（写一行原因、回 0）。 */
static void
TestConfWebm (void)
{
  static const uint8_t k_webm[56] = {
    /* EBML 头：1A 45 DF A3，长度 4 字节（42 86 81 01） */
    0x1Au, 0x45u, 0xDFu, 0xA3u, 0x84u, 0x42u, 0x86u, 0x81u, 0x01u,
    /* Segment，长度 42 */
    0x18u, 0x53u, 0x80u, 0x67u, 0xAAu,
    /* Tracks，长度 15：TrackEntry（长度 13）里的 TrackNumber、TrackType、CodecID */
    0x16u, 0x54u, 0xAEu, 0x6Bu, 0x8Fu,
    0xAEu, 0x8Du,
    0xD7u, 0x81u, 0x01u,
    0x83u, 0x81u, 0x01u,
    0x86u, 0x85u, 'V', '_', 'V', 'P', '9',
    /* Cluster，长度 17：两个 SimpleBlock */
    0x1Fu, 0x43u, 0xB6u, 0x75u, 0x91u,
    0xA3u, 0x87u, 0x81u, 0x00u, 0x00u, 0x80u, 0xAAu, 0xBBu, 0xCCu,
    0xA3u, 0x86u, 0x81u, 0x00u, 0x21u, 0x80u, 0x11u, 0x22u
  };
  uint8_t Buf[sizeof (k_webm)];
  VDV_WEBM W;
  int Ok = 1;

  g_why[0] = '\0';
  memcpy (Buf, k_webm, sizeof (k_webm));
  memset (&W, 0, sizeof (W));
  W.Data  = Buf;
  W.Bytes = sizeof (Buf);
  Ok = Ok && ExpectU32 ("parse", (uint32_t)VdwWebmParse (&W, "conf-webm"), 1u);
  Ok = Ok && ExpectU32 ("track", W.Track, 1u);
  Ok = Ok && ExpectU32 ("frames", W.FrameCount, 2u);
  Ok = Ok && ExpectU32 ("frame 0 bytes", W.FrameBytes[0], 3u);
  Ok = Ok && ExpectU32 ("frame 0 time", (uint32_t)W.Timecode[0], 0u);
  Ok = Ok && ExpectU32 ("frame 0 data", (uint32_t)W.Frame[0][2], 0xCCu);
  Ok = Ok && ExpectU32 ("frame 1 bytes", W.FrameBytes[1], 2u);
  Ok = Ok && ExpectU32 ("frame 1 time", (uint32_t)W.Timecode[1], 33u);
  Ok = Ok && ExpectU32 ("frame 1 data", (uint32_t)W.Frame[1][1], 0x22u);

  /* 带 lacing 的块：拆包失败，回 0（那一行原因的前缀是给它的 conf-webm-fail）。 */
  memcpy (Buf, k_webm, sizeof (k_webm));
  Buf[53] = 0x82u;   /* 第二个 SimpleBlock 的标志从 0x80 改为 0x82（lacing） */
  VdwWebmFree (&W);
  memset (&W, 0, sizeof (W));
  W.Data  = Buf;
  W.Bytes = sizeof (Buf);
  Ok = Ok && ExpectU32 ("lacing rejected", (uint32_t)VdwWebmParse (&W, "conf-webm-fail"), 0u);
  Expect ("conf-webm", Ok);
}

/*
 * 100 帧的 WebM：一段 V_VP9 轨道、一个 Cluster 带 100 个 SimpleBlock，文件里的时间戳逆序
 * （99 到 0），拆包后按时间序排好。帧数超过 64 项上限；每帧载荷 3 字节，第一个字节是
 * 拼入时的帧号，用来看排序。文件总长 941 字节：EBML 头 9、Segment 头 6、Tracks 20（含
 * TrackEntry 15）、Cluster 头 6、块 100 × 9。
 */
static void
TestConfWebmMany (void)
{
  uint8_t *Buf;
  size_t   Len = 0u;
  VDV_WEBM W;
  uint32_t I;
  int Ok = 1;

  g_why[0] = '\0';
  Buf = (uint8_t *)malloc (941u);
  if (Buf == NULL) {
    Why ("malloc failed for the 100-frame WebM");
    Expect ("webm-frames-many", 0);
    return;
  }
  /* EBML 头：1A 45 DF A3，长度 4 字节（42 86 81 01）。 */
  memcpy (Buf + Len, "\x1A\x45\xDF\xA3\x84\x42\x86\x81\x01", 9u);
  Len += 9u;
  /* Segment，长度 926（2 字节 vint）。 */
  Buf[Len++] = 0x18u; Buf[Len++] = 0x53u; Buf[Len++] = 0x80u; Buf[Len++] = 0x67u;
  Buf[Len++] = (uint8_t)(0x40u | (926u >> 8));
  Buf[Len++] = (uint8_t)(926u & 0xFFu);
  /* Tracks，长度 15：TrackEntry（长度 13）里的 TrackNumber、TrackType、CodecID。 */
  Buf[Len++] = 0x16u; Buf[Len++] = 0x54u; Buf[Len++] = 0xAEu; Buf[Len++] = 0x6Bu; Buf[Len++] = 0x8Fu;
  Buf[Len++] = 0xAEu; Buf[Len++] = 0x8Du;
  Buf[Len++] = 0xD7u; Buf[Len++] = 0x81u; Buf[Len++] = 0x01u;
  Buf[Len++] = 0x83u; Buf[Len++] = 0x81u; Buf[Len++] = 0x01u;
  Buf[Len++] = 0x86u; Buf[Len++] = 0x85u;
  memcpy (Buf + Len, "V_VP9", 5u);
  Len += 5u;
  /* Cluster，长度 900（2 字节 vint）：100 个 SimpleBlock，每个 9 字节。 */
  Buf[Len++] = 0x1Fu; Buf[Len++] = 0x43u; Buf[Len++] = 0xB6u; Buf[Len++] = 0x75u;
  Buf[Len++] = (uint8_t)(0x40u | (900u >> 8));
  Buf[Len++] = (uint8_t)(900u & 0xFFu);
  for (I = 0u; I < 100u; I++) {
    Buf[Len++] = 0xA3u;                      /* SimpleBlock，长度 7 */
    Buf[Len++] = 0x87u;
    Buf[Len++] = 0x81u;                      /* 轨道号 1 */
    Buf[Len++] = 0x00u;
    Buf[Len++] = (uint8_t)(99u - I);         /* 时间戳 */
    Buf[Len++] = 0x80u;                      /* 标志：关键帧、无 lacing */
    Buf[Len++] = (uint8_t)I;                 /* 载荷 3 字节，第一个是拼入时的帧号 */
    Buf[Len++] = (uint8_t)(0x5Au ^ I);
    Buf[Len++] = (uint8_t)(I + 1u);
  }
  Ok = ExpectU32 ("file bytes", (uint32_t)Len, 941u);

  memset (&W, 0, sizeof (W));
  W.Data  = Buf;
  W.Bytes = Len;
  Ok = Ok && ExpectU32 ("parse", (uint32_t)VdwWebmParse (&W, "conf-webm-many"), 1u);
  Ok = Ok && ExpectU32 ("frames", W.FrameCount, 100u);
  Ok = Ok && ExpectU32 ("first time", (uint32_t)W.Timecode[0], 0u);
  Ok = Ok && ExpectU32 ("first bytes", W.FrameBytes[0], 3u);
  Ok = Ok && ExpectU32 ("first payload", (uint32_t)W.Frame[0][0], 99u);
  Ok = Ok && ExpectU32 ("first payload 2", (uint32_t)W.Frame[0][1], 0x5Au ^ 99u);
  Ok = Ok && ExpectU32 ("last time", (uint32_t)W.Timecode[99], 99u);
  Ok = Ok && ExpectU32 ("last payload", (uint32_t)W.Frame[99][0], 0u);
  VdwWebmFree (&W);
  Ok = Ok && ExpectU32 ("freed", (uint32_t)(W.FrameCount + W.BlockCount), 0u);
  free (Buf);
  Expect ("webm-frames-many", Ok);
}

/* ---- WebM 拆包的簇时间戳（vdecprobe_webm.h） -------------------------------------------------------------------- */

/* 写一个元素头：ID 按 Matroska 的 vint 写（四个字节的 ID 写 4 字节，短的写 1 字节），长度用
   4 字节的 vint（标记位 0x10），载荷长度先写 0，由 WebmPatchSize 在载荷写完时回填。回载荷的
   偏移。下面几个拼 WebM 的函数都按"先写头、写载荷、回填长度"的次序。 */
static size_t
WebmPutElem (uint8_t *Buf, size_t Pos, uint32_t Id)
{
  if (Id > 0xFFu) {
    Buf[Pos++] = (uint8_t)(Id >> 24);
    Buf[Pos++] = (uint8_t)(Id >> 16);
    Buf[Pos++] = (uint8_t)(Id >> 8);
  }
  Buf[Pos++] = (uint8_t)Id;
  Buf[Pos++] = 0x10u;
  Buf[Pos++] = 0u;
  Buf[Pos++] = 0u;
  Buf[Pos++] = 0u;
  return Pos;
}

/* 回填长度字段：载荷从 Payload 到 End，长度字段是载荷之前的 4 个字节。 */
static void
WebmPatchSize (uint8_t *Buf, size_t Payload, size_t End)
{
  size_t Bytes = End - Payload;

  Buf[Payload - 4u] = (uint8_t)(0x10u | ((Bytes >> 24) & 0xFFu));
  Buf[Payload - 3u] = (uint8_t)((Bytes >> 16) & 0xFFu);
  Buf[Payload - 2u] = (uint8_t)((Bytes >> 8) & 0xFFu);
  Buf[Payload - 1u] = (uint8_t)(Bytes & 0xFFu);
}

/* 写 EBML 头（1A 45 DF A3，内容是 DocType 声明 42 86 81 01）。回新的偏移。 */
static size_t
WebmPutEbmlHead (uint8_t *Buf, size_t Pos)
{
  static const uint8_t k_body[4] = { 0x42u, 0x86u, 0x81u, 0x01u };
  size_t Start;

  Pos = WebmPutElem (Buf, Pos, 0x1A45DFA3u);
  Start = Pos;
  memcpy (Buf + Pos, k_body, sizeof (k_body));
  Pos += sizeof (k_body);
  WebmPatchSize (Buf, Start, Pos);
  return Pos;
}

/* 写 Tracks，一条 V_VP9 轨道：轨道号 1、类型 1。回新的偏移。 */
static size_t
WebmPutVp9Tracks (uint8_t *Buf, size_t Pos)
{
  static const uint8_t k_codec[5] = { 'V', '_', 'V', 'P', '9' };
  size_t Tracks;
  size_t Entry;
  size_t Field;

  Pos = WebmPutElem (Buf, Pos, 0x1654AE6Bu);
  Tracks = Pos;
  Pos = WebmPutElem (Buf, Pos, 0xAEu);
  Entry = Pos;
  Pos = WebmPutElem (Buf, Pos, 0xD7u);          /* TrackNumber */
  Field = Pos;
  Buf[Pos++] = 0x01u;
  WebmPatchSize (Buf, Field, Pos);
  Pos = WebmPutElem (Buf, Pos, 0x83u);          /* TrackType：1 = 视频 */
  Field = Pos;
  Buf[Pos++] = 0x01u;
  WebmPatchSize (Buf, Field, Pos);
  Pos = WebmPutElem (Buf, Pos, 0x86u);          /* CodecID */
  Field = Pos;
  memcpy (Buf + Pos, k_codec, sizeof (k_codec));
  Pos += sizeof (k_codec);
  WebmPatchSize (Buf, Field, Pos);
  WebmPatchSize (Buf, Entry, Pos);
  WebmPatchSize (Buf, Tracks, Pos);
  return Pos;
}

/* 写簇的 Timecode 元素（0xE7）：值按 4 字节无符号整数写。回新的偏移。 */
static size_t
WebmPutTimecode (uint8_t *Buf, size_t Pos, uint32_t Value)
{
  size_t Start;

  Pos = WebmPutElem (Buf, Pos, 0xE7u);
  Start = Pos;
  Buf[Pos++] = (uint8_t)(Value >> 24);
  Buf[Pos++] = (uint8_t)(Value >> 16);
  Buf[Pos++] = (uint8_t)(Value >> 8);
  Buf[Pos++] = (uint8_t)Value;
  WebmPatchSize (Buf, Start, Pos);
  return Pos;
}

/* 写一个 SimpleBlock 或 Block（Id 给 0xA3 或 0xA1）：轨道号 1、2 字节的块内时间戳、标志 0x80
   （关键帧、无 lacing），载荷 Bytes 个字节，每个字节填 Fill。回新的偏移。 */
static size_t
WebmPutBlock (uint8_t *Buf, size_t Pos, uint32_t Id, int16_t BlockTime, uint8_t Fill, size_t Bytes)
{
  size_t Start;
  size_t I;

  Pos = WebmPutElem (Buf, Pos, Id);
  Start = Pos;
  Buf[Pos++] = 0x81u;                           /* 轨道号 1（1 字节 vint） */
  Buf[Pos++] = (uint8_t)(((uint16_t)BlockTime >> 8) & 0xFFu);
  Buf[Pos++] = (uint8_t)((uint16_t)BlockTime & 0xFFu);
  Buf[Pos++] = 0x80u;
  for (I = 0u; I < Bytes; I++) {
    Buf[Pos++] = Fill;
  }
  WebmPatchSize (Buf, Start, Pos);
  return Pos;
}

/*
 * 两个簇的 WebM：每个簇的 Timecode 不同，块内时间戳都从 0 起（多簇文件的形态）。拆包按
 * "簇时间戳加块内时间戳"排帧，次序与文件里的块次序相同。第 1 个簇的时间戳 0、两个块 0 与 33；
 * 第 2 个簇的时间戳 100、两个块 0 与 33；四个块的载荷各是 3、2、3、2 个字节的重复值 11、22、
 * 33、44，用来看次序。
 */
static void
TestConfWebmClusterOrder (void)
{
  uint8_t  Buf[512];
  size_t   Len = 0u;
  size_t   Segment;
  size_t   Cluster;
  VDV_WEBM W;
  int      Ok = 1;

  g_why[0] = '\0';
  Len = WebmPutEbmlHead (Buf, Len);
  Len = WebmPutElem (Buf, Len, 0x18538067u);     /* Segment */
  Segment = Len;
  Len = WebmPutVp9Tracks (Buf, Len);
  Len = WebmPutElem (Buf, Len, 0x1F43B675u);     /* 第 1 个簇：时间戳 0 */
  Cluster = Len;
  Len = WebmPutTimecode (Buf, Len, 0u);
  Len = WebmPutBlock (Buf, Len, 0xA3u, 0, 0x11u, 3u);
  Len = WebmPutBlock (Buf, Len, 0xA3u, 33, 0x22u, 2u);
  WebmPatchSize (Buf, Cluster, Len);
  Len = WebmPutElem (Buf, Len, 0x1F43B675u);     /* 第 2 个簇：时间戳 100 */
  Cluster = Len;
  Len = WebmPutTimecode (Buf, Len, 100u);
  Len = WebmPutBlock (Buf, Len, 0xA3u, 0, 0x33u, 3u);
  Len = WebmPutBlock (Buf, Len, 0xA3u, 33, 0x44u, 2u);
  WebmPatchSize (Buf, Cluster, Len);
  WebmPatchSize (Buf, Segment, Len);

  Ok = Ok && ExpectU32 ("file bytes", (uint32_t)Len, 135u);
  memset (&W, 0, sizeof (W));
  W.Data  = Buf;
  W.Bytes = Len;
  Ok = Ok && ExpectU32 ("parse", (uint32_t)VdwWebmParse (&W, "conf-webm-cluster-order"), 1u);
  Ok = Ok && ExpectU32 ("track", W.Track, 1u);
  Ok = Ok && ExpectU32 ("frames", W.FrameCount, 4u);
  Ok = Ok && ExpectI32 ("frame 0 time", W.Timecode[0], 0);
  Ok = Ok && ExpectU32 ("frame 0 bytes", W.FrameBytes[0], 3u);
  Ok = Ok && ExpectU32 ("frame 0 payload", (uint32_t)W.Frame[0][0], 0x11u);
  Ok = Ok && ExpectI32 ("frame 1 time", W.Timecode[1], 33);
  Ok = Ok && ExpectU32 ("frame 1 payload", (uint32_t)W.Frame[1][0], 0x22u);
  Ok = Ok && ExpectI32 ("frame 2 time", W.Timecode[2], 100);
  Ok = Ok && ExpectU32 ("frame 2 payload", (uint32_t)W.Frame[2][0], 0x33u);
  Ok = Ok && ExpectI32 ("frame 3 time", W.Timecode[3], 133);
  Ok = Ok && ExpectU32 ("frame 3 payload", (uint32_t)W.Frame[3][0], 0x44u);
  VdwWebmFree (&W);
  Expect ("conf-webm-cluster-order", Ok);
}

/*
 * 簇里的 Timecode 出现在块之后：拆包失败、回 0。Matroska 不要求 Timecode 在块之前，但块的
 * 绝对时间戳要等读到它才能定，已拆出的块不能补，所以按失败处理。失败行由拆包自己写，前缀就是
 * 用例名，原因写的是"簇时间戳在块之后"与那个块的偏移（这次拼出的文件里是 68）。
 */
static void
TestConfWebmClusterAfterBlock (void)
{
  uint8_t  Buf[256];
  size_t   Len = 0u;
  size_t   Segment;
  size_t   Cluster;
  VDV_WEBM W;
  int      Ok = 1;

  g_why[0] = '\0';
  Len = WebmPutEbmlHead (Buf, Len);
  Len = WebmPutElem (Buf, Len, 0x18538067u);     /* Segment */
  Segment = Len;
  Len = WebmPutVp9Tracks (Buf, Len);
  Len = WebmPutElem (Buf, Len, 0x1F43B675u);     /* 块在 Timecode 之前 */
  Cluster = Len;
  Len = WebmPutBlock (Buf, Len, 0xA3u, 33, 0x55u, 2u);
  Len = WebmPutTimecode (Buf, Len, 100u);
  WebmPatchSize (Buf, Cluster, Len);
  WebmPatchSize (Buf, Segment, Len);

  memset (&W, 0, sizeof (W));
  W.Data  = Buf;
  W.Bytes = Len;
  Ok = Ok && ExpectU32 ("parse rejected", (uint32_t)VdwWebmParse (&W, "conf-webm-cluster-after-block"), 0u);
  Ok = Ok && ExpectU32 ("frames after failure", W.FrameCount, 0u);
  Expect ("conf-webm-cluster-after-block", Ok);
}

/*
 * 簇时间戳加块内时间戳的范围：一个簇的时间戳 0x7FFFFFFE、块内时间戳 1，和是 0x7FFFFFFF，
 * 照常拆；另一个簇的时间戳 0x7FFFFFFF、块内时间戳 1，和超出 int32_t，拆包失败、回 0。失败行由
 * 拆包自己写，前缀就是用例名，原因写的是簇时间戳 2147483647 与块内时间戳 1 的和越界。
 */
static void
TestConfWebmClusterRange (void)
{
  uint8_t  Buf[256];
  size_t   Len = 0u;
  size_t   Segment;
  size_t   Cluster;
  VDV_WEBM W;
  int      Ok = 1;

  g_why[0] = '\0';
  Len = WebmPutEbmlHead (Buf, Len);
  Len = WebmPutElem (Buf, Len, 0x18538067u);     /* Segment */
  Segment = Len;
  Len = WebmPutVp9Tracks (Buf, Len);
  Len = WebmPutElem (Buf, Len, 0x1F43B675u);     /* 和等于 0x7FFFFFFF：不越界 */
  Cluster = Len;
  Len = WebmPutTimecode (Buf, Len, 0x7FFFFFFEu);
  Len = WebmPutBlock (Buf, Len, 0xA3u, 1, 0x66u, 2u);
  WebmPatchSize (Buf, Cluster, Len);
  WebmPatchSize (Buf, Segment, Len);

  memset (&W, 0, sizeof (W));
  W.Data  = Buf;
  W.Bytes = Len;
  Ok = Ok && ExpectU32 ("parse at the limit", (uint32_t)VdwWebmParse (&W, "conf-webm-cluster-range-ok"), 1u);
  Ok = Ok && ExpectU32 ("frames at the limit", W.FrameCount, 1u);
  Ok = Ok && ExpectI32 ("time at the limit", W.Timecode[0], 0x7FFFFFFF);
  VdwWebmFree (&W);

  Len = 0u;
  Len = WebmPutEbmlHead (Buf, Len);
  Len = WebmPutElem (Buf, Len, 0x18538067u);     /* Segment */
  Segment = Len;
  Len = WebmPutVp9Tracks (Buf, Len);
  Len = WebmPutElem (Buf, Len, 0x1F43B675u);     /* 和超出 int32_t：拆包失败 */
  Cluster = Len;
  Len = WebmPutTimecode (Buf, Len, 0x7FFFFFFFu);
  Len = WebmPutBlock (Buf, Len, 0xA3u, 1, 0x66u, 2u);
  WebmPatchSize (Buf, Cluster, Len);
  WebmPatchSize (Buf, Segment, Len);

  memset (&W, 0, sizeof (W));
  W.Data  = Buf;
  W.Bytes = Len;
  Ok = Ok && ExpectU32 ("parse rejected", (uint32_t)VdwWebmParse (&W, "conf-webm-cluster-range"), 0u);
  Ok = Ok && ExpectU32 ("frames after failure", W.FrameCount, 0u);
  Expect ("conf-webm-cluster-range", Ok);
}

/*
 * BlockGroup 里的 Block 同样加所在簇的簇时间戳：一个簇的时间戳 50，里面一个 BlockGroup 包一个
 * Block（块内时间戳 3），拆出 1 帧、时间戳 53。
 */
static void
TestConfWebmClusterBlockGroup (void)
{
  uint8_t  Buf[256];
  size_t   Len = 0u;
  size_t   Segment;
  size_t   Cluster;
  size_t   Group;
  VDV_WEBM W;
  int      Ok = 1;

  g_why[0] = '\0';
  Len = WebmPutEbmlHead (Buf, Len);
  Len = WebmPutElem (Buf, Len, 0x18538067u);     /* Segment */
  Segment = Len;
  Len = WebmPutVp9Tracks (Buf, Len);
  Len = WebmPutElem (Buf, Len, 0x1F43B675u);     /* 簇：时间戳 50 */
  Cluster = Len;
  Len = WebmPutTimecode (Buf, Len, 50u);
  Len = WebmPutElem (Buf, Len, 0xA0u);           /* BlockGroup */
  Group = Len;
  Len = WebmPutBlock (Buf, Len, 0xA1u, 3, 0x77u, 2u);
  WebmPatchSize (Buf, Group, Len);
  WebmPatchSize (Buf, Cluster, Len);
  WebmPatchSize (Buf, Segment, Len);

  memset (&W, 0, sizeof (W));
  W.Data  = Buf;
  W.Bytes = Len;
  Ok = Ok && ExpectU32 ("parse", (uint32_t)VdwWebmParse (&W, "conf-webm-cluster-blockgroup"), 1u);
  Ok = Ok && ExpectU32 ("frames", W.FrameCount, 1u);
  Ok = Ok && ExpectI32 ("time", W.Timecode[0], 53);
  Ok = Ok && ExpectU32 ("payload", (uint32_t)W.Frame[0][0], 0x77u);
  VdwWebmFree (&W);
  Expect ("conf-webm-cluster-blockgroup", Ok);
}

/*
 * 真实输入（libvpx 一致性码流的 vp90-2-14-resize-fp-tiles-16-1.webm，目录由 Vp9StreamDir 给）：
 * 6 个簇、每个簇 3 个块，簇时间戳 0、100、200、300、400、500。整份文件读进来拆包，18 帧，
 * 前 6 帧的字节数按文件里的块次序是 15509、3004、11029、2441、141、294（帧数据长度，不含块头的
 * 4 字节）；再经 VcfBuildVp9 建段核对第 0 帧是 4096x2304 的关键帧、第 3 帧是 432x240 的关键帧。
 */
static void
TestConfWebmClusterFile (void)
{
  static const uint32_t k_bytes[6] = { 15509u, 3004u, 11029u, 2441u, 141u, 294u };
  char         Path[512];
  char         BuildWhy[512];
  struct _stat St;
  uint8_t     *Data = NULL;
  size_t       Bytes = 0u;
  VDV_WEBM     W;
  VCF_VP9_SEG  Seg;
  uint32_t     I;
  uint32_t     Rc;
  int          Ok = 1;

  g_why[0] = '\0';
  snprintf (Path, sizeof (Path), "%s/vp90-2-14-resize-fp-tiles-16-1.webm", Vp9StreamDir ());
  if (_stat (Path, &St) != 0) {
    printf ("TEST conf-webm-cluster-file SKIP  stream not found: %s (set VDECPROBE_VP9_STREAMS to the "
            "libvpx conformance directory)\n", Path);
    return;
  }
  BuildWhy[0] = '\0';
  if (VcfReadFile (Path, &Data, &Bytes, BuildWhy, sizeof (BuildWhy)) == 0) {
    Why ("%s", BuildWhy);
    Expect ("conf-webm-cluster-file", 0);
    return;
  }
  memset (&W, 0, sizeof (W));
  W.Data  = Data;
  W.Bytes = Bytes;
  Ok = Ok && ExpectU32 ("parse", (uint32_t)VdwWebmParse (&W, "conf-webm-cluster-file"), 1u);
  Ok = Ok && ExpectU32 ("frames", W.FrameCount, 18u);
  for (I = 0u; Ok && (I < 6u); I++) {
    char Field[32];

    snprintf (Field, sizeof (Field), "frame %u bytes", (unsigned)I);
    Ok = Ok && ExpectU32 (Field, W.FrameBytes[I], k_bytes[I]);
    snprintf (Field, sizeof (Field), "frame %u time", (unsigned)I);
    Ok = Ok && ExpectI32 (Field, W.Timecode[I], (int32_t)((I / 3u) * 100u + (I % 3u) * 33u));
  }
  VdwWebmFree (&W);
  free (Data);

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuildVp9 (Path, &Seg, BuildWhy, sizeof (BuildWhy));
  Ok = Ok && (Rc == VCF_PASS);
  if (Rc != VCF_PASS) {
    Why ("%s: build returned %u (%s)", Path, (unsigned)Rc, BuildWhy);
  } else {
    Ok = Ok && ExpectU32 ("built frames", Seg.C.FrameCount, 18u);
    Ok = Ok && ExpectU32 ("frame 0 type", Seg.Frames[0].FrameType, VPP9_KEY_FRAME);
    Ok = Ok && ExpectU32 ("frame 0 width", Seg.Frames[0].Width, 4096u);
    Ok = Ok && ExpectU32 ("frame 0 height", Seg.Frames[0].Height, 2304u);
    Ok = Ok && ExpectU32 ("frame 3 type", Seg.Frames[3].FrameType, VPP9_KEY_FRAME);
    Ok = Ok && ExpectU32 ("frame 3 width", Seg.Frames[3].Width, 432u);
    Ok = Ok && ExpectU32 ("frame 3 height", Seg.Frames[3].Height, 240u);
  }
  VcfVp9Free (&Seg);
  Expect ("conf-webm-cluster-file", Ok);
}

/*
 * 真实输入（vp90-2-14-resize-10frames-fp-tiles-2-1.webm）：3 个簇、30 个块，其中两个块各是
 * 含两帧的超帧。拆包给出 30 帧（块的次序与文件相同），经 VcfBuildVp9 拆超帧之后是 32 帧、输出
 * 30 帧（两个超帧里的隐藏帧不输出，与逐帧清单的 30 行相同）。
 */
static void
TestConfWebmClusterSuperframe (void)
{
  char         Path[512];
  char         BuildWhy[512];
  struct _stat St;
  uint8_t     *Data = NULL;
  size_t       Bytes = 0u;
  VDV_WEBM     W;
  VCF_VP9_SEG  Seg;
  uint32_t     Rc;
  int          Ok = 1;

  g_why[0] = '\0';
  snprintf (Path, sizeof (Path), "%s/vp90-2-14-resize-10frames-fp-tiles-2-1.webm", Vp9StreamDir ());
  if (_stat (Path, &St) != 0) {
    printf ("TEST conf-webm-cluster-superframe SKIP  stream not found: %s (set VDECPROBE_VP9_STREAMS to "
            "the libvpx conformance directory)\n", Path);
    return;
  }
  BuildWhy[0] = '\0';
  if (VcfReadFile (Path, &Data, &Bytes, BuildWhy, sizeof (BuildWhy)) == 0) {
    Why ("%s", BuildWhy);
    Expect ("conf-webm-cluster-superframe", 0);
    return;
  }
  memset (&W, 0, sizeof (W));
  W.Data  = Data;
  W.Bytes = Bytes;
  Ok = Ok && ExpectU32 ("parse", (uint32_t)VdwWebmParse (&W, "conf-webm-cluster-superframe"), 1u);
  Ok = Ok && ExpectU32 ("blocks", W.FrameCount, 30u);
  Ok = Ok && ExpectI32 ("frame 0 time", W.Timecode[0], 0);
  Ok = Ok && ExpectI32 ("frame 29 time", W.Timecode[29], 967);
  VdwWebmFree (&W);
  free (Data);

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuildVp9 (Path, &Seg, BuildWhy, sizeof (BuildWhy));
  Ok = Ok && (Rc == VCF_PASS);
  if (Rc != VCF_PASS) {
    Why ("%s: build returned %u (%s)", Path, (unsigned)Rc, BuildWhy);
  } else {
    Ok = Ok && ExpectU32 ("built frames", Seg.C.FrameCount, 32u);
    Ok = Ok && ExpectU32 ("built output frames", Seg.C.OutputCount, 30u);
  }
  VcfVp9Free (&Seg);
  Expect ("conf-webm-cluster-superframe", Ok);
}

/* ---- 一致性码流的共用帧循环（vdecprobe_confrun.h）：读回口径、profile 选择、经假后端的真实码流 ---------------- */

/*
 * 读回口径：造一块"读回的表面"，亮度平面在偏移 0，色度平面（U、V 交错）在 行距 × 纹理高 处；行里可见样本之外
 * 的字节与纹理高之外的行填 0xCD（行填充）。图样（坐标是纹理坐标，色度 c、r 是色度样本的列与行）：
 *   8 位：Y(x,y) = (7x + 13y + 1) & 0xFF；U(c,r) = (3c + 5r + 64) & 0xFF；V(c,r) = (11c + 2r + 128) & 0xFF；
 *   10 位（P010，16 位小端）：Y = (7x + 13y + 1) & 0x3FF；U = (3c + 5r + 256) & 0x3FF；V = (11c + 2r + 512) & 0x3FF，
 *   存成 (值 << 6) | 杂位，杂位 = (x + y) & 0x3F（亮度）或 (c + r) & 0x3F（色度），证明取值时右移 6 位丢掉低位。
 * 期望 MD5 由一份独立的 Python 实现按同一图样与 VdcHashFrame 的口径算出（另按图样直接写出可见区核过一遍）：
 * NV12 两种行距与 P010 两种行距的摘要各自相同，就是"读回的行距不进摘要"。
 */
static uint8_t *
ConfrunBuildSurface (uint32_t TexW, uint32_t TexH, uint32_t Pitch, int Ten)
{
  size_t   Size = (size_t)Pitch * TexH + (size_t)Pitch * (TexH / 2u);
  uint8_t *B = (uint8_t *)malloc (Size);
  uint32_t X;
  uint32_t Y;

  if (B == NULL) {
    return NULL;
  }
  memset (B, 0xCD, Size);
  for (Y = 0u; Y < TexH; Y++) {
    uint8_t *Row = B + (size_t)Y * Pitch;

    for (X = 0u; X < TexW; X++) {
      if (Ten != 0) {
        uint32_t S = (((7u * X + 13u * Y + 1u) & 0x3FFu) << 6) | ((X + Y) & 0x3Fu);

        Row[2u * X] = (uint8_t)(S & 0xFFu);
        Row[2u * X + 1u] = (uint8_t)(S >> 8);
      } else {
        Row[X] = (uint8_t)((7u * X + 13u * Y + 1u) & 0xFFu);
      }
    }
  }
  for (Y = 0u; Y < TexH / 2u; Y++) {
    uint8_t *Row = B + (size_t)Pitch * TexH + (size_t)Y * Pitch;

    for (X = 0u; X < TexW / 2u; X++) {
      if (Ten != 0) {
        uint32_t U = (((3u * X + 5u * Y + 256u) & 0x3FFu) << 6) | ((X + Y) & 0x3Fu);
        uint32_t V = (((11u * X + 2u * Y + 512u) & 0x3FFu) << 6) | ((X + Y) & 0x3Fu);

        Row[4u * X] = (uint8_t)(U & 0xFFu);
        Row[4u * X + 1u] = (uint8_t)(U >> 8);
        Row[4u * X + 2u] = (uint8_t)(V & 0xFFu);
        Row[4u * X + 3u] = (uint8_t)(V >> 8);
      } else {
        Row[2u * X] = (uint8_t)((3u * X + 5u * Y + 64u) & 0xFFu);
        Row[2u * X + 1u] = (uint8_t)((11u * X + 2u * Y + 128u) & 0xFFu);
      }
    }
  }
  return B;
}

typedef struct {
  const char *Name;
  uint32_t    TexW;
  uint32_t    TexH;
  uint32_t    Pitch;
  int         Ten;
  VDC_RECT    Rect;
  const char *Md5;
} CONFRUN_READBACK;

static const CONFRUN_READBACK k_confrun_readback[] = {
  /* VP9 换尺寸后的 282×173 解进 352×288 的层；行距 384 是设想的 D3D11 值 */
  { "confrun-readback-nv12-pitch384", 352u, 288u, 384u, 0, { 0u, 0u, 282u, 173u }, "f28ee4cdcd0cf9ee0727646fc19d4133" },
  /* 同一块按 D3D12 的紧凑读回（行距 = 行字节数） */
  { "confrun-readback-nv12-compact", 352u, 288u, 352u, 0, { 0u, 0u, 282u, 173u }, "f28ee4cdcd0cf9ee0727646fc19d4133" },
  /* 开发板实测：HEVC 320x256（可见 320x240） */
  { "confrun-readback-nv12-320x240", 320u, 256u, 320u, 0, { 0u, 0u, 320u, 240u }, "fa02ccc1ef2404ae319fbb686bccf2cb" },
  /* 开发板实测：D3D11 映射 640 宽 NV12 纹理 RowPitch=768 */
  { "confrun-readback-nv12-pitch768", 640u, 360u, 768u, 0, { 0u, 0u, 640u, 360u }, "1dc4616f80ccb624d188320ea6b34522" },
  /* 开发板实测：66x66 的纹理高 96 */
  { "confrun-readback-nv12-66x66", 66u, 96u, 66u, 0, { 0u, 0u, 66u, 66u }, "2d0cb6479581e9cb327ed01d9bbef6fc" },
  /* HEVC 一致性窗口四边各 1（4:2:0 换算成 2 个亮度样本） */
  { "confrun-readback-nv12-confwin", 416u, 256u, 416u, 0, { 2u, 2u, 412u, 236u }, "93760343619fb576c8669d0e645028a4" },
  /* 开发板实测：P010 640x360 的纹理高 384 */
  { "confrun-readback-p010-640x360", 640u, 384u, 1280u, 1, { 0u, 0u, 640u, 360u }, "e26427c2a65749d146baed480f878402" },
  /* 同一块按设想的 D3D11 行距 1536 */
  { "confrun-readback-p010-pitch1536", 640u, 384u, 1536u, 1, { 0u, 0u, 640u, 360u }, "e26427c2a65749d146baed480f878402" },
  /* P010 的左裁剪：左 2、下 2，色度起点前移 4 字节 */
  { "confrun-readback-p010-left", 320u, 256u, 640u, 1, { 2u, 0u, 318u, 238u }, "02a30f544707c8588be11f5c85cca5ec" },
};

/* 一块读回的表面按 Rect 裁剪、算逐帧摘要（送进 H）；另把 VcrFrameBytes 写出的字节串单独算一次 MD5，存错帧的
   文件内容须与逐帧摘要相同。返回 1 = 两个摘要都等于 Want。 */
static int
ConfrunReadbackOne (const CONFRUN_READBACK *C, VDC_HASH *H, char Hex[VPA_MD5_HEX_BYTES])
{
  uint8_t   *B = ConfrunBuildSurface (C->TexW, C->TexH, C->Pitch, C->Ten);
  VDC_FRAME  F;
  VDC_FRAME  Crop;
  uint8_t    Digest[VPA_MD5_DIGEST_BYTES];
  char       SaveHex[VPA_MD5_HEX_BYTES];
  uint8_t   *Bytes;
  size_t     N;
  VPA_MD5    Md5;
  int        Ok = 1;

  if (B == NULL) {
    Why ("malloc failed for the %ux%u surface", (unsigned)C->TexW, (unsigned)C->TexH);
    return 0;
  }
  F.Luma = B;
  F.Chroma = B + (size_t)C->Pitch * C->TexH;
  F.Stride = C->Pitch;
  F.Width = C->TexW;
  F.Height = C->TexH;
  F.Layout = (C->Ten != 0) ? VDC_LAYOUT_P010 : VDC_LAYOUT_NV12;
  VdcFrameCrop (&F, &C->Rect, &Crop);
  VdcHashFrame (H, &Crop, Digest);
  VpaMd5Hex (Digest, Hex);
  N = VcrFrameBytes (&Crop, NULL);
  Bytes = (uint8_t *)malloc (N);
  if (Bytes == NULL) {
    free (B);
    Why ("malloc failed for %u saved bytes", (unsigned)N);
    return 0;
  }
  if (VcrFrameBytes (&Crop, Bytes) != N) {
    Why ("VcrFrameBytes wrote a different byte count than it reported (%u)", (unsigned)N);
    Ok = 0;
  }
  VpaMd5Init (&Md5);
  VpaMd5Update (&Md5, Bytes, N);
  VpaMd5Final (&Md5, Digest);
  VpaMd5Hex (Digest, SaveHex);
  if (Ok != 0) {
    if (strcmp (Hex, C->Md5) != 0) {
      Why ("frame md5 %s, expected %s", Hex, C->Md5);
      Ok = 0;
    } else if (strcmp (SaveHex, C->Md5) != 0) {
      Why ("the saved bytes hash to %s, the frame md5 is %s", SaveHex, Hex);
      Ok = 0;
    }
  }
  free (Bytes);
  free (B);
  return Ok;
}

static void
TestConfrunReadback (void)
{
  uint32_t I;
  VDC_HASH Whole;
  uint8_t  Digest[VPA_MD5_DIGEST_BYTES];
  char     Hex[VPA_MD5_HEX_BYTES];
  int      Ok;

  for (I = 0u; I < (uint32_t)(sizeof (k_confrun_readback) / sizeof (k_confrun_readback[0])); I++) {
    VDC_HASH H;

    g_why[0] = '\0';
    VdcHashInit (&H);
    Expect (k_confrun_readback[I].Name, ConfrunReadbackOne (&k_confrun_readback[I], &H, Hex));
  }

  /* 两帧依次（282×173 一帧、320×240 一帧）：逐帧摘要不受整段上下文影响，整段摘要是两帧字节串连起来的 MD5 */
  g_why[0] = '\0';
  VdcHashInit (&Whole);
  Ok = ConfrunReadbackOne (&k_confrun_readback[0], &Whole, Hex);
  Ok = Ok && ConfrunReadbackOne (&k_confrun_readback[2], &Whole, Hex);
  VdcHashStreamFinal (&Whole, Digest);
  VpaMd5Hex (Digest, Hex);
  if ((Ok != 0) && (strcmp (Hex, "646d8d2fd053b04d5dfd5e1fe481d08a") != 0)) {
    Why ("whole-stream md5 %s, expected 646d8d2fd053b04d5dfd5e1fe481d08a", Hex);
    Ok = 0;
  }
  Expect ("confrun-readback-whole", Ok);
}

/* profile 与输出格式：设计表内的组合给出所列的选用与格式，其余记 unsupported 并在原因里写出格式名。 */
typedef struct {
  const char *Name;
  uint32_t    Codec;
  uint32_t    Profile;
  uint32_t    BitDepth;
  uint32_t    Chroma;
  uint32_t    WantRc;
  uint32_t    WantDxva;
  uint32_t    WantFormat;
} CONFRUN_PICK;

static const CONFRUN_PICK k_confrun_pick[] = {
  { "confrun-dxva-h264-8bit", VCF_CODEC_H264, 100u, 8u, 1u, VCF_PASS, VCR_DXVA_H264, VCR_FMT_NV12 },
  { "confrun-dxva-h264-baseline", VCF_CODEC_H264, 66u, 8u, 1u, VCF_PASS, VCR_DXVA_H264, VCR_FMT_NV12 },
  { "confrun-dxva-h264-mono", VCF_CODEC_H264, 100u, 8u, 0u, VCF_UNSUPPORTED, VCR_DXVA_NONE, VCR_FMT_NV12 },
  { "confrun-dxva-h264-422", VCF_CODEC_H264, 122u, 8u, 2u, VCF_UNSUPPORTED, VCR_DXVA_NONE, VCR_FMT_NV12 },
  { "confrun-dxva-h264-10bit", VCF_CODEC_H264, 110u, 10u, 1u, VCF_UNSUPPORTED, VCR_DXVA_NONE, VCR_FMT_NV12 },
  { "confrun-dxva-hevc-main", VCF_CODEC_HEVC, 1u, 8u, 1u, VCF_PASS, VCR_DXVA_HEVC_MAIN, VCR_FMT_NV12 },
  { "confrun-dxva-hevc-main10", VCF_CODEC_HEVC, 2u, 10u, 1u, VCF_PASS, VCR_DXVA_HEVC_MAIN10, VCR_FMT_P010 },
  /* general_profile_idc 2 而位深 8：按位深选 Main（本驱动的 Main10 只收 P010） */
  { "confrun-dxva-hevc-profile2-8bit", VCF_CODEC_HEVC, 2u, 8u, 1u, VCF_PASS, VCR_DXVA_HEVC_MAIN, VCR_FMT_NV12 },
  { "confrun-dxva-hevc-422", VCF_CODEC_HEVC, 4u, 8u, 2u, VCF_UNSUPPORTED, VCR_DXVA_NONE, VCR_FMT_NV12 },
  { "confrun-dxva-vp9-p0", VCF_CODEC_VP9, 0u, 8u, 1u, VCF_PASS, VCR_DXVA_VP9_P0, VCR_FMT_NV12 },
  { "confrun-dxva-vp9-p2-10bit", VCF_CODEC_VP9, 2u, 10u, 1u, VCF_PASS, VCR_DXVA_VP9_P2_10, VCR_FMT_P010 },
  { "confrun-dxva-vp9-p1", VCF_CODEC_VP9, 1u, 8u, 1u, VCF_UNSUPPORTED, VCR_DXVA_NONE, VCR_FMT_NV12 },
  { "confrun-dxva-vp9-p3", VCF_CODEC_VP9, 3u, 10u, 1u, VCF_UNSUPPORTED, VCR_DXVA_NONE, VCR_FMT_NV12 },
  { "confrun-dxva-vp9-p2-12bit", VCF_CODEC_VP9, 2u, 12u, 1u, VCF_UNSUPPORTED, VCR_DXVA_NONE, VCR_FMT_NV12 },
  { "confrun-dxva-av1-8bit", VCF_CODEC_AV1, 0u, 8u, 1u, VCF_PASS, VCR_DXVA_AV1_P0, VCR_FMT_NV12 },
  { "confrun-dxva-av1-10bit", VCF_CODEC_AV1, 0u, 10u, 1u, VCF_PASS, VCR_DXVA_AV1_P0, VCR_FMT_P010 },
  { "confrun-dxva-av1-profile1", VCF_CODEC_AV1, 1u, 8u, 1u, VCF_UNSUPPORTED, VCR_DXVA_NONE, VCR_FMT_NV12 },
  { "confrun-dxva-av1-12bit", VCF_CODEC_AV1, 0u, 12u, 1u, VCF_UNSUPPORTED, VCR_DXVA_NONE, VCR_FMT_NV12 },
};

static void
TestConfrunPick (void)
{
  uint32_t I;

  for (I = 0u; I < (uint32_t)(sizeof (k_confrun_pick) / sizeof (k_confrun_pick[0])); I++) {
    const CONFRUN_PICK *C = &k_confrun_pick[I];
    VCR_PROFILE         P;
    char                Text[256];
    uint32_t            Rc;
    int                 Ok;

    g_why[0] = '\0';
    Text[0] = '\0';
    Rc = VcrPickProfile (C->Codec, C->Profile, C->BitDepth, C->Chroma, &P, Text, sizeof (Text));
    Ok = ExpectU32 ("result", Rc, C->WantRc) && ExpectU32 ("dxva", P.Dxva, C->WantDxva) &&
         ExpectU32 ("format", P.Format, C->WantFormat);
    if ((Ok != 0) && (Rc == VCF_UNSUPPORTED) && (strstr (Text, VcfCodecName (C->Codec)) == NULL)) {
      Why ("the reason \"%s\" does not name %s", Text, VcfCodecName (C->Codec));
      Ok = 0;
    }
    Expect (C->Name, Ok);
  }
}

/*
 * 假后端：记下每个子段 Open 的参数；Submit 记下每个表面最近一次写进的解码序号与这一帧的尺寸（VP9、AV1 取图像
 * 参数的 width、height，H.264、HEVC 取子段的解码尺寸）；View 核对表面里的解码序号等于循环给的 Decode，不等时
 * 回 VCF_ERROR（"surface <s> of sub <k> holds decode <a>, the loop expects <b>"）。读回的内容是一块按解码序号
 * 与表面号填的图：8 位样值 (7·Decode + 3·Surface + x + 2y) & 0xFF，10 位取同一值 & 0x3FF 左移 6 位。
 * FailOpen、FailSubmit、FailView 让三个回调在指定处回失败（VCR_NO_DECODE 表示不失败）。
 */
#define CONFRUN_SUBS   8u
#define CONFRUN_VIEWS  512u
#define CONFRUN_DECODE 1024u

typedef struct {
  VCR_SUB  Sub[CONFRUN_SUBS];
  uint32_t Opens;
  uint32_t Submits;          /* Submit 的调用次数（含回失败的一次） */
  uint32_t Views;            /* View 的调用次数（含回失败的一次） */
  uint32_t Closes;
  uint32_t SurfDecode[CONFRUN_SUBS][VCR_MAX_SURFACES];
  uint32_t SurfW[CONFRUN_SUBS][VCR_MAX_SURFACES];
  uint32_t SurfH[CONFRUN_SUBS][VCR_MAX_SURFACES];
  uint8_t  Viewed[CONFRUN_DECODE];
  uint32_t ViewDecode[CONFRUN_VIEWS];
  uint32_t ViewW[CONFRUN_VIEWS];
  uint32_t ViewH[CONFRUN_VIEWS];
  uint32_t ViewSubmits[CONFRUN_VIEWS];   /* 这次 View 之前的 Submit 次数 */
  uint32_t PairSeconds;      /* 写进上一个解码序号的表面、而上一帧还没读回过的提交（场对的第二场） */
  uint32_t Mismatch;         /* View 自核不符的次数 */
  uint32_t CrossSub;         /* 新子段 Open 之后对旧子段的 View */
  uint32_t SubmitsAfterFail; /* 回失败之后又来的 Submit */
  uint32_t Failed;
  uint32_t FailOpen;
  uint32_t FailSubmit;
  uint32_t FailView;
  uint32_t FailLines;
  uint32_t SkipLines;
  char     FirstFail[640];
  uint8_t *Buf;
  size_t   Cap;
} CONFRUN_FAKE;

static void
ConfrunFakeInit (CONFRUN_FAKE *Fk)
{
  memset (Fk, 0, sizeof (*Fk));
  Fk->FailSubmit = VCR_NO_DECODE;
  Fk->FailView = VCR_NO_DECODE;
}

static uint32_t
ConfrunFakeOpen (void *Ctx, const VCR_SUB *Sub, char *Why, size_t Cap)
{
  CONFRUN_FAKE *Fk = (CONFRUN_FAKE *)Ctx;
  uint32_t      S;

  if (Fk->FailOpen != 0u) {
    Fk->Failed = 1u;
    snprintf (Why, Cap, "the fake backend does not report %s", VcrDxvaName (Sub->Profile.Dxva));
    return VCF_UNSUPPORTED;
  }
  if (Fk->Opens < CONFRUN_SUBS) {
    Fk->Sub[Fk->Opens] = *Sub;
    for (S = 0u; S < VCR_MAX_SURFACES; S++) {
      Fk->SurfDecode[Fk->Opens][S] = VCR_NO_DECODE;
    }
  }
  Fk->Opens++;
  return VCF_PASS;
}

static uint32_t
ConfrunFakeSubmit (void *Ctx, const VCR_SUBMIT *S, char *Why, size_t Cap)
{
  CONFRUN_FAKE *Fk = (CONFRUN_FAKE *)Ctx;
  uint32_t      W;
  uint32_t      H;

  if (Fk->Failed != 0u) {
    Fk->SubmitsAfterFail++;
  }
  Fk->Submits++;
  if (S->Decode == Fk->FailSubmit) {
    Fk->Failed = 1u;
    snprintf (Why, Cap, "DecoderEndFrame returned 0x80004005 (fake)");
    return VCF_ERROR;
  }
  if ((S->Sub >= CONFRUN_SUBS) || (S->Sub >= Fk->Opens) || (S->Surface >= VCR_MAX_SURFACES)) {
    snprintf (Why, Cap, "surface %u of sub %u is outside the fake backend", (unsigned)S->Surface, (unsigned)S->Sub);
    return VCF_ERROR;
  }
  if (S->Codec == VCF_CODEC_VP9) {
    W = ((const DXVA_PicParams_VP9 *)S->Pic)->width;
    H = ((const DXVA_PicParams_VP9 *)S->Pic)->height;
  } else if (S->Codec == VCF_CODEC_AV1) {
    W = ((const DXVA_PicParams_AV1 *)S->Pic)->width;
    H = ((const DXVA_PicParams_AV1 *)S->Pic)->height;
  } else {
    W = Fk->Sub[S->Sub].Width;
    H = Fk->Sub[S->Sub].Height;
  }
  if ((S->Decode > 0u) && (S->Decode - 1u < CONFRUN_DECODE) &&
      (Fk->SurfDecode[S->Sub][S->Surface] == S->Decode - 1u) && (Fk->Viewed[S->Decode - 1u] == 0u)) {
    Fk->PairSeconds++;
  }
  Fk->SurfDecode[S->Sub][S->Surface] = S->Decode;
  Fk->SurfW[S->Sub][S->Surface] = W;
  Fk->SurfH[S->Sub][S->Surface] = H;
  return VCF_PASS;
}

static uint32_t
ConfrunFakeView (void *Ctx, uint32_t Sub, uint32_t Surface, uint32_t Decode, VDC_FRAME *F, char *Why, size_t Cap)
{
  CONFRUN_FAKE *Fk = (CONFRUN_FAKE *)Ctx;
  uint32_t      Index = Fk->Views;
  uint32_t      W;
  uint32_t      H;
  uint32_t      Bps;
  uint32_t      X;
  uint32_t      Y;
  size_t        Need;

  Fk->Views++;
  if (Index == Fk->FailView) {
    Fk->Failed = 1u;
    snprintf (Why, Cap, "CopySubresourceRegion and Map returned 0x887A0005 (fake)");
    return VCF_ERROR;
  }
  if ((Sub >= CONFRUN_SUBS) || (Sub >= Fk->Opens) || (Surface >= VCR_MAX_SURFACES)) {
    snprintf (Why, Cap, "surface %u of sub %u is outside the fake backend", (unsigned)Surface, (unsigned)Sub);
    return VCF_ERROR;
  }
  if (Fk->SurfDecode[Sub][Surface] != Decode) {
    Fk->Mismatch++;
    snprintf (Why, Cap, "surface %u of sub %u holds decode %d, the loop expects %u", (unsigned)Surface, (unsigned)Sub,
              (Fk->SurfDecode[Sub][Surface] == VCR_NO_DECODE) ? -1 : (int)Fk->SurfDecode[Sub][Surface],
              (unsigned)Decode);
    return VCF_ERROR;
  }
  if (Index < CONFRUN_VIEWS) {
    Fk->ViewDecode[Index] = Decode;
    Fk->ViewW[Index] = Fk->SurfW[Sub][Surface];
    Fk->ViewH[Index] = Fk->SurfH[Sub][Surface];
    Fk->ViewSubmits[Index] = Fk->Submits;
  }
  if (Decode < CONFRUN_DECODE) {
    Fk->Viewed[Decode] = 1u;
  }
  if (Sub + 1u < Fk->Opens) {
    Fk->CrossSub++;
  }
  W = Fk->Sub[Sub].Width;
  H = Fk->Sub[Sub].Height;
  Bps = (Fk->Sub[Sub].Profile.Format == VCR_FMT_P010) ? 2u : 1u;
  Need = (size_t)W * Bps * H + (size_t)W * Bps * (H / 2u);
  if (Need > Fk->Cap) {
    free (Fk->Buf);
    Fk->Buf = (uint8_t *)malloc (Need);
    Fk->Cap = (Fk->Buf != NULL) ? Need : 0u;
    if (Fk->Buf == NULL) {
      snprintf (Why, Cap, "malloc(%u) failed in the fake backend", (unsigned)Need);
      return VCF_ERROR;
    }
  }
  for (Y = 0u; Y < H + H / 2u; Y++) {
    uint8_t *Row = Fk->Buf + (size_t)Y * W * Bps;

    for (X = 0u; X < W; X++) {
      uint32_t V = 7u * Decode + 3u * Surface + X + 2u * Y;

      if (Bps == 2u) {
        uint32_t S = (V & 0x3FFu) << 6;

        Row[2u * X] = (uint8_t)(S & 0xFFu);
        Row[2u * X + 1u] = (uint8_t)(S >> 8);
      } else {
        Row[X] = (uint8_t)(V & 0xFFu);
      }
    }
  }
  F->Luma = Fk->Buf;
  F->Chroma = Fk->Buf + (size_t)W * Bps * H;
  F->Stride = W * Bps;
  F->Width = W;
  F->Height = H;
  F->Layout = (Bps == 2u) ? VDC_LAYOUT_P010 : VDC_LAYOUT_NV12;
  return VCF_PASS;
}

static void
ConfrunFakeClose (void *Ctx)
{
  ((CONFRUN_FAKE *)Ctx)->Closes++;
}

static void
ConfrunFakeLine (void *Ctx, uint32_t Kind, const char *Name, const char *Text)
{
  CONFRUN_FAKE *Fk = (CONFRUN_FAKE *)Ctx;

  (void)Name;
  if (Kind == VCR_LINE_FAIL) {
    if (Fk->FailLines == 0u) {
      snprintf (Fk->FirstFail, sizeof (Fk->FirstFail), "%s", Text);
    }
    Fk->FailLines++;
  } else if (Kind == VCR_LINE_SKIP) {
    Fk->SkipLines++;
  }
}

/* 经假后端解一段真实码流（ext-src 下的相对路径）。码流不在时写一行 SKIP 并回 0；Md5All 为 NULL 时不给参照。 */
static int
ConfrunRun (const char *Test, uint32_t Codec, const char *Rel, const char *Md5All, CONFRUN_FAKE *Fk, VCR_OUT *Out)
{
  char        Path[600];
  char        Text[512];
  FILE       *Probe = NULL;
  VDC_EXPECT  Expect;
  VCR_ARGS    A;
  VCR_BACKEND B;

  snprintf (Path, sizeof (Path), "%s/%s", LegacyExtDir (), Rel);
  if ((fopen_s (&Probe, Path, "rb") != 0) || (Probe == NULL)) {
    printf ("SKIP  %s: stream not found: %s (set VDECPROBE_EXT_SRC)\n", Test, Path);
    return 0;
  }
  fclose (Probe);
  Text[0] = '\0';
  if (VcrExpectLoad (NULL, Md5All, &Expect, Text, sizeof (Text)) == 0) {
    printf ("SKIP  %s: the expected digest was not accepted: %s\n", Test, Text);
    return 0;
  }
  memset (&A, 0, sizeof (A));
  A.Codec = Codec;
  A.Path = Path;
  B.Ctx = Fk;
  B.Open = ConfrunFakeOpen;
  B.Submit = ConfrunFakeSubmit;
  B.View = ConfrunFakeView;
  B.Close = ConfrunFakeClose;
  B.Line = ConfrunFakeLine;
  (void)VcrRunFile (&A, &Expect, &B, Out);
  VcrExpectFree (&Expect);
  return 1;
}

static void
ConfrunFakeFree (CONFRUN_FAKE *Fk)
{
  free (Fk->Buf);
  Fk->Buf = NULL;
  Fk->Cap = 0u;
}

/* 每段共有的核对：结论、输出帧数、三个回调的次数（循环自己的计数与假后端的计数一致）、自核没有不符、段末 Close
   恰好一次。Opens 为 0 时不核 Close。 */
static int
ConfrunCommon (const CONFRUN_FAKE *Fk, const VCR_OUT *Out, uint32_t WantResult, uint32_t Opens, uint32_t Submits,
               uint32_t Views)
{
  if (Fk->Mismatch != 0u) {
    Why ("the fake backend's self-check failed %u time(s); first FAIL line: %s", (unsigned)Fk->Mismatch,
         Fk->FirstFail);
    return 0;
  }
  if (Out->Conf.Result != WantResult) {
    Why ("result %s, expected %s; reason: %s", VcfResultName (Out->Conf.Result), VcfResultName (WantResult),
         (Out->Conf.Reason != NULL) ? Out->Conf.Reason : "-");
    return 0;
  }
  return ExpectU32 ("Open calls", Fk->Opens, Opens) && ExpectU32 ("Submit calls", Fk->Submits, Submits) &&
         ExpectU32 ("View calls", Fk->Views, Views) && ExpectU32 ("loop Opens", Out->Opens, Opens) &&
         ExpectU32 ("loop Submits", Out->Submits, Submits) && ExpectU32 ("loop Views", Out->Views, Views) &&
         ExpectU32 ("Close calls", Fk->Closes, (Opens > 0u) ? 1u : 0u);
}

static int
ConfrunSub (const CONFRUN_FAKE *Fk, uint32_t Sub, uint32_t Dxva, uint32_t Format, uint32_t W, uint32_t H,
            uint32_t Surfaces)
{
  const VCR_SUB *S = &Fk->Sub[Sub];

  return ExpectU32 ("sub profile", S->Profile.Dxva, Dxva) && ExpectU32 ("sub format", S->Profile.Format, Format) &&
         ExpectU32 ("sub width", S->Width, W) && ExpectU32 ("sub height", S->Height, H) &&
         ((Surfaces == 0u) || ExpectU32 ("sub surfaces", S->Surfaces, Surfaces));
}

#define CONFRUN_VP9_LF     "libvpx-vp9-full/vp90-2-09-lf_deltas.webm"
#define CONFRUN_VP9_RESIZE "libvpx-vp9-full/vp90-2-05-resize.ivf"
#define CONFRUN_VP9_INTER  "libvpx-vp9-full/vp90-2-21-resize_inter_320x180_5_1-2.webm"
#define CONFRUN_AV1_GRAIN  "aom-av1-full/av1-1-b8-23-film_grain-50.ivf"
#define CONFRUN_AV1_10BIT  "aom-av1-full/av1-1-b10-00-quantizer-00.ivf"

/* VP9 的隐藏帧：32 次提交、30 次读回，解码序号 1 与 15 从不读回，其余按解码次序读回。 */
static void
TestConfrunVp9LfDeltas (void)
{
  CONFRUN_FAKE *Fk = (CONFRUN_FAKE *)calloc (1u, sizeof (CONFRUN_FAKE));
  VCR_OUT       Out;
  uint32_t      I;
  uint32_t      Want = 0u;
  int           Ok;

  g_why[0] = '\0';
  if (Fk == NULL) {
    Why ("calloc failed");
    Expect ("confrun-vp9-lfdeltas", 0);
    return;
  }
  ConfrunFakeInit (Fk);
  if (ConfrunRun ("confrun-vp9-lfdeltas", VCF_CODEC_VP9, CONFRUN_VP9_LF, NULL, Fk, &Out) != 0) {
    Ok = ConfrunCommon (Fk, &Out, VCF_DECODED, 1u, 32u, 30u) &&
         ConfrunSub (Fk, 0u, VCR_DXVA_VP9_P0, VCR_FMT_NV12, 352u, 240u, 10u) && ExpectU32 ("frames", Out.Conf.Frames, 30u);
    for (I = 0u; (Ok != 0) && (I < 30u); I++) {
      if ((Want == 1u) || (Want == 15u)) {
        Want++;
      }
      Ok = ExpectU32 ("read-back decode index", Fk->ViewDecode[I], Want);
      Want++;
    }
    Expect ("confrun-vp9-lfdeltas", Ok);
  }
  ConfrunFakeFree (Fk);
  free (Fk);
}

/* 尺寸序列核对：View 依次的帧尺寸（假后端取图像参数的 width、height）。Runs 是 {宽, 高, 次数} 的三元组表。 */
static int
ConfrunSizes (const CONFRUN_FAKE *Fk, const uint32_t *Runs, uint32_t RunCount)
{
  uint32_t V = 0u;
  uint32_t R;
  uint32_t K;

  for (R = 0u; R < RunCount; R++) {
    for (K = 0u; K < Runs[3u * R + 2u]; K++, V++) {
      if ((Fk->ViewW[V] != Runs[3u * R]) || (Fk->ViewH[V] != Runs[3u * R + 1u])) {
        Why ("view %u is %ux%u, expected %ux%u", (unsigned)V, (unsigned)Fk->ViewW[V], (unsigned)Fk->ViewH[V],
             (unsigned)Runs[3u * R], (unsigned)Runs[3u * R + 1u]);
        return 0;
      }
    }
  }
  return 1;
}

static void
TestConfrunVp9Resize (void)
{
  static const uint32_t ResizeRuns[] = { 352u, 288u, 3u, 282u, 173u, 3u, 352u, 288u, 4u };
  static const uint32_t InterRuns[] = { 320u, 180u, 10u, 160u, 90u, 20u };
  CONFRUN_FAKE         *Fk = (CONFRUN_FAKE *)calloc (1u, sizeof (CONFRUN_FAKE));
  VCR_OUT               Out;

  if (Fk == NULL) {
    Why ("calloc failed");
    Expect ("confrun-vp9-resize", 0);
    return;
  }
  g_why[0] = '\0';
  ConfrunFakeInit (Fk);
  if (ConfrunRun ("confrun-vp9-resize", VCF_CODEC_VP9, CONFRUN_VP9_RESIZE, NULL, Fk, &Out) != 0) {
    Expect ("confrun-vp9-resize", ConfrunCommon (Fk, &Out, VCF_DECODED, 1u, Fk->Submits, 10u) &&
                                  ConfrunSub (Fk, 0u, VCR_DXVA_VP9_P0, VCR_FMT_NV12, 352u, 288u, 10u) &&
                                  ConfrunSizes (Fk, ResizeRuns, 3u));
  }
  ConfrunFakeFree (Fk);

  g_why[0] = '\0';
  ConfrunFakeInit (Fk);
  if (ConfrunRun ("confrun-vp9-resize-inter", VCF_CODEC_VP9, CONFRUN_VP9_INTER, NULL, Fk, &Out) != 0) {
    Expect ("confrun-vp9-resize-inter", ConfrunCommon (Fk, &Out, VCF_DECODED, 1u, Fk->Submits, 30u) &&
                                        ConfrunSub (Fk, 0u, VCR_DXVA_VP9_P0, VCR_FMT_NV12, 320u, 180u, 10u) &&
                                        ConfrunSizes (Fk, InterRuns, 2u));
  }
  ConfrunFakeFree (Fk);
  free (Fk);
}

/* AV1：胶片颗粒一段 11 次提交、10 次读回，其中 3 次读回之前没有新的提交（show_existing_frame）；10 位一段 P010。 */
static void
TestConfrunAv1 (void)
{
  CONFRUN_FAKE *Fk = (CONFRUN_FAKE *)calloc (1u, sizeof (CONFRUN_FAKE));
  VCR_OUT       Out;
  uint32_t      I;
  uint32_t      Existing = 0u;

  if (Fk == NULL) {
    Why ("calloc failed");
    Expect ("confrun-av1-grain", 0);
    return;
  }
  g_why[0] = '\0';
  ConfrunFakeInit (Fk);
  if (ConfrunRun ("confrun-av1-grain", VCF_CODEC_AV1, CONFRUN_AV1_GRAIN, NULL, Fk, &Out) != 0) {
    for (I = 1u; (I < Fk->Views) && (I < CONFRUN_VIEWS); I++) {
      if (Fk->ViewSubmits[I] == Fk->ViewSubmits[I - 1u]) {
        Existing++;
      }
    }
    Expect ("confrun-av1-grain", ConfrunCommon (Fk, &Out, VCF_DECODED, 1u, 11u, 10u) &&
                                 ConfrunSub (Fk, 0u, VCR_DXVA_AV1_P0, VCR_FMT_NV12, 352u, 288u, 10u) &&
                                 ExpectU32 ("views without a new submit", Existing, 3u));
  }
  ConfrunFakeFree (Fk);

  g_why[0] = '\0';
  ConfrunFakeInit (Fk);
  if (ConfrunRun ("confrun-av1-10bit", VCF_CODEC_AV1, CONFRUN_AV1_10BIT, NULL, Fk, &Out) != 0) {
    Expect ("confrun-av1-10bit", ConfrunCommon (Fk, &Out, VCF_DECODED, 1u, 2u, 2u) &&
                                 ConfrunSub (Fk, 0u, VCR_DXVA_AV1_P0, VCR_FMT_P010, 640u, 360u, 10u));
  }
  ConfrunFakeFree (Fk);
  free (Fk);
}

/* 后端在三处回失败：结论与原因按映射表，出错之后不再提交。 */
static void
TestConfrunBackendFail (void)
{
  CONFRUN_FAKE *Fk = (CONFRUN_FAKE *)calloc (1u, sizeof (CONFRUN_FAKE));
  VCR_OUT       Out;
  int           Ok;

  if (Fk == NULL) {
    Why ("calloc failed");
    Expect ("confrun-backend-fail-open", 0);
    return;
  }
  g_why[0] = '\0';
  ConfrunFakeInit (Fk);
  Fk->FailOpen = 1u;
  if (ConfrunRun ("confrun-backend-fail-open", VCF_CODEC_VP9, CONFRUN_VP9_LF, NULL, Fk, &Out) != 0) {
    Ok = ExpectU32 ("result", Out.Conf.Result, VCF_UNSUPPORTED) && ExpectU32 ("Submit calls", Fk->Submits, 0u) &&
         ExpectU32 ("View calls", Fk->Views, 0u) && ExpectU32 ("SKIP lines", Fk->SkipLines, 1u) &&
         ExpectU32 ("Close calls", Fk->Closes, 1u);
    if ((Ok != 0) && ((Out.Conf.Reason == NULL) || (strncmp (Out.Conf.Reason, "sub 0: the fake backend", 23u) != 0))) {
      Why ("reason \"%s\"", (Out.Conf.Reason != NULL) ? Out.Conf.Reason : "-");
      Ok = 0;
    }
    Expect ("confrun-backend-fail-open", Ok);
  }
  ConfrunFakeFree (Fk);

  g_why[0] = '\0';
  ConfrunFakeInit (Fk);
  Fk->FailSubmit = 5u;
  if (ConfrunRun ("confrun-backend-fail-submit", VCF_CODEC_VP9, CONFRUN_VP9_LF, NULL, Fk, &Out) != 0) {
    Ok = ExpectU32 ("result", Out.Conf.Result, VCF_ERROR) && ExpectU32 ("Submit calls", Fk->Submits, 6u) &&
         ExpectU32 ("submits after the failure", Fk->SubmitsAfterFail, 0u) && ExpectU32 ("Close calls", Fk->Closes, 1u);
    if ((Ok != 0) && ((Out.Conf.Reason == NULL) ||
                      (strcmp (Out.Conf.Reason, "frame 5: DecoderEndFrame returned 0x80004005 (fake)") != 0))) {
      Why ("reason \"%s\"", (Out.Conf.Reason != NULL) ? Out.Conf.Reason : "-");
      Ok = 0;
    }
    Expect ("confrun-backend-fail-submit", Ok);
  }
  ConfrunFakeFree (Fk);

  g_why[0] = '\0';
  ConfrunFakeInit (Fk);
  Fk->FailView = 3u;
  if (ConfrunRun ("confrun-backend-fail-view", VCF_CODEC_VP9, CONFRUN_VP9_LF, NULL, Fk, &Out) != 0) {
    Ok = ExpectU32 ("result", Out.Conf.Result, VCF_ERROR) && ExpectU32 ("View calls", Fk->Views, 4u) &&
         ExpectU32 ("submits after the failure", Fk->SubmitsAfterFail, 0u) && ExpectU32 ("Close calls", Fk->Closes, 1u);
    if ((Ok != 0) && ((Out.Conf.Reason == NULL) || (strstr (Out.Conf.Reason, "(fake)") == NULL))) {
      Why ("reason \"%s\"", (Out.Conf.Reason != NULL) ? Out.Conf.Reason : "-");
      Ok = 0;
    }
    Expect ("confrun-backend-fail-view", Ok);
  }
  ConfrunFakeFree (Fk);
  free (Fk);
}

/* 结论：不给参照得 decoded 与整段摘要；以它作 -md5all 得 pass；改掉一位得 fail 与整段不符的原因。 */
static void
TestConfrunVerdict (void)
{
  CONFRUN_FAKE *Fk = (CONFRUN_FAKE *)calloc (1u, sizeof (CONFRUN_FAKE));
  VCR_OUT       Out;
  char          Whole[VPA_MD5_HEX_BYTES];
  int           Ok;

  if (Fk == NULL) {
    Why ("calloc failed");
    Expect ("confrun-verdict", 0);
    return;
  }
  g_why[0] = '\0';
  ConfrunFakeInit (Fk);
  if (ConfrunRun ("confrun-verdict", VCF_CODEC_VP9, CONFRUN_VP9_LF, NULL, Fk, &Out) == 0) {
    free (Fk);
    return;
  }
  Ok = ExpectU32 ("result without a reference", Out.Conf.Result, VCF_DECODED) && (Out.Conf.Md5 != NULL);
  snprintf (Whole, sizeof (Whole), "%s", (Out.Conf.Md5 != NULL) ? Out.Conf.Md5 : "");
  ConfrunFakeFree (Fk);
  if (Ok != 0) {
    ConfrunFakeInit (Fk);
    (void)ConfrunRun ("confrun-verdict", VCF_CODEC_VP9, CONFRUN_VP9_LF, Whole, Fk, &Out);
    Ok = ExpectU32 ("result with the right digest", Out.Conf.Result, VCF_PASS);
    ConfrunFakeFree (Fk);
  }
  if (Ok != 0) {
    Whole[0] = (Whole[0] == '0') ? '1' : '0';
    ConfrunFakeInit (Fk);
    (void)ConfrunRun ("confrun-verdict", VCF_CODEC_VP9, CONFRUN_VP9_LF, Whole, Fk, &Out);
    Ok = ExpectU32 ("result with a wrong digest", Out.Conf.Result, VCF_FAIL) &&
         ExpectU32 ("FAIL lines", Fk->FailLines, 1u);
    if ((Ok != 0) && ((Out.Conf.Reason == NULL) || (strncmp (Out.Conf.Reason, "the whole-stream md5 ", 21u) != 0) ||
                      (strstr (Out.Conf.Reason, " differs from the expected ") == NULL))) {
      Why ("reason \"%s\"", (Out.Conf.Reason != NULL) ? Out.Conf.Reason : "-");
      Ok = 0;
    }
    ConfrunFakeFree (Fk);
  }
  Expect ("confrun-verdict", Ok);
  free (Fk);
}

/* 参照的读入：原因串与直通方式（VpConfExpect 调同一个函数）逐字相同。 */
static void
TestConfrunExpect (void)
{
  VDC_EXPECT E;
  char       Text[512];
  char       Want[600];
  int        Ok;

  g_why[0] = '\0';
  Ok = (VcrExpectLoad (NULL, "0123456789abcdef0123456789abcde", &E, Text, sizeof (Text)) == 0) &&
       ExpectStr ("31-digit reason", Text,
                  "-md5all \"0123456789abcdef0123456789abcde\" is not a 32-digit hexadecimal digest (the length is not "
                  "32 digits at offset 0)");
  Expect ("confrun-expect-short", Ok);

  g_why[0] = '\0';
  Ok = (VcrExpectLoad (NULL, "01234g6789abcdef0123456789abcdef", &E, Text, sizeof (Text)) == 0) &&
       ExpectStr ("non-hex reason", Text,
                  "-md5all \"01234g6789abcdef0123456789abcdef\" is not a 32-digit hexadecimal digest (a digit is not "
                  "hexadecimal at offset 5)");
  Expect ("confrun-expect-hex", Ok);

  g_why[0] = '\0';
  snprintf (Want, sizeof (Want), "cannot open %s", "Z:/no/such/dir/list.md5");
  Ok = (VcrExpectLoad ("Z:/no/such/dir/list.md5", NULL, &E, Text, sizeof (Text)) == 0) &&
       ExpectStr ("missing-file reason", Text, Want);
  Expect ("confrun-expect-missing", Ok);
}

/* ---- -via d3d11 后端的纯逻辑（vdecprobe_d3d11_conf.h 的前半） --------------------------------------------------- */

/* 枚举到的 GUID 到帧循环 profile：开发板实测报出的六个（"开发板事实"一节，-d3d11caps 的 GUID 前段）、现有 D3D11
   各组同样认作 H.264 的另一个值，以及"未定"一类：全零、前段相同而后段不同。 */
typedef struct {
  const char *Name;
  VCD_GUID    Guid;
  uint32_t    WantDxva;
} D3D11CONF_GUID;

static const D3D11CONF_GUID k_d3d11conf_guid[] = {
  { "d3d11conf-guid-h264", { 0x1b81be68u, 0xa0c7u, 0x11d3u, { 0xb9u, 0x84u, 0x00u, 0xc0u, 0x4fu, 0x2eu, 0x73u, 0xc5u } },
    VCR_DXVA_H264 },
  { "d3d11conf-guid-h264-full",
    { 0x1b81be93u, 0xa0c7u, 0x4b84u, { 0x9eu, 0xd3u, 0xa3u, 0x74u, 0xc7u, 0xf6u, 0xe1u, 0xf1u } }, VCR_DXVA_H264 },
  { "d3d11conf-guid-hevc-main",
    { 0x5b11d51bu, 0x2f4cu, 0x4452u, { 0xbcu, 0xc3u, 0x09u, 0xf2u, 0xa1u, 0x16u, 0x0cu, 0xc0u } }, VCR_DXVA_HEVC_MAIN },
  { "d3d11conf-guid-hevc-main10",
    { 0x107af0e0u, 0xef1au, 0x4d19u, { 0xabu, 0xa8u, 0x67u, 0xa1u, 0x63u, 0x07u, 0x3du, 0x13u } },
    VCR_DXVA_HEVC_MAIN10 },
  { "d3d11conf-guid-vp9-p0",
    { 0x463707f8u, 0xa1d0u, 0x4585u, { 0x87u, 0x6du, 0x83u, 0xaau, 0x6du, 0x60u, 0xb8u, 0x9eu } }, VCR_DXVA_VP9_P0 },
  { "d3d11conf-guid-vp9-p2",
    { 0xa4c749efu, 0x6ecfu, 0x48aau, { 0x84u, 0x48u, 0x50u, 0xa7u, 0xa1u, 0x16u, 0x5fu, 0xf7u } },
    VCR_DXVA_VP9_P2_10 },
  { "d3d11conf-guid-av1",
    { 0xb8be4ccbu, 0xcf53u, 0x46bau, { 0x8du, 0x59u, 0xd6u, 0xb8u, 0xa6u, 0xdau, 0x5du, 0x2au } }, VCR_DXVA_AV1_P0 },
  { "d3d11conf-guid-zero", { 0u, 0u, 0u, { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u } }, VCR_DXVA_NONE },
  /* 前段与 AV1 profile 0 相同、末字节不同：整块比较，不按前段认 */
  { "d3d11conf-guid-av1-tail",
    { 0xb8be4ccbu, 0xcf53u, 0x46bau, { 0x8du, 0x59u, 0xd6u, 0xb8u, 0xa6u, 0xdau, 0x5du, 0x2bu } }, VCR_DXVA_NONE },
};

static void
TestD3d11ConfGuid (void)
{
  uint32_t I;

  for (I = 0u; I < (uint32_t)(sizeof (k_d3d11conf_guid) / sizeof (k_d3d11conf_guid[0])); I++) {
    const D3D11CONF_GUID *C = &k_d3d11conf_guid[I];

    g_why[0] = '\0';
    Expect (C->Name, ExpectU32 ("dxva", VcdDxvaOfGuid (&C->Guid), C->WantDxva));
  }
}

/* 输出格式与 DXGI_FORMAT 两个方向的映射：NV12 = 103、P010 = 104；DXGI_FORMAT_UNKNOWN（0）与别的格式
   （B8G8R8A8_UNORM = 87）没有对应的输出格式，帧循环不认识的格式号映射到 DXGI_FORMAT_UNKNOWN。 */
static void
TestD3d11ConfFormat (void)
{
  int Ok;

  g_why[0] = '\0';
  Ok = ExpectU32 ("NV12", VcdDxgiFormat (VCR_FMT_NV12), 103u) && ExpectU32 ("P010", VcdDxgiFormat (VCR_FMT_P010), 104u) &&
       ExpectU32 ("unknown format", VcdDxgiFormat (7u), 0u) &&
       ExpectU32 ("dxgi 103", VcdFormatOfDxgi (103u), VCR_FMT_NV12) &&
       ExpectU32 ("dxgi 104", VcdFormatOfDxgi (104u), VCR_FMT_P010) &&
       ExpectU32 ("dxgi UNKNOWN", VcdFormatOfDxgi (0u), VCD_NO_FORMAT) &&
       ExpectU32 ("dxgi 87", VcdFormatOfDxgi (87u), VCD_NO_FORMAT);
  Expect ("d3d11conf-format", Ok);
}

/* ConfigBitstreamRaw 的选取：H.264 要 2（开发板只给 2），其余要 1；没有所要的值时不退回第 0 项。 */
typedef struct {
  const char *Name;
  uint32_t    Dxva;
  uint32_t    Raw[3];
  uint32_t    Count;
  int         WantPick;
} D3D11CONF_PICK;

static const D3D11CONF_PICK k_d3d11conf_pick[] = {
  { "d3d11conf-config-h264-board", VCR_DXVA_H264, { 2u, 0u, 0u }, 1u, 0 },
  { "d3d11conf-config-h264-both", VCR_DXVA_H264, { 1u, 2u, 0u }, 2u, 1 },
  { "d3d11conf-config-h264-raw1-only", VCR_DXVA_H264, { 1u, 0u, 0u }, 1u, -1 },
  { "d3d11conf-config-hevc-board", VCR_DXVA_HEVC_MAIN, { 1u, 0u, 0u }, 1u, 0 },
  { "d3d11conf-config-vp9-p2", VCR_DXVA_VP9_P2_10, { 2u, 1u, 0u }, 2u, 1 },
  { "d3d11conf-config-av1-none", VCR_DXVA_AV1_P0, { 0u, 0u, 0u }, 0u, -1 },
  { "d3d11conf-config-unknown-profile", VCR_DXVA_NONE, { 1u, 2u, 0u }, 2u, -1 },
};

static void
TestD3d11ConfConfig (void)
{
  static const uint32_t k_want[7][2] = {
    { VCR_DXVA_H264, 2u }, { VCR_DXVA_HEVC_MAIN, 1u }, { VCR_DXVA_HEVC_MAIN10, 1u }, { VCR_DXVA_VP9_P0, 1u },
    { VCR_DXVA_VP9_P2_10, 1u }, { VCR_DXVA_AV1_P0, 1u }, { VCR_DXVA_NONE, 0u }
  };
  uint32_t I;
  char     List[32];
  int      Ok = 1;

  g_why[0] = '\0';
  for (I = 0u; (Ok != 0) && (I < 7u); I++) {
    Ok = ExpectU32 (VcrDxvaName (k_want[I][0]), VcdWantRaw (k_want[I][0]), k_want[I][1]);
  }
  Expect ("d3d11conf-want-raw", Ok);

  for (I = 0u; I < (uint32_t)(sizeof (k_d3d11conf_pick) / sizeof (k_d3d11conf_pick[0])); I++) {
    const D3D11CONF_PICK *C = &k_d3d11conf_pick[I];
    int                   Got = VcdPickConfig (C->Raw, C->Count, VcdWantRaw (C->Dxva));

    g_why[0] = '\0';
    if (Got != C->WantPick) {
      Why ("picked %d, expected %d", Got, C->WantPick);
    }
    Expect (C->Name, Got == C->WantPick);
  }

  g_why[0] = '\0';
  VcdRawList (k_d3d11conf_pick[1].Raw, 2u, List, sizeof (List));
  Ok = ExpectStr ("list", List, "1, 2");
  if (Ok != 0) {
    VcdRawList (k_d3d11conf_pick[5].Raw, 0u, List, sizeof (List));
    Ok = ExpectStr ("empty list", List, "none");
  }
  Expect ("d3d11conf-config-list", Ok);
}

/* ---- H.264 与 HEVC 两支 ---- */

typedef struct {
  const char *Name;
  uint32_t    Codec;
  const char *Rel;
  uint32_t    Submits;
  uint32_t    Views;
  uint32_t    Pairs;        /* 场对的第二场（VCR_NO_DECODE 不核） */
  uint32_t    Dxva;         /* VCR_DXVA_NONE 不核子段 */
  uint32_t    Format;
  uint32_t    Width;
  uint32_t    Height;
  uint32_t    Surfaces;
} CONFRUN_STREAM;

static const CONFRUN_STREAM k_confrun_streams[] = {
  { "confrun-h264-paff", VCF_CODEC_H264, "jvt-conformance-full/extracted/CVPA1_TOSHIBA_B/CVPA1_TOSHIBA_B.264", 138u,
    90u, 48u, VCR_DXVA_NONE, 0u, 0u, 0u, 0u },
  { "confrun-h264-field", VCF_CODEC_H264, "jvt-conformance-full/extracted/CVFI1_Sony_D/CVFI1_Sony_D.jsv", 34u, 17u,
    17u, VCR_DXVA_NONE, 0u, 0u, 0u, 0u },
  { "confrun-h264-mbaff", VCF_CODEC_H264, "jvt-conformance-full/extracted/CVMA1_TOSHIBA_B/CVMA1_TOSHIBA_B.264", 90u,
    90u, 0u, VCR_DXVA_NONE, 0u, 0u, 0u, 0u },
  { "confrun-h264-mmco", VCF_CODEC_H264, "jvt-conformance-full/extracted/MR1_BT_A/MR1_BT_A.h264", 62u, 62u, 0u,
    VCR_DXVA_NONE, 0u, 0u, 0u, 0u },
  { "confrun-h264-frext", VCF_CODEC_H264, "jvt-conformance-full/extracted/FRExt1_Panasonic_D/FRExt1_Panasonic.avc", 8u,
    8u, 0u, VCR_DXVA_H264, VCR_FMT_NV12, 352u, 288u, 0u },
  { "confrun-hevc-wpp", VCF_CODEC_HEVC, "jctvc-conformance/extracted/WPP_A_ericsson_MAIN_2/WPP_A_ericsson_MAIN_2.bit",
    48u, 48u, VCR_NO_DECODE, VCR_DXVA_HEVC_MAIN, VCR_FMT_NV12, 416u, 240u, 17u },
  { "confrun-hevc-main10", VCF_CODEC_HEVC,
    "jctvc-conformance/extracted/WPP_A_ericsson_MAIN10_2/WPP_A_ericsson_MAIN10_2.bit", 48u, 48u, VCR_NO_DECODE,
    VCR_DXVA_HEVC_MAIN10, VCR_FMT_P010, 416u, 240u, 17u },
};

static void
TestConfrunStreams (void)
{
  CONFRUN_FAKE *Fk = (CONFRUN_FAKE *)calloc (1u, sizeof (CONFRUN_FAKE));
  VCR_OUT       Out;
  uint32_t      I;

  if (Fk == NULL) {
    Why ("calloc failed");
    Expect ("confrun-streams", 0);
    return;
  }
  for (I = 0u; I < (uint32_t)(sizeof (k_confrun_streams) / sizeof (k_confrun_streams[0])); I++) {
    const CONFRUN_STREAM *C = &k_confrun_streams[I];
    int                   Ok;

    g_why[0] = '\0';
    ConfrunFakeInit (Fk);
    if (ConfrunRun (C->Name, C->Codec, C->Rel, NULL, Fk, &Out) == 0) {
      continue;
    }
    Ok = ConfrunCommon (Fk, &Out, VCF_DECODED, 1u, C->Submits, C->Views) &&
         ExpectU32 ("frames", Out.Conf.Frames, C->Views);
    if ((Ok != 0) && (C->Pairs != VCR_NO_DECODE)) {
      Ok = ExpectU32 ("second fields written to the first field's surface", Fk->PairSeconds, C->Pairs);
    }
    if ((Ok != 0) && (C->Dxva != VCR_DXVA_NONE)) {
      Ok = ConfrunSub (Fk, 0u, C->Dxva, C->Format, C->Width, C->Height, C->Surfaces);
    }
    Expect (C->Name, Ok);
    ConfrunFakeFree (Fk);
  }
  free (Fk);
}

/* HEVC 的子段：RAP_B_Bossen_2 三个子段（448×256、416×240、448×256），跳过的 RASL 不提交；一致性窗口一段每次
   读回都裁成 412×236。 */
static void
TestConfrunHevcSubs (void)
{
  CONFRUN_FAKE *Fk = (CONFRUN_FAKE *)calloc (1u, sizeof (CONFRUN_FAKE));
  VCR_OUT       Out;
  int           Ok;

  if (Fk == NULL) {
    Why ("calloc failed");
    Expect ("confrun-hevc-rapb", 0);
    return;
  }
  g_why[0] = '\0';
  ConfrunFakeInit (Fk);
  if (ConfrunRun ("confrun-hevc-rapb", VCF_CODEC_HEVC, "jctvc-conformance/extracted/RAP_B_Bossen_2/RAP_B_Bossen_2.bit",
                  NULL, Fk, &Out) != 0) {
    Ok = ConfrunCommon (Fk, &Out, VCF_DECODED, 3u, 83u, 80u) &&
         ConfrunSub (Fk, 0u, VCR_DXVA_HEVC_MAIN, VCR_FMT_NV12, 448u, 256u, 17u) &&
         ConfrunSub (Fk, 1u, VCR_DXVA_HEVC_MAIN, VCR_FMT_NV12, 416u, 240u, 17u) &&
         ConfrunSub (Fk, 2u, VCR_DXVA_HEVC_MAIN, VCR_FMT_NV12, 448u, 256u, 17u);
    printf ("INFO  confrun-hevc-rapb: %u read-back(s) of an older sub-segment after a newer one was opened\n",
            (unsigned)Fk->CrossSub);
    Expect ("confrun-hevc-rapb", Ok);
  }
  ConfrunFakeFree (Fk);

  g_why[0] = '\0';
  ConfrunFakeInit (Fk);
  if (ConfrunRun ("confrun-hevc-confwin", VCF_CODEC_HEVC,
                  "jctvc-conformance/extracted/CONFWIN_A_Sony_1/CONFWIN_A_Sony_1.bit", NULL, Fk, &Out) != 0) {
    Expect ("confrun-hevc-confwin", ConfrunCommon (Fk, &Out, VCF_DECODED, 1u, Fk->Submits, 60u) &&
                                    ExpectU32 ("crop width", Out.LastCrop.Width, 412u) &&
                                    ExpectU32 ("crop height", Out.LastCrop.Height, 236u) &&
                                    ExpectU32 ("crop size changes", Out.CropChanges, 0u));
  }
  ConfrunFakeFree (Fk);
  free (Fk);
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunConf (void)
{
  TestConfMd5Nv12 ();
  TestConfMd5P010 ();
  TestConfMd5Rk10 ();
  TestConfMd5Rk10Board ();
  TestConfMd5Mono ();
  TestConfGridBlock ();
  TestConfGridNv12 ();
  TestConfGridTenBit ();
  TestConfRect ();
  TestConfAv1Md5 ();
  TestConfVp9Rk10Md5 ();
  TestConfMd5OddSize ();
  TestConfMd5Stream ();
  TestConfVerdictOrder ();
  TestConfVerdictCount ();
  TestConfVerdictWhole ();
  TestConfHex ();
  TestConfMd5Lines ();
  TestConfFrameList ();
  TestConfSniff ();
  TestConfIvfFourCc ();
  TestConfWebm ();
  TestConfWebmMany ();
  TestConfWebmClusterOrder ();
  TestConfWebmClusterAfterBlock ();
  TestConfWebmClusterRange ();
  TestConfWebmClusterBlockGroup ();
  TestConfWebmClusterFile ();
  TestConfWebmClusterSuperframe ();
  TestConfrunReadback ();
  TestConfrunPick ();
  TestConfrunVp9LfDeltas ();
  TestConfrunVp9Resize ();
  TestConfrunAv1 ();
  TestConfrunBackendFail ();
  TestConfrunVerdict ();
  TestConfrunExpect ();
  TestConfrunStreams ();
  TestConfrunHevcSubs ();
  TestD3d11ConfGuid ();
  TestD3d11ConfFormat ();
  TestD3d11ConfConfig ();
}

/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_av1.c：AV1 组：IVF、OBU、MD5 与 .md5 参照、参考状态、DXVA 结构、真实向量、时间单元遍历与多层帧头
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunAv1 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * AV1 的用例（vdecprobe_av1.h）覆盖主机侧的 IVF 文件头与帧头、OBU 头与 leb128、参考状态与
 * 两种 DXVA 结构、OBU 组帧的摘要与 .md5 参照文本。参考状态按手拼的关键帧加两个帧间帧逐帧
 * 核对表面分配、槽轮换与 DXVA 各字段，show_existing_frame 另核不提交、关键帧刷新全部槽与
 * display_frame_id；真实向量按只读目录里的 .ivf 与 .md5 原样打开，核帧数、OBU 能拆完、序列头
 * 的尺寸与位深、组帧帧数与参照条数三者相同。生成的向量头（vdecprobe_av1_vectors.h）另用
 * 同一组接口逐段重读，核显示帧数与 MD5 条数；多层帧头（vdecprobe_av1_layer_vectors.h）
 * 核对按 OBU 层号解析 buffer_removal_time；DXVA 另核参考尺寸不同的缩放、超分帧的
 * width/superres_denom、10 位 bitdepth、SDK 枚举边界与 Reserved 字段。
 */
#include "vdecprobe_test_priv.h"
#include "vdecprobe_av1_vectors.h"
#include "vdecprobe_av1_layer_vectors.h"   /* 多层码流的帧头原样字节（av1-layer-* 用例） */
#include "vdecprobe_test_conf_priv.h"

/* ---- AV1 的 IVF、OBU、序列头、MD5 与 .md5 参照（vdecprobe_av1.h） -------------------------------------------- */

/* 下载的向量在只读目录里，单测按原样打开作真实输入，不复制、不改写。目录用环境变量
   VDECPROBE_AV1_VECTORS 覆盖（换了机器或下载到别处时用），缺省是 ext-src 下的 aom-test-data（ExtSrcDir）。
   目录不在时各用例写 SKIP 与原因，不判失败：这些用例要真实输入，跳过好过用假数据。 */
#define AV1_VECTOR_SUBDIR "aom-test-data"

static const char *
Av1VectorDir (void)
{
  static char Def[512];
  const char *Env = getenv ("VDECPROBE_AV1_VECTORS");

  return ((Env != NULL) && (Env[0] != '\0')) ? Env : ExtSrcDir (Def, sizeof (Def), AV1_VECTOR_SUBDIR);
}

/* 目录不存在（或不是目录）时返回 0。 */
static int
Av1VectorDirExists (void)
{
  struct _stat St;

  if (_stat (Av1VectorDir (), &St) != 0) {
    return 0;
  }
  return ((St.st_mode & _S_IFDIR) != 0) ? 1 : 0;
}

/* 目录与文件名拼成完整路径：目录末尾有没有分隔符都行。 */
static void
Av1VectorPath (char *Dst, size_t Cap, const char *Name)
{
  const char *Dir = Av1VectorDir ();
  size_t Len = strlen (Dir);

  snprintf (Dst, Cap, "%s%s%s", Dir,
            ((Len != 0u) && ((Dir[Len - 1u] == '/') || (Dir[Len - 1u] == '\\'))) ? "" : "/",
            Name);
}

void
Av1Put16 (uint8_t *P, uint16_t V)
{
  P[0] = (uint8_t)(V & 0xffu);
  P[1] = (uint8_t)(V >> 8);
}

void
Av1Put32 (uint8_t *P, uint32_t V)
{
  P[0] = (uint8_t)(V & 0xffu);
  P[1] = (uint8_t)((V >> 8) & 0xffu);
  P[2] = (uint8_t)((V >> 16) & 0xffu);
  P[3] = (uint8_t)((V >> 24) & 0xffu);
}

/* 拼一段 IVF：文件头 HeaderLen 字节（DKIF/AV01），每帧 1 字节载荷，值按帧号递增。 */
size_t
Av1IvfBuild (uint8_t *Buf, size_t Cap, uint32_t HeaderLen, uint32_t FrameCount)
{
  size_t P = HeaderLen;
  uint32_t I;

  memset (Buf, 0, Cap);
  memcpy (Buf, "DKIF", 4);
  Av1Put16 (Buf + 4, 0u);
  Av1Put16 (Buf + 6, (uint16_t)HeaderLen);
  memcpy (Buf + 8, "AV01", 4);
  Av1Put16 (Buf + 12, 64u);
  Av1Put16 (Buf + 14, 64u);
  Av1Put32 (Buf + 16, 30u);
  Av1Put32 (Buf + 20, 1u);
  Av1Put32 (Buf + 24, FrameCount);
  Av1Put32 (Buf + 28, 0u);
  for (I = 0u; I < FrameCount; I++) {
    Av1Put32 (Buf + P, 1u);
    Av1Put32 (Buf + P + 4u, I);
    Av1Put32 (Buf + P + 8u, 0u);
    Buf[P + 12u] = (uint8_t)('A' + I);
    P += 13u;
  }
  return P;
}

/* 拼一个 OBU：头、可选扩展头、可选 leb128 长度、载荷。HasSize 为 0 时载荷取到缓冲末尾，
   调用方只能在最后一个 OBU 上这样写。返回写出的字节数。 */
static size_t
Av1ObuEmit (uint8_t *P, uint32_t Type, int HasExt, uint32_t TemporalId,
            uint32_t SpatialId, int HasSize, const uint8_t *Payload, uint32_t Size)
{
  size_t N = 0u;
  uint32_t V;

  P[N++] = (uint8_t)((Type << 3) | (HasExt ? 4u : 0u) | (HasSize ? 2u : 0u));
  if (HasExt) {
    P[N++] = (uint8_t)((TemporalId << 5) | (SpatialId << 3));
  }
  if (HasSize) {
    V = Size;
    do {
      uint8_t B = (uint8_t)(V & 0x7fu);

      V >>= 7;
      if (V != 0u) {
        B = (uint8_t)(B | 0x80u);
      }
      P[N++] = B;
    } while (V != 0u);
  }
  if ((Size != 0u) && (Payload != NULL)) {
    memcpy (P + N, Payload, Size);
    N += Size;
  }
  return N;
}

static uint8_t *
Av1ReadFile (const char *Path, size_t *Bytes)
{
  FILE *F = fopen (Path, "rb");
  long Len;
  uint8_t *Buf;

  *Bytes = 0u;
  if (F == NULL) {
    return NULL;
  }
  if ((fseek (F, 0, SEEK_END) != 0) || ((Len = ftell (F)) < 0)) {
    fclose (F);
    return NULL;
  }
  rewind (F);
  Buf = (uint8_t *)malloc ((size_t)Len + 1u);
  if (Buf == NULL) {
    fclose (F);
    return NULL;
  }
  *Bytes = fread (Buf, 1u, (size_t)Len, F);
  Buf[*Bytes] = 0u;
  fclose (F);
  return Buf;
}

/* RFC 1321 附录 A.5 的七个测试串；另把一段分次送入与一次送入对照。 */
static void
TestAv1Md5Vectors (void)
{
  static const struct {
    const char *Text;
    const char *Hex;
  } k_cases[] = {
    { "",                                                               "d41d8cd98f00b204e9800998ecf8427e" },
    { "a",                                                              "0cc175b9c0f1b6a831c399e269772661" },
    { "abc",                                                            "900150983cd24fb0d6963f7d28e17f72" },
    { "message digest",                                                 "f96b697d7cb7938d525a2f31aaf161d0" },
    { "abcdefghijklmnopqrstuvwxyz",                                     "c3fcd3d76192e4007dfb496cca67e13b" },
    { "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "d174ab98d277d9f5a5611c2c9f419d9f" },
    { "12345678901234567890123456789012345678901234567890123456789012345678901234567890",
      "57edf4a22be3c955ac49da2e2107b67a" }
  };
  unsigned I;
  int Ok = 1;
  char Hex[VPA_MD5_HEX_BYTES];

  g_why[0] = '\0';
  for (I = 0u; I < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); I++) {
    VpaMd5Of ((const uint8_t *)k_cases[I].Text, strlen (k_cases[I].Text), Hex);
    Ok = Ok && ExpectAv1Str ("rfc1321", Hex, k_cases[I].Hex);
  }
  Expect ("av1-md5-rfc1321", Ok);

  /* 分次送入 abc 与一次送入相同；分次的第一段跨到 64 字节分组边界之外。 */
  {
    VPA_MD5 Ctx;
    uint8_t Digest[VPA_MD5_DIGEST_BYTES];
    char One[VPA_MD5_HEX_BYTES];
    char Many[VPA_MD5_HEX_BYTES];
    uint8_t Buf[200];
    unsigned J;

    for (J = 0u; J < sizeof (Buf); J++) {
      Buf[J] = (uint8_t)J;
    }
    VpaMd5Of (Buf, sizeof (Buf), One);
    VpaMd5Init (&Ctx);
    VpaMd5Update (&Ctx, Buf, 1u);
    VpaMd5Update (&Ctx, Buf + 1u, 62u);
    VpaMd5Update (&Ctx, Buf + 63u, 64u);
    VpaMd5Update (&Ctx, Buf + 127u, sizeof (Buf) - 127u);
    VpaMd5Final (&Ctx, Digest);
    VpaMd5Hex (Digest, Many);
    Ok = ExpectAv1Str ("chunked md5", Many, One);
    Expect ("av1-md5-chunked", Ok);
  }

  /* 一百万个 a：A.5 的最后一个测试串，核对分次送入跨大量分组仍正确。 */
  {
    VPA_MD5 Ctx;
    uint8_t Digest[VPA_MD5_DIGEST_BYTES];
    uint8_t Chunk[97];
    size_t Done = 0u;

    memset (Chunk, 'a', sizeof (Chunk));
    VpaMd5Init (&Ctx);
    while (Done + sizeof (Chunk) <= 1000000u) {
      VpaMd5Update (&Ctx, Chunk, sizeof (Chunk));
      Done += sizeof (Chunk);
    }
    VpaMd5Update (&Ctx, Chunk, 1000000u - Done);
    VpaMd5Final (&Ctx, Digest);
    VpaMd5Hex (Digest, Hex);
    Ok = ExpectAv1Str ("million a", Hex, "7707d6ae4e027c70eea2a935c2296f21");
    Expect ("av1-md5-million", Ok);
  }
}

/* IVF 文件头与每帧 12 字节帧头：手拼的两帧逐字段核对，以及坏标记、坏 fourcc、
   头长越界、截断、容量不足、零帧与「未指定」字段取非零值各一例。 */
static void
TestAv1Ivf (void)
{
  uint8_t Buf[512];
  uint8_t Alt[512];
  VPA_IVF Head;
  VPA_IVF_FRAME Frames[VPA_MD5_TEXT_MAX_ENTRIES];
  uint32_t Count = 0u;
  size_t Len;
  size_t I;
  int Ok = 1;
  int Rc;

  g_why[0] = '\0';
  Len = Av1IvfBuild (Buf, sizeof (Buf), 32u, 2u);
  Rc = VpaIvfParseFrames (Buf, Len, &Head, Frames, VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = Ok && ExpectU32 ("parse rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("frame count", Count, 2u);
  Ok = Ok && ExpectU32 ("header frame count", Head.FrameCount, 2u);
  Ok = Ok && ExpectU32 ("header bytes", Head.HeaderBytes, 32u);
  Ok = Ok && ExpectU32 ("width", Head.Width, 64u);
  Ok = Ok && ExpectU32 ("height", Head.Height, 64u);
  Ok = Ok && ExpectU32 ("rate", Head.Rate, 30u);
  Ok = Ok && ExpectU32 ("scale", Head.Scale, 1u);
  Ok = Ok && ExpectU32 ("unused", Head.Unused, 0u);
  Ok = Ok && ExpectU32 ("fourcc", (uint32_t)(memcmp (Head.FourCc, "AV01", 4) == 0), 1u);
  for (I = 0u; (I < Count) && (Ok != 0); I++) {
    Ok = Ok && ExpectU32 ("frame size", Frames[I].Bytes, 1u);
    Ok = Ok && ExpectU32 ("frame timestamp", (uint32_t)Frames[I].Timestamp, (uint32_t)I);
    Ok = Ok && ExpectU32 ("frame data", Frames[I].Data[0], (uint32_t)('A' + I));
  }
  Expect ("av1-ivf-fields", Ok);

  /* 头长 40：帧头从 40 起，仍按文件头里的值取。 */
  Len = Av1IvfBuild (Alt, sizeof (Alt), 40u, 2u);
  Rc = VpaIvfParseFrames (Alt, Len, &Head, Frames, VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = ExpectU32 ("header40 rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("header40 count", Count, 2u);
  Ok = Ok && ExpectU32 ("header40 data", Frames[0].Data[0], (uint32_t)'A');
  Expect ("av1-ivf-header40", Ok);

  /* 版本、帧率、未用四字节没有定义取值范围：逐个给非零值，解析仍成功。 */
  Len = Av1IvfBuild (Buf, sizeof (Buf), 32u, 2u);
  Av1Put16 (Buf + 4, 0xffffu);
  Av1Put32 (Buf + 16, 0xffffffffu);
  Av1Put32 (Buf + 20, 0x80000000u);
  Av1Put32 (Buf + 28, 0xdeadbeefu);
  Rc = VpaIvfParseFrames (Buf, Len, &Head, Frames, VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = ExpectU32 ("unspecified rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("unspecified version", Head.Version, 0xffffu);
  Ok = Ok && ExpectU32 ("unspecified unused", Head.Unused, 0xdeadbeefu);
  Expect ("av1-ivf-unspecified", Ok);

  /* 零帧：帧数为 0，Count 为 0，没有帧头要读。 */
  Len = Av1IvfBuild (Buf, sizeof (Buf), 32u, 0u);
  Rc = VpaIvfParseFrames (Buf, Len, &Head, Frames, VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = ExpectU32 ("zero frame rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("zero frame count", Count, 0u);
  Expect ("av1-ivf-zero-frames", Ok);

  /* 坏输入：标记、fourcc、头长、截断、容量，各判到具体原因码，并核对写出的字段名。 */
  Len = Av1IvfBuild (Buf, sizeof (Buf), 32u, 2u);
  Buf[0] = 'X';
  Rc = VpaIvfParseFrames (Buf, Len, &Head, Frames, VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = ExpectU32 ("bad magic", (uint32_t)Rc, (uint32_t)VPA_ERR_MAGIC);
  Ok = Ok && ExpectAv1Str ("bad magic field", Head.Err.Field, "ivf.magic");
  Av1IvfBuild (Buf, sizeof (Buf), 32u, 2u);
  Buf[8] = 'V';
  Rc = VpaIvfParseFrames (Buf, Len, &Head, Frames, VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = Ok && ExpectU32 ("bad fourcc", (uint32_t)Rc, (uint32_t)VPA_ERR_MAGIC);
  Ok = Ok && ExpectAv1Str ("bad fourcc field", Head.Err.Field, "ivf.fourcc");
  Av1IvfBuild (Buf, sizeof (Buf), 32u, 2u);
  Rc = VpaIvfParseFrames (Buf, 31u, &Head, Frames, VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = Ok && ExpectU32 ("short file header", (uint32_t)Rc, (uint32_t)VPA_ERR_TRUNC);
  Av1Put16 (Buf + 6, 31u);
  Rc = VpaIvfParseFrames (Buf, Len, &Head, Frames, VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = Ok && ExpectU32 ("header too small", (uint32_t)Rc, (uint32_t)VPA_ERR_HEADER);
  Av1Put16 (Buf + 6, (uint16_t)(Len + 1u));
  Rc = VpaIvfParseFrames (Buf, Len, &Head, Frames, VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = Ok && ExpectU32 ("header out of buffer", (uint32_t)Rc, (uint32_t)VPA_ERR_HEADER);
  Av1Put16 (Buf + 6, 32u);
  Rc = VpaIvfParseFrames (Buf, 43u, &Head, Frames, VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = Ok && ExpectU32 ("short frame header", (uint32_t)Rc, (uint32_t)VPA_ERR_TRUNC);
  Rc = VpaIvfParseFrames (Buf, 44u, &Head, Frames, VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = Ok && ExpectU32 ("short frame payload", (uint32_t)Rc, (uint32_t)VPA_ERR_TRUNC);
  Rc = VpaIvfParseFrames (Buf, Len, &Head, Frames, 1u, &Count);
  Ok = Ok && ExpectU32 ("frame capacity", (uint32_t)Rc, (uint32_t)VPA_ERR_CAPACITY);
  Expect ("av1-ivf-reject", Ok);
}

/* OBU 的头、扩展、leb128、无长度字段，以及保留类型与增强层的跳过标记。
   保留类型 0、9～14 与 temporal_id、spatial_id 的每个取值都各输入一遍。 */
static void
TestAv1Obu (void)
{
  uint8_t Buf[512];
  static const uint8_t k_abc[3] = { 'a', 'b', 'c' };
  static const uint8_t k_de[2] = { 'd', 'e' };
  VPA_OBU Obu;
  size_t Next = 0u;
  size_t Pos;
  size_t N;
  int Ok = 1;
  int Rc;
  unsigned T;
  unsigned S;

  g_why[0] = '\0';
  /* 时间分隔符 + 序列头 + 帧：三段的头、长度、载荷与 Skip 逐个核对。 */
  N = 0u;
  N += Av1ObuEmit (Buf + N, VPA_OBU_TEMPORAL_DELIMITER, 0, 0u, 0u, 1, NULL, 0u);
  N += Av1ObuEmit (Buf + N, VPA_OBU_SEQUENCE_HEADER, 0, 0u, 0u, 1, k_abc, 3u);
  N += Av1ObuEmit (Buf + N, VPA_OBU_FRAME, 0, 0u, 0u, 1, k_de, 2u);
  Pos = 0u;
  Rc = VpaObuNext (Buf, N, Pos, &Obu, &Next);
  Ok = Ok && ExpectU32 ("td rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("td type", Obu.Type, VPA_OBU_TEMPORAL_DELIMITER);
  Ok = Ok && ExpectU32 ("td size", Obu.Size, 0u);
  Ok = Ok && ExpectU32 ("td skip", (uint32_t)(Obu.Skip != 0), 1u);
  Pos = Next;
  Rc = VpaObuNext (Buf, N, Pos, &Obu, &Next);
  Ok = Ok && ExpectU32 ("seq rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("seq type", Obu.Type, VPA_OBU_SEQUENCE_HEADER);
  Ok = Ok && ExpectU32 ("seq header", (uint32_t)Obu.HeaderBytes, 2u);
  Ok = Ok && ExpectU32 ("seq size", Obu.Size, 3u);
  Ok = Ok && ExpectU32 ("seq skip", (uint32_t)Obu.Skip, 0u);
  Ok = Ok && ExpectU32 ("seq payload", (uint32_t)(memcmp (Obu.Payload, "abc", 3u) == 0), 1u);
  Pos = Next;
  Rc = VpaObuNext (Buf, N, Pos, &Obu, &Next);
  Ok = Ok && ExpectU32 ("frame type", Obu.Type, VPA_OBU_FRAME);
  Ok = Ok && ExpectU32 ("frame size", Obu.Size, 2u);
  Ok = Ok && ExpectU32 ("frame end", (uint32_t)Next, (uint32_t)N);
  Ok = Ok && ExpectU32 ("frame skip", (uint32_t)Obu.Skip, 0u);
  Expect ("av1-obu-basic", Ok);

  /* leb128：300 用两字节，1 也能用八字节的宽松写法；八字节都带续位或值超过
     32 位时报错，载荷越出缓冲时报错。 */
  {
    uint8_t Big[300];
    size_t M;

    memset (Big, 0x5a, sizeof (Big));
    M = Av1ObuEmit (Buf, VPA_OBU_FRAME, 0, 0u, 0u, 1, Big, 300u);
    Rc = VpaObuNext (Buf, M, 0u, &Obu, &Next);
    Ok = ExpectU32 ("leb128 300 rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("leb128 300 size", Obu.Size, 300u);
    Ok = Ok && ExpectU32 ("leb128 300 header", (uint32_t)Obu.HeaderBytes, 3u);
    Ok = Ok && ExpectU32 ("leb128 300 end", (uint32_t)Next, (uint32_t)M);

    Buf[0] = (uint8_t)((VPA_OBU_FRAME << 3) | 2u);
    Buf[1] = 0x81u; Buf[2] = 0x80u; Buf[3] = 0x80u; Buf[4] = 0x80u;
    Buf[5] = 0x80u; Buf[6] = 0x80u; Buf[7] = 0x80u; Buf[8] = 0x00u;
    Buf[9] = 0x77u;
    Rc = VpaObuNext (Buf, 10u, 0u, &Obu, &Next);
    Ok = Ok && ExpectU32 ("leb128 overlong rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("leb128 overlong size", Obu.Size, 1u);
    Ok = Ok && ExpectU32 ("leb128 overlong header", (uint32_t)Obu.HeaderBytes, 9u);

    for (T = 0u; T < 8u; T++) {
      Buf[1u + T] = 0x80u;
    }
    Rc = VpaObuNext (Buf, 9u, 0u, &Obu, &Next);
    Ok = Ok && ExpectU32 ("leb128 8 continuation", (uint32_t)Rc,
                          (uint32_t)VPA_ERR_LEB128);

    Buf[1] = 0x80u; Buf[2] = 0x80u; Buf[3] = 0x80u; Buf[4] = 0x80u; Buf[5] = 0x10u;
    Rc = VpaObuNext (Buf, 6u, 0u, &Obu, &Next);
    Ok = Ok && ExpectU32 ("leb128 too large", (uint32_t)Rc, (uint32_t)VPA_ERR_LEB128);

    Buf[1] = 0x40u;
    Rc = VpaObuNext (Buf, 2u, 0u, &Obu, &Next);
    Ok = Ok && ExpectU32 ("payload overrun", (uint32_t)Rc, (uint32_t)VPA_ERR_LEB128);
    Expect ("av1-obu-leb128", Ok);
  }

  /* 扩展头与无长度字段：扩展头给出 temporal_id、spatial_id；不带长度时载荷取到末尾。 */
  N = Av1ObuEmit (Buf, VPA_OBU_FRAME_HEADER, 1, 2u, 1u, 1, k_abc, 3u);
  Rc = VpaObuNext (Buf, N, 0u, &Obu, &Next);
  Ok = ExpectU32 ("extension rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("extension flag", Obu.HasExtension, 1u);
  Ok = Ok && ExpectU32 ("temporal id", Obu.TemporalId, 2u);
  Ok = Ok && ExpectU32 ("spatial id", Obu.SpatialId, 1u);
  Ok = Ok && ExpectU32 ("enhancement skip", (uint32_t)(Obu.Skip != 0), 1u);
  Ok = Ok && ExpectU32 ("extension header bytes", (uint32_t)Obu.HeaderBytes, 3u);
  N = Av1ObuEmit (Buf, VPA_OBU_FRAME, 0, 0u, 0u, 0, k_de, 2u);
  Rc = VpaObuNext (Buf, N, 0u, &Obu, &Next);
  Ok = Ok && ExpectU32 ("no size rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("no size field", Obu.HasSizeField, 0u);
  Ok = Ok && ExpectU32 ("no size payload", Obu.Size, 2u);
  Ok = Ok && ExpectU32 ("no size end", (uint32_t)Next, (uint32_t)N);
  Expect ("av1-obu-extension-nosize", Ok);

  /* 禁止位与保留位：禁止位为 1 报错；头里的保留位与扩展头的保留三位按规范忽略。 */
  Buf[0] = (uint8_t)(0x80u | (VPA_OBU_FRAME << 3) | 2u);
  Buf[1] = 0u;
  Rc = VpaObuNext (Buf, 2u, 0u, &Obu, &Next);
  Ok = ExpectU32 ("forbidden bit", (uint32_t)Rc, (uint32_t)VPA_ERR_OBU);
  Ok = Ok && ExpectAv1Str ("forbidden bit field", Obu.Err.Field, "obu.obu_forbidden_bit");
  Ok = Ok && ExpectU32 ("forbidden bit value", Obu.Err.Value, 1u);
  Buf[0] = (uint8_t)((VPA_OBU_FRAME << 3) | 2u | 1u);
  Rc = VpaObuNext (Buf, 2u, 0u, &Obu, &Next);
  Ok = Ok && ExpectU32 ("reserved bit rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("reserved bit kept", Obu.Reserved, 1u);
  Buf[0] = (uint8_t)((VPA_OBU_FRAME << 3) | 4u | 2u);
  Buf[1] = 0x07u;  /* 扩展头保留三位非零，temporal_id 与 spatial_id 都是 0 */
  Buf[2] = 0u;
  Rc = VpaObuNext (Buf, 3u, 0u, &Obu, &Next);
  Ok = Ok && ExpectU32 ("extension reserved rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("extension reserved kept", (uint32_t)(Obu.Reserved != 0u), 1u);
  Ok = Ok && ExpectU32 ("extension reserved skip", (uint32_t)Obu.Skip, 0u);
  Expect ("av1-obu-reserved-bits", Ok);

  /* 规范里保留、未指定一类的取值逐个输入：obu_type 0 与 9～14 跳过，
     15 填充跳过，2 时间分隔符跳过，1、3～8 不跳过；禁止位不在这里重复。 */
  Ok = 1;
  for (T = 0u; T <= 15u; T++) {
    N = Av1ObuEmit (Buf, T, 0, 0u, 0u, 1, k_abc, 3u);
    Rc = VpaObuNext (Buf, N, 0u, &Obu, &Next);
    {
      int WantSkip = ((T == 0u) || ((T >= 9u) && (T <= 14u)) ||
                      (T == 15u) || (T == 2u)) ? 1 : 0;

      if ((Rc != VPA_OK) || (Obu.Type != T) || ((Obu.Skip != 0) != (WantSkip != 0))) {
        Why ("obu_type %u: rc %d type %u skip %d", T, Rc, (unsigned)Obu.Type, Obu.Skip);
        Ok = 0;
      }
    }
  }
  Expect ("av1-obu-all-types", Ok);

  /* temporal_id 0～7 与 spatial_id 0～3 每种组合各输入一遍：任一非 0 即增强层，跳过。 */
  Ok = 1;
  for (T = 0u; T < 8u; T++) {
    for (S = 0u; S < 4u; S++) {
      int WantSkip = ((T != 0u) || (S != 0u)) ? 1 : 0;

      N = Av1ObuEmit (Buf, VPA_OBU_FRAME, 1, T, S, 1, k_abc, 3u);
      Rc = VpaObuNext (Buf, N, 0u, &Obu, &Next);
      if ((Rc != VPA_OK) || (Obu.TemporalId != T) || (Obu.SpatialId != S) ||
          ((Obu.Skip != 0) != (WantSkip != 0))) {
        Why ("layer tid %u sid %u: rc %d skip %d", T, S, Rc, Obu.Skip);
        Ok = 0;
      }
    }
  }
  Expect ("av1-obu-all-layers", Ok);
}

/* OBU 的 MD5 组帧：以时间分隔符为界收帧，逐帧把有效 OBU 的载荷相接算 MD5。
   摘要用 RFC 1321 的已知串核，并证明换 leb128 写法、加扩展头、插入填充 OBU 都不改变摘要。 */
static void
TestAv1ObuFrameMd5 (void)
{
  uint8_t Buf[256];
  VPA_OBU_FRAME_INFO Frames[8];
  uint32_t Count = 0u;
  size_t N = 0u;
  size_t N2;
  int Ok = 1;
  int Rc;

  g_why[0] = '\0';
  N += Av1ObuEmit (Buf + N, VPA_OBU_TEMPORAL_DELIMITER, 0, 0u, 0u, 1, NULL, 0u);
  N += Av1ObuEmit (Buf + N, VPA_OBU_SEQUENCE_HEADER, 0, 0u, 0u, 1,
                   (const uint8_t *)"abc", 3u);
  N += Av1ObuEmit (Buf + N, VPA_OBU_TEMPORAL_DELIMITER, 0, 0u, 0u, 1, NULL, 0u);
  N += Av1ObuEmit (Buf + N, VPA_OBU_FRAME, 0, 0u, 0u, 1,
                   (const uint8_t *)"message digest", 14u);
  Rc = VpaObuSplitFrames (Buf, N, Frames, 8u, &Count);
  Ok = Ok && ExpectU32 ("split rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("split count", Count, 2u);
  Ok = Ok && ExpectU32 ("frame0 offset", (uint32_t)Frames[0].Offset, 0u);
  Ok = Ok && ExpectU32 ("frame0 obu count", Frames[0].ObuCount, 1u);
  Ok = Ok && ExpectAv1Str ("frame0 md5", Frames[0].Hex, "900150983cd24fb0d6963f7d28e17f72");
  Ok = Ok && ExpectU32 ("frame1 obu count", Frames[1].ObuCount, 1u);
  Ok = Ok && ExpectAv1Str ("frame1 md5", Frames[1].Hex, "f96b697d7cb7938d525a2f31aaf161d0");
  Ok = Ok && ExpectU32 ("frame1 offset", (uint32_t)Frames[1].Offset, 7u);
  Ok = Ok && ExpectU32 ("frame1 bytes", (uint32_t)Frames[1].Bytes, 18u);
  Expect ("av1-obu-frame-md5", Ok);

  /* 容量不足时报 VPA_ERR_CAPACITY：这一段两帧，出参数组只给一项。 */
  Rc = VpaObuSplitFrames (Buf, N, Frames, 1u, &Count);
  Ok = ExpectU32 ("frame capacity", (uint32_t)Rc, (uint32_t)VPA_ERR_CAPACITY);
  Expect ("av1-obu-frame-capacity", Ok);

  /* 同一帧数据换表示：长度字段用八字节宽松写法、序列头带扩展头、帧里插一个填充 OBU
     与一个保留类型 OBU。摘要仍应等于 abc 的 MD5。 */
  N2 = 0u;
  N2 += Av1ObuEmit (Buf + N2, VPA_OBU_TEMPORAL_DELIMITER, 0, 0u, 0u, 1, NULL, 0u);
  Buf[N2++] = (uint8_t)((VPA_OBU_SEQUENCE_HEADER << 3) | 2u);
  Buf[N2++] = 0x83u; Buf[N2++] = 0x80u; Buf[N2++] = 0x80u; Buf[N2++] = 0x80u;
  Buf[N2++] = 0x80u; Buf[N2++] = 0x80u; Buf[N2++] = 0x80u; Buf[N2++] = 0x00u;
  Buf[N2++] = 'a'; Buf[N2++] = 'b'; Buf[N2++] = 'c';
  N2 += Av1ObuEmit (Buf + N2, VPA_OBU_PADDING, 0, 0u, 0u, 1,
                    (const uint8_t *)"zz", 2u);
  N2 += Av1ObuEmit (Buf + N2, 11u, 0, 0u, 0u, 1, (const uint8_t *)"qq", 2u);
  Rc = VpaObuSplitFrames (Buf, N2, Frames, 8u, &Count);
  Ok = ExpectU32 ("alternative rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("alternative count", Count, 1u);
  Ok = Ok && ExpectU32 ("alternative obu count", Frames[0].ObuCount, 1u);
  Ok = Ok && ExpectAv1Str ("alternative md5", Frames[0].Hex,
                           "900150983cd24fb0d6963f7d28e17f72");
  Ok = Ok && ExpectU32 ("alternative bytes", (uint32_t)Frames[0].Bytes, (uint32_t)N2);
  Expect ("av1-obu-frame-md5-stable", Ok);

  /* 空缓冲没有时间单元，帧数为 0。 */
  Rc = VpaObuSplitFrames (Buf, 0u, Frames, 8u, &Count);
  Ok = ExpectU32 ("empty split rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("empty split count", Count, 0u);
  Expect ("av1-obu-frame-empty", Ok);
}

/* ---- AV1 参考状态、表面分配与 DXVA 结构（vdecprobe_av1.h） ------------------------------------ */

/* 手拼的关键帧加两个帧间帧：逐帧核表面分配、槽轮换与两种 DXVA 结构的字段；再核
   show_existing_frame 的不提交、关键帧刷新全部槽与 display_frame_id 的符合性。 */
static void
TestAv1RefState (void)
{
  uint8_t Buf[2048];
  uint8_t TgBuf[1024];
  VPA_SEQ_HEADER Seq;
  VPA_REF_STATE Refs;
  VPA_FRAME_HEADER Fh;
  AV1_FRAME_SPEC S;
  AV1_TAIL T;
  VPA_TILE_GROUP Tg;
  VPA_DXVA Dx;
  size_t N;
  size_t TgN;
  int Ok = 1;
  int Rc;
  uint32_t I;

  g_why[0] = '\0';

  Av1SeqBase (&Seq);
  VpaRefStateInit (&Refs);

  /* 关键帧：2×2 tile、完整的后半与胶片颗粒。表面 0，八个槽都刷新到 0。 */
  {
    static const size_t k_sizes[4] = { 3u, 4u, 5u, 6u };

    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.OrderHint = 5u;
    S.IsFilterSwitchable = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("refs key head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 1u;
    T.TileRowsLog2 = 1u;
    T.ContextUpdateTileId = 0u;
    T.TileSizeBytesMinus1 = 1u;
    T.BaseQIdx = 100u;
    T.DeltaQYDc = -2;
    T.DeltaQUDc = 1;
    T.DeltaQUAc = -1;
    T.DiffUvDelta = 0u;
    T.SegEnabled = 1u;
    T.SegFeatureEnabled[0][VPA_SEG_LVL_ALT_Q] = 1u;
    T.SegFeatureData[0][VPA_SEG_LVL_ALT_Q] = -100;
    T.SegFeatureEnabled[1][VPA_SEG_LVL_ALT_LF_Y_V] = 1u;
    T.SegFeatureData[1][VPA_SEG_LVL_ALT_LF_Y_V] = 5;
    T.SegFeatureEnabled[2][VPA_SEG_LVL_REF_FRAME] = 1u;
    T.SegFeatureData[2][VPA_SEG_LVL_REF_FRAME] = 3;
    T.DeltaQPresent = 1u;
    T.DeltaQRes = 2u;
    T.DeltaLfPresent = 1u;
    T.DeltaLfRes = 1u;
    T.DeltaLfMulti = 1u;
    T.LfLevel[0] = 12u;
    T.LfLevel[1] = 8u;
    T.LfLevel[2] = 6u;
    T.LfLevel[3] = 4u;
    T.LfSharpness = 5u;
    T.LfDeltaEnabled = 1u;
    T.LfDeltaUpdate = 1u;
    T.LfUpdateRef[VPA_INTRA_FRAME] = 1u;
    T.LfRefDelta[VPA_INTRA_FRAME] = 2;
    T.LfUpdateRef[VPA_GOLDEN_FRAME] = 1u;
    T.LfRefDelta[VPA_GOLDEN_FRAME] = -3;
    T.LfUpdateMode[1] = 1u;
    T.LfModeDelta[1] = 4;
    T.CdefDampingMinus3 = 2u;
    T.CdefBits = 2u;
    for (I = 0u; I < 4u; I++) {
      T.CdefYPri[I] = 3u + I;
      T.CdefYSec[I] = I & 3u;
      T.CdefUvPri[I] = 2u + I;
      T.CdefUvSec[I] = (I + 1u) & 3u;
    }
    T.LrType[0] = 2u;
    T.LrType[1] = 1u;
    T.LrType[2] = 3u;
    T.LrUnitShift = 1u;
    T.LrUnitExtraShift = 0u;
    T.LrUvShift = 1u;
    T.TxModeSelect = 1u;
    T.ReducedTxSet = 1u;
    T.ApplyGrain = 1u;
    T.GrainSeed = 0x1234u;
    T.NumYPoints = 2u;
    T.PointYValue[0] = 0u;
    T.PointYScaling[0] = 16u;
    T.PointYValue[1] = 255u;
    T.PointYScaling[1] = 235u;
    T.NumCbPoints = 1u;
    T.PointCbValue[0] = 0u;
    T.PointCbScaling[0] = 32u;
    T.NumCrPoints = 1u;
    T.PointCrValue[0] = 0u;
    T.PointCrScaling[0] = 48u;
    T.GrainScalingMinus8 = 1u;
    T.ArCoeffLag = 2u;
    for (I = 0u; I < 12u; I++) {
      T.ArCoeffsYPlus128[I] = 128u + I - 6u;
    }
    for (I = 0u; I < 13u; I++) {
      T.ArCoeffsCbPlus128[I] = 128u + I - 6u;
      T.ArCoeffsCrPlus128[I] = 128u + 5u - I;
    }
    T.ArCoeffShiftMinus6 = 1u;
    T.GrainScaleShift = 2u;
    T.CbMult = 100u;
    T.CbLumaMult = 120u;
    T.CbOffset = 300u;
    T.CrMult = 101u;
    T.CrLumaMult = 121u;
    T.CrOffset = 200u;
    T.OverlapFlag = 1u;
    T.ClipToRestrictedRange = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("refs key rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    TgN = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 0u, 0u, 3u, k_sizes);
    Rc = VpaTileGroupParse (TgBuf, TgN, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("refs key tg rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Rc = VpaFrameBuild (&Seq, &Fh, &Tg, 0u, &Refs, &Dx);
    Ok = Ok && ExpectU32 ("refs key build rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("refs key submit", Dx.Submit, 1u);
    Ok = Ok && ExpectU32 ("refs key surface", Dx.Surface, 0u);
    Ok = Ok && ExpectU32 ("refs key tiles", Dx.TileCount, 4u);
    Ok = Ok && ExpectU32 ("refs key pic width", Dx.Pic.width, 352u);
    Ok = Ok && ExpectU32 ("refs key pic height", Dx.Pic.height, 288u);
    Ok = Ok && ExpectU32 ("refs key pic max width", Dx.Pic.max_width, 352u);
    Ok = Ok && ExpectU32 ("refs key pic max height", Dx.Pic.max_height, 288u);
    Ok = Ok && ExpectU32 ("refs key pic curr", Dx.Pic.CurrPicTextureIndex, 0u);
    Ok = Ok && ExpectU32 ("refs key pic superres", Dx.Pic.superres_denom, 8u);
    Ok = Ok && ExpectU32 ("refs key pic bitdepth", Dx.Pic.bitdepth, 8u);
    Ok = Ok && ExpectU32 ("refs key pic profile", Dx.Pic.seq_profile, 0u);
    Ok = Ok && ExpectU32 ("refs key tile cols", Dx.Pic.tiles.cols, 2u);
    Ok = Ok && ExpectU32 ("refs key tile rows", Dx.Pic.tiles.rows, 2u);
    Ok = Ok && ExpectU32 ("refs key tile ctx", Dx.Pic.tiles.context_update_id, 0u);
    Ok = Ok && ExpectU32 ("refs key tile width 0", Dx.Pic.tiles.widths[0], 3u);
    Ok = Ok && ExpectU32 ("refs key tile width 1", Dx.Pic.tiles.widths[1], 3u);
    Ok = Ok && ExpectU32 ("refs key tile height 0", Dx.Pic.tiles.heights[0], 3u);
    Ok = Ok && ExpectU32 ("refs key tile height 1", Dx.Pic.tiles.heights[1], 2u);
    Ok = Ok && ExpectU32 ("refs key coding cdef", Dx.Pic.coding.cdef, 1u);
    Ok = Ok && ExpectU32 ("refs key coding restoration", Dx.Pic.coding.restoration, 1u);
    Ok = Ok && ExpectU32 ("refs key coding grain", Dx.Pic.coding.film_grain, 1u);
    Ok = Ok && ExpectU32 ("refs key coding intrabc", Dx.Pic.coding.intrabc, 0u);
    Ok = Ok && ExpectU32 ("refs key coding tx", Dx.Pic.coding.tx_mode, 2u);
    Ok = Ok && ExpectU32 ("refs key coding ref update", Dx.Pic.coding.reference_frame_update, 1u);
    Ok = Ok && ExpectU32 ("refs key format type", Dx.Pic.format.frame_type, 0u);
    Ok = Ok && ExpectU32 ("refs key format show", Dx.Pic.format.show_frame, 1u);
    Ok = Ok && ExpectU32 ("refs key format showable", Dx.Pic.format.showable_frame, 0u);
    Ok = Ok && ExpectU32 ("refs key format sub x", Dx.Pic.format.subsampling_x, 1u);
    Ok = Ok && ExpectU32 ("refs key format sub y", Dx.Pic.format.subsampling_y, 1u);
    Ok = Ok && ExpectU32 ("refs key primary", Dx.Pic.primary_ref_frame, 7u);
    Ok = Ok && ExpectU32 ("refs key order hint", Dx.Pic.order_hint, 5u);
    Ok = Ok && ExpectU32 ("refs key order hint bits", Dx.Pic.order_hint_bits, 7u);
    Ok = Ok && ExpectU32 ("refs key ref0 index", Dx.Pic.frame_refs[0].Index, 0xFFu);
    Ok = Ok && ExpectU32 ("refs key map 0", Dx.Pic.RefFrameMapTextureIndex[0], 0xFFu);
    Ok = Ok && ExpectU32 ("refs key lf level 0", Dx.Pic.loop_filter.filter_level[0], 12u);
    Ok = Ok && ExpectU32 ("refs key lf level 1", Dx.Pic.loop_filter.filter_level[1], 8u);
    Ok = Ok && ExpectU32 ("refs key lf level u", Dx.Pic.loop_filter.filter_level_u, 6u);
    Ok = Ok && ExpectU32 ("refs key lf level v", Dx.Pic.loop_filter.filter_level_v, 4u);
    Ok = Ok && ExpectU32 ("refs key lf sharpness", Dx.Pic.loop_filter.sharpness_level, 5u);
    Ok = Ok && ExpectU32 ("refs key lf delta enabled",
                          Dx.Pic.loop_filter.mode_ref_delta_enabled, 1u);
    Ok = Ok && ExpectU32 ("refs key lf delta update",
                          Dx.Pic.loop_filter.mode_ref_delta_update, 1u);
    Ok = Ok && ExpectI32 ("refs key lf intra", Dx.Pic.loop_filter.ref_deltas[VPA_INTRA_FRAME], 2);
    Ok = Ok && ExpectI32 ("refs key lf golden", Dx.Pic.loop_filter.ref_deltas[VPA_GOLDEN_FRAME], -3);
    Ok = Ok && ExpectI32 ("refs key lf mode 1", Dx.Pic.loop_filter.mode_deltas[1], 4);
    Ok = Ok && ExpectU32 ("refs key lf delta lf present",
                          Dx.Pic.loop_filter.delta_lf_present, 1u);
    Ok = Ok && ExpectU32 ("refs key lf delta lf multi",
                          Dx.Pic.loop_filter.delta_lf_multi, 1u);
    Ok = Ok && ExpectU32 ("refs key lf delta lf res", Dx.Pic.loop_filter.delta_lf_res, 1u);
    Ok = Ok && ExpectU32 ("refs key lr type 0", Dx.Pic.loop_filter.frame_restoration_type[0], 1u);
    Ok = Ok && ExpectU32 ("refs key lr type 1", Dx.Pic.loop_filter.frame_restoration_type[1], 3u);
    Ok = Ok && ExpectU32 ("refs key lr type 2", Dx.Pic.loop_filter.frame_restoration_type[2], 2u);
    Ok = Ok && ExpectU32 ("refs key lr log2 0",
                          Dx.Pic.loop_filter.log2_restoration_unit_size[0], 7u);
    Ok = Ok && ExpectU32 ("refs key lr log2 1",
                          Dx.Pic.loop_filter.log2_restoration_unit_size[1], 6u);
    Ok = Ok && ExpectU32 ("refs key q base", Dx.Pic.quantization.base_qindex, 100u);
    Ok = Ok && ExpectI32 ("refs key q y dc", Dx.Pic.quantization.y_dc_delta_q, -2);
    Ok = Ok && ExpectI32 ("refs key q u dc", Dx.Pic.quantization.u_dc_delta_q, 1);
    Ok = Ok && ExpectI32 ("refs key q u ac", Dx.Pic.quantization.u_ac_delta_q, -1);
    Ok = Ok && ExpectU32 ("refs key q delta present", Dx.Pic.quantization.delta_q_present, 1u);
    Ok = Ok && ExpectU32 ("refs key q delta res", Dx.Pic.quantization.delta_q_res, 2u);
    Ok = Ok && ExpectU32 ("refs key q qm y", Dx.Pic.quantization.qm_y, 0xFFu);
    Ok = Ok && ExpectU32 ("refs key q qm u", Dx.Pic.quantization.qm_u, 0xFFu);
    Ok = Ok && ExpectU32 ("refs key q qm v", Dx.Pic.quantization.qm_v, 0xFFu);
    Ok = Ok && ExpectU32 ("refs key cdef damping", Dx.Pic.cdef.damping, 2u);
    Ok = Ok && ExpectU32 ("refs key cdef bits", Dx.Pic.cdef.bits, 2u);
    Ok = Ok && ExpectU32 ("refs key cdef y pri 3", Dx.Pic.cdef.y_strengths[3].primary, 6u);
    Ok = Ok && ExpectU32 ("refs key cdef y sec 3", Dx.Pic.cdef.y_strengths[3].secondary, 3u);
    Ok = Ok && ExpectU32 ("refs key cdef uv sec 2", Dx.Pic.cdef.uv_strengths[2].secondary, 3u);
    Ok = Ok && ExpectU32 ("refs key interp", Dx.Pic.interp_filter, 0u);
    Ok = Ok && ExpectU32 ("refs key seg enabled", Dx.Pic.segmentation.enabled, 1u);
    Ok = Ok && ExpectU32 ("refs key seg update map", Dx.Pic.segmentation.update_map, 1u);
    Ok = Ok && ExpectU32 ("refs key seg update data", Dx.Pic.segmentation.update_data, 1u);
    Ok = Ok && ExpectU32 ("refs key seg mask 0", Dx.Pic.segmentation.feature_mask[0].mask, 0x01u);
    Ok = Ok && ExpectU32 ("refs key seg mask 2", Dx.Pic.segmentation.feature_mask[2].mask, 0x20u);
    Ok = Ok && ExpectI32 ("refs key seg q", Dx.Pic.segmentation.feature_data[0][VPA_SEG_LVL_ALT_Q],
                          -100);
    Ok = Ok && ExpectI32 ("refs key seg lf",
                          Dx.Pic.segmentation.feature_data[1][VPA_SEG_LVL_ALT_LF_Y_V], 5);
    Ok = Ok && ExpectU32 ("refs key grain apply", Dx.Pic.film_grain.apply_grain, 1u);
    Ok = Ok && ExpectU32 ("refs key grain seed", Dx.Pic.film_grain.grain_seed, 0x1234u);
    Ok = Ok && ExpectU32 ("refs key grain y points", Dx.Pic.film_grain.num_y_points, 2u);
    Ok = Ok && ExpectU32 ("refs key grain y value 1", Dx.Pic.film_grain.scaling_points_y[1][0],
                          255u);
    Ok = Ok && ExpectU32 ("refs key grain y scaling 1", Dx.Pic.film_grain.scaling_points_y[1][1],
                          235u);
    Ok = Ok && ExpectU32 ("refs key grain cb points", Dx.Pic.film_grain.num_cb_points, 1u);
    Ok = Ok && ExpectU32 ("refs key grain cr scaling", Dx.Pic.film_grain.scaling_points_cr[0][1],
                          48u);
    /* AR 系数填加 128 之后的原值：系数 -6 填 122、+5 填 133（寄存器库读时再减 128）。 */
    Ok = Ok && ExpectU32 ("refs key grain ar y 0", Dx.Pic.film_grain.ar_coeffs_y[0], 122u);
    Ok = Ok && ExpectU32 ("refs key grain ar y 11", Dx.Pic.film_grain.ar_coeffs_y[11], 133u);
    Ok = Ok && ExpectU32 ("refs key grain ar cb 0", Dx.Pic.film_grain.ar_coeffs_cb[0], 122u);
    Ok = Ok && ExpectU32 ("refs key grain ar cr 0", Dx.Pic.film_grain.ar_coeffs_cr[0], 133u);
    Ok = Ok && ExpectI32 ("refs key grain cb offset", Dx.Pic.film_grain.cb_offset, 300);
    Ok = Ok && ExpectI32 ("refs key grain cr offset", Dx.Pic.film_grain.cr_offset, 200);
    Ok = Ok && ExpectU32 ("refs key grain matrix", Dx.Pic.film_grain.matrix_coeff_is_identity, 0u);
    Ok = Ok && ExpectU32 ("refs key feedback", Dx.Pic.StatusReportFeedbackNumber, 1u);
    Ok = Ok && ExpectU32 ("refs key tile0 offset", Dx.Tile[0].DataOffset, 3u);
    Ok = Ok && ExpectU32 ("refs key tile1 offset", Dx.Tile[1].DataOffset, 8u);
    Ok = Ok && ExpectU32 ("refs key tile2 offset", Dx.Tile[2].DataOffset, 14u);
    Ok = Ok && ExpectU32 ("refs key tile3 offset", Dx.Tile[3].DataOffset, 19u);
    Ok = Ok && ExpectU32 ("refs key tile3 bytes", Dx.Tile[3].DataSize, 6u);
    Ok = Ok && ExpectU32 ("refs key tile2 row", Dx.Tile[2].row, 1u);
    Ok = Ok && ExpectU32 ("refs key tile1 col", Dx.Tile[1].column, 1u);
    Ok = Ok && ExpectU32 ("refs key tile anchor", Dx.Tile[0].anchor_frame, 255u);
    Ok = Ok && ExpectU32 ("refs key slot 0 surface", Refs.SlotSurface[0], 0u);
    Ok = Ok && ExpectU32 ("refs key slot 7 surface", Refs.SlotSurface[7], 0u);
    Ok = Ok && ExpectU32 ("refs key slot 0 valid", Refs.RefValid[0], 1u);
    Ok = Ok && ExpectU32 ("refs key slot 0 type", Refs.RefFrameType[0], VPA_FRAME_TYPE_KEY);
    Ok = Ok && ExpectU32 ("refs key slot 0 width", Refs.RefUpscaledWidth[0], 352u);
    Ok = Ok && ExpectU32 ("refs key slot 0 height", Refs.RefFrameHeight[0], 288u);
    Ok = Ok && ExpectU32 ("refs key slot 0 mi cols", Refs.RefMiCols[0], 88u);
    Ok = Ok && ExpectU32 ("refs key slot 0 mi rows", Refs.RefMiRows[0], 72u);
    Ok = Ok && ExpectU32 ("refs key slot 0 hint", Refs.RefOrderHint[0], 5u);
    Ok = Ok && ExpectU32 ("refs key slot 0 depth", Refs.RefBitDepth[0], 8u);
    Ok = Ok && ExpectU32 ("refs key slot 0 lf", Refs.SavedLoopFilter[0].Level[0], 12u);
    Ok = Ok && ExpectI32 ("refs key slot 0 seg",
                          Refs.SavedSegmentation[0].FeatureData[0][VPA_SEG_LVL_ALT_Q], -100);
    Ok = Ok && ExpectI32 ("refs key slot 0 gm", Refs.SavedGmParams[0][0][2], 1 << 16);
    Ok = Ok && ExpectU32 ("refs key slot 0 grain", Refs.SavedFilmGrain[0].ApplyGrain, 1u);
    Ok = Ok && ExpectU32 ("refs key frame number", Refs.FrameNumber, 1u);
    Expect ("av1-refs-key", Ok);
  }

  /* 帧间帧一：7 个参考都指槽 0，全局运动都是恒等。表面 1，槽 0 换成 1。 */
  {
    static const size_t k_sizes[1] = { 7u };

    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 8u;
    S.PrimaryRefFrame = 0u;
    S.RefreshFrameFlags = 0x01u;
    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      S.RefFrameIdx[I] = 0u;
    }
    S.AllowHighPrecisionMv = 1u;
    S.IsFilterSwitchable = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("refs inter1 head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.BaseQIdx = 100u;
    T.LfLevel[0] = 0u;
    T.LfLevel[1] = 0u;
    T.CdefDampingMinus3 = 0u;
    T.CdefBits = 0u;
    T.CdefYPri[0] = 1u;
    T.CdefUvPri[0] = 2u;
    T.ReducedTxSet = 0u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("refs inter1 rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    TgN = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 0u, 0u, 0u, k_sizes);
    Rc = VpaTileGroupParse (TgBuf, TgN, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("refs inter1 tg rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Rc = VpaFrameBuild (&Seq, &Fh, &Tg, 0u, &Refs, &Dx);
    Ok = Ok && ExpectU32 ("refs inter1 build rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("refs inter1 surface", Dx.Surface, 1u);
    Ok = Ok && ExpectU32 ("refs inter1 tiles", Dx.TileCount, 1u);
    Ok = Ok && ExpectU32 ("refs inter1 tile width", Dx.Pic.tiles.widths[0], 6u);
    Ok = Ok && ExpectU32 ("refs inter1 tile height", Dx.Pic.tiles.heights[0], 5u);
    Ok = Ok && ExpectU32 ("refs inter1 ref0 index", Dx.Pic.frame_refs[0].Index, 0u);
    Ok = Ok && ExpectU32 ("refs inter1 ref0 width", Dx.Pic.frame_refs[0].width, 352u);
    Ok = Ok && ExpectU32 ("refs inter1 ref0 height", Dx.Pic.frame_refs[0].height, 288u);
    Ok = Ok && ExpectU32 ("refs inter1 ref0 invalid", Dx.Pic.frame_refs[0].wminvalid, 1u);
    Ok = Ok && ExpectU32 ("refs inter1 ref0 wmtype", Dx.Pic.frame_refs[0].wmtype, 0u);
    Ok = Ok && ExpectU32 ("refs inter1 map 0", Dx.Pic.RefFrameMapTextureIndex[0], 0u);
    Ok = Ok && ExpectU32 ("refs inter1 map 7", Dx.Pic.RefFrameMapTextureIndex[7], 0u);
    Ok = Ok && ExpectU32 ("refs inter1 primary", Dx.Pic.primary_ref_frame, 0u);
    Ok = Ok && ExpectU32 ("refs inter1 order hint", Dx.Pic.order_hint, 8u);
    Ok = Ok && ExpectU32 ("refs inter1 ref update",
                          Dx.Pic.coding.reference_frame_update, 1u);
    Ok = Ok && ExpectU32 ("refs inter1 ref select", Dx.Pic.coding.reference_mode, 0u);
    Ok = Ok && ExpectU32 ("refs inter1 skip", Dx.Pic.coding.skip_mode, 0u);
    Ok = Ok && ExpectU32 ("refs inter1 tx", Dx.Pic.coding.tx_mode, 1u);
    Ok = Ok && ExpectU32 ("refs inter1 hp mv", Dx.Pic.coding.high_precision_mv, 1u);
    Ok = Ok && ExpectU32 ("refs inter1 lr log2", Dx.Pic.loop_filter.log2_restoration_unit_size[0],
                          8u);
    Ok = Ok && ExpectU32 ("refs inter1 cdef damping", Dx.Pic.cdef.damping, 0u);
    Ok = Ok && ExpectU32 ("refs inter1 grain", Dx.Pic.film_grain.apply_grain, 0u);
    Ok = Ok && ExpectU32 ("refs inter1 feedback", Dx.Pic.StatusReportFeedbackNumber, 2u);
    Ok = Ok && ExpectU32 ("refs inter1 slot 0 surface", Refs.SlotSurface[0], 1u);
    Ok = Ok && ExpectU32 ("refs inter1 slot 1 surface", Refs.SlotSurface[1], 0u);
    Ok = Ok && ExpectU32 ("refs inter1 slot 0 type", Refs.RefFrameType[0], VPA_FRAME_TYPE_INTER);
    Ok = Ok && ExpectU32 ("refs inter1 slot 0 hint", Refs.RefOrderHint[0], 8u);
    Ok = Ok && ExpectU32 ("refs inter1 slot 0 saved hint",
                          Refs.SavedOrderHints[0][0], 5u);
    Ok = Ok && ExpectU32 ("refs inter1 frame number", Refs.FrameNumber, 2u);
    Expect ("av1-refs-inter1", Ok);
  }

  /* 帧间帧二：LAST 与 GOLDEN 指不同的槽，三种全局运动，skip mode 允许。表面 2。 */
  {
    static const size_t k_sizes[1] = { 7u };

    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 12u;
    S.PrimaryRefFrame = 0u;
    S.RefreshFrameFlags = 0x02u;
    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      S.RefFrameIdx[I] = 0u;
    }
    S.RefFrameIdx[1] = 1u;
    S.AllowHighPrecisionMv = 1u;
    S.IsFilterSwitchable = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("refs inter2 head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.IsMotionModeSwitchable = 1u;
    T.UseRefFrameMvs = 1u;
    T.BaseQIdx = 100u;
    T.ReferenceSelect = 1u;
    T.SkipModePresent = 1u;
    T.AllowWarpedMotion = 1u;
    T.ReducedTxSet = 1u;
    T.GmIsGlobal[0] = 1u;
    T.GmIsTranslation[0] = 1u;
    T.GmParam[0][0] = 0;
    T.GmParam[0][1] = 1 << 13;
    T.GmIsGlobal[1] = 1u;
    T.GmIsRotZoom[1] = 1u;
    T.GmParam[1][2] = 1 << 16;
    T.GmParam[1][3] = 1 << 10;
    T.GmIsGlobal[2] = 1u;
    T.GmParam[2][2] = 1 << 16;
    T.GmParam[2][3] = 0;
    T.GmParam[2][4] = 0;
    T.GmParam[2][5] = 1 << 16;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("refs inter2 rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("refs inter2 skip allowed", Fh.SkipModeAllowed, 1u);
    TgN = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 0u, 0u, 0u, k_sizes);
    Rc = VpaTileGroupParse (TgBuf, TgN, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("refs inter2 tg rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Rc = VpaFrameBuild (&Seq, &Fh, &Tg, 0u, &Refs, &Dx);
    Ok = Ok && ExpectU32 ("refs inter2 build rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("refs inter2 surface", Dx.Surface, 2u);
    Ok = Ok && ExpectU32 ("refs inter2 ref0 index", Dx.Pic.frame_refs[0].Index, 0u);
    Ok = Ok && ExpectU32 ("refs inter2 ref1 index", Dx.Pic.frame_refs[1].Index, 1u);
    Ok = Ok && ExpectU32 ("refs inter2 ref1 width", Dx.Pic.frame_refs[1].width, 352u);
    Ok = Ok && ExpectU32 ("refs inter2 ref0 invalid", Dx.Pic.frame_refs[0].wminvalid, 0u);
    Ok = Ok && ExpectU32 ("refs inter2 ref0 wmtype", Dx.Pic.frame_refs[0].wmtype, 1u);
    Ok = Ok && ExpectI32 ("refs inter2 ref0 wmmat 1", Dx.Pic.frame_refs[0].wmmat[1], 1 << 13);
    Ok = Ok && ExpectU32 ("refs inter2 ref1 wmtype", Dx.Pic.frame_refs[1].wmtype, 2u);
    Ok = Ok && ExpectI32 ("refs inter2 ref1 wmmat 2", Dx.Pic.frame_refs[1].wmmat[2], 1 << 16);
    Ok = Ok && ExpectI32 ("refs inter2 ref1 wmmat 4", Dx.Pic.frame_refs[1].wmmat[4], -(1 << 10));
    Ok = Ok && ExpectU32 ("refs inter2 ref2 wmtype", Dx.Pic.frame_refs[2].wmtype, 3u);
    Ok = Ok && ExpectU32 ("refs inter2 ref3 invalid", Dx.Pic.frame_refs[3].wminvalid, 1u);
    Ok = Ok && ExpectU32 ("refs inter2 map 0", Dx.Pic.RefFrameMapTextureIndex[0], 1u);
    Ok = Ok && ExpectU32 ("refs inter2 map 1", Dx.Pic.RefFrameMapTextureIndex[1], 0u);
    Ok = Ok && ExpectU32 ("refs inter2 ref select", Dx.Pic.coding.reference_mode, 1u);
    Ok = Ok && ExpectU32 ("refs inter2 skip", Dx.Pic.coding.skip_mode, 1u);
    Ok = Ok && ExpectU32 ("refs inter2 motion mode", Dx.Pic.coding.switchable_motion_mode, 1u);
    Ok = Ok && ExpectU32 ("refs inter2 ref mvs", Dx.Pic.coding.use_ref_frame_mvs, 1u);
    Ok = Ok && ExpectU32 ("refs inter2 warped", Dx.Pic.coding.warped_motion, 1u);
    Ok = Ok && ExpectU32 ("refs inter2 reduced tx", Dx.Pic.coding.reduced_tx_set, 1u);
    Ok = Ok && ExpectU32 ("refs inter2 tx", Dx.Pic.coding.tx_mode, 1u);
    Ok = Ok && ExpectU32 ("refs inter2 primary", Dx.Pic.primary_ref_frame, 0u);
    Ok = Ok && ExpectU32 ("refs inter2 order hint", Dx.Pic.order_hint, 12u);
    Ok = Ok && ExpectU32 ("refs inter2 feedback", Dx.Pic.StatusReportFeedbackNumber, 3u);
    Ok = Ok && ExpectU32 ("refs inter2 slot 1 surface", Refs.SlotSurface[1], 2u);
    Ok = Ok && ExpectU32 ("refs inter2 slot 2 surface", Refs.SlotSurface[2], 0u);
    Ok = Ok && ExpectU32 ("refs inter2 slot 1 type", Refs.RefFrameType[1], VPA_FRAME_TYPE_INTER);
    Ok = Ok && ExpectU32 ("refs inter2 frame number", Refs.FrameNumber, 3u);
    Expect ("av1-refs-inter2", Ok);
  }

  /* show_existing_frame：非关键帧不刷新槽，不提交，判据是所指表面的 MD5。 */
  {
    memset (&S, 0, sizeof (S));
    S.ShowExisting = 1u;
    S.FrameToShowMapIdx = 0u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("refs existing head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Rc = VpaShowExistingParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("refs existing tail rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("refs existing end bits", (uint32_t)Fh.HeaderEndBits,
                          (uint32_t)Fh.HeaderBits);
    Rc = VpaFrameBuild (&Seq, &Fh, NULL, 0u, &Refs, &Dx);
    Ok = Ok && ExpectU32 ("refs existing build rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("refs existing submit", Dx.Submit, 0u);
    Ok = Ok && ExpectU32 ("refs existing surface", Dx.Surface, 1u);
    Ok = Ok && ExpectU32 ("refs existing slot 0 surface", Refs.SlotSurface[0], 1u);
    Ok = Ok && ExpectU32 ("refs existing slot 1 surface", Refs.SlotSurface[1], 2u);
    Ok = Ok && ExpectU32 ("refs existing frame number", Refs.FrameNumber, 3u);
    Expect ("av1-refs-existing", Ok);
  }

  /* show_existing_frame 指到关键帧：refresh_frame_flags 取全 1，八个槽都换成那个表面。 */
  {
    memset (&S, 0, sizeof (S));
    S.ShowExisting = 1u;
    S.FrameToShowMapIdx = 2u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("refs existing key head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Rc = VpaShowExistingParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("refs existing key tail rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Rc = VpaFrameBuild (&Seq, &Fh, NULL, 0u, &Refs, &Dx);
    Ok = Ok && ExpectU32 ("refs existing key build rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("refs existing key submit", Dx.Submit, 0u);
    Ok = Ok && ExpectU32 ("refs existing key surface", Dx.Surface, 0u);
    for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
      Ok = Ok && ExpectU32 ("refs existing key slot surface", Refs.SlotSurface[I], 0u);
      Ok = Ok && ExpectU32 ("refs existing key slot type", Refs.RefFrameType[I],
                            VPA_FRAME_TYPE_KEY);
    }
    Ok = Ok && ExpectU32 ("refs existing key slot hint", Refs.RefOrderHint[0], 5u);
    Ok = Ok && ExpectU32 ("refs existing key slot width", Refs.RefUpscaledWidth[0], 352u);
    Expect ("av1-refs-existing-key", Ok);
  }

  /* 所指的槽还没解过：按符合性拒绝。 */
  {
    VPA_REF_STATE Fresh;

    VpaRefStateInit (&Fresh);
    memset (&S, 0, sizeof (S));
    S.ShowExisting = 1u;
    S.FrameToShowMapIdx = 0u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Fresh, &Fh);
    Ok = ExpectU32 ("refs existing empty head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Rc = VpaFrameBuild (&Seq, &Fh, NULL, 0u, &Fresh, &Dx);
    Ok = Ok && ExpectU32 ("refs existing empty rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("refs existing empty field", Dx.Err.Field, "frame_to_show_map_idx");
    Ok = Ok && ExpectU32 ("refs existing empty value", Dx.Err.Value, 0u);
    Expect ("av1-refs-existing-empty", Ok);
  }

  /* display_frame_id：与所指槽的 RefFrameId 相同才通过。 */
  {
    static const AV1_SEQ_SPEC k_ids = { 0u, 8u, 0u, 0u, 0u, 0u, 352u, 288u, 1u };
    uint8_t SeqBuf[256];
    size_t SeqN = Av1SeqBuild (SeqBuf, sizeof (SeqBuf), &k_ids);
    VPA_REF_STATE Ids;
    VPA_FRAME_HEADER Fh2;
    AV1_WRITER W;

    (void)VpaSeqHeaderParse (SeqBuf, SeqN, &Seq);
    VpaRefStateInit (&Ids);
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.OrderHint = 3u;
    S.CurrentFrameId = 5u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Ids, &Fh2);
    Ok = ExpectU32 ("refs ids key head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh2, &Ids, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Ids, &Fh2);
    Ok = Ok && ExpectU32 ("refs ids key rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Rc = VpaFrameBuild (&Seq, &Fh2, NULL, 0u, &Ids, &Dx);
    Ok = Ok && ExpectU32 ("refs ids key build rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("refs ids key frame id", Ids.RefFrameId[0], 5u);
    memset (&S, 0, sizeof (S));
    S.ShowExisting = 1u;
    S.FrameToShowMapIdx = 0u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Ids, &Fh2);
    Ok = Ok && ExpectU32 ("refs ids existing head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Av1WInitAt (&W, Buf, sizeof (Buf), Fh2.HeaderBits);
    Av1WPutBits (&W, 5u, 3u);
    Av1WPutBits (&W, 1u, 1u);
    Rc = VpaShowExistingParse (Buf, (W.BitPos + 7u) / 8u, &Seq, &Ids, &Fh2);
    Ok = Ok && ExpectU32 ("refs ids existing rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("refs ids existing id", Fh2.DisplayFrameId, 5u);
    Ok = Ok && ExpectU32 ("refs ids existing end bits", (uint32_t)Fh2.HeaderEndBits,
                          (uint32_t)(Fh2.HeaderBits + 3u));
    Av1WInitAt (&W, Buf, sizeof (Buf), Fh2.HeaderBits);
    Av1WPutBits (&W, 4u, 3u);
    Av1WPutBits (&W, 1u, 1u);
    Rc = VpaShowExistingParse (Buf, (W.BitPos + 7u) / 8u, &Seq, &Ids, &Fh2);
    Ok = Ok && ExpectU32 ("refs ids existing bad rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("refs ids existing bad field", Fh2.Err.Field, "display_frame_id");
    Ok = Ok && ExpectU32 ("refs ids existing bad value", Fh2.Err.Value, 4u);
    Expect ("av1-refs-display-frame-id", Ok);
  }
}

/* 参考尺寸不同（缩放）、超分帧与 10 位：直接填 DXVA，核 frame_refs 的宽高、
   width/superres_denom 与 bitdepth。 */
static void
TestAv1DxvaScaled (void)
{
  VPA_SEQ_HEADER Seq;
  VPA_FRAME_HEADER Fh;
  VPA_REF_STATE Refs;
  DXVA_PicParams_AV1 Pp;
  VPA_ERR Err;
  uint32_t I;
  int Ok = 1;
  int Rc;

  g_why[0] = '\0';
  memset (&Seq, 0, sizeof (Seq));
  memset (&Fh, 0, sizeof (Fh));
  memset (&Refs, 0, sizeof (Refs));
  Seq.MaxFrameWidth = 352u;
  Seq.MaxFrameHeight = 288u;
  Seq.BitDepth = 10u;
  Seq.SeqProfile = 0u;
  Seq.SubsamplingX = 1u;
  Seq.SubsamplingY = 1u;
  Seq.OrderHintBits = 7u;
  Seq.EnableCdef = 1u;
  Seq.EnableRestoration = 1u;
  Fh.FrameType = VPA_FRAME_TYPE_INTER;
  Fh.ShowFrame = 1u;
  Fh.UpscaledWidth = 352u;
  Fh.FrameWidth = 320u;
  Fh.FrameHeight = 288u;
  Fh.RenderWidth = 352u;
  Fh.RenderHeight = 288u;
  Fh.UseSuperres = 1u;
  Fh.SuperresDenom = 12u;
  Fh.RefreshFrameFlags = 1u;
  Fh.OrderHint = 5u;
  Fh.PrimaryRefFrame = 0u;
  Fh.Tile.TileCols = 1u;
  Fh.Tile.TileRows = 1u;
  Fh.Tile.SbCols = 11u;
  Fh.Tile.SbRows = 9u;
  Fh.Tile.SbShift = 3u;
  Fh.Tile.MiColStarts[0] = 0u;
  Fh.Tile.MiColStarts[1] = 88u;
  Fh.Tile.MiRowStarts[0] = 0u;
  Fh.Tile.MiRowStarts[1] = 72u;
  Fh.Quant.BaseQIdx = 100u;
  Fh.Cdef.Damping = 3u;
  for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
    Fh.RefFrameIdx[I] = I;
  }
  for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
    Refs.RefValid[I] = 1u;
    Refs.RefUpscaledWidth[I] = 640u;
    Refs.RefFrameHeight[I] = 360u;
    Refs.RefFrameType[I] = VPA_FRAME_TYPE_KEY;
    Refs.RefOrderHint[I] = I;
    Refs.SlotSurface[I] = I;
  }
  Rc = VpaFillPicParams (&Seq, &Fh, &Refs, 0u, &Pp, &Err);
  Ok = Ok && ExpectU32 ("dxva scaled rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("dxva scaled width", Pp.width, 352u);
  Ok = Ok && ExpectU32 ("dxva scaled height", Pp.height, 288u);
  Ok = Ok && ExpectU32 ("dxva scaled superres", Pp.superres_denom, 12u);
  Ok = Ok && ExpectU32 ("dxva scaled coding superres", Pp.coding.superres, 1u);
  Ok = Ok && ExpectU32 ("dxva scaled bitdepth", Pp.bitdepth, 10u);
  Ok = Ok && ExpectU32 ("dxva scaled ref width", Pp.frame_refs[0].width, 640u);
  Ok = Ok && ExpectU32 ("dxva scaled ref height", Pp.frame_refs[0].height, 360u);
  Ok = Ok && ExpectU32 ("dxva scaled ref index", Pp.frame_refs[0].Index, 0u);
  Ok = Ok && ExpectU32 ("dxva scaled ref map", Pp.RefFrameMapTextureIndex[0], 0u);
  Ok = Ok && ExpectU32 ("dxva scaled tile width", Pp.tiles.widths[0], 11u);
  Ok = Ok && ExpectU32 ("dxva scaled tile height", Pp.tiles.heights[0], 9u);
  Expect ("av1-dxva-scaled", Ok);
}

/* -av1exp 的 shear 判定（规范 7.11.3.6 的 warpValid）。参数取自 Argon test9228 第 2 个作业（板上首个
   不符的输出帧，亮度不符）探针 -scan -regs -mem 写出的全局运动表（表里六项的次序是 0、1、3、2、4、5，
   这里换回规范次序），四个 16 位参数与库写进表里的逐项相同：参考 3（仿射）-7616/-8192/0/7168，
   4|α| + 7|β| = 87808，无效；参考 4（旋转缩放）-8192/4544/-5184/-7808，两式 64576 与 51968，有效；
   参考 5（仿射）8192/8192/-7296/9088，90112，无效；参考 7（仿射）-3072/-4544/-768/2112，有效。
   单位矩阵有效；P[2] 不大于 0 时除法没有定义，按无效。Div_Lut 抽三项核对：f = 0 得 16384、
   f = 128 得 10923、f = 256 得 8192。 */
static void
TestAv1ExpShear (void)
{
  static const int32_t k_ref3[6]  = { 987136, 2219008, 57938, -8192, 0, 72686 };
  static const int32_t k_ref4[6]  = { 1084416, -3050496, 57344, 4542, -4542, 57344 };
  static const int32_t k_ref5[6]  = { -307200, -1623040, 73728, 8192, -8192, 73728 };
  static const int32_t k_ref7[6]  = { -2453504, -2021376, 62460, -4568, -732, 67714 };
  static const int32_t k_ident[6] = { 0, 0, 65536, 0, 0, 65536 };
  static const int32_t k_zero[6]  = { 0, 0, 0, 0, 0, 65536 };
  uint32_t Shift;
  int32_t  Factor;
  int      Ok = 1;

  g_why[0] = '\0';
  Ok = Ok && ExpectU32 ("shear ref3", (uint32_t)VpaGmShearValid (k_ref3), 0u);
  Ok = Ok && ExpectU32 ("shear ref4", (uint32_t)VpaGmShearValid (k_ref4), 1u);
  Ok = Ok && ExpectU32 ("shear ref5", (uint32_t)VpaGmShearValid (k_ref5), 0u);
  Ok = Ok && ExpectU32 ("shear ref7", (uint32_t)VpaGmShearValid (k_ref7), 1u);
  Ok = Ok && ExpectU32 ("shear identity", (uint32_t)VpaGmShearValid (k_ident), 1u);
  Ok = Ok && ExpectU32 ("shear p2 zero", (uint32_t)VpaGmShearValid (k_zero), 0u);
  VpaGmResolveDivisor (65536, &Shift, &Factor);
  Ok = Ok && ExpectI32 ("div 65536 factor", Factor, 16384) && ExpectU32 ("div 65536 shift", Shift, 30u);
  VpaGmResolveDivisor (98304, &Shift, &Factor);
  Ok = Ok && ExpectI32 ("div 98304 factor", Factor, 10923) && ExpectU32 ("div 98304 shift", Shift, 30u);
  VpaGmResolveDivisor (-131071, &Shift, &Factor);
  Ok = Ok && ExpectI32 ("div -131071 factor", Factor, -8192) && ExpectU32 ("div -131071 shift", Shift, 30u);
  Expect ("av1-exp-shear", Ok);
}

/* 填一个 352x288 的帧间帧：七个参考都指向有效槽、与本帧同尺寸、恒等运动。 */
static void
Av1ExpBase (DXVA_PicParams_AV1 *Pp)
{
  uint32_t I;
  uint32_t J;

  memset (Pp, 0, sizeof (*Pp));
  Pp->width = 352u;
  Pp->height = 288u;
  Pp->superres_denom = 8u;
  Pp->format.frame_type = 1u;
  Pp->quantization.base_qindex = 0u;
  Pp->quantization.qm_y = 0xFFu;
  Pp->quantization.qm_u = 0xFFu;
  Pp->quantization.qm_v = 0xFFu;
  for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
    Pp->frame_refs[I].Index = (UCHAR)I;
    Pp->frame_refs[I].width = 352u;
    Pp->frame_refs[I].height = 288u;
    Pp->frame_refs[I].wmtype = (UCHAR)VPA_GM_IDENTITY;
    for (J = 0u; J < 6u; J++) {
      Pp->frame_refs[I].wmmat[J] = ((J % 3u) == 2u) ? 65536 : 0;
    }
  }
}

/* -av1exp 的两项改写。gm-mpp：参考 0（仿射、shear 无效，test9228 的参考 3）与参考 2（平移、参考 176x144
   比本帧小）写恒等；参考 1（旋转缩放、有效、同尺寸）不动；参考 3 的槽号无效（0xFF）不看；关键帧不改。
   超分（分母 16，352 缩成 176 宽）时同尺寸的参考也算缩放（规范 is_scaled 用缩小后的 FrameWidth）。
   qm-lossless：base_qindex 0、五个 delta 都是 0 时三个级别写 255；有一个 delta 不为 0、或某个分段
   ALT_Q 加到 4 时不改；ALT_Q 为 -4（夹到 0）时照样改。Mask 为 0 时什么都不改。 */
static void
TestAv1ExpRewrite (void)
{
  static const int32_t k_ref3[6] = { 987136, 2219008, 57938, -8192, 0, 72686 };
  static const int32_t k_ref4[6] = { 1084416, -3050496, 57344, 4542, -4542, 57344 };
  static const int32_t k_tran[6] = { 64, -64, 65536, 0, 0, 65536 };
  DXVA_PicParams_AV1 Pp;
  char     Note[256];
  uint32_t J;
  int      Ok = 1;

  g_why[0] = '\0';
  Av1ExpBase (&Pp);
  Pp.frame_refs[0].wmtype = 3u;
  Pp.frame_refs[1].wmtype = (UCHAR)VPA_GM_ROTZOOM;
  Pp.frame_refs[2].wmtype = 1u;
  Pp.frame_refs[2].width = 176u;
  Pp.frame_refs[2].height = 144u;
  Pp.frame_refs[3].Index = 0xFFu;
  Pp.frame_refs[3].wmtype = 3u;
  for (J = 0u; J < 6u; J++) {
    Pp.frame_refs[0].wmmat[J] = k_ref3[J];
    Pp.frame_refs[1].wmmat[J] = k_ref4[J];
    Pp.frame_refs[2].wmmat[J] = k_tran[J];
    Pp.frame_refs[3].wmmat[J] = k_ref3[J];
  }
  Ok = Ok && ExpectU32 ("exp gm changed", VpaAv1Experiment (&Pp, VPA_AV1EXP_GM_MPP, Note, sizeof (Note)), 2u);
  Ok = Ok && ExpectAv1Str ("exp gm note", Note,
                           "gm ref 0 type 3 shear-invalid -> identity; gm ref 2 type 1 scaled -> identity");
  Ok = Ok && ExpectU32 ("exp gm ref0 type", Pp.frame_refs[0].wmtype, 0u);
  Ok = Ok && ExpectI32 ("exp gm ref0 mat0", Pp.frame_refs[0].wmmat[0], 0);
  Ok = Ok && ExpectI32 ("exp gm ref0 mat2", Pp.frame_refs[0].wmmat[2], 65536);
  Ok = Ok && ExpectI32 ("exp gm ref0 mat3", Pp.frame_refs[0].wmmat[3], 0);
  Ok = Ok && ExpectI32 ("exp gm ref0 mat5", Pp.frame_refs[0].wmmat[5], 65536);
  Ok = Ok && ExpectU32 ("exp gm ref1 type", Pp.frame_refs[1].wmtype, 2u);
  Ok = Ok && ExpectI32 ("exp gm ref1 mat0", Pp.frame_refs[1].wmmat[0], 1084416);
  Ok = Ok && ExpectU32 ("exp gm ref2 type", Pp.frame_refs[2].wmtype, 0u);
  Ok = Ok && ExpectI32 ("exp gm ref2 mat0", Pp.frame_refs[2].wmmat[0], 0);
  Ok = Ok && ExpectU32 ("exp gm ref3 type", Pp.frame_refs[3].wmtype, 3u);
  Ok = Ok && ExpectU32 ("exp gm again", VpaAv1Experiment (&Pp, VPA_AV1EXP_GM_MPP, Note, sizeof (Note)), 0u);

  Av1ExpBase (&Pp);
  Pp.format.frame_type = 0u;
  Pp.frame_refs[0].wmtype = 3u;
  for (J = 0u; J < 6u; J++) {
    Pp.frame_refs[0].wmmat[J] = k_ref3[J];
  }
  Ok = Ok && ExpectU32 ("exp gm key", VpaAv1Experiment (&Pp, VPA_AV1EXP_GM_MPP, Note, sizeof (Note)), 0u);
  Ok = Ok && ExpectU32 ("exp gm key type", Pp.frame_refs[0].wmtype, 3u);

  Av1ExpBase (&Pp);
  Pp.coding.superres = 1u;
  Pp.superres_denom = 16u;
  Pp.frame_refs[1].wmtype = (UCHAR)VPA_GM_ROTZOOM;
  for (J = 0u; J < 6u; J++) {
    Pp.frame_refs[1].wmmat[J] = k_ref4[J];
  }
  Ok = Ok && ExpectU32 ("exp gm superres", VpaAv1Experiment (&Pp, VPA_AV1EXP_GM_MPP, Note, sizeof (Note)), 1u);
  Ok = Ok && ExpectAv1Str ("exp gm superres note", Note, "gm ref 1 type 2 scaled -> identity");

  Av1ExpBase (&Pp);
  Pp.quantization.qm_y = 5u;
  Pp.quantization.qm_u = 6u;
  Pp.quantization.qm_v = 7u;
  Ok = Ok && ExpectU32 ("exp qm none", VpaAv1Experiment (&Pp, 0u, Note, sizeof (Note)), 0u);
  Ok = Ok && ExpectAv1Str ("exp qm none note", Note, "");
  Ok = Ok && ExpectU32 ("exp qm none y", Pp.quantization.qm_y, 5u);
  Ok = Ok && ExpectU32 ("exp qm lossless", VpaAv1Experiment (&Pp, VPA_AV1EXP_QM_LOSSLESS, Note, sizeof (Note)), 1u);
  Ok = Ok && ExpectAv1Str ("exp qm lossless note", Note, "qm 5/6/7 -> 255 (coded lossless)");
  Ok = Ok && ExpectU32 ("exp qm lossless y", Pp.quantization.qm_y, 0xFFu);
  Ok = Ok && ExpectU32 ("exp qm lossless u", Pp.quantization.qm_u, 0xFFu);
  Ok = Ok && ExpectU32 ("exp qm lossless v", Pp.quantization.qm_v, 0xFFu);

  Pp.quantization.qm_y = 5u;
  Pp.quantization.u_ac_delta_q = 1;
  Ok = Ok && ExpectU32 ("exp qm delta", VpaAv1Experiment (&Pp, VPA_AV1EXP_QM_LOSSLESS, Note, sizeof (Note)), 0u);
  Ok = Ok && ExpectU32 ("exp qm delta y", Pp.quantization.qm_y, 5u);

  Pp.quantization.u_ac_delta_q = 0;
  Pp.segmentation.enabled = 1u;
  Pp.segmentation.feature_mask[3].mask = (UCHAR)(1u << VPA_SEG_LVL_ALT_Q);
  Pp.segmentation.feature_data[3][VPA_SEG_LVL_ALT_Q] = 4;
  Ok = Ok && ExpectU32 ("exp qm segment", VpaAv1Experiment (&Pp, VPA_AV1EXP_QM_LOSSLESS, Note, sizeof (Note)), 0u);
  Pp.segmentation.feature_data[3][VPA_SEG_LVL_ALT_Q] = -4;
  Ok = Ok && ExpectU32 ("exp qm segment clip", VpaAv1Experiment (&Pp, VPA_AV1EXP_QM_LOSSLESS, Note, sizeof (Note)), 1u);
  Ok = Ok && ExpectAv1Str ("exp qm segment clip note", Note, "qm 5/255/255 -> 255 (coded lossless)");

  /* lf-plane0：Argon test9228 第 2 个作业的环路滤波与分段（亮度 30/44、U 0、V 32，段 0 的 ALT_LF_U 39、
     ALT_LF_V -63）：U 的基准级为 0，段 0 的 U 差值写 0、mask 不动；V 的基准级不为 0，不改。亮度两级都为 0
     （整帧不滤）或未启用分段时不改；V 的基准级也为 0 时两项都改。 */
  Av1ExpBase (&Pp);
  Pp.loop_filter.filter_level[0] = 30u;
  Pp.loop_filter.filter_level[1] = 44u;
  Pp.loop_filter.filter_level_u = 0u;
  Pp.loop_filter.filter_level_v = 32u;
  Pp.segmentation.enabled = 1u;
  Pp.segmentation.feature_mask[0].mask = (UCHAR)((1u << VPA_SEG_LVL_ALT_LF_U) | (1u << VPA_SEG_LVL_ALT_LF_V));
  Pp.segmentation.feature_data[0][VPA_SEG_LVL_ALT_LF_U] = 39;
  Pp.segmentation.feature_data[0][VPA_SEG_LVL_ALT_LF_V] = -63;
  Ok = Ok && ExpectU32 ("exp lf none", VpaAv1Experiment (&Pp, VPA_AV1EXP_GM_MPP, Note, sizeof (Note)), 0u);
  Ok = Ok && ExpectU32 ("exp lf u", VpaAv1Experiment (&Pp, VPA_AV1EXP_LF_PLANE0, Note, sizeof (Note)), 1u);
  Ok = Ok && ExpectAv1Str ("exp lf u note", Note, "lf u base 0: segment 0 delta 39 -> 0");
  Ok = Ok && ExpectI32 ("exp lf u data", Pp.segmentation.feature_data[0][VPA_SEG_LVL_ALT_LF_U], 0);
  Ok = Ok && ExpectI32 ("exp lf v data", Pp.segmentation.feature_data[0][VPA_SEG_LVL_ALT_LF_V], -63);
  Ok = Ok && ExpectU32 ("exp lf mask", Pp.segmentation.feature_mask[0].mask, 0x18u);
  Ok = Ok && ExpectU32 ("exp lf again", VpaAv1Experiment (&Pp, VPA_AV1EXP_LF_PLANE0, Note, sizeof (Note)), 0u);
  Pp.segmentation.feature_data[0][VPA_SEG_LVL_ALT_LF_U] = 39;
  Pp.loop_filter.filter_level[0] = 0u;
  Pp.loop_filter.filter_level[1] = 0u;
  Ok = Ok && ExpectU32 ("exp lf off", VpaAv1Experiment (&Pp, VPA_AV1EXP_LF_PLANE0, Note, sizeof (Note)), 0u);
  Pp.loop_filter.filter_level[1] = 44u;
  Pp.segmentation.enabled = 0u;
  Ok = Ok && ExpectU32 ("exp lf no seg", VpaAv1Experiment (&Pp, VPA_AV1EXP_LF_PLANE0, Note, sizeof (Note)), 0u);
  Pp.segmentation.enabled = 1u;
  Pp.loop_filter.filter_level_v = 0u;
  Pp.segmentation.feature_mask[5].mask = (UCHAR)(1u << VPA_SEG_LVL_ALT_LF_V);
  Pp.segmentation.feature_data[5][VPA_SEG_LVL_ALT_LF_V] = 7;
  Ok = Ok && ExpectU32 ("exp lf uv", VpaAv1Experiment (&Pp, VPA_AV1EXP_LF_PLANE0, Note, sizeof (Note)), 3u);
  Ok = Ok && ExpectAv1Str ("exp lf uv note", Note,
                           "lf u base 0: segment 0 delta 39 -> 0; lf v base 0: segment 0 delta -63 -> 0; "
                           "lf v base 0: segment 5 delta 7 -> 0");
  Ok = Ok && ExpectI32 ("exp lf uv data", Pp.segmentation.feature_data[5][VPA_SEG_LVL_ALT_LF_V], 0);
  Expect ("av1-exp-rewrite", Ok);
}

/* SDK 枚举与边界：逐项改一个字段，核 DXVA 的输出不变或按位截断。 */
typedef enum {
  VDVB_FRAME_TYPE,
  VDVB_TX_MODE,
  VDVB_INTERP,
  VDVB_SUPERRES,
  VDVB_QM,
  VDVB_CDEF_BITS,
  VDVB_DELTA_Q,
  VDVB_DELTA_LF,
  VDVB_NUM_Y,
  VDVB_AR_LAG
} VDVB_KIND;

static void
TestAv1DxvaBoundary (void)
{
  static const struct {
    const char *Name;
    VDVB_KIND   Kind;
    uint32_t    Value;
  } k_cases[] = {
    { "frame_type 2", VDVB_FRAME_TYPE, 2u },
    { "frame_type 3", VDVB_FRAME_TYPE, 3u },
    { "tx_mode 0", VDVB_TX_MODE, 0u },
    { "tx_mode 3", VDVB_TX_MODE, 3u },
    { "interp 1", VDVB_INTERP, 1u },
    { "interp 2", VDVB_INTERP, 2u },
    { "interp 3", VDVB_INTERP, 3u },
    { "interp 4", VDVB_INTERP, 4u },
    { "superres 9", VDVB_SUPERRES, 9u },
    { "superres 10", VDVB_SUPERRES, 10u },
    { "superres 11", VDVB_SUPERRES, 11u },
    { "superres 12", VDVB_SUPERRES, 12u },
    { "superres 13", VDVB_SUPERRES, 13u },
    { "superres 14", VDVB_SUPERRES, 14u },
    { "superres 15", VDVB_SUPERRES, 15u },
    { "superres 16", VDVB_SUPERRES, 16u },
    { "qm 0", VDVB_QM, 0u },
    { "qm 1", VDVB_QM, 1u },
    { "qm 2", VDVB_QM, 2u },
    { "qm 3", VDVB_QM, 3u },
    { "qm 4", VDVB_QM, 4u },
    { "qm 5", VDVB_QM, 5u },
    { "qm 6", VDVB_QM, 6u },
    { "qm 7", VDVB_QM, 7u },
    { "qm 8", VDVB_QM, 8u },
    { "qm 9", VDVB_QM, 9u },
    { "qm 10", VDVB_QM, 10u },
    { "qm 11", VDVB_QM, 11u },
    { "qm 12", VDVB_QM, 12u },
    { "qm 13", VDVB_QM, 13u },
    { "qm 14", VDVB_QM, 14u },
    { "qm 15", VDVB_QM, 15u },
    { "cdef bits 1", VDVB_CDEF_BITS, 1u },
    { "cdef bits 3", VDVB_CDEF_BITS, 3u },
    { "delta q 0", VDVB_DELTA_Q, 0u },
    { "delta q 3", VDVB_DELTA_Q, 3u },
    { "delta lf 0", VDVB_DELTA_LF, 0u },
    { "delta lf 3", VDVB_DELTA_LF, 3u },
    { "num_y_points 0", VDVB_NUM_Y, 0u },
    { "num_y_points 14", VDVB_NUM_Y, 14u },
    { "ar_coeff_lag 0", VDVB_AR_LAG, 0u },
    { "ar_coeff_lag 1", VDVB_AR_LAG, 1u },
    { "ar_coeff_lag 3", VDVB_AR_LAG, 3u }
  };
  VPA_SEQ_HEADER Seq;
  VPA_FRAME_HEADER Fh;
  VPA_REF_STATE Refs;
  DXVA_PicParams_AV1 Pp;
  VPA_ERR Err;
  uint32_t I;
  unsigned C;
  int Ok = 1;
  int Rc;

  g_why[0] = '\0';
  memset (&Seq, 0, sizeof (Seq));
  memset (&Fh, 0, sizeof (Fh));
  memset (&Refs, 0, sizeof (Refs));
  Seq.MaxFrameWidth = 352u;
  Seq.MaxFrameHeight = 288u;
  Seq.BitDepth = 8u;
  Seq.SeqProfile = 0u;
  Seq.SubsamplingX = 1u;
  Seq.SubsamplingY = 1u;
  Seq.OrderHintBits = 7u;
  Seq.EnableCdef = 1u;
  Seq.EnableRestoration = 1u;
  Seq.FilmGrainParamsPresent = 1u;
  Fh.FrameType = VPA_FRAME_TYPE_INTER;
  Fh.ShowFrame = 1u;
  Fh.UpscaledWidth = 352u;
  Fh.FrameWidth = 352u;
  Fh.FrameHeight = 288u;
  Fh.RenderWidth = 352u;
  Fh.RenderHeight = 288u;
  Fh.RefreshFrameFlags = 1u;
  Fh.OrderHint = 5u;
  Fh.PrimaryRefFrame = 0u;
  Fh.Tile.TileCols = 1u;
  Fh.Tile.TileRows = 1u;
  Fh.Tile.SbCols = 11u;
  Fh.Tile.SbRows = 9u;
  Fh.Tile.SbShift = 3u;
  Fh.Tile.MiColStarts[0] = 0u;
  Fh.Tile.MiColStarts[1] = 88u;
  Fh.Tile.MiRowStarts[0] = 0u;
  Fh.Tile.MiRowStarts[1] = 72u;
  Fh.Quant.BaseQIdx = 100u;
  Fh.Cdef.Damping = 3u;
  for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
    Fh.RefFrameIdx[I] = I;
  }
  for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
    Refs.RefValid[I] = 1u;
    Refs.RefUpscaledWidth[I] = 352u;
    Refs.RefFrameHeight[I] = 288u;
    Refs.RefFrameType[I] = VPA_FRAME_TYPE_KEY;
    Refs.RefOrderHint[I] = I;
    Refs.SlotSurface[I] = I;
  }

  for (C = 0u; C < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); C++) {
    uint32_t Want = k_cases[C].Value;

    Fh.FrameType = VPA_FRAME_TYPE_INTER;
    Fh.TxMode = VPA_TX_MODE_LARGEST;
    Fh.InterpolationFilter = 0u;
    Fh.SuperresDenom = 8u;
    Fh.Quant.UsingQmatrix = 0u;
    Fh.Quant.QmY = 0u;
    Fh.Quant.QmU = 0u;
    Fh.Quant.QmV = 0u;
    Fh.Cdef.Bits = 0u;
    Fh.DeltaQRes = 0u;
    Fh.DeltaLfRes = 0u;
    Fh.FilmGrain.ApplyGrain = 0u;
    Fh.FilmGrain.NumYPoints = 0u;
    Fh.FilmGrain.ArCoeffLag = 0u;
    switch (k_cases[C].Kind) {
    case VDVB_FRAME_TYPE:
      Fh.FrameType = Want;
      break;
    case VDVB_TX_MODE:
      Fh.TxMode = Want;
      break;
    case VDVB_INTERP:
      Fh.InterpolationFilter = Want;
      break;
    case VDVB_SUPERRES:
      Fh.SuperresDenom = Want;
      break;
    case VDVB_QM:
      Fh.Quant.UsingQmatrix = 1u;
      Fh.Quant.QmY = Want;
      Fh.Quant.QmU = Want;
      Fh.Quant.QmV = Want;
      break;
    case VDVB_CDEF_BITS:
      Fh.Cdef.Bits = Want;
      break;
    case VDVB_DELTA_Q:
      Fh.DeltaQRes = Want;
      break;
    case VDVB_DELTA_LF:
      Fh.DeltaLfRes = Want;
      break;
    case VDVB_NUM_Y:
      Fh.FilmGrain.ApplyGrain = 1u;
      Fh.FilmGrain.NumYPoints = Want;
      for (I = 0u; I < Want; I++) {
        Fh.FilmGrain.PointYValue[I] = I * 10u;
        Fh.FilmGrain.PointYScaling[I] = I + 1u;
      }
      break;
    case VDVB_AR_LAG:
      Fh.FilmGrain.ApplyGrain = 1u;
      Fh.FilmGrain.ArCoeffLag = Want;
      break;
    default:
      break;
    }
    memset (&Pp, 0xFF, sizeof (Pp));
    Rc = VpaFillPicParams (&Seq, &Fh, &Refs, 0u, &Pp, &Err);
    Ok = ExpectU32 (k_cases[C].Name, (uint32_t)Rc, (uint32_t)VPA_OK);
    switch (k_cases[C].Kind) {
    case VDVB_FRAME_TYPE:
      Ok = Ok && ExpectU32 ("frame_type out", Pp.format.frame_type, Want & 3u);
      break;
    case VDVB_TX_MODE:
      Ok = Ok && ExpectU32 ("tx_mode out", Pp.coding.tx_mode, Want & 3u);
      break;
    case VDVB_INTERP:
      Ok = Ok && ExpectU32 ("interp out", Pp.interp_filter, Want);
      break;
    case VDVB_SUPERRES:
      Ok = Ok && ExpectU32 ("superres out", Pp.superres_denom, Want);
      break;
    case VDVB_QM:
      Ok = Ok && ExpectU32 ("qm y out", Pp.quantization.qm_y, Want);
      Ok = Ok && ExpectU32 ("qm u out", Pp.quantization.qm_u, Want);
      Ok = Ok && ExpectU32 ("qm v out", Pp.quantization.qm_v, Want);
      break;
    case VDVB_CDEF_BITS:
      Ok = Ok && ExpectU32 ("cdef bits out", Pp.cdef.bits, Want);
      break;
    case VDVB_DELTA_Q:
      Ok = Ok && ExpectU32 ("delta q out", Pp.quantization.delta_q_res, Want);
      break;
    case VDVB_DELTA_LF:
      Ok = Ok && ExpectU32 ("delta lf out", Pp.loop_filter.delta_lf_res, Want);
      break;
    case VDVB_NUM_Y:
      Ok = Ok && ExpectU32 ("num y out", Pp.film_grain.num_y_points, Want);
      if (Want != 0u) {
        Ok = Ok && ExpectU32 ("num y last", Pp.film_grain.scaling_points_y[Want - 1u][0],
                              (Want - 1u) * 10u);
      }
      break;
    case VDVB_AR_LAG:
      Ok = Ok && ExpectU32 ("ar lag out", Pp.film_grain.ar_coeff_lag, Want);
      break;
    default:
      break;
    }
    Expect (k_cases[C].Name, Ok);
  }

  /* Reserved 字段在预填 0xFF 之后仍为 0；StatusReportFeedbackNumber 是已填帧数加 1。 */
  memset (&Pp, 0xFF, sizeof (Pp));
  Refs.FrameNumber = 0u;
  Rc = VpaFillPicParams (&Seq, &Fh, &Refs, 0u, &Pp, &Err);
  Ok = ExpectU32 ("reserved rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("reserved coding", Pp.coding.Reserved, 0u);
  Ok = Ok && ExpectU32 ("reserved format", Pp.format.Reserved, 0u);
  Ok = Ok && ExpectU32 ("reserved loop filter", Pp.loop_filter.Reserved16Bits, 0u);
  Ok = Ok && ExpectU32 ("reserved quant", Pp.quantization.Reserved16Bits, 0u);
  Ok = Ok && ExpectU32 ("reserved cdef", Pp.cdef.Reserved, 0u);
  Ok = Ok && ExpectU32 ("reserved seg 0", Pp.segmentation.Reserved24Bits[0], 0u);
  Ok = Ok && ExpectU32 ("reserved seg 1", Pp.segmentation.Reserved24Bits[1], 0u);
  Ok = Ok && ExpectU32 ("reserved seg 2", Pp.segmentation.Reserved24Bits[2], 0u);
  Ok = Ok && ExpectU32 ("reserved grain", Pp.film_grain.Reserved, 0u);
  Ok = Ok && ExpectU32 ("reserved grain 8", Pp.film_grain.Reserved8Bits, 0u);
  Ok = Ok && ExpectU32 ("reserved 32", Pp.Reserved32Bits, 0u);
  Ok = Ok && ExpectU32 ("feedback 0", Pp.StatusReportFeedbackNumber, 1u);
  Refs.FrameNumber = 42u;
  Rc = VpaFillPicParams (&Seq, &Fh, &Refs, 0u, &Pp, &Err);
  Ok = Ok && ExpectU32 ("feedback rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("feedback 42", Pp.StatusReportFeedbackNumber, 43u);
  Expect ("av1-dxva-reserved", Ok);
}

/* .md5 文本：libaom 的两种 md5sum 行形、ChromeOS 转出的每行一个摘要，以及
   大写、CRLF、空行、非法行、容量不足与末行无换行。 */
static void
TestAv1Md5Text (void)
{
  static const char k_libaom[] =
    "0fb188f9f479022efebd0099578906b6  av1-1-b8-01-size-66x66.ivf-66x66-0001.i420\n"
    "e4f8a493f0ce4ec3b01519d68f56a308  av1-1-b8-01-size-66x66.ivf-66x66-0002.i420\n";
  static const char k_star[] =
    "900150983CD24FB0D6963F7D28E17F72 *frame with spaces.i420\r\n";
  static const char k_bare[] =
    "3f20b55c5cfe25e4b5fec1b295abd383\nfcc5539f98ed9c51280e46fa77f3c491\n";
  static const char k_blank[] =
    "\n  \n900150983cd24fb0d6963f7d28e17f72  a.i420\n\nd41d8cd98f00b204e9800998ecf8427e\n";
  VPA_MD5_ENTRY Entries[VPA_MD5_TEXT_MAX_ENTRIES];
  uint32_t Count = 0u;
  int Ok = 1;
  int Rc;

  g_why[0] = '\0';
  Rc = VpaMd5TextParse (k_libaom, sizeof (k_libaom) - 1u, Entries,
                        VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = Ok && ExpectU32 ("libaom rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("libaom count", Count, 2u);
  Ok = Ok && ExpectAv1Str ("libaom hex0", Entries[0].Hex,
                           "0fb188f9f479022efebd0099578906b6");
  Ok = Ok && ExpectAv1Str ("libaom hex1", Entries[1].Hex,
                           "e4f8a493f0ce4ec3b01519d68f56a308");
  Expect ("av1-md5-text-libaom", Ok);

  Rc = VpaMd5TextParse (k_star, sizeof (k_star) - 1u, Entries,
                        VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = ExpectU32 ("star rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("star count", Count, 1u);
  Ok = Ok && ExpectAv1Str ("star hex", Entries[0].Hex,
                           "900150983cd24fb0d6963f7d28e17f72");
  Expect ("av1-md5-text-star", Ok);

  Rc = VpaMd5TextParse (k_bare, sizeof (k_bare) - 1u, Entries,
                        VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = ExpectU32 ("bare rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("bare count", Count, 2u);
  Ok = Ok && ExpectAv1Str ("bare hex0", Entries[0].Hex,
                           "3f20b55c5cfe25e4b5fec1b295abd383");
  Expect ("av1-md5-text-bare", Ok);

  Rc = VpaMd5TextParse (k_blank, sizeof (k_blank) - 1u, Entries,
                        VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = ExpectU32 ("blank rc", (uint32_t)Rc, (uint32_t)VPA_OK);
  Ok = Ok && ExpectU32 ("blank count", Count, 2u);
  Ok = Ok && ExpectAv1Str ("blank last", Entries[1].Hex,
                           "d41d8cd98f00b204e9800998ecf8427e");
  Expect ("av1-md5-text-blank", Ok);

  /* 非法行：长度不足、含非十六进制字符、摘要后紧跟别的十六进制字符。 */
  Rc = VpaMd5TextParse ("900150983cd24fb0d6963f7d28e17f7\n", 31u, Entries,
                        VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = ExpectU32 ("short line", (uint32_t)Rc, (uint32_t)VPA_ERR_MD5_TEXT);
  Rc = VpaMd5TextParse ("900150983cd24fb0d6963f7d28e17f7g\n", 32u, Entries,
                        VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = Ok && ExpectU32 ("bad hex", (uint32_t)Rc, (uint32_t)VPA_ERR_MD5_TEXT);
  Rc = VpaMd5TextParse ("900150983cd24fb0d6963f7d28e17f72a\n", 33u, Entries,
                        VPA_MD5_TEXT_MAX_ENTRIES, &Count);
  Ok = Ok && ExpectU32 ("bad separator", (uint32_t)Rc, (uint32_t)VPA_ERR_MD5_TEXT);
  Rc = VpaMd5TextParse (k_libaom, sizeof (k_libaom) - 1u, Entries, 1u, &Count);
  Ok = Ok && ExpectU32 ("text capacity", (uint32_t)Rc, (uint32_t)VPA_ERR_CAPACITY);
  Expect ("av1-md5-text-reject", Ok);
}

/* 真实输入：下载目录里的 .ivf 与 .md5 原样只读打开。每段核 IVF 帧数、每帧
   OBU 能拆完、序列头的尺寸与位深、OBU 组帧的帧数与参照条数三者相同。 */
static void
TestAv1RealVectors (void)
{
  static const struct {
    const char *Ivf;
    const char *Md5;
    uint32_t Frames;
    uint32_t BitDepth;
    uint32_t FilmGrain;
  } k_vectors[] = {
    { "av1-1-b8-01-size-66x66.ivf",            "av1-1-b8-01-size-66x66.ivf.md5",             2u,  8u, 0u },
    { "av1-1-b8-01-size-196x196.ivf",          "av1-1-b8-01-size-196x196.ivf.md5",           2u,  8u, 0u },
    { "av1-1-b8-04-cdfupdate.ivf",             "av1-1-b8-04-cdfupdate.ivf.md5",              2u,  8u, 0u },
    { "av1-1-b8-06-mfmv.ivf",                  "av1-1-b8-06-mfmv.ivf.md5",                   4u,  8u, 0u },
    { "av1-1-b8-16-intra_only-intrabc-extreme-dv.ivf",
      "av1-1-b8-16-intra_only-intrabc-extreme-dv.ivf.md5",                                    2u,  8u, 0u },
    { "av1-1-b8-23-film_grain-50.ivf",         "av1-1-b8-23-film_grain-50.ivf.md5",         10u,  8u, 1u },
    { "av1-1-b10-00-quantizer-40.ivf",         "av1-1-b10-00-quantizer-40.ivf.md5",          2u, 10u, 0u },
    { "av1-1-b10-23-film_grain-50.ivf",        "av1-1-b10-23-film_grain-50.ivf.md5",        10u, 10u, 1u },
    { "av1-1-b8-03-sizeup_20201006.ivf",       "av1-1-b8-03-sizeup_20201006.ivf.json.md5",  20u,  8u, 0u },
    { "non_uniform_tiling_20201006.ivf",       "non_uniform_tiling_20201006.ivf.json.md5",  24u,  8u, 0u }
  };
  unsigned V;

  if (!Av1VectorDirExists ()) {
    printf ("TEST av1-vectors SKIP  vector directory not found: %s "
            "(set VDECPROBE_AV1_VECTORS to the directory holding the downloads)\n",
            Av1VectorDir ());
    return;
  }

  for (V = 0u; V < (unsigned)(sizeof (k_vectors) / sizeof (k_vectors[0])); V++) {
    char Path[512];
    uint8_t *Data;
    size_t Bytes;
    VPA_IVF Head;
    VPA_IVF_FRAME Frames[VPA_MD5_TEXT_MAX_ENTRIES];
    uint32_t Count = 0u;
    uint32_t F;
    size_t Cur;
    size_t Joined = 0u;
    uint8_t *All;
    VPA_OBU_FRAME_INFO ObuFrames[VPA_MD5_TEXT_MAX_ENTRIES];
    uint32_t ObuCount = 0u;
    VPA_MD5_ENTRY Entries[VPA_MD5_TEXT_MAX_ENTRIES];
    uint32_t Md5Count = 0u;
    VPA_SEQ_HEADER Seq;
    int HaveSeq = 0;
    int Ok = 1;
    int Rc;

    g_why[0] = '\0';
    Av1VectorPath (Path, sizeof (Path), k_vectors[V].Ivf);
    Data = Av1ReadFile (Path, &Bytes);
    if (Data == NULL) {
      Why ("cannot read %s", Path);
      Expect ("av1-vector", 0);
      continue;
    }
    Rc = VpaIvfParseFrames (Data, Bytes, &Head, Frames,
                            VPA_MD5_TEXT_MAX_ENTRIES, &Count);
    Ok = Ok && ExpectU32 ("ivf rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("ivf frames", Count, k_vectors[V].Frames);
    Cur = Head.HeaderBytes;
    for (F = 0u; (F < Count) && (Ok != 0); F++) {
      size_t Pos = 0u;
      size_t Next = 0u;
      VPA_OBU Obu;
      uint32_t Obus = 0u;

      Cur += VPA_IVF_FRAME_HEADER_BYTES + (size_t)Frames[F].Bytes;
      while (Pos < Frames[F].Bytes) {
        Rc = VpaObuNext (Frames[F].Data, Frames[F].Bytes, Pos, &Obu, &Next);
        if (Rc != VPA_OK) {
          Why ("frame %u obu at %u: rc %d field %s pos %u", F, (unsigned)Pos, Rc,
               Obu.Err.Field, (unsigned)Obu.Err.Pos);
          Ok = 0;
          break;
        }
        if ((Obus == 0u) && (Obu.Type != VPA_OBU_TEMPORAL_DELIMITER)) {
          Why ("frame %u does not start with a temporal delimiter", F);
          Ok = 0;
          break;
        }
        /* 序列头在第一帧开头；解出一份用于核对尺寸、位深与颗粒标志。 */
        if ((HaveSeq == 0) && (Obu.Type == VPA_OBU_SEQUENCE_HEADER)) {
          Rc = VpaSeqHeaderFromObu (&Obu, &Seq);
          if (Rc != VPA_OK) {
            Why ("sequence header: rc %d field %s value %u pos %u", Rc,
                 Seq.Err.Field, (unsigned)Seq.Err.Value, (unsigned)Seq.Err.Pos);
            Ok = 0;
            break;
          }
          HaveSeq = 1;
        }
        Obus++;
        Pos = Next;
      }
      if (Pos != Frames[F].Bytes) {
        Why ("frame %u obu walk ends at %u of %u", F, (unsigned)Pos,
             (unsigned)Frames[F].Bytes);
        Ok = 0;
      }
      Ok = Ok && ExpectU32 ("frame has obus", (uint32_t)(Obus > 0u), 1u);
      Joined += Frames[F].Bytes;
    }
    Ok = Ok && ExpectU32 ("frames cover file", (uint32_t)Cur, (uint32_t)Bytes);

    /* 序列头：下载件都是 profile 0、4:2:0、非单色；尺寸与 IVF 头相同，位深与颗粒
       标志与文件名相符。 */
    Ok = Ok && ExpectU32 ("sequence header found", (uint32_t)HaveSeq, 1u);
    if (HaveSeq != 0) {
      Ok = Ok && ExpectU32 ("seq profile", Seq.SeqProfile, 0u);
      Ok = Ok && ExpectU32 ("seq bit depth", Seq.BitDepth, k_vectors[V].BitDepth);
      Ok = Ok && ExpectU32 ("seq mono", Seq.MonoChrome, 0u);
      Ok = Ok && ExpectU32 ("seq subsampling x", Seq.SubsamplingX, 1u);
      Ok = Ok && ExpectU32 ("seq subsampling y", Seq.SubsamplingY, 1u);
      Ok = Ok && ExpectU32 ("seq width", Seq.MaxFrameWidth, (uint32_t)Head.Width);
      Ok = Ok && ExpectU32 ("seq height", Seq.MaxFrameHeight, (uint32_t)Head.Height);
      Ok = Ok && ExpectU32 ("seq order hint bits", Seq.OrderHintBits, 7u);
      Ok = Ok && ExpectU32 ("seq film grain", Seq.FilmGrainParamsPresent,
                            k_vectors[V].FilmGrain);
    }

    /* 把各帧载荷首尾相接，按时间分隔符重新组帧，帧数应与 IVF 帧数相同。 */
    All = (uint8_t *)malloc (Joined + 1u);
    if (All != NULL) {
      size_t At = 0u;

      for (F = 0u; F < Count; F++) {
        memcpy (All + At, Frames[F].Data, Frames[F].Bytes);
        At += Frames[F].Bytes;
      }
      Rc = VpaObuSplitFrames (All, Joined, ObuFrames,
                              VPA_MD5_TEXT_MAX_ENTRIES, &ObuCount);
      Ok = Ok && ExpectU32 ("obu split rc", (uint32_t)Rc, (uint32_t)VPA_OK);
      Ok = Ok && ExpectU32 ("obu split count", ObuCount, k_vectors[V].Frames);
      for (F = 0u; (F < ObuCount) && (Ok != 0); F++) {
        Ok = Ok && ExpectU32 ("obu frame has data",
                              (uint32_t)(ObuFrames[F].ObuCount > 0u), 1u);
        Ok = Ok && ExpectU32 ("obu frame hex", (uint32_t)strlen (ObuFrames[F].Hex), 32u);
      }
      free (All);
    } else {
      Ok = 0;
      Why ("malloc(%u) failed", (unsigned)Joined);
    }
    free (Data);

    /* 参照文本：两种行形都由同一个解析入口读，条数与 IVF 帧数相同。 */
    Av1VectorPath (Path, sizeof (Path), k_vectors[V].Md5);
    Data = Av1ReadFile (Path, &Bytes);
    if (Data == NULL) {
      Why ("cannot read %s", Path);
      Ok = 0;
    } else {
      Rc = VpaMd5TextParse ((const char *)Data, Bytes, Entries,
                            VPA_MD5_TEXT_MAX_ENTRIES, &Md5Count);
      Ok = Ok && ExpectU32 ("md5 text rc", (uint32_t)Rc, (uint32_t)VPA_OK);
      Ok = Ok && ExpectU32 ("md5 text count", Md5Count, k_vectors[V].Frames);
      for (F = 0u; (F < Md5Count) && (Ok != 0); F++) {
        Ok = Ok && ExpectU32 ("md5 hex length", (uint32_t)strlen (Entries[F].Hex), 32u);
      }
      free (Data);
    }
    if (Ok == 0) {
      printf ("TEST av1-vector-%s FAIL  %s\n", k_vectors[V].Ivf, g_why);
      g_fail++;
    } else {
      printf ("TEST av1-vector-%s PASS\n", k_vectors[V].Ivf);
      g_pass++;
    }
  }
}

/* 真实向量的颗粒帧：DXVA 的 AR 系数逐项等于帧头读到的加 128 原值（寄存器库按这一口径
   减 128）。开发板上 av1-1-b8-23-film_grain-50 第 0 帧的帧头实测：亮度第 0 项系数 -2、
   第 10 项 -48，Cb 第 23 项 +95，Cr 第 23 项 +80，即 DXVA 填 126、80、223、208。First 为 1
   表示这是该段第一个施加颗粒的帧，核这四个实测值。 */
static int
Av1GrainDxvaCheck (const VDVA1_SEGMENT *Seg, const VPA_FRAME_HEADER *Fh, const DXVA_PicParams_AV1 *Pic,
                   uint32_t First)
{
  const VPA_FILM_GRAIN *G = &Fh->FilmGrain;
  uint32_t I;
  int Ok = 1;

  if (G->ApplyGrain == 0u) {
    return 1;
  }
  for (I = 0u; (I < VPA_MAX_AR_COEFFS_Y) && (Ok != 0) && (G->NumYPoints != 0u); I++) {
    Ok = Ok && ExpectU32 ("vector grain ar y", Pic->film_grain.ar_coeffs_y[I], G->ArCoeffsYPlus128[I]);
  }
  for (I = 0u; (I < VPA_MAX_AR_COEFFS_CHROMA) && (Ok != 0); I++) {
    if ((G->ChromaScalingFromLuma != 0u) || (G->NumCbPoints != 0u)) {
      Ok = Ok && ExpectU32 ("vector grain ar cb", Pic->film_grain.ar_coeffs_cb[I], G->ArCoeffsCbPlus128[I]);
    }
    if ((G->ChromaScalingFromLuma != 0u) || (G->NumCrPoints != 0u)) {
      Ok = Ok && ExpectU32 ("vector grain ar cr", Pic->film_grain.ar_coeffs_cr[I], G->ArCoeffsCrPlus128[I]);
    }
  }
  Ok = Ok && ExpectU32 ("vector grain cb mult", Pic->film_grain.cb_mult, G->CbMult);
  Ok = Ok && ExpectI32 ("vector grain cb offset", Pic->film_grain.cb_offset, (int32_t)G->CbOffset);
  if ((First != 0u) && (strcmp (Seg->Name, "av1-1-b8-23-film_grain-50") == 0)) {
    Ok = Ok && ExpectU32 ("board grain seed", Pic->film_grain.grain_seed, 7391u);
    Ok = Ok && ExpectU32 ("board grain ar y 0", Pic->film_grain.ar_coeffs_y[0], 126u);
    Ok = Ok && ExpectU32 ("board grain ar y 10", Pic->film_grain.ar_coeffs_y[10], 80u);
    Ok = Ok && ExpectU32 ("board grain ar cb 23", Pic->film_grain.ar_coeffs_cb[23], 223u);
    Ok = Ok && ExpectU32 ("board grain ar cr 23", Pic->film_grain.ar_coeffs_cr[23], 208u);
    Ok = Ok && ExpectU32 ("board grain cb mult", Pic->film_grain.cb_mult, 128u);
    Ok = Ok && ExpectI32 ("board grain cb offset", Pic->film_grain.cb_offset, 256);
  }
  return Ok;
}

/* 生成的向量头：每段都用 vdecprobe_av1.h 的解析接口重读一遍。IVF 帧数与 UnitBytes 的项数
   相同；每帧的 OBU、序列头、帧头、tile 组与参考状态都能解析；显示帧数等于
   DisplayCount 与 Md5 的条数；每段另核尺寸、位深与颗粒标志。 */
/* ---- AV1 的时间单元表：三种封装、操作点 0、一帧多组与每个单元的输出 ------------------------------------------ */

/* 下载的 Argon 码流与 libaom 码流在只读目录里，单测按原样打开作真实输入，不复制、不改写。
   目录用环境变量覆盖（换了机器或解到别处时用），缺省是 ext-src 下的两个子目录（ExtSrcDir），
   写进调用方给的 Buf；目录不在时各用例写 SKIP 与原因，不判失败。 */
#define AV1_ARGON_SUBDIR \
  "argon-av1-streams/extracted/argon_coveragetool_av1_base_and_extended_profiles_v2.1"
#define AV1_AOM_SUBDIR   "aom-av1-full"

static const char *
Av1StreamDir (const char *EnvName, const char *Sub, char *Buf, size_t Cap)
{
  const char *Env = getenv (EnvName);

  return ((Env != NULL) && (Env[0] != '\0')) ? Env : ExtSrcDir (Buf, Cap, Sub);
}

/* 目录不存在时返回 0（用例写 SKIP）。 */
static int
Av1DirExists (const char *Dir)
{
  struct _stat St;

  return (_stat (Dir, &St) == 0) && ((St.st_mode & _S_IFDIR) != 0);
}

/* 一次走读的读数：提交帧、输出帧、前八个单元各几个显示帧与显示帧的空域层，以及第 0 个单元
   前两个提交帧的 tile 组数与码流区间（相对所在时间单元的起点）。 */
typedef struct {
  const VPDA1_SEG *View;
  uint32_t Submitted;
  uint32_t Display;
  uint32_t Shown[8];
  uint32_t ShownSpatial[8];
  uint32_t Frames[8];
  uint32_t UnitFrames;
  uint32_t FirstGroups;
  uint32_t FirstOffset;
  uint32_t FirstBytes;
  uint32_t SecondSpatial;
  uint32_t SecondGroups;
  uint32_t SecondOffset;
  uint32_t SecondBytes;
  uint32_t SecondDisplay;
  uint32_t MaxGroups;
  uint32_t MaxGroupsUnit;
} AV1_UNIT_STAT;

static int
Av1UnitVisit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  AV1_UNIT_STAT *S = (AV1_UNIT_STAT *)Ctx;
  size_t         Offset = (size_t)(Item->Stream - S->View->Units[Item->Unit].Data);

  (void)Why;
  (void)Cap;
  if (Item->Dx.Submit != 0u) {
    if (Item->Unit == 0u) {
      if (S->UnitFrames == 0u) {
        S->FirstGroups = Item->TileGroups;
        S->FirstOffset = (uint32_t)Offset;
        S->FirstBytes  = Item->StreamBytes;
      } else if (S->UnitFrames == 1u) {
        S->SecondSpatial = Item->SpatialId;
        S->SecondGroups  = Item->TileGroups;
        S->SecondOffset  = (uint32_t)Offset;
        S->SecondBytes   = Item->StreamBytes;
        S->SecondDisplay = Item->Display;
      }
      S->UnitFrames++;
    }
    S->Submitted++;
    if (Item->Unit < 8u) {
      S->Frames[Item->Unit]++;
    }
    if (Item->TileGroups > S->MaxGroups) {
      S->MaxGroups     = Item->TileGroups;
      S->MaxGroupsUnit = Item->Unit;
    }
  }
  if (Item->Display != 0u) {
    S->Display++;
    if (Item->Unit < 8u) {
      S->Shown[Item->Unit]++;
      S->ShownSpatial[Item->Unit] = Item->SpatialId;
    }
  }
  return 1;
}

/* 建一段并按时间单元走一遍。返回 VCF_PASS 或建段与走读的错误码；读数写进 Stat 与 Vps，段的
   公共头（子段数等）写进 Common。段在返回前释放，Stat->View 只在走读期间有效。 */
static uint32_t
Av1WalkFile (const char *Path, uint32_t Obu, AV1_UNIT_STAT *Stat, VPDA1_STAT *Vps,
             VCF_COMMON *Common, char *Why, size_t Cap)
{
  VCF_AV1_SEG Seg;
  VPDA1_SEG   View;
  uint32_t    Rc;

  memset (Stat, 0, sizeof (*Stat));
  memset (Vps, 0, sizeof (*Vps));
  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuildAv1 (Path, Obu, &Seg, Why, Cap);
  if (Rc != VCF_PASS) {
    return Rc;
  }
  if (Common != NULL) {
    *Common = Seg.C;
  }
  memset (&View, 0, sizeof (View));
  View.Name      = Seg.C.Name;
  View.Units     = Seg.Units;
  View.UnitCount = Seg.UnitCount;
  View.UnitKind  = Seg.UnitKind;
  Stat->View     = &View;
  Rc = (Vpda1WalkEx (&View, Av1UnitVisit, Stat, Why, Cap, Vps) != 0) ? VCF_PASS : VCF_ERROR;
  VcfAv1Free (&Seg);
  return Rc;
}

/* 手拼一个附录 B 的时间单元：temporal_unit_size、frame_unit_size 与各 OBU（都按单字节
   leb128 写，测试用的单元不超过 127 字节）。 */
static size_t
Av1AnnexBEmit (uint8_t *P, const uint8_t *Obus, size_t ObusBytes)
{
  size_t N = 0u;
  size_t I;

  P[N++] = (uint8_t)ObusBytes;
  P[N++] = (uint8_t)ObusBytes;
  for (I = 0u; I < ObusBytes; I++) {
    P[N++] = Obus[I];
  }
  return N;
}

/* 一个单元里的 OBU 从头取一遍：返回取到的个数，-1 表示失败。 */
static int
Av1UnitRead (const uint8_t *Data, size_t Bytes, uint32_t Kind, VPDA1_UNIT_ITER *It,
             VPA_OBU *Last, char *Why, size_t Cap)
{
  int Count = 0;

  memset (It, 0, sizeof (*It));
  It->Data  = Data;
  It->Bytes = Bytes;
  It->Kind  = Kind;
  for (;;) {
    int Rc = Vpda1UnitNext (It, Last, Why, Cap);

    if (Rc < 0) {
      return -1;
    }
    if (Rc == 0) {
      return Count;
    }
    Count++;
  }
}

/* 手拼时间单元共用的序列头与帧头：8 位 352×288、关键帧且显示、均匀 2×2 个 tile、tile
   长度字段 2 字节。两段载荷写进 SeqBuf 与 FhBuf，字节数交回 SeqBytes 与 FhBytes；解析
   后的帧头（连同 tile 信息）写进 Fh，供拼 tile 组。 */
static void
Av1HandHeadersBuild (uint8_t *SeqBuf, size_t SeqCap, size_t *SeqBytes,
                     uint8_t *FhBuf, size_t FhCap, size_t *FhBytes, VPA_FRAME_HEADER *Fh)
{
  static const AV1_SEQ_SPEC k_seq = { 0u, 8u, 0u, 1u, 0u, 0u, 352u, 288u, 0u };
  VPA_SEQ_HEADER Seq;
  VPA_REF_STATE  Refs;
  AV1_FRAME_SPEC S;
  AV1_TAIL       T;
  size_t         N;

  memset (&Seq, 0, sizeof (Seq));
  *SeqBytes = Av1SeqBuild (SeqBuf, SeqCap, &k_seq);
  (void)VpaSeqHeaderParse (SeqBuf, *SeqBytes, &Seq);
  memset (&Refs, 0, sizeof (Refs));
  memset (&S, 0, sizeof (S));
  S.FrameType = VPA_FRAME_TYPE_KEY;
  S.ShowFrame = 1u;
  S.OrderHint = 1u;
  N = Av1FrameBuild (FhBuf, FhCap, &Seq, &S);
  (void)VpaFrameHeaderParse (FhBuf, N, &Seq, &Refs, Fh);
  memset (&T, 0, sizeof (T));
  T.UniformTileSpacing  = 1u;
  T.TileColsLog2        = 1u;
  T.TileRowsLog2        = 1u;
  T.ContextUpdateTileId = 0u;
  T.TileSizeBytesMinus1 = 1u;
  *FhBytes = Av1FrameTailBuild (FhBuf, FhCap, &Seq, Fh, &Refs, &T);
  (void)VpaFrameHeaderParseRest (FhBuf, *FhBytes, &Seq, &Refs, Fh);
}

/* 手拼一个低开销格式的时间单元（每个 OBU 带长度字段）：时间分隔符、序列头、帧头、第一组
   tile（只有第 0 个，tg_end 未到末 tile）、可选的帧头复本、其余三个 tile 组。Copy 为 0
   时不插复本；Gap 为 1 时第二组的 tg_start 比第一组的 tg_end 大 2。返回单元字节数，
   StreamStart、StreamEnd、CopyAt 与 FhBytes 交回第一组载荷的起点、末组载荷的终点、复本
   载荷的起点（没有复本时为 0）与帧头载荷的字节数。 */
static size_t
Av1HandUnitBuild (uint8_t *Buf, uint32_t Copy, uint32_t Gap, size_t *StreamStart,
                  size_t *StreamEnd, size_t *CopyAt, size_t *FhBytes)
{
  static const size_t k_first[1] = { 3u };
  static const size_t k_rest[3]  = { 4u, 5u, 6u };
  uint8_t           SeqBuf[256];
  uint8_t           FhBuf[256];
  uint8_t           TgBuf[256];
  VPA_FRAME_HEADER  Fh;
  size_t            SeqBytes = 0u;
  size_t            N = 0u;
  size_t            G;
  size_t            FhLen = 0u;

  memset (&Fh, 0, sizeof (Fh));
  Av1HandHeadersBuild (SeqBuf, sizeof (SeqBuf), &SeqBytes, FhBuf, sizeof (FhBuf), &FhLen, &Fh);
  N += Av1ObuEmit (Buf + N, VPA_OBU_TEMPORAL_DELIMITER, 0, 0u, 0u, 1, NULL, 0u);
  N += Av1ObuEmit (Buf + N, VPA_OBU_SEQUENCE_HEADER, 0, 0u, 0u, 1, SeqBuf, (uint32_t)SeqBytes);
  N += Av1ObuEmit (Buf + N, VPA_OBU_FRAME_HEADER, 0, 0u, 0u, 1, FhBuf, (uint32_t)FhLen);
  G = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 1u, 0u, 0u, k_first);
  /* 载荷前面是 OBU 头与一字节的长度字段（这里的载荷都小于 128 字节）。 */
  *StreamStart = N + 2u;
  N += Av1ObuEmit (Buf + N, VPA_OBU_TILE_GROUP, 0, 0u, 0u, 1, TgBuf, (uint32_t)G);
  *CopyAt = 0u;
  if (Copy != 0u) {
    *CopyAt = N + 2u;
    N += Av1ObuEmit (Buf + N, VPA_OBU_FRAME_HEADER, 0, 0u, 0u, 1, FhBuf, (uint32_t)FhLen);
  }
  G = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 1u, (Gap != 0u) ? 2u : 1u, 3u, k_rest);
  N += Av1ObuEmit (Buf + N, VPA_OBU_TILE_GROUP, 0, 0u, 0u, 1, TgBuf, (uint32_t)G);
  *StreamEnd = N;
  *FhBytes   = FhLen;
  return N;
}

/* 手拼一个低开销格式的时间单元：两个完整的帧，两个帧头逐字节相同。第二个帧头出现在前一帧的
   tile 组收齐之后，因此它不是复本（复本只在帧打开期间成立），是第二个帧。两个提交项各一个
   tile 组，覆盖全部四个 tile。返回单元字节数；两个提交项第一组载荷的起点相对单元起点交回
   FirstStart 与 SecondStart。 */
static size_t
Av1HandTwoFramesBuild (uint8_t *Buf, size_t *FirstStart, size_t *SecondStart)
{
  static const size_t k_all[4] = { 3u, 3u, 3u, 3u };
  uint8_t            SeqBuf[256];
  uint8_t            FhBuf[256];
  uint8_t            TgBuf[256];
  VPA_FRAME_HEADER   Fh;
  size_t             SeqBytes = 0u;
  size_t             N = 0u;
  size_t             G;
  size_t             FhLen = 0u;
  uint32_t           Frame;

  *FirstStart  = 0u;
  *SecondStart = 0u;
  memset (&Fh, 0, sizeof (Fh));
  Av1HandHeadersBuild (SeqBuf, sizeof (SeqBuf), &SeqBytes, FhBuf, sizeof (FhBuf), &FhLen, &Fh);
  N += Av1ObuEmit (Buf + N, VPA_OBU_TEMPORAL_DELIMITER, 0, 0u, 0u, 1, NULL, 0u);
  N += Av1ObuEmit (Buf + N, VPA_OBU_SEQUENCE_HEADER, 0, 0u, 0u, 1, SeqBuf, (uint32_t)SeqBytes);
  for (Frame = 0u; Frame < 2u; Frame++) {
    N += Av1ObuEmit (Buf + N, VPA_OBU_FRAME_HEADER, 0, 0u, 0u, 1, FhBuf, (uint32_t)FhLen);
    G = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 0u, 0u, 3u, k_all);
    /* 载荷前面是 OBU 头与一字节的长度字段（这里的载荷都小于 128 字节）。 */
    if (Frame == 0u) {
      *FirstStart = N + 2u;
    } else {
      *SecondStart = N + 2u;
    }
    N += Av1ObuEmit (Buf + N, VPA_OBU_TILE_GROUP, 0, 0u, 0u, 1, TgBuf, (uint32_t)G);
  }
  return N;
}

/* 一个手拼的低开销格式时间单元按时间单元表走一遍：读数写进 Stat 与 Vps，走不通时的原因
   写进 Why。返回 1 = 走通，0 = 拒绝。 */
static int
Av1WalkHandUnit (const uint8_t *Unit, size_t Bytes, AV1_UNIT_STAT *Stat, VPDA1_STAT *Vps,
                 char *Why, size_t Cap)
{
  VPA_TIME_UNIT Table;
  VPDA1_SEG     View;

  Table.Data  = Unit;
  Table.Bytes = Bytes;
  memset (Stat, 0, sizeof (*Stat));
  memset (&View, 0, sizeof (View));
  View.Name      = "av1-walk-hand";
  View.Units     = &Table;
  View.UnitCount = 1u;
  View.UnitKind  = VPA_UNIT_SECTION5;
  Stat->View     = &View;
  return (Vpda1WalkEx (&View, Av1UnitVisit, Stat, Why, Cap, Vps) != 0) ? 1 : 0;
}

static void
TestAv1ObuNextLen (void)
{
  uint8_t          Buf[64];
  VPA_OBU          Obu;
  VPDA1_UNIT_ITER  It;
  size_t           Next = 0u;
  uint64_t         Value = 0u;
  size_t           Pos;
  int              Ok;
  char             Why[640];

  g_why[0] = '\0';
  Why[0]   = '\0';

  /* leb128：Argon 的错误套件用多余的续位写 0x80 0x81 0x80 0x80 0x00（五个字节，值 128）。 */
  {
    static const uint8_t k_leb[5] = { 0x80u, 0x81u, 0x80u, 0x80u, 0x00u };

    Pos = 0u;
    Ok = ExpectU32 ("leb128 readable", (uint32_t)VpaLeb128Read (k_leb, sizeof (k_leb), &Pos, &Value), 1u);
    Ok = Ok && ExpectU32 ("leb128 bytes", (uint32_t)Pos, 5u);
    Ok = Ok && ExpectU32 ("leb128 value", (uint32_t)Value, 128u);
  }
  Expect ("av1-obu-len-leb128", Ok);

  /* 附录 B：不带 obu_size 的帧 OBU 由外部的 obu_length 定载荷长（规范 5.3.1 的
     obu_size = sz - 1 - obu_extension_flag）。 */
  {
    static const uint8_t k_raw[] = {
      0x12u, 0x00u,                     /* 时间分隔符，带 obu_size、载荷空 */
      0x0Au, 0x03u, 0x00u, 0x00u, 0x00u,/* 序列头，带 obu_size、3 字节载荷 */
      0x30u, 0xAAu, 0xBBu               /* 帧 OBU，不带 obu_size、2 字节载荷 */
    };

    Ok = ExpectU32 ("annexb td", (uint32_t)VpaObuNextLen (k_raw, sizeof (k_raw), 0u, 2u, &Obu, &Next),
                    (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("annexb td type", Obu.Type, VPA_OBU_TEMPORAL_DELIMITER);
    Ok = Ok && ExpectU32 ("annexb td next", (uint32_t)Next, 2u);
    Ok = Ok && ExpectU32 ("annexb seq",
                          (uint32_t)VpaObuNextLen (k_raw, sizeof (k_raw), 2u, 5u, &Obu, &Next),
                          (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("annexb seq size", Obu.Size, 3u);
    Ok = Ok && ExpectU32 ("annexb seq next", (uint32_t)Next, 7u);
    Ok = Ok && ExpectU32 ("annexb frame",
                          (uint32_t)VpaObuNextLen (k_raw, sizeof (k_raw), 7u, 3u, &Obu, &Next),
                          (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("annexb frame header bytes", (uint32_t)Obu.HeaderBytes, 1u);
    Ok = Ok && ExpectU32 ("annexb frame payload", Obu.Size, 2u);
    Ok = Ok && ExpectU32 ("annexb frame next", (uint32_t)Next, 10u);
    /* 外面给了长度时没有 obu_size 也解得出来，层的取舍留给调用方。 */
    Ok = Ok && ExpectU32 ("annexb frame has no size field", Obu.HasSizeField, 0u);
    Ok = Ok && ExpectU32 ("annexb frame skip", Obu.Skip, 0u);
  }
  Expect ("av1-obu-len-annexb", Ok);

  /* 序列头的 obu_size 比 obu_length 减头长少 1：VpaObuNextLen 记 VPA_ERR_OBU，Value 是流里的
     obu_size，Pos 是这个 OBU 的起点；时间单元一层写成偏移与两个取值。 */
  {
    static const uint8_t k_bad[] = { 0x0Au, 0x02u, 0x00u, 0x00u, 0x00u };
    /* 帧单元里这个 OBU 前面是 obu_length=5，而它自己的 obu_size 说载荷 2 字节（头 2 字节）。 */
    static const uint8_t k_obu[] = { 0x05u, 0x0Au, 0x02u, 0x00u, 0x00u, 0x00u };
    uint8_t              Unit[32];

    Ok = ExpectU32 ("mismatch code",
                    (uint32_t)VpaObuNextLen (k_bad, sizeof (k_bad), 0u, 5u, &Obu, &Next),
                    (uint32_t)VPA_ERR_OBU);
    Ok = Ok && ExpectU32 ("mismatch size", Obu.Size, 2u);
    Ok = Ok && ExpectU32 ("mismatch offset", (uint32_t)Obu.Err.Pos, 0u);
    Ok = Ok && ExpectU32 ("mismatch field is obu_size",
                          (uint32_t)((Obu.Err.Field != NULL) && (strcmp (Obu.Err.Field, "obu.obu_size") == 0)),
                          1u);
    (void)Av1AnnexBEmit (Unit, k_obu, sizeof (k_obu));
    memset (&It, 0, sizeof (It));
    It.Data  = Unit + 1u;               /* temporal_unit_size 之后：迭代器还要读 frame_unit_size */
    It.Bytes = sizeof (k_obu) + 1u;
    It.Kind  = VPA_UNIT_ANNEXB;
    Ok = Ok && ExpectU32 ("unit mismatch rc",
                          (uint32_t)(Vpda1UnitNext (&It, &Obu, Why, sizeof (Why)) == -1), 1u);
    (void)0;
    Ok = Ok && ExpectU32 ("unit mismatch names both lengths",
                          (uint32_t)((strstr (Why, "obu_size 2") != NULL) && (strstr (Why, "is 5") != NULL)), 1u);
  }
  Expect ("av1-obu-len-size-mismatch", Ok);

  /* 低开销格式不带 obu_size：原因写字节偏移，先于别的位判；IVF 的一条路不要求这一位。 */
  {
    static const uint8_t k_nosize[] = { 0x10u, 0xAAu, 0xBBu };   /* 头 0x10：obu_has_size_field 为 0 */

    memset (&It, 0, sizeof (It));
    It.Data  = k_nosize;
    It.Bytes = sizeof (k_nosize);
    It.Kind  = VPA_UNIT_SECTION5;
    Ok = ExpectU32 ("section5 missing size rc",
                    (uint32_t)(Vpda1UnitNext (&It, &Obu, Why, sizeof (Why)) == -1), 1u);
    Ok = Ok && ExpectU32 ("section5 reason names the flag",
                          (uint32_t)(strstr (Why, "obu_has_size_field=0") != NULL), 1u);
    Ok = Ok && ExpectU32 ("section5 reason names byte 0", (uint32_t)(strstr (Why, "byte 0") != NULL), 1u);
    memset (&It, 0, sizeof (It));
    It.Data  = k_nosize;
    It.Bytes = sizeof (k_nosize);
    It.Kind  = VPA_UNIT_IVF;
    Ok = Ok && ExpectU32 ("ivf missing size rc",
                          (uint32_t)(Vpda1UnitNext (&It, &Obu, Why, sizeof (Why)) == 1), 1u);
    Ok = Ok && ExpectU32 ("ivf missing size payload", Obu.Size, 2u);
  }
  Expect ("av1-obu-len-section5", Ok);

  /* 手拼的附录 B 单元：三个 OBU、一个时间单元；顶层的两个长度字段各一字节。 */
  {
    /* 帧单元里每个 OBU 前面是它的 obu_length：2、5、3。 */
    static const uint8_t k_obus[] = {
      0x02u, 0x12u, 0x00u,
      0x05u, 0x0Au, 0x03u, 0x00u, 0x00u, 0x00u,
      0x03u, 0x30u, 0xAAu, 0xBBu
    };
    size_t N = Av1AnnexBEmit (Buf, k_obus, sizeof (k_obus));

    Ok = ExpectU32 ("annexb unit bytes", (uint32_t)N, (uint32_t)(sizeof (k_obus) + 2u));
    Ok = Ok && ExpectU32 ("annexb unit obus", (uint32_t)Av1UnitRead (Buf + 1u, sizeof (k_obus) + 1u,
                                                                    VPA_UNIT_ANNEXB, &It, &Obu, Why,
                                                                    sizeof (Why)), 3u);
    Ok = Ok && ExpectU32 ("annexb unit last obu payload", Obu.Size, 2u);
  }
  Expect ("av1-obu-len-annexb-unit", Ok);
}

static void
TestAv1WalkUnits (void)
{
  char          ArgonDef[512];
  char          AomDef[512];
  const char   *Argon = Av1StreamDir ("VDECPROBE_ARGON_DIR", AV1_ARGON_SUBDIR, ArgonDef, sizeof (ArgonDef));
  const char   *Aom   = Av1StreamDir ("VDECPROBE_AV1_FULL_DIR", AV1_AOM_SUBDIR, AomDef, sizeof (AomDef));
  AV1_UNIT_STAT Stat;
  VPDA1_STAT    Vps;
  VCF_COMMON    Common;
  char          Path[640];
  char          Why[640];
  uint32_t      Rc;
  int           Ok;

  g_why[0] = '\0';
  Why[0]   = '\0';

  /* 结构加了字段，大小会变：打印进回复，不作断言。 */
  printf ("INFO  av1-walk: sizeof (VPDA1_SEG) = %u, sizeof (VPDA1_ITEM) = %u, "
          "sizeof (VPA_TIME_UNIT) = %u\n", (unsigned)sizeof (VPDA1_SEG), (unsigned)sizeof (VPDA1_ITEM),
          (unsigned)sizeof (VPA_TIME_UNIT));

  /* 帧头复本：一个帧头、tg_end 未到末 tile 的第一组、与前一帧头逐字节相同的帧头、其余
     tile 组，合成一个提交项。复本改一个字节时记 error。手拼的单元，不读码流文件。 */
  {
    uint8_t       Unit[512];
    uint8_t       Edit[512];
    size_t        Bytes;
    size_t        StreamStart = 0u;
    size_t        StreamEnd = 0u;
    size_t        CopyAt = 0u;
    size_t        FhBytes = 0u;
    AV1_UNIT_STAT Hand;
    VPDA1_STAT    HandVps;
    int           Rc1;

    Bytes = Av1HandUnitBuild (Unit, 1u, 0u, &StreamStart, &StreamEnd, &CopyAt, &FhBytes);
    Rc1 = Av1WalkHandUnit (Unit, Bytes, &Hand, &HandVps, Why, sizeof (Why));
    Ok = ExpectU32 ("frame header copy rc", (uint32_t)Rc1, 1u);
    Ok = Ok && ExpectU32 ("frame header copy units", HandVps.Units, 1u);
    Ok = Ok && ExpectU32 ("frame header copy submitted", Hand.Submitted, 1u);
    Ok = Ok && ExpectU32 ("frame header copy tile groups", Hand.FirstGroups, 2u);
    Ok = Ok && ExpectU32 ("frame header copy stream offset", Hand.FirstOffset, (uint32_t)StreamStart);
    Ok = Ok && ExpectU32 ("frame header copy stream bytes", Hand.FirstBytes,
                          (uint32_t)(StreamEnd - StreamStart));
    /* 复本不占序号：这一单元交出的那一帧仍是这个单元唯一的显示帧。 */
    Ok = Ok && ExpectU32 ("frame header copy display", Hand.Display, 1u);
    Ok = Ok && ExpectU32 ("frame header copy outputs", HandVps.Outputs, 1u);
    if (!Ok) {
      printf ("INFO  av1-walk: frame header copy reason: %s\n", Why);
    }
    /* 复本改一个字节：与打开的帧头不再相同，记 error。 */
    memcpy (Edit, Unit, Bytes);
    Edit[CopyAt + FhBytes - 1u] ^= 0x01u;
    Rc1 = Av1WalkHandUnit (Edit, Bytes, &Hand, &HandVps, Why, sizeof (Why));
    Ok = Ok && ExpectU32 ("frame header copy changed rc", (uint32_t)Rc1, 0u);
    Ok = Ok && ExpectU32 ("frame header copy changed reason",
                          (uint32_t)(strstr (Why, "a second frame header") != NULL), 1u);
    Ok = Ok && ExpectU32 ("frame header copy changed reason names the copy",
                          (uint32_t)(strstr (Why, "differs from the open one") != NULL), 1u);
    if (!Ok) {
      printf ("INFO  av1-walk: frame header copy changed reason: %s\n", Why);
    }
    Expect ("av1-walk-frame-header-copy", Ok);
  }

  /* 两个完整的帧、两个帧头逐字节相同：第二个帧头出现在前一帧的 tile 组收齐之后，不是复本，
     两帧都交出；只有后一帧是这个单元的最后一个显示帧，输出一个。 */
  {
    uint8_t       Unit[512];
    size_t        Bytes;
    size_t        FirstStart = 0u;
    size_t        SecondStart = 0u;
    AV1_UNIT_STAT Hand;
    VPDA1_STAT    HandVps;
    int           Rc1;

    Bytes = Av1HandTwoFramesBuild (Unit, &FirstStart, &SecondStart);
    Rc1 = Av1WalkHandUnit (Unit, Bytes, &Hand, &HandVps, Why, sizeof (Why));
    Ok = ExpectU32 ("two frames same header rc", (uint32_t)Rc1, 1u);
    Ok = Ok && ExpectU32 ("two frames same header submitted", Hand.Submitted, 2u);
    Ok = Ok && ExpectU32 ("two frames same header first offset", Hand.FirstOffset, (uint32_t)FirstStart);
    Ok = Ok && ExpectU32 ("two frames same header second offset", Hand.SecondOffset, (uint32_t)SecondStart);
    Ok = Ok && ExpectU32 ("two frames same header displays", Hand.Display, 1u);
    Ok = Ok && ExpectU32 ("two frames same header second display", Hand.SecondDisplay, 1u);
    Ok = Ok && ExpectU32 ("two frames same header outputs", HandVps.Outputs, 1u);
    if (!Ok) {
      printf ("INFO  av1-walk: two frames same header reason: %s\n", Why);
    }
    Expect ("av1-walk-two-frames-same-header", Ok);
  }

  /* tg_start 不接续：第二组的 tg_start 比第一组的 tg_end 大 2，记 error，原因写出两个取值。 */
  {
    uint8_t       Unit[512];
    size_t        Bytes;
    size_t        StreamStart = 0u;
    size_t        StreamEnd = 0u;
    size_t        CopyAt = 0u;
    size_t        FhBytes = 0u;
    AV1_UNIT_STAT Hand;
    VPDA1_STAT    HandVps;
    int           Rc1;

    Bytes = Av1HandUnitBuild (Unit, 0u, 1u, &StreamStart, &StreamEnd, &CopyAt, &FhBytes);
    Rc1 = Av1WalkHandUnit (Unit, Bytes, &Hand, &HandVps, Why, sizeof (Why));
    Ok = ExpectU32 ("tile group gap rc", (uint32_t)Rc1, 0u);
    Ok = Ok && ExpectU32 ("tile group gap submitted", Hand.Submitted, 0u);
    Ok = Ok && ExpectU32 ("tile group gap reason",
                          (uint32_t)(strstr (Why, "tg_start 2 does not follow tg_end 0") != NULL), 1u);
    if (!Ok) {
      printf ("INFO  av1-walk: tile group gap reason: %s\n", Why);
    }
    Expect ("av1-walk-tile-group-gap", Ok);
  }

  if (!Av1DirExists (Argon) || !Av1DirExists (Aom)) {
    printf ("TEST av1-walk SKIP  stream directories not found: %s, %s "
            "(set VDECPROBE_ARGON_DIR and VDECPROBE_AV1_FULL_DIR)\n", Argon, Aom);
    return;
  }

  /* 一段一个时间单元、10 位：没有错误。 */
  snprintf (Path, sizeof (Path), "%s/profile0_core/streams/test1228.obu", Argon);
  Rc = Av1WalkFile (Path, VPA_UNIT_ANNEXB, &Stat, &Vps, &Common, Why, sizeof (Why));
  Ok = ExpectU32 ("test1228 rc", Rc, (uint32_t)VCF_PASS);
  Ok = Ok && ExpectU32 ("test1228 units", Vps.Units, 1u);
  Ok = Ok && ExpectU32 ("test1228 submitted", Stat.Submitted, 1u);
  Ok = Ok && ExpectU32 ("test1228 outputs", Stat.Display, 1u);
  Ok = Ok && ExpectU32 ("test1228 bit depth", Common.BitDepth, 10u);
  Ok = Ok && ExpectU32 ("test1228 sub-segments", Common.SubSegments, 1u);
  if (!Ok) {
    strcpy (Why, g_why);
  }
  Expect ("av1-walk-test1228", Ok);

  /* 多组、show_existing_frame、没有显示帧的单元：10 个单元、7 次提交、9 个输出帧，
     第 5 个单元的一个帧有 2 个 tile 组。 */
  snprintf (Path, sizeof (Path), "%s/profile0_core/streams/test133.obu", Argon);
  Rc = Av1WalkFile (Path, VPA_UNIT_ANNEXB, &Stat, &Vps, &Common, Why, sizeof (Why));
  Ok = ExpectU32 ("test133 rc", Rc, (uint32_t)VCF_PASS);
  Ok = Ok && ExpectU32 ("test133 units", Vps.Units, 10u);
  Ok = Ok && ExpectU32 ("test133 submitted", Stat.Submitted, 7u);
  Ok = Ok && ExpectU32 ("test133 outputs", Stat.Display, 9u);
  Ok = Ok && ExpectU32 ("test133 max tile groups", Stat.MaxGroups, 2u);
  Ok = Ok && ExpectU32 ("test133 the 2-group frame is in unit 5", Stat.MaxGroupsUnit, 5u);
  Ok = Ok && ExpectU32 ("test133 unit 0 has no output", Stat.Shown[0], 0u);
  Expect ("av1-walk-test133", Ok);

  /* 空域层：7 个单元、8 次提交、7 个输出帧；第 1、3 个单元各有 2 个显示帧，输出的是空域层 1。 */
  snprintf (Path, sizeof (Path), "%s/profile0_core/streams/test6041.obu", Argon);
  Rc = Av1WalkFile (Path, VPA_UNIT_ANNEXB, &Stat, &Vps, &Common, Why, sizeof (Why));
  Ok = ExpectU32 ("test6041 rc", Rc, (uint32_t)VCF_PASS);
  Ok = Ok && ExpectU32 ("test6041 units", Vps.Units, 7u);
  Ok = Ok && ExpectU32 ("test6041 submitted", Stat.Submitted, 8u);
  Ok = Ok && ExpectU32 ("test6041 outputs", Stat.Display, 7u);
  Ok = Ok && ExpectU32 ("test6041 unit 1 has 2 submitted frames", Stat.Frames[1], 2u);
  Ok = Ok && ExpectU32 ("test6041 unit 3 has 2 submitted frames", Stat.Frames[3], 2u);
  Ok = Ok && ExpectU32 ("test6041 unit 1 outputs one frame", Stat.Shown[1], 1u);
  Ok = Ok && ExpectU32 ("test6041 unit 3 outputs one frame", Stat.Shown[3], 1u);
  Ok = Ok && ExpectU32 ("test6041 unit 1 outputs the spatial layer 1 frame", Stat.ShownSpatial[1], 1u);
  Expect ("av1-walk-test6041", Ok);

  /* 按操作点 0 丢弃：丢弃 17 个 OBU，5 个单元、5 次提交、5 个输出帧。 */
  snprintf (Path, sizeof (Path), "%s/profile0_core/streams/test1251.obu", Argon);
  Rc = Av1WalkFile (Path, VPA_UNIT_ANNEXB, &Stat, &Vps, &Common, Why, sizeof (Why));
  Ok = ExpectU32 ("test1251 rc", Rc, (uint32_t)VCF_PASS);
  Ok = Ok && ExpectU32 ("test1251 dropped", Vps.Dropped, 17u);
  Ok = Ok && ExpectU32 ("test1251 units", Vps.Units, 5u);
  Ok = Ok && ExpectU32 ("test1251 submitted", Stat.Submitted, 5u);
  Ok = Ok && ExpectU32 ("test1251 outputs", Stat.Display, 5u);
  Expect ("av1-walk-test1251", Ok);

  /* 低开销格式：7 个单元、7 次提交、6 个输出帧。 */
  snprintf (Path, sizeof (Path), "%s/profile0_not_annexb/streams/test12207.obu", Argon);
  Rc = Av1WalkFile (Path, VPA_UNIT_SECTION5, &Stat, &Vps, &Common, Why, sizeof (Why));
  Ok = ExpectU32 ("test12207 rc", Rc, (uint32_t)VCF_PASS);
  Ok = Ok && ExpectU32 ("test12207 units", Vps.Units, 7u);
  Ok = Ok && ExpectU32 ("test12207 submitted", Stat.Submitted, 7u);
  Ok = Ok && ExpectU32 ("test12207 outputs", Stat.Display, 6u);
  Expect ("av1-walk-test12207", Ok);

  /* 低开销格式加丢弃：丢弃 22 个 OBU，5 个单元、2 次提交、2 个输出帧。 */
  snprintf (Path, sizeof (Path), "%s/profile0_not_annexb/streams/test12153.obu", Argon);
  Rc = Av1WalkFile (Path, VPA_UNIT_SECTION5, &Stat, &Vps, &Common, Why, sizeof (Why));
  Ok = ExpectU32 ("test12153 rc", Rc, (uint32_t)VCF_PASS);
  Ok = Ok && ExpectU32 ("test12153 dropped", Vps.Dropped, 22u);
  Ok = Ok && ExpectU32 ("test12153 units", Vps.Units, 5u);
  Ok = Ok && ExpectU32 ("test12153 submitted", Stat.Submitted, 2u);
  Ok = Ok && ExpectU32 ("test12153 outputs", Stat.Display, 2u);
  Expect ("av1-walk-test12153", Ok);

  /* svc 首帧的提交项：3 个 tile 组，Stream 等于 IVF 帧载荷起点加 45，StreamBytes 40625。 */
  {
    static const struct {
      const char *Name;
      uint32_t    Units;
      uint32_t    Submitted;
      uint32_t    Outputs;
      uint32_t    FirstGroups;
      uint32_t    FirstOffset;
      uint32_t    FirstBytes;
      uint32_t    SecondSpatial;
      uint32_t    SecondGroups;
      uint32_t    SecondOffset;
      uint32_t    SecondBytes;
    } k_svc[] = {
      { "av1-1-b8-22-svc-L1T2.ivf", 8u,  8u, 8u, 3u,   45u, 40625u, 0u, 0u,     0u,     0u },
      { "av1-1-b8-22-svc-L2T1.ivf", 8u, 16u, 8u, 3u,   47u, 40625u, 1u, 2u, 40708u, 23530u },
      { "av1-1-b8-22-svc-L2T2.ivf", 8u, 16u, 8u, 3u,   52u, 40625u, 1u, 2u, 40713u, 23530u }
    };
    unsigned V;

    for (V = 0u; V < (unsigned)(sizeof (k_svc) / sizeof (k_svc[0])); V++) {
      snprintf (Path, sizeof (Path), "%s/%s", Aom, k_svc[V].Name);
      Rc = Av1WalkFile (Path, VPA_UNIT_IVF, &Stat, &Vps, &Common, Why, sizeof (Why));
      Ok = ExpectU32 ("svc rc", Rc, (uint32_t)VCF_PASS);
      Ok = Ok && ExpectU32 ("svc units", Vps.Units, k_svc[V].Units);
      Ok = Ok && ExpectU32 ("svc submitted", Stat.Submitted, k_svc[V].Submitted);
      Ok = Ok && ExpectU32 ("svc outputs", Stat.Display, k_svc[V].Outputs);
      Ok = Ok && ExpectU32 ("svc first groups", Stat.FirstGroups, k_svc[V].FirstGroups);
      Ok = Ok && ExpectU32 ("svc first offset", Stat.FirstOffset, k_svc[V].FirstOffset);
      Ok = Ok && ExpectU32 ("svc first bytes", Stat.FirstBytes, k_svc[V].FirstBytes);
      Ok = Ok && ExpectU32 ("svc second spatial", Stat.SecondSpatial, k_svc[V].SecondSpatial);
      Ok = Ok && ExpectU32 ("svc second groups", Stat.SecondGroups, k_svc[V].SecondGroups);
      Ok = Ok && ExpectU32 ("svc second offset", Stat.SecondOffset, k_svc[V].SecondOffset);
      Ok = Ok && ExpectU32 ("svc second bytes", Stat.SecondBytes, k_svc[V].SecondBytes);
      if (V == 1u) {
        /* 空域层 1 的那一帧是这个单元里唯一 Display 为 1 的帧。 */
        Ok = Ok && ExpectU32 ("L2T1 the second frame is the output", Stat.SecondDisplay, 1u);
        Ok = Ok && ExpectU32 ("L2T1 unit 0 outputs one frame", Stat.Shown[0], 1u);
      }
    }
    Expect ("av1-walk-svc", Ok);
  }

  /* Matroska：20 个单元、22 次提交、20 个输出帧。 */
  snprintf (Path, sizeof (Path), "%s/av1-1-b8-03-sizeup.mkv", Aom);
  Rc = Av1WalkFile (Path, VPA_UNIT_IVF, &Stat, &Vps, &Common, Why, sizeof (Why));
  Ok = ExpectU32 ("mkv rc", Rc, (uint32_t)VCF_PASS);
  Ok = Ok && ExpectU32 ("mkv units", Vps.Units, 20u);
  Ok = Ok && ExpectU32 ("mkv submitted", Stat.Submitted, 22u);
  Ok = Ok && ExpectU32 ("mkv outputs", Stat.Display, 20u);
  Expect ("av1-walk-matroska", Ok);

  /* 超过 64 个时间单元：120 个单元、120 次提交、120 个输出帧，不报容量。 */
  snprintf (Path, sizeof (Path), "%s/profile0_stress/streams/test57171.obu", Argon);
  Rc = Av1WalkFile (Path, VPA_UNIT_ANNEXB, &Stat, &Vps, &Common, Why, sizeof (Why));
  Ok = ExpectU32 ("test57171 rc", Rc, (uint32_t)VCF_PASS);
  Ok = Ok && ExpectU32 ("test57171 units", Vps.Units, 120u);
  Ok = Ok && ExpectU32 ("test57171 submitted", Stat.Submitted, 120u);
  Ok = Ok && ExpectU32 ("test57171 outputs", Stat.Display, 120u);
  Expect ("av1-walk-test57171", Ok);

  /* 位深变化：2 个子段（第 0 个单元 10 位、第 1～8 个单元 8 位），9 个单元、9 次提交、9 个输出帧。 */
  snprintf (Path, sizeof (Path), "%s/profile0_core/streams/test1357_9975.obu", Argon);
  Rc = Av1WalkFile (Path, VPA_UNIT_ANNEXB, &Stat, &Vps, &Common, Why, sizeof (Why));
  Ok = ExpectU32 ("test1357 rc", Rc, (uint32_t)VCF_PASS);
  Ok = Ok && ExpectU32 ("test1357 sub-segments", Common.SubSegments, 2u);
  Ok = Ok && ExpectU32 ("test1357 segment 0 bit depth", Common.BitDepth, 10u);
  Ok = Ok && ExpectU32 ("test1357 units", Vps.Units, 9u);
  Ok = Ok && ExpectU32 ("test1357 submitted", Stat.Submitted, 9u);
  Ok = Ok && ExpectU32 ("test1357 outputs", Stat.Display, 9u);
  Expect ("av1-walk-test1357-subsegments", Ok);

  /* 位深变化、新序列头所在单元的帧全被新操作点丢掉：test3014_10526 的第 9 个单元带新序列头，
     单元里唯一的帧（temporal_id 0、spatial_id 0）不属于新的操作点 0，第一个有帧的单元是第 10 个。
     子段 1 从第 9 个单元开始（带序列头的那个），单独走这个子段也读得到序列头；2 个子段、
     共 15 个输出帧。 */
  {
    VCF_AV1_SEG Seg;
    VPDA1_SEG   Sub;

    snprintf (Path, sizeof (Path), "%s/profile0_core/streams/test3014_10526.obu", Argon);
    memset (&Seg, 0, sizeof (Seg));
    Rc = VcfBuildAv1 (Path, VPA_UNIT_ANNEXB, &Seg, Why, sizeof (Why));
    Ok = ExpectU32 ("test3014 build rc", Rc, (uint32_t)VCF_PASS);
    if (Rc == VCF_PASS) {
      Ok = Ok && ExpectU32 ("test3014 sub-segments", Seg.SubCount, 2u);
      Ok = Ok && ExpectU32 ("test3014 sub-segment 1 starts at the unit with the new sequence header",
                            Seg.SubStart[1], 9u);
      Ok = Ok && ExpectU32 ("test3014 outputs", Seg.DisplayCount, 15u);
      memset (&Sub, 0, sizeof (Sub));
      memset (&Stat, 0, sizeof (Stat));
      Sub.Name      = Seg.C.Name;
      Sub.Units     = Seg.Units;
      Sub.UnitFirst = Seg.SubStart[1];
      Sub.UnitCount = Seg.UnitCount - Seg.SubStart[1];
      Sub.UnitKind  = Seg.UnitKind;
      Stat.View     = &Sub;
      Ok = Ok && ExpectU32 ("test3014 sub-segment 1 walk", (uint32_t)Vpda1WalkEx (&Sub, Av1UnitVisit, &Stat, Why,
                                                                                    sizeof (Why), &Vps), 1u);
      VcfAv1Free (&Seg);
    }
    if (!Ok) {
      printf ("INFO  av1-walk: test3014_10526 reason: %s\n", Why);
    }
    Expect ("av1-walk-test3014-subsegment-sequence-header", Ok);
  }

  /* 多层码流整段走读（帧头按 OBU 的层号解析）：旧版探针在这 18 段里报 7 类帧头与 tile 组语法错误，
     根因都是增强层帧头按基础层号判断 buffer_removal_time 是否出现（单测 av1-layer-*）。现在都走得通，
     子段数与输出帧数取电脑扫描的读数；test6097_8804_10466 的第三段是单色，整段记 unsupported。
     test8067 另核第一遍走读：同一时间单元里增强层的帧按 found_ref 抄前一层刚写回的尺寸，第一遍
     不跟着写回参考状态时抄到空槽，曾在 tile 信息里除以 0。 */
  {
    static const struct {
      const char *Rel;
      uint32_t    Kind;
      uint32_t    Rc;
      uint32_t    Subs;
      uint32_t    Outputs;
    } k_layers[] = {
      { "profile0_core/streams/test5805.obu",             VPA_UNIT_ANNEXB,   VCF_PASS,        1u,  2u },
      { "profile0_core/streams/test9994.obu",             VPA_UNIT_ANNEXB,   VCF_PASS,        1u,  5u },
      { "profile0_core/streams/test8067.obu",             VPA_UNIT_ANNEXB,   VCF_PASS,        1u,  2u },
      { "profile0_core/streams/test8337.obu",             VPA_UNIT_ANNEXB,   VCF_PASS,        1u,  3u },
      { "profile0_core/streams/test8541_2348_10547.obu",  VPA_UNIT_ANNEXB,   VCF_PASS,        1u, 15u },
      { "profile0_core/streams/test10963.obu",            VPA_UNIT_ANNEXB,   VCF_PASS,        1u,  7u },
      { "profile0_core/streams/test5713_7089.obu",        VPA_UNIT_ANNEXB,   VCF_PASS,        2u, 11u },
      { "profile0_core/streams/test6738.obu",             VPA_UNIT_ANNEXB,   VCF_PASS,        1u,  4u },
      { "profile0_core/streams/test6097_8804_10466.obu",  VPA_UNIT_ANNEXB,   VCF_UNSUPPORTED, 0u,  0u },
      { "profile0_core/streams/test10046.obu",            VPA_UNIT_ANNEXB,   VCF_PASS,        1u,  3u },
      { "profile0_core/streams/test7980_6204_7930.obu",   VPA_UNIT_ANNEXB,   VCF_PASS,        3u, 19u },
      { "profile0_core/streams/test4341.obu",             VPA_UNIT_ANNEXB,   VCF_PASS,        1u,  2u },
      { "profile0_core/streams/test10804.obu",            VPA_UNIT_ANNEXB,   VCF_PASS,        1u,  4u },
      { "profile0_not_annexb/streams/test12294.obu",      VPA_UNIT_SECTION5, VCF_PASS,        1u,  8u },
      { "profile0_core/streams/test8304.obu",             VPA_UNIT_ANNEXB,   VCF_PASS,        1u,  7u },
      { "profile0_core/streams/test6450.obu",             VPA_UNIT_ANNEXB,   VCF_PASS,        1u,  5u },
      { "profile0_core/streams/test8980_9617.obu",        VPA_UNIT_ANNEXB,   VCF_PASS,        1u, 10u },
      { "profile0_core/streams/test3014_10526.obu",       VPA_UNIT_ANNEXB,   VCF_PASS,        2u, 15u }
    };
    unsigned V;

    Ok = 1;
    for (V = 0u; V < (unsigned)(sizeof (k_layers) / sizeof (k_layers[0])); V++) {
      snprintf (Path, sizeof (Path), "%s/%s", Argon, k_layers[V].Rel);
      memset (&Common, 0, sizeof (Common));
      Rc = Av1WalkFile (Path, k_layers[V].Kind, &Stat, &Vps, &Common, Why, sizeof (Why));
      if ((Rc != k_layers[V].Rc) ||
          ((Rc == VCF_PASS) && ((Common.SubSegments != k_layers[V].Subs) || (Stat.Display != k_layers[V].Outputs)))) {
        printf ("INFO  av1-walk: %s: rc %u (want %u), sub-segments %u (want %u), outputs %u (want %u): %s\n",
                k_layers[V].Rel, (unsigned)Rc, (unsigned)k_layers[V].Rc, (unsigned)Common.SubSegments,
                (unsigned)k_layers[V].Subs, (unsigned)Stat.Display, (unsigned)k_layers[V].Outputs, Why);
        Ok = 0;
      }
      if ((k_layers[V].Rc == VCF_UNSUPPORTED) && (strstr (Why, "mono_chrome=1") == NULL)) {
        printf ("INFO  av1-walk: %s: the reason does not name mono_chrome: %s\n", k_layers[V].Rel, Why);
        Ok = 0;
      }
    }
    Expect ("av1-walk-argon-layers", Ok);
  }

  /* 错误套件按低开销格式读：记 error，原因指名不带 obu_size 的字节。 */
  {
    /* test223 的头字节没有 obu_size，按低开销格式的规则拒绝；test101 的头字节里禁止位为 1
       （附录 B 的内容按低开销格式读时的头一个字节 0x82），规范要求这一位为 0，因此原因先
       指到它（指针不指向后面第 61 字节缺 obu_size 的那一个 OBU）。 */
    static const struct {
      const char *Name;
      const char *Needle;
    } k_bad[] = {
      { "test223", "obu_has_size_field=0 in a low-overhead stream at byte 0" },
      { "test101", "obu.obu_forbidden_bit" }
    };
    unsigned V;

    for (V = 0u; V < (unsigned)(sizeof (k_bad) / sizeof (k_bad[0])); V++) {
      snprintf (Path, sizeof (Path), "%s/profile0_error/streams/%s.obu", Argon, k_bad[V].Name);
      Rc = Av1WalkFile (Path, VPA_UNIT_SECTION5, &Stat, &Vps, &Common, Why, sizeof (Why));
      Ok = ExpectU32 ("error suite rc", Rc, (uint32_t)VCF_ERROR);
      Ok = Ok && ExpectU32 ("error suite reason", (uint32_t)(strstr (Why, k_bad[V].Needle) != NULL), 1u);
      if (!Ok) {
        printf ("INFO  av1-walk: %s reason: %s\n", k_bad[V].Name, Why);
      }
    }
    Expect ("av1-walk-error-suite", Ok);
  }

  /* 一帧 2048 个 tile：tile 的上限来自库的 tile 信息块（128 项），记 unsupported。 */
  snprintf (Path, sizeof (Path), "%s/profile0_core/streams/test11051.obu", Argon);
  Rc = Av1WalkFile (Path, VPA_UNIT_ANNEXB, &Stat, &Vps, &Common, Why, sizeof (Why));
  Ok = ExpectU32 ("test11051 rc", Rc, (uint32_t)VCF_UNSUPPORTED);
  Ok = Ok && ExpectU32 ("test11051 reason", (uint32_t)(strstr (Why, "NumTiles=2048") != NULL), 1u);
  Ok = Ok && ExpectU32 ("test11051 reason names the limit",
                        (uint32_t)(strstr (Why, "at most 128") != NULL), 1u);
  Expect ("av1-walk-test11051", Ok);

  /* 单色：整段记 unsupported，不提交任何一帧。 */
  snprintf (Path, sizeof (Path), "%s/profile0_core_special/streams/test27.obu", Argon);
  Rc = Av1WalkFile (Path, VPA_UNIT_ANNEXB, &Stat, &Vps, &Common, Why, sizeof (Why));
  Ok = ExpectU32 ("mono rc", Rc, (uint32_t)VCF_UNSUPPORTED);
  Ok = Ok && ExpectU32 ("mono reason", (uint32_t)(strstr (Why, "mono_chrome=1") != NULL), 1u);
  Expect ("av1-walk-monochrome", Ok);
}

/* ---- 多层码流的帧头：按 OBU 的层号解析（规范 5.9.2 的 buffer_removal_time） ------------------------------ */

/* 一条原样 OBU 记录（vdecprobe_av1_layer_vectors.h）转成解析函数要的 VPA_OBU：类型、层号与载荷照抄。 */
static void
Av1RawObu (const AV1_RAW_OBU *Raw, VPA_OBU *Obu)
{
  memset (Obu, 0, sizeof (*Obu));
  Obu->Type         = Raw->Type;
  Obu->HasExtension = ((Raw->TemporalId != 0u) || (Raw->SpatialId != 0u)) ? 1u : 0u;
  Obu->TemporalId   = Raw->TemporalId;
  Obu->SpatialId    = Raw->SpatialId;
  Obu->Size         = Raw->Bytes;
  Obu->Payload      = Raw->Data;
}

/* 8 类 Argon 段各一条：按次序重放序列头与之前的帧头（帧头按层号解析、写回参考状态），目标帧头
   按层号解析得出期望的尺寸、tile 列数与行数和非压缩头位数；同一份字节按基础层号（都取 0）解析时
   结果不同——这是旧版探针的读法，各段由此报出表里那一类帧头后段或 tile 组的错误。输入是各段
   出错处的原样字节，取法见数据文件的开头。 */
static void
TestAv1LayerHeaders (void)
{
  static VPA_SEQ_HEADER   Seq;
  static VPA_REF_STATE    Refs;
  static VPA_FRAME_HEADER Fh;
  static VPA_FRAME_HEADER Base;
  static VPA_DXVA         Dx;
  unsigned                C;

  for (C = 0u; C < (unsigned)(sizeof (k_av1_layer_cases) / sizeof (k_av1_layer_cases[0])); C++) {
    const AV1_LAYER_CASE *K = &k_av1_layer_cases[C];
    VPA_OBU               Obu;
    char                  Name[64];
    uint32_t              I;
    int                   Ok = 1;
    int                   Rc;
    int                   RcBase;

    g_why[0] = '\0';
    memset (&Seq, 0, sizeof (Seq));
    VpaRefStateInit (&Refs);
    for (I = 0u; Ok && ((I + 1u) < K->ObuCount); I++) {
      Av1RawObu (&K->Obus[I], &Obu);
      if (Obu.Type == VPA_OBU_SEQUENCE_HEADER) {
        Ok = ExpectU32 ("layer replay sequence header rc", (uint32_t)VpaSeqHeaderFromObu (&Obu, &Seq),
                        (uint32_t)VPA_OK);
        continue;
      }
      Rc = VpaFrameHeaderFromObu (&Obu, &Seq, &Refs, &Fh);
      if (Rc == VPA_OK) {
        Rc = (Fh.ShowExistingFrame != 0u) ? VpaShowExistingParse (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh)
                                          : VpaFrameHeaderParseRest (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
      }
      Ok = ExpectU32 ("layer replay frame header rc", (uint32_t)Rc, (uint32_t)VPA_OK);
      Ok = Ok && ExpectU32 ("layer replay build rc", (uint32_t)VpaFrameBuild (&Seq, &Fh, NULL, 0u, &Refs, &Dx),
                            (uint32_t)VPA_OK);
    }
    Av1RawObu (&K->Obus[K->ObuCount - 1u], &Obu);
    Rc = VpaFrameHeaderFromObu (&Obu, &Seq, &Refs, &Fh);
    if (Rc == VPA_OK) {
      Rc = VpaFrameHeaderParseRest (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
    }
    Ok = Ok && ExpectU32 ("layer target rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("layer target width", Fh.FrameWidth, K->Width);
    Ok = Ok && ExpectU32 ("layer target height", Fh.FrameHeight, K->Height);
    Ok = Ok && ExpectU32 ("layer target tile cols", Fh.Tile.TileCols, K->TileCols);
    Ok = Ok && ExpectU32 ("layer target tile rows", Fh.Tile.TileRows, K->TileRows);
    Ok = Ok && ExpectU32 ("layer target header bits", (uint32_t)Fh.HeaderEndBits, K->HeaderEndBits);
    RcBase = VpaFrameHeaderParse (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Base);
    if (RcBase == VPA_OK) {
      RcBase = VpaFrameHeaderParseRest (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Base);
    }
    Ok = Ok && ExpectU32 ("layer base-layer reading differs",
                          (uint32_t)((RcBase != VPA_OK) || (Base.HeaderEndBits != Fh.HeaderEndBits) ||
                                     (Base.FrameWidth != Fh.FrameWidth) || (Base.Tile.TileCols != Fh.Tile.TileCols) ||
                                     (Base.Tile.TileRows != Fh.Tile.TileRows)), 1u);
    snprintf (Name, sizeof (Name), "av1-layer-%s", K->Name);
    if (!Ok) {
      printf ("INFO  %s: %s, the old probe reported %s\n", Name, K->Stream, K->OldError);
    }
    Expect (Name, Ok);
  }
}

static void
TestAv1VectorHeader (void)
{
  unsigned S;

  for (S = 0u; S < VDVA1_SEGMENT_COUNT; S++) {
    const VDVA1_SEGMENT *Seg = &k_vdva1_segments[S];
    VPA_IVF Head;
    VPA_IVF_FRAME Frames[VPA_MD5_TEXT_MAX_ENTRIES];
    VPA_SEQ_HEADER Seq;
    VPA_REF_STATE Refs;
    uint32_t Count = 0u;
    uint32_t Display = 0u;
    uint32_t Grain = 0u;
    uint32_t U;
    uint32_t I;
    int HaveSeq = 0;
    int Ok = 1;
    int Rc;

    g_why[0] = '\0';
    memset (&Head, 0, sizeof (Head));
    memset (&Seq, 0, sizeof (Seq));
    VpaRefStateInit (&Refs);
    Rc = VpaIvfParseFrames (Seg->Ivf, Seg->IvfBytes, &Head, Frames,
                            VPA_MD5_TEXT_MAX_ENTRIES, &Count);
    Ok = Ok && ExpectU32 ("vector ivf rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("vector ivf units", Count, Seg->FrameCount);
    Ok = Ok && ExpectU32 ("vector ivf width", Head.Width, Seg->Width);
    Ok = Ok && ExpectU32 ("vector ivf height", Head.Height, Seg->Height);
    for (U = 0u; (U < Count) && (Ok != 0); U++) {
      size_t Pos = 0u;
      size_t Next = 0u;
      VPA_OBU Obu;
      VPA_FRAME_HEADER Fh;
      VPA_TILE_GROUP Tg;
      VPA_DXVA Dx;
      int Pending = 0;

      Ok = Ok && ExpectU32 ("vector unit bytes", Frames[U].Bytes, Seg->UnitBytes[U]);
      memset (&Fh, 0, sizeof (Fh));
      while (Pos < Frames[U].Bytes) {
        Rc = VpaObuNext (Frames[U].Data, Frames[U].Bytes, Pos, &Obu, &Next);
        if (Rc != VPA_OK) {
          Why ("unit %u obu at %u: rc %d field %s", (unsigned)U, (unsigned)Pos, Rc,
               Obu.Err.Field);
          Ok = 0;
          break;
        }
        if (Obu.Skip != 0u) {
          Pos = Next;
          continue;
        }
        if (Obu.Type == VPA_OBU_SEQUENCE_HEADER) {
          Rc = VpaSeqHeaderFromObu (&Obu, &Seq);
          if (Rc != VPA_OK) {
            Why ("unit %u sequence header: rc %d field %s", (unsigned)U, Rc, Seq.Err.Field);
            Ok = 0;
            break;
          }
          HaveSeq = 1;
        } else if ((Obu.Type == VPA_OBU_FRAME) || (Obu.Type == VPA_OBU_FRAME_HEADER)) {
          int Existing = 0;

          Rc = VpaFrameHeaderParse (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
          if (Rc != VPA_OK) {
            Why ("unit %u header: rc %d field %s", (unsigned)U, Rc, Fh.Err.Field);
            Ok = 0;
            break;
          }
          if (Fh.ShowExistingFrame != 0u) {
            Rc = VpaShowExistingParse (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
            if (Rc != VPA_OK) {
              Why ("unit %u show_existing: rc %d field %s", (unsigned)U, Rc, Fh.Err.Field);
              Ok = 0;
              break;
            }
            Rc = VpaFrameBuild (&Seq, &Fh, NULL, 0u, &Refs, &Dx);
            Existing = 1;
          } else {
            Rc = VpaFrameHeaderParseRest (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
            if (Rc != VPA_OK) {
              Why ("unit %u header tail: rc %d field %s", (unsigned)U, Rc, Fh.Err.Field);
              Ok = 0;
              break;
            }
            if (Obu.Type == VPA_OBU_FRAME) {
              Rc = VpaTileGroupFromFrameObu (&Obu, &Fh, &Tg);
              if (Rc == VPA_OK) {
                Rc = VpaFrameBuild (&Seq, &Fh, &Tg, 0u, &Refs, &Dx);
              }
            } else {
              Pending = 1;
              Pos = Next;
              continue;
            }
          }
          if (Rc != VPA_OK) {
            Why ("unit %u build: rc %d field %s", (unsigned)U, Rc, Dx.Err.Field);
            Ok = 0;
            break;
          }
          if ((Existing == 0) && (Ok != 0)) {
            Ok = Av1GrainDxvaCheck (Seg, &Fh, &Dx.Pic, (Grain == 0u) ? 1u : 0u);
          }
          if (Fh.FilmGrain.ApplyGrain != 0u) {
            Grain = 1u;
          }
          if ((Existing != 0) || (Fh.ShowFrame != 0u)) {
            Display++;
          }
        } else if (Obu.Type == VPA_OBU_TILE_GROUP) {
          if (Pending == 0) {
            Why ("unit %u tile group without header", (unsigned)U);
            Ok = 0;
            break;
          }
          Rc = VpaTileGroupFromObu (&Obu, &Fh, &Tg);
          if (Rc == VPA_OK) {
            Rc = VpaFrameBuild (&Seq, &Fh, &Tg, 0u, &Refs, &Dx);
          }
          if (Rc != VPA_OK) {
            Why ("unit %u tile group/build: rc %d field %s", (unsigned)U, Rc, Dx.Err.Field);
            Ok = 0;
            break;
          }
          if (Ok != 0) {
            Ok = Av1GrainDxvaCheck (Seg, &Fh, &Dx.Pic, (Grain == 0u) ? 1u : 0u);
          }
          if (Fh.FilmGrain.ApplyGrain != 0u) {
            Grain = 1u;
          }
          if (Fh.ShowFrame != 0u) {
            Display++;
          }
          Pending = 0;
        }
        Pos = Next;
      }
      if (Pending != 0) {
        Why ("unit %u has a frame header without a tile group", (unsigned)U);
        Ok = 0;
      }
    }
    Ok = Ok && ExpectU32 ("vector sequence header", (uint32_t)HaveSeq, 1u);
    Ok = Ok && ExpectU32 ("vector bit depth", Seq.BitDepth, Seg->BitDepth);
    Ok = Ok && ExpectU32 ("vector display", Display, Seg->DisplayCount);
    Ok = Ok && ExpectU32 ("vector grain", Grain, Seg->FilmGrain);
    for (I = 0u; (I < Seg->DisplayCount) && (Ok != 0); I++) {
      uint32_t J;
      size_t Len = strlen (Seg->Md5[I]);

      Ok = Ok && ExpectU32 ("vector md5 length", (uint32_t)Len, 32u);
      for (J = 0u; (J < Len) && (Ok != 0); J++) {
        if (VpaHexValue (Seg->Md5[I][J]) < 0) {
          Why ("md5 %u has a non-hex character at %u", (unsigned)I, (unsigned)J);
          Ok = 0;
        }
      }
    }
    if (Ok == 0) {
      printf ("TEST av1-vector-header-%s FAIL  %s\n", Seg->Name, g_why);
      g_fail++;
    } else {
      printf ("TEST av1-vector-header-%s PASS\n", Seg->Name);
      g_pass++;
    }
  }
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunAv1 (void)
{
  TestAv1Md5Vectors ();
  TestAv1Ivf ();
  TestAv1Obu ();
  TestAv1RefState ();
  TestAv1DxvaScaled ();
  TestAv1ExpShear ();
  TestAv1ExpRewrite ();
  TestAv1DxvaBoundary ();
  TestAv1ObuFrameMd5 ();
  TestAv1Md5Text ();
  TestAv1RealVectors ();
  TestAv1ObuNextLen ();
  TestAv1WalkUnits ();
  TestAv1LayerHeaders ();
  TestAv1VectorHeader ();
}

/*
 * gpu-win/mesa/tests/vdecprobe/vdecvecgen_vp9.h：vdecvecgen -vp9 的 VP9 向量生成（一致性码流管线）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-VDEC
 *
 * 向量来源是 libvpx v1.17.0 的一致性码流（经维护者批准下载，来源 URL、清单与逐项字节数见
 * 下载目录的 SOURCE.txt）。不用本机的编码器生成：系统的 VPX 编码器 CLSID_CMSVPXEncoderMFT
 * 生成的码流里 6/14 帧的非压缩头把 first_partition_size 声明得小于规范所需（压缩头实际越过
 * 声明的范围），寄存器库按规范核对这一项并拒绝，码流在开发板上用不了——vdecvecgen_vp9.h
 * 因此只有解码管线，没有编码路径（编码器路径的做法在 git 历史里）。
 *
 * 管线：
 *   1. 读 .webm 并用 vdecprobe_webm.h 做最小 WebM/Matroska 拆包（探针的 -vp9 -file 用同一份）：
 *      EBML 头、Segment、Tracks（轨道号、类型、CodecID）、Cluster 的 SimpleBlock（轨道号、
 *      时间戳、标志、无 lacing 的单帧）。只够拆这几个测试流的结构，不写通用容器库；块按
 *      时间序（对选中的三段即文件序）取出该轨道全部帧。
 *   2. 每帧按 VP9 规范拆超帧（vdecprobe_vp9.h 的 Vpp9SplitSuperframe），解析非压缩头
 *      （Vpp9ParseHeader，参考槽尺寸按刷新掩码跨帧维护），记下 profile、帧类型、show 标志、
 *      显示序号与 tile 列数。
 *   3. 参照由解码器 CLSID_MSVPxDecoder（MSVP9DEC.dll）解出：profile 0 为 NV12、profile 2 为
 *      P010，按显示顺序取输出。
 *   4. 两个参照锚：
 *        a. 与 libvpx 的逐帧 MD5 清单（与码流同目录的 <名字>.webm.md5，每个显示帧一行、按
 *           显示顺序排，名字里带尺寸）核对。8 位把 NV12 的 UV 拆开成 I420 后按 Y、U、V
 *           三个平面算 MD5；10 位把 P010 的样本右移 6 位截成 10 位值、按 16 位小端排成 I420
 *           再算（libvpx 高位深清单是 16 位样本的 I420，值不带 <<6）。全帧用同一换算、逐帧
 *           全对锚才成立；不成立时写出试过的换算与两边首帧的对照字节，退回只按 CRC32 锚出
 *           向量（不作为停下条件，生成的头文件里写明）。
 *        b. 每个显示帧对裁剪后的 Y 平面与 UV 平面依次算 CRC32（多项式 0xEDB88320；10 位按
 *           P010 的 16 位小端字节），写进向量头。
 *      逐宏块比源图样（VpgVecLumaDiff）对一致性码流不适用——码流内容不是源图样，这一步从
 *      管线里去掉；参照锚是「libvpx 逐帧 MD5 + 系统解码器 CRC32」。
 *
 * .webm 与 .webm.md5 在 ext-src 下的 VDV_VP9_VECTOR_SUBDIR（核准的下载目录），清单、来源 URL 与逐项
 * 字节数见同目录的 SOURCE.txt。ext-src 是维护者本机放第三方参考资料的目录，不随仓库发布
 * （docs/external/ext-src.md）：根目录取环境变量 RK3588GPU_EXT_SRC，没设时是 ..\ext-src（在仓库根运行，
 * 即仓库旁边的 ext-src）。向量只在能访问该目录的电脑上生成（MF 的 H.264 向量同样依赖本机的系统
 * 编码器）。目录不进生成的头文件。生成的头文件只含数据与生成命令、来源、工具版本，不含时间，
 * 连续运行两次生成的内容相同。追加 -save-ref <目录> 时另把全部参照显示帧写成与
 * vdecprobe -save 相同的 NV12/P010 文件，文件名按解码序号；该参数不改变向量头。
 */

#ifndef VDECVECGEN_VP9_H
#define VDECVECGEN_VP9_H

#include "vdecprobe_vp9.h"
#include "vdecprobe_webm.h"

/* CLSID_MSVPxDecoder 只在 mfidl.h 里声明符号，按头文件里 EXTERN_GUID 的值写出，避免多链导入库。 */
static const CLSID k_clsidVp9Decoder = {
  0xe3aaf548, 0xc9a4, 0x4c6e, { 0x23, 0x4d, 0x5a, 0xda, 0x37, 0x4b, 0x00, 0x00 }
};

#define VDV_VP9_VECTOR_SUBDIR "libvpx-vectors" /* ext-src 下核准的下载目录（SOURCE.txt） */
#define VDV_VP9_MAX_FRAMES VDV_WEBM_MAX_FRAMES /* 帧数上界与 WebM 拆包头共用同一取值 */
#define VDV_VP9_MD5_XFORMS 3u         /* 10 位 MD5 的候选换算个数（8 位只有第 0 个） */
#define VDV_VP9_HIDDEN     0xFFFFFFFFu /* DisplayIndex：这一帧没有显示输出 */

/* 一段的码流与清单文件名（在 ext-src 的 VDV_VP9_VECTOR_SUBDIR 下）；Profile 是码流的 profile，决定解码器
 * 输出 NV12 还是 P010，并与解出的头核对。段名按码流名起（vp9-conf-<名字>）。 */
typedef struct {
  const char *Name;
  const char *StreamFile;
  const char *Md5File;
  uint32_t    Profile;
} VDV_VP9_CONFIG;

/* 段里的一帧在解码顺序里；Data 指向 webm 文件缓冲，不单独分配。 */
typedef struct {
  const uint8_t *Data;
  uint32_t       Bytes;
  uint32_t       Width;
  uint32_t       Height;
  uint32_t       Profile;
  uint32_t       FrameType;     /* VPP9_KEY_FRAME 或 VPP9_INTER_FRAME；show_existing 帧为 0 */
  uint32_t       ShowFrame;
  uint32_t       ShowExisting;
  uint32_t       DisplayIndex;  /* 显示顺序的序号；隐藏帧为 VDV_VP9_HIDDEN */
  uint32_t       Crc32;         /* 显示帧的参照 CRC32；隐藏帧为 0 */
  uint32_t       Log2TileCols;
} VDV_VP9_FRAME;

/* 一段：写进向量头的结构（与生成的头文件里同名同字段）。 */
typedef struct {
  const char          *Name;
  uint32_t             Width;
  uint32_t             Height;
  uint32_t             Profile;
  uint32_t             FrameCount;   /* 解码顺序的帧数 */
  uint32_t             DisplayCount; /* 显示帧数，等于参照 CRC 的条数 */
  const VDV_VP9_FRAME *Frames;       /* 解码顺序 */
} VDV_VP9_SEGMENT;

/* libvpx 的逐帧 MD5 清单（.webm.md5，每行 md5 与带尺寸的文件名）。 */
typedef struct {
  uint8_t  Digest[VDV_VP9_MAX_FRAMES][16];
  uint32_t Width[VDV_VP9_MAX_FRAMES];   /* 从清单行的名字里取的尺寸，用来核对 */
  uint32_t Height[VDV_VP9_MAX_FRAMES];
  uint32_t Count;
} VDV_VP9_MDLIST;

/* WebM/Matroska 最小拆包的结构与函数在 vdecprobe_webm.h（探针的 -vp9 -file 共用）。 */

/* MD5 锚的核对结论。 */
typedef struct {
  int      Ok;         /* 全帧核对通过 */
  unsigned Xform;      /* 成立的换算下标（k_md5Xform 表） */
  unsigned Mode;       /* 0 清单是解码顺序的全部帧；1 清单只有显示帧 */
  uint32_t Matched;    /* 对上的帧数 */
} VDV_VP9_ANCHOR;

/* 一段的生成状态。 */
typedef struct {
  const VDV_VP9_CONFIG *Cfg;
  VDV_WEBM      Webm;                  /* 文件字节与拆出的帧 */
  VDV_VP9_FRAME Frames[VDV_VP9_MAX_FRAMES];
  uint32_t      FrameCount;
  uint32_t      DisplayCount;
  VPP9_SLOTS    Slots;
  VDV_VP9_MDLIST Md5;
  VDV_VP9_ANCHOR Anchor;
} VDV_VP9_WORK;

/* ---- MD5（RFC 1321）----------------------------------------------------------------------------------------------- */

typedef struct {
  uint32_t State[4];
  uint64_t Bits;       /* 已处理的总位数 */
  uint8_t  Buf[64];
  uint32_t BufBytes;
} VDV_MD5;

static void
Md5Init (VDV_MD5 *M)
{
  M->State[0] = 0x67452301u;
  M->State[1] = 0xEFCDAB89u;
  M->State[2] = 0x98BADCFEu;
  M->State[3] = 0x10325476u;
  M->Bits     = 0u;
  M->BufBytes = 0u;
}

static uint32_t
Md5Rot (uint32_t V, unsigned S)
{
  return (V << S) | (V >> (32u - S));
}

/* 四轮各自的 f(b,c,d)：F、G、H、I（RFC 1321）。 */
static uint32_t
Md5F (unsigned Round, uint32_t B, uint32_t C, uint32_t D)
{
  if (Round == 0u) {
    return (B & C) | (~B & D);
  }
  if (Round == 1u) {
    return (B & D) | (C & ~D);
  }
  if (Round == 2u) {
    return B ^ C ^ D;
  }
  return C ^ (B | ~D);
}

static void
Md5Transform (uint32_t State[4], const uint8_t Block[64])
{
  uint32_t X[16];
  uint32_t A = State[0];
  uint32_t B = State[1];
  uint32_t C = State[2];
  uint32_t D = State[3];
  unsigned I;

  for (I = 0u; I < 16u; I++) {
    X[I] = (uint32_t)Block[I * 4u] |
           ((uint32_t)Block[I * 4u + 1u] << 8) |
           ((uint32_t)Block[I * 4u + 2u] << 16) |
           ((uint32_t)Block[I * 4u + 3u] << 24);
  }
  /*
   * 四轮各 16 步（RFC 1321）。每一步是 a = b + ((a + f(b,c,d) + 消息字 + 常数) <<< s)，
   * 步做完后寄存器名轮转（a←d←c←b←a）；四轮依次做完，不按步交错。第一遍的消息字是
   * X[i]，第 2～4 轮各自成表；移位按 (步内序号 mod 4)。
   */
  static const unsigned S1[4] = { 7u, 12u, 17u, 22u };
  static const unsigned S2[4] = { 5u, 9u, 14u, 20u };
  static const unsigned S3[4] = { 4u, 11u, 16u, 23u };
  static const unsigned S4[4] = { 6u, 10u, 15u, 21u };
  static const unsigned K2[16] = { 1u, 6u, 11u, 0u, 5u, 10u, 15u, 4u, 9u, 14u, 3u, 8u, 13u, 2u, 7u, 12u };
  static const unsigned K3[16] = { 5u, 8u, 11u, 14u, 1u, 4u, 7u, 10u, 13u, 0u, 3u, 6u, 9u, 12u, 15u, 2u };
  static const unsigned K4[16] = { 0u, 7u, 14u, 5u, 12u, 3u, 10u, 1u, 8u, 15u, 6u, 13u, 4u, 11u, 2u, 9u };
  static const uint32_t K[64] = {
    0xD76AA478u, 0xE8C7B756u, 0x242070DBu, 0xC1BDCEEEu, 0xF57C0FAFu, 0x4787C62Au, 0xA8304613u, 0xFD469501u,
    0x698098D8u, 0x8B44F7AFu, 0xFFFF5BB1u, 0x895CD7BEu, 0x6B901122u, 0xFD987193u, 0xA679438Eu, 0x49B40821u,
    0xF61E2562u, 0xC040B340u, 0x265E5A51u, 0xE9B6C7AAu, 0xD62F105Du, 0x02441453u, 0xD8A1E681u, 0xE7D3FBC8u,
    0x21E1CDE6u, 0xC33707D6u, 0xF4D50D87u, 0x455A14EDu, 0xA9E3E905u, 0xFCEFA3F8u, 0x676F02D9u, 0x8D2A4C8Au,
    0xFFFA3942u, 0x8771F681u, 0x6D9D6122u, 0xFDE5380Cu, 0xA4BEEA44u, 0x4BDECFA9u, 0xF6BB4B60u, 0xBEBFBC70u,
    0x289B7EC6u, 0xEAA127FAu, 0xD4EF3085u, 0x04881D05u, 0xD9D4D039u, 0xE6DB99E5u, 0x1FA27CF8u, 0xC4AC5665u,
    0xF4292244u, 0x432AFF97u, 0xAB9423A7u, 0xFC93A039u, 0x655B59C3u, 0x8F0CCC92u, 0xFFEFF47Du, 0x85845DD1u,
    0x6FA87E4Fu, 0xFE2CE6E0u, 0xA3014314u, 0x4E0811A1u, 0xF7537E82u, 0xBD3AF235u, 0x2AD7D2BBu, 0xEB86D391u
  };
  for (I = 0u; I < 16u; I++) {
    A = (B + Md5Rot (A + Md5F (0u, B, C, D) + X[I] + K[I], S1[I & 3u]));
    {
      uint32_t Tmp = A;   /* (A,B,C,D) ← (D,A,B,C) */
      A = D; D = C; C = B; B = Tmp;
    }
  }
  for (I = 0u; I < 16u; I++) {
    A = (B + Md5Rot (A + Md5F (1u, B, C, D) + X[K2[I]] + K[16u + I], S2[I & 3u]));
    {
      uint32_t Tmp = A;
      A = D; D = C; C = B; B = Tmp;
    }
  }
  for (I = 0u; I < 16u; I++) {
    A = (B + Md5Rot (A + Md5F (2u, B, C, D) + X[K3[I]] + K[32u + I], S3[I & 3u]));
    {
      uint32_t Tmp = A;
      A = D; D = C; C = B; B = Tmp;
    }
  }
  for (I = 0u; I < 16u; I++) {
    A = (B + Md5Rot (A + Md5F (3u, B, C, D) + X[K4[I]] + K[48u + I], S4[I & 3u]));
    {
      uint32_t Tmp = A;
      A = D; D = C; C = B; B = Tmp;
    }
  }
  State[0] += A;
  State[1] += B;
  State[2] += C;
  State[3] += D;
}

static void
Md5Update (VDV_MD5 *M, const uint8_t *Data, size_t Bytes)
{
  uint32_t Take;

  M->Bits += (uint64_t)Bytes * 8u;
  while (Bytes > 0u) {
    Take = 64u - M->BufBytes;
    if ((size_t)Take > Bytes) {
      Take = (uint32_t)Bytes;
    }
    memcpy (M->Buf + M->BufBytes, Data, Take);
    M->BufBytes += Take;
    Data += Take;
    Bytes -= Take;
    if (M->BufBytes == 64u) {
      Md5Transform (M->State, M->Buf);
      M->BufBytes = 0u;
    }
  }
}

static void
Md5Final (VDV_MD5 *M, uint8_t Digest[16])
{
  uint8_t  Pad[72];
  uint32_t PadBytes;
  unsigned I;
  uint64_t Bits = M->Bits;

  PadBytes = (M->BufBytes < 56u) ? (56u - M->BufBytes) : (120u - M->BufBytes);
  memset (Pad, 0, sizeof (Pad));
  Pad[0] = 0x80u;
  for (I = 0u; I < 8u; I++) {
    Pad[PadBytes + I] = (uint8_t)(Bits >> (I * 8u)); /* 长度按小端 8 字节 */
  }
  Md5Update (M, Pad, (size_t)PadBytes + 8u);
  for (I = 0u; I < 4u; I++) {
    Digest[I * 4u]      = (uint8_t)(M->State[I]);
    Digest[I * 4u + 1u] = (uint8_t)(M->State[I] >> 8);
    Digest[I * 4u + 2u] = (uint8_t)(M->State[I] >> 16);
    Digest[I * 4u + 3u] = (uint8_t)(M->State[I] >> 24);
  }
}

static void
Md5Hex (const uint8_t Digest[16], char Out[33])
{
  static const char Hex[] = "0123456789abcdef";
  unsigned I;

  for (I = 0u; I < 16u; I++) {
    Out[I * 2u]      = Hex[Digest[I] >> 4];
    Out[I * 2u + 1u] = Hex[Digest[I] & 15u];
  }
  Out[32] = '\0';
}

/* ---- 读文件 -------------------------------------------------------------------------------------------------------- */

/* 读整个文件并拆包；成功时 W 里是该轨道按时间序的全部帧。 */
static int
Vp9LoadWebm (VDV_VP9_WORK *W, const char *Path)
{
  FILE *F;
  long Len;

  memset (&W->Webm, 0, sizeof (W->Webm));
  F = fopen (Path, "rb");
  if (F == NULL) {
    printf ("vdecvecgen: %s: cannot open %s\n", W->Cfg->Name, Path);
    return 0;
  }
  (void)fseek (F, 0, SEEK_END);
  Len = ftell (F);
  (void)fseek (F, 0, SEEK_SET);
  if ((Len <= 0) || ((unsigned long)Len > 0x7FFFFFFFu)) {
    printf ("vdecvecgen: %s: bad size %ld for %s\n", W->Cfg->Name, Len, Path);
    (void)fclose (F);
    return 0;
  }
  W->Webm.Data = (uint8_t *)malloc ((size_t)Len);
  if (W->Webm.Data == NULL) {
    printf ("vdecvecgen: %s: out of memory for %s\n", W->Cfg->Name, Path);
    (void)fclose (F);
    return 0;
  }
  if (fread (W->Webm.Data, 1u, (size_t)Len, F) != (size_t)Len) {
    printf ("vdecvecgen: %s: cannot read %s\n", W->Cfg->Name, Path);
    (void)fclose (F);
    return 0;
  }
  (void)fclose (F);
  W->Webm.Bytes = (size_t)Len;

  if (VdwWebmParse (&W->Webm, "vdecvecgen") == 0) {
    return 0;
  }
  if (W->Webm.FrameCount == 0u) {
    printf ("vdecvecgen: %s: no frame for track %u in %s\n", W->Cfg->Name,
            (unsigned)W->Webm.Track, Path);
    return 0;
  }
  printf ("vdecvecgen: %s: %s: %u byte(s), track %u, %u frame(s)\n", W->Cfg->Name, Path,
          (unsigned)W->Webm.Bytes, (unsigned)W->Webm.Track, (unsigned)W->Webm.FrameCount);
  return 1;
}

static void
Vp9FreeWork (VDV_VP9_WORK *W)
{
  VdwWebmFree (&W->Webm);
  free (W->Webm.Data);
  memset (&W->Webm, 0, sizeof (W->Webm));
  W->FrameCount   = 0u;
  W->DisplayCount = 0u;
}

/* ---- 逐帧解析：拆超帧、记元数据 -------------------------------------------------------------------------------------- */

/*
 * 把拆包出的每块记成段的元数据：按 VP9 规范拆超帧（这三段里个别块是两帧一组的超帧），解析
 * 非压缩头记下帧类型、show 标志与 tile 列数，参考槽尺寸按刷新掩码跨帧维护。出错时打印并
 * 返回 0。
 */
static int
Vp9SinkFrame (VDV_VP9_WORK *W, const uint8_t *Data, uint32_t Bytes)
{
  VDV_VP9_FRAME *F;
  VPP9_SUPERFRAME Sf;
  VPP9_HEADER H;
  uint32_t I;
  uint32_t S;

  if (W->FrameCount >= VDV_VP9_MAX_FRAMES) {
    printf ("vdecvecgen: %s: more than %u frame(s) in the stream\n",
            W->Cfg->Name, (unsigned)VDV_VP9_MAX_FRAMES);
    return 0;
  }
  if (Vpp9SplitSuperframe (Data, Bytes, &Sf) != VPP9_OK) {
    printf ("vdecvecgen: %s: webm block: superframe split failed at %s\n",
            W->Cfg->Name, (Sf.ErrField != NULL) ? Sf.ErrField : "?");
    return 0;
  }
  for (I = 0u; I < Sf.FrameCount; I++) {
    const uint8_t *Fd = Data + Sf.Offset[I];

    if (W->FrameCount >= VDV_VP9_MAX_FRAMES) {
      printf ("vdecvecgen: %s: more than %u frame(s) in the stream\n",
              W->Cfg->Name, (unsigned)VDV_VP9_MAX_FRAMES);
      return 0;
    }
    F = &W->Frames[W->FrameCount];
    memset (F, 0, sizeof (*F));
    F->Data  = Fd;
    F->Bytes = Sf.Bytes[I];
    if (Vpp9ParseHeader (Fd, Sf.Bytes[I], &W->Slots, &H) != VPP9_OK) {
      printf ("vdecvecgen: %s: frame %u: parse failed at %s\n",
              W->Cfg->Name, (unsigned)W->FrameCount, (H.ErrField != NULL) ? H.ErrField : "?");
      return 0;
    }
    F->Width        = H.Width;
    F->Height       = H.Height;
    F->Profile      = H.Profile;
    F->FrameType    = (H.ShowExisting != 0u) ? 0u : H.FrameType;
    F->ShowFrame    = (H.ShowExisting != 0u) ? 1u : H.ShowFrame;
    F->ShowExisting = H.ShowExisting;
    F->Log2TileCols = H.Log2TileCols;
    F->DisplayIndex = VDV_VP9_HIDDEN;
    W->FrameCount++;
    if ((F->ShowFrame != 0u) || (F->ShowExisting != 0u)) {
      W->DisplayCount++;
    }
    for (S = 0u; S < 8u; S++) {
      if ((H.RefreshFrameFlags & (1u << S)) != 0u) {
        W->Slots.Width[S]  = H.Width;
        W->Slots.Height[S] = H.Height;
      }
    }
  }
  return 1;
}

/* 拆包出的每块交给 Vp9SinkFrame。 */
static int
Vp9ParseStream (VDV_VP9_WORK *W)
{
  uint32_t I;

  for (I = 0u; I < W->Webm.FrameCount; I++) {
    if (Vp9SinkFrame (W, W->Webm.Frame[I], W->Webm.FrameBytes[I]) == 0) {
      return 0;
    }
  }
  return 1;
}

/* ---- libvpx 的逐帧 MD5 清单 ---------------------------------------------------------------------------------------- */

static unsigned
HexNibble (char C)
{
  if ((C >= '0') && (C <= '9')) {
    return (unsigned)(C - '0');
  }
  if ((C >= 'a') && (C <= 'f')) {
    return (unsigned)(C - 'a') + 10u;
  }
  if ((C >= 'A') && (C <= 'F')) {
    return (unsigned)(C - 'A') + 10u;
  }
  return 16u;
}

/*
 * 清单行形如 "<32 个十六进制字符>  <名字>"，名字里带尺寸与序号，形如
 * "<码流名>-<宽>x<高>-<序号>.i420"。宽高取 .i420 前的 "序号-宽x高" 段（名字里可能有别的
 * 数字段，例如 vp90-2-02-size-66x66-66x66-0001.i420 的宽高是最后一个 66x66）。
 */
static int
Vp9ParseMd5 (VDV_VP9_WORK *W, const char *Path)
{
  FILE *F;
  char Line[512];

  memset (&W->Md5, 0, sizeof (W->Md5));
  F = fopen (Path, "rb");
  if (F == NULL) {
    printf ("vdecvecgen: %s: cannot open %s\n", W->Cfg->Name, Path);
    return 0;
  }
  while (fgets (Line, (int)sizeof (Line), F) != NULL) {
    unsigned I;
    uint8_t Digest[16];
    int Ok = 1;

    for (I = 0u; I < 16u; I++) {
      unsigned Hi = HexNibble (Line[I * 2u]);
      unsigned Lo = HexNibble (Line[I * 2u + 1u]);

      if ((Hi >= 16u) || (Lo >= 16u)) {
        Ok = 0;
        break;
      }
      Digest[I] = (uint8_t)((Hi << 4) | Lo);
    }
    if (Ok == 0) {
      continue;   /* 空行或别的行 */
    }
    /* 名字里最后的 "-<宽>x<高>-<序号>.i420"。 */
    {
      char *Tail = strstr (Line, ".i420");
      char *Ord;      /* 序号段的起点 */
      char *Seg;      /* "宽x高" 段的起点 */
      char *X = NULL;
      char *P;
      uint32_t Wv = 0u;
      uint32_t Hv = 0u;

      if (Tail == NULL) {
        continue;
      }
      /* 序号：Tail 前面的数字段。 */
      Ord = Tail;
      while ((Ord > Line) && (Ord[-1] >= '0') && (Ord[-1] <= '9')) {
        Ord--;
      }
      if ((Ord == Line) || (Ord[-1] != '-')) {
        continue;
      }
      /* "宽x高" 段在序号的 '-' 之前，往前扫到上一个 '-'。 */
      Seg = Ord - 1;
      while ((Seg > Line) && (Seg[-1] != '-')) {
        Seg--;
      }
      if (Seg == Line) {
        continue;
      }
      for (P = Seg; P < Ord - 1; P++) {
        if (*P == 'x') {
          X = P;
          break;
        }
      }
      if (X == NULL) {
        continue;
      }
      for (P = Seg; P < X; P++) {
        if ((*P < '0') || (*P > '9')) {
          Ok = 0;
          break;
        }
        Wv = Wv * 10u + (uint32_t)(*P - '0');
      }
      for (P = X + 1; P < Ord - 1; P++) {
        if ((*P < '0') || (*P > '9')) {
          Ok = 0;
          break;
        }
        Hv = Hv * 10u + (uint32_t)(*P - '0');
      }
      if ((Ok == 0) || (Wv == 0u) || (Hv == 0u) || (W->Md5.Count >= VDV_VP9_MAX_FRAMES)) {
        continue;
      }
      memcpy (W->Md5.Digest[W->Md5.Count], Digest, 16u);
      W->Md5.Width[W->Md5.Count]  = Wv;
      W->Md5.Height[W->Md5.Count] = Hv;
      W->Md5.Count++;
    }
  }
  (void)fclose (F);
  if (W->Md5.Count == 0u) {
    printf ("vdecvecgen: %s: no md5 entry parsed from %s\n", W->Cfg->Name, Path);
    return 0;
  }
  return 1;
}

/* ---- 参照解码 ------------------------------------------------------------------------------------------------------ */

/* 异步 MFT 要走事件生成器驱动，本程序只按同步 MFT 的 ProcessInput/ProcessOutput 用。 */
static HRESULT
Vp9CheckSync (IMFTransform *T, const char *What)
{
  IMFAttributes *Attr = NULL;
  HRESULT Hr;

  Hr = T->lpVtbl->GetAttributes (T, &Attr);
  if (FAILED (Hr) || (Attr == NULL)) {
    return S_OK;  /* 没有属性表：按同步 MFT 用 */
  }
  {
    UINT32 Async = 0u;
    if (SUCCEEDED (Attr->lpVtbl->GetUINT32 (Attr, &MF_TRANSFORM_ASYNC, &Async)) && (Async != 0u)) {
      printf ("vdecvecgen: %s MFT is async (MF_TRANSFORM_ASYNC); this generator drives synchronous MFTs only\n",
              What);
      Hr = E_FAIL;
    } else {
      Hr = S_OK;
    }
  }
  Attr->lpVtbl->Release (Attr);
  return Hr;
}

/* 解码器的输入 VP90 与输出 NV12/P010；自己拼的输出类型不接受时，用解码器给出的第一个
 * 同子类型的可用类型。 */
static HRESULT
Vp9SetDecoderTypes (IMFTransform *Dec, uint32_t Width, uint32_t Height, const GUID *OutSubtype)
{
  IMFMediaType *In = NULL;
  IMFMediaType *Out = NULL;
  HRESULT Hr;
  unsigned I;

  Hr = MakeVideoType (&In, &MFVideoFormat_VP90, Width, Height);
  if (FAILED (Hr)) {
    return Hr;
  }
  Hr = Dec->lpVtbl->SetInputType (Dec, 0u, In, 0u);
  In->lpVtbl->Release (In);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: decoder SetInputType(VP90) failed 0x%08lx\n", (unsigned long)Hr);
    return Hr;
  }
  Hr = MakeVideoType (&Out, OutSubtype, Width, Height);
  if (SUCCEEDED (Hr)) {
    Hr = Dec->lpVtbl->SetOutputType (Dec, 0u, Out, 0u);
    Out->lpVtbl->Release (Out);
  }
  if (FAILED (Hr)) {
    for (I = 0u; I < 16u; I++) {
      GUID Got;
      IMFMediaType *Avail = NULL;
      if (FAILED (Dec->lpVtbl->GetOutputAvailableType (Dec, 0u, I, &Avail))) {
        break;
      }
      if (SUCCEEDED (Avail->lpVtbl->GetGUID (Avail, &MF_MT_SUBTYPE, &Got)) &&
          (IsEqualGUID (&Got, OutSubtype) != 0)) {
        HRESULT Set = Dec->lpVtbl->SetOutputType (Dec, 0u, Avail, 0u);
        Avail->lpVtbl->Release (Avail);
        if (SUCCEEDED (Set)) {
          Hr = Set;
          break;
        }
      } else {
        Avail->lpVtbl->Release (Avail);
      }
    }
  }
  if (FAILED (Hr)) {
    printf ("vdecvecgen: decoder SetOutputType failed 0x%08lx\n", (unsigned long)Hr);
  }
  return Hr;
}

/* 参照解码收到的显示帧（显示顺序）：CRC32 与各候选换算的 MD5。 */
typedef struct {
  uint32_t  Width;
  uint32_t  Height;
  uint32_t  BitDepth;      /* 8（NV12）或 10（P010） */
  uint32_t  Count;
  uint32_t  Cap;
  uint32_t *Crc;           /* Cap 个 */
  uint8_t  *Md5;           /* Cap × VDV_VP9_MD5_XFORMS × 16 */
  uint8_t  *Work;          /* I420 重组的工作缓冲 */
  size_t    WorkBytes;
  uint8_t   FirstY[16];    /* 首帧 Y 平面的前 16 字节（对不上时的对照输出） */
  int       HaveFirstY;
  const VDV_VP9_WORK *Segment; /* 显示序号换回解码序号的段元数据 */
  const char *SaveDir;         /* 非空时把每个显示帧按 -save 的排法写进该目录 */
} VDV_VP9_REF;

/*
 * MD5 的样本换算。libvpx 的 8 位清单是 I420 字节原样；高位深清单是 16 位样本的 I420，值不
 * 带 <<6（0～1023），而 P010 的样本是 10 位值 <<6——10 位按三个候选逐个试，全部帧用同一
 * 换算全对锚才成立。Shift 是样本值右移的位数；Out16 为 0 时输出 8 位字节。
 */
typedef struct {
  const char *Name;
  int         Out16;
  unsigned    Shift;
} VDV_VP9_MD5XFORM;

static const VDV_VP9_MD5XFORM k_md5Xform8[1] = {
  { "i420 bytes as-is", 0, 0u },
};

static const VDV_VP9_MD5XFORM k_md5Xform10[3] = {
  { "p010>>6 as uint16-le (libvpx 10-bit i42016)", 1, 6u },
  { "p010 bytes as-is (<<6)",                      1, 0u },
  { "p010>>8 as uint8",                            0, 8u },
};

/* 把一个参照显示帧写成与 vdecprobe -save 相同的文件：文件名使用解码序号，不是显示序号。 */
static int
Vp9SaveRefSample (const VDV_VP9_REF *Ref, const uint8_t *Base, LONG Pitch, uint32_t AlignedHeight)
{
  const VDV_VP9_WORK *W = Ref->Segment;
  char Path[512];
  uint32_t Seen = Ref->Count;
  uint32_t I;
  uint32_t FrameIndex = W->FrameCount;
  uint32_t Row;
  FILE *F;
  int Ok = 1;

  if (Ref->SaveDir == NULL) {
    return 1;
  }
  for (I = 0u; I < W->FrameCount; I++) {
    const VDV_VP9_FRAME *Frame = &W->Frames[I];

    if ((Frame->ShowFrame != 0u) || (Frame->ShowExisting != 0u)) {
      if (Seen == 0u) {
        FrameIndex = I;
        break;
      }
      Seen--;
    }
  }
  if (FrameIndex == W->FrameCount) {
    printf ("vdecvecgen: %s: cannot map displayed frame %u to its decode-order index\n",
            W->Cfg->Name, (unsigned)Ref->Count);
    return 0;
  }
  (void)snprintf (Path, sizeof (Path), "%s\\%s-%u.%s", Ref->SaveDir, W->Cfg->Name,
                  (unsigned)FrameIndex, (Ref->BitDepth >= 10u) ? "p010" : "nv12");
  F = fopen (Path, "wb");
  if (F == NULL) {
    printf ("vdecvecgen: cannot create reference frame %s\n", Path);
    return 0;
  }
  for (Row = 0u; Row < Ref->Height; Row++) {
    size_t Bytes = (size_t)Ref->Width * ((Ref->BitDepth >= 10u) ? 2u : 1u);

    if (fwrite (Base + (size_t)Row * (size_t)Pitch, 1u, Bytes, F) != Bytes) {
      Ok = 0;
      break;
    }
  }
  for (Row = 0u; (Ok != 0) && (Row < Ref->Height / 2u); Row++) {
    const uint8_t *Line = Base + (size_t)AlignedHeight * (size_t)Pitch +
                          (size_t)Row * (size_t)Pitch;
    size_t Bytes = (size_t)Ref->Width * ((Ref->BitDepth >= 10u) ? 2u : 1u);

    if (fwrite (Line, 1u, Bytes, F) != Bytes) {
      Ok = 0;
    }
  }
  if (fclose (F) != 0) {
    Ok = 0;
  }
  if (Ok == 0) {
    printf ("vdecvecgen: writing reference frame %s failed\n", Path);
  }
  return Ok;
}

/* 取一个显示帧样本的平面，算 CRC32 与各候选换算的 MD5；需要时另存同排法的参照文件。 */
static int
Vp9SampleRef (IMFSample *Sample, VDV_VP9_REF *Ref)
{
  IMFMediaBuffer *Buf = NULL;
  IMF2DBuffer *Buf2 = NULL;
  BYTE *Base = NULL;
  BYTE *Line = NULL;
  DWORD MaxBytes = 0;
  DWORD Bytes = 0;
  /* 样例是我们自己 MFCreateMemoryBuffer 建的（不带 IMF2DBuffer）时按平铺缓冲读，行距取
   * 紧排的字节数：8 位一行宽字节，10 位（P010）一行宽 × 2 字节。Lock2D 成功时行距被覆盖。 */
  LONG Pitch = (LONG)Ref->Width * ((Ref->BitDepth >= 10u) ? 2u : 1u);
  uint32_t AlignedHeight;
  uint32_t Width = Ref->Width;
  uint32_t Height = Ref->Height;
  unsigned Bps = (Ref->BitDepth >= 10u) ? 2u : 1u;
  size_t RowBytes = (size_t)Width * Bps;
  uint32_t Cw = Width / 2u;
  uint32_t Ch = Height / 2u;
  unsigned X;
  unsigned XformCount = (Ref->BitDepth >= 10u) ? VDV_VP9_MD5_XFORMS : 1u;
  uint32_t Y;
  uint32_t C;

  if (FAILED (Sample->lpVtbl->GetBufferByIndex (Sample, 0u, &Buf))) {
    return 0;
  }
  if (FAILED (Buf->lpVtbl->Lock (Buf, &Base, &MaxBytes, NULL))) {
    Buf->lpVtbl->Release (Buf);
    return 0;
  }
  (void)Buf->lpVtbl->GetCurrentLength (Buf, &Bytes);
  if (Bytes == 0u) {
    Bytes = MaxBytes;
  }
  if (SUCCEEDED (Buf->lpVtbl->QueryInterface (Buf, &IID_IMF2DBuffer, (void **)&Buf2))) {
    if (SUCCEEDED (Buf2->lpVtbl->Lock2D (Buf2, &Line, &Pitch)) && (Line != NULL)) {
      Base = Line;
    }
  }
  if ((Pitch <= 0) || (Bytes == 0u) || ((size_t)Bytes < (size_t)Pitch * Height)) {
    if (Buf2 != NULL) {
      Buf2->lpVtbl->Release (Buf2);
    }
    (void)Buf->lpVtbl->Unlock (Buf);
    Buf->lpVtbl->Release (Buf);
    return 0;
  }
  if (Ref->Count >= Ref->Cap) {
    printf ("vdecvecgen: decoder produced more than %u displayed frame(s)\n", (unsigned)Ref->Cap);
    if (Buf2 != NULL) {
      Buf2->lpVtbl->Release (Buf2);
    }
    (void)Buf->lpVtbl->Unlock (Buf);
    Buf->lpVtbl->Release (Buf);
    return 0;
  }
  /* 平面总数对 NV12 与 P010 都是 1.5 × 对齐高度 × 行距；推不出时按 16 行对齐兜底。 */
  AlignedHeight = (uint32_t)(((size_t)Bytes * 2u) / ((size_t)Pitch * 3u));
  if ((AlignedHeight < Height) || (((size_t)AlignedHeight * (size_t)Pitch) > (size_t)Bytes)) {
    AlignedHeight = (Height + 15u) & ~15u;
  }

  /* CRC32：裁剪后的 Y 平面与 UV 平面依次（10 位按 P010 的 16 位小端字节）。 */
  C = 0xFFFFFFFFu;
  for (Y = 0u; Y < Height; Y++) {
    C = Crc32Update (C, Base + (size_t)Y * (size_t)Pitch, RowBytes);
  }
  for (Y = 0u; Y < Ch; Y++) {
    C = Crc32Update (C, Base + (size_t)AlignedHeight * (size_t)Pitch + (size_t)Y * (size_t)Pitch,
                     RowBytes);
  }
  C ^= 0xFFFFFFFFu;

  /* 各候选换算的 MD5：把平面重排成 I420（NV12 的 UV 拆开；P010 按 16 位样本读）。
   * 8 位只有第 0 个候选（I420 原样），10 位三个候选逐个算。 */
  for (X = 0u; X < XformCount; X++) {
    const VDV_VP9_MD5XFORM *Xf = (Ref->BitDepth >= 10u) ? &k_md5Xform10[X] : &k_md5Xform8[X];
    uint8_t *Out = Ref->Work;
    size_t OutBytes = Xf->Out16 ? 2u : 1u;
    unsigned I;
    VDV_MD5 M;

    for (I = 0u; I < Height; I++) {         /* Y 平面 */
      const uint8_t *Row = Base + (size_t)I * (size_t)Pitch;
      uint32_t Cx;
      for (Cx = 0u; Cx < Width; Cx++) {
        uint32_t V = (Bps == 2u) ? (uint32_t)(Row[Cx * 2u] | (Row[Cx * 2u + 1u] << 8)) : Row[Cx];
        if (Xf->Out16 != 0) {
          V >>= Xf->Shift;
          Out[Cx * 2u]      = (uint8_t)(V & 0xFFu);
          Out[Cx * 2u + 1u] = (uint8_t)(V >> 8);
        } else {
          Out[Cx] = (uint8_t)(V >> Xf->Shift);
        }
      }
      Out += Width * OutBytes;
    }
    for (I = 0u; I < Ch; I++) {             /* U 平面：交织样本的偶位 */
      const uint8_t *Row = Base + (size_t)AlignedHeight * (size_t)Pitch + (size_t)I * (size_t)Pitch;
      uint32_t Cx;
      for (Cx = 0u; Cx < Cw; Cx++) {
        uint32_t V = (Bps == 2u) ? (uint32_t)(Row[Cx * 2u * Bps] | (Row[Cx * 2u * Bps + 1u] << 8))
                                 : Row[Cx * 2u];
        if (Xf->Out16 != 0) {
          V >>= Xf->Shift;
          Out[Cx * 2u]      = (uint8_t)(V & 0xFFu);
          Out[Cx * 2u + 1u] = (uint8_t)(V >> 8);
        } else {
          Out[Cx] = (uint8_t)(V >> Xf->Shift);
        }
      }
      Out += (size_t)Cw * OutBytes;
    }
    for (I = 0u; I < Ch; I++) {             /* V 平面：交织样本的奇位 */
      const uint8_t *Row = Base + (size_t)AlignedHeight * (size_t)Pitch + (size_t)I * (size_t)Pitch;
      uint32_t Cx;
      for (Cx = 0u; Cx < Cw; Cx++) {
        uint32_t V = (Bps == 2u) ? (uint32_t)(Row[(Cx * 2u + 1u) * Bps] | (Row[(Cx * 2u + 1u) * Bps + 1u] << 8))
                                 : Row[Cx * 2u + 1u];
        if (Xf->Out16 != 0) {
          V >>= Xf->Shift;
          Out[Cx * 2u]      = (uint8_t)(V & 0xFFu);
          Out[Cx * 2u + 1u] = (uint8_t)(V >> 8);
        } else {
          Out[Cx] = (uint8_t)(V >> Xf->Shift);
        }
      }
      Out += (size_t)Cw * OutBytes;
    }
    Md5Init (&M);
    Md5Update (&M, Ref->Work, (size_t)((size_t)Width * Height + 2u * (size_t)Cw * Ch) * OutBytes);
    Md5Final (&M, Ref->Md5 + ((size_t)Ref->Count * VDV_VP9_MD5_XFORMS + X) * 16u);
  }

  if ((Ref->HaveFirstY == 0) && (RowBytes >= 16u)) {
    memcpy (Ref->FirstY, Base, 16u);
    Ref->HaveFirstY = 1;
  }
  if (Vp9SaveRefSample (Ref, Base, Pitch, AlignedHeight) == 0) {
    if (Buf2 != NULL) {
      Buf2->lpVtbl->Unlock2D (Buf2);
      Buf2->lpVtbl->Release (Buf2);
    }
    (void)Buf->lpVtbl->Unlock (Buf);
    Buf->lpVtbl->Release (Buf);
    return 0;
  }
  Ref->Crc[Ref->Count] = C;
  Ref->Count++;
  if (Buf2 != NULL) {
    Buf2->lpVtbl->Unlock2D (Buf2);
    Buf2->lpVtbl->Release (Buf2);
  }
  (void)Buf->lpVtbl->Unlock (Buf);
  Buf->lpVtbl->Release (Buf);
  return 1;
}

/* 取出解码器手里的全部输出帧。 */
static HRESULT
Vp9DrainDecoder (IMFTransform *Dec, VDV_VP9_REF *Ref)
{
  MFT_OUTPUT_STREAM_INFO Info;
  HRESULT Hr;

  Hr = Dec->lpVtbl->GetOutputStreamInfo (Dec, 0u, &Info);
  if (FAILED (Hr)) {
    return Hr;
  }
  for (;;) {
    MFT_OUTPUT_DATA_BUFFER Odb;
    IMFSample *Sample = NULL;
    IMFMediaBuffer *Buf = NULL;
    DWORD Status = 0u;
    int RefOk = 1;

    memset (&Odb, 0, sizeof (Odb));
    Odb.dwStreamID = 0u;
    if ((Info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) == 0u) {
      Hr = MFCreateSample (&Sample);
      if (FAILED (Hr)) {
        return Hr;
      }
      Hr = MFCreateMemoryBuffer (Info.cbSize, &Buf);
      if (FAILED (Hr)) {
        Sample->lpVtbl->Release (Sample);
        return Hr;
      }
      (void)Sample->lpVtbl->AddBuffer (Sample, Buf);
    }
    Odb.pSample = Sample;
    Hr = Dec->lpVtbl->ProcessOutput (Dec, 0u, 1u, &Odb, &Status);
    if ((Hr == MF_E_TRANSFORM_NEED_MORE_INPUT) || (Hr == MF_E_TRANSFORM_STREAM_CHANGE)) {
      if (Sample != NULL) {
        Sample->lpVtbl->Release (Sample);
      }
      if (Buf != NULL) {
        Buf->lpVtbl->Release (Buf);
      }
      if (Hr == MF_E_TRANSFORM_STREAM_CHANGE) {
        continue;
      }
      return S_OK;
    }
    if (FAILED (Hr)) {
      printf ("vdecvecgen: decoder ProcessOutput failed 0x%08lx (status 0x%08lx)\n",
              (unsigned long)Hr, (unsigned long)Status);
      if (Sample != NULL) {
        Sample->lpVtbl->Release (Sample);
      }
      if (Buf != NULL) {
        Buf->lpVtbl->Release (Buf);
      }
      return Hr;
    }
    if (Odb.pSample != NULL) {
      RefOk = Vp9SampleRef (Odb.pSample, Ref);
      if (RefOk == 0) {
        printf ("vdecvecgen: decoder output sample %u: cannot read the %s planes\n",
                (unsigned)Ref->Count, (Ref->BitDepth >= 10u) ? "P010" : "NV12");
      }
    }
    if (Odb.pSample != NULL) {
      Odb.pSample->lpVtbl->Release (Odb.pSample);
    }
    if (Sample != NULL) {
      Sample->lpVtbl->Release (Sample);
    }
    if (Buf != NULL) {
      Buf->lpVtbl->Release (Buf);
    }
    if (Odb.pEvents != NULL) {
      Odb.pEvents->lpVtbl->Release (Odb.pEvents);
    }
    if (RefOk == 0) {
      return E_FAIL;
    }
  }
}

/*
 * 参照解码一段：拆包出的每帧（解码顺序）一个样例交给解码器，再取完全部输出。显示帧数与
 * 段的 show 标志不一致时失败：那样的参照是解码器没有解出来的结果，不能当期望。
 */
static HRESULT
Vp9ReferenceDecode (VDV_VP9_WORK *W, VDV_VP9_REF *Ref, const char *SaveDir)
{
  IMFTransform *Dec = NULL;
  HRESULT Hr;
  uint32_t I;
  const GUID *OutSubtype;

  Ref->Width    = W->Frames[0].Width;
  Ref->Height   = W->Frames[0].Height;
  Ref->BitDepth = (W->Frames[0].Profile >= 2u) ? 10u : 8u;
  Ref->Segment  = W;
  Ref->SaveDir  = SaveDir;
  Ref->Cap      = W->DisplayCount;
  Ref->WorkBytes = ((size_t)Ref->Width * Ref->Height + 2u * ((size_t)Ref->Width / 2u) *
                    ((size_t)Ref->Height / 2u)) * 2u;
  Ref->Crc  = NULL;
  Ref->Md5  = NULL;
  Ref->Work = NULL;
  if (Ref->Cap > 0u) {
    Ref->Crc = (uint32_t *)malloc (sizeof (uint32_t) * Ref->Cap);
    Ref->Md5 = (uint8_t *)malloc ((size_t)Ref->Cap * VDV_VP9_MD5_XFORMS * 16u);
    Ref->Work = (uint8_t *)malloc (Ref->WorkBytes);
    if ((Ref->Crc == NULL) || (Ref->Md5 == NULL) || (Ref->Work == NULL)) {
      free (Ref->Crc);
      free (Ref->Md5);
      free (Ref->Work);
      return E_OUTOFMEMORY;
    }
  }

  OutSubtype = (Ref->BitDepth >= 10u) ? &MFVideoFormat_P010 : &MFVideoFormat_NV12;
  Hr = CoCreateInstance (&k_clsidVp9Decoder, NULL, CLSCTX_INPROC_SERVER, &IID_IMFTransform,
                         (void **)&Dec);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: %s: CoCreateInstance(CLSID_MSVPxDecoder) failed 0x%08lx\n",
            W->Cfg->Name, (unsigned long)Hr);
    free (Ref->Crc);
    free (Ref->Md5);
    free (Ref->Work);
    return Hr;
  }
  Hr = Vp9CheckSync (Dec, "the VP9 decoder");
  if (SUCCEEDED (Hr)) {
    Hr = Vp9SetDecoderTypes (Dec, Ref->Width, Ref->Height, OutSubtype);
    if (FAILED (Hr)) {
      printf ("vdecvecgen: %s: the decoder does not take %s output at %ux%u\n", W->Cfg->Name,
              (Ref->BitDepth >= 10u) ? "P010" : "NV12", (unsigned)Ref->Width, (unsigned)Ref->Height);
    }
  }
  if (SUCCEEDED (Hr)) {
    (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0u);
    (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
    for (I = 0u; (I < W->FrameCount) && SUCCEEDED (Hr); I++) {
      IMFSample *Sample = NULL;
      IMFMediaBuffer *Buf = NULL;
      BYTE *Ptr = NULL;
      uint32_t Bytes = W->Frames[I].Bytes;

      Hr = MFCreateSample (&Sample);
      if (SUCCEEDED (Hr)) {
        Hr = MFCreateMemoryBuffer (Bytes, &Buf);
      }
      if (SUCCEEDED (Hr)) {
        Hr = Buf->lpVtbl->Lock (Buf, &Ptr, NULL, NULL);
      }
      if (SUCCEEDED (Hr)) {
        memcpy (Ptr, W->Frames[I].Data, Bytes);
        (void)Buf->lpVtbl->Unlock (Buf);
        (void)Buf->lpVtbl->SetCurrentLength (Buf, Bytes);
        (void)Sample->lpVtbl->AddBuffer (Sample, Buf);
        (void)Sample->lpVtbl->SetSampleTime (Sample, (LONGLONG)I * 333333);
        (void)Sample->lpVtbl->SetSampleDuration (Sample, 333333);
        Hr = Dec->lpVtbl->ProcessInput (Dec, 0u, Sample, 0u);
        if (FAILED (Hr)) {
          printf ("vdecvecgen: %s: decoder ProcessInput frame %u (%u byte(s)) failed 0x%08lx\n",
                  W->Cfg->Name, (unsigned)I, (unsigned)Bytes, (unsigned long)Hr);
        }
      }
      if (Buf != NULL) {
        Buf->lpVtbl->Release (Buf);
      }
      if (Sample != NULL) {
        Sample->lpVtbl->Release (Sample);
      }
      if (SUCCEEDED (Hr)) {
        Hr = Vp9DrainDecoder (Dec, Ref);
      }
    }
    if (SUCCEEDED (Hr)) {
      (void)Dec->lpVtbl->ProcessMessage (Dec, MFT_MESSAGE_COMMAND_DRAIN, 0u);
      Hr = Vp9DrainDecoder (Dec, Ref);
    }
  }
  Dec->lpVtbl->Release (Dec);
  if (FAILED (Hr)) {
    free (Ref->Crc);
    free (Ref->Md5);
    free (Ref->Work);
    return Hr;
  }
  if (Ref->Count != W->DisplayCount) {
    printf ("vdecvecgen: %s: decoder displayed %u frame(s), the stream has %u show flag(s); "
            "the decoder did not decode this stream\n",
            W->Cfg->Name, (unsigned)Ref->Count, (unsigned)W->DisplayCount);
    free (Ref->Crc);
    free (Ref->Md5);
    free (Ref->Work);
    return E_FAIL;
  }
  return S_OK;
}

/* ---- MD5 锚的核对 -------------------------------------------------------------------------------------------------- */

/* 显示顺序第 K 帧对应的清单行号；找不到时返回 FrameCount（越界）。 */
static uint32_t
Vp9AnchorEntry (const VDV_VP9_WORK *W, uint32_t DisplayK, unsigned Mode)
{
  if (Mode == 1u) {
    return DisplayK;   /* 清单只有显示帧 */
  }
  {
    uint32_t Seen = 0u;
    uint32_t I;

    for (I = 0u; I < W->FrameCount; I++) {
      const VDV_VP9_FRAME *F = &W->Frames[I];

      if ((F->ShowFrame != 0u) || (F->ShowExisting != 0u)) {
        if (Seen == DisplayK) {
          return I;
        }
        Seen++;
      }
    }
  }
  return W->FrameCount;
}

/* 逐帧核对一个换算；全对返回 1，并把对上的帧数记进 Matched。 */
static int
Vp9AnchorTry (const VDV_VP9_WORK *W, const VDV_VP9_REF *Ref, unsigned Mode, unsigned Xform,
              uint32_t *Matched)
{
  uint32_t K;

  *Matched = 0u;
  for (K = 0u; K < Ref->Count; K++) {
    uint32_t E = Vp9AnchorEntry (W, K, Mode);
    const uint8_t *Got = Ref->Md5 + ((size_t)K * VDV_VP9_MD5_XFORMS + Xform) * 16u;

    if (E >= W->Md5.Count) {
      return 0;
    }
    if (memcmp (Got, W->Md5.Digest[E], 16u) != 0) {
      return 0;
    }
    (*Matched)++;
  }
  return 1;
}

/*
 * 选清单模式（条数 = 全部帧数为解码顺序，条数 = 显示帧数为显示顺序）与换算，全帧全对的
 * 组合成立。全不成立时打印试过的组合与两边首帧的对照字节，锚按未成处理（不作为停下条件）。
 */
static void
Vp9EvaluateAnchor (VDV_VP9_WORK *W, const VDV_VP9_REF *Ref)
{
  unsigned XformCount = (Ref->BitDepth >= 10u) ? VDV_VP9_MD5_XFORMS : 1u;
  unsigned Mode;
  unsigned X;

  W->Anchor.Ok = 0;
  for (Mode = 0u; Mode < 2u; Mode++) {
    uint32_t Entries = (Mode == 0u) ? W->FrameCount : W->DisplayCount;

    if (W->Md5.Count != Entries) {
      continue;
    }
    for (X = 0u; X < XformCount; X++) {
      uint32_t Matched = 0u;

      if (Vp9AnchorTry (W, Ref, Mode, X, &Matched) != 0) {
        W->Anchor.Ok      = 1;
        W->Anchor.Xform   = X;
        W->Anchor.Mode    = Mode;
        W->Anchor.Matched = Matched;
        printf ("vdecvecgen: %s: md5 anchor OK (%u/%u frame(s), list=%s, sample=%s)\n",
                W->Cfg->Name, (unsigned)Matched, (unsigned)Ref->Count,
                (Mode == 0u) ? "decode order (all frames)" : "display order (shown frames)",
                (Ref->BitDepth >= 10u) ? k_md5Xform10[X].Name : k_md5Xform8[X].Name);
        return;
      }
    }
  }
  /* 全不成立：写出试过的换算与两边首帧的对照字节。 */
  printf ("vdecvecgen: %s: md5 anchor FAILED (list entries=%u, frames=%u, displayed=%u); "
          "trying the crc32 anchor only, this is not a stop condition\n",
          W->Cfg->Name, (unsigned)W->Md5.Count, (unsigned)W->FrameCount, (unsigned)Ref->Count);
  for (Mode = 0u; Mode < 2u; Mode++) {
    uint32_t Entries = (Mode == 0u) ? W->FrameCount : W->DisplayCount;
    unsigned X;

    if (W->Md5.Count != Entries) {
      continue;
    }
    for (X = 0u; X < XformCount; X++) {
      char GotHex[33];
      char WantHex[33];
      uint32_t E = Vp9AnchorEntry (W, 0u, Mode);

      if (E >= W->Md5.Count) {
        continue;
      }
      Md5Hex (Ref->Md5 + X * 16u, GotHex);
      Md5Hex (W->Md5.Digest[E], WantHex);
      printf ("vdecvecgen: %s:   list=%s, sample=%s: frame 0 got %s, want %s\n", W->Cfg->Name,
              (Mode == 0u) ? "decode" : "display",
              (Ref->BitDepth >= 10u) ? k_md5Xform10[X].Name : k_md5Xform8[X].Name,
              GotHex, WantHex);
    }
  }
  if (Ref->HaveFirstY != 0) {
    uint32_t I;

    printf ("vdecvecgen: %s:   first decoded frame, first 16 Y bytes:", W->Cfg->Name);
    for (I = 0u; I < 16u; I++) {
      printf (" %02x", (unsigned)Ref->FirstY[I]);
    }
    printf ("\n");
  }
}

/* 清单行名字里的尺寸与解出的尺寸一致时给一行说明（不一致不算失败：锚的核对只看 MD5）。 */
static void
Vp9CheckMd5Names (const VDV_VP9_WORK *W, uint32_t Width, uint32_t Height)
{
  uint32_t I;
  uint32_t Bad = 0u;

  for (I = 0u; I < W->Md5.Count; I++) {
    if ((W->Md5.Width[I] != Width) || (W->Md5.Height[I] != Height)) {
      Bad++;
    }
  }
  if (Bad != 0u) {
    printf ("vdecvecgen: %s: %u of %u md5 list name(s) do not carry %ux%u\n", W->Cfg->Name,
            (unsigned)Bad, (unsigned)W->Md5.Count, (unsigned)Width, (unsigned)Height);
  }
}

/* ---- 一步：拆包、解参照、核对 -------------------------------------------------------------------------------------- */

/* ext-src 的根：环境变量 RK3588GPU_EXT_SRC，没设时是 ..\ext-src（在仓库根运行）。 */
static const char *
Vp9ExtSrcRoot (void)
{
  const char *Root = getenv ("RK3588GPU_EXT_SRC");

  return ((Root != NULL) && (Root[0] != '\0')) ? Root : "..\\ext-src";
}

static HRESULT
Vp9Segment (VDV_VP9_WORK *W, const char *SaveDir)
{
  char Path[512];
  char Md5Path[512];
  VDV_VP9_REF Ref;
  HRESULT Hr;
  uint32_t I;
  uint32_t D;

  memset (&Ref, 0, sizeof (Ref));
  W->Anchor.Ok = 0;
  (void)snprintf (Path, sizeof (Path), "%s\\%s\\%s", Vp9ExtSrcRoot (), VDV_VP9_VECTOR_SUBDIR, W->Cfg->StreamFile);
  (void)snprintf (Md5Path, sizeof (Md5Path), "%s\\%s\\%s", Vp9ExtSrcRoot (), VDV_VP9_VECTOR_SUBDIR, W->Cfg->Md5File);

  if (Vp9LoadWebm (W, Path) == 0) {
    return E_FAIL;
  }
  if (Vp9ParseMd5 (W, Md5Path) == 0) {
    return E_FAIL;
  }
  if (Vp9ParseStream (W) == 0) {
    printf ("vdecvecgen: %s: parse failed\n", W->Cfg->Name);
    return E_FAIL;
  }
  if (W->FrameCount == 0u) {
    printf ("vdecvecgen: %s: the stream has no frame\n", W->Cfg->Name);
    return E_FAIL;
  }
  if (W->Frames[0].FrameType != VPP9_KEY_FRAME) {
    printf ("vdecvecgen: %s: the first frame is not a key frame\n", W->Cfg->Name);
    return E_FAIL;
  }
  if (W->Frames[0].Profile != W->Cfg->Profile) {
    printf ("vdecvecgen: %s: stream profile %u, expected %u\n", W->Cfg->Name,
            (unsigned)W->Frames[0].Profile, (unsigned)W->Cfg->Profile);
    return E_FAIL;
  }
  for (I = 1u; I < W->FrameCount; I++) {
    const VDV_VP9_FRAME *F = &W->Frames[I];

    if (F->ShowExisting != 0u) {
      printf ("vdecvecgen: %s: frame %u is a show_existing frame; outside the selected streams\n",
              W->Cfg->Name, (unsigned)I);
      return E_FAIL;
    }
    if ((F->Width != 0u) && ((F->Width != W->Frames[0].Width) || (F->Height != W->Frames[0].Height))) {
      printf ("vdecvecgen: %s: frame %u is %ux%u, segment is %ux%u; resize streams are not selected\n",
              W->Cfg->Name, (unsigned)I, (unsigned)F->Width, (unsigned)F->Height,
              (unsigned)W->Frames[0].Width, (unsigned)W->Frames[0].Height);
      return E_FAIL;
    }
  }
  Vp9CheckMd5Names (W, W->Frames[0].Width, W->Frames[0].Height);

  Hr = Vp9ReferenceDecode (W, &Ref, SaveDir);
  if (SUCCEEDED (Hr)) {
    /* 解码器按显示顺序输出；第 d 个显示帧属于解码顺序里第 d 个带 show 标志的帧。 */
    D = 0u;
    for (I = 0u; I < W->FrameCount; I++) {
      VDV_VP9_FRAME *F = &W->Frames[I];

      if ((F->ShowFrame != 0u) || (F->ShowExisting != 0u)) {
        F->DisplayIndex = D;
        F->Crc32 = Ref.Crc[D];
        D++;
      }
    }
    Vp9EvaluateAnchor (W, &Ref);
  }
  free (Ref.Crc);
  free (Ref.Md5);
  free (Ref.Work);
  return Hr;
}

/* 打印一段的帧类型、隐藏帧数与每帧的 tile 列数（回执要用）。 */
static void
Vp9PrintSummary (const VDV_VP9_WORK *W)
{
  uint32_t Key = 0u;
  uint32_t Inter = 0u;
  uint32_t Existing = 0u;
  uint32_t Hidden = 0u;
  uint32_t I;

  for (I = 0u; I < W->FrameCount; I++) {
    const VDV_VP9_FRAME *F = &W->Frames[I];

    if (F->ShowExisting != 0u) {
      Existing++;
    } else if (F->FrameType == VPP9_KEY_FRAME) {
      Key++;
    } else {
      Inter++;
    }
    if ((F->ShowFrame == 0u) && (F->ShowExisting == 0u)) {
      Hidden++;
    }
    printf ("vdecvecgen: %s: frame %u: %s, %u byte(s), profile %u, show %u, log2_tile_cols %u\n",
            W->Cfg->Name, (unsigned)I,
            (F->ShowExisting != 0u) ? "show-existing" :
            ((F->FrameType == VPP9_KEY_FRAME) ? "key" : "inter"),
            (unsigned)F->Bytes, (unsigned)F->Profile, (unsigned)F->ShowFrame,
            (unsigned)F->Log2TileCols);
  }
  printf ("vdecvecgen: %s: %u frame(s): %u key, %u inter, %u show-existing, %u hidden; "
          "%u displayed, %u crc, md5 anchor %s\n",
          W->Cfg->Name, (unsigned)W->FrameCount, (unsigned)Key, (unsigned)Inter,
          (unsigned)Existing, (unsigned)Hidden, (unsigned)W->DisplayCount,
          (unsigned)W->DisplayCount, (W->Anchor.Ok != 0) ? "OK" : "FAILED (crc32 anchor only)");
}

/* ---- 生成头文件 ---------------------------------------------------------------------------------------------------- */

/*
 * 写 vdecprobe_vp9_vectors.h：每帧的字节、尺寸、profile、show 标志、显示序号与显示帧的
 * CRC32。文件头是生成命令、来源 URL 与清单文件、MSVP9DEC 的版本、参照锚的换算与各段的
 * MD5 锚结论。
 */
static int
Vp9WriteHeader (const char *Path, const char *Command, const VDV_VP9_SEGMENT *Seg, uint32_t Count,
                const char *DecVersion, const char *Note)
{
  FILE *F;
  uint32_t I;
  uint32_t J;

  F = fopen (Path, "wb");
  if (F == NULL) {
    printf ("vdecvecgen: cannot create %s\n", Path);
    return 0;
  }
  (void)fputs (
    "/*\n"
    " * gpu-win/mesa/tests/vdecprobe/vdecprobe_vp9_vectors.h：libvpx 一致性码流解出的 VP9 解码向量\n"
    " * （由 vdecvecgen -vp9 生成，不要手改）。\n"
    " *\n"
    " * SPDX-License-Identifier: MIT AND BSD-3-Clause\n"
    " * Copyright (c) 2026 Meari\n"
    " * 码流部分：Copyright (c) 2010, The WebM Project authors（BSD-3-Clause，见 THIRD-PARTY-NOTICES.md）。\n"
    " *\n", F);
  (void)fprintf (F, " * 生成命令：%s\n", Command);
  (void)fprintf (F,
    " * 来源：libvpx v1.17.0 测试向量，码流取自\n"
    " * https://downloads.webmproject.org/test_data/libvpx/<名字>（下载清单、来源 URL 与逐项\n"
    " * 字节数见 ext-src\\libvpx-vectors\\SOURCE.txt）；清单文件是\n"
    " * https://raw.githubusercontent.com/webmproject/libvpx/v1.17.0/test/test_vectors.cc。\n"
    " * 参照解码器：CLSID_MSVPxDecoder（MSVP9DEC.dll %s），profile 0 解成 NV12、\n"
    " * profile 2 解成 P010。\n"
    " * 参照锚：与 libvpx 的逐帧 MD5（与码流同目录的 <名字>.webm.md5，每个显示帧一行、\n"
    " * 按显示顺序排）核对\n"
    " * ——8 位把 NV12 的 UV 拆开成 I420 后按 Y、U、V 平面算 MD5；10 位把 P010 样本右移 6 位\n"
    " * 截成 10 位值按 16 位小端排成 I420（libvpx 高位深清单的值不带 <<6）。逐宏块比源图样对\n"
    " * 一致性码流不适用，没有这一步。\n"
    " * 每个显示帧另有 CRC32：裁剪后的 Y 平面与 UV 平面依次算（多项式 0xEDB88320；10 位按\n"
    " * P010 的 16 位小端字节）。Frames 是解码顺序；DisplayIndex 是显示顺序的序号，隐藏帧为\n"
    " * 0xFFFFFFFF、Crc32 为 0。\n"
    " * 生成内容：%s\n"
    " */\n\n"
    "#ifndef VDECPROBE_VP9_VECTORS_H\n"
    "#define VDECPROBE_VP9_VECTORS_H\n\n"
    "#include <stddef.h>\n"
    "#include <stdint.h>\n\n"
    "typedef struct {\n"
    "  const uint8_t *Data;       /* 这一帧的字节，不含超帧索引 */\n"
    "  uint32_t       Bytes;\n"
    "  uint32_t       Width;\n"
    "  uint32_t       Height;\n"
    "  uint32_t       Profile;    /* 码流的 profile */\n"
    "  uint32_t       FrameType;  /* 0 关键帧、1 帧间帧；show_existing 帧为 0 */\n"
    "  uint32_t       ShowFrame;  /* show_existing 帧按显示帧收，这里也是 1 */\n"
    "  uint32_t       ShowExisting;\n"
    "  uint32_t       DisplayIndex; /* 显示顺序的序号；隐藏帧 0xFFFFFFFF */\n"
    "  uint32_t       Crc32;      /* 显示帧的参照 CRC32；隐藏帧 0 */\n"
    "  uint32_t       Log2TileCols;\n"
    "} VDV_VP9_FRAME;\n\n"
    "typedef struct {\n"
    "  const char          *Name;\n"
    "  uint32_t             Width;\n"
    "  uint32_t             Height;\n"
    "  uint32_t             Profile;\n"
    "  uint32_t             FrameCount;   /* 解码顺序的帧数 */\n"
    "  uint32_t             DisplayCount; /* 显示帧数，等于参照 CRC 的条数 */\n"
    "  const VDV_VP9_FRAME *Frames;       /* 解码顺序 */\n"
    "} VDV_VP9_SEGMENT;\n\n"
    "#define VDV_VP9_SEGMENT_COUNT %u\n"
    "#define VDV_VP9_HIDDEN 0xFFFFFFFFu\n\n",
    DecVersion, Note, (unsigned)Count);

  for (I = 0u; I < Count; I++) {
    char Id[48];

    IdentOf (Seg[I].Name, Id, sizeof (Id));
    for (J = 0u; J < Seg[I].FrameCount; J++) {
      char Name[64];

      (void)snprintf (Name, sizeof (Name), "k_vdv_vp9_%s_f%u", Id, (unsigned)J);
      (void)WriteByteArray (F, Name, Seg[I].Frames[J].Data, Seg[I].Frames[J].Bytes);
      (void)fputs ("\n", F);
    }
    (void)fprintf (F, "static const VDV_VP9_FRAME k_vdv_vp9_%s_frames[] = {\n", Id);
    for (J = 0u; J < Seg[I].FrameCount; J++) {
      const VDV_VP9_FRAME *Fr = &Seg[I].Frames[J];

      (void)fprintf (F,
        "  { k_vdv_vp9_%s_f%u, %uu, %uu, %uu, %uu, %uu, %uu, %uu, %uu, 0x%08xu, %uu }%s\n",
        Id, (unsigned)J, (unsigned)Fr->Bytes, (unsigned)Fr->Width, (unsigned)Fr->Height,
        (unsigned)Fr->Profile, (unsigned)Fr->FrameType, (unsigned)Fr->ShowFrame,
        (unsigned)Fr->ShowExisting, (unsigned)Fr->DisplayIndex, (unsigned)Fr->Crc32,
        (unsigned)Fr->Log2TileCols, (J + 1u < Seg[I].FrameCount) ? "," : "");
    }
    (void)fputs ("};\n\n", F);
  }

  (void)fputs ("static const VDV_VP9_SEGMENT k_vdv_vp9_segments[] = {\n", F);
  for (I = 0u; I < Count; I++) {
    char Id[48];

    IdentOf (Seg[I].Name, Id, sizeof (Id));
    (void)fprintf (F,
      "  { \"%s\", %uu, %uu, %uu, %uu, %uu, k_vdv_vp9_%s_frames }%s\n",
      Seg[I].Name, (unsigned)Seg[I].Width, (unsigned)Seg[I].Height, (unsigned)Seg[I].Profile,
      (unsigned)Seg[I].FrameCount, (unsigned)Seg[I].DisplayCount, Id,
      (I + 1u < Count) ? "," : "");
  }
  (void)fputs ("};\n\n#endif /* VDECPROBE_VP9_VECTORS_H */\n", F);
  (void)fclose (F);
  return 1;
}

/* ---- 主入口 ------------------------------------------------------------------------------------------------------- */

/*
 * vdecvecgen -vp9 <头文件> [-save-ref <目录>]：拆三段一致性码流、解参照、核对 MD5 与 CRC 并写头。拆包、清单、
 * 解码参照任一步失败时不写头文件、退出码 1；只有 MD5 锚对不上时按"退回 CRC 锚"继续，
 * 并在运行输出与头文件里写明。
 */
static int
VdvVp9Gen (const char *Path, const char *SaveDir)
{
  static const VDV_VP9_CONFIG Configs[3] = {
    { "vp9-conf-lf-deltas",    "vp90-2-09-lf_deltas.webm",    "vp90-2-09-lf_deltas.webm.md5",    0u },
    { "vp9-conf-size-66x66",   "vp90-2-02-size-66x66.webm",   "vp90-2-02-size-66x66.webm.md5",   0u },
    { "vp9-conf-10bit-yuv420", "vp92-2-20-10bit-yuv420.webm", "vp92-2-20-10bit-yuv420.webm.md5", 2u },
  };
  char Command[512];
  char DecVersion[32];
  char Note[1024];
  VDV_VP9_WORK Works[3];
  VDV_VP9_SEGMENT Seg[3];
  uint32_t Count = 0u;
  uint32_t I;
  HRESULT Hr;
  int Ok = 1;
  int AnchorsOk = 1;
  int Anchor10 = -1;

  memset (Works, 0, sizeof (Works));
  QueryDllVersion (L"C:\\Windows\\System32\\MSVP9DEC.dll", DecVersion, sizeof (DecVersion));
  if (DecVersion[0] == '\0') {
    (void)strcpy (DecVersion, "unknown");
  }
  /* 生成命令写相对路径的固定形式（与 H.264 头文件同一写法）：不把调用给的路径抄进
   * 头文件，换机器或换工作树时头文件内容不变。 */
  (void)snprintf (Command, sizeof (Command), "%s -vp9 %s",
                  "mesa\\tests\\out\\x64\\vdecvecgen.exe",
                  "mesa\\tests\\vdecprobe\\vdecprobe_vp9_vectors.h");
  if ((SaveDir != NULL) && (CreateDirectoryA (SaveDir, NULL) == 0) &&
      (GetLastError () != ERROR_ALREADY_EXISTS)) {
    printf ("vdecvecgen: cannot create the VP9 reference directory \"%s\": gle=%lu\n",
            SaveDir, (unsigned long)GetLastError ());
    return 1;
  }

  Hr = CoInitializeEx (NULL, COINIT_MULTITHREADED);
  if (FAILED (Hr) && (Hr != RPC_E_CHANGED_MODE)) {
    printf ("vdecvecgen: -vp9: CoInitializeEx failed 0x%08lx\n", (unsigned long)Hr);
    return 1;
  }
  Hr = MFStartup (MF_VERSION, MFSTARTUP_FULL);
  if (FAILED (Hr)) {
    printf ("vdecvecgen: -vp9: MFStartup failed 0x%08lx\n", (unsigned long)Hr);
    (void)CoUninitialize ();
    return 1;
  }

  for (I = 0u; I < 3u; I++) {
    Works[Count].Cfg = &Configs[I];
    Hr = Vp9Segment (&Works[Count], SaveDir);
    if (FAILED (Hr)) {
      printf ("vdecvecgen: %s: demux, parse or reference decode failed (hr 0x%08lx); "
              "no vector header is written\n", Configs[I].Name, (unsigned long)Hr);
      Vp9FreeWork (&Works[Count]);
      Ok = 0;
      break;
    }
    Vp9PrintSummary (&Works[Count]);
    if (Works[Count].Anchor.Ok == 0) {
      AnchorsOk = 0;
    }
    Seg[Count].Name         = Configs[I].Name;
    Seg[Count].Width        = Works[Count].Frames[0].Width;
    Seg[Count].Height       = Works[Count].Frames[0].Height;
    Seg[Count].Profile      = Works[Count].Frames[0].Profile;
    Seg[Count].FrameCount   = Works[Count].FrameCount;
    Seg[Count].DisplayCount = Works[Count].DisplayCount;
    Seg[Count].Frames       = Works[Count].Frames;
    Count++;
  }

  if (Ok && (Count == 0u)) {
    printf ("vdecvecgen: no segment was generated\n");
    Ok = 0;
  }
  if (Ok) {
    if (AnchorsOk != 0) {
      /* 10 位的换算名写进 Note，8 位两段用 I420 原样。 */
      Anchor10 = Works[2].Anchor.Xform;
      (void)snprintf (Note, sizeof (Note),
                      "三段：vp9-conf-lf-deltas（libvpx vp90-2-09-lf_deltas，%u 帧）与 "
                      "vp9-conf-size-66x66（libvpx vp90-2-02-size-66x66，%u 帧，高宽都不是 64 的倍数）"
                      "与 vp9-conf-10bit-yuv420（libvpx vp92-2-20-10bit-yuv420，%u 帧，profile 2 的 "
                      "10 位 4:2:0）；三段的 MD5 锚全部成立，10 位用的换算是「%s」",
                      (unsigned)Seg[0].FrameCount, (unsigned)Seg[1].FrameCount,
                      (unsigned)Seg[2].FrameCount,
                      (Anchor10 >= 0) ? k_md5Xform10[Anchor10].Name : "?");
    } else {
      (void)snprintf (Note, sizeof (Note),
                      "三段：vp9-conf-lf-deltas（libvpx vp90-2-09-lf_deltas，%u 帧）与 "
                      "vp9-conf-size-66x66（libvpx vp90-2-02-size-66x66，%u 帧）与 "
                      "vp9-conf-10bit-yuv420（libvpx vp92-2-20-10bit-yuv420，%u 帧，profile 2）；"
                      "MD5 锚没有全部成立（哪些段不成立见 vdecvecgen 的运行输出），这些段只按 "
                      "CRC32 锚出向量",
                      (unsigned)Seg[0].FrameCount, (unsigned)Seg[1].FrameCount,
                      (unsigned)Seg[2].FrameCount);
    }
    Ok = Vp9WriteHeader (Path, Command, Seg, Count, DecVersion, Note);
  }
  for (I = 0u; I < Count; I++) {
    Vp9FreeWork (&Works[I]);
  }
  (void)MFShutdown ();
  (void)CoUninitialize ();
  if (!Ok) {
    return 1;
  }
  printf ("vdecvecgen: wrote %s (%u segment(s))\n", Path, (unsigned)Count);
  return 0;
}

#endif /* VDECVECGEN_VP9_H */

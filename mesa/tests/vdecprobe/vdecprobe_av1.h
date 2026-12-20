/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_av1.h：解码探针的 AV1 纯逻辑，第一部分。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 本文件只做不依赖设备的主机侧工作：把下载的 AV1 测试向量从容器里取出、拆成 OBU、
 * 读出序列头与帧头、拆出 tile 组，并准备逐帧核对参照要用的 MD5。分八部分：
 *   - IVF 容器：32 字节文件头（标记 DKIF、版本、头长、fourcc、宽高、帧率、帧数与
 *     未用的四字节），每帧 12 字节帧头（4 字节载荷长度、8 字节时间戳）。帧头依次
 *     给出每帧载荷在这段缓冲里的区间，供后面按帧解析。fourcc 由调用方给：AV1 的向量
 *     是 AV01，VP9 的 .ivf 是 VP90，容器其余字段相同。
 *   - OBU：按 AV1 规范的开放比特流单元头拆每个 OBU。头里注明类型、是否带扩展、
 *     是否带长度；长度字段是 leb128，最多 8 字节、值不超过 32 位；不带长度时载荷
 *     延伸到缓冲末尾（规范的低开销格式要求带长度字段，下载的向量都带，不走这条路）。
 *     扩展头给出 temporal_id 与 spatial_id。时间分隔符、填充、保留类型，以及
 *     temporal_id 或 spatial_id 不为 0 的增强层 OBU 都不计入本探针的帧数据，解析时
 *     给出标记由调用方跳过。
 *   - 序列头：按规范 5.5 读操作点、帧尺寸上限、工具开关、颜色配置与颗粒标志。
 *     只按第 0 个操作点返回一组字段。profile 1、2、12 位与单色不在本探针与库的范围内，
 *     写原因拒绝。
 *   - 帧头的前半：按规范 5.9.1～5.9.10 与 7.8 读非压缩头的前半：帧类型、显示与错误
 *     恢复标志、屏幕内容与整数运动矢量、帧号、尺寸与超分、参考帧下标（含
 *     frame_refs_short_signaling 的 set_frame_refs）与插值滤波。帧内帧停在
 *     allow_intrabc，帧间帧停在 interpolation_filter，show_existing_frame 停在
 *     frame_to_show_map_idx；后半由 VpaFrameHeaderParseRest 从那里接着读。
 *   - 帧头的后半：按规范 5.9.11～5.9.30 读 tile 信息、量化、分段、delta q 与 delta lf、
 *     环路滤波、CDEF、LR、tx mode、参考方式、skip mode、全局运动与胶片颗粒，读完整个
 *     非压缩头。用到上一帧保存的环路滤波、分段、全局运动与颗粒参数时从参考状态里取；
 *     show_existing_frame 的尾部（temporal_point_info、display_frame_id）由参考状态部分读。
 *   - tile 组：按规范 5.11.1 读 tile 组的起止下标与每个 tile 的长度，给出各 tile 在载荷
 *     里的字节区间。独立的 tile 组 OBU 与整帧 OBU 里嵌的那一段都走同一个入口。
 *   - 参考状态与 DXVA 填写：八个参考槽到表面号的映射与规范 7.20 要求保存的参数、新帧
 *     的表面分配、DXVA_PicParams_AV1 与 DXVA_Tile_AV1 的填写，以及 show_existing_frame
 *     的不提交与关键帧的刷新。
 *   - OBU 的 MD5 组帧：以时间分隔符为界把一串 OBU 收成时间单元，逐单元把其中
 *     有效 OBU 的载荷首尾相接算 MD5，并给出每帧的字节区间、有效 OBU 数与摘要。
 *     摘要按载荷算，与长度字段的 leb128 写法、是否带扩展头无关：同一帧数据换一种
 *     OBU 表示时摘要仍相同，便于按帧辨认码流。这个摘要是 OBU 组帧的摘要，不是下载件
 *     .md5 里逐帧画面的摘要：后者按解出的画面三个平面算，与这里的值没有对应关系。
 *   - MD5 与参照文本：MD5 按 RFC 1321 自写，支持分次送入字节；.md5 文本每行取开头
 *     32 位十六进制当摘要，既认 libaom 的「摘要 + 空格 + 文件名」与
 *     「摘要 + 空格 + 星号 + 文件名」两种 md5sum 行，也认 ChromeOS 的
 *     .ivf.json.md5 转出的「每行只有摘要」一种。大小写十六进制都收，统一写成小写。
 *
 * 依据：OBU 的头、leb128、扩展头与保留类型见 AV1 规范 5.3.1～5.3.4
 * [参考: ext-src/av1-spec/av1-spec.pdf:第 26～27 页]，时间单元见 7.5
 * [参考: ext-src/av1-spec/av1-spec.pdf:第 203 页]，序列头见 5.5
 * [参考: ext-src/av1-spec/av1-spec.pdf:第 28～33 页]；帧头的前半见 5.9.1～5.9.10
 * [参考: ext-src/av1-spec/av1-spec.pdf:第 36～44 页]，set_frame_refs 见 7.8
 * [参考: ext-src/av1-spec/av1-spec.pdf:第 207 页]；帧头的后半见 5.9.11～5.9.30
 * [参考: ext-src/av1-spec/av1-spec.pdf:第 44～56 页]，tile 组见 5.11.1
 * [参考: ext-src/av1-spec/av1-spec.pdf:第 58 页]；参考状态的保存与载入见 7.20、7.21
 * [参考: ext-src/av1-spec/av1-spec.pdf:第 348～350 页]，颗粒点值的严格递增见 6.8.20
 * [参考: ext-src/av1-spec/av1-spec.pdf:第 165 页]；IVF 容器不在 AV1 规范里（第 5.2 节
 * 只定义低开销格式），它的 32 字节文件头与 12 字节帧头按下载件本身的字段核出
 * [参考: ext-src/aom-test-data/av1-1-b8-01-size-66x66.ivf:第 1～44 字节]；MD5 的初始状态、
 * 四轮函数、常数与填充见 RFC 1321 第 3、4 节，附录 A.5 的七个测试串作单测；
 * 参照文本的两种行形与各文件的来源见 [参考: ext-src/aom-test-data/SOURCE.txt]
 * 与同目录的 .md5、.ivf.json.md5。
 *
 * 约束：本文件只有纯函数，不调系统接口、不分配内存、没有全局可写状态、不建窗口；
 * 缓冲与出参数组都由调用方给出并检查容量。函数写成 static inline，只用到一部分时
 * 不报未使用函数。程序输出的字符串由单测给出，一律英文。只解基础层：增强层、
 * 保留类型与大尺度 tile 的 OBU 只跳过、不展开；DXVA 结构的填写与参考状态的写回在
 * 本文件后半的 VpaFrameBuild 里。拒绝时除原因码外还给出字段名、取值与位置，调用方
 * 据此写日志。
 */

#ifndef VDECPROBE_AV1_H
#define VDECPROBE_AV1_H

#include <windows.h>
#include <dxva.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
  VPA_OK            = 0,
  VPA_ERR_TRUNC     = 1, /* 缓冲在头、长度字段或载荷中间结束 */
  VPA_ERR_MAGIC     = 2, /* IVF 标记或 fourcc 不符 */
  VPA_ERR_HEADER    = 3, /* IVF 头长不在缓冲内，或帧头越出缓冲 */
  VPA_ERR_OBU       = 4, /* OBU 的禁止位为 1，或要的不是序列头 */
  VPA_ERR_LEB128    = 5, /* leb128 超过 8 字节、值超过 32 位，或载荷越出缓冲 */
  VPA_ERR_MD5_TEXT  = 6, /* .md5 某行不是合法的摘要行 */
  VPA_ERR_CAPACITY  = 7, /* 出参数组容纳不下全部结果 */
  VPA_ERR_PROFILE   = 8, /* seq_profile 不是 0：1、2 是 4:4:4、4:2:2 与 12 位 */
  VPA_ERR_BITDEPTH  = 9, /* BitDepth 不是 8 与 10；12 位只在 profile 2，而它已先被拒 */
  VPA_ERR_MONO      = 10, /* mono_chrome 为 1：单色没有色度平面，库只出 NV12 与 P010 */
  VPA_ERR_RANGE     = 11, /* 语法元素的取值放不进 32 位 */
  VPA_ERR_CONFORM   = 12  /* 码流不满足规范的符合性要求：idLen 超过 16 位、
                             last/gold order hint 不小于当前帧、tile 的起止与长度不合法、
                             context_update_tile_id 越界、颗粒点数超过 DXVA 的数组、
                             film_grain_params_ref_idx 不是本帧的参考 */
};

/* 出错时的字段、取值与位置。原因码与各函数的返回值相同，成功时 Field 为 NULL。
   Field 是规范里的语法元素名（如 "seq_profile"）或容器与 OBU 的字段名（如 "ivf.magic"）；
   Pos 是出错处的偏移：按位读时为载荷里的位偏移，按字节解析时为缓冲里的字节偏移，
   与位置无关的拒绝（出参数组容量不足）为 0。只记第一个原因，后续的同一帧不再覆盖。 */
typedef struct {
  int         Code;
  const char *Field;
  uint32_t    Value;
  size_t      Pos;
} VPA_ERR;

static inline void
VpaErrClear (VPA_ERR *Err)
{
  Err->Code  = VPA_OK;
  Err->Field = NULL;
  Err->Value = 0u;
  Err->Pos   = 0u;
}

/* 写原因并返回同一个码，调用处写 return VpaErrSet(...) 即可。 */
static inline int
VpaErrSet (VPA_ERR *Err, int Code, const char *Field, uint32_t Value, size_t Pos)
{
  if (Err->Code == VPA_OK) {
    Err->Code  = Code;
    Err->Field = Field;
    Err->Value = Value;
    Err->Pos   = Pos;
  }
  return Code;
}

#define VPA_IVF_FILE_HEADER_BYTES   32u
#define VPA_IVF_FRAME_HEADER_BYTES  12u
#define VPA_IVF_MAGIC               "DKIF"
#define VPA_IVF_FOURCC              "AV01"
#define VPA_MD5_DIGEST_BYTES        16u
#define VPA_MD5_HEX_BYTES           33u  /* 32 位十六进制加结尾的 0 */
#define VPA_OBU_MAX_LEB128_BYTES     8u
#define VPA_MD5_TEXT_MAX_ENTRIES    64u  /* 一段向量的显示帧数上限 */
#define VPA_MAX_OPERATING_POINTS    32u  /* operating_points_cnt_minus_1 最大 31 */

/* 颜色配置里的几个取值（规范 6.4.2 的三张表）。没有 color_description 时三个字段
   都取「未指定」；另外两个标志由 choose_operating_point 决定取值，2 与规范的
   SELECT_* 相同，表示「由码流逐帧决定」。 */
#define VPA_CP_BT_709               1u
#define VPA_CP_UNSPECIFIED          2u
#define VPA_TC_SRGB                13u
#define VPA_TC_UNSPECIFIED          2u
#define VPA_MC_IDENTITY             0u
#define VPA_MC_UNSPECIFIED          2u
#define VPA_SELECT_SCREEN_TOOLS     2u
#define VPA_SELECT_INTEGER_MV       2u

/* AV1 规范的 obu_type：0 与 9～14 保留，15 是填充。 */
enum {
  VPA_OBU_SEQUENCE_HEADER        = 1,
  VPA_OBU_TEMPORAL_DELIMITER     = 2,
  VPA_OBU_FRAME_HEADER           = 3,
  VPA_OBU_TILE_GROUP             = 4,
  VPA_OBU_METADATA               = 5,
  VPA_OBU_FRAME                  = 6,
  VPA_OBU_REDUNDANT_FRAME_HEADER = 7,
  VPA_OBU_TILE_LIST              = 8,
  VPA_OBU_PADDING                = 15
};

/* ---- MD5（RFC 1321） ----------------------------------------------------------------------------------------- */

typedef struct {
  uint32_t State[4];
  uint64_t Bytes;
  uint8_t  Buf[64];
  size_t   BufLen;
} VPA_MD5;

static inline uint32_t
VpaMd5Rotl (uint32_t X, unsigned S)
{
  if (S == 0u) {
    return X;
  }
  return (X << S) | (X >> (32u - S));
}

/* 一个 64 字节分组：四轮各 16 步，常数 T[i] = floor(2^32 * abs(sin(i+1)))。 */
static inline void
VpaMd5Block (uint32_t State[4], const uint8_t Block[64])
{
  static const uint32_t K[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu,
    0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
    0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu,
    0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
    0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau,
    0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu,
    0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
    0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu,
    0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
    0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u,
    0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u,
    0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
    0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
    0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u
  };
  static const unsigned S[64] = {
    7u, 12u, 17u, 22u, 7u, 12u, 17u, 22u, 7u, 12u, 17u, 22u, 7u, 12u, 17u, 22u,
    5u, 9u,  14u, 20u, 5u, 9u,  14u, 20u, 5u, 9u,  14u, 20u, 5u, 9u,  14u, 20u,
    4u, 11u, 16u, 23u, 4u, 11u, 16u, 23u, 4u, 11u, 16u, 23u, 4u, 11u, 16u, 23u,
    6u, 10u, 15u, 21u, 6u, 10u, 15u, 21u, 6u, 10u, 15u, 21u, 6u, 10u, 15u, 21u
  };
  uint32_t M[16];
  uint32_t A = State[0];
  uint32_t B = State[1];
  uint32_t C = State[2];
  uint32_t D = State[3];
  unsigned I;

  for (I = 0u; I < 16u; I++) {
    M[I] = (uint32_t)Block[4u * I] |
           ((uint32_t)Block[4u * I + 1u] << 8) |
           ((uint32_t)Block[4u * I + 2u] << 16) |
           ((uint32_t)Block[4u * I + 3u] << 24);
  }
  for (I = 0u; I < 64u; I++) {
    uint32_t F;
    unsigned G;
    uint32_t T;
    uint32_t NewB;

    if (I < 16u) {
      F = (B & C) | (~B & D);
      G = I;
    } else if (I < 32u) {
      F = (B & D) | (C & ~D);
      G = (5u * I + 1u) & 15u;
    } else if (I < 48u) {
      F = B ^ C ^ D;
      G = (3u * I + 5u) & 15u;
    } else {
      F = C ^ (B | ~D);
      G = (7u * I) & 15u;
    }
    T = A + F + K[I] + M[G];
    NewB = B + VpaMd5Rotl (T, S[I]);
    A = D;
    D = C;
    C = B;
    B = NewB;
  }
  State[0] += A;
  State[1] += B;
  State[2] += C;
  State[3] += D;
}

static inline void
VpaMd5Init (VPA_MD5 *Ctx)
{
  Ctx->State[0] = 0x67452301u;
  Ctx->State[1] = 0xefcdab89u;
  Ctx->State[2] = 0x98badcfeu;
  Ctx->State[3] = 0x10325476u;
  Ctx->Bytes = 0u;
  Ctx->BufLen = 0u;
}

static inline void
VpaMd5Update (VPA_MD5 *Ctx, const uint8_t *Data, size_t Bytes)
{
  size_t Take;

  if (Bytes == 0u) {
    return;
  }
  Ctx->Bytes += (uint64_t)Bytes;
  if (Ctx->BufLen != 0u) {
    Take = 64u - Ctx->BufLen;
    if (Take > Bytes) {
      Take = Bytes;
    }
    memcpy (Ctx->Buf + Ctx->BufLen, Data, Take);
    Ctx->BufLen += Take;
    Data += Take;
    Bytes -= Take;
    if (Ctx->BufLen == 64u) {
      VpaMd5Block (Ctx->State, Ctx->Buf);
      Ctx->BufLen = 0u;
    }
  }
  while (Bytes >= 64u) {
    VpaMd5Block (Ctx->State, Data);
    Data += 64u;
    Bytes -= 64u;
  }
  if (Bytes != 0u) {
    memcpy (Ctx->Buf, Data, Bytes);
    Ctx->BufLen = Bytes;
  }
}

/* 收尾：补 0x80 与 0，直到长度按 64 取模余 56，再写 8 字节小端的位数。 */
static inline void
VpaMd5Final (VPA_MD5 *Ctx, uint8_t Digest[VPA_MD5_DIGEST_BYTES])
{
  uint64_t Bits = Ctx->Bytes * 8u;
  uint8_t Pad[72];
  size_t PadLen;
  unsigned I;

  memset (Pad, 0, sizeof (Pad));
  Pad[0] = 0x80u;
  PadLen = (Ctx->BufLen < 56u) ? (56u - Ctx->BufLen) : (120u - Ctx->BufLen);
  for (I = 0u; I < 8u; I++) {
    Pad[PadLen + I] = (uint8_t)(Bits >> (8u * I));
  }
  VpaMd5Update (Ctx, Pad, PadLen + 8u);
  for (I = 0u; I < 4u; I++) {
    Digest[4u * I]      = (uint8_t)(Ctx->State[I]);
    Digest[4u * I + 1u] = (uint8_t)(Ctx->State[I] >> 8);
    Digest[4u * I + 2u] = (uint8_t)(Ctx->State[I] >> 16);
    Digest[4u * I + 3u] = (uint8_t)(Ctx->State[I] >> 24);
  }
}

/* 16 字节摘要写成 32 位小写十六进制加结尾的 0；调用方给 33 字节。 */
static inline void
VpaMd5Hex (const uint8_t Digest[VPA_MD5_DIGEST_BYTES],
           char Hex[VPA_MD5_HEX_BYTES])
{
  static const char k_digits[] = "0123456789abcdef";
  unsigned I;

  for (I = 0u; I < VPA_MD5_DIGEST_BYTES; I++) {
    Hex[2u * I]      = k_digits[(Digest[I] >> 4) & 0x0fu];
    Hex[2u * I + 1u] = k_digits[Digest[I] & 0x0fu];
  }
  Hex[32] = '\0';
}

static inline void
VpaMd5Of (const uint8_t *Data, size_t Bytes, char Hex[VPA_MD5_HEX_BYTES])
{
  VPA_MD5 Ctx;
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];

  VpaMd5Init (&Ctx);
  VpaMd5Update (&Ctx, Data, Bytes);
  VpaMd5Final (&Ctx, Digest);
  VpaMd5Hex (Digest, Hex);
}

/* ---- IVF 容器 ------------------------------------------------------------------------------------------------ */

typedef struct {
  uint16_t Version;
  uint16_t HeaderBytes;
  uint8_t  FourCc[4];
  uint16_t Width;
  uint16_t Height;
  uint32_t Rate;
  uint32_t Scale;
  uint32_t FrameCount;
  uint32_t Unused;
  VPA_ERR  Err;
} VPA_IVF;

typedef struct {
  uint32_t        Bytes;      /* 本帧载荷的字节数 */
  uint64_t        Timestamp;  /* 帧头里的 8 字节时间戳 */
  const uint8_t  *Data;       /* 指向调用方缓冲里的本帧载荷 */
} VPA_IVF_FRAME;

static inline uint32_t
VpaLe32 (const uint8_t *P)
{
  return (uint32_t)P[0] | ((uint32_t)P[1] << 8) |
         ((uint32_t)P[2] << 16) | ((uint32_t)P[3] << 24);
}

static inline uint16_t
VpaLe16 (const uint8_t *P)
{
  return (uint16_t)((uint32_t)P[0] | ((uint32_t)P[1] << 8));
}

/* 解析 32 字节文件头。标记、fourcc、头长必须合法；版本、帧率与未用四字节只记录，
   不据此拒绝：IVF 对 AV1 的约定只固定标记、fourcc 与头长，其余字段没有定义取值范围。
   fourcc 由调用方给：AV1 的向量是 AV01，VP9 的 .ivf 是 VP90（libvpx 的容器用同一个
   32 字节文件头与 12 字节帧头）。 */
static inline int
VpaIvfParseFourCc (const uint8_t *Data, size_t Bytes, const uint8_t FourCc[4], VPA_IVF *Head)
{
  VpaErrClear (&Head->Err);
  if (Bytes < VPA_IVF_FILE_HEADER_BYTES) {
    return VpaErrSet (&Head->Err, VPA_ERR_TRUNC, "ivf.file_header",
                      (uint32_t)Bytes, 0u);
  }
  if (memcmp (Data, VPA_IVF_MAGIC, 4) != 0) {
    return VpaErrSet (&Head->Err, VPA_ERR_MAGIC, "ivf.magic", (uint32_t)Data[0], 0u);
  }
  if (memcmp (Data + 8, FourCc, 4) != 0) {
    return VpaErrSet (&Head->Err, VPA_ERR_MAGIC, "ivf.fourcc", VpaLe32 (Data + 8), 8u);
  }
  Head->Version     = VpaLe16 (Data + 4);
  Head->HeaderBytes = VpaLe16 (Data + 6);
  memcpy (Head->FourCc, Data + 8, 4);
  Head->Width       = VpaLe16 (Data + 12);
  Head->Height      = VpaLe16 (Data + 14);
  Head->Rate        = VpaLe32 (Data + 16);
  Head->Scale       = VpaLe32 (Data + 20);
  Head->FrameCount  = VpaLe32 (Data + 24);
  Head->Unused      = VpaLe32 (Data + 28);
  if ((Head->HeaderBytes < VPA_IVF_FILE_HEADER_BYTES) ||
      ((size_t)Head->HeaderBytes > Bytes)) {
    return VpaErrSet (&Head->Err, VPA_ERR_HEADER, "ivf.header_bytes",
                      (uint32_t)Head->HeaderBytes, 6u);
  }
  return VPA_OK;
}

/* 以 "AV01" 读文件头与帧表：AV1 向量的 fourcc 固定为 AV01。 */
static inline int
VpaIvfParse (const uint8_t *Data, size_t Bytes, VPA_IVF *Head)
{
  return VpaIvfParseFourCc (Data, Bytes, (const uint8_t *)VPA_IVF_FOURCC, Head);
}

/* 按给定 fourcc 解析文件头并按帧头依次取出每帧。帧头 12 字节：4 字节小端的载荷长度，
   8 字节小端的时间戳。帧数写进 Count，各帧的字节区间写进 Frames；调用方给
   的数组容量不小于文件头里的帧数，否则报 VPA_ERR_CAPACITY。缓冲里帧头或载荷
   越出末尾时报 VPA_ERR_TRUNC。帧尾之后是否还有字节由调用方决定，这里不拒绝。 */
static inline int
VpaIvfParseFramesFourCc (const uint8_t *Data, size_t Bytes, const uint8_t FourCc[4],
                         VPA_IVF *Head, VPA_IVF_FRAME *Frames, uint32_t Capacity, uint32_t *Count)
{
  size_t Cur;
  uint32_t I;
  int Rc = VpaIvfParseFourCc (Data, Bytes, FourCc, Head);

  *Count = 0u;
  if (Rc != VPA_OK) {
    return Rc;
  }
  if (Head->FrameCount > Capacity) {
    return VpaErrSet (&Head->Err, VPA_ERR_CAPACITY, "frames.capacity", Capacity, 0u);
  }
  Cur = (size_t)Head->HeaderBytes;
  for (I = 0u; I < Head->FrameCount; I++) {
    uint32_t Size;
    size_t Need;

    if ((Cur > Bytes) || ((Bytes - Cur) < VPA_IVF_FRAME_HEADER_BYTES)) {
      return VpaErrSet (&Head->Err, VPA_ERR_TRUNC, "ivf.frame_header", I, Cur);
    }
    Size = VpaLe32 (Data + Cur);
    Need = VPA_IVF_FRAME_HEADER_BYTES + (size_t)Size;
    if (Need > (Bytes - Cur)) {
      return VpaErrSet (&Head->Err, VPA_ERR_TRUNC, "ivf.frame_payload", Size, Cur);
    }
    Frames[I].Bytes = Size;
    Frames[I].Timestamp = (uint64_t)VpaLe32 (Data + Cur + 4) |
                          ((uint64_t)VpaLe32 (Data + Cur + 8) << 32);
    Frames[I].Data = Data + Cur + VPA_IVF_FRAME_HEADER_BYTES;
    Cur += Need;
  }
  *Count = Head->FrameCount;
  return VPA_OK;
}

/* 以 "AV01" 读帧表：AV1 向量的 fourcc 固定为 AV01，其余格式的容器（VP9 的 VP90）
   走 VpaIvfParseFramesFourCc。 */
static inline int
VpaIvfParseFrames (const uint8_t *Data, size_t Bytes, VPA_IVF *Head,
                   VPA_IVF_FRAME *Frames, uint32_t Capacity, uint32_t *Count)
{
  return VpaIvfParseFramesFourCc (Data, Bytes, (const uint8_t *)VPA_IVF_FOURCC, Head,
                                  Frames, Capacity, Count);
}

/* ---- OBU ------------------------------------------------------------------------------------------------------ */

typedef struct {
  uint32_t        Type;
  uint32_t        HasExtension;
  uint32_t        TemporalId;
  uint32_t        SpatialId;
  uint32_t        HasSizeField;
  uint32_t        Forbidden;
  uint32_t        Reserved;   /* 头里的保留位与扩展头的保留三位，按规范忽略 */
  uint32_t        Size;       /* 载荷字节数 */
  size_t          HeaderBytes;/* 头、扩展头与长度字段一共的字节数 */
  const uint8_t  *Payload;
  int             Skip;       /* 1：分隔符、填充、保留类型或增强层，不计入帧数据 */
  VPA_ERR         Err;
} VPA_OBU;

/* 解 Pos 处的一个 OBU。Next 给下一个 OBU 的偏移。禁止位为 1 时报 VPA_ERR_OBU：
   按规范它必须为 0。保留类型、填充、时间分隔符与增强层 OBU 不报错，只置 Skip
   由调用方跳过，这样整段缓冲仍能继续往后拆。obu_has_size_field 为 0 时载荷取到
   缓冲末尾：规范的低开销格式要求该位为 1，下载的向量都带长度字段，不走这条路。 */
static inline int
VpaObuNext (const uint8_t *Data, size_t Bytes, size_t Pos,
            VPA_OBU *Obu, size_t *Next)
{
  uint8_t H;
  uint8_t E;
  size_t Header;
  uint32_t Size;

  VpaErrClear (&Obu->Err);
  if (Pos >= Bytes) {
    return VpaErrSet (&Obu->Err, VPA_ERR_TRUNC, "obu.header", 0u, Pos);
  }
  H = Data[Pos];
  Obu->Forbidden = (uint32_t)((H >> 7) & 1u);
  Obu->Type = (uint32_t)((H >> 3) & 0x0fu);
  Obu->HasExtension = (uint32_t)((H >> 2) & 1u);
  Obu->HasSizeField = (uint32_t)((H >> 1) & 1u);
  Obu->Reserved = (uint32_t)(H & 1u);
  Obu->TemporalId = 0u;
  Obu->SpatialId = 0u;
  Header = 1u;
  if (Obu->Forbidden != 0u) {
    return VpaErrSet (&Obu->Err, VPA_ERR_OBU, "obu.obu_forbidden_bit", 1u, Pos);
  }
  if (Obu->HasExtension != 0u) {
    if ((Pos + 1u) >= Bytes) {
      return VpaErrSet (&Obu->Err, VPA_ERR_TRUNC, "obu.obu_extension_flag", 1u, Pos);
    }
    E = Data[Pos + 1u];
    Obu->TemporalId = (uint32_t)((E >> 5) & 7u);
    Obu->SpatialId = (uint32_t)((E >> 3) & 3u);
    Obu->Reserved |= (uint32_t)((E & 7u) << 1);
    Header = 2u;
  }
  if (Obu->HasSizeField != 0u) {
    uint64_t Value = 0u;
    unsigned I;
    int Closed = 0;

    for (I = 0u; I < VPA_OBU_MAX_LEB128_BYTES; I++) {
      uint8_t B;

      if ((Pos + Header) >= Bytes) {
        return VpaErrSet (&Obu->Err, VPA_ERR_TRUNC, "obu.obu_size", 0u, Pos + Header);
      }
      B = Data[Pos + Header];
      Header++;
      Value |= (uint64_t)(B & 0x7fu) << (7u * I);
      if ((B & 0x80u) == 0u) {
        Closed = 1;
        break;
      }
    }
    /* 8 字节都带续位，或值超过 32 位：规范不允许，也无法据此定位下一个 OBU。 */
    if ((Closed == 0) || (Value > 0xffffffffu)) {
      return VpaErrSet (&Obu->Err, VPA_ERR_LEB128, "obu.obu_size",
                        (Value > 0xffffffffu) ? 0xffffffffu : 0u, Pos);
    }
    Size = (uint32_t)Value;
  } else {
    size_t Rest = Bytes - Pos - Header;

    if (Rest > 0xffffffffu) {
      return VpaErrSet (&Obu->Err, VPA_ERR_LEB128, "obu.obu_size", 0xffffffffu, Pos);
    }
    Size = (uint32_t)Rest;
  }
  if ((Header > Bytes - Pos) || ((size_t)Size > Bytes - Pos - Header)) {
    return VpaErrSet (&Obu->Err, VPA_ERR_LEB128, "obu.obu_size", Size, Pos);
  }
  Obu->Size = Size;
  Obu->HeaderBytes = Header;
  Obu->Payload = Data + Pos + Header;
  *Next = Pos + Header + (size_t)Size;

  /* 保留类型 0、9～14、填充、时间分隔符，以及增强层的 OBU 都跳过。 */
  Obu->Skip = 0;
  if ((Obu->Type == 0u) || ((Obu->Type >= 9u) && (Obu->Type <= 14u)) ||
      (Obu->Type == VPA_OBU_PADDING) ||
      (Obu->Type == VPA_OBU_TEMPORAL_DELIMITER) ||
      (Obu->TemporalId != 0u) || (Obu->SpatialId != 0u)) {
    Obu->Skip = 1;
  }
  return VPA_OK;
}

/* 解 Pos 处的一个 OBU，Length 是外面给的这一个 OBU 的总长（附录 B 的 obu_length）；
   Length 为 0 表示外面不给长度，按 obu_size 取，没有 obu_size 时取到缓冲末尾。与
   VpaObuNext 的两处不同：
     - 有外部长度时核对头长加 obu_size 是否等于它（附录 B.3：两者都给出而不一致时码流
       无效），不一致时报 VPA_ERR_OBU，Value 是流里的 obu_size，Pos 是这个 OBU 的起点，
       由调用方连同外部长度一起写进原因；
     - temporal_id 或 spatial_id 不为 0 的 OBU 不置 Skip：哪些层属于选定的操作点由调用方
       按规范 5.3.1 的 drop_obu() 判，VpaObuNext 的"非 0 即跳过"只适用于只有一个操作点、
       没有增强层的向量。 */
static inline int
VpaObuNextLen (const uint8_t *Data, size_t Bytes, size_t Pos, size_t Length,
               VPA_OBU *Obu, size_t *Next)
{
  int Rc;

  if (Length != 0u) {
    if ((Pos > Bytes) || (Length > (Bytes - Pos))) {
      VpaErrClear (&Obu->Err);
      return VpaErrSet (&Obu->Err, VPA_ERR_TRUNC, "obu.obu_length", (uint32_t)Length, Pos);
    }
  }
  /* 缓冲截到这一个 OBU 的末尾：没有 obu_size 时 VpaObuNext 取的"剩余字节"就是
     obu_length 减头长（规范 5.3.1 的 obu_size = sz - 1 - obu_extension_flag）。 */
  Rc = VpaObuNext (Data, (Length != 0u) ? (Pos + Length) : Bytes, Pos, Obu, Next);
  if (Rc != VPA_OK) {
    return Rc;
  }
  if (Length != 0u) {
    if ((Obu->HeaderBytes + (size_t)Obu->Size) != Length) {
      return VpaErrSet (&Obu->Err, VPA_ERR_OBU, "obu.obu_size", Obu->Size, Pos);
    }
    *Next = Pos + Length;
  }
  /* 跳过规则与 VpaObuNext 相同，只是不含层的那一条。 */
  Obu->Skip = ((Obu->Type == 0u) || ((Obu->Type >= 9u) && (Obu->Type <= 14u)) ||
               (Obu->Type == VPA_OBU_PADDING) ||
               (Obu->Type == VPA_OBU_TEMPORAL_DELIMITER)) ? 1u : 0u;
  return VPA_OK;
}

/* 读一个 leb128（附录 B.2 的 temporal_unit_size、frame_unit_size 与 obu_length 都是它）。
   读到结尾字节时把位置推到它之后并返回 1；缓冲里字节不够或连续 8 个字节都带续位时返回 0
   （规范不允许，也无法据此定位下一个元素）。续位多于需要的位数是合法的写法（Argon 的错误
   套件就这样写），这里不作判断。 */
static inline int
VpaLeb128Read (const uint8_t *Data, size_t Bytes, size_t *Pos, uint64_t *Value)
{
  uint64_t V = 0u;
  unsigned I;

  for (I = 0u; I < VPA_OBU_MAX_LEB128_BYTES; I++) {
    uint8_t B;

    if ((*Pos + I) >= Bytes) {
      return 0;
    }
    B = Data[*Pos + I];
    V |= (uint64_t)(B & 0x7fu) << (7u * I);
    if ((B & 0x80u) == 0u) {
      *Pos += (size_t)I + 1u;
      *Value = V;
      return 1;
    }
  }
  return 0;
}

/* ---- 时间单元（规范 5.2、5.3.1 与附录 B.2） ------------------------------------------------------------------ */

/* 时间单元的封装形态：决定一个单元里 OBU 的长度从哪里来，也决定 -obu 参数能给出哪一种。 */
typedef enum {
  VPA_UNIT_IVF      = 0,  /* IVF 的一帧：每个 OBU 自带 obu_size */
  VPA_UNIT_ANNEXB   = 1,  /* 附录 B：temporal_unit_size、frame_unit_size 与 obu_length 给外部长度 */
  VPA_UNIT_SECTION5 = 2,  /* 低开销格式：以时间分隔符为界，每个 OBU 必须带 obu_size */
  VPA_UNIT_MATROSKA = 3   /* Matroska 的一个块：内容是低开销格式，块里没有时间分隔符 */
} VPA_UNIT_KIND;

/* 一个时间单元在整段缓冲里的区间。切法与 aomdec 每次解码调用送入的单位相同。 */
typedef struct {
  const uint8_t *Data;
  size_t         Bytes;
} VPA_TIME_UNIT;


/* ---- 序列头（规范 5.5） -------------------------------------------------------------------------------------- */

/* 序列头里后续部分要用的字段，按规范里的出现次序排。operation point 字段存
   minus_1 + 1（或参考个数多一），调用方不再自己加；可选段没有出现时存 0。
   操作点按规范最多 32 个（operating_points_cnt_minus_1 是 5 位），逐个存下来，
   本探针只按第 0 个操作点返回一组字段：下载的向量都只有一个操作点。 */
typedef struct {
  uint32_t SeqProfile;
  uint32_t StillPicture;
  uint32_t ReducedStillPictureHeader;

  uint32_t TimingInfoPresent;
  uint32_t NumUnitsInDisplayTick;
  uint32_t TimeScale;
  uint32_t EqualPictureInterval;
  uint32_t NumTicksPerPicture;      /* num_ticks_per_picture_minus_1 + 1；没有时为 0 */
  uint32_t DecoderModelInfoPresent;
  uint32_t BufferDelayLengthMinus1;
  uint32_t NumUnitsInDecodingTick;
  uint32_t BufferRemovalTimeLengthMinus1;
  uint32_t FramePresentationTimeLengthMinus1;
  uint32_t InitialDisplayDelayPresent;
  uint32_t OperatingPointsCntMinus1;
  uint32_t OperatingPointIdc[VPA_MAX_OPERATING_POINTS];
  uint32_t SeqLevelIdx[VPA_MAX_OPERATING_POINTS];
  uint32_t SeqTier[VPA_MAX_OPERATING_POINTS];
  uint32_t DecoderModelPresent[VPA_MAX_OPERATING_POINTS];
  uint32_t DecoderBufferDelay[VPA_MAX_OPERATING_POINTS];
  uint32_t EncoderBufferDelay[VPA_MAX_OPERATING_POINTS];
  uint32_t LowDelayMode[VPA_MAX_OPERATING_POINTS];
  uint32_t InitialDisplayDelay[VPA_MAX_OPERATING_POINTS]; /* minus_1 + 1；没有时为 0 */

  uint32_t FrameWidthBits;          /* frame_width_bits_minus_1 + 1 */
  uint32_t FrameHeightBits;
  uint32_t MaxFrameWidth;           /* max_frame_width_minus_1 + 1 */
  uint32_t MaxFrameHeight;
  uint32_t FrameIdNumbersPresent;
  uint32_t DeltaFrameIdLength;      /* delta_frame_id_length_minus_2 + 2 */
  uint32_t AdditionalFrameIdLength; /* additional_frame_id_length_minus_1 + 1 */
  uint32_t Use128x128Superblock;
  uint32_t EnableFilterIntra;
  uint32_t EnableIntraEdgeFilter;
  uint32_t EnableInterintraCompound;
  uint32_t EnableMaskedCompound;
  uint32_t EnableWarpedMotion;
  uint32_t EnableDualFilter;
  uint32_t EnableOrderHint;
  uint32_t EnableJntComp;
  uint32_t EnableRefFrameMvs;
  uint32_t SeqForceScreenContentTools;
  uint32_t SeqForceIntegerMv;
  uint32_t OrderHintBits;
  uint32_t EnableSuperres;
  uint32_t EnableCdef;
  uint32_t EnableRestoration;

  uint32_t BitDepth;
  uint32_t MonoChrome;
  uint32_t ColorDescriptionPresent;
  uint32_t ColorPrimaries;
  uint32_t TransferCharacteristics;
  uint32_t MatrixCoefficients;
  uint32_t ColorRange;
  uint32_t SubsamplingX;
  uint32_t SubsamplingY;
  uint32_t ChromaSamplePosition;
  uint32_t SeparateUvDeltaQ;
  uint32_t FilmGrainParamsPresent;

  VPA_ERR  Err;
} VPA_SEQ_HEADER;

/* 位读取器：从高位起按位读无符号整数。Field 由调用方在每组语法元素之前设置，
   读不过载荷末尾时随原因一起报出，便于对照码流。 */
typedef struct {
  const uint8_t *Data;
  size_t         Bytes;
  size_t         BitPos;
  const char    *Field;
  int            Err;
} VPA_BITS;

static inline void
VpaBitsInit (VPA_BITS *R, const uint8_t *Data, size_t Bytes)
{
  R->Data   = Data;
  R->Bytes  = Bytes;
  R->BitPos = 0u;
  R->Field  = "sequence_header";
  R->Err    = VPA_OK;
}

/* 读 N 位（0～32）。越界时置 VPA_ERR_TRUNC 并返回 0，位置停在最后一个读到的位之后。 */
static inline uint32_t
VpaBitsRead (VPA_BITS *R, unsigned N)
{
  uint32_t Value = 0u;
  unsigned I;

  if ((N > 32u) || (N > (R->Bytes * 8u) - R->BitPos)) {
    R->Err = VPA_ERR_TRUNC;
    return 0u;
  }
  for (I = 0u; I < N; I++) {
    size_t Bit = R->BitPos + I;

    Value = (Value << 1) | (uint32_t)((R->Data[Bit >> 3] >> (7u - (Bit & 7u))) & 1u);
  }
  R->BitPos += N;
  return Value;
}

/* uvlc()：先数前导 0，再接同样多位。前导 0 到 32 个时值加 1 溢出 32 位，按范围外拒绝。 */
static inline uint32_t
VpaBitsUvlc (VPA_BITS *R)
{
  unsigned Zeros = 0u;
  uint32_t Rest;

  while (Zeros < 32u) {
    if (VpaBitsRead (R, 1u) != 0u) {
      break;
    }
    if (R->Err != VPA_OK) {
      return 0u;
    }
    Zeros++;
  }
  if (Zeros == 32u) {
    R->Err = VPA_ERR_RANGE;
    return 0u;
  }
  Rest = VpaBitsRead (R, Zeros);
  if (R->Err != VPA_OK) {
    return 0u;
  }
  return (uint32_t)(((uint64_t)1u << Zeros) - 1u + Rest);
}

/* su(n)：把 n 位无符号数按最高位当符号位解释（规范 4.10.6）。 */
static inline int32_t
VpaBitsSu (VPA_BITS *R, unsigned N)
{
  uint32_t Value = VpaBitsRead (R, N);
  uint32_t SignMask;

  if (N == 0u) {
    return 0;
  }
  SignMask = 1u << (N - 1u);
  if ((Value & SignMask) != 0u) {
    return (int32_t)Value - (int32_t)(2u * SignMask);
  }
  return (int32_t)Value;
}

/* ns(n)：n 个取值的非对称编码（规范 4.10.7）。n 为 0 时没有合法取值。 */
static inline uint32_t
VpaBitsNs (VPA_BITS *R, uint32_t N)
{
  uint32_t W = 0u;
  uint32_t M;
  uint32_t V;

  if (N == 0u) {
    R->Err = VPA_ERR_RANGE;
    return 0u;
  }
  while ((N >> W) != 0u) {
    W++;
  }
  M = (1u << W) - N;
  V = VpaBitsRead (R, W - 1u);
  if (R->Err != VPA_OK) {
    return 0u;
  }
  if (V < M) {
    return V;
  }
  {
    uint32_t Extra = VpaBitsRead (R, 1u);

    if (R->Err != VPA_OK) {
      return 0u;
    }
    return (V << 1) - M + Extra;
  }
}

static inline uint32_t
VpaMinU32 (uint32_t A, uint32_t B)
{
  return (A < B) ? A : B;
}

static inline uint32_t
VpaMaxU32 (uint32_t A, uint32_t B)
{
  return (A > B) ? A : B;
}

static inline int32_t
VpaClip3 (int32_t Low, int32_t High, int32_t Value)
{
  if (Value < Low) {
    return Low;
  }
  if (Value > High) {
    return High;
  }
  return Value;
}

/* color_config()。profile 0 已在前面的检查里核过，所以高位深只有 8 与 10 两种结果，
   子采样固定 4:2:0，单色一出现即拒绝：库只出 NV12 与 P010，单色没有色度平面。 */
static inline int
VpaSeqColorConfig (VPA_BITS *R, VPA_SEQ_HEADER *Seq)
{
  R->Field = "high_bitdepth";
  Seq->BitDepth = (VpaBitsRead (R, 1u) != 0u) ? 10u : 8u;
  if (R->Err != VPA_OK) {
    return VPA_ERR_TRUNC;
  }
  /* 十二位只在 profile 2 出现，而 profile 2 已在读到时拒绝；这一行把范围写明。 */
  if ((Seq->BitDepth != 8u) && (Seq->BitDepth != 10u)) {
    return VpaErrSet (&Seq->Err, VPA_ERR_BITDEPTH, "BitDepth", Seq->BitDepth, R->BitPos);
  }
  R->Field = "mono_chrome";
  Seq->MonoChrome = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VPA_ERR_TRUNC;
  }
  if (Seq->MonoChrome != 0u) {
    return VpaErrSet (&Seq->Err, VPA_ERR_MONO, "mono_chrome", 1u, R->BitPos);
  }

  R->Field = "color_description_present_flag";
  Seq->ColorDescriptionPresent = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VPA_ERR_TRUNC;
  }
  if (Seq->ColorDescriptionPresent != 0u) {
    R->Field = "color_primaries";
    Seq->ColorPrimaries = VpaBitsRead (R, 8u);
    R->Field = "transfer_characteristics";
    Seq->TransferCharacteristics = VpaBitsRead (R, 8u);
    R->Field = "matrix_coefficients";
    Seq->MatrixCoefficients = VpaBitsRead (R, 8u);
    if (R->Err != VPA_OK) {
      return VPA_ERR_TRUNC;
    }
  } else {
    Seq->ColorPrimaries          = VPA_CP_UNSPECIFIED;
    Seq->TransferCharacteristics = VPA_TC_UNSPECIFIED;
    Seq->MatrixCoefficients      = VPA_MC_UNSPECIFIED;
  }

  /* BT.709 的 sRGB 传输加恒等矩阵表示 RGB，取值范围固定为全范围，不读 color_range。 */
  if ((Seq->ColorPrimaries == VPA_CP_BT_709) &&
      (Seq->TransferCharacteristics == VPA_TC_SRGB) &&
      (Seq->MatrixCoefficients == VPA_MC_IDENTITY)) {
    Seq->ColorRange = 1u;
    Seq->SubsamplingX = 0u;
    Seq->SubsamplingY = 0u;
  } else {
    R->Field = "color_range";
    Seq->ColorRange = VpaBitsRead (R, 1u);
    Seq->SubsamplingX = 1u;
    Seq->SubsamplingY = 1u;
    R->Field = "chroma_sample_position";
    Seq->ChromaSamplePosition = VpaBitsRead (R, 2u);
  }
  R->Field = "separate_uv_delta_q";
  Seq->SeparateUvDeltaQ = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VPA_ERR_TRUNC;
  }
  return VPA_OK;
}

/* 解析序列头载荷（规范 5.5 的 sequence_header_obu）。载荷末尾的补位（5.3.4 的
   trailing_bits）不核：语法元素用不到的位一律不看，编码器写一个 1 加若干 0 即可。
   范围外只拒三处：profile 不是 0、位深不是 8 与 10、单色。 */
static inline int
VpaSeqHeaderParse (const uint8_t *Payload, size_t Bytes, VPA_SEQ_HEADER *Seq)
{
  VPA_BITS R;
  uint32_t Op;
  uint32_t I;
  int Rc;

  /* 全清 0 也就把 Err 清成 VPA_OK（Field 为 NULL）。 */
  memset (Seq, 0, sizeof (*Seq));
  VpaBitsInit (&R, Payload, Bytes);

  R.Field = "seq_profile";
  Seq->SeqProfile = VpaBitsRead (&R, 3u);
  if (R.Err != VPA_OK) {
    goto trunc;
  }
  if (Seq->SeqProfile != 0u) {
    return VpaErrSet (&Seq->Err, VPA_ERR_PROFILE, "seq_profile", Seq->SeqProfile, R.BitPos);
  }
  R.Field = "still_picture";
  Seq->StillPicture = VpaBitsRead (&R, 1u);
  R.Field = "reduced_still_picture_header";
  Seq->ReducedStillPictureHeader = VpaBitsRead (&R, 1u);
  if (R.Err != VPA_OK) {
    goto trunc;
  }

  if (Seq->ReducedStillPictureHeader != 0u) {
    R.Field = "seq_level_idx";
    Seq->SeqLevelIdx[0] = VpaBitsRead (&R, 5u);
    Seq->OperatingPointsCntMinus1 = 0u;
  } else {
    R.Field = "timing_info_present_flag";
    Seq->TimingInfoPresent = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
    if (Seq->TimingInfoPresent != 0u) {
      R.Field = "num_units_in_display_tick";
      Seq->NumUnitsInDisplayTick = VpaBitsRead (&R, 32u);
      R.Field = "time_scale";
      Seq->TimeScale = VpaBitsRead (&R, 32u);
      R.Field = "equal_picture_interval";
      Seq->EqualPictureInterval = VpaBitsRead (&R, 1u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
      if (Seq->EqualPictureInterval != 0u) {
        R.Field = "num_ticks_per_picture_minus_1";
        Seq->NumTicksPerPicture = VpaBitsUvlc (&R) + 1u;
        if (R.Err != VPA_OK) {
          goto trunc;
        }
      }
      R.Field = "decoder_model_info_present_flag";
      Seq->DecoderModelInfoPresent = VpaBitsRead (&R, 1u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
      if (Seq->DecoderModelInfoPresent != 0u) {
        R.Field = "buffer_delay_length_minus_1";
        Seq->BufferDelayLengthMinus1 = VpaBitsRead (&R, 5u);
        R.Field = "num_units_in_decoding_tick";
        Seq->NumUnitsInDecodingTick = VpaBitsRead (&R, 32u);
        R.Field = "buffer_removal_time_length_minus_1";
        Seq->BufferRemovalTimeLengthMinus1 = VpaBitsRead (&R, 5u);
        R.Field = "frame_presentation_time_length_minus_1";
        Seq->FramePresentationTimeLengthMinus1 = VpaBitsRead (&R, 5u);
        if (R.Err != VPA_OK) {
          goto trunc;
        }
      }
    }
    R.Field = "initial_display_delay_present_flag";
    Seq->InitialDisplayDelayPresent = VpaBitsRead (&R, 1u);
    R.Field = "operating_points_cnt_minus_1";
    Seq->OperatingPointsCntMinus1 = VpaBitsRead (&R, 5u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
    for (I = 0u; I <= Seq->OperatingPointsCntMinus1; I++) {
      R.Field = "operating_point_idc";
      Seq->OperatingPointIdc[I] = VpaBitsRead (&R, 12u);
      R.Field = "seq_level_idx";
      Seq->SeqLevelIdx[I] = VpaBitsRead (&R, 5u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
      if (Seq->SeqLevelIdx[I] > 7u) {
        R.Field = "seq_tier";
        Seq->SeqTier[I] = VpaBitsRead (&R, 1u);
        if (R.Err != VPA_OK) {
          goto trunc;
        }
      }
      if (Seq->DecoderModelInfoPresent != 0u) {
        R.Field = "decoder_model_present_for_this_op";
        Seq->DecoderModelPresent[I] = VpaBitsRead (&R, 1u);
        if (R.Err != VPA_OK) {
          goto trunc;
        }
        if (Seq->DecoderModelPresent[I] != 0u) {
          R.Field = "decoder_buffer_delay";
          Seq->DecoderBufferDelay[I] = VpaBitsRead (&R, Seq->BufferDelayLengthMinus1 + 1u);
          R.Field = "encoder_buffer_delay";
          Seq->EncoderBufferDelay[I] = VpaBitsRead (&R, Seq->BufferDelayLengthMinus1 + 1u);
          R.Field = "low_delay_mode_flag";
          Seq->LowDelayMode[I] = VpaBitsRead (&R, 1u);
          if (R.Err != VPA_OK) {
            goto trunc;
          }
        }
      }
      if (Seq->InitialDisplayDelayPresent != 0u) {
        R.Field = "initial_display_delay_present_for_this_op";
        Op = VpaBitsRead (&R, 1u);
        if (R.Err != VPA_OK) {
          goto trunc;
        }
        if (Op != 0u) {
          R.Field = "initial_display_delay_minus_1";
          Seq->InitialDisplayDelay[I] = VpaBitsRead (&R, 4u) + 1u;
          if (R.Err != VPA_OK) {
            goto trunc;
          }
        }
      }
    }
  }

  R.Field = "frame_width_bits_minus_1";
  Seq->FrameWidthBits = VpaBitsRead (&R, 4u) + 1u;
  R.Field = "frame_height_bits_minus_1";
  Seq->FrameHeightBits = VpaBitsRead (&R, 4u) + 1u;
  if (R.Err != VPA_OK) {
    goto trunc;
  }
  R.Field = "max_frame_width_minus_1";
  Seq->MaxFrameWidth = VpaBitsRead (&R, Seq->FrameWidthBits) + 1u;
  R.Field = "max_frame_height_minus_1";
  Seq->MaxFrameHeight = VpaBitsRead (&R, Seq->FrameHeightBits) + 1u;
  if (R.Err != VPA_OK) {
    goto trunc;
  }
  if (Seq->ReducedStillPictureHeader == 0u) {
    R.Field = "frame_id_numbers_present_flag";
    Seq->FrameIdNumbersPresent = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  }
  if (Seq->FrameIdNumbersPresent != 0u) {
    R.Field = "delta_frame_id_length_minus_2";
    Seq->DeltaFrameIdLength = VpaBitsRead (&R, 4u) + 2u;
    R.Field = "additional_frame_id_length_minus_1";
    Seq->AdditionalFrameIdLength = VpaBitsRead (&R, 3u) + 1u;
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  }
  R.Field = "use_128x128_superblock";
  Seq->Use128x128Superblock = VpaBitsRead (&R, 1u);
  R.Field = "enable_filter_intra";
  Seq->EnableFilterIntra = VpaBitsRead (&R, 1u);
  R.Field = "enable_intra_edge_filter";
  Seq->EnableIntraEdgeFilter = VpaBitsRead (&R, 1u);
  if (R.Err != VPA_OK) {
    goto trunc;
  }

  if (Seq->ReducedStillPictureHeader != 0u) {
    Seq->SeqForceScreenContentTools = VPA_SELECT_SCREEN_TOOLS;
    Seq->SeqForceIntegerMv          = VPA_SELECT_INTEGER_MV;
    Seq->OrderHintBits              = 0u;
  } else {
    R.Field = "enable_interintra_compound";
    Seq->EnableInterintraCompound = VpaBitsRead (&R, 1u);
    R.Field = "enable_masked_compound";
    Seq->EnableMaskedCompound = VpaBitsRead (&R, 1u);
    R.Field = "enable_warped_motion";
    Seq->EnableWarpedMotion = VpaBitsRead (&R, 1u);
    R.Field = "enable_dual_filter";
    Seq->EnableDualFilter = VpaBitsRead (&R, 1u);
    R.Field = "enable_order_hint";
    Seq->EnableOrderHint = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
    if (Seq->EnableOrderHint != 0u) {
      R.Field = "enable_jnt_comp";
      Seq->EnableJntComp = VpaBitsRead (&R, 1u);
      R.Field = "enable_ref_frame_mvs";
      Seq->EnableRefFrameMvs = VpaBitsRead (&R, 1u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
    }
    R.Field = "seq_choose_screen_content_tools";
    Op = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
    if (Op != 0u) {
      Seq->SeqForceScreenContentTools = VPA_SELECT_SCREEN_TOOLS;
    } else {
      R.Field = "seq_force_screen_content_tools";
      Seq->SeqForceScreenContentTools = VpaBitsRead (&R, 1u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
    }
    if (Seq->SeqForceScreenContentTools > 0u) {
      R.Field = "seq_choose_integer_mv";
      Op = VpaBitsRead (&R, 1u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
      if (Op != 0u) {
        Seq->SeqForceIntegerMv = VPA_SELECT_INTEGER_MV;
      } else {
        R.Field = "seq_force_integer_mv";
        Seq->SeqForceIntegerMv = VpaBitsRead (&R, 1u);
        if (R.Err != VPA_OK) {
          goto trunc;
        }
      }
    } else {
      Seq->SeqForceIntegerMv = VPA_SELECT_INTEGER_MV;
    }
    if (Seq->EnableOrderHint != 0u) {
      R.Field = "order_hint_bits_minus_1";
      Seq->OrderHintBits = VpaBitsRead (&R, 3u) + 1u;
      if (R.Err != VPA_OK) {
        goto trunc;
      }
    }
  }

  R.Field = "enable_superres";
  Seq->EnableSuperres = VpaBitsRead (&R, 1u);
  R.Field = "enable_cdef";
  Seq->EnableCdef = VpaBitsRead (&R, 1u);
  R.Field = "enable_restoration";
  Seq->EnableRestoration = VpaBitsRead (&R, 1u);
  if (R.Err != VPA_OK) {
    goto trunc;
  }
  Rc = VpaSeqColorConfig (&R, Seq);
  if (Rc == VPA_ERR_TRUNC) {
    goto trunc;
  }
  if (Rc != VPA_OK) {
    return Rc;   /* profile、位深与单色的原因已写进 Seq->Err */
  }
  R.Field = "film_grain_params_present";
  Seq->FilmGrainParamsPresent = VpaBitsRead (&R, 1u);
  if (R.Err != VPA_OK) {
    goto trunc;
  }
  return VPA_OK;

trunc:
  return VpaErrSet (&Seq->Err, R.Err, R.Field, 0u, R.BitPos);
}

/* 从一个 OBU 取序列头。类型不是序列头时报 VPA_ERR_OBU：调用方按类型分派之后就
   不该再走错，这一条用于核对分派。 */
static inline int
VpaSeqHeaderFromObu (const VPA_OBU *Obu, VPA_SEQ_HEADER *Seq)
{
  if (Obu->Type != VPA_OBU_SEQUENCE_HEADER) {
    memset (Seq, 0, sizeof (*Seq));
    return VpaErrSet (&Seq->Err, VPA_ERR_OBU, "obu.obu_type", Obu->Type, 0u);
  }
  return VpaSeqHeaderParse (Obu->Payload, (size_t)Obu->Size, Seq);
}

/* ---- 帧头的前半（规范 5.9.1～5.9.10、7.8） -------------------------------------------------------------------- */

#define VPA_NUM_REF_FRAMES       8u
#define VPA_REFS_PER_FRAME       7u
#define VPA_PRIMARY_REF_NONE     7u
#define VPA_SURFACE_POOL        10u  /* 表面池上限：八个参考槽、当前帧与一个余量 */
#define VPA_NO_SURFACE         255u  /* 参考槽空，还没有解进表面 */
#define VPA_INVALID_TEXTURE    0xFFu /* DXVA 的 Index 与 RefFrameMapTextureIndex 对无效槽的取值 */
#define VPA_SUPERRES_NUM         8u
#define VPA_SUPERRES_DENOM_MIN   9u
#define VPA_SUPERRES_DENOM_BITS  3u
#define VPA_FRAME_ID_MAX_BITS   16u

/* 帧头的后半与 tile 组用到的常量（规范第 3 节的符号表）。 */
#define VPA_MAX_SEGMENTS              8u
#define VPA_SEG_LVL_MAX               8u
#define VPA_TOTAL_REFS_PER_FRAME      8u
#define VPA_MAX_LOOP_FILTER          63
#define VPA_MAX_TILE_COLS            64u
#define VPA_MAX_TILE_ROWS            64u
#define VPA_MAX_TILES               128u
#define VPA_MAX_TILE_WIDTH         4096u
#define VPA_MAX_TILE_AREA        (4096u * 2304u)
#define VPA_RESTORATION_TILESIZE_MAX 256u
#define VPA_WARPEDMODEL_PREC_BITS     16u
#define VPA_GM_ABS_ALPHA_BITS         12u
#define VPA_GM_ALPHA_PREC_BITS        15u
#define VPA_GM_ABS_TRANS_BITS         12u
#define VPA_GM_TRANS_PREC_BITS         6u
#define VPA_GM_ABS_TRANS_ONLY_BITS     9u
#define VPA_GM_TRANS_ONLY_PREC_BITS    3u
#define VPA_MAX_GRAIN_Y_POINTS        14u
#define VPA_MAX_GRAIN_CB_POINTS       10u
#define VPA_MAX_GRAIN_CR_POINTS       10u
#define VPA_MAX_AR_COEFFS_Y           24u
#define VPA_MAX_AR_COEFFS_CHROMA      25u
#define VPA_CDEF_STRENGTHS             8u  /* 1 << cdef_bits 的最大值 */

/* 分段特征的下标（规范 6.8.16 的 SEG_LVL_*）。 */
enum {
  VPA_SEG_LVL_ALT_Q      = 0,
  VPA_SEG_LVL_ALT_LF_Y_V = 1,
  VPA_SEG_LVL_ALT_LF_Y_H = 2,
  VPA_SEG_LVL_ALT_LF_U   = 3,
  VPA_SEG_LVL_ALT_LF_V   = 4,
  VPA_SEG_LVL_REF_FRAME  = 5,
  VPA_SEG_LVL_SKIP       = 6,
  VPA_SEG_LVL_GLOBALMV   = 7
};

/* 全局运动的模型（规范 6.8.18 的 GmType）。 */
enum {
  VPA_GM_IDENTITY    = 0,
  VPA_GM_TRANSLATION = 1,
  VPA_GM_ROTZOOM     = 2,
  VPA_GM_AFFINE      = 3
};

/* 环路恢复的类型（规范 6.10.15 的 FrameRestorationType）。 */
enum {
  VPA_RESTORE_NONE       = 0,
  VPA_RESTORE_WIENER     = 1,
  VPA_RESTORE_SGRPROJ    = 2,
  VPA_RESTORE_SWITCHABLE = 3
};

/* TxMode 的取值（规范 6.8.21）。 */
enum {
  VPA_TX_MODE_ONLY_4X4 = 0,
  VPA_TX_MODE_LARGEST  = 1,
  VPA_TX_MODE_SELECT   = 2
};

/* frame_type 的取值（规范 6.8.2）。 */
enum {
  VPA_FRAME_TYPE_KEY        = 0,
  VPA_FRAME_TYPE_INTER      = 1,
  VPA_FRAME_TYPE_INTRA_ONLY = 2,
  VPA_FRAME_TYPE_SWITCH     = 3
};

/* 参考帧类型的下标（规范 6.10.24 的 RefFrame[0] 表）。 */
enum {
  VPA_INTRA_FRAME   = 0,
  VPA_LAST_FRAME    = 1,
  VPA_LAST2_FRAME   = 2,
  VPA_LAST3_FRAME   = 3,
  VPA_GOLDEN_FRAME  = 4,
  VPA_BWDREF_FRAME  = 5,
  VPA_ALTREF2_FRAME = 6,
  VPA_ALTREF_FRAME  = 7
};

/* interpolation_filter 的取值（规范 6.8.9）。 */
#define VPA_INTERP_SWITCHABLE    4u

/* 本段读到哪一处为止。帧内帧停在 allow_intrabc，帧间帧停在 interpolation_filter，
   show_existing_frame 停在 frame_to_show_map_idx；后半读完整个非压缩头时置 END。 */
enum {
  VPA_FRAME_STOP_INTRAB   = 1,
  VPA_FRAME_STOP_INTERP   = 2,
  VPA_FRAME_STOP_EXISTING = 3,
  VPA_FRAME_STOP_END      = 4
};

/* ---- 帧头后半与 tile 组的字段（规范 5.9.11～5.9.30、5.11.1） -------------------------------- */

/* tile_info（规范 5.9.15）。MiColStarts 与 MiRowStarts 是各 tile 边界在 4 像素单位下的
   坐标，末项是整帧的边界；DXVA 的 tiles.widths 与 heights 按相邻两项之差右移 SbShift 得到。
   只有一个 tile 时不读 tile_size_bytes_minus_1，TileSizeBytes 记 4（与 MPP 的缺省相同，
   tile 组也用不到这一项）[推断]。 */
typedef struct {
  uint32_t UniformTileSpacingFlag;
  uint32_t SbCols;
  uint32_t SbRows;
  uint32_t SbShift;
  uint32_t TileColsLog2;
  uint32_t TileRowsLog2;
  uint32_t TileCols;
  uint32_t TileRows;
  uint32_t ContextUpdateTileId;
  uint32_t TileSizeBytes;
  uint32_t MiColStarts[VPA_MAX_TILE_COLS + 1u];
  uint32_t MiRowStarts[VPA_MAX_TILE_ROWS + 1u];
} VPA_TILE_INFO;

/* quantization_params（规范 5.9.12）。不用量化矩阵时三个 qm 记 0，填写 DXVA 时换成 0xFF。 */
typedef struct {
  uint32_t BaseQIdx;
  int32_t  DeltaQYDc;
  int32_t  DeltaQUDc;
  int32_t  DeltaQUAc;
  int32_t  DeltaQVDc;
  int32_t  DeltaQVAc;
  uint32_t DiffUvDelta;
  uint32_t UsingQmatrix;
  uint32_t QmY;
  uint32_t QmU;
  uint32_t QmV;
} VPA_QUANT;

/* segmentation_params（规范 5.9.14）。FeatureData 存 Clip3 之后的值。 */
typedef struct {
  uint32_t Enabled;
  uint32_t UpdateMap;
  uint32_t TemporalUpdate;
  uint32_t UpdateData;
  uint32_t FeatureEnabled[VPA_MAX_SEGMENTS][VPA_SEG_LVL_MAX];
  int32_t  FeatureData[VPA_MAX_SEGMENTS][VPA_SEG_LVL_MAX];
  uint32_t LastActiveSegId;
  uint32_t SegIdPreSkip;
} VPA_SEGMENTATION;

/* loop_filter_params（规范 5.9.11）。RefDeltas 按参考帧类型的下标排，INTRA 在 0。 */
typedef struct {
  uint32_t Level[4];
  uint32_t Sharpness;
  uint32_t DeltaEnabled;
  uint32_t DeltaUpdate;
  int32_t  RefDeltas[VPA_TOTAL_REFS_PER_FRAME];
  int32_t  ModeDeltas[2];
} VPA_LOOP_FILTER;

/* cdef_params（规范 5.9.19）。Damping 是规范变量 CdefDamping（cdef_damping_minus_3 + 3）；
   两个 sec strength 存读到的两位原值，规范在语法里把 3 加 1 是解码过程的值，
   DXVA 与硬件寄存器都只放两位原值。 */
typedef struct {
  uint32_t Damping;
  uint32_t Bits;
  uint32_t YPriStrength[VPA_CDEF_STRENGTHS];
  uint32_t YSecStrength[VPA_CDEF_STRENGTHS];
  uint32_t UvPriStrength[VPA_CDEF_STRENGTHS];
  uint32_t UvSecStrength[VPA_CDEF_STRENGTHS];
} VPA_CDEF;

/* lr_params（规范 5.9.20）。FrameRestorationType 是重映射之后的值。 */
typedef struct {
  uint32_t FrameRestorationType[3];
  uint32_t UsesLr;
  uint32_t UsesChromaLr;
  uint32_t UnitShift;
  uint32_t UvShift;
  uint32_t LoopRestorationSize[3];
} VPA_LR;

/* global_motion_params（规范 5.9.24）。下标 0～6 对应 LAST 到 ALTREF，与 DXVA 的
   frame_refs[7] 同序；恒等模型的 Params 是规范给的初值（第 2 个分量为 1 << 16）。 */
typedef struct {
  uint32_t GmType[VPA_REFS_PER_FRAME];
  int32_t  Params[VPA_REFS_PER_FRAME][6];
} VPA_GLOBAL_MOTION;

/* film_grain_params（规范 5.9.30）。update_grain 为 0 时其余参数取自参考槽保存的那一份，
   grain_seed 保留本帧读到的值。 */
typedef struct {
  uint32_t ApplyGrain;
  uint32_t UpdateGrain;
  uint32_t FilmGrainParamsRefIdx;
  uint32_t GrainSeed;
  uint32_t ChromaScalingFromLuma;
  uint32_t NumYPoints;
  uint32_t PointYValue[VPA_MAX_GRAIN_Y_POINTS];
  uint32_t PointYScaling[VPA_MAX_GRAIN_Y_POINTS];
  uint32_t NumCbPoints;
  uint32_t PointCbValue[VPA_MAX_GRAIN_CB_POINTS];
  uint32_t PointCbScaling[VPA_MAX_GRAIN_CB_POINTS];
  uint32_t NumCrPoints;
  uint32_t PointCrValue[VPA_MAX_GRAIN_CR_POINTS];
  uint32_t PointCrScaling[VPA_MAX_GRAIN_CR_POINTS];
  uint32_t GrainScalingMinus8;
  uint32_t ArCoeffLag;
  uint32_t ArCoeffsYPlus128[VPA_MAX_AR_COEFFS_Y];
  uint32_t ArCoeffsCbPlus128[VPA_MAX_AR_COEFFS_CHROMA];
  uint32_t ArCoeffsCrPlus128[VPA_MAX_AR_COEFFS_CHROMA];
  uint32_t ArCoeffShiftMinus6;
  uint32_t GrainScaleShift;
  uint32_t CbMult;
  uint32_t CbLumaMult;
  uint32_t CbOffset;
  uint32_t CrMult;
  uint32_t CrLumaMult;
  uint32_t CrOffset;
  uint32_t OverlapFlag;
  uint32_t ClipToRestrictedRange;
} VPA_FILM_GRAIN;

/* 参考帧状态。前半用 set_frame_refs 的 order hint 与 frame_size_with_refs 的尺寸；后半
   用上一帧保存的环路滤波、分段、全局运动与颗粒参数（规范 7.21 的 load_previous 与
   load_grain_params）。写回按规范 7.20：本帧解完之后把元数据与这几份参数写进
   refresh_frame_flags 指到的槽，由 VpaRefStateUpdate 做；VpaFrameBuild 在填完 DXVA 之后
   调用它，解析函数只读这份状态。
   槽到表面号的映射是 SlotSurface，槽空时为 VPA_NO_SURFACE。规范 7.20 保存的 RefFrameWidth、
   RefMiCols、RefMiRows、RefSubsamplingX/Y、RefBitDepth 与 SavedOrderHints 也在这里，供
   show_existing_frame 与后续帧的推导使用。FrameNumber 是已填写的帧数，不属于规范保存的
   参数，只用于 DXVA 的 StatusReportFeedbackNumber。 */
typedef struct {
  uint32_t RefValid[VPA_NUM_REF_FRAMES];
  uint32_t RefFrameType[VPA_NUM_REF_FRAMES];
  uint32_t RefOrderHint[VPA_NUM_REF_FRAMES];
  uint32_t RefFrameId[VPA_NUM_REF_FRAMES];
  uint32_t RefUpscaledWidth[VPA_NUM_REF_FRAMES];
  uint32_t RefFrameWidth[VPA_NUM_REF_FRAMES];
  uint32_t RefFrameHeight[VPA_NUM_REF_FRAMES];
  uint32_t RefRenderWidth[VPA_NUM_REF_FRAMES];
  uint32_t RefRenderHeight[VPA_NUM_REF_FRAMES];
  uint32_t RefMiCols[VPA_NUM_REF_FRAMES];
  uint32_t RefMiRows[VPA_NUM_REF_FRAMES];
  uint32_t RefSubsamplingX[VPA_NUM_REF_FRAMES];
  uint32_t RefSubsamplingY[VPA_NUM_REF_FRAMES];
  uint32_t RefBitDepth[VPA_NUM_REF_FRAMES];
  uint32_t SavedOrderHints[VPA_NUM_REF_FRAMES][VPA_REFS_PER_FRAME];
  VPA_LOOP_FILTER  SavedLoopFilter[VPA_NUM_REF_FRAMES];
  VPA_SEGMENTATION SavedSegmentation[VPA_NUM_REF_FRAMES];
  int32_t          SavedGmParams[VPA_NUM_REF_FRAMES][VPA_REFS_PER_FRAME][6];
  VPA_FILM_GRAIN   SavedFilmGrain[VPA_NUM_REF_FRAMES];
  uint32_t         SlotSurface[VPA_NUM_REF_FRAMES];
  uint32_t         FrameNumber;
} VPA_REF_STATE;

/* 帧头读出的字段，按规范里的出现次序排。宽高有四种：FrameWidth 是超分之后参与
   解码的宽，UpscaledWidth 是超分之前的宽（也是后处理器输出的宽），FrameHeight 是
   帧高，RenderWidth 与 RenderHeight 是渲染尺寸。RefFrameIdx 用 0xFFFFFFFF 表示
   规范里的 -1（set_frame_refs 的中间状态，本段返回时已全部填好）。
   HeaderBits 是前半读完时的位偏移，后半从这里接着读；HeaderEndBits 是整个非压缩头
   读完时的位偏移，整帧 OBU 的 tile 组从它按字节对齐之后开始。 */
typedef struct {
  uint32_t ShowExistingFrame;
  uint32_t FrameToShowMapIdx;
  uint32_t DisplayFrameId;         /* show_existing_frame 的 display_frame_id */
  uint32_t FramePresentationTime;  /* show_existing_frame 的 temporal_point_info */
  uint32_t FrameType;
  uint32_t FrameIsIntra;
  uint32_t ShowFrame;
  uint32_t ShowableFrame;
  uint32_t ErrorResilientMode;
  uint32_t DisableCdfUpdate;
  uint32_t AllowScreenContentTools;
  uint32_t ForceIntegerMv;
  uint32_t CurrentFrameId;
  uint32_t FrameSizeOverrideFlag;
  uint32_t OrderHint;
  uint32_t PrimaryRefFrame;
  uint32_t BufferRemovalTimePresent;
  uint32_t BufferRemovalTime[VPA_MAX_OPERATING_POINTS];
  uint32_t RefreshFrameFlags;
  uint32_t RefOrderHint[VPA_NUM_REF_FRAMES];   /* error_resilient_mode 时逐帧读到的 */
  uint32_t FrameRefsShortSignaling;
  uint32_t LastFrameIdx;
  uint32_t GoldFrameIdx;
  uint32_t RefFrameIdx[VPA_REFS_PER_FRAME];
  uint32_t DeltaFrameId[VPA_REFS_PER_FRAME];   /* minus_1 + 1 */
  uint32_t ExpectedFrameId[VPA_REFS_PER_FRAME];
  uint32_t AllowHighPrecisionMv;
  uint32_t UseRefFrameMvs;
  uint32_t AllowIntrabc;
  uint32_t FrameWidth;
  uint32_t UpscaledWidth;
  uint32_t FrameHeight;
  uint32_t RenderWidth;
  uint32_t RenderHeight;
  uint32_t RenderAndFrameSizeDifferent;
  uint32_t UseSuperres;
  uint32_t SuperresDenom;
  uint32_t MiCols;
  uint32_t MiRows;
  uint32_t IsFilterSwitchable;
  uint32_t InterpolationFilter;

  /* 后半（规范 5.9.11～5.9.30）。 */
  uint32_t IsMotionModeSwitchable;
  uint32_t DisableFrameEndUpdateCdf;
  VPA_TILE_INFO    Tile;
  VPA_QUANT        Quant;
  VPA_SEGMENTATION Segmentation;
  uint32_t LosslessArray[VPA_MAX_SEGMENTS];
  uint32_t CodedLossless;
  uint32_t AllLossless;
  uint32_t DeltaQPresent;
  uint32_t DeltaQRes;
  uint32_t DeltaLfPresent;
  uint32_t DeltaLfRes;
  uint32_t DeltaLfMulti;
  VPA_LOOP_FILTER  LoopFilter;
  VPA_CDEF         Cdef;
  VPA_LR           Lr;
  uint32_t TxMode;
  uint32_t ReferenceSelect;
  uint32_t SkipModeAllowed;
  uint32_t SkipModePresent;
  uint32_t SkipModeFrame[2];
  uint32_t AllowWarpedMotion;
  uint32_t ReducedTxSet;
  VPA_GLOBAL_MOTION GlobalMotion;
  VPA_FILM_GRAIN    FilmGrain;

  size_t   HeaderBits;
  size_t   HeaderEndBits;
  uint32_t Stop;
  VPA_ERR  Err;
} VPA_FRAME_HEADER;

/* 把位读取器的截断原因抄进帧头的 Err：Field 与 Pos 取失败的那一次读。 */
static inline int
VpaFrameErr (VPA_FRAME_HEADER *Fh, const VPA_BITS *R)
{
  return VpaErrSet (&Fh->Err, R->Err, R->Field, 0u, R->BitPos);
}

/* get_relative_dist（规范 5.9.3）：把两个 order hint 的差按 OrderHintBits 做符号扩展。 */
static inline int32_t
VpaGetRelativeDist (const VPA_SEQ_HEADER *Seq, uint32_t A, uint32_t B)
{
  uint32_t Diff;
  uint32_t M;

  if (Seq->EnableOrderHint == 0u) {
    return 0;
  }
  Diff = (A - B) & ((1u << Seq->OrderHintBits) - 1u);
  M = 1u << (Seq->OrderHintBits - 1u);
  return (int32_t)((Diff & (M - 1u)) - (Diff & M));
}

/* compute_image_size（规范 5.9.9）：以 4 像素为单位取整再乘 2。 */
static inline void
VpaComputeImageSize (VPA_FRAME_HEADER *Fh)
{
  Fh->MiCols = 2u * ((Fh->FrameWidth + 7u) >> 3);
  Fh->MiRows = 2u * ((Fh->FrameHeight + 7u) >> 3);
}

/* superres_params（规范 5.9.8）：FrameWidth 换成超分之后参与解码的宽，
   UpscaledWidth 留下超分之前的宽。 */
static inline int
VpaSuperresParams (VPA_BITS *R, const VPA_SEQ_HEADER *Seq, VPA_FRAME_HEADER *Fh)
{
  if (Seq->EnableSuperres != 0u) {
    R->Field = "use_superres";
    Fh->UseSuperres = VpaBitsRead (R, 1u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  } else {
    Fh->UseSuperres = 0u;
  }
  if (Fh->UseSuperres != 0u) {
    R->Field = "coded_denom";
    Fh->SuperresDenom = VpaBitsRead (R, VPA_SUPERRES_DENOM_BITS) + VPA_SUPERRES_DENOM_MIN;
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  } else {
    Fh->SuperresDenom = VPA_SUPERRES_NUM;
  }
  Fh->UpscaledWidth = Fh->FrameWidth;
  Fh->FrameWidth = (Fh->UpscaledWidth * VPA_SUPERRES_NUM + (Fh->SuperresDenom / 2u)) /
                   Fh->SuperresDenom;
  return VPA_OK;
}

/* frame_size（规范 5.9.5）：覆盖标志为 1 时读宽高，否则取序列头的上限；随后做超分与
   图像尺寸。 */
static inline int
VpaFrameSize (VPA_BITS *R, const VPA_SEQ_HEADER *Seq, VPA_FRAME_HEADER *Fh)
{
  int Rc;

  if (Fh->FrameSizeOverrideFlag != 0u) {
    R->Field = "frame_width_minus_1";
    Fh->FrameWidth = VpaBitsRead (R, Seq->FrameWidthBits) + 1u;
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    R->Field = "frame_height_minus_1";
    Fh->FrameHeight = VpaBitsRead (R, Seq->FrameHeightBits) + 1u;
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  } else {
    Fh->FrameWidth = Seq->MaxFrameWidth;
    Fh->FrameHeight = Seq->MaxFrameHeight;
  }
  Rc = VpaSuperresParams (R, Seq, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  VpaComputeImageSize (Fh);
  return VPA_OK;
}

/* render_size（规范 5.9.6）：渲染尺寸与帧尺寸不同时读两个 16 位值，否则取
   UpscaledWidth 与 FrameHeight。 */
static inline int
VpaRenderSize (VPA_BITS *R, VPA_FRAME_HEADER *Fh)
{
  R->Field = "render_and_frame_size_different";
  Fh->RenderAndFrameSizeDifferent = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if (Fh->RenderAndFrameSizeDifferent != 0u) {
    R->Field = "render_width_minus_1";
    Fh->RenderWidth = VpaBitsRead (R, 16u) + 1u;
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    R->Field = "render_height_minus_1";
    Fh->RenderHeight = VpaBitsRead (R, 16u) + 1u;
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  } else {
    Fh->RenderWidth = Fh->UpscaledWidth;
    Fh->RenderHeight = Fh->FrameHeight;
  }
  return VPA_OK;
}

/* frame_size_with_refs（规范 5.9.7）：逐个参考问 found_ref，命中就抄那一帧的尺寸与
   渲染尺寸；一个都没命中时退回 frame_size 与 render_size。 */
static inline int
VpaFrameSizeWithRefs (VPA_BITS *R, const VPA_SEQ_HEADER *Seq,
                      const VPA_REF_STATE *Refs, VPA_FRAME_HEADER *Fh)
{
  uint32_t I;
  uint32_t FoundRef = 0u;
  int Rc;

  for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
    R->Field = "found_ref";
    FoundRef = VpaBitsRead (R, 1u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    if (FoundRef != 0u) {
      uint32_t Idx = Fh->RefFrameIdx[I];

      /* 规范 6.8.2：ref_frame_idx 指到的槽必须有效（RefValid 为 1）。空槽没有尺寸，抄过来
         是 0，后面的 tile 信息会按 0 个超级块去算。 */
      if ((Idx >= VPA_NUM_REF_FRAMES) || (Refs->RefValid[Idx] == 0u)) {
        return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "ref_frame_idx", Idx, R->BitPos);
      }
      Fh->UpscaledWidth = Refs->RefUpscaledWidth[Idx];
      Fh->FrameWidth = Fh->UpscaledWidth;
      Fh->FrameHeight = Refs->RefFrameHeight[Idx];
      Fh->RenderWidth = Refs->RefRenderWidth[Idx];
      Fh->RenderHeight = Refs->RefRenderHeight[Idx];
      Rc = VpaSuperresParams (R, Seq, Fh);
      if (Rc != VPA_OK) {
        return Rc;
      }
      VpaComputeImageSize (Fh);
      return VPA_OK;
    }
  }
  Rc = VpaFrameSize (R, Seq, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  return VpaRenderSize (R, Fh);
}

/* read_interpolation_filter（规范 5.9.10）：可切换时整帧用 SWITCHABLE，否则读 2 位。 */
static inline int
VpaReadInterpolationFilter (VPA_BITS *R, VPA_FRAME_HEADER *Fh)
{
  R->Field = "is_filter_switchable";
  Fh->IsFilterSwitchable = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if (Fh->IsFilterSwitchable != 0u) {
    Fh->InterpolationFilter = VPA_INTERP_SWITCHABLE;
  } else {
    R->Field = "interpolation_filter";
    Fh->InterpolationFilter = VpaBitsRead (R, 2u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  }
  return VPA_OK;
}

/* set_frame_refs（规范 7.8）：由 last_frame_idx、gold_frame_idx 与各槽的 order hint
   推出 7 个参考帧下标。Pos 是读到最后一位之后的位偏移，用于写原因。 */
static inline int
VpaSetFrameRefs (const VPA_SEQ_HEADER *Seq, const VPA_REF_STATE *Refs,
                 VPA_FRAME_HEADER *Fh, size_t Pos)
{
  uint32_t Used[VPA_NUM_REF_FRAMES];
  int32_t Shifted[VPA_NUM_REF_FRAMES];
  uint32_t CurFrameHint = 1u << (Seq->OrderHintBits - 1u);
  int32_t LastOrderHint;
  int32_t GoldOrderHint;
  uint32_t I;
  uint32_t J;
  int Ref;

  for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
    Fh->RefFrameIdx[I] = 0xffffffffu;
  }
  Fh->RefFrameIdx[VPA_LAST_FRAME - 1u] = Fh->LastFrameIdx;
  Fh->RefFrameIdx[VPA_GOLDEN_FRAME - 1u] = Fh->GoldFrameIdx;
  for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
    Used[I] = 0u;
  }
  Used[Fh->LastFrameIdx] = 1u;
  Used[Fh->GoldFrameIdx] = 1u;
  for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
    Shifted[I] = (int32_t)CurFrameHint +
                 VpaGetRelativeDist (Seq, Refs->RefOrderHint[I], Fh->OrderHint);
  }
  LastOrderHint = Shifted[Fh->LastFrameIdx];
  GoldOrderHint = Shifted[Fh->GoldFrameIdx];
  if ((LastOrderHint >= (int32_t)CurFrameHint) ||
      (GoldOrderHint >= (int32_t)CurFrameHint)) {
    int LastBad = (LastOrderHint >= (int32_t)CurFrameHint);

    return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM,
                      LastBad ? "lastOrderHint" : "goldOrderHint",
                      (uint32_t)(LastBad ? LastOrderHint : GoldOrderHint), Pos);
  }

  /* ALTREF_FRAME：最晚的后向参考。 */
  Ref = -1;
  {
    int32_t Latest = 0;

    for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
      if ((Used[I] == 0u) && (Shifted[I] >= (int32_t)CurFrameHint) &&
          ((Ref < 0) || (Shifted[I] >= Latest))) {
        Ref = (int)I;
        Latest = Shifted[I];
      }
    }
  }
  if (Ref >= 0) {
    Fh->RefFrameIdx[VPA_ALTREF_FRAME - 1u] = (uint32_t)Ref;
    Used[Ref] = 1u;
  }

  /* BWDREF_FRAME：最早的后向参考。 */
  Ref = -1;
  {
    int32_t Earliest = 0;

    for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
      if ((Used[I] == 0u) && (Shifted[I] >= (int32_t)CurFrameHint) &&
          ((Ref < 0) || (Shifted[I] < Earliest))) {
        Ref = (int)I;
        Earliest = Shifted[I];
      }
    }
  }
  if (Ref >= 0) {
    Fh->RefFrameIdx[VPA_BWDREF_FRAME - 1u] = (uint32_t)Ref;
    Used[Ref] = 1u;
  }

  /* ALTREF2_FRAME：次早的后向参考。 */
  Ref = -1;
  {
    int32_t Earliest = 0;

    for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
      if ((Used[I] == 0u) && (Shifted[I] >= (int32_t)CurFrameHint) &&
          ((Ref < 0) || (Shifted[I] < Earliest))) {
        Ref = (int)I;
        Earliest = Shifted[I];
      }
    }
  }
  if (Ref >= 0) {
    Fh->RefFrameIdx[VPA_ALTREF2_FRAME - 1u] = (uint32_t)Ref;
    Used[Ref] = 1u;
  }

  /* 其余前向参考按 Ref_Frame_List 的次序各补最近的一个。 */
  {
    static const uint32_t k_forward[VPA_REFS_PER_FRAME - 2u] = {
      VPA_LAST2_FRAME, VPA_LAST3_FRAME, VPA_BWDREF_FRAME,
      VPA_ALTREF2_FRAME, VPA_ALTREF_FRAME
    };

    for (I = 0u; I < (uint32_t)(sizeof (k_forward) / sizeof (k_forward[0])); I++) {
      uint32_t RefFrame = k_forward[I];

      if (Fh->RefFrameIdx[RefFrame - 1u] == 0xffffffffu) {
        int32_t Latest = 0;

        Ref = -1;
        for (J = 0u; J < VPA_NUM_REF_FRAMES; J++) {
          if ((Used[J] == 0u) && (Shifted[J] < (int32_t)CurFrameHint) &&
              ((Ref < 0) || (Shifted[J] >= Latest))) {
            Ref = (int)J;
            Latest = Shifted[J];
          }
        }
        if (Ref >= 0) {
          Fh->RefFrameIdx[RefFrame - 1u] = (uint32_t)Ref;
          Used[Ref] = 1u;
        }
      }
    }
  }

  /* 仍未定的参考取输出次序最小的一帧。 */
  {
    int32_t Earliest = 0;

    Ref = -1;
    for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
      if ((Ref < 0) || (Shifted[I] < Earliest)) {
        Ref = (int)I;
        Earliest = Shifted[I];
      }
    }
    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      if (Fh->RefFrameIdx[I] == 0xffffffffu) {
        Fh->RefFrameIdx[I] = (uint32_t)Ref;
      }
    }
  }
  return VPA_OK;
}

/* 解析非压缩头（规范 5.9.2）的前半。帧内帧读到 allow_intrabc 为止，帧间帧读到
   read_interpolation_filter 为止，show_existing_frame 读到 frame_to_show_map_idx
   为止。参考状态的写回不在本函数里做。TemporalId 与 SpatialId 是这个帧头所在 OBU 的
   扩展头取值（没有扩展头时为 0）：规范 5.9.2 按它们判断某个操作点的 buffer_removal_time
   是否出现，多层码流的增强层帧头取错层号会错读位数。 */
static inline int
VpaFrameHeaderParseLayer (const uint8_t *Payload, size_t Bytes, uint32_t TemporalId, uint32_t SpatialId,
                          const VPA_SEQ_HEADER *Seq, const VPA_REF_STATE *Refs,
                          VPA_FRAME_HEADER *Fh)
{
  VPA_BITS R;
  uint32_t IdLen = 0u;
  uint32_t AllFrames = (1u << VPA_NUM_REF_FRAMES) - 1u;
  uint32_t I;
  int Rc;

  memset (Fh, 0, sizeof (*Fh));
  VpaBitsInit (&R, Payload, Bytes);

  if (Seq->FrameIdNumbersPresent != 0u) {
    IdLen = Seq->AdditionalFrameIdLength + Seq->DeltaFrameIdLength;
    if (IdLen > VPA_FRAME_ID_MAX_BITS) {
      return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "idLen", IdLen, 0u);
    }
  }

  if (Seq->ReducedStillPictureHeader != 0u) {
    Fh->FrameType = VPA_FRAME_TYPE_KEY;
    Fh->FrameIsIntra = 1u;
    Fh->ShowFrame = 1u;
    Fh->ShowableFrame = 0u;
    Fh->ErrorResilientMode = 1u;
  } else {
    R.Field = "show_existing_frame";
    Fh->ShowExistingFrame = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
    if (Fh->ShowExistingFrame != 0u) {
      R.Field = "frame_to_show_map_idx";
      Fh->FrameToShowMapIdx = VpaBitsRead (&R, 3u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
      Fh->Stop = VPA_FRAME_STOP_EXISTING;
      Fh->HeaderBits = R.BitPos;
      return VPA_OK;
    }
    R.Field = "frame_type";
    Fh->FrameType = VpaBitsRead (&R, 2u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
    Fh->FrameIsIntra = ((Fh->FrameType == VPA_FRAME_TYPE_INTRA_ONLY) ||
                        (Fh->FrameType == VPA_FRAME_TYPE_KEY)) ? 1u : 0u;
    R.Field = "show_frame";
    Fh->ShowFrame = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
    if ((Fh->ShowFrame != 0u) && (Seq->DecoderModelInfoPresent != 0u) &&
        (Seq->EqualPictureInterval == 0u)) {
      R.Field = "frame_presentation_time";
      (void)VpaBitsRead (&R, Seq->FramePresentationTimeLengthMinus1 + 1u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
    }
    if (Fh->ShowFrame != 0u) {
      Fh->ShowableFrame = (Fh->FrameType != VPA_FRAME_TYPE_KEY) ? 1u : 0u;
    } else {
      R.Field = "showable_frame";
      Fh->ShowableFrame = VpaBitsRead (&R, 1u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
    }
    if ((Fh->FrameType == VPA_FRAME_TYPE_SWITCH) ||
        ((Fh->FrameType == VPA_FRAME_TYPE_KEY) && (Fh->ShowFrame != 0u))) {
      Fh->ErrorResilientMode = 1u;
    } else {
      R.Field = "error_resilient_mode";
      Fh->ErrorResilientMode = VpaBitsRead (&R, 1u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
    }
  }

  R.Field = "disable_cdf_update";
  Fh->DisableCdfUpdate = VpaBitsRead (&R, 1u);
  if (R.Err != VPA_OK) {
    goto trunc;
  }
  if (Seq->SeqForceScreenContentTools == VPA_SELECT_SCREEN_TOOLS) {
    R.Field = "allow_screen_content_tools";
    Fh->AllowScreenContentTools = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  } else {
    Fh->AllowScreenContentTools = Seq->SeqForceScreenContentTools;
  }
  if (Fh->AllowScreenContentTools != 0u) {
    if (Seq->SeqForceIntegerMv == VPA_SELECT_INTEGER_MV) {
      R.Field = "force_integer_mv";
      Fh->ForceIntegerMv = VpaBitsRead (&R, 1u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
    } else {
      Fh->ForceIntegerMv = Seq->SeqForceIntegerMv;
    }
  } else {
    Fh->ForceIntegerMv = 0u;
  }
  if (Fh->FrameIsIntra != 0u) {
    Fh->ForceIntegerMv = 1u;
  }
  if (Seq->FrameIdNumbersPresent != 0u) {
    R.Field = "current_frame_id";
    Fh->CurrentFrameId = VpaBitsRead (&R, IdLen);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  } else {
    Fh->CurrentFrameId = 0u;
  }
  if (Fh->FrameType == VPA_FRAME_TYPE_SWITCH) {
    Fh->FrameSizeOverrideFlag = 1u;
  } else if (Seq->ReducedStillPictureHeader != 0u) {
    Fh->FrameSizeOverrideFlag = 0u;
  } else {
    R.Field = "frame_size_override_flag";
    Fh->FrameSizeOverrideFlag = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  }
  R.Field = "order_hint";
  Fh->OrderHint = VpaBitsRead (&R, Seq->OrderHintBits);
  if (R.Err != VPA_OK) {
    goto trunc;
  }
  if ((Fh->FrameIsIntra != 0u) || (Fh->ErrorResilientMode != 0u)) {
    Fh->PrimaryRefFrame = VPA_PRIMARY_REF_NONE;
  } else {
    R.Field = "primary_ref_frame";
    Fh->PrimaryRefFrame = VpaBitsRead (&R, 3u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  }
  if (Seq->DecoderModelInfoPresent != 0u) {
    R.Field = "buffer_removal_time_present_flag";
    Fh->BufferRemovalTimePresent = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
    if (Fh->BufferRemovalTimePresent != 0u) {
      for (I = 0u; I <= Seq->OperatingPointsCntMinus1; I++) {
        if (Seq->DecoderModelPresent[I] != 0u) {
          uint32_t OpPtIdc = Seq->OperatingPointIdc[I];
          uint32_t InTemporalLayer = (OpPtIdc >> TemporalId) & 1u;
          uint32_t InSpatialLayer = (OpPtIdc >> (SpatialId + 8u)) & 1u;

          if ((OpPtIdc == 0u) ||
              ((InTemporalLayer != 0u) && (InSpatialLayer != 0u))) {
            R.Field = "buffer_removal_time";
            Fh->BufferRemovalTime[I] =
                VpaBitsRead (&R, Seq->BufferRemovalTimeLengthMinus1 + 1u);
            if (R.Err != VPA_OK) {
              goto trunc;
            }
          }
        }
      }
    }
  }
  Fh->AllowHighPrecisionMv = 0u;
  Fh->UseRefFrameMvs = 0u;
  Fh->AllowIntrabc = 0u;
  if ((Fh->FrameType == VPA_FRAME_TYPE_SWITCH) ||
      ((Fh->FrameType == VPA_FRAME_TYPE_KEY) && (Fh->ShowFrame != 0u))) {
    Fh->RefreshFrameFlags = AllFrames;
  } else {
    R.Field = "refresh_frame_flags";
    Fh->RefreshFrameFlags = VpaBitsRead (&R, 8u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  }
  if ((Fh->FrameIsIntra == 0u) || (Fh->RefreshFrameFlags != AllFrames)) {
    if ((Fh->ErrorResilientMode != 0u) && (Seq->EnableOrderHint != 0u)) {
      for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
        R.Field = "ref_order_hint";
        Fh->RefOrderHint[I] = VpaBitsRead (&R, Seq->OrderHintBits);
        if (R.Err != VPA_OK) {
          goto trunc;
        }
      }
    }
  }
  if (Fh->FrameIsIntra != 0u) {
    Rc = VpaFrameSize (&R, Seq, Fh);
    if (Rc != VPA_OK) {
      return Rc;
    }
    Rc = VpaRenderSize (&R, Fh);
    if (Rc != VPA_OK) {
      return Rc;
    }
    if ((Fh->AllowScreenContentTools != 0u) &&
        (Fh->UpscaledWidth == Fh->FrameWidth)) {
      R.Field = "allow_intrabc";
      Fh->AllowIntrabc = VpaBitsRead (&R, 1u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
    }
    Fh->Stop = VPA_FRAME_STOP_INTRAB;
    Fh->HeaderBits = R.BitPos;
    return VPA_OK;
  }

  if (Seq->EnableOrderHint == 0u) {
    Fh->FrameRefsShortSignaling = 0u;
  } else {
    R.Field = "frame_refs_short_signaling";
    Fh->FrameRefsShortSignaling = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
    if (Fh->FrameRefsShortSignaling != 0u) {
      R.Field = "last_frame_idx";
      Fh->LastFrameIdx = VpaBitsRead (&R, 3u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
      R.Field = "gold_frame_idx";
      Fh->GoldFrameIdx = VpaBitsRead (&R, 3u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
      Rc = VpaSetFrameRefs (Seq, Refs, Fh, R.BitPos);
      if (Rc != VPA_OK) {
        return Rc;
      }
    }
  }
  for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
    if (Fh->FrameRefsShortSignaling == 0u) {
      R.Field = "ref_frame_idx";
      Fh->RefFrameIdx[I] = VpaBitsRead (&R, 3u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
    }
    if (Seq->FrameIdNumbersPresent != 0u) {
      R.Field = "delta_frame_id_minus_1";
      Fh->DeltaFrameId[I] = VpaBitsRead (&R, Seq->DeltaFrameIdLength) + 1u;
      if (R.Err != VPA_OK) {
        goto trunc;
      }
      Fh->ExpectedFrameId[I] =
          (Fh->CurrentFrameId + (1u << IdLen) - Fh->DeltaFrameId[I]) &
          ((1u << IdLen) - 1u);
    }
  }
  if ((Fh->FrameSizeOverrideFlag != 0u) && (Fh->ErrorResilientMode == 0u)) {
    Rc = VpaFrameSizeWithRefs (&R, Seq, Refs, Fh);
  } else {
    Rc = VpaFrameSize (&R, Seq, Fh);
    if (Rc == VPA_OK) {
      Rc = VpaRenderSize (&R, Fh);
    }
  }
  if (Rc != VPA_OK) {
    return Rc;
  }
  if (Fh->ForceIntegerMv != 0u) {
    Fh->AllowHighPrecisionMv = 0u;
  } else {
    R.Field = "allow_high_precision_mv";
    Fh->AllowHighPrecisionMv = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  }
  Rc = VpaReadInterpolationFilter (&R, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Fh->Stop = VPA_FRAME_STOP_INTERP;
  Fh->HeaderBits = R.BitPos;
  return VPA_OK;

trunc:
  return VpaErrSet (&Fh->Err, R.Err, R.Field, 0u, R.BitPos);
}

/* 基础层（temporal_id 与 spatial_id 都是 0）的帧头前半：只有一层的码流用这一个入口。 */
static inline int
VpaFrameHeaderParse (const uint8_t *Payload, size_t Bytes,
                     const VPA_SEQ_HEADER *Seq, const VPA_REF_STATE *Refs,
                     VPA_FRAME_HEADER *Fh)
{
  return VpaFrameHeaderParseLayer (Payload, Bytes, 0u, 0u, Seq, Refs, Fh);
}

/* 从一个 OBU 取帧头，层号取 OBU 扩展头的值。帧头 OBU、整帧 OBU 与冗余帧头 OBU 都带
   同一段非压缩头，按同一入口读；其余类型报 VPA_ERR_OBU，用于核对分派。 */
static inline int
VpaFrameHeaderFromObu (const VPA_OBU *Obu, const VPA_SEQ_HEADER *Seq,
                       const VPA_REF_STATE *Refs, VPA_FRAME_HEADER *Fh)
{
  if ((Obu->Type != VPA_OBU_FRAME_HEADER) && (Obu->Type != VPA_OBU_FRAME) &&
      (Obu->Type != VPA_OBU_REDUNDANT_FRAME_HEADER)) {
    memset (Fh, 0, sizeof (*Fh));
    return VpaErrSet (&Fh->Err, VPA_ERR_OBU, "obu.obu_type", Obu->Type, 0u);
  }
  return VpaFrameHeaderParseLayer (Obu->Payload, (size_t)Obu->Size, Obu->TemporalId, Obu->SpatialId,
                                   Seq, Refs, Fh);
}

/* ---- 帧头的后半（规范 5.9.11～5.9.30） -------------------------------------------------------- */

/* tile_log2（规范 5.9.16）：使 blkSize << k 不小于 target 的最小 k。 */
static inline uint32_t
VpaTileLog2 (uint32_t BlkSize, uint32_t Target)
{
  uint32_t K = 0u;

  while ((BlkSize << K) < Target) {
    K++;
  }
  return K;
}

/* tile_info（规范 5.9.15）。均匀间距时按 tile_cols_log2、tile_rows_log2 逐位读增量；
   非均匀时逐列、逐行读 ns(width_in_sbs_minus_1)。列数与行数超过 64、或 tile 总数超过
   128（本探针与库的 tile 信息块上限）时按符合性拒绝。 */
static inline int
VpaTileInfo (VPA_BITS *R, const VPA_SEQ_HEADER *Seq, VPA_FRAME_HEADER *Fh)
{
  VPA_TILE_INFO *T = &Fh->Tile;
  uint32_t SbShift = (Seq->Use128x128Superblock != 0u) ? 5u : 4u;
  uint32_t SbSize = SbShift + 2u;
  uint32_t MaxTileWidthSb = VPA_MAX_TILE_WIDTH >> SbSize;
  uint32_t MaxTileAreaSb = VPA_MAX_TILE_AREA >> (2u * SbSize);
  uint32_t MinLog2TileCols;
  uint32_t MaxLog2TileCols;
  uint32_t MaxLog2TileRows;
  uint32_t MinLog2Tiles;
  uint32_t I;
  uint32_t StartSb;
  uint32_t SizeSb;

  memset (T, 0, sizeof (*T));
  T->SbShift = SbShift;
  T->SbCols = (Seq->Use128x128Superblock != 0u) ? ((Fh->MiCols + 31u) >> 5)
                                                : ((Fh->MiCols + 15u) >> 4);
  T->SbRows = (Seq->Use128x128Superblock != 0u) ? ((Fh->MiRows + 31u) >> 5)
                                                : ((Fh->MiRows + 15u) >> 4);
  /* 帧宽高至少 1，超级块行列数至少 1（规范 5.9.5 的 frame_width_minus_1 加 1）；为 0 时
     后面的非均匀间距按最宽 tile 做除数，先在这里拒绝。 */
  if ((T->SbCols == 0u) || (T->SbRows == 0u)) {
    return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, (T->SbCols == 0u) ? "MiCols" : "MiRows", 0u, R->BitPos);
  }
  MinLog2TileCols = VpaTileLog2 (MaxTileWidthSb, T->SbCols);
  MaxLog2TileCols = VpaTileLog2 (1u, VpaMinU32 (T->SbCols, VPA_MAX_TILE_COLS));
  MaxLog2TileRows = VpaTileLog2 (1u, VpaMinU32 (T->SbRows, VPA_MAX_TILE_ROWS));
  MinLog2Tiles = VpaMaxU32 (MinLog2TileCols,
                            VpaTileLog2 (MaxTileAreaSb, T->SbRows * T->SbCols));

  R->Field = "uniform_tile_spacing_flag";
  T->UniformTileSpacingFlag = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if (T->UniformTileSpacingFlag != 0u) {
    uint32_t TileWidthSb;
    uint32_t MinLog2TileRows;
    uint32_t TileHeightSb;

    T->TileColsLog2 = MinLog2TileCols;
    while (T->TileColsLog2 < MaxLog2TileCols) {
      uint32_t Increment;

      R->Field = "increment_tile_cols_log2";
      Increment = VpaBitsRead (R, 1u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      if (Increment == 0u) {
        break;
      }
      T->TileColsLog2++;
    }
    TileWidthSb = (T->SbCols + (1u << T->TileColsLog2) - 1u) >> T->TileColsLog2;
    I = 0u;
    for (StartSb = 0u; StartSb < T->SbCols; StartSb += TileWidthSb) {
      T->MiColStarts[I] = StartSb << SbShift;
      I++;
    }
    T->MiColStarts[I] = Fh->MiCols;
    T->TileCols = I;

    MinLog2TileRows = (MinLog2Tiles > T->TileColsLog2)
                          ? (MinLog2Tiles - T->TileColsLog2) : 0u;
    T->TileRowsLog2 = MinLog2TileRows;
    while (T->TileRowsLog2 < MaxLog2TileRows) {
      uint32_t Increment;

      R->Field = "increment_tile_rows_log2";
      Increment = VpaBitsRead (R, 1u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      if (Increment == 0u) {
        break;
      }
      T->TileRowsLog2++;
    }
    TileHeightSb = (T->SbRows + (1u << T->TileRowsLog2) - 1u) >> T->TileRowsLog2;
    I = 0u;
    for (StartSb = 0u; StartSb < T->SbRows; StartSb += TileHeightSb) {
      T->MiRowStarts[I] = StartSb << SbShift;
      I++;
    }
    T->MiRowStarts[I] = Fh->MiRows;
    T->TileRows = I;
  } else {
    uint32_t WidestTileSb = 0u;

    StartSb = 0u;
    for (I = 0u; StartSb < T->SbCols; I++) {
      uint32_t MaxWidth;
      uint32_t Width;

      if (I >= VPA_MAX_TILE_COLS) {
        return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "width_in_sbs_minus_1", I, R->BitPos);
      }
      T->MiColStarts[I] = StartSb << SbShift;
      MaxWidth = VpaMinU32 (T->SbCols - StartSb, MaxTileWidthSb);
      R->Field = "width_in_sbs_minus_1";
      Width = VpaBitsNs (R, MaxWidth);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      SizeSb = Width + 1u;
      WidestTileSb = VpaMaxU32 (SizeSb, WidestTileSb);
      StartSb += SizeSb;
    }
    T->MiColStarts[I] = Fh->MiCols;
    T->TileCols = I;
    T->TileColsLog2 = VpaTileLog2 (1u, T->TileCols);

    if (MinLog2Tiles > 0u) {
      MaxTileAreaSb = (T->SbRows * T->SbCols) >> (MinLog2Tiles + 1u);
    } else {
      MaxTileAreaSb = T->SbRows * T->SbCols;
    }
    {
      uint32_t MaxTileHeightSb = VpaMaxU32 (MaxTileAreaSb / WidestTileSb, 1u);

      StartSb = 0u;
      for (I = 0u; StartSb < T->SbRows; I++) {
        uint32_t MaxHeight;
        uint32_t Height;

        if (I >= VPA_MAX_TILE_ROWS) {
          return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "height_in_sbs_minus_1", I, R->BitPos);
        }
        T->MiRowStarts[I] = StartSb << SbShift;
        MaxHeight = VpaMinU32 (T->SbRows - StartSb, MaxTileHeightSb);
        R->Field = "height_in_sbs_minus_1";
        Height = VpaBitsNs (R, MaxHeight);
        if (R->Err != VPA_OK) {
          return VpaFrameErr (Fh, R);
        }
        SizeSb = Height + 1u;
        StartSb += SizeSb;
      }
      T->MiRowStarts[I] = Fh->MiRows;
      T->TileRows = I;
      T->TileRowsLog2 = VpaTileLog2 (1u, T->TileRows);
    }
  }

  if ((T->TileColsLog2 > 0u) || (T->TileRowsLog2 > 0u)) {
    R->Field = "context_update_tile_id";
    T->ContextUpdateTileId = VpaBitsRead (R, T->TileColsLog2 + T->TileRowsLog2);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    R->Field = "tile_size_bytes_minus_1";
    T->TileSizeBytes = VpaBitsRead (R, 2u) + 1u;
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  } else {
    T->ContextUpdateTileId = 0u;
    T->TileSizeBytes = 4u;
  }
  if (T->ContextUpdateTileId >= (T->TileCols * T->TileRows)) {
    return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "context_update_tile_id",
                      T->ContextUpdateTileId, R->BitPos);
  }
  if ((T->TileCols * T->TileRows) > VPA_MAX_TILES) {
    return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "NumTiles",
                      T->TileCols * T->TileRows, R->BitPos);
  }
  return VPA_OK;
}

/* read_delta_q（规范 5.9.13）：先一位标志，置 1 时再读 7 位有符号值。 */
static inline int
VpaReadDeltaQ (VPA_BITS *R, int32_t *Value)
{
  uint32_t Coded;

  R->Field = "delta_coded";
  Coded = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VPA_ERR_TRUNC;
  }
  if (Coded != 0u) {
    R->Field = "delta_q";
    *Value = VpaBitsSu (R, 7u);
    if (R->Err != VPA_OK) {
      return VPA_ERR_TRUNC;
    }
  } else {
    *Value = 0;
  }
  return VPA_OK;
}

/* quantization_params（规范 5.9.12）。 */
static inline int
VpaQuantParams (VPA_BITS *R, const VPA_SEQ_HEADER *Seq, VPA_FRAME_HEADER *Fh)
{
  VPA_QUANT *Q = &Fh->Quant;
  uint32_t NumPlanes = (Seq->MonoChrome != 0u) ? 1u : 3u;
  int Rc;

  memset (Q, 0, sizeof (*Q));
  R->Field = "base_q_idx";
  Q->BaseQIdx = VpaBitsRead (R, 8u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  Rc = VpaReadDeltaQ (R, &Q->DeltaQYDc);
  if (Rc != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if (NumPlanes > 1u) {
    if (Seq->SeparateUvDeltaQ != 0u) {
      R->Field = "diff_uv_delta";
      Q->DiffUvDelta = VpaBitsRead (R, 1u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
    Rc = VpaReadDeltaQ (R, &Q->DeltaQUDc);
    if (Rc != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    Rc = VpaReadDeltaQ (R, &Q->DeltaQUAc);
    if (Rc != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    if (Q->DiffUvDelta != 0u) {
      Rc = VpaReadDeltaQ (R, &Q->DeltaQVDc);
      if (Rc != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      Rc = VpaReadDeltaQ (R, &Q->DeltaQVAc);
      if (Rc != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    } else {
      Q->DeltaQVDc = Q->DeltaQUDc;
      Q->DeltaQVAc = Q->DeltaQUAc;
    }
  }
  R->Field = "using_qmatrix";
  Q->UsingQmatrix = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if (Q->UsingQmatrix != 0u) {
    R->Field = "qm_y";
    Q->QmY = VpaBitsRead (R, 4u);
    R->Field = "qm_u";
    Q->QmU = VpaBitsRead (R, 4u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    if (Seq->SeparateUvDeltaQ != 0u) {
      R->Field = "qm_v";
      Q->QmV = VpaBitsRead (R, 4u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    } else {
      Q->QmV = Q->QmU;
    }
  }
  return VPA_OK;
}

/* segmentation_params（规范 5.9.14）。update_data 为 0 时沿用 primary ref 那一槽保存的
   特征；primary_ref_frame 为 7 时规范强制 update_map 与 update_data 为 1。 */
static inline int
VpaSegmentationParams (VPA_BITS *R, const VPA_REF_STATE *Refs, VPA_FRAME_HEADER *Fh)
{
  static const uint32_t k_bits[VPA_SEG_LVL_MAX] = { 8u, 6u, 6u, 6u, 6u, 3u, 0u, 0u };
  static const uint32_t k_signed[VPA_SEG_LVL_MAX] = { 1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u };
  static const int32_t k_max[VPA_SEG_LVL_MAX] = {
    255, VPA_MAX_LOOP_FILTER, VPA_MAX_LOOP_FILTER, VPA_MAX_LOOP_FILTER,
    VPA_MAX_LOOP_FILTER, 7, 0, 0
  };
  VPA_SEGMENTATION *S = &Fh->Segmentation;
  const VPA_SEGMENTATION *Prev = NULL;
  uint32_t I;
  uint32_t J;

  memset (S, 0, sizeof (*S));
  if (Fh->PrimaryRefFrame != VPA_PRIMARY_REF_NONE) {
    Prev = &Refs->SavedSegmentation[Fh->RefFrameIdx[Fh->PrimaryRefFrame]];
  }
  R->Field = "segmentation_enabled";
  S->Enabled = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if (S->Enabled != 0u) {
    if (Fh->PrimaryRefFrame == VPA_PRIMARY_REF_NONE) {
      S->UpdateMap = 1u;
      S->TemporalUpdate = 0u;
      S->UpdateData = 1u;
    } else {
      R->Field = "segmentation_update_map";
      S->UpdateMap = VpaBitsRead (R, 1u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      if (S->UpdateMap != 0u) {
        R->Field = "segmentation_temporal_update";
        S->TemporalUpdate = VpaBitsRead (R, 1u);
        if (R->Err != VPA_OK) {
          return VpaFrameErr (Fh, R);
        }
      }
      R->Field = "segmentation_update_data";
      S->UpdateData = VpaBitsRead (R, 1u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
    for (I = 0u; I < VPA_MAX_SEGMENTS; I++) {
      for (J = 0u; J < VPA_SEG_LVL_MAX; J++) {
        if (S->UpdateData != 0u) {
          R->Field = "feature_enabled";
          S->FeatureEnabled[I][J] = VpaBitsRead (R, 1u);
          if (R->Err != VPA_OK) {
            return VpaFrameErr (Fh, R);
          }
          if (S->FeatureEnabled[I][J] != 0u) {
            if (k_signed[J] != 0u) {
              R->Field = "feature_value";
              S->FeatureData[I][J] =
                  VpaClip3 (-k_max[J], k_max[J], VpaBitsSu (R, k_bits[J] + 1u));
              if (R->Err != VPA_OK) {
                return VpaFrameErr (Fh, R);
              }
            } else {
              R->Field = "feature_value";
              S->FeatureData[I][J] =
                  VpaClip3 (0, k_max[J], (int32_t)VpaBitsRead (R, k_bits[J]));
              if (R->Err != VPA_OK) {
                return VpaFrameErr (Fh, R);
              }
            }
          }
        } else if (Prev != NULL) {
          S->FeatureEnabled[I][J] = Prev->FeatureEnabled[I][J];
          S->FeatureData[I][J] = Prev->FeatureData[I][J];
        }
      }
    }
  }
  for (I = 0u; I < VPA_MAX_SEGMENTS; I++) {
    for (J = 0u; J < VPA_SEG_LVL_MAX; J++) {
      if (S->FeatureEnabled[I][J] != 0u) {
        S->LastActiveSegId = I;
        if (J >= VPA_SEG_LVL_REF_FRAME) {
          S->SegIdPreSkip = 1u;
        }
      }
    }
  }
  return VPA_OK;
}

/* delta_q_params（规范 5.9.17）。 */
static inline int
VpaDeltaQParams (VPA_BITS *R, VPA_FRAME_HEADER *Fh)
{
  Fh->DeltaQPresent = 0u;
  Fh->DeltaQRes = 0u;
  if (Fh->Quant.BaseQIdx > 0u) {
    R->Field = "delta_q_present";
    Fh->DeltaQPresent = VpaBitsRead (R, 1u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  }
  if (Fh->DeltaQPresent != 0u) {
    R->Field = "delta_q_res";
    Fh->DeltaQRes = VpaBitsRead (R, 2u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  }
  return VPA_OK;
}

/* delta_lf_params（规范 5.9.18）。 */
static inline int
VpaDeltaLfParams (VPA_BITS *R, VPA_FRAME_HEADER *Fh)
{
  Fh->DeltaLfPresent = 0u;
  Fh->DeltaLfRes = 0u;
  Fh->DeltaLfMulti = 0u;
  if (Fh->DeltaQPresent != 0u) {
    if (Fh->AllowIntrabc == 0u) {
      R->Field = "delta_lf_present";
      Fh->DeltaLfPresent = VpaBitsRead (R, 1u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
    if (Fh->DeltaLfPresent != 0u) {
      R->Field = "delta_lf_res";
      Fh->DeltaLfRes = VpaBitsRead (R, 2u);
      R->Field = "delta_lf_multi";
      Fh->DeltaLfMulti = VpaBitsRead (R, 1u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
  }
  return VPA_OK;
}

/* CodedLossless 与 AllLossless（规范 5.9.2 的推导）：逐段用 get_qindex(1, segId) 判是否
   无损，全部无损且没有超分时为 AllLossless。 */
static inline void
VpaComputeLossless (VPA_FRAME_HEADER *Fh)
{
  const VPA_QUANT *Q = &Fh->Quant;
  const VPA_SEGMENTATION *S = &Fh->Segmentation;
  uint32_t Coded = 1u;
  uint32_t Seg;

  for (Seg = 0u; Seg < VPA_MAX_SEGMENTS; Seg++) {
    int32_t QIndex = (int32_t)Q->BaseQIdx;

    if ((S->Enabled != 0u) && (S->FeatureEnabled[Seg][VPA_SEG_LVL_ALT_Q] != 0u)) {
      QIndex = VpaClip3 (0, 255, QIndex + S->FeatureData[Seg][VPA_SEG_LVL_ALT_Q]);
    }
    Fh->LosslessArray[Seg] = ((QIndex == 0) && (Q->DeltaQYDc == 0) &&
                              (Q->DeltaQUDc == 0) && (Q->DeltaQUAc == 0) &&
                              (Q->DeltaQVDc == 0) && (Q->DeltaQVAc == 0)) ? 1u : 0u;
    if (Fh->LosslessArray[Seg] == 0u) {
      Coded = 0u;
    }
  }
  Fh->CodedLossless = Coded;
  Fh->AllLossless = ((Coded != 0u) && (Fh->FrameWidth == Fh->UpscaledWidth)) ? 1u : 0u;
}

/* loop_filter_params（规范 5.9.11）。未更新的参考与模式差值取 primary ref 那一槽保存的
   值；primary_ref_frame 为 7 时取规范的初值。 */
static inline int
VpaLoopFilterParams (VPA_BITS *R, const VPA_SEQ_HEADER *Seq,
                     const VPA_REF_STATE *Refs, VPA_FRAME_HEADER *Fh)
{
  static const int32_t k_default_ref[VPA_TOTAL_REFS_PER_FRAME] = {
    1, 0, 0, 0, -1, 0, -1, -1
  };
  VPA_LOOP_FILTER *L = &Fh->LoopFilter;
  uint32_t NumPlanes = (Seq->MonoChrome != 0u) ? 1u : 3u;
  uint32_t I;

  memset (L, 0, sizeof (*L));
  if ((Fh->CodedLossless != 0u) || (Fh->AllowIntrabc != 0u)) {
    for (I = 0u; I < VPA_TOTAL_REFS_PER_FRAME; I++) {
      L->RefDeltas[I] = k_default_ref[I];
    }
    return VPA_OK;
  }
  R->Field = "loop_filter_level[0]";
  L->Level[0] = VpaBitsRead (R, 6u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  R->Field = "loop_filter_level[1]";
  L->Level[1] = VpaBitsRead (R, 6u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if ((NumPlanes > 1u) && ((L->Level[0] != 0u) || (L->Level[1] != 0u))) {
    R->Field = "loop_filter_level[2]";
    L->Level[2] = VpaBitsRead (R, 6u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    R->Field = "loop_filter_level[3]";
    L->Level[3] = VpaBitsRead (R, 6u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  }
  R->Field = "loop_filter_sharpness";
  L->Sharpness = VpaBitsRead (R, 3u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  R->Field = "loop_filter_delta_enabled";
  L->DeltaEnabled = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if (Fh->PrimaryRefFrame == VPA_PRIMARY_REF_NONE) {
    for (I = 0u; I < VPA_TOTAL_REFS_PER_FRAME; I++) {
      L->RefDeltas[I] = k_default_ref[I];
    }
  } else {
    const VPA_LOOP_FILTER *Prev =
        &Refs->SavedLoopFilter[Fh->RefFrameIdx[Fh->PrimaryRefFrame]];

    for (I = 0u; I < VPA_TOTAL_REFS_PER_FRAME; I++) {
      L->RefDeltas[I] = Prev->RefDeltas[I];
    }
    for (I = 0u; I < 2u; I++) {
      L->ModeDeltas[I] = Prev->ModeDeltas[I];
    }
  }
  if (L->DeltaEnabled != 0u) {
    R->Field = "loop_filter_delta_update";
    L->DeltaUpdate = VpaBitsRead (R, 1u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    if (L->DeltaUpdate != 0u) {
      for (I = 0u; I < VPA_TOTAL_REFS_PER_FRAME; I++) {
        uint32_t Update;

        R->Field = "update_ref_delta";
        Update = VpaBitsRead (R, 1u);
        if (R->Err != VPA_OK) {
          return VpaFrameErr (Fh, R);
        }
        if (Update != 0u) {
          R->Field = "loop_filter_ref_deltas";
          L->RefDeltas[I] = VpaBitsSu (R, 7u);
          if (R->Err != VPA_OK) {
            return VpaFrameErr (Fh, R);
          }
        }
      }
      for (I = 0u; I < 2u; I++) {
        uint32_t Update;

        R->Field = "update_mode_delta";
        Update = VpaBitsRead (R, 1u);
        if (R->Err != VPA_OK) {
          return VpaFrameErr (Fh, R);
        }
        if (Update != 0u) {
          R->Field = "loop_filter_mode_deltas";
          L->ModeDeltas[I] = VpaBitsSu (R, 7u);
          if (R->Err != VPA_OK) {
            return VpaFrameErr (Fh, R);
          }
        }
      }
    }
  }
  return VPA_OK;
}

/* cdef_params（规范 5.9.19）。 */
static inline int
VpaCdefParams (VPA_BITS *R, const VPA_SEQ_HEADER *Seq, VPA_FRAME_HEADER *Fh)
{
  VPA_CDEF *C = &Fh->Cdef;
  uint32_t NumPlanes = (Seq->MonoChrome != 0u) ? 1u : 3u;
  uint32_t I;

  memset (C, 0, sizeof (*C));
  if ((Fh->CodedLossless != 0u) || (Fh->AllowIntrabc != 0u) ||
      (Seq->EnableCdef == 0u)) {
    C->Damping = 3u;
    return VPA_OK;
  }
  R->Field = "cdef_damping_minus_3";
  C->Damping = VpaBitsRead (R, 2u) + 3u;
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  R->Field = "cdef_bits";
  C->Bits = VpaBitsRead (R, 2u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  for (I = 0u; I < (1u << C->Bits); I++) {
    R->Field = "cdef_y_pri_strength";
    C->YPriStrength[I] = VpaBitsRead (R, 4u);
    R->Field = "cdef_y_sec_strength";
    C->YSecStrength[I] = VpaBitsRead (R, 2u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    if (NumPlanes > 1u) {
      R->Field = "cdef_uv_pri_strength";
      C->UvPriStrength[I] = VpaBitsRead (R, 4u);
      R->Field = "cdef_uv_sec_strength";
      C->UvSecStrength[I] = VpaBitsRead (R, 2u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
  }
  return VPA_OK;
}

/* lr_params（规范 5.9.20）。lr_type 按 Remap_Lr_Type 换成 FrameRestorationType。 */
static inline int
VpaLrParams (VPA_BITS *R, const VPA_SEQ_HEADER *Seq, VPA_FRAME_HEADER *Fh)
{
  static const uint32_t k_remap[4] = {
    VPA_RESTORE_NONE, VPA_RESTORE_SWITCHABLE, VPA_RESTORE_WIENER, VPA_RESTORE_SGRPROJ
  };
  VPA_LR *Lr = &Fh->Lr;
  uint32_t NumPlanes = (Seq->MonoChrome != 0u) ? 1u : 3u;
  uint32_t I;

  memset (Lr, 0, sizeof (*Lr));
  if ((Fh->AllLossless != 0u) || (Fh->AllowIntrabc != 0u) ||
      (Seq->EnableRestoration == 0u)) {
    return VPA_OK;
  }
  for (I = 0u; I < NumPlanes; I++) {
    uint32_t Type;

    R->Field = "lr_type";
    Type = VpaBitsRead (R, 2u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    Lr->FrameRestorationType[I] = k_remap[Type];
    if (Lr->FrameRestorationType[I] != VPA_RESTORE_NONE) {
      Lr->UsesLr = 1u;
      if (I > 0u) {
        Lr->UsesChromaLr = 1u;
      }
    }
  }
  if (Lr->UsesLr != 0u) {
    R->Field = "lr_unit_shift";
    if (Seq->Use128x128Superblock != 0u) {
      Lr->UnitShift = VpaBitsRead (R, 1u) + 1u;
    } else {
      Lr->UnitShift = VpaBitsRead (R, 1u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      if (Lr->UnitShift != 0u) {
        R->Field = "lr_unit_extra_shift";
        Lr->UnitShift += VpaBitsRead (R, 1u);
      }
    }
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    Lr->LoopRestorationSize[0] =
        VPA_RESTORATION_TILESIZE_MAX >> (2u - Lr->UnitShift);
    if ((Seq->SubsamplingX != 0u) && (Seq->SubsamplingY != 0u) &&
        (Lr->UsesChromaLr != 0u)) {
      R->Field = "lr_uv_shift";
      Lr->UvShift = VpaBitsRead (R, 1u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
    Lr->LoopRestorationSize[1] = Lr->LoopRestorationSize[0] >> Lr->UvShift;
    Lr->LoopRestorationSize[2] = Lr->LoopRestorationSize[0] >> Lr->UvShift;
  }
  return VPA_OK;
}

/* read_tx_mode（规范 5.9.21）。 */
static inline int
VpaReadTxMode (VPA_BITS *R, VPA_FRAME_HEADER *Fh)
{
  if (Fh->CodedLossless != 0u) {
    Fh->TxMode = VPA_TX_MODE_ONLY_4X4;
    return VPA_OK;
  }
  R->Field = "tx_mode_select";
  Fh->TxMode = (VpaBitsRead (R, 1u) != 0u) ? VPA_TX_MODE_SELECT : VPA_TX_MODE_LARGEST;
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  return VPA_OK;
}

/* frame_reference_mode（规范 5.9.23）。 */
static inline int
VpaFrameReferenceMode (VPA_BITS *R, VPA_FRAME_HEADER *Fh)
{
  if (Fh->FrameIsIntra != 0u) {
    Fh->ReferenceSelect = 0u;
    return VPA_OK;
  }
  R->Field = "reference_select";
  Fh->ReferenceSelect = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  return VPA_OK;
}

/* skip_mode_params 的允许判定与两个参考（规范 5.9.22）：由 7 个参考的 order hint
   找最近的前向与后向参考。Frame 给出 SkipModeFrame[0..1]。 */
static inline uint32_t
VpaSkipModeFrames (const VPA_SEQ_HEADER *Seq, const VPA_REF_STATE *Refs,
                   const VPA_FRAME_HEADER *Fh, uint32_t Frame[2])
{
  uint32_t ForwardIdx = 0xffffffffu;
  uint32_t BackwardIdx = 0xffffffffu;
  int32_t ForwardHint = 0;
  int32_t BackwardHint = 0;
  uint32_t I;

  Frame[0] = 0u;
  Frame[1] = 0u;
  if ((Fh->FrameIsIntra != 0u) || (Fh->ReferenceSelect == 0u) ||
      (Seq->EnableOrderHint == 0u)) {
    return 0u;
  }
  for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
    int32_t RefHint = (int32_t)Refs->RefOrderHint[Fh->RefFrameIdx[I]];
    int32_t Dist = VpaGetRelativeDist (Seq, (uint32_t)RefHint, Fh->OrderHint);

    if (Dist < 0) {
      if ((ForwardIdx == 0xffffffffu) ||
          (VpaGetRelativeDist (Seq, (uint32_t)RefHint, (uint32_t)ForwardHint) > 0)) {
        ForwardIdx = I;
        ForwardHint = RefHint;
      }
    } else if (Dist > 0) {
      if ((BackwardIdx == 0xffffffffu) ||
          (VpaGetRelativeDist (Seq, (uint32_t)RefHint, (uint32_t)BackwardHint) < 0)) {
        BackwardIdx = I;
        BackwardHint = RefHint;
      }
    }
  }
  if (ForwardIdx == 0xffffffffu) {
    return 0u;
  }
  if (BackwardIdx != 0xffffffffu) {
    Frame[0] = VPA_LAST_FRAME + VpaMinU32 (ForwardIdx, BackwardIdx);
    Frame[1] = VPA_LAST_FRAME + VpaMaxU32 (ForwardIdx, BackwardIdx);
    return 1u;
  }
  {
    uint32_t SecondIdx = 0xffffffffu;
    int32_t SecondHint = 0;

    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      int32_t RefHint = (int32_t)Refs->RefOrderHint[Fh->RefFrameIdx[I]];

      if (VpaGetRelativeDist (Seq, (uint32_t)RefHint, (uint32_t)ForwardHint) < 0) {
        if ((SecondIdx == 0xffffffffu) ||
            (VpaGetRelativeDist (Seq, (uint32_t)RefHint, (uint32_t)SecondHint) > 0)) {
          SecondIdx = I;
          SecondHint = RefHint;
        }
      }
    }
    if (SecondIdx == 0xffffffffu) {
      return 0u;
    }
    Frame[0] = VPA_LAST_FRAME + VpaMinU32 (ForwardIdx, SecondIdx);
    Frame[1] = VPA_LAST_FRAME + VpaMaxU32 (ForwardIdx, SecondIdx);
    return 1u;
  }
}

/* skip_mode_params（规范 5.9.22）。 */
static inline int
VpaSkipModeParams (VPA_BITS *R, const VPA_SEQ_HEADER *Seq,
                   const VPA_REF_STATE *Refs, VPA_FRAME_HEADER *Fh)
{
  Fh->SkipModeAllowed = VpaSkipModeFrames (Seq, Refs, Fh, Fh->SkipModeFrame);
  Fh->SkipModePresent = 0u;
  if (Fh->SkipModeAllowed != 0u) {
    R->Field = "skip_mode_present";
    Fh->SkipModePresent = VpaBitsRead (R, 1u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  }
  return VPA_OK;
}

/* decode_subexp（规范 5.9.28）。numSyms 是取值的个数，返回值在 0～numSyms-1。 */
static inline int
VpaDecodeSubexp (VPA_BITS *R, uint32_t NumSyms, uint32_t *Value)
{
  uint32_t I = 0u;
  uint32_t Mk = 0u;
  uint32_t K = 3u;

  for (;;) {
    uint32_t B2;
    uint32_t A;

    if (I > 24u) {
      R->Err = VPA_ERR_RANGE;
      return VPA_ERR_RANGE;
    }
    B2 = (I != 0u) ? (K + I - 1u) : K;
    A = 1u << B2;
    if (NumSyms <= (Mk + 3u * A)) {
      R->Field = "subexp_final_bits";
      *Value = VpaBitsNs (R, NumSyms - Mk) + Mk;
      if (R->Err != VPA_OK) {
        return VPA_ERR_TRUNC;
      }
      return VPA_OK;
    }
    R->Field = "subexp_more_bits";
    {
      uint32_t More = VpaBitsRead (R, 1u);

      if (R->Err != VPA_OK) {
        return VPA_ERR_TRUNC;
      }
      if (More != 0u) {
        I++;
        Mk += A;
      } else {
        R->Field = "subexp_bits";
        *Value = VpaBitsRead (R, B2) + Mk;
        if (R->Err != VPA_OK) {
          return VPA_ERR_TRUNC;
        }
        return VPA_OK;
      }
    }
  }
}

/* inverse_recenter（规范 5.9.29）。v 不为负。 */
static inline int32_t
VpaInverseRecenter (int32_t R, int32_t V)
{
  if (V > (2 * R)) {
    return V;
  }
  if ((V & 1) != 0) {
    return R - ((V + 1) >> 1);
  }
  return R + (V >> 1);
}

/* decode_unsigned_subexp_with_ref（规范 5.9.27）。 */
static inline int
VpaDecodeUnsignedSubexpWithRef (VPA_BITS *R, uint32_t Mx, int32_t Ref, int32_t *Value)
{
  uint32_t V;
  int Rc = VpaDecodeSubexp (R, Mx, &V);

  if (Rc != VPA_OK) {
    return Rc;
  }
  if ((Ref * 2) <= (int32_t)Mx) {
    *Value = VpaInverseRecenter (Ref, (int32_t)V);
  } else {
    *Value = (int32_t)Mx - 1 -
             VpaInverseRecenter ((int32_t)Mx - 1 - Ref, (int32_t)V);
  }
  return VPA_OK;
}

/* decode_signed_subexp_with_ref（规范 5.9.26）。 */
static inline int
VpaDecodeSignedSubexpWithRef (VPA_BITS *R, int32_t Low, int32_t High, int32_t Ref,
                              int32_t *Value)
{
  int32_t X;
  int Rc = VpaDecodeUnsignedSubexpWithRef (R, (uint32_t)(High - Low), Ref - Low, &X);

  if (Rc != VPA_OK) {
    return Rc;
  }
  *Value = X + Low;
  return VPA_OK;
}

/* read_global_param（规范 5.9.25）：按模型与分量取位数，以 Prev 为参照解出参数。 */
static inline int
VpaGmParam (VPA_BITS *R, VPA_FRAME_HEADER *Fh, VPA_GLOBAL_MOTION *Gm,
            uint32_t Type, uint32_t Ref, uint32_t Idx, const int32_t Prev[6])
{
  uint32_t AbsBits = VPA_GM_ABS_ALPHA_BITS;
  uint32_t PrecBits = VPA_GM_ALPHA_PREC_BITS;
  uint32_t PrecDiff;
  int32_t Round;
  int32_t Sub;
  int32_t Mx;
  int32_t RefValue;
  int32_t Value;

  if (Idx < 2u) {
    if (Type == VPA_GM_TRANSLATION) {
      AbsBits = VPA_GM_ABS_TRANS_ONLY_BITS -
                ((Fh->AllowHighPrecisionMv != 0u) ? 0u : 1u);
      PrecBits = VPA_GM_TRANS_ONLY_PREC_BITS -
                 ((Fh->AllowHighPrecisionMv != 0u) ? 0u : 1u);
    } else {
      AbsBits = VPA_GM_ABS_TRANS_BITS;
      PrecBits = VPA_GM_TRANS_PREC_BITS;
    }
  }
  PrecDiff = VPA_WARPEDMODEL_PREC_BITS - PrecBits;
  Round = ((Idx % 3u) == 2u) ? (int32_t)(1u << VPA_WARPEDMODEL_PREC_BITS) : 0;
  Sub = ((Idx % 3u) == 2u) ? (int32_t)(1u << PrecBits) : 0;
  Mx = (int32_t)(1u << AbsBits);
  RefValue = (Prev[Idx] >> PrecDiff) - Sub;
  R->Field = "gm_params";
  if (VpaDecodeSignedSubexpWithRef (R, -Mx, Mx + 1, RefValue, &Value) != VPA_OK) {
    R->Field = "gm_params";
    return VpaFrameErr (Fh, R);
  }
  Gm->Params[Ref][Idx] = Value * (int32_t)(1u << PrecDiff) + Round;
  return VPA_OK;
}

/* global_motion_params（规范 5.9.24）。PrevGmParams 取 primary ref 那一槽保存的 7 组参数，
   primary_ref_frame 为 7 时取规范的初值。 */
static inline int
VpaGlobalMotionParams (VPA_BITS *R, const VPA_REF_STATE *Refs, VPA_FRAME_HEADER *Fh)
{
  VPA_GLOBAL_MOTION *Gm = &Fh->GlobalMotion;
  uint32_t Ref;
  uint32_t I;
  int Rc;

  memset (Gm, 0, sizeof (*Gm));
  for (Ref = 0u; Ref < VPA_REFS_PER_FRAME; Ref++) {
    Gm->GmType[Ref] = VPA_GM_IDENTITY;
    for (I = 0u; I < 6u; I++) {
      Gm->Params[Ref][I] = ((I % 3u) == 2u)
                               ? (int32_t)(1u << VPA_WARPEDMODEL_PREC_BITS) : 0;
    }
  }
  if (Fh->FrameIsIntra != 0u) {
    return VPA_OK;
  }
  for (Ref = 0u; Ref < VPA_REFS_PER_FRAME; Ref++) {
    int32_t Prev[6];
    uint32_t IsGlobal;
    uint32_t Type;

    if (Fh->PrimaryRefFrame == VPA_PRIMARY_REF_NONE) {
      for (I = 0u; I < 6u; I++) {
        Prev[I] = ((I % 3u) == 2u) ? (int32_t)(1u << VPA_WARPEDMODEL_PREC_BITS) : 0;
      }
    } else {
      uint32_t Slot = Fh->RefFrameIdx[Fh->PrimaryRefFrame];

      for (I = 0u; I < 6u; I++) {
        Prev[I] = Refs->SavedGmParams[Slot][Ref][I];
      }
    }
    R->Field = "is_global";
    IsGlobal = VpaBitsRead (R, 1u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    if (IsGlobal != 0u) {
      uint32_t IsRotZoom;

      R->Field = "is_rot_zoom";
      IsRotZoom = VpaBitsRead (R, 1u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      if (IsRotZoom != 0u) {
        Type = VPA_GM_ROTZOOM;
      } else {
        uint32_t IsTranslation;

        R->Field = "is_translation";
        IsTranslation = VpaBitsRead (R, 1u);
        if (R->Err != VPA_OK) {
          return VpaFrameErr (Fh, R);
        }
        Type = (IsTranslation != 0u) ? VPA_GM_TRANSLATION : VPA_GM_AFFINE;
      }
    } else {
      Type = VPA_GM_IDENTITY;
    }
    Gm->GmType[Ref] = Type;
    if (Type >= VPA_GM_ROTZOOM) {
      Rc = VpaGmParam (R, Fh, Gm, Type, Ref, 2u, Prev);
      if (Rc != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      Rc = VpaGmParam (R, Fh, Gm, Type, Ref, 3u, Prev);
      if (Rc != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      if (Type == VPA_GM_AFFINE) {
        Rc = VpaGmParam (R, Fh, Gm, Type, Ref, 4u, Prev);
        if (Rc != VPA_OK) {
          return VpaFrameErr (Fh, R);
        }
        Rc = VpaGmParam (R, Fh, Gm, Type, Ref, 5u, Prev);
        if (Rc != VPA_OK) {
          return VpaFrameErr (Fh, R);
        }
      } else {
        Gm->Params[Ref][4] = -Gm->Params[Ref][3];
        Gm->Params[Ref][5] = Gm->Params[Ref][2];
      }
    }
    if (Type >= VPA_GM_TRANSLATION) {
      Rc = VpaGmParam (R, Fh, Gm, Type, Ref, 0u, Prev);
      if (Rc != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      Rc = VpaGmParam (R, Fh, Gm, Type, Ref, 1u, Prev);
      if (Rc != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
  }
  return VPA_OK;
}

/* film_grain_params（规范 5.9.30）。update_grain 为 0 时从 film_grain_params_ref_idx
   那一槽载入参数，只保留本帧的 grain_seed。 */
static inline int
VpaFilmGrainParams (VPA_BITS *R, const VPA_SEQ_HEADER *Seq,
                    const VPA_REF_STATE *Refs, VPA_FRAME_HEADER *Fh)
{
  VPA_FILM_GRAIN *G = &Fh->FilmGrain;
  uint32_t NumPosLuma;
  uint32_t NumPosChroma;
  uint32_t I;

  memset (G, 0, sizeof (*G));
  if ((Seq->FilmGrainParamsPresent == 0u) ||
      ((Fh->ShowFrame == 0u) && (Fh->ShowableFrame == 0u))) {
    return VPA_OK;
  }
  R->Field = "apply_grain";
  G->ApplyGrain = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if (G->ApplyGrain == 0u) {
    return VPA_OK;
  }
  R->Field = "grain_seed";
  G->GrainSeed = VpaBitsRead (R, 16u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if (Fh->FrameType == VPA_FRAME_TYPE_INTER) {
    R->Field = "update_grain";
    G->UpdateGrain = VpaBitsRead (R, 1u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  } else {
    G->UpdateGrain = 1u;
  }
  if (G->UpdateGrain == 0u) {
    uint32_t Seed;
    uint32_t Found = 0u;

    R->Field = "film_grain_params_ref_idx";
    G->FilmGrainParamsRefIdx = VpaBitsRead (R, 3u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      if (Fh->RefFrameIdx[I] == G->FilmGrainParamsRefIdx) {
        Found = 1u;
      }
    }
    if (Found == 0u) {
      return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "film_grain_params_ref_idx",
                        G->FilmGrainParamsRefIdx, R->BitPos);
    }
    Seed = G->GrainSeed;
    *G = Refs->SavedFilmGrain[G->FilmGrainParamsRefIdx];
    G->GrainSeed = Seed;
    G->UpdateGrain = 0u;
    return VPA_OK;
  }
  R->Field = "num_y_points";
  G->NumYPoints = VpaBitsRead (R, 4u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if (G->NumYPoints > VPA_MAX_GRAIN_Y_POINTS) {
    return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "num_y_points",
                      G->NumYPoints, R->BitPos);
  }
  for (I = 0u; I < G->NumYPoints; I++) {
    R->Field = "point_y_value";
    G->PointYValue[I] = VpaBitsRead (R, 8u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    if ((I > 0u) && (G->PointYValue[I] <= G->PointYValue[I - 1u])) {
      return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "point_y_value",
                        G->PointYValue[I], R->BitPos);
    }
    R->Field = "point_y_scaling";
    G->PointYScaling[I] = VpaBitsRead (R, 8u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  }
  if (Seq->MonoChrome != 0u) {
    G->ChromaScalingFromLuma = 0u;
  } else {
    R->Field = "chroma_scaling_from_luma";
    G->ChromaScalingFromLuma = VpaBitsRead (R, 1u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  }
  if ((Seq->MonoChrome != 0u) || (G->ChromaScalingFromLuma != 0u) ||
      ((Seq->SubsamplingX != 0u) && (Seq->SubsamplingY != 0u) &&
       (G->NumYPoints == 0u))) {
    G->NumCbPoints = 0u;
    G->NumCrPoints = 0u;
  } else {
    R->Field = "num_cb_points";
    G->NumCbPoints = VpaBitsRead (R, 4u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    if (G->NumCbPoints > VPA_MAX_GRAIN_CB_POINTS) {
      return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "num_cb_points",
                        G->NumCbPoints, R->BitPos);
    }
    for (I = 0u; I < G->NumCbPoints; I++) {
      R->Field = "point_cb_value";
      G->PointCbValue[I] = VpaBitsRead (R, 8u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      if ((I > 0u) && (G->PointCbValue[I] <= G->PointCbValue[I - 1u])) {
        return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "point_cb_value",
                          G->PointCbValue[I], R->BitPos);
      }
      R->Field = "point_cb_scaling";
      G->PointCbScaling[I] = VpaBitsRead (R, 8u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
    R->Field = "num_cr_points";
    G->NumCrPoints = VpaBitsRead (R, 4u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
    if (G->NumCrPoints > VPA_MAX_GRAIN_CR_POINTS) {
      return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "num_cr_points",
                        G->NumCrPoints, R->BitPos);
    }
    for (I = 0u; I < G->NumCrPoints; I++) {
      R->Field = "point_cr_value";
      G->PointCrValue[I] = VpaBitsRead (R, 8u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
      if ((I > 0u) && (G->PointCrValue[I] <= G->PointCrValue[I - 1u])) {
        return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "point_cr_value",
                          G->PointCrValue[I], R->BitPos);
      }
      R->Field = "point_cr_scaling";
      G->PointCrScaling[I] = VpaBitsRead (R, 8u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
  }
  R->Field = "grain_scaling_minus_8";
  G->GrainScalingMinus8 = VpaBitsRead (R, 2u);
  R->Field = "ar_coeff_lag";
  G->ArCoeffLag = VpaBitsRead (R, 2u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  NumPosLuma = 2u * G->ArCoeffLag * (G->ArCoeffLag + 1u);
  if (G->NumYPoints != 0u) {
    NumPosChroma = NumPosLuma + 1u;
    for (I = 0u; I < NumPosLuma; I++) {
      R->Field = "ar_coeffs_y_plus_128";
      G->ArCoeffsYPlus128[I] = VpaBitsRead (R, 8u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
  } else {
    NumPosChroma = NumPosLuma;
  }
  if ((G->ChromaScalingFromLuma != 0u) || (G->NumCbPoints != 0u)) {
    for (I = 0u; I < NumPosChroma; I++) {
      R->Field = "ar_coeffs_cb_plus_128";
      G->ArCoeffsCbPlus128[I] = VpaBitsRead (R, 8u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
  }
  if ((G->ChromaScalingFromLuma != 0u) || (G->NumCrPoints != 0u)) {
    for (I = 0u; I < NumPosChroma; I++) {
      R->Field = "ar_coeffs_cr_plus_128";
      G->ArCoeffsCrPlus128[I] = VpaBitsRead (R, 8u);
      if (R->Err != VPA_OK) {
        return VpaFrameErr (Fh, R);
      }
    }
  }
  R->Field = "ar_coeff_shift_minus_6";
  G->ArCoeffShiftMinus6 = VpaBitsRead (R, 2u);
  R->Field = "grain_scale_shift";
  G->GrainScaleShift = VpaBitsRead (R, 2u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  if (G->NumCbPoints != 0u) {
    R->Field = "cb_mult";
    G->CbMult = VpaBitsRead (R, 8u);
    R->Field = "cb_luma_mult";
    G->CbLumaMult = VpaBitsRead (R, 8u);
    R->Field = "cb_offset";
    G->CbOffset = VpaBitsRead (R, 9u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  }
  if (G->NumCrPoints != 0u) {
    R->Field = "cr_mult";
    G->CrMult = VpaBitsRead (R, 8u);
    R->Field = "cr_luma_mult";
    G->CrLumaMult = VpaBitsRead (R, 8u);
    R->Field = "cr_offset";
    G->CrOffset = VpaBitsRead (R, 9u);
    if (R->Err != VPA_OK) {
      return VpaFrameErr (Fh, R);
    }
  }
  R->Field = "overlap_flag";
  G->OverlapFlag = VpaBitsRead (R, 1u);
  R->Field = "clip_to_restricted_range";
  G->ClipToRestrictedRange = VpaBitsRead (R, 1u);
  if (R->Err != VPA_OK) {
    return VpaFrameErr (Fh, R);
  }
  return VPA_OK;
}

/* 帧头的后半：从 HeaderBits 接着读，读完整个非压缩头。调用前先调
   VpaFrameHeaderParse。show_existing_frame 没有后半，直接返回。 */
static inline int
VpaFrameHeaderParseRest (const uint8_t *Payload, size_t Bytes,
                         const VPA_SEQ_HEADER *Seq, const VPA_REF_STATE *Refs,
                         VPA_FRAME_HEADER *Fh)
{
  VPA_BITS R;
  int Rc;

  if (Fh->Stop == VPA_FRAME_STOP_EXISTING) {
    Fh->HeaderEndBits = Fh->HeaderBits;
    return VPA_OK;
  }
  if (Fh->HeaderBits > (Bytes * 8u)) {
    return VpaErrSet (&Fh->Err, VPA_ERR_TRUNC, "frame_header", 0u, Fh->HeaderBits);
  }
  VpaBitsInit (&R, Payload, Bytes);
  R.BitPos = Fh->HeaderBits;

  if (Fh->FrameIsIntra == 0u) {
    R.Field = "is_motion_mode_switchable";
    Fh->IsMotionModeSwitchable = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
    if ((Fh->ErrorResilientMode != 0u) || (Seq->EnableRefFrameMvs == 0u)) {
      Fh->UseRefFrameMvs = 0u;
    } else {
      R.Field = "use_ref_frame_mvs";
      Fh->UseRefFrameMvs = VpaBitsRead (&R, 1u);
      if (R.Err != VPA_OK) {
        goto trunc;
      }
    }
  }
  if ((Seq->ReducedStillPictureHeader != 0u) || (Fh->DisableCdfUpdate != 0u)) {
    Fh->DisableFrameEndUpdateCdf = 1u;
  } else {
    R.Field = "disable_frame_end_update_cdf";
    Fh->DisableFrameEndUpdateCdf = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  }
  Rc = VpaTileInfo (&R, Seq, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Rc = VpaQuantParams (&R, Seq, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Rc = VpaSegmentationParams (&R, Refs, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Rc = VpaDeltaQParams (&R, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Rc = VpaDeltaLfParams (&R, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  VpaComputeLossless (Fh);
  Rc = VpaLoopFilterParams (&R, Seq, Refs, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Rc = VpaCdefParams (&R, Seq, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Rc = VpaLrParams (&R, Seq, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Rc = VpaReadTxMode (&R, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Rc = VpaFrameReferenceMode (&R, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Rc = VpaSkipModeParams (&R, Seq, Refs, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  if ((Fh->FrameIsIntra != 0u) || (Fh->ErrorResilientMode != 0u) ||
      (Seq->EnableWarpedMotion == 0u)) {
    Fh->AllowWarpedMotion = 0u;
  } else {
    R.Field = "allow_warped_motion";
    Fh->AllowWarpedMotion = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  }
  R.Field = "reduced_tx_set";
  Fh->ReducedTxSet = VpaBitsRead (&R, 1u);
  if (R.Err != VPA_OK) {
    goto trunc;
  }
  Rc = VpaGlobalMotionParams (&R, Refs, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Rc = VpaFilmGrainParams (&R, Seq, Refs, Fh);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Fh->HeaderEndBits = R.BitPos;
  Fh->Stop = VPA_FRAME_STOP_END;
  return VPA_OK;

trunc:
  return VpaErrSet (&Fh->Err, R.Err, R.Field, 0u, R.BitPos);
}

/* ---- tile 组（规范 5.11.1） ------------------------------------------------------------------ */

typedef struct {
  uint32_t TileNum;   /* 整帧里的 tile 下标，按光栅次序 */
  uint32_t Row;
  uint32_t Column;
  size_t   Offset;    /* 相对 tile 组起点的字节偏移 */
  size_t   Bytes;
} VPA_TILE_ENTRY;

typedef struct {
  uint32_t      StartAndEndPresent;
  uint32_t      TgStart;
  uint32_t      TgEnd;
  uint32_t      NumTiles;
  uint32_t      TileCount;
  VPA_TILE_ENTRY Tile[VPA_MAX_TILES];
  VPA_ERR       Err;
} VPA_TILE_GROUP;

/* 解析 tile 组。Payload 指向 tile 组数据的起点：独立的 tile 组 OBU 是载荷开头，
   整帧 OBU 是帧头按字节对齐之后（见 VpaTileGroupFromFrameObu）。IsFrameObu 非 0 时
   按规范要求 tile_start_and_end_present_flag 为 0。最后一个 tile 的长度取剩余字节，
   含 OBU 的 trailing bits。 */
static inline int
VpaTileGroupParse (const uint8_t *Payload, size_t Bytes,
                   const VPA_TILE_INFO *Tile, uint32_t IsFrameObu,
                   VPA_TILE_GROUP *Tg)
{
  VPA_BITS R;
  uint32_t NumTiles = Tile->TileCols * Tile->TileRows;
  uint32_t TileNum;
  size_t Cur;

  memset (Tg, 0, sizeof (*Tg));
  Tg->NumTiles = NumTiles;
  if (NumTiles == 0u) {
    return VpaErrSet (&Tg->Err, VPA_ERR_CONFORM, "tile_cols", Tile->TileCols, 0u);
  }
  VpaBitsInit (&R, Payload, Bytes);
  if (NumTiles > 1u) {
    R.Field = "tile_start_and_end_present_flag";
    Tg->StartAndEndPresent = VpaBitsRead (&R, 1u);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  }
  if (Tg->StartAndEndPresent != 0u) {
    uint32_t TileBits = Tile->TileColsLog2 + Tile->TileRowsLog2;

    if (IsFrameObu != 0u) {
      return VpaErrSet (&Tg->Err, VPA_ERR_CONFORM, "tile_start_and_end_present_flag",
                        1u, 0u);
    }
    R.Field = "tg_start";
    Tg->TgStart = VpaBitsRead (&R, TileBits);
    R.Field = "tg_end";
    Tg->TgEnd = VpaBitsRead (&R, TileBits);
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  } else {
    Tg->TgStart = 0u;
    Tg->TgEnd = NumTiles - 1u;
  }
  if (Tg->TgStart > Tg->TgEnd) {
    return VpaErrSet (&Tg->Err, VPA_ERR_CONFORM, "tg_start", Tg->TgStart, R.BitPos);
  }
  if (Tg->TgEnd >= NumTiles) {
    return VpaErrSet (&Tg->Err, VPA_ERR_CONFORM, "tg_end", Tg->TgEnd, R.BitPos);
  }
  while ((R.BitPos & 7u) != 0u) {
    R.Field = "tile_group.byte_alignment";
    if (VpaBitsRead (&R, 1u) != 0u) {
      return VpaErrSet (&Tg->Err, VPA_ERR_CONFORM, "tile_group.byte_alignment",
                        1u, R.BitPos - 1u);
    }
    if (R.Err != VPA_OK) {
      goto trunc;
    }
  }
  Cur = R.BitPos / 8u;
  if (Cur > Bytes) {
    return VpaErrSet (&Tg->Err, VPA_ERR_TRUNC, "tile_group.header_bytes",
                      (uint32_t)Cur, R.BitPos);
  }
  Tg->TileCount = Tg->TgEnd - Tg->TgStart + 1u;
  for (TileNum = Tg->TgStart; TileNum <= Tg->TgEnd; TileNum++) {
    VPA_TILE_ENTRY *Entry = &Tg->Tile[TileNum - Tg->TgStart];
    size_t Size;
    size_t SizeFieldPos = Cur;

    if (TileNum == Tg->TgEnd) {
      Size = Bytes - Cur;
    } else {
      uint32_t Width = Tile->TileSizeBytes;
      uint32_t Value = 0u;
      uint32_t I;

      if ((Width == 0u) || (Width > 4u)) {
        return VpaErrSet (&Tg->Err, VPA_ERR_CONFORM, "tile_size_bytes_minus_1",
                          Width, Cur);
      }
      if ((Cur + (size_t)Width) > Bytes) {
        R.Field = "tile_size_minus_1";
        R.Err = VPA_ERR_TRUNC;
        goto trunc;
      }
      for (I = 0u; I < Width; I++) {
        Value |= (uint32_t)Payload[Cur + I] << (8u * I);
      }
      Cur += (size_t)Width;
      Size = (size_t)Value + 1u;
      if (Size > (Bytes - Cur)) {
        return VpaErrSet (&Tg->Err, VPA_ERR_CONFORM, "tile_size_minus_1",
                          Value, SizeFieldPos);
      }
    }
    Entry->TileNum = TileNum;
    Entry->Row = TileNum / Tile->TileCols;
    Entry->Column = TileNum % Tile->TileCols;
    Entry->Offset = Cur;
    Entry->Bytes = Size;
    Cur += Size;
  }
  return VPA_OK;

trunc:
  return VpaErrSet (&Tg->Err, R.Err, R.Field, 0u, R.BitPos);
}

/* 整帧 OBU 的 tile 组：帧头按字节对齐之后就是 tile 组。 */
static inline int
VpaTileGroupFromFrameObu (const VPA_OBU *Obu, const VPA_FRAME_HEADER *Fh,
                          VPA_TILE_GROUP *Tg)
{
  size_t HeaderBytes = (Fh->HeaderEndBits + 7u) / 8u;

  if (HeaderBytes > (size_t)Obu->Size) {
    memset (Tg, 0, sizeof (*Tg));
    return VpaErrSet (&Tg->Err, VPA_ERR_TRUNC, "frame_obu.header_bytes",
                      (uint32_t)HeaderBytes, 0u);
  }
  return VpaTileGroupParse (Obu->Payload + HeaderBytes,
                            (size_t)Obu->Size - HeaderBytes, &Fh->Tile, 1u, Tg);
}

/* 独立的 tile 组 OBU：载荷开头就是 tile 组。一帧有多个 tile 组 OBU 时，每个 OBU 的
   TgStart 是否接在上一个 OBU 的末尾之后由调用方核：这里只核对单个 OBU 内部的起止与
   长度，不知道整帧已经收到第几个 tile。 */
static inline int
VpaTileGroupFromObu (const VPA_OBU *Obu, const VPA_FRAME_HEADER *Fh,
                     VPA_TILE_GROUP *Tg)
{
  if (Obu->Type != VPA_OBU_TILE_GROUP) {
    memset (Tg, 0, sizeof (*Tg));
    return VpaErrSet (&Tg->Err, VPA_ERR_OBU, "obu.obu_type", Obu->Type, 0u);
  }
  return VpaTileGroupParse (Obu->Payload, (size_t)Obu->Size, &Fh->Tile, 0u, Tg);
}

/* ---- 参考状态、表面分配与 DXVA 结构 --------------------------------------------------------- */

/* 清成初值：八个槽全空（表面号 VPA_NO_SURFACE、RefValid 为 0），帧计数为 0。 */
static inline void
VpaRefStateInit (VPA_REF_STATE *State)
{
  uint32_t I;

  memset (State, 0, sizeof (*State));
  for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
    State->SlotSurface[I] = VPA_NO_SURFACE;
  }
}

/* 新帧的表面：没有被任何有效槽占用的最小号。八个槽占不满十个表面，按构造不会失败；
   仍然返回原因，避免以后改槽数时静默越界。 */
static inline int
VpaAllocSurface (const VPA_REF_STATE *State, uint32_t *Surface, VPA_ERR *Err)
{
  uint32_t Used = 0u;
  uint32_t I;

  for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
    if ((State->RefValid[I] != 0u) && (State->SlotSurface[I] < VPA_SURFACE_POOL)) {
      Used |= 1u << State->SlotSurface[I];
    }
  }
  for (I = 0u; I < VPA_SURFACE_POOL; I++) {
    if ((Used & (1u << I)) == 0u) {
      *Surface = I;
      return VPA_OK;
    }
  }
  return VpaErrSet (Err, VPA_ERR_CAPACITY, "surface_pool", VPA_SURFACE_POOL, 0u);
}

/* 不小于 1 的 2 的幂取指数；环路恢复的单元大小只有 64、128、256 三种。 */
static inline uint32_t
VpaLog2Floor (uint32_t Value)
{
  uint32_t N = 0u;

  while ((Value >> 1u) != 0u) {
    Value >>= 1u;
    N++;
  }
  return N;
}

/* 按规范 7.20 把本帧的状态写进 refresh_frame_flags 指到的槽。SavedOrderHints 是规范
   5.9.2 的 OrderHints：帧内帧全 0，其余帧取 RefOrderHint[ref_frame_idx[j]]。颗粒参数只在
   film_grain_params_present 为 1 时保存，与规范的条件相同。 */
static inline void
VpaRefStateUpdate (const VPA_SEQ_HEADER *Seq, const VPA_FRAME_HEADER *Fh,
                   uint32_t Surface, VPA_REF_STATE *State)
{
  uint32_t Hints[VPA_REFS_PER_FRAME];
  uint32_t I;
  uint32_t J;
  uint32_t K;

  for (J = 0u; J < VPA_REFS_PER_FRAME; J++) {
    uint32_t Slot = Fh->RefFrameIdx[J];

    Hints[J] = 0u;
    if ((Fh->FrameIsIntra == 0u) && (Slot < VPA_NUM_REF_FRAMES)) {
      /* 规范 5.9.2 读到 ref_order_hint 时把它写进 RefOrderHint；本结构里帧头读到的
         那一份是 Fh->RefOrderHint，参考槽保存的是 State->RefOrderHint。error_resilient_mode
         为 1 时用前者，否则用后者。 */
      Hints[J] = (Fh->ErrorResilientMode != 0u) ? Fh->RefOrderHint[Slot]
                                                : State->RefOrderHint[Slot];
    }
  }
  for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
    if ((Fh->RefreshFrameFlags & (1u << I)) == 0u) {
      continue;
    }
    State->RefValid[I] = 1u;
    State->RefFrameId[I] = Fh->CurrentFrameId;
    State->RefUpscaledWidth[I] = Fh->UpscaledWidth;
    State->RefFrameWidth[I] = Fh->FrameWidth;
    State->RefFrameHeight[I] = Fh->FrameHeight;
    State->RefRenderWidth[I] = Fh->RenderWidth;
    State->RefRenderHeight[I] = Fh->RenderHeight;
    State->RefMiCols[I] = Fh->MiCols;
    State->RefMiRows[I] = Fh->MiRows;
    State->RefFrameType[I] = Fh->FrameType;
    State->RefSubsamplingX[I] = Seq->SubsamplingX;
    State->RefSubsamplingY[I] = Seq->SubsamplingY;
    State->RefBitDepth[I] = Seq->BitDepth;
    State->RefOrderHint[I] = Fh->OrderHint;
    for (J = 0u; J < VPA_REFS_PER_FRAME; J++) {
      State->SavedOrderHints[I][J] = Hints[J];
    }
    State->SavedLoopFilter[I] = Fh->LoopFilter;
    State->SavedSegmentation[I] = Fh->Segmentation;
    for (J = 0u; J < VPA_REFS_PER_FRAME; J++) {
      for (K = 0u; K < 6u; K++) {
        State->SavedGmParams[I][J][K] = Fh->GlobalMotion.Params[J][K];
      }
    }
    if (Seq->FilmGrainParamsPresent != 0u) {
      State->SavedFilmGrain[I] = Fh->FilmGrain;
    }
    State->SlotSurface[I] = Surface;
  }
}

/* show_existing_frame 所指的帧是关键帧时，规范 5.9.2 把 refresh_frame_flags 取成全 1；
   7.21 载入之后 7.20 把这一帧的状态写回全部槽。载入的值就是该槽保存的值，所以这里把
   该槽的每一项复制到其余槽。 */
static inline void
VpaRefStateRefreshAll (VPA_REF_STATE *State, uint32_t MapIdx)
{
  uint32_t I;
  uint32_t J;
  uint32_t K;

  for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
    if (I == MapIdx) {
      continue;
    }
    State->RefValid[I] = State->RefValid[MapIdx];
    State->RefFrameType[I] = State->RefFrameType[MapIdx];
    State->RefOrderHint[I] = State->RefOrderHint[MapIdx];
    State->RefFrameId[I] = State->RefFrameId[MapIdx];
    State->RefUpscaledWidth[I] = State->RefUpscaledWidth[MapIdx];
    State->RefFrameWidth[I] = State->RefFrameWidth[MapIdx];
    State->RefFrameHeight[I] = State->RefFrameHeight[MapIdx];
    State->RefRenderWidth[I] = State->RefRenderWidth[MapIdx];
    State->RefRenderHeight[I] = State->RefRenderHeight[MapIdx];
    State->RefMiCols[I] = State->RefMiCols[MapIdx];
    State->RefMiRows[I] = State->RefMiRows[MapIdx];
    State->RefSubsamplingX[I] = State->RefSubsamplingX[MapIdx];
    State->RefSubsamplingY[I] = State->RefSubsamplingY[MapIdx];
    State->RefBitDepth[I] = State->RefBitDepth[MapIdx];
    for (J = 0u; J < VPA_REFS_PER_FRAME; J++) {
      State->SavedOrderHints[I][J] = State->SavedOrderHints[MapIdx][J];
    }
    State->SavedLoopFilter[I] = State->SavedLoopFilter[MapIdx];
    State->SavedSegmentation[I] = State->SavedSegmentation[MapIdx];
    for (J = 0u; J < VPA_REFS_PER_FRAME; J++) {
      for (K = 0u; K < 6u; K++) {
        State->SavedGmParams[I][J][K] = State->SavedGmParams[MapIdx][J][K];
      }
    }
    State->SavedFilmGrain[I] = State->SavedFilmGrain[MapIdx];
    State->SlotSurface[I] = State->SlotSurface[MapIdx];
  }
}

/* DXVA_PicParams_AV1 的填写。字段的语义按 SDK 的 dxva.h 与 mesa 的 d3d12 解码器：
   width/height 是编码尺寸，超分时 width 取放大后的宽；tile 的宽高以超块为单位、
   不减 1；frame_refs[i].Index 是 ref_frame_idx[i]；无效槽的 Index 与
   RefFrameMapTextureIndex 都填 0xFF；cdef.damping 是 damping 减 3；不用量化矩阵时三个
   qm 填 0xFF；没有环路恢复时 log2 单元大小填 8；颗粒的 AR 系数、两个乘数与 offset
   都填规范读到的原值（AR 系数与乘数是加 128 之后的值、offset 是加 256 之后的值），
   与 MPP 的 DXVA 填法与读法、寄存器库的读法相同（mesa 的 d3d12 解码器此处填有符号系数，
   不照它）；tx_mode 两位按 0 = ONLY_4X4、1 = LARGEST、
   2 = SELECT；reference_frame_update 是 refresh_frame_flags 非 0。帧内帧的头里没有
   插值滤波，interp_filter 填 0。 */
static inline int
VpaFillPicParams (const VPA_SEQ_HEADER *Seq, const VPA_FRAME_HEADER *Fh,
                  const VPA_REF_STATE *State, uint32_t Surface,
                  DXVA_PicParams_AV1 *Pp, VPA_ERR *Err)
{
  const VPA_TILE_INFO *Tile = &Fh->Tile;
  const VPA_FILM_GRAIN *G = &Fh->FilmGrain;
  uint32_t Sum;
  uint32_t I;
  uint32_t J;

  VpaErrClear (Err);
  memset (Pp, 0, sizeof (*Pp));
  if (Surface >= VPA_SURFACE_POOL) {
    return VpaErrSet (Err, VPA_ERR_RANGE, "CurrPicTextureIndex", Surface, 0u);
  }
  if ((Tile->TileCols == 0u) || (Tile->TileCols > VPA_MAX_TILE_COLS)) {
    return VpaErrSet (Err, VPA_ERR_CONFORM, "tile_cols", Tile->TileCols, 0u);
  }
  if ((Tile->TileRows == 0u) || (Tile->TileRows > VPA_MAX_TILE_ROWS)) {
    return VpaErrSet (Err, VPA_ERR_CONFORM, "tile_rows", Tile->TileRows, 0u);
  }

  Pp->width = Fh->UpscaledWidth;
  Pp->height = Fh->FrameHeight;
  Pp->max_width = Seq->MaxFrameWidth;
  Pp->max_height = Seq->MaxFrameHeight;
  Pp->CurrPicTextureIndex = (UCHAR)Surface;
  Pp->superres_denom = (UCHAR)Fh->SuperresDenom;
  Pp->bitdepth = (UCHAR)Seq->BitDepth;
  Pp->seq_profile = (UCHAR)Seq->SeqProfile;

  Pp->tiles.cols = (UCHAR)Tile->TileCols;
  Pp->tiles.rows = (UCHAR)Tile->TileRows;
  Pp->tiles.context_update_id = (USHORT)Tile->ContextUpdateTileId;
  /* 最后一列与最后一行取整帧的超块数减前面各列、各行之和：帧宽不是超块的整数倍时，
     最后一个 tile 只有一部分超块，按边界差直接右移会少算一列。 */
  Sum = 0u;
  for (I = 0u; (I + 1u) < Tile->TileCols; I++) {
    uint32_t Width = (Tile->MiColStarts[I + 1u] - Tile->MiColStarts[I]) >> Tile->SbShift;

    Pp->tiles.widths[I] = (USHORT)Width;
    Sum += Width;
  }
  Pp->tiles.widths[Tile->TileCols - 1u] = (USHORT)(Tile->SbCols - Sum);
  Sum = 0u;
  for (I = 0u; (I + 1u) < Tile->TileRows; I++) {
    uint32_t Height = (Tile->MiRowStarts[I + 1u] - Tile->MiRowStarts[I]) >> Tile->SbShift;

    Pp->tiles.heights[I] = (USHORT)Height;
    Sum += Height;
  }
  Pp->tiles.heights[Tile->TileRows - 1u] = (USHORT)(Tile->SbRows - Sum);

  Pp->coding.use_128x128_superblock = Seq->Use128x128Superblock;
  Pp->coding.intra_edge_filter = Seq->EnableIntraEdgeFilter;
  Pp->coding.interintra_compound = Seq->EnableInterintraCompound;
  Pp->coding.masked_compound = Seq->EnableMaskedCompound;
  Pp->coding.warped_motion = Fh->AllowWarpedMotion;
  Pp->coding.dual_filter = Seq->EnableDualFilter;
  Pp->coding.jnt_comp = Seq->EnableJntComp;
  Pp->coding.screen_content_tools = Fh->AllowScreenContentTools;
  Pp->coding.integer_mv = Fh->ForceIntegerMv;
  Pp->coding.cdef = Seq->EnableCdef;
  Pp->coding.restoration = Seq->EnableRestoration;
  Pp->coding.film_grain = Seq->FilmGrainParamsPresent;
  Pp->coding.intrabc = Fh->AllowIntrabc;
  Pp->coding.high_precision_mv = Fh->AllowHighPrecisionMv;
  Pp->coding.switchable_motion_mode = Fh->IsMotionModeSwitchable;
  Pp->coding.filter_intra = Seq->EnableFilterIntra;
  Pp->coding.disable_frame_end_update_cdf = Fh->DisableFrameEndUpdateCdf;
  Pp->coding.disable_cdf_update = Fh->DisableCdfUpdate;
  Pp->coding.reference_mode = Fh->ReferenceSelect;
  Pp->coding.skip_mode = Fh->SkipModePresent;
  Pp->coding.reduced_tx_set = Fh->ReducedTxSet;
  Pp->coding.superres = Fh->UseSuperres;
  Pp->coding.tx_mode = Fh->TxMode & 3u;
  Pp->coding.use_ref_frame_mvs = Fh->UseRefFrameMvs;
  Pp->coding.enable_ref_frame_mvs = Seq->EnableRefFrameMvs;
  Pp->coding.reference_frame_update = (Fh->RefreshFrameFlags != 0u) ? 1u : 0u;

  Pp->format.frame_type = Fh->FrameType & 3u;
  Pp->format.show_frame = Fh->ShowFrame;
  Pp->format.showable_frame = Fh->ShowableFrame;
  Pp->format.subsampling_x = Seq->SubsamplingX;
  Pp->format.subsampling_y = Seq->SubsamplingY;
  Pp->format.mono_chrome = Seq->MonoChrome;

  Pp->primary_ref_frame = (UCHAR)Fh->PrimaryRefFrame;
  Pp->order_hint = (UCHAR)Fh->OrderHint;
  Pp->order_hint_bits = (UCHAR)Seq->OrderHintBits;

  for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
    DXVA_PicEntry_AV1 *Entry = &Pp->frame_refs[I];
    uint32_t Slot = Fh->RefFrameIdx[I];

    if ((Slot < VPA_NUM_REF_FRAMES) && (State->RefValid[Slot] != 0u)) {
      Entry->width = State->RefUpscaledWidth[Slot];
      Entry->height = State->RefFrameHeight[Slot];
      Entry->Index = (UCHAR)Slot;
      for (J = 0u; J < 6u; J++) {
        Entry->wmmat[J] = Fh->GlobalMotion.Params[I][J];
      }
      Entry->wminvalid = (Fh->GlobalMotion.GmType[I] == VPA_GM_IDENTITY) ? 1u : 0u;
      Entry->wmtype = Fh->GlobalMotion.GmType[I] & 3u;
    } else {
      Entry->Index = (UCHAR)VPA_INVALID_TEXTURE;
    }
  }
  for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
    Pp->RefFrameMapTextureIndex[I] =
        (State->RefValid[I] != 0u) ? (UCHAR)State->SlotSurface[I]
                                   : (UCHAR)VPA_INVALID_TEXTURE;
  }

  Pp->loop_filter.filter_level[0] = (UCHAR)Fh->LoopFilter.Level[0];
  Pp->loop_filter.filter_level[1] = (UCHAR)Fh->LoopFilter.Level[1];
  Pp->loop_filter.filter_level_u = (UCHAR)Fh->LoopFilter.Level[2];
  Pp->loop_filter.filter_level_v = (UCHAR)Fh->LoopFilter.Level[3];
  Pp->loop_filter.sharpness_level = (UCHAR)Fh->LoopFilter.Sharpness;
  Pp->loop_filter.mode_ref_delta_enabled = Fh->LoopFilter.DeltaEnabled;
  Pp->loop_filter.mode_ref_delta_update = Fh->LoopFilter.DeltaUpdate;
  Pp->loop_filter.delta_lf_multi = Fh->DeltaLfMulti;
  Pp->loop_filter.delta_lf_present = Fh->DeltaLfPresent;
  for (I = 0u; I < VPA_TOTAL_REFS_PER_FRAME; I++) {
    Pp->loop_filter.ref_deltas[I] = (CHAR)Fh->LoopFilter.RefDeltas[I];
  }
  Pp->loop_filter.mode_deltas[0] = (CHAR)Fh->LoopFilter.ModeDeltas[0];
  Pp->loop_filter.mode_deltas[1] = (CHAR)Fh->LoopFilter.ModeDeltas[1];
  Pp->loop_filter.delta_lf_res = (UCHAR)Fh->DeltaLfRes;
  for (I = 0u; I < 3u; I++) {
    Pp->loop_filter.frame_restoration_type[I] = (UCHAR)Fh->Lr.FrameRestorationType[I];
    Pp->loop_filter.log2_restoration_unit_size[I] =
        (Fh->Lr.UsesLr != 0u) ? (USHORT)VpaLog2Floor (Fh->Lr.LoopRestorationSize[I]) : 8u;
  }

  Pp->quantization.delta_q_present = Fh->DeltaQPresent;
  Pp->quantization.delta_q_res = Fh->DeltaQRes;
  Pp->quantization.base_qindex = (UCHAR)Fh->Quant.BaseQIdx;
  Pp->quantization.y_dc_delta_q = (CHAR)Fh->Quant.DeltaQYDc;
  Pp->quantization.u_dc_delta_q = (CHAR)Fh->Quant.DeltaQUDc;
  Pp->quantization.v_dc_delta_q = (CHAR)Fh->Quant.DeltaQVDc;
  Pp->quantization.u_ac_delta_q = (CHAR)Fh->Quant.DeltaQUAc;
  Pp->quantization.v_ac_delta_q = (CHAR)Fh->Quant.DeltaQVAc;
  if (Fh->Quant.UsingQmatrix != 0u) {
    Pp->quantization.qm_y = (UCHAR)Fh->Quant.QmY;
    Pp->quantization.qm_u = (UCHAR)Fh->Quant.QmU;
    Pp->quantization.qm_v = (UCHAR)Fh->Quant.QmV;
  } else {
    Pp->quantization.qm_y = 0xFFu;
    Pp->quantization.qm_u = 0xFFu;
    Pp->quantization.qm_v = 0xFFu;
  }

  Pp->cdef.damping = (UCHAR)(Fh->Cdef.Damping - 3u);
  Pp->cdef.bits = (UCHAR)Fh->Cdef.Bits;
  for (I = 0u; I < VPA_CDEF_STRENGTHS; I++) {
    Pp->cdef.y_strengths[I].primary = (UCHAR)(Fh->Cdef.YPriStrength[I] & 0x3Fu);
    Pp->cdef.y_strengths[I].secondary = (UCHAR)(Fh->Cdef.YSecStrength[I] & 0x3u);
    Pp->cdef.uv_strengths[I].primary = (UCHAR)(Fh->Cdef.UvPriStrength[I] & 0x3Fu);
    Pp->cdef.uv_strengths[I].secondary = (UCHAR)(Fh->Cdef.UvSecStrength[I] & 0x3u);
  }
  Pp->interp_filter = (UCHAR)Fh->InterpolationFilter;

  Pp->segmentation.enabled = Fh->Segmentation.Enabled;
  Pp->segmentation.update_map = Fh->Segmentation.UpdateMap;
  Pp->segmentation.update_data = Fh->Segmentation.UpdateData;
  Pp->segmentation.temporal_update = Fh->Segmentation.TemporalUpdate;
  for (I = 0u; I < VPA_MAX_SEGMENTS; I++) {
    for (J = 0u; J < VPA_SEG_LVL_MAX; J++) {
      if (Fh->Segmentation.FeatureEnabled[I][J] != 0u) {
        Pp->segmentation.feature_mask[I].mask |= (UCHAR)(1u << J);
      }
      Pp->segmentation.feature_data[I][J] = (SHORT)Fh->Segmentation.FeatureData[I][J];
    }
  }

  if (G->ApplyGrain != 0u) {
    Pp->film_grain.apply_grain = 1u;
    Pp->film_grain.scaling_shift_minus8 = G->GrainScalingMinus8;
    Pp->film_grain.chroma_scaling_from_luma = G->ChromaScalingFromLuma;
    Pp->film_grain.ar_coeff_lag = G->ArCoeffLag;
    Pp->film_grain.ar_coeff_shift_minus6 = G->ArCoeffShiftMinus6;
    Pp->film_grain.grain_scale_shift = G->GrainScaleShift;
    Pp->film_grain.overlap_flag = G->OverlapFlag;
    Pp->film_grain.clip_to_restricted_range = G->ClipToRestrictedRange;
    Pp->film_grain.matrix_coeff_is_identity =
        (Seq->MatrixCoefficients == VPA_MC_IDENTITY) ? 1u : 0u;
    Pp->film_grain.grain_seed = (USHORT)G->GrainSeed;
    Pp->film_grain.num_y_points = (UCHAR)G->NumYPoints;
    for (I = 0u; I < G->NumYPoints; I++) {
      Pp->film_grain.scaling_points_y[I][0] = (UCHAR)G->PointYValue[I];
      Pp->film_grain.scaling_points_y[I][1] = (UCHAR)G->PointYScaling[I];
    }
    Pp->film_grain.num_cb_points = (UCHAR)G->NumCbPoints;
    for (I = 0u; I < G->NumCbPoints; I++) {
      Pp->film_grain.scaling_points_cb[I][0] = (UCHAR)G->PointCbValue[I];
      Pp->film_grain.scaling_points_cb[I][1] = (UCHAR)G->PointCbScaling[I];
    }
    Pp->film_grain.num_cr_points = (UCHAR)G->NumCrPoints;
    for (I = 0u; I < G->NumCrPoints; I++) {
      Pp->film_grain.scaling_points_cr[I][0] = (UCHAR)G->PointCrValue[I];
      Pp->film_grain.scaling_points_cr[I][1] = (UCHAR)G->PointCrScaling[I];
    }
    if (G->NumYPoints != 0u) {
      for (I = 0u; I < VPA_MAX_AR_COEFFS_Y; I++) {
        Pp->film_grain.ar_coeffs_y[I] = (UCHAR)G->ArCoeffsYPlus128[I];
      }
    }
    if ((G->ChromaScalingFromLuma != 0u) || (G->NumCbPoints != 0u)) {
      for (I = 0u; I < VPA_MAX_AR_COEFFS_CHROMA; I++) {
        Pp->film_grain.ar_coeffs_cb[I] = (UCHAR)G->ArCoeffsCbPlus128[I];
      }
    }
    if ((G->ChromaScalingFromLuma != 0u) || (G->NumCrPoints != 0u)) {
      for (I = 0u; I < VPA_MAX_AR_COEFFS_CHROMA; I++) {
        Pp->film_grain.ar_coeffs_cr[I] = (UCHAR)G->ArCoeffsCrPlus128[I];
      }
    }
    Pp->film_grain.cb_mult = (UCHAR)G->CbMult;
    Pp->film_grain.cb_luma_mult = (UCHAR)G->CbLumaMult;
    Pp->film_grain.cr_mult = (UCHAR)G->CrMult;
    Pp->film_grain.cr_luma_mult = (UCHAR)G->CrLumaMult;
    Pp->film_grain.cb_offset = (SHORT)G->CbOffset;
    Pp->film_grain.cr_offset = (SHORT)G->CrOffset;
  }

  Pp->StatusReportFeedbackNumber = State->FrameNumber + 1u;
  return VPA_OK;
}

/* DXVA_Tile_AV1 的填写。GroupOffset 是这一段 tile 组载荷在提交缓冲里的偏移：DataOffset
   指向 tile 数据、不含长度字段；row 与 column 是 tile 在整帧里的位置；anchor_frame 写 255
   （DXVA 规定不属于 tile list OBU 的 tile 写 255；本探针与库不做大尺度 tile）。一帧有
   多个 tile 组 OBU 时，调用方按各 OBU 的载荷偏移依次调用，Count 累加。 */
static inline int
VpaFillTiles (const VPA_TILE_GROUP *Tg, size_t GroupOffset,
              DXVA_Tile_AV1 *Tiles, uint32_t Capacity, uint32_t *Count, VPA_ERR *Err)
{
  uint32_t I;

  for (I = 0u; I < Tg->TileCount; I++) {
    if (*Count >= Capacity) {
      return VpaErrSet (Err, VPA_ERR_CAPACITY, "tile", Tg->TileCount, 0u);
    }
    Tiles[*Count].DataOffset = (UINT)(GroupOffset + Tg->Tile[I].Offset);
    Tiles[*Count].DataSize = (UINT)Tg->Tile[I].Bytes;
    Tiles[*Count].row = (USHORT)Tg->Tile[I].Row;
    Tiles[*Count].column = (USHORT)Tg->Tile[I].Column;
    Tiles[*Count].Reserved16Bits = 0u;
    Tiles[*Count].anchor_frame = 255u;
    Tiles[*Count].Reserved8Bits = 0u;
    (*Count)++;
  }
  return VPA_OK;
}

typedef struct {
  DXVA_PicParams_AV1 Pic;
  DXVA_Tile_AV1      Tile[VPA_MAX_TILES];
  uint32_t           TileCount;
  uint32_t           Surface;  /* 本帧解进的表面；show_existing 时是所指表面的号 */
  uint32_t           Submit;   /* 0：show_existing，不提交；1：提交 */
  VPA_ERR            Err;
} VPA_DXVA;

/* ---- -av1exp：对照实验用的 DXVA 改写（只给诊断用，缺省不改） ------------------------------------------------- */

/* 规范 7.11.3.7 的 resolve divisor：Div_Lut 按 round(2^14 × 256 / (256 + f)) 生成，与表逐项相同。 */
static inline void
VpaGmResolveDivisor (int32_t D, uint32_t *Shift, int32_t *Factor)
{
  uint32_t A = (D < 0) ? (uint32_t)(-(int64_t)D) : (uint32_t)D;
  uint32_t N = 0u;
  uint32_t E;
  uint32_t F;
  uint32_t Den;
  int32_t  Lut;

  while ((A >> N) > 1u) {
    N++;
  }
  E = A - (1u << N);
  F = (N > 8u) ? ((E + (1u << (N - 9u))) >> (N - 8u)) : (E << (8u - N));
  Den = 256u + F;
  Lut = (int32_t)(((1u << 14) * 256u + Den / 2u) / Den);
  *Shift = N + 14u;
  *Factor = (D < 0) ? -Lut : Lut;
}

/* 规范 4.7 的 Round2Signed（64 位）。 */
static inline int64_t
VpaRound2Signed64 (int64_t X, uint32_t N)
{
  if (N == 0u) {
    return X;
  }
  if (X < 0) {
    return -(((-X) + ((int64_t)1 << (N - 1u))) >> N);
  }
  return (X + ((int64_t)1 << (N - 1u))) >> N;
}

/* 规范 7.11.3.6 的 setupShear 的 warpValid：P 是 gm_params 的六项（规范次序）。P[2] 不大于 0 时
   除法没有定义（全局运动的语法范围内不会出现），按无效返回 0。 */
static inline int
VpaGmShearValid (const int32_t P[6])
{
  uint32_t Shift;
  int32_t  Factor;
  int64_t  Alpha;
  int64_t  Beta;
  int64_t  Gamma;
  int64_t  Delta;
  int64_t  V;
  int64_t  W;

  if (P[2] <= 0) {
    return 0;
  }
  Alpha = VpaClip3 (-32768, 32767, P[2] - (1 << VPA_WARPEDMODEL_PREC_BITS));
  Beta = VpaClip3 (-32768, 32767, P[3]);
  VpaGmResolveDivisor (P[2], &Shift, &Factor);
  V = (int64_t)P[4] << VPA_WARPEDMODEL_PREC_BITS;
  Gamma = VpaRound2Signed64 (V * Factor, Shift);
  Gamma = (Gamma < -32768) ? -32768 : ((Gamma > 32767) ? 32767 : Gamma);
  W = (int64_t)P[3] * P[4];
  Delta = (int64_t)P[5] - VpaRound2Signed64 (W * Factor, Shift) - ((int64_t)1 << VPA_WARPEDMODEL_PREC_BITS);
  Delta = (Delta < -32768) ? -32768 : ((Delta > 32767) ? 32767 : Delta);
  Alpha = VpaRound2Signed64 (Alpha, 6u) * 64;
  Beta = VpaRound2Signed64 (Beta, 6u) * 64;
  Gamma = VpaRound2Signed64 (Gamma, 6u) * 64;
  Delta = VpaRound2Signed64 (Delta, 6u) * 64;
  if ((4 * (Alpha < 0 ? -Alpha : Alpha) + 7 * (Beta < 0 ? -Beta : Beta)) >= ((int64_t)1 << VPA_WARPEDMODEL_PREC_BITS)) {
    return 0;
  }
  if ((4 * (Gamma < 0 ? -Gamma : Gamma) + 4 * (Delta < 0 ? -Delta : Delta)) >= ((int64_t)1 << VPA_WARPEDMODEL_PREC_BITS)) {
    return 0;
  }
  return 1;
}

/* -av1exp 的各项（可以组合）。
   GM_MPP：照 MPP 解析器（av1d_parser.c 的 shear 校验一段）把 shear 无效、或参考与本帧的尺寸不同的参考的
     全局运动写恒等：wmtype 写 0，wmmat 写单位矩阵。尺寸按规范的 is_scaled 比（参考的 UpscaledWidth 对
     本帧缩小后的 FrameWidth；DXVA 的 frame_refs[].width 就是参考的 UpscaledWidth）；MPP 比的是两帧缩小后
     的宽高，DXVA 里没有参考缩小后的宽，两种比法只在超分的帧上不同。只改交给库的 DXVA，不改解析器保存的
     参数（MPP 连保存的也改了，后续帧按 primary_ref_frame 取的 PrevGmParams 因此与规范不同）。
   QM_LOSSLESS：整帧无损（CodedLossless，规范 5.9.2）时三个量化矩阵级别写 0xFF（不用矩阵），对应规范里
     无损段的 SegQMLevel 为 15。
   LF_PLANE0：亮度两级不全为 0、而某个色度平面的基准级（loop_filter_level[2] 或 [3]）为 0 时，把各段该平面的
     滤波级差值（ALT_LF_U 或 ALT_LF_V 的 feature_data）写 0。规范 7.14.1 此时整个平面不做环路滤波，段的差值
     不起作用；硬件若按"基准级 + 段差值"逐块算级，正的差值会让它滤这个平面，改写后逐块的级都是 0。只改
     数值、不改 feature_mask，LastActiveSegId 与 SegIdPreSkip（段号的解析）不变。 */
#define VPA_AV1EXP_GM_MPP      0x1u
#define VPA_AV1EXP_QM_LOSSLESS 0x2u
#define VPA_AV1EXP_LF_PLANE0   0x4u

/* 按 Mask 改写 Pp，返回改了的项数；Note 非空时写一句说明（改了哪个参考、哪几个字段）。 */
static inline uint32_t
VpaAv1Experiment (DXVA_PicParams_AV1 *Pp, uint32_t Mask, char *Note, size_t Cap)
{
  uint32_t Changed = 0u;
  size_t   Len = 0u;
  uint32_t I;
  uint32_t J;

  if (Note != NULL && Cap > 0u) {
    Note[0] = '\0';
  }
  if (((Mask & VPA_AV1EXP_GM_MPP) != 0u) && (Pp->format.frame_type != 0u) && (Pp->format.frame_type != 2u)) {
    uint32_t Denom = (Pp->coding.superres != 0u && Pp->superres_denom > 8u) ? Pp->superres_denom : 8u;
    uint32_t FrameWidth = ((uint32_t)Pp->width * 8u + Denom / 2u) / Denom;

    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      DXVA_PicEntry_AV1 *E = &Pp->frame_refs[I];
      uint32_t           Scaled;
      int                Valid = 1;

      if (E->Index >= VPA_NUM_REF_FRAMES || E->wmtype == VPA_GM_IDENTITY) {
        continue;
      }
      Scaled = (FrameWidth == 0u || Pp->height == 0u ||
                (((uint32_t)E->width << 14) + FrameWidth / 2u) / FrameWidth != (1u << 14) ||
                (((uint32_t)E->height << 14) + Pp->height / 2u) / Pp->height != (1u << 14)) ? 1u : 0u;
      if (E->wmtype >= VPA_GM_ROTZOOM) {
        int32_t P[6];

        for (J = 0u; J < 6u; J++) {
          P[J] = E->wmmat[J];
        }
        Valid = VpaGmShearValid (P);
      }
      if (Valid != 0 && Scaled == 0u) {
        continue;
      }
      if (Note != NULL && Len < Cap) {
        int N = snprintf (Note + Len, Cap - Len, "%sgm ref %u type %u%s%s -> identity", (Changed != 0u) ? "; " : "",
                          (unsigned)I, (unsigned)E->wmtype, (Valid == 0) ? " shear-invalid" : "",
                          (Scaled != 0u) ? " scaled" : "");
        Len = (N > 0) ? Len + (size_t)N : Len;
      }
      E->wmtype = VPA_GM_IDENTITY;
      for (J = 0u; J < 6u; J++) {
        E->wmmat[J] = ((J % 3u) == 2u) ? (1 << VPA_WARPEDMODEL_PREC_BITS) : 0;
      }
      Changed++;
    }
  }
  if (((Mask & VPA_AV1EXP_QM_LOSSLESS) != 0u) && (Pp->quantization.qm_y != 0xFFu || Pp->quantization.qm_u != 0xFFu ||
                                                  Pp->quantization.qm_v != 0xFFu)) {
    uint32_t Lossless = (Pp->quantization.y_dc_delta_q == 0 && Pp->quantization.u_dc_delta_q == 0 &&
                         Pp->quantization.u_ac_delta_q == 0 && Pp->quantization.v_dc_delta_q == 0 &&
                         Pp->quantization.v_ac_delta_q == 0) ? 1u : 0u;

    for (I = 0u; I < VPA_MAX_SEGMENTS && Lossless != 0u; I++) {
      int32_t Q = Pp->quantization.base_qindex;

      if (Pp->segmentation.enabled != 0u && (Pp->segmentation.feature_mask[I].mask & (1u << VPA_SEG_LVL_ALT_Q)) != 0u) {
        Q = VpaClip3 (0, 255, Q + Pp->segmentation.feature_data[I][VPA_SEG_LVL_ALT_Q]);
      }
      Lossless = (Q == 0) ? 1u : 0u;
    }
    if (Lossless != 0u) {
      if (Note != NULL && Len < Cap) {
        int N = snprintf (Note + Len, Cap - Len, "%sqm %u/%u/%u -> 255 (coded lossless)", (Changed != 0u) ? "; " : "",
                          (unsigned)Pp->quantization.qm_y, (unsigned)Pp->quantization.qm_u,
                          (unsigned)Pp->quantization.qm_v);
        Len = (N > 0) ? Len + (size_t)N : Len;
      }
      Pp->quantization.qm_y = 0xFFu;
      Pp->quantization.qm_u = 0xFFu;
      Pp->quantization.qm_v = 0xFFu;
      Changed++;
    }
  }
  if (((Mask & VPA_AV1EXP_LF_PLANE0) != 0u) && (Pp->segmentation.enabled != 0u) &&
      (Pp->loop_filter.filter_level[0] != 0u || Pp->loop_filter.filter_level[1] != 0u)) {
    static const char *const PlaneName[2] = { "u", "v" };
    uint32_t P;

    for (P = 0u; P < 2u; P++) {
      uint32_t Base = (P == 0u) ? Pp->loop_filter.filter_level_u : Pp->loop_filter.filter_level_v;
      uint32_t Feat = (P == 0u) ? VPA_SEG_LVL_ALT_LF_U : VPA_SEG_LVL_ALT_LF_V;

      if (Base != 0u) {
        continue;
      }
      for (I = 0u; I < VPA_MAX_SEGMENTS; I++) {
        if ((Pp->segmentation.feature_mask[I].mask & (1u << Feat)) == 0u || Pp->segmentation.feature_data[I][Feat] == 0) {
          continue;
        }
        if (Note != NULL && Len < Cap) {
          int N = snprintf (Note + Len, Cap - Len, "%slf %s base 0: segment %u delta %d -> 0", (Changed != 0u) ? "; " : "",
                            PlaneName[P], (unsigned)I, (int)Pp->segmentation.feature_data[I][Feat]);
          Len = (N > 0) ? Len + (size_t)N : Len;
        }
        Pp->segmentation.feature_data[I][Feat] = 0;
        Changed++;
      }
    }
  }
  return Changed;
}

/* 一帧的收尾：分配表面、填两种 DXVA 结构、按规范 7.20 写回参考状态。show_existing_frame
   不提交：返回所指槽的表面号，Submit 为 0，判据是那个表面的输出 MD5 与参照相同；所指的帧
   是关键帧时刷新全部槽。成功时 State 换成这一帧之后的值，失败时 State 不变。 */
static inline int
VpaFrameBuild (const VPA_SEQ_HEADER *Seq, const VPA_FRAME_HEADER *Fh,
               const VPA_TILE_GROUP *Tg, size_t GroupOffset,
               VPA_REF_STATE *State, VPA_DXVA *Out)
{
  uint32_t Surface;
  uint32_t MapIdx;
  int Rc;

  memset (Out, 0, sizeof (*Out));
  VpaErrClear (&Out->Err);
  if (Fh->ShowExistingFrame != 0u) {
    MapIdx = Fh->FrameToShowMapIdx;
    if ((MapIdx >= VPA_NUM_REF_FRAMES) || (State->RefValid[MapIdx] == 0u)) {
      return VpaErrSet (&Out->Err, VPA_ERR_CONFORM, "frame_to_show_map_idx",
                        MapIdx, 0u);
    }
    Out->Surface = State->SlotSurface[MapIdx];
    Out->Submit = 0u;
    if (State->RefFrameType[MapIdx] == VPA_FRAME_TYPE_KEY) {
      VpaRefStateRefreshAll (State, MapIdx);
    }
    return VPA_OK;
  }
  Rc = VpaAllocSurface (State, &Surface, &Out->Err);
  if (Rc != VPA_OK) {
    return Rc;
  }
  Rc = VpaFillPicParams (Seq, Fh, State, Surface, &Out->Pic, &Out->Err);
  if (Rc != VPA_OK) {
    return Rc;
  }
  if (Tg != NULL) {
    Rc = VpaFillTiles (Tg, GroupOffset, Out->Tile, VPA_MAX_TILES,
                       &Out->TileCount, &Out->Err);
    if (Rc != VPA_OK) {
      return Rc;
    }
  }
  Out->Surface = Surface;
  Out->Submit = 1u;
  VpaRefStateUpdate (Seq, Fh, Surface, State);
  State->FrameNumber++;
  return VPA_OK;
}

/* show_existing_frame 的尾部（规范 5.9.2）：temporal_point_info 与 display_frame_id。
   前半停在 frame_to_show_map_idx，这里从 HeaderBits 接着读。display_frame_id 必须等于
   所指槽保存的 RefFrameId（规范 6.8.2 的符合性要求）。 */
static inline int
VpaShowExistingParse (const uint8_t *Payload, size_t Bytes,
                      const VPA_SEQ_HEADER *Seq, const VPA_REF_STATE *Refs,
                      VPA_FRAME_HEADER *Fh)
{
  VPA_BITS R;
  uint32_t IdLen = 0u;

  if (Fh->ShowExistingFrame == 0u) {
    return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "show_existing_frame", 0u,
                      Fh->HeaderBits);
  }
  if (Fh->FrameToShowMapIdx >= VPA_NUM_REF_FRAMES) {
    return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "frame_to_show_map_idx",
                      Fh->FrameToShowMapIdx, Fh->HeaderBits);
  }
  if (Fh->HeaderBits > (Bytes * 8u)) {
    return VpaErrSet (&Fh->Err, VPA_ERR_TRUNC, "frame_header", 0u, Fh->HeaderBits);
  }
  VpaBitsInit (&R, Payload, Bytes);
  R.BitPos = Fh->HeaderBits;
  if ((Seq->DecoderModelInfoPresent != 0u) && (Seq->EqualPictureInterval == 0u)) {
    R.Field = "frame_presentation_time";
    Fh->FramePresentationTime = VpaBitsRead (&R, Seq->FramePresentationTimeLengthMinus1 + 1u);
    if (R.Err != VPA_OK) {
      return VpaFrameErr (Fh, &R);
    }
  }
  if (Seq->FrameIdNumbersPresent != 0u) {
    IdLen = Seq->AdditionalFrameIdLength + Seq->DeltaFrameIdLength;
    R.Field = "display_frame_id";
    Fh->DisplayFrameId = VpaBitsRead (&R, IdLen);
    if (R.Err != VPA_OK) {
      return VpaFrameErr (Fh, &R);
    }
    if (Fh->DisplayFrameId != Refs->RefFrameId[Fh->FrameToShowMapIdx]) {
      return VpaErrSet (&Fh->Err, VPA_ERR_CONFORM, "display_frame_id",
                        Fh->DisplayFrameId, R.BitPos);
    }
  }
  Fh->HeaderEndBits = R.BitPos;
  return VPA_OK;
}

/* ---- OBU 的 MD5 组帧 ------------------------------------------------------------------------------------------ */

typedef struct {
  size_t   Offset;    /* 本时间单元的首字节在输入缓冲里的偏移 */
  size_t   Bytes;     /* 本时间单元占的字节数 */
  uint32_t ObuCount;  /* 计入摘要的有效 OBU 个数 */
  uint8_t  Digest[VPA_MD5_DIGEST_BYTES];
  char     Hex[VPA_MD5_HEX_BYTES];
} VPA_OBU_FRAME_INFO;

/* 以时间分隔符为界收时间单元。每个单元把其中有效 OBU 的载荷首尾相接算 MD5；
   缓冲不以时间分隔符开头时，开头的 OBU 归入第一个单元。帧数写入 Count。
   这里只回原因码：要字段名与位置时按同一入口逐个调 VpaObuNext，它把原因写进
   VPA_OBU 的 Err。 */
static inline int
VpaObuSplitFrames (const uint8_t *Data, size_t Bytes,
                   VPA_OBU_FRAME_INFO *Frames, uint32_t Capacity, uint32_t *Count)
{
  VPA_MD5 Md5;
  size_t Pos = 0u;
  size_t FrameStart = 0u;
  uint32_t FrameObus = 0u;
  uint32_t N = 0u;
  int Open = 0;

  /* 先置初值：Open 为真之前的任何路径都不会用到 Md5，这里也避免编译器判它可能未初始化。 */
  VpaMd5Init (&Md5);
  *Count = 0u;
  while (Pos < Bytes) {
    VPA_OBU Obu;
    size_t Next;
    int Rc = VpaObuNext (Data, Bytes, Pos, &Obu, &Next);

    if (Rc != VPA_OK) {
      return Rc;
    }
    if ((Obu.Type == VPA_OBU_TEMPORAL_DELIMITER) || !Open) {
      if (Open) {
        if (N >= Capacity) {
          return VPA_ERR_CAPACITY;
        }
        Frames[N].Offset = FrameStart;
        Frames[N].Bytes = Pos - FrameStart;
        Frames[N].ObuCount = FrameObus;
        VpaMd5Final (&Md5, Frames[N].Digest);
        VpaMd5Hex (Frames[N].Digest, Frames[N].Hex);
        N++;
      }
      Open = 1;
      FrameStart = Pos;
      FrameObus = 0u;
      VpaMd5Init (&Md5);
    }
    if (!Obu.Skip && (Obu.Size != 0u)) {
      VpaMd5Update (&Md5, Obu.Payload, (size_t)Obu.Size);
      FrameObus++;
    }
    Pos = Next;
  }
  if (Open) {
    if (N >= Capacity) {
      return VPA_ERR_CAPACITY;
    }
    Frames[N].Offset = FrameStart;
    Frames[N].Bytes = Bytes - FrameStart;
    Frames[N].ObuCount = FrameObus;
    VpaMd5Final (&Md5, Frames[N].Digest);
    VpaMd5Hex (Frames[N].Digest, Frames[N].Hex);
    N++;
  }
  *Count = N;
  return VPA_OK;
}

/* ---- .md5 参照文本 -------------------------------------------------------------------------------------------- */

typedef struct {
  uint8_t Digest[VPA_MD5_DIGEST_BYTES];
  char    Hex[VPA_MD5_HEX_BYTES];
} VPA_MD5_ENTRY;

static inline int
VpaHexValue (char C)
{
  if ((C >= '0') && (C <= '9')) {
    return C - '0';
  }
  if ((C >= 'a') && (C <= 'f')) {
    return C - 'a' + 10;
  }
  if ((C >= 'A') && (C <= 'F')) {
    return C - 'A' + 10;
  }
  return -1;
}

/* 逐行取开头 32 位十六进制。摘要之后可以没有内容（每行一个摘要的
   .ivf.json.md5），也可以是空格、可选的星号与文件名（md5sum 的两种行形）。
   空行跳过；摘要不足 32 位、含非十六进制字符、或紧跟别的十六进制字符时报错。
   条数超过 Capacity 时报 VPA_ERR_CAPACITY。 */
static inline int
VpaMd5TextParse (const char *Text, size_t Bytes,
                 VPA_MD5_ENTRY *Entries, uint32_t Capacity, uint32_t *Count)
{
  size_t Pos = 0u;
  uint32_t N = 0u;

  *Count = 0u;
  while (Pos < Bytes) {
    size_t End = Pos;
    size_t Line;
    size_t Len;
    size_t I;
    int Hi;
    int Lo;

    while ((End < Bytes) && (Text[End] != '\n')) {
      End++;
    }
    Line = Pos;
    Len = End - Line;
    Pos = (End < Bytes) ? (End + 1u) : End;
    while ((Len != 0u) && ((Text[Line] == '\r') || (Text[Line] == ' ') ||
                           (Text[Line] == '\t'))) {
      Line++;
      Len--;
    }
    while ((Len != 0u) && ((Text[Line + Len - 1u] == '\r') ||
                           (Text[Line + Len - 1u] == ' ') ||
                           (Text[Line + Len - 1u] == '\t'))) {
      Len--;
    }
    if (Len == 0u) {
      continue;
    }
    if (Len < 32u) {
      return VPA_ERR_MD5_TEXT;
    }
    if (N >= Capacity) {
      return VPA_ERR_CAPACITY;
    }
    for (I = 0u; I < VPA_MD5_DIGEST_BYTES; I++) {
      Hi = VpaHexValue (Text[Line + 2u * I]);
      Lo = VpaHexValue (Text[Line + 2u * I + 1u]);
      if ((Hi < 0) || (Lo < 0)) {
        return VPA_ERR_MD5_TEXT;
      }
      Entries[N].Digest[I] = (uint8_t)((Hi << 4) | Lo);
    }
    VpaMd5Hex (Entries[N].Digest, Entries[N].Hex);
    /* 第 33 个字符只能是行尾、空白或 md5sum 的星号；否则这一行不是摘要行。 */
    if (Len > 32u) {
      char Sep = Text[Line + 32u];

      if ((Sep != ' ') && (Sep != '\t') && (Sep != '*')) {
        return VPA_ERR_MD5_TEXT;
      }
    }
    N++;
  }
  *Count = N;
  return VPA_OK;
}

/* ---- -av1fault 两项的判定 ---------------------------------------------------------------------------------------- */

/* 两项的序号：没有映射的输出地址、硬件超时阈值写 1。 */
#define VPA_FAULT_CASE_BADADDR   0u
#define VPA_FAULT_CASE_HWTIMEOUT 1u

/* swreg1 的 bit13：AV1 单元的总线错误位。 */
#define VPA_AV1_SW1_BUS_ERROR    0x00002000u

/* 提交侧检查的拒绝行（原因码 12，RKG_VID_REJ_IOVA_MAP）：写表里的地址寄存器指到本进程页表里没有映射的地址时，
   驱动在提交入口就拒绝，这一笔不执行、按失败上报，行原文形如
     "W vdec: submit 3 refused: pid 0000000000000EBC ctx … entry 7 reg 0x1B0 iova 0x300000 has no mapping in the
      process's vdec page table (…)"
   地址没有映射时，"提交被拒绝"与"单元读到没有映射的页"是同一件事的两种受理方式：当前驱动拒绝提交，更早的驱动
   让作业在单元上出页错误。Addr 是要指的那个地址（写表里的 32 位值），PidText 为 NULL 时不核 pid。返回 1 = 这一行
   是这一笔的拒绝行。十六进制大小写两种写法都认（内核用 %x）。 */
static inline int
VpaRefusedLine (const char *Line, uint32_t Addr, const char *PidText)
{
  char Needle[40];

  if (Line == NULL) {
    return 0;
  }
  if ((strstr (Line, "refused: ") == NULL) || (strstr (Line, "has no mapping in the process's") == NULL)) {
    return 0;
  }
  if ((PidText != NULL) && (PidText[0] != '\0') && (strstr (Line, PidText) == NULL)) {
    return 0;
  }
  snprintf (Needle, sizeof (Needle), "iova 0x%x", Addr);
  if (strstr (Line, Needle) != NULL) {
    return 1;
  }
  snprintf (Needle, sizeof (Needle), "iova 0x%X", Addr);
  return (strstr (Line, Needle) != NULL) ? 1 : 0;
}

/* 一帧故障的判定名。驱动日志有 "job <N> done (<判定>)" 一行时取它（JobVerdict 非空）；没有这一行时按 0xE08 的
   AV1 计数前后差推：超时计数变了为 "timeout"，失败计数变了为 "fail"，都没变为 "skipped"——这一帧没有在单元上
   执行（例如提交落在引擎 1 复位期间，驱动按"只报完成"受理，栅栏照样到点），不是故障的结果。 */
static inline const char *
VpaFaultVerdict (const char *JobVerdict, uint32_t FailBefore, uint32_t FailAfter, uint32_t TimeoutBefore,
                 uint32_t TimeoutAfter)
{
  if ((JobVerdict != NULL) && (JobVerdict[0] != '\0')) {
    return JobVerdict;
  }
  if (TimeoutAfter != TimeoutBefore) {
    return "timeout";
  }
  if (FailAfter != FailBefore) {
    return "fail";
  }
  return "skipped";
}

/* 一项是否符合期望。返回 1 = 符合。
   - badaddr：驱动写了 "AV1 page fault" 一行（PageFaultLine 非 0，VSI 报了故障），或者这一帧判 "page fault"，
     或者判 "fail" 且 swreg1（Sw1，0xE08 的 AV1 最近读数）的 bit13 置起。后一种是开发板实测的形态：翻译不到的
     地址经 VSI 的 AHB 异常应答回到解码器，swreg1 = 0x00002109，VSI 的 0x384 为 0，驱动按总线错误判失败并复位。
     判 "refused" 也通过：驱动在提交入口就拒绝没有映射的地址（原因码 12，见 VpaRefusedLine），单元没有读到那一页，
     这一笔按失败上报；它与页错误、总线错误都是"没有映射的地址不被受理"的形态。
   - hwtimeout：判 "timeout" 或 "fail"（阈值 1 时单元可能先报别的错误位）。"skipped" 与其它判定不符合。 */
static inline int
VpaFaultExpectOk (uint32_t Case, const char *Verdict, uint32_t Sw1, int PageFaultLine)
{
  if (Verdict == NULL) {
    return 0;
  }
  if (Case == VPA_FAULT_CASE_BADADDR) {
    if ((PageFaultLine != 0) || (strcmp (Verdict, "page fault") == 0)) {
      return 1;
    }
    /* 提交入口拒绝没有映射的地址（原因码 12）：单元根本没读到那一页，这一笔按失败上报。它和页错误同样成立——
       两种都是"没有映射的地址不被受理"，只是受理点从单元挪到了提交入口（VpaRefusedLine 认这一行）。 */
    if (strcmp (Verdict, "refused") == 0) {
      return 1;
    }
    return ((strcmp (Verdict, "fail") == 0) && ((Sw1 & VPA_AV1_SW1_BUS_ERROR) != 0u)) ? 1 : 0;
  }
  if (Case == VPA_FAULT_CASE_HWTIMEOUT) {
    return ((strcmp (Verdict, "timeout") == 0) || (strcmp (Verdict, "fail") == 0)) ? 1 : 0;
  }
  return 0;
}

#endif /* VDECPROBE_AV1_H */

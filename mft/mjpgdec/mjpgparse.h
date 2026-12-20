/*
 * mjpgparse.h：JPEG 头解析。从 SOI 起按段长逐段走一遍码流，填 DXVA 的三个 MJPEG 结构
 * （SDK um/dxva.h 的 DXVA_PicParams_MJPEG、DXVA_QMatrix_MJPEG、DXVA_HuffmanTable_MJPEG），
 * 交出采样与解码 profile，并在硬件不支持的图上给出拒绝原因。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 纯逻辑：只依赖 C 标准头、<windows.h> 与 <dxva.h>；不分配内存、不写日志、不访问设备。
 * 拒绝的字段名与取值由调用方（解码引擎与异步处理）写进日志，写法见模块文档的
 * "JPEG 头解析与丢帧原因"一节 [VID-ENC-MJMFT]。
 *
 * 走读规则与 mesa\tests\vdecprobe\vdecprobe_jpeg.h 的 VpjParse 相同：
 * - DQT 按表号 Tq 原样（Z 字形次序）写进 quantvals[Tq]：8 位表按字节、16 位表按大端两字节。
 * - DHT 按类别 Tc 与表号 Th 写 bits_dc/table_dc[Th] 或 bits_ac/table_ac[Th]。码流里没有 DHT 时
 *   不交霍夫曼表（HaveHuff 为 0），加速器按 T.81 附录 K 的缺省表解。
 * - SOF 取尺寸、精度、分量号、采样因子与量化表号；DRI 取 restartInterval。
 * - scanOffset[k] 是第 k 个 SOS 标记（FF DA）在码流里的偏移；scanSize[k] 到这一扫描的熵编码段
 *   之后的下一个标记为止。最多记 4 个扫描，再多的扫描只计数（Scans）。
 *
 * 与 VpjParse 只有两处不同：
 * 1. 交给解码器的字节数截到第一个 EOI（FF D9 两字节含在内）：摄像头的样本常在 EOI 之后补零或
 *    再跟一张图，交给解码器的码流不带这些字节，最后一个扫描的大小也按这一段算。没有 EOI 时
 *    Bytes 等于输入长度（D3D11 一侧在码流块的余量里补 EOI，见 docs/video/d3d11-video/jpeg/
 *    design.md 的"落点容量"一节）。EOI 之后紧接着又是 SOI 时 SecondImage 置 1，只解第一张。
 * 2. 在交给解码器之前拒绝硬件不收的图，按下面的判定次序给原因；VpjParse 把这些留给寄存器库判。
 *    其余字段与 VpjParse 逐字段相同。statusReportFeedbackNumber 由解码引擎按帧填写，这里填 0。
 *
 * 判定次序（第一处不符即拒绝）：
 *   1 soi          开头不是 FF D8；取值是前两字节（大端，缺的字节按 0 计）
 *   2 segment      段长小于 2 或超出缓冲；标记缺长度字节；等标记的位置不是 FF；DQT/DHT 的表数据
 *                  放不下；DHT 的类别不是 0 或 1；取值是标记的第二字节（不是标记时取该处的字节）
 *   3 sof          SOF 不是 0xC0、0xC1，或没有 SOF（算术编码与渐进图的其余字段没有意义）；
 *                  取值是 SOF 标记的第二字节，没有 SOF 为 0
 *   4 bitDepth     精度不是 8；取值是精度
 *   5 components   分量数不是 1 或 3；取值是分量数
 *   6 sampling     三分量时 Cb、Cr 不是 1x1，或 Y 不是 2x2、2x1、1x1；取值是 (H<<4)|V，
 *                  先取 Cb、再取 Cr，最后取 Y
 *   7 size         宽或高不在 16～4096（本驱动 D3D11 一侧的受理范围）；取值是越界的那一个
 *   8 table        DQT 的 Tq 大于 3，或 DHT 的 Th 大于 3；取值是表号
 *   9 sos          没有 SOS；取值为 0
 *  10 scans        扫描数大于 1（渐进与多扫描图不让硬件解）；取值是扫描数
 *
 * 尺寸在采样之后判、SOF 类型最先判：日志先写更根本的原因。
 */
#ifndef MJPGPARSE_H
#define MJPGPARSE_H

#include <stdint.h>
#include <string.h>
#include <windows.h>
#include <dxva.h>

/* 采样。MjpProfile 按它选解码 profile；灰度按 4:2:0 解，色度由 D3D11 一侧填 0x80
 * （docs/video/d3d11-video/jpeg/design.md 的"公共层的块与结束帧"第 7 条）。 */
#define MJP_SAMP_420  0u
#define MJP_SAMP_422  1u
#define MJP_SAMP_444  2u
#define MJP_SAMP_GRAY 3u

/* 一张图的解析结果。 */
typedef struct MJP_FRAME {
    DXVA_PicParams_MJPEG    Pp;         /* 图像参数：调用方填 statusReportFeedbackNumber */
    DXVA_QMatrix_MJPEG      Qm;         /* 量化矩阵：码流里没有 DQT 时全 0，不交这一份 */
    DXVA_HuffmanTable_MJPEG Huff;       /* 霍夫曼表：码流里没有 DHT 时全 0，不交这一份 */
    int                     HaveQm;     /* 码流里有 DQT */
    int                     HaveHuff;   /* 码流里有 DHT */
    uint32_t                Width;      /* SOF 的宽，像素 */
    uint32_t                Height;     /* SOF 的高，像素 */
    uint32_t                Components; /* SOF 的分量数 */
    uint32_t                Sampling;   /* MJP_SAMP_* */
    uint32_t                Bytes;      /* 要交给解码器的字节数：截到第一个 EOI 之后 */
    int                     SecondImage;/* EOI 之后紧接着又是 SOI：样本里还有第二张图 */
} MJP_FRAME;

/* 拒绝原因：Field 是字段名（字符串常量，见本文件头的判定次序），Value 是取值。 */
typedef struct MJP_REJECT {
    const char *Field;
    uint32_t    Value;
} MJP_REJECT;

/* 三个解码 profile，值按 SDK um/d3d11.h 的 D3D11_DECODER_PROFILE_MJPEG_VLD_420、_422、_444
 * 本地固化 [SDK: um/d3d11.h]：解析与解码引擎都不必链 d3d11 的 GUID 数据。
 * _4444 不用：硬件没有四分量输出。 */
static const GUID MjpProfile420 = {
    0x725cb506u, 0x0c29u, 0x43c4u, {0x94u, 0x40u, 0x8eu, 0x93u, 0x97u, 0x90u, 0x3au, 0x04u}
};
static const GUID MjpProfile422 = {
    0x5b77b9cdu, 0x1a35u, 0x4c30u, {0x9fu, 0xd8u, 0xefu, 0x4bu, 0x60u, 0xc0u, 0x35u, 0xddu}
};
static const GUID MjpProfile444 = {
    0xd95161f9u, 0x0d44u, 0x47e6u, {0xbcu, 0xf5u, 0x1bu, 0xfbu, 0xfbu, 0x26u, 0x8fu, 0x97u}
};

/* 采样（MJP_SAMP_*）到解码 profile。灰度取 4:2:0。只有通过 MjpParse 的图才有采样，
 * 因此不会取到这四个以外的值；为免调用方空指针，其余取值也回 4:2:0。 */
static inline const GUID *
MjpProfile(uint32_t sampling)
{
    switch (sampling) {
    case MJP_SAMP_422:
        return &MjpProfile422;
    case MJP_SAMP_444:
        return &MjpProfile444;
    case MJP_SAMP_420:
    case MJP_SAMP_GRAY:
    default:
        return &MjpProfile420;
    }
}

/* 读第 off 个字节。逐字节的比较与算术都取这个函数的返回值：uint8_t 直接参与运算会被提升成
 * 有符号的 int，/W4 /WX 下与 unsigned 常量比较要报 C4018。 */
static inline uint32_t
MjpByte(const uint8_t *buf, uint32_t off)
{
    return (uint32_t)buf[off];
}

/* 登记一条拒绝原因：返回 0（解析不成立），便于 return MjpReject(...)。why 可以为 NULL。 */
static inline int
MjpReject(MJP_REJECT *why, const char *field, uint32_t value)
{
    if (why) {
        why->Field = field;
        why->Value = value;
    }
    return 0;
}

/* 熵编码段从 pos 起延伸到下一个不是填充（FF 00）也不是 RSTn 的标记；回该标记的偏移，
 * 找不到回 len。 */
static inline uint32_t
MjpEntropyEnd(const uint8_t *buf, uint32_t len, uint32_t pos)
{
    while (pos < len) {
        uint32_t marker;

        if (buf[pos++] != 0xffu) continue;
        while (pos < len && buf[pos] == 0xffu) pos++;
        if (pos == len) break;
        marker = buf[pos++];
        if (marker != 0u && (marker < 0xd0u || marker > 0xd7u)) return pos - 2u;
    }
    return len;
}

/* 解析一张 JPEG。buf 与 f 必须非空，len 是样本的字节数。
 * 返回 1 = 这张图可以交给解码器，f 已填好；0 = 拒绝，why 写了字段名与取值。 */
static inline int
MjpParse(const uint8_t *buf, uint32_t len, MJP_FRAME *f, MJP_REJECT *why)
{
    uint32_t pos = 2u;
    uint32_t end = len;              /* 交给解码器的末尾：第一个 EOI 之后；没有 EOI 时为 len */
    uint32_t sofMarker = 0u;
    uint32_t scans = 0u;
    uint32_t tableReject = 0u;       /* 表号越界留到判定次序的第 8 步 */
    int haveTableReject = 0;
    uint8_t h[4], v[4];
    uint32_t i;

    memset(f, 0, sizeof(*f));
    memset(h, 0, sizeof(h));
    memset(v, 0, sizeof(v));
    if (why) {
        why->Field = "soi";
        why->Value = 0;
    }
    /* 第 1 步：开头两字节。长度不足两字节时缺的字节按 0 计。 */
    {
        uint32_t b0 = (len >= 1u) ? MjpByte(buf, 0u) : 0u;
        uint32_t b1 = (len >= 2u) ? MjpByte(buf, 1u) : 0u;

        if (len < 2u || b0 != 0xFFu || b1 != 0xD8u) {
            return MjpReject(why, "soi", (b0 << 8) | b1);
        }
    }
    while (len - pos >= 2u) {
        uint32_t m, segLen, body;

        if (MjpByte(buf, pos) != 0xFFu) {
            return MjpReject(why, "segment", MjpByte(buf, pos));
        }
        while (len - pos > 2u && MjpByte(buf, pos + 1u) == 0xFFu) {
            pos++;                   /* 标记前的填充 FF */
        }
        m = MjpByte(buf, pos + 1u);
        if (m == 0xD9u) {            /* EOI：交给解码器的码流到这里为止 */
            end = pos + 2u;
            f->SecondImage = (len - pos >= 4u && MjpByte(buf, pos + 2u) == 0xFFu &&
                              MjpByte(buf, pos + 3u) == 0xD8u) ? 1 : 0;
            break;
        }
        if (m == 0xD8u || m == 0x01u || (m >= 0xD0u && m <= 0xD7u)) {
            pos += 2u;
            continue;
        }
        if (len - pos < 4u) {
            return MjpReject(why, "segment", m);
        }
        segLen = (MjpByte(buf, pos + 2u) << 8) | MjpByte(buf, pos + 3u);
        if (segLen < 2u || segLen > len - pos - 2u) {
            return MjpReject(why, "segment", m);
        }
        body = pos + 4u;
        segLen -= 2u;                /* 段体长度，不含两个字节的段长字段 */

        if (m == 0xDBu) {            /* DQT */
            uint32_t q = 0u;

            while (q < segLen) {
                uint32_t pq = MjpByte(buf, body + q) >> 4, tq = MjpByte(buf, body + q) & 15u;
                uint32_t n = pq ? 128u : 64u;

                if (tq > 3u) {
                    if (!haveTableReject) {
                        haveTableReject = 1;
                        tableReject = tq;
                    }
                    break;           /* 段里其余的表不读，等第 8 步再拒 */
                }
                if (q + 1u + n > segLen) {
                    return MjpReject(why, "segment", m);
                }
                for (i = 0u; i < 64u; i++) {
                    f->Qm.quantvals[tq][i] =
                        (UINT16)(pq ? ((MjpByte(buf, body + q + 1u + 2u * i) << 8) |
                                       MjpByte(buf, body + q + 2u + 2u * i))
                                    : MjpByte(buf, body + q + 1u + i));
                }
                f->HaveQm = 1;
                q += 1u + n;
            }
        } else if (m == 0xC4u) {     /* DHT */
            uint32_t q = 0u;

            while (q < segLen) {
                uint32_t tc = MjpByte(buf, body + q) >> 4, th = MjpByte(buf, body + q) & 15u;
                uint32_t n = 0u;

                if (tc > 1u) {
                    return MjpReject(why, "segment", m);
                }
                if (th > 3u) {
                    if (!haveTableReject) {
                        haveTableReject = 1;
                        tableReject = th;
                    }
                    break;
                }
                if (q + 17u > segLen) {
                    return MjpReject(why, "segment", m);
                }
                for (i = 0u; i < 16u; i++) {
                    n += MjpByte(buf, body + q + 1u + i);
                }
                if (n > 256u || q + 17u + n > segLen) {
                    return MjpReject(why, "segment", m);
                }
                if (tc == 0u) {
                    memcpy(f->Huff.bits_dc[th], buf + body + q + 1u, 16u);
                    memset(f->Huff.table_dc[th], 0, 256u);
                    memcpy(f->Huff.table_dc[th], buf + body + q + 17u, n);
                } else {
                    memcpy(f->Huff.bits_ac[th], buf + body + q + 1u, 16u);
                    memset(f->Huff.table_ac[th], 0, 256u);
                    memcpy(f->Huff.table_ac[th], buf + body + q + 17u, n);
                }
                f->HaveHuff = 1;
                q += 17u + n;
            }
        } else if (m >= 0xC0u && m <= 0xCFu && m != 0xC4u && m != 0xC8u && m != 0xCCu) {  /* SOFn */
            uint32_t nf;

            if (segLen < 6u) {
                return MjpReject(why, "segment", m);
            }
            sofMarker = m;
            nf = MjpByte(buf, body + 5u);
            f->Pp.bitDepth = (UCHAR)MjpByte(buf, body);
            f->Height = (MjpByte(buf, body + 1u) << 8) | MjpByte(buf, body + 2u);
            f->Width = (MjpByte(buf, body + 3u) << 8) | MjpByte(buf, body + 4u);
            f->Components = nf;
            f->Pp.width = f->Width;
            f->Pp.height = f->Height;
            f->Pp.numComponents = (UCHAR)nf;
            /* 分量数不在 1～4 时读不了分量表：留给第 5 步拒。 */
            if (nf >= 1u && nf <= 4u) {
                if (segLen != 6u + 3u * nf) {
                    return MjpReject(why, "segment", m);
                }
                for (i = 0u; i < nf; i++) {
                    f->Pp.componentIdentifier[i] = (UCHAR)MjpByte(buf, body + 6u + 3u * i);
                    h[i] = (uint8_t)(MjpByte(buf, body + 7u + 3u * i) >> 4);
                    v[i] = (uint8_t)(MjpByte(buf, body + 7u + 3u * i) & 15u);
                    f->Pp.quantizationTableSelector[i] = (UCHAR)MjpByte(buf, body + 8u + 3u * i);
                }
            }
        } else if (m == 0xDDu) {     /* DRI */
            if (segLen < 2u) {
                return MjpReject(why, "segment", m);
            }
            f->Pp.restartInterval = (USHORT)((MjpByte(buf, body) << 8) | MjpByte(buf, body + 1u));
        } else if (m == 0xDAu) {     /* SOS 与其后的熵编码段 */
            uint32_t scanEnd = MjpEntropyEnd(buf, len, body + segLen);

            if (scans < 4u) {
                f->Pp.scanOffset[scans] = pos;
                f->Pp.scanSize[scans] = scanEnd - pos;
            }
            scans++;
            pos = scanEnd;
            continue;
        }
        pos += 4u + segLen;          /* 两个字节的标记加两个字节的段长加段体 */
    }

    /* 第 3～10 步：按判定次序取第一处不符。 */
    if (sofMarker != 0xC0u && sofMarker != 0xC1u) {
        return MjpReject(why, "sof", sofMarker);
    }
    if ((uint32_t)f->Pp.bitDepth != 8u) {
        return MjpReject(why, "bitDepth", (uint32_t)f->Pp.bitDepth);
    }
    if (f->Components != 1u && f->Components != 3u) {
        return MjpReject(why, "components", f->Components);
    }
    for (i = 0u; i < f->Components; i++) {
        uint32_t j;

        for (j = 0u; j < i; j++) {
            if (f->Pp.componentIdentifier[j] == f->Pp.componentIdentifier[i])
                return MjpReject(why, "componentId", f->Pp.componentIdentifier[i]);
        }
        if (h[i] == 0u || v[i] == 0u || h[i] > 4u || v[i] > 4u)
            return MjpReject(why, "sampling", ((uint32_t)h[i] << 4) | v[i]);
        if (!haveTableReject && f->Pp.quantizationTableSelector[i] > 3u) {
            haveTableReject = 1;
            tableReject = f->Pp.quantizationTableSelector[i];
        }
    }
    if (f->Components == 3u) {
        if (h[1] != 1u || v[1] != 1u) {
            return MjpReject(why, "sampling", ((uint32_t)h[1] << 4) | (uint32_t)v[1]);
        }
        if (h[2] != 1u || v[2] != 1u) {
            return MjpReject(why, "sampling", ((uint32_t)h[2] << 4) | (uint32_t)v[2]);
        }
        if (!((h[0] == 2u && v[0] == 2u) || (h[0] == 2u && v[0] == 1u) || (h[0] == 1u && v[0] == 1u))) {
            return MjpReject(why, "sampling", ((uint32_t)h[0] << 4) | (uint32_t)v[0]);
        }
    }
    if (f->Width < 16u || f->Width > 4096u) {
        return MjpReject(why, "size", f->Width);
    }
    if (f->Height < 16u || f->Height > 4096u) {
        return MjpReject(why, "size", f->Height);
    }
    if (haveTableReject) {
        return MjpReject(why, "table", tableReject);
    }
    if (scans == 0u) {
        return MjpReject(why, "sos", 0u);
    }
    if (scans > 1u) {
        return MjpReject(why, "scans", scans);
    }

    /* 单扫描顺序 DCT 必须列出帧内所有分量，表号上限按 SOF0 或 SOF1 判定。 */
    {
        uint32_t offset = f->Pp.scanOffset[0];
        uint32_t length = (MjpByte(buf, offset + 2u) << 8) | MjpByte(buf, offset + 3u);
        const uint8_t *scan = buf + offset + 4u;
        uint32_t seen = 0u;
        uint32_t maxTable = sofMarker == 0xc0u ? 1u : 3u;

        if (length != 6u + 2u * f->Components) return MjpReject(why, "sosLength", length);
        if (scan[0] != f->Components) return MjpReject(why, "sosComponents", scan[0]);
        for (i = 0u; i < f->Components; i++) {
            uint32_t j, id = scan[1u + 2u * i], tables = scan[2u + 2u * i];

            for (j = 0u; j < f->Components && f->Pp.componentIdentifier[j] != id; j++) {}
            if (j == f->Components || (seen & (1u << j))) return MjpReject(why, "sosId", id);
            seen |= 1u << j;
            if ((tables >> 4) > maxTable || (tables & 15u) > maxTable)
                return MjpReject(why, "sosTables", tables);
        }
        scan += 1u + 2u * f->Components;
        if (scan[0] != 0u || scan[1] != 63u || scan[2] != 0u)
            return MjpReject(why, "sosSpectral", ((uint32_t)scan[0] << 16) | ((uint32_t)scan[1] << 8) | scan[2]);
    }

    if (f->Components == 1u) {
        f->Sampling = MJP_SAMP_GRAY;
    } else if (h[0] == 2u && v[0] == 2u) {
        f->Sampling = MJP_SAMP_420;
    } else if (h[0] == 2u && v[0] == 1u) {
        f->Sampling = MJP_SAMP_422;
    } else {
        f->Sampling = MJP_SAMP_444;
    }
    /* 最后一个记下的扫描到交给解码器的末尾（截到 EOI）。 */
    i = (scans < 4u) ? scans - 1u : 3u;
    f->Pp.scanSize[i] = end - f->Pp.scanOffset[i];
    f->Bytes = end;
    return 1;
}

#endif /* MJPGPARSE_H */

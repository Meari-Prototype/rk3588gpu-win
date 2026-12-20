/*
 * mjpgtest_parse.h：JPEG 头解析（mjpgparse.h）的单测。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 真实输入是 mesa\tests\vdecprobe\vdecprobe_jpeg_vectors.h 的十张解码图与四张拒绝图。期望值由
 * 独立走读这些图的脚本得出，不是从被核对的那份解析抄来的。对每张解码图核四件事：
 * - accept：解析通过；
 * - fields：尺寸、分量数、精度、分量号、量化表号、重启间隔、第一个扫描的偏移与大小、有无 DQT
 *   与 DHT、交给解码器的字节数都与期望值一致；
 * - profile：采样到解码 profile 的映射与期望的 GUID 相同（GUID 值按 SDK um/d3d11.h 独立写下）；
 * - vpjparse：与 vdecprobe 的 VpjParse 在同一段字节上逐字节相同（两个 DXVA 结构与有无 DQT、
 *   DHT、采样、尺寸、分量数）；statusReportFeedbackNumber 两边都清零后再比。
 *
 * 与 VpjParse 同输入的比较取"截到 EOI 的 Bytes 字节"，因为本解析只把这一段交给解码器，最后
 * 一个扫描的大小也按这一段算（设计上唯一的一处差别，见 mjpgparse.h 文件头）。整份样本与这一段
 * 只在 EOI 之后有字节时不同：十张图里 jpeg-20242 的 EOI 之后还有 8 个字节。
 *
 * 拒绝的四张图按判定次序的同一个字段核对；另有由内置图构造的九种输入：EOI 后补零、
 * 两张图连写、去掉 EOI、坏 SOI、截在第一个 SOS 之前、Y 的采样因子为 0x41、宽为 8、长度 0、长度 1。
 *
 * 期望从 vdecprobe_jpeg_vectors.h 的字段读，换图时随头一起变：本文件的表只留下图、profile
 * 的名字与 GUID 与拒绝判据的字段名，取值逐项取 Image-> 的同名成员（0xFFFFu 的位不核）。
 *
 * 本文件只被 mjpgtool.c 包含一次，实现函数带 static。不写盘、不写注册表。
 */
#ifndef MJPGTEST_PARSE_H
#define MJPGTEST_PARSE_H

#include "mjpgparse.h"
#include "mjpgtest_log.h"

/* 内置图与 VpjParse：vdecprobe_jpeg.h 的纯逻辑段，设备段与寄存器库由这个开关排除。 */
#define VDECPROBE_JPEG_PURE
#include "vdecprobe_jpeg.h"
#undef VDECPROBE_JPEG_PURE

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 一张解码图的期望值：只有图、profile 的名字与 GUID 三项；其余判据逐字段从 Image 读
 * （Id、Tq、RestartInterval、SosOffset、ScanSize、HaveQm、HaveHuff、EoiBytes）。0xFFFFu
 * 表示该位不核（Id 与 Tq 的每一位同此约定）。 */
typedef struct MjtParseExpect {
    const VDVJ_IMAGE *Image;
    const char       *ProfileName;
    const GUID       *Profile;
} MjtParseExpect;

/* 十张解码图按 k_vdvj_decode 的顺序列出，profile 的 GUID 按 SDK 独立写下；其余字段由
 * mjt_parse_case_image 从 vdecprobe_jpeg_vectors.h 的同名成员读。jpeg-20242 的 EOI 在 34970、
 * 之后还有 6 个字节，因此 EoiBytes 是 34972、ScanSize 是 34379（34972 - 593）。 */
static const MjtParseExpect MjtParseExpects[VDVJ_DECODE_COUNT] = {
    { &k_vdvj_decode[0], "MJPEG_VLD_420", &MjpProfile420 },
    { &k_vdvj_decode[1], "MJPEG_VLD_422", &MjpProfile422 },
    { &k_vdvj_decode[2], "MJPEG_VLD_422", &MjpProfile422 },
    { &k_vdvj_decode[3], "MJPEG_VLD_422", &MjpProfile422 },
    { &k_vdvj_decode[4], "MJPEG_VLD_420", &MjpProfile420 },
    { &k_vdvj_decode[5], "MJPEG_VLD_420", &MjpProfile420 },
    { &k_vdvj_decode[6], "MJPEG_VLD_444", &MjpProfile444 },
    { &k_vdvj_decode[7], "MJPEG_VLD_420", &MjpProfile420 },
    { &k_vdvj_decode[8], "MJPEG_VLD_420", &MjpProfile420 },
    { &k_vdvj_decode[9], "MJPEG_VLD_420", &MjpProfile420 },
};

/* 拒绝的四张图的判据字段名。算术图的 SOF 是 0xC9，按 SOF 拒；渐进图的 SOF 是 0xC2，判定
 * 次序上先按扫描数拒（四个扫描）；12 位图的 SOF 是 0xC1（基线扩展，允许），按精度拒；半张
 * 图按 SOS 段长拒（segment 取 SOS 标记的低字节 0xDA）。取值从 Image 的同名字段读（sof 取
 * SofMarker、bitDepth 取 BitDepth），换图时随头一起变。 */
typedef struct MjtParseReject {
    const VDVJ_IMAGE *Image;
    const char       *Field;
} MjtParseReject;

static const MjtParseReject MjtParseRejects[VDVJ_REJECT_COUNT] = {
    { &k_vdvj_reject[0], "sof" },
    { &k_vdvj_reject[1], "bitDepth" },
    { &k_vdvj_reject[2], "sof" },
    { &k_vdvj_reject[3], "segment" },
};

/* 一条拒绝判据的期望取值：按 Field 名从 Image 的同名字段取。 */
static uint32_t mjt_parse_reject_value(const MjtParseReject *r)
{
    if (strcmp(r->Field, "bitDepth") == 0) return r->Image->BitDepth;
    if (strcmp(r->Field, "segment") == 0) return 0xDAu;
    return r->Image->SofMarker;
}

/* 第一个不同的字节的下标；完全相同回 (uint32_t)-1。 */
static uint32_t mjt_parse_first_diff(const void *a, const void *b, size_t cb)
{
    const uint8_t *pa = (const uint8_t *)a, *pb = (const uint8_t *)b;
    size_t i;

    for (i = 0; i < cb; i++) {
        if (pa[i] != pb[i]) return (uint32_t)i;
    }
    return (uint32_t)-1;
}

/* 往 detail 后追加一项 "名字=实际 (want 期望)"。 */
static void mjt_parse_note(char *detail, size_t cb, const char *what, uint32_t got, uint32_t want)
{
    size_t used = strlen(detail);

    if (used == 0) {
        snprintf(detail, cb, "%s=%lu (want %lu)", what, (unsigned long)got, (unsigned long)want);
    } else if (used + 2 < cb) {
        snprintf(detail + used, cb - used, "; %s=%lu (want %lu)", what, (unsigned long)got,
                 (unsigned long)want);
    }
}

/* 按字段名核一条拒绝。解析仍通过时把实际的 Field 与 Value 写进 detail。 */
static void mjt_parse_case_reject(MjtReport *report, const char *what, const uint8_t *buf,
                                  uint32_t len, const char *field, uint32_t value)
{
    MJP_FRAME frame;
    MJP_REJECT why;
    char name[80];

    snprintf(name, sizeof(name), "parse.%s", what);
    memset(&why, 0, sizeof(why));
    if (MjpParse(buf, len, &frame, &why) != 0) {
        MjtCheck(report, name, 0, "accepted (want field=%s value=%lu)", field, (unsigned long)value);
        return;
    }
    if (strcmp(why.Field, field) != 0 || why.Value != value) {
        MjtCheck(report, name, 0, "field=%s value=%lu (want field=%s value=%lu)", why.Field,
                 (unsigned long)why.Value, field, (unsigned long)value);
        return;
    }
    MjtCheck(report, name, 1, "");
}

/* 一张解码图的四项核对。 */
static void mjt_parse_case_image(MjtReport *report, const MjtParseExpect *x)
{
    MJP_FRAME frame, copy;
    MJP_REJECT why;
    VPJ_PARSE vpj;
    char name[80], detail[400], whyvpj[200];
    uint32_t i, diff;

    snprintf(name, sizeof(name), "parse.%s.accept", x->Image->Name);
    memset(&frame, 0, sizeof(frame));
    memset(&why, 0, sizeof(why));
    if (MjpParse(x->Image->Data, x->Image->Bytes, &frame, &why) != 1) {
        MjtCheck(report, name, 0, "rejected (field=%s value=%lu)", why.Field,
                 (unsigned long)why.Value);
        snprintf(name, sizeof(name), "parse.%s.fields", x->Image->Name);
        MjtCheck(report, name, 0, "no parse result");
        snprintf(name, sizeof(name), "parse.%s.profile", x->Image->Name);
        MjtCheck(report, name, 0, "no parse result");
        snprintf(name, sizeof(name), "parse.%s.vpjparse", x->Image->Name);
        MjtCheck(report, name, 0, "no parse result");
        return;
    }
    MjtCheck(report, name, 1, "");

    /* fields：期望表逐项核对；Width、Height、Components 与 Pp 里的同一组值都核。期望值全部
     * 从 Image 读，0xFFFFu（Id 的 0）的位不核。 */
    detail[0] = 0;
    if (frame.Width != x->Image->Width) mjt_parse_note(detail, sizeof(detail), "width", frame.Width, x->Image->Width);
    if (frame.Height != x->Image->Height) mjt_parse_note(detail, sizeof(detail), "height", frame.Height, x->Image->Height);
    if (frame.Components != x->Image->Components) mjt_parse_note(detail, sizeof(detail), "components", frame.Components, x->Image->Components);
    if ((uint32_t)frame.Pp.width != x->Image->Width) mjt_parse_note(detail, sizeof(detail), "Pp.width", (uint32_t)frame.Pp.width, x->Image->Width);
    if ((uint32_t)frame.Pp.height != x->Image->Height) mjt_parse_note(detail, sizeof(detail), "Pp.height", (uint32_t)frame.Pp.height, x->Image->Height);
    if ((uint32_t)frame.Pp.numComponents != x->Image->Components) mjt_parse_note(detail, sizeof(detail), "Pp.numComponents", (uint32_t)frame.Pp.numComponents, x->Image->Components);
    if ((uint32_t)frame.Pp.bitDepth != 8u) mjt_parse_note(detail, sizeof(detail), "Pp.bitDepth", (uint32_t)frame.Pp.bitDepth, 8u);
    for (i = 0; i < 4u; i++) {
        if (x->Image->Id[i] != 0xFFFFu && (uint32_t)frame.Pp.componentIdentifier[i] != x->Image->Id[i]) mjt_parse_note(detail, sizeof(detail), "componentIdentifier", (uint32_t)frame.Pp.componentIdentifier[i], x->Image->Id[i]);
        if (x->Image->Tq[i] != 0xFFFFu && (uint32_t)frame.Pp.quantizationTableSelector[i] != x->Image->Tq[i]) mjt_parse_note(detail, sizeof(detail), "quantizationTableSelector", (uint32_t)frame.Pp.quantizationTableSelector[i], x->Image->Tq[i]);
    }
    if (x->Image->RestartInterval != 0xFFFFu && (uint32_t)frame.Pp.restartInterval != x->Image->RestartInterval) mjt_parse_note(detail, sizeof(detail), "restartInterval", (uint32_t)frame.Pp.restartInterval, x->Image->RestartInterval);
    if ((uint32_t)frame.Pp.scanOffset[0] != x->Image->SosOffset) mjt_parse_note(detail, sizeof(detail), "scanOffset[0]", (uint32_t)frame.Pp.scanOffset[0], x->Image->SosOffset);
    if (x->Image->ScanSize != 0xFFFFu && (uint32_t)frame.Pp.scanSize[0] != x->Image->ScanSize) mjt_parse_note(detail, sizeof(detail), "scanSize[0]", (uint32_t)frame.Pp.scanSize[0], x->Image->ScanSize);
    for (i = 1; i < 4u; i++) {
        if ((uint32_t)frame.Pp.scanSize[i] != 0u) mjt_parse_note(detail, sizeof(detail), "scanSize[1..3]", (uint32_t)frame.Pp.scanSize[i], 0u);
        if ((uint32_t)frame.Pp.scanOffset[i] != 0u) mjt_parse_note(detail, sizeof(detail), "scanOffset[1..3]", (uint32_t)frame.Pp.scanOffset[i], 0u);
    }
    if (x->Image->HaveQm != 0xFFFFu && (uint32_t)frame.HaveQm != x->Image->HaveQm) mjt_parse_note(detail, sizeof(detail), "HaveQm", (uint32_t)frame.HaveQm, x->Image->HaveQm);
    if (x->Image->HaveHuff != 0xFFFFu && (uint32_t)frame.HaveHuff != x->Image->HaveHuff) mjt_parse_note(detail, sizeof(detail), "HaveHuff", (uint32_t)frame.HaveHuff, x->Image->HaveHuff);
    if (x->Image->EoiBytes != 0xFFFFu && frame.Bytes != x->Image->EoiBytes) mjt_parse_note(detail, sizeof(detail), "Bytes", frame.Bytes, x->Image->EoiBytes);
    if (frame.SecondImage != 0) mjt_parse_note(detail, sizeof(detail), "SecondImage", (uint32_t)frame.SecondImage, 0u);
    if (frame.Sampling != x->Image->Sampling) mjt_parse_note(detail, sizeof(detail), "Sampling", frame.Sampling, x->Image->Sampling);
    snprintf(name, sizeof(name), "parse.%s.fields", x->Image->Name);
    MjtCheck(report, name, detail[0] == 0, "%s", detail);

    /* profile：采样到 profile 的映射与独立写下的 GUID 相同。 */
    snprintf(name, sizeof(name), "parse.%s.profile", x->Image->Name);
    MjtCheck(report, name, IsEqualGUID(MjpProfile(frame.Sampling), x->Profile),
             "profile of sampling %lu is not %s", (unsigned long)frame.Sampling, x->ProfileName);

    /* vpjparse：同一段字节（截到 EOI）上两个解析逐字节相同。 */
    detail[0] = 0;
    copy = frame;
    copy.Pp.statusReportFeedbackNumber = 0;
    memset(&vpj, 0, sizeof(vpj));
    if (!VpjParse(x->Image->Data, frame.Bytes, &vpj, whyvpj, sizeof(whyvpj))) {
        snprintf(detail, sizeof(detail), "VpjParse failed: %s", whyvpj);
    } else {
        vpj.Pp.statusReportFeedbackNumber = 0;
        diff = mjt_parse_first_diff(&copy.Pp, &vpj.Pp, sizeof(vpj.Pp));
        if (diff != (uint32_t)-1) {
            snprintf(detail, sizeof(detail), "DXVA_PicParams_MJPEG differs at byte %lu", (unsigned long)diff);
        }
        diff = mjt_parse_first_diff(&copy.Qm, &vpj.Qm, sizeof(vpj.Qm));
        if (diff != (uint32_t)-1 && detail[0] == 0) {
            snprintf(detail, sizeof(detail), "DXVA_QMatrix_MJPEG differs at byte %lu", (unsigned long)diff);
        }
        diff = mjt_parse_first_diff(&copy.Huff, &vpj.Huff, sizeof(vpj.Huff));
        if (diff != (uint32_t)-1 && detail[0] == 0) {
            snprintf(detail, sizeof(detail), "DXVA_HuffmanTable_MJPEG differs at byte %lu", (unsigned long)diff);
        }
        if (detail[0] == 0 && (vpj.HaveQm != frame.HaveQm || vpj.HaveHuff != frame.HaveHuff)) {
            snprintf(detail, sizeof(detail), "HaveQm=%d HaveHuff=%d (want %lu %lu)", vpj.HaveQm,
                     vpj.HaveHuff, (unsigned long)frame.HaveQm, (unsigned long)frame.HaveHuff);
        }
        if (detail[0] == 0 && (vpj.Sampling != frame.Sampling || vpj.Components != frame.Components ||
                               vpj.Width != frame.Width || vpj.Height != frame.Height)) {
            snprintf(detail, sizeof(detail), "sampling/size differ (sampling %lu want %lu, %lux%lu want %lux%lu)",
                     (unsigned long)vpj.Sampling, (unsigned long)frame.Sampling,
                     (unsigned long)vpj.Width, (unsigned long)vpj.Height,
                     (unsigned long)frame.Width, (unsigned long)frame.Height);
        }
    }
    snprintf(name, sizeof(name), "parse.%s.vpjparse", x->Image->Name);
    MjtCheck(report, name, detail[0] == 0, "%s", detail);
}

/* 走一遍标记找 SOF 的偏移（改内置图的 SOF 用）；找不到回 0。 */
static uint32_t mjt_parse_find_sof(const uint8_t *buf, uint32_t len)
{
    uint32_t pos = 2u;

    while (pos + 1u < len) {
        uint32_t m, segLen;

        if ((uint32_t)buf[pos] != 0xFFu) return 0u;
        while (pos + 1u < len && (uint32_t)buf[pos + 1u] == 0xFFu) pos++;
        m = (uint32_t)buf[pos + 1u];
        if (m == 0xD9u) return 0u;
        if (m == 0xD8u || m == 0x01u || (m >= 0xD0u && m <= 0xD7u)) {
            pos += 2u;
            continue;
        }
        if (pos + 4u > len) return 0u;
        segLen = ((uint32_t)buf[pos + 2u] << 8) | (uint32_t)buf[pos + 3u];
        if (m >= 0xC0u && m <= 0xCFu && m != 0xC4u && m != 0xC8u && m != 0xCCu) return pos;
        if (segLen < 2u || pos + 2u + segLen > len) return 0u;
        pos += 2u + segLen;
    }
    return 0u;
}

/* 复制 testorig 的前 len 字节到新缓冲；失败回 NULL。 */
static uint8_t *mjt_parse_copy_testorig(uint32_t len)
{
    const VDVJ_IMAGE *img = &k_vdvj_decode[0];
    uint8_t *buf = (uint8_t *)malloc(len ? len : 1u);

    if (buf && len) memcpy(buf, img->Data, len < img->Bytes ? len : img->Bytes);
    return buf;
}

/* 对一张已通过解析的 0 号图（testorig）做三项在 EOI 上做文章的输入：解析结果里的 Bytes 与
 * scanSize[0] 按截到 EOI 算。 */
static void mjt_parse_case_eoi(MjtReport *report)
{
    const VDVJ_IMAGE *img = &k_vdvj_decode[0];
    MJP_FRAME frame;
    MJP_REJECT why;
    uint8_t *buf;

    /* EOI 之后补 100 个 0：Bytes 仍是 image->EoiBytes，scanSize[0] 仍是 image->ScanSize。 */
    buf = mjt_parse_copy_testorig(img->Bytes + 100u);
    if (!buf) {
        MjtCheck(report, "parse.testorig-trailing-zeros", 0, "out of memory");
    } else {
        memset(buf + img->Bytes, 0, 100u);
        memset(&why, 0, sizeof(why));
        if (MjpParse(buf, img->Bytes + 100u, &frame, &why) != 1) {
            MjtCheck(report, "parse.testorig-trailing-zeros", 0, "rejected (field=%s value=%lu)",
                     why.Field, (unsigned long)why.Value);
        } else {
            MjtCheck(report, "parse.testorig-trailing-zeros",
                     frame.Bytes == img->EoiBytes && (uint32_t)frame.Pp.scanSize[0] == img->ScanSize &&
                     frame.SecondImage == 0,
                     "Bytes=%lu scanSize[0]=%lu SecondImage=%d (want %lu, %lu, 0)",
                     (unsigned long)frame.Bytes, (unsigned long)frame.Pp.scanSize[0], frame.SecondImage,
                     (unsigned long)img->EoiBytes, (unsigned long)img->ScanSize);
        }
        free(buf);
    }

    /* 连写两份：Bytes 只到第一张的 EOI，SecondImage 置 1。 */
    buf = mjt_parse_copy_testorig(img->Bytes * 2u);
    if (!buf) {
        MjtCheck(report, "parse.testorig-two-images", 0, "out of memory");
    } else {
        memcpy(buf + img->Bytes, img->Data, img->Bytes);
        memset(&why, 0, sizeof(why));
        if (MjpParse(buf, img->Bytes * 2u, &frame, &why) != 1) {
            MjtCheck(report, "parse.testorig-two-images", 0, "rejected (field=%s value=%lu)", why.Field,
                     (unsigned long)why.Value);
        } else {
            MjtCheck(report, "parse.testorig-two-images",
                     frame.Bytes == img->EoiBytes && frame.SecondImage == 1 &&
                     (uint32_t)frame.Pp.scanSize[0] == img->ScanSize,
                     "Bytes=%lu SecondImage=%d scanSize[0]=%lu (want %lu, 1, %lu)",
                     (unsigned long)frame.Bytes, frame.SecondImage, (unsigned long)frame.Pp.scanSize[0],
                     (unsigned long)img->EoiBytes, (unsigned long)img->ScanSize);
        }
        free(buf);
    }

    /* 去掉末尾的 EOI：Bytes 是输入长度，最后一个扫描到输入末尾。 */
    buf = mjt_parse_copy_testorig(img->Bytes - 2u);
    if (!buf) {
        MjtCheck(report, "parse.testorig-no-eoi", 0, "out of memory");
    } else {
        memset(&why, 0, sizeof(why));
        if (MjpParse(buf, img->Bytes - 2u, &frame, &why) != 1) {
            MjtCheck(report, "parse.testorig-no-eoi", 0, "rejected (field=%s value=%lu)", why.Field,
                     (unsigned long)why.Value);
        } else {
            /* 去掉末尾的 EOI：Bytes 是输入长度，最后一个扫描到输入末尾，两者都比截到 EOI 时少 2。 */
            MjtCheck(report, "parse.testorig-no-eoi",
                     frame.Bytes == img->EoiBytes - 2u && (uint32_t)frame.Pp.scanSize[0] == img->ScanSize - 2u,
                     "Bytes=%lu scanSize[0]=%lu (want %lu, %lu)", (unsigned long)frame.Bytes,
                     (unsigned long)frame.Pp.scanSize[0], (unsigned long)(img->EoiBytes - 2u),
                     (unsigned long)(img->ScanSize - 2u));
        }
        free(buf);
    }
}

/* 由内置图构造的输入与两个长度极小的输入。 */
static void mjt_parse_case_derived(MjtReport *report)
{
    const VDVJ_IMAGE *img = &k_vdvj_decode[0];
    uint32_t sof = mjt_parse_find_sof(img->Data, img->Bytes);
    uint8_t *buf;

    /* 前两字节为 00 00。 */
    buf = mjt_parse_copy_testorig(img->Bytes);
    if (!buf) {
        MjtCheck(report, "parse.testorig-bad-soi", 0, "out of memory");
    } else {
        buf[0] = 0x00u;
        buf[1] = 0x00u;
        mjt_parse_case_reject(report, "testorig-bad-soi", buf, img->Bytes, "soi", 0x0000u);
        free(buf);
    }

    /* 截到第一个 SOS 之前（image->SosOffset 字节）：没有 SOS。 */
    buf = mjt_parse_copy_testorig(img->SosOffset);
    if (!buf) {
        MjtCheck(report, "parse.testorig-cut-before-sos", 0, "out of memory");
    } else {
        mjt_parse_case_reject(report, "testorig-cut-before-sos", buf, img->SosOffset, "sos", 0u);
        free(buf);
    }

    /* SOF 里 Y 的采样因子为 0x41：Y 不是 2x2、2x1、1x1，取 (4<<4)|1。 */
    buf = mjt_parse_copy_testorig(img->Bytes);
    if (!buf) {
        MjtCheck(report, "parse.testorig-y-0x41", 0, "out of memory");
    } else {
        /* SOF 段：标记后 2 字节段长、1 字节精度、2 字节高、2 字节宽、1 字节分量数、
         * 第一个分量的 1 字节号与 1 字节采样因子；采样因子在 SOF 偏移 + 11。 */
        buf[sof + 11u] = 0x41u;
        mjt_parse_case_reject(report, "testorig-y-0x41", buf, img->Bytes, "sampling", 0x41u);
        free(buf);
    }

    /* SOF 的宽为 8：宽不在 16～4096。 */
    buf = mjt_parse_copy_testorig(img->Bytes);
    if (!buf) {
        MjtCheck(report, "parse.testorig-width-8", 0, "out of memory");
    } else {
        buf[sof + 7u] = 0x00u;
        buf[sof + 8u] = 0x08u;
        mjt_parse_case_reject(report, "testorig-width-8", buf, img->Bytes, "size", 8u);
        free(buf);
    }

    /* 长度 0 与长度 1：都没有完整的 SOI。长度 1 的取值按大端缺的字节补 0。 */
    mjt_parse_case_reject(report, "empty", img->Data, 0u, "soi", 0u);
    mjt_parse_case_reject(report, "one-byte", img->Data, 1u, "soi", 0xFF00u);
}

/* 在内置重启间隔图的首个 RST0 前加填充，在原图的帧头与扫描头上逐项改一个字段。 */
static void mjt_parse_case_headers(MjtReport *report)
{
    const VDVJ_IMAGE *restart = &k_vdvj_decode[7], *image = &k_vdvj_decode[0], *gray = &k_vdvj_decode[8];
    uint8_t *buf = (uint8_t *)malloc(restart->Bytes + image->Bytes + gray->Bytes + 1u);
    uint32_t pos, sof, sos = image->SosOffset;
    MJP_FRAME frame;
    MJP_REJECT why;
    if (!buf) {
        MjtCheck(report, "parse.headers", 0, "out of memory");
        return;
    }
    for (pos = restart->SosOffset; pos + 1u < restart->Bytes; pos++) {
        if (restart->Data[pos] == 0xffu && restart->Data[pos + 1u] == 0xd0u) break;
    }
    memcpy(buf, restart->Data, pos);
    buf[pos] = 0xffu;
    memcpy(buf + pos + 1u, restart->Data + pos, restart->Bytes - pos);
    MjtCheck(report, "parse.rst-fill", pos + 1u < restart->Bytes &&
             MjpParse(buf, restart->Bytes + 1u, &frame, &why) && frame.Bytes == restart->Bytes + 1u,
             "restart marker at %lu", (unsigned long)pos);
    memcpy(buf, gray->Data, gray->Bytes);
    sof = mjt_parse_find_sof(buf, gray->Bytes);
    buf[sof + 11u] = 0x10u;
    mjt_parse_case_reject(report, "gray-zero-v", buf, gray->Bytes, "sampling", 0x10u);
    memcpy(buf, image->Data, image->Bytes);
    sof = mjt_parse_find_sof(buf, image->Bytes);
    buf[sof + 12u] = 4u;
    mjt_parse_case_reject(report, "sof-tq", buf, image->Bytes, "table", 4u);
    buf[sof + 12u] = image->Data[sof + 12u];
    buf[sof + 13u] = buf[sof + 10u];
    mjt_parse_case_reject(report, "sof-id", buf, image->Bytes, "componentId", buf[sof + 10u]);
    memcpy(buf, image->Data, image->Bytes);
    buf[sos + 3u] = 2u;
    mjt_parse_case_reject(report, "sos-empty", buf, sos + 4u, "sosLength", 2u);
    buf[sos + 3u] = image->Data[sos + 3u];
    buf[sos + 4u] = 1u;
    mjt_parse_case_reject(report, "sos-components", buf, image->Bytes, "sosComponents", 1u);
    buf[sos + 4u] = 3u;
    buf[sos + 5u] = buf[sos + 7u];
    mjt_parse_case_reject(report, "sos-id", buf, image->Bytes, "sosId", buf[sos + 7u]);
    buf[sos + 5u] = image->Data[sos + 5u];
    buf[sos + 6u] = 0x22u;
    mjt_parse_case_reject(report, "sos-tables", buf, image->Bytes, "sosTables", 0x22u);
    buf[sos + 6u] = image->Data[sos + 6u];
    buf[sos + 12u] = 62u;
    mjt_parse_case_reject(report, "sos-spectral", buf, image->Bytes, "sosSpectral", 62u << 8);
    free(buf);
}

unsigned long MjtParseRun(MjtReport *report)
{
    unsigned long failures_before = report->failures;
    size_t i;

    /* 三个结构的字节数在 32 位与 64 位都是同一组值：寄存器的落点容量按它们定。 */
    MjtCheck(report, "parse.size-picparams", sizeof(DXVA_PicParams_MJPEG) == 64u,
             "sizeof(DXVA_PicParams_MJPEG)=%lu (want 64)", (unsigned long)sizeof(DXVA_PicParams_MJPEG));
    MjtCheck(report, "parse.size-qmatrix", sizeof(DXVA_QMatrix_MJPEG) == 512u,
             "sizeof(DXVA_QMatrix_MJPEG)=%lu (want 512)", (unsigned long)sizeof(DXVA_QMatrix_MJPEG));
    MjtCheck(report, "parse.size-huffman", sizeof(DXVA_HuffmanTable_MJPEG) == 2176u,
             "sizeof(DXVA_HuffmanTable_MJPEG)=%lu (want 2176)",
             (unsigned long)sizeof(DXVA_HuffmanTable_MJPEG));

    for (i = 0; i < VDVJ_DECODE_COUNT; i++) {
        mjt_parse_case_image(report, &MjtParseExpects[i]);
    }
    for (i = 0; i < VDVJ_REJECT_COUNT; i++) {
        mjt_parse_case_reject(report, MjtParseRejects[i].Image->Name, MjtParseRejects[i].Image->Data,
                              MjtParseRejects[i].Image->Bytes, MjtParseRejects[i].Field,
                              mjt_parse_reject_value(&MjtParseRejects[i]));
    }
    mjt_parse_case_headers(report);
    mjt_parse_case_eoi(report);
    mjt_parse_case_derived(report);
    return report->failures - failures_before;
}

#endif /* MJPGTEST_PARSE_H */

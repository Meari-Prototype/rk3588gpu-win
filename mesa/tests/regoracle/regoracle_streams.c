/* 段表与取包：把解码探针内置的码流按段交给 MPI 驱动。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-ORCL
 *
 * 段名与 vdecprobe -dump 里的段名逐字相同，次序也与 -dump 相同：比较器按段名
 * 配对，不需要映射表。
 *
 * 本文件只含本项目的头与解码探针的向量头（后者包含 windows.h 与 dxva.h 一类
 * SDK 头），不含 MPP 的头：MPP 的语法头与 SDK 的 dxva.h 同名而布局不同，两者
 * 不能同处一个翻译单元。地址表的判定用 driver\video_wtab.h，它是用户态也能包含
 * 的纯计算头。
 *
 * 分包照解码探针提交的粒度，而不是照 MPP 样例的整段读文件：两边的作业要一一
 * 对应，按探针的粒度送入，MPP 的作业边界与探针的提交边界相同。七种格式的粒度：
 *   - H.264 与 HEVC：整段一包，交给解析器自己按 NAL 或起始码分帧。HEVC 的
 *     Params（VPS+SPS+PPS）接各帧的 Data 就是一份合法的 Annex-B 码流。
 *   - MPEG-1/2 与 MPEG-4 Part 2：整段一包，交给解析器按图像或 VOP 起始码分帧。
 *     MPEG-1 与 MPEG-2 共用同一个解析器与编码号，格式号由码流决定（写表的 0x0D4
 *     低 4 位是解码格式）；一次运行的段名与向量头的段名不一定相同（`-both` 运行
 *     与普通运行同一段）。MPEG-4 的 N-VOP 不产生作业，与解码探针一样。
 *   - VP8、VP9 与 AV1：每帧一包，不分帧。VP8 与 VP9 的每个向量项是一帧（含隐藏
 *     帧），包是 Off[i]～Off[i+1]；AV1 的每个时间单元是一包，一个时间单元里可以
 *     有多帧（例如隐藏帧与显示帧）。
 *   - JPEG：每张图一包，不分帧。包的数据是一块 MPP 缓冲（由驱动循环从 MPP 的缓冲
 *     接口取），4096x4096 的图在 Open 时按探针同一函数拼出。
 *
 * 另有一类动态段：-file 与 -codec 给出磁盘上的一份码流，不进段表，段名取文件名去掉
 * 扩展名。容器按内容认（Annex B、IVF、WebM），分包与上表同一种粒度：Annex B 整份
 * 一包、分帧模式，IVF 每帧一包，WebM 每块一包（MPP 的 VP9 解析器自己拆超帧）。
 */

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../vdecprobe/vdecprobe_av1_vectors.h"
#include "../vdecprobe/vdecprobe_gen.h"
#include "../vdecprobe/vdecprobe_hevc_vectors.h"
#include "../vdecprobe/vdecprobe_mpeg4_vectors.h"
/* MPEG-1/2 的向量头带有解码探针自己用的静态函数（PSNR 一类），本文件只取码流数组：
 * 这些函数在本翻译单元里没有调用点，按 /W4 /WX 会报未使用的静态函数。 */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "../vdecprobe/vdecprobe_mpeg2_vectors.h"
#pragma clang diagnostic pop
#include "../vdecprobe/vdecprobe_vectors.h"
/* JPEG 的 4096x4096 拼图（VpjSpliceBig）在解码探针的纯逻辑段：定义 VDECPROBE_JPEG_PURE
 * 后设备段与 WIC 参照都不进来，本翻译单元不因此引入寄存器库的符号。 */
#define VDECPROBE_JPEG_PURE
#include "../vdecprobe/vdecprobe_jpeg.h"
#include "../vdecprobe/vdecprobe_vp8_vectors.h"
#include "../vdecprobe/vdecprobe_vp9_vectors.h"
/* 磁盘上的 WebM 用解码探针的同一个拆包器：每块一包，交包粒度与 -scan 相同。 */
#include "../vdecprobe/vdecprobe_webm.h"
/* 编码十三段的段名、逐帧尺寸、QP、帧类型与图样都取编码探针的同一张计划表（H.264 七段用
 * VpcSegmentPlan，HEVC 六段用 VpcH265SegmentPlan），另外取它的
 * 图样函数填输入帧。JPEG 三段的配置写在下面（编码探针的 -jdump 不取这两张计划表），图样函数
 * 与另十三段同一个。头里的静态函数本文件只用到几个，其余没有调用点，按 /W4 /WX 会报
 * 未使用的静态函数，因此按 -Wunused-function 屏蔽（同 MPEG-1/2 向量头一支）。 */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "../vencprobe/vencprobe_core.h"
#pragma clang diagnostic pop

#include "../../../driver/video_wtab.h"

#include "regoracle.h"

/* 一段码流的取包状态：Data/Size 是一个包（整段一包），送出一次即完。
 * Owned 为真时数据由本文件分配（I_PCM 两段、HEVC 三段与 JPEG 的 4096x4096 拼图），
 * Close 时释放。 */
typedef struct RoRawState {
    const uint8_t *Data;
    size_t         Size;
    int            Sent;
    int            Owned;
} RoRawState;

/* 每帧一包的状态（VP9）：Index 是下一项的序号。 */
typedef struct RoVp9State {
    const VDV_VP9_SEGMENT *Seg;
    unsigned              Index;
} RoVp9State;

/* 每帧一包的状态（VP8）：向量头的帧数据首尾相接，Off 有 FrameCount + 1 项，
 * 包是 Off[Index]～Off[Index + 1]。 */
typedef struct RoVp8State {
    const VDV8_SEGMENT *Seg;
    unsigned            Index;
} RoVp8State;

/* 每个时间单元一包的状态（AV1）：Offsets 是各时间单元载荷在 Ivf 里的字节偏移，
 * 载荷长度取向量头的 UnitBytes。 */
typedef struct RoAv1State {
    const VDVA1_SEGMENT *Seg;
    size_t              *Offsets;
    unsigned             Index;
} RoAv1State;

static void ro_stream_why(char *why, size_t cap, const char *fmt, ...);

static void ro_stream_why(char *why, size_t cap, const char *fmt, ...)
{
    va_list args;

    if (!why || cap == 0)
        return;
    va_start(args, fmt);
    vsnprintf(why, cap, fmt, args);
    va_end(args);
}

static int ro_raw_next(void *state, const uint8_t **data, size_t *size, char *why, size_t cap)
{
    RoRawState *p = (RoRawState *)state;

    (void)why;
    (void)cap;

    if (!p)
        return -1;
    if (p->Sent)
        return 0;

    *data = p->Data;
    *size = p->Size;
    p->Sent = 1;
    return 1;
}

static void ro_raw_close(void *state)
{
    RoRawState *p = (RoRawState *)state;

    if (!p)
        return;
    if (p->Owned)
        free((void *)p->Data);
    free(p);
}

/* 整段码流一个包：H.264 的四段 MF 向量。段名去掉前缀 "h264-" 后与向量头的
 * Name 逐字相同。 */
static int ro_h264_open(const RoSegment *seg, void **state, char *why, size_t cap)
{
    const char *name = seg->Name + 5; /* "h264-" 之后 */
    RoRawState *p;
    int i;

    for (i = 0; i < VDV_SEGMENT_COUNT; i++) {
        if (strcmp(name, k_vdv_segments[i].Name) == 0) {
            p = calloc(1, sizeof(*p));
            if (!p) {
                ro_stream_why(why, cap, "%s: no memory for the packet state", seg->Name);
                return -1;
            }
            p->Data = k_vdv_segments[i].Data;
            p->Size = k_vdv_segments[i].Bytes;
            *state = p;
            return 1;
        }
    }

    ro_stream_why(why, cap, "%s: no H.264 vector of that name in the probe headers", seg->Name);
    return -1;
}

/* I_PCM 段：VpgBuildKeyframe 的输出接 VpgBuildSkip 的输出，整段一个包。
 * 两段字节数都先以 Buf = NULL 取长度，再按该数分配。 */
static int ro_pcm_open_wh(const RoSegment *seg, int width, int height, void **state,
                          char *why, size_t cap)
{
    VPG_SEQ seq;
    size_t key_len = 0;
    size_t skip_len = 0;
    uint8_t *buf;
    RoRawState *p;

    if (VpgSeqInit(&seq, (uint32_t)width, (uint32_t)height) != VPG_OK) {
        ro_stream_why(why, cap, "%s: the I_PCM size %dx%d is not supported", seg->Name, width,
                      height);
        return -1;
    }

    (void)VpgBuildKeyframe(&seq, NULL, 0u, &key_len);
    (void)VpgBuildSkip(&seq, NULL, 0u, &skip_len);

    buf = malloc(key_len + skip_len);
    if (!buf) {
        ro_stream_why(why, cap, "%s: no memory for %lu I_PCM bytes", seg->Name,
                      (unsigned long)(key_len + skip_len));
        return -1;
    }

    if (VpgBuildKeyframe(&seq, buf, key_len, &key_len) != VPG_OK ||
        VpgBuildSkip(&seq, buf + key_len, skip_len, &skip_len) != VPG_OK) {
        ro_stream_why(why, cap, "%s: the I_PCM writer reported a buffer error", seg->Name);
        free(buf);
        return -1;
    }

    p = calloc(1, sizeof(*p));
    if (!p) {
        ro_stream_why(why, cap, "%s: no memory for the packet state", seg->Name);
        free(buf);
        return -1;
    }
    p->Data = buf;
    p->Size = key_len + skip_len;
    p->Owned = 1;
    *state = p;
    return 1;
}

static int ro_pcm_176_open(const RoSegment *seg, void **state, char *why, size_t cap)
{
    return ro_pcm_open_wh(seg, 176, 144, state, why, cap);
}

static int ro_pcm_1080_open(const RoSegment *seg, void **state, char *why, size_t cap)
{
    return ro_pcm_open_wh(seg, 1920, 1080, state, why, cap);
}

/* ---- HEVC：Params 接各帧的 Data ---------------------------------------------------------------- */

/* HEVC 的向量头给的是 Params（VPS+SPS+PPS，四字节起始码）与逐帧的 Data（三字节
 * 起始码）。首尾相接就是一份 Annex-B 码流，解析器按起始码自己分帧，所以整段一个
 * 包。缓冲由本文件分配，Close 时释放。 */
static int ro_hevc_open(const RoSegment *seg, void **state, char *why, size_t cap)
{
    const VDVH_SEGMENT *vec = NULL;
    uint8_t *buf;
    size_t total = 0;
    size_t pos = 0;
    unsigned i;
    int found = 0;

    for (i = 0; i < VDVH_SEGMENT_COUNT; i++) {
        if (strcmp(seg->Name, k_vdvh_segments[i].Name) == 0) {
            vec = &k_vdvh_segments[i];
            found = 1;
            break;
        }
    }
    if (!found) {
        ro_stream_why(why, cap, "%s: no HEVC vector of that name in the probe headers", seg->Name);
        return -1;
    }
    if (!vec->Params || vec->ParamsBytes == 0 || vec->FrameCount == 0) {
        ro_stream_why(why, cap, "%s: the HEVC vector has no parameter sets or no frame", seg->Name);
        return -1;
    }

    total = vec->ParamsBytes;
    for (i = 0; i < vec->FrameCount; i++) {
        if (!vec->Frames[i].Data || vec->Frames[i].Bytes == 0) {
            ro_stream_why(why, cap, "%s: frame %u has no stream bytes", seg->Name, i);
            return -1;
        }
        total += vec->Frames[i].Bytes;
    }

    buf = malloc(total);
    if (!buf) {
        ro_stream_why(why, cap, "%s: no memory for %lu HEVC bytes", seg->Name,
                      (unsigned long)total);
        return -1;
    }

    memcpy(buf, vec->Params, vec->ParamsBytes);
    pos = vec->ParamsBytes;
    for (i = 0; i < vec->FrameCount; i++) {
        memcpy(buf + pos, vec->Frames[i].Data, vec->Frames[i].Bytes);
        pos += vec->Frames[i].Bytes;
    }

    {
        RoRawState *p = calloc(1, sizeof(*p));

        if (!p) {
            ro_stream_why(why, cap, "%s: no memory for the packet state", seg->Name);
            free(buf);
            return -1;
        }
        p->Data = buf;
        p->Size = total;
        p->Owned = 1;
        *state = p;
    }
    return 1;
}

/* ---- VP9：每帧一项一包 ------------------------------------------------------------------------ */

static int ro_vp9_open(const RoSegment *seg, void **state, char *why, size_t cap)
{
    const VDV_VP9_SEGMENT *vec = NULL;
    RoVp9State *p;
    unsigned i;

    for (i = 0; i < VDV_VP9_SEGMENT_COUNT; i++) {
        if (strcmp(seg->Name, k_vdv_vp9_segments[i].Name) == 0) {
            vec = &k_vdv_vp9_segments[i];
            break;
        }
    }
    if (!vec) {
        ro_stream_why(why, cap, "%s: no VP9 vector of that name in the probe headers", seg->Name);
        return -1;
    }
    if (!vec->Frames || vec->FrameCount == 0) {
        ro_stream_why(why, cap, "%s: the VP9 vector has no frame", seg->Name);
        return -1;
    }

    p = calloc(1, sizeof(*p));
    if (!p) {
        ro_stream_why(why, cap, "%s: no memory for the packet state", seg->Name);
        return -1;
    }
    p->Seg = vec;
    *state = p;
    return 1;
}

static int ro_vp9_next(void *state, const uint8_t **data, size_t *size, char *why, size_t cap)
{
    RoVp9State *p = (RoVp9State *)state;
    const VDV_VP9_FRAME *frame;

    if (!p)
        return -1;
    if (p->Index >= p->Seg->FrameCount)
        return 0;

    frame = &p->Seg->Frames[p->Index];
    if (!frame->Data || frame->Bytes == 0) {
        ro_stream_why(why, cap, "%s: frame %u has no stream bytes", p->Seg->Name, p->Index);
        return -1;
    }

    *data = frame->Data;
    *size = frame->Bytes;
    p->Index++;
    return 1;
}

static void ro_vp9_close(void *state)
{
    free(state);
}

/* ---- VP8：每帧一项一包 ------------------------------------------------------------------------ */

/* 向量头的帧数据首尾相接，Off 有 FrameCount + 1 项：包是 Off[i]～Off[i + 1]，不含 IVF
 * 的 12 字节帧头。MPP 的 vp8 解析器把整包当一帧（vp8d_parser_prepare 原样复制剩下的
 * 字节，vp8d_parser_split_frame 只做拷贝），所以每包必须正好是一帧、不分帧模式。 */
static int ro_vp8_open(const RoSegment *seg, void **state, char *why, size_t cap)
{
    const VDV8_SEGMENT *vec = NULL;
    RoVp8State *p;
    unsigned i;

    for (i = 0; i < VDV8_SEGMENT_COUNT; i++) {
        if (strcmp(seg->Name, k_vdv8_segments[i].Name) == 0) {
            vec = &k_vdv8_segments[i];
            break;
        }
    }
    if (!vec) {
        ro_stream_why(why, cap, "%s: no VP8 vector of that name in the probe headers", seg->Name);
        return -1;
    }
    if (!vec->Data || !vec->Off || vec->FrameCount == 0) {
        ro_stream_why(why, cap, "%s: the VP8 vector has no frame data or no offsets", seg->Name);
        return -1;
    }
    if (vec->Off[0] != 0) {
        ro_stream_why(why, cap, "%s: the first VP8 frame starts at offset %u, not 0", seg->Name,
                      (unsigned)vec->Off[0]);
        return -1;
    }
    for (i = 0; i < vec->FrameCount; i++) {
        if (vec->Off[i + 1] <= vec->Off[i]) {
            ro_stream_why(why, cap, "%s: frame %u: offset %u does not follow %u", seg->Name, i,
                          (unsigned)vec->Off[i + 1], (unsigned)vec->Off[i]);
            return -1;
        }
    }

    p = calloc(1, sizeof(*p));
    if (!p) {
        ro_stream_why(why, cap, "%s: no memory for the packet state", seg->Name);
        return -1;
    }
    p->Seg = vec;
    *state = p;
    return 1;
}

static int ro_vp8_next(void *state, const uint8_t **data, size_t *size, char *why, size_t cap)
{
    RoVp8State *p = (RoVp8State *)state;

    (void)why;
    (void)cap;

    if (!p)
        return -1;
    if (p->Index >= p->Seg->FrameCount)
        return 0;

    *data = p->Seg->Data + p->Seg->Off[p->Index];
    *size = (size_t)(p->Seg->Off[p->Index + 1] - p->Seg->Off[p->Index]);
    p->Index++;
    return 1;
}

static void ro_vp8_close(void *state)
{
    free(state);
}

/* ---- AV1：每个时间单元一包 ---------------------------------------------------------------------- */

/* IVF 文件的 32 字节文件头，之后每帧 12 字节帧头（4 字节小端载荷长度、8 字节
 * 时间戳）加载荷。一个时间单元里可以有多帧（例如隐藏帧与显示帧），所以包数取
 * 时间单元数（FrameCount），作业数可能更多。 */
#define RO_AV1_IVF_HEADER  32u
#define RO_AV1_FRAME_HEADER 12u

static uint32_t ro_av1_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int ro_av1_split(const VDVA1_SEGMENT *vec, size_t *offsets, char *why, size_t cap)
{
    size_t pos = RO_AV1_IVF_HEADER;
    unsigned i;

    if (!vec->Ivf || vec->IvfBytes < RO_AV1_IVF_HEADER) {
        ro_stream_why(why, cap, "%s: the IVF file is shorter than its header", vec->Name);
        return -1;
    }
    if (memcmp(vec->Ivf, "DKIF", 4) != 0) {
        ro_stream_why(why, cap, "%s: the IVF signature is not DKIF", vec->Name);
        return -1;
    }

    for (i = 0; i < vec->FrameCount; i++) {
        uint32_t size;
        size_t need;

        if (pos + RO_AV1_FRAME_HEADER > vec->IvfBytes) {
            ro_stream_why(why, cap, "%s: unit %u: the frame header runs past the IVF file",
                          vec->Name, i);
            return -1;
        }
        size = ro_av1_le32(vec->Ivf + pos);
        if (size != vec->UnitBytes[i]) {
            ro_stream_why(why, cap, "%s: unit %u: the IVF size field is %u, the vector says %u",
                          vec->Name, i, (unsigned)size, (unsigned)vec->UnitBytes[i]);
            return -1;
        }
        need = (size_t)RO_AV1_FRAME_HEADER + size;
        if (pos + need > vec->IvfBytes) {
            ro_stream_why(why, cap, "%s: unit %u: the payload runs past the IVF file", vec->Name,
                          i);
            return -1;
        }
        offsets[i] = pos + RO_AV1_FRAME_HEADER;
        pos += need;
    }

    if (pos != vec->IvfBytes) {
        ro_stream_why(why, cap, "%s: the IVF file has %lu bytes after the last unit",
                      vec->Name, (unsigned long)(vec->IvfBytes - pos));
        return -1;
    }
    return 0;
}

static int ro_av1_open(const RoSegment *seg, void **state, char *why, size_t cap)
{
    const VDVA1_SEGMENT *vec = NULL;
    RoAv1State *p;
    unsigned i;

    for (i = 0; i < VDVA1_SEGMENT_COUNT; i++) {
        if (strcmp(seg->Name, k_vdva1_segments[i].Name) == 0) {
            vec = &k_vdva1_segments[i];
            break;
        }
    }
    if (!vec) {
        ro_stream_why(why, cap, "%s: no AV1 vector of that name in the probe headers", seg->Name);
        return -1;
    }
    if (vec->FrameCount == 0) {
        ro_stream_why(why, cap, "%s: the AV1 vector has no temporal unit", seg->Name);
        return -1;
    }

    p = calloc(1, sizeof(*p));
    if (!p) {
        ro_stream_why(why, cap, "%s: no memory for the packet state", seg->Name);
        return -1;
    }
    p->Seg = vec;
    p->Offsets = calloc(vec->FrameCount, sizeof(*p->Offsets));
    if (!p->Offsets) {
        ro_stream_why(why, cap, "%s: no memory for %u unit offsets", seg->Name,
                      (unsigned)vec->FrameCount);
        free(p);
        return -1;
    }
    if (ro_av1_split(vec, p->Offsets, why, cap)) {
        free(p->Offsets);
        free(p);
        return -1;
    }
    *state = p;
    return 1;
}

static int ro_av1_next(void *state, const uint8_t **data, size_t *size, char *why, size_t cap)
{
    RoAv1State *p = (RoAv1State *)state;

    (void)why;
    (void)cap;

    if (!p)
        return -1;
    if (p->Index >= p->Seg->FrameCount)
        return 0;

    *data = p->Seg->Ivf + p->Offsets[p->Index];
    *size = p->Seg->UnitBytes[p->Index];
    p->Index++;
    return 1;
}

static void ro_av1_close(void *state)
{
    RoAv1State *p = (RoAv1State *)state;

    if (!p)
        return;
    free(p->Offsets);
    free(p);
}

/* ---- MPEG-1/2：整段基本流一个包，解析器按图像起始码分帧 ------------------------------ */

/* 段名到向量头的段名：`-both` 两次运行与普通运行用同一段基本流，段名去掉 "-both"
 * 就是向量头的 Name（解码探针的 k_vlkRuns 里两次运行的 Seg 也指向同一段）。 */
static void ro_mpeg_vector_name(const char *seg_name, char *out, size_t cap)
{
    size_t len = strlen(seg_name);

    if (cap == 0)
        return;
    if (len > 5 && strcmp(seg_name + len - 5, "-both") == 0)
        len -= 5;
    if (len >= cap)
        len = cap - 1;
    memcpy(out, seg_name, len);
    out[len] = '\0';
}

static int ro_mpeg_open(const RoSegment *seg, void **state, char *why, size_t cap)
{
    char name[96];
    RoRawState *p;
    unsigned i;

    ro_mpeg_vector_name(seg->Name, name, sizeof(name));
    for (i = 0; i < (unsigned)VLM2_SEGMENT_COUNT; i++) {
        if (strcmp(name, k_vlm2_segments[i].Name) == 0) {
            if (!k_vlm2_segments[i].Es || k_vlm2_segments[i].EsBytes == 0) {
                ro_stream_why(why, cap, "%s: the MPEG vector has no stream bytes", seg->Name);
                return -1;
            }
            p = calloc(1, sizeof(*p));
            if (!p) {
                ro_stream_why(why, cap, "%s: no memory for the packet state", seg->Name);
                return -1;
            }
            p->Data = k_vlm2_segments[i].Es;
            p->Size = k_vlm2_segments[i].EsBytes;
            *state = p;
            return 1;
        }
    }

    ro_stream_why(why, cap, "%s: no MPEG vector named %s in the probe headers", seg->Name, name);
    return -1;
}

/* ---- MPEG-4 Part 2：整段基本流一个包，解析器按 VOP 起始码分帧 ------------------------------ */

/* 段名与向量头的 Name 逐字相同。MPP 的 mpg4 解析器在分帧模式下一次切出一个 VOP，
 * 与 MPEG-1/2 用同一套驱动；N-VOP（vop_coded 为 0）不产生作业，与解码探针一样。 */
static int ro_mpeg4_open(const RoSegment *seg, void **state, char *why, size_t cap)
{
    RoRawState *p;
    unsigned i;

    for (i = 0; i < (unsigned)VLM4_SEGMENT_COUNT; i++) {
        if (strcmp(seg->Name, k_vlm4_segments[i].Name) == 0) {
            if (!k_vlm4_segments[i].Es || k_vlm4_segments[i].EsBytes == 0) {
                ro_stream_why(why, cap, "%s: the MPEG-4 vector has no stream bytes", seg->Name);
                return -1;
            }
            p = calloc(1, sizeof(*p));
            if (!p) {
                ro_stream_why(why, cap, "%s: no memory for the packet state", seg->Name);
                return -1;
            }
            p->Data = k_vlm4_segments[i].Es;
            p->Size = k_vlm4_segments[i].EsBytes;
            *state = p;
            return 1;
        }
    }

    ro_stream_why(why, cap, "%s: no MPEG-4 vector of that name in the probe headers", seg->Name);
    return -1;
}

/* ---- JPEG：每张一包，包挂 MPP 缓冲 ---------------------------------------------------------------- */

/* 4096x4096 的图不在向量头里，按探针同一函数与同一参数（VpjSpliceBig，余量 4096 字节）
 * 在 Open 时拼出；长度与 CRC32 与向量头的两个常量核对，不符按工具错误处理。
 * 其余十张用向量头里的整份文件。包挂 MPP 缓冲在驱动循环里做（本文件不含 MPP 的头）。 */
#define RO_JPEG_BIG_NAME "jpeg-big-4096"

static int ro_jpeg_open(const RoSegment *seg, void **state, char *why, size_t cap)
{
    RoRawState *p;
    unsigned i;

    for (i = 0; i < (unsigned)VDVJ_DECODE_COUNT; i++) {
        if (strcmp(seg->Name, k_vdvj_decode[i].Name) == 0) {
            if (!k_vdvj_decode[i].Data || k_vdvj_decode[i].Bytes == 0) {
                ro_stream_why(why, cap, "%s: the JPEG vector has no stream bytes", seg->Name);
                return -1;
            }
            p = calloc(1, sizeof(*p));
            if (!p) {
                ro_stream_why(why, cap, "%s: no memory for the packet state", seg->Name);
                return -1;
            }
            p->Data = k_vdvj_decode[i].Data;
            p->Size = k_vdvj_decode[i].Bytes;
            *state = p;
            return 1;
        }
    }

    if (strcmp(seg->Name, RO_JPEG_BIG_NAME) == 0) {
        uint32_t room = VDVJ_BIG_BYTES + 4096u;
        uint32_t bytes = 0;
        uint8_t *big = malloc(room);
        char splice_why[256];
        uint32_t crc;

        if (!big) {
            ro_stream_why(why, cap, "%s: no memory for the %u-byte splice", seg->Name,
                          (unsigned)room);
            return -1;
        }
        if (!VpjSpliceBig(k_vdvj_tile, (uint32_t)sizeof(k_vdvj_tile), VDVJ_BIG_SIZE,
                          VDVJ_BIG_SIZE, big, room, &bytes, splice_why, sizeof(splice_why))) {
            ro_stream_why(why, cap, "%s: %s", seg->Name, splice_why);
            free(big);
            return -1;
        }
        crc = VpjCrc32(big, bytes);
        if (bytes != VDVJ_BIG_BYTES || crc != VDVJ_BIG_CRC32) {
            ro_stream_why(why, cap,
                          "%s: the splice is %u byte(s) with CRC32 0x%08X, the vector says %u and "
                          "0x%08X",
                          seg->Name, (unsigned)bytes, (unsigned)crc, (unsigned)VDVJ_BIG_BYTES,
                          (unsigned)VDVJ_BIG_CRC32);
            free(big);
            return -1;
        }
        p = calloc(1, sizeof(*p));
        if (!p) {
            ro_stream_why(why, cap, "%s: no memory for the packet state", seg->Name);
            free(big);
            return -1;
        }
        p->Data = big;
        p->Size = bytes;
        p->Owned = 1;
        *state = p;
        return 1;
    }

    ro_stream_why(why, cap, "%s: no JPEG vector of that name in the probe headers", seg->Name);
    return -1;
}

/* ---- 编码二十段的配置 ---------------------------------------------------------------------------- */

/* 编码探针的两张计划表（vencprobe_core.h 的 VpcSegmentPlan 与 VpcH265SegmentPlan）是段名与逐帧
 * 配置的唯一来源：探针与对照台从同一张计划表取同一组配置，两边不会各写一份而走样。H.264 七段
 * 在前、HEVC 六段居中，次序与编码探针 -dump 的次序相同；JPEG 三段与 ROI 四段在最后，不取那两张
 * 计划表（编码探针的 -jdump 与 -rdump 按段自己算计划行），逐帧配置写在下表。段表在第一次用到
 * 逐帧配置时填一次。 */
#define RO_ENC_JPEG_SEG_MAX 3
#define RO_ENC_ROI_SEG_MAX 4
#define RO_ENC_SEG_MAX (VPC_SEG_MAX + VPC_H265_SEG_MAX + RO_ENC_JPEG_SEG_MAX + RO_ENC_ROI_SEG_MAX)

static VPC_PLAN_SEGMENT g_ro_enc_plan[RO_ENC_SEG_MAX];
static RoEncFrame g_ro_enc_frames[RO_ENC_SEG_MAX][VPC_SEG_MAX_FRAMES];
static RoEncSegment k_ro_enc_segments[RO_ENC_SEG_MAX];
static int g_ro_enc_ready;

/* 把一处不比较的理由写在段上：入口打印 SKIP 行，比较器不计入 segments=。 */
#define RO_ENC_SKIP_INTRA \
    "mpp makes every intra frame an IDR frame (mpp_enc_refs.c), so the two non-IDR I " \
    "frames have no MPP counterpart"
/* HEVC 那一段的两帧非 IDR 帧内帧在探针里是 CRA：MPP 只编 IDR，没有对应的作业。 */
#define RO_ENC_SKIP_INTRA_HEVC \
    "mpp makes every intra frame an IDR frame (mpp_enc_refs.c), so the two CRA frames " \
    "have no MPP counterpart"

/* 编码段的描述：段表里的两类段同处一张表时，`tables-spec-wellformed` 要求每个单元与
 * 格式都有内存表规格（regoracle_tables.h），而编码段没有内存表，那两份文件不改。
 * 编码段因此放在这张单独的表里，各段一个 RoSegment，字段与解码段相同（H.264 与 HEVC 是
 * 单元 3、格式 0x100 或 0x101，JPEG 是单元 6、格式 0x402，都没有取包回调）；比较器按单元
 * 与格式取可写表，不需要它们在 k_ro_segments 里。 */
static RoSegment g_ro_enc_desc[RO_ENC_SEG_MAX];

/* JPEG 三段的配置，取自编码探针 -jdump 的三段（段名与 DUMP 行逐字相同）。
 *
 * 段名与尺寸：jpege_single_1920x1080 与 jpege_parts4_1920x1080 是同一张 1920×1080 的图，行距
 * 2,048、对齐高 1,088（探针的色度平面偏移 2,228,224 = 2,048 × 1,088）；jpege_small_1280x720
 * 是 1280×720、行距 1,280、对齐高 720（色度平面偏移 921,600）。行距与对齐高按探针的输入
 * 字节数给出，与 MPP 的 prep:hor_stride、prep:ver_stride 对应：MPP 的色度平面偏移按
 * hor_stride × ver_stride 算，两者不一致时两边比的是不同的图。
 *
 * 每帧作业数：MPP 在 RK3588 上把大于 1280×720 的图分给四个核（hal_jpege_vepu2_get_task 的分段
 * 条件：不大于 1280×720 才不分），1920×1080 的那两段一帧四个作业；1280×720 的一段一帧一个。
 * jpege_single_1920x1080 没有 MPP 的对应：同一尺寸在 RK3588 上必分段，它因此只登记配置、不比，
 * 由 SkipWhy 写原因。
 *
 * 质量 90 只进 JpegQuality：JPEG 的量化表由质量定（jpeg:q_factor），与尺寸、图样无关。 */
static const struct RoEncJpegPlan {
    const char *Name;
    int         Width;
    int         Height;
    int         HorStride;
    int         VerStride;
    int         Quality;
    int         JobsPerFrame;
    const char *SkipWhy;
} k_ro_enc_jpeg_plan[RO_ENC_JPEG_SEG_MAX] = {
    { "jpege_single_1920x1080", 1920, 1080, 2048, 1088, 90, 1,
      "mpp splits every picture larger than 1280x720 into four parts on rk3588 "
      "(hal_jpege_vepu2_get_task), so the undivided job has no MPP counterpart" },
    { "jpege_parts4_1920x1080", 1920, 1080, 2048, 1088, 90, 4, NULL },
    { "jpege_small_1280x720",   1280,  720, 1280,  720, 90, 1, NULL },
};

/* ROI 四段（H.264 与 HEVC 各一段相对、一段绝对）的配置，取自编码探针 -rdump 的四段（段名与
 * DUMP 行逐字相同）：
 *
 * - 尺寸与行距取自 high_1920x1080 与 hevc_1920x1080 的前两帧：1920×1080、行距 1920 × 1088，
 *   profile 与 level 也同这两段（H.264 High 40，HEVC Main 120），图样 A。两帧都是 IDR、P，
 *   帧 QP 30。
 * - 八个区的 QP 上下限是 10 与 51（QpMin、QpMax 两项）。探针在 VENC_ROI 的 AreaQpMin 与
 *   AreaQpMax 上写同样的两个数；这两项进 MPP 的 rc:qp_min 与 rc:qp_min_i（另两个上下限
 *   同理），QP 图的模式由 HAL 恒写 1。
 * - 帧 0 的矩形是 P（128、64、256×128，与 64 对齐），帧 1 的矩形是 Q（80、96、112×48，只与
 *   16 对齐）：HEVC 两侧对"整个 CTU 都调整"与"CTU 里只有一部分调整"的写法不同，两种各占
 *   一帧。相对段取值 −6（加在帧 QP 上），绝对段取值 22（块的最终 QP）。 */
static const struct RoEncRoiPlan {
    const char *Name;
    int         Coding;
    int         Format;
    int         Profile;
    int         Level;
    int         Mode;
    int         Qp;
    int         QpMin;
    int         QpMax;
    struct {
        int X;
        int Y;
        int W;
        int H;
        int Intra;
        int Value;
    } Frame[2];
} k_ro_enc_roi_plan[RO_ENC_ROI_SEG_MAX] = {
    { "roi_h264_rel_1920x1080", RO_CODING_AVC, 0x100, 100, 40, RO_ENC_ROI_REL, 30, 10, 51,
      { { 128, 64, 256, 128, 1, -6 }, { 80, 96, 112, 48, 0, -6 } } },
    { "roi_h264_abs_1920x1080", RO_CODING_AVC, 0x100, 100, 40, RO_ENC_ROI_ABS, 30, 10, 51,
      { { 128, 64, 256, 128, 1, 22 }, { 80, 96, 112, 48, 0, 22 } } },
    { "roi_hevc_rel_1920x1080", RO_CODING_HEVC, 0x101, 1, 120, RO_ENC_ROI_REL, 30, 10, 51,
      { { 128, 64, 256, 128, 1, -6 }, { 80, 96, 112, 48, 0, -6 } } },
    { "roi_hevc_abs_1920x1080", RO_CODING_HEVC, 0x101, 1, 120, RO_ENC_ROI_ABS, 30, 10, 51,
      { { 128, 64, 256, 128, 1, 22 }, { 80, 96, 112, 48, 0, 22 } } },
};

/* 行距：水平与垂直都把宽高向上取到 16 的倍数，与探针的输入字节数 行距 × 对齐高 × 1.5 相同。
 * H.264 七段的宽高本来就是 16 的倍数；HEVC 的 hevc_1918x1078 因此取 1,920 × 1,088。 */
static int ro_enc_stride16(int value)
{
    return (value + 15) & ~15;
}

/* HEVC 的 level：按 H.265 表 A.8 与 A.9 取能容纳编码尺寸、每秒 30 帧的最小一档，返回
 * general_level_idc（级数 × 30）。表照规范另写一份，不取库的表：编码探针不自己算 HEVC 的
 * level，它把库交出的参数集读回来（vencprobe_h265.h 的 `Want->LevelIdc = Ps->LevelIdc`），
 * 而库的判定就是这张表（编码库 venc_h265_ps.c 的 ps_levels 与 venc_h265_level_for_size：
 * 宽乘高不超过 MaxLumaPs、宽与高的平方各不超过 8 × MaxLumaPs、宽乘高乘帧率不超过
 * MaxLumaSr）。六段的读数与这张表一致：176×144 与 352×288 是 60、1280×720 是 93、
 * 1920×1080 与 1918×1078 是 120、4096×2304 是 180。 */
static int ro_enc_hevc_level_idc(int coded_w, int coded_h)
{
    static const struct {
        int       Idc;
        long long MaxLumaPs;
        long long MaxLumaSr;
    } k_levels[] = {
        {  30,     36864LL,     552960LL },
        {  60,    122880LL,    3686400LL },
        {  63,    245760LL,    7372800LL },
        {  90,    552960LL,   16588800LL },
        {  93,    983040LL,   33177600LL },
        { 120,   2228224LL,   66846720LL },
        { 123,   2228224LL,  133693440LL },
        { 150,   8912896LL,  267386880LL },
        { 153,   8912896LL,  534773760LL },
        { 156,   8912896LL, 1069547520LL },
        { 180,  35651584LL, 1069547520LL },
        { 183,  35651584LL, 2139095040LL },
        { 186,  35651584LL, 4278190080LL },
    };
    long long size = (long long)coded_w * (long long)coded_h;
    long long w2 = (long long)coded_w * (long long)coded_w;
    long long h2 = (long long)coded_h * (long long)coded_h;
    size_t i;

    for (i = 0; i < sizeof(k_levels) / sizeof(k_levels[0]); i++) {
        long long max_ps8 = k_levels[i].MaxLumaPs * 8LL;

        if (size <= k_levels[i].MaxLumaPs && w2 <= max_ps8 && h2 <= max_ps8 &&
            size * (long long)VPC_LEVEL_FPS <= k_levels[i].MaxLumaSr)
            return k_levels[i].Idc;
    }
    /* 超出最高一档：给最高档，取舍的合法性由宽高的检查保证。 */
    return k_levels[(sizeof(k_levels) / sizeof(k_levels[0])) - 1u].Idc;
}

void ro_enc_table_prepare(void)
{
    uint32_t i;
    uint32_t f;

    if (g_ro_enc_ready)
        return;
    g_ro_enc_ready = 1;

    if (VpcSegmentPlan(g_ro_enc_plan, VPC_SEG_MAX) != VPC_SEG_MAX)
        return;
    if (VpcH265SegmentPlan(&g_ro_enc_plan[VPC_SEG_MAX], VPC_H265_SEG_MAX) != VPC_H265_SEG_MAX)
        return;

    for (i = 0u; i < (uint32_t)(VPC_SEG_MAX + VPC_H265_SEG_MAX); i++) {
        const VPC_PLAN_SEGMENT *plan = &g_ro_enc_plan[i];
        RoEncSegment *seg = &k_ro_enc_segments[i];
        RoSegment *desc = &g_ro_enc_desc[i];
        int hevc = (i >= VPC_SEG_MAX) ? 1 : 0;

        seg->Name = plan->Name;
        seg->Coding = hevc ? RO_CODING_HEVC : RO_CODING_AVC;
        seg->Format = hevc ? 0x101 : 0x100;
        seg->Frames = (int)plan->FrameCount;
        /* 一帧一个作业：H.264 与 HEVC 的 HAL 每帧只送一份寄存器（HEVC 的 tile 列数在
         * 本阶段的六段上都是 1），JPEG 的分核另算，见下表。 */
        seg->JobsPerFrame = 1;
        seg->JpegQuality = 0;
        seg->Profile = (int)plan->Profile;
        seg->Pattern = (plan->Pattern == VPC_PATTERN_B) ? RO_ENC_PATTERN_B : RO_ENC_PATTERN_A;
        /* 熵编码与 8x8 变换按 profile 取，与探针的 VpcSyntaxExpect 同一规则。这两项、去块三项与
         * 参考帧数都是 H.264 的配置项，HEVC 一段不用，照同一规则填。 */
        seg->Cabac = (plan->Profile >= VPC_PROFILE_MAIN) ? 1 : 0;
        seg->Trans8x8 = (plan->Profile == VPC_PROFILE_HIGH) ? 1 : 0;
        seg->DeblockDisable = 0;
        seg->DeblockAlpha = 0;
        seg->DeblockBeta = 0;
        seg->RefNum = 1;
        seg->Frame = g_ro_enc_frames[i];
        seg->SkipWhy = (strcmp(plan->Name, "intra_352x288") == 0) ? RO_ENC_SKIP_INTRA
                       : (strcmp(plan->Name, "hevc_intra_352x288") == 0) ? RO_ENC_SKIP_INTRA_HEVC
                                                                       : NULL;

        desc->Name = plan->Name;
        desc->Coding = seg->Coding;
        desc->Unit = 3;
        desc->Format = seg->Format;
        desc->Split = 0;
        desc->CommitFrames = 0;
        desc->Open = NULL;
        desc->Next = NULL;
        desc->Close = NULL;

        for (f = 0u; f < plan->FrameCount && f < VPC_SEG_MAX_FRAMES; f++) {
            const VPC_PLAN_FRAME *src = &plan->Frame[f];
            RoEncFrame *dst = &g_ro_enc_frames[i][f];

            dst->Width = (int)src->Width;
            dst->Height = (int)src->Height;
            dst->HorStride = ro_enc_stride16((int)src->Width);
            dst->VerStride = ro_enc_stride16((int)src->Height);
            dst->Qp = (int)src->Qp;
            /* HEVC 的 level 按编码尺寸取（宽高各向上取到 8 的倍数：1918×1078 是 1920×1080），
             * H.264 按 H.264 表 A-1 取。 */
            dst->Level = hevc ? ro_enc_hevc_level_idc((dst->Width + 7) & ~7, (dst->Height + 7) & ~7)
                              : (int)VpcLevelIdc(src->Width, src->Height);
            dst->Intra = (src->FrameType != VPC_PLAN_P) ? 1 : 0;
        }
    }

    /* JPEG 三段：单元 6、格式 0x402，各一帧，帧内帧（JPEG 只有帧内编码）。QP 与 level 是
     * H.264 与 HEVC 的配置项，这里写 0、驱动不设。图样取 A：探针的 -jdump 不填像素，MPP
     * 一方仍要送一帧真实的输入，图样 A 让那一帧的取值确定。 */
    for (i = 0u; i < (uint32_t)RO_ENC_JPEG_SEG_MAX; i++) {
        const struct RoEncJpegPlan *plan = &k_ro_enc_jpeg_plan[i];
        uint32_t index = (uint32_t)(VPC_SEG_MAX + VPC_H265_SEG_MAX) + i;
        RoEncSegment *seg = &k_ro_enc_segments[index];
        RoSegment *desc = &g_ro_enc_desc[index];
        RoEncFrame *dst = &g_ro_enc_frames[index][0];

        seg->Name = plan->Name;
        seg->Coding = RO_CODING_MJPEG;
        seg->Format = 0x402;
        seg->Frames = 1;
        seg->JobsPerFrame = plan->JobsPerFrame;
        seg->JpegQuality = plan->Quality;
        seg->Profile = 0;
        seg->Pattern = RO_ENC_PATTERN_A;
        seg->Cabac = 0;
        seg->Trans8x8 = 0;
        seg->DeblockDisable = 0;
        seg->DeblockAlpha = 0;
        seg->DeblockBeta = 0;
        seg->RefNum = 0;
        seg->SkipWhy = plan->SkipWhy;
        seg->Frame = g_ro_enc_frames[index];

        dst->Width = plan->Width;
        dst->Height = plan->Height;
        dst->HorStride = plan->HorStride;
        dst->VerStride = plan->VerStride;
        dst->Qp = 0;
        dst->Level = 0;
        dst->Intra = 1;

        desc->Name = plan->Name;
        desc->Coding = seg->Coding;
        desc->Unit = 6;
        desc->Format = seg->Format;
        desc->Split = 0;
        desc->CommitFrames = 0;
        desc->Open = NULL;
        desc->Next = NULL;
        desc->Close = NULL;
    }

    /* ROI 四段：接在 JPEG 三段之后，单元 3、格式 0x100 或 0x101，各两帧。两帧的矩形与取值写在
     * 上表；这一段的其余配置照 high_1920x1080 与 hevc_1920x1080 的前两帧填（High 与 Main、
     * 图样 A、行距 1920 × 1,088），只有帧 QP 与四个上下限按 ROI 段给。 */
    for (i = 0u; i < (uint32_t)RO_ENC_ROI_SEG_MAX; i++) {
        const struct RoEncRoiPlan *plan = &k_ro_enc_roi_plan[i];
        uint32_t index = (uint32_t)(VPC_SEG_MAX + VPC_H265_SEG_MAX + RO_ENC_JPEG_SEG_MAX) + i;
        RoEncSegment *seg = &k_ro_enc_segments[index];
        RoSegment *desc = &g_ro_enc_desc[index];
        uint32_t f;

        seg->Name = plan->Name;
        seg->Coding = plan->Coding;
        seg->Format = plan->Format;
        seg->Frames = 2;
        seg->JobsPerFrame = 1;
        seg->JpegQuality = 0;
        seg->Profile = plan->Profile;
        seg->Pattern = RO_ENC_PATTERN_A;
        seg->Cabac = (plan->Profile >= (int)VPC_PROFILE_MAIN) ? 1 : 0;
        seg->Trans8x8 = (plan->Profile == (int)VPC_PROFILE_HIGH) ? 1 : 0;
        seg->DeblockDisable = 0;
        seg->DeblockAlpha = 0;
        seg->DeblockBeta = 0;
        seg->RefNum = 1;
        seg->RoiMode = plan->Mode;
        seg->RoiQpMin = plan->QpMin;
        seg->RoiQpMax = plan->QpMax;
        seg->SkipWhy = NULL;
        seg->Frame = g_ro_enc_frames[index];

        for (f = 0u; f < 2u; f++) {
            RoEncFrame *dst = &g_ro_enc_frames[index][f];

            dst->Width = 1920;
            dst->Height = 1080;
            dst->HorStride = 1920;
            dst->VerStride = 1088;
            dst->Qp = plan->Qp;
            dst->Level = plan->Level;
            dst->Intra = plan->Frame[f].Intra;
            dst->RoiX = plan->Frame[f].X;
            dst->RoiY = plan->Frame[f].Y;
            dst->RoiW = plan->Frame[f].W;
            dst->RoiH = plan->Frame[f].H;
            dst->RoiQp = plan->Frame[f].Value;
        }

        desc->Name = plan->Name;
        desc->Coding = seg->Coding;
        desc->Unit = 3;
        desc->Format = seg->Format;
        desc->Split = 0;
        desc->CommitFrames = 0;
        desc->Open = NULL;
        desc->Next = NULL;
        desc->Close = NULL;
    }
}

int ro_enc_fill_frame(const RoSegment *seg, int frame, void *dst, size_t size, char *why,
                      size_t cap)
{
    const RoEncSegment *enc = ro_enc_segment_of(seg);
    const RoEncFrame *f;
    size_t luma;
    size_t chroma;
    uint32_t pattern;

    if (!enc || !enc->Frame || !dst) {
        ro_stream_why(why, cap, "%s: no encode configuration for frame %d",
                      seg ? seg->Name : "?", frame);
        return 1;
    }
    if (frame < 0 || frame >= enc->Frames) {
        ro_stream_why(why, cap, "%s: frame %d is outside 0..%d", seg->Name, frame,
                      enc->Frames - 1);
        return 1;
    }

    f = &enc->Frame[frame];
    luma = (size_t)f->HorStride * (size_t)f->VerStride;
    chroma = luma / 2u;
    if (size < luma + chroma) {
        ro_stream_why(why, cap, "%s frame %d: the buffer has %lu byte(s), %lu needed",
                      seg->Name, frame, (unsigned long)size, (unsigned long)(luma + chroma));
        return 1;
    }

    pattern = (enc->Pattern == RO_ENC_PATTERN_B) ? VPC_PATTERN_B : VPC_PATTERN_A;
    VpcFillFrame(pattern, (uint32_t)f->Width, (uint32_t)f->Height, (uint32_t)frame, (uint8_t *)dst,
                 (size_t)f->HorStride, (uint8_t *)dst + luma, (size_t)f->HorStride);
    return 0;
}

/* 由段配置生成一帧要送进 MPP 的 QP 图区域。相对模式一个区域（段里登记的矩形，取值 −6）；
 * 绝对模式两个区域，先盖满全图的帧 QP、再段里登记的矩形（取值 22）。
 *
 * 绝对模式为什么要有盖满全图的那一个：本库在绝对模式下每一块都是有效的块 QP，矩形外取帧
 * QP，MPP 的矩形外是"不调整"（`gen_vepu580_roi_h264` 只写 cu_map 置起的块，其余保持 0），
 * 只加矩形时两边的配置块整张不同。MPP 按加入的次序逐块写、后加的盖住先加的
 * （`gen_vepu54x_roi` 的第二步：对每个区域逐块 `memcpy` 中间表），所以先加全图、后加矩形，
 * 矩形内的取值才不会被全图那一个盖回去。 */
int ro_enc_roi_regions(const RoEncSegment *enc, int frame, RoEncRoiRegion *out, int max,
                       char *why, size_t cap)
{
    const RoEncFrame *f;
    RoEncRoiRegion *rect;
    int need;
    int count = 0;

    if (!enc || !enc->Frame) {
        ro_stream_why(why, cap, "%s: no encode configuration to take a QP map from",
                      (enc && enc->Name) ? enc->Name : "?");
        return -1;
    }
    if (enc->RoiMode == RO_ENC_ROI_NONE) {
        ro_stream_why(why, cap, "%s: the segment carries no QP map (mode %d)", enc->Name,
                      enc->RoiMode);
        return -1;
    }
    if (frame < 0 || frame >= enc->Frames) {
        ro_stream_why(why, cap, "%s: frame %d is outside 0..%d", enc->Name, frame,
                      enc->Frames - 1);
        return -1;
    }

    f = &enc->Frame[frame];
    if (f->RoiW <= 0 || f->RoiH <= 0 || f->RoiX < 0 || f->RoiY < 0 ||
        f->RoiX + f->RoiW > f->Width || f->RoiY + f->RoiH > f->Height) {
        ro_stream_why(why, cap, "%s frame %d: the rectangle %d,%d %dx%d is not inside %dx%d",
                      enc->Name, frame, f->RoiX, f->RoiY, f->RoiW, f->RoiH, f->Width, f->Height);
        return -1;
    }
    if (enc->RoiMode == RO_ENC_ROI_ABS) {
        if (f->RoiQp < 0 || f->RoiQp > 51) {
            ro_stream_why(why, cap, "%s frame %d: absolute QP %d is outside 0..51", enc->Name,
                          frame, f->RoiQp);
            return -1;
        }
        need = 2;
    } else {
        if (f->RoiQp < -51 || f->RoiQp > 51) {
            ro_stream_why(why, cap, "%s frame %d: relative QP %d is outside -51..51", enc->Name,
                          frame, f->RoiQp);
            return -1;
        }
        need = 1;
    }
    if (!out || max < need) {
        ro_stream_why(why, cap, "%s frame %d: room for %d region(s), %d needed", enc->Name, frame,
                      max, need);
        return -1;
    }

    if (enc->RoiMode == RO_ENC_ROI_ABS) {
        RoEncRoiRegion *fill = &out[count++];

        fill->X = 0;
        fill->Y = 0;
        fill->W = f->Width;
        fill->H = f->Height;
        fill->ForceIntra = 0;
        fill->QpMode = 1;
        fill->QpVal = f->Qp;
    }

    rect = &out[count++];
    rect->X = f->RoiX;
    rect->Y = f->RoiY;
    rect->W = f->RoiW;
    rect->H = f->RoiH;
    rect->ForceIntra = 0;
    rect->QpMode = (enc->RoiMode == RO_ENC_ROI_ABS) ? 1 : 0;
    rect->QpVal = f->RoiQp;
    return count;
}

/* 按段名取编码段的配置。段表的两类段同处一张表，编码段没有取包回调、也没有别的字段
 * 能与"本版本没有取包实现"的段区分，因此这一类由编码表的二十个段名判定。查表要求先把
 * 逐帧配置填好（ro_enc_table_prepare），否则返回的配置里没有帧。 */
const RoEncSegment *ro_enc_segment_of(const RoSegment *seg)
{
    const RoEncSegment *enc;
    unsigned i;

    if (!seg || !seg->Name)
        return NULL;
    ro_enc_table_prepare();
    for (i = 0; i < RO_ENC_SEG_MAX; i++) {
        enc = &k_ro_enc_segments[i];
        if (enc->Name && strcmp(enc->Name, seg->Name) == 0)
            return enc;
    }
    return NULL;
}

int ro_enc_segment_count(void)
{
    ro_enc_table_prepare();
    return (int)RO_ENC_SEG_MAX;
}

const RoSegment *ro_enc_segment_at(int index)
{
    ro_enc_table_prepare();
    if (index < 0 || index >= (int)RO_ENC_SEG_MAX)
        return NULL;
    return &g_ro_enc_desc[index];
}

int ro_enc_segment_find(const char *name)
{
    int i;

    if (!name)
        return -1;
    ro_enc_table_prepare();
    for (i = 0; i < (int)RO_ENC_SEG_MAX; i++) {
        if (k_ro_enc_segments[i].Name && strcmp(k_ro_enc_segments[i].Name, name) == 0)
            return i;
    }
    return -1;
}

/* 两类段按名字查一次：解码段返回段表里的那一项，编码段返回编码表里的那一项。 */
const RoSegment *ro_segment_lookup(const char *name)
{
    int index = ro_segment_find(name);

    if (index >= 0)
        return &k_ro_segments[index];
    index = ro_enc_segment_find(name);
    return (index >= 0) ? ro_enc_segment_at(index) : NULL;
}

/* ---- 段表 ---------------------------------------------------------------------------------------- */

const RoSegment k_ro_segments[] = {
    { "pcm-176x144", RO_CODING_AVC, 1, 1, 1, 2,
      ro_pcm_176_open, ro_raw_next, ro_raw_close },
    { "pcm-1920x1080", RO_CODING_AVC, 1, 1, 1, 2,
      ro_pcm_1080_open, ro_raw_next, ro_raw_close },
    { "h264-baseline", RO_CODING_AVC, 1, 1, 1, 3,
      ro_h264_open, ro_raw_next, ro_raw_close },
    { "h264-main", RO_CODING_AVC, 1, 1, 1, 3,
      ro_h264_open, ro_raw_next, ro_raw_close },
    { "h264-high", RO_CODING_AVC, 1, 1, 1, 3,
      ro_h264_open, ro_raw_next, ro_raw_close },
    { "h264-main-b", RO_CODING_AVC, 1, 1, 1, 4,
      ro_h264_open, ro_raw_next, ro_raw_close },
    { "vp9-conf-lf-deltas", RO_CODING_VP9, 1, 2, 0, 32,
      ro_vp9_open, ro_vp9_next, ro_vp9_close },
    { "vp9-conf-size-66x66", RO_CODING_VP9, 1, 2, 0, 11,
      ro_vp9_open, ro_vp9_next, ro_vp9_close },
    { "vp9-conf-10bit-yuv420", RO_CODING_VP9, 1, 2, 0, 11,
      ro_vp9_open, ro_vp9_next, ro_vp9_close },
    { "hevc-main-320x240", RO_CODING_HEVC, 1, 0, 1, 8,
      ro_hevc_open, ro_raw_next, ro_raw_close },
    { "hevc-main-1280x720", RO_CODING_HEVC, 1, 0, 1, 8,
      ro_hevc_open, ro_raw_next, ro_raw_close },
    { "hevc-main10-320x240", RO_CODING_HEVC, 1, 0, 1, 6,
      ro_hevc_open, ro_raw_next, ro_raw_close },
    { "av1-1-b8-01-size-66x66", RO_CODING_AV1, 2, 17, 0, 2,
      ro_av1_open, ro_av1_next, ro_av1_close },
    { "av1-1-b8-01-size-196x196", RO_CODING_AV1, 2, 17, 0, 2,
      ro_av1_open, ro_av1_next, ro_av1_close },
    { "av1-1-b8-04-cdfupdate", RO_CODING_AV1, 2, 17, 0, 2,
      ro_av1_open, ro_av1_next, ro_av1_close },
    { "av1-1-b8-06-mfmv", RO_CODING_AV1, 2, 17, 0, 4,
      ro_av1_open, ro_av1_next, ro_av1_close },
    { "av1-1-b8-23-film_grain-50", RO_CODING_AV1, 2, 17, 0, 11,
      ro_av1_open, ro_av1_next, ro_av1_close },
    { "av1-1-b10-00-quantizer-40", RO_CODING_AV1, 2, 17, 0, 2,
      ro_av1_open, ro_av1_next, ro_av1_close },
    { "av1-1-b10-23-film_grain-50", RO_CODING_AV1, 2, 17, 0, 11,
      ro_av1_open, ro_av1_next, ro_av1_close },
    { "av1-1-b8-16-intra_only-intrabc-extreme-dv", RO_CODING_AV1, 2, 17, 0, 2,
      ro_av1_open, ro_av1_next, ro_av1_close },
    /* MPEG-1/2 的九次运行里的七次（其余两次是 MPEG-4 的两段，不在这里）：格式号
     * 0x205 是 MPEG-2、0x206 是 MPEG-1，取 RKG_VID_SUB_FMT_*；`-both` 两次运行的
     * 格式号按写表 0x0D4 的低 4 位取实测值（matrixbench-both 为 5、zelda-both 为 6）。 */
    { "mpeg2-matrixbench", RO_CODING_MPEG2, 4, 0x205, 1, 10,
      ro_mpeg_open, ro_raw_next, ro_raw_close },
    { "mpeg2-sony-ct3", RO_CODING_MPEG2, 4, 0x205, 1, 10,
      ro_mpeg_open, ro_raw_next, ro_raw_close }, /* MPP 只起 4 个作业：见下面的声明与原因 */
    { "mpeg2-field", RO_CODING_MPEG2, 4, 0x205, 1, 8,
      ro_mpeg_open, ro_raw_next, ro_raw_close },
    { "mpeg2-matrixbench-both", RO_CODING_MPEG2, 4, 0x205, 1, 10,
      ro_mpeg_open, ro_raw_next, ro_raw_close },
    { "mpeg1-zelda", RO_CODING_MPEG2, 4, 0x206, 1, 10,
      ro_mpeg_open, ro_raw_next, ro_raw_close },
    { "mpeg1-japad", RO_CODING_MPEG2, 4, 0x206, 1, 10,
      ro_mpeg_open, ro_raw_next, ro_raw_close },
    { "mpeg1-zelda-both", RO_CODING_MPEG2, 4, 0x206, 1, 10,
      ro_mpeg_open, ro_raw_next, ro_raw_close },
    /* MPEG-4 Part 2 的两段：整段一包、分帧模式。格式号 0x201 取 RKG_VID_SUB_FMT_MPEG4；
     * mpeg4-packed 的 15 个 VOP 里三个是 N-VOP，不起作业，提交帧数是 12。 */
    { "mpeg4-demo", RO_CODING_MPEG4, 4, 0x201, 1, 4,
      ro_mpeg4_open, ro_raw_next, ro_raw_close },
    { "mpeg4-packed", RO_CODING_MPEG4, 4, 0x201, 1, 12,
      ro_mpeg4_open, ro_raw_next, ro_raw_close },
    /* VP8 的 18 段：每帧一包、不分帧（隐藏帧也一包）。格式号 0x20A 取
     * RKG_VID_SUB_FMT_VP8；008 只有 2 帧，其余各 10 帧。 */
    { "vp8-comprehensive-001", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-002", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-003", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-004", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-005", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-006", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-007", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-008", RO_CODING_VP8, 4, 0x20A, 0, 2,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-009", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-010", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-011", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-012", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-013", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-014", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-015", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-016", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-017", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    { "vp8-comprehensive-018", RO_CODING_VP8, 4, 0x20A, 0, 10,
      ro_vp8_open, ro_vp8_next, ro_vp8_close },
    /* JPEG 的 11 张：每张一包、不分帧，单元 5 的格式号 0x300 取 RKG_VID_SUB_FMT_JPEG。
     * 次序同 -dump（向量头的十张，拼图在最后）；包挂 MPP 缓冲由驱动循环按编码判定。 */
    { "jpeg-testorig", RO_CODING_MJPEG, 5, 0x300, 0, 1,
      ro_jpeg_open, ro_raw_next, ro_raw_close },
    { "jpeg-ticket267", RO_CODING_MJPEG, 5, 0x300, 0, 1,
      ro_jpeg_open, ro_raw_next, ro_raw_close },
    { "jpeg-image-small", RO_CODING_MJPEG, 5, 0x300, 0, 1,
      ro_jpeg_open, ro_raw_next, ro_raw_close },
    { "jpeg-mjpeg-field", RO_CODING_MJPEG, 5, 0x300, 0, 1,
      ro_jpeg_open, ro_raw_next, ro_raw_close },
    { "jpeg-landscape5", RO_CODING_MJPEG, 5, 0x300, 0, 1,
      ro_jpeg_open, ro_raw_next, ro_raw_close },
    { "jpeg-20242", RO_CODING_MJPEG, 5, 0x300, 0, 1,
      ro_jpeg_open, ro_raw_next, ro_raw_close },
    { "jpeg-ycbcr444", RO_CODING_MJPEG, 5, 0x300, 0, 1,
      ro_jpeg_open, ro_raw_next, ro_raw_close },
    { "jpeg-ycbcr420-dri4", RO_CODING_MJPEG, 5, 0x300, 0, 1,
      ro_jpeg_open, ro_raw_next, ro_raw_close },
    { "jpeg-gray", RO_CODING_MJPEG, 5, 0x300, 0, 1,
      ro_jpeg_open, ro_raw_next, ro_raw_close },
    { "jpeg-crtab0", RO_CODING_MJPEG, 5, 0x300, 0, 1,
      ro_jpeg_open, ro_raw_next, ro_raw_close },
    { "jpeg-big-4096", RO_CODING_MJPEG, 5, 0x300, 0, 1,
      ro_jpeg_open, ro_raw_next, ro_raw_close },
};

const int k_ro_segment_count = (int)(sizeof(k_ro_segments) / sizeof(k_ro_segments[0]));

/* ---- 按段声明的 MPP 期望 ------------------------------------------------------------------------ */

/* MPP 的 m2v 解析器不读码流里的 top_field_first：结构不是帧时把该位读掉不用，按
 * top_first_cnt/bottom_first_cnt 推场序，两者相等时取"顶场在前"
 * （mpp/codec/dec/m2v/m2vd_parser.c:792-808）；第一场/第二场的判定用这个推出来的值
 * （同文件 1151-1159、1317-1329）。mpeg2-sony-ct3 的码流第一对场图是顶场在前、后两对
 * 是底场在前（前三对的 picture_structure 依次为 1/2、2/1、2/1），MPP 在第一幅底场
 * 上推成"顶场在前"，把该幅判成第二场，没有前一场的帧槽时报 "frame alloc failed,
 * need reset"，随后到下一幅 I 图之前的 6 幅都不起作业。因此这一段只起 4 个作业，
 * 对应解码探针的第 0～3 幅（写表流长见下）。这一段是 MPP 的已知限制，不由本程序判
 * 其余 6 幅，见 docs/video/testing/reg-oracle/design.md 的"已知限制"一节。
 *
 * 声明里的流长是 MPP 的 4 个作业写出的 sw51（0x0CC）低 24 位：16445、15602、18895、
 * 16500。解码探针同一批图像是 16440、15596、18888、16493（vdecprobe -dump 的
 * bytes=），两者差在解析器各自把片头算到哪一位；探针的值只用于文档说明对应关系，
 * 不在这里断言。MPP 流长与解码探针的 Pics 表不是同一量，不能从 Pics[].Bytes 现算：
 * 换向量时这四个数由生成脚本按同一 MPP 测量重算。其余六次的运行不再声明：它们的
 * 作业数等于提交帧数。 */
static const uint32_t k_ro_sony_ct3_lens[4] = { 16445u, 15602u, 18895u, 16500u };

/* mpeg4-demo 的 VOL 写 vop_time_increment_resolution = 5（时间增量应占 3 位），而它
 * 的 VOP 头里的时间增量实占 15 位：解码探针照参照解码器的做法在标记位不是 1 时按码流
 * 重推位数，MPP 的 mpg4d 解析器不重推，按 3 位读。多出来的 12 位把 VOP 头后面的字段
 * 全部移了位，第 0 个 I-VOP 的 vop_coded 因此读成 0（mpg4d_parser.c:849-854），被判
 * 成 N-VOP 丢掉；I 图从未出现，found_i_vop 不再置起（mpg4d_parser.c:1339-1343），
 * 后面三个 P-VOP 也不产生任务。这一段 MPP 起 0 个作业，4 帧的写表在解码探针一侧
 * （见 docs/video/testing/reg-oracle/design.md 的"已知限制"一节）。作业数按段声明为 0，
 * 实际不是 0 即工具错误；没有逐作业的流长可断言，StreamLens 为 NULL。 */

/* mpeg2-field 与 mpeg2-sony-ct3 是同一条已知限制：8 幅全是场图，第 0 幅是顶场在前的
 * I 场图，之后三对场图各换一次场序，MPP 按两个计数推场序，在第一对之后把下一幅底场判
 * 成第二场，报 "frame alloc failed, need reset"，段尾没有 I 图可复位，8 幅里只起 4 个
 * 作业。这 4 个作业与解码探针的第 0～3 幅一一对应：sw57（0x0E4）逐作业与探针的同序号
 * 写表相同，只差启动位与场序位这两处已登记的差异。流长写 MPP 侧的 sw51（0x0CC）低
 * 24 位：2240、211、210、210；探针同一批四幅是 2234、209、208、208，差在解析器各自
 * 把片头算到哪一位，只用于说明对应关系，不作断言。 */
static const uint32_t k_ro_mpeg2_field_lens[4] = { 2240u, 211u, 210u, 210u };

static const struct RoExpectEntry {
    const char             *Name;
    const RoSegmentExpect   Expect;
} k_ro_segment_expects[] = {
    { "mpeg2-sony-ct3", { 4, k_ro_sony_ct3_lens, 4 } },
    { "mpeg2-field",    { 4, k_ro_mpeg2_field_lens, 4 } },
    { "mpeg4-demo",     { 0, NULL, 0 } },
};

const RoSegmentExpect *ro_segment_expect(const RoSegment *seg)
{
    unsigned i;

    if (!seg)
        return NULL;
    for (i = 0; i < (unsigned)(sizeof(k_ro_segment_expects) / sizeof(k_ro_segment_expects[0])); i++) {
        if (strcmp(seg->Name, k_ro_segment_expects[i].Name) == 0)
            return &k_ro_segment_expects[i].Expect;
    }
    return NULL;
}

int ro_segment_find(const char *name)
{
    int i;

    for (i = 0; i < k_ro_segment_count; i++) {
        if (strcmp(name, k_ro_segments[i].Name) == 0)
            return i;
    }
    return -1;
}

int ro_seg_reg_is_address(const RoSegment *seg, uint32_t offset)
{
    const RKG_VID_VALID_UNIT *unit;

    if (!seg)
        return 0;

    unit = RkgVidValidUnitOf((uint32_t)seg->Unit);
    if (!unit || !unit->Address)
        return 0;

    return unit->Address((uint32_t)seg->Format, offset) ? 1 : 0;
}

/* ---- 磁盘上的码流（-file 与 -codec） ------------------------------------------------------------ */

/* 自测读磁盘上的一致性码流，根目录是 ext-src（维护者本机放第三方参考资料的目录，不随仓库发布，
 * 见 docs/external/ext-src.md）：取环境变量 RK3588GPU_EXT_SRC，没设时是 ..\ext-src（在仓库根运行时
 * 即仓库旁边的 ext-src）。文件缺失时该项记失败并写出路径，不跳过。 */
static const char *ro_conf_root(void)
{
    const char *root = getenv("RK3588GPU_EXT_SRC");

    return (root && root[0]) ? root : "..\\ext-src";
}

/* 容器按内容认，与一致性码流运行器的判定相同，不看扩展名。 */
#define RO_CONTAINER_NONE   0
#define RO_CONTAINER_ANNEXB 1
#define RO_CONTAINER_IVF    2
#define RO_CONTAINER_WEBM   3

static int ro_file_sniff(const uint8_t *data, size_t bytes)
{
    size_t i;

    if (bytes >= 4u && memcmp(data, "DKIF", 4) == 0)
        return RO_CONTAINER_IVF;
    if (bytes >= 4u && data[0] == 0x1Au && data[1] == 0x45u && data[2] == 0xDFu &&
        data[3] == 0xA3u)
        return RO_CONTAINER_WEBM;
    for (i = 0; i + 3u <= bytes && i < 64u; i++) {
        if (data[i] == 0u && data[i + 1u] == 0u && data[i + 2u] == 1u)
            return RO_CONTAINER_ANNEXB;
    }
    return RO_CONTAINER_NONE;
}

/* 小端的 32 位整数：IVF 的帧头长度。 */
static uint32_t ro_file_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static const char *ro_file_codec_name(int coding)
{
    switch (coding) {
    case RO_CODING_AVC:
        return "h264";
    case RO_CODING_HEVC:
        return "hevc";
    case RO_CODING_VP9:
        return "vp9";
    case RO_CODING_AV1:
        return "av1";
    default:
        return "?";
    }
}

/* -codec 的四种取值到编码号、单元号与格式号；不是四者之一时返回 0。 */
static int ro_file_codec_fields(int codec, int *coding, int *unit, int *format)
{
    switch (codec) {
    case RO_FILE_H264:
        *coding = RO_CODING_AVC;
        *unit = 1;
        *format = 1;
        return 1;
    case RO_FILE_HEVC:
        *coding = RO_CODING_HEVC;
        *unit = 1;
        *format = 0;
        return 1;
    case RO_FILE_VP9:
        *coding = RO_CODING_VP9;
        *unit = 1;
        *format = 2;
        return 1;
    case RO_FILE_AV1:
        *coding = RO_CODING_AV1;
        *unit = 2;
        *format = 17;
        return 1;
    default:
        return 0;
    }
}

/* 一次打开的状态：整份文件的字节、按容器建的帧表与下一包的序号。IVF 与 Annex B 的
 * 帧表是载荷在 Data 里的偏移与长度；WebM 用拆包器给出的帧指针与长度。 */
typedef struct RoFileState {
    uint8_t  *Data;
    size_t    Bytes;
    int       Container;
    size_t   *Offsets;
    uint32_t *Lengths;
    uint32_t  Count;
    uint32_t  Index;
    VDV_WEBM  Webm;
} RoFileState;

/* 取回动态段的结构：Seg 是第一个成员，取包回调只收到 &Seg。三个回调只由
 * ro_file_segment_init 挂到段上，因此这个指针总能反推回整块结构。 */
static RoFileSegment *ro_file_of(const RoSegment *seg)
{
    return (RoFileSegment *)(void *)seg;
}

static void ro_file_state_free(RoFileState *p)
{
    if (!p)
        return;
    VdwWebmFree(&p->Webm);
    free(p->Offsets);
    free(p->Lengths);
    free(p->Data);
    free(p);
}

/* IVF 的帧表：文件头的 HeaderBytes 之后每帧 12 字节帧头（4 字节小端载荷长度、8 字节
 * 时间戳），读到文件末尾为止。文件头里的帧数不可信（下载件里都写 1），因此不读它。
 * 返回 0 = 成功；1 = 失败，Why 写帧号与两个字节数。 */
static int ro_file_ivf_frames(RoFileState *p, char *why, size_t cap)
{
    size_t pos;
    uint32_t count = 0;
    uint32_t i;

    pos = (size_t)p->Data[6] | ((size_t)p->Data[7] << 8);
    if (pos < 32u || pos > p->Bytes) {
        ro_stream_why(why, cap, "the ivf file header claims %lu header byte(s) of %lu",
                      (unsigned long)pos, (unsigned long)p->Bytes);
        return 1;
    }

    for (;;) {
        uint32_t size;

        if (pos == p->Bytes)
            break;
        if (p->Bytes - pos < 12u) {
            ro_stream_why(why, cap, "ivf frame %u: the 12-byte frame header needs %lu byte(s)",
                          (unsigned)count, (unsigned long)(p->Bytes - pos));
            return 1;
        }
        size = ro_file_le32(p->Data + pos);
        if ((size_t)size + 12u > p->Bytes - pos) {
            ro_stream_why(why, cap,
                          "ivf frame %u: a payload of %u byte(s) needs %lu, only %lu left",
                          (unsigned)count, (unsigned)size, (unsigned long)((size_t)size + 12u),
                          (unsigned long)(p->Bytes - pos));
            return 1;
        }
        count++;
        pos += 12u + (size_t)size;
    }

    if (count == 0) {
        ro_stream_why(why, cap, "the ivf container has no frame");
        return 1;
    }
    p->Offsets = (size_t *)malloc((size_t)count * sizeof(*p->Offsets));
    p->Lengths = (uint32_t *)malloc((size_t)count * sizeof(*p->Lengths));
    if (!p->Offsets || !p->Lengths) {
        ro_stream_why(why, cap, "no memory for %u ivf frame(s)", (unsigned)count);
        return 1;
    }
    pos = (size_t)p->Data[6] | ((size_t)p->Data[7] << 8);
    for (i = 0; i < count; i++) {
        uint32_t size = ro_file_le32(p->Data + pos);

        p->Offsets[i] = pos + 12u;
        p->Lengths[i] = size;
        pos += 12u + (size_t)size;
    }
    p->Count = count;
    return 0;
}

static int ro_file_open(const RoSegment *seg, void **state, char *why, size_t cap)
{
    RoFileSegment *fs = ro_file_of(seg);
    RoFileState *p;
    FILE *fp;
    long length;
    int container;

    *state = NULL;

    fp = fopen(fs->Path, "rb");
    if (!fp) {
        ro_stream_why(why, cap, "%s: cannot open the file: %s", fs->Path, strerror(errno));
        return -1;
    }
    if (fseek(fp, 0, SEEK_END) != 0 || (length = ftell(fp)) < 0) {
        ro_stream_why(why, cap, "%s: cannot measure the file: %s", fs->Path, strerror(errno));
        fclose(fp);
        return -1;
    }
    if (length == 0) {
        ro_stream_why(why, cap, "%s: the file is empty", fs->Path);
        fclose(fp);
        return -1;
    }

    p = (RoFileState *)calloc(1, sizeof(*p));
    if (!p) {
        ro_stream_why(why, cap, "%s: no memory for the file state", fs->Path);
        fclose(fp);
        return -1;
    }
    p->Bytes = (size_t)length;
    p->Data = (uint8_t *)malloc(p->Bytes);
    if (!p->Data) {
        ro_stream_why(why, cap, "%s: no memory for %lu byte(s)", fs->Path,
                      (unsigned long)p->Bytes);
        ro_file_state_free(p);
        fclose(fp);
        return -1;
    }
    if (fseek(fp, 0, SEEK_SET) != 0 ||
        fread(p->Data, 1, p->Bytes, fp) != p->Bytes) {
        ro_stream_why(why, cap, "%s: cannot read %lu byte(s): %s", fs->Path,
                      (unsigned long)p->Bytes, strerror(errno));
        ro_file_state_free(p);
        fclose(fp);
        return -1;
    }
    fclose(fp);

    container = ro_file_sniff(p->Data, p->Bytes);
    p->Container = container;

    if (container == RO_CONTAINER_IVF) {
        char tag[5];

        if (p->Bytes < 32u) {
            ro_stream_why(why, cap, "%s: the ivf file is %lu byte(s), less than its 32-byte header",
                          fs->Path, (unsigned long)p->Bytes);
            goto FAIL;
        }
        memcpy(tag, p->Data + 8, 4);
        tag[4] = '\0';
        if (seg->Coding != RO_CODING_VP9 && seg->Coding != RO_CODING_AV1) {
            ro_stream_why(why, cap,
                          "%s: the file is ivf with fourcc \"%s\", but %s needs the annex b "
                          "container", fs->Path, tag, ro_file_codec_name(seg->Coding));
            goto FAIL;
        }
        if (memcmp(p->Data + 8, seg->Coding == RO_CODING_VP9 ? "VP90" : "AV01", 4) != 0) {
            ro_stream_why(why, cap, "%s: the file is ivf with fourcc \"%s\", but %s needs "
                          "fourcc \"%s\"", fs->Path, tag, ro_file_codec_name(seg->Coding),
                          seg->Coding == RO_CODING_VP9 ? "VP90" : "AV01");
            goto FAIL;
        }
        if (ro_file_ivf_frames(p, why, cap))
            goto FAIL;
    } else if (container == RO_CONTAINER_WEBM) {
        if (seg->Coding != RO_CODING_VP9) {
            ro_stream_why(why, cap, "%s: the file is webm, which %s cannot use (only vp9 does)",
                          fs->Path, ro_file_codec_name(seg->Coding));
            goto FAIL;
        }
        /* 拆包器失败时自己写一行原因（前缀是段名）并释放它自己的表。文件字节由调用方
         * 交进去，拆出的帧指向这块缓冲。 */
        p->Webm.Data = p->Data;
        p->Webm.Bytes = p->Bytes;
        if (!VdwWebmParse(&p->Webm, fs->Name)) {
            ro_stream_why(why, cap, "%s: the webm demux failed (codec vp9)", fs->Path);
            goto FAIL;
        }
        if (p->Webm.FrameCount == 0) {
            ro_stream_why(why, cap, "%s: the webm container has no block of the video track",
                          fs->Path);
            goto FAIL;
        }
        p->Count = p->Webm.FrameCount;
    } else if (container == RO_CONTAINER_ANNEXB) {
        if (seg->Coding != RO_CODING_AVC && seg->Coding != RO_CODING_HEVC) {
            ro_stream_why(why, cap, "%s: the file is annex b, which %s cannot use (only h264 and "
                          "hevc do)", fs->Path, ro_file_codec_name(seg->Coding));
            goto FAIL;
        }
        if (p->Bytes > 0xFFFFFFFFu) {
            ro_stream_why(why, cap, "%s: %lu byte(s) do not fit one packet", fs->Path,
                          (unsigned long)p->Bytes);
            goto FAIL;
        }
        p->Offsets = (size_t *)malloc(sizeof(*p->Offsets));
        p->Lengths = (uint32_t *)malloc(sizeof(*p->Lengths));
        if (!p->Offsets || !p->Lengths) {
            ro_stream_why(why, cap, "%s: no memory for the frame table", fs->Path);
            goto FAIL;
        }
        p->Offsets[0] = 0u;
        p->Lengths[0] = (uint32_t)p->Bytes;
        p->Count = 1;
    } else {
        ro_stream_why(why, cap,
                      "%s: the file is neither annex b nor ivf nor webm (codec %s)",
                      fs->Path, ro_file_codec_name(seg->Coding));
        goto FAIL;
    }

    *state = p;
    return 1;

FAIL:
    ro_file_state_free(p);
    return -1;
}

static int ro_file_next(void *state, const uint8_t **data, size_t *size, char *why, size_t cap)
{
    RoFileState *p = (RoFileState *)state;

    (void)why;
    (void)cap;

    if (!p)
        return -1;
    if (p->Index >= p->Count)
        return 0;

    if (p->Container == RO_CONTAINER_WEBM) {
        *data = p->Webm.Frame[p->Index];
        *size = (size_t)p->Webm.FrameBytes[p->Index];
    } else {
        *data = p->Data + p->Offsets[p->Index];
        *size = (size_t)p->Lengths[p->Index];
    }
    p->Index++;
    return 1;
}

static void ro_file_close(void *state)
{
    ro_file_state_free((RoFileState *)state);
}

int ro_file_segment_init(RoFileSegment *seg, const char *path, int codec, char *why, size_t cap)
{
    const char *base;
    const char *dot;
    const char *p;
    size_t len;
    int coding = 0;
    int unit = 0;
    int format = 0;
    FILE *fp;

    if (!seg || !path || !*path) {
        ro_stream_why(why, cap, "the -file path is empty");
        return 1;
    }
    len = strlen(path);
    if (len >= sizeof(seg->Path)) {
        ro_stream_why(why, cap, "%s: the path is %lu byte(s), the limit is %lu", path,
                      (unsigned long)len, (unsigned long)(sizeof(seg->Path) - 1u));
        return 1;
    }
    if (!ro_file_codec_fields(codec, &coding, &unit, &format)) {
        ro_stream_why(why, cap, "codec %d is not one of the four -codec values", codec);
        return 1;
    }

    base = path;
    for (p = path; *p; p++) {
        if (*p == '\\' || *p == '/')
            base = p + 1;
    }
    if (!*base) {
        ro_stream_why(why, cap, "%s: the path names no file", path);
        return 1;
    }
    dot = strrchr(base, '.');
    len = dot ? (size_t)(dot - base) : strlen(base);
    if (len == 0u || len >= sizeof(seg->Name)) {
        ro_stream_why(why, cap, "%s: the file name gives a %lu-byte segment name, the limit is %lu",
                      path, (unsigned long)len, (unsigned long)(sizeof(seg->Name) - 1u));
        return 1;
    }

    memset(seg, 0, sizeof(*seg));
    memcpy(seg->Name, base, len);
    seg->Name[len] = '\0';
    memcpy(seg->Path, path, strlen(path) + 1u);

    seg->Seg.Name = seg->Name;
    seg->Seg.Coding = coding;
    seg->Seg.Unit = unit;
    seg->Seg.Format = format;
    seg->Seg.CommitFrames = 0;
    seg->Seg.Open = ro_file_open;
    seg->Seg.Next = ro_file_next;
    seg->Seg.Close = ro_file_close;

    /* 分包方式由容器决定：Annex B 整份一包、分帧模式；IVF 与 WebM 每包一帧或一块。
     * 这里只读文件头前 64 字节嗅探。读不到时不判错：Open 会用 errno 写出原因，那时
     * 这个值用不上。 */
    seg->Seg.Split = 1;
    fp = fopen(path, "rb");
    if (fp) {
        uint8_t head[64];
        size_t got = fread(head, 1, sizeof(head), fp);
        int container;

        fclose(fp);
        container = ro_file_sniff(head, got);
        if (container == RO_CONTAINER_IVF || container == RO_CONTAINER_WEBM)
            seg->Seg.Split = 0;
    }
    return 0;
}

/* ---- 自测 ---------------------------------------------------------------------------------------- */

/* H.264 七段的期望，逐帧取自 seg_table.out.txt（编码探针 -dump 的配置行汇总）。每段按
 * "拍"给：同一拍里尺寸与 QP 相同，前 Intra 帧是帧内帧。edge 两种尺寸各一拍，各第 1
 * 帧帧内；intra_352x288 前三帧帧内（IDR、I、I）。 */
typedef struct RoEncWantRun {
    int Frames;
    int Width;
    int Height;
    int Qp;
    int Level;
    int Intra;
} RoEncWantRun;

typedef struct RoEncWant {
    const char  *Name;
    int          Frames;
    int          Profile;
    int          Pattern;
    int          Cabac;
    int          Trans8x8;
    RoEncWantRun Run[3];
    int          RunCount;
} RoEncWant;

static const RoEncWant k_ro_enc_want[] = {
    { "base_176x144", 10, 66, RO_ENC_PATTERN_A, 0, 0,
      { { 10, 176, 144, 30, 11, 1 } }, 1 },
    { "main_352x288", 30, 77, RO_ENC_PATTERN_B, 1, 0,
      { { 30, 352, 288, 30, 13, 1 } }, 1 },
    { "high_1280x720", 10, 100, RO_ENC_PATTERN_B, 1, 1,
      { { 10, 1280, 720, 26, 31, 1 } }, 1 },
    { "high_1920x1080", 10, 100, RO_ENC_PATTERN_A, 1, 1,
      { { 10, 1920, 1080, 26, 40, 1 } }, 1 },
    { "qp_176x144", 6, 77, RO_ENC_PATTERN_A, 1, 0,
      { { 2, 176, 144, 10, 11, 1 }, { 2, 176, 144, 40, 11, 0 }, { 2, 176, 144, 51, 11, 0 } }, 3 },
    { "edge", 4, 77, RO_ENC_PATTERN_A, 1, 0,
      { { 2, 64, 64, 30, 10, 1 }, { 2, 4096, 2304, 30, 52, 1 } }, 2 },
    { "intra_352x288", 4, 77, RO_ENC_PATTERN_A, 1, 0,
      { { 4, 352, 288, 30, 13, 3 } }, 1 },
};

/* HEVC 六段的期望，逐帧取自编码探针 -dump 的配置行（期望值取自编码探针 -dump 的配置行）：尺寸、行距、
 * QP、level（SPS 的 general_level_idc）与帧类型。行距按宽高各向上取到 16 的倍数
 * （hevc_1918x1078 的宽 1,918 取 1,920）；Intra 是段内前几帧帧内（hevc_intra_352x288 的前
 * 三帧是 IDR、CRA、CRA，这一段与 H.264 的 intra_352x288 一样不比）。 */
typedef struct RoEncH265Want {
    const char *Name;
    int         Frames;
    int         Width;
    int         Height;
    int         HorStride;
    int         VerStride;
    int         Qp;
    int         Level;
    int         Pattern;
    int         Intra;
} RoEncH265Want;

static const RoEncH265Want k_ro_enc_h265_want[] = {
    { "hevc_176x144",      10,  176,  144,  176,  144, 26,  60, RO_ENC_PATTERN_A, 1 },
    { "hevc_1280x720",     10, 1280,  720, 1280,  720, 30,  93, RO_ENC_PATTERN_B, 1 },
    { "hevc_1920x1080",    10, 1920, 1080, 1920, 1088, 30, 120, RO_ENC_PATTERN_A, 1 },
    { "hevc_1918x1078",    10, 1918, 1078, 1920, 1088, 30, 120, RO_ENC_PATTERN_A, 1 },
    { "hevc_4096x2304",     2, 4096, 2304, 4096, 2304, 30, 180, RO_ENC_PATTERN_A, 1 },
    { "hevc_intra_352x288", 4,  352,  288,  352,  288, 30,  60, RO_ENC_PATTERN_A, 3 },
};

/* JPEG 三段的期望：段名、尺寸、行距、每帧作业数与质量取自编码探针 -jdump 的三段（段名与
 * DUMP 行逐字相同）。单元 6、格式 0x402；jpege_single_1920x1080 不比（同一尺寸在 RK3588
 * 上必分段），带不比的原因，另两段没有。 */
typedef struct RoEncJpegWant {
    const char *Name;
    int         Width;
    int         Height;
    int         HorStride;
    int         VerStride;
    int         Quality;
    int         JobsPerFrame;
    int         Skip;
} RoEncJpegWant;

static const RoEncJpegWant k_ro_enc_jpeg_want[] = {
    { "jpege_single_1920x1080", 1920, 1080, 2048, 1088, 90, 1, 1 },
    { "jpege_parts4_1920x1080", 1920, 1080, 2048, 1088, 90, 4, 0 },
    { "jpege_small_1280x720",   1280,  720, 1280,  720, 90, 1, 0 },
};

/* ROI 四段的期望，取自编码探针 `-rdump` 的八行 DUMP 行
 * （`1920x1080 profile 100 qp 30 IDR/P` 与 `profile 1 qp 30`，帧 0 的矩形
 * `128,64,256,128`、帧 1 的矩形 `80,96,112,48`，取值 −6 或 22，`area qp 10..51`）。段表的
 * 实际取值逐项与这张表比。 */
typedef struct RoEncRoiWant {
    const char *Name;
    int         Format;
    int         Mode;
    int         Qp;
    int         QpMin;
    int         QpMax;
    int         Width;
    int         Height;
    int         HorStride;
    int         VerStride;
    int         Rect[2][5];   /* 帧 0 与帧 1 的 x、y、宽、高与取值 */
} RoEncRoiWant;

static const RoEncRoiWant k_ro_enc_roi_want[RO_ENC_ROI_SEG_MAX] = {
    { "roi_h264_rel_1920x1080", 0x100, RO_ENC_ROI_REL, 30, 10, 51, 1920, 1080, 1920, 1088,
      { { 128, 64, 256, 128, -6 }, { 80, 96, 112, 48, -6 } } },
    { "roi_h264_abs_1920x1080", 0x100, RO_ENC_ROI_ABS, 30, 10, 51, 1920, 1080, 1920, 1088,
      { { 128, 64, 256, 128, 22 }, { 80, 96, 112, 48, 22 } } },
    { "roi_hevc_rel_1920x1080", 0x101, RO_ENC_ROI_REL, 30, 10, 51, 1920, 1080, 1920, 1088,
      { { 128, 64, 256, 128, -6 }, { 80, 96, 112, 48, -6 } } },
    { "roi_hevc_abs_1920x1080", 0x101, RO_ENC_ROI_ABS, 30, 10, 51, 1920, 1080, 1920, 1088,
      { { 128, 64, 256, 128, 22 }, { 80, 96, 112, 48, 22 } } },
};

/* 一段 HEVC 编码配置与期望逐帧比较。返回 1 = 相同；0 = 不同，Why 写段名、帧号与两项取值。 */
static int ro_enc_h265_want_check(const RoEncSegment *seg, const RoEncH265Want *want, char *why,
                                  size_t cap)
{
    int k;

    if (seg->Frames != want->Frames || seg->Profile != (int)VPC_H265_PROFILE_MAIN ||
        seg->Pattern != want->Pattern) {
        ro_stream_why(why, cap, "%s: %d frame(s), profile %d, pattern %d; the dump gives %d, %d, %d",
                      want->Name, seg->Frames, seg->Profile, seg->Pattern, want->Frames,
                      (int)VPC_H265_PROFILE_MAIN, want->Pattern);
        return 0;
    }

    for (k = 0; k < want->Frames; k++) {
        const RoEncFrame *f = &seg->Frame[k];
        int intra = (k < want->Intra) ? 1 : 0;

        if (f->Width != want->Width || f->Height != want->Height ||
            f->HorStride != want->HorStride || f->VerStride != want->VerStride ||
            f->Qp != want->Qp || f->Level != want->Level || f->Intra != intra) {
            ro_stream_why(why, cap,
                          "%s frame %d: %dx%d stride %dx%d qp %d level %d intra %d; the dump "
                          "gives %dx%d stride %dx%d qp %d level %d intra %d",
                          want->Name, k, f->Width, f->Height, f->HorStride, f->VerStride, f->Qp,
                          f->Level, f->Intra, want->Width, want->Height, want->HorStride,
                          want->VerStride, want->Qp, want->Level, intra);
            return 0;
        }
    }
    return 1;
}

/* 一段编码配置与期望逐帧比较。返回 1 = 相同；0 = 不同，Why 写段名、帧号与两项取值。 */
static int ro_enc_table_want_check(const RoEncSegment *seg, const RoEncWant *want, char *why,
                                   size_t cap)
{
    int frame = 0;
    int r;

    if (seg->Frames != want->Frames || seg->Profile != want->Profile ||
        seg->Pattern != want->Pattern || seg->Cabac != want->Cabac ||
        seg->Trans8x8 != want->Trans8x8 || seg->DeblockDisable != 0 || seg->DeblockAlpha != 0 ||
        seg->DeblockBeta != 0 || seg->RefNum != 1) {
        ro_stream_why(why, cap,
                      "%s: %d frame(s), profile %d, pattern %d, cabac %d, trans8x8 %d, deblock "
                      "%d/%d/%d, refs %d; the dump gives %d, %d, %d, %d, %d, 0/0/0, 1",
                      want->Name, seg->Frames, seg->Profile, seg->Pattern, seg->Cabac,
                      seg->Trans8x8, seg->DeblockDisable, seg->DeblockAlpha, seg->DeblockBeta,
                      seg->RefNum, want->Frames, want->Profile, want->Pattern, want->Cabac,
                      want->Trans8x8);
        return 0;
    }

    for (r = 0; r < want->RunCount; r++) {
        const RoEncWantRun *run = &want->Run[r];
        int k;

        for (k = 0; k < run->Frames; k++, frame++) {
            const RoEncFrame *f = &seg->Frame[frame];
            int intra = (k < run->Intra) ? 1 : 0;
            int ver_stride = (run->Height + 15) & ~15;

            if (f->Width != run->Width || f->Height != run->Height ||
                f->HorStride != run->Width || f->VerStride != ver_stride || f->Qp != run->Qp ||
                f->Level != run->Level || f->Intra != intra) {
                ro_stream_why(why, cap,
                              "%s frame %d: %dx%d stride %dx%d qp %d level %d intra %d; the dump "
                              "gives %dx%d stride %dx%d qp %d level %d intra %d",
                              want->Name, frame, f->Width, f->Height, f->HorStride, f->VerStride,
                              f->Qp, f->Level, f->Intra, run->Width, run->Height, run->Width,
                              ver_stride, run->Qp, run->Level, intra);
                return 0;
            }
        }
    }

    if (frame != want->Frames) {
        ro_stream_why(why, cap, "%s: the runs cover %d frame(s), the dump has %d", want->Name,
                      frame, want->Frames);
        return 0;
    }
    return 1;
}

/* 按图样写一帧 NV12，返回两块的 CRC32（亮度与色度各一块，取满这一帧的像素）。 */
static void ro_enc_frame_crc(const RoSegment *seg, int frame, uint8_t *buf, size_t size,
                             uint32_t *luma_crc, uint32_t *chroma_crc)
{
    const RoEncFrame *f = &ro_enc_segment_of(seg)->Frame[frame];
    size_t luma = (size_t)f->HorStride * (size_t)f->VerStride;

    ro_enc_fill_frame(seg, frame, buf, size, NULL, 0);
    *luma_crc = ro_crc32(buf, (size_t)f->Width * (size_t)f->Height);
    *chroma_crc = ro_crc32(buf + luma, (size_t)f->Width * (size_t)f->Height / 2u);
}

/* 段名前缀决定编码、单元号与格式号（段名前缀到编码、单元号与格式号的对应表）。 */
static int ro_segment_fields_ok(const RoSegment *seg)
{
    /* 编码段：单元 3，格式号按编码取（H.264 是 0x100、HEVC 是 0x101），没有取包回调，
     * 提交帧数不并入解码的合计。 */
    if (ro_enc_segment_of(seg)) {
        int format = (seg->Coding == RO_CODING_HEVC) ? 0x101 : 0x100;

        return (seg->Coding == RO_CODING_AVC || seg->Coding == RO_CODING_HEVC) &&
               seg->Unit == 3 && seg->Format == format && !seg->Open && !seg->Next &&
               seg->CommitFrames == 0;
    }
    if (strncmp(seg->Name, "pcm-", 4) == 0 || strncmp(seg->Name, "h264-", 5) == 0)
        return seg->Coding == RO_CODING_AVC && seg->Unit == 1 && seg->Format == 1;
    if (strncmp(seg->Name, "vp9-", 4) == 0)
        return seg->Coding == RO_CODING_VP9 && seg->Unit == 1 && seg->Format == 2;
    if (strncmp(seg->Name, "hevc-", 5) == 0)
        return seg->Coding == RO_CODING_HEVC && seg->Unit == 1 && seg->Format == 0;
    if (strncmp(seg->Name, "av1-", 4) == 0)
        return seg->Coding == RO_CODING_AV1 && seg->Unit == 2 && seg->Format == 17;
    if (strncmp(seg->Name, "mpeg2-", 6) == 0)
        return seg->Coding == RO_CODING_MPEG2 && seg->Unit == 4 && seg->Format == 0x205 &&
               seg->Split == 1;
    if (strncmp(seg->Name, "mpeg1-", 6) == 0)
        return seg->Coding == RO_CODING_MPEG2 && seg->Unit == 4 && seg->Format == 0x206 &&
               seg->Split == 1;
    if (strncmp(seg->Name, "mpeg4-", 6) == 0)
        return seg->Coding == RO_CODING_MPEG4 && seg->Unit == 4 && seg->Format == 0x201 &&
               seg->Split == 1;
    if (strncmp(seg->Name, "vp8-", 4) == 0)
        return seg->Coding == RO_CODING_VP8 && seg->Unit == 4 && seg->Format == 0x20A &&
               seg->Split == 0;
    if (strncmp(seg->Name, "jpeg-", 5) == 0)
        return seg->Coding == RO_CODING_MJPEG && seg->Unit == 5 && seg->Format == 0x300 &&
               seg->Split == 0;
    return 0;
}

/* MPEG-1/2 七次运行的期望：段名与 -dump 的次序相同、单元 4、格式号。提交帧数不再
 * 写在这里：它按段名从解码探针的向量头现算（见 ro_mpeg_vector_commit_frames）。 */
typedef struct RoMpegExpect {
    const char *Name;
    int         Format;
} RoMpegExpect;

static const RoMpegExpect k_ro_mpeg_expect[] = {
    { "mpeg2-matrixbench",      0x205 },
    { "mpeg2-sony-ct3",         0x205 },
    { "mpeg2-field",            0x205 },
    { "mpeg2-matrixbench-both", 0x205 },
    { "mpeg1-zelda",            0x206 },
    { "mpeg1-japad",            0x206 },
    { "mpeg1-zelda-both",       0x206 },
};

/* 一段 MPEG 码流的提交帧数，从解码探针的向量头现算：
 *   - MPEG-1/2 数 Skip 为 0 的 Pics 项。场图的每一幅都算一次提交；mpeg1-japad 的
 *     12 幅图像里开头两幅 B 不封闭 GOP、没有前向参考，Skip 为 1（探针不解，MPP 也
 *     不起作业），所以是 10；mpeg2-sony-ct3 的 10 幅图像全部提交（输出 7 帧，
 *     但场对的两场各提交一次）。
 *   - MPEG-4 数 Skip 为 0 的 VOP（N-VOP 与时间关系不成立的 B 不产生作业）。
 * `-both` 两次运行与普通运行共用同一段码流，段名去掉 "-both" 就是向量头的 Name
 * （同 ro_mpeg_vector_name）。找不到向量返回 -1。 */
static int ro_mpeg_vector_commit_frames(const char *seg_name, char *why, size_t cap)
{
    char name[96];
    unsigned i;
    unsigned p;
    int count;

    ro_mpeg_vector_name(seg_name, name, sizeof(name));
    for (i = 0; i < (unsigned)VLM2_SEGMENT_COUNT; i++) {
        if (strcmp(name, k_vlm2_segments[i].Name) == 0) {
            count = 0;
            for (p = 0; p < k_vlm2_segments[i].Pictures; p++) {
                if (!k_vlm2_segments[i].Pics[p].Skip)
                    count++;
            }
            return count;
        }
    }
    for (i = 0; i < (unsigned)VLM4_SEGMENT_COUNT; i++) {
        if (strcmp(seg_name, k_vlm4_segments[i].Name) == 0) {
            count = 0;
            for (p = 0; p < k_vlm4_segments[i].Vops; p++) {
                if (!k_vlm4_segments[i].VopTable[p].Skip)
                    count++;
            }
            return count;
        }
    }

    ro_stream_why(why, cap, "%s: no MPEG vector of that name for the commit frames", seg_name);
    return -1;
}

/* 396 个提交帧里不随 MPEG 向量头变化的部分：PCM 2+2、H.264 3+3+3+4、VP9
 * 32+11+11、HEVC 8+8+6、AV1 2+2+2+4+11+2+11+2、VP8 172、JPEG 11，合计 312。
 * 其余的 MPEG-1/2 68 与 MPEG-4 16 按段名从向量头现算，两者相加仍是 396。 */
#define RO_JOBS_OTHER 312

/* 数一段的包数：Open 之后一直取到 0 为止，Close 释放。失败返回 -1。 */
static int ro_count_packets(const RoSegment *seg, char *why, size_t cap)
{
    void *state = NULL;
    const uint8_t *data = NULL;
    size_t size = 0;
    int count = 0;
    int rc = seg->Open(seg, &state, why, cap);

    if (rc <= 0)
        return -1;

    while ((rc = seg->Next(state, &data, &size, why, cap)) > 0)
        count++;
    if (seg->Close)
        seg->Close(state);
    return rc < 0 ? -1 : count;
}

/* 一个动态段的单测期望：段名、单元、格式、分包方式、包数与前两包的长度与 CRC32
 * （长度为 0 的项不核对）。 */
typedef struct RoFileWant {
    const char *Name;
    int         Unit;
    int         Format;
    int         Split;
    int         Packets;
    uint32_t    FirstBytes[2];
    uint32_t    FirstCrc[2];
} RoFileWant;

/* 动态段的单测：读磁盘上的真实码流，建段、核对段的字段、打开、数包并核对前两包的
 * 长度与 CRC32。返回 1 = 通过；0 = 不通过，Why 写段名与实测值。 */
static int ro_file_check(const char *rel, int codec, const RoFileWant *want, char *why,
                         size_t cap)
{
    RoFileSegment seg;
    char path[512];
    void *state = NULL;
    const uint8_t *data = NULL;
    size_t size = 0;
    int packets = 0;
    int ok = 1;
    int rc;

    snprintf(path, sizeof(path), "%s\\%s", ro_conf_root(), rel);
    if (ro_file_segment_init(&seg, path, codec, why, cap))
        return 0;

    if (strcmp(seg.Seg.Name, want->Name) != 0 || seg.Seg.Unit != want->Unit ||
        seg.Seg.Format != want->Format || seg.Seg.Split != want->Split ||
        seg.Seg.CommitFrames != 0) {
        ro_stream_why(why, cap, "%s: name \"%s\", unit %d, format %d, split %d, commit frames %d",
                      path, seg.Seg.Name, seg.Seg.Unit, seg.Seg.Format, seg.Seg.Split,
                      seg.Seg.CommitFrames);
        return 0;
    }

    rc = seg.Seg.Open(&seg.Seg, &state, why, cap);
    if (rc <= 0) {
        if (rc == 0)
            ro_stream_why(why, cap, "%s: the packet source is missing", path);
        return 0;
    }

    while (ok && (rc = seg.Seg.Next(state, &data, &size, why, cap)) > 0) {
        if (packets < 2 && want->FirstBytes[packets] != 0u) {
            uint32_t crc = ro_crc32(data, size);

            if (size != (size_t)want->FirstBytes[packets] || crc != want->FirstCrc[packets]) {
                ro_stream_why(why, cap,
                              "%s: packet %d is %lu byte(s) with CRC32 0x%08X, expected %u "
                              "with 0x%08X", path, packets, (unsigned long)size, (unsigned)crc,
                              (unsigned)want->FirstBytes[packets],
                              (unsigned)want->FirstCrc[packets]);
                ok = 0;
            }
        }
        packets++;
    }
    seg.Seg.Close(state);

    if (!ok)
        return 0;
    if (rc < 0) {
        ro_stream_why(why, cap, "%s: the packet source failed", path);
        return 0;
    }
    if (packets != want->Packets) {
        ro_stream_why(why, cap, "%s: %d packet(s), %d expected", path, packets, want->Packets);
        return 0;
    }
    return 1;
}

/* 动态段的打开应当失败的一项：核对原因里要出现的几段文字。Text 为 NULL 的不核对。 */
static int ro_file_open_must_fail(const char *rel, int codec, const char *const *texts,
                                  int text_count, char *why, size_t cap)
{
    RoFileSegment seg;
    char path[512];
    char reason[512] = "";
    void *state = NULL;
    int rc;
    int i;

    snprintf(path, sizeof(path), "%s\\%s", ro_conf_root(), rel);
    if (ro_file_segment_init(&seg, path, codec, why, cap))
        return 0;

    rc = seg.Seg.Open(&seg.Seg, &state, reason, sizeof(reason));
    if (rc >= 0) {
        if (state)
            seg.Seg.Close(state);
        ro_stream_why(why, cap, "%s: the packet source opened, expected a failure", path);
        return 0;
    }
    for (i = 0; i < text_count; i++) {
        if (texts[i] && !strstr(reason, texts[i])) {
            ro_stream_why(why, cap, "%s: the reason \"%s\" does not name \"%s\"", path, reason,
                          texts[i]);
            return 0;
        }
    }
    /* 通过时把原因留在 Why 里：调用方还要核对它含哪几段文字。 */
    ro_stream_why(why, cap, "%s", reason);
    return 1;
}

/* 段表的自测：各段的编码、单元号、格式号与期望作业数；AV1 的包数等于时间单元数；
 * HEVC 拼出的码流长度等于 Params 与各帧 Data 长度之和；MPEG-1/2 七次运行的段名、
 * 次序、格式号与提交帧数；MPEG-4 两段整段一包；VP8 18 段每帧一包；JPEG 11 段接在
 * VP8 之后、拼图的长度与 CRC32 对得上、包的缓冲与图像逐字节相同。
 *
 * 动态段另有六项：三份真实码流的容器、段名、单元、格式、分包方式、包数与前两包的
 * 长度与 CRC32（IVF 两份、WebM 一份），一份 Annex B 的整份一包，容器与格式不符，
 * 文件不存在。期望值取自下载件的实测读数。 */
int ro_streams_selftest(RoTestReport *report)
{
    char why_fields[256] = "the segment table does not match the design table";
    char why_av1[256] = "an AV1 segment does not split into one packet per temporal unit";
    char why_hevc[256] = "an HEVC segment did not recombine to Params plus all frame bytes";
    char why_mpeg[256] = "the seven MPEG-1/2 runs do not follow the dump order or the design table";
    char why_mpeg4[256] = "an MPEG-4 segment did not give the whole elementary stream in one packet";
    char why_vp8[256] = "a VP8 segment does not give one packet per frame";
    char why_jpeg_big[256] = "the JPEG segments do not follow the dump order or the 4096x4096 splice is wrong";
    char why_jpeg_buffer[256] = "a JPEG packet does not carry an MPP buffer with the image bytes";
    char why_ivf_vp9[256] = "the ivf stream of vp9 does not give one packet per frame";
    char why_ivf_av1[256] = "the ivf stream of av1 does not give one packet per frame";
    char why_webm_vp9[256] = "the webm stream does not give one packet per block";
    char why_annexb[256] = "the annex b stream does not give the whole file in one packet";
    char why_container_mismatch[256] = "a container does not match the codec and was not refused";
    char why_file_missing[256] = "a missing file was not refused with its name and errno text";
    char why_enc_seg_table[256] = "the seven encode segments do not match the probe dump";
    char why_enc_seg_table_hevc[256] = "the six HEVC encode segments do not match the probe dump";
    char why_enc_seg_table_jpeg[256] = "the three JPEG encode segments do not match the probe dump";
    char why_enc_seg_table_roi[256] = "the four ROI encode segments do not match the probe dump";
    char why_enc_roi_regions[256] = "the QP map regions of the ROI segments are not the probe ones";
    char why_enc_fill_pattern[256] = "the NV12 frame of an encode segment is not the probe pattern";
    char why_enc_fill_1918[256] = "the NV12 frame of hevc_1918x1078 is not the probe pattern";
    int unique = 1;
    int fields = 1;
    int av1_packets = 1;
    int hevc_length = 1;
    int mpeg_fields = 1;
    int mpeg4_whole = 1;
    int vp8_packets = 1;
    int jpeg_big = 1;
    int jpeg_buffer = 1;
    int ivf_vp9 = 1;
    int ivf_av1 = 1;
    int webm_vp9 = 1;
    int annexb = 1;
    int container_mismatch = 1;
    int file_missing = 1;
    int enc_seg_table = 1;
    int enc_seg_table_hevc = 1;
    int enc_seg_table_jpeg = 1;
    int enc_seg_table_roi = 1;
    int enc_roi_regions = 1;
    int enc_fill_pattern = 1;
    int enc_fill_1918 = 1;
    int jobs = 0;
    int want_jobs = RO_JOBS_OTHER;
    int i;
    int j;

    for (i = 0; i < k_ro_segment_count; i++) {
        for (j = i + 1; j < k_ro_segment_count; j++) {
            if (strcmp(k_ro_segments[i].Name, k_ro_segments[j].Name) == 0)
                unique = 0;
        }
    }

    for (i = 0; i < k_ro_segment_count; i++) {
        int mpeg_frames;

        if (!ro_segment_fields_ok(&k_ro_segments[i])) {
            fields = 0;
            ro_stream_why(why_fields, sizeof(why_fields),
                          "%s: coding %d, unit %d or format %d is not the expected one",
                          k_ro_segments[i].Name, k_ro_segments[i].Coding, k_ro_segments[i].Unit,
                          k_ro_segments[i].Format);
            break;
        }
        jobs += k_ro_segments[i].CommitFrames;
        if (k_ro_segments[i].Coding != RO_CODING_MPEG2 &&
            k_ro_segments[i].Coding != RO_CODING_MPEG4)
            continue;
        mpeg_frames = ro_mpeg_vector_commit_frames(k_ro_segments[i].Name, why_fields,
                                                   sizeof(why_fields));
        if (mpeg_frames < 0 || mpeg_frames != k_ro_segments[i].CommitFrames) {
            fields = 0;
            ro_stream_why(why_fields, sizeof(why_fields),
                          "%s: the vector tables give %d commit frame(s), the segment declares %d",
                          k_ro_segments[i].Name, mpeg_frames, k_ro_segments[i].CommitFrames);
            break;
        }
        want_jobs += mpeg_frames;
    }
    if (fields && jobs != want_jobs) {
        fields = 0;
        ro_stream_why(why_fields, sizeof(why_fields),
                      "the expected job counts add up to %d, the vector tables and the other "
                      "segments give %d", jobs, want_jobs);
    }

    /* 七次运行接在第一份 20 段之后，相互之间按 -dump 的次序，中间不夹别的段。 */
    {
        int first = -1;

        for (j = 0; j < (int)(sizeof(k_ro_mpeg_expect) / sizeof(k_ro_mpeg_expect[0])); j++) {
            int index = -1;

            for (i = 0; i < k_ro_segment_count; i++) {
                if (strcmp(k_ro_segments[i].Name, k_ro_mpeg_expect[j].Name) == 0) {
                    index = i;
                    break;
                }
            }
            if (index < 0) {
                mpeg_fields = 0;
                ro_stream_why(why_mpeg, sizeof(why_mpeg), "%s: no segment of that name",
                              k_ro_mpeg_expect[j].Name);
                break;
            }
            if (first < 0)
                first = index;
            if (index != first + j) {
                mpeg_fields = 0;
                ro_stream_why(why_mpeg, sizeof(why_mpeg),
                              "%s: table index %d, expected %d (the dump order)", 
                              k_ro_mpeg_expect[j].Name, index, first + j);
                break;
            }
            /* 提交帧数已在上面的通用核对里按向量头核过（等于向量头的 Skip 为 0 的
             * 图像数或 VOP 数），这里只核表字段。 */
            if (k_ro_segments[index].Coding != RO_CODING_MPEG2 ||
                k_ro_segments[index].Unit != 4 ||
                k_ro_segments[index].Format != k_ro_mpeg_expect[j].Format ||
                k_ro_segments[index].Split != 1) {
                mpeg_fields = 0;
                ro_stream_why(why_mpeg, sizeof(why_mpeg),
                              "%s: coding %d, unit %d, format 0x%03X, split %d",
                              k_ro_mpeg_expect[j].Name, k_ro_segments[index].Coding,
                              k_ro_segments[index].Unit, (unsigned)k_ro_segments[index].Format,
                              k_ro_segments[index].Split);
                break;
            }
        }

        /* 场序推错的两段声明作业数与流长：mpeg2-sony-ct3 与 mpeg2-field，两段都是 MPP
         * 只起 4 个作业、段尾没有 I 图可复位（同一条已知限制，见
         * docs/video/testing/reg-oracle/design.md）。流长逐作业取各自的表（sw51 低
         * 24 位），是 MPP 的读数，不从向量头的 Pics 表现算（见段表之后的注释），这里
         * 只核声明与同一张流长表一致。其余五次运行不声明：它们的作业数等于提交帧数。 */
        if (mpeg_fields) {
            static const struct {
                int             Index;
                const char     *Name;
                const uint32_t *Lens;
            } declared[2] = {
                { 1, "mpeg2-sony-ct3", k_ro_sony_ct3_lens },
                { 2, "mpeg2-field",    k_ro_mpeg2_field_lens },
            };

            for (j = 0; j < 2; j++) {
                const RoSegmentExpect *exp = ro_segment_expect(&k_ro_segments[first + declared[j].Index]);

                if (!exp || exp->Jobs != 4 || exp->StreamLens != declared[j].Lens ||
                    exp->StreamLenCount != 4) {
                    mpeg_fields = 0;
                    ro_stream_why(why_mpeg, sizeof(why_mpeg),
                                  "%s: the declared job count or the four stream lengths are not the "
                                  "ones of the segment table", declared[j].Name);
                }
            }
            for (i = 0; i < (int)(sizeof(k_ro_mpeg_expect) / sizeof(k_ro_mpeg_expect[0])); i++) {
                if (mpeg_fields && i != 1 && i != 2 && ro_segment_expect(&k_ro_segments[first + i])) {
                    mpeg_fields = 0;
                    ro_stream_why(why_mpeg, sizeof(why_mpeg),
                                  "%s: a job count is declared for a segment whose jobs equal the "
                                  "commit frames", k_ro_mpeg_expect[i].Name);
                }
            }
        }
    }

    /* MPEG-4 两段接在 MPEG-1/2 七次运行之后，各交出一包、长度等于向量头的 EsBytes。
     * 这两段的分包与 MPEG-1/2 相同：整段一包、解析器按 VOP 起始码分帧。mpeg4-demo
     * 按段声明 0 个作业（原因见段表之后的注释），mpeg4-packed 不声明。 */
    {
        static const char *const mpeg4_names[2] = { "mpeg4-demo", "mpeg4-packed" };
        int base = ro_segment_find("mpeg2-matrixbench");

        for (j = 0; j < 2; j++) {
            const RoSegment *seg;
            const VLM4_VEC_SEGMENT *vec = NULL;
            void *state = NULL;
            const uint8_t *data = NULL;
            size_t size = 0;
            int index = ro_segment_find(mpeg4_names[j]);
            int rc;

            if (index < 0 || base < 0 || index != base + 7 + j) {
                mpeg4_whole = 0;
                ro_stream_why(why_mpeg4, sizeof(why_mpeg4),
                              "%s: table index %d, expected %d (after the seven MPEG-1/2 runs)",
                              mpeg4_names[j], index, base < 0 ? -1 : base + 7 + j);
                break;
            }
            seg = &k_ro_segments[index];
            for (i = 0; i < (int)VLM4_SEGMENT_COUNT; i++) {
                if (strcmp(seg->Name, k_vlm4_segments[i].Name) == 0) {
                    vec = &k_vlm4_segments[i];
                    break;
                }
            }
            if (!vec) {
                mpeg4_whole = 0;
                ro_stream_why(why_mpeg4, sizeof(why_mpeg4), "%s: no MPEG-4 vector of that name",
                              seg->Name);
                break;
            }

            rc = seg->Open(seg, &state, why_mpeg4, sizeof(why_mpeg4));
            if (rc <= 0) {
                mpeg4_whole = 0;
                if (rc == 0)
                    ro_stream_why(why_mpeg4, sizeof(why_mpeg4), "%s: the packet source is missing",
                                  seg->Name);
                break;
            }
            rc = seg->Next(state, &data, &size, why_mpeg4, sizeof(why_mpeg4));
            if (rc != 1 || size != (size_t)vec->EsBytes) {
                mpeg4_whole = 0;
                ro_stream_why(why_mpeg4, sizeof(why_mpeg4),
                              "%s: %lu byte(s) in the first packet, %u expected from EsBytes",
                              seg->Name, (unsigned long)size, (unsigned)vec->EsBytes);
                if (seg->Close)
                    seg->Close(state);
                break;
            }
            rc = seg->Next(state, &data, &size, why_mpeg4, sizeof(why_mpeg4));
            if (seg->Close)
                seg->Close(state);
            if (rc != 0) {
                mpeg4_whole = 0;
                ro_stream_why(why_mpeg4, sizeof(why_mpeg4),
                              "%s: the whole elementary stream did not end after one packet",
                              seg->Name);
                break;
            }
        }

        /* 声明：mpeg4-demo 为 0 个作业、没有流长；mpeg4-packed 不声明（作业数等于
         * 提交帧数，由比较器按普通规则核对）。 */
        if (mpeg4_whole && base >= 0) {
            const RoSegmentExpect *demo = ro_segment_expect(&k_ro_segments[base + 7]);

            if (!demo || demo->Jobs != 0 || demo->StreamLens || demo->StreamLenCount != 0) {
                mpeg4_whole = 0;
                ro_stream_why(why_mpeg4, sizeof(why_mpeg4),
                              "mpeg4-demo: the declared job count is not 0 without stream lengths");
            } else if (ro_segment_expect(&k_ro_segments[base + 8])) {
                mpeg4_whole = 0;
                ro_stream_why(why_mpeg4, sizeof(why_mpeg4),
                              "mpeg4-packed: a job count is declared for a segment whose jobs "
                              "equal the commit frames");
            }
        }
    }

    /* VP8 的 18 段接在两段 MPEG-4 之后，次序与 -dump 相同；每段的包数等于向量头的
     * FrameCount，合计也按段表现算（当前 008 为 2、其余各 10，合计 172）；每包长度
     * 等于 Off[i + 1] − Off[i]。 */
    {
        int base = ro_segment_find("mpeg4-demo");
        int total = 0;
        int want_total = 0;

        for (i = 0; i < (int)VDV8_SEGMENT_COUNT; i++)
            want_total += (int)k_vdv8_segments[i].FrameCount;

        if (base < 0 || ro_segment_find("mpeg4-packed") != base + 1) {
            vp8_packets = 0;
            ro_stream_why(why_vp8, sizeof(why_vp8),
                          "the two MPEG-4 segments do not come one after the other");
        } else {
            for (j = 0; j < (int)VDV8_SEGMENT_COUNT; j++) {
                char name[64];
                const RoSegment *seg;
                const VDV8_SEGMENT *vec = NULL;
                void *state = NULL;
                const uint8_t *data = NULL;
                size_t size = 0;
                int packets = 0;
                int want;
                int index;
                int rc;

                snprintf(name, sizeof(name), "vp8-comprehensive-%03d", j + 1);
                index = ro_segment_find(name);
                if (index != base + 2 + j) {
                    vp8_packets = 0;
                    ro_stream_why(why_vp8, sizeof(why_vp8),
                                  "%s: table index %d, expected %d (the dump order)", name, index,
                                  base + 2 + j);
                    break;
                }
                seg = &k_ro_segments[index];
                for (i = 0; i < (int)VDV8_SEGMENT_COUNT; i++) {
                    if (strcmp(seg->Name, k_vdv8_segments[i].Name) == 0) {
                        vec = &k_vdv8_segments[i];
                        break;
                    }
                }
                if (!vec) {
                    vp8_packets = 0;
                    ro_stream_why(why_vp8, sizeof(why_vp8), "%s: no VP8 vector of that name",
                                  seg->Name);
                    break;
                }
                want = (int)vec->FrameCount;
                if (seg->CommitFrames != want) {
                    vp8_packets = 0;
                    ro_stream_why(why_vp8, sizeof(why_vp8),
                                  "%s: the segment declares %d frame(s), the vector has %d",
                                  seg->Name, seg->CommitFrames, want);
                    break;
                }

                rc = seg->Open(seg, &state, why_vp8, sizeof(why_vp8));
                if (rc <= 0) {
                    vp8_packets = 0;
                    if (rc == 0)
                        ro_stream_why(why_vp8, sizeof(why_vp8), "%s: the packet source is missing",
                                      seg->Name);
                    break;
                }
                while ((rc = seg->Next(state, &data, &size, why_vp8, sizeof(why_vp8))) > 0) {
                    size_t want_len;

                    if ((unsigned)packets >= vec->FrameCount) {
                        vp8_packets = 0;
                        ro_stream_why(why_vp8, sizeof(why_vp8),
                                      "%s: more than %u packet(s) for the vector's frames",
                                      seg->Name, (unsigned)vec->FrameCount);
                        break;
                    }
                    want_len = (size_t)(vec->Off[packets + 1] - vec->Off[packets]);
                    if (size != want_len) {
                        vp8_packets = 0;
                        ro_stream_why(why_vp8, sizeof(why_vp8),
                                      "%s: packet %d is %lu byte(s), Off gives %lu", seg->Name,
                                      packets, (unsigned long)size, (unsigned long)want_len);
                        break;
                    }
                    packets++;
                }
                if (seg->Close)
                    seg->Close(state);
                if (rc < 0) {
                    vp8_packets = 0;
                    ro_stream_why(why_vp8, sizeof(why_vp8), "%s: the packet source failed",
                                  seg->Name);
                }
                if (!vp8_packets)
                    break;
                if (packets != want || (unsigned)packets != vec->FrameCount) {
                    vp8_packets = 0;
                    ro_stream_why(why_vp8, sizeof(why_vp8),
                                  "%s: %d packet(s), %d expected, the vector has %u frame(s)",
                                  seg->Name, packets, want, (unsigned)vec->FrameCount);
                    break;
                }
                total += packets;
            }
            if (vp8_packets && total != want_total) {
                vp8_packets = 0;
                ro_stream_why(why_vp8, sizeof(why_vp8),
                              "the %d VP8 segments give %d packets, the vector tables give %d",
                              (int)VDV8_SEGMENT_COUNT, total, want_total);
            }
        }
    }

    /* JPEG 的 11 张接在 VP8 18 段之后，次序与 -dump 相同：向量头的十张按其次序，
     * 4096x4096 的拼图在最后。拼图的长度与 CRC32 在 ro_jpeg_open 里核对，这里再
     * 取一次这一段核对交给驱动循环的字节与 CRC32；另用一张真实的图核对包的缓冲。 */
    {
        int base = ro_segment_find("vp8-comprehensive-018");

        if (base < 0) {
            jpeg_big = 0;
            ro_stream_why(why_jpeg_big, sizeof(why_jpeg_big),
                          "the table does not end the VP8 segments before the JPEG ones");
        } else {
            for (j = 0; j < (int)VDVJ_DECODE_COUNT; j++) {
                const RoSegment *seg;
                int index = ro_segment_find(k_vdvj_decode[j].Name);

                if (index != base + 1 + j) {
                    jpeg_big = 0;
                    ro_stream_why(why_jpeg_big, sizeof(why_jpeg_big),
                                  "%s: table index %d, expected %d (the dump order)",
                                  k_vdvj_decode[j].Name, index, base + 1 + j);
                    break;
                }
                seg = &k_ro_segments[index];
                if (seg->Coding != RO_CODING_MJPEG || seg->Unit != 5 ||
                    seg->Format != 0x300 || seg->Split != 0 || seg->CommitFrames != 1) {
                    jpeg_big = 0;
                    ro_stream_why(why_jpeg_big, sizeof(why_jpeg_big),
                                  "%s: coding %d, unit %d, format 0x%03X, split %d, frames %d",
                                  seg->Name, seg->Coding, seg->Unit, (unsigned)seg->Format,
                                  seg->Split, seg->CommitFrames);
                    break;
                }
            }
            if (jpeg_big) {
                int index = ro_segment_find(RO_JPEG_BIG_NAME);

                if (index != base + 1 + (int)VDVJ_DECODE_COUNT) {
                    jpeg_big = 0;
                    ro_stream_why(why_jpeg_big, sizeof(why_jpeg_big),
                                  "%s: table index %d, expected %d (after the ten images)",
                                  RO_JPEG_BIG_NAME, index, base + 1 + (int)VDVJ_DECODE_COUNT);
                } else {
                    const RoSegment *seg = &k_ro_segments[index];
                    void *state = NULL;
                    const uint8_t *data = NULL;
                    size_t size = 0;
                    int rc = seg->Open(seg, &state, why_jpeg_big, sizeof(why_jpeg_big));

                    if (rc <= 0) {
                        jpeg_big = 0;
                        if (rc == 0)
                            ro_stream_why(why_jpeg_big, sizeof(why_jpeg_big),
                                          "%s: the packet source is missing", seg->Name);
                    } else {
                        rc = seg->Next(state, &data, &size, why_jpeg_big, sizeof(why_jpeg_big));
                        if (rc != 1 || !data || size != (size_t)VDVJ_BIG_BYTES) {
                            jpeg_big = 0;
                            ro_stream_why(why_jpeg_big, sizeof(why_jpeg_big),
                                          "%s: %lu byte(s) in the packet, %u expected from the vector",
                                          seg->Name, (unsigned long)size,
                                          (unsigned)VDVJ_BIG_BYTES);
                        } else if (VpjCrc32(data, size) != VDVJ_BIG_CRC32) {
                            jpeg_big = 0;
                            ro_stream_why(why_jpeg_big, sizeof(why_jpeg_big),
                                          "%s: CRC32 0x%08X, the vector says 0x%08X", seg->Name,
                                          (unsigned)VpjCrc32(data, size),
                                          (unsigned)VDVJ_BIG_CRC32);
                        } else {
                            rc = seg->Next(state, &data, &size, why_jpeg_big,
                                           sizeof(why_jpeg_big));
                            if (rc != 0) {
                                jpeg_big = 0;
                                ro_stream_why(why_jpeg_big, sizeof(why_jpeg_big),
                                              "%s: the image did not end after one packet",
                                              seg->Name);
                            }
                        }
                        if (seg->Close)
                            seg->Close(state);
                    }
                }
            }
        }

        /* 包挂 MPP 缓冲：取一张真实的图，按驱动循环的同一条路径建包并核对缓冲。 */
        {
            int index = ro_segment_find("jpeg-testorig");

            if (index < 0) {
                jpeg_buffer = 0;
                ro_stream_why(why_jpeg_buffer, sizeof(why_jpeg_buffer),
                              "jpeg-testorig: no segment of that name");
            } else {
                const RoSegment *seg = &k_ro_segments[index];
                void *state = NULL;
                const uint8_t *data = NULL;
                size_t size = 0;
                int rc = seg->Open(seg, &state, why_jpeg_buffer, sizeof(why_jpeg_buffer));

                if (rc <= 0) {
                    jpeg_buffer = 0;
                    if (rc == 0)
                        ro_stream_why(why_jpeg_buffer, sizeof(why_jpeg_buffer),
                                      "%s: the packet source is missing", seg->Name);
                } else {
                    rc = seg->Next(state, &data, &size, why_jpeg_buffer,
                                   sizeof(why_jpeg_buffer));
                    if (rc != 1 || !data || size == 0) {
                        jpeg_buffer = 0;
                        ro_stream_why(why_jpeg_buffer, sizeof(why_jpeg_buffer),
                                      "%s: the packet source gave no image", seg->Name);
                    } else if (!ro_mpp_packet_buffer_selftest(data, size, why_jpeg_buffer,
                                                              sizeof(why_jpeg_buffer))) {
                        jpeg_buffer = 0;
                    }
                    if (seg->Close)
                        seg->Close(state);
                }
            }
        }
    }

    for (i = 0; i < k_ro_segment_count; i++) {
        const RoSegment *seg = &k_ro_segments[i];
        const VDVA1_SEGMENT *vec = NULL;
        int packets;

        if (seg->Coding != RO_CODING_AV1)
            continue;

        for (j = 0; j < VDVA1_SEGMENT_COUNT; j++) {
            if (strcmp(seg->Name, k_vdva1_segments[j].Name) == 0) {
                vec = &k_vdva1_segments[j];
                break;
            }
        }
        if (!vec) {
            av1_packets = 0;
            ro_stream_why(why_av1, sizeof(why_av1), "%s: no AV1 vector of that name", seg->Name);
            break;
        }
        packets = ro_count_packets(seg, why_av1, sizeof(why_av1));
        if (packets < 0) {
            av1_packets = 0;
            break;
        }
        if ((unsigned)packets != vec->FrameCount) {
            av1_packets = 0;
            ro_stream_why(why_av1, sizeof(why_av1), "%s: %d packet(s) for %u temporal unit(s)",
                          seg->Name, packets, (unsigned)vec->FrameCount);
            break;
        }
    }

    for (i = 0; i < k_ro_segment_count; i++) {
        const RoSegment *seg = &k_ro_segments[i];
        const VDVH_SEGMENT *vec = NULL;
        size_t want = 0;
        unsigned f;
        void *state = NULL;
        const uint8_t *data = NULL;
        size_t size = 0;
        int rc;

        if (seg->Coding != RO_CODING_HEVC)
            continue;

        for (j = 0; j < VDVH_SEGMENT_COUNT; j++) {
            if (strcmp(seg->Name, k_vdvh_segments[j].Name) == 0) {
                vec = &k_vdvh_segments[j];
                break;
            }
        }
        if (!vec) {
            hevc_length = 0;
            ro_stream_why(why_hevc, sizeof(why_hevc), "%s: no HEVC vector of that name", seg->Name);
            break;
        }

        want = vec->ParamsBytes;
        for (f = 0; f < vec->FrameCount; f++)
            want += vec->Frames[f].Bytes;

        rc = seg->Open(seg, &state, why_hevc, sizeof(why_hevc));
        if (rc <= 0) {
            hevc_length = 0;
            if (rc == 0)
                ro_stream_why(why_hevc, sizeof(why_hevc), "%s: the packet source is missing",
                              seg->Name);
            break;
        }
        rc = seg->Next(state, &data, &size, why_hevc, sizeof(why_hevc));
        if (seg->Close)
            seg->Close(state);
        if (rc <= 0) {
            hevc_length = 0;
            if (rc == 0)
                ro_stream_why(why_hevc, sizeof(why_hevc), "%s: the packet source gave no packet",
                              seg->Name);
            break;
        }
        if (size != want) {
            hevc_length = 0;
            ro_stream_why(why_hevc, sizeof(why_hevc), "%s: %lu bytes for %lu expected", seg->Name,
                          (unsigned long)size, (unsigned long)want);
            break;
        }
    }

    /* 动态段：三份真实码流的容器、段名、单元、格式、分包方式、包数与前两包，一份
     * Annex B 的整份一包，容器与格式不符，文件不存在。四份码流的期望值取自下载件
     * 的实测读数（包长与 CRC32 用同一算法算出）。 */
    {
        static const RoFileWant want_ivf_vp9 = {
            "vp90-2-05-resize", 1, 2, 0, 10, { 3964u, 373u },
            { 0x0B4D7CCDu, 0x67DF104Cu }
        };
        static const RoFileWant want_ivf_av1 = {
            "av1-1-b8-23-film_grain-50", 2, 17, 0, 10, { 15294u, 8257u },
            { 0x0D038C4Bu, 0x76E1A136u }
        };
        static const RoFileWant want_webm_vp9 = {
            "vp90-2-10-show-existing-frame", 1, 2, 0, 13, { 49199u, 22628u },
            { 0x302FD2BEu, 0x23364D91u }
        };
        static const RoFileWant want_annexb = {
            "WPP_A_ericsson_MAIN_2", 1, 0, 1, 1, { 67554u, 0u },
            { 0xD69E69C3u, 0u }
        };
        static const char *const mismatch_texts[] = { "vp90-2-05-resize.ivf", "is ivf", "VP90",
                                                      "av1" };
        static const char *const missing_texts[] = { "no-such-stream.ivf" };

        ivf_vp9 = ro_file_check("libvpx-vp9-full\\vp90-2-05-resize.ivf", RO_FILE_VP9,
                                &want_ivf_vp9, why_ivf_vp9, sizeof(why_ivf_vp9));
        ivf_av1 = ro_file_check("aom-av1-full\\av1-1-b8-23-film_grain-50.ivf", RO_FILE_AV1,
                                &want_ivf_av1, why_ivf_av1, sizeof(why_ivf_av1));
        webm_vp9 = ro_file_check("libvpx-vp9-full\\vp90-2-10-show-existing-frame.webm",
                                 RO_FILE_VP9, &want_webm_vp9, why_webm_vp9,
                                 sizeof(why_webm_vp9));
        annexb = ro_file_check("jctvc-conformance\\extracted\\WPP_A_ericsson_MAIN_2\\"
                               "WPP_A_ericsson_MAIN_2.bit", RO_FILE_HEVC, &want_annexb,
                               why_annexb, sizeof(why_annexb));
        container_mismatch = ro_file_open_must_fail("libvpx-vp9-full\\vp90-2-05-resize.ivf",
                                                    RO_FILE_AV1, mismatch_texts,
                                                    (int)(sizeof(mismatch_texts) /
                                                          sizeof(mismatch_texts[0])),
                                                    why_container_mismatch,
                                                    sizeof(why_container_mismatch));
        file_missing = ro_file_open_must_fail("no-such-stream.ivf", RO_FILE_H264, missing_texts,
                                              (int)(sizeof(missing_texts) /
                                                    sizeof(missing_texts[0])),
                                              why_file_missing, sizeof(why_file_missing));
        if (file_missing) {
            char errno_text[128];

            snprintf(errno_text, sizeof(errno_text), "%s", strerror(ENOENT));
            if (!strstr(why_file_missing, errno_text)) {
                file_missing = 0;
                ro_stream_why(why_file_missing, sizeof(why_file_missing),
                              "the reason does not name the errno text \"%s\"", errno_text);
            }
        }
    }

    /* 编码十三段：前七段是 H.264，后面六段是 HEVC。表项的字段、次序与逐帧配置与
     * seg_table.out.txt（H.264）和编码探针 -dump 的配置行（HEVC）相同；intra_352x288 与
     * hevc_intra_352x288 带不比的原因，其余十一段没有。 */
    ro_enc_table_prepare();
    {
        int h264_count = (int)(sizeof(k_ro_enc_want) / sizeof(k_ro_enc_want[0]));

        if (ro_enc_segment_count() != (int)RO_ENC_SEG_MAX) {
            enc_seg_table = 0;
            ro_stream_why(why_enc_seg_table, sizeof(why_enc_seg_table),
                          "%d encode segment(s) with %d H.264, %d expected", ro_enc_segment_count(),
                          h264_count, (int)RO_ENC_SEG_MAX);
        } else {
            int i;

            for (i = 0; i < h264_count; i++) {
                const RoEncWant *want = &k_ro_enc_want[i];
                const RoSegment *seg = ro_enc_segment_at(i);
                const RoEncSegment *enc = ro_enc_segment_of(seg);

                if (!enc || !seg || strcmp(seg->Name, want->Name) != 0 ||
                    strcmp(enc->Name, want->Name) != 0 || seg->Unit != 3 ||
                    seg->Format != 0x100 || seg->Coding != RO_CODING_AVC || seg->Open) {
                    enc_seg_table = 0;
                    ro_stream_why(why_enc_seg_table, sizeof(why_enc_seg_table),
                                  "encode segment %d is \"%s\" (unit %d, format 0x%03X), expected "
                                  "\"%s\" (unit 3, format 0x100, no packet source)", i,
                                  seg ? seg->Name : "?", seg ? seg->Unit : 0,
                                  seg ? (unsigned)seg->Format : 0u, want->Name);
                    break;
                }
                if (!ro_enc_table_want_check(enc, want, why_enc_seg_table,
                                             sizeof(why_enc_seg_table))) {
                    enc_seg_table = 0;
                    break;
                }
                if ((strcmp(want->Name, "intra_352x288") == 0) != (enc->SkipWhy != NULL)) {
                    enc_seg_table = 0;
                    ro_stream_why(why_enc_seg_table, sizeof(why_enc_seg_table),
                                  "%s: the reason for not comparing this segment is %s",
                                  want->Name, enc->SkipWhy ? "set" : "missing");
                    break;
                }
                /* 编码段的名字与解码段不重名：同一个名字只认一类。 */
                if (ro_segment_find(want->Name) >= 0) {
                    enc_seg_table = 0;
                    ro_stream_why(why_enc_seg_table, sizeof(why_enc_seg_table),
                                  "%s: a decode segment of that name exists too", want->Name);
                    break;
                }
            }
        }
    }

    /* HEVC 六段：接在 H.264 七段之后，段名与次序与编码探针 -dump 的 HEVC 一段相同；单元 3、
     * 格式 0x101、没有取包回调；hevc_intra_352x288 带不比的原因，其余五段没有。 */
    {
        int count = (int)(sizeof(k_ro_enc_h265_want) / sizeof(k_ro_enc_h265_want[0]));

        if (count != (int)VPC_H265_SEG_MAX) {
            enc_seg_table_hevc = 0;
            ro_stream_why(why_enc_seg_table_hevc, sizeof(why_enc_seg_table_hevc),
                          "the expectation covers %d segment(s), the plan gives %d", count,
                          (int)VPC_H265_SEG_MAX);
        } else {
            int i;

            for (i = 0; i < count; i++) {
                const RoEncH265Want *want = &k_ro_enc_h265_want[i];
                const RoSegment *seg = ro_enc_segment_at((int)VPC_SEG_MAX + i);
                const RoEncSegment *enc = ro_enc_segment_of(seg);

                if (!enc || !seg || strcmp(seg->Name, want->Name) != 0 ||
                    strcmp(enc->Name, want->Name) != 0 || seg->Unit != 3 ||
                    seg->Format != 0x101 || seg->Coding != RO_CODING_HEVC || seg->Open) {
                    enc_seg_table_hevc = 0;
                    ro_stream_why(why_enc_seg_table_hevc, sizeof(why_enc_seg_table_hevc),
                                  "encode segment %d is \"%s\" (unit %d, format 0x%03X), expected "
                                  "\"%s\" (unit 3, format 0x101, no packet source)",
                                  (int)VPC_SEG_MAX + i, seg ? seg->Name : "?", seg ? seg->Unit : 0,
                                  seg ? (unsigned)seg->Format : 0u, want->Name);
                    break;
                }
                if (!ro_enc_h265_want_check(enc, want, why_enc_seg_table_hevc,
                                            sizeof(why_enc_seg_table_hevc))) {
                    enc_seg_table_hevc = 0;
                    break;
                }
                if ((strcmp(want->Name, "hevc_intra_352x288") == 0) != (enc->SkipWhy != NULL)) {
                    enc_seg_table_hevc = 0;
                    ro_stream_why(why_enc_seg_table_hevc, sizeof(why_enc_seg_table_hevc),
                                  "%s: the reason for not comparing this segment is %s",
                                  want->Name, enc->SkipWhy ? "set" : "missing");
                    break;
                }
                if (ro_segment_find(want->Name) >= 0) {
                    enc_seg_table_hevc = 0;
                    ro_stream_why(why_enc_seg_table_hevc, sizeof(why_enc_seg_table_hevc),
                                  "%s: a decode segment of that name exists too", want->Name);
                    break;
                }
            }
        }
    }

    /* JPEG 三段：接在 HEVC 六段之后，段名、尺寸、行距、每帧作业数与质量与编码探针 -jdump
     * 的三段相同；单元 6、格式 0x402、没有取包回调；jpege_single_1920x1080 带不比的原因，
     * 另两段没有。 */
    {
        int count = (int)(sizeof(k_ro_enc_jpeg_want) / sizeof(k_ro_enc_jpeg_want[0]));

        if (count != RO_ENC_JPEG_SEG_MAX) {
            enc_seg_table_jpeg = 0;
            ro_stream_why(why_enc_seg_table_jpeg, sizeof(why_enc_seg_table_jpeg),
                          "the expectation covers %d segment(s), the table has %d", count,
                          (int)RO_ENC_JPEG_SEG_MAX);
        } else {
            int i;

            for (i = 0; i < count; i++) {
                const RoEncJpegWant *want = &k_ro_enc_jpeg_want[i];
                const RoSegment *seg =
                    ro_enc_segment_at((int)(VPC_SEG_MAX + VPC_H265_SEG_MAX) + i);
                const RoEncSegment *enc = ro_enc_segment_of(seg);
                const RoEncFrame *f = enc ? &enc->Frame[0] : NULL;

                if (!enc || !seg || strcmp(seg->Name, want->Name) != 0 ||
                    strcmp(enc->Name, want->Name) != 0 || seg->Unit != 6 ||
                    seg->Format != 0x402 || seg->Coding != RO_CODING_MJPEG || seg->Open ||
                    seg->Next || seg->Close || enc->Frames != 1) {
                    enc_seg_table_jpeg = 0;
                    ro_stream_why(why_enc_seg_table_jpeg, sizeof(why_enc_seg_table_jpeg),
                                  "encode segment %d is \"%s\" (unit %d, format 0x%03X, %d frame(s)), "
                                  "expected \"%s\" (unit 6, format 0x402, 1 frame, no packet source)",
                                  (int)(VPC_SEG_MAX + VPC_H265_SEG_MAX) + i,
                                  seg ? seg->Name : "?", seg ? seg->Unit : 0,
                                  seg ? (unsigned)seg->Format : 0u, enc ? enc->Frames : 0,
                                  want->Name);
                    break;
                }
                if (f->Width != want->Width || f->Height != want->Height ||
                    f->HorStride != want->HorStride || f->VerStride != want->VerStride ||
                    !f->Intra || enc->JpegQuality != want->Quality ||
                    enc->JobsPerFrame != want->JobsPerFrame) {
                    enc_seg_table_jpeg = 0;
                    ro_stream_why(why_enc_seg_table_jpeg, sizeof(why_enc_seg_table_jpeg),
                                  "%s: %dx%d stride %dx%d quality %d jobs %d intra %d; the dump "
                                  "gives %dx%d stride %dx%d quality %d jobs %d intra 1", want->Name,
                                  f->Width, f->Height, f->HorStride, f->VerStride,
                                  enc->JpegQuality, enc->JobsPerFrame, f->Intra, want->Width,
                                  want->Height, want->HorStride, want->VerStride, want->Quality,
                                  want->JobsPerFrame);
                    break;
                }
                if (want->Skip != (enc->SkipWhy != NULL)) {
                    enc_seg_table_jpeg = 0;
                    ro_stream_why(why_enc_seg_table_jpeg, sizeof(why_enc_seg_table_jpeg),
                                  "%s: the reason for not comparing this segment is %s",
                                  want->Name, enc->SkipWhy ? "set" : "missing");
                    break;
                }
                if (ro_segment_find(want->Name) >= 0) {
                    enc_seg_table_jpeg = 0;
                    ro_stream_why(why_enc_seg_table_jpeg, sizeof(why_enc_seg_table_jpeg),
                                  "%s: a decode segment of that name exists too", want->Name);
                    break;
                }
            }
        }
    }


    /* ROI 四段：接在 JPEG 三段之后，段名、格式、模式、帧 QP、四个上下限与两帧的矩形与编码
     * 探针 -rdump 的八行相同；单元 3、没有取包回调、不比的原因不设。 */
    {
        int count = (int)(sizeof(k_ro_enc_roi_want) / sizeof(k_ro_enc_roi_want[0]));

        if (count != RO_ENC_ROI_SEG_MAX) {
            enc_seg_table_roi = 0;
            ro_stream_why(why_enc_seg_table_roi, sizeof(why_enc_seg_table_roi),
                          "the expectation covers %d segment(s), the table has %d", count,
                          (int)RO_ENC_ROI_SEG_MAX);
        } else {
            int k;

            for (k = 0; k < count; k++) {
                const RoEncRoiWant *want = &k_ro_enc_roi_want[k];
                int index = (int)(VPC_SEG_MAX + VPC_H265_SEG_MAX + RO_ENC_JPEG_SEG_MAX) + k;
                const RoSegment *seg = ro_enc_segment_at(index);
                const RoEncSegment *enc = ro_enc_segment_of(seg);
                int frame;

                if (!enc || !seg || strcmp(seg->Name, want->Name) != 0 ||
                    strcmp(enc->Name, want->Name) != 0 || seg->Unit != 3 ||
                    seg->Format != want->Format || seg->Coding != enc->Coding || seg->Open ||
                    enc->Frames != 2 || enc->JobsPerFrame != 1 || enc->RoiMode != want->Mode ||
                    enc->RoiQpMin != want->QpMin || enc->RoiQpMax != want->QpMax ||
                    enc->SkipWhy != NULL) {
                    enc_seg_table_roi = 0;
                    ro_stream_why(why_enc_seg_table_roi, sizeof(why_enc_seg_table_roi),
                                  "encode segment %d is \"%s\" (unit %d, format 0x%03X, %d frame(s), "
                                  "roi mode %d, qp range %d..%d), expected \"%s\" (unit 3, format "
                                  "0x%03X, 2 frames, roi mode %d, qp range %d..%d)", index,
                                  seg ? seg->Name : "?", seg ? seg->Unit : 0,
                                  seg ? (unsigned)seg->Format : 0u, enc ? enc->Frames : 0,
                                  enc ? enc->RoiMode : 0, enc ? enc->RoiQpMin : 0,
                                  enc ? enc->RoiQpMax : 0, want->Name, (unsigned)want->Format,
                                  want->Mode, want->QpMin, want->QpMax);
                    break;
                }

                for (frame = 0; frame < 2; frame++) {
                    const RoEncFrame *f = &enc->Frame[frame];

                    if (f->Width != want->Width || f->Height != want->Height ||
                        f->HorStride != want->HorStride || f->VerStride != want->VerStride ||
                        f->Qp != want->Qp || f->Intra != (frame == 0) ||
                        f->RoiX != want->Rect[frame][0] || f->RoiY != want->Rect[frame][1] ||
                        f->RoiW != want->Rect[frame][2] || f->RoiH != want->Rect[frame][3] ||
                        f->RoiQp != want->Rect[frame][4]) {
                        enc_seg_table_roi = 0;
                        ro_stream_why(why_enc_seg_table_roi, sizeof(why_enc_seg_table_roi),
                                      "%s frame %d: %dx%d stride %dx%d qp %d intra %d rect "
                                      "%d,%d %dx%d value %d; the dump gives %dx%d stride %dx%d qp "
                                      "%d intra %d rect %d,%d %dx%d value %d", want->Name, frame,
                                      f->Width, f->Height, f->HorStride, f->VerStride, f->Qp,
                                      f->Intra, f->RoiX, f->RoiY, f->RoiW, f->RoiH, f->RoiQp,
                                      want->Width, want->Height, want->HorStride, want->VerStride,
                                      want->Qp, (frame == 0), want->Rect[frame][0],
                                      want->Rect[frame][1], want->Rect[frame][2],
                                      want->Rect[frame][3], want->Rect[frame][4]);
                        break;
                    }
                }
                if (!enc_seg_table_roi)
                    break;
                if (ro_segment_find(want->Name) >= 0) {
                    enc_seg_table_roi = 0;
                    ro_stream_why(why_enc_seg_table_roi, sizeof(why_enc_seg_table_roi),
                                  "%s: a decode segment of that name exists too", want->Name);
                    break;
                }
            }
        }
    }

    /* QP 图区域：相对段帧 0 一个区域（矩形 P，模式 0，取值 −6）；绝对段帧 1 两个区域，先盖满
     * 全图的 1920×1080（模式 1，取值 30 = 帧 QP），再矩形 Q（模式 1，取值 22）。两个段都取
     * H.264 的相对段与绝对段。 */
    {
        static const struct {
            const char *Name;
            int         Frame;
            int         Count;
            int         Region[2][7];   /* x、y、宽、高、强制帧内、QP 模式、取值 */
        } k_cases[] = {
            { "roi_h264_rel_1920x1080", 0, 1, { { 128, 64, 256, 128, 0, 0, -6 } } },
            { "roi_h264_abs_1920x1080", 1, 2, { { 0, 0, 1920, 1080, 0, 1, 30 },
                                                { 80, 96, 112, 48, 0, 1, 22 } } },
        };
        int c;

        for (c = 0; c < (int)(sizeof(k_cases) / sizeof(k_cases[0])); c++) {
            const RoSegment *seg = ro_segment_lookup(k_cases[c].Name);
            const RoEncSegment *enc = seg ? ro_enc_segment_of(seg) : NULL;
            RoEncRoiRegion regions[RO_ENC_ROI_REGION_MAX];
            char reason[192] = "";
            int count;

            count = ro_enc_roi_regions(enc, k_cases[c].Frame, regions, RO_ENC_ROI_REGION_MAX,
                                       reason, sizeof(reason));
            if (count != k_cases[c].Count) {
                enc_roi_regions = 0;
                ro_stream_why(why_enc_roi_regions, sizeof(why_enc_roi_regions),
                              "%s frame %d: %d region(s), %d expected%s%s", k_cases[c].Name,
                              k_cases[c].Frame, count, k_cases[c].Count, reason[0] ? "; " : "",
                              reason);
                break;
            }
            for (i = 0; i < count; i++) {
                const int *want = k_cases[c].Region[i];
                const RoEncRoiRegion *got = &regions[i];

                if (got->X != want[0] || got->Y != want[1] || got->W != want[2] ||
                    got->H != want[3] || got->ForceIntra != want[4] ||
                    got->QpMode != want[5] || got->QpVal != want[6]) {
                    enc_roi_regions = 0;
                    ro_stream_why(why_enc_roi_regions, sizeof(why_enc_roi_regions),
                                  "%s frame %d region %d: %d,%d %dx%d force_intra %d mode %d qp %d; "
                                  "the dump gives %d,%d %dx%d force_intra %d mode %d qp %d",
                                  k_cases[c].Name, k_cases[c].Frame, i, got->X, got->Y, got->W,
                                  got->H, got->ForceIntra, got->QpMode, got->QpVal, want[0],
                                  want[1], want[2], want[3], want[4], want[5], want[6]);
                    break;
                }
            }
            if (!enc_roi_regions)
                break;
        }
    }

    /* 图样的两块 CRC32：图样 A、176x144、帧 0 与图样 B、352x288、帧 1，取自同一函数在
     * 编码探针一侧算出的值（由编码探针一侧同一函数算出）。 */
    {
        static const struct {
            const char *Name;
            int         Frame;
            uint32_t    LumaCrc;
            uint32_t    ChromaCrc;
        } want[] = {
            { "base_176x144", 0, 0x9B099015u, 0xA459A474u },
            { "main_352x288", 1, 0x74C79B6Du, 0x01D18974u },
        };
        uint8_t *buf = malloc(4096u * 2304u * 3u / 2u);
        int i;

        if (!buf) {
            enc_fill_pattern = 0;
            ro_stream_why(why_enc_fill_pattern, sizeof(why_enc_fill_pattern),
                          "no memory for a 4096x2304 NV12 frame");
        } else {
            for (i = 0; enc_fill_pattern && i < (int)(sizeof(want) / sizeof(want[0])); i++) {
                const RoSegment *seg = ro_segment_lookup(want[i].Name);
                uint32_t luma_crc;
                uint32_t chroma_crc;

                if (!seg || !ro_enc_segment_of(seg)) {
                    enc_fill_pattern = 0;
                    ro_stream_why(why_enc_fill_pattern, sizeof(why_enc_fill_pattern),
                                  "%s: no encode segment of that name", want[i].Name);
                    break;
                }
                ro_enc_frame_crc(seg, want[i].Frame, buf,
                                 4096u * 2304u * 3u / 2u, &luma_crc, &chroma_crc);
                if (luma_crc != want[i].LumaCrc || chroma_crc != want[i].ChromaCrc) {
                    enc_fill_pattern = 0;
                    ro_stream_why(why_enc_fill_pattern, sizeof(why_enc_fill_pattern),
                                  "%s frame %d: luma CRC32 0x%08X chroma 0x%08X, expected 0x%08X "
                                  "and 0x%08X", want[i].Name, want[i].Frame, (unsigned)luma_crc,
                                  (unsigned)chroma_crc, (unsigned)want[i].LumaCrc,
                                  (unsigned)want[i].ChromaCrc);
                }
            }
            free(buf);
        }
    }

    /* hevc_1918x1078 的两块 CRC32：图样 A、1,918×1,078、行距 1,920、对齐高 1,088、帧 0。
     * 期望值取自同一函数在编码探针一侧算出的值（由编码探针一侧同一函数算出）：可见宽高不是
     * 16 的倍数，行距与对齐高多出的字节因此也进 CRC32，取法与 ro_enc_frame_crc 相同。 */
    {
        const RoSegment *seg = ro_segment_lookup("hevc_1918x1078");
        uint8_t *buf = malloc(4096u * 2304u * 3u / 2u);

        if (!seg || !ro_enc_segment_of(seg)) {
            enc_fill_1918 = 0;
            ro_stream_why(why_enc_fill_1918, sizeof(why_enc_fill_1918),
                          "hevc_1918x1078: no encode segment of that name");
        } else if (!buf) {
            enc_fill_1918 = 0;
            ro_stream_why(why_enc_fill_1918, sizeof(why_enc_fill_1918),
                          "no memory for a 4096x2304 NV12 frame");
        } else {
            uint32_t luma_crc;
            uint32_t chroma_crc;

            ro_enc_frame_crc(seg, 0, buf, 4096u * 2304u * 3u / 2u, &luma_crc, &chroma_crc);
            if (luma_crc != 0xE9818405u || chroma_crc != 0x03661F54u) {
                enc_fill_1918 = 0;
                ro_stream_why(why_enc_fill_1918, sizeof(why_enc_fill_1918),
                              "hevc_1918x1078 frame 0: luma CRC32 0x%08X chroma 0x%08X, expected "
                              "0xE9818405 and 0x03661F54", (unsigned)luma_crc, (unsigned)chroma_crc);
            }
            free(buf);
        }
    }

    ro_check(report, "segment-names-unique", unique && k_ro_segment_count == 58,
             "the table does not hold 58 segments with distinct names");
    ro_check(report, "segment-format-fields", fields, why_fields);
    ro_check(report, "stream-av1-packets", av1_packets, why_av1);
    ro_check(report, "stream-hevc-length", hevc_length, why_hevc);
    ro_check(report, "segment-mpeg2-fields", mpeg_fields, why_mpeg);
    ro_check(report, "stream-mpeg4-whole", mpeg4_whole, why_mpeg4);
    ro_check(report, "stream-vp8-packets", vp8_packets, why_vp8);
    ro_check(report, "stream-jpeg-big", jpeg_big, why_jpeg_big);
    ro_check(report, "stream-jpeg-buffer", jpeg_buffer, why_jpeg_buffer);
    ro_check(report, "file-ivf-vp9", ivf_vp9, why_ivf_vp9);
    ro_check(report, "file-ivf-av1", ivf_av1, why_ivf_av1);
    ro_check(report, "file-webm-vp9", webm_vp9, why_webm_vp9);
    ro_check(report, "file-annexb", annexb, why_annexb);
    ro_check(report, "file-container-mismatch", container_mismatch, why_container_mismatch);
    ro_check(report, "file-missing", file_missing, why_file_missing);
    ro_check(report, "enc-seg-table", enc_seg_table, why_enc_seg_table);
    ro_check(report, "enc-seg-table-hevc", enc_seg_table_hevc, why_enc_seg_table_hevc);
    ro_check(report, "enc-seg-table-jpeg", enc_seg_table_jpeg, why_enc_seg_table_jpeg);
    ro_check(report, "enc-seg-table-roi", enc_seg_table_roi, why_enc_seg_table_roi);
    ro_check(report, "enc-roi-regions", enc_roi_regions, why_enc_roi_regions);
    ro_check(report, "enc-fill-pattern", enc_fill_pattern, why_enc_fill_pattern);
    ro_check(report, "enc-fill-pattern-1918", enc_fill_1918, why_enc_fill_1918);
    return 0;
}

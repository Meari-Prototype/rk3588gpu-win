/*
 * mjpgtest_sys.h：没有设备管理器时的解码路径（mjpgdev.h 的 MjsPickAdapter 与 MjsCopyRowsToSample）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 用例（期望值来自"系统内存输出"一节 [VID-ENC-MJMFT]）：
 * - 逐行拷贝 NV12：228x150，源面行距 256（比名义行距 228 多 28 字节的填充），色度层从 256 × 150
 *   开始。源的有效区按行号与列号生成，填充字节写成 0xA5；期望目标面行距 256（MFCreate2DMediaBuffer
 *   把 NV12 的行距按 64 字节向上对齐，这里按对齐后的实际行距核对）、连续字节 51,300、物理长度
 *   够放下 225 行 × 256 字节，亮度与色度的每个字节都等于按行列算出的值（拷贝不读源面的填充、
 *   也不越过名义行距 228 的字节）。
 * - 逐行拷贝 YUY2：1280x720，源面行距 2,560 + 256 = 2,816；期望行距 2,560（已是 64 的倍数）、
 *   样本 1,843,200 字节，逐字节相同。
 * - 选适配器：三个适配器的读数（0 不报，1 报，2 报），不给 LUID 时选 1；LUID 指向 2 时选 2；
 *   LUID 指向不报的 0 时返回 MF_E_INVALIDMEDIATYPE，并写一行适配器 0 的读数（mjpeg420=0 nv12=0）。
 * - 选适配器的类型规则（开发板实测的类型值：虚拟显示器 0x342、本 GPU 0x10b）：间接显示设备与不能
 *   渲染的适配器跳过、不参与选择，写一行 not-render；类型查询失败的仍是候选，写一行状态码，打开行写
 *   type unknown；客户写了 MFT_ENUM_ADAPTER_LUID 时按原样使用它（类型不符也只写一行）。
 * - 重开失败的两类（MjsReopenKind）：选适配器一步按那一行的 ProbeHr（建出设备并读到能力）分，读能力
 *   一步按 MjdLostKind 分，建设备与建池两步都是"设备还没有回来"。
 *
 * 拷贝的两项用真实的 MFCreate2DMediaBuffer 与 IMF2DBuffer，只把"已映射的源面"按参数造出来；
 * 选适配器一项只填 MJD_ADAPTER 表，不建设备。本文件只被 mjpgtool.c 包含一次，实现函数带 static。
 * 不写盘、不写注册表。
 */
#ifndef MJPGTEST_SYS_H
#define MJPGTEST_SYS_H

#include "mjpgdev.h"
#include "mjpgtest_log.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>
#include <mfapi.h>
#include <mfobjects.h>

/* 源面的填充字节：与有效区分开，拷贝读到它、或写进目标面的越多，用例越容易发现。 */
#define MJT_SYS_FILL 0xA5u

/* 亮度与色度的期望值都按行号与列号算，不从被核对的那份拷贝抄。 */
static unsigned char
mjt_sys_luma_byte(UINT32 row, UINT32 column)
{
    return (unsigned char)((row * 17u + column * 3u) & 0xFFu);
}

static unsigned char
mjt_sys_chroma_byte(UINT32 row, UINT32 column)
{
    return (unsigned char)((row * 29u + column * 5u + 0x40u) & 0xFFu);
}

static unsigned char
mjt_sys_yuy2_byte(UINT32 row, UINT32 column)
{
    return (unsigned char)((row * 7u + column * 9u) & 0xFFu);
}

/* 目标面（IMF2DBuffer 给出）与期望值的逐字节比较。返回第一个不同的字节，全部相同时返回 0，
 * 位置写进 *row 与 *column（行号相对目标面，NV12 的色度行从 h2 起）。 */
static int
mjt_sys_compare(UINT32 lumaRows, UINT32 chromaRows, UINT32 rowBytes, LONG pitch, const BYTE *data,
                unsigned char (*luma)(UINT32, UINT32), unsigned char (*chroma)(UINT32, UINT32), UINT32 *rowOut,
                UINT32 *columnOut, int *chromaOut)
{
    UINT32 row, column;
    int isChroma = 0;

    *rowOut = 0u;
    *columnOut = 0u;
    *chromaOut = 0;
    for (row = 0u; row < lumaRows + chromaRows; row++) {
        isChroma = row >= lumaRows;
        for (column = 0u; column < rowBytes; column++) {
            unsigned char want = isChroma ? chroma(row - lumaRows, column) : luma(row, column);
            unsigned char got = data[(size_t)row * (size_t)pitch + column];

            if (got != want) {
                *rowOut = row;
                *columnOut = column;
                *chromaOut = isChroma;
                return (int)(got - want);
            }
        }
    }
    return 0;
}

/* 一类输出（NV12 或 YUY2）的逐行拷贝：造源面、调用 MjsCopyRowsToSample、读目标面的行距与内容。 */
static void
mjt_sys_case_copy(MjtReport *report, UINT32 width, UINT32 height, UINT32 fill, DXGI_FORMAT format,
                  const char *name)
{
    MJT_GEOM geom;
    uint8_t *source = NULL;
    IMFSample *sample = NULL;
    IMFMediaBuffer *buffer = NULL;
    IMF2DBuffer *buffer2d = NULL;
    BYTE *data = NULL;
    LONG pitch = 0;
    DWORD contiguous = 0;
    UINT32 sourcePitch, lumaRows, chromaRows, rowBytes, columns, x, y, row = 0u, column = 0u;
    int chromaAt = 0, firstDiff;
    size_t sourceBytes;
    char prefix[80];
    HRESULT hr;
    int ok;

    memset(&geom, 0, sizeof(geom));
    if (!MjtOutputGeometry(width, height,
                           format == DXGI_FORMAT_NV12 ? &MFVideoFormat_NV12 : &MFVideoFormat_YUY2, &geom)) {
        MjtCheck(report, "sys.setup", 0, "the %s geometry was not accepted", name);
        return;
    }
    sourcePitch = 2u * width + fill;
    lumaRows = geom.H2;
    chromaRows = format == DXGI_FORMAT_NV12 ? geom.H2 / 2u : 0u;
    rowBytes = geom.Stride;
    /* NV12 每行 w2 字节，YUY2 每行 2*w2 字节（一行就是一整行的字节数）。 */
    columns = rowBytes;
    sourceBytes = (size_t)sourcePitch * (size_t)(lumaRows + chromaRows);
    snprintf(prefix, sizeof(prefix), "sys.copy-%s", name);

    source = (uint8_t *)malloc(sourceBytes);
    if (source == NULL) {
        MjtCheck(report, prefix, 0, "out of memory for a %zu-byte source", sourceBytes);
        return;
    }
    memset(source, (int)MJT_SYS_FILL, sourceBytes);
    for (y = 0u; y < lumaRows; y++) {
        for (x = 0u; x < columns; x++) {
            source[(size_t)y * sourcePitch + x] =
                format == DXGI_FORMAT_NV12 ? mjt_sys_luma_byte(y, x) : mjt_sys_yuy2_byte(y, x);
        }
    }
    for (y = 0u; y < chromaRows; y++) {
        for (x = 0u; x < columns; x++) {
            source[(size_t)(lumaRows + y) * sourcePitch + x] = mjt_sys_chroma_byte(y, x);
        }
    }

    hr = MjsCopyRowsToSample(source, sourcePitch, &geom, format, &sample);
    ok = SUCCEEDED(hr) && sample != NULL;
    MjtCheck(report, prefix, ok, "MjsCopyRowsToSample hr=0x%08lX", (unsigned long)hr);
    if (ok) {
        ok = SUCCEEDED(IMFSample_GetBufferByIndex(sample, 0u, &buffer)) && buffer != NULL;
        MjtCheck(report, "sys.copy-buffer", ok, "%s: the sample has no buffer", name);
    }
    if (ok) {
        ok = SUCCEEDED(IMFMediaBuffer_QueryInterface(buffer, &IID_IMF2DBuffer, (void **)&buffer2d)) &&
             buffer2d != NULL;
        MjtCheck(report, "sys.copy-2d", ok, "%s: the buffer has no IMF2DBuffer", name);
    }
    if (ok) {
        ok = SUCCEEDED(IMF2DBuffer_GetContiguousLength(buffer2d, &contiguous));
        MjtCheck(report, "sys.copy-sample-size", ok && contiguous == geom.SampleSize,
                 "%s: contiguous length %lu, want %lu (w2=%lu h2=%lu stride=%lu)", name,
                 (unsigned long)contiguous, (unsigned long)geom.SampleSize, (unsigned long)geom.W2,
                 (unsigned long)geom.H2, (unsigned long)geom.Stride);
    }
    if (ok) {
        DWORD maxLen = 0;
        LONG wantPitch = (LONG)(((geom.Stride + 63u) & ~63u));

        ok = SUCCEEDED(IMF2DBuffer_Lock2D(buffer2d, &data, &pitch)) && data != NULL;
        /* MFCreate2DMediaBuffer 对 NV12 的行距按 64 字节向上对齐：名义行距 228 时给 256
         * （开发机实测：300→320、640→640、1000→1024、3000→3008；YUY2 的 2,560 已是 64 的倍数）。
         * 连续字节（GetContiguousLength）仍是名义的 w2*h2*3/2 = 51,300，物理长度（GetMaxLength）
         * 按对齐后的行距算，够放下全部行。 */
        MjtCheck(report, "sys.copy-pitch", ok && pitch == wantPitch, "%s: pitch %ld, want %ld (64-byte aligned)",
                 name, pitch, wantPitch);
        (void)IMFMediaBuffer_GetMaxLength(buffer, &maxLen);
        MjtCheck(report, "sys.copy-maxlen", maxLen >= (DWORD)((size_t)wantPitch * (lumaRows + chromaRows)),
                 "%s: max length %lu, the %ld-byte pitch of %lu row(s) needs %zu", name, (unsigned long)maxLen,
                 wantPitch, (unsigned long)(lumaRows + chromaRows), (size_t)wantPitch * (lumaRows + chromaRows));
    }
    if (ok) {
        /* 目标面的实际行距由 Lock2D 给出（NV12 是 64 字节对齐后的 256，YUY2 是 2,560），
         * 逐字节核对按这个行距读。 */
        firstDiff = mjt_sys_compare(lumaRows, chromaRows, rowBytes, pitch, data,
                                    format == DXGI_FORMAT_NV12 ? mjt_sys_luma_byte : mjt_sys_yuy2_byte,
                                    mjt_sys_chroma_byte, &row, &column, &chromaAt);
        MjtCheck(report, "sys.copy-bytes", firstDiff == 0,
                 "%s: the %s byte at row %lu column %lu differs", name, chromaAt ? "chroma" : "luma",
                 (unsigned long)row, (unsigned long)column);
        (void)IMF2DBuffer_Unlock2D(buffer2d);
    }
    if (buffer2d != NULL) {
        IMF2DBuffer_Release(buffer2d);
    }
    if (buffer != NULL) {
        IMFMediaBuffer_Release(buffer);
    }
    if (sample != NULL) {
        IMFSample_Release(sample);
    }
    free(source);
}

/* 三个适配器的读数：0 不报 profile，1 与 2 都报并且收 NV12。三个都是能渲染、不是间接显示设备的
 * 硬件适配器（类型位 0x10b = RenderSupported、DisplaySupported、PostDevice、ACGSupported，
 * 开发板实测本 GPU 的类型值）；建出设备并读到了能力的记 ProbeHr = S_OK。 */
static void
mjt_sys_fill_adapters(MJD_ADAPTER *rows)
{
    UINT32 i;

    memset(rows, 0, 3u * sizeof(MJD_ADAPTER));
    rows[0].Index = 0u;
    rows[0].Luid.HighPart = 0x1234;
    rows[0].Luid.LowPart = 0x10u;
    rows[0].Report = 0;
    rows[0].Nv12 = 0;
    rows[1].Index = 1u;
    rows[1].Luid.HighPart = 0x1234;
    rows[1].Luid.LowPart = 0x11u;
    rows[1].Report = 1;
    rows[1].Nv12 = 1;
    rows[2].Index = 2u;
    rows[2].Luid.HighPart = 0x1234;
    rows[2].Luid.LowPart = 0x12u;
    rows[2].Report = 1;
    rows[2].Nv12 = 1;
    for (i = 0u; i < 3u; i++) {
        rows[i].TypeOk = 1;
        rows[i].TypeBits = 0x10Bu;
        rows[i].ProbeHr = S_OK;
    }
}

static void
mjt_sys_case_pick(MjtReport *report)
{
    MJD_ADAPTER rows[3];
    UINT32 index = 99u;
    HRESULT hr;

    mjt_sys_fill_adapters(rows);
    hr = MjsPickAdapter(rows, 3u, NULL, &index);
    MjtCheck(report, "sys.pick-order", SUCCEEDED(hr) && index == 1u,
             "MjsPickAdapter without a LUID gave hr=0x%08lX index=%lu (want index 1 | first reporting)",
             (unsigned long)hr, (unsigned long)index);
}

static void
mjt_sys_case_pick_luid(MjtReport *report)
{
    MJD_ADAPTER rows[3];
    UINT32 index = 99u;
    HRESULT hr;

    mjt_sys_fill_adapters(rows);
    hr = MjsPickAdapter(rows, 3u, &rows[2].Luid, &index);
    MjtCheck(report, "sys.pick-luid", SUCCEEDED(hr) && index == 2u,
             "MjsPickAdapter with the LUID of adapter 2 gave hr=0x%08lX index=%lu (want index 2)",
             (unsigned long)hr, (unsigned long)index);
}

static void
mjt_sys_case_pick_luid_unsupported(MjtReport *report)
{
    MJD_ADAPTER rows[3];
    UINT32 index = 99u;
    HRESULT hr;
    int ok;

    mjt_log_begin(0);
    mjt_sys_fill_adapters(rows);
    hr = MjsPickAdapter(rows, 3u, &rows[0].Luid, &index);
    MjtCheck(report, "sys.pick-luid-unsupported", hr == MF_E_INVALIDMEDIATYPE,
             "MjsPickAdapter with the LUID of adapter 0 gave hr=0x%08lX (want 0x%08lX)",
             (unsigned long)hr, (unsigned long)MF_E_INVALIDMEDIATYPE);
    ok = g_mjt_log_capture.count >= 1u && mjt_log_has(0, "adapter 0") &&
         mjt_log_has(0, "mjpeg420=0") && mjt_log_has(0, "nv12=0");
    MjtCheck(report, "sys.pick-luid-log", ok,
             "the reason line does not hold adapter 0 and its readings (mjpeg420=0 nv12=0)");
}

/* 日志里含某个片段的行数（选适配器的原因行与打开行按它核对）。 */
static unsigned long
mjt_sys_log_count(const char *needle)
{
    unsigned long i, count = 0u;

    for (i = 0u; i < g_mjt_log_capture.count; i++) {
        if (strstr(g_mjt_log_capture.lines[i], needle) != NULL) {
            count++;
        }
    }
    return count;
}

/* 开发板实测的两行：LUID 0:00CA3B68 的虚拟显示器在序号 0，类型 0x342；本 GPU 是
 * 序号 1，类型 0x10b）。两行都报 MJPEG 4:2:0 且收 NV12，只有类型分得开：选择必须跳过序号 0、
 * 选序号 1，并写一行 not-render。 */
static void
mjt_sys_fill_board53(MJD_ADAPTER *rows, UINT32 gpuLow)
{
    memset(rows, 0, 2u * sizeof(MJD_ADAPTER));
    rows[0].Index = 0u;
    rows[0].Luid.HighPart = 0;
    rows[0].Luid.LowPart = 0x00CA3B68u;
    rows[0].Report = 1;
    rows[0].Nv12 = 1;
    rows[0].TypeOk = 1;
    rows[0].TypeBits = 0x342u;   /* 开发板实测：间接显示设备，RenderSupported 为 0 */
    rows[0].ProbeHr = S_OK;
    rows[1].Index = 1u;
    rows[1].Luid.HighPart = 0;
    rows[1].Luid.LowPart = gpuLow;
    rows[1].Report = 1;
    rows[1].Nv12 = 1;
    rows[1].TypeOk = 1;
    rows[1].TypeBits = 0x10Bu;   /* 开发板实测：本 GPU */
    rows[1].ProbeHr = S_OK;
}

/* 开发板实测的类型值决定选择：重启前选序号 1（改前选序号 0）、并写一行 not-render；重启之后本 GPU
 * 的 LUID 变了也选序号 1。 */
static void
mjt_sys_case_pick_board(MjtReport *report)
{
    MJD_ADAPTER rows[2];
    UINT32 index = 99u;
    HRESULT hr;

    mjt_log_begin(0);
    mjt_sys_fill_board53(rows, 0x00CA069Au);
    hr = MjsPickAdapter(rows, 2u, NULL, &index);
    MjtCheck(report, "sys.pick-board-53", SUCCEEDED(hr) && index == 1u,
             "MjsPickAdapter gave hr=0x%08lX index=%lu (want index 1: adapter 0 is an indirect display device)",
             (unsigned long)hr, (unsigned long)index);
    MjtCheck(report, "sys.pick-board-53-skip-line",
             mjt_sys_log_count("adapter 0 (luid=0-13253480) is skipped") == 1u &&
                 mjt_sys_log_count("type=0x342 RenderSupported=0 IndirectDisplayDevice=1") == 1u,
             "the skip line of adapter 0 is missing or wrong (%lu skipped line(s))",
             mjt_sys_log_count("is skipped"));

    mjt_log_begin(0);
    mjt_sys_fill_board53(rows, 0x00CCFCCAu);   /* 开发板实测：重启之后本 GPU 的 LUID */
    index = 99u;
    hr = MjsPickAdapter(rows, 2u, NULL, &index);
    MjtCheck(report, "sys.pick-board-after-restart", SUCCEEDED(hr) && index == 1u,
             "after the restart MjsPickAdapter gave hr=0x%08lX index=%lu (want index 1)",
             (unsigned long)hr, (unsigned long)index);
}

/* 重启进行中本 GPU 不在枚举里（只剩虚拟显示器那一行）：没有候选，分类是"设备还没有回来"。 */
static void
mjt_sys_case_pick_restarting(MjtReport *report)
{
    MJD_ADAPTER rows[2];
    UINT32 index = 99u;
    HRESULT hr;
    int kind;

    mjt_log_begin(0);
    mjt_sys_fill_board53(rows, 0x00CA069Au);
    hr = MjsPickAdapter(rows, 1u, NULL, &index);
    MjtCheck(report, "sys.pick-restarting", hr == MF_E_INVALIDMEDIATYPE && index == 99u,
             "MjsPickAdapter on the virtual display adapter alone gave hr=0x%08lX index=%lu (want 0x%08lX)",
             (unsigned long)hr, (unsigned long)index, (unsigned long)MF_E_INVALIDMEDIATYPE);
    kind = MjsReopenKind(rows, 1u, MJD_STEP_SELECT, hr);
    MjtCheck(report, "sys.kind-restarting", kind == MJD_REOPEN_WAIT,
             "MjsReopenKind gave %d (want %d: the device has not come back)", kind, MJD_REOPEN_WAIT);
}

/* 本 GPU 在枚举里但建不出设备（开发板实测的设备丢失码 0x887A0005）：没有候选，分类是"设备还没有
 * 回来"；建出设备而读不出 MJPEG 能力时分类是"设备回来了，不再给出当前输出"。 */
static void
mjt_sys_case_pick_probe_failed(MjtReport *report)
{
    MJD_ADAPTER rows[2];
    UINT32 index = 99u;
    HRESULT hr;
    int kind;

    mjt_log_begin(0);
    mjt_sys_fill_board53(rows, 0x00CCFCCAu);
    rows[1].Report = 0;
    rows[1].Nv12 = 0;
    rows[1].ProbeHr = DXGI_ERROR_DEVICE_REMOVED;
    hr = MjsPickAdapter(rows, 2u, NULL, &index);
    MjtCheck(report, "sys.pick-no-device", hr == MF_E_INVALIDMEDIATYPE,
             "MjsPickAdapter gave hr=0x%08lX (want 0x%08lX: no candidate builds a device)",
             (unsigned long)hr, (unsigned long)MF_E_INVALIDMEDIATYPE);
    kind = MjsReopenKind(rows, 2u, MJD_STEP_SELECT, hr);
    MjtCheck(report, "sys.kind-no-device", kind == MJD_REOPEN_WAIT,
             "MjsReopenKind gave %d (want %d: the device could not be built)", kind, MJD_REOPEN_WAIT);

    rows[1].ProbeHr = S_OK;   /* 建出设备、读到了能力，只是不报 MJPEG 4:2:0 且收 NV12 */
    index = 99u;
    hr = MjsPickAdapter(rows, 2u, NULL, &index);
    MjtCheck(report, "sys.pick-no-mjpeg", hr == MF_E_INVALIDMEDIATYPE,
             "MjsPickAdapter gave hr=0x%08lX (want 0x%08lX)", (unsigned long)hr,
             (unsigned long)MF_E_INVALIDMEDIATYPE);
    kind = MjsReopenKind(rows, 2u, MJD_STEP_SELECT, hr);
    MjtCheck(report, "sys.kind-no-mjpeg", kind == MJD_REOPEN_OUTPUT,
             "MjsReopenKind gave %d (want %d: the device is back without the MJPEG output)", kind,
             MJD_REOPEN_OUTPUT);
}

/* 只能显示、不能渲染的适配器（类型位 0x002 只有 DisplaySupported）：跳过，没有候选。 */
static void
mjt_sys_case_pick_display_only(MjtReport *report)
{
    MJD_ADAPTER rows[2];
    UINT32 index = 99u;
    HRESULT hr;
    int kind;

    mjt_log_begin(0);
    memset(rows, 0, sizeof(rows));
    rows[0].Index = 0u;
    rows[0].Luid.HighPart = 0;
    rows[0].Luid.LowPart = 0x00CA3B68u;
    rows[0].Report = 1;
    rows[0].Nv12 = 1;
    rows[0].TypeOk = 1;
    rows[0].TypeBits = 0x002u;
    rows[0].ProbeHr = S_OK;
    hr = MjsPickAdapter(rows, 1u, NULL, &index);
    MjtCheck(report, "sys.pick-display-only", hr == MF_E_INVALIDMEDIATYPE && index == 99u,
             "MjsPickAdapter gave hr=0x%08lX index=%lu (want failure: RenderSupported is 0)",
             (unsigned long)hr, (unsigned long)index);
    MjtCheck(report, "sys.pick-display-only-line",
             mjt_sys_log_count("RenderSupported=0 IndirectDisplayDevice=0") == 1u,
             "the skip line of the display-only adapter is missing (%lu skipped line(s))",
             mjt_sys_log_count("is skipped"));
    kind = MjsReopenKind(rows, 1u, MJD_STEP_SELECT, hr);
    MjtCheck(report, "sys.kind-display-only", kind == MJD_REOPEN_WAIT,
             "MjsReopenKind gave %d (want %d: the skipped adapter is not a candidate)", kind,
             MJD_REOPEN_WAIT);
}

/* 类型查询失败（状态取 STATUS_INVALID_PARAMETER 0xC000000D [SDK: shared/ntstatus.h 的
 * STATUS_INVALID_PARAMETER]）：仍是候选，写一行状态码，打开行写 type unknown。 */
static void
mjt_sys_case_pick_type_unknown(MjtReport *report)
{
    MJD_ADAPTER rows[2];
    char text[80];
    UINT32 index = 99u;
    HRESULT hr;

    mjt_log_begin(0);
    mjt_sys_fill_board53(rows, 0x00CCFCCAu);
    rows[0].TypeOk = 0;
    rows[0].TypeStatus = 0xC000000Du;
    hr = MjsPickAdapter(rows, 1u, NULL, &index);
    MjtCheck(report, "sys.pick-type-unknown", SUCCEEDED(hr) && index == 0u,
             "MjsPickAdapter gave hr=0x%08lX index=%lu (want index 0: an unreadable type stays a candidate)",
             (unsigned long)hr, (unsigned long)index);
    MjtCheck(report, "sys.pick-type-unknown-line",
             mjt_sys_log_count("KMTQAITYPE_ADAPTERTYPE could not be read (status=0xC000000D); it stays a "
                               "candidate") == 1u,
             "the type-unknown line is missing or written more than once (%lu such line(s))",
             mjt_sys_log_count("could not be read"));
    MjsAdapterText(0u, 0x00CCFCCAu, 0, text, sizeof(text));
    MjtCheck(report, "sys.adapter-text-unknown", strcmp(text, "luid=0-13434058, type unknown") == 0,
             "MjsAdapterText gave \"%s\" (want \"luid=0-13434058, type unknown\")", text);
    MjsAdapterText(0u, 0x00CCFCCAu, 1, text, sizeof(text));
    MjtCheck(report, "sys.adapter-text-render", strcmp(text, "luid=0-13434058, render") == 0,
             "MjsAdapterText gave \"%s\" (want \"luid=0-13434058, render\")", text);
}

/* 客户写了 MFT_ENUM_ADAPTER_LUID 而那个适配器是虚拟显示器（开发板上的第一个 LUID）：按客户的选择
 * 选序号 0，类型不符只写一行，不改选。 */
static void
mjt_sys_case_pick_client_luid(MjtReport *report)
{
    MJD_ADAPTER rows[2];
    UINT32 index = 99u;
    HRESULT hr;

    mjt_log_begin(0);
    mjt_sys_fill_board53(rows, 0x00CA069Au);
    hr = MjsPickAdapter(rows, 2u, &rows[0].Luid, &index);
    MjtCheck(report, "sys.pick-client-luid", SUCCEEDED(hr) && index == 0u,
             "MjsPickAdapter with the LUID of the virtual display gave hr=0x%08lX index=%lu (want index 0)",
             (unsigned long)hr, (unsigned long)index);
    MjtCheck(report, "sys.pick-client-luid-line", mjt_sys_log_count("is skipped") == 1u,
             "the client LUID did not write exactly one type line (%lu skipped line(s))",
             mjt_sys_log_count("is skipped"));
}

/* 重开失败的分类：问题单"裁定 ②"的表逐行一例。 */
static void
mjt_sys_case_reopen_kind(MjtReport *report)
{
    static const struct {
        const char *Name;
        int         Step;
        HRESULT     Hr;
        int         Want;
    } cases[] = {
        { "sys.kind-open", MJD_STEP_OPEN, E_FAIL, MJD_REOPEN_WAIT },
        { "sys.kind-pool", MJD_STEP_POOL, E_OUTOFMEMORY, MJD_REOPEN_WAIT },
        { "sys.kind-caps-lost", MJD_STEP_CAPS, DXGI_ERROR_DEVICE_REMOVED, MJD_REOPEN_WAIT },
        { "sys.kind-caps-hung", MJD_STEP_CAPS, DXGI_ERROR_DEVICE_HUNG, MJD_REOPEN_WAIT },
        { "sys.kind-caps-no-profile", MJD_STEP_CAPS, MF_E_UNSUPPORTED_D3D_TYPE, MJD_REOPEN_OUTPUT },
        { "sys.kind-output-type-changed", MJD_STEP_CAPS, MF_E_UNSUPPORTED_D3D_TYPE, MJD_REOPEN_OUTPUT },
    };
    size_t i;

    for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int got = MjsReopenKind(NULL, 0u, cases[i].Step, cases[i].Hr);

        MjtCheck(report, cases[i].Name, got == cases[i].Want,
                 "MjsReopenKind(step=%s, hr=0x%08lX) = %d, the wanted kind is %d",
                 MjsStepName(cases[i].Step), (unsigned long)cases[i].Hr, got, cases[i].Want);
    }
}

unsigned long
MjtSysRun(MjtReport *report)
{
    unsigned long failures_before = report->failures;

    /* 228x150 NV12：源行距 256（填充 28 字节），色度层从 256 × 150 开始。 */
    mjt_sys_case_copy(report, 228u, 150u, 256u, DXGI_FORMAT_NV12, "nv12-228x150");
    /* 1280x720 YUY2：源行距 2,560 + 256。 */
    mjt_sys_case_copy(report, 1280u, 720u, 256u, DXGI_FORMAT_YUY2, "yuy2-1280x720");
    {
        MJT_GEOM geom;
        static const BYTE source[512u * 225u] = {0};
        IMFSample *sample = NULL;
        HRESULT hr;

        (void)MjtOutputGeometry(227u, 149u, &MFVideoFormat_NV12, &geom);
        geom.Stride = 512u;
        hr = MjsCopyRowsToSample(source, geom.Stride, &geom, DXGI_FORMAT_NV12, &sample);
        MjtCheck(report, "sys.copy-short-destination", FAILED(hr) && sample == NULL,
                 "Lock2D pitch smaller than row: hr=0x%08lX sample=%p", (unsigned long)hr, (void *)sample);
        if (sample != NULL) IMFSample_Release(sample);
    }
    mjt_sys_case_pick(report);
    mjt_sys_case_pick_luid(report);
    mjt_sys_case_pick_luid_unsupported(report);
    mjt_sys_case_pick_board(report);
    mjt_sys_case_pick_restarting(report);
    mjt_sys_case_pick_probe_failed(report);
    mjt_sys_case_pick_display_only(report);
    mjt_sys_case_pick_type_unknown(report);
    mjt_sys_case_pick_client_luid(report);
    mjt_sys_case_reopen_kind(report);
    return report->failures - failures_before;
}

#endif /* MJPGTEST_SYS_H */

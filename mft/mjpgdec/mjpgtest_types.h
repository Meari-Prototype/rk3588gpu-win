/*
 * mjpgtest_types.h：媒体类型的规则（mjpgtypes.h）与对象同步部分的单测。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 三类用例：
 * - 几何：输入的宽高与输出子类型算出的 w2、h2、行距、样本字节与显示孔径，规则见
 *   [VID-ENC-MJMFT]，期望值与本文件的几何表相同。
 * - 样本池：MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT(_PROGRESSIVE) 的八种组合与 MjtPoolCount 的份数。
 * - 对象行为：经 MjdGetClassObject 直接取类工厂建对象，不经注册表。按影视媒体类型的协商次序
 *   核解锁前后的返回值、可用类型的次序与拒绝原因、输出流信息的标志与样本字节、关闭后的返回值；
 *   另核输出可用类型的属性（尺寸、行距、样本字节、隔行与两个样本标志，奇数尺寸的显示孔径按
 *   BLOB 读回）；并把 MF_MT_INTERLACE_MODE 的每个取值各输入一遍（开发板上还没有本 MFT 收到的
 *   输入类型读数，取值按 SDK um\mfobjects.h 的 MFVideoInterlaceMode）。
 *
 * 本文件只被 mjpgtool.c 包含一次，实现函数带 static。不写盘、不写注册表。
 */
#ifndef MJPGTEST_TYPES_H
#define MJPGTEST_TYPES_H

#include "mjpgtypes.h"
#include "mjpgtest_log.h"
#include "mjpgreg.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <windows.h>
#include <mfapi.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <mferror.h>

/* mjpgdec.c 的类工厂入口；本文件编进 mjpgtool 时直接调用它建对象。 */
extern HRESULT MjdGetClassObject(REFCLSID rclsid, REFIID riid, void **ppv);

/* 用例产生的日志（关键行与拒绝行）不写盘：输出换成丢弃。 */
static void mjt_types_sink(void *context, const char *line)
{
    (void)context;
    (void)line;
}

/* 一张图的几何期望：宽高、输出的 w2 与 h2、NV12 与 YUY2 的行距与样本字节、是否设显示孔径。
 * 数值按 mjpgtypes.h 的规则算：w2 与 h2 按 2 向上取整，NV12 行距 w2、样本 w2*h2*3/2，
 * YUY2 行距 2*w2、样本 2*w2*h2。 */
typedef struct MjtGeomCase {
    UINT32 W;
    UINT32 H;
    UINT32 W2;
    UINT32 H2;
    UINT32 Nv12Stride;
    UINT32 Nv12Size;
    UINT32 Yuy2Stride;
    UINT32 Yuy2Size;
    int    Aperture;
} MjtGeomCase;

static const MjtGeomCase MjtTypesGeoms[] = {
    {16u,   16u,   16u,   16u,   16u,   384u,       32u,    512u,       0},
    {227u,  149u,  228u,  150u,  228u,  51300u,     456u,   68400u,     1},
    {200u,  300u,  200u,  300u,  200u,  90000u,     400u,   120000u,    0},
    {468u,  156u,  468u,  156u,  468u,  109512u,    936u,   146016u,    0},
    {807u,  538u,  808u,  538u,  808u,  652056u,    1616u,  869408u,    1},
    {1280u, 720u,  1280u, 720u,  1280u, 1382400u,   2560u,  1843200u,   0},
    {1920u, 1080u, 1920u, 1080u, 1920u, 3110400u,   3840u,  4147200u,   0},
    {4096u, 4096u, 4096u, 4096u, 4096u, 25165824u,  8192u,  33554432u,  0},
};

/* 核一种输出子类型的几何。失败时写出第一处不符的字段与两边的取值。 */
static void mjt_types_geom_case(MjtReport *report, const MjtGeomCase *c, const GUID *subtype,
                                int nv12)
{
    MJT_GEOM g = {0u, 0u, 0u, 0u, 0, 0u, 0u};
    UINT32 wantStride = nv12 ? c->Nv12Stride : c->Yuy2Stride;
    UINT32 wantSize = nv12 ? c->Nv12Size : c->Yuy2Size;
    char name[80];
    char detail[200];

    snprintf(name, sizeof(name), "types.geometry-%s.%lux%lu", nv12 ? "nv12" : "yuy2",
             (unsigned long)c->W, (unsigned long)c->H);
    detail[0] = 0;
    if (!MjtOutputGeometry(c->W, c->H, subtype, &g)) {
        snprintf(detail, sizeof(detail), "rejected (want %lux%lu)", (unsigned long)c->W2,
                 (unsigned long)c->H2);
    } else if (g.W2 != c->W2 || g.H2 != c->H2) {
        snprintf(detail, sizeof(detail), "w2x h2=%lux%lu (want %lux%lu)", (unsigned long)g.W2,
                 (unsigned long)g.H2, (unsigned long)c->W2, (unsigned long)c->H2);
    } else if (g.Stride != wantStride || g.SampleSize != wantSize) {
        snprintf(detail, sizeof(detail), "stride=%lu sample=%lu (want %lu %lu)", (unsigned long)g.Stride,
                 (unsigned long)g.SampleSize, (unsigned long)wantStride, (unsigned long)wantSize);
    } else if (g.Aperture != c->Aperture) {
        snprintf(detail, sizeof(detail), "aperture=%d (want %d)", g.Aperture, c->Aperture);
    } else if (c->Aperture && (g.ApertureWidth != c->W || g.ApertureHeight != c->H)) {
        snprintf(detail, sizeof(detail), "aperture %lux%lu (want %lux%lu)", (unsigned long)g.ApertureWidth,
                 (unsigned long)g.ApertureHeight, (unsigned long)c->W, (unsigned long)c->H);
    }
    MjtCheck(report, name, detail[0] == 0, "%s", detail);
}

/* 样本池：把两组属性设进一个属性仓，核 MjtPoolCount 的份数。negative 表示不设。 */
static void mjt_types_pool_case(MjtReport *report, int progressive, int minimum, UINT32 want)
{
    IMFAttributes *attrs = NULL;
    UINT32 got;
    HRESULT hr;
    char name[80];
    char detail[80];

    snprintf(name, sizeof(name), "types.pool.%d.%d", progressive, minimum);
    hr = MFCreateAttributes(&attrs, 2);
    if (SUCCEEDED(hr) && progressive >= 0) {
        hr = IMFAttributes_SetUINT32(attrs, &MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT_PROGRESSIVE,
                                     (UINT32)progressive);
    }
    if (SUCCEEDED(hr) && minimum >= 0) {
        hr = IMFAttributes_SetUINT32(attrs, &MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT, (UINT32)minimum);
    }
    got = SUCCEEDED(hr) ? MjtPoolCount(attrs) : 0u;
    snprintf(detail, sizeof(detail), "pool=%lu (want %lu)", (unsigned long)got, (unsigned long)want);
    MjtCheck(report, name, SUCCEEDED(hr) && got == want, "%s", detail);
    if (attrs != NULL) IMFAttributes_Release(attrs);
}

/* 帧尺寸属性的布局是高 32 位宽、低 32 位高。MFSetAttributeSize 只在 mfapi.h 的 C++ 段里定义，
 * 这里自己打包。 */
static HRESULT mjt_types_set_size(IMFMediaType *type, UINT32 width, UINT32 height)
{
    return IMFMediaType_SetUINT64(type, &MF_MT_FRAME_SIZE, ((UINT64)width << 32) | (UINT64)height);
}

/* 建一种输入类型；interlace 只在 haveInterlace 为 1 时设（不设时属性缺失，按 Unknown 算）。 */
static HRESULT mjt_types_input(const GUID *subtype, UINT32 width, UINT32 height, UINT32 interlace,
                               int haveInterlace, IMFMediaType **out)
{
    IMFMediaType *type = NULL;
    HRESULT hr;

    *out = NULL;
    hr = MFCreateMediaType(&type);
    if (FAILED(hr)) return hr;
    hr = IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, subtype);
    if (SUCCEEDED(hr)) hr = mjt_types_set_size(type, width, height);
    if (SUCCEEDED(hr) && haveInterlace) {
        hr = IMFMediaType_SetUINT32(type, &MF_MT_INTERLACE_MODE, interlace);
    }
    if (FAILED(hr)) {
        IMFMediaType_Release(type);
        return hr;
    }
    *out = type;
    return S_OK;
}

/* 输入类型的一种取值：期望 S_OK 或 MF_E_INVALIDMEDIATYPE；失败时写出实际 HRESULT。 */
static void mjt_types_set_input(MjtReport *report, IMFTransform *transform, const char *what,
                                const GUID *subtype, UINT32 width, UINT32 height, UINT32 interlace,
                                int haveInterlace, HRESULT want)
{
    IMFMediaType *type = NULL;
    HRESULT hr;
    char name[80];

    snprintf(name, sizeof(name), "types.input-%s", what);
    hr = mjt_types_input(subtype, width, height, interlace, haveInterlace, &type);
    if (SUCCEEDED(hr)) {
        hr = IMFTransform_SetInputType(transform, 0, type, 0);
        IMFMediaType_Release(type);
    }
    if (want == S_OK) {
        MjtCheck(report, name, hr == S_OK, "hr=0x%08lX (want S_OK)", (unsigned long)hr);
    } else {
        MjtCheck(report, name, hr == want, "hr=0x%08lX (want 0x%08lX)", (unsigned long)hr, (unsigned long)want);
    }
}

/* 可用输出类型一项：期望的 HRESULT 与子类型。 */
static void mjt_types_available_output(MjtReport *report, IMFTransform *transform, DWORD index,
                                       HRESULT want, const GUID *wantSubtype)
{
    IMFMediaType *type = NULL;
    GUID subtype = GUID_NULL;
    HRESULT hr, sub = E_FAIL;
    char name[80];
    char detail[120];

    snprintf(name, sizeof(name), "types.out-available-%lu", (unsigned long)index);
    hr = IMFTransform_GetOutputAvailableType(transform, 0, index, &type);
    if (SUCCEEDED(hr)) {
        sub = IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype);
        IMFMediaType_Release(type);
    }
    detail[0] = 0;
    if (want == S_OK) {
        if (hr != S_OK) {
            snprintf(detail, sizeof(detail), "hr=0x%08lX (want S_OK)", (unsigned long)hr);
        } else if (sub != S_OK || (wantSubtype != NULL && !IsEqualGUID(&subtype, wantSubtype))) {
            snprintf(detail, sizeof(detail), "subtype is not the expected one");
        }
        MjtCheck(report, name, detail[0] == 0, "%s", detail);
    } else {
        snprintf(detail, sizeof(detail), "hr=0x%08lX (want 0x%08lX)", (unsigned long)hr, (unsigned long)want);
        MjtCheck(report, name, hr == want, "%s", detail);
    }
}

/* 一种输出可用类型的属性。先按用例的宽高设输入类型（MJPG、不设隔行），再取第 index 项输出类型，
 * 逐项核 MF_MT_FRAME_SIZE（w2×h2）、MF_MT_DEFAULT_STRIDE、MF_MT_SAMPLE_SIZE、隔行（逐行）、
 * MF_MT_ALL_SAMPLES_INDEPENDENT 与 MF_MT_FIXED_SIZE_SAMPLES（1）；奇数尺寸的用例再按 BLOB 读回
 * MF_MT_MINIMUM_DISPLAY_APERTURE，读回的大小为 16 字节（MFVideoArea），偏移为 0、区域为输入的
 * 宽高；偶数尺寸的用例要求该属性不存在。期望值取自本文件的几何表与"类型与属性"一节 [VID-ENC-MJMFT]。 */
static void mjt_types_output_attrs(MjtReport *report, IMFTransform *transform, const MjtGeomCase *c,
                                   DWORD index, int nv12)
{
    IMFMediaType *input = NULL;
    IMFMediaType *output = NULL;
    UINT64 frame = 0;
    UINT32 stride = 0, sample = 0;
    UINT32 interlace = 0, independent = 0, fixed = 0;
    UINT32 wantStride = nv12 ? c->Nv12Stride : c->Yuy2Stride;
    UINT32 wantSample = nv12 ? c->Nv12Size : c->Yuy2Size;
    HRESULT hr, frameHr = E_FAIL, strideHr = E_FAIL, sampleHr = E_FAIL;
    HRESULT interlaceHr = E_FAIL, independentHr = E_FAIL, fixedHr = E_FAIL;
    HRESULT blobHr = E_FAIL;
    UINT32 blobSize = 0;
    MFVideoArea area;
    const char *tag = nv12 ? "nv12" : "yuy2";
    char name[96];

    snprintf(name, sizeof(name), "types.out-available-set.%s.%lux%lu", tag, (unsigned long)c->W,
             (unsigned long)c->H);
    hr = mjt_types_input(&MFVideoFormat_MJPG, c->W, c->H, 0u, 0, &input);
    if (SUCCEEDED(hr)) {
        hr = IMFTransform_SetInputType(transform, 0, input, 0);
        IMFMediaType_Release(input);
    }
    if (SUCCEEDED(hr)) hr = IMFTransform_GetOutputAvailableType(transform, 0, index, &output);
    if (FAILED(hr) || output == NULL) {
        MjtCheck(report, name, 0, "hr=0x%08lX (want S_OK)", (unsigned long)hr);
        return;
    }

    /* 帧尺寸：高 32 位宽、低 32 位高。 */
    snprintf(name, sizeof(name), "types.out-frame-size.%s.%lux%lu", tag, (unsigned long)c->W,
             (unsigned long)c->H);
    frameHr = IMFAttributes_GetUINT64((IMFAttributes *)output, &MF_MT_FRAME_SIZE, &frame);
    MjtCheck(report, name,
             frameHr == S_OK && (UINT32)(frame >> 32) == c->W2 && (UINT32)(frame & 0xFFFFFFFFu) == c->H2,
             "hr=0x%08lX frame=%lux%lu (want %lux%lu)", (unsigned long)frameHr,
             (unsigned long)(frame >> 32), (unsigned long)(frame & 0xFFFFFFFFu), (unsigned long)c->W2,
             (unsigned long)c->H2);

    /* 行距与样本字节。 */
    snprintf(name, sizeof(name), "types.out-stride-sample.%s.%lux%lu", tag, (unsigned long)c->W,
             (unsigned long)c->H);
    strideHr = IMFAttributes_GetUINT32((IMFAttributes *)output, &MF_MT_DEFAULT_STRIDE, &stride);
    sampleHr = IMFAttributes_GetUINT32((IMFAttributes *)output, &MF_MT_SAMPLE_SIZE, &sample);
    MjtCheck(report, name,
             strideHr == S_OK && sampleHr == S_OK && stride == wantStride && sample == wantSample,
             "hr=0x%08lX/0x%08lX stride=%lu sample=%lu (want %lu %lu)", (unsigned long)strideHr,
             (unsigned long)sampleHr, (unsigned long)stride, (unsigned long)sample,
             (unsigned long)wantStride, (unsigned long)wantSample);

    /* 隔行、样本独立、固定大小。 */
    snprintf(name, sizeof(name), "types.out-flags.%s.%lux%lu", tag, (unsigned long)c->W,
             (unsigned long)c->H);
    interlaceHr = IMFAttributes_GetUINT32((IMFAttributes *)output, &MF_MT_INTERLACE_MODE, &interlace);
    independentHr =
        IMFAttributes_GetUINT32((IMFAttributes *)output, &MF_MT_ALL_SAMPLES_INDEPENDENT, &independent);
    fixedHr = IMFAttributes_GetUINT32((IMFAttributes *)output, &MF_MT_FIXED_SIZE_SAMPLES, &fixed);
    MjtCheck(report, name,
             interlaceHr == S_OK && independentHr == S_OK && fixedHr == S_OK &&
                 interlace == MFVideoInterlace_Progressive && independent == 1u && fixed == 1u,
             "hr=0x%08lX/0x%08lX/0x%08lX interlace=%lu independent=%lu fixed=%lu (want 2/1/1)",
             (unsigned long)interlaceHr, (unsigned long)independentHr, (unsigned long)fixedHr,
             (unsigned long)interlace, (unsigned long)independent, (unsigned long)fixed);

    /* 显示孔径：奇数尺寸是 16 字节的 MFVideoArea BLOB，偶数尺寸没有这个属性。 */
    memset(&area, 0, sizeof(area));
    if (c->Aperture) {
        snprintf(name, sizeof(name), "types.out-aperture.%s.%lux%lu", tag, (unsigned long)c->W,
                 (unsigned long)c->H);
        blobHr = IMFAttributes_GetBlob((IMFAttributes *)output, &MF_MT_MINIMUM_DISPLAY_APERTURE,
                                       (UINT8 *)&area, (UINT32)sizeof(area), &blobSize);
        MjtCheck(report, name,
                 blobHr == S_OK && blobSize == (UINT32)sizeof(MFVideoArea) && area.OffsetX.fract == 0 &&
                     area.OffsetX.value == 0 && area.OffsetY.fract == 0 && area.OffsetY.value == 0 &&
                     area.Area.cx == (LONG)c->W && area.Area.cy == (LONG)c->H,
                 "hr=0x%08lX size=%lu area=%ldx%ld offset=(%u,%d)/(%u,%d) (want %lu bytes, %lux%lu)",
                 (unsigned long)blobHr, (unsigned long)blobSize, (long)area.Area.cx, (long)area.Area.cy,
                 (unsigned)area.OffsetX.fract, (int)area.OffsetX.value, (unsigned)area.OffsetY.fract,
                 (int)area.OffsetY.value, (unsigned long)sizeof(MFVideoArea), (unsigned long)c->W,
                 (unsigned long)c->H);
    } else {
        snprintf(name, sizeof(name), "types.out-no-aperture.%s.%lux%lu", tag, (unsigned long)c->W,
                 (unsigned long)c->H);
        blobHr = IMFAttributes_GetBlobSize((IMFAttributes *)output, &MF_MT_MINIMUM_DISPLAY_APERTURE,
                                           &blobSize);
        MjtCheck(report, name, blobHr == MF_E_ATTRIBUTENOTFOUND,
                 "hr=0x%08lX size=%lu (want absent, 0x%08lX)", (unsigned long)blobHr,
                 (unsigned long)blobSize, (unsigned long)MF_E_ATTRIBUTENOTFOUND);
    }

    IMFMediaType_Release(output);
}

/* 对象行为的整条次序：解锁、类型协商、拒绝、输出流信息、关闭。 */
static void mjt_types_object(MjtReport *report)
{
    IClassFactory *factory = NULL;
    IMFTransform *transform = NULL;
    IMFMediaEventGenerator *events = NULL;
    IMFShutdown *shutdown = NULL;
    IMFAttributes *attrs = NULL;
    IMFMediaType *type = NULL;
    IMFMediaType *output = NULL;
    MFT_OUTPUT_STREAM_INFO info;
    MFSHUTDOWN_STATUS status = MFSHUTDOWN_INITIATED;
    void *pv = NULL;
    HRESULT hr;

    hr = MjdGetClassObject(&MjrClsid, &IID_IClassFactory, &pv);
    factory = (IClassFactory *)pv;
    MjtCheck(report, "types.class-factory", hr == S_OK, "hr=0x%08lX", (unsigned long)hr);
    if (factory == NULL) return;

    pv = NULL;
    hr = IClassFactory_CreateInstance(factory, NULL, &IID_IMFTransform, &pv);
    transform = (IMFTransform *)pv;
    MjtCheck(report, "types.create-instance", hr == S_OK, "hr=0x%08lX", (unsigned long)hr);
    if (transform == NULL) {
        IClassFactory_Release(factory);
        return;
    }

    /* QueryInterface 只认三个接口与 IUnknown。 */
    pv = NULL;
    hr = IMFTransform_QueryInterface(transform, &IID_IMFMediaEventGenerator, &pv);
    events = (IMFMediaEventGenerator *)pv;
    MjtCheck(report, "types.qi-events", hr == S_OK && events != NULL, "hr=0x%08lX",
             (unsigned long)hr);
    pv = NULL;
    hr = IMFTransform_QueryInterface(transform, &IID_IMFShutdown, &pv);
    shutdown = (IMFShutdown *)pv;
    MjtCheck(report, "types.qi-shutdown", hr == S_OK && shutdown != NULL, "hr=0x%08lX",
             (unsigned long)hr);
    pv = NULL;
    hr = IMFTransform_QueryInterface(transform, &IID_IClassFactory, &pv);
    MjtCheck(report, "types.qi-unknown", hr == E_NOINTERFACE && pv == NULL, "hr=0x%08lX",
             (unsigned long)hr);

    /* 解锁之前：SetInputType 返回 MF_E_TRANSFORM_ASYNC_LOCKED，GetInputAvailableType 仍可用。 */
    hr = mjt_types_input(&MFVideoFormat_MJPG, 1280u, 720u, 0u, 0, &type);
    if (SUCCEEDED(hr)) {
        hr = IMFTransform_SetInputType(transform, 0, type, 0);
        IMFMediaType_Release(type);
        type = NULL;
    }
    MjtCheck(report, "types.locked-set-input", hr == MF_E_TRANSFORM_ASYNC_LOCKED,
             "hr=0x%08lX (want 0x%08lX)", (unsigned long)hr, (unsigned long)MF_E_TRANSFORM_ASYNC_LOCKED);
    hr = IMFTransform_GetInputAvailableType(transform, 0, 0, &type);
    if (SUCCEEDED(hr)) {
        GUID subtype = GUID_NULL;
        HRESULT sub = IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype);
        MjtCheck(report, "types.locked-input-available",
                 sub == S_OK && IsEqualGUID(&subtype, &MFVideoFormat_MJPG), "subtype is not MJPG");
        IMFMediaType_Release(type);
        type = NULL;
    } else {
        MjtCheck(report, "types.locked-input-available", 0, "hr=0x%08lX", (unsigned long)hr);
    }

    /* 解锁：客户端在 GetAttributes 给的属性仓上置 MF_TRANSFORM_ASYNC_UNLOCK。 */
    hr = IMFTransform_GetAttributes(transform, &attrs);
    if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(attrs, &MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
    MjtCheck(report, "types.unlock", hr == S_OK, "hr=0x%08lX", (unsigned long)hr);

    /* 输入类型未设时没有可用输出类型。 */
    mjt_types_available_output(report, transform, 0, MF_E_TRANSFORM_TYPE_NOT_SET, NULL);

    /* 设好输入类型：MJPG 1280x720（模拟相机可能给的值）。 */
    mjt_types_set_input(report, transform, "mjpg-1280x720", &MFVideoFormat_MJPG, 1280u, 720u, 0u, 0, S_OK);

    /* 可用输出类型：第 0 项 NV12、第 1 项 YUY2、第 2 项之后没有。 */
    mjt_types_available_output(report, transform, 0, S_OK, &MFVideoFormat_NV12);
    mjt_types_available_output(report, transform, 1, S_OK, &MFVideoFormat_YUY2);
    mjt_types_available_output(report, transform, 2, MF_E_NO_MORE_TYPES, NULL);

    /* 输出流信息：四个标志与 1280x720 NV12 的样本字节 1382400。 */
    hr = IMFTransform_GetOutputAvailableType(transform, 0, 0, &output);
    if (SUCCEEDED(hr)) hr = IMFTransform_SetOutputType(transform, 0, output, 0);
    if (output != NULL) {
        IMFMediaType_Release(output);
        output = NULL;
    }
    memset(&info, 0, sizeof(info));
    hr = SUCCEEDED(hr) ? IMFTransform_GetOutputStreamInfo(transform, 0, &info) : hr;
    MjtCheck(report, "types.output-stream-info",
             hr == S_OK &&
             info.dwFlags == (MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER |
                              MFT_OUTPUT_STREAM_FIXED_SAMPLE_SIZE | MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) &&
             info.cbSize == 1382400u,
             "hr=0x%08lX flags=0x%08lX cbSize=%lu (want 0x107 and 1382400)", (unsigned long)hr,
             (unsigned long)info.dwFlags, (unsigned long)info.cbSize);

    /* 输出可用类型的属性：227×149 与 807×538（奇数）各核 NV12、YUY2 一次，核显示孔径的 BLOB；
     * 1280×720 核 NV12、YUY2 两种，200×300 核 NV12 一种，要求该属性不存在。每一项另核尺寸、
     * 行距、样本字节与三个标志。 */
    mjt_types_output_attrs(report, transform, &MjtTypesGeoms[1], 0, 1);
    mjt_types_output_attrs(report, transform, &MjtTypesGeoms[1], 1, 0);
    mjt_types_output_attrs(report, transform, &MjtTypesGeoms[4], 0, 1);
    mjt_types_output_attrs(report, transform, &MjtTypesGeoms[4], 1, 0);
    mjt_types_output_attrs(report, transform, &MjtTypesGeoms[5], 0, 1);
    mjt_types_output_attrs(report, transform, &MjtTypesGeoms[5], 1, 0);
    mjt_types_output_attrs(report, transform, &MjtTypesGeoms[2], 0, 1);

    /* 尺寸越界：三个方向各一次。 */
    mjt_types_set_input(report, transform, "15x16", &MFVideoFormat_MJPG, 15u, 16u, 0u, 0,
                        MF_E_INVALIDMEDIATYPE);
    mjt_types_set_input(report, transform, "16x4097", &MFVideoFormat_MJPG, 16u, 4097u, 0u, 0,
                        MF_E_INVALIDMEDIATYPE);
    mjt_types_set_input(report, transform, "4097x4096", &MFVideoFormat_MJPG, 4097u, 4096u, 0u, 0,
                        MF_E_INVALIDMEDIATYPE);

    /* MF_MT_INTERLACE_MODE 的每个取值：0、2、7 收下；3～6 拒收。 */
    mjt_types_set_input(report, transform, "interlace-0-unknown", &MFVideoFormat_MJPG, 1280u, 720u,
                        MFVideoInterlace_Unknown, 1, S_OK);
    mjt_types_set_input(report, transform, "interlace-2-progressive", &MFVideoFormat_MJPG, 1280u, 720u,
                        MFVideoInterlace_Progressive, 1, S_OK);
    mjt_types_set_input(report, transform, "interlace-7-mixed", &MFVideoFormat_MJPG, 1280u, 720u,
                        MFVideoInterlace_MixedInterlaceOrProgressive, 1, S_OK);
    mjt_types_set_input(report, transform, "interlace-3-upper-first", &MFVideoFormat_MJPG, 1280u, 720u,
                        MFVideoInterlace_FieldInterleavedUpperFirst, 1, MF_E_INVALIDMEDIATYPE);
    mjt_types_set_input(report, transform, "interlace-4-lower-first", &MFVideoFormat_MJPG, 1280u, 720u,
                        MFVideoInterlace_FieldInterleavedLowerFirst, 1, MF_E_INVALIDMEDIATYPE);
    mjt_types_set_input(report, transform, "interlace-5-single-upper", &MFVideoFormat_MJPG, 1280u, 720u,
                        MFVideoInterlace_FieldSingleUpper, 1, MF_E_INVALIDMEDIATYPE);
    mjt_types_set_input(report, transform, "interlace-6-single-lower", &MFVideoFormat_MJPG, 1280u, 720u,
                        MFVideoInterlace_FieldSingleLower, 1, MF_E_INVALIDMEDIATYPE);

    /* 子类型不对：NV12 当输入。 */
    mjt_types_set_input(report, transform, "nv12-as-input", &MFVideoFormat_NV12, 1280u, 720u, 0u, 0,
                        MF_E_INVALIDMEDIATYPE);

    /* 关闭之后：GetAttributes 返回 MF_E_SHUTDOWN，GetShutdownStatus 报完成。 */
    hr = IMFShutdown_Shutdown(shutdown);
    MjtCheck(report, "types.shutdown", hr == S_OK, "hr=0x%08lX", (unsigned long)hr);
    hr = IMFShutdown_GetShutdownStatus(shutdown, &status);
    MjtCheck(report, "types.shutdown-status", hr == S_OK && status == MFSHUTDOWN_COMPLETED,
             "hr=0x%08lX status=%d", (unsigned long)hr, (int)status);
    pv = NULL;
    hr = IMFTransform_GetAttributes(transform, (IMFAttributes **)&pv);
    MjtCheck(report, "types.get-attributes-after-shutdown", hr == MF_E_SHUTDOWN && pv == NULL,
             "hr=0x%08lX (want 0x%08lX)", (unsigned long)hr, (unsigned long)MF_E_SHUTDOWN);

    if (events != NULL) IMFMediaEventGenerator_Release(events);
    if (shutdown != NULL) IMFShutdown_Release(shutdown);
    if (attrs != NULL) IMFAttributes_Release(attrs);
    if (transform != NULL) IMFTransform_Release(transform);
    IClassFactory_Release(factory);
}

unsigned long MjtTypesRun(MjtReport *report)
{
    unsigned long failures_before = report->failures;
    size_t i;

    MjlSetSink(mjt_types_sink, NULL);
    for (i = 0; i < sizeof(MjtTypesGeoms) / sizeof(MjtTypesGeoms[0]); i++) {
        mjt_types_geom_case(report, &MjtTypesGeoms[i], &MFVideoFormat_NV12, 1);
        mjt_types_geom_case(report, &MjtTypesGeoms[i], &MFVideoFormat_YUY2, 0);
    }
    mjt_types_pool_case(report, -1, -1, 6u);
    mjt_types_pool_case(report, -1, 1, 5u);
    mjt_types_pool_case(report, -1, 3, 5u);
    mjt_types_pool_case(report, -1, 10, 12u);
    mjt_types_pool_case(report, -1, 40, 34u);
    mjt_types_pool_case(report, 2, 10, 5u);
    mjt_types_pool_case(report, 8, -1, 10u);
    mjt_types_pool_case(report, 0, -1, 5u);
    mjt_types_object(report);
    return report->failures - failures_before;
}

#endif /* MJPGTEST_TYPES_H */

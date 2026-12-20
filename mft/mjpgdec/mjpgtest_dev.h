/*
 * mjpgtest_dev.h：D3D11 解码引擎（mjpgdev.h、mjpgdev.c）的单测。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 模拟接口：一个 C 写的 ID3D11VideoContext 对象，虚表只填引擎会用的八个方法（引擎的五个方法
 * GetDecoderBuffer、ReleaseDecoderBuffer、DecoderBeginFrame、DecoderEndFrame 与 SubmitDecoderBuffers，
 * 加 IUnknown 的三个）：
 * 其余项填一个记一行并返回 E_NOTIMPL 的函数。GetDecoderBuffer 按时类型给主机内存，记录每次的类型、
 * 大小与内容；SubmitDecoderBuffers 记录描述数组。建解码器换成模拟工厂，记录建了几次、放了几次。
 * 设备更换与能力读数换成模拟设备（MJD_TEST_DEVICE 的四个函数）：Test 的返回值、重开、能力读数与
 * 移除原因由用例给。引擎经 MjdSetTestCalls、MjdSetTestFactory、MjdSetTestDevice、MjdTestPool 四个注入点使用
 * 它们（见 mjpgdev.h）。
 *
 * 用例（期望值来自"解码引擎"一节 [VID-ENC-MJMFT]）：
 * - 一帧四类缓冲：jpeg-testorig，调用次序、四类缓冲的大小与内容、statusReportFeedbackNumber = 1。
 * - 没有 DHT：jpeg-mjpeg-field，只交三类缓冲，码流 121,209 字节。
 * - 反馈号递增、回绕：连续解三帧是 1、2、3；起点设成 0xFFFFFFFF 时是 0xFFFFFFFF、1。
 * - 提交失败：SubmitDecoderBuffers 返回 E_FAIL 时 MjdDecode 返回 E_FAIL，DecoderEndFrame 仍调用一次，
 *   日志一行同时含 SubmitDecoderBuffers 与 0x80004005。
 * - 建解码器失败：工厂给出解码器但返回 E_FAIL 时 MjdDecode 返回 E_FAIL，那一个解码器当场放掉
 *   （Releases 与 Creates 相等），日志一行含 CreateVideoDecoder 与 0x80004005。
 * - 解码器重建：227x149 4:2:0 两帧之后再来 1280x720 4:2:2，解码器建两次。
 * - 关闭放掉解码器：解两次不同尺寸之后 MjdClose，模拟工厂的 Releases 与 Creates 相等，解码器的
 *   四项缓存（profile、宽、高、输出格式）清空。
 * - 设备更换：MjdTestDevice 报 MF_E_DXGI_NEW_VIDEO_DEVICE 后重开、池按原份数重建、下一帧按新设备
 *   重建解码器，关闭之后 Releases 与 Creates 相等。
 * - 设备更换时的槽簿记：一帧取到旧池的槽之后设备换了，这一帧改用新池里取到的槽并标成忙，下一帧
 *   取到另一个槽。
 * - 输出类型不再被支持：当前输出是 YUY2，新设备不报 4:2:2 收 YUY2 时 MjdTestDevice 返回
 *   MF_E_UNSUPPORTED_D3D_TYPE 并写一行含 YUY2 的原因。
 * - 设备丢失的判定（MjdLostKind）：DXGI 的四个设备失效码（0x887A0005、0x887A0006、0x887A0007、
 *   0x887A0020）各配 S_OK 判丢失；E_FAIL 配 0x887A0005 判丢失（设备已被移除，GetDeviceRemovedReason
 *   回失败码）；E_INVALIDARG、E_OUTOFMEMORY、MF_E_INVALIDMEDIATYPE 与 DXGI_ERROR_INVALID_CALL 配
 *   S_OK 不判丢失。
 * - 报给客户的状态（MjdLostStatus）：四个失效码原样；E_FAIL 配移除原因 0x887A0005（开发板实测）报
 *   0x887A0005，配 0x887A0006 报 0x887A0006；移除原因是 DXGI_ERROR_INVALID_CALL 时报 0x887A0005；
 *   不是丢失时原样回 hr。
 * - 池满与旧池的样本：N = 5 时第 6 次取不到；归还一个后取到；池重建后旧池的样本回来只放弃、不入池。
 * - 测试池的归还核对：样本放掉前 RemoveAllBuffers 时回调到达、槽空闲且没有缓冲，下一次取槽写
 *   no-buffer 并失败、槽仍空闲；换上一块内存缓冲时写 foreign-buffer，外来缓冲不进槽。
 * - 真实的输出纹理池（本机硬件 D3D11 设备，解码调用面仍是模拟的）：池已存在时再建成功；交出的
 *   样本带 DXGI 缓冲、已装跟踪，放掉后由 mfplat 的跟踪回调把缓冲放回槽里（3 个槽连解 9 帧）；样本
 *   放掉前 RemoveAllBuffers、或换上一块内存缓冲（写 foreign-buffer）时，回调 2000 ms 内到达、槽空闲
 *   且没有缓冲，下一帧取到同一个槽，交出的缓冲是池纹理的该层；池重建时还在外面的旧样本归还时不进
 *   新池。本机没有带视频支持的硬件 D3D11 设备时这一项打印 skip。
 *
 * 真实输入是 mesa/tests/vdecprobe/vdecprobe_jpeg_vectors.h 的内置图（与 mjpgtest_parse.h 同一份）。
 * 本文件只被 mjpgtool.c 包含一次，实现函数带 static。不写盘、不写注册表。
 */
#ifndef MJPGTEST_DEV_H
#define MJPGTEST_DEV_H

#include "mjpgdev.h"
#include "mjpgtest_log.h"

/* 内置图与 MjpParse 的可对照实现：vdecprobe_jpeg.h 的纯逻辑段（静态段与设备段由这个开关排除）。 */
#define VDECPROBE_JPEG_PURE
#include "vdecprobe_jpeg.h"
#undef VDECPROBE_JPEG_PURE

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>
#include <d3d11.h>
#include <mfapi.h>

/* 模拟上下文给的每类缓冲大小。图像参数、量化矩阵与霍夫曼表给结构本身的大小（引擎核"不小于"），
 * 码流给到最长一张内置图（121,209 字节）之上。 */
#define MJT_DEV_PIC_BYTES 64u
#define MJT_DEV_QM_BYTES 512u
#define MJT_DEV_HUFF_BYTES 2176u
#define MJT_DEV_BITS_BYTES 200000u

/* 调用次序的记录项。 */
#define MJT_DEV_OP_BEGIN 1u
#define MJT_DEV_OP_GET 2u
#define MJT_DEV_OP_RELEASE 3u
#define MJT_DEV_OP_SUBMIT 4u
#define MJT_DEV_OP_END 5u
#define MJT_DEV_OPS 32u

/* 一次 GetDecoderBuffer 的记录：类型、给的大小、内容。内容在释放时保留（引擎在取与放之间拷入）。 */
typedef struct MjtDevCall {
    D3D11_VIDEO_DECODER_BUFFER_TYPE Type;
    UINT32                          Size;
    UINT8                          *Data;
} MjtDevCall;

#define MJT_DEV_CALLS 8u

/* 模拟的 ID3D11VideoContext。Iface 是首成员，虚表是静态的一份（mjt_dev_vtbl_init 填）。 */
typedef struct MjtDevMock {
    ID3D11VideoContext Iface;
    LONG               Refs;

    UINT32 Ops[MJT_DEV_OPS];
    UINT32 OpCount;
    UINT32 Begins;
    UINT32 Ends;
    UINT32 Submits;
    UINT32 SubmitCount;
    UINT32 GetCalls;
    UINT32 ReleaseCalls;
    UINT32 Unexpected;      /* 调到了没实现的虚表方法 */
    UINT32 DoubleGet;       /* 同一帧里同类缓冲取了两次（引擎的次序错） */

    D3D11_VIDEO_DECODER_BUFFER_DESC Desc[8];
    UINT32                          DescCount;

    HRESULT BeginHr;
    HRESULT SubmitHr;
    HRESULT EndHr;

    MjtDevCall Calls[MJT_DEV_CALLS];
    UINT32     CallCount;
    int        Open;        /* 一类缓冲取了还没放 */
    UINT8      Scratch[MJT_DEV_BITS_BYTES];
} MjtDevMock;

/* 模拟的 ID3D11VideoDecoder：引擎只用工厂的 Release 放它，虚表只填 IUnknown 三个方法。 */
typedef struct MjtDevDecoder {
    ID3D11VideoDecoder Iface;
    LONG               Refs;
} MjtDevDecoder;

/* 模拟的解码器工厂。 */
typedef struct MjtDevFactory {
    UINT32                     Creates;
    UINT32                     Releases;
    int                        Refuse;      /* 非 0 时 Create 返回 E_FAIL，不给解码器 */
    int                        Partial;     /* 非 0 时 Create 给出解码器但返回 E_FAIL（核失败路径的释放） */
    D3D11_VIDEO_DECODER_DESC   Desc;
    D3D11_VIDEO_DECODER_CONFIG Config;
} MjtDevFactory;

/* 模拟的设备：TestDevice 的返回值、重开的结果与能力读数。用例按需改 TestHr，让引擎走一次
 * 设备更换；Caps 由用例按"新设备报什么"填。 */
typedef struct MjtDevDevice {
    HRESULT  TestHr;      /* Test 的返回值 */
    HRESULT  OpenHr;      /* Open 的返回值 */
    HRESULT  CapsHr;      /* Caps 的返回值 */
    MJD_CAPS Caps;        /* Caps 给引擎的读数 */
    UINT32   ChangeAtTest; /* 非零时仅在指定的一次检查报告更换 */
    UINT32   Tests;
    UINT32   Opens;
    UINT32   CapsCalls;
    UINT32   CapsWidth;   /* 引擎核对输出类型时用的尺寸 */
    UINT32   CapsHeight;
    HRESULT  RemovedHr;   /* GetDeviceRemovedReason 的返回值（0 即 S_OK：设备还在） */
} MjtDevDevice;

static MjtDevMock *g_mjt_dev_mock;

/* ------------------------------------------------------------------------------------------------
 * 模拟的虚表
 * ---------------------------------------------------------------------------------------------- */

/* 没实现的方法：本模拟对象只被引擎经八个方法调用；调到别的方法说明引擎写错了，记一行。 */
static HRESULT __stdcall MjtDevUnexpected(void)
{
    if (g_mjt_dev_mock != NULL) {
        g_mjt_dev_mock->Unexpected++;
    }
    printf("info dev-mock: a decoder method outside the six implemented ones was called\n");
    return E_NOTIMPL;
}

static HRESULT __stdcall MjtDevMockQueryInterface(ID3D11VideoContext *This, REFIID riid, void **ppv)
{
    MjtDevMock *m = CONTAINING_RECORD(This, MjtDevMock, Iface);

    if (ppv == NULL) {
        return E_POINTER;
    }
    *ppv = NULL;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_ID3D11VideoContext)) {
        *ppv = &m->Iface;
        (void)InterlockedIncrement(&m->Refs);
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG __stdcall MjtDevMockAddRef(ID3D11VideoContext *This)
{
    MjtDevMock *m = CONTAINING_RECORD(This, MjtDevMock, Iface);

    return (ULONG)InterlockedIncrement(&m->Refs);
}

static ULONG __stdcall MjtDevMockRelease(ID3D11VideoContext *This)
{
    MjtDevMock *m = CONTAINING_RECORD(This, MjtDevMock, Iface);

    return (ULONG)InterlockedDecrement(&m->Refs);
}

static UINT32
mjt_dev_buffer_size(D3D11_VIDEO_DECODER_BUFFER_TYPE type)
{
    switch (type) {
    case D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS:
        return MJT_DEV_PIC_BYTES;
    case D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX:
        return MJT_DEV_QM_BYTES;
    case D3D11_VIDEO_DECODER_BUFFER_HUFFMAN_TABLE:
        return MJT_DEV_HUFF_BYTES;
    case D3D11_VIDEO_DECODER_BUFFER_BITSTREAM:
        return MJT_DEV_BITS_BYTES;
    default:
        return 0u;
    }
}

static HRESULT __stdcall MjtDevMockGetDecoderBuffer(ID3D11VideoContext *This, ID3D11VideoDecoder *decoder,
                                                    D3D11_VIDEO_DECODER_BUFFER_TYPE type, UINT *size, void **data)
{
    MjtDevMock *m = CONTAINING_RECORD(This, MjtDevMock, Iface);
    UINT32 bytes;

    (void)decoder;
    if (size == NULL || data == NULL) {
        return E_POINTER;
    }
    *size = 0u;
    *data = NULL;
    bytes = mjt_dev_buffer_size(type);
    if (bytes == 0u) {
        m->Unexpected++;
        printf("info dev-mock: GetDecoderBuffer with buffer type %lu is not implemented\n", (unsigned long)type);
        return E_NOTIMPL;
    }
    if (m->Open) {
        m->DoubleGet++;
        printf("info dev-mock: buffer type %lu is taken while another one is open\n", (unsigned long)type);
        return E_FAIL;
    }
    if (m->CallCount >= MJT_DEV_CALLS) {
        return E_OUTOFMEMORY;
    }
    /* 内容先填 0xCD：引擎没拷到的字节在核对时能看出来。 */
    memset(m->Scratch, 0xCD, bytes);
    m->Calls[m->CallCount].Type = type;
    m->Calls[m->CallCount].Size = bytes;
    m->Calls[m->CallCount].Data = NULL;
    m->CallCount++;
    m->Open = 1;
    m->GetCalls++;
    m->Ops[m->OpCount < MJT_DEV_OPS ? m->OpCount : MJT_DEV_OPS - 1u] = MJT_DEV_OP_GET;
    if (m->OpCount < MJT_DEV_OPS) {
        m->OpCount++;
    }
    *size = bytes;
    *data = m->Scratch;
    return S_OK;
}

static HRESULT __stdcall MjtDevMockReleaseDecoderBuffer(ID3D11VideoContext *This, ID3D11VideoDecoder *decoder,
                                                        D3D11_VIDEO_DECODER_BUFFER_TYPE type)
{
    MjtDevMock *m = CONTAINING_RECORD(This, MjtDevMock, Iface);
    MjtDevCall *call;
    UINT32 bytes;

    (void)decoder;
    if (!m->Open || m->CallCount == 0u) {
        m->Unexpected++;
        printf("info dev-mock: ReleaseDecoderBuffer(%lu) without a taken buffer\n", (unsigned long)type);
        return E_FAIL;
    }
    call = &m->Calls[m->CallCount - 1u];
    if (call->Type != type) {
        m->Unexpected++;
        printf("info dev-mock: ReleaseDecoderBuffer(%lu) does not match the taken type %lu\n", (unsigned long)type,
               (unsigned long)call->Type);
        return E_FAIL;
    }
    /* 保留一份内容：引擎在取与放之间拷入。 */
    bytes = call->Size;
    call->Data = (UINT8 *)malloc(bytes);
    if (call->Data != NULL) {
        memcpy(call->Data, m->Scratch, bytes);
    }
    m->Open = 0;
    m->ReleaseCalls++;
    if (m->OpCount < MJT_DEV_OPS) {
        m->Ops[m->OpCount] = MJT_DEV_OP_RELEASE;
        m->OpCount++;
    }
    return S_OK;
}

static HRESULT __stdcall MjtDevMockDecoderBeginFrame(ID3D11VideoContext *This, ID3D11VideoDecoder *decoder,
                                                     ID3D11VideoDecoderOutputView *view, UINT contentKeySize,
                                                     const void *contentKey)
{
    MjtDevMock *m = CONTAINING_RECORD(This, MjtDevMock, Iface);

    (void)decoder;
    (void)view;
    (void)contentKeySize;
    (void)contentKey;
    m->Begins++;
    if (m->OpCount < MJT_DEV_OPS) {
        m->Ops[m->OpCount] = MJT_DEV_OP_BEGIN;
        m->OpCount++;
    }
    return m->BeginHr;
}

static HRESULT __stdcall MjtDevMockDecoderEndFrame(ID3D11VideoContext *This, ID3D11VideoDecoder *decoder)
{
    MjtDevMock *m = CONTAINING_RECORD(This, MjtDevMock, Iface);

    (void)decoder;
    m->Ends++;
    if (m->OpCount < MJT_DEV_OPS) {
        m->Ops[m->OpCount] = MJT_DEV_OP_END;
        m->OpCount++;
    }
    return m->EndHr;
}

static HRESULT __stdcall MjtDevMockSubmitDecoderBuffers(ID3D11VideoContext *This, ID3D11VideoDecoder *decoder,
                                                        UINT count, const D3D11_VIDEO_DECODER_BUFFER_DESC *desc)
{
    MjtDevMock *m = CONTAINING_RECORD(This, MjtDevMock, Iface);
    UINT32 i;

    (void)decoder;
    m->Submits++;
    m->SubmitCount = count;
    m->DescCount = count;
    for (i = 0u; i < count && i < 8u; i++) {
        m->Desc[i] = desc[i];
    }
    if (m->OpCount < MJT_DEV_OPS) {
        m->Ops[m->OpCount] = MJT_DEV_OP_SUBMIT;
        m->OpCount++;
    }
    return m->SubmitHr;
}

/* 虚表：先全部填占位（记一行并返回 E_NOTIMPL），再把引擎用的六个换成实现。按字段的偏移填，
 * 签名各不相同，用 void ** 的数组避开逐项手写类型。 */
static ID3D11VideoContextVtbl g_mjt_dev_vtbl;
static int g_mjt_dev_vtbl_ready;

static void
mjt_dev_vtbl_init(void)
{
    void **slots = (void **)&g_mjt_dev_vtbl;
    size_t i;

    if (g_mjt_dev_vtbl_ready) {
        return;
    }
    for (i = 0u; i < sizeof(g_mjt_dev_vtbl) / sizeof(void *); i++) {
        slots[i] = (void *)MjtDevUnexpected;
    }
    slots[offsetof(ID3D11VideoContextVtbl, QueryInterface) / sizeof(void *)] = (void *)MjtDevMockQueryInterface;
    slots[offsetof(ID3D11VideoContextVtbl, AddRef) / sizeof(void *)] = (void *)MjtDevMockAddRef;
    slots[offsetof(ID3D11VideoContextVtbl, Release) / sizeof(void *)] = (void *)MjtDevMockRelease;
    slots[offsetof(ID3D11VideoContextVtbl, GetDecoderBuffer) / sizeof(void *)] = (void *)MjtDevMockGetDecoderBuffer;
    slots[offsetof(ID3D11VideoContextVtbl, ReleaseDecoderBuffer) / sizeof(void *)] =
        (void *)MjtDevMockReleaseDecoderBuffer;
    slots[offsetof(ID3D11VideoContextVtbl, DecoderBeginFrame) / sizeof(void *)] = (void *)MjtDevMockDecoderBeginFrame;
    slots[offsetof(ID3D11VideoContextVtbl, DecoderEndFrame) / sizeof(void *)] = (void *)MjtDevMockDecoderEndFrame;
    slots[offsetof(ID3D11VideoContextVtbl, SubmitDecoderBuffers) / sizeof(void *)] =
        (void *)MjtDevMockSubmitDecoderBuffers;
    g_mjt_dev_vtbl_ready = 1;
}

/* 引擎的模拟调用面：经上面那份虚表的 COM 方法调用，再往下才是模拟实现。 */
static HRESULT
MjtDevBeginFrame(void *context, void *decoder, ID3D11VideoDecoderOutputView *view, UINT contentKeySize,
                 const void *contentKey)
{
    return ID3D11VideoContext_DecoderBeginFrame((ID3D11VideoContext *)context, (ID3D11VideoDecoder *)decoder, view,
                                               contentKeySize, contentKey);
}

static HRESULT
MjtDevGetBuffer(void *context, void *decoder, D3D11_VIDEO_DECODER_BUFFER_TYPE type, UINT *size, void **data)
{
    return ID3D11VideoContext_GetDecoderBuffer((ID3D11VideoContext *)context, (ID3D11VideoDecoder *)decoder, type,
                                              size, data);
}

static HRESULT
MjtDevReleaseBuffer(void *context, void *decoder, D3D11_VIDEO_DECODER_BUFFER_TYPE type)
{
    return ID3D11VideoContext_ReleaseDecoderBuffer((ID3D11VideoContext *)context, (ID3D11VideoDecoder *)decoder, type);
}

static HRESULT
MjtDevSubmit(void *context, void *decoder, UINT count, const D3D11_VIDEO_DECODER_BUFFER_DESC *descriptors)
{
    return ID3D11VideoContext_SubmitDecoderBuffers((ID3D11VideoContext *)context, (ID3D11VideoDecoder *)decoder,
                                                  count, descriptors);
}

static HRESULT
MjtDevEndFrame(void *context, void *decoder)
{
    return ID3D11VideoContext_DecoderEndFrame((ID3D11VideoContext *)context, (ID3D11VideoDecoder *)decoder);
}

static const MJD_CALLS g_mjt_dev_calls = {
    MjtDevBeginFrame, MjtDevGetBuffer, MjtDevReleaseBuffer, MjtDevSubmit, MjtDevEndFrame
};

/* ------------------------------------------------------------------------------------------------
 * 模拟的解码器与工厂
 * ---------------------------------------------------------------------------------------------- */

static HRESULT __stdcall MjtDevDecoderQueryInterface(ID3D11VideoDecoder *This, REFIID riid, void **ppv)
{
    MjtDevDecoder *dec = CONTAINING_RECORD(This, MjtDevDecoder, Iface);

    if (ppv == NULL) {
        return E_POINTER;
    }
    *ppv = NULL;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_ID3D11VideoDecoder)) {
        *ppv = &dec->Iface;
        (void)InterlockedIncrement(&dec->Refs);
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG __stdcall MjtDevDecoderAddRef(ID3D11VideoDecoder *This)
{
    MjtDevDecoder *dec = CONTAINING_RECORD(This, MjtDevDecoder, Iface);

    return (ULONG)InterlockedIncrement(&dec->Refs);
}

static ULONG __stdcall MjtDevDecoderRelease(ID3D11VideoDecoder *This)
{
    MjtDevDecoder *dec = CONTAINING_RECORD(This, MjtDevDecoder, Iface);
    LONG refs = InterlockedDecrement(&dec->Refs);

    if (refs == 0) {
        free(dec);
    }
    return (ULONG)refs;
}

/* 模拟解码器的虚表：只填 IUnknown 三个方法，其余留 0（引擎不调用别的方法）。 */
static ID3D11VideoDecoderVtbl g_mjt_dev_decoder_vtbl;
static int g_mjt_dev_decoder_vtbl_ready;

static void
mjt_dev_decoder_vtbl_init(void)
{
    void **slots = (void **)&g_mjt_dev_decoder_vtbl;

    if (g_mjt_dev_decoder_vtbl_ready) {
        return;
    }
    memset(&g_mjt_dev_decoder_vtbl, 0, sizeof(g_mjt_dev_decoder_vtbl));
    slots[offsetof(ID3D11VideoDecoderVtbl, QueryInterface) / sizeof(void *)] = (void *)MjtDevDecoderQueryInterface;
    slots[offsetof(ID3D11VideoDecoderVtbl, AddRef) / sizeof(void *)] = (void *)MjtDevDecoderAddRef;
    slots[offsetof(ID3D11VideoDecoderVtbl, Release) / sizeof(void *)] = (void *)MjtDevDecoderRelease;
    g_mjt_dev_decoder_vtbl_ready = 1;
}

static HRESULT
MjtDevCreateDecoder(void *context, const D3D11_VIDEO_DECODER_DESC *desc, const D3D11_VIDEO_DECODER_CONFIG *config,
                    ID3D11VideoDecoder **decoder)
{
    MjtDevFactory *f = (MjtDevFactory *)context;
    MjtDevDecoder *dec;

    *decoder = NULL;
    f->Creates++;
    f->Desc = *desc;
    f->Config = *config;
    if (f->Refuse != 0) {
        return E_FAIL;
    }
    mjt_dev_decoder_vtbl_init();
    dec = (MjtDevDecoder *)malloc(sizeof(*dec));
    if (dec == NULL) {
        return E_OUTOFMEMORY;
    }
    memset(dec, 0, sizeof(*dec));
    dec->Iface.lpVtbl = &g_mjt_dev_decoder_vtbl;
    dec->Refs = 1;
    *decoder = &dec->Iface;
    /* Partial：像真实接口那样"已经给出解码器但报失败"，引擎必须自己放掉它。 */
    return f->Partial != 0 ? E_FAIL : S_OK;
}

static void
MjtDevReleaseDecoder(void *context, ID3D11VideoDecoder *decoder)
{
    MjtDevFactory *f = (MjtDevFactory *)context;

    f->Releases++;
    if (decoder != NULL) {
        ID3D11VideoDecoder_Release(decoder);
    }
}

static const MJD_DECODER_FACTORY g_mjt_dev_factory_calls = {
    MjtDevCreateDecoder, MjtDevReleaseDecoder
};

/* ------------------------------------------------------------------------------------------------
 * 模拟的设备：设备更换与能力读数
 * ---------------------------------------------------------------------------------------------- */

/* IMFDXGIDeviceManager::TestDevice 的结果。用例把 TestHr 设为 MF_E_DXGI_NEW_VIDEO_DEVICE 就制造
 * 一次设备更换，再设为 S_OK 表示之后不再更换。 */
static HRESULT
MjtDevDeviceTest(void *context)
{
    MjtDevDevice *t = (MjtDevDevice *)context;

    t->Tests++;
    return t->ChangeAtTest == 0u || t->ChangeAtTest == t->Tests ? t->TestHr : S_OK;
}

/* "重开"：模拟设备没有真实的 D3D11 对象，只把引擎的"已打开"状态与设备记号填上。设备管理器为空，
 * 关闭路径因此不访问句柄。 */
static HRESULT
MjtDevDeviceOpen(void *context, MJD *d)
{
    MjtDevDevice *t = (MjtDevDevice *)context;

    t->Opens++;
    if (FAILED(t->OpenHr)) {
        return t->OpenHr;
    }
    d->Open = 1;
    d->Device = (HANDLE)t;
    return S_OK;
}

/* 能力读数：把用例填好的读数交给引擎，并记下核对用的尺寸。 */
static HRESULT
MjtDevDeviceCaps(void *context, UINT32 width, UINT32 height, MJD_CAPS *caps)
{
    MjtDevDevice *t = (MjtDevDevice *)context;

    t->CapsCalls++;
    t->CapsWidth = width;
    t->CapsHeight = height;
    if (FAILED(t->CapsHr)) {
        return t->CapsHr;
    }
    *caps = t->Caps;
    return S_OK;
}

/* 设备的移除原因：用例填 RemovedHr，模拟"这一步回 E_FAIL 而设备已被移除"（开发板实测）。 */
static HRESULT
MjtDevDeviceRemovedReason(void *context)
{
    return ((MjtDevDevice *)context)->RemovedHr;
}

static const MJD_TEST_DEVICE g_mjt_dev_device = {
    MjtDevDeviceTest, MjtDevDeviceOpen, MjtDevDeviceCaps, MjtDevDeviceRemovedReason
};

/* ------------------------------------------------------------------------------------------------
 * 每个用例的环境：引擎、模拟对象、模拟工厂
 * ---------------------------------------------------------------------------------------------- */

typedef struct MjtDevEnv {
    MJD           Dev;
    MjtDevMock    Mock;
    MjtDevFactory Factory;
    MjtDevDevice  Device;   /* 只在设备更换与能力读数的用例里装上 */
} MjtDevEnv;

static void
mjt_dev_mock_reset(MjtDevMock *m)
{
    UINT32 i;

    for (i = 0u; i < m->CallCount; i++) {
        free(m->Calls[i].Data);
        m->Calls[i].Data = NULL;
    }
    memset(m, 0, sizeof(*m));
    m->Refs = 1;
    m->BeginHr = S_OK;
    m->SubmitHr = S_OK;
    m->EndHr = S_OK;
    g_mjt_dev_mock = m;
}

/* 建引擎、装上模拟接口、给一个没有纹理的池（池的输出格式是 fmt）。失败时返回 0 并已清理。 */
static int
mjt_dev_setup(MjtDevEnv *env, UINT32 slots, DXGI_FORMAT fmt)
{
    memset(env, 0, sizeof(*env));
    mjt_dev_vtbl_init();
    mjt_dev_mock_reset(&env->Mock);
    env->Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;

    MjdInit(&env->Dev);
    MjdSetTestCalls(&env->Dev, &g_mjt_dev_calls, &env->Mock);
    MjdSetTestFactory(&env->Dev, &g_mjt_dev_factory_calls, &env->Factory);
    if (FAILED(MjdTestPool(&env->Dev, slots, fmt, NULL))) {
        MjdFini(&env->Dev);
        return 0;
    }
    return 1;
}

/* 装上模拟设备并"打开"一次，读数按一台报 4:2:0 收 NV12 的设备填：相当于客户送来了设备管理器、
 * SetInputType 已经读过能力（CapsValid 与尺寸与真实路径一致）。用例要改输出类型或读数时改 Device。 */
static int
mjt_dev_device_install(MjtDevEnv *env)
{
    memset(&env->Device, 0, sizeof(env->Device));
    env->Device.TestHr = S_OK;
    env->Device.OpenHr = S_OK;
    env->Device.CapsHr = S_OK;
    env->Device.Caps.PresentMask = 0x1u;
    env->Device.Caps.Nv12Mask = 0x1u;
    env->Device.Caps.Configs = 1u;
    MjdSetTestDevice(&env->Dev, &g_mjt_dev_device, &env->Device);
    if (FAILED(MjtDevDeviceOpen(&env->Device, &env->Dev))) {
        return 0;
    }
    env->Dev.CapsValid = 1;
    env->Dev.CapsWidth = 640u;
    env->Dev.CapsHeight = 480u;
    return 1;
}

static void
mjt_dev_teardown(MjtDevEnv *env)
{
    MjdFini(&env->Dev);
    mjt_dev_mock_reset(&env->Mock);
    g_mjt_dev_mock = NULL;
}

/* 用 0 号槽解一帧：模拟接口的用例只核解码的调用次序，不经 MjdPoolAcquire 取槽。 */
static HRESULT
mjt_dev_decode0(MJD *d, const MJP_FRAME *f, const uint8_t *bits, IMFSample **out)
{
    UINT32 slot = 0u;

    return MjdDecode(d, &slot, f, bits, out);
}

/* 解析一张内置图；失败返回 0。 */
static int
mjt_dev_parse(const VDVJ_IMAGE *image, MJP_FRAME *f, char *why, size_t cap)
{
    MJP_REJECT reject;

    memset(&reject, 0, sizeof(reject));
    if (MjpParse(image->Data, image->Bytes, f, &reject) != 0) {
        return 1;
    }
    snprintf(why, cap, "%s is rejected by MjpParse at %s=%lu", image->Name, reject.Field,
             (unsigned long)reject.Value);
    return 0;
}

/* 取这次 Get 记录里的一类缓冲；没有时返回 NULL。 */
static const MjtDevCall *
mjt_dev_call_of(const MjtDevMock *m, D3D11_VIDEO_DECODER_BUFFER_TYPE type)
{
    UINT32 i;

    for (i = 0u; i < m->CallCount; i++) {
        if (m->Calls[i].Type == type) {
            return &m->Calls[i];
        }
    }
    return NULL;
}

/* 一帧里图像参数的反馈号（最后一个字段，偏移 60）。 */
static UINT32
mjt_dev_feedback_of(const MjtDevCall *picture)
{
    UINT32 value = 0u;

    if (picture != NULL && picture->Data != NULL) {
        memcpy(&value, picture->Data + offsetof(DXVA_PicParams_MJPEG, statusReportFeedbackNumber), sizeof(value));
    }
    return value;
}

/* 调用次序是否是一帧应有的那 11 步（四类缓冲时）。 */
static int
mjt_dev_order_is(const MjtDevMock *m, UINT32 bufferCount)
{
    UINT32 i, expected;

    expected = 3u + 2u * bufferCount;   /* begin、submit、end 与每类缓冲的取和放 */
    if (m->OpCount != expected || m->Ops[0] != MJT_DEV_OP_BEGIN) {
        return 0;
    }
    for (i = 1u; i + 2u < expected; i += 2u) {
        if (m->Ops[i] != MJT_DEV_OP_GET || m->Ops[i + 1u] != MJT_DEV_OP_RELEASE) {
            return 0;
        }
    }
    return m->Ops[expected - 2u] == MJT_DEV_OP_SUBMIT && m->Ops[expected - 1u] == MJT_DEV_OP_END;
}

/* 一条日志里同时含两个片段。 */
static int
mjt_dev_log_has(const char *first, const char *second)
{
    UINT32 i;

    for (i = 0u; i < g_mjt_log_capture.count; i++) {
        if (strstr(g_mjt_log_capture.lines[i], first) != NULL &&
            strstr(g_mjt_log_capture.lines[i], second) != NULL) {
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------------------------------
 * 各条用例（由 MjtDevRun 依次运行）
 * ---------------------------------------------------------------------------------------------- */

/* 一帧四类缓冲：jpeg-testorig（227×149、4:2:0）。 */
static void
mjt_dev_case_one_frame(MjtReport *report)
{
    MjtDevEnv env;
    MJP_FRAME f;
    char why[200];
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    const MjtDevCall *call;
    UINT32 i;
    HRESULT hr;

    why[0] = 0;
    if (!mjt_dev_setup(&env, 6u, DXGI_FORMAT_NV12)) {
        MjtCheck(report, "dev.setup-one-frame", 0, "the engine could not be set up");
        return;
    }
    if (!mjt_dev_parse(image, &f, why, sizeof(why))) {
        MjtCheck(report, "dev.parse-one-frame", 0, "%s", why);
        mjt_dev_teardown(&env);
        return;
    }
    hr = mjt_dev_decode0(&env.Dev, &f, image->Data, NULL);
    MjtCheck(report, "dev.one-frame", SUCCEEDED(hr) && mjt_dev_order_is(&env.Mock, 4u),
             "MjdDecode hr=0x%08lX, %lu step(s) in the mock (want begin, 4 x get/release, submit, end)",
             (unsigned long)hr, (unsigned long)env.Mock.OpCount);
    MjtCheck(report, "dev.one-frame-submit-count", env.Mock.SubmitCount == 4u, "SubmitDecoderBuffers got %lu buffer(s)",
             (unsigned long)env.Mock.SubmitCount);

    call = mjt_dev_call_of(&env.Mock, D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS);
    {
        size_t offset = offsetof(DXVA_PicParams_MJPEG, statusReportFeedbackNumber);
        int same = call != NULL && call->Data != NULL && call->Size == 64u &&
                   memcmp(call->Data, &f.Pp, offset) == 0 &&
                   memcmp(call->Data + offset + sizeof(UINT32), (const UINT8 *)&f.Pp + offset + sizeof(UINT32),
                          sizeof(DXVA_PicParams_MJPEG) - offset - sizeof(UINT32)) == 0;
        MjtCheck(report, "dev.one-frame-picture", same,
                 "the picture parameters are %s (%lu byte(s))",
                 same ? "equal to MjpParse except the feedback number" : "not 64 bytes equal to MjpParse",
                 (unsigned long)(call != NULL ? call->Size : 0u));
    }
    MjtCheck(report, "dev.one-frame-feedback", mjt_dev_feedback_of(call) == 1u, "feedback=%lu (want 1)",
             (unsigned long)mjt_dev_feedback_of(call));

    call = mjt_dev_call_of(&env.Mock, D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX);
    MjtCheck(report, "dev.one-frame-qm",
             call != NULL && call->Size == 512u && call->Data != NULL &&
                 memcmp(call->Data, &f.Qm, sizeof(f.Qm)) == 0,
             "the quantization matrix is %lu byte(s), %s MjpParse", (unsigned long)(call != NULL ? call->Size : 0u),
             call != NULL && call->Data != NULL && memcmp(call->Data, &f.Qm, sizeof(f.Qm)) == 0 ? "equal to"
                                                                                              : "not equal to");

    call = mjt_dev_call_of(&env.Mock, D3D11_VIDEO_DECODER_BUFFER_HUFFMAN_TABLE);
    MjtCheck(report, "dev.one-frame-huffman",
             call != NULL && call->Size == 2176u && call->Data != NULL &&
                 memcmp(call->Data, &f.Huff, sizeof(f.Huff)) == 0,
             "the Huffman table is %lu byte(s), %s MjpParse", (unsigned long)(call != NULL ? call->Size : 0u),
             call != NULL && call->Data != NULL && memcmp(call->Data, &f.Huff, sizeof(f.Huff)) == 0 ? "equal to"
                                                                                                  : "not equal to");

    call = mjt_dev_call_of(&env.Mock, D3D11_VIDEO_DECODER_BUFFER_BITSTREAM);
    MjtCheck(report, "dev.one-frame-bitstream",
             call != NULL && call->Data != NULL && f.Bytes == image->EoiBytes &&
                 memcmp(call->Data, image->Data, f.Bytes) == 0,
             "the bitstream is %lu byte(s) in a %lu byte buffer (want %lu, equal to the file)",
             (unsigned long)f.Bytes, (unsigned long)(call != NULL ? call->Size : 0u),
             (unsigned long)image->EoiBytes);

    for (i = 0u; i < env.Mock.DescCount; i++) {
        if (i == 0u) {
            MjtCheck(report, "dev.one-frame-desc-picture",
                     env.Mock.Desc[i].BufferType == D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS &&
                         env.Mock.Desc[i].DataSize == 64u,
                     "descriptor %lu is type %lu size %lu", (unsigned long)i,
                     (unsigned long)env.Mock.Desc[i].BufferType, (unsigned long)env.Mock.Desc[i].DataSize);
        } else if (i == 3u) {
            MjtCheck(report, "dev.one-frame-desc-bitstream",
                     env.Mock.Desc[i].BufferType == D3D11_VIDEO_DECODER_BUFFER_BITSTREAM &&
                         env.Mock.Desc[i].DataSize == image->EoiBytes,
                     "descriptor %lu is type %lu size %lu", (unsigned long)i,
                     (unsigned long)env.Mock.Desc[i].BufferType, (unsigned long)env.Mock.Desc[i].DataSize);
        }
    }
    mjt_dev_teardown(&env);
}

/* 没有 DHT：jpeg-mjpeg-field（468×156、4:2:2、码流 121,209 字节）。 */
static void
mjt_dev_case_no_dht(MjtReport *report)
{
    MjtDevEnv env;
    MJP_FRAME f;
    char why[200];
    const VDVJ_IMAGE *image = &k_vdvj_decode[3];
    const MjtDevCall *call;
    HRESULT hr;

    why[0] = 0;
    if (!mjt_dev_setup(&env, 6u, DXGI_FORMAT_NV12)) {
        MjtCheck(report, "dev.setup-no-dht", 0, "the engine could not be set up");
        return;
    }
    if (!mjt_dev_parse(image, &f, why, sizeof(why))) {
        MjtCheck(report, "dev.parse-no-dht", 0, "%s", why);
        mjt_dev_teardown(&env);
        return;
    }
    if (f.HaveHuff != 0) {
        MjtCheck(report, "dev.no-dht-input", 0, "%s has a DHT", image->Name);
        mjt_dev_teardown(&env);
        return;
    }
    hr = mjt_dev_decode0(&env.Dev, &f, image->Data, NULL);
    call = mjt_dev_call_of(&env.Mock, D3D11_VIDEO_DECODER_BUFFER_HUFFMAN_TABLE);
    MjtCheck(report, "dev.no-dht",
             SUCCEEDED(hr) && env.Mock.GetCalls == 3u && env.Mock.SubmitCount == 3u && call == NULL,
             "MjdDecode hr=0x%08lX, %lu get(s), %lu submitted, Huffman table %s", (unsigned long)hr,
             (unsigned long)env.Mock.GetCalls, (unsigned long)env.Mock.SubmitCount, call == NULL ? "not asked" : "asked");
    call = mjt_dev_call_of(&env.Mock, D3D11_VIDEO_DECODER_BUFFER_BITSTREAM);
    MjtCheck(report, "dev.no-dht-bitstream",
             call != NULL && f.Bytes == image->EoiBytes &&
                 env.Mock.Desc[env.Mock.DescCount - 1u].DataSize == image->EoiBytes,
             "bitstream %lu byte(s), descriptor %lu byte(s) (want %lu)", (unsigned long)f.Bytes,
             (unsigned long)env.Mock.Desc[env.Mock.DescCount - 1u].DataSize, (unsigned long)image->EoiBytes);
    mjt_dev_teardown(&env);
}

/* 反馈号：连续三帧是 1、2、3；起点 0xFFFFFFFF 时是 0xFFFFFFFF、1。 */
static void
mjt_dev_case_feedback(MjtReport *report)
{
    MjtDevEnv env;
    MJP_FRAME f;
    char why[200];
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    UINT32 values[3];
    UINT32 i;
    int ok;
    HRESULT hr;

    why[0] = 0;
    if (!mjt_dev_setup(&env, 6u, DXGI_FORMAT_NV12)) {
        MjtCheck(report, "dev.setup-feedback", 0, "the engine could not be set up");
        return;
    }
    if (!mjt_dev_parse(image, &f, why, sizeof(why))) {
        MjtCheck(report, "dev.parse-feedback", 0, "%s", why);
        mjt_dev_teardown(&env);
        return;
    }

    for (i = 0u; i < 3u; i++) {
        mjt_dev_mock_reset(&env.Mock);
        env.Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;
        hr = mjt_dev_decode0(&env.Dev, &f, image->Data, NULL);
        values[i] = mjt_dev_feedback_of(mjt_dev_call_of(&env.Mock, D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS));
        if (FAILED(hr)) {
            break;
        }
    }
    ok = i == 3u && values[0] == 1u && values[1] == 2u && values[2] == 3u;
    MjtCheck(report, "dev.feedback-increment", ok, "feedback=%lu,%lu,%lu (want 1,2,3)", (unsigned long)values[0],
             (unsigned long)values[1], (unsigned long)values[2]);

    /* 回绕：引擎的反馈号置 0xFFFFFFFF，两帧应是 0xFFFFFFFF 与 1（0 跳过）。 */
    env.Dev.Feedback = 0xFFFFFFFFu;
    for (i = 0u; i < 2u; i++) {
        mjt_dev_mock_reset(&env.Mock);
        env.Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;
        hr = mjt_dev_decode0(&env.Dev, &f, image->Data, NULL);
        values[i] = mjt_dev_feedback_of(mjt_dev_call_of(&env.Mock, D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS));
        if (FAILED(hr)) {
            break;
        }
    }
    MjtCheck(report, "dev.feedback-wrap", i == 2u && values[0] == 0xFFFFFFFFu && values[1] == 1u,
             "feedback=0x%08lX,0x%08lX (want 0xFFFFFFFF,1)", (unsigned long)values[0], (unsigned long)values[1]);
    mjt_dev_teardown(&env);
}

/* 提交失败：SubmitDecoderBuffers 返回 E_FAIL。 */
static void
mjt_dev_case_submit_fails(MjtReport *report)
{
    MjtDevEnv env;
    MJP_FRAME f;
    char why[200];
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    HRESULT hr;

    why[0] = 0;
    if (!mjt_dev_setup(&env, 6u, DXGI_FORMAT_NV12)) {
        MjtCheck(report, "dev.setup-submit-fails", 0, "the engine could not be set up");
        return;
    }
    if (!mjt_dev_parse(image, &f, why, sizeof(why))) {
        MjtCheck(report, "dev.parse-submit-fails", 0, "%s", why);
        mjt_dev_teardown(&env);
        return;
    }
    mjt_log_begin(0);
    env.Mock.SubmitHr = E_FAIL;
    hr = mjt_dev_decode0(&env.Dev, &f, image->Data, NULL);
    MjtCheck(report, "dev.submit-failure", hr == E_FAIL && env.Mock.Ends == 1u,
             "MjdDecode hr=0x%08lX (want 0x80004005), DecoderEndFrame called %lu time(s) (want 1)",
             (unsigned long)hr, (unsigned long)env.Mock.Ends);
    MjtCheck(report, "dev.submit-failure-log", mjt_dev_log_has("SubmitDecoderBuffers", "0x80004005"),
             "no log line holds both SubmitDecoderBuffers and 0x80004005");
    mjt_dev_teardown(&env);
}

/* 建解码器失败：工厂给出解码器但返回 E_FAIL。引擎必须当场放掉它，Releases 与 Creates 相等。 */
static void
mjt_dev_case_create_fails(MjtReport *report)
{
    MjtDevEnv env;
    MJP_FRAME f;
    char why[200];
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    HRESULT hr;

    why[0] = 0;
    if (!mjt_dev_setup(&env, 6u, DXGI_FORMAT_NV12)) {
        MjtCheck(report, "dev.setup-create-fails", 0, "the engine could not be set up");
        return;
    }
    if (!mjt_dev_parse(image, &f, why, sizeof(why))) {
        MjtCheck(report, "dev.parse-create-fails", 0, "%s", why);
        mjt_dev_teardown(&env);
        return;
    }
    env.Factory.Partial = 1;
    mjt_log_begin(0);
    hr = mjt_dev_decode0(&env.Dev, &f, image->Data, NULL);
    MjtCheck(report, "dev.create-failure",
             hr == E_FAIL && env.Factory.Creates == 1u && env.Factory.Releases == 1u && env.Dev.Decoder == NULL,
             "MjdDecode hr=0x%08lX (want 0x80004005), %lu built, %lu released, decoder=%s", (unsigned long)hr,
             (unsigned long)env.Factory.Creates, (unsigned long)env.Factory.Releases,
             env.Dev.Decoder == NULL ? "none" : "held");
    MjtCheck(report, "dev.create-failure-log", mjt_dev_log_has("CreateVideoDecoder", "0x80004005"),
             "no log line holds both CreateVideoDecoder and 0x80004005");
    mjt_dev_teardown(&env);
    MjtCheck(report, "dev.create-failure-releases", env.Factory.Releases == env.Factory.Creates,
             "after close: %lu released of %lu built", (unsigned long)env.Factory.Releases,
             (unsigned long)env.Factory.Creates);
}

/* 解码器重建：227×149 4:2:0 两帧之后再来 1280×720 4:2:2。 */
static void
mjt_dev_case_decoder_rebuild(MjtReport *report)
{
    MjtDevEnv env;
    MJP_FRAME f420;
    MJP_FRAME f422;
    char why[200];
    const VDVJ_IMAGE *image420 = &k_vdvj_decode[0];
    const VDVJ_IMAGE *image422 = &k_vdvj_decode[1];
    HRESULT hr = E_FAIL;
    UINT32 i;

    why[0] = 0;
    if (!mjt_dev_setup(&env, 6u, DXGI_FORMAT_NV12)) {
        MjtCheck(report, "dev.setup-rebuild", 0, "the engine could not be set up");
        return;
    }
    if (!mjt_dev_parse(image420, &f420, why, sizeof(why)) || !mjt_dev_parse(image422, &f422, why, sizeof(why))) {
        MjtCheck(report, "dev.parse-rebuild", 0, "%s", why);
        mjt_dev_teardown(&env);
        return;
    }
    if (f420.Sampling != image420->Sampling || f422.Sampling != image422->Sampling ||
        f422.Width != image422->Width || f422.Height != image422->Height) {
        MjtCheck(report, "dev.rebuild-input", 0,
                 "the two built-in images do not match vdecprobe_jpeg_vectors.h (sampling %lu/%lu, %lux%lu)",
                 (unsigned long)f420.Sampling, (unsigned long)f422.Sampling, (unsigned long)f422.Width,
                 (unsigned long)f422.Height);
        mjt_dev_teardown(&env);
        return;
    }
    for (i = 0u; i < 2u; i++) {
        mjt_dev_mock_reset(&env.Mock);
        env.Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;
        hr = mjt_dev_decode0(&env.Dev, &f420, image420->Data, NULL);
        if (FAILED(hr)) {
            break;
        }
    }
    if (SUCCEEDED(hr)) {
        mjt_dev_mock_reset(&env.Mock);
        env.Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;
        hr = mjt_dev_decode0(&env.Dev, &f422, image422->Data, NULL);
    }
    MjtCheck(report, "dev.decoder-rebuild", SUCCEEDED(hr) && env.Factory.Creates == 2u,
             "MjdDecode hr=0x%08lX, the decoder was built %lu time(s) (want 2)", (unsigned long)hr,
             (unsigned long)env.Factory.Creates);
    mjt_dev_teardown(&env);
}

/* 关闭放掉解码器：解两次不同尺寸（解码器建两次）之后关闭，模拟工厂的 Releases 与 Creates 相等，
 * 解码器的四项缓存清空。 */
static void
mjt_dev_case_close_releases(MjtReport *report)
{
    MjtDevEnv env;
    MJP_FRAME f420;
    MJP_FRAME f422;
    char why[200];
    const VDVJ_IMAGE *image420 = &k_vdvj_decode[0];
    const VDVJ_IMAGE *image422 = &k_vdvj_decode[1];
    int ok;
    HRESULT hr;

    why[0] = 0;
    if (!mjt_dev_setup(&env, 6u, DXGI_FORMAT_NV12)) {
        MjtCheck(report, "dev.setup-close-releases", 0, "the engine could not be set up");
        return;
    }
    if (!mjt_dev_parse(image420, &f420, why, sizeof(why)) || !mjt_dev_parse(image422, &f422, why, sizeof(why))) {
        MjtCheck(report, "dev.parse-close-releases", 0, "%s", why);
        mjt_dev_teardown(&env);
        return;
    }
    hr = mjt_dev_decode0(&env.Dev, &f420, image420->Data, NULL);
    if (SUCCEEDED(hr)) {
        hr = mjt_dev_decode0(&env.Dev, &f422, image422->Data, NULL);
    }
    MjtCheck(report, "dev.close-replaces-decoder",
             SUCCEEDED(hr) && env.Factory.Creates == 2u && env.Factory.Releases == 1u,
             "MjdDecode hr=0x%08lX, %lu built, %lu released (want 2 built, 1 released for the replaced decoder)",
             (unsigned long)hr, (unsigned long)env.Factory.Creates, (unsigned long)env.Factory.Releases);
    mjt_dev_teardown(&env);
    ok = env.Factory.Creates == 2u && env.Factory.Releases == env.Factory.Creates && env.Dev.Decoder == NULL &&
         IsEqualGUID(&env.Dev.DecoderProfile, &GUID_NULL) && env.Dev.DecoderWidth == 0u &&
         env.Dev.DecoderHeight == 0u && env.Dev.DecoderFormat == DXGI_FORMAT_UNKNOWN;
    MjtCheck(report, "dev.close-releases", ok,
             "after close: %lu released of %lu built, decoder=%s, profile %s null, %lux%lu format=%lu "
             "(want equal counts, no decoder, null profile, 0x0, format 0)",
             (unsigned long)env.Factory.Releases, (unsigned long)env.Factory.Creates,
             env.Dev.Decoder == NULL ? "none" : "held",
             IsEqualGUID(&env.Dev.DecoderProfile, &GUID_NULL) ? "is" : "is not", (unsigned long)env.Dev.DecoderWidth,
             (unsigned long)env.Dev.DecoderHeight, (unsigned long)env.Dev.DecoderFormat);
}

/* 设备更换：报 MF_E_DXGI_NEW_VIDEO_DEVICE 之后重开、下一帧按新设备重建解码器，关闭之后
 * Releases 与 Creates 相等。 */
static void
mjt_dev_case_device_change(MjtReport *report)
{
    MjtDevEnv env;
    MJP_FRAME f;
    char why[200];
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    BOOL changed = FALSE;
    HRESULT hr, hrTest;

    why[0] = 0;
    if (!mjt_dev_setup(&env, 6u, DXGI_FORMAT_NV12)) {
        MjtCheck(report, "dev.setup-device-change", 0, "the engine could not be set up");
        return;
    }
    if (!mjt_dev_parse(image, &f, why, sizeof(why))) {
        MjtCheck(report, "dev.parse-device-change", 0, "%s", why);
        mjt_dev_teardown(&env);
        return;
    }
    if (!mjt_dev_device_install(&env)) {
        MjtCheck(report, "dev.install-device-change", 0, "the mock device could not be installed");
        mjt_dev_teardown(&env);
        return;
    }
    hr = mjt_dev_decode0(&env.Dev, &f, image->Data, NULL);
    if (FAILED(hr)) {
        MjtCheck(report, "dev.device-change-first-frame", 0, "the first frame hr=0x%08lX", (unsigned long)hr);
        mjt_dev_teardown(&env);
        return;
    }

    /* 设备换了：TestDevice 报 NEW，重建时关掉旧解码器。 */
    env.Device.TestHr = MF_E_DXGI_NEW_VIDEO_DEVICE;
    env.Dev.OwnDevice = 1;
    env.Dev.OwnAdapter = 1u;
    hrTest = MjdTestDevice(&env.Dev, &changed);
    MjtCheck(report, "dev.device-change-own", env.Dev.OwnDevice && env.Dev.OwnAdapter == 1u,
             "the reopened private device lost its system-memory output mode");
    MjtCheck(report, "dev.device-change",
             SUCCEEDED(hrTest) && changed != FALSE && env.Device.Opens == 2u && env.Factory.Releases == 1u &&
                 env.Dev.Decoder == NULL,
             "MjdTestDevice hr=0x%08lX changed=%d opens=%lu released=%lu decoder=%s (want S_OK, 1, 2, 1, none)",
             (unsigned long)hrTest, (int)changed, (unsigned long)env.Device.Opens,
             (unsigned long)env.Factory.Releases, env.Dev.Decoder == NULL ? "none" : "held");

    /* 新设备上的一帧：解码器的四项缓存已清空，所以新建而不是复用旧句柄。池在 MjdTestDevice 里
     * 按同样的份数重建（测试池同样重建）。 */
    env.Device.TestHr = S_OK;
    MjtCheck(report, "dev.device-change-pool", env.Dev.Slots == 6u && env.Dev.FreeSlots == 6u,
             "after the change the pool has %lu slot(s), %lu free (want 6, 6)", (unsigned long)env.Dev.Slots,
             (unsigned long)env.Dev.FreeSlots);
    hr = mjt_dev_decode0(&env.Dev, &f, image->Data, NULL);
    MjtCheck(report, "dev.device-change-decoder",
             SUCCEEDED(hr) && env.Factory.Creates == 2u && env.Device.CapsCalls == 1u,
             "the frame after the change hr=0x%08lX, %lu built (want 2 rebuilt on the new device), "
             "%lu caps read(s) (want 1)",
             (unsigned long)hr, (unsigned long)env.Factory.Creates, (unsigned long)env.Device.CapsCalls);
    mjt_dev_teardown(&env);
    MjtCheck(report, "dev.device-change-releases", env.Factory.Releases == env.Factory.Creates,
             "after close: %lu released of %lu built", (unsigned long)env.Factory.Releases,
             (unsigned long)env.Factory.Creates);
}

/* 输出类型不再被支持：当前输出是 YUY2，新设备不报 4:2:2 收 YUY2 时 MjdTestDevice 返回
 * MF_E_UNSUPPORTED_D3D_TYPE，写一行含 YUY2 的原因，能力读数作废。 */
static void
mjt_dev_case_output_type_changed(MjtReport *report)
{
    MjtDevEnv env;
    BOOL changed = FALSE;
    HRESULT hr;

    if (!mjt_dev_setup(&env, 6u, DXGI_FORMAT_YUY2)) {
        MjtCheck(report, "dev.setup-output-changed", 0, "the engine could not be set up");
        return;
    }
    if (!mjt_dev_device_install(&env)) {
        MjtCheck(report, "dev.install-output-changed", 0, "the mock device could not be installed");
        mjt_dev_teardown(&env);
        return;
    }
    /* 新设备只报 4:2:0 收 NV12：YUY2 没有来源。 */
    env.Device.Caps.PresentMask = 0x1u;
    env.Device.Caps.Nv12Mask = 0x1u;
    env.Device.Caps.Yuy2 = 0;
    env.Device.TestHr = MF_E_DXGI_NEW_VIDEO_DEVICE;
    mjt_log_begin(0);
    hr = MjdTestDevice(&env.Dev, &changed);
    MjtCheck(report, "dev.output-type-changed",
             hr == MF_E_UNSUPPORTED_D3D_TYPE && changed != FALSE && env.Device.Opens == 2u && env.Dev.CapsValid == 0,
             "MjdTestDevice hr=0x%08lX (want 0x%08lX), changed=%d, opens=%lu, caps valid=%d", (unsigned long)hr,
             (unsigned long)MF_E_UNSUPPORTED_D3D_TYPE, (int)changed, (unsigned long)env.Device.Opens,
             env.Dev.CapsValid);
    MjtCheck(report, "dev.output-type-changed-log", mjt_dev_log_has("MjdTestDevice", "YUY2"),
             "no log line holds both MjdTestDevice and YUY2");
    mjt_dev_teardown(&env);
}

/* 池满：N = 5，取 5 个不归还，第 6 次取不到；归还一个后取到。 */
static void
mjt_dev_case_pool_full(MjtReport *report)
{
    MjtDevEnv env;
    UINT32 slot = 0u, i;
    HRESULT hr = S_OK;
    HRESULT last;

    if (!mjt_dev_setup(&env, 5u, DXGI_FORMAT_NV12)) {
        MjtCheck(report, "dev.setup-pool-full", 0, "the engine could not be set up");
        return;
    }
    for (i = 0u; i < 5u; i++) {
        hr = MjdPoolAcquire(&env.Dev, &slot);
        if (FAILED(hr)) {
            break;
        }
    }
    last = MjdPoolAcquire(&env.Dev, &slot);
    MjtCheck(report, "dev.pool-full", i == 5u && SUCCEEDED(hr) && last == MF_E_NOTACCEPTING,
             "five takes: hr=0x%08lX, the sixth hr=0x%08lX (want 0x%08lX)", (unsigned long)hr, (unsigned long)last,
             (unsigned long)MF_E_NOTACCEPTING);
    MjdSampleGone(&env.Dev, 0u, env.Dev.Generation);
    {
        UINT32 freeAfter = env.Dev.FreeSlots;

        hr = MjdPoolAcquire(&env.Dev, &slot);
        MjtCheck(report, "dev.pool-release",
                 hr == S_OK && slot == 0u && freeAfter == 1u && env.Dev.FreeSlots == 0u,
                 "after one return: free=%lu then acquire hr=0x%08lX slot=%lu free=%lu (want 1, S_OK, 0, 0)",
                 (unsigned long)freeAfter, (unsigned long)hr, (unsigned long)slot,
                 (unsigned long)env.Dev.FreeSlots);
    }
    mjt_dev_teardown(&env);
}

/* 旧池的样本：池重建之后旧池的样本回来，只放弃、空闲槽数不变。 */
static void
mjt_dev_case_old_pool_sample(MjtReport *report)
{
    MjtDevEnv env;
    UINT32 slot = 0u, oldGeneration, freeBefore;
    HRESULT hr;

    if (!mjt_dev_setup(&env, 5u, DXGI_FORMAT_NV12)) {
        MjtCheck(report, "dev.setup-old-pool", 0, "the engine could not be set up");
        return;
    }
    oldGeneration = env.Dev.Generation;
    hr = MjdPoolAcquire(&env.Dev, &slot);
    MjtCheck(report, "dev.old-pool-acquire", hr == S_OK, "MjdPoolAcquire hr=0x%08lX", (unsigned long)hr);
    if (FAILED(MjdTestPool(&env.Dev, 5u, DXGI_FORMAT_NV12, NULL))) {
        MjtCheck(report, "dev.old-pool-rebuild", 0, "the second test pool could not be built");
        mjt_dev_teardown(&env);
        return;
    }
    freeBefore = env.Dev.FreeSlots;
    MjdSampleGone(&env.Dev, slot, oldGeneration);
    MjtCheck(report, "dev.old-pool-sample",
             env.Dev.FreeSlots == freeBefore && env.Dev.Generation != oldGeneration && env.Dev.Busy[slot] == 0,
             "after the old sample came back: free=%lu (was %lu), generation %lu (was %lu), slot %lu busy=%d",
             (unsigned long)env.Dev.FreeSlots, (unsigned long)freeBefore, (unsigned long)env.Dev.Generation,
             (unsigned long)oldGeneration, (unsigned long)slot, env.Dev.Busy[slot]);
    mjt_dev_teardown(&env);
}

/* 越界的槽号：样本回收回调给的槽号不合法时只记一行详细行，不读槽数组（防御性上界），
 * 空闲槽数与忙标记都保持不变。 */
static void
mjt_dev_case_sample_gone_range(MjtReport *report)
{
    MjtDevEnv env;
    UINT32 freeBefore, busyBefore;
    UINT32 slot = 0u;

    if (!mjt_dev_setup(&env, 5u, DXGI_FORMAT_NV12)) {
        MjtCheck(report, "dev.setup-sample-range", 0, "the engine could not be set up");
        return;
    }
    if (FAILED(MjdPoolAcquire(&env.Dev, &slot))) {
        MjtCheck(report, "dev.sample-range-acquire", 0, "no slot could be taken");
        mjt_dev_teardown(&env);
        return;
    }
    freeBefore = env.Dev.FreeSlots;
    busyBefore = (UINT32)env.Dev.Busy[slot];
    MjdSampleGone(&env.Dev, MJD_MAX_SLOTS, env.Dev.SlotGenerations[slot]);
    MjdSampleGone(&env.Dev, 0xFFFFFFFFu, 0u);
    MjtCheck(report, "dev.sample-gone-range",
             env.Dev.FreeSlots == freeBefore && (UINT32)env.Dev.Busy[slot] == busyBefore && busyBefore == 1u,
             "after two out-of-range samples: free=%lu (was %lu), slot %lu busy=%d (was %lu)",
             (unsigned long)env.Dev.FreeSlots, (unsigned long)freeBefore, (unsigned long)slot, env.Dev.Busy[slot],
             (unsigned long)busyBefore);
    mjt_dev_teardown(&env);
}

/* 真实池的客户端通知：只数回调次数（对象是静态的，引用计数不需要）。 */
static volatile LONG g_mjt_dev_pool_notes;

static HRESULT STDMETHODCALLTYPE mjt_dev_note_qi(IMFAsyncCallback *This, REFIID riid, void **ppv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IMFAsyncCallback)) {
        *ppv = This;
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE mjt_dev_note_addref(IMFAsyncCallback *This)
{
    (void)This;
    return 2u;
}

static ULONG STDMETHODCALLTYPE mjt_dev_note_release(IMFAsyncCallback *This)
{
    (void)This;
    return 1u;
}

static HRESULT STDMETHODCALLTYPE mjt_dev_note_params(IMFAsyncCallback *This, DWORD *flags, DWORD *queue)
{
    (void)This;
    (void)flags;
    (void)queue;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE mjt_dev_note_invoke(IMFAsyncCallback *This, IMFAsyncResult *result)
{
    (void)This;
    (void)result;
    (void)InterlockedIncrement(&g_mjt_dev_pool_notes);
    return S_OK;
}

static IMFAsyncCallbackVtbl g_mjt_dev_note_vtbl = {
    mjt_dev_note_qi, mjt_dev_note_addref, mjt_dev_note_release, mjt_dev_note_params, mjt_dev_note_invoke
};
static IMFAsyncCallback g_mjt_dev_note = { &g_mjt_dev_note_vtbl };

/* 等客户端通知到 want 次（回调在工作队列线程上）。 */
static int
mjt_dev_wait_notes(LONG want)
{
    ULONGLONG t0 = GetTickCount64();

    while (InterlockedCompareExchange(&g_mjt_dev_pool_notes, 0, 0) < want) {
        if (GetTickCount64() - t0 >= 2000u) {
            return 0;
        }
        Sleep(1);
    }
    return 1;
}

/* 下游在放掉样本之前对缓冲表做的改动（电脑实测 mfplat：两种情形放掉样本后跟踪回调都到达）。 */
#define MJT_DEV_REMOVE_ALL 1     /* RemoveAllBuffers：样本归还时不带缓冲 */
#define MJT_DEV_SWAP_FOREIGN 2   /* RemoveAllBuffers 再 AddBuffer 一块 MFCreateMemoryBuffer，下游随即放掉自己那份 */
/* 以下两种只用于真实的池（要有池纹理与 D3D11 设备），换上的同样是 DXGI 缓冲，只差纹理或层号。 */
#define MJT_DEV_SWAP_OTHER_LAYER 3     /* 换上池纹理另一层 (slot+1)%槽数 的 MFCreateDXGISurfaceBuffer */
#define MJT_DEV_SWAP_OTHER_TEXTURE 4   /* 换上另建的同规格纹理同一层的 MFCreateDXGISurfaceBuffer */

/* 按 tamper 建一块要换进样本的缓冲（REMOVE_ALL 不建，*out 置空）。真实池的两种：另一层直接取池纹理；
 * 另一块纹理按池纹理的描述在同一设备上新建，缓冲持有它，本函数放掉自己那份。 */
static HRESULT
mjt_dev_foreign_buffer(MjtDevEnv *env, int tamper, UINT32 slot, IMFMediaBuffer **out)
{
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D *other = NULL;
    HRESULT hr;

    *out = NULL;
    switch (tamper) {
    case MJT_DEV_SWAP_FOREIGN:
        return MFCreateMemoryBuffer(16u, out);
    case MJT_DEV_SWAP_OTHER_LAYER:
        if (env->Dev.PoolTexture == NULL || env->Dev.Slots < 2u) {
            return E_UNEXPECTED;
        }
        return MFCreateDXGISurfaceBuffer(&IID_ID3D11Texture2D, (IUnknown *)env->Dev.PoolTexture,
                                         (slot + 1u) % env->Dev.Slots, FALSE, out);
    case MJT_DEV_SWAP_OTHER_TEXTURE:
        if (env->Dev.PoolTexture == NULL || env->Dev.D3DDevice == NULL) {
            return E_UNEXPECTED;
        }
        ID3D11Texture2D_GetDesc(env->Dev.PoolTexture, &desc);
        hr = ID3D11Device_CreateTexture2D(env->Dev.D3DDevice, &desc, NULL, &other);
        if (SUCCEEDED(hr) && other == NULL) hr = E_FAIL;
        if (SUCCEEDED(hr)) hr = MFCreateDXGISurfaceBuffer(&IID_ID3D11Texture2D, (IUnknown *)other, slot, FALSE, out);
        if (other != NULL) ID3D11Texture2D_Release(other);
        return hr;
    default:
        return S_OK;
    }
}

/* no-buffer 与 foreign-buffer 两行正文开头的片段。原因名写在行末，单测的日志捕获每行只留前
 * 200 个字符，所以按正文找。 */
#define MJT_DEV_NO_BUFFER_TEXT "holds no media buffer (the last sample came back without its buffer)"
#define MJT_DEV_FOREIGN_TEXT "came back with a buffer that is not its layer"

/* 取一个槽解一帧，按 tamper 改样本的缓冲表，放掉样本，等回调到达（2000 ms）。*slot 写回这一帧的槽。
 * 返回 0 表示这一帧没有交出样本或回调没有到达，why 写出哪一步。 */
static int
mjt_dev_tampered_frame(MjtDevEnv *env, const VDVJ_IMAGE *image, const MJP_FRAME *f, int tamper, UINT32 *slot,
                       char *why, size_t cap)
{
    IMFSample *sample = NULL;
    IMFMediaBuffer *foreign = NULL;
    LONG notes;
    HRESULT hr;

    mjt_dev_mock_reset(&env->Mock);
    env->Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;
    hr = MjdPoolAcquire(&env->Dev, slot);
    if (SUCCEEDED(hr)) hr = MjdDecode(&env->Dev, slot, f, image->Data, &sample);
    if (FAILED(hr) || sample == NULL) {
        snprintf(why, cap, "acquire and decode hr=0x%08lX sample=%p", (unsigned long)hr, (void *)sample);
        return 0;
    }
    /* 外来缓冲在取下本池缓冲之前建：本池缓冲取下即删除，之后再建的内存缓冲可能分到同一地址，测试池
     * 按地址核对时就无法识别（见 mjpgdev.c 的 mjd_buffer_mismatch）。 */
    hr = mjt_dev_foreign_buffer(env, tamper, *slot, &foreign);
    if (SUCCEEDED(hr)) hr = IMFSample_RemoveAllBuffers(sample);
    if (SUCCEEDED(hr) && foreign != NULL) hr = IMFSample_AddBuffer(sample, foreign);
    if (foreign != NULL) IMFMediaBuffer_Release(foreign);
    notes = InterlockedCompareExchange(&g_mjt_dev_pool_notes, 0, 0);
    IMFSample_Release(sample);
    if (FAILED(hr)) {
        snprintf(why, cap, "changing the buffers of the sample hr=0x%08lX", (unsigned long)hr);
        return 0;
    }
    if (!mjt_dev_wait_notes(notes + 1)) {
        snprintf(why, cap, "no tracked-sample callback within 2000 ms after the sample was released");
        return 0;
    }
    return 1;
}

/* 测试池一侧的归还核对（没有纹理，按交出时记下的缓冲地址核对）。2 个槽，输入 jpeg-testorig：
 * - 样本放掉前 RemoveAllBuffers：回调到达，槽空闲、槽里没有缓冲。下一次取槽时测试池没有纹理可建，
 *   该槽写 MjdPoolAcquire no-buffer 一行、保持空闲，取槽接着取到另一个有缓冲的槽（空闲数 1）；
 *   另一个槽忙着时再取槽，只剩没有缓冲的槽，取槽失败（不是 MF_E_NOTACCEPTING），该槽仍空闲。
 * - 样本放掉前换上一块内存缓冲：回调到达，写 MjdSampleGone foreign-buffer 一行，外来缓冲不进槽，
 *   槽空闲、槽里没有缓冲。 */
static void
mjt_dev_case_test_pool_tamper(MjtReport *report)
{
    MjtDevEnv env;
    MJP_FRAME f;
    char why[200];
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    UINT32 slot = 0u, again = 0xFFFFFFFFu, next = 0u;
    int ok;
    HRESULT hr;

    why[0] = 0;
    if (!mjt_dev_setup(&env, 2u, DXGI_FORMAT_NV12) ||
        FAILED(MjdTestPool(&env.Dev, 2u, DXGI_FORMAT_NV12, &g_mjt_dev_note))) {
        MjtCheck(report, "dev.setup-test-tamper", 0, "the engine could not be set up");
        return;
    }
    if (!mjt_dev_parse(image, &f, why, sizeof(why))) {
        MjtCheck(report, "dev.parse-test-tamper", 0, "%s", why);
        mjt_dev_teardown(&env);
        return;
    }

    mjt_log_begin(0);
    ok = mjt_dev_tampered_frame(&env, image, &f, MJT_DEV_REMOVE_ALL, &slot, why, sizeof(why));
    MjtCheck(report, "dev.test-removed-back",
             ok && slot < 2u && env.Dev.Busy[slot] == 0 && env.Dev.Buffers[slot] == NULL && env.Dev.FreeSlots == 2u,
             "RemoveAllBuffers before release: %s; slot %lu busy=%d buffer %s, %lu free (want free, no buffer, 2)",
             ok ? "callback arrived" : why, (unsigned long)slot, slot < 2u ? env.Dev.Busy[slot] : -1,
             slot < 2u && env.Dev.Buffers[slot] != NULL ? "set" : "NULL", (unsigned long)env.Dev.FreeSlots);
    /* 这时 slot 号槽空闲而没有缓冲，另一个槽空闲且有缓冲：取槽先试到没有缓冲的槽（写 no-buffer），
     * 接着试下一个空闲槽，取到有缓冲的那个。 */
    hr = MjdPoolAcquire(&env.Dev, &again);
    MjtCheck(report, "dev.test-removed-other-slot",
             hr == S_OK && slot < 2u && again == 1u - slot && env.Dev.Busy[again] != 0 && env.Dev.Buffers[again] != NULL &&
                 env.Dev.Busy[slot] == 0 && env.Dev.Buffers[slot] == NULL && env.Dev.FreeSlots == 1u &&
                 mjt_dev_log_has("MjdPoolAcquire", MJT_DEV_NO_BUFFER_TEXT),
             "the next take hr=0x%08lX slot %lu (want %lu with its buffer), no-buffer line %s, slot %lu busy=%d "
             "buffer %s, %lu free (want S_OK, the line, free, NULL, 1)", (unsigned long)hr, (unsigned long)again,
             (unsigned long)(1u - slot), mjt_dev_log_has("MjdPoolAcquire", MJT_DEV_NO_BUFFER_TEXT) ? "written" : "missing",
             (unsigned long)slot, slot < 2u ? env.Dev.Busy[slot] : -1,
             slot < 2u && env.Dev.Buffers[slot] != NULL ? "set" : "NULL", (unsigned long)env.Dev.FreeSlots);
    /* 有缓冲的槽忙着时只剩没有缓冲的空闲槽：取槽失败，该槽保持空闲。 */
    hr = MjdPoolAcquire(&env.Dev, &next);
    MjtCheck(report, "dev.test-removed-no-buffer",
             FAILED(hr) && hr != MF_E_NOTACCEPTING && env.Dev.Busy[slot] == 0 && env.Dev.FreeSlots == 1u,
             "the take with only the bufferless slot free hr=0x%08lX, slot %lu busy=%d, %lu free (want a failure "
             "other than MF_E_NOTACCEPTING, free, 1)", (unsigned long)hr, (unsigned long)slot, env.Dev.Busy[slot],
             (unsigned long)env.Dev.FreeSlots);
    if (again < 2u && env.Dev.Busy[again] != 0) {
        MjdSampleGone(&env.Dev, again, env.Dev.SlotGenerations[again]);
    }

    /* 换一个新的测试池（每槽都有缓冲）再做外来缓冲一例。 */
    if (FAILED(MjdTestPool(&env.Dev, 2u, DXGI_FORMAT_NV12, &g_mjt_dev_note))) {
        MjtCheck(report, "dev.test-tamper-rebuild", 0, "the second test pool could not be built");
        mjt_dev_teardown(&env);
        return;
    }
    mjt_log_begin(0);
    ok = mjt_dev_tampered_frame(&env, image, &f, MJT_DEV_SWAP_FOREIGN, &slot, why, sizeof(why));
    MjtCheck(report, "dev.test-foreign-back",
             ok && slot < 2u && env.Dev.Busy[slot] == 0 && env.Dev.Buffers[slot] == NULL && env.Dev.FreeSlots == 2u &&
                 mjt_dev_log_has("MjdSampleGone", MJT_DEV_FOREIGN_TEXT),
             "a memory buffer swapped in before release: %s; slot %lu busy=%d buffer %s, %lu free, foreign-buffer "
             "line %s (want free, no buffer, 2, written)", ok ? "callback arrived" : why, (unsigned long)slot,
             slot < 2u ? env.Dev.Busy[slot] : -1, slot < 2u && env.Dev.Buffers[slot] != NULL ? "set" : "NULL",
             (unsigned long)env.Dev.FreeSlots, mjt_dev_log_has("MjdSampleGone", MJT_DEV_FOREIGN_TEXT) ? "written" : "missing");
    mjt_dev_teardown(&env);
}

/* 交出的样本第 0 个缓冲是哪个纹理的哪一层（真实的池）。取不到时返回失败的 HRESULT。 */
static HRESULT
mjt_dev_layer_of(IMFSample *sample, const void **resource, UINT *index)
{
    IMFMediaBuffer *buffer = NULL;
    IMFDXGIBuffer *dxgi = NULL;
    ID3D11Texture2D *texture = NULL;
    HRESULT hr;

    *resource = NULL;
    *index = 0xFFFFFFFFu;
    hr = IMFSample_GetBufferByIndex(sample, 0u, &buffer);
    if (SUCCEEDED(hr)) hr = IMFMediaBuffer_QueryInterface(buffer, &IID_IMFDXGIBuffer, (void **)&dxgi);
    if (SUCCEEDED(hr)) hr = IMFDXGIBuffer_GetResource(dxgi, &IID_ID3D11Texture2D, (void **)&texture);
    if (SUCCEEDED(hr)) {
        *resource = texture;
        ID3D11Texture2D_Release(texture);
        hr = IMFDXGIBuffer_GetSubresourceIndex(dxgi, index);
    }
    if (dxgi != NULL) IMFDXGIBuffer_Release(dxgi);
    if (buffer != NULL) IMFMediaBuffer_Release(buffer);
    return hr;
}

/* 真实的池：下游改过缓冲表的样本归还之后，下一帧取到同一个槽，交出的是该层重建的 DXGI 缓冲
 * （GetResource 是池的纹理、GetSubresourceIndex 等于槽号）。调用时池的槽全部空闲，取槽取最小的
 * 空闲槽号，因此下一帧取到的就是刚归还的槽。backName 与 nextName 区分各例的检查项名。
 * field 是 foreign-buffer 一行应写出的不符一项（": <名字>=0x" 片段）；REMOVE_ALL 不换缓冲，传 NULL，
 * 期望不写 foreign-buffer。 */
static void
mjt_dev_real_tamper(MjtReport *report, MjtDevEnv *env, const VDVJ_IMAGE *image, const MJP_FRAME *f, int tamper,
                    const char *field, const char *backName, const char *nextName)
{
    static const char *const kWhat[] = {
        "", "RemoveAllBuffers", "a memory buffer swapped in", "a DXGI buffer of another pool layer swapped in",
        "a DXGI buffer of another texture swapped in"
    };
    IMFSample *sample = NULL;
    const void *resource = NULL;
    UINT index = 0u;
    UINT32 slot = 0u, next = 0xFFFFFFFFu;
    char why[200];
    int ok, foreignLine, fieldLine;
    LONG notes;
    HRESULT hr;

    why[0] = 0;
    mjt_log_begin(0);
    ok = mjt_dev_tampered_frame(env, image, f, tamper, &slot, why, sizeof(why));
    foreignLine = mjt_dev_log_has("MjdSampleGone", MJT_DEV_FOREIGN_TEXT);
    fieldLine = field != NULL && mjt_dev_log_has(MJT_DEV_FOREIGN_TEXT, field);
    MjtCheck(report, backName,
             ok && slot < 3u && env->Dev.Busy[slot] == 0 && env->Dev.Buffers[slot] == NULL && env->Dev.FreeSlots == 3u &&
                 (field != NULL ? foreignLine && fieldLine : !foreignLine),
             "%s before release: %s; slot %lu busy=%d buffer %s, %lu free, foreign-buffer line %s, field \"%s\" %s "
             "(want free, no buffer, 3, %s)", kWhat[tamper], ok ? "callback arrived" : why, (unsigned long)slot,
             slot < 3u ? env->Dev.Busy[slot] : -1, slot < 3u && env->Dev.Buffers[slot] != NULL ? "set" : "NULL",
             (unsigned long)env->Dev.FreeSlots, foreignLine ? "written" : "absent", field != NULL ? field : "-",
             fieldLine ? "found" : "not found", field != NULL ? "the line with that field" : "no line");

    mjt_dev_mock_reset(&env->Mock);
    env->Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;
    hr = MjdPoolAcquire(&env->Dev, &next);
    if (SUCCEEDED(hr)) hr = MjdDecode(&env->Dev, &next, f, image->Data, &sample);
    if (SUCCEEDED(hr) && sample != NULL) hr = mjt_dev_layer_of(sample, &resource, &index);
    MjtCheck(report, nextName,
             SUCCEEDED(hr) && sample != NULL && next == slot && resource == (const void *)env->Dev.PoolTexture &&
                 index == slot,
             "the next frame hr=0x%08lX slot %lu (want %lu), its buffer is resource %p layer %lu (want the pool "
             "texture %p, layer %lu)", (unsigned long)hr, (unsigned long)next, (unsigned long)slot, resource,
             (unsigned long)index, (void *)env->Dev.PoolTexture, (unsigned long)slot);
    if (sample != NULL) {
        notes = InterlockedCompareExchange(&g_mjt_dev_pool_notes, 0, 0);
        IMFSample_Release(sample);
        (void)mjt_dev_wait_notes(notes + 1);
    }
}

/* 设备更换时的槽簿记（测试池模拟池重建）：2 个槽，这一帧先取到旧池的 0 号槽，解码时 TestDevice 报
 * MF_E_DXGI_NEW_VIDEO_DEVICE，池重建（新池的槽都空闲）。期望：这一帧改用新池里取到的槽并标成忙
 * （新池 1 个空闲），交出的样本属于新池；下一帧取到的是另一个槽，同一时间一个槽只属于一帧。
 * 沿用旧槽号时新池里该槽仍是空闲，下一帧会取到同一个槽。输入是开发板实测用的 jpeg-testorig。 */
static void
mjt_dev_case_device_change_slot(MjtReport *report)
{
    MjtDevEnv env;
    MJP_FRAME f;
    char why[200];
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    IMFSample *sample = NULL;
    UINT32 slot = 0u, next = 0u, oldGeneration;
    LONG notes;
    HRESULT hr, hrNext;

    why[0] = 0;
    /* 池挂上计数的客户端通知：放掉引擎之前等回调到达（回调要用引擎，引擎在本函数的栈上）。 */
    if (!mjt_dev_setup(&env, 2u, DXGI_FORMAT_NV12) ||
        FAILED(MjdTestPool(&env.Dev, 2u, DXGI_FORMAT_NV12, &g_mjt_dev_note))) {
        MjtCheck(report, "dev.setup-change-slot", 0, "the engine could not be set up");
        return;
    }
    if (!mjt_dev_parse(image, &f, why, sizeof(why)) || !mjt_dev_device_install(&env)) {
        MjtCheck(report, "dev.install-change-slot", 0, "parse or mock device install failed (%s)", why);
        mjt_dev_teardown(&env);
        return;
    }
    oldGeneration = env.Dev.Generation;
    hr = MjdPoolAcquire(&env.Dev, &slot);
    MjtCheck(report, "dev.change-slot-acquire", hr == S_OK && slot == 0u, "MjdPoolAcquire hr=0x%08lX slot=%lu",
             (unsigned long)hr, (unsigned long)slot);

    env.Device.TestHr = MF_E_DXGI_NEW_VIDEO_DEVICE;
    mjt_log_begin(0);
    hr = MjdDecode(&env.Dev, &slot, &f, image->Data, &sample);
    env.Device.TestHr = S_OK;
    MjtCheck(report, "dev.change-slot-decode",
             SUCCEEDED(hr) && sample != NULL && env.Dev.Generation != oldGeneration,
             "MjdDecode across the device change hr=0x%08lX sample=%p pool %lu -> %lu", (unsigned long)hr,
             (void *)sample, (unsigned long)oldGeneration, (unsigned long)env.Dev.Generation);
    MjtCheck(report, "dev.change-slot-busy",
             slot < 2u && env.Dev.Busy[slot] != 0 && env.Dev.FreeSlots == 1u && env.Dev.Buffers[slot] == NULL,
             "after the change: frame slot %lu busy=%d, %lu free (want busy, 1 free), buffer %s (want handed out)",
             (unsigned long)slot, slot < 2u ? env.Dev.Busy[slot] : -1, (unsigned long)env.Dev.FreeSlots,
             slot < 2u && env.Dev.Buffers[slot] != NULL ? "in the slot" : "out");
    MjtCheck(report, "dev.change-slot-log", mjt_dev_log_has("MjdDecode", "moves from slot"),
             "no MjdDecode line says the frame moves to a slot of the new pool");
    hrNext = MjdPoolAcquire(&env.Dev, &next);
    MjtCheck(report, "dev.change-slot-next", hrNext == S_OK && next != slot,
             "the next frame hr=0x%08lX slot=%lu, the changed frame holds slot %lu (want another slot)",
             (unsigned long)hrNext, (unsigned long)next, (unsigned long)slot);
    if (hrNext == S_OK) {
        MjdSampleGone(&env.Dev, next, env.Dev.Generation);
    }
    if (sample != NULL) {
        notes = InterlockedCompareExchange(&g_mjt_dev_pool_notes, 0, 0);
        IMFSample_Release(sample);
        MjtCheck(report, "dev.change-slot-back", mjt_dev_wait_notes(notes + 1) && env.Dev.FreeSlots == 2u,
                 "after the sample was released: %lu of 2 slot(s) free (want the callback within 2000 ms and 2 free)",
                 (unsigned long)env.Dev.FreeSlots);
    }
    mjt_dev_teardown(&env);
}

/* 真实的输出纹理池：本机的硬件 D3D11 设备（带视频支持）经设备管理器交给引擎，解码调用面仍是模拟的。
 * 开发板上 mjpgprobe 每换一张图都重设输出类型，池因此重建；第一张图 jpeg-testorig 227x149 的池是
 * 228x150 NV12，第二张按 k_vdvj_decode[1] 的尺寸建。核对：
 * - 池已存在时再建（换尺寸）成功，代号加 1；
 * - 交出的样本带该层的 DXGI 缓冲，已装跟踪，交出期间槽里没有缓冲；放掉之后跟踪回调把缓冲放回槽里
 *   （3 个槽连解 9 帧）；
 * - 下游放掉样本前改过缓冲表（取下全部缓冲；换上内存缓冲、池纹理另一层的 DXGI 缓冲、另一块同规格
 *   纹理的 DXGI 缓冲）：槽空闲且没有缓冲，换上的三种各写 foreign-buffer、不符的一项依次是
 *   QueryInterface(IMFDXGIBuffer) hr、subresource index、resource；下一帧交出的是池纹理该层的缓冲；
 * - 池重建时还在外面的旧样本，归还时不进新池（新池空槽数不变、缓冲还是新池的），客户端通知仍然到达。
 * 本机无法创建带视频支持的硬件 D3D11 设备时打印 check dev.real-pool: skip (...) 一行，不记检查项
 * （与 mjpgtool.c 的 reference-blob 一项相同）；设备建成而 MjdOpen 失败时记为失败。 */
static void
mjt_dev_case_real_pool(MjtReport *report)
{
    const VDVJ_IMAGE *first = &k_vdvj_decode[0];
    const VDVJ_IMAGE *second = &k_vdvj_decode[1];
    ID3D11Device *device = NULL;
    IMFDXGIDeviceManager *manager = NULL;
    MjtDevEnv env;
    MJT_GEOM geom1, geom2;
    MJP_FRAME f;
    IMFSample *held = NULL, *sample = NULL;
    IMFMediaBuffer *buffer = NULL;
    IMFDXGIBuffer *dxgi = NULL;
    UINT token = 0u, slot = 0u, generation, i;
    char why[200];
    LONG notes;
    HRESULT hr;

    mjt_log_begin(0);
    hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, NULL, 0u,
                           D3D11_SDK_VERSION, &device, NULL, NULL);
    if (SUCCEEDED(hr)) hr = MFCreateDXGIDeviceManager(&token, &manager);
    if (SUCCEEDED(hr)) hr = IMFDXGIDeviceManager_ResetDevice(manager, (IUnknown *)device, token);
    if (FAILED(hr)) {
        printf("check dev.real-pool: skip (no hardware D3D11 device with video support, hr=0x%08lX)\n",
               (unsigned long)hr);
        goto out;
    }
    memset(&env, 0, sizeof(env));
    mjt_dev_mock_reset(&env.Mock);
    env.Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;
    MjdInit(&env.Dev);
    MjdSetTestCalls(&env.Dev, &g_mjt_dev_calls, &env.Mock);
    MjdSetTestFactory(&env.Dev, &g_mjt_dev_factory_calls, &env.Factory);
    hr = MjdOpen(&env.Dev, manager);
    if (FAILED(hr)) {
        MjtCheck(report, "dev.real-pool-open", 0, "MjdOpen on the hardware D3D11 device hr=0x%08lX",
                 (unsigned long)hr);
        MjdFini(&env.Dev);
        goto out;
    }
    (void)MjtOutputGeometry(first->Width, first->Height, &MFVideoFormat_NV12, &geom1);
    (void)MjtOutputGeometry(second->Width, second->Height, &MFVideoFormat_NV12, &geom2);
    g_mjt_dev_pool_notes = 0;

    hr = MjdPoolCreate(&env.Dev, 3u, geom1.W2, geom1.H2, DXGI_FORMAT_NV12, 0u, 0u, &g_mjt_dev_note);
    MjtCheck(report, "dev.real-pool-create", SUCCEEDED(hr), "MjdPoolCreate %lux%lu hr=0x%08lX",
             (unsigned long)geom1.W2, (unsigned long)geom1.H2, (unsigned long)hr);
    generation = env.Dev.Generation;
    hr = MjdPoolCreate(&env.Dev, 3u, geom2.W2, geom2.H2, DXGI_FORMAT_NV12, 0u, 0u, &g_mjt_dev_note);
    MjtCheck(report, "dev.real-pool-rebuild", SUCCEEDED(hr) && env.Dev.Generation == generation + 1u &&
             env.Dev.FreeSlots == 3u, "the second MjdPoolCreate %lux%lu hr=0x%08lX pool %lu -> %lu, %lu free",
             (unsigned long)geom2.W2, (unsigned long)geom2.H2, (unsigned long)hr, (unsigned long)generation,
             (unsigned long)env.Dev.Generation, (unsigned long)env.Dev.FreeSlots);
    hr = MjdPoolCreate(&env.Dev, 3u, geom1.W2, geom1.H2, DXGI_FORMAT_NV12, 0u, 0u, &g_mjt_dev_note);
    MjtCheck(report, "dev.real-pool-back", SUCCEEDED(hr), "the third MjdPoolCreate hr=0x%08lX", (unsigned long)hr);
    if (FAILED(hr)) {
        MjdFini(&env.Dev);
        goto out;
    }
    if (!mjt_dev_parse(first, &f, why, sizeof(why))) {
        MjtCheck(report, "dev.real-pool-parse", 0, "%s", why);
        MjdFini(&env.Dev);
        goto out;
    }

    /* 3 个槽连解 9 帧：每帧交出、核对 DXGI 缓冲、放掉、等回调把缓冲放回槽里。 */
    for (i = 0u; i < 9u; i++) {
        mjt_dev_mock_reset(&env.Mock);
        env.Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;
        sample = NULL;
        hr = MjdPoolAcquire(&env.Dev, &slot);
        if (SUCCEEDED(hr)) hr = MjdDecode(&env.Dev, &slot, &f, first->Data, &sample);
        if (FAILED(hr) || sample == NULL) {
            MjtCheck(report, "dev.real-pool-frame", 0, "frame %lu: hr=0x%08lX sample=%p", (unsigned long)i,
                     (unsigned long)hr, (void *)sample);
            break;
        }
        if (i == 0u) {
            buffer = NULL;
            dxgi = NULL;
            hr = IMFSample_GetBufferByIndex(sample, 0u, &buffer);
            if (SUCCEEDED(hr)) hr = IMFMediaBuffer_QueryInterface(buffer, &IID_IMFDXGIBuffer, (void **)&dxgi);
            MjtCheck(report, "dev.real-pool-dxgi-buffer", SUCCEEDED(hr), "the pool sample has no IMFDXGIBuffer "
                     "(hr=0x%08lX)", (unsigned long)hr);
            if (dxgi != NULL) IMFDXGIBuffer_Release(dxgi);
            if (buffer != NULL) IMFMediaBuffer_Release(buffer);
            MjtCheck(report, "dev.real-pool-moved", env.Dev.Buffers[slot] == NULL,
                     "slot %lu still holds its buffer while the sample is handed out", (unsigned long)slot);
        }
        notes = InterlockedCompareExchange(&g_mjt_dev_pool_notes, 0, 0);
        IMFSample_Release(sample);
        if (!mjt_dev_wait_notes(notes + 1)) {
            MjtCheck(report, "dev.real-pool-callback", 0, "frame %lu: no tracked-sample callback within 2000 ms",
                     (unsigned long)i);
            break;
        }
    }
    MjtCheck(report, "dev.real-pool-recycle", i == 9u && env.Dev.FreeSlots == 3u,
             "%lu of 9 frame(s) through 3 slot(s), %lu free", (unsigned long)i, (unsigned long)env.Dev.FreeSlots);
    MjtCheck(report, "dev.real-pool-returned", env.Dev.Buffers[0] != NULL && env.Dev.Buffers[1] != NULL &&
             env.Dev.Buffers[2] != NULL, "a slot has no buffer after the callbacks");

    /* 下游改过缓冲表的样本：取下全部缓冲、换上自己的缓冲。 */
    if (i == 9u && env.Dev.FreeSlots == 3u) {
        mjt_dev_real_tamper(report, &env, first, &f, MJT_DEV_REMOVE_ALL, NULL, "dev.real-pool-removed-back",
                            "dev.real-pool-removed-next");
        mjt_dev_real_tamper(report, &env, first, &f, MJT_DEV_SWAP_FOREIGN, ": QueryInterface(IMFDXGIBuffer) hr=0x",
                            "dev.real-pool-foreign-back", "dev.real-pool-foreign-next");
        mjt_dev_real_tamper(report, &env, first, &f, MJT_DEV_SWAP_OTHER_LAYER, ": subresource index=0x",
                            "dev.real-pool-layer-back", "dev.real-pool-layer-next");
        mjt_dev_real_tamper(report, &env, first, &f, MJT_DEV_SWAP_OTHER_TEXTURE, ": resource=0x",
                            "dev.real-pool-texture-back", "dev.real-pool-texture-next");
    }

    /* 池重建时还在外面的样本：归还时不进新池。 */
    mjt_dev_mock_reset(&env.Mock);
    env.Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;
    hr = MjdPoolAcquire(&env.Dev, &slot);
    if (SUCCEEDED(hr)) hr = MjdDecode(&env.Dev, &slot, &f, first->Data, &held);
    MjtCheck(report, "dev.real-pool-held", SUCCEEDED(hr) && held != NULL, "hr=0x%08lX", (unsigned long)hr);
    hr = MjdPoolCreate(&env.Dev, 3u, geom2.W2, geom2.H2, DXGI_FORMAT_NV12, 0u, 0u, &g_mjt_dev_note);
    MjtCheck(report, "dev.real-pool-rebuild-held", SUCCEEDED(hr) && env.Dev.FreeSlots == 3u,
             "MjdPoolCreate with a sample out hr=0x%08lX, %lu free", (unsigned long)hr,
             (unsigned long)env.Dev.FreeSlots);
    if (held != NULL) {
        IMFMediaBuffer *newBuffer = env.Dev.Buffers[slot];

        notes = InterlockedCompareExchange(&g_mjt_dev_pool_notes, 0, 0);
        IMFSample_Release(held);
        MjtCheck(report, "dev.real-pool-old-callback", mjt_dev_wait_notes(notes + 1),
                 "no callback for the sample of the earlier pool within 2000 ms");
        MjtCheck(report, "dev.real-pool-old-ignored",
                 env.Dev.FreeSlots == 3u && newBuffer != NULL && env.Dev.Buffers[slot] == newBuffer,
                 "after the old sample came back: %lu free slot(s), slot %lu buffer %p (the new pool's is %p)",
                 (unsigned long)env.Dev.FreeSlots, (unsigned long)slot, (void *)env.Dev.Buffers[slot],
                 (void *)newBuffer);
    }
    MjdFini(&env.Dev);
    mjt_dev_mock_reset(&env.Mock);
    g_mjt_dev_mock = NULL;

out:
    if (manager != NULL) IMFDXGIDeviceManager_Release(manager);
    if (device != NULL) ID3D11Device_Release(device);
}

/* 设备丢失的判定：MjdLostKind 的码表。四个 DXGI 码取自 SDK 的 DXGI_ERROR 列表，GetDeviceRemovedReason
 * 自己也会回它们（SDK 的头文件说明页列出的取值：DEVICE_HUNG、DEVICE_REMOVED、DEVICE_RESET、
 * DRIVER_INTERNAL_ERROR、INVALID_CALL 与 S_OK）；E_FAIL、E_INVALIDARG、E_OUTOFMEMORY 与
 * MF_E_INVALIDMEDIATYPE 是设备还在时的常见失败，不能当成设备丢失。 */
static void
mjt_dev_case_lost_kind(MjtReport *report)
{
    static const struct {
        const char *Name;
        HRESULT     Hr;
        HRESULT     Reason;
        int         Want;
    } cases[] = {
        /* removed：开发板实测——GPU 设备重启之后，探针在客户设备上建暂存纹理时返回此值
         * （0x887A0005）。 */
        { "removed", DXGI_ERROR_DEVICE_REMOVED, S_OK, MJD_LOST_DEVICE },
        { "hung", DXGI_ERROR_DEVICE_HUNG, S_OK, MJD_LOST_DEVICE },
        { "reset", DXGI_ERROR_DEVICE_RESET, S_OK, MJD_LOST_DEVICE },
        { "driver-internal", DXGI_ERROR_DRIVER_INTERNAL_ERROR, S_OK, MJD_LOST_DEVICE },
        { "e-fail-with-removed-reason", E_FAIL, DXGI_ERROR_DEVICE_REMOVED, MJD_LOST_DEVICE },
        { "invalid-call-reason", DXGI_ERROR_INVALID_CALL, DXGI_ERROR_INVALID_CALL, MJD_LOST_DEVICE },
        { "e-invalidarg", E_INVALIDARG, S_OK, MJD_LOST_NONE },
        { "e-outofmemory", E_OUTOFMEMORY, S_OK, MJD_LOST_NONE },
        { "invalid-call-as-hr", DXGI_ERROR_INVALID_CALL, S_OK, MJD_LOST_NONE },
        { "invalid-mediatype", MF_E_INVALIDMEDIATYPE, S_OK, MJD_LOST_NONE },
        { "not-accepting", MF_E_NOTACCEPTING, S_OK, MJD_LOST_NONE },
        { "s-ok", S_OK, S_OK, MJD_LOST_NONE },
    };
    size_t i;

    for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int got = MjdLostKind(cases[i].Hr, cases[i].Reason);

        MjtCheck(report, cases[i].Name, got == cases[i].Want,
                 "MjdLostKind(0x%08lX, 0x%08lX) = %d, the wanted kind is %d", (unsigned long)cases[i].Hr,
                 (unsigned long)cases[i].Reason, got, cases[i].Want);
    }
}

/* 报给客户的状态：MjdLostStatus 的码表。判为丢失时总是四个 DXGI 设备失效码之一（客户据此重建设备），
 * 不是丢失时原样回 hr。 */
static void
mjt_dev_case_lost_status(MjtReport *report)
{
    static const struct {
        const char *Name;
        HRESULT     Hr;
        HRESULT     Reason;
        HRESULT     Want;
    } cases[] = {
        { "lost-status.removed", DXGI_ERROR_DEVICE_REMOVED, S_OK, DXGI_ERROR_DEVICE_REMOVED },
        { "lost-status.hung", DXGI_ERROR_DEVICE_HUNG, S_OK, DXGI_ERROR_DEVICE_HUNG },
        { "lost-status.reset", DXGI_ERROR_DEVICE_RESET, S_OK, DXGI_ERROR_DEVICE_RESET },
        { "lost-status.driver-internal", DXGI_ERROR_DRIVER_INTERNAL_ERROR, S_OK, DXGI_ERROR_DRIVER_INTERNAL_ERROR },
        /* 开发板实测：SubmitDecoderBuffers 回 0x80004005，设备的移除原因 0x887A0005。
         * MEError 的状态是 0x80004005 时，探针判"不是设备丢失"。 */
        { "lost-status.e-fail-board", E_FAIL, DXGI_ERROR_DEVICE_REMOVED, DXGI_ERROR_DEVICE_REMOVED },
        { "lost-status.e-fail-hung", E_FAIL, DXGI_ERROR_DEVICE_HUNG, DXGI_ERROR_DEVICE_HUNG },
        { "lost-status.hr-first", DXGI_ERROR_DEVICE_HUNG, DXGI_ERROR_DEVICE_REMOVED, DXGI_ERROR_DEVICE_HUNG },
        /* 移除原因是失效码以外的失败码（说明页列出 DXGI_ERROR_INVALID_CALL）：设备仍是移除的，报 DEVICE_REMOVED。 */
        { "lost-status.invalid-call-reason", E_FAIL, DXGI_ERROR_INVALID_CALL, DXGI_ERROR_DEVICE_REMOVED },
        { "lost-status.not-lost", E_INVALIDARG, S_OK, E_INVALIDARG },
        { "lost-status.not-lost-e-fail", E_FAIL, S_OK, E_FAIL },
    };
    size_t i;

    for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); i++) {
        HRESULT got = MjdLostStatus(cases[i].Hr, cases[i].Reason);

        MjtCheck(report, cases[i].Name, got == cases[i].Want,
                 "MjdLostStatus(0x%08lX, 0x%08lX) = 0x%08lX, the wanted status is 0x%08lX",
                 (unsigned long)cases[i].Hr, (unsigned long)cases[i].Reason, (unsigned long)got,
                 (unsigned long)cases[i].Want);
    }
}

unsigned long
MjtDevRun(MjtReport *report)
{
    unsigned long failures_before = report->failures;

    mjt_dev_vtbl_init();
    mjt_dev_case_lost_kind(report);
    mjt_dev_case_lost_status(report);
    mjt_dev_case_one_frame(report);
    mjt_dev_case_no_dht(report);
    mjt_dev_case_feedback(report);
    mjt_dev_case_submit_fails(report);
    mjt_dev_case_create_fails(report);
    mjt_dev_case_decoder_rebuild(report);
    mjt_dev_case_close_releases(report);
    mjt_dev_case_device_change(report);
    mjt_dev_case_device_change_slot(report);
    mjt_dev_case_output_type_changed(report);
    mjt_dev_case_pool_full(report);
    mjt_dev_case_old_pool_sample(report);
    mjt_dev_case_sample_gone_range(report);
    mjt_dev_case_test_pool_tamper(report);
    mjt_dev_case_real_pool(report);
    return report->failures - failures_before;
}

#endif /* MJPGTEST_DEV_H */

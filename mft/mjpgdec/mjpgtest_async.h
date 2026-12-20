/*
 * mjpgtest_async.h：异步处理（mjpgdec.c 的 ProcessInput、ProcessOutput、消息与事件）的单测。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 用例经 MjdGetClassObject 取类工厂建对象（不经注册表、不写注册表），在对象内嵌的解码引擎上装
 * mjpgtest_dev.h 的模拟调用面、模拟工厂与测试池（MjdTestGetEngine、MjdSetTestCalls、
 * MjdSetTestFactory、MjdTestObjectPool 四个注入点），事件用真实的 IMFMediaEventQueue，单测线程按
 * 事件驱动、与 mjpgprobe 的事件循环相同。测试池没有纹理，每槽一块内存缓冲代替纹理层；分配器、
 * 槽状态与客户端通知与真实的池同一段，引擎每次交出时新建样本、装跟踪，单测放掉样本后由 mfplat 的
 * 跟踪回调（工作队列线程）把槽归还、再发需要输入，与开发板上的路径相同。回调是异步的：取事件与
 * 等槽归还都限时等待。
 *
 * 期望值来自"异步处理"一节 [VID-ENC-MJMFT] 与本文件的单测表：
 * - 基本：3 帧的需要输入与输出交替，输出的时间等于输入的时间；END_OF_STREAM 之后没有需要输入；
 *   排空后发 DrainComplete。
 * - START_OF_STREAM 之前 ProcessInput 返回 MF_E_NOTACCEPTING；一个需要输入对应一次 ProcessInput。
 * - 没有 HaveOutput 时 ProcessOutput 返回 E_UNEXPECTED。
 * - 丢帧：拒绝图之后的那一个输出带 MFSampleExtension_Discontinuity；日志一行含 drop、sof 与图头里的
 *   SOF 标记（jpeg-reject-arith 是 0xC9），标记从图的 SofMarker 取。
 * - 尺寸变化：ProcessOutput 得到 MF_E_TRANSFORM_STREAM_CHANGE 与格式变化状态，可用输出类型变为下一
 *   张图的对齐尺寸（227x149 的图是 228x150），SetOutputType 之后解挂起的那一帧。
 * - YUY2 切 NV12：YUY2 输出遇到 4:2:0 帧之后可用类型只有 NV12 一项。
 * - 背压：N = 5、客户端不归还样本时第 5 个输出之后不再发需要输入；归还一个后发一个。
 * - 清空：FLUSH 之后 ProcessOutput 返回 E_UNEXPECTED，没有需要输入，直到 START_OF_STREAM。
 * - 标记：MARKER(7) 在待取的 HaveOutput 之后发 Marker，值 7。
 * - 关闭：Shutdown 之后 ProcessInput 返回 MF_E_SHUTDOWN，事件队列的 GetEvent 也返回它；Shutdown 之前
 *   GetShutdownStatus 回 MF_E_INVALIDREQUEST 且不写 *status，连续两次 Shutdown 的汇总行只有一行，
 *   关闭之后回 S_OK 与 MFSHUTDOWN_COMPLETED。
 * - 设备丢失（自建设备）：模拟的提交从第 10 帧起回 DXGI_ERROR_DEVICE_REMOVED，第一次重开失败；第 10
 *   帧丢弃，之后不发需要输入，客户硬送的帧回 MF_E_NOTACCEPTING、不触发重开；1 s 之后定时器再试一次并
 *   成功，随后发需要输入，之后的帧全部解出。日志没有 drop-decode 行，设备丢失与重开各只有一行，重开行
 *   写出等了多久、试了几次，汇总行只丢 1 帧。
 * - 设备丢失（客户的设备管理器）：只发一个 MEError（状态是那个 DXGI 码）、之后没有需要输入；客户
 *   重新协商并重新开始流化之后恢复要输入并交出样本。
 * - 客户换设备（交来另一份设备管理器）：MEError 之后客户在流化中交来另一份管理器（唯一放行的情形，
 *   同一份仍然被拒），设备与池作废；重设输出类型、池建在新设备上之后恢复要输入，不必再发
 *   START_OF_STREAM，样本仍然交出。
 * - 自建设备重开的三条失败路径（读不出能力、池建不回来、设备开不起来）：失败之后引擎是关着的
 *   （Open 为 0、没有池、OwnDevice 仍为 1、池的回收通知仍在），不发需要输入，由定时器每隔 1 s 再试，
 *   成功之后发需要输入、仍然解出。三类失败码都取开发板实测的设备丢失码（0x887A0005），因此都属于
 *   "设备还没有回来"一类，不报 MEError；原因行的步骤名分别是 open、caps、pool。
 * - 选适配器一步失败（没有候选、候选建不出设备）：同样不发需要输入、不报 MEError，原因行写
 *   step=select；关闭时还没有回来，关闭的一行与汇总行写出试了几次，关闭之后定时器不再试。
 * - 适配器缺席之后带着新的 LUID 回来（开发板实测的一轮原样输入）：缺席期间不要输入，回来之后定时器
 *   重开成功，重开行写新的序号与 LUID。等待期间客户 FLUSH 并重新 START_OF_STREAM 不提前要输入，
 *   设备回来之后恰好一个需要输入。
 * - 自建设备回来了而不给出当前输出（重开之后报不出 MJPEG 4:2:0，或不再收 NV12）：恰好一个 MEError
 *   （状态 MF_E_UNSUPPORTED_D3D_TYPE）、之后没有需要输入；客户重新设输入与输出类型、重新开始流化
 *   之后恢复要输入并交出样本。
 * - 重开走真实的重开路径（MjdSetTestRealReopen）：第 10 帧起设备丢失，重开失败之后"没有事件、由
 *   定时器再试"与"一个 MEError"恰有其一，引擎处于一致状态（Open 为 0、OwnDevice 为 1、池参数与回收
 *   通知都在）。本机的硬件适配器都建得出设备、都不报 MJPEG 4:2:0，因此本机走的是第二类。
 * - 设备更换：MjdTestDevice 报新设备不再给出当前输出类型时，ProcessInput 发 MEError（状态
 *   MF_E_UNSUPPORTED_D3D_TYPE），device_changes 计数加 1（与"设备更换"一节）。
 * - 空的 pdwStatus（开发板实测：mjpgprobe 对 jpeg-testorig 传 NULL，MFT 回 0x80004003）：回
 *   E_POINTER 并写 null-pointer 原因行，待取输出不变；排空要等这个输出取走才发 DrainComplete；
 *   传入状态变量再取能取到样本，随后收到 DrainComplete（带 MF_EVENT_MFT_INPUT_STREAM_ID = 0）。
 * - 槽的循环：3 个槽连送 9 帧，每帧取走、放掉，槽都经真实的跟踪回调归还。
 * - 输出样本不带上一帧的内容：1 个槽，第一帧（时间 1234、时长 55）取走后由"下游"写上
 *   Discontinuity = 1 与 CleanPoint = 1 再放掉；第二帧输入不带时间与时长，同一个槽的输出样本
 *   GetSampleTime 回 MF_E_NO_SAMPLE_TIMESTAMP、GetSampleDuration 回 MF_E_NO_SAMPLE_DURATION，
 *   没有任何属性，缓冲仍是该槽的那一块。
 *
 * 真实输入是 mesa/tests/vdecprobe/vdecprobe_jpeg_vectors.h 的内置图（与 mjpgtest_parse.h、
 * mjpgtest_dev.h 同一份）。本文件只被 mjpgtool.c 包含一次，实现函数带 static。不写盘、不写注册表。
 */
#ifndef MJPGTEST_ASYNC_H
#define MJPGTEST_ASYNC_H

#include "mjpgdev.h"
#include "mjpgtest_log.h"
#include "mjpgtest_dev.h"
#include "mjpgreg.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <windows.h>
#include <mfapi.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <mferror.h>

/* mjpgdec.c 的类工厂入口与两个单测注入（见 mjpgdec.c 末尾）。 */
extern HRESULT MjdGetClassObject(REFCLSID rclsid, REFIID riid, void **ppv);
extern HRESULT MjdTestGetEngine(IMFTransform *transform, MJD **engine);
extern HRESULT MjdTestObjectPool(IMFTransform *transform, UINT32 slots, DXGI_FORMAT fmt);

/* 等异步回调（事件入队、槽归还）的期限。回调在 Media Foundation 的工作队列线程上，通常在毫秒内。 */
#define MJT_ASYNC_WAIT_MS 2000u

/* 每个用例的环境：对象、事件接口、对象内嵌的引擎、模拟调用面与测试池的样本数。 */
typedef struct MjtAsyncEnv {
    IMFTransform          *Mft;
    IMFMediaEventGenerator *Events;
    MJD                   *Engine;
    MjtDevMock             Mock;
    MjtDevFactory          Factory;
    MjtDevDevice           Device;   /* 只在设备更换的用例里装上 */
    UINT32                 Slots;
} MjtAsyncEnv;

/* ------------------------------------------------------------------------------------------------
 * 环境的建立与释放
 * ---------------------------------------------------------------------------------------------- */

/* 建对象、解锁、设输入类型与输出类型（yuy2 非 0 时取第 1 项 YUY2，否则第 0 项 NV12），然后装上
 * 模拟调用面、模拟工厂与测试池（每槽一块内存缓冲）。失败时释放已建的对象。 */
static int mjt_async_setup(MjtAsyncEnv *env, const VDVJ_IMAGE *image, UINT32 slots, int yuy2)
{
    IMFAttributes *attrs = NULL;
    IMFMediaType *input = NULL, *output = NULL;
    IClassFactory *classFactory = NULL;
    int stage = 0;
    HRESULT hr;

    memset(env, 0, sizeof(*env));
    env->Slots = slots;
    stage = 1;
    hr = MjdGetClassObject(&MjrClsid, &IID_IClassFactory, (void **)&classFactory);
    if (SUCCEEDED(hr) && classFactory != NULL) {
        hr = IClassFactory_CreateInstance(classFactory, NULL, &IID_IMFTransform, (void **)&env->Mft);
        IClassFactory_Release(classFactory);
    }
    if (FAILED(hr) || env->Mft == NULL) {
        goto fail;
    }
    stage = 2;
    hr = IMFTransform_QueryInterface(env->Mft, &IID_IMFMediaEventGenerator, (void **)&env->Events);
    if (FAILED(hr)) {
        goto fail;
    }
    stage = 3;
    hr = IMFTransform_GetAttributes(env->Mft, &attrs);
    if (SUCCEEDED(hr)) {
        hr = IMFAttributes_SetUINT32(attrs, &MF_TRANSFORM_ASYNC_UNLOCK, 1u);
    }
    if (attrs != NULL) {
        IMFAttributes_Release(attrs);
        attrs = NULL;
    }
    if (FAILED(hr)) {
        goto fail;
    }
    stage = 4;
    hr = MFCreateMediaType(&input);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(input, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(input, &MF_MT_SUBTYPE, &MFVideoFormat_MJPG);
    if (SUCCEEDED(hr)) {
        hr = IMFAttributes_SetUINT64((IMFAttributes *)input, &MF_MT_FRAME_SIZE,
                                     ((UINT64)image->Width << 32) | (UINT64)image->Height);
    }
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(input, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    if (SUCCEEDED(hr)) hr = IMFTransform_SetInputType(env->Mft, 0u, input, 0u);
    if (input != NULL) {
        IMFMediaType_Release(input);
        input = NULL;
    }
    if (FAILED(hr)) {
        goto fail;
    }
    stage = 5;
    hr = IMFTransform_GetOutputAvailableType(env->Mft, 0u, yuy2 != 0 ? 1u : 0u, &output);
    if (SUCCEEDED(hr)) hr = IMFTransform_SetOutputType(env->Mft, 0u, output, 0u);
    if (output != NULL) {
        IMFMediaType_Release(output);
        output = NULL;
    }
    if (FAILED(hr)) {
        goto fail;
    }

    stage = 6;
    hr = MjdTestGetEngine(env->Mft, &env->Engine);
    if (FAILED(hr)) {
        goto fail;
    }
    mjt_dev_vtbl_init();
    mjt_dev_mock_reset(&env->Mock);
    env->Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;
    MjdSetTestCalls(env->Engine, &g_mjt_dev_calls, &env->Mock);
    MjdSetTestFactory(env->Engine, &g_mjt_dev_factory_calls, &env->Factory);
    stage = 7;
    hr = MjdTestObjectPool(env->Mft, slots, yuy2 != 0 ? DXGI_FORMAT_YUY2 : DXGI_FORMAT_NV12);
    if (FAILED(hr)) {
        goto fail;
    }
    return 1;

fail:
    printf("info async-setup: failed at stage %d (hr=0x%08lX)\n", stage, (unsigned long)hr);
    if (input != NULL) IMFMediaType_Release(input);
    if (output != NULL) IMFMediaType_Release(output);
    if (attrs != NULL) IMFAttributes_Release(attrs);
    if (env->Events != NULL) {
        IMFMediaEventGenerator_Release(env->Events);
        env->Events = NULL;
    }
    if (env->Mft != NULL) {
        IMFTransform_Release(env->Mft);
        env->Mft = NULL;
    }
    return 0;
}

/* 先 Shutdown（放掉待取的样本、关池：池持有对象的客户端通知，不关池对象不会释放），再放掉对象与
 * 事件接口，最后放掉模拟调用的记录缓冲。已交出的样本由用例自己放掉，归还的回调里对象仍活着。 */
static void mjt_async_teardown(MjtAsyncEnv *env)
{
    IMFShutdown *shutdownIf = NULL;

    if (env->Mft != NULL &&
        SUCCEEDED(IMFTransform_QueryInterface(env->Mft, &IID_IMFShutdown, (void **)&shutdownIf))) {
        (void)IMFShutdown_Shutdown(shutdownIf);
        IMFShutdown_Release(shutdownIf);
    }
    if (env->Events != NULL) {
        IMFMediaEventGenerator_Release(env->Events);
        env->Events = NULL;
    }
    if (env->Mft != NULL) {
        IMFTransform_Release(env->Mft);
        env->Mft = NULL;
    }
    mjt_dev_mock_reset(&env->Mock);
    g_mjt_dev_mock = NULL;
}

/* BEGIN_STREAMING 之后 START_OF_STREAM：这两条消息之后对象应发一个需要输入。 */
static HRESULT mjt_async_start(MjtAsyncEnv *env)
{
    HRESULT hr = IMFTransform_ProcessMessage(env->Mft, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0u);

    if (SUCCEEDED(hr)) {
        hr = IMFTransform_ProcessMessage(env->Mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
    }
    return hr;
}

/* ------------------------------------------------------------------------------------------------
 * 样本、事件与输出
 * ---------------------------------------------------------------------------------------------- */

/* 建一个输入样本：一块内存缓冲装整张内置图；timed 非 0 时设时间与时长，为 0 时两项都不设。
 * 失败返回 NULL。 */
static IMFSample *mjt_async_input_sample_ex(const VDVJ_IMAGE *image, int timed, LONGLONG time, LONGLONG duration)
{
    IMFSample *sample = NULL;
    IMFMediaBuffer *buffer = NULL;
    BYTE *data = NULL;

    if (FAILED(MFCreateSample(&sample)) || sample == NULL) {
        return NULL;
    }
    if (FAILED(MFCreateMemoryBuffer(image->Bytes, &buffer)) || buffer == NULL) {
        IMFSample_Release(sample);
        return NULL;
    }
    if (FAILED(IMFMediaBuffer_Lock(buffer, &data, NULL, NULL)) || data == NULL) {
        IMFMediaBuffer_Release(buffer);
        IMFSample_Release(sample);
        return NULL;
    }
    memcpy(data, image->Data, image->Bytes);
    (void)IMFMediaBuffer_Unlock(buffer);
    (void)IMFMediaBuffer_SetCurrentLength(buffer, image->Bytes);
    if (FAILED(IMFSample_AddBuffer(sample, buffer))) {
        IMFMediaBuffer_Release(buffer);
        IMFSample_Release(sample);
        return NULL;
    }
    IMFMediaBuffer_Release(buffer);
    if (timed) {
        (void)IMFSample_SetSampleTime(sample, time);
        (void)IMFSample_SetSampleDuration(sample, duration);
    }
    return sample;
}

static IMFSample *mjt_async_input_sample(const VDVJ_IMAGE *image, LONGLONG time, LONGLONG duration)
{
    return mjt_async_input_sample_ex(image, 1, time, duration);
}

/* 重置模拟调用的记录。引擎的模拟上下文只留 MJT_DEV_CALLS（8）次取缓冲的记录，每帧取四类缓冲，
 * 不重置时第三帧起就取不出来（mjpgtest_dev.h 的用例每解一帧也各自重置）。 */
static void mjt_async_reset_mock(MjtAsyncEnv *env)
{
    mjt_dev_mock_reset(&env->Mock);
    env->Mock.Iface.lpVtbl = &g_mjt_dev_vtbl;
}

/* 送一帧。submitHr 是这一帧 SubmitDecoderBuffers 的结果：装模拟接口之后才设（重置模拟调用的记录会
 * 把三个结果项都清成 S_OK），设备丢失的用例据此让解码按给定的 HRESULT 失败。 */
static HRESULT mjt_async_send_ex(MjtAsyncEnv *env, const VDVJ_IMAGE *image, LONGLONG time, LONGLONG duration,
                                 HRESULT submitHr)
{
    IMFSample *sample = mjt_async_input_sample(image, time, duration);
    HRESULT hr;

    if (sample == NULL) {
        return E_OUTOFMEMORY;
    }
    mjt_async_reset_mock(env);
    env->Mock.SubmitHr = submitHr;
    hr = IMFTransform_ProcessInput(env->Mft, 0u, sample, 0u);
    IMFSample_Release(sample);
    return hr;
}

static HRESULT mjt_async_send(MjtAsyncEnv *env, const VDVJ_IMAGE *image, LONGLONG time, LONGLONG duration)
{
    return mjt_async_send_ex(env, image, time, duration, S_OK);
}

/* 取一个事件。waitMs 为 0 时不等待（查"没有事件"用）；否则限时等待：多数事件在同一次调用里已经
 * 入队，样本归还之后的需要输入由工作队列线程上的回调发出。streamId 非空时读事件的
 * MF_EVENT_MFT_INPUT_STREAM_ID，没有这一项时写 0xFFFFFFFF。 */
static HRESULT mjt_async_next_event_ex(MjtAsyncEnv *env, MediaEventType *type, HRESULT *status, ULONGLONG *value,
                                       UINT32 *streamId, unsigned waitMs)
{
    IMFMediaEvent *event = NULL;
    ULONGLONG t0 = GetTickCount64();
    HRESULT hr;

    *type = MEUnknown;
    *status = S_OK;
    if (value != NULL) {
        *value = 0u;
    }
    if (streamId != NULL) {
        *streamId = 0xFFFFFFFFu;
    }
    for (;;) {
        hr = IMFMediaEventGenerator_GetEvent(env->Events, MF_EVENT_FLAG_NO_WAIT, &event);
        if (hr != MF_E_NO_EVENTS_AVAILABLE || GetTickCount64() - t0 >= waitMs) {
            break;
        }
        Sleep(1);
    }
    if (SUCCEEDED(hr) && event != NULL) {
        PROPVARIANT var;

        (void)IMFMediaEvent_GetType(event, type);
        (void)IMFMediaEvent_GetStatus(event, status);
        if (value != NULL) {
            PropVariantInit(&var);
            if (SUCCEEDED(IMFMediaEvent_GetValue(event, &var))) {
                if (var.vt == VT_UI8) {
                    *value = var.uhVal.QuadPart;
                } else if (var.vt == VT_UI4) {
                    *value = var.ulVal;
                }
            }
            PropVariantClear(&var);
        }
        if (streamId != NULL &&
            IMFMediaEvent_GetUINT32(event, &MF_EVENT_MFT_INPUT_STREAM_ID, streamId) != S_OK) {
            *streamId = 0xFFFFFFFFu;
        }
        IMFMediaEvent_Release(event);
    }
    return hr;
}

static HRESULT mjt_async_next_event(MjtAsyncEnv *env, MediaEventType *type, HRESULT *status, ULONGLONG *value)
{
    return mjt_async_next_event_ex(env, type, status, value, NULL, MJT_ASYNC_WAIT_MS);
}

/* 取下一个事件并核对类型；不成立时写原因。value 可以为 NULL。 */
static int mjt_async_take(MjtAsyncEnv *env, MediaEventType want, HRESULT *status, ULONGLONG *value, char *why,
                          size_t cap)
{
    MediaEventType got = MEUnknown;
    HRESULT st = S_OK;
    HRESULT hr = mjt_async_next_event(env, &got, &st, value);

    if (status != NULL) {
        *status = st;
    }
    if (FAILED(hr)) {
        snprintf(why, cap, "no event is queued (hr=0x%08lX), the wanted type is %lu", (unsigned long)hr,
                 (unsigned long)want);
        return 0;
    }
    if (got != want) {
        snprintf(why, cap, "the next event is type %lu (status 0x%08lX), the wanted type is %lu",
                 (unsigned long)got, (unsigned long)st, (unsigned long)want);
        return 0;
    }
    return 1;
}

/* 没有待取的事件时应成立；有事件时写原因。 */
static int mjt_async_no_event(MjtAsyncEnv *env, char *why, size_t cap)
{
    MediaEventType got = MEUnknown;
    HRESULT st = S_OK;
    HRESULT hr = mjt_async_next_event_ex(env, &got, &st, NULL, NULL, 0u);

    if (FAILED(hr)) {
        return 1;
    }
    snprintf(why, cap, "an event of type %lu (status 0x%08lX) is still queued", (unsigned long)got,
             (unsigned long)st);
    return 0;
}

/* 调 ProcessOutput：成功时 *sample 是交给客户的样本（调用方释放）；bufferStatus 与 status 是
 * 每个缓冲与整体的状态字，失败时也填。 */
static HRESULT mjt_async_process_output(MjtAsyncEnv *env, IMFSample **sample, DWORD *bufferStatus, DWORD *status)
{
    MFT_OUTPUT_DATA_BUFFER out;
    DWORD st = 0u;
    HRESULT hr;

    memset(&out, 0, sizeof(out));
    if (sample != NULL) *sample = NULL;
    if (bufferStatus != NULL) *bufferStatus = 0u;
    if (status != NULL) *status = 0u;
    hr = IMFTransform_ProcessOutput(env->Mft, 0u, 1u, &out, &st);
    if (sample != NULL) *sample = out.pSample;
    if (bufferStatus != NULL) *bufferStatus = out.dwStatus;
    if (status != NULL) *status = st;
    return hr;
}

/* 送一帧并取回一个输出：先等 HaveOutput，再 ProcessOutput。成功时 *sample 由调用方释放。 */
static HRESULT mjt_async_frame(MjtAsyncEnv *env, const VDVJ_IMAGE *image, LONGLONG time, LONGLONG duration,
                               IMFSample **sample, char *why, size_t cap)
{
    HRESULT hr = mjt_async_send(env, image, time, duration);

    if (FAILED(hr)) {
        snprintf(why, cap, "ProcessInput hr=0x%08lX", (unsigned long)hr);
        return hr;
    }
    if (!mjt_async_take(env, METransformHaveOutput, NULL, NULL, why, cap)) {
        return E_FAIL;
    }
    return mjt_async_process_output(env, sample, NULL, NULL);
}

/* 等引擎的空槽数到 want 个（槽由跟踪样本的回调在工作队列线程上归还）。回 1 = 等到。只读一个
 * 32 位计数，不取引擎锁。 */
static int mjt_async_wait_free(MjtAsyncEnv *env, UINT32 want)
{
    ULONGLONG t0 = GetTickCount64();

    while (*(volatile UINT32 *)&env->Engine->FreeSlots < want) {
        if (GetTickCount64() - t0 >= MJT_ASYNC_WAIT_MS) {
            return 0;
        }
        Sleep(1);
    }
    return 1;
}

/* 放掉一个交给客户的样本（下游放掉最后一份引用），等跟踪回调把它的槽归还。回 1 = 归还了。 */
static int mjt_async_release_sample(MjtAsyncEnv *env, IMFSample *sample)
{
    UINT32 before;

    if (sample == NULL) {
        return 1;
    }
    before = *(volatile UINT32 *)&env->Engine->FreeSlots;
    IMFSample_Release(sample);
    return mjt_async_wait_free(env, before + 1u);
}

/* ------------------------------------------------------------------------------------------------
 * 用例
 * ---------------------------------------------------------------------------------------------- */

/* 基本：3 帧的需要输入与输出交替、输出的时间等于输入的时间、END_OF_STREAM 之后没有需要输入、
 * 排空后发 DrainComplete。 */
static void mjt_async_case_basic(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];   /* jpeg-testorig 227x149 4:2:0 */
    char why[200];
    IMFSample *sample = NULL;
    LONGLONG time = 0;
    UINT32 i;
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-basic", 0, "the object could not be set up");
        return;
    }
    hr = mjt_async_start(&env);
    MjtCheck(report, "async.basic-start", SUCCEEDED(hr), "BEGIN_STREAMING/START_OF_STREAM hr=0x%08lX",
             (unsigned long)hr);
    MjtCheck(report, "async.basic-need-input",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);

    for (i = 0u; i < 3u; i++) {
        LONGLONG want = (LONGLONG)(1000u * (i + 1u));

        if (i != 0u) {
            MjtCheck(report, "async.basic-next-need-input",
                     mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
        }
        sample = NULL;
        hr = mjt_async_frame(&env, image, want, 1000, &sample, why, sizeof(why));
        MjtCheck(report, "async.basic-frame", SUCCEEDED(hr) && sample != NULL,
                 "frame %lu: hr=0x%08lX (%s)", (unsigned long)i, (unsigned long)hr, why);
        if (FAILED(hr) || sample == NULL) {
            break;
        }
        time = 0;
        (void)IMFSample_GetSampleTime(sample, &time);
        MjtCheck(report, "async.basic-time", time == want, "frame %lu time=%lld (want %lld)", (unsigned long)i,
                 (long long)time, (long long)want);
        mjt_async_release_sample(&env, sample);
    }
    if (i == 3u) {
        MjtCheck(report, "async.basic-last-need-input",
                 mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
        hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0u);
        if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_COMMAND_DRAIN, 0u);
        MjtCheck(report, "async.basic-end-of-stream", SUCCEEDED(hr), "END_OF_STREAM/DRAIN hr=0x%08lX",
                 (unsigned long)hr);
        MjtCheck(report, "async.basic-drain-complete",
                 mjt_async_take(&env, METransformDrainComplete, NULL, NULL, why, sizeof(why)), "%s", why);
        MjtCheck(report, "async.basic-no-event-after-drain", mjt_async_no_event(&env, why, sizeof(why)), "%s", why);
    }
    mjt_async_teardown(&env);
}

/* START_OF_STREAM 之前 ProcessInput 返回 MF_E_NOTACCEPTING。 */
static void mjt_async_case_before_start(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-before-start", 0, "the object could not be set up");
        return;
    }
    hr = mjt_async_send(&env, image, 1000, 1000);
    MjtCheck(report, "async.before-start", hr == MF_E_NOTACCEPTING, "ProcessInput hr=0x%08lX (want 0x%08lX)",
             (unsigned long)hr, (unsigned long)MF_E_NOTACCEPTING);
    mjt_async_teardown(&env);
}

/* 一个需要输入对应一次 ProcessInput：第二次返回 MF_E_NOTACCEPTING。 */
static void mjt_async_case_extra_input(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    char why[200];
    IMFSample *sample = NULL;
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-extra-input", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.extra-input-start",
             SUCCEEDED(mjt_async_start(&env)), "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.extra-input-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = mjt_async_send(&env, image, 1000, 1000);
    MjtCheck(report, "async.extra-input-first", SUCCEEDED(hr), "the first ProcessInput hr=0x%08lX",
             (unsigned long)hr);
    hr = mjt_async_send(&env, image, 2000, 1000);
    MjtCheck(report, "async.extra-input-second", hr == MF_E_NOTACCEPTING,
             "the second ProcessInput hr=0x%08lX (want 0x%08lX)", (unsigned long)hr,
             (unsigned long)MF_E_NOTACCEPTING);
    if (SUCCEEDED(mjt_async_process_output(&env, &sample, NULL, NULL))) {
        mjt_async_release_sample(&env, sample);
    }
    mjt_async_teardown(&env);
}

/* 没有 HaveOutput 时 ProcessOutput 返回 E_UNEXPECTED。 */
static void mjt_async_case_extra_output(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    char why[200];
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-extra-output", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.extra-output-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.extra-output-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = mjt_async_process_output(&env, NULL, NULL, NULL);
    MjtCheck(report, "async.extra-output", hr == E_UNEXPECTED, "ProcessOutput hr=0x%08lX (want 0x%08lX)",
             (unsigned long)hr, (unsigned long)E_UNEXPECTED);
    mjt_async_teardown(&env);
}

/* 丢帧：jpeg-testorig、jpeg-reject-arith、jpeg-testorig → 2 个输出，第二个带不连续标记；日志一行
 * 含 drop、sof 与图头里的 SOF 标记（jpeg-reject-arith 是 SOF9，即 0xC9，取自图的 SofMarker）；
 * 汇总行的 dropped 是 1。 */
static void mjt_async_case_drop(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    const VDVJ_IMAGE *reject = &k_vdvj_reject[0];   /* jpeg-reject-arith：SOF9 */
    char why[200], marker[8];
    IMFSample *sample = NULL;
    UINT32 discontinuity = 0xFFFFFFFFu;
    IMFShutdown *shutdownIf = NULL;
    HRESULT hr;
    int ok;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-drop", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.drop-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.drop-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);

    hr = mjt_async_frame(&env, image, 1000, 1000, &sample, why, sizeof(why));
    MjtCheck(report, "async.drop-first-output", SUCCEEDED(hr) && sample != NULL, "hr=0x%08lX (%s)",
             (unsigned long)hr, why);
    if (sample != NULL) {
        /* 连续的输出不写 Discontinuity（新建的样本没有这一项，缺失即连续）。 */
        discontinuity = 0xFFFFFFFFu;
        hr = IMFAttributes_GetUINT32((IMFAttributes *)sample, &MFSampleExtension_Discontinuity, &discontinuity);
        MjtCheck(report, "async.drop-first-continuous", hr == MF_E_ATTRIBUTENOTFOUND,
                 "Discontinuity hr=0x%08lX value=%lu (want 0x%08lX, not set)", (unsigned long)hr,
                 (unsigned long)discontinuity, (unsigned long)MF_E_ATTRIBUTENOTFOUND);
        mjt_async_release_sample(&env, sample);
    }
    MjtCheck(report, "async.drop-next-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);

    hr = mjt_async_send(&env, reject, 2000, 1000);
    MjtCheck(report, "async.drop-reject-returns-s-ok", hr == S_OK,
             "ProcessInput of the rejected image hr=0x%08lX (want S_OK, the frame is dropped)", (unsigned long)hr);
    MjtCheck(report, "async.drop-need-after-reject",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    snprintf(marker, sizeof(marker), "0x%02lX", (unsigned long)reject->SofMarker);
    MjtCheck(report, "async.drop-log", mjt_dev_log_has("drop", "sof") && mjt_dev_log_has("drop", marker),
             "no log line holds drop with sof and %s", marker);

    hr = mjt_async_frame(&env, image, 3000, 1000, &sample, why, sizeof(why));
    MjtCheck(report, "async.drop-second-output", SUCCEEDED(hr) && sample != NULL, "hr=0x%08lX (%s)",
             (unsigned long)hr, why);
    if (sample != NULL) {
        discontinuity = 0xFFFFFFFFu;
        (void)IMFAttributes_GetUINT32((IMFAttributes *)sample, &MFSampleExtension_Discontinuity, &discontinuity);
        MjtCheck(report, "async.drop-second-discontinuity", discontinuity == 1u, "discontinuity=%lu (want 1)",
                 (unsigned long)discontinuity);
        mjt_async_release_sample(&env, sample);
    }
    (void)IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0u);
    (void)IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_COMMAND_DRAIN, 0u);
    if (SUCCEEDED(IMFTransform_QueryInterface(env.Mft, &IID_IMFShutdown, (void **)&shutdownIf))) {
        (void)IMFShutdown_Shutdown(shutdownIf);
        IMFShutdown_Release(shutdownIf);
    }
    ok = 0;
    {
        unsigned long n;

        for (n = 0u; n < g_mjt_log_capture.count; n++) {
            if (strstr(g_mjt_log_capture.lines[n], "dropped=1") != NULL) {
                ok = 1;
            }
        }
    }
    MjtCheck(report, "async.drop-summary", ok, "no summary line holds dropped=1");
    mjt_async_teardown(&env);
}

/* 尺寸变化：送 1280x720 的一帧之后送 227x149 的一帧，ProcessOutput 得到 STREAM_CHANGE、状态字带
 * 格式变化，可用输出类型的尺寸变为 228x150，SetOutputType 之后取到挂起的那一帧。 */
static void mjt_async_case_size_change(MjtReport *report, int waitForSlot)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *big = &k_vdvj_decode[1];        /* jpeg-ticket267 1280x720 4:2:2 */
    const VDVJ_IMAGE *smallImage = &k_vdvj_decode[0]; /* jpeg-testorig 227x149 4:2:0 */
    char why[200];
    IMFMediaType *type = NULL;
    IMFSample *sample = NULL;
    IMFSample *held = NULL;
    UINT32 reserved = 0;
    UINT64 frameSize = 0;
    DWORD bufferStatus = 0, status = 0;
    LONGLONG time = 0;
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, big, 2u, 0)) {
        MjtCheck(report, "async.setup-size-change", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.size-change-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.size-change-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = mjt_async_frame(&env, big, 1000, 1000, &sample, why, sizeof(why));
    MjtCheck(report, "async.size-change-first", SUCCEEDED(hr) && sample != NULL, "hr=0x%08lX (%s)",
             (unsigned long)hr, why);
    if (waitForSlot) {
        held = sample;
        sample = NULL;
    } else if (sample != NULL) {
        mjt_async_release_sample(&env, sample);
    }
    MjtCheck(report, "async.size-change-next-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);

    hr = mjt_async_send(&env, smallImage, 2000, 1000);
    MjtCheck(report, "async.size-change-input", SUCCEEDED(hr), "ProcessInput hr=0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.size-change-have-output",
             mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why)), "%s", why);
    if (waitForSlot) {
        hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_COMMAND_DRAIN, 0);
        MjtCheck(report, "async.suspended-drain", hr == S_OK, "drain hr=0x%08lX", (unsigned long)hr);
    }
    hr = mjt_async_process_output(&env, &sample, &bufferStatus, &status);
    MjtCheck(report, "async.size-change-stream-change",
             hr == MF_E_TRANSFORM_STREAM_CHANGE &&
             (bufferStatus & (DWORD)MFT_OUTPUT_DATA_BUFFER_FORMAT_CHANGE) != 0u &&
             (status & (DWORD)MFT_OUTPUT_DATA_BUFFER_FORMAT_CHANGE) != 0u,
             "ProcessOutput hr=0x%08lX (want 0x%08lX), buffer status=0x%lX, status=0x%lX", (unsigned long)hr,
             (unsigned long)MF_E_TRANSFORM_STREAM_CHANGE, (unsigned long)bufferStatus, (unsigned long)status);
    if (sample != NULL) {
        IMFSample_Release(sample);
        sample = NULL;
    }
    if (waitForSlot) {
        hr = MjdPoolAcquire(env.Engine, &reserved);
        MjtCheck(report, "async.suspended-reserve", hr == S_OK, "reserve hr=0x%08lX", (unsigned long)hr);
    }
    hr = IMFTransform_GetOutputAvailableType(env.Mft, 0u, 0u, &type);
    if (SUCCEEDED(hr) && type != NULL) {
        (void)IMFAttributes_GetUINT64((IMFAttributes *)type, &MF_MT_FRAME_SIZE, &frameSize);
        hr = IMFTransform_SetOutputType(env.Mft, 0u, type, 0u);
    } else {
        hr = E_FAIL;
    }
    {
        MJT_GEOM geom;

        /* 可用输出类型的尺寸是该图的 NV12 对齐尺寸，随图的宽高变。 */
        memset(&geom, 0, sizeof(geom));
        (void)MjtOutputGeometry(smallImage->Width, smallImage->Height, &MFVideoFormat_NV12, &geom);
        MjtCheck(report, "async.size-change-new-size",
                 frameSize == (((UINT64)geom.W2 << 32) | (UINT64)geom.H2),
                 "the first available output type is %llux%llu (want %lux%lu)",
                 (unsigned long long)(frameSize >> 32), (unsigned long long)(frameSize & 0xFFFFFFFFu),
                 (unsigned long)geom.W2, (unsigned long)geom.H2);
    }
    if (type != NULL) {
        IMFMediaType_Release(type);
        type = NULL;
    }
    MjtCheck(report, "async.size-change-set-output", SUCCEEDED(hr), "SetOutputType hr=0x%08lX", (unsigned long)hr);
    if (waitForSlot) {
        MjtCheck(report, "async.suspended-wait", mjt_async_no_event(&env, why, sizeof(why)), "%s", why);
        if (held != NULL) IMFSample_Release(held);
    }
    MjtCheck(report, "async.size-change-suspended-output",
             mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why)), "%s", why);
    sample = NULL;
    hr = mjt_async_process_output(&env, &sample, NULL, NULL);
    time = 0;
    if (sample != NULL) {
        (void)IMFSample_GetSampleTime(sample, &time);
    }
    MjtCheck(report, "async.size-change-suspended-decoded", SUCCEEDED(hr) && sample != NULL && time == 2000,
             "hr=0x%08lX, time=%lld (want 2000)", (unsigned long)hr, (long long)time);
    mjt_async_release_sample(&env, sample);
    if (waitForSlot) {
        MjtCheck(report, "async.suspended-drained",
                 mjt_async_take(&env, METransformDrainComplete, NULL, NULL, why, sizeof(why)), "%s", why);
        MjtCheck(report, "async.suspended-drained-quiet", mjt_async_no_event(&env, why, sizeof(why)), "%s", why);
    }
    mjt_async_teardown(&env);
}

/* 格式变化通知未取时结束流并排空，重设输入取消该通知，新流的第一帧应正常交付。 */
static void mjt_async_case_eos_format(MjtReport *report)
{
    MjtAsyncEnv env;
    IMFMediaType *input = NULL, *output = NULL;
    IMFSample *sample = NULL;
    char why[200] = "";
    HRESULT hr;

    if (!mjt_async_setup(&env, &k_vdvj_decode[1], 6u, 0)) {
        MjtCheck(report, "async.eos-format-setup", 0, "setup failed");
        return;
    }
    hr = mjt_async_start(&env);
    MjtCheck(report, "async.eos-format-need", hr == S_OK &&
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = mjt_async_send(&env, &k_vdvj_decode[0], 1000, 1000);
    MjtCheck(report, "async.eos-format-have", hr == S_OK &&
             mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
    if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_COMMAND_DRAIN, 0);
    if (SUCCEEDED(hr)) hr = IMFTransform_GetInputCurrentType(env.Mft, 0, &input);
    if (SUCCEEDED(hr)) hr = IMFTransform_SetInputType(env.Mft, 0, input, 0);
    MjtCheck(report, "async.eos-format-drain", hr == S_OK &&
             mjt_async_take(&env, METransformDrainComplete, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = mjt_async_process_output(&env, &sample, NULL, NULL);
    MjtCheck(report, "async.eos-format-cancel", hr == E_UNEXPECTED && sample == NULL,
             "ProcessOutput hr=0x%08lX sample=%p", (unsigned long)hr, (void *)sample);
    if (sample != NULL) IMFSample_Release(sample);
    hr = IMFTransform_GetOutputAvailableType(env.Mft, 0, 0, &output);
    if (SUCCEEDED(hr)) hr = IMFTransform_SetOutputType(env.Mft, 0, output, 0);
    if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    MjtCheck(report, "async.eos-format-restart", hr == S_OK &&
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    sample = NULL;
    hr = mjt_async_frame(&env, &k_vdvj_decode[0], 2000, 1000, &sample, why, sizeof(why));
    MjtCheck(report, "async.eos-format-frame", hr == S_OK && sample != NULL, "hr=0x%08lX %s", (unsigned long)hr, why);
    mjt_async_release_sample(&env, sample);
    if (input != NULL) IMFMediaType_Release(input);
    if (output != NULL) IMFMediaType_Release(output);
    mjt_async_teardown(&env);
}

/* YUY2 切 NV12：输出设 YUY2，第一帧 4:2:2 正常；第二帧 4:2:0 且尺寸变化，格式变化之后可用类型
 * 只有 NV12 一项。 */
static void mjt_async_case_yuy2(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *big = &k_vdvj_decode[1];        /* 1280x720 4:2:2 */
    const VDVJ_IMAGE *smallImage = &k_vdvj_decode[0]; /* 227x149 4:2:0 */
    char why[200];
    IMFMediaType *current = NULL, *type = NULL;
    IMFSample *sample = NULL;
    GUID subtype = GUID_NULL;
    DWORD bufferStatus = 0;
    HRESULT hr;
    int ok;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, big, 6u, 1)) {
        MjtCheck(report, "async.setup-yuy2", 0, "the object could not be set up with a YUY2 output");
        return;
    }
    hr = IMFTransform_GetOutputCurrentType(env.Mft, 0u, &current);
    if (SUCCEEDED(hr) && current != NULL) {
        (void)IMFMediaType_GetGUID(current, &MF_MT_SUBTYPE, &subtype);
        IMFMediaType_Release(current);
        current = NULL;
    }
    MjtCheck(report, "async.yuy2-first-output-type", SUCCEEDED(hr) && IsEqualGUID(&subtype, &MFVideoFormat_YUY2),
             "the current output subtype is not YUY2 (hr=0x%08lX)", (unsigned long)hr);
    MjtCheck(report, "async.yuy2-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.yuy2-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = mjt_async_frame(&env, big, 1000, 1000, &sample, why, sizeof(why));
    MjtCheck(report, "async.yuy2-first-frame", SUCCEEDED(hr) && sample != NULL, "hr=0x%08lX (%s)",
             (unsigned long)hr, why);
    if (sample != NULL) {
        mjt_async_release_sample(&env, sample);
    }
    MjtCheck(report, "async.yuy2-next-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);

    hr = mjt_async_send(&env, smallImage, 2000, 1000);
    MjtCheck(report, "async.yuy2-second-input", SUCCEEDED(hr), "ProcessInput hr=0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.yuy2-have-output",
             mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = mjt_async_process_output(&env, &sample, &bufferStatus, NULL);
    MjtCheck(report, "async.yuy2-stream-change",
             hr == MF_E_TRANSFORM_STREAM_CHANGE &&
             (bufferStatus & (DWORD)MFT_OUTPUT_DATA_BUFFER_FORMAT_CHANGE) != 0u,
             "ProcessOutput hr=0x%08lX (want 0x%08lX), buffer status=0x%lX", (unsigned long)hr,
             (unsigned long)MF_E_TRANSFORM_STREAM_CHANGE, (unsigned long)bufferStatus);
    if (sample != NULL) {
        IMFSample_Release(sample);
        sample = NULL;
    }
    hr = IMFTransform_GetOutputAvailableType(env.Mft, 0u, 0u, &type);
    MjtCheck(report, "async.yuy2-only-nv12",
             SUCCEEDED(hr) && type != NULL, "GetOutputAvailableType(0) hr=0x%08lX", (unsigned long)hr);
    if (type != NULL) {
        IMFMediaType_Release(type);
        type = NULL;
    }
    hr = IMFTransform_GetOutputAvailableType(env.Mft, 0u, 1u, &type);
    ok = hr == MF_E_NO_MORE_TYPES && type == NULL;
    MjtCheck(report, "async.yuy2-no-second-type", ok, "GetOutputAvailableType(1) hr=0x%08lX (want no more types)",
             (unsigned long)hr);
    if (type != NULL) {
        IMFMediaType_Release(type);
        type = NULL;
    }
    hr = IMFTransform_GetOutputAvailableType(env.Mft, 0u, 0u, &type);
    if (SUCCEEDED(hr) && type != NULL) {
        subtype = GUID_NULL;
        (void)IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype);
        MjtCheck(report, "async.yuy2-nv12-subtype", IsEqualGUID(&subtype, &MFVideoFormat_NV12),
                 "the first available output subtype is not NV12");
        hr = IMFTransform_SetOutputType(env.Mft, 0u, type, 0u);
    } else {
        hr = E_FAIL;
    }
    if (type != NULL) {
        IMFMediaType_Release(type);
        type = NULL;
    }
    MjtCheck(report, "async.yuy2-set-output", SUCCEEDED(hr), "SetOutputType hr=0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.yuy2-suspended-output",
             mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why)), "%s", why);
    sample = NULL;
    hr = mjt_async_process_output(&env, &sample, NULL, NULL);
    MjtCheck(report, "async.yuy2-suspended-decoded", SUCCEEDED(hr) && sample != NULL,
             "hr=0x%08lX (%s)", (unsigned long)hr, why);
    mjt_async_release_sample(&env, sample);
    mjt_async_teardown(&env);
}

/* 背压：N = 5、客户端不归还样本时第 5 个输出之后不再发需要输入；归还一个样本后发一个。 */
static void mjt_async_case_backpressure(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    char why[200];
    IMFSample *samples[5];
    UINT32 i;
    HRESULT hr;

    memset(samples, 0, sizeof(samples));
    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 5u, 0)) {
        MjtCheck(report, "async.setup-backpressure", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.backpressure-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.backpressure-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    for (i = 0u; i < 5u; i++) {
        if (i != 0u) {
            MjtCheck(report, "async.backpressure-next-need",
                     mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
        }
        samples[i] = NULL;
        hr = mjt_async_frame(&env, image, (LONGLONG)(1000u * (i + 1u)), 1000, &samples[i], why, sizeof(why));
        MjtCheck(report, "async.backpressure-frame", SUCCEEDED(hr) && samples[i] != NULL,
                 "frame %lu: hr=0x%08lX (%s)", (unsigned long)i, (unsigned long)hr, why);
        if (FAILED(hr) || samples[i] == NULL) {
            break;
        }
    }
    if (i == 5u) {
        MjtCheck(report, "async.backpressure-stops", mjt_async_no_event(&env, why, sizeof(why)), "%s", why);
        MjtCheck(report, "async.backpressure-slot-back", mjt_async_release_sample(&env, samples[0]),
                 "the slot of the released sample did not come back within %u ms", MJT_ASYNC_WAIT_MS);
        samples[0] = NULL;
        MjtCheck(report, "async.backpressure-resumes",
                 mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    }
    for (i = 0u; i < 5u; i++) {
        (void)mjt_async_release_sample(&env, samples[i]);
    }
    mjt_async_teardown(&env);
}

/* 清空：有挂起的输出时 FLUSH，之后 ProcessOutput 返回 E_UNEXPECTED、没有需要输入，直到
 * START_OF_STREAM。 */
static void mjt_async_case_flush(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    char why[200];
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-flush", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.flush-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.flush-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = mjt_async_send(&env, image, 1000, 1000);
    MjtCheck(report, "async.flush-input", SUCCEEDED(hr), "ProcessInput hr=0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.flush-have-output",
             mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_COMMAND_FLUSH, 0u);
    MjtCheck(report, "async.flush-message", SUCCEEDED(hr), "FLUSH hr=0x%08lX", (unsigned long)hr);
    /* 清空把待取的样本放掉：跟踪样本的槽随回收回调归还。 */
    MjtCheck(report, "async.flush-slot-back", mjt_async_wait_free(&env, env.Slots),
             "%lu of %lu slot(s) free after FLUSH (the released sample did not come back)",
             (unsigned long)env.Engine->FreeSlots, (unsigned long)env.Slots);
    hr = mjt_async_process_output(&env, NULL, NULL, NULL);
    MjtCheck(report, "async.flush-process-output", hr == E_UNEXPECTED,
             "ProcessOutput after FLUSH hr=0x%08lX (want 0x%08lX)", (unsigned long)hr, (unsigned long)E_UNEXPECTED);
    MjtCheck(report, "async.flush-no-need", mjt_async_no_event(&env, why, sizeof(why)), "%s", why);
    hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
    MjtCheck(report, "async.flush-restart", SUCCEEDED(hr), "START_OF_STREAM after FLUSH hr=0x%08lX",
             (unsigned long)hr);
    MjtCheck(report, "async.flush-need-after-restart",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    mjt_async_teardown(&env);
}

/* 标记：一个输出待取时 MARKER(7)，事件次序是已入队的 HaveOutput 之后 Marker（值 7）。
 * （一次一帧：没有取走的输出时不再要输入，因此待取的输出至多一个。） */
static void mjt_async_case_marker(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    char why[200];
    IMFSample *sample = NULL;
    ULONGLONG value = 0;
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-marker", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.marker-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.marker-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = mjt_async_send(&env, image, 1000, 1000);
    MjtCheck(report, "async.marker-input", SUCCEEDED(hr), "ProcessInput hr=0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.marker-have-output",
             mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_COMMAND_MARKER, 7u);
    MjtCheck(report, "async.marker-message", SUCCEEDED(hr), "MARKER(7) hr=0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.marker-event",
             mjt_async_take(&env, METransformMarker, NULL, &value, why, sizeof(why)) && value == 7u,
             "Marker value=%llu (%s)", (unsigned long long)value, why);
    hr = mjt_async_process_output(&env, &sample, NULL, NULL);
    MjtCheck(report, "async.marker-output-after", SUCCEEDED(hr) && sample != NULL,
             "ProcessOutput hr=0x%08lX (%s)", (unsigned long)hr, why);
    mjt_async_release_sample(&env, sample);
    mjt_async_teardown(&env);
}

/* 关闭：流化中 Shutdown，之后 ProcessInput 返回 MF_E_SHUTDOWN，事件队列的 GetEvent 也返回它。 */
static void mjt_async_case_shutdown(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    char why[200];
    IMFShutdown *shutdownIf = NULL;
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-shutdown", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.shutdown-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.shutdown-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = mjt_async_send(&env, image, 1000, 1000);
    MjtCheck(report, "async.shutdown-input", SUCCEEDED(hr), "ProcessInput hr=0x%08lX", (unsigned long)hr);
    hr = IMFTransform_QueryInterface(env.Mft, &IID_IMFShutdown, (void **)&shutdownIf);
    if (SUCCEEDED(hr)) {
        hr = IMFShutdown_Shutdown(shutdownIf);
    }
    MjtCheck(report, "async.shutdown", SUCCEEDED(hr), "Shutdown hr=0x%08lX", (unsigned long)hr);
    if (shutdownIf != NULL) {
        IMFShutdown_Release(shutdownIf);
    }
    hr = mjt_async_send(&env, image, 2000, 1000);
    MjtCheck(report, "async.shutdown-process-input", hr == MF_E_SHUTDOWN,
             "ProcessInput after Shutdown hr=0x%08lX (want 0x%08lX)", (unsigned long)hr,
             (unsigned long)MF_E_SHUTDOWN);
    {
        MediaEventType got = MEUnknown;
        HRESULT st = S_OK;

        hr = mjt_async_next_event(&env, &got, &st, NULL);
        MjtCheck(report, "async.shutdown-get-event", hr == MF_E_SHUTDOWN,
                 "GetEvent after Shutdown hr=0x%08lX (want 0x%08lX), type=%lu", (unsigned long)hr,
                 (unsigned long)MF_E_SHUTDOWN, (unsigned long)got);
    }
    mjt_async_teardown(&env);
}

/* 设备更换：新设备不再给出当前输出类型时 ProcessInput 发 MEError（状态 MF_E_UNSUPPORTED_D3D_TYPE），
 * device_changes 计数加 1。 */
static void mjt_async_case_device_change(MjtReport *report, HRESULT openHr, UINT32 changeAt)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    char why[200];
    IMFShutdown *shutdownIf = NULL;
    HRESULT hr, status = S_OK;
    int ok;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-device-change", 0, "the object could not be set up");
        return;
    }
    memset(&env.Device, 0, sizeof(env.Device));
    env.Device.TestHr = S_OK;
    env.Device.OpenHr = S_OK;
    env.Device.CapsHr = S_OK;
    env.Device.Caps.PresentMask = 0x2u;   /* 新设备只报 4:2:2，且不收 YUY2 */
    env.Device.Caps.Nv12Mask = 0u;
    env.Device.Caps.Yuy2 = 0;
    env.Device.CapsWidth = image->Width;
    env.Device.CapsHeight = image->Height;
    MjdSetTestDevice(env.Engine, &g_mjt_dev_device, &env.Device);
    if (FAILED(MjtDevDeviceOpen(&env.Device, env.Engine))) {
        MjtCheck(report, "async.device-change-open", 0, "the mock device could not be opened");
        mjt_async_teardown(&env);
        return;
    }
    env.Engine->CapsValid = 1;
    MjtCheck(report, "async.device-change-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.device-change-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    env.Device.OpenHr = openHr;
    env.Device.ChangeAtTest = changeAt;
    env.Device.TestHr = MF_E_DXGI_NEW_VIDEO_DEVICE;
    hr = mjt_async_send(&env, image, 1000, 1000);
    MjtCheck(report, "async.device-change-s-ok", hr == S_OK,
             "ProcessInput hr=0x%08lX (want S_OK after the MEError)", (unsigned long)hr);
    ok = mjt_async_take(&env, MEError, &status, NULL, why, sizeof(why));
    MjtCheck(report, "async.device-change-meerror", ok && status == (FAILED(openHr) ? openHr : MF_E_UNSUPPORTED_D3D_TYPE),
             "the event check failed (%s), status=0x%08lX (want 0x%08lX)", why, (unsigned long)status,
             (unsigned long)(FAILED(openHr) ? openHr : MF_E_UNSUPPORTED_D3D_TYPE));
    hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    MjtCheck(report, "async.device-change-restart", hr == status && FAILED(hr) &&
             mjt_async_no_event(&env, why, sizeof(why)), "restart hr=0x%08lX %s", (unsigned long)hr, why);
    if (SUCCEEDED(openHr)) {
        IMFMediaType *output = NULL;
        IMFSample *sample = NULL;

        hr = IMFTransform_GetOutputCurrentType(env.Mft, 0, &output);
        if (SUCCEEDED(hr)) hr = IMFTransform_SetOutputType(env.Mft, 0, output, MFT_SET_TYPE_TEST_ONLY);
        MjtCheck(report, "async.device-change-invalid-caps", hr == MF_E_UNSUPPORTED_D3D_TYPE,
                 "SetOutputType hr=0x%08lX", (unsigned long)hr);
        if (output != NULL) IMFMediaType_Release(output);
        env.Device.Caps.PresentMask = 1u;
        env.Device.Caps.Nv12Mask = 1u;
        env.Device.ChangeAtTest = env.Device.Tests + 1u;
        hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        MjtCheck(report, "async.device-change-recover", hr == S_OK && env.Engine->CapsValid &&
                 env.Engine->PoolOnRelease != NULL && env.Engine->FreeSlots == 6u &&
                 mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
        hr = mjt_async_frame(&env, image, 2000, 1000, &sample, why, sizeof(why));
        MjtCheck(report, "async.device-change-recovered-frame", hr == S_OK && sample != NULL,
                 "ProcessOutput hr=0x%08lX %s", (unsigned long)hr, why);
        mjt_async_release_sample(&env, sample);
    } else {
        IMFMediaType *input = NULL, *output = NULL;
        IMFSample *sample = NULL;

        env.Device.OpenHr = S_OK;
        env.Device.Caps.PresentMask = 1u;
        env.Device.Caps.Nv12Mask = 1u;
        hr = IMFTransform_GetInputCurrentType(env.Mft, 0, &input);
        if (SUCCEEDED(hr)) hr = IMFTransform_SetInputType(env.Mft, 0, input, 0);
        if (SUCCEEDED(hr)) hr = IMFTransform_GetOutputAvailableType(env.Mft, 0, 0, &output);
        if (SUCCEEDED(hr)) hr = IMFTransform_SetOutputType(env.Mft, 0, output, 0);
        if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        MjtCheck(report, "async.device-reopen-renegotiate", hr == S_OK &&
                 mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
        hr = mjt_async_frame(&env, image, 2000, 1000, &sample, why, sizeof(why));
        MjtCheck(report, "async.device-reopen-frame", hr == S_OK && sample != NULL,
                 "ProcessOutput hr=0x%08lX %s", (unsigned long)hr, why);
        mjt_async_release_sample(&env, sample);
        if (output != NULL) IMFMediaType_Release(output);
        if (input != NULL) IMFMediaType_Release(input);
    }
    if (SUCCEEDED(IMFTransform_QueryInterface(env.Mft, &IID_IMFShutdown, (void **)&shutdownIf))) {
        (void)IMFShutdown_Shutdown(shutdownIf);
        IMFShutdown_Release(shutdownIf);
    }
    ok = 0;
    {
        unsigned long n;

        for (n = 0u; n < g_mjt_log_capture.count; n++) {
            if (strstr(g_mjt_log_capture.lines[n], FAILED(openHr) ? "device_changes=1" : "device_changes=2") != NULL) {
                ok = 1;
            }
        }
    }
    MjtCheck(report, "async.device-change-summary", ok, "the device change count in the summary is incorrect");
    mjt_async_teardown(&env);
}

/* 空的 pdwStatus：开发板实测 mjpgprobe 对 jpeg-testorig（227x149 4:2:0，第一帧）调
 * ProcessOutput(0, 1, &out, NULL)，MFT 回 0x80004003（E_POINTER），探针随后 END_OF_STREAM、DRAIN，
 * 5000 ms 内没有任何事件。期望：E_POINTER 且日志有 ProcessOutput null-pointer 一行（写出 pdwStatus
 * 为 NULL），没有交出样本、没有新事件；排空时待取输出还在，不发 DrainComplete；传入状态变量再取
 * 能取到样本（时间不变、状态 0），随后收到 DrainComplete（MF_EVENT_MFT_INPUT_STREAM_ID = 0）；
 * 空的 pOutputSamples 同样回 E_POINTER 并写出。放掉样本后槽经跟踪回调归还。 */
static void mjt_async_case_null_status(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];   /* jpeg-testorig 227x149 4:2:0 */
    MFT_OUTPUT_DATA_BUFFER out;
    MediaEventType type = MEUnknown;
    HRESULT status = S_OK;
    IMFSample *sample = NULL;
    DWORD bufferStatus = 0u, st = 0xFFFFFFFFu;
    UINT32 streamId = 0xFFFFFFFFu;
    LONGLONG time = 0;
    char why[200];
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-null-status", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.null-status-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    hr = mjt_async_next_event_ex(&env, &type, &status, NULL, &streamId, MJT_ASYNC_WAIT_MS);
    MjtCheck(report, "async.null-status-need-input", SUCCEEDED(hr) && type == METransformNeedInput,
             "hr=0x%08lX type=%lu (want METransformNeedInput)", (unsigned long)hr, (unsigned long)type);
    MjtCheck(report, "async.need-input-stream-id", streamId == 0u,
             "METransformNeedInput MF_EVENT_MFT_INPUT_STREAM_ID=0x%08lX (want 0, the attribute is required)",
             (unsigned long)streamId);
    hr = mjt_async_send(&env, image, 1000, 1000);
    MjtCheck(report, "async.null-status-input", SUCCEEDED(hr), "ProcessInput hr=0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.null-status-have-output",
             mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why)), "%s", why);

    /* 开发板上的调用：pdwStatus 为 NULL。 */
    memset(&out, 0, sizeof(out));
    hr = IMFTransform_ProcessOutput(env.Mft, 0u, 1u, &out, NULL);
    MjtCheck(report, "async.null-status-e-pointer", hr == E_POINTER && out.pSample == NULL,
             "ProcessOutput(pdwStatus=NULL) hr=0x%08lX sample=%p (want 0x%08lX and no sample)", (unsigned long)hr,
             (void *)out.pSample, (unsigned long)E_POINTER);
    if (out.pSample != NULL) {
        IMFSample_Release(out.pSample);
        out.pSample = NULL;
    }
    MjtCheck(report, "async.null-status-log",
             mjt_dev_log_has("null-pointer", "pdwStatus=NULL") && mjt_dev_log_has("null-pointer", "pOutputSamples=set"),
             "no log line holds null-pointer with pdwStatus=NULL and pOutputSamples=set");
    hr = IMFTransform_ProcessOutput(env.Mft, 0u, 1u, NULL, &st);
    MjtCheck(report, "async.null-buffers-e-pointer", hr == E_POINTER,
             "ProcessOutput(pOutputSamples=NULL) hr=0x%08lX (want 0x%08lX)", (unsigned long)hr,
             (unsigned long)E_POINTER);
    MjtCheck(report, "async.null-status-no-event", mjt_async_no_event(&env, why, sizeof(why)), "%s", why);

    /* 探针随后的排空：待取的输出还在，DrainComplete 要等它取走。 */
    hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0u);
    if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_COMMAND_DRAIN, 0u);
    MjtCheck(report, "async.null-status-drain", SUCCEEDED(hr), "END_OF_STREAM/DRAIN hr=0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.null-status-drain-waits", mjt_async_no_event(&env, why, sizeof(why)), "%s", why);

    /* 传入状态变量再取一次：取到同一帧。 */
    hr = mjt_async_process_output(&env, &sample, &bufferStatus, &st);
    MjtCheck(report, "async.null-status-retry", hr == S_OK && sample != NULL && st == 0u && bufferStatus == 0u,
             "ProcessOutput with a status variable hr=0x%08lX sample=%p status=0x%lX buffer=0x%lX",
             (unsigned long)hr, (void *)sample, (unsigned long)st, (unsigned long)bufferStatus);
    if (sample != NULL) {
        (void)IMFSample_GetSampleTime(sample, &time);
        MjtCheck(report, "async.null-status-time", time == 1000, "time=%lld (want 1000)", (long long)time);
    }
    streamId = 0xFFFFFFFFu;
    hr = mjt_async_next_event_ex(&env, &type, &status, NULL, &streamId, MJT_ASYNC_WAIT_MS);
    MjtCheck(report, "async.null-status-drain-complete", SUCCEEDED(hr) && type == METransformDrainComplete,
             "hr=0x%08lX type=%lu (want METransformDrainComplete)", (unsigned long)hr, (unsigned long)type);
    MjtCheck(report, "async.drain-complete-stream-id", streamId == 0u,
             "METransformDrainComplete MF_EVENT_MFT_INPUT_STREAM_ID=0x%08lX (want 0, the attribute is required)",
             (unsigned long)streamId);
    MjtCheck(report, "async.null-status-slot-back", mjt_async_release_sample(&env, sample),
             "the slot did not come back within %u ms after the sample was released", MJT_ASYNC_WAIT_MS);
    MjtCheck(report, "async.null-status-no-event-after-drain", mjt_async_no_event(&env, why, sizeof(why)), "%s", why);
    mjt_async_teardown(&env);
}

/* 槽的循环：3 个槽连送 9 帧，每帧取走后放掉。槽只靠 mfplat 的跟踪回调归还：池自己留着样本的引用、
 * 或只在建池时装一次跟踪时，回调不会到达，第 4 帧起没有需要输入。每帧都核对时间与归还。 */
static void mjt_async_case_recycle(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    char why[200];
    IMFSample *sample = NULL;
    LONGLONG time = 0;
    UINT32 i;
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 3u, 0)) {
        MjtCheck(report, "async.setup-recycle", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.recycle-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    for (i = 0u; i < 9u; i++) {
        LONGLONG want = (LONGLONG)(1000u * (i + 1u));

        if (!mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why))) {
            MjtCheck(report, "async.recycle-need-input", 0, "frame %lu: %s", (unsigned long)i, why);
            break;
        }
        sample = NULL;
        hr = mjt_async_frame(&env, image, want, 1000, &sample, why, sizeof(why));
        if (FAILED(hr) || sample == NULL) {
            MjtCheck(report, "async.recycle-frame", 0, "frame %lu: hr=0x%08lX (%s)", (unsigned long)i,
                     (unsigned long)hr, why);
            break;
        }
        time = 0;
        (void)IMFSample_GetSampleTime(sample, &time);
        if (time != want) {
            MjtCheck(report, "async.recycle-time", 0, "frame %lu time=%lld (want %lld)", (unsigned long)i,
                     (long long)time, (long long)want);
        }
        if (!mjt_async_release_sample(&env, sample)) {
            MjtCheck(report, "async.recycle-slot-back", 0, "frame %lu: the slot did not come back within %u ms",
                     (unsigned long)i, MJT_ASYNC_WAIT_MS);
            break;
        }
    }
    MjtCheck(report, "async.recycle", i == 9u, "%lu of 9 frame(s) went through a pool of 3 slot(s)",
             (unsigned long)i);
    MjtCheck(report, "async.recycle-all-free", mjt_async_wait_free(&env, 3u), "%lu of 3 slot(s) free at the end",
             (unsigned long)env.Engine->FreeSlots);
    mjt_async_teardown(&env);
}

/* 输出样本不带上一帧的内容：池只有 1 个槽，两帧都用它。第一帧（jpeg-testorig，时间 1234、时长 55）
 * 取走后，"下游"在样本上写 Discontinuity = 1 与 CleanPoint = 1，记下它的缓冲，放掉样本；第二帧
 * 输入不带时间与时长。期望第二个输出样本：GetSampleTime 回 MF_E_NO_SAMPLE_TIMESTAMP，
 * GetSampleDuration 回 MF_E_NO_SAMPLE_DURATION，属性数为 0，第 0 个缓冲与第一帧的是同一块。
 * 池样本复用时第二帧会带着 1234、55 与两项属性。 */
static void mjt_async_case_fresh_sample(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];   /* jpeg-testorig 227x149 4:2:0 */
    IMFSample *sample = NULL, *input = NULL;
    IMFMediaBuffer *firstBuffer = NULL, *secondBuffer = NULL;
    LONGLONG value = 0;
    UINT32 attrs = 0xFFFFFFFFu;
    DWORD buffers = 0u;
    HRESULT hr, hrTime, hrDuration;
    char why[200];

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 1u, 0)) {
        MjtCheck(report, "async.setup-fresh", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.fresh-start", SUCCEEDED(mjt_async_start(&env)), "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.fresh-need", mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)),
             "%s", why);
    hr = mjt_async_frame(&env, image, 1234, 55, &sample, why, sizeof(why));
    MjtCheck(report, "async.fresh-first", SUCCEEDED(hr) && sample != NULL, "hr=0x%08lX (%s)", (unsigned long)hr, why);
    if (sample == NULL) {
        mjt_async_teardown(&env);
        return;
    }
    value = 0;
    hrTime = IMFSample_GetSampleTime(sample, &value);
    MjtCheck(report, "async.fresh-first-time", hrTime == S_OK && value == 1234, "time hr=0x%08lX value=%lld (want 1234)",
             (unsigned long)hrTime, (long long)value);
    (void)IMFAttributes_SetUINT32((IMFAttributes *)sample, &MFSampleExtension_Discontinuity, 1u);
    (void)IMFAttributes_SetUINT32((IMFAttributes *)sample, &MFSampleExtension_CleanPoint, 1u);
    (void)IMFSample_GetBufferByIndex(sample, 0u, &firstBuffer);
    if (firstBuffer != NULL) {
        /* 只记下地址作对照：另持一份缓冲引用时跟踪回调不会到达。 */
        IMFMediaBuffer_Release(firstBuffer);
    }
    MjtCheck(report, "async.fresh-first-back", mjt_async_release_sample(&env, sample),
             "the slot did not come back within %u ms", MJT_ASYNC_WAIT_MS);
    sample = NULL;

    MjtCheck(report, "async.fresh-next-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    input = mjt_async_input_sample_ex(image, 0, 0, 0);
    hr = input != NULL ? S_OK : E_OUTOFMEMORY;
    if (input != NULL) {
        mjt_async_reset_mock(&env);
        hr = IMFTransform_ProcessInput(env.Mft, 0u, input, 0u);
        IMFSample_Release(input);
    }
    if (SUCCEEDED(hr) && !mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why))) {
        hr = E_FAIL;
    }
    if (SUCCEEDED(hr)) {
        hr = mjt_async_process_output(&env, &sample, NULL, NULL);
    }
    MjtCheck(report, "async.fresh-second", SUCCEEDED(hr) && sample != NULL,
             "the untimed second frame hr=0x%08lX sample=%p", (unsigned long)hr, (void *)sample);
    if (sample != NULL) {
        value = 0;
        hrTime = IMFSample_GetSampleTime(sample, &value);
        hrDuration = IMFSample_GetSampleDuration(sample, &value);
        MjtCheck(report, "async.fresh-no-time",
                 hrTime == MF_E_NO_SAMPLE_TIMESTAMP && hrDuration == MF_E_NO_SAMPLE_DURATION,
                 "GetSampleTime hr=0x%08lX (want 0x%08lX), GetSampleDuration hr=0x%08lX (want 0x%08lX)",
                 (unsigned long)hrTime, (unsigned long)MF_E_NO_SAMPLE_TIMESTAMP, (unsigned long)hrDuration,
                 (unsigned long)MF_E_NO_SAMPLE_DURATION);
        (void)IMFAttributes_GetCount((IMFAttributes *)sample, &attrs);
        MjtCheck(report, "async.fresh-no-attributes", attrs == 0u,
                 "the second output sample holds %lu attribute(s) (want 0: no Discontinuity, no CleanPoint)",
                 (unsigned long)attrs);
        (void)IMFSample_GetBufferCount(sample, &buffers);
        (void)IMFSample_GetBufferByIndex(sample, 0u, &secondBuffer);
        MjtCheck(report, "async.fresh-same-buffer", buffers == 1u && secondBuffer != NULL &&
                 secondBuffer == firstBuffer, "%lu buffer(s), buffer %p (the first frame had %p)",
                 (unsigned long)buffers, (void *)secondBuffer, (void *)firstBuffer);
        if (secondBuffer != NULL) {
            IMFMediaBuffer_Release(secondBuffer);
        }
        MjtCheck(report, "async.fresh-second-back", mjt_async_release_sample(&env, sample),
                 "the slot did not come back within %u ms", MJT_ASYNC_WAIT_MS);
    }
    mjt_async_teardown(&env);
}

/* ------------------------------------------------------------------------------------------------
 * 设备丢失与关闭的状态
 * ---------------------------------------------------------------------------------------------- */

/* 日志里含某个片段的行数。 */
static UINT32
mjt_async_log_count(const char *needle)
{
    UINT32 i, count = 0u;

    for (i = 0u; i < g_mjt_log_capture.count; i++) {
        if (strstr(g_mjt_log_capture.lines[i], needle) != NULL) {
            count++;
        }
    }
    return count;
}

/* 在 ms 毫秒之内没有任何事件时成立；有事件时写原因（等自建设备回来期间不应有需要输入或 MEError）。 */
static int
mjt_async_quiet(MjtAsyncEnv *env, unsigned ms, char *why, size_t cap)
{
    MediaEventType got = MEUnknown;
    HRESULT st = S_OK;
    HRESULT hr = mjt_async_next_event_ex(env, &got, &st, NULL, NULL, ms);

    if (FAILED(hr)) {
        return 1;
    }
    snprintf(why, cap, "an event of type %lu (status 0x%08lX) arrived while the own device was away",
             (unsigned long)got, (unsigned long)st);
    return 0;
}

/* 等一个计数（模拟设备的 Opens、注入表的 Calls）到 want：定时器在线程池线程上重开，计数由它加。
 * 回 1 = 在 ms 毫秒之内等到。 */
static int
mjt_async_wait_count(const UINT32 *counter, UINT32 want, unsigned ms)
{
    ULONGLONG t0 = GetTickCount64();

    while (*(const volatile UINT32 *)counter < want) {
        if (GetTickCount64() - t0 >= ms) {
            return 0;
        }
        Sleep(5);
    }
    return 1;
}

/* 单测的系统内存拷贝：没有纹理时也交出一个装了内存缓冲的样本，并能按用例给的 HRESULT 失败。 */
typedef struct MjtSysCopy {
    HRESULT Hr;
    UINT32  Calls;
} MjtSysCopy;

static HRESULT
mjt_async_system_copy(void *context, MJD *d, UINT32 slot, const MJT_GEOM *geom, DXGI_FORMAT format,
                      IMFSample **out)
{
    MjtSysCopy *copy = (MjtSysCopy *)context;
    IMFSample *sample = NULL;
    IMFMediaBuffer *buffer = NULL;
    HRESULT hr;

    (void)d;
    (void)slot;
    (void)format;
    copy->Calls++;
    if (FAILED(copy->Hr)) {
        return copy->Hr;
    }
    hr = MFCreateSample(&sample);
    if (FAILED(hr) || sample == NULL) {
        return FAILED(hr) ? hr : E_FAIL;
    }
    hr = MFCreateMemoryBuffer(geom->SampleSize, &buffer);
    if (FAILED(hr) || buffer == NULL) {
        IMFSample_Release(sample);
        return FAILED(hr) ? hr : E_FAIL;
    }
    hr = IMFSample_AddBuffer(sample, buffer);
    IMFMediaBuffer_Release(buffer);
    if (FAILED(hr)) {
        IMFSample_Release(sample);
        return hr;
    }
    *out = sample;
    return S_OK;
}

/* 自建设备（没有设备管理器，OwnDevice = 1）丢失：模拟的提交从第 10 帧起回 DXGI_ERROR_DEVICE_REMOVED，
 * 当场的重开失败、1 s 之后定时器的那一次成功。期望：第 10 帧丢弃并尝试重开（Opens 加 1），日志只有一行
 * "the own device was lost"；之后不要输入，客户硬送的帧被拒（MF_E_NOTACCEPTING）、不重开也不算丢帧；
 * 定时器的重开成功之后引擎是打开的、池按原份数重建，不等客户送帧就要输入，之后每一帧都解出，日志没有
 * drop-decode（设备丢失不按普通丢帧处理）、"own device reopened" 只有一行并写出等了多久、试了 2 次；
 * 汇总行只丢 1 帧。1 s 的间隔用真实时钟等过去。 */
static void
mjt_async_case_own_device_lost(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];   /* jpeg-testorig 227x149 4:2:0 */
    MjtSysCopy copy;
    char why[200];
    IMFSample *sample = NULL;
    ULONGLONG first, now;
    UINT32 i, generation, opens;
    HRESULT hr;
    int ok;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-own-lost", 0, "the object could not be set up");
        return;
    }
    /* 装模拟设备：重开走它的 Open 与 Caps（真实的自建设备要建 D3D11 设备，电脑上没有 MJPEG 解码
     * profile）。 */
    memset(&env.Device, 0, sizeof(env.Device));
    env.Device.TestHr = S_OK;
    env.Device.OpenHr = S_OK;
    env.Device.CapsHr = S_OK;
    env.Device.Caps.PresentMask = 0x1u;
    env.Device.Caps.Nv12Mask = 0x1u;
    env.Device.Caps.Configs = 1u;
    env.Device.CapsWidth = image->Width;
    env.Device.CapsHeight = image->Height;
    MjdSetTestDevice(env.Engine, &g_mjt_dev_device, &env.Device);
    if (FAILED(MjtDevDeviceOpen(&env.Device, env.Engine))) {
        MjtCheck(report, "async.own-lost-open", 0, "the mock device could not be opened");
        mjt_async_teardown(&env);
        return;
    }
    env.Engine->CapsValid = 1;
    env.Engine->OwnDevice = 1;
    memset(&copy, 0, sizeof(copy));
    MjdSetTestSystemCopy(env.Engine, mjt_async_system_copy, &copy);

    MjtCheck(report, "async.own-lost-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.own-lost-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);

    /* 前 9 帧正常解码，每帧取回一个系统内存样本。 */
    for (i = 1u; i <= 9u; i++) {
        hr = mjt_async_send(&env, image, (LONGLONG)i * 1000, 1000);
        if (FAILED(hr) || !mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why))) {
            break;
        }
        hr = mjt_async_process_output(&env, &sample, NULL, NULL);
        if (FAILED(hr) || sample == NULL) {
            break;
        }
        IMFSample_Release(sample);
        sample = NULL;
        if (!mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why))) {
            break;
        }
    }
    MjtCheck(report, "async.own-lost-before", i == 10u && copy.Calls == 9u,
             "the %lu-th frame did not decode (%s), %lu system copy call(s)", (unsigned long)i, why,
             (unsigned long)copy.Calls);

    /* 第 10 帧：设备丢失，当场的重开失败（设备还没有回来）。这一帧丢弃，之后不要输入。 */
    generation = env.Engine->Generation;
    opens = env.Device.Opens;   /* 环境建立时开过一次，重开的次数按它累加 */
    /* 重开的建设备一步失败，失败码是开发板实测的设备丢失码 0x887A0005：属于"设备还没有回来"。 */
    env.Device.OpenHr = DXGI_ERROR_DEVICE_REMOVED;
    first = GetTickCount64();
    hr = mjt_async_send_ex(&env, image, 10000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.own-lost-s-ok", hr == S_OK,
             "ProcessInput hr=0x%08lX (want S_OK: a lost device is not an error of the frame)",
             (unsigned long)hr);
    MjtCheck(report, "async.own-lost-reopen-failed", env.Device.Opens == opens + 1u && env.Engine->Open == 0,
             "reopen attempts=%lu (want %lu), open=%d (want 0)", (unsigned long)env.Device.Opens,
             (unsigned long)(opens + 1u), (int)env.Engine->Open);
    MjtCheck(report, "async.own-lost-no-need-while-waiting", mjt_async_no_event(&env, why, sizeof(why)),
             "%s (no need input until the own device is back)", why);

    /* 等待期间客户硬送一帧：没有需要输入，ProcessInput 回 MF_E_NOTACCEPTING，不重开、不算丢帧。 */
    hr = mjt_async_send_ex(&env, image, 11000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.own-lost-refused-while-waiting",
             hr == MF_E_NOTACCEPTING && env.Device.Opens == opens + 1u,
             "ProcessInput hr=0x%08lX (want 0x%08lX), reopen attempts=%lu (want %lu: the retry belongs to the timer)",
             (unsigned long)hr, (unsigned long)MF_E_NOTACCEPTING, (unsigned long)env.Device.Opens,
             (unsigned long)(opens + 1u));

    /* 设备回来：定时器在 1 s 之后重开成功、池按原份数重建，不等客户送帧就发需要输入。 */
    env.Device.OpenHr = S_OK;
    ok = mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why));
    now = GetTickCount64();
    MjtCheck(report, "async.own-lost-reopened",
             ok && env.Device.Opens == opens + 2u && env.Engine->Open == 1 && env.Engine->OwnDevice == 1 &&
                 env.Engine->Generation > generation && env.Engine->FreeSlots == 6u && now - first >= 900u,
             "need input=%d (%s) attempts=%lu open=%d own=%d pool=%lu (was %lu) free=%lu after %llu ms",
             ok, ok ? "" : why, (unsigned long)env.Device.Opens, (int)env.Engine->Open, (int)env.Engine->OwnDevice,
             (unsigned long)env.Engine->Generation, (unsigned long)generation,
             (unsigned long)env.Engine->FreeSlots, (unsigned long long)(now - first));

    /* 重开之后的 5 帧仍然解出。 */
    for (i = 12u; i <= 16u; i++) {
        hr = mjt_async_send(&env, image, (LONGLONG)i * 1000, 1000);
        if (FAILED(hr)) {
            break;
        }
        if (!mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why))) {
            break;
        }
        hr = mjt_async_process_output(&env, &sample, NULL, NULL);
        if (FAILED(hr) || sample == NULL) {
            break;
        }
        IMFSample_Release(sample);
        sample = NULL;
        if (i < 16u && !mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why))) {
            break;
        }
    }
    MjtCheck(report, "async.own-lost-after", i == 17u, "the %lu-th frame did not decode (%s)",
             (unsigned long)i, why);
    MjtCheck(report, "async.own-lost-no-drop-decode", mjt_async_log_count("drop: the decoder returned") == 0u,
             "the log holds %lu decode-drop line(s) (a lost device is not a plain drop)",
             (unsigned long)mjt_async_log_count("drop: the decoder returned"));
    /* 两次重开都遇到同一个原因：只写第一次的整行，第二次只计数（汇总行在关流时写出，见下）。 */
    MjtCheck(report, "async.own-lost-attempt-lines", mjt_async_log_count("the own device was lost") == 1u,
             "the log holds %lu lost-device line(s) (want 1: only the first attempt writes the line)",
             (unsigned long)mjt_async_log_count("the own device was lost"));
    MjtCheck(report, "async.own-lost-failure-once",
             mjt_async_log_count("the own device could not be reopened (step=open") == 1u,
             "the log holds %lu reopen failure line(s) for the open step (want 1)",
             (unsigned long)mjt_async_log_count("the own device could not be reopened (step=open"));
    MjtCheck(report, "async.own-lost-no-meerror", mjt_async_log_count("MEError") == 0u,
             "the log holds %lu MEError line(s): the device is not back yet, so nothing is reported to the "
             "client", (unsigned long)mjt_async_log_count("MEError"));
    MjtCheck(report, "async.own-lost-lost-readings",
             mjt_async_log_count("hr=0x887A0005, removed reason 0x") == 1u,
             "the lost line does not hold the HRESULT and the removed reason (%lu line(s))",
             (unsigned long)mjt_async_log_count("the own device was lost"));
    MjtCheck(report, "async.own-lost-reopen-line", mjt_async_log_count("own device reopened") == 1u,
             "the log holds %lu reopened line(s)", (unsigned long)mjt_async_log_count("own device reopened"));
    /* 等待没有上限，只记录：重开的一行写出这一轮试了几次（当场一次、定时器一次）。 */
    MjtCheck(report, "async.own-lost-wait-recorded", mjt_async_log_count(" ms and 2 attempt(s): pool ") == 1u,
             "the reopened line does not record the wait and the 2 attempts (%lu line(s))",
             (unsigned long)mjt_async_log_count(" ms and 2 attempt(s): pool "));
    MjtCheck(report, "async.own-lost-no-summary", mjt_async_log_count("summary: frames_in=") == 0u,
             "a summary line was written before Shutdown");
    mjt_async_teardown(&env);
    /* 关流时写出的汇总行：两次重开只算一次整行、计数为 2。 */
    MjtCheck(report, "async.own-lost-attempt-count",
             mjt_async_log_count("count: MjdReopenOwnDevice lost x2") == 1u,
             "the summary holds %lu count line(s) for two reopen attempts",
             (unsigned long)mjt_async_log_count("count: MjdReopenOwnDevice lost x2"));
    /* 只丢判出丢失的那一帧：15 帧进、14 帧解出（被拒的那一次没有进来）。 */
    MjtCheck(report, "async.own-lost-one-drop",
             mjt_async_log_count("summary: frames_in=15 decoded=14 dropped=1 ") == 1u,
             "the summary does not read frames_in=15 decoded=14 dropped=1 (%lu such line(s))",
             (unsigned long)mjt_async_log_count("summary: frames_in=15 decoded=14 dropped=1 "));
}

/* 用客户的设备管理器（OwnDevice 为 0）时设备丢失：本 MFT 不能替客户换设备，发一次 MEError（状态是
 * 那个 DXGI 码）并停止要输入，此后不再逐帧报 drop-decode。客户 ResetDevice 之后重新协商输入与输出
 * 类型并重新开始流化，恢复要输入并交出样本。 */
static void
mjt_async_case_client_device_lost(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    IMFMediaType *input = NULL, *output = NULL;
    IMFShutdown *shutdownIf = NULL;
    IMFSample *sample = NULL;
    char why[200];
    HRESULT hr, status = S_OK;
    int ok;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-client-lost", 0, "the object could not be set up");
        return;
    }
    memset(&env.Device, 0, sizeof(env.Device));
    env.Device.TestHr = S_OK;
    env.Device.OpenHr = S_OK;
    env.Device.CapsHr = S_OK;
    env.Device.Caps.PresentMask = 0x1u;
    env.Device.Caps.Nv12Mask = 0x1u;
    env.Device.Caps.Configs = 1u;
    env.Device.CapsWidth = image->Width;
    env.Device.CapsHeight = image->Height;
    MjdSetTestDevice(env.Engine, &g_mjt_dev_device, &env.Device);
    if (FAILED(MjtDevDeviceOpen(&env.Device, env.Engine))) {
        MjtCheck(report, "async.client-lost-open", 0, "the mock device could not be opened");
        mjt_async_teardown(&env);
        return;
    }
    env.Engine->CapsValid = 1;
    MjtCheck(report, "async.client-lost-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.client-lost-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);

    hr = mjt_async_send_ex(&env, image, 1000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.client-lost-s-ok", hr == S_OK, "ProcessInput hr=0x%08lX", (unsigned long)hr);
    ok = mjt_async_take(&env, MEError, &status, NULL, why, sizeof(why));
    MjtCheck(report, "async.client-lost-meerror", ok && status == DXGI_ERROR_DEVICE_REMOVED,
             "the event check failed (%s), status=0x%08lX (want 0x%08lX)", why, (unsigned long)status,
             (unsigned long)DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.client-lost-no-need-input", mjt_async_no_event(&env, why, sizeof(why)), "%s", why);
    /* 单测的日志缓冲每行只留 199 字节，行尾的 "(reason: ...)" 取不到：按行首的片段核对。 */
    MjtCheck(report, "async.client-lost-one-line", mjt_async_log_count("met a lost DXGI device") == 1u,
             "the log holds %lu lost-device line(s)",
             (unsigned long)mjt_async_log_count("met a lost DXGI device"));
    MjtCheck(report, "async.client-lost-no-drop-decode", mjt_async_log_count("drop: the decoder returned") == 0u,
             "the log holds %lu decode-drop line(s)",
             (unsigned long)mjt_async_log_count("drop: the decoder returned"));

    /* 客户换设备之后重新协商：新的输入类型、输出类型，再重新开始流化。 */
    hr = IMFTransform_GetInputCurrentType(env.Mft, 0, &input);
    if (SUCCEEDED(hr)) hr = IMFTransform_SetInputType(env.Mft, 0, input, 0);
    if (SUCCEEDED(hr)) hr = IMFTransform_GetOutputAvailableType(env.Mft, 0, 0, &output);
    if (SUCCEEDED(hr)) hr = IMFTransform_SetOutputType(env.Mft, 0, output, 0);
    if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    MjtCheck(report, "async.client-lost-renegotiate",
             hr == S_OK && mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)),
             "renegotiate hr=0x%08lX %s", (unsigned long)hr, why);
    hr = mjt_async_frame(&env, image, 2000, 1000, &sample, why, sizeof(why));
    MjtCheck(report, "async.client-lost-recovered-frame", hr == S_OK && sample != NULL,
             "ProcessOutput hr=0x%08lX %s", (unsigned long)hr, why);
    mjt_async_release_sample(&env, sample);
    if (input != NULL) IMFMediaType_Release(input);
    if (output != NULL) IMFMediaType_Release(output);
    if (SUCCEEDED(IMFTransform_QueryInterface(env.Mft, &IID_IMFShutdown, (void **)&shutdownIf))) {
        (void)IMFShutdown_Shutdown(shutdownIf);
        IMFShutdown_Release(shutdownIf);
    }
    mjt_async_teardown(&env);
}

/* 客户管理器一路的开发板读数：GPU 设备重启时 SubmitDecoderBuffers 回
 * E_FAIL（0x80004005），设备的 GetDeviceRemovedReason 回 0x887A0005。期望恰好一个 MEError、状态是
 * 0x887A0005、之后没有需要输入，原因行写出两个码。
 * 随后按探针（mesa/tests/mjpgprobe/mjpgprobe.c 的 TdrHandle）恢复：客户在同一份管理器上 ResetDevice（模拟
 * 设备的下一次 TestDevice 报 MF_E_DXGI_NEW_VIDEO_DEVICE），不重设类型，只发 COMMAND_FLUSH 与
 * NOTIFY_START_OF_STREAM。期望恢复要输入、下一帧按新设备重建（the DXGI device changed 一行，切片的
 * client.rebuilt 认它）并交出样本，全程只有一个 MEError。 */
static void
mjt_async_case_client_lost_efail(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    IMFSample *sample = NULL;
    MediaEventType type = MEUnknown;
    char why[200];
    HRESULT hr, status = S_OK;
    UINT32 opens;
    int ok;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.client-lost-efail-setup", 0, "the object could not be set up");
        return;
    }
    memset(&env.Device, 0, sizeof(env.Device));
    env.Device.TestHr = S_OK;
    env.Device.OpenHr = S_OK;
    env.Device.CapsHr = S_OK;
    env.Device.Caps.PresentMask = 0x1u;
    env.Device.Caps.Nv12Mask = 0x1u;
    env.Device.Caps.Configs = 1u;
    env.Device.CapsWidth = image->Width;
    env.Device.CapsHeight = image->Height;
    MjdSetTestDevice(env.Engine, &g_mjt_dev_device, &env.Device);
    if (FAILED(MjtDevDeviceOpen(&env.Device, env.Engine))) {
        MjtCheck(report, "async.client-lost-efail-open", 0, "the mock device could not be opened");
        mjt_async_teardown(&env);
        return;
    }
    env.Engine->CapsValid = 1;
    MjtCheck(report, "async.client-lost-efail-start",
             SUCCEEDED(mjt_async_start(&env)) &&
                 mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)),
             "BEGIN_STREAMING/START_OF_STREAM or the first need input failed (%s)", why);

    /* 设备被移除：这一步回 E_FAIL，设备的移除原因是 DXGI_ERROR_DEVICE_REMOVED（开发板实测）。 */
    env.Device.RemovedHr = DXGI_ERROR_DEVICE_REMOVED;
    hr = mjt_async_send_ex(&env, image, 1000, 1000, E_FAIL);
    MjtCheck(report, "async.client-lost-efail-s-ok", hr == S_OK, "ProcessInput hr=0x%08lX", (unsigned long)hr);
    ok = mjt_async_take(&env, MEError, &status, NULL, why, sizeof(why));
    MjtCheck(report, "async.client-lost-efail-meerror", ok && status == DXGI_ERROR_DEVICE_REMOVED,
             "the event check failed (%s), status=0x%08lX (want 0x%08lX: the removed reason, not the E_FAIL of "
             "the submit)", why, (unsigned long)status, (unsigned long)DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.client-lost-efail-no-need-input", mjt_async_no_event(&env, why, sizeof(why)), "%s",
             why);
    /* 单测的日志缓冲每行只留 199 字节：按行首的两个码核对。 */
    MjtCheck(report, "async.client-lost-efail-line",
             mjt_async_log_count("met a lost DXGI device (hr=0x80004005): MEError hr=0x887A0005") == 1u,
             "the log holds %lu lost-device line(s) with hr=0x80004005 and MEError hr=0x887A0005",
             (unsigned long)mjt_async_log_count("met a lost DXGI device (hr=0x80004005): MEError hr=0x887A0005"));
    MjtCheck(report, "async.client-lost-efail-no-drop-decode",
             mjt_async_log_count("drop: the decoder returned") == 0u, "the log holds %lu decode-drop line(s)",
             (unsigned long)mjt_async_log_count("drop: the decoder returned"));

    /* 探针的恢复：同一份管理器上 ResetDevice 换成新设备（下一次 TestDevice 报更换，新设备没有被移除），
     * 再 FLUSH 与 START_OF_STREAM，不重设类型。 */
    env.Device.RemovedHr = S_OK;
    env.Device.ChangeAtTest = env.Device.Tests + 1u;
    env.Device.TestHr = MF_E_DXGI_NEW_VIDEO_DEVICE;
    opens = env.Device.Opens;
    hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_COMMAND_FLUSH, 0u);
    if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
    MjtCheck(report, "async.client-lost-efail-restart",
             hr == S_OK && mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)),
             "FLUSH/START_OF_STREAM hr=0x%08lX %s", (unsigned long)hr, why);
    hr = mjt_async_frame(&env, image, 2000, 1000, &sample, why, sizeof(why));
    MjtCheck(report, "async.client-lost-efail-recovered-frame", hr == S_OK && sample != NULL,
             "ProcessOutput hr=0x%08lX %s", (unsigned long)hr, why);
    MjtCheck(report, "async.client-lost-efail-rebuilt",
             env.Device.Opens == opens + 1u && mjt_async_log_count("the DXGI device changed") == 1u,
             "the mock device was opened %lu time(s) after the restart (want 1), %lu device-changed line(s)",
             (unsigned long)(env.Device.Opens - opens), (unsigned long)mjt_async_log_count("the DXGI device changed"));
    mjt_async_release_sample(&env, sample);
    /* 恢复之后不再有 MEError：取回样本之后只有需要输入。 */
    ok = 1;
    while (mjt_async_next_event_ex(&env, &type, &status, NULL, NULL, 0u) == S_OK) {
        if (type == MEError) {
            ok = 0;
        }
    }
    MjtCheck(report, "async.client-lost-efail-one-meerror", ok && mjt_async_log_count("MEError hr=") == 1u,
             "a second MEError arrived after the recovery (%lu MEError line(s))",
             (unsigned long)mjt_async_log_count("MEError hr="));
    mjt_async_teardown(&env);
}

/* 关闭的状态：Shutdown 之前 GetShutdownStatus 回 MF_E_INVALIDREQUEST（0xC00D36B2）且不写 *status；
 * 连续两次 Shutdown 都成功、汇总行只有一行；关闭之后回 S_OK 与 MFSHUTDOWN_COMPLETED。 */
static void
mjt_async_case_shutdown_status(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    IMFShutdown *shutdownIf = NULL;
    MFSHUTDOWN_STATUS status = (MFSHUTDOWN_STATUS)0x7F;
    char why[200];
    HRESULT hr, first, second;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-shutdown-status", 0, "the object could not be set up");
        return;
    }
    MjtCheck(report, "async.shutdown-status-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.shutdown-status-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    hr = IMFTransform_QueryInterface(env.Mft, &IID_IMFShutdown, (void **)&shutdownIf);
    MjtCheck(report, "async.shutdown-status-query", SUCCEEDED(hr) && shutdownIf != NULL, "hr=0x%08lX",
             (unsigned long)hr);
    if (shutdownIf != NULL) {
        hr = IMFShutdown_GetShutdownStatus(shutdownIf, &status);
        MjtCheck(report, "async.shutdown-status-before",
                 hr == MF_E_INVALIDREQUEST && status == (MFSHUTDOWN_STATUS)0x7F,
                 "hr=0x%08lX (want 0x%08lX), status=%d (want 127: the status is not written)",
                 (unsigned long)hr, (unsigned long)MF_E_INVALIDREQUEST, (int)status);
        first = IMFShutdown_Shutdown(shutdownIf);
        second = IMFShutdown_Shutdown(shutdownIf);
        MjtCheck(report, "async.shutdown-twice", first == S_OK && second == S_OK, "hr=0x%08lX and 0x%08lX",
                 (unsigned long)first, (unsigned long)second);
        MjtCheck(report, "async.shutdown-summary-once", mjt_async_log_count("summary: frames_in=") == 1u,
                 "the log holds %lu summary line(s) after two Shutdown calls",
                 (unsigned long)mjt_async_log_count("summary: frames_in="));
        status = (MFSHUTDOWN_STATUS)0x7F;
        hr = IMFShutdown_GetShutdownStatus(shutdownIf, &status);
        MjtCheck(report, "async.shutdown-status-after", hr == S_OK && status == MFSHUTDOWN_COMPLETED,
                 "hr=0x%08lX status=%d (want %d)", (unsigned long)hr, (int)status, (int)MFSHUTDOWN_COMPLETED);
        MjtCheck(report, "async.shutdown-status-reason-once", mjt_async_log_count("not-shutdown") == 1u,
                 "the log holds %lu not-shutdown line(s)", (unsigned long)mjt_async_log_count("not-shutdown"));
        IMFShutdown_Release(shutdownIf);
    }
    /* teardown 里还有一次 Shutdown：第三次不再写汇总行。 */
    mjt_async_teardown(&env);
    MjtCheck(report, "async.shutdown-summary-once-after-teardown",
             mjt_async_log_count("summary: frames_in=") == 1u,
             "the log holds %lu summary line(s) after the third Shutdown call",
             (unsigned long)mjt_async_log_count("summary: frames_in="));
}

/* ------------------------------------------------------------------------------------------------
 * 自建设备重开的失败路径与重试
 * ---------------------------------------------------------------------------------------------- */

/* 自建设备一路的用例共用这一段：建对象、装模拟设备并"打开"（重开走它的 Open 与 Caps）、标成自建设备、
 * 换模拟的系统内存拷贝，然后开始流化并取第一个需要输入。返回 1 表示准备好了（失败时已登记检查项）。 */
static int
mjt_async_own_setup(MjtAsyncEnv *env, MjtReport *report, const char *name, const VDVJ_IMAGE *image,
                    MjtSysCopy *copy)
{
    char why[200];

    if (!mjt_async_setup(env, image, 6u, 0)) {
        MjtCheck(report, name, 0, "the object could not be set up");
        return 0;
    }
    memset(&env->Device, 0, sizeof(env->Device));
    env->Device.TestHr = S_OK;
    env->Device.OpenHr = S_OK;
    env->Device.CapsHr = S_OK;
    env->Device.Caps.PresentMask = 0x1u;
    env->Device.Caps.Nv12Mask = 0x1u;
    env->Device.Caps.Configs = 1u;
    env->Device.CapsWidth = image->Width;
    env->Device.CapsHeight = image->Height;
    MjdSetTestDevice(env->Engine, &g_mjt_dev_device, &env->Device);
    if (FAILED(MjtDevDeviceOpen(&env->Device, env->Engine))) {
        MjtCheck(report, name, 0, "the mock device could not be opened");
        mjt_async_teardown(env);
        return 0;
    }
    env->Engine->CapsValid = 1;
    env->Engine->OwnDevice = 1;
    memset(copy, 0, sizeof(*copy));
    MjdSetTestSystemCopy(env->Engine, mjt_async_system_copy, copy);
    if (FAILED(mjt_async_start(env)) ||
        !mjt_async_take(env, METransformNeedInput, NULL, NULL, why, sizeof(why))) {
        MjtCheck(report, name, 0, "streaming did not start (%s)", why);
        mjt_async_teardown(env);
        return 0;
    }
    return 1;
}

/* 重开走到 caps-changed（新设备读不出 MJPEG 能力）：失败之后引擎必须回到"关着"的一致状态——Open 为 0、
 * 没有池、OwnDevice 仍为 1、池的回收通知仍在——期间不要输入，1 s 之后定时器再试一次，成功之后要输入，
 * 下一帧解出。 */
static void
mjt_async_case_own_lost_caps_changed(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    MjtSysCopy copy;
    IMFAsyncCallback *onRelease;
    IMFSample *sample = NULL;
    char why[200];
    UINT32 opens;
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_own_setup(&env, report, "async.setup-own-lost-caps", image, &copy)) {
        return;
    }
    onRelease = env.Engine->PoolOnRelease;
    opens = env.Device.Opens;
    MjtCheck(report, "async.own-lost-caps-pool",
             onRelease != NULL && env.Engine->Slots == 6u && env.Engine->FreeSlots == 6u,
             "the test pool is not built (onRelease=%p slots=%lu free=%lu)", (void *)onRelease,
             (unsigned long)env.Engine->Slots, (unsigned long)env.Engine->FreeSlots);

    /* 设备丢失，重开的设备开得起来，读能力时又遇到设备失效码 0x887A0005（开发板实测）：属于
     * "设备还没有回来"，不要输入，隔 1 s 由定时器再试。 */
    env.Device.CapsHr = DXGI_ERROR_DEVICE_REMOVED;
    hr = mjt_async_send_ex(&env, image, 1000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.own-lost-caps-s-ok", hr == S_OK, "ProcessInput hr=0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.own-lost-caps-state",
             env.Device.Opens == opens + 1u && env.Engine->Open == 0 && env.Engine->OwnDevice == 1 &&
                 env.Engine->Slots == 0u,
             "attempts=%lu open=%d own=%d slots=%lu (want %lu, 0, 1, 0)", (unsigned long)env.Device.Opens,
             (int)env.Engine->Open, (int)env.Engine->OwnDevice, (unsigned long)env.Engine->Slots,
             (unsigned long)(opens + 1u));
    MjtCheck(report, "async.own-lost-caps-pool-kept", env.Engine->PoolOnRelease == onRelease,
             "the pool release notification is %p, it was %p", (void *)env.Engine->PoolOnRelease,
             (void *)onRelease);
    MjtCheck(report, "async.own-lost-caps-line",
             mjt_async_log_count("the own device could not be reopened (step=caps, hr=0x887A0005") == 1u,
             "the log holds %lu caps failure line(s) for step=caps",
             (unsigned long)mjt_async_log_count("the own device could not be reopened (step=caps"));
    MjtCheck(report, "async.own-lost-caps-no-meerror", mjt_async_log_count("MEError") == 0u,
             "the log holds %lu MEError line(s): a lost device during the caps read is not reported",
             (unsigned long)mjt_async_log_count("MEError"));
    MjtCheck(report, "async.own-lost-caps-no-reopened-line", mjt_async_log_count("own device reopened") == 0u,
             "the log holds %lu reopened line(s) for a failed reopen",
             (unsigned long)mjt_async_log_count("own device reopened"));
    MjtCheck(report, "async.own-lost-caps-no-need", mjt_async_no_event(&env, why, sizeof(why)),
             "%s (no need input while the own device is away)", why);

    /* 能力恢复：定时器再试一次重开，成功之后要输入，下一帧仍然解出。 */
    env.Device.CapsHr = S_OK;
    hr = mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)) ? S_OK : E_FAIL;
    if (SUCCEEDED(hr)) hr = mjt_async_send(&env, image, 2000, 1000);
    if (SUCCEEDED(hr)) hr = mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why)) ? S_OK : E_FAIL;
    if (SUCCEEDED(hr)) hr = mjt_async_process_output(&env, &sample, NULL, NULL);
    MjtCheck(report, "async.own-lost-caps-retried",
             hr == S_OK && sample != NULL && env.Device.Opens == opens + 2u && env.Engine->Open == 1 &&
                 env.Engine->OwnDevice == 1 && env.Engine->Slots == 6u && env.Engine->PoolOnRelease != NULL,
             "hr=0x%08lX attempts=%lu open=%d own=%d slots=%lu onRelease=%p (%s)", (unsigned long)hr,
             (unsigned long)env.Device.Opens, (int)env.Engine->Open, (int)env.Engine->OwnDevice,
             (unsigned long)env.Engine->Slots, (void *)env.Engine->PoolOnRelease, why);
    if (sample != NULL) IMFSample_Release(sample);
    sample = NULL;
    MjtCheck(report, "async.own-lost-caps-need-after-retry",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)),
             "no need input after the retried frame (%s)", why);
    mjt_async_teardown(&env);
}

/* 重开走到 pool-failed（设备开得起来、能力也读得出，池建不回来）：状态复位之外，池的回收通知不能丢
 * （上一次失败把它清掉的话，下一次重建成功的池收不到客户归还样本的通知）。期间不要输入，定时器再试
 * 成功之后要输入。 */
static void
mjt_async_case_own_lost_pool_failed(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    MjtSysCopy copy;
    IMFAsyncCallback *onRelease;
    IMFSample *sample = NULL;
    char why[200];
    UINT32 opens;
    HRESULT hr;

    mjt_log_begin(0);
    if (!mjt_async_own_setup(&env, report, "async.setup-own-lost-pool", image, &copy)) {
        return;
    }
    onRelease = env.Engine->PoolOnRelease;
    opens = env.Device.Opens;
    MjtCheck(report, "async.own-lost-pool-ready", onRelease != NULL, "the test pool has no release notification");

    /* 设备丢失，重开的设备开得起来、能力也读得出，测试池按给定的 HRESULT 失败。 */
    MjdSetTestPoolResult(env.Engine, E_OUTOFMEMORY);
    hr = mjt_async_send_ex(&env, image, 1000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.own-lost-pool-s-ok", hr == S_OK, "ProcessInput hr=0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.own-lost-pool-state",
             env.Device.Opens == opens + 1u && env.Engine->Open == 0 && env.Engine->OwnDevice == 1 &&
                 env.Engine->Slots == 0u,
             "attempts=%lu open=%d own=%d slots=%lu (want %lu, 0, 1, 0)", (unsigned long)env.Device.Opens,
             (int)env.Engine->Open, (int)env.Engine->OwnDevice, (unsigned long)env.Engine->Slots,
             (unsigned long)(opens + 1u));
    MjtCheck(report, "async.own-lost-pool-kept", env.Engine->PoolOnRelease == onRelease,
             "the pool release notification is %p, it was %p", (void *)env.Engine->PoolOnRelease,
             (void *)onRelease);
    MjtCheck(report, "async.own-lost-pool-line",
             mjt_async_log_count("the own device could not be reopened (step=pool, hr=0x8007000E") == 1u,
             "the log holds %lu pool failure line(s) for step=pool",
             (unsigned long)mjt_async_log_count("the own device could not be reopened (step=pool"));
    MjtCheck(report, "async.own-lost-pool-no-meerror", mjt_async_log_count("MEError") == 0u,
             "the log holds %lu MEError line(s): a pool that cannot be built is retried, not reported",
             (unsigned long)mjt_async_log_count("MEError"));
    MjtCheck(report, "async.own-lost-pool-no-need", mjt_async_no_event(&env, why, sizeof(why)),
             "%s (no need input while the own device is away)", why);

    /* 池能建了：定时器再试，重开成功、池按原份数重建并要输入，样本仍然交出；样本归还之后仍要输入。 */
    MjdSetTestPoolResult(env.Engine, S_OK);
    hr = mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)) ? S_OK : E_FAIL;
    if (SUCCEEDED(hr)) hr = mjt_async_send(&env, image, 2000, 1000);
    if (SUCCEEDED(hr)) hr = mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why)) ? S_OK : E_FAIL;
    if (SUCCEEDED(hr)) hr = mjt_async_process_output(&env, &sample, NULL, NULL);
    MjtCheck(report, "async.own-lost-pool-retried",
             hr == S_OK && sample != NULL && env.Device.Opens == opens + 2u && env.Engine->Open == 1 &&
                 env.Engine->Slots == 6u && env.Engine->PoolOnRelease == onRelease,
             "hr=0x%08lX attempts=%lu open=%d slots=%lu onRelease=%p (%s)", (unsigned long)hr,
             (unsigned long)env.Device.Opens, (int)env.Engine->Open, (unsigned long)env.Engine->Slots,
             (void *)env.Engine->PoolOnRelease, why);
    if (sample != NULL) IMFSample_Release(sample);
    sample = NULL;
    MjtCheck(report, "async.own-lost-pool-need-after-retry",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)),
             "the rebuilt pool does not ask for input again (%s)", why);
    mjt_async_teardown(&env);
}

/* 设备迟迟不回来：当场一次、之后定时器每隔 1 s 一次都失败，期间没有需要输入、没有 MEError，客户硬送的
 * 帧被拒且不触发重开；设备回来之后定时器的那一次成功并要输入，之后连续三帧解出。等待没有上限，重开的
 * 一行写出这一轮一共试了 4 次。 */
static void
mjt_async_case_own_lost_retry(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    MjtSysCopy copy;
    IMFSample *sample = NULL;
    char why[200];
    UINT32 i, generation, opens;
    HRESULT hr;
    int ok;

    mjt_log_begin(0);
    if (!mjt_async_own_setup(&env, report, "async.setup-own-lost-retry", image, &copy)) {
        return;
    }
    opens = env.Device.Opens;
    generation = env.Engine->Generation;

    env.Device.OpenHr = E_FAIL;
    hr = mjt_async_send_ex(&env, image, 1000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.own-lost-retry-first-fails",
             hr == S_OK && env.Device.Opens == opens + 1u && env.Engine->Open == 0 && env.Engine->OwnDevice == 1 &&
                 env.Engine->PoolOnRelease != NULL,
             "hr=0x%08lX attempts=%lu open=%d own=%d onRelease=%p", (unsigned long)hr,
             (unsigned long)env.Device.Opens, (int)env.Engine->Open, (int)env.Engine->OwnDevice,
             (void *)env.Engine->PoolOnRelease);
    MjtCheck(report, "async.own-lost-retry-first-quiet", mjt_async_no_event(&env, why, sizeof(why)),
             "%s (no need input after the failed reopen)", why);

    /* 等待期间客户硬送一帧：被拒，不触发重开（重试只由定时器发起）。 */
    hr = mjt_async_send_ex(&env, image, 1100, 1000, DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.own-lost-retry-refused", hr == MF_E_NOTACCEPTING && env.Device.Opens == opens + 1u,
             "hr=0x%08lX (want 0x%08lX) attempts=%lu (want %lu)", (unsigned long)hr,
             (unsigned long)MF_E_NOTACCEPTING, (unsigned long)env.Device.Opens, (unsigned long)(opens + 1u));

    /* 定时器再试两次（约 1 s、2 s），仍然失败：没有任何事件。 */
    ok = mjt_async_wait_count(&env.Device.Opens, opens + 3u, 3500u);
    MjtCheck(report, "async.own-lost-retry-timer",
             ok && env.Engine->Open == 0 && mjt_async_no_event(&env, why, sizeof(why)),
             "attempts=%lu (want %lu within 3500 ms) open=%d %s", (unsigned long)env.Device.Opens,
             (unsigned long)(opens + 3u), (int)env.Engine->Open, why);

    /* 设备回来：定时器的下一次重开成功并要输入，这一帧与后面两帧都解出。 */
    env.Device.OpenHr = S_OK;
    ok = mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why));
    for (i = 0u; ok && i < 3u; i++) {
        hr = mjt_async_send(&env, image, (LONGLONG)(2000 + (int)i * 1000), 1000);
        if (FAILED(hr)) {
            break;
        }
        if (!mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why))) {
            break;
        }
        hr = mjt_async_process_output(&env, &sample, NULL, NULL);
        if (FAILED(hr) || sample == NULL) {
            break;
        }
        IMFSample_Release(sample);
        sample = NULL;
        if (i < 2u && !mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why))) {
            break;
        }
    }
    MjtCheck(report, "async.own-lost-retry-after",
             ok && i == 3u && env.Device.Opens == opens + 4u && env.Engine->Open == 1 &&
                 env.Engine->Generation > generation && env.Engine->FreeSlots == 6u,
             "need input=%d, the %lu-th frame did not decode (%s), attempts=%lu (want %lu) generation=%lu (was %lu) "
             "free=%lu", ok, (unsigned long)i, why, (unsigned long)env.Device.Opens, (unsigned long)(opens + 4u),
             (unsigned long)env.Engine->Generation, (unsigned long)generation,
             (unsigned long)env.Engine->FreeSlots);
    MjtCheck(report, "async.own-lost-retry-failure-once",
             mjt_async_log_count("the own device could not be reopened") == 1u &&
                 mjt_async_log_count("own device reopened") == 1u &&
                 mjt_async_log_count(" ms and 4 attempt(s): pool ") == 1u,
             "the log holds %lu failure line(s), %lu reopened line(s) and %lu line(s) that record 4 attempts",
             (unsigned long)mjt_async_log_count("the own device could not be reopened"),
             (unsigned long)mjt_async_log_count("own device reopened"),
             (unsigned long)mjt_async_log_count(" ms and 4 attempt(s): pool "));
    MjtCheck(report, "async.own-lost-retry-no-meerror", mjt_async_log_count("MEError") == 0u,
             "the log holds %lu MEError line(s) while the device was away", (unsigned long)mjt_async_log_count("MEError"));
    mjt_async_teardown(&env);
}

/* ------------------------------------------------------------------------------------------------
 * 客户的设备管理器：客户交来另一份管理器之后恢复
 * ---------------------------------------------------------------------------------------------- */

/* 设备丢失、MEError 一次、停止要输入之后，客户在流化中交来另一份设备管理器（这是客户"换设备"的
 * 动作，也是流化中唯一放行的情形；同一份仍然被拒）：本轮标记清掉、设备与池按新管理器作废，重设输出
 * 类型（池建在新设备上）之后恢复要输入，客户不必再发 START_OF_STREAM，样本仍然交出。 */
static void
mjt_async_case_client_lost_new_manager(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    IMFMediaType *output = NULL;
    IMFDXGIDeviceManager *manager = NULL;
    IMFSample *sample = NULL;
    UINT32 resetToken = 0u;
    char why[200];
    HRESULT hr, status = S_OK;

    mjt_log_begin(0);
    if (!mjt_async_setup(&env, image, 6u, 0)) {
        MjtCheck(report, "async.setup-client-new-manager", 0, "the object could not be set up");
        return;
    }
    memset(&env.Device, 0, sizeof(env.Device));
    env.Device.TestHr = S_OK;
    env.Device.OpenHr = S_OK;
    env.Device.CapsHr = S_OK;
    env.Device.Caps.PresentMask = 0x1u;
    env.Device.Caps.Nv12Mask = 0x1u;
    env.Device.Caps.Configs = 1u;
    env.Device.CapsWidth = image->Width;
    env.Device.CapsHeight = image->Height;
    MjdSetTestDevice(env.Engine, &g_mjt_dev_device, &env.Device);
    if (FAILED(MjtDevDeviceOpen(&env.Device, env.Engine))) {
        MjtCheck(report, "async.client-new-manager-open", 0, "the mock device could not be opened");
        mjt_async_teardown(&env);
        return;
    }
    env.Engine->CapsValid = 1;
    MjtCheck(report, "async.client-new-manager-start", SUCCEEDED(mjt_async_start(&env)),
             "BEGIN_STREAMING/START_OF_STREAM failed");
    MjtCheck(report, "async.client-new-manager-first-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);

    /* 一帧设备丢失：MEError 一次，之后停止要输入。 */
    hr = mjt_async_send_ex(&env, image, 1000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.client-new-manager-lost", hr == S_OK, "ProcessInput hr=0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.client-new-manager-meerror",
             mjt_async_take(&env, MEError, &status, NULL, why, sizeof(why)) && status == DXGI_ERROR_DEVICE_REMOVED,
             "no MEError with the DXGI code (%s) status=0x%08lX", why, (unsigned long)status);
    MjtCheck(report, "async.client-new-manager-no-need", mjt_async_no_event(&env, why, sizeof(why)), "%s", why);

    /* 同一份管理器（这里还是"没有管理器"）在流化中重交：仍然被拒，标记也不清。 */
    hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_SET_D3D_MANAGER, 0u);
    MjtCheck(report, "async.client-new-manager-same-refused",
             hr == MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING,
             "the same manager in streaming returned 0x%08lX (want 0x%08lX)", (unsigned long)hr,
             (unsigned long)MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING);

    /* 客户交来另一份设备管理器。 */
    hr = MFCreateDXGIDeviceManager(&resetToken, &manager);
    MjtCheck(report, "async.client-new-manager-created", SUCCEEDED(hr) && manager != NULL, "hr=0x%08lX",
             (unsigned long)hr);
    hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)manager);
    MjtCheck(report, "async.client-new-manager-set", hr == S_OK,
             "SET_D3D_MANAGER with another manager returned 0x%08lX", (unsigned long)hr);
    MjtCheck(report, "async.client-new-manager-line",
             mjt_async_log_count("the client brought another device manager") == 1u,
             "the log holds %lu another-manager line(s)",
             (unsigned long)mjt_async_log_count("the client brought another device manager"));
    MjtCheck(report, "async.client-new-manager-no-need-yet", mjt_async_no_event(&env, why, sizeof(why)),
             "need input was sent before an output type was set again (%s)", why);

    /* 设备与池随旧管理器作废：重开（模拟设备）并重设输出类型，池建在新设备上。 */
    env.Device.Opens--;
    MjtCheck(report, "async.client-new-manager-reopen", SUCCEEDED(MjtDevDeviceOpen(&env.Device, env.Engine)),
             "the mock device could not be opened again");
    /* 重开之后引擎的读数被 MjdClose 清掉了：单测工具里 SetInputType 不建真实设备（没有管理器时
     * 直接返回），这里按模拟设备的读数填回来，与真实路径上 SetInputType 走 MjdCaps 等效。 */
    env.Engine->Caps.PresentMask = 0x1u;
    env.Engine->Caps.Nv12Mask = 0x1u;
    env.Engine->Caps.Configs = 1u;
    env.Engine->CapsWidth = image->Width;
    env.Engine->CapsHeight = image->Height;
    env.Engine->CapsValid = 1;
    hr = IMFTransform_GetOutputAvailableType(env.Mft, 0u, 0u, &output);
    if (SUCCEEDED(hr)) {
        hr = IMFTransform_SetOutputType(env.Mft, 0u, output, 0u);
    }
    MjtCheck(report, "async.client-new-manager-output", hr == S_OK && env.Engine->Slots == 6u,
             "SetOutputType hr=0x%08lX slots=%lu", (unsigned long)hr, (unsigned long)env.Engine->Slots);
    MjtCheck(report, "async.client-new-manager-need",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)),
             "no need input after the pool was rebuilt on the new device (%s)", why);

    /* 恢复之后仍然交出样本，整个过程中 MEError 只有一次。 */
    hr = mjt_async_frame(&env, image, 2000, 1000, &sample, why, sizeof(why));
    MjtCheck(report, "async.client-new-manager-frame", hr == S_OK && sample != NULL, "hr=0x%08lX %s",
             (unsigned long)hr, why);
    if (sample != NULL) IMFSample_Release(sample);
    sample = NULL;
    MjtCheck(report, "async.client-new-manager-one-error", mjt_async_log_count("met a lost DXGI device") == 1u,
             "the log holds %lu lost-device line(s)",
             (unsigned long)mjt_async_log_count("met a lost DXGI device"));
    if (output != NULL) IMFMediaType_Release(output);
    if (manager != NULL) IMFDXGIDeviceManager_Release(manager);
    mjt_async_teardown(&env);
}

/* 自建设备回来了、却不再给出当前输出（两类里的第二类）：恰好一个 MEError（状态
 * MF_E_UNSUPPORTED_D3D_TYPE），之后没有需要输入；客户重新设输入与输出类型、重新开始流化之后恢复
 * 要输入并交出样本。两条路各一例：重开之后读不出 MJPEG 4:2:0（noNv12 为 0），以及不再收 NV12
 * （noNv12 为 1，当前输出类型不再给出）。 */
static void
mjt_async_case_own_lost_output(MjtReport *report, int noNv12)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    MjtSysCopy copy;
    IMFMediaType *input = NULL, *output = NULL;
    IMFSample *sample = NULL;
    MediaEventType type = MEUnknown;
    const char *tag = noNv12 ? "nv12" : "mjpeg";
    char why[200];
    char name[80];
    UINT32 opens;
    HRESULT hr, status = S_OK;
    int ok;

    mjt_log_begin(0);
    snprintf(name, sizeof(name), "async.setup-own-output-%s", tag);
    if (!mjt_async_own_setup(&env, report, name, image, &copy)) {
        return;
    }
    opens = env.Device.Opens;
    if (noNv12) {
        /* 真实设备上池建好时 SetOutputType 会写下这三项；测试池没有纹理，这里按 NV12 写进去，让
         * "当前输出类型不再给出"这一条走得到。 */
        env.Engine->PoolFormat = DXGI_FORMAT_NV12;
        env.Device.Caps.PresentMask = 0x1u;
        env.Device.Caps.Nv12Mask = 0x0u;
        env.Device.Caps.Configs = 1u;
    } else {
        env.Device.Caps.PresentMask = 0x0u;
        env.Device.Caps.Nv12Mask = 0x0u;
        env.Device.Caps.Configs = 0u;
    }
    hr = mjt_async_send_ex(&env, image, 1000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    snprintf(name, sizeof(name), "async.own-lost-output-%s-s-ok", tag);
    MjtCheck(report, name, hr == S_OK, "ProcessInput hr=0x%08lX", (unsigned long)hr);

    /* 恰好一个 MEError，状态是 MF_E_UNSUPPORTED_D3D_TYPE；之后没有需要输入。 */
    ok = mjt_async_next_event(&env, &type, &status, NULL) == S_OK && type == MEError &&
         status == MF_E_UNSUPPORTED_D3D_TYPE;
    snprintf(name, sizeof(name), "async.own-lost-output-%s-meerror", tag);
    MjtCheck(report, name, ok, "the next event is type %lu status 0x%08lX (want MEError 0x%08lX)",
             (unsigned long)type, (unsigned long)status, (unsigned long)MF_E_UNSUPPORTED_D3D_TYPE);
    snprintf(name, sizeof(name), "async.own-lost-output-%s-no-need", tag);
    MjtCheck(report, name, mjt_async_no_event(&env, why, sizeof(why)),
             "an event is still queued after the MEError (%s)", why);
    snprintf(name, sizeof(name), "async.own-lost-output-%s-state", tag);
    MjtCheck(report, name,
             env.Device.Opens == opens + 1u && env.Engine->Open == 0 && env.Engine->OwnDevice == 1 &&
                 env.Engine->Slots == 0u && env.Engine->TestPoolSlots == 6u,
             "attempts=%lu open=%d own=%d slots=%lu test pool=%lu (want %lu, 0, 1, 0, 6)",
             (unsigned long)env.Device.Opens, (int)env.Engine->Open, (int)env.Engine->OwnDevice,
             (unsigned long)env.Engine->Slots, (unsigned long)env.Engine->TestPoolSlots,
             (unsigned long)(opens + 1u));
    snprintf(name, sizeof(name), "async.own-lost-output-%s-line", tag);
    ok = mjt_async_log_count("MEError hr=0xC00D6D76") == 1u && mjt_async_log_count("step=caps") == 1u &&
         mjt_async_log_count("the own device came back without the current output") == 1u;
    MjtCheck(report, name, ok,
             "the reason line holds MEError hr=0xC00D6D76 and step=caps (%lu such line(s))",
             (unsigned long)mjt_async_log_count("the own device came back without the current output"));

    /* 客户重新协商：设备回来了（要输入之前先重建自建设备）、重设输入与输出类型、再发
     * START_OF_STREAM。 */
    env.Device.CapsHr = S_OK;
    env.Device.Caps.PresentMask = 0x1u;
    env.Device.Caps.Nv12Mask = 0x1u;
    env.Device.Caps.Configs = 1u;
    ok = SUCCEEDED(MjtDevDeviceOpen(&env.Device, env.Engine));
    hr = MFCreateMediaType(&input);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(input, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(input, &MF_MT_SUBTYPE, &MFVideoFormat_MJPG);
    if (SUCCEEDED(hr)) {
        hr = IMFAttributes_SetUINT64((IMFAttributes *)input, &MF_MT_FRAME_SIZE,
                                     ((UINT64)image->Width << 32) | (UINT64)image->Height);
    }
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(input, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    if (SUCCEEDED(hr)) hr = IMFTransform_SetInputType(env.Mft, 0u, input, 0u);
    if (input != NULL) {
        IMFMediaType_Release(input);
        input = NULL;
    }
    if (SUCCEEDED(hr)) hr = IMFTransform_GetOutputAvailableType(env.Mft, 0u, 0u, &output);
    if (SUCCEEDED(hr)) hr = IMFTransform_SetOutputType(env.Mft, 0u, output, 0u);
    if (output != NULL) {
        IMFMediaType_Release(output);
        output = NULL;
    }
    if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
    snprintf(name, sizeof(name), "async.own-lost-output-%s-renegotiated", tag);
    MjtCheck(report, name, ok && SUCCEEDED(hr) && env.Engine->Slots == 6u,
             "the client negotiation gave hr=0x%08lX open=%d slots=%lu", (unsigned long)hr, (int)env.Engine->Open,
             (unsigned long)env.Engine->Slots);
    snprintf(name, sizeof(name), "async.own-lost-output-%s-need", tag);
    MjtCheck(report, name, mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);

    /* 恢复之后这一帧仍然解出并交出样本。 */
    hr = mjt_async_send(&env, image, 2000, 1000);
    if (SUCCEEDED(hr)) hr = mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why)) ? S_OK : E_FAIL;
    if (SUCCEEDED(hr)) hr = mjt_async_process_output(&env, &sample, NULL, NULL);
    snprintf(name, sizeof(name), "async.own-lost-output-%s-frame", tag);
    MjtCheck(report, name, hr == S_OK && sample != NULL, "hr=0x%08lX sample=%p (%s)", (unsigned long)hr,
             (void *)sample, why);
    if (sample != NULL) IMFSample_Release(sample);
    mjt_async_teardown(&env);
}

/* 重开走真实的重开路径（MjsReopenOwnDevice：逐个适配器建设备、读能力、按类型选），第 10 帧起模拟提交
 * 回 DXGI_ERROR_DEVICE_REMOVED（开发板实测的设备丢失码）。重开失败之后"一段时间没有事件、由定时器再试"
 * 与"恰好一个 MEError"二者恰有其一，引擎处于一致的状态（Open 为 0、OwnDevice 为 1、池参数与池的回收
 * 通知都在、ReopenTick 记着这一轮）。本机属于哪一类由本机适配器的读数决定（本机的硬件适配器都建得出
 * 设备、都不报 MJPEG 4:2:0），因此两类都判得过。设备还没有回来一类另外核对定时器在 1 s 之后再试了一次
 * （ReopenTick 变了）。 */
static void
mjt_async_case_own_lost_real_reopen(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    MJT_GEOM geom;
    MjtSysCopy copy;
    IMFSample *sample = NULL;
    MediaEventType type = MEUnknown;
    char why[200];
    UINT64 tick, tickAfter;
    ULONGLONG t0;
    UINT32 i;
    int waitClass = 0, got = 0;
    HRESULT hr, status = S_OK;

    mjt_log_begin(0);
    if (!mjt_async_own_setup(&env, report, "async.setup-own-real", image, &copy)) {
        return;
    }
    /* 重开改走真实的路径：模拟设备只管解码与提交的失败。 */
    MjdSetTestRealReopen(env.Engine, 1);
    /* 真实设备上池建好时 SetOutputType 会写下这三项；测试池没有纹理，这里按输出几何写进去，核对
     * 重开失败之后它们仍然在。 */
    memset(&geom, 0, sizeof(geom));
    if (MjtOutputGeometry(image->Width, image->Height, &MFVideoFormat_NV12, &geom)) {
        env.Engine->PoolFormat = DXGI_FORMAT_NV12;
        env.Engine->PoolWidth = geom.W2;
        env.Engine->PoolHeight = geom.H2;
    }

    /* 前 9 帧正常解出。 */
    for (i = 1u; i <= 9u; i++) {
        hr = mjt_async_send(&env, image, (LONGLONG)i * 1000, 1000);
        if (FAILED(hr) || !mjt_async_take(&env, METransformHaveOutput, NULL, NULL, why, sizeof(why))) {
            break;
        }
        hr = mjt_async_process_output(&env, &sample, NULL, NULL);
        if (FAILED(hr) || sample == NULL) {
            break;
        }
        IMFSample_Release(sample);
        sample = NULL;
        if (!mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why))) {
            break;
        }
    }
    MjtCheck(report, "async.own-lost-real-before", i == 10u, "the %lu-th frame did not decode (%s)",
             (unsigned long)i, why);

    /* 第 10 帧：真实的重开路径。 */
    tick = env.Engine->ReopenTick;
    hr = mjt_async_send_ex(&env, image, 10000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.own-lost-real-s-ok", hr == S_OK,
             "ProcessInput hr=0x%08lX (want S_OK: a lost device is not an error of the frame)", (unsigned long)hr);

    /* 重开失败之后恰有其一：没有事件（设备还没有回来，等定时器），或一个 MEError（设备回来了、不再给出
     * 当前输出）。MEError 在 ProcessInput 返回时已经入队，因此不等待。 */
    if (mjt_async_next_event_ex(&env, &type, &status, NULL, NULL, 0u) == S_OK) {
        if (type == MEError && status == MF_E_UNSUPPORTED_D3D_TYPE) {
            waitClass = 0;
            got = 1;
        }
    } else {
        waitClass = 1;
        got = 1;
    }
    MjtCheck(report, "async.own-lost-real-class", got,
             "the event after the lost frame is type %lu status 0x%08lX (want none or MEError 0x%08lX)",
             (unsigned long)type, (unsigned long)status, (unsigned long)MF_E_UNSUPPORTED_D3D_TYPE);
    MjtCheck(report, "async.own-lost-real-state",
             env.Engine->Open == 0 && env.Engine->OwnDevice == 1 && env.Engine->ReopenTick != 0u &&
                 env.Engine->ReopenTick != tick && env.Engine->TestPoolSlots == 6u &&
                 env.Engine->PoolFormat == DXGI_FORMAT_NV12 && env.Engine->PoolWidth == geom.W2 &&
                 env.Engine->PoolHeight == geom.H2 && env.Engine->PoolOnRelease != NULL,
             "open=%d own=%d tick=%llu (was %llu) test pool=%lu format=%d %lux%lu onRelease=%p",
             (int)env.Engine->Open, (int)env.Engine->OwnDevice, (unsigned long long)env.Engine->ReopenTick,
             (unsigned long long)tick, (unsigned long)env.Engine->TestPoolSlots, (int)env.Engine->PoolFormat,
             (unsigned long)env.Engine->PoolWidth, (unsigned long)env.Engine->PoolHeight,
             (void *)env.Engine->PoolOnRelease);
    /* 真实路径确实被调用：选适配器写出的那一行（本机的硬件适配器都不报 MJPEG 4:2:0）。 */
    MjtCheck(report, "async.own-lost-real-log",
             mjt_async_log_count("no adapter reports an MJPEG decode profile") >= 1u ||
                 mjt_async_log_count("MjsOpenOwnDevice") >= 1u,
             "the log holds no MjsPickAdapter or MjsOpenOwnDevice line: the real path was not taken (%lu "
             "MjsOpenOwnDevice line(s))",
             (unsigned long)mjt_async_log_count("MjsOpenOwnDevice"));
    MjtCheck(report, "async.own-lost-real-lost-line", mjt_async_log_count("the own device was lost") == 1u,
             "the log holds %lu lost line(s)", (unsigned long)mjt_async_log_count("the own device was lost"));

    if (waitClass) {
        /* 设备还没有回来：不报 MEError；定时器隔 1 s 再试一次真实的重开（ReopenTick 变了）。真实的重开要
         * 逐个适配器建设备，本机能耗时 1 s 左右，因此等的期限放宽到 4 s。 */
        MjtCheck(report, "async.own-lost-real-no-meerror", mjt_async_log_count("MEError") == 0u,
                 "the log holds %lu MEError line(s) while the device is not back yet",
                 (unsigned long)mjt_async_log_count("MEError"));
        /* 失败的一步是选适配器：原因行写 `step=select`（不写这一步时报的是外层的建设备）。 */
        MjtCheck(report, "async.own-lost-real-select-step",
                 mjt_async_log_count("the own device could not be reopened (step=select") == 1u,
                 "the log holds %lu select failure line(s), the failing step must be named",
                 (unsigned long)mjt_async_log_count("the own device could not be reopened (step=select"));
        tickAfter = env.Engine->ReopenTick;
        t0 = GetTickCount64();
        while (*(volatile UINT64 *)&env.Engine->ReopenTick == tickAfter && GetTickCount64() - t0 < 4000u) {
            Sleep(20);
        }
        MjtCheck(report, "async.own-lost-real-retried", env.Engine->ReopenTick != tickAfter,
                 "tick=%llu (want a new attempt by the timer after %llu)",
                 (unsigned long long)env.Engine->ReopenTick, (unsigned long long)tickAfter);
    } else {
        /* 设备回来了、不再给出当前输出：报过 MEError 之后没有需要输入，等客户重新协商。 */
        MjtCheck(report, "async.own-lost-real-no-need", mjt_async_no_event(&env, why, sizeof(why)),
                 "an event is still queued after the MEError (%s)", why);
        MjtCheck(report, "async.own-lost-real-output-line",
                 mjt_async_log_count("the own device came back without the current output") == 1u,
                 "the log holds %lu output-changed line(s)",
                 (unsigned long)mjt_async_log_count("the own device came back without the current output"));
        /* 这一类的失败也在选适配器一步（建出了设备却都不报 MJPEG）：原因行写 `step=select`。 */
        MjtCheck(report, "async.own-lost-real-select-step",
                 mjt_async_log_count("the own device came back without the current output (step=select") == 1u,
                 "the log holds %lu output-changed line(s) that name the adapter selection as the failing "
                 "step", (unsigned long)mjt_async_log_count("the own device came back without the current "
                                                             "output (step=select"));
    }
    mjt_async_teardown(&env);
}

/* 重开走到"选适配器"一步失败的两条路（都属于"设备还没有回来"）：这一轮的重开读数表由行级注入给出
 * （MjdSetTestAdapters），选适配器、分类与失败的一步走的仍是真实的那一段代码——
 * - 没有候选（`withDevice` 为 0）：只有开发板实测的虚拟显示器适配器（`type=0x342`，按类型排除），
 *   设备重启期间本 GPU 不在枚举里；
 * - 候选建不出设备（`withDevice` 为 1）：本 GPU 在枚举里（`type=0x10b`，重启之后的 LUID），建设备回
 *   开发板实测的设备失效码 `0x887A0005`。
 * 两条的期望相同：这一帧丢弃、之后不要输入、没有 `MEError`，引擎回到"关着"的一致状态（`Open` 为 0、
 * `OwnDevice` 仍为 1、池的回收通知还在）；原因行写出真正失败的一步（`step=select`，不是外层的
 * `open`），同一原因只写一行；客户硬送的帧被拒、不触发重开，1 秒之后定时器再试一次。关闭时还没有
 * 回来：关闭的一行与汇总行写出试了几次，关闭之后不再试。 */
static void
mjt_async_case_own_lost_select(MjtReport *report, const char *tag, int withDevice)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    MJD_TEST_ADAPTERS inject;
    MJD_ADAPTER rows[2];
    MjtSysCopy copy;
    IMFAsyncCallback *onRelease;
    char name[80], why[200], line[120];
    UINT64 tick;
    UINT32 calls;
    HRESULT hr;
    int ok;

    memset(rows, 0, sizeof(rows));
    /* 开发板实测：虚拟显示器（间接显示设备）是序号 0，type=0x342，luid=0:00CA3B68。 */
    rows[0].Index = 0u;
    rows[0].Luid.HighPart = 0u;
    rows[0].Luid.LowPart = 0x00CA3B68u;
    rows[0].Report = 1;
    rows[0].Nv12 = 1;
    rows[0].TypeOk = 1;
    rows[0].TypeBits = 0x342u;
    rows[0].ProbeHr = E_ABORT;   /* 按类型排除：不建设备 */
    memset(&inject, 0, sizeof(inject));
    inject.Rows = rows;
    inject.Count = 1u;
    if (withDevice) {
        /* 本 GPU 在枚举里（type=0x10b，重启之后的 luid=0:00CCFCCA），建设备回开发板实测的设备失效码。 */
        rows[1].Index = 1u;
        rows[1].Luid.HighPart = 0u;
        rows[1].Luid.LowPart = 0x00CCFCCAu;
        rows[1].Report = 0;
        rows[1].Nv12 = 0;
        rows[1].TypeOk = 1;
        rows[1].TypeBits = 0x10bu;
        rows[1].ProbeHr = DXGI_ERROR_DEVICE_REMOVED;
        inject.Count = 2u;
    }

    mjt_log_begin(0);
    snprintf(name, sizeof(name), "async.setup-own-select-%s", tag);
    if (!mjt_async_own_setup(&env, report, name, image, &copy)) {
        return;
    }
    onRelease = env.Engine->PoolOnRelease;
    MjdSetTestRealReopen(env.Engine, 1);
    MjdSetTestAdapters(env.Engine, &inject);
    tick = env.Engine->ReopenTick;   /* 0：还没有试过 */

    /* 第 10 帧起设备丢失：重开走真实路径，选适配器一步失败。这一帧丢弃，之后不要输入。 */
    hr = mjt_async_send_ex(&env, image, 10000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    snprintf(name, sizeof(name), "async.own-lost-select-%s-s-ok", tag);
    MjtCheck(report, name, hr == S_OK,
             "ProcessInput hr=0x%08lX (want S_OK: a lost device is not an error of the frame)",
             (unsigned long)hr);
    snprintf(name, sizeof(name), "async.own-lost-select-%s-state", tag);
    MjtCheck(report, name,
             inject.Calls == 1u && env.Engine->Open == 0 && env.Engine->OwnDevice == 1 &&
                 env.Engine->Slots == 0u && env.Engine->ReopenTick != 0u && env.Engine->ReopenTick != tick,
             "the injected readings were used %lu time(s) (want 1), open=%d own=%d slots=%lu tick=%llu "
             "(was %llu)", (unsigned long)inject.Calls, (int)env.Engine->Open, (int)env.Engine->OwnDevice,
             (unsigned long)env.Engine->Slots, (unsigned long long)env.Engine->ReopenTick,
             (unsigned long long)tick);
    snprintf(name, sizeof(name), "async.own-lost-select-%s-pool-kept", tag);
    MjtCheck(report, name, env.Engine->PoolOnRelease == onRelease,
             "the pool release notification is %p, it was %p", (void *)env.Engine->PoolOnRelease,
             (void *)onRelease);
    /* 失败的一步是选适配器：原因行按 ReopenStep 写出 `step=select`。外层 hr 是选适配器一步的
     * MF_E_INVALIDMEDIATYPE（0xC00D36B4）——写成 `step=open` 时这一条不过。 */
    snprintf(name, sizeof(name), "async.own-lost-select-%s-line", tag);
    MjtCheck(report, name,
             mjt_async_log_count("the own device could not be reopened (step=select, hr=0xC00D36B4") == 1u,
             "the log holds %lu line(s) `the own device could not be reopened (step=select, hr=0xC00D36B4)` "
             "(want 1: the failing step is the adapter selection)",
             (unsigned long)mjt_async_log_count("the own device could not be reopened (step=select"));
    snprintf(name, sizeof(name), "async.own-lost-select-%s-no-meerror", tag);
    MjtCheck(report, name, mjt_async_log_count("MEError") == 0u,
             "the log holds %lu MEError line(s): the device is not back yet, so nothing is reported to the "
             "client", (unsigned long)mjt_async_log_count("MEError"));
    snprintf(name, sizeof(name), "async.own-lost-select-%s-quiet", tag);
    MjtCheck(report, name, mjt_async_no_event(&env, why, sizeof(why)),
             "%s (no need input and no output while the own device is away)", why);

    /* 等待期间客户硬送一帧：被拒，不触发重开（注入的读数表没有被再用一次）。 */
    hr = mjt_async_send_ex(&env, image, 11000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    snprintf(name, sizeof(name), "async.own-lost-select-%s-refused", tag);
    MjtCheck(report, name, hr == MF_E_NOTACCEPTING && inject.Calls == 1u,
             "ProcessInput hr=0x%08lX (want 0x%08lX), the injected readings were used %lu time(s) (want 1: the "
             "retry belongs to the timer)", (unsigned long)hr, (unsigned long)MF_E_NOTACCEPTING,
             (unsigned long)inject.Calls);

    /* 1 秒之后定时器再试一次，选适配器仍然失败（设备还没有回来），仍然没有事件。 */
    ok = mjt_async_wait_count(&inject.Calls, 2u, 2500u);
    snprintf(name, sizeof(name), "async.own-lost-select-%s-retried", tag);
    MjtCheck(report, name, ok && env.Engine->Open == 0 && mjt_async_no_event(&env, why, sizeof(why)),
             "the injected readings were used %lu time(s) (want 2 within 2500 ms: a new attempt by the timer), "
             "open=%d %s", (unsigned long)inject.Calls, (int)env.Engine->Open, why);
    snprintf(name, sizeof(name), "async.own-lost-select-%s-failure-once", tag);
    MjtCheck(report, name, mjt_async_log_count("the own device could not be reopened") == 1u,
             "the log holds %lu reopen failure line(s) (want 1: only the first attempt writes the line)",
             (unsigned long)mjt_async_log_count("the own device could not be reopened"));
    mjt_async_teardown(&env);
    /* 关闭时设备还没有回来：关闭的一行写出试了几次，汇总行的次数与之相同；关闭之后定时器不再试。 */
    calls = inject.Calls;
    snprintf(line, sizeof(line), "ms and %lu reopen attempt(s): the wait ends with the shutdown",
             (unsigned long)calls);
    snprintf(name, sizeof(name), "async.own-lost-select-%s-shutdown-line", tag);
    MjtCheck(report, name, mjt_async_log_count(line) == 1u, "the log holds %lu line(s) `%s`",
             (unsigned long)mjt_async_log_count(line), line);
    snprintf(line, sizeof(line), "count: MjdReopenOwnDevice reopen-failed x%lu", (unsigned long)calls);
    snprintf(name, sizeof(name), "async.own-lost-select-%s-attempt-count", tag);
    MjtCheck(report, name, calls >= 2u && mjt_async_log_count(line) == 1u,
             "the summary holds %lu line(s) `%s` (%lu attempt(s), want 2 or more)",
             (unsigned long)mjt_async_log_count(line), line, (unsigned long)calls);
    Sleep(MJD_REOPEN_INTERVAL_MS + 300u);
    snprintf(name, sizeof(name), "async.own-lost-select-%s-stopped", tag);
    MjtCheck(report, name, inject.Calls == calls,
             "the injected readings were used %lu time(s) after the shutdown (was %lu): the timer still runs",
             (unsigned long)inject.Calls, (unsigned long)calls);
}

/* 开发板实测的一轮原样输入（整卡重启 ACPI\RKCP3005\0 落在解码中途）：第 10 帧的提交回 0x887A0005，
 * 当场的重开在选适配器一步失败——DXGI 一个硬件适配器都列不出来（`no-hardware-adapter`，外层
 * hr=0xC00D36B4，step=select）；约 0.7 s 之后本 GPU 带着新的 LUID 回到枚举里。序号与 LUID 取开发板
 * 实测的同一轮适配器表：重启前本 GPU 是序号 1、luid=0:02C1F16C（序号 0 是虚拟显示器），重启后虚拟显示器
 * 还没有回来，本 GPU 是序号 0、luid=0:02C3EA1C。期望：等待期间没有需要输入、没有 MEError、不再丢帧；
 * 定时器在 1 s 之后重开成功（注入表用了 2 次），重开行写新的序号与 LUID、等了多久、试了 2 次，随后要
 * 输入、下一帧仍然解出；整轮只丢判出丢失的那 1 帧。 */
static void
mjt_async_case_own_lost_comeback(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    MJD_TEST_ADAPTERS inject;
    MJD_ADAPTER back[1];
    MjtSysCopy copy;
    IMFSample *sample = NULL;
    char why[200];
    ULONGLONG first, now;
    HRESULT hr;
    int ok;

    memset(back, 0, sizeof(back));
    back[0].Index = 0u;
    back[0].Luid.HighPart = 0;
    back[0].Luid.LowPart = 0x02C3EA1Cu;
    back[0].Report = 1;
    back[0].Nv12 = 1;
    back[0].TypeOk = 1;
    back[0].TypeBits = 0x10bu;
    back[0].ProbeHr = S_OK;
    memset(&inject, 0, sizeof(inject));
    inject.Rows = back;
    inject.Count = 0u;   /* 设备重启期间：一个硬件适配器都列不出来 */

    mjt_log_begin(0);
    if (!mjt_async_own_setup(&env, report, "async.setup-own-comeback", image, &copy)) {
        return;
    }
    /* 重启之前的自建设备：序号 1、luid=0:02C1F16C。 */
    env.Engine->OwnAdapter = 1u;
    env.Engine->Luid.HighPart = 0;
    env.Engine->Luid.LowPart = 0x02C1F16Cu;
    MjdSetTestRealReopen(env.Engine, 1);
    MjdSetTestAdapters(env.Engine, &inject);

    first = GetTickCount64();
    hr = mjt_async_send_ex(&env, image, 10000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    MjtCheck(report, "async.own-comeback-s-ok", hr == S_OK,
             "ProcessInput hr=0x%08lX (want S_OK: a lost device is not an error of the frame)", (unsigned long)hr);
    MjtCheck(report, "async.own-comeback-first-attempt",
             inject.Calls == 1u && env.Engine->Open == 0 && env.Engine->OwnDevice == 1 &&
                 mjt_async_log_count("(adapter 1, luid=0-46264684, hr=0x887A0005") == 1u &&
                 mjt_async_log_count("no hardware DXGI adapter is enumerated") == 1u &&
                 mjt_async_log_count("the own device could not be reopened (step=select, hr=0xC00D36B4") == 1u,
             "readings used %lu time(s) open=%d own=%d; lost line %lu, no-hardware-adapter line %lu, "
             "step=select line %lu (want 1, 0, 1; 1, 1, 1)", (unsigned long)inject.Calls, (int)env.Engine->Open,
             (int)env.Engine->OwnDevice, (unsigned long)mjt_async_log_count("(adapter 1, luid=0-46264684, hr=0x887A0005"),
             (unsigned long)mjt_async_log_count("no hardware DXGI adapter is enumerated"),
             (unsigned long)mjt_async_log_count("the own device could not be reopened (step=select, hr=0xC00D36B4"));
    MjtCheck(report, "async.own-comeback-quiet", mjt_async_quiet(&env, 300u, why, sizeof(why)), "%s", why);

    /* 约 0.7 s：本 GPU 带着新的 LUID 回到枚举里。定时器线程也读这张表，换表时持引擎锁。 */
    while (GetTickCount64() - first < 700u) {
        Sleep(10);
    }
    EnterCriticalSection(&env.Engine->Lock);
    inject.Count = 1u;
    LeaveCriticalSection(&env.Engine->Lock);

    /* 定时器在 1 s 之后重开成功，不等客户送帧就要输入。 */
    ok = mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why));
    now = GetTickCount64();
    MjtCheck(report, "async.own-comeback-reopened",
             ok && inject.Calls == 2u && env.Engine->Open == 1 && env.Engine->OwnDevice == 1 &&
                 env.Engine->OwnAdapter == 0u && env.Engine->Luid.LowPart == 0x02C3EA1Cu &&
                 env.Engine->Slots == 6u && now - first >= 900u,
             "need input=%d (%s) readings used %lu time(s) open=%d adapter=%lu luid low=0x%08lX slots=%lu after "
             "%llu ms", ok, ok ? "" : why, (unsigned long)inject.Calls, (int)env.Engine->Open,
             (unsigned long)env.Engine->OwnAdapter, (unsigned long)env.Engine->Luid.LowPart,
             (unsigned long)env.Engine->Slots, (unsigned long long)(now - first));
    MjtCheck(report, "async.own-comeback-line",
             mjt_async_log_count("own device reopened on adapter 0 (luid=0-46393884, render) after ") == 1u &&
                 mjt_async_log_count(" ms and 2 attempt(s): pool ") == 1u,
             "the reopened line does not name adapter 0, luid=0-46393884 and the 2 attempts (%lu, %lu line(s))",
             (unsigned long)mjt_async_log_count("own device reopened on adapter 0 (luid=0-46393884, render)"),
             (unsigned long)mjt_async_log_count(" ms and 2 attempt(s): pool "));

    hr = mjt_async_frame(&env, image, 11000, 1000, &sample, why, sizeof(why));
    MjtCheck(report, "async.own-comeback-frame", hr == S_OK && sample != NULL, "ProcessOutput hr=0x%08lX %s",
             (unsigned long)hr, why);
    if (sample != NULL) {
        IMFSample_Release(sample);
    }
    MjtCheck(report, "async.own-comeback-need-after",
             mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why)), "%s", why);
    MjtCheck(report, "async.own-comeback-no-meerror", mjt_async_log_count("MEError") == 0u,
             "the log holds %lu MEError line(s)", (unsigned long)mjt_async_log_count("MEError"));
    mjt_async_teardown(&env);
    MjtCheck(report, "async.own-comeback-one-drop",
             mjt_async_log_count("summary: frames_in=2 decoded=1 dropped=1 ") == 1u,
             "the summary does not read frames_in=2 decoded=1 dropped=1 (%lu such line(s))",
             (unsigned long)mjt_async_log_count("summary: frames_in=2 decoded=1 dropped=1 "));
}

/* 等自建设备回来期间客户清空并重新开始流化（例如拖动进度）：FLUSH 与 START_OF_STREAM 都不取消等待，也
 * 不发需要输入、不当场重开（设备与池都没有，重试归定时器）；设备回来之后定时器重开成功，恰好发一个需要
 * 输入，下一帧仍然解出。 */
static void
mjt_async_case_own_lost_wait_restart(MjtReport *report)
{
    MjtAsyncEnv env;
    const VDVJ_IMAGE *image = &k_vdvj_decode[0];
    MjtSysCopy copy;
    IMFSample *sample = NULL;
    char why[200];
    UINT32 opens;
    HRESULT hr;
    int ok;

    mjt_log_begin(0);
    if (!mjt_async_own_setup(&env, report, "async.setup-own-wait-restart", image, &copy)) {
        return;
    }
    opens = env.Device.Opens;
    env.Device.OpenHr = DXGI_ERROR_DEVICE_REMOVED;
    hr = mjt_async_send_ex(&env, image, 1000, 1000, DXGI_ERROR_DEVICE_REMOVED);
    if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_COMMAND_FLUSH, 0u);
    if (SUCCEEDED(hr)) hr = IMFTransform_ProcessMessage(env.Mft, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0u);
    MjtCheck(report, "async.own-wait-restart-messages",
             hr == S_OK && env.Device.Opens == opens + 1u && mjt_async_no_event(&env, why, sizeof(why)),
             "hr=0x%08lX attempts=%lu (want %lu: START_OF_STREAM does not retry while the timer waits) %s",
             (unsigned long)hr, (unsigned long)env.Device.Opens, (unsigned long)(opens + 1u), why);

    env.Device.OpenHr = S_OK;
    ok = mjt_async_take(&env, METransformNeedInput, NULL, NULL, why, sizeof(why));
    MjtCheck(report, "async.own-wait-restart-need", ok && env.Device.Opens == opens + 2u && env.Engine->Open == 1,
             "need input=%d (%s) attempts=%lu (want %lu) open=%d", ok, ok ? "" : why,
             (unsigned long)env.Device.Opens, (unsigned long)(opens + 2u), (int)env.Engine->Open);
    MjtCheck(report, "async.own-wait-restart-one-need", mjt_async_no_event(&env, why, sizeof(why)),
             "%s (want exactly one need input)", why);
    hr = mjt_async_frame(&env, image, 2000, 1000, &sample, why, sizeof(why));
    MjtCheck(report, "async.own-wait-restart-frame", hr == S_OK && sample != NULL, "ProcessOutput hr=0x%08lX %s",
             (unsigned long)hr, why);
    if (sample != NULL) {
        IMFSample_Release(sample);
    }
    mjt_async_teardown(&env);
}

unsigned long
MjtAsyncRun(MjtReport *report)
{
    unsigned long failures_before = report->failures;

    mjt_async_case_basic(report);
    mjt_async_case_before_start(report);
    mjt_async_case_extra_input(report);
    mjt_async_case_extra_output(report);
    mjt_async_case_drop(report);
    mjt_async_case_size_change(report, 0);
    mjt_async_case_size_change(report, 1);
    mjt_async_case_eos_format(report);
    mjt_async_case_yuy2(report);
    mjt_async_case_backpressure(report);
    mjt_async_case_flush(report);
    mjt_async_case_marker(report);
    mjt_async_case_shutdown(report);
    mjt_async_case_shutdown_status(report);
    mjt_async_case_own_device_lost(report);
    mjt_async_case_client_device_lost(report);
    mjt_async_case_client_lost_efail(report);
    mjt_async_case_own_lost_caps_changed(report);
    mjt_async_case_own_lost_pool_failed(report);
    mjt_async_case_own_lost_retry(report);
    mjt_async_case_own_lost_real_reopen(report);
    mjt_async_case_own_lost_select(report, "nocand", 0);
    mjt_async_case_own_lost_select(report, "nobuild", 1);
    mjt_async_case_own_lost_comeback(report);
    mjt_async_case_own_lost_wait_restart(report);
    mjt_async_case_own_lost_output(report, 0);
    mjt_async_case_own_lost_output(report, 1);
    mjt_async_case_client_lost_new_manager(report);
    mjt_async_case_device_change(report, S_OK, 1u);
    mjt_async_case_device_change(report, E_FAIL, 1u);
    mjt_async_case_device_change(report, E_FAIL, 2u);
    mjt_async_case_null_status(report);
    mjt_async_case_recycle(report);
    mjt_async_case_fresh_sample(report);
    return report->failures - failures_before;
}

#endif /* MJPGTEST_ASYNC_H */

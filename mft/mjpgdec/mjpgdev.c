/*
 * mjpgdev.c：D3D11 解码引擎的实现（接口与调用次序见 mjpgdev.h）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 三块内容：
 * - 设备：从设备管理器取句柄，取 ID3D11Device、ID3D11VideoDevice、立即上下文、ID3D11VideoContext，
 *   打开多线程保护；每帧用 TestDevice 看设备是否换过，换了按说明页的次序重建。
 * - 解码器与输出纹理池：解码器按 (profile, 宽, 高, 输出格式) 建；纹理数组的每层一个 DXGI 媒体
 *   缓冲。每次交出时用 MFCreateTrackedSample 新建一个样本、AddBuffer 装上该层的缓冲、经
 *   IMFTrackedSample::SetAllocator 装跟踪，槽把缓冲的引用转给样本；下游放掉样本与缓冲的全部引用时
 *   回调从样本取回第 0 个缓冲，核对是本池纹理的本层才放回槽里，再把槽标成空闲，样本随即删除。
 *   下游取下了缓冲或换上了别的缓冲时槽空着，下次取槽时按该层重建一个缓冲。样本不复用，上一帧的
 *   时间、时长与下游写上的属性因此不会带到下一帧（IMFSample 没有清除时间的方法 [SDK: um/mfobjects.h]）。
 * - 一帧：DecoderBeginFrame、取并填四类缓冲、SubmitDecoderBuffers、DecoderEndFrame；设备换过、池
 *   重建时这一帧从新池重新取槽。
 *
 * 没有设备管理器时的自建设备与系统内存输出在 mjpgsys.c：它自己建一个设备与设备管理器，之后复用
 * 本文件的引擎；暂存纹理与自建标志也在本文件的 mjd_close 里放掉。
 *
 * 锁分两层，次序固定为 MFT 对象锁 → 引擎锁：
 * - MFT 对象锁由 mjpgdec.c 持有，引擎的公开函数都在它之下被调用（MjdSampleGone 在回调里也调）。
 * - 引擎锁保护槽位簿记、解码调用、池与设备；解码、建池与关设备都在它里面完成。
 * - 样本回收回调在 Media Foundation 的工作队列线程上到达：在锁外读出取回缓冲的纹理与层号，再取
 *   引擎锁比对、把缓冲放回该槽并标成空闲，不调 D3D11。池里闲着的只有缓冲，池销毁时直接放掉；池销毁时还在外面的样本归还时，回调
 *   按池代号认出旧池，只放掉缓冲。
 * - 回调到达时引擎必须有效：已交出的样本持有分配器（SetAllocator 加一次引用，持有到回调结束），
 *   分配器持有客户端通知；经 mjpgdec.c 用时客户端通知就是 MFT 对象（嵌在其中的引擎随之存活）。
 *   单测自建的引擎没有这一层，由单测在放掉引擎之前等回调结束。
 *
 * 模拟接口（单测）：MjdSetTestCalls 把解码调用面换成模拟实现，MjdSetTestFactory 把建解码器换成
 * 模拟工厂，MjdSetTestDevice 把设备更换与能力读数换成模拟设备。前两条路径在 mjd_begin、mjd_get、
 * mjd_release、mjd_submit、mjd_end、mjd_decoder_drop 六个函数里分岔，其余代码同一份。
 */
#include "mjpgdev.h"

#include <stddef.h>
#include <string.h>

/* ID3D10Multithread 的 IID 与 SDK um\d3d10.h 的 DEFINE_GUID 同值，本地固化：本模块只链 d3d11.lib
 * 与 dxgi.lib，这一项不必把 d3d10.lib 加进库表。 */
static const GUID MjdIidMultithread = {
    0x9b7e4e00u, 0x342cu, 0x4106u, {0xa1u, 0x9fu, 0x4fu, 0x27u, 0x04u, 0xf6u, 0x89u, 0xf0u}
};

/* 三个解码 profile 的下标与名字：MjpProfile 只回这三个，下标按掩码的位序。 */
static int
mjd_profile_index(const GUID *profile)
{
    if (IsEqualGUID(profile, &MjpProfile422)) {
        return 1;
    }
    if (IsEqualGUID(profile, &MjpProfile444)) {
        return 2;
    }
    return 0;
}

static const char *
mjd_profile_name(int index)
{
    switch (index) {
    case 1:
        return "MJPEG_VLD_422";
    case 2:
        return "MJPEG_VLD_444";
    default:
        return "MJPEG_VLD_420";
    }
}

/* ------------------------------------------------------------------------------------------------
 * 分配器与每槽状态：跟踪样本归还
 * ---------------------------------------------------------------------------------------------- */

/* 每个输出纹理池一份的 IMFTrackedSample 分配器。Client 是池的客户端通知：mjpgdec.c 传 MFT 对象
 * 内嵌的回调（异步处理据此再发需要输入），单测可以传 NULL 或自己的计数回调。建池时定、之后不变，
 * 因此读它不需要锁；分配器放掉最后一次引用时一并放掉 Client。 */
typedef struct MJD_ALLOCATOR {
    IMFAsyncCallback   Iface;
    LONG               Refs;
    IMFAsyncCallback  *Client;
} MJD_ALLOCATOR;

/* 每槽一份的状态对象，交给 IMFTrackedSample::SetAllocator 作 state，回调经
 * IMFAsyncResult::GetState 取回。只实现 IUnknown：Media Foundation 只把它原样传回。SetAllocator
 * 对 state 与回调各加一次引用，持有到回调结束（电脑实测 mfplat）。Engine 在建池时填、之后不变；
 * 回调到达时引擎仍有效的理由见文件头"锁"一段的最后一条。 */
typedef struct MJD_SLOT_STATE {
    IUnknown        Iface;
    LONG            Refs;
    MJD_ALLOCATOR  *Owner;
    struct MJD     *Engine;
    UINT32          Slot;
    UINT32          Generation;
} MJD_SLOT_STATE;

static ULONG mjd_alloc_addref(MJD_ALLOCATOR *a);
static ULONG mjd_alloc_release(MJD_ALLOCATOR *a);
static ULONG mjd_state_addref(MJD_SLOT_STATE *s);
static ULONG mjd_state_release(MJD_SLOT_STATE *s);

/* 回调取回的缓冲是哪一层：在引擎锁外读出，锁里由 mjd_buffer_back 与该槽比对。GetResource 加的引用
 * 当场放掉，Resource 只用来与池的纹理比地址、不经它调用（相等时纹理由池持有，仍然有效）。 */
typedef struct MJD_BUFFER_ID {
    HRESULT     DxgiHr;       /* QueryInterface(IID_IMFDXGIBuffer) */
    HRESULT     ResourceHr;   /* IMFDXGIBuffer::GetResource(IID_ID3D11Texture2D) */
    HRESULT     IndexHr;      /* IMFDXGIBuffer::GetSubresourceIndex */
    const void *Resource;
    UINT        Index;
} MJD_BUFFER_ID;

static void mjd_buffer_id(IMFMediaBuffer *buffer, MJD_BUFFER_ID *id);
static void mjd_buffer_back(MJD *d, UINT32 slot, UINT32 generation, IMFMediaBuffer **buffer,
                            const MJD_BUFFER_ID *id);   /* 见"交出与归还"一节 */

static HRESULT STDMETHODCALLTYPE MjdAllocQueryInterface(IMFAsyncCallback *This, REFIID riid, void **ppv)
{
    MJD_ALLOCATOR *a = CONTAINING_RECORD(This, MJD_ALLOCATOR, Iface);

    if (ppv == NULL) {
        return E_POINTER;
    }
    *ppv = NULL;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IMFAsyncCallback)) {
        *ppv = &a->Iface;
        (void)mjd_alloc_addref(a);
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE MjdAllocAddRef(IMFAsyncCallback *This)
{
    return mjd_alloc_addref(CONTAINING_RECORD(This, MJD_ALLOCATOR, Iface));
}

static ULONG STDMETHODCALLTYPE MjdAllocRelease(IMFAsyncCallback *This)
{
    return mjd_alloc_release(CONTAINING_RECORD(This, MJD_ALLOCATOR, Iface));
}

/* 本分配器不需要标志与队列：Media Foundation 的解释是"缺省"。 */
static HRESULT STDMETHODCALLTYPE MjdAllocGetParameters(IMFAsyncCallback *This, DWORD *flags, DWORD *queue)
{
    (void)This;
    (void)flags;
    (void)queue;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE MjdAllocInvoke(IMFAsyncCallback *This, IMFAsyncResult *result)
{
    MJD_ALLOCATOR *a = CONTAINING_RECORD(This, MJD_ALLOCATOR, Iface);
    IUnknown *state = NULL;
    IUnknown *object = NULL;
    IMFSample *sample = NULL;
    IMFMediaBuffer *buffer = NULL;
    MJD_BUFFER_ID id;
    MJD_SLOT_STATE *slot;
    MJD *engine;
    IMFAsyncCallback *client = NULL;
    HRESULT hr;

    (void)mjd_alloc_addref(a);
    hr = IMFAsyncResult_GetState(result, &state);
    if (FAILED(hr) || state == NULL) {
        (void)mjd_alloc_release(a);
        return S_OK;
    }
    slot = (MJD_SLOT_STATE *)state;   /* 交出去的 state 只有这一种，Iface 是首成员 */

    /* 回调的对象是归还的样本本身（GetObject 加过引用）。回调只在样本与它此刻装着的缓冲都没有外部
     * 引用时到达，且只到达一次（电脑实测 mfplat：池另持缓冲的引用时放掉样本不回调）。所以槽在样本
     * 交出期间不持缓冲；这里从样本取回第 0 个缓冲，再放掉样本，样本随即删除，不复用。
     * 下游可能在放掉样本之前改过缓冲表，电脑实测 mfplat 三种情形回调都到达：RemoveAllBuffers 后
     * 样本里没有缓冲；RemoveAllBuffers 再 AddBuffer 后取回的是下游的缓冲；RemoveBufferByIndex 取下
     * 本池缓冲而自己留着时，放掉样本即回调、样本里没有缓冲。取回的缓冲因此要核对是不是本层的。 */
    if (SUCCEEDED(IMFAsyncResult_GetObject(result, &object)) && object != NULL) {
        (void)IUnknown_QueryInterface(object, &IID_IMFSample, (void **)&sample);
        IUnknown_Release(object);
    }
    if (sample != NULL) {
        (void)IMFSample_GetBufferByIndex(sample, 0u, &buffer);
        IMFSample_Release(sample);
        sample = NULL;
    }
    mjd_buffer_id(buffer, &id);

    /* 回调在工作队列线程上到达：只在引擎锁里比对、放回缓冲、把该槽标成空闲并计数，不调 D3D11。 */
    engine = slot->Engine;
    EnterCriticalSection(&engine->Lock);
    mjd_buffer_back(engine, slot->Slot, slot->Generation, &buffer, &id);
    client = a->Client;
    if (client != NULL) {
        (void)IMFAsyncCallback_AddRef(client);
    }
    LeaveCriticalSection(&engine->Lock);

    /* 放不回池（旧池的缓冲、引擎已经关掉、不是本层的缓冲）时放掉它。 */
    if (buffer != NULL) {
        IMFMediaBuffer_Release(buffer);
    }
    IUnknown_Release(state);
    if (client != NULL) {
        /* 槽已空闲：通知客户端（异步处理据此再发一次 METransformNeedInput）。 */
        (void)IMFAsyncCallback_Invoke(client, result);
        (void)IMFAsyncCallback_Release(client);
    }
    (void)mjd_alloc_release(a);
    return S_OK;
}

static const IMFAsyncCallbackVtbl MjdAllocVtbl = {
    MjdAllocQueryInterface, MjdAllocAddRef, MjdAllocRelease, MjdAllocGetParameters, MjdAllocInvoke
};

static ULONG mjd_alloc_addref(MJD_ALLOCATOR *a)
{
    return (ULONG)InterlockedIncrement(&a->Refs);
}

static ULONG mjd_alloc_release(MJD_ALLOCATOR *a)
{
    LONG refs = InterlockedDecrement(&a->Refs);

    if (refs == 0) {
        if (a->Client != NULL) {
            (void)IMFAsyncCallback_Release(a->Client);
        }
        HeapFree(GetProcessHeap(), 0, a);
    }
    return (ULONG)refs;
}

static HRESULT STDMETHODCALLTYPE MjdStateQueryInterface(IUnknown *This, REFIID riid, void **ppv)
{
    MJD_SLOT_STATE *s = CONTAINING_RECORD(This, MJD_SLOT_STATE, Iface);

    if (ppv == NULL) {
        return E_POINTER;
    }
    *ppv = NULL;
    if (IsEqualIID(riid, &IID_IUnknown)) {
        *ppv = &s->Iface;
        (void)mjd_state_addref(s);
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE MjdStateAddRef(IUnknown *This)
{
    return mjd_state_addref(CONTAINING_RECORD(This, MJD_SLOT_STATE, Iface));
}

static ULONG STDMETHODCALLTYPE MjdStateRelease(IUnknown *This)
{
    return mjd_state_release(CONTAINING_RECORD(This, MJD_SLOT_STATE, Iface));
}

static const IUnknownVtbl MjdStateVtbl = {
    MjdStateQueryInterface, MjdStateAddRef, MjdStateRelease
};

static ULONG mjd_state_addref(MJD_SLOT_STATE *s)
{
    return (ULONG)InterlockedIncrement(&s->Refs);
}

static ULONG mjd_state_release(MJD_SLOT_STATE *s)
{
    LONG refs = InterlockedDecrement(&s->Refs);

    if (refs == 0) {
        (void)mjd_alloc_release(s->Owner);
        HeapFree(GetProcessHeap(), 0, s);
    }
    return (ULONG)refs;
}

/* 建一个槽状态对象，持分配器的一次引用。返回的对象自带一次引用（交给 SetAllocator 与引擎各一份）。 */
static MJD_SLOT_STATE *
mjd_state_new(MJD *engine, MJD_ALLOCATOR *owner, UINT32 slot, UINT32 generation)
{
    MJD_SLOT_STATE *s = (MJD_SLOT_STATE *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*s));

    if (s == NULL) {
        return NULL;
    }
    s->Iface.lpVtbl = (IUnknownVtbl *)&MjdStateVtbl;
    s->Refs = 1;
    s->Owner = owner;
    s->Engine = engine;
    s->Slot = slot;
    s->Generation = generation;
    (void)mjd_alloc_addref(owner);
    return s;
}

/* ------------------------------------------------------------------------------------------------
 * 解码调用面：正常路径与模拟接口
 * ---------------------------------------------------------------------------------------------- */

static HRESULT
mjd_begin(MJD *d, ID3D11VideoDecoderOutputView *view)
{
    if (d->TestCalls != NULL) {
        return d->TestCalls->BeginFrame(d->TestCallContext, (void *)d->Decoder, view, 0u, NULL);
    }
    return ID3D11VideoContext_DecoderBeginFrame(d->VideoContext, d->Decoder, view, 0u, NULL);
}

static HRESULT
mjd_get(MJD *d, D3D11_VIDEO_DECODER_BUFFER_TYPE type, UINT *size, void **data)
{
    if (d->TestCalls != NULL) {
        return d->TestCalls->GetBuffer(d->TestCallContext, (void *)d->Decoder, type, size, data);
    }
    return ID3D11VideoContext_GetDecoderBuffer(d->VideoContext, d->Decoder, type, size, data);
}

static HRESULT
mjd_release(MJD *d, D3D11_VIDEO_DECODER_BUFFER_TYPE type)
{
    if (d->TestCalls != NULL) {
        return d->TestCalls->ReleaseBuffer(d->TestCallContext, (void *)d->Decoder, type);
    }
    return ID3D11VideoContext_ReleaseDecoderBuffer(d->VideoContext, d->Decoder, type);
}

static HRESULT
mjd_submit(MJD *d, UINT count, const D3D11_VIDEO_DECODER_BUFFER_DESC *descriptors)
{
    if (d->TestCalls != NULL) {
        return d->TestCalls->Submit(d->TestCallContext, (void *)d->Decoder, count, descriptors);
    }
    return ID3D11VideoContext_SubmitDecoderBuffers(d->VideoContext, d->Decoder, count, descriptors);
}

static HRESULT
mjd_end(MJD *d)
{
    if (d->TestCalls != NULL) {
        return d->TestCalls->EndFrame(d->TestCallContext, (void *)d->Decoder);
    }
    return ID3D11VideoContext_DecoderEndFrame(d->VideoContext, d->Decoder);
}

/* ------------------------------------------------------------------------------------------------
 * 设备
 * ---------------------------------------------------------------------------------------------- */

static void mjd_pool_destroy(MJD *d);   /* 见"输出纹理池"一节 */
static void mjd_decoder_release(MJD *d);   /* 见"解码器"一节 */

/* 放掉解码器、输出纹理池、设备侧的全部对象与暂存纹理，并放掉管理器的那一份引用（d->Manager 置空）。
 * 解码器的四项缓存由 mjd_decoder_release 清掉：重开之后的第一帧按新设备重建解码器，不会把旧设备上
 * 的解码器交给新的视频上下文（说明页要求换设备时把 ID3D11VideoDecoder 连同其余资源一起释放）。
 * 能力读数、池参数与池代号不清：设备更换后的重建要用它们。池里闲着的缓冲直接放掉；已交出的样本
 * 不受影响，归还时回调按池代号认出旧池，只放掉缓冲。
 * 自建设备（mjpgsys.c）随管理器一起放掉；重开由调用方重新交出管理器。 */
static void
mjd_close(MJD *d)
{
    mjd_decoder_release(d);
    mjd_pool_destroy(d);
    if (d->Staging != NULL) {
        ID3D11Texture2D_Release(d->Staging);
        d->Staging = NULL;
    }
    d->StagingWidth = 0u;
    d->StagingHeight = 0u;
    d->StagingFormat = DXGI_FORMAT_UNKNOWN;
    if (d->VideoContext != NULL) {
        ID3D11VideoContext_Release(d->VideoContext);
        d->VideoContext = NULL;
    }
    if (d->DeviceContext != NULL) {
        ID3D11DeviceContext_Release(d->DeviceContext);
        d->DeviceContext = NULL;
    }
    if (d->VideoDevice != NULL) {
        ID3D11VideoDevice_Release(d->VideoDevice);
        d->VideoDevice = NULL;
    }
    if (d->D3DDevice != NULL) {
        ID3D11Device_Release(d->D3DDevice);
        d->D3DDevice = NULL;
    }
    if (d->Device != NULL && d->Manager != NULL) {
        (void)IMFDXGIDeviceManager_CloseDeviceHandle(d->Manager, d->Device);
        d->Device = NULL;
    }
    if (d->Manager != NULL) {
        IMFDXGIDeviceManager_Release(d->Manager);
        d->Manager = NULL;
    }
    memset(&d->Luid, 0, sizeof(d->Luid));
    d->Open = 0;
    d->OwnDevice = 0;
    d->OwnAdapter = 0u;
    d->OwnAdapterTypeKnown = 0;
}

/* 取设备的四个接口与多线程保护。失败时把已经取到的全部放掉，句柄也关掉。 */
static HRESULT
mjd_open(MJD *d, IMFDXGIDeviceManager *mgr)
{
    HANDLE device = NULL;
    ID3D11Device *dev = NULL;
    ID3D11VideoDevice *video = NULL;
    ID3D11DeviceContext *context = NULL;
    ID3D11VideoContext *videoContext = NULL;
    ID3D10Multithread *multithread = NULL;
    IDXGIDevice *dxgiDevice = NULL;
    IDXGIAdapter *adapter = NULL;
    DXGI_ADAPTER_DESC adapterDesc;
    int multithreadOn = 0;
    HRESULT hr;

    if (mgr == NULL) {
        MjlKey("MjdOpen", "no-manager", "the D3D11 device manager is NULL: no device can be opened");
        return E_INVALIDARG;
    }
    if (d->Open && d->Manager == mgr) {
        return S_OK;
    }
    mjd_close(d);

    hr = IMFDXGIDeviceManager_OpenDeviceHandle(mgr, &device);
    if (FAILED(hr)) {
        MjlKey("MjdOpen", "open-device-handle", "OpenDeviceHandle hr=0x%08lX", (unsigned long)hr);
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    hr = IMFDXGIDeviceManager_GetVideoService(mgr, device, &IID_ID3D11Device, (void **)&dev);
    if (SUCCEEDED(hr)) {
        hr = IMFDXGIDeviceManager_GetVideoService(mgr, device, &IID_ID3D11VideoDevice, (void **)&video);
    }
    if (SUCCEEDED(hr)) {
        ID3D11Device_GetImmediateContext(dev, &context);
        if (context == NULL) {
            hr = E_FAIL;
        }
    }
    if (SUCCEEDED(hr)) {
        hr = ID3D11DeviceContext_QueryInterface(context, &IID_ID3D11VideoContext, (void **)&videoContext);
    }
    if (FAILED(hr)) {
        MjlKey("MjdOpen", "get-video-service",
               "the D3D11 device does not give the video interfaces: hr=0x%08lX "
               "(device=%s video=%s context=%s video-context=%s)",
               (unsigned long)hr, dev != NULL ? "ok" : "missing", video != NULL ? "ok" : "missing",
               context != NULL ? "ok" : "missing", videoContext != NULL ? "ok" : "missing");
        goto fail;
    }

    /* 多线程保护是说明页的建议项：取不到 ID3D10Multithread 时只记一行详细日志，不拦下打开。 */
    hr = ID3D11Device_QueryInterface(dev, &MjdIidMultithread, (void **)&multithread);
    if (SUCCEEDED(hr)) {
        (void)ID3D10Multithread_SetMultithreadProtected(multithread, TRUE);
        ID3D10Multithread_Release(multithread);
        multithread = NULL;
        multithreadOn = 1;
    } else {
        MjlVerbose("MjdOpen", "the device has no ID3D10Multithread (hr=0x%08lX): multithread protection is off",
                   (unsigned long)hr);
        hr = S_OK;
    }

    /* 适配器 LUID 供日志与能力读数；取不到时留 0，不影响解码。 */
    memset(&adapterDesc, 0, sizeof(adapterDesc));
    if (SUCCEEDED(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxgiDevice)) &&
        SUCCEEDED(IDXGIDevice_GetAdapter(dxgiDevice, &adapter)) &&
        SUCCEEDED(IDXGIAdapter_GetDesc(adapter, &adapterDesc))) {
        d->Luid = adapterDesc.AdapterLuid;
    }
    if (adapter != NULL) {
        IDXGIAdapter_Release(adapter);
    }
    if (dxgiDevice != NULL) {
        IDXGIDevice_Release(dxgiDevice);
    }

    (void)IMFDXGIDeviceManager_AddRef(mgr);
    d->Manager = mgr;
    d->Device = device;
    d->D3DDevice = dev;
    d->VideoDevice = video;
    d->DeviceContext = context;
    d->VideoContext = videoContext;
    d->Open = 1;
    MjlLine("MjdOpen", "device opened: luid=%lu-%lu multithread=%s", (unsigned long)d->Luid.HighPart,
            (unsigned long)d->Luid.LowPart, multithreadOn != 0 ? "on" : "off");
    return S_OK;

fail:
    if (multithread != NULL) {
        ID3D10Multithread_Release(multithread);
    }
    if (videoContext != NULL) {
        ID3D11VideoContext_Release(videoContext);
    }
    if (context != NULL) {
        ID3D11DeviceContext_Release(context);
    }
    if (video != NULL) {
        ID3D11VideoDevice_Release(video);
    }
    if (dev != NULL) {
        ID3D11Device_Release(dev);
    }
    (void)IMFDXGIDeviceManager_CloseDeviceHandle(mgr, device);
    return MF_E_UNSUPPORTED_D3D_TYPE;
}

/* 设备的打开与能力读数用模拟设备还是真实设备：装了模拟设备、且没有要求走真实的重开路径时用模拟。真实
 * 重开（MjdSetTestRealReopen）要走到"逐个适配器建设备、读能力"那一段，因此打开与读能力都回到真实的
 * 调用；同时装了选适配器的行级注入（MjdSetTestAdapters）时没有真实的适配器可建，选中之后仍在模拟设备上
 * 打开与读能力。解码调用面、建解码器与设备更换的模拟不受影响。 */
static int
mjd_use_test_device(const MJD *d)
{
    return d->TestDevice != NULL && (!d->TestRealReopen || d->TestAdapters != NULL);
}

/* 自建设备的重开走模拟设备的 Open，还是真实的 MjsReopenOwnDevice（选适配器、建设备）。 */
static int
mjd_use_test_reopen(const MJD *d)
{
    return d->TestDevice != NULL && !d->TestRealReopen;
}

/* ------------------------------------------------------------------------------------------------
 * 能力：三个 MJPEG profile 在不在、各收哪种输出、4:2:0 在本帧尺寸下的配置
 * ---------------------------------------------------------------------------------------------- */

static HRESULT
mjd_caps_locked(MJD *d, UINT32 width, UINT32 height, MJD_CAPS *caps)
{
    D3D11_VIDEO_DECODER_DESC desc;
    GUID profile;
    BOOL supported;
    UINT32 count, i, configs = 0u;
    HRESULT hr;

    memset(caps, 0, sizeof(*caps));
    if (!d->Open || d->VideoDevice == NULL) {
        MjlKey("MjdCaps", "no-device", "no D3D11 device is open: the MJPEG profiles cannot be read");
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    caps->LuidLow = d->Luid.LowPart;
    caps->LuidHigh = d->Luid.HighPart;

    count = ID3D11VideoDevice_GetVideoDecoderProfileCount(d->VideoDevice);
    for (i = 0u; i < count; i++) {
        int index;

        profile = GUID_NULL;
        if (FAILED(ID3D11VideoDevice_GetVideoDecoderProfile(d->VideoDevice, i, &profile))) {
            continue;
        }
        if (IsEqualGUID(&profile, &MjpProfile420)) {
            index = 0;
        } else if (IsEqualGUID(&profile, &MjpProfile422)) {
            index = 1;
        } else if (IsEqualGUID(&profile, &MjpProfile444)) {
            index = 2;
        } else {
            continue;
        }
        caps->PresentMask |= (UINT32)1u << (UINT32)index;
        supported = FALSE;
        if (SUCCEEDED(ID3D11VideoDevice_CheckVideoDecoderFormat(d->VideoDevice, &profile, DXGI_FORMAT_NV12,
                                                                &supported)) &&
            supported != FALSE) {
            caps->Nv12Mask |= (UINT32)1u << (UINT32)index;
        }
        if (index == 1 && SUCCEEDED(ID3D11VideoDevice_CheckVideoDecoderFormat(
                               d->VideoDevice, &profile, DXGI_FORMAT_YUY2, &supported)) &&
            supported != FALSE) {
            caps->Yuy2 = 1;
        }
    }

    memset(&desc, 0, sizeof(desc));
    desc.Guid = MjpProfile420;
    desc.SampleWidth = width;
    desc.SampleHeight = height;
    desc.OutputFormat = DXGI_FORMAT_NV12;
    hr = ID3D11VideoDevice_GetVideoDecoderConfigCount(d->VideoDevice, &desc, &configs);
    if (SUCCEEDED(hr)) {
        caps->Configs = configs;
    } else {
        MjlVerbose("MjdCaps", "GetVideoDecoderConfigCount %lux%lu NV12 hr=0x%08lX", (unsigned long)width,
                   (unsigned long)height, (unsigned long)hr);
    }
    MjlLine("MjdCaps", "luid=%lu-%lu mjpeg=0x%lx nv12=0x%lx yuy2=%d configs=%lu size=%lux%lu",
            (unsigned long)caps->LuidHigh, (unsigned long)caps->LuidLow, (unsigned long)caps->PresentMask,
            (unsigned long)caps->Nv12Mask, caps->Yuy2, (unsigned long)caps->Configs, (unsigned long)width,
            (unsigned long)height);

    if (caps->PresentMask == 0u) {
        MjlKey("MjdCaps", "no-mjpeg-profile",
               "none of the three MJPEG decoder profiles is reported among %lu profile(s) on luid=%lu-%lu",
               (unsigned long)count, (unsigned long)caps->LuidHigh, (unsigned long)caps->LuidLow);
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    if ((caps->PresentMask & 1u) == 0u) {
        MjlKey("MjdCaps", "no-420",
               "MJPEG 4:2:0 is not reported (profiles=0x%lx) on luid=%lu-%lu",
               (unsigned long)caps->PresentMask, (unsigned long)caps->LuidHigh, (unsigned long)caps->LuidLow);
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    if ((caps->Nv12Mask & 1u) == 0u) {
        MjlKey("MjdCaps", "no-nv12",
               "MJPEG 4:2:0 does not take an NV12 output on luid=%lu-%lu (nv12=0x%lx)",
               (unsigned long)caps->LuidHigh, (unsigned long)caps->LuidLow, (unsigned long)caps->Nv12Mask);
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    if (caps->Configs == 0u) {
        MjlKey("MjdCaps", "no-config",
               "MJPEG 4:2:0 has no decoder configuration for %lux%lu NV12 on luid=%lu-%lu",
               (unsigned long)width, (unsigned long)height, (unsigned long)caps->LuidHigh,
               (unsigned long)caps->LuidLow);
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    return S_OK;
}

/* ------------------------------------------------------------------------------------------------
 * 解码器
 * ---------------------------------------------------------------------------------------------- */

/* 放掉一个解码器：建它的调用面决定用哪一条释放（模拟工厂或 ID3D11VideoDecoder::Release）。 */
static void
mjd_decoder_drop(MJD *d, ID3D11VideoDecoder *decoder)
{
    if (decoder == NULL) {
        return;
    }
    if (d->TestFactory != NULL) {
        d->TestFactory->Release(d->TestFactoryContext, decoder);
    } else {
        ID3D11VideoDecoder_Release(decoder);
    }
}

/* 放掉当前解码器，四项缓存一并清空：解码器与它的设备一起失效（关闭与设备更换都走这里），
 * mjd_ensure_decoder 的"四项相同"因此不成立，下一帧按新设备重建。 */
static void
mjd_decoder_release(MJD *d)
{
    ID3D11VideoDecoder *decoder = d->Decoder;

    d->Decoder = NULL;
    mjd_decoder_drop(d, decoder);
    d->DecoderProfile = GUID_NULL;
    d->DecoderWidth = 0u;
    d->DecoderHeight = 0u;
    d->DecoderFormat = DXGI_FORMAT_UNKNOWN;
}

/* 四项（profile、宽、高、输出格式）任一项与上一帧不同才重建：先放旧的，再按新的一项建。
 * 配置取 GetVideoDecoderConfig 的第 0 项；取不到配置按 MF_E_UNSUPPORTED_D3D_TYPE 处理。 */
static HRESULT
mjd_ensure_decoder(MJD *d, const GUID *profile, UINT32 width, UINT32 height, DXGI_FORMAT fmt)
{
    D3D11_VIDEO_DECODER_DESC desc;
    D3D11_VIDEO_DECODER_CONFIG config;
    ID3D11VideoDecoder *decoder = NULL;
    UINT32 configs = 0u;
    HRESULT hr;
    int index;

    if (d->Decoder != NULL && d->DecoderWidth == width && d->DecoderHeight == height &&
        d->DecoderFormat == fmt && IsEqualGUID(&d->DecoderProfile, profile)) {
        return S_OK;
    }
    mjd_decoder_release(d);
    index = mjd_profile_index(profile);
    memset(&desc, 0, sizeof(desc));
    desc.Guid = *profile;
    desc.SampleWidth = width;
    desc.SampleHeight = height;
    desc.OutputFormat = fmt;
    memset(&config, 0, sizeof(config));

    if (d->TestFactory != NULL) {
        hr = d->TestFactory->Create(d->TestFactoryContext, &desc, &config, &decoder);
    } else if (d->VideoDevice != NULL) {
        hr = ID3D11VideoDevice_GetVideoDecoderConfigCount(d->VideoDevice, &desc, &configs);
        if (FAILED(hr)) {
            MjlKey("MjdEnsureDecoder", "config-count",
                   "GetVideoDecoderConfigCount %s %lux%lu format=%lu hr=0x%08lX", mjd_profile_name(index),
                   (unsigned long)width, (unsigned long)height, (unsigned long)fmt, (unsigned long)hr);
            return hr;
        }
        if (configs == 0u) {
            MjlKey("MjdEnsureDecoder", "no-config",
                   "%s %lux%lu format=%lu has no decoder configuration on luid=%lu-%lu",
                   mjd_profile_name(index), (unsigned long)width, (unsigned long)height, (unsigned long)fmt,
                   (unsigned long)d->Luid.HighPart, (unsigned long)d->Luid.LowPart);
            return MF_E_UNSUPPORTED_D3D_TYPE;
        }
        hr = ID3D11VideoDevice_GetVideoDecoderConfig(d->VideoDevice, &desc, 0u, &config);
        if (FAILED(hr)) {
            MjlKey("MjdEnsureDecoder", "config",
                   "GetVideoDecoderConfig %s %lux%lu format=%lu index 0 of %lu hr=0x%08lX",
                   mjd_profile_name(index), (unsigned long)width, (unsigned long)height, (unsigned long)fmt,
                   (unsigned long)configs, (unsigned long)hr);
            return hr;
        }
        hr = ID3D11VideoDevice_CreateVideoDecoder(d->VideoDevice, &desc, &config, &decoder);
    } else {
        MjlKey("MjdEnsureDecoder", "no-device", "no D3D11 device is open: no decoder can be built");
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    if (FAILED(hr) || decoder == NULL) {
        if (FAILED(hr)) {
            MjlKey("MjdEnsureDecoder", "create-failed",
                   "CreateVideoDecoder %s %lux%lu format=%lu hr=0x%08lX", mjd_profile_name(index),
                   (unsigned long)width, (unsigned long)height, (unsigned long)fmt, (unsigned long)hr);
        } else {
            MjlKey("MjdEnsureDecoder", "create-failed",
                   "CreateVideoDecoder %s %lux%lu format=%lu returned no decoder (hr=S_OK)",
                   mjd_profile_name(index), (unsigned long)width, (unsigned long)height, (unsigned long)fmt);
            hr = E_FAIL;
        }
        /* 失败时也可能已经给出一个解码器：它归调用方所有，这里放掉，不泄漏。 */
        mjd_decoder_drop(d, decoder);
        return hr;
    }
    d->Decoder = decoder;
    d->DecoderProfile = *profile;
    d->DecoderWidth = width;
    d->DecoderHeight = height;
    d->DecoderFormat = fmt;
    MjlLine("MjdEnsureDecoder", "decoder built: %s %lux%lu format=%lu raw=%lu", mjd_profile_name(index),
            (unsigned long)width, (unsigned long)height, (unsigned long)fmt, (unsigned long)config.ConfigBitstreamRaw);
    return S_OK;
}

/* ------------------------------------------------------------------------------------------------
 * 输出纹理池
 * ---------------------------------------------------------------------------------------------- */

/* 放掉旧池：池里闲着的缓冲、每层每个 profile 的输出视图、纹理、槽状态、跟踪样本的分配器与客户端
 * 的通知回调。已交出的样本持有自己的缓冲（该槽是空指针），也持有分配器与槽状态，它们归还时回调
 * 发现代号不符，只放掉缓冲、不入池。槽的代号清 0。池参数与池代号保留，设备更换后的重建要用。 */
static void
mjd_pool_destroy(MJD *d)
{
    UINT32 i, p;

    for (i = 0u; i < MJD_MAX_SLOTS; i++) {
        if (d->Buffers[i] != NULL) {
            IMFMediaBuffer_Release(d->Buffers[i]);
            d->Buffers[i] = NULL;
        }
        d->HandedOut[i] = NULL;
        for (p = 0u; p < MJD_PROFILE_COUNT; p++) {
            if (d->Views[i][p] != NULL) {
                ID3D11VideoDecoderOutputView_Release(d->Views[i][p]);
                d->Views[i][p] = NULL;
            }
        }
        if (d->States[i] != NULL) {
            (void)mjd_state_release(d->States[i]);
            d->States[i] = NULL;
        }
        d->Busy[i] = 0;
        d->SlotGenerations[i] = 0u;
    }
    if (d->PoolTexture != NULL) {
        ID3D11Texture2D_Release(d->PoolTexture);
        d->PoolTexture = NULL;
    }
    if (d->PoolAllocator != NULL) {
        (void)mjd_alloc_release(d->PoolAllocator);
        d->PoolAllocator = NULL;
    }
    if (d->PoolOnRelease != NULL) {
        IMFAsyncCallback_Release(d->PoolOnRelease);
        d->PoolOnRelease = NULL;
    }
    d->Slots = 0u;
    d->FreeSlots = 0u;
}

/* 放掉旧池、换新的池代号，再建这一池的跟踪样本分配器与每槽的状态对象（count 个），挂上客户端
 * 通知 onRelease（可为 NULL）。真实的池与单测的池共用这一段：样本归还的路径因此在单测里与开发板
 * 上相同。失败时池已放掉。 */
static HRESULT
mjd_pool_tracking(MJD *d, UINT32 count, IMFAsyncCallback *onRelease)
{
    MJD_ALLOCATOR *allocator;
    UINT32 i;

    mjd_pool_destroy(d);
    d->Generation++;
    if (d->Generation == 0u) {
        d->Generation = 1u;
    }
    allocator = (MJD_ALLOCATOR *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*allocator));
    if (allocator == NULL) {
        MjlKey("MjdPoolCreate", "no-allocator", "out of memory for the sample allocator");
        return E_OUTOFMEMORY;
    }
    allocator->Iface.lpVtbl = (IMFAsyncCallbackVtbl *)&MjdAllocVtbl;
    allocator->Refs = 1;
    d->PoolAllocator = allocator;
    for (i = 0u; i < count; i++) {
        d->States[i] = mjd_state_new(d, allocator, i, d->Generation);
        if (d->States[i] == NULL) {
            MjlKey("MjdPoolCreate", "no-state", "out of memory for the slot state of layer %lu",
                   (unsigned long)i);
            mjd_pool_destroy(d);
            return E_OUTOFMEMORY;
        }
        d->SlotGenerations[i] = d->Generation;
        d->Busy[i] = 0;
    }
    /* 客户端通知：池（PoolOnRelease）与分配器（Client）各持一次引用。分配器活到最后一个已交出的
     * 样本归还之后，回调因此总能通知到客户端。 */
    if (onRelease != NULL) {
        (void)IMFAsyncCallback_AddRef(onRelease);
        (void)IMFAsyncCallback_AddRef(onRelease);
    }
    d->PoolOnRelease = onRelease;
    allocator->Client = onRelease;
    d->Slots = count;
    d->FreeSlots = count;
    return S_OK;
}

/* 建输出纹理池。bindFlags 是调用方给的 MF_SA_D3D11_BINDFLAGS 的值，D3D11_BIND_DECODER 在这里加；
 * 输出视图在解码时按 profile 建，建池因此不需要 profile。已有的池先整体放掉（说明页要求全部纹理
 * 同时销毁）。每层只建媒体缓冲；样本每次交出时由 mjd_hand_out 新建。 */
static HRESULT
mjd_pool_create(MJD *d, UINT32 count, UINT32 w2, UINT32 h2, DXGI_FORMAT fmt, UINT32 bindFlags,
                UINT32 miscFlags, IMFAsyncCallback *onRelease)
{
    D3D11_TEXTURE2D_DESC td;
    IMFMediaBuffer *buffer = NULL;
    UINT32 i;
    HRESULT hr;

    if (count == 0u || count > MJD_MAX_SLOTS) {
        MjlKey("MjdPoolCreate", "bad-count", "%lu slot(s) requested, the pool takes 1..%lu",
               (unsigned long)count, (unsigned long)MJD_MAX_SLOTS);
        return E_INVALIDARG;
    }
    if (d->D3DDevice == NULL) {
        MjlKey("MjdPoolCreate", "no-device", "no D3D11 device is open: no texture pool can be built");
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    hr = mjd_pool_tracking(d, count, onRelease);
    if (FAILED(hr)) {
        return hr;
    }

    memset(&td, 0, sizeof(td));
    td.Width = w2;
    td.Height = h2;
    td.MipLevels = 1u;
    td.ArraySize = count;
    td.Format = fmt;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DECODER | bindFlags;
    td.MiscFlags = miscFlags;
    td.CPUAccessFlags = 0u;
    hr = ID3D11Device_CreateTexture2D(d->D3DDevice, &td, NULL, &d->PoolTexture);
    if (FAILED(hr) || d->PoolTexture == NULL) {
        if (FAILED(hr)) {
            MjlKey("MjdPoolCreate", "create-texture",
                   "CreateTexture2D %lux%lu array=%lu format=%lu bind=0x%lx misc=0x%lx hr=0x%08lX",
                   (unsigned long)w2, (unsigned long)h2, (unsigned long)count, (unsigned long)fmt,
                   (unsigned long)td.BindFlags, (unsigned long)miscFlags, (unsigned long)hr);
        } else {
            MjlKey("MjdPoolCreate", "create-texture",
                   "CreateTexture2D %lux%lu array=%lu returned no texture (hr=S_OK)", (unsigned long)w2,
                   (unsigned long)h2, (unsigned long)count);
            hr = E_FAIL;
        }
        mjd_pool_destroy(d);
        return hr;
    }

    for (i = 0u; i < count; i++) {
        buffer = NULL;
        hr = MFCreateDXGISurfaceBuffer(&IID_ID3D11Texture2D, (IUnknown *)d->PoolTexture, i, FALSE, &buffer);
        if (FAILED(hr) || buffer == NULL) {
            MjlKey("MjdPoolCreate", "create-surface-buffer",
                   "MFCreateDXGISurfaceBuffer for layer %lu hr=0x%08lX buffer=%s", (unsigned long)i,
                   (unsigned long)hr, buffer != NULL ? "set" : "NULL");
            if (SUCCEEDED(hr)) {
                hr = E_FAIL;
            }
            goto fail;
        }
        d->Buffers[i] = buffer;
        buffer = NULL;
    }

    d->PoolFormat = fmt;
    d->PoolWidth = w2;
    d->PoolHeight = h2;
    d->PoolCount = count;
    d->TestPoolSlots = 0u;
    d->PoolBindFlags = bindFlags;
    d->PoolMiscFlags = miscFlags;
    MjlLine("MjdPoolCreate", "pool %lu: %lu slot(s) of %lux%lu format=%lu bind=0x%lx misc=0x%lx",
            (unsigned long)d->Generation, (unsigned long)count, (unsigned long)w2, (unsigned long)h2,
            (unsigned long)fmt, (unsigned long)td.BindFlags, (unsigned long)miscFlags);
    return S_OK;

fail:
    mjd_pool_destroy(d);
    return FAILED(hr) ? hr : E_FAIL;
}

/* 测试池（没有纹理）：分配器与槽状态与真实的池同一段，每槽一块 MFCreateMemoryBuffer 建的内存缓冲
 * 代替纹理层，交出与归还因此与真实的池走同一条路径。失败时池已放掉。 */
static HRESULT
mjd_test_pool_build(MJD *d, UINT32 slots, IMFAsyncCallback *onRelease)
{
    UINT32 i;
    HRESULT hr;

    /* 单测把测试池的建立换成一次失败（例如重开设备之后池建不回来）：没有真实纹理，靠注入才能走到
     * 这条失败路径。正常路径该项是 S_OK。 */
    if (FAILED(d->TestPoolHr)) {
        MjlKey("MjdTestPool", "injected", "the %lu slot test pool is made to fail hr=0x%08lX",
               (unsigned long)slots, (unsigned long)d->TestPoolHr);
        return d->TestPoolHr;
    }
    hr = mjd_pool_tracking(d, slots, onRelease);
    if (FAILED(hr)) {
        return hr;
    }
    for (i = 0u; i < slots; i++) {
        hr = MFCreateMemoryBuffer(16u, &d->Buffers[i]);
        if (FAILED(hr) || d->Buffers[i] == NULL) {
            MjlKey("MjdTestPool", "create-buffer", "MFCreateMemoryBuffer for slot %lu hr=0x%08lX",
                   (unsigned long)i, (unsigned long)hr);
            mjd_pool_destroy(d);
            return FAILED(hr) ? hr : E_FAIL;
        }
    }
    d->TestPoolSlots = slots;
    return S_OK;
}

/* ------------------------------------------------------------------------------------------------
 * 输出视图与设备更换
 * ---------------------------------------------------------------------------------------------- */

/* 取该槽该 profile 的输出视图；没有时建一个。模拟接口下不建，返回空视图（模拟上下文只用它当参数）。 */
static HRESULT
mjd_view(MJD *d, UINT32 slot, const GUID *profile, ID3D11VideoDecoderOutputView **out)
{
    D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC desc;
    ID3D11VideoDecoderOutputView *view = NULL;
    int index = mjd_profile_index(profile);
    HRESULT hr;

    *out = NULL;
    if (slot >= d->Slots) {
        MjlKey("MjdDecode", "bad-slot", "slot %lu is outside the %lu slot(s) of the pool", (unsigned long)slot,
               (unsigned long)d->Slots);
        return E_INVALIDARG;
    }
    if (d->Views[slot][index] != NULL) {
        *out = d->Views[slot][index];
        return S_OK;
    }
    if (d->TestCalls != NULL) {
        return S_OK;
    }
    if (d->VideoDevice == NULL || d->PoolTexture == NULL) {
        MjlKey("MjdDecode", "no-output-view",
               "no device or no output texture: the %s view of layer %lu cannot be built",
               mjd_profile_name(index), (unsigned long)slot);
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    memset(&desc, 0, sizeof(desc));
    desc.DecodeProfile = *profile;
    desc.ViewDimension = D3D11_VDOV_DIMENSION_TEXTURE2D;
    desc.Texture2D.ArraySlice = slot;
    hr = ID3D11VideoDevice_CreateVideoDecoderOutputView(d->VideoDevice, (ID3D11Resource *)d->PoolTexture, &desc,
                                                        &view);
    if (FAILED(hr) || view == NULL) {
        if (view != NULL) {
            ID3D11VideoDecoderOutputView_Release(view);
        }
        if (FAILED(hr)) {
            MjlKey("MjdDecode", "create-view",
                   "CreateVideoDecoderOutputView %s layer %lu hr=0x%08lX", mjd_profile_name(index),
                   (unsigned long)slot, (unsigned long)hr);
        } else {
            MjlKey("MjdDecode", "create-view",
                   "CreateVideoDecoderOutputView %s layer %lu returned no view (hr=S_OK)",
                   mjd_profile_name(index), (unsigned long)slot);
            hr = E_FAIL;
        }
        return hr;
    }
    d->Views[slot][index] = view;
    MjlVerbose("MjdDecode", "%s output view of layer %lu built", mjd_profile_name(index), (unsigned long)slot);
    *out = view;
    return S_OK;
}

/* 输出格式的名字：日志与单测按它读原因行。 */
static const char *
mjd_format_text(DXGI_FORMAT fmt)
{
    switch (fmt) {
    case DXGI_FORMAT_NV12:
        return "NV12";
    case DXGI_FORMAT_YUY2:
        return "YUY2";
    default:
        return "unknown";
    }
}

/* 当前输出类型在新设备上的读数。NV12 用 4:2:0 的 NV12 位，YUY2 用 4:2:2 的 YUY2 项（视频处理器的
 * 输出只有 NV12，YUY2 不能由它转出）。池格式还是 0 表示还没有输出类型，由 SetOutputType 自己核。 */
static int
mjd_output_type_ok(MJD *d, const MJD_CAPS *caps)
{
    if (d->PoolFormat == DXGI_FORMAT_UNKNOWN) {
        return 1;
    }
    if (d->PoolFormat == DXGI_FORMAT_NV12) {
        return (caps->Nv12Mask & 1u) != 0u;
    }
    if (d->PoolFormat == DXGI_FORMAT_YUY2) {
        return caps->Yuy2 != 0;
    }
    return 0;
}

/* 每帧之前调：设备换了就按说明页的次序重建（关句柄、放解码器与池、重开、重新取能力、重建池）。
 * 管理器的引用先扣住：mjd_close 会把它放掉，重开用的是同一份。重建之后按当前输出类型的格式与
 * 尺寸再核一次：SetOutputType 时的能力读数不能代表新设备，下游正在用的那一份输出类型必须重新成立。 */
static HRESULT
mjd_rebuild_device(MJD *d)
{
    IMFDXGIDeviceManager *manager = NULL;
    IMFAsyncCallback *onRelease = NULL;
    MJD_CAPS caps;
    UINT32 capsWidth, capsHeight;
    int ownDevice = d->OwnDevice;
    UINT32 ownAdapter = d->OwnAdapter;
    HRESULT hr;

    MjlCount(MJL_COUNT_DEVICE_CHANGES, 1);
    MjlLine("MjdTestDevice", "the DXGI device changed (luid=%lu-%lu): closing and reopening",
            (unsigned long)d->Luid.HighPart, (unsigned long)d->Luid.LowPart);
    if (d->PoolOnRelease != NULL) {
        (void)IMFAsyncCallback_AddRef(d->PoolOnRelease);
        onRelease = d->PoolOnRelease;
    }
    if (d->TestDevice != NULL) {
        mjd_close(d);
        hr = d->TestDevice->Open(d->TestDeviceContext, d);
    } else {
        manager = d->Manager;
        (void)IMFDXGIDeviceManager_AddRef(manager);
        mjd_close(d);
        hr = mjd_open(d, manager);
        (void)IMFDXGIDeviceManager_Release(manager);
    }
    if (FAILED(hr)) {
        d->CapsValid = 0;
        MjlKey("MjdTestDevice", "reopen-failed", "the replacement device could not be opened: hr=0x%08lX",
               (unsigned long)hr);
        if (onRelease != NULL) {
            (void)IMFAsyncCallback_Release(onRelease);
        }
        return hr;
    }
    d->OwnDevice = ownDevice;
    d->OwnAdapter = ownAdapter;
    if (!d->CapsValid && d->PoolCount == 0u && d->TestPoolSlots == 0u) {
        if (onRelease != NULL) {
            (void)IMFAsyncCallback_Release(onRelease);
        }
        return S_OK;
    }

    /* 核对用的尺寸取下游正在用的那一份（池建的时候记下的）；没有池时用能力读数时的尺寸。 */
    if (d->PoolCount != 0u) {
        capsWidth = d->PoolWidth;
        capsHeight = d->PoolHeight;
    } else {
        capsWidth = d->CapsWidth;
        capsHeight = d->CapsHeight;
    }
    if (d->TestDevice != NULL) {
        hr = d->TestDevice->Caps(d->TestDeviceContext, capsWidth, capsHeight, &caps);
    } else {
        hr = mjd_caps_locked(d, capsWidth, capsHeight, &caps);
    }
    if (FAILED(hr)) {
        MjlKey("MjdTestDevice", "caps-changed",
               "the new device no longer meets the %lux%lu NV12 input: hr=0x%08lX", (unsigned long)capsWidth,
               (unsigned long)capsHeight, (unsigned long)hr);
        d->CapsValid = 0;
        goto unsupported;
    }
    d->Caps = caps;
    d->CapsWidth = capsWidth;
    d->CapsHeight = capsHeight;
    if (!mjd_output_type_ok(d, &caps)) {
        MjlKey("MjdTestDevice", "output-type-changed",
               "the new device no longer gives the current %s output of the %lux%lu pool: "
               "mjpeg=0x%lx nv12=0x%lx yuy2=%d on luid=%lu-%lu",
               mjd_format_text(d->PoolFormat), (unsigned long)capsWidth, (unsigned long)capsHeight,
               (unsigned long)caps.PresentMask, (unsigned long)caps.Nv12Mask, caps.Yuy2,
               (unsigned long)caps.LuidHigh, (unsigned long)caps.LuidLow);
        d->CapsValid = 0;
        goto unsupported;
    }
    if (d->PoolCount != 0u) {
        hr = mjd_pool_create(d, d->PoolCount, d->PoolWidth, d->PoolHeight, d->PoolFormat, d->PoolBindFlags,
                             d->PoolMiscFlags, onRelease);
        if (FAILED(hr)) {
            MjlKey("MjdTestDevice", "pool-failed", "the %lu slot pool could not be rebuilt hr=0x%08lX",
                   (unsigned long)d->PoolCount, (unsigned long)hr);
            goto unsupported;
        }
    } else if (d->TestPoolSlots != 0u) {
        /* 单测的测试池没有纹理：按同样的份数重建，槽位簿记与真实的池重建相同。 */
        hr = mjd_test_pool_build(d, d->TestPoolSlots, onRelease);
        if (FAILED(hr)) {
            MjlKey("MjdTestDevice", "pool-failed", "the %lu slot test pool could not be rebuilt hr=0x%08lX",
                   (unsigned long)d->TestPoolSlots, (unsigned long)hr);
            goto unsupported;
        }
    }
    if (onRelease != NULL) {
        (void)IMFAsyncCallback_Release(onRelease);
    }
    d->CapsValid = 1;
    MjlLine("MjdTestDevice", "device rebuilt: pool %lu with %lu slot(s)", (unsigned long)d->Generation,
            (unsigned long)d->Slots);
    return S_OK;

unsupported:
    /* 池已销毁。保留回收通知的引用，下次设备更换重建的池仍能在下游归还样本时请求输入。 */
    d->PoolOnRelease = onRelease;
    return MF_E_UNSUPPORTED_D3D_TYPE;
}

static HRESULT
mjd_test_device(MJD *d, BOOL *changed)
{
    HRESULT hr;

    *changed = FALSE;
    if (d->TestDevice != NULL) {
        if (!d->Open) {
            return d->RebuildHr;
        }
        hr = d->TestDevice->Test(d->TestDeviceContext);
    } else {
        if (!d->Open || d->Manager == NULL || d->Device == NULL) {
            return d->RebuildHr;
        }
        hr = IMFDXGIDeviceManager_TestDevice(d->Manager, d->Device);
    }
    if (hr != MF_E_DXGI_NEW_VIDEO_DEVICE) {
        if (FAILED(hr)) {
            MjlVerbose("MjdTestDevice", "TestDevice hr=0x%08lX: the device is kept", (unsigned long)hr);
        }
        return d->RebuildHr;
    }

    *changed = TRUE;
    d->RebuildHr = mjd_rebuild_device(d);
    return d->RebuildHr;
}

/* ------------------------------------------------------------------------------------------------
 * 设备丢失
 * ---------------------------------------------------------------------------------------------- */

/* 判一次失败是不是设备丢失。四个 DXGI 码是 DXGI 自己的设备失效结果，说明设备已经不可用；设备还在
 * 而某一步失败（E_FAIL、E_INVALIDARG、E_OUTOFMEMORY 等）不是设备丢失，照旧按丢帧处理。设备已被
 * 移除时 GetDeviceRemovedReason 回那四个码之一，因此它回失败码同样算丢失。纯函数，单测直接核表。 */
/* DXGI 的四个设备失效码之一（[SDK: shared\winerror.h] 的 DXGI_ERROR 列表）。 */
static int
mjd_dxgi_lost_code(HRESULT hr)
{
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DEVICE_RESET ||
           hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

int
MjdLostKind(HRESULT hr, HRESULT removedReason)
{
    if (mjd_dxgi_lost_code(hr)) {
        return MJD_LOST_DEVICE;
    }
    if (FAILED(removedReason)) {
        return MJD_LOST_DEVICE;
    }
    return MJD_LOST_NONE;
}

/* MEError 的说明页只说事件状态是"失败那一步的错误码"
 * [参考: ext-src\ms-win32-medfound\desktop-src\medfound\meerror.md:11]；D3D11 对已移除
 * 设备上的调用规定的读数是 DXGI_ERROR_DEVICE_REMOVED，详情由 GetDeviceRemovedReason 给出
 * [SDK: shared\winerror.h 的 DXGI_ERROR_DEVICE_REMOVED]
 * [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\d3d11\nf-d3d11-id3d11device-getdeviceremovedreason.md:62-72]。
 * 用户态驱动对某一步回的泛化码（开发板实测 SubmitDecoderBuffers 回 E_FAIL）客户无从分辨，因此报给
 * 客户的状态取设备丢失本身的码。 */
HRESULT
MjdLostStatus(HRESULT hr, HRESULT removedReason)
{
    if (MjdLostKind(hr, removedReason) == MJD_LOST_NONE) {
        return hr;
    }
    if (mjd_dxgi_lost_code(hr)) {
        return hr;
    }
    if (mjd_dxgi_lost_code(removedReason)) {
        return removedReason;
    }
    return DXGI_ERROR_DEVICE_REMOVED;
}

/* 当前设备的 GetDeviceRemovedReason。模拟设备不建 D3D11 设备（D3DDevice 为空），这时问模拟对象；
 * 两者都没有时回 S_OK。调用者持有引擎锁。 */
static HRESULT
mjd_removed_reason(MJD *d)
{
    if (d->D3DDevice != NULL) {
        return ID3D11Device_GetDeviceRemovedReason(d->D3DDevice);
    }
    if (d->TestDevice != NULL && d->TestDevice->RemovedReason != NULL) {
        return d->TestDevice->RemovedReason(d->TestDeviceContext);
    }
    return S_OK;
}

int
MjdLostDevice(MJD *d, HRESULT hr, HRESULT *status)
{
    HRESULT removedReason = S_OK;
    int kind;

    if (d != NULL) {
        EnterCriticalSection(&d->Lock);
        /* 自建设备在上一次重开失败之后是关着的：此后每一帧的任何失败都按设备丢失处理，直到重开成功。 */
        if (d->OwnDevice && !d->Open) {
            LeaveCriticalSection(&d->Lock);
            if (status != NULL) {
                *status = MjdLostStatus(hr, DXGI_ERROR_DEVICE_REMOVED);
            }
            return MJD_LOST_DEVICE;
        }
        removedReason = mjd_removed_reason(d);
        LeaveCriticalSection(&d->Lock);
    }
    kind = MjdLostKind(hr, removedReason);
    if (kind == MJD_LOST_DEVICE && status != NULL) {
        *status = MjdLostStatus(hr, removedReason);
    }
    return kind;
}

/* 自建设备丢失之后的一次重开：先扣住池的回收通知（mjd_close 会放掉池），关掉旧设备与池，按池建时记下
 * 的尺寸重开、重读能力、复核当前输出类型的读法，再按原参数重建池。失败时不改 RebuildHr：这一路
 * 由本 MFT 自己重试（mjpgdec.c 的定时器隔 MJD_REOPEN_INTERVAL_MS 再调一次），不像设备更换那样等客户
 * 重新协商。cause 是触发这次重开的那个失败的 HRESULT，与设备自己的 GetDeviceRemovedReason 一起写进
 * "设备丢失"一行。失败属于哪一类由 MjsReopenKind 给出：设备还没有回来时由调用方再试，设备回来了而
 * 不再给出当前输出时由调用方发一次 MEError。失败的一步、HRESULT 与读数记在 ReopenStep、ReopenHr 与
 * ReopenCaps 里。调用者持有引擎锁。 */
static HRESULT
mjd_reopen_own_device(MJD *d, IMFAttributes *attrs, HRESULT cause, int *kind)
{
    IMFAsyncCallback *onRelease = NULL;
    MJD_CAPS caps;
    UINT32 capsWidth, capsHeight, ownAdapter;
    UINT64 now;
    int kindOfFailure = MJD_REOPEN_WAIT;
    HRESULT removedReason = S_OK;
    HRESULT hr;

    if (kind != NULL) {
        *kind = 0;
    }
    if (!d->OwnDevice) {
        MjlKey("MjdReopenOwnDevice", "client-device",
               "the device belongs to the client's device manager: the MFT does not replace it");
        return E_INVALIDARG;
    }
    now = GetTickCount64();
    d->ReopenTick = now;
    /* 一轮设备丢失从设备还开着时的那一次尝试算起（判出丢失的那一帧），其后设备关着时的尝试都属于
     * 这一轮。成功的一行写出这一轮等了多久、试了几次。 */
    if (d->Open || d->LostTick == 0u) {
        d->LostTick = now;
        d->ReopenAttempts = 0u;
    }
    d->ReopenAttempts++;
    ownAdapter = d->OwnAdapter;
    MjlCount(MJL_COUNT_DEVICE_CHANGES, 1u);
    /* 设备自己的移除原因与触发它的那个 HRESULT 一起写：两者不同时（例如拷贝回 E_FAIL 而设备报
     * DEVICE_REMOVED）能看出是哪一种失败引出了这一轮重开。设备已经关着时没有移除原因可读，写 S_OK。 */
    if (d->Open) {
        removedReason = mjd_removed_reason(d);
    }
    /* 设备迟迟不回来时这一行每秒遇到一次：只在第一次写出整行，之后只计数（汇总行在关流时给出）。 */
    MjlKey("MjdReopenOwnDevice", "lost",
           "the own device was lost (adapter %lu, luid=%lu-%lu, hr=0x%08lX, removed reason 0x%08lX): closing and "
           "reopening", (unsigned long)ownAdapter, (unsigned long)d->Luid.HighPart,
           (unsigned long)d->Luid.LowPart, (unsigned long)cause, (unsigned long)removedReason);
    if (d->PoolOnRelease != NULL) {
        (void)IMFAsyncCallback_AddRef(d->PoolOnRelease);
        onRelease = d->PoolOnRelease;
    }
    capsWidth = d->PoolWidth != 0u ? d->PoolWidth : d->CapsWidth;
    capsHeight = d->PoolHeight != 0u ? d->PoolHeight : d->CapsHeight;
    mjd_close(d);
    /* mjd_close 把这一份自建设备的记账清掉；重开失败时仍然算自建设备（下一次再试），因此先记回来。 */
    d->OwnDevice = 1;
    d->OwnAdapter = ownAdapter;
    /* 先按建设备一步记；真实的这一路（MjsReopenOwnDevice）在选适配器一步失败时写回 select，
     * 下一条失败原因行因此写出真正失败的那一步。 */
    d->ReopenStep = MJD_STEP_OPEN;
    d->ReopenHr = S_OK;
    if (mjd_use_test_reopen(d)) {
        hr = d->TestDevice->Open(d->TestDeviceContext, d);
    } else {
        /* 真实的这一路（单测的 TestRealReopen 也走这里）：重新选适配器与建设备。选适配器一步失败时
         * 分类要看那一轮的读数，由它给出。成功时 OwnAdapter 是这一次选中的序号：设备重启之后本 GPU
         * 的序号可能变（开发板实测由 1 变为 0），重开行写新的序号。 */
        hr = MjsReopenOwnDevice(d, attrs, capsWidth, capsHeight, &kindOfFailure);
    }
    if (FAILED(hr)) {
        d->CapsValid = 0;
        goto done;
    }
    d->OwnDevice = 1;

    d->ReopenStep = MJD_STEP_CAPS;
    memset(&caps, 0, sizeof(caps));
    hr = mjd_use_test_device(d) ? d->TestDevice->Caps(d->TestDeviceContext, capsWidth, capsHeight, &caps)
                                : mjd_caps_locked(d, capsWidth, capsHeight, &caps);
    d->ReopenCaps = caps;
    if (FAILED(hr)) {
        d->CapsValid = 0;
        goto done;
    }
    d->Caps = caps;
    d->CapsWidth = capsWidth;
    d->CapsHeight = capsHeight;
    if (!mjd_output_type_ok(d, &caps)) {
        d->CapsValid = 0;
        hr = MF_E_UNSUPPORTED_D3D_TYPE;
        goto done;
    }
    if (d->PoolCount != 0u) {
        d->ReopenStep = MJD_STEP_POOL;
        hr = mjd_pool_create(d, d->PoolCount, d->PoolWidth, d->PoolHeight, d->PoolFormat, d->PoolBindFlags,
                             d->PoolMiscFlags, onRelease);
        if (FAILED(hr)) {
            goto done;
        }
    } else if (d->TestPoolSlots != 0u) {
        /* 单测的测试池没有纹理：按同样的份数重建。 */
        d->ReopenStep = MJD_STEP_POOL;
        hr = mjd_test_pool_build(d, d->TestPoolSlots, onRelease);
        if (FAILED(hr)) {
            goto done;
        }
    }
    d->CapsValid = 1;
    {
        char text[80];

        MjsAdapterText((UINT32)d->Luid.HighPart, (UINT32)d->Luid.LowPart, d->OwnAdapterTypeKnown, text,
                       sizeof(text));
        MjlLine("MjdReopenOwnDevice",
                "own device reopened on adapter %lu (%s) after %llu ms and %lu attempt(s): pool %lu with %lu "
                "slot(s)", (unsigned long)d->OwnAdapter, text, (unsigned long long)(GetTickCount64() - d->LostTick),
                (unsigned long)d->ReopenAttempts, (unsigned long)d->Generation, (unsigned long)d->Slots);
    }
    d->LostTick = 0u;
    d->ReopenAttempts = 0u;

done:
    if (FAILED(hr)) {
        /* 失败之后引擎回到一致的状态：关掉重开的设备与池，Open 回 0、OwnDevice 仍是 1、池参数、
         * ReopenTick 与这一轮的记账不动。Open 回 0 之后由 mjpgdec.c 的定时器隔
         * MJD_REOPEN_INTERVAL_MS 再试，其间不要输入；缺了这一步的话 Open 停在 1、Slots 停在 0，
         * 再试时读不出"设备关着"，流就永久停住。
         * 池的回收通知也不能丢：mjd_close 把池连通知一起放掉了，失败之后没有通知的话，下一次重建成
         * 功的池收不到客户归还样本的通知，样本回去之后不再要输入。这里把自己扣住的那一份转交给
         * 引擎（与 mjd_test_device 的 unsupported 一路相同），池建不回来时下一次重建它还在。 */
        d->ReopenHr = hr;
        mjd_close(d);
        d->OwnDevice = 1;
        d->OwnAdapter = ownAdapter;
        d->CapsValid = 0;
        d->PoolOnRelease = onRelease;
        /* 只有"选适配器"一步的分类来自那一轮的读数，其余各步按 MjsReopenKind 的表：读能力一步要看
         * 失败码，建池与建设备两步都是设备还没有回来。 */
        if (d->ReopenStep == MJD_STEP_CAPS) {
            kindOfFailure = MjsReopenKind(NULL, 0u, MJD_STEP_CAPS, hr);
        } else if (d->ReopenStep == MJD_STEP_POOL) {
            kindOfFailure = MjsReopenKind(NULL, 0u, MJD_STEP_POOL, hr);
        }
        if (kindOfFailure != MJD_REOPEN_OUTPUT) {
            /* 设备还没有回来：隔 MJD_REOPEN_INTERVAL_MS 再试。整行只写第一次，之后只计数——设备迟迟
             * 不回来时每秒遇到一次同样的原因，汇总行的次数就是这一类失败的尝试数。 */
            MjlKey("MjdReopenOwnDevice", "reopen-failed",
                   "the own device could not be reopened (step=%s, hr=0x%08lX): the next attempt waits %lu ms",
                   MjsStepName(d->ReopenStep), (unsigned long)hr, (unsigned long)MJD_REOPEN_INTERVAL_MS);
            kindOfFailure = MJD_REOPEN_WAIT;
        }
        if (kind != NULL) {
            *kind = kindOfFailure;
        }
        return hr;
    }
    if (onRelease != NULL) {
        (void)IMFAsyncCallback_Release(onRelease);
    }
    return hr;
}

/* ------------------------------------------------------------------------------------------------
 * 一帧
 * ---------------------------------------------------------------------------------------------- */

/* 一类缓冲：取、核大小、拷入、放回。失败时写一行原因（缓冲名、实际大小、需要的字节数或 HRESULT）。 */
static HRESULT
mjd_put_buffer(MJD *d, D3D11_VIDEO_DECODER_BUFFER_TYPE type, const char *name, const void *source, UINT32 bytes)
{
    UINT32 size = 0u;
    void *data = NULL;
    HRESULT hr;

    hr = mjd_get(d, type, &size, &data);
    if (SUCCEEDED(hr) && (data == NULL || size < bytes)) {
        MjlKey("MjdDecode", "buffer-too-small",
               "the %s decoder buffer is %lu byte(s), %lu byte(s) are needed (hr=S_OK)", name, (unsigned long)size,
               (unsigned long)bytes);
        (void)mjd_release(d, type);
        return E_FAIL;
    }
    if (FAILED(hr)) {
        MjlKey("MjdDecode", "get-buffer", "GetDecoderBuffer(%s) hr=0x%08lX", name, (unsigned long)hr);
        return hr;
    }
    memcpy(data, source, bytes);
    hr = mjd_release(d, type);
    if (FAILED(hr)) {
        MjlKey("MjdDecode", "release-buffer", "ReleaseDecoderBuffer(%s) hr=0x%08lX after %lu byte(s)", name,
               (unsigned long)hr, (unsigned long)bytes);
        return hr;
    }
    return S_OK;
}

/* ------------------------------------------------------------------------------------------------
 * 交出与归还
 * ---------------------------------------------------------------------------------------------- */

/* 为该槽新建一个样本交给调用方：MFCreateTrackedSample 建样本、AddBuffer 装上该槽的缓冲、
 * SetAllocator 装跟踪，然后槽放掉自己那一份缓冲引用（该项置空），缓冲只由样本持有。
 * - 每帧新建样本：样本不复用，上一帧的时间、时长与下游写上的属性不会带到这一帧（IMFSample 只有
 *   Set/GetSampleTime，没有清除时间的方法 [SDK: um/mfobjects.h]）。新建的开销约 1 微秒（电脑实测
 *   mfplat，MFCreateTrackedSample + AddBuffer + SetAllocator，2000 次平均）。
 * - 槽在交出期间不持缓冲：mfplat 的跟踪回调要等样本与它的缓冲都没有外部引用才到达（电脑实测：
 *   另持一份缓冲引用时放掉样本不回调），说明页"放掉样本时回调"的用法因此要求缓冲随样本交出 [参考:
 *   ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:120-122]。
 * - 用 mfplat.dll 的 MFCreateTrackedSample：它与 evr.dll 的 MFCreateVideoSampleFromSurface(NULL)
 *   一样给出不带缓冲、实现 IMFTrackedSample 的样本，而 evr.dll 不在通用驱动允许调用的 API 集合里；
 *   MFCreateSample 建的样本没有 IMFTrackedSample，下游放掉样本时本池收不到回收通知。
 * 槽里的缓冲由 mjd_pool_acquire 在取槽时备好；交出时仍没有缓冲属于簿记出错，写原因并失败。
 * 交出时记下缓冲的地址（不持引用），测试池归还时用它核对（见 mjd_buffer_mismatch）。
 * 失败时写一行原因，缓冲留在槽里。调用者持有引擎锁。 */
static HRESULT
mjd_hand_out(MJD *d, UINT32 slot, IMFSample **out)
{
    IMFTrackedSample *tracked = NULL;
    IMFSample *sample = NULL;
    HRESULT hr;

    if (d->PoolAllocator == NULL || d->States[slot] == NULL) {
        MjlKey("MjdDecode", "no-allocator", "slot %lu of pool %lu has no sample allocator: no sample handed out",
               (unsigned long)slot, (unsigned long)d->Generation);
        return E_UNEXPECTED;
    }
    if (d->Buffers[slot] == NULL) {
        MjlKey("MjdDecode", "no-buffer",
               "slot %lu of pool %lu holds no media buffer at hand-out (the take should have built one): "
               "no sample handed out", (unsigned long)slot, (unsigned long)d->Generation);
        return E_UNEXPECTED;
    }
    hr = MFCreateTrackedSample(&tracked);
    if (SUCCEEDED(hr)) {
        hr = IMFTrackedSample_QueryInterface(tracked, &IID_IMFSample, (void **)&sample);
    }
    if (FAILED(hr)) {
        MjlKey("MjdDecode", "create-sample", "MFCreateTrackedSample for slot %lu of pool %lu hr=0x%08lX",
               (unsigned long)slot, (unsigned long)d->Generation, (unsigned long)hr);
        if (tracked != NULL) {
            IMFTrackedSample_Release(tracked);
        }
        return hr;
    }
    hr = IMFSample_AddBuffer(sample, d->Buffers[slot]);
    if (FAILED(hr)) {
        MjlKey("MjdDecode", "add-buffer", "IMFSample::AddBuffer for slot %lu of pool %lu hr=0x%08lX",
               (unsigned long)slot, (unsigned long)d->Generation, (unsigned long)hr);
    } else {
        hr = IMFTrackedSample_SetAllocator(tracked, &d->PoolAllocator->Iface, &d->States[slot]->Iface);
        if (FAILED(hr)) {
            MjlKey("MjdDecode", "set-allocator",
                   "IMFTrackedSample::SetAllocator for slot %lu of pool %lu hr=0x%08lX", (unsigned long)slot,
                   (unsigned long)d->Generation, (unsigned long)hr);
        }
    }
    IMFTrackedSample_Release(tracked);
    if (FAILED(hr)) {
        /* 没有装上跟踪：放掉即删除，不回调；槽里的缓冲引用没有动。 */
        IMFSample_Release(sample);
        return hr;
    }
    d->HandedOut[slot] = d->Buffers[slot];
    IMFMediaBuffer_Release(d->Buffers[slot]);
    d->Buffers[slot] = NULL;
    *out = sample;
    return S_OK;
}

/* 读出取回的缓冲是哪个纹理的哪一层（在引擎锁外调用）。buffer 为空或没有 IMFDXGIBuffer 时只填
 * 对应的 HRESULT。 */
static void
mjd_buffer_id(IMFMediaBuffer *buffer, MJD_BUFFER_ID *id)
{
    IMFDXGIBuffer *dxgi = NULL;
    ID3D11Texture2D *texture = NULL;

    memset(id, 0, sizeof(*id));
    id->DxgiHr = E_NOINTERFACE;
    id->ResourceHr = E_NOINTERFACE;
    id->IndexHr = E_NOINTERFACE;
    if (buffer == NULL) {
        return;
    }
    id->DxgiHr = IMFMediaBuffer_QueryInterface(buffer, &IID_IMFDXGIBuffer, (void **)&dxgi);
    if (FAILED(id->DxgiHr) || dxgi == NULL) {
        return;
    }
    id->ResourceHr = IMFDXGIBuffer_GetResource(dxgi, &IID_ID3D11Texture2D, (void **)&texture);
    if (SUCCEEDED(id->ResourceHr) && texture != NULL) {
        id->Resource = texture;
        ID3D11Texture2D_Release(texture);
    }
    id->IndexHr = IMFDXGIBuffer_GetSubresourceIndex(dxgi, &id->Index);
    IMFDXGIBuffer_Release(dxgi);
}

/* 取回的缓冲是不是该槽交出的那一层。不是时填不符的一项（名字、读到的值、应有的值）并返回 1。
 * - 真实的池：缓冲要有 IMFDXGIBuffer，GetResource 给的纹理是本池的纹理，GetSubresourceIndex 等于
 *   槽号（层号与槽号相同）。
 * - 测试池（没有纹理）：比缓冲地址与交出时记下的地址。地址不持引用：下游取下本池缓冲后它可能已经
 *   删除，换上的缓冲恰好分到同一地址时这一项无法识别外来缓冲；只有单测用测试池，真实的池按纹理与层号核对。
 * 调用者持有引擎锁，槽号与代号已核过。 */
static int
mjd_buffer_mismatch(const MJD *d, UINT32 slot, const IMFMediaBuffer *buffer, const MJD_BUFFER_ID *id,
                    const char **field, unsigned long long *got, unsigned long long *want)
{
    *want = 0u;
    if (d->PoolTexture == NULL) {
        *field = "buffer address (test pool)";
        *got = (unsigned long long)(ULONG_PTR)buffer;
        *want = (unsigned long long)(ULONG_PTR)d->HandedOut[slot];
        return (const void *)buffer != d->HandedOut[slot];
    }
    if (FAILED(id->DxgiHr)) {
        *field = "QueryInterface(IMFDXGIBuffer) hr";
        *got = (unsigned long long)(ULONG)id->DxgiHr;
        return 1;
    }
    if (FAILED(id->ResourceHr) || id->Resource == NULL) {
        *field = "IMFDXGIBuffer::GetResource(ID3D11Texture2D) hr";
        *got = (unsigned long long)(ULONG)id->ResourceHr;
        return 1;
    }
    if (id->Resource != (const void *)d->PoolTexture) {
        *field = "resource";
        *got = (unsigned long long)(ULONG_PTR)id->Resource;
        *want = (unsigned long long)(ULONG_PTR)d->PoolTexture;
        return 1;
    }
    if (FAILED(id->IndexHr)) {
        *field = "IMFDXGIBuffer::GetSubresourceIndex hr";
        *got = (unsigned long long)(ULONG)id->IndexHr;
        return 1;
    }
    if (id->Index != slot) {
        *field = "subresource index";
        *got = id->Index;
        *want = slot;
        return 1;
    }
    return 0;
}

/* 跟踪样本的回调交回该槽的缓冲：代号相符、缓冲是该槽的那一层、槽里空着时放回该槽（接管 *buffer
 * 的引用，*buffer 置空）；代号不符（旧池、池已关）或不是本层的缓冲时 *buffer 原样留给调用方放掉，
 * 后者写一行原因（不符的一项、读到的值与应有的值）。槽随后标成空闲；槽里没有缓冲时下次取槽由
 * mjd_slot_buffer 按该层重建。调用者持有引擎锁。 */
static void
mjd_buffer_back(MJD *d, UINT32 slot, UINT32 generation, IMFMediaBuffer **buffer, const MJD_BUFFER_ID *id)
{
    const char *field = "";
    unsigned long long got = 0u, want = 0u;

    if (slot >= MJD_MAX_SLOTS || slot >= d->Slots || generation != d->SlotGenerations[slot]) {
        MjlVerbose("MjdSampleGone", "the buffer of slot %lu (pool %lu) is not taken back (current pool %lu, "
                   "%lu slot(s)): released only", (unsigned long)slot, (unsigned long)generation,
                   (unsigned long)d->Generation, (unsigned long)d->Slots);
        return;
    }
    if (*buffer != NULL && mjd_buffer_mismatch(d, slot, *buffer, id, &field, &got, &want)) {
        MjlKey("MjdSampleGone", "foreign-buffer",
               "slot %lu of pool %lu came back with a buffer that is not its layer: %s=0x%llx, want 0x%llx; "
               "that buffer is released, the next take builds a new buffer for the layer", (unsigned long)slot,
               (unsigned long)generation, field, got, want);
    } else if (*buffer != NULL && d->Buffers[slot] == NULL) {
        d->Buffers[slot] = *buffer;
        *buffer = NULL;
    }
    d->HandedOut[slot] = NULL;
    MjdSampleGone(d, slot, generation);
}

/* 把这一帧的槽标成空闲（解码失败或不交出样本时）。槽号越界时不读槽数组。调用者持有引擎锁。 */
static void
mjd_slot_free(MJD *d, UINT32 slot)
{
    if (slot < MJD_MAX_SLOTS) {
        MjdSampleGone(d, slot, d->SlotGenerations[slot]);
    }
}

/* 备好该槽的媒体缓冲：上一个样本归还时没有带回本层的缓冲（下游取下或换掉了）时，真实的池按该层
 * 重建一个 DXGI 缓冲；测试池没有纹理可建。在解码之前做，备不好时这一帧不必解。失败时写原因（同一
 * 原因只写第一次）、槽不动。调用者持有引擎锁。 */
static HRESULT
mjd_slot_buffer(MJD *d, UINT32 slot)
{
    IMFMediaBuffer *buffer = NULL;
    HRESULT hr;

    if (d->Buffers[slot] != NULL) {
        return S_OK;
    }
    if (d->PoolTexture == NULL) {
        MjlKey("MjdPoolAcquire", "no-buffer",
               "slot %lu of pool %lu holds no media buffer (the last sample came back without its buffer) and "
               "the test pool has no texture to build one: the frame is dropped", (unsigned long)slot,
               (unsigned long)d->Generation);
        return E_UNEXPECTED;
    }
    hr = MFCreateDXGISurfaceBuffer(&IID_ID3D11Texture2D, (IUnknown *)d->PoolTexture, slot, FALSE, &buffer);
    if (FAILED(hr) || buffer == NULL) {
        MjlKey("MjdPoolAcquire", "create-surface-buffer",
               "MFCreateDXGISurfaceBuffer for layer %lu of pool %lu (the last sample came back without its "
               "buffer) hr=0x%08lX buffer=%s: the frame is dropped", (unsigned long)slot,
               (unsigned long)d->Generation, (unsigned long)hr, buffer != NULL ? "set" : "NULL");
        if (buffer != NULL) {
            IMFMediaBuffer_Release(buffer);
        }
        return FAILED(hr) ? hr : E_FAIL;
    }
    d->Buffers[slot] = buffer;
    MjlVerbose("MjdPoolAcquire", "slot %lu of pool %lu: a new media buffer is built for its layer",
               (unsigned long)slot, (unsigned long)d->Generation);
    return S_OK;
}

/* 取一个空闲槽、备好它的媒体缓冲并标成忙。某个空闲槽的缓冲备不好时它保持空闲、接着试下一个空闲槽：
 * 某一层持续无法创建缓冲时其它层仍然可用，不至于此后每帧都丢。没有空闲槽时写原因并返回
 * MF_E_NOTACCEPTING；空闲槽全都备不好缓冲时返回第一次失败的 HRESULT（各槽的原因 mjd_slot_buffer
 * 已写）。调用者持有引擎锁。 */
static HRESULT
mjd_pool_acquire(MJD *d, UINT32 *slot)
{
    UINT32 i;
    HRESULT hr;
    HRESULT first = S_OK;

    for (i = 0u; i < d->Slots; i++) {
        if (!d->Busy[i]) {
            hr = mjd_slot_buffer(d, i);
            if (FAILED(hr)) {
                if (SUCCEEDED(first)) {
                    first = hr;
                }
                continue;
            }
            d->Busy[i] = 1;
            if (d->FreeSlots > 0u) {
                d->FreeSlots--;
            }
            *slot = i;
            MjlVerbose("MjdPoolAcquire", "slot %lu of pool %lu taken, %lu free", (unsigned long)i,
                       (unsigned long)d->Generation, (unsigned long)d->FreeSlots);
            return S_OK;
        }
    }
    if (FAILED(first)) {
        return first;
    }
    MjlKey("MjdPoolAcquire", "pool-full",
           "no free slot in a pool of %lu slot(s): every sample is with the decoder or downstream",
           (unsigned long)d->Slots);
    return MF_E_NOTACCEPTING;
}

/* ------------------------------------------------------------------------------------------------
 * 一帧
 * ---------------------------------------------------------------------------------------------- */

/* 一帧的全部步骤。*slot 是调用方取到的槽；TestDevice 发现设备换过时旧池（连同这个槽）已作废、池已
 * 重建，这一帧从新池重新取槽并改写 *slot：新池的槽都标成空闲，沿用旧槽号会让下一帧取到同一个槽，
 * 两帧写同一层纹理。DecoderBeginFrame 成功之后的失败都调用一次 DecoderEndFrame 收尾；失败时槽位
 * 归还（这一帧按丢帧处理，异步处理只计数）。 */
static HRESULT
mjd_decode(MJD *d, UINT32 *slotInOut, const MJP_FRAME *f, const uint8_t *bits, IMFSample **out, BOOL *changed)
{
    DXVA_PicParams_MJPEG picture;
    D3D11_VIDEO_DECODER_BUFFER_DESC descriptors[4];
    ID3D11VideoDecoderOutputView *view = NULL;
    const GUID *profile;
    UINT32 count = 0u, slot, oldGeneration;
    HRESULT hr;

    if (out != NULL) {
        *out = NULL;
    }
    if (d == NULL || slotInOut == NULL || f == NULL || bits == NULL) {
        return E_POINTER;
    }
    slot = *slotInOut;
    oldGeneration = d->Generation;
    hr = mjd_test_device(d, changed);
    if (FAILED(hr)) {
        mjd_slot_free(d, slot);
        return hr;
    }
    if (*changed && d->Generation != oldGeneration) {
        UINT32 oldSlot = slot;

        hr = mjd_pool_acquire(d, &slot);
        if (FAILED(hr)) {
            MjlKey("MjdDecode", "device-change-no-slot",
                   "the device changed while slot %lu of pool %lu was taken: the new pool %lu of %lu slot(s) "
                   "has no free slot, the frame is dropped", (unsigned long)oldSlot, (unsigned long)oldGeneration,
                   (unsigned long)d->Generation, (unsigned long)d->Slots);
            return hr;
        }
        *slotInOut = slot;
        MjlLine("MjdDecode", "the device changed: the frame moves from slot %lu of pool %lu to slot %lu of pool %lu",
                (unsigned long)oldSlot, (unsigned long)oldGeneration, (unsigned long)slot,
                (unsigned long)d->Generation);
    }
    profile = MjpProfile(f->Sampling);
    hr = mjd_ensure_decoder(d, profile, f->Width, f->Height, d->PoolFormat);
    if (FAILED(hr)) {
        mjd_slot_free(d, slot);
        return hr;
    }
    hr = mjd_view(d, slot, profile, &view);
    if (FAILED(hr)) {
        mjd_slot_free(d, slot);
        return hr;
    }

    /* 图像参数的反馈号由引擎按帧给：从 1 起加 1，回绕时跳过 0。 */
    picture = f->Pp;
    picture.statusReportFeedbackNumber = d->Feedback;
    d->Feedback++;
    if (d->Feedback == 0u) {
        d->Feedback = 1u;
    }

    hr = mjd_begin(d, view);
    if (FAILED(hr)) {
        MjlKey("MjdDecode", "begin-frame", "DecoderBeginFrame (%s %lux%lu) hr=0x%08lX",
               mjd_profile_name(mjd_profile_index(profile)), (unsigned long)f->Width, (unsigned long)f->Height,
               (unsigned long)hr);
        mjd_slot_free(d, slot);
        return hr;
    }
    memset(descriptors, 0, sizeof(descriptors));

    hr = mjd_put_buffer(d, D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, "PICTURE_PARAMETERS", &picture,
                        (UINT32)sizeof(picture));
    if (SUCCEEDED(hr)) {
        descriptors[count].BufferType = D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS;
        descriptors[count].DataSize = (UINT)sizeof(picture);
        count++;
    }
    if (SUCCEEDED(hr) && f->HaveQm) {
        hr = mjd_put_buffer(d, D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX, "INVERSE_QUANTIZATION_MATRIX",
                            &f->Qm, (UINT32)sizeof(f->Qm));
        if (SUCCEEDED(hr)) {
            descriptors[count].BufferType = D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX;
            descriptors[count].DataSize = (UINT)sizeof(f->Qm);
            count++;
        }
    }
    if (SUCCEEDED(hr) && f->HaveHuff) {
        hr = mjd_put_buffer(d, D3D11_VIDEO_DECODER_BUFFER_HUFFMAN_TABLE, "HUFFMAN_TABLE", &f->Huff,
                            (UINT32)sizeof(f->Huff));
        if (SUCCEEDED(hr)) {
            descriptors[count].BufferType = D3D11_VIDEO_DECODER_BUFFER_HUFFMAN_TABLE;
            descriptors[count].DataSize = (UINT)sizeof(f->Huff);
            count++;
        }
    }
    if (SUCCEEDED(hr)) {
        hr = mjd_put_buffer(d, D3D11_VIDEO_DECODER_BUFFER_BITSTREAM, "BITSTREAM", bits, f->Bytes);
        if (SUCCEEDED(hr)) {
            descriptors[count].BufferType = D3D11_VIDEO_DECODER_BUFFER_BITSTREAM;
            descriptors[count].DataSize = (UINT)f->Bytes;
            count++;
        }
    }
    if (SUCCEEDED(hr)) {
        hr = mjd_submit(d, count, descriptors);
        if (FAILED(hr)) {
            MjlKey("MjdDecode", "submit-failed",
                   "SubmitDecoderBuffers with %lu buffer(s) (%s %lux%lu) hr=0x%08lX", (unsigned long)count,
                   mjd_profile_name(mjd_profile_index(profile)), (unsigned long)f->Width,
                   (unsigned long)f->Height, (unsigned long)hr);
        }
    }
    if (FAILED(hr)) {
        (void)mjd_end(d);
        mjd_slot_free(d, slot);
        return hr;
    }
    hr = mjd_end(d);
    if (FAILED(hr)) {
        MjlKey("MjdDecode", "end-frame", "DecoderEndFrame (%s %lux%lu) hr=0x%08lX",
               mjd_profile_name(mjd_profile_index(profile)), (unsigned long)f->Width, (unsigned long)f->Height,
               (unsigned long)hr);
        mjd_slot_free(d, slot);
        return hr;
    }
    if (out != NULL) {
        hr = mjd_hand_out(d, slot, out);
        if (FAILED(hr)) {
            mjd_slot_free(d, slot);
            return hr;
        }
    } else {
        /* 没有样本交给调用方（模拟接口，或调用方不要样本）：槽当场归还。 */
        mjd_slot_free(d, slot);
    }
    MjlVerbose("MjdDecode", "%s %lux%lu slot %lu submitted with %lu buffer(s), feedback %lu",
               mjd_profile_name(mjd_profile_index(profile)), (unsigned long)f->Width, (unsigned long)f->Height,
               (unsigned long)slot, (unsigned long)count, (unsigned long)picture.statusReportFeedbackNumber);
    return S_OK;
}

/* ------------------------------------------------------------------------------------------------
 * 建锁、放锁
 * ---------------------------------------------------------------------------------------------- */

void
MjdInit(MJD *d)
{
    memset(d, 0, sizeof(*d));
    InitializeCriticalSection(&d->Lock);
    d->Feedback = 1u;
}

void
MjdFini(MJD *d)
{
    MjdClose(d);
    DeleteCriticalSection(&d->Lock);
}

/* ------------------------------------------------------------------------------------------------
 * 公开接口：取引擎锁后调用上面各节
 * ---------------------------------------------------------------------------------------------- */

HRESULT
MjdOpen(MJD *d, IMFDXGIDeviceManager *mgr)
{
    HRESULT hr;

    if (d == NULL) {
        return E_POINTER;
    }
    EnterCriticalSection(&d->Lock);
    if (mjd_use_test_device(d)) {
        hr = d->Open ? S_OK : d->TestDevice->Open(d->TestDeviceContext, d);
    } else {
        hr = mjd_open(d, mgr);
    }
    LeaveCriticalSection(&d->Lock);
    return hr;
}

HRESULT
MjdCaps(MJD *d, UINT32 w, UINT32 h, MJD_CAPS *caps)
{
    MJD_CAPS local;
    HRESULT hr;

    if (d == NULL || caps == NULL) {
        return E_POINTER;
    }
    EnterCriticalSection(&d->Lock);
    memset(&local, 0, sizeof(local));
    hr = mjd_use_test_device(d) ? d->TestDevice->Caps(d->TestDeviceContext, w, h, &local)
                                : mjd_caps_locked(d, w, h, &local);
    *caps = local;
    if (SUCCEEDED(hr)) {
        d->Caps = local;
        d->CapsWidth = w;
        d->CapsHeight = h;
        d->CapsValid = 1;
    } else {
        /* 读数不成立时不让旧的读数留下：输出可用类型与 SetOutputType 按 CapsValid 判定。 */
        d->CapsValid = 0;
    }
    LeaveCriticalSection(&d->Lock);
    return hr;
}

HRESULT
MjdEnsureDecoder(MJD *d, const GUID *profile, UINT32 w, UINT32 h, DXGI_FORMAT fmt)
{
    HRESULT hr;

    if (d == NULL || profile == NULL) {
        return E_POINTER;
    }
    EnterCriticalSection(&d->Lock);
    hr = mjd_ensure_decoder(d, profile, w, h, fmt);
    LeaveCriticalSection(&d->Lock);
    return hr;
}

HRESULT
MjdPoolCreate(MJD *d, UINT32 count, UINT32 w2, UINT32 h2, DXGI_FORMAT fmt, UINT32 bindFlags,
              UINT32 miscFlags, IMFAsyncCallback *onRelease)
{
    HRESULT hr;

    if (d == NULL) {
        return E_POINTER;
    }
    EnterCriticalSection(&d->Lock);
    hr = mjd_pool_create(d, count, w2, h2, fmt, bindFlags, miscFlags, onRelease);
    if (SUCCEEDED(hr)) d->RebuildHr = S_OK;
    LeaveCriticalSection(&d->Lock);
    return hr;
}

HRESULT
MjdPoolAcquire(MJD *d, UINT32 *slot)
{
    HRESULT hr;

    if (d == NULL || slot == NULL) {
        return E_POINTER;
    }
    EnterCriticalSection(&d->Lock);
    hr = mjd_pool_acquire(d, slot);
    LeaveCriticalSection(&d->Lock);
    return hr;
}

HRESULT
MjdDecode(MJD *d, UINT32 *slot, const MJP_FRAME *f, const uint8_t *bits, IMFSample **out)
{
    BOOL changed = FALSE;
    HRESULT hr;

    if (d == NULL) {
        return E_POINTER;
    }
    EnterCriticalSection(&d->Lock);
    hr = mjd_decode(d, slot, f, bits, out, &changed);
    LeaveCriticalSection(&d->Lock);
    return hr;
}

HRESULT
MjdTestDevice(MJD *d, BOOL *changed)
{
    HRESULT hr;

    if (d == NULL || changed == NULL) {
        return E_POINTER;
    }
    EnterCriticalSection(&d->Lock);
    hr = mjd_test_device(d, changed);
    LeaveCriticalSection(&d->Lock);
    return hr;
}

HRESULT
MjdReopenOwnDevice(MJD *d, IMFAttributes *attrs, HRESULT cause, int *kind)
{
    HRESULT hr;

    if (d == NULL) {
        return E_POINTER;
    }
    EnterCriticalSection(&d->Lock);
    hr = mjd_reopen_own_device(d, attrs, cause, kind);
    LeaveCriticalSection(&d->Lock);
    return hr;
}

void
MjdClose(MJD *d)
{
    if (d == NULL) {
        return;
    }
    EnterCriticalSection(&d->Lock);
    mjd_close(d);
    LeaveCriticalSection(&d->Lock);
}

void
MjdSampleGone(MJD *d, UINT32 slot, UINT32 generation)
{
    if (d == NULL) {
        return;
    }
    EnterCriticalSection(&d->Lock);
    if (slot < d->Slots && d->Busy[slot] && generation == d->SlotGenerations[slot]) {
        d->Busy[slot] = 0;
        d->FreeSlots++;
        MjlVerbose("MjdSampleGone", "slot %lu is free again (%lu of %lu)", (unsigned long)slot,
                   (unsigned long)d->FreeSlots, (unsigned long)d->Slots);
    } else if (slot >= MJD_MAX_SLOTS) {
        /* 回调的槽号来自每槽状态对象；越界时不再读 SlotGenerations 与 Busy（数组只有 MJD_MAX_SLOTS 项）。 */
        MjlVerbose("MjdSampleGone", "slot %lu is outside the %lu slot(s) of any pool: released only",
                   (unsigned long)slot, (unsigned long)MJD_MAX_SLOTS);
    } else if (generation != d->SlotGenerations[slot]) {
        MjlVerbose("MjdSampleGone", "the sample of slot %lu (pool %lu) belongs to an earlier pool (current %lu): "
                   "released only", (unsigned long)slot, (unsigned long)generation, (unsigned long)d->Generation);
    }
    LeaveCriticalSection(&d->Lock);

}

/* ------------------------------------------------------------------------------------------------
 * 单测注入
 * ---------------------------------------------------------------------------------------------- */

void
MjdSetTestCalls(MJD *d, const MJD_CALLS *calls, void *context)
{
    if (d == NULL) {
        return;
    }
    EnterCriticalSection(&d->Lock);
    d->TestCalls = calls;
    d->TestCallContext = context;
    LeaveCriticalSection(&d->Lock);
}

void
MjdSetTestFactory(MJD *d, const MJD_DECODER_FACTORY *factory, void *context)
{
    if (d == NULL) {
        return;
    }
    EnterCriticalSection(&d->Lock);
    d->TestFactory = factory;
    d->TestFactoryContext = context;
    LeaveCriticalSection(&d->Lock);
}

void
MjdSetTestDevice(MJD *d, const MJD_TEST_DEVICE *test, void *context)
{
    if (d == NULL) {
        return;
    }
    EnterCriticalSection(&d->Lock);
    d->TestDevice = test;
    d->TestDeviceContext = context;
    LeaveCriticalSection(&d->Lock);
}

HRESULT
MjdTestPool(MJD *d, UINT32 slots, DXGI_FORMAT fmt, IMFAsyncCallback *onRelease)
{
    HRESULT hr;

    if (d == NULL) {
        return E_POINTER;
    }
    if (slots == 0u || slots > MJD_MAX_SLOTS) {
        return E_INVALIDARG;
    }
    EnterCriticalSection(&d->Lock);
    hr = mjd_test_pool_build(d, slots, onRelease);
    if (SUCCEEDED(hr)) d->RebuildHr = S_OK;
    d->PoolFormat = fmt;
    /* 没有纹理：PoolCount 留 0，设备更换后 mjd_test_device 按 TestPoolSlots 重建这个测试池。 */
    d->PoolCount = 0u;
    d->PoolWidth = 0u;
    d->PoolHeight = 0u;
    LeaveCriticalSection(&d->Lock);
    return hr;
}

void
MjdSetTestSystemCopy(MJD *d, MJD_SYSTEM_COPY copy, void *context)
{
    if (d == NULL) {
        return;
    }
    EnterCriticalSection(&d->Lock);
    d->TestSystemCopy = copy;
    d->TestSystemCopyContext = context;
    LeaveCriticalSection(&d->Lock);
}

void
MjdSetTestPoolResult(MJD *d, HRESULT hr)
{
    if (d == NULL) {
        return;
    }
    EnterCriticalSection(&d->Lock);
    d->TestPoolHr = hr;
    LeaveCriticalSection(&d->Lock);
}

void
MjdSetTestRealReopen(MJD *d, int on)
{
    if (d == NULL) {
        return;
    }
    EnterCriticalSection(&d->Lock);
    d->TestRealReopen = on != 0;
    LeaveCriticalSection(&d->Lock);
}

void
MjdSetTestAdapters(MJD *d, MJD_TEST_ADAPTERS *test)
{
    if (d == NULL) {
        return;
    }
    EnterCriticalSection(&d->Lock);
    d->TestAdapters = test;
    LeaveCriticalSection(&d->Lock);
}


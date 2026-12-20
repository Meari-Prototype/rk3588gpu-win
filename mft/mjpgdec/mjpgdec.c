/*
 * 硬件 MJPEG 解码 MFT：进程内的 COM 类、类工厂、IMFTransform 的同步部分与异步处理。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 一个对象实现三个接口：
 * - IMFTransform：属性仓、流信息、媒体类型的协商（规则在 mjpgtypes.h）、ProcessMessage 的状态、
 *   ProcessInput 与 ProcessOutput 的异步处理（一帧一取、背压、排空、清空、标记与格式变化）。
 * - IMFMediaEventGenerator：四个方法转给 MFCreateEventQueue 建的标准事件队列。
 * - IMFShutdown：Shutdown 关掉事件队列；GetShutdownStatus 在 Shutdown 之前回 MF_E_INVALIDREQUEST、
 *   之后回答 MFSHUTDOWN_COMPLETED。
 * QueryInterface 只认这三个接口与 IUnknown。
 *
 * 异步规则按异步 MFT 的说明页：需要输入的计数 0/1、END_OF_STREAM 之前与之后不发需要输入、
 * ProcessOutput 只对应已发的 METransformHaveOutput、DRAIN 之后到下一个 START_OF_STREAM 不发。
 * 事件在对象锁之外入队；样本回收回调在任意线程上到达时只在锁里改状态，出锁后再发事件。
 * 规则见"异步处理"一节 [VID-ENC-MJMFT]。
 * 自建设备丢失而当场重开不成时，由一个线程池定时器每隔 MJD_REOPEN_INTERVAL_MS 再试一次，其间不要
 * 输入；回调与样本回收回调一样在锁里改状态、出锁后发事件（"设备丢失"一节 [VID-ENC-MJMFT]）。
 *
 * 对象是异步硬件 MFT：创建时在属性仓写 MF_TRANSFORM_ASYNC、MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE、
 * MF_SA_D3D11_AWARE、MFT_ENUM_HARDWARE_URL_Attribute、MFT_ENUM_HARDWARE_VENDOR_ID_Attribute。
 * 客户端把 MF_TRANSFORM_ASYNC_UNLOCK 置 1 之前，除 GetAttributes、GetInputAvailableType、
 * GetStreamCount、GetStreamIDs 外的 IMFTransform 方法返回 MF_E_TRANSFORM_ASYNC_LOCKED
 * （解码器不享有编码器的 GetOutputCurrentType、SetOutputType 两项例外）。
 * 规则见"硬件解码 MFT 的规则"一节 [VID-ENC-MJMFT]。
 *
 * 一个 CRITICAL_SECTION 保护对象的全部状态；事件队列自带锁，事件生成器的四个方法不取对象锁。
 * DllRegisterServer、DllUnregisterServer 不注册任何东西：本 MFT 由驱动包的 INF 注册。
 *
 * 例外：编 mjpgtool.exe 时定义 MJD_TOOL，本文件的导出与 DllMain 不编进去（可执行文件没有导出），
 * 单测仍能调用同一个文件里的类工厂与对象。
 */
#include "mjpglog.h"
#include "mjpgreg.h"
#include "mjpgdev.h"
#include "mjpgtypes.h"

#include <windows.h>
#include <combaseapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <mferror.h>

#include <string.h>

/* CLASS_E_CLASSNOTAVAILABLE (0x80040111) 在 winerror.h；SELFREG_E_CLASS (0x80040201) 在
 * olectl.h。olectl.h 在 /W4 下报 C4201（无名称的联合），因此按 umdfwd\mftshim.c 的写法
 * 直接写常量。 */
#define MJD_CLASS_E_CLASSNOTAVAILABLE ((HRESULT)0x80040111L)
#define MJD_SELFREG_E_CLASS ((HRESULT)0x80040201L)

/* 进程内的对象数与锁数。DllCanUnloadNow 只在两者都为 0 时返回 S_OK。
 * 对象数由类工厂创建的 IMFTransform 个数计；锁数由类工厂的 LockServer 计。 */
static volatile LONG g_object_count;
static volatile LONG g_lock_count;

void MjpgdecObjectAdd(void)
{
    (void)InterlockedIncrement(&g_object_count);
}

void MjpgdecObjectRemove(void)
{
    (void)InterlockedDecrement(&g_object_count);
}

void MjpgdecLockAdd(void)
{
    (void)InterlockedIncrement(&g_lock_count);
}

void MjpgdecLockRemove(void)
{
    (void)InterlockedDecrement(&g_lock_count);
}

/* ------------------------------------------------------------------------------------------------
 * 对象
 * ---------------------------------------------------------------------------------------------- */

/* 对象锁内攒下要发的事件，出锁后再入队。事件队列自带锁，入队可能回调到下游，锁内入队会自锁。 */
typedef struct MJD_EVENTS {
    UINT32    NeedInput;      /* 发几个 METransformNeedInput（至多 1） */
    UINT32    HaveOutput;     /* 发几个 METransformHaveOutput（格式变化时也发一个） */
    UINT32    DrainComplete;  /* 发一个 METransformDrainComplete */
    UINT32    Marker;         /* 发一个 METransformMarker，值取 MarkerValue */
    ULONG_PTR MarkerValue;    /* MFT_MESSAGE_COMMAND_MARKER 的 ulParam */
    UINT32    Error;          /* 发一个 MEError，状态取 ErrorHr */
    HRESULT   ErrorHr;
} MJD_EVENTS;

typedef struct MJD_OBJECT {
    IMFTransform          Iface;            /* 第一个接口：QueryInterface 回答 IUnknown 与 IMFTransform */
    IMFMediaEventGenerator Events;
    IMFShutdown           Shutdown;
    volatile LONG         Refs;
    CRITICAL_SECTION      Lock;
    IMFAttributes        *Attrs;            /* 自身属性仓：五项，见文件头 */
    IMFAttributes        *OutputStreamAttrs;/* 输出流属性仓：客户端在这里放样本池的两个属性 */
    IMFMediaEventQueue   *EventQueue;
    IMFMediaType         *InputType;
    IMFMediaType         *OutputType;
    IMFDXGIDeviceManager *DeviceManager;    /* SET_D3D_MANAGER 存下的设备管理器 */
    MJD                   Dev;              /* D3D11 解码引擎（mjpgdev.h）；没有设备管理器时不开 */
    IMFAsyncCallback      PoolReleaseCb;    /* 池的样本回收通知（嵌入，引用计数转给本对象） */
    UINT32                InputWidth;       /* 当前输入类型的宽高（像素） */
    UINT32                InputHeight;
    MJT_GEOM              OutputGeom;       /* 当前输出类型的几何 */

    /* 异步处理的状态。对象锁保护以下全部项。 */
    IMFSample            *Pending[MJD_MAX_SLOTS]; /* 已解完等待取走的输出样本（环形队列） */
    UINT32                PendingHead;      /* 队列头（下一个取出的下标） */
    UINT32                PendingSamples;   /* 队列里的样本数（PendingOutput 另含一个格式变化的占位） */
    UINT32                PendingOutput;    /* 已发 HaveOutput、客户还没取走的个数 */
    UINT32                NeedInputPending; /* 已发未应答的 METransformNeedInput 计数（0 或 1） */
    BOOL                  AcceptNeedInput;  /* START_OF_STREAM 之后为真；END_OF_STREAM、DRAIN、FLUSH 清掉 */
    BOOL                  SuspendedWaitsForSlot; /* 已按新输出类型取槽，但池暂满 */
    BOOL                  FormatChangePending; /* 已发的 HaveOutput 是格式变化，客户 ProcessOutput 得到 STREAM_CHANGE */
    BOOL                  DrainFinal;       /* DRAIN 已收到、待取队列还没空，清空时发 DrainComplete */
    BOOL                  NextDiscontinuity;/* 下一个交出的输出样本设 MFSampleExtension_Discontinuity */
    BOOL                  Nv12Only;         /* 输出不再给 YUY2（YUY2 输出遇到非 4:2:2 帧之后） */
    BOOL                  LostReported;     /* 用客户的设备管理器时已为这一轮设备丢失发过 MEError */
    BOOL                  ResumeNeedInput;  /* 客户换设备（交来另一份管理器）之后，池建好时恢复要输入 */
    /* 自建设备丢失之后在等它回来：重开失败（设备还没有回来）时置位并设定 ReopenTimer，隔
     * MJD_REOPEN_INTERVAL_MS 在线程池线程上再试一次；置位期间不要输入。重开成功、设备回来了而不再给出
     * 当前输出（发 MEError）、客户交来设备管理器与 Shutdown 时清掉。 */
    BOOL                  WaitingDevice;
    PTP_TIMER             ReopenTimer;      /* 创建对象时建，最后一个引用放掉时等回调结束再关 */

    /* 挂起的一帧：SOF 尺寸或采样变化时先不解码，等客户 SetOutputType 之后按新类型解 */
    BOOL                  Suspended;
    MJP_FRAME             SuspendedFrame;
    uint8_t              *SuspendedBits;
    UINT32                SuspendedBytes;
    LONGLONG              SuspendedTime;
    BOOL                  HasSuspendedTime;
    LONGLONG              SuspendedDuration;
    BOOL                  HasSuspendedDuration;

    BOOL                  Streaming;
    BOOL                  Draining;
    BOOL                  ShutDown;
} MJD_OBJECT;

static MJD_OBJECT *mjd_from_transform(IMFTransform *This)
{
    return CONTAINING_RECORD(This, MJD_OBJECT, Iface);
}

static MJD_OBJECT *mjd_from_events(IMFMediaEventGenerator *This)
{
    return CONTAINING_RECORD(This, MJD_OBJECT, Events);
}

static MJD_OBJECT *mjd_from_shutdown(IMFShutdown *This)
{
    return CONTAINING_RECORD(This, MJD_OBJECT, Shutdown);
}

static MJD_OBJECT *mjd_from_release_cb(IMFAsyncCallback *This)
{
    return CONTAINING_RECORD(This, MJD_OBJECT, PoolReleaseCb);
}

static ULONG mjd_addref(MJD_OBJECT *o);
static ULONG mjd_release(MJD_OBJECT *o);
static void mjd_stop_reopen(MJD_OBJECT *o);

/* GUID 转成窄字符串，供日志写出字段取值；失败时写空串。 */
static void mjd_guid_text(const GUID *guid, char *buf, size_t cb)
{
    WCHAR w[64];
    size_t i, n = 0;

    buf[0] = 0;
    if (StringFromGUID2(guid, w, (int)(sizeof(w) / sizeof(w[0]))) <= 0) return;
    for (i = 0; w[i] && n + 1 < cb; i++) buf[n++] = (char)w[i];
    buf[n] = 0;
}

/* 两个 UINT32 打包进一个 UINT64 属性，高 32 位在前。MFSetAttributeSize、MFGetAttributeRatio
 * 一类的辅助函数只在 mfapi.h 的 C++ 段里定义（参数按 C++ 的成员调用写法），C 里自己打包：
 * 帧尺寸与帧率、宽高比都是这个布局。媒体类型在 C 里是与 IMFAttributes 布局相同的另一种类型，
 * 属性方法按 IMFAttributes 调用。 */
static HRESULT mjd_set_pair(IMFMediaType *type, REFGUID key, UINT32 high, UINT32 low)
{
    return IMFAttributes_SetUINT64((IMFAttributes *)type, key, ((UINT64)high << 32) | (UINT64)low);
}

static HRESULT mjd_get_pair(IMFMediaType *type, REFGUID key, UINT32 *high, UINT32 *low)
{
    UINT64 value = 0;
    HRESULT hr = IMFAttributes_GetUINT64((IMFAttributes *)type, key, &value);

    if (SUCCEEDED(hr)) {
        *high = (UINT32)(value >> 32);
        *low = (UINT32)(value & 0xFFFFFFFFu);
    }
    return hr;
}

/* 读一个 UINT32 属性；缺失时给缺省值（调用方按属性缺失处理）。 */
static UINT32 mjd_get_uint32(IMFMediaType *type, REFGUID key, UINT32 fallback)
{
    UINT32 value = 0;

    if (IMFAttributes_GetUINT32((IMFAttributes *)type, key, &value) != S_OK) return fallback;
    return value;
}

/* 客户端是否已解锁；调用者持有对象锁。属性缺失按未解锁算。 */
static HRESULT mjd_unlocked(MJD_OBJECT *o)
{
    UINT32 value = 0;

    if (IMFAttributes_GetUINT32(o->Attrs, &MF_TRANSFORM_ASYNC_UNLOCK, &value) == S_OK && value != 0) {
        return S_OK;
    }
    return MF_E_TRANSFORM_ASYNC_LOCKED;
}

static HRESULT mjd_check_shutdown(MJD_OBJECT *o)
{
    return o->ShutDown ? MF_E_SHUTDOWN : S_OK;
}

/* 输出类型可用列表里有没有 YUY2：有设备读数时按设备报的 4:2:2 输出判定；没有设备读数时（设备没
 * 打开，只在单测里出现）给这一项，不预判。YUY2 输出遇到非 4:2:2 的帧之后（Nv12Only）不再给这一项：
 * 采样变化按格式变化处理，再切回来要客户重新协商。 */
static int mjd_d3d_supports_yuy2(MJD_OBJECT *o)
{
    if (o->Nv12Only) {
        return 0;
    }
    return !o->Dev.CapsValid || o->Dev.Caps.Yuy2;
}

/* 输入类型在设备上有没有相配的解码 profile 与配置。有设备管理器时开设备并读能力，失败按说明页的
 * 回退规则返回 MF_E_UNSUPPORTED_D3D_TYPE（拓扑随后发空的设备管理器重新协商）；没有设备管理器时
 * 自建一个设备（mjpgdev.h 的 MjsOpenOwnDevice：按 MFT_ENUM_ADAPTER_LUID 或 DXGI 次序选适配器），
 * 没有适配器报 MJPEG 解码 profile 时返回 MF_E_INVALIDMEDIATYPE，让拓扑选系统自带的软件解码器。 */
static HRESULT mjd_check_d3d_input(MJD_OBJECT *o, UINT32 width, UINT32 height)
{
    MJD_CAPS caps;
    HRESULT hr;

    if (o->DeviceManager == NULL) {
#ifdef MJD_TOOL
        /* 单测工具里的对象不建自建设备：本机没有报 MJPEG 解码 profile 的适配器，无法创建会让每个
         * 用例在 SetInputType 上失败。自建设备的选适配器由 devprobe -own 直接调用 MjsOpenOwnDevice
         * 核对，DLL 在电脑上的拒收由 mjpgprobe -manager none 核对。装了模拟设备的用例里没有适配器可
         * 建，接下来的 MjdOpen 与 MjdCaps 走模拟设备（见 mjpgdev.c 的 MjdOpen）。 */
        if (o->Dev.TestDevice == NULL) {
            MjlVerbose("SetInputType", "test build: no own device is built without a D3D manager");
            return S_OK;
        }
#else
        hr = MjsOpenOwnDevice(&o->Dev, o->Attrs, width, height);
        if (FAILED(hr)) {
            MjlKey("SetInputType", "own-device",
                   "no device decodes MJPEG %lux%lu without a device manager: hr=0x%08lX "
                   "(the adapter readings are in the MjsOpenOwnDevice lines above)",
                   (unsigned long)width, (unsigned long)height, (unsigned long)hr);
            return MF_E_INVALIDMEDIATYPE;
        }
        /* 设备丢失之后客户重新设输入类型、自建设备由这里重新打开了：不再等定时器把它带回来。 */
        mjd_stop_reopen(o);
        return S_OK;
#endif
    }
    hr = MjdOpen(&o->Dev, o->DeviceManager);
    if (FAILED(hr)) {
        MjlKey("SetInputType", "d3d-open", "the D3D11 device could not be opened, hr=0x%08lX", (unsigned long)hr);
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    hr = MjdCaps(&o->Dev, width, height, &caps);
    if (FAILED(hr)) {
        MjlKey("SetInputType", "d3d-caps",
               "the device does not decode MJPEG %lux%lu on its profiles (readings in the MjdCaps line above)",
               (unsigned long)width, (unsigned long)height);
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    return S_OK;
}

/* MF_SA_D3D11_USAGE 不是 D3D11_USAGE_DEFAULT 时拒收输出类型（说明页的纹理要求）。 */
static HRESULT mjd_check_d3d_usage(MJD_OBJECT *o)
{
    UINT32 usage = 0;

    if (IMFAttributes_GetUINT32(o->OutputStreamAttrs, &MF_SA_D3D11_USAGE, &usage) != S_OK ||
        usage == (UINT32)D3D11_USAGE_DEFAULT) {
        return S_OK;
    }
    MjlKey("SetOutputType", "usage", "MF_SA_D3D11_USAGE=%lu is not D3D11_USAGE_DEFAULT (0)",
           (unsigned long)usage);
    return MF_E_UNSUPPORTED_D3D_TYPE;
}

/* 设备收不收这一种输出格式。没有设备读数时按可用（设备没打开的路径，只在单测里出现）。 */
static HRESULT mjd_check_d3d_output(MJD_OBJECT *o, const GUID *subtype)
{
    if (!o->Dev.CapsValid) {
        if (o->DeviceManager != NULL || o->Dev.Open || FAILED(o->Dev.RebuildHr)) {
            MjlKey("SetOutputType", "no-device-caps", "set the input type to check the replacement device first");
            return MF_E_UNSUPPORTED_D3D_TYPE;
        }
        return S_OK;
    }
    if (IsEqualGUID(subtype, &MFVideoFormat_YUY2) && !o->Dev.Caps.Yuy2) {
        MjlKey("SetOutputType", "no-yuy2",
               "the device does not accept a YUY2 output from its 4:2:2 profile (nv12=0x%lx yuy2=%d)",
               (unsigned long)o->Dev.Caps.Nv12Mask, o->Dev.Caps.Yuy2);
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    if (IsEqualGUID(subtype, &MFVideoFormat_NV12) && (o->Dev.Caps.Nv12Mask & 1u) == 0u) {
        MjlKey("SetOutputType", "no-nv12", "the device does not accept an NV12 output (nv12=0x%lx)",
               (unsigned long)o->Dev.Caps.Nv12Mask);
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    return S_OK;
}

/* 输出流属性仓里的池参数：额外的绑定标志与杂项标志（说明页的 BindFlags 与 MF_SA_D3D11_SHARED 两项）。 */
static UINT32 mjd_pool_bind_flags(MJD_OBJECT *o)
{
    UINT32 value = 0;

    (void)IMFAttributes_GetUINT32(o->OutputStreamAttrs, &MF_SA_D3D11_BINDFLAGS, &value);
    return value;
}

static UINT32 mjd_pool_misc_flags(MJD_OBJECT *o)
{
    UINT32 value = 0;

    if (IMFAttributes_GetUINT32(o->OutputStreamAttrs, &MF_SA_D3D11_SHARED_WITHOUT_MUTEX, &value) == S_OK &&
        value != 0u) {
        return (UINT32)D3D11_RESOURCE_MISC_SHARED;
    }
    if (IMFAttributes_GetUINT32(o->OutputStreamAttrs, &MF_SA_D3D11_SHARED, &value) == S_OK && value != 0u) {
        return (UINT32)D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    }
    return 0u;
}

/* 建一种输入类型：视频主类型加 MJPG。成功时 *out 由调用者 Release。 */
static HRESULT mjd_make_input_type(IMFMediaType **out)
{
    IMFMediaType *type = NULL;
    HRESULT hr;

    *out = NULL;
    hr = MFCreateMediaType(&type);
    if (FAILED(hr)) return hr;
    hr = IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, &MFVideoFormat_MJPG);
    if (FAILED(hr)) {
        IMFMediaType_Release(type);
        return hr;
    }
    *out = type;
    return S_OK;
}

/* 建一种输出类型：NV12 或 YUY2。取值规则见 reference.md 的"类型与属性"一节：尺寸取输入按 2
 * 向上取整后的宽高，帧率与宽高比取输入类型的（输入没有帧率时不设、宽高比 1:1），逐行、样本
 * 独立、固定大小、行距与样本字节取几何，奇数尺寸另设显示孔径（BLOB `MFVideoArea`，偏移 0、
 * 区域为输入的宽高），全范围 BT.601。 */
static HRESULT mjd_make_output_type(MJD_OBJECT *o, const GUID *subtype, IMFMediaType **out)
{
    IMFMediaType *type = NULL;
    MJT_GEOM geom;
    UINT32 numerator = 0, denominator = 0;
    HRESULT hr;

    *out = NULL;
    if (!MjtOutputGeometry(o->InputWidth, o->InputHeight, subtype, &geom)) {
        return MF_E_INVALIDMEDIATYPE;
    }
    hr = MFCreateMediaType(&type);
    if (FAILED(hr)) return hr;
    hr = IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, subtype);
    if (SUCCEEDED(hr)) hr = mjd_set_pair(type, &MF_MT_FRAME_SIZE, geom.W2, geom.H2);
    if (SUCCEEDED(hr) && mjd_get_pair(o->InputType, &MF_MT_FRAME_RATE, &numerator, &denominator) == S_OK) {
        hr = mjd_set_pair(type, &MF_MT_FRAME_RATE, numerator, denominator);
    }
    if (SUCCEEDED(hr) &&
        mjd_get_pair(o->InputType, &MF_MT_PIXEL_ASPECT_RATIO, &numerator, &denominator) == S_OK) {
        hr = mjd_set_pair(type, &MF_MT_PIXEL_ASPECT_RATIO, numerator, denominator);
    } else if (SUCCEEDED(hr)) {
        hr = mjd_set_pair(type, &MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    }
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_FIXED_SIZE_SAMPLES, TRUE);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_DEFAULT_STRIDE, geom.Stride);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_SAMPLE_SIZE, geom.SampleSize);
    if (SUCCEEDED(hr) && geom.Aperture) {
        MFVideoArea area;

        /* MF_MT_MINIMUM_DISPLAY_APERTURE 是 BLOB，内容是 MFVideoArea（偏移 0、区域为输入的宽高）
         * [SDK: um/mfapi.h][SDK: um/mfobjects.h]。客户端按 BLOB 读回，不能写成 UINT64。 */
        area.OffsetX.fract = 0;
        area.OffsetX.value = 0;
        area.OffsetY.fract = 0;
        area.OffsetY.value = 0;
        area.Area.cx = (LONG)geom.ApertureWidth;
        area.Area.cy = (LONG)geom.ApertureHeight;
        hr = IMFAttributes_SetBlob((IMFAttributes *)type, &MF_MT_MINIMUM_DISPLAY_APERTURE,
                                   (const UINT8 *)&area, (UINT32)sizeof(area));
    }
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_0_255);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT601);
    if (FAILED(hr)) {
        IMFMediaType_Release(type);
        return hr;
    }
    *out = type;
    return S_OK;
}

/* 复制一种媒体类型（全部属性）。成功时 *out 由调用者 Release。 */
static HRESULT mjd_copy_type(IMFMediaType *source, IMFMediaType **out)
{
    IMFMediaType *type = NULL;
    HRESULT hr;

    *out = NULL;
    hr = MFCreateMediaType(&type);
    if (FAILED(hr)) return hr;
    hr = IMFMediaType_CopyAllItems(source, (IMFAttributes *)type);
    if (FAILED(hr)) {
        IMFMediaType_Release(type);
        return hr;
    }
    *out = type;
    return S_OK;
}

/* ------------------------------------------------------------------------------------------------
 * 异步处理：事件的攒批与发送、需要输入的计数、输出样本队列、挂起的一帧
 *
 * 全部项在对象锁里改；事件只记进 MJD_EVENTS，出锁之后才入队（见文件头与 design.md 的
 * "异步处理"一节）。样本回收回调与这里共用同一段再发需要输入的判定。
 * ---------------------------------------------------------------------------------------------- */

/* 当前输出类型的子类型名，供日志用；没有输出类型时回 "none"。 */
static const char *mjd_output_subtype_name(MJD_OBJECT *o)
{
    GUID subtype = GUID_NULL;

    if (o->OutputType == NULL || IMFMediaType_GetGUID(o->OutputType, &MF_MT_SUBTYPE, &subtype) != S_OK) {
        return "none";
    }
    if (IsEqualGUID(&subtype, &MFVideoFormat_NV12)) {
        return "NV12";
    }
    if (IsEqualGUID(&subtype, &MFVideoFormat_YUY2)) {
        return "YUY2";
    }
    return "unknown";
}

static void mjd_queue_event(MJD_OBJECT *o, MediaEventType type, HRESULT status, const PROPVARIANT *value)
{
    HRESULT hr = IMFMediaEventQueue_QueueEventParamVar(o->EventQueue, type, &GUID_NULL, status, value);

    if (FAILED(hr)) {
        MjlVerbose("QueueEvent", "event type %lu could not be queued (hr=0x%08lX), the queue is shut down",
                   (unsigned long)type, (unsigned long)hr);
    }
}

/* 入队一个带流号的事件：METransformNeedInput 与 METransformDrainComplete 的事件数据是 VT_EMPTY，
 * 流号放在必需的属性 MF_EVENT_MFT_INPUT_STREAM_ID 里 [参考:
 * ext-src\ms-win32-medfound\desktop-src\medfound\metransformneedinput.md:19-33]
 * [参考: ext-src\ms-win32-medfound\desktop-src\medfound\metransformdraincomplete.md:19-33]。
 * 本 MFT 只有一个输入，流号固定 0。 */
static void mjd_queue_stream_event(MJD_OBJECT *o, MediaEventType type)
{
    IMFMediaEvent *event = NULL;
    HRESULT hr = MFCreateMediaEvent(type, &GUID_NULL, S_OK, NULL, &event);

    if (SUCCEEDED(hr)) hr = IMFMediaEvent_SetUINT32(event, &MF_EVENT_MFT_INPUT_STREAM_ID, 0u);
    if (SUCCEEDED(hr)) hr = IMFMediaEventQueue_QueueEvent(o->EventQueue, event);
    if (event != NULL) IMFMediaEvent_Release(event);
    if (FAILED(hr)) {
        MjlVerbose("QueueEvent", "event type %lu could not be queued (hr=0x%08lX), the queue is shut down",
                   (unsigned long)type, (unsigned long)hr);
    }
}

/* 把攒下的事件按次序入队：先输出，再排空、标记，最后需要输入与错误。调用者不持有对象锁。 */
static void mjd_post_events(MJD_OBJECT *o, const MJD_EVENTS *ev)
{
    PROPVARIANT var;
    UINT32 i;

    for (i = 0u; i < ev->HaveOutput; i++) {
        mjd_queue_event(o, METransformHaveOutput, S_OK, NULL);
    }
    if (ev->DrainComplete != 0u) {
        mjd_queue_stream_event(o, METransformDrainComplete);
    }
    if (ev->Marker != 0u) {
        PropVariantInit(&var);
        var.vt = VT_UI8;
        var.uhVal.QuadPart = (ULONGLONG)ev->MarkerValue;
        mjd_queue_event(o, METransformMarker, S_OK, &var);
        PropVariantClear(&var);
    }
    if (ev->NeedInput != 0u) {
        mjd_queue_stream_event(o, METransformNeedInput);
    }
    if (ev->Error != 0u) {
        mjd_queue_event(o, MEError, ev->ErrorHr, NULL);
    }
}

/* 现在能不能再发一个需要输入：START_OF_STREAM 之后、没有排空、没有未应答的需要输入、没有未取出的
 * 输出（一次一帧）、池里有空槽、没有挂起等待格式变化的帧、没有在等自建设备回来。调用者持有对象锁。 */
static void mjd_maybe_need_input(MJD_OBJECT *o, MJD_EVENTS *ev)
{
    if (o->ShutDown || !o->AcceptNeedInput || o->Draining || o->NeedInputPending != 0u) {
        return;
    }
    if (o->PendingOutput != 0u || o->Suspended || o->FormatChangePending) {
        return;
    }
    /* 自建设备丢失之后在等它回来：设备与池都没有，送来的帧只能丢弃，因此不要输入；重开由定时器
     * 发起，成功之后再要（mjd_reopen_timer）。 */
    if (o->WaitingDevice || o->Dev.Slots == 0u || o->Dev.FreeSlots == 0u) {
        return;
    }
    o->NeedInputPending = 1u;
    ev->NeedInput++;
    MjlVerbose("ProcessInput", "need input sent: %lu of %lu slot(s) free",
               (unsigned long)o->Dev.FreeSlots, (unsigned long)o->Dev.Slots);
}

/* 输出样本的不连续标记：只在不连续时写 1。输出样本每帧新建（自建设备一路是新建的系统内存样本，
 * 设备管理器一路由解码引擎新建），不带任何属性，不写即"连续"。 */
static void mjd_set_discontinuity(IMFSample *sample, BOOL discontinuity)
{
    if (discontinuity) {
        (void)IMFAttributes_SetUINT32((IMFAttributes *)sample, &MFSampleExtension_Discontinuity, 1u);
    }
}

/* 把输入样本的时间与时长拷到输出样本。输入没有时间或时长时不设、不臆造：输出样本是新建的，
 * 不设时 GetSampleTime、GetSampleDuration 回 MF_E_NO_SAMPLE_TIMESTAMP、MF_E_NO_SAMPLE_DURATION。 */
static void mjd_copy_times(IMFSample *sample, BOOL hasTime, LONGLONG time, BOOL hasDuration, LONGLONG duration)
{
    if (hasTime) {
        (void)IMFSample_SetSampleTime(sample, time);
    }
    if (hasDuration) {
        (void)IMFSample_SetSampleDuration(sample, duration);
    }
}

/* 把一个样本放进待取队列（接管调用方给的一次引用）。队列放不下时放掉它并回 0。 */
static int mjd_enqueue_output(MJD_OBJECT *o, IMFSample *sample)
{
    if (o->PendingSamples >= MJD_MAX_SLOTS) {
        MjlKey("ProcessInput", "queue-full",
               "the pending output queue already holds %lu sample(s): the new one is released",
               (unsigned long)o->PendingSamples);
        IMFSample_Release(sample);
        return 0;
    }
    o->Pending[(o->PendingHead + o->PendingSamples) % MJD_MAX_SLOTS] = sample;
    o->PendingSamples++;
    o->PendingOutput++;
    return 1;
}

/* 放掉待取队列里的全部样本：池里的槽随跟踪样本的回收回调归还。调用者持有对象锁。 */
static void mjd_release_pending(MJD_OBJECT *o)
{
    UINT32 i;

    for (i = 0u; i < o->PendingSamples; i++) {
        UINT32 slot = (o->PendingHead + i) % MJD_MAX_SLOTS;
        if (o->Pending[slot] != NULL) {
            IMFSample_Release(o->Pending[slot]);
            o->Pending[slot] = NULL;
        }
    }
    o->PendingHead = 0u;
    o->PendingSamples = 0u;
    o->PendingOutput = 0u;
    o->FormatChangePending = FALSE;
}

/* 格式变化通知可以先于挂起帧交付，排空须等两者都已处理。 */
static void mjd_finish_drain(MJD_OBJECT *o, MJD_EVENTS *ev)
{
    if (o->DrainFinal && o->PendingOutput == 0u && !o->Suspended) {
        o->DrainFinal = FALSE;
        o->NextDiscontinuity = TRUE;
        ev->DrainComplete++;
        MjlLine("ProcessOutput", "drain complete: the waiting outputs are gone");
    }
}

/* 放掉挂起的那一帧的码流副本。 */
static void mjd_free_suspended(MJD_OBJECT *o)
{
    if (o->SuspendedBits != NULL) {
        HeapFree(GetProcessHeap(), 0, o->SuspendedBits);
        o->SuspendedBits = NULL;
    }
    o->SuspendedBytes = 0u;
    o->Suspended = FALSE;
    o->SuspendedWaitsForSlot = FALSE;
}

/* 挂起一帧：更新输入类型的帧尺寸与对象的宽高（可用输出类型按新尺寸给），拷一份码流与时间，待客户
 * SetOutputType 之后由 mjd_kick_suspended 解。调用者持有对象锁。 */
static HRESULT mjd_suspend_frame(MJD_OBJECT *o, const MJP_FRAME *f, const uint8_t *bits, BOOL hasTime, LONGLONG time,
                                 BOOL hasDuration, LONGLONG duration)
{
    uint8_t *copy;
    MJT_GEOM geom;
    UINT32 oldWidth = o->InputWidth, oldHeight = o->InputHeight;
    const char *oldName = mjd_output_subtype_name(o);
    const char *newName;

    copy = (uint8_t *)HeapAlloc(GetProcessHeap(), 0, f->Bytes);
    if (copy == NULL) {
        MjlKey("ProcessInput", "no-memory", "no memory for the %lu byte(s) of the suspended frame",
               (unsigned long)f->Bytes);
        return E_OUTOFMEMORY;
    }
    memcpy(copy, bits, f->Bytes);
    mjd_free_suspended(o);
    o->SuspendedFrame = *f;
    o->SuspendedBits = copy;
    o->SuspendedBytes = f->Bytes;
    o->Suspended = TRUE;
    o->HasSuspendedTime = hasTime;
    o->SuspendedTime = time;
    o->HasSuspendedDuration = hasDuration;
    o->SuspendedDuration = duration;
    o->InputWidth = f->Width;
    o->InputHeight = f->Height;
    (void)mjd_set_pair(o->InputType, &MF_MT_FRAME_SIZE, f->Width, f->Height);
    o->FormatChangePending = TRUE;
    o->PendingOutput = 1u;
    MjlCount(MJL_COUNT_FORMAT_CHANGES, 1u);
    newName = mjd_d3d_supports_yuy2(o) ? "NV12|YUY2" : "NV12";
    (void)MjtOutputGeometry(o->InputWidth, o->InputHeight, &MFVideoFormat_NV12, &geom);
    MjlLine("ProcessInput", "formatchange old=%s %lux%lu new=%s %lux%lu", oldName, (unsigned long)oldWidth,
            (unsigned long)oldHeight, newName, (unsigned long)geom.W2, (unsigned long)geom.H2);
    return S_OK;
}

/* 更换设备失败后通过异步事件交付错误，等待客户端重新协商。 */
static void mjd_device_error(MJD_OBJECT *o, MJD_EVENTS *ev)
{
    MjlKey("ProcessInput", "device-changed", "the %s output is unavailable after device replacement: MEError hr=0x%08lX",
           mjd_output_subtype_name(o), (unsigned long)o->Dev.RebuildHr);
    MjlCount(MJL_COUNT_DROPPED, 1u);
    o->NextDiscontinuity = TRUE;
    o->AcceptNeedInput = FALSE;
    ev->Error = 1u;
    ev->ErrorHr = o->Dev.RebuildHr;
}

/* 隔 MJD_REOPEN_INTERVAL_MS 再试一次重开：设定一次性的线程池定时器（相对时间，单位 100 ns）并置
 * WaitingDevice，期间不要输入。定时器已经设定时重新设定即改为从现在起算。调用者持有对象锁。 */
static void mjd_arm_reopen(MJD_OBJECT *o)
{
    ULARGE_INTEGER due;
    FILETIME ft;

    due.QuadPart = (ULONGLONG)(-(LONGLONG)MJD_REOPEN_INTERVAL_MS * 10000);
    ft.dwLowDateTime = due.LowPart;
    ft.dwHighDateTime = due.HighPart;
    o->WaitingDevice = TRUE;
    SetThreadpoolTimer(o->ReopenTimer, &ft, 0, 0);
}

/* 不再等自建设备：清掉 WaitingDevice 并撤销还没到期的定时器。不等正在运行的回调（调用者可能持有
 * 对象锁，回调在锁里先看 WaitingDevice，清掉之后它什么也不做）。 */
static void mjd_stop_reopen(MJD_OBJECT *o)
{
    o->WaitingDevice = FALSE;
    if (o->ReopenTimer != NULL) {
        SetThreadpoolTimer(o->ReopenTimer, NULL, 0, 0);
    }
}

/* 自建设备的一次重开，两类失败各按一类处理（表与理由见 design.md 的"设备丢失"一节）：
 * - 设备还没有回来：停止要输入，隔 MJD_REOPEN_INTERVAL_MS 由定时器再试（引擎写原因行、只写第一次）。
 *   丢失之后客户送来的帧都只能丢弃，仍然要输入会把它们在设备回来之前全部烧掉。
 * - 设备回来了，不再给出当前输出：与设备更换一路相同——发一次 MEError（MF_E_UNSUPPORTED_D3D_TYPE）、
 *   停止要输入，等客户重新设输入与输出类型并重新开始流化。
 * 重开成功时清掉等待：调用方随后按 mjd_maybe_need_input 要下一帧。cause 是触发这次重开的那个
 * HRESULT，只用于"设备丢失"一行的读数。调用者持有对象锁。 */
static void mjd_own_reopen(MJD_OBJECT *o, MJD_EVENTS *ev, HRESULT cause)
{
    int kind = 0;
    HRESULT hr = MjdReopenOwnDevice(&o->Dev, o->Attrs, cause, &kind);

    if (SUCCEEDED(hr)) {
        mjd_stop_reopen(o);
        return;
    }
    if (kind != MJD_REOPEN_OUTPUT) {
        MjlVerbose("ProcessInput", "the own device could not be reopened (hr=0x%08lX): no need input until the "
                   "retry in %lu ms brings it back", (unsigned long)hr, (unsigned long)MJD_REOPEN_INTERVAL_MS);
        mjd_arm_reopen(o);
        return;
    }
    /* 设备回来了，不再给出当前输出：重试不会改变结果，客户要重新协商才有的解。 */
    mjd_stop_reopen(o);
    o->AcceptNeedInput = FALSE;
    if (o->LostReported) {
        return;
    }
    o->LostReported = TRUE;
    ev->Error = 1u;
    ev->ErrorHr = MF_E_UNSUPPORTED_D3D_TYPE;
    MjlKey("MjdReopenOwnDevice", "output-changed",
           "the own device came back without the current output (step=%s, hr=0x%08lX, mjpeg=0x%lx nv12=0x%lx "
           "yuy2=%d on luid=%lu-%lu): MEError hr=0x%08lX sent once, no more need input until the client "
           "negotiates again", MjsStepName(o->Dev.ReopenStep), (unsigned long)o->Dev.ReopenHr,
           (unsigned long)o->Dev.ReopenCaps.PresentMask, (unsigned long)o->Dev.ReopenCaps.Nv12Mask,
           o->Dev.ReopenCaps.Yuy2, (unsigned long)o->Dev.ReopenCaps.LuidHigh,
           (unsigned long)o->Dev.ReopenCaps.LuidLow, (unsigned long)MF_E_UNSUPPORTED_D3D_TYPE);
}

/* 设备丢失（DXGI 的四个设备失效码之一，或设备自己的 GetDeviceRemovedReason 回失败码）：自建设备时
 * 由本 MFT 自己重开——当场试一次，设备还没有回来时停止要输入，由定时器每隔 MJD_REOPEN_INTERVAL_MS
 * 再试（原因只第一次写出、之后计数）；用客户的设备管理器时本 MFT 不能替客户换设备，发一次 MEError
 * 并停止要输入，等客户换设备。MEError 的状态总是 DXGI 的设备失效码（MjdLostStatus：这一步的 HRESULT
 * 是失效码时取它，否则取设备的 GetDeviceRemovedReason）：开发板实测提交回 E_FAIL 而设备已被移除，
 * 原样报 E_FAIL 时客户分不出这是设备丢失、不会去重建设备。客户换设备的动作是交来另一份设备管理器
 * （SET_D3D_MANAGER，见那里）或重新协商之后发 START_OF_STREAM，两处都清掉本轮的标记并恢复要输入。
 * 两种情形的这一帧都丢弃、下一个输出设不连续。返回 1 表示按设备丢失处理过，0 表示不是设备丢失（调用方
 * 按普通的丢帧处理）。调用者持有对象锁。 */
static int mjd_device_lost(MJD_OBJECT *o, MJD_EVENTS *ev, HRESULT hr)
{
    HRESULT status = hr;

    if (!MjdLostDevice(&o->Dev, hr, &status)) {
        return 0;
    }
    MjlCount(MJL_COUNT_DROPPED, 1u);
    o->NextDiscontinuity = TRUE;
    if (o->Dev.OwnDevice) {
        /* 这一帧丢弃；当场重开成功时下一帧仍然解码（下面要输入），否则等定时器把设备带回来。 */
        mjd_own_reopen(o, ev, hr);
    } else {
        o->AcceptNeedInput = FALSE;
        if (!o->LostReported) {
            o->LostReported = TRUE;
            ev->Error = 1u;
            ev->ErrorHr = status;
            MjlKey("ProcessInput", "device-lost",
                   "the %s frame met a lost DXGI device (hr=0x%08lX): MEError hr=0x%08lX sent once, no more need "
                   "input until the client resets the device and starts the stream again",
                   mjd_output_subtype_name(o), (unsigned long)hr, (unsigned long)status);
        }
    }
    mjd_maybe_need_input(o, ev);
    return 1;
}

/* 客户重设输出类型之后解挂起的那一帧：取一个空槽、解码、按原时间交出并立即发 HaveOutput。
 * 没有空槽时保留挂起帧，写一行原因。调用者持有对象锁。 */
static void mjd_kick_suspended(MJD_OBJECT *o, MJD_EVENTS *ev)
{
    IMFSample *sample = NULL;
    UINT32 slot = 0u;
    HRESULT hr;
    HRESULT acquireHr;   /* 取槽的结果：失败时这一帧没有解，原因行与解码失败分开写 */

    if (!o->Suspended) {
        return;
    }
    hr = MjdPoolAcquire(&o->Dev, &slot);
    acquireHr = hr;
    if (hr == MF_E_NOTACCEPTING) {
        o->SuspendedWaitsForSlot = TRUE;
        MjlKey("SetOutputType", "suspended-no-slot",
               "the suspended %lux%lu frame waits: no free slot in a pool of %lu slot(s)",
               (unsigned long)o->InputWidth, (unsigned long)o->InputHeight, (unsigned long)o->Dev.Slots);
        return;
    }
    /* 自建设备与 ProcessInput 相同：样本不交出，解完把该层拷进系统内存样本（拷贝失败时
     * MjsCopyToSystem 已写原因）。取到的空闲槽备不好媒体缓冲时（引擎已写原因）不解，与解码失败
     * 一样丢掉挂起帧。 */
    if (SUCCEEDED(hr)) {
        hr = MjdDecode(&o->Dev, &slot, &o->SuspendedFrame, o->SuspendedBits, o->Dev.OwnDevice ? NULL : &sample);
    }
    if (SUCCEEDED(hr) && o->Dev.OwnDevice) {
        hr = MjsCopyToSystem(&o->Dev, slot, &o->OutputGeom, o->Dev.PoolFormat, &sample);
    }
    mjd_free_suspended(o);
    if (FAILED(o->Dev.RebuildHr)) {
        mjd_device_error(o, ev);
        return;
    }
    if (FAILED(hr) || sample == NULL) {
        if (SUCCEEDED(hr)) {
            MjlKey("SetOutputType", "suspended-no-sample",
                   "the suspended %lux%lu frame decoded without a sample: dropped",
                   (unsigned long)o->InputWidth, (unsigned long)o->InputHeight);
        } else if (FAILED(acquireHr)) {
            MjlKey("SetOutputType", "suspended-slot-buffer",
                   "the suspended %lux%lu frame is not decoded: no free slot could get a media buffer for its "
                   "layer (hr=0x%08lX, engine wrote the step above): dropped",
                   (unsigned long)o->InputWidth, (unsigned long)o->InputHeight, (unsigned long)hr);
        } else if (mjd_device_lost(o, ev, hr)) {
            /* 设备丢失：这一帧丢弃（引擎已重开自建设备，或已按客户管理器发 MEError），不再写解码失败
             * 的原因行。 */
        } else {
            MjlKey("SetOutputType", "suspended-decode",
                   "the suspended %lux%lu frame could not be decoded (hr=0x%08lX): dropped",
                   (unsigned long)o->InputWidth, (unsigned long)o->InputHeight, (unsigned long)hr);
        }
        MjlCount(MJL_COUNT_DROPPED, 1u);
        o->NextDiscontinuity = TRUE;
        mjd_finish_drain(o, ev);
        mjd_maybe_need_input(o, ev);
        return;
    }
    mjd_copy_times(sample, o->HasSuspendedTime, o->SuspendedTime, o->HasSuspendedDuration, o->SuspendedDuration);
    mjd_set_discontinuity(sample, o->NextDiscontinuity);
    o->NextDiscontinuity = FALSE;
    if (mjd_enqueue_output(o, sample)) {
        MjlCount(MJL_COUNT_DECODED, 1u);
        ev->HaveOutput++;
        MjlVerbose("SetOutputType", "the suspended frame is decoded after the new output type");
    }
    /* 队列满（调用次序出错）时 mjd_enqueue_output 已写原因并放掉样本，槽随跟踪样本的回调归还。 */
}

/* 等自建设备回来的定时器回调（线程池线程）：在对象锁里再试一次重开，回来了就按当前状态要输入（池满等槽
 * 的挂起帧先解），还没有回来就由 mjd_own_reopen 再设一次定时器。关闭之后、不再等待（客户交来设备管理器、
 * 已经由别的路径打开）时什么也不做。事件在锁外入队。回调不持有对象的引用：关闭与最后一个引用放掉时都先
 * 撤销定时器并等回调结束；等待期间引擎扣着池的回收通知（对象的一份引用），对象在回调里不会被放掉。 */
static VOID CALLBACK mjd_reopen_timer(PTP_CALLBACK_INSTANCE instance, PVOID context, PTP_TIMER timer)
{
    MJD_OBJECT *o = (MJD_OBJECT *)context;
    MJD_EVENTS ev;

    (void)instance;
    (void)timer;
    memset(&ev, 0, sizeof(ev));
    EnterCriticalSection(&o->Lock);
    if (!o->ShutDown && o->WaitingDevice) {
        o->WaitingDevice = FALSE;
        if (o->Dev.OwnDevice && !o->Dev.Open) {
            mjd_own_reopen(o, &ev, o->Dev.ReopenHr);
        }
        if (o->Dev.Open && !o->WaitingDevice) {
            if (o->SuspendedWaitsForSlot) {
                mjd_kick_suspended(o, &ev);
            }
            mjd_maybe_need_input(o, &ev);
        }
    }
    LeaveCriticalSection(&o->Lock);
    mjd_post_events(o, &ev);
}

/* ------------------------------------------------------------------------------------------------
 * QueryInterface、AddRef、Release
 * ---------------------------------------------------------------------------------------------- */

static HRESULT mjd_qi(MJD_OBJECT *o, REFIID riid, void **ppv)
{
    char text[64];

    if (ppv == NULL) return E_POINTER;
    *ppv = NULL;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IMFTransform)) {
        *ppv = &o->Iface;
    } else if (IsEqualIID(riid, &IID_IMFMediaEventGenerator)) {
        *ppv = &o->Events;
    } else if (IsEqualIID(riid, &IID_IMFShutdown)) {
        *ppv = &o->Shutdown;
    } else {
        mjd_guid_text(riid, text, sizeof(text));
        MjlKey("QueryInterface", "no-interface", "interface %s is not implemented", text);
        return E_NOINTERFACE;
    }
    (void)InterlockedIncrement(&o->Refs);
    return S_OK;
}

static ULONG mjd_addref(MJD_OBJECT *o)
{
    return (ULONG)InterlockedIncrement(&o->Refs);
}

static ULONG mjd_release(MJD_OBJECT *o)
{
    LONG refs = InterlockedDecrement(&o->Refs);

    if (refs == 0) {
        /* 只有池已经销毁（客户先调过 Shutdown，或设备更换时先关过池）之后才走这里。
         * 池在时 MjdPoolCreate 对回收回调按两次 AddRef（PoolOnRelease 与 PoolAllocator->Client），
         * 回调又把引用转给本对象，因此对象与池互相持有、引用数降不到 0。环的断开点是 Shutdown
         * 里的 MjdClose：客户只放引用、不 Shutdown 时对象与池一起留着，DllCanUnloadNow 在
         * Shutdown 前返回 S_FALSE，这是设计行为（见 design.md 的"对象与接口"一节）。 */
        /* 重开的定时器先撤销、等回调结束再关：回调用到对象锁与引擎。最后一个引用不会在回调里放掉
         * （见 mjd_reopen_timer），这里等它不会等到自己。 */
        if (o->ReopenTimer != NULL) {
            SetThreadpoolTimer(o->ReopenTimer, NULL, 0, 0);
            WaitForThreadpoolTimerCallbacks(o->ReopenTimer, TRUE);
            CloseThreadpoolTimer(o->ReopenTimer);
            o->ReopenTimer = NULL;
        }
        /* 已交出的跟踪样本经分配器的客户端通知持有本对象的引用：引用数降到 0 说明它们都已归还，
         * 引擎这时可以放掉。待取队列里只可能剩系统内存样本（自建设备，不跟踪），只放引用。 */
        MjdFini(&o->Dev);
        mjd_release_pending(o);
        mjd_free_suspended(o);
        /* 没经 Shutdown 就放掉最后一个引用时也关队列：队列里的待取事件没有对象再取了。 */
        if (o->EventQueue != NULL) {
            (void)IMFMediaEventQueue_Shutdown(o->EventQueue);
            IMFMediaEventQueue_Release(o->EventQueue);
        }
        if (o->Attrs != NULL) IMFAttributes_Release(o->Attrs);
        if (o->OutputStreamAttrs != NULL) IMFAttributes_Release(o->OutputStreamAttrs);
        if (o->InputType != NULL) IMFMediaType_Release(o->InputType);
        if (o->OutputType != NULL) IMFMediaType_Release(o->OutputType);
        if (o->DeviceManager != NULL) IMFDXGIDeviceManager_Release(o->DeviceManager);
        DeleteCriticalSection(&o->Lock);
        MjpgdecObjectRemove();
        HeapFree(GetProcessHeap(), 0, o);
    }
    return (ULONG)refs;
}

static HRESULT STDMETHODCALLTYPE MjdTransformQueryInterface(IMFTransform *This, REFIID riid, void **ppv)
{
    return mjd_qi(mjd_from_transform(This), riid, ppv);
}

static ULONG STDMETHODCALLTYPE MjdTransformAddRef(IMFTransform *This)
{
    return mjd_addref(mjd_from_transform(This));
}

static ULONG STDMETHODCALLTYPE MjdTransformRelease(IMFTransform *This)
{
    return mjd_release(mjd_from_transform(This));
}

static HRESULT STDMETHODCALLTYPE MjdEventQueryInterface(IMFMediaEventGenerator *This, REFIID riid, void **ppv)
{
    return mjd_qi(mjd_from_events(This), riid, ppv);
}

static ULONG STDMETHODCALLTYPE MjdEventAddRef(IMFMediaEventGenerator *This)
{
    return mjd_addref(mjd_from_events(This));
}

static ULONG STDMETHODCALLTYPE MjdEventRelease(IMFMediaEventGenerator *This)
{
    return mjd_release(mjd_from_events(This));
}

static HRESULT STDMETHODCALLTYPE MjdShutdownQueryInterface(IMFShutdown *This, REFIID riid, void **ppv)
{
    return mjd_qi(mjd_from_shutdown(This), riid, ppv);
}

static ULONG STDMETHODCALLTYPE MjdShutdownAddRef(IMFShutdown *This)
{
    return mjd_addref(mjd_from_shutdown(This));
}

static ULONG STDMETHODCALLTYPE MjdShutdownRelease(IMFShutdown *This)
{
    return mjd_release(mjd_from_shutdown(This));
}

/* ------------------------------------------------------------------------------------------------
 * 输出纹理池的样本回收通知（IMFAsyncCallback，嵌入对象）
 *
 * 池的分配器把样本回收处理完之后调这里：只在对象锁里重新判定"能不能再发一个需要输入"，出锁后再
 * 入队。本回调不读分配器给出的 result（引擎的槽状态是它自己的私有对象），槽的簿记已经由引擎做完。
 * 引用计数转给对象：池在时对象不会被放掉，环由客户的 Shutdown（或设备更换时的关池）断开。
 * ---------------------------------------------------------------------------------------------- */

static HRESULT STDMETHODCALLTYPE MjdPoolCbQueryInterface(IMFAsyncCallback *This, REFIID riid, void **ppv)
{
    MJD_OBJECT *o = mjd_from_release_cb(This);

    if (ppv == NULL) return E_POINTER;
    *ppv = NULL;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IMFAsyncCallback)) {
        *ppv = &o->PoolReleaseCb;
        mjd_addref(o);
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE MjdPoolCbAddRef(IMFAsyncCallback *This)
{
    return mjd_addref(mjd_from_release_cb(This));
}

static ULONG STDMETHODCALLTYPE MjdPoolCbRelease(IMFAsyncCallback *This)
{
    return mjd_release(mjd_from_release_cb(This));
}

/* 本回调不需要标志与队列：Media Foundation 的解释是"缺省"。 */
static HRESULT STDMETHODCALLTYPE MjdPoolCbGetParameters(IMFAsyncCallback *This, DWORD *flags, DWORD *queue)
{
    (void)This;
    (void)flags;
    (void)queue;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE MjdPoolCbInvoke(IMFAsyncCallback *This, IMFAsyncResult *result)
{
    MJD_OBJECT *o = mjd_from_release_cb(This);
    MJD_EVENTS ev;

    (void)result;
    memset(&ev, 0, sizeof(ev));
    EnterCriticalSection(&o->Lock);
    if (!o->ShutDown) {
        if (o->SuspendedWaitsForSlot) {
            mjd_kick_suspended(o, &ev);
        }
        mjd_maybe_need_input(o, &ev);
    }
    LeaveCriticalSection(&o->Lock);
    mjd_post_events(o, &ev);
    return S_OK;
}

static const IMFAsyncCallbackVtbl MjdPoolCbVtbl = {
    MjdPoolCbQueryInterface, MjdPoolCbAddRef, MjdPoolCbRelease, MjdPoolCbGetParameters, MjdPoolCbInvoke
};

/* ------------------------------------------------------------------------------------------------
 * IMFTransform：流
 * ---------------------------------------------------------------------------------------------- */

static HRESULT STDMETHODCALLTYPE MjdGetStreamLimits(IMFTransform *This, DWORD *inMin, DWORD *inMax,
                                                    DWORD *outMin, DWORD *outMax)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (inMin == NULL || inMax == NULL || outMin == NULL || outMax == NULL) return E_POINTER;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr)) {
        *inMin = 1;
        *inMax = 1;
        *outMin = 1;
        *outMax = 1;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MjdGetStreamCount(IMFTransform *This, DWORD *inCount, DWORD *outCount)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (inCount == NULL || outCount == NULL) return E_POINTER;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) {
        *inCount = 1;
        *outCount = 1;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

/* 流号固定为 0；客户端收到 E_NOTIMPL 后用固定的 0。本方法不受解锁限制。 */
static HRESULT STDMETHODCALLTYPE MjdGetStreamIDs(IMFTransform *This, DWORD inId, DWORD *inIds,
                                                 DWORD outId, DWORD *outIds)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    (void)inId;
    (void)inIds;
    (void)outId;
    (void)outIds;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) {
        MjlVerbose("GetStreamIDs", "stream ids are fixed to 0");
        hr = E_NOTIMPL;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MjdGetInputStreamInfo(IMFTransform *This, DWORD id, MFT_INPUT_STREAM_INFO *info)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (info == NULL) return E_POINTER;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && id != 0) {
        MjlKey("GetInputStreamInfo", "bad-stream", "stream id %lu is not 0", (unsigned long)id);
        hr = MF_E_INVALIDSTREAMNUMBER;
    }
    if (SUCCEEDED(hr)) {
        info->hnsMaxLatency = 0;
        info->dwFlags = MFT_INPUT_STREAM_WHOLE_SAMPLES | MFT_INPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER;
        info->cbSize = 0;
        info->cbMaxLookahead = 0;
        info->cbAlignment = 1;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MjdGetOutputStreamInfo(IMFTransform *This, DWORD id, MFT_OUTPUT_STREAM_INFO *info)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (info == NULL) return E_POINTER;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && id != 0) {
        MjlKey("GetOutputStreamInfo", "bad-stream", "stream id %lu is not 0", (unsigned long)id);
        hr = MF_E_INVALIDSTREAMNUMBER;
    }
    if (SUCCEEDED(hr)) {
        info->dwFlags = MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER |
                        MFT_OUTPUT_STREAM_FIXED_SAMPLE_SIZE | MFT_OUTPUT_STREAM_PROVIDES_SAMPLES;
        info->cbSize = o->OutputType != NULL ? o->OutputGeom.SampleSize : 0;
        info->cbAlignment = 1;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

/* ------------------------------------------------------------------------------------------------
 * IMFTransform：属性
 * ---------------------------------------------------------------------------------------------- */

/* 硬件 MFT 必须实现 GetAttributes；本方法不受解锁限制。 */
static HRESULT STDMETHODCALLTYPE MjdGetAttributes(IMFTransform *This, IMFAttributes **ppAttrs)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (ppAttrs == NULL) return E_POINTER;
    *ppAttrs = NULL;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) {
        *ppAttrs = o->Attrs;
        IMFAttributes_AddRef(o->Attrs);
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

/* 输入流属性仓：本 MFT 不用。 */
static HRESULT STDMETHODCALLTYPE MjdGetInputStreamAttributes(IMFTransform *This, DWORD id, IMFAttributes **ppAttrs)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    (void)id;
    if (ppAttrs == NULL) return E_POINTER;
    *ppAttrs = NULL;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr)) {
        MjlVerbose("GetInputStreamAttributes", "no per-stream input attributes");
        hr = E_NOTIMPL;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

/* 输出流属性仓：客户端在这里放 MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT(_PROGRESSIVE)，
 * 解码引擎按它定输出纹理池的份数（见 mjpgtypes.h 的 MjtPoolCount）。 */
static HRESULT STDMETHODCALLTYPE MjdGetOutputStreamAttributes(IMFTransform *This, DWORD id,
                                                             IMFAttributes **ppAttrs)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (ppAttrs == NULL) return E_POINTER;
    *ppAttrs = NULL;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && id != 0) {
        MjlKey("GetOutputStreamAttributes", "bad-stream", "stream id %lu is not 0", (unsigned long)id);
        hr = MF_E_INVALIDSTREAMNUMBER;
    }
    if (SUCCEEDED(hr)) {
        MjlVerbose("GetOutputStreamAttributes", "pool count %lu",
                   (unsigned long)MjtPoolCount(o->OutputStreamAttrs));
        *ppAttrs = o->OutputStreamAttrs;
        IMFAttributes_AddRef(o->OutputStreamAttrs);
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

/* ------------------------------------------------------------------------------------------------
 * IMFTransform：媒体类型的协商
 * ---------------------------------------------------------------------------------------------- */

/* 可用输入类型一项：视频、MJPG。本方法不受解锁限制。 */
static HRESULT STDMETHODCALLTYPE MjdGetInputAvailableType(IMFTransform *This, DWORD id, DWORD index,
                                                          IMFMediaType **ppType)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (ppType == NULL) return E_POINTER;
    *ppType = NULL;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr) && id != 0) {
        MjlKey("GetInputAvailableType", "bad-stream", "stream id %lu is not 0", (unsigned long)id);
        hr = MF_E_INVALIDSTREAMNUMBER;
    }
    if (SUCCEEDED(hr)) {
        if (index == 0) {
            hr = mjd_make_input_type(ppType);
        } else {
            MjlVerbose("GetInputAvailableType", "type index %lu is past the one available type",
                       (unsigned long)index);
            hr = MF_E_NO_MORE_TYPES;
        }
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

/* 可用输出类型：输入类型设好之后才有；第 0 项 NV12，第 1 项 YUY2（设备不报 4:2:2 输出时不给）。 */
static HRESULT STDMETHODCALLTYPE MjdGetOutputAvailableType(IMFTransform *This, DWORD id, DWORD index,
                                                           IMFMediaType **ppType)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (ppType == NULL) return E_POINTER;
    *ppType = NULL;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && id != 0) {
        MjlKey("GetOutputAvailableType", "bad-stream", "stream id %lu is not 0", (unsigned long)id);
        hr = MF_E_INVALIDSTREAMNUMBER;
    }
    if (SUCCEEDED(hr) && o->InputType == NULL) {
        MjlKey("GetOutputAvailableType", "no-input-type",
               "the input type is not set, no output type is available");
        hr = MF_E_TRANSFORM_TYPE_NOT_SET;
    }
    if (SUCCEEDED(hr)) {
        if (index == 0) {
            hr = mjd_make_output_type(o, &MFVideoFormat_NV12, ppType);
        } else if (index == 1 && mjd_d3d_supports_yuy2(o)) {
            hr = mjd_make_output_type(o, &MFVideoFormat_YUY2, ppType);
        } else {
            MjlVerbose("GetOutputAvailableType", "type index %lu is past the available types",
                       (unsigned long)index);
            hr = MF_E_NO_MORE_TYPES;
        }
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

/* 输入类型的判定次序见 reference.md 的"类型与属性"一节：主类型与子类型、帧尺寸、受理范围、
 * 按场的隔行方式、正在流化且还有未取出的输出。MFT_SET_TYPE_TEST_ONLY 时只判定、不改状态。 */
static HRESULT STDMETHODCALLTYPE MjdSetInputType(IMFTransform *This, DWORD id, IMFMediaType *type, DWORD flags)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    GUID major = GUID_NULL;
    GUID subtype = GUID_NULL;
    MJD_EVENTS ev = {0};
    char text[64];
    UINT32 width = 0, height = 0, interlace = MFVideoInterlace_Unknown;
    HRESULT hr;

    if (type == NULL) return E_POINTER;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && id != 0) {
        MjlKey("SetInputType", "bad-stream", "stream id %lu is not 0", (unsigned long)id);
        hr = MF_E_INVALIDSTREAMNUMBER;
    }
    if (SUCCEEDED(hr) && IMFMediaType_GetGUID(type, &MF_MT_MAJOR_TYPE, &major) != S_OK) {
        MjlKey("SetInputType", "no-major-type", "MF_MT_MAJOR_TYPE is missing");
        hr = MF_E_INVALIDMEDIATYPE;
    } else if (SUCCEEDED(hr) && !IsEqualGUID(&major, &MFMediaType_Video)) {
        mjd_guid_text(&major, text, sizeof(text));
        MjlKey("SetInputType", "bad-major-type", "major type %s is not video", text);
        hr = MF_E_INVALIDMEDIATYPE;
    }
    if (SUCCEEDED(hr) && IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype) != S_OK) {
        MjlKey("SetInputType", "no-subtype", "MF_MT_SUBTYPE is missing");
        hr = MF_E_INVALIDMEDIATYPE;
    } else if (SUCCEEDED(hr) && !IsEqualGUID(&subtype, &MFVideoFormat_MJPG)) {
        mjd_guid_text(&subtype, text, sizeof(text));
        MjlKey("SetInputType", "bad-subtype", "subtype %s is not MJPG", text);
        hr = MF_E_INVALIDMEDIATYPE;
    }
    if (SUCCEEDED(hr) && mjd_get_pair(type, &MF_MT_FRAME_SIZE, &width, &height) != S_OK) {
        MjlKey("SetInputType", "no-frame-size", "MF_MT_FRAME_SIZE is missing");
        hr = MF_E_INVALIDMEDIATYPE;
    }
    if (SUCCEEDED(hr) && !MjtSizeSupported(width, height)) {
        MjlKey("SetInputType", "bad-size", "frame %lux%lu is outside %lu..%lu in both directions",
               (unsigned long)width, (unsigned long)height, (unsigned long)MJT_SIZE_MIN,
               (unsigned long)MJT_SIZE_MAX);
        hr = MF_E_INVALIDMEDIATYPE;
    }
    if (SUCCEEDED(hr)) {
        interlace = mjd_get_uint32(type, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Unknown);
        if (interlace == MFVideoInterlace_FieldInterleavedUpperFirst ||
            interlace == MFVideoInterlace_FieldInterleavedLowerFirst ||
            interlace == MFVideoInterlace_FieldSingleUpper ||
            interlace == MFVideoInterlace_FieldSingleLower) {
            MjlKey("SetInputType", "interlaced",
                   "interlace mode %lu is a field mode: two pictures in one sample do not fit one D3D11 "
                   "output view",
                   (unsigned long)interlace);
            hr = MF_E_INVALIDMEDIATYPE;
        }
    }
    if (SUCCEEDED(hr) && o->Streaming && o->PendingOutput != 0) {
        MjlKey("SetInputType", "busy", "the input type cannot change while %lu output sample(s) are pending",
               (unsigned long)o->PendingOutput);
        hr = MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING;
    }
    if (SUCCEEDED(hr)) hr = mjd_check_d3d_input(o, width, height);
    if (SUCCEEDED(hr) && (flags & MFT_SET_TYPE_TEST_ONLY) == 0) {
        IMFMediaType *copy = NULL;
        hr = mjd_copy_type(type, &copy);
        if (SUCCEEDED(hr)) {
            if (o->InputType != NULL) IMFMediaType_Release(o->InputType);
            o->InputType = copy;
            o->InputWidth = width;
            o->InputHeight = height;
            /* 输入换了，输出类型要重新协商；YUY2 的"只给 NV12"限制与挂起帧一并作废。 */
            if (o->OutputType != NULL) IMFMediaType_Release(o->OutputType);
            o->OutputType = NULL;
            memset(&o->OutputGeom, 0, sizeof(o->OutputGeom));
            o->Nv12Only = FALSE;
            mjd_free_suspended(o);
            if (o->FormatChangePending) {
                o->FormatChangePending = FALSE;
                o->PendingOutput = o->PendingSamples;
            }
            mjd_finish_drain(o, &ev);
            MjlLine("SetInputType", "input type set: MJPG %lux%lu interlace=%lu", (unsigned long)width,
                    (unsigned long)height, (unsigned long)interlace);
        }
    }
    LeaveCriticalSection(&o->Lock);
    mjd_post_events(o, &ev);
    return hr;
}

/* 输出类型：只收与可用类型的子类型、尺寸相同的类型。MFT_SET_TYPE_TEST_ONLY 时只判定。 */
static HRESULT STDMETHODCALLTYPE MjdSetOutputType(IMFTransform *This, DWORD id, IMFMediaType *type, DWORD flags)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    MJD_EVENTS ev;
    GUID major = GUID_NULL;
    GUID subtype = GUID_NULL;
    char text[64];
    UINT32 width = 0, height = 0;
    MJT_GEOM geom = {0u, 0u, 0u, 0u, 0, 0u, 0u};
    HRESULT hr;

    memset(&ev, 0, sizeof(ev));
    if (type == NULL) return E_POINTER;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && id != 0) {
        MjlKey("SetOutputType", "bad-stream", "stream id %lu is not 0", (unsigned long)id);
        hr = MF_E_INVALIDSTREAMNUMBER;
    }
    if (SUCCEEDED(hr) && (o->Streaming || o->FormatChangePending) && o->PendingOutput != 0) {
        MjlKey("SetOutputType", "busy", "the output type cannot change while %lu output sample(s) are pending",
               (unsigned long)o->PendingOutput);
        hr = MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING;
    }
    if (SUCCEEDED(hr) && o->InputType == NULL) {
        MjlKey("SetOutputType", "no-input-type", "the output type cannot be set before the input type");
        hr = MF_E_TRANSFORM_TYPE_NOT_SET;
    }
    if (SUCCEEDED(hr) && IMFMediaType_GetGUID(type, &MF_MT_MAJOR_TYPE, &major) != S_OK) {
        MjlKey("SetOutputType", "no-major-type", "MF_MT_MAJOR_TYPE is missing");
        hr = MF_E_INVALIDMEDIATYPE;
    } else if (SUCCEEDED(hr) && !IsEqualGUID(&major, &MFMediaType_Video)) {
        mjd_guid_text(&major, text, sizeof(text));
        MjlKey("SetOutputType", "bad-major-type", "major type %s is not video", text);
        hr = MF_E_INVALIDMEDIATYPE;
    }
    if (SUCCEEDED(hr) && IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype) != S_OK) {
        MjlKey("SetOutputType", "no-subtype", "MF_MT_SUBTYPE is missing");
        hr = MF_E_INVALIDMEDIATYPE;
    } else if (SUCCEEDED(hr) && !MjtOutputSubtype(&subtype)) {
        mjd_guid_text(&subtype, text, sizeof(text));
        MjlKey("SetOutputType", "bad-subtype", "subtype %s is neither NV12 nor YUY2", text);
        hr = MF_E_INVALIDMEDIATYPE;
    }
    if (SUCCEEDED(hr) && mjd_get_pair(type, &MF_MT_FRAME_SIZE, &width, &height) != S_OK) {
        MjlKey("SetOutputType", "no-frame-size", "MF_MT_FRAME_SIZE is missing");
        hr = MF_E_INVALIDMEDIATYPE;
    }
    if (SUCCEEDED(hr) && (!MjtOutputGeometry(o->InputWidth, o->InputHeight, &subtype, &geom) ||
                          width != geom.W2 || height != geom.H2)) {
        MjlKey("SetOutputType", "bad-frame-size", "frame %lux%lu does not match the output of the input type",
               (unsigned long)width, (unsigned long)height);
        hr = MF_E_INVALIDMEDIATYPE;
    }
    if (SUCCEEDED(hr)) hr = mjd_check_d3d_usage(o);
    if (SUCCEEDED(hr)) hr = mjd_check_d3d_output(o, &subtype);
    if (SUCCEEDED(hr) && (flags & MFT_SET_TYPE_TEST_ONLY) == 0) {
        IMFMediaType *copy = NULL;
        hr = mjd_copy_type(type, &copy);
        /* 有设备时按输出类型的尺寸与格式建输出纹理池：客户交的设备管理器与自建设备（OwnDevice）
         * 两种路径都要池，池在输出类型或尺寸变化时整体重建。池的样本回收通知传给本对象：下游放掉
         * 一个样本时就再发一次需要输入。 */
#ifdef MJD_TOOL
        if (SUCCEEDED(hr) && o->Dev.TestDevice != NULL) {
            hr = MjdTestPool(&o->Dev, o->Dev.TestPoolSlots,
                             IsEqualGUID(&subtype, &MFVideoFormat_YUY2) ? DXGI_FORMAT_YUY2 : DXGI_FORMAT_NV12,
                             &o->PoolReleaseCb);
        } else
#endif
        if (SUCCEEDED(hr) && (o->DeviceManager != NULL || o->Dev.OwnDevice)) {
            hr = MjdPoolCreate(&o->Dev, MjtPoolCount(o->OutputStreamAttrs), geom.W2, geom.H2,
                               IsEqualGUID(&subtype, &MFVideoFormat_YUY2) ? DXGI_FORMAT_YUY2 : DXGI_FORMAT_NV12,
                               mjd_pool_bind_flags(o), mjd_pool_misc_flags(o), &o->PoolReleaseCb);
            if (FAILED(hr)) {
                MjlKey("SetOutputType", "pool",
                       "the %lux%lu output texture pool could not be built, hr=0x%08lX",
                       (unsigned long)geom.W2, (unsigned long)geom.H2, (unsigned long)hr);
            }
        }
        if (SUCCEEDED(hr)) {
            if (o->OutputType != NULL) IMFMediaType_Release(o->OutputType);
            o->OutputType = copy;
            o->OutputGeom = geom;
            mjd_guid_text(&subtype, text, sizeof(text));
            MjlLine("SetOutputType", "output type set: %s %lux%lu stride=%lu sample=%lu", text,
                    (unsigned long)geom.W2, (unsigned long)geom.H2, (unsigned long)geom.Stride,
                    (unsigned long)geom.SampleSize);
            /* 挂起的一帧按新输出类型解出来，并立即发 HaveOutput。 */
            mjd_kick_suspended(o, &ev);
            /* 设备丢失之后客户交来另一份设备管理器：池按新设备重新建好，这里恢复要输入，客户不必再发
             * 一次 START_OF_STREAM（两次恢复的触发见 design.md 的"设备丢失"一节）。 */
            if (o->ResumeNeedInput && o->Streaming) {
                o->ResumeNeedInput = FALSE;
                o->AcceptNeedInput = TRUE;
                MjlLine("SetOutputType", "the pool is rebuilt on the device the client handed in: need input resumes");
                mjd_maybe_need_input(o, &ev);
            }
        } else {
            /* 池建不出来就没有可用的输出类型：清掉它，客户端重新协商。 */
            if (copy != NULL) IMFMediaType_Release(copy);
            if (o->OutputType != NULL) IMFMediaType_Release(o->OutputType);
            o->OutputType = NULL;
            memset(&o->OutputGeom, 0, sizeof(o->OutputGeom));
        }
    }
    LeaveCriticalSection(&o->Lock);
    mjd_post_events(o, &ev);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MjdGetInputCurrentType(IMFTransform *This, DWORD id, IMFMediaType **ppType)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (ppType == NULL) return E_POINTER;
    *ppType = NULL;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && id != 0) {
        MjlKey("GetInputCurrentType", "bad-stream", "stream id %lu is not 0", (unsigned long)id);
        hr = MF_E_INVALIDSTREAMNUMBER;
    }
    if (SUCCEEDED(hr)) {
        if (o->InputType == NULL) {
            MjlVerbose("GetInputCurrentType", "the input type is not set");
            hr = MF_E_TRANSFORM_TYPE_NOT_SET;
        } else {
            hr = mjd_copy_type(o->InputType, ppType);
        }
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MjdGetOutputCurrentType(IMFTransform *This, DWORD id, IMFMediaType **ppType)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (ppType == NULL) return E_POINTER;
    *ppType = NULL;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && id != 0) {
        MjlKey("GetOutputCurrentType", "bad-stream", "stream id %lu is not 0", (unsigned long)id);
        hr = MF_E_INVALIDSTREAMNUMBER;
    }
    if (SUCCEEDED(hr)) {
        if (o->OutputType == NULL) {
            MjlVerbose("GetOutputCurrentType", "the output type is not set");
            hr = MF_E_TRANSFORM_TYPE_NOT_SET;
        } else {
            hr = mjd_copy_type(o->OutputType, ppType);
        }
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

/* ------------------------------------------------------------------------------------------------
 * IMFTransform：状态与消息
 * ---------------------------------------------------------------------------------------------- */

/* 异步 MFT 的输入状态由未应答的 METransformNeedInput 决定：有一个待答的需要输入时可收数据。 */
static HRESULT STDMETHODCALLTYPE MjdGetInputStatus(IMFTransform *This, DWORD id, DWORD *flags)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (flags == NULL) return E_POINTER;
    *flags = 0;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && id != 0) {
        MjlKey("GetInputStatus", "bad-stream", "stream id %lu is not 0", (unsigned long)id);
        hr = MF_E_INVALIDSTREAMNUMBER;
    }
    if (SUCCEEDED(hr) && o->NeedInputPending != 0u) {
        *flags = MFT_INPUT_STATUS_ACCEPT_DATA;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MjdGetOutputStatus(IMFTransform *This, DWORD *flags)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    if (flags == NULL) return E_POINTER;
    *flags = 0;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && o->PendingOutput != 0) {
        *flags = MFT_OUTPUT_STATUS_SAMPLE_READY;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MjdSetOutputBounds(IMFTransform *This, LONGLONG lower, LONGLONG upper)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    (void)lower;
    (void)upper;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr)) {
        hr = E_NOTIMPL;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MjdProcessEvent(IMFTransform *This, DWORD id, IMFMediaEvent *event)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    (void)id;
    (void)event;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr)) {
        hr = E_NOTIMPL;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

/* 一次被丢弃的输入帧的收尾：计数、给下一个输出设不连续、立即再发一个需要输入。调用者持有对象锁。 */
static HRESULT mjd_drop_frame(MJD_OBJECT *o, MJD_EVENTS *ev)
{
    MjlCount(MJL_COUNT_DROPPED, 1u);
    o->NextDiscontinuity = TRUE;
    mjd_maybe_need_input(o, ev);
    return S_OK;
}

/* 异步处理的输入：消耗一个 METransformNeedInput，解析、按类型判定、解码，把输出放进待取队列并发
 * METransformHaveOutput；拒绝与提交失败按丢帧处理（写原因、计数、立即再发需要输入）。
 * 解析拒绝、没有空槽与解码失败都返回 S_OK：客户按事件继续送下一帧。 */
static HRESULT STDMETHODCALLTYPE MjdProcessInput(IMFTransform *This, DWORD id, IMFSample *sample, DWORD flags)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    MJD_EVENTS ev;
    IMFMediaBuffer *buffer = NULL;
    MJP_FRAME frame;
    MJP_REJECT why;
    IMFSample *out = NULL;
    GUID subtype = GUID_NULL;
    BYTE *data = NULL;
    DWORD maxLen = 0, curLen = 0;
    UINT32 bytes = 0, slot = 0;
    LONGLONG time = 0, duration = 0;
    BOOL changed = FALSE, hasTime = FALSE, hasDuration = FALSE, sampleChange;
    HRESULT hr;

    memset(&ev, 0, sizeof(ev));
    (void)flags;
    if (sample == NULL) return E_POINTER;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && id != 0) {
        MjlKey("ProcessInput", "bad-stream", "stream id %lu is not 0", (unsigned long)id);
        hr = MF_E_INVALIDSTREAMNUMBER;
    }
    if (SUCCEEDED(hr) && o->InputType == NULL) {
        MjlKey("ProcessInput", "no-input-type", "the input type is not set");
        hr = MF_E_TRANSFORM_TYPE_NOT_SET;
    }
    if (SUCCEEDED(hr) && o->OutputType == NULL) {
        MjlKey("ProcessInput", "no-output-type", "the output type is not set");
        hr = MF_E_TRANSFORM_TYPE_NOT_SET;
    }
    if (SUCCEEDED(hr) && (o->NeedInputPending == 0u || !o->AcceptNeedInput || o->Draining)) {
        MjlVerbose("ProcessInput", "no METransformNeedInput is pending: the sample is refused (%lu pending, "
                   "accept=%d, draining=%d)", (unsigned long)o->NeedInputPending, (int)o->AcceptNeedInput,
                   (int)o->Draining);
        hr = MF_E_NOTACCEPTING;
    }
    if (FAILED(hr)) {
        LeaveCriticalSection(&o->Lock);
        mjd_post_events(o, &ev);
        return hr;
    }
    o->NeedInputPending = 0u;
    MjlCount(MJL_COUNT_FRAMES_IN, 1u);

    /* 说明页要求每帧之前 TestDevice。引擎自己按说明页的次序重建；重建之后不再给出当前输出类型时，
     * 向客户报 MEError（状态是 MF_E_UNSUPPORTED_D3D_TYPE），这一帧丢掉、不再要输入，由客户决定
     * 重新协商还是停流。 */
    hr = MjdTestDevice(&o->Dev, &changed);
    if (changed && SUCCEEDED(hr)) {
        MjlVerbose("ProcessInput", "the DXGI device was rebuilt on this frame (device_changes counted by the engine)");
    }
    if (FAILED(hr)) {
        mjd_device_error(o, &ev);
        hr = S_OK;
        goto unlock;
    }

    /* 自建设备在上一次重开失败之后是关着的（池也没有）。在等它回来时本 MFT 不要输入，帧到不了这里；
     * 到了也只丢弃这一帧、不再要输入，重开留给定时器。不在等时先试一次重开：成功时这一帧仍然解，
     * 设备还没有回来时开始等，回来了而不给出当前输出时发一次 MEError（mjd_own_reopen）。 */
    if (o->Dev.OwnDevice && !o->Dev.Open) {
        if (!o->WaitingDevice) {
            mjd_own_reopen(o, &ev, o->Dev.ReopenHr);
        }
        if (!o->Dev.Open) {
            if (o->AcceptNeedInput) {
                MjlKey("ProcessInput", "drop-device-closed",
                       "drop: the own device is still closed (reopen hr=0x%08lX, engine wrote the step above): "
                       "no need input until the retry brings it back", (unsigned long)o->Dev.ReopenHr);
            }
            hr = mjd_drop_frame(o, &ev);
            goto unlock;
        }
    }

    hr = IMFSample_ConvertToContiguousBuffer(sample, &buffer);
    if (FAILED(hr)) {
        MjlKey("ProcessInput", "drop-buffer", "drop: ConvertToContiguousBuffer hr=0x%08lX", (unsigned long)hr);
        hr = mjd_drop_frame(o, &ev);
        goto unlock;
    }
    hr = IMFMediaBuffer_Lock(buffer, &data, &maxLen, &curLen);
    if (FAILED(hr) || data == NULL || (curLen == 0u && maxLen == 0u)) {
        if (SUCCEEDED(hr)) {
            MjlKey("ProcessInput", "drop-buffer", "drop: the input buffer holds no byte");
            (void)IMFMediaBuffer_Unlock(buffer);
            hr = E_FAIL;
        } else {
            MjlKey("ProcessInput", "drop-lock", "drop: IMFMediaBuffer::Lock hr=0x%08lX", (unsigned long)hr);
        }
        hr = mjd_drop_frame(o, &ev);
        goto unlock;
    }
    bytes = curLen != 0u ? curLen : maxLen;
    memset(&frame, 0, sizeof(frame));
    memset(&why, 0, sizeof(why));
    if (!MjpParse(data, bytes, &frame, &why)) {
        MjlKey("ProcessInput", "drop-parse", "drop: the JPEG header is rejected at %s=0x%lX",
               why.Field != NULL ? why.Field : "unknown", (unsigned long)why.Value);
        (void)IMFMediaBuffer_Unlock(buffer);
        hr = mjd_drop_frame(o, &ev);
        goto unlock;
    }
    if (frame.SecondImage) {
        /* EOI 之后还有第二张图：只解第一张，不按丢帧算。 */
        MjlKey("ProcessInput", "second-image",
               "the sample holds a second image after the first EOI: only the first one is decoded");
    }
    if (IMFSample_GetSampleTime(sample, &time) == S_OK) hasTime = TRUE;
    if (IMFSample_GetSampleDuration(sample, &duration) == S_OK) hasDuration = TRUE;

    /* 输出是 YUY2 而这一帧不是 4:2:2：不再给 YUY2，按格式变化挂起这一帧。 */
    (void)IMFMediaType_GetGUID(o->OutputType, &MF_MT_SUBTYPE, &subtype);
    sampleChange = IsEqualGUID(&subtype, &MFVideoFormat_YUY2) && frame.Sampling != MJP_SAMP_422;
    if (sampleChange) {
        o->Nv12Only = TRUE;
    }
    if (frame.Width != o->InputWidth || frame.Height != o->InputHeight || sampleChange) {
        hr = mjd_suspend_frame(o, &frame, data, hasTime, time, hasDuration, duration);
        (void)IMFMediaBuffer_Unlock(buffer);
        if (FAILED(hr)) {
            MjlCount(MJL_COUNT_DROPPED, 1u);
            o->NextDiscontinuity = TRUE;
            mjd_maybe_need_input(o, &ev);
            hr = S_OK;
        } else {
            ev.HaveOutput++;
            hr = S_OK;
        }
        goto unlock;
    }

    hr = MjdPoolAcquire(&o->Dev, &slot);
    if (FAILED(hr)) {
        if (hr == MF_E_NOTACCEPTING) {
            MjlKey("ProcessInput", "drop-no-slot",
                   "drop: no free slot in a pool of %lu slot(s): every sample is with the decoder or downstream",
                   (unsigned long)o->Dev.Slots);
        } else {
            /* 空闲槽的媒体缓冲备不好（引擎已写那一步的原因）：这一帧不解。 */
            MjlKey("ProcessInput", "drop-slot-buffer",
                   "drop: a free slot could not get a media buffer for its layer (hr=0x%08lX, engine wrote the "
                   "step above)", (unsigned long)hr);
        }
        (void)IMFMediaBuffer_Unlock(buffer);
        hr = mjd_drop_frame(o, &ev);
        goto unlock;
    }
    /* 没有设备管理器时（自建设备，mjpgsys.c）池里的纹理只供解码：样本不交出，解完槽当场归还，
     * 随后在对象锁里（没有别的解码能取到这个槽）把该层拷进系统内存样本。设备换过时引擎把这一帧
     * 移到新池的槽上并改写 slot，拷贝与日志按改写后的槽。 */
    hr = MjdDecode(&o->Dev, &slot, &frame, data, o->Dev.OwnDevice ? NULL : &out);
    (void)IMFMediaBuffer_Unlock(buffer);
    if (FAILED(o->Dev.RebuildHr)) {
        mjd_device_error(o, &ev);
        hr = S_OK;
        goto unlock;
    }
    if (FAILED(hr) && mjd_device_lost(o, &ev, hr)) {
        /* 设备丢失：这一帧丢弃。自建设备由引擎重开，重开之后仍然要输入；客户管理器一路等客户重新
         * 协商（mjd_device_lost 里已停止要输入并报了 MEError）。 */
        hr = S_OK;
        goto unlock;
    }
    if (FAILED(hr)) {
        MjlKey("ProcessInput", "drop-decode",
               "drop: the decoder returned hr=0x%08lX for the %s %lux%lu frame (engine wrote the step above)",
               (unsigned long)hr, mjd_output_subtype_name(o), (unsigned long)frame.Width,
               (unsigned long)frame.Height);
        hr = mjd_drop_frame(o, &ev);
        goto unlock;
    }
    /* 自建设备：拷不出来就按丢帧处理。 */
    if (o->Dev.OwnDevice) {
        IMFSample *system = NULL;

        hr = MjsCopyToSystem(&o->Dev, slot, &o->OutputGeom, o->Dev.PoolFormat, &system);
        if ((FAILED(hr) || system == NULL) && mjd_device_lost(o, &ev, FAILED(hr) ? hr : E_FAIL)) {
            /* 拷贝失败的原因是设备丢失：这一帧丢弃，不写 drop-system-copy 的原因行。 */
            hr = S_OK;
            goto unlock;
        }
        if (FAILED(hr) || system == NULL) {
            MjlKey("ProcessInput", "drop-system-copy",
                   "drop: the %s %lux%lu frame could not be copied into a system-memory sample (hr=0x%08lX)",
                   mjd_output_subtype_name(o), (unsigned long)frame.Width, (unsigned long)frame.Height,
                   (unsigned long)hr);
            hr = mjd_drop_frame(o, &ev);
            goto unlock;
        }
        out = system;
    } else if (out == NULL) {
        MjlKey("ProcessInput", "drop-no-sample",
               "drop: the %lux%lu frame decoded without an output sample", (unsigned long)frame.Width,
               (unsigned long)frame.Height);
        hr = mjd_drop_frame(o, &ev);
        goto unlock;
    }
    mjd_copy_times(out, hasTime, time, hasDuration, duration);
    mjd_set_discontinuity(out, o->NextDiscontinuity);
    o->NextDiscontinuity = FALSE;
    if (!mjd_enqueue_output(o, out)) {
        /* 队列满只可能是并发或调用次序出错：这一帧丢掉。样本已放掉，池里的槽随跟踪样本的回调
         * 归还（系统内存样本的槽在拷贝之后已经归还）。 */
        hr = mjd_drop_frame(o, &ev);
        goto unlock;
    }
    MjlCount(MJL_COUNT_DECODED, 1u);
    ev.HaveOutput++;
    MjlVerbose("ProcessInput", "%s %lux%lu decoded into slot %lu (pending output %lu)",
               mjd_output_subtype_name(o), (unsigned long)frame.Width, (unsigned long)frame.Height,
               (unsigned long)slot, (unsigned long)o->PendingOutput);
    hr = S_OK;

unlock:
    /* 取到的连续缓冲在所有路径上都放掉：解码成功、解析拒绝、没有空槽与各条丢帧都一样一次。 */
    if (buffer != NULL) IMFMediaBuffer_Release(buffer);
    LeaveCriticalSection(&o->Lock);
    mjd_post_events(o, &ev);
    return hr;
}

/* 异步处理的输出：只对应已发的一个 METransformHaveOutput。格式变化时返回
 * MF_E_TRANSFORM_STREAM_CHANGE 并在 dwStatus 上带 MFT_OUTPUT_DATA_BUFFER_FORMAT_CHANGE；交出样本后
 * 有空槽就发下一个需要输入；排空的最后一个输出之后发 METransformDrainComplete。不返回
 * MF_E_TRANSFORM_NEED_MORE_INPUT。 */
static HRESULT STDMETHODCALLTYPE MjdProcessOutput(IMFTransform *This, DWORD flags, DWORD count,
                                                  MFT_OUTPUT_DATA_BUFFER *buffers, DWORD *status)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    MJD_EVENTS ev;
    HRESULT hr;

    memset(&ev, 0, sizeof(ev));
    (void)flags;
    /* pOutputSamples 是 [in, out]（调用方分配的数组），pdwStatus 是 [out]，说明页都没有写可以为空
     * [SDK: um\mftransform.h]
     * [参考: ext-src/ms-sdk-api-mf/sdk-api-src/content/mftransform/nf-mftransform-imftransform-processoutput.md]；
     * 上游 mesa 的编码 MFT 对空的 pdwStatus 同样回 E_POINTER [参考:
     * ext-src/mesa-main/src/gallium/frontends/mediafoundation/mftransform.cpp]。
     * 在加锁与改状态之前拒绝：已发的 HaveOutput 与待取的输出都不变，客户传好参数再调一次即可取到。 */
    if (buffers == NULL || status == NULL) {
        MjlKey("ProcessOutput", "null-pointer",
               "refused with E_POINTER before any state change: pOutputSamples=%s pdwStatus=%s "
               "(neither parameter is optional)",
               buffers == NULL ? "NULL" : "set", status == NULL ? "NULL" : "set");
        return E_POINTER;
    }
    *status = 0;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr) && count < 1) {
        MjlKey("ProcessOutput", "no-buffer", "the output buffer count is 0");
        hr = E_INVALIDARG;
    }
    if (SUCCEEDED(hr) && buffers[0].pSample != NULL) {
        MjlKey("ProcessOutput", "client-sample",
               "the client supplied an output sample: this MFT provides its own (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES)");
        hr = E_INVALIDARG;
    }
    if (SUCCEEDED(hr) && (o->PendingOutput == 0u ||
        (!o->FormatChangePending && (o->PendingSamples == 0u || o->Pending[o->PendingHead] == NULL)))) {
        MjlKey("ProcessOutput", "no-output",
               "there is no METransformHaveOutput to answer: no output sample is waiting");
        hr = E_UNEXPECTED;
    }
    if (SUCCEEDED(hr)) {
        buffers[0].dwStatus = 0;
        if (o->FormatChangePending) {
            o->FormatChangePending = FALSE;
            o->PendingOutput = 0u;
            buffers[0].dwStatus = (DWORD)MFT_OUTPUT_DATA_BUFFER_FORMAT_CHANGE;
            *status = (DWORD)MFT_OUTPUT_DATA_BUFFER_FORMAT_CHANGE;
            MjlLine("ProcessOutput", "format change: the %s output of %lux%lu is no longer available, "
                    "the client must set the output type again", mjd_output_subtype_name(o),
                    (unsigned long)o->InputWidth, (unsigned long)o->InputHeight);
            hr = MF_E_TRANSFORM_STREAM_CHANGE;
        } else {
            IMFSample *sample = o->Pending[o->PendingHead];

            o->Pending[o->PendingHead] = NULL;
            o->PendingHead = (o->PendingHead + 1u) % MJD_MAX_SLOTS;
            o->PendingSamples--;
            o->PendingOutput--;
            /* 引用转给客户：不需要再加一次。 */
            buffers[0].pSample = sample;
            MjlVerbose("ProcessOutput", "one sample handed to the client (%lu output(s) left)",
                       (unsigned long)o->PendingOutput);
            mjd_finish_drain(o, &ev);
            mjd_maybe_need_input(o, &ev);
            hr = S_OK;
        }
    }
    LeaveCriticalSection(&o->Lock);
    mjd_post_events(o, &ev);
    return hr;
}

/* ProcessMessage：状态与随消息发出的事件。锁内只改状态与攒事件，出锁后入队。
 * - SET_D3D_MANAGER：存下管理器、关掉设备与池；设备丢失之后客户交来另一份管理器时清掉本轮的
 *   MEError 标记，池重建之后恢复要输入。
 * - START_OF_STREAM：置流化与"可要输入"，有空槽就发一个需要输入。
 * - END_OF_STREAM：需要输入的计数清零，之后不再发（已有的待取输出保留给客户）。
 * - DRAIN：不再要输入；待取队列空时当场发 DrainComplete，否则等最后一个输出交出时发。
 * - FLUSH：丢掉挂起的帧与待取输出（样本交还池），需要输入的计数清零，直到下一个 START_OF_STREAM。
 * - MARKER：在已经入队的 HaveOutput 之后发 Marker（事件值是 ulParam），标记期间仍然要输入。 */
static HRESULT STDMETHODCALLTYPE MjdProcessMessage(IMFTransform *This, MFT_MESSAGE_TYPE message, ULONG_PTR param)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    MJD_EVENTS ev;
    HRESULT hr;

    memset(&ev, 0, sizeof(ev));
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (FAILED(hr)) {
        LeaveCriticalSection(&o->Lock);
        return hr;
    }
    switch (message) {
    case MFT_MESSAGE_SET_D3D_MANAGER: {
        IMFDXGIDeviceManager *manager = NULL;
        BOOL otherManager;
        /* 流化中仍然拒绝换管理器，只有一处例外：设备已经丢失、本 MFT 已经发过 MEError 并停止要输入
         * 之后，客户交来另一份管理器就是客户"换设备"的动作（下面按是否另一份判定）。拒绝它客户就
         * 没有别的路可走：停止要输入之后不会再有帧，TestDevice 也就不会再被问到。 */
        if (o->Streaming && !o->LostReported) {
            MjlKey("ProcessMessage", "d3d-manager-while-streaming",
                   "the D3D manager cannot change while streaming");
            hr = MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING;
            break;
        }
        if (param != 0) {
            hr = IUnknown_QueryInterface((IUnknown *)param, &IID_IMFDXGIDeviceManager, (void **)&manager);
            if (FAILED(hr)) {
                MjlKey("ProcessMessage", "bad-d3d-manager",
                       "SET_D3D_MANAGER param is not an IMFDXGIDeviceManager, hr=0x%08lX",
                       (unsigned long)hr);
                break;
            }
        }
        otherManager = manager != o->DeviceManager;
        if (o->Streaming && !otherManager) {
            /* 还是同一份管理器：没有换设备，这一轮的标记不清，仍然拒绝。 */
            if (manager != NULL) IMFDXGIDeviceManager_Release(manager);
            MjlKey("ProcessMessage", "d3d-manager-while-streaming",
                   "the D3D manager cannot change while streaming (the same manager was handed in again)");
            hr = MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING;
            break;
        }
        if (o->DeviceManager != NULL) IMFDXGIDeviceManager_Release(o->DeviceManager);
        o->DeviceManager = manager;
        /* 管理器换了：设备、输出纹理池与待取的输出都作废；下一次 SetInputType 时按新的管理器重开，
         * 能力读数作废。挂起的帧也放掉（新的设备还没有协商过输出类型）。 */
        o->AcceptNeedInput = FALSE;
        o->NeedInputPending = 0u;
        mjd_release_pending(o);
        mjd_free_suspended(o);
        o->DrainFinal = FALSE;
        MjdClose(&o->Dev);
        o->Dev.CapsValid = 0;
        /* 自建设备关掉了（OwnDevice 回 0），不再等它回来；此后的设备来自客户交来的管理器。 */
        mjd_stop_reopen(o);
        MjlLine("ProcessMessage", "D3D manager %s", manager != NULL ? "set" : "cleared");
        if (otherManager && o->LostReported) {
            /* 客户换设备：这一轮设备丢失到此结束，下一轮再丢失时重新发一次 MEError。要输入等池按新设备
             * 建好之后再恢复（SetOutputType 里），客户因此不必再发一次 START_OF_STREAM。 */
            o->LostReported = FALSE;
            o->ResumeNeedInput = TRUE;
            MjlLine("ProcessMessage",
                    "the client brought another device manager after a lost device: need input resumes when the "
                    "output type is set again");
        }
        hr = S_OK;
        break;
    }
    case MFT_MESSAGE_NOTIFY_BEGIN_STREAMING:
        o->Streaming = TRUE;
        o->Draining = FALSE;
        MjlVerbose("ProcessMessage", "streaming begins");
        hr = S_OK;
        break;
    case MFT_MESSAGE_NOTIFY_END_STREAMING:
        o->Streaming = FALSE;
        o->AcceptNeedInput = FALSE;
        o->NeedInputPending = 0u;
        MjlVerbose("ProcessMessage", "streaming ends");
        hr = S_OK;
        break;
    case MFT_MESSAGE_NOTIFY_START_OF_STREAM:
        if (FAILED(o->Dev.RebuildHr)) {
            BOOL changed = FALSE;

            hr = MjdTestDevice(&o->Dev, &changed);
            if (FAILED(hr)) {
                MjlKey("ProcessMessage", "device-unavailable", "START_OF_STREAM needs a rebuilt pool: hr=0x%08lX",
                       (unsigned long)hr);
                break;
            }
        }
        if (o->InputType == NULL || o->OutputType == NULL) {
            MjlKey("ProcessMessage", "no-media-type",
                   "START_OF_STREAM needs both types, input=%s output=%s",
                   o->InputType != NULL ? "set" : "unset", o->OutputType != NULL ? "set" : "unset");
            hr = MF_E_TRANSFORM_TYPE_NOT_SET;
            break;
        }
        o->Streaming = TRUE;
        o->Draining = FALSE;
        o->DrainFinal = FALSE;
        o->AcceptNeedInput = TRUE;
        o->NeedInputPending = 0u;
        /* 客户重新协商并重新开始流化：下一轮设备丢失再报一次 MEError。 */
        o->LostReported = FALSE;
        o->ResumeNeedInput = FALSE;
        MjlLine("ProcessMessage", "start of stream");
        /* 自建设备关着而没有在等（上一轮报过 MEError，客户没有重设输入类型就重新开始）：先试一次重开，
         * 成功就仍然要输入，设备还没有回来就开始等，仍不给出当前输出就再报一次 MEError。在等时不动，
         * 定时器把设备带回来之后再要输入。 */
        if (o->Dev.OwnDevice && !o->Dev.Open && !o->WaitingDevice) {
            mjd_own_reopen(o, &ev, o->Dev.ReopenHr);
        }
        mjd_maybe_need_input(o, &ev);
        hr = S_OK;
        break;
    case MFT_MESSAGE_NOTIFY_END_OF_STREAM:
        o->Streaming = FALSE;
        o->Draining = FALSE;
        o->AcceptNeedInput = FALSE;
        o->NeedInputPending = 0u;
        MjlLine("ProcessMessage", "end of stream: no need input until the next start of stream");
        hr = S_OK;
        break;
    case MFT_MESSAGE_COMMAND_FLUSH: {
        UINT32 dropped = o->PendingOutput;
        o->Draining = FALSE;
        o->AcceptNeedInput = FALSE;
        o->NeedInputPending = 0u;
        o->DrainFinal = FALSE;
        mjd_free_suspended(o);
        mjd_release_pending(o);
        o->NextDiscontinuity = TRUE;
        MjlLine("ProcessMessage", "flush: %lu waiting output(s) and the suspended frame (if any) dropped",
                (unsigned long)dropped);
        hr = S_OK;
        break;
    }
    case MFT_MESSAGE_COMMAND_DRAIN:
        o->Draining = TRUE;
        o->AcceptNeedInput = FALSE;
        o->NeedInputPending = 0u;
        MjlLine("ProcessMessage", "drain: no more need input, %lu output(s) still waiting",
                (unsigned long)o->PendingOutput);
        o->DrainFinal = TRUE;
        mjd_finish_drain(o, &ev);
        hr = S_OK;
        break;
    case MFT_MESSAGE_COMMAND_MARKER:
        MjlVerbose("ProcessMessage", "marker %llu queued after the waiting outputs", (unsigned long long)param);
        ev.Marker++;
        ev.MarkerValue = param;
        hr = S_OK;
        break;
    case MFT_MESSAGE_COMMAND_TICK:
    case MFT_MESSAGE_NOTIFY_RELEASE_RESOURCES:
    case MFT_MESSAGE_NOTIFY_REACQUIRE_RESOURCES:
        MjlVerbose("ProcessMessage", "message %lu needs no state change", (unsigned long)message);
        hr = S_OK;
        break;
    default:
        MjlVerbose("ProcessMessage", "message %lu is ignored", (unsigned long)message);
        hr = S_OK;
        break;
    }
    LeaveCriticalSection(&o->Lock);
    mjd_post_events(o, &ev);
    return hr;
}

/* ------------------------------------------------------------------------------------------------
 * IMFMediaEventGenerator：四个方法转给标准事件队列，不取对象锁
 * ---------------------------------------------------------------------------------------------- */

static HRESULT STDMETHODCALLTYPE MjdGetEvent(IMFMediaEventGenerator *This, DWORD flags, IMFMediaEvent **ppEvent)
{
    MJD_OBJECT *o = mjd_from_events(This);

    return IMFMediaEventQueue_GetEvent(o->EventQueue, flags, ppEvent);
}

static HRESULT STDMETHODCALLTYPE MjdBeginGetEvent(IMFMediaEventGenerator *This, IMFAsyncCallback *callback,
                                                  IUnknown *state)
{
    MJD_OBJECT *o = mjd_from_events(This);

    return IMFMediaEventQueue_BeginGetEvent(o->EventQueue, callback, state);
}

static HRESULT STDMETHODCALLTYPE MjdEndGetEvent(IMFMediaEventGenerator *This, IMFAsyncResult *result,
                                                 IMFMediaEvent **ppEvent)
{
    MJD_OBJECT *o = mjd_from_events(This);

    return IMFMediaEventQueue_EndGetEvent(o->EventQueue, result, ppEvent);
}

static HRESULT STDMETHODCALLTYPE MjdQueueEvent(IMFMediaEventGenerator *This, MediaEventType type,
                                                REFGUID extendedType, HRESULT status,
                                                const PROPVARIANT *value)
{
    MJD_OBJECT *o = mjd_from_events(This);

    return IMFMediaEventQueue_QueueEventParamVar(o->EventQueue, type, extendedType, status, value);
}

/* ------------------------------------------------------------------------------------------------
 * IMFShutdown
 * ---------------------------------------------------------------------------------------------- */

static HRESULT STDMETHODCALLTYPE MjdShutdown(IMFShutdown *This)
{
    MJD_OBJECT *o = mjd_from_shutdown(This);
    BOOL first = FALSE;
    HRESULT hr = S_OK;

    EnterCriticalSection(&o->Lock);
    if (!o->ShutDown) {
        /* 状态先置好：GetShutdownStatus 在锁里读它，客户从这里起看到 MFSHUTDOWN_COMPLETED。
         * 事件队列自带锁、关闭会回调到下游，按文件头与 design.md 的"锁与事件"一节放到出锁之后再关。 */
        o->ShutDown = TRUE;
        o->Streaming = FALSE;
        o->Draining = FALSE;
        o->AcceptNeedInput = FALSE;
        o->NeedInputPending = 0u;
        o->DrainFinal = FALSE;
        mjd_release_pending(o);
        mjd_free_suspended(o);
        /* 自建设备还没有回来就关闭：不设等待上限（没有出处），等了多久、试了几次在这里记一行。 */
        if (o->WaitingDevice) {
            MjlLine("Shutdown", "the own device was not back after %llu ms and %lu reopen attempt(s): the wait "
                    "ends with the shutdown", (unsigned long long)(GetTickCount64() - o->Dev.LostTick),
                    (unsigned long)o->Dev.ReopenAttempts);
        }
        mjd_stop_reopen(o);
        /* 关掉设备与输出纹理池：关闭之后不再解码。 */
        MjdClose(&o->Dev);
        o->Dev.CapsValid = 0;
        if (o->DeviceManager != NULL) {
            IMFDXGIDeviceManager_Release(o->DeviceManager);
            o->DeviceManager = NULL;
        }
        first = TRUE;
    }
    LeaveCriticalSection(&o->Lock);
    if (first) {
        /* 等可能正在运行的重开回调结束（它要对象锁，因此在锁外等）：此后不再有重开，也不再有它发的
         * 事件进队列。 */
        WaitForThreadpoolTimerCallbacks(o->ReopenTimer, TRUE);
        hr = IMFMediaEventQueue_Shutdown(o->EventQueue);
        if (SUCCEEDED(hr)) {
            MjlLine("Shutdown", "event queue shut down");
            hr = S_OK;
        }
        /* 汇总行只在第一次关闭时写：客户不再用本对象之后，日志不再有新的帧与事件。锁外写，不占对象锁。 */
        MjlSummary();
    }
    return hr;
}

/* 关闭之前不写 *status、回 MF_E_INVALIDREQUEST：说明页规定这时回这个码，而 MFSHUTDOWN_STATUS 只有
 * INITIATED 与 COMPLETED 两个取值，回 INITIATED 会被客户读成"正在关闭"。
 * [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfidl\nf-mfidl-imfshutdown-getshutdownstatus.md:88-105]
 * 关闭之后回 S_OK 与 MFSHUTDOWN_COMPLETED（异步 MFT 的说明页要求不回 INITIATED）。 */
static HRESULT STDMETHODCALLTYPE MjdGetShutdownStatus(IMFShutdown *This, MFSHUTDOWN_STATUS *status)
{
    MJD_OBJECT *o = mjd_from_shutdown(This);
    HRESULT hr;

    if (status == NULL) return E_POINTER;
    EnterCriticalSection(&o->Lock);
    if (o->ShutDown) {
        *status = MFSHUTDOWN_COMPLETED;
        hr = S_OK;
    } else {
        MjlKey("GetShutdownStatus", "not-shutdown",
               "the object has not been shut down: the status is not written and MF_E_INVALIDREQUEST "
               "(0xC00D36B2) is returned");
        hr = MF_E_INVALIDREQUEST;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

/* ------------------------------------------------------------------------------------------------
 * 流数固定为 1：DeleteInputStream 与 AddInputStreams 返回 E_NOTIMPL
 * ---------------------------------------------------------------------------------------------- */

static HRESULT STDMETHODCALLTYPE MjdDeleteInputStreamStub(IMFTransform *This, DWORD id)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    (void)id;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr)) {
        hr = E_NOTIMPL;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MjdAddInputStreamsStub(IMFTransform *This, DWORD count, DWORD *ids)
{
    MJD_OBJECT *o = mjd_from_transform(This);
    HRESULT hr;

    (void)count;
    (void)ids;
    EnterCriticalSection(&o->Lock);
    hr = mjd_check_shutdown(o);
    if (SUCCEEDED(hr)) hr = mjd_unlocked(o);
    if (SUCCEEDED(hr)) {
        hr = E_NOTIMPL;
    }
    LeaveCriticalSection(&o->Lock);
    return hr;
}

/* ------------------------------------------------------------------------------------------------
 * 虚表：次序按 mftransform.h 的 IMFTransformVtbl、mfobjects.h 的 IMFMediaEventGeneratorVtbl 与
 * mfidl.h 的 IMFShutdownVtbl。输入与输出两侧签名相同的方法共用一个实现。
 * ---------------------------------------------------------------------------------------------- */

static const IMFTransformVtbl MjdTransformVtbl = {
    MjdTransformQueryInterface, MjdTransformAddRef, MjdTransformRelease,
    MjdGetStreamLimits, MjdGetStreamCount, MjdGetStreamIDs,
    MjdGetInputStreamInfo, MjdGetOutputStreamInfo,
    MjdGetAttributes, MjdGetInputStreamAttributes, MjdGetOutputStreamAttributes,
    MjdDeleteInputStreamStub, MjdAddInputStreamsStub,
    MjdGetInputAvailableType, MjdGetOutputAvailableType,
    MjdSetInputType, MjdSetOutputType,
    MjdGetInputCurrentType, MjdGetOutputCurrentType,
    MjdGetInputStatus, MjdGetOutputStatus, MjdSetOutputBounds,
    MjdProcessEvent, MjdProcessMessage, MjdProcessInput, MjdProcessOutput,
};

static const IMFMediaEventGeneratorVtbl MjdEventVtbl = {
    MjdEventQueryInterface, MjdEventAddRef, MjdEventRelease,
    MjdGetEvent, MjdBeginGetEvent, MjdEndGetEvent, MjdQueueEvent,
};

static const IMFShutdownVtbl MjdShutdownVtbl = {
    MjdShutdownQueryInterface, MjdShutdownAddRef, MjdShutdownRelease,
    MjdShutdown, MjdGetShutdownStatus,
};

/* ------------------------------------------------------------------------------------------------
 * 创建对象、类工厂
 * ---------------------------------------------------------------------------------------------- */

static HRESULT mjd_create(REFIID riid, void **ppv)
{
    MJD_OBJECT *o;
    HRESULT hr;

    if (ppv == NULL) return E_POINTER;
    *ppv = NULL;
    o = (MJD_OBJECT *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*o));
    if (o == NULL) return E_OUTOFMEMORY;
    o->Iface.lpVtbl = (IMFTransformVtbl *)&MjdTransformVtbl;
    o->Events.lpVtbl = (IMFMediaEventGeneratorVtbl *)&MjdEventVtbl;
    o->Shutdown.lpVtbl = (IMFShutdownVtbl *)&MjdShutdownVtbl;
    o->PoolReleaseCb.lpVtbl = (IMFAsyncCallbackVtbl *)&MjdPoolCbVtbl;
    o->Refs = 1;
    InitializeCriticalSection(&o->Lock);
    MjpgdecObjectAdd();
    MjdInit(&o->Dev);
    /* 自建设备丢失之后的重试定时器：用进程的缺省线程池，回调环境为空。 */
    o->ReopenTimer = CreateThreadpoolTimer(mjd_reopen_timer, o, NULL);
    hr = o->ReopenTimer != NULL ? S_OK : E_OUTOFMEMORY;
    if (SUCCEEDED(hr)) hr = MjrBuildAttributes(&o->Attrs);
    if (SUCCEEDED(hr)) hr = MFCreateEventQueue(&o->EventQueue);
    if (SUCCEEDED(hr)) hr = MFCreateAttributes(&o->OutputStreamAttrs, 2);
    if (SUCCEEDED(hr)) hr = mjd_qi(o, riid, ppv);
    (void)mjd_release(o);
    return hr;
}

/* 类工厂是静态对象，引用计数固定；LockServer 增减进程的锁数供 DllCanUnloadNow 判定。 */
static HRESULT STDMETHODCALLTYPE MjdFactoryQueryInterface(IClassFactory *This, REFIID riid, void **ppv)
{
    if (ppv == NULL) return E_POINTER;
    *ppv = NULL;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IClassFactory)) {
        *ppv = This;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE MjdFactoryAddRef(IClassFactory *This)
{
    (void)This;
    return 2;
}

static ULONG STDMETHODCALLTYPE MjdFactoryRelease(IClassFactory *This)
{
    (void)This;
    return 1;
}

static HRESULT STDMETHODCALLTYPE MjdFactoryCreateInstance(IClassFactory *This, IUnknown *outer, REFIID riid,
                                                          void **ppv)
{
    (void)This;
    if (ppv == NULL) return E_POINTER;
    *ppv = NULL;
    if (outer != NULL) {
        MjlKey("IClassFactory::CreateInstance", "aggregation", "the MFT object cannot be aggregated");
        return CLASS_E_NOAGGREGATION;
    }
    return mjd_create(riid, ppv);
}

static HRESULT STDMETHODCALLTYPE MjdFactoryLockServer(IClassFactory *This, BOOL lock)
{
    (void)This;
    if (lock) {
        MjpgdecLockAdd();
    } else {
        MjpgdecLockRemove();
    }
    return S_OK;
}

static const IClassFactoryVtbl MjdFactoryVtbl = {
    MjdFactoryQueryInterface, MjdFactoryAddRef, MjdFactoryRelease,
    MjdFactoryCreateInstance, MjdFactoryLockServer,
};

static IClassFactory g_factory = { (IClassFactoryVtbl *)&MjdFactoryVtbl };

/* 取类工厂。本 CLSID 之外的返回 CLASS_E_CLASSNOTAVAILABLE 并写一行原因。
 * 本文件编进单测工具时，工具直接调用本函数建对象，不经注册表。 */
HRESULT MjdGetClassObject(REFCLSID rclsid, REFIID riid, void **ppv)
{
    char text[64];

    if (ppv == NULL) return E_POINTER;
    *ppv = NULL;
    if (!IsEqualCLSID(rclsid, &MjrClsid)) {
        mjd_guid_text(rclsid, text, sizeof(text));
        MjlKey("DllGetClassObject", "no-class-factory",
               "no class factory for clsid=%s: only the MJPEG decoder MFT is in this DLL", text);
        return MJD_CLASS_E_CLASSNOTAVAILABLE;
    }
    return IClassFactory_QueryInterface(&g_factory, riid, ppv);
}

/* ------------------------------------------------------------------------------------------------
 * 单测注入（mjpgtest_async.h）
 *
 * 对象里的引擎与测试池：单测在对象内嵌的引擎上装 mjpgtest_dev.h 的模拟调用面、模拟工厂与测试池，
 * ProcessInput 与 ProcessOutput 因此能在没有显卡的电脑上走完整个异步状态机。正常路径不调用。
 * ---------------------------------------------------------------------------------------------- */

/* 取对象内嵌的解码引擎；单测随后用 MjdSetTestCalls、MjdSetTestFactory 装模拟对象，用 MjdTestObjectPool 建池。 */
HRESULT MjdTestGetEngine(IMFTransform *transform, MJD **engine)
{
    MJD_OBJECT *o;

    if (engine != NULL) {
        *engine = NULL;
    }
    if (transform == NULL || engine == NULL) {
        return E_POINTER;
    }
    o = mjd_from_transform(transform);
    *engine = &o->Dev;
    return S_OK;
}

/* 在对象内嵌的引擎上建测试池（没有纹理），客户端通知是本对象的样本回收回调，与 SetOutputType 建
 * 的真实池相同：引擎交出的样本被放掉时，Media Foundation 的回调把槽归还并再发需要输入。 */
HRESULT MjdTestObjectPool(IMFTransform *transform, UINT32 slots, DXGI_FORMAT fmt)
{
    MJD_OBJECT *o;
    HRESULT hr;

    if (transform == NULL) {
        return E_POINTER;
    }
    o = mjd_from_transform(transform);
    EnterCriticalSection(&o->Lock);
    hr = MjdTestPool(&o->Dev, slots, fmt, &o->PoolReleaseCb);
    LeaveCriticalSection(&o->Lock);
    return hr;
}

#ifndef MJD_TOOL

/* 与 mftshim.c 相同的两个不透明类型：HSTRING 与 IActivationFactory 只以指针传递，
 * 本模块不读它们，因此不引入 WinRT 头。 */
typedef struct MjpgdecHString__ *MjpgdecHString;
typedef struct MjpgdecActivationFactory MjpgdecActivationFactory;

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
    } else if (reason == DLL_PROCESS_DETACH) {
        /* 进程卸载 DLL 时写汇总并关闭日志文件。日志模块没用过时不动作：DllMain 持有加载器锁，
         * 在这里打开文件可能死锁。 */
        MjlOnUnload();
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID *ppv)
{
    return MjdGetClassObject(rclsid, riid, ppv);
}

STDAPI DllCanUnloadNow(void)
{
    LONG objects = InterlockedCompareExchange(&g_object_count, 0, 0);
    LONG locks = InterlockedCompareExchange(&g_lock_count, 0, 0);

    if (objects == 0 && locks == 0) {
        return S_OK;
    }
    MjlVerbose("DllCanUnloadNow", "cannot unload: objects=%ld locks=%ld", objects, locks);
    return S_FALSE;
}

STDAPI DllGetActivationFactory(MjpgdecHString activatableClassId,
                               MjpgdecActivationFactory **factory)
{
    (void)activatableClassId;
    if (factory != NULL) {
        *factory = NULL;
    }
    MjlKey("DllGetActivationFactory", "not-activatable",
           "the MFT class is not an activatable WinRT class, factory is NULL");
    return MJD_CLASS_E_CLASSNOTAVAILABLE;
}

STDAPI DllRegisterServer(void)
{
    MjlKey("DllRegisterServer", "inf-only",
           "registration refused (SELFREG_E_CLASS 0x80040201), registration is done by the driver package INF");
    return MJD_SELFREG_E_CLASS;
}

STDAPI DllUnregisterServer(void)
{
    MjlKey("DllUnregisterServer", "inf-only",
           "registration refused (SELFREG_E_CLASS 0x80040201), registration is done by the driver package INF");
    return MJD_SELFREG_E_CLASS;
}

#endif /* MJD_TOOL */

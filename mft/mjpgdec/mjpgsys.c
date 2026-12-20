/*
 * mjpgsys.c：没有设备管理器时的解码路径（接口见 mjpgdev.h）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 客户没有交 IMFDXGIDeviceManager 时，本 MFT 自己建一个带视频支持的 D3D11 设备：
 * - 选适配器：客户在本 MFT 的属性仓里写了 MFT_ENUM_ADAPTER_LUID 时用那个适配器（MFTEnum2
 *   不在返回的激活对象上写这一项，只有客户自己写），否则按 DXGI 次序取第一个报 MJPEG 4:2:0 profile 且收 NV12 的适配器。
 *   都没有时 SetInputType 返回 MF_E_INVALIDMEDIATYPE：下游据此选系统自带的软件解码器，而不是
 *   由本 MFT 退回软件解码（硬件 MFT 的职责是把解码交给硬件）。
 * - 自建一个 IMFDXGIDeviceManager 包住设备，此后与有设备管理器的路径共用 mjpgdev.c 的引擎。
 * - 输出：池里的纹理只供解码；每帧解完拷进一份暂存纹理（一份，按尺寸与格式复用），Map 之后逐行
 *   拷进 MFCreate2DMediaBuffer 建的系统内存缓冲，样本由本 MFT 交给下游。池里的槽在拷完即归还，
 *   不经下游回收。
 *
 * 调用者持有 MFT 对象锁时调用本文件的公开函数；它们自己取引擎锁（与 mjpgdev.c 同一把）。
 * 本文件不写注册表、不建线程。日志经 mjpglog.h 写出。
 *
 * 单测（mjpgtest_sys.h）用 MjsPickAdapter 核对选适配器，用 MjsCopyRowsToSample 核对逐行拷贝：
 * 后者不含 D3D 调用，测试把"已映射的源面"按参数造出来即可。
 */
#include "mjpgdev.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* d3dkmthk.h 要 NTSTATUS，windows.h 不提供。本文件只用它查适配器类型位
 * （D3DKMT_ADAPTERTYPE，位序见 mjpgdev.h 的 MJS_BIT_*）。 */
typedef LONG NTSTATUS;
#include <d3dkmthk.h>

/* 一次最多看多少个硬件适配器：超过时只记一行并停止枚举（本机的显卡远少于这个数）。 */
#define MJS_MAX_ADAPTERS 16u

static int
mjs_luid_equal(const LUID *left, const LUID *right)
{
    return left->HighPart == right->HighPart && left->LowPart == right->LowPart;
}

/* 适配器类型位里的两位：RenderSupported 与 IndirectDisplayDevice（位序见 mjpgdev.h）。 */
static int
mjs_type_excluded(const MJD_ADAPTER *row)
{
    if (!row->TypeOk) {
        return 0;   /* 查不到类型仍是候选（与 mesa/tests/common/adapterpick.h 同一规则） */
    }
    return (row->TypeBits & MJS_BIT_INDIRECT_DISPLAY) != 0u ||
           (row->TypeBits & MJS_BIT_RENDER_SUPPORTED) == 0u;
}

/* 每一行的类型读数写一行原因：被排除的写 not-render，查不到类型的写 type-unknown。两者都用 MjlKey，
 * 因此同一个原因只写第一次，其余只计数。 */
static void
mjs_log_types(const MJD_ADAPTER *adapters, UINT32 count)
{
    UINT32 i;

    for (i = 0u; i < count; i++) {
        if (!adapters[i].TypeOk) {
            MjlKey("MjsOpenOwnDevice", "type-unknown",
                   "adapter %lu (luid=%lu-%lu): KMTQAITYPE_ADAPTERTYPE could not be read "
                   "(status=0x%08lX); it stays a candidate",
                   (unsigned long)adapters[i].Index, (unsigned long)adapters[i].Luid.HighPart,
                   (unsigned long)adapters[i].Luid.LowPart, (unsigned long)adapters[i].TypeStatus);
        } else if (mjs_type_excluded(&adapters[i])) {
            MjlKey("MjsOpenOwnDevice", "not-render",
                   "adapter %lu (luid=%lu-%lu) is skipped: KMTQAITYPE_ADAPTERTYPE type=0x%lx "
                   "RenderSupported=%d IndirectDisplayDevice=%d",
                   (unsigned long)adapters[i].Index, (unsigned long)adapters[i].Luid.HighPart,
                   (unsigned long)adapters[i].Luid.LowPart, (unsigned long)adapters[i].TypeBits,
                   (adapters[i].TypeBits & MJS_BIT_RENDER_SUPPORTED) != 0u ? 1 : 0,
                   (adapters[i].TypeBits & MJS_BIT_INDIRECT_DISPLAY) != 0u ? 1 : 0);
        }
    }
}

/* ------------------------------------------------------------------------------------------------
 * 适配器类型
 * ---------------------------------------------------------------------------------------------- */

/* 查不到类型时用的失败状态（STATUS_UNSUCCESSFUL）[SDK: shared/ntstatus.h 的 STATUS_UNSUCCESSFUL]。 */
#define MJS_STATUS_UNSUCCESSFUL ((ULONG)0xC0000001L)

/* gdi32.dll 的三个导出。MFT 的导入库（mft\\build-mft.ps1 的 $libs）里没有 gdi32.lib，因此按名取；
 * 取不到时这一项按"类型查询失败"处理（适配器仍是候选），原因写出缺的函数名。 */
typedef NTSTATUS(WINAPI *MJS_OPEN_ADAPTER)(D3DKMT_OPENADAPTERFROMLUID *);
typedef NTSTATUS(WINAPI *MJS_QUERY_ADAPTER)(D3DKMT_QUERYADAPTERINFO *);
typedef NTSTATUS(WINAPI *MJS_CLOSE_ADAPTER)(D3DKMT_CLOSEADAPTER *);

typedef struct MJS_GDI {
    MJS_OPEN_ADAPTER  Open;
    MJS_QUERY_ADAPTER Query;
    MJS_CLOSE_ADAPTER Close;
} MJS_GDI;

static INIT_ONCE g_mjs_gdi_once = INIT_ONCE_STATIC_INIT;
static MJS_GDI g_mjs_gdi;

static BOOL CALLBACK
mjs_gdi_init(PINIT_ONCE once, PVOID param, PVOID *context)
{
    HMODULE module;

    (void)once;
    (void)param;
    (void)context;
    /* gdi32 通常已经随别的 DLL 加载进来；没有时按名加载（它不在本模块的导入表里）。 */
    module = GetModuleHandleW(L"gdi32.dll");
    if (module == NULL) {
        module = LoadLibraryW(L"gdi32.dll");
    }
    if (module == NULL) {
        MjlKey("MjsOpenOwnDevice", "gdi32", "gdi32.dll could not be loaded: the adapter type cannot be read");
        return TRUE;
    }
    g_mjs_gdi.Open = (MJS_OPEN_ADAPTER)(void *)GetProcAddress(module, "D3DKMTOpenAdapterFromLuid");
    g_mjs_gdi.Query = (MJS_QUERY_ADAPTER)(void *)GetProcAddress(module, "D3DKMTQueryAdapterInfo");
    g_mjs_gdi.Close = (MJS_CLOSE_ADAPTER)(void *)GetProcAddress(module, "D3DKMTCloseAdapter");
    if (g_mjs_gdi.Open == NULL) {
        MjlKey("MjsOpenOwnDevice", "gdi32-open",
               "gdi32.dll does not export D3DKMTOpenAdapterFromLuid: the adapter type cannot be read");
    } else if (g_mjs_gdi.Query == NULL) {
        MjlKey("MjsOpenOwnDevice", "gdi32-query",
               "gdi32.dll does not export D3DKMTQueryAdapterInfo: the adapter type cannot be read");
    } else if (g_mjs_gdi.Close == NULL) {
        MjlKey("MjsOpenOwnDevice", "gdi32-close",
               "gdi32.dll does not export D3DKMTCloseAdapter: the adapter type cannot be read");
    }
    return TRUE;
}

/* 查一个适配器的类型位（D3DKMT_ADAPTERTYPE.Value）。成功返回 0，失败返回 NTSTATUS。做法与
 * mesa/tests/mjpgprobe/mjpgprobe.c 的 AdapterTypeBits 相同。 */
static ULONG
mjs_adapter_type(LUID luid, UINT32 *bits)
{
    D3DKMT_OPENADAPTERFROMLUID open;
    D3DKMT_ADAPTERTYPE type;
    D3DKMT_QUERYADAPTERINFO query;
    D3DKMT_CLOSEADAPTER close;
    NTSTATUS status;

    *bits = 0u;
    (void)InitOnceExecuteOnce(&g_mjs_gdi_once, mjs_gdi_init, NULL, NULL);
    if (g_mjs_gdi.Open == NULL || g_mjs_gdi.Query == NULL || g_mjs_gdi.Close == NULL) {
        return MJS_STATUS_UNSUCCESSFUL;
    }
    memset(&open, 0, sizeof(open));
    open.AdapterLuid = luid;
    status = g_mjs_gdi.Open(&open);
    if (status != 0) {
        return (ULONG)status;
    }
    memset(&type, 0, sizeof(type));
    memset(&query, 0, sizeof(query));
    query.hAdapter = open.hAdapter;
    query.Type = KMTQAITYPE_ADAPTERTYPE;
    query.pPrivateDriverData = &type;
    query.PrivateDriverDataSize = (UINT)sizeof(type);
    status = g_mjs_gdi.Query(&query);
    memset(&close, 0, sizeof(close));
    close.hAdapter = open.hAdapter;
    (void)g_mjs_gdi.Close(&close);
    if (status != 0) {
        return (ULONG)status;
    }
    *bits = (UINT32)type.Value;
    return 0u;
}

/* ------------------------------------------------------------------------------------------------
 * 选适配器
 * ---------------------------------------------------------------------------------------------- */

HRESULT
MjsPickAdapter(const MJD_ADAPTER *adapters, UINT32 count, const LUID *luid, UINT32 *index)
{
    UINT32 i;

    if (index == NULL || (adapters == NULL && count != 0u)) {
        return E_POINTER;
    }
    mjs_log_types(adapters, count);
    if (luid != NULL) {
        for (i = 0u; i < count; i++) {
            if (!mjs_luid_equal(&adapters[i].Luid, luid)) {
                continue;
            }
            /* 客户写了 MFT_ENUM_ADAPTER_LUID 就是客户的选择：类型不符时只写一行原因（上面已写），
             * 不改选。 */
            if (adapters[i].Report && adapters[i].Nv12) {
                *index = i;
                return S_OK;
            }
            MjlKey("MjsPickAdapter", "luid-no-profile",
                   "adapter %lu (luid=%lu-%lu) does not report a MJPEG decode profile with NV12: "
                   "mjpeg420=%d nv12=%d", (unsigned long)adapters[i].Index,
                   (unsigned long)adapters[i].Luid.HighPart, (unsigned long)adapters[i].Luid.LowPart,
                   adapters[i].Report, adapters[i].Nv12);
            return MF_E_INVALIDMEDIATYPE;
        }
        MjlKey("MjsPickAdapter", "luid-missing",
               "no probed adapter has luid=%lu-%lu (%lu adapter(s) probed)",
               (unsigned long)luid->HighPart, (unsigned long)luid->LowPart, (unsigned long)count);
        return MF_E_INVALIDMEDIATYPE;
    }
    for (i = 0u; i < count; i++) {
        if (mjs_type_excluded(&adapters[i])) {
            continue;
        }
        if (adapters[i].Report && adapters[i].Nv12) {
            *index = i;
            return S_OK;
        }
    }
    MjlKey("MjsPickAdapter", "no-adapter",
           "no adapter reports an MJPEG decode profile (%lu adapter(s) probed)", (unsigned long)count);
    return MF_E_INVALIDMEDIATYPE;
}

void
MjsAdapterText(UINT32 luidHigh, UINT32 luidLow, int typeOk, char *out, size_t cap)
{
    if (out == NULL || cap == 0u) {
        return;
    }
    if (typeOk) {
        (void)snprintf(out, cap, "luid=%lu-%lu, render", (unsigned long)luidHigh, (unsigned long)luidLow);
    } else {
        (void)snprintf(out, cap, "luid=%lu-%lu, type unknown", (unsigned long)luidHigh, (unsigned long)luidLow);
    }
}

const char *
MjsStepName(int step)
{
    switch (step) {
    case MJD_STEP_SELECT: return "select";
    case MJD_STEP_OPEN:   return "open";
    case MJD_STEP_CAPS:   return "caps";
    case MJD_STEP_POOL:   return "pool";
    default:              return "unknown";
    }
}

int
MjsReopenKind(const MJD_ADAPTER *adapters, UINT32 count, int step, HRESULT hr)
{
    UINT32 i;

    switch (step) {
    case MJD_STEP_SELECT:
        /* 有适配器建出了设备、读到了能力，却没有一个报 MJPEG 4:2:0 且收 NV12：设备回来了，配置变了。
         * 一个都没有建出来（或没有候选）时是设备还没有回来。 */
        for (i = 0u; i < count && adapters != NULL; i++) {
            if (mjs_type_excluded(&adapters[i])) {
                continue;
            }
            if (adapters[i].ProbeHr == S_OK && !(adapters[i].Report && adapters[i].Nv12)) {
                return MJD_REOPEN_OUTPUT;
            }
        }
        return MJD_REOPEN_WAIT;
    case MJD_STEP_CAPS:
        /* 读能力时失败码是设备失效码（设备又没了）时继续重试；设备答得上话而不给出 MJPEG 时，
         * 重试不会改变结果。 */
        return MjdLostKind(hr, S_OK) == MJD_LOST_DEVICE ? MJD_REOPEN_WAIT : MJD_REOPEN_OUTPUT;
    case MJD_STEP_POOL:
        /* 池建不回来归入设备还没有回来：设备由本 MFT 持有，重启刚结束时的分配失败可能是暂时的。 */
    case MJD_STEP_OPEN:
    default:
        return MJD_REOPEN_WAIT;
    }
}

/* ------------------------------------------------------------------------------------------------
 * 自建设备
 * ---------------------------------------------------------------------------------------------- */

/* 在一个适配器上建带视频支持的设备；功能等级先试 11_1，失败再试 11_0。 */
static HRESULT
mjs_create_device(IDXGIAdapter1 *adapter, ID3D11Device **deviceOut, ID3D11DeviceContext **contextOut)
{
    D3D_FEATURE_LEVEL level;
    D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_9_1;
    HRESULT hr;

    *deviceOut = NULL;
    *contextOut = NULL;
    level = D3D_FEATURE_LEVEL_11_1;
    hr = D3D11CreateDevice((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL,
                           D3D11_CREATE_DEVICE_VIDEO_SUPPORT, &level, 1u, D3D11_SDK_VERSION, deviceOut, &got,
                           contextOut);
    if (FAILED(hr)) {
        level = D3D_FEATURE_LEVEL_11_0;
        hr = D3D11CreateDevice((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL,
                               D3D11_CREATE_DEVICE_VIDEO_SUPPORT, &level, 1u, D3D11_SDK_VERSION, deviceOut, &got,
                               contextOut);
    }
    if (FAILED(hr) || *deviceOut == NULL || *contextOut == NULL) {
        if (*deviceOut != NULL) {
            ID3D11Device_Release(*deviceOut);
            *deviceOut = NULL;
        }
        if (*contextOut != NULL) {
            ID3D11DeviceContext_Release(*contextOut);
            *contextOut = NULL;
        }
        return FAILED(hr) ? hr : E_FAIL;
    }
    return S_OK;
}

/* 在一个适配器上读出 MJPEG 能力，返回时引擎已关闭、本函数取的引用全部放掉。readings 照样填：
 * 打不开设备时两项都是 0，调用方据此把该适配器当作"不报 profile"。capsOut 拿到这一次的完整读数
 * （设备没读到时全 0）。返回值是"建设备、打开视频接口并读出能力"这一步的结果：读到了能力（无论
 * 报不报 MJPEG）时返回 S_OK，否则是失败那一步的 HRESULT——一帧都没有解出能力与"设备建不出来"
 * 因此分得开（重开失败的分类要用它）。 */
static HRESULT
mjs_probe_adapter(MJD *d, IDXGIAdapter1 *adapter, UINT32 width, UINT32 height, int *report, int *nv12,
                  MJD_CAPS *capsOut)
{
    ID3D11Device *device = NULL;
    ID3D11DeviceContext *context = NULL;
    IMFDXGIDeviceManager *manager = NULL;
    MJD_CAPS caps;
    UINT32 token = 0u;
    int readCaps = 0;
    HRESULT hr;

    *report = 0;
    *nv12 = 0;
    memset(&caps, 0, sizeof(caps));
    hr = mjs_create_device(adapter, &device, &context);
    if (FAILED(hr)) {
        MjlVerbose("MjsOpenOwnDevice", "no video-enabled D3D11 device on this adapter: hr=0x%08lX",
                   (unsigned long)hr);
        goto out;
    }
    hr = MFCreateDXGIDeviceManager(&token, &manager);
    if (SUCCEEDED(hr)) {
        hr = IMFDXGIDeviceManager_ResetDevice(manager, (IUnknown *)device, token);
    }
    if (SUCCEEDED(hr)) {
        hr = MjdOpen(d, manager);
    }
    if (SUCCEEDED(hr)) {
        readCaps = 1;
        hr = MjdCaps(d, width, height, &caps);
    }
    *report = (caps.PresentMask & 1u) != 0u;
    *nv12 = (caps.Nv12Mask & 1u) != 0u;
    if (readCaps) {
        if (capsOut != NULL) {
            *capsOut = caps;
        }
        /* 能力读到了：报不报 MJPEG 由 report 与 nv12 给出，这一步本身成功。 */
        hr = S_OK;
    }
out:
    MjdClose(d);
    if (manager != NULL) {
        IMFDXGIDeviceManager_Release(manager);
    }
    if (context != NULL) {
        ID3D11DeviceContext_Release(context);
    }
    if (device != NULL) {
        ID3D11Device_Release(device);
    }
    return hr;
}

/* 在选中的适配器上建设备、包一个设备管理器，打开引擎并读能力；成功时引擎保持打开，
 * OwnDevice 与 OwnAdapter 记下这一份是自建的，OwnAdapterTypeKnown 记下这个适配器查没查到类型。
 * reopen 非 0 时这是重开，打开行留给 MjdReopenOwnDevice 的重开行（它还要写池的代号与份数）。
 * 单测装了行级注入的读数表时没有 DXGI 适配器可建（factory 为空）：MjdOpen 与 MjdCaps 走模拟设备，
 * 引擎的 LUID 取选中那一行的，其余与真实的一路相同。 */
static HRESULT
mjs_open_chosen(MJD *d, IDXGIFactory1 *factory, const MJD_ADAPTER *row, UINT32 width, UINT32 height, int reopen)
{
    IDXGIAdapter1 *adapter = NULL;
    ID3D11Device *device = NULL;
    ID3D11DeviceContext *context = NULL;
    IMFDXGIDeviceManager *manager = NULL;
    MJD_CAPS caps;
    UINT32 token = 0u;
    HRESULT hr;

    memset(&caps, 0, sizeof(caps));
    if (d->TestAdapters != NULL) {
        hr = MjdOpen(d, NULL);
        if (SUCCEEDED(hr)) {
            d->Luid = row->Luid;
        }
    } else {
        if (IDXGIFactory1_EnumAdapters1(factory, row->Index, &adapter) != S_OK || adapter == NULL) {
            MjlKey("MjsOpenOwnDevice", "adapter-gone", "adapter %lu is no longer enumerated",
                   (unsigned long)row->Index);
            return MF_E_INVALIDMEDIATYPE;
        }
        hr = mjs_create_device(adapter, &device, &context);
        if (SUCCEEDED(hr)) {
            hr = MFCreateDXGIDeviceManager(&token, &manager);
        }
        if (SUCCEEDED(hr)) {
            hr = IMFDXGIDeviceManager_ResetDevice(manager, (IUnknown *)device, token);
        }
        if (SUCCEEDED(hr)) {
            hr = MjdOpen(d, manager);
        }
    }
    if (SUCCEEDED(hr)) {
        hr = MjdCaps(d, width, height, &caps);
    }
    if (SUCCEEDED(hr)) {
        d->OwnDevice = 1;
        d->OwnAdapter = row->Index;
        d->OwnAdapterTypeKnown = row->TypeOk;
        if (!reopen) {
            char text[80];

            MjsAdapterText((UINT32)d->Luid.HighPart, (UINT32)d->Luid.LowPart, row->TypeOk, text, sizeof(text));
            MjlLine("MjsOpenOwnDevice", "own device opened on adapter %lu (%s) for MJPEG %lux%lu",
                    (unsigned long)row->Index, text, (unsigned long)width, (unsigned long)height);
        }
    } else {
        MjlKey("MjsOpenOwnDevice", "open-chosen",
               "the device on adapter %lu could not be opened for MJPEG %lux%lu: hr=0x%08lX",
               (unsigned long)row->Index, (unsigned long)width, (unsigned long)height, (unsigned long)hr);
        MjdClose(d);
        d->CapsValid = 0;
        hr = MF_E_INVALIDMEDIATYPE;
    }
    if (manager != NULL) {
        IMFDXGIDeviceManager_Release(manager);
    }
    if (context != NULL) {
        ID3D11DeviceContext_Release(context);
    }
    if (device != NULL) {
        ID3D11Device_Release(device);
    }
    if (adapter != NULL) {
        IDXGIAdapter1_Release(adapter);
    }
    return hr;
}

/* 收集这一轮要看的适配器读数，返回行数。
 * 逐个硬件适配器读类型与能力：软件适配器（Microsoft Basic Render Driver）不参与，也没有 MJPEG
 * 解码 profile。给了 LUID 时只看那一个，其余不建设备。间接显示设备与不能渲染的适配器同样不建设备
 * （客户指定了它时是客户的选择，照建，只在选的时候写一行原因）。
 * 单测装了行级注入的读数表（MjdSetTestAdapters）时用那张表：选适配器的判定、分类与失败的一步走的
 * 仍是下面同一段代码，只有读数来自测试。调用者持有引擎锁。 */
static UINT32
mjs_collect_adapters(MJD *d, IDXGIFactory1 *factory, const LUID *luid, int haveLuid, int fallback,
                     UINT32 width, UINT32 height, MJD_ADAPTER *rows)
{
    UINT32 count = 0u, i;

    if (d->TestAdapters != NULL) {
        count = d->TestAdapters->Count > MJS_MAX_ADAPTERS ? MJS_MAX_ADAPTERS : d->TestAdapters->Count;
        if (count != 0u) {
            memcpy(rows, d->TestAdapters->Rows, sizeof(rows[0]) * count);
        }
        d->TestAdapters->Calls++;
        MjlVerbose("MjsOpenOwnDevice", "the adapter readings are injected by the test: %lu row(s)",
                   (unsigned long)count);
        return count;
    }

    for (i = 0u;; i++) {
        IDXGIAdapter1 *adapter = NULL;
        DXGI_ADAPTER_DESC1 desc;
        MJD_ADAPTER *row;
        MJD_CAPS caps;
        int report = 0, nv12 = 0, excluded;
        ULONG status;
        HRESULT probeHr;

        if (IDXGIFactory1_EnumAdapters1(factory, i, &adapter) != S_OK || adapter == NULL) {
            break;
        }
        memset(&desc, 0, sizeof(desc));
        if (FAILED(IDXGIAdapter1_GetDesc1(adapter, &desc)) ||
            (desc.Flags & (UINT)DXGI_ADAPTER_FLAG_SOFTWARE) != 0u) {
            IDXGIAdapter1_Release(adapter);
            continue;
        }
        if (haveLuid && !fallback && !mjs_luid_equal(&desc.AdapterLuid, luid)) {
            IDXGIAdapter1_Release(adapter);
            continue;
        }
        if (count >= MJS_MAX_ADAPTERS) {
            MjlKey("MjsOpenOwnDevice", "too-many-adapters",
                   "only the first %lu hardware adapter(s) are probed (DXGI index %lu and above are ignored)",
                   (unsigned long)MJS_MAX_ADAPTERS, (unsigned long)i);
            IDXGIAdapter1_Release(adapter);
            break;
        }
        row = &rows[count];
        memset(row, 0, sizeof(*row));
        row->Index = i;
        row->Luid = desc.AdapterLuid;
        row->ProbeHr = E_ABORT;   /* 没有建设备：按类型排除，或客户指定了别的适配器 */
        status = mjs_adapter_type(row->Luid, &row->TypeBits);
        row->TypeOk = status == 0u;
        row->TypeStatus = (UINT32)status;
        excluded = mjs_type_excluded(row);
        count++;
        if (excluded && !(haveLuid && mjs_luid_equal(&desc.AdapterLuid, luid))) {
            IDXGIAdapter1_Release(adapter);
            continue;
        }
        memset(&caps, 0, sizeof(caps));
        probeHr = mjs_probe_adapter(d, adapter, width, height, &report, &nv12, &caps);
        if (FAILED(probeHr)) {
            MjlVerbose("MjsOpenOwnDevice", "adapter %lu gave no MJPEG reading: hr=0x%08lX",
                       (unsigned long)i, (unsigned long)probeHr);
        } else {
            d->ReopenCaps = caps;   /* 最近一次读到的能力：MEError 的原因行用它写读数 */
        }
        row->Report = report;
        row->Nv12 = nv12;
        row->ProbeHr = probeHr;
        IDXGIAdapter1_Release(adapter);
    }
    return count;
}

/* 自建设备的打开（MjsOpenOwnDevice 与设备丢失之后的重开共用）：自己取引擎锁。fallback 为 1 时就是
 * 重开：客户写的 MFT_ENUM_ADAPTER_LUID 找不到时也接着按 DXGI 次序选第一个报 MJPEG 4:2:0 且收
 * NV12 的适配器——设备重启之后 LUID 会变。kind 非空时（重开）写失败属于哪一类（MjsReopenKind），
 * 失败的一步写回引擎的 ReopenStep：原因行按它写出 `step=<select|open|caps|pool>`。 */
static HRESULT
mjs_open_own_device(MJD *d, IMFAttributes *attrs, UINT32 width, UINT32 height, int fallback, int *kind)
{
    IDXGIFactory1 *factory = NULL;
    MJD_ADAPTER rows[MJS_MAX_ADAPTERS];
    LUID luid;
    UINT32 count = 0u, chosen = 0u, cb = 0u;
    int haveLuid = 0, failedStep = MJD_STEP_SELECT;
    HRESULT hr;

    if (kind != NULL) {
        *kind = 0;
    }

    if (d == NULL) {
        return E_POINTER;
    }
    memset(&luid, 0, sizeof(luid));
    EnterCriticalSection(&d->Lock);

    /* 客户可能在本 MFT 的属性仓里写了 MFT_ENUM_ADAPTER_LUID（MFTEnum2 不写，只有客户自己
     * 写）。长度不是 LUID 的按没写处理。 */
    if (attrs != NULL) {
        cb = (UINT32)sizeof(luid);
        if (IMFAttributes_GetBlob(attrs, &MFT_ENUM_ADAPTER_LUID, (UINT8 *)&luid, (UINT32)sizeof(luid), &cb) ==
                S_OK &&
            cb == (UINT32)sizeof(luid)) {
            haveLuid = 1;
        }
    }

    /* 已经用同一个适配器打开过：只按本帧尺寸重读一次能力。 */
    if (d->Open && d->OwnDevice &&
        (!haveLuid || (d->Luid.HighPart == luid.HighPart && d->Luid.LowPart == luid.LowPart))) {
        MJD_CAPS caps;

        memset(&caps, 0, sizeof(caps));
        hr = MjdCaps(d, width, height, &caps);
        if (FAILED(hr)) {
            MjlKey("MjsOpenOwnDevice", "own-device-caps",
                   "the own device no longer decodes MJPEG %lux%lu on its profiles: hr=0x%08lX",
                   (unsigned long)width, (unsigned long)height, (unsigned long)hr);
            d->CapsValid = 0;
            hr = MF_E_INVALIDMEDIATYPE;
        }
        LeaveCriticalSection(&d->Lock);
        return hr;
    }
    if (d->Open) {
        MjdClose(d);
    }
    d->CapsValid = 0;

    /* 行级注入的读数表用不到 DXGI：选中的一行在模拟设备上打开（见 mjs_open_chosen），因此不建工厂。
     * 真实的一路每次调用都新建工厂：设备移除之后要重新枚举适配器，旧工厂的枚举结果不再可信
     * [参考: ext-src\ms-dxgi-swapchain\d3d10-graphics-programming-guide-dxgi.md:67]
     * [参考: ext-src\ms-dxgi-swapchain\nf-dxgi1_6-idxgioutput6-getdesc1.md:74]。 */
    if (d->TestAdapters == NULL) {
        hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
        if (FAILED(hr) || factory == NULL) {
            MjlKey("MjsOpenOwnDevice", "dxgi-factory", "CreateDXGIFactory1 hr=0x%08lX", (unsigned long)hr);
            if (kind != NULL) {
                d->ReopenStep = MJD_STEP_SELECT;
                *kind = MjsReopenKind(NULL, 0u, MJD_STEP_SELECT, MF_E_INVALIDMEDIATYPE);
            }
            LeaveCriticalSection(&d->Lock);
            return MF_E_INVALIDMEDIATYPE;
        }
    }

    count = mjs_collect_adapters(d, factory, &luid, haveLuid, fallback, width, height, rows);

    if (count == 0u) {
        if (haveLuid && !fallback) {
            MjlKey("MjsOpenOwnDevice", "no-adapter-with-luid",
                   "no hardware adapter has luid=%lu-%lu: no MJPEG decode device can be built",
                   (unsigned long)luid.HighPart, (unsigned long)luid.LowPart);
        } else {
            MjlKey("MjsOpenOwnDevice", "no-hardware-adapter",
                   "no hardware DXGI adapter is enumerated: no MJPEG decode device can be built");
        }
        d->CapsValid = 0;
        if (factory != NULL) {
            IDXGIFactory1_Release(factory);
        }
        d->ReopenStep = failedStep;   /* 原因行写出失败的一步：没有候选时是 select */
        if (kind != NULL) {
            *kind = MjsReopenKind(rows, 0u, failedStep, MF_E_INVALIDMEDIATYPE);
        }
        LeaveCriticalSection(&d->Lock);
        return MF_E_INVALIDMEDIATYPE;
    }

    hr = MjsPickAdapter(rows, count, haveLuid ? &luid : NULL, &chosen);
    if (FAILED(hr) && fallback && haveLuid) {
        /* 重开时旧 LUID 已经不在了（设备重启之后 LUID 会变）：退回按 DXGI 次序取第一个满足的。 */
        MjlKey("MjsReopenOwnDevice", "luid-gone",
               "adapter luid=%lu-%lu is no longer enumerated: the first adapter that reports an MJPEG decode "
               "profile with NV12 is used instead (%lu adapter(s) probed)", (unsigned long)luid.HighPart,
               (unsigned long)luid.LowPart, (unsigned long)count);
        hr = MjsPickAdapter(rows, count, NULL, &chosen);
    }
    if (SUCCEEDED(hr)) {
        failedStep = MJD_STEP_OPEN;
        hr = mjs_open_chosen(d, factory, &rows[chosen], width, height, fallback);
    }
    if (factory != NULL) {
        IDXGIFactory1_Release(factory);
    }
    if (FAILED(hr)) {
        /* 读数来自本轮探测，未选中时不留旧的读数：可用输出类型与 SetOutputType 按 CapsValid 判定。 */
        d->CapsValid = 0;
        /* 失败的一步写回引擎：选适配器一步（选择或候选建设备失败）是 select，选中的适配器建不出来是
         * open。MjdReopenOwnDevice 的两条失败原因行按 ReopenStep 写 `step=<select|open|caps|pool>`，
         * 不写这一步时报的是外层建设备，读日志看不出卡在哪一步。 */
        d->ReopenStep = failedStep;
        if (kind != NULL) {
            *kind = MjsReopenKind(rows, count, failedStep, MF_E_INVALIDMEDIATYPE);
        }
        hr = MF_E_INVALIDMEDIATYPE;
    }
    LeaveCriticalSection(&d->Lock);
    return hr;
}

HRESULT
MjsOpenOwnDevice(MJD *d, IMFAttributes *attrs, UINT32 width, UINT32 height)
{
    if (d == NULL) {
        return E_POINTER;
    }
    return mjs_open_own_device(d, attrs, width, height, 0, NULL);
}

HRESULT
MjsReopenOwnDevice(MJD *d, IMFAttributes *attrs, UINT32 width, UINT32 height, int *kind)
{
    HRESULT hr;

    if (d == NULL) {
        return E_POINTER;
    }
    EnterCriticalSection(&d->Lock);
    /* 旧设备已经不可用：先关掉（句柄、接口与私有管理器一起放掉），再照 MjsOpenOwnDevice 的次序重新
     * 选适配器、重读能力并打开。 */
    if (d->Open) {
        MjdClose(d);
    }
    d->CapsValid = 0;
    hr = mjs_open_own_device(d, attrs, width, height, 1, kind);
    LeaveCriticalSection(&d->Lock);
    return hr;
}

/* ------------------------------------------------------------------------------------------------
 * 系统内存输出
 * ---------------------------------------------------------------------------------------------- */

/* 建（或复用）暂存纹理：一份，尺寸与格式都相同时不重建。 */
static HRESULT
mjs_staging(MJD *d, UINT32 w2, UINT32 h2, DXGI_FORMAT format)
{
    D3D11_TEXTURE2D_DESC td;
    HRESULT hr;

    if (d->Staging != NULL && d->StagingWidth == w2 && d->StagingHeight == h2 && d->StagingFormat == format) {
        return S_OK;
    }
    if (d->Staging != NULL) {
        ID3D11Texture2D_Release(d->Staging);
        d->Staging = NULL;
        d->StagingWidth = 0u;
        d->StagingHeight = 0u;
        d->StagingFormat = DXGI_FORMAT_UNKNOWN;
    }
    if (d->D3DDevice == NULL) {
        MjlKey("MjsCopyToSystem", "no-device", "no D3D11 device is open: no staging texture can be built");
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    memset(&td, 0, sizeof(td));
    td.Width = w2;
    td.Height = h2;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = format;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0u;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0u;
    hr = ID3D11Device_CreateTexture2D(d->D3DDevice, &td, NULL, &d->Staging);
    if (FAILED(hr) || d->Staging == NULL) {
        MjlKey("MjsCopyToSystem", "staging",
               "CreateTexture2D staging %lux%lu format=%lu hr=0x%08lX (texture=%s)", (unsigned long)w2,
               (unsigned long)h2, (unsigned long)format, (unsigned long)hr,
               d->Staging != NULL ? "given" : "missing");
        d->Staging = NULL;
        return FAILED(hr) ? hr : E_FAIL;
    }
    d->StagingWidth = w2;
    d->StagingHeight = h2;
    d->StagingFormat = format;
    MjlVerbose("MjsCopyToSystem", "staging texture %lux%lu format=%lu built", (unsigned long)w2,
               (unsigned long)h2, (unsigned long)format);
    return S_OK;
}

HRESULT
MjsCopyRowsToSample(const uint8_t *source, UINT32 sourcePitch, const MJT_GEOM *geom, DXGI_FORMAT format,
                    IMFSample **out)
{
    IMFMediaBuffer *buffer = NULL;
    IMF2DBuffer *buffer2d = NULL;
    IMFSample *sample = NULL;
    BYTE *destination = NULL;
    LONG destinationPitch = 0;
    UINT32 lumaRows, chromaRows, y, fourCC;
    HRESULT hr;

    if (out != NULL) {
        *out = NULL;
    }
    if (source == NULL || geom == NULL || out == NULL) {
        return E_POINTER;
    }
    if (sourcePitch < geom->Stride) {
        MjlKey("MjsCopyToSystem", "source-pitch",
               "the mapped source pitch %lu is smaller than the %lu-byte row of the output", (unsigned long)sourcePitch,
               (unsigned long)geom->Stride);
        return E_INVALIDARG;
    }
    if (format == DXGI_FORMAT_NV12) {
        fourCC = (UINT32)MFVideoFormat_NV12.Data1;
        lumaRows = geom->H2;
        chromaRows = geom->H2 / 2u;
    } else if (format == DXGI_FORMAT_YUY2) {
        fourCC = (UINT32)MFVideoFormat_YUY2.Data1;
        lumaRows = geom->H2;
        chromaRows = 0u;
    } else {
        MjlKey("MjsCopyToSystem", "format", "output format %lu is neither NV12 nor YUY2",
               (unsigned long)format);
        return E_INVALIDARG;
    }

    hr = MFCreate2DMediaBuffer(geom->W2, geom->H2, fourCC, FALSE, &buffer);
    if (FAILED(hr) || buffer == NULL) {
        MjlKey("MjsCopyToSystem", "create-buffer", "MFCreate2DMediaBuffer %lux%lu fourcc=0x%lx hr=0x%08lX",
               (unsigned long)geom->W2, (unsigned long)geom->H2, (unsigned long)fourCC, (unsigned long)hr);
        if (buffer != NULL) {
            IMFMediaBuffer_Release(buffer);
        }
        return FAILED(hr) ? hr : E_FAIL;
    }
    hr = IMFMediaBuffer_QueryInterface(buffer, &IID_IMF2DBuffer, (void **)&buffer2d);
    if (FAILED(hr) || buffer2d == NULL) {
        MjlKey("MjsCopyToSystem", "2d-buffer", "the buffer has no IMF2DBuffer: hr=0x%08lX", (unsigned long)hr);
        IMFMediaBuffer_Release(buffer);
        return FAILED(hr) ? hr : E_NOINTERFACE;
    }
    hr = IMF2DBuffer_Lock2D(buffer2d, &destination, &destinationPitch);
    if (FAILED(hr) || destination == NULL || destinationPitch <= 0 || (UINT32)destinationPitch < geom->Stride) {
        MjlKey("MjsCopyToSystem", "lock2d", "IMF2DBuffer::Lock2D hr=0x%08lX pitch=%ld row=%lu data=%s",
               (unsigned long)hr, destinationPitch, (unsigned long)geom->Stride, destination ? "set" : "null");
        if (SUCCEEDED(hr)) (void)IMF2DBuffer_Unlock2D(buffer2d);
        IMF2DBuffer_Release(buffer2d);
        IMFMediaBuffer_Release(buffer);
        return FAILED(hr) ? hr : E_FAIL;
    }

    /* 逐行拷贝：每行只拷 geom->Stride 字节（NV12 的色度层每行也是 w2 字节），源面行距里多出的
     * 部分不读、目标面自己的行距（D3D11 映射之外的那份缓冲）也不写。 */
    for (y = 0u; y < lumaRows; y++) {
        memcpy(destination + (size_t)y * (size_t)destinationPitch, source + (size_t)y * (size_t)sourcePitch,
               (size_t)geom->Stride);
    }
    for (y = 0u; y < chromaRows; y++) {
        memcpy(destination + (size_t)(lumaRows + y) * (size_t)destinationPitch,
               source + (size_t)(lumaRows + y) * (size_t)sourcePitch, (size_t)geom->Stride);
    }

    hr = IMF2DBuffer_Unlock2D(buffer2d);
    IMF2DBuffer_Release(buffer2d);
    if (FAILED(hr)) {
        MjlKey("MjsCopyToSystem", "unlock2d", "IMF2DBuffer::Unlock2D hr=0x%08lX after %lu row(s)",
               (unsigned long)hr, (unsigned long)(lumaRows + chromaRows));
        IMFMediaBuffer_Release(buffer);
        return hr;
    }

    /* 样本装这一份缓冲；系统内存样本由本 MFT 建，MFT_OUTPUT_STREAM_PROVIDES_SAMPLES 不变。 */
    hr = MFCreateSample(&sample);
    if (FAILED(hr) || sample == NULL) {
        MjlKey("MjsCopyToSystem", "create-sample", "MFCreateSample hr=0x%08lX", (unsigned long)hr);
        IMFMediaBuffer_Release(buffer);
        return FAILED(hr) ? hr : E_FAIL;
    }
    hr = IMFSample_AddBuffer(sample, buffer);
    IMFMediaBuffer_Release(buffer);
    if (FAILED(hr)) {
        MjlKey("MjsCopyToSystem", "add-buffer", "IMFSample::AddBuffer hr=0x%08lX", (unsigned long)hr);
        IMFSample_Release(sample);
        return hr;
    }
    *out = sample;
    return S_OK;
}

/* 池里的槽拷进暂存纹理、Map、逐行拷出。调用者持有引擎锁。 */
static HRESULT
mjs_copy_locked(MJD *d, UINT32 slot, const MJT_GEOM *geom, DXGI_FORMAT format, IMFSample **out)
{
    D3D11_MAPPED_SUBRESOURCE mapped;
    HRESULT hr;

    if (!d->Open || d->DeviceContext == NULL || d->PoolTexture == NULL) {
        MjlKey("MjsCopyToSystem", "no-device",
               "no D3D11 device or no output texture is open: the %lux%lu frame cannot be copied",
               (unsigned long)geom->W2, (unsigned long)geom->H2);
        return MF_E_UNSUPPORTED_D3D_TYPE;
    }
    if (slot >= d->Slots) {
        MjlKey("MjsCopyToSystem", "bad-slot", "slot %lu is outside the %lu slot(s) of the pool",
               (unsigned long)slot, (unsigned long)d->Slots);
        return E_INVALIDARG;
    }
    hr = mjs_staging(d, geom->W2, geom->H2, format);
    if (FAILED(hr)) {
        return hr;
    }

    ID3D11DeviceContext_CopySubresourceRegion(d->DeviceContext, (ID3D11Resource *)d->Staging, 0u, 0u, 0u, 0u,
                                              (ID3D11Resource *)d->PoolTexture, slot, NULL);
    memset(&mapped, 0, sizeof(mapped));
    hr = ID3D11DeviceContext_Map(d->DeviceContext, (ID3D11Resource *)d->Staging, 0u, D3D11_MAP_READ, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == NULL) {
        MjlKey("MjsCopyToSystem", "map", "Map of the %lux%lu staging texture hr=0x%08lX (data=%s)",
               (unsigned long)geom->W2, (unsigned long)geom->H2, (unsigned long)hr,
               mapped.pData != NULL ? "given" : "missing");
        return FAILED(hr) ? hr : E_FAIL;
    }
    hr = MjsCopyRowsToSample((const uint8_t *)mapped.pData, (UINT32)mapped.RowPitch, geom, format, out);
    /* Unmap 在 COBJMACROS 里没有返回值：拷好之后无条件解开映射。 */
    ID3D11DeviceContext_Unmap(d->DeviceContext, (ID3D11Resource *)d->Staging, 0u);
    return hr;
}

HRESULT
MjsCopyToSystem(MJD *d, UINT32 slot, const MJT_GEOM *geom, DXGI_FORMAT format, IMFSample **out)
{
    HRESULT hr;

    if (out != NULL) {
        *out = NULL;
    }
    if (d == NULL || geom == NULL || out == NULL) {
        return E_POINTER;
    }
    EnterCriticalSection(&d->Lock);
    if (d->TestSystemCopy != NULL) {
        /* 单测：没有纹理时也能走完自建设备的交付，并让拷贝按给定的 HRESULT 失败。 */
        hr = d->TestSystemCopy(d->TestSystemCopyContext, d, slot, geom, format, out);
        LeaveCriticalSection(&d->Lock);
        return hr;
    }
    hr = mjs_copy_locked(d, slot, geom, format, out);
    LeaveCriticalSection(&d->Lock);
    return hr;
}

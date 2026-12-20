/*++

Copyright (c) Microsoft Corporation
SPDX-License-Identifier: MS-PL
MS-PL（ref/Windows-driver-samples/LICENSE）：删减自 IddSampleDriver（video/IndirectDisplay），保留许可头。
文档：VDP-DRV、VDP-CFG

Module Name:

    rk3588idd.cpp

Abstract:

    RK3588 虚拟显示器驱动（IddCx）：1 个适配器，按设备硬件键里的 Presence / Count / Mode 报 1～4 台
    虚拟显示器（Presence 决定何时报、Count 决定几台），每台带按 Mode 生成的 128 字节 EDID；模式表 28 项，
    Mode 不在表中时并入表头。
    渲染适配器优先用本 GPU（RK3588 GPU），失败或 GPU 实例名额用完时改用 WARP。取帧后立即交还，
    不读回像素、不向 HDMI 送帧；无 HDR、无硬件光标。配置每 2 秒重读一次，改值不停用设备。
    逐事件写文本日志 C:\rock5t\idd\logs\rk3588idd-<pid>.log（写不进就只 OutputDebugString，不影响驱动）。

Environment:

    User Mode, UMDF 2.25 + IddCx 1.10，IDDCX_MINIMUM_VERSION_REQUIRED=4（最低 IddCx 1.4）。
    1.5 起的 IddCxSwapChainInSystemMemory 在调用前用 IDD_IS_FUNCTION_AVAILABLE 判断，不可用时走表面路径
    （IddCx.h 中该函数的内联包装、IddCxFuncEnum.h 的 IDD_IS_FUNCTION_AVAILABLE）。

--*/

#define NOMINMAX
#include <windows.h>
#include <bugcodes.h>
#include <wudfwdm.h>
#include <wdf.h>
#include <iddcx.h>

#include <dxgi1_5.h>
#include <d3d11_2.h>
#include <d3dkmthk.h>   // D3DKMT 适配器类型区分同名的 display-only / IDD 适配器（gdi32）
#include <avrt.h>
#include <wrl.h>

#include <cstdio>
#include <cerrno>
#include <cstdint>
#include <mutex>
#include <condition_variable>
#include <memory>
#include <new>
#include <atomic>
#include <vector>

#include "idd_thread_stop.h"           // 停止请求；带 idd_swapchain_policy.h：交换链由谁删、停止方等不等
#include "idd_render_policy.h"         // GPU 实例更换时的渲染适配器决策、卡死看门狗判定（纯函数，PC 单测 idd/test）
#include "idd_vmon_policy.h"           // Presence 状态机与 0xE03 查询的打包 / 解析（纯函数，PC 单测 idd/test）
#include "idd_edid.h"                  // Mode 解析与 EDID 生成（纯函数，PC 单测 idd/test）

// 失败恢复的放弃计数按台记，台号即槽号。
static_assert(rkidd::kRecoverySlots == rkidd::kSlotCount, "recovery abandon counters must cover every monitor slot");

using namespace Microsoft::WRL;

#ifndef STATUS_GRAPHICS_INDIRECT_DISPLAY_ABANDON_SWAPCHAIN
#define STATUS_GRAPHICS_INDIRECT_DISPLAY_ABANDON_SWAPCHAIN ((NTSTATUS)0xC01E0012L)   // ntstatus.h
#endif

namespace WrlThread
{
    // 照 IddSampleDriver 的 Driver.h：给 WRL 句柄包装补一个线程句柄特化
    typedef Microsoft::WRL::Wrappers::HandleT<Microsoft::WRL::Wrappers::HandleTraits::HANDLENullTraits> Thread;
}

#pragma region log

// WUDFHost 的运行身份没有核实过（板 26100），install-idd.ps1 建 C:\rock5t\idd\logs 并对
// Users 授权 Modify；写失败只 OutputDebugString，不失败驱动。
#ifndef IDD_LOG_DIR
#define IDD_LOG_DIR L"C:\\rock5t\\idd\\logs"   // 宏可覆盖，PC 上单测把日志 / 预算文件写到临时目录
#endif
static const wchar_t* const s_LogDir = IDD_LOG_DIR;
static const LONGLONG kIddLogFileMax = 16ll * 1024 * 1024;   // 单个 rk3588idd-<pid>.log 的上限，超了改名 .1

// 本线程正在 IddLogV 里（可能持着日志锁）。VEH 见到它就不写日志：异常若发生在持锁期间，
// 同线程再锁 std::mutex（非递归）= 死锁或抛 system_error。
static thread_local bool t_bInIddLog = false;

static void IddLogV(_In_z_ _Printf_format_string_ PCSTR fmt, va_list args)
{
    struct InLogScope { InLogScope() { t_bInIddLog = true; } ~InLogScope() { t_bInIddLog = false; } } inLog;
    char line[640];
    SYSTEMTIME st;
    GetLocalTime(&st);
    int n = snprintf(line, sizeof(line), "%02u:%02u:%02u.%03u ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    if (n < 0 || n >= (int)sizeof(line)) { return; }
    int m = vsnprintf(line + n, sizeof(line) - (size_t)n, fmt, args);
    if (m < 0) { return; }
    n += m;
    // 末尾留两个字节给换行与 NUL：截断时 vsnprintf 已在 line[sizeof(line) - 1] 写了 NUL，这里把它换成换行，
    // OutputDebugStringA 按 C 串读，必须另有 NUL 结尾。写文件按长度 n，不含 NUL。
    if (n > (int)sizeof(line) - 2) { n = (int)sizeof(line) - 2; }
    line[n++] = '\n';
    line[n] = '\0';
    OutputDebugStringA(line);
    static std::mutex s_mutex;
    std::lock_guard<std::mutex> lock(s_mutex);
    wchar_t path[MAX_PATH];
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\rk3588idd-%u.log", s_LogDir, GetCurrentProcessId());
    HANDLE h = CreateFileW(path, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    // 单个宿主日志的大小上限（常驻配置下宿主一直在）：到 16 MiB 改名 .1（覆盖旧 .1）再开新文件；改名失败
    // （有人不带共享删除开着）就仍然追加，下一行再试。每行都开关文件，这里只多一次 GetFileSizeEx。
    LARGE_INTEGER size = {};
    if (h != INVALID_HANDLE_VALUE && GetFileSizeEx(h, &size) && size.QuadPart >= kIddLogFileMax)
    {
        CloseHandle(h);
        wchar_t old[MAX_PATH];
        _snwprintf_s(old, MAX_PATH, _TRUNCATE, L"%s.1", path);
        MoveFileExW(path, old, MOVEFILE_REPLACE_EXISTING);
        h = CreateFileW(path, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    if (h != INVALID_HANDLE_VALUE)
    {
        DWORD written = 0;
        WriteFile(h, line, (DWORD)n, &written, nullptr);
        CloseHandle(h);
    }
}

static void IddLog(_In_z_ _Printf_format_string_ PCSTR fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    IddLogV(fmt, args);
    va_end(args);
}

static void LuidToStr(LUID luid, _Out_writes_(23) char* buf)
{
    snprintf(buf, 23, "%08x:%08x", luid.HighPart, luid.LowPart);
}

static inline bool LuidEq(LUID a, LUID b) { return a.LowPart == b.LowPart && a.HighPart == b.HighPart; }
static inline uint64_t LuidKey(LUID l) { return ((uint64_t)(uint32_t)l.HighPart << 32) | l.LowPart; }   // rkidd::GpuInstanceBook 用

#pragma endregion

#pragma region diagnostics and VEH

// 进程内向量化异常处理程序（VEH）：只记不吞，绝不改变崩溃行为。
// 限频（首轮异常噪声：C++ 0xE06D7363、RPC 等非错误级码最多记 16 条，错误级 0xC... 最多 64 条，
// 超出各记一行"不再记"）；本线程在 IddLogV 里（可能持日志锁）时不记；DLL 卸载时摘掉（见 DllMain）。
// WUDFVerifierFailure 是框架主动报的，不一定经过异常分发，VEH 可能什么都采集不到。
static PVOID s_hVeh = nullptr;
static volatile LONG s_cVehErr = 0;
static volatile LONG s_cVehNoise = 0;
static const LONG kVehErrCap = 64;
static const LONG kVehNoiseCap = 16;

static LONG WINAPI IddVectoredExceptionHandler(PEXCEPTION_POINTERS pExceptionInfo)
{
    if (!pExceptionInfo || !pExceptionInfo->ExceptionRecord)
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    const DWORD code = pExceptionInfo->ExceptionRecord->ExceptionCode;
    // 忽略 DBG_PRINTEXCEPTION_C / DBG_PRINTEXCEPTION_WIDE_C（OutputDebugString 每次都抛，IddLog 自己就会触发）
    // 与 MS_VC_EXCEPTION（线程命名），防止递归或日志洪泛
    if (code == 0x40010006 || code == 0x4001000A || code == 0x406D1388)
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (t_bInIddLog)
    {
        return EXCEPTION_CONTINUE_SEARCH;   // 可能持着日志锁：不记，免自锁
    }

    static thread_local bool s_bInVeh = false;
    if (s_bInVeh)
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    // 错误级 = 严重度位 11 且不是"客户码"（bit 29）：C++ 0xE06D7363、CLR 0xE0434352 这类软件抛的码算噪声
    const bool bErr = (code & 0xC0000000u) == 0xC0000000u && (code & 0x20000000u) == 0;
    volatile LONG* pCount = bErr ? &s_cVehErr : &s_cVehNoise;
    const LONG cap = bErr ? kVehErrCap : kVehNoiseCap;
    const LONG n = InterlockedIncrement(pCount);
    if (n > cap + 1)
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    s_bInVeh = true;
    if (n == cap + 1)
    {
        IddLog("VEH_EXCEPTION cap reached (%s, %ld lines): further %s first-chance exceptions not logged",
               bErr ? "error-severity" : "non-error", (long)cap, bErr ? "error-severity" : "non-error");
        s_bInVeh = false;
        return EXCEPTION_CONTINUE_SEARCH;
    }

    PVOID addr = pExceptionInfo->ExceptionRecord->ExceptionAddress;
    HMODULE hMod = nullptr;
    char modName[MAX_PATH] = "unknown";
    DWORD_PTR rva = 0;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(addr), &hMod) && hMod)
    {
        char fullPath[MAX_PATH] = {};
        if (GetModuleFileNameA(hMod, fullPath, MAX_PATH))
        {
            const char* pSlash = strrchr(fullPath, '\\');
            strncpy_s(modName, pSlash ? pSlash + 1 : fullPath, _TRUNCATE);
        }
        rva = reinterpret_cast<DWORD_PTR>(addr) - reinterpret_cast<DWORD_PTR>(hMod);
    }

    IddLog("VEH_EXCEPTION tid=%u code=0x%08x addr=%p mod=%s+0x%zx flags=0x%x",
           GetCurrentThreadId(), code, addr, modName, rva, pExceptionInfo->ExceptionRecord->ExceptionFlags);

    s_bInVeh = false;
    return EXCEPTION_CONTINUE_SEARCH; // 只记不吞
}

#pragma endregion

#pragma region cross-host record

// 跨宿主记录（rkidd::HostRecord）的落盘文件：连续几个宿主在本 GPU 上没取到首帧、窗口内换过几次宿主与最近一次的时刻。
// 宿主进程随时可能被结束（UMDF 的帧超时、IddCxReportCriticalError），这几项要跨宿主保留。文件放日志目录
// （install-idd.ps1 已给 Everyone Modify）；install-idd.ps1 与 uninstall-idd.ps1 删除它。
// 每次变化写整份文件；fclose 返回前数据已交给系统，宿主随后被结束也不丢。
#ifndef IDD_HOST_STATE_FILE
#define IDD_HOST_STATE_FILE IDD_LOG_DIR L"\\host_state.txt"
#endif
static const wchar_t* const s_HostStateFile = IDD_HOST_STATE_FILE;

// 文件不存在返回 false（记录为全 0）；打开失败另写一行原因。
static bool ReadHostRecord(_Out_ rkidd::HostRecord* pRecord)
{
    *pRecord = rkidd::HostRecord{};
    FILE* fp = nullptr;
    const errno_t e = _wfopen_s(&fp, s_HostStateFile, L"r");
    if (e != 0 || !fp)
    {
        if (e != ENOENT) { IddLog("HOST_STATE read: _wfopen_s(%ls) failed errno=%d (treated as no record)", s_HostStateFile, (int)e); }
        return false;
    }
    unsigned hi = 0, lo = 0, hosts = 0, recycles = 0;
    unsigned long long tick = 0;
    char line[128];
    while (fgets(line, sizeof(line), fp))
    {
        if (sscanf_s(line, "gpu_luid=%08x:%08x", &hi, &lo) == 2) { pRecord->gpuLuid = ((uint64_t)hi << 32) | lo; }
        else if (sscanf_s(line, "hosts_without_frame=%u", &hosts) == 1) { pRecord->hostsWithoutFrame = hosts; }
        else if (sscanf_s(line, "recycles=%u", &recycles) == 1) { pRecord->recycles = recycles; }
        else if (sscanf_s(line, "recycle_tick_ms=%llu", &tick) == 1) { pRecord->recycleTickMs = tick; }
    }
    fclose(fp);
    return true;
}

static bool WriteHostRecord(const rkidd::HostRecord& r)
{
    FILE* fp = nullptr;
    const errno_t e = _wfopen_s(&fp, s_HostStateFile, L"w");
    if (e != 0 || !fp)
    {
        IddLog("HOST_STATE write: _wfopen_s(%ls) failed errno=%d (cross-host record not persisted)", s_HostStateFile, (int)e);
        return false;
    }
    const int n = fprintf(fp, "gpu_luid=%08x:%08x\nhosts_without_frame=%u\nrecycles=%u\nrecycle_tick_ms=%llu\n",
                          (unsigned)(r.gpuLuid >> 32), (unsigned)(r.gpuLuid & 0xffffffffu), (unsigned)r.hostsWithoutFrame,
                          (unsigned)r.recycles, (unsigned long long)r.recycleTickMs);
    const int c = fclose(fp);
    if (n < 0 || c != 0)
    {
        IddLog("HOST_STATE write: %ls failed (fprintf=%d fclose=%d)", s_HostStateFile, n, c);
        return false;
    }
    return true;
}

#pragma endregion

#pragma region mode helpers（照 IddSampleDriver 的模式辅助写法）

static inline void FillSignalInfo(DISPLAYCONFIG_VIDEO_SIGNAL_INFO& Mode, DWORD Width, DWORD Height, DWORD VSync, bool bMonitorMode)
{
    Mode.totalSize.cx = Mode.activeSize.cx = Width;
    Mode.totalSize.cy = Mode.activeSize.cy = Height;
    Mode.AdditionalSignalInfo.vSyncFreqDivider = bMonitorMode ? 0 : 1;
    Mode.AdditionalSignalInfo.videoStandard = 255;
    Mode.vSyncFreq.Numerator = VSync;
    Mode.vSyncFreq.Denominator = 1;
    Mode.hSyncFreq.Numerator = VSync * Height;
    Mode.hSyncFreq.Denominator = 1;
    Mode.scanLineOrdering = DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE;
    Mode.pixelRate = ((UINT64)VSync) * ((UINT64)Width) * ((UINT64)Height);
}

static IDDCX_MONITOR_MODE CreateIddCxMonitorMode(DWORD Width, DWORD Height, DWORD VSync, IDDCX_MONITOR_MODE_ORIGIN Origin)
{
    IDDCX_MONITOR_MODE Mode = {};
    Mode.Size = sizeof(Mode);
    Mode.Origin = Origin;
    FillSignalInfo(Mode.MonitorVideoSignalInfo, Width, Height, VSync, true);
    return Mode;
}

static IDDCX_TARGET_MODE CreateIddCxTargetMode(DWORD Width, DWORD Height, DWORD VSync)
{
    IDDCX_TARGET_MODE Mode = {};
    Mode.Size = sizeof(Mode);
    FillSignalInfo(Mode.TargetVideoSignalInfo.targetVideoSignalInfo, Width, Height, VSync, false);
    return Mode;
}

#pragma endregion

extern "C" DRIVER_INITIALIZE DriverEntry;

EVT_WDF_DRIVER_DEVICE_ADD IddDeviceAdd;
EVT_WDF_DEVICE_D0_ENTRY IddDeviceD0Entry;
EVT_WDF_DEVICE_D0_EXIT IddDeviceD0Exit;

EVT_IDD_CX_ADAPTER_INIT_FINISHED IddAdapterInitFinished;
EVT_IDD_CX_ADAPTER_COMMIT_MODES IddAdapterCommitModes;
EVT_IDD_CX_PARSE_MONITOR_DESCRIPTION IddParseMonitorDescription;
EVT_IDD_CX_MONITOR_GET_DEFAULT_DESCRIPTION_MODES IddMonitorGetDefaultModes;
EVT_IDD_CX_MONITOR_QUERY_TARGET_MODES IddMonitorQueryModes;
EVT_IDD_CX_MONITOR_ASSIGN_SWAPCHAIN IddMonitorAssignSwapChain;
EVT_IDD_CX_MONITOR_UNASSIGN_SWAPCHAIN IddMonitorUnassignSwapChain;

class IndirectDeviceContext;
class IndirectMonitorContext;
class SwapChainProcessor;

struct DeviceContextWrapper
{
    IndirectDeviceContext* pContext;
    void Cleanup();   // 完整类型可见后再定义（delete 不完整类型 = C4150）
};

struct MonitorContextWrapper
{
    IndirectMonitorContext* pContext;
    void Cleanup();
};

#pragma region Direct3D device

static HRESULT CreateD3D11OnLuid(LUID AdapterLuid, _COM_Outptr_ ID3D11Device** ppDevice, _Out_ D3D_FEATURE_LEVEL* pFl)
{
    *ppDevice = nullptr;
    *pFl = (D3D_FEATURE_LEVEL)0;
    ComPtr<IDXGIFactory5> factory;
    HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) { return hr; }
    ComPtr<IDXGIAdapter1> adapter;
    hr = factory->EnumAdapterByLuid(AdapterLuid, IID_PPV_ARGS(&adapter));
    if (FAILED(hr)) { return hr; }
    ComPtr<ID3D11DeviceContext> ctx;
    return D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                             nullptr, 0, D3D11_SDK_VERSION, ppDevice, pFl, &ctx);
}

// D3DKMT 适配器类型（gdi32 导出；写法照 tools/kmtprobe.c 的 KMTQAITYPE_ADAPTERTYPE 查询）。返回 NTSTATUS。
static NTSTATUS QueryKmtAdapterType(LUID Luid, _Out_ D3DKMT_ADAPTERTYPE* pType)
{
    *pType = {};
    D3DKMT_OPENADAPTERFROMLUID Open = {};
    Open.AdapterLuid = Luid;
    NTSTATUS Status = D3DKMTOpenAdapterFromLuid(&Open);
    if (Status != 0) { return Status; }
    D3DKMT_QUERYADAPTERINFO Query = {};
    Query.hAdapter = Open.hAdapter;
    Query.Type = KMTQAITYPE_ADAPTERTYPE;
    Query.pPrivateDriverData = pType;
    Query.PrivateDriverDataSize = sizeof(*pType);
    Status = D3DKMTQueryAdapterInfo(&Query);
    D3DKMT_CLOSEADAPTER Close = {};
    Close.hAdapter = Open.hAdapter;
    (void)D3DKMTCloseAdapter(&Close);
    return Status;
}

// "是不是本 GPU"与 WARP 的识别全驱动只有下面这一份：适配器初始化选卡、派链回调判断渲染适配器、0xE03 轮询找适配器
// 都调 FindOurGpuLuid / IsOurGpuLuid / FindWarpLuid。
//
// 一个 DXGI 适配器算本 GPU 的候选：不是软件适配器，D3DKMT 类型为 render=1、indirect=0、computeonly=0、soft=0，且按它的
// LUID 发 0xE03 DISP_STATE 读回的是本驱动的信封（AnswersDispState）。
// 不看 DXGI 描述：描述是 INF 里的设备名，改名不该让虚拟显示器认不出本 GPU。DXGI 会把显示专用适配器与 IDD 适配器按配对
// 渲染卡的描述列出（描述撞名），D3DKMT 类型先排除它们；类型查询失败时只按 0xE03 判。别家驱动不认这个私有 Escape：要么
// 回错，要么不写缓冲，请求里出参长度是 0，回包核对不过。
// 本 GPU = DXGI 枚举顺序中的第一个候选。D3DKMT 查询失败的适配器与核过的适配器同等对待，不另设优先级：
// 这样无论枚举顺序如何，三处调用得到同一个 LUID。
// GPU 设备重启后它以新的 LUID 出现，ASSIGN_SWAPCHAIN 的 RenderAdapterLuid 就是新 LUID（开发板实测：0012da9b、009cd701 等）。
static bool AnswersDispState(LUID Luid);   // 定义在 ReadDispState 之后

static bool IsOurGpuCandidate(const DXGI_ADAPTER_DESC1& desc)
{
    if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) { return false; }
    D3DKMT_ADAPTERTYPE kt = {};
    if (QueryKmtAdapterType(desc.AdapterLuid, &kt) == 0 &&
        !(kt.RenderSupported && !kt.IndirectDisplayDevice && !kt.ComputeOnly && !kt.SoftwareDevice))
    {
        return false;
    }
    return AnswersDispState(desc.AdapterLuid);
}

// 软件渲染适配器（WARP）：DXGI 描述为 "Microsoft Basic Render Driver" 且带软件标志。不带软件标志的同名项是
// 借用 WARP 描述的显示专用适配器或 IDD 适配器。
static bool IsWarpAdapter(const DXGI_ADAPTER_DESC1& desc)
{
    return wcsstr(desc.Description, L"Microsoft Basic Render Driver") && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE);
}

// 按 DXGI 枚举顺序找第一个满足 pred 的适配器（learn IddCxAdapterSetRenderAdapter："The driver can use Dxgi enumeration"）。
template <typename Pred>
static bool FindAdapterLuid(Pred pred, _Out_ LUID* pLuid)
{
    *pLuid = LUID{};
    ComPtr<IDXGIFactory5> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) { return false; }
    for (UINT i = 0; ; i++)
    {
        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(i, &adapter))) { break; }
        DXGI_ADAPTER_DESC1 desc = {};
        if (FAILED(adapter->GetDesc1(&desc))) { continue; }
        if (pred(desc)) { *pLuid = desc.AdapterLuid; return true; }
    }
    return false;
}

static bool FindOurGpuLuid(_Out_ LUID* pLuid) { return FindAdapterLuid(IsOurGpuCandidate, pLuid); }
static bool FindWarpLuid(_Out_ LUID* pLuid) { return FindAdapterLuid(IsWarpAdapter, pLuid); }

// 这个 LUID 是不是本 GPU：重新枚举一遍，与 FindOurGpuLuid 的结果比较。
static bool IsOurGpuLuid(LUID Luid)
{
    LUID ours = {};
    return FindOurGpuLuid(&ours) && LuidEq(ours, Luid);
}


static rkidd::EscLuidValue EscLuidOf(LUID Luid)
{
    rkidd::EscLuidValue v;
    v.low = Luid.LowPart;
    v.high = Luid.HighPart;
    return v;
}

static LUID LuidOfEsc(const rkidd::EscLuidValue& v)
{
    LUID Luid = {};
    Luid.LowPart = v.low;
    Luid.HighPart = v.high;
    return Luid;
}

// 读一次 0xE03 DISP_STATE 的连接掩码与序号。公开级、只读：hAdapter 按 LUID 打开，不带 hDevice、
// 不置 HardwareAccess（driver/rk3588gpu_wddm.h 第 2 节：公开级的说明与码表的 DISP_STATE 一行）。Presence = 1 的轮询只走这里，不改内核状态。
struct DispStateRead
{
    bool ok = false;
    uint32_t mask = 0;
    uint32_t seq = 0;
    NTSTATUS channel = 0;   // D3DKMT 往返（非 0 = 请求没到驱动）
    int32_t inner = 0;      // 信封里的结果（驱动处理函数的 NTSTATUS）
    const char* why = "";   // 版面不符时的说明（英文，进日志）
};

static DispStateRead ReadDispState(LUID Luid)
{
    DispStateRead out;
    D3DKMT_OPENADAPTERFROMLUID Open = {};
    Open.AdapterLuid = Luid;
    NTSTATUS Status = D3DKMTOpenAdapterFromLuid(&Open);
    if (Status != 0)
    {
        out.channel = Status;
        out.why = "D3DKMTOpenAdapterFromLuid failed";
        return out;
    }

    alignas(8) uint8_t buffer[rkidd::kEscBufferSize];
    rkidd::BuildDispStateRequest(buffer, sizeof(buffer));
    D3DKMT_ESCAPE Esc = {};
    Esc.hAdapter = Open.hAdapter;
    Esc.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
    Esc.Flags.HardwareAccess = 0;
    Esc.pPrivateDriverData = buffer;
    Esc.PrivateDriverDataSize = sizeof(buffer);
    Status = D3DKMTEscape(&Esc);

    D3DKMT_CLOSEADAPTER Close = {};
    Close.hAdapter = Open.hAdapter;
    (void)D3DKMTCloseAdapter(&Close);

    if (Status != 0)
    {
        out.channel = Status;
        out.why = "D3DKMTEscape failed";
        return out;
    }
    const rkidd::DispStateReply Reply = rkidd::ParseDispStateReply(buffer, sizeof(buffer));
    out.ok = Reply.ok;
    out.mask = Reply.mask;
    out.seq = Reply.seq;
    out.inner = Reply.inner;
    out.why = Reply.why;
    return out;
}

// 认本 GPU 用（IsOurGpuCandidate）：这个 LUID 的适配器回了本驱动的 0xE03 信封——回包有效（魔数 RKG2、码 0xE03、
// 出参 200 字节、版本 1 或 2），或信封里带着本驱动的拒绝码（GPU 复位、判坏时处理函数拒绝也照样写信封，仍是本 GPU）。
// 只有本驱动会写信封的结果码与出参长度：别家驱动不写缓冲时，请求原样留着，结果码 0、出参长度 0，判不是。只读、公开级。
static bool AnswersDispState(LUID Luid)
{
    const DispStateRead r = ReadDispState(Luid);
    return r.channel == 0 && (r.ok || r.inner != 0);
}

#pragma endregion

// 读一个注册表值。缓冲取 rkidd::kRegQueryBufferBytes：类型写错的短值也能读成功，再按类型与长度分类
// （rkidd::ClassifyRegRead）。只有真正的读失败归 Failed；类型或长度不对归 BadType，按缺省值处理。
struct RegRead
{
    NTSTATUS status = 0;                                  // WdfRegistryQueryValue（或打开键）的返回值
    ULONG type = REG_NONE;                                // ValueType
    ULONG length = 0;                                     // ValueLengthQueried
    rkidd::RegValueClass cls = rkidd::RegValueClass::Missing;
    bool fromLegacy = false;                              // 这个值是从旧位置读到的（硬件键里没有）
    alignas(8) uint8_t data[rkidd::kRegQueryBufferBytes] = {};
};

static RegRead QueryRegValue(WDFKEY Key, PCUNICODE_STRING Name, ULONG WantType, ULONG WantLength)
{
    RegRead r;
    ULONG got = 0, type = REG_NONE;
    r.status = WdfRegistryQueryValue(Key, Name, sizeof(r.data), r.data, &got, &type);
    r.type = type;
    r.length = got;
    r.cls = rkidd::ClassifyRegRead(NT_SUCCESS(r.status), (uint32_t)r.status, type, got, (uint32_t)sizeof(r.data), WantType,
                                   WantLength);
    return r;
}

// 键打不开时，键下的每个值都按打开的返回值分类（键不存在 = 值不存在）。
static RegRead RegReadFromOpenFailure(NTSTATUS OpenStatus)
{
    RegRead r;
    r.status = OpenStatus;
    r.cls = rkidd::ClassifyRegRead(false, (uint32_t)OpenStatus, REG_NONE, 0, (uint32_t)sizeof(r.data), REG_DWORD, 4);
    return r;
}

static uint32_t RegDwordOf(const RegRead& r)
{
    uint32_t v = 0;
    if (NT_SUCCESS(r.status) && r.length >= sizeof(v)) { std::memcpy(&v, r.data, sizeof(v)); }
    return v;
}

// 一次配置读取。初始化与 2 秒定时器共用。这里只读，不写日志、不改状态：
// 初始化要写每个值一行的详情，定时器只在配置变化或读失败时写行。
struct VmonConfigRead
{
    rkidd::PresenceConfig presence;
    rkidd::CountConfig count;
    rkidd::ModeConfig mode;
    NTSTATUS writeOpenStatus = 0;        // 读写打开的返回码；只读回退时非 0（0 表示可写）
    NTSTATUS openStatus = 0;             // 实际用来读的打开返回码（退到只读时是只读打开的返回码）
    NTSTATUS legacyOpenStatus = 0;       // 旧位置键的打开返回码（只在回退时打开）
    NTSTATUS presenceStatus = 0;
    NTSTATUS countStatus = 0;
    NTSTATUS modeStatus = 0;
    ULONG presenceType = 0, countType = 0, modeType = 0;
    ULONG presenceLength = 0, countLength = 0, modeLength = 0;
    rkidd::RegValueClass presenceClass = rkidd::RegValueClass::Missing;
    rkidd::RegValueClass countClass = rkidd::RegValueClass::Missing;
    rkidd::RegValueClass modeClass = rkidd::RegValueClass::Missing;
    uint32_t presenceRaw = 0, countRaw = 0;
    bool legacyFallback = false;         // 本次读把旧位置作为硬件键里缺的值的回退
    uint32_t legacyFields = 0;           // 从旧位置读到的字段：1 Presence、2 Count、4 Mode
    bool failed = false;       // 有真正的读失败（RegValueClass::Failed）：定时器保持当前配置
    NTSTATUS failStatus = 0;   // 第一个这样的返回码（同一个只写一次日志）
};

// 打开旧位置（机器级键）。ParentKey 为 NULL 时 UMDF 的 KeyName 相对 HKLM（learn WdfRegistryOpenKey 的 Remarks）。
static NTSTATUS OpenLegacyVmonKey(WDFKEY* OldKey)
{
    DECLARE_CONST_UNICODE_STRING(OldKeyName, L"SOFTWARE\\RK3588\\VirtualMonitor");
    return WdfRegistryOpenKey(nullptr, &OldKeyName, KEY_READ, WDF_NO_OBJECT_ATTRIBUTES, OldKey);
}

// 读一个值，硬件键里没有时回退旧位置：新键有值（合法或类型不对）用新值；旧位置也没有就按新键的 missing；
// 旧位置读失败按读失败处理（定时器保持当前配置）。LegacyFallback 为假时只读新键。
static RegRead QueryRegValueWithLegacyFallback(WDFKEY HwKey, WDFKEY OldKey, NTSTATUS OldOpenStatus, bool LegacyFallback,
                                               PCUNICODE_STRING Name, ULONG WantType, ULONG WantLength)
{
    RegRead r = QueryRegValue(HwKey, Name, WantType, WantLength);
    if (!LegacyFallback || r.cls != rkidd::RegValueClass::Missing) { return r; }
    const RegRead old = NT_SUCCESS(OldOpenStatus) ? QueryRegValue(OldKey, Name, WantType, WantLength)
                                                  : RegReadFromOpenFailure(OldOpenStatus);
    if (old.cls == rkidd::RegValueClass::Missing) { return r; }
    r = old;
    r.fromLegacy = true;
    return r;
}

// 旧位置的三个值搬进硬件键，搬完写迁移标记。只在标记不在且硬件键可写时调用。
// 新键里已有的值优先；旧位置读失败或类型不对的不搬，写一行原因。旧值不删。
// 有任何打开或写入失败时不写标记，下一次读再试；读路径同时对缺的值回退旧位置。
static void MigrateVmonConfigFromLegacy(WDFKEY HwKey, WDFKEY OldKey, NTSTATUS OldOpenStatus)
{
    if (!NT_SUCCESS(OldOpenStatus) && !rkidd::IsRegNotFoundStatus((uint32_t)OldOpenStatus))
    {
        IddLog("VMON config migration: cannot open the old key HKLM\\SOFTWARE\\RK3588\\VirtualMonitor for reading "
               "(object: old key; field: open for KEY_READ; error=0x%08x); nothing is copied and VmonConfigMigrated "
               "is not written; values missing in the device hardware key fall back to the old key",
               (unsigned)OldOpenStatus);
        return;
    }

    struct Item
    {
        PCUNICODE_STRING name;
        ULONG type;
        ULONG wantLength;   // 0 = 不限长度
    };
    DECLARE_CONST_UNICODE_STRING(PresenceName, L"Presence");
    DECLARE_CONST_UNICODE_STRING(CountName, L"Count");
    DECLARE_CONST_UNICODE_STRING(ModeName, L"Mode");
    const Item items[] = {
        { &PresenceName, REG_DWORD, sizeof(DWORD) },
        { &CountName, REG_DWORD, sizeof(DWORD) },
        { &ModeName, REG_SZ, 0 },
    };

    rkidd::MigrationTally tally;
    uint32_t writeFailures = 0, oldReadFailures = 0;
    for (const Item& it : items)
    {
        const RegRead now = QueryRegValue(HwKey, it.name, it.type, it.wantLength);
        const RegRead old = NT_SUCCESS(OldOpenStatus) ? QueryRegValue(OldKey, it.name, it.type, it.wantLength)
                                                      : RegReadFromOpenFailure(OldOpenStatus);
        const rkidd::LegacyCopyClass copy = rkidd::PlanLegacyCopy(true, now.cls, old.cls);
        tally.Add(copy);
        if (copy == rkidd::LegacyCopyClass::Copy)
        {
            // 长度取读到的字节数；REG_SZ 连同结尾的 NUL（WdfRegistryQueryValue 回的是含 NUL 的长度）。
            const NTSTATUS rs = WdfRegistryAssignValue(HwKey, it.name, old.type, old.length, const_cast<uint8_t*>(old.data));
            if (!NT_SUCCESS(rs))
            {
                writeFailures++;
                IddLog("VMON config migration: cannot write %S to the device hardware key "
                       "(object: device hardware key; field: %S; error=0x%08x); the old value stays in "
                       "HKLM\\SOFTWARE\\RK3588\\VirtualMonitor and is read as a fallback",
                       it.name->Buffer, it.name->Buffer, (unsigned)rs);
            }
        }
        else if (copy == rkidd::LegacyCopyClass::SkipBadType && old.cls == rkidd::RegValueClass::Failed)
        {
            oldReadFailures++;
            IddLog("VMON config migration: cannot read %S from the old key HKLM\\SOFTWARE\\RK3588\\VirtualMonitor "
                   "(object: old key; field: %S; error=0x%08x); the value is not copied and is read as a fallback",
                   it.name->Buffer, it.name->Buffer, (unsigned)old.status);
        }
    }

    DECLARE_CONST_UNICODE_STRING(MigratedName, L"VmonConfigMigrated");
    if (writeFailures != 0 || oldReadFailures != 0)
    {
        IddLog("VMON config migration: copied=%u already-set=%u missing=%u bad=%u, with %u write failure(s) and "
               "%u old read failure(s); VmonConfigMigrated is not written, the next config read tries again",
               (unsigned)tally.copied, (unsigned)tally.keptNew, (unsigned)tally.missing, (unsigned)tally.bad,
               (unsigned)writeFailures, (unsigned)oldReadFailures);
        return;
    }

    const NTSTATUS markerRs = WdfRegistryAssignULong(HwKey, &MigratedName, rkidd::kMigratedValue);
    if (!NT_SUCCESS(markerRs))
    {
        IddLog("VMON config migration: cannot write VmonConfigMigrated to the device hardware key "
               "(object: device hardware key; field: VmonConfigMigrated; error=0x%08x); the next config read tries again",
               (unsigned)markerRs);
    }
    IddLog("VMON config migrated from HKLM\\SOFTWARE\\RK3588\\VirtualMonitor to the device hardware key: "
           "copied=%u already-set=%u missing=%u bad=%u old-key-open=0x%08x marker-write=0x%08x "
           "(the old values are not deleted; while VmonConfigMigrated is absent values missing in the hardware key "
           "fall back to the old key)",
           (unsigned)tally.copied, (unsigned)tally.keptNew, (unsigned)tally.missing, (unsigned)tally.bad,
           (unsigned)OldOpenStatus, (unsigned)markerRs);
}

static VmonConfigRead ReadVmonConfig(WDFDEVICE Device)
{
    VmonConfigRead r;
    WDFKEY key = nullptr;
    // 配置在设备的硬件键（PLUGPLAY_REGKEY_DEVICE）。先按读写打开：可写时把旧位置的值搬进来并写标记；
    // 没有写权限时退到只读，读路径对硬件键里缺的每个值都回退旧位置（不写标记，每次读都回退）。
    const NTSTATUS writeOpenRs = WdfDeviceOpenRegistryKey(Device, PLUGPLAY_REGKEY_DEVICE, KEY_READ | KEY_WRITE,
                                                          WDF_NO_OBJECT_ATTRIBUTES, &key);
    r.writeOpenStatus = writeOpenRs;
    const bool canWrite = NT_SUCCESS(writeOpenRs);
    NTSTATUS openRs = writeOpenRs;
    if (!canWrite)
    {
        openRs = WdfDeviceOpenRegistryKey(Device, PLUGPLAY_REGKEY_DEVICE, KEY_READ, WDF_NO_OBJECT_ATTRIBUTES, &key);
    }
    r.openStatus = openRs;
    RegRead presence = RegReadFromOpenFailure(openRs);
    RegRead count = presence;
    RegRead mode = presence;
    if (NT_SUCCESS(openRs))
    {
        // 迁移标记：不在（缺省、类型不对或读失败）且硬件键可写时搬一次旧位置的值；不能写或没搬成时，
        // 本次与之后的读都对硬件键里缺的值回退旧位置。
        DECLARE_CONST_UNICODE_STRING(MigratedName, L"VmonConfigMigrated");
        const RegRead marker = QueryRegValue(key, &MigratedName, REG_DWORD, sizeof(DWORD));
        const rkidd::ConfigMigrationPlan plan =
            rkidd::PlanConfigMigration(marker.cls == rkidd::RegValueClass::Value, RegDwordOf(marker));

        // 旧位置只开一次：能写且未迁移时先搬；不能写、或还没写成标记时，对硬件键里缺的值回退旧位置。
        WDFKEY oldKey = nullptr;
        NTSTATUS oldOpenRs = 0;
        const bool legacyFallback = !canWrite || plan.readLegacy;
        if (legacyFallback)
        {
            oldOpenRs = OpenLegacyVmonKey(&oldKey);
            r.legacyOpenStatus = oldOpenRs;
            r.legacyFallback = true;
        }
        if (plan.readLegacy && canWrite) { MigrateVmonConfigFromLegacy(key, oldKey, oldOpenRs); }

        DECLARE_CONST_UNICODE_STRING(PresenceName, L"Presence");
        presence = QueryRegValueWithLegacyFallback(key, oldKey, oldOpenRs, legacyFallback, &PresenceName, REG_DWORD, sizeof(DWORD));
        // Count（1～4，缺省 1）。读法与 Presence 相同，同一个键。
        DECLARE_CONST_UNICODE_STRING(CountName, L"Count");
        count = QueryRegValueWithLegacyFallback(key, oldKey, oldOpenRs, legacyFallback, &CountName, REG_DWORD, sizeof(DWORD));
        DECLARE_CONST_UNICODE_STRING(ModeName, L"Mode");
        mode = QueryRegValueWithLegacyFallback(key, oldKey, oldOpenRs, legacyFallback, &ModeName, REG_SZ, 0);
        if (presence.fromLegacy) { r.legacyFields |= 1; }
        if (count.fromLegacy) { r.legacyFields |= 2; }
        if (mode.fromLegacy) { r.legacyFields |= 4; }
        if (legacyFallback && NT_SUCCESS(oldOpenRs)) { WdfRegistryClose(oldKey); }
        WdfRegistryClose(key);
    }
    r.presenceStatus = presence.status;
    r.countStatus = count.status;
    r.modeStatus = mode.status;
    r.presenceType = presence.type;
    r.countType = count.type;
    r.modeType = mode.type;
    r.presenceLength = presence.length;
    r.countLength = count.length;
    r.modeLength = mode.length;
    r.presenceClass = presence.cls;
    r.countClass = count.cls;
    r.modeClass = mode.cls;
    r.presenceRaw = RegDwordOf(presence);
    r.countRaw = RegDwordOf(count);

    // ParsePresence / ParseCount 的 readOk 表示"值存在且读到了"（Value 或 BadType），dword 表示类型与长度都对。
    const auto present = [](rkidd::RegValueClass c) { return c == rkidd::RegValueClass::Value || c == rkidd::RegValueClass::BadType; };
    r.presence = rkidd::ParsePresence(present(r.presenceClass), r.presenceClass == rkidd::RegValueClass::Value, r.presenceRaw,
                                      (uint32_t)r.presenceType);
    r.count = rkidd::ParseCount(present(r.countClass), r.countClass == rkidd::RegValueClass::Value, r.countRaw,
                                (uint32_t)r.countType);

    // Mode：REG_SZ 读到窄字符（值是 ASCII；非 ASCII 解析不了，按原因走缺省）。类型不对或比缓冲长时按缺省并写原因。
    char modeNarrow[40];
    const char* modeStr = nullptr;
    if (r.modeClass == rkidd::RegValueClass::Value)
    {
        const wchar_t* modeW = reinterpret_cast<const wchar_t*>(mode.data);
        const ULONG got = (r.modeLength < sizeof(mode.data)) ? r.modeLength : (ULONG)sizeof(mode.data);
        const ULONG chars = (got / 2 < (ULONG)(sizeof(modeNarrow) - 1)) ? got / 2 : (ULONG)(sizeof(modeNarrow) - 1);
        ULONG i = 0;
        for (; i < chars && modeW[i] != L'\0'; i++)
        {
            modeNarrow[i] = (modeW[i] >= 0x80) ? '?' : (char)modeW[i];   // 非 ASCII 按不可解析字符处理
        }
        modeNarrow[i] = '\0';
        modeStr = modeNarrow;
    }
    r.mode = rkidd::ParseModeString(modeStr);

    // 只有真正的读失败让定时器保持当前配置（路径被拒、拒绝访问一类不能把正在用的配置换成缺省）。
    // 值不存在、类型不对都按缺省，配置仍然生效。
    if (r.presenceClass == rkidd::RegValueClass::Failed) { r.failed = true; r.failStatus = r.presenceStatus; }
    else if (r.countClass == rkidd::RegValueClass::Failed) { r.failed = true; r.failStatus = r.countStatus; }
    else if (r.modeClass == rkidd::RegValueClass::Failed) { r.failed = true; r.failStatus = r.modeStatus; }
    return r;
}

// 值类型或长度不对（按缺省）时写一行原因：键、字段、类型、长度、返回码。初始化与 2 秒定时器两条路径共用。
// prev 为空（初始化）时每个类型不对的值各写一行；定时器传上一周期的读取结果，只在某个值刚变成类型不对、
// 或类型与长度又变了时写，同一结果只写一次。
static void LogVmonBadTypes(const VmonConfigRead& r, const VmonConfigRead* prev)
{
    const VmonConfigRead& p = prev ? *prev : r;
    const auto fresh = [prev](rkidd::RegValueClass cls, ULONG type, ULONG length, rkidd::RegValueClass prevCls, ULONG prevType,
                              ULONG prevLength) {
        return rkidd::BadTypeIsNew(cls, type, length, prev != nullptr, prevCls, prevType, prevLength);
    };
    if (fresh(r.presenceClass, r.presenceType, r.presenceLength, p.presenceClass, p.presenceType, p.presenceLength))
    {
        IddLog("VMON presence=%u: device hardware key Presence is type %u, %u bytes (read=0x%08x), "
               "not a 4-byte REG_DWORD; using %u", (unsigned)r.presence.presence, (unsigned)r.presenceType,
               (unsigned)r.presenceLength, (unsigned)r.presenceStatus, (unsigned)rkidd::kPresenceDefault);
    }
    if (fresh(r.countClass, r.countType, r.countLength, p.countClass, p.countType, p.countLength))
    {
        IddLog("VMON count=%u: device hardware key Count is type %u, %u bytes (read=0x%08x), "
               "not a 4-byte REG_DWORD; using %u", (unsigned)r.count.count, (unsigned)r.countType, (unsigned)r.countLength,
               (unsigned)r.countStatus, (unsigned)rkidd::kCountDefault);
    }
    if (fresh(r.modeClass, r.modeType, r.modeLength, p.modeClass, p.modeType, p.modeLength))
    {
        IddLog("VMON mode=%ux%u@%u default: device hardware key Mode is type %u, %u bytes (read=0x%08x), "
               "not a REG_SZ of at most %u bytes; using the default", r.mode.width, r.mode.height, r.mode.refresh,
               (unsigned)r.modeType, (unsigned)r.modeLength, (unsigned)r.modeStatus, (unsigned)rkidd::kRegQueryBufferBytes);
    }
}

// 初始化时每个值写一行详情，读失败、类型不对与非法值另写一行原因。
static void LogVmonConfigRead(const VmonConfigRead& r)
{
    const rkidd::PresenceConfig& cfg = r.presence;
    const NTSTATUS openRs = r.openStatus;
    if (r.writeOpenStatus != 0)
    {
        if (NT_SUCCESS(r.openStatus))
        {
            IddLog("VMON config: the device hardware key cannot be opened for writing (object: device hardware key; "
                   "field: open for KEY_READ|KEY_WRITE; error=0x%08x); opened read-only, values missing in the hardware key "
                   "fall back to HKLM\\SOFTWARE\\RK3588\\VirtualMonitor on every read and VmonConfigMigrated is not written",
                   (unsigned)r.writeOpenStatus);
        }
        else
        {
            IddLog("VMON config: the device hardware key cannot be opened for writing (object: device hardware key; "
                   "field: open for KEY_READ|KEY_WRITE; error=0x%08x) and the read-only open also failed (0x%08x); "
                   "the config cannot be read",
                   (unsigned)r.writeOpenStatus, (unsigned)r.openStatus);
        }
    }
    if (r.legacyFallback && r.legacyOpenStatus != 0 && !rkidd::IsRegNotFoundStatus((uint32_t)r.legacyOpenStatus))
    {
        IddLog("VMON config: cannot open the old key HKLM\\SOFTWARE\\RK3588\\VirtualMonitor for the read fallback "
               "(object: old key; field: open for KEY_READ; error=0x%08x); values missing in the device hardware key "
               "are read-error until it can be opened",
               (unsigned)r.legacyOpenStatus);
    }
    if (r.legacyFields != 0)
    {
        IddLog("VMON config: %s%s%s read from the old key HKLM\\SOFTWARE\\RK3588\\VirtualMonitor because the device "
               "hardware key has no such value (legacy read fallback)",
               (r.legacyFields & 1) ? "Presence " : "", (r.legacyFields & 2) ? "Count " : "",
               (r.legacyFields & 4) ? "Mode" : "");
    }
    const bool presenceErr = r.presenceClass == rkidd::RegValueClass::Failed;
    IddLog("VMON presence=%u (device hardware key Presence: open=0x%08x read=0x%08x type=%u length=%u value=%u "
           "source=%s; 0 = report while the device is enabled, 1 = only while no display is connected to the HDMI "
           "ports or the Type-C DP output; default %u)",
           cfg.presence, (unsigned)openRs, (unsigned)r.presenceStatus, (unsigned)r.presenceType, (unsigned)r.presenceLength,
           (unsigned)r.presenceRaw, presenceErr ? "read-error" : rkidd::PresenceSourceName(cfg.source),
           (unsigned)rkidd::kPresenceDefault);
    if (presenceErr)
    {
        IddLog("VMON presence=%u: cannot read Presence (open=0x%08x read=0x%08x); using %u", (unsigned)cfg.presence,
               (unsigned)openRs, (unsigned)r.presenceStatus, (unsigned)rkidd::kPresenceDefault);
    }
    else if (cfg.source == rkidd::PresenceSource::BadValue)
    {
        IddLog("VMON presence=%u: Presence value %u is not 0 or 1; using %u", (unsigned)cfg.presence,
               (unsigned)r.presenceRaw, (unsigned)rkidd::kPresenceDefault);
    }

    // Count 的日志照 Presence 的写法。值不存在按 1、不写原因；类型不对、0、大于 4 也按 1，各写一行原因。
    const rkidd::CountConfig& cc = r.count;
    const bool countErr = r.countClass == rkidd::RegValueClass::Failed;
    IddLog("VMON count=%u (device hardware key Count: open=0x%08x read=0x%08x type=%u length=%u value=%u "
           "source=%s; 1..%u monitors, default %u)",
           cc.count, (unsigned)openRs, (unsigned)r.countStatus, (unsigned)r.countType, (unsigned)r.countLength,
           (unsigned)r.countRaw, countErr ? "read-error" : rkidd::PresenceSourceName(cc.source), (unsigned)rkidd::kCountMax,
           (unsigned)rkidd::kCountDefault);
    if (countErr)
    {
        IddLog("VMON count=%u: cannot read Count (open=0x%08x read=0x%08x); using %u", (unsigned)cc.count, (unsigned)openRs,
               (unsigned)r.countStatus, (unsigned)rkidd::kCountDefault);
    }
    else if (cc.source == rkidd::PresenceSource::BadValue)
    {
        IddLog("VMON count=%u: Count value %u is not 1..%u; using %u", (unsigned)cc.count, (unsigned)cc.raw,
               (unsigned)rkidd::kCountMax, (unsigned)rkidd::kCountDefault);
    }

    const rkidd::ModeConfig& mc = r.mode;
    const bool modeErr = r.modeClass == rkidd::RegValueClass::Failed;
    const bool modeBadType = r.modeClass == rkidd::RegValueClass::BadType;
    IddLog("VMON mode=%ux%u@%u (device hardware key Mode: open=0x%08x read=0x%08x type=%u length=%u raw='%s' "
           "source=%s; format <width>x<height>@<refresh>, default %ux%u@%u)",
           mc.width, mc.height, mc.refresh, (unsigned)openRs, (unsigned)r.modeStatus, (unsigned)r.modeType, (unsigned)r.modeLength,
           mc.raw, modeErr ? "read-error" : (modeBadType ? "bad-type" : rkidd::ModeSourceName(mc.source)),
           rkidd::kModeDefaultWidth, rkidd::kModeDefaultHeight, rkidd::kModeDefaultRefresh);
    if (modeErr)
    {
        IddLog("VMON mode=%ux%u@%u default: cannot read Mode (open=0x%08x read=0x%08x); using the default",
               mc.width, mc.height, mc.refresh, (unsigned)openRs, (unsigned)r.modeStatus);
    }
    else if (!modeBadType && (mc.source == rkidd::ModeSource::BadForm || mc.source == rkidd::ModeSource::BadRange))
    {
        IddLog("VMON mode=%ux%u@%u default: Mode raw value '%s' rejected: %s",
               mc.width, mc.height, mc.refresh, mc.raw, mc.why);
    }
    LogVmonBadTypes(r, nullptr);
}

// 设备软件键里的 REG_DWORD 开关（NoSetRenderAdapter、UseSystemBuffer、GpuInstancesPerHost、InjectWarpDeviceFailures）。值存在且是 4 字节
// REG_DWORD 才用；不存在按缺省、不写原因；类型不对或读失败按缺省并写一行原因（对象、字段、取值）。
static uint32_t ReadSoftwareKeyDword(WDFKEY Key, PCUNICODE_STRING Name, const char* NameForLog, uint32_t Default)
{
    const RegRead r = QueryRegValue(Key, Name, REG_DWORD, sizeof(DWORD));
    const uint32_t value = (r.cls == rkidd::RegValueClass::Value) ? RegDwordOf(r) : Default;
    IddLog("REG_SWITCH %s read=0x%08x type=%u length=%u source=%s value=%u (default %u)", NameForLog, (unsigned)r.status,
           (unsigned)r.type, (unsigned)r.length, rkidd::RegValueClassName(r.cls), (unsigned)value, (unsigned)Default);
    if (r.cls == rkidd::RegValueClass::BadType)
    {
        IddLog("REG_SWITCH %s ignored: the software key value is type %u, %u bytes, not a 4-byte REG_DWORD; using %u", NameForLog,
               (unsigned)r.type, (unsigned)r.length, (unsigned)Default);
    }
    else if (r.cls == rkidd::RegValueClass::Failed)
    {
        IddLog("REG_SWITCH %s cannot be read from the software key (0x%08x); using %u", NameForLog, (unsigned)r.status,
               (unsigned)Default);
    }
    return value;
}

#pragma region contexts
// 虚拟显示器的固定 ContainerId。每次开机相同，Windows 才能按"显示器集合"恢复存过的拓扑
// （learn IddCx Objects：IDDCX_MONITOR_INFO::MonitorContainerId 是 OS 用来识别同一台显示器的字段）。
// 4 个槽各一个，末字节 0x50 + 台号。台号 1 的 0x51 与旧路径的第二台一致（开发板实测）。
// idd/ccd-topo.ps1 的 $IddContainers 必须与这里一致。
static const GUID kMonitorContainerIds[rkidd::kSlotCount] = {
    { 0xb1f0a1c3, 0x2d4e, 0x4f60, { 0x9a, 0x71, 0x0c, 0x1d, 0x2e, 0x3f, 0x4a, 0x50 } },
    { 0xb1f0a1c3, 0x2d4e, 0x4f60, { 0x9a, 0x71, 0x0c, 0x1d, 0x2e, 0x3f, 0x4a, 0x51 } },
    { 0xb1f0a1c3, 0x2d4e, 0x4f60, { 0x9a, 0x71, 0x0c, 0x1d, 0x2e, 0x3f, 0x4a, 0x52 } },
    { 0xb1f0a1c3, 0x2d4e, 0x4f60, { 0x9a, 0x71, 0x0c, 0x1d, 0x2e, 0x3f, 0x4a, 0x53 } },
};

class IndirectDeviceContext
{
public:
    IndirectDeviceContext(_In_ WDFDEVICE WdfDevice) : m_WdfDevice(WdfDevice) { m_Adapter = {}; }
    ~IndirectDeviceContext();   // 要等交出来的取帧线程，SwapChainProcessor 完整定义之后再写

    void InitAdapter();
    void FinishInit();
    // 设备离开 D0（停用、移除、睡眠）：停定时器、两项工作与看门狗，停下各台的取帧线程并等它们退出，清空槽位。
    // 不对旧的适配器与显示器句柄调 IddCx。下一次 D0Entry 重新 InitAdapter，FinishInit 重新报显示器、重新启动定时器。
    void OnD0Exit(WDF_POWER_DEVICE_STATE TargetState);

    // Presence 0 在适配器初始化后报一组；1 每 2 s 读一次 0xE03，按连接掩码整组到达 / 离开。
    // 台数由 Count 决定（1～4），每台一个槽，槽号 = 台号 = 连接器号。
    // 配置每 2 s 重读一次，差异在这里（定时器线程）对账，不重启设备。
    // 定时器回调（VmonPollTick）只读配置并派工作：对账（VmonTick）与 0xE03 采样（VmonSample）。
    void CreateMonitor(uint32_t Slot);
    void DepartMonitor(uint32_t Slot);
    // 返回是否把整份计划执行完：设备已开始离开 D0 时剩下的步不再执行（退出闸见 rkidd::ReconcileExitGate）。
    bool ApplySlotPlan(bool bWant, bool bRebuild);
    bool AnyMonitorReported() const;
    void StartVmonPoll();
    void StopVmonPoll();
    // GPU 侧连接变化的通知：采样线程按当前适配器注册 CPU 事件，通知线程等它置位，到达时立刻采一次 0xE03。
    void EnsureVmonNotify(LUID Adapter);
    void ResetVmonNotify();
    void VmonNotifyLoop();
    void RequestVmonCycle();
    void VmonConfigTick();
    void VmonPollTick();
    void VmonSample();
    void VmonTick();
    void VmonApplyWork();
    void LogConfigApplied(uint32_t Gen);

    // 交换链 / 显示路径事件，以及卡死看门狗（每秒一次的线程池定时器）。
    void OnCommitModes(bool bAnyActive);
    void OnFirstFrame(uint32_t Slot, bool bOnOurGpu);
    void OnSwapChainEnded(bool bTerminated, bool bHadFrames, HRESULT hrExit, LUID RenderLuid);
    void OnUnassign();
    void OnAbandon();
    void StartWatchdog();
    void StopWatchdog();
    void WatchdogTick();

    // 渲染失败恢复（rkidd::RecoveryPolicy）的执行部分。
    // 全驱动唯一调 IddCxAdapterSetRenderAdapter 的地方。Target 是本 GPU 还是 WARP，LUID 在锁内按当前记录取。
    // 当前阶段不要这个目标（Gpu 阶段才请求本 GPU，Warp 阶段才请求 WARP）、NoSetRenderAdapter = 1、目标适配器没找到、
    // 函数不可用时不调，写原因（同一原因只写第一次，之后计数）。返回是否调了。
    enum class RenderTarget { Gpu, Warp };
    bool RequestRenderAdapter(RenderTarget Target, const char* Why);
    // 能不能改用软件适配器（状态机的输入 canUseWarp）。
    bool CanUseWarp(bool bWarpFound) const;
    // 状态机给出 ReportCritical：先落盘跨宿主记录，再调 IddCxReportCriticalError。成功时不返回（宿主被结束）。
    void ReportCritical(rkidd::CriticalReason Reason, uint32_t Recycle, const char* Context);
    // 跨宿主记录变了：在锁内取一份，锁外落盘。
    void PersistHostRecord();

    // ASSIGN 回调与显示器清理回调不等取帧线程退出（rkidd::StopperWaits），把它交到这里。
    // 交接时顺便放掉已经退出的；还没退出的由 D0 退出等（JoinHandedOff），设备未经 D0 退出就被清理时由设备上下文析构等。
    // 调用方持显示器的 m_ThreadLock 调 HandOffLocked（锁序 m_ThreadLock → m_HandOffLock）：取走线程与登记在同一临界区里，
    // D0 退出对每台取过一次 m_ThreadLock 之后，之前交出的线程都已登记。HandOffLocked 不写日志、不析构线程对象，
    // 这两件事在锁外由 LogHandOff 做（返回值析构时放掉已退出的线程对象）。
    struct HandOff
    {
        std::vector<std::shared_ptr<SwapChainProcessor>> released;   // 已退出、从登记表里拿出来的
        size_t pending = 0;                                          // 登记表里还在等的条数
        bool exited = false;                                         // 这次交出的线程已经退出（不登记）
        bool any = false;                                            // 这次确有线程交出
    };
    HandOff HandOffLocked(std::shared_ptr<SwapChainProcessor> Processor);
    static void LogHandOff(const HandOff& H, uint32_t Slot, rkidd::StopBy By);
    // 等所有交出来的取帧线程退出（D0 退出与设备上下文析构）。返回等了几条。
    size_t JoinHandedOff();

    WDFDEVICE m_WdfDevice;
    IDDCX_ADAPTER m_Adapter;            // IddCxAdapterInitAsync 成功后有效
    bool m_bNoSetRenderAdapter = false; // 软件键 NoSetRenderAdapter=1：不调 SetRenderAdapter（对照组开关）
    bool m_bUseSystemBuffer = false;    // 软件键 UseSystemBuffer=1：InSystemMemory=TRUE 时试系统内存帧（缺省 0 = 表面路径）
    LONG m_bSysmemBroken = 0;           // 系统内存帧取帧失败过：之后的交换链一律走表面路径（同一链不换变体）
    // 本 GPU 与 WARP 的 LUID（FindOurGpuLuid / FindWarpLuid 的结果）。读写都持 m_PolicyLock；读时用 AdapterSnapshot
    // 一次取齐，派链回调可能 4 台并发，不能分几次读。
    LUID m_OurLuid = {};
    bool m_bOurFound = false;
    LUID m_WarpLuid = {};
    bool m_bWarpFound = false;
    struct AdapterSnapshot
    {
        LUID ours;
        bool oursFound;
        LUID warp;
        bool warpFound;
    };
    AdapterSnapshot SnapshotAdapters()
    {
        std::lock_guard<std::mutex> lock(m_PolicyLock);
        return AdapterSnapshot{ m_OurLuid, m_bOurFound, m_WarpLuid, m_bWarpFound };
    }
    // 渲染失败恢复的状态机与卡死看门狗的计时状态（idd_render_policy.h，单测测同一份）。由 m_PolicyLock 保护：
    // 派链 / 收回 / COMMIT_MODES 回调线程、取帧线程、看门狗定时器线程都会访问。持锁时不调 IddCx、不写日志、不写文件。
    // 上面的本 GPU 与 WARP 的 LUID 同受这把锁保护。
    std::mutex m_PolicyLock;
    rkidd::RecoveryPolicy m_Recovery;   // 阶段、GPU 实例账本、失败计数、放弃计数、跨宿主记录
    rkidd::StallWatch m_Stall;          // 路径活动、取帧、计时起点（只由交换链事件驱动）
    // 软件键 InjectWarpDeviceFailures：软件适配器上还要判为失败的建设备次数（只用于验证恢复路径，缺省 0 = 关）。
    rkidd::WarpDeviceFailureInjection m_WarpInject;
    PTP_TIMER m_pWatchdog = nullptr;
    // 设备的 D0 状态，供显示器清理回调的日志用：清理与 D0 退出的先后要有直接证据。
    enum class D0State : int { InD0 = 0, Exiting = 1, Exited = 2 };
    std::atomic<int> m_D0State{(int)D0State::InD0};
    static const char* D0StateName(int s)
    {
        return s == (int)D0State::Exiting ? "exiting" : (s == (int)D0State::Exited ? "exited" : "in-d0");
    }
    // 同一原因的"不调 IddCxAdapterSetRenderAdapter"只写第一次（之后计数），见 RequestRenderAdapter。
    std::mutex m_SetRenderLock;         // 串行全部 IddCxAdapterSetRenderAdapter 请求，见 RequestRenderAdapter
    std::atomic<uint32_t> m_cSetRenderSkipStage{0};
    std::atomic<uint32_t> m_cSetRenderSkipNoSet{0};
    std::atomic<uint32_t> m_cSetRenderSkipNotFound{0};
    std::atomic<uint32_t> m_cSetRenderSkipUnavailable{0};

    // 启用策略的现状与 0xE03 轮询定时器。m_Vmon 只在适配器初始化（FinishInit）与对账工作（VmonTick）里推进，
    // 两处不重叠：定时器在 FinishInit 末尾才启动。m_VmonTicking 防定时器回调自身重叠（VmonPollTick）。
    // 定时器回调只读配置，对账（显示器到达 / 离开）与 0xE03 采样各是一项线程池工作。显示器离开要等
    // 取帧线程退出、0xE03 要经 dxgkrnl 发到 GPU，任一项被卡住时，定时器照样每周期读配置并写出卡住的是哪一项；
    // 对账不等采样超过 kSampleWaitMs，所以 0xE03 卡住时配置变化仍在下一周期生效。GPU 侧连接变化事件到达时，
    // 通知线程派同一对工作（RequestVmonCycle）；两项工作各自防重入，不会与定时器那一份叠起来。
    rkidd::VmonState m_Vmon;
    PTP_TIMER m_pVmon = nullptr;
    PTP_WORK m_pVmonApply = nullptr;
    PTP_WORK m_pVmonSample = nullptr;
    std::atomic<bool> m_VmonTicking{false};
    // 下面到 m_SampleAdapter 由 m_VmonWorkLock 保护；持锁时不调 IddCx、不发 Escape、不写日志。
    std::mutex m_VmonWorkLock;
    std::condition_variable m_SampleDone;   // 采样完成时通知对账工作
    VmonConfigRead m_LatestConfig;          // 定时器最近一次读到的配置（对账工作按它对账）
    rkidd::PollWork m_ApplyWork;
    rkidd::PollWork m_SampleWork;
    rkidd::SampleHandoff m_Sample;
    DispStateRead m_SampleResult;
    bool m_SampleAdapterFound = false;
    LUID m_SampleAdapter = {};

    // 0xE03 用的适配器单独记，与 m_OurLuid / m_bOurFound 分开记。轮询这条路径一般只改这里：
    // GPU 设备重启后旧 LUID 发不通 Escape，重新找到的新 LUID 不能顺手写进渲染适配器的账本
    //（那笔账由交换链分配那条路径维护）。例外只有"晚找到"一处（初始化没找到、之后找到、还没有任何显示器报着，
    // 条件见 VmonTick），它按上面的例外改写 m_OurLuid / m_bOurFound，并持 m_PolicyLock。
    // 只在适配器初始化（定时器启动前）与采样工作（VmonSample，同一时刻至多一项）里用，不需要锁。
    rkidd::EscAdapter m_Esc;

    // GPU 侧连接变化通知（见 idd_vmon_policy.h 的 VmonNotify）。m_Notify 只在 StartVmonPoll、采样工作与
    // StopVmonPoll 里推进（三处不重叠）；三个句柄只在采样工作与 StopVmonPoll 里建与拆，通知线程只等 m_hNotifyEvent。
    // 通知线程只提交线程池工作，不调 D3DKMT、不持 m_VmonWorkLock 以外的锁。
    rkidd::VmonNotify m_Notify;
    HANDLE m_hNotifyEvent = nullptr;
    HANDLE m_hNotifyThread = nullptr;
    std::atomic<bool> m_NotifyStop{false};
    D3DKMT_HANDLE m_hNotifyAdapter = 0;
    D3DKMT_HANDLE m_hNotifyDevice = 0;
    D3DKMT_HANDLE m_hNotifySync = 0;
    // CreateEvent 失败时保留 GetLastError 的取值：事件在 StartVmonPoll 建、失败原因在采样工作里报（EnsureVmonNotify）。
    uint32_t m_NotifyEventError = 0;
    // CreateThread 失败时保留 GetLastError 的取值，与 CreateEvent 的失败分开记：事件没建成与线程没起来是两回事，
    // 后续日志按各自的字段报原因，不把线程的失败说成 CreateEvent 的。
    uint32_t m_NotifyThreadError = 0;
    // 拆三个通知对象时每种调用最近一次写出过的失败状态（同一状态只写一次，见 ResetVmonNotify）。
    uint32_t m_NotifyResetLogged[3] = {};

    // 配置的代数与读失败记账。代数只在配置变化时加 1（init 那条算 0），日志第二行带它，
    // 开发板脚本凭它确认写入的配置已经生效。两个字段只在定时器线程与初始化里用。
    uint32_t m_CfgGen = 0;
    rkidd::ReadFailWatch m_CfgFail;

    // 虚拟显示器的模式（设备硬件键 Mode）。初始化时填一次，之后由定时器的配置对账改写：只在定时器线程写，
    // 每台显示器在创建时各存一份副本（模式与 EDID），模式回调只读副本，不和回调线程抢数据。
    rkidd::ModeConfig m_Mode;

    // 每槽一个 monitor 对象（儿童对象，IddCxMonitorDeparture 之后作废，下次到达时新建）。
    // 槽号即台号即连接器号；未报的槽为空。在适配器初始化、对账工作与 D0 退出（OnD0Exit 清空各槽）里改；
    // D0 退出先停定时器与对账工作再清槽，三处不重叠。
    std::atomic<IDDCX_MONITOR> m_hMonitors[rkidd::kSlotCount] = {};

    // 交出来、还要等它退出的取帧线程（HandOffProcessor）。持 m_HandOffLock 时不等线程、不写日志。
    std::mutex m_HandOffLock;
    std::vector<std::shared_ptr<SwapChainProcessor>> m_HandedOff;
};

#pragma endregion

#pragma region SwapChainProcessor（照 IddSampleDriver 的 SwapChainProcessor 写法删改）

class SwapChainProcessor
{
public:
    // 构造时不起线程。显示器上下文在 m_ThreadLock 下确认这台没在离开、装好之后才 Start，
    // 离开中的显示器收到的交换链因此不会有线程去碰。
    // pDevice：在这条交换链的渲染适配器（RenderLuid）上建的 D3D 设备。
    SwapChainProcessor(IDDCX_SWAPCHAIN hSwapChain, LUID RenderLuid, ID3D11Device* pDevice, HANDLE NewFrameEvent,
                       IndirectDeviceContext* pDeviceContext, uint32_t Slot)
        : m_hSwapChain(hSwapChain), m_RenderLuid(RenderLuid), m_Device(pDevice),
          m_Slot(Slot), m_hAvailableBufferEvent(NewFrameEvent), m_pDeviceContext(pDeviceContext)
    {
    }

    // 起取帧线程。CreateThread 失败时写原因并返回 false，调用方让派链回调回 ABANDON（交换链不归本驱动，不删）。
    bool Start()
    {
        m_hThread.Attach(CreateThread(nullptr, 0, RunThread, this, 0, nullptr));
        if (m_hThread.Get()) { return true; }
        IddLog("RUN not started: CreateThread failed err=%u slot=%u swapchain=%p", (unsigned)GetLastError(), (unsigned)m_Slot,
               m_hSwapChain);
        return false;
    }

    // 只发停止请求、不等线程退出。几台显示器一起离开时先对每台调它，再逐台等，各线程的退出同时进行。
    // 带上停止方。第一个停止方决定交换链由谁删（rkidd::ThreadDeletesSwapChain）。
    rkidd::StopBy RequestStop(rkidd::StopBy By) { return m_Stop.Request(By); }

    // 等线程退出。只在 rkidd::StopperWaits 允许等的地方调（UNASSIGN 回调、对账线程、设备上下文析构）。
    void Join() { if (m_hThread.Get()) { WaitForSingleObject(m_hThread.Get(), INFINITE); } }
    bool Exited() const { return !m_hThread.Get() || WaitForSingleObject(m_hThread.Get(), 0) == WAIT_OBJECT_0; }

    // 最后一个引用放掉时线程应已退出（交出来的线程由设备上下文等）。这里的停止与等待是最后一道保护：
    // 停止方记为清理，线程不再碰交换链。
    ~SwapChainProcessor()
    {
        (void)RequestStop(rkidd::StopBy::Cleanup);
        Join();
    }

private:
    static DWORD CALLBACK RunThread(LPVOID Argument) { reinterpret_cast<SwapChainProcessor*>(Argument)->Run(); return 0; }

    void Run();
    void RunCore();

    IDDCX_SWAPCHAIN m_hSwapChain;
    LUID m_RenderLuid;               // 这条交换链的 RenderAdapterLuid（退出时报给设备上下文）
    HRESULT m_hrExit = S_OK;         // RunCore 出错退出时的 hr（DXGI_ERROR_DEVICE_REMOVED = 渲染适配器被移除）
    ComPtr<ID3D11Device> m_Device;
    bool m_bReachedFrames = false;   // RunCore 拿到过帧（失败预算与看门狗都看它）
    bool m_bTerminated = false;      // 因停止请求（UNASSIGN / 新 ASSIGN / 显示器离开 / 析构）退出，不记失败
    rkidd::ThreadStop m_Stop;        // 手动复位的停止事件（自动复位事件会被先等到的一方消耗）
    uint32_t m_Slot;                 // 台号，只用于日志
    HANDLE m_hAvailableBufferEvent;
    WrlThread::Thread m_hThread;
    IndirectDeviceContext* m_pDeviceContext;
};

void SwapChainProcessor::Run()
{
    DWORD AvTask = 0;
    HANDLE AvTaskHandle = AvSetMmThreadCharacteristicsW(L"Distribution", &AvTask);
    const DWORD tid = GetCurrentThreadId();
    IddLog("RUN enter tid=%u slot=%u", tid, (unsigned)m_Slot);
    const ULONGLONG t0 = GetTickCount64();
    RunCore();
    // 在这里与停止方裁决交换链由谁删（rkidd::SwapChainClaim），之后结果不变。失败计数只记真失败
    // （rkidd::ClassifySwapChainExit）。线程自己出错退出时停止请求可能已经发出（开发板实测：UNASSIGN 与 SetDevice 回
    // 0x887a0026 相隔 0～2 ms），这时按收场处理。设备移除原因区分"系统收回交换链"（设备完好）与"渲染设备坏了"。
    const rkidd::StopBy stoppedBy = m_Stop.Settle();
    m_bTerminated = m_bTerminated || stoppedBy != rkidd::StopBy::None;
    const HRESULT deviceReason = m_Device ? m_Device->GetDeviceRemovedReason() : S_OK;
    const auto action = rkidd::ClassifySwapChainExit((uint32_t)m_hrExit, (uint32_t)deviceReason, m_bTerminated, m_bReachedFrames,
                                                    GetTickCount64() - t0);
    uint32_t failures = 0;
    {
        std::lock_guard<std::mutex> lock(m_pDeviceContext->m_PolicyLock);
        m_pDeviceContext->m_Recovery.OnExit(LuidKey(m_RenderLuid), action);
        failures = m_pDeviceContext->m_Recovery.failures.failures;
    }
    IddLog("SWAPCHAIN_RESULT tid=%u hr=0x%08x device_reason=0x%08x stopped=%d had_frames=%d budget=%s failures=%u",
           tid, (unsigned)m_hrExit, (unsigned)deviceReason, (int)m_bTerminated, (int)m_bReachedFrames,
           action == rkidd::FailureAction::Count ? "count" : (action == rkidd::FailureAction::Reset ? "reset" : "ignore"),
           (unsigned)failures);
    // 只有自己出错退出（没有停止方）或停止方是 UNASSIGN（回调在等本线程）时句柄还归本驱动，
    // 删掉让系统重派（IddSampleDriver Run() 同法）。新 ASSIGN、显示器离开、清理回调让线程停下时，交换链由 IddCx
    // 回收：再删就是删已释放、或已被别的显示器新派的交换链重用的句柄（开发板 -Count 1 的停止响应与访问违例）。
    if (m_hSwapChain && rkidd::ThreadDeletesSwapChain(stoppedBy))
    {
        IddLog("WDF_DELETE before tid=%u swapchain=%p slot=%u stopped_by=%s", tid, m_hSwapChain, (unsigned)m_Slot,
               rkidd::StopByName(stoppedBy));
        WdfObjectDelete((WDFOBJECT)m_hSwapChain);
        IddLog("WDF_DELETE after tid=%u", tid);
    }
    else
    {
        IddLog("WDF_DELETE skipped tid=%u swapchain=%p slot=%u stopped_by=%s: IddCx reclaims it", tid, m_hSwapChain,
               (unsigned)m_Slot, rkidd::StopByName(stoppedBy));
    }
    m_hSwapChain = nullptr;
    // 交换链已交还，立刻放掉本线程的 D3D 设备，不再拿着（可能已被移除的）GPU 实例上的设备等到下一次
    // ASSIGN（learn "EvtIddCxMonitorAssignSwapChain Error Handling"：出过 DirectX 错的设备要销毁、重建）。
    // 只有本线程用这个成员；析构函数等本线程退出后才销毁成员，这里先放不冲突。
    m_Device.Reset();
    m_pDeviceContext->OnSwapChainEnded(m_bTerminated, m_bReachedFrames, m_hrExit, m_RenderLuid);
    if (AvTaskHandle) { AvRevertMmThreadCharacteristics(AvTaskHandle); }
    IddLog("RUN exit tid=%u", tid);
}

void SwapChainProcessor::RunCore()
{
    const DWORD tid = GetCurrentThreadId();
    IddLog("RUN_CORE enter tid=%u", tid);
    // ASSIGN 刚返回系统就 UNASSIGN 时（开发板相隔 1～3 ms），不再对已收回的交换链 SetDevice。
    if (m_Stop.Requested())
    {
        m_bTerminated = true;
        IddLog("THREAD_EXIT stop requested before SetDevice tid=%u", tid);
        return;
    }

    ComPtr<IDXGIDevice> DxgiDevice;
    HRESULT hr = m_Device.As(&DxgiDevice);
    if (FAILED(hr))
    {
        m_hrExit = hr;
        IddLog("SET_DEVICE QI IDXGIDevice failed 0x%08x", (unsigned)hr);
        IddLog("RUN_CORE exit tid=%u reached_frames=%d terminated=%d frames=0", tid, (int)m_bReachedFrames, (int)m_bTerminated);
        return;
    }

    IDARG_IN_SWAPCHAINSETDEVICE SetDevice = {};
    SetDevice.pDevice = DxgiDevice.Get();
    hr = IddCxSwapChainSetDevice(m_hSwapChain, &SetDevice);
    IddLog("SET_DEVICE render-adapter-device hr=0x%08x", (unsigned)hr);
    if (FAILED(hr))
    {
        m_hrExit = hr;
        IddLog("RUN_CORE exit tid=%u reached_frames=%d terminated=%d frames=0", tid, (int)m_bReachedFrames, (int)m_bTerminated);
        return;
    }

    // 取帧方式：缺省走表面路径 IddCxSwapChainReleaseAndAcquireBuffer（样例写法；learn
    // IddCxSwapChainInSystemMemory 页：缓冲在系统内存时两种取帧都可用）。系统内存帧只在软件键
    // UseSystemBuffer=1 时试：开发板 00:02 对照组（WARP、IN_SYSTEM_MEMORY=1）首次调用即回 0xd000000d
    // (HRESULT_FROM_NT(STATUS_INVALID_PARAMETER))，原因没查到。查询须在 SetDevice 之后（IddCx.h），
    // 同一交换链只能用一种取帧调用，换变体 IddCx 会 bugcheck UMDF 进程（learn iddcx1.6-updates），
    // 所以系统内存失败时不在本链改走表面路径，而是记 m_bSysmemBroken、退出本链，下一条链走表面路径。
    // IddCxSwapChainInSystemMemory 是 IddCx 1.5 起的函数，本驱动的最低版本是 1.4。照 IddCx.h 内联包装的写法先用
    // IDD_IS_FUNCTION_AVAILABLE 判断：不可用时包装函数会调 WdfDriverErrorReportApiMissing，而不是跳过。不可用时
    // 按"缓冲不在系统内存"走表面路径，写一行原因。系统内存帧（IddCxSwapChainReleaseAndAcquireSystemBuffer）同为 1.5 起，
    // 只在本查询回"在系统内存"时才用，因此同受这一判断约束。
    BOOL bInSystemMemory = FALSE;
    if (IDD_IS_FUNCTION_AVAILABLE(IddCxSwapChainInSystemMemory))
    {
        hr = IddCxSwapChainInSystemMemory(m_hSwapChain, &bInSystemMemory);
    }
    else
    {
        hr = HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
        IddLog("IN_SYSTEM_MEMORY not queried: IddCxSwapChainInSystemMemory is not available in this IddCx version "
               "(IddCx 1.5+ API; the driver minimum is 1.4); using IddCxSwapChainReleaseAndAcquireBuffer");
    }
    IddLog("IN_SYSTEM_MEMORY hr=0x%08x value=%d (0=DXGI surface path, 1=system-memory frame)", (unsigned)hr, (int)bInSystemMemory);

    const bool bSys = SUCCEEDED(hr) && bInSystemMemory && m_pDeviceContext->m_bUseSystemBuffer && !m_pDeviceContext->m_bSysmemBroken;
    const char* const api = bSys ? "IddCxSwapChainReleaseAndAcquireSystemBuffer" : "IddCxSwapChainReleaseAndAcquireBuffer";
    const unsigned outSize = bSys ? (unsigned)sizeof(IDARG_OUT_RELEASEANDACQUIRESYSTEMBUFFER) : (unsigned)sizeof(IDARG_OUT_RELEASEANDACQUIREBUFFER);
    IddLog("ACQUIRE_PATH api=%s out_size=%u (in_system_memory=%d use_system_buffer=%d sysmem_broken=%d)", api, outSize,
           (int)bInSystemMemory, (int)m_pDeviceContext->m_bUseSystemBuffer, (int)m_pDeviceContext->m_bSysmemBroken);
    UINT64 frames = 0;
    bool bLoggedFirstCall = false;
    // 跨宿主计数：在本 GPU 上、首次取帧之前先记一次（每个宿主一次），取到首帧再清。先记后清：宿主在任何时刻被结束都已计上。
    // 按本链自己的渲染适配器判，并在锁内读：4 台时别台的派链回调随时会改设备上下文里的记录。
    bool bOnOurs = false;
    bool bArmed = false;
    uint32_t hostsWithoutFrame = 0;
    {
        std::lock_guard<std::mutex> lock(m_pDeviceContext->m_PolicyLock);
        bOnOurs = m_pDeviceContext->m_bOurFound && LuidEq(m_RenderLuid, m_pDeviceContext->m_OurLuid);
        if (bOnOurs) { bArmed = m_pDeviceContext->m_Recovery.ArmHost(LuidKey(m_RenderLuid)); }
        hostsWithoutFrame = m_pDeviceContext->m_Recovery.record.hostsWithoutFrame;
    }
    if (bArmed)
    {
        m_pDeviceContext->PersistHostRecord();
        char flu[23];
        LuidToStr(m_RenderLuid, flu);
        IddLog("BUDGET_ARM render-adapter %s: consecutive_hosts_without_frame=%u (counted before the first acquire, cleared on "
               "the first frame; %u starts the next host on WARP)", flu, (unsigned)hostsWithoutFrame, (unsigned)rkidd::kHostBudgetN);
    }
    {
        // 首次取帧前先等一次"下一帧就绪"事件（头文件 IddCx.h：只在事件置位后调就不该回 E_PENDING）；
        // 样例是直接调，这里最多等 100 ms，超时照样调，不改语义。
        DWORD w = m_Stop.WaitForFrame(m_hAvailableBufferEvent, 100);
        // 等待结果的编号：0 = 帧就绪、1 = 停止；ThreadStop 把停止事件放在等待表第一位。
        const unsigned shown = (w == WAIT_OBJECT_0) ? 1u : ((w == WAIT_OBJECT_0 + 1) ? 0u : (unsigned)w);
        IddLog("FIRST_WAIT result=%u (0=frame ready, 1=terminate, 258=timeout)", shown);
        if (w == WAIT_OBJECT_0)
        {
            m_bTerminated = true;
            IddLog("THREAD_EXIT terminate before first acquire");
            IddLog("RUN_CORE exit tid=%u reached_frames=%d terminated=%d frames=0", tid, (int)m_bReachedFrames, (int)m_bTerminated);
            return;
        }
    }
    for (;;)
    {
        // 连续有帧时取帧一直成功、不进下面的等待，停止请求要在每轮开头看一次，否则显示器离开时
        // join 要等到画面静止。
        if (m_Stop.Requested())
        {
            m_bTerminated = true;
            IddLog("THREAD_EXIT terminate frames=%llu", (unsigned long long)frames);
            break;
        }
        if (bSys)
        {
            IDARG_OUT_RELEASEANDACQUIRESYSTEMBUFFER Buffer = {};
            hr = IddCxSwapChainReleaseAndAcquireSystemBuffer(m_hSwapChain, &Buffer);
            if (SUCCEEDED(hr))
            {
                frames++;
                if (frames == 1 && Buffer.pBufferInfo)
                {
                    IddLog("SYSBUF info size=%u %ux%u pitch=%u fmt=%u", Buffer.pBufferInfo->Size, Buffer.pBufferInfo->Width,
                           Buffer.pBufferInfo->Height, Buffer.pBufferInfo->Pitch, (unsigned)Buffer.pBufferInfo->Format);
                }
            }
        }
        else
        {
            IDARG_OUT_RELEASEANDACQUIREBUFFER Buffer = {};
            hr = IddCxSwapChainReleaseAndAcquireBuffer(m_hSwapChain, &Buffer);
            if (SUCCEEDED(hr))
            {
                // 帧拿到就交还：放掉表面引用（忘了放会漏表面，IddSampleDriver 注释）
                ComPtr<IDXGIResource> AcquiredBuffer;
                AcquiredBuffer.Attach(Buffer.MetaData.pSurface);
                frames++;
                if (frames == 1)
                {
                    D3D11_TEXTURE2D_DESC td = {};
                    ComPtr<ID3D11Texture2D> tex;
                    if (AcquiredBuffer && SUCCEEDED(AcquiredBuffer.As(&tex))) { tex->GetDesc(&td); }
                    IddLog("SURFACE meta_size=%u frame#=%u dirty=%u %ux%u fmt=%u", Buffer.MetaData.Size, Buffer.MetaData.PresentationFrameNumber,
                           Buffer.MetaData.DirtyRectCount, td.Width, td.Height, (unsigned)td.Format);
                }
                AcquiredBuffer.Reset();
            }
        }
        if (!bLoggedFirstCall)
        {
            bLoggedFirstCall = true;
            IddLog("ACQUIRE first api=%s out_size=%u hr=0x%08x", api, outSize, (unsigned)hr);
        }

        if (hr == E_PENDING)
        {
            DWORD WaitResult = m_Stop.WaitForFrame(m_hAvailableBufferEvent, 16);
            if (WaitResult == WAIT_OBJECT_0) { m_bTerminated = true; IddLog("THREAD_EXIT terminate frames=%llu", (unsigned long long)frames); break; }
            if (WaitResult == WAIT_OBJECT_0 + 1 || WaitResult == WAIT_TIMEOUT) { continue; }
            m_hrExit = HRESULT_FROM_WIN32(GetLastError());
            IddLog("THREAD_EXIT wait failed %u frames=%llu", (unsigned)WaitResult, (unsigned long long)frames);
            break;
        }
        if (SUCCEEDED(hr))
        {
            if (frames == 1)
            {
                m_bReachedFrames = true;   // Run() 据此（加上活过 10 s）判这条链健康
                IddLog("FIRST_FRAME mode=%s tid=%u slot=%u", bSys ? "sysmem" : "dxgi", tid, (unsigned)m_Slot);   // 台号：开发板按台核对首帧
                m_pDeviceContext->OnFirstFrame(m_Slot, bOnOurs);   // 看门狗停止计时、这台的连续放弃清零、本 GPU 上取到帧时跨宿主计数清零
            }
            // 不调这个桌面不更新，而且必须先于下一次 ReleaseAndAcquire（IddCx.h 中的注释）
            hr = IddCxSwapChainFinishedProcessingFrame(m_hSwapChain);
            if (FAILED(hr)) { m_hrExit = hr; IddLog("THREAD_EXIT FinishedProcessingFrame hr=0x%08x frames=%llu", (unsigned)hr, (unsigned long long)frames); break; }
            if (frames % 600 == 0) { IddLog("FRAMES mode=%s total=%llu (~10s @60Hz)", bSys ? "sysmem" : "dxgi", (unsigned long long)frames); }
            continue;
        }
        // 0x887a0026 = DXGI_ERROR_ACCESS_LOST（模式切换等，正常）；0xd000000d = HRESULT_FROM_NT(STATUS_INVALID_PARAMETER)
        m_hrExit = hr;
        IddLog("THREAD_EXIT acquire failed api=%s out_size=%u hr=0x%08x frames=%llu", api, outSize, (unsigned)hr, (unsigned long long)frames);
        if (bSys && frames == 0)
        {
            InterlockedExchange(&m_pDeviceContext->m_bSysmemBroken, 1);
            IddLog("SYSBUF broken: later swapchains use IddCxSwapChainReleaseAndAcquireBuffer");
        }
        if (bOnOurs && frames == 0)
        {
            // 跨宿主计数已在进循环前记过，这里不再写文件，只留一行
            IddLog("BUDGET_PENDING frames=0 on our render adapter: the cross-host count stands");
        }
        break;
    }
    IddLog("RUN_CORE exit tid=%u reached_frames=%d terminated=%d frames=%llu",
           tid, (int)m_bReachedFrames, (int)m_bTerminated, (unsigned long long)frames);
}

#pragma endregion

#pragma region monitor context

// 放在 SwapChainProcessor 完整定义之后：等线程、交接线程要完整类型
class IndirectMonitorContext
{
public:
    // 每台存自己的台号与副本（模式、EDID）。创建之后不再改，模式回调与交换链线程只读。
    IndirectMonitorContext(_In_ IDDCX_MONITOR Monitor, _In_ IndirectDeviceContext* pDeviceContext, _In_ uint32_t Slot,
                           _In_ const rkidd::ModeConfig& Mode, _In_ const uint8_t* Edid)
        : m_Monitor(Monitor), m_pDeviceContext(pDeviceContext), m_Slot(Slot), m_Mode(Mode)
    {
        std::memcpy(m_Edid, Edid, rkidd::kEdidSize);
    }
    // 在显示器对象的清理回调里析构，也就是在 IddCxMonitorDeparture 或设备拆除里：不等线程（rkidd::StopperWaits）。
    // 写一行：这台、当时还有没有取帧线程、设备处在 D0 退出的哪一步，作为"清理与 D0 退出的先后"的直接证据。
    ~IndirectMonitorContext()
    {
        bool hadThread = false;
        {
            std::lock_guard<std::mutex> lock(m_ThreadLock);
            hadThread = m_ProcessingThread != nullptr;
        }
        IddLog("MONITOR_CLEANUP slot=%u processing_thread=%d d0=%s (monitor object cleanup callback)", (unsigned)m_Slot,
               (int)hadThread, IndirectDeviceContext::D0StateName(m_pDeviceContext->m_D0State.load()));
        StopAndHandOff(rkidd::StopBy::Cleanup);
    }

    NTSTATUS AssignSwapChain(IDDCX_SWAPCHAIN SwapChain, LUID RenderAdapter, HANDLE NewFrameEvent);
    void UnassignSwapChain();
    // 本驱动决定让这台离开。此后的 ASSIGN 不起线程；当前线程收到停止请求（停止方 Depart），这里不等。
    // 几台一起离开时先对每台调一遍，各线程的退出同时进行。
    void Retire();
    // 调 IddCxMonitorDeparture 之前等这台的线程退出。线程不删交换链，交换链由 IddCxMonitorDeparture 回收。
    void StopForDeparture();
    // 模式回调（GetDefaultModes / QueryModes）经它取这台自己的模式副本
    const rkidd::ModeConfig& Mode() const { return m_Mode; }
    IndirectDeviceContext* Device() const { return m_pDeviceContext; }
    uint32_t Slot() const { return m_Slot; }

private:
    bool IsRetired();
    // 让当前线程停下并等它退出，只在 rkidd::StopperWaits(By) 为真时用。等的时候线程仍挂在 m_ProcessingThread 上，
    // 另一个停止方（例如离开途中系统发来的 UNASSIGN）同样找得到它、同样等它删完交换链再返回。
    void StopAndWait(rkidd::StopBy By);
    // 取走当前线程、发停止请求、交给设备上下文，不等。rkidd::StopperWaits(By) 为假时用（ASSIGN、清理回调）。
    void StopAndHandOff(rkidd::StopBy By);
    // 装上新线程并启动。这台已在离开时不装、不启动，返回 Retired；线程无法启动时不留它，返回 StartFailed。
    enum class Install { Started, Retired, StartFailed };
    Install InstallProcessor(std::shared_ptr<SwapChainProcessor> Processor);

    IDDCX_MONITOR m_Monitor;
    IndirectDeviceContext* m_pDeviceContext;
    uint32_t m_Slot;                          // 台号 = 连接器号 = ContainerId 的末字节减 0x50
    rkidd::ModeConfig m_Mode;                 // 这台创建时的模式
    uint8_t m_Edid[rkidd::kEdidSize] = {};    // 这台创建时的 EDID（含自己的序列号与名字）
    // 处理线程的安装、停止与等待来自 ASSIGN / UNASSIGN 回调、对账线程、D0 退出和析构。m_ThreadLock 保护下面两个字段；
    // 把线程交给设备上下文时，取走与登记（HandOffLocked）也在这把锁内完成。等线程在锁外做。
    // 共享指针让几个停止方能同时等同一条线程。
    std::mutex m_ThreadLock;
    std::shared_ptr<SwapChainProcessor> m_ProcessingThread;
    bool m_bRetired = false;                  // 已决定离开，之后的 ASSIGN 不起线程
};

inline bool IndirectMonitorContext::IsRetired()
{
    std::lock_guard<std::mutex> lock(m_ThreadLock);
    return m_bRetired;
}

inline void IndirectMonitorContext::Retire()
{
    std::shared_ptr<SwapChainProcessor> Processor;
    {
        std::lock_guard<std::mutex> lock(m_ThreadLock);
        m_bRetired = true;
        Processor = m_ProcessingThread;
    }
    if (!Processor) { return; }
    const rkidd::StopBy first = Processor->RequestStop(rkidd::StopBy::Depart);
    IddLog("THREAD_STOP slot=%u by=depart first=%s wait=0 (all departing monitors are asked first)", (unsigned)m_Slot,
           rkidd::StopByName(first));
}

inline void IndirectMonitorContext::StopForDeparture()
{
    {
        std::lock_guard<std::mutex> lock(m_ThreadLock);
        m_bRetired = true;
    }
    StopAndWait(rkidd::StopBy::Depart);
}

inline void IndirectMonitorContext::StopAndWait(rkidd::StopBy By)
{
    std::shared_ptr<SwapChainProcessor> Processor;
    {
        std::lock_guard<std::mutex> lock(m_ThreadLock);
        Processor = m_ProcessingThread;
    }
    if (!Processor) { return; }
    const rkidd::StopBy first = Processor->RequestStop(By);
    Processor->Join();
    {
        std::lock_guard<std::mutex> lock(m_ThreadLock);
        if (m_ProcessingThread == Processor) { m_ProcessingThread.reset(); }
    }
    IddLog("THREAD_STOP slot=%u by=%s first=%s wait=1 (thread exited)", (unsigned)m_Slot, rkidd::StopByName(By),
           rkidd::StopByName(first));
}

inline void IndirectMonitorContext::StopAndHandOff(rkidd::StopBy By)
{
    IndirectDeviceContext::HandOff h;
    {
        std::lock_guard<std::mutex> lock(m_ThreadLock);
        std::shared_ptr<SwapChainProcessor> Processor = std::move(m_ProcessingThread);
        if (!Processor) { return; }
        (void)Processor->RequestStop(By);   // 只置停止事件，不等
        h = m_pDeviceContext->HandOffLocked(std::move(Processor));
    }
    IndirectDeviceContext::LogHandOff(h, m_Slot, By);
}

inline IndirectMonitorContext::Install IndirectMonitorContext::InstallProcessor(std::shared_ptr<SwapChainProcessor> Processor)
{
    IndirectDeviceContext::HandOff h;
    Install result = Install::Started;
    {
        std::lock_guard<std::mutex> lock(m_ThreadLock);
        if (!rkidd::AcceptSwapChain(m_bRetired)) { return Install::Retired; }
        std::shared_ptr<SwapChainProcessor> Old = std::move(m_ProcessingThread);   // 正常为空：ASSIGN 开头已经交出去
        if (Old)
        {
            (void)Old->RequestStop(rkidd::StopBy::Reassign);
            h = m_pDeviceContext->HandOffLocked(std::move(Old));
        }
        if (Processor->Start()) { m_ProcessingThread = Processor; }
        else { result = Install::StartFailed; }
    }
    IndirectDeviceContext::LogHandOff(h, m_Slot, rkidd::StopBy::Reassign);
    return result;
}

IndirectDeviceContext::HandOff IndirectDeviceContext::HandOffLocked(std::shared_ptr<SwapChainProcessor> Processor)
{
    HandOff h;
    if (!Processor) { return h; }
    h.any = true;
    h.exited = Processor->Exited();
    std::lock_guard<std::mutex> lock(m_HandOffLock);
    for (size_t i = 0; i < m_HandedOff.size();)
    {
        if (m_HandedOff[i]->Exited())
        {
            h.released.push_back(std::move(m_HandedOff[i]));
            m_HandedOff.erase(m_HandedOff.begin() + (ptrdiff_t)i);
        }
        else { i++; }
    }
    if (h.exited) { h.released.push_back(std::move(Processor)); }
    else { m_HandedOff.push_back(std::move(Processor)); }
    h.pending = m_HandedOff.size();
    return h;
}

void IndirectDeviceContext::LogHandOff(const HandOff& H, uint32_t Slot, rkidd::StopBy By)
{
    if (!H.any) { return; }
    IddLog("THREAD_HANDOFF slot=%u by=%s exited=%d: not waited inside the IddCx callback; released=%u pending=%u "
           "(pending threads are waited for at D0 exit, or at device cleanup without a D0 exit)", (unsigned)Slot,
           rkidd::StopByName(By), (int)H.exited, (unsigned)H.released.size(), (unsigned)H.pending);
}

// 交出来的取帧线程退出路径会用本对象（OnSwapChainEnded、m_PolicyLock），析构前等它们退出。
// D0 退出已经停过这些；这里是最后一道保护（设备未经 D0 退出就被清理时）。
IndirectDeviceContext::~IndirectDeviceContext()
{
    StopVmonPoll();
    StopWatchdog();
    const size_t n = JoinHandedOff();
    if (n != 0) { IddLog("THREAD_HANDOFF device cleanup: waited for %u handed-off threads", (unsigned)n); }
}

size_t IndirectDeviceContext::JoinHandedOff()
{
    std::vector<std::shared_ptr<SwapChainProcessor>> handedOff;
    {
        std::lock_guard<std::mutex> lock(m_HandOffLock);
        handedOff.swap(m_HandedOff);
    }
    for (auto& Processor : handedOff) { Processor->Join(); }
    return handedOff.size();
}

#pragma endregion

WDF_DECLARE_CONTEXT_TYPE(DeviceContextWrapper);
WDF_DECLARE_CONTEXT_TYPE(MonitorContextWrapper);

inline void DeviceContextWrapper::Cleanup() { delete pContext; pContext = nullptr; }
inline void MonitorContextWrapper::Cleanup() { delete pContext; pContext = nullptr; }

extern "C" BOOL WINAPI DllMain(_In_ HINSTANCE hInstance, _In_ UINT dwReason, _In_opt_ LPVOID lpReserved)
{
    UNREFERENCED_PARAMETER(hInstance);
    // 不调 DisableThreadLibraryCalls（本 DLL 静态链 CRT：cl 行没有 /MD，缺省 /MT；learn 该 API 页说静态 CRT
    // 的 DLL 不要调）；卸载时摘掉 VEH，否则宿主不退而 DLL 被卸时处理函数悬空。进程退出（lpReserved 非空）不必摘。
    if (dwReason == DLL_PROCESS_ATTACH)
    {
        s_hVeh = AddVectoredExceptionHandler(1, IddVectoredExceptionHandler);
    }
    else if (dwReason == DLL_PROCESS_DETACH && lpReserved == nullptr && s_hVeh)
    {
        RemoveVectoredExceptionHandler(s_hVeh);
        s_hVeh = nullptr;
    }
    return TRUE;
}

_Use_decl_annotations_
extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT pDriverObject, PUNICODE_STRING pRegistryPath)
{
    IddLog("ENTRY rk3588idd (IddCx target 1.10, minimum required 1.4; built from idd\\rk3588idd.cpp)");
    WDF_DRIVER_CONFIG Config;
    WDF_DRIVER_CONFIG_INIT(&Config, IddDeviceAdd);
    NTSTATUS Status = WdfDriverCreate(pDriverObject, pRegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &Config, WDF_NO_HANDLE);
    if (!NT_SUCCESS(Status)) { IddLog("ENTRY WdfDriverCreate failed 0x%08x", (unsigned)Status); }
    return Status;
}

_Use_decl_annotations_
NTSTATUS IddDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT pDeviceInit)
{
    UNREFERENCED_PARAMETER(Driver);
    IddLog("DEVICE_ADD");

    WDF_PNPPOWER_EVENT_CALLBACKS PnpPowerCallbacks;
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&PnpPowerCallbacks);
    PnpPowerCallbacks.EvtDeviceD0Entry = IddDeviceD0Entry;
    PnpPowerCallbacks.EvtDeviceD0Exit = IddDeviceD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(pDeviceInit, &PnpPowerCallbacks);

    IDD_CX_CLIENT_CONFIG IddConfig;
    IDD_CX_CLIENT_CONFIG_INIT(&IddConfig);
    IddConfig.EvtIddCxAdapterInitFinished = IddAdapterInitFinished;
    IddConfig.EvtIddCxParseMonitorDescription = IddParseMonitorDescription;
    IddConfig.EvtIddCxMonitorGetDefaultDescriptionModes = IddMonitorGetDefaultModes;
    IddConfig.EvtIddCxMonitorQueryTargetModes = IddMonitorQueryModes;
    IddConfig.EvtIddCxAdapterCommitModes = IddAdapterCommitModes;
    IddConfig.EvtIddCxMonitorAssignSwapChain = IddMonitorAssignSwapChain;
    IddConfig.EvtIddCxMonitorUnassignSwapChain = IddMonitorUnassignSwapChain;

    NTSTATUS Status = IddCxDeviceInitConfig(pDeviceInit, &IddConfig);
    if (!NT_SUCCESS(Status)) { IddLog("DEVICE_ADD IddCxDeviceInitConfig failed 0x%08x", (unsigned)Status); return Status; }

    WDF_OBJECT_ATTRIBUTES Attr;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attr, DeviceContextWrapper);
    Attr.EvtCleanupCallback = [](WDFOBJECT Object)
    {
        auto* pWrapper = WdfObjectGet_DeviceContextWrapper(Object);
        if (pWrapper) { pWrapper->Cleanup(); }
    };

    WDFDEVICE Device = nullptr;
    Status = WdfDeviceCreate(&pDeviceInit, &Attr, &Device);
    if (!NT_SUCCESS(Status)) { IddLog("DEVICE_ADD WdfDeviceCreate failed 0x%08x", (unsigned)Status); return Status; }

    Status = IddCxDeviceInitialize(Device);
    if (!NT_SUCCESS(Status)) { IddLog("DEVICE_ADD IddCxDeviceInitialize failed 0x%08x", (unsigned)Status); return Status; }

    WdfObjectGet_DeviceContextWrapper(Device)->pContext = new IndirectDeviceContext(Device);
    return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS IddDeviceD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE PreviousState)
{
    UNREFERENCED_PARAMETER(PreviousState);
    IddLog("D0_ENTRY");
    IndirectDeviceContext* const pContext = WdfObjectGet_DeviceContextWrapper(Device)->pContext;
    pContext->m_D0State.store((int)IndirectDeviceContext::D0State::InD0);
    pContext->InitAdapter();
    return STATUS_SUCCESS;
}

// EVT_WDF_DEVICE_D0_EXIT（wdfdevice.h，PASSIVE_LEVEL）。设备停用、移除（TargetState = WdfPowerDeviceD3Final）、
// 睡眠时都经过这里，早于设备对象的清理回调。
_Use_decl_annotations_
NTSTATUS IddDeviceD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE TargetState)
{
    WdfObjectGet_DeviceContextWrapper(Device)->pContext->OnD0Exit(TargetState);
    return STATUS_SUCCESS;
}

#pragma region IndirectDeviceContext impl

void IndirectDeviceContext::InitAdapter()
{
    IDDCX_ADAPTER_CAPS AdapterCaps = {};
    AdapterCaps.Size = sizeof(AdapterCaps);
    AdapterCaps.MaxMonitorsSupported = rkidd::kSlotCount;   // 固定报 4，台数由 Count 决定报几台
    AdapterCaps.EndPointDiagnostics.Size = sizeof(AdapterCaps.EndPointDiagnostics);
    AdapterCaps.EndPointDiagnostics.GammaSupport = IDDCX_FEATURE_IMPLEMENTATION_NONE;
    AdapterCaps.EndPointDiagnostics.TransmissionType = IDDCX_TRANSMISSION_TYPE_WIRED_OTHER;
    AdapterCaps.EndPointDiagnostics.pEndPointFriendlyName = L"RK3588 Virtual Monitor";
    AdapterCaps.EndPointDiagnostics.pEndPointManufacturerName = L"ROCK5T local";
    AdapterCaps.EndPointDiagnostics.pEndPointModelName = L"rk3588idd";
    IDDCX_ENDPOINT_VERSION Version = {};
    Version.Size = sizeof(Version);
    Version.MajorVer = 1;
    AdapterCaps.EndPointDiagnostics.pFirmwareVersion = &Version;
    AdapterCaps.EndPointDiagnostics.pHardwareVersion = &Version;

    WDF_OBJECT_ATTRIBUTES Attr;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attr, DeviceContextWrapper);

    IDARG_IN_ADAPTER_INIT AdapterInit = {};
    AdapterInit.WdfDevice = m_WdfDevice;
    AdapterInit.pCaps = &AdapterCaps;
    AdapterInit.ObjectAttributes = &Attr;

    // 适配器初始化是异步的，完成时 IddCx 调 IddAdapterInitFinished，它从适配器对象的上下文取 this。
    // 因此调用返回后先存句柄与上下文、再写日志（写日志要开文件，耗时不定），次序与微软 IddSampleDriver 相同。
    IDARG_OUT_ADAPTER_INIT AdapterInitOut = {};
    NTSTATUS Status = IddCxAdapterInitAsync(&AdapterInit, &AdapterInitOut);
    if (NT_SUCCESS(Status))
    {
        m_Adapter = AdapterInitOut.AdapterObject;
        WdfObjectGet_DeviceContextWrapper(AdapterInitOut.AdapterObject)->pContext = this;
    }
    IddLog("ADAPTER_INIT_ASYNC 0x%08x", (unsigned)Status);
    if (NT_SUCCESS(Status))
    {
        // 上限固定报 4，实际报几台由 Count 决定；写进日志便于与旧包对照
        IddLog("ADAPTER_CAPS MaxMonitorsSupported=%u slots=%u", (unsigned)AdapterCaps.MaxMonitorsSupported,
               (unsigned)rkidd::kSlotCount);
    }
}

void IndirectDeviceContext::FinishInit()
{
    // Presence 0 在适配器初始化完成后就按 Count 报一组；Presence 1（缺省）
    // 等第一次轮询，由连接掩码决定整组去留。
    if (m_Vmon.OnAdapterReady() == rkidd::VmonAction::Arrive)
    {
        IddLog("VMON arrival (presence=0: reported without reading the connected mask)");
        // 这里运行在 IddAdapterInitFinished 的线程上：D0 退出若在这时开始，退出闸同样起作用，剩下的步留给清槽。
        (void)ApplySlotPlan(true, false);
    }
    // 初始化完成时的配置是第 0 代。脚本凭这一行确认驱动已经按这份配置报过。
    LogConfigApplied(0);
    StartWatchdog();
    // 定时器在两种 Presence 下都起。每 2 秒先读配置再对账；Presence 1 再加上 0xE03 检测。
    // D0 退出时两者都已停下，D0 再进入后在这里重新启动。
    StartVmonPoll();
}

// 写法照 IddSampleDriver：每次 D0Entry 重新 InitAdapter，每次 InitFinished 重新报显示器。IddCx 在 D0 退出再进入时
// 是否保留旧的适配器与显示器，未查到文档；所以这里只清本驱动的槽位与状态，不对旧句柄调 IddCx（不调
// IddCxMonitorDeparture）。显示器对象此时仍有效 [推断：iddcx-objects.md 写适配器在 UMDF 设备停止之前有效，
// 显示器是适配器的子对象；D0 退出早于设备停止]，只用 WDF 取它的上下文。
void IndirectDeviceContext::OnD0Exit(WDF_POWER_DEVICE_STATE TargetState)
{
    m_D0State.store((int)D0State::Exiting);
    // 离开 D0 即本适配器的显示路径不再活动。先在看门狗的计时状态里记下，再停看门狗：此后取帧线程因交换链随适配器被收回
    // 而出错退出（开发板实测这些线程在 D0 退出开始前后几毫秒内自行退出，停止方为空），不开始停滞计时，也不写 WATCHDOG armed。
    {
        std::lock_guard<std::mutex> lock(m_PolicyLock);
        (void)m_Stall.OnCommitModes(false, GetTickCount64());
    }
    // 先停定时器与对账工作：此后没有别的线程改槽位、调 IddCxMonitorCreate / Departure。不等就会与下面的清槽并发。
    // 对账与采样见到本函数第一行置的 D0 状态就不再开始新的 IddCx 显示器调用与 D3DKMT 往返，这里最多等它们
    // 正在进行的一步。等待本身不设超时：超时之后只能带着仍在运行的线程与工作返回，没有参考说明这样安全，
    // 官方样例同样无限等待（理由与各项的上界见 docs/virtual-display/driver/monitors/design.md 的"设备离开 D0 与再进入"）。
    // 等待前后各写一行，卡住时开发板日志能看出停在这里、当时哪项工作在运行。
    bool applyRunning = false, sampleRunning = false;
    {
        std::lock_guard<std::mutex> lock(m_VmonWorkLock);
        applyRunning = m_ApplyWork.running;
        sampleRunning = m_SampleWork.running;
    }
    IddLog("D0_EXIT target=%d: stopping the poll timer, its work items (reconcile running=%d, 0xE03 sample running=%d) "
           "and the watchdog; waiting for running work to finish", (int)TargetState, (int)applyRunning, (int)sampleRunning);
    const ULONGLONG t0 = GetTickCount64();
    StopVmonPoll();
    StopWatchdog();
    IddLog("D0_EXIT poll timer, work items and watchdog stopped after %llu ms", (unsigned long long)(GetTickCount64() - t0));

    // 先让各台的取帧线程一起开始退出，再逐台等。停止方记为离开：线程不删交换链，交换链随旧适配器由 IddCx 回收。
    // 标为离开后，旧显示器上再来的派链回调不起线程。
    IndirectMonitorContext* contexts[rkidd::kSlotCount] = {};
    uint32_t cleared = 0;
    for (uint32_t i = 0; i < rkidd::kSlotCount; i++)
    {
        const IDDCX_MONITOR Monitor = m_hMonitors[i].exchange(nullptr);
        if (Monitor == nullptr) { continue; }
        cleared++;
        auto* pWrapper = WdfObjectGet_MonitorContextWrapper(Monitor);
        if (pWrapper == nullptr || pWrapper->pContext == nullptr) { continue; }
        contexts[i] = pWrapper->pContext;
        contexts[i]->Retire();
    }
    for (uint32_t i = 0; i < rkidd::kSlotCount; i++)
    {
        if (contexts[i] != nullptr) { contexts[i]->StopForDeparture(); }
    }
    const size_t joined = JoinHandedOff();

    // 槽位已空：下一次 FinishInit 按 Presence 重新报一组（VmonState::OnD0Exit 清掉"已报"与 0xE03 序号）。
    m_Vmon.OnD0Exit();
    m_Sample.Invalidate();
    // 配置代号属于这个适配器上报的那份配置：初始化完成时写第 0 代，此后每改一次配置加 1。新适配器在同一处从 0 重新计，
    // 日志里的 gen 与"初始化完成"两行才对得上。定时器与对账都已停下，此刻没有别的线程读写它。
    const uint32_t cfgGen = m_CfgGen;
    m_CfgGen = 0;
    // 看门狗的计时状态与恢复状态机的适配器级状态一起复位：此后才允许别的线程按新适配器的阶段给动作。
    rkidd::RecoveryStage stageBefore = rkidd::RecoveryStage::Gpu;
    uint32_t failuresBefore = 0;
    uint32_t abandonsBefore[rkidd::kRecoverySlots] = {};
    uint32_t instancesBefore = 0, perHostBefore = 0;
    bool waitBefore = false, armedBefore = false;
    {
        // 看门狗的计时属于旧适配器的显示路径；新适配器的 COMMIT_MODES 重新开始计时。
        // 恢复状态机：阶段、失败预算、各台放弃计数与等改派的一段按旧适配器上的交换链与首选渲染适配器记，旧交换链已随
        // 适配器被收回，新适配器要重新设首选渲染适配器，所以一并复位。GPU 实例账本、hostArmed 与跨宿主记录保留。
        std::lock_guard<std::mutex> lock(m_PolicyLock);
        m_Stall = rkidd::StallWatch{};
        stageBefore = m_Recovery.stage;
        failuresBefore = m_Recovery.failures.failures;
        for (uint32_t i = 0; i < rkidd::kRecoverySlots; i++) { abandonsBefore[i] = m_Recovery.abandons[i]; }
        waitBefore = m_Recovery.wait.waiting;
        instancesBefore = m_Recovery.book.instances;
        perHostBefore = m_Recovery.book.perHost;
        armedBefore = m_Recovery.hostArmed;
        m_Recovery.OnAdapterReinit();
    }
    IddLog("D0_EXIT recovery reset for the next adapter: stage %s -> Gpu, render failures %u -> 0, "
           "abandons %u/%u/%u/%u -> 0, warp wait %d -> 0; kept: GPU instances %u (per host %u), host armed %d; "
           "config generation %u -> 0",
           rkidd::RecoveryStageName(stageBefore), (unsigned)failuresBefore, (unsigned)abandonsBefore[0],
           (unsigned)abandonsBefore[1], (unsigned)abandonsBefore[2], (unsigned)abandonsBefore[3], (int)waitBefore,
           (unsigned)instancesBefore, (unsigned)perHostBefore, (int)armedBefore, (unsigned)cfgGen);
    m_Adapter = {};
    m_D0State.store((int)D0State::Exited);
    IddLog("D0_EXIT done: %u monitor slots cleared without IddCx calls, %u handed-off threads joined; "
           "the next D0 entry creates a new adapter and reports the monitors again", (unsigned)cleared, (unsigned)joined);
}

// 写"差异已处理完"的行。k 是现在报着的台数（到达失败的槽不算）。
void IndirectDeviceContext::LogConfigApplied(uint32_t Gen)
{
    uint32_t reported = 0;
    for (uint32_t i = 0; i < rkidd::kSlotCount; i++)
    {
        if (m_hMonitors[i].load() != nullptr) { reported++; }
    }
    IddLog("VMON config applied gen=%u presence=%u count=%u mode=%ux%u@%u reported=%u", (unsigned)Gen,
           (unsigned)m_Vmon.presence, (unsigned)m_Vmon.count, m_Mode.width, m_Mode.height, m_Mode.refresh, (unsigned)reported);
}

// 每周期拿定时器读到的配置与上次生效的比较。读注册表在定时器回调里，
// 这里只取它最近一次的结果。
// 按 rkidd::ClassifyRegRead 的四类：只有真正的读失败（Failed）保持当前配置，同一个返回码只写第一次；值不存在、
// 类型或长度不对按缺省仍然生效（类型不对的原因行由定时器回调写）。配置只在这里改：模式回调读的是每台显示器
// 上下文里的副本，交换链的分配与收回不碰这几个字段。
void IndirectDeviceContext::VmonConfigTick()
{
    VmonConfigRead r;
    {
        std::lock_guard<std::mutex> lock(m_VmonWorkLock);
        r = m_LatestConfig;
    }
    rkidd::VmonConfig cur;
    cur.presence = m_Vmon.presence;
    cur.count = m_Vmon.count;
    cur.width = m_Mode.width;
    cur.height = m_Mode.height;
    cur.refresh = m_Mode.refresh;

    rkidd::VmonConfig next;
    next.presence = r.presence.presence;
    next.count = r.count.count;
    next.width = r.mode.width;
    next.height = r.mode.height;
    next.refresh = r.mode.refresh;

    const rkidd::ConfigTickPlan plan = rkidd::PlanConfigTick(cur, !r.failed, (uint32_t)r.failStatus, next, m_Vmon.reported,
                                                             m_CfgFail);
    if (plan.logFailure)
    {
        // 拒绝要写原因：哪个对象（键路径）、哪个字段、两个返回码各是多少、现在用的是什么。
        IddLog("VMON config read failed (device hardware key: Presence open=0x%08x read=0x%08x; "
               "Count read=0x%08x; Mode read=0x%08x): keeping the current config (presence=%u count=%u mode=%ux%u@%u); "
               "the same result is counted, not logged again",
               (unsigned)r.openStatus, (unsigned)r.presenceStatus, (unsigned)r.countStatus, (unsigned)r.modeStatus,
               (unsigned)m_Vmon.presence, (unsigned)m_Vmon.count, m_Mode.width, m_Mode.height, m_Mode.refresh);
    }
    if (!plan.changed) { return; }

    const rkidd::ConfigChange& c = plan.change;
    char fields[32] = "";
    size_t used = 0;
    const struct { bool on; const char* name; } kFields[] = {
        { c.presence, "presence" }, { c.count, "count" }, { c.mode, "mode" } };
    for (uint32_t i = 0; i < ARRAYSIZE(kFields); i++)
    {
        if (!kFields[i].on) { continue; }
        const int n = _snprintf_s(fields + used, sizeof(fields) - used, _TRUNCATE, "%s%s", used != 0 ? "," : "",
                                  kFields[i].name);
        if (n > 0) { used += (size_t)n; }
    }
    IddLog("VMON config gen=%u presence=%u count=%u mode=%ux%u@%u (changed: %s)", (unsigned)(m_CfgGen + 1),
           (unsigned)next.presence, (unsigned)next.count, next.width, next.height, next.refresh, fields);

    // 先换配置，再对账：CreateMonitor 用新的 Count 与 Mode 生成 EDID，DepartMonitor 沿用自己的顺序
    //（先停取帧线程再 IddCxMonitorDeparture）。
    m_Vmon.presence = next.presence;
    m_Vmon.count = next.count;
    m_Mode = r.mode;
    if (c.resetSeq)
    {
        // Presence 0 → 1：清掉"已读到的序号"，下一次 0xE03 按掩码决定整组去留（本周期紧接着就查一次）。
        // 待到达也一起清掉——它是按旧序号记的，留着会让下一次单独一次掩码 0 就直接到达。
        m_Vmon.haveSeq = false;
        m_Vmon.lastSeq = 0;
        m_Vmon.pendingArrive = false;
    }
    if (!ApplySlotPlan(c.want, c.rebuild))
    {
        // 对账在 D0 退出开始处停下：配置字段已换成新值，下一次 D0 进入的 FinishInit 按新配置报；
        // "已报"由 VmonState::OnD0Exit 清掉，配置代号由 D0 退出归 0。
        return;
    }
    m_Vmon.reported = c.want;
    m_CfgGen += 1;
    LogConfigApplied(m_CfgGen);
}

// 新建一台虚拟显示器（每次到达都是新对象：IddCxMonitorDeparture 之后旧对象作废）。
// Slot 是台号；EDID 按台号生成（序列号 = 台号 + 1，名字带台号），ContainerId 与连接器号也按台号取。
// 到达失败的槽保持空，写一行原因，等下一次对账（掩码或配置变化）再试，不每 2 s 重试。
void IndirectDeviceContext::CreateMonitor(uint32_t Slot)
{
    if (Slot >= rkidd::kSlotCount)
    {
        IddLog("MONITOR_CREATE rejected: slot=%u is outside the %u slots (Count max %u)", (unsigned)Slot,
               (unsigned)rkidd::kSlotCount, (unsigned)rkidd::kCountMax);
        return;
    }
    if (m_hMonitors[Slot].load() != nullptr) { return; }

    WDF_OBJECT_ATTRIBUTES Attr;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attr, MonitorContextWrapper);
    // monitor 对象销毁时删掉驱动上下文（反复创建 / 销毁也不漏内存）
    Attr.EvtCleanupCallback = [](WDFOBJECT Object)
    {
        auto* pWrapper = WdfObjectGet_MonitorContextWrapper(Object);
        if (pWrapper) { pWrapper->Cleanup(); }
    };

    // 带按设备硬件键 Mode 生成的 128 字节 EDID（首选时序 = 配置的模式，缺省 1920x1080@60）。
    // OS 拿到 EDID 后走 EvtIddCxMonitorParseMonitorDescription；没有 EDID 时才走 GetDefaultDescriptionModes
    //（IddCx.h 中 IDDCX_MONITOR_DESCRIPTION 注释的另一种报法：Type=EDID + DataSize=0 + pData=null）。
    // edid 是这一台的副本：创建之后内容随显示器对象固定，配置变了也不影响已在场的台。
    uint8_t edid[rkidd::kEdidSize];
    rkidd::BuildEdid(m_Mode, edid, Slot);
    IDDCX_MONITOR_INFO MonitorInfo = {};
    MonitorInfo.Size = sizeof(MonitorInfo);
    MonitorInfo.MonitorType = DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HDMI;
    MonitorInfo.ConnectorIndex = Slot;
    MonitorInfo.MonitorDescription.Size = sizeof(MonitorInfo.MonitorDescription);
    MonitorInfo.MonitorDescription.Type = IDDCX_MONITOR_DESCRIPTION_TYPE_EDID;
    MonitorInfo.MonitorDescription.DataSize = sizeof(edid);
    MonitorInfo.MonitorDescription.pData = edid;
    // 不再每次开机 CoCreateGuid；每台用固定的 ContainerId（末字节 0x50 + 台号），
    // Windows 按显示器集合恢复拓扑才有稳定标识
    MonitorInfo.MonitorContainerId = kMonitorContainerIds[Slot];

    IDARG_IN_MONITORCREATE MonitorCreate = {};
    MonitorCreate.ObjectAttributes = &Attr;
    MonitorCreate.pMonitorInfo = &MonitorInfo;

    IDARG_OUT_MONITORCREATE MonitorCreateOut;
    NTSTATUS Status = IddCxMonitorCreate(m_Adapter, &MonitorCreate, &MonitorCreateOut);
    IddLog("MONITOR_CREATE 0x%08x slot=%u mode=%ux%u@%u edid=128B", (unsigned)Status, (unsigned)Slot, m_Mode.width,
           m_Mode.height, m_Mode.refresh);
    if (!NT_SUCCESS(Status))
    {
        // 该槽保持空：不把整组算成"没报"，只留一行原因，等下一次对账再试（每 2 s 重试会让重复行占满日志）
        IddLog("MONITOR_CREATE slot=%u failed: IddCxMonitorCreate returned 0x%08x (the slot stays empty until the next reconcile)",
               (unsigned)Slot, (unsigned)Status);
        return;
    }
    m_hMonitors[Slot].store(MonitorCreateOut.MonitorObject);
    WdfObjectGet_MonitorContextWrapper(MonitorCreateOut.MonitorObject)->pContext =
        new IndirectMonitorContext(MonitorCreateOut.MonitorObject, this, Slot, m_Mode, edid);
    IDARG_OUT_MONITORARRIVAL ArrivalOut = {};
    Status = IddCxMonitorArrival(MonitorCreateOut.MonitorObject, &ArrivalOut);
    if (NT_SUCCESS(Status))
    {
        char lu[23];
        LuidToStr(ArrivalOut.OsAdapterLuid, lu);
        IddLog("MONITOR_ARRIVE 0x%08x slot=%u OsAdapterLuid=%s OsTargetId=%u", (unsigned)Status, (unsigned)Slot, lu,
               ArrivalOut.OsTargetId);
    }
    else
    {
        // 失败时输出结构没有填写，不写 LUID 与目标号
        IddLog("MONITOR_ARRIVE 0x%08x slot=%u", (unsigned)Status, (unsigned)Slot);
        IddLog("MONITOR_ARRIVE slot=%u failed: IddCxMonitorArrival returned 0x%08x (the monitor never arrived: it is not "
               "departed and its object is released with the adapter; the slot stays empty until the next reconcile)",
               (unsigned)Slot, (unsigned)Status);
        // 这台没有到达：不调 IddCxMonitorDeparture，也不 WdfObjectDelete。离开用于报一台已到达的显示器被拔下，调用后对象
        // 作废；没到达的显示器没有交换链、没有取帧线程，对象是适配器的子对象，随适配器释放（析构写 MONITOR_CLEANUP）。
        // 只清本驱动的槽位，等下一次对账（掩码或配置变化）再试。
        m_hMonitors[Slot].store(nullptr);
    }
}

// 撤掉一台虚拟显示器：先停取帧线程并等它退出，再 IddCxMonitorDeparture。调用后 monitor 对象作废。
// 两步之间各写一行，离开停止响应时开发板能看出停在等线程还是停在 IddCxMonitorDeparture。
// 线程不删交换链；这台标为离开中，此后的 ASSIGN 不起线程。IddCxMonitorDeparture 先同步调
// UNASSIGN，再回收这台的交换链（含离开途中新派的），最后删显示器对象。
void IndirectDeviceContext::DepartMonitor(uint32_t Slot)
{
    if (Slot >= rkidd::kSlotCount) { return; }
    IDDCX_MONITOR Monitor = m_hMonitors[Slot].exchange(nullptr);
    if (Monitor == nullptr) { return; }
    auto* pWrapper = WdfObjectGet_MonitorContextWrapper(Monitor);
    IddLog("MONITOR_STOP slot=%u: waiting for the processing thread", (unsigned)Slot);
    if (pWrapper != nullptr && pWrapper->pContext != nullptr) { pWrapper->pContext->StopForDeparture(); }
    IddLog("MONITOR_DEPART begin slot=%u: processing thread stopped", (unsigned)Slot);
    const NTSTATUS Status = IddCxMonitorDeparture(Monitor);
    IddLog("MONITOR_DEPART 0x%08x slot=%u (the monitor object is void after departure)", (unsigned)Status, (unsigned)Slot);
}

// 现在有没有任何一台显示器报着。判断"初始化没找到 GPU、之后找到"时要不要一并换渲染适配器：
// 已经有显示器时换渲染适配器归交换链分配那条路径，这里只更新 0xE03 用的 LUID。
bool IndirectDeviceContext::AnyMonitorReported() const
{
    for (uint32_t i = 0; i < rkidd::kSlotCount; i++)
    {
        if (m_hMonitors[i].load() != nullptr) { return true; }
    }
    return false;
}

// 按纯函数的对账结果逐槽执行。先离开后到达由 ReconcileSlots 排好。
// 调用方是适配器初始化流程（FinishInit）与对账工作（VmonTick、VmonConfigTick），两处不重叠（定时器在 FinishInit
// 末尾才启动）。每一步之前看一次 D0 状态：设备已开始离开 D0 时不再开始新的 IddCx 显示器调用，剩下的步都不做，
// 由 D0 退出清空槽位；返回值说明计划是否走完。
bool IndirectDeviceContext::ApplySlotPlan(bool bWant, bool bRebuild)
{
    rkidd::SlotState st;
    st.want = bWant;
    st.count = m_Vmon.count;
    st.rebuild = bRebuild;
    for (uint32_t i = 0; i < rkidd::kSlotCount; i++) { st.have[i] = (m_hMonitors[i].load() != nullptr); }
    const rkidd::SlotPlan plan = rkidd::ReconcileSlots(st);
    // 先让所有要离开的槽的取帧线程一起开始退出，再逐台等线程与离开。4 台变 1 台时，3 个线程的退出
    // 同时进行，不按台数累加等待。
    // 同时把这几台都标为离开中。前一台离开改了拓扑，系统会给后面还没离开的台重派交换链；
    // 这些 ASSIGN 不再起线程，交换链留给各自的 IddCxMonitorDeparture 回收。
    for (uint32_t i = 0; i < plan.steps; i++)
    {
        const rkidd::SlotStep& step = plan.items[i];
        if (step.action != rkidd::SlotAction::Depart) { continue; }
        const IDDCX_MONITOR Monitor = m_hMonitors[step.slot].load();
        if (Monitor == nullptr) { continue; }
        auto* pWrapper = WdfObjectGet_MonitorContextWrapper(Monitor);
        if (pWrapper != nullptr && pWrapper->pContext != nullptr) { pWrapper->pContext->Retire(); }
    }
    rkidd::ReconcileExitGate gate;
    for (uint32_t i = 0; i < plan.steps; i++)
    {
        const rkidd::SlotStep& step = plan.items[i];
        if (step.action != rkidd::SlotAction::Depart && step.action != rkidd::SlotAction::Arrive) { continue; }
        if (!gate.Step(m_D0State.load() != (int)D0State::InD0)) { continue; }
        if (step.action == rkidd::SlotAction::Depart) { DepartMonitor(step.slot); }
        else { CreateMonitor(step.slot); }
    }
    if (gate.Stopped())
    {
        IddLog("VMON reconcile stopped: D0 exit has begun after %u of %u slot steps (%u skipped; "
               "the D0 exit clears the remaining slots without IddCx calls)",
               (unsigned)gate.done, (unsigned)(gate.done + gate.skipped), (unsigned)gate.skipped);
        return false;
    }
    return true;
}

// ---- 显示路径与交换链事件、卡死看门狗、渲染失败恢复的执行部分 --------------------------------------------------------
// 看门狗：计时开始后持续 rkidd::kStallRecycleMs 没有交换链取到首帧（路径活动），状态机进入 Critical：名额内用
// IddCxReportCriticalError 结束本宿主，UMDF 起新宿主（等同重启虚拟显示器设备；IddCx.h 中 IddCxReportCriticalError 的注释）。
// 开发板上卡死时日志里没有新的派链，也没有 COMMIT_MODES。什么时候计时、什么时候停见 rkidd::StallWatch 的注释。

void IndirectDeviceContext::OnCommitModes(bool bAnyActive)
{
    bool bStarted = false, bStopped = false;
    {
        std::lock_guard<std::mutex> lock(m_PolicyLock);
        const bool wasArmed = m_Stall.armed;
        bStarted = m_Stall.OnCommitModes(bAnyActive, GetTickCount64());
        bStopped = wasArmed && !m_Stall.armed;
    }
    if (bStarted)
    {
        IddLog("WATCHDOG armed: display path became active, waiting for the first frame (host recycles after %llu s without one)",
               (unsigned long long)(rkidd::kStallRecycleMs / 1000));
    }
    if (bStopped) { IddLog("WATCHDOG disarmed: display path inactive (display off / topology changed)"); }
}

void IndirectDeviceContext::OnFirstFrame(uint32_t Slot, bool bOnOurGpu)
{
    ULONGLONG waited = 0;
    bool wasArmed = false, persist = false;
    uint32_t abandons = 0;
    {
        std::lock_guard<std::mutex> lock(m_PolicyLock);
        wasArmed = m_Stall.armed;
        waited = m_Stall.OnFirstFrame(GetTickCount64());
        abandons = m_Recovery.abandons[Slot];
        persist = m_Recovery.OnFirstFrame(Slot, bOnOurGpu);
    }
    if (wasArmed) { IddLog("WATCHDOG ok: first frame %llu ms after the stall timer started", (unsigned long long)waited); }
    if (abandons != 0) { IddLog("RECOVER first frame slot=%u: %u consecutive abandons cleared", (unsigned)Slot, (unsigned)abandons); }
    if (persist)
    {
        PersistHostRecord();
        IddLog("BUDGET_CLEAR first frame on our render adapter: cross-host count reset");
    }
}

void IndirectDeviceContext::OnSwapChainEnded(bool bTerminated, bool bHadFrames, HRESULT hrExit, LUID RenderLuid)
{
    bool bArmed = false, bGpuRemoved = false;
    UINT inst = 0;
    ULONG limit = 0;
    {
        std::lock_guard<std::mutex> lock(m_PolicyLock);
        bArmed = m_Stall.OnSwapChainEnded(bTerminated, bHadFrames, GetTickCount64()) && m_Stall.pathActive &&
                 m_Recovery.stage != rkidd::RecoveryStage::Critical;
        const rkidd::GpuInstanceBook& book = m_Recovery.book;
        bGpuRemoved = !bTerminated && hrExit == DXGI_ERROR_DEVICE_REMOVED && book.instances != 0 && LuidKey(RenderLuid) == book.lastGpu;
        inst = book.instances;
        limit = book.perHost;
    }
    char lu[23];
    LuidToStr(RenderLuid, lu);
    if (bGpuRemoved)
    {
        IddLog("GPU_REMOVED gpu instance #%u luid=%s removed under our swapchain: next GPU instance %s (gpu_instances_per_host=%u, 0 = no limit)",
               inst, lu, (limit != 0 && inst >= limit) ? "goes to WARP" : "is accepted", (unsigned)limit);
    }
    if (bArmed)
    {
        IddLog("WATCHDOG armed: swapchain on %s ended with an error (hr=0x%08x had_frames=%d); host recycles if no frame within %llu s",
               lu, (unsigned)hrExit, (int)bHadFrames, (unsigned long long)(rkidd::kStallRecycleMs / 1000));
    }
}

void IndirectDeviceContext::OnUnassign()
{
    bool bStopped = false;
    {
        std::lock_guard<std::mutex> lock(m_PolicyLock);
        bStopped = m_Stall.OnUnassign(GetTickCount64());
    }
    if (bStopped) { IddLog("WATCHDOG disarmed: the OS unassigned a swapchain that had frames (display off / mode or topology change), not a stall"); }
}

void IndirectDeviceContext::OnAbandon()
{
    bool bArmed = false;
    {
        std::lock_guard<std::mutex> lock(m_PolicyLock);
        bArmed = m_Stall.OnAbandon(GetTickCount64()) && m_Stall.pathActive && m_Recovery.stage != rkidd::RecoveryStage::Critical;
    }
    if (bArmed)
    {
        IddLog("WATCHDOG armed: swapchain abandoned, waiting for the OS to assign a new one (host recycles if no frame within %llu s)",
               (unsigned long long)(rkidd::kStallRecycleMs / 1000));
    }
}

bool IndirectDeviceContext::CanUseWarp(bool bWarpFound) const
{
    return bWarpFound && !m_bNoSetRenderAdapter && IDD_IS_FUNCTION_AVAILABLE(IddCxAdapterSetRenderAdapter);
}

bool IndirectDeviceContext::RequestRenderAdapter(RenderTarget Target, const char* Why)
{
    // 全部请求经 m_SetRenderLock 串行：目标在锁内按当前阶段重核并取 LUID，调用也在锁内，所以后决定的请求一定后到达
    // IddCx，Gpu 阶段的请求不会盖掉别台刚发出的 WARP 请求。锁序 m_SetRenderLock → m_PolicyLock。
    // IddCxAdapterSetRenderAdapter 只记下首选、不等系统重建交换链 [推断：IddCx.h 中 IDARG_IN_ADAPTERSETRENDERADAPTER 的
    // 注释写它是首选项；开发板实测在派链回调里调用后约 10 ms 返回，系统约 3.6 s 后才再派链]，持这把锁调用不会等派链回调。
    std::lock_guard<std::mutex> serial(m_SetRenderLock);
    const char* const What = (Target == RenderTarget::Gpu) ? "gpu" : "warp";
    LUID luid = {};
    bool bFound = false;
    rkidd::RecoveryStage stage = rkidd::RecoveryStage::Gpu;
    {
        std::lock_guard<std::mutex> lock(m_PolicyLock);
        stage = m_Recovery.stage;
        luid = (Target == RenderTarget::Gpu) ? m_OurLuid : m_WarpLuid;
        bFound = (Target == RenderTarget::Gpu) ? m_bOurFound : m_bWarpFound;
    }
    char lu[23];
    LuidToStr(luid, lu);
    // 同一原因只写第一次，之后只计数。
    const auto skip = [&](std::atomic<uint32_t>& counter, const char* reason) {
        const uint32_t n = ++counter;
        if (n == 1)
        {
            IddLog("SET_RENDER_ADAPTER %s skipped (%s): %s (recovery stage %s); IddCxAdapterSetRenderAdapter not called "
                   "(the same reason is counted, not logged again)", What, Why, reason, rkidd::RecoveryStageName(stage));
        }
        return false;
    };
    // Gpu 阶段只请求本 GPU，Warp 阶段只请求 WARP；Critical 阶段不再改首选。别台的派链回调可能已把阶段推进。
    const bool bWanted = (Target == RenderTarget::Gpu) ? (stage == rkidd::RecoveryStage::Gpu) : (stage == rkidd::RecoveryStage::Warp);
    if (!bWanted) { return skip(m_cSetRenderSkipStage, "the recovery stage no longer wants this adapter"); }
    if (m_bNoSetRenderAdapter) { return skip(m_cSetRenderSkipNoSet, "software key NoSetRenderAdapter=1"); }
    if (!bFound) { return skip(m_cSetRenderSkipNotFound, "the target adapter is not in the DXGI list"); }
    // 照 IddCx.h 内联包装的写法先判断可用：不可用时包装函数调 WdfDriverErrorReportApiMissing。
    if (!IDD_IS_FUNCTION_AVAILABLE(IddCxAdapterSetRenderAdapter))
    {
        return skip(m_cSetRenderSkipUnavailable, "IddCxAdapterSetRenderAdapter is not available in this IddCx version");
    }
    IDARG_IN_ADAPTERSETRENDERADAPTER SetRender = {};
    SetRender.PreferredRenderAdapter = luid;
    IddCxAdapterSetRenderAdapter(m_Adapter, &SetRender);   // VOID（IddCx.h 中该函数）
    IddLog("SET_RENDER_ADAPTER %s luid=%s (%s)", What, lu, Why);
    return true;
}

void IndirectDeviceContext::PersistHostRecord()
{
    rkidd::HostRecord r;
    {
        std::lock_guard<std::mutex> lock(m_PolicyLock);
        r = m_Recovery.record;
    }
    (void)WriteHostRecord(r);
}

void IndirectDeviceContext::ReportCritical(rkidd::CriticalReason Reason, uint32_t Recycle, const char* Context)
{
    // 先落盘：IddCxReportCriticalError 成功时不返回，宿主随即被结束（IddCx.h 中该函数的注释）。
    PersistHostRecord();
    IddLog("RECOVER_RECYCLE %s: IddCxReportCriticalError(major=0x%02x %s, minor=%u) -> WER report, UMDF restarts the host "
           "(recycle %u of %u within %llu min)", Context, (unsigned)Reason, rkidd::CriticalReasonName(Reason), (unsigned)Recycle,
           (unsigned)Recycle, (unsigned)rkidd::kMaxRecyclesPerWindow, (unsigned long long)(rkidd::kRecycleWindowMs / 60000));
    IDARG_IN_REPORTCRITICALERROR Err = {};
    Err.MajorErrorCode = (ULONG)Reason;   // 有效 0～0xff；WER 码 = ((主码 + 0x100) << 8) + 次码
    Err.MinorErrorCode = Recycle & 0xff;
    const NTSTATUS st = IddCxReportCriticalError(m_Adapter, &Err);
    IddLog("RECOVER_RECYCLE IddCxReportCriticalError returned 0x%08x: host still running; swapchains are accepted from now on",
           (unsigned)st);
}

static VOID CALLBACK IddWatchdogTimerCallback(PTP_CALLBACK_INSTANCE Instance, PVOID Context, PTP_TIMER Timer)
{
    UNREFERENCED_PARAMETER(Instance);
    UNREFERENCED_PARAMETER(Timer);
    static_cast<IndirectDeviceContext*>(Context)->WatchdogTick();
}

void IndirectDeviceContext::StartWatchdog()
{
    if (m_pWatchdog) { return; }
    m_pWatchdog = CreateThreadpoolTimer(IddWatchdogTimerCallback, this, nullptr);
    if (!m_pWatchdog) { IddLog("WATCHDOG CreateThreadpoolTimer failed err=%u (no host recycle on stall)", (unsigned)GetLastError()); return; }
    ULARGE_INTEGER due;
    due.QuadPart = (ULONGLONG)(-10000000LL);   // 1 s 后首次（相对时间，100 ns 单位取负）
    FILETIME ft;
    ft.dwLowDateTime = due.LowPart;
    ft.dwHighDateTime = due.HighPart;
    SetThreadpoolTimer(m_pWatchdog, &ft, 1000, 0);
    IddLog("WATCHDOG started: recycle the host after %llu s without a first frame on an active path (at most %u recycles per %llu min)",
           (unsigned long long)(rkidd::kStallRecycleMs / 1000), (unsigned)rkidd::kMaxRecyclesPerWindow,
           (unsigned long long)(rkidd::kRecycleWindowMs / 60000));
}

void IndirectDeviceContext::StopWatchdog()
{
    if (!m_pWatchdog) { return; }
    SetThreadpoolTimer(m_pWatchdog, nullptr, 0, 0);
    WaitForThreadpoolTimerCallbacks(m_pWatchdog, TRUE);
    CloseThreadpoolTimer(m_pWatchdog);
    m_pWatchdog = nullptr;
}

void IndirectDeviceContext::WatchdogTick()
{
    ULONGLONG stalled = 0;
    UINT inst = 0;
    rkidd::RecoveryStage stage = rkidd::RecoveryStage::Gpu;
    rkidd::AssignDecision d;
    uint32_t recyclesSoFar = 0;
    {
        std::lock_guard<std::mutex> lock(m_PolicyLock);
        const ULONGLONG now = GetTickCount64();
        if (m_Recovery.stage == rkidd::RecoveryStage::Critical || !m_Stall.Expired(now, rkidd::kStallRecycleMs)) { return; }
        stalled = now - m_Stall.sinceMs;
        inst = m_Recovery.book.instances;
        stage = m_Recovery.stage;
        d = m_Recovery.OnStall(now);
        recyclesSoFar = m_Recovery.record.recycles;
    }
    char ctx[160];
    _snprintf_s(ctx, sizeof(ctx), _TRUNCATE, "no frame for %llu ms on an active path (stage %s, gpu instances %u)",
                (unsigned long long)stalled, rkidd::RecoveryStageName(stage), inst);
    if (d.action == rkidd::AssignAction::GiveUp)
    {
        IddLog("RECOVER_GIVEUP %s, but %u host recycles within %llu min already (UMDF restart budget): not recycling again; "
               "swapchains are accepted from now on (restart the virtual display device by hand)", ctx, (unsigned)recyclesSoFar,
               (unsigned long long)(rkidd::kRecycleWindowMs / 60000));
        return;
    }
    ReportCritical(d.critical, d.recycle, ctx);
}

// ---- 2 秒定时器（配置对账，Presence 1 时加 0xE03 检测）---------------------------------
// 每 2 s 先读一次设备硬件键里的配置并按差异对账，Presence 1 时再读一次连接掩码；两个口都没接显示器时报到达，
// 接上任一口时报离开。序号不变不重算，读失败保持上一次判断。0xE03 用的适配器每周期按需重新枚举，
// 到达要连续两次掩码 0 才生效。
// 三件事若都在定时器回调里串行做，任一件阻塞（开发板实测：4 台、退回 WARP 后的新宿主，日志停在 22:23:06，
// 之后写的 Count = 1 一直没被读到）都会让后面的周期因防重入直接返回，配置不再生效、也不留日志。因此定时器回调
// 只读注册表，对账与采样各派一项线程池工作；哪一项超过两个周期没完成就写一行，完成时写用了多久。
// 工作运行在 PASSIVE（线程池），IddCxMonitorArrival / Departure 没有 IRQL 限制
//（learn IddCx Objects：departure 之后对象作废，同一台再来要重新 Create / Arrival）。

static VOID CALLBACK IddVmonTimerCallback(PTP_CALLBACK_INSTANCE Instance, PVOID Context, PTP_TIMER Timer)
{
    UNREFERENCED_PARAMETER(Instance);
    UNREFERENCED_PARAMETER(Timer);
    static_cast<IndirectDeviceContext*>(Context)->VmonPollTick();
}

// 两项工作都可能等上几秒（IddCx 的显示器到达 / 离开、dxgkrnl 的 Escape）。CallbackMayRunLong 让线程池
// 另起线程给别的回调，不占住看门狗与定时器要用的线程。
static VOID CALLBACK IddVmonApplyCallback(PTP_CALLBACK_INSTANCE Instance, PVOID Context, PTP_WORK Work)
{
    UNREFERENCED_PARAMETER(Work);
    CallbackMayRunLong(Instance);
    static_cast<IndirectDeviceContext*>(Context)->VmonApplyWork();
}

static VOID CALLBACK IddVmonSampleCallback(PTP_CALLBACK_INSTANCE Instance, PVOID Context, PTP_WORK Work)
{
    UNREFERENCED_PARAMETER(Work);
    CallbackMayRunLong(Instance);
    static_cast<IndirectDeviceContext*>(Context)->VmonSample();
}

// 通知线程：等 GPU 置位 CPU 事件（显示口接上或拔掉）。事件到达时立刻派一次 0xE03 采样与对账，
// 等满 kPollMs 也不做什么：定时器在同一周期里仍然采样（后备）。
static DWORD WINAPI IddVmonNotifyThreadProc(LPVOID Context)
{
    static_cast<IndirectDeviceContext*>(Context)->VmonNotifyLoop();
    return 0;
}

// 按当前 0xE03 适配器注册连接变化通知（CPU 事件种类 RKG_CPUEV_KIND_DISPLAY_CHANGE，见 idd_vmon_policy.h）。
// 采样工作里调，同一时刻至多一项，所以三个句柄不用加锁。失败按 kNotifyRetryMs 重试；同一失败只写第一次。
// 不注册也仍然工作：0xE03 采样退回 2 s 定时器。
void IndirectDeviceContext::EnsureVmonNotify(LUID Adapter)
{
    const rkidd::EscLuidValue nowLuid = EscLuidOf(Adapter);
    const uint64_t now = GetTickCount64();
    if (!m_Notify.ShouldTry(now, nowLuid)) { return; }
    m_Notify.OnTried(now);
    ResetVmonNotify();
    if (!m_hNotifyEvent)
    {
        // 两种失败分开报：事件对象没建成报 CreateEvent 的状态码；事件建成了但等待线程没起来时，事件已被关掉，
        // 这里报 CreateThread 的状态码，不能说成 CreateEvent 失败。
        const uint32_t why = (m_NotifyThreadError != 0) ? m_NotifyThreadError : m_NotifyEventError;
        if (m_Notify.OnFailed(why))
        {
            if (m_NotifyThreadError != 0)
            {
                IddLog("VMON display change notification unavailable: no event object (CreateThread failed at start, "
                       "err=%u); 0xE03 samples stay on the %u ms timer", m_NotifyThreadError, (unsigned)rkidd::kPollMs);
            }
            else
            {
                IddLog("VMON display change notification unavailable: no event object (CreateEvent failed at start, "
                       "err=%u); 0xE03 samples stay on the %u ms timer", m_NotifyEventError, (unsigned)rkidd::kPollMs);
            }
        }
        return;
    }

    NTSTATUS st;
    const char* step = "D3DKMTOpenAdapterFromLuid";
    D3DKMT_OPENADAPTERFROMLUID open = {};
    open.AdapterLuid = Adapter;
    st = D3DKMTOpenAdapterFromLuid(&open);
    if (NT_SUCCESS(st))
    {
        m_hNotifyAdapter = open.hAdapter;
        D3DKMT_CREATEDEVICE cd = {};
        cd.hAdapter = m_hNotifyAdapter;
        st = D3DKMTCreateDevice(&cd);
        step = "D3DKMTCreateDevice";
        if (NT_SUCCESS(st))
        {
            m_hNotifyDevice = cd.hDevice;
            // 带 SignalByKmd 的 CPU 通知同步对象：系统随即调驱动的 CreateCpuEvent，之后驱动才能对它置位。
            D3DKMT_CREATESYNCHRONIZATIONOBJECT2 co = {};
            co.hDevice = m_hNotifyDevice;
            co.Info.Type = D3DDDI_CPU_NOTIFICATION;
            co.Info.Flags.SignalByKmd = 1;
            co.Info.CPUNotification.Event = m_hNotifyEvent;
            st = D3DKMTCreateSynchronizationObject2(&co);
            step = "D3DKMTCreateSynchronizationObject2";
            if (NT_SUCCESS(st) && co.hSyncObject != 0)
            {
                m_hNotifySync = co.hSyncObject;
                // 已知 Escape CPUEVENTUSAGE（类型 2）：把"显示口变化"报给驱动，hKmdCpuEvent 由系统填入。
                D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE u = {};
                u.EscapeType = D3DDDI_DRIVERESCAPETYPE_CPUEVENTUSAGE;
                u.hSyncObject = m_hNotifySync;
                u.Usage[0] = rkidd::kCpuevKindDisplayChange;
                D3DKMT_ESCAPE esc = {};
                esc.hAdapter = m_hNotifyAdapter;
                esc.hDevice = m_hNotifyDevice;
                esc.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
                esc.Flags.DriverKnownEscape = 1;
                esc.pPrivateDriverData = &u;
                esc.PrivateDriverDataSize = sizeof(u);
                st = D3DKMTEscape(&esc);
                step = "CPUEVENTUSAGE known escape";
                if (NT_SUCCESS(st))
                {
                    m_Notify.OnRegistered(nowLuid);
                    char lu[23];
                    LuidToStr(Adapter, lu);
                    IddLog("VMON display change notification: CPU event registered on adapter %s (kind 0x%x); 0xE03 "
                           "samples follow it, the %u ms timer stays as fallback", lu,
                           (unsigned)rkidd::kCpuevKindDisplayChange, (unsigned)rkidd::kPollMs);
                    return;
                }
            }
            else if (NT_SUCCESS(st))
            {
                st = (NTSTATUS)0xC0000001;   // STATUS_UNSUCCESSFUL：系统回了成功却没有句柄
            }
        }
    }

    const uint32_t key = ((uint32_t)st != 0) ? (uint32_t)st : 0xC0000001u;
    ResetVmonNotify();
    if (m_Notify.OnFailed(key))
    {
        char lu[23];
        LuidToStr(Adapter, lu);
        IddLog("VMON display change notification unavailable: %s failed 0x%08x on adapter %s; 0xE03 samples stay on the "
               "%u ms timer, the registration is retried after %u ms (the same result is counted, not logged again)",
               step, key, lu, (unsigned)rkidd::kPollMs, (unsigned)rkidd::kNotifyRetryMs);
    }
}

// 拆通知对象失败的日志：写出调用名、句柄与状态码；同一调用同一状态只写第一次，之后不再写行。
static void LogVmonResetFailure(uint32_t& Last, const char* Call, uint32_t Handle, NTSTATUS Status)
{
    const uint32_t S = (uint32_t)Status;
    if (S == 0 || Last == S) { return; }
    Last = S;
    IddLog("VMON display change notification: %s failed for handle 0x%x -> 0x%08x; the handle is dropped and later "
           "failures with the same status are not logged again", Call, Handle, S);
}

// 拆掉通知对象并让驱动随之销毁 CPU 事件（系统销毁同步对象时调 DestroyCpuEvent）。Win32 事件与通知线程不在这里动：
// 它们随 StartVmonPoll / StopVmonPoll 生存，拆对象之后线程只是等不到信号。
// 三个调用的失败都写出对象、字段与取值（同一状态只写一次）；失败也把句柄清零，不拿坏句柄反复重试。
void IndirectDeviceContext::ResetVmonNotify()
{
    if (m_hNotifySync)
    {
        D3DKMT_DESTROYSYNCHRONIZATIONOBJECT d = {};
        d.hSyncObject = m_hNotifySync;
        LogVmonResetFailure(m_NotifyResetLogged[0], "D3DKMTDestroySynchronizationObject(hSyncObject)",
                            (uint32_t)m_hNotifySync, D3DKMTDestroySynchronizationObject(&d));
        m_hNotifySync = 0;
    }
    if (m_hNotifyDevice)
    {
        D3DKMT_DESTROYDEVICE d = {};
        d.hDevice = m_hNotifyDevice;
        LogVmonResetFailure(m_NotifyResetLogged[1], "D3DKMTDestroyDevice(hDevice)", (uint32_t)m_hNotifyDevice,
                            D3DKMTDestroyDevice(&d));
        m_hNotifyDevice = 0;
    }
    if (m_hNotifyAdapter)
    {
        D3DKMT_CLOSEADAPTER c = {};
        c.hAdapter = m_hNotifyAdapter;
        LogVmonResetFailure(m_NotifyResetLogged[2], "D3DKMTCloseAdapter(hAdapter)", (uint32_t)m_hNotifyAdapter,
                            D3DKMTCloseAdapter(&c));
        m_hNotifyAdapter = 0;
    }
    m_Notify.OnLost();
}

void IndirectDeviceContext::VmonNotifyLoop()
{
    for (;;)
    {
        const DWORD w = WaitForSingleObject(m_hNotifyEvent, rkidd::kPollMs);
        if (m_NotifyStop.load()) { return; }
        if (w == WAIT_OBJECT_0)
        {
            IddLog("VMON display change: the GPU signaled the CPU event, sampling 0xE03 now");
            RequestVmonCycle();
        }
        else if (w != WAIT_TIMEOUT)
        {
            IddLog("VMON display change wait failed err=%u: 0xE03 samples stay on the %u ms timer",
                   (unsigned)GetLastError(), (unsigned)rkidd::kPollMs);
            return;
        }
    }
}

// 事件到达时派一次与定时器同形的周期（采样 + 对账）。两项工作各自防重入：定时器那一份正在运行时这里不重复派。
void IndirectDeviceContext::RequestVmonCycle()
{
    if (!m_pVmonSample || !m_pVmonApply) { return; }
    if (m_D0State.load() != (int)D0State::InD0) { return; }
    bool apply = false;
    bool sample = false;
    const uint64_t now = GetTickCount64();
    {
        std::lock_guard<std::mutex> lock(m_VmonWorkLock);
        if (m_Vmon.presence == rkidd::kPresenceNoPhysical)
        {
            sample = m_SampleWork.Begin(now);
            if (sample) { m_Sample.OnStart(); }
        }
        apply = m_ApplyWork.Begin(now);
    }
    if (sample) { SubmitThreadpoolWork(m_pVmonSample); }
    if (apply) { SubmitThreadpoolWork(m_pVmonApply); }
}

void IndirectDeviceContext::StartVmonPoll()
{
    if (m_pVmon) { return; }
    m_pVmonApply = CreateThreadpoolWork(IddVmonApplyCallback, this, nullptr);
    m_pVmonSample = CreateThreadpoolWork(IddVmonSampleCallback, this, nullptr);
    m_pVmon = CreateThreadpoolTimer(IddVmonTimerCallback, this, nullptr);
    if (!m_pVmon || !m_pVmonApply || !m_pVmonSample)
    {
        IddLog("VMON poll not started: threadpool timer/work creation failed err=%u (timer=%d apply=%d sample=%d; "
               "config changes need a device restart)", (unsigned)GetLastError(), (int)(m_pVmon != nullptr),
               (int)(m_pVmonApply != nullptr), (int)(m_pVmonSample != nullptr));
        StopVmonPoll();
        return;
    }
    ULARGE_INTEGER due;
    due.QuadPart = (ULONGLONG)(-(LONGLONG)rkidd::kPollMs * 10000LL);   // kPollMs 后首次（相对时间，100 ns 单位取负）
    FILETIME ft;
    ft.dwLowDateTime = due.LowPart;
    ft.dwHighDateTime = due.HighPart;
    SetThreadpoolTimer(m_pVmon, &ft, rkidd::kPollMs, 0);
    // GPU 侧连接变化通知：Win32 事件与等待线程在两种 Presence 下都起。注册由第一次采样按当时的 0xE03 适配器做；
    // 注册不上时线程只是每 2 s 超时一次，采样仍走定时器（后备）。
    m_NotifyEventError = 0;
    m_NotifyThreadError = 0;
    m_hNotifyEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!m_hNotifyEvent)
    {
        m_NotifyEventError = (uint32_t)GetLastError();
        IddLog("VMON display change notification not started: CreateEvent failed err=%u (0xE03 samples stay on the %u ms "
               "timer)", m_NotifyEventError, (unsigned)rkidd::kPollMs);
    }
    else
    {
        m_NotifyStop.store(false);
        m_hNotifyThread = CreateThread(nullptr, 0, IddVmonNotifyThreadProc, this, 0, nullptr);
        if (!m_hNotifyThread)
        {
            // 线程的失败单独记：事件句柄随后关掉、置空，EnsureVmonNotify 见它为空时按 m_NotifyThreadError 报原因。
            m_NotifyThreadError = (uint32_t)GetLastError();
            IddLog("VMON display change notification not started: CreateThread failed err=%u (0xE03 samples stay on the "
                   "%u ms timer)", m_NotifyThreadError, (unsigned)rkidd::kPollMs);
            CloseHandle(m_hNotifyEvent);
            m_hNotifyEvent = nullptr;
        }
    }
    IddLog("VMON poll started: config every %u ms, 0xE03 while presence=1 (no device restart on a config change); "
           "display change notification %s, the same timer stays as fallback", (unsigned)rkidd::kPollMs,
           (m_hNotifyThread != nullptr) ? "armed" : "not available");
}

// 先停通知线程与定时器：工作的两个提交方都停了就不会再有新工作，再等两项已派出的做完。
void IndirectDeviceContext::StopVmonPoll()
{
    // 通知线程也提交工作，先停它：停了之后不再有新的提交，后面的工作回调等待才是完整的。
    if (m_hNotifyThread)
    {
        m_NotifyStop.store(true);
        if (m_hNotifyEvent) { SetEvent(m_hNotifyEvent); }
        const DWORD w = WaitForSingleObject(m_hNotifyThread, 5000);
        if (w != WAIT_OBJECT_0)
        {
            // 不该发生（事件已置位）。不关任何句柄、也不拆工作的对象：关掉一个线程还在等的对象、或关掉它还要提交的
            // 工作对象都没有定义，泄漏换安全。
            IddLog("VMON display change thread did not stop within 5000 ms (wait=%lu): notification and work objects are "
                   "kept", (unsigned long)w);
            return;
        }
        CloseHandle(m_hNotifyThread);
        m_hNotifyThread = nullptr;
    }
    if (m_hNotifyEvent)
    {
        CloseHandle(m_hNotifyEvent);
        m_hNotifyEvent = nullptr;
    }
    if (m_pVmon)
    {
        SetThreadpoolTimer(m_pVmon, nullptr, 0, 0);
        WaitForThreadpoolTimerCallbacks(m_pVmon, TRUE);
        CloseThreadpoolTimer(m_pVmon);
        m_pVmon = nullptr;
    }
    if (m_pVmonApply)
    {
        WaitForThreadpoolWorkCallbacks(m_pVmonApply, TRUE);
        CloseThreadpoolWork(m_pVmonApply);
        m_pVmonApply = nullptr;
    }
    if (m_pVmonSample)
    {
        WaitForThreadpoolWorkCallbacks(m_pVmonSample, TRUE);
        CloseThreadpoolWork(m_pVmonSample);
        m_pVmonSample = nullptr;
    }
    // 通知对象最后拆（系统随之调驱动的 DestroyCpuEvent）；采样工作已经等完，不会再有 D3DKMT 调用碰这三个句柄。
    ResetVmonNotify();
    m_Notify = rkidd::VmonNotify{};
    // 上面的等待取消了排队未开始的工作，它们不会再调 Complete；不复位的话 D0 再进入后 Begin 一直返回假，对账不再运行。
    {
        std::lock_guard<std::mutex> lock(m_VmonWorkLock);
        m_ApplyWork.Reset();
        m_SampleWork.Reset();
    }
}

// 定时器回调：读一次配置（只读注册表，不会被显示器或 GPU 卡住），再派对账与采样。读到的配置与上一周期不同时
// 写一行 observed：对账被卡住时，开发板能从这一行看出驱动已经读到了新值、卡在哪一项。
void IndirectDeviceContext::VmonPollTick()
{
    // 防重入：周期短于回调耗时时，线程池会并发进同一个定时器的回调（learn SetThreadpoolTimer）。
    bool ticking = false;
    if (!m_VmonTicking.compare_exchange_strong(ticking, true)) { return; }
    struct TickingReset
    {
        std::atomic<bool>& flag;
        ~TickingReset() { flag.store(false); }
    } reset{m_VmonTicking};

    const VmonConfigRead r = ReadVmonConfig(m_WdfDevice);
    bool apply = false, sample = false, applyDelayed = false, sampleDelayed = false, changed = false;
    uint64_t applyAge = 0, sampleAge = 0;
    VmonConfigRead prev;
    {
        std::lock_guard<std::mutex> lock(m_VmonWorkLock);
        prev = m_LatestConfig;
        const VmonConfigRead& o = prev;
        // 生效值不变、只是值的类型变了（例如 Presence 由 REG_DWORD 1 改为 REG_SZ "10"，按缺省仍是 1）也算变化：
        // 要写 observed 行与类型不对的原因。
        changed = r.failed != o.failed || r.failStatus != o.failStatus || r.presence.presence != o.presence.presence ||
                  r.count.count != o.count.count || r.mode.width != o.mode.width || r.mode.height != o.mode.height ||
                  r.mode.refresh != o.mode.refresh || r.presenceClass != o.presenceClass || r.countClass != o.countClass ||
                  r.modeClass != o.modeClass || r.presenceType != o.presenceType || r.countType != o.countType ||
                  r.modeType != o.modeType || r.presenceLength != o.presenceLength || r.countLength != o.countLength ||
                  r.modeLength != o.modeLength;
        m_LatestConfig = r;
        const uint64_t now = GetTickCount64();
        applyDelayed = m_ApplyWork.LogDelay(now);
        sampleDelayed = m_SampleWork.LogDelay(now);
        applyAge = now - m_ApplyWork.sinceMs;
        sampleAge = now - m_SampleWork.sinceMs;
        // 先派采样再派对账：对账要等的是这一周期的读数。
        if (r.presence.presence == rkidd::kPresenceNoPhysical)
        {
            sample = m_SampleWork.Begin(now);
            if (sample) { m_Sample.OnStart(); }
        }
        apply = m_ApplyWork.Begin(now);
    }
    if (changed)
    {
        IddLog("VMON config observed presence=%u count=%u mode=%ux%u@%u read_failed=%d status=0x%08x "
               "source presence=%s/type %u count=%s/type %u mode=%s/type %u (reconcile %s)",
               r.presence.presence, r.count.count, r.mode.width, r.mode.height, r.mode.refresh, (int)r.failed,
               (unsigned)r.failStatus, rkidd::RegValueClassName(r.presenceClass), (unsigned)r.presenceType,
               rkidd::RegValueClassName(r.countClass), (unsigned)r.countType, rkidd::RegValueClassName(r.modeClass),
               (unsigned)r.modeType, apply ? "queued" : "busy: the reconcile still running takes this config when it ends");
        LogVmonBadTypes(r, &prev);
    }
    if (applyDelayed)
    {
        IddLog("VMON reconcile still running after %llu ms (monitor arrival / departure or a swapchain thread stop): "
               "config reads go on, the latest config is applied when it ends", (unsigned long long)applyAge);
    }
    if (sampleDelayed)
    {
        IddLog("VMON 0xE03 sample still running after %llu ms (D3DKMT open / escape to the GPU adapter): "
               "config changes are applied without it, the connected mask keeps its last decision", (unsigned long long)sampleAge);
    }
    if (sample) { SubmitThreadpoolWork(m_pVmonSample); }
    if (apply) { SubmitThreadpoolWork(m_pVmonApply); }
}

// 对账工作：按定时器最近读到的配置对账，再按本周期的 0xE03 读数决定整组去留。
// 设备已开始离开 D0 时整项不做：此后的配置对账会调 IddCx 的显示器函数，掩码动作会请求首选渲染适配器。
void IndirectDeviceContext::VmonApplyWork()
{
    if (m_D0State.load() != (int)D0State::InD0)
    {
        IddLog("VMON reconcile skipped: D0 exit has begun (no config apply, no 0xE03 decision, no IddCx call)");
    }
    else
    {
        VmonTick();
    }
    uint64_t took = 0;
    {
        std::lock_guard<std::mutex> lock(m_VmonWorkLock);
        took = m_ApplyWork.Complete(GetTickCount64());
    }
    if (took != 0) { IddLog("VMON reconcile finished after %llu ms", (unsigned long long)took); }
}

// 采样工作：读一次 0xE03 的连接掩码，结果交给对账工作。同一时刻至多一项（PollWork），m_Esc 因此不用加锁。
// 设备已开始离开 D0 时不开新的 D3DKMT 往返：只把这一项标成结束，正在等读数的对账随即按 D0 状态返回。
void IndirectDeviceContext::VmonSample()
{
    if (m_D0State.load() != (int)D0State::InD0)
    {
        // 没有新读数：不调 OnDone、不写 m_SampleResult，对账取不到就用上一次的判断。
        {
            std::lock_guard<std::mutex> lock(m_VmonWorkLock);
            (void)m_SampleWork.Complete(GetTickCount64());
        }
        m_SampleDone.notify_all();
        IddLog("VMON 0xE03 sample skipped: D0 exit has begun (no D3DKMT open or escape)");
        return;
    }
    // 先确认 0xE03 用哪个适配器。初始化已经选到我们的 GPU 时从这里起步（预置见 IddAdapterInitFinished），
    // 通道失败（GPU 设备重启后旧 LUID 打不开）或初始化就没找到（开机时 GPU 晚启动）时按 IsOurGpuLuid 的判据重新枚举，
    // 每周期最多一次。同一结果只写一次日志：换了 LUID 写一行 "旧 -> 新"，找不到写一行 "not found"。
    const uint32_t prevChannel = m_Esc.lastChannel;
    if (m_Esc.ShouldRelookup())
    {
        const bool hadAdapter = m_Esc.found;      // 上一轮有没有可发 Escape 的适配器（没有时通道结果是自己造的）
        LUID found = {};
        const bool bFound = FindOurGpuLuid(&found);
        rkidd::EscLuidValue old = {};
        const rkidd::EscAdapterLog what = m_Esc.OnLookup(bFound, EscLuidOf(found), &old);
        // 写原因：这次为什么去查（对象是 DXGI 适配器表，字段是 LUID）。
        char why[64];
        if (!hadAdapter) { _snprintf_s(why, sizeof(why), _TRUNCATE, "no adapter has been found yet"); }
        else { _snprintf_s(why, sizeof(why), _TRUNCATE, "the 0xE03 channel failed with 0x%08x", (unsigned)prevChannel); }
        if (what == rkidd::EscAdapterLog::Found)
        {
            char olu[23], nlu[23];
            LuidToStr(LuidOfEsc(old), olu);
            LuidToStr(found, nlu);
            IddLog("VMON 0xE03 adapter %s -> %s (looked up because %s)", olu, nlu, why);
        }
        else if (what == rkidd::EscAdapterLog::NotFound)
        {
            IddLog("VMON 0xE03 adapter not found (%s; no DXGI adapter is a hardware render adapter answering 0xE03; "
                   "the same result is counted, not logged again)", why);
        }
    }

    DispStateRead r;
    if (!m_Esc.found)
    {
        r.channel = STATUS_NOT_FOUND;                       // ntstatus.h：没有可发 Escape 的适配器
        r.why = "no render adapter of this GPU to send 0xE03 to";
    }
    else
    {
        // 连接变化通知按这个适配器注册（LUID 变了 = GPU 设备重启，重建；失败按间隔重试）。
        EnsureVmonNotify(LuidOfEsc(m_Esc.luid));
        r = ReadDispState(LuidOfEsc(m_Esc.luid));
    }
    // 下一次要不要重新枚举看这一次的通道结果：通了就不查，失败就再查一次。
    m_Esc.lastChannel = (uint32_t)r.channel;
    uint64_t took = 0;
    {
        std::lock_guard<std::mutex> lock(m_VmonWorkLock);
        m_SampleResult = r;
        m_SampleAdapterFound = m_Esc.found;
        m_SampleAdapter = LuidOfEsc(m_Esc.luid);
        m_Sample.OnDone();
        took = m_SampleWork.Complete(GetTickCount64());
    }
    m_SampleDone.notify_all();
    if (took != 0) { IddLog("VMON 0xE03 sample finished after %llu ms", (unsigned long long)took); }
}

// 一次对账：先按配置对账（两种 Presence 下都做；刚切成 Presence 1 时这里清掉序号），Presence 1 时再取本周期的
// 0xE03 读数决定整组去留。配置对账在等读数之前做，0xE03 卡住不耽误配置生效。
void IndirectDeviceContext::VmonTick()
{
    VmonConfigTick();
    DispStateRead r;
    bool found = false;
    LUID adapter = {};
    {
        std::unique_lock<std::mutex> lock(m_VmonWorkLock);
        if (m_Vmon.presence != rkidd::kPresenceNoPhysical)
        {
            m_Sample.Invalidate();   // Presence 0：之前的读数作废，切回 1 时重新连读两次再到达
            return;
        }
        // 等本周期的采样，最多 kSampleWaitMs。超时就按"没有新读数"处理：上面的配置已经生效，掩码保持上一次判断。
        m_SampleDone.wait_for(lock, std::chrono::milliseconds(rkidd::kSampleWaitMs),
                              [this] { return m_Sample.Fresh() || !m_SampleWork.running; });
        if (!m_Sample.Take()) { return; }
        r = m_SampleResult;
        found = m_SampleAdapterFound;
        adapter = m_SampleAdapter;
    }
    // 设备已开始离开 D0：这一段之后要请求首选渲染适配器（IddCxAdapterSetRenderAdapter）并按掩码到达 / 离开，
    // 都是退出之后不应再开始的新工作。采样被跳过时也在这里返回（对账因 !m_SampleWork.running 醒来）。
    if (m_D0State.load() != (int)D0State::InD0)
    {
        IddLog("VMON reconcile stopped: D0 exit has begun while waiting for the 0xE03 sample "
               "(no 0xE03 decision, no render adapter request, no IddCx call)");
        return;
    }
    // 初始化时没找到、现在找到、还没报任何显示器：一并记为我们的 GPU 并换渲染适配器。
    // 已有显示器时只更新 m_Esc：换渲染适配器归交换链分配那条路径。
    if (found && !AnyMonitorReported())
    {
        bool late = false;
        rkidd::RecoveryStage stage = rkidd::RecoveryStage::Gpu;
        {
            std::lock_guard<std::mutex> lock(m_PolicyLock);
            if (!m_bOurFound) { m_OurLuid = adapter; m_bOurFound = true; late = true; }
            stage = m_Recovery.stage;
        }
        if (late)
        {
            char lu[23];
            LuidToStr(adapter, lu);
            IddLog("VMON render adapter found late: %s (recovery stage %s)", lu, rkidd::RecoveryStageName(stage));
            // 只有还在 Gpu 阶段时才把首选渲染适配器改为本 GPU；已在 Warp 或 Critical 阶段时保持（RequestRenderAdapter 在锁内重核）。
            (void)RequestRenderAdapter(RenderTarget::Gpu, "found late by the 0xE03 poll");
        }
    }

    if (!r.ok)
    {
        const uint32_t key = (r.channel != 0) ? (uint32_t)r.channel : (uint32_t)r.inner;
        if (m_Vmon.OnReadFailed(key))
        {
            IddLog("VMON 0xE03 read failed channel=0x%08x inner=0x%08x (%s): keeping the last decision (%s); the same result is counted, not logged again",
                   (unsigned)r.channel, (unsigned)r.inner, r.why, m_Vmon.reported ? "reported" : "not reported");
        }
        return;
    }

    const uint32_t recovered = m_Vmon.OnReadOk();
    if (recovered != 0) { IddLog("VMON 0xE03 readable again after %u failed reads", recovered); }

    bool evaluated = false;
    const rkidd::VmonAction action = m_Vmon.OnPoll(true, r.mask, r.seq, &evaluated);
    if (action == rkidd::VmonAction::Pending)
    {
        // 只看到一次掩码 0，等下一次检测确认（离开不去抖，掩码非 0 立刻离开）。
        IddLog("VMON arrival pending (connected mask 0x%08x seq %u): confirm on the next check", (unsigned)r.mask,
               (unsigned)r.seq);
    }
    else if (action == rkidd::VmonAction::Arrive)
    {
        IddLog("VMON arrival (connected mask 0x%08x)", (unsigned)r.mask);
        (void)ApplySlotPlan(true, false);      // Presence 1 时整组按 Count 到达
    }
    else if (action == rkidd::VmonAction::Depart)
    {
        IddLog("VMON departure (connected mask 0x%08x)", (unsigned)r.mask);
        (void)ApplySlotPlan(false, false);     // 整组离开
    }
    else if (evaluated)
    {
        IddLog("VMON 0xE03 connected mask 0x%08x seq %u: no change (%s)", (unsigned)r.mask, (unsigned)r.seq,
               m_Vmon.reported ? "reported" : "not reported");
    }
}

#pragma endregion

#pragma region IndirectMonitorContext impl

NTSTATUS IndirectMonitorContext::AssignSwapChain(IDDCX_SWAPCHAIN SwapChain, LUID RenderAdapter, HANDLE NewFrameEvent)
{
    const DWORD tid = GetCurrentThreadId();
    char lu[23];
    LuidToStr(RenderAdapter, lu);
    IddLog("ASSIGN_SWAPCHAIN RenderAdapterLuid=%s tid=%u (enter) slot=%u swapchain=%p", lu, tid, (unsigned)m_Slot,
           SwapChain);   // 行首供判据匹配
    // 这台已在离开（对账线程已决定调 IddCxMonitorDeparture）。开发板 -Count 1：离开途中系统给这台
    // 新派交换链，派链回调还没返回时 IddCxMonitorDeparture 已同步调过 UNASSIGN；回调返回后 IddCx 直接回收这条链、
    // 不再发 UNASSIGN。所以不起线程、不删、不建设备，回成功。线程留在原处，由对账线程等它退出。
    if (IsRetired())
    {
        IddLog("ASSIGN_SWAPCHAIN slot=%u swapchain=%p ignored: the monitor is departing (no thread, no WdfObjectDelete; "
               "IddCxMonitorDeparture reclaims it) tid=%u (exit)", (unsigned)m_Slot, SwapChain, tid);
        return STATUS_SUCCESS;
    }
    // IddCx 在派链回调期间持这台显示器的临界区，旧线程删交换链要进同一个临界区。所以不等旧线程，
    // 交给设备上下文；旧线程看到停止方是 reassign，不再碰它的交换链（rkidd::ThreadDeletesSwapChain）。
    StopAndHandOff(rkidd::StopBy::Reassign);

    // 渲染失败恢复：动作由分级状态机 rkidd::RecoveryPolicy 决定（依据 learn "EvtIddCxMonitorAssignSwapChain Error Handling"
    // 的分级表，见 idd_render_policy.h 开头），这里只执行。本 GPU 与 WARP 的 LUID 在锁内一次取齐（别台的派链回调与
    // 轮询的"晚找到"会改它们）。渲染适配器不是记下的本 GPU 时按 IsOurGpuLuid 重新枚举判断：GPU 重启后的新实例由此认出。
    IndirectDeviceContext* const pDev = m_pDeviceContext;
    const IndirectDeviceContext::AdapterSnapshot snap = pDev->SnapshotAdapters();
    rkidd::AssignInput in;
    in.luid = LuidKey(RenderAdapter);
    in.renderIsWarp = snap.warpFound && LuidEq(RenderAdapter, snap.warp);
    in.renderIsOurGpu = !in.renderIsWarp && ((snap.oursFound && LuidEq(RenderAdapter, snap.ours)) || IsOurGpuLuid(RenderAdapter));
    in.canUseWarp = pDev->CanUseWarp(snap.warpFound);
    in.nowMs = GetTickCount64();
    in.slot = m_Slot;

    struct Facts
    {
        rkidd::RecoveryStage stage;
        uint32_t instances, perHost, failures, abandons, recycles;
    };
    const auto facts = [pDev, this]() {
        const rkidd::RecoveryPolicy& p = pDev->m_Recovery;
        return Facts{ p.stage, p.book.instances, p.book.perHost, p.failures.failures, p.abandons[m_Slot], p.record.recycles };
    };
    rkidd::AssignDecision d;
    Facts f;
    bool bRebind = false;
    LUID oldOurs = {};
    {
        std::lock_guard<std::mutex> lock(pDev->m_PolicyLock);
        d = pDev->m_Recovery.OnAssign(in);
        // GPU 实例更换：GPU 设备重启后以新 LUID 出现，系统把交换链派到新 LUID，"本 GPU"还是旧 LUID。账本记新实例与
        // 改写"本 GPU"在同一临界区里：别台的取帧线程按"本 GPU"判断跨宿主计数，不会在两步之间读到旧 LUID。
        if (d.action == rkidd::AssignAction::AcceptNewGpu && (!pDev->m_bOurFound || !LuidEq(RenderAdapter, pDev->m_OurLuid)))
        {
            oldOurs = pDev->m_OurLuid;
            pDev->m_OurLuid = RenderAdapter;
            pDev->m_bOurFound = true;
            bRebind = true;
        }
        f = facts();
    }
    const char* const kind = in.renderIsWarp ? "warp" : (in.renderIsOurGpu ? "our-gpu" : "other-hardware");

    // 执行"不接收"的动作。返回 true 时 *pStatus 是派链回调的返回值；GiveUp 写原因后返回 false，调用方仍然接收。
    // 回 ABANDON 时交换链不归本驱动，不删。
    const auto refuse = [&](const rkidd::AssignDecision& dec, const Facts& now, NTSTATUS* pStatus) -> bool {
        // 能不能改用软件适配器的三项输入也写上：原因为 no-software-adapter 时由它们看出是哪一项不满足。
        char ctx[400];
        int used = _snprintf_s(ctx, sizeof(ctx), _TRUNCATE,
                    "render adapter %s (%s) cause=%s: stage %s, failures %u on this adapter, gpu instances %u (per host %u), "
                    "abandons %u on this slot; warp_found=%d no_set_render_adapter=%d set_render_available=%d", lu, kind,
                    rkidd::StageCauseName(dec.cause), rkidd::RecoveryStageName(now.stage), (unsigned)now.failures,
                    (unsigned)now.instances, (unsigned)now.perHost, (unsigned)now.abandons, (int)snap.warpFound,
                    (int)pDev->m_bNoSetRenderAdapter, (int)(IDD_IS_FUNCTION_AVAILABLE(IddCxAdapterSetRenderAdapter) ? 1 : 0));
        // 等待改派期间的放弃与等待超时：再写已等了多久、其间放弃了几次（各台合计）。
        if (used > 0 && (dec.cause == rkidd::StageCause::WaitingForWarp || dec.cause == rkidd::StageCause::StillOnGpu))
        {
            (void)_snprintf_s(ctx + used, sizeof(ctx) - (size_t)used, _TRUNCATE,
                              "; software adapter requested %llu ms ago (wait limit %llu ms), %u abandons on hardware adapters while waiting",
                              (unsigned long long)dec.waitedMs, (unsigned long long)rkidd::kWarpSwitchWaitMs,
                              (unsigned)dec.waitAbandons);
        }
        switch (dec.action)
        {
        case rkidd::AssignAction::Abandon:
            if (dec.cause == rkidd::StageCause::WaitingForWarp)
            {
                // 等系统改派：同一台只写第一次的原因行，之后只计数（改派到达时写总数）。
                if (dec.firstForSlot)
                {
                    IddLog("ABANDON_SWAPCHAIN slot=%u swapchain=%p %s; not counted as a failure or toward this slot's abandon "
                           "limit, IddCxAdapterSetRenderAdapter not called again (same target); later abandons of this slot while "
                           "waiting are counted, not logged tid=%u (exit)", (unsigned)m_Slot, SwapChain, ctx, tid);
                }
            }
            else
            {
                IddLog("ABANDON_SWAPCHAIN #%u slot=%u swapchain=%p %s tid=%u (exit)", (unsigned)now.abandons, (unsigned)m_Slot,
                       SwapChain, ctx, tid);
            }
            pDev->OnAbandon();
            *pStatus = STATUS_GRAPHICS_INDIRECT_DISPLAY_ABANDON_SWAPCHAIN;
            return true;
        case rkidd::AssignAction::AbandonToWarp:
            (void)pDev->RequestRenderAdapter(IndirectDeviceContext::RenderTarget::Warp, rkidd::StageCauseName(dec.cause));
            IddLog("RENDER_FALLBACK_WARP + ABANDON_SWAPCHAIN slot=%u swapchain=%p %s; the OS recreates the swapchain on WARP, "
                   "hardware-adapter swapchains until then are abandoned without counting (wait limit %llu ms) tid=%u (exit)",
                   (unsigned)m_Slot, SwapChain, ctx, (unsigned long long)rkidd::kWarpSwitchWaitMs, tid);
            pDev->OnAbandon();
            *pStatus = STATUS_GRAPHICS_INDIRECT_DISPLAY_ABANDON_SWAPCHAIN;
            return true;
        case rkidd::AssignAction::ReportCritical:
            pDev->ReportCritical(dec.critical, dec.recycle, ctx);
            // IddCxReportCriticalError 没有结束宿主时才走到这里：此后状态机处于 Critical，仍然接收；这一条回 ABANDON 让系统重建。
            *pStatus = STATUS_GRAPHICS_INDIRECT_DISPLAY_ABANDON_SWAPCHAIN;
            return true;
        case rkidd::AssignAction::GiveUp:
            IddLog("RECOVER_GIVEUP %s, reason %s: %u host recycles within %llu min already (UMDF restart budget); not recycling, "
                   "swapchains are accepted from now on (restart the virtual display device by hand)", ctx,
                   rkidd::CriticalReasonName(dec.critical), (unsigned)now.recycles,
                   (unsigned long long)(rkidd::kRecycleWindowMs / 60000));
            pDev->PersistHostRecord();
            return false;
        case rkidd::AssignAction::Accept:
        case rkidd::AssignAction::AcceptNewGpu:
            return false;
        }
        return false;
    };
    if (d.warpArrived)
    {
        IddLog("RECOVER_WARP_ARRIVED slot=%u render adapter %s: the first swapchain on the software adapter %llu ms after it was "
               "requested; %u swapchains on hardware adapters were abandoned while waiting (not counted)", (unsigned)m_Slot, lu,
               (unsigned long long)d.waitedMs, (unsigned)d.waitAbandons);
    }
    NTSTATUS refused = STATUS_SUCCESS;
    if (refuse(d, f, &refused)) { return refused; }

    if (d.action == rkidd::AssignAction::AcceptNewGpu)
    {
        // "本 GPU"已在上面的临界区里改为新实例；首选渲染适配器随之改为它（learn IddCxAdapterSetRenderAdapter：可随时调用）。
        // 是否仍在 Gpu 阶段由 RequestRenderAdapter 在锁内重核。
        if (bRebind)
        {
            char olu[23];
            LuidToStr(oldOurs, olu);
            IddLog("RENDER_REBIND gpu instance #%u: ours %s -> %s", (unsigned)f.instances, olu, lu);
            (void)pDev->RequestRenderAdapter(IndirectDeviceContext::RenderTarget::Gpu, "new gpu instance");
        }
        else
        {
            IddLog("GPU_INSTANCE #%u luid=%s (gpu_instances_per_host=%u, 0 = no limit)", (unsigned)f.instances, lu, (unsigned)f.perHost);
        }
    }

    ComPtr<ID3D11Device> Device;
    D3D_FEATURE_LEVEL fl = (D3D_FEATURE_LEVEL)0;
    HRESULT hr = CreateD3D11OnLuid(RenderAdapter, &Device, &fl);
    IddLog("CREATE_DEVICE render-luid hr=0x%08x fl=0x%x", (unsigned)hr, (unsigned)fl);
    if (SUCCEEDED(hr) && Device.Get())
    {
        // 失败注入（软件键 InjectWarpDeviceFailures）：软件适配器上建成的设备按失败处理，走下面与真实失败相同的入口。
        bool injected = false;
        uint32_t left = 0;
        {
            std::lock_guard<std::mutex> lock(pDev->m_PolicyLock);
            injected = pDev->m_WarpInject.Take(in.renderIsWarp);
            left = pDev->m_WarpInject.remaining;
        }
        if (injected)
        {
            Device.Reset();
            hr = E_FAIL;
            IddLog("INJECT CREATE_DEVICE on the software adapter %s slot=%u treated as failed (hr=0x%08x, InjectWarpDeviceFailures: "
                   "%u left since the adapter init)", lu, (unsigned)m_Slot, (unsigned)hr, (unsigned)left);
        }
    }
    if (FAILED(hr) || !Device.Get())
    {
        // 渲染适配器上建不了设备是派链回调里的 DirectX 错误：按 learn "EvtIddCxMonitorAssignSwapChain Error Handling"
        // 回 ABANDON 交回系统重试，不改在别的适配器上建设备（交换链的表面在渲染适配器上，别的设备打不开）。
        // 记一次失败，按状态机回 ABANDON 或进入下一阶段。Critical 阶段也只能回 ABANDON：没有设备不能接收。
        {
            std::lock_guard<std::mutex> lock(pDev->m_PolicyLock);
            d = pDev->m_Recovery.OnNoDevice(in);
            f = facts();
        }
        if (d.action == rkidd::AssignAction::Accept || d.action == rkidd::AssignAction::AcceptNewGpu ||
            d.action == rkidd::AssignAction::GiveUp)
        {
            if (d.action == rkidd::AssignAction::GiveUp) { (void)refuse(d, f, &refused); }
            d.action = rkidd::AssignAction::Abandon;
            d.cause = rkidd::StageCause::NoDevice;
        }
        (void)refuse(d, f, &refused);
        return refused;
    }

    const Install installed = InstallProcessor(std::make_shared<SwapChainProcessor>(SwapChain, RenderAdapter, Device.Get(), NewFrameEvent,
                                                                                   m_pDeviceContext, m_Slot));
    if (installed == Install::StartFailed)
    {
        // 没有线程取帧：不接收，按状态机回 ABANDON（计入同一个放弃计数）或进入下一阶段。
        {
            std::lock_guard<std::mutex> lock(pDev->m_PolicyLock);
            d = pDev->m_Recovery.OnThreadStartFailed(in);
            f = facts();
        }
        if (d.action == rkidd::AssignAction::Accept || d.action == rkidd::AssignAction::AcceptNewGpu ||
            d.action == rkidd::AssignAction::GiveUp)
        {
            if (d.action == rkidd::AssignAction::GiveUp) { (void)refuse(d, f, &refused); }
            d.action = rkidd::AssignAction::Abandon;
            d.cause = rkidd::StageCause::ThreadFailed;
        }
        (void)refuse(d, f, &refused);
        return refused;
    }
    if (installed == Install::Retired)
    {
        // 建设备期间（约 250 ms）对账线程决定让这台离开：同开头"已在离开"的处理
        IddLog("ASSIGN_SWAPCHAIN slot=%u swapchain=%p ignored: the monitor began departing during this ASSIGN "
               "(no thread, no WdfObjectDelete; IddCxMonitorDeparture reclaims it) tid=%u (exit)", (unsigned)m_Slot,
               SwapChain, tid);
        return STATUS_SUCCESS;
    }
    IddLog("ASSIGN_SWAPCHAIN accepted, device on render-adapter (render adapter %s, stage %s, teardowns=%u) tid=%u (exit)",
           kind, rkidd::RecoveryStageName(f.stage), (unsigned)f.failures, tid);
    return STATUS_SUCCESS;
}

void IndirectMonitorContext::UnassignSwapChain()
{
    const DWORD tid = GetCurrentThreadId();
    IddLog("UNASSIGN_SWAPCHAIN enter tid=%u slot=%u", tid, (unsigned)m_Slot);
    // UNASSIGN 回调不持显示器临界区（开发板：回调期间线程删链立即返回；离开途中同步调的 UNASSIGN
    // 在派链回调持锁时照样进来），所以这里等线程。第一个停止方是 UNASSIGN 或线程已先认领时由线程删链，
    // 回调返回前句柄有效（IddSampleDriver 同法）。等完再调 OnUnassign：线程的 OnSwapChainEnded 在它前面。
    StopAndWait(rkidd::StopBy::Unassign);
    m_pDeviceContext->OnUnassign();     // OS 主动收回取到过帧的交换链，看门狗不计时
    IddLog("UNASSIGN_SWAPCHAIN exit tid=%u", tid);
}

#pragma endregion

#pragma region DDI callbacks

// 从 monitor 对象取这一台自己的模式副本。取不到（对象没挂上下文）时用缺省值，
// 模式回调因此总有模式可报。副本在创建时写入，之后不再改：定时器线程改配置不碰这里。
static const rkidd::ModeConfig& ModeOfMonitor(IDDCX_MONITOR MonitorObject)
{
    auto* pWrapper = WdfObjectGet_MonitorContextWrapper(MonitorObject);
    if (pWrapper != nullptr && pWrapper->pContext != nullptr) { return pWrapper->pContext->Mode(); }
    static const rkidd::ModeConfig s_Default;
    return s_Default;
}

_Use_decl_annotations_
NTSTATUS IddAdapterInitFinished(IDDCX_ADAPTER AdapterObject, const IDARG_IN_ADAPTER_INIT_FINISHED* pInArgs)
{
    auto* pWrapper = WdfObjectGet_DeviceContextWrapper(AdapterObject);
    IndirectDeviceContext* pCtx = pWrapper->pContext;
    IddLog("ADAPTER_INIT_FINISHED status=0x%08x", (unsigned)pInArgs->AdapterInitStatus);
    if (!NT_SUCCESS(pInArgs->AdapterInitStatus)) { return STATUS_SUCCESS; }

    IDARG_OUT_GETVERSION Ver = {};
    NTSTATUS vs = IddCxGetVersion(&Ver);
    IddLog("IDDCX_VERSION query=0x%08x version=0x%08x", (unsigned)vs, (unsigned)Ver.IddCxVersion);

    // 虚拟显示器的启用策略、台数与首选模式（模块文档见 docs/virtual-display/config/）。
    // 值在设备的硬件键里，跟设备实例走；旧版本放在机器级键，能写时第一次读到就搬进来，
    // 不能写时不写迁移标记、每次读都对缺的值回退旧位置。
    // 键或值不存在按缺省（Presence 1、Count 1）；其它读失败、值或类型不对也按缺省，各写一行原因。
    // 这里读到的值只是初始化用的起点：2 秒定时器每周期重读，改值不停用设备（VmonConfigTick）。
    {
        const VmonConfigRead cfg = ReadVmonConfig(pCtx->m_WdfDevice);
        pCtx->m_Vmon.presence = cfg.presence.presence;
        pCtx->m_Vmon.count = cfg.count.count;
        pCtx->m_Mode = cfg.mode;   // EDID 不在这里生成：每台创建时按自己的台号生成一份（CreateMonitor）
        LogVmonConfigRead(cfg);
        // 定时器拿它比较，只在读到的值真的变了时写 observed 行。定时器还没启动，不用加锁。
        pCtx->m_LatestConfig = cfg;
    }

    // 软件键 NoSetRenderAdapter（HKR in DDInstall = 软件键，与 rk3588disp.inf 的软件键写法同一约定；
    // UMDF 读法 WdfDeviceOpenRegistryKey + PLUGPLAY_REGKEY_DRIVER + KEY_READ，learn 该 API 页）
    {
        WDFKEY key = nullptr;
        NTSTATUS rs = WdfDeviceOpenRegistryKey(pCtx->m_WdfDevice, PLUGPLAY_REGKEY_DRIVER, KEY_READ, WDF_NO_OBJECT_ATTRIBUTES, &key);
        if (NT_SUCCESS(rs))
        {
            DECLARE_CONST_UNICODE_STRING(NoSetName, L"NoSetRenderAdapter");
            pCtx->m_bNoSetRenderAdapter = ReadSoftwareKeyDword(key, &NoSetName, "NoSetRenderAdapter", 0) != 0;
            DECLARE_CONST_UNICODE_STRING(SysName, L"UseSystemBuffer");   // 系统内存帧（缺省 0 = 表面路径）
            pCtx->m_bUseSystemBuffer = ReadSoftwareKeyDword(key, &SysName, "UseSystemBuffer", 0) != 0;
            DECLARE_CONST_UNICODE_STRING(GpuPerHostName, L"GpuInstancesPerHost");   // 缺省 3，0 = 不限
            const uint32_t perHost = ReadSoftwareKeyDword(key, &GpuPerHostName, "GpuInstancesPerHost",
                                                          rkidd::kDefaultGpuInstancesPerHost);
            // 失败注入：只用于在开发板上验证"软件适配器上失败 → 报严重错误 → 换宿主"的路径，缺省不存在 = 0 = 关。
            // 每次适配器初始化（新宿主、D0 再进入）从这个值重新计；install-idd.ps1 安装时删掉它。
            DECLARE_CONST_UNICODE_STRING(InjectName, L"InjectWarpDeviceFailures");
            const uint32_t inject = ReadSoftwareKeyDword(key, &InjectName, "InjectWarpDeviceFailures", 0);
            {
                std::lock_guard<std::mutex> lock(pCtx->m_PolicyLock);   // 账本的其余字段都在这把锁下读写
                pCtx->m_Recovery.book.perHost = perHost;
                pCtx->m_WarpInject.remaining = inject;
            }
            if (inject != 0)
            {
                IddLog("INJECT InjectWarpDeviceFailures=%u: the next %u D3D device creations on the software adapter are treated "
                       "as failures (test switch for the recovery path; delete the value after the test)", (unsigned)inject,
                       (unsigned)inject);
            }
            WdfRegistryClose(key);
        }
        else
        {
            IddLog("REG_SWITCH open software key failed 0x%08x", (unsigned)rs);
        }
    }

    // DXGI 枚举只写日志；选卡由 FindOurGpuLuid / FindWarpLuid 决定（判据见二者的注释）。
    // DXGI 缺省枚举看不到 ComputeOnly/MCDM 适配器。本函数下文只用这里的局部结果，不再读设备上下文里的字段。
    LUID ours = {}, warp = {};
    bool bOurs = false, bWarp = false;
    {
        ComPtr<IDXGIFactory5> factory;
        HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
        if (FAILED(hr)) { IddLog("ADAPTER_ENUM factory failed hr=0x%08x", (unsigned)hr); }
        else
        {
            for (UINT i = 0; ; i++)
            {
                ComPtr<IDXGIAdapter1> adapter;
                HRESULT hr2 = factory->EnumAdapters1(i, &adapter);
                if (FAILED(hr2)) { break; }
                DXGI_ADAPTER_DESC1 desc = {};
                adapter->GetDesc1(&desc);
                char name[130];
                WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name), nullptr, nullptr);
                char alu[23];
                LuidToStr(desc.AdapterLuid, alu);
                D3DKMT_ADAPTERTYPE kt = {};
                NTSTATUS knt = QueryKmtAdapterType(desc.AdapterLuid, &kt);
                IddLog("ADAPTER_ENUM [%u] luid=%s flags=0x%x vram=%llu desc='%s' kmt_nt=0x%08x render=%u display=%u soft=%u indirect=%u computeonly=%u",
                       i, alu, (unsigned)desc.Flags, (unsigned long long)desc.DedicatedVideoMemory, name, (unsigned)knt,
                       kt.RenderSupported, kt.DisplaySupported, kt.SoftwareDevice, kt.IndirectDisplayDevice, kt.ComputeOnly);
            }
        }
        bOurs = FindOurGpuLuid(&ours);
        bWarp = FindWarpLuid(&warp);
        {
            // 这几个字段的读写一律持 m_PolicyLock（见字段的注释）。此时定时器还没启动（FinishInit 末尾才启动），
            // 新适配器上还没有显示器与派链回调；D0 再进入时，上一次 D0 退出已停下定时器、等完各台的取帧线程。
            std::lock_guard<std::mutex> lock(pCtx->m_PolicyLock);
            pCtx->m_OurLuid = ours;
            pCtx->m_bOurFound = bOurs;
            pCtx->m_WarpLuid = warp;
            pCtx->m_bWarpFound = bWarp;
        }
        char olu[23], wlu[23];
        LuidToStr(ours, olu);
        LuidToStr(warp, wlu);
        IddLog("RENDER_SELECT ours=%s luid=%s / warp=%s luid=%s (first DXGI match; a failed D3DKMT type query counts as a match)",
               bOurs ? "found" : "no", olu, bWarp ? "found" : "no", wlu);
    }

    // 初始化已经选到我们的 GPU 时，0xE03 的适配器从这里起步，首次轮询不再重新枚举。
    // 不预置的话第一次轮询必写一行 "adapter 00000000:00000000 -> <LUID> (looked up because no adapter has been found yet)"，
    // 上板判据第 8 步要的是真正换 LUID 的那一行，这行会被读成"晚找到"。没找到才留空，由第一次轮询按晚找到处理。
    // 定时器在 FinishInit 末尾才启动，这里写 m_Esc 不与轮询线程重叠，不需要锁。
    pCtx->m_Esc = rkidd::EscAdapterFromInit(bOurs, EscLuidOf(ours));

    // 跨宿主记录：读 host_state.txt。记录的 GPU 就是本次找到的本 GPU、且连续 kHostBudgetN 个宿主没取到首帧时，
    // 本宿主从 Warp 阶段开始，避免宿主陷入"启动即失败"的循环被 UMDF 停用。LUID 不同（重启后 LUID 变了）时从 Gpu 阶段开始。
    {
        rkidd::HostRecord rec;
        const bool had = ReadHostRecord(&rec);
        bool startOnWarp = false;
        rkidd::RecoveryStage stage = rkidd::RecoveryStage::Gpu;
        {
            std::lock_guard<std::mutex> lock(pCtx->m_PolicyLock);
            startOnWarp = pCtx->m_Recovery.OnHostStart(rec, bOurs, LuidKey(ours), pCtx->CanUseWarp(bWarp), GetTickCount64());
            stage = pCtx->m_Recovery.stage;
        }
        const ULONGLONG nowMs = GetTickCount64();
        char flu[23];
        LuidToStr(LUID{ (DWORD)(rec.gpuLuid & 0xffffffffu), (LONG)(rec.gpuLuid >> 32) }, flu);
        IddLog("HOST_STATE %s: gpu=%s hosts_without_frame=%u (N=%u) recycles=%u last=%llu s ago -> %u counted in the %llu min window "
               "(max %u; a reboot or %llu min resets it); recovery stage %s",
               had ? "read" : "none (no file: first host since install)", flu, (unsigned)rec.hostsWithoutFrame,
               (unsigned)rkidd::kHostBudgetN, (unsigned)rec.recycles,
               (unsigned long long)(nowMs >= rec.recycleTickMs ? (nowMs - rec.recycleTickMs) / 1000 : 0),
               (unsigned)rkidd::EffectiveRecycles(rec.recycles, rec.recycleTickMs, nowMs),
               (unsigned long long)(rkidd::kRecycleWindowMs / 60000), (unsigned)rkidd::kMaxRecyclesPerWindow,
               (unsigned long long)(rkidd::kRecycleWindowMs / 60000), rkidd::RecoveryStageName(stage));
        if (startOnWarp)
        {
            IddLog("BUDGET_FALLBACK %u consecutive hosts got no frame on %s: this host starts on WARP", (unsigned)rec.hostsWithoutFrame,
                   flu);
        }
        else if (bOurs && rec.gpuLuid == LuidKey(ours) && rec.hostsWithoutFrame >= rkidd::kHostBudgetN)
        {
            IddLog("BUDGET_FALLBACK wanted (%u consecutive hosts without a frame) but no software adapter can be requested "
                   "(warp found %d, NoSetRenderAdapter=%d): this host stays on the GPU", (unsigned)rec.hostsWithoutFrame,
                   (int)bWarp, (int)pCtx->m_bNoSetRenderAdapter);
        }

        // 首选渲染适配器在加显示器之前设（learn IddCxAdapterSetRenderAdapter 的 Remarks："It is recommended that if possible
        // for the driver to make this call before adding any monitors"）。本 GPU 找不到时不调，由系统自己配。
        using RenderTarget = IndirectDeviceContext::RenderTarget;
        if (stage == rkidd::RecoveryStage::Warp) { (void)pCtx->RequestRenderAdapter(RenderTarget::Warp, "cross-host budget at host start"); }
        else if (bOurs) { (void)pCtx->RequestRenderAdapter(RenderTarget::Gpu, "adapter init"); }
        else
        {
            IddLog("SET_RENDER_ADAPTER not called: no adapter of this GPU visible to DXGI (MCDM/ComputeOnly is not "
                   "enumerated; the OS picks on its own)");
        }
    }

    pCtx->FinishInit();
    return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS IddAdapterCommitModes(IDDCX_ADAPTER AdapterObject, const IDARG_IN_COMMITMODES* pInArgs)
{
    // 记下有没有活动路径（IddCx.h 的 IDDCX_PATH_FLAGS_ACTIVE）；路径不活动时看门狗不换宿主。
    auto* pWrapper = WdfObjectGet_DeviceContextWrapper(AdapterObject);
    IndirectDeviceContext* pCtx = (pWrapper ? pWrapper->pContext : nullptr);
    UINT active = 0;
    for (UINT i = 0; pInArgs->pPaths && i < pInArgs->PathCount; i++)
    {
        if (pInArgs->pPaths[i].Flags & IDDCX_PATH_FLAGS_ACTIVE) { active++; }
    }
    IddLog("COMMIT_MODES paths=%u active=%u", pInArgs->PathCount, active);
    if (pCtx) { pCtx->OnCommitModes(active != 0); }
    return STATUS_SUCCESS;
}

// 三个模式回调共用的一趟计划与一行日志。日志格式见 docs/virtual-display/config/modes/README.md。
static rkidd::ModeListPlan PlanModeListAndLog(const rkidd::ModeConfig& m, uint32_t inputCount)
{
    const rkidd::ModeListPlan plan = rkidd::PlanModeList(m, inputCount);
    if (plan.action == rkidd::ModeListAction::TooSmall)
    {
        IddLog("MODE_LIST buffer too small (in=%u, need %u)", inputCount, plan.count);
    }
    else
    {
        IddLog("MODE_LIST count=%u preferred=%u (%ux%u@%u)", plan.count, plan.preferred, m.width, m.height, m.refresh);
    }
    return plan;
}

_Use_decl_annotations_
NTSTATUS IddParseMonitorDescription(const IDARG_IN_PARSEMONITORDESCRIPTION* pInArgs, IDARG_OUT_PARSEMONITORDESCRIPTION* pOutArgs)
{
    // 显示器描述是我们自己生成的 EDID，也就是这台在创建时存下的副本；
    // 解析它的首选时序（第一详细时序描述符）报一个模式。这个回调没有显示器对象，取不到上下文，只能看传进来的这块。
    // 防御性处理：没有 EDID 时 OS 不调这里（走 GetDefaultDescriptionModes）；EDID 不认得时按缺省模式报，
    // 不让虚拟显示器因解析失败而没有模式。
    const rkidd::EdidTiming t = rkidd::ParseEdidPreferredMode(static_cast<const uint8_t*>(pInArgs->MonitorDescription.pData),
                                                             pInArgs->MonitorDescription.DataSize);
    // 首选模式从 EDID 的第一个详细时序解出，模式表按它生成。
    rkidd::ModeConfig m;
    if (t.ok) { m.width = t.width; m.height = t.height; m.refresh = t.refresh; }
    else if (pInArgs->MonitorDescription.DataSize != 0)
    {
        IddLog("PARSE_MONITOR_DESCRIPTION rejected: EDID size=%u why: %s; reporting the default mode",
               pInArgs->MonitorDescription.DataSize, t.why);
    }
    IddLog("PARSE_MONITOR_DESCRIPTION size=%u in=%u mode=%ux%u@%u",
           pInArgs->MonitorDescription.DataSize, pInArgs->MonitorModeBufferInputCount, m.width, m.height, m.refresh);
    const rkidd::ModeListPlan plan = PlanModeListAndLog(m, pInArgs->MonitorModeBufferInputCount);
    pOutArgs->MonitorModeBufferOutputCount = plan.count;
    if (plan.action != rkidd::ModeListAction::Fill)
    {
        return (plan.action == rkidd::ModeListAction::TooSmall) ? STATUS_BUFFER_TOO_SMALL : STATUS_SUCCESS;
    }
    rkidd::ModeEntry list[rkidd::kMaxModeListCount];
    (void)rkidd::BuildModeList(m, list, plan.count, nullptr);
    for (uint32_t i = 0; i < plan.count; i++)
    {
        pInArgs->pMonitorModes[i] = CreateIddCxMonitorMode(list[i].width, list[i].height, list[i].refresh,
                                                          IDDCX_MONITOR_MODE_ORIGIN_MONITORDESCRIPTOR);
    }
    pOutArgs->PreferredMonitorModeIdx = plan.preferred;
    return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS IddMonitorGetDefaultModes(IDDCX_MONITOR MonitorObject, const IDARG_IN_GETDEFAULTDESCRIPTIONMODES* pInArgs, IDARG_OUT_GETDEFAULTDESCRIPTIONMODES* pOutArgs)
{
    // 正常走不到这（带 EDID 时 OS 调 ParseMonitorDescription）；留作防御路径，模式同样按配置报整张表。
    const rkidd::ModeConfig& m = ModeOfMonitor(MonitorObject);
    IddLog("DEFAULT_MODES in=%u mode=%ux%u@%u", pInArgs->DefaultMonitorModeBufferInputCount, m.width, m.height, m.refresh);
    const rkidd::ModeListPlan plan = PlanModeListAndLog(m, pInArgs->DefaultMonitorModeBufferInputCount);
    pOutArgs->DefaultMonitorModeBufferOutputCount = plan.count;
    if (plan.action != rkidd::ModeListAction::Fill)
    {
        return (plan.action == rkidd::ModeListAction::TooSmall) ? STATUS_BUFFER_TOO_SMALL : STATUS_SUCCESS;
    }
    rkidd::ModeEntry list[rkidd::kMaxModeListCount];
    (void)rkidd::BuildModeList(m, list, plan.count, nullptr);
    for (uint32_t i = 0; i < plan.count; i++)
    {
        pInArgs->pDefaultMonitorModes[i] = CreateIddCxMonitorMode(list[i].width, list[i].height, list[i].refresh,
                                                                 IDDCX_MONITOR_MODE_ORIGIN_DRIVER);
    }
    pOutArgs->PreferredMonitorModeIdx = plan.preferred;
    return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS IddMonitorQueryModes(IDDCX_MONITOR MonitorObject, const IDARG_IN_QUERYTARGETMODES* pInArgs, IDARG_OUT_QUERYTARGETMODES* pOutArgs)
{
    // 目标模式与监视器模式出自同一个纯函数、同一种刷新率写法（整数与 /1），否则系统取交集会漏项。
    const rkidd::ModeConfig& m = ModeOfMonitor(MonitorObject);
    IddLog("QUERY_TARGET_MODES in=%u mode=%ux%u@%u", pInArgs->TargetModeBufferInputCount, m.width, m.height, m.refresh);
    const rkidd::ModeListPlan plan = PlanModeListAndLog(m, pInArgs->TargetModeBufferInputCount);
    pOutArgs->TargetModeBufferOutputCount = plan.count;
    if (plan.action != rkidd::ModeListAction::Fill)
    {
        return (plan.action == rkidd::ModeListAction::TooSmall) ? STATUS_BUFFER_TOO_SMALL : STATUS_SUCCESS;
    }
    rkidd::ModeEntry list[rkidd::kMaxModeListCount];
    (void)rkidd::BuildModeList(m, list, plan.count, nullptr);
    for (uint32_t i = 0; i < plan.count; i++)
    {
        pInArgs->pTargetModes[i] = CreateIddCxTargetMode(list[i].width, list[i].height, list[i].refresh);
    }
    return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS IddMonitorAssignSwapChain(IDDCX_MONITOR MonitorObject, const IDARG_IN_SETSWAPCHAIN* pInArgs)
{
    auto* pWrapper = WdfObjectGet_MonitorContextWrapper(MonitorObject);
    if (pWrapper == nullptr || pWrapper->pContext == nullptr)
    {
        // 显示器上下文已在清理回调里删掉：不起线程、不删交换链，回成功（回 ABANDON 以外的错误码 IddCx 会结束宿主）
        IddLog("ASSIGN_SWAPCHAIN monitor=%p swapchain=%p ignored: no monitor context (already cleaned up)", MonitorObject,
               pInArgs->hSwapChain);
        return STATUS_SUCCESS;
    }
    return pWrapper->pContext->AssignSwapChain(pInArgs->hSwapChain, pInArgs->RenderAdapterLuid, pInArgs->hNextSurfaceAvailable);
}

_Use_decl_annotations_
NTSTATUS IddMonitorUnassignSwapChain(IDDCX_MONITOR MonitorObject)
{
    auto* pWrapper = WdfObjectGet_MonitorContextWrapper(MonitorObject);
    const DWORD tid = GetCurrentThreadId();
    IddLog("EVT_UNASSIGN_SWAPCHAIN tid=%u", tid);
    if (pWrapper == nullptr || pWrapper->pContext == nullptr)
    {
        IddLog("UNASSIGN_SWAPCHAIN monitor=%p ignored: no monitor context (already cleaned up)", MonitorObject);
        return STATUS_SUCCESS;
    }
    pWrapper->pContext->UnassignSwapChain();
    return STATUS_SUCCESS;
}

#pragma endregion

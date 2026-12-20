/*
 * gpu-win/mesa/tests/opmprobe/opmprobe.c：OPM 初始化探针
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：DSP-PROT-OPM
 *
 * 用途：回答"应用在本驱动上做 OPM 初始化会得到哪个错误码"。内核对 OPM 的四个
 * 版本一律回 STATUS_NOT_SUPPORTED，这是微软对不支持 OPM 的驱动的规定；但微软
 * 文档没写应用侧这时拿到什么码，只能实际调一遍记录。探针枚举桌面上的显示器，
 * 对 OPM 与 COPP 两种语义各调一次 OPMGetVideoOutputsFromHMONITOR，再对每个
 * 输出调 IOPMVideoOutput::StartInitialization，只记证书长度。不开窗口、不碰
 * 注册表、不画任何东西，会话 0 与会话 1 都能跑（会话 0 没有桌面显示器）。
 *
 * 与真实 OPM 应用的差别：应用拿到输出后要调 FinishInitialization 做密钥交换，
 * 那一步要证书里的公钥；探针只看"初始化能不能起步"，走到密钥交换没有意义，
 * 所以只调 StartInitialization，成功时只记证书长度并立即释放证书缓冲。
 *
 * "本驱动"的判据：显示器所属适配器的 LUID 等于选中的 LUID。选中的 LUID 只有一处
 * 来源：缺省路径取选适配器的结果（公共规则在 tests\common\adapterpick.h），给了
 * -luid 时是点名的那个。两种路径用一个比较（adpick_judge_own），ours 行的 reason=
 * 写这个比较的结果（LUID 相同或不同），不复用选适配器的理由。
 *
 * 适配器的挑法与 d3d11probe 等四个探针一致：先按 D3DKMT_ADAPTERTYPE 排除间接显示
 * 设备（虚拟显示器那个）与不支持渲染的，再挑说明含 RK3588 且 VendorId=0x50434b52
 * 的，序号最小的一个。显示器与适配器的对应用 D3DKMTOpenAdapterFromGdiDisplayName
 * （显示器的 GDI 设备名 \\.\DISPLAYn → 适配器 LUID）；查不到时打状态码并退回按
 * 说明名含 RK3588 的老判据（不丢覆盖面）；没有选中的适配器时全部判为别人的。
 *
 * 输出（英文）：
 *   OPM mon=<i> dev=<设备名> adapter="<说明>" luid=<hi>:<lo> ours=<0|1> reason=<判 ours 的依据>
 *        vos=<opm|copp> get=0x<hr> (<名字>) outputs=<n>
 *   OPM mon=<i> vos=<opm|copp> out=<k> start=0x<hr> (<名字>) certlen=<n>
 *   TEST opm_not_initialized PASS|FAIL|SKIP
 *   RESULT monitors=<n> ours=<n> outputs=<n> started=<n> exit=<码>
 * 判据：本驱动的显示器上没有一个输出 StartInitialization 成功为 PASS；有成功
 * 说明系统或哪一层给了 OPM 出口，判 FAIL，要回收内核日志查 QueryInterface 行；
 * 桌面上没有本驱动的显示器（电脑上通常如此）为 SKIP。
 *
 * 错误码打名字：标准 HRESULT 六个，加 winerror.h 从 0xC0262500 起的
 * OPM/COPP/PVP 段（SDK 10.0.26100.0）；表外的码打 unknown。应用拿到的码是本
 * 探针要记录的结论，打名字免得对照头文件。
 *
 * 退出码：0 = PASS 或 SKIP；1 = FAIL；2 = 桌面上没有显示器（会话 0 里就是这样）；
 *         3 = CoInitializeEx 失败（不用 1，1 已表示 FAIL）；64 = 用法错。
 * 用法：opmprobe [-luid <hi>:<lo>] [-h]
 * 编译：mesa/tests/build-tests.ps1 -Arch arm64|x64（clang-cl /W4 /WX，
 *       链 dxva2.lib user32.lib ole32.lib dxgi.lib gdi32.lib）
 */

#include <windows.h>
#include <initguid.h> /* IID_IDXGIFactory1 要在本 TU 里定义（不链 dxguid.lib） */
/* opmapi.h 引用 D3DFORMAT、D3DPOOL 与 IDirect3DDevice9，先包含 d3d9.h；新 SDK 没有 dxva2.h 总括头 */
#include <d3d9.h>
#include <opmapi.h>
#include <dxgi.h> /* 枚举适配器（说明、厂商号、LUID） */
#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 要 NTSTATUS（windows.h 不给） */
#endif
#include <d3dkmthk.h> /* D3DKMT* 在 gdi32 导出，已链 gdi32.lib */

#include <stdio.h>
#include <string.h>

/* 缺省选适配器的公共规则（纯函数，不调任何系统接口）。
 * include 路径由 build-tests.ps1 加（-I mesa\tests\common）。 */
#include "adapterpick.h"

#define PROBE_VERSION "1.2 (adapter-pick, 2026-11-03, TST-BRD-PROBE.T2)"

#define PROBE_MAX_MONITORS 16
#define ADAPTER_DESC_MAX 128

typedef struct {
    HMONITOR hmon;
    WCHAR dev[CCHDEVICENAME];
    WCHAR adapter[ADAPTER_DESC_MAX];
    char reason[96]; /* 这个显示器是否属于本驱动的理由 */
    int ours;
} MONITOR;

/* 缺省选适配器用的适配器信息（DXGI 枚举出来的）。 */
typedef struct {
    char desc[160];
    UINT vendor;
    UINT luid_high;
    UINT luid_low;
    UINT type_bits;    /* D3DKMT_ADAPTERTYPE 的位 */
    int type_ok;       /* 类型查询是否成功 */
    ULONG type_status; /* 失败时的状态码 */
} pick_adapter;

typedef struct {
    HRESULT hr;
    const char *name;
} HRNAME;

static const HRNAME g_hrNames[] = {
    { S_OK, "S_OK" },
    { E_FAIL, "E_FAIL" },
    { E_INVALIDARG, "E_INVALIDARG" },
    { E_NOTIMPL, "E_NOTIMPL" },
    { E_UNEXPECTED, "E_UNEXPECTED" },
    { E_OUTOFMEMORY, "E_OUTOFMEMORY" },
    /* winerror.h 0xC0262500 起的 OPM/COPP/PVP 段，SDK 10.0.26100.0 */
    { ERROR_GRAPHICS_OPM_NOT_SUPPORTED, "ERROR_GRAPHICS_OPM_NOT_SUPPORTED" },
    { ERROR_GRAPHICS_COPP_NOT_SUPPORTED, "ERROR_GRAPHICS_COPP_NOT_SUPPORTED" },
    { ERROR_GRAPHICS_OPM_INVALID_ENCRYPTED_PARAMETERS, "ERROR_GRAPHICS_OPM_INVALID_ENCRYPTED_PARAMETERS" },
    { ERROR_GRAPHICS_OPM_NO_VIDEO_OUTPUTS_EXIST, "ERROR_GRAPHICS_OPM_NO_VIDEO_OUTPUTS_EXIST" },
    { ERROR_GRAPHICS_OPM_INTERNAL_ERROR, "ERROR_GRAPHICS_OPM_INTERNAL_ERROR" },
    { ERROR_GRAPHICS_OPM_INVALID_HANDLE, "ERROR_GRAPHICS_OPM_INVALID_HANDLE" },
    { ERROR_GRAPHICS_PVP_INVALID_CERTIFICATE_LENGTH, "ERROR_GRAPHICS_PVP_INVALID_CERTIFICATE_LENGTH" },
    { ERROR_GRAPHICS_OPM_SPANNING_MODE_ENABLED, "ERROR_GRAPHICS_OPM_SPANNING_MODE_ENABLED" },
    { ERROR_GRAPHICS_OPM_THEATER_MODE_ENABLED, "ERROR_GRAPHICS_OPM_THEATER_MODE_ENABLED" },
    { ERROR_GRAPHICS_PVP_HFS_FAILED, "ERROR_GRAPHICS_PVP_HFS_FAILED" },
    { ERROR_GRAPHICS_OPM_INVALID_SRM, "ERROR_GRAPHICS_OPM_INVALID_SRM" },
    { ERROR_GRAPHICS_OPM_OUTPUT_DOES_NOT_SUPPORT_HDCP, "ERROR_GRAPHICS_OPM_OUTPUT_DOES_NOT_SUPPORT_HDCP" },
    { ERROR_GRAPHICS_OPM_OUTPUT_DOES_NOT_SUPPORT_ACP, "ERROR_GRAPHICS_OPM_OUTPUT_DOES_NOT_SUPPORT_ACP" },
    { ERROR_GRAPHICS_OPM_OUTPUT_DOES_NOT_SUPPORT_CGMSA, "ERROR_GRAPHICS_OPM_OUTPUT_DOES_NOT_SUPPORT_CGMSA" },
    { ERROR_GRAPHICS_OPM_HDCP_SRM_NEVER_SET, "ERROR_GRAPHICS_OPM_HDCP_SRM_NEVER_SET" },
    { ERROR_GRAPHICS_OPM_RESOLUTION_TOO_HIGH, "ERROR_GRAPHICS_OPM_RESOLUTION_TOO_HIGH" },
    { ERROR_GRAPHICS_OPM_ALL_HDCP_HARDWARE_ALREADY_IN_USE, "ERROR_GRAPHICS_OPM_ALL_HDCP_HARDWARE_ALREADY_IN_USE" },
    { ERROR_GRAPHICS_OPM_VIDEO_OUTPUT_NO_LONGER_EXISTS, "ERROR_GRAPHICS_OPM_VIDEO_OUTPUT_NO_LONGER_EXISTS" },
    { ERROR_GRAPHICS_OPM_SESSION_TYPE_CHANGE_IN_PROGRESS, "ERROR_GRAPHICS_OPM_SESSION_TYPE_CHANGE_IN_PROGRESS" },
    { ERROR_GRAPHICS_OPM_VIDEO_OUTPUT_DOES_NOT_HAVE_COPP_SEMANTICS, "ERROR_GRAPHICS_OPM_VIDEO_OUTPUT_DOES_NOT_HAVE_COPP_SEMANTICS" },
    { ERROR_GRAPHICS_OPM_INVALID_INFORMATION_REQUEST, "ERROR_GRAPHICS_OPM_INVALID_INFORMATION_REQUEST" },
    { ERROR_GRAPHICS_OPM_DRIVER_INTERNAL_ERROR, "ERROR_GRAPHICS_OPM_DRIVER_INTERNAL_ERROR" },
    { ERROR_GRAPHICS_OPM_VIDEO_OUTPUT_DOES_NOT_HAVE_OPM_SEMANTICS, "ERROR_GRAPHICS_OPM_VIDEO_OUTPUT_DOES_NOT_HAVE_OPM_SEMANTICS" },
    { ERROR_GRAPHICS_OPM_SIGNALING_NOT_SUPPORTED, "ERROR_GRAPHICS_OPM_SIGNALING_NOT_SUPPORTED" },
    { ERROR_GRAPHICS_OPM_INVALID_CONFIGURATION_REQUEST, "ERROR_GRAPHICS_OPM_INVALID_CONFIGURATION_REQUEST" },
};

static MONITOR g_mon[PROBE_MAX_MONITORS];
static int g_monCount;

/* 适配器列表与选法结果 */
static pick_adapter g_ada[ADPICK_MAX_ADAPTERS];
static int g_adaCount;
static adpick_result g_pick;
/* 选中的 LUID：缺省路径取 g_pick 选中的适配器，给了 -luid 时是点名的那个。
 * 判每个显示器属于谁只看这一个值。 */
static adpick_luid g_selLuid;
static LUID g_wantLuid;
static int g_haveLuid;

static const char *
HrName(HRESULT hr)
{
    size_t i;

    for (i = 0; i < sizeof(g_hrNames) / sizeof(g_hrNames[0]); i++) {
        if (g_hrNames[i].hr == hr)
            return g_hrNames[i].name;
    }
    return "unknown";
}

static const char *
VosName(OPM_VIDEO_OUTPUT_SEMANTICS vos)
{
    return vos == OPM_VOS_OPM_SEMANTICS ? "opm" : "copp";
}

static BOOL CALLBACK
MonEnum(HMONITOR hmon, HDC hdc, LPRECT rc, LPARAM lp)
{
    MONITORINFOEXW mi;
    (void)hdc;
    (void)rc;
    (void)lp;

    if (g_monCount >= PROBE_MAX_MONITORS)
        return FALSE;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hmon, (LPMONITORINFO)&mi))
        return TRUE;
    g_mon[g_monCount].hmon = hmon;
    lstrcpynW(g_mon[g_monCount].dev, mi.szDevice, CCHDEVICENAME);
    g_monCount++;
    return TRUE;
}

/*
 * 找显示器所属适配器的说明：EnumDisplayDevicesW 不带设备名时枚举的是适配器，
 * DeviceName 形如 \\.\DISPLAY1，与显示器的 szDevice 同名。同名条目可能残留
 * 旧的，首选挂在桌面上（ATTACHED_TO_DESKTOP）的那一份。
 */
static void
LookupAdapter(const WCHAR *dev, WCHAR *adapter, int cap)
{
    DISPLAY_DEVICEW dd;
    DWORD i;

    adapter[0] = L'\0';
    for (i = 0; ; i++) {
        memset(&dd, 0, sizeof(dd));
        dd.cb = sizeof(dd);
        if (!EnumDisplayDevicesW(NULL, i, &dd, 0))
            break;
        if (wcscmp(dd.DeviceName, dev) != 0)
            continue;
        if (adapter[0] == L'\0' || (dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP))
            lstrcpynW(adapter, dd.DeviceString, cap);
        if (dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)
            break;
    }
}

/* 查适配器类型（D3DKMT_ADAPTERTYPE）；成功返回 0 并给出类型位，
 * 失败返回状态码。查不到不排除该适配器，只把状态码带出去打一行原因。 */
static ULONG
PickAdapterType(LUID luid, UINT *bits)
{
    D3DKMT_OPENADAPTERFROMLUID oa;
    D3DKMT_ADAPTERTYPE at;
    D3DKMT_QUERYADAPTERINFO q;
    D3DKMT_CLOSEADAPTER ca;
    NTSTATUS st, st_at;

    memset(&oa, 0, sizeof(oa));
    oa.AdapterLuid = luid;
    st = D3DKMTOpenAdapterFromLuid(&oa);
    if (st != 0)
        return (ULONG)st;
    memset(&at, 0, sizeof(at));
    memset(&q, 0, sizeof(q));
    q.hAdapter = oa.hAdapter;
    q.Type = KMTQAITYPE_ADAPTERTYPE;
    q.pPrivateDriverData = &at;
    q.PrivateDriverDataSize = (UINT)sizeof(at);
    st_at = D3DKMTQueryAdapterInfo(&q);
    memset(&ca, 0, sizeof(ca));
    ca.hAdapter = oa.hAdapter;
    D3DKMTCloseAdapter(&ca);
    if (st_at != 0)
        return (ULONG)st_at;
    *bits = at.Value;
    return 0;
}

/* 显示器的 GDI 设备名（\\.\DISPLAYn）→ 适配器 LUID。
 * 成功返回 1，失败返回 0 并给出状态码。 */
static int
MonitorAdapterLuid(const WCHAR *dev, LUID *luid, ULONG *status)
{
    D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME oa;
    D3DKMT_CLOSEADAPTER ca;
    NTSTATUS st;

    memset(&oa, 0, sizeof(oa));
    lstrcpynW(oa.DeviceName, dev, 32);
    st = D3DKMTOpenAdapterFromGdiDisplayName(&oa);
    if (st != 0) {
        *status = (ULONG)st;
        return 0;
    }
    *luid = oa.AdapterLuid;
    memset(&ca, 0, sizeof(ca));
    ca.hAdapter = oa.hAdapter;
    D3DKMTCloseAdapter(&ca);
    *status = 0;
    return 1;
}

/* 枚举适配器、查类型、按公共规则选，并打原因行。
 * 给了 -luid 时不走排除规则（选中的 LUID 就是点名的那个）。 */
static void
PickAdapter(void)
{
    IDXGIFactory1 *factory = NULL;
    adpick_adapter in[ADPICK_MAX_ADAPTERS];
    int i;

    g_adaCount = 0;
    g_selLuid.high = 0;
    g_selLuid.low = 0;
    g_selLuid.have = 0;
    if (g_haveLuid) {
        g_selLuid.high = (uint32_t)g_wantLuid.HighPart;
        g_selLuid.low = (uint32_t)g_wantLuid.LowPart;
        g_selLuid.have = 1;
    }
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory)) || factory == NULL) {
        printf("NOTE: CreateDXGIFactory1 failed; the adapter list is empty\n");
        return;
    }
    for (i = 0; i < ADPICK_MAX_ADAPTERS; i++) {
        IDXGIAdapter1 *ad = NULL;
        DXGI_ADAPTER_DESC1 desc;
        char name[160];

        if (factory->lpVtbl->EnumAdapters1(factory, (UINT)i, &ad) != S_OK || ad == NULL)
            break;
        memset(&desc, 0, sizeof(desc));
        ad->lpVtbl->GetDesc1(ad, &desc);
        memset(&g_ada[g_adaCount], 0, sizeof(g_ada[0]));
        {
            int n = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, (int)sizeof(name), NULL, NULL);
            if (n <= 0)
                name[0] = 0;
        }
        snprintf(g_ada[g_adaCount].desc, sizeof(g_ada[0].desc), "%s", name);
        g_ada[g_adaCount].vendor = desc.VendorId;
        g_ada[g_adaCount].luid_high = (UINT)desc.AdapterLuid.HighPart;
        g_ada[g_adaCount].luid_low = (UINT)desc.AdapterLuid.LowPart;
        if (!g_haveLuid) {
            ULONG st_type = PickAdapterType(desc.AdapterLuid, &g_ada[g_adaCount].type_bits);
            g_ada[g_adaCount].type_ok = (st_type == 0);
            g_ada[g_adaCount].type_status = st_type;
        }
        printf("    adapter[%d]: \"%s\" vendor=0x%04x luid=0x%08x:0x%08x\n", g_adaCount, g_ada[g_adaCount].desc,
               g_ada[g_adaCount].vendor, g_ada[g_adaCount].luid_high, g_ada[g_adaCount].luid_low);
        g_adaCount++;
        ad->lpVtbl->Release(ad);
    }
    factory->lpVtbl->Release(factory);

    if (g_haveLuid) {
        printf("    SELECT adapter by -luid: luid=0x%08x:0x%08x (no exclusion rules)\n",
               (unsigned)g_wantLuid.HighPart, (unsigned)g_wantLuid.LowPart);
        return;
    }
    for (i = 0; i < g_adaCount && i < ADPICK_MAX_ADAPTERS; i++) {
        in[i].desc = g_ada[i].desc;
        in[i].vendor_id = g_ada[i].vendor;
        in[i].luid_high = g_ada[i].luid_high;
        in[i].luid_low = g_ada[i].luid_low;
        in[i].type_bits = g_ada[i].type_bits;
        in[i].type_query_ok = g_ada[i].type_ok;
        in[i].type_query_status = g_ada[i].type_status;
    }
    /* 选中的 LUID 只从选法结果取一次；每个显示器都与它比较，不另存下标 */
    adpick_select(in, g_adaCount, &g_pick);
    g_selLuid = adpick_selected_luid(in, &g_pick);
    for (i = 0; i < g_adaCount && i < ADPICK_MAX_ADAPTERS; i++) {
        const char *kind = (i == g_pick.chosen) ? "SELECT"
                           : (g_pick.reason[i] == ADPICK_R_CANDIDATE) ? "NOTE" : "EXCLUDE";
        char tbuf[16];
        if (g_ada[i].type_ok)
            snprintf(tbuf, sizeof(tbuf), "0x%04x", g_ada[i].type_bits);
        else
            snprintf(tbuf, sizeof(tbuf), "?");
        if (g_pick.repeat[i] == 1) {
            printf("    %s adapter[%d]: \"%s\" luid=0x%08x:0x%08x type=%s reason=%s\n", kind, i, g_ada[i].desc,
                   g_ada[i].luid_high, g_ada[i].luid_low, tbuf,
                   adpick_reason_text(g_pick.reason[i], g_ada[i].type_ok));
        } else {
            printf("    %s adapter[%d]: \"%s\" luid=0x%08x:0x%08x type=%s reason=same as adapter[%d] (%d)\n", kind, i,
                   g_ada[i].desc, g_ada[i].luid_high, g_ada[i].luid_low, tbuf, g_pick.first_of_reason[i],
                   g_pick.repeat[i]);
        }
        if (!g_ada[i].type_ok) {
            printf("    NOTE adapter[%d]: \"%s\" luid=0x%08x:0x%08x adapter type query failed 0x%08lx\n", i,
                   g_ada[i].desc, g_ada[i].luid_high, g_ada[i].luid_low, (unsigned long)g_ada[i].type_status);
        }
    }
}

static int
RunProbe(void)
{
    /* OPM 语义在前：它是应用的主路，COPP 是旧协议的兼容路 */
    static const OPM_VIDEO_OUTPUT_SEMANTICS vosTab[2] = { OPM_VOS_OPM_SEMANTICS, OPM_VOS_COPP_SEMANTICS };
    int i, v, anyOurs = 0, startedOnOurs = 0;
    int oursCount = 0, exitCode;
    unsigned long outputsTotal = 0, startedTotal = 0;

    for (i = 0; i < g_monCount; i++) {
        LUID mluid;
        ULONG st_luid = 0;
        adpick_luid mon;
        adpick_own own;
        int name_match;
        const char *reason;

        LookupAdapter(g_mon[i].dev, g_mon[i].adapter, ADAPTER_DESC_MAX);
        /* 显示器所属的适配器用 LUID 认（显示器的 GDI 设备名 → 适配器 LUID），
         * 这样才能把间接显示设备（虚拟显示器）的显示器与 GPU 的分开。 */
        memset(&mluid, 0, sizeof(mluid));
        mon.high = 0;
        mon.low = 0;
        mon.have = 0;
        if (MonitorAdapterLuid(g_mon[i].dev, &mluid, &st_luid)) {
            mon.high = (uint32_t)mluid.HighPart;
            mon.low = (uint32_t)mluid.LowPart;
            mon.have = 1;
        }
        name_match = (wcsstr(g_mon[i].adapter, L"RK3588") != NULL);
        /* 缺省路径与 -luid 用同一个选中的 LUID 判；两个 LUID 有一个未知时退回
         * 按说明名含 RK3588 的老判据，理由里写明退的是哪一边。 */
        own = adpick_judge_own(mon, g_selLuid);
        switch (own) {
        case ADPICK_OWN_SAME:
            g_mon[i].ours = 1;
            snprintf(g_mon[i].reason, sizeof(g_mon[i].reason),
                     "luid 0x%08x:0x%08x is the selected adapter", mon.high, mon.low);
            break;
        case ADPICK_OWN_OTHER:
            g_mon[i].ours = 0;
            snprintf(g_mon[i].reason, sizeof(g_mon[i].reason),
                     "luid 0x%08x:0x%08x is not the selected adapter 0x%08x:0x%08x", mon.high, mon.low,
                     g_selLuid.high, g_selLuid.low);
            break;
        case ADPICK_OWN_NO_MONITOR_LUID:
            g_mon[i].ours = name_match;
            snprintf(g_mon[i].reason, sizeof(g_mon[i].reason),
                     "monitor adapter luid query failed 0x%08lx, name rule: %s", (unsigned long)st_luid,
                     name_match ? "RK3588 in adapter name" : "no RK3588 in adapter name");
            break;
        case ADPICK_OWN_NO_SELECTION:
        default:
            /* 没选到适配器时不能判"本驱动"，与原有退路一致：全部显示器视为别人的 */
            g_mon[i].ours = 0;
            snprintf(g_mon[i].reason, sizeof(g_mon[i].reason), "no adapter selected, so no monitor is ours");
            break;
        }
        reason = g_mon[i].reason;
        if (g_mon[i].ours) {
            oursCount++;
            anyOurs = 1;
        }
        for (v = 0; v < 2; v++) {
            OPM_VIDEO_OUTPUT_SEMANTICS vos = vosTab[v];
            ULONG n = 0, k;
            IOPMVideoOutput **outs = NULL;
            HRESULT hr = OPMGetVideoOutputsFromHMONITOR(g_mon[i].hmon, vos, &n, &outs);

            printf("OPM mon=%d dev=%ls adapter=\"%ls\" luid=0x%08x:0x%08x ours=%d reason=%s vos=%s "
                   "get=0x%08lx (%s) outputs=%lu\n",
                   i + 1, g_mon[i].dev, g_mon[i].adapter, (unsigned)mluid.HighPart, (unsigned)mluid.LowPart,
                   g_mon[i].ours, reason, VosName(vos), (unsigned long)hr, HrName(hr), (unsigned long)n);
            if (hr != S_OK || outs == NULL)
                continue;
            outputsTotal += n;
            for (k = 0; k < n; k++) {
                OPM_RANDOM_NUMBER rn;
                BYTE *cert = NULL;
                ULONG certlen = 0;
                HRESULT hs = outs[k]->lpVtbl->StartInitialization(outs[k], &rn, &cert, &certlen);

                if (hs == S_OK) {
                    /* 只记证书长度，缓冲立即释放；不打证书内容，不做密钥交换 */
                    CoTaskMemFree(cert);
                    startedTotal++;
                    if (g_mon[i].ours)
                        startedOnOurs = 1;
                }
                printf("OPM mon=%d vos=%s out=%lu start=0x%08lx (%s) certlen=%lu\n",
                       i + 1, VosName(vos), (unsigned long)k, (unsigned long)hs,
                       HrName(hs), hs == S_OK ? (unsigned long)certlen : 0UL);
                outs[k]->lpVtbl->Release(outs[k]);
            }
            CoTaskMemFree(outs);
        }
    }

    if (!anyOurs) {
        printf("TEST opm_not_initialized SKIP\n");
        exitCode = 0;
    } else {
        printf("TEST opm_not_initialized %s\n", startedOnOurs ? "FAIL" : "PASS");
        exitCode = startedOnOurs ? 1 : 0;
    }
    printf("RESULT monitors=%d ours=%d outputs=%lu started=%lu exit=%d\n",
           g_monCount, oursCount, outputsTotal, startedTotal, exitCode);
    return exitCode;
}

static void
Usage(void)
{
    printf("opmprobe %s\n", PROBE_VERSION);
    printf("no window, no registry, draws nothing; only calls the OPM initialization chain\n");
    printf("usage:\n");
    printf("  opmprobe [-luid <hi>:<lo>]\n");
    printf("      enumerate the monitors on this desktop, ask for OPM video outputs with\n");
    printf("      OPM and COPP semantics (OPMGetVideoOutputsFromHMONITOR), then call\n");
    printf("      StartInitialization on every output and record the certificate length;\n");
    printf("      FinishInitialization is never called\n");
    printf("      default adapter: adapter type first (indirect display devices and adapters\n");
    printf("      without render support are excluded), then Description contains RK3588 and\n");
    printf("      VendorId=0x50434b52; the lowest index wins. -luid picks the adapter by LUID\n");
    printf("      (no exclusion rules)\n");
    printf("  opmprobe -h\n");
    printf("      print this usage\n");
    printf("exit codes: 0 pass or skip, 1 test failed, 2 no monitors (run in session 1),\n");
    printf("            3 CoInitializeEx failed, 64 usage error\n");
}

int
main(int argc, char **argv)
{
    int i, rc;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            Usage();
            return 0;
        }
        if (!strcmp(argv[i], "-luid") && i + 1 < argc) {
            unsigned long long hi = 0, lo = 0;
            if (sscanf(argv[++i], "%llx:%llx", &hi, &lo) != 2) {
                printf("ERROR: -luid takes <hi>:<lo> in hex (got \"%s\")\n", argv[i]);
                return 64;
            }
            g_wantLuid.HighPart = (LONG)hi;
            g_wantLuid.LowPart = (DWORD)lo;
            g_haveLuid = 1;
            continue;
        }
        printf("ERROR: unknown option \"%s\" (see -h)\n", argv[i]);
        return 64;
    }

    printf("opmprobe %s\n", PROBE_VERSION);

    /* dxva2 在内部建 COM 对象；先初始化 COM，免得把 CO_E_NOT_INITIALIZED 误记成驱动的回答 */
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) {
        printf("ERROR: CoInitializeEx failed\n");
        return 3;
    }
    /* 先按公共规则选适配器（间接显示设备排除），再判每个显示器算不算本驱动的 */
    PickAdapter();
    EnumDisplayMonitors(NULL, NULL, MonEnum, 0);
    if (g_monCount == 0) {
        printf("no monitors (run in session 1)\n");
        CoUninitialize();
        return 2;
    }
    rc = RunProbe();
    CoUninitialize();
    return rc;
}

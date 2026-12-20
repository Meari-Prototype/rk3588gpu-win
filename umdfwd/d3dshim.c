/*
 * d3dshim.c：注册名 rk3588gpu_umd.dll 的 ARM64X 垫片。同一份源码编 ARM64 与 ARM64EC
 * 两次（见 shimcore.h），实体的全部导出由本模块实现（不再是转发项）：当前 49 个，实体带 D3D9
 * 入口 OpenAdapter 时 50 个。本文件把两种都写上，导出表面由 .def（按实体导出名生成）挑：
 * 实体没有 OpenAdapter 时 .def 不列它，链接器就不把它写进导出表。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：D3D-LOAD-FWD
 *
 * 为什么用垫片而不用纯转发：纯转发的转发串只写"模块.名字"，目标由加载器按模块名找，进程里已有
 * 同名模块时直接复用它，不管它在哪个目录（见 docs/d3d-umd/loading/forwarder/platform.md）。
 * 驱动包原地升级后 dwm 这类长寿命进程还钉着旧驱动库目录里的 rk3588gpu_umd_arm64.dll，设备重启
 * 时新目录的转发 DLL 取到的仍是旧件（开发板实测的驱动安装日志写出 pinned 警告）：
 *   日志：WARNING: still running the previous ARM64 UMD (pinned; the new forwarder resolves
 *   （接上行）rk3588gpu_umd_arm64 by module name): dwm pid 3924: ...\rk3588gpu_umd.inf_arm64_f22e34790f56cd18\rk3588gpu_umd_arm64.DLL
 * 垫片按自己所在目录的全路径 LoadLibraryExW(LOAD_WITH_ALTERED_SEARCH_PATH) 装实体（shimcore.h），
 * 全路径与已装载的旧件不同时加载器另装一份（电脑上核过：同一基名两个目录先后按全路径装，
 * 两个模块句柄不同、各执行各自的代码；GetModuleHandleW(基名) 仍回先装的那份）。所以设备重建时
 * 用上新驱动库目录的实体，诊断行写清实体全路径，旧件留在进程里直到进程退出。
 *
 * 49 个导出的原型：
 *   2 个开适配器入口，原型按 WDK 的 d3d10umddi.h 写全（mesa 的
 *   src/gallium/frontends/d3d10umd/Adapter.cpp 的 OpenAdapter10 与 OpenAdapter10_2）：
 *     HRESULT APIENTRY OpenAdapter10(D3D10DDIARG_OPENADAPTER *pOpenData);
 *     HRESULT APIENTRY OpenAdapter10_2(D3D10DDIARG_OPENADAPTER *pOpenData);
 *   47 个 D3DKMT 入口，原型逐条按 SDK 的 shared/d3dkmthk.h：都是
 *   NTSTATUS APIENTRY 名字(<一个指针>)，指针指向各自命名的 D3DKMT_* 结构（下表第二个字段）。
 *   运行时通过这些入口问适配器信息、建设备、提交命令，实体里它们落到 gdi32 的同一批桩。
 *   结构内容本模块不用（只转指针），所以只声明不透明的结构类型，不引 WDK 头文件（本机没装 WDK）
 *   也不用 SDK 的 d3dkmthk.h（它依赖 WDK 的 d3dkmddi.h，直接包含编不过）。
 *   第 50 个是 D3D9 入口 OpenAdapter（WDK 的 d3dumddi.h：HRESULT APIENTRY
 *   OpenAdapter(D3DDDIARG_OPENADAPTER *pOpenData)），只在实体导出它时才进导出表；缺它不是故障——
 *   不是每份 mesa 都带 D3D9（见 docs/d3d9/loading/open-adapter/README.md）。
 *
 * 实体缺失时各导出的失败值：两个开适配器入口（含 D3D9 的 OpenAdapter）回 E_FAIL（0x80004005），
 * 47 个 D3DKMT 入口回 STATUS_UNSUCCESSFUL（0xC0000001）。都是各接口的失败值，运行时据此回落到
 * 不支持/WARP。
 */
#include "shimcore.h"

/* SDK 的 NTSTATUS 是 32 位有符号整数，由 WDK 的 ntdef.h 定义；本机只装 SDK 不装 WDK，winnt.h 里
 * 只有 STATUS_* 常量，所以按同一个类型写一份，名字加前缀避免将来引入 WDK 头时撞名。 */
typedef LONG RK_NTSTATUS;

#define RK_STATUS_UNSUCCESSFUL ((RK_NTSTATUS)0xC0000001L)
#define RK_E_FAIL ((HRESULT)0x80004005L)

/* 47 个 D3DKMT 入口：第二个字段是该入口在 SDK 里取的结构（shared/d3dkmthk.h，逐条核过）。 */
#define RK_D3DKMT_EXPORTS(X) \
    X(D3DKMT_ACQUIREKEYEDMUTEX, D3DKMTAcquireKeyedMutex) \
    X(D3DKMT_CLOSEADAPTER, D3DKMTCloseAdapter) \
    X(D3DKMT_CONFIGURESHAREDRESOURCE, D3DKMTConfigureSharedResource) \
    X(D3DKMT_CREATEALLOCATION, D3DKMTCreateAllocation) \
    X(D3DKMT_CREATEALLOCATION, D3DKMTCreateAllocation2) \
    X(D3DKMT_CREATECONTEXT, D3DKMTCreateContext) \
    X(D3DKMT_CREATEDEVICE, D3DKMTCreateDevice) \
    X(D3DKMT_CREATEKEYEDMUTEX, D3DKMTCreateKeyedMutex) \
    X(D3DKMT_CREATESYNCHRONIZATIONOBJECT, D3DKMTCreateSynchronizationObject) \
    X(D3DKMT_CREATESYNCHRONIZATIONOBJECT2, D3DKMTCreateSynchronizationObject2) \
    X(D3DKMT_DESTROYALLOCATION, D3DKMTDestroyAllocation) \
    X(D3DKMT_DESTROYCONTEXT, D3DKMTDestroyContext) \
    X(D3DKMT_DESTROYDEVICE, D3DKMTDestroyDevice) \
    X(D3DKMT_DESTROYKEYEDMUTEX, D3DKMTDestroyKeyedMutex) \
    X(D3DKMT_DESTROYSYNCHRONIZATIONOBJECT, D3DKMTDestroySynchronizationObject) \
    X(D3DKMT_ESCAPE, D3DKMTEscape) \
    X(D3DKMT_GETCONTEXTSCHEDULINGPRIORITY, D3DKMTGetContextSchedulingPriority) \
    X(D3DKMT_GETDEVICESTATE, D3DKMTGetDeviceState) \
    X(D3DKMT_GETDISPLAYMODELIST, D3DKMTGetDisplayModeList) \
    X(D3DKMT_GETMULTISAMPLEMETHODLIST, D3DKMTGetMultisampleMethodList) \
    X(D3DKMT_GETRUNTIMEDATA, D3DKMTGetRuntimeData) \
    X(D3DKMT_GETSHAREDPRIMARYHANDLE, D3DKMTGetSharedPrimaryHandle) \
    X(D3DKMT_LOCK, D3DKMTLock) \
    X(D3DKMT_OPENADAPTERFROMDEVICENAME, D3DKMTOpenAdapterFromDeviceName) \
    X(D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME, D3DKMTOpenAdapterFromGdiDisplayName) \
    X(D3DKMT_OPENKEYEDMUTEX, D3DKMTOpenKeyedMutex) \
    X(D3DKMT_OPENRESOURCE, D3DKMTOpenResource) \
    X(D3DKMT_OPENRESOURCE, D3DKMTOpenResource2) \
    X(D3DKMT_OPENSYNCHRONIZATIONOBJECT, D3DKMTOpenSynchronizationObject) \
    X(D3DKMT_PRESENT, D3DKMTPresent) \
    X(D3DKMT_QUERYADAPTERINFO, D3DKMTQueryAdapterInfo) \
    X(D3DKMT_QUERYALLOCATIONRESIDENCY, D3DKMTQueryAllocationResidency) \
    X(D3DKMT_QUERYRESOURCEINFO, D3DKMTQueryResourceInfo) \
    X(D3DKMT_RELEASEKEYEDMUTEX, D3DKMTReleaseKeyedMutex) \
    X(D3DKMT_RENDER, D3DKMTRender) \
    X(D3DKMT_SETALLOCATIONPRIORITY, D3DKMTSetAllocationPriority) \
    X(D3DKMT_SETCONTEXTSCHEDULINGPRIORITY, D3DKMTSetContextSchedulingPriority) \
    X(D3DKMT_SETDISPLAYMODE, D3DKMTSetDisplayMode) \
    X(D3DKMT_SETDISPLAYPRIVATEDRIVERFORMAT, D3DKMTSetDisplayPrivateDriverFormat) \
    X(D3DKMT_SETGAMMARAMP, D3DKMTSetGammaRamp) \
    X(D3DKMT_SETVIDPNSOURCEOWNER, D3DKMTSetVidPnSourceOwner) \
    X(D3DKMT_SIGNALSYNCHRONIZATIONOBJECT, D3DKMTSignalSynchronizationObject) \
    X(D3DKMT_SIGNALSYNCHRONIZATIONOBJECT2, D3DKMTSignalSynchronizationObject2) \
    X(D3DKMT_UNLOCK, D3DKMTUnlock) \
    X(D3DKMT_WAITFORSYNCHRONIZATIONOBJECT, D3DKMTWaitForSynchronizationObject) \
    X(D3DKMT_WAITFORSYNCHRONIZATIONOBJECT2, D3DKMTWaitForSynchronizationObject2) \
    X(D3DKMT_WAITFORVERTICALBLANKEVENT, D3DKMTWaitForVerticalBlankEvent)

/* 结构只当不透明类型：标签名按 SDK 的 typedef struct _<名字>，与 SDK 头文件一致（SDK 头不引入）。
 * D3DKMTCreateAllocation2 与 D3DKMTOpenResource2 复用前一个入口的结构，所以上表有重复的标签。 */
#define RK_OPAQUE(t, n) typedef struct _##t t;
RK_D3DKMT_EXPORTS(RK_OPAQUE)
#undef RK_OPAQUE

/* 开适配器入口的入参结构：WDK 的 d3d10umddi.h 里叫 D3D10DDIARG_OPENADAPTER，本模块只转指针。 */
struct _D3D10DDIARG_OPENADAPTER;
typedef struct _D3D10DDIARG_OPENADAPTER D3D10DDIARG_OPENADAPTER;

/* D3D9 入口的入参结构：WDK 的 d3dumddi.h 里叫 D3DDDIARG_OPENADAPTER，同样只转指针。 */
struct _D3DDDIARG_OPENADAPTER;
typedef struct _D3DDDIARG_OPENADAPTER D3DDDIARG_OPENADAPTER;

/* 实体里的同名导出：按原型取出来，转调时直接调 */
#define RK_DECL(t, n) static RK_NTSTATUS(WINAPI *g_##n)(t *pData);
RK_D3DKMT_EXPORTS(RK_DECL)
#undef RK_DECL

static HRESULT(WINAPI *g_OpenAdapter10)(D3D10DDIARG_OPENADAPTER *pOpenData);
static HRESULT(WINAPI *g_OpenAdapter10_2)(D3D10DDIARG_OPENADAPTER *pOpenData);
static HRESULT(WINAPI *g_OpenAdapter)(D3DDDIARG_OPENADAPTER *pOpenData);

static BOOL CALLBACK rk_init(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx; /* InitOnceExecuteOnce 的固定签名 */
    g_rkEntity = rk_load_entity();
    if (g_rkEntity) {
#define RK_RESOLVE(t, n) g_##n = (void *)rk_proc(#n);
        RK_D3DKMT_EXPORTS(RK_RESOLVE)
#undef RK_RESOLVE
        g_OpenAdapter10 = (void *)rk_proc("OpenAdapter10");
        g_OpenAdapter10_2 = (void *)rk_proc("OpenAdapter10_2");
        /* D3D9 入口按实体实际导出取：不是每份 mesa 都带 D3D9，缺它不算缺件，所以不走 rk_proc
         * 的缺名计数（否则每次都会写一行假的"缺导出"诊断）。 */
        g_OpenAdapter = (void *)GetProcAddress(g_rkEntity, "OpenAdapter");
        rk_report_missing(); /* 实体少导出时写一行诊断；缺的那几个导出各自回失败值 */
    }
    return TRUE;
}

HRESULT WINAPI OpenAdapter10(D3D10DDIARG_OPENADAPTER *pOpenData)
{
    rk_ensure();
    return g_OpenAdapter10 ? g_OpenAdapter10(pOpenData) : RK_E_FAIL;
}

HRESULT WINAPI OpenAdapter10_2(D3D10DDIARG_OPENADAPTER *pOpenData)
{
    rk_ensure();
    return g_OpenAdapter10_2 ? g_OpenAdapter10_2(pOpenData) : RK_E_FAIL;
}

/* D3D9 入口：实体导出它时 .def 才列它，链接器才写进导出表；否则这个定义只是不出现在导出表面。 */
HRESULT WINAPI OpenAdapter(D3DDDIARG_OPENADAPTER *pOpenData)
{
    rk_ensure();
    return g_OpenAdapter ? g_OpenAdapter(pOpenData) : RK_E_FAIL;
}

#define RK_EXPORT(t, n)                              \
    RK_NTSTATUS WINAPI n(t *pData)                   \
    {                                                \
        rk_ensure();                                 \
        return g_##n ? g_##n(pData) : RK_STATUS_UNSUCCESSFUL; \
    }
RK_D3DKMT_EXPORTS(RK_EXPORT)
#undef RK_EXPORT

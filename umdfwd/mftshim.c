/*
 * mftshim.c：注册名 rk3588gpu_hmft_<codec>.dll 的 ARM64X 垫片。硬件编码 MFT 是 COM 服务器，
 * Media Foundation 按 INF 写的 InprocServer32 装载本垫片再调 DllGetClassObject 取类工厂
 * （模块文档 docs/video/encode/registration/）。同一份源码编 ARM64 与 ARM64EC 两次（见
 * shimcore.h），导出名与实体逐个相同，全部由本模块实现（不转发）：
 *   DllGetClassObject、DllCanUnloadNow、DllGetActivationFactory 转调实体；
 *   DllRegisterServer、DllUnregisterServer 不转调，固定返回失败并写一行诊断。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-REG
 *
 * 5 个导出的原型按 SDK 与上游前端写全（ARM64EC 视图调用 x64 实体时，编译器按原型生成出口转换）：
 *   STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID *ppv)
 *   STDAPI DllCanUnloadNow(void)
 *   STDAPI DllGetActivationFactory(HSTRING activatableClassId, IActivationFactory **factory)
 *   STDAPI DllRegisterServer(void)
 *   STDAPI DllUnregisterServer(void)
 * 前两个出自 combaseapi.h；后三个出自上游前端
 * [参考: mesa/src/mesa-26.0.8/src/gallium/targets/mediafoundation/dllmain.cpp]。
 * STDAPI 即返回 HRESULT 的 STDAPICALLTYPE；64 位 Windows 只有一种调用约定，这里不加修饰。
 * HSTRING 与 IActivationFactory 只以指针传给实体，垫片不读它们，按 SDK 的定义写成不完整类型
 * 与句柄，不引入 winrt 头。
 *
 * 实体缺失或缺少转调的导出时，各导出的失败值：
 *   DllGetClassObject、DllGetActivationFactory 置出参为 NULL，返回 E_UNEXPECTED（0x8000FFFF）；
 *   DllCanUnloadNow 返回 S_OK（本垫片没有建过对象，可以卸载）。
 * DllCanUnloadNow 只回答能否卸载，不触发初始化：COM 进程内服务器的这个导出只报告有没有存活的对象，
 * 不应在回答时装载模块（COM 卸载空闲 DLL 时逐个调用它）。实体未装载时本垫片没有任何对象，直接返回 S_OK；
 * 实体装载以后转调实体，由实体按自己的对象计数回答。
 * 实体对未知 CLSID 返回 CLASS_E_CLASSNOTAVAILABLE（0x80040111，WRL 的 Module::GetClassObject，
 * wrl/module.h）。两个值不同，shimcheck -mft 据此区分"实体已装载并执行"与"垫片自身失败"。
 *
 * DllRegisterServer、DllUnregisterServer 不转调，返回 SELFREG_E_CLASS（0x80040201）并写一行诊断。
 * 本驱动的 MFT 仅由驱动包的 INF 注册。上游的 DllRegisterServer 用 MFT_ENUM_FLAG_ASYNCMFT |
 * MFT_ENUM_FLAG_HARDWARE（0x6）与 VEN_1414 在全局 HKCR 另注册一份，且取自身路径的判断写反
 * [参考: mesa/src/mesa-26.0.8/src/gallium/targets/mediafoundation/dllmain.cpp]。
 * 因此对垫片运行 regsvr32 时返回失败，诊断行写明注册由 INF 完成。
 */
#include "shimcore.h"

typedef long HRESULTT;                     /* HRESULT：32 位有符号 */
typedef struct HSTRING__ HSTRING__T;      /* 与 winrt/hstring.h 的句柄定义相同，不透明 */
typedef HSTRING__T *HSTRINGT;
typedef struct IActivationFactory IActivationFactoryT;  /* 不透明接口，只以指针传递 */

static HRESULTT (*g_DllGetClassObject)(REFCLSID rclsid, REFIID riid, LPVOID *ppv);
static HRESULTT (*g_DllCanUnloadNow)(void);
static HRESULTT (*g_DllGetActivationFactory)(HSTRINGT activatableClassId,
                                             IActivationFactoryT **factory);

static BOOL CALLBACK rk_init(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx; /* InitOnceExecuteOnce 的固定签名 */
    g_rkEntity = rk_load_entity();
    if (g_rkEntity) {
        g_DllGetClassObject = (void *)rk_proc("DllGetClassObject");
        g_DllCanUnloadNow = (void *)rk_proc("DllCanUnloadNow");
        g_DllGetActivationFactory = (void *)rk_proc("DllGetActivationFactory");
        rk_report_missing();
    }
    return TRUE;
}

/* 两个注册导出的诊断行：写明本垫片拒绝自注册，注册由驱动包的 INF 完成。
 * 与 rk_fail 的格式不同，不含"failed for <实体路径>"：这两个导出不装载实体。 */
static void rk_reg_refused(const char *fn)
{
    char msg[256];
    char *p = msg, *end = msg + sizeof(msg) - 1;

    p = rk_append(p, end, "RKSHIM ");
    p = rk_append(p, end, RK_STRN(RK_FWD_SELF));
    p = rk_append(p, end, " view ");
    p = rk_append(p, end, RK_VIEW);
    p = rk_append(p, end, ": ");
    p = rk_append(p, end, fn);
    p = rk_append(p, end, " refused (SELFREG_E_CLASS 0x80040201), registration is done by the driver package INF");
    *p = '\0';
    OutputDebugStringA(msg);
    rk_trace(msg);
}

HRESULTT DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID *ppv)
{
    rk_ensure();
    if (g_DllGetClassObject)
        return g_DllGetClassObject(rclsid, riid, ppv);
    if (ppv)
        *ppv = (LPVOID)0;
    return (HRESULTT)0x8000FFFF /* E_UNEXPECTED */;
}

HRESULTT DllCanUnloadNow(void)
{
    BOOL pending = FALSE;

    /* 只查初始化有没有完成（INIT_ONCE_CHECK_ONLY 不开始初始化）。没有完成或正在别的线程上进行时，
     * 本垫片没有交出过对象，返回 S_OK；完成之后读 g_DllCanUnloadNow 有 InitOnce 的完成屏障保证可见。 */
    if (!InitOnceBeginInitialize(&g_rkOnce, INIT_ONCE_CHECK_ONLY, &pending, NULL) || pending)
        return (HRESULTT)0 /* S_OK */;
    return g_DllCanUnloadNow ? g_DllCanUnloadNow() : (HRESULTT)0 /* S_OK */;
}

HRESULTT DllGetActivationFactory(HSTRINGT activatableClassId, IActivationFactoryT **factory)
{
    rk_ensure();
    if (g_DllGetActivationFactory)
        return g_DllGetActivationFactory(activatableClassId, factory);
    if (factory)
        *factory = (IActivationFactoryT *)0;
    return (HRESULTT)0x8000FFFF /* E_UNEXPECTED */;
}

HRESULTT DllRegisterServer(void)
{
    rk_reg_refused("DllRegisterServer");
    return (HRESULTT)0x80040201 /* SELFREG_E_CLASS */;
}

HRESULTT DllUnregisterServer(void)
{
    rk_reg_refused("DllUnregisterServer");
    return (HRESULTT)0x80040201 /* SELFREG_E_CLASS */;
}

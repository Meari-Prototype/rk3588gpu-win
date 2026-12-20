/*
 * vkshim.c：注册名 vulkan_panfrost.dll 的 ARM64X 垫片。同一份源码编 ARM64 与
 * ARM64EC 两次（见 shimcore.h），导出名与实体逐个相同，全部由本模块实现（不再转发）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：INS-PKG-APIR
 *
 * 3 个导出的原型按 Mesa 的 vk_icd.h 写全 [参考: mesa/src/mesa-26.0.8/include/vulkan/vk_icd.h]：
 *   VKAPI_ATTR VkResult VKAPI_CALL vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t* pVersion);
 *   VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance, const char*);
 *   VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetPhysicalDeviceProcAddr(VkInstance, const char*);
 * VKAPI_PTR/VKAPI_ATTR/VKAPI_CALL 在 64 位 Windows 上都是空（单调用约定），参数与返回值
 * 全是指针或 32 位标量，这里按原标量种类重新声明，不引入 mesa 头文件。VkResult 是 32 位
 * 枚举 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h]，VK_ERROR_INCOMPATIBLE_DRIVER = -9。
 *
 * 实体缺失时各导出的失败值：两个取地址导出回 NULL；
 * 协商导出回 VK_ERROR_INCOMPATIBLE_DRIVER（加载器把它当作“驱动不可用”，与
 * loader_scanned_icd_add 的预期一致）。
 */
#include "shimcore.h"

typedef void *VkInstanceT;          /* 不透明句柄，指针 */
typedef void *PFN_vkVoidFunctionT;  /* 不透明函数指针，指针 */
typedef int VkResultT;              /* 32 位枚举 */
/* VkExtensionProperties 只以指针传给实体，垫片不读它的字段，所以留不完整类型。 */
typedef struct VkExtensionPropertiesT VkExtensionPropertiesT;

/* 列实例扩展的原型按 vk_icd.h 写全：VkResult (*)(const char *, uint32_t *,
 * VkExtensionProperties *)。uint32_t 写成 unsigned int（32 位标量）。 */
typedef VkResultT (*PFN_vkEnumerateInstanceExtensionPropertiesT)(const char *pLayerName,
                                                               unsigned int *pPropertyCount,
                                                               VkExtensionPropertiesT *pProperties);

static PFN_vkVoidFunctionT (*g_icdGetInstanceProcAddr)(VkInstanceT instance, const char *pName);
static PFN_vkVoidFunctionT (*g_icdGetPhysicalDeviceProcAddr)(VkInstanceT instance, const char *pName);
static VkResultT (*g_icdNegotiateLoaderICDInterfaceVersion)(unsigned int *pVersion);
/* 实体的列扩展入口：由实体的 vk_icdGetInstanceProcAddr 给出（垫片转调的那一次顺手存下）。 */
static PFN_vkEnumerateInstanceExtensionPropertiesT g_extPropsFn;

/* 来宾里 vkCreateInstance 停在加载器哪一步要按行看，所以协商、两个关键名字的取地址、列实例
 * 扩展的进与出各写一行跟踪（rk_trace：跟踪开关 RKSHIM_TRACE=1 时写来宾
 * C:\rock5t\tmp\vkshim-trace.log 与标准错误，开关关闭时不写，见 shimcore.h）。这些入口每个
 * 进程只被加载器调一两次，各写一行不会让重复行占满日志；带序号是因为第二次扫描会不会再走到这里正是要判
 * 的事。序号在开关关闭时仍然累加，不影响转调。 */
static unsigned g_traceNegotiateCalls;
static unsigned g_traceGipaCreateInstanceCalls;
static unsigned g_traceGipaExtPropsCalls;

/* 协商进的一行。只写加载器请求的版本号：这时还没有结果可写，写了会误导。
 * 一个进程里第几次协商由 n 标出。 */
static void rk_trace_negotiate_in(unsigned n, unsigned requested)
{
    char msg[96];
    char *p = msg, *end = msg + sizeof(msg) - 1;

    p = rk_append(p, end, "icd-negotiate-in #");
    p = rk_u32dec(p, end, n);
    p = rk_append(p, end, " loader_requested=");
    p = rk_u32dec(p, end, requested);
    *p = '\0';
    rk_trace(msg);
}

/* 协商出的一行：商量定的版本号与返回码。n 与进的那一行配对。 */
static void rk_trace_negotiate_out(unsigned n, unsigned negotiated, int result)
{
    char msg[128];
    char *p = msg, *end = msg + sizeof(msg) - 1;

    p = rk_append(p, end, "icd-negotiate-out #");
    p = rk_u32dec(p, end, n);
    p = rk_append(p, end, " version=");
    p = rk_u32dec(p, end, negotiated);
    p = rk_append(p, end, " result=");
    p = rk_u32dec(p, end, (unsigned long)(long)result);
    *p = '\0';
    rk_trace(msg);
}

/* 取地址的一行：取的是哪个名字、取到还是没有。found 用 int：本文件是 C 编译单元，
 * 没有 <stdbool.h>。 */
static void rk_trace_gipa(const char *name, unsigned n, int found)
{
    char msg[160];
    char *p = msg, *end = msg + sizeof(msg) - 1;

    p = rk_append(p, end, "gipa #");
    p = rk_u32dec(p, end, n);
    p = rk_append(p, end, " name=");
    p = rk_append(p, end, name);
    p = rk_append(p, end, found ? " result=found" : " result=null");
    *p = '\0';
    rk_trace(msg);
}

/* 列实例扩展的进的一行：加载器第一次扫描（列实例扩展）会调
 * vkEnumerateInstanceExtensionProperties。之前只有 gipa 的取地址一行，看不出这一调有没有
 * 走到 ICD。带层名：没有层时写 none。 */
static void rk_trace_ext_props_in(const char *pLayerName)
{
    char msg[320];
    char *p = msg, *end = msg + sizeof(msg) - 1;

    p = rk_append(p, end, "ext-props-in pLayerName=");
    p = rk_append(p, end, pLayerName != NULL ? pLayerName : "none");
    *p = '\0';
    rk_trace(msg);
}

/* 出的一行：返回码与这一调报出的扩展个数（pPropertyCount 为 NULL 时写 0）。 */
static void rk_trace_ext_props_out(int result, const unsigned int *pPropertyCount)
{
    char msg[128];
    char *p = msg, *end = msg + sizeof(msg) - 1;

    p = rk_append(p, end, "ext-props-out result=");
    p = rk_u32dec(p, end, (unsigned long)(long)result);
    p = rk_append(p, end, " count=");
    p = rk_u32dec(p, end, (unsigned long)(pPropertyCount != NULL ? *pPropertyCount : 0u));
    *p = '\0';
    rk_trace(msg);
}

/* vkEnumerateInstanceExtensionProperties 的包装：写进、出两行后转调实体。只在跟踪开关打开、
 * 且实体确实给了这一入口时才换成它（见 vk_icdGetInstanceProcAddr），加载器拿到的可调性不变。
 * 实体不按名字导出这一项（panvk 只导出三个 ICD 入口），所以入口由实体的
 * vk_icdGetInstanceProcAddr 给出，存在 g_extPropsFn 里。 */
static VkResultT rk_enumerate_instance_extension_properties(const char *pLayerName,
                                                           unsigned int *pPropertyCount,
                                                           VkExtensionPropertiesT *pProperties)
{
    VkResultT result;

    rk_trace_ext_props_in(pLayerName);
    result = g_extPropsFn != NULL ? g_extPropsFn(pLayerName, pPropertyCount, pProperties)
                                 : (VkResultT)-9;
    rk_trace_ext_props_out((int)result, pPropertyCount);
    return result;
}

static BOOL CALLBACK rk_init(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx; /* InitOnceExecuteOnce 的固定签名 */
    g_rkEntity = rk_load_entity();
    if (g_rkEntity) {
        g_icdGetInstanceProcAddr = (void *)rk_proc("vk_icdGetInstanceProcAddr");
        g_icdGetPhysicalDeviceProcAddr = (void *)rk_proc("vk_icdGetPhysicalDeviceProcAddr");
        g_icdNegotiateLoaderICDInterfaceVersion = (void *)rk_proc("vk_icdNegotiateLoaderICDInterfaceVersion");
        rk_report_missing();
    }
    return TRUE;
}

PFN_vkVoidFunctionT vk_icdGetInstanceProcAddr(VkInstanceT instance, const char *pName)
{
    PFN_vkVoidFunctionT fn;

    rk_ensure();
    fn = g_icdGetInstanceProcAddr ? g_icdGetInstanceProcAddr(instance, pName) : (PFN_vkVoidFunctionT)0;
    /* 只记两个名字：加载器在 vkCreateInstance 里要向 ICD 取这两个才建得出实例，
     * 别的名字按原样转调、不写日志。 */
    if (pName != NULL) {
        if (lstrcmpA(pName, "vkCreateInstance") == 0) {
            rk_trace_gipa(pName, ++g_traceGipaCreateInstanceCalls, fn != 0);
        } else if (lstrcmpA(pName, "vkEnumerateInstanceExtensionProperties") == 0) {
            rk_trace_gipa(pName, ++g_traceGipaExtPropsCalls, fn != 0);
            /* 包装只为写进、出两行跟踪：跟踪开关关闭时把实体的入口原样交给加载器。
             * 实体取不到这一入口时原样回 NULL。 */
            if (fn != 0 && rk_trace_on()) {
                g_extPropsFn = (PFN_vkEnumerateInstanceExtensionPropertiesT)(void *)fn;
                return (PFN_vkVoidFunctionT)rk_enumerate_instance_extension_properties;
            }
        }
    }
    return fn;
}

PFN_vkVoidFunctionT vk_icdGetPhysicalDeviceProcAddr(VkInstanceT instance, const char *pName)
{
    rk_ensure();
    return g_icdGetPhysicalDeviceProcAddr ? g_icdGetPhysicalDeviceProcAddr(instance, pName) : (PFN_vkVoidFunctionT)0;
}

VkResultT vk_icdNegotiateLoaderICDInterfaceVersion(unsigned int *pVersion)
{
    const unsigned requested = (pVersion != NULL) ? *pVersion : 0u;
    unsigned n;
    VkResultT result;

    rk_ensure();
    n = ++g_traceNegotiateCalls;
    rk_trace_negotiate_in(n, requested);
    result = g_icdNegotiateLoaderICDInterfaceVersion
                ? g_icdNegotiateLoaderICDInterfaceVersion(pVersion)
                : (VkResultT)-9;
    rk_trace_negotiate_out(n, (pVersion != NULL) ? *pVersion : 0u, (int)result);
    return result;
}

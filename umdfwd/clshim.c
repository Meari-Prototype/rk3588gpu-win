/*
 * clshim.c：注册名 RusticlOpenCL.dll 的 ARM64X 垫片。同一份源码编 ARM64 与 ARM64EC 两次
 * （见 shimcore.h），导出名与 rusticl 实体逐个相同，全部由本模块实现（不转发）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：CMP-REG-ARCH
 *
 * 3 个导出的原型按 mesa 的 CL 头写全 [参考: mesa/src/mesa-26.0.8/include/CL/cl.h、
 * cl_ext.h]：
 *   cl_int CL_API_CALL clGetPlatformInfo(cl_platform_id, cl_platform_info, size_t, void *, size_t *);
 *   void * CL_API_CALL clGetExtensionFunctionAddress(const char *func_name);
 *   cl_int CL_API_CALL clIcdGetPlatformIDsKHR(cl_uint, cl_platform_id *, cl_uint *);
 * 头文件把 CL_API_CALL 定义成 __stdcall [参考: mesa/src/mesa-26.0.8/include/CL/cl_platform.h]，
 * 而 64 位 Windows 上 __stdcall 被编译器忽略，等于缺省调用约定，所以这里不加修饰。
 * 本垫片只按 ARM64 / ARM64EC / x64 编：32 位进程用 SysWOW64 那份 x86 加载器，直接装
 * RusticlOpenCL_x86.dll 实体，不经垫片。参数与返回值都是指针或 32 位标量，这里按原标量
 * 种类重新声明，不引入 CL 头文件。cl_platform_id 是不透明句柄，即指针。
 *
 * 实体缺失时各导出的失败值：
 *   clGetExtensionFunctionAddress 回 NULL；clGetPlatformInfo 回 CL_INVALID_PLATFORM（-32）
 *   [参考: mesa/src/mesa-26.0.8/include/CL/cl.h]；clIcdGetPlatformIDsKHR 回 CL_PLATFORM_NOT_FOUND_KHR（-1001）
 *   [参考: mesa/src/mesa-26.0.8/include/CL/cl_ext.h]。
 * 这三个值让加载器把本 ICD 当作"没有平台"跳过，而不是报错：加载器先按名字调
 * clGetExtensionFunctionAddress("clIcdGetPlatformIDsKHR")，回 NULL 就跳过这家；
 * 取到后调它，返回值不是 CL_SUCCESS 也跳过 [参考: Khronos OpenCL-ICD-Loader 2026.05.29 的
 * loader/icd.c]。
 */
#include "shimcore.h"

typedef int cl_intT;                /* cl_int：32 位有符号 */
typedef unsigned int cl_uintT;      /* cl_uint、cl_platform_info：32 位无符号 */
typedef void *cl_platform_idT;      /* 不透明句柄，指针 */

static cl_intT (*g_clGetPlatformInfo)(cl_platform_idT platform, cl_uintT param_name,
                                      size_t param_value_size, void *param_value,
                                      size_t *param_value_size_ret);
static void *(*g_clGetExtensionFunctionAddress)(const char *func_name);
static cl_intT (*g_clIcdGetPlatformIDsKHR)(cl_uintT num_entries, cl_platform_idT *platforms,
                                           cl_uintT *num_platforms);

static BOOL CALLBACK rk_init(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx; /* InitOnceExecuteOnce 的固定签名 */
    g_rkEntity = rk_load_entity();
    if (g_rkEntity) {
        g_clGetPlatformInfo = (void *)rk_proc("clGetPlatformInfo");
        g_clGetExtensionFunctionAddress = (void *)rk_proc("clGetExtensionFunctionAddress");
        g_clIcdGetPlatformIDsKHR = (void *)rk_proc("clIcdGetPlatformIDsKHR");
        rk_report_missing();
    }
    return TRUE;
}

cl_intT clGetPlatformInfo(cl_platform_idT platform, cl_uintT param_name, size_t param_value_size,
                          void *param_value, size_t *param_value_size_ret)
{
    rk_ensure();
    return g_clGetPlatformInfo ? g_clGetPlatformInfo(platform, param_name, param_value_size,
                                                     param_value, param_value_size_ret)
                               : (cl_intT)-32;
}

void *clGetExtensionFunctionAddress(const char *func_name)
{
    rk_ensure();
    return g_clGetExtensionFunctionAddress ? g_clGetExtensionFunctionAddress(func_name) : (void *)0;
}

cl_intT clIcdGetPlatformIDsKHR(cl_uintT num_entries, cl_platform_idT *platforms,
                               cl_uintT *num_platforms)
{
    rk_ensure();
    return g_clIcdGetPlatformIDsKHR ? g_clIcdGetPlatformIDsKHR(num_entries, platforms, num_platforms)
                                    : (cl_intT)-1001;
}

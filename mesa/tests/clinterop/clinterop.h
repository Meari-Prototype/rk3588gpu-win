/*
 * gpu-win/mesa/tests/clinterop/clinterop.h：clinterop 各源文件共用的声明
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：CMP-FEAT-D3D11、CMP-FEAT-EXTM、CMP-FEAT-GLSH、CMP-FEAT-DX9
 *
 * clinterop.c 是主文件（载入、平台与设备、通用测试项），clinterop_d3d10.c、
 * clinterop_dx9.c、clinterop_gl.c 与 clinterop_vk.c 各自装一组互操作测试项。五个文件编成同
 * 一个程序，共用这里的入口表、报告函数与设备信息。定义都在 clinterop.c，本文件只放声明。
 *
 * 本文件不链 OpenCL.lib 的前提因此对五个源文件都成立：入口一律经 API 表调用，定义在
 * clinterop.c 的运行时解析里填。
 */

#ifndef CLINTEROP_H
#define CLINTEROP_H

#include <windows.h>

/* cl.h 不定义这个宏时会给一条 #pragma message（/WX 下算警告）。各源文件先包含本文件，
 * 因此这里给出缺省值；主文件在包含本文件之前已定义成同一个值。 */
#ifndef CL_TARGET_OPENCL_VERSION
#define CL_TARGET_OPENCL_VERSION 300
#endif

#include <CL/cl.h>
#include <CL/cl_ext.h>
#include <CL/cl_icd.h>

#include <stddef.h>

/* ---- 共同的取值 ---------------------------------------------------------------------------------- */
#define INFO_BUF 1024 /* 平台与设备信息字符串的缓冲 */
#define EXT_BUF 8192  /* 扩展列表的缓冲 */
#define MISMATCH_SHOWN 8 /* 逐字节比对时打印的几个不一致 */

/* D3D10 与 D3D9 测试组用的资源尺寸：64x64 RGBA8 的行距正好是 256 字节，没有行尾填充；
 * 宽高是 2 的幂，NV12 的半宽半高与对齐高度都不需另算。 */
#define IMG_W 64u
#define IMG_H 64u
#define IMG_BPP 4u                      /* R8G8B8A8_UNORM 每像素 4 字节 */
#define ROW_PITCH (IMG_W * IMG_BPP)     /* 256 字节 */
#define TOTAL_BYTES ((size_t)ROW_PITCH * IMG_H) /* 16384 字节，正好是 4 个 4 KiB 页 */

/* ---- 入口类型 ------------------------------------------------------------------------------------ */
/* clCreateCommandQueue 的 typedef 在头文件里标了 deprecated，用到会触发
 * -Wdeprecated-declarations（/WX 下编不过），所以这里自己写类型。 */
typedef cl_command_queue(CL_API_CALL *PFN_CreateCommandQueue)(cl_context context, cl_device_id device,
                                                             cl_command_queue_properties properties, cl_int *errcode_ret);
/* cl.h 只声明了 clGetExtensionFunctionAddressForPlatform 函数，没有给函数指针类型。 */
typedef void *(CL_API_CALL *PFN_GetExtensionFunctionAddressForPlatform)(cl_platform_id platform, const char *func_name);
/* 取得与释放入口的签名相同（D3D10、D3D9、外部内存三组都是它），参数检查的辅助函数按它接。 */
typedef cl_int(CL_API_CALL *PFN_InteropEnqueue)(cl_command_queue queue, cl_uint num_objects, const cl_mem *mem_objects,
                                                cl_uint num_events, const cl_event *wait_list, cl_event *event);

/* 所有入口都从模块里取，程序不链 OpenCL.lib。 */
typedef struct {
    clGetPlatformInfo_fn GetPlatformInfo;
    clGetDeviceIDs_fn GetDeviceIDs;
    clGetDeviceInfo_fn GetDeviceInfo;
    clCreateContext_fn CreateContext;
    clGetContextInfo_fn GetContextInfo;
    clCreateCommandQueueWithProperties_fn CreateCommandQueueWithProperties;
    PFN_CreateCommandQueue CreateCommandQueue;   /* OpenCL 1.x 的后备入口 */
    clCreateBuffer_fn CreateBuffer;
    clCreateBufferWithProperties_fn CreateBufferWithProperties;
    clCreateImageWithProperties_fn CreateImageWithProperties;
    clCreateProgramWithSource_fn CreateProgramWithSource;
    clBuildProgram_fn BuildProgram;
    clGetProgramBuildInfo_fn GetProgramBuildInfo;
    clCreateKernel_fn CreateKernel;
    clSetKernelArg_fn SetKernelArg;
    clEnqueueNDRangeKernel_fn EnqueueNDRangeKernel;
    clEnqueueFillBuffer_fn EnqueueFillBuffer;
    clEnqueueReadBuffer_fn EnqueueReadBuffer;
    clEnqueueReadImage_fn EnqueueReadImage;
    clEnqueueMapImage_fn EnqueueMapImage;
    clEnqueueUnmapMemObject_fn EnqueueUnmapMemObject;
    clGetImageInfo_fn GetImageInfo;
    clGetMemObjectInfo_fn GetMemObjectInfo;
    clFinish_fn Finish;
    clFlush_fn Flush;
    clGetEventInfo_fn GetEventInfo;
    clCreateUserEvent_fn CreateUserEvent;
    clSetUserEventStatus_fn SetUserEventStatus;
    clReleaseEvent_fn ReleaseEvent;
    clReleaseKernel_fn ReleaseKernel;
    clReleaseProgram_fn ReleaseProgram;
    clReleaseMemObject_fn ReleaseMemObject;
    clReleaseCommandQueue_fn ReleaseCommandQueue;
    clReleaseContext_fn ReleaseContext;
} API;

/* 一项测试的三种结论。跑不了的项把原因放 g_skipWhy，由主文件的 ReportTest 统一打印 TEST 行。 */
#define TEST_FAIL 0
#define TEST_PASS 1
#define TEST_SKIP 2

/* ---- 共用状态 ------------------------------------------------------------------------------------ */
extern cl_platform_id g_platform;
extern cl_device_id g_device;
extern char g_devExt[EXT_BUF];  /* 设备的扩展列表原样，判据用 HasExtension */
extern unsigned char g_clLuid[CL_LUID_SIZE_KHR];
extern int g_clLuidOk;          /* 设备报出可用的 LUID 时为 1（luid 项填） */
extern const char *g_skipWhy;   /* 这一项记 SKIP 的原因，由 ReportTest 打印 */
extern const char *g_passNote;  /* PASS 行尾的补充说明（rejected），由 ReportTest 打印 */

/* ---- 共用函数 ------------------------------------------------------------------------------------ */
const char *ClErrorName(cl_int err);
/* 一行失败：哪一步、对象、参数、错误码。 */
void FailStep(const char *step, const char *object, const char *param, cl_int err);
/* 一行失败的 D3D 或 Win32 调用：错误码是 HRESULT 或 Win32 错误值。 */
void FailHr(const char *step, const char *object, const char *param, long code);
/* 一次调用的回码要等于 want：不等时写一行 FAIL（实际与期望），相等时写一行说明。返回 1 表示相等。 */
int ExpectErr(const char *step, const char *object, const char *param, cl_int got, cl_int want);
/* 0 个对象、对象表为 NULL 的取得或释放：回 CL_SUCCESS，事件命令类型为 wantType，clFinish 后完成。 */
int ExpectEmptyInterop(const API *api, cl_command_queue queue, PFN_InteropEnqueue fn, const char *step,
                       cl_command_type wantType);
/* 扩展列表按空白分开，逐个整词比。 */
int HasExtension(const char *list, const char *name);
/* 按名字取一个扩展入口：平台的取地址入口优先，再退到模块导出。 */
void *ResolveExtFunction(HMODULE mod, cl_platform_id platform, PFN_GetExtensionFunctionAddressForPlatform extPlatform,
                         const char *name);
/* 64x64 RGBA8 的图样：四个通道都取不超过 250 的值。 */
void PatternFill(unsigned char *buf);
/* 按行比对：got 的行距是 gotPitch 字节，want 的行距是 w x 4。只比每行前 w x 4 字节。 */
int CompareRows(const unsigned char *got, size_t gotPitch, const unsigned char *want, unsigned w, unsigned h,
                const char *what);
/* 逐字节比对一张 64x64 的紧排图像。 */
int CompareBytes(const unsigned char *got, const unsigned char *want, const char *what);

/* ---- 各文件的测试项 ------------------------------------------------------------------------------ */
/* clinterop_d3d10.c：cl_khr_d3d10_sharing。每个函数返回 TEST_PASS、TEST_FAIL 或 TEST_SKIP；
 * 不可跑时把原因写进 g_skipWhy。 */
int RunD3d10Dev(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
int RunD3d10Ctx(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
int RunD3d10Tex(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
int RunD3d10Noshare(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
int RunD3d10Args(const API *api, cl_context ctx, cl_command_queue queue, HMODULE mod,
                 PFN_GetExtensionFunctionAddressForPlatform extPlatform);
/* 进程退出前放掉该文件共用的 D3D10 设备与适配器。 */
void ClinteropD3d10Release(void);

/* clinterop_dx9.c：cl_khr_dx9_media_sharing。 */
int RunDx9Dev(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
int RunDx9Rgb(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
int RunDx9Nv12(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
int RunDx9Noshare(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
/* 进程退出前放掉该文件共用的 D3D9Ex 设备与隐藏窗口。 */
void ClinteropDx9Release(void);

/* clinterop_gl.c：cl_khr_gl_sharing。五项共用一个 1x1 隐藏窗口上的 WGL 上下文与一个 CL 上下文。 */
int RunGlCtx(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
int RunGlBuf(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
int RunGlTex(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
int RunGlSync(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
int RunGlReject(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform);
/* 进程退出前放掉该文件共用的 GL 上下文、CL 上下文与隐藏窗口。 */
void ClinteropGlRelease(const API *api);

/* clinterop_vk.c：与本项目 Vulkan 驱动互操作的第四组。Vulkan 一侧导出分配、OpenCL 一侧导入，
 * 方向与 extmem 的 D3D11 → OpenCL 相反；Vulkan 入口全部经 LoadLibraryW("vulkan-1.dll") 与
 * vkGetInstanceProcAddr 取，不链 vulkan-1.lib。 */
/* vkexport：缓冲、线性二维图像、多 mip 与多层的二维图像（后两例期望导入被拒），另加一张最优
 * 布局图像的写读比对。 */
int RunVkExport(const API *api, cl_context ctx, cl_command_queue queue);
/* vkuuid：CL_DRIVER_UUID_KHR 与同一块适配器上 Vulkan 设备的 driverUUID 逐字节相同。 */
int RunVkUuid(const API *api);

#endif

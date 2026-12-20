/*
 * gpu-win/mesa/tests/clinterop/clinterop_dx9.c：cl_khr_dx9_media_sharing 的测试项
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：CMP-FEAT-DX9
 *
 * 用途：核对 OpenCL 与 D3D9Ex 的互操作。设备：在一个 1x1、WS_POPUP、从不显示也不 Present 的
 * 隐藏窗口上建 D3D9Ex 设备，适配器按 CL_DEVICE_LUID_KHR 选；clGetDeviceIDsFromDX9MediaAdapterKHR
 * 按 CL_ADAPTER_D3D9_KHR、CL_ADAPTER_D3D9EX_KHR、CL_ADAPTER_DXVA_KHR 三种适配器类型查询。
 *
 * 资源：64x64 的共享 A8R8G8B8 渲染目标表面，ColorFill 成已知颜色后经 clCreateFromDX9MediaSurfaceKHR
 * 建图像对象，内核读出核对并写新图案，再用 GetRenderTargetData 读回比对；64x64 的共享 NV12 离屏
 * 表面用 LockRect 写入亮度与色度图样，两个平面各建一个对象，内核核对、亮度平面每字节加 1，
 * 再 LockRect 读回。不带共享句柄的表面、X8R8G8B8 表面与 adapter_type 为 DXVA 的调用都要被拒。
 *
 * 不建显示画面：隐藏窗口只给 D3D9 建设备用，从不 ShowWindow，也不调用 Present。
 * 不链 OpenCL.lib；D3D9 的入口链 d3d9.lib，DXVA-HD 的建对象入口从 dxva2.dll 运行时取。
 * 测试项的输出格式与失败行的写法见 clinterop.c 的文件头。
 */

/* cl.h 不定义这个宏时会给一条 #pragma message（/WX 下算警告）。 */
#define CL_TARGET_OPENCL_VERSION 300

#include <windows.h>

#include <d3d9.h>
#include <dxva2api.h>
#include <dxvahd.h>

#include <CL/cl.h>
#include <CL/cl_dx9_media_sharing.h>
#include <CL/cl_ext.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clinterop.h"

/* NV12 的格式值。D3DFMT_NV12 是四字符码，d3d9types.h 不直接给符号名。 */
#define DX9_FMT_NV12 ((D3DFORMAT)MAKEFOURCC('N', 'V', '1', '2'))

/* dx9rgb 的底色：ColorFill 的 D3DCOLOR 是 0xAARRGGBB。四个通道都取与图样不同的值，写得越界
 * 一眼能看出是没写进去。 */
#define FILL_A 0xFFu
#define FILL_R 0x33u
#define FILL_G 0x66u
#define FILL_B 0x99u
#define FILL_D3DCOLOR D3DCOLOR_ARGB(FILL_A, FILL_R, FILL_G, FILL_B)

/* dx9nv12 的两个平面：64x64 的 NV12 是 2 的幂，半宽半高与对齐高度都不需另算。 */
#define NV12_LUMA_W IMG_W
#define NV12_LUMA_H IMG_H
#define NV12_CHROMA_W (IMG_W / 2u)
#define NV12_CHROMA_H (IMG_H / 2u)

/* ---- 入口与设备 ---------------------------------------------------------------------------------- */
/* cl_khr_dx9_media_sharing 的四个入口。都不在 ICD 分派表里，只能经扩展取地址。 */
typedef struct {
    clGetDeviceIDsFromDX9MediaAdapterKHR_fn GetDeviceIDs;
    clCreateFromDX9MediaSurfaceKHR_fn CreateSurface;
    clEnqueueAcquireDX9MediaSurfacesKHR_fn Acquire;
    clEnqueueReleaseDX9MediaSurfacesKHR_fn Release;
} DX9_API;

/* DXVA-HD 的建对象入口从 dxva2.dll 运行时取：本程序只加 d3d9.lib 与 d3d10_1.lib，不为 dx9dev
 * 的 DXVA 一项多链一个导入库。 */
typedef HRESULT(WINAPI *PFN_DXVAHD_CreateDevice)(IDirect3DDevice9Ex *pD3DDevice, const DXVAHD_CONTENT_DESC *pContentDesc,
                                                 DXVAHD_DEVICE_USAGE Usage, PDXVAHDSW_Plugin pPlugin,
                                                 IDXVAHD_Device **ppDevice);

/* 四个测试项共用一个隐藏窗口、一台 D3D9Ex 设备。第一次用到的项建它，进程退出前由
 * ClinteropDx9Release 放掉。 */
static HWND g_hwnd;
static IDirect3D9Ex *g_d3d9;
static IDirect3DDevice9Ex *g_dev9;
static IDXVAHD_Device *g_dxvahd;   /* dx9dev 的 DXVA 一项用，惰性建 */
static UINT g_ordinal;
static int g_dxvahdState;          /* 0 = 未试，1 = 建好，-1 = 建不出 */
static int g_deviceState;          /* 0 = 未建，1 = 建好，-1 = 建不出（原因已写进 g_skipWhy） */

/* 内核源分两段，编译时按设备能力拼接：公共段在前，后接读写段或分开段之一。图样与主机侧的
 * 算式逐项相同，主机侧不必重算就能比对。
 *
 * 读写映像（`__read_write`）在 OpenCL C 3.0 是可选特性：设备在 CL_DEVICE_OPENCL_C_FEATURES 里报
 * __opencl_c_read_write_images、且按 -cl-std=CL3.0 编译时才能用；不给 -cl-std 时按 OpenCL C 1.x
 * 编译，1.x 没有读写映像。这两项测的是 D3D9 表面的共享，不是读写映像，所以设备不报该特性时
 * 把"读出核对、再写"拆成先后两个内核，同一个图像对象依次作只读与只写参数交入；两个内核在
 * 同一个按序队列里，第二个内核开始时第一个已经读完，不存在同一内核内对同一图像又读又写。
 *
 * 公共段：
 *   rgbpattern   dx9rgb 的新图案（坐标的函数）；
 *   lumawant     dx9nv12 亮度平面写入前的图样（坐标的函数）；
 *   chromacheck  读色度平面（CL_RG），只核对图样，不改内容。 */
static const char *g_dx9SourceCommon =
    "float4 rgbpattern(int x, int y)\n"
    "{\n"
    "    float4 c;\n"
    "    c.x = (float)(((uint)x * 3u) % 251u) / 255.0f;\n"
    "    c.y = (float)(((uint)y * 5u) % 249u) / 255.0f;\n"
    "    c.z = (float)(((uint)x * 7u + (uint)y * 3u) % 247u) / 255.0f;\n"
    "    c.w = 200.0f / 255.0f;\n"
    "    return c;\n"
    "}\n"
    "\n"
    "uint lumawant(int x, int y)\n"
    "{\n"
    "    return ((uint)x * 3u + (uint)y * 5u) % 251u + 1u;\n"
    "}\n"
    "\n"
    "__kernel void chromacheck(__read_only image2d_t img, __global uint *bad)\n"
    "{\n"
    "    int x = (int)get_global_id(0);\n"
    "    int y = (int)get_global_id(1);\n"
    "    uint2 got = convert_uint2_sat_rte(read_imagef(img, (int2)(x, y)).xy * 255.0f);\n"
    "    uint2 want;\n"
    "    want.x = ((uint)x * 2u + (uint)y * 3u) % 241u + 1u;\n"
    "    want.y = ((uint)x * 5u + (uint)y * 7u) % 239u + 1u;\n"
    "    if (got.x != want.x || got.y != want.y)\n"
    "        atomic_inc(&bad[0]);\n"
    "}\n";

/* 读写段（设备报 __opencl_c_read_write_images 时用，按 -cl-std=CL3.0 编译）：
 *   rgbswap      读 CL_BGRA 图像，逐像素核对底色，再用 write_imagef 写新图案；
 *   lumaaddone   读亮度平面（CL_R），核对图样后每个字节加 1 写回。
 * 每个工作项先读自己的像素、后写同一像素，读在写之前，不需要映像内存栅栏。 */
static const char *g_dx9SourceRw =
    "__kernel void rgbswap(__read_write image2d_t img, uint expectR, uint expectG, uint expectB, uint expectA,\n"
    "                     __global uint *bad)\n"
    "{\n"
    "    int x = (int)get_global_id(0);\n"
    "    int y = (int)get_global_id(1);\n"
    "    uint4 got = convert_uint4_sat_rte(read_imagef(img, (int2)(x, y)) * 255.0f);\n"
    "    if (got.x != expectR || got.y != expectG || got.z != expectB || got.w != expectA)\n"
    "        atomic_inc(&bad[0]);\n"
    "    write_imagef(img, (int2)(x, y), rgbpattern(x, y));\n"
    "}\n"
    "\n"
    "__kernel void lumaaddone(__read_write image2d_t img, __global uint *bad)\n"
    "{\n"
    "    int x = (int)get_global_id(0);\n"
    "    int y = (int)get_global_id(1);\n"
    "    uint got = convert_uint_sat_rte(read_imagef(img, (int2)(x, y)).x * 255.0f);\n"
    "    uint want = lumawant(x, y);\n"
    "    if (got != want)\n"
    "        atomic_inc(&bad[0]);\n"
    "    write_imagef(img, (int2)(x, y), (float)(want + 1u) / 255.0f);\n"
    "}\n";

/* 分开段（设备不报读写映像时用，按缺省的 OpenCL C 1.x 编译）：
 *   rgbcheck   只读，逐像素核对底色；      rgbwrite   只写，写新图案；
 *   lumacheck  只读，核对亮度图样；        lumawrite  只写，写图样加 1。
 * 写入的值只取决于坐标，所以先核对、后写入与读写段的一个内核结果相同。 */
static const char *g_dx9SourceSplit =
    "__kernel void rgbcheck(__read_only image2d_t img, uint expectR, uint expectG, uint expectB, uint expectA,\n"
    "                       __global uint *bad)\n"
    "{\n"
    "    int x = (int)get_global_id(0);\n"
    "    int y = (int)get_global_id(1);\n"
    "    uint4 got = convert_uint4_sat_rte(read_imagef(img, (int2)(x, y)) * 255.0f);\n"
    "    if (got.x != expectR || got.y != expectG || got.z != expectB || got.w != expectA)\n"
    "        atomic_inc(&bad[0]);\n"
    "}\n"
    "\n"
    "__kernel void rgbwrite(__write_only image2d_t img)\n"
    "{\n"
    "    int x = (int)get_global_id(0);\n"
    "    int y = (int)get_global_id(1);\n"
    "    write_imagef(img, (int2)(x, y), rgbpattern(x, y));\n"
    "}\n"
    "\n"
    "__kernel void lumacheck(__read_only image2d_t img, __global uint *bad)\n"
    "{\n"
    "    int x = (int)get_global_id(0);\n"
    "    int y = (int)get_global_id(1);\n"
    "    uint got = convert_uint_sat_rte(read_imagef(img, (int2)(x, y)).x * 255.0f);\n"
    "    if (got != lumawant(x, y))\n"
    "        atomic_inc(&bad[0]);\n"
    "}\n"
    "\n"
    "__kernel void lumawrite(__write_only image2d_t img)\n"
    "{\n"
    "    int x = (int)get_global_id(0);\n"
    "    int y = (int)get_global_id(1);\n"
    "    write_imagef(img, (int2)(x, y), (float)(lumawant(x, y) + 1u) / 255.0f);\n"
    "}\n";

/* 编好的程序与所用的内核形式。Rw 为 1 时用读写段（一个内核读改写），为 0 时用分开段（先只读
 * 核对、后只写写入两个内核）。 */
typedef struct {
    cl_program Program;
    int Rw;
} DX9_PROGRAM;

/* 四个入口按名字取。取不到的成员是 NULL，调用方按需要判。 */
static void
Dx9Resolve(HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform, DX9_API *iapi)
{
    memset(iapi, 0, sizeof *iapi);
    iapi->GetDeviceIDs = (clGetDeviceIDsFromDX9MediaAdapterKHR_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clGetDeviceIDsFromDX9MediaAdapterKHR");
    iapi->CreateSurface = (clCreateFromDX9MediaSurfaceKHR_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clCreateFromDX9MediaSurfaceKHR");
    iapi->Acquire = (clEnqueueAcquireDX9MediaSurfacesKHR_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clEnqueueAcquireDX9MediaSurfacesKHR");
    iapi->Release = (clEnqueueReleaseDX9MediaSurfacesKHR_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clEnqueueReleaseDX9MediaSurfacesKHR");
}

/* 设备报扩展、四个入口取得到、CL 设备有 LUID 时才算能跑。不可用时把原因写进 g_skipWhy
 * 并回 0，调用方记 SKIP。 */
static int
Dx9EntriesReady(HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform, DX9_API *iapi)
{
    if (!HasExtension(g_devExt, "cl_khr_dx9_media_sharing")) {
        g_skipWhy = "the device does not report cl_khr_dx9_media_sharing";
        return 0;
    }
    Dx9Resolve(mod, extPlatform, iapi);
    if (iapi->GetDeviceIDs == NULL || iapi->CreateSurface == NULL || iapi->Acquire == NULL ||
        iapi->Release == NULL) {
        g_skipWhy = "the cl_khr_dx9_media_sharing entry points are not resolvable through the extension lookup";
        return 0;
    }
    if (!g_clLuidOk) {
        g_skipWhy = "the CL device reports no usable adapter LUID, so no D3D9 device can share resources with it";
        return 0;
    }
    return 1;
}

/* 建 1x1 的隐藏窗口。WS_POPUP 且从不 ShowWindow：D3D9 只要求设备有一个窗口，画面不显示。 */
static int
Dx9WindowCreate(void)
{
    WNDCLASSEXW wc;
    HWND hwnd;

    if (g_hwnd != NULL) {
        return 1;
    }
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"clinterop_dx9_hidden";
    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        printf("   WARN RegisterClassExW werr=%lu\n", (unsigned long)GetLastError());
        return 0;
    }
    hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL, wc.hInstance, NULL);
    if (hwnd == NULL) {
        printf("   WARN CreateWindowExW werr=%lu\n", (unsigned long)GetLastError());
        return 0;
    }
    g_hwnd = hwnd;
    return 1;
}

/* 在 CL 设备的适配器上建 D3D9Ex 设备。适配器按 IDirect3D9Ex::GetAdapterLUID 的 8 字节与
 * CL_DEVICE_LUID_KHR 比，不按名称或序号：D3D9 只有一个真实适配器，但 LUID 是唯一可靠的对应。
 * 建不出时写一行原因并回 0（调用方记 SKIP）。 */
static int
Dx9DeviceGet(void)
{
    HRESULT hr;
    D3DPRESENT_PARAMETERS pp;
    UINT count;
    UINT i;
    DWORD behavior;

    if (g_deviceState > 0) {
        return 1;
    }
    if (g_deviceState < 0) {
        return 0;
    }
    hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &g_d3d9);
    if (FAILED(hr) || g_d3d9 == NULL) {
        FailHr("Direct3DCreate9Ex", "IDirect3D9Ex", "D3D_SDK_VERSION", (long)hr);
        g_skipWhy = "the D3D9Ex runtime is not available";
        g_deviceState = -1;
        return 0;
    }
    count = g_d3d9->lpVtbl->GetAdapterCount(g_d3d9);
    g_ordinal = count;   /* 找不到时留在范围外，下面按失败处理 */
    for (i = 0; i < count; i++) {
        LUID luid;
        D3DADAPTER_IDENTIFIER9 ident;

        memset(&luid, 0, sizeof luid);
        if (FAILED(g_d3d9->lpVtbl->GetAdapterLUID(g_d3d9, i, &luid))) {
            continue;
        }
        if (memcmp(&luid, g_clLuid, CL_LUID_SIZE_KHR) == 0) {
            g_ordinal = i;
            memset(&ident, 0, sizeof ident);
            if (SUCCEEDED(g_d3d9->lpVtbl->GetAdapterIdentifier(g_d3d9, i, 0, &ident))) {
                printf("   adapter[%u] \"%s\" matches CL_DEVICE_LUID_KHR\n", (unsigned)i, ident.Description);
            }
            break;
        }
    }
    if (g_ordinal >= count) {
        printf("   WARN step=select adapter object=D3D9 adapter param=CL_DEVICE_LUID_KHR err=0 "
               "(no adapter with this LUID)\n");
        g_skipWhy = "no D3D9 adapter has the LUID of the CL device";
        g_deviceState = -1;
        return 0;
    }
    if (!Dx9WindowCreate()) {
        g_skipWhy = "the hidden window for the D3D9 device could not be created";
        g_deviceState = -1;
        return 0;
    }
    memset(&pp, 0, sizeof pp);
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.BackBufferWidth = 1;
    pp.BackBufferHeight = 1;
    pp.BackBufferCount = 1;
    pp.hDeviceWindow = g_hwnd;
    behavior = D3DCREATE_HARDWARE_VERTEXPROCESSING;
    hr = g_d3d9->lpVtbl->CreateDeviceEx(g_d3d9, g_ordinal, D3DDEVTYPE_HAL, g_hwnd, behavior, &pp, NULL, &g_dev9);
    if (FAILED(hr) || g_dev9 == NULL) {
        printf("   WARN CreateDeviceEx (HARDWARE_VERTEXPROCESSING) hr=0x%08lx; retrying with "
               "D3DCREATE_SOFTWARE_VERTEXPROCESSING\n", (unsigned long)hr);
        g_dev9 = NULL;
        behavior = D3DCREATE_SOFTWARE_VERTEXPROCESSING;
        hr = g_d3d9->lpVtbl->CreateDeviceEx(g_d3d9, g_ordinal, D3DDEVTYPE_HAL, g_hwnd, behavior, &pp, NULL, &g_dev9);
    }
    if (FAILED(hr) || g_dev9 == NULL) {
        g_dev9 = NULL;
        FailHr("CreateDeviceEx", "D3D9Ex device", "D3DDEVTYPE_HAL windowed 1x1", (long)hr);
        g_skipWhy = "the D3D9Ex device could not be created on the CL device adapter";
        g_deviceState = -1;
        return 0;
    }
    printf("   D3D9Ex device on adapter[%u], hidden 1x1 window (never shown, never presented)\n",
           (unsigned)g_ordinal);
    g_deviceState = 1;
    return 1;
}

/* 建 DXVA-HD 设备，只给 dx9dev 的 DXVA 一项用。建不出时写一行 NOTE 并回 0：那是 D3D9 一侧的
 * 限制（适配器不报 D3DCAPS3_DXVAHD），CL 这一侧还没被问到。 */
static int
Dx9DxvaDeviceGet(void)
{
    HMODULE mod;
    PFN_DXVAHD_CreateDevice create;
    DXVAHD_CONTENT_DESC content;
    HRESULT hr;

    if (g_dxvahdState > 0) {
        return 1;
    }
    if (g_dxvahdState < 0) {
        return 0;
    }
    mod = LoadLibraryW(L"dxva2.dll");
    if (mod == NULL) {
        printf("   NOTE step=LoadLibraryW object=dxva2.dll werr=%lu (no DXVA-HD device; not judged)\n",
               (unsigned long)GetLastError());
        g_dxvahdState = -1;
        return 0;
    }
    create = (PFN_DXVAHD_CreateDevice)(void *)GetProcAddress(mod, "DXVAHD_CreateDevice");
    if (create == NULL) {
        printf("   NOTE step=GetProcAddress object=dxva2.dll param=DXVAHD_CreateDevice err=0 "
               "(no DXVA-HD device; not judged)\n");
        g_dxvahdState = -1;
        return 0;
    }
    memset(&content, 0, sizeof content);
    content.InputFrameFormat = DXVAHD_FRAME_FORMAT_PROGRESSIVE;
    content.InputFrameRate.Numerator = 30;
    content.InputFrameRate.Denominator = 1;
    content.InputWidth = IMG_W;
    content.InputHeight = IMG_H;
    content.OutputFrameRate.Numerator = 30;
    content.OutputFrameRate.Denominator = 1;
    content.OutputWidth = IMG_W;
    content.OutputHeight = IMG_H;
    hr = create(g_dev9, &content, DXVAHD_DEVICE_USAGE_PLAYBACK_NORMAL, NULL, &g_dxvahd);
    if (FAILED(hr) || g_dxvahd == NULL) {
        g_dxvahd = NULL;
        printf("   NOTE step=DXVAHD_CreateDevice object=IDXVAHD_Device param=64x64 hr=0x%08lx "
               "(the adapter reports no DXVA-HD; the DXVA item is not judged)\n",
               (unsigned long)hr);
        g_dxvahdState = -1;
        return 0;
    }
    printf("   IDXVAHD_Device created for the DXVA adapter type\n");
    g_dxvahdState = 1;
    return 1;
}

/* 进程退出前放掉共用的 D3D9 对象与窗口。 */
void
ClinteropDx9Release(void)
{
    if (g_dxvahd != NULL) {
        g_dxvahd->lpVtbl->Release(g_dxvahd);
        g_dxvahd = NULL;
    }
    if (g_dev9 != NULL) {
        g_dev9->lpVtbl->Release(g_dev9);
        g_dev9 = NULL;
    }
    if (g_d3d9 != NULL) {
        g_d3d9->lpVtbl->Release(g_d3d9);
        g_d3d9 = NULL;
    }
    if (g_hwnd != NULL) {
        DestroyWindow(g_hwnd);
        g_hwnd = NULL;
    }
    g_dxvahdState = 0;
    g_deviceState = 0;
}

/* 带 CL_CONTEXT_ADAPTER_D3D9EX_KHR 建上下文。不带 CL_CONTEXT_INTEROP_USER_SYNC：取得与释放由
 * 实现自己在 D3D9 设备上做事件查询。 */
static cl_context
Dx9ContextCreate(const API *api, cl_int *err)
{
    cl_context_properties props[3];

    props[0] = (cl_context_properties)CL_CONTEXT_ADAPTER_D3D9EX_KHR;
    props[1] = (cl_context_properties)(uintptr_t)g_dev9;
    props[2] = (cl_context_properties)0;
    return api->CreateContext(props, 1, &g_device, NULL, NULL, err);
}

/* 上下文上的命令队列。OpenCL 1.x 的实现没有 WithProperties 时退回旧入口。 */
static cl_command_queue
Dx9QueueCreate(const API *api, cl_context ctx, cl_int *err)
{
    if (api->CreateCommandQueueWithProperties != NULL) {
        cl_queue_properties qprops = 0;

        return api->CreateCommandQueueWithProperties(ctx, g_device, &qprops, err);
    }
    return api->CreateCommandQueue(ctx, g_device, 0, err);
}

/* ---- 辅助 ---------------------------------------------------------------------------------------- */
/* 建共享的渲染目标表面，pSharedHandle 回 D3DKMT 的 32 位全局共享句柄（存在 HANDLE 里）。
 * Lockable 取 FALSE：本程序不锁这张表面，读回走 D3DPOOL_SYSTEMMEM 的暂存表面；共享的可锁
 * 渲染目标在部分硬件上建不出来 [参考: ext-src/ms-win32-d3d9ex-sharing/dx9lh.md:94]。
 * D3D9 一侧建不出时打一行 NOTE（写出格式与 HRESULT）并回 NULL：这一项判的是 CL 一侧，
 * 建不出是 D3D9 一侧的限制，调用方记 SKIP。 */
static IDirect3DSurface9 *
Dx9CreateSharedRenderTarget(D3DFORMAT format, HANDLE *shared)
{
    IDirect3DSurface9 *surf = NULL;
    HRESULT hr;

    *shared = NULL;
    hr = g_dev9->lpVtbl->CreateRenderTarget(g_dev9, IMG_W, IMG_H, format, D3DMULTISAMPLE_NONE, 0, FALSE, &surf, shared);
    if (FAILED(hr) || surf == NULL) {
        printf("   NOTE step=CreateRenderTarget object=surface (A8R8G8B8-form) param=format=%u 64x64 shared "
               "hr=0x%08lx (the D3D9 side could not create it; not judged)\n", (unsigned)format, (unsigned long)hr);
        return NULL;
    }
    printf("   shared render target %ux%u format=%u shared handle 0x%lx\n", (unsigned)IMG_W, (unsigned)IMG_H,
           (unsigned)format, (unsigned long)(uintptr_t)*shared);
    return surf;
}

/* 建共享的离屏平面表面（NV12 用），pSharedHandle 回同一个种类的句柄。建不出时的处理同上。 */
static IDirect3DSurface9 *
Dx9CreateSharedOffscreen(D3DFORMAT format, HANDLE *shared)
{
    IDirect3DSurface9 *surf = NULL;
    HRESULT hr;

    *shared = NULL;
    hr = g_dev9->lpVtbl->CreateOffscreenPlainSurface(g_dev9, IMG_W, IMG_H, format, D3DPOOL_DEFAULT, &surf, shared);
    if (FAILED(hr) || surf == NULL) {
        printf("   NOTE step=CreateOffscreenPlainSurface object=surface param=format=%u 64x64 D3DPOOL_DEFAULT "
               "shared hr=0x%08lx (the D3D9 side could not create it; not judged)\n", (unsigned)format,
               (unsigned long)hr);
        return NULL;
    }
    printf("   shared offscreen surface %ux%u format=%u shared handle 0x%lx\n", (unsigned)IMG_W, (unsigned)IMG_H,
           (unsigned)format, (unsigned long)(uintptr_t)*shared);
    return surf;
}

/* 建对象必须被拒、且回 want。建成了对象、或回的不是 want，都记 FAIL，写出实际结果与期望。 */
static int
ExpectCreateReject(const API *api, cl_mem mem, cl_int err, cl_int want, const char *object, const char *param,
                   const char *why)
{
    if (mem != NULL) {
        printf("   FAIL step=clCreateFromDX9MediaSurfaceKHR object=%s param=%s err=%d (%s) (the driver created an "
               "object; expected %s: %s)\n", object, param, (int)err, ClErrorName(err), ClErrorName(want), why);
        api->ReleaseMemObject(mem);
        return 0;
    }
    if (err != want) {
        printf("   FAIL step=clCreateFromDX9MediaSurfaceKHR object=%s param=%s err=%d (%s) (expected %s: %s)\n", object,
               param, (int)err, ClErrorName(err), ClErrorName(want), why);
        return 0;
    }
    printf("   clCreateFromDX9MediaSurfaceKHR object=%s param=%s was rejected with %s\n", object, param,
           ClErrorName(want));
    return 1;
}

/* 设备是否报 __opencl_c_read_write_images。CL_DEVICE_OPENCL_C_FEATURES 是 OpenCL 3.0 的查询，
 * 3.0 以前的设备回 CL_INVALID_VALUE，按不报处理；查询出错同样按不报处理并打印原因，因为分开
 * 段在任何设备上都能编译。 */
static int
Dx9DeviceHasRwImages(const API *api)
{
    static const char kFeature[] = "__opencl_c_read_write_images";
    cl_name_version *features;
    size_t bytes = 0;
    size_t i;
    int found = 0;
    cl_int err;

    err = api->GetDeviceInfo(g_device, CL_DEVICE_OPENCL_C_FEATURES, 0, NULL, &bytes);
    if (err != CL_SUCCESS || bytes == 0) {
        printf("   CL_DEVICE_OPENCL_C_FEATURES query returned %s with %llu bytes; treated as no read-write images\n",
               ClErrorName(err), (unsigned long long)bytes);
        return 0;
    }
    features = (cl_name_version *)malloc(bytes);
    if (features == NULL) {
        printf("   CL_DEVICE_OPENCL_C_FEATURES: out of host memory for %llu bytes; treated as no read-write images\n",
               (unsigned long long)bytes);
        return 0;
    }
    err = api->GetDeviceInfo(g_device, CL_DEVICE_OPENCL_C_FEATURES, bytes, features, NULL);
    if (err != CL_SUCCESS) {
        printf("   CL_DEVICE_OPENCL_C_FEATURES query returned %s; treated as no read-write images\n", ClErrorName(err));
    } else {
        for (i = 0; i < bytes / sizeof *features; i++) {
            features[i].name[CL_NAME_VERSION_MAX_NAME_SIZE - 1] = '\0';
            if (strcmp(features[i].name, kFeature) == 0) {
                found = 1;
                break;
            }
        }
    }
    free(features);
    return found;
}

/* 按设备能力选内核源并编译：报读写映像时拼公共段与读写段、按 -cl-std=CL3.0 编，否则拼公共段
 * 与分开段、按缺省的 OpenCL C 1.x 编。打印所用的形式，失败时打印构建日志并回 0。 */
static int
BuildDx9Program(const API *api, cl_context ctx, const char *what, DX9_PROGRAM *out)
{
    const char *src[2];
    const char *options;
    const char *kernels;
    cl_program program;
    char log[2048];
    cl_int err;

    out->Program = NULL;
    out->Rw = Dx9DeviceHasRwImages(api);
    src[0] = g_dx9SourceCommon;
    if (out->Rw) {
        src[1] = g_dx9SourceRw;
        options = "-cl-std=CL3.0";
        kernels = "kernels=rgbswap,lumaaddone,chromacheck";
        printf("   kernels: read_write (the device reports __opencl_c_read_write_images; -cl-std=CL3.0)\n");
    } else {
        src[1] = g_dx9SourceSplit;
        options = "";
        kernels = "kernels=rgbcheck,rgbwrite,lumacheck,lumawrite,chromacheck";
        printf("   kernels: split read_only check + write_only write (the device does not report "
               "__opencl_c_read_write_images)\n");
    }
    program = api->CreateProgramWithSource(ctx, 2, src, NULL, &err);
    if (program == NULL || err != CL_SUCCESS) {
        FailStep("clCreateProgramWithSource", "program", "count=2 source=embedded", err);
        return 0;
    }
    err = api->BuildProgram(program, 1, &g_device, options, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clBuildProgram", what, kernels, err);
        log[0] = '\0';
        if (api->GetProgramBuildInfo(program, g_device, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL) == CL_SUCCESS) {
            log[sizeof log - 1] = '\0';
            printf("   build log: %s\n", log);
        }
        api->ReleaseProgram(program);
        return 0;
    }
    out->Program = program;
    return 1;
}

/* 0 个元素的计数缓冲，建好时内容为 0，内核原子加 1，最后阻塞读回。 */
static cl_mem
CreateBadCounter(const API *api, cl_context ctx, cl_int *err)
{
    const cl_uint zero = 0;

    return api->CreateBuffer(ctx, CL_MEM_READ_WRITE | CL_MEM_COPY_HOST_PTR, sizeof zero, (void *)&zero, err);
}

/* 读出计数缓冲并判：0 表示内核逐项核对没有发现不一致。 */
static int
ReadBadCounter(const API *api, cl_command_queue queue, cl_mem bad, const char *what)
{
    cl_uint count = 0xffffffffu;
    cl_int err;

    err = api->EnqueueReadBuffer(queue, bad, CL_TRUE, 0, sizeof count, &count, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReadBuffer", what, "count buffer size=4 blocking", err);
        return 0;
    }
    if (count != 0) {
        printf("   FAIL step=kernel check object=%s param=%u inconsistent texels err=0 (the kernel compared the "
               "content with its own pattern)\n", what, (unsigned)count);
        return 0;
    }
    printf("   %s: the kernel read back the expected content\n", what);
    return 1;
}

/* dx9rgb 写出的图案的字节序是 BGRA（CL_BGRA 图像的主机内存序）。与内核 rgbswap 的算式逐项相同。 */
static void
RgbPatternFill(unsigned char *buf)
{
    unsigned x;
    unsigned y;

    for (y = 0; y < IMG_H; y++) {
        for (x = 0; x < IMG_W; x++) {
            unsigned char *p = buf + ((size_t)y * IMG_W + x) * IMG_BPP;

            p[0] = (unsigned char)((x * 7u + y * 3u) % 247u);   /* B */
            p[1] = (unsigned char)((y * 5u) % 249u);            /* G */
            p[2] = (unsigned char)((x * 3u) % 251u);            /* R */
            p[3] = 200u;                                        /* A */
        }
    }
}

/* 亮度平面的图样，与内核 lumaaddone 的算式相同。 */
static unsigned char
LumaValue(unsigned x, unsigned y)
{
    return (unsigned char)((x * 3u + y * 5u) % 251u + 1u);
}

/* 色度平面的图样（每 2x2 一个色度样本），与内核 chromacheck 的算式相同。 */
static unsigned char
ChromaU(unsigned x, unsigned y)
{
    return (unsigned char)((x * 2u + y * 3u) % 241u + 1u);
}

static unsigned char
ChromaV(unsigned x, unsigned y)
{
    return (unsigned char)((x * 5u + y * 7u) % 239u + 1u);
}

/* ---- 测试项 -------------------------------------------------------------------------------------- */
/* dx9dev：隐藏窗口上建 D3D9Ex 设备，clGetDeviceIDsFromDX9MediaAdapterKHR 按三种适配器类型查询：
 *   - CL_ADAPTER_D3D9EX_KHR（IDirect3DDevice9Ex）：两种设备集都要回被测的 CL 设备；
 *   - CL_ADAPTER_D3D9_KHR（同一台 Ex 设备也是 IDirect3DDevice9）：回被测的 CL 设备；
 *   - CL_ADAPTER_DXVA_KHR（IDXVAHD_Device）：本实现不支持，只有它时回 CL_DEVICE_NOT_FOUND；
 *     与 D3D9Ex 同列一项时 DXVA 项跳过，仍回 D3D9Ex 的 LUID 对应的设备。
 * 建不出 IDXVAHD_Device 时只写一行 NOTE、不判 DXVA 一支（那是 D3D9 一侧的限制）。 */
int
RunDx9Dev(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    DX9_API iapi;
    cl_dx9_media_adapter_type_khr types[2];
    void *objects[2];
    cl_device_id got = NULL;
    cl_uint count = 0;
    cl_int err;
    int ok = 1;

    (void)api;
    if (!Dx9EntriesReady(mod, extPlatform, &iapi) || !Dx9DeviceGet()) {
        return TEST_SKIP;
    }

    /* D3D9Ex 设备，两种设备集 */
    types[0] = CL_ADAPTER_D3D9EX_KHR;
    objects[0] = (void *)g_dev9;
    err = iapi.GetDeviceIDs(g_platform, 1, types, objects, CL_PREFERRED_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR, 1, &got,
                            &count);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceIDsFromDX9MediaAdapterKHR", "type=CL_ADAPTER_D3D9EX_KHR set=PREFERRED", "num_entries=1",
                 err);
        ok = 0;
    } else if (count != 1 || got != g_device) {
        printf("   FAIL step=clGetDeviceIDsFromDX9MediaAdapterKHR object=type=CL_ADAPTER_D3D9EX_KHR set=PREFERRED "
               "param=num_devices=%u device=%p err=0 (expected 1 and the tested CL device %p)\n",
               (unsigned)count, (void *)got, (void *)g_device);
        ok = 0;
    } else {
        printf("   clGetDeviceIDsFromDX9MediaAdapterKHR type=CL_ADAPTER_D3D9EX_KHR set=PREFERRED returned the tested "
               "CL device\n");
    }
    got = NULL;
    count = 0;
    err = iapi.GetDeviceIDs(g_platform, 1, types, objects, CL_ALL_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR, 1, &got, &count);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceIDsFromDX9MediaAdapterKHR", "type=CL_ADAPTER_D3D9EX_KHR set=ALL", "num_entries=1", err);
        ok = 0;
    } else if (count != 1 || got != g_device) {
        printf("   FAIL step=clGetDeviceIDsFromDX9MediaAdapterKHR object=type=CL_ADAPTER_D3D9EX_KHR set=ALL "
               "param=num_devices=%u device=%p err=0 (expected 1 and the tested CL device %p)\n",
               (unsigned)count, (void *)got, (void *)g_device);
        ok = 0;
    } else {
        printf("   clGetDeviceIDsFromDX9MediaAdapterKHR type=CL_ADAPTER_D3D9EX_KHR set=ALL returned the tested CL "
               "device\n");
    }

    /* 同一台 Ex 设备按 IDirect3DDevice9 交 */
    types[0] = CL_ADAPTER_D3D9_KHR;
    got = NULL;
    count = 0;
    err = iapi.GetDeviceIDs(g_platform, 1, types, objects, CL_PREFERRED_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR, 1, &got,
                            &count);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceIDsFromDX9MediaAdapterKHR", "type=CL_ADAPTER_D3D9_KHR set=PREFERRED", "num_entries=1",
                 err);
        ok = 0;
    } else if (count != 1 || got != g_device) {
        printf("   FAIL step=clGetDeviceIDsFromDX9MediaAdapterKHR object=type=CL_ADAPTER_D3D9_KHR set=PREFERRED "
               "param=num_devices=%u device=%p err=0 (expected 1 and the tested CL device %p)\n",
               (unsigned)count, (void *)got, (void *)g_device);
        ok = 0;
    } else {
        printf("   clGetDeviceIDsFromDX9MediaAdapterKHR type=CL_ADAPTER_D3D9_KHR set=PREFERRED returned the tested "
               "CL device\n");
    }

    /* DXVA 一支 */
    if (!Dx9DxvaDeviceGet()) {
        printf("   the DXVA item is not judged (no IDXVAHD_Device)\n");
        return ok ? TEST_PASS : TEST_FAIL;
    }
    types[0] = CL_ADAPTER_DXVA_KHR;
    objects[0] = (void *)g_dxvahd;
    got = NULL;
    count = 0;
    err = iapi.GetDeviceIDs(g_platform, 1, types, objects, CL_PREFERRED_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR, 1, &got,
                            &count);
    if (err != CL_DEVICE_NOT_FOUND) {
        printf("   FAIL step=clGetDeviceIDsFromDX9MediaAdapterKHR object=type=CL_ADAPTER_DXVA_KHR param=num_entries=1 "
               "err=%d (%s) (expected CL_DEVICE_NOT_FOUND: this implementation does not support DXVA adapters)\n",
               (int)err, ClErrorName(err));
        ok = 0;
    } else {
        printf("   clGetDeviceIDsFromDX9MediaAdapterKHR with only CL_ADAPTER_DXVA_KHR returned CL_DEVICE_NOT_FOUND\n");
    }
    /* 与 D3D9Ex 同列一项：DXVA 项跳过，D3D9Ex 的 LUID 仍对上 */
    types[0] = CL_ADAPTER_DXVA_KHR;
    types[1] = CL_ADAPTER_D3D9EX_KHR;
    objects[1] = (void *)g_dev9;
    got = NULL;
    count = 0;
    err = iapi.GetDeviceIDs(g_platform, 2, types, objects, CL_PREFERRED_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR, 1, &got,
                            &count);
    if (err != CL_SUCCESS || count != 1 || got != g_device) {
        printf("   FAIL step=clGetDeviceIDsFromDX9MediaAdapterKHR object=type=DXVA + D3D9EX param=num_devices=%u "
               "device=%p err=%d (%s) (expected 1 and the tested CL device %p: the DXVA item is skipped)\n",
               (unsigned)count, (void *)got, (int)err, ClErrorName(err), (void *)g_device);
        ok = 0;
    } else {
        printf("   the DXVA item was skipped and the D3D9Ex item still returned the tested CL device\n");
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* dx9rgb：64x64 共享 A8R8G8B8 渲染目标表面，ColorFill 成 0xFF336699，经 clCreateFromDX9MediaSurfaceKHR
 * 建图像对象（CL_BGRA + CL_UNORM_INT8）。取得、内核 rgbswap 按坐标核对底色并写新图案、释放，
 * 再用 GetRenderTargetData 拷进 D3DPOOL_SYSTEMMEM 的离屏表面，LockRect 逐字节读回比对。 */
int
RunDx9Rgb(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    DX9_API iapi;
    IDirect3DSurface9 *surf = NULL;
    IDirect3DSurface9 *stg = NULL;
    HANDLE shared = NULL;
    cl_context ctx = NULL;
    cl_command_queue queue = NULL;
    cl_mem img = NULL;
    cl_mem bad = NULL;
    DX9_PROGRAM program = {NULL, 0};
    cl_kernel kernel = NULL;
    cl_kernel writeKernel = NULL;
    const char *kernelName;
    cl_image_format fmt;
    size_t global[2];
    cl_int err = CL_SUCCESS;
    HRESULT hr;
    unsigned char *want = NULL;
    int acquired = 0;
    int skip = 0;
    int ok = 0;

    if (!Dx9EntriesReady(mod, extPlatform, &iapi) || !Dx9DeviceGet()) {
        return TEST_SKIP;
    }
    ctx = Dx9ContextCreate(api, &err);
    if (ctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context (D3D9Ex)", "CL_CONTEXT_ADAPTER_D3D9EX_KHR", err);
        goto done;
    }
    queue = Dx9QueueCreate(api, ctx, &err);
    if (queue == NULL || err != CL_SUCCESS) {
        FailStep("clCreateCommandQueueWithProperties", "queue (D3D9Ex)", "CL_QUEUE_PROPERTIES=0", err);
        goto done;
    }
    surf = Dx9CreateSharedRenderTarget(D3DFMT_A8R8G8B8, &shared);
    if (surf == NULL) {
        g_skipWhy = "the D3D9 side could not create a shared A8R8G8B8 render target (see the NOTE above)";
        skip = 1;
        goto done;
    }
    hr = g_dev9->lpVtbl->ColorFill(g_dev9, surf, NULL, FILL_D3DCOLOR);
    if (FAILED(hr)) {
        FailHr("ColorFill", "surface (render target)", "D3DCOLOR 0xFF336699", (long)hr);
        goto done;
    }
    printf("   ColorFill D3DCOLOR 0xFF336699\n");

    {
        cl_dx9_surface_info_khr info;

        info.resource = surf;
        info.shared_handle = shared;
        img = iapi.CreateSurface(ctx, CL_MEM_READ_WRITE, CL_ADAPTER_D3D9EX_KHR, &info, 0, &err);
    }
    if (img == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromDX9MediaSurfaceKHR", "image2d (D3D9Ex, A8R8G8B8)",
                 "adapter_type=CL_ADAPTER_D3D9EX_KHR plane=0 flags=READ_WRITE", err);
        goto done;
    }
    printf("   image2d from the D3D9Ex surface %p\n", (void *)img);

    /* 图像信息：A8R8G8B8 映射成 CL_BGRA + CL_UNORM_INT8，宽高就是表面的大小，平面号为 0。 */
    {
        size_t w = 0;
        size_t h = 0;
        cl_uint plane = 0xffffffffu;
        cl_dx9_media_adapter_type_khr adapterType = 0;
        cl_dx9_surface_info_khr got;

        memset(&got, 0, sizeof got);
        memset(&fmt, 0, sizeof fmt);
        err = api->GetImageInfo(img, CL_IMAGE_WIDTH, sizeof w, &w, NULL);
        if (err == CL_SUCCESS) {
            err = api->GetImageInfo(img, CL_IMAGE_HEIGHT, sizeof h, &h, NULL);
        }
        if (err == CL_SUCCESS) {
            err = api->GetImageInfo(img, CL_IMAGE_FORMAT, sizeof fmt, &fmt, NULL);
        }
        if (err == CL_SUCCESS) {
            err = api->GetImageInfo(img, CL_IMAGE_DX9_MEDIA_PLANE_KHR, sizeof plane, &plane, NULL);
        }
        if (err == CL_SUCCESS) {
            err = api->GetMemObjectInfo(img, CL_MEM_DX9_MEDIA_ADAPTER_TYPE_KHR, sizeof adapterType, &adapterType, NULL);
        }
        if (err == CL_SUCCESS) {
            err = api->GetMemObjectInfo(img, CL_MEM_DX9_MEDIA_SURFACE_INFO_KHR, sizeof got, &got, NULL);
        }
        if (err != CL_SUCCESS) {
            FailStep("clGetImageInfo/clGetMemObjectInfo", "image2d (from D3D9Ex)", "geometry, format and plane", err);
            goto done;
        }
        if (w != IMG_W || h != IMG_H || fmt.image_channel_order != CL_BGRA || fmt.image_channel_data_type != CL_UNORM_INT8 ||
            plane != 0 || adapterType != CL_ADAPTER_D3D9EX_KHR || got.resource != surf || got.shared_handle != shared) {
            printf("   FAIL step=clGetImageInfo object=image2d (from D3D9Ex) param=geometry/format/plane err=0 "
                   "(got %ux%u order=%u type=%u plane=%u adapter_type=0x%x resource=%p handle=0x%lx)\n",
                   (unsigned)w, (unsigned)h, (unsigned)fmt.image_channel_order, (unsigned)fmt.image_channel_data_type,
                   (unsigned)plane, (unsigned)adapterType, (void *)got.resource, (unsigned long)(uintptr_t)got.shared_handle);
            goto done;
        }
        printf("   image2d is %ux%u CL_BGRA + CL_UNORM_INT8, plane 0, adapter_type CL_ADAPTER_D3D9EX_KHR\n",
               (unsigned)w, (unsigned)h);
    }

    if (!BuildDx9Program(api, ctx, "program:dx9rgb", &program)) {
        goto done;
    }
    /* 读写段一个内核 rgbswap；分开段 rgbcheck 与它参数相同，另加只写的 rgbwrite。 */
    kernelName = program.Rw ? "rgbswap" : "rgbcheck";
    kernel = api->CreateKernel(program.Program, kernelName, &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", kernelName, "image check kernel", err);
        goto done;
    }
    if (!program.Rw) {
        writeKernel = api->CreateKernel(program.Program, "rgbwrite", &err);
        if (writeKernel == NULL || err != CL_SUCCESS) {
            FailStep("clCreateKernel", "rgbwrite", "write_only image kernel", err);
            goto done;
        }
    }
    bad = CreateBadCounter(api, ctx, &err);
    if (bad == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer:badcount", "size=4 flags=READ_WRITE|COPY_HOST_PTR", err);
        goto done;
    }
    {
        const cl_uint eR = FILL_R;
        const cl_uint eG = FILL_G;
        const cl_uint eB = FILL_B;
        const cl_uint eA = FILL_A;

        err = api->SetKernelArg(kernel, 0, sizeof img, &img);
        if (err == CL_SUCCESS) {
            err = api->SetKernelArg(kernel, 1, sizeof eR, &eR);
        }
        if (err == CL_SUCCESS) {
            err = api->SetKernelArg(kernel, 2, sizeof eG, &eG);
        }
        if (err == CL_SUCCESS) {
            err = api->SetKernelArg(kernel, 3, sizeof eB, &eB);
        }
        if (err == CL_SUCCESS) {
            err = api->SetKernelArg(kernel, 4, sizeof eA, &eA);
        }
        if (err == CL_SUCCESS) {
            err = api->SetKernelArg(kernel, 5, sizeof bad, &bad);
        }
        if (err == CL_SUCCESS && writeKernel != NULL) {
            err = api->SetKernelArg(writeKernel, 0, sizeof img, &img);
        }
    }
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", kernelName, "image, four expected channels, counter (and rgbwrite image)", err);
        goto done;
    }
    err = iapi.Acquire(queue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireDX9MediaSurfacesKHR", "image2d (from D3D9Ex)", "num_objects=1", err);
        goto done;
    }
    acquired = 1;
    global[0] = IMG_W;
    global[1] = IMG_H;
    /* 按序队列：rgbwrite 在 rgbcheck 读完之后才开始。 */
    err = api->EnqueueNDRangeKernel(queue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
    if (err == CL_SUCCESS && writeKernel != NULL) {
        err = api->EnqueueNDRangeKernel(queue, writeKernel, 2, NULL, global, NULL, 0, NULL, NULL);
    }
    if (err != CL_SUCCESS) {
        FailStep(program.Rw ? "kernel:rgbswap" : "kernel:rgbcheck,rgbwrite", "image2d (from D3D9Ex)", "global=64x64",
                 err);
        goto done;
    }
    err = iapi.Release(queue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseDX9MediaSurfacesKHR", "image2d (from D3D9Ex)", "num_objects=1", err);
        goto done;
    }
    acquired = 0;
    if (!ReadBadCounter(api, queue, bad, "image2d (from D3D9Ex)")) {
        goto done;
    }
    printf("   %s: %ux%u texels on the device\n", program.Rw ? "rgbswap" : "rgbcheck+rgbwrite", (unsigned)IMG_W,
           (unsigned)IMG_H);

    /* D3D9 一侧读回：渲染目标 → 系统内存的离屏表面 → LockRect。 */
    hr = g_dev9->lpVtbl->CreateOffscreenPlainSurface(g_dev9, IMG_W, IMG_H, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &stg,
                                                     NULL);
    if (FAILED(hr) || stg == NULL) {
        FailHr("CreateOffscreenPlainSurface", "staging surface", "D3DFMT_A8R8G8B8 D3DPOOL_SYSTEMMEM", (long)hr);
        goto done;
    }
    hr = g_dev9->lpVtbl->GetRenderTargetData(g_dev9, surf, stg);
    if (FAILED(hr)) {
        FailHr("GetRenderTargetData", "surface (render target)", "staging surface 64x64 A8R8G8B8", (long)hr);
        goto done;
    }
    {
        D3DLOCKED_RECT lr;

        memset(&lr, 0, sizeof lr);
        hr = stg->lpVtbl->LockRect(stg, &lr, NULL, D3DLOCK_READONLY);
        if (FAILED(hr) || lr.pBits == NULL) {
            FailHr("LockRect", "staging surface", "D3DLOCK_READONLY", (long)hr);
            goto done;
        }
        want = (unsigned char *)malloc(TOTAL_BYTES);
        if (want == NULL) {
            stg->lpVtbl->UnlockRect(stg);
            printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 (out of host memory)\n",
                   (unsigned long long)TOTAL_BYTES);
            goto done;
        }
        RgbPatternFill(want);
        ok = CompareRows((const unsigned char *)lr.pBits, (size_t)lr.Pitch, want, IMG_W, IMG_H,
                         "D3D9 surface readback");
        stg->lpVtbl->UnlockRect(stg);
        if (!ok) {
            printf("   FAIL step=compare object=D3D9 surface readback param=64x64 A8R8G8B8 err=0 (content mismatch)\n");
        }
    }

done:
    if (acquired) {
        err = iapi.Release(queue, 1, &img, 0, NULL, NULL);
        if (err != CL_SUCCESS) {
            FailStep("clEnqueueReleaseDX9MediaSurfacesKHR", "image2d (from D3D9Ex)", "num_objects=1 (failure path)", err);
        }
        api->Finish(queue);
    }
    free(want);
    if (writeKernel != NULL) {
        api->ReleaseKernel(writeKernel);
    }
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (bad != NULL) {
        api->ReleaseMemObject(bad);
    }
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    if (program.Program != NULL) {
        api->ReleaseProgram(program.Program);
    }
    if (queue != NULL) {
        api->ReleaseCommandQueue(queue);
    }
    if (ctx != NULL) {
        api->ReleaseContext(ctx);
    }
    if (stg != NULL) {
        stg->lpVtbl->Release(stg);
    }
    if (surf != NULL) {
        surf->lpVtbl->Release(surf);
    }
    if (skip) {
        return TEST_SKIP;
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* dx9nv12：64x64 共享 NV12 离屏表面，LockRect 写入亮度与色度图样；两个平面各建一个对象：
 * 平面 0 是 CL_R + CL_UNORM_INT8、64x64，平面 1 是 CL_RG + CL_UNORM_INT8、32x32。取得两个对象、
 * 内核 lumaaddone 核对亮度后每字节加 1、chromacheck 核对色度、释放；再 LockRect 读回，亮度
 * 等于图样加 1、色度不变。色度平面在分配里的偏移按设计取 行距 x 对齐高度（64x64 时就是 64 行），
 * 这次读回正好核对这个偏移。 */
int
RunDx9Nv12(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    DX9_API iapi;
    IDirect3DSurface9 *surf = NULL;
    HANDLE shared = NULL;
    cl_context ctx = NULL;
    cl_command_queue queue = NULL;
    cl_mem luma = NULL;
    cl_mem chroma = NULL;
    cl_mem bad = NULL;
    DX9_PROGRAM program = {NULL, 0};
    cl_kernel lumaKernel = NULL;
    cl_kernel lumaWriteKernel = NULL;
    const char *lumaName;
    cl_kernel chromaKernel = NULL;
    cl_image_format fmt;
    cl_dx9_surface_info_khr info;
    size_t lumaGlobal[2];
    size_t chromaGlobal[2];
    cl_int err = CL_SUCCESS;
    HRESULT hr;
    D3DLOCKED_RECT lr;
    int locked = 0;
    int acquired = 0;
    int skip = 0;
    int ok = 0;

    if (!Dx9EntriesReady(mod, extPlatform, &iapi) || !Dx9DeviceGet()) {
        return TEST_SKIP;
    }
    ctx = Dx9ContextCreate(api, &err);
    if (ctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context (D3D9Ex)", "CL_CONTEXT_ADAPTER_D3D9EX_KHR", err);
        goto done;
    }
    queue = Dx9QueueCreate(api, ctx, &err);
    if (queue == NULL || err != CL_SUCCESS) {
        FailStep("clCreateCommandQueueWithProperties", "queue (D3D9Ex)", "CL_QUEUE_PROPERTIES=0", err);
        goto done;
    }
    surf = Dx9CreateSharedOffscreen(DX9_FMT_NV12, &shared);
    if (surf == NULL) {
        g_skipWhy = "the D3D9 side could not create a shared NV12 offscreen surface (see the NOTE above)";
        skip = 1;
        goto done;
    }

    /* 亮度平面在前（宽 x 高），色度平面紧随其后（半宽 x 半高），两行都按 LockRect 给的行距排。 */
    memset(&lr, 0, sizeof lr);
    hr = surf->lpVtbl->LockRect(surf, &lr, NULL, 0);
    if (FAILED(hr) || lr.pBits == NULL) {
        FailHr("LockRect", "surface (NV12)", "D3DPOOL_DEFAULT shared", (long)hr);
        goto done;
    }
    locked = 1;
    {
        size_t pitch = (size_t)lr.Pitch;
        unsigned char *base = (unsigned char *)lr.pBits;
        unsigned x;
        unsigned y;

        printf("   NV12 surface locked, pitch %llu bytes\n", (unsigned long long)pitch);
        for (y = 0; y < NV12_LUMA_H; y++) {
            for (x = 0; x < NV12_LUMA_W; x++) {
                base[(size_t)y * pitch + x] = LumaValue(x, y);
            }
        }
        for (y = 0; y < NV12_CHROMA_H; y++) {
            unsigned char *row = base + (size_t)NV12_LUMA_H * pitch + (size_t)y * pitch;

            for (x = 0; x < NV12_CHROMA_W; x++) {
                row[x * 2u] = ChromaU(x, y);
                row[x * 2u + 1u] = ChromaV(x, y);
            }
        }
    }
    hr = surf->lpVtbl->UnlockRect(surf);
    locked = 0;
    if (FAILED(hr)) {
        FailHr("UnlockRect", "surface (NV12)", "after writing the pattern", (long)hr);
        goto done;
    }

    info.resource = surf;
    info.shared_handle = shared;
    luma = iapi.CreateSurface(ctx, CL_MEM_READ_WRITE, CL_ADAPTER_D3D9EX_KHR, &info, 0, &err);
    if (luma == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromDX9MediaSurfaceKHR", "image2d (D3D9Ex, NV12 plane 0)",
                 "adapter_type=CL_ADAPTER_D3D9EX_KHR plane=0 flags=READ_WRITE", err);
        goto done;
    }
    chroma = iapi.CreateSurface(ctx, CL_MEM_READ_WRITE, CL_ADAPTER_D3D9EX_KHR, &info, 1, &err);
    if (chroma == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromDX9MediaSurfaceKHR", "image2d (D3D9Ex, NV12 plane 1)",
                 "adapter_type=CL_ADAPTER_D3D9EX_KHR plane=1 flags=READ_WRITE", err);
        goto done;
    }
    printf("   image2d plane 0 %p, plane 1 %p from the same NV12 surface\n", (void *)luma, (void *)chroma);

    /* 两个平面的宽高、格式与平面号。平面 0：64x64、CL_R、CL_UNORM_INT8；平面 1：32x32、CL_RG、
     * CL_UNORM_INT8。 */
    {
        static const struct {
            size_t W;
            size_t H;
            cl_channel_order Order;
            cl_uint Plane;
            const char *Name;
        } cases[2] = {
            {NV12_LUMA_W, NV12_LUMA_H, CL_R, 0, "plane 0"},
            {NV12_CHROMA_W, NV12_CHROMA_H, CL_RG, 1, "plane 1"},
        };
        unsigned i;

        for (i = 0; i < 2; i++) {
            size_t w = 0;
            size_t h = 0;
            cl_uint plane = 0xffffffffu;

            memset(&fmt, 0, sizeof fmt);
            err = api->GetImageInfo(i == 0 ? luma : chroma, CL_IMAGE_WIDTH, sizeof w, &w, NULL);
            if (err == CL_SUCCESS) {
                err = api->GetImageInfo(i == 0 ? luma : chroma, CL_IMAGE_HEIGHT, sizeof h, &h, NULL);
            }
            if (err == CL_SUCCESS) {
                err = api->GetImageInfo(i == 0 ? luma : chroma, CL_IMAGE_FORMAT, sizeof fmt, &fmt, NULL);
            }
            if (err == CL_SUCCESS) {
                err = api->GetImageInfo(i == 0 ? luma : chroma, CL_IMAGE_DX9_MEDIA_PLANE_KHR, sizeof plane, &plane, NULL);
            }
            if (err != CL_SUCCESS) {
                FailStep("clGetImageInfo", cases[i].Name, "width, height, format and plane", err);
                goto done;
            }
            if (w != cases[i].W || h != cases[i].H || fmt.image_channel_order != cases[i].Order ||
                fmt.image_channel_data_type != CL_UNORM_INT8 || plane != cases[i].Plane) {
                printf("   FAIL step=clGetImageInfo object=%s param=width/height/format/plane err=0 "
                       "(got %ux%u order=%u type=%u plane=%u, expected %ux%u order=%u type=%u plane=%u)\n",
                       cases[i].Name, (unsigned)w, (unsigned)h, (unsigned)fmt.image_channel_order,
                       (unsigned)fmt.image_channel_data_type, (unsigned)plane, (unsigned)cases[i].W,
                       (unsigned)cases[i].H, (unsigned)cases[i].Order, (unsigned)CL_UNORM_INT8,
                       (unsigned)cases[i].Plane);
                goto done;
            }
            printf("   %s is %ux%u order=%u CL_UNORM_INT8 plane=%u\n", cases[i].Name, (unsigned)w, (unsigned)h,
                   (unsigned)cases[i].Order, (unsigned)cases[i].Plane);
        }
    }

    if (!BuildDx9Program(api, ctx, "program:dx9nv12", &program)) {
        goto done;
    }
    /* 读写段一个内核 lumaaddone；分开段 lumacheck 与它参数相同，另加只写的 lumawrite。 */
    lumaName = program.Rw ? "lumaaddone" : "lumacheck";
    lumaKernel = api->CreateKernel(program.Program, lumaName, &err);
    if (lumaKernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", lumaName, "luma check kernel", err);
        goto done;
    }
    if (!program.Rw) {
        lumaWriteKernel = api->CreateKernel(program.Program, "lumawrite", &err);
        if (lumaWriteKernel == NULL || err != CL_SUCCESS) {
            FailStep("clCreateKernel", "lumawrite", "write_only image kernel", err);
            goto done;
        }
    }
    chromaKernel = api->CreateKernel(program.Program, "chromacheck", &err);
    if (chromaKernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:chromacheck", "name=chromacheck", err);
        goto done;
    }
    bad = CreateBadCounter(api, ctx, &err);
    if (bad == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer:badcount", "size=4 flags=READ_WRITE|COPY_HOST_PTR", err);
        goto done;
    }
    err = api->SetKernelArg(lumaKernel, 0, sizeof luma, &luma);
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(lumaKernel, 1, sizeof bad, &bad);
    }
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(chromaKernel, 0, sizeof chroma, &chroma);
    }
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(chromaKernel, 1, sizeof bad, &bad);
    }
    if (err == CL_SUCCESS && lumaWriteKernel != NULL) {
        err = api->SetKernelArg(lumaWriteKernel, 0, sizeof luma, &luma);
    }
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", program.Rw ? "kernel:lumaaddone,chromacheck" : "kernel:lumacheck,lumawrite,chromacheck",
                 "image and counter", err);
        goto done;
    }
    {
        cl_mem objects[2];

        objects[0] = luma;
        objects[1] = chroma;
        err = iapi.Acquire(queue, 2, objects, 0, NULL, NULL);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireDX9MediaSurfacesKHR", "image2d plane 0 and plane 1", "num_objects=2", err);
        goto done;
    }
    acquired = 1;
    lumaGlobal[0] = NV12_LUMA_W;
    lumaGlobal[1] = NV12_LUMA_H;
    chromaGlobal[0] = NV12_CHROMA_W;
    chromaGlobal[1] = NV12_CHROMA_H;
    /* 按序队列：lumawrite 在 lumacheck 读完之后才开始。 */
    err = api->EnqueueNDRangeKernel(queue, lumaKernel, 2, NULL, lumaGlobal, NULL, 0, NULL, NULL);
    if (err == CL_SUCCESS && lumaWriteKernel != NULL) {
        err = api->EnqueueNDRangeKernel(queue, lumaWriteKernel, 2, NULL, lumaGlobal, NULL, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->EnqueueNDRangeKernel(queue, chromaKernel, 2, NULL, chromaGlobal, NULL, 0, NULL, NULL);
    }
    if (err != CL_SUCCESS) {
        FailStep(program.Rw ? "kernel:lumaaddone,chromacheck" : "kernel:lumacheck,lumawrite,chromacheck", "image2d plane 0 and plane 1", "global=64x64 and 32x32", err);
        goto done;
    }
    {
        cl_mem objects[2];

        objects[0] = luma;
        objects[1] = chroma;
        err = iapi.Release(queue, 2, objects, 0, NULL, NULL);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseDX9MediaSurfacesKHR", "image2d plane 0 and plane 1", "num_objects=2", err);
        goto done;
    }
    acquired = 0;
    if (!ReadBadCounter(api, queue, bad, "image2d plane 0 and plane 1")) {
        goto done;
    }

    /* 读回：亮度等于图样加 1，色度不变。色度平面在 行距 x 64 处，这一处对不上就说明 CL 的平面 1
     * 看的不是设计规定的偏移。 */
    memset(&lr, 0, sizeof lr);
    hr = surf->lpVtbl->LockRect(surf, &lr, NULL, 0);
    if (FAILED(hr) || lr.pBits == NULL) {
        FailHr("LockRect", "surface (NV12)", "readback", (long)hr);
        goto done;
    }
    locked = 1;
    {
        size_t pitch = (size_t)lr.Pitch;
        const unsigned char *base = (const unsigned char *)lr.pBits;
        unsigned long long badLuma = 0;
        unsigned long long badChroma = 0;
        unsigned long long shown = 0;
        unsigned x;
        unsigned y;

        for (y = 0; y < NV12_LUMA_H; y++) {
            const unsigned char *row = base + (size_t)y * pitch;

            for (x = 0; x < NV12_LUMA_W; x++) {
                unsigned char want = (unsigned char)(LumaValue(x, y) + 1u);

                if (row[x] != want) {
                    if (shown < (unsigned long long)MISMATCH_SHOWN) {
                        printf("   mismatch luma got=%u want=%u (x=%u y=%u)\n", (unsigned)row[x], (unsigned)want,
                               x, y);
                        shown++;
                    }
                    badLuma++;
                }
            }
        }
        for (y = 0; y < NV12_CHROMA_H; y++) {
            const unsigned char *row = base + (size_t)NV12_LUMA_H * pitch + (size_t)y * pitch;

            for (x = 0; x < NV12_CHROMA_W; x++) {
                if (row[x * 2u] != ChromaU(x, y) || row[x * 2u + 1u] != ChromaV(x, y)) {
                    if (shown < (unsigned long long)MISMATCH_SHOWN) {
                        printf("   mismatch chroma got=(%u,%u) want=(%u,%u) (x=%u y=%u)\n", (unsigned)row[x * 2u],
                               (unsigned)row[x * 2u + 1u], (unsigned)ChromaU(x, y), (unsigned)ChromaV(x, y), x, y);
                        shown++;
                    }
                    badChroma++;
                }
            }
        }
        printf("   NV12 readback: %llu of %u luma bytes differ, %llu of %u chroma bytes differ\n", badLuma,
               (unsigned)(NV12_LUMA_W * NV12_LUMA_H), badChroma, (unsigned)(NV12_CHROMA_W * NV12_CHROMA_H * 2u));
        ok = (badLuma == 0 && badChroma == 0);
        if (!ok) {
            printf("   FAIL step=compare object=NV12 surface readback param=plane 0 +1, plane 1 unchanged err=0 "
                   "(content mismatch)\n");
        }
    }

done:
    if (locked) {
        surf->lpVtbl->UnlockRect(surf);
    }
    if (acquired) {
        cl_mem objects[2];

        objects[0] = luma;
        objects[1] = chroma;
        err = iapi.Release(queue, 2, objects, 0, NULL, NULL);
        if (err != CL_SUCCESS) {
            FailStep("clEnqueueReleaseDX9MediaSurfacesKHR", "image2d plane 0 and plane 1", "num_objects=2 (failure path)",
                     err);
        }
        api->Finish(queue);
    }
    if (lumaWriteKernel != NULL) {
        api->ReleaseKernel(lumaWriteKernel);
    }
    if (lumaKernel != NULL) {
        api->ReleaseKernel(lumaKernel);
    }
    if (chromaKernel != NULL) {
        api->ReleaseKernel(chromaKernel);
    }
    if (bad != NULL) {
        api->ReleaseMemObject(bad);
    }
    if (luma != NULL) {
        api->ReleaseMemObject(luma);
    }
    if (chroma != NULL) {
        api->ReleaseMemObject(chroma);
    }
    if (program.Program != NULL) {
        api->ReleaseProgram(program.Program);
    }
    if (queue != NULL) {
        api->ReleaseCommandQueue(queue);
    }
    if (ctx != NULL) {
        api->ReleaseContext(ctx);
    }
    if (surf != NULL) {
        surf->lpVtbl->Release(surf);
    }
    if (skip) {
        return TEST_SKIP;
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* dx9noshare：三种不合条件的调用都要被拒：
 *   1. 不带共享句柄的表面（shared_handle 为 NULL）：CL_INVALID_DX9_MEDIA_SURFACE_KHR；
 *   2. X8R8G8B8 的表面：格式不在 D3D9 / DXGI / gallium 线性导入表的交集里，
 *      CL_INVALID_IMAGE_FORMAT_DESCRIPTOR；
 *   3. adapter_type 为 CL_ADAPTER_DXVA_KHR：上下文不是按 DXVA 适配器建的，本实现也不支持它，
 *      CL_INVALID_OPERATION。
 * 建成了对象、或回的不是这些码，都记 FAIL。三项都被拒时记 PASS，行尾写 rejected。 */
int
RunDx9Noshare(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    DX9_API iapi;
    IDirect3DSurface9 *plain = NULL;
    IDirect3DSurface9 *x8 = NULL;
    HANDLE x8Shared = NULL;
    cl_context ctx = NULL;
    cl_dx9_surface_info_khr info;
    cl_mem mem;
    cl_int err = CL_SUCCESS;
    HRESULT hr;
    int ok = 1;

    if (!Dx9EntriesReady(mod, extPlatform, &iapi) || !Dx9DeviceGet()) {
        return TEST_SKIP;
    }
    ctx = Dx9ContextCreate(api, &err);
    if (ctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context (D3D9Ex)", "CL_CONTEXT_ADAPTER_D3D9EX_KHR", err);
        return TEST_FAIL;
    }

    /* 1. 不带共享句柄的表面。用渲染目标建，pSharedHandle 为 NULL。 */
    hr = g_dev9->lpVtbl->CreateRenderTarget(g_dev9, IMG_W, IMG_H, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE,
                                            &plain, NULL);
    if (FAILED(hr) || plain == NULL) {
        FailHr("CreateRenderTarget", "surface (no shared handle)", "pSharedHandle=NULL", (long)hr);
        api->ReleaseContext(ctx);
        return TEST_FAIL;
    }
    memset(&info, 0, sizeof info);
    info.resource = plain;
    info.shared_handle = NULL;
    mem = iapi.CreateSurface(ctx, CL_MEM_READ_WRITE, CL_ADAPTER_D3D9EX_KHR, &info, 0, &err);
    ok = ExpectCreateReject(api, mem, err, CL_INVALID_DX9_MEDIA_SURFACE_KHR, "surface (no shared handle)",
                            "shared_handle=NULL", "only shared resources can be imported")
         && ok;

    /* 2. X8R8G8B8 的共享表面：D3D9 驱动能共享，gallium 的线性导入表里没有这个 DXGI 格式。
     * 表面建不出时这一小步与第 3 步都不判（第 3 步复用这张表面），第 1 步照判。 */
    x8 = Dx9CreateSharedRenderTarget(D3DFMT_X8R8G8B8, &x8Shared);
    if (x8 == NULL) {
        printf("   the X8R8G8B8 item and the DXVA item are skipped (the D3D9 side could not create the surface)\n");
    } else {
        info.resource = x8;
        info.shared_handle = x8Shared;
        mem = iapi.CreateSurface(ctx, CL_MEM_READ_WRITE, CL_ADAPTER_D3D9EX_KHR, &info, 0, &err);
        ok = ExpectCreateReject(api, mem, err, CL_INVALID_IMAGE_FORMAT_DESCRIPTOR, "surface (X8R8G8B8)",
                                "shared_handle set, format X8R8G8B8",
                                "the DXGI format of X8R8G8B8 is not in the linear import table")
             && ok;
    }

    /* 3. adapter_type 为 DXVA。表面用带共享句柄的 A8R8G8B8，判在 adapter_type。 */
    if (x8 != NULL) {
        info.resource = x8;
        info.shared_handle = x8Shared;
        mem = iapi.CreateSurface(ctx, CL_MEM_READ_WRITE, CL_ADAPTER_DXVA_KHR, &info, 0, &err);
        ok = ExpectCreateReject(api, mem, err, CL_INVALID_OPERATION, "surface (adapter_type DXVA)",
                                "adapter_type=CL_ADAPTER_DXVA_KHR",
                                "no device in the context supports CL_ADAPTER_DXVA_KHR")
             && ok;
    }

    if (x8 != NULL) {
        x8->lpVtbl->Release(x8);
    }
    plain->lpVtbl->Release(plain);
    api->ReleaseContext(ctx);
    if (ok && x8 != NULL) {
        g_passNote = "rejected";
    }
    return ok ? TEST_PASS : TEST_FAIL;
}


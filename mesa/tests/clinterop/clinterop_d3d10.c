/*
 * gpu-win/mesa/tests/clinterop/clinterop_d3d10.c：cl_khr_d3d10_sharing 的测试项
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：CMP-FEAT-DX9
 *
 * 用途：核对 OpenCL 与 D3D10 的互操作。设备与上下文：D3D10CreateDevice1 在 CL 设备的
 * 适配器（按 CL_DEVICE_LUID_KHR 选）上建一台 D3D10 设备；clGetDeviceIDsFromD3D10KHR 的两种
 * 设备源与两种设备集都要回被测的那台 CL 设备；带 CL_CONTEXT_D3D10_DEVICE_KHR 建上下文，
 * 与 D3D11 属性同时带时要被拒。
 *
 * 资源：一张 64x64、R8G8B8A8_UNORM、带 D3D10_RESOURCE_MISC_SHARED 的二维纹理，经
 * clCreateFromD3D10Texture2DKHR 建图像对象，acquire、内核 write_imagef 写图案、release，
 * 再把 D3D10 纹理拷进暂存纹理逐字节读回比对。不带共享标志的纹理、缓冲与三维纹理都建成
 * 对象并走 CPU 暂存的拷贝式路径（规范要求带与不带共享标志两种都支持）；带
 * D3D10_USAGE_IMMUTABLE 的资源、多重采样的纹理、同一子资源建第二次与另一台设备建的资源
 * 回 CL_INVALID_D3D10_RESOURCE_KHR。取得与释放的参数检查与 D3D11 的同名项相同。
 *
 * 不建窗口，没有可见画面。不链 OpenCL.lib；D3D10 的入口链 d3d10_1.lib，DXGI 链 dxgi.lib。
 * 测试项的输出格式与失败行的写法见 clinterop.c 的文件头。
 */

/* cl.h 不定义这个宏时会给一条 #pragma message（/WX 下算警告）。 */
#define CL_TARGET_OPENCL_VERSION 300

#include <windows.h>

/* 先取 D3D11 与 DXGI 的头，再取 CL 的扩展头：cl_d3d11.h 也包含 d3d11.h，两处不冲突。
 * D3D11 只为 d3d10ctx 的互斥检查建一台 WARP 设备。 */
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3d10_1.h>

#include <CL/cl.h>
#include <CL/cl_d3d10.h>
/* cl_d3d11.h 提供 CL_CONTEXT_D3D11_DEVICE_KHR（d3d10ctx 的互斥检查）。 */
#include <CL/cl_d3d11.h>
#include <CL/cl_ext.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clinterop.h"

/* ---- 入口与设备 ---------------------------------------------------------------------------------- */
/* cl_khr_d3d10_sharing 的六个入口。都不在 ICD 分派表里，只能经扩展取地址。 */
typedef struct {
    clGetDeviceIDsFromD3D10KHR_fn GetDeviceIDs;
    clCreateFromD3D10BufferKHR_fn CreateFromBuffer;
    clCreateFromD3D10Texture2DKHR_fn CreateFromTexture2D;
    clCreateFromD3D10Texture3DKHR_fn CreateFromTexture3D;
    clEnqueueAcquireD3D10ObjectsKHR_fn Acquire;
    clEnqueueReleaseD3D10ObjectsKHR_fn Release;
} D3D10_API;

/* 五个测试项共用一台 D3D10 设备。第一次用到的项建它，进程退出前由 ClinteropD3d10Release 放掉。 */
static IDXGIAdapter1 *g_adapter;
static ID3D10Device1 *g_d3d10;
static int g_deviceState;   /* 0 = 未建，1 = 建好，-1 = 建不出（原因已写进 g_skipWhy） */

/* 内核源码嵌在程序里，避免运行时找 .cl 文件。drawtex 与 D3D11 那一项的同名内核逐项相同：
 * 四个通道都写 n / 255.0f，UNORM8 按就近取整存回来就是 n 本身，比对可以逐字节严格相等。
 * fillbuf 按坐标往缓冲里写四个不满 251 的通道，主机侧的 BufferPatternFill 写同一算式。 */
static const char *g_d3d10Source =
    "__kernel void drawtex(__write_only image2d_t img)\n"
    "{\n"
    "    int x = (int)get_global_id(0);\n"
    "    int y = (int)get_global_id(1);\n"
    "    float4 c;\n"
    "    c.x = (float)(((uint)x * 3u) % 251u) / 255.0f;\n"
    "    c.y = (float)(((uint)y * 5u) % 249u) / 255.0f;\n"
    "    c.z = (float)(((uint)x * 7u + (uint)y * 3u) % 247u) / 255.0f;\n"
    "    c.w = 200.0f / 255.0f;\n"
    "    write_imagef(img, (int2)(x, y), c);\n"
    "}\n"
    "__kernel void fillbuf(__global uint *buf)\n"
    "{\n"
    "    uint i = (uint)get_global_id(0);\n"
    "    buf[i] = ((i * 7u) % 251u) | (((i * 11u) % 241u) << 8u) | (((i * 13u) % 239u) << 16u) |\n"
    "             (200u << 24u);\n"
    "}\n";

/* 六个入口按名字取。取不到的成员是 NULL，调用方按需要判。 */
static void
D3d10Resolve(HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform, D3D10_API *iapi)
{
    memset(iapi, 0, sizeof *iapi);
    iapi->GetDeviceIDs = (clGetDeviceIDsFromD3D10KHR_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clGetDeviceIDsFromD3D10KHR");
    iapi->CreateFromBuffer = (clCreateFromD3D10BufferKHR_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clCreateFromD3D10BufferKHR");
    iapi->CreateFromTexture2D = (clCreateFromD3D10Texture2DKHR_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clCreateFromD3D10Texture2DKHR");
    iapi->CreateFromTexture3D = (clCreateFromD3D10Texture3DKHR_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clCreateFromD3D10Texture3DKHR");
    iapi->Acquire = (clEnqueueAcquireD3D10ObjectsKHR_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clEnqueueAcquireD3D10ObjectsKHR");
    iapi->Release = (clEnqueueReleaseD3D10ObjectsKHR_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clEnqueueReleaseD3D10ObjectsKHR");
}

/* 设备报扩展、六个入口取得到时才算能跑。不可用时把原因写进 g_skipWhy 并回 0，调用方记 SKIP。
 * 用 D3D10 设备与适配器的项另调 D3d10DeviceGet；d3d10args 只用普通上下文，不要求 LUID。 */
static int
D3d10EntriesReady(HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform, D3D10_API *iapi)
{
    if (!HasExtension(g_devExt, "cl_khr_d3d10_sharing")) {
        g_skipWhy = "the device does not report cl_khr_d3d10_sharing";
        return 0;
    }
    D3d10Resolve(mod, extPlatform, iapi);
    if (iapi->GetDeviceIDs == NULL || iapi->CreateFromBuffer == NULL || iapi->CreateFromTexture2D == NULL ||
        iapi->CreateFromTexture3D == NULL || iapi->Acquire == NULL || iapi->Release == NULL) {
        g_skipWhy = "the cl_khr_d3d10_sharing entry points are not resolvable through the extension lookup";
        return 0;
    }
    return 1;
}

/* 在 CL 设备的适配器上建 D3D10 设备。适配器只按 CL_DEVICE_LUID_KHR 的 8 字节选：D3D10 与
 * OpenCL 的共享资源必须在同一块适配器上。建不出时写一行原因并回 0（调用方记 SKIP）。 */
static int
D3d10DeviceGet(void)
{
    HRESULT hr;
    IDXGIFactory1 *factory = NULL;
    UINT i;

    if (g_deviceState > 0) {
        return 1;
    }
    if (g_deviceState < 0) {
        return 0;
    }
    if (!g_clLuidOk) {
        g_skipWhy = "the CL device reports no usable adapter LUID, so no D3D10 device can share resources with it";
        g_deviceState = -1;
        return 0;
    }
    hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
    if (FAILED(hr) || factory == NULL) {
        FailHr("CreateDXGIFactory1", "DXGI factory", "IID_IDXGIFactory1", (long)hr);
        g_skipWhy = "no DXGI factory";
        g_deviceState = -1;
        return 0;
    }
    for (i = 0;; i++) {
        IDXGIAdapter1 *a = NULL;
        DXGI_ADAPTER_DESC1 d;

        if (factory->lpVtbl->EnumAdapters1(factory, i, &a) != S_OK || a == NULL) {
            break;
        }
        memset(&d, 0, sizeof d);
        a->lpVtbl->GetDesc1(a, &d);
        if (memcmp(&d.AdapterLuid, g_clLuid, CL_LUID_SIZE_KHR) == 0 && g_adapter == NULL) {
            g_adapter = a;
            printf("   adapter \"%S\" matches CL_DEVICE_LUID_KHR\n", d.Description);
        } else {
            a->lpVtbl->Release(a);
        }
    }
    factory->lpVtbl->Release(factory);
    if (g_adapter == NULL) {
        printf("   WARN step=select adapter object=DXGI adapter param=CL_DEVICE_LUID_KHR err=0 "
               "(no adapter with this LUID)\n");
        g_skipWhy = "no DXGI adapter has the LUID of the CL device";
        g_deviceState = -1;
        return 0;
    }
    hr = D3D10CreateDevice1((IDXGIAdapter *)g_adapter, D3D10_DRIVER_TYPE_HARDWARE, NULL, 0, D3D10_FEATURE_LEVEL_10_0,
                            D3D10_1_SDK_VERSION, &g_d3d10);
    if (FAILED(hr) || g_d3d10 == NULL) {
        g_d3d10 = NULL;
        FailHr("D3D10CreateDevice1", "D3D10 device", "D3D10_FEATURE_LEVEL_10_0", (long)hr);
        g_skipWhy = "the D3D10 device could not be created on the CL device adapter";
        g_deviceState = -1;
        return 0;
    }
    printf("   D3D10 device on the CL device adapter\n");
    g_deviceState = 1;
    return 1;
}

/* 进程退出前放掉共用的 D3D10 设备与适配器。 */
void
ClinteropD3d10Release(void)
{
    if (g_d3d10 != NULL) {
        g_d3d10->lpVtbl->Release(g_d3d10);
        g_d3d10 = NULL;
    }
    if (g_adapter != NULL) {
        g_adapter->lpVtbl->Release(g_adapter);
        g_adapter = NULL;
    }
    g_deviceState = 0;
}

/* 带 CL_CONTEXT_D3D10_DEVICE_KHR 建上下文。不带 CL_CONTEXT_INTEROP_USER_SYNC：取得与释放由
 * 实现自己在 D3D10 设备上做事件查询，与设备文档写的同步路径一致。 */
static cl_context
D3d10ContextCreate(const API *api, ID3D10Device1 *dev, cl_int *err)
{
    cl_context_properties props[3];

    props[0] = (cl_context_properties)CL_CONTEXT_D3D10_DEVICE_KHR;
    props[1] = (cl_context_properties)(uintptr_t)dev;
    props[2] = (cl_context_properties)0;
    return api->CreateContext(props, 1, &g_device, NULL, NULL, err);
}

/* 上下文上的命令队列。OpenCL 1.x 的实现没有 WithProperties 时退回旧入口。 */
static cl_command_queue
D3d10QueueCreate(const API *api, cl_context ctx, cl_int *err)
{
    if (api->CreateCommandQueueWithProperties != NULL) {
        cl_queue_properties qprops = 0;

        return api->CreateCommandQueueWithProperties(ctx, g_device, &qprops, err);
    }
    return api->CreateCommandQueue(ctx, g_device, 0, err);
}

/* ---- 辅助 ---------------------------------------------------------------------------------------- */
/* 建对象必须被拒、且回 want。建成了对象、或回的不是 want，都记 FAIL，写出实际结果与期望。 */
static int
ExpectCreateReject(const API *api, cl_mem mem, cl_int err, cl_int want, const char *step, const char *object,
                   const char *param, const char *why)
{
    if (mem != NULL) {
        printf("   FAIL step=%s object=%s param=%s err=%d (%s) (the driver created an object; expected %s: %s)\n", step,
               object, param, (int)err, ClErrorName(err), ClErrorName(want), why);
        api->ReleaseMemObject(mem);
        return 0;
    }
    if (err != want) {
        printf("   FAIL step=%s object=%s param=%s err=%d (%s) (expected %s: %s)\n", step, object, param, (int)err,
               ClErrorName(err), ClErrorName(want), why);
        return 0;
    }
    printf("   %s object=%s param=%s was rejected with %s\n", step, object, param, ClErrorName(want));
    return 1;
}

/* 编 drawtex 的内核程序，失败时打印构建日志并回 NULL。 */
static cl_program
BuildD3d10Program(const API *api, cl_context ctx, const char *what)
{
    const char *src = g_d3d10Source;
    cl_program program;
    char log[2048];
    cl_int err;

    program = api->CreateProgramWithSource(ctx, 1, &src, NULL, &err);
    if (program == NULL || err != CL_SUCCESS) {
        FailStep("clCreateProgramWithSource", "program", "count=1 source=embedded", err);
        return NULL;
    }
    err = api->BuildProgram(program, 1, &g_device, "", NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clBuildProgram", what, "kernels=drawtex,fillbuf", err);
        log[0] = '\0';
        if (api->GetProgramBuildInfo(program, g_device, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL) == CL_SUCCESS) {
            log[sizeof log - 1] = '\0';
            printf("   build log: %s\n", log);
        }
        api->ReleaseProgram(program);
        return NULL;
    }
    return program;
}

/* 缓冲的图样：每 4 字节一个 uint，与内核 fillbuf 同一算式（四个通道都不满 251）。 */
static void
BufferPatternFill(unsigned char *buf, unsigned bytes)
{
    unsigned i;

    for (i = 0; i + 4 <= bytes; i += 4) {
        unsigned v = ((i / 4) * 7u) % 251u;
        v |= (((i / 4) * 11u) % 241u) << 8;
        v |= (((i / 4) * 13u) % 239u) << 16;
        v |= 200u << 24;
        buf[i + 0] = (unsigned char)(v & 0xffu);
        buf[i + 1] = (unsigned char)((v >> 8) & 0xffu);
        buf[i + 2] = (unsigned char)((v >> 16) & 0xffu);
        buf[i + 3] = (unsigned char)((v >> 24) & 0xffu);
    }
}

/* 纹理 → 暂存纹理（CopyResource）→ Map(READ)：按 Map 给的行距逐行拷进紧凑缓冲（每像素
 * 4 字节，行序原样，行距 = 宽 x 4）。失败回 NULL，原因打在 printf 里。 */
static unsigned char *
D3d10ReadbackTexture(ID3D10Device1 *dev, ID3D10Texture2D *tex)
{
    D3D10_TEXTURE2D_DESC td;
    D3D10_TEXTURE2D_DESC sd;
    D3D10_MAPPED_TEXTURE2D m;
    ID3D10Texture2D *stg = NULL;
    unsigned char *img = NULL;
    size_t rowBytes;
    size_t total;
    HRESULT hr;
    unsigned y;

    tex->lpVtbl->GetDesc(tex, &td);
    rowBytes = (size_t)td.Width * IMG_BPP;
    total = rowBytes * td.Height;
    sd = td;
    sd.Usage = D3D10_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D10_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    hr = dev->lpVtbl->CreateTexture2D(dev, &sd, NULL, &stg);
    if (FAILED(hr) || stg == NULL) {
        FailHr("CreateTexture2D", "staging texture", "CPU_ACCESS_READ", (long)hr);
        return NULL;
    }
    dev->lpVtbl->CopyResource(dev, (ID3D10Resource *)stg, (ID3D10Resource *)tex);
    memset(&m, 0, sizeof m);
    hr = stg->lpVtbl->Map(stg, 0, D3D10_MAP_READ, 0, &m);
    if (FAILED(hr) || m.pData == NULL) {
        FailHr("Map", "staging texture", "D3D10_MAP_READ", (long)hr);
        stg->lpVtbl->Release(stg);
        return NULL;
    }
    img = (unsigned char *)malloc(total);
    if (img != NULL) {
        for (y = 0; y < td.Height; y++) {
            memcpy(img + (size_t)y * rowBytes, (const unsigned char *)m.pData + (size_t)y * m.RowPitch, rowBytes);
        }
    }
    stg->lpVtbl->Unmap(stg, 0);
    stg->lpVtbl->Release(stg);
    if (img == NULL) {
        printf("   FAIL step=malloc object=readback buffer param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)total);
    }
    return img;
}

/* ---- 测试项 -------------------------------------------------------------------------------------- */
/* d3d10dev：D3D10CreateDevice1 在 CL 设备的适配器上建一台 D3D10 设备，再用
 * clGetDeviceIDsFromD3D10KHR 按两种设备源（设备、DXGI 适配器）与两种设备集（preferred、all）
 * 各查一次。四种组合都要回 CL_SUCCESS、一台设备，且就是被测的那台 CL 设备：应用靠它把
 * OpenCL 设备与 D3D10 设备对上。 */
int
RunD3d10Dev(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    static const struct {
        cl_d3d10_device_source_khr Source;
        cl_d3d10_device_set_khr Set;
        const char *Name;
    } cases[4] = {
        {CL_D3D10_DEVICE_KHR, CL_PREFERRED_DEVICES_FOR_D3D10_KHR, "source=CL_D3D10_DEVICE_KHR set=PREFERRED"},
        {CL_D3D10_DEVICE_KHR, CL_ALL_DEVICES_FOR_D3D10_KHR, "source=CL_D3D10_DEVICE_KHR set=ALL"},
        {CL_D3D10_DXGI_ADAPTER_KHR, CL_PREFERRED_DEVICES_FOR_D3D10_KHR, "source=CL_D3D10_DXGI_ADAPTER_KHR set=PREFERRED"},
        {CL_D3D10_DXGI_ADAPTER_KHR, CL_ALL_DEVICES_FOR_D3D10_KHR, "source=CL_D3D10_DXGI_ADAPTER_KHR set=ALL"},
    };
    D3D10_API iapi;
    unsigned i;
    int ok = 1;

    (void)api;
    if (!D3d10EntriesReady(mod, extPlatform, &iapi) || !D3d10DeviceGet()) {
        return TEST_SKIP;
    }
    for (i = 0; i < 4; i++) {
        void *object = (cases[i].Source == CL_D3D10_DEVICE_KHR) ? (void *)g_d3d10 : (void *)g_adapter;
        cl_device_id got = NULL;
        cl_uint count = 0;
        cl_int err;

        err = iapi.GetDeviceIDs(g_platform, cases[i].Source, object, cases[i].Set, 1, &got, &count);
        if (err != CL_SUCCESS) {
            FailStep("clGetDeviceIDsFromD3D10KHR", cases[i].Name, "num_entries=1", err);
            ok = 0;
            continue;
        }
        if (count != 1 || got != g_device) {
            printf("   FAIL step=clGetDeviceIDsFromD3D10KHR object=%s param=num_devices=%u device=%p err=0 "
                   "(expected 1 and the tested CL device %p)\n",
                   cases[i].Name, (unsigned)count, (void *)got, (void *)g_device);
            ok = 0;
            continue;
        }
        printf("   clGetDeviceIDsFromD3D10KHR %s returned the tested CL device\n", cases[i].Name);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* d3d10ctx：带 CL_CONTEXT_D3D10_DEVICE_KHR 建上下文（必须建成），再：
 *   1. 查 CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR：本实现只收共享资源，值为 CL_TRUE；
 *   2. 同一份属性里再带非空的 CL_CONTEXT_D3D11_DEVICE_KHR：两套互操作不能同时指定，期望
 *      CL_INVALID_OPERATION。D3D11 设备的值不会被用到，用一台 WARP 设备即可。这一步要设备报
 *      cl_khr_d3d11_sharing；不报时属性名先被开关挡掉（回 CL_INVALID_PROPERTY），这一小步不判。 */
int
RunD3d10Ctx(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    D3D10_API iapi;
    ID3D11Device *warp = NULL;
    cl_context c = NULL;
    cl_bool prefer = CL_FALSE;
    cl_int err = CL_SUCCESS;
    HRESULT hr;
    int ok = 1;

    if (!D3d10EntriesReady(mod, extPlatform, &iapi) || !D3d10DeviceGet()) {
        return TEST_SKIP;
    }
    c = D3d10ContextCreate(api, g_d3d10, &err);
    if (c == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context (D3D10)", "CL_CONTEXT_D3D10_DEVICE_KHR", err);
        if (c != NULL) {
            api->ReleaseContext(c);
        }
        return TEST_FAIL;
    }
    printf("   context created with CL_CONTEXT_D3D10_DEVICE_KHR\n");

    err = api->GetContextInfo(c, CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR, sizeof prefer, &prefer, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetContextInfo", "context (D3D10)", "CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR", err);
        ok = 0;
    } else if (prefer != CL_TRUE) {
        printf("   FAIL step=clGetContextInfo object=context (D3D10) param=CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR "
               "err=0 (value %u, expected CL_TRUE: this implementation only takes shared resources)\n",
               (unsigned)prefer);
        ok = 0;
    } else {
        printf("   CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR returned CL_TRUE\n");
    }
    api->ReleaseContext(c);
    c = NULL;

    /* 与 D3D11 属性同时带：驱动在看 D3D11 设备的值之前就按互斥拒绝。设备不报 cl_khr_d3d11_sharing
     * 时属性名先被开关挡掉，回的是 CL_INVALID_PROPERTY，因此这一小步只在扩展报出时判。 */
    hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &warp, NULL, NULL);
    if (FAILED(hr) || warp == NULL) {
        printf("   WARN D3D11CreateDevice (WARP) hr=0x%08lx; the mixed D3D10+D3D11 property check is not run\n",
               (unsigned long)hr);
        return ok ? TEST_PASS : TEST_FAIL;
    }
    if (!HasExtension(g_devExt, "cl_khr_d3d11_sharing")) {
        printf("   NOTE step=clCreateContext object=context param=CL_CONTEXT_D3D10_DEVICE_KHR + "
               "CL_CONTEXT_D3D11_DEVICE_KHR (the device does not report cl_khr_d3d11_sharing, so the property "
               "is rejected as unsupported; this step is judged with RUSTICL_FEATURES=d3d10,d3d11; not judged)\n");
        warp->lpVtbl->Release(warp);
        return ok ? TEST_PASS : TEST_FAIL;
    }
    {
        cl_context_properties props[5];

        props[0] = (cl_context_properties)CL_CONTEXT_D3D10_DEVICE_KHR;
        props[1] = (cl_context_properties)(uintptr_t)g_d3d10;
        props[2] = (cl_context_properties)CL_CONTEXT_D3D11_DEVICE_KHR;
        props[3] = (cl_context_properties)(uintptr_t)warp;
        props[4] = (cl_context_properties)0;
        c = api->CreateContext(props, 1, &g_device, NULL, NULL, &err);
        if (c != NULL) {
            printf("   FAIL step=clCreateContext object=context param=CL_CONTEXT_D3D10_DEVICE_KHR + "
                   "CL_CONTEXT_D3D11_DEVICE_KHR err=%d (%s) (the driver created a context)\n", (int)err,
                   ClErrorName(err));
            api->ReleaseContext(c);
            ok = 0;
        } else {
            ok = ExpectErr("clCreateContext", "context", "CL_CONTEXT_D3D10_DEVICE_KHR + CL_CONTEXT_D3D11_DEVICE_KHR",
                           err, CL_INVALID_OPERATION) && ok;
        }
    }
    warp->lpVtbl->Release(warp);
    return ok ? TEST_PASS : TEST_FAIL;
}

/* d3d10tex：64x64、R8G8B8A8_UNORM、带 D3D10_RESOURCE_MISC_SHARED 的二维纹理，先写入图样，
 * 经 clCreateFromD3D10Texture2DKHR 建对象。参数设好、还没取得就入队一次，期望
 * CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR；再取得、入队（内核 write_imagef 按坐标写图案）、释放，
 * 随即把 D3D10 纹理拷进暂存纹理逐字节读回比对：实现自己同步时，release 返回之前 CL 的写要
 * 已经落地，读回必须是图案。 */
int
RunD3d10Tex(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    D3D10_API iapi;
    D3D10_TEXTURE2D_DESC td;
    ID3D10Texture2D *tex = NULL;
    cl_context ctx = NULL;
    cl_command_queue queue = NULL;
    cl_mem img = NULL;
    cl_program program = NULL;
    cl_kernel kernel = NULL;
    unsigned char *want = NULL;
    unsigned char *got = NULL;
    size_t global[2];
    cl_int err = CL_SUCCESS;
    HRESULT hr;
    int ok = 0;

    if (!D3d10EntriesReady(mod, extPlatform, &iapi) || !D3d10DeviceGet()) {
        return TEST_SKIP;
    }
    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D10_USAGE_DEFAULT;
    td.BindFlags = D3D10_BIND_SHADER_RESOURCE | D3D10_BIND_RENDER_TARGET;
    td.MiscFlags = D3D10_RESOURCE_MISC_SHARED;
    hr = g_d3d10->lpVtbl->CreateTexture2D(g_d3d10, &td, NULL, &tex);
    if (FAILED(hr) || tex == NULL) {
        tex = NULL;
        printf("   NOTE step=CreateTexture2D object=texture (d3d10tex) param=R8G8B8A8_UNORM 64x64 "
               "MiscFlags=D3D10_RESOURCE_MISC_SHARED hr=0x%08lx (the D3D10 side could not create it; not judged)\n",
               (unsigned long)hr);
        g_skipWhy = "the D3D10 side could not create a texture with D3D10_RESOURCE_MISC_SHARED";
        return TEST_SKIP;
    }
    {
        unsigned char *pattern = (unsigned char *)malloc(TOTAL_BYTES);

        if (pattern == NULL) {
            printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 (out of host memory)\n",
                   (unsigned long long)TOTAL_BYTES);
            goto done;
        }
        PatternFill(pattern);
        g_d3d10->lpVtbl->UpdateSubresource(g_d3d10, (ID3D10Resource *)tex, 0, NULL, pattern, ROW_PITCH, 0);
        free(pattern);
    }
    ctx = D3d10ContextCreate(api, g_d3d10, &err);
    if (ctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context (D3D10)", "CL_CONTEXT_D3D10_DEVICE_KHR", err);
        goto done;
    }
    queue = D3d10QueueCreate(api, ctx, &err);
    if (queue == NULL || err != CL_SUCCESS) {
        FailStep("clCreateCommandQueueWithProperties", "queue (D3D10)", "CL_QUEUE_PROPERTIES=0", err);
        goto done;
    }
    img = iapi.CreateFromTexture2D(ctx, CL_MEM_READ_WRITE, tex, 0, &err);
    if (img == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromD3D10Texture2DKHR", "image2d (D3D10, MiscFlags=SHARED)",
                 "R8G8B8A8_UNORM 64x64 subresource=0 flags=READ_WRITE", err);
        goto done;
    }
    printf("   image2d from the D3D10 texture %p\n", (void *)img);

    program = BuildD3d10Program(api, ctx, "program:d3d10tex");
    if (program == NULL) {
        goto done;
    }
    kernel = api->CreateKernel(program, "drawtex", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:drawtex", "name=drawtex", err);
        goto done;
    }
    err = api->SetKernelArg(kernel, 0, sizeof img, &img);
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:drawtex", "index=0 image", err);
        goto done;
    }
    global[0] = IMG_W;
    global[1] = IMG_H;
    /* 取得的判点在入队：参数已设、对象还没 acquire，入队必须回 CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR。 */
    err = api->EnqueueNDRangeKernel(queue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
    if (err != CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR) {
        printf("   FAIL step=clEnqueueNDRangeKernel object=kernel:drawtex param=global=64x64 before acquire "
               "err=%d (%s) (expected CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR)\n",
               (int)err, ClErrorName(err));
        goto done;
    }
    printf("   the enqueue before acquire was rejected with CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR\n");
    err = iapi.Acquire(queue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireD3D10ObjectsKHR", "image2d (from D3D10)", "num_objects=1", err);
        goto done;
    }
    err = api->EnqueueNDRangeKernel(queue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("kernel:drawtex", "image2d (from D3D10)", "global=64x64", err);
        goto done;
    }
    err = iapi.Release(queue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseD3D10ObjectsKHR", "image2d (from D3D10)", "num_objects=1", err);
        goto done;
    }
    printf("   drawtex: %ux%u texels on the device\n", (unsigned)IMG_W, (unsigned)IMG_H);

    want = (unsigned char *)malloc(TOTAL_BYTES);
    if (want == NULL) {
        printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        goto done;
    }
    PatternFill(want);
    got = D3d10ReadbackTexture(g_d3d10, tex);
    if (got == NULL) {
        goto done;
    }
    ok = CompareBytes(got, want, "D3D10 texture readback");
    if (!ok) {
        printf("   FAIL step=compare object=D3D10 texture readback param=64x64 R8G8B8A8_UNORM err=0 "
               "(content mismatch)\n");
    }

done:
    free(got);
    free(want);
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    if (program != NULL) {
        api->ReleaseProgram(program);
    }
    if (queue != NULL) {
        api->ReleaseCommandQueue(queue);
    }
    if (ctx != NULL) {
        api->ReleaseContext(ctx);
    }
    if (tex != NULL) {
        tex->lpVtbl->Release(tex);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* 建对象必须成功：回 NULL 或 err 不是 CL_SUCCESS 都记 FAIL，写出实际回码。 */
static int
ExpectCreateAccept(const API *api, cl_mem mem, cl_int err, const char *step, const char *object, const char *param)
{
    if (mem == NULL || err != CL_SUCCESS) {
        printf("   FAIL step=%s object=%s param=%s err=%d (%s) (the driver rejected a resource the "
               "specification accepts; expected CL_SUCCESS)\n",
               step, object, param, (int)err, ClErrorName(err));
        if (mem != NULL) {
            api->ReleaseMemObject(mem);
        }
        return 0;
    }
    printf("   %s object=%s param=%s was accepted with CL_SUCCESS\n", step, object, param);
    return 1;
}

/* 缓冲 -> 暂存缓冲（CopyResource）-> Map(READ)：按 ByteWidth 拷出。失败回 NULL，原因打在
 * printf 里。 */
static unsigned char *
D3d10ReadbackBuffer(ID3D10Device1 *dev, ID3D10Buffer *buf)
{
    D3D10_BUFFER_DESC bd;
    D3D10_BUFFER_DESC sd;
    ID3D10Buffer *stg = NULL;
    unsigned char *out = NULL;
    void *p = NULL;
    HRESULT hr;

    buf->lpVtbl->GetDesc(buf, &bd);
    sd = bd;
    sd.Usage = D3D10_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D10_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    hr = dev->lpVtbl->CreateBuffer(dev, &sd, NULL, &stg);
    if (FAILED(hr) || stg == NULL) {
        FailHr("CreateBuffer", "staging buffer", "CPU_ACCESS_READ", (long)hr);
        return NULL;
    }
    dev->lpVtbl->CopyResource(dev, (ID3D10Resource *)stg, (ID3D10Resource *)buf);
    hr = stg->lpVtbl->Map(stg, D3D10_MAP_READ, 0, &p);
    if (FAILED(hr) || p == NULL) {
        FailHr("Map", "staging buffer", "D3D10_MAP_READ", (long)hr);
        stg->lpVtbl->Release(stg);
        return NULL;
    }
    out = (unsigned char *)malloc(bd.ByteWidth);
    if (out != NULL) {
        memcpy(out, p, bd.ByteWidth);
    }
    stg->lpVtbl->Unmap(stg);
    stg->lpVtbl->Release(stg);
    if (out == NULL) {
        printf("   FAIL step=malloc object=readback buffer param=%u bytes err=0 (out of host memory)\n",
               (unsigned)bd.ByteWidth);
    }
    return out;
}

/* d3d10noshare：带不带共享标志都收（规范要求两种都支持），规范列的三种资源仍拒。
 *   1. 不带共享标志的 64x64 二维纹理：走拷贝式路径（CPU 暂存）。取得、内核 drawtex 写图案、
 *      释放，再把 D3D10 纹理拷进暂存纹理逐字节读回等于图案；
 *   2. 256 字节的缓冲：同一条拷贝式路径的缓冲一侧。取得、内核 fillbuf 写、释放，读回比对；
 *   3. 4x4x4 的三维纹理：走拷贝式路径，建成对象且 CL_IMAGE_D3D10_SUBRESOURCE_KHR 为 0；
 *   4. 规范要求拒的：带 D3D10_USAGE_IMMUTABLE 的二维纹理与三维纹理、多重采样的二维纹理，
 *      另加同一子资源建第二次与另一台 D3D10 设备建的纹理，都期望
 *      CL_INVALID_D3D10_RESOURCE_KHR。
 * 前三项建不成或读回不等、第四项任一项建成对象，都记 FAIL。D3D10 一侧建不出要用的资源时写
 * 一行 NOTE，那一项不判。 */
int
RunD3d10Noshare(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    D3D10_API iapi;
    D3D10_TEXTURE2D_DESC td;
    D3D10_TEXTURE3D_DESC t3;
    D3D10_BUFFER_DESC bd;
    D3D10_SUBRESOURCE_DATA init;
    ID3D10Texture2D *tex = NULL;
    ID3D10Texture2D *texDup = NULL;
    ID3D10Texture2D *texOther = NULL;
    ID3D10Texture3D *tex3 = NULL;
    ID3D10Buffer *buf = NULL;
    ID3D10Device1 *deviceOther = NULL;
    cl_context ctx = NULL;
    cl_command_queue queue = NULL;
    cl_program program = NULL;
    cl_kernel kernel = NULL;
    cl_kernel fill = NULL;
    cl_mem img = NULL;
    cl_mem img3 = NULL;
    cl_mem memBuf = NULL;
    cl_mem imgDup1 = NULL;
    unsigned char *want = NULL;
    unsigned char *got = NULL;
    unsigned char *initTexels = NULL;
    unsigned char *wantBuf = NULL;
    unsigned char *gotBuf = NULL;
    cl_uint sub = 0;
    size_t global[2];
    size_t global1[1];
    cl_int err = CL_SUCCESS;
    HRESULT hr;
    int ok = 1;

    if (!D3d10EntriesReady(mod, extPlatform, &iapi) || !D3d10DeviceGet()) {
        return TEST_SKIP;
    }
    ctx = D3d10ContextCreate(api, g_d3d10, &err);
    if (ctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context (D3D10)", "CL_CONTEXT_D3D10_DEVICE_KHR", err);
        return TEST_FAIL;
    }
    queue = D3d10QueueCreate(api, ctx, &err);
    if (queue == NULL || err != CL_SUCCESS) {
        FailStep("clCreateCommandQueueWithProperties", "queue (D3D10)", "CL_QUEUE_PROPERTIES=0", err);
        goto done;
    }
    program = BuildD3d10Program(api, ctx, "program:d3d10noshare");
    if (program == NULL) {
        ok = 0;
        goto done;
    }

    /* 1. 不带共享标志的二维纹理：拷贝式路径的纹理一侧 */
    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D10_USAGE_DEFAULT;
    td.BindFlags = D3D10_BIND_SHADER_RESOURCE | D3D10_BIND_RENDER_TARGET;
    td.MiscFlags = 0;
    hr = g_d3d10->lpVtbl->CreateTexture2D(g_d3d10, &td, NULL, &tex);
    if (FAILED(hr) || tex == NULL) {
        tex = NULL;
        printf("   NOTE step=CreateTexture2D object=texture (d3d10noshare) param=MiscFlags=0 "
               "hr=0x%08lx (the D3D10 side could not create it; not judged)\n", (unsigned long)hr);
    } else {
        img = iapi.CreateFromTexture2D(ctx, CL_MEM_READ_WRITE, tex, 0, &err);
        if (!ExpectCreateAccept(api, img, err, "clCreateFromD3D10Texture2DKHR",
                                "image2d (D3D10, MiscFlags=0)", "subresource=0 flags=READ_WRITE")) {
            img = NULL;
            ok = 0;
        }
        kernel = api->CreateKernel(program, "drawtex", &err);
        if (kernel == NULL || err != CL_SUCCESS) {
            FailStep("clCreateKernel", "kernel:drawtex", "name=drawtex", err);
            kernel = NULL;
            ok = 0;
        }
        if (kernel != NULL && img != NULL) {
            err = api->SetKernelArg(kernel, 0, sizeof img, &img);
            if (err != CL_SUCCESS) {
                FailStep("clSetKernelArg", "kernel:drawtex", "index=0 image", err);
                ok = 0;
            } else if ((err = iapi.Acquire(queue, 1, &img, 0, NULL, NULL)) != CL_SUCCESS) {
                FailStep("clEnqueueAcquireD3D10ObjectsKHR", "image2d (D3D10, MiscFlags=0)", "num_objects=1",
                         err);
                ok = 0;
            } else {
                global[0] = IMG_W;
                global[1] = IMG_H;
                err = api->EnqueueNDRangeKernel(queue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
                if (err != CL_SUCCESS) {
                    FailStep("kernel:drawtex", "image2d (D3D10, MiscFlags=0)", "global=64x64", err);
                    ok = 0;
                }
                err = iapi.Release(queue, 1, &img, 0, NULL, NULL);
                if (err != CL_SUCCESS) {
                    FailStep("clEnqueueReleaseD3D10ObjectsKHR", "image2d (D3D10, MiscFlags=0)",
                             "num_objects=1", err);
                    ok = 0;
                }
            }
        }
        if (ok) {
            want = (unsigned char *)malloc(TOTAL_BYTES);
            if (want == NULL) {
                printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 "
                       "(out of host memory)\n", (unsigned long long)TOTAL_BYTES);
                ok = 0;
            } else {
                PatternFill(want);
                got = D3d10ReadbackTexture(g_d3d10, tex);
                if (got == NULL) {
                    ok = 0;
                } else if (!CompareBytes(got, want, "D3D10 texture without shared flags")) {
                    printf("   FAIL step=compare object=D3D10 texture without shared flags "
                           "param=64x64 R8G8B8A8_UNORM err=0 (the CPU staging path did not write the "
                           "subresource back)\n");
                    ok = 0;
                }
            }
        }
    }

    /* 2. 256 字节的缓冲：同一条拷贝式路径的缓冲一侧 */
    memset(&bd, 0, sizeof bd);
    bd.ByteWidth = 256;
    bd.Usage = D3D10_USAGE_DEFAULT;
    bd.BindFlags = D3D10_BIND_VERTEX_BUFFER;
    hr = g_d3d10->lpVtbl->CreateBuffer(g_d3d10, &bd, NULL, &buf);
    if (FAILED(hr) || buf == NULL) {
        buf = NULL;
        printf("   NOTE step=CreateBuffer object=buffer (d3d10noshare) param=ByteWidth=256 "
               "hr=0x%08lx (the D3D10 side could not create it; not judged)\n", (unsigned long)hr);
    } else {
        memBuf = iapi.CreateFromBuffer(ctx, CL_MEM_READ_WRITE, buf, &err);
        if (!ExpectCreateAccept(api, memBuf, err, "clCreateFromD3D10BufferKHR", "buffer (D3D10)",
                                "ByteWidth=256 flags=READ_WRITE")) {
            memBuf = NULL;
            ok = 0;
        }
        if (memBuf != NULL) {
            fill = api->CreateKernel(program, "fillbuf", &err);
            if (fill == NULL || err != CL_SUCCESS) {
                FailStep("clCreateKernel", "kernel:fillbuf", "name=fillbuf", err);
                fill = NULL;
                ok = 0;
            }
        }
        if (fill != NULL && memBuf != NULL) {
            err = api->SetKernelArg(fill, 0, sizeof memBuf, &memBuf);
            if (err != CL_SUCCESS) {
                FailStep("clSetKernelArg", "kernel:fillbuf", "index=0 buffer", err);
                ok = 0;
            } else if ((err = iapi.Acquire(queue, 1, &memBuf, 0, NULL, NULL)) != CL_SUCCESS) {
                FailStep("clEnqueueAcquireD3D10ObjectsKHR", "buffer (D3D10)", "num_objects=1", err);
                ok = 0;
            } else {
                global1[0] = 64;
                err = api->EnqueueNDRangeKernel(queue, fill, 1, NULL, global1, NULL, 0, NULL, NULL);
                if (err != CL_SUCCESS) {
                    FailStep("kernel:fillbuf", "buffer (D3D10)", "global=64", err);
                    ok = 0;
                }
                err = iapi.Release(queue, 1, &memBuf, 0, NULL, NULL);
                if (err != CL_SUCCESS) {
                    FailStep("clEnqueueReleaseD3D10ObjectsKHR", "buffer (D3D10)", "num_objects=1", err);
                    ok = 0;
                }
            }
        }
        if (ok) {
            wantBuf = (unsigned char *)malloc(bd.ByteWidth);
            if (wantBuf == NULL) {
                printf("   FAIL step=malloc object=host buffer pattern param=%u bytes err=0 "
                       "(out of host memory)\n", (unsigned)bd.ByteWidth);
                ok = 0;
            } else {
                BufferPatternFill(wantBuf, bd.ByteWidth);
                gotBuf = D3d10ReadbackBuffer(g_d3d10, buf);
                if (gotBuf == NULL) {
                    ok = 0;
                } else if (memcmp(gotBuf, wantBuf, bd.ByteWidth) != 0) {
                    printf("   FAIL step=compare object=D3D10 buffer param=256 bytes err=0 "
                           "(the CPU staging path did not write the buffer back)\n");
                    ok = 0;
                }
            }
        }
    }

    /* 3. 4x4x4 的三维纹理：拷贝式路径上的第三种资源，判建对象与三项查询 */
    memset(&t3, 0, sizeof t3);
    t3.Width = 4;
    t3.Height = 4;
    t3.Depth = 4;
    t3.MipLevels = 1;
    t3.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    t3.Usage = D3D10_USAGE_DEFAULT;
    t3.BindFlags = D3D10_BIND_SHADER_RESOURCE;
    hr = g_d3d10->lpVtbl->CreateTexture3D(g_d3d10, &t3, NULL, &tex3);
    if (FAILED(hr) || tex3 == NULL) {
        tex3 = NULL;
        printf("   NOTE step=CreateTexture3D object=texture3d (d3d10noshare) param=4x4x4 hr=0x%08lx "
               "(the D3D10 side could not create it; not judged)\n", (unsigned long)hr);
    } else {
        img3 = iapi.CreateFromTexture3D(ctx, CL_MEM_READ_WRITE, tex3, 0, &err);
        if (!ExpectCreateAccept(api, img3, err, "clCreateFromD3D10Texture3DKHR", "image3d (D3D10)",
                                "subresource=0 flags=READ_WRITE")) {
            img3 = NULL;
            ok = 0;
        } else {
            void *res = NULL;
            size_t width = 0;

            sub = 1;
            if (api->GetImageInfo(img3, CL_IMAGE_D3D10_SUBRESOURCE_KHR, sizeof sub, &sub, NULL) != CL_SUCCESS ||
                sub != 0) {
                printf("   FAIL step=clGetImageInfo object=image3d (D3D10) "
                       "param=CL_IMAGE_D3D10_SUBRESOURCE_KHR err=0 (got %u, expected 0)\n", (unsigned)sub);
                ok = 0;
            }
            if (api->GetImageInfo(img3, CL_IMAGE_WIDTH, sizeof width, &width, NULL) != CL_SUCCESS || width != 4) {
                printf("   FAIL step=clGetImageInfo object=image3d (D3D10) param=CL_IMAGE_WIDTH err=0 "
                       "(got %llu, expected 4)\n", (unsigned long long)width);
                ok = 0;
            }
            if (api->GetMemObjectInfo(img3, CL_MEM_D3D10_RESOURCE_KHR, sizeof res, &res, NULL) != CL_SUCCESS ||
                res != (void *)tex3) {
                printf("   FAIL step=clGetMemObjectInfo object=image3d (D3D10) "
                       "param=CL_MEM_D3D10_RESOURCE_KHR err=0 (got %p, expected %p)\n", res, (void *)tex3);
                ok = 0;
            }
        }
    }

    /* 4a. 带 D3D10_USAGE_IMMUTABLE 的二维纹理：IMMUTABLE 要交初值，交了才建得出 */
    initTexels = (unsigned char *)malloc(TOTAL_BYTES);
    if (initTexels == NULL) {
        printf("   FAIL step=malloc object=immutable texture data param=%llu bytes err=0 "
               "(out of host memory)\n", (unsigned long long)TOTAL_BYTES);
        ok = 0;
    } else {
        ID3D10Texture2D *texImm = NULL;

        memset(initTexels, 0, TOTAL_BYTES);
        memset(&init, 0, sizeof init);
        init.pSysMem = initTexels;
        init.SysMemPitch = ROW_PITCH;
        td.Usage = D3D10_USAGE_IMMUTABLE;
        td.BindFlags = D3D10_BIND_SHADER_RESOURCE;
        td.MiscFlags = 0;
        hr = g_d3d10->lpVtbl->CreateTexture2D(g_d3d10, &td, &init, &texImm);
        if (FAILED(hr) || texImm == NULL) {
            printf("   NOTE step=CreateTexture2D object=texture2d (IMMUTABLE) param=64x64 hr=0x%08lx "
                   "(the D3D10 side could not create it; not judged)\n", (unsigned long)hr);
        } else {
            cl_mem rej = iapi.CreateFromTexture2D(ctx, CL_MEM_READ_WRITE, texImm, 0, &err);

            if (!ExpectCreateReject(api, rej, err, CL_INVALID_D3D10_RESOURCE_KHR,
                                    "clCreateFromD3D10Texture2DKHR", "image2d (D3D10, USAGE_IMMUTABLE)",
                                    "subresource=0",
                                    "a texture created with D3D10_USAGE_IMMUTABLE cannot be written back")) {
                ok = 0;
            }
            texImm->lpVtbl->Release(texImm);
        }

        /* 4b. 带 D3D10_USAGE_IMMUTABLE 的三维纹理 */
        t3.Usage = D3D10_USAGE_IMMUTABLE;
        memset(&init, 0, sizeof init);
        init.pSysMem = initTexels;
        init.SysMemPitch = 4 * IMG_BPP;
        init.SysMemSlicePitch = 4 * IMG_BPP * 4;
        {
            ID3D10Texture3D *tex3Imm = NULL;

            hr = g_d3d10->lpVtbl->CreateTexture3D(g_d3d10, &t3, &init, &tex3Imm);
            if (FAILED(hr) || tex3Imm == NULL) {
                printf("   NOTE step=CreateTexture3D object=texture3d (IMMUTABLE) param=4x4x4 "
                       "hr=0x%08lx (the D3D10 side could not create it; not judged)\n",
                       (unsigned long)hr);
            } else {
                cl_mem rej = iapi.CreateFromTexture3D(ctx, CL_MEM_READ_WRITE, tex3Imm, 0, &err);

                if (!ExpectCreateReject(api, rej, err, CL_INVALID_D3D10_RESOURCE_KHR,
                                        "clCreateFromD3D10Texture3DKHR",
                                        "image3d (D3D10, USAGE_IMMUTABLE)", "subresource=0",
                                        "a texture created with D3D10_USAGE_IMMUTABLE cannot be written "
                                        "back")) {
                    ok = 0;
                }
                tex3Imm->lpVtbl->Release(tex3Imm);
            }
        }
    }

    /* 4c. 多重采样的二维纹理 */
    {
        ID3D10Texture2D *texMs = NULL;

        memset(&td, 0, sizeof td);
        td.Width = 8;
        td.Height = 8;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 2;
        td.Usage = D3D10_USAGE_DEFAULT;
        td.BindFlags = D3D10_BIND_SHADER_RESOURCE;
        td.MiscFlags = 0;
        hr = g_d3d10->lpVtbl->CreateTexture2D(g_d3d10, &td, NULL, &texMs);
        if (FAILED(hr) || texMs == NULL) {
            printf("   NOTE step=CreateTexture2D object=texture2d (multisampled) "
                   "param=8x8 SampleDesc.Count=2 hr=0x%08lx (the D3D10 side could not create it; "
                   "not judged)\n", (unsigned long)hr);
        } else {
            cl_mem rej = iapi.CreateFromTexture2D(ctx, CL_MEM_READ_WRITE, texMs, 0, &err);

            if (!ExpectCreateReject(api, rej, err, CL_INVALID_D3D10_RESOURCE_KHR,
                                    "clCreateFromD3D10Texture2DKHR", "image2d (D3D10, multisampled)",
                                    "subresource=0",
                                    "the extension has no shape for a multisampled texture")) {
                ok = 0;
            }
            texMs->lpVtbl->Release(texMs);
        }
    }

    /* 4d. 同一张资源的同一个子资源建第二次 */
    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D10_USAGE_DEFAULT;
    td.BindFlags = D3D10_BIND_SHADER_RESOURCE;
    td.MiscFlags = 0;
    hr = g_d3d10->lpVtbl->CreateTexture2D(g_d3d10, &td, NULL, &texDup);
    if (FAILED(hr) || texDup == NULL) {
        printf("   NOTE step=CreateTexture2D object=texture2d (duplicate) param=64x64 hr=0x%08lx "
               "(the D3D10 side could not create it; not judged)\n", (unsigned long)hr);
    } else {
        cl_mem rej;

        imgDup1 = iapi.CreateFromTexture2D(ctx, CL_MEM_READ_WRITE, texDup, 0, &err);
        if (!ExpectCreateAccept(api, imgDup1, err, "clCreateFromD3D10Texture2DKHR",
                                "image2d (D3D10, first object of the subresource)", "subresource=0")) {
            imgDup1 = NULL;
            ok = 0;
        } else {
            rej = iapi.CreateFromTexture2D(ctx, CL_MEM_READ_ONLY, texDup, 0, &err);
            if (!ExpectCreateReject(api, rej, err, CL_INVALID_D3D10_RESOURCE_KHR,
                                    "clCreateFromD3D10Texture2DKHR",
                                    "image2d (D3D10, same subresource twice)", "subresource=0",
                                    "a memory object was already created from this subresource")) {
                ok = 0;
            }
        }
        texDup->lpVtbl->Release(texDup);
    }

    /* 4e. 另一台 D3D10 设备建的纹理 */
    hr = D3D10CreateDevice1((IDXGIAdapter *)g_adapter, D3D10_DRIVER_TYPE_HARDWARE, NULL, 0,
                            D3D10_FEATURE_LEVEL_10_0, D3D10_1_SDK_VERSION, &deviceOther);
    if (FAILED(hr) || deviceOther == NULL) {
        deviceOther = NULL;
        printf("   NOTE step=D3D10CreateDevice1 object=D3D10 device (second) "
               "param=D3D10_FEATURE_LEVEL_10_0 hr=0x%08lx (a second device could not be created; "
               "not judged)\n", (unsigned long)hr);
    } else {
        memset(&td, 0, sizeof td);
        td.Width = IMG_W;
        td.Height = IMG_H;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D10_USAGE_DEFAULT;
        td.BindFlags = D3D10_BIND_SHADER_RESOURCE;
        td.MiscFlags = D3D10_RESOURCE_MISC_SHARED;
        hr = deviceOther->lpVtbl->CreateTexture2D(deviceOther, &td, NULL, &texOther);
        if (FAILED(hr) || texOther == NULL) {
            printf("   NOTE step=CreateTexture2D object=texture2d (other device) param=64x64 "
                   "hr=0x%08lx (the D3D10 side could not create it; not judged)\n", (unsigned long)hr);
        } else {
            cl_mem rej = iapi.CreateFromTexture2D(ctx, CL_MEM_READ_WRITE, texOther, 0, &err);

            if (!ExpectCreateReject(api, rej, err, CL_INVALID_D3D10_RESOURCE_KHR,
                                    "clCreateFromD3D10Texture2DKHR", "image2d (D3D10, another device)",
                                    "subresource=0",
                                    "the resource was created by another D3D10 device than the one of "
                                    "the context")) {
                ok = 0;
            }
            texOther->lpVtbl->Release(texOther);
        }
        deviceOther->lpVtbl->Release(deviceOther);
    }

done:
    free(gotBuf);
    free(wantBuf);
    free(got);
    free(want);
    if (initTexels != NULL) {
        free(initTexels);
    }
    if (fill != NULL) {
        api->ReleaseKernel(fill);
    }
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (imgDup1 != NULL) {
        api->ReleaseMemObject(imgDup1);
    }
    if (memBuf != NULL) {
        api->ReleaseMemObject(memBuf);
    }
    if (img3 != NULL) {
        api->ReleaseMemObject(img3);
    }
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    if (program != NULL) {
        api->ReleaseProgram(program);
    }
    if (queue != NULL) {
        api->ReleaseCommandQueue(queue);
    }
    if (ctx != NULL) {
        api->ReleaseContext(ctx);
    }
    if (buf != NULL) {
        buf->lpVtbl->Release(buf);
    }
    if (tex3 != NULL) {
        tex3->lpVtbl->Release(tex3);
    }
    if (tex != NULL) {
        tex->lpVtbl->Release(tex);
    }
    if (ok) {
        g_passNote = "copy path and rejects";
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* 平台是不是本项目的 rusticl。d3d10args 只对它的行为作判据：别的厂商的驱动在不带 D3D10
 * 设备的上下文上调取得入口会崩在空指针上（见 docs/compute/opencl-features/dx9-d3d10/testing.md
 * 的"电脑上的已知差别"），程序先判平台名，避免后面的项无法执行。 */
static int
PlatformIsRusticl(const API *api)
{
    char name[64];

    name[0] = '\0';
    if (api->GetPlatformInfo(g_platform, CL_PLATFORM_NAME, sizeof name, name, NULL) != CL_SUCCESS) {
        return 0;
    }
    name[sizeof name - 1] = '\0';
    return strncmp(name, "rusticl", 7) == 0;
}

/* d3d10args：不带 D3D10 设备的普通上下文（ctx、queue）上的参数检查，照 d3d11args：
 *   1. clGetMemObjectInfo(普通缓冲, CL_MEM_D3D10_RESOURCE_KHR) 与 clGetImageInfo(普通图像,
 *      CL_IMAGE_D3D10_SUBRESOURCE_KHR)：对象不是由 clCreateFromD3D10* 建的，期望
 *      CL_INVALID_D3D10_RESOURCE_KHR；
 *   2. acquire 与 release 各交 0 个对象、对象表为 NULL：规范规定什么也不做、回 CL_SUCCESS，
 *      事件类型对，clFinish 后为 CL_COMPLETE；
 *   3. 0 个对象而表不为 NULL、1 个对象而表为 NULL：期望 CL_INVALID_VALUE；
 *   4. acquire 与 release 交普通缓冲：队列的上下文不是按 D3D10 设备建的，期望 CL_INVALID_CONTEXT。
 * 设备不报扩展时各项记 SKIP（入口取不到，参数检查无从做起）。 */
int
RunD3d10Args(const API *api, cl_context ctx, cl_command_queue queue, HMODULE mod,
             PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    D3D10_API iapi;
    cl_mem buf = NULL;
    cl_mem img = NULL;
    void *res = NULL;
    cl_uint sub = 0;
    cl_int err = CL_SUCCESS;
    int ok = 1;

    if (!D3d10EntriesReady(mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    if (!PlatformIsRusticl(api)) {
        /* 取得入口在不带 D3D10 设备的上下文上的行为是各家驱动自己的事，NVIDIA 与 Intel 的驱动
         * 在这里崩在空指针上，跑不到后面的项。这一项只在开发板与本项目的软件档上判。 */
        g_skipWhy = "the platform is not rusticl: the acquire entry crashes on this vendor's driver when the "
                    "context has no D3D10 device, so d3d10args is only judged on the project's driver";
        return TEST_SKIP;
    }
    buf = api->CreateBuffer(ctx, CL_MEM_READ_WRITE, 256, NULL, &err);
    if (buf == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer", "256 bytes", err);
        return TEST_FAIL;
    }

    /* 1. 两项查询 */
    err = api->GetMemObjectInfo(buf, CL_MEM_D3D10_RESOURCE_KHR, sizeof res, &res, NULL);
    ok = ExpectErr("clGetMemObjectInfo", "plain buffer", "CL_MEM_D3D10_RESOURCE_KHR", err,
                   CL_INVALID_D3D10_RESOURCE_KHR)
         && ok;
    if (api->CreateImageWithProperties == NULL) {
        printf("   clCreateImageWithProperties is not resolvable; the CL_IMAGE_D3D10_SUBRESOURCE_KHR query skipped\n");
    } else {
        cl_image_format fmt;
        cl_image_desc desc;

        fmt.image_channel_order = CL_RGBA;
        fmt.image_channel_data_type = CL_UNORM_INT8;
        memset(&desc, 0, sizeof desc);
        desc.image_type = CL_MEM_OBJECT_IMAGE2D;
        desc.image_width = 4;
        desc.image_height = 4;
        img = api->CreateImageWithProperties(ctx, NULL, CL_MEM_READ_WRITE, &fmt, &desc, NULL, &err);
        if (img == NULL || err != CL_SUCCESS) {
            printf("   clCreateImageWithProperties (4x4 RGBA UNORM_INT8) returned %d (%s); "
                   "the CL_IMAGE_D3D10_SUBRESOURCE_KHR query skipped\n", (int)err, ClErrorName(err));
        } else {
            err = api->GetImageInfo(img, CL_IMAGE_D3D10_SUBRESOURCE_KHR, sizeof sub, &sub, NULL);
            ok = ExpectErr("clGetImageInfo", "plain image", "CL_IMAGE_D3D10_SUBRESOURCE_KHR", err,
                           CL_INVALID_D3D10_RESOURCE_KHR)
                 && ok;
        }
    }

    /* 2. 0 个对象、表为 NULL */
    ok = ExpectEmptyInterop(api, queue, (PFN_InteropEnqueue)iapi.Acquire, "clEnqueueAcquireD3D10ObjectsKHR",
                            CL_COMMAND_ACQUIRE_D3D10_OBJECTS_KHR)
         && ok;
    ok = ExpectEmptyInterop(api, queue, (PFN_InteropEnqueue)iapi.Release, "clEnqueueReleaseD3D10ObjectsKHR",
                            CL_COMMAND_RELEASE_D3D10_OBJECTS_KHR)
         && ok;

    /* 3. 个数与表不一致 */
    err = iapi.Acquire(queue, 0, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueAcquireD3D10ObjectsKHR", "queue", "num_objects=0 mem_objects!=NULL", err,
                   CL_INVALID_VALUE)
         && ok;
    err = iapi.Acquire(queue, 1, NULL, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueAcquireD3D10ObjectsKHR", "queue", "num_objects=1 mem_objects=NULL", err, CL_INVALID_VALUE)
         && ok;
    err = iapi.Release(queue, 0, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueReleaseD3D10ObjectsKHR", "queue", "num_objects=0 mem_objects!=NULL", err,
                   CL_INVALID_VALUE)
         && ok;
    err = iapi.Release(queue, 1, NULL, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueReleaseD3D10ObjectsKHR", "queue", "num_objects=1 mem_objects=NULL", err, CL_INVALID_VALUE)
         && ok;

    /* 4. 普通上下文 */
    err = iapi.Acquire(queue, 1, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueAcquireD3D10ObjectsKHR", "plain buffer", "context without a D3D10 device", err,
                   CL_INVALID_CONTEXT)
         && ok;
    err = iapi.Release(queue, 1, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueReleaseD3D10ObjectsKHR", "plain buffer", "context without a D3D10 device", err,
                   CL_INVALID_CONTEXT)
         && ok;

    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    api->ReleaseMemObject(buf);
    return ok ? TEST_PASS : TEST_FAIL;
}

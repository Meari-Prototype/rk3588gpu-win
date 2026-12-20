/*
 * gpu-win/mesa/tests/clinterop/clinterop_gl.c：cl_khr_gl_sharing 的测试项
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：CMP-FEAT-GLSH
 *
 * 用途：核对 OpenCL 与 OpenGL 的互操作。上下文：在一个 1x1、不显示的 WS_POPUP 窗口上按
 * ChoosePixelFormat、SetPixelFormat、wglCreateContext、wglMakeCurrent 建一个 WGL 上下文，
 * 保持当前；带 CL_GL_CONTEXT_KHR（HGLRC）与 CL_WGL_HDC_KHR（HDC）建 OpenCL 上下文。
 *
 * 五项：
 *   glctx    在调用线程上取 wglMesaGLInteropQueryDeviceInfo 并查询 GL 设备的 UUID；
 *            clGetGLContextInfoKHR 两种查询都要回被测的 CL 设备；带 GL 属性建 CL 上下文。
 *   glbuf    16384 字节的 GL 缓冲写入图样，经 clCreateFromGLBuffer 建对象，取得、内核每字节
 *            加 1、释放、clFinish 之后 glGetBufferSubData 读回，与图样加 1 逐字节比。
 *   gltex    64x64 GL_RGBA8 单级二维纹理，经 clCreateFromGLTexture(GL_TEXTURE_2D) 建对象，
 *            取得、内核 write_imagef 写图案、释放、clFinish 之后 glGetTexImage 读回比对。
 *   glsync   二维纹理用 FBO 清成已知颜色，不 glFinish、上下文保持当前，随即建对象、取得并
 *            clEnqueueReadImage 读出：取得时实现要在应用线程上等 GLsync，读到的是清除后的值。
 *   glreject 二维数组纹理 4 层且 2 级 mip（优先用 glTextureView 建出 view_numlevels=2 的视图，
 *            本机不支持纹理视图时用普通多级 mip 纹理）与 4 采样的渲染缓冲，两者都要被规范码
 *            拒绝，TEST 行尾写 rejected。
 *
 * 窗口从不 ShowWindow，也不 SwapBuffers；屏上没有可见画面。
 * 不链 OpenCL.lib；链 opengl32.lib（GL 1.1 的入口）与 gdi32.lib（像素格式），1.2 起的 GL 入口
 * 经 wglGetProcAddress 取。测试项的输出格式与失败行的写法见 clinterop.c 的文件头。
 */

/* cl.h 不定义这个宏时会给一条 #pragma message（/WX 下算警告）。 */
#define CL_TARGET_OPENCL_VERSION 300

#include <windows.h>

/* GL/gl.h 自带 glext.h：GL 1.1 的入口有原型（由 opengl32.lib 提供），1.2 起的入口用
 * 这里取出的函数指针。mesa_glinterop.h 只为 glctx 的 wglMesaGLInteropQueryDeviceInfo 与
 * mesa_glinterop_device_info；两者的 GLsync 定义相同。 */
#include <GL/gl.h>
#include <GL/mesa_glinterop.h>

#include <CL/cl.h>
#include <CL/cl_gl.h>
#include <CL/cl_ext.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clinterop.h"

/* ---- 入口与状态 ---------------------------------------------------------------------------------- */
/* cl_khr_gl_sharing 的入口：建对象三个、取得与释放两个、上下文查询一个。 */
typedef struct {
    clCreateFromGLBuffer_fn CreateFromBuffer;
    clCreateFromGLTexture_fn CreateFromTexture;
    clCreateFromGLRenderbuffer_fn CreateFromRenderbuffer;
    clEnqueueAcquireGLObjects_fn Acquire;
    clEnqueueReleaseGLObjects_fn Release;
    clGetGLContextInfoKHR_fn GetContextInfo;
} GL_API;

/* GL 1.2 起的入口。1.1 的入口直接调 opengl32.lib。 */
typedef struct {
    PFNGLTEXIMAGE3DPROC TexImage3D;
    PFNGLTEXSTORAGE3DPROC TexStorage3D;     /* GL 4.2；纹理视图要用不可变的底层纹理 */
    PFNGLTEXTUREVIEWPROC TextureView;       /* GL 4.3；本机没有时退回普通多级 mip 纹理 */
    PFNGLGENFRAMEBUFFERSPROC GenFramebuffers;
    PFNGLBINDFRAMEBUFFERPROC BindFramebuffer;
    PFNGLFRAMEBUFFERTEXTURE2DPROC FramebufferTexture2D;
    PFNGLCHECKFRAMEBUFFERSTATUSPROC CheckFramebufferStatus;
    PFNGLDELETEFRAMEBUFFERSPROC DeleteFramebuffers;
    PFNGLGENRENDERBUFFERSPROC GenRenderbuffers;
    PFNGLBINDRENDERBUFFERPROC BindRenderbuffer;
    PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC RenderbufferStorageMultisample;
    PFNGLDELETERENDERBUFFERSPROC DeleteRenderbuffers;
    PFNGLGENBUFFERSPROC GenBuffers;
    PFNGLBINDBUFFERPROC BindBuffer;
    PFNGLBUFFERDATAPROC BufferData;
    PFNGLGETBUFFERSUBDATAPROC GetBufferSubData;
    PFNGLDELETEBUFFERSPROC DeleteBuffers;
} GL_FUNCS;

/* 五项共用一个隐藏窗口、一个 WGL 上下文与一个 CL 上下文。第一次用到的项建它们，进程退出
 * 前由 ClinteropGlRelease 放掉。 */
static HWND g_hwnd;
static HDC g_hdc;
static HGLRC g_hglrc;
static int g_windowState;   /* 0 = 未建，1 = 建好，-1 = 建不出 */
static cl_context g_ctx;
static cl_command_queue g_queue;
static int g_clState;       /* 0 = 未建，1 = 建好，-1 = 建不出 */
static GL_API g_glApi;
static int g_glApiState;
static GL_FUNCS g_gl;
static const char *g_setupWhy = "";  /* 建窗口、上下文失败的原因，供 SKIP 与 FAIL 行用 */

/* 内核源码嵌在程序里。drawtex 与 D3D10、D3D11 各项的同名内核逐项相同：四个通道都写
 * n / 255.0f，UNORM8 按就近取整存回来就是 n 本身。 */
static const char *g_glSource =
    "__kernel void addone(__global uchar *buf)\n"
    "{\n"
    "    size_t i = get_global_id(0);\n"
    "    buf[i] = buf[i] + (uchar)1;\n"
    "}\n"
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
    "}\n";

/* 六个 CL 入口按名字取。取不到的成员是 NULL。 */
static void
GlApiResolve(HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    memset(&g_glApi, 0, sizeof g_glApi);
    g_glApi.CreateFromBuffer = (clCreateFromGLBuffer_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clCreateFromGLBuffer");
    g_glApi.CreateFromTexture = (clCreateFromGLTexture_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clCreateFromGLTexture");
    g_glApi.CreateFromRenderbuffer = (clCreateFromGLRenderbuffer_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clCreateFromGLRenderbuffer");
    g_glApi.Acquire = (clEnqueueAcquireGLObjects_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clEnqueueAcquireGLObjects");
    g_glApi.Release = (clEnqueueReleaseGLObjects_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clEnqueueReleaseGLObjects");
    g_glApi.GetContextInfo = (clGetGLContextInfoKHR_fn)ResolveExtFunction(
        mod, g_platform, extPlatform, "clGetGLContextInfoKHR");
    g_glApiState = (g_glApi.CreateFromBuffer != NULL && g_glApi.CreateFromTexture != NULL &&
                    g_glApi.CreateFromRenderbuffer != NULL && g_glApi.Acquire != NULL &&
                    g_glApi.Release != NULL && g_glApi.GetContextInfo != NULL)
                       ? 1
                       : -1;
}

/* wglGetProcAddress 优先，取不到再查 opengl32.dll 的导出（GL 1.1 的入口常在导出表里）。 */
static void *
GlProc(HMODULE opengl32, const char *name)
{
    void *fn = (void *)wglGetProcAddress(name);

    if (fn == NULL) {
        fn = (void *)GetProcAddress(opengl32, name);
    }
    return fn;
}

/* 1.2 起的入口按名字取。缺一个必需的入口时记下名字并回 0；纹理视图与不可变纹理是可选的，
 * 缺了只记下来、由 glreject 退回普通多级 mip 纹理。 */
static int
GlFuncsResolve(HMODULE opengl32, const char **missing, int *haveView)
{
    const char *required = NULL;

    memset(&g_gl, 0, sizeof g_gl);
    *haveView = 1;
#define GL_GET(field, name, type)                                                  \
    do {                                                                           \
        g_gl.field = (type)(void *)GlProc(opengl32, name);                          \
        if (g_gl.field == NULL && required == NULL) {                              \
            required = name;                                                       \
        }                                                                          \
    } while (0)
    GL_GET(TexImage3D, "glTexImage3D", PFNGLTEXIMAGE3DPROC);
    GL_GET(GenFramebuffers, "glGenFramebuffers", PFNGLGENFRAMEBUFFERSPROC);
    GL_GET(BindFramebuffer, "glBindFramebuffer", PFNGLBINDFRAMEBUFFERPROC);
    GL_GET(FramebufferTexture2D, "glFramebufferTexture2D", PFNGLFRAMEBUFFERTEXTURE2DPROC);
    GL_GET(CheckFramebufferStatus, "glCheckFramebufferStatus", PFNGLCHECKFRAMEBUFFERSTATUSPROC);
    GL_GET(DeleteFramebuffers, "glDeleteFramebuffers", PFNGLDELETEFRAMEBUFFERSPROC);
    GL_GET(GenRenderbuffers, "glGenRenderbuffers", PFNGLGENRENDERBUFFERSPROC);
    GL_GET(BindRenderbuffer, "glBindRenderbuffer", PFNGLBINDRENDERBUFFERPROC);
    GL_GET(RenderbufferStorageMultisample, "glRenderbufferStorageMultisample",
           PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC);
    GL_GET(DeleteRenderbuffers, "glDeleteRenderbuffers", PFNGLDELETERENDERBUFFERSPROC);
    GL_GET(GenBuffers, "glGenBuffers", PFNGLGENBUFFERSPROC);
    GL_GET(BindBuffer, "glBindBuffer", PFNGLBINDBUFFERPROC);
    GL_GET(BufferData, "glBufferData", PFNGLBUFFERDATAPROC);
    GL_GET(GetBufferSubData, "glGetBufferSubData", PFNGLGETBUFFERSUBDATAPROC);
    GL_GET(DeleteBuffers, "glDeleteBuffers", PFNGLDELETEBUFFERSPROC);
#undef GL_GET
    g_gl.TexStorage3D = (PFNGLTEXSTORAGE3DPROC)(void *)GlProc(opengl32, "glTexStorage3D");
    g_gl.TextureView = (PFNGLTEXTUREVIEWPROC)(void *)GlProc(opengl32, "glTextureView");
    if (g_gl.TexStorage3D == NULL || g_gl.TextureView == NULL) {
        *haveView = 0;
    }

    *missing = required;
    return required == NULL;
}

/* 建隐藏窗口与 WGL 上下文，取 GL 入口，并保持上下文当前。失败时把原因写进 g_setupWhy，回 0。 */
static int
GlWindowGet(void)
{
    static const wchar_t *const className = L"clinterop-gl";
    WNDCLASSW wc;
    PIXELFORMATDESCRIPTOR pfd;
    PIXELFORMATDESCRIPTOR got;
    HMODULE opengl32;
    const char *missing = NULL;
    int haveView = 0;
    int pf;
    const GLubyte *version;
    const GLubyte *renderer;

    if (g_windowState > 0) {
        return 1;
    }
    if (g_windowState < 0) {
        return 0;
    }
    memset(&wc, 0, sizeof wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = className;
    if (RegisterClassW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        g_setupWhy = "RegisterClassW failed for the hidden GL window";
        g_windowState = -1;
        return 0;
    }
    /* 1x1 的 WS_POPUP，从不 ShowWindow；只拿它取 HDC 与像素格式。 */
    g_hwnd = CreateWindowExW(0, className, L"clinterop-gl", WS_POPUP, 0, 0, 1, 1, NULL, NULL,
                             wc.hInstance, NULL);
    if (g_hwnd == NULL) {
        g_setupWhy = "CreateWindowExW failed for the hidden 1x1 GL window";
        g_windowState = -1;
        return 0;
    }
    g_hdc = GetDC(g_hwnd);
    if (g_hdc == NULL) {
        g_setupWhy = "GetDC failed for the hidden GL window";
        g_windowState = -1;
        return 0;
    }
    memset(&pfd, 0, sizeof pfd);
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pf = ChoosePixelFormat(g_hdc, &pfd);
    if (pf == 0) {
        g_setupWhy = "ChoosePixelFormat returned 0 for the hidden GL window";
        g_windowState = -1;
        return 0;
    }
    memset(&got, 0, sizeof got);
    got.nSize = sizeof got;
    if (DescribePixelFormat(g_hdc, pf, sizeof got, &got) == 0) {
        g_setupWhy = "DescribePixelFormat failed for the hidden GL window";
        g_windowState = -1;
        return 0;
    }
    if (SetPixelFormat(g_hdc, pf, &got) == FALSE) {
        g_setupWhy = "SetPixelFormat failed for the hidden GL window";
        g_windowState = -1;
        return 0;
    }
    g_hglrc = wglCreateContext(g_hdc);
    if (g_hglrc == NULL) {
        g_setupWhy = "wglCreateContext failed for the hidden GL window";
        g_windowState = -1;
        return 0;
    }
    if (wglMakeCurrent(g_hdc, g_hglrc) == FALSE) {
        g_setupWhy = "wglMakeCurrent failed for the hidden GL window";
        g_windowState = -1;
        return 0;
    }
    opengl32 = GetModuleHandleW(L"opengl32.dll");
    if (opengl32 == NULL) {
        g_setupWhy = "opengl32.dll is not loaded in this process";
        g_windowState = -1;
        return 0;
    }
    if (!GlFuncsResolve(opengl32, &missing, &haveView)) {
        static char why[128];

        snprintf(why, sizeof why, "the GL entry %s is not resolvable; the GL group needs OpenGL 3.0",
                 missing != NULL ? missing : "(unknown)");
        g_setupWhy = why;
        g_windowState = -1;
        return 0;
    }
    version = glGetString(GL_VERSION);
    renderer = glGetString(GL_RENDERER);
    printf("   WGL context on a hidden 1x1 window: GL_VERSION=\"%s\" GL_RENDERER=\"%s\"%s\n",
           version != NULL ? (const char *)version : "(null)",
           renderer != NULL ? (const char *)renderer : "(null)",
           haveView ? "" : " (no texture view)");
    g_windowState = 1;
    return 1;
}

/* 按 GL 上下文与 HDC 填 clCreateContext / clGetGLContextInfoKHR 的属性表。 */
static void
GlPropsFill(cl_context_properties props[5])
{
    props[0] = (cl_context_properties)CL_GL_CONTEXT_KHR;
    props[1] = (cl_context_properties)(uintptr_t)g_hglrc;
    props[2] = (cl_context_properties)CL_WGL_HDC_KHR;
    props[3] = (cl_context_properties)(uintptr_t)g_hdc;
    props[4] = (cl_context_properties)0;
}

/* 带 CL_GL_CONTEXT_KHR 与 CL_WGL_HDC_KHR 建上下文与命令队列。失败时原因写进 g_setupWhy。 */
static int
GlClContextGet(const API *api)
{
    cl_context_properties props[5];
    cl_int err = CL_SUCCESS;

    if (g_clState > 0) {
        return 1;
    }
    if (g_clState < 0) {
        return 0;
    }
    GlPropsFill(props);
    g_ctx = api->CreateContext(props, 1, &g_device, NULL, NULL, &err);
    if (g_ctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context (GL)", "CL_GL_CONTEXT_KHR + CL_WGL_HDC_KHR", err);
        g_setupWhy = "the OpenCL context with CL_GL_CONTEXT_KHR and CL_WGL_HDC_KHR could not be created";
        g_clState = -1;
        return 0;
    }
    if (api->CreateCommandQueueWithProperties != NULL) {
        cl_queue_properties qprops = 0;

        g_queue = api->CreateCommandQueueWithProperties(g_ctx, g_device, &qprops, &err);
    } else {
        g_queue = api->CreateCommandQueue(g_ctx, g_device, 0, &err);
    }
    if (g_queue == NULL || err != CL_SUCCESS) {
        FailStep("clCreateCommandQueue", "queue (GL)", "CL_QUEUE_PROPERTIES=0", err);
        g_setupWhy = "the command queue of the GL context could not be created";
        g_clState = -1;
        return 0;
    }
    g_clState = 1;
    return 1;
}

/* 各项共同的前提：设备报扩展、六个入口取得到、隐藏窗口与 CL 上下文建得出来。缺一条时回 0，
 * 原因由 g_skipWhy 给出，调用方记 SKIP。 */
static int
GlEnsure(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    if (!HasExtension(g_devExt, "cl_khr_gl_sharing")) {
        g_skipWhy = "the device does not report cl_khr_gl_sharing (RUSTICL_FEATURES must contain gl and the device must be a hardware device with a UUID; software devices do not report it)";
        return 0;
    }
    if (g_glApiState == 0) {
        GlApiResolve(mod, extPlatform);
    }
    if (g_glApiState < 0) {
        g_skipWhy = "the cl_khr_gl_sharing entry points are not resolvable through the extension lookup";
        return 0;
    }
    if (!GlWindowGet() || !GlClContextGet(api)) {
        g_skipWhy = g_setupWhy;
        return 0;
    }
    return 1;
}

/* clGetGLContextInfoKHR 的属性表按规范与 clCreateContext 相同，CL_CONTEXT_PLATFORM 是其中
 * 一项。本项目的 rusticl 与 NVIDIA 的驱动都认这一项；NVIDIA 不带平台回 CL_INVALID_PLATFORM。
 * 先带平台查，失败再按不带平台的表查一次，兼容不认平台的实现。 */
static cl_int
GlContextInfoQuery(cl_gl_context_info pname, size_t size, void *value, size_t *sizeRet)
{
    cl_context_properties withPlatform[7];
    cl_context_properties plain[5];
    cl_int err;

    withPlatform[0] = (cl_context_properties)CL_CONTEXT_PLATFORM;
    withPlatform[1] = (cl_context_properties)(uintptr_t)g_platform;
    withPlatform[2] = (cl_context_properties)CL_GL_CONTEXT_KHR;
    withPlatform[3] = (cl_context_properties)(uintptr_t)g_hglrc;
    withPlatform[4] = (cl_context_properties)CL_WGL_HDC_KHR;
    withPlatform[5] = (cl_context_properties)(uintptr_t)g_hdc;
    withPlatform[6] = (cl_context_properties)0;
    GlPropsFill(plain);

    err = g_glApi.GetContextInfo(withPlatform, pname, size, value, sizeRet);
    if (err != CL_SUCCESS) {
        err = g_glApi.GetContextInfo(plain, pname, size, value, sizeRet);
    }
    return err;
}

/* 进程退出前放掉 GL 对象、CL 上下文与隐藏窗口。 */
void
ClinteropGlRelease(const API *api)
{
    if (g_hglrc != NULL && g_hdc != NULL) {
        wglMakeCurrent(NULL, NULL);
    }
    if (g_queue != NULL) {
        api->ReleaseCommandQueue(g_queue);
        g_queue = NULL;
    }
    if (g_ctx != NULL) {
        api->ReleaseContext(g_ctx);
        g_ctx = NULL;
    }
    if (g_hglrc != NULL) {
        wglDeleteContext(g_hglrc);
        g_hglrc = NULL;
    }
    if (g_hwnd != NULL) {
        if (g_hdc != NULL) {
            ReleaseDC(g_hwnd, g_hdc);
            g_hdc = NULL;
        }
        DestroyWindow(g_hwnd);
        g_hwnd = NULL;
    } else if (g_hdc != NULL) {
        g_hdc = NULL;
    }
    g_windowState = 0;
    g_clState = 0;
}

/* ---- 辅助 ---------------------------------------------------------------------------------------- */
/* 编 g_glSource 的内核程序；失败时打印构建日志并回 NULL。 */
static cl_program
GlBuildProgram(const API *api, cl_context ctx, const char *what)
{
    const char *src = g_glSource;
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
        FailStep("clBuildProgram", what, "kernels=addone,drawtex", err);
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

/* 把 GL 二维纹理的第 0 级读进紧凑的 RGBA8 缓冲，失败回 NULL 并打印原因。 */
static unsigned char *
GlReadTexture(GLuint tex)
{
    unsigned char *img;
    GLenum glErr;

    img = (unsigned char *)malloc(TOTAL_BYTES);
    if (img == NULL) {
        printf("   FAIL step=malloc object=GL readback buffer param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        return NULL;
    }
    while (glGetError() != GL_NO_ERROR) {
        /* 清掉此前的错误，只判这次读回 */
    }
    glBindTexture(GL_TEXTURE_2D, tex);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    glErr = glGetError();
    if (glErr != GL_NO_ERROR) {
        printf("   FAIL step=glGetTexImage object=GL_TEXTURE_2D param=level=0 err=0x%04x\n", (unsigned)glErr);
        free(img);
        return NULL;
    }
    return img;
}

/* 图样每字节加 1 的期望值（addone 内核做的），与 D3D11 一项的 ExpectedFill 逐项相同。 */
static void
GlExpectedAddOne(unsigned char *buf)
{
    size_t i;

    for (i = 0; i < TOTAL_BYTES; i++) {
        buf[i] = (unsigned char)(buf[i] + 1u);
    }
}

/* 两项拒绝的结论：实际码在规范允许的一类里、且没有建成对象时写一行原因并回 1。 */
static int
GlExpectReject(const char *step, const char *object, const char *param, cl_mem mem, cl_int err, int firstWant,
               int secondWant, const char *reason)
{
    if (mem != NULL) {
        printf("   FAIL step=%s object=%s param=%s err=%d (%s) (the driver created an object; expected %s: %s)\n",
               step, object, param, (int)err, ClErrorName(err), ClErrorName(firstWant), reason);
        return 0;
    }
    if (err != firstWant && err != secondWant) {
        printf("   FAIL step=%s object=%s param=%s err=%d (%s) (expected %s or %s: %s)\n", step, object, param,
               (int)err, ClErrorName(err), ClErrorName(firstWant), ClErrorName(secondWant), reason);
        return 0;
    }
    printf("   reject reason: %s\n", reason);
    printf("   %s object=%s param=%s was rejected with %s\n", step, object, param, ClErrorName(err));
    return 1;
}

/* ---- 测试项 -------------------------------------------------------------------------------------- */
/* glctx：隐藏窗口上建 WGL 上下文并保持当前；用 wglMesaGLInteropQueryDeviceInfo 取 GL 设备的
 * UUID；clGetGLContextInfoKHR 的两种查询都要回被测的 CL 设备；带 GL 属性建 CL 上下文。
 * 取不到 wglMesaGLInteropQueryDeviceInfo 时写出入口名并记 FAIL：这条入口是本项目的 GL 共享
 * 依赖的 mesa WGL 互操作接口，换一家 OpenGL 驱动就没有它。 */
int
RunGlCtx(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    static const char *const entryName = "wglMesaGLInteropQueryDeviceInfo";
    PFNWGLMESAGLINTEROPQUERYDEVICEINFOPROC query;
    struct mesa_glinterop_device_info info;
    cl_device_id dev = NULL;
    size_t ret = 0;
    cl_int err;
    unsigned i;
    int ok = 1;

    if (!HasExtension(g_devExt, "cl_khr_gl_sharing")) {
        g_skipWhy = "the device does not report cl_khr_gl_sharing (RUSTICL_FEATURES must contain gl and the device must be a hardware device with a UUID; software devices do not report it)";
        return TEST_SKIP;
    }
    if (g_glApiState == 0) {
        GlApiResolve(mod, extPlatform);
    }
    if (g_glApiState < 0) {
        printf("   FAIL step=clGetExtensionFunctionAddress object=platform param=cl_khr_gl_sharing entry points "
               "err=0 (the cl_khr_gl_sharing entry points are not resolvable)\n");
        return TEST_FAIL;
    }
    if (!GlWindowGet()) {
        printf("   FAIL step=WGL setup object=hidden 1x1 window param=ChoosePixelFormat/wglCreateContext err=0 (%s)\n",
               g_setupWhy);
        return TEST_FAIL;
    }

    /* 两种查询：当前 GL 上下文的设备、同一 GL 上下文的全部设备。都要正好一台、且是被测设备。
     * 属性表与建上下文时相同（CL_GL_CONTEXT_KHR + CL_WGL_HDC_KHR，另试 CL_CONTEXT_PLATFORM）。 */
    err = GlContextInfoQuery(CL_CURRENT_DEVICE_FOR_GL_CONTEXT_KHR, sizeof dev, &dev, &ret);
    if (err != CL_SUCCESS) {
        FailStep("clGetGLContextInfoKHR", "GL context", "CL_CURRENT_DEVICE_FOR_GL_CONTEXT_KHR", err);
        ok = 0;
    } else if (ret != sizeof dev || dev != g_device) {
        printf("   FAIL step=clGetGLContextInfoKHR object=GL context param=CL_CURRENT_DEVICE_FOR_GL_CONTEXT_KHR "
               "size_ret=%llu device=%p err=0 (expected one device, the tested CL device %p)\n",
               (unsigned long long)ret, (void *)dev, (void *)g_device);
        ok = 0;
    } else {
        printf("   CL_CURRENT_DEVICE_FOR_GL_CONTEXT_KHR returned the tested CL device\n");
    }
    dev = NULL;
    ret = 0;
    err = GlContextInfoQuery(CL_DEVICES_FOR_GL_CONTEXT_KHR, sizeof dev, &dev, &ret);
    if (err != CL_SUCCESS) {
        FailStep("clGetGLContextInfoKHR", "GL context", "CL_DEVICES_FOR_GL_CONTEXT_KHR", err);
        ok = 0;
    } else if (ret != sizeof dev || dev != g_device) {
        printf("   FAIL step=clGetGLContextInfoKHR object=GL context param=CL_DEVICES_FOR_GL_CONTEXT_KHR "
               "size_ret=%llu device=%p err=0 (expected one device, the tested CL device %p)\n",
               (unsigned long long)ret, (void *)dev, (void *)g_device);
        ok = 0;
    } else {
        printf("   CL_DEVICES_FOR_GL_CONTEXT_KHR returned the tested CL device\n");
    }

    /* 上下文要建得出来。建出来之后留给其余四项用。 */
    if (!GlClContextGet(api)) {
        printf("   FAIL step=clCreateContext object=context param=CL_GL_CONTEXT_KHR + CL_WGL_HDC_KHR err=0 (%s)\n",
               g_setupWhy);
        ok = 0;
    } else {
        printf("   context created with CL_GL_CONTEXT_KHR and CL_WGL_HDC_KHR\n");
    }

    /* mesa 的 GL 互操作入口：取不到时写出入口名。 */
    query = (PFNWGLMESAGLINTEROPQUERYDEVICEINFOPROC)(void *)wglGetProcAddress(entryName);
    if (query == NULL) {
        printf("   FAIL step=wglGetProcAddress object=opengl32.dll param=%s err=0 "
               "(the Mesa WGL interop entry is not exported by this OpenGL driver)\n",
               entryName);
        return TEST_FAIL;
    }
    memset(&info, 0, sizeof info);
    info.version = 4;
    i = (unsigned)query(g_hdc, g_hglrc, &info);
    if (i != MESA_GLINTEROP_SUCCESS) {
        printf("   FAIL step=%s object=GL context param=version=4 err=%u (MESA_GLINTEROP code)\n", entryName, i);
        return TEST_FAIL;
    }
    printf("   %s returned MESA_GLINTEROP_SUCCESS, device_uuid=%02x%02x%02x%02x-...-%02x%02x\n", entryName,
           (unsigned char)info.device_uuid[0], (unsigned char)info.device_uuid[1], (unsigned char)info.device_uuid[2],
           (unsigned char)info.device_uuid[3], (unsigned char)info.device_uuid[14], (unsigned char)info.device_uuid[15]);
    return ok ? TEST_PASS : TEST_FAIL;
}

/* glbuf：16384 字节的 GL 缓冲写入图样，经 clCreateFromGLBuffer 建对象，取得、内核 addone 每字节
 * 加 1、释放、clFinish 之后 glGetBufferSubData 读回，与图样加 1 逐字节比。 */
int
RunGlBuf(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    unsigned char *want = NULL;
    unsigned char *got = NULL;
    GLuint buf = 0;
    cl_mem mem = NULL;
    cl_program program = NULL;
    cl_kernel kernel = NULL;
    cl_int err = CL_SUCCESS;
    GLenum glErr;
    size_t global = TOTAL_BYTES;
    int ok = 0;

    if (!GlEnsure(api, mod, extPlatform)) {
        return TEST_SKIP;
    }
    want = (unsigned char *)malloc(TOTAL_BYTES);
    got = (unsigned char *)malloc(TOTAL_BYTES);
    if (want == NULL || got == NULL) {
        printf("   FAIL step=malloc object=host buffers param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        goto done;
    }
    PatternFill(want);
    g_gl.GenBuffers(1, &buf);
    g_gl.BindBuffer(GL_ARRAY_BUFFER, buf);
    g_gl.BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)TOTAL_BYTES, want, GL_DYNAMIC_DRAW);
    glErr = glGetError();
    if (glErr != GL_NO_ERROR) {
        printf("   FAIL step=glBufferData object=GL_ARRAY_BUFFER param=%llu bytes err=0x%04x\n",
               (unsigned long long)TOTAL_BYTES, (unsigned)glErr);
        goto done;
    }

    mem = g_glApi.CreateFromBuffer(g_ctx, CL_MEM_READ_WRITE, buf, &err);
    if (mem == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromGLBuffer", "buffer (GL_ARRAY_BUFFER)", "GL_ARRAY_BUFFER 16384 bytes flags=READ_WRITE",
                 err);
        goto done;
    }
    printf("   buffer from the GL buffer %u\n", (unsigned)buf);
    program = GlBuildProgram(api, g_ctx, "program:glbuf");
    if (program == NULL) {
        goto done;
    }
    kernel = api->CreateKernel(program, "addone", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:addone", "name=addone", err);
        goto done;
    }
    err = api->SetKernelArg(kernel, 0, sizeof mem, &mem);
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:addone", "index=0 buffer", err);
        goto done;
    }
    err = g_glApi.Acquire(g_queue, 1, &mem, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireGLObjects", "buffer (from GL)", "num_objects=1", err);
        goto done;
    }
    err = api->EnqueueNDRangeKernel(g_queue, kernel, 1, NULL, &global, NULL, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueNDRangeKernel", "kernel:addone", "global=16384", err);
        goto done;
    }
    err = g_glApi.Release(g_queue, 1, &mem, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseGLObjects", "buffer (from GL)", "num_objects=1", err);
        goto done;
    }
    err = api->Finish(g_queue);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", "queue (GL)", "after release", err);
        goto done;
    }
    GlExpectedAddOne(want);
    g_gl.GetBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)TOTAL_BYTES, got);
    glErr = glGetError();
    if (glErr != GL_NO_ERROR) {
        printf("   FAIL step=glGetBufferSubData object=GL_ARRAY_BUFFER param=%llu bytes err=0x%04x\n",
               (unsigned long long)TOTAL_BYTES, (unsigned)glErr);
        goto done;
    }
    ok = CompareRows(got, ROW_PITCH, want, IMG_W, IMG_H, "GL buffer readback");
    if (!ok) {
        printf("   FAIL step=compare object=GL buffer readback param=16384 bytes err=0 (content mismatch)\n");
    }

done:
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (program != NULL) {
        api->ReleaseProgram(program);
    }
    if (mem != NULL) {
        api->ReleaseMemObject(mem);
    }
    if (buf != 0) {
        g_gl.DeleteBuffers(1, &buf);
    }
    free(got);
    free(want);
    return ok ? TEST_PASS : TEST_FAIL;
}

/* gltex：64x64 GL_RGBA8 单级二维纹理，经 clCreateFromGLTexture(GL_TEXTURE_2D) 建对象，取得、
 * 内核 drawtex 用 write_imagef 写图案、释放、clFinish 之后 glGetTexImage 读回逐字节比。 */
int
RunGlTex(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    unsigned char *want = NULL;
    unsigned char *got = NULL;
    GLuint tex = 0;
    cl_mem img = NULL;
    cl_program program = NULL;
    cl_kernel kernel = NULL;
    size_t global[2];
    cl_int err = CL_SUCCESS;
    GLenum glErr;
    int ok = 0;

    if (!GlEnsure(api, mod, extPlatform)) {
        return TEST_SKIP;
    }
    want = (unsigned char *)malloc(TOTAL_BYTES);
    if (want == NULL) {
        printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        goto done;
    }
    PatternFill(want);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)IMG_W, (GLsizei)IMG_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glErr = glGetError();
    if (glErr != GL_NO_ERROR) {
        printf("   FAIL step=glTexImage2D object=GL_TEXTURE_2D param=64x64 GL_RGBA8 err=0x%04x\n", (unsigned)glErr);
        goto done;
    }

    img = g_glApi.CreateFromTexture(g_ctx, CL_MEM_WRITE_ONLY, GL_TEXTURE_2D, 0, tex, &err);
    if (img == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromGLTexture", "image2d (GL_TEXTURE_2D)", "level=0 64x64 GL_RGBA8 flags=WRITE_ONLY", err);
        goto done;
    }
    printf("   image2d from the GL texture %u\n", (unsigned)tex);
    program = GlBuildProgram(api, g_ctx, "program:gltex");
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
    err = g_glApi.Acquire(g_queue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireGLObjects", "image2d (from GL)", "num_objects=1", err);
        goto done;
    }
    err = api->EnqueueNDRangeKernel(g_queue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueNDRangeKernel", "kernel:drawtex", "global=64x64", err);
        goto done;
    }
    err = g_glApi.Release(g_queue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseGLObjects", "image2d (from GL)", "num_objects=1", err);
        goto done;
    }
    err = api->Finish(g_queue);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", "queue (GL)", "after release", err);
        goto done;
    }
    got = GlReadTexture(tex);
    if (got == NULL) {
        goto done;
    }
    ok = CompareBytes(got, want, "GL texture readback");
    if (!ok) {
        printf("   FAIL step=compare object=GL texture readback param=64x64 GL_RGBA8 err=0 (content mismatch)\n");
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
    if (tex != 0) {
        glDeleteTextures(1, &tex);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* glsync：二维纹理用 FBO 清成已知颜色，不 glFinish、上下文保持当前，随即建对象、取得并读回。
 * 取得时实现要在调用线程上用 GLsync 等到此前的 GL 命令做完，读到的必须是清除后的值。 */
int
RunGlSync(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    /* 0.2、0.4、0.6、0.8 换成 UNORM8 是 51、102、153、204，都不落在舍入的中点上；
     * 主机按同一算式算期望值。 */
    static const GLfloat clearColor[4] = {0.2f, 0.4f, 0.6f, 0.8f};
    unsigned char want[4];
    unsigned char *got = NULL;
    GLuint tex = 0;
    GLuint fbo = 0;
    cl_mem img = NULL;
    size_t origin[3] = {0, 0, 0};
    size_t region[3] = {IMG_W, IMG_H, 1};
    cl_int err = CL_SUCCESS;
    unsigned i;
    int ok = 0;

    if (!GlEnsure(api, mod, extPlatform)) {
        return TEST_SKIP;
    }
    for (i = 0; i < 4; i++) {
        float v = clearColor[i] * 255.0f + 0.5f;

        want[i] = (unsigned char)(v > 255.0f ? 255 : (v < 0.0f ? 0 : v));
    }
    got = (unsigned char *)malloc(TOTAL_BYTES);
    if (got == NULL) {
        printf("   FAIL step=malloc object=host readback param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        goto done;
    }
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)IMG_W, (GLsizei)IMG_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    g_gl.GenFramebuffers(1, &fbo);
    g_gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    g_gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (g_gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        printf("   FAIL step=glCheckFramebufferStatus object=framebuffer param=GL_COLOR_ATTACHMENT0 64x64 GL_RGBA8 "
               "err=0 (incomplete)\n");
        g_gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        goto done;
    }
    glDisable(GL_SCISSOR_TEST);
    glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
    glClear(GL_COLOR_BUFFER_BIT);
    /* 不 glFinish：同步由取得时实现自己建的 GLsync 负责。 */
    g_gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

    img = g_glApi.CreateFromTexture(g_ctx, CL_MEM_READ_ONLY, GL_TEXTURE_2D, 0, tex, &err);
    if (img == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromGLTexture", "image2d (GL_TEXTURE_2D, cleared)", "level=0 64x64 GL_RGBA8 flags=READ_ONLY",
                 err);
        goto done;
    }
    err = g_glApi.Acquire(g_queue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireGLObjects", "image2d (cleared)", "num_objects=1", err);
        goto done;
    }
    err = api->EnqueueReadImage(g_queue, img, CL_TRUE, origin, region, 0, 0, got, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReadImage", "image2d (cleared)", "region=64x64", err);
        goto done;
    }
    err = g_glApi.Release(g_queue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseGLObjects", "image2d (cleared)", "num_objects=1", err);
        goto done;
    }
    err = api->Finish(g_queue);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", "queue (GL)", "after read", err);
        goto done;
    }
    ok = 1;
    for (i = 0; i < TOTAL_BYTES; i += IMG_BPP) {
        if (got[i + 0] != want[0] || got[i + 1] != want[1] || got[i + 2] != want[2] || got[i + 3] != want[3]) {
            printf("   FAIL step=compare object=GL clear readback param=pixel=%u expected=%u,%u,%u,%u got=%u,%u,%u,%u "
                   "err=0 (the GL clear did not complete before acquire)\n",
                   i / IMG_BPP, (unsigned)want[0], (unsigned)want[1], (unsigned)want[2], (unsigned)want[3],
                   (unsigned)got[i + 0], (unsigned)got[i + 1], (unsigned)got[i + 2], (unsigned)got[i + 3]);
            ok = 0;
            break;
        }
    }
    if (ok) {
        printf("   the readback after a GL clear without glFinish is %u,%u,%u,%u\n", (unsigned)want[0],
               (unsigned)want[1], (unsigned)want[2], (unsigned)want[3]);
    }

done:
    free(got);
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    if (fbo != 0) {
        g_gl.DeleteFramebuffers(1, &fbo);
    }
    if (tex != 0) {
        glDeleteTextures(1, &tex);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* glreject：两项按规范码拒绝。
 *   1. 二维数组纹理 4 层、2 级 mip。GL 支持纹理视图时用 glTextureView 建出 view_numlevels=2
 *      的视图，导入侧按视图报的级数直接拒；本机没有纹理视图时用普通多级 mip 纹理，导入侧按
 *      "分配比一级布局大"拒。两者在开发板上都是 CL_INVALID_GL_OBJECT。
 *   2. 4 采样的渲染缓冲：规范要求 clCreateFromGLRenderbuffer 回 CL_INVALID_OPERATION。 */
int
RunGlReject(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    GLuint orig = 0;
    GLuint target = 0;
    GLuint rb = 0;
    cl_mem mem;
    cl_int err = CL_SUCCESS;
    GLenum glErr;
    int usedView = 0;
    int ok = 1;
    int layerRejected = 0;

    if (!GlEnsure(api, mod, extPlatform)) {
        return TEST_SKIP;
    }

    /* 清掉前面几项留下的 GL 错误，避免把 glTexStorage3D 或 glTextureView 的探测误判成不支持。 */
    while (glGetError() != GL_NO_ERROR) {
    }

    /* 优先：不可变的二维数组纹理 + 2 级视图。 */
    if (g_gl.TexStorage3D != NULL && g_gl.TextureView != NULL) {
        glGenTextures(1, &orig);
        glBindTexture(GL_TEXTURE_2D_ARRAY, orig);
        g_gl.TexStorage3D(GL_TEXTURE_2D_ARRAY, 2, GL_RGBA8, (GLsizei)IMG_W, (GLsizei)IMG_H, 4);
        if (glGetError() == GL_NO_ERROR) {
            glGenTextures(1, &target);
            g_gl.TextureView(target, GL_TEXTURE_2D_ARRAY, orig, GL_RGBA8, 0, 2, 0, 4);
            if (glGetError() == GL_NO_ERROR) {
                usedView = 1;
                printf("   reject target 1: a texture view of a 2D array (4 layers, view_numlevels=2)\n");
            } else {
                glDeleteTextures(1, &target);
                target = 0;
            }
        }
        if (!usedView) {
            glDeleteTextures(1, &orig);
            orig = 0;
        }
    }
    /* 后退：普通多级 mip 的二维数组纹理（纹理视图不可用或建不出时）。 */
    if (!usedView) {
        GLint level;

        glGenTextures(1, &target);
        glBindTexture(GL_TEXTURE_2D_ARRAY, target);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, 1);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        for (level = 0; level < 2; level++) {
            g_gl.TexImage3D(GL_TEXTURE_2D_ARRAY, level, GL_RGBA8,
                            (GLsizei)(IMG_W >> level), (GLsizei)(IMG_H >> level), 4, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                            NULL);
        }
        glErr = glGetError();
        if (glErr != GL_NO_ERROR) {
            printf("   NOTE step=glTexImage3D object=GL_TEXTURE_2D_ARRAY param=64x64x4 2 levels err=0x%04x "
                   "(the GL side could not create a multi-level array texture; not judged)\n",
                   (unsigned)glErr);
            glDeleteTextures(1, &target);
            target = 0;
            g_skipWhy = "the GL side could not create a multi-level 2D array texture";
            return TEST_SKIP;
        }
        printf("   reject target 1: a plain multi-mip 2D array texture (4 layers, 2 mip levels; glTextureView is "
               "not available)\n");
    }

    mem = g_glApi.CreateFromTexture(g_ctx, CL_MEM_READ_ONLY, GL_TEXTURE_2D_ARRAY, 0, target, &err);
    layerRejected = GlExpectReject("clCreateFromGLTexture", "image2d_array (GL_TEXTURE_2D_ARRAY)",
                                   "level=0 64x64x4 flags=READ_ONLY", mem, err, CL_INVALID_GL_OBJECT,
                                   CL_INVALID_OPERATION,
                                   usedView ? "a layered texture view with view_numlevels=2 reports more than one "
                                              "mip level, so its layer pitch cannot be imported"
                                            : "a layered texture with more than one mip level cannot be imported "
                                              "because the layer pitch depends on the mip count");
    if (mem != NULL) {
        api->ReleaseMemObject(mem);
    }
    ok = layerRejected && ok;

    /* 4 采样的渲染缓冲：规范要求 CL_INVALID_OPERATION。GL 一侧建不出时不判这一小步。 */
    while (glGetError() != GL_NO_ERROR) {
    }
    g_gl.GenRenderbuffers(1, &rb);
    g_gl.BindRenderbuffer(GL_RENDERBUFFER, rb);
    g_gl.RenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, (GLsizei)IMG_W, (GLsizei)IMG_H);
    glErr = glGetError();
    if (glErr != GL_NO_ERROR) {
        printf("   NOTE step=glRenderbufferStorageMultisample object=GL_RENDERBUFFER param=4 samples 64x64 GL_RGBA8 "
               "err=0x%04x (the GL side could not create a multisample renderbuffer; not judged)\n",
               (unsigned)glErr);
    } else {
        mem = g_glApi.CreateFromRenderbuffer(g_ctx, CL_MEM_READ_ONLY, rb, &err);
        ok = GlExpectReject("clCreateFromGLRenderbuffer", "renderbuffer (4 samples)", "64x64 GL_RGBA8 flags=READ_ONLY",
                            mem, err, CL_INVALID_OPERATION, CL_INVALID_GL_OBJECT,
                            "a multisample GL renderbuffer cannot be imported")
             && ok;
        if (mem != NULL) {
            api->ReleaseMemObject(mem);
        }
    }

    if (target != 0) {
        glDeleteTextures(1, &target);
    }
    if (orig != 0) {
        glDeleteTextures(1, &orig);
    }
    if (rb != 0) {
        g_gl.DeleteRenderbuffers(1, &rb);
    }
    if (ok && layerRejected) {
        g_passNote = "rejected";
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

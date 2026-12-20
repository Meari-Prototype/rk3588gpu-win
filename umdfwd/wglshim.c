/*
 * wglshim.c：注册名 libgallium_wgl.dll 的 ARM64X 垫片。同一份源码编 ARM64 与
 * ARM64EC 两次（见 shimcore.h），导出名与实体逐个相同（mesa src/gallium/targets/wgl/
 * gallium_wgl.def.in 的 51 个名字），全部由本模块实现（不再转发）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：GL-LOAD
 *
 * 每个导出的原型按 Mesa 的头文件写全（ARM64EC 视图调 x64 实体时编译器按原型生成出口
 * 转换）。参数与返回值全是指针或 32/64 位标量，这里按原标量种类重新声明，不引入 mesa
 * 头文件；枚举按 C 的 int 传（Mesa 与本垫片同为 4 字节枚举）。
 *   19 个 Drv*  [参考: mesa/src/mesa-26.0.8/src/gallium/frontends/wgl/gldrv.h]
 *   3 个 st_*   [参考: mesa/src/mesa-26.0.8/src/mesa/state_tracker/st_context.h]
 *   27 个 stw_* [参考: mesa/src/mesa-26.0.8/src/gallium/frontends/wgl/stw_device.h、stw_context.h、
 *                stw_pixelformat.h、stw_framebuffer.h、stw_st.h、
 *                stw_image.h、stw_ext_interop.h、stw_ext_context.h]
 *   2 个 glapi [参考: mesa/src/mesa-26.0.8/src/mesa/glapi/glapi/glapi.h]
 *
 * 实体缺失（实体没装上，或实体里解析不到这个名字）时各导出的失败值：
 *   BOOL、bool 返回值的导出：回 FALSE / false。
 *   指针返回值的导出（含 PROC、HDC、PGLCLTPROCTABLE 与各 Mesa 结构指针）：回 NULL。
 *   DHGLRC 返回值的 DrvCreateContext、DrvCreateLayerContext、stw_get_current_context：回 0（空上下文）。
 *   DrvSetLayerPaletteEntries、DrvGetLayerPaletteEntries（INT）：回 0（处理了 0 项）。
 *   DrvDescribePixelFormat（LONG）：回 0（没有像素格式）。
 *   stw_pixelformat_choose、stw_pixelformat_get（int）：回 0（没有像素格式）。
 *   stw_interop_query_device_info、stw_interop_export_object、stw_interop_flush_objects（int）：
 *     回 MESA_GLINTEROP_UNSUPPORTED（10）。这三个函数的 0 是 MESA_GLINTEROP_SUCCESS，回 0 会让
 *     调用方把没有填写的输出结构当作有效结果。
 *   VOID 返回值的导出：直接返回。
 */
#include "shimcore.h"
#include <stdbool.h>

/* GL 互操作三个导出的返回码。取自 Mesa 的 include/GL/mesa_glinterop.h 中的匿名枚举
 * [参考: mesa/src/mesa-26.0.8/include/GL/mesa_glinterop.h]：MESA_GLINTEROP_SUCCESS = 0，其后逐个加一，
 * MESA_GLINTEROP_UNSUPPORTED 是第 11 个枚举值，即 10。垫片的编译不带 mesa 的包含路径，
 * 所以在这里按同一个值定义。 */
#define RK_MESA_GLINTEROP_UNSUPPORTED 10

/* gldrv.h 的 Windows 侧类型（标量种类原样） */
typedef ULONG DHGLRC;                                             /* gldrv.h */
typedef struct _GLCLTPROCTABLE *PGLCLTPROCTABLE;                  /* gldrv.h */
typedef VOID(APIENTRY *PFN_SETPROCTABLE)(PGLCLTPROCTABLE);        /* gldrv.h */
typedef struct _PRESENTBUFFERS *LPPRESENTBUFFERS;                 /* gldrv.h */
/* LPLAYERPLANEDESCRIPTOR 与 PIXELFORMATDESCRIPTOR 由 wingdi.h 提供 */

/* Khronos glcorearb.h 的标量类型 */
typedef unsigned int GLenum;                                      /* glcorearb.h */
typedef int GLint;                                                /* glcorearb.h */
typedef unsigned int GLuint;                                      /* glcorearb.h */

/* Mesa 侧只用到指针的复合类型：按不完整结构声明，ABI 与实体一致（同为指针） */
struct st_context;
struct stw_device;
struct stw_context;
struct stw_framebuffer;
struct stw_pixelformat_info;
struct pipe_frontend_screen;
struct pipe_frontend_drawable;
struct pipe_resource;
struct pipe_fence_handle;
struct stw_image;
struct st_egl_image;
struct mesa_glinterop_device_info;
struct mesa_glinterop_export_in;
struct mesa_glinterop_export_out;
struct mesa_glinterop_flush_out;
struct _glapi_table;

/* 枚举按 int 传 */
typedef int pipe_formatT;               /* enum pipe_format */
typedef int stw_framebuffer_ownerT;     /* enum stw_framebuffer_owner */
typedef int st_attachment_typeT;        /* enum st_attachment_type */
typedef int stw_image_errorT;           /* enum stw_image_error（实体签名里只用指针） */

/* stw_ext_context.h 的两个回调类型 */
typedef HGLRC(WINAPI *wglCreateContext_t)(HDC hdc);
typedef BOOL(WINAPI *wglDeleteContext_t)(HGLRC hglrc);

typedef void _glapi_proc_t(void);       /* glapi.h 的 _glapi_proc = void (*)(void) */

/* ---- 19 个 Drv*（gldrv.h） -------------------------------------------------------------------------------- */

static BOOL(APIENTRY *g_pDrvCopyContext)(DHGLRC hrcSrc, DHGLRC hrcDst, UINT mask);                 /* gldrv.h */
static DHGLRC(APIENTRY *g_pDrvCreateContext)(HDC hdc);                                             /* gldrv.h */
static DHGLRC(APIENTRY *g_pDrvCreateLayerContext)(HDC hdc, INT iLayerPlane);                       /* gldrv.h */
static BOOL(APIENTRY *g_pDrvDeleteContext)(DHGLRC dhglrc);                                         /* gldrv.h */
static PGLCLTPROCTABLE(APIENTRY *g_pDrvSetContext)(HDC hdc, DHGLRC dhglrc, PFN_SETPROCTABLE pfn);  /* gldrv.h */
static BOOL(APIENTRY *g_pDrvReleaseContext)(DHGLRC dhglrc);                                        /* gldrv.h */
static BOOL(APIENTRY *g_pDrvValidateVersion)(ULONG ulVersion);                                     /* gldrv.h */
static BOOL(APIENTRY *g_pDrvShareLists)(DHGLRC hrcSrv, DHGLRC hrcSrvShare);                        /* gldrv.h */
static PROC(APIENTRY *g_pDrvGetProcAddress)(LPCSTR lpszProc);                                      /* gldrv.h */
static VOID(APIENTRY *g_pDrvSetCallbackProcs)(INT nProcs, PROC *pProcs);                           /* gldrv.h */
static BOOL(APIENTRY *g_pDrvDescribeLayerPlane)(HDC hdc, INT iPixelFormat, INT iLayerPlane, UINT nBytes,
                                                LPLAYERPLANEDESCRIPTOR plpd);                      /* gldrv.h */
static INT(APIENTRY *g_pDrvSetLayerPaletteEntries)(HDC hdc, INT iLayerPlane, INT iStart, INT cEntries,
                                                   const COLORREF *pcr);                           /* gldrv.h */
static INT(APIENTRY *g_pDrvGetLayerPaletteEntries)(HDC hdc, INT iLayerPlane, INT iStart, INT cEntries,
                                                   COLORREF *pcr);                                 /* gldrv.h */
static BOOL(APIENTRY *g_pDrvRealizeLayerPalette)(HDC hdc, INT iLayerPlane, BOOL bRealize);         /* gldrv.h */
static BOOL(APIENTRY *g_pDrvSwapLayerBuffers)(HDC hdc, UINT fuPlanes);                             /* gldrv.h */
static LONG(APIENTRY *g_pDrvDescribePixelFormat)(HDC hdc, INT iPixelFormat, ULONG cjpfd,
                                                 PIXELFORMATDESCRIPTOR *ppfd);                      /* gldrv.h */
static BOOL(APIENTRY *g_pDrvSetPixelFormat)(HDC hdc, LONG iPixelFormat);                           /* gldrv.h */
static BOOL(APIENTRY *g_pDrvSwapBuffers)(HDC hdc);                                                 /* gldrv.h */
static BOOL(APIENTRY *g_pDrvPresentBuffers)(HDC hdc, LPPRESENTBUFFERS pprsbData);                  /* gldrv.h */

/* ---- 3 个 st_*（st_context.h） ---------------------------------------------------------------------------- */

static void (*g_pst_context_flush)(struct st_context *st, unsigned int flags, struct pipe_fence_handle **fence,
                                   void (*before_flush_cb)(void *), void *args);                   /* st_context.h */
static bool (*g_pst_context_teximage)(struct st_context *st, GLenum target, int level, pipe_formatT format,
                                      struct pipe_resource *tex, bool mipmap);                     /* st_context.h */
static void (*g_pst_screen_destroy)(struct pipe_frontend_screen *fscreen);                         /* st_context.h */

/* ---- 27 个 stw_* -------------------------------------------------------------------------------------------------- */

static struct stw_device *(*g_pstw_get_device)(void);                                              /* stw_device.h */
static bool (*g_pstw_init_screen)(HDC hdc);                                                        /* stw_device.h */
static char *(*g_pstw_get_config_xml)(void);                                                       /* stw_device.h */
static DHGLRC (*g_pstw_get_current_context)(void);                                                 /* stw_context.h */
static HDC (*g_pstw_get_current_dc)(void);                                                         /* stw_context.h */
static int (*g_pstw_pixelformat_choose)(HDC hdc, const PIXELFORMATDESCRIPTOR *ppfd);               /* stw_pixelformat.h */
static int (*g_pstw_pixelformat_get)(HDC hdc);                                                     /* stw_pixelformat.h */
static const struct stw_pixelformat_info *(*g_pstw_pixelformat_get_info)(INT iPixelFormat);        /* stw_pixelformat.h */
static void (*g_pstw_override_opengl32_entry_points)(wglCreateContext_t create, wglDeleteContext_t destroy); /* stw_ext_context.h */
static struct stw_context *(*g_pstw_create_context_attribs)(HDC hdc, INT iLayerPlane,
                                                            struct stw_context *shareCtx,
                                                            struct pipe_frontend_screen *fscreen,
                                                            int majorVersion, int minorVersion, int contextFlags,
                                                            int profileMask, const struct stw_pixelformat_info *pfi,
                                                            int resetStrategy);                   /* stw_context.h */
static void (*g_pstw_destroy_context)(struct stw_context *ctx);                                    /* stw_context.h */
static BOOL (*g_pstw_unbind_context)(struct stw_context *ctx);                                     /* stw_context.h */
static struct stw_context *(*g_pstw_current_context)(void);                                        /* stw_context.h */
static BOOL (*g_pstw_make_current)(struct stw_framebuffer *fb, struct stw_framebuffer *fbRead,
                                   struct stw_context *ctx);                                       /* stw_context.h */
static struct stw_framebuffer *(*g_pstw_framebuffer_create)(HDC hdc, HWND hwnd,
                                                            const struct stw_pixelformat_info *pfi,
                                                            stw_framebuffer_ownerT owner,
                                                            struct pipe_frontend_screen *fscreen); /* stw_framebuffer.h */
static void (*g_pstw_framebuffer_release_locked)(struct stw_framebuffer *fb, struct st_context *st); /* stw_framebuffer.h */
static void (*g_pstw_framebuffer_unlock)(struct stw_framebuffer *fb);                              /* stw_framebuffer.h */
static BOOL (*g_pstw_framebuffer_swap_locked)(HDC hdc, struct stw_framebuffer *fb);                /* stw_framebuffer.h */
static struct pipe_resource *(*g_pstw_get_framebuffer_resource)(struct pipe_frontend_drawable *drawable,
                                                                st_attachment_typeT att);           /* stw_st.h */
static struct stw_framebuffer *(*g_pstw_pbuffer_create)(const struct stw_pixelformat_info *pfi, int iWidth,
                                                        int iHeight, struct pipe_frontend_screen *fscreen); /* stw_framebuffer.h */
static struct stw_image *(*g_pstw_create_image_from_texture)(struct stw_context *ctx, GLenum gl_target,
                                                             GLuint texture, GLuint depth, GLint level,
                                                             stw_image_errorT *error);           /* stw_image.h */
static struct stw_image *(*g_pstw_create_image_from_renderbuffer)(struct stw_context *ctx, GLuint renderbuffer,
                                                                  stw_image_errorT *error);         /* stw_image.h */
static void (*g_pstw_destroy_image)(struct stw_image *img);                                        /* stw_image.h */
static void (*g_pstw_translate_image)(struct stw_image *in, struct st_egl_image *out);             /* stw_image.h */
static int (*g_pstw_interop_query_device_info)(struct stw_context *ctx, struct mesa_glinterop_device_info *out);   /* stw_ext_interop.h */
static int (*g_pstw_interop_export_object)(struct stw_context *ctx, struct mesa_glinterop_export_in *in,
                                           struct mesa_glinterop_export_out *out);                  /* stw_ext_interop.h */
static int (*g_pstw_interop_flush_objects)(struct stw_context *ctx, unsigned int count,
                                           struct mesa_glinterop_export_in *objects,
                                           struct mesa_glinterop_flush_out *out);                   /* stw_ext_interop.h */

/* ---- 2 个 glapi（glapi.h） ---------------------------------------------------------------------------------- */

static _glapi_proc_t *(*g_p_mesa_glapi_get_proc_address)(const char *funcName);                    /* glapi.h */
static struct _glapi_table *(*g_p_mesa_glapi_get_dispatch)(void);                                  /* glapi.h */

/* ---- 初始化：装实体，解析全部导出 --------------------------------------------------------------------------------- */

static BOOL CALLBACK rk_init(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx; /* InitOnceExecuteOnce 的固定签名 */
    g_rkEntity = rk_load_entity();
    if (g_rkEntity) {
        g_pDrvCopyContext = (void *)rk_proc("DrvCopyContext");
        g_pDrvCreateContext = (void *)rk_proc("DrvCreateContext");
        g_pDrvCreateLayerContext = (void *)rk_proc("DrvCreateLayerContext");
        g_pDrvDeleteContext = (void *)rk_proc("DrvDeleteContext");
        g_pDrvSetContext = (void *)rk_proc("DrvSetContext");
        g_pDrvReleaseContext = (void *)rk_proc("DrvReleaseContext");
        g_pDrvValidateVersion = (void *)rk_proc("DrvValidateVersion");
        g_pDrvShareLists = (void *)rk_proc("DrvShareLists");
        g_pDrvGetProcAddress = (void *)rk_proc("DrvGetProcAddress");
        g_pDrvSetCallbackProcs = (void *)rk_proc("DrvSetCallbackProcs");
        g_pDrvDescribeLayerPlane = (void *)rk_proc("DrvDescribeLayerPlane");
        g_pDrvSetLayerPaletteEntries = (void *)rk_proc("DrvSetLayerPaletteEntries");
        g_pDrvGetLayerPaletteEntries = (void *)rk_proc("DrvGetLayerPaletteEntries");
        g_pDrvRealizeLayerPalette = (void *)rk_proc("DrvRealizeLayerPalette");
        g_pDrvSwapLayerBuffers = (void *)rk_proc("DrvSwapLayerBuffers");
        g_pDrvDescribePixelFormat = (void *)rk_proc("DrvDescribePixelFormat");
        g_pDrvSetPixelFormat = (void *)rk_proc("DrvSetPixelFormat");
        g_pDrvSwapBuffers = (void *)rk_proc("DrvSwapBuffers");
        g_pDrvPresentBuffers = (void *)rk_proc("DrvPresentBuffers");
        g_pst_context_flush = (void *)rk_proc("st_context_flush");
        g_pst_context_teximage = (void *)rk_proc("st_context_teximage");
        g_pst_screen_destroy = (void *)rk_proc("st_screen_destroy");
        g_pstw_get_device = (void *)rk_proc("stw_get_device");
        g_pstw_init_screen = (void *)rk_proc("stw_init_screen");
        g_pstw_get_config_xml = (void *)rk_proc("stw_get_config_xml");
        g_pstw_get_current_context = (void *)rk_proc("stw_get_current_context");
        g_pstw_get_current_dc = (void *)rk_proc("stw_get_current_dc");
        g_pstw_pixelformat_choose = (void *)rk_proc("stw_pixelformat_choose");
        g_pstw_pixelformat_get = (void *)rk_proc("stw_pixelformat_get");
        g_pstw_pixelformat_get_info = (void *)rk_proc("stw_pixelformat_get_info");
        g_pstw_override_opengl32_entry_points = (void *)rk_proc("stw_override_opengl32_entry_points");
        g_pstw_create_context_attribs = (void *)rk_proc("stw_create_context_attribs");
        g_pstw_destroy_context = (void *)rk_proc("stw_destroy_context");
        g_pstw_unbind_context = (void *)rk_proc("stw_unbind_context");
        g_pstw_current_context = (void *)rk_proc("stw_current_context");
        g_pstw_make_current = (void *)rk_proc("stw_make_current");
        g_pstw_framebuffer_create = (void *)rk_proc("stw_framebuffer_create");
        g_pstw_framebuffer_release_locked = (void *)rk_proc("stw_framebuffer_release_locked");
        g_pstw_framebuffer_unlock = (void *)rk_proc("stw_framebuffer_unlock");
        g_pstw_framebuffer_swap_locked = (void *)rk_proc("stw_framebuffer_swap_locked");
        g_pstw_get_framebuffer_resource = (void *)rk_proc("stw_get_framebuffer_resource");
        g_pstw_pbuffer_create = (void *)rk_proc("stw_pbuffer_create");
        g_pstw_create_image_from_texture = (void *)rk_proc("stw_create_image_from_texture");
        g_pstw_create_image_from_renderbuffer = (void *)rk_proc("stw_create_image_from_renderbuffer");
        g_pstw_destroy_image = (void *)rk_proc("stw_destroy_image");
        g_pstw_translate_image = (void *)rk_proc("stw_translate_image");
        g_pstw_interop_query_device_info = (void *)rk_proc("stw_interop_query_device_info");
        g_pstw_interop_export_object = (void *)rk_proc("stw_interop_export_object");
        g_pstw_interop_flush_objects = (void *)rk_proc("stw_interop_flush_objects");
        g_p_mesa_glapi_get_proc_address = (void *)rk_proc("_mesa_glapi_get_proc_address");
        g_p_mesa_glapi_get_dispatch = (void *)rk_proc("_mesa_glapi_get_dispatch");
        rk_report_missing();
    }
    return TRUE;
}

/* ---- 导出：失败值见文件头；正常路径直接转调 ------------------------------------------------------------------------- */

BOOL APIENTRY DrvCopyContext(DHGLRC hrcSrc, DHGLRC hrcDst, UINT mask)
{
    rk_ensure();
    return g_pDrvCopyContext ? g_pDrvCopyContext(hrcSrc, hrcDst, mask) : FALSE;
}

DHGLRC APIENTRY DrvCreateContext(HDC hdc)
{
    rk_ensure();
    return g_pDrvCreateContext ? g_pDrvCreateContext(hdc) : 0;
}

DHGLRC APIENTRY DrvCreateLayerContext(HDC hdc, INT iLayerPlane)
{
    rk_ensure();
    return g_pDrvCreateLayerContext ? g_pDrvCreateLayerContext(hdc, iLayerPlane) : 0;
}

BOOL APIENTRY DrvDeleteContext(DHGLRC dhglrc)
{
    rk_ensure();
    return g_pDrvDeleteContext ? g_pDrvDeleteContext(dhglrc) : FALSE;
}

PGLCLTPROCTABLE APIENTRY DrvSetContext(HDC hdc, DHGLRC dhglrc, PFN_SETPROCTABLE pfnSetProcTable)
{
    rk_ensure();
    return g_pDrvSetContext ? g_pDrvSetContext(hdc, dhglrc, pfnSetProcTable) : NULL;
}

BOOL APIENTRY DrvReleaseContext(DHGLRC dhglrc)
{
    rk_ensure();
    return g_pDrvReleaseContext ? g_pDrvReleaseContext(dhglrc) : FALSE;
}

BOOL APIENTRY DrvValidateVersion(ULONG ulVersion)
{
    rk_ensure();
    return g_pDrvValidateVersion ? g_pDrvValidateVersion(ulVersion) : FALSE;
}

BOOL APIENTRY DrvShareLists(DHGLRC hrcSrv, DHGLRC hrcSrvShare)
{
    rk_ensure();
    return g_pDrvShareLists ? g_pDrvShareLists(hrcSrv, hrcSrvShare) : FALSE;
}

PROC APIENTRY DrvGetProcAddress(LPCSTR lpszProc)
{
    rk_ensure();
    return g_pDrvGetProcAddress ? g_pDrvGetProcAddress(lpszProc) : NULL;
}

VOID APIENTRY DrvSetCallbackProcs(INT nProcs, PROC *pProcs)
{
    rk_ensure();
    if (g_pDrvSetCallbackProcs)
        g_pDrvSetCallbackProcs(nProcs, pProcs);
}

BOOL APIENTRY DrvDescribeLayerPlane(HDC hdc, INT iPixelFormat, INT iLayerPlane, UINT nBytes, LPLAYERPLANEDESCRIPTOR plpd)
{
    rk_ensure();
    return g_pDrvDescribeLayerPlane ? g_pDrvDescribeLayerPlane(hdc, iPixelFormat, iLayerPlane, nBytes, plpd) : FALSE;
}

INT APIENTRY DrvSetLayerPaletteEntries(HDC hdc, INT iLayerPlane, INT iStart, INT cEntries, const COLORREF *pcr)
{
    rk_ensure();
    return g_pDrvSetLayerPaletteEntries ? g_pDrvSetLayerPaletteEntries(hdc, iLayerPlane, iStart, cEntries, pcr) : 0;
}

INT APIENTRY DrvGetLayerPaletteEntries(HDC hdc, INT iLayerPlane, INT iStart, INT cEntries, COLORREF *pcr)
{
    rk_ensure();
    return g_pDrvGetLayerPaletteEntries ? g_pDrvGetLayerPaletteEntries(hdc, iLayerPlane, iStart, cEntries, pcr) : 0;
}

BOOL APIENTRY DrvRealizeLayerPalette(HDC hdc, INT iLayerPlane, BOOL bRealize)
{
    rk_ensure();
    return g_pDrvRealizeLayerPalette ? g_pDrvRealizeLayerPalette(hdc, iLayerPlane, bRealize) : FALSE;
}

BOOL APIENTRY DrvSwapLayerBuffers(HDC hdc, UINT fuPlanes)
{
    rk_ensure();
    return g_pDrvSwapLayerBuffers ? g_pDrvSwapLayerBuffers(hdc, fuPlanes) : FALSE;
}

LONG APIENTRY DrvDescribePixelFormat(HDC hdc, INT iPixelFormat, ULONG cjpfd, PIXELFORMATDESCRIPTOR *ppfd)
{
    rk_ensure();
    return g_pDrvDescribePixelFormat ? g_pDrvDescribePixelFormat(hdc, iPixelFormat, cjpfd, ppfd) : 0;
}

BOOL APIENTRY DrvSetPixelFormat(HDC hdc, LONG iPixelFormat)
{
    rk_ensure();
    return g_pDrvSetPixelFormat ? g_pDrvSetPixelFormat(hdc, iPixelFormat) : FALSE;
}

BOOL APIENTRY DrvSwapBuffers(HDC hdc)
{
    rk_ensure();
    return g_pDrvSwapBuffers ? g_pDrvSwapBuffers(hdc) : FALSE;
}

BOOL APIENTRY DrvPresentBuffers(HDC hdc, LPPRESENTBUFFERS pprsbData)
{
    rk_ensure();
    return g_pDrvPresentBuffers ? g_pDrvPresentBuffers(hdc, pprsbData) : FALSE;
}

void st_context_flush(struct st_context *st, unsigned int flags, struct pipe_fence_handle **fence,
                      void (*before_flush_cb)(void *), void *args)
{
    rk_ensure();
    if (g_pst_context_flush)
        g_pst_context_flush(st, flags, fence, before_flush_cb, args);
}

bool st_context_teximage(struct st_context *st, GLenum target, int level, pipe_formatT format,
                         struct pipe_resource *tex, bool mipmap)
{
    rk_ensure();
    return g_pst_context_teximage ? g_pst_context_teximage(st, target, level, format, tex, mipmap) : false;
}

void st_screen_destroy(struct pipe_frontend_screen *fscreen)
{
    rk_ensure();
    if (g_pst_screen_destroy)
        g_pst_screen_destroy(fscreen);
}

struct stw_device *stw_get_device(void)
{
    rk_ensure();
    return g_pstw_get_device ? g_pstw_get_device() : NULL;
}

bool stw_init_screen(HDC hdc)
{
    rk_ensure();
    return g_pstw_init_screen ? g_pstw_init_screen(hdc) : false;
}

char *stw_get_config_xml(void)
{
    rk_ensure();
    return g_pstw_get_config_xml ? g_pstw_get_config_xml() : NULL;
}

DHGLRC stw_get_current_context(void)
{
    rk_ensure();
    return g_pstw_get_current_context ? g_pstw_get_current_context() : 0;
}

HDC stw_get_current_dc(void)
{
    rk_ensure();
    return g_pstw_get_current_dc ? g_pstw_get_current_dc() : NULL;
}

int stw_pixelformat_choose(HDC hdc, const PIXELFORMATDESCRIPTOR *ppfd)
{
    rk_ensure();
    return g_pstw_pixelformat_choose ? g_pstw_pixelformat_choose(hdc, ppfd) : 0;
}

int stw_pixelformat_get(HDC hdc)
{
    rk_ensure();
    return g_pstw_pixelformat_get ? g_pstw_pixelformat_get(hdc) : 0;
}

const struct stw_pixelformat_info *stw_pixelformat_get_info(INT iPixelFormat)
{
    rk_ensure();
    return g_pstw_pixelformat_get_info ? g_pstw_pixelformat_get_info(iPixelFormat) : NULL;
}

void stw_override_opengl32_entry_points(wglCreateContext_t create, wglDeleteContext_t del)
{
    rk_ensure();
    if (g_pstw_override_opengl32_entry_points)
        g_pstw_override_opengl32_entry_points(create, del);
}

struct stw_context *stw_create_context_attribs(HDC hdc, INT iLayerPlane, struct stw_context *shareCtx,
                                               struct pipe_frontend_screen *fscreen, int majorVersion, int minorVersion,
                                               int contextFlags, int profileMask, const struct stw_pixelformat_info *pfi,
                                               int resetStrategy)
{
    rk_ensure();
    return g_pstw_create_context_attribs ? g_pstw_create_context_attribs(hdc, iLayerPlane, shareCtx, fscreen,
                                                                         majorVersion, minorVersion, contextFlags,
                                                                         profileMask, pfi, resetStrategy)
                                         : NULL;
}

void stw_destroy_context(struct stw_context *ctx)
{
    rk_ensure();
    if (g_pstw_destroy_context)
        g_pstw_destroy_context(ctx);
}

BOOL stw_unbind_context(struct stw_context *ctx)
{
    rk_ensure();
    return g_pstw_unbind_context ? g_pstw_unbind_context(ctx) : FALSE;
}

struct stw_context *stw_current_context(void)
{
    rk_ensure();
    return g_pstw_current_context ? g_pstw_current_context() : NULL;
}

BOOL stw_make_current(struct stw_framebuffer *fb, struct stw_framebuffer *fbRead, struct stw_context *ctx)
{
    rk_ensure();
    return g_pstw_make_current ? g_pstw_make_current(fb, fbRead, ctx) : FALSE;
}

struct stw_framebuffer *stw_framebuffer_create(HDC hdc, HWND hwnd, const struct stw_pixelformat_info *pfi,
                                               stw_framebuffer_ownerT owner, struct pipe_frontend_screen *fscreen)
{
    rk_ensure();
    return g_pstw_framebuffer_create ? g_pstw_framebuffer_create(hdc, hwnd, pfi, owner, fscreen) : NULL;
}

void stw_framebuffer_release_locked(struct stw_framebuffer *fb, struct st_context *st)
{
    rk_ensure();
    if (g_pstw_framebuffer_release_locked)
        g_pstw_framebuffer_release_locked(fb, st);
}

void stw_framebuffer_unlock(struct stw_framebuffer *fb)
{
    rk_ensure();
    if (g_pstw_framebuffer_unlock)
        g_pstw_framebuffer_unlock(fb);
}

BOOL stw_framebuffer_swap_locked(HDC hdc, struct stw_framebuffer *fb)
{
    rk_ensure();
    return g_pstw_framebuffer_swap_locked ? g_pstw_framebuffer_swap_locked(hdc, fb) : FALSE;
}

struct pipe_resource *stw_get_framebuffer_resource(struct pipe_frontend_drawable *drawable, st_attachment_typeT att)
{
    rk_ensure();
    return g_pstw_get_framebuffer_resource ? g_pstw_get_framebuffer_resource(drawable, att) : NULL;
}

struct stw_framebuffer *stw_pbuffer_create(const struct stw_pixelformat_info *pfi, int iWidth, int iHeight,
                                           struct pipe_frontend_screen *fscreen)
{
    rk_ensure();
    return g_pstw_pbuffer_create ? g_pstw_pbuffer_create(pfi, iWidth, iHeight, fscreen) : NULL;
}

struct stw_image *stw_create_image_from_texture(struct stw_context *ctx, GLenum gl_target, GLuint texture,
                                                GLuint depth, GLint level, stw_image_errorT *error)
{
    rk_ensure();
    return g_pstw_create_image_from_texture ? g_pstw_create_image_from_texture(ctx, gl_target, texture, depth, level,
                                                                               error)
                                            : NULL;
}

struct stw_image *stw_create_image_from_renderbuffer(struct stw_context *ctx, GLuint renderbuffer, stw_image_errorT *error)
{
    rk_ensure();
    return g_pstw_create_image_from_renderbuffer ? g_pstw_create_image_from_renderbuffer(ctx, renderbuffer, error) : NULL;
}

void stw_destroy_image(struct stw_image *img)
{
    rk_ensure();
    if (g_pstw_destroy_image)
        g_pstw_destroy_image(img);
}

void stw_translate_image(struct stw_image *in, struct st_egl_image *out)
{
    rk_ensure();
    if (g_pstw_translate_image)
        g_pstw_translate_image(in, out);
}

int stw_interop_query_device_info(struct stw_context *ctx, struct mesa_glinterop_device_info *out)
{
    rk_ensure();
    return g_pstw_interop_query_device_info ? g_pstw_interop_query_device_info(ctx, out) : RK_MESA_GLINTEROP_UNSUPPORTED;
}

int stw_interop_export_object(struct stw_context *ctx, struct mesa_glinterop_export_in *in,
                              struct mesa_glinterop_export_out *out)
{
    rk_ensure();
    return g_pstw_interop_export_object ? g_pstw_interop_export_object(ctx, in, out) : RK_MESA_GLINTEROP_UNSUPPORTED;
}

int stw_interop_flush_objects(struct stw_context *ctx, unsigned int count, struct mesa_glinterop_export_in *objects,
                              struct mesa_glinterop_flush_out *out)
{
    rk_ensure();
    return g_pstw_interop_flush_objects ? g_pstw_interop_flush_objects(ctx, count, objects, out) : RK_MESA_GLINTEROP_UNSUPPORTED;
}

_glapi_proc_t *_mesa_glapi_get_proc_address(const char *funcName)
{
    rk_ensure();
    return g_p_mesa_glapi_get_proc_address ? g_p_mesa_glapi_get_proc_address(funcName) : NULL;
}

struct _glapi_table *_mesa_glapi_get_dispatch(void)
{
    rk_ensure();
    return g_p_mesa_glapi_get_dispatch ? g_p_mesa_glapi_get_dispatch() : NULL;
}

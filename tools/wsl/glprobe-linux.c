/*
 * glprobe-linux.c：来宾里的最小 OpenGL ES 2 绘制程序。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 用途：在 WSL 发行版里核对 EGL 的 surfaceless 平台能装上 zink（OpenGL 经 Vulkan，
 * Vulkan 一侧是 PanVK），能建 OpenGL ES 2 上下文、在离屏帧缓冲上清色并画一个三角形，
 * 读回的像素正确。来宾没有 X 与 Wayland，不建窗口，也不建表面：上下文按
 * EGL_KHR_surfaceless_context 不带表面设为当前，绘制目标是 64x64 的离屏帧缓冲。
 * 屏幕上不显示任何内容。
 *
 * 用法：glprobe-linux <GL 目录>
 *   <GL 目录> 里要有 libEGL.so.1 与 libGLESv2.so.2，程序按这两个绝对路径 dlopen。
 *   libEGL 依赖的 libgallium-<版本>.so 由动态链接器按 LD_LIBRARY_PATH 找，运行时
 *   LD_LIBRARY_PATH 也指这个目录。
 * 运行时环境变量（缺一个都装不上 zink，原因见 docs/virtualization/linux-guest/zink/README.md）：
 *   EGL_PLATFORM=surfaceless、GALLIUM_DRIVER=zink、VK_DRIVER_FILES=<PanVK 的清单>。
 *
 * 入口经 dlopen 与 dlsym 取，来宾里不需要 EGL 与 GLES 的开发包；编译时用 mesa 树的
 * include/EGL 与 include/GLES2 头。
 *
 * 程序只跑一次，对象在进程退出时由系统回收，不做逐项销毁，避免每个失败分支重复清理。
 *
 * 输出只用可打印 ASCII：INFO 行给出 EGL 与 GL 的厂商、版本与渲染器；失败行
 * FAIL step=<步骤> ... 写出步骤与错误码；末行 RESULT pass=<n> fail=<m>，pass 是通过的
 * 像素核对数（共 5 处），fail 是失败的像素核对与失败的步骤数。fail 不为 0 时退出码 1，
 * 用法错时退出码 2。
 */
#define EGL_NO_X11
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>

#define FB_SIZE 64          /* 离屏帧缓冲的边长（像素） */
#define PATH_MAX_LEN 512
#define COLOR_TOLERANCE 2   /* 8 位通道允许的误差：清色与常量色经过格式换算可能差 1 */

/* 清色为蓝，三角形为绿：两者各通道相差 255，读回时不会混淆。 */
static const unsigned char kClearRgba[4] = {0, 0, 255, 255};
static const unsigned char kTriangleRgba[4] = {0, 255, 0, 255};

static int g_pass;
static int g_fail;

/* 驱动给的字符串可能含非 ASCII 字符；输出前把它们换成 '?'，经 ssh 传回也不乱码。 */
static void PrintInfo(const char *Field, const char *Value)
{
    printf("INFO %s=", Field);
    if (!Value) {
        printf("(null)\n");
        return;
    }
    for (const char *p = Value; *p; p++) {
        unsigned char c = (unsigned char)*p;
        putchar(c >= 0x20 && c < 0x7f ? c : '?');
    }
    putchar('\n');
}

static void FailStep(const char *Step, const char *Field, unsigned long Value)
{
    printf("FAIL step=%s %s=0x%04lx\n", Step, Field, Value);
    g_fail++;
}

static void FailText(const char *Step, const char *Field, const char *Value)
{
    printf("FAIL step=%s %s=%s\n", Step, Field, Value ? Value : "(null)");
    g_fail++;
}

/* 从 lib 取入口，声明一个局部函数指针；取不到时写 FAIL 并跳到 out。 */
#define LOAD(lib, type, fn)                                                \
    type fn##_p = (type)dlsym((lib), #fn);                                 \
    if (!fn##_p) {                                                         \
        FailText("dlsym", #fn, "missing");                                 \
        goto out;                                                          \
    }

/* 读回 (X, Y) 处的一个像素与期望色比较；通过计入 pass，不符写出坐标与两组取值。 */
static void CheckPixel(const unsigned char *Pixels, int X, int Y, const unsigned char *Expect,
                       const char *Region)
{
    const unsigned char *px = Pixels + ((size_t)Y * FB_SIZE + (size_t)X) * 4;
    for (int i = 0; i < 4; i++) {
        int d = (int)px[i] - (int)Expect[i];
        if (d > COLOR_TOLERANCE || d < -COLOR_TOLERANCE) {
            printf("MISMATCH region=%s x=%d y=%d got=%u,%u,%u,%u expect=%u,%u,%u,%u\n", Region, X, Y,
                   px[0], px[1], px[2], px[3], Expect[0], Expect[1], Expect[2], Expect[3]);
            g_fail++;
            return;
        }
    }
    printf("PIXEL region=%s x=%d y=%d rgba=%u,%u,%u,%u ok\n", Region, X, Y, px[0], px[1], px[2], px[3]);
    g_pass++;
}

static const char kVertexShader[] =
    "attribute vec2 pos;\n"
    "void main() { gl_Position = vec4(pos, 0.0, 1.0); }\n";

static const char kFragmentShader[] =
    "precision mediump float;\n"
    "uniform vec4 color;\n"
    "void main() { gl_FragColor = color; }\n";

int main(int argc, char **argv)
{
    char path[PATH_MAX_LEN];
    static unsigned char pixels[FB_SIZE * FB_SIZE * 4];

    /* 标准输出不缓冲：驱动里断言失败时进程直接中止，缓冲里的行不会写出，
     * 中止前打印的 INFO 与 FAIL 行要留在日志里。 */
    setvbuf(stdout, NULL, _IONBF, 0);

    if (argc != 2) {
        printf("usage: glprobe-linux <gl-dir>   (directory holding libEGL.so.1 and libGLESv2.so.2)\n");
        return 2;
    }

    /* RTLD_GLOBAL：libGLESv2 的入口要与 libEGL 建的上下文共用同一份 libgallium。 */
    snprintf(path, sizeof(path), "%s/libEGL.so.1", argv[1]);
    void *egl = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
    if (!egl) {
        FailText("dlopen-egl", "dlerror", dlerror());
        goto out;
    }
    snprintf(path, sizeof(path), "%s/libGLESv2.so.2", argv[1]);
    void *gles = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
    if (!gles) {
        FailText("dlopen-gles", "dlerror", dlerror());
        goto out;
    }

    LOAD(egl, PFNEGLGETERRORPROC, eglGetError);
    LOAD(egl, PFNEGLQUERYSTRINGPROC, eglQueryString);
    LOAD(egl, PFNEGLGETPLATFORMDISPLAYPROC, eglGetPlatformDisplay);
    LOAD(egl, PFNEGLINITIALIZEPROC, eglInitialize);
    LOAD(egl, PFNEGLBINDAPIPROC, eglBindAPI);
    LOAD(egl, PFNEGLCHOOSECONFIGPROC, eglChooseConfig);
    LOAD(egl, PFNEGLCREATECONTEXTPROC, eglCreateContext);
    LOAD(egl, PFNEGLMAKECURRENTPROC, eglMakeCurrent);

    LOAD(gles, PFNGLGETSTRINGPROC, glGetString);
    LOAD(gles, PFNGLGETERRORPROC, glGetError);
    LOAD(gles, PFNGLGENTEXTURESPROC, glGenTextures);
    LOAD(gles, PFNGLBINDTEXTUREPROC, glBindTexture);
    LOAD(gles, PFNGLTEXIMAGE2DPROC, glTexImage2D);
    LOAD(gles, PFNGLTEXPARAMETERIPROC, glTexParameteri);
    LOAD(gles, PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers);
    LOAD(gles, PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer);
    LOAD(gles, PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D);
    LOAD(gles, PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus);
    LOAD(gles, PFNGLVIEWPORTPROC, glViewport);
    LOAD(gles, PFNGLCLEARCOLORPROC, glClearColor);
    LOAD(gles, PFNGLCLEARPROC, glClear);
    LOAD(gles, PFNGLCREATESHADERPROC, glCreateShader);
    LOAD(gles, PFNGLSHADERSOURCEPROC, glShaderSource);
    LOAD(gles, PFNGLCOMPILESHADERPROC, glCompileShader);
    LOAD(gles, PFNGLGETSHADERIVPROC, glGetShaderiv);
    LOAD(gles, PFNGLCREATEPROGRAMPROC, glCreateProgram);
    LOAD(gles, PFNGLATTACHSHADERPROC, glAttachShader);
    LOAD(gles, PFNGLBINDATTRIBLOCATIONPROC, glBindAttribLocation);
    LOAD(gles, PFNGLLINKPROGRAMPROC, glLinkProgram);
    LOAD(gles, PFNGLGETPROGRAMIVPROC, glGetProgramiv);
    LOAD(gles, PFNGLUSEPROGRAMPROC, glUseProgram);
    LOAD(gles, PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation);
    LOAD(gles, PFNGLUNIFORM4FPROC, glUniform4f);
    LOAD(gles, PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer);
    LOAD(gles, PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray);
    LOAD(gles, PFNGLDRAWARRAYSPROC, glDrawArrays);
    LOAD(gles, PFNGLFINISHPROC, glFinish);
    LOAD(gles, PFNGLREADPIXELSPROC, glReadPixels);

    /* 客户端扩展里应有 EGL_MESA_platform_surfaceless；只打印，判定交给下面的 eglGetPlatformDisplay。 */
    PrintInfo("egl_client_extensions", eglQueryString_p(EGL_NO_DISPLAY, EGL_EXTENSIONS));

    EGLDisplay dpy = eglGetPlatformDisplay_p(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    if (dpy == EGL_NO_DISPLAY) {
        FailStep("eglGetPlatformDisplay", "egl_error", (unsigned long)eglGetError_p());
        goto out;
    }
    EGLint major = 0, minor = 0;
    if (!eglInitialize_p(dpy, &major, &minor)) {
        FailStep("eglInitialize", "egl_error", (unsigned long)eglGetError_p());
        goto out;
    }
    PrintInfo("EGL_VENDOR", eglQueryString_p(dpy, EGL_VENDOR));
    PrintInfo("EGL_VERSION", eglQueryString_p(dpy, EGL_VERSION));

    const char *dpy_ext = eglQueryString_p(dpy, EGL_EXTENSIONS);
    if (!dpy_ext || !strstr(dpy_ext, "EGL_KHR_surfaceless_context")) {
        FailText("surfaceless-context", "extension", "missing");
        goto out;
    }

    if (!eglBindAPI_p(EGL_OPENGL_ES_API)) {
        FailStep("eglBindAPI", "egl_error", (unsigned long)eglGetError_p());
        goto out;
    }
    /* surfaceless 平台只有 pbuffer 配置；EGL_SURFACE_TYPE 缺省是 EGL_WINDOW_BIT，不写会选不到配置。 */
    const EGLint config_attribs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE,
    };
    EGLConfig config;
    EGLint config_count = 0;
    if (!eglChooseConfig_p(dpy, config_attribs, &config, 1, &config_count) || config_count < 1) {
        printf("FAIL step=eglChooseConfig egl_error=0x%04lx count=%d\n", (unsigned long)eglGetError_p(),
               (int)config_count);
        g_fail++;
        goto out;
    }
    const EGLint context_attribs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext ctx = eglCreateContext_p(dpy, config, EGL_NO_CONTEXT, context_attribs);
    if (ctx == EGL_NO_CONTEXT) {
        FailStep("eglCreateContext", "egl_error", (unsigned long)eglGetError_p());
        goto out;
    }
    if (!eglMakeCurrent_p(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
        FailStep("eglMakeCurrent", "egl_error", (unsigned long)eglGetError_p());
        goto out;
    }
    PrintInfo("GL_VENDOR", (const char *)glGetString_p(GL_VENDOR));
    PrintInfo("GL_RENDERER", (const char *)glGetString_p(GL_RENDERER));
    PrintInfo("GL_VERSION", (const char *)glGetString_p(GL_VERSION));

    /* 颜色附件用 RGBA8 纹理：OpenGL ES 2 核心规范保证它可作渲染目标，渲染缓冲的 RGBA8 要扩展。 */
    GLuint tex = 0, fbo = 0;
    glGenTextures_p(1, &tex);
    glBindTexture_p(GL_TEXTURE_2D, tex);
    glTexImage2D_p(GL_TEXTURE_2D, 0, GL_RGBA, FB_SIZE, FB_SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri_p(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri_p(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenFramebuffers_p(1, &fbo);
    glBindFramebuffer_p(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D_p(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    GLenum status = glCheckFramebufferStatus_p(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        FailStep("framebuffer", "status", (unsigned long)status);
        goto out;
    }

    GLuint vs = glCreateShader_p(GL_VERTEX_SHADER);
    GLuint fs = glCreateShader_p(GL_FRAGMENT_SHADER);
    const char *vs_src = kVertexShader;
    const char *fs_src = kFragmentShader;
    GLint ok = 0;
    glShaderSource_p(vs, 1, &vs_src, NULL);
    glCompileShader_p(vs);
    glGetShaderiv_p(vs, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        FailStep("compile-vertex-shader", "status", (unsigned long)ok);
        goto out;
    }
    glShaderSource_p(fs, 1, &fs_src, NULL);
    glCompileShader_p(fs);
    glGetShaderiv_p(fs, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        FailStep("compile-fragment-shader", "status", (unsigned long)ok);
        goto out;
    }
    GLuint prog = glCreateProgram_p();
    glAttachShader_p(prog, vs);
    glAttachShader_p(prog, fs);
    glBindAttribLocation_p(prog, 0, "pos");
    glLinkProgram_p(prog);
    glGetProgramiv_p(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        FailStep("link-program", "status", (unsigned long)ok);
        goto out;
    }

    glViewport_p(0, 0, FB_SIZE, FB_SIZE);
    glClearColor_p(kClearRgba[0] / 255.0f, kClearRgba[1] / 255.0f, kClearRgba[2] / 255.0f,
                   kClearRgba[3] / 255.0f);
    glClear_p(GL_COLOR_BUFFER_BIT);

    /* 三角形顶点（规范化设备坐标）：底边 y=-0.5，顶点 y=0.5，覆盖帧缓冲中央，四角留给清色。 */
    static const GLfloat kTriangle[] = {-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f};
    glUseProgram_p(prog);
    glUniform4f_p(glGetUniformLocation_p(prog, "color"), kTriangleRgba[0] / 255.0f,
                  kTriangleRgba[1] / 255.0f, kTriangleRgba[2] / 255.0f, kTriangleRgba[3] / 255.0f);
    glVertexAttribPointer_p(0, 2, GL_FLOAT, GL_FALSE, 0, kTriangle);
    glEnableVertexAttribArray_p(0);
    glDrawArrays_p(GL_TRIANGLES, 0, 3);
    glFinish_p();
    GLenum err = glGetError_p();
    if (err != GL_NO_ERROR) {
        FailStep("draw", "gl_error", (unsigned long)err);
        goto out;
    }

    glReadPixels_p(0, 0, FB_SIZE, FB_SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    err = glGetError_p();
    if (err != GL_NO_ERROR) {
        FailStep("glReadPixels", "gl_error", (unsigned long)err);
        goto out;
    }

    /* 清色区取三个角（三角形不覆盖角落）；三角形内取中心与中心偏下一点
     * （像素 y=24 处三角形横跨 x=20..44）。glReadPixels 的原点在左下角。 */
    CheckPixel(pixels, 2, 2, kClearRgba, "clear");
    CheckPixel(pixels, FB_SIZE - 3, FB_SIZE - 3, kClearRgba, "clear");
    CheckPixel(pixels, 2, FB_SIZE - 3, kClearRgba, "clear");
    CheckPixel(pixels, FB_SIZE / 2, FB_SIZE / 2, kTriangleRgba, "triangle");
    CheckPixel(pixels, FB_SIZE / 2, 24, kTriangleRgba, "triangle");

out:
    printf("RESULT pass=%d fail=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

/*
 * gpu-win/mesa/tests/vkgfx/vkgfx.c：零依赖的离屏 Vulkan 图形管线验证（为 PanVK WDDM 后端的 tiler /
 * fragment 路径与纹理路径做准备）。骨架与取证段取自 vkcompute.c（两个程序各自单文件是既定做法）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PROBE
 *
 * 流程（每步打印"时刻 步骤 ok 耗时"，失败打印 VkResult 与步骤名）：
 *   loader（LoadLibraryW vulkan-1.dll + vkGetInstanceProcAddr，不链 vulkan-1.lib）→ vkCreateInstance（apiVersion：
 *     加载器支持 1.3 时为 1.3，否则 1.1）
 *   → 选设备（deviceName 含 "Mali"，没有就第 0 个；-d 指定序号）→ 设备 apiVersion ≥ 1.1（着色器是 SPIR-V 1.3）
 *   → 第一个带 GRAPHICS 的队列族 → vkCreateDevice + 1 个队列（不启用任何扩展/特性；只用 Vulkan 1.0/1.1 核心：
 *     VkRenderPass + VkFramebuffer，不依赖 dynamic rendering，电脑与板上 PanVK 都能运行）
 *   → 格式核对：R8G8B8A8_UNORM（COLOR_ATTACHMENT|TRANSFER_SRC 必须，缺 → 退出码 6；SAMPLED_IMAGE|TRANSFER_DST
 *     缺 → 只有测试 5 FAIL）；深度格式 D32_SFLOAT，不行退 D16_UNORM（都没有 → 只有测试 4 FAIL）
 *   → 4 个 host-visible 缓冲（0 readback s*s*4、1 顶点 20×vec3、2 索引 18×uint16、3 纹理 staging 8×8；优先
 *     HOST_COHERENT，非 coherent 写后 flush）→ 3 个 device-local 图像（颜色 s×s、深度 s×s、纹理 8×8）+ view
 *   → 5 个着色器模块（*_spv.h 内嵌 uint32 数组，*.spvasm 手写汇编）→ 描述符布局（1 个 COMBINED_IMAGE_SAMPLER，
 *     只在测试 5 用）→ 3 个管线布局（无集合无 push / push vec4(FRAGMENT) / 纹理集合）→ sampler（NEAREST、
 *     CLAMP_TO_EDGE）→ 2 个 render pass（颜色；颜色+深度，external 依赖保证 render pass 写对随后的拷贝可见）
 *     + 2 个 framebuffer → 5 个图形管线（dynamic viewport/scissor；TRIANGLE_LIST；cull NONE；第 5 个是
 *     --tex-flat 用的 vert_vbo+frag_const 无集合管线）
 *   → descriptor pool/set → command pool + 6 个 command buffer + fence
 *   六项测试加第七项（每项独立 TEST <名> PASS/FAIL，一项失败继续下一项；提交 + fence + vkQueueWaitIdle 后读回；
 *   读回 = vkCmdCopyImageToBuffer 到 host 缓冲（非 coherent 时 invalidate），逐像素比对，容差 ±1/255，
 *   三角形边缘 1 像素带不判——像素中心距任一边 < 1 像素跳过，避开局左规则在边/共享对角线上的歧义）：
 *     1 clear       ：render pass loadOp CLEAR 到 (0.25,0.5,0.75,1)，无 draw → 全图 (64,128,191,255)
 *     2 triangle    ：vert_tri 用 gl_VertexIndex 内置三顶点 NDC (-1,-1) (1,-1) (-1,1)，frag_const 常量红；
 *                     期望按几何算（三条边函数 ≥ 0 = 内部）→ 内红 (255,0,0,255) 外清屏色
 *     3 vbo+ibo+push：顶点缓冲 4 顶点 + 索引缓冲 6 索引画右半矩形（NDC x ≥ 0），颜色来自 push constant vec4
 *                     (0.2,0.8,0.4,1)（frag_push 在片元读）→ 右半 (51,204,102,255)、左半清屏色
 *     4 depth       ：D32/D16 深度附件，depthTest LESS + depthWrite；先画近（z=0.3）绿三角再画远（z=0.7）蓝三角
 *                     （同覆盖区）→ 结果绿；出现蓝 = 深度测试没挡住后画的远三角
 *     5 texture     ：8×8 棋盘（格 (cx+cy) 偶 (255,128,0,255)、奇 (0,64,255,255)）staging →
 *                     vkCmdCopyBufferToImage → SHADER_READ_ONLY，frag_tex 用 combined image sampler 按
 *                     v_uv 采样铺满（全屏四边形两个三角形）→ 读回 = 棋盘（s 为 8 的倍数时期望逐像素精确）
 *     6 resubmit    ：测试 2 的 command buffer 不重录再提交一次（fence 复用）→ 再校验
 *     7 io16poly    ：顶点着色器写 f16vec4 输出（location 0），片元着色器把四个分量写进颜色，
 *                     分别用非实心多边形模式（VK_POLYGON_MODE_LINE）与写内存的顶点着色器
 *                    （存储缓冲的写）各画一次，触发驱动内部的两种几何着色器（多边形模式与
 *                     直通），读回逐像素比对四个分量 → TEST io16poly / io16store 两行。
 *                     设备不支持 fillModeNonSolid、vertexPipelineStoresAndAtomics 或
 *                     storageInputOutput16 时打 TEST ... SKIP 并写原因，不计入通过数。
 *     noattach-layers-256：没有附件的动态渲染通道开 256 层，渲染区域 16384×16384，顶点段写层号，片元段按层
 *                     对存储缓冲原子计数，期望每层 256；单独建一台逻辑设备，排在上面各项之后。设备缺 Vulkan 1.3
 *                     动态渲染、shaderOutputLayer、fragmentStoresAndAtomics 或层数、尺寸上限时打 SKIP。说明见
 *                     run_noattach_layers 之前的一段。--na <层数>x<边长>（可重复）把这一项换成给出的各组，
 *                     每组一行 TEST noattach-<层数>x<边长>，用于按层数与边长找出平铺器堆开始用满的一组。
 *     texoff-mirror（给了 --texoff-mirror 才运行，排在最后）：带常量偏移的采样在 MIRRORED_REPEAT、REPEAT、
 *                     CLAMP_TO_EDGE 下取到哪个纹素，与规范的算式比对；画面是一帧离屏渲染，左上角 40×48
 *                     像素是结果表。说明见 tm_create 之前的一段。
 *   页错误注入（给了 --pf 才运行，排在最后）：按测试 3 的管线再画一次，顶点取自一块只给这一笔用的缓冲，
 *                     录完命令、提交之前把它销毁并释放内存，顶点作业取到的地址已没有映射，MMU 在那里报页错误；命令缓冲由 PanVK 录，出错那一笔
 *                     作业的转储因此带子队列上下文与时间戳链。之后的设备丢失或 fence 超时按既有出口码返回，
 *                     不另判 FAIL；结论在内核日志里（见 run_pf_inject 之前的一段）。
 *   对象按相反顺序销毁。
 *
 * 测试 5 的根因：
 *   record_texture 无条件调用 vkCmdBindIndexBuffer。不绑索引缓冲就 DrawIndexed 违反
 *   VUID-vkCmdDrawIndexed-None-07312，PanVK 的命令缓冲初始 ib.index_size=0 → index_type NONE →
 *   按非索引画顶点 0..5，PC 的两家驱动会掩盖这个未定义行为。
 * 测试 5 的定位开关（都只影响测试 5，缺省行为不变；用于在板上分别核对各条路径）：
 *   --tex-ib           no-op，保留为矩阵脚本兼容。
 *   --tex-firstindex0  四边形索引另放一段（g_idx[12..17]），bind offset 24 + firstIndex=0（排除 firstIndex 取址）
 *   --tex-nonindexed   顶点缓冲末尾追加 6 个显式顶点（g_vtx[14..19]），vkCmdDraw 画四边形（排除索引路径）
 *   --tex-inset        四边形缩到 ±0.98（排除裁剪边界；校验期望同步用内缩几何，格边界 0.15 texel 带不判）
 *   --tex-flat         片元换 frag_const 常量红、管线不带描述符集（分离"采样/描述符"与"几何"）
 *   --tex-noupload     跳过 staging→image 拷贝与屏障（分离上传路径；四边形内部只判"≠清屏色"）
 *   --tex-split        先只画三角形 (10,11,12)、再只画 (10,12,13)，两次提交各自判定（TEST texture-tri1/-tri2
 *                      两行，全过时 RESULT pass=7；此开关自带索引缓冲绑定，否则它自身无法工作）
 *   --loop <秒>        只提交、不核对的持续负载：录一次测试 2 的命令缓冲，之后反复提交它直到时间用完，不读回、不逐像素核对
 *                      （核对在 CPU 上做，窗口落在核对里时 GPU 一行活都不做）；每 --loop-every 次（缺省 10）打一行
 *                      LOOP submits=<累计> elapsed_ms=<n> per_s=<n> last_ms=<n>，末行 LOOP done。只跑这一项，不与
 *                      --pf、--texoff-mirror、--na 同用；RESULT 的 pass 与 fail 都是 0。说明见 run_loop 之前的一段。
 *
 * 用法：vkgfx [-d <设备序号>] [-t <超时 ms>] [-s <边长，16..2048 且为 8 的倍数，缺省 64>] [-v] [-q] [-x]
 *             [--validate] [--tex-ib] [--tex-firstindex0] [--tex-nonindexed] [--tex-inset] [--tex-flat] [--tex-noupload]
 *             [--tex-split] [--texoff-mirror] [--loop <seconds> [--loop-every <n>]] [--pf]
 *   -q：不启用 VK_EXT_debug_utils（缺省启用：驱动与 loader 的 WARN/ERROR 打成 "VK_DEBUG ..." 行；-v 再加 INFO）。
 *   -x：测试 1 读回后在主机上故意翻转一个像素的一个字节，用来验证校验与退出码（应 FAIL、退出码 1）。
 *   --validate（电脑上自测用，需要 Vulkan SDK）：vkCreateInstance 时启用 VK_LAYER_KHRONOS_validation
 *     （缺层打印一行退出 3，避免"没装层却报 PASS"）；messenger 消息按 severity 逐条打 "VALIDATION <severity> <id>:
 *     <message 前 200 字符>"，结束打 "VALIDATION errors=N warnings=M perf=K"，errors>0 退出 7；隐含 VK_EXT_debug_utils（即使有 -q）。
 * 退出码：0 = 全部正确；1 = 校验不符；2 = vulkan-1.dll 加载失败；3 = vkCreateInstance 失败（或 --validate 缺层 / 缺
 *         VK_EXT_debug_utils）；4 = 某步 Vulkan 调用失败（含 VK_ERROR_DEVICE_LOST）；5 = TIMEOUT（fence 超时，直接
 *         TerminateProcess 不做清理，让内核驱动走进程退出清理）；6 = 没有合适的设备 / 关键格式缺失；7 = --validate
 *         下层报过 error；10 = abort()；11 = UCRT 参数校验失败（先打印
 *         INVALID_PARAMETER 段；--test-invalid-param 自测）；64 = 用法错误；0xC0000005 等 = 崩溃（先打印 CRASH 段；
 *         0xC0000409 = fail-fast，没有 CRASH 段）。
 * 最后一行：RESULT pass=<p> fail=<f> exit=<码> device="<名字>"。
 *
 * 编译：mesa/tests/build-tests.ps1 -Arch x64|x86|arm64（clang-cl /W4 /WX，混合 CRT，只依赖系统 DLL）。
 * 着色器：tests\vkgfx 目录下的 *.spvasm 手写汇编（Vulkan SDK 的 spirv-as/spirv-val），tests/tools/spv2h.py
 * 生成 *_spv.h（各 .spvasm 文件头有命令）。
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_NO_PROTOTYPES
#include <windows.h>
#include "probe_umd_id.h"

#include <io.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

#include "vert_tri_spv.h"
#include "vert_vbo_spv.h"
#include "frag_const_spv.h"
#include "frag_push_spv.h"
#include "frag_tex_spv.h"
#include "vert_f16_spv.h"
#include "vert_f16_store_spv.h"
#include "frag_f16_spv.h"
#include "frag_texoff_spv.h"
#include "vert_layer_spv.h"
#include "frag_layer_count_spv.h"

#define VKGFX_VERSION "1.5 (gpu-win, noattach --na)"
#define TEX_DIM 8u                /* 棋盘纹理边长 */
#define MAX_REPORT 8              /* 每个测试最多打印几处不符 */
#define VALIDATION_LAYER "VK_LAYER_KHRONOS_validation"

enum {
   EXIT_PASS = 0,
   EXIT_MISMATCH = 1,
   EXIT_NO_LOADER = 2,
   EXIT_INSTANCE = 3,
   EXIT_VK_ERROR = 4,
   EXIT_TIMEOUT = 5,
   EXIT_NO_DEVICE = 6,
   EXIT_VALIDATION = 7,
   EXIT_ABORT = 10,
   EXIT_INVALID_PARAM = 11,
   EXIT_USAGE = 64,
};

/* ------------------------------------------------------------------------------------------------------------------
 * 崩溃取证（与 vkmini.c / vkcompute.c 相同的一段，几个程序各自单文件，故重复）
 * ------------------------------------------------------------------------------------------------------------------ */
static const char *volatile g_step = "startup";

#if defined(_M_ARM64)
#define CTX_PC(c) ((c).Pc)
#elif defined(_M_X64)
#define CTX_PC(c) ((c).Rip)
#elif !defined(_M_IX86)
#error "vkgfx: only x64, x86 and ARM64 are supported"
#endif

static void
print_code_addr(const char *label, DWORD64 addr)
{
   HMODULE mod = NULL;
   char path[MAX_PATH];
   if (addr != 0 &&
       GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCSTR)(uintptr_t)addr, &mod) &&
       mod != NULL && GetModuleFileNameA(mod, path, (DWORD)sizeof(path)) != 0) {
      const char *base = strrchr(path, '\\');
      fprintf(stderr, "  %-4s 0x%016llx  %s+0x%llx\n", label, (unsigned long long)addr, base ? base + 1 : path,
              (unsigned long long)(addr - (DWORD64)(uintptr_t)mod));
   } else {
      fprintf(stderr, "  %-4s 0x%016llx\n", label, (unsigned long long)addr);
   }
}

static LONG WINAPI
crash_filter(EXCEPTION_POINTERS *ep)
{
   const EXCEPTION_RECORD *er = ep->ExceptionRecord;
#if !defined(_M_IX86)
   CONTEXT ctx = *ep->ContextRecord;
#endif

   fflush(stdout);
   fprintf(stderr, "\nCRASH: exception 0x%08lx during step '%s'\n", er->ExceptionCode, g_step);
   if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
      const ULONG_PTR kind = er->ExceptionInformation[0];
      fprintf(stderr, "  %s of address 0x%llx\n", kind == 0 ? "read" : kind == 1 ? "write" : "execute",
              (unsigned long long)er->ExceptionInformation[1]);
   }
   print_code_addr("pc", (DWORD64)(uintptr_t)er->ExceptionAddress);
   /* x86 没有 64 位展开接口。只保留异常地址，不把过滤器当前栈误报成崩溃栈。 */
#if !defined(_M_IX86)
   /* 用 .pdata 回溯（x64 与 ARM64 都有 RtlLookupFunctionEntry/RtlVirtualUnwind）；第 0 帧没有展开信息时按叶函数处理 */
   for (int i = 0; i < 24; i++) {
      const DWORD64 pc = CTX_PC(ctx);
      DWORD64 image_base = 0;
      PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(pc, &image_base, NULL);
      if (fn != NULL) {
         PVOID handler_data = NULL;
         DWORD64 establisher = 0;
         RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, pc, fn, &ctx, &handler_data, &establisher, NULL);
      } else if (i == 0) {
#if defined(_M_ARM64)
         ctx.Pc = ctx.Lr;
#else
         ctx.Rip = *(DWORD64 *)(uintptr_t)ctx.Rsp;
         ctx.Rsp += 8;
#endif
      } else {
         break;
      }
      if (CTX_PC(ctx) == 0 || CTX_PC(ctx) == pc)
         break;
      char label[8];
      snprintf(label, sizeof(label), "#%d", i + 1);
      print_code_addr(label, CTX_PC(ctx));
   }
#endif
   fprintf(stderr, "RESULT pass=? fail=? exit=crash\n");
   fflush(stderr);
   return EXCEPTION_EXECUTE_HANDLER;
}

static void
on_abort(int sig)
{
   (void)sig;
   fflush(stdout);
   fprintf(stderr, "\nABORT: abort() during step '%s' (Mesa assert / unreachable?)\nRESULT pass=? fail=? exit=%d\n",
           g_step, EXIT_ABORT);
   fflush(stderr);
   _exit(EXIT_ABORT);
}

/* UCRT 参数校验失败：缺省处理是 _invoke_watson → __fastfail，进程以 0xC0000409 结束，不进 SEH，上面的
 * crash_filter 拿不到。exe 与 ICD 共用 ucrtbase.dll（混合 CRT），这里装的全局处理函数对 vulkan_panfrost.dll
 * 里的调用同样生效。打印步骤 + "模块+偏移"栈，然后以退出码 11 结束：不返回——返回的话 CRT 函数会带
 * EBADF/EINVAL 继续执行，驱动状态不可预期。release UCRT 传进来的 expr/func/file 都是 NULL。 */
static void __cdecl
on_invalid_parameter(const wchar_t *expr, const wchar_t *func, const wchar_t *file, unsigned int line, uintptr_t reserved)
{
   void *frames[32];
   (void)reserved;
   fflush(stdout);
   fprintf(stderr,
           "\nINVALID_PARAMETER during step '%s' (UCRT parameter validation: e.g. a non-CRT fd passed to _dup/_close/_read;"
           " without this handler the process ends with 0xC0000409 and no CRASH block)\n",
           g_step);
   if (expr != NULL || func != NULL || file != NULL)
      fprintf(stderr, "  expr '%ls' func '%ls' file '%ls' line %u\n", expr ? expr : L"", func ? func : L"",
              file ? file : L"", line);
   const USHORT n = RtlCaptureStackBackTrace(0, 32, frames, NULL);
   for (USHORT i = 0; i < n; i++) {
      char label[8];
      snprintf(label, sizeof(label), "#%u", (unsigned)i);
      print_code_addr(label, (DWORD64)(uintptr_t)frames[i]);
   }
   /* x86 使用上面的 RtlCaptureStackBackTrace；它没有 64 位展开接口。 */
#if !defined(_M_IX86)
   /* 板上 ARM64 实测（vkcompute 同款）：RtlCaptureStackBackTrace 在 ucrtbase 里两帧就停，到不了调用者模块；
    * 再用 .pdata 逐帧展开补一份，标 u1、u2… */
   CONTEXT ctx;
   RtlCaptureContext(&ctx);
   for (int i = 0; i < 32; i++) {
      const DWORD64 pc = CTX_PC(ctx);
      DWORD64 image_base = 0;
      PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(pc, &image_base, NULL);
      if (fn == NULL)
         break;
      PVOID handler_data = NULL;
      DWORD64 establisher = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, pc, fn, &ctx, &handler_data, &establisher, NULL);
      if (CTX_PC(ctx) == 0 || CTX_PC(ctx) == pc)
         break;
      char label[8];
      snprintf(label, sizeof(label), "u%d", i + 1);
      print_code_addr(label, CTX_PC(ctx));
   }
#endif
   fprintf(stderr, "RESULT pass=? fail=? exit=%d\n", EXIT_INVALID_PARAM);
   fflush(stderr);
   TerminateProcess(GetCurrentProcess(), EXIT_INVALID_PARAM);
}

/* --test-invalid-param：拿 W1 风格的 fd 编号（0x10000，不在 CRT 句柄表里）调 _dup，验证上面这段 */
static volatile int g_bad_fd = 0x10000;

static __declspec(noinline) void
test_invalid_param(void)
{
   const int r = _dup(g_bad_fd);
   fprintf(stderr, "_dup(0x%x) returned %d: invalid parameter handler did not stop the process\n", g_bad_fd, r);
}

static void
install_crash_handlers(void)
{
   SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
   SetUnhandledExceptionFilter(crash_filter);
   _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
   signal(SIGABRT, on_abort);
   _set_invalid_parameter_handler(on_invalid_parameter);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 计时、步骤、结果码
 * ------------------------------------------------------------------------------------------------------------------ */
static LARGE_INTEGER g_qpf, g_qpc0;
static double g_step_t0;
static int g_steps_quiet; /* --loop：每次提交的步骤时间行不打（LOOP 进度行已带每次提交的耗时） */

static double
now_ms(void)
{
   LARGE_INTEGER c;
   QueryPerformanceCounter(&c);
   return (double)(c.QuadPart - g_qpc0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
}

static void
step_begin(const char *name)
{
   g_step = name;
   g_step_t0 = now_ms();
   if (g_steps_quiet)
      return;
   printf("[%10.3f ms] %-34s", g_step_t0, name);
   fflush(stdout);
}

static double
step_ok(void)
{
   const double dt = now_ms() - g_step_t0;
   if (g_steps_quiet)
      return dt;
   printf(" ok  %9.3f ms\n", dt);
   fflush(stdout);
   return dt;
}

static const char *
vk_result_str(VkResult r)
{
   switch (r) {
#define R(x) case x: return #x;
   R(VK_SUCCESS) R(VK_NOT_READY) R(VK_TIMEOUT) R(VK_EVENT_SET) R(VK_EVENT_RESET) R(VK_INCOMPLETE)
   R(VK_ERROR_OUT_OF_HOST_MEMORY) R(VK_ERROR_OUT_OF_DEVICE_MEMORY) R(VK_ERROR_INITIALIZATION_FAILED)
   R(VK_ERROR_DEVICE_LOST) R(VK_ERROR_MEMORY_MAP_FAILED) R(VK_ERROR_LAYER_NOT_PRESENT)
   R(VK_ERROR_EXTENSION_NOT_PRESENT) R(VK_ERROR_FEATURE_NOT_PRESENT) R(VK_ERROR_INCOMPATIBLE_DRIVER)
   R(VK_ERROR_TOO_MANY_OBJECTS) R(VK_ERROR_FORMAT_NOT_SUPPORTED) R(VK_ERROR_FRAGMENTED_POOL) R(VK_ERROR_UNKNOWN)
   R(VK_ERROR_OUT_OF_POOL_MEMORY) R(VK_ERROR_INVALID_EXTERNAL_HANDLE) R(VK_ERROR_FRAGMENTATION)
   R(VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS) R(VK_PIPELINE_COMPILE_REQUIRED) R(VK_ERROR_INVALID_SHADER_NV)
#undef R
   default: return "VK_RESULT_?";
   }
}

/* ------------------------------------------------------------------------------------------------------------------
 * Vulkan 函数指针
 * ------------------------------------------------------------------------------------------------------------------ */
#define GLOBAL_FUNCS(X) X(vkEnumerateInstanceVersion) X(vkEnumerateInstanceLayerProperties) X(vkEnumerateInstanceExtensionProperties) X(vkCreateInstance)

#define INSTANCE_FUNCS(X)                                                                                          \
   X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties)                             \
   X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceMemoryProperties)                              \
   X(vkGetPhysicalDeviceFormatProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr)          \
   X(vkGetPhysicalDeviceFeatures) X(vkGetPhysicalDeviceFeatures2)

#define DEVICE_FUNCS(X)                                                                                            \
   X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueWaitIdle)                                   \
   X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory)       \
   X(vkBindBufferMemory) X(vkMapMemory) X(vkUnmapMemory) X(vkFlushMappedMemoryRanges)                              \
   X(vkInvalidateMappedMemoryRanges) X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements)            \
   X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateShaderModule) X(vkDestroyShaderModule)\
   X(vkCreateSampler) X(vkDestroySampler) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout)           \
   X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline)          \
   X(vkCreateRenderPass) X(vkDestroyRenderPass) X(vkCreateFramebuffer) X(vkDestroyFramebuffer)                     \
   X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets)      \
   X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer)              \
   X(vkEndCommandBuffer) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdBindVertexBuffers)                 \
   X(vkCmdBindIndexBuffer) X(vkCmdPushConstants) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw)               \
   X(vkCmdDrawIndexed) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdPipelineBarrier)                       \
   X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer) X(vkCreateFence) X(vkDestroyFence) X(vkResetFences)         \
   X(vkWaitForFences) X(vkGetFenceStatus) X(vkQueueSubmit)

#define DECLARE_PFN(name) static PFN_##name name;
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
GLOBAL_FUNCS(DECLARE_PFN)
INSTANCE_FUNCS(DECLARE_PFN)
DEVICE_FUNCS(DECLARE_PFN)
#undef DECLARE_PFN
static PFN_vkCreateDebugUtilsMessengerEXT vkCreateDebugUtilsMessengerEXT; /* 启用 VK_EXT_debug_utils 时才有 */
static PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT;

/* VK_EXT_debug_utils 回调：Mesa debugoptimized 构建（MESA_DEBUG=0）里 vk_errorf 的原因说明只送给应用注册的
 * messenger；打印成 "VK_DEBUG ..." 行（stdout，与步骤同序）。
 * --validate：改打 "VALIDATION <severity> <messageIdName>: <message 前 200 字符>" 并按 severity 计数，汇总行在 finish()。 */
static uint32_t g_api_instance = VK_API_VERSION_1_1; /* vkCreateInstance 用的 apiVersion */
static int g_validate; /* --validate：启用 VK_LAYER_KHRONOS_validation 并按 severity 计数 */
static unsigned g_val_errors, g_val_warnings, g_val_perf;

static VKAPI_ATTR VkBool32 VKAPI_CALL
debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT types,
         const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
   (void)user;
   if (g_validate) {
      const int perf = (types & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT) != 0;
      const char *s = perf ? "PERF" : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT   ? "ERROR"
                      : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ? "WARNING" : "INFO";
      g_val_errors += sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
      g_val_warnings += sev == VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT; /* severity 单 bit */
      g_val_perf += perf;
      printf("\nVALIDATION %s %s: %.200s\n", s, data && data->pMessageIdName ? data->pMessageIdName : "-",
             data && data->pMessage ? data->pMessage : "");
      fflush(stdout);
      return VK_FALSE;
   }
   const char *s = sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT     ? "ERROR"
                   : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ? "WARN"
                                                                            : "INFO";
   printf("\nVK_DEBUG %s [%s] %s\n", s, data && data->pMessageIdName ? data->pMessageIdName : "-",
          data && data->pMessage ? data->pMessage : "");
   fflush(stdout);
   return VK_FALSE;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 全局对象（失败时 cleanup() 按相反顺序销毁非空句柄）
 * ------------------------------------------------------------------------------------------------------------------ */
static struct {
   HMODULE lib;
   VkInstance inst;
   VkDebugUtilsMessengerEXT messenger;
   VkPhysicalDevice pd;
   char dev_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
   VkDevice dev;
   VkQueue queue;
   VkFormat depth_fmt;     /* VK_FORMAT_UNDEFINED = 没有可用的深度附件格式（测试 4 FAIL） */
   int have_tex;           /* R8G8B8A8_UNORM 有 SAMPLED_IMAGE|TRANSFER_DST（否则测试 5 FAIL） */
   int have_io16;          /* storageInputOutput16（测试 7 的 16 位 varying，没有时 SKIP） */
   int have_line_poly;     /* fillModeNonSolid（测试 7 的非实心多边形模式那一笔） */
   int have_vs_store;      /* vertexPipelineStoresAndAtomics（测试 7 的写内存顶点着色器那一笔） */
   VkBuffer buf[5];        /* 0 readback，1 顶点，2 索引，3 纹理 staging，4 顶点着色器写的存储缓冲 */
   VkDeviceMemory mem[5];
   void *map[5];
   int coherent[5];        /* 各缓冲内存是否 HOST_COHERENT */
   VkImage img[4];         /* 0 颜色 s×s，1 深度 s×s（可能没有），2 纹理 8×8，3 texoff-mirror 项的 4×1 纹理 */
   VkDeviceMemory imem[4];
   VkImageView view[4];
   /* 最后三个是测试 7 的：写 f16vec4 的两份顶点着色器与读 f16vec4 的片元着色器 */
   VkShaderModule sh[8];   /* vert_tri, vert_vbo, frag_const, frag_push, frag_tex,
                              vert_f16, vert_f16_store, frag_f16 */
   VkDescriptorSetLayout dsl;
   VkDescriptorSetLayout dsl_store; /* 测试 7 写内存的顶点着色器：set 0 binding 0 的存储缓冲 */
   /* 3 是测试 7 写内存的顶点着色器用的（一个存储缓冲集合） */
   VkPipelineLayout layout[4]; /* 0 无集合无 push，1 push vec4(FRAGMENT)，2 纹理集合，
                                  3 测试 7 的存储缓冲 */
   VkSampler sampler;
   VkRenderPass rp[2];     /* 0 颜色，1 颜色+深度 */
   VkFramebuffer fb[2];
   /* 5 与 6 是测试 7 的两条管线：非实心多边形模式、写内存的顶点着色器 */
   VkPipeline pipe[7];     /* 0 tri，1 vbo+push，2 depth，3 tex，4 tex-flat（--tex-flat：无集合布局），
                              5 测试 7 非实心多边形模式，6 测试 7 写内存的顶点着色器 */
   VkDescriptorPool dpool;
   VkDescriptorSet set;
   VkDescriptorPool dpool_store; /* 测试 7 的存储缓冲集合 */
   VkDescriptorSet set_store;
   VkCommandPool cpool;
   /* 6 与 7 是测试 7 的两笔绘制，8 是 --pf 的注入绘制 */
   VkCommandBuffer cmd[9]; /* 0 clear，1 triangle（测试 6 复用），2 vbo+push，3 depth，4 texture，
                              5 texture 三角 2（--tex-split），6 io16poly，7 io16store，8 --pf 注入 */
   VkFence fence;
   uint32_t s;             /* 画布边长 */
   uint64_t timeout_ns;
   int verbose;
   int inject;             /* -x */
   int quiet;              /* -q：不启用 VK_EXT_debug_utils */
   int pass, fail;
   /* 测试 5 的定位开关（缺省全 0，即缺省路径） */
   int tex_ib;             /* --tex-ib：no-op（索引缓冲缺省即绑），只在开关回显里出现 */
   int tex_firstindex0;    /* --tex-firstindex0：索引缓冲 bind offset 24 + firstIndex=0 */
   int tex_nonindexed;     /* --tex-nonindexed：追加 6 顶点 vkCmdDraw */
   int tex_inset;          /* --tex-inset：四边形缩到 ±0.98 */
   int tex_flat;           /* --tex-flat：frag_const 常量红、无描述符集 */
   int tex_noupload;       /* --tex-noupload：跳过拷贝与屏障 */
   int tex_split;          /* --tex-split：两个三角形分两次提交 */
   int tex_phase;          /* 校验用：0 不拆，1/2 当前判第几个三角形 */
   /* texoff-mirror 项（--texoff-mirror 才建）：4×1 纹理、三种寻址方式的采样器与集合、每个偏移一条管线 */
   int texoff;
   VkShaderModule tm_fs;
   VkSampler tm_sampler[3];
   VkDescriptorPool tm_dpool;
   VkDescriptorSet tm_set[3];
   VkPipeline tm_pipe[16];
   VkCommandBuffer tm_cmd;
   int pf;                 /* --pf：页错误注入（最后一项，见 run_pf_inject） */
   /* --loop：只提交、不核对的持续负载（见 run_loop） */
   int loop;               /* 给了 --loop */
   uint32_t loop_seconds;  /* --loop 的时长（秒） */
   uint32_t loop_every;    /* --loop-every：每多少次提交打一行进度，0 = 没给（缺省 10） */
} g;

static void
cleanup(void)
{
   g_step = "cleanup";
   if (g.dev != VK_NULL_HANDLE) {
      if (vkDeviceWaitIdle != NULL)
         (void)vkDeviceWaitIdle(g.dev); /* DEVICE_LOST 时也要能往下销毁（规范允许） */
      if (g.fence != VK_NULL_HANDLE)
         vkDestroyFence(g.dev, g.fence, NULL);
      if (g.cpool != VK_NULL_HANDLE)
         vkDestroyCommandPool(g.dev, g.cpool, NULL); /* 连带释放 command buffer */
      if (g.dpool != VK_NULL_HANDLE)
         vkDestroyDescriptorPool(g.dev, g.dpool, NULL); /* 连带释放 descriptor set */
      if (g.dpool_store != VK_NULL_HANDLE)
         vkDestroyDescriptorPool(g.dev, g.dpool_store, NULL); /* 连带释放测试 7 的集合 */
      /* texoff-mirror 项的对象：没给 --texoff-mirror 时都是空句柄 */
      if (g.tm_dpool != VK_NULL_HANDLE)
         vkDestroyDescriptorPool(g.dev, g.tm_dpool, NULL);
      for (int i = 15; i >= 0; i--)
         if (g.tm_pipe[i] != VK_NULL_HANDLE)
            vkDestroyPipeline(g.dev, g.tm_pipe[i], NULL);
      for (int i = 2; i >= 0; i--)
         if (g.tm_sampler[i] != VK_NULL_HANDLE)
            vkDestroySampler(g.dev, g.tm_sampler[i], NULL);
      if (g.tm_fs != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, g.tm_fs, NULL);
      g.tm_dpool = VK_NULL_HANDLE;
      memset(g.tm_pipe, 0, sizeof(g.tm_pipe));
      memset(g.tm_sampler, 0, sizeof(g.tm_sampler));
      g.tm_fs = VK_NULL_HANDLE;
      for (int i = 6; i >= 0; i--) {
         if (g.pipe[i] != VK_NULL_HANDLE)
            vkDestroyPipeline(g.dev, g.pipe[i], NULL);
         g.pipe[i] = VK_NULL_HANDLE;
      }
      for (int i = 3; i >= 0; i--) {
         if (g.layout[i] != VK_NULL_HANDLE)
            vkDestroyPipelineLayout(g.dev, g.layout[i], NULL);
         g.layout[i] = VK_NULL_HANDLE;
      }
      if (g.dsl != VK_NULL_HANDLE)
         vkDestroyDescriptorSetLayout(g.dev, g.dsl, NULL);
      if (g.dsl_store != VK_NULL_HANDLE)
         vkDestroyDescriptorSetLayout(g.dev, g.dsl_store, NULL);
      if (g.sampler != VK_NULL_HANDLE)
         vkDestroySampler(g.dev, g.sampler, NULL);
      for (int i = 1; i >= 0; i--) {
         if (g.fb[i] != VK_NULL_HANDLE)
            vkDestroyFramebuffer(g.dev, g.fb[i], NULL);
         if (g.rp[i] != VK_NULL_HANDLE)
            vkDestroyRenderPass(g.dev, g.rp[i], NULL);
         g.fb[i] = VK_NULL_HANDLE;
         g.rp[i] = VK_NULL_HANDLE;
      }
      for (int i = 7; i >= 0; i--) {
         if (g.sh[i] != VK_NULL_HANDLE)
            vkDestroyShaderModule(g.dev, g.sh[i], NULL);
         g.sh[i] = VK_NULL_HANDLE;
      }
      for (int i = 3; i >= 0; i--) {
         if (g.view[i] != VK_NULL_HANDLE)
            vkDestroyImageView(g.dev, g.view[i], NULL);
         if (g.img[i] != VK_NULL_HANDLE)
            vkDestroyImage(g.dev, g.img[i], NULL);
         if (g.imem[i] != VK_NULL_HANDLE)
            vkFreeMemory(g.dev, g.imem[i], NULL);
         g.view[i] = VK_NULL_HANDLE;
         g.img[i] = VK_NULL_HANDLE;
         g.imem[i] = VK_NULL_HANDLE;
      }
      for (int i = 4; i >= 0; i--) {
         if (g.map[i] != NULL)
            vkUnmapMemory(g.dev, g.mem[i]);
         if (g.buf[i] != VK_NULL_HANDLE)
            vkDestroyBuffer(g.dev, g.buf[i], NULL);
         if (g.mem[i] != VK_NULL_HANDLE)
            vkFreeMemory(g.dev, g.mem[i], NULL);
         g.map[i] = NULL;
         g.buf[i] = VK_NULL_HANDLE;
         g.mem[i] = VK_NULL_HANDLE;
      }
      vkDestroyDevice(g.dev, NULL);
   }
   g.fence = VK_NULL_HANDLE;
   g.cpool = VK_NULL_HANDLE;
   g.dpool = VK_NULL_HANDLE;
   g.set = VK_NULL_HANDLE;
   g.dpool_store = VK_NULL_HANDLE;
   g.set_store = VK_NULL_HANDLE;
   g.sampler = VK_NULL_HANDLE;
   g.dsl = VK_NULL_HANDLE;
   g.dsl_store = VK_NULL_HANDLE;
   g.queue = VK_NULL_HANDLE;
   g.dev = VK_NULL_HANDLE;
   if (g.messenger != VK_NULL_HANDLE)
      vkDestroyDebugUtilsMessengerEXT(g.inst, g.messenger, NULL);
   g.messenger = VK_NULL_HANDLE;
   if (g.inst != VK_NULL_HANDLE) {
      probe_umd_report("vk");
      vkDestroyInstance(g.inst, NULL);
   }
   g.inst = VK_NULL_HANDLE; /* 再调一次 cleanup 什么也不做 */
}

static int
finish(int code)
{
   if (g_validate) {
      printf("VALIDATION errors=%u warnings=%u perf=%u\n", g_val_errors, g_val_warnings, g_val_perf);
      if (g_val_errors > 0 && code == EXIT_PASS)
         code = EXIT_VALIDATION; /* 测试全过但层报过 error：非 0 */
   }
   printf("RESULT pass=%d fail=%d exit=%d device=\"%s\"\n", g.pass, g.fail, code, g.dev_name);
   fflush(stdout);
   return code;
}

/* 某步 Vulkan 调用失败：打印、清理、退出 */
static void
fail_vk(const char *call, VkResult r)
{
   printf(" FAILED\n");
   printf("ERROR: %s -> %s (%d) in step '%s'%s\n", call, vk_result_str(r), (int)r, g_step,
          r == VK_ERROR_DEVICE_LOST ? "  [GPU fault / job timeout / engine reset: check the rk3588gpu driver log]"
                                    : "");
   fflush(stdout);
   const int code = strcmp(g_step, "vkCreateInstance") == 0 ? EXIT_INSTANCE : EXIT_VK_ERROR;
   cleanup();
   exit(finish(code));
}

static void
fail_other(int code, const char *msg)
{
   printf(" FAILED\n");
   printf("ERROR: %s (step '%s')\n", msg, g_step);
   fflush(stdout);
   cleanup();
   exit(finish(code));
}

#define VK_TRY(call)                                                                                               \
   do {                                                                                                            \
      const VkResult r_ = (call);                                                                                  \
      if (r_ != VK_SUCCESS)                                                                                        \
         fail_vk(#call, r_);                                                                                       \
   } while (0)

/* ------------------------------------------------------------------------------------------------------------------
 * 资源创建与内存辅助
 * ------------------------------------------------------------------------------------------------------------------ */
/* 同时满足 must 的内存类型里，优先再满足 want，找不到退到只要 must；都没有返回 UINT32_MAX */
static uint32_t
find_memtype(const VkMemoryRequirements *req, VkMemoryPropertyFlags must, VkMemoryPropertyFlags want)
{
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   for (int pass = 0; pass < 2; pass++) {
      const VkMemoryPropertyFlags need = pass == 0 ? (must | want) : must;
      for (uint32_t t = 0; t < mp.memoryTypeCount; t++)
         if ((req->memoryTypeBits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & need) == need)
            return t;
   }
   return UINT32_MAX;
}

/* idx：0 readback（TRANSFER_DST），1 顶点（VERTEX），2 索引（INDEX），3 纹理 staging（TRANSFER_SRC）。
 * 全部 host-visible：优先 HOST_COHERENT，非 coherent 由调用方 flush/invalidate。 */
static void
make_buffer(int idx, VkDeviceSize bytes, VkBufferUsageFlags usage)
{
   VkBufferCreateInfo bci;
   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = bytes;
   bci.usage = usage;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   VK_TRY(vkCreateBuffer(g.dev, &bci, NULL, &g.buf[idx]));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(g.dev, g.buf[idx], &req);
   const uint32_t t = find_memtype(&req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (t == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no HOST_VISIBLE memory type for the buffers");
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   g.coherent[idx] = (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &g.mem[idx]));
   VK_TRY(vkBindBufferMemory(g.dev, g.buf[idx], g.mem[idx], 0));
   VK_TRY(vkMapMemory(g.dev, g.mem[idx], 0, VK_WHOLE_SIZE, 0, &g.map[idx]));
}

/* idx：0 颜色 s×s，1 深度 s×s，2 纹理 8×8，3 texoff-mirror 项的 4×1 纹理。device-local 优先。附带头一个 view。 */
static void
make_image(int idx, VkFormat fmt, uint32_t w, uint32_t h, VkImageUsageFlags usage, VkImageAspectFlags aspect)
{
   VkImageCreateInfo ici;
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
   ici.imageType = VK_IMAGE_TYPE_2D;
   ici.format = fmt;
   ici.extent.width = w;
   ici.extent.height = h;
   ici.extent.depth = 1;
   ici.mipLevels = 1;
   ici.arrayLayers = 1;
   ici.samples = VK_SAMPLE_COUNT_1_BIT;
   ici.tiling = VK_IMAGE_TILING_OPTIMAL;
   ici.usage = usage;
   ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   VK_TRY(vkCreateImage(g.dev, &ici, NULL, &g.img[idx]));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(g.dev, g.img[idx], &req);
   const uint32_t t = find_memtype(&req, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   if (t == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no memory type for the images");
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &g.imem[idx]));
   VK_TRY(vkBindImageMemory(g.dev, g.img[idx], g.imem[idx], 0));
   VkImageViewCreateInfo vci;
   memset(&vci, 0, sizeof(vci));
   vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   vci.image = g.img[idx];
   vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
   vci.format = fmt;
   vci.subresourceRange.aspectMask = aspect;
   vci.subresourceRange.levelCount = 1;
   vci.subresourceRange.layerCount = 1;
   VK_TRY(vkCreateImageView(g.dev, &vci, NULL, &g.view[idx]));
}

static void
flush_mem(int idx)
{
   if (g.coherent[idx])
      return;
   VkMappedMemoryRange mr;
   memset(&mr, 0, sizeof(mr));
   mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
   mr.memory = g.mem[idx];
   mr.offset = 0;
   mr.size = VK_WHOLE_SIZE;
   VK_TRY(vkFlushMappedMemoryRanges(g.dev, 1, &mr));
}

static void
invalidate_mem(int idx)
{
   if (g.coherent[idx])
      return;
   VkMappedMemoryRange mr;
   memset(&mr, 0, sizeof(mr));
   mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
   mr.memory = g.mem[idx];
   mr.offset = 0;
   mr.size = VK_WHOLE_SIZE;
   VK_TRY(vkInvalidateMappedMemoryRanges(g.dev, 1, &mr));
}

static void
memory_barrier(VkCommandBuffer cmd, VkPipelineStageFlags src_stage, VkAccessFlags src_access,
               VkPipelineStageFlags dst_stage, VkAccessFlags dst_access)
{
   VkMemoryBarrier mb;
   memset(&mb, 0, sizeof(mb));
   mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   mb.srcAccessMask = src_access;
   mb.dstAccessMask = dst_access;
   vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 1, &mb, 0, NULL, 0, NULL);
}

static void
image_barrier(VkCommandBuffer cmd, VkImage img, VkAccessFlags src_acc, VkAccessFlags dst_acc, VkImageLayout old_l,
              VkImageLayout new_l, VkPipelineStageFlags src_st, VkPipelineStageFlags dst_st)
{
   VkImageMemoryBarrier b;
   memset(&b, 0, sizeof(b));
   b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   b.srcAccessMask = src_acc;
   b.dstAccessMask = dst_acc;
   b.oldLayout = old_l;
   b.newLayout = new_l;
   b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.image = img;
   b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   b.subresourceRange.levelCount = 1;
   b.subresourceRange.layerCount = 1;
   vkCmdPipelineBarrier(cmd, src_st, dst_st, 0, 0, NULL, 0, NULL, 1, &b);
}

static void
make_render_pass(VkRenderPass *rp, int depth_on)
{
   VkAttachmentDescription att[2];
   memset(att, 0, sizeof(att));
   att[0].format = VK_FORMAT_R8G8B8A8_UNORM;
   att[0].samples = VK_SAMPLE_COUNT_1_BIT;
   att[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
   att[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
   att[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
   att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;     /* 每次都 loadOp CLEAR，不管之前的状态 */
   att[0].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; /* pass 结束就能 vkCmdCopyImageToBuffer */
   if (depth_on) {
      att[1].format = g.depth_fmt;
      att[1].samples = VK_SAMPLE_COUNT_1_BIT;
      att[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      att[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
      att[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
      att[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
      att[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      att[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL; /* final 不允许 UNDEFINED */
   }
   VkAttachmentReference cref;
   cref.attachment = 0;
   cref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   VkAttachmentReference dref;
   dref.attachment = 1;
   dref.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
   VkSubpassDescription sub;
   memset(&sub, 0, sizeof(sub));
   sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
   sub.colorAttachmentCount = 1;
   sub.pColorAttachments = &cref;
   if (depth_on)
      sub.pDepthStencilAttachment = &dref;
   /* 唯一的 external 依赖：render pass 的颜色/深度写对随后的 vkCmdCopyImageToBuffer（TRANSFER 读）可见 */
   VkSubpassDependency dep;
   memset(&dep, 0, sizeof(dep));
   dep.srcSubpass = 0;
   dep.dstSubpass = VK_SUBPASS_EXTERNAL;
   dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
   dep.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
   dep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   if (depth_on) {
      dep.srcStageMask |= VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
      dep.srcAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
   }
   VkRenderPassCreateInfo ci;
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
   ci.attachmentCount = depth_on ? 2 : 1;
   ci.pAttachments = att;
   ci.subpassCount = 1;
   ci.pSubpasses = &sub;
   ci.dependencyCount = 1;
   ci.pDependencies = &dep;
   VK_TRY(vkCreateRenderPass(g.dev, &ci, NULL, rp));
}

static void
make_framebuffer(VkFramebuffer *fb, VkRenderPass rp, uint32_t n, const VkImageView *views)
{
   VkFramebufferCreateInfo ci;
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
   ci.renderPass = rp;
   ci.attachmentCount = n;
   ci.pAttachments = views;
   ci.width = g.s;
   ci.height = g.s;
   ci.layers = 1;
   VK_TRY(vkCreateFramebuffer(g.dev, &ci, NULL, fb));
}

/* vbo=1：顶点输入 location 0 的 vec3（vert_vbo）；depth_on=1：深度测试 LESS + 写。
 * 各管线共用：TRIANGLE_LIST、cull NONE、1 采样、无混合、dynamic viewport/scissor。
 * pm 是填充模式：测试 7 的线框那一笔要 VK_POLYGON_MODE_LINE，其余都是 FILL。 */
static void
make_gfx_pipeline_spec(VkPipeline *pipe, VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout, VkRenderPass rp,
                       int vbo, int depth_on, VkPolygonMode pm, const VkSpecializationInfo *fs_spec);

static void
make_gfx_pipeline(VkPipeline *pipe, VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout, VkRenderPass rp,
                  int vbo, int depth_on, VkPolygonMode pm)
{
   make_gfx_pipeline_spec(pipe, vs, fs, layout, rp, vbo, depth_on, pm, NULL);
}

/* fs_spec：片元着色器的特化常量，NULL 表示不特化（texoff-mirror 项每个偏移一条管线）。 */
static void
make_gfx_pipeline_spec(VkPipeline *pipe, VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout, VkRenderPass rp,
                       int vbo, int depth_on, VkPolygonMode pm, const VkSpecializationInfo *fs_spec)
{
   VkPipelineShaderStageCreateInfo st[2];
   memset(st, 0, sizeof(st));
   st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
   st[0].module = vs;
   st[0].pName = "main";
   st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
   st[1].module = fs;
   st[1].pName = "main";
   st[1].pSpecializationInfo = fs_spec;

   VkPipelineVertexInputStateCreateInfo vi;
   memset(&vi, 0, sizeof(vi));
   vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
   VkVertexInputBindingDescription bind;
   VkVertexInputAttributeDescription attr;
   if (vbo) {
      bind.binding = 0;
      bind.stride = 12; /* vec3 */
      bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
      attr.location = 0;
      attr.binding = 0;
      attr.format = VK_FORMAT_R32G32B32_SFLOAT;
      attr.offset = 0;
      vi.vertexBindingDescriptionCount = 1;
      vi.pVertexBindingDescriptions = &bind;
      vi.vertexAttributeDescriptionCount = 1;
      vi.pVertexAttributeDescriptions = &attr;
   }

   VkPipelineInputAssemblyStateCreateInfo ia;
   memset(&ia, 0, sizeof(ia));
   ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
   ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

   VkPipelineViewportStateCreateInfo vpst;
   memset(&vpst, 0, sizeof(vpst));
   vpst.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
   vpst.viewportCount = 1;
   vpst.scissorCount = 1;

   VkPipelineRasterizationStateCreateInfo rs;
   memset(&rs, 0, sizeof(rs));
   rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
   rs.polygonMode = pm;
   rs.cullMode = VK_CULL_MODE_NONE;
   rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   rs.lineWidth = 1.0f;

   VkPipelineMultisampleStateCreateInfo ms;
   memset(&ms, 0, sizeof(ms));
   ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
   ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

   VkPipelineDepthStencilStateCreateInfo ds;
   memset(&ds, 0, sizeof(ds));
   ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
   ds.depthTestEnable = depth_on ? VK_TRUE : VK_FALSE;
   ds.depthWriteEnable = depth_on ? VK_TRUE : VK_FALSE;
   ds.depthCompareOp = VK_COMPARE_OP_LESS;
   ds.maxDepthBounds = 1.0f;

   VkPipelineColorBlendAttachmentState cba;
   memset(&cba, 0, sizeof(cba));
   cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                        VK_COLOR_COMPONENT_A_BIT;
   VkPipelineColorBlendStateCreateInfo cb;
   memset(&cb, 0, sizeof(cb));
   cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
   cb.attachmentCount = 1;
   cb.pAttachments = &cba;

   static const VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
   VkPipelineDynamicStateCreateInfo dyn;
   memset(&dyn, 0, sizeof(dyn));
   dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
   dyn.dynamicStateCount = 2;
   dyn.pDynamicStates = dyn_states;

   VkGraphicsPipelineCreateInfo pci;
   memset(&pci, 0, sizeof(pci));
   pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
   pci.stageCount = 2;
   pci.pStages = st;
   pci.pVertexInputState = &vi;
   pci.pInputAssemblyState = &ia;
   pci.pViewportState = &vpst;
   pci.pRasterizationState = &rs;
   pci.pMultisampleState = &ms;
   pci.pDepthStencilState = &ds;
   pci.pColorBlendState = &cb;
   pci.pDynamicState = &dyn;
   pci.layout = layout;
   pci.renderPass = rp;
   pci.subpass = 0;
   pci.basePipelineIndex = -1;
   VK_TRY(vkCreateGraphicsPipelines(g.dev, VK_NULL_HANDLE, 1, &pci, NULL, pipe));
}

/* ------------------------------------------------------------------------------------------------------------------
 * 期望的几何与校验
 * ------------------------------------------------------------------------------------------------------------------ */
static const uint8_t CLEAR_RGBA[4] = {64, 128, 191, 255}; /* (0.25, 0.5, 0.75, 1) × 255 四舍五入，±1 容差 */
static const uint8_t RED_RGBA[4] = {255, 0, 0, 255};      /* frag_const 的 (1,0,0,1)，精确值 */
static const uint8_t GREEN_RGBA[4] = {0, 255, 0, 255};
static const uint8_t PUSH_RGBA[4] = {51, 204, 102, 255};  /* push constant (0.2, 0.8, 0.4, 1)，精确值 */
static const uint8_t TEX_EVEN[4] = {255, 128, 0, 255};    /* 棋盘格 (cx+cy) 偶 */
static const uint8_t TEX_ODD[4] = {0, 64, 255, 255};      /* 奇 */
/* 测试 7：vert_f16 写的 f16vec4 (1.0, 0.0, 0.5, 1.0)，四个分量互不相同，16 位输出按 32 位
 * 搬时从分量 1 起就对不上。R8G8B8A8_UNORM 下是 (255,0,128,255)（±1 容差） */
static const uint8_t F16_RGBA[4] = {255, 0, 128, 255};

static const float PUSH_F[4] = {0.2f, 0.8f, 0.4f, 1.0f};  /* 测试 3 的 push constant */
static const float GREEN_F[4] = {0.0f, 1.0f, 0.0f, 1.0f}; /* 测试 4 近三角 */
static const float BLUE_F[4] = {0.0f, 0.0f, 1.0f, 1.0f};  /* 测试 4 远三角 */

/* 顶点缓冲（20 × vec3，stride 12）：0..3 右半矩形，4..6 近三角（z=0.3），7..9 远三角（z=0.7），10..13 全屏四边形，
 * 14..19 是 --tex-nonindexed 用的四边形显式 6 顶点（= 索引 10,11,12,10,12,13 展开，绘制顺序），
 * 20..22 是测试 7 的三角形（与 T_TRI 同形，绘制从顶点 20 起） */
static const float g_vtx[23][3] = {
   {0.0f, -1.0f, 0.0f}, {1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
   {-1.0f, -1.0f, 0.3f}, {1.0f, -1.0f, 0.3f}, {-1.0f, 1.0f, 0.3f},
   {-1.0f, -1.0f, 0.7f}, {1.0f, -1.0f, 0.7f}, {-1.0f, 1.0f, 0.7f},
   {-1.0f, -1.0f, 0.0f}, {1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {-1.0f, 1.0f, 0.0f},
   {-1.0f, -1.0f, 0.0f}, {1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.0f},
   {-1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {-1.0f, 1.0f, 0.0f},
   {-1.0f, -1.0f, 0.0f}, {1.0f, -1.0f, 0.0f}, {-1.0f, 1.0f, 0.0f},
};
/* 索引缓冲（18 × uint16）：0..6 右半矩形（两个三角形），6..12 全屏四边形（共享对角线 10→12），
 * 12..18 是 --tex-firstindex0 用的四边形复段（配合 bind offset 24 + firstIndex=0） */
static const uint16_t g_idx[18] = {0, 1, 2, 0, 2, 3, 10, 11, 12, 10, 12, 13, 10, 11, 12, 10, 12, 13};

static uint32_t
texel_packed(uint32_t cx, uint32_t cy)
{
   const uint8_t *c = ((cx + cy) & 1u) ? TEX_ODD : TEX_EVEN;
   return (uint32_t)c[0] | ((uint32_t)c[1] << 8) | ((uint32_t)c[2] << 16) | ((uint32_t)c[3] << 24); /* R8G8B8A8 */
}

typedef struct {
   double x, y;
} vec2_t;
typedef struct {
   vec2_t a, b, c; /* 顶点按 CCW（NDC 数学方向）排列 */
} tri_t;

static const tri_t T_TRI = {{-1.0, -1.0}, {1.0, -1.0}, {-1.0, 1.0}}; /* 测试 2/4/6 的三角形 */
static const tri_t T_R1 = {{0.0, -1.0}, {1.0, -1.0}, {1.0, 1.0}};    /* 右半矩形，下 */
static const tri_t T_R2 = {{0.0, -1.0}, {1.0, 1.0}, {0.0, 1.0}};     /* 上 */
static const tri_t T_Q1 = {{-1.0, -1.0}, {1.0, -1.0}, {1.0, 1.0}};   /* 全屏四边形，下 */
static const tri_t T_Q2 = {{-1.0, -1.0}, {1.0, 1.0}, {-1.0, 1.0}};   /* 上 */
#define TEX_INSET_K 0.98 /* --tex-inset 的四边形内缩量（顶点离开 ±1 裁剪边界） */
static const tri_t T_Q1I = {{-TEX_INSET_K, -TEX_INSET_K}, {TEX_INSET_K, -TEX_INSET_K}, {TEX_INSET_K, TEX_INSET_K}};
static const tri_t T_Q2I = {{-TEX_INSET_K, -TEX_INSET_K}, {TEX_INSET_K, TEX_INSET_K}, {-TEX_INSET_K, TEX_INSET_K}};

/* 返回 0 = 1 像素带内（像素中心距任一条边 < 1 像素，不判——避开局左规则在边/共享对角线上的歧义），
 * 1 = 内部（三条边函数都 ≥ 0），-1 = 外部。像素中心 NDC：p = -1 + 2·(下标+0.5)/s。 */
static int
tri_classify(const tri_t *t, uint32_t i, uint32_t j)
{
   const double px = 2.0 * ((double)i + 0.5) / (double)g.s - 1.0;
   const double py = 2.0 * ((double)j + 0.5) / (double)g.s - 1.0;
   const vec2_t *v[3];
   v[0] = &t->a;
   v[1] = &t->b;
   v[2] = &t->c;
   int inside = 1;
   for (int k = 0; k < 3; k++) {
      const vec2_t *p = v[k];
      const vec2_t *q = v[(k + 1) % 3];
      const double ex = q->x - p->x, ey = q->y - p->y;
      const double e = ex * (py - p->y) - ey * (px - p->x);
      if (e < 0.0)
         inside = 0;
      /* 边函数值 = |边| × 到边的 NDC 距离；帧缓冲上 1 像素 = NDC 2/s */
      const double d_px = fabs(e) / hypot(ex, ey) * ((double)g.s / 2.0);
      if (d_px < 1.0)
         return 0;
   }
   return inside ? 1 : -1;
}

enum { EK_CLEAR, EK_TRIANGLE, EK_RECT, EK_CHECKER };
static uint32_t g_judged; /* 最近一次校验判定（非带内）的像素数 */

/* 测试 7 的逐像素校验。line_mode=1（非实心多边形模式）只画边，没有几何期望：清屏色以外的
 * 像素必须是 F16_RGBA；line_mode=0 按三角形几何判内外。两种都要求画到的像素不少于下限，
 * 免得一笔都没画出来也算过。返回不符像素数。
 *
 * 第一个不符的像素连同坐标、期望、实际与哪几路分量不符一起打印：这一项错的是 16 位 varying
 * 的传递，不同分量的组合对应不同的错法（见 docs/vulkan/commands/graphics/testing.md），
 * 只报总数分不出是哪一路。 */
static uint32_t
verify_io16(const char *test, int line_mode)
{
   const uint32_t s = g.s;
   const uint8_t *img = g.map[0];
   uint32_t bad = 0, judged = 0, covered = 0;
   /* -v：整幅判定分布图（' ' 不判、'.' 对、'#' 错），每行一个 j，与 verify_image 同一判据 */
   char *vmap = g.verbose ? (char *)malloc((size_t)s * (s + 1) + 1) : NULL;
   int first = 1; /* 还没打印过不符像素 */
   uint32_t first_i = 0, first_j = 0;
   uint8_t first_got[4] = {0, 0, 0, 0}, first_want[4] = {0, 0, 0, 0};

   for (uint32_t j = 0; j < s; j++) {
      for (uint32_t i = 0; i < s; i++) {
         const uint8_t *got = img + (j * s + i) * 4;
         char *vcell = vmap ? &vmap[j * (s + 1) + i] : NULL;
         int want_f16;
         if (vmap)
            vmap[j * (s + 1) + s] = '\n';
         if (line_mode) {
            if (memcmp(got, CLEAR_RGBA, 4) == 0) {
               if (vcell)
                  *vcell = ' ';
               continue; /* 线没经过的像素 */
            }
            want_f16 = 1;
         } else {
            const int c = tri_classify(&T_TRI, i, j);
            if (c == 0) {
               if (vcell)
                  *vcell = ' ';
               continue; /* 离边不到 1 像素的带内不判 */
            }
            want_f16 = c == 1;
         }
         judged++;
         covered += (uint32_t)want_f16;
         const uint8_t *want = want_f16 ? F16_RGBA : CLEAR_RGBA;
         int wrong = 0;
         for (int ch = 0; ch < 4; ch++) {
            const int d = (int)got[ch] - (int)want[ch];
            if (d > 1 || d < -1) {
               if (first) {
                  first = 0;
                  first_i = i;
                  first_j = j;
                  memcpy(first_got, got, 4);
                  memcpy(first_want, want, 4);
               }
               bad++;
               wrong = 1;
               break;
            }
         }
         if (vcell)
            *vcell = wrong ? '#' : '.';
      }
   }
   g_judged = judged;
   if (!first) {
      /* 哪几路分量不符：逐个通道判，容差同上面 ±1。字母次序是 R、G、B、A。 */
      static const char chan[4] = {'R', 'G', 'B', 'A'};
      char differed[5];
      int n = 0;
      for (int ch = 0; ch < 4; ch++) {
         const int d = (int)first_got[ch] - (int)first_want[ch];
         if (d > 1 || d < -1)
            differed[n++] = chan[ch];
      }
      differed[n] = '\0';
      printf("  %s: first wrong px (%u,%u): got %u,%u,%u,%u want %u,%u,%u,%u; differing channels %s\n",
             test, first_i, first_j, first_got[0], first_got[1], first_got[2], first_got[3],
             first_want[0], first_want[1], first_want[2], first_want[3], differed);
   }
   /* 覆盖下限：填充约一半像素，线框是三条边（百分之几）。低于下限说明这一笔没画出来。 */
   const uint32_t min_covered = line_mode ? (s * s) / 200u : (s * s) / 8u;
   if (covered < min_covered) {
      printf("  %s: only %u of %u px covered, want at least %u\n", test, covered, s * s, min_covered);
      bad++;
   }
   if (vmap) {
      vmap[(size_t)s * (s + 1)] = '\0';
      printf("  %s: map (%ux%u; ' ' not judged, '.' ok, '#' wrong; "
             "row j top to bottom, col i left to right):\n%s",
             test, s, s, vmap);
      free(vmap);
   }
   return bad;
}

/* 逐像素校验读回（R8G8B8A8，每通道容差 ±1），返回不符像素数 */
static uint32_t
verify_image(const char *test, int kind, const uint8_t in_col[4])
{
   const uint32_t s = g.s;
   const uint8_t *img = g.map[0];
   uint32_t bad = 0, judged = 0;
   /* -v：整幅判定分布图（' ' 带内不判、'.' 对、'#' 错），每行一个 j（板上定位 texture 项用） */
   char *vmap = g.verbose ? (char *)malloc((size_t)s * (s + 1) + 1) : NULL;
   for (uint32_t j = 0; j < s; j++) {
      for (uint32_t i = 0; i < s; i++) {
         const uint8_t *got = img + (j * s + i) * 4;
         uint8_t wantbuf[4];
         const uint8_t *want = CLEAR_RGBA;
         int skip = 0;
         int notclear = 0; /* --tex-noupload：内部像素规则反转——≈清屏色才算错（只判"画没画"，内容未定义） */
         char *vcell = vmap ? &vmap[j * (s + 1) + i] : NULL;
         if (vmap)
            vmap[j * (s + 1) + s] = '\n';
         switch (kind) {
         case EK_TRIANGLE: {
            const int c = tri_classify(&T_TRI, i, j);
            if (c == 0) {
               skip = 1;
               break;
            }
            want = c == 1 ? in_col : CLEAR_RGBA;
            break;
         }
         case EK_RECT: {
            const int c1 = tri_classify(&T_R1, i, j);
            const int c2 = tri_classify(&T_R2, i, j);
            if (c1 == 0 || c2 == 0) {
               skip = 1;
               break;
            }
            want = (c1 == 1 || c2 == 1) ? in_col : CLEAR_RGBA;
            break;
         }
         case EK_CHECKER: {
            /* tex_phase 1/2 = --tex-split 只判当前那个三角形；tex_inset 用内缩几何与内缩 uv */
            const tri_t *q1 = g.tex_inset ? &T_Q1I : &T_Q1;
            const tri_t *q2 = g.tex_inset ? &T_Q2I : &T_Q2;
            const int c1 = g.tex_phase == 2 ? -1 : tri_classify(q1, i, j);
            const int c2 = g.tex_phase == 1 ? -1 : tri_classify(q2, i, j);
            if (c1 == 0 || c2 == 0) {
               skip = 1;
               break;
            }
            if (c1 != 1 && c2 != 1) {
               want = CLEAR_RGBA; /* 四边形外（split 时含另一个三角形的区域）：清屏色 */
               break;
            }
            if (g.tex_noupload) {
               want = CLEAR_RGBA;
               notclear = 1;
               break;
            }
            if (g.tex_flat) {
               want = RED_RGBA;
               break;
            }
            uint32_t cx, cy;
            if (g.tex_inset) {
               /* uv = (ndc+0.98)/1.96；格边界 ±0.15 texel 带不判（吸收浮点插值/舍入与 GPU 的差异） */
               const double fu = (2.0 * ((double)i + 0.5) / (double)s - 1.0 + TEX_INSET_K) / (2.0 * TEX_INSET_K) * 8.0;
               const double fv = (2.0 * ((double)j + 0.5) / (double)s - 1.0 + TEX_INSET_K) / (2.0 * TEX_INSET_K) * 8.0;
               if (fabs(fu - floor(fu + 0.5)) < 0.15 || fabs(fv - floor(fv + 0.5)) < 0.15) {
                  skip = 1;
                  break;
               }
               cx = (uint32_t)floor(fu);
               cy = (uint32_t)floor(fv);
               if (cx > 7u)
                  cx = 7u;
               if (cy > 7u)
                  cy = 7u;
            } else {
               cx = (i * 8u + 4u) / s; /* floor((i+0.5)·8/s) = (8i+4)/s，整数运算精确 */
               cy = (j * 8u + 4u) / s;
            }
            memcpy(wantbuf, ((cx + cy) & 1u) ? TEX_ODD : TEX_EVEN, 4);
            want = wantbuf;
            break;
         }
         default: /* EK_CLEAR */
            break;
         }
         if (skip) {
            if (vcell)
               *vcell = ' ';
            continue;
         }
         judged++;
         const int diff = abs((int)got[0] - (int)want[0]) > 1 || abs((int)got[1] - (int)want[1]) > 1 ||
                          abs((int)got[2] - (int)want[2]) > 1 || abs((int)got[3] - (int)want[3]) > 1;
         if (notclear ? !diff : diff) {
            if (bad < MAX_REPORT)
               printf("    %s: px(%u,%u) got %u,%u,%u,%u want %u,%u,%u,%u\n", test, i, j, got[0], got[1], got[2],
                      got[3], want[0], want[1], want[2], want[3]);
            bad++;
            if (vcell)
               *vcell = '#';
         } else if (vcell) {
            *vcell = '.';
         }
      }
   }
   if (bad != 0)
      printf("    %s: %u of %u judged pixels wrong\n", test, bad, judged);
   if (vmap) {
      vmap[(size_t)s * (s + 1)] = '\0';
      printf("    %s: map (%ux%u; ' ' not judged, '.' ok, '#' wrong; row j top to bottom, col i left to right):\n%s", test,
             s, s, vmap);
      free(vmap);
   }
   g_judged = judged;
   return bad;
}

/* 提交一个 command buffer 并等 fence；超时 → TIMEOUT，直接结束进程；随后 vkQueueWaitIdle 再返回（读回前队列空闲） */
static double
submit_and_wait(VkCommandBuffer cmd, const char *test)
{
   VkSubmitInfo si;
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &cmd;

   step_begin("vkResetFences");
   VK_TRY(vkResetFences(g.dev, 1, &g.fence));
   step_ok();

   step_begin("vkQueueSubmit");
   const double t0 = now_ms();
   VK_TRY(vkQueueSubmit(g.queue, 1, &si, g.fence));
   step_ok();

   step_begin("vkWaitForFences");
   const VkResult r = vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, g.timeout_ns);
   const double t1 = now_ms();
   if (r == VK_TIMEOUT) {
      const VkResult st = vkGetFenceStatus(g.dev, g.fence);
      printf(" TIMEOUT\n");
      printf("TIMEOUT: test '%s': fence not signaled after %.0f ms (vkGetFenceStatus -> %s); exiting without cleanup "
             "(the kernel driver must clean up on process exit)\n",
             test, (double)g.timeout_ns / 1e6, vk_result_str(st));
      g.fail++;
      finish(EXIT_TIMEOUT);
      fflush(stderr);
      TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
      return 0.0; /* 到不了 */
   }
   if (r != VK_SUCCESS)
      fail_vk("vkWaitForFences", r);
   step_ok();

   step_begin("vkQueueWaitIdle");
   VK_TRY(vkQueueWaitIdle(g.queue));
   step_ok();
   return t1 - t0;
}

static void
report(const char *test, uint32_t bad, double ms)
{
   if (bad == 0) {
      g.pass++;
      printf("TEST %-13s PASS  (%ux%u, %u of %u px judged, submit+wait %.3f ms)\n", test, g.s, g.s, g_judged, g.s * g.s,
             ms);
   } else {
      g.fail++;
      printf("TEST %-13s FAIL  (%u of %u judged px wrong, %u of %u px judged, submit+wait %.3f ms)\n", test, bad,
             g_judged, g_judged, g.s * g.s, ms);
   }
   fflush(stdout);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 记录 command buffer
 * ------------------------------------------------------------------------------------------------------------------ */
static VkCommandBufferBeginInfo g_cbbi; /* main 里初始化；flags=0：测试 6 要再提交 cmd[1] */
static VkClearValue g_cvs[2];           /* [0] 颜色 (0.25,0.5,0.75,1)；[1] 深度 1.0 */

static void
set_dynamic(VkCommandBuffer cmd)
{
   const VkViewport vp = {0.0f, 0.0f, (float)g.s, (float)g.s, 0.0f, 1.0f};
   const VkRect2D sc = {{0, 0}, {g.s, g.s}};
   vkCmdSetViewport(cmd, 0, 1, &vp);
   vkCmdSetScissor(cmd, 0, 1, &sc);
}

static void
begin_color_pass(VkCommandBuffer cmd)
{
   VkRenderPassBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
   bi.renderPass = g.rp[0];
   bi.framebuffer = g.fb[0];
   bi.renderArea.extent.width = g.s;
   bi.renderArea.extent.height = g.s;
   bi.clearValueCount = 1;
   bi.pClearValues = g_cvs;
   vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
}

static void
begin_depth_pass(VkCommandBuffer cmd)
{
   VkRenderPassBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
   bi.renderPass = g.rp[1];
   bi.framebuffer = g.fb[1];
   bi.renderArea.extent.width = g.s;
   bi.renderArea.extent.height = g.s;
   bi.clearValueCount = 2;
   bi.pClearValues = g_cvs;
   vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
}

/* render pass 之后颜色附件已在 finalLayout TRANSFER_SRC_OPTIMAL：整图拷到 readback 缓冲 + TRANSFER→HOST 屏障 */
static void
copy_color_to_readback(VkCommandBuffer cmd)
{
   VkBufferImageCopy r;
   memset(&r, 0, sizeof(r));
   r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   r.imageSubresource.layerCount = 1;
   r.imageExtent.width = g.s;
   r.imageExtent.height = g.s;
   r.imageExtent.depth = 1;
   vkCmdCopyImageToBuffer(cmd, g.img[0], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g.buf[0], 1, &r);
   memory_barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                  VK_ACCESS_HOST_READ_BIT);
}

/* 测试 1：只有 render pass（loadOp CLEAR）+ 拷回，无 draw */
static void
record_clear(VkCommandBuffer cmd)
{
   VK_TRY(vkBeginCommandBuffer(cmd, &g_cbbi));
   begin_color_pass(cmd);
   vkCmdEndRenderPass(cmd);
   copy_color_to_readback(cmd);
   VK_TRY(vkEndCommandBuffer(cmd));
}

/* 测试 2/6：vert_tri（gl_VertexIndex 内置三顶点）+ frag_const */
static void
record_triangle(VkCommandBuffer cmd)
{
   VK_TRY(vkBeginCommandBuffer(cmd, &g_cbbi));
   begin_color_pass(cmd);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.pipe[0]);
   set_dynamic(cmd);
   vkCmdDraw(cmd, 3, 1, 0, 0);
   vkCmdEndRenderPass(cmd);
   copy_color_to_readback(cmd);
   VK_TRY(vkEndCommandBuffer(cmd));
}

/* 测试 3：顶点缓冲 0..3 + 索引 0..6（右半矩形），颜色 = push constant */
static void
record_vbo_push(VkCommandBuffer cmd)
{
   VK_TRY(vkBeginCommandBuffer(cmd, &g_cbbi));
   begin_color_pass(cmd);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.pipe[1]);
   set_dynamic(cmd);
   const VkDeviceSize off = 0;
   vkCmdBindVertexBuffers(cmd, 0, 1, &g.buf[1], &off);
   vkCmdBindIndexBuffer(cmd, g.buf[2], 0, VK_INDEX_TYPE_UINT16);
   vkCmdPushConstants(cmd, g.layout[1], VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PUSH_F), PUSH_F);
   vkCmdDrawIndexed(cmd, 6, 1, 0, 0, 0);
   vkCmdEndRenderPass(cmd);
   copy_color_to_readback(cmd);
   VK_TRY(vkEndCommandBuffer(cmd));
}

/* 测试 4：颜色 + 深度附件；先近（z=0.3 绿）后远（z=0.7 蓝），LESS 应挡住蓝 */
static void
record_depth(VkCommandBuffer cmd)
{
   VK_TRY(vkBeginCommandBuffer(cmd, &g_cbbi));
   begin_depth_pass(cmd);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.pipe[2]);
   set_dynamic(cmd);
   const VkDeviceSize off = 4 * sizeof(g_vtx[0]); /* 跳过右半矩形：顶点 4..6 近、7..9 远 */
   vkCmdBindVertexBuffers(cmd, 0, 1, &g.buf[1], &off);
   vkCmdPushConstants(cmd, g.layout[1], VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(GREEN_F), GREEN_F);
   vkCmdDraw(cmd, 3, 1, 0, 0);
   vkCmdPushConstants(cmd, g.layout[1], VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(BLUE_F), BLUE_F);
   vkCmdDraw(cmd, 3, 1, 3, 0);
   vkCmdEndRenderPass(cmd);
   copy_color_to_readback(cmd);
   VK_TRY(vkEndCommandBuffer(cmd));
}

/* 测试 7：顶点缓冲 20..22（三角形），顶点着色器写 f16vec4 输出。store=0 走 pipe[5]
 * （VK_POLYGON_MODE_LINE，触发内部多边形模式几何着色器），store=1 走 pipe[6]
 * （写内存的顶点着色器，触发内部直通几何着色器，另绑存储缓冲的集合）。 */
static void
record_io16(VkCommandBuffer cmd, int pipe_idx, int store)
{
   VK_TRY(vkBeginCommandBuffer(cmd, &g_cbbi));
   begin_color_pass(cmd);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.pipe[pipe_idx]);
   set_dynamic(cmd);
   if (store)
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.layout[3], 0, 1, &g.set_store, 0, NULL);
   const VkDeviceSize off = 20 * sizeof(g_vtx[0]); /* 测试 7 的三个顶点 */
   vkCmdBindVertexBuffers(cmd, 0, 1, &g.buf[1], &off);
   vkCmdDraw(cmd, 3, 1, 0, 0);
   vkCmdEndRenderPass(cmd);
   copy_color_to_readback(cmd);
   VK_TRY(vkEndCommandBuffer(cmd));
}

/* 测试 5：staging → 纹理（两次 image barrier），再全屏四边形 + combined image sampler 采样铺满。
 * tri_sel：0 一次画整个四边形；1/2 = --tex-split 分两次画（1 = 索引段 6..8 即顶点 (10,11,12)；
 * 2 = 索引段 9..11 即 (10,12,13)——纹理在第 1 次提交已上传并转 SHADER_READ_ONLY，不重复上传）。
 * 开关：--tex-noupload 跳过上传与两道屏障；--tex-flat 换 pipe[4]（frag_const，无描述符集）；
 * --tex-nonindexed 用追加顶点 vkCmdDraw；--tex-firstindex0 索引缓冲 bind offset 24 + firstIndex=0。
 * 索引缓冲无条件绑定：不绑就 DrawIndexed 违反 VUID-vkCmdDrawIndexed-None-07312，PanVK 的命令缓冲
 * 初始 ib.index_size=0 → index_type NONE → 按非索引画顶点 0..5，PC 的两家驱动会掩盖这个未定义行为。
 * --tex-ib 保留为 no-op。 */
static void
record_texture(VkCommandBuffer cmd, int tri_sel)
{
   VK_TRY(vkBeginCommandBuffer(cmd, &g_cbbi));
   if (!g.tex_noupload && tri_sel != 2) {
      image_barrier(cmd, g.img[2], 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT);
      VkBufferImageCopy r;
      memset(&r, 0, sizeof(r));
      r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      r.imageSubresource.layerCount = 1;
      r.imageExtent.width = TEX_DIM;
      r.imageExtent.height = TEX_DIM;
      r.imageExtent.depth = 1;
      vkCmdCopyBufferToImage(cmd, g.buf[3], g.img[2], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
      image_barrier(cmd, g.img[2], VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
   }

   begin_color_pass(cmd);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.tex_flat ? g.pipe[4] : g.pipe[3]);
   set_dynamic(cmd);
   if (!g.tex_flat)
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.layout[2], 0, 1, &g.set, 0, NULL);
   if (g.tex_nonindexed) {
      const VkDeviceSize off = 14 * sizeof(g_vtx[0]); /* 追加的 6 个显式顶点 g_vtx[14..19] */
      vkCmdBindVertexBuffers(cmd, 0, 1, &g.buf[1], &off);
      if (tri_sel == 1)
         vkCmdDraw(cmd, 3, 1, 0, 0);
      else if (tri_sel == 2)
         vkCmdDraw(cmd, 3, 1, 3, 0);
      else
         vkCmdDraw(cmd, 6, 1, 0, 0);
   } else {
      /* 绑定 offset 0：索引 draw 的取址 = 绑定 offset + index×stride，索引 10..13 直接指向四边形顶点
       * （非索引 draw 才用 firstVertex 相对绑定 offset 偏移，见 record_depth） */
      const VkDeviceSize off = 0;
      vkCmdBindVertexBuffers(cmd, 0, 1, &g.buf[1], &off);
      /* 无条件绑定索引缓冲；--tex-firstindex0 用 offset 24 指向复段 g_idx[12..17] */
      vkCmdBindIndexBuffer(cmd, g.buf[2], g.tex_firstindex0 ? 24 : 0, VK_INDEX_TYPE_UINT16);
      const uint32_t base = g.tex_firstindex0 ? 0 : 6;
      if (tri_sel == 1)
         vkCmdDrawIndexed(cmd, 3, 1, base, 0, 0);
      else if (tri_sel == 2)
         vkCmdDrawIndexed(cmd, 3, 1, base + 3, 0, 0);
      else
         vkCmdDrawIndexed(cmd, 6, 1, base, 0, 0); /* 索引 6..12（firstindex0 时 12..18 复段） */
   }
   vkCmdEndRenderPass(cmd);
   copy_color_to_readback(cmd);
   VK_TRY(vkEndCommandBuffer(cmd));
}

/* ------------------------------------------------------------------------------------------------------------------
 * texoff-mirror 项（--texoff-mirror）：带偏移的采样在三种寻址方式下取到哪个纹素
 *
 * 纹理 4×1，纹素 i 的颜色是 (16 + 32·i, 255, 0, 255)，NEAREST。宽度取 4：偏移 −8..7 里绝对值不小于
 * 宽度的有 9 个，小于宽度的有 7 个，两类都测到。画布左上角 40×48 像素是结果表：
 *   列 c（0..39）   纹素坐标 k = c − 16，采样坐标 s = (k + 0.5) / 4，即纹理宽度的 −4 倍到 +6 倍；
 *   行 16·m + r     寻址方式 m（0 MIRRORED_REPEAT，1 REPEAT，2 CLAMP_TO_EDGE），偏移 r − 8（−8..7）。
 * 每个偏移一条管线（偏移是片元着色器的特化常量），每种寻址方式一个采样器；一次提交里画 48 笔，
 * 每笔的裁剪矩形是表里的一行。读回后把红色分量换回纹素下标，与规范的算式比对：偏移加在整数
 * 纹素坐标上，再按寻址方式回卷，want = wrap(k + off)。
 * 另外打印 MIRRORED_REPEAT 的整张表，并统计它与几种"偏移加在回卷的另一步"的算式各差多少格，
 * 用来判断被测设备把偏移放在回卷的哪一步。
 * ------------------------------------------------------------------------------------------------------------------ */
#define TM_TEX_W 4
#define TM_K0 (-16)
#define TM_COLS 40u
#define TM_OFFS 16u
#define TM_MODES 3u
#define TM_ROWS (TM_MODES * TM_OFFS)

static const struct {
   VkSamplerAddressMode mode;
   const char *name;
} tm_modes[TM_MODES] = {
   {VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, "mirrored_repeat"},
   {VK_SAMPLER_ADDRESS_MODE_REPEAT, "repeat"},
   {VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, "clamp_to_edge"},
};

static int
tm_mod(int a, int b)
{
   const int m = a % b;
   return m < 0 ? m + b : m;
}

static int
tm_mirror(int i)
{
   const int m = tm_mod(i, 2 * TM_TEX_W);
   return m < TM_TEX_W ? m : 2 * TM_TEX_W - 1 - m;
}

static int
tm_clamp(int i)
{
   return i < 0 ? 0 : i >= TM_TEX_W ? TM_TEX_W - 1 : i;
}

/* 规范的结果：偏移加在未归一化的整数纹素坐标上，再按寻址方式回卷 */
static int
tm_want(uint32_t mode, int k, int off)
{
   const int i = k + off;
   return mode == 0 ? tm_mirror(i) : mode == 1 ? tm_mod(i, TM_TEX_W) : tm_clamp(i);
}

/* MIRRORED_REPEAT 下的候选算式。第 0 个是规范；其余是先把坐标镜像折回纹理内、再加偏移的几种做法，
 * 以及偏移没有生效、偏移反向、按 REPEAT 回卷。 */
enum { TM_MODELS = 7 };
static const char *const tm_model_names[TM_MODELS] = {
   "spec mirror(k+off)",          "fold then offset then mirror", "fold then offset then repeat",
   "fold then offset then clamp", "offset ignored",               "offset negated mirror(k-off)",
   "repeat mod(k+off,4)",
};

static int
tm_model(int model, int k, int off)
{
   const int f = tm_mirror(k);
   switch (model) {
   case 0: return tm_mirror(k + off);
   case 1: return tm_mirror(f + off);
   case 2: return tm_mod(f + off, TM_TEX_W);
   case 3: return tm_clamp(f + off);
   case 4: return f;
   case 5: return tm_mirror(k - off);
   default: return tm_mod(k + off, TM_TEX_W);
   }
}

/* 建本项专用的对象。前提：其余对象（设备、g.dsl、g.layout[2]、g.rp[0]、g.sh[1]、g.cpool）已建好。 */
static void
tm_create(void)
{
   make_image(3, VK_FORMAT_R8G8B8A8_UNORM, TM_TEX_W, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
              VK_IMAGE_ASPECT_COLOR_BIT);

   VkShaderModuleCreateInfo smci;
   memset(&smci, 0, sizeof(smci));
   smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
   smci.codeSize = (size_t)FRAG_TEXOFF_SPV_WORDS * 4u;
   smci.pCode = frag_texoff_spv;
   VK_TRY(vkCreateShaderModule(g.dev, &smci, NULL, &g.tm_fs));

   VkDescriptorPoolSize ps;
   ps.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   ps.descriptorCount = TM_MODES;
   VkDescriptorPoolCreateInfo dpci;
   memset(&dpci, 0, sizeof(dpci));
   dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   dpci.maxSets = TM_MODES;
   dpci.poolSizeCount = 1;
   dpci.pPoolSizes = &ps;
   VK_TRY(vkCreateDescriptorPool(g.dev, &dpci, NULL, &g.tm_dpool));

   for (uint32_t m = 0; m < TM_MODES; m++) {
      VkSamplerCreateInfo sci;
      memset(&sci, 0, sizeof(sci));
      sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
      sci.magFilter = VK_FILTER_NEAREST;
      sci.minFilter = VK_FILTER_NEAREST;
      sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
      sci.addressModeU = tm_modes[m].mode;
      sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
      sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
      VK_TRY(vkCreateSampler(g.dev, &sci, NULL, &g.tm_sampler[m]));

      VkDescriptorSetAllocateInfo dsai;
      memset(&dsai, 0, sizeof(dsai));
      dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
      dsai.descriptorPool = g.tm_dpool;
      dsai.descriptorSetCount = 1;
      dsai.pSetLayouts = &g.dsl;
      VK_TRY(vkAllocateDescriptorSets(g.dev, &dsai, &g.tm_set[m]));
      VkDescriptorImageInfo ii;
      memset(&ii, 0, sizeof(ii));
      ii.sampler = g.tm_sampler[m];
      ii.imageView = g.view[3];
      ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      VkWriteDescriptorSet wr;
      memset(&wr, 0, sizeof(wr));
      wr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      wr.dstSet = g.tm_set[m];
      wr.dstBinding = 0;
      wr.descriptorCount = 1;
      wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      wr.pImageInfo = &ii;
      vkUpdateDescriptorSets(g.dev, 1, &wr, 0, NULL);
   }

   for (uint32_t r = 0; r < TM_OFFS; r++) {
      const int32_t off = (int32_t)r - 8;
      const VkSpecializationMapEntry me = {0, 0, sizeof(off)};
      const VkSpecializationInfo si = {1, &me, sizeof(off), &off};
      make_gfx_pipeline_spec(&g.tm_pipe[r], g.sh[1], g.tm_fs, g.layout[2], g.rp[0], 1, 0, VK_POLYGON_MODE_FILL, &si);
   }

   VkCommandBufferAllocateInfo cbai;
   memset(&cbai, 0, sizeof(cbai));
   cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cbai.commandPool = g.cpool;
   cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cbai.commandBufferCount = 1;
   VK_TRY(vkAllocateCommandBuffers(g.dev, &cbai, &g.tm_cmd));

   /* 纹素 i = (16 + 32·i, 255, 0, 255)：红色分量换得回下标，绿色 255 与清屏色（绿 128）区分 */
   for (uint32_t i = 0; i < TM_TEX_W; i++)
      ((uint32_t *)g.map[3])[i] = (16u + 32u * i) | (255u << 8) | (255u << 24);
   flush_mem(3);
}

static void
tm_record(VkCommandBuffer cmd)
{
   VK_TRY(vkBeginCommandBuffer(cmd, &g_cbbi));
   image_barrier(cmd, g.img[3], 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
   VkBufferImageCopy r;
   memset(&r, 0, sizeof(r));
   r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   r.imageSubresource.layerCount = 1;
   r.imageExtent.width = TM_TEX_W;
   r.imageExtent.height = 1;
   r.imageExtent.depth = 1;
   vkCmdCopyBufferToImage(cmd, g.buf[3], g.img[3], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
   image_barrier(cmd, g.img[3], VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

   begin_color_pass(cmd);
   const VkDeviceSize voff = 0;
   vkCmdBindVertexBuffers(cmd, 0, 1, &g.buf[1], &voff);
   vkCmdBindIndexBuffer(cmd, g.buf[2], 0, VK_INDEX_TYPE_UINT16);
   for (uint32_t row = 0; row < TM_OFFS; row++) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.tm_pipe[row]);
      set_dynamic(cmd);
      for (uint32_t m = 0; m < TM_MODES; m++) {
         const VkRect2D sc = {{0, (int32_t)(m * TM_OFFS + row)}, {TM_COLS, 1}};
         vkCmdSetScissor(cmd, 0, 1, &sc);
         vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.layout[2], 0, 1, &g.tm_set[m], 0, NULL);
         vkCmdDrawIndexed(cmd, 6, 1, 6, 0, 0); /* 全屏四边形，索引 6..11 */
      }
   }
   vkCmdEndRenderPass(cmd);
   copy_color_to_readback(cmd);
   VK_TRY(vkEndCommandBuffer(cmd));
}

/* 读回像素换成纹素下标；不是本项写出的颜色（没有画到、混合过）返回 -1 */
static int
tm_decode(const uint8_t *px)
{
   if (px[1] != 255 || px[0] < 16 || (px[0] - 16) % 32 != 0)
      return -1;
   return (px[0] - 16) / 32;
}

static uint32_t
tm_verify(void)
{
   const uint8_t *img = (const uint8_t *)g.map[0];
   uint32_t bad = 0, model_bad[TM_MODELS];
   memset(model_bad, 0, sizeof(model_bad));
   for (uint32_t m = 0; m < TM_MODES; m++) {
      /* 不符的格按偏移的绝对值是否小于纹理宽度分开数：有的硬件只在偏移不小于宽度时取错 */
      uint32_t mode_bad = 0, bad_small = 0, n_small = 0;
      for (uint32_t row = 0; row < TM_OFFS; row++) {
         const int off = (int)row - 8;
         const int small = abs(off) < TM_TEX_W;
         n_small += small ? TM_COLS : 0;
         char line[TM_COLS + 1];
         for (uint32_t c = 0; c < TM_COLS; c++) {
            const int k = TM_K0 + (int)c;
            const int got = tm_decode(img + ((size_t)(m * TM_OFFS + row) * g.s + c) * 4);
            const int want = tm_want(m, k, off);
            line[c] = got < 0 ? '?' : (char)('0' + got);
            if (m == 0)
               for (int md = 0; md < TM_MODELS; md++)
                  model_bad[md] += got != tm_model(md, k, off);
            if (got == want)
               continue;
            bad_small += small ? 1u : 0u;
            if (mode_bad++ < MAX_REPORT)
               printf("  texoff-mirror %s off=%d k=%d got=%d want=%d\n", tm_modes[m].name, off, k, got, want);
         }
         line[TM_COLS] = '\0';
         if (m == 0)
            printf("  texoff-mirror table off=%+d: %s\n", off, line);
      }
      printf("  texoff-mirror %s: %u of %u wrong (|off| < %d: %u of %u, |off| >= %d: %u of %u)\n", tm_modes[m].name,
             mode_bad, TM_OFFS * TM_COLS, TM_TEX_W, bad_small, n_small, TM_TEX_W, mode_bad - bad_small,
             TM_OFFS * TM_COLS - n_small);
      bad += mode_bad;
   }
   for (int md = 0; md < TM_MODELS; md++)
      printf("  texoff-mirror model '%s': %u of %u differ\n", tm_model_names[md], model_bad[md], TM_OFFS * TM_COLS);
   g_judged = TM_ROWS * TM_COLS;
   return bad;
}

/* ------------------------------------------------------------------------------------------------------------------
 * --pf：页错误注入。六项与（给了 --na 时的）各组跑完之后，按测试 3 的管线再录一次绘制，顶点取自一块只给这一笔
 * 用的缓冲（PF_VB_BYTES 字节）：命令录完之后、提交之前把这块缓冲销毁、内存释放，顶点作业去取顶点时那段地址在本进程
 * 的 VM 里已没有映射，MMU 就在那里报页错误。不用"绑定偏移越过缓冲末尾"的写法：带断言编的 Vulkan 运行时在
 * vkCmdBindVertexBuffers 里断言 offset <= buffer->size（vk_buffer.h），进程当场退出、一笔也不提交；先释放再提交
 * 不经过任何参数核对，带不带断言都能打到 GPU。命令缓冲由 PanVK 录，所以出错那一笔作业的转储里有子队列上下文与
 * 时间戳链；kmtsmoke -Fault 的流不是 PanVK 录的，没有这两样，这一项补的就是那一步。
 *
 * 之后的走势只有两种：设备丢失（VK_ERROR_DEVICE_LOST，走 fail_vk 的 EXIT_VK_ERROR）或 fence 不再置位（超时，
 * EXIT_TIMEOUT）；两条都不另判本项 FAIL——这一项的结论在内核日志里（E vm: unhandled page fault、CS_FATAL 与
 * pfdump 的 chain 行）。页错误被接住、fence 照常置位时打 PF wait 行，退出码仍是 0。
 * 排在其他各项之后：设备丢失不影响已经得出的结果。
 * ------------------------------------------------------------------------------------------------------------------ */
#define PF_VB_BYTES (64u * 1024u)

static void
run_pf_inject(VkCommandBuffer cmd)
{
   const VkDeviceSize off = 0;
   VkBufferCreateInfo bci;
   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = PF_VB_BYTES;
   bci.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   VkBuffer vb = VK_NULL_HANDLE;
   VkDeviceMemory vm = VK_NULL_HANDLE;
   step_begin("create pf buffer");
   VK_TRY(vkCreateBuffer(g.dev, &bci, NULL, &vb));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(g.dev, vb, &req);
   const uint32_t t = find_memtype(&req, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   if (t == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no memory type for the page-fault vertex buffer");
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &vm));
   VK_TRY(vkBindBufferMemory(g.dev, vb, vm, 0));
   step_ok();

   printf("-- pf inject: draw test 3's three vertices from a %u-byte vertex buffer that is destroyed, and its memory "
          "freed, after recording and before the submit: the vertex fetch reads an address with no mapping in this "
          "process\n", PF_VB_BYTES);
   step_begin("record pf draw");
   VK_TRY(vkBeginCommandBuffer(cmd, &g_cbbi));
   begin_color_pass(cmd);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.pipe[1]);
   set_dynamic(cmd);
   vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
   vkCmdPushConstants(cmd, g.layout[1], VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PUSH_F), PUSH_F);
   vkCmdDraw(cmd, 3, 1, 0, 0);
   vkCmdEndRenderPass(cmd);
   copy_color_to_readback(cmd);
   VK_TRY(vkEndCommandBuffer(cmd));
   /* 释放之后命令缓冲里记着的顶点地址就悬空了：这正是要注入的错，不是疏漏 */
   vkDestroyBuffer(g.dev, vb, NULL);
   vkFreeMemory(g.dev, vm, NULL);
   step_ok();
   const double ms = submit_and_wait(cmd, "pf");
   printf("PF wait: the fence was signalled after %.1f ms: the faulted draw did not take the device down "
          "(the page fault is in the driver log)\n", ms);
   printf("PF inject done\n");
}

/* ------------------------------------------------------------------------------------------------------------------
 * noattach-layers-256 项：没有附件的动态渲染通道开 256 层（VkRenderingInfo.layerCount = 256，0 个颜色附件，
 * 没有深度模板），渲染区域 16384×16384，视口与裁剪框 16×16。vkCmdDraw(6, 256)：每个实例两个三角形盖满视口，
 * 顶点段写 gl_Layer = gl_InstanceIndex，片元段对存储缓冲里本层的计数原子加一。期望每层 256（16×16 个像素，
 * 两个三角形按左上规则各像素恰好一次），共 256 层。
 *
 * 平铺器为每层建分块指针表，16384×16384 时 256 层的占用足以用满 PanVK 的平铺器堆，堆用满之后由增量渲染
 * 接住；本项核对此时每层的计数仍然正确、设备不丢失。
 *
 * 要 Vulkan 1.3 的设备（dynamicRendering）、Vulkan 1.2 的 shaderOutputLayer、fragmentStoresAndAtomics、
 * maxFramebufferLayers ≥ 256 与 maxFramebufferWidth/Height ≥ 16384；缺一项打 SKIP 并写出缺的项。
 * 本项单独建一台逻辑设备（只启用这几项），函数指针按这台设备取，放在其它测试之后运行：设备丢失只记
 * 本项 FAIL，不影响已经得出的结果。画面不上屏，也没有图像：结果只在存储缓冲里。
 * ------------------------------------------------------------------------------------------------------------------ */
#define NA_MAX_LAYERS 256u
#define NA_MAX_AREA 16384u
#define NA_VIEW 16u
#define NA_EXPECT (NA_VIEW * NA_VIEW)
#define NA_MAX_CASES 64u

/* 当前一组的层数、渲染区域边长与 TEST 行里的名字。缺省的一组是 256 层、16384×16384，名字
 * noattach-layers-256；--na <层数>x<边长> 给出的各组名字是 noattach-<层数>x<边长>，按给出的
 * 次序各运行一遍（每组单独建设备），此时不运行缺省的一组。实例数等于层数，计数缓冲恒为
 * 256 项，只核对前 <层数> 项。用途：平铺器堆用满的取证，按层数与边长找出开始失败的一组。 */
static uint32_t na_layers = NA_MAX_LAYERS;
static uint32_t na_area = NA_MAX_AREA;
static char na_name[40] = "noattach-layers-256";
static struct {
   uint32_t layers, area;
} na_cases[NA_MAX_CASES];
static uint32_t na_case_count;

#define NA_DEVICE_FUNCS(X)                                                                                         \
   X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkCreateBuffer) X(vkDestroyBuffer)                 \
   X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory) X(vkMapMemory)       \
   X(vkUnmapMemory) X(vkFlushMappedMemoryRanges) X(vkInvalidateMappedMemoryRanges) X(vkCreateShaderModule)         \
   X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout)                         \
   X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline)          \
   X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets)      \
   X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer)              \
   X(vkEndCommandBuffer) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdSetViewport) X(vkCmdSetScissor)    \
   X(vkCmdDraw) X(vkCmdPipelineBarrier) X(vkCmdBeginRendering) X(vkCmdEndRendering) X(vkCreateFence)              \
   X(vkDestroyFence) X(vkWaitForFences) X(vkQueueSubmit)

static struct {
#define NA_FIELD(name) PFN_##name name;
   NA_DEVICE_FUNCS(NA_FIELD)
#undef NA_FIELD
} na;

/* 缺的设备能力写进 why（逗号分隔）；都有时 why 为空串。 */
static void
na_check_caps(char *why, size_t why_size)
{
   why[0] = '\0';
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(g.pd, &props);

   VkPhysicalDeviceVulkan13Features f13;
   memset(&f13, 0, sizeof(f13));
   f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
   VkPhysicalDeviceVulkan12Features f12;
   memset(&f12, 0, sizeof(f12));
   f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
   f12.pNext = &f13;
   VkPhysicalDeviceFeatures2 f2;
   memset(&f2, 0, sizeof(f2));
   f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
   f2.pNext = &f12;

   const int api13 = props.apiVersion >= VK_API_VERSION_1_3 && g_api_instance >= VK_API_VERSION_1_3;
   if (api13)
      vkGetPhysicalDeviceFeatures2(g.pd, &f2);

#define NA_NEED(cond, text)                                                                                        \
   do {                                                                                                            \
      if (!(cond)) {                                                                                               \
         if (why[0] != '\0')                                                                                       \
            strncat(why, ", ", why_size - strlen(why) - 1);                                                         \
         strncat(why, text, why_size - strlen(why) - 1);                                                            \
      }                                                                                                            \
   } while (0)
   NA_NEED(api13, "Vulkan 1.3 instance and device");
   NA_NEED(!api13 || f13.dynamicRendering, "dynamicRendering");
   NA_NEED(!api13 || f12.shaderOutputLayer, "shaderOutputLayer");
   NA_NEED(!api13 || f2.features.fragmentStoresAndAtomics, "fragmentStoresAndAtomics");
   NA_NEED(props.limits.maxFramebufferLayers >= na_layers, "maxFramebufferLayers >= the layer count");
   NA_NEED(props.limits.maxFramebufferWidth >= na_area && props.limits.maxFramebufferHeight >= na_area,
           "maxFramebufferWidth/Height >= the render area");
#undef NA_NEED
}

/* 本项的 Vulkan 调用失败时写出调用与 VkResult，记 FAIL，回到调用方清理。 */
#define NA_TRY(call)                                                                                               \
   do {                                                                                                            \
      const VkResult r_ = (call);                                                                                  \
      if (r_ != VK_SUCCESS) {                                                                                      \
         printf(" FAILED\n");                                                                                      \
         printf("TEST %-13s FAIL  (%s -> %s (%d) in step '%s')\n", na_name, #call, vk_result_str(r_), (int)r_,     \
                g_step);                                                                                           \
         g.fail++;                                                                                                 \
         goto out;                                                                                                 \
      }                                                                                                            \
   } while (0)

static void
run_noattach_layers(uint32_t qfam)
{
   memset(&na, 0, sizeof(na));
   char why[192];
   na_check_caps(why, sizeof(why));
   if (why[0] != '\0') {
      printf("TEST %-13s SKIP  (needs %s)\n", na_name, why);
      return;
   }

   VkDevice dev = VK_NULL_HANDLE;
   VkQueue queue = VK_NULL_HANDLE;
   VkBuffer buf = VK_NULL_HANDLE;
   VkDeviceMemory mem = VK_NULL_HANDLE;
   uint32_t *counts = NULL;
   int coherent = 0;
   VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
   VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
   VkPipelineLayout layout = VK_NULL_HANDLE;
   VkPipeline pipe = VK_NULL_HANDLE;
   VkDescriptorPool dpool = VK_NULL_HANDLE;
   VkDescriptorSet set = VK_NULL_HANDLE;
   VkCommandPool cpool = VK_NULL_HANDLE;
   VkCommandBuffer cmd = VK_NULL_HANDLE;
   VkFence fence = VK_NULL_HANDLE;
   const VkDeviceSize buf_size = NA_MAX_LAYERS * sizeof(uint32_t);

   step_begin("noattach: vkCreateDevice");
   {
      const float prio = 1.0f;
      VkDeviceQueueCreateInfo qci;
      memset(&qci, 0, sizeof(qci));
      qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      qci.queueFamilyIndex = qfam;
      qci.queueCount = 1;
      qci.pQueuePriorities = &prio;
      VkPhysicalDeviceVulkan13Features f13;
      memset(&f13, 0, sizeof(f13));
      f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
      f13.dynamicRendering = VK_TRUE;
      VkPhysicalDeviceVulkan12Features f12;
      memset(&f12, 0, sizeof(f12));
      f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
      f12.shaderOutputLayer = VK_TRUE;
      f12.pNext = &f13;
      VkPhysicalDeviceFeatures feats;
      memset(&feats, 0, sizeof(feats));
      feats.fragmentStoresAndAtomics = VK_TRUE;
      VkDeviceCreateInfo dci;
      memset(&dci, 0, sizeof(dci));
      dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
      dci.pNext = &f12;
      dci.queueCreateInfoCount = 1;
      dci.pQueueCreateInfos = &qci;
      dci.pEnabledFeatures = &feats;
      NA_TRY(vkCreateDevice(g.pd, &dci, NULL, &dev));
   }
#define NA_LOAD(name)                                                                                              \
   na.name = (PFN_##name)vkGetDeviceProcAddr(dev, #name);                                                           \
   if (na.name == NULL) {                                                                                          \
      printf(" FAILED\n");                                                                                         \
      printf("TEST %-13s FAIL  (missing device entry point %s)\n", na_name, #name);                               \
      g.fail++;                                                                                                    \
      goto out;                                                                                                    \
   }
   NA_DEVICE_FUNCS(NA_LOAD)
#undef NA_LOAD
   na.vkGetDeviceQueue(dev, qfam, 0, &queue);
   step_ok();

   step_begin("noattach: counter buffer");
   {
      VkBufferCreateInfo bci;
      memset(&bci, 0, sizeof(bci));
      bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
      bci.size = buf_size;
      bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
      bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
      NA_TRY(na.vkCreateBuffer(dev, &bci, NULL, &buf));
      VkMemoryRequirements req;
      na.vkGetBufferMemoryRequirements(dev, buf, &req);
      const uint32_t mt = find_memtype(&req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      if (mt == UINT32_MAX) {
         printf(" FAILED\n");
         printf("TEST %-13s FAIL  (no host-visible memory type for the counter buffer)\n", na_name);
         g.fail++;
         goto out;
      }
      VkPhysicalDeviceMemoryProperties mp;
      vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
      coherent = (mp.memoryTypes[mt].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
      VkMemoryAllocateInfo mai;
      memset(&mai, 0, sizeof(mai));
      mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
      mai.allocationSize = req.size;
      mai.memoryTypeIndex = mt;
      NA_TRY(na.vkAllocateMemory(dev, &mai, NULL, &mem));
      NA_TRY(na.vkBindBufferMemory(dev, buf, mem, 0));
      void *p = NULL;
      NA_TRY(na.vkMapMemory(dev, mem, 0, VK_WHOLE_SIZE, 0, &p));
      counts = p;
      memset(counts, 0, (size_t)buf_size);
      if (!coherent) {
         VkMappedMemoryRange mr;
         memset(&mr, 0, sizeof(mr));
         mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
         mr.memory = mem;
         mr.size = VK_WHOLE_SIZE;
         NA_TRY(na.vkFlushMappedMemoryRanges(dev, 1, &mr));
      }
   }
   step_ok();

   step_begin("noattach: shaders, layouts, pipeline");
   {
      VkShaderModuleCreateInfo smci;
      memset(&smci, 0, sizeof(smci));
      smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
      smci.codeSize = sizeof(vert_layer_spv);
      smci.pCode = vert_layer_spv;
      NA_TRY(na.vkCreateShaderModule(dev, &smci, NULL, &vs));
      smci.codeSize = sizeof(frag_layer_count_spv);
      smci.pCode = frag_layer_count_spv;
      NA_TRY(na.vkCreateShaderModule(dev, &smci, NULL, &fs));

      VkDescriptorSetLayoutBinding b;
      memset(&b, 0, sizeof(b));
      b.binding = 0;
      b.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      b.descriptorCount = 1;
      b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
      VkDescriptorSetLayoutCreateInfo dslci;
      memset(&dslci, 0, sizeof(dslci));
      dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
      dslci.bindingCount = 1;
      dslci.pBindings = &b;
      NA_TRY(na.vkCreateDescriptorSetLayout(dev, &dslci, NULL, &dsl));
      VkPipelineLayoutCreateInfo plci;
      memset(&plci, 0, sizeof(plci));
      plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      plci.setLayoutCount = 1;
      plci.pSetLayouts = &dsl;
      NA_TRY(na.vkCreatePipelineLayout(dev, &plci, NULL, &layout));

      VkPipelineShaderStageCreateInfo st[2];
      memset(st, 0, sizeof(st));
      st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
      st[0].module = vs;
      st[0].pName = "main";
      st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
      st[1].module = fs;
      st[1].pName = "main";
      VkPipelineVertexInputStateCreateInfo vi;
      memset(&vi, 0, sizeof(vi));
      vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
      VkPipelineInputAssemblyStateCreateInfo ia;
      memset(&ia, 0, sizeof(ia));
      ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
      ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
      VkPipelineViewportStateCreateInfo vp;
      memset(&vp, 0, sizeof(vp));
      vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
      vp.viewportCount = 1;
      vp.scissorCount = 1;
      VkPipelineRasterizationStateCreateInfo rs;
      memset(&rs, 0, sizeof(rs));
      rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
      rs.polygonMode = VK_POLYGON_MODE_FILL;
      rs.cullMode = VK_CULL_MODE_NONE;
      rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
      rs.lineWidth = 1.0f;
      VkPipelineMultisampleStateCreateInfo ms;
      memset(&ms, 0, sizeof(ms));
      ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
      ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
      VkPipelineColorBlendStateCreateInfo cb;
      memset(&cb, 0, sizeof(cb));
      cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
      const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
      VkPipelineDynamicStateCreateInfo ds;
      memset(&ds, 0, sizeof(ds));
      ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
      ds.dynamicStateCount = 2;
      ds.pDynamicStates = dyn;
      /* 动态渲染：没有颜色附件、深度模板格式 UNDEFINED、视图掩码 0 */
      VkPipelineRenderingCreateInfo prci;
      memset(&prci, 0, sizeof(prci));
      prci.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
      VkGraphicsPipelineCreateInfo gp;
      memset(&gp, 0, sizeof(gp));
      gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
      gp.pNext = &prci;
      gp.stageCount = 2;
      gp.pStages = st;
      gp.pVertexInputState = &vi;
      gp.pInputAssemblyState = &ia;
      gp.pViewportState = &vp;
      gp.pRasterizationState = &rs;
      gp.pMultisampleState = &ms;
      gp.pColorBlendState = &cb;
      gp.pDynamicState = &ds;
      gp.layout = layout;
      NA_TRY(na.vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe));

      VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
      VkDescriptorPoolCreateInfo dpci;
      memset(&dpci, 0, sizeof(dpci));
      dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
      dpci.maxSets = 1;
      dpci.poolSizeCount = 1;
      dpci.pPoolSizes = &ps;
      NA_TRY(na.vkCreateDescriptorPool(dev, &dpci, NULL, &dpool));
      VkDescriptorSetAllocateInfo dsai;
      memset(&dsai, 0, sizeof(dsai));
      dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
      dsai.descriptorPool = dpool;
      dsai.descriptorSetCount = 1;
      dsai.pSetLayouts = &dsl;
      NA_TRY(na.vkAllocateDescriptorSets(dev, &dsai, &set));
      VkDescriptorBufferInfo dbi = {buf, 0, buf_size};
      VkWriteDescriptorSet w;
      memset(&w, 0, sizeof(w));
      w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      w.dstSet = set;
      w.dstBinding = 0;
      w.descriptorCount = 1;
      w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      w.pBufferInfo = &dbi;
      na.vkUpdateDescriptorSets(dev, 1, &w, 0, NULL);
   }
   step_ok();

   step_begin("noattach: record");
   {
      VkCommandPoolCreateInfo cpci;
      memset(&cpci, 0, sizeof(cpci));
      cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
      cpci.queueFamilyIndex = qfam;
      NA_TRY(na.vkCreateCommandPool(dev, &cpci, NULL, &cpool));
      VkCommandBufferAllocateInfo cbai;
      memset(&cbai, 0, sizeof(cbai));
      cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cbai.commandPool = cpool;
      cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cbai.commandBufferCount = 1;
      NA_TRY(na.vkAllocateCommandBuffers(dev, &cbai, &cmd));
      VkCommandBufferBeginInfo cbbi;
      memset(&cbbi, 0, sizeof(cbbi));
      cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      NA_TRY(na.vkBeginCommandBuffer(cmd, &cbbi));

      /* 主机写的清零对片元段的原子操作可见 */
      VkMemoryBarrier mb;
      memset(&mb, 0, sizeof(mb));
      mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
      mb.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
      mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
      na.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &mb, 0,
                              NULL, 0, NULL);

      VkRenderingInfo ri;
      memset(&ri, 0, sizeof(ri));
      ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
      ri.renderArea.extent.width = na_area;
      ri.renderArea.extent.height = na_area;
      ri.layerCount = na_layers;
      ri.colorAttachmentCount = 0;
      na.vkCmdBeginRendering(cmd, &ri);
      const VkViewport v = {0.0f, 0.0f, (float)NA_VIEW, (float)NA_VIEW, 0.0f, 1.0f};
      const VkRect2D sc = {{0, 0}, {NA_VIEW, NA_VIEW}};
      na.vkCmdSetViewport(cmd, 0, 1, &v);
      na.vkCmdSetScissor(cmd, 0, 1, &sc);
      na.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
      na.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, NULL);
      na.vkCmdDraw(cmd, 6, na_layers, 0, 0);
      na.vkCmdEndRendering(cmd);

      /* 片元段的原子写对主机读可见 */
      mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
      mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
      na.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0,
                              NULL, 0, NULL);
      NA_TRY(na.vkEndCommandBuffer(cmd));
   }
   step_ok();

   step_begin("noattach: submit + wait");
   double ms;
   {
      VkFenceCreateInfo fci;
      memset(&fci, 0, sizeof(fci));
      fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      NA_TRY(na.vkCreateFence(dev, &fci, NULL, &fence));
      VkSubmitInfo si;
      memset(&si, 0, sizeof(si));
      si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      si.commandBufferCount = 1;
      si.pCommandBuffers = &cmd;
      const double t0 = now_ms();
      NA_TRY(na.vkQueueSubmit(queue, 1, &si, fence));
      const VkResult r = na.vkWaitForFences(dev, 1, &fence, VK_TRUE, g.timeout_ns);
      ms = now_ms() - t0;
      if (r == VK_TIMEOUT) {
         printf(" TIMEOUT\n");
         printf("TIMEOUT: test '%s': fence not signaled after %.0f ms; exiting without cleanup "
                "(the kernel driver must clean up on process exit)\n",
                na_name, (double)g.timeout_ns / 1e6);
         g.fail++;
         finish(EXIT_TIMEOUT);
         fflush(stderr);
         TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
      }
      NA_TRY(r);
   }
   step_ok();

   g_step = "verify noattach";
   if (!coherent) {
      VkMappedMemoryRange mr;
      memset(&mr, 0, sizeof(mr));
      mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
      mr.memory = mem;
      mr.size = VK_WHOLE_SIZE;
      NA_TRY(na.vkInvalidateMappedMemoryRanges(dev, 1, &mr));
   }
   {
      uint32_t hit = 0, bad = 0, first_bad = UINT32_MAX, min_c = UINT32_MAX, max_c = 0;
      for (uint32_t l = 0; l < na_layers; l++) {
         const uint32_t c = counts[l];
         hit += c != 0;
         min_c = c < min_c ? c : min_c;
         max_c = c > max_c ? c : max_c;
         if (c != NA_EXPECT) {
            if (first_bad == UINT32_MAX)
               first_bad = l;
            bad++;
         }
      }
      if (bad == 0) {
         printf("TEST %-13s PASS  (%u layers x %u px, area %ux%u, layers_hit=%u/%u, submit+wait %.3f ms)\n",
                na_name, na_layers, NA_EXPECT, na_area, na_area, hit, na_layers, ms);
         g.pass++;
      } else {
         printf("TEST %-13s FAIL  (mismatch_layers=%u first_bad_layer=%u count=%u expect=%u min=%u max=%u "
                "layers_hit=%u/%u, submit+wait %.3f ms)\n",
                na_name, bad, first_bad, counts[first_bad], NA_EXPECT, min_c, max_c, hit, na_layers, ms);
         g.fail++;
      }
   }

out:
   if (dev != VK_NULL_HANDLE) {
      if (na.vkDeviceWaitIdle != NULL)
         (void)na.vkDeviceWaitIdle(dev); /* DEVICE_LOST 时也要能往下销毁（规范允许） */
      if (fence != VK_NULL_HANDLE)
         na.vkDestroyFence(dev, fence, NULL);
      if (cpool != VK_NULL_HANDLE)
         na.vkDestroyCommandPool(dev, cpool, NULL);
      if (dpool != VK_NULL_HANDLE)
         na.vkDestroyDescriptorPool(dev, dpool, NULL);
      if (pipe != VK_NULL_HANDLE)
         na.vkDestroyPipeline(dev, pipe, NULL);
      if (layout != VK_NULL_HANDLE)
         na.vkDestroyPipelineLayout(dev, layout, NULL);
      if (dsl != VK_NULL_HANDLE)
         na.vkDestroyDescriptorSetLayout(dev, dsl, NULL);
      if (fs != VK_NULL_HANDLE)
         na.vkDestroyShaderModule(dev, fs, NULL);
      if (vs != VK_NULL_HANDLE)
         na.vkDestroyShaderModule(dev, vs, NULL);
      if (counts != NULL)
         na.vkUnmapMemory(dev, mem);
      if (buf != VK_NULL_HANDLE)
         na.vkDestroyBuffer(dev, buf, NULL);
      if (mem != VK_NULL_HANDLE)
         na.vkFreeMemory(dev, mem, NULL);
      /* 取函数指针失败时 vkDestroyDevice 可能还没取到：不用 g.dev 的指针销毁另一台设备，只写一行 */
      if (na.vkDestroyDevice != NULL)
         na.vkDestroyDevice(dev, NULL);
      else
         printf("%s: vkDestroyDevice not loaded, device left to process exit\n", na_name);
   }
}
#undef NA_TRY

/* ------------------------------------------------------------------------------------------------------------------
 * --loop：只提交、不核对的持续负载
 *
 * 给“在负载下读硬件计数器”一类切片用（例如 KMD-DIAG-HWC:counters）：录一次测试 2 的命令缓冲，之后反复提交同一个命令缓冲
 * 并等 fence，不读回、不逐像素核对。核对是 CPU 上做的：一次 submit+wait 14～18 ms，随后的核对几秒不做一次提交，取样窗口
 * 落在核对里就看不到任何 GPU 活，读数因此不能说明计数器。按时长结束，每 every 次提交打一行进度，带累计提交数：
 *
 *   LOOP submits=120 elapsed_ms=1832 per_s=65.5 last_ms=14.9
 *
 * 判据在取样前后各读一次 submits：窗口里涨了，说明这段时间一直在提交，计数器读数才说明问题；不涨说明提交被挡住（例如采样
 * 的 Escape 与 GpuHwcSample 长时间持有 Dev->ReqLock、CtlLock），那时读数同样不说明计数器。--loop 只跑这一项，不与
 * --pf、--texoff-mirror、--na 同用（见 main 的参数核对）；RESULT 的 pass 与 fail 都是 0（这一模式不判像素）。
 * ------------------------------------------------------------------------------------------------------------------ */
static void
run_loop(uint32_t seconds, uint32_t every)
{
   step_begin("record loop load (test 2's triangle)");
   record_triangle(g.cmd[1]);
   step_ok();
   printf("LOOP start seconds=%u every=%u s=%u timeout_ms=%u\n", seconds, every, g.s,
          (uint32_t)(g.timeout_ns / 1000000ull));
   fflush(stdout);
   const double t0 = now_ms();
   const double budget = (double)seconds * 1000.0;
   uint32_t n = 0;
   double last = 0.0;
   g_steps_quiet = 1; /* 每次提交的 4 行步骤时间不打：几秒里几千行，进度行会被淹没 */
   while (now_ms() - t0 < budget) {
      last = submit_and_wait(g.cmd[1], "loop");
      n++;
      if (n % every == 0) {
         const double el = now_ms() - t0;
         printf("LOOP submits=%u elapsed_ms=%.0f per_s=%.2f last_ms=%.3f\n", n, el,
                el > 0.0 ? (double)n * 1000.0 / el : 0.0, last);
         fflush(stdout);
      }
   }
   g_steps_quiet = 0;
   const double el = now_ms() - t0;
   printf("LOOP done submits=%u elapsed_ms=%.0f per_s=%.2f last_ms=%.3f\n", n, el,
          el > 0.0 ? (double)n * 1000.0 / el : 0.0, last);
   fflush(stdout);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 用法与参数
 * ------------------------------------------------------------------------------------------------------------------ */
static void
usage(void)
{
   printf("vkgfx %s\n"
          "usage: vkgfx [-d <device index>] [-t <timeout ms>] [-s <side length>] [-v] [-q] [-x] [--validate]\n"
          "             [--tex-ib] [--tex-firstindex0] [--tex-nonindexed] [--tex-inset] [--tex-flat]\n"
          "             [--tex-noupload] [--tex-split] [--texoff-mirror] [--na <layers>x<side>]... [--pf]\n"
          "             [--loop <seconds> [--loop-every <n>]]\n"
          "  default: first device whose name contains \"Mali\" (else device 0), s 64, timeout 10000 ms\n"
          "  s: 16..2048, multiple of 8; offscreen R8G8B8A8 target, 6 tests (clear, triangle, vbo+ibo+push, depth,\n"
          "     texture, resubmit) plus 2 io16 sub-tests (io16poly, io16store; SKIP when the device lacks\n"
          "     storageInputOutput16 or the trigger's feature), each reported as one TEST line, then\n"
          "     noattach-layers-256 on its own device (dynamic rendering, 0 attachments, 256 layers, 16384x16384\n"
          "     render area, per-layer atomic counts; SKIP without Vulkan 1.3 dynamicRendering, shaderOutputLayer,\n"
          "     fragmentStoresAndAtomics or the layer/size limits)\n"
          "  --na <layers>x<side>  run the no-attachment item with this layer count (1..256, = instance count) and\n"
          "     render area side (16..16384) instead of 256x16384; repeatable (up to 64), run in the given order,\n"
          "     each on its own device, one 'TEST noattach-<layers>x<side>' line each. Nothing on screen. For the\n"
          "     tiler heap evidence run: find the first layer count / side that fails\n"
          "  -v verbose; -q no VK_EXT_debug_utils (VK_DEBUG lines); -x flip one byte of test 1's readback on the\n"
          "  host (checks the checker: expect FAIL, exit 1)\n"
          "  --validate enable VK_LAYER_KHRONOS_validation (PC self-test, S4b-12, needs the Vulkan SDK): print\n"
          "     'VALIDATION <severity> <id>: <msg>' per message + a 'VALIDATION errors=N warnings=M perf=K'\n"
          "     summary; errors>0 -> exit 7; missing layer/debug-utils -> exit 3; implies debug utils even with -q\n"
          "  S4b-10 test-5 isolation switches (default off, combinable):\n"
          "  --tex-ib           no-op: since v1.2 default; kept for the matrix (v1.1 added the then-missing\n"
          "                     vkCmdBindIndexBuffer: up to v1.1 test 5 ran DrawIndexed without an index buffer\n"
          "                     = UB, masked on PC, PanVK fell back to a non-indexed draw of vertices 0..5)\n"
          "  --tex-firstindex0  quad indices duplicated at elements 12..17, bind offset 24 + firstIndex=0\n"
          "  --tex-nonindexed   quad drawn with vkCmdDraw from 6 appended explicit vertices (no index path)\n"
          "  --tex-inset        quad shrunk to +/-0.98 (off the +/-1 clip boundary; checker edges not judged)\n"
          "  --tex-flat         fragment = frag_const red, pipeline without descriptor set (no sampling)\n"
          "  --tex-noupload     skip staging->image copy and barriers (quad interior judged as != clear color)\n"
          "  --tex-split        two triangles in two submits, judged separately (TEST texture-tri1/-tri2,\n"
          "                     RESULT pass=7 when all pass; implies the index buffer bind)\n"
          "  --texoff-mirror    extra test after the others (one more TEST line; not with --tex-inset; needs\n"
          "                     -s >= 48): 4x1 texture whose texel i is (16+32i, 255, 0, 255), NEAREST,\n"
          "                     textureLodOffset with constant offsets -8..7 at texel coordinates -16..23 under\n"
          "                     MIRRORED_REPEAT, REPEAT and CLAMP_TO_EDGE. One static offscreen frame; its top-left\n"
          "                     40x48 px are the result table (column = coordinate, row = mode*16 + offset+8).\n"
          "                     Judged as wrap(k + off). Prints the MIRRORED_REPEAT table ('table off=..' rows,\n"
          "                     one digit per coordinate = texel index read, '?' = not a texel colour) and how\n"
          "                     many cells differ from each candidate formula ('model' rows)\n"
          "exit: 0 pass, 1 mismatch, 2 vulkan-1.dll not loaded, 3 vkCreateInstance failed (or --validate\n"
          "      prerequisites missing), 4 Vulkan error, 5 TIMEOUT, 6 no suitable device / missing format,\n"
          "      7 validation layer reported errors (--validate), 10 abort(), 11 UCRT invalid parameter\n"
          "      (INVALID_PARAMETER block), 64 usage, 0xC00000xx crash (0xC0000409 = fail-fast without CRASH block)\n"
          "  --pf page-fault injection, run after every other item: draws test 3's three vertices from a vertex\n"
          "     buffer of its own that is destroyed, and its memory freed, after recording and before the submit,\n"
          "     so the vertex fetch reads an address with no mapping in this process and the MMU faults; the stream is recorded by\n"
          "     PanVK, so the dump of the faulting job carries the subqueue context and the timestamp chain. Two\n"
          "     endings are expected and neither counts as a test failure: VK_ERROR_DEVICE_LOST (exit 4) or a\n"
          "     fence that never signals (exit 5, TIMEOUT); the conclusion of this mode is in the kernel log\n"
          "     ('E vm: unhandled page fault', CS_FATAL, the pfdump chain lines). A caught fault prints\n"
          "     'PF wait: ...' and exits 0\n"
          "  --test-invalid-param: call _dup(0x10000) to check the INVALID_PARAMETER block (expect exit 11)\n"
          "  --loop <seconds>  sustained-submit load instead of the tests: record test 2's triangle once and resubmit\n"
          "     that command buffer until <seconds> (1..3600) pass, with no readback and no per-pixel check (the check\n"
          "     runs on the CPU, so a sample window over it shows no GPU work at all). Prints 'LOOP submits=<n>\n"
          "     elapsed_ms=<n> per_s=<n> last_ms=<n>' every --loop-every submits and a final 'LOOP done' line;\n"
          "     RESULT then has pass=0 fail=0. Read the submit count before and after a sample window: a rising count\n"
          "     means the load kept submitting, a flat one means its submits were blocked. Runs nothing else, so it\n"
          "     cannot be combined with --pf, --texoff-mirror or --na\n"
          "  --loop-every <n>  progress interval of --loop in submits (1..12000, default 10)\n",
          VKGFX_VERSION);
}

static int
parse_u32(const char *s, uint32_t *out)
{
   char *end = NULL;
   const unsigned long v = strtoul(s, &end, 0);
   if (end == s || *end != '\0' || v > 0xFFFFFFFFul)
      return 0;
   *out = (uint32_t)v;
   return 1;
}

/* --na 的取值 <层数>x<边长>：层数 1..256，边长 16..16384（不小于 16×16 的视口）。 */
static int
parse_na_case(const char *s, uint32_t *layers, uint32_t *area)
{
   char *end = NULL;
   const unsigned long l = strtoul(s, &end, 10);
   if (end == s || *end != 'x')
      return 0;
   const char *as = end + 1;
   const unsigned long a = strtoul(as, &end, 10);
   if (end == as || *end != '\0' || l < 1 || l > NA_MAX_LAYERS || a < NA_VIEW || a > NA_MAX_AREA)
      return 0;
   *layers = (uint32_t)l;
   *area = (uint32_t)a;
   return 1;
}

/* ------------------------------------------------------------------------------------------------------------------
 * main
 * ------------------------------------------------------------------------------------------------------------------ */
int
main(int argc, char **argv)
{
   install_crash_handlers();
   QueryPerformanceFrequency(&g_qpf);
   QueryPerformanceCounter(&g_qpc0);

   uint32_t want_dev = UINT32_MAX, timeout_ms = 10000;
   g.s = 64;
   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (strcmp(a, "-v") == 0) {
         g.verbose = 1;
      } else if (strcmp(a, "-x") == 0) {
         g.inject = 1;
      } else if (strcmp(a, "-q") == 0) {
         g.quiet = 1;
      } else if (strcmp(a, "--validate") == 0) {
         g_validate = 1;
      } else if (strcmp(a, "-d") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &want_dev)) {
         i++;
      } else if (strcmp(a, "-t") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &timeout_ms)) {
         i++;
      } else if (strcmp(a, "-s") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &g.s)) {
         i++;
      } else if (strcmp(a, "--tex-ib") == 0) {
         g.tex_ib = 1;
      } else if (strcmp(a, "--tex-firstindex0") == 0) {
         g.tex_firstindex0 = 1;
      } else if (strcmp(a, "--tex-nonindexed") == 0) {
         g.tex_nonindexed = 1;
      } else if (strcmp(a, "--tex-inset") == 0) {
         g.tex_inset = 1;
      } else if (strcmp(a, "--tex-flat") == 0) {
         g.tex_flat = 1;
      } else if (strcmp(a, "--tex-noupload") == 0) {
         g.tex_noupload = 1;
      } else if (strcmp(a, "--tex-split") == 0) {
         g.tex_split = 1;
      } else if (strcmp(a, "--na") == 0 && i + 1 < argc && na_case_count < NA_MAX_CASES &&
                 parse_na_case(argv[i + 1], &na_cases[na_case_count].layers, &na_cases[na_case_count].area)) {
         na_case_count++;
         i++;
      } else if (strcmp(a, "--texoff-mirror") == 0) {
         g.texoff = 1;
      } else if (strcmp(a, "--pf") == 0) {
         g.pf = 1;
      } else if (strcmp(a, "--loop") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &g.loop_seconds)) {
         g.loop = 1;
         i++;
      } else if (strcmp(a, "--loop-every") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &g.loop_every)) {
         i++;
      } else if (strcmp(a, "--test-invalid-param") == 0) {
         g_step = "--test-invalid-param";
         test_invalid_param();
      } else if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0 || strcmp(a, "/?") == 0) {
         usage();
         return 0;
      } else {
         usage();
         return EXIT_USAGE;
      }
   }
   /* --tex-inset 把全屏四边形缩小，texoff-mirror 的结果表就有画不到的格：两个开关不同时给 */
   if (g.s < 16 || g.s > 2048 || g.s % 8 != 0 || timeout_ms == 0 || (g.texoff && g.tex_inset)) {
      usage();
      return EXIT_USAGE;
   }
   /* --loop 只跑持续提交这一项：与另加测试项的开关（--pf、--texoff-mirror、--na）同用时它们不会运行，按用法错误退出；
    * --loop-every 只在 --loop 里有意义 */
   if (g.loop) {
      if (g.loop_seconds < 1 || g.loop_seconds > 3600 || g.loop_every > 12000) {
         usage();
         return EXIT_USAGE;
      }
      if (g.loop_every == 0)
         g.loop_every = 10;
      if (g.pf || g.texoff || na_case_count != 0) {
         usage();
         return EXIT_USAGE;
      }
   } else if (g.loop_every != 0) {
      usage();
      return EXIT_USAGE;
   }
   g.timeout_ns = (uint64_t)timeout_ms * 1000000ull;

   printf("vkgfx %s, %s build; s %u, timeout %u ms\n", VKGFX_VERSION,
#if defined(_M_ARM64)
          "ARM64",
#elif defined(_M_IX86)
          "x86",
#else
          "x64",
#endif
          g.s, timeout_ms);
   printf("  shaders: vert_tri %.16s vert_vbo %.16s frag_const %.16s frag_push %.16s frag_tex %.16s\n",
          VERT_TRI_SPV_SHA256, VERT_VBO_SPV_SHA256, FRAG_CONST_SPV_SHA256, FRAG_PUSH_SPV_SHA256, FRAG_TEX_SPV_SHA256);
   fflush(stdout);

   /* ---- loader ---- */
   step_begin("LoadLibraryW(vulkan-1.dll)");
   g.lib = LoadLibraryW(L"vulkan-1.dll");
   if (g.lib == NULL) {
      printf(" FAILED (GetLastError %lu)\n", GetLastError());
      return finish(EXIT_NO_LOADER);
   }
   vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(g.lib, "vkGetInstanceProcAddr");
   if (vkGetInstanceProcAddr == NULL) {
      printf(" FAILED (no vkGetInstanceProcAddr)\n");
      return finish(EXIT_NO_LOADER);
   }
#define LOAD_GLOBAL(name) name = (PFN_##name)vkGetInstanceProcAddr(NULL, #name);
   GLOBAL_FUNCS(LOAD_GLOBAL)
#undef LOAD_GLOBAL
   if (vkCreateInstance == NULL) {
      printf(" FAILED (no vkCreateInstance)\n");
      return finish(EXIT_NO_LOADER);
   }
   step_ok();

   uint32_t api_loader = VK_API_VERSION_1_0;
   if (vkEnumerateInstanceVersion != NULL)
      (void)vkEnumerateInstanceVersion(&api_loader);
   printf("instance version %u.%u.%u\n", VK_API_VERSION_MAJOR(api_loader), VK_API_VERSION_MINOR(api_loader),
          VK_API_VERSION_PATCH(api_loader));
   if (api_loader < VK_API_VERSION_1_1) {
      g_step = "vkEnumerateInstanceVersion";
      printf("ERROR: the Vulkan loader is 1.0; SPIR-V 1.3 shaders need a Vulkan 1.1 instance\n");
      return finish(EXIT_INSTANCE);
   }

   /* ---- instance ---- */
   step_begin("vkCreateInstance");
   {
      VkApplicationInfo app;
      memset(&app, 0, sizeof(app));
      app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
      app.pApplicationName = "vkgfx";
      app.applicationVersion = 1;
      app.pEngineName = "gpu-win";
      app.engineVersion = 1;
      /* 加载器支持时按 1.3 建实例：noattach-layers-256 项要 Vulkan 1.3 的设备功能（动态渲染），
       * 其余测试只用 1.0/1.1 核心，不受影响 */
      g_api_instance = api_loader >= VK_API_VERSION_1_3 ? VK_API_VERSION_1_3 : VK_API_VERSION_1_1;
      app.apiVersion = g_api_instance;
      /* VK_EXT_debug_utils：有就启用（--validate 即使有 -q 也要），messenger 同时链在 pNext 上（收 vkCreateInstance 期间的消息） */
      int use_debug = 0;
      if ((!g.quiet || g_validate) && vkEnumerateInstanceExtensionProperties != NULL) {
         VkExtensionProperties ext[256];
         uint32_t next = 256;
         const VkResult r = vkEnumerateInstanceExtensionProperties(NULL, &next, ext);
         for (uint32_t i = 0; (r == VK_SUCCESS || r == VK_INCOMPLETE) && i < next; i++)
            if (strcmp(ext[i].extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0)
               use_debug = 1;
      }
      /* --validate：核 VK_LAYER_KHRONOS_validation 与 VK_EXT_debug_utils 都在，缺了打印一行退出 3（避免假 PASS） */
      if (g_validate) {
         int layer_ok = 0;
         uint32_t nlay = 0;
         if (vkEnumerateInstanceLayerProperties != NULL && vkEnumerateInstanceLayerProperties(&nlay, NULL) == VK_SUCCESS &&
             nlay > 0) {
            VkLayerProperties *lp = (VkLayerProperties *)calloc(nlay, sizeof(*lp));
            if (lp != NULL && vkEnumerateInstanceLayerProperties(&nlay, lp) >= 0)
               for (uint32_t i = 0; i < nlay; i++)
                  layer_ok |= strcmp(lp[i].layerName, VALIDATION_LAYER) == 0;
            free(lp);
         }
         const char *miss = !layer_ok ? "layer " VALIDATION_LAYER " not present (install the Vulkan SDK)"
                                      : !use_debug ? "VK_EXT_debug_utils not exposed by this loader" : NULL;
         if (miss != NULL) {
            printf(" FAILED\nVALIDATION: --validate but %s\n", miss);
            return finish(EXIT_INSTANCE);
         }
      }
      static const char *const debug_ext[] = {VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
      static const char *const validation_layers[] = {VALIDATION_LAYER};
      VkDebugUtilsMessengerCreateInfoEXT mci;
      memset(&mci, 0, sizeof(mci));
      mci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
      mci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                            (g.verbose ? VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT : 0);
      mci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                        VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
      mci.pfnUserCallback = debug_cb;
      VkInstanceCreateInfo ici;
      memset(&ici, 0, sizeof(ici));
      ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
      ici.pApplicationInfo = &app;
      if (use_debug) {
         ici.pNext = &mci;
         ici.enabledExtensionCount = 1;
         ici.ppEnabledExtensionNames = debug_ext;
      }
      ici.enabledLayerCount = g_validate ? 1u : 0u;
      ici.ppEnabledLayerNames = g_validate ? validation_layers : NULL;
      VK_TRY(vkCreateInstance(&ici, NULL, &g.inst));
      if (use_debug) {
         vkCreateDebugUtilsMessengerEXT =
            (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(g.inst, "vkCreateDebugUtilsMessengerEXT");
         vkDestroyDebugUtilsMessengerEXT =
            (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(g.inst, "vkDestroyDebugUtilsMessengerEXT");
         if (vkCreateDebugUtilsMessengerEXT != NULL && vkDestroyDebugUtilsMessengerEXT != NULL &&
             vkCreateDebugUtilsMessengerEXT(g.inst, &mci, NULL, &g.messenger) != VK_SUCCESS)
            g.messenger = VK_NULL_HANDLE;
      }
   }
#define LOAD_INSTANCE(name)                                                                                        \
   name = (PFN_##name)vkGetInstanceProcAddr(g.inst, #name);                                                         \
   if (name == NULL)                                                                                               \
      fail_other(EXIT_VK_ERROR, "missing instance entry point " #name);
   INSTANCE_FUNCS(LOAD_INSTANCE)
#undef LOAD_INSTANCE
   step_ok();

   /* ---- 选物理设备 ---- */
   step_begin("vkEnumeratePhysicalDevices");
   uint32_t ndev = 0;
   {
      /* loader 1.3/1.4：所有驱动合计 0 个设备时返回 VK_ERROR_INITIALIZATION_FAILED（"Failed to detect any valid GPUs"） */
      const VkResult r = vkEnumeratePhysicalDevices(g.inst, &ndev, NULL);
      if (r == VK_ERROR_INITIALIZATION_FAILED)
         ndev = 0;
      else if (r != VK_SUCCESS)
         fail_vk("vkEnumeratePhysicalDevices", r);
   }
   if (ndev == 0)
      fail_other(EXIT_NO_DEVICE, "0 physical devices (PanVK: device missing / not brought up; run vkmini with "
                                 "PANVK_DEBUG=startup)");
   VkPhysicalDevice pds[16];
   if (ndev > 16)
      ndev = 16;
   {
      const VkResult r = vkEnumeratePhysicalDevices(g.inst, &ndev, pds);
      if (r != VK_SUCCESS && r != VK_INCOMPLETE)
         fail_vk("vkEnumeratePhysicalDevices", r);
   }
   step_ok();
   VkPhysicalDeviceProperties props;
   uint32_t pick = UINT32_MAX;
   for (uint32_t i = 0; i < ndev; i++) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(pds[i], &p);
      printf("  device[%u] %s (api %u.%u.%u, vendor 0x%04x, device 0x%08x)\n", i, p.deviceName,
             VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
             VK_API_VERSION_PATCH(p.apiVersion), p.vendorID, p.deviceID);
      if (want_dev == UINT32_MAX && pick == UINT32_MAX && strstr(p.deviceName, "Mali") != NULL)
         pick = i;
   }
   if (want_dev != UINT32_MAX) {
      if (want_dev >= ndev) {
         g_step = "select device";
         printf("ERROR: -d %u but only %u device(s)\n", want_dev, ndev);
         cleanup();
         return finish(EXIT_USAGE);
      }
      pick = want_dev;
   } else if (pick == UINT32_MAX) {
      printf("  no device name contains \"Mali\": using device 0\n");
      pick = 0;
   }
   g.pd = pds[pick];
   vkGetPhysicalDeviceProperties(g.pd, &props);
   snprintf(g.dev_name, sizeof(g.dev_name), "%s", props.deviceName);
   printf("  using device[%u] %s\n", pick, g.dev_name);
   g_step = "select device";
   if (props.apiVersion < VK_API_VERSION_1_1) {
      printf("ERROR: device apiVersion < 1.1 (SPIR-V 1.3 shaders need 1.1)\n");
      cleanup();
      return finish(EXIT_NO_DEVICE);
   }

   /* 队列族：第一个带 GRAPHICS 的 */
   uint32_t qfam = UINT32_MAX;
   {
      uint32_t nq = 0;
      VkQueueFamilyProperties qf[16];
      vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, NULL);
      if (nq > 16)
         nq = 16;
      vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, qf);
      for (uint32_t i = 0; i < nq && qfam == UINT32_MAX; i++)
         if ((qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && qf[i].queueCount > 0)
            qfam = i;
   }
   if (qfam == UINT32_MAX) {
      printf("ERROR: no queue family with GRAPHICS\n");
      cleanup();
      return finish(EXIT_NO_DEVICE);
   }
   printf("  queue family %u\n", qfam);

   /* ---- 设备 ---- */
   step_begin("query features");
   {
      /* 测试 7 要三样：16 位 varying（storageInputOutput16）、非实心多边形模式、顶点阶段
       * 写内存。设备没有的按 SKIP 处理，其它测试不受影响：它们都不用这三样。 */
      VkPhysicalDeviceFeatures feats;
      memset(&feats, 0, sizeof(feats));
      vkGetPhysicalDeviceFeatures(g.pd, &feats);
      g.have_line_poly = feats.fillModeNonSolid ? 1 : 0;
      g.have_vs_store = feats.vertexPipelineStoresAndAtomics ? 1 : 0;

      VkPhysicalDevice16BitStorageFeatures f16;
      memset(&f16, 0, sizeof(f16));
      f16.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES;
      VkPhysicalDeviceFeatures2 f2;
      memset(&f2, 0, sizeof(f2));
      f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      f2.pNext = &f16;
      vkGetPhysicalDeviceFeatures2(g.pd, &f2);
      g.have_io16 = f16.storageInputOutput16 ? 1 : 0;
      printf("  features: storageInputOutput16 %s, fillModeNonSolid %s, vertexPipelineStoresAndAtomics %s\n",
             g.have_io16 ? "ok" : "MISSING", g.have_line_poly ? "ok" : "MISSING",
             g.have_vs_store ? "ok" : "MISSING");
   }
   step_ok();

   step_begin("vkCreateDevice");
   {
      const float prio = 1.0f;
      VkDeviceQueueCreateInfo qci;
      memset(&qci, 0, sizeof(qci));
      qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      qci.queueFamilyIndex = qfam;
      qci.queueCount = 1;
      qci.pQueuePriorities = &prio;
      VkDeviceCreateInfo dci;
      memset(&dci, 0, sizeof(dci));
      dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
      dci.queueCreateInfoCount = 1;
      dci.pQueueCreateInfos = &qci;
      /* 只启用测试 7 要的三样（设备有的才启用）：其余测试只用 Vulkan 1.0/1.1 核心。 */
      VkPhysicalDeviceFeatures feats;
      memset(&feats, 0, sizeof(feats));
      feats.fillModeNonSolid = g.have_line_poly ? VK_TRUE : VK_FALSE;
      feats.vertexPipelineStoresAndAtomics = g.have_vs_store ? VK_TRUE : VK_FALSE;
      VkPhysicalDevice16BitStorageFeatures f16;
      memset(&f16, 0, sizeof(f16));
      f16.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES;
      f16.storageInputOutput16 = g.have_io16 ? VK_TRUE : VK_FALSE;
      dci.pEnabledFeatures = &feats;
      dci.pNext = g.have_io16 ? &f16 : NULL;
      VK_TRY(vkCreateDevice(g.pd, &dci, NULL, &g.dev));
   }
#define LOAD_DEVICE(name)                                                                                          \
   name = (PFN_##name)vkGetDeviceProcAddr(g.dev, #name);                                                            \
   if (name == NULL)                                                                                               \
      fail_other(EXIT_VK_ERROR, "missing device entry point " #name);
   DEVICE_FUNCS(LOAD_DEVICE)
#undef LOAD_DEVICE
   vkGetDeviceQueue(g.dev, qfam, 0, &g.queue);
   if (g.queue == VK_NULL_HANDLE)
      fail_other(EXIT_VK_ERROR, "vkGetDeviceQueue returned NULL");
   step_ok();

   /* ---- 关键格式 ---- */
   step_begin("check formats");
   {
      VkFormatProperties fp;
      vkGetPhysicalDeviceFormatProperties(g.pd, VK_FORMAT_R8G8B8A8_UNORM, &fp);
      const VkFormatFeatureFlags need_color = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
      if ((fp.optimalTilingFeatures & need_color) != need_color)
         fail_other(EXIT_NO_DEVICE, "R8G8B8A8_UNORM (optimal tiling) lacks COLOR_ATTACHMENT|TRANSFER_SRC: every test "
                                    "renders into this offscreen format");
      g.have_tex = (fp.optimalTilingFeatures &
                    (VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT)) ==
                   (VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT);
      vkGetPhysicalDeviceFormatProperties(g.pd, VK_FORMAT_D32_SFLOAT, &fp);
      if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
         g.depth_fmt = VK_FORMAT_D32_SFLOAT;
      else {
         vkGetPhysicalDeviceFormatProperties(g.pd, VK_FORMAT_D16_UNORM, &fp);
         if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
            g.depth_fmt = VK_FORMAT_D16_UNORM;
      }
   }
   step_ok();
   printf("  R8G8B8A8_UNORM color+transfer ok, sampled %s; depth %s\n", g.have_tex ? "ok" : "MISSING (test 5 fails)",
          g.depth_fmt == VK_FORMAT_D32_SFLOAT ? "D32_SFLOAT"
          : g.depth_fmt == VK_FORMAT_D16_UNORM ? "D16_UNORM"
                                               : "none (test 4 fails)");

   /* ---- 缓冲 ---- */
   step_begin("create buffers + memory (5)");
   make_buffer(0, (VkDeviceSize)g.s * g.s * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   make_buffer(1, (VkDeviceSize)sizeof(g_vtx), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
   make_buffer(2, (VkDeviceSize)sizeof(g_idx), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   make_buffer(3, (VkDeviceSize)TEX_DIM * TEX_DIM * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   /* 测试 7 的顶点着色器往这里写一个字：顶点阶段有内存写，驱动才绑内部直通几何着色器 */
   make_buffer(4, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   step_ok();

   step_begin("fill host buffers");
   memcpy(g.map[1], g_vtx, sizeof(g_vtx));
   memcpy(g.map[2], g_idx, sizeof(g_idx));
   if (g.tex_inset) {
      /* --tex-inset：四边形顶点（10..13 与追加段 14..19）缩到 ±0.98；只有测试 5 用这些顶点 */
      float(*v)[3] = (float(*)[3])g.map[1];
      const float q[4][3] = {{-0.98f, -0.98f, 0.0f}, {0.98f, -0.98f, 0.0f}, {0.98f, 0.98f, 0.0f}, {-0.98f, 0.98f, 0.0f}};
      static const uint8_t seq[6] = {0, 1, 2, 0, 2, 3};
      for (int t = 0; t < 4; t++)
         memcpy(v[10 + t], q[t], sizeof(q[0]));
      for (int t = 0; t < 6; t++)
         memcpy(v[14 + t], q[seq[t]], sizeof(q[0]));
   }
   for (uint32_t k = 0; k < TEX_DIM * TEX_DIM; k++)
      ((uint32_t *)g.map[3])[k] = texel_packed(k % TEX_DIM, k / TEX_DIM);
   memset(g.map[4], 0, 16);
   flush_mem(1);
   flush_mem(2);
   flush_mem(3);
   flush_mem(4);
   step_ok();

   /* ---- 图像 ---- */
   step_begin("create images + views");
   make_image(0, VK_FORMAT_R8G8B8A8_UNORM, g.s, g.s,
              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
   if (g.depth_fmt != VK_FORMAT_UNDEFINED)
      make_image(1, g.depth_fmt, g.s, g.s, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
   make_image(2, VK_FORMAT_R8G8B8A8_UNORM, TEX_DIM, TEX_DIM,
              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
   step_ok();

   /* ---- 着色器 ---- */
   step_begin("create 8 shader modules");
   {
      VkShaderModuleCreateInfo smci;
      memset(&smci, 0, sizeof(smci));
      smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
      static const struct {
         const uint32_t *code;
         uint32_t words;
      } codes[8] = {
         {vert_tri_spv, VERT_TRI_SPV_WORDS},  {vert_vbo_spv, VERT_VBO_SPV_WORDS}, {frag_const_spv, FRAG_CONST_SPV_WORDS},
         {frag_push_spv, FRAG_PUSH_SPV_WORDS}, {frag_tex_spv, FRAG_TEX_SPV_WORDS},
         {vert_f16_spv, VERT_F16_SPV_WORDS}, {vert_f16_store_spv, VERT_F16_STORE_SPV_WORDS},
         {frag_f16_spv, FRAG_F16_SPV_WORDS},
      };
      for (int i = 0; i < 8; i++) {
         smci.codeSize = (size_t)codes[i].words * 4u;
         smci.pCode = codes[i].code;
         VK_TRY(vkCreateShaderModule(g.dev, &smci, NULL, &g.sh[i]));
      }
   }
   step_ok();

   /* ---- 布局与 sampler ---- */
   step_begin("descriptor/pipeline layouts");
   {
      VkDescriptorSetLayoutBinding b;
      memset(&b, 0, sizeof(b));
      b.binding = 0;
      b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      b.descriptorCount = 1;
      b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
      VkDescriptorSetLayoutCreateInfo dlci;
      memset(&dlci, 0, sizeof(dlci));
      dlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
      dlci.bindingCount = 1;
      dlci.pBindings = &b;
      VK_TRY(vkCreateDescriptorSetLayout(g.dev, &dlci, NULL, &g.dsl));

      /* [0] 无集合无 push（pipe_tri）；[1] push vec4 (FRAGMENT)（frag_push）；[2] 纹理集合（frag_tex） */
      VkPipelineLayoutCreateInfo plci;
      memset(&plci, 0, sizeof(plci));
      plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &g.layout[0]));

      VkPushConstantRange pr;
      memset(&pr, 0, sizeof(pr));
      pr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
      pr.offset = 0;
      pr.size = 16;
      plci.pushConstantRangeCount = 1;
      plci.pPushConstantRanges = &pr;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &g.layout[1]));

      plci.pushConstantRangeCount = 0;
      plci.pPushConstantRanges = NULL;
      plci.setLayoutCount = 1;
      plci.pSetLayouts = &g.dsl;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &g.layout[2]));

      /* 测试 7 写内存的顶点着色器：set 0 binding 0 的存储缓冲 */
      b.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      b.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
      VK_TRY(vkCreateDescriptorSetLayout(g.dev, &dlci, NULL, &g.dsl_store));
      plci.pSetLayouts = &g.dsl_store;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &g.layout[3]));

      VkSamplerCreateInfo sci;
      memset(&sci, 0, sizeof(sci));
      sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
      sci.magFilter = VK_FILTER_NEAREST;
      sci.minFilter = VK_FILTER_NEAREST;
      sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
      sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
      sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
      sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
      sci.maxLod = 0.0f;
      VK_TRY(vkCreateSampler(g.dev, &sci, NULL, &g.sampler));
   }
   step_ok();

   /* ---- render pass 与 framebuffer ---- */
   step_begin("render passes + framebuffers");
   make_render_pass(&g.rp[0], 0);
   {
      const VkImageView views[1] = {g.view[0]};
      make_framebuffer(&g.fb[0], g.rp[0], 1, views);
   }
   if (g.depth_fmt != VK_FORMAT_UNDEFINED) {
      make_render_pass(&g.rp[1], 1);
      const VkImageView views[2] = {g.view[0], g.view[1]};
      make_framebuffer(&g.fb[1], g.rp[1], 2, views);
   }
   step_ok();

   /* ---- 图形管线 ---- */
   step_begin("vkCreateGraphicsPipelines");
   make_gfx_pipeline(&g.pipe[0], g.sh[0], g.sh[2], g.layout[0], g.rp[0], 0, 0,
                     VK_POLYGON_MODE_FILL); /* vert_tri + frag_const */
   make_gfx_pipeline(&g.pipe[1], g.sh[1], g.sh[3], g.layout[1], g.rp[0], 1, 0,
                     VK_POLYGON_MODE_FILL); /* vert_vbo + frag_push */
   if (g.depth_fmt != VK_FORMAT_UNDEFINED)
      make_gfx_pipeline(&g.pipe[2], g.sh[1], g.sh[3], g.layout[1], g.rp[1], 1, 1,
                        VK_POLYGON_MODE_FILL); /* 同上 + 深度测试 */
   make_gfx_pipeline(&g.pipe[3], g.sh[1], g.sh[4], g.layout[2], g.rp[0], 1, 0,
                     VK_POLYGON_MODE_FILL); /* vert_vbo + frag_tex */
   make_gfx_pipeline(&g.pipe[4], g.sh[1], g.sh[2], g.layout[0], g.rp[0], 1, 0,
                     VK_POLYGON_MODE_FILL); /* --tex-flat：vert_vbo + frag_const，无集合 */

   /* 测试 7：顶点着色器写 f16vec4 输出，分别用非实心多边形模式与写内存的顶点着色器触发
    * 驱动内部的两种几何着色器。设备缺能力时不建这条管线，测试 7 打 SKIP。 */
   if (g.have_io16 && g.have_line_poly)
      make_gfx_pipeline(&g.pipe[5], g.sh[5], g.sh[7], g.layout[0], g.rp[0], 1, 0,
                        VK_POLYGON_MODE_LINE); /* vert_f16 + frag_f16 */
   if (g.have_io16 && g.have_vs_store)
      make_gfx_pipeline(&g.pipe[6], g.sh[6], g.sh[7], g.layout[3], g.rp[0], 1, 0,
                        VK_POLYGON_MODE_FILL); /* vert_f16_store + frag_f16 + 存储缓冲集合 */
   step_ok();

   /* ---- 描述符 ---- */
   step_begin("descriptor pool + set");
   {
      VkDescriptorPoolSize ps;
      ps.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      ps.descriptorCount = 1;
      VkDescriptorPoolCreateInfo dpci;
      memset(&dpci, 0, sizeof(dpci));
      dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
      dpci.maxSets = 1;
      dpci.poolSizeCount = 1;
      dpci.pPoolSizes = &ps;
      VK_TRY(vkCreateDescriptorPool(g.dev, &dpci, NULL, &g.dpool));
      VkDescriptorSetAllocateInfo dsai;
      memset(&dsai, 0, sizeof(dsai));
      dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
      dsai.descriptorPool = g.dpool;
      dsai.descriptorSetCount = 1;
      dsai.pSetLayouts = &g.dsl;
      VK_TRY(vkAllocateDescriptorSets(g.dev, &dsai, &g.set));
      VkDescriptorImageInfo ii;
      memset(&ii, 0, sizeof(ii));
      ii.sampler = g.sampler;
      ii.imageView = g.view[2];
      ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      VkWriteDescriptorSet wr;
      memset(&wr, 0, sizeof(wr));
      wr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      wr.dstSet = g.set;
      wr.dstBinding = 0;
      wr.descriptorCount = 1;
      wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      wr.pImageInfo = &ii;
      vkUpdateDescriptorSets(g.dev, 1, &wr, 0, NULL);

      /* 测试 7 的存储缓冲集合：单独的池，一个 STORAGE_BUFFER 描述符 */
      VkDescriptorPoolSize ps2;
      ps2.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      ps2.descriptorCount = 1;
      memset(&dpci, 0, sizeof(dpci));
      dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
      dpci.maxSets = 1;
      dpci.poolSizeCount = 1;
      dpci.pPoolSizes = &ps2;
      VK_TRY(vkCreateDescriptorPool(g.dev, &dpci, NULL, &g.dpool_store));
      memset(&dsai, 0, sizeof(dsai));
      dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
      dsai.descriptorPool = g.dpool_store;
      dsai.descriptorSetCount = 1;
      dsai.pSetLayouts = &g.dsl_store;
      VK_TRY(vkAllocateDescriptorSets(g.dev, &dsai, &g.set_store));
      VkDescriptorBufferInfo bi;
      memset(&bi, 0, sizeof(bi));
      bi.buffer = g.buf[4];
      bi.offset = 0;
      bi.range = 16;
      memset(&wr, 0, sizeof(wr));
      wr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      wr.dstSet = g.set_store;
      wr.dstBinding = 0;
      wr.descriptorCount = 1;
      wr.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      wr.pBufferInfo = &bi;
      vkUpdateDescriptorSets(g.dev, 1, &wr, 0, NULL);
   }
   step_ok();

   /* ---- command pool / buffers / fence ---- */
   step_begin("command pool + 6 buffers + fence");
   {
      VkCommandPoolCreateInfo cpci;
      memset(&cpci, 0, sizeof(cpci));
      cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
      cpci.queueFamilyIndex = qfam;
      VK_TRY(vkCreateCommandPool(g.dev, &cpci, NULL, &g.cpool));
      VkCommandBufferAllocateInfo cbai;
      memset(&cbai, 0, sizeof(cbai));
      cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cbai.commandPool = g.cpool;
      cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cbai.commandBufferCount = 9; /* cmd[5] 只在 --tex-split 时录制，cmd[6]/[7] 是测试 7，cmd[8] 是 --pf */
      VK_TRY(vkAllocateCommandBuffers(g.dev, &cbai, g.cmd));
      VkFenceCreateInfo fci;
      memset(&fci, 0, sizeof(fci));
      fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      VK_TRY(vkCreateFence(g.dev, &fci, NULL, &g.fence));
   }
   memset(&g_cbbi, 0, sizeof(g_cbbi));
   g_cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   g_cbbi.flags = 0; /* 不是 ONE_TIME_SUBMIT：测试 6 要再提交 cmd[1] */
   memset(g_cvs, 0, sizeof(g_cvs));
   g_cvs[0].color.float32[0] = 0.25f;
   g_cvs[0].color.float32[1] = 0.5f;
   g_cvs[0].color.float32[2] = 0.75f;
   g_cvs[0].color.float32[3] = 1.0f;
   g_cvs[1].depthStencil.depth = 1.0f;
   step_ok();

   /* ---- --loop：只提交、不核对的持续负载，跑完即退出（不跑下面的各项） ---- */
   if (g.loop) {
      run_loop(g.loop_seconds, g.loop_every);
      step_begin("destroy all objects");
      cleanup();
      step_ok();
      return finish(EXIT_PASS);
   }

   /* ---- 测试 1：clear ---- */
   printf("-- test 1 clear: render pass loadOp CLEAR to (0.25, 0.5, 0.75, 1), no draw\n");
   step_begin("record clear");
   record_clear(g.cmd[0]);
   step_ok();
   double ms = submit_and_wait(g.cmd[0], "clear");
   g_step = "verify clear";
   invalidate_mem(0);
   if (g.inject) {
      const size_t p = ((size_t)(g.s / 2) * g.s + (g.s / 2)) * 4;
      ((uint8_t *)g.map[0])[p] ^= 0xFFu; /* -x：故意改坏一个读回像素（整字节取反，±1 容差拦不住的幅度），验证判定与退出码 1 */
      printf("  -x: inverted channel 0 of px(%u,%u) on the host before verifying\n", g.s / 2, g.s / 2);
   }
   uint32_t bad = verify_image("clear", EK_CLEAR, NULL);
   report("clear", bad, ms);

   /* ---- 测试 2：triangle ---- */
   printf("-- test 2 triangle: gl_VertexIndex triangle NDC (-1,-1)(1,-1)(-1,1), frag_const red\n");
   step_begin("record triangle");
   record_triangle(g.cmd[1]);
   step_ok();
   ms = submit_and_wait(g.cmd[1], "triangle");
   g_step = "verify triangle";
   invalidate_mem(0);
   bad = verify_image("triangle", EK_TRIANGLE, RED_RGBA);
   report("triangle", bad, ms);

   /* ---- 测试 3：vbo+ibo+push ---- */
   printf("-- test 3 vbo+ibo+push: right-half rectangle (4 vtx + 6 idx), color from push constant (0.2, 0.8, 0.4, 1)\n");
   step_begin("record vbo+ibo+push");
   record_vbo_push(g.cmd[2]);
   step_ok();
   ms = submit_and_wait(g.cmd[2], "vbo+ibo+push");
   g_step = "verify vbo+ibo+push";
   invalidate_mem(0);
   bad = verify_image("vbo+ibo+push", EK_RECT, PUSH_RGBA);
   report("vbo+ibo+push", bad, ms);

   /* ---- 测试 4：depth ---- */
   printf("-- test 4 depth: near green z=0.3 then far blue z=0.7 (same triangle), depthTest LESS -> stays green\n");
   if (g.depth_fmt == VK_FORMAT_UNDEFINED) {
      g.fail++;
      printf("TEST %-13s FAIL  (no depth attachment format: D32_SFLOAT and D16_UNORM both lack "
             "DEPTH_STENCIL_ATTACHMENT)\n",
             "depth");
   } else {
      step_begin("record depth");
      record_depth(g.cmd[3]);
      step_ok();
      ms = submit_and_wait(g.cmd[3], "depth");
      g_step = "verify depth";
      invalidate_mem(0);
      bad = verify_image("depth", EK_TRIANGLE, GREEN_RGBA);
      report("depth", bad, ms);
   }

   /* ---- 测试 5：texture ---- */
   printf("-- test 5 texture: 8x8 checker -> staging -> image -> combined image sampler (NEAREST, CLAMP), full-screen quad\n");
   if (g.tex_ib || g.tex_firstindex0 || g.tex_nonindexed || g.tex_inset || g.tex_flat || g.tex_noupload || g.tex_split)
      printf("  S4b-10 switches:%s%s%s%s%s%s%s\n", g.tex_ib ? " --tex-ib" : "",
             g.tex_firstindex0 ? " --tex-firstindex0" : "", g.tex_nonindexed ? " --tex-nonindexed" : "",
             g.tex_inset ? " --tex-inset" : "", g.tex_flat ? " --tex-flat" : "", g.tex_noupload ? " --tex-noupload" : "",
             g.tex_split ? " --tex-split" : "");
   if (!g.have_tex) {
      g.fail++;
      printf("TEST %-13s FAIL  (R8G8B8A8_UNORM lacks SAMPLED_IMAGE|TRANSFER_DST: cannot upload or sample)\n", "texture");
   } else if (g.tex_split) {
      /* 两个三角形分两次提交各自判定：tri1 = (10,11,12)（全屏四边形下半），tri2 = (10,12,13)（上半）；
       * 各出一行 TEST（全过时 RESULT pass=7） */
      step_begin("record texture tri1");
      record_texture(g.cmd[4], 1);
      step_ok();
      ms = submit_and_wait(g.cmd[4], "texture-tri1");
      g_step = "verify texture-tri1";
      invalidate_mem(0);
      g.tex_phase = 1;
      bad = verify_image("texture-tri1", EK_CHECKER, NULL);
      report("texture-tri1", bad, ms);

      step_begin("record texture tri2");
      record_texture(g.cmd[5], 2);
      step_ok();
      ms = submit_and_wait(g.cmd[5], "texture-tri2");
      g_step = "verify texture-tri2";
      invalidate_mem(0);
      g.tex_phase = 2;
      bad = verify_image("texture-tri2", EK_CHECKER, NULL);
      report("texture-tri2", bad, ms);
      g.tex_phase = 0;
   } else {
      step_begin("record texture");
      record_texture(g.cmd[4], 0);
      step_ok();
      ms = submit_and_wait(g.cmd[4], "texture");
      g_step = "verify texture";
      invalidate_mem(0);
      bad = verify_image("texture", EK_CHECKER, NULL);
      report("texture", bad, ms);
   }

   /* ---- 测试 7：16 位 varying 的两种内部几何着色器 ---- */
   printf("-- test 7 io16poly/io16store: vert_f16 writes f16vec4 (1.0, 0.0, 0.5, 1.0) at location 0, frag_f16 "
          "writes the four components; triggered by VK_POLYGON_MODE_LINE and by a vertex shader storing to a "
          "buffer\n");
   if (g.have_io16 && g.have_line_poly) {
      step_begin("record io16poly");
      record_io16(g.cmd[6], 5, 0);
      step_ok();
      ms = submit_and_wait(g.cmd[6], "io16poly");
      g_step = "verify io16poly";
      invalidate_mem(0);
      bad = verify_io16("io16poly", 1);
      report("io16poly", bad, ms);
   } else {
      /* 没这两样能力时这一笔没法运行：打 SKIP 并写原因，不计入通过数 */
      printf("TEST %-13s SKIP  (needs %s)\n", "io16poly",
             !g.have_io16 ? "storageInputOutput16 (16-bit varyings)" : "fillModeNonSolid (VK_POLYGON_MODE_LINE)");
   }
   if (g.have_io16 && g.have_vs_store) {
      step_begin("record io16store");
      record_io16(g.cmd[7], 6, 1);
      step_ok();
      ms = submit_and_wait(g.cmd[7], "io16store");
      g_step = "verify io16store";
      invalidate_mem(0);
      bad = verify_io16("io16store", 0);
      report("io16store", bad, ms);
   } else {
      printf("TEST %-13s SKIP  (needs %s)\n", "io16store",
             !g.have_io16 ? "storageInputOutput16 (16-bit varyings)"
                          : "vertexPipelineStoresAndAtomics (vertex shader storing to a buffer)");
   }

   /* ---- 测试 6：resubmit（不重录 cmd[1]） ---- */
   printf("-- test 6 resubmit: submit test 2's command buffer again without re-recording (fence reuse)\n");
   ms = submit_and_wait(g.cmd[1], "resubmit");
   g_step = "verify resubmit";
   invalidate_mem(0);
   bad = verify_image("resubmit", EK_TRIANGLE, RED_RGBA);
   report("resubmit", bad, ms);

   /* ---- texoff-mirror 项（给了 --texoff-mirror 才运行） ---- */
   if (g.texoff) {
      printf("-- texoff-mirror: 4x1 texture, NEAREST, textureLodOffset with offsets -8..7 at texel coordinates -16..23 "
             "under MIRRORED_REPEAT / REPEAT / CLAMP_TO_EDGE; 40x48 px result table, judged as wrap(k + off)\n");
      if (!g.have_tex || g.s < TM_ROWS) {
         printf("TEST %-13s SKIP  (needs %s)\n", "texoff-mirror",
                !g.have_tex ? "R8G8B8A8_UNORM with SAMPLED_IMAGE|TRANSFER_DST" : "-s 48 or larger for the 40x48 table");
      } else {
         step_begin("create texoff-mirror objects (16 pipelines)");
         tm_create();
         step_ok();
         step_begin("record texoff-mirror");
         tm_record(g.tm_cmd);
         step_ok();
         ms = submit_and_wait(g.tm_cmd, "texoff-mirror");
         g_step = "verify texoff-mirror";
         invalidate_mem(0);
         bad = tm_verify();
         report("texoff-mirror", bad, ms);
      }
   }

   /* ---- noattach-layers-256（自己建设备，排在最后）；给了 --na 时改为按次序运行给出的各组 ---- */
   for (uint32_t c = 0; c < (na_case_count ? na_case_count : 1u); c++) {
      if (na_case_count) {
         na_layers = na_cases[c].layers;
         na_area = na_cases[c].area;
         snprintf(na_name, sizeof(na_name), "noattach-%ux%u", na_layers, na_area);
      }
      printf("-- %s: dynamic rendering, 0 attachments, layerCount %u, render area %ux%u, "
             "16x16 viewport; vkCmdDraw(6, %u) writes gl_Layer = gl_InstanceIndex, the fragment stage adds 1 to "
             "the layer's counter; expect 256 per layer\n",
             na_name, na_layers, na_area, na_area, na_layers);
      run_noattach_layers(qfam);
   }

   /* ---- --pf：页错误注入（排在所有其它项之后） ---- */
   if (g.pf)
      run_pf_inject(g.cmd[8]);

   /* ---- 清理 ---- */
   step_begin("destroy all objects");
   cleanup();
   step_ok();
   return finish(g.fail == 0 ? EXIT_PASS : EXIT_MISMATCH);
}

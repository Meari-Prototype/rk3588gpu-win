/*
 * gpu-win/mesa/tests/vkmini/vkmini.c：零依赖的 Vulkan 枚举小程序（代替板上没有的 vulkaninfo）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PROBE
 *
 * 设计：
 *   * 不链 vulkan-1.lib：LoadLibraryW(L"vulkan-1.dll")（板上是 C:\Windows\System32\vulkan-1.dll）+ GetProcAddress 取
 *     vkGetInstanceProcAddr，其余函数全部经它取（VK_NO_PROTOTYPES）。头文件用 Mesa 源码树里的 include/vulkan（只读）。
 *   * 打印：loader 路径、vkEnumerateInstanceVersion、instance 层与扩展计数、每个物理设备的 VkPhysicalDeviceProperties、
 *     VkPhysicalDeviceDriverProperties（driverName/driverInfo，经 vkGetPhysicalDeviceProperties2）、子组属性、队列族、
 *     内存堆与类型、设备扩展（数目 + 前 16 个名字；-v 全部）、limits 里与计算相关的几项。
 *   * 输出全是 ASCII 英文（板上经 ssh 看，避免代码页问题）；每节后 fflush，崩溃时已打印的内容不丢。
 *   * 崩溃取证：SetUnhandledExceptionFilter 打印异常码、当前步骤与出错地址；x64/ARM64 另用 .pdata 打印调用栈
 *     （"模块+偏移"，用 PDB 可还原到源码行），x86 不调用 64 位专用展开接口；
 *     SIGABRT（Mesa assert/unreachable → abort）打印当前步骤后退出码 10；SetErrorMode 关掉 WER 对话框（ssh 会话里会卡住）。
 *
 * 用法：vkmini [-v] [-q] [--validate]
 *       vkmini --load-icd <dll>      不经 loader 直接加载 ICD：Win32 错误码、3 个 vk_icd* 导出、接口版本协商
 *       vkmini --test-crash | --test-abort | --test-invalid-param   只为验证取证代码（写空指针 / 调 abort /
 *                                    拿 0x10000 调 _dup）
 *   -v 打印全部层与扩展名（并收 INFO 级调试消息）；-q 不启用 VK_EXT_debug_utils。
 *   --validate（电脑上自测用，需要 Vulkan SDK）：vkCreateInstance 时启用 VK_LAYER_KHRONOS_validation（缺层
 *     打印一行退出 3，避免"没装层却报 PASS"）；消息按 severity 逐条打 "VALIDATION <severity> <id>: <message 前 200 字符>"，
 *     结束打 "VALIDATION errors=N warnings=M perf=K"，errors>0 退出 7；隐含 VK_EXT_debug_utils（即使有 -q）；与 --load-icd 互斥。
 * VK_EXT_debug_utils：instance 支持时缺省启用并注册 messenger，驱动与 loader 的 WARN/ERROR 消息打成 "VK_DEBUG ..." 行
 *   （Mesa debugoptimized 构建里 vk_errorf 的原因说明只走这条路，不进 stderr）。
 * 0 设备：loader 1.3/1.4 在所有驱动合计 0 个设备时让 vkEnumeratePhysicalDevices 返回 VK_ERROR_INITIALIZATION_FAILED
 *   （loader 日志 "Failed to detect any valid GPUs"），本程序按 0 个设备算（退出码 1）。
 * 退出码：0 = 至少 1 个物理设备；1 = loader 与 instance 正常但 0 个物理设备；2 = vulkan-1.dll 加载失败或缺
 *         vkGetInstanceProcAddr；3 = vkCreateInstance 失败（VK_ERROR_INCOMPATIBLE_DRIVER = loader 没找到可用的 ICD），
 *         或 --validate 缺的层 / VK_EXT_debug_utils；4 = 其它 Vulkan 调用失败；7 = --validate 下层报过 error；
 *         10 = abort()；11 = UCRT 参数校验失败（先打印 INVALID_PARAMETER 段：步骤 +
 *         "模块+偏移"栈）；64 = 用法错误；0xC0000005 等 = 崩溃（异常码，先打印 CRASH 段；0xC0000409 = fail-fast，
 *         没有 CRASH 段，来源是 /GS、abort 上报或没被接住的参数校验）。
 *         --load-icd：0 = 加载、导出、协商都正常；2 = LoadLibraryExW 失败（打印 Win32 错误码）；4 = 导出缺或协商失败。
 * 最后一行：RESULT devices=<n> mali=<k> exit=<码>（板上验收脚本按它判）。
 *
 * 编译：mesa/tests/build-tests.ps1 -Arch x64|x86|arm64（clang-cl /W4 /WX，混合 CRT，只依赖系统 DLL）。
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_NO_PROTOTYPES
#include <windows.h>
#include "probe_umd_id.h"

#include <io.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

#define VKMINI_VERSION "1.2 (gpu-win S4b-12, 2026-10-11)"
#define EXT_PREVIEW 16 /* 不带 -v 时每台设备打印的扩展名个数 */
#define VALIDATION_LAYER "VK_LAYER_KHRONOS_validation"

enum {
   EXIT_DEVICES = 0,
   EXIT_NO_DEVICE = 1,
   EXIT_NO_LOADER = 2,
   EXIT_INSTANCE = 3,
   EXIT_VK_ERROR = 4,
   EXIT_VALIDATION = 7,
   EXIT_ABORT = 10,
   EXIT_INVALID_PARAM = 11,
   EXIT_USAGE = 64,
};

/* ------------------------------------------------------------------------------------------------------------------
 * 崩溃取证（与 vkcompute.c 相同的一段，两个程序各自单文件，故重复）
 * ------------------------------------------------------------------------------------------------------------------ */
static const char *volatile g_step = "startup";

#if defined(_M_ARM64)
#define CTX_PC(c) ((c).Pc)
#elif defined(_M_X64)
#define CTX_PC(c) ((c).Rip)
#elif !defined(_M_IX86)
#error "vkmini: only x64, x86 and ARM64 are supported"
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
   fprintf(stderr, "RESULT devices=? mali=? exit=crash\n");
   fflush(stderr);
   return EXCEPTION_EXECUTE_HANDLER; /* 进程以异常码退出 */
}

static void
on_abort(int sig)
{
   (void)sig;
   fflush(stdout);
   fprintf(stderr, "\nABORT: abort() during step '%s' (Mesa assert / unreachable?)\nRESULT devices=? mali=? exit=%d\n",
           g_step, EXIT_ABORT);
   fflush(stderr);
   _exit(EXIT_ABORT);
}

/* --test-crash / --test-abort：在电脑上验证上面两段取证代码（写空指针 / 调 abort） */
static volatile int *volatile g_null_ptr;

static __declspec(noinline) void
test_crash(void)
{
   *g_null_ptr = 1;
}

/* UCRT 参数校验失败（例如把不是 CRT fd 的值交给 _dup/_close/_read）：缺省处理是 _invoke_watson → __fastfail，
 * 进程直接以 0xC0000409 结束，不进 SEH，上面的 crash_filter 拿不到。
 * exe 与 ICD 共用 ucrtbase.dll（混合 CRT），这里装的全局处理函数对 vulkan_panfrost.dll 里的调用同样生效。
 * 打印步骤 + RtlCaptureStackBackTrace 的"模块+偏移"（#0 是本函数，往下是 ucrtbase 与调用者），然后以退出码 11 结束：
 * 不返回——返回的话 CRT 函数会带 EBADF/EINVAL 继续执行，驱动状态不可预期。release UCRT 传进来的 expr/func/file 都是 NULL。 */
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
   /* 板上 ARM64 实测：RtlCaptureStackBackTrace 在 ucrtbase 里两帧就停，到不了调用者模块；再用 .pdata 逐帧展开
    * （与 crash_filter 同法）补一份，标 u1、u2…（u1 = 调用本函数的 ucrtbase 帧，往下是 _dup 等与它的调用者）。 */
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
   fprintf(stderr, "RESULT devices=? mali=? exit=%d\n", EXIT_INVALID_PARAM);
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
 * 小工具
 * ------------------------------------------------------------------------------------------------------------------ */
static LARGE_INTEGER g_qpf, g_qpc0;

static double
now_ms(void)
{
   LARGE_INTEGER c;
   QueryPerformanceCounter(&c);
   return (double)(c.QuadPart - g_qpc0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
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
   R(VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS) R(VK_PIPELINE_COMPILE_REQUIRED)
#undef R
   default: return "VK_RESULT_?";
   }
}

static void
fmt_version(char *buf, size_t n, uint32_t v)
{
   if (VK_API_VERSION_VARIANT(v) != 0)
      snprintf(buf, n, "%u.%u.%u (variant %u)", VK_API_VERSION_MAJOR(v), VK_API_VERSION_MINOR(v),
               VK_API_VERSION_PATCH(v), VK_API_VERSION_VARIANT(v));
   else
      snprintf(buf, n, "%u.%u.%u", VK_API_VERSION_MAJOR(v), VK_API_VERSION_MINOR(v), VK_API_VERSION_PATCH(v));
}

static const char *
device_type_str(VkPhysicalDeviceType t)
{
   switch (t) {
   case VK_PHYSICAL_DEVICE_TYPE_OTHER: return "OTHER";
   case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "INTEGRATED_GPU";
   case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "DISCRETE_GPU";
   case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "VIRTUAL_GPU";
   case VK_PHYSICAL_DEVICE_TYPE_CPU: return "CPU";
   default: return "?";
   }
}

static const char *
driver_id_str(VkDriverId id)
{
   switch (id) {
   case VK_DRIVER_ID_AMD_PROPRIETARY: return "AMD_PROPRIETARY";
   case VK_DRIVER_ID_MESA_RADV: return "MESA_RADV";
   case VK_DRIVER_ID_NVIDIA_PROPRIETARY: return "NVIDIA_PROPRIETARY";
   case VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS: return "INTEL_PROPRIETARY_WINDOWS";
   case VK_DRIVER_ID_QUALCOMM_PROPRIETARY: return "QUALCOMM_PROPRIETARY";
   case VK_DRIVER_ID_ARM_PROPRIETARY: return "ARM_PROPRIETARY";
   case VK_DRIVER_ID_GOOGLE_SWIFTSHADER: return "GOOGLE_SWIFTSHADER";
   case VK_DRIVER_ID_MESA_LLVMPIPE: return "MESA_LLVMPIPE";
   case VK_DRIVER_ID_MESA_PANVK: return "MESA_PANVK";
   case VK_DRIVER_ID_MESA_DOZEN: return "MESA_DOZEN";
   default: return "?";
   }
}

/* 把位掩码按名字表拼成 "A|B|0x..." */
struct bit_name {
   uint32_t bit;
   const char *name;
};

static void
fmt_flags(char *buf, size_t n, uint32_t flags, const struct bit_name *names, size_t count)
{
   size_t len = 0;
   buf[0] = '\0';
   if (flags == 0) {
      snprintf(buf, n, "0");
      return;
   }
   for (size_t i = 0; i < count; i++) {
      if (flags & names[i].bit) {
         len += (size_t)snprintf(buf + len, len < n ? n - len : 0, "%s%s", len ? "|" : "", names[i].name);
         flags &= ~names[i].bit;
      }
   }
   if (flags != 0 && len < n)
      snprintf(buf + len, n - len, "%s0x%x", len ? "|" : "", flags);
}

static const struct bit_name queue_bits[] = {
   {VK_QUEUE_GRAPHICS_BIT, "GRAPHICS"},
   {VK_QUEUE_COMPUTE_BIT, "COMPUTE"},
   {VK_QUEUE_TRANSFER_BIT, "TRANSFER"},
   {VK_QUEUE_SPARSE_BINDING_BIT, "SPARSE_BINDING"},
   {VK_QUEUE_PROTECTED_BIT, "PROTECTED"},
   {VK_QUEUE_VIDEO_DECODE_BIT_KHR, "VIDEO_DECODE"},
   {VK_QUEUE_VIDEO_ENCODE_BIT_KHR, "VIDEO_ENCODE"},
};

static const struct bit_name heap_bits[] = {
   {VK_MEMORY_HEAP_DEVICE_LOCAL_BIT, "DEVICE_LOCAL"},
   {VK_MEMORY_HEAP_MULTI_INSTANCE_BIT, "MULTI_INSTANCE"},
};

static const struct bit_name memtype_bits[] = {
   {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, "DEVICE_LOCAL"},
   {VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, "HOST_VISIBLE"},
   {VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, "HOST_COHERENT"},
   {VK_MEMORY_PROPERTY_HOST_CACHED_BIT, "HOST_CACHED"},
   {VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT, "LAZILY_ALLOCATED"},
   {VK_MEMORY_PROPERTY_PROTECTED_BIT, "PROTECTED"},
   {VK_MEMORY_PROPERTY_DEVICE_COHERENT_BIT_AMD, "DEVICE_COHERENT_AMD"},
   {VK_MEMORY_PROPERTY_DEVICE_UNCACHED_BIT_AMD, "DEVICE_UNCACHED_AMD"},
};

static const struct bit_name stage_bits[] = {
   {VK_SHADER_STAGE_VERTEX_BIT, "VERTEX"},
   {VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, "TESS_CTRL"},
   {VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, "TESS_EVAL"},
   {VK_SHADER_STAGE_GEOMETRY_BIT, "GEOMETRY"},
   {VK_SHADER_STAGE_FRAGMENT_BIT, "FRAGMENT"},
   {VK_SHADER_STAGE_COMPUTE_BIT, "COMPUTE"},
};

static const struct bit_name subgroup_op_bits[] = {
   {VK_SUBGROUP_FEATURE_BASIC_BIT, "BASIC"},
   {VK_SUBGROUP_FEATURE_VOTE_BIT, "VOTE"},
   {VK_SUBGROUP_FEATURE_ARITHMETIC_BIT, "ARITHMETIC"},
   {VK_SUBGROUP_FEATURE_BALLOT_BIT, "BALLOT"},
   {VK_SUBGROUP_FEATURE_SHUFFLE_BIT, "SHUFFLE"},
   {VK_SUBGROUP_FEATURE_SHUFFLE_RELATIVE_BIT, "SHUFFLE_RELATIVE"},
   {VK_SUBGROUP_FEATURE_CLUSTERED_BIT, "CLUSTERED"},
   {VK_SUBGROUP_FEATURE_QUAD_BIT, "QUAD"},
   {VK_SUBGROUP_FEATURE_ROTATE_BIT, "ROTATE"},
   {VK_SUBGROUP_FEATURE_ROTATE_CLUSTERED_BIT, "ROTATE_CLUSTERED"},
};

#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))

static int
has_ext(const VkExtensionProperties *exts, uint32_t n, const char *name)
{
   for (uint32_t i = 0; i < n; i++)
      if (strcmp(exts[i].extensionName, name) == 0)
         return 1;
   return 0;
}

static void
print_env(const char *name)
{
   char buf[512];
   DWORD n = GetEnvironmentVariableA(name, buf, (DWORD)sizeof(buf));
   if (n > 0 && n < sizeof(buf))
      printf("env %s=%s\n", name, buf);
}

/* ------------------------------------------------------------------------------------------------------------------
 * Vulkan 函数指针（全部经 vkGetInstanceProcAddr 取）
 * ------------------------------------------------------------------------------------------------------------------ */
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
static PFN_vkEnumerateInstanceVersion vkEnumerateInstanceVersion; /* loader 1.0 没有 */
static PFN_vkEnumerateInstanceLayerProperties vkEnumerateInstanceLayerProperties;
static PFN_vkEnumerateInstanceExtensionProperties vkEnumerateInstanceExtensionProperties;
static PFN_vkCreateInstance vkCreateInstance;

static PFN_vkDestroyInstance vkDestroyInstance;
static PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices;
static PFN_vkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties;
static PFN_vkGetPhysicalDeviceProperties2 vkGetPhysicalDeviceProperties2;       /* 1.1 核心，可能为 NULL */
static PFN_vkGetPhysicalDeviceProperties2KHR vkGetPhysicalDeviceProperties2KHR; /* 扩展版，可能为 NULL */
static PFN_vkGetPhysicalDeviceQueueFamilyProperties vkGetPhysicalDeviceQueueFamilyProperties;
static PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties;
static PFN_vkEnumerateDeviceExtensionProperties vkEnumerateDeviceExtensionProperties;
static PFN_vkCreateDebugUtilsMessengerEXT vkCreateDebugUtilsMessengerEXT;   /* 启用 VK_EXT_debug_utils 时 */
static PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT;

static int g_verbose;
static int g_quiet;    /* -q：不启用 VK_EXT_debug_utils */
static int g_validate; /* --validate：启用 VK_LAYER_KHRONOS_validation 并按 severity 计数 */
static unsigned g_val_errors, g_val_warnings, g_val_perf;

/* VK_EXT_debug_utils 回调：Mesa 的 debugoptimized 构建（MESA_DEBUG=0）里 vk_errorf 的说明文字（例如 PanVK 打不开设备、
 * 查不到内核版本的原因）只送给应用注册的 messenger，不进 stderr；loader 自己的告警也走这里。打印到 stdout，与步骤同序。
 * --validate：改打 "VALIDATION <severity> <messageIdName>: <message 前 200 字符>" 并按 severity 计数，汇总行在 finish()。 */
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
      printf("VALIDATION %s %s: %.200s\n", s, data && data->pMessageIdName ? data->pMessageIdName : "-",
             data && data->pMessage ? data->pMessage : "");
      fflush(stdout);
      return VK_FALSE;
   }
   const char *s = sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT     ? "ERROR"
                   : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ? "WARN"
                   : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT    ? "INFO"
                                                                            : "VERBOSE";
   printf("VK_DEBUG %s [%s] %s\n", s, data && data->pMessageIdName ? data->pMessageIdName : "-",
          data && data->pMessage ? data->pMessage : "");
   fflush(stdout);
   return VK_FALSE;
}

static void
fill_messenger_info(VkDebugUtilsMessengerCreateInfoEXT *mci)
{
   memset(mci, 0, sizeof(*mci));
   mci->sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
   mci->messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                          (g_verbose ? VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT : 0);
   mci->messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                      VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
   mci->pfnUserCallback = debug_cb;
}

/* --load-icd <dll>：不经 loader，直接 LoadLibraryExW 这个 ICD，打印 Win32 错误码，核对 3 个 vk_icd* 导出并做一次接口
 * 版本协商。loader 只说 "Failed loading library associated with ICD JSON"，不给原因；这里给出 126（依赖的 DLL 缺或路径
 * 错）/ 193（不是本机架构的映像）/ 1114（DllMain/CRT 初始化失败）等。 */
static int
load_icd(const char *path)
{
   g_step = "--load-icd";
   wchar_t wpath[MAX_PATH];
   if (MultiByteToWideChar(CP_ACP, 0, path, -1, wpath, MAX_PATH) == 0) {
      printf("load-icd: bad path\n");
      return EXIT_USAGE;
   }
   printf("load-icd: LoadLibraryExW(%s, LOAD_WITH_ALTERED_SEARCH_PATH)\n", path);
   fflush(stdout);
   const double t0 = now_ms();
   HMODULE m = LoadLibraryExW(wpath, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
   const DWORD err = GetLastError();
   if (m == NULL) {
      char msg[256] = "";
      /* 只要英文消息（板上经 ssh 看；系统没有英文资源时就只打错误码与下面的提示） */
      FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, err,
                     MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), msg, (DWORD)sizeof(msg), NULL);
      for (char *c = msg; *c; c++)
         if (*c == '\r' || *c == '\n')
            *c = ' ';
      printf("load-icd: FAILED, GetLastError %lu: %s%s\n", err, msg,
             err == ERROR_MOD_NOT_FOUND     ? "[a dependent DLL is missing, or the path is wrong]"
             : err == ERROR_BAD_EXE_FORMAT  ? "[not an image for this CPU architecture]"
             : err == ERROR_DLL_INIT_FAILED ? "[DllMain / CRT initialisation failed]"
             : err == ERROR_ACCESS_DENIED   ? "[access denied]"
                                            : "");
      printf("RESULT load-icd=fail error=%lu exit=%d\n", err, EXIT_NO_LOADER);
      return EXIT_NO_LOADER;
   }
   printf("load-icd: loaded at %p in %.3f ms\n", (void *)m, now_ms() - t0);
   static const char *const exports[] = {"vk_icdGetInstanceProcAddr", "vk_icdGetPhysicalDeviceProcAddr",
                                         "vk_icdNegotiateLoaderICDInterfaceVersion"};
   int bad = 0;
   for (size_t i = 0; i < COUNT_OF(exports); i++) {
      FARPROC f = GetProcAddress(m, exports[i]);
      printf("load-icd: export %-42s %s\n", exports[i], f ? "ok" : "MISSING");
      bad += f == NULL;
   }
   if (bad == 0) {
      typedef VkResult(VKAPI_PTR * PFN_negotiate)(uint32_t *);
      typedef PFN_vkVoidFunction(VKAPI_PTR * PFN_icd_gipa)(VkInstance, const char *);
      PFN_negotiate negotiate = (PFN_negotiate)(void *)GetProcAddress(m, "vk_icdNegotiateLoaderICDInterfaceVersion");
      PFN_icd_gipa gipa = (PFN_icd_gipa)(void *)GetProcAddress(m, "vk_icdGetInstanceProcAddr");
      uint32_t ver = 7; /* loader 1.4 支持的最高 ICD 接口版本 */
      g_step = "vk_icdNegotiateLoaderICDInterfaceVersion";
      const VkResult r = negotiate(&ver);
      printf("load-icd: vk_icdNegotiateLoaderICDInterfaceVersion(7) -> %s, interface version %u\n", vk_result_str(r),
             ver);
      g_step = "vk_icdGetInstanceProcAddr";
      const int has_ci = gipa(VK_NULL_HANDLE, "vkCreateInstance") != NULL;
      printf("load-icd: vk_icdGetInstanceProcAddr(NULL, \"vkCreateInstance\") -> %s\n", has_ci ? "ok" : "NULL");
      bad += r != VK_SUCCESS;
      bad += !has_ci;
   }
   /* 不 FreeLibrary：Mesa 的静态析构在进程退出时正常运行 */
   printf("RESULT load-icd=%s exit=%d\n", bad ? "fail" : "ok", bad ? EXIT_VK_ERROR : 0);
   return bad ? EXIT_VK_ERROR : 0;
}

static int
finish(int code, uint32_t devices, uint32_t mali)
{
   if (g_validate) {
      printf("VALIDATION errors=%u warnings=%u perf=%u\n", g_val_errors, g_val_warnings, g_val_perf);
      if (g_val_errors > 0 && code == EXIT_DEVICES)
         code = EXIT_VALIDATION; /* 自测过了但层报过 error：非 0 */
   }
   printf("RESULT devices=%u mali=%u exit=%d\n", devices, mali, code);
   fflush(stdout);
   return code;
}

static void
print_device(VkInstance inst, uint32_t api_instance, uint32_t idx, VkPhysicalDevice pd, int *is_mali)
{
   char v1[48], v2[48], flags[256];
   VkPhysicalDeviceProperties p;

   (void)inst;
   g_step = "vkGetPhysicalDeviceProperties";
   memset(&p, 0, sizeof(p));
   vkGetPhysicalDeviceProperties(pd, &p);
   *is_mali = strstr(p.deviceName, "Mali") != NULL;

   printf("== device %u\n", idx);
   printf("  deviceName:      %s\n", p.deviceName);
   fmt_version(v1, sizeof(v1), p.apiVersion);
   printf("  apiVersion:      %s (0x%08x)\n", v1, p.apiVersion);
   fmt_version(v2, sizeof(v2), p.driverVersion);
   printf("  driverVersion:   0x%08x (as VK_MAKE_VERSION: %s)\n", p.driverVersion, v2);
   printf("  vendorID:        0x%04x\n", p.vendorID);
   printf("  deviceID:        0x%08x\n", p.deviceID);
   printf("  deviceType:      %s (%d)\n", device_type_str(p.deviceType), (int)p.deviceType);
   printf("  pipelineCacheUUID:");
   for (uint32_t i = 0; i < VK_UUID_SIZE; i++)
      printf("%s%02x", (i == 4 || i == 6 || i == 8 || i == 10) ? "-" : (i == 0 ? " " : ""), p.pipelineCacheUUID[i]);
   printf("\n");
   fflush(stdout);

   /* 设备扩展（先取，后面判断 VK_KHR_driver_properties 要用） */
   g_step = "vkEnumerateDeviceExtensionProperties";
   uint32_t next = 0;
   VkExtensionProperties *exts = NULL;
   VkResult r = vkEnumerateDeviceExtensionProperties(pd, NULL, &next, NULL);
   if (r == VK_SUCCESS && next > 0) {
      exts = (VkExtensionProperties *)calloc(next, sizeof(*exts));
      if (exts == NULL) {
         next = 0;
      } else {
         r = vkEnumerateDeviceExtensionProperties(pd, NULL, &next, exts);
         if (r != VK_SUCCESS && r != VK_INCOMPLETE)
            next = 0;
      }
   }
   if (r != VK_SUCCESS && r != VK_INCOMPLETE)
      printf("  device extensions: vkEnumerateDeviceExtensionProperties -> %s (%d)\n", vk_result_str(r), (int)r);

   /* VkPhysicalDeviceProperties2 链：DriverProperties（1.2 或 VK_KHR_driver_properties）、SubgroupProperties（1.1） */
   g_step = "vkGetPhysicalDeviceProperties2";
   PFN_vkGetPhysicalDeviceProperties2 props2 = NULL;
   if (api_instance >= VK_API_VERSION_1_1 && p.apiVersion >= VK_API_VERSION_1_1)
      props2 = vkGetPhysicalDeviceProperties2;
   if (props2 == NULL)
      props2 = (PFN_vkGetPhysicalDeviceProperties2)vkGetPhysicalDeviceProperties2KHR;
   const int want_driver = p.apiVersion >= VK_API_VERSION_1_2 || has_ext(exts, next, VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME);
   const int want_subgroup = p.apiVersion >= VK_API_VERSION_1_1 && api_instance >= VK_API_VERSION_1_1;
   if (props2 != NULL && (want_driver || want_subgroup)) {
      VkPhysicalDeviceDriverProperties drv;
      VkPhysicalDeviceSubgroupProperties sg;
      VkPhysicalDeviceProperties2 p2;
      memset(&drv, 0, sizeof(drv));
      memset(&sg, 0, sizeof(sg));
      memset(&p2, 0, sizeof(p2));
      drv.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
      sg.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
      p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
      void **tail = &p2.pNext;
      if (want_driver) {
         *tail = &drv;
         tail = &drv.pNext;
      }
      if (want_subgroup) {
         *tail = &sg;
         tail = &sg.pNext;
      }
      props2(pd, &p2);
      if (want_driver) {
         printf("  driverID:        %s (%d)\n", driver_id_str(drv.driverID), (int)drv.driverID);
         printf("  driverName:      %s\n", drv.driverName);
         printf("  driverInfo:      %s\n", drv.driverInfo);
         printf("  conformance:     %u.%u.%u.%u\n", drv.conformanceVersion.major, drv.conformanceVersion.minor,
                drv.conformanceVersion.subminor, drv.conformanceVersion.patch);
      }
      if (want_subgroup) {
         char ops[256];
         fmt_flags(flags, sizeof(flags), sg.supportedStages, stage_bits, COUNT_OF(stage_bits));
         fmt_flags(ops, sizeof(ops), sg.supportedOperations, subgroup_op_bits, COUNT_OF(subgroup_op_bits));
         printf("  subgroupSize:    %u (stages %s; ops %s; quadOpsInAllStages %u)\n", sg.subgroupSize, flags, ops,
                sg.quadOperationsInAllStages);
      }
   } else {
      printf("  driver properties: not available (no vkGetPhysicalDeviceProperties2 or device < 1.2 without "
             "VK_KHR_driver_properties)\n");
   }
   fflush(stdout);

   /* limits：与计算相关的几项 */
   const VkPhysicalDeviceLimits *l = &p.limits;
   printf("  limits:\n");
   printf("    maxComputeWorkGroupInvocations   %u\n", l->maxComputeWorkGroupInvocations);
   printf("    maxComputeWorkGroupSize          %u x %u x %u\n", l->maxComputeWorkGroupSize[0],
          l->maxComputeWorkGroupSize[1], l->maxComputeWorkGroupSize[2]);
   printf("    maxComputeWorkGroupCount         %u x %u x %u\n", l->maxComputeWorkGroupCount[0],
          l->maxComputeWorkGroupCount[1], l->maxComputeWorkGroupCount[2]);
   printf("    maxComputeSharedMemorySize       %u\n", l->maxComputeSharedMemorySize);
   printf("    maxStorageBufferRange            %u\n", l->maxStorageBufferRange);
   printf("    maxPerStageDescriptorStorageBuffers %u\n", l->maxPerStageDescriptorStorageBuffers);
   printf("    maxBoundDescriptorSets           %u\n", l->maxBoundDescriptorSets);
   printf("    maxPushConstantsSize             %u\n", l->maxPushConstantsSize);
   printf("    maxMemoryAllocationCount         %u\n", l->maxMemoryAllocationCount);
   printf("    minStorageBufferOffsetAlignment  %llu\n", (unsigned long long)l->minStorageBufferOffsetAlignment);
   printf("    nonCoherentAtomSize              %llu\n", (unsigned long long)l->nonCoherentAtomSize);
   printf("    bufferImageGranularity           %llu\n", (unsigned long long)l->bufferImageGranularity);
   printf("    maxImageDimension2D              %u\n", l->maxImageDimension2D);
   printf("    timestampComputeAndGraphics      %u\n", l->timestampComputeAndGraphics);
   printf("    timestampPeriod                  %g ns\n", (double)l->timestampPeriod);
   fflush(stdout);

   /* 队列族 */
   g_step = "vkGetPhysicalDeviceQueueFamilyProperties";
   uint32_t nq = 0;
   vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, NULL);
   VkQueueFamilyProperties *qf = nq ? (VkQueueFamilyProperties *)calloc(nq, sizeof(*qf)) : NULL;
   if (qf != NULL)
      vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, qf);
   else
      nq = 0;
   printf("  queue families: %u\n", nq);
   for (uint32_t i = 0; i < nq; i++) {
      fmt_flags(flags, sizeof(flags), qf[i].queueFlags, queue_bits, COUNT_OF(queue_bits));
      printf("    [%u] flags %s, count %u, timestampValidBits %u, granularity %ux%ux%u\n", i, flags,
             qf[i].queueCount, qf[i].timestampValidBits, qf[i].minImageTransferGranularity.width,
             qf[i].minImageTransferGranularity.height, qf[i].minImageTransferGranularity.depth);
   }
   free(qf);
   fflush(stdout);

   /* 内存堆与类型 */
   g_step = "vkGetPhysicalDeviceMemoryProperties";
   VkPhysicalDeviceMemoryProperties mp;
   memset(&mp, 0, sizeof(mp));
   vkGetPhysicalDeviceMemoryProperties(pd, &mp);
   printf("  memory heaps: %u\n", mp.memoryHeapCount);
   for (uint32_t i = 0; i < mp.memoryHeapCount && i < VK_MAX_MEMORY_HEAPS; i++) {
      fmt_flags(flags, sizeof(flags), mp.memoryHeaps[i].flags, heap_bits, COUNT_OF(heap_bits));
      printf("    heap[%u] size %llu MiB (%llu bytes), flags %s\n", i,
             (unsigned long long)(mp.memoryHeaps[i].size >> 20), (unsigned long long)mp.memoryHeaps[i].size, flags);
   }
   printf("  memory types: %u\n", mp.memoryTypeCount);
   for (uint32_t i = 0; i < mp.memoryTypeCount && i < VK_MAX_MEMORY_TYPES; i++) {
      fmt_flags(flags, sizeof(flags), mp.memoryTypes[i].propertyFlags, memtype_bits, COUNT_OF(memtype_bits));
      printf("    type[%u] heap %u, flags %s\n", i, mp.memoryTypes[i].heapIndex, flags);
   }
   fflush(stdout);

   /* 设备扩展名 */
   const uint32_t show = g_verbose ? next : (next < EXT_PREVIEW ? next : EXT_PREVIEW);
   printf("  device extensions: %u%s\n", next, show < next ? " (first 16; -v for all)" : "");
   for (uint32_t i = 0; i < show; i++)
      printf("    %s (spec %u)\n", exts[i].extensionName, exts[i].specVersion);
   free(exts);
   fflush(stdout);
}

static void
usage(void)
{
   printf("vkmini %s\n"
          "usage: vkmini [-v] [-q] [--validate] | --load-icd <vulkan_xxx.dll> | --test-crash | --test-abort | --test-invalid-param\n"
          "  -v   print all layer and extension names (and INFO debug messages)\n"
          "  -q   do not enable VK_EXT_debug_utils (otherwise driver/loader messages print as VK_DEBUG lines)\n"
          "  --validate   enable VK_LAYER_KHRONOS_validation (PC self-test, S4b-12, needs the Vulkan SDK): print\n"
          "     'VALIDATION <severity> <id>: <msg>' per message + a 'VALIDATION errors=N warnings=M perf=K'\n"
          "     summary; errors>0 -> exit 7; missing layer/debug-utils -> exit 3; not with --load-icd\n"
          "  --load-icd <dll>   LoadLibrary the ICD directly: Win32 error, vk_icd* exports, interface negotiation\n"
          "exit: 0 >=1 physical device, 1 no physical device, 2 vulkan-1.dll not loaded, 3 vkCreateInstance failed\n"
          "      (or --validate prerequisites missing), 4 other Vulkan error, 7 validation layer reported errors\n"
          "      (--validate), 10 abort(), 11 UCRT invalid parameter (INVALID_PARAMETER block), 64 usage,\n"
          "      0xC00000xx crash (0xC0000409 = fail-fast without CRASH block)\n",
          VKMINI_VERSION);
}

int
main(int argc, char **argv)
{
   install_crash_handlers();
   QueryPerformanceFrequency(&g_qpf);
   QueryPerformanceCounter(&g_qpc0);

   const char *load_icd_path = NULL;
   for (int i = 1; i < argc; i++) {
      if (strcmp(argv[i], "-v") == 0) {
         g_verbose = 1;
      } else if (strcmp(argv[i], "-q") == 0) {
         g_quiet = 1;
      } else if (strcmp(argv[i], "--validate") == 0) {
         g_validate = 1;
      } else if (strcmp(argv[i], "--load-icd") == 0 && i + 1 < argc) {
         load_icd_path = argv[++i];
      } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/?") == 0) {
         usage();
         return 0;
      } else if (strcmp(argv[i], "--test-crash") == 0) {
         g_step = "--test-crash";
         test_crash();
      } else if (strcmp(argv[i], "--test-abort") == 0) {
         g_step = "--test-abort";
         abort();
      } else if (strcmp(argv[i], "--test-invalid-param") == 0) {
         g_step = "--test-invalid-param";
         test_invalid_param();
      } else {
         usage();
         return EXIT_USAGE;
      }
   }

   printf("vkmini %s, %s build\n", VKMINI_VERSION,
#if defined(_M_ARM64)
          "ARM64"
#elif defined(_M_IX86)
          "x86"
#else
          "x64"
#endif
   );
   print_env("VK_LOADER_DEBUG");
   print_env("VK_DRIVER_FILES");
   print_env("VK_ICD_FILENAMES");
   print_env("VK_ADD_DRIVER_FILES");
   print_env("VK_LOADER_DRIVERS_SELECT");
   print_env("VK_LOADER_DRIVERS_DISABLE");
   print_env("VK_INSTANCE_LAYERS");
   print_env("PANVK_DEBUG");
   print_env("MESA_LOG");
   print_env("MESA_LOG_LEVEL");
   fflush(stdout);

   if (load_icd_path != NULL) {
      if (g_validate) { usage(); return EXIT_USAGE; } /* --load-icd 不过 loader，层无从启用（不许假 PASS） */
      return load_icd(load_icd_path);
   }

   /* ---- 1. loader ---- */
   g_step = "LoadLibraryW(vulkan-1.dll)";
   HMODULE lib = LoadLibraryW(L"vulkan-1.dll");
   if (lib == NULL) {
      printf("loader: LoadLibraryW(vulkan-1.dll) failed, GetLastError %lu\n", GetLastError());
      return finish(EXIT_NO_LOADER, 0, 0);
   }
   char lib_path[MAX_PATH];
   if (GetModuleFileNameA(lib, lib_path, (DWORD)sizeof(lib_path)) == 0)
      snprintf(lib_path, sizeof(lib_path), "?");
   printf("loader: %s\n", lib_path);
   vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(lib, "vkGetInstanceProcAddr");
   if (vkGetInstanceProcAddr == NULL) {
      printf("loader: GetProcAddress(vkGetInstanceProcAddr) failed, GetLastError %lu\n", GetLastError());
      return finish(EXIT_NO_LOADER, 0, 0);
   }
#define GET_GLOBAL(name) name = (PFN_##name)vkGetInstanceProcAddr(NULL, #name)
   GET_GLOBAL(vkEnumerateInstanceVersion);
   GET_GLOBAL(vkEnumerateInstanceLayerProperties);
   GET_GLOBAL(vkEnumerateInstanceExtensionProperties);
   GET_GLOBAL(vkCreateInstance);
#undef GET_GLOBAL
   if (vkEnumerateInstanceLayerProperties == NULL || vkEnumerateInstanceExtensionProperties == NULL ||
       vkCreateInstance == NULL) {
      printf("loader: global entry points missing\n");
      return finish(EXIT_NO_LOADER, 0, 0);
   }

   /* ---- 2. instance 版本、层、扩展 ---- */
   char vbuf[48];
   uint32_t api_loader = VK_API_VERSION_1_0;
   g_step = "vkEnumerateInstanceVersion";
   if (vkEnumerateInstanceVersion != NULL) {
      VkResult r = vkEnumerateInstanceVersion(&api_loader);
      if (r != VK_SUCCESS) {
         printf("vkEnumerateInstanceVersion -> %s (%d)\n", vk_result_str(r), (int)r);
         api_loader = VK_API_VERSION_1_0;
      }
      fmt_version(vbuf, sizeof(vbuf), api_loader);
      printf("instance version: %s\n", vbuf);
   } else {
      printf("instance version: 1.0 (vkEnumerateInstanceVersion not exported: Vulkan 1.0 loader)\n");
   }

   g_step = "vkEnumerateInstanceLayerProperties";
   uint32_t nlayers = 0;
   VkResult r = vkEnumerateInstanceLayerProperties(&nlayers, NULL);
   if (r != VK_SUCCESS) {
      printf("vkEnumerateInstanceLayerProperties -> %s (%d)\n", vk_result_str(r), (int)r);
      nlayers = 0;
   }
   printf("instance layers: %u\n", nlayers);
   VkLayerProperties *lp = NULL;
   if ((g_verbose || g_validate) && nlayers > 0)
      lp = (VkLayerProperties *)calloc(nlayers, sizeof(*lp));
   if (lp != NULL && vkEnumerateInstanceLayerProperties(&nlayers, lp) < 0) {
      free(lp);
      lp = NULL;
   }
   if (g_verbose && lp != NULL)
      for (uint32_t i = 0; i < nlayers; i++) {
         fmt_version(vbuf, sizeof(vbuf), lp[i].specVersion);
         printf("  %s (spec %s, impl %u): %s\n", lp[i].layerName, vbuf, lp[i].implementationVersion, lp[i].description);
      }
   /* --validate：先核 VK_LAYER_KHRONOS_validation 在不在，不在打印一行退出 3（不是 0，避免"没装层却报 PASS"） */
   int layer_ok = 0;
   for (uint32_t i = 0; lp != NULL && i < nlayers; i++)
      layer_ok |= strcmp(lp[i].layerName, VALIDATION_LAYER) == 0;
   if (g_validate && !layer_ok) {
      printf("--validate: layer %s not present (vkEnumerateInstanceLayerProperties): install the Vulkan SDK\n",
             VALIDATION_LAYER);
      free(lp);
      return finish(EXIT_INSTANCE, 0, 0);
   }
   free(lp);

   g_step = "vkEnumerateInstanceExtensionProperties";
   uint32_t niext = 0;
   VkExtensionProperties *iext = NULL;
   r = vkEnumerateInstanceExtensionProperties(NULL, &niext, NULL);
   if (r == VK_SUCCESS && niext > 0) {
      iext = (VkExtensionProperties *)calloc(niext, sizeof(*iext));
      if (iext == NULL || vkEnumerateInstanceExtensionProperties(NULL, &niext, iext) < 0)
         niext = 0;
   } else if (r != VK_SUCCESS) {
      printf("vkEnumerateInstanceExtensionProperties -> %s (%d)\n", vk_result_str(r), (int)r);
      niext = 0;
   }
   printf("instance extensions: %u\n", niext);
   if (g_verbose)
      for (uint32_t i = 0; i < niext; i++)
         printf("  %s (spec %u)\n", iext[i].extensionName, iext[i].specVersion);
   fflush(stdout);

   /* ---- 3. vkCreateInstance ---- */
   /* apiVersion：loader ≥ 1.1 时报 1.3（1.1+ 的 instance 接受任何值；设备实际版本看 apiVersion）；1.0 loader 只能报 1.0 */
   const uint32_t api_app = api_loader >= VK_API_VERSION_1_1 ? VK_API_VERSION_1_3 : VK_API_VERSION_1_0;
   const char *enabled[2];
   uint32_t nenabled = 0;
   if (has_ext(iext, niext, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME))
      enabled[nenabled++] = VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME;
   const int use_debug = (!g_quiet || g_validate) && has_ext(iext, niext, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
   if (g_validate && !use_debug) { /* --validate 没法计数就没意义：同缺层处理 */
      printf("--validate: VK_EXT_debug_utils not exposed by this loader: cannot receive validation messages\n");
      free(iext);
      return finish(EXIT_INSTANCE, 0, 0);
   }
   if (use_debug)
      enabled[nenabled++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
   free(iext);
   VkDebugUtilsMessengerCreateInfoEXT mci; /* 链在 VkInstanceCreateInfo 上：收 vkCreateInstance 期间的消息 */
   fill_messenger_info(&mci);

   VkApplicationInfo app;
   memset(&app, 0, sizeof(app));
   app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
   app.pApplicationName = "vkmini";
   app.applicationVersion = 1;
   app.pEngineName = "gpu-win";
   app.engineVersion = 1;
   app.apiVersion = api_app;
   VkInstanceCreateInfo ici;
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
   ici.pApplicationInfo = &app;
   ici.enabledExtensionCount = nenabled;
   ici.ppEnabledExtensionNames = nenabled ? enabled : NULL;
   ici.pNext = use_debug ? &mci : NULL;
   const char *const layers[1] = {VALIDATION_LAYER};
   ici.enabledLayerCount = g_validate ? 1u : 0u;
   ici.ppEnabledLayerNames = g_validate ? layers : NULL;

   g_step = "vkCreateInstance";
   VkInstance inst = VK_NULL_HANDLE;
   double t0 = now_ms();
   r = vkCreateInstance(&ici, NULL, &inst);
   double t1 = now_ms();
   fmt_version(vbuf, sizeof(vbuf), api_app);
   if (r != VK_SUCCESS) {
      printf("vkCreateInstance(apiVersion %s) -> %s (%d) after %.3f ms%s\n", vbuf, vk_result_str(r), (int)r, t1 - t0,
             r == VK_ERROR_INCOMPATIBLE_DRIVER ? "  [loader found no usable driver (ICD); run with VK_LOADER_DEBUG=driver]"
                                               : "");
      return finish(EXIT_INSTANCE, 0, 0);
   }
   printf("vkCreateInstance: ok (apiVersion %s, extensions: %s%s%s) %.3f ms\n", vbuf, nenabled ? enabled[0] : "none",
          nenabled > 1 ? " " : "", nenabled > 1 ? enabled[1] : "", t1 - t0);

#define GET_INST(name) name = (PFN_##name)vkGetInstanceProcAddr(inst, #name)
   GET_INST(vkDestroyInstance);
   GET_INST(vkEnumeratePhysicalDevices);
   GET_INST(vkGetPhysicalDeviceProperties);
   GET_INST(vkGetPhysicalDeviceProperties2);
   GET_INST(vkGetPhysicalDeviceProperties2KHR);
   GET_INST(vkGetPhysicalDeviceQueueFamilyProperties);
   GET_INST(vkGetPhysicalDeviceMemoryProperties);
   GET_INST(vkEnumerateDeviceExtensionProperties);
   GET_INST(vkCreateDebugUtilsMessengerEXT);
   GET_INST(vkDestroyDebugUtilsMessengerEXT);
#undef GET_INST
   if (vkDestroyInstance == NULL || vkEnumeratePhysicalDevices == NULL || vkGetPhysicalDeviceProperties == NULL ||
       vkGetPhysicalDeviceQueueFamilyProperties == NULL || vkGetPhysicalDeviceMemoryProperties == NULL ||
       vkEnumerateDeviceExtensionProperties == NULL) {
      printf("instance entry points missing\n");
      return finish(EXIT_VK_ERROR, 0, 0);
   }
   /* 常驻 messenger：PanVK 在 vkEnumeratePhysicalDevices 里探测设备，失败原因经它送出 */
   VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
   if (use_debug && vkCreateDebugUtilsMessengerEXT != NULL && vkDestroyDebugUtilsMessengerEXT != NULL) {
      g_step = "vkCreateDebugUtilsMessengerEXT";
      r = vkCreateDebugUtilsMessengerEXT(inst, &mci, NULL, &messenger);
      if (r != VK_SUCCESS) {
         printf("vkCreateDebugUtilsMessengerEXT -> %s (%d) (continuing without it)\n", vk_result_str(r), (int)r);
         messenger = VK_NULL_HANDLE;
      }
   }

   /* ---- 4. 物理设备 ---- */
   g_step = "vkEnumeratePhysicalDevices";
   uint32_t ndev = 0;
   t0 = now_ms();
   r = vkEnumeratePhysicalDevices(inst, &ndev, NULL);
   t1 = now_ms();
   if (r == VK_ERROR_INITIALIZATION_FAILED) {
      /* loader 1.3/1.4：所有 ICD 合计 0 个设备（或 ICD 的枚举本身失败）时打 "setup_loader_term_phys_devs: Failed to
       * detect any valid GPUs in the current config" 并返回 VK_ERROR_INITIALIZATION_FAILED，而不是 count = 0 */
      printf("vkEnumeratePhysicalDevices -> VK_ERROR_INITIALIZATION_FAILED after %.3f ms: the loader got no device from "
             "any driver (counted as 0 physical devices)\n",
             t1 - t0);
      ndev = 0;
   } else if (r != VK_SUCCESS) {
      printf("vkEnumeratePhysicalDevices -> %s (%d) after %.3f ms\n", vk_result_str(r), (int)r, t1 - t0);
      if (messenger != VK_NULL_HANDLE)
         vkDestroyDebugUtilsMessengerEXT(inst, messenger, NULL);
      vkDestroyInstance(inst, NULL);
      return finish(EXIT_VK_ERROR, 0, 0);
   }
   printf("physical devices: %u (%.3f ms)\n", ndev, t1 - t0);
   fflush(stdout);
   if (ndev == 0) {
      printf("no physical device: the loader found driver(s) but none reported a device "
             "(PanVK: RKGPU device interface missing, not brought up, or open failed; see VK_DEBUG lines above and "
             "run with PANVK_DEBUG=startup)\n");
      g_step = "vkDestroyInstance";
      if (messenger != VK_NULL_HANDLE)
         vkDestroyDebugUtilsMessengerEXT(inst, messenger, NULL);
      vkDestroyInstance(inst, NULL);
      return finish(EXIT_NO_DEVICE, 0, 0);
   }
   VkPhysicalDevice *pds = (VkPhysicalDevice *)calloc(ndev, sizeof(*pds));
   if (pds == NULL)
      return finish(EXIT_VK_ERROR, 0, 0);
   r = vkEnumeratePhysicalDevices(inst, &ndev, pds);
   if (r != VK_SUCCESS && r != VK_INCOMPLETE) {
      printf("vkEnumeratePhysicalDevices(2) -> %s (%d)\n", vk_result_str(r), (int)r);
      free(pds);
      if (messenger != VK_NULL_HANDLE)
         vkDestroyDebugUtilsMessengerEXT(inst, messenger, NULL);
      vkDestroyInstance(inst, NULL);
      return finish(EXIT_VK_ERROR, 0, 0);
   }

   uint32_t mali = 0;
   for (uint32_t i = 0; i < ndev; i++) {
      int is_mali = 0;
      print_device(inst, api_app, i, pds[i], &is_mali);
      mali += (uint32_t)is_mali;
   }
   free(pds);
   probe_umd_report("vk");

   g_step = "vkDestroyInstance";
   if (messenger != VK_NULL_HANDLE)
      vkDestroyDebugUtilsMessengerEXT(inst, messenger, NULL);
   vkDestroyInstance(inst, NULL);
   printf("vkDestroyInstance: ok\n");
   return finish(EXIT_DEVICES, ndev, mali);
}

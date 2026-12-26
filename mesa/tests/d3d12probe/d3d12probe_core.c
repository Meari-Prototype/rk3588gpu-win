/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_core.c
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST
 *
 * d3d12probe 的共用核心件：标准输出按行写出（d12p_printf 与 SKIP 计数）、-agility 与 Agility 运行时的
 * 建设备入口、DLL 装载通知、适配器表、-only 的判定、判定行（d12p_test 一族）、能力查询、计时、
 * -coldcache、建设备、进程用量与句柄、线程统计、共用的缓冲与队列、子测试的公共运行器与 D3D12 调试层。
 *
 * 从 d3d12probe.c 原样搬出（只做去 static、原型进 d3d12probe_priv.h、调整包含），次序与原文相同。
 * 跨源文件用到的函数与全局去掉了 static，原型与 extern 在 d3d12probe_priv.h；其余保持 static。
 */
#include "d3d12probe_priv.h"

/* ---- 标准输出按行写出 ------------------------------------------------------
 * 开发板上探针的标准输出与标准错误进同一个管道，驱动的日志行经标准错误即时写出。
 * 标准输出写进管道时 C 运行库整块缓冲，块的边界落在行中间，一行输出被驱动的日志行
 * 拆成两段。C 运行库没有行缓冲（_IOLBF 与整块缓冲相同
 * [网页: https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/setvbuf]）；
 * 设成不缓冲（_IONBF）时，写进管道的标准输出每个字符一次写调用，一行仍可在任意
 * 字符处被拆开（管道不是终端时运行库不给单次调用配临时缓冲
 * [SDK: ucrt 的 _sftbuf.cpp]）。
 * 因此本程序的 printf 都经下面的函数：格式串以换行结尾时刷新一次，一行输出（含分
 * 几次 printf 拼出的行）一次写调用交给系统。main 开头把缓冲区设为
 * D12P_STDOUT_BUF 字节，一行不超过这个长度时中途不会写出。 */

/* 本进程打出的 SKIP 判定行数，写进末行 RESULT 的 skip=。SKIP 行由几十处直接 printf 打出（d12p_test_skip、
 * d12p_skip_line 与各组自己的写法），在输出的入口按行首数，不逐处改。只在主线程打判定行；看门狗线程只打
 * 进度与 RESULT 行，不改这个数。 */
int g_skip;

/* 一行判定行是不是 SKIP：格式串以 "TEST " 开头时，把这一行的前一段格式化出来，看名字之后的第一个词。
 * 名字里没有空格（%-12s 只在右侧补空格）；前一段取 96 字节，够放下"TEST "、最长的名字与"SKIP"。 */
static void
d12p_count_skip(const char *fmt, va_list ap)
{
   char head[96];
   const char *p;

   if (strncmp(fmt, "TEST ", 5) != 0)
      return;
   (void)vsnprintf(head, sizeof(head), fmt, ap);
   p = head + 5;
   while (*p == ' ')
      p++;
   while (*p != '\0' && *p != ' ')
      p++;
   while (*p == ' ')
      p++;
   if (strncmp(p, "SKIP", 4) == 0 && (p[4] == ' ' || p[4] == '\n' || p[4] == '\0'))
      g_skip++;
}

int
d12p_printf(const char *fmt, ...)
{
   va_list ap, ap_skip;
   const size_t len = strlen(fmt);

   va_start(ap, fmt);
   va_copy(ap_skip, ap);
   d12p_count_skip(fmt, ap_skip);
   va_end(ap_skip);
   const int n = vprintf(fmt, ap);
   va_end(ap);
   if (len != 0 && fmt[len - 1] == '\n')
      fflush(stdout);
   return n;
}

/* ---- 指定的运行时（-agility） ------------------------------------------------
 * -agility <目录> 与 -agilityver <n> 让本程序的每一次建设备都经指定目录里的 D3D12Core.dll：
 * D3D12GetInterface(CLSID_D3D12SDKConfiguration) 取 ID3D12SDKConfiguration1，再用
 * CreateDeviceFactory(<版本>, <目录>) 取 ID3D12DeviceFactory，由工厂的 CreateDevice 建设备
 * [参考: ext-src\DirectX-Specs\d3d\IndependentDevices.md:116-120]。
 * D3D12GetInterface 由已导入的 d3d12.dll 导出，不新增链接库。
 * 失败时不退回系统运行时：退回会让"指定的运行时没装上"看起来像通过。两个选项由 main
 * 解析，成对给出。 */

/* 经指定目录里的运行时建设备。每个适配器写一行（第一次为它建设备时写），a<序号>按首次
 * 建设备的次序数适配器，与 D12P-ADAPTER 的序号相同。没有走到的步骤在行末写 E_FAIL
 * （0x80004005），便于分清是取配置接口、取工厂还是建设备失败。 */
static HRESULT
d12p_agility_create(IUnknown *adapter, D3D_FEATURE_LEVEL fl, REFIID riid, void **out)
{
   static const void *seen_adapter;
   static unsigned seen;
   ID3D12SDKConfiguration1 *config = NULL;
   ID3D12DeviceFactory *factory = NULL;
   HRESULT config_hr, factory_hr = E_FAIL, device_hr = E_FAIL;

   config_hr = D3D12GetInterface(&CLSID_D3D12SDKConfiguration, &IID_ID3D12SDKConfiguration1, (void **)&config);
   if (SUCCEEDED(config_hr) && config == NULL)
      config_hr = E_NOINTERFACE;
   if (SUCCEEDED(config_hr))
      factory_hr = config->lpVtbl->CreateDeviceFactory(config, g_agility_ver, g_agility_path,
                                                       &IID_ID3D12DeviceFactory, (void **)&factory);
   if (SUCCEEDED(factory_hr) && factory == NULL)
      factory_hr = E_NOINTERFACE;
   if (SUCCEEDED(factory_hr))
      device_hr = factory->lpVtbl->CreateDevice(factory, adapter, fl, riid, out);
   if (adapter != seen_adapter) {
      seen_adapter = adapter;
      seen++;
      printf("D12P-MEM a%u agility path=%s ver=%u config_hr=0x%08lx factory_hr=0x%08lx device_hr=0x%08lx\n",
             seen, g_agility_path, g_agility_ver, (unsigned long)config_hr, (unsigned long)factory_hr,
             (unsigned long)device_hr);
   }
   if (factory != NULL)
      factory->lpVtbl->Release(factory);
   if (config != NULL)
      config->lpVtbl->Release(config);
   return device_hr;
}

/* 建设备入口记下的 D12P loader 一行的读数，供 -vlut 的 vlut_runtime 判定与输出：
 * g_loader_core 是实际装载的 D3D12Core.dll 的全路径，空串表示还没建出设备或没有装载。 */
wchar_t g_loader_core[MAX_PATH];

/* 程序是否要求应用本地的运行时：编进了 D3D12SDKVersion 导出（d3d12probe-agility.exe），
 * 或给了 -agility。 */
int
d12p_wants_local_core(void)
{
#ifdef D12P_AGILITY
   return 1;
#else
   return g_agility_path != NULL;
#endif
}

/* 记下的 D3D12Core.dll 是不是系统目录里的那一份（GetSystemDirectoryW 下的 D3D12Core.dll，
 * 不分大小写）。没有记下时回 0。 */
int
d12p_loader_core_is_system(void)
{
   wchar_t sys[MAX_PATH];
   UINT n;

   if (g_loader_core[0] == L'\0')
      return 0;
   n = GetSystemDirectoryW(sys, MAX_PATH);
   if (n == 0 || n >= MAX_PATH - 16u)
      return 0;
   wcscat(sys, L"\\D3D12Core.dll");
   return _wcsicmp(sys, g_loader_core) == 0;
}

/* 全部建设备都经这个入口：第一次建出设备之后打印一行实际装载的 D3D12 运行时
 * D12P loader core=<D3D12Core.dll 的全路径> sdk=<导出的 D3D12SDKVersion 或 none>，
 * 读者据此判断用的是系统目录还是探针目录 D3D12\ 下的运行时。D3D12Core.dll 由 d3d12.dll
 * 在第一次建设备时装载，所以在建设备之后取。没有装载时写 core=not-loaded，并写出 GetLastError。
 * 读到的全路径同时存进 g_loader_core。
 * 给了 -agility 时改建经指定的运行时（d12p_agility_create），其余一律 D3D12CreateDevice。 */
HRESULT WINAPI
d12p_create_device(IUnknown *adapter, D3D_FEATURE_LEVEL fl, REFIID riid, void **out)
{
   static LONG printed = 0;
   const HRESULT hr = g_agility_path != NULL ? d12p_agility_create(adapter, fl, riid, out)
                                             : D3D12CreateDevice(adapter, fl, riid, out);
   if (SUCCEEDED(hr) && InterlockedCompareExchange(&printed, 1, 0) == 0) {
      wchar_t path[MAX_PATH];
      HMODULE core = GetModuleHandleW(L"D3D12Core.dll");
      DWORD n = core != NULL ? GetModuleFileNameW(core, path, MAX_PATH) : 0;
      if (n != 0 && n < MAX_PATH) {
         printf("D12P loader core=%ls sdk=%s\n", path, D12P_SDK_EXPORT_TEXT);
         wcscpy(g_loader_core, path);
      } else {
         printf("D12P loader core=not-loaded sdk=%s gle=%lu\n", D12P_SDK_EXPORT_TEXT, (unsigned long)GetLastError());
      }
   }
   return hr;
}

/* ---- DLL 装载通知：LdrRegisterDllNotification（ntdll）--------------------
 * 通知回调在 loader lock 里串行到达；记录一次 D3D12CreateDevice 前后装载与
 * 卸载的 DLL 文件名，给 D12P-CREATE 行的 loaded= / unloaded= 用。 */

PfnLdrRegisterDllNotification g_ldr_register;   /* ntdll 缺导出时为 NULL：无 loaded/unloaded 记录 */
PfnLdrUnregisterDllNotification g_ldr_unregister;

static void CALLBACK
d12p_ldr_cb(ULONG reason, const D12P_LDR_DLL_NOTIFICATION_DATA *data, void *ctx)
{
   D12P_DLLNOTES *n = (D12P_DLLNOTES *)ctx;
   const LONG i = InterlockedIncrement(&n->count) - 1;
   if (i < 0 || i >= D12P_MAX_DLLNOTES) {
      n->truncated = 1;
      return;
   }
   const D12P_UNICODE_STRING *b = data->BaseDllName;
   n->kinds[i] = (unsigned char)reason;
   if (b != NULL && b->Buffer != NULL && b->Length > 0) {
      /* 复制一份再转换：回调返回后系统可能复用这块缓冲 */
      WCHAR tmp[D12P_NAME_LEN / 2 + 1];
      USHORT chars = (USHORT)(b->Length / sizeof(WCHAR));
      if (chars >= D12P_NAME_LEN / 2)
         chars = (USHORT)(D12P_NAME_LEN / 2 - 1);
      memcpy(tmp, b->Buffer, (size_t)chars * sizeof(WCHAR));
      tmp[chars] = 0;
      WideCharToMultiByte(CP_UTF8, 0, tmp, -1, n->names[i], D12P_NAME_LEN, NULL, NULL);
      n->names[i][D12P_NAME_LEN - 1] = 0;
   } else {
      strcpy(n->names[i], "?");
   }
}

/* 把一种原因的记录拼成逗号分隔的文件名列表；没有记录时是 "-" */
const char *
d12p_notes_list(const D12P_DLLNOTES *n, unsigned kind, char *out, size_t outsz)
{
   size_t off = 0;
   int any = 0;
   out[0] = '\0';
   for (LONG i = 0; i < n->count && i < D12P_MAX_DLLNOTES; i++) {
      if (n->kinds[i] != kind)
         continue;
      const size_t l = strlen(n->names[i]);
      if (off + l + 2 >= outsz)
         break;
      if (any)
         out[off++] = ',';
      memcpy(out + off, n->names[i], l + 1);
      off += l;
      any = 1;
   }
   if (!any)
      strcpy(out, "-");
   return out;
}

/* ---- 适配器表与输出的小工具 ---------------------------------------------- */

D12P_ADAPTER g_ad[D12P_MAX_AD];
unsigned g_nad;
int g_pass, g_fail;
/* 当前的子测试有没有打过判定行。d12p_test、d12p_test_skip 与 d12p_skip_line 打一行就置 1，
 * 运行器在调用每个子测试之前清 0。两处用它：要求每项都有结果的组在子测试返回后核对，
 * 没有判定行就记一次失败（d12p_gfx_run_group_checked）；这类组的子测试在收尾处据此判定，
 * 中途打过 SKIP 行的不再判。没有测到不能当作通过：建对象失败的分支、提前返回的路径、
 * 以后新增的测试都不让一项无声消失。 */
int g_test_reported;

/* name 是否在 -only 的列表里（逐个逗号分隔的词整词相等）。没给 -only 时恒为真。 */
int
d12p_only_want(const char *name)
{
   const char *p = g_only;
   const size_t n = strlen(name);

   if (p == NULL)
      return 1;
   while (*p != '\0') {
      const char *e = strchr(p, ',');
      const size_t len = e != NULL ? (size_t)(e - p) : strlen(p);

      if (len == n && strncmp(p, name, n) == 0)
         return 1;
      if (e == NULL)
         break;
      p = e + 1;
   }
   return 0;
}

/* names 里有没有一项在 -only 的列表里：同一个函数判几项时，任一项被选中这个函数就运行 */
int
d12p_only_any(const char *const *names, unsigned n)
{
   for (unsigned i = 0; i < n; i++)
      if (d12p_only_want(names[i]))
         return 1;
   return 0;
}

/* 核对 -only 的每个词都是这一组的子测试名。name_at(i) 给出第 i 个名字（0 ≤ i < n）。
 * 有不认识的词时向 stderr 写出这个词、组名与可选的名字，返回 0（main 按参数错误处理）。 */
int
d12p_only_check(const char *group, const char *(*name_at)(unsigned), unsigned n)
{
   const char *p = g_only;
   int ok = 1;

   if (p == NULL)
      return 1;
   while (1) {
      const char *e = strchr(p, ',');
      const size_t len = e != NULL ? (size_t)(e - p) : strlen(p);
      int known = 0;

      for (unsigned i = 0; i < n && !known; i++) {
         const char *nm = name_at(i);
         known = strlen(nm) == len && strncmp(nm, p, len) == 0;
      }
      if (!known) {
         fprintf(stderr, "d3d12probe: -only: '%.*s' is not a subtest of %s; the subtests are:", (int)len, p, group);
         for (unsigned i = 0; i < n; i++)
            fprintf(stderr, "%s%s", i == 0 ? " " : ",", name_at(i));
         fprintf(stderr, "\n");
         ok = 0;
      }
      if (e == NULL)
         break;
      p = e + 1;
   }
   return ok;
}

/* -only 的原文是否只由子测试名的字符（字母、数字、'_'；rtp_A 这类名字带大写字母）与分隔用的逗号组成，且没有空词 */
int
d12p_only_syntax_ok(const char *s)
{
   size_t word = 0;

   if (s == NULL || *s == '\0')
      return 0;
   for (; *s != '\0'; s++) {
      if (*s == ',') {
         if (word == 0)
            return 0;
         word = 0;
      } else if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_') {
         word++;
      } else {
         return 0;
      }
   }
   return word != 0;
}

/* -caps 与 -device 共用的功能等级请求表：12_0 起往下，含两个核心级 */
const D3D_FEATURE_LEVEL g_req_levels[4] = { D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_0,
                                                   D3D_FEATURE_LEVEL_1_0_CORE, D3D_FEATURE_LEVEL_1_0_GENERIC };

/* 宽字符 → UTF-8（文件名与描述里的非 ASCII 字符按 UTF-8 输出） */
void
d12p_w2u(const WCHAR *w, char *out, size_t outsz)
{
   out[0] = '\0';
   if (w != NULL)
      WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)outsz, NULL, NULL);
   out[outsz - 1] = '\0';
}

void
d12p_lower(char *s)
{
   for (; *s; s++)
      if (*s >= 'A' && *s <= 'Z')
         *s = (char)(*s - 'A' + 'a');
}

void
d12p_test(const char *name, int pass, const char *why)
{
   if (pass) {
      printf("TEST %-12s PASS\n", name);
      g_pass++;
   } else {
      printf("TEST %-12s FAIL %s\n", name, why);
      g_fail++;
   }
   g_test_reported = 1;
}

/* 一个子测试不运行：打一行 SKIP 与原因，不判定、不计入 pass 与 fail。与 d12p_test 一样
 * 记入"本项已打过判定行"：要求每项都有结果的组据此分得清"跳过"与"没有结果"，这类组的
 * SKIP 行都要经这里打。 */
void
d12p_test_skip(const char *name, unsigned idx, const char *reason)
{
   printf("TEST %-12s SKIP a%u reason=%s\n", name, idx, reason);
   g_test_reported = 1;
}

/* -only 没有选中的几项各打一行 SKIP reason=not_selected */
void
d12p_only_skip(const char *const *names, unsigned n, unsigned idx)
{
   for (unsigned i = 0; i < n; i++)
      d12p_test_skip(names[i], idx, "not_selected");
}

/* D12P-PROC：进程与系统 */
void
d12p_proc_line(void)
{
   SYSTEM_INFO si;
   GetSystemInfo(&si);
   /* arch= 写进程自己的机器类型。32 位进程取 _M_IX86：映像编成 x86 就在任何宿主上按 x86 运行，
    * 而 GetSystemInfo 在 32 位进程里报 PROCESSOR_ARCHITECTURE_INTEL（0），与 x64 进程的取值
    * 分不开，下面的 else 会把它打成 x64。 */
#if defined(_M_IX86)
   const char *arch = "x86";
#else
   const char *arch = (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64) ? "arm64" : "x64";
#endif
   char host[8] = "n/a";
   USHORT pm = 0, hm = 0;
   if (IsWow64Process2(GetCurrentProcess(), &pm, &hm) && hm != IMAGE_FILE_MACHINE_UNKNOWN) {
      if (hm == IMAGE_FILE_MACHINE_ARM64)
         strcpy(host, "arm64");
      else if (hm == IMAGE_FILE_MACHINE_AMD64)
         strcpy(host, "amd64");
   }
   unsigned osv[3] = { 0, 0, 0 };
   HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
   if (ntdll != NULL) {
      typedef LONG (WINAPI *PfnRtlGetVersion)(PRTL_OSVERSIONINFOW);
      PfnRtlGetVersion rgv = (PfnRtlGetVersion)(void *)GetProcAddress(ntdll, "RtlGetVersion");
      if (rgv != NULL) {
         RTL_OSVERSIONINFOW vi;
         memset(&vi, 0, sizeof(vi));
         vi.dwOSVersionInfoSize = (ULONG)sizeof(vi);
         if (rgv(&vi) == 0) { /* GetVersionEx 随清单缩水，取系统真实版本 */
            osv[0] = vi.dwMajorVersion;
            osv[1] = vi.dwMinorVersion;
            osv[2] = vi.dwBuildNumber;
         }
      }
   }
   printf("D12P-PROC pid=%lu exe=d3d12probe.exe arch=%s host=%s os=%u.%u.%u\n",
          (unsigned long)GetCurrentProcessId(), arch, host, osv[0], osv[1], osv[2]);
}

/* ---- 决定期望的两项能力 ----------------------------------------------------
 * 适配器支持的最高功能等级与资源绑定层级决定运行时接受哪些调用：只到核心级的适配器
 * 没有采样器与图形管线，层级 1 的描述符表不接受无界范围。运行时在调用驱动之前按这
 * 两项拒绝，驱动收不到调用。各组因此在每台设备上取一次，按取到的值选期望，不把
 * 运行时的拒绝记成驱动的失败。 */

void
d12p_devcaps(ID3D12Device *dev, D12P_DEVCAPS *caps)
{
   D3D12_FEATURE_DATA_FEATURE_LEVELS fls;
   D3D12_FEATURE_DATA_D3D12_OPTIONS opts;
   D3D12_FEATURE_DATA_D3D12_OPTIONS19 opts19;

   memset(caps, 0, sizeof(*caps));
   memset(&fls, 0, sizeof(fls));
   fls.NumFeatureLevels = 4;
   fls.pFeatureLevelsRequested = g_req_levels;
   caps->fl_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FEATURE_LEVELS, &fls, (UINT)sizeof(fls));
   if (SUCCEEDED(caps->fl_hr))
      caps->max_fl = (unsigned)fls.MaxSupportedFeatureLevel;
   memset(&opts, 0, sizeof(opts));
   caps->opt_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opts, (UINT)sizeof(opts));
   if (SUCCEEDED(caps->opt_hr))
      caps->binding_tier = (unsigned)opts.ResourceBindingTier;
   memset(&opts19, 0, sizeof(opts19));
   caps->opt19_hr =
       dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS19, &opts19, (UINT)sizeof(opts19));
   if (SUCCEEDED(caps->opt19_hr))
      caps->custom_heap = opts19.ComputeOnlyCustomHeapSupported ? 1u : 0u;
}

/* 适配器最高只到核心级。判的是适配器的最高等级，不是建设备时请求的等级：能到 11_0
 * 以上的适配器按 1_0_CORE 建出的设备仍然建得出采样器、RTV 与 DSV 堆。查询失败时
 * 返回 0，各项照常判定。给了 -core 时恒为 1：各组在任何适配器上都选核心级的写法，
 * 用于在电脑上运行这些写法；运行时并不因此拒绝调用。 */
int
d12p_caps_core_only(const D12P_DEVCAPS *caps)
{
   return g_core || (SUCCEEDED(caps->fl_hr) && caps->max_fl == (unsigned)D3D_FEATURE_LEVEL_1_0_CORE);
}

/* 运行时在调用驱动之前拒绝自定义堆：适配器最高只到核心级，且驱动没有报
 * ComputeOnlyCustomHeapSupported（D3D12_FEATURE_D3D12_OPTIONS19）。该项为真时运行时把
 * 自定义堆交给驱动，返回值反映驱动。查询失败时按没有报处理。 */
int
d12p_caps_core_no_custom_heap(const D12P_DEVCAPS *caps)
{
   return d12p_caps_core_only(caps) && !caps->custom_heap;
}

/* 选期望用的资源绑定层级。查询失败时按层级 1：层级 1 是最低一级，按它选的期望不要求
 * 设备具备查不到的能力。 */
unsigned
d12p_caps_tier(const D12P_DEVCAPS *caps)
{
   return (SUCCEEDED(caps->opt_hr) && caps->binding_tier >= 1u) ? caps->binding_tier : 1u;
}

/* 最高着色器模型。HighestShaderModel 既是输入也是输出：输入是调用方认识的最高档，
 * 运行时不认识这一档时返回 E_INVALIDARG，因此从 6.8 往下试；认识时返回 S_OK，并把
 * 设备支持的、不高于输入的最高档写回同一字段。结果取写回值，不取输入值。
 * 返回最后一次调用的返回值。*out_max 是写回值，全部失败时为 0；*out_requested 是
 * 最后一次调用的输入值。 */
HRESULT
d12p_highest_sm(ID3D12Device *dev, unsigned *out_max, unsigned *out_requested)
{
   HRESULT hr = E_FAIL;

   *out_max = 0;
   *out_requested = 0;
   for (unsigned sm = 0x68u; sm >= 0x60u; sm--) {
      D3D12_FEATURE_DATA_SHADER_MODEL s;
      memset(&s, 0, sizeof(s));
      s.HighestShaderModel = (D3D_SHADER_MODEL)sm;
      *out_requested = sm;
      hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_SHADER_MODEL, &s, (UINT)sizeof(s));
      if (SUCCEEDED(hr)) {
         *out_max = (unsigned)s.HighestShaderModel;
         break;
      }
   }
   return hr;
}

/* D12P-DEVICE：建出设备时的几项能力 */
void
d12p_device_line(unsigned idx, const char *flname, ID3D12Device *dev)
{
   unsigned max_sm = 0, requested_sm = 0;
   unsigned uma = 0, tbdr = 0;
   D12P_DEVCAPS caps;
   d12p_devcaps(dev, &caps);
   D3D12_FEATURE_DATA_ARCHITECTURE arch;
   memset(&arch, 0, sizeof(arch));
   if (SUCCEEDED(dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ARCHITECTURE, &arch, (UINT)sizeof(arch)))) {
      uma = arch.UMA ? 1u : 0u;
      tbdr = arch.TileBasedRenderer ? 1u : 0u;
   }
   (void)d12p_highest_sm(dev, &max_sm, &requested_sm);
   printf("D12P-DEVICE a%u fl=%s max_fl=0x%x binding_tier=%u max_sm=0x%x uma=%u tbdr=%u\n",
          idx, flname, caps.max_fl, caps.binding_tier, max_sm, uma, tbdr);
}

/* ---- 建设备的耗时 ----------------------------------------------------------
 * -device 的 D12P-CREATE 行写每次建设的耗时，单位微秒。QueryPerformanceCounter 的
 * 频率由系统给出，取一次；取不到频率时耗时写 0。 */

static unsigned long long g_qpc_freq;

void
d12p_time_init(void)
{
   LARGE_INTEGER f;
   if (QueryPerformanceFrequency(&f) && f.QuadPart > 0)
      g_qpc_freq = (unsigned long long)f.QuadPart;
}

unsigned long long
d12p_ticks(void)
{
   LARGE_INTEGER t;
   return QueryPerformanceCounter(&t) ? (unsigned long long)t.QuadPart : 0ull;
}

/* 自 t0 起的微秒数 */
unsigned long long
d12p_us_since(unsigned long long t0)
{
   const unsigned long long t1 = d12p_ticks();
   if (t0 == 0ull || t1 <= t0)
      return 0ull;
   return g_qpc_freq != 0 ? (t1 - t0) * 1000000ull / g_qpc_freq : 0ull;
}

/* -coldcache：每个适配器第一次建出设备之后清空一次运行时替驱动保管的着色器缓存。
 * 运行时经 0118 版的着色器缓存回调（pfnShaderCacheGetValueCb、pfnShaderCacheStoreValueCb）把这份缓存
 * 交给驱动用，D3D12_SHADER_CACHE_KIND_FLAG_IMPLICIT_D3D_CACHE_FOR_DRIVER 指的就是它
 * [SDK: Include\10.0.26100.0\um\d3d12.h]。清空写一行
 * D12P-COLDCACHE adapter=<n> kinds=<种类> control=clear device9_hr=<QI 的返回值> clear_hr=<ShaderCacheControl 的返回值>；
 * 失败不计入 fail：缓存冷不冷由读者按驱动日志的 shader cache summary 行（lookups 等于 misses）判。
 * 记下已清过的适配器指针，同一适配器之后再建的设备不再清（同一次运行里第二次建出的设备应当命中
 * 第一台写下的条目）。 */
#define D12P_COLDCACHE_MAX D12P_MAX_AD
static void
d12p_coldcache_apply(IUnknown *adapter, ID3D12Device *dev)
{
   static IUnknown *done[D12P_COLDCACHE_MAX];
   static unsigned ndone;
   ID3D12Device9 *dev9 = NULL;
   HRESULT qi_hr, clear_hr = E_NOINTERFACE;
   unsigned i;

   if (!g_coldcache || dev == NULL)
      return;
   for (i = 0; i < ndone; i++)
      if (done[i] == adapter)
         return;
   if (ndone < D12P_COLDCACHE_MAX)
      done[ndone++] = adapter;
   qi_hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device9, (void **)&dev9);
   if (SUCCEEDED(qi_hr) && dev9 != NULL) {
      clear_hr = dev9->lpVtbl->ShaderCacheControl(dev9, D3D12_SHADER_CACHE_KIND_FLAG_IMPLICIT_D3D_CACHE_FOR_DRIVER,
                                                  D3D12_SHADER_CACHE_CONTROL_FLAG_CLEAR);
      dev9->lpVtbl->Release(dev9);
   }
   printf("D12P-COLDCACHE adapter=%u kinds=0x%x control=clear device9_hr=0x%08lx clear_hr=0x%08lx\n", ndone,
          (unsigned)D3D12_SHADER_CACHE_KIND_FLAG_IMPLICIT_D3D_CACHE_FOR_DRIVER, (unsigned long)qi_hr,
          (unsigned long)clear_hr);
}

/* 一次 D3D12CreateDevice：前后登记 DLL 装载通知，并计时。返回 HRESULT，出参给设备与
 * 该次建设的耗时（微秒；out_us 为 NULL 时不计时）。给了 -coldcache 时建出设备之后按
 * d12p_coldcache_apply 清一次缓存（计时只含 D3D12CreateDevice 本身）。 */
HRESULT
d12p_create12(PfnD3D12CreateDevice create12, IUnknown *adapter, unsigned fl, D12P_DLLNOTES *notes,
              ID3D12Device **out_dev, unsigned long long *out_us)
{
   void *cookie = NULL;
   int notify_ok = 0;
   memset(notes, 0, sizeof(*notes));
   if (g_ldr_register != NULL && g_ldr_register(0, d12p_ldr_cb, notes, &cookie) == 0)
      notify_ok = 1;
   ID3D12Device *dev = NULL;
   const unsigned long long t0 = d12p_ticks();
   HRESULT hr = create12(adapter, (D3D_FEATURE_LEVEL)fl, &IID_ID3D12Device, (void **)&dev);
   const unsigned long long us = d12p_us_since(t0);
   if (notify_ok && g_ldr_unregister != NULL)
      g_ldr_unregister(cookie);
   if (SUCCEEDED(hr))
      d12p_coldcache_apply(adapter, dev);
   *out_dev = dev;
   if (out_us != NULL)
      *out_us = us;
   return hr;
}

/* 自本进程创建起的毫秒数；取不到时写 0。用于把读数与开发板驱动日志里的时刻对照 */
unsigned long long
d12p_proc_ms(void)
{
   FILETIME created, exited, kernel, user, now;
   ULARGE_INTEGER a, b;

   if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
      return 0;
   GetSystemTimeAsFileTime(&now);
   a.LowPart = created.dwLowDateTime;
   a.HighPart = created.dwHighDateTime;
   b.LowPart = now.dwLowDateTime;
   b.HighPart = now.dwHighDateTime;
   /* FILETIME 的单位是 100 纳秒 */
   return b.QuadPart > a.QuadPart ? (b.QuadPart - a.QuadPart) / 10000ull : 0ull;
}

/* 进程当前的句柄数与私有字节数；取不到时写 0 */
void
d12p_proc_usage(unsigned *handles, unsigned long long *private_bytes)
{
   DWORD h = 0;
   /* 只有 EX 结构带 PrivateUsage；系统按 cb 决定写入的字段，因此传 EX 的大小 */
   PROCESS_MEMORY_COUNTERS_EX mc;

   *handles = GetProcessHandleCount(GetCurrentProcess(), &h) ? (unsigned)h : 0u;
   memset(&mc, 0, sizeof(mc));
   mc.cb = (DWORD)sizeof(mc);
   *private_bytes = K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&mc, sizeof(mc))
                        ? (unsigned long long)mc.PrivateUsage
                        : 0ull;
}

/* ---- 按类型统计本进程的句柄 ------------------------------------------------
 * 用于句柄数增长时看多出来的是什么对象（线程、事件、信号量……）。只用 SDK 声明的接口：
 * 句柄值是 4 的倍数，从 4 起逐个用 GetHandleInformation 试，成功的就是本进程打开的
 * 句柄，再用 ntdll 的 NtQueryObject（信息类 ObjectTypeInformation = 2）取类型名
 * [SDK: um/winternl.h]；返回的结构开头是一个 UNICODE_STRING 的类型名，后面是 22 个
 * 保留的 ULONG [SDK: um/winternl.h]。这里自带同布局的结构，不包含 winternl.h，
 * 因为它与d3d12probe_priv.h 为 d3dkmthk.h 补的 NTSTATUS 定义冲突。类型名只取类型信息，不取对象名：
 * 取管道等对象的名字可能阻塞，取类型不会。
 * 找到的句柄数到 GetProcessHandleCount 的值即停；其它线程在扫描途中开关句柄时找不齐，
 * 扫到句柄值上限 D12P_HTYPE_SCAN_MAX 为止，typed 与 handles 不相等时就是这种情况。
 * 类型为 Thread 的句柄另记句柄值与线程 ID（GetThreadId），供 d12p_new_threads 找出
 * 新开的线程句柄指向哪个线程。 */
#define D12P_HTYPE_SCAN_MAX 0x40000 /* 扫描的句柄值上限（6 万多个句柄位置） */

typedef struct D12P_OBJ_TYPE_INFO {
   USHORT name_len; /* 字节数，不含结尾的 0 */
   USHORT name_max;
   PWSTR name;
   ULONG reserved[22];
} D12P_OBJ_TYPE_INFO;

typedef NTSTATUS (WINAPI *PfnNtQueryObject)(HANDLE, int, void *, ULONG, ULONG *);

static void
d12p_htypes_add(D12P_HTYPES *s, const char *name)
{
   for (unsigned i = 0; i < s->n; i++) {
      if (strcmp(s->t[i].name, name) == 0) {
         s->t[i].count++;
         return;
      }
   }
   if (s->n == D12P_HTYPE_MAX) {
      /* 表满时并入最后一格 */
      snprintf(s->t[D12P_HTYPE_MAX - 1].name, sizeof(s->t[0].name), "other");
      s->t[D12P_HTYPE_MAX - 1].count++;
      return;
   }
   snprintf(s->t[s->n].name, sizeof(s->t[0].name), "%s", name);
   s->t[s->n].count = 1;
   s->n++;
}

/* 取本进程的句柄按类型的计数；取不到类型名的句柄记作 "?" */
void
d12p_handle_types(D12P_HTYPES *s)
{
   static PfnNtQueryObject query;
   static int looked_up;
   DWORD want = 0;

   if (!looked_up) {
      HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
      looked_up = 1;
      if (ntdll != NULL)
         query = (PfnNtQueryObject)(void *)GetProcAddress(ntdll, "NtQueryObject");
   }
   memset(s, 0, sizeof(*s));
   if (!GetProcessHandleCount(GetCurrentProcess(), &want))
      want = 0;
   s->total = (unsigned)want;
   for (ULONG_PTR v = 4; v < D12P_HTYPE_SCAN_MAX && s->typed < s->total; v += 4) {
      union {
         D12P_OBJ_TYPE_INFO info;
         unsigned char raw[512];
      } buf;
      char name[32] = "?";
      DWORD flags = 0;
      ULONG len = 0;

      if (!GetHandleInformation((HANDLE)v, &flags))
         continue;
      s->typed++;
      if (query != NULL && query((HANDLE)v, 2, &buf, (ULONG)sizeof(buf), &len) >= 0 && buf.info.name != NULL) {
         /* 类型名都是 ASCII，按字符截断成单字节；空格（"ALPC Port"）写成下划线，
          * 一行读数按空格分字段 */
         const unsigned chars = buf.info.name_len / 2u;
         unsigned i = 0;
         for (; i < chars && i + 1 < sizeof(name); i++)
            name[i] = buf.info.name[i] == L' ' ? '_' : (char)buf.info.name[i];
         name[i] = '\0';
      }
      d12p_htypes_add(s, name);
      if (strcmp(name, "Thread") == 0 && s->nthr < D12P_HTHREAD_MAX) {
         s->thr[s->nthr].h = (HANDLE)v;
         s->thr[s->nthr].tid = GetThreadId((HANDLE)v);
         s->nthr++;
      }
   }
}

/* 两次统计之间按类型的差，写成 "Thread+4,Event+2"；没有差时写 "none" */
void
d12p_htypes_diff(const D12P_HTYPES *a, const D12P_HTYPES *b, char *out, size_t cap)
{
   size_t used = 0;

   out[0] = '\0';
   for (unsigned i = 0; i < b->n; i++) {
      int before = 0;
      for (unsigned j = 0; j < a->n; j++)
         if (strcmp(a->t[j].name, b->t[i].name) == 0)
            before = (int)a->t[j].count;
      if ((int)b->t[i].count != before && used < cap)
         used += (size_t)snprintf(out + used, cap - used, "%s%s%+d", used ? "," : "", b->t[i].name,
                                  (int)b->t[i].count - before);
   }
   for (unsigned j = 0; j < a->n; j++) {
      int present = 0;
      for (unsigned i = 0; i < b->n; i++)
         if (strcmp(a->t[j].name, b->t[i].name) == 0)
            present = 1;
      if (!present && used < cap)
         used += (size_t)snprintf(out + used, cap - used, "%s%s-%u", used ? "," : "", a->t[j].name, a->t[j].count);
   }
   if (out[0] == '\0')
      snprintf(out, cap, "none");
}

/* ---- 本进程的线程与起始地址 ------------------------------------------------
 * 用于句柄数增长时看新起的线程从哪个模块开始运行。线程表取 CreateToolhelp32Snapshot
 * 的 TH32CS_SNAPTHREAD（系统中所有线程），按本进程的 ID 过滤 [SDK: um/tlhelp32.h]。
 * 起始地址取 ntdll 的 NtQueryInformationThread [SDK: um/winternl.h]，信息类
 * ThreadQuerySetWin32StartAddress = 9 [SDK: km/ntddk.h]（用户态 SDK 的枚举不列这一项，
 * 因此按 WDK 的取值写成常量），结果是建线程时交给系统的入口地址；地址所在的模块用
 * GetModuleHandleExW 的 GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 取，加
 * GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT 不改模块的引用计数 [SDK: um/libloaderapi.h]。
 * 经 C 运行库建的线程（_beginthreadex）入口落在运行库的模块里，不是调用者的模块。 */
#define D12P_THREAD_START_CLASS 9   /* ThreadQuerySetWin32StartAddress */
#define D12P_NEWTHR_MAX 8           /* 一段里写出起始地址的新线程数上限 */

typedef NTSTATUS (WINAPI *PfnNtQueryInformationThread)(HANDLE, int, void *, ULONG, ULONG *);

/* 取本进程的线程 ID 表。快照句柄在返回前关闭，不留下句柄 */
void
d12p_threads(D12P_THREADS *s)
{
   const DWORD pid = GetCurrentProcessId();
   THREADENTRY32 te;
   HANDLE snap;

   memset(s, 0, sizeof(*s));
   snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
   if (snap == INVALID_HANDLE_VALUE)
      return;
   memset(&te, 0, sizeof(te));
   te.dwSize = (DWORD)sizeof(te);
   for (BOOL more = Thread32First(snap, &te); more; more = Thread32Next(snap, &te)) {
      if (te.th32OwnerProcessID != pid)
         continue;
      if (s->n < D12P_THREAD_MAX)
         s->tid[s->n++] = te.th32ThreadID;
      s->total++;
   }
   CloseHandle(snap);
}

static int
d12p_threads_has(const D12P_THREADS *s, DWORD tid)
{
   for (unsigned i = 0; i < s->n; i++)
      if (s->tid[i] == tid)
         return 1;
   return 0;
}

/* 线程的起始地址写成 "<模块名>+0x<偏移>"；地址不在已装载的模块里时写 "0x<地址>"；
 * 取不到时写 "?0x<NTSTATUS>"（没有可用的句柄时为 "?"）。先用本进程持有的句柄 h 查
 * （可为 NULL），权限不够时按线程 ID 用 OpenThread 开一个只查询的句柄，查完即关。 */
static void
d12p_thread_start(HANDLE h, DWORD tid, char *out, size_t cap)
{
   static PfnNtQueryInformationThread query;
   static int looked_up;
   void *start = NULL;
   NTSTATUS st = (NTSTATUS)0xC0000008L; /* STATUS_INVALID_HANDLE：两种句柄都没有时 */
   int tried = 0;
   HMODULE mod = NULL;

   if (!looked_up) {
      HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
      looked_up = 1;
      if (ntdll != NULL)
         query = (PfnNtQueryInformationThread)(void *)GetProcAddress(ntdll, "NtQueryInformationThread");
   }
   if (query == NULL) {
      snprintf(out, cap, "?");
      return;
   }
   if (h != NULL) {
      st = query(h, D12P_THREAD_START_CLASS, &start, (ULONG)sizeof(start), NULL);
      tried = 1;
   }
   if (st < 0 && tid != 0) {
      HANDLE th = OpenThread(THREAD_QUERY_INFORMATION, FALSE, tid);
      if (th != NULL) {
         st = query(th, D12P_THREAD_START_CLASS, &start, (ULONG)sizeof(start), NULL);
         tried = 1;
         CloseHandle(th);
      }
   }
   if (st < 0) {
      if (tried)
         snprintf(out, cap, "?0x%08lx", (unsigned long)st);
      else
         snprintf(out, cap, "?");
      return;
   }
   if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCWSTR)start, &mod) &&
       mod != NULL) {
      WCHAR path[MAX_PATH];
      const WCHAR *base = path;
      char name[64];
      const DWORD len = GetModuleFileNameW(mod, path, MAX_PATH);

      if (len == 0 || len >= MAX_PATH)
         path[0] = L'\0';
      for (const WCHAR *p = path; *p != L'\0'; p++)
         if (*p == L'\\' || *p == L'/')
            base = p + 1;
      d12p_w2u(base, name, sizeof(name));
      /* 一行读数按空格分字段，模块名里的空格写成下划线 */
      for (char *p = name; *p != '\0'; p++)
         if (*p == ' ')
            *p = '_';
      snprintf(out, cap, "%s+0x%llx", name[0] ? name : "?",
               (unsigned long long)((ULONG_PTR)start - (ULONG_PTR)mod));
   } else {
      snprintf(out, cap, "0x%llx", (unsigned long long)(ULONG_PTR)start);
   }
}

/* 两份读数 a、b 之间新出现的线程，每个写成 "<线程 ID>:<起始地址>:<状态>"，以逗号分隔。
 * 收两种：b 的线程表里有、a 的线程表里没有的线程；b 新开的线程句柄（a 里没有同值同线程的
 * 句柄）指向的线程。<状态> 以 "+" 连接：new（取 a 时还没有这个线程）或 old（取 a 时已在）；
 * run（取 b 时还在运行）或 gone（已退出，只剩句柄）；h 表示本进程在 b 新开了它的句柄。
 * 没有时写 "none"；多于 D12P_NEWTHR_MAX 个时写前几个，再写 "+<余下个数>more"。
 * 查起始地址时可能开关一个只查询的线程句柄，返回前都已关闭。 */
void
d12p_new_threads(const D12P_THREADS *ta, const D12P_HTYPES *ha, const D12P_THREADS *tb, const D12P_HTYPES *hb,
                 char *out, size_t cap)
{
   struct {
      DWORD tid;
      HANDLE h; /* b 持有的、指向它的句柄；没有时为 NULL */
      int held_new;
   } c[D12P_NEWTHR_MAX];
   unsigned nc = 0, extra = 0;
   size_t used = 0;

   out[0] = '\0';
   for (unsigned i = 0; i < tb->n; i++) {
      if (d12p_threads_has(ta, tb->tid[i]))
         continue;
      if (nc < D12P_NEWTHR_MAX) {
         c[nc].tid = tb->tid[i];
         c[nc].h = NULL;
         c[nc].held_new = 0;
         nc++;
      } else {
         extra++;
      }
   }
   for (unsigned i = 0; i < hb->nthr; i++) {
      int seen = 0, listed = 0;

      for (unsigned j = 0; j < ha->nthr; j++)
         if (ha->thr[j].h == hb->thr[i].h && ha->thr[j].tid == hb->thr[i].tid)
            seen = 1;
      for (unsigned k = 0; k < nc; k++) {
         if (c[k].tid == hb->thr[i].tid && hb->thr[i].tid != 0) {
            listed = 1;
            c[k].h = hb->thr[i].h;
            if (!seen)
               c[k].held_new = 1;
         }
      }
      if (seen || listed)
         continue;
      if (nc < D12P_NEWTHR_MAX) {
         c[nc].tid = hb->thr[i].tid;
         c[nc].h = hb->thr[i].h;
         c[nc].held_new = 1;
         nc++;
      } else {
         extra++;
      }
   }
   for (unsigned k = 0; k < nc && used < cap; k++) {
      char start[96];

      d12p_thread_start(c[k].h, c[k].tid, start, sizeof(start));
      if (c[k].tid == 0) {
         /* 句柄没有查询权限，取不到线程 ID，也就无从判断新旧与是否在运行 */
         used += (size_t)snprintf(out + used, cap - used, "%s0:%s:noaccess+h", used ? "," : "", start);
         continue;
      }
      used += (size_t)snprintf(out + used, cap - used, "%s%lu:%s:%s+%s%s", used ? "," : "", (unsigned long)c[k].tid,
                               start, d12p_threads_has(ta, c[k].tid) ? "old" : "new",
                               d12p_threads_has(tb, c[k].tid) ? "run" : "gone", c[k].held_new ? "+h" : "");
   }
   if (extra != 0 && used < cap)
      snprintf(out + used, cap - used, ",+%umore", extra);
   if (out[0] == '\0')
      snprintf(out, cap, "none");
}

/* ---- 各组共用的缓冲与队列 -------------------------------------------------- */

/* 缓冲的资源描述：一维、未知格式、行主序、一个样本；其余字段为缺省值 */
void
d12p_buffer_desc(D3D12_RESOURCE_DESC *desc, UINT64 bytes, D3D12_RESOURCE_FLAGS flags)
{
   memset(desc, 0, sizeof(*desc));
   desc->Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc->Width = bytes;
   desc->Height = 1;
   desc->DepthOrArraySize = 1;
   desc->MipLevels = 1;
   desc->Format = DXGI_FORMAT_UNKNOWN;
   desc->SampleDesc.Count = 1;
   desc->Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   desc->Flags = flags;
}

/* 提交缓冲。初始状态按堆类型取：上传堆 GENERIC_READ，回读堆 COPY_DEST，默认堆 COMMON
 * （D3D12 对前两种堆各只接受这一个初始状态；缓冲在 COMMON 下可直接做拷贝）。
 * flags 放在资源描述上：默认堆的缓冲带 ALLOW_UNORDERED_ACCESS 才能建 UAV。 */
HRESULT
d12p_buffer_create(ID3D12Device *dev, D3D12_HEAP_TYPE type, UINT64 bytes, D3D12_RESOURCE_FLAGS flags,
                   ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;
   D3D12_RESOURCE_STATES init;

   memset(&props, 0, sizeof(props));
   props.Type = type;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   d12p_buffer_desc(&desc, bytes, flags);
   switch (type) {
   case D3D12_HEAP_TYPE_UPLOAD:
      init = D3D12_RESOURCE_STATE_GENERIC_READ;
      break;
   case D3D12_HEAP_TYPE_READBACK:
      init = D3D12_RESOURCE_STATE_COPY_DEST;
      break;
   default:
      init = D3D12_RESOURCE_STATE_COMMON;
      break;
   }
   *out = NULL;
   return dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &desc, init, NULL,
                                               &IID_ID3D12Resource, (void **)out);
}

/* 建一个队列：普通优先级、无标志、节点掩码 0（单适配器） */
HRESULT
d12p_queue_create(ID3D12Device *dev, D3D12_COMMAND_LIST_TYPE type, ID3D12CommandQueue **out)
{
   D3D12_COMMAND_QUEUE_DESC desc;

   memset(&desc, 0, sizeof(desc));
   desc.Type = type;
   desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
   desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
   desc.NodeMask = 0;
   return dev->lpVtbl->CreateCommandQueue(dev, &desc, &IID_ID3D12CommandQueue, (void **)out);
}

/* ---- 子测试的公共运行器 ----------------------------------------------------
 * -mem、-pso、-queue、-bind、-cmd、-compute 与 -tex 各是一张子测试表，都由
 * d12p_run_group 运行：每个目标适配器建一次 1_0_CORE 设备，依次运行表里的子测试。
 *
 * 建视图一类入口没有返回值，运行时拒绝调用或驱动回 E_INVALIDARG 时把设备标成已移除，
 * 此后这台设备上的调用一律返回 DXGI_ERROR_DEVICE_REMOVED。为使每个子测试的结果只
 * 反映它自己，每个子测试开始前查 GetDeviceRemovedReason：不是 S_OK 时写一行原因
 * （含上一个子测试的名字），释放这台设备，重新建一台并重新查能力，再运行。各子测试
 * 只在自己内部建拆对象，设备之外没有跨子测试的对象。换不出可用的设备时这个子测试
 * 记失败（没有测到不能当作通过），原因写换设备的返回值，下一个子测试开始前再试。 */

/* 一个子测试没有运行：打一行 SKIP 与原因的 hr，不判定、不计数 */
void
d12p_skip_line(const char *name, unsigned idx, unsigned long hr)
{
   printf("TEST %-12s SKIP a%u hr=0x%08lx\n", name, idx, hr);
   g_test_reported = 1;
}

/* 能力行：各组按这几项选期望与写法。core 是 d12p_caps_core_only 的结果。 */
void
d12p_caps_line(unsigned idx, const D12P_DEVCAPS *caps)
{
   printf("D12P-DEV a%u caps fl_hr=0x%08lx max_fl=0x%x opt_hr=0x%08lx binding_tier=%u opt19_hr=0x%08lx "
          "custom_heap=%u core=%d forced_core=%d\n",
          idx, (unsigned long)caps->fl_hr, caps->max_fl, (unsigned long)caps->opt_hr, caps->binding_tier,
          (unsigned long)caps->opt19_hr, caps->custom_heap, d12p_caps_core_only(caps), g_core);
}

/* 子测试 next 开始前核对设备。设备可用时返回 1。设备已被移除（或上一次没有换成）时
 * 换一台新设备：写移除原因行（prev 是上一个运行过的子测试，还没有运行过时是
 * "create"）与换设备行，成功时重查能力并返回 1；失败时 *dev 为空，next 记失败
 * （原因写建设备的返回值或新设备的移除原因），返回 0。
 * 换设备行的 refs 是旧设备最后一次 Release 的返回值，这一次没有释放旧设备时写 -。
 * 不为 0 表示还有对象引用着旧设备：运行时对同一适配器只保留一台设备，旧设备没有
 * 销毁时 D3D12CreateDevice 返回 DXGI_ERROR_DEVICE_REMOVED（电脑上实测）。 */
static int
d12p_group_device(PfnD3D12CreateDevice create12, unsigned idx, D12P_CTX *ctx, ID3D12Device **dev,
                  const char *prev, const char *next)
{
   char refs_txt[16] = "-";
   char why[160];

   if (*dev != NULL) {
      const HRESULT removed = (*dev)->lpVtbl->GetDeviceRemovedReason(*dev);

      if (removed == S_OK)
         return 1;
      printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", idx, prev, (unsigned long)removed);
      snprintf(refs_txt, sizeof(refs_txt), "%lu", (unsigned long)(*dev)->lpVtbl->Release(*dev));
      *dev = NULL;
   }

   const unsigned long long t0 = d12p_ticks();
   HRESULT hr = create12((IUnknown *)ctx->dxgi, D3D_FEATURE_LEVEL_1_0_CORE, &IID_ID3D12Device, (void **)dev);
   const unsigned long long us = d12p_us_since(t0);
   HRESULT removed = S_OK;

   if (SUCCEEDED(hr) && *dev != NULL)
      removed = (*dev)->lpVtbl->GetDeviceRemovedReason(*dev);
   else if (SUCCEEDED(hr))
      hr = E_FAIL;
   printf("D12P-DEV a%u device recreated for %s refs=%s hr=0x%08lx removed=0x%08lx us=%llu\n", idx, next,
          refs_txt, (unsigned long)hr, (unsigned long)removed, us);
   if (FAILED(hr) || removed != S_OK) {
      if (*dev != NULL)
         (*dev)->lpVtbl->Release(*dev);
      *dev = NULL;
      snprintf(why, sizeof(why), "no usable device after %s: recreate hr=0x%08lx removed=0x%08lx", prev,
               (unsigned long)hr, (unsigned long)removed);
      d12p_test(next, 0, why);
      return 0;
   }
   d12p_devcaps(*dev, &ctx->caps);
   d12p_caps_line(idx, &ctx->caps);
   return 1;
}

/* ---- D3D12 调试层（-debuglayer：尽力打开，缺失时打印原因并继续） ------------
 * -sm6 与访问 GPU 的视频组共用。调试层要在建设备之前打开，由 main 在运行这些组之前
 * 调用一次 d12p_debug_layer_enable。消息排空读设备自己的 ID3D12InfoQueue（调试层把
 * 消息存进设备的队列；接口、消息结构、严重级枚举与 IID 都来自 d3d12sdklayers.h，
 * 本程序已含 initguid.h，IID 有定义）。
 * 每个子项结束时逐条打印 D12P-DBG <严重级> <ID> <文字>（严重级取 D3D12_MESSAGE_
 * SEVERITY 的数值：0=CORRUPTION、1=ERROR、2=WARNING、3=INFO、4=MESSAGE），打印后
 * 清空队列；队列空时不打行。运行时在交给驱动之前拒绝的调用（例如着色器要求的特性
 * 位设备没有报）只在这里写出原因，驱动日志里没有对应的行。 */

/* 打开调试层，返回 D3D12GetDebugInterface 的结果；缺 d3d12SDKLayers.dll 时为失败值。
 * 不打印：-gsh 与 -debuglayer 各用自己的行格式。 */
HRESULT
d12p_debug_layer_open(void)
{
   ID3D12Debug *dbg = NULL;
   HRESULT hr = D3D12GetDebugInterface(&IID_ID3D12Debug, (void **)&dbg);

   if (SUCCEEDED(hr) && dbg == NULL)
      hr = E_NOINTERFACE;
   if (SUCCEEDED(hr))
      dbg->lpVtbl->EnableDebugLayer(dbg);
   if (dbg != NULL)
      dbg->lpVtbl->Release(dbg);
   return hr;
}

void
d12p_debug_layer_enable(void)
{
   const HRESULT hr = d12p_debug_layer_open();

   if (SUCCEEDED(hr))
      printf("D12P-DBG debug_layer=on hr=0x%08lx\n", (unsigned long)hr);
   else
      printf("D12P-DBG debug_layer=unavailable hr=0x%08lx "
             "object=D3D12GetDebugInterface field=SDK_layers value=absent\n", (unsigned long)hr);
}

/* 把设备信息队列里存着的消息逐条打 D12P-DBG 行并清空队列；取不到信息队列（设备
 * 为空、QI 失败或没给 -debuglayer）时什么也不做 */
void
d12p_debug_drain(ID3D12Device *dev)
{
   ID3D12InfoQueue *iq = NULL;
   UINT64 n;

   if (!g_debuglayer || dev == NULL ||
       FAILED(dev->lpVtbl->QueryInterface(dev, &IID_ID3D12InfoQueue, (void **)&iq)) || iq == NULL)
      return;
   n = iq->lpVtbl->GetNumStoredMessages(iq);
   for (UINT64 i = 0; i < n; i++) {
      SIZE_T len = 0;
      D3D12_MESSAGE *m;

      if (FAILED(iq->lpVtbl->GetMessage(iq, i, NULL, &len)) || len == 0u)
         continue;
      m = (D3D12_MESSAGE *)malloc(len);
      if (m == NULL)
         break;
      if (SUCCEEDED(iq->lpVtbl->GetMessage(iq, i, m, &len)) && m->pDescription != NULL)
         printf("D12P-DBG %u %lu %s\n", (unsigned)m->Severity, (unsigned long)m->ID, m->pDescription);
      free(m);
   }
   iq->lpVtbl->ClearStoredMessages(iq);
   iq->lpVtbl->Release(iq);
}

/* 运行一组子测试。建不成设备时各子测试打 SKIP 与建设备的 hr，不计入 RESULT 的 pass
 * 与 fail。返回 1 = 至少一个适配器上运行了子测试。给了 -debuglayer 时（只有 -sm6
 * 走到这里）建设备之后与每个子项结束时排空一次调试层消息；换设备在下一项开始时
 * 进行，旧设备的消息已在上一项末排空。 */
int
d12p_run_group(PfnD3D12CreateDevice create12, const D12P_GROUP *group)
{
   int ran = 0;

   for (unsigned i = 0; i < g_nad; i++) {
      const unsigned idx = i + 1u;
      D12P_DLLNOTES notes;
      D12P_CTX ctx;
      ID3D12Device *dev = NULL;
      char lb[1024], ub[1024];
      unsigned long long us = 0;
      const char *prev = "create";
      const HRESULT hr = d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, D3D_FEATURE_LEVEL_1_0_CORE, &notes,
                                       &dev, &us);

      printf("D12P-CREATE a%u via=dxgi fl=1_0_core hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", idx,
             (unsigned long)hr, d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
             d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
      if (dev == NULL) {
         for (unsigned t = 0; t < group->n; t++)
            d12p_skip_line(group->tests[t].name, idx, (unsigned long)hr);
         continue;
      }
      memset(&ctx, 0, sizeof(ctx));
      ctx.dxgi = g_ad[i].dxgi;
      d12p_devcaps(dev, &ctx.caps);
      d12p_caps_line(idx, &ctx.caps);
      d12p_debug_drain(dev);
      if (group->gate != NULL && !group->gate(idx, dev, &ctx)) {
         dev->lpVtbl->Release(dev);
         continue;
      }
      ran = 1;
      for (unsigned t = 0; t < group->n; t++) {
         const D12P_SUBTEST *st = &group->tests[t];

         if (!d12p_group_device(create12, idx, &ctx, &dev, prev, st->name))
            continue;
         if (st->run_ctx != NULL)
            st->run_ctx(idx, dev, &ctx);
         else
            st->run(idx, dev);
         d12p_debug_drain(dev);
         prev = st->name;
      }
      if (dev != NULL) {
         const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

         if (removed != S_OK)
            printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", idx, prev, (unsigned long)removed);
         dev->lpVtbl->Release(dev);
      }
   }
   return ran;
}

/*
 * shimcheck.c：按系统加载器的加载方式（LoadLibraryExW flags 0）装入 ARM64X 垫片 DLL，调用一个
 * 已知安全的导出，触发垫片的第一次调用初始化，再核对同目录实体是否已被垫片装载。
 * 只读：不装驱动、不改注册表；调用的导出是 vk_icdNegotiateLoaderICDInterfaceVersion / DrvValidateVersion /
 * D3DKMTCloseAdapter / clGetExtensionFunctionAddress / OpenAdapter12 / DllGetClassObject，都不创建对象
 * （D3D 传无效句柄、D3D12 传空参数、MFT 传空 CLSID，都只返回错误码）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：D3D-LOAD-FWD
 *
 * 用法：shimcheck-<arch>.exe <垫片路径> -vk | -wgl | -d3d | -cl | -d3d12 | -mft
 *   垫片路径可以是绝对或相对路径，分隔符可以是反斜杠或正斜杠，最长 519 个字符。垫片目录与基名取自
 *   装载后 GetModuleFileNameW 给出的全路径。
 *   缺省 flags 0：系统 Vulkan 加载器 1.3.300 与系统 opengl32 都这样装 ICD（开发板实测：
 *   纯转发在 flags 0x0 下 GetProcAddress 报 127）。
 *   垫片必须在这种方式下工作，所以演练不用 LOAD_WITH_ALTERED_SEARCH_PATH。
 *   -vk：调 vk_icdNegotiateLoaderICDInterfaceVersion(&ver)，ver 起 5，期望返回 0（VK_SUCCESS）。
 *   -wgl：调 DrvValidateVersion(2)，期望非 0（Mesa 的实现恒返回 true）。
 *   -d3d：调 D3DKMTCloseAdapter(&info)，info 的 hAdapter 填 0（无效句柄），期望返回值不是垫片自己的
 *         失败值 0xC0000001——那个值表示实体没装到，别值说明转调到了实体。
 *   -cl：调 clGetExtensionFunctionAddress("clIcdGetPlatformIDsKHR")，期望非 NULL。Khronos 加载器
 *        就是这样取 ICD 入口的，回 NULL 就跳过这家；实体没装到时垫片正好回 NULL
 *        [参考: OpenCL-ICD-Loader v2026.05.29/loader/icd.c]。
 *   -d3d12：调 OpenAdapter12(NULL)，期望返回 0x80070057（E_INVALIDARG）——实体的适配器入口对空
 *        参数回这个值（docs/d3d12/loading/adapter/，参数校验先于开关判定）；垫片自己没装到实体时
 *        回 E_FAIL（0x80004005），两个值可分。
 *   -mft：调 DllGetClassObject(&GUID_NULL, &IID_IClassFactory, &ppv)，期望返回 0x80040111
 *        （CLASS_E_CLASSNOTAVAILABLE）且 ppv 为 NULL。实体的类工厂只接受两个 MFT 的 CLSID，其它
 *        CLSID 由 WRL 的 Module::GetClassObject 返回这个值（wrl/module.h）；垫片没有装载到实体时
 *        返回 E_UNEXPECTED（0x8000FFFF）并置 ppv 为 NULL，两个值可以区分。本调用不创建 COM 对象，
 *        不访问 D3D12，在电脑上运行安全。
 *   实体名从垫片文件名推导：本工具是 x64 就找 <基名>_x64.dll，ARM64 就找 <基名>_arm64.dll，
 *   与垫片的视图规则一致（shimcore.h）。
 *
 * DBWIN 捕获：创建 DBWIN_BUFFER / DBWIN_BUFFER_READY / DBWIN_DATA_READY 后，本进程调的
 * OutputDebugStringA 会写进共享缓冲。捕获行以 SHIMCHECK-DBG 打出——实体缺失时垫片写的
 * 那行英文诊断（含实体全路径与 GetLastError）由此核对。
 *
 * 输出（一行一事）：
 *   SHIMCHECK-PROC build=<x64|arm64> entity=<推导的实体文件名>
 *   SHIMCHECK-LOAD path="<路径>" flags=0x0 load=ok machine=0x.... exports=<N>   （或 load=err=<GetLastError>）
 *   SHIMCHECK-CALL <名> ret=<值> [ver=<值>] ok|bad
 *   SHIMCHECK-ENTITY path="<路径>" loaded=<0|1> machine=0x.... same_dir=<0|1>
 *   SHIMCHECK-DBG <捕获的诊断行>
 *   RESULT pass|fail
 * 退出码：0 = 装载、调用、实体同目录装载全部符合；1 = 否则；2 = 用法错误。
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#if defined(_M_ARM64EC)
#define SHIMCHECK_BUILD "arm64ec"
#define SHIMCHECK_SUFFIX L"_x64.dll"
#elif defined(_M_ARM64)
#define SHIMCHECK_BUILD "arm64"
#define SHIMCHECK_SUFFIX L"_arm64.dll"
#elif defined(_M_X64) || defined(_M_AMD64)
#define SHIMCHECK_BUILD "x64"
#define SHIMCHECK_SUFFIX L"_x64.dll"
#else
#error "shimcheck: unsupported architecture"
#endif

#define SC_COUNTOF(a) (sizeof(a) / sizeof((a)[0])) /* 数组的元素个数 */

static HANDLE g_dataReady, g_bufReady, g_stopEvt;
static volatile LONG g_dbgLines;

/* GUID_NULL 与 IID_IClassFactory 的值写在这里：本工具不链接 uuid.lib，WIN32_LEAN_AND_MEAN 下的
 * windows.h 也不包含 ole 头。IID_IClassFactory = {00000001-0000-0000-C000-000000000046}，取自
 * unknwn.h 中 IClassFactory 的 MIDL_INTERFACE 声明。 */
static const GUID s_null_guid = {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}};
static const GUID s_iid_classfactory =
   {0x00000001, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

static DWORD WINAPI
dbg_reader(LPVOID arg)
{
   char *buf = (char *)arg;
   while (WaitForSingleObject(g_stopEvt, 0) != WAIT_OBJECT_0) {
      SetEvent(g_bufReady);
      DWORD w = WaitForSingleObject(g_dataReady, 200);
      if (w != WAIT_OBJECT_0)
         continue;
      /* DBWIN_BUFFER：DWORD 进程号 + 以 NUL 结尾的 ASCII 串 */
      if (strncmp(buf + 4, "RKSHIM ", 7) == 0) {
         printf("SHIMCHECK-DBG %s\n", buf + 4);
         InterlockedIncrement(&g_dbgLines);
      }
   }
   return 0;
}

static WORD
module_machine(HMODULE m)
{
   const BYTE *base = (const BYTE *)m;
   const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
   const IMAGE_NT_HEADERS64 *nt = (const IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
   return nt->FileHeader.Machine;
}

int
wmain(int argc, wchar_t **argv)
{
   const wchar_t *path = NULL;
   int is_vk = 0, is_wgl = 0, is_d3d = 0, is_cl = 0, is_d3d12 = 0, is_mft = 0;
   DWORD exports = 0;

   for (int i = 1; i < argc; i++) {
      if (wcscmp(argv[i], L"-vk") == 0) {
         is_vk = 1;
      } else if (wcscmp(argv[i], L"-wgl") == 0) {
         is_wgl = 1;
      } else if (wcscmp(argv[i], L"-d3d") == 0) {
         is_d3d = 1;
      } else if (wcscmp(argv[i], L"-cl") == 0) {
         is_cl = 1;
      } else if (wcscmp(argv[i], L"-d3d12") == 0) {
         is_d3d12 = 1;
      } else if (wcscmp(argv[i], L"-mft") == 0) {
         is_mft = 1;
      } else if (!path) {
         path = argv[i];
      } else {
         path = NULL;
         break;
      }
   }
   if (!path || is_vk + is_wgl + is_d3d + is_cl + is_d3d12 + is_mft != 1) {
      printf("usage: shimcheck <path of shim.dll> -vk | -wgl | -d3d | -cl | -d3d12 | -mft\n");
      return 2;
   }

   /* 实体名 = <垫片基名>_<本工具架构>.dll，实体应在垫片目录里。装载前只核对参数的长度与 .dll 后缀；
    * 目录与基名在装载后从加载器给出的全路径拆分（见下），命令行可以是相对路径或用正斜杠。
    * 长度上限与 shim_path 的容量相同；UTF-8 每个 UTF-16 码元最多 3 字节，p8、e8 按此留足。 */
   wchar_t entity[MAX_PATH * 2], dir[MAX_PATH * 2], shim_path[MAX_PATH * 2];
   const size_t path_len = wcslen(path);
   if (path_len >= SC_COUNTOF(shim_path) || path_len < 5 || _wcsicmp(path + path_len - 4, L".dll") != 0) {
      printf("SHIMCHECK-LOAD path error: not a .dll path of at most %u characters\nRESULT fail\n",
             (unsigned)(SC_COUNTOF(shim_path) - 1));
      return 1;
   }

   char p8[MAX_PATH * 2 * 3], e8[MAX_PATH * 2 * 3];
   WideCharToMultiByte(CP_UTF8, 0, path, -1, p8, sizeof p8, NULL, NULL);
   char suffix8[16];
   WideCharToMultiByte(CP_UTF8, 0, SHIMCHECK_SUFFIX, -1, suffix8, sizeof suffix8, NULL, NULL);
   printf("SHIMCHECK-PROC build=%s entity=%s\n", SHIMCHECK_BUILD, suffix8 + 1 /* 去掉前导下划线看基名后缀 */);

   /* DBWIN 捕获先就位，再装载垫片 */
   HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, L"DBWIN_BUFFER");
   char *dbuf = map ? (char *)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 4096) : NULL;
   HANDLE thread = NULL;
   if (dbuf) {
      g_bufReady = CreateEventW(NULL, FALSE, FALSE, L"DBWIN_BUFFER_READY");
      g_dataReady = CreateEventW(NULL, FALSE, FALSE, L"DBWIN_DATA_READY");
      g_stopEvt = CreateEventW(NULL, TRUE, FALSE, NULL);
      if (g_bufReady && g_dataReady && g_stopEvt)
         thread = CreateThread(NULL, 0, dbg_reader, dbuf, 0, NULL);
   }

   HMODULE h = LoadLibraryExW(path, NULL, 0);
   if (!h) {
      printf("SHIMCHECK-LOAD path=\"%s\" flags=0x0 load=err=%lu\n", p8, (unsigned long)GetLastError());
      printf("RESULT fail\n");
      return 1;
   }
   /* 加载器给出的是反斜杠分隔的全路径，与下面实体的 GetModuleFileNameW 结果同源比较目录。
    * 返回值等于容量表示路径被截断，按失败处理。 */
   const DWORD shim_len = GetModuleFileNameW(h, shim_path, (DWORD)SC_COUNTOF(shim_path));
   if (shim_len == 0 || shim_len >= SC_COUNTOF(shim_path)) {
      printf("SHIMCHECK-LOAD path=\"%s\" GetModuleFileNameW len=%lu err=%lu\nRESULT fail\n", p8,
             (unsigned long)shim_len, (unsigned long)GetLastError());
      return 1;
   }
   const wchar_t *leaf = wcsrchr(shim_path, L'\\');
   const wchar_t *base = leaf ? leaf + 1 : shim_path;
   const size_t dir_len = (size_t)(base - shim_path); /* 含末尾反斜杠，小于 shim_len */
   const size_t base_len = wcslen(base);
   wmemcpy(dir, shim_path, dir_len);
   dir[dir_len] = L'\0';
   if (base_len < 5 || _wcsicmp(base + base_len - 4, L".dll") != 0) {
      printf("SHIMCHECK-LOAD path=\"%s\" loaded file name is not a .dll name\nRESULT fail\n", p8);
      return 1;
   }
   /* _snwprintf 的输出达到容量时不写结尾 NUL（恰好等于容量时返回容量，超过时返回负值）；
    * 按返回值判定，不使用未终止的串 */
   const int ent_len = _snwprintf(entity, SC_COUNTOF(entity), L"%.*s%s", (int)(base_len - 4), base,
                                  SHIMCHECK_SUFFIX);
   if (ent_len < 0 || (size_t)ent_len >= SC_COUNTOF(entity)) {
      printf("SHIMCHECK-LOAD path=\"%s\" entity file name longer than %u characters\nRESULT fail\n", p8,
             (unsigned)(SC_COUNTOF(entity) - 1));
      return 1;
   }
   WideCharToMultiByte(CP_UTF8, 0, entity, -1, e8, sizeof e8, NULL, NULL);
   const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)h;
   const IMAGE_NT_HEADERS64 *nt = (const IMAGE_NT_HEADERS64 *)((const BYTE *)h + dos->e_lfanew);
   const IMAGE_EXPORT_DIRECTORY *ed = NULL;
   if (nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress)
      ed = (const IMAGE_EXPORT_DIRECTORY *)((const BYTE *)h +
            nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
   exports = ed ? ed->NumberOfNames : 0;
   printf("SHIMCHECK-LOAD path=\"%s\" flags=0x0 load=ok machine=0x%04X exports=%lu\n", p8, module_machine(h),
          (unsigned long)exports);

   /* 调一个已知安全的导出，触发垫片的第一次调用初始化 */
   int call_ok = 0;
   if (is_vk) {
      typedef int (*PFN_negotiate)(unsigned int *);
      PFN_negotiate negotiate = (PFN_negotiate)(void *)GetProcAddress(h, "vk_icdNegotiateLoaderICDInterfaceVersion");
      if (!negotiate) {
         printf("SHIMCHECK-CALL vk_icdNegotiateLoaderICDInterfaceVersion missing\n");
      } else {
         unsigned int ver = 5;
         const int r = negotiate(&ver);
         call_ok = r == 0 && ver >= 5; /* VK_SUCCESS，且接口版本不低于请求值 */
         printf("SHIMCHECK-CALL vk_icdNegotiateLoaderICDInterfaceVersion(5) ret=%d ver=%lu %s\n", r,
                (unsigned long)ver, call_ok ? "ok" : "bad");
      }
   } else if (is_wgl) {
      typedef BOOL (*PFN_validate)(unsigned long);
      PFN_validate validate = (PFN_validate)(void *)GetProcAddress(h, "DrvValidateVersion");
      if (!validate) {
         printf("SHIMCHECK-CALL DrvValidateVersion missing\n");
      } else {
         const BOOL r = validate(2);
         call_ok = r != 0;
         printf("SHIMCHECK-CALL DrvValidateVersion(2) ret=%d %s\n", (int)r, call_ok ? "ok" : "bad");
      }
   } else if (is_cl) {
      /* clGetExtensionFunctionAddress：按名字取入口，不创建平台、设备或上下文。取
       * clIcdGetPlatformIDsKHR，实体会回非 NULL；垫片没装到实体时回 NULL（加载器见到 NULL
       * 就跳过这家 ICD，所以负例的期望值也是 NULL）。 */
      typedef void *(*PFN_getext)(const char *);
      PFN_getext get_ext = (PFN_getext)(void *)GetProcAddress(h, "clGetExtensionFunctionAddress");
      if (!get_ext) {
         printf("SHIMCHECK-CALL clGetExtensionFunctionAddress missing\n");
      } else {
         void *p = get_ext("clIcdGetPlatformIDsKHR");
         call_ok = p != NULL;
         printf("SHIMCHECK-CALL clGetExtensionFunctionAddress(\"clIcdGetPlatformIDsKHR\") ret=%s %s\n",
                p ? "non-null" : "null", call_ok ? "ok" : "bad");
      }
   } else if (is_d3d12) {
      /* OpenAdapter12(NULL)：实体的适配器入口先做参数校验（docs/d3d12/loading/adapter/），空参数回
       * E_INVALIDARG = 0x80070057，不写日志、不创建对象。垫片自己没装到实体时回 E_FAIL
       * （0x80004005），所以"恰好是这个值"才说明调用转到了实体。 */
      typedef long (*PFN_open12)(void *);
      PFN_open12 open12 = (PFN_open12)(void *)GetProcAddress(h, "OpenAdapter12");
      if (!open12) {
         printf("SHIMCHECK-CALL OpenAdapter12 missing\n");
      } else {
         const long r = open12(NULL);
         call_ok = r == (long)0x80070057;
         printf("SHIMCHECK-CALL OpenAdapter12(NULL) ret=0x%08lX %s\n", (unsigned long)r,
                call_ok ? "ok" : "bad");
      }
   } else if (is_mft) {
      /* 判据见文件头 -mft 一条：仅当返回 0x80040111 且 ppv 为 NULL 时，调用转到了实体。 */
      typedef long (*PFN_getclass)(const GUID *, const GUID *, void **);
      PFN_getclass get_class = (PFN_getclass)(void *)GetProcAddress(h, "DllGetClassObject");
      if (!get_class) {
         printf("SHIMCHECK-CALL DllGetClassObject missing\n");
      } else {
         int sentinel;
         void *ppv = &sentinel; /* 非 NULL 的哨兵：实体或垫片都该把它置 NULL */
         const long r = get_class(&s_null_guid, &s_iid_classfactory, &ppv);
         call_ok = r == (long)0x80040111 && ppv == NULL;
         printf("SHIMCHECK-CALL DllGetClassObject(GUID_NULL, IID_IClassFactory) ret=0x%08lX ppv=%s %s\n",
                (unsigned long)r, ppv ? "set" : "null", call_ok ? "ok" : "bad");
      }
   } else {
      /* D3DKMTCloseAdapter：SDK 的原型是 NTSTATUS APIENTRY f(const D3DKMT_CLOSEADAPTER*)，
       * 结构第一个字段是 hAdapter。填 0 = 无效句柄，实体的桩只回状态码、不解引用别处
       * （电脑上回 STATUS_SUCCESS = 0；垫片自己没装到实体时回 STATUS_UNSUCCESSFUL = 0xC0000001，
       * 所以"不是这个值"就说明调用转到了实体）。 */
      typedef int (*PFN_close)(const void *);
      PFN_close close_adapter = (PFN_close)(void *)GetProcAddress(h, "D3DKMTCloseAdapter");
      if (!close_adapter) {
         printf("SHIMCHECK-CALL D3DKMTCloseAdapter missing\n");
      } else {
         unsigned int info = 0; /* hAdapter = 0 */
         const int r = close_adapter(&info);
         call_ok = r != (int)0xC0000001;
         printf("SHIMCHECK-CALL D3DKMTCloseAdapter(hAdapter=0) ret=0x%08X %s\n", (unsigned int)r,
                call_ok ? "ok" : "bad");
      }
   }

   /* 实体核对：垫片应已把同目录实体装进本进程。只查模块在不在，不许自己装载
    * （否则垫片失败的对照也被这条装载救活，核对就失效了）。 */
   HMODULE hm = GetModuleHandleW(entity);
   int loaded = hm != NULL;
   int same_dir = 0, ent_machine = 0;
   if (loaded) {
      wchar_t mp[MAX_PATH * 2];
      const DWORD mp_len = GetModuleFileNameW(hm, mp, (DWORD)SC_COUNTOF(mp));
      if (mp_len != 0 && mp_len < SC_COUNTOF(mp)) { /* 截断的路径不比较，same_dir 保持 0 */
         const wchar_t *mleaf = wcsrchr(mp, L'\\');
         const size_t mdir_len = mleaf ? (size_t)(mleaf - mp + 1) : 0;
         wchar_t mdir[MAX_PATH * 2];
         wmemcpy(mdir, mp, mdir_len);
         mdir[mdir_len] = L'\0';
         same_dir = _wcsicmp(mdir, dir) == 0;
      }
      ent_machine = module_machine(hm);
   }
   printf("SHIMCHECK-ENTITY path=\"%s\" loaded=%d machine=0x%04X same_dir=%d\n", e8, loaded, ent_machine, same_dir);

   /* 等 DBWIN 行落地（垫片失败时写一行 RKSHIM）。读线程靠 200ms 超时看停止位退出：
    * 不用 SetEvent(dataReady) 唤醒——那会让它把缓冲里的旧行再读一遍。 */
   Sleep(400);
   if (g_stopEvt)
      SetEvent(g_stopEvt);
   if (thread)
      WaitForSingleObject(thread, 2000);

   const int pass = call_ok && loaded && same_dir;
   printf("RESULT %s\n", pass ? "pass" : "fail");
   return pass ? 0 : 1;
}

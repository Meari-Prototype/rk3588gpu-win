/*
 * fwdcheck.c：按图形运行时的加载方式装入 ARM64X DLL（纯转发或垫片），逐个名字解析导出，看落到哪个模块。
 * 只读：不调用目标 DLL 的任何导出函数（只 LoadLibraryExW + GetProcAddress + 查模块），不碰驱动安装、不碰注册表。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：D3D-LOAD-FWD
 *
 * 用法：fwdcheck-<arch>.exe <DLL 的全路径> [-plain] [-shim]
 *   缺省 LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH)：d3d11.dll / dxgi.dll 装 UMD 就是这个标志，
 *   失败且错误码是 ERROR_INVALID_PARAMETER 时才退回 0（PC 的 x64 d3d11.dll 与板上 ARM64X d3d11.dll 两个视图
 *   反汇编核实）。-plain 改用 0 作对照：纯转发的目标只在转发 DLL 同目录、不在标准
 *   搜索路径里时，解析应当失败。
 *   -shim：判据按垫片的口径——导出一个都不许是转发项，且每个名字都解析到本文件里（垫片自己
 *   实现全部导出，实体由垫片第一次被调用时才装，这里不调用，所以目标就是垫片本身）。
 *   导出目录读的是本进程里映射好的那份：ARM64X 映像装进 x64 / ARM64EC 进程时，加载器已按 ARM64X 动态重定位
 *   把文件头 machine 与导出目录换成 EC 视图，所以 x64 版本工具看到的就是 x64 进程看到的转发。
 *
 * 输出（一行一事）：
 *   FWDCHECK-PROC build=<arm64|x64|arm64ec> process_machine=0x.... native_machine=0x....
 *   FWDCHECK-LOAD path="<路径>" flags=0x8 load=ok module_machine=0x.... exports=<N>   （或 load=err=<GetLastError>）
 *   FWDCHECK-EXPORT <名字> fwd=<转发串|-> resolved=<模块文件名> machine=0x....            （或 resolved=err=<码>）
 *   FWDCHECK-TARGET path="<目标模块全路径>" machine=0x.... same_dir=<0|1>
 *   FWDCHECK-SUMMARY names=<N> forwarded=<F> resolved=<R> failed=<X> targets=<T> same_dir=<0|1>
 *   RESULT pass|fail
 * 退出码：0 = 每个名字都解析到、目标模块都在 DLL 同目录（-shim 时还要求没有转发项、目标就是这个文件）；
 *         1 = 否则；2 = 用法错误。
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#if defined(_M_ARM64EC)
#define FWDCHECK_BUILD "arm64ec"
#elif defined(_M_ARM64)
#define FWDCHECK_BUILD "arm64"
#elif defined(_M_X64)
#define FWDCHECK_BUILD "x64"
#else
#define FWDCHECK_BUILD "other"
#endif

#define MAX_TARGETS 8

static void
to_u8(const wchar_t *w, char *out, int n)
{
   if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, NULL, NULL)) {
      strncpy(out, "?", (size_t)n);
   }
}

/* 映射好的模块：文件头 machine（ARM64X 在 EC 进程里已被换成 EC 视图的值） */
static WORD
module_machine(HMODULE m)
{
   const BYTE *base = (const BYTE *)m;
   const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
   const IMAGE_NT_HEADERS64 *nt = (const IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
   return nt->FileHeader.Machine;
}

/* 去掉文件名留目录（含末尾反斜杠） */
static void
dir_of(const wchar_t *path, wchar_t *dir, size_t n)
{
   const wchar_t *s = wcsrchr(path, L'\\');
   size_t len = s ? (size_t)(s - path + 1) : 0;
   if (len >= n) {
      len = n - 1;
   }
   wmemcpy(dir, path, len);
   dir[len] = L'\0';
}

int
wmain(int argc, wchar_t **argv)
{
   DWORD flags = LOAD_WITH_ALTERED_SEARCH_PATH;
   const wchar_t *path = NULL;
   int want_shim = 0;
   USHORT pm = 0, nm = 0;
   char p8[3 * MAX_PATH];
   wchar_t fwd_path[MAX_PATH], fwd_dir[MAX_PATH];
   wchar_t targets[MAX_TARGETS][MAX_PATH];
   int ntargets = 0, same_dir = 1, all_self = 1;
   DWORD forwarded = 0, resolved = 0, failed = 0;

   for (int i = 1; i < argc; i++) {
      if (wcscmp(argv[i], L"-plain") == 0) {
         flags = 0;
      } else if (wcscmp(argv[i], L"-shim") == 0) {
         want_shim = 1;
      } else if (!path) {
         path = argv[i];
      } else {
         path = NULL;
         break;
      }
   }
   if (!path) {
      printf("usage: fwdcheck <full path of the DLL> [-plain] [-shim]\n");
      return 2;
   }
   to_u8(path, p8, (int)sizeof p8);

   if (!IsWow64Process2(GetCurrentProcess(), &pm, &nm)) {
      pm = nm = 0xFFFF;
   }
   printf("FWDCHECK-PROC build=%s process_machine=0x%04X native_machine=0x%04X\n",
          FWDCHECK_BUILD, pm, nm);

   HMODULE h = LoadLibraryExW(path, NULL, flags);
   if (!h) {
      printf("FWDCHECK-LOAD path=\"%s\" flags=0x%lX load=err=%lu\n", p8, (unsigned long)flags,
             (unsigned long)GetLastError());
      printf("RESULT fail\n");
      return 1;
   }
   if (!GetModuleFileNameW(h, fwd_path, MAX_PATH)) {
      wcsncpy(fwd_path, path, MAX_PATH - 1);
      fwd_path[MAX_PATH - 1] = L'\0';
   }
   dir_of(fwd_path, fwd_dir, MAX_PATH);

   const BYTE *base = (const BYTE *)h;
   const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
   const IMAGE_NT_HEADERS64 *nt = (const IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
   const IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
   if (dd->VirtualAddress == 0 || dd->Size == 0) {
      printf("FWDCHECK-LOAD path=\"%s\" flags=0x%lX load=ok module_machine=0x%04X exports=0\n", p8,
             (unsigned long)flags, module_machine(h));
      printf("RESULT fail\n");
      return 1;
   }
   const IMAGE_EXPORT_DIRECTORY *ed = (const IMAGE_EXPORT_DIRECTORY *)(base + dd->VirtualAddress);
   const DWORD *fun = (const DWORD *)(base + ed->AddressOfFunctions);
   const DWORD *nam = (const DWORD *)(base + ed->AddressOfNames);
   const WORD *ord = (const WORD *)(base + ed->AddressOfNameOrdinals);
   printf("FWDCHECK-LOAD path=\"%s\" flags=0x%lX load=ok module_machine=0x%04X exports=%lu\n", p8,
          (unsigned long)flags, module_machine(h), (unsigned long)ed->NumberOfNames);

   for (DWORD i = 0; i < ed->NumberOfNames; i++) {
      const char *name = (const char *)(base + nam[i]);
      DWORD rva = fun[ord[i]];
      const char *fwd = (rva >= dd->VirtualAddress && rva < dd->VirtualAddress + dd->Size)
                           ? (const char *)(base + rva) : NULL;
      if (fwd) {
         forwarded++;
      }
      FARPROC fp = GetProcAddress(h, name);
      if (!fp) {
         failed++;
         printf("FWDCHECK-EXPORT %s fwd=%s resolved=err=%lu\n", name, fwd ? fwd : "-",
                (unsigned long)GetLastError());
         continue;
      }
      HMODULE m = NULL;
      wchar_t mp[MAX_PATH] = L"";
      char mp8[3 * MAX_PATH];
      if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                              GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              (LPCWSTR)(ULONG_PTR)fp, &m) || !m ||
          !GetModuleFileNameW(m, mp, MAX_PATH)) {
         failed++;
         printf("FWDCHECK-EXPORT %s fwd=%s resolved=err=module_of_address\n", name, fwd ? fwd : "-");
         continue;
      }
      resolved++;
      /* -shim 用：解析到的模块是不是这个文件自己（垫片的导出在本模块里实现） */
      if (_wcsicmp(mp, fwd_path) != 0) {
         all_self = 0;
      }
      const wchar_t *leaf = wcsrchr(mp, L'\\');
      to_u8(leaf ? leaf + 1 : mp, mp8, (int)sizeof mp8);
      printf("FWDCHECK-EXPORT %s fwd=%s resolved=%s machine=0x%04X\n", name, fwd ? fwd : "-", mp8,
             module_machine(m));
      int known = 0;
      for (int t = 0; t < ntargets; t++) {
         if (_wcsicmp(targets[t], mp) == 0) {
            known = 1;
         }
      }
      if (!known && ntargets < MAX_TARGETS) {
         wchar_t td[MAX_PATH];
         int sd;
         wcsncpy(targets[ntargets], mp, MAX_PATH - 1);
         targets[ntargets][MAX_PATH - 1] = L'\0';
         ntargets++;
         dir_of(mp, td, MAX_PATH);
         sd = _wcsicmp(td, fwd_dir) == 0;
         same_dir = same_dir && sd;
         to_u8(mp, mp8, (int)sizeof mp8);
         printf("FWDCHECK-TARGET path=\"%s\" machine=0x%04X same_dir=%d\n", mp8, module_machine(m), sd);
      }
   }
   printf("FWDCHECK-SUMMARY names=%lu forwarded=%lu resolved=%lu failed=%lu targets=%d same_dir=%d\n",
          (unsigned long)ed->NumberOfNames, (unsigned long)forwarded, (unsigned long)resolved,
          (unsigned long)failed, ntargets, same_dir);
   if (want_shim) {
      printf("FWDCHECK-SHIM forwarded=%lu resolved_in_self=%d\n", (unsigned long)forwarded, all_self);
   }
   int pass = failed == 0 && resolved == ed->NumberOfNames && ntargets > 0 && same_dir;
   if (want_shim && (forwarded != 0 || !all_self)) {
      pass = 0; /* 有转发项，或有名字解析到别的模块：不是垫片 */
   }
   printf("RESULT %s\n", pass ? "pass" : "fail");
   return pass ? 0 : 1;
}

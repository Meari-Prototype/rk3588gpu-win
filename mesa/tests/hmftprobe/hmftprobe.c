/*
 * gpu-win/mesa/tests/hmftprobe/hmftprobe.c：硬件视频编码 MFT 的枚举探针。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-HMFT
 *
 * 用途：查证没有优先级（merit）证书的硬件 MFT 能否被 Media Foundation 枚举与激活。规则与
 * 结论见 docs/video/encode/hmft/platform.md，用法与验证记录见同目录 testing.md。
 *
 * 子命令：
 *   list [-activate]
 *     不写注册表，电脑与开发板都可运行。类别都是 MFT_CATEGORY_VIDEO_ENCODER，输入输出类型
 *     不限。MFTEnumEx 依次用五组标志（HARDWARE 0x4，加 SORTANDFILTER 0x44，加三种本地策略
 *     0xC4、0x144、0x244）；再用 DXGI 列出全部适配器，对每个适配器以 MFTEnum2 带
 *     MFT_ENUM_ADAPTER_LUID 用 0x4、0x44 各枚举一次。每个结果一行，每次枚举之后一行汇总。
 *     -activate 对每个结果调用 ActivateObject；成功时再读 MFGetMFTMerit 与对象属性仓里的
 *     MF_TRANSFORM_ASYNC、MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE，最后 ShutdownObject。不设
 *     MF_TRANSFORM_ASYNC_UNLOCK，不调用其它 IMFTransform 方法，因此不会开始编码。
 *   chromium [-codec h264|hevc]
 *     不写注册表，只读。照 Chromium 取硬件编码器的两步：每个 DXGI 适配器一次 MFTEnum2（0x44，输入 NV12，
 *     输出所编码的格式），按适配器次序接起来的第一个就是 Chromium 选的；再激活它、不解锁也不给设备管理器，
 *     以 Chromium 查编码能力的输出类型调 SetOutputType。每个结果一行，末行
 *     RESULT: chromium codec=<编码> encoders=<n> first=ours|other|none profiles=ok|fail|activate-fail|-。
 *     做法与依据见 CmdChromium 前的说明。
 *   register <hmfttest.dll 的完整路径> [-vendor <字符串>]
 *   unregister
 *     要管理员，只在开发板上运行。register 写 HKLM\SOFTWARE\Classes\CLSID\{测试 CLSID}\
 *     InprocServer32（缺省值为 DLL 路径，ThreadingModel = Both），再以系统范围的 MFTRegister
 *     注册测试 MFT；unregister 删除这两项。注册的类别、标志、四个属性与输入输出类型照 mesa
 *     上游 Media Foundation 前端的 RegisterMFT（src/gallium/targets/mediafoundation/
 *     dllmain.cpp，H.264 一种），只有 CLSID 与友好名不同；-vendor 只替换厂商号一项。
 *   selftest <hmfttest.dll 的路径>
 *     电脑上自测，不写注册表：载入测试 DLL，取它的类工厂，用 MFTRegisterLocal 只在本进程内
 *     注册（标志与 register 相同），枚举、激活并核对属性，再 MFTUnregisterLocal 并确认它不再
 *     出现。本地注册的 MFT 只在枚举标志含 MFT_ENUM_FLAG_ASYNCMFT 时出现（见 CmdSelftest 前的
 *     说明），所以激活用的枚举加异步标志。
 *   inf
 *     把两个硬件编码 MFT 的注册片段写到标准输出（ASCII、行尾 \n）：[Hmft_Device_AddReg] 写
 *     HKR 的变换键、类别键与 64 位 COM 类，[Hmft_WowDevice_AddReg] 只写 32 位 COM 类，
 *     [Hmft_Global_AddReg] 写 HKCR 一组（备用，驱动包不引用）。不写注册表。片段由驱动包的生成
 *     步骤选用，入库的片段用本命令生成，infcheck 核对两者一致。
 *   infcheck <注册片段文件的路径>
 *     电脑上核对，不写注册表：重新生成片段并与文件逐字节比较；核对属性仓的大小、开头字节、
 *     往返序列化，三种输入类型与两种输出类型的字节，片段里的标志行与 InprocServer32 行，
 *     32 位节只写 COM 类且指向 x86 实体；再从本机的硬件编码器注册里取一个真实属性仓做同样的
 *     往返核对。
 *
 * 输出全部是英文（经 ssh 传回时中文会成为乱码）。不开窗口，不绘制任何内容。
 */
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <codecapi.h>
#include <dxgi.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <wchar.h>
#include "hmftreg.h"

/* 测试 CLSID {6F4FCA6B-708A-4957-B07B-B3C4C3ED3070}，与 hmfttest.c 的 HMFT_TEST_CLSID 相同。 */
DEFINE_GUID(HMFT_TEST_CLSID, 0x6f4fca6b, 0x708a, 0x4957, 0xb0, 0x7b, 0xb3, 0xc4, 0xc3, 0xed, 0x30, 0x70);
#define HMFT_TEST_CLSID_STR L"{6F4FCA6B-708A-4957-B07B-B3C4C3ED3070}"

/* 友好名，与 hmfttest.c 相同；上游前端把友好名同时用作 URL 属性的值，这里照做。 */
static const WCHAR HmftTestName[] = L"gpu-win HMFT Test Encoder";
/* 上游 RegisterMFT 写的厂商号。 */
static const WCHAR HmftDefaultVendor[] = HMFT_UPSTREAM_VENDOR_ID;
/* 上游 RegisterMFT 的标志：异步加硬件。 */
#define HMFT_REG_FLAGS (MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_HARDWARE)

/* 上游 H.264 前端的输入输出类型表（frontends/mediafoundation/hmft_entrypoints.cpp 的
 * rgInputInfo 与 rgOutputInfo）。 */
static MFT_REGISTER_TYPE_INFO HmftInputTypes[3];
static MFT_REGISTER_TYPE_INFO HmftOutputType;

static void HmftInitTypes(void)
{
  HmftInputTypes[0].guidMajorType = MFMediaType_Video;
  HmftInputTypes[0].guidSubtype = MFVideoFormat_NV12;
  HmftInputTypes[1].guidMajorType = MFMediaType_Video;
  HmftInputTypes[1].guidSubtype = MFVideoFormat_P010;
  HmftInputTypes[2].guidMajorType = MFMediaType_Video;
  HmftInputTypes[2].guidSubtype = MFVideoFormat_AYUV;
  HmftOutputType.guidMajorType = MFMediaType_Video;
  HmftOutputType.guidSubtype = MFVideoFormat_H264;
}

/* list 的五组 MFTEnumEx 标志。 */
static const UINT32 EnumExFlags[] = {
  MFT_ENUM_FLAG_HARDWARE,
  MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER,
  MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER_APPROVED_ONLY,
  MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER_WEB_ONLY,
  MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER_WEB_ONLY_EDGEMODE,
};
/* 按适配器枚举（MFTEnum2）只用前两组。 */
static const UINT32 Enum2Flags[] = {
  MFT_ENUM_FLAG_HARDWARE,
  MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER,
};

static int g_Enumerations;
static int g_MftLines;

/* 宽字符串按 UTF-8 写到 buf；s 为 NULL 时写 "-"。 */
static const char *U8(const WCHAR *s, char *buf, int cb)
{
  if (!s) return "-";
  if (!WideCharToMultiByte(CP_UTF8, 0, s, -1, buf, cb, NULL, NULL)) strcpy(buf, "?");
  return buf;
}

static const char *GuidStr(const GUID *g, char *buf, int cb)
{
  WCHAR w[40];
  if (!StringFromGUID2(g, w, 40)) return "?";
  return U8(w, buf, cb);
}

static void LuidStr(const LUID *l, char *buf, size_t cb)
{
  snprintf(buf, cb, "%08lX:%08lX", (unsigned long)l->HighPart, (unsigned long)l->LowPart);
}

/* 读一个字符串属性；没有时返回 NULL。调用者 CoTaskMemFree。 */
static WCHAR *GetStr(IMFAttributes *a, REFGUID key)
{
  WCHAR *s = NULL;
  UINT32 len = 0;
  if (FAILED(IMFAttributes_GetAllocatedString(a, key, &s, &len))) return NULL;
  return s;
}

/* 读一个 UINT32 属性写成十进制；没有时写 "absent"。hex 为真时写成 0x 十六进制。 */
static const char *U32Str(IMFAttributes *a, REFGUID key, BOOL hex, char *buf, size_t cb)
{
  UINT32 v = 0;
  if (FAILED(IMFAttributes_GetUINT32(a, key, &v))) return "absent";
  snprintf(buf, cb, hex ? "0x%X" : "%u", v);
  return buf;
}

/* 对一个激活对象做 ActivateObject、MFGetMFTMerit 与属性读数，最后 ShutdownObject。 */
static void ActivateOne(IMFActivate *act, const GUID *clsid, BOOL haveClsid, const WCHAR *url)
{
  IMFTransform *mft = NULL;
  IMFAttributes *attrs = NULL;
  DWORD merit = 0;
  HRESULT hrMerit = E_FAIL;
  char a1[16], a2[16], lb[32] = "absent";
  const char *async = "-", *dyn = "-";
  LUID luid;
  UINT32 luidSize = 0;
  HRESULT hr = IMFActivate_ActivateObject(act, &IID_IMFTransform, (void **)&mft);
  if (FAILED(hr) || !mft) {
    printf("  activate hr=0x%08lX\n", (unsigned long)hr);
    IMFActivate_ShutdownObject(act);
    return;
  }
  /* Chromium 在激活之后从激活对象读 MFT_ENUM_ADAPTER_LUID，与自己的适配器比较；这里同样在激活之后读。 */
  if (SUCCEEDED(IMFActivate_GetBlob(act, &MFT_ENUM_ADAPTER_LUID, (UINT8 *)&luid, sizeof(luid), &luidSize)) &&
      luidSize == sizeof(luid))
    LuidStr(&luid, lb, sizeof(lb));
  /* MFGetMFTMerit 的校验数据取 CLSID；激活对象上没有 CLSID 时取硬件 URL（符号链接）字符串。 */
  if (haveClsid) {
    hrMerit = MFGetMFTMerit((IUnknown *)mft, sizeof(GUID), (const BYTE *)clsid, &merit);
  } else if (url) {
    hrMerit = MFGetMFTMerit((IUnknown *)mft, (UINT32)((wcslen(url) + 1) * sizeof(WCHAR)), (const BYTE *)url, &merit);
  }
  if (SUCCEEDED(IMFTransform_GetAttributes(mft, &attrs)) && attrs) {
    async = U32Str(attrs, &MF_TRANSFORM_ASYNC, FALSE, a1, sizeof(a1));
    dyn = U32Str(attrs, &MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE, FALSE, a2, sizeof(a2));
    IMFAttributes_Release(attrs);
  }
  if (SUCCEEDED(hrMerit)) {
    printf("  activate hr=0x%08lX merit_hr=0x%08lX merit=%lu async=%s dynfmt=%s luid_after=%s\n", (unsigned long)hr,
           (unsigned long)hrMerit, (unsigned long)merit, async, dyn, lb);
  } else {
    printf("  activate hr=0x%08lX merit_hr=0x%08lX merit=- async=%s dynfmt=%s luid_after=%s\n", (unsigned long)hr,
           (unsigned long)hrMerit, async, dyn, lb);
  }
  IMFTransform_Release(mft);
  IMFActivate_ShutdownObject(act);
}

/* 打印一个结果行。返回值：该结果是否为测试 MFT。系统范围注册的测试 MFT 按 CLSID 或友好名认。
 * localFlags 不为 0 时另认本进程注册的测试 MFT：MFTRegisterLocal 生成的激活对象上没有友好名与
 * CLSID（电脑上实测），只有 MF_TRANSFORM_FLAGS_Attribute（值为注册时的标志），所以按"没有 CLSID
 * 且标志等于 localFlags"认；selftest 激活之后再用 URL 属性确认。 */
static BOOL PrintOne(const char *fn, UINT32 flags, const char *adapter, UINT32 idx, IMFActivate *act, BOOL activate,
                     UINT32 localFlags)
{
  IMFAttributes *a = (IMFAttributes *)act;
  WCHAR *name = GetStr(a, &MFT_FRIENDLY_NAME_Attribute);
  WCHAR *vendor = GetStr(a, &MFT_ENUM_HARDWARE_VENDOR_ID_Attribute);
  WCHAR *url = GetStr(a, &MFT_ENUM_HARDWARE_URL_Attribute);
  GUID clsid;
  BOOL haveClsid = SUCCEEDED(IMFAttributes_GetGUID(a, &MFT_TRANSFORM_CLSID_Attribute, &clsid));
  LUID luid;
  UINT32 luidSize = 0;
  BOOL haveLuid = SUCCEEDED(IMFAttributes_GetBlob(a, &MFT_ENUM_ADAPTER_LUID, (UINT8 *)&luid, sizeof(luid), &luidSize)) &&
                  luidSize == sizeof(luid);
  char nb[256], cb[64], vb[128], ub[512], mb[16], lb[32], fb[16];
  UINT32 tflags = 0;
  BOOL isTest = (haveClsid && IsEqualGUID(&clsid, &HMFT_TEST_CLSID)) || (name && wcscmp(name, HmftTestName) == 0);
  if (localFlags && !haveClsid && SUCCEEDED(IMFAttributes_GetUINT32(a, &MF_TRANSFORM_FLAGS_Attribute, &tflags)) &&
      tflags == localFlags)
    isTest = TRUE;
  if (haveLuid) LuidStr(&luid, lb, sizeof(lb));
  printf("%s flags=0x%X adapter=%s idx=%u name=\"%s\" clsid=%s vendor=%s url=\"%s\" merit=%s luid=%s tflags=%s%s\n", fn,
         flags, adapter, idx, U8(name, nb, sizeof(nb)), haveClsid ? GuidStr(&clsid, cb, sizeof(cb)) : "-",
         U8(vendor, vb, sizeof(vb)), U8(url, ub, sizeof(ub)), U32Str(a, &MFT_CODEC_MERIT_Attribute, FALSE, mb, sizeof(mb)),
         haveLuid ? lb : "absent", U32Str(a, &MF_TRANSFORM_FLAGS_Attribute, TRUE, fb, sizeof(fb)), isTest ? " TEST" : "");
  g_MftLines++;
  if (activate) ActivateOne(act, &clsid, haveClsid, url);
  CoTaskMemFree(name);
  CoTaskMemFree(vendor);
  CoTaskMemFree(url);
  return isTest;
}

/* 一次枚举：luid 为 NULL 时用 MFTEnumEx，否则用 MFTEnum2 带 MFT_ENUM_ADAPTER_LUID。
 * 返回测试 MFT 在结果里的序号，不在时返回 -1。 */
static int RunEnum(UINT32 flags, const LUID *luid, BOOL activate)
{
  IMFActivate **acts = NULL;
  UINT32 n = 0, i;
  int testIdx = -1;
  char adapter[32] = "-";
  const char *fn = luid ? "MFTEnum2" : "MFTEnumEx";
  HRESULT hr;
  if (luid) {
    IMFAttributes *attrs = NULL;
    LuidStr(luid, adapter, sizeof(adapter));
    hr = MFCreateAttributes(&attrs, 1);
    if (SUCCEEDED(hr)) hr = IMFAttributes_SetBlob(attrs, &MFT_ENUM_ADAPTER_LUID, (const UINT8 *)luid, sizeof(*luid));
    if (SUCCEEDED(hr)) hr = MFTEnum2(MFT_CATEGORY_VIDEO_ENCODER, flags, NULL, NULL, attrs, &acts, &n);
    if (attrs) IMFAttributes_Release(attrs);
  } else {
    hr = MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, flags, NULL, NULL, &acts, &n);
  }
  g_Enumerations++;
  if (SUCCEEDED(hr)) {
    for (i = 0; i < n; i++) {
      if (PrintOne(fn, flags, adapter, i, acts[i], activate, 0) && testIdx < 0) testIdx = (int)i;
      IMFActivate_Release(acts[i]);
    }
    CoTaskMemFree(acts);
  } else {
    n = 0;
  }
  printf("SUMMARY %s flags=0x%X adapter=%s count=%u hr=0x%08lX\n", fn, flags, adapter, n, (unsigned long)hr);
  return testIdx;
}

static int CmdList(BOOL activate)
{
  IDXGIFactory1 *factory = NULL;
  IDXGIAdapter1 *ad = NULL;
  LUID luids[16];
  UINT nAd = 0, i, k;
  HRESULT hr;
  for (k = 0; k < ARRAYSIZE(EnumExFlags); k++) RunEnum(EnumExFlags[k], NULL, activate);
  hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
  if (FAILED(hr)) {
    printf("ADAPTERS CreateDXGIFactory1 hr=0x%08lX\n", (unsigned long)hr);
  } else {
    while (nAd < ARRAYSIZE(luids) && IDXGIFactory1_EnumAdapters1(factory, nAd, &ad) == S_OK) {
      DXGI_ADAPTER_DESC1 d;
      char lb[32], db[256];
      if (SUCCEEDED(IDXGIAdapter1_GetDesc1(ad, &d))) {
        luids[nAd] = d.AdapterLuid;
        LuidStr(&d.AdapterLuid, lb, sizeof(lb));
        printf("ADAPTER index=%u luid=%s vendor=0x%04X device=0x%04X flags=0x%X desc=\"%s\"\n", nAd, lb, d.VendorId,
               d.DeviceId, d.Flags, U8(d.Description, db, sizeof(db)));
      }
      IDXGIAdapter1_Release(ad);
      nAd++;
    }
    IDXGIFactory1_Release(factory);
  }
  for (i = 0; i < nAd; i++) {
    for (k = 0; k < ARRAYSIZE(Enum2Flags); k++) RunEnum(Enum2Flags[k], &luids[i], activate);
  }
  printf("RESULT: %d enumeration(s), %d MFT line(s)\n", g_Enumerations, g_MftLines);
  return 0;
}

static void Step(const char *name, HRESULT hr)
{
  if (SUCCEEDED(hr)) printf("step %s: ok\n", name);
  else printf("step %s: FAIL hr=0x%08lX\n", name, (unsigned long)hr);
}

/* 删除 HKLM\SOFTWARE\Classes\CLSID\{测试 CLSID}；不存在时回 S_FALSE。 */
static HRESULT DeleteClassKey(void)
{
  LSTATUS st = RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes\\CLSID\\" HMFT_TEST_CLSID_STR);
  if (st == ERROR_FILE_NOT_FOUND) return S_FALSE;
  return HRESULT_FROM_WIN32(st);
}

/* 绝对路径：盘符加冒号加反斜杠，或 UNC（两个反斜杠开头）。COM 按 InprocServer32 的值载入 DLL，
 * 相对路径会按调用进程的当前目录解析，所以只收绝对路径。 */
static BOOL IsAbsolutePath(const WCHAR *p)
{
  if (((p[0] >= L'A' && p[0] <= L'Z') || (p[0] >= L'a' && p[0] <= L'z')) && p[1] == L':' && p[2] == L'\\') return TRUE;
  return p[0] == L'\\' && p[1] == L'\\';
}

static int CmdRegister(const WCHAR *dllPath, const WCHAR *vendor)
{
  HKEY key = NULL;
  IMFAttributes *attrs = NULL;
  DWORD fa = GetFileAttributesW(dllPath);
  HRESULT hr;
  static const WCHAR both[] = L"Both";
  if (fa == INVALID_FILE_ATTRIBUTES || (fa & FILE_ATTRIBUTE_DIRECTORY) || !IsAbsolutePath(dllPath)) {
    printf("step check-path: FAIL (not an absolute path to an existing file)\n");
    printf("RESULT: register failed\n");
    return 1;
  }
  Step("check-path", S_OK);
  hr = HRESULT_FROM_WIN32(RegCreateKeyExW(HKEY_LOCAL_MACHINE,
                                          L"SOFTWARE\\Classes\\CLSID\\" HMFT_TEST_CLSID_STR L"\\InprocServer32", 0,
                                          NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &key, NULL));
  Step("create-InprocServer32", hr);
  if (SUCCEEDED(hr)) {
    hr = HRESULT_FROM_WIN32(RegSetValueExW(key, NULL, 0, REG_SZ, (const BYTE *)dllPath,
                                           (DWORD)((wcslen(dllPath) + 1) * sizeof(WCHAR))));
    Step("set-InprocServer32-default", hr);
  }
  if (SUCCEEDED(hr)) {
    hr = HRESULT_FROM_WIN32(RegSetValueExW(key, L"ThreadingModel", 0, REG_SZ, (const BYTE *)both, sizeof(both)));
    Step("set-ThreadingModel", hr);
  }
  if (key) RegCloseKey(key);
  /* 四个属性与上游 RegisterMFT 相同：厂商号、URL（取友好名）、D3D11 与 D3D12 两个 AWARE；不设优先级。 */
  if (SUCCEEDED(hr)) {
    hr = MFCreateAttributes(&attrs, 4);
    if (SUCCEEDED(hr)) hr = IMFAttributes_SetString(attrs, &MFT_ENUM_HARDWARE_VENDOR_ID_Attribute, vendor);
    if (SUCCEEDED(hr)) hr = IMFAttributes_SetString(attrs, &MFT_ENUM_HARDWARE_URL_Attribute, HmftTestName);
    if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(attrs, &MF_SA_D3D11_AWARE, TRUE);
    if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(attrs, &HmftSaD3d12Aware, TRUE);
    Step("build-attributes", hr);
  }
  if (SUCCEEDED(hr)) {
    char vb[128];
    printf("register flags=0x%X vendor=%s inputs=NV12,P010,AYUV output=H264\n", HMFT_REG_FLAGS, U8(vendor, vb, sizeof(vb)));
    hr = MFTRegister(HMFT_TEST_CLSID, MFT_CATEGORY_VIDEO_ENCODER, (LPWSTR)HmftTestName, HMFT_REG_FLAGS,
                     ARRAYSIZE(HmftInputTypes), HmftInputTypes, 1, &HmftOutputType, attrs);
    Step("MFTRegister", hr);
  }
  if (attrs) IMFAttributes_Release(attrs);
  if (FAILED(hr)) {
    /* 与上游 DllRegisterServer 相同：任一步失败时撤回已写的两项。 */
    Step("rollback-MFTUnregister", MFTUnregister(HMFT_TEST_CLSID));
    Step("rollback-delete-CLSID", DeleteClassKey());
    printf("RESULT: register failed\n");
    return 1;
  }
  printf("RESULT: registered\n");
  return 0;
}

/* 删除类别键 HKLM\SOFTWARE\Classes\MediaFoundation\Transforms\Categories\<编码器类别>\<测试 CLSID>。
 * 开发板实测：MFTUnregister 删除变换键，但留下这个类别键。不存在时返回 S_FALSE。 */
static HRESULT DeleteCategoryKey(void)
{
  LSTATUS st = RegDeleteTreeW(HKEY_LOCAL_MACHINE,
                              L"SOFTWARE\\Classes\\MediaFoundation\\Transforms\\Categories\\"
                              L"f79eac7d-e545-4387-bdee-d647d7bde42a\\6f4fca6b-708a-4957-b07b-b3c4c3ed3070");
  if (st == ERROR_FILE_NOT_FOUND) return S_FALSE;
  return HRESULT_FROM_WIN32(st);
}

static int CmdUnregister(void)
{
  HRESULT hr1 = MFTUnregister(HMFT_TEST_CLSID);
  HRESULT hr2, hr3;
  Step("MFTUnregister", hr1);
  hr2 = DeleteClassKey();
  if (hr2 == S_FALSE) printf("step delete-CLSID: ok (absent)\n");
  else Step("delete-CLSID", hr2);
  hr3 = DeleteCategoryKey();
  if (hr3 == S_FALSE) printf("step delete-category: ok (absent)\n");
  else Step("delete-category", hr3);
  if (FAILED(hr1) || FAILED(hr2) || FAILED(hr3)) {
    printf("RESULT: unregister failed\n");
    return 1;
  }
  printf("RESULT: unregistered\n");
  return 0;
}

/* ---- selftest ---------------------------------------------------------------------------------------------------- */

static int g_Checks;
static char g_FirstFail[160];

static void ResetChecks(void)
{
  g_Checks = 0;
  g_FirstFail[0] = 0;
}

static void Check(const char *name, BOOL ok, const char *detail)
{
  g_Checks++;
  printf("check %s: %s%s%s\n", name, ok ? "ok" : "FAIL", detail[0] ? " " : "", detail);
  if (!ok && !g_FirstFail[0]) snprintf(g_FirstFail, sizeof(g_FirstFail), "%s %s", name, detail);
}

/* selftest 的一次枚举：返回测试 MFT 的激活对象（AddRef 过），不在列时返回 NULL。 */
static IMFActivate *SelftestEnum(UINT32 flags, UINT32 localFlags, int *pos, UINT32 *count, HRESULT *phr)
{
  IMFActivate **acts = NULL, *found = NULL;
  UINT32 n = 0, i;
  *pos = -1;
  *phr = MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, flags, NULL, NULL, &acts, &n);
  g_Enumerations++;
  if (FAILED(*phr)) n = 0;
  for (i = 0; i < n; i++) {
    if (PrintOne("MFTEnumEx", flags, "-", i, acts[i], FALSE, localFlags) && !found) {
      found = acts[i];
      IMFActivate_AddRef(found);
      *pos = (int)i;
    }
    IMFActivate_Release(acts[i]);
  }
  CoTaskMemFree(acts);
  *count = n;
  printf("SUMMARY MFTEnumEx flags=0x%X adapter=- count=%u hr=0x%08lX\n", flags, n, (unsigned long)*phr);
  return found;
}

typedef HRESULT(STDAPICALLTYPE *PFN_GETCLASSOBJECT)(REFCLSID, REFIID, void **);
typedef HRESULT(STDAPICALLTYPE *PFN_CANUNLOAD)(void);

/* selftest 的两组枚举标志。
 * hwFlags（本地 + 硬件 + 排序）：ne-mfapi-_mft_enum_flag 写 MFT_ENUM_FLAG_LOCALMFT "does not apply to
 * hardware transforms"；电脑上实测，以异步加硬件本地注册的 MFT 在这一组里不出现，以只有硬件本地注册的
 * MFT 在任何一组里都不出现。本组核对"不在列"，把这条规则固定下来。
 * asyncFlags（再加异步）：本地注册的测试 MFT 在这一组里出现，排在第一位（排序时本地 MFT 在前）；
 * 激活与属性的核对都用这一组。系统范围注册的结果由开发板上的 list 给出，与本地注册无关。 */
static int CmdSelftest(const WCHAR *dllPath)
{
  const UINT32 hwFlags = MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER;
  const UINT32 enumFlags = hwFlags | MFT_ENUM_FLAG_ASYNCMFT;
  HMODULE mod = LoadLibraryW(dllPath);
  PFN_GETCLASSOBJECT getCo = NULL;
  PFN_CANUNLOAD canUnload = NULL;
  IClassFactory *cf = NULL;
  IMFActivate *act = NULL;
  IMFTransform *mft = NULL;
  IMFAttributes *attrs = NULL;
  UINT32 regFlags = HMFT_REG_FLAGS, count = 0, v = 0;
  int pos = -1;
  HRESULT hr;
  char d[160];

  snprintf(d, sizeof(d), "gle=%lu", mod ? 0ul : (unsigned long)GetLastError());
  Check("LoadLibrary", mod != NULL, mod ? "" : d);
  if (!mod) goto done;
  getCo = (PFN_GETCLASSOBJECT)(void *)GetProcAddress(mod, "DllGetClassObject");
  canUnload = (PFN_CANUNLOAD)(void *)GetProcAddress(mod, "DllCanUnloadNow");
  Check("exports", getCo && canUnload, getCo && canUnload ? "" : "(DllGetClassObject or DllCanUnloadNow missing)");
  if (!getCo || !canUnload) goto done;
  hr = getCo(&HMFT_TEST_CLSID, &IID_IClassFactory, (void **)&cf);
  snprintf(d, sizeof(d), "hr=0x%08lX", (unsigned long)hr);
  Check("DllGetClassObject", SUCCEEDED(hr) && cf, d);
  if (!cf) goto done;

  /* 先按上游的标志（异步加硬件）本地注册；被拒时去掉硬件标志再试一次，两次的 hr 都打印。 */
  hr = MFTRegisterLocal(cf, &MFT_CATEGORY_VIDEO_ENCODER, HmftTestName, regFlags, ARRAYSIZE(HmftInputTypes),
                        HmftInputTypes, 1, &HmftOutputType);
  printf("selftest MFTRegisterLocal flags=0x%X hr=0x%08lX\n", regFlags, (unsigned long)hr);
  if (FAILED(hr)) {
    regFlags = MFT_ENUM_FLAG_ASYNCMFT;
    hr = MFTRegisterLocal(cf, &MFT_CATEGORY_VIDEO_ENCODER, HmftTestName, regFlags, ARRAYSIZE(HmftInputTypes),
                          HmftInputTypes, 1, &HmftOutputType);
    printf("selftest MFTRegisterLocal flags=0x%X hr=0x%08lX (retry without HARDWARE)\n", regFlags, (unsigned long)hr);
  }
  snprintf(d, sizeof(d), "flags=0x%X hr=0x%08lX", regFlags, (unsigned long)hr);
  Check("MFTRegisterLocal", SUCCEEDED(hr), d);
  if (FAILED(hr)) goto done;

  act = SelftestEnum(hwFlags, regFlags, &pos, &count, &hr);
  snprintf(d, sizeof(d), "flags=0x%X hr=0x%08lX count=%u position=%d", hwFlags, (unsigned long)hr, count, pos);
  Check("local-not-listed-without-ASYNCMFT", SUCCEEDED(hr) && act == NULL, d);
  if (act) IMFActivate_Release(act);
  act = SelftestEnum(enumFlags, regFlags, &pos, &count, &hr);
  snprintf(d, sizeof(d), "flags=0x%X hr=0x%08lX count=%u", enumFlags, (unsigned long)hr, count);
  Check("enumerate", SUCCEEDED(hr), d);
  snprintf(d, sizeof(d), "position=%d of %u", pos, count);
  Check("listed-first", act != NULL && pos == 0, d);
  if (act) {
    DWORD merit = 0;
    WCHAR *url = NULL;
    UINT32 len = 0;
    hr = IMFActivate_ActivateObject(act, &IID_IMFTransform, (void **)&mft);
    snprintf(d, sizeof(d), "hr=0x%08lX", (unsigned long)hr);
    Check("ActivateObject", SUCCEEDED(hr) && mft, d);
    if (mft) {
      hr = IMFTransform_GetAttributes(mft, &attrs);
      snprintf(d, sizeof(d), "hr=0x%08lX", (unsigned long)hr);
      Check("GetAttributes", SUCCEEDED(hr) && attrs, d);
      if (attrs) {
        v = 0;
        hr = IMFAttributes_GetUINT32(attrs, &MF_TRANSFORM_ASYNC, &v);
        snprintf(d, sizeof(d), "hr=0x%08lX value=%u", (unsigned long)hr, v);
        Check("MF_TRANSFORM_ASYNC", SUCCEEDED(hr) && v == 1, d);
        hr = IMFAttributes_GetAllocatedString(attrs, &MFT_ENUM_HARDWARE_URL_Attribute, &url, &len);
        snprintf(d, sizeof(d), "hr=0x%08lX", (unsigned long)hr);
        Check("MFT_ENUM_HARDWARE_URL_Attribute", SUCCEEDED(hr) && url && wcscmp(url, HmftTestName) == 0, d);
        CoTaskMemFree(url);
        v = 0;
        hr = IMFAttributes_GetUINT32(attrs, &MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE, &v);
        snprintf(d, sizeof(d), "hr=0x%08lX value=%u", (unsigned long)hr, v);
        Check("MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE", SUCCEEDED(hr) && v == 1, d);
        IMFAttributes_Release(attrs);
      }
      /* 测试 MFT 没有 OPM 证书，MFGetMFTMerit 应失败；失败即本项通过，hr 原样记下。 */
      hr = MFGetMFTMerit((IUnknown *)mft, sizeof(GUID), (const BYTE *)&HMFT_TEST_CLSID, &merit);
      snprintf(d, sizeof(d), "hr=0x%08lX (expected failure)", (unsigned long)hr);
      Check("MFGetMFTMerit", FAILED(hr), d);
      IMFTransform_Release(mft);
    }
    /* 只记录，不判定：本地注册的激活对象对不实现 IMFShutdown 的测试 MFT 回 E_NOTIMPL（电脑上实测），
     * 这个返回值不来自测试 MFT 的任何方法。对象已在上面放掉，DllCanUnloadNow 一项核对它已销毁。 */
    hr = IMFActivate_ShutdownObject(act);
    printf("info ShutdownObject hr=0x%08lX\n", (unsigned long)hr);
    IMFActivate_Release(act);
    act = NULL;
  }

  hr = MFTUnregisterLocal(cf);
  snprintf(d, sizeof(d), "hr=0x%08lX", (unsigned long)hr);
  Check("MFTUnregisterLocal", SUCCEEDED(hr), d);
  act = SelftestEnum(enumFlags, regFlags, &pos, &count, &hr);
  snprintf(d, sizeof(d), "hr=0x%08lX count=%u", (unsigned long)hr, count);
  Check("not-listed-after-unregister", SUCCEEDED(hr) && act == NULL, d);
  if (act) IMFActivate_Release(act);
  IClassFactory_Release(cf);
  cf = NULL;
  /* 全部对象放掉之后 DLL 应可卸载，用来核对对象的引用计数。 */
  hr = canUnload();
  snprintf(d, sizeof(d), "hr=0x%08lX", (unsigned long)hr);
  Check("DllCanUnloadNow", hr == S_OK, d);

done:
  if (cf) IClassFactory_Release(cf);
  if (mod) FreeLibrary(mod);
  if (g_FirstFail[0]) {
    printf("hmftprobe selftest: FAIL (%s)\n", g_FirstFail);
    return 1;
  }
  printf("hmftprobe selftest: PASS (%d checks)\n", g_Checks);
  return 0;
}

/* ---- inf 与 infcheck：注册片段的生成与核对 ------------------------------------------------------ */

/* 片段的三节：HKR 一组的变换键、类别键与 64 位 COM 类写在 GPU 适配器的软件键下，两节里的 32 位
 * 一节只写 32 位 COM 类，HKCR 一组写在全局（备用）。驱动包的生成步骤按配置选用节。键值与位置见
 * docs/video/encode/registration/。 */
static const char InfSectionDevice[] = "[Hmft_Device_AddReg]";
static const char InfSectionWowDevice[] = "[Hmft_WowDevice_AddReg]";
static const char InfSectionGlobal[] = "[Hmft_Global_AddReg]";

/* 属性仓序列化的开头：'A'、'F'、'M'、'I' 加项数（UINT32）。 */
static const UINT8 InfBlobMagic[4] = {0x41, 0x46, 0x4D, 0x49};

/* 三种输入类型与两种输出类型的期望字节：主类型 GUID 加子类型 GUID，按内存次序。
 * 视频主类型 16 字节与 Intel 显卡 INF 的 InputTypes 开头逐字节相同
 * [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1828]。 */
static const UINT8 InfExpectedInputTypes[96] = {
  0x76, 0x69, 0x64, 0x73, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
  0x4E, 0x56, 0x31, 0x32, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
  0x76, 0x69, 0x64, 0x73, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
  0x50, 0x30, 0x31, 0x30, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
  0x76, 0x69, 0x64, 0x73, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
  0x41, 0x59, 0x55, 0x56, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
};
static const UINT8 InfExpectedOutputTypes[HMFT_CODEC_COUNT][32] = {
  {0x76, 0x69, 0x64, 0x73, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
   0x48, 0x32, 0x36, 0x34, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71},
  {0x76, 0x69, 0x64, 0x73, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
   0x48, 0x45, 0x56, 0x43, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71},
};

/* 可增长的文本缓冲；片段约 4 KiB。 */
typedef struct InfBuf {
  char *p;
  size_t len;
  size_t cap;
} InfBuf;

static BOOL InfReserve(InfBuf *b, size_t extra)
{
  size_t cap;
  char *np;
  if (b->len + extra + 1 <= b->cap) return TRUE;
  cap = b->cap ? b->cap : 4096;
  while (cap < b->len + extra + 1) cap *= 2;
  np = (char *)realloc(b->p, cap);
  if (!np) return FALSE;
  b->p = np;
  b->cap = cap;
  return TRUE;
}

static BOOL InfAppend(InfBuf *b, const char *s)
{
  size_t n = strlen(s);
  if (!InfReserve(b, n)) return FALSE;
  memcpy(b->p + b->len, s, n + 1);
  b->len += n;
  return TRUE;
}

static BOOL InfAppendf(InfBuf *b, const char *fmt, ...)
{
  va_list ap, ap2;
  int n;
  va_start(ap, fmt);
  va_copy(ap2, ap);
  n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (n < 0 || !InfReserve(b, (size_t)n)) {
    va_end(ap2);
    return FALSE;
  }
  vsnprintf(b->p + b->len, (size_t)n + 1, fmt, ap2);
  va_end(ap2);
  b->len += (size_t)n;
  return TRUE;
}

/* 二进制值写成逗号分隔的两位大写十六进制，照 Intel 显卡 INF 的写法。 */
static BOOL InfAppendBytes(InfBuf *b, const UINT8 *bytes, UINT32 count)
{
  UINT32 i;
  for (i = 0; i < count; i++) {
    if (!InfAppendf(b, "%s%02X", i ? "," : "", bytes[i])) return FALSE;
  }
  return TRUE;
}

/* 友好名全是 ASCII；出现其他字符时返回 FALSE（片段必须是 ASCII）。 */
static BOOL InfAscii(const WCHAR *w, char *buf, size_t cb)
{
  size_t i;
  for (i = 0; w[i]; i++) {
    if (w[i] < 0x20 || w[i] > 0x7E || i + 1 >= cb) return FALSE;
    buf[i] = (char)w[i];
  }
  buf[i] = 0;
  return TRUE;
}

/* 片段生成的失败位置：stage 是出错的步骤（含编码与节的名称），hr 是该步骤的 HRESULT；
 * 拼行的失败一律记 E_OUTOFMEMORY。 */
typedef struct InfFail {
  char stage[64];
  HRESULT hr;
} InfFail;

/* 一种编码在一个节里的 AddReg 行。
 * COM 类键：HKR 节写 Classes\CLSID，HKCR 节写 CLSID。InprocServer32 的缺省值在 HKR 节是
 * REG_SZ（0x00000000），在 HKCR 节是 REG_EXPAND_SZ（0x00020000），照 Intel 与 NVIDIA 的显卡
 * INF。变换键与类别键里的 CLSID 小写、不带括号；COM 类键里的大写、带括号。失败时经 fail
 * 写出出错的步骤与 HRESULT。 */
static BOOL InfAppendCodec(InfBuf *b, const HmftCodec *codec, const char *prefix, InfFail *fail)
{
  char lower[40], upper[40], category[40], friendly[80], classKey[64];
  const BOOL device = (strcmp(prefix, "HKR") == 0);
  const UINT32 inprocFlags = device ? 0x00000000u : 0x00020000u;
  IMFAttributes *attrs = NULL;
  UINT8 *blob = NULL;
  UINT32 blobSize = 0;
  MFT_REGISTER_TYPE_INFO inputs[HMFT_INPUT_TYPE_COUNT], output;
  UINT8 inputBytes[HMFT_INPUT_TYPE_COUNT * sizeof(MFT_REGISTER_TYPE_INFO)];
  UINT8 outputBytes[sizeof(MFT_REGISTER_TYPE_INFO)];
  UINT32 inputLen, outputLen;
  HRESULT hr;
  BOOL ok = FALSE;

  fail->hr = E_OUTOFMEMORY;
  HmftClsidLower(&codec->clsid, lower, sizeof(lower));
  HmftClsidUpper(&codec->clsid, upper, sizeof(upper));
  HmftClsidLower(&MFT_CATEGORY_VIDEO_ENCODER, category, sizeof(category));
  if (!InfAscii(codec->friendly, friendly, sizeof(friendly))) {
    snprintf(fail->stage, sizeof(fail->stage), "%s %s friendly-name", codec->name, prefix);
    fail->hr = E_INVALIDARG;
    return FALSE;
  }
  snprintf(classKey, sizeof(classKey), "%sCLSID\\%s", device ? "Classes\\" : "", upper);

  HmftFillInputTypes(inputs);
  HmftFillOutputType(codec, &output);
  inputLen = HmftTypesBytes(inputs, HMFT_INPUT_TYPE_COUNT, inputBytes);
  outputLen = HmftTypesBytes(&output, 1, outputBytes);
  hr = HmftBuildAttributes(codec, &attrs);
  if (FAILED(hr)) {
    snprintf(fail->stage, sizeof(fail->stage), "%s %s build-attributes", codec->name, prefix);
    fail->hr = hr;
    goto done;
  }
  hr = HmftAttributesBlob(attrs, &blob, &blobSize);
  if (FAILED(hr)) {
    snprintf(fail->stage, sizeof(fail->stage), "%s %s attributes-blob", codec->name, prefix);
    fail->hr = hr;
    goto done;
  }

  /* 以下只拼接文本，失败只可能来自分配。 */
  snprintf(fail->stage, sizeof(fail->stage), "%s %s append-lines", codec->name, prefix);

  if (!InfAppendf(b, "%s,%s\\InprocServer32,,0x%08X,\"%%13%%\\%s\"\n", prefix, classKey, inprocFlags, codec->regName))
    goto done;
  if (!InfAppendf(b, "%s,%s\\InprocServer32,ThreadingModel,0x00000000,\"Both\"\n", prefix, classKey)) goto done;
  if (!InfAppendf(b, "%s,MediaFoundation\\Transforms\\%s,,0x00000000,\"%s\"\n", prefix, lower, friendly)) goto done;
  if (!InfAppendf(b, "%s,MediaFoundation\\Transforms\\%s,InputTypes,0x00000001,", prefix, lower)) goto done;
  if (!InfAppendBytes(b, inputBytes, inputLen)) goto done;
  if (!InfAppend(b, "\n")) goto done;
  if (!InfAppendf(b, "%s,MediaFoundation\\Transforms\\%s,OutputTypes,0x00000001,", prefix, lower)) goto done;
  if (!InfAppendBytes(b, outputBytes, outputLen)) goto done;
  if (!InfAppend(b, "\n")) goto done;
  if (!InfAppendf(b, "%s,MediaFoundation\\Transforms\\%s,Attributes,0x00000001,", prefix, lower)) goto done;
  if (!InfAppendBytes(b, blob, blobSize)) goto done;
  if (!InfAppend(b, "\n")) goto done;
  if (!InfAppendf(b, "%s,MediaFoundation\\Transforms\\%s,MFTFlags,0x00010001,0x%08X\n", prefix, lower,
                  HMFT_REGISTER_FLAGS))
    goto done;
  if (!InfAppendf(b, "%s,MediaFoundation\\Transforms\\Categories\\%s\\%s,,0x00000010\n", prefix, category, lower))
    goto done;
  ok = TRUE;

done:
  if (attrs) IMFAttributes_Release(attrs);
  CoTaskMemFree(blob);
  return ok;
}

/* 一种编码的 32 位 COM 类两行：InprocServer32 的缺省值（REG_SZ，指向纯 x86 实体）与
 * ThreadingModel。键在 Classes\WOW6432Node\CLSID 下。
 * 不写变换键与类别键：32 位进程枚举的是不分位数的 <A>\MediaFoundation\Transforms，与 64 位进程
 * 共用 [Hmft_Device_AddReg] 那一份；激活时在 <A>\Classes\WOW6432Node\CLSID 找 COM 类。
 * 理由与开发板读数见 docs/video/encode/mft-x86/design.md。 */
static BOOL InfAppendWowClass(InfBuf *b, const HmftCodec *codec, InfFail *fail)
{
  char upper[40], classKey[80];

  fail->hr = E_OUTOFMEMORY;
  HmftClsidUpper(&codec->clsid, upper, sizeof(upper));
  snprintf(classKey, sizeof(classKey), "Classes\\WOW6432Node\\CLSID\\%s", upper);
  snprintf(fail->stage, sizeof(fail->stage), "%s wow-device append-lines", codec->name);
  if (!InfAppendf(b, "HKR,%s\\InprocServer32,,0x00000000,\"%%13%%\\%s\"\n", classKey, codec->regNameX86)) return FALSE;
  if (!InfAppendf(b, "HKR,%s\\InprocServer32,ThreadingModel,0x00000000,\"Both\"\n", classKey)) return FALSE;
  return TRUE;
}

/* 生成片段文本：英文注释头，然后 64 位设备节、32 位设备节、HKCR 全局节，每节两种编码依次是
 * H.264 与 HEVC。32 位设备节每种编码只有两行 COM 类。行尾只有 \n，内容全为 ASCII。返回 malloc
 * 的缓冲，调用者 free；失败时返回 NULL，并经 fail 写出出错的步骤与 HRESULT。 */
static char *HmftInfText(InfFail *fail)
{
  static const char header[] =
    "; gpu-win Media Foundation encoder MFT registration fragment.\n"
    "; This is not a complete INF file. It is generated by `hmftprobe inf`; do not edit it by hand.\n"
    "; [Hmft_Device_AddReg] writes the transform key, the category key and the 64-bit COM class under the\n"
    "; GPU adapter software key (HKR). Both 64-bit and 32-bit processes enumerate that one transform key.\n"
    "; [Hmft_WowDevice_AddReg] adds the 32-bit COM class only (Classes\\WOW6432Node\\CLSID): a 32-bit\n"
    "; process activates the CLSID it finds there. [Hmft_Global_AddReg] writes under HKCR and is kept for\n"
    "; reference only; the driver package does not reference it.\n"
    "; The driver package build appends the selected sections to the stamped rk3588gpu.inf.\n"
    "; The comments in this file are intentionally kept in English.\n"
    "; SPDX-License-Identifier: MIT\n"
    "; Copyright (c) 2026 Meari\n"
    "\n";
  InfBuf b = {0};
  size_t i;

  fail->hr = E_OUTOFMEMORY;
  if (!InfAppend(&b, header)) {
    snprintf(fail->stage, sizeof(fail->stage), "header");
    goto oom;
  }
  if (!InfAppendf(&b, "%s\n", InfSectionDevice)) {
    snprintf(fail->stage, sizeof(fail->stage), "device-section");
    goto oom;
  }
  for (i = 0; i < HMFT_CODEC_COUNT; i++)
    if (!InfAppendCodec(&b, &HmftCodecs[i], "HKR", fail)) goto oom;
  if (!InfAppendf(&b, "\n%s\n", InfSectionWowDevice)) {
    snprintf(fail->stage, sizeof(fail->stage), "wow-device-section");
    goto oom;
  }
  for (i = 0; i < HMFT_CODEC_COUNT; i++)
    if (!InfAppendWowClass(&b, &HmftCodecs[i], fail)) goto oom;
  if (!InfAppendf(&b, "\n%s\n", InfSectionGlobal)) {
    snprintf(fail->stage, sizeof(fail->stage), "global-section");
    goto oom;
  }
  for (i = 0; i < HMFT_CODEC_COUNT; i++)
    if (!InfAppendCodec(&b, &HmftCodecs[i], "HKCR", fail)) goto oom;
  return b.p;
oom:
  free(b.p);
  return NULL;
}

static int CmdInf(void)
{
  InfFail fail;
  char *text;

  fail.stage[0] = 0;
  fail.hr = E_OUTOFMEMORY;
  text = HmftInfText(&fail);
  if (!text) {
    printf("step build-fragment: FAIL (%s hr=0x%08lX)\n", fail.stage[0] ? fail.stage : "unknown",
           (unsigned long)fail.hr);
    printf("RESULT: inf failed\n");
    return 1;
  }
  /* 标准输出的文本模式会把行尾的 \n 换成 \r\n；片段文件只写 \n，因此这里切成二进制模式，重定向
   * 到文件时字节就是生成的字节。 */
  _setmode(_fileno(stdout), _O_BINARY);
  fputs(text, stdout);
  free(text);
  return 0;
}

/* 复制一段字节并去掉 \r（片段只有 \n，片段文件可能被编辑器写成 \r\n）。返回 malloc 的缓冲，
 * 同时写出长度；失败时返回 NULL。 */
static char *StripCr(const char *src, size_t srcLen, size_t *lenOut)
{
  size_t i, n = 0;
  char *out = (char *)malloc(srcLen + 1);
  if (!out) return NULL;
  for (i = 0; i < srcLen; i++)
    if (src[i] != '\r') out[n++] = src[i];
  out[n] = 0;
  *lenOut = n;
  return out;
}

/* 读整个文件；失败时返回 NULL 并写出 errno。返回的缓冲带结尾零。 */
static char *ReadFileAll(const WCHAR *path, size_t *lenOut)
{
  FILE *f = _wfopen(path, L"rb");
  long size;
  char *buf;
  *lenOut = 0;
  if (!f) return NULL;
  if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
    fclose(f);
    errno = EIO;
    return NULL;
  }
  buf = (char *)malloc((size_t)size + 1);
  if (!buf) {
    fclose(f);
    errno = ENOMEM;
    return NULL;
  }
  if (fread(buf, 1, (size_t)size, f) != (size_t)size) {
    free(buf);
    fclose(f);
    errno = EIO;
    return NULL;
  }
  buf[size] = 0;
  fclose(f);
  *lenOut = (size_t)size;
  return buf;
}

/* 从 *pos 起取下一行：返回该行的起点，*len 为该行的字节数（不含 \n），*pos 移到下一行。
 * 到末尾时返回 NULL。 */
static const char *NextLine(const char *text, size_t *pos, size_t *len)
{
  size_t start = *pos, end;
  if (!text[start]) return NULL;
  end = start;
  while (text[end] && text[end] != '\n') end++;
  *len = end - start;
  *pos = text[end] ? end + 1 : end;
  return text + start;
}

/* 找一整行等于 heading 的节头；注释行里提到节名不算。找不到时返回 NULL。 */
static const char *FindSectionHeading(const char *text, const char *heading)
{
  size_t pos = 0, len = 0;
  const char *line;
  while ((line = NextLine(text, &pos, &len)) != NULL) {
    if (len == strlen(heading) && memcmp(line, heading, len) == 0) return line;
  }
  return NULL;
}

/* 一节正文的字节数：从节头下一行起，到下一个以 '[' 开头的行之前。 */
static size_t SectionBodyLen(const char *body)
{
  const char *p = body;
  while (*p) {
    const char *nl = strchr(p, '\n');
    if (!nl) return (size_t)(p - body);
    if (*p == '[') return (size_t)(p - body);
    p = nl + 1;
  }
  return (size_t)(p - body);
}

/* 逐行比较两段文本（都已去掉 \r）。不同时打印第一处不同处两边的整行，返回 FALSE 并写出
 * 行号。 */
static BOOL TextsEqual(const char *generated, const char *file, size_t *lineOut)
{
  size_t gp = 0, fp = 0, gl = 0, fl = 0, line = 0;
  while (1) {
    const char *g = NextLine(generated, &gp, &gl);
    const char *f = NextLine(file, &fp, &fl);
    line++;
    if (!g && !f) return TRUE;
    if (!g || !f || gl != fl || memcmp(g, f, gl) != 0) {
      *lineOut = line;
      printf("info line %zu file=", line);
      if (f) printf("\"%.*s\"\n", (int)fl, f);
      else printf("(no line)\n");
      printf("info line %zu generated=", line);
      if (g) printf("\"%.*s\"\n", (int)gl, g);
      else printf("(no line)\n");
      return FALSE;
    }
  }
}

/* 读 REG_DWORD 值；读不到、类型不是 DWORD 或长度不对时返回 FALSE。 */
static BOOL RegGetDword(HKEY root, const WCHAR *subkey, const WCHAR *name, DWORD *out)
{
  HKEY key = NULL;
  DWORD type = 0, cb = sizeof(DWORD);
  LSTATUS st;
  if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) return FALSE;
  st = RegQueryValueExW(key, name, NULL, &type, (LPBYTE)out, &cb);
  RegCloseKey(key);
  return st == ERROR_SUCCESS && type == REG_DWORD && cb == sizeof(DWORD);
}

/* 读 REG_BINARY 值；读不到或类型不对时返回 NULL。返回的缓冲用 malloc 分配。 */
static UINT8 *RegGetBinary(HKEY root, const WCHAR *subkey, const WCHAR *name, UINT32 *sizeOut)
{
  HKEY key = NULL;
  DWORD type = 0, cb = 0;
  UINT8 *buf = NULL;
  *sizeOut = 0;
  if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) return NULL;
  if (RegQueryValueExW(key, name, NULL, &type, NULL, &cb) == ERROR_SUCCESS && type == REG_BINARY && cb) {
    buf = (UINT8 *)malloc(cb);
    if (buf && RegQueryValueExW(key, name, NULL, &type, buf, &cb) == ERROR_SUCCESS && type == REG_BINARY)
      *sizeOut = (UINT32)cb;
    else {
      free(buf);
      buf = NULL;
    }
  }
  RegCloseKey(key);
  return buf;
}

/* 属性仓的往返核对：读回后必须有四项，厂商号、URL、两个 AWARE 与本项目的取值相同，没有
 * MFT_CODEC_MERIT_Attribute，再序列化与原字节相同。失败时 detail 写出第一处不符。 */
static BOOL BlobRoundtrip(const UINT8 *blob, UINT32 size, const HmftCodec *codec, char *detail, size_t cb)
{
  IMFAttributes *attrs = NULL;
  UINT32 count = 0, v = 0, len = 0, againSize = 0;
  WCHAR *vendor = NULL, *url = NULL;
  UINT8 *again = NULL;
  HRESULT hr;
  BOOL ok = FALSE;

  detail[0] = 0;
  hr = MFCreateAttributes(&attrs, 4);
  if (FAILED(hr)) {
    snprintf(detail, cb, "MFCreateAttributes hr=0x%08lX", (unsigned long)hr);
    return FALSE;
  }
  hr = MFInitAttributesFromBlob(attrs, blob, size);
  if (FAILED(hr)) {
    snprintf(detail, cb, "MFInitAttributesFromBlob hr=0x%08lX", (unsigned long)hr);
    goto done;
  }
  if (FAILED(IMFAttributes_GetCount(attrs, &count)) || count != 4) {
    snprintf(detail, cb, "count=%u expected=4", count);
    goto done;
  }
  if (FAILED(IMFAttributes_GetAllocatedString(attrs, &MFT_ENUM_HARDWARE_VENDOR_ID_Attribute, &vendor, &len)) ||
      wcscmp(vendor, HMFT_VENDOR_ID) != 0) {
    snprintf(detail, cb, "vendor=%ls expected=%ls", vendor ? vendor : L"-", HMFT_VENDOR_ID);
    goto done;
  }
  if (FAILED(IMFAttributes_GetAllocatedString(attrs, &MFT_ENUM_HARDWARE_URL_Attribute, &url, &len)) ||
      wcscmp(url, codec->friendly) != 0) {
    snprintf(detail, cb, "url=%ls expected=%ls", url ? url : L"-", codec->friendly);
    goto done;
  }
  v = 0;
  if (FAILED(IMFAttributes_GetUINT32(attrs, &MF_SA_D3D11_AWARE, &v)) || v != 1) {
    snprintf(detail, cb, "MF_SA_D3D11_AWARE=%u expected=1", v);
    goto done;
  }
  v = 0;
  if (FAILED(IMFAttributes_GetUINT32(attrs, &HmftSaD3d12Aware, &v)) || v != 1) {
    snprintf(detail, cb, "MF_SA_D3D12_AWARE=%u expected=1", v);
    goto done;
  }
  if (SUCCEEDED(IMFAttributes_GetUINT32(attrs, &MFT_CODEC_MERIT_Attribute, &v))) {
    snprintf(detail, cb, "MFT_CODEC_MERIT_Attribute=%u expected=absent", v);
    goto done;
  }
  if (FAILED(MFGetAttributesAsBlobSize(attrs, &againSize)) || againSize != size) {
    snprintf(detail, cb, "blob size after round-trip=%u expected=%u", againSize, size);
    goto done;
  }
  again = (UINT8 *)malloc(againSize);
  if (!again) {
    snprintf(detail, cb, "out of memory");
    goto done;
  }
  if (FAILED(MFGetAttributesAsBlob(attrs, again, againSize)) || memcmp(again, blob, size) != 0) {
    snprintf(detail, cb, "blob bytes differ after round-trip");
    goto done;
  }
  ok = TRUE;

done:
  free(again);
  CoTaskMemFree(vendor);
  CoTaskMemFree(url);
  if (attrs) IMFAttributes_Release(attrs);
  return ok;
}

/* 从本机的注册里取一个真实的硬件编码 MFT 属性仓做往返核对：类别 VIDEO_ENCODER 下第一个
 * MFTFlags 含 MFT_ENUM_FLAG_HARDWARE 且写了 Attributes 的变换。不写注册表，只读。没有这样的
 * 变换时跳过，不计失败。 */
static void CheckReferenceBlob(void)
{
  WCHAR category[] = L"MediaFoundation\\Transforms\\Categories\\f79eac7d-e545-4387-bdee-d647d7bde42a";
  HKEY key = NULL;
  DWORD index;
  char detail[160];

  if (RegOpenKeyExW(HKEY_CLASSES_ROOT, category, 0, KEY_READ, &key) != ERROR_SUCCESS) {
    printf("check reference-blob: skip (no hardware encoder registered)\n");
    return;
  }
  for (index = 0;; index++) {
    WCHAR clsid[80], transform[160];
    DWORD cch = ARRAYSIZE(clsid), flags = 0;
    UINT32 size = 0;
    UINT8 *blob;
    IMFAttributes *attrs = NULL;
    UINT8 *again = NULL;
    UINT32 againSize = 0;
    HRESULT hr;
    char name[80];
    const char *reason = NULL;
    size_t n;
    if (RegEnumKeyExW(key, index, clsid, &cch, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
    swprintf(transform, ARRAYSIZE(transform), L"MediaFoundation\\Transforms\\%s", clsid);
    if (!RegGetDword(HKEY_CLASSES_ROOT, transform, L"MFTFlags", &flags) || !(flags & MFT_ENUM_FLAG_HARDWARE))
      continue;
    blob = RegGetBinary(HKEY_CLASSES_ROOT, transform, L"Attributes", &size);
    if (!blob) continue;
    for (n = 0; clsid[n] && n + 1 < sizeof(name); n++) name[n] = (char)clsid[n];
    name[n] = 0;
    hr = MFCreateAttributes(&attrs, 0);
    if (SUCCEEDED(hr)) hr = MFInitAttributesFromBlob(attrs, blob, size);
    if (FAILED(hr)) reason = "MFInitAttributesFromBlob failed";
    if (!reason && (FAILED(MFGetAttributesAsBlobSize(attrs, &againSize)) || againSize != size))
      reason = "blob size after round-trip differs";
    if (!reason) {
      again = (UINT8 *)malloc(againSize);
      if (!again) reason = "out of memory";
      else if (FAILED(MFGetAttributesAsBlob(attrs, again, againSize)) || memcmp(again, blob, size) != 0)
        reason = "blob bytes differ after round-trip";
    }
    if (reason && !strcmp(reason, "MFInitAttributesFromBlob failed"))
      snprintf(detail, sizeof(detail), "(%s) MFInitAttributesFromBlob hr=0x%08lX", name, (unsigned long)hr);
    else if (reason)
      snprintf(detail, sizeof(detail), "(%s) %s", name, reason);
    else
      snprintf(detail, sizeof(detail), "(%s)", name);
    Check("reference-blob", reason == NULL, detail);
    free(again);
    free(blob);
    if (attrs) IMFAttributes_Release(attrs);
    RegCloseKey(key);
    return;
  }
  RegCloseKey(key);
  printf("check reference-blob: skip (no hardware encoder registered)\n");
}

/* 片段的核对：生成文本与文件逐字节相同、纯 ASCII、每行不超过 4096 个字符、三节的次序，
 * 属性仓的大小与开头、往返序列化，类型数组的字节，片段里的 MFTFlags 行与 InprocServer32 行，
 * 32 位节只写 COM 类且指向 x86 实体，以及本机一个真实属性仓的往返核对。 */
static int CmdInfCheck(const WCHAR *fragmentPath)
{
  char *generated = NULL, *file = NULL, *cleanGen = NULL, *cleanFile = NULL;
  size_t fileLen = 0, cleanGenLen = 0, cleanFileLen = 0, i, line = 0;
  char detail[160];
  UINT8 *blobs[HMFT_CODEC_COUNT] = {NULL, NULL};
  UINT32 blobSize[HMFT_CODEC_COUNT] = {0, 0};
  InfFail fail;
  BOOL ok;
  int rc;

  detail[0] = 0;
  fail.stage[0] = 0;
  fail.hr = E_OUTOFMEMORY;
  ResetChecks();
  generated = HmftInfText(&fail);
  if (!generated) {
    printf("hmftprobe infcheck: FAIL (build fragment %s hr=0x%08lX)\n",
           fail.stage[0] ? fail.stage : "unknown", (unsigned long)fail.hr);
    return 1;
  }
  file = ReadFileAll(fragmentPath, &fileLen);
  if (!file) {
    printf("hmftprobe infcheck: FAIL (read %ls: errno %d)\n", fragmentPath, errno);
    free(generated);
    return 1;
  }
  cleanGen = StripCr(generated, strlen(generated), &cleanGenLen);
  cleanFile = StripCr(file, fileLen, &cleanFileLen);
  if (!cleanGen || !cleanFile) {
    printf("hmftprobe infcheck: FAIL (out of memory)\n");
    goto done;
  }

  ok = TextsEqual(cleanGen, cleanFile, &line);
  snprintf(detail, sizeof(detail), "line %zu", line);
  Check("text-matches-file", ok, ok ? "" : detail);

  ok = TRUE;
  for (i = 0; i < cleanFileLen; i++) {
    if ((cleanFile[i] < 0x20 && cleanFile[i] != '\n') || cleanFile[i] > 0x7E) {
      ok = FALSE;
      snprintf(detail, sizeof(detail), "offset %zu byte=0x%02X", i, (unsigned char)cleanFile[i]);
      break;
    }
  }
  Check("ascii", ok, ok ? "" : detail);

  ok = TRUE;
  {
    size_t pos = 0, len = 0, longest = 0;
    const char *l;
    while ((l = NextLine(cleanFile, &pos, &len)) != NULL)
      if (len > longest) longest = len;
    if (longest > 4096) {
      ok = FALSE;
      snprintf(detail, sizeof(detail), "longest line %zu characters", longest);
    }
  }
  Check("line-length", ok, ok ? "" : detail);

  {
    const char *dev = FindSectionHeading(generated, InfSectionDevice);
    const char *wow = FindSectionHeading(generated, InfSectionWowDevice);
    const char *glb = FindSectionHeading(generated, InfSectionGlobal);
    ok = generated[0] == ';' && dev && wow && glb && dev < wow && wow < glb;
    Check("sections", ok, ok ? "(comment head, Hmft_Device_AddReg, Hmft_WowDevice_AddReg, Hmft_Global_AddReg)" : "section header missing or out of order");
  }

  for (i = 0; i < HMFT_CODEC_COUNT; i++) {
    IMFAttributes *attrs = NULL;
    if (SUCCEEDED(HmftBuildAttributes(&HmftCodecs[i], &attrs)) &&
        SUCCEEDED(HmftAttributesBlob(attrs, &blobs[i], &blobSize[i]))) {
      /* 下面逐项核对。 */
    }
    if (attrs) IMFAttributes_Release(attrs);
  }
  snprintf(detail, sizeof(detail), "size=%u expected=226", blobSize[0]);
  Check("blob-size-h264", blobSize[0] == 226, detail);
  snprintf(detail, sizeof(detail), "size=%u expected=228", blobSize[1]);
  Check("blob-size-hevc", blobSize[1] == 228, detail);

  ok = blobs[0] && blobs[1] && blobSize[0] >= 8 && blobSize[1] >= 8 &&
       memcmp(blobs[0], InfBlobMagic, sizeof(InfBlobMagic)) == 0 && blobs[0][4] == 4 && blobs[0][5] == 0 &&
       blobs[0][6] == 0 && blobs[0][7] == 0 && memcmp(blobs[1], blobs[0], 8) == 0;
  Check("blob-header", ok, ok ? "AFMI, 4 items" : "first 8 bytes differ");

  detail[0] = 0;
  ok = blobs[0] && BlobRoundtrip(blobs[0], blobSize[0], &HmftCodecs[0], detail, sizeof(detail));
  if (!ok && !detail[0]) snprintf(detail, sizeof(detail), "no blob");
  Check("blob-roundtrip-h264", ok, detail);
  detail[0] = 0;
  ok = blobs[1] && BlobRoundtrip(blobs[1], blobSize[1], &HmftCodecs[1], detail, sizeof(detail));
  if (!ok && !detail[0]) snprintf(detail, sizeof(detail), "no blob");
  Check("blob-roundtrip-hevc", ok, detail);

  {
    MFT_REGISTER_TYPE_INFO inputs[HMFT_INPUT_TYPE_COUNT], output;
    UINT8 bytes[HMFT_INPUT_TYPE_COUNT * sizeof(MFT_REGISTER_TYPE_INFO)];
    UINT32 len;
    size_t diff = 0;
    HmftFillInputTypes(inputs);
    len = HmftTypesBytes(inputs, HMFT_INPUT_TYPE_COUNT, bytes);
    ok = len == sizeof(InfExpectedInputTypes) && memcmp(bytes, InfExpectedInputTypes, len) == 0;
    if (ok) strcpy(detail, "");
    else {
      while (diff < sizeof(InfExpectedInputTypes) && bytes[diff] == InfExpectedInputTypes[diff]) diff++;
      snprintf(detail, sizeof(detail), "size=%u first-diff=%zu", len, diff);
    }
    Check("input-types", ok, detail);
    for (i = 0; i < HMFT_CODEC_COUNT; i++) {
      char name[32];
      HmftFillOutputType(&HmftCodecs[i], &output);
      len = HmftTypesBytes(&output, 1, bytes);
      ok = len == 32 && memcmp(bytes, InfExpectedOutputTypes[i], len) == 0;
      snprintf(name, sizeof(name), "output-types-%s", HmftCodecs[i].name);
      snprintf(detail, sizeof(detail), "size=%u", len);
      Check(name, ok, ok ? detail : "bytes differ");
    }
  }

  {
    size_t pos = 0, len = 0, j, nl;
    const char *l;
    const char *needle = ",MFTFlags,";
    const char *tail = "0x00010001,0x00000004";
    size_t tailLen = strlen(tail);
    int section = 0, flagsInSection[4] = {0, 0, 0, 0}, flagsTotal = 0;
    BOOL allFlags = TRUE;
    nl = strlen(needle);
    while ((l = NextLine(generated, &pos, &len)) != NULL) {
      if (len == strlen(InfSectionDevice) && !memcmp(l, InfSectionDevice, len)) section = 1;
      else if (len == strlen(InfSectionWowDevice) && !memcmp(l, InfSectionWowDevice, len)) section = 2;
      else if (len == strlen(InfSectionGlobal) && !memcmp(l, InfSectionGlobal, len)) section = 3;
      for (j = 0; j + nl <= len; j++) {
        if (!memcmp(l + j, needle, nl)) {
          flagsTotal++;
          if (section) flagsInSection[section]++;
          if (len < tailLen || memcmp(l + len - tailLen, tail, tailLen) != 0) allFlags = FALSE;
          break;
        }
      }
    }
    ok = allFlags && flagsTotal == 4 && flagsInSection[1] == 2 && flagsInSection[2] == 0 &&
         flagsInSection[3] == 2;
    snprintf(detail, sizeof(detail), "total=%d device=%d wow-device=%d global=%d", flagsTotal, flagsInSection[1],
             flagsInSection[2], flagsInSection[3]);
    Check("mftflags-lines", ok, detail);
  }

  {
    char upper[40], expected[200];
    int found = 0, missing = 0;
    size_t c;
    for (c = 0; c < HMFT_CODEC_COUNT; c++) {
      HmftClsidUpper(&HmftCodecs[c].clsid, upper, sizeof(upper));
      snprintf(expected, sizeof(expected), "HKR,Classes\\CLSID\\%s\\InprocServer32,,0x00000000,\"%%13%%\\%s\"", upper,
               HmftCodecs[c].regName);
      found = 0;
      {
        size_t pos = 0, len = 0;
        const char *l;
        while ((l = NextLine(generated, &pos, &len)) != NULL)
          if (len == strlen(expected) && !memcmp(l, expected, len)) found++;
      }
      if (found != 1) missing++;
      snprintf(expected, sizeof(expected),
               "HKR,Classes\\WOW6432Node\\CLSID\\%s\\InprocServer32,,0x00000000,\"%%13%%\\%s\"", upper,
               HmftCodecs[c].regNameX86);
      found = 0;
      {
        size_t pos = 0, len = 0;
        const char *l;
        while ((l = NextLine(generated, &pos, &len)) != NULL)
          if (len == strlen(expected) && !memcmp(l, expected, len)) found++;
      }
      if (found != 1) missing++;
      snprintf(expected, sizeof(expected), "HKCR,CLSID\\%s\\InprocServer32,,0x00020000,\"%%13%%\\%s\"", upper,
               HmftCodecs[c].regName);
      found = 0;
      {
        size_t pos = 0, len = 0;
        const char *l;
        while ((l = NextLine(generated, &pos, &len)) != NULL)
          if (len == strlen(expected) && !memcmp(l, expected, len)) found++;
      }
      if (found != 1) missing++;
    }
    ok = missing == 0;
    snprintf(detail, sizeof(detail), "missing=%d expected 6 lines", missing);
    Check("inprocserver32-lines", ok, ok ? "6 lines" : detail);
  }

  /* 32 位节只写 COM 类：每一行都在 Classes\WOW6432Node\CLSID\{<CLSID>} 下，每种编码 2 行（CLSID
   * 与 64 位相同），全节共 4 行，没有变换键与类别键。 */
  {
    static const char prefix[] = "HKR,Classes\\WOW6432Node\\CLSID\\";
    const char *wowHead = FindSectionHeading(generated, InfSectionWowDevice);
    const char *wowBody = NULL;
    size_t wowLen = 0, pos, len, lines = 0, badLines = 0, badCodecs = 0;
    const char *l;
    size_t c;

    if (wowHead) {
      wowBody = wowHead + strlen(InfSectionWowDevice);
      if (*wowBody == '\n') wowBody++;
      wowLen = SectionBodyLen(wowBody);
      pos = 0;
      while (pos < wowLen) {
        l = NextLine(wowBody, &pos, &len);
        if (!l) break;
        if (len > 0) {
          lines++;
          if (len < sizeof(prefix) - 1 || memcmp(l, prefix, sizeof(prefix) - 1) != 0) badLines++;
        }
      }
    }
    for (c = 0; wowBody && c < HMFT_CODEC_COUNT; c++) {
      char keyPrefix[120], upper[40];
      size_t hit = 0;
      HmftClsidUpper(&HmftCodecs[c].clsid, upper, sizeof(upper));
      snprintf(keyPrefix, sizeof(keyPrefix), "%s%s\\", prefix, upper);
      pos = 0;
      while (pos < wowLen) {
        l = NextLine(wowBody, &pos, &len);
        if (!l) break;
        if (len >= strlen(keyPrefix) && memcmp(l, keyPrefix, strlen(keyPrefix)) == 0) hit++;
      }
      if (hit != 2) badCodecs++;
    }
    ok = wowHead && wowLen && lines == 2 * HMFT_CODEC_COUNT && badLines == 0 && badCodecs == 0;
    snprintf(detail, sizeof(detail), "lines=%zu want=%zu bad-lines=%zu bad-codecs=%zu", lines,
             2 * HMFT_CODEC_COUNT, badLines, badCodecs);
    Check("wow-class-keys", ok, ok ? "4 lines: 2 COM class keys per codec under Classes\\WOW6432Node\\CLSID" : detail);
  }

  /* 32 位 InprocServer32 指向 _x86.dll，ThreadingModel 与 64 位一节相同（同一行文字与标志）。 */
  {
    int missing = 0;
    size_t c;
    for (c = 0; c < HMFT_CODEC_COUNT; c++) {
      char upper[40], expected[220], threading[220];
      size_t pos, len, found;
      const char *l;
      HmftClsidUpper(&HmftCodecs[c].clsid, upper, sizeof(upper));
      snprintf(expected, sizeof(expected),
               "HKR,Classes\\WOW6432Node\\CLSID\\%s\\InprocServer32,ThreadingModel,0x00000000,\"Both\"", upper);
      found = 0;
      pos = 0;
      while ((l = NextLine(generated, &pos, &len)) != NULL)
        if (len == strlen(expected) && !memcmp(l, expected, len)) found++;
      if (found != 1) missing++;
      /* 64 位一节里同一编码的 ThreadingModel 一行：值名、标志与取值逐字相同，只有子键不同。 */
      snprintf(threading, sizeof(threading),
               "HKR,Classes\\CLSID\\%s\\InprocServer32,ThreadingModel,0x00000000,\"Both\"", upper);
      pos = 0;
      found = 0;
      while ((l = NextLine(generated, &pos, &len)) != NULL)
        if (len == strlen(threading) && !memcmp(l, threading, len)) found++;
      if (found != 1) missing++;
    }
    ok = missing == 0;
    snprintf(detail, sizeof(detail), "missing=%d expected 4 lines", missing);
    Check("wow-inprocserver32", ok, ok ? "2 codecs: _x86.dll, the same ThreadingModel" : detail);
  }

  CheckReferenceBlob();

done:
  for (i = 0; i < HMFT_CODEC_COUNT; i++) CoTaskMemFree(blobs[i]);
  free(cleanGen);
  free(cleanFile);
  free(generated);
  free(file);
  if (g_FirstFail[0]) {
    printf("hmftprobe infcheck: FAIL (%s)\n", g_FirstFail);
    rc = 1;
  } else {
    printf("hmftprobe infcheck: PASS (%d checks)\n", g_Checks);
    rc = 0;
  }
  return rc;
}

/* chromium：照 Chromium 的 MediaFoundationVideoEncodeAccelerator 取编码器的两步，只读、不编码。
 * 1. 枚举（EnumerateHardwareEncoders）：DXGI 的每个适配器各一次 MFTEnum2，标志 0x44，输入 NV12、输出所编码的
 *    格式，带该适配器的 MFT_ENUM_ADAPTER_LUID；结果按适配器次序接起来，Chromium 选第一个
 *    [参考: ext-src\chromium-mf-encode\mf_video_encoder_util.cc:306-390]。
 * 2. 查编码能力（MediaFoundationVideoEncoderSharedState::GetSupportedProfilesInternal）：激活第一个，不解锁、
 *    不给设备管理器，直接 SetOutputType（1920x1080、30 帧、9 Mbps、逐行、最高级别），再读
 *    MF_VIDEO_MAX_MB_PER_SEC。SetOutputType 失败时这一编码的支持档为空，网页的 WebRTC 与 MediaRecorder
 *    改用软件编码 [参考: ext-src\chromium-mf-encode\mf_video_encoder_shared_state.cc:172-193]、
 *    [参考: ext-src\chromium-mf-encode\mf_video_encoder_util.cc:407-473]。
 * 本驱动的 MFT 按 hmftreg.h 的 CLSID 认，行尾写 ours=1。 */
static BOOL IsOurClsid(const GUID *clsid, const HmftCodec *codec)
{
  return IsEqualGUID(clsid, &codec->clsid);
}

/* 第 2 步：返回 SetOutputType 的 HRESULT；激活失败时返回激活的 HRESULT，*activated 为 FALSE。 */
static HRESULT ChromiumProfileQuery(IMFActivate *act, const HmftCodec *codec, BOOL *activated)
{
  IMFTransform *mft = NULL;
  IMFAttributes *attrs = NULL;
  IMFMediaType *t = NULL;
  char a1[16], a2[16], mb[16];
  const char *async = "-", *dyn = "-", *maxmb = "-";
  const BOOL hevc = IsEqualGUID(codec->outputSubtype, &MFVideoFormat_HEVC);
  HRESULT hr = IMFActivate_ActivateObject(act, &IID_IMFTransform, (void **)&mft);
  *activated = SUCCEEDED(hr) && mft;
  if (!*activated) {
    printf("CHROMIUM profiles activate hr=0x%08lX\n", (unsigned long)hr);
    IMFActivate_ShutdownObject(act);
    return FAILED(hr) ? hr : E_POINTER;
  }
  if (SUCCEEDED(IMFTransform_GetAttributes(mft, &attrs)) && attrs) {
    async = U32Str(attrs, &MF_TRANSFORM_ASYNC, FALSE, a1, sizeof(a1));
    dyn = U32Str(attrs, &MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE, FALSE, a2, sizeof(a2));
    IMFAttributes_Release(attrs);
    attrs = NULL;
  }
  printf("CHROMIUM profiles activate hr=0x%08lX async=%s dynfmt=%s\n", (unsigned long)hr, async, dyn);
  /* 与 GetMaxFramerateAndResolutionsFromMFT 的输出类型逐项相同；级别 H.264 取 5.2、HEVC 取 6.2。 */
  hr = MFCreateMediaType(&t);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, codec->outputSubtype);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_SIZE, ((UINT64)1920 << 32) | 1080u);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_RATE, ((UINT64)30 << 32) | 1u);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(t, &MF_MT_AVG_BITRATE, 9000000u);
  if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(t, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  if (SUCCEEDED(hr))
    hr = IMFMediaType_SetUINT32(t, &MF_MT_VIDEO_LEVEL, hevc ? (UINT32)eAVEncH265VLevel6_2 : (UINT32)eAVEncH264VLevel5_2);
  if (SUCCEEDED(hr)) {
    hr = IMFTransform_SetOutputType(mft, 0, t, 0);
    printf("CHROMIUM profiles setoutputtype hr=0x%08lX (1920x1080 30/1 9000000 bps progressive level=%u, before "
           "MF_TRANSFORM_ASYNC_UNLOCK and MFT_MESSAGE_SET_D3D_MANAGER)\n",
           (unsigned long)hr, hevc ? (unsigned)eAVEncH265VLevel6_2 : (unsigned)eAVEncH264VLevel5_2);
  } else {
    printf("CHROMIUM profiles mediatype hr=0x%08lX\n", (unsigned long)hr);
  }
  if (t) IMFMediaType_Release(t);
  if (SUCCEEDED(hr) && SUCCEEDED(IMFTransform_GetAttributes(mft, &attrs)) && attrs) {
    maxmb = U32Str(attrs, &MF_VIDEO_MAX_MB_PER_SEC, FALSE, mb, sizeof(mb));
    IMFAttributes_Release(attrs);
  }
  if (SUCCEEDED(hr)) printf("CHROMIUM profiles max_mb_per_sec=%s\n", maxmb);
  IMFTransform_Release(mft);
  IMFActivate_ShutdownObject(act);
  return hr;
}

static int CmdChromium(const HmftCodec *codec)
{
  IDXGIFactory1 *factory = NULL;
  IDXGIAdapter1 *ad = NULL;
  IMFActivate *first = NULL;
  MFT_REGISTER_TYPE_INFO in, out;
  const UINT32 flags = MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER;
  UINT nAd = 0;
  UINT32 total = 0;
  int firstAdapter = -1;
  BOOL firstOurs = FALSE, activated = FALSE;
  char fn[256] = "-", fc[64] = "-", fl[32] = "-";
  const char *profiles = "-";
  HRESULT hr;
  in.guidMajorType = MFMediaType_Video;
  in.guidSubtype = MFVideoFormat_NV12;
  out.guidMajorType = MFMediaType_Video;
  out.guidSubtype = *codec->outputSubtype;
  printf("CHROMIUM codec=%s input=NV12 flags=0x%X (MFTEnum2 per DXGI adapter, as EnumerateHardwareEncoders)\n",
         codec->name, flags);
  hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
  if (FAILED(hr)) {
    printf("ADAPTERS CreateDXGIFactory1 hr=0x%08lX\n", (unsigned long)hr);
    printf("RESULT: chromium codec=%s encoders=0 first=none profiles=-\n", codec->name);
    return 1;
  }
  while (IDXGIFactory1_EnumAdapters1(factory, nAd, &ad) == S_OK) {
    DXGI_ADAPTER_DESC1 d;
    IMFAttributes *attrs = NULL;
    IMFActivate **acts = NULL;
    UINT32 n = 0, i;
    char lb[32], db[256];
    hr = IDXGIAdapter1_GetDesc1(ad, &d);
    IDXGIAdapter1_Release(ad);
    if (FAILED(hr)) {
      printf("ADAPTER index=%u GetDesc1 hr=0x%08lX\n", nAd, (unsigned long)hr);
      nAd++;
      continue;
    }
    LuidStr(&d.AdapterLuid, lb, sizeof(lb));
    printf("ADAPTER index=%u luid=%s vendor=0x%04X device=0x%04X flags=0x%X desc=\"%s\"\n", nAd, lb, d.VendorId,
           d.DeviceId, d.Flags, U8(d.Description, db, sizeof(db)));
    hr = MFCreateAttributes(&attrs, 1);
    if (SUCCEEDED(hr))
      hr = IMFAttributes_SetBlob(attrs, &MFT_ENUM_ADAPTER_LUID, (const UINT8 *)&d.AdapterLuid, sizeof(d.AdapterLuid));
    if (SUCCEEDED(hr)) hr = MFTEnum2(MFT_CATEGORY_VIDEO_ENCODER, flags, &in, &out, attrs, &acts, &n);
    if (attrs) IMFAttributes_Release(attrs);
    if (FAILED(hr)) n = 0;
    for (i = 0; i < n; i++) {
      IMFAttributes *a = (IMFAttributes *)acts[i];
      WCHAR *name = GetStr(a, &MFT_FRIENDLY_NAME_Attribute);
      WCHAR *vendor = GetStr(a, &MFT_ENUM_HARDWARE_VENDOR_ID_Attribute);
      GUID clsid;
      BOOL haveClsid = SUCCEEDED(IMFAttributes_GetGUID(a, &MFT_TRANSFORM_CLSID_Attribute, &clsid));
      BOOL ours = haveClsid && IsOurClsid(&clsid, codec);
      char nb[256], cb[64], vb[128], mb[16], tb[16];
      /* Chromium 给每个结果写上枚举所用适配器的 LUID，激活之后与自己的适配器比较 [参考:
       * ext-src\chromium-mf-encode\mf_video_encoder_util.cc:383-385]；这里照写。 */
      (void)IMFAttributes_SetBlob(a, &MFT_ENUM_ADAPTER_LUID, (const UINT8 *)&d.AdapterLuid, sizeof(d.AdapterLuid));
      printf("CHROMIUM enum adapter=%u luid=%s idx=%u order=%u name=\"%s\" clsid=%s vendor=%s merit=%s tflags=%s ours=%d\n",
             nAd, lb, i, total, U8(name, nb, sizeof(nb)), haveClsid ? GuidStr(&clsid, cb, sizeof(cb)) : "-",
             U8(vendor, vb, sizeof(vb)), U32Str(a, &MFT_CODEC_MERIT_Attribute, FALSE, mb, sizeof(mb)),
             U32Str(a, &MF_TRANSFORM_FLAGS_Attribute, TRUE, tb, sizeof(tb)), ours ? 1 : 0);
      if (!first) {
        first = acts[i];
        IMFActivate_AddRef(first);
        firstAdapter = (int)nAd;
        firstOurs = ours;
        U8(name, fn, sizeof(fn));
        if (haveClsid) GuidStr(&clsid, fc, sizeof(fc));
        snprintf(fl, sizeof(fl), "%s", lb);
      }
      total++;
      CoTaskMemFree(name);
      CoTaskMemFree(vendor);
      IMFActivate_Release(acts[i]);
    }
    CoTaskMemFree(acts);
    printf("SUMMARY MFTEnum2 flags=0x%X adapter=%s count=%u hr=0x%08lX\n", flags, lb, n, (unsigned long)hr);
    nAd++;
  }
  IDXGIFactory1_Release(factory);
  if (!first) {
    printf("CHROMIUM first none: no hardware %s encoder for NV12 input on any of %u adapter(s)\n", codec->name, nAd);
    printf("RESULT: chromium codec=%s encoders=0 first=none profiles=-\n", codec->name);
    return 0;
  }
  printf("CHROMIUM first adapter=%d luid=%s name=\"%s\" clsid=%s ours=%d\n", firstAdapter, fl, fn, fc, firstOurs ? 1 : 0);
  hr = ChromiumProfileQuery(first, codec, &activated);
  IMFActivate_Release(first);
  profiles = !activated ? "activate-fail" : SUCCEEDED(hr) ? "ok" : "fail";
  printf("RESULT: chromium codec=%s encoders=%u first=%s profiles=%s hr=0x%08lX\n", codec->name, total,
         firstOurs ? "ours" : "other", profiles, (unsigned long)hr);
  return 0;
}

static int Usage(void)
{
  printf("usage: hmftprobe list [-activate]\n"
         "       hmftprobe chromium [-codec h264|hevc]                               (Chromium's encoder pick, read-only)\n"
         "       hmftprobe register <full path of hmfttest.dll> [-vendor <string>]   (administrator)\n"
         "       hmftprobe unregister                                                (administrator)\n"
         "       hmftprobe selftest <path of hmfttest.dll>\n"
         "       hmftprobe inf                                                       (prints the registration fragment)\n"
         "       hmftprobe infcheck <path of the registration fragment>\n");
  return 2;
}

int wmain(int argc, WCHAR **argv)
{
  int rc;
  HRESULT hr;
  /* 标准输出不缓冲：经 ssh 或重定向运行时，程序中途退出也能留下已打印的行，并且与被激活的 MFT 写到
   * 标准错误的行保持先后次序。 */
  setvbuf(stdout, NULL, _IONBF, 0);
  if (argc < 2) return Usage();
  HmftInitTypes();
  hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
  if (FAILED(hr)) {
    printf("CoInitializeEx hr=0x%08lX\n", (unsigned long)hr);
    return 1;
  }
  hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
  if (FAILED(hr)) {
    printf("MFStartup hr=0x%08lX\n", (unsigned long)hr);
    CoUninitialize();
    return 1;
  }
  if (wcscmp(argv[1], L"list") == 0 && (argc == 2 || (argc == 3 && wcscmp(argv[2], L"-activate") == 0))) {
    rc = CmdList(argc == 3);
  } else if (wcscmp(argv[1], L"chromium") == 0 && (argc == 2 || (argc == 4 && wcscmp(argv[2], L"-codec") == 0))) {
    const HmftCodec *codec = NULL;
    size_t k;
    for (k = 0; k < HMFT_CODEC_COUNT; k++) {
      WCHAR wn[16];
      if (MultiByteToWideChar(CP_UTF8, 0, HmftCodecs[k].name, -1, wn, ARRAYSIZE(wn)) &&
          wcscmp(argc == 4 ? argv[3] : L"h264", wn) == 0)
        codec = &HmftCodecs[k];
    }
    rc = codec ? CmdChromium(codec) : Usage();
  } else if (wcscmp(argv[1], L"register") == 0 && (argc == 3 || (argc == 5 && wcscmp(argv[3], L"-vendor") == 0))) {
    rc = CmdRegister(argv[2], argc == 5 ? argv[4] : HmftDefaultVendor);
  } else if (wcscmp(argv[1], L"unregister") == 0 && argc == 2) {
    rc = CmdUnregister();
  } else if (wcscmp(argv[1], L"selftest") == 0 && argc == 3) {
    rc = CmdSelftest(argv[2]);
  } else if (wcscmp(argv[1], L"inf") == 0 && argc == 2) {
    rc = CmdInf();
  } else if (wcscmp(argv[1], L"infcheck") == 0 && argc == 3) {
    rc = CmdInfCheck(argv[2]);
  } else {
    rc = Usage();
  }
  MFShutdown();
  CoUninitialize();
  return rc;
}

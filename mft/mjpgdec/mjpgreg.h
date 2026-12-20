/*
 * mjpgreg.h：硬件 MJPEG 解码 MFT 的注册值，以及把注册值写成 INF 注册片段的纯函数。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 用途：mjpgtool 用本文件生成驱动包的注册片段（inf 子命令）并核对入库的片段（infcheck 子命令），
 * 单测用同一份表核对属性仓与类型数组。注册值、核对项与理由、系统规则与厂商做法
 * 见模块文档 [VID-ENC-MJMFT]。
 *
 * 用法：包含本文件之前先 #define COBJMACROS（按 mjpgtool.c 的做法）。本文件按内存次序复制 GUID，
 * 得到的字节就是注册表与 INF 里二进制值的字节。本文件不写注册表。
 *
 * 属性仓分两份：MjrBuildAttributes 是 MFT 运行时的属性仓（五项），MjrBuildRegisterAttributes 是注册值
 * 的 Attributes（另加优先级 0，共六项）。
 *
 * 片段的文本拼装（下面一段，需要定义 MJD_TOOL）只编进 mjpgtool：DLL 只用上面的取值函数。
 */
#ifndef MJPREG_H
#define MJPREG_H

#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 本驱动的注册厂商号：开发板上的 GPU 适配器 DXGI VendorId 是 0x50434B52。与编码 MFT 相同的口径，
 * 理由见 docs/video/encode/hmft/platform.md 的"按适配器枚举"一节。 */
#define MJR_VENDOR_ID L"VEN_50434B52"

/* 友好名，也是 MFT_ENUM_HARDWARE_URL_Attribute 的值：URL 取友好名，与编码 MFT 相同的口径。 */
#define MJR_FRIENDLY_NAME L"RK3588 Hardware MJPEG Decoder MFT"

/* 类 CLSID：uuid5(NAMESPACE_URL, "gpu-win:rk3588:mjpeg-decoder-mft") 的结果，固定可复现；
 * 变换键与类别键里用小写、不带大括号，COM 类键里用大写、带大括号。 */
static const GUID MjrClsid = {0x830a10cd, 0x3452, 0x5e08, {0x8d, 0x94, 0xec, 0xe6, 0xb4, 0xb9, 0x32, 0x3c}};

/* 驱动包里的注册名：64 位视图是 ARM64X 垫片，32 位视图是纯 x86 实体（32 位进程装不进 ARM64X 映像）。 */
#define MJR_REG_NAME "rk3588gpu_mjpgdec.dll"
#define MJR_REG_NAME_WOW "rk3588gpu_mjpgdec_x86.dll"

/* 注册标志：说明页规定注册时同步、异步、硬件三个标志互斥，硬件 MFT 只写硬件标志。
 * [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\ne-mfapi-_mft_enum_flag.md:127] */
#define MJR_REGISTER_FLAGS ((UINT32)MFT_ENUM_FLAG_HARDWARE) /* 0x00000004 */

/* 输入一种 MJPG；输出两种，NV12 在前、YUY2 在后：NV12 对所有采样都能由硬件直接输出，
 * YUY2 只有 4:2:2 图能直接输出，见"类型与属性"一节 [VID-ENC-MJMFT]。 */
#define MJR_INPUT_TYPE_COUNT 1
#define MJR_OUTPUT_TYPE_COUNT 2

/* 输入类型一种：视频主类型加 MJPG。 */
static inline void
MjrFillInputTypes(MFT_REGISTER_TYPE_INFO types[MJR_INPUT_TYPE_COUNT])
{
  types[0].guidMajorType = MFMediaType_Video;
  types[0].guidSubtype = MFVideoFormat_MJPG;
}

/* 输出类型两种，次序即 GetOutputAvailableType 的 dwTypeIndex：先 NV12，后 YUY2。 */
static inline void
MjrFillOutputTypes(MFT_REGISTER_TYPE_INFO types[MJR_OUTPUT_TYPE_COUNT])
{
  types[0].guidMajorType = MFMediaType_Video;
  types[0].guidSubtype = MFVideoFormat_NV12;
  types[1].guidMajorType = MFMediaType_Video;
  types[1].guidSubtype = MFVideoFormat_YUY2;
}

/* 把 count 个类型写进 buf，返回字节数。MFT_REGISTER_TYPE_INFO 是两个 GUID，按内存次序写出；
 * 注册值的类型数组就是这段字节。buf 至少要有 count * sizeof(MFT_REGISTER_TYPE_INFO) 字节。 */
static inline UINT32
MjrTypesBytes(const MFT_REGISTER_TYPE_INFO *types, UINT32 count, UINT8 *buf)
{
  memcpy(buf, types, (size_t)count * sizeof(MFT_REGISTER_TYPE_INFO));
  return count * (UINT32)sizeof(MFT_REGISTER_TYPE_INFO);
}

/* 注册值里的优先级：0。MFTEnum2 带 MFT_ENUM_ADAPTER_LUID 枚举解码器类别时，不列出没有
 * MFT_CODEC_MERIT_Attribute 的硬件解码 MFT（编码器类别不受这一条限制）；写 0 即被列出。
 * 写 0 以外的值时 ActivateObject 要用 OPM 证书核验优先级，本驱动没有证书，激活回 E_UNEXPECTED。
 * 读数与依据见"按适配器枚举"一节 [VID-ENC-MJMFT]。 */
#define MJR_REGISTER_MERIT 0u

/* 运行时的属性仓（MFT 自身的 GetAttributes）：厂商号、URL、MF_SA_D3D11_AWARE、
 * MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE、MF_TRANSFORM_ASYNC。五项都是 1 或字符串，不写优先级：
 * 优先级只在注册值里用于按适配器枚举（见 MjrBuildRegisterAttributes）。成功时 *out 由调用者 Release。 */
static inline HRESULT
MjrBuildAttributes(IMFAttributes **out)
{
  IMFAttributes *attrs = NULL;
  HRESULT hr = MFCreateAttributes(&attrs, 5);
  *out = NULL;
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetString(attrs, &MFT_ENUM_HARDWARE_VENDOR_ID_Attribute, MJR_VENDOR_ID);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetString(attrs, &MFT_ENUM_HARDWARE_URL_Attribute, MJR_FRIENDLY_NAME);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(attrs, &MF_SA_D3D11_AWARE, TRUE);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(attrs, &MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE, TRUE);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(attrs, &MF_TRANSFORM_ASYNC, TRUE);
  if (FAILED(hr)) {
    if (attrs) IMFAttributes_Release(attrs);
    return hr;
  }
  *out = attrs;
  return S_OK;
}

/* 注册值的属性仓（变换键的 Attributes）：运行时的五项加 MFT_CODEC_MERIT_Attribute = MJR_REGISTER_MERIT，
 * 共六项。成功时 *out 由调用者 Release。 */
static inline HRESULT
MjrBuildRegisterAttributes(IMFAttributes **out)
{
  HRESULT hr = MjrBuildAttributes(out);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(*out, &MFT_CODEC_MERIT_Attribute, MJR_REGISTER_MERIT);
  if (FAILED(hr) && *out) {
    IMFAttributes_Release(*out);
    *out = NULL;
  }
  return hr;
}

/* 属性仓的序列化字节（注册值的 Attributes）。*blob 用 CoTaskMemAlloc 分配，调用者 CoTaskMemFree。 */
static inline HRESULT
MjrAttributesBlob(IMFAttributes *attrs, UINT8 **blob, UINT32 *size)
{
  UINT32 cb = 0;
  UINT8 *p;
  HRESULT hr = MFGetAttributesAsBlobSize(attrs, &cb);
  *blob = NULL;
  *size = 0;
  if (FAILED(hr)) return hr;
  p = (UINT8 *)CoTaskMemAlloc(cb);
  if (!p) return E_OUTOFMEMORY;
  hr = MFGetAttributesAsBlob(attrs, p, cb);
  if (FAILED(hr)) {
    CoTaskMemFree(p);
    return hr;
  }
  *blob = p;
  *size = cb;
  return S_OK;
}

/* GUID 的小写、不带大括号形式：变换键与类别键里的键名。 */
static inline void
MjrClsidLower(const GUID *clsid, char *buf, size_t cb)
{
  WCHAR w[40];
  size_t i, n = 0;
  buf[0] = 0;
  if (StringFromGUID2(clsid, w, ARRAYSIZE(w)) <= 0 || cb < 2) return;
  /* w 形如 {830A10CD-3452-5E08-8D94-ECE6B4B9323C}；去掉两头的大括号，逐字转成小写。 */
  for (i = 1; w[i] && w[i] != L'}' && n + 1 < cb; i++) {
    WCHAR c = w[i];
    buf[n++] = (c >= L'A' && c <= L'Z') ? (char)(c - L'A' + L'a') : (char)c;
  }
  buf[n] = 0;
}

/* GUID 的大写、带大括号形式：COM 类键名的写法。StringFromGUID2 的结果已经是大写带大括号，
 * 这里只转成窄字符串。 */
static inline void
MjrClsidUpper(const GUID *clsid, char *buf, size_t cb)
{
  WCHAR w[40];
  size_t i, n = 0;
  buf[0] = 0;
  if (StringFromGUID2(clsid, w, ARRAYSIZE(w)) <= 0 || cb < 2) return;
  for (i = 0; w[i] && n + 1 < cb; i++) buf[n++] = (char)w[i];
  buf[n] = 0;
}

#ifdef MJD_TOOL

/* 片段里的节名。MJR_SECTION_* 的顺序就是片段的顺序：注释头在前，三个 AddReg 节依次写 64 位视图
 * （变换键、类别键与 64 位 COM 类）、32 位视图（只有 32 位 COM 类）、全局视图，最后一节是删除节。 */
#define MJR_SECTION_DEVICE    "[Mjpgdec_Device_AddReg]"
#define MJR_SECTION_WOWDEVICE "[Mjpgdec_WowDevice_AddReg]"
#define MJR_SECTION_GLOBAL    "[Mjpgdec_Global_AddReg]"
#define MJR_SECTION_DELREG    "[Mjpgdec_Device_DelReg]"

/* 片段生成的失败位置：stage 是出错的步骤（含节的名称），hr 是该步骤的 HRESULT；
 * 拼行的失败一律记 E_OUTOFMEMORY。 */
typedef struct MjrInfFail {
  char stage[64];
  HRESULT hr;
} MjrInfFail;

/* 可增长的文本缓冲；片段约 3 KiB。 */
typedef struct MjrInfBuf {
  char *p;
  size_t len;
  size_t cap;
} MjrInfBuf;

static inline BOOL MjrInfReserve(MjrInfBuf *b, size_t extra)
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

static inline BOOL MjrInfAppend(MjrInfBuf *b, const char *s)
{
  size_t n = strlen(s);
  if (!MjrInfReserve(b, n)) return FALSE;
  memcpy(b->p + b->len, s, n + 1);
  b->len += n;
  return TRUE;
}

static inline BOOL MjrInfAppendf(MjrInfBuf *b, const char *fmt, ...)
{
  va_list ap, ap2;
  int n;
  va_start(ap, fmt);
  va_copy(ap2, ap);
  n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (n < 0 || !MjrInfReserve(b, (size_t)n)) {
    va_end(ap2);
    return FALSE;
  }
  vsnprintf(b->p + b->len, (size_t)n + 1, fmt, ap2);
  va_end(ap2);
  b->len += (size_t)n;
  return TRUE;
}

/* 二进制值写成逗号分隔的两位大写十六进制，按 Intel 显卡 INF 的写法。 */
static inline BOOL MjrInfAppendBytes(MjrInfBuf *b, const UINT8 *bytes, UINT32 count)
{
  UINT32 i;
  for (i = 0; i < count; i++) {
    if (!MjrInfAppendf(b, "%s%02X", i ? "," : "", bytes[i])) return FALSE;
  }
  return TRUE;
}

/* 友好名全是 ASCII；出现其他字符时返回 FALSE（片段必须是 ASCII）。 */
static inline BOOL MjrAscii(const WCHAR *w, char *buf, size_t cb)
{
  size_t i;
  for (i = 0; w[i]; i++) {
    if (w[i] < 0x20 || w[i] > 0x7E || i + 1 >= cb) return FALSE;
    buf[i] = (char)w[i];
  }
  buf[i] = 0;
  return TRUE;
}

/* COM 类的两行：InprocServer32 的缺省值与 ThreadingModel。classKey 是 COM 类键的前缀
 * （设备视图为 "Classes\CLSID\"，32 位视图为 "Classes\WOW6432Node\CLSID\"，全局视图为 "CLSID\"）。
 * device 为 TRUE 时缺省值是 REG_SZ（0x00000000），为 FALSE 时是 REG_EXPAND_SZ（0x00020000）。 */
static inline BOOL
MjrInfAppendClass(MjrInfBuf *b, const char *prefix, const char *classKey, BOOL device, const char *regName)
{
  char upper[40];
  const UINT32 inprocFlags = device ? 0x00000000u : 0x00020000u;

  MjrClsidUpper(&MjrClsid, upper, sizeof(upper));
  if (!MjrInfAppendf(b, "%s,%s%s\\InprocServer32,,0x%08X,\"%%13%%\\%s\"\n", prefix, classKey, upper, inprocFlags,
                     regName))
    return FALSE;
  if (!MjrInfAppendf(b, "%s,%s%s\\InprocServer32,ThreadingModel,0x00000000,\"Both\"\n", prefix, classKey, upper))
    return FALSE;
  return TRUE;
}

/* 变换键与类别键的六行：缺省值、InputTypes、OutputTypes、Attributes、MFTFlags、类别键。
 * 只写不分位数的 MediaFoundation\Transforms：64 位与 32 位进程枚举的是同一份键。
 * 失败时经 fail 写出步骤与 HRESULT。 */
static inline BOOL
MjrInfAppendTransform(MjrInfBuf *b, const char *prefix, MjrInfFail *fail)
{
  static const char transformKey[] = "MediaFoundation\\Transforms\\";
  char lower[40], category[40], friendly[80];
  IMFAttributes *attrs = NULL;
  UINT8 *blob = NULL;
  UINT32 blobSize = 0;
  MFT_REGISTER_TYPE_INFO inputs[MJR_INPUT_TYPE_COUNT], outputs[MJR_OUTPUT_TYPE_COUNT];
  UINT8 inputBytes[MJR_INPUT_TYPE_COUNT * sizeof(MFT_REGISTER_TYPE_INFO)];
  UINT8 outputBytes[MJR_OUTPUT_TYPE_COUNT * sizeof(MFT_REGISTER_TYPE_INFO)];
  UINT32 inputLen, outputLen;
  HRESULT hr;
  BOOL ok = FALSE;

  fail->hr = E_OUTOFMEMORY;
  if (!MjrAscii(MJR_FRIENDLY_NAME, friendly, sizeof(friendly))) {
    snprintf(fail->stage, sizeof(fail->stage), "%s friendly-name", prefix);
    fail->hr = E_INVALIDARG;
    return FALSE;
  }
  MjrClsidLower(&MjrClsid, lower, sizeof(lower));
  MjrClsidLower(&MFT_CATEGORY_VIDEO_DECODER, category, sizeof(category));

  MjrFillInputTypes(inputs);
  MjrFillOutputTypes(outputs);
  inputLen = MjrTypesBytes(inputs, MJR_INPUT_TYPE_COUNT, inputBytes);
  outputLen = MjrTypesBytes(outputs, MJR_OUTPUT_TYPE_COUNT, outputBytes);
  hr = MjrBuildRegisterAttributes(&attrs);
  if (FAILED(hr)) {
    snprintf(fail->stage, sizeof(fail->stage), "%s build-attributes", prefix);
    fail->hr = hr;
    goto done;
  }
  hr = MjrAttributesBlob(attrs, &blob, &blobSize);
  if (FAILED(hr)) {
    snprintf(fail->stage, sizeof(fail->stage), "%s attributes-blob", prefix);
    fail->hr = hr;
    goto done;
  }

  /* 以下只拼接文本，失败只可能来自分配。 */
  snprintf(fail->stage, sizeof(fail->stage), "%s append-lines", prefix);

  if (!MjrInfAppendf(b, "%s,%s%s,,0x00000000,\"%s\"\n", prefix, transformKey, lower, friendly)) goto done;
  if (!MjrInfAppendf(b, "%s,%s%s,InputTypes,0x00000001,", prefix, transformKey, lower)) goto done;
  if (!MjrInfAppendBytes(b, inputBytes, inputLen)) goto done;
  if (!MjrInfAppend(b, "\n")) goto done;
  if (!MjrInfAppendf(b, "%s,%s%s,OutputTypes,0x00000001,", prefix, transformKey, lower)) goto done;
  if (!MjrInfAppendBytes(b, outputBytes, outputLen)) goto done;
  if (!MjrInfAppend(b, "\n")) goto done;
  if (!MjrInfAppendf(b, "%s,%s%s,Attributes,0x00000001,", prefix, transformKey, lower)) goto done;
  if (!MjrInfAppendBytes(b, blob, blobSize)) goto done;
  if (!MjrInfAppend(b, "\n")) goto done;
  if (!MjrInfAppendf(b, "%s,%s%s,MFTFlags,0x00010001,0x%08X\n", prefix, transformKey, lower, MJR_REGISTER_FLAGS))
    goto done;
  if (!MjrInfAppendf(b, "%s,%sCategories\\%s\\%s,,0x00000010\n", prefix, transformKey, category, lower)) goto done;
  ok = TRUE;

done:
  if (attrs) IMFAttributes_Release(attrs);
  CoTaskMemFree(blob);
  return ok;
}

/* 一个完整视图的 AddReg 行，共 8 行：COM 类两行加变换键与类别键六行。
 * device 为 TRUE 写 64 位的设备视图（HKR，COM 类在 Classes\CLSID 下，缺省值是 REG_SZ）；
 * device 为 FALSE 写全局视图（HKCR，COM 类在 CLSID 下，缺省值是 REG_EXPAND_SZ）。
 * 写法按 Intel 显卡 INF 的 MJPEG 解码 MFT 两节。失败时经 fail 写出步骤与 HRESULT。 */
static inline BOOL
MjrInfAppendView(MjrInfBuf *b, const char *prefix, BOOL device, const char *regName, MjrInfFail *fail)
{
  char classKey[72];

  snprintf(classKey, sizeof(classKey), "%sCLSID\\", device ? "Classes\\" : "");
  snprintf(fail->stage, sizeof(fail->stage), "%s append-lines", prefix);
  fail->hr = E_OUTOFMEMORY;
  if (!MjrInfAppendClass(b, prefix, classKey, device, regName)) return FALSE;
  return MjrInfAppendTransform(b, prefix, fail);
}

/* 32 位视图的 AddReg 行，共 2 行：只写 32 位 COM 类（Classes\WOW6432Node\CLSID 下的
 * InprocServer32 与 ThreadingModel，缺省值是 REG_SZ，注册名是 32 位实体）。
 * 不写变换键与类别键：32 位进程枚举的是不分位数的 <A>\MediaFoundation\Transforms，与 64 位进程
 * 共用 [Mjpgdec_Device_AddReg] 那一份；激活时在 <A>\Classes\WOW6432Node\CLSID 找 COM 类。
 * 理由与开发板读数见 docs/video/encode/mft-x86/design.md。失败时经 fail 写出步骤与 HRESULT。 */
static inline BOOL
MjrInfAppendWowClass(MjrInfBuf *b, const char *prefix, const char *regName, MjrInfFail *fail)
{
  snprintf(fail->stage, sizeof(fail->stage), "%s append-lines", prefix);
  fail->hr = E_OUTOFMEMORY;
  return MjrInfAppendClass(b, prefix, "Classes\\WOW6432Node\\CLSID\\", TRUE, regName);
}

/* 删除节的行：64 位视图四个键，先叶子键、后父键；32 位视图只有一个 COM 类键，删除它即连带删去
 * 它下面的 InprocServer32（32 位视图不再写变换键与类别键）。每行只写前缀与子键（删除整个子键）。
 * 空的父键（MediaFoundation、Transforms、类别键、Classes\CLSID）不删：其他组件可能在这些键下有
 * 条目，空键不列出 MFT。 */
static inline BOOL MjrInfAppendDelReg(MjrInfBuf *b, MjrInfFail *fail)
{
  char lower[40], upper[40], category[40];

  MjrClsidLower(&MjrClsid, lower, sizeof(lower));
  MjrClsidUpper(&MjrClsid, upper, sizeof(upper));
  MjrClsidLower(&MFT_CATEGORY_VIDEO_DECODER, category, sizeof(category));
  snprintf(fail->stage, sizeof(fail->stage), "delreg append-lines");
  fail->hr = E_OUTOFMEMORY;
  if (!MjrInfAppendf(b, "HKR,MediaFoundation\\Transforms\\Categories\\%s\\%s\n", category, lower)) return FALSE;
  if (!MjrInfAppendf(b, "HKR,MediaFoundation\\Transforms\\%s\n", lower)) return FALSE;
  if (!MjrInfAppendf(b, "HKR,Classes\\CLSID\\%s\\InprocServer32\n", upper)) return FALSE;
  if (!MjrInfAppendf(b, "HKR,Classes\\CLSID\\%s\n", upper)) return FALSE;
  if (!MjrInfAppendf(b, "HKR,Classes\\WOW6432Node\\CLSID\\%s\n", upper)) return FALSE;
  return TRUE;
}

/* 生成片段文本：英文注释头、三个 AddReg 节、删除节。行尾只有 \n，内容全为 ASCII。
 * 返回 malloc 的缓冲，调用者 free；失败时返回 NULL，并经 fail 写出步骤与 HRESULT。 */
static inline char *MjrInfText(MjrInfFail *fail)
{
  static const char header[] =
    "; gpu-win Media Foundation MJPEG decoder MFT registration fragment.\n"
    "; This is not a complete INF file. It is generated by `mjpgtool inf`; do not edit it by hand.\n"
    "; [Mjpgdec_Device_AddReg] writes the transform key, the category key and the 64-bit COM class under the\n"
    "; GPU adapter software key (HKR). Both 64-bit and 32-bit processes enumerate that one transform key:\n"
    "; a 32-bit process reads the same <A>\\MediaFoundation\\Transforms key, not a WOW6432Node copy.\n"
    "; [Mjpgdec_WowDevice_AddReg] adds the 32-bit COM class only (Classes\\WOW6432Node\\CLSID): a 32-bit\n"
    "; process activates the CLSID it finds there. [Mjpgdec_Global_AddReg] writes under HKCR and is for\n"
    "; reference only: the package uses the device-relative HKR sections only.\n"
    "; [Mjpgdec_Device_DelReg] lists the keys a package without this MFT deletes; leaf keys come before\n"
    "; their parents. The comments in this file are intentionally kept in English.\n"
    "; SPDX-License-Identifier: MIT\n"
    "; Copyright (c) 2026 Meari\n"
    "\n";
  MjrInfBuf b = {0};

  fail->hr = E_OUTOFMEMORY;
  if (!MjrInfAppend(&b, header)) {
    snprintf(fail->stage, sizeof(fail->stage), "header");
    goto oom;
  }
  if (!MjrInfAppendf(&b, "%s\n", MJR_SECTION_DEVICE)) {
    snprintf(fail->stage, sizeof(fail->stage), "device-section");
    goto oom;
  }
  if (!MjrInfAppendView(&b, "HKR", TRUE, MJR_REG_NAME, fail)) goto oom;
  if (!MjrInfAppendf(&b, "\n%s\n", MJR_SECTION_WOWDEVICE)) {
    snprintf(fail->stage, sizeof(fail->stage), "wow-device-section");
    goto oom;
  }
  if (!MjrInfAppendWowClass(&b, "HKR", MJR_REG_NAME_WOW, fail)) goto oom;
  if (!MjrInfAppendf(&b, "\n%s\n", MJR_SECTION_GLOBAL)) {
    snprintf(fail->stage, sizeof(fail->stage), "global-section");
    goto oom;
  }
  if (!MjrInfAppendView(&b, "HKCR", FALSE, MJR_REG_NAME, fail)) goto oom;
  if (!MjrInfAppendf(&b, "\n%s\n", MJR_SECTION_DELREG)) {
    snprintf(fail->stage, sizeof(fail->stage), "delreg-section");
    goto oom;
  }
  if (!MjrInfAppendDelReg(&b, fail)) goto oom;
  return b.p;
oom:
  free(b.p);
  return NULL;
}

#endif /* MJD_TOOL */

#endif /* MJPREG_H */

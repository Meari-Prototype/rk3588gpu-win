/*
 * mjpgtest_reg.h：注册值与注册片段的核对（mjpgreg.h）的单测与 infcheck 的核对项。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 本文件只被 mjpgtool.c 包含一次，实现函数带 static。核对分两类：
 * - 值的生成结果：属性仓（大小、开头、往返序列化）、输入输出类型数组、各节的 MFTFlags 与
 *   InprocServer32 行、删除节的键。
 * - 片段文本本身：注释头在前的节次序、只含 ASCII、每行不超过 4096 个字符。
 *
 * "片段文件与生成结果逐字节相同"要读文件，放在 mjpgtool.c 的 infcheck 里，先于本文件的检查运行。
 * 检查结果经 MjtRegCheckFn 交回调用者：selftest 用它登记到 MjtReport，infcheck 用它逐行打印。
 * 本文件不写注册表。
 */
#ifndef MJPGTEST_REG_H
#define MJPGTEST_REG_H

#include "mjpgreg.h"
#include "mjpgtest_log.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 检查结果的目标：name 是检查项名，detail 是补充说明或失败原因（成功时可以为空串）。 */
typedef void (*MjtRegCheckFn)(void *context, const char *name, int ok, const char *detail);

/* 输入的期望字节：视频主类型加 MJPG，32 字节。与 Intel 显卡 INF 的 InputTypes 逐字节相同。 */
static const UINT8 MjtRegInputTypes[32] = {
  0x76, 0x69, 0x64, 0x73, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
  0x4D, 0x4A, 0x50, 0x47, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
};

/* 输出的期望字节：视频主类型加 NV12、视频主类型加 YUY2，共 64 字节，NV12 在前。 */
static const UINT8 MjtRegOutputTypes[64] = {
  0x76, 0x69, 0x64, 0x73, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
  0x4E, 0x56, 0x31, 0x32, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
  0x76, 0x69, 0x64, 0x73, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
  0x59, 0x55, 0x59, 0x32, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
};

/* 注册值属性仓序列化的开头：'A'、'F'、'M'、'I' 加项数（UINT32，6 项）。 */
static const UINT8 MjtRegBlobMagic[8] = {0x41, 0x46, 0x4D, 0x49, 0x06, 0x00, 0x00, 0x00};

/* 注册值属性仓的字节数：8 字节头 + 6 项 × 32 字节 + 两个字符串（友好名 68 字节、厂商号 26 字节）。 */
#define MJT_REG_BLOB_SIZE 294

/* 键表的容量：64 位设备节的 4 个子键加 2 个父键，32 位节只有 1 个父键，留一倍余量用于报出多余的行。 */
#define MJT_REG_MAX_KEYS 16

/* 片段里的节名，顺序就是片段里节的顺序。 */
static const char *const MjtRegSections[] = {
  MJR_SECTION_DEVICE, MJR_SECTION_WOWDEVICE, MJR_SECTION_GLOBAL, MJR_SECTION_DELREG,
};

/* 从 *pos 起取下一行，*len 是这一行的字节数（不含 \n）；到文本末尾时返回 NULL。 */
static const char *MjtNextLine(const char *text, size_t *pos, size_t *len)
{
  size_t start = *pos, end;
  if (!text[start]) return NULL;
  end = start;
  while (text[end] && text[end] != '\n') end++;
  *len = end - start;
  *pos = text[end] ? end + 1 : end;
  return text + start;
}

/* 注释头在前；四个节头各出现一次，顺序与 MjtRegSections 相同。方括号开头的其余行一律算不符。 */
static int MjtRegSectionOrder(const char *text, char *detail, size_t cb)
{
  size_t pos = 0, len = 0, index = 0;
  const char *line;

  if (text[0] != ';') {
    snprintf(detail, cb, "the first line is not a comment");
    return 0;
  }
  while ((line = MjtNextLine(text, &pos, &len)) != NULL) {
    if (len == 0 || line[0] != '[') continue;
    if (index >= ARRAYSIZE(MjtRegSections) || len != strlen(MjtRegSections[index]) ||
        memcmp(line, MjtRegSections[index], len) != 0) {
      snprintf(detail, cb, "line \"%.*s\" is not \"%s\"", (int)len, line,
               index < ARRAYSIZE(MjtRegSections) ? MjtRegSections[index] : "(no further section)");
      return 0;
    }
    index++;
  }
  if (index != ARRAYSIZE(MjtRegSections)) {
    snprintf(detail, cb, "%zu of %zu section headings", index, ARRAYSIZE(MjtRegSections));
    return 0;
  }
  return 1;
}

/* 只含可打印 ASCII 与 \n。 */
static int MjtRegAscii(const char *text, size_t length, char *detail, size_t cb)
{
  size_t i;
  for (i = 0; i < length; i++) {
    if ((text[i] < 0x20 && text[i] != '\n') || text[i] > 0x7E) {
      snprintf(detail, cb, "offset %zu byte=0x%02X", i, (unsigned char)text[i]);
      return 0;
    }
  }
  return 1;
}

/* 每行不超过 4096 个字符。 */
static int MjtRegLineLength(const char *text, char *detail, size_t cb)
{
  size_t pos = 0, len = 0, longest = 0;
  const char *line;
  while ((line = MjtNextLine(text, &pos, &len)) != NULL) {
    if (len > longest) longest = len;
  }
  if (longest > 4096) {
    snprintf(detail, cb, "longest line %zu characters", longest);
    return 0;
  }
  snprintf(detail, cb, "longest line %zu characters", longest);
  return 1;
}

/* 一节的文本：从节头之后的第一行起，到最后一行末尾的 \n 为止；length 是字节数（含那个 \n）。
 * 节头按整行查找（注释里提到节名的行不算）。找不到该节时返回 NULL。 */
static const char *MjtRegSectionText(const char *text, const char *heading, size_t *length)
{
  size_t pos = 0, len = 0, start = 0;
  const char *line;
  int found = 0;

  *length = 0;
  while ((line = MjtNextLine(text, &pos, &len)) != NULL) {
    if (!found) {
      if (len == strlen(heading) && memcmp(line, heading, len) == 0) {
        found = 1;
        start = pos;
      }
      continue;
    }
    if (len > 0 && line[0] == '[') {
      /* 这一行的起点是 pos - len - 1（pos 已越过这一行的 \n）。 */
      *length = (pos - len - 1) - start;
      return text + start;
    }
  }
  if (!found) return NULL;
  *length = strlen(text + start);
  return text + start;
}

/* 注册值属性仓的生成结果：MjrBuildRegisterAttributes 与 MjrAttributesBlob 各一次，多项检查共用。 */
typedef struct MjtRegBlob {
  IMFAttributes *attrs;
  UINT8 *blob;
  UINT32 size;
} MjtRegBlob;

static void MjtRegBlobRelease(MjtRegBlob *b)
{
  if (b->attrs) IMFAttributes_Release(b->attrs);
  CoTaskMemFree(b->blob);
  b->attrs = NULL;
  b->blob = NULL;
  b->size = 0;
}

static int MjtRegBlobBuild(MjtRegBlob *b, char *detail, size_t cb)
{
  HRESULT hr;
  b->attrs = NULL;
  b->blob = NULL;
  b->size = 0;
  hr = MjrBuildRegisterAttributes(&b->attrs);
  if (FAILED(hr)) {
    snprintf(detail, cb, "MjrBuildRegisterAttributes hr=0x%08lX", (unsigned long)hr);
    return 0;
  }
  hr = MjrAttributesBlob(b->attrs, &b->blob, &b->size);
  if (FAILED(hr)) {
    snprintf(detail, cb, "MjrAttributesBlob hr=0x%08lX", (unsigned long)hr);
    return 0;
  }
  if (b->size != MJT_REG_BLOB_SIZE) {
    snprintf(detail, cb, "size=%u expected=%d", b->size, MJT_REG_BLOB_SIZE);
    return 0;
  }
  snprintf(detail, cb, "%u bytes, 6 items", b->size);
  return 1;
}

/* 开头 8 字节：'AFMI' 加 6 项。 */
static int MjtRegBlobHeader(const MjtRegBlob *b, char *detail, size_t cb)
{
  if (b->blob == NULL || b->size < sizeof(MjtRegBlobMagic)) {
    snprintf(detail, cb, "no blob");
    return 0;
  }
  if (memcmp(b->blob, MjtRegBlobMagic, sizeof(MjtRegBlobMagic)) != 0) {
    snprintf(detail, cb, "the first 8 bytes are not 'AFMI' with 6 items");
    return 0;
  }
  snprintf(detail, cb, "'AFMI', 6 items");
  return 1;
}

/* 注册值属性仓的往返：读回后 6 项齐全、厂商号与 URL 正确、三个 UINT32 都是 1、优先级是
 * MJR_REGISTER_MERIT（0），再序列化与原字节相同。 */
static int MjtRegBlobRoundtrip(const MjtRegBlob *b, char *detail, size_t cb)
{
  IMFAttributes *attrs = NULL;
  UINT32 count = 0, v = 0, len = 0, againSize = 0;
  WCHAR *vendor = NULL, *url = NULL;
  UINT8 *again = NULL;
  HRESULT hr;
  int ok = 0;

  if (b->blob == NULL) {
    snprintf(detail, cb, "no blob");
    return 0;
  }
  hr = MFCreateAttributes(&attrs, 0);
  if (FAILED(hr)) {
    snprintf(detail, cb, "MFCreateAttributes hr=0x%08lX", (unsigned long)hr);
    return 0;
  }
  hr = MFInitAttributesFromBlob(attrs, b->blob, b->size);
  if (FAILED(hr)) {
    snprintf(detail, cb, "MFInitAttributesFromBlob hr=0x%08lX", (unsigned long)hr);
    goto done;
  }
  if (FAILED(IMFAttributes_GetCount(attrs, &count)) || count != 6) {
    snprintf(detail, cb, "count=%u expected=6", count);
    goto done;
  }
  if (FAILED(IMFAttributes_GetAllocatedString(attrs, &MFT_ENUM_HARDWARE_VENDOR_ID_Attribute, &vendor, &len)) ||
      wcscmp(vendor, MJR_VENDOR_ID) != 0) {
    snprintf(detail, cb, "vendor=%ls expected=%ls", vendor ? vendor : L"-", MJR_VENDOR_ID);
    goto done;
  }
  if (FAILED(IMFAttributes_GetAllocatedString(attrs, &MFT_ENUM_HARDWARE_URL_Attribute, &url, &len)) ||
      wcscmp(url, MJR_FRIENDLY_NAME) != 0) {
    snprintf(detail, cb, "url=%ls expected=%ls", url ? url : L"-", MJR_FRIENDLY_NAME);
    goto done;
  }
  v = 0;
  if (FAILED(IMFAttributes_GetUINT32(attrs, &MF_SA_D3D11_AWARE, &v)) || v != 1) {
    snprintf(detail, cb, "MF_SA_D3D11_AWARE=%u expected=1", v);
    goto done;
  }
  v = 0;
  if (FAILED(IMFAttributes_GetUINT32(attrs, &MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE, &v)) || v != 1) {
    snprintf(detail, cb, "MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE=%u expected=1", v);
    goto done;
  }
  v = 0;
  if (FAILED(IMFAttributes_GetUINT32(attrs, &MF_TRANSFORM_ASYNC, &v)) || v != 1) {
    snprintf(detail, cb, "MF_TRANSFORM_ASYNC=%u expected=1", v);
    goto done;
  }
  v = 0xFFFFFFFFu;
  if (FAILED(IMFAttributes_GetUINT32(attrs, &MFT_CODEC_MERIT_Attribute, &v)) || v != MJR_REGISTER_MERIT) {
    snprintf(detail, cb, "MFT_CODEC_MERIT_Attribute=0x%X expected=%u", v, MJR_REGISTER_MERIT);
    goto done;
  }
  if (FAILED(MFGetAttributesAsBlobSize(attrs, &againSize)) || againSize != b->size) {
    snprintf(detail, cb, "blob size after round-trip=%u expected=%u", againSize, b->size);
    goto done;
  }
  again = (UINT8 *)malloc(againSize);
  if (!again) {
    snprintf(detail, cb, "out of memory");
    goto done;
  }
  if (FAILED(MFGetAttributesAsBlob(attrs, again, againSize)) || memcmp(again, b->blob, b->size) != 0) {
    snprintf(detail, cb, "blob bytes differ after round-trip");
    goto done;
  }
  snprintf(detail, cb, "6 items, merit=%u, re-serialized equal", MJR_REGISTER_MERIT);
  ok = 1;

done:
  free(again);
  CoTaskMemFree(vendor);
  CoTaskMemFree(url);
  if (attrs) IMFAttributes_Release(attrs);
  return ok;
}

/* 运行时的属性仓（MFT 自身的 GetAttributes）：5 项，不带优先级。优先级只写在注册值里。 */
static int MjtRegRuntimeAttributes(char *detail, size_t cb)
{
  IMFAttributes *attrs = NULL;
  UINT32 count = 0, v = 0;
  HRESULT hr = MjrBuildAttributes(&attrs);
  int ok = 0;

  if (FAILED(hr)) {
    snprintf(detail, cb, "MjrBuildAttributes hr=0x%08lX", (unsigned long)hr);
    return 0;
  }
  if (FAILED(IMFAttributes_GetCount(attrs, &count)) || count != 5)
    snprintf(detail, cb, "count=%u expected=5", count);
  else if (SUCCEEDED(IMFAttributes_GetUINT32(attrs, &MFT_CODEC_MERIT_Attribute, &v)))
    snprintf(detail, cb, "MFT_CODEC_MERIT_Attribute=%u expected=absent", v);
  else {
    snprintf(detail, cb, "5 items, no merit");
    ok = 1;
  }
  IMFAttributes_Release(attrs);
  return ok;
}

/* 输入类型数组：32 字节，与期望字节逐字节相同（视频主类型加 MJPG）。 */
static int MjtRegCheckInputTypes(char *detail, size_t cb)
{
  MFT_REGISTER_TYPE_INFO inputs[MJR_INPUT_TYPE_COUNT];
  UINT8 bytes[MJR_INPUT_TYPE_COUNT * sizeof(MFT_REGISTER_TYPE_INFO)];
  UINT32 len;
  size_t diff = 0;

  MjrFillInputTypes(inputs);
  len = MjrTypesBytes(inputs, MJR_INPUT_TYPE_COUNT, bytes);
  if (len != sizeof(MjtRegInputTypes) || memcmp(bytes, MjtRegInputTypes, sizeof(MjtRegInputTypes)) != 0) {
    while (diff < sizeof(MjtRegInputTypes) && bytes[diff] == MjtRegInputTypes[diff]) diff++;
    snprintf(detail, cb, "size=%u first-diff=%zu", len, diff);
    return 0;
  }
  snprintf(detail, cb, "%u bytes, MJPG", len);
  return 1;
}

/* 输出类型数组：64 字节，与期望字节逐字节相同（NV12 在前，YUY2 在后）。 */
static int MjtRegCheckOutputTypes(char *detail, size_t cb)
{
  MFT_REGISTER_TYPE_INFO outputs[MJR_OUTPUT_TYPE_COUNT];
  UINT8 bytes[MJR_OUTPUT_TYPE_COUNT * sizeof(MFT_REGISTER_TYPE_INFO)];
  UINT32 len;
  size_t diff = 0;

  MjrFillOutputTypes(outputs);
  len = MjrTypesBytes(outputs, MJR_OUTPUT_TYPE_COUNT, bytes);
  if (len != sizeof(MjtRegOutputTypes) || memcmp(bytes, MjtRegOutputTypes, sizeof(MjtRegOutputTypes)) != 0) {
    while (diff < sizeof(MjtRegOutputTypes) && bytes[diff] == MjtRegOutputTypes[diff]) diff++;
    snprintf(detail, cb, "size=%u first-diff=%zu", len, diff);
    return 0;
  }
  snprintf(detail, cb, "%u bytes, NV12 then YUY2", len);
  return 1;
}

/* 变换键只写在 64 位设备节与全局节：这两节各有一行 MFTFlags，都是 0x00010001,0x00000004；
 * 32 位节只写 COM 类，没有 MFTFlags。 */
static int MjtRegMftFlagsLines(const char *text, char *detail, size_t cb)
{
  size_t pos = 0, len = 0, j, needleLen, s;
  const char *line;
  const char *needle = ",MFTFlags,";
  const char *tail = "0x00010001,0x00000004";
  size_t tailLen = strlen(tail);
  int section = 0, flagsInSection[5] = {0, 0, 0, 0, 0}, flagsTotal = 0;
  int allFlags = 1;

  needleLen = strlen(needle);
  while ((line = MjtNextLine(text, &pos, &len)) != NULL) {
    if (len == 0) continue;
    if (line[0] == '[') {
      section = 0;
      for (s = 0; s < ARRAYSIZE(MjtRegSections); s++) {
        if (len == strlen(MjtRegSections[s]) && memcmp(line, MjtRegSections[s], len) == 0) {
          section = (int)s + 1;
          break;
        }
      }
      continue;
    }
    for (j = 0; j + needleLen <= len; j++) {
      if (!memcmp(line + j, needle, needleLen)) {
        flagsTotal++;
        if (section >= 1 && section <= 4) flagsInSection[section]++;
        if (len < tailLen || memcmp(line + len - tailLen, tail, tailLen) != 0) allFlags = 0;
        break;
      }
    }
  }
  if (!allFlags || flagsTotal != 2 || flagsInSection[1] != 1 || flagsInSection[2] != 0 ||
      flagsInSection[3] != 1) {
    snprintf(detail, cb, "total=%d device=%d wow-device=%d global=%d", flagsTotal, flagsInSection[1],
             flagsInSection[2], flagsInSection[3]);
    return 0;
  }
  snprintf(detail, cb, "2 lines: device and global");
  return 1;
}

/* 设备节与全局节各有一行 InprocServer32 的缺省值：设备节用 REG_SZ（0x00000000），全局节用
 * REG_EXPAND_SZ（0x00020000）；32 位节一行，指向 32 位实体，也是 REG_SZ。 */
static int MjtRegInprocLines(const char *text, char *detail, size_t cb)
{
  static const struct {
    const char *prefix;
    const char *classPrefix;
    const char *flags;
    const char *regName;
  } views[3] = {
    {"HKR", "Classes\\CLSID\\", "0x00000000", MJR_REG_NAME},
    {"HKR", "Classes\\WOW6432Node\\CLSID\\", "0x00000000", MJR_REG_NAME_WOW},
    {"HKCR", "CLSID\\", "0x00020000", MJR_REG_NAME},
  };
  char upper[40];
  char expected[240];
  int missing = 0;
  size_t v, pos, len, found;
  const char *line;

  MjrClsidUpper(&MjrClsid, upper, sizeof(upper));
  for (v = 0; v < ARRAYSIZE(views); v++) {
    snprintf(expected, sizeof(expected), "%s,%s%s\\InprocServer32,,%s,\"%%13%%\\%s\"", views[v].prefix,
             views[v].classPrefix, upper, views[v].flags, views[v].regName);
    found = 0;
    pos = 0;
    while ((line = MjtNextLine(text, &pos, &len)) != NULL) {
      if (len == strlen(expected) && memcmp(line, expected, len) == 0) found++;
    }
    if (found != 1) missing++;
  }
  if (missing != 0) {
    snprintf(detail, cb, "%d of 3 InprocServer32 lines are missing or duplicated", missing);
    return 0;
  }
  snprintf(detail, cb, "3 lines: REG_SZ for HKR, REG_EXPAND_SZ for HKCR");
  return 1;
}

/* 变换键的缺省值只写在设备节与全局节，各一行：友好名（也是 URL 属性的值）。32 位节不写变换键。 */
static int MjtRegTransformNames(const char *text, char *detail, size_t cb)
{
  static const struct {
    const char *prefix;
  } views[2] = {
    {"HKR"},
    {"HKCR"},
  };
  char lower[40], friendly[80];
  char expected[240];
  int missing = 0;
  size_t v, pos, len, found;
  const char *line;

  if (!MjrAscii(MJR_FRIENDLY_NAME, friendly, sizeof(friendly))) {
    snprintf(detail, cb, "the friendly name is not ASCII");
    return 0;
  }
  MjrClsidLower(&MjrClsid, lower, sizeof(lower));
  for (v = 0; v < ARRAYSIZE(views); v++) {
    snprintf(expected, sizeof(expected), "%s,MediaFoundation\\Transforms\\%s,,0x00000000,\"%s\"", views[v].prefix,
             lower, friendly);
    found = 0;
    pos = 0;
    while ((line = MjtNextLine(text, &pos, &len)) != NULL) {
      if (len == strlen(expected) && memcmp(line, expected, len) == 0) found++;
    }
    if (found != 1) missing++;
  }
  if (missing != 0) {
    snprintf(detail, cb, "%d of 2 transform-name lines are missing or duplicated", missing);
    return 0;
  }
  snprintf(detail, cb, "2 lines, the friendly name");
  return 1;
}

/* 一条 AddReg 行的前两个逗号分隔字段：前缀与子键。字段不全或超出缓冲时返回 0。 */
static int MjtRegFields(const char *line, size_t len, char *prefix, size_t pcb, char *subkey, size_t scb)
{
  size_t i = 0, n = 0;

  while (i < len && line[i] != ',') {
    if (n + 1 < pcb) prefix[n++] = line[i];
    i++;
  }
  prefix[n] = 0;
  if (i >= len) return 0;
  i++;
  n = 0;
  while (i < len && line[i] != ',') {
    if (n + 1 < scb) subkey[n++] = line[i];
    i++;
  }
  subkey[n] = 0;
  return 1;
}

/* 键表里加入一个子键；已有的不重复加入。表满时返回 0。 */
static int MjtRegAddKey(char (*keys)[200], size_t *count, const char *key)
{
  size_t i;

  for (i = 0; i < *count; i++) {
    if (strcmp(keys[i], key) == 0) return 1;
  }
  if (*count >= MJT_REG_MAX_KEYS) return 0;
  snprintf(keys[*count], 200, "%s", key);
  (*count)++;
  return 1;
}

/* 删除节共 5 行：64 位设备节里出现的每个子键（含 InprocServer32 与它的父键 CLSID 键）各一次；
 * 32 位节只写 COM 类，删除节只删它的父键（Classes\WOW6432Node\CLSID\{...}），删父键即删去它下面的
 * InprocServer32。叶子键在父键之前。全局节注册的是全局键，不删除。 */
static int MjtRegDelregKeys(const char *text, char *detail, size_t cb)
{
  static const struct {
    const char *heading;
    int classOnly;   /* 32 位节只写 COM 类：只记它的父键 */
  } sections[2] = {
    {MJR_SECTION_DEVICE, 0},
    {MJR_SECTION_WOWDEVICE, 1},
  };
  char keys[MJT_REG_MAX_KEYS][200];
  char delreg[MJT_REG_MAX_KEYS][200];
  char prefix[16], subkey[200], parent[200];
  size_t keyCount = 0, delregCount = 0;
  size_t s, pos, len, length = 0, i, j, found;
  const char *section, *line;
  int isInproc;

  for (s = 0; s < ARRAYSIZE(sections); s++) {
    section = MjtRegSectionText(text, sections[s].heading, &length);
    if (!section) {
      snprintf(detail, cb, "no %s section", sections[s].heading);
      return 0;
    }
    pos = 0;
    while (pos < length) {
      line = MjtNextLine(section, &pos, &len);
      if (!line) break;
      if (len == 0 || line[0] == '[') continue;
      if (!MjtRegFields(line, len, prefix, sizeof(prefix), subkey, sizeof(subkey))) {
        snprintf(detail, cb, "malformed AddReg line \"%.*s\"", (int)len, line);
        return 0;
      }
      if (strcmp(prefix, "HKR") != 0) {
        snprintf(detail, cb, "line \"%.*s\" is not under HKR", (int)len, line);
        return 0;
      }
      isInproc = strlen(subkey) > 15 && strcmp(subkey + strlen(subkey) - 15, "\\InprocServer32") == 0;
      if (sections[s].classOnly) {
        if (!isInproc) {
          snprintf(detail, cb, "line \"%.*s\" is not a Classes\\WOW6432Node\\CLSID InprocServer32 line", (int)len,
                   line);
          return 0;
        }
        snprintf(parent, sizeof(parent), "%s", subkey);
        parent[strlen(subkey) - 15] = 0;
        if (!MjtRegAddKey(keys, &keyCount, parent)) {
          snprintf(detail, cb, "more than %d keys under HKR", MJT_REG_MAX_KEYS);
          return 0;
        }
        continue;
      }
      if (!MjtRegAddKey(keys, &keyCount, subkey)) {
        snprintf(detail, cb, "more than %d keys under HKR", MJT_REG_MAX_KEYS);
        return 0;
      }
      if (isInproc) {
        /* 父键：去掉结尾的 \InprocServer32。 */
        snprintf(parent, sizeof(parent), "%s", subkey);
        parent[strlen(subkey) - 15] = 0;
        if (!MjtRegAddKey(keys, &keyCount, parent)) {
          snprintf(detail, cb, "more than %d keys under HKR", MJT_REG_MAX_KEYS);
          return 0;
        }
      }
    }
  }

  section = MjtRegSectionText(text, MJR_SECTION_DELREG, &length);
  if (!section) {
    snprintf(detail, cb, "no %s section", MJR_SECTION_DELREG);
    return 0;
  }
  pos = 0;
  while (pos < length) {
    line = MjtNextLine(section, &pos, &len);
    if (!line) break;
    if (len == 0) continue;
    if (!MjtRegFields(line, len, prefix, sizeof(prefix), subkey, sizeof(subkey)) || strcmp(prefix, "HKR") != 0) {
      snprintf(detail, cb, "malformed delete line \"%.*s\"", (int)len, line);
      return 0;
    }
    if (delregCount >= MJT_REG_MAX_KEYS) {
      snprintf(detail, cb, "more than %d delete lines", MJT_REG_MAX_KEYS);
      return 0;
    }
    snprintf(delreg[delregCount], sizeof(delreg[0]), "%s", subkey);
    delregCount++;
  }

  if (delregCount != 5 || keyCount != 5) {
    snprintf(detail, cb, "%zu delete lines for %zu registered keys, expected 5 and 5", delregCount, keyCount);
    return 0;
  }
  for (i = 0; i < keyCount; i++) {
    found = 0;
    for (j = 0; j < delregCount; j++) {
      if (strcmp(keys[i], delreg[j]) == 0) found++;
    }
    if (found != 1) {
      snprintf(detail, cb, "registered key \"%s\" appears %zu times in the delete section", keys[i], found);
      return 0;
    }
  }
  for (i = 0; i < delregCount; i++) {
    for (j = i + 1; j < delregCount; j++) {
      size_t a = strlen(delreg[i]);
      if (a < strlen(delreg[j]) && strncmp(delreg[i], delreg[j], a) == 0 && delreg[j][a] == '\\') {
        snprintf(detail, cb, "parent key \"%s\" before leaf key \"%s\"", delreg[i], delreg[j]);
        return 0;
      }
    }
  }
  snprintf(detail, cb, "5 keys, leaf keys before their parents");
  return 1;
}

/* 运行全部核对，check 逐项收回结果，返回检查项数。 */
unsigned long MjtRegChecks(const char *text, size_t length, MjtRegCheckFn check, void *context)
{
  unsigned long checks = 0;
  MjtRegBlob blob = {NULL, NULL, 0};
  char detail[240];
  int ok;

  detail[0] = 0;
  ok = MjtRegSectionOrder(text, detail, sizeof(detail));
  check(context, "sections", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegAscii(text, length, detail, sizeof(detail));
  if (ok) detail[0] = 0;
  check(context, "ascii", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegLineLength(text, detail, sizeof(detail));
  check(context, "line-length", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegBlobBuild(&blob, detail, sizeof(detail));
  check(context, "blob-size", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegBlobHeader(&blob, detail, sizeof(detail));
  check(context, "blob-header", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegBlobRoundtrip(&blob, detail, sizeof(detail));
  check(context, "blob-roundtrip", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegRuntimeAttributes(detail, sizeof(detail));
  check(context, "runtime-attributes", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegCheckInputTypes(detail, sizeof(detail));
  check(context, "input-types", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegCheckOutputTypes(detail, sizeof(detail));
  check(context, "output-types", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegMftFlagsLines(text, detail, sizeof(detail));
  check(context, "mftflags-lines", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegInprocLines(text, detail, sizeof(detail));
  check(context, "inprocserver32-lines", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegTransformNames(text, detail, sizeof(detail));
  check(context, "transform-name-lines", ok, detail);
  checks++;

  detail[0] = 0;
  ok = MjtRegDelregKeys(text, detail, sizeof(detail));
  check(context, "delreg-keys", ok, detail);
  checks++;

  MjtRegBlobRelease(&blob);
  return checks;
}

/* selftest 的登记适配：MjtCheck 成功时不打印，失败时写一行 check <名>: FAIL <原因>。 */
static void MjtRegCheckToReport(void *context, const char *name, int ok, const char *detail)
{
  MjtCheck((MjtReport *)context, name, ok, "%s", detail);
}

/* 注册用例：生成片段文本，运行 MjtRegChecks 的全部核对。返回新增的失败数。 */
unsigned long MjtRegRun(MjtReport *report)
{
  MjrInfFail fail;
  char *text;
  unsigned long failures_before = report->failures;

  fail.stage[0] = 0;
  fail.hr = E_OUTOFMEMORY;
  text = MjrInfText(&fail);
  if (!text) {
    MjtCheck(report, "fragment", 0, "build fragment %s hr=0x%08lX",
             fail.stage[0] ? fail.stage : "unknown", (unsigned long)fail.hr);
    return report->failures - failures_before;
  }
  (void)MjtRegChecks(text, strlen(text), MjtRegCheckToReport, report);
  free(text);
  return report->failures - failures_before;
}

#endif /* MJPGTEST_REG_H */

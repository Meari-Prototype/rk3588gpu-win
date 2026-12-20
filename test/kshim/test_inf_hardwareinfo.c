// test_inf_hardwareinfo.c：两个 INF 里 HardwareInformation.* 的落点、值名、类型与内容。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// dxgkrnl 回答 D3DKMTQueryAdapterInfo(ADAPTERREGISTRYINFO)（适配器名、芯片名、DAC、BIOS，dxdiag 的那几行）
// 时读的是设备**软件键**上的 `HardwareInformation.*`。HKR 在 AddReg 节里落在哪个键，取决于引用那一节的是哪个节：
// [Gpu_Device.NT] 这类 DDInstall 节引用的，落在 `Control\Class\{4d36e968-…}\000N`（软件键）；`.NT.HW` 节引用的，
// 落在 `Enum\…\Device Parameters`（硬件键）。板上实测：五个值都在硬件键上时这一项仍是 0xC0000033，所以上一轮写在
// [Gpu_Device.NT.HW] 的那一节是错的落点；本轮把它挪到软件键，这个用例把"写值的那一段"从 INF 原文里读出来核对。
//
// 核对五件事（每个 INF 各一遍）：
//   1. 没有 [Gpu_Device.NT.HW] 节（上一轮的落点彻底删掉，不是留着不引用）。
//   2. 引用 [Gpu_HardwareInformation_AddReg] 的 AddReg 行恰好一行，且在 [Gpu_Device.NT] 里（DDInstall 节 → 软件键）。
//   3. 那一节里带 HardwareInformation. 前缀的值名恰好五个。
//   4. AdapterString / ChipType / DacType / BiosString 是 0x00010000（REG_MULTI_SZ）带恰好一个带引号的元素，内容逐字
//      相同；两个 INF 只有 AdapterString 不同（计算专用那一包说自己是计算加速器）。
//   5. qwMemorySize 是 0x000B0001（REG_QWORD）带 8 个字节，按小端读出来等于 driver\dispout_calc.h 的
//      RKG_DISP_APERTURE_SEG_SIZE_READY——驱动报给系统的那一段光圈段。这样 INF 与驱动不能各自漂。
//
// 输入取真实定义：RKG_DISP_APERTURE_SEG_SIZE_READY 由 driver\dispout_calc.h 给出（纯头，不含 ntddk.h 与
// rk3588gpu.h，可进主机单测），所以"显存大小按驱动报给系统的那个"这一条由编译期常量核对，不是另抄一个数。INF 的路径
// 由 __FILE__ 推出（本文件在 <仓库根>\test\kshim\ 下），与运行目录无关；本程序不链接 driver\ 下的源文件。
#include "dispout_calc.h"   // RKG_DISP_APERTURE_SEG_SIZE_READY：驱动报给系统的光圈段大小（纯头）
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INF_DISPLAY "driver\\rk3588gpu.inf"
#define INF_MCDM    "driver\\rk3588gpu-mcdm.inf"
#define HWINFO_SEC  "Gpu_HardwareInformation_AddReg"
#define HWINFO_KEY  "HardwareInformation."

#define NAME_ADAPTER "HardwareInformation.AdapterString"
#define NAME_CHIP    "HardwareInformation.ChipType"
#define NAME_DAC     "HardwareInformation.DacType"
#define NAME_BIOS    "HardwareInformation.BiosString"
#define NAME_QW      "HardwareInformation.qwMemorySize"

#define TYPE_MULTI_SZ 0x00010000u   // REG_MULTI_SZ：四个字符串各一个元素
#define TYPE_QWORD    0x000B0001u   // REG_QWORD：类型号 11 在高 16 位、第 0 位置 1（INF 写其它类型的写法）
#define MAX_LINES     1000          // 两个 INF 各三百多行，留足余量
#define MAX_COLS      512

static unsigned g_Ok, g_Bad;

static void Check(int Cond, const char *Expr, const char *Fmt, ...)
{
  char what[600];
  va_list ap;
  va_start(ap, Fmt);
  vsnprintf(what, sizeof what, Fmt, ap);
  va_end(ap);
  if (Cond) { g_Ok++; printf("  ok   %s\n", what); }
  else { g_Bad++; printf("  FAIL %s: %s\n", what, Expr); }
}
#define CHECK(c, ...) Check((int)!!(c), #c, __VA_ARGS__)

// ---- INF 原文与分节 --------------------------------------------------------------------------------------------------
static char g_Line[MAX_LINES][MAX_COLS];
static int  g_Count;

static int LoadInf(const char *Path)
{
  FILE *f = fopen(Path, "rb");
  int n = 0;

  if (!f) return -1;
  while (n < MAX_LINES && fgets(g_Line[n], MAX_COLS, f)) {
    size_t len = strlen(g_Line[n]);
    while (len && (g_Line[n][len - 1] == '\n' || g_Line[n][len - 1] == '\r')) g_Line[n][--len] = 0;
    n++;
  }
  fclose(f);
  g_Count = n;
  return n;
}

// 行首去空白。
static const char *Trimmed(const char *t)
{
  while (*t == ' ' || *t == '\t') t++;
  return t;
}

// 节的 [Begin, End)：Begin 为节名那一行，End 为下一个节行的下标（没有则文件末）。找不到时回 0。
static int SectionRange(const char *Name, int *Begin, int *End)
{
  size_t Want = strlen(Name);
  int i;

  *Begin = -1;
  *End = g_Count;
  for (i = 0; i < g_Count; i++) {
    const char *t = Trimmed(g_Line[i]);
    if (*Begin < 0) {
      if (t[0] == '[' && _strnicmp(t + 1, Name, Want) == 0 && t[Want + 1] == ']') *Begin = i;
    } else if (t[0] == '[') {
      *End = i;
      return 1;
    }
  }
  return *Begin >= 0;
}

// 取逗号分隔的第 Index 段（0 = 第一段），去首尾空白写进 Out。
static int Field(const char *Line, int Index, char *Out, size_t OutLen)
{
  const char *p = Line;
  const char *e;
  size_t len;
  int i;

  for (i = 0; i < Index; i++) {
    p = strchr(p, ',');
    if (!p) return 0;
    p++;
  }
  e = strchr(p, ',');
  len = e ? (size_t)(e - p) : strlen(p);
  while (len && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
  while (len && (*p == ' ' || *p == '\t')) { p++; len--; }
  if (len + 1 > OutLen) return 0;
  memcpy(Out, p, len);
  Out[len] = 0;
  return 1;
}

// [Gpu_HardwareInformation_AddReg] 里值名逐字相同的那一行：类型、第 4 段起的原文、以及"整段是一个带引号的元素"时
// 那个元素的正文。
typedef struct _ROW {
  int      Count;      // 同名行数，必须恰好 1
  unsigned Type;
  int      Quoted;
  char     Value[128];
  char     Raw[256];
} ROW;

static ROW FindRow(const char *Name)
{
  ROW Row;
  int Begin, End, i, k;

  memset(&Row, 0, sizeof Row);
  if (!SectionRange(HWINFO_SEC, &Begin, &End)) return Row;
  for (i = Begin + 1; i < End; i++) {
    const char *t = Trimmed(g_Line[i]);
    const char *p;
    const char *e;
    char Field2[MAX_COLS];
    char TypeText[64];
    size_t len;

    if (_strnicmp(t, "HKR,,", 5) != 0) continue;
    if (!Field(t, 2, Field2, sizeof Field2)) continue;
    if (_stricmp(Field2, Name) != 0) continue;
    Row.Count++;
    if (!Field(t, 3, TypeText, sizeof TypeText)) continue;
    Row.Type = (unsigned)strtoul(TypeText, NULL, 0);
    // 第 4 段起的整段原文：从第 4 个逗号之后到行尾（去尾空白）。
    p = t;
    for (k = 0; k < 4 && p; k++) {
      e = strchr(p, ',');
      p = e ? e + 1 : NULL;
    }
    if (!p) continue;
    len = strlen(p);
    if (len >= sizeof Row.Raw) len = sizeof Row.Raw - 1;
    memcpy(Row.Raw, p, len);
    Row.Raw[len] = 0;
    while (len && (Row.Raw[len - 1] == ' ' || Row.Raw[len - 1] == '\t')) Row.Raw[--len] = 0;
    // 一个带引号的元素：整段是 "…"，里面没有别的引号。
    len = strlen(Row.Raw);
    if (len >= 2 && Row.Raw[0] == '"' && Row.Raw[len - 1] == '"' && (len == 2 || strchr(Row.Raw + 1, '"') == Row.Raw + len - 1)) {
      size_t n = len - 2;
      if (n >= sizeof Row.Value) n = sizeof Row.Value - 1;
      memcpy(Row.Value, Row.Raw + 1, n);
      Row.Value[n] = 0;
      Row.Quoted = 1;
    }
  }
  return Row;
}

// 一个字符串值：类型、恰好一个带引号的元素、内容逐字相同。
static void CheckString(const char *Tag, const char *Name, const char *Want)
{
  ROW Row = FindRow(Name);

  CHECK(Row.Count == 1, "%s: %s is written exactly once (found %d)", Tag, Name, Row.Count);
  if (Row.Count != 1) return;
  CHECK(Row.Type == TYPE_MULTI_SZ, "%s: %s is REG_MULTI_SZ 0x00010000 (found 0x%08X)", Tag, Name, Row.Type);
  CHECK(Row.Quoted, "%s: %s carries one quoted string", Tag, Name);
  CHECK(strcmp(Row.Value, Want) == 0, "%s: %s is \"%s\" (found \"%s\")", Tag, Name, Want, Row.Value);
}

// qwMemorySize：REG_QWORD，8 个小端字节读出来的值等于驱动报给系统的那一段。INF 的写法是 "00,00,00,40,00,00,00,00"。
static void CheckQword(const char *Tag, unsigned long long Size)
{
  ROW Row = FindRow(NAME_QW);
  const char *p;
  unsigned long long v = 0;
  int Bytes = 0;

  CHECK(Row.Count == 1, "%s: %s is written exactly once (found %d)", Tag, NAME_QW, Row.Count);
  if (Row.Count != 1) return;
  CHECK(Row.Type == TYPE_QWORD, "%s: %s is REG_QWORD 0x000B0001 (found 0x%08X)", Tag, NAME_QW, Row.Type);
  p = Row.Raw;
  while (*p == ' ') p++;
  while (*p) {
    char *Endp = NULL;
    unsigned long b;
    if (!isxdigit((unsigned char)*p)) break;
    b = strtoul(p, &Endp, 16);
    if (Endp == p || b > 0xFFu || Bytes >= 8) { Bytes = -1; break; }
    v |= (unsigned long long)b << (8 * Bytes);
    Bytes++;
    p = Endp;
    while (*p == ' ') p++;
    if (*p == ',') { p++; while (*p == ' ') p++; }
    else break;
  }
  CHECK(Bytes == 8, "%s: %s carries 8 bytes (found %d)", Tag, NAME_QW, Bytes);
  if (Bytes == 8) {
    CHECK(v == Size, "%s: %s is 0x%llX, the aperture segment the driver reports (found 0x%llX)",
          Tag, NAME_QW, Size, v);
  }
}

// 仓库根从 __FILE__ 推：本文件在 <仓库根>\test\kshim\ 下，砍掉最后三段（test、kshim、本文件名）就是仓库根。
// cl 收到的源文件是绝对路径，所以这个推导与运行目录无关。
static int RepoPath(char *Out, size_t OutLen, const char *Rel)
{
  const char *f = __FILE__;
  const char *Sep[64];
  int Count = 0;
  int i;
  size_t n;

  for (i = 0; f[i]; i++) {
    if ((f[i] == '\\' || f[i] == '/') && Count < (int)(sizeof Sep / sizeof Sep[0])) Sep[Count++] = f + i;
  }
  if (Count < 3) return 0;
  n = (size_t)(Sep[Count - 3] - f);
  if (n + strlen(Rel) + 2 > OutLen) return 0;
  memcpy(Out, f, n);
  Out[n] = '\\';
  memcpy(Out + n + 1, Rel, strlen(Rel) + 1);
  return 1;
}

// 一个 INF 的全套核对。
static void CheckInf(const char *Rel, const char *Tag, const char *AdapterString)
{
  char Path[MAX_COLS * 2];
  int Begin, End, i;
  int InDev = 0;
  unsigned Refs = 0;
  unsigned Rows = 0;

  if (!RepoPath(Path, sizeof Path, Rel)) {
    CHECK(0, "%s: the INF path is reached from __FILE__ (%s)", Tag, __FILE__);
    return;
  }
  printf("-- %s\n", Path);
  CHECK(LoadInf(Path) > 0, "%s: the INF is readable", Tag);
  if (g_Count <= 0) return;

  // 1. 上一轮的落点（硬件键）彻底删掉。
  CHECK(!SectionRange("Gpu_Device.NT.HW", &Begin, &End),
        "%s: no [Gpu_Device.NT.HW] section (the hardware key is where dxgkrnl does not read)", Tag);

  // 2. 引用那一节的 AddReg 行恰好一行，且落在 [Gpu_Device.NT] 里。
  for (i = 0; i < g_Count; i++) {
    const char *t = Trimmed(g_Line[i]);
    if (_strnicmp(t, "AddReg", 6) == 0 && strstr(t, HWINFO_SEC)) Refs++;
  }
  CHECK(Refs == 1, "%s: exactly one AddReg line refers to [%s] (found %u)", Tag, HWINFO_SEC, Refs);
  if (SectionRange("Gpu_Device.NT", &Begin, &End)) {
    for (i = Begin + 1; i < End; i++) {
      const char *t = Trimmed(g_Line[i]);
      if (_strnicmp(t, "AddReg", 6) == 0 && strstr(t, HWINFO_SEC)) InDev = 1;
    }
  }
  CHECK(InDev, "%s: the AddReg reference sits inside [Gpu_Device.NT], so HKR is the adapter software key", Tag);

  // 3. 那一节里带 HardwareInformation. 前缀的值名恰好五个。
  if (SectionRange(HWINFO_SEC, &Begin, &End)) {
    for (i = Begin + 1; i < End; i++) {
      const char *t = Trimmed(g_Line[i]);
      if (_strnicmp(t, "HKR,,", 5) == 0 && _strnicmp(t + 5, HWINFO_KEY, strlen(HWINFO_KEY)) == 0) Rows++;
    }
    CHECK(Rows == 5, "%s: [%s] writes the five HardwareInformation values (found %u)", Tag, HWINFO_SEC, Rows);
  } else {
    CHECK(0, "%s: [%s] exists", Tag, HWINFO_SEC);
  }

  // 4. 五个值各自的名字、类型与内容。
  CheckString(Tag, NAME_ADAPTER, AdapterString);
  CheckString(Tag, NAME_CHIP, "Mali-G610 MC4");
  CheckString(Tag, NAME_DAC, "Internal");
  CheckString(Tag, NAME_BIOS, "mali_csffw.bin");
  CheckQword(Tag, (unsigned long long)RKG_DISP_APERTURE_SEG_SIZE_READY);
}

int main(void)
{
  setvbuf(stdout, NULL, _IONBF, 0);
  printf("test_inf_hardwareinfo: HardwareInformation.* lands on the adapter software key, with the driver's own values\n");
  CheckInf(INF_DISPLAY, "display", "RK3588 Mali-G610 GPU");
  CheckInf(INF_MCDM, "mcdm", "RK3588 GPU Compute Accelerator (MCDM)");
  printf("test_inf_hardwareinfo: %u ok, %u FAIL\n", g_Ok, g_Bad);
  printf("RESULT: %s\n", g_Bad ? "FAIL" : "PASS");
  return g_Bad ? 1 : 0;
}

// dxgprobe.c：WSL 来宾里的 /dev/dxg 与 libdxcore 探针。
//
// 用途：在 WSL 里确认 libdxcore 能按 Windows 的 D3DKMT 接口枚举适配器、查询适配器信息，
// 并把每个适配器的 LUID、类型位、驱动版本、名字、驱动库路径与 Vulkan/OpenGL 驱动名
// 按固定格式打出来，供宿主侧脚本（tools\wsl\wsl-probe.ps1）解析。
// 边界：只读查询。只有 -device 时对 RenderSupported 的适配器建一个设备再立即销毁，
// 不建分配、不提交、不发 Escape。-enum3 另用 D3DKMTEnumAdapters3 枚举一遍并与
// EnumAdapters2 的结果按 LUID 对照（ENUM3 行）。不操作开发板，不下载任何东西。
//
// Linux 上没有 d3dkmthk.h（libdxcore 直接导出的就是 Windows 的 D3DKMT* 入口），
// 所以本文件按 SDK 头自己声明用到的结构，宽度照 Windows 的 64 位 ABI：
//   ULONG/UINT/D3DKMT_HANDLE 32 位，HANDLE 与指针 64 位，NTSTATUS 32 位有符号，
//   LUID = 两个 32 位。WCHAR 是例外：WSL 的 libdxcore 按 wchar_t（4 字节）收字符串
//   结构，详见下方 WCHAR 处的注释。
// 非 Windows 的 4 字节 WCHAR 布局见 SDK 头的说明 [SDK: shared/d3dukmdt.h]；
// 本机 libdxcore 的结构大小校验与 QUERYREGISTRY 的输出偏移见反汇编（reference.md 的"结构布局"一节）。
//
// 用法：dxgprobe [-device] [-enum3] [-h]
// 输出全是英文，每行一个事实；格式与退出码见
// docs/virtualization/linux-guest/wsl-probe/reference.md。
// 末行：RESULT libdxcore=<0|1> dxg=<0|1> adapters=<n> rk3588=<n> exit=<n>
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari

#include <dlfcn.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* ---------------- 按 SDK 头声明的类型与结构 ---------------- */

typedef uint32_t UINT;
typedef uint32_t ULONG;
typedef int32_t  BOOL;
typedef uint32_t D3DKMT_HANDLE; /* [SDK: shared/d3dukmdt.h] */
typedef int32_t  NTSTATUS;
typedef uint64_t ULONGLONG;

/* WCHAR：Windows 上是 16 位，libdxcore 的 Linux 版用 wchar_t（本机 4 字节）。
 * 实测这个 libdxcore 按 4 字节 WCHAR 校验结构大小：ADAPTERREGISTRYINFO 4160、
 * DRIVER_DESCRIPTION 16384、NODEMETADATA 142、QUERYREGISTRY_INFO 1072；按 Windows
 * 的 16 位布局（2080/8192/78/552）调用时回 0xC000000D（STATUS_INVALID_PARAMETER）。
 * 依据见 docs/virtualization/linux-guest/wsl-probe/reference.md 的"结构布局"一节。
 * 字段顺序与名字仍照 SDK 头，只有 WCHAR 的宽度按 Linux 版来。 */
typedef wchar_t WCHAR;

#define MAX_PATH_UNITS 260      /* MAX_PATH [SDK: shared/minwindef.h] */

/* [SDK: um/winnt.h]。两个 32 位，不能按 Linux 的顺序当 64 位用 */
typedef struct {
   uint32_t LowPart;
   int32_t  HighPart;
} LUID;

/* [SDK: shared/d3dkmthk.h]：4 + 8 + 4 + 4 = 20，align 4 */
typedef struct {
   D3DKMT_HANDLE hAdapter;
   LUID          AdapterLuid;      /* offset 4 */
   ULONG         NumOfSources;     /* offset 12 */
   BOOL          bPrecisePresentRegionsPreferred; /* offset 16 */
} D3DKMT_ADAPTERINFO;

/* [SDK: shared/d3dkmthk.h]：ULONG 4 + 4 填充 + 指针 8 = 16 */
typedef struct {
   ULONG                NumAdapters;
   D3DKMT_ADAPTERINFO  *pAdapters;  /* offset 8 */
} D3DKMT_ENUMADAPTERS2;

/* [SDK: shared/d3dkmthk.h]：Filter 是 64 位的位域联合体 D3DKMT_ENUMADAPTERS_FILTER
 * （位 0 IncludeComputeOnly、位 1 IncludeDisplayOnly），8 + ULONG 4 + 4 填充 + 指针 8 = 24 */
typedef struct {
   uint64_t             Filter;
   ULONG                NumAdapters;   /* offset 8 */
   D3DKMT_ADAPTERINFO  *pAdapters;     /* offset 16 */
} D3DKMT_ENUMADAPTERS3;

#define ENUM3_INCLUDE_COMPUTE_ONLY 0x1ull
#define ENUM3_INCLUDE_DISPLAY_ONLY 0x2ull

/* [SDK: shared/d3dkmthk.h] */
typedef struct {
   D3DKMT_HANDLE hAdapter;
} D3DKMT_CLOSEADAPTER;

/* [SDK: shared/d3dkmthk.h]：4 + 4 + 指针 8 + 4 + 4 填充 = 24 */
typedef struct {
   D3DKMT_HANDLE  hAdapter;
   uint32_t       Type;              /* KMTQUERYADAPTERINFOTYPE，4 字节 */
   void          *pPrivateDriverData; /* offset 8 */
   UINT           PrivateDriverDataSize; /* offset 16 */
} D3DKMT_QUERYADAPTERINFO;

/* [SDK: shared/d3dkmthk.h]：一个 32 位位域联合体 */
typedef struct {
   union {
      struct {
         UINT RenderSupported        : 1;
         UINT DisplaySupported       : 1;
         UINT SoftwareDevice         : 1;
         UINT PostDevice             : 1;
         UINT HybridDiscrete         : 1;
         UINT HybridIntegrated       : 1;
         UINT IndirectDisplayDevice  : 1;
         UINT Paravirtualized        : 1;
         UINT ACGSupported           : 1;
         UINT SupportSetTimingsFromVidPn : 1;
         UINT Detachable             : 1;
         UINT ComputeOnly            : 1;
         UINT Prototype              : 1;
         UINT RuntimePowerManagement : 1;
         UINT Reserved               : 18;
      };
      UINT Value;
   };
} D3DKMT_ADAPTERTYPE;

/* [SDK: shared/d3dkmthk.h]：4 个 WCHAR[MAX_PATH]。Windows（16 位 WCHAR）
 * 是 2080 字节；libdxcore 的 Linux 版要 4 个 4 字节 WCHAR = 4160 字节。 */
typedef struct {
   WCHAR AdapterString[MAX_PATH_UNITS];
   WCHAR BiosString[MAX_PATH_UNITS];
   WCHAR DacType[MAX_PATH_UNITS];
   WCHAR ChipType[MAX_PATH_UNITS];
} D3DKMT_ADAPTERREGISTRYINFO;

/* [SDK: shared/d3dkmthk.h]：3 个 ULONGLONG = 24 */
typedef struct {
   ULONGLONG DedicatedVideoMemorySize;
   ULONGLONG DedicatedSystemMemorySize;
   ULONGLONG SharedSystemMemorySize;
} D3DKMT_SEGMENTSIZEINFO;

/* [SDK: shared/d3dkmthk.h]：WCHAR[4096]。Windows 是 8192 字节，
 * libdxcore 的 Linux 版要 16384 字节（4 字节 WCHAR）。 */
typedef struct {
   WCHAR DriverDescription[4096];
} D3DKMT_DRIVER_DESCRIPTION;

/* [SDK: shared/d3dkmdt.h] 引擎类型；数值照 SDK 的排列 */
enum {
   DXGK_ENGINE_TYPE_OTHER = 0,
   DXGK_ENGINE_TYPE_3D = 1,
   DXGK_ENGINE_TYPE_VIDEO_DECODE = 2,
   DXGK_ENGINE_TYPE_VIDEO_ENCODE = 3,
   DXGK_ENGINE_TYPE_VIDEO_PROCESSING = 4,
   DXGK_ENGINE_TYPE_SCENE_ASSEMBLY = 5,
   DXGK_ENGINE_TYPE_COPY = 6,
   DXGK_ENGINE_TYPE_OVERLAY = 7,
   DXGK_ENGINE_TYPE_CRYPTO = 8,
   DXGK_ENGINE_TYPE_VIDEO_CODEC = 9,
};

/* [SDK: shared/d3dkmdt.h]：SDK 头在 pack(1) 段里（d3dkmdt.h），
 * 4 + WCHAR[32] + 4 + 1 + 1。Windows 是 74 字节；Linux 版 4 字节 WCHAR 是 138 字节。 */
typedef struct __attribute__((packed)) {
   uint32_t EngineType;               /* DXGK_ENGINE_TYPE，4 字节 */
   WCHAR    FriendlyName[32];         /* DXGK_MAX_METADATA_NAME_LENGTH [SDK: shared/d3dkmdt.h] */
   uint32_t Flags;                    /* DXGK_NODEMETADATA_FLAGS.Value */
   uint8_t  GpuMmuSupported;
   uint8_t  IoMmuSupported;
} DXGK_NODEMETADATA;

/* [SDK: shared/d3dkmdt.h]：4 + NodeData。Windows 是 78 字节；
 * Linux 版 4 字节 WCHAR 是 142 字节（libdxcore 按 142 校验，见上文 WCHAR 注释）。 */
typedef struct __attribute__((packed)) {
   UINT             NodeOrdinalAndAdapterIndex; /* 低 16 位是节点序号，高 16 位是物理适配器序号 */
   DXGK_NODEMETADATA NodeData;                  /* offset 4 */
} D3DKMT_NODEMETADATA;

/* [SDK: shared/d3dukmdt.h]：
 * 4 QueryType + 4 QueryFlags + ValueName + 4 ValueType + 4 PhysicalAdapterIndex
 * + 4 OutputValueSize + 4 Status + 联合体。Windows（16 位 WCHAR）是 552 字节；
 * Linux 版 ValueName 是 4 字节 WCHAR × 260 = 1040 字节，总大小 1072：
 *   0 QueryType、4 QueryFlags、8 ValueName、1048 ValueType、1052 PhysicalAdapterIndex、
 *   1056 OutputValueSize、1060 Status、1064 联合体（8 字节对齐），共 1072。
 * libdxcore 按 1072 校验；它把 (PrivateDriverDataSize - 1072) / 2 当内核侧输出空位。 */
typedef struct {
   uint32_t QueryType;                /* D3DDDI_QUERYREGISTRY_TYPE */
   uint32_t QueryFlags;               /* D3DDDI_QUERYREGISTRY_FLAGS.Value */
   WCHAR    ValueName[MAX_PATH_UNITS];
   uint32_t ValueType;
   uint32_t PhysicalAdapterIndex;
   uint32_t OutputValueSize;
   uint32_t Status;                   /* D3DDDI_QUERYREGISTRY_STATUS */
   union {
      uint32_t OutputDword;
      uint64_t OutputQword;
      WCHAR    OutputString[1];
      uint8_t  OutputBinary[1];
   };
} D3DDDI_QUERYREGISTRY_INFO;

/* [SDK: shared/d3dkmthk.h]：联合体 8 + 4 + 4 + 8 + 4(+4) + 8 + 4(+4) + 8 + 4(+4) = 64 */
typedef struct {
   union {
      D3DKMT_HANDLE hAdapter;
      void         *pAdapter;
   };
   uint32_t Flags;                    /* D3DKMT_CREATEDEVICEFLAGS，4 字节 */
   D3DKMT_HANDLE hDevice;             /* offset 12 */
   void         *pCommandBuffer;      /* offset 16，D3D10 兼容字段 */
   UINT          CommandBufferSize;   /* offset 24 */
   void         *pAllocationList;     /* offset 32 */
   UINT          AllocationListSize;  /* offset 40 */
   void         *pPatchLocationList;  /* offset 48 */
   UINT          PatchLocationListSize; /* offset 56 */
} D3DKMT_CREATEDEVICE;

/* [SDK: shared/d3dkmthk.h] */
typedef struct {
   D3DKMT_HANDLE hDevice;
} D3DKMT_DESTROYDEVICE;

/* 查询类型 [SDK: shared/d3dkmthk.h] */
enum {
   KMTQAITYPE_GETSEGMENTSIZE      = 3,
   KMTQAITYPE_ADAPTERREGISTRYINFO = 8,
   KMTQAITYPE_DRIVERVERSION       = 13,
   KMTQAITYPE_ADAPTERTYPE         = 15,
   KMTQAITYPE_NODEMETADATA        = 25,
   KMTQAITYPE_QUERYREGISTRY       = 48,
   KMTQAITYPE_DRIVER_DESCRIPTION  = 65,
};

/* 注册表查询的键与值类型 [SDK: shared/d3dukmdt.h] */
enum {
   D3DDDI_QUERYREGISTRY_ADAPTERKEY      = 1,
   D3DDDI_QUERYREGISTRY_DRIVERSTOREPATH = 2,
};
enum {
   QUERYREGISTRY_STATUS_SUCCESS           = 0,
   QUERYREGISTRY_STATUS_BUFFER_OVERFLOW   = 1,
};
#define REG_SZ        1
#define REG_MULTI_SZ  7

/* 编译期核对大小与关键字段偏移。x86_64 与 aarch64 都是 LP64，布局相同；
 * 数值按上面的布局手算（Windows 的 16 位 WCHAR 数值写在注释里作对照）。 */
_Static_assert(sizeof(WCHAR) == 4, "libdxcore Linux ABI uses 4-byte wchar_t");
_Static_assert(sizeof(LUID) == 8, "LUID must be 8 bytes");
_Static_assert(offsetof(LUID, HighPart) == 4, "LUID.HighPart offset");
_Static_assert(sizeof(D3DKMT_ADAPTERINFO) == 20, "D3DKMT_ADAPTERINFO must be 20 bytes");
_Static_assert(offsetof(D3DKMT_ADAPTERINFO, AdapterLuid) == 4, "AdapterLuid offset");
_Static_assert(offsetof(D3DKMT_ADAPTERINFO, NumOfSources) == 12, "NumOfSources offset");
_Static_assert(sizeof(D3DKMT_ENUMADAPTERS2) == 16, "D3DKMT_ENUMADAPTERS2 must be 16 bytes");
_Static_assert(offsetof(D3DKMT_ENUMADAPTERS2, pAdapters) == 8, "pAdapters offset");
_Static_assert(sizeof(D3DKMT_ENUMADAPTERS3) == 24, "D3DKMT_ENUMADAPTERS3 must be 24 bytes");
_Static_assert(offsetof(D3DKMT_ENUMADAPTERS3, NumAdapters) == 8, "ENUMADAPTERS3 NumAdapters offset");
_Static_assert(offsetof(D3DKMT_ENUMADAPTERS3, pAdapters) == 16, "ENUMADAPTERS3 pAdapters offset");
_Static_assert(sizeof(D3DKMT_QUERYADAPTERINFO) == 24, "QUERYADAPTERINFO must be 24 bytes");
_Static_assert(offsetof(D3DKMT_QUERYADAPTERINFO, pPrivateDriverData) == 8, "private data offset");
_Static_assert(offsetof(D3DKMT_QUERYADAPTERINFO, PrivateDriverDataSize) == 16, "size offset");
_Static_assert(sizeof(D3DKMT_ADAPTERTYPE) == 4, "ADAPTERTYPE must be 4 bytes");
/* 4160：libdxcore 要的大小；Windows 的 16 位 WCHAR 是 2080 */
_Static_assert(sizeof(D3DKMT_ADAPTERREGISTRYINFO) == 4160, "ADAPTERREGISTRYINFO must be 4160 bytes");
_Static_assert(offsetof(D3DKMT_ADAPTERREGISTRYINFO, ChipType) == 3120, "ChipType offset");
_Static_assert(sizeof(D3DKMT_SEGMENTSIZEINFO) == 24, "SEGMENTSIZEINFO must be 24 bytes");
/* 16384：libdxcore 要的大小；Windows 是 8192 */
_Static_assert(sizeof(D3DKMT_DRIVER_DESCRIPTION) == 16384, "DRIVER_DESCRIPTION must be 16384 bytes");
/* 138/142：libdxcore 要的大小；Windows 是 74/78（SDK 用 pack(1)） */
_Static_assert(sizeof(DXGK_NODEMETADATA) == 138, "DXGK_NODEMETADATA must be 138 bytes");
_Static_assert(sizeof(D3DKMT_NODEMETADATA) == 142, "D3DKMT_NODEMETADATA must be 142 bytes");
_Static_assert(offsetof(D3DKMT_NODEMETADATA, NodeData) == 4, "NodeData offset");
_Static_assert(offsetof(DXGK_NODEMETADATA, FriendlyName) == 4, "FriendlyName offset");
_Static_assert(offsetof(DXGK_NODEMETADATA, Flags) == 132, "Flags offset");
_Static_assert(offsetof(DXGK_NODEMETADATA, GpuMmuSupported) == 136, "GpuMmuSupported offset");
/* 1072：libdxcore 要的大小；Windows 是 552 */
_Static_assert(sizeof(D3DDDI_QUERYREGISTRY_INFO) == 1072, "QUERYREGISTRY_INFO must be 1072 bytes");
_Static_assert(offsetof(D3DDDI_QUERYREGISTRY_INFO, ValueType) == 1048, "ValueType offset");
_Static_assert(offsetof(D3DDDI_QUERYREGISTRY_INFO, PhysicalAdapterIndex) == 1052, "adapter index offset");
_Static_assert(offsetof(D3DDDI_QUERYREGISTRY_INFO, OutputValueSize) == 1056, "OutputValueSize offset");
_Static_assert(offsetof(D3DDDI_QUERYREGISTRY_INFO, Status) == 1060, "Status offset");
_Static_assert(offsetof(D3DDDI_QUERYREGISTRY_INFO, OutputString) == 1064, "OutputString offset");
_Static_assert(sizeof(D3DKMT_CREATEDEVICE) == 64, "CREATEDEVICE must be 64 bytes");
_Static_assert(offsetof(D3DKMT_CREATEDEVICE, hDevice) == 12, "hDevice offset");
_Static_assert(offsetof(D3DKMT_CREATEDEVICE, pCommandBuffer) == 16, "pCommandBuffer offset");
_Static_assert(offsetof(D3DKMT_CREATEDEVICE, PatchLocationListSize) == 56, "PatchLocationListSize offset");

/* ---------------- libdxcore 的入口 ---------------- */

typedef NTSTATUS (*pfn_enum_adapters2)(const D3DKMT_ENUMADAPTERS2 *);
typedef NTSTATUS (*pfn_enum_adapters3)(D3DKMT_ENUMADAPTERS3 *);
typedef NTSTATUS (*pfn_query_adapter_info)(const D3DKMT_QUERYADAPTERINFO *);
typedef NTSTATUS (*pfn_create_device)(D3DKMT_CREATEDEVICE *);
typedef NTSTATUS (*pfn_destroy_device)(const D3DKMT_DESTROYDEVICE *);
typedef NTSTATUS (*pfn_close_adapter)(const D3DKMT_CLOSEADAPTER *);

/* ---------------- 小工具 ---------------- */

/* dlsym 失败时的原因串；dlerror() 正常应有值。 */
static const char *dl_err(void)
{
   const char *err = dlerror();

   return err != NULL ? err : "(unknown)";
}

/* UTF-8 转换。驱动名与描述都在 BMP 里，代理对按 '?' 处理。 */
static void utf16_to_utf8(char *dst, size_t cap, const WCHAR *src, size_t units)
{
   size_t i, used = 0;

   if (cap == 0)
      return;
   for (i = 0; i < units && src[i] != 0; i++) {
      uint32_t cp = (uint32_t)src[i];
      size_t need;

      if (cp >= 0xD800 && cp <= 0xDFFF)
         cp = '?';
      need = cp < 0x80 ? 1 : cp < 0x800 ? 2 : 3;
      if (used + need + 1 > cap)
         break;
      if (need == 1) {
         dst[used++] = (char)cp;
      } else if (need == 2) {
         dst[used++] = (char)(0xC0 | (cp >> 6));
         dst[used++] = (char)(0x80 | (cp & 0x3F));
      } else {
         dst[used++] = (char)(0xE0 | (cp >> 12));
         dst[used++] = (char)(0x80 | ((cp >> 6) & 0x3F));
         dst[used++] = (char)(0x80 | (cp & 0x3F));
      }
   }
   dst[used] = '\0';
}

/* 有界追加，超长时截断，不留半个字符。 */
static void out_add(char *out, size_t cap, size_t *used, const char *fmt, ...)
{
   va_list ap;
   int n;

   if (*used + 1 >= cap)
      return;
   va_start(ap, fmt);
   n = vsnprintf(out + *used, cap - *used, fmt, ap);
   va_end(ap);
   if (n < 0)
      return;
   if ((size_t)n >= cap - *used)
      *used = cap - 1;
   else
      *used += (size_t)n;
}

/* ADAPTERREGISTRYINFO 的读数汇总。用途：切片要分得清"只有本驱动失败"还是"都失败"——
 * 板上的 WSL 往往只给出本 GPU 一个适配器，于是 EnumAdapters3 才给出的那一个（计算专用、
 * 显示专用）也要各查一次：有它而成功 = 只有本驱动失败；有它而同样失败 = libdxcore 或系统
 * 这一路都不答；一个都没有 = 这次没有对照（ours=n-a 只说明没有本 GPU）。
 * ours：认出本 GPU（RK3588）的那个适配器的查询结果，1 成功、0 失败、-1 没有本 GPU。
 * other_ok / other_bad：其余适配器（EnumAdapters2 里除本 GPU 的，加只有 EnumAdapters3 给出的）。 */
typedef struct {
   unsigned queried;
   unsigned ok;
   unsigned bad;
   unsigned other_ok;
   unsigned other_bad;
   int      ours;
} REGISTRY_TALLY;

/* 一次 QueryAdapterInfo。 */
static NTSTATUS query_adapter(pfn_query_adapter_info qai, D3DKMT_HANDLE h,
                              uint32_t type, void *data, uint32_t size)
{
   D3DKMT_QUERYADAPTERINFO q;

   memset(&q, 0, sizeof q);
   q.hAdapter = h;
   q.Type = type;
   q.pPrivateDriverData = data;
   q.PrivateDriverDataSize = size;
   return qai(&q);
}

/* 一个适配器的 ADAPTERREGISTRYINFO 读数，一行写一条事实。返回 1 查询成功、0 失败。
 * tag 是行首的额外前缀（EnumAdapters3 的那一趟写 "ENUM3 "），index 与该趟的序号一致。
 * 成功行按 SDK 的四个字符串写 adapter 与 chip；失败行带上 LUID，便于和同一次运行的其他行对上：
 *   <tag>ADAPTER <i> ADAPTERREGISTRYINFO nt=<NTSTATUS> adapter="<名字>" chip="<芯片名>"
 *   <tag>ADAPTER <i> LUID=<LUID> ADAPTERREGISTRYINFO nt=<NTSTATUS> */
static int registry_info_line(pfn_query_adapter_info qai, D3DKMT_HANDLE h,
                              const char *tag, unsigned index, const char *luid_text)
{
   D3DKMT_ADAPTERREGISTRYINFO registry;
   NTSTATUS nt;

   memset(&registry, 0, sizeof registry);
   nt = query_adapter(qai, h, KMTQAITYPE_ADAPTERREGISTRYINFO, &registry, sizeof registry);
   if (nt == 0) {
      char adapter_name[512] = "";
      char chip_name[512] = "";

      utf16_to_utf8(adapter_name, sizeof adapter_name, registry.AdapterString, MAX_PATH_UNITS);
      utf16_to_utf8(chip_name, sizeof chip_name, registry.ChipType, MAX_PATH_UNITS);
      printf("%sADAPTER %u ADAPTERREGISTRYINFO nt=0x%08X adapter=\"%s\" chip=\"%s\"\n",
             tag, index, 0u, adapter_name, chip_name);
      return 1;
   }
   printf("%sADAPTER %u LUID=%s ADAPTERREGISTRYINFO nt=0x%08X\n",
          tag, index, luid_text, (unsigned)nt);
   return 0;
}

/* 汇总行：切片与宿主侧脚本都从这一行读对照结论。 */
static void print_registry_tally(const REGISTRY_TALLY *t)
{
   printf("ADAPTERREGISTRYINFO RESULT queried=%u ok=%u bad=%u ours=%s other_ok=%u other_bad=%u\n",
          t->queried, t->ok, t->bad,
          t->ours < 0 ? "n-a" : (t->ours != 0 ? "ok" : "bad"),
          t->other_ok, t->other_bad);
}

/* D3DDDI_QUERYREGISTRY_INFO 的联合体从 offset 1064 起，结构大小 1072。
 * libdxcore 把多给的缓冲的一半当内核侧输出空位；长度不够时按回给的
 * OutputValueSize 再查一次（第二趟）。 */
static NTSTATUS registry_query(pfn_query_adapter_info qai, D3DKMT_HANDLE h,
                               uint32_t query_type, const char *value_name,
                               uint32_t value_type, char *out, size_t cap,
                               char *first, size_t first_cap,
                               uint32_t *status_out, uint32_t *size_out)
{
   size_t base = sizeof(D3DDDI_QUERYREGISTRY_INFO);
   size_t total = base + 4096;
   D3DDDI_QUERYREGISTRY_INFO *info;
   NTSTATUS nt = -1;
   unsigned attempt;

   if (cap > 0)
      out[0] = '\0';
   if (first != NULL && first_cap > 0)
      first[0] = '\0';
   *status_out = 0;
   *size_out = 0;
   info = (D3DDDI_QUERYREGISTRY_INFO *)calloc(1, total);
   if (info == NULL)
      return -1;

   info->QueryType = query_type;
   info->QueryFlags = 0;
   info->ValueType = value_type;
   info->PhysicalAdapterIndex = 0;
   if (value_name != NULL) {
      size_t i;
      for (i = 0; value_name[i] != '\0' && i + 1 < MAX_PATH_UNITS; i++)
         info->ValueName[i] = (WCHAR)(unsigned char)value_name[i];
      info->ValueName[i] = 0;
   }

   /* 最多两趟：第一趟用 4 KiB 的空位，第二趟按回给的长度来。 */
   for (attempt = 0; attempt < 2; attempt++) {
      nt = query_adapter(qai, h, KMTQAITYPE_QUERYREGISTRY, info, (uint32_t)total);
      *status_out = info->Status;
      *size_out = info->OutputValueSize;
      if (nt != 0 || info->Status != QUERYREGISTRY_STATUS_BUFFER_OVERFLOW)
         break;
      if (attempt == 1)
         break;
      total = base + (size_t)info->OutputValueSize + 2;
      {
         D3DDDI_QUERYREGISTRY_INFO *bigger =
            (D3DDDI_QUERYREGISTRY_INFO *)realloc(info, total);
         if (bigger == NULL) {
            free(info);
            return -1;
         }
         info = bigger;
      }
   }

   if (nt == 0 && info->Status == QUERYREGISTRY_STATUS_SUCCESS &&
       info->OutputValueSize > 0) {
      size_t used = 0;
      size_t units = info->OutputValueSize / sizeof(WCHAR);
      const WCHAR *s = info->OutputString;

      if (value_type == REG_MULTI_SZ && cap > 0) {
         size_t i = 0;
         int is_first = 1;

         out_add(out, cap, &used, "[");
         while (i < units && s[i] != 0) {
            char item[512];
            size_t j = i;

            while (j < units && s[j] != 0)
               j++;
            utf16_to_utf8(item, sizeof item, s + i, j - i);
            out_add(out, cap, &used, "%s\"%s\"", is_first ? "" : ",", item);
            is_first = 0;
            i = j + 1;
         }
         out_add(out, cap, &used, "]");
      } else if (cap > 0) {
         utf16_to_utf8(out, cap, s, units);
      }
      /* 第一个值单独给一份：驱动库路径的目录靠它推。 */
      if (first != NULL && first_cap > 0)
         utf16_to_utf8(first, first_cap, s, units);
   }

   free(info);
   return nt;
}

/* 读适配器键下的一个驱动名值并打一行 ADAPTERKEY。
 * 先按 REG_SZ 查，失败再按 REG_MULTI_SZ 查（OpenCL ICD 加载器 D3DKMT 那条路的顺序；
 * Vulkan 加载器顺序相反，先 REG_MULTI_SZ），INF 写成哪种类型都能读到。给的类型与值的类型不同时查询失败（电脑的 WSL 实测返回
 * 0xC000000D），所以成功的那一次所用的类型就是值的类型，写在 type= 里。
 * 两次都失败时写出两次的 nt 与 status。
 * path 收到第一个字符串（失败时为空串）。 */
static void query_driver_name(pfn_query_adapter_info qai, D3DKMT_HANDLE h, unsigned index,
                              const char *luid_text, const char *value_name,
                              char *path, size_t path_cap)
{
   char values[2048];
   uint32_t sz_status = 0, sz_size = 0, multi_status = 0, multi_size = 0;
   NTSTATUS sz_nt, multi_nt;

   sz_nt = registry_query(qai, h, D3DDDI_QUERYREGISTRY_ADAPTERKEY, value_name, REG_SZ,
                          NULL, 0, path, path_cap, &sz_status, &sz_size);
   if (sz_nt == 0 && sz_status == QUERYREGISTRY_STATUS_SUCCESS) {
      printf("ADAPTER %u LUID=%s ADAPTERKEY %s type=REG_SZ nt=0x%08X status=%u size=%u"
             " values=[\"%s\"]\n", index, luid_text, value_name, 0u, sz_status, sz_size, path);
      return;
   }

   multi_nt = registry_query(qai, h, D3DDDI_QUERYREGISTRY_ADAPTERKEY, value_name,
                             REG_MULTI_SZ, values, sizeof values, path, path_cap,
                             &multi_status, &multi_size);
   if (multi_nt == 0 && multi_status == QUERYREGISTRY_STATUS_SUCCESS) {
      printf("ADAPTER %u LUID=%s ADAPTERKEY %s type=REG_MULTI_SZ nt=0x%08X status=%u size=%u"
             " values=%s\n", index, luid_text, value_name, 0u, multi_status, multi_size, values);
      return;
   }

   printf("ADAPTER %u LUID=%s ADAPTERKEY %s type=none sz_nt=0x%08X sz_status=%u"
          " multi_nt=0x%08X multi_status=%u\n", index, luid_text, value_name,
          (unsigned)sz_nt, sz_status, (unsigned)multi_nt, multi_status);
}

static const char *wddm_name(int32_t version)
{
   switch (version) {
   case 1000: return "1.0";
   case 1102: return "1.1-pre";
   case 1105: return "1.1";
   case 1200: return "1.2";
   case 1300: return "1.3";
   case 2000: return "2.0";
   case 2100: return "2.1";
   case 2200: return "2.2";
   case 2300: return "2.3";
   case 2400: return "2.4";
   case 2500: return "2.5";
   case 2600: return "2.6";
   case 2700: return "2.7";
   case 2800: return "2.8";
   case 2900: return "2.9";
   case 3000: return "3.0";
   case 3100: return "3.1";
   case 3200: return "3.2";
   default:   return "unknown";
   }
}

static const char *engine_name(uint32_t engine)
{
   switch (engine) {
   case DXGK_ENGINE_TYPE_OTHER:            return "other";
   case DXGK_ENGINE_TYPE_3D:               return "3d";
   case DXGK_ENGINE_TYPE_VIDEO_DECODE:     return "video-decode";
   case DXGK_ENGINE_TYPE_VIDEO_ENCODE:     return "video-encode";
   case DXGK_ENGINE_TYPE_VIDEO_PROCESSING: return "video-processing";
   case DXGK_ENGINE_TYPE_SCENE_ASSEMBLY:   return "scene-assembly";
   case DXGK_ENGINE_TYPE_COPY:             return "copy";
   case DXGK_ENGINE_TYPE_OVERLAY:          return "overlay";
   case DXGK_ENGINE_TYPE_CRYPTO:           return "crypto";
   case DXGK_ENGINE_TYPE_VIDEO_CODEC:      return "video-codec";
   default:                                return "unknown";
   }
}

/* ADAPTERTYPE 的位名。位序照 [SDK: shared/d3dkmthk.h]（WDDM 2.9 布局）。 */
static const struct {
   unsigned    bit;
   const char *name;
} adapter_type_bits[] = {
   { 0,  "RenderSupported" },
   { 1,  "DisplaySupported" },
   { 2,  "SoftwareDevice" },
   { 3,  "PostDevice" },
   { 4,  "HybridDiscrete" },
   { 5,  "HybridIntegrated" },
   { 6,  "IndirectDisplayDevice" },
   { 7,  "Paravirtualized" },
   { 8,  "ACGSupported" },
   { 9,  "SupportSetTimingsFromVidPn" },
   { 10, "Detachable" },
   { 11, "ComputeOnly" },
   { 12, "Prototype" },
   { 13, "RuntimePowerManagement" },
};

static void format_adapter_type_bits(char *out, size_t cap, uint32_t value)
{
   size_t used = 0;
   size_t i;
   int first = 1;

   out[0] = '\0';
   for (i = 0; i < sizeof adapter_type_bits / sizeof adapter_type_bits[0]; i++) {
      if ((value & (1u << adapter_type_bits[i].bit)) == 0)
         continue;
      out_add(out, cap, &used, "%s%s", first ? "" : ",", adapter_type_bits[i].name);
      first = 0;
   }
   if (first)
      out_add(out, cap, &used, "-");
}

/* 本 GPU 的判定：驱动描述含 RK3588，或驱动库路径含 rk3588gpu.inf。
 * 不用适配器名：WSL 的 libdxcore 对 ADAPTERREGISTRYINFO 回 0xC0000033，适配器名取不到；
 * 板上拿得到的是驱动描述与 Vulkan 驱动名路径。
 * 三处都看，任一成立即算：驱动描述（INF 现行的说明是 "RK3588 GPU"，旧驱动包是 "RK3588 Mali-G610 GPU"
 * 与 "RK3588 Mali-G610 GPU (WDDM render-only)"，都含 RK3588）；
 * Vulkan 驱动名路径（板上目录名带 rk3588gpu.inf）；驱动库目录（DRIVERSTOREPATH 回值时的旧规则，
 * 目录名里同样带 rk3588gpu.inf，Vulkan 路径取不到时靠这一条识别为本 GPU）。 */
static int is_our_adapter(const char *driver_description, const char *vulkan_path,
                          const char *driver_store_dir)
{
   if (driver_description != NULL && strstr(driver_description, "RK3588") != NULL)
      return 1;
   if (vulkan_path != NULL && strstr(vulkan_path, "rk3588gpu.inf") != NULL)
      return 1;
   if (driver_store_dir != NULL && strstr(driver_store_dir, "rk3588gpu.inf") != NULL)
      return 1;
   return 0;
}

/* 取路径的上一层目录；路径里没有 '/' 或上一层为空时返回 0，不写出。 */
static int parent_dir(char *out, size_t cap, const char *path)
{
   const char *slash;
   size_t dir_len;

   if (path == NULL || path[0] == '\0' || cap == 0)
      return 0;
   slash = strrchr(path, '/');
   if (slash == NULL)
      return 0;
   dir_len = (size_t)(slash - path);
   if (dir_len == 0 || dir_len >= cap)
      return 0;
   memcpy(out, path, dir_len);
   out[dir_len] = '\0';
   return 1;
}

static int is_dir(const char *path)
{
   struct stat st;

   if (path == NULL || path[0] == '\0')
      return 0;
   return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int path_exists(const char *path)
{
   struct stat st;

   return stat(path, &st) == 0;
}

static void basename_copy(char *dst, size_t cap, const char *path)
{
   const char *name = path;
   const char *p;

   for (p = path; *p != '\0'; p++) {
      if (*p == '\\' || *p == '/')
         name = p + 1;
   }
   snprintf(dst, cap, "%s", name);
}

/* 驱动库路径在 WSL 里是否存在。三种形态都试：
 *   1) 原样（libdxcore 可能已换成 /usr/lib/wsl/drivers/...）；
 *   2) Windows 盘符路径 X:\... → /mnt/x/...；
 *   3) 只取最后一段，挂到 /usr/lib/wsl/drivers/ 下（宿主来说这是驱动库目录的挂载点）。 */
static int driver_store_present(const char *path, char *via, size_t via_cap)
{
   char candidate[1100];
   char name[512];
   size_t i;

   if (path == NULL || path[0] == '\0')
      return 0;

   if (is_dir(path)) {
      snprintf(via, via_cap, "%s", path);
      return 1;
   }

   if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))
       && path[1] == ':') {
      snprintf(candidate, sizeof candidate, "/mnt/%c/%s",
               (char)((path[0] >= 'A' && path[0] <= 'Z') ? path[0] - 'A' + 'a' : path[0]),
               path + 2);
      for (i = 0; candidate[i] != '\0'; i++) {
         if (candidate[i] == '\\')
            candidate[i] = '/';
      }
      if (is_dir(candidate)) {
         snprintf(via, via_cap, "%s", candidate);
         return 1;
      }
   }

   basename_copy(name, sizeof name, path);
   snprintf(candidate, sizeof candidate, "/usr/lib/wsl/drivers/%s", name);
   if (is_dir(candidate)) {
      snprintf(via, via_cap, "%s", candidate);
      return 1;
   }
   return 0;
}

/* -enum3：按 Filter 置 IncludeComputeOnly 与 IncludeDisplayOnly 两趟调 D3DKMTEnumAdapters3（与 mesa 的
 * 传输 pan_wddm_xport_enum.c 同一种调法），逐个适配器写 LUID 与 EnumAdapters2 的结果里有没有同一个 LUID，
 * 再关掉这一趟打开的适配器句柄。末行 ENUM3 RESULT export=<0|1> nt=0x<NTSTATUS> count=<n> in_enum2=<n>
 * exit=<0|1>：导出不在时 export=0、exit=0（只报事实，传输此时改用 EnumAdapters2），调用失败时 exit=1。
 * 主流程的 RESULT 行不变（wsl-probe.ps1 解析它）。
 * 只有这一趟才给出的适配器（in_enum2=0：计算专用、显示专用或软件设备）另查一次 ADAPTERREGISTRYINFO，
 * 读数进对照汇总：板上 WSL 常常只给出本 GPU，这时它就是"别家适配器"那一路的读数，用来分开
 * "只有本驱动失败"与"都失败"。EnumAdapters2 里已有的适配器由主流程查过，这里不重复。 */
static void enum3_probe(void *lib, pfn_close_adapter p_close, pfn_query_adapter_info p_query,
                        const D3DKMT_ADAPTERINFO *e2, ULONG e2_count, REGISTRY_TALLY *P)
{
   pfn_enum_adapters3 p_enum3 = NULL;
   D3DKMT_ENUMADAPTERS3 e;
   D3DKMT_ADAPTERINFO *list;
   NTSTATUS nt;
   ULONG n, i, j, matched = 0;

   dlerror();
   *(void **)&p_enum3 = dlsym(lib, "D3DKMTEnumAdapters3");
   if (p_enum3 == NULL) {
      printf("ENUM3 export=missing error=\"%s\"\n", dl_err());
      printf("ENUM3 RESULT export=0 nt=0x00000000 count=0 in_enum2=0 exit=0\n");
      return;
   }
   memset(&e, 0, sizeof e);
   e.Filter = ENUM3_INCLUDE_COMPUTE_ONLY | ENUM3_INCLUDE_DISPLAY_ONLY;
   nt = p_enum3(&e);
   if (nt != 0 || e.NumAdapters == 0) {
      printf("ENUM3 RESULT export=1 nt=0x%08X count=%u in_enum2=0 exit=%d\n",
             (unsigned)nt, (unsigned)e.NumAdapters, nt != 0 ? 1 : 0);
      return;
   }
   n = e.NumAdapters;
   list = (D3DKMT_ADAPTERINFO *)calloc(n, sizeof *list);
   if (list == NULL) {
      printf("FAIL alloc enum3 count=%u\n", (unsigned)n);
      printf("ENUM3 RESULT export=1 nt=0x00000000 count=0 in_enum2=0 exit=1\n");
      return;
   }
   memset(&e, 0, sizeof e);
   e.Filter = ENUM3_INCLUDE_COMPUTE_ONLY | ENUM3_INCLUDE_DISPLAY_ONLY;
   e.NumAdapters = n;
   e.pAdapters = list;
   nt = p_enum3(&e);
   if (nt != 0) {
      printf("FAIL enum_adapters3 pass=2 nt=0x%08X\n", (unsigned)nt);
      printf("ENUM3 RESULT export=1 nt=0x%08X count=0 in_enum2=0 exit=1\n", (unsigned)nt);
      free(list);
      return;
   }
   if (e.NumAdapters < n)
      n = e.NumAdapters;
   for (i = 0; i < n; i++) {
      int in2 = 0;

      for (j = 0; j < e2_count; j++)
         if (e2[j].AdapterLuid.LowPart == list[i].AdapterLuid.LowPart &&
             e2[j].AdapterLuid.HighPart == list[i].AdapterLuid.HighPart)
            in2 = 1;
      matched += (ULONG)in2;
      printf("ENUM3 ADAPTER %u LUID=0x%08X:0x%08X sources=%u in_enum2=%d\n", (unsigned)i,
             (unsigned)list[i].AdapterLuid.HighPart, list[i].AdapterLuid.LowPart,
             (unsigned)list[i].NumOfSources, in2);
      if (!in2) {
         char luid_text[32];
         int ok;

         snprintf(luid_text, sizeof luid_text, "0x%08X:0x%08X",
                  (unsigned)list[i].AdapterLuid.HighPart, list[i].AdapterLuid.LowPart);
         ok = registry_info_line(p_query, list[i].hAdapter, "ENUM3 ", (unsigned)i, luid_text);
         P->queried++;
         if (ok) {
            P->ok++;
            P->other_ok++;
         } else {
            P->bad++;
            P->other_bad++;
         }
      }
   }
   for (i = 0; i < n; i++) {
      D3DKMT_CLOSEADAPTER close_args;

      memset(&close_args, 0, sizeof close_args);
      close_args.hAdapter = list[i].hAdapter;
      nt = p_close(&close_args);
      if (nt != 0)
         printf("FAIL close_adapter enum3 index=%u nt=0x%08X\n", (unsigned)i, (unsigned)nt);
   }
   printf("ENUM3 RESULT export=1 nt=0x00000000 count=%u in_enum2=%u exit=0\n",
          (unsigned)n, (unsigned)matched);
   free(list);
}

static void usage(FILE *f)
{
   fprintf(f,
      "usage: dxgprobe [-device] [-enum3] [-h]\n"
      "  -device   create and destroy a device on each RenderSupported adapter\n"
      "  -enum3    also enumerate with D3DKMTEnumAdapters3 (compute-only and display-only included)\n"
      "  -h        show this help\n");
}

/* ---------------- 主流程 ---------------- */

int main(int argc, char **argv)
{
   const char *lib_paths[] = { "/usr/lib/wsl/lib/libdxcore.so", "libdxcore.so" };
   const char *lib_path = NULL;
   void *lib = NULL;
   pfn_enum_adapters2 p_enum = NULL;
   pfn_query_adapter_info p_query = NULL;
   pfn_create_device p_create = NULL;
   pfn_destroy_device p_destroy = NULL;
   pfn_close_adapter p_close = NULL;
   D3DKMT_ADAPTERINFO *adapters = NULL;
   ULONG count = 0;
   unsigned rk3588 = 0;
   REGISTRY_TALLY registry_tally;
   int dxg_ok;
   int want_device = 0;
   int want_enum3 = 0;
   int lib_ok = 0;
   int exit_code;
   int i;
   size_t k;

   memset(&registry_tally, 0, sizeof registry_tally);
   registry_tally.ours = -1;      /* 还没认出本 GPU */

   for (i = 1; i < argc; i++) {
      if (strcmp(argv[i], "-device") == 0) {
         want_device = 1;
      } else if (strcmp(argv[i], "-enum3") == 0) {
         want_enum3 = 1;
      } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
         usage(stdout);
         return 0;
      } else {
         fprintf(stderr, "FAIL arg=%s reason=unknown-option\n", argv[i]);
         usage(stderr);
         return 2;
      }
   }

   dxg_ok = path_exists("/dev/dxg");
   printf("PROBE dxg=/dev/dxg %s\n", dxg_ok ? "present" : "absent");

   for (k = 0; k < sizeof lib_paths / sizeof lib_paths[0]; k++) {
      lib = dlopen(lib_paths[k], RTLD_NOW | RTLD_LOCAL);
      if (lib != NULL) {
         lib_path = lib_paths[k];
         lib_ok = 1;
         printf("PROBE libdxcore=%s\n", lib_path);
         break;
      }
      printf("FAIL dlopen path=%s error=\"%s\"\n", lib_paths[k], dl_err());
   }

   if (lib_ok) {
      struct {
         const char *name;
         void      **slot;
      } wanted[] = {
         { "D3DKMTEnumAdapters2",    (void **)&p_enum },
         { "D3DKMTQueryAdapterInfo", (void **)&p_query },
         { "D3DKMTCloseAdapter",     (void **)&p_close },
      };

      for (k = 0; k < sizeof wanted / sizeof wanted[0]; k++) {
         dlerror();
         *(void **)wanted[k].slot = dlsym(lib, wanted[k].name);
         if (*(void **)wanted[k].slot == NULL)
            printf("FAIL dlsym name=%s error=\"%s\"\n", wanted[k].name, dl_err());
      }
      if (p_enum == NULL || p_query == NULL || p_close == NULL) {
         printf("RESULT libdxcore=0 dxg=%d adapters=0 rk3588=0 exit=2\n", dxg_ok);
         return 2;
      }
      if (want_device) {
         dlerror();
         *(void **)&p_create = dlsym(lib, "D3DKMTCreateDevice");
         if (p_create == NULL)
            printf("FAIL dlsym name=D3DKMTCreateDevice error=\"%s\"\n", dlerror());
         dlerror();
         *(void **)&p_destroy = dlsym(lib, "D3DKMTDestroyDevice");
         if (p_destroy == NULL)
            printf("FAIL dlsym name=D3DKMTDestroyDevice error=\"%s\"\n", dlerror());
         if (p_create == NULL || p_destroy == NULL) {
            printf("RESULT libdxcore=0 dxg=%d adapters=0 rk3588=0 exit=2\n", dxg_ok);
            return 2;
         }
      }
   } else {
      printf("RESULT libdxcore=0 dxg=%d adapters=0 rk3588=0 exit=2\n", dxg_ok);
      return 2;
   }

   /* 枚举适配器：两趟，第一趟只取个数。 */
   {
      D3DKMT_ENUMADAPTERS2 e;
      NTSTATUS nt;

      memset(&e, 0, sizeof e);
      nt = p_enum(&e);
      if (nt != 0) {
         printf("FAIL enum_adapters2 nt=0x%08X\n", (unsigned)nt);
         printf("RESULT libdxcore=1 dxg=%d adapters=0 rk3588=0 exit=1\n", dxg_ok);
         return 1;
      }
      count = e.NumAdapters;
      if (count == 0) {
         printf("ADAPTERS count=0\n");
         printf("RESULT libdxcore=1 dxg=%d adapters=0 rk3588=0 exit=0\n", dxg_ok);
         return 0;
      }
      adapters = (D3DKMT_ADAPTERINFO *)calloc(count, sizeof *adapters);
      if (adapters == NULL) {
         printf("FAIL alloc adapters count=%u\n", (unsigned)count);
         printf("RESULT libdxcore=1 dxg=%d adapters=0 rk3588=0 exit=1\n", dxg_ok);
         return 1;
      }
      memset(&e, 0, sizeof e);
      e.NumAdapters = count;
      e.pAdapters = adapters;
      nt = p_enum(&e);
      if (nt != 0) {
         printf("FAIL enum_adapters2 pass=2 nt=0x%08X\n", (unsigned)nt);
         free(adapters);
         printf("RESULT libdxcore=1 dxg=%d adapters=0 rk3588=0 exit=1\n", dxg_ok);
         return 1;
      }
      if (e.NumAdapters > count) {
         /* 两趟之间多出适配器：只用装下的部分，不越界读 */
         printf("FAIL enum_adapters2 pass=2 reason=grew allocated=%u reported=%u\n",
                (unsigned)count, (unsigned)e.NumAdapters);
      } else {
         count = e.NumAdapters;
      }
      printf("ADAPTERS count=%u\n", (unsigned)count);
   }

   for (i = 0; i < (int)count; i++) {
      D3DKMT_ADAPTERINFO *a = &adapters[i];
      char driver_store[1024] = "";
      char driver_store_dir[1024] = "";
      char open_gl_path[1024] = "";
      char vulkan_path[1024] = "";
      char description_text[8192] = "";
      const char *path_from = "none";
      uint32_t status = 0, size = 0;
      NTSTATUS nt;
      D3DKMT_ADAPTERTYPE type;
      int32_t version = 0;
      int registry_ok;
      D3DKMT_DRIVER_DESCRIPTION description;
      D3DKMT_SEGMENTSIZEINFO segments;
      D3DKMT_NODEMETADATA node;
      char luid_text[32];
      unsigned u = (unsigned)i;

      snprintf(luid_text, sizeof luid_text, "0x%08X:0x%08X",
               (unsigned)a->AdapterLuid.HighPart, a->AdapterLuid.LowPart);
      printf("ADAPTER %u LUID=%s sources=%u\n", u, luid_text,
             (unsigned)a->NumOfSources);

      memset(&type, 0, sizeof type);
      nt = query_adapter(p_query, a->hAdapter, KMTQAITYPE_ADAPTERTYPE, &type, sizeof type);
      if (nt == 0) {
         char bits[256];
         format_adapter_type_bits(bits, sizeof bits, type.Value);
         printf("ADAPTER %u ADAPTERTYPE nt=0x%08X value=0x%08X bits=%s\n",
                u, 0u, type.Value, bits);
      } else {
         printf("ADAPTER %u LUID=%s ADAPTERTYPE nt=0x%08X\n", u, luid_text, (unsigned)nt);
      }

      nt = query_adapter(p_query, a->hAdapter, KMTQAITYPE_DRIVERVERSION,
                         &version, sizeof version);
      if (nt == 0)
         printf("ADAPTER %u DRIVERVERSION nt=0x%08X value=%d wddm=%s\n",
                u, 0u, (int)version, wddm_name(version));
      else
         printf("ADAPTER %u LUID=%s DRIVERVERSION nt=0x%08X\n", u, luid_text, (unsigned)nt);

      /* ADAPTERREGISTRYINFO：适配器名与芯片名。WSL 的 libdxcore 对这一项回 0xC0000033（见
       * reference.md 的“已知限制”）；读数照写，成败都进末行的对照汇总。 */
      registry_ok = registry_info_line(p_query, a->hAdapter, "", u, luid_text);
      registry_tally.queried++;
      if (registry_ok)
         registry_tally.ok++;
      else
         registry_tally.bad++;

      memset(&description, 0, sizeof description);
      nt = query_adapter(p_query, a->hAdapter, KMTQAITYPE_DRIVER_DESCRIPTION,
                         &description, sizeof description);
      if (nt == 0) {
         utf16_to_utf8(description_text, sizeof description_text, description.DriverDescription,
                       sizeof description.DriverDescription / sizeof(WCHAR));
         printf("ADAPTER %u DRIVER_DESCRIPTION nt=0x%08X text=\"%s\"\n", u, 0u, description_text);
      } else {
         printf("ADAPTER %u LUID=%s DRIVER_DESCRIPTION nt=0x%08X\n", u, luid_text, (unsigned)nt);
      }

      memset(&segments, 0, sizeof segments);
      nt = query_adapter(p_query, a->hAdapter, KMTQAITYPE_GETSEGMENTSIZE,
                         &segments, sizeof segments);
      if (nt == 0)
         printf("ADAPTER %u SEGMENTSIZE nt=0x%08X dedicated_video=%llu"
                " dedicated_system=%llu shared_system=%llu\n", u, 0u,
                (unsigned long long)segments.DedicatedVideoMemorySize,
                (unsigned long long)segments.DedicatedSystemMemorySize,
                (unsigned long long)segments.SharedSystemMemorySize);
      else
         printf("ADAPTER %u LUID=%s SEGMENTSIZE nt=0x%08X\n", u, luid_text, (unsigned)nt);

      memset(&node, 0, sizeof node);
      node.NodeOrdinalAndAdapterIndex = 0; /* 节点 0，物理适配器 0 */
      nt = query_adapter(p_query, a->hAdapter, KMTQAITYPE_NODEMETADATA,
                         &node, sizeof node);
      if (nt == 0) {
         char friendly[128];
         WCHAR friendly_raw[32];

         /* 结构按 pack(1) 声明（SDK 同款），取字段地址前先拷到对齐的局部量 */
         memcpy(friendly_raw, node.NodeData.FriendlyName, sizeof friendly_raw);
         utf16_to_utf8(friendly, sizeof friendly, friendly_raw,
                       sizeof friendly_raw / sizeof(WCHAR));
         printf("ADAPTER %u NODEMETADATA node=0 nt=0x%08X engine=%u name=%s friendly=\"%s\"\n",
                u, 0u, node.NodeData.EngineType, engine_name(node.NodeData.EngineType),
                friendly);
      } else {
         printf("ADAPTER %u LUID=%s NODEMETADATA node=0 nt=0x%08X\n", u, luid_text, (unsigned)nt);
      }

      nt = registry_query(p_query, a->hAdapter, D3DDDI_QUERYREGISTRY_DRIVERSTOREPATH,
                          NULL, REG_SZ, driver_store, sizeof driver_store, NULL, 0,
                          &status, &size);
      printf("ADAPTER %u LUID=%s DRIVERSTOREPATH nt=0x%08X status=%u size=%u path=\"%s\"\n",
             u, luid_text, (unsigned)nt, status, size, driver_store);

      query_driver_name(p_query, a->hAdapter, u, luid_text, "VulkanDriverName",
                        vulkan_path, sizeof vulkan_path);
      query_driver_name(p_query, a->hAdapter, u, luid_text, "OpenGLDriverName",
                        open_gl_path, sizeof open_gl_path);

      /* 驱动库目录：先用 DRIVERSTOREPATH 的回值；WSL 的 libdxcore 对
       * DRIVERSTOREPATH 回 0xC000000D，这时用 VulkanDriverName 的上一层目录；
       * 再没有时用 OpenGLDriverName 的上一层目录。 */
      if (driver_store[0] != '\0') {
         snprintf(driver_store_dir, sizeof driver_store_dir, "%s", driver_store);
         path_from = "registry";
      } else if (parent_dir(driver_store_dir, sizeof driver_store_dir, vulkan_path)) {
         path_from = "vulkan";
      } else if (parent_dir(driver_store_dir, sizeof driver_store_dir, open_gl_path)) {
         path_from = "opengl";
      }
      if (driver_store_dir[0] != '\0') {
         char via[1200];
         int present = driver_store_present(driver_store_dir, via, sizeof via);
         printf("ADAPTER %u DRIVERSTOREDIR present=%d from=%s via=\"%s\"\n",
                u, present, path_from, via);
      }

      if (is_our_adapter(description_text, vulkan_path, driver_store_dir)) {
         rk3588++;
         registry_tally.ours = registry_ok;
         printf("ADAPTER %u RK3588 match=1\n", u);
      } else {
         if (registry_ok)
            registry_tally.other_ok++;
         else
            registry_tally.other_bad++;
         printf("ADAPTER %u RK3588 match=0\n", u);
      }

      if (want_device && (type.Value & 1u) != 0) {
         D3DKMT_CREATEDEVICE device;
         D3DKMT_DESTROYDEVICE destroy;
         NTSTATUS create_nt, destroy_nt = 0;
         D3DKMT_HANDLE hDevice = 0;

         memset(&device, 0, sizeof device);
         device.hAdapter = a->hAdapter;
         device.Flags = 0;
         create_nt = p_create(&device);
         if (create_nt == 0) {
            hDevice = device.hDevice;
            memset(&destroy, 0, sizeof destroy);
            destroy.hDevice = hDevice;
            destroy_nt = p_destroy(&destroy);
            printf("ADAPTER %u DEVICE create nt=0x%08X hDevice=0x%08X destroy nt=0x%08X\n",
                   u, (unsigned)create_nt, hDevice, (unsigned)destroy_nt);
         } else {
            printf("ADAPTER %u DEVICE create nt=0x%08X hDevice=0x00000000 destroy=skipped\n",
                   u, (unsigned)create_nt);
         }
      }
   }

   if (want_enum3)
      enum3_probe(lib, p_close, p_query, adapters, count, &registry_tally);

   for (i = 0; i < (int)count; i++) {
      D3DKMT_CLOSEADAPTER close_args;
      NTSTATUS nt;

      memset(&close_args, 0, sizeof close_args);
      close_args.hAdapter = adapters[i].hAdapter;
      nt = p_close(&close_args);
      if (nt != 0)
         printf("FAIL close_adapter index=%d LUID=0x%08X:0x%08X nt=0x%08X\n", i,
                (unsigned)adapters[i].AdapterLuid.HighPart,
                adapters[i].AdapterLuid.LowPart, (unsigned)nt);
   }

   /* 对照读数写在末行 RESULT 之前：本 GPU 与其余适配器的 ADAPTERREGISTRYINFO 各自成没成。 */
   print_registry_tally(&registry_tally);

   exit_code = 0;
   printf("RESULT libdxcore=1 dxg=%d adapters=%u rk3588=%u exit=%d\n",
          dxg_ok, (unsigned)count, rk3588, exit_code);
   free(adapters);
   return exit_code;
}

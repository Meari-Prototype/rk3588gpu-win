/*
 * dmlprobe：DirectML 的算子探针。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 用途：在本适配器上建一台 D3D12 设备，经 DirectML 运行四项算子，结果与 CPU 参照逐位比对。
 * 四项子测试与判据：
 *   dml_add      fp32 逐元素加，2^20 个元素；每个元素等于 CPU 的 a+b，另核对抽样值与
 *                double 累加的总和。
 *   dml_gemm     fp32 矩阵乘，M=N=K=64、无转置、alpha 1、beta 0；同上。
 *   dml_conv     fp32 互相关，输入 1×1×8×8、滤波器 1×1×3×3、步长 1、无填充，输出 6×6；同上。
 *   dml_add_f16  fp16 逐元素加，4096 个元素；设备不支持 fp16 张量时记为 SKIP 并写出查询结果。
 *
 * 判据是逐位相等，不是容差比较。各组的输入生成式使乘积与部分和都是 2 的负幂的整数倍、
 * 绝对值远小于 fp32 的精确范围，GPU 上任何累加次序与是否用 FMA 都得出同一个值；fp16 一项
 * 的输入与和都能被半精度精确表示。程序按同一生成式计算 CPU 参照，另核对写死在程序里的
 * 抽样值与总和，两者相符才说明两处写的是同一个数列。
 *
 * 适配器：缺省取 DXGI 按 GPU 偏好枚举出的第一个有渲染能力、且不是虚拟显示器的硬件适配器。
 * 依据是适配器类型（D3DKMTQueryAdapterInfo 的 KMTQAITYPE_ADAPTERTYPE）：RenderSupported
 * 为 1、IndirectDisplayDevice 为 0。不按名称、厂商号、设备号或 DXGI 序号 0 选：本项目的
 * 驱动会同时报出一个与本 GPU 同名同 ID 的虚拟显示器，序号在它前面。-luid <高>:<低> 直接
 * 指定适配器（两个字段都是十六进制，可带 0x 前缀），-warp 改用 WARP 适配器。
 *
 * 设备等级：建 D3D12 设备时请求的最低等级缺省为核心级（D3D_FEATURE_LEVEL_1_0_CORE）；环境
 * 变量 RK_D3D12_LEVEL 为 11_0 时改按 11_0 请求，为 generic 时改按 ML 档（D3D_FEATURE_LEVEL_1_0_GENERIC）
 * 请求（驱动只在同一开关为 generic 时回答这一档）。请求的等级不是驱动报的等级：驱动不设
 * RK_D3D12_LEVEL 时按逐项判定报出最高等级（开发板上是 11_1），设了时以它为上限。建好后按
 * D3D12_FEATURE_FEATURE_LEVELS 打印设备实际支持的最高等级。命令队列按这一等级选：核心级设备只有计算与复制队列，建计算队列；11_0
 * 及以上建直接队列。DirectML 设备用 DMLCreateDevice1 建，最低等级 DML_FEATURE_LEVEL_1_0，
 * 另查 DML_FEATURE_FEATURE_LEVELS 打印 DirectML 支持的最高等级。
 *
 * 入口全部动态取：DirectML.h 只有 C++ 接口（本程序因此是 C++），运行时不链接 DirectML.lib，
 * 用 LoadLibraryW 载入 DirectML.dll 后取 DMLCreateDevice1；-dml <路径> 可改用程序目录里的
 * 再发行版。链 dxgi、d3d12 与 gdi32 的导入库（选适配器、建 D3D12 设备、查适配器类型），
 * 三者都是系统 DLL。
 *
 * 输出：每步一行 DMLP-RUN（步名与返回码）、每个不符一项一行 DMLP-CHECK 或 DMLP-SAMPLE、
 * 每项一行 TEST <名> PASS|FAIL|SKIP，末行 RESULT pass=<n> fail=<n> exit=<n>。设备被移除时
 * 打印 DMLP-REMOVED 与 GetDeviceRemovedReason()，其后的项记 SKIP reason=device_removed。
 *
 * 绑定：绑定表的输入个数与算子的输入张量个数完全一致，可选张量（GEMM 的 C、卷积的 Bias）
 * 用一个 DML_BINDING_TYPE_NONE 占位。个数不符时 DirectML 不报错，但在派发时让设备移除。
 *
 * 用法：dmlprobe [-warp] [-luid <高>:<低>] [-queue compute] [-dml <路径>] [-h]。-queue compute 不看
 * 等级、强制建计算队列，供电脑上在 WARP 上核计算队列这一路。不开窗口，不画到屏幕。
 * 开发板上要设 RK_D3D12=1；要把驱动等级截到 11_0 并按 11_0 请求时另设 RK_D3D12_LEVEL=11_0。
 */

#include <windows.h>
#include <dxgi.h>
#include <dxgi1_4.h>
#include <dxgi1_6.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <DirectML.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 要 NTSTATUS，windows.h 不给 */
#endif

#include <d3dkmthk.h>

using Microsoft::WRL::ComPtr;

/* ---- 标准输出按行写出 ---------------------------------------------------------
 * 开发板上探针的标准输出与驱动的日志进同一个管道。标准输出写进管道时 C 运行库整块缓冲，
 * 一行的中途可能被驱动的日志行插进来。格式串以换行结尾时刷新一次，一行输出一次写调用
 * 交给系统。 */
static int
DmlPrintf(const char *fmt, ...)
{
   va_list ap;
   va_start(ap, fmt);
   const int n = vprintf(fmt, ap);
   va_end(ap);
   const size_t len = strlen(fmt);
   if (len != 0 && fmt[len - 1] == '\n')
      fflush(stdout);
   return n;
}

#define printf DmlPrintf

static int g_pass;
static int g_fail;
static int g_device_removed;

/* ---- 小工具 ------------------------------------------------------------------ */

static UINT64
RoundUp(UINT64 value, UINT64 align)
{
   return (value + align - 1) / align * align;
}

static void
Utf8FromWide(const WCHAR *wide, char *out, size_t cap)
{
   out[0] = '\0';
   if (wide != NULL && cap > 1)
      WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int)cap, NULL, NULL);
   out[cap - 1] = '\0';
}

/* 打判定行：pass 大于 0 为 PASS，等于 0 为 FAIL（带原因），小于 0 为 SKIP（带原因）。 */
static void
ReportTest(const char *name, int pass, const char *why)
{
   if (pass > 0) {
      printf("TEST %-12s PASS\n", name);
      g_pass++;
   } else if (pass == 0) {
      printf("TEST %-12s FAIL %s\n", name, why);
      g_fail++;
   } else {
      printf("TEST %-12s SKIP %s\n", name, why);
   }
}

/* 写原因字符串（截断时保留结尾的 0） */
static void
SetWhy(char *out, size_t cap, const char *fmt, ...)
{
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(out, cap, fmt, ap);
   va_end(ap);
}

/* ---- 半精度与单精度的互转 ----------------------------------------------------
 * 只用标准 C 的位运算，不依赖 F16C（ARM64 没有）也不引入 DirectXMath。舍入按最近偶数。
 * 本探针用到的值都能被半精度精确表示，转换本身不引入误差；这两个函数仍按完整规则写，
 * 输出缓冲里出现别的值时也能如实报出。 */

static UINT16
HalfFromFloat(float value)
{
   UINT32 bits;

   memcpy(&bits, &value, sizeof(bits));
   const UINT32 sign = (bits >> 16) & 0x8000u;
   UINT32 mant = bits & 0x007FFFFFu;
   const int exp = (int)((bits >> 23) & 0xFFu) - 127;

   if (((bits >> 23) & 0xFFu) == 0xFFu) /* Inf 与 NaN */
      return (UINT16)(sign | 0x7C00u | (mant != 0 ? 0x200u : 0u));
   if (exp > 15) /* 超出半精度的范围：饱和成无穷 */
      return (UINT16)(sign | 0x7C00u);
   if (exp < -24) /* 小于最小非规格化值的一半：舍入成零 */
      return (UINT16)sign;
   if (exp < -14) { /* 非规格化：有效位右移，隐含位补上 */
      const int shift = -14 - exp;
      mant |= 0x00800000u;
      UINT32 half = mant >> (13 + shift);
      const UINT32 rem = mant & ((1u << (13 + shift)) - 1u);
      const UINT32 halfway = 1u << (12 + shift);
      if (rem > halfway || (rem == halfway && (half & 1u)))
         half++;
      return (UINT16)(sign | half);
   }
   UINT32 half = ((UINT32)(exp + 15) << 10) | (mant >> 13);
   const UINT32 rem = mant & 0x1FFFu;
   if (rem > 0x1000u || (rem == 0x1000u && (half & 1u)))
      half++; /* 进位可能推到下一个指数或无穷，正好是下一种表示 */
   return (UINT16)(sign | half);
}

static float
FloatFromHalf(UINT16 half)
{
   const UINT32 sign = (UINT32)(half & 0x8000u) << 16;
   UINT32 exp = (half >> 10) & 0x1Fu;
   UINT32 mant = half & 0x3FFu;
   UINT32 bits;

   if (exp == 0) {
      if (mant == 0) {
         bits = sign;
      } else { /* 非规格化：左移到隐含位，再按规格化数记指数 */
         int e = 0;
         while ((mant & 0x400u) == 0) {
            mant <<= 1;
            e--;
         }
         mant &= 0x3FFu;
         bits = sign | ((UINT32)(e + 1 + 112) << 23) | (mant << 13);
      }
   } else if (exp == 31) {
      bits = sign | 0x7F800000u | (mant << 13);
   } else {
      bits = sign | ((exp + 112) << 23) | (mant << 13);
   }
   float out;
   memcpy(&out, &bits, sizeof(out));
   return out;
}

/* ---- 适配器选择 -------------------------------------------------------------- */

struct AdapterRow {
   ComPtr<IDXGIAdapter1> adapter; /* 引用归本行；没被选中的行释放 */
   LUID luid;
   char desc[512];
   unsigned vendor;
   unsigned device;
   int software;
   int render;   /* 1 有渲染能力、0 没有、-1 查询失败 */
   int indirect; /* 1 虚拟显示器、0 不是、-1 查询失败 */
   long type_status;
};

/* 按 LUID 查适配器类型。返回是否查到（查询失败时 render 与 indirect 保持 -1）。 */
static bool
QueryAdapterType(const LUID &luid, int *render, int *indirect, long *status)
{
   D3DKMT_OPENADAPTERFROMLUID open;
   D3DKMT_ADAPTERTYPE type;
   D3DKMT_QUERYADAPTERINFO query;
   D3DKMT_CLOSEADAPTER close;
   NTSTATUS st;

   *render = -1;
   *indirect = -1;
   memset(&open, 0, sizeof(open));
   open.AdapterLuid = luid;
   st = D3DKMTOpenAdapterFromLuid(&open);
   *status = (long)st;
   if (st != 0)
      return false;
   memset(&type, 0, sizeof(type));
   memset(&query, 0, sizeof(query));
   query.hAdapter = open.hAdapter;
   query.Type = KMTQAITYPE_ADAPTERTYPE;
   query.pPrivateDriverData = &type;
   query.PrivateDriverDataSize = (UINT)sizeof(type);
   st = D3DKMTQueryAdapterInfo(&query);
   memset(&close, 0, sizeof(close));
   close.hAdapter = open.hAdapter;
   D3DKMTCloseAdapter(&close);
   *status = (long)st;
   if (st != 0)
      return false;
   *render = type.RenderSupported ? 1 : 0;
   *indirect = type.IndirectDisplayDevice ? 1 : 0;
   return true;
}

/* 一个适配器一项一行。render 与 indirect 查询失败时打问号：不能把查询失败当成"不是虚拟
 * 显示器"，也不能当成"没有渲染能力"。 */
static void
PrintAdapterRow(unsigned index, const AdapterRow &row)
{
   char render[8] = "?";
   char indirect[8] = "?";

   if (row.render >= 0)
      snprintf(render, sizeof(render), "%d", row.render);
   if (row.indirect >= 0)
      snprintf(indirect, sizeof(indirect), "%d", row.indirect);
   printf("DMLP-ADAPTER a%u luid=%x:%x desc=\"%s\" ven=0x%x dev=0x%x software=%d render=%s indirect=%s kmt=0x%08lx\n",
          index, (unsigned)row.luid.HighPart, (unsigned)row.luid.LowPart, row.desc, row.vendor, row.device,
          row.software, render, indirect, (unsigned long)row.type_status);
}

/* 选适配器：-warp 取 WARP；给了 -luid 取 LUID 相同的一个；否则取第一个有渲染能力、不是
 * 虚拟显示器的硬件适配器。返回是否选中，选中的适配器放在 out 的那一行。 */
static bool
ChooseAdapter(bool warp, bool luid_given, const LUID &want, AdapterRow *out)
{
   ComPtr<IDXGIFactory1> factory1;
   ComPtr<IDXGIFactory6> factory6;
   std::vector<AdapterRow> rows;
   int chosen = -1;

   if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory1)))) {
      printf("DMLP-ABORT reason=CreateDXGIFactory1\n");
      return false;
   }
   if (FAILED(factory1.As(&factory6)))
      factory6.Reset(); /* 没有 IDXGIFactory6 时退回 EnumAdapters1，只影响枚举次序 */

   if (warp) {
      ComPtr<IDXGIFactory4> factory4;
      ComPtr<IDXGIAdapter1> adapter;
      if (SUCCEEDED(factory1.As(&factory4)) &&
          SUCCEEDED(factory4->EnumWarpAdapter(IID_PPV_ARGS(&adapter)))) {
         AdapterRow row = {};
         DXGI_ADAPTER_DESC1 desc;
         memset(&desc, 0, sizeof(desc));
         if (SUCCEEDED(adapter->GetDesc1(&desc))) {
            row.adapter = adapter;
            row.luid = desc.AdapterLuid;
            Utf8FromWide(desc.Description, row.desc, sizeof(row.desc));
            row.vendor = desc.VendorId;
            row.device = desc.DeviceId;
            row.software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) ? 1 : 0;
            row.render = 1; /* WARP 按定义是软件渲染设备，不查适配器类型 */
            row.indirect = 0;
            row.type_status = 0;
            PrintAdapterRow(1, row);
            rows.push_back(row);
            chosen = 0;
         }
      }
      if (chosen < 0) {
         printf("DMLP-ABORT reason=EnumWarpAdapter\n");
         return false;
      }
   } else {
      for (unsigned i = 0; i < 16; i++) {
         ComPtr<IDXGIAdapter1> adapter;
         HRESULT hr;
         if (factory6) {
            hr = factory6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                      IID_PPV_ARGS(&adapter));
         } else {
            hr = factory1->EnumAdapters1(i, &adapter);
         }
         if (hr == DXGI_ERROR_NOT_FOUND || FAILED(hr))
            break;
         DXGI_ADAPTER_DESC1 desc;
         memset(&desc, 0, sizeof(desc));
         if (FAILED(adapter->GetDesc1(&desc)))
            continue;
         AdapterRow row = {};
         row.adapter = adapter;
         row.luid = desc.AdapterLuid;
         Utf8FromWide(desc.Description, row.desc, sizeof(row.desc));
         row.vendor = desc.VendorId;
         row.device = desc.DeviceId;
         row.software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) ? 1 : 0;
         QueryAdapterType(row.luid, &row.render, &row.indirect, &row.type_status);
         PrintAdapterRow(i + 1u, row);
         rows.push_back(row);
      }
      for (unsigned i = 0; i < rows.size(); i++) {
         const AdapterRow &row = rows[i];
         if (luid_given) {
            if (row.luid.HighPart == want.HighPart && row.luid.LowPart == want.LowPart) {
               chosen = (int)i;
               break;
            }
         } else if (!row.software && row.render == 1 && row.indirect == 0) {
            chosen = (int)i;
            break;
         }
      }
   }
   if (chosen < 0) {
      printf("DMLP-ABORT reason=no_adapter luid_requested=%u\n", luid_given ? 1u : 0u);
      return false;
   }
   *out = rows[(size_t)chosen];
   return true;
}

/* ---- 名字 -------------------------------------------------------------------- */

static const char *
D3dLevelName(D3D_FEATURE_LEVEL level)
{
   switch (level) {
   case D3D_FEATURE_LEVEL_1_0_CORE:
      return "1_0_core";
   case D3D_FEATURE_LEVEL_1_0_GENERIC:
      return "1_0_generic";
   case D3D_FEATURE_LEVEL_11_0:
      return "11_0";
   case D3D_FEATURE_LEVEL_11_1:
      return "11_1";
   case D3D_FEATURE_LEVEL_12_0:
      return "12_0";
   case D3D_FEATURE_LEVEL_12_1:
      return "12_1";
   case D3D_FEATURE_LEVEL_12_2:
      return "12_2";
   default:
      return "unknown";
   }
}

static const char *
DmlLevelName(DML_FEATURE_LEVEL level)
{
   switch (level) {
   case DML_FEATURE_LEVEL_1_0:
      return "1_0";
   case DML_FEATURE_LEVEL_2_0:
      return "2_0";
   case DML_FEATURE_LEVEL_2_1:
      return "2_1";
   case DML_FEATURE_LEVEL_3_0:
      return "3_0";
   case DML_FEATURE_LEVEL_3_1:
      return "3_1";
   case DML_FEATURE_LEVEL_4_0:
      return "4_0";
   case DML_FEATURE_LEVEL_4_1:
      return "4_1";
   case DML_FEATURE_LEVEL_5_0:
      return "5_0";
   case DML_FEATURE_LEVEL_5_1:
      return "5_1";
   case DML_FEATURE_LEVEL_5_2:
      return "5_2";
   case DML_FEATURE_LEVEL_6_0:
      return "6_0";
   case DML_FEATURE_LEVEL_6_1:
      return "6_1";
   case DML_FEATURE_LEVEL_6_2:
      return "6_2";
   case DML_FEATURE_LEVEL_6_3:
      return "6_3";
   case DML_FEATURE_LEVEL_6_4:
      return "6_4";
   default:
      return "unknown";
   }
}

/* ---- D3D12 的公共对象与一次派发的步骤 ---------------------------------------- */

struct DmlRun {
   IDMLDevice *dml = nullptr;
   ID3D12Device *dev = nullptr;
   ID3D12CommandQueue *queue = nullptr;
   ID3D12CommandAllocator *alloc = nullptr;
   ID3D12GraphicsCommandList *list = nullptr;
   ID3D12Fence *fence = nullptr;
   HANDLE fence_event = nullptr;
   UINT64 fence_value = 0;
};

/* 一个张量：描述、CPU 侧数据、字节数。输入项的 data 指向输入数据，输出项指向回读去处。
 * present 为 false 表示算子的可选张量没有给（GEMM 的 C、卷积的 Bias）：这一项在绑定表里
 * 占一个 DML_BINDING_TYPE_NONE 位。绑定表的输入个数必须与算子的输入张量个数完全一致，
 * 含可选张量；个数不符时 DirectML 会让设备移除 [网页: https://learn.microsoft.com/en-us/windows/win32/api/directml/nf-directml-idmlbindingtable-bindinputs]。 */
struct TensorArg {
   DML_TENSOR_DESC desc;
   const void *data;
   UINT64 bytes;
   bool present = true;
};

/* 可选张量没有给时占位 */
static TensorArg
AbsentTensor(void)
{
   TensorArg arg = {};

   arg.present = false;
   return arg;
}

/* 缓冲资源。初始状态按堆类型取：上传堆 GENERIC_READ，回读堆 COPY_DEST，默认堆 COMMON。 */
static HRESULT
CreateBuffer(ID3D12Device *dev, D3D12_HEAP_TYPE type, UINT64 bytes, D3D12_RESOURCE_FLAGS flags,
             ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;
   D3D12_RESOURCE_STATES state;

   memset(&props, 0, sizeof(props));
   props.Type = type;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   memset(&desc, 0, sizeof(desc));
   desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc.Width = bytes;
   desc.Height = 1;
   desc.DepthOrArraySize = 1;
   desc.MipLevels = 1;
   desc.Format = DXGI_FORMAT_UNKNOWN;
   desc.SampleDesc.Count = 1;
   desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   desc.Flags = flags;
   switch (type) {
   case D3D12_HEAP_TYPE_UPLOAD:
      state = D3D12_RESOURCE_STATE_GENERIC_READ;
      break;
   case D3D12_HEAP_TYPE_READBACK:
      state = D3D12_RESOURCE_STATE_COPY_DEST;
      break;
   default:
      state = D3D12_RESOURCE_STATE_COMMON;
      break;
   }
   *out = nullptr;
   return dev->CreateCommittedResource(&props, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(out));
}

/* 关闭并提交当前命令列表，等栅栏走完再开下一个。等待上限 60 秒：超时按失败报出，不无限等待，
 * 开发板上设备挂起时探针仍能退出。 */
static HRESULT
WaitGpu(DmlRun *run)
{
   ID3D12CommandList *lists[1];
   HRESULT hr = run->list->Close();

   if (FAILED(hr))
      return hr;
   lists[0] = run->list;
   run->queue->ExecuteCommandLists(1, lists);
   run->fence_value++;
   hr = run->queue->Signal(run->fence, run->fence_value);
   if (FAILED(hr))
      return hr;
   if (run->fence->GetCompletedValue() < run->fence_value) {
      hr = run->fence->SetEventOnCompletion(run->fence_value, run->fence_event);
      if (FAILED(hr))
         return hr;
      const DWORD wait = WaitForSingleObject(run->fence_event, 60000);
      if (wait != WAIT_OBJECT_0)
         return HRESULT_FROM_WIN32(wait == WAIT_TIMEOUT ? ERROR_TIMEOUT : GetLastError());
   }
   hr = run->alloc->Reset();
   if (FAILED(hr))
      return hr;
   return run->list->Reset(run->alloc, nullptr);
}

/* 设备被移除时打印两个 GetDeviceRemovedReason 并记下，其后的项不再运行。 */
static void
UpdateDeviceState(DmlRun *run)
{
   if (g_device_removed)
      return;
   const HRESULT d3d = run->dev->GetDeviceRemovedReason();
   const HRESULT dml = run->dml->GetDeviceRemovedReason();
   if (d3d == S_OK && dml == S_OK)
      return;
   printf("DMLP-REMOVED d3d12=0x%08lx dml=0x%08lx\n", (unsigned long)d3d, (unsigned long)dml);
   g_device_removed = 1;
}

static bool
SkipIfRemoved(const char *name)
{
   if (!g_device_removed)
      return false;
   ReportTest(name, -1, "reason=device_removed");
   return true;
}

/* 一项算子的全部中间对象。步骤之间传递，函数返回时统一释放。 */
struct OpRun {
   DmlRun *run = nullptr;
   std::vector<TensorArg> *args = nullptr;
   ComPtr<IDMLOperator> op;
   ComPtr<IDMLCompiledOperator> compiled;
   ComPtr<IDMLOperatorInitializer> initializer;
   ComPtr<IDMLBindingTable> table;
   ComPtr<IDMLCommandRecorder> recorder;
   ComPtr<ID3D12DescriptorHeap> heap;
   DML_BINDING_PROPERTIES init_props = {};
   DML_BINDING_PROPERTIES exec_props = {};
   DML_BINDING_TABLE_DESC table_desc = {};
   ComPtr<ID3D12Resource> temp;
   ComPtr<ID3D12Resource> persistent;
   std::vector<ComPtr<ID3D12Resource>> inputs;
   std::vector<ComPtr<ID3D12Resource>> uploads;
   std::vector<DML_BUFFER_BINDING> input_bindings;
   std::vector<DML_BINDING_DESC> input_descs;
   ComPtr<ID3D12Resource> output;
   ComPtr<ID3D12Resource> readback;
   DML_BUFFER_BINDING temp_binding = {};
   DML_BUFFER_BINDING persistent_binding = {};
   DML_BUFFER_BINDING output_binding = {};
   DML_BINDING_DESC output_desc = {};
   UINT descriptor_count = 0;
};

/* 打一步的返回码；失败时把步名与返回码写进原因。 */
static bool
StepOk(const char *name, const char *step, HRESULT hr, char *why, size_t why_cap)
{
   printf("DMLP-RUN name=%s step=%s hr=0x%08lx\n", name, step, (unsigned long)hr);
   if (SUCCEEDED(hr))
      return true;
   SetWhy(why, why_cap, "step=%s hr=0x%08lx", step, (unsigned long)hr);
   return false;
}

/* 初始化：建初始化器、取绑定需求、建描述符堆与临时/持久缓冲，派发初始化器并等完成。 */
static HRESULT
InitStep(OpRun *ctx)
{
   DmlRun *run = ctx->run;
   IDMLCompiledOperator *compiled_ops[1];
   ID3D12DescriptorHeap *heaps[1];
   DML_BINDING_DESC temp_desc;
   DML_BINDING_DESC persistent_desc;
   UINT64 temp_size;
   UINT64 persistent_size;
   HRESULT hr;

   compiled_ops[0] = ctx->compiled.Get();
   hr = run->dml->CreateOperatorInitializer(1, compiled_ops, IID_PPV_ARGS(&ctx->initializer));
   if (FAILED(hr))
      return hr;

   ctx->init_props = ctx->initializer->GetBindingProperties();
   ctx->exec_props = ctx->compiled->GetBindingProperties();
   ctx->descriptor_count = ctx->init_props.RequiredDescriptorCount;
   if (ctx->exec_props.RequiredDescriptorCount > ctx->descriptor_count)
      ctx->descriptor_count = ctx->exec_props.RequiredDescriptorCount;
   if (ctx->descriptor_count == 0)
      ctx->descriptor_count = 1; /* 描述符堆不接受 0 个描述符；多建一个不影响绑定 */

   D3D12_DESCRIPTOR_HEAP_DESC heap_desc;
   memset(&heap_desc, 0, sizeof(heap_desc));
   heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
   heap_desc.NumDescriptors = ctx->descriptor_count;
   heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
   hr = run->dev->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&ctx->heap));
   if (FAILED(hr))
      return hr;
   heaps[0] = ctx->heap.Get();
   run->list->SetDescriptorHeaps(1, heaps);

   ctx->table_desc.Dispatchable = ctx->initializer.Get();
   ctx->table_desc.CPUDescriptorHandle = ctx->heap->GetCPUDescriptorHandleForHeapStart();
   ctx->table_desc.GPUDescriptorHandle = ctx->heap->GetGPUDescriptorHandleForHeapStart();
   ctx->table_desc.SizeInDescriptors = ctx->descriptor_count;
   hr = run->dml->CreateBindingTable(&ctx->table_desc, IID_PPV_ARGS(&ctx->table));
   if (FAILED(hr))
      return hr;
   hr = run->dml->CreateCommandRecorder(IID_PPV_ARGS(&ctx->recorder));
   if (FAILED(hr))
      return hr;

   temp_size = ctx->init_props.TemporaryResourceSize > ctx->exec_props.TemporaryResourceSize
                  ? ctx->init_props.TemporaryResourceSize
                  : ctx->exec_props.TemporaryResourceSize;
   persistent_size = ctx->exec_props.PersistentResourceSize;
   if (temp_size != 0) {
      hr = CreateBuffer(run->dev, D3D12_HEAP_TYPE_DEFAULT, RoundUp(temp_size, DML_TEMPORARY_BUFFER_ALIGNMENT),
                        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &ctx->temp);
      if (FAILED(hr))
         return hr;
   }
   if (persistent_size != 0) {
      hr = CreateBuffer(run->dev, D3D12_HEAP_TYPE_DEFAULT,
                        RoundUp(persistent_size, DML_PERSISTENT_BUFFER_ALIGNMENT),
                        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &ctx->persistent);
      if (FAILED(hr))
         return hr;
   }

   if (temp_size != 0) {
      ctx->temp_binding.Buffer = ctx->temp.Get();
      ctx->temp_binding.Offset = 0;
      ctx->temp_binding.SizeInBytes = temp_size;
      temp_desc.Type = DML_BINDING_TYPE_BUFFER;
      temp_desc.Desc = &ctx->temp_binding;
      ctx->table->BindTemporaryResource(&temp_desc);
   }
   if (persistent_size != 0) {
      /* 持久缓冲是初始化器的输出 */
      ctx->persistent_binding.Buffer = ctx->persistent.Get();
      ctx->persistent_binding.Offset = 0;
      ctx->persistent_binding.SizeInBytes = persistent_size;
      persistent_desc.Type = DML_BINDING_TYPE_BUFFER;
      persistent_desc.Desc = &ctx->persistent_binding;
      ctx->table->BindOutputs(1, &persistent_desc);
   }
   ctx->recorder->RecordDispatch(run->list, ctx->initializer.Get(), ctx->table.Get());
   return WaitGpu(run);
}

/* 绑定：把输入拷进默认堆缓冲并转成 UNORDERED_ACCESS，建输出缓冲，改绑编译后的算子。 */
static HRESULT
BindStep(OpRun *ctx)
{
   DmlRun *run = ctx->run;
   const size_t input_count = ctx->args->size() - 1;
   HRESULT hr;

   ctx->inputs.resize(input_count);
   ctx->uploads.resize(input_count);
   ctx->input_bindings.resize(input_count);
   ctx->input_descs.resize(input_count);

   for (size_t i = 0; i < input_count; i++) {
      const TensorArg &arg = (*ctx->args)[i];
      void *mapped = nullptr;
      if (!arg.present) {
         /* 可选张量没有给：只占一个"无绑定"位，不建资源 */
         ctx->input_descs[i].Type = DML_BINDING_TYPE_NONE;
         ctx->input_descs[i].Desc = nullptr;
         continue;
      }
      hr = CreateBuffer(run->dev, D3D12_HEAP_TYPE_DEFAULT, arg.bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                        &ctx->inputs[i]);
      if (FAILED(hr))
         return hr;
      hr = CreateBuffer(run->dev, D3D12_HEAP_TYPE_UPLOAD, RoundUp(arg.bytes, 512), D3D12_RESOURCE_FLAG_NONE,
                        &ctx->uploads[i]);
      if (FAILED(hr))
         return hr;
      hr = ctx->uploads[i]->Map(0, nullptr, &mapped);
      if (FAILED(hr))
         return hr;
      memcpy(mapped, arg.data, (size_t)arg.bytes);
      ctx->uploads[i]->Unmap(0, nullptr);
      run->list->CopyBufferRegion(ctx->inputs[i].Get(), 0, ctx->uploads[i].Get(), 0, arg.bytes);
   }

   const TensorArg &out = ctx->args->back();
   hr = CreateBuffer(run->dev, D3D12_HEAP_TYPE_DEFAULT, out.bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                     &ctx->output);
   if (FAILED(hr))
      return hr;

   /* 拷贝完成后再转状态：DirectML 的绑定要求缓冲在 UNORDERED_ACCESS 状态 */
   for (size_t i = 0; i < input_count; i++) {
      D3D12_RESOURCE_BARRIER barrier;
      if (!(*ctx->args)[i].present)
         continue;
      memset(&barrier, 0, sizeof(barrier));
      barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      barrier.Transition.pResource = ctx->inputs[i].Get();
      barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
      barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
      barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
      run->list->ResourceBarrier(1, &barrier);
   }
   hr = WaitGpu(run);
   if (FAILED(hr))
      return hr;

   ctx->table_desc.Dispatchable = ctx->compiled.Get();
   hr = ctx->table->Reset(&ctx->table_desc);
   if (FAILED(hr))
      return hr;

   if (ctx->temp) {
      DML_BINDING_DESC desc;
      desc.Type = DML_BINDING_TYPE_BUFFER;
      desc.Desc = &ctx->temp_binding;
      ctx->table->BindTemporaryResource(&desc);
   }
   if (ctx->persistent) {
      DML_BINDING_DESC desc;
      desc.Type = DML_BINDING_TYPE_BUFFER;
      desc.Desc = &ctx->persistent_binding;
      ctx->table->BindPersistentResource(&desc);
   }
   for (size_t i = 0; i < input_count; i++) {
      if (!(*ctx->args)[i].present)
         continue; /* 描述已按"无绑定"填好 */
      ctx->input_bindings[i].Buffer = ctx->inputs[i].Get();
      ctx->input_bindings[i].Offset = 0;
      ctx->input_bindings[i].SizeInBytes = (*ctx->args)[i].bytes;
      ctx->input_descs[i].Type = DML_BINDING_TYPE_BUFFER;
      ctx->input_descs[i].Desc = &ctx->input_bindings[i];
   }
   ctx->table->BindInputs((UINT)input_count, ctx->input_descs.data());
   ctx->output_binding.Buffer = ctx->output.Get();
   ctx->output_binding.Offset = 0;
   ctx->output_binding.SizeInBytes = out.bytes;
   ctx->output_desc.Type = DML_BINDING_TYPE_BUFFER;
   ctx->output_desc.Desc = &ctx->output_binding;
   ctx->table->BindOutputs(1, &ctx->output_desc);
   return S_OK;
}

/* 派发编译后的算子并等完成。命令列表在每次提交之后复位，描述符堆的绑定随之清掉，
 * 因此派发之前要重新设一次。 */
static HRESULT
DispatchStep(OpRun *ctx)
{
   ID3D12DescriptorHeap *heaps[1];

   heaps[0] = ctx->heap.Get();
   ctx->run->list->SetDescriptorHeaps(1, heaps);
   ctx->recorder->RecordDispatch(ctx->run->list, ctx->compiled.Get(), ctx->table.Get());
   return WaitGpu(ctx->run);
}

/* 回读：UAV 屏障、转到 COPY_SOURCE、拷进回读堆、映射读进调用方的缓冲。 */
static HRESULT
ReadbackStep(OpRun *ctx)
{
   DmlRun *run = ctx->run;
   const TensorArg &out = ctx->args->back();
   D3D12_RESOURCE_BARRIER barrier;
   D3D12_RANGE read_range;
   D3D12_RANGE no_range;
   void *mapped = nullptr;
   HRESULT hr;

   hr = CreateBuffer(run->dev, D3D12_HEAP_TYPE_READBACK, RoundUp(out.bytes, 512), D3D12_RESOURCE_FLAG_NONE,
                     &ctx->readback);
   if (FAILED(hr))
      return hr;

   memset(&barrier, 0, sizeof(barrier));
   barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
   barrier.UAV.pResource = ctx->output.Get();
   run->list->ResourceBarrier(1, &barrier);

   memset(&barrier, 0, sizeof(barrier));
   barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   barrier.Transition.pResource = ctx->output.Get();
   barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
   barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
   run->list->ResourceBarrier(1, &barrier);

   run->list->CopyBufferRegion(ctx->readback.Get(), 0, ctx->output.Get(), 0, out.bytes);
   hr = WaitGpu(run);
   if (FAILED(hr))
      return hr;

   read_range.Begin = 0;
   read_range.End = (SIZE_T)out.bytes;
   hr = ctx->readback->Map(0, &read_range, &mapped);
   if (FAILED(hr))
      return hr;
   memcpy(const_cast<void *>(out.data), mapped, (size_t)out.bytes);
   no_range.Begin = 0;
   no_range.End = 0;
   ctx->readback->Unmap(0, &no_range);
   return S_OK;
}

/* 跑一项算子：六步依次执行，每步的返回码打一行；失败时原因写进 why。 */
static HRESULT
RunOperator(DmlRun *run, const char *name, const DML_OPERATOR_DESC *op_desc, std::vector<TensorArg> &args,
            char *why, size_t why_cap)
{
   OpRun ctx;
   HRESULT hr;

   ctx.run = run;
   ctx.args = &args;

   hr = run->dml->CreateOperator(op_desc, IID_PPV_ARGS(&ctx.op));
   if (!StepOk(name, "create_op", hr, why, why_cap)) {
      UpdateDeviceState(run);
      return hr;
   }
   hr = run->dml->CompileOperator(ctx.op.Get(), DML_EXECUTION_FLAG_NONE, IID_PPV_ARGS(&ctx.compiled));
   if (!StepOk(name, "compile", hr, why, why_cap)) {
      UpdateDeviceState(run);
      return hr;
   }
   hr = InitStep(&ctx);
   if (!StepOk(name, "init", hr, why, why_cap)) {
      UpdateDeviceState(run);
      return hr;
   }
   hr = BindStep(&ctx);
   if (!StepOk(name, "bind", hr, why, why_cap)) {
      UpdateDeviceState(run);
      return hr;
   }
   hr = DispatchStep(&ctx);
   if (!StepOk(name, "dispatch", hr, why, why_cap)) {
      UpdateDeviceState(run);
      return hr;
   }
   hr = ReadbackStep(&ctx);
   if (!StepOk(name, "readback", hr, why, why_cap)) {
      UpdateDeviceState(run);
      return hr;
   }
   return S_OK;
}

/* ---- 张量描述与比对 ---------------------------------------------------------- */

/* 张量字节数：元素数乘元素大小。张量按打包存放，这就是 DMLCalcBufferTensorSize 给出的
 * 最小大小，也是绑定范围的字节数。 */
static UINT64
TensorBytes(DML_TENSOR_DATA_TYPE type, size_t count)
{
   const UINT64 element = (type == DML_TENSOR_DATA_TYPE_FLOAT16) ? 2u : 4u;
   return (UINT64)count * element;
}

static DML_BUFFER_TENSOR_DESC
BufferTensor(DML_TENSOR_DATA_TYPE type, const UINT *sizes, UINT64 bytes)
{
   DML_BUFFER_TENSOR_DESC desc;

   memset(&desc, 0, sizeof(desc));
   desc.DataType = type;
   desc.Flags = DML_TENSOR_FLAG_NONE;
   desc.DimensionCount = 4; /* DirectML 1.0 的元素级算子与 1×1、GEMM 都要 4 维 */
   desc.Sizes = sizes;
   desc.Strides = nullptr;
   desc.TotalTensorSizeInBytes = bytes;
   desc.GuaranteedBaseOffsetAlignment = 0;
   return desc;
}

/* 逐位比较一组 fp32 结果与 CPU 参照；首个不符的下标、期望值与实际值（含位型）打进原因。 */
static bool
CompareF32(const char *name, const float *got, const float *want, size_t count, char *why, size_t why_cap)
{
   for (size_t i = 0; i < count; i++) {
      if (memcmp(&got[i], &want[i], sizeof(float)) != 0) {
         unsigned got_bits;
         unsigned want_bits;
         memcpy(&got_bits, &got[i], sizeof(got_bits));
         memcpy(&want_bits, &want[i], sizeof(want_bits));
         printf("DMLP-CHECK name=%s index=%zu expected=%.9g (0x%08x) actual=%.9g (0x%08x)\n", name, i,
                (double)want[i], want_bits, (double)got[i], got_bits);
         SetWhy(why, why_cap, "mismatch index=%zu expected=%.9g (0x%08x) actual=%.9g (0x%08x)", i,
                (double)want[i], want_bits, (double)got[i], got_bits);
         return false;
      }
   }
   printf("DMLP-CHECK name=%s elements=%zu mismatch=none\n", name, count);
   return true;
}

/* 逐位比较一组 fp16 结果与 CPU 参照。半精度的每个值都能精确转成单精度，比较按单精度做，
 * 报出时一并写半精度的位型。 */
static bool
CompareF16(const char *name, const UINT16 *got, const float *want, size_t count, char *why, size_t why_cap)
{
   for (size_t i = 0; i < count; i++) {
      const float actual = FloatFromHalf(got[i]);
      if (memcmp(&actual, &want[i], sizeof(float)) != 0) {
         const UINT16 want_half = HalfFromFloat(want[i]);
         printf("DMLP-CHECK name=%s index=%zu expected=%.9g (0x%04x) actual=%.9g (0x%04x)\n", name, i,
                (double)want[i], (unsigned)want_half, (double)actual, (unsigned)got[i]);
         SetWhy(why, why_cap, "mismatch index=%zu expected=%.9g (0x%04x) actual=%.9g (0x%04x)", i,
                (double)want[i], (unsigned)want_half, (double)actual, (unsigned)got[i]);
         return false;
      }
   }
   printf("DMLP-CHECK name=%s elements=%zu mismatch=none\n", name, count);
   return true;
}

struct SampleF32 {
   size_t index;
   float value;
};

/* 抽样值：确认程序里的生成式与期望值脚本算的是同一个数列。 */
static bool
CheckSamples(const char *name, const float *got, const SampleF32 *samples, size_t count, char *why,
             size_t why_cap)
{
   for (size_t i = 0; i < count; i++) {
      if (memcmp(&got[samples[i].index], &samples[i].value, sizeof(float)) != 0) {
         unsigned got_bits;
         unsigned want_bits;
         memcpy(&got_bits, &got[samples[i].index], sizeof(got_bits));
         memcpy(&want_bits, &samples[i].value, sizeof(want_bits));
         printf("DMLP-SAMPLE name=%s index=%zu expected=%.9g (0x%08x) actual=%.9g (0x%08x)\n", name,
                samples[i].index, (double)samples[i].value, want_bits, (double)got[samples[i].index], got_bits);
         SetWhy(why, why_cap, "sample index=%zu expected=%.9g (0x%08x) actual=%.9g (0x%08x)", samples[i].index,
                (double)samples[i].value, want_bits, (double)got[samples[i].index], got_bits);
         return false;
      }
   }
   return true;
}

/* double 累加的总和。各项都是 2 的负幂的整数倍，累加在 double 里精确。 */
static double
SumF64(const float *values, size_t count)
{
   double sum = 0.0;
   for (size_t i = 0; i < count; i++)
      sum += (double)values[i];
   return sum;
}

static bool
CheckSum(const char *name, double got, double want, char *why, size_t why_cap)
{
   printf("DMLP-SUM name=%s sum=%.17g expected=%.17g\n", name, got, want);
   if (got == want)
      return true;
   SetWhy(why, why_cap, "sum=%.17g expected=%.17g", got, want);
   return false;
}

/* ---- dml_add：fp32 逐元素加 -------------------------------------------------- */

static void
TestAddF32(DmlRun *run)
{
   static const char *name = "dml_add";
   static const SampleF32 samples[] = {
      { 0, -93.5f },
      { 1, -91.8125f },
      { 1023, -52.25f },
      { 65535, 31.9375f },
      { 1048575, -59.6875f },
   };
   const size_t count = (size_t)1u << 20;

   if (SkipIfRemoved(name))
      return;

   std::vector<float> a(count);
   std::vector<float> b(count);
   std::vector<float> want(count);
   std::vector<float> got(count);
   for (size_t i = 0; i < count; i++) {
      a[i] = (float)((double)((7ull * i) % 1000) / 8.0 - 62.5);
      b[i] = (float)((double)((13ull * i) % 997) / 16.0 - 31.0);
      want[i] = (float)((double)a[i] + (double)b[i]);
   }

   UINT sizes[4] = { 1, 1, 1, (UINT)count };
   const UINT64 bytes = TensorBytes(DML_TENSOR_DATA_TYPE_FLOAT32, count);
   DML_BUFFER_TENSOR_DESC bt_a = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT32, sizes, bytes);
   DML_BUFFER_TENSOR_DESC bt_b = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT32, sizes, bytes);
   DML_BUFFER_TENSOR_DESC bt_out = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT32, sizes, bytes);
   DML_TENSOR_DESC td_a = { DML_TENSOR_TYPE_BUFFER, &bt_a };
   DML_TENSOR_DESC td_b = { DML_TENSOR_TYPE_BUFFER, &bt_b };
   DML_TENSOR_DESC td_out = { DML_TENSOR_TYPE_BUFFER, &bt_out };
   DML_ELEMENT_WISE_ADD_OPERATOR_DESC add = { &td_a, &td_b, &td_out };
   DML_OPERATOR_DESC op = { DML_OPERATOR_ELEMENT_WISE_ADD, &add };
   std::vector<TensorArg> args = {
      { td_a, a.data(), bytes },
      { td_b, b.data(), bytes },
      { td_out, got.data(), bytes },
   };
   char why[512] = "";

   const HRESULT hr = RunOperator(run, name, &op, args, why, sizeof(why));
   if (FAILED(hr)) {
      ReportTest(name, 0, why);
      return;
   }
   if (!CompareF32(name, got.data(), want.data(), count, why, sizeof(why)) ||
       !CheckSamples(name, got.data(), samples, sizeof(samples) / sizeof(samples[0]), why, sizeof(why)) ||
       !CheckSum(name, SumF64(got.data(), count), 64653.3125, why, sizeof(why))) {
      ReportTest(name, 0, why);
      return;
   }
   ReportTest(name, 1, "");
}

/* ---- dml_gemm：fp32 矩阵乘 ---------------------------------------------------- */

static void
TestGemm(DmlRun *run)
{
   static const char *name = "dml_gemm";
   static const size_t dim = 64;
   static const SampleF32 samples[] = {
      { 0, 3.625f },
      { 17 * 64 + 42, 0.125f },
      { 63 * 64 + 63, 1.59375f },
   };

   if (SkipIfRemoved(name))
      return;

   std::vector<float> a(dim * dim);
   std::vector<float> b(dim * dim);
   std::vector<float> want(dim * dim);
   std::vector<float> got(dim * dim);
   for (size_t m = 0; m < dim; m++) {
      for (size_t k = 0; k < dim; k++)
         a[m * dim + k] = (float)((double)((3 * m + 5 * k) % 17) / 4.0 - 2.0);
   }
   for (size_t k = 0; k < dim; k++) {
      for (size_t n = 0; n < dim; n++)
         b[k * dim + n] = (float)((double)((7 * k + 11 * n) % 13) / 8.0 - 0.75);
   }
   for (size_t m = 0; m < dim; m++) {
      for (size_t n = 0; n < dim; n++) {
         double acc = 0.0;
         for (size_t k = 0; k < dim; k++)
            acc += (double)a[m * dim + k] * (double)b[k * dim + n];
         want[m * dim + n] = (float)acc;
      }
   }

   /* GEMM 的四个张量都是 4 维 {BatchCount, ChannelCount, M, N}，这里批量都是 1 */
   UINT sizes[4] = { 1, 1, (UINT)dim, (UINT)dim };
   const UINT64 bytes = TensorBytes(DML_TENSOR_DATA_TYPE_FLOAT32, dim * dim);
   DML_BUFFER_TENSOR_DESC bt_a = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT32, sizes, bytes);
   DML_BUFFER_TENSOR_DESC bt_b = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT32, sizes, bytes);
   DML_BUFFER_TENSOR_DESC bt_out = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT32, sizes, bytes);
   DML_TENSOR_DESC td_a = { DML_TENSOR_TYPE_BUFFER, &bt_a };
   DML_TENSOR_DESC td_b = { DML_TENSOR_TYPE_BUFFER, &bt_b };
   DML_TENSOR_DESC td_out = { DML_TENSOR_TYPE_BUFFER, &bt_out };
   DML_GEMM_OPERATOR_DESC gemm = { &td_a, &td_b, nullptr, &td_out, DML_MATRIX_TRANSFORM_NONE,
                                   DML_MATRIX_TRANSFORM_NONE, 1.0f, 0.0f, nullptr };
   DML_OPERATOR_DESC op = { DML_OPERATOR_GEMM, &gemm };
   std::vector<TensorArg> args = {
      { td_a, a.data(), bytes },
      { td_b, b.data(), bytes },
      AbsentTensor(), /* C 没有给，Beta 为 0 时用不到 */
      { td_out, got.data(), bytes },
   };
   char why[512] = "";

   const HRESULT hr = RunOperator(run, name, &op, args, why, sizeof(why));
   if (FAILED(hr)) {
      ReportTest(name, 0, why);
      return;
   }
   if (!CompareF32(name, got.data(), want.data(), dim * dim, why, sizeof(why)) ||
       !CheckSamples(name, got.data(), samples, sizeof(samples) / sizeof(samples[0]), why, sizeof(why)) ||
       !CheckSum(name, SumF64(got.data(), dim * dim), -9.96875, why, sizeof(why))) {
      ReportTest(name, 0, why);
      return;
   }
   ReportTest(name, 1, "");
}

/* ---- dml_conv：fp32 互相关 ---------------------------------------------------- */

static void
TestConv(DmlRun *run)
{
   static const char *name = "dml_conv";
   static const size_t side = 8;   /* 输入 1×1×8×8 */
   static const size_t kernel = 3; /* 滤波器 1×1×3×3 */
   static const size_t out_side = 6;
   static const SampleF32 samples[] = {
      { 0, 2.375f },
      { 2 * 6 + 3, 0.125f },
      { 5 * 6 + 5, 2.375f },
   };
   /* 水平 Sobel 核除以 4，互相关、步长 1、无填充 */
   static const float filter[kernel * kernel] = { 0.25f, 0.0f, -0.25f, 0.5f, 0.0f, -0.5f, 0.25f, 0.0f, -0.25f };

   if (SkipIfRemoved(name))
      return;

   std::vector<float> input(side * side);
   std::vector<float> want(out_side * out_side);
   std::vector<float> got(out_side * out_side);
   for (size_t h = 0; h < side; h++) {
      for (size_t w = 0; w < side; w++)
         input[h * side + w] = (float)((double)((8 * h + w) % 9) / 2.0 - 2.0);
   }
   for (size_t y = 0; y < out_side; y++) {
      for (size_t x = 0; x < out_side; x++) {
         double acc = 0.0;
         for (size_t fy = 0; fy < kernel; fy++) {
            for (size_t fx = 0; fx < kernel; fx++)
               acc += (double)input[(y + fy) * side + (x + fx)] * (double)filter[fy * kernel + fx];
         }
         want[y * out_side + x] = (float)acc;
      }
   }

   UINT input_sizes[4] = { 1, 1, (UINT)side, (UINT)side };
   UINT filter_sizes[4] = { 1, 1, (UINT)kernel, (UINT)kernel };
   UINT output_sizes[4] = { 1, 1, (UINT)out_side, (UINT)out_side };
   const UINT64 input_bytes = TensorBytes(DML_TENSOR_DATA_TYPE_FLOAT32, side * side);
   const UINT64 filter_bytes = TensorBytes(DML_TENSOR_DATA_TYPE_FLOAT32, kernel * kernel);
   const UINT64 output_bytes = TensorBytes(DML_TENSOR_DATA_TYPE_FLOAT32, out_side * out_side);
   DML_BUFFER_TENSOR_DESC bt_input = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT32, input_sizes, input_bytes);
   DML_BUFFER_TENSOR_DESC bt_filter = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT32, filter_sizes, filter_bytes);
   DML_BUFFER_TENSOR_DESC bt_output = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT32, output_sizes, output_bytes);
   DML_TENSOR_DESC td_input = { DML_TENSOR_TYPE_BUFFER, &bt_input };
   DML_TENSOR_DESC td_filter = { DML_TENSOR_TYPE_BUFFER, &bt_filter };
   DML_TENSOR_DESC td_output = { DML_TENSOR_TYPE_BUFFER, &bt_output };
   /* DimensionCount 是空间维的个数：4 维张量（NCHW）时为 2，数组按 {H, W} 给 */
   UINT strides[2] = { 1, 1 };
   UINT dilations[2] = { 1, 1 };
   UINT start_padding[2] = { 0, 0 };
   UINT end_padding[2] = { 0, 0 };
   UINT output_padding[2] = { 0, 0 };
   DML_CONVOLUTION_OPERATOR_DESC conv = { &td_input,  &td_filter, nullptr,       &td_output,
                                          DML_CONVOLUTION_MODE_CROSS_CORRELATION, DML_CONVOLUTION_DIRECTION_FORWARD,
                                          2,         strides,    dilations,     start_padding,
                                          end_padding, output_padding, 1,         nullptr };
   DML_OPERATOR_DESC op = { DML_OPERATOR_CONVOLUTION, &conv };
   std::vector<TensorArg> args = {
      { td_input, input.data(), input_bytes },
      { td_filter, filter, filter_bytes },
      AbsentTensor(), /* Bias 没有给 */
      { td_output, got.data(), output_bytes },
   };
   char why[512] = "";

   const HRESULT hr = RunOperator(run, name, &op, args, why, sizeof(why));
   if (FAILED(hr)) {
      ReportTest(name, 0, why);
      return;
   }
   if (!CompareF32(name, got.data(), want.data(), out_side * out_side, why, sizeof(why)) ||
       !CheckSamples(name, got.data(), samples, sizeof(samples) / sizeof(samples[0]), why, sizeof(why)) ||
       !CheckSum(name, SumF64(got.data(), out_side * out_side), 11.25, why, sizeof(why))) {
      ReportTest(name, 0, why);
      return;
   }
   ReportTest(name, 1, "");
}

/* ---- dml_add_f16：fp16 逐元素加 ------------------------------------------------ */

static void
TestAddF16(DmlRun *run)
{
   static const char *name = "dml_add_f16";
   static const size_t count = 4096;
   static const SampleF32 samples[] = {
      { 0, -46.75f },
      { 1, -44.75f },
      { 4095, -9.25f },
   };

   if (SkipIfRemoved(name))
      return;

   /* 先查设备是否支持 fp16 张量；不支持时 SKIP，不判失败 */
   DML_FEATURE_QUERY_TENSOR_DATA_TYPE_SUPPORT query = { DML_TENSOR_DATA_TYPE_FLOAT16 };
   DML_FEATURE_DATA_TENSOR_DATA_TYPE_SUPPORT support = {};
   const HRESULT query_hr = run->dml->CheckFeatureSupport(DML_FEATURE_TENSOR_DATA_TYPE_SUPPORT, sizeof(query),
                                                          &query, sizeof(support), &support);
   printf("DMLP-CAPS fp16 hr=0x%08lx supported=%u\n", (unsigned long)query_hr, (unsigned)support.IsSupported);
   if (FAILED(query_hr) || !support.IsSupported) {
      printf("TEST %-12s SKIP reason=fp16_unsupported hr=0x%08lx supported=%u\n", name, (unsigned long)query_hr,
             (unsigned)support.IsSupported);
      return;
   }

   std::vector<UINT16> a(count);
   std::vector<UINT16> b(count);
   std::vector<float> want(count);
   std::vector<UINT16> got(count);
   for (size_t i = 0; i < count; i++) {
      const float av = (float)((double)((5ull * i) % 249) / 4.0 - 31.0);
      const float bv = (float)((double)((3ull * i) % 127) / 4.0 - 15.75);
      a[i] = HalfFromFloat(av);
      b[i] = HalfFromFloat(bv);
      want[i] = (float)((double)av + (double)bv);
   }

   UINT sizes[4] = { 1, 1, 1, (UINT)count };
   const UINT64 bytes = TensorBytes(DML_TENSOR_DATA_TYPE_FLOAT16, count);
   DML_BUFFER_TENSOR_DESC bt_a = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT16, sizes, bytes);
   DML_BUFFER_TENSOR_DESC bt_b = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT16, sizes, bytes);
   DML_BUFFER_TENSOR_DESC bt_out = BufferTensor(DML_TENSOR_DATA_TYPE_FLOAT16, sizes, bytes);
   DML_TENSOR_DESC td_a = { DML_TENSOR_TYPE_BUFFER, &bt_a };
   DML_TENSOR_DESC td_b = { DML_TENSOR_TYPE_BUFFER, &bt_b };
   DML_TENSOR_DESC td_out = { DML_TENSOR_TYPE_BUFFER, &bt_out };
   DML_ELEMENT_WISE_ADD_OPERATOR_DESC add = { &td_a, &td_b, &td_out };
   DML_OPERATOR_DESC op = { DML_OPERATOR_ELEMENT_WISE_ADD, &add };
   std::vector<TensorArg> args = {
      { td_a, a.data(), bytes },
      { td_b, b.data(), bytes },
      { td_out, got.data(), bytes },
   };
   char why[512] = "";

   const HRESULT hr = RunOperator(run, name, &op, args, why, sizeof(why));
   if (FAILED(hr)) {
      ReportTest(name, 0, why);
      return;
   }
   if (!CompareF16(name, got.data(), want.data(), count, why, sizeof(why))) {
      ReportTest(name, 0, why);
      return;
   }
   /* 抽样值按半精度读到单精度后比对 */
   std::vector<float> as_float(count);
   for (size_t i = 0; i < count; i++)
      as_float[i] = FloatFromHalf(got[i]);
   if (!CheckSamples(name, as_float.data(), samples, sizeof(samples) / sizeof(samples[0]), why, sizeof(why)) ||
       !CheckSum(name, SumF64(as_float.data(), count), -440.5, why, sizeof(why))) {
      ReportTest(name, 0, why);
      return;
   }
   ReportTest(name, 1, "");
}

/* ---- 用法 -------------------------------------------------------------------- */

static void
Usage(void)
{
   printf("dmlprobe: DirectML operator probe (element-wise add fp32/fp16, GEMM, convolution).\n");
   printf("\n");
   printf("usage: dmlprobe [-warp] [-luid <high>:<low>] [-queue compute] [-dml <path>] [-h]\n");
   printf("\n");
   printf("  -warp            create the D3D12 device on the WARP adapter (PC self test)\n");
   printf("  -luid <h>:<l>    pick the adapter with this LUID (both fields hexadecimal)\n");
   printf("                   default: first hardware adapter that renders and is not an indirect display\n");
   printf("  -queue compute   always use a compute queue (PC self test of the compute path on WARP);\n");
   printf("                   default: compute below feature level 9_1 (core devices), direct otherwise\n");
   printf("  -dml <path>      load DirectML.dll from this path instead of the system one\n");
   printf("  -h               print this help\n");
   printf("\n");
   printf("Subtests: dml_add, dml_gemm, dml_conv, dml_add_f16. Each prints one TEST line and the\n");
   printf("program ends with RESULT pass=<n> fail=<n> exit=<n>. Results are compared bit for bit\n");
   printf("against a CPU reference. No window is opened and nothing is drawn on screen.\n");
   printf("On the board set RK_D3D12=1; set RK_D3D12_LEVEL=11_0 to request feature level 11_0.\n");
}

/* LUID 的两个字段都是十六进制，可带 0x 前缀。 */
static bool
ParseLuid(const char *text, LUID *out)
{
   char *end = nullptr;
   const unsigned long high = strtoul(text, &end, 16);

   if (end == text || *end != ':')
      return false;
   const char *low_text = end + 1;
   const unsigned long low = strtoul(low_text, &end, 16);
   if (end == low_text || *end != '\0')
      return false;
   out->HighPart = (LONG)high;
   out->LowPart = (DWORD)low;
   return true;
}

/* 设备等级：RK_D3D12_LEVEL 为 11_0 时按 11_0 建，为 generic 时按 ML 档建，否则按核心级建。 */
static D3D_FEATURE_LEVEL
RequestedLevel(const char **source)
{
   char text[64] = "";

   const DWORD n = GetEnvironmentVariableA("RK_D3D12_LEVEL", text, (DWORD)sizeof(text));
   if (n > 0 && n < sizeof(text) && strncmp(text, "11_0", 4) == 0) {
      *source = "RK_D3D12_LEVEL";
      return D3D_FEATURE_LEVEL_11_0;
   }
   if (n > 0 && n < sizeof(text) && _stricmp(text, "generic") == 0) {
      *source = "RK_D3D12_LEVEL";
      return D3D_FEATURE_LEVEL_1_0_GENERIC;
   }
   *source = "default";
   return D3D_FEATURE_LEVEL_1_0_CORE;
}

int
main(int argc, char **argv)
{
   typedef HRESULT(WINAPI * PfnDMLCreateDevice1)(ID3D12Device *, DML_CREATE_DEVICE_FLAGS, DML_FEATURE_LEVEL,
                                                 REFIID, void **);
   bool warp = false;
   bool luid_given = false;
   bool help = false;
   bool force_compute = false;
   LUID want_luid = {};
   WCHAR dml_path[MAX_PATH] = L"DirectML.dll";
   const char *level_source = "default";
   D3D_FEATURE_LEVEL level;
   char arch[8];

   for (int i = 1; i < argc; i++) {
      if (strcmp(argv[i], "-warp") == 0) {
         warp = true;
      } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
         help = true;
      } else if (strcmp(argv[i], "-luid") == 0 && i + 1 < argc) {
         if (!ParseLuid(argv[++i], &want_luid)) {
            printf("dmlprobe: -luid expects <high>:<low> in hexadecimal\n");
            return 2;
         }
         luid_given = true;
      } else if (strcmp(argv[i], "-queue") == 0 && i + 1 < argc) {
         if (strcmp(argv[++i], "compute") != 0) {
            printf("dmlprobe: -queue accepts only 'compute'\n");
            return 2;
         }
         force_compute = true;
      } else if (strcmp(argv[i], "-dml") == 0 && i + 1 < argc) {
         i++;
         if (MultiByteToWideChar(CP_ACP, 0, argv[i], -1, dml_path, MAX_PATH) == 0) {
            printf("dmlprobe: cannot use the -dml path\n");
            return 2;
         }
      } else {
         printf("dmlprobe: unknown argument '%s'\n", argv[i]);
         Usage();
         return 2;
      }
   }
   if (help) {
      Usage();
      return 0;
   }
   if (warp && luid_given) {
      printf("dmlprobe: -warp and -luid cannot be used together\n");
      return 2;
   }

   level = RequestedLevel(&level_source);
#if defined(_M_IX86)
   strcpy(arch, "x86");
#else
   SYSTEM_INFO system_info;
   GetSystemInfo(&system_info);
   strcpy(arch, system_info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? "arm64" : "x64");
#endif
   printf("DMLP-PROC pid=%lu arch=%s warp=%u level=%s level_source=%s\n", (unsigned long)GetCurrentProcessId(), arch,
          warp ? 1u : 0u, D3dLevelName(level), level_source);

   AdapterRow chosen = {};
   if (!ChooseAdapter(warp, luid_given, want_luid, &chosen))
      return 1;
   printf("DMLP-SELECT luid=%x:%x desc=\"%s\" warp=%u\n", (unsigned)chosen.luid.HighPart,
          (unsigned)chosen.luid.LowPart, chosen.desc, warp ? 1u : 0u);

   /* D3D12 设备与命令队列 */
   ComPtr<ID3D12Device> device;
   HRESULT hr = D3D12CreateDevice(chosen.adapter.Get(), level, IID_PPV_ARGS(&device));
   if (FAILED(hr)) {
      printf("DMLP-DEVICE hr=0x%08lx request=%s\n", (unsigned long)hr, D3dLevelName(level));
      for (const char *name : { "dml_add", "dml_gemm", "dml_conv", "dml_add_f16" })
         ReportTest(name, -1, "reason=no_d3d12_device");
      printf("RESULT pass=%d fail=%d exit=1\n", g_pass, g_fail);
      return 1;
   }
   static const D3D_FEATURE_LEVEL requested_levels[4] = { D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_0,
                                                          D3D_FEATURE_LEVEL_1_0_CORE,
                                                          D3D_FEATURE_LEVEL_1_0_GENERIC };
   D3D12_FEATURE_DATA_FEATURE_LEVELS levels = {};
   levels.NumFeatureLevels = 4;
   levels.pFeatureLevelsRequested = requested_levels;
   const HRESULT levels_hr = device->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &levels, sizeof(levels));
   printf("DMLP-DEVICE hr=0x%08lx request=%s levels_hr=0x%08lx max_fl=%s (0x%x)\n", (unsigned long)hr,
          D3dLevelName(level), (unsigned long)levels_hr,
          SUCCEEDED(levels_hr) ? D3dLevelName(levels.MaxSupportedFeatureLevel) : "unknown",
          SUCCEEDED(levels_hr) ? (unsigned)levels.MaxSupportedFeatureLevel : 0u);

   /* 队列类型按设备的最高功能等级选：核心级设备只有计算与复制队列，运行时对直接队列回
    * E_INVALIDARG；DirectML 的算子只用计算、拷贝与屏障，计算队列足以执行，官方样例在核心级
    * 设备上也建计算队列。1_0_GENERIC 允许哪些队列未查到原文，按样例同样建计算队列（推断：
    * 样例对 GENERIC 与核心级设备建的是同一种队列）。11_0 及以上沿用直接队列。等级查询失败时
    * 按请求的等级判断。-queue compute 不看等级、强制建计算队列，供电脑上在 WARP 上核这一路。 */
   const D3D_FEATURE_LEVEL device_level = SUCCEEDED(levels_hr) ? levels.MaxSupportedFeatureLevel : level;
   const bool use_compute = force_compute || device_level < D3D_FEATURE_LEVEL_9_1;
   const D3D12_COMMAND_LIST_TYPE list_type =
      use_compute ? D3D12_COMMAND_LIST_TYPE_COMPUTE : D3D12_COMMAND_LIST_TYPE_DIRECT;
   const char *const list_type_name = use_compute ? "compute" : "direct";
   printf("DMLP-QUEUE type=%s level=%s (0x%x) level_from=%s by=%s\n", list_type_name, D3dLevelName(device_level),
          (unsigned)device_level, SUCCEEDED(levels_hr) ? "max_fl" : "request", force_compute ? "option" : "level");

   D3D12_COMMAND_QUEUE_DESC queue_desc = {};
   queue_desc.Type = list_type;
   queue_desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
   DmlRun run;
   run.dev = device.Get();
   hr = device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&run.queue));
   if (FAILED(hr)) {
      printf("DMLP-ABORT reason=CreateCommandQueue type=%s hr=0x%08lx\n", list_type_name, (unsigned long)hr);
      for (const char *name : { "dml_add", "dml_gemm", "dml_conv", "dml_add_f16" })
         ReportTest(name, -1, "reason=no_command_queue");
      printf("RESULT pass=%d fail=%d exit=1\n", g_pass, g_fail);
      return 1;
   }
   hr = device->CreateCommandAllocator(list_type, IID_PPV_ARGS(&run.alloc));
   if (SUCCEEDED(hr))
      hr = device->CreateCommandList(0, list_type, run.alloc, nullptr, IID_PPV_ARGS(&run.list));
   if (SUCCEEDED(hr))
      hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&run.fence));
   run.fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
   if (FAILED(hr) || run.fence_event == nullptr) {
      printf("DMLP-ABORT reason=command_objects hr=0x%08lx event=%u\n", (unsigned long)hr,
             run.fence_event == nullptr ? 0u : 1u);
      for (const char *name : { "dml_add", "dml_gemm", "dml_conv", "dml_add_f16" })
         ReportTest(name, -1, "reason=no_command_objects");
      printf("RESULT pass=%d fail=%d exit=1\n", g_pass, g_fail);
      return 1;
   }

   /* DirectML：动态取 DMLCreateDevice1，不链导入库 */
   HMODULE dml_module = LoadLibraryW(dml_path);
   if (dml_module == nullptr) {
      printf("DMLP-ABORT reason=LoadLibraryW \"%ls\" error=%lu\n", dml_path, (unsigned long)GetLastError());
      for (const char *name : { "dml_add", "dml_gemm", "dml_conv", "dml_add_f16" })
         ReportTest(name, -1, "reason=no_directml_dll");
      printf("RESULT pass=%d fail=%d exit=1\n", g_pass, g_fail);
      return 1;
   }
   WCHAR module_path[MAX_PATH] = L"";
   char module_path_utf8[MAX_PATH * 3] = "";
   GetModuleFileNameW(dml_module, module_path, MAX_PATH);
   Utf8FromWide(module_path, module_path_utf8, sizeof(module_path_utf8));
   const PfnDMLCreateDevice1 create_dml =
      (PfnDMLCreateDevice1)(void *)GetProcAddress(dml_module, "DMLCreateDevice1");
   if (create_dml == nullptr) {
      printf("DMLP-ABORT reason=DMLCreateDevice1_missing path=\"%s\"\n", module_path_utf8);
      for (const char *name : { "dml_add", "dml_gemm", "dml_conv", "dml_add_f16" })
         ReportTest(name, -1, "reason=no_dml_create_device1");
      printf("RESULT pass=%d fail=%d exit=1\n", g_pass, g_fail);
      return 1;
   }
   ComPtr<IDMLDevice> dml;
   hr = create_dml(run.dev, DML_CREATE_DEVICE_FLAG_NONE, DML_FEATURE_LEVEL_1_0, IID_PPV_ARGS(&dml));
   if (FAILED(hr)) {
      printf("DMLP-DML path=\"%s\" hr=0x%08lx request=1_0\n", module_path_utf8, (unsigned long)hr);
      for (const char *name : { "dml_add", "dml_gemm", "dml_conv", "dml_add_f16" })
         ReportTest(name, -1, "reason=dml_create_device_failed");
      printf("RESULT pass=%d fail=%d exit=1\n", g_pass, g_fail);
      return 1;
   }
   run.dml = dml.Get();
   {
      static const DML_FEATURE_LEVEL dml_levels[8] = {
         DML_FEATURE_LEVEL_1_0, DML_FEATURE_LEVEL_2_0, DML_FEATURE_LEVEL_3_0, DML_FEATURE_LEVEL_4_0,
         DML_FEATURE_LEVEL_5_0, DML_FEATURE_LEVEL_5_1, DML_FEATURE_LEVEL_6_0, DML_FEATURE_LEVEL_6_4,
      };
      DML_FEATURE_QUERY_FEATURE_LEVELS query = { 8, dml_levels };
      DML_FEATURE_DATA_FEATURE_LEVELS max_level = {};
      const HRESULT max_hr = dml->CheckFeatureSupport(DML_FEATURE_FEATURE_LEVELS, sizeof(query), &query,
                                                      sizeof(max_level), &max_level);
      printf("DMLP-DML path=\"%s\" hr=0x%08lx request=1_0 levels_hr=0x%08lx max_level=%s (0x%x)\n",
             module_path_utf8, (unsigned long)hr, (unsigned long)max_hr,
             SUCCEEDED(max_hr) ? DmlLevelName(max_level.MaxSupportedFeatureLevel) : "unknown",
             SUCCEEDED(max_hr) ? (unsigned)max_level.MaxSupportedFeatureLevel : 0u);
   }

   TestAddF32(&run);
   TestGemm(&run);
   TestConv(&run);
   TestAddF16(&run);

   printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, g_fail ? 1 : 0);
   if (run.fence != nullptr)
      run.fence->Release();
   if (run.list != nullptr)
      run.list->Release();
   if (run.alloc != nullptr)
      run.alloc->Release();
   if (run.queue != nullptr)
      run.queue->Release();
   if (run.fence_event != nullptr)
      CloseHandle(run.fence_event);
   return g_fail ? 1 : 0;
}

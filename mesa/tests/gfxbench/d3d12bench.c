/*
 * gpu-win/mesa/tests/gfxbench/d3d12bench.c：D3D12 的五个离屏图形性能场景
 * （fill、tex、alu、geom、draws）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PERF
 *
 * 场景的工作量、校准、读回期望与输出行都在 bench_common.h，这里只写 D3D12 的设备、
 * 根签名、管线状态、资源屏障与提交方式。渲染目标 1920×1080 R8G8B8A8_UNORM，着色器
 * 容器取自 bench_dxil.h。程序不建窗口、不建交换链、不显示任何画面，屏幕上不绘制任何
 * 内容，因此也没有闪烁画面的问题。
 *
 * 根签名（一个，五个场景共用）：
 *   参数 0  32 位常量 b0，4 个（draws 每次绘制的颜色，经 SetGraphicsRoot32BitConstants）
 *   参数 1  常量缓冲视图 b1（alu 的 a、b）
 *   参数 2  描述符表 t0，一个 SRV（tex 的 1024×1024 纹理）
 *   静态采样器 s0：双线性、重复寻址、只取第 0 级
 *
 * 各场景的提交方式：
 *   fill  不用顶点缓冲的盖满三角形（vs_full），ps_const；颜色混合 SrcAlpha/InvSrcAlpha，
 *         透明度混合 One/InvSrcAlpha；每次提交先清成 (0,0,0,0)，再叠 K 层。
 *   tex   同一个三角形，ps_tex 采样四次；纹理按 bench_texel 填成 1024×1024，经上传堆
 *         与 CopyTextureRegion 写入，再转到 PIXEL_SHADER_RESOURCE。
 *   alu   同一个三角形，ps_alu 的 a、b 取自根常量缓冲 b1（1、0），循环 256 次。
 *   geom  vs_geom 按顶点序号算格子位置，1,048,576 个三角形一次绘制，ps_green。
 *   draws 20,000 次 DrawInstanced(4)（三角带）；方块的四个顶点按 bench_draw_origin
 *         一次填进上传堆的顶点缓冲，第 i 次绘制用起始顶点序号 4i；每次绘制的颜色经
 *         根常量 b0 传入。
 *
 * 计时：每次测量一个命令列表——EndQuery(0)、K 次绘制、EndQuery(1)、ResolveQueryData
 * 到回读缓冲，执行后等栅栏，GPU 毫秒 = (t1 - t0) ÷ GetTimestampFrequency 的频率 ×
 * 1000。渲染目标在交出列表之前转回 COMMON，因此每段列表都从 COMMON 开始，状态在
 * 各次提交之间不累积。取不到频率或 t1 小于 t0 时整个程序改用 CPU 时间并写一行 NOTE。
 * 读回另起一段列表：渲染目标转到 COPY_SOURCE、CopyTextureRegion 到按
 * GetCopyableFootprints 布局建出的回读缓冲、再转回 COMMON，执行并等待后按行距取像素。
 * 等栅栏超过 5 s 按失败处理，避免设备卡住时程序一直转。
 *
 * 参数：-s、-T、-r、-h 由 bench_common.h 解析；本程序另有 -a <DXGI 序号>、
 * -luid <高>:<低> 与 -warp。都不给时按 tests\common\adapterpick.h 选：排除
 * IndirectDisplayDevice 为 1 与 RenderSupported 为 0 的适配器，再按说明含 RK3588
 * 且厂商号为 0x50434b52 挑，多个候选时取序号最小的。适配器类型位由
 * D3DKMTQueryAdapterInfo 查得；D3DKMT* 只在 gdi32.dll 里，程序表只链 dxgi 与 d3d12，
 * 所以这三个入口运行时取，不链 gdi32.lib。
 *
 * 输出（英文，行格式见 bench_common.h）：
 *   BENCH-INFO api=d3d12 version=… device="…" vendor=0x… device_id=0x… timer=gpu|cpu
 *   BENCH-ADAPTER index=<n> luid=<高>:<低> via=<pick|luid|index|warp>
 *   BENCH api=d3d12 scene=… value=… unit=… gpu_ms=… cpu_ms=… k=… reps=… spread=… check=…
 *   RESULT summary pass=<p> fail=<f> api=d3d12 device="…"
 * -warp 时 WARP 不在 DXGI 的适配器表里，BENCH-ADAPTER 行的 index 写 -1、via 写 warp。
 *
 * 退出码见 bench_common.h：0 全部通过、1 有场景失败、2 建设备失败、6 没有合适的
 * 适配器、64 用法错误。
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <initguid.h> /* IID_IDXGIFactory1、IID_ID3D12Device 等 GUID 由本程序给出，不依赖 dxguid.lib */
#include <d3d12.h>
#include <dxgi1_4.h>
#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 要 NTSTATUS，windows.h 不带这个 typedef */
#endif
#include <d3dkmthk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "adapterpick.h"
#include "bench_common.h"
#include "bench_dxil.h"

/* 本程序输出的 api 字段 */
#define BENCH_API "d3d12"

/* 等栅栏的上限：超过它按失败处理，避免设备卡住时程序一直转 */
#define FENCE_WAIT_MS 5000

/* 根参数的序号，与建根签名时的次序一致 */
#define ROOT_DRAW_CONSTANTS 0u /* b0 的 4 个 32 位常量，draws 每次绘制改 */
#define ROOT_ALU_CBV        1u /* b1 的常量缓冲，alu 的 a、b */
#define ROOT_TEX_TABLE      2u /* t0 的 SRV 描述符表，tex */
#define ROOT_PARAM_COUNT    3u

/* 常量缓冲的大小：根常量缓冲视图要求大小是 256 的倍数，alu 只用前 16 字节 */
#define ALU_CB_BYTES 256u

/* 一次测量的结果 */
struct sample {
   double gpu_ms;         /* 两个时间戳之间的距离；gpu_ok 为 0 时无意义 */
   double cpu_ms;         /* 从第一次绘制前到等栅栏完成的墙钟时间 */
   int gpu_ok;            /* 0 = 这一次数值不能当 GPU 时间用 */
   HRESULT ts_hr;         /* 最后一次读取时间戳的 Map 返回值，放弃这个场景时写进 FAILED 行 */
   int api_ok;            /* 0 = 有 API 调用失败或等栅栏超时 */
   UINT64 t0;             /* 首时间戳，读回值 */
   UINT64 t1;             /* 尾时间戳，读回值 */
   UINT64 freq;           /* 队列的时间戳频率 */
   const char *fail_call; /* 失败时的调用名 */
   char fail_status[80];  /* 失败时的返回值或原因 */
};

/* 设备与管线资源：一次建好，五个场景共用 */
struct bench_dev {
   ID3D12Device *dev;
   ID3D12CommandQueue *queue;
   ID3D12CommandAllocator *alloc;
   ID3D12GraphicsCommandList *list;
   ID3D12Fence *fence;
   UINT64 fence_value;   /* 每次提交递增；Signal 与 SetEventOnCompletion 用同一个值 */
   HANDLE fence_event;
   UINT64 freq;          /* 队列的时间戳频率，取不到时是 0 */

   ID3D12Resource *rt;                   /* 渲染目标 1920×1080 R8G8B8A8_UNORM，COMMON 起 */
   ID3D12DescriptorHeap *rtv_heap;       /* 1 个 RTV */
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   ID3D12Resource *rb;                   /* 渲染目标的回读缓冲，READBACK 堆 */
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT rb_fp;
   UINT64 rb_total;

   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso[BENCH_SCENE_COUNT];
   ID3D12DescriptorHeap *srv_heap;       /* 1 个 SRV，着色器可见 */
   D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu;

   ID3D12Resource *tex;                  /* tex 的 1024×1024 纹理，PIXEL_SHADER_RESOURCE 起 */
   ID3D12Resource *tex_upload;           /* 上传堆上的纹素数据 */
   ID3D12Resource *cb_alu;               /* b1：alu 的 a、b（1、0） */
   ID3D12Resource *vb_draws;             /* draws 的 20,000 个方块顶点 */

   ID3D12QueryHeap *qheap;               /* 2 个时间戳查询 */
   ID3D12Resource *qrb;                  /* 时间戳回读缓冲，READBACK 堆 */
};

/* 失败时打一行原因，返回 0 */
#define CHECK_HR(hrvar, expr)                                                                    \
   do {                                                                                          \
      hrvar = (expr);                                                                            \
      if (FAILED(hrvar)) {                                                                       \
         printf("ERROR api=" BENCH_API " call=%s hr=0x%08lx\n", #expr, (unsigned long)hrvar);     \
         goto fail;                                                                              \
      }                                                                                          \
   } while (0)

static double
now_ms(void)
{
   static LARGE_INTEGER freq;
   LARGE_INTEGER counter;

   if (freq.QuadPart == 0)
      QueryPerformanceFrequency(&freq);
   QueryPerformanceCounter(&counter);
   return (double)counter.QuadPart * 1000.0 / (double)freq.QuadPart;
}

/* 把一次失败的调用名与返回值写进 sample；之后的步骤不再做 */
static void
sample_fail(struct sample *s, const char *call, HRESULT hr)
{
   s->api_ok = 0;
   s->fail_call = call;
   snprintf(s->fail_status, sizeof(s->fail_status), "hr=0x%08lx", (unsigned long)hr);
}

/* ---- 选适配器 ------------------------------------------------------------------------ */

/* D3DKMT 的三个入口。类型位只在缺省选法里用；程序表只链 dxgi 与 d3d12，所以运行时
   从 gdi32.dll 取，不链 gdi32.lib（导入表因此没有 gdi32.dll） */
typedef NTSTATUS(APIENTRY *PFN_OPENADAPTERFROMLUID)(D3DKMT_OPENADAPTERFROMLUID *);
typedef NTSTATUS(APIENTRY *PFN_QUERYADAPTERINFO)(D3DKMT_QUERYADAPTERINFO *);
typedef NTSTATUS(APIENTRY *PFN_CLOSEADAPTER)(D3DKMT_CLOSEADAPTER *);

static struct {
   HMODULE mod;
   PFN_OPENADAPTERFROMLUID open_adapter;
   PFN_QUERYADAPTERINFO query_adapter;
   PFN_CLOSEADAPTER close_adapter;
   DWORD error; /* 取入口失败时的 GetLastError 或 0 */
} g_kmt;

/* 取三个入口；成功返回 1。取不到时 g_kmt.error 写原因，调用方只为每个适配器打一行
   原因、不排除它（与其它探针的处理一致：查不到类型不等于不合适） */
static int
kmt_load(void)
{
   if (g_kmt.open_adapter != NULL)
      return 1;
   g_kmt.mod = LoadLibraryW(L"gdi32.dll");
   if (g_kmt.mod == NULL) {
      g_kmt.error = GetLastError();
      return 0;
   }
   g_kmt.open_adapter =
      (PFN_OPENADAPTERFROMLUID)(void *)GetProcAddress(g_kmt.mod, "D3DKMTOpenAdapterFromLuid");
   g_kmt.query_adapter = (PFN_QUERYADAPTERINFO)(void *)GetProcAddress(g_kmt.mod, "D3DKMTQueryAdapterInfo");
   g_kmt.close_adapter = (PFN_CLOSEADAPTER)(void *)GetProcAddress(g_kmt.mod, "D3DKMTCloseAdapter");
   if (g_kmt.open_adapter == NULL || g_kmt.query_adapter == NULL || g_kmt.close_adapter == NULL) {
      g_kmt.error = GetLastError();
      g_kmt.open_adapter = NULL;
      return 0;
   }
   return 1;
}

/* 查一个适配器的 D3DKMT_ADAPTERTYPE 位：成功返回 0 并给出类型位，失败返回状态码 */
static ULONG
pick_adapter_type(LUID luid, UINT *bits)
{
   D3DKMT_OPENADAPTERFROMLUID oa;
   D3DKMT_QUERYADAPTERINFO q;
   D3DKMT_ADAPTERTYPE at;
   D3DKMT_CLOSEADAPTER ca;
   NTSTATUS st;

   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = luid;
   st = g_kmt.open_adapter(&oa);
   if (st != 0)
      return (ULONG)st;
   memset(&at, 0, sizeof(at));
   memset(&q, 0, sizeof(q));
   q.hAdapter = oa.hAdapter;
   q.Type = KMTQAITYPE_ADAPTERTYPE;
   q.pPrivateDriverData = &at;
   q.PrivateDriverDataSize = (UINT)sizeof(at);
   st = g_kmt.query_adapter(&q);
   memset(&ca, 0, sizeof(ca));
   ca.hAdapter = oa.hAdapter;
   g_kmt.close_adapter(&ca);
   if (st != 0)
      return (ULONG)st;
   *bits = at.Value;
   return 0;
}

/* 一个适配器的选法输入（DXGI 枚举出来的） */
struct adapter_info {
   IDXGIAdapter1 *ad;
   DXGI_ADAPTER_DESC1 desc;
   char name[512];
   UINT type_bits;
   int type_ok;
   ULONG type_status;
};

/* 宽字符说明转 UTF-8。转换失败（含缓冲区不够）时写空串，不猜编码 */
static void
desc_to_utf8(const WCHAR *src, char *dst, size_t size)
{
   const int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, (int)size, NULL, NULL);

   if (n <= 0) {
      if (size > 0)
         dst[0] = '\0';
      return;
   }
   dst[size - 1] = '\0';
}

/* 按公共规则选适配器并打每个适配器的理由行；返回选中的序号（没有候选是 -1）。
   规则在 tests\common\adapterpick.h。同一理由只写第一次，后面的写它跟哪一个相同 */
static int
pick_select_adapter(const struct adapter_info *list, int n)
{
   adpick_adapter in[ADPICK_MAX_ADAPTERS];
   adpick_result res;
   int i;

   for (i = 0; i < n && i < ADPICK_MAX_ADAPTERS; ++i) {
      in[i].desc = list[i].name;
      in[i].vendor_id = list[i].desc.VendorId;
      in[i].luid_high = (UINT)list[i].desc.AdapterLuid.HighPart;
      in[i].luid_low = (UINT)list[i].desc.AdapterLuid.LowPart;
      in[i].type_bits = list[i].type_bits;
      in[i].type_query_ok = list[i].type_ok;
      in[i].type_query_status = list[i].type_status;
   }
   adpick_select(in, n, &res);
   for (i = 0; i < n && i < ADPICK_MAX_ADAPTERS; ++i) {
      const char *kind = (i == res.chosen) ? "SELECT"
                         : (res.reason[i] == ADPICK_R_CANDIDATE) ? "NOTE" : "EXCLUDE";
      char tbuf[16];

      if (list[i].type_ok)
         snprintf(tbuf, sizeof(tbuf), "0x%04x", list[i].type_bits);
      else
         snprintf(tbuf, sizeof(tbuf), "?");
      if (res.repeat[i] == 1) {
         printf("    %s adapter[%d]: \"%s\" luid=%08x:%08x type=%s reason=%s\n", kind, i, list[i].name,
                (unsigned)list[i].desc.AdapterLuid.HighPart, (unsigned)list[i].desc.AdapterLuid.LowPart, tbuf,
                adpick_reason_text(res.reason[i], list[i].type_ok));
      } else {
         printf("    %s adapter[%d]: \"%s\" luid=%08x:%08x type=%s reason=same as adapter[%d] (%d)\n", kind, i,
                list[i].name, (unsigned)list[i].desc.AdapterLuid.HighPart,
                (unsigned)list[i].desc.AdapterLuid.LowPart, tbuf, res.first_of_reason[i], res.repeat[i]);
      }
      if (!list[i].type_ok) {
         printf("    NOTE adapter[%d]: \"%s\" luid=%08x:%08x adapter type query failed 0x%08lx\n", i, list[i].name,
                (unsigned)list[i].desc.AdapterLuid.HighPart, (unsigned)list[i].desc.AdapterLuid.LowPart,
                (unsigned long)list[i].type_status);
      }
   }
   return res.chosen;
}

/* ---- 着色器、管线状态与资源 ---------------------------------------------------------- */

static const struct bench_shader_entry *
find_shader(const char *entry)
{
   unsigned i;

   for (i = 0; i < BENCH_DXIL_SHADER_COUNT; i++) {
      if (strcmp(bench_dxil_shaders[i].entry, entry) == 0)
         return &bench_dxil_shaders[i];
   }
   return NULL;
}

/* 纹理的资源描述：未知布局、一个样本、一个 mip */
static void
texture_desc(D3D12_RESOURCE_DESC *d, UINT64 width, UINT height, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags)
{
   memset(d, 0, sizeof(*d));
   d->Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   d->Width = width;
   d->Height = height;
   d->DepthOrArraySize = 1;
   d->MipLevels = 1;
   d->Format = format;
   d->SampleDesc.Count = 1;
   d->SampleDesc.Quality = 0;
   d->Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   d->Flags = flags;
}

/* 缓冲的资源描述：一维、未知格式、行主序 */
static void
buffer_desc(D3D12_RESOURCE_DESC *d, UINT64 bytes)
{
   memset(d, 0, sizeof(*d));
   d->Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   d->Width = bytes;
   d->Height = 1;
   d->DepthOrArraySize = 1;
   d->MipLevels = 1;
   d->Format = DXGI_FORMAT_UNKNOWN;
   d->SampleDesc.Count = 1;
   d->Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   d->Flags = D3D12_RESOURCE_FLAG_NONE;
}

/* 默认堆上的提交资源；纹理与默认堆的缓冲从 COMMON 开始 */
static HRESULT
default_resource(ID3D12Device *dev, const D3D12_RESOURCE_DESC *desc, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;

   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   *out = NULL;
   return dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, desc, D3D12_RESOURCE_STATE_COMMON,
                                              NULL, &IID_ID3D12Resource, (void **)out);
}

/* 缓冲：上传堆从 GENERIC_READ 开始，回读堆从 COPY_DEST 开始 */
static HRESULT
buffer_create(ID3D12Device *dev, D3D12_HEAP_TYPE type, UINT64 bytes, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;
   D3D12_RESOURCE_STATES init;

   memset(&props, 0, sizeof(props));
   props.Type = type;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   buffer_desc(&desc, bytes);
   init = type == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST;
   *out = NULL;
   return dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &desc, init, NULL,
                                              &IID_ID3D12Resource, (void **)out);
}

/* 一次建描述符堆。单 GPU，NodeMask 固定为 0 */
static HRESULT
desc_heap_create(ID3D12Device *dev, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count,
                 D3D12_DESCRIPTOR_HEAP_FLAGS flags, ID3D12DescriptorHeap **out)
{
   D3D12_DESCRIPTOR_HEAP_DESC desc;

   memset(&desc, 0, sizeof(desc));
   desc.Type = type;
   desc.NumDescriptors = count;
   desc.Flags = flags;
   desc.NodeMask = 0;
   *out = NULL;
   return dev->lpVtbl->CreateDescriptorHeap(dev, &desc, &IID_ID3D12DescriptorHeap, (void **)out);
}

/* 堆里第 index 个描述符的 CPU 句柄 */
static D3D12_CPU_DESCRIPTOR_HANDLE
heap_cpu_slot(ID3D12DescriptorHeap *heap, UINT index, UINT increment)
{
   D3D12_CPU_DESCRIPTOR_HANDLE h;

   memset(&h, 0, sizeof(h));
   heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &h);
   h.ptr += (SIZE_T)index * (SIZE_T)increment;
   return h;
}

/* 三种状态对象的缺省描述，取 SDK 的 D3D12_DEFAULT_* 各项：混合全关，光栅化实心、
   两面都画（场景不判朝向），深度比较 LESS、写全、模板关 */
static void
default_blend(D3D12_BLEND_DESC *d)
{
   unsigned i;

   memset(d, 0, sizeof(*d));
   d->AlphaToCoverageEnable = FALSE;
   d->IndependentBlendEnable = FALSE;
   for (i = 0; i < 8; i++) {
      d->RenderTarget[i].BlendEnable = FALSE;
      d->RenderTarget[i].LogicOpEnable = FALSE;
      d->RenderTarget[i].SrcBlend = D3D12_BLEND_ONE;
      d->RenderTarget[i].DestBlend = D3D12_BLEND_ZERO;
      d->RenderTarget[i].BlendOp = D3D12_BLEND_OP_ADD;
      d->RenderTarget[i].SrcBlendAlpha = D3D12_BLEND_ONE;
      d->RenderTarget[i].DestBlendAlpha = D3D12_BLEND_ZERO;
      d->RenderTarget[i].BlendOpAlpha = D3D12_BLEND_OP_ADD;
      d->RenderTarget[i].LogicOp = D3D12_LOGIC_OP_NOOP;
      d->RenderTarget[i].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
   }
}

static void
default_rasterizer(D3D12_RASTERIZER_DESC *d)
{
   memset(d, 0, sizeof(*d));
   d->FillMode = D3D12_FILL_MODE_SOLID;
   d->CullMode = D3D12_CULL_MODE_NONE;
   d->FrontCounterClockwise = FALSE;
   d->DepthBias = 0;
   d->DepthBiasClamp = 0.0f;
   d->SlopeScaledDepthBias = 0.0f;
   d->DepthClipEnable = TRUE;
   d->MultisampleEnable = FALSE;
   d->AntialiasedLineEnable = FALSE;
   d->ForcedSampleCount = 0;
   d->ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
}

/* 深度测试关掉：五个场景都是二维覆盖，不建深度缓冲 */
static void
depth_off_desc(D3D12_DEPTH_STENCIL_DESC *d)
{
   memset(d, 0, sizeof(*d));
   d->DepthEnable = FALSE;
   d->DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   d->DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
   d->StencilEnable = FALSE;
   d->StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
   d->StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;
   d->FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
   d->FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
   d->FrontFace.StencilPassOp = D3D12_STENCIL_OP_KEEP;
   d->FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;
   d->BackFace = d->FrontFace;
}

/* 序列化成功后再创建根签名；失败时返回返回值，*out 为空 */
static HRESULT
root_signature_create(ID3D12Device *dev, const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *desc,
                      ID3D12RootSignature **out)
{
   ID3DBlob *blob = NULL;
   ID3DBlob *err = NULL;
   HRESULT hr;

   *out = NULL;
   hr = D3D12SerializeVersionedRootSignature(desc, &blob, &err);
   if (err != NULL)
      err->lpVtbl->Release(err);
   if (FAILED(hr) || blob == NULL) {
      if (blob != NULL)
         blob->lpVtbl->Release(blob);
      return SUCCEEDED(hr) ? E_FAIL : hr;
   }
   hr = dev->lpVtbl->CreateRootSignature(dev, 0, blob->lpVtbl->GetBufferPointer(blob),
                                         blob->lpVtbl->GetBufferSize(blob), &IID_ID3D12RootSignature,
                                         (void **)out);
   blob->lpVtbl->Release(blob);
   if (FAILED(hr) || *out == NULL) {
      if (*out != NULL) {
         (*out)->lpVtbl->Release(*out);
         *out = NULL;
      }
      return SUCCEEDED(hr) ? E_FAIL : hr;
   }
   return hr;
}

/* 五个场景共用的一份根签名：4 个根常量 b0、根常量缓冲视图 b1、t0 的描述符表，
   另有一个只取第 0 级的双线性重复寻址静态采样器 s0。带输入汇编标志，draws 的
   管线状态要从顶点缓冲读 POSITION */
static HRESULT
root_signature_make(ID3D12Device *dev, ID3D12RootSignature **out)
{
   D3D12_DESCRIPTOR_RANGE1 range;
   D3D12_ROOT_PARAMETER1 params[ROOT_PARAM_COUNT];
   D3D12_STATIC_SAMPLER_DESC ss;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;

   memset(&range, 0, sizeof(range));
   range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   range.NumDescriptors = 1;
   range.BaseShaderRegister = 0;
   range.RegisterSpace = 0;
   range.Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
   range.OffsetInDescriptorsFromTableStart = 0;

   memset(params, 0, sizeof(params));
   params[ROOT_DRAW_CONSTANTS].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   params[ROOT_DRAW_CONSTANTS].Constants.ShaderRegister = 0;
   params[ROOT_DRAW_CONSTANTS].Constants.RegisterSpace = 0;
   params[ROOT_DRAW_CONSTANTS].Constants.Num32BitValues = 4;
   params[ROOT_DRAW_CONSTANTS].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   params[ROOT_ALU_CBV].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
   params[ROOT_ALU_CBV].Descriptor.ShaderRegister = 1;
   params[ROOT_ALU_CBV].Descriptor.RegisterSpace = 0;
   params[ROOT_ALU_CBV].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_NONE;
   params[ROOT_ALU_CBV].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   params[ROOT_TEX_TABLE].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   params[ROOT_TEX_TABLE].DescriptorTable.NumDescriptorRanges = 1;
   params[ROOT_TEX_TABLE].DescriptorTable.pDescriptorRanges = &range;
   params[ROOT_TEX_TABLE].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

   /* 双线性、重复寻址、只取第 0 级（场景定义要求不混级；纹理只有一个 mip） */
   memset(&ss, 0, sizeof(ss));
   ss.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
   ss.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
   ss.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
   ss.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
   ss.MipLODBias = 0.0f;
   ss.MaxAnisotropy = 1;
   ss.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
   ss.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
   ss.MinLOD = 0.0f;
   ss.MaxLOD = 0.0f;
   ss.ShaderRegister = 0;
   ss.RegisterSpace = 0;
   ss.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = ROOT_PARAM_COUNT;
   ver.Desc_1_1.pParameters = params;
   ver.Desc_1_1.NumStaticSamplers = 1;
   ver.Desc_1_1.pStaticSamplers = &ss;
   ver.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
   return root_signature_create(dev, &ver, out);
}

/* 每个场景的着色器与状态：fill 用混合，draws 用带 POSITION 的输入布局 */
static const struct pso_spec {
   const char *vs;
   const char *ps;
   int blend;  /* 1 = 颜色按 SrcAlpha/InvSrcAlpha 混合（fill） */
   int layout; /* 1 = 管线状态带 POSITION 的输入布局（draws） */
} pso_specs[BENCH_SCENE_COUNT] = {
   { "vs_full", "ps_const", 1, 0 },
   { "vs_full", "ps_tex", 0, 0 },
   { "vs_full", "ps_alu", 0, 0 },
   { "vs_geom", "ps_green", 0, 0 },
   { "vs_quad", "ps_color", 0, 1 },
};

/* 建一个场景的图形管线状态：一个 R8G8B8A8_UNORM 渲染目标、三角拓扑、样本掩码全开 */
static HRESULT
pso_create(ID3D12Device *dev, ID3D12RootSignature *rs, int scene, ID3D12PipelineState **out)
{
   static const D3D12_INPUT_ELEMENT_DESC pos_elem = {
      "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0
   };
   const struct pso_spec *spec = &pso_specs[scene];
   const struct bench_shader_entry *vs = find_shader(spec->vs);
   const struct bench_shader_entry *ps = find_shader(spec->ps);
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;
   D3D12_INPUT_LAYOUT_DESC layout;

   *out = NULL;
   if (vs == NULL || ps == NULL) {
      printf("ERROR api=" BENCH_API " call=find_shader scene=%s vs=%s ps=%s\n", bench_scene_name(scene), spec->vs,
             spec->ps);
      return E_FAIL;
   }
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = rs;
   desc.VS.pShaderBytecode = vs->bytes;
   desc.VS.BytecodeLength = (SIZE_T)vs->size;
   desc.PS.pShaderBytecode = ps->bytes;
   desc.PS.BytecodeLength = (SIZE_T)ps->size;
   default_blend(&desc.BlendState);
   if (spec->blend) {
      desc.BlendState.RenderTarget[0].BlendEnable = TRUE;
      desc.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
      desc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
      desc.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
      desc.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
      desc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
      desc.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
      desc.BlendState.RenderTarget[0].LogicOp = D3D12_LOGIC_OP_NOOP;
      desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
   }
   default_rasterizer(&desc.RasterizerState);
   depth_off_desc(&desc.DepthStencilState);
   desc.SampleMask = 0xffffffffu;
   desc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
   desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   desc.NumRenderTargets = 1;
   desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
   desc.SampleDesc.Count = 1;
   desc.SampleDesc.Quality = 0;
   desc.NodeMask = 0;
   if (spec->layout) {
      layout.pInputElementDescs = &pos_elem;
      layout.NumElements = 1;
      desc.InputLayout = layout;
   }
   desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
   return dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)out);
}

/* 一条整资源的转换屏障 */
static void
transition(ID3D12GraphicsCommandList *cl, ID3D12Resource *res, D3D12_RESOURCE_STATES before,
           D3D12_RESOURCE_STATES after)
{
   D3D12_RESOURCE_BARRIER b;

   memset(&b, 0, sizeof(b));
   b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   b.Transition.pResource = res;
   b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   b.Transition.StateBefore = before;
   b.Transition.StateAfter = after;
   cl->lpVtbl->ResourceBarrier(cl, 1, &b);
}

/* ---- 提交 ---------------------------------------------------------------------------- */

/* 执行列表并等栅栏（上限 FENCE_WAIT_MS）。失败时把原因写进 sample，返回 0 */
static int
execute_wait(struct bench_dev *b, struct sample *s)
{
   ID3D12CommandList *lists[1];
   HRESULT hr;

   lists[0] = (ID3D12CommandList *)b->list;
   b->queue->lpVtbl->ExecuteCommandLists(b->queue, 1, lists);
   b->fence_value++;
   hr = b->queue->lpVtbl->Signal(b->queue, b->fence, b->fence_value);
   if (FAILED(hr)) {
      sample_fail(s, "Signal", hr);
      return 0;
   }
   hr = b->fence->lpVtbl->SetEventOnCompletion(b->fence, b->fence_value, b->fence_event);
   if (FAILED(hr)) {
      sample_fail(s, "SetEventOnCompletion", hr);
      return 0;
   }
   if (WaitForSingleObject(b->fence_event, FENCE_WAIT_MS) != WAIT_OBJECT_0) {
      s->api_ok = 0;
      s->fail_call = "fence wait";
      snprintf(s->fail_status, sizeof(s->fail_status), "timeout %d ms", FENCE_WAIT_MS);
      return 0;
   }
   return 1;
}

/* 按场景设好不随每次绘制变化的状态：描述符堆与根参数、顶点缓冲、拓扑。这些都在
   计时区间之外；draws 每次绘制的颜色在绘制循环里另设 */
static void
scene_bind(struct bench_dev *b, int scene)
{
   ID3D12GraphicsCommandList *cl = b->list;

   switch (scene) {
   case BENCH_SCENE_TEX:
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &b->srv_heap);
      cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, ROOT_TEX_TABLE, b->srv_gpu);
      break;
   case BENCH_SCENE_ALU:
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->SetGraphicsRootConstantBufferView(cl, ROOT_ALU_CBV,
                                                   b->cb_alu->lpVtbl->GetGPUVirtualAddress(b->cb_alu));
      break;
   case BENCH_SCENE_DRAWS: {
      D3D12_VERTEX_BUFFER_VIEW vbv;

      memset(&vbv, 0, sizeof(vbv));
      vbv.BufferLocation = b->vb_draws->lpVtbl->GetGPUVirtualAddress(b->vb_draws);
      vbv.SizeInBytes = (UINT)((size_t)DRAWS_COUNT * 4u * 2u * sizeof(float));
      vbv.StrideInBytes = 2u * (UINT)sizeof(float);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      break;
   }
   default: /* BENCH_SCENE_FILL、BENCH_SCENE_GEOM */
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      break;
   }
}

/* 发出这个场景的绘制：前四个场景每次提交画 k 遍，draws 固定 20,000 次 */
static void
scene_draw(struct bench_dev *b, int scene, unsigned k)
{
   ID3D12GraphicsCommandList *cl = b->list;
   unsigned n;
   unsigned i;

   switch (scene) {
   case BENCH_SCENE_FILL:
   case BENCH_SCENE_TEX:
   case BENCH_SCENE_ALU:
      for (n = 0; n < k; n++)
         cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
      break;
   case BENCH_SCENE_GEOM:
      for (n = 0; n < k; n++)
         cl->lpVtbl->DrawInstanced(cl, (UINT)GEOM_TRIS * 3u, 1, 0, 0);
      break;
   default: /* BENCH_SCENE_DRAWS */
      for (i = 0; i < DRAWS_COUNT; i++) {
         float color[4];

         bench_draw_color_f(i, color);
         cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, ROOT_DRAW_CONSTANTS, 4, color, 0);
         /* 第 i 个方块的四个顶点从 4i 开始 */
         cl->lpVtbl->DrawInstanced(cl, 4, 1, 4u * i, 0);
      }
      break;
   }
}

/* 一次提交：设状态、清屏、首尾时间戳、绘制、解析时间戳、等栅栏。want_ts 为 0 时
   不记时间戳，只用栅栏等到完成 */
static void
submit_once(struct bench_dev *b, int scene, unsigned k, int want_ts, struct sample *s)
{
   ID3D12GraphicsCommandList *cl = b->list;
   D3D12_VIEWPORT vp;
   D3D12_RECT sc;
   const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   HRESULT hr;
   double c0;

   memset(s, 0, sizeof(*s));
   s->api_ok = 1;

   hr = b->alloc->lpVtbl->Reset(b->alloc);
   if (FAILED(hr)) {
      sample_fail(s, "Reset(allocator)", hr);
      return;
   }
   hr = cl->lpVtbl->Reset(cl, b->alloc, NULL);
   if (FAILED(hr)) {
      sample_fail(s, "Reset(list)", hr);
      return;
   }

   /* 渲染目标在两次提交之间回到 COMMON，这一段从头转到 RENDER_TARGET；状态与清屏
      都放在时间戳之前，计时只含绘制 */
   transition(cl, b->rt, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   memset(&vp, 0, sizeof(vp));
   vp.Width = (float)BENCH_W;
   vp.Height = (float)BENCH_H;
   vp.MinDepth = 0.0f;
   vp.MaxDepth = 1.0f;
   memset(&sc, 0, sizeof(sc));
   sc.right = BENCH_W;
   sc.bottom = BENCH_H;
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &b->rtv, FALSE, NULL);
   cl->lpVtbl->RSSetViewports(cl, 1, &vp);
   cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
   cl->lpVtbl->SetGraphicsRootSignature(cl, b->rs);
   cl->lpVtbl->SetPipelineState(cl, b->pso[scene]);
   scene_bind(b, scene);
   cl->lpVtbl->ClearRenderTargetView(cl, b->rtv, clear, 0, NULL);

   if (want_ts)
      cl->lpVtbl->EndQuery(cl, b->qheap, D3D12_QUERY_TYPE_TIMESTAMP, 0);

   c0 = now_ms();
   scene_draw(b, scene, k);

   if (want_ts) {
      cl->lpVtbl->EndQuery(cl, b->qheap, D3D12_QUERY_TYPE_TIMESTAMP, 1);
      cl->lpVtbl->ResolveQueryData(cl, b->qheap, D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, b->qrb, 0);
   }
   transition(cl, b->rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COMMON);

   hr = cl->lpVtbl->Close(cl);
   if (FAILED(hr)) {
      sample_fail(s, "Close", hr);
      return;
   }
   if (!execute_wait(b, s))
      return;
   s->cpu_ms = now_ms() - c0;
   if (!want_ts)
      return;

   /* 时间戳已在列表里解析进回读缓冲，栅栏等到了就可以映射 */
   {
      D3D12_RANGE all = { 0, (SIZE_T)(2u * sizeof(UINT64)) };
      void *p = NULL;

      hr = b->qrb->lpVtbl->Map(b->qrb, 0, &all, &p);
      s->ts_hr = hr;
      if (FAILED(hr) || p == NULL) {
         sample_fail(s, "Map(timestamps)", hr);
         return;
      }
      memcpy(&s->t0, p, sizeof(s->t0));
      memcpy(&s->t1, (const unsigned char *)p + sizeof(UINT64), sizeof(s->t1));
      b->qrb->lpVtbl->Unmap(b->qrb, 0, NULL);
   }
   s->freq = b->freq;
   if (s->freq == 0 || s->t1 < s->t0) {
      s->gpu_ok = 0;
      return;
   }
   s->gpu_ms = (double)(s->t1 - s->t0) * 1000.0 / (double)s->freq;
   s->gpu_ok = 1;
}

/* ---- 读数与核对 ---------------------------------------------------------------------- */

/* 场景的读数：单位见 bench_common.h 的场景表。seconds 为一段提交的秒数 */
static double
scene_value(int scene, unsigned k, double seconds)
{
   if (!(seconds > 0.0))
      return 0.0;
   switch (scene) {
   case BENCH_SCENE_FILL:
      return (double)k * BENCH_W * BENCH_H / 1e9 / seconds;
   case BENCH_SCENE_TEX:
      return (double)k * BENCH_W * BENCH_H * 4.0 / 1e9 / seconds;
   case BENCH_SCENE_ALU:
      return (double)k * BENCH_W * BENCH_H * 2048.0 / 1e9 / seconds;
   case BENCH_SCENE_GEOM:
      return (double)k * (double)GEOM_TRIS / 1e6 / seconds;
   default: /* BENCH_SCENE_DRAWS */
      return (double)DRAWS_COUNT / 1e3 / seconds;
   }
}

static const char *
scene_unit(int scene)
{
   switch (scene) {
   case BENCH_SCENE_FILL:
      return "Gpix/s";
   case BENCH_SCENE_TEX:
      return "Gtexel/s";
   case BENCH_SCENE_ALU:
      return "GFLOPS";
   case BENCH_SCENE_GEOM:
      return "Mtri/s";
   default:
      return "kdraws/s";
   }
}

/* 读回一个像素：从映射好的回读缓冲里按行距取 4 字节 */
struct readback {
   const unsigned char *base;
   UINT pitch;
};

static int
readback_pixel(void *p, int x, int y, unsigned char out[4])
{
   struct readback *r = p;

   if (x < 0 || x >= BENCH_W || y < 0 || y >= BENCH_H)
      return 1;
   memcpy(out, r->base + (size_t)y * r->pitch + (size_t)x * 4u, 4);
   return 0;
}

/* 读回渲染目标并按场景表核对：0 = 通过，1 = 不符，2 = 表在当前 K 下不适用，
   -1 = 读回本身失败（原因写进 *hr）。这一段另起一个命令列表，与测量的列表分开 */
static int
readback_check(struct bench_dev *b, int scene, unsigned k, struct bench_fail *bad, HRESULT *hr)
{
   ID3D12GraphicsCommandList *cl = b->list;
   D3D12_TEXTURE_COPY_LOCATION dst;
   D3D12_TEXTURE_COPY_LOCATION src;
   struct sample s;
   struct readback r;
   D3D12_RANGE all;
   void *p = NULL;
   int rc;

   memset(&s, 0, sizeof(s));
   s.api_ok = 1;
   *hr = b->alloc->lpVtbl->Reset(b->alloc);
   if (SUCCEEDED(*hr))
      *hr = cl->lpVtbl->Reset(cl, b->alloc, NULL);
   if (FAILED(*hr)) {
      printf("ERROR api=" BENCH_API " call=Reset object=readback list hr=0x%08lx\n", (unsigned long)*hr);
      return -1;
   }

   transition(cl, b->rt, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
   memset(&dst, 0, sizeof(dst));
   dst.pResource = b->rb;
   dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   dst.PlacedFootprint = b->rb_fp;
   memset(&src, 0, sizeof(src));
   src.pResource = b->rt;
   src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   src.SubresourceIndex = 0;
   cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
   transition(cl, b->rt, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);

   *hr = cl->lpVtbl->Close(cl);
   if (FAILED(*hr)) {
      printf("ERROR api=" BENCH_API " call=Close object=readback list hr=0x%08lx\n", (unsigned long)*hr);
      return -1;
   }
   if (!execute_wait(b, &s)) {
      printf("ERROR api=" BENCH_API " call=%s object=readback run %s\n",
             s.fail_call != NULL ? s.fail_call : "execute", s.fail_status);
      *hr = E_FAIL;
      return -1;
   }

   all.Begin = 0;
   all.End = (SIZE_T)b->rb_total;
   *hr = b->rb->lpVtbl->Map(b->rb, 0, &all, &p);
   if (FAILED(*hr) || p == NULL) {
      if (SUCCEEDED(*hr))
         *hr = E_FAIL;
      printf("ERROR api=" BENCH_API " call=Map object=render target readback hr=0x%08lx\n", (unsigned long)*hr);
      return -1;
   }
   r.base = (const unsigned char *)p + b->rb_fp.Offset;
   r.pitch = b->rb_fp.Footprint.RowPitch;
   rc = bench_check(scene, k, readback_pixel, &r, bad);
   b->rb->lpVtbl->Unmap(b->rb, 0, NULL);
   return rc;
}

/* 正式测 reps 次：时间戳作废的那一次重测，连续三次作废时这个场景改用 CPU 时间并
   从头重测（写明原因）。返回收集到的次数；失败时写 FAILED 行并返回 0 */
static unsigned
measure_reps(struct bench_dev *b, int scene, unsigned k, unsigned reps, int *use_gpu, double *gpu_ms,
             double *cpu_ms)
{
   const char *name = bench_scene_name(scene);
   unsigned n = 0;
   int streak = 0;
   int attempts;
   HRESULT ts_hr = S_OK; /* 放弃时写最后一次读时间戳的返回码；ResolveQueryData 不返回 HRESULT，
                            因此写其后 Map 的返回码，行的 at= 写明是哪一步 */
   const int limit = (int)reps * 4 + 8;

   for (attempts = 0; n < reps && attempts < limit; attempts++) {
      struct sample s;

      submit_once(b, scene, k, *use_gpu, &s);
      ts_hr = s.ts_hr;
      if (!s.api_ok) {
         bench_print_error(BENCH_API, name, s.fail_call != NULL ? s.fail_call : "draws", s.fail_status);
         return 0;
      }
      if (!*use_gpu) {
         gpu_ms[n] = 0.0;
         cpu_ms[n] = s.cpu_ms;
         n++;
      } else if (s.gpu_ok) {
         gpu_ms[n] = s.gpu_ms;
         cpu_ms[n] = s.cpu_ms;
         n++;
         streak = 0;
      } else if (++streak >= 3) {
         /* 连续三次的时间戳都作废：这个场景改用 CPU 时间，前面的几次一起重测 */
         printf("NOTE api=" BENCH_API " scene=%s timer=cpu reason=timestamp t0=%llu t1=%llu freq=%llu\n", name,
                (unsigned long long)s.t0, (unsigned long long)s.t1, (unsigned long long)s.freq);
         *use_gpu = 0;
         streak = 0;
         n = 0;
      }
   }
   if (n < reps) {
      printf("BENCH api=" BENCH_API " scene=%s FAILED timestamp_query attempts=%d at=map hr=0x%08lx\n", name,
             attempts, (unsigned long)ts_hr);
      return 0;
   }
   return n;
}

/* 跑一个场景：试跑定 K、正式测、读回核对、打结果行。返回 1 = 通过 */
static int
run_scene(struct bench_dev *b, int scene, const struct bench_args *a, int *use_gpu)
{
   const char *name = bench_scene_name(scene);
   struct bench_fail bad;
   double values[BENCH_MAX_REPS];
   double gpu_ms[BENCH_MAX_REPS];
   double cpu_ms[BENCH_MAX_REPS];
   double value = 0.0;
   double spread = 0.0;
   double gpu_med = 0.0;
   double cpu_med = 0.0;
   double dummy = 0.0;
   unsigned k = 1;
   unsigned n;
   unsigned i;
   int rc;
   HRESULT hr;

   /* 试跑一次定 K：draws 固定 20,000 次绘制，不校准。试跑的时间戳不可用时按 CPU
      时间换算，只影响 K 的大小，不影响读数 */
   if (scene != BENCH_SCENE_DRAWS) {
      struct sample s;

      submit_once(b, scene, 1, *use_gpu, &s);
      if (!s.api_ok) {
         bench_print_error(BENCH_API, name, s.fail_call != NULL ? s.fail_call : "draws", s.fail_status);
         return 0;
      }
      k = bench_calibrate_k(s.gpu_ok ? s.gpu_ms : s.cpu_ms, (double)a->target_ms);
      if (k < bench_scene_min_k(scene))
         k = bench_scene_min_k(scene);
      if (k < 1)
         k = 1;
   }

   n = measure_reps(b, scene, k, a->reps, use_gpu, gpu_ms, cpu_ms);
   if (n == 0)
      return 0;

   /* draws 的读数是 CPU 秒；其余四个用 GPU 秒（没有时间戳时用 CPU 秒） */
   for (i = 0; i < n; i++) {
      const double ms = (scene == BENCH_SCENE_DRAWS || !*use_gpu) ? cpu_ms[i] : gpu_ms[i];
      values[i] = scene_value(scene, k, ms / 1000.0);
   }
   bench_median_spread(values, (int)n, &value, &spread);
   bench_median_spread(gpu_ms, (int)n, &gpu_med, &dummy);
   if (!*use_gpu)
      gpu_med = 0.0;
   bench_median_spread(cpu_ms, (int)n, &cpu_med, &dummy);

   rc = readback_check(b, scene, k, &bad, &hr);
   if (rc < 0) {
      printf("BENCH api=" BENCH_API " scene=%s FAILED readback hr=0x%08lx\n", name, (unsigned long)hr);
      return 0;
   }
   if (rc == 2) {
      /* 核对表在这个 K 下不成立：按 bench_common.h 的约定按通过处理，写明原因 */
      printf("NOTE api=" BENCH_API " scene=%s check skipped k=%u below table minimum %u\n", name, k,
             bench_scene_min_k(scene));
   }
   if (rc == 1) {
      bench_print_fail(BENCH_API, name, value, scene_unit(scene), gpu_med, cpu_med, k, n, spread, bad.x, bad.y,
                       bad.got, bad.want);
      return 0;
   }
   bench_print_scene(BENCH_API, name, value, scene_unit(scene), gpu_med, cpu_med, k, n, spread);
   return 1;
}

/* ---- 资源建立 ------------------------------------------------------------------------ */

/* 建渲染目标、RTV 与回读缓冲：回读缓冲按 GetCopyableFootprints 的首个子资源布局 */
static int
target_create(struct bench_dev *b)
{
   D3D12_RESOURCE_DESC desc;
   UINT rows = 0;
   UINT inc;
   HRESULT hr;

   texture_desc(&desc, BENCH_W, BENCH_H, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
   CHECK_HR(hr, default_resource(b->dev, &desc, &b->rt));
   CHECK_HR(hr, desc_heap_create(b->dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                                &b->rtv_heap));
   inc = b->dev->lpVtbl->GetDescriptorHandleIncrementSize(b->dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   b->rtv = heap_cpu_slot(b->rtv_heap, 0, inc);
   b->dev->lpVtbl->CreateRenderTargetView(b->dev, b->rt, NULL, b->rtv);

   b->dev->lpVtbl->GetCopyableFootprints(b->dev, &desc, 0, 1, 0, &b->rb_fp, &rows, NULL, &b->rb_total);
   if (b->rb_total == 0 || rows < (UINT)BENCH_H) {
      printf("ERROR api=" BENCH_API " call=GetCopyableFootprints row_pitch=%u rows=%u total=%llu\n",
             b->rb_fp.Footprint.RowPitch, rows, (unsigned long long)b->rb_total);
      goto fail;
   }
   CHECK_HR(hr, buffer_create(b->dev, D3D12_HEAP_TYPE_READBACK, b->rb_total, &b->rb));
   return 1;

fail:
   return 0;
}

/* 建 tex 的纹理：纹理本身、上传堆（按足迹填 bench_texel）、SRV 与描述符堆 */
static int
texture_create(struct bench_dev *b)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   UINT inc;
   UINT rows = 0;
   UINT64 total = 0;
   D3D12_RANGE none = { 0, 0 };
   unsigned char *mapped = NULL;
   unsigned char *texels = NULL;
   unsigned x;
   unsigned y;
   HRESULT hr;

   texture_desc(&desc, TEX_SIZE, TEX_SIZE, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_NONE);
   CHECK_HR(hr, default_resource(b->dev, &desc, &b->tex));
   b->dev->lpVtbl->GetCopyableFootprints(b->dev, &desc, 0, 1, 0, &fp, &rows, NULL, &total);
   if (total == 0 || rows < (UINT)TEX_SIZE) {
      printf("ERROR api=" BENCH_API " call=GetCopyableFootprints object=texture row_pitch=%u rows=%u total=%llu\n",
             fp.Footprint.RowPitch, rows, (unsigned long long)total);
      goto fail;
   }
   CHECK_HR(hr, buffer_create(b->dev, D3D12_HEAP_TYPE_UPLOAD, total, &b->tex_upload));

   /* 上传堆按足迹的行距填：纹素 (x,y) 的内容由 bench_texel 给出，四个程序填出的
      字节相同 */
   texels = malloc((size_t)TEX_SIZE * (size_t)TEX_SIZE * 4u);
   if (texels == NULL) {
      printf("ERROR api=" BENCH_API " call=malloc bytes=%llu\n",
             (unsigned long long)((size_t)TEX_SIZE * (size_t)TEX_SIZE * 4u));
      goto fail;
   }
   for (y = 0; y < (unsigned)TEX_SIZE; y++) {
      for (x = 0; x < (unsigned)TEX_SIZE; x++)
         bench_texel((int)x, (int)y, texels + ((size_t)y * TEX_SIZE + x) * 4u);
   }
   hr = b->tex_upload->lpVtbl->Map(b->tex_upload, 0, &none, (void **)&mapped);
   if (FAILED(hr) || mapped == NULL) {
      printf("ERROR api=" BENCH_API " call=Map object=texture upload hr=0x%08lx\n", (unsigned long)hr);
      goto fail;
   }
   for (y = 0; y < (unsigned)TEX_SIZE; y++) {
      memcpy(mapped + fp.Offset + (size_t)y * fp.Footprint.RowPitch, texels + (size_t)y * TEX_SIZE * 4u,
             (size_t)TEX_SIZE * 4u);
   }
   b->tex_upload->lpVtbl->Unmap(b->tex_upload, 0, NULL);
   free(texels);
   texels = NULL;

   /* SRV：整个 1024×1024 单 mip 的纹理，着色器按 4 分量直接取 */
   CHECK_HR(hr, desc_heap_create(b->dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
                                D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &b->srv_heap));
   inc = b->dev->lpVtbl->GetDescriptorHandleIncrementSize(b->dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   memset(&srv, 0, sizeof(srv));
   srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
   srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   srv.Texture2D.MostDetailedMip = 0;
   srv.Texture2D.MipLevels = 1;
   srv.Texture2D.PlaneSlice = 0;
   srv.Texture2D.ResourceMinLODClamp = 0.0f;
   b->dev->lpVtbl->CreateShaderResourceView(b->dev, b->tex, &srv, heap_cpu_slot(b->srv_heap, 0, inc));
   memset(&b->srv_gpu, 0, sizeof(b->srv_gpu));
   b->srv_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(b->srv_heap, &b->srv_gpu);

   /* 上传：COMMON → COPY_DEST → CopyTextureRegion → PIXEL_SHADER_RESOURCE */
   {
      D3D12_TEXTURE_COPY_LOCATION dst;
      D3D12_TEXTURE_COPY_LOCATION src;
      struct sample s;

      memset(&s, 0, sizeof(s));
      s.api_ok = 1;
      hr = b->alloc->lpVtbl->Reset(b->alloc);
      if (FAILED(hr)) {
         printf("ERROR api=" BENCH_API " call=Reset object=allocator (texture upload) hr=0x%08lx\n",
                (unsigned long)hr);
         goto fail;
      }
      hr = b->list->lpVtbl->Reset(b->list, b->alloc, NULL);
      if (FAILED(hr)) {
         printf("ERROR api=" BENCH_API " call=Reset object=list (texture upload) hr=0x%08lx\n",
                (unsigned long)hr);
         goto fail;
      }
      transition(b->list, b->tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      memset(&dst, 0, sizeof(dst));
      dst.pResource = b->tex;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      dst.SubresourceIndex = 0;
      memset(&src, 0, sizeof(src));
      src.pResource = b->tex_upload;
      src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      src.PlacedFootprint = fp;
      b->list->lpVtbl->CopyTextureRegion(b->list, &dst, 0, 0, 0, &src, NULL);
      transition(b->list, b->tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
      hr = b->list->lpVtbl->Close(b->list);
      if (FAILED(hr)) {
         printf("ERROR api=" BENCH_API " call=Close object=texture upload hr=0x%08lx\n", (unsigned long)hr);
         goto fail;
      }
      if (!execute_wait(b, &s)) {
         printf("ERROR api=" BENCH_API " call=%s object=texture upload %s\n",
                s.fail_call != NULL ? s.fail_call : "execute", s.fail_status);
         goto fail;
      }
   }
   return 1;

fail:
   free(texels);
   return 0;
}

/* 建常量缓冲、draws 的顶点缓冲、五个管线状态、根签名与时间戳查询 */
static int
setup(struct bench_dev *b)
{
   float alu[4];
   float *quads = NULL;
   D3D12_RANGE none = { 0, 0 };
   void *mapped = NULL;
   D3D12_QUERY_HEAP_DESC qd;
   unsigned i;
   unsigned scene;
   HRESULT hr;

   /* alu 的 a、b：a = 1、b = 0。常量缓冲按 256 字节建，前面 16 字节有效 */
   alu[0] = 1.0f;
   alu[1] = 0.0f;
   alu[2] = 0.0f;
   alu[3] = 0.0f;
   CHECK_HR(hr, buffer_create(b->dev, D3D12_HEAP_TYPE_UPLOAD, ALU_CB_BYTES, &b->cb_alu));
   hr = b->cb_alu->lpVtbl->Map(b->cb_alu, 0, &none, &mapped);
   if (FAILED(hr) || mapped == NULL) {
      printf("ERROR api=" BENCH_API " call=Map object=alu constants hr=0x%08lx\n", (unsigned long)hr);
      goto fail;
   }
   memset(mapped, 0, ALU_CB_BYTES);
   memcpy(mapped, alu, sizeof(alu));
   b->cb_alu->lpVtbl->Unmap(b->cb_alu, 0, NULL);

   /* draws 的方块顶点：第 i 个方块按三角带画四个顶点，依次是 (x,y)、(x+8,y)、
      (x,y+8)、(x+8,y+8) 像素，位置由 bench_draw_origin 算 */
   quads = malloc((size_t)DRAWS_COUNT * 8u * sizeof(float));
   if (quads == NULL) {
      printf("ERROR api=" BENCH_API " call=malloc bytes=%llu\n",
             (unsigned long long)((size_t)DRAWS_COUNT * 8u * sizeof(float)));
      goto fail;
   }
   for (i = 0; i < DRAWS_COUNT; i++) {
      int ox;
      int oy;
      float *q = quads + (size_t)i * 8u;

      bench_draw_origin(i, &ox, &oy);
      q[0] = (float)ox;
      q[1] = (float)oy;
      q[2] = (float)(ox + DRAWS_CELL);
      q[3] = (float)oy;
      q[4] = (float)ox;
      q[5] = (float)(oy + DRAWS_CELL);
      q[6] = (float)(ox + DRAWS_CELL);
      q[7] = (float)(oy + DRAWS_CELL);
   }
   CHECK_HR(hr, buffer_create(b->dev, D3D12_HEAP_TYPE_UPLOAD,
                              (UINT64)DRAWS_COUNT * 8u * sizeof(float), &b->vb_draws));
   hr = b->vb_draws->lpVtbl->Map(b->vb_draws, 0, &none, &mapped);
   if (FAILED(hr) || mapped == NULL) {
      printf("ERROR api=" BENCH_API " call=Map object=draws vertices hr=0x%08lx\n", (unsigned long)hr);
      goto fail;
   }
   memcpy(mapped, quads, (size_t)DRAWS_COUNT * 8u * sizeof(float));
   b->vb_draws->lpVtbl->Unmap(b->vb_draws, 0, NULL);
   free(quads);
   quads = NULL;

   CHECK_HR(hr, root_signature_make(b->dev, &b->rs));
   for (scene = 0; scene < BENCH_SCENE_COUNT; scene++)
      CHECK_HR(hr, pso_create(b->dev, b->rs, (int)scene, &b->pso[scene]));

   /* 时间戳：2 个查询的堆与 16 字节的回读缓冲 */
   memset(&qd, 0, sizeof(qd));
   qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
   qd.Count = 2;
   qd.NodeMask = 0;
   CHECK_HR(hr, b->dev->lpVtbl->CreateQueryHeap(b->dev, &qd, &IID_ID3D12QueryHeap, (void **)&b->qheap));
   CHECK_HR(hr, buffer_create(b->dev, D3D12_HEAP_TYPE_READBACK, 2u * sizeof(UINT64), &b->qrb));

   return 1;

fail:
   free(quads);
   return 0;
}

/* ---- 主程序 -------------------------------------------------------------------------- */

int
main(int argc, char **argv)
{
   struct bench_args a;
   struct adapter_info infos[ADPICK_MAX_ADAPTERS];
   IDXGIFactory1 *factory = NULL;
   IDXGIFactory4 *factory4 = NULL;
   IDXGIAdapter1 *warp_ad = NULL;
   IDXGIAdapter1 *chosen = NULL;
   struct bench_dev b;
   char device_name[512] = "";
   unsigned vendor_id = 0;
   unsigned device_id = 0;
   unsigned luid_high = 0;
   unsigned luid_low = 0;
   int sel = -1;
   int n_adapters = 0;
   int use_gpu;
   int pick_path;
   unsigned pass = 0;
   unsigned fail = 0;
   unsigned scene;
   HRESULT hr;
   HRESULT freq_hr = E_FAIL;
   int i;

   if (bench_parse_args(argc, argv, &a) != 0)
      return BENCH_EXIT_USAGE;
   if (a.help) {
      bench_usage(argv[0], " [-a <index>] [-luid <high>:<low>] [-warp]");
      return BENCH_EXIT_OK;
   }

   memset(&b, 0, sizeof(b));
   for (i = 0; i < ADPICK_MAX_ADAPTERS; i++)
      memset(&infos[i], 0, sizeof(infos[i]));

   /* DXGI 枚举。缺省选法要查适配器类型位，先把 gdi32 的三个入口取到手 */
   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr)) {
      printf("ERROR api=" BENCH_API " call=CreateDXGIFactory1 hr=0x%08lx\n", (unsigned long)hr);
      return BENCH_EXIT_SETUP;
   }
   for (i = 0; i < ADPICK_MAX_ADAPTERS; i++) {
      IDXGIAdapter1 *ad = NULL;

      if (factory->lpVtbl->EnumAdapters1(factory, (UINT)i, &ad) != S_OK || ad == NULL)
         break;
      infos[n_adapters].ad = ad;
      ad->lpVtbl->GetDesc1(ad, &infos[n_adapters].desc);
      desc_to_utf8(infos[n_adapters].desc.Description, infos[n_adapters].name, sizeof(infos[n_adapters].name));
      n_adapters++;
   }

   pick_path = !a.warp && !a.have_luid && a.adapter == BENCH_UNSET;
   if (pick_path) {
      if (!kmt_load())
         printf("NOTE api=" BENCH_API " adapter type query unavailable: gdi32.dll entry, GetLastError=%lu\n",
                (unsigned long)g_kmt.error);
      for (i = 0; i < n_adapters; i++) {
         if (g_kmt.open_adapter == NULL)
            break;
         infos[i].type_status = pick_adapter_type(infos[i].desc.AdapterLuid, &infos[i].type_bits);
         infos[i].type_ok = infos[i].type_status == 0;
      }
      sel = pick_select_adapter(infos, n_adapters);
      if (sel < 0) {
         printf("ERROR api=" BENCH_API " no adapter selected (%d listed): no adapter matches the RK3588 rules"
                " (adapter type, name, vendor)\n",
                n_adapters);
         return BENCH_EXIT_NO_ADAPTER;
      }
      chosen = infos[sel].ad;
      desc_to_utf8(infos[sel].desc.Description, device_name, sizeof(device_name));
      vendor_id = infos[sel].desc.VendorId;
      device_id = infos[sel].desc.DeviceId;
      luid_high = (unsigned)infos[sel].desc.AdapterLuid.HighPart;
      luid_low = (unsigned)infos[sel].desc.AdapterLuid.LowPart;
   } else if (!a.warp && a.have_luid) {
      for (i = 0; i < n_adapters; i++) {
         const LUID l = infos[i].desc.AdapterLuid;

         if ((((uint64_t)(uint32_t)l.HighPart << 32) | (uint64_t)(uint32_t)l.LowPart) == a.luid) {
            sel = i;
            break;
         }
      }
      if (sel < 0) {
         printf("ERROR api=" BENCH_API " no adapter with luid=%08x:%08x (%d listed)\n", (unsigned)(a.luid >> 32),
                (unsigned)(a.luid & 0xffffffffu), n_adapters);
         return BENCH_EXIT_NO_ADAPTER;
      }
      chosen = infos[sel].ad;
      desc_to_utf8(infos[sel].desc.Description, device_name, sizeof(device_name));
      vendor_id = infos[sel].desc.VendorId;
      device_id = infos[sel].desc.DeviceId;
      luid_high = (unsigned)infos[sel].desc.AdapterLuid.HighPart;
      luid_low = (unsigned)infos[sel].desc.AdapterLuid.LowPart;
   } else if (!a.warp && a.adapter != BENCH_UNSET) {
      if (a.adapter >= (unsigned)n_adapters) {
         printf("ERROR api=" BENCH_API " -a %u is out of range (adapters=%d)\n", a.adapter, n_adapters);
         return BENCH_EXIT_USAGE;
      }
      sel = (int)a.adapter;
      chosen = infos[sel].ad;
      desc_to_utf8(infos[sel].desc.Description, device_name, sizeof(device_name));
      vendor_id = infos[sel].desc.VendorId;
      device_id = infos[sel].desc.DeviceId;
      luid_high = (unsigned)infos[sel].desc.AdapterLuid.HighPart;
      luid_low = (unsigned)infos[sel].desc.AdapterLuid.LowPart;
   } else {
      /* -warp：WARP 不在 EnumAdapters1 的表里，经 IDXGIFactory4 取它的说明与 LUID */
      DXGI_ADAPTER_DESC1 wd;

      hr = factory->lpVtbl->QueryInterface(factory, &IID_IDXGIFactory4, (void **)&factory4);
      memset(&wd, 0, sizeof(wd));
      if (SUCCEEDED(hr) && factory4 != NULL)
         hr = factory4->lpVtbl->EnumWarpAdapter(factory4, &IID_IDXGIAdapter1, (void **)&warp_ad);
      if (FAILED(hr) || warp_ad == NULL) {
         printf("ERROR api=" BENCH_API " call=EnumWarpAdapter hr=0x%08lx\n", (unsigned long)hr);
         return BENCH_EXIT_NO_ADAPTER;
      }
      chosen = warp_ad;
      warp_ad->lpVtbl->GetDesc1(warp_ad, &wd);
      desc_to_utf8(wd.Description, device_name, sizeof(device_name));
      vendor_id = wd.VendorId;
      device_id = wd.DeviceId;
      luid_high = (unsigned)wd.AdapterLuid.HighPart;
      luid_low = (unsigned)wd.AdapterLuid.LowPart;
   }

   /* 建设备：本驱动的 D3D12 缺省关，建不成时按设计以退出码 2 结束并写出返回值 */
   hr = D3D12CreateDevice((IUnknown *)chosen, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&b.dev);
   if (FAILED(hr) || b.dev == NULL) {
      printf("ERROR api=" BENCH_API " call=D3D12CreateDevice feature_level=11_0 adapter=\"%s\" hr=0x%08lx\n",
             device_name, (unsigned long)hr);
      return BENCH_EXIT_SETUP;
   }

   /* 直接队列、一个分配器、一张列表、一个栅栏与等待事件 */
   {
      D3D12_COMMAND_QUEUE_DESC qd;

      memset(&qd, 0, sizeof(qd));
      qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
      qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
      qd.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
      qd.NodeMask = 0;
      hr = b.dev->lpVtbl->CreateCommandQueue(b.dev, &qd, &IID_ID3D12CommandQueue, (void **)&b.queue);
      if (FAILED(hr) || b.queue == NULL) {
         printf("ERROR api=" BENCH_API " call=CreateCommandQueue hr=0x%08lx\n", (unsigned long)hr);
         return BENCH_EXIT_SETUP;
      }
   }
   hr = b.dev->lpVtbl->CreateCommandAllocator(b.dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
                                             (void **)&b.alloc);
   if (FAILED(hr) || b.alloc == NULL) {
      printf("ERROR api=" BENCH_API " call=CreateCommandAllocator hr=0x%08lx\n", (unsigned long)hr);
      return BENCH_EXIT_SETUP;
   }
   hr = b.dev->lpVtbl->CreateCommandList(b.dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, b.alloc, NULL,
                                         &IID_ID3D12GraphicsCommandList, (void **)&b.list);
   if (FAILED(hr) || b.list == NULL) {
      printf("ERROR api=" BENCH_API " call=CreateCommandList hr=0x%08lx\n", (unsigned long)hr);
      return BENCH_EXIT_SETUP;
   }
   /* 刚建的列表处于录制中；分配器在列表录制期间不能 Reset，所以先关一次。此后每次
      提交都是 Reset(分配器) → Reset(列表) */
   hr = b.list->lpVtbl->Close(b.list);
   if (FAILED(hr)) {
      printf("ERROR api=" BENCH_API " call=Close object=new command list hr=0x%08lx\n", (unsigned long)hr);
      return BENCH_EXIT_SETUP;
   }
   hr = b.dev->lpVtbl->CreateFence(b.dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&b.fence);
   if (FAILED(hr) || b.fence == NULL) {
      printf("ERROR api=" BENCH_API " call=CreateFence hr=0x%08lx\n", (unsigned long)hr);
      return BENCH_EXIT_SETUP;
   }
   b.fence_event = CreateEventW(NULL, FALSE, FALSE, NULL);
   if (b.fence_event == NULL) {
      printf("ERROR api=" BENCH_API " call=CreateEventW GetLastError=%lu\n", (unsigned long)GetLastError());
      return BENCH_EXIT_SETUP;
   }

   /* 时间戳频率：取不到时整个程序用 CPU 时间，原因写在下面的 NOTE */
   freq_hr = b.queue->lpVtbl->GetTimestampFrequency(b.queue, &b.freq);
   if (FAILED(freq_hr) || b.freq == 0)
      b.freq = 0;

   if (!target_create(&b)) {
      printf("ERROR api=" BENCH_API " setup failed object=render target adapter=\"%s\"\n", device_name);
      return BENCH_EXIT_SETUP;
   }
   if (!texture_create(&b)) {
      printf("ERROR api=" BENCH_API " setup failed object=texture adapter=\"%s\"\n", device_name);
      return BENCH_EXIT_SETUP;
   }
   if (!setup(&b)) {
      printf("ERROR api=" BENCH_API " setup failed object=pipeline adapter=\"%s\"\n", device_name);
      return BENCH_EXIT_SETUP;
   }

   /* 时间戳是否可用：试跑一次 fill。不可用时整个程序按 CPU 时间，原因写在下一行 */
   {
      struct sample s;

      submit_once(&b, BENCH_SCENE_FILL, 1, b.freq != 0, &s);
      use_gpu = s.api_ok && s.gpu_ok;
      bench_print_info(BENCH_API, device_name, vendor_id, device_id, use_gpu);
      if (!use_gpu) {
         if (FAILED(freq_hr) || b.freq == 0)
            printf("NOTE api=" BENCH_API " timer=cpu reason=GetTimestampFrequency hr=0x%08lx freq=%llu\n",
                   (unsigned long)freq_hr, (unsigned long long)b.freq);
         else
            printf("NOTE api=" BENCH_API " timer=cpu reason=timestamp t0=%llu t1=%llu freq=%llu api_ok=%d\n",
                   (unsigned long long)s.t0, (unsigned long long)s.t1, (unsigned long long)s.freq, s.api_ok);
      }
   }
   printf("BENCH-ADAPTER index=%d luid=%08x:%08x via=%s\n", a.warp ? -1 : sel, luid_high,
          luid_low, a.warp ? "warp" : pick_path ? "pick" : a.have_luid ? "luid" : "index");

   for (scene = 0; scene < BENCH_SCENE_COUNT; scene++) {
      if ((a.scenes & BENCH_SCENE_BIT(scene)) == 0)
         continue;
      if (run_scene(&b, (int)scene, &a, &use_gpu))
         pass++;
      else
         fail++;
   }

   bench_print_summary(pass, fail, BENCH_API, device_name);
   return fail != 0 ? BENCH_EXIT_FAIL : BENCH_EXIT_OK;
}

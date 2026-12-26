/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_gsh.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -gsh 组（模块文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_gfx.h 之后包含一次，不单独编译：用那里的 11_0
 * 运行器（d12p_gfx_run_group，含建设备与换设备规则）、拒绝项的换设备
 * （d12p_gfx_reject_device）、图形管线状态的建立与明细行（d12p_gfx_create、
 * d12p_gfx_rs_line、d12p_gfx_pso_line）、共用的小工具（d12p_test）、着色器容器
 * （d3d12probe_gsh_dxil.h、d3d12probe_dxbc.h 与 d3d12probe_gfx_dxil.h）、根签名与计算
 * 管线状态（d12p_pso_container_ok、d12p_pso_open_cs）、执行等待（d12p_cmd_execute_wait）、
 * 描述符堆（d12p_bind_create、d12p_bind_starts）、缓冲与纹理的建法（d12p_buffer_create、
 * d12p_tex_texture_desc、d12p_tex_placed_resource）以及派发读回
 * （d12p_compute_pass_create、d12p_compute_transition、d12p_compute_gpu_slot、
 * d12p_compute_read、d12p_cmd_execute_wait）；gsh_ps_static 另用 d3d12probe_draw.h 的图形
 * 管线状态与直接队列（d12p_draw_pso_create、d12p_draw_pass_create），顶点段取 -ebar 一套的
 * ebar_quad_vs。
 *
 * 与 -gfx 一样，本组不能用 d12p_run_group：运行时在核心级设备上拒绝图形对象与纹理，
 * 这些子测试只能在 11_0 设备上建。因此本组由 d12p_gfx_run_group 运行。适配器最高只到
 * 核心级时十三个子测试各打一行 SKIP 并写 reason=core_level；架构不是 UMA 时由本组的
 * gate（d12p_gsh_gate）让十三个子测试各打一行 SKIP 并写 reason=no_uma（自定义 L0 堆只在
 * UMA 架构上可用；管线子测试不用纹理，但与本组其余各项同一口径跳过，运行器不为它们分路）。
 * 调试层要在建设备之前打开，因此 d12p_gsh_debug_layer 由 d3d12probe.c 在运行本组之前
 * 调用一次。
 *
 * 前六个子测试在纹理上取读写结果。纹理一律建在 UMA 架构的自定义堆（D3D12_HEAP_TYPE_CUSTOM、内存池 L0、页面属性
 * WRITE_BACK）上，照 d3d12probe_tex.h 的 tex_cpu 用 WriteToSubresource 写入。不录纹理
 * 拷贝，也不录纹理屏障：两种操作归另一份工作流。只读的纹理从 COMMON 按 D3D12 的隐式
 * 状态提升作着色器读（GENERIC_READ 含 NON_PIXEL_SHADER_RESOURCE）；要写的纹理带
 * ALLOW_SIMULTANEOUS_ACCESS，从 COMMON 直接作 UAV 写 [推断]。这条推断在电脑上以 WARP
 * 加调试层核对：d12p_gsh_debug_layer 在 -warp 进程里尽力打开调试层并打印结果，六个
 * 子测试在无纹理屏障的前提下执行、设备未移除、读回值正确，即说明 WARP 接受这两条路径。
 *
 * 计算着色器把结果写进 RWByteAddressBuffer（原始 UAV），派发后转到 COPY_SOURCE 再拷到
 * 回读堆比对；cs_tex_uav 一项由 RWTexture2D<uint> 直接写 4x4 图样，用
 * ReadFromSubresource 读回。缓冲的两次转换与回读拷贝是缓冲操作，不是纹理操作。
 *
 * 第八项 gsh_ps_static 真的绘制一次：纹理与输出缓冲的建法同上；另建一张 4x4
 * R8G8B8A8_UNORM 提交纹理作渲染目标，建立时状态即为 RENDER_TARGET，自建 RTV 堆与 RTV，
 * 图形管线状态与直接队列照 -draw 的写法建（d12p_draw_pso_create、d12p_draw_pass_create）。
 * 像素段把采样结果写进原始 UAV 缓冲，读回方式与计算用例相同，不读渲染目标。渲染目标
 * 只作光栅化的目标，不转换状态，因此本组仍不录纹理屏障。
 *
 * 其余六个子测试（第七项 gsh_res 与第九至第十三项）分两类：五项只建图形管线状态
 * （gsh_res、gsh_pssv、gsh_uav、gsh_reject、gsh_dxbc；建根签名与管线状态，建完即拆，不建
 * 渲染目标资源、不建描述符、不建队列、不提交命令、不绘制），另一项 cs_dxbc 建原始
 * UAV 缓冲、回读缓冲与计算管线状态，派发一次后把结果读回比对。描述符不建的原因：
 * 管线状态与描述符内容无关，资源到绑定的映射在翻译阶段按根签名做。
 *
 * 子测试：
 *   cs_tex_load    4x4 R8G8B8A8_UNORM 各点不同值，Load 16 点写进 UAV，读回 16 个双字
 *                  逐点比对。
 *   cs_tex_sample  同一纹理，堆里的点采样采样器在四个纹素中心 SampleLevel(0)，读回
 *                  4 个双字。
 *   cs_tex_static  与 cs_tex_sample 同形，采样器换成根签名里的静态点采样器，读回
 *                  4 个双字；绑定要四套描述符集（见接口约定第 2 条）。
 *   cs_tex_minlod  3 级 mip 各一种颜色，两个 SRV 的 ResourceMinLODClamp 取 1.0 与 0.0，
 *                  SampleLevel(0) 分别得第 1 级与第 0 级的颜色，读回 2 个双字。
 *   cs_null_desc   表里放空 SRV 与空 UAV：空 SRV 读得 0，空 UAV 的写不影响别处，
 *                  设备未移除。
 *   cs_tex_uav     RWTexture2D<uint> 写 4x4 图样（0x1000 起的递增值），
 *                  ReadFromSubresource 读回 16 个双字。
 *   gsh_res        顶点可见与像素可见各一个根 CBV b0；像素段另经描述符表读 t0 的纹理与
 *                  s0 的采样器、经根签名读静态采样器 s1（描述符集第 3 套）。建一份。
 *   gsh_ps_static  像素段经根签名里像素可见的静态点采样器 s0（CLAMP）采样 t0，画一个覆盖
 *                  4x4 视口的三角形，每个像素写三个双字进 u1 的原始 UAV：纹素中心、纹素内
 *                  偏右下（线性过滤时不符）、坐标加 1.0（不是 CLAMP 时不符），读回 48 个
 *                  双字逐个比对。
 *   gsh_pssv      十一项，每项在一台新设备上各建一份：写 SV_Depth、写
 *                  SV_DepthGreaterEqual、输出 SV_Coverage、读 SV_SampleIndex 加单采样
 *                  渲染目标、读 SV_SampleIndex 加 4 采样渲染目标（观察项，返回码按适配器
 *                  比对）、写 SV_StencilRef（之前另打一行能力；能力行报告不支持时为观
 *                  察项）、写 SV_StencilRef 不带深度模板格式（观察项）、写 SV_Depth 加
 *                  D24_UNORM_S8_UINT（观察项）、[earlydepthstencil]、discard、双源混合。
 *   gsh_uav        顶点段写 RWByteAddressBuffer、像素段写 RWTexture2D，各建一份。
 *   gsh_reject     读 SV_RenderTargetArrayIndex 的像素段与可见性不符的根签名各一次，每项在
 *                  一台新设备上运行；只核对调用返回、打印 hr 与设备状态，返回码按适配器
 *                  比对（期望表见 README.md）。
 *   gsh_dxbc       三份图形管线状态各建一次：两段都是 DXBC、带插值量的两段都是 DXBC、
 *                  DXBC 顶点加 DXIL 像素。三段都是 fxc 或 dxc 编出的容器全文，由运行时
 *                  按自己的规则交给驱动；只核对管线状态能否建成。
 *   cs_dxbc        两份 fxc 编的计算着色器各派发一次并读回四个双字：cs_5_0 往原始 UAV
 *                  写递增值，cs_5_1 把资源声明在 space1，根签名的 UAV 表也写资源空间 1。
 *
 * 明细行前缀 D12P-GSH。每个 SKIP、失败都写清原因（对象、字段、取值）；建视图一类没有
 * 返回值的入口用 GetDeviceRemovedReason 核对。程序不开窗口、不出可见画面（gsh_ps_static
 * 只画进离屏渲染目标）；所有对象建完即拆。
 */
#ifndef D12PROBE_GSH_H
#define D12PROBE_GSH_H

#include "d3d12probe_gsh_dxil.h"
#include "d3d12probe_dxbc.h"
#include "d3d12probe_ebar_dxil.h" /* gsh_ps_static 的顶点段 ebar_quad_vs */

/* 纹理边长、mip 数；输出 UAV 缓冲与回读缓冲都是 256 字节（64 个双字） */
#define D12P_GSH_TEX_W    4u
#define D12P_GSH_TEX_H    4u
#define D12P_GSH_MIPS     3u
#define D12P_GSH_OUT_BYTES 256u
#define D12P_GSH_OUT_UINTS (D12P_GSH_OUT_BYTES / 4u)

/* cs_null_desc 的哨兵：空 SRV 读得 0，第二双字是着色器执行过的标记 */
#define D12P_GSH_NULL_SENTINEL 0xC0FFEE00u
/* cs_tex_uav 的图样起点 */
#define D12P_GSH_UAV_BASE 0x1000u

/* 4x4 纹理第 i 个纹素的四个通道字节，依次是 i*4+0..3；打包成着色器 Pack 的形状 */
static UINT32
d12p_gsh_texel(UINT64 i)
{
   UINT32 b0 = (UINT32)((i * 4u + 0u) & 0xffu);
   UINT32 b1 = (UINT32)((i * 4u + 1u) & 0xffu);
   UINT32 b2 = (UINT32)((i * 4u + 2u) & 0xffu);
   UINT32 b3 = (UINT32)((i * 4u + 3u) & 0xffu);
   return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
}

/* 三级 mip 的颜色，按 R、G、B、A 字节打包，与着色器 Pack 一致 */
static const UINT32 d12p_gsh_mip_color[D12P_GSH_MIPS] = {
   0xff332211u,
   0xff665544u,
   0xff998877u,
};

/* cs_tex_sample 与 cs_tex_static 采样的四个纹素：(0,0)、(3,0)、(0,3)、(3,3) */
static const unsigned d12p_gsh_sample_idx[4] = { 0u, 3u, 12u, 15u };

static UINT32 d12p_gsh_want_load(UINT64 i)    { return d12p_gsh_texel(i); }
static UINT32 d12p_gsh_want_sample(UINT64 i)  { return d12p_gsh_texel(d12p_gsh_sample_idx[i]); }
static UINT32 d12p_gsh_want_minlod(UINT64 i)  { return i == 0u ? d12p_gsh_mip_color[1] : d12p_gsh_mip_color[0]; }
static UINT32 d12p_gsh_want_null(UINT64 i)    { return i == 0u ? 0u : D12P_GSH_NULL_SENTINEL; }
static UINT32 d12p_gsh_want_uav(UINT64 i)     { return D12P_GSH_UAV_BASE + (UINT32)i; }

/* ---- D3D12 调试层（仅 -warp 进程尽力打开，缺失时打印原因，不影响判定） --------
 * 打开取 d3d12probe_core.c 的 d12p_debug_layer_open，与 -debuglayer 同一份；本组只打自己的
 * D12P-GSH 行，不排空消息。 */

static void
d12p_gsh_debug_layer(void)
{
   HRESULT hr;

   if (!g_warp) {
      printf("D12P-GSH a0 test=debug_layer state=off reason=no_warp\n");
      return;
   }
   hr = d12p_debug_layer_open();
   if (SUCCEEDED(hr)) {
      printf("D12P-GSH a0 test=debug_layer state=on hr=0x%08lx\n", (unsigned long)hr);
   } else {
      printf("D12P-GSH a0 test=debug_layer state=unavailable hr=0x%08lx "
             "object=D3D12GetDebugInterface field=SDK_layers value=absent\n", (unsigned long)hr);
   }
}

/* ---- 一个子测试的描述 ------------------------------------------------------ */

typedef enum {
   D12P_GSH_VIEW_NONE = 0,
   D12P_GSH_VIEW_SRV,        /* 纹理 SRV，ResourceMinLODClamp 由 clampv 给出 */
   D12P_GSH_VIEW_SRV_NULL,   /* 空 SRV：资源指针为空，描述按二维纹理填写 */
   D12P_GSH_VIEW_UAV_RAW,    /* 输出 RWByteAddressBuffer 的原始 UAV */
   D12P_GSH_VIEW_UAV_NULL,   /* 空 UAV：资源指针为空，描述按原始缓冲填写 */
   D12P_GSH_VIEW_UAV_TEX,    /* RWTexture2D<uint> 的类型化 UAV */
} D12P_GSH_VIEW;

/* 一个根参数：一张单范围描述符表。heap=0 视图堆、1 采样器堆；slot 是表在堆里的首下标，
 * space 是描述符范围的 RegisterSpace（SM 5.1 的 space1 用 1，其余为 0）。 */
typedef struct D12P_GSH_BIND {
   D3D12_DESCRIPTOR_RANGE_TYPE type;
   unsigned reg;
   unsigned count;
   int heap;
   unsigned slot;
   unsigned space;
} D12P_GSH_BIND;

typedef struct D12P_GSH_CASE {
   const char *name;
   const char *shader;
   D12P_GSH_VIEW view[4];
   float clampv[4];
   unsigned nview;
   unsigned nsamp;             /* 采样器堆描述符数（0 或 1） */
   int static_sampler;         /* 根签名里放一个静态点采样器 s0 */
   D12P_GSH_BIND binds[4];
   unsigned nbinds;
   DXGI_FORMAT tex_fmt;        /* UNKNOWN 表示不建纹理（空描述符用例） */
   unsigned tex_mips;
   D3D12_RESOURCE_FLAGS tex_flags;
   int tex_mip_colors;         /* 1：每级 mip 填不同颜色；0：单 mip 填递增图样 */
   int tex_readback;           /* 1：ReadFromSubresource 读回纹理，不建输出 UAV 缓冲 */
   unsigned nread;
   UINT32 (*want)(UINT64);
   unsigned dx, dy, dz;
} D12P_GSH_CASE;

/* 容器按四张表查：-gsh 一套（dxc 编的 SM 6.0）、DXBC 一套（fxc 编的 SM
 * 5.0/5.1）、-gfx 一套（"DXBC 顶点加 DXIL 像素"一项用的常量色像素段）与 -ebar
 * 一套（gsh_ps_static 用的覆盖整张渲染目标的顶点段）。四张表的名字互不重复。
 * 缺一份时返回 NULL，由调用方写清哪一份缺。 */
static const struct d12p_pso_dxil *
d12p_gsh_find(const char *name)
{
   for (unsigned i = 0; i < d12p_gsh_dxil_count; i++)
      if (strcmp(d12p_gsh_dxil_table[i].name, name) == 0)
         return &d12p_gsh_dxil_table[i];
   for (unsigned i = 0; i < d12p_dxbc_dxil_count; i++)
      if (strcmp(d12p_dxbc_dxil_table[i].name, name) == 0)
         return &d12p_dxbc_dxil_table[i];
   for (unsigned i = 0; i < d12p_gfx_dxil_count; i++)
      if (strcmp(d12p_gfx_dxil_table[i].name, name) == 0)
         return &d12p_gfx_dxil_table[i];
   for (unsigned i = 0; i < d12p_ebar_dxil_count; i++)
      if (strcmp(d12p_ebar_dxil_table[i].name, name) == 0)
         return &d12p_ebar_dxil_table[i];
   return NULL;
}

/* ---- 资源与建法 ------------------------------------------------------------ */

typedef struct D12P_GSH_OBJ {
   ID3D12Heap *heap;
   ID3D12Resource *tex;
   ID3D12Resource *out;
   ID3D12Resource *rb;
   ID3D12DescriptorHeap *view_heap;
   ID3D12DescriptorHeap *samp_heap;
   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso;
   D12P_COMPUTE_PASS pass;
   D3D12_RESOURCE_DESC tdesc;  /* 纹理的描述（不建纹理时全 0） */
   SIZE_T vcpu, scpu;          /* 视图堆与采样器堆的 CPU 起点 */
   UINT64 vgpu, sgpu;          /* 两个堆的 GPU 起点 */
   UINT vinc, sinc;            /* 两类描述符的步长 */
} D12P_GSH_OBJ;

static void
d12p_gsh_release(D12P_GSH_OBJ *o)
{
   d12p_compute_pass_destroy(&o->pass);
   if (o->pso != NULL)       o->pso->lpVtbl->Release(o->pso);
   if (o->rs != NULL)        o->rs->lpVtbl->Release(o->rs);
   if (o->samp_heap != NULL) o->samp_heap->lpVtbl->Release(o->samp_heap);
   if (o->view_heap != NULL) o->view_heap->lpVtbl->Release(o->view_heap);
   if (o->rb != NULL)        o->rb->lpVtbl->Release(o->rb);
   if (o->out != NULL)       o->out->lpVtbl->Release(o->out);
   if (o->tex != NULL)       o->tex->lpVtbl->Release(o->tex);
   if (o->heap != NULL)      o->heap->lpVtbl->Release(o->heap);
   memset(o, 0, sizeof(*o));
}

static D3D12_CPU_DESCRIPTOR_HANDLE
d12p_gsh_cpu(SIZE_T base, unsigned slot, UINT inc)
{
   D3D12_CPU_DESCRIPTOR_HANDLE h;
   h.ptr = base + (SIZE_T)slot * (SIZE_T)inc;
   return h;
}

/* 自定义 UMA 堆：L0、WRITE_BACK、资源堆层级 2 下不带类别限制 */
static HRESULT
d12p_gsh_heap(ID3D12Device *dev, UINT64 size, UINT64 alignment, ID3D12Heap **out)
{
   D3D12_HEAP_DESC hd;

   memset(&hd, 0, sizeof(hd));
   hd.SizeInBytes = size;
   hd.Properties.Type = D3D12_HEAP_TYPE_CUSTOM;
   hd.Properties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_WRITE_BACK;
   hd.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
   hd.Properties.CreationNodeMask = 1;
   hd.Properties.VisibleNodeMask = 1;
   hd.Alignment = alignment;
   hd.Flags = D3D12_HEAP_FLAG_NONE;
   *out = NULL;
   return dev->lpVtbl->CreateHeap(dev, &hd, &IID_ID3D12Heap, (void **)out);
}

/* 用 WriteToSubresource 写纹理：mip 链每级一种颜色，或单 mip 写递增图样 */
static HRESULT
d12p_gsh_write_texture(ID3D12Device *dev, ID3D12Resource *tex, const D3D12_RESOURCE_DESC *desc,
                       const D12P_GSH_CASE *c)
{
   const unsigned mips = c->tex_mips != 0u ? c->tex_mips : 1u;

   for (unsigned m = 0; m < mips; m++) {
      D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout;
      UINT rows = 0;
      UINT64 row_bytes = 0, total = 0;
      UINT64 plane;
      unsigned char *src;
      HRESULT hr;

      memset(&layout, 0, sizeof(layout));
      dev->lpVtbl->GetCopyableFootprints(dev, desc, m, 1, 0, &layout, &rows, &row_bytes, &total);
      plane = (UINT64)layout.Footprint.RowPitch * (UINT64)rows;
      if (plane == 0ull)
         return E_FAIL;
      src = (unsigned char *)calloc(1, (size_t)plane);
      if (src == NULL)
         return E_OUTOFMEMORY;
      for (UINT y = 0; y < layout.Footprint.Height; y++) {
         for (UINT x = 0; x < layout.Footprint.Width; x++) {
            UINT32 v = c->tex_mip_colors ? d12p_gsh_mip_color[m]
                                          : d12p_gsh_texel((UINT64)y * D12P_GSH_TEX_W + x);
            unsigned char *p = src + (size_t)y * (size_t)layout.Footprint.RowPitch + (size_t)x * 4u;
            for (unsigned k = 0; k < 4u; k++)
               p[k] = (unsigned char)((v >> (8u * k)) & 0xffu);
         }
      }
      hr = tex->lpVtbl->WriteToSubresource(tex, m, NULL, src, (UINT)layout.Footprint.RowPitch,
                                          (UINT)plane);
      free(src);
      if (FAILED(hr))
         return hr;
   }
   return S_OK;
}

static void
d12p_gsh_point_sampler(D3D12_SAMPLER_DESC *sd)
{
   memset(sd, 0, sizeof(*sd));
   sd->Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
   sd->AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd->AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd->AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd->MipLODBias = 0.0f;
   sd->MaxAnisotropy = 1;
   sd->ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
   sd->MinLOD = 0.0f;
   sd->MaxLOD = D3D12_FLOAT32_MAX;
}

/* 按 c->binds 建 1.1 版根签名；静态采样器直接放在根签名里 */
static HRESULT
d12p_gsh_open_rs(ID3D12Device *dev, const D12P_GSH_CASE *c,
                 ID3D12RootSignature **rs, const char **stage)
{
   D3D12_DESCRIPTOR_RANGE1 ranges[4];
   D3D12_ROOT_PARAMETER1 params[4];
   D3D12_STATIC_SAMPLER_DESC ss;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;

   memset(ranges, 0, sizeof(ranges));
   memset(params, 0, sizeof(params));
   memset(&ver, 0, sizeof(ver));
   for (unsigned i = 0; i < c->nbinds; i++) {
      ranges[i].RangeType = c->binds[i].type;
      ranges[i].NumDescriptors = c->binds[i].count;
      ranges[i].BaseShaderRegister = c->binds[i].reg;
      ranges[i].RegisterSpace = c->binds[i].space;
      ranges[i].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
      ranges[i].OffsetInDescriptorsFromTableStart = 0;
      params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      params[i].DescriptorTable.NumDescriptorRanges = 1;
      params[i].DescriptorTable.pDescriptorRanges = &ranges[i];
      params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   }
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = c->nbinds;
   ver.Desc_1_1.pParameters = params;
   ver.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   if (c->static_sampler) {
      memset(&ss, 0, sizeof(ss));
      ss.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
      ss.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      ss.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      ss.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      ss.MipLODBias = 0.0f;
      ss.MaxAnisotropy = 0;
      ss.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
      ss.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
      ss.MinLOD = 0.0f;
      ss.MaxLOD = D3D12_FLOAT32_MAX;
      ss.ShaderRegister = 0;
      ss.RegisterSpace = 0;
      ss.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      ver.Desc_1_1.NumStaticSamplers = 1;
      ver.Desc_1_1.pStaticSamplers = &ss;
   }
   return d12p_pso_open_rs(dev, &ver, rs, stage);
}

/* 按 c->view[i] 在视图堆第 i 个槽位写描述符。三个建视图入口没有返回值，
 * 调用方在建完之后用 GetDeviceRemovedReason 核对。 */
static void
d12p_gsh_make_views(ID3D12Device *dev, const D12P_GSH_CASE *c, D12P_GSH_OBJ *o,
                    SIZE_T vcpu, UINT vinc)
{
   for (unsigned i = 0; i < c->nview; i++) {
      D3D12_CPU_DESCRIPTOR_HANDLE slot = d12p_gsh_cpu(vcpu, i, vinc);
      D3D12_SHADER_RESOURCE_VIEW_DESC srv;
      D3D12_UNORDERED_ACCESS_VIEW_DESC uav;

      switch (c->view[i]) {
      case D12P_GSH_VIEW_SRV:
      case D12P_GSH_VIEW_SRV_NULL:
         memset(&srv, 0, sizeof(srv));
         srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
         srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
         srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
         srv.Texture2D.MostDetailedMip = 0;
         srv.Texture2D.MipLevels = c->tex_mips != 0u ? c->tex_mips : 1u;
         srv.Texture2D.PlaneSlice = 0;
         srv.Texture2D.ResourceMinLODClamp = c->clampv[i];
         dev->lpVtbl->CreateShaderResourceView(dev,
            c->view[i] == D12P_GSH_VIEW_SRV ? o->tex : NULL, &srv, slot);
         break;
      case D12P_GSH_VIEW_UAV_RAW:
      case D12P_GSH_VIEW_UAV_NULL:
         memset(&uav, 0, sizeof(uav));
         uav.Format = DXGI_FORMAT_R32_TYPELESS;
         uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
         uav.Buffer.FirstElement = 0;
         uav.Buffer.NumElements = D12P_GSH_OUT_UINTS;
         uav.Buffer.StructureByteStride = 0;
         uav.Buffer.CounterOffsetInBytes = 0;
         uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
         dev->lpVtbl->CreateUnorderedAccessView(dev,
            c->view[i] == D12P_GSH_VIEW_UAV_RAW ? o->out : NULL, NULL, &uav, slot);
         break;
      case D12P_GSH_VIEW_UAV_TEX:
         memset(&uav, 0, sizeof(uav));
         uav.Format = DXGI_FORMAT_R32_UINT;
         uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
         uav.Texture2D.MipSlice = 0;
         uav.Texture2D.PlaneSlice = 0;
         dev->lpVtbl->CreateUnorderedAccessView(dev, o->tex, NULL, &uav, slot);
         break;
      default:
         break;
      }
   }
}

/* 用 ReadFromSubresource 读回 RWTexture2D 的 4x4 图样，按 c->want 比对 */
static HRESULT
d12p_gsh_tex_read(ID3D12Device *dev, ID3D12Resource *tex, const D3D12_RESOURCE_DESC *desc,
                  const D12P_GSH_CASE *c, UINT32 *got, UINT64 *diff)
{
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout;
   UINT rows = 0;
   UINT64 row_bytes = 0, total = 0;
   UINT64 plane;
   unsigned char *dst;
   HRESULT hr;

   memset(&layout, 0, sizeof(layout));
   dev->lpVtbl->GetCopyableFootprints(dev, desc, 0, 1, 0, &layout, &rows, &row_bytes, &total);
   plane = (UINT64)layout.Footprint.RowPitch * (UINT64)rows;
   *got = 0xffffffffu;
   *diff = (UINT64)c->nread;
   if (plane == 0ull)
      return E_FAIL;
   dst = (unsigned char *)calloc(1, (size_t)plane);
   if (dst == NULL)
      return E_OUTOFMEMORY;
   hr = tex->lpVtbl->ReadFromSubresource(tex, dst, (UINT)layout.Footprint.RowPitch, (UINT)plane,
                                        0, NULL);
   if (SUCCEEDED(hr)) {
      *got = ((const UINT32 *)dst)[0];
      *diff = 0;
      for (unsigned i = 0; i < c->nread; i++) {
         UINT32 v = ((const UINT32 *)(dst + (size_t)(i / D12P_GSH_TEX_W) *
                                     (size_t)layout.Footprint.RowPitch))[i % D12P_GSH_TEX_W];
         if (v != c->want(i))
            (*diff)++;
      }
   }
   free(dst);
   return hr;
}

/* ---- 用例的资源与描述符 ----------------------------------------------------
 * 按用例建视图堆、采样器堆（nsamp 不为 0 时）、UMA 自定义堆上的纹理、输出 UAV
 * 缓冲与回读缓冲，并写好视图描述符；计算用例与 gsh_ps_static 共用。成功返回
 * S_OK；失败返回第一步失败的 hr，*stage 写那一步的名字，已建的对象留在 o 里由
 * 调用方 d12p_gsh_release。 */
static HRESULT
d12p_gsh_case_setup(ID3D12Device *dev, const D12P_GSH_CASE *c, D12P_GSH_OBJ *o, const char **stage)
{
   D3D12_RESOURCE_ALLOCATION_INFO info;
   HRESULT hr;

   memset(&info, 0, sizeof(info));

   /* 视图堆 */
   *stage = "view_heap";
   hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, c->nview,
                         D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &o->view_heap);
   if (FAILED(hr) || o->view_heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   d12p_bind_starts(o->view_heap, &o->vcpu, &o->vgpu);
   o->vinc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

   /* 采样器堆（用到堆内采样器时） */
   if (c->nsamp != 0u) {
      D3D12_SAMPLER_DESC sd;
      *stage = "samp_heap";
      hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, c->nsamp,
                            D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &o->samp_heap);
      if (FAILED(hr) || o->samp_heap == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      d12p_bind_starts(o->samp_heap, &o->scpu, &o->sgpu);
      o->sinc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
      d12p_gsh_point_sampler(&sd);
      dev->lpVtbl->CreateSampler(dev, &sd, d12p_gsh_cpu(o->scpu, 0, o->sinc));
   }

   /* UMA 自定义堆上的纹理 */
   if (c->tex_fmt != DXGI_FORMAT_UNKNOWN) {
      d12p_tex_texture_desc(&o->tdesc, D3D12_RESOURCE_DIMENSION_TEXTURE2D,
                            D12P_GSH_TEX_W, D12P_GSH_TEX_H, 1,
                            (UINT16)(c->tex_mips != 0u ? c->tex_mips : 1u),
                            c->tex_fmt, 1, c->tex_flags);
      ID3D12Device_GetResourceAllocationInfo(dev, &info, 0, 1, &o->tdesc);
      *stage = "tex_alloc";
      if (info.SizeInBytes == 0ull || info.SizeInBytes == 0xffffffffffffffffull ||
          info.Alignment == 0ull)
         return E_FAIL;
      *stage = "tex_heap";
      hr = d12p_gsh_heap(dev, info.SizeInBytes, info.Alignment, &o->heap);
      if (FAILED(hr) || o->heap == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      *stage = "tex_create";
      hr = d12p_tex_placed_resource(dev, o->heap, 0, &o->tdesc, &o->tex);
      if (FAILED(hr) || o->tex == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      if (!c->tex_readback) {
         *stage = "tex_write";
         hr = d12p_gsh_write_texture(dev, o->tex, &o->tdesc, c);
         if (FAILED(hr))
            return hr;
      }
   }

   /* 输出 UAV 缓冲与回读缓冲（ReadFromSubresource 一项不需要） */
   if (!c->tex_readback) {
      *stage = "out_buf";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_GSH_OUT_BYTES,
                              D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &o->out);
      if (FAILED(hr) || o->out == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      *stage = "readback_buf";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_GSH_OUT_BYTES,
                              D3D12_RESOURCE_FLAG_NONE, &o->rb);
      if (FAILED(hr) || o->rb == NULL)
         return FAILED(hr) ? hr : E_FAIL;
   }

   /* 描述符：三个建视图入口没有返回值，用设备移除状态核对 */
   *stage = "views";
   d12p_gsh_make_views(dev, c, o, o->vcpu, o->vinc);
   hr = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (hr != S_OK)
      return hr;
   *stage = "ok";
   return S_OK;
}

/* ---- 计算用例的执行体 ------------------------------------------------------
 * 执行一个用例并把失败原因写进 why（调用方先把 why 初始化为空串），不写 TEST
 * 行、不清空 why：一个子测试含多个用例时，调用方给每个用例独立的 why，最后
 * 统一判定。d12p_gsh_case 是给单个用例用的包装。 */
static void
d12p_gsh_case_run(unsigned idx, ID3D12Device *dev, const D12P_GSH_CASE *c,
                  char *why, size_t why_sz)
{
   const struct d12p_pso_dxil *sh = d12p_gsh_find(c->shader);
   D12P_GSH_OBJ o;
   ID3D12DescriptorHeap *heaps[2] = { NULL, NULL };
   ID3D12GraphicsCommandList *cl = NULL;
   D12P_CMD_RUN exec;
   const char *stage = "container";
   const char *rs_stage = "serialize";
   HRESULT hr = E_FAIL, shr = S_OK;
   HRESULT close_hr = E_FAIL, read_hr = E_FAIL;
   UINT32 got = 0xffffffffu;
   UINT64 diff = (UINT64)c->nread;

   memset(&o, 0, sizeof(o));
   memset(&exec, 0, sizeof(exec));

   if (!d12p_pso_container_ok(sh)) {
      snprintf(why, why_sz, "shader=%s stage=container hr=0x%08lx object=DXBC field=magic value=none",
               c->shader, (unsigned long)E_FAIL);
      printf("D12P-GSH a%u test=%s shader=%s stage=container hr=0x%08lx\n", idx, c->name, c->shader,
             (unsigned long)E_FAIL);
      return;
   }

   shr = d12p_gsh_case_setup(dev, c, &o, &stage);
   if (FAILED(shr))
      goto done;

   /* 根签名与计算管线状态 */
   hr = d12p_gsh_open_rs(dev, c, &o.rs, &rs_stage);
   if (FAILED(hr) || o.rs == NULL) {
      stage = "root_signature";
      shr = FAILED(hr) ? hr : E_FAIL;
      goto done;
   }
   hr = d12p_pso_open_cs(dev, o.rs, sh, &o.pso);
   if (FAILED(hr) || o.pso == NULL) {
      stage = "pso";
      shr = FAILED(hr) ? hr : E_FAIL;
      goto done;
   }
   hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &o.pass);
   if (FAILED(hr) || o.pass.list == NULL) {
      stage = "pass";
      shr = FAILED(hr) ? hr : E_FAIL;
      goto done;
   }

   printf("D12P-GSH a%u test=%s shader=%s stage=setup hr=0x00000000\n", idx, c->name, c->shader);

   /* 录制：缓冲的转换与回读拷贝是缓冲操作，不是纹理操作 */
   cl = o.pass.list;
   if (!c->tex_readback) {
      d12p_compute_transition(cl, o.out, D3D12_RESOURCE_STATE_COMMON,
                              D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   }
   cl->lpVtbl->SetComputeRootSignature(cl, o.rs);
   cl->lpVtbl->SetPipelineState(cl, o.pso);
   heaps[0] = o.view_heap;
   if (c->nsamp != 0u) {
      heaps[1] = o.samp_heap;
      cl->lpVtbl->SetDescriptorHeaps(cl, 2, heaps);
   } else {
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, heaps);
   }
   for (unsigned i = 0; i < c->nbinds; i++) {
      const D12P_GSH_BIND *b = &c->binds[i];
      UINT64 base = b->heap ? o.sgpu : o.vgpu;
      UINT inc = b->heap ? o.sinc : o.vinc;
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, i,
         d12p_compute_gpu_slot(base, b->slot, inc));
   }
   cl->lpVtbl->Dispatch(cl, c->dx, c->dy, c->dz);
   if (!c->tex_readback) {
      d12p_compute_transition(cl, o.out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, o.rb, 0, o.out, 0, (UINT64)c->nread * 4u);
   }
   close_hr = cl->lpVtbl->Close(cl);
   d12p_cmd_execute_wait(dev, o.pass.queue, cl, &exec);

   if (c->tex_readback)
      read_hr = d12p_gsh_tex_read(dev, o.tex, &o.tdesc, c, &got, &diff);
   else
      read_hr = d12p_compute_read(o.rb, 0, (UINT64)c->nread * 4u, c->want, &got, &diff);

   hr = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf("D12P-GSH a%u test=%s dispatch=%u,%u,%u close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx got=0x%08lx want=0x%08lx diff=%llu removed=0x%08lx\n",
          idx, c->name, c->dx, c->dy, c->dz, (unsigned long)close_hr, (unsigned long)exec.fence_hr,
          (unsigned long)exec.wait, (unsigned long)read_hr, (unsigned long)got,
          (unsigned long)c->want(0), (unsigned long long)diff, (unsigned long)hr);

   if (FAILED(close_hr)) {
      snprintf(why, why_sz, "stage=close hr=0x%08lx object=ID3D12GraphicsCommandList field=Close value=0x%08lx",
               (unsigned long)close_hr, (unsigned long)close_hr);
   } else if (exec.wait != WAIT_OBJECT_0) {
      snprintf(why, why_sz, "stage=wait value=%lu object=fence field=WaitForSingleObject value=timeout",
               (unsigned long)exec.wait);
   } else if (FAILED(read_hr) || diff != 0ull) {
      snprintf(why, why_sz, "stage=read read_hr=0x%08lx diff=%llu object=readback field=first value=0x%08lx",
               (unsigned long)read_hr, (unsigned long long)diff, (unsigned long)got);
   } else if (hr != S_OK) {
      snprintf(why, why_sz, "stage=device field=GetDeviceRemovedReason value=0x%08lx",
               (unsigned long)hr);
   }

done:
   /* 建立阶段失败时 shr 记下第一步失败的对象、字段与取值；运行阶段的失败已在上面
    * 按 close、wait、read、removed 分别写进 why。两者都不写时判定通过。 */
   if (why[0] == '\0' && FAILED(shr))
      snprintf(why, why_sz, "stage=%s rs_stage=%s hr=0x%08lx object=%s field=HRESULT value=0x%08lx",
               stage, rs_stage, (unsigned long)shr, stage, (unsigned long)shr);
   d12p_gsh_release(&o);
}

static void
d12p_gsh_case(unsigned idx, ID3D12Device *dev, const D12P_GSH_CASE *c)
{
   char why[256] = "";

   d12p_gsh_case_run(idx, dev, c, why, sizeof(why));
   d12p_test(c->name, why[0] == '\0', why);
}

/* ---- 六个用例 -------------------------------------------------------------- */

static const D12P_GSH_CASE d12p_gsh_case_load = {
   "cs_tex_load", "cs_tex_load",
   { D12P_GSH_VIEW_SRV, D12P_GSH_VIEW_UAV_RAW }, { 0.0f, 0.0f, 0.0f, 0.0f }, 2, 0, 0,
   { { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 1, 0, 0, 0 },
     { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1, 0, 1, 0 } }, 2,
   DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE, 0, 0, 16,
   d12p_gsh_want_load, 1, 1, 1,
};

static const D12P_GSH_CASE d12p_gsh_case_sample = {
   "cs_tex_sample", "cs_tex_sample",
   { D12P_GSH_VIEW_SRV, D12P_GSH_VIEW_UAV_RAW }, { 0.0f, 0.0f, 0.0f, 0.0f }, 2, 1, 0,
   { { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 1, 0, 0, 0 },
     { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1, 0, 1, 0 },
     { D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 0, 1, 1, 0, 0 } }, 3,
   DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE, 0, 0, 4,
   d12p_gsh_want_sample, 1, 1, 1,
};

static const D12P_GSH_CASE d12p_gsh_case_static = {
   "cs_tex_static", "cs_tex_static",
   { D12P_GSH_VIEW_SRV, D12P_GSH_VIEW_UAV_RAW }, { 0.0f, 0.0f, 0.0f, 0.0f }, 2, 0, 1,
   { { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 1, 0, 0, 0 },
     { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1, 0, 1, 0 } }, 2,
   DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE, 0, 0, 4,
   d12p_gsh_want_sample, 1, 1, 1,
};

static const D12P_GSH_CASE d12p_gsh_case_minlod = {
   "cs_tex_minlod", "cs_tex_minlod",
   { D12P_GSH_VIEW_SRV, D12P_GSH_VIEW_SRV, D12P_GSH_VIEW_UAV_RAW },
   { 1.0f, 0.0f, 0.0f, 0.0f }, 3, 1, 0,
   { { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 2, 0, 0, 0 },
     { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1, 0, 2, 0 },
     { D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 0, 1, 1, 0, 0 } }, 3,
   DXGI_FORMAT_R8G8B8A8_UNORM, D12P_GSH_MIPS, D3D12_RESOURCE_FLAG_NONE, 1, 0, 2,
   d12p_gsh_want_minlod, 1, 1, 1,
};

static const D12P_GSH_CASE d12p_gsh_case_null = {
   "cs_null_desc", "cs_null_desc",
   { D12P_GSH_VIEW_SRV_NULL, D12P_GSH_VIEW_UAV_NULL, D12P_GSH_VIEW_UAV_RAW },
   { 0.0f, 0.0f, 0.0f, 0.0f }, 3, 0, 0,
   { { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 1, 0, 0, 0 },
     { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 2, 0, 1, 0 } }, 2,
   DXGI_FORMAT_UNKNOWN, 0, D3D12_RESOURCE_FLAG_NONE, 0, 0, 2,
   d12p_gsh_want_null, 1, 1, 1,
};

static const D12P_GSH_CASE d12p_gsh_case_uav = {
   "cs_tex_uav", "cs_tex_uav",
   { D12P_GSH_VIEW_UAV_TEX }, { 0.0f, 0.0f, 0.0f, 0.0f }, 1, 0, 0,
   { { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1, 0, 0, 0 } }, 1,
   DXGI_FORMAT_R32_UINT, 1,
   (D3D12_RESOURCE_FLAGS)(D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS |
                          D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS),
   0, 1, 16, d12p_gsh_want_uav, 1, 1, 1,
};

static void d12p_gsh_load(unsigned idx, ID3D12Device *dev)   { d12p_gsh_case(idx, dev, &d12p_gsh_case_load); }
static void d12p_gsh_sample(unsigned idx, ID3D12Device *dev) { d12p_gsh_case(idx, dev, &d12p_gsh_case_sample); }
static void d12p_gsh_static(unsigned idx, ID3D12Device *dev) { d12p_gsh_case(idx, dev, &d12p_gsh_case_static); }
static void d12p_gsh_minlod(unsigned idx, ID3D12Device *dev) { d12p_gsh_case(idx, dev, &d12p_gsh_case_minlod); }
static void d12p_gsh_null(unsigned idx, ID3D12Device *dev)   { d12p_gsh_case(idx, dev, &d12p_gsh_case_null); }
static void d12p_gsh_uav(unsigned idx, ID3D12Device *dev)    { d12p_gsh_case(idx, dev, &d12p_gsh_case_uav); }

/* ---- 管线子测试（只建图形管线状态，不绘制、不建窗口） ---------------------
 * 各项建自己的根签名与图形管线状态，建完即拆；不建渲染目标资源、不建描述符、
 * 不建队列、不提交命令。描述符不建：管线状态与描述符内容无关，资源到绑定的映射
 * 在翻译阶段按根签名做，这一组只核对管线状态能否建成。管线状态的参数用 -gfx 的
 * D12P_GFX_DESC（其余状态取 -gfx 的三份缺省），建立与明细行用 d12p_gfx_rs_line 与
 * d12p_gfx_pso_line，行前缀为 D12P_GSH_TAG。
 */

#define D12P_GSH_TAG "D12P-GSH"

/* 本组管线状态的公共参数：两段着色器、三角拓扑、一个渲染目标（ps 为空时没有）、
 * SampleMask 全开、NodeMask 为 0、采样数 1。调用方再改深度格式、采样数与混合。 */
static void
d12p_gsh_gfx_desc(D12P_GFX_DESC *p, const struct d12p_pso_dxil *vs, const struct d12p_pso_dxil *ps)
{
   static const DXGI_FORMAT rtv[1] = { DXGI_FORMAT_R8G8B8A8_UNORM };

   memset(p, 0, sizeof(*p));
   p->vs = vs;
   p->ps = ps;
   p->sample_mask = 0xFFFFFFFFu;
   p->topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   p->nrt = ps != NULL ? 1u : 0u;
   p->rtv = rtv;
   p->dsv = DXGI_FORMAT_UNKNOWN;
   p->node_mask = 0;
   p->sample_count = 1;
}

/* 两段着色器都在容器表里。缺一份时写哪一份缺，返回 0。 */
static int
d12p_gsh_shaders_ok(const struct d12p_pso_dxil *a, const struct d12p_pso_dxil *b)
{
   return d12p_pso_container_ok(a) && (b == NULL || d12p_pso_container_ok(b));
}

/* 一张单范围描述符表的根参数。 */
static void
d12p_gsh_table_param(D3D12_ROOT_PARAMETER1 *param, D3D12_DESCRIPTOR_RANGE1 *range,
                     D3D12_DESCRIPTOR_RANGE_TYPE type, unsigned reg, unsigned count,
                     D3D12_SHADER_VISIBILITY vis)
{
   memset(range, 0, sizeof(*range));
   range->RangeType = type;
   range->NumDescriptors = count;
   range->BaseShaderRegister = reg;
   range->RegisterSpace = 0;
   range->Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
   range->OffsetInDescriptorsFromTableStart = 0;
   memset(param, 0, sizeof(*param));
   param->ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   param->DescriptorTable.NumDescriptorRanges = 1;
   param->DescriptorTable.pDescriptorRanges = range;
   param->ShaderVisibility = vis;
}

static void
d12p_gsh_static_sampler(D3D12_STATIC_SAMPLER_DESC *ss, unsigned reg, D3D12_SHADER_VISIBILITY vis)
{
   memset(ss, 0, sizeof(*ss));
   ss->Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
   ss->AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   ss->AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   ss->AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   ss->MipLODBias = 0.0f;
   ss->MaxAnisotropy = 0;
   ss->ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
   ss->BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
   ss->MinLOD = 0.0f;
   ss->MaxLOD = D3D12_FLOAT32_MAX;
   ss->ShaderRegister = reg;
   ss->RegisterSpace = 0;
   ss->ShaderVisibility = vis;
}

/* gsh_res：顶点可见与像素可见各一个根 CBV b0，像素段另经描述符表读 t0 的纹理与
 * s0 的采样器、经根签名读静态采样器 s1。四个根参数各一张单范围表，静态采样器是
 * 描述符集第 3 套（与 cs_tex_static 同一套绑定约定）。 */
static void
d12p_gsh_res(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *vs = d12p_gsh_find("gsh_res_vs");
   const struct d12p_pso_dxil *ps = d12p_gsh_find("gsh_res_ps");
   D3D12_DESCRIPTOR_RANGE1 ranges[4];
   D3D12_ROOT_PARAMETER1 params[4];
   D3D12_STATIC_SAMPLER_DESC ss;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   D12P_GFX_DESC p;
   char why[224] = "";

   if (!d12p_gsh_shaders_ok(vs, ps)) {
      printf("D12P-GSH a%u test=gsh_res stage=container hr=0x%08lx\n", idx, (unsigned long)E_FAIL);
      d12p_test("gsh_res", 0, "shader=gsh_res_vs,gsh_res_ps stage=container object=DXBC field=magic "
                              "value=none");
      return;
   }
   memset(&ver, 0, sizeof(ver));
   d12p_gsh_table_param(&params[0], &ranges[0], D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 0, 1,
                        D3D12_SHADER_VISIBILITY_VERTEX);
   d12p_gsh_table_param(&params[1], &ranges[1], D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 1,
                        D3D12_SHADER_VISIBILITY_PIXEL);
   d12p_gsh_table_param(&params[2], &ranges[2], D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 0, 1,
                        D3D12_SHADER_VISIBILITY_PIXEL);
   d12p_gsh_table_param(&params[3], &ranges[3], D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 0, 1,
                        D3D12_SHADER_VISIBILITY_PIXEL);
   d12p_gsh_static_sampler(&ss, 1, D3D12_SHADER_VISIBILITY_PIXEL);
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = 4;
   ver.Desc_1_1.pParameters = params;
   ver.Desc_1_1.NumStaticSamplers = 1;
   ver.Desc_1_1.pStaticSamplers = &ss;
   ver.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   if (d12p_gfx_rs_line(D12P_GSH_TAG, idx, "gsh_res", NULL, dev, &ver, &rs, why, sizeof(why))) {
      d12p_gsh_gfx_desc(&p, vs, ps);
      d12p_gfx_pso_line(D12P_GSH_TAG, idx, "gsh_res", "vs_ps", dev, rs, &p, 0, 0, why, sizeof(why));
      rs->lpVtbl->Release(rs);
   }
   d12p_test("gsh_res", why[0] == '\0', why);
}

/* gsh_ps_static：像素段经根签名里像素可见的静态采样器 s0 采样 t0，结果写进 u1 的原始
 * UAV 缓冲读回比对。每个像素写三个双字（见 hlsl\gsh_ps_static.hlsl）：
 *   第 i 个       纹素中心，期望纹素 i；
 *   第 16 + i 个  纹素内偏右下，点采样期望纹素 i，线性过滤会不同；
 *   第 32 + i 个  坐标加 1.0 落在纹理之外，CLAMP 期望纹素 15，WRAP、MIRROR、BORDER 会不同。
 * 后两段确认像素段用的就是根签名给的这份点采样、CLAMP 的静态采样器，而不只是"有一个
 * 采样器"。 */
#define D12P_GSH_PS_STATIC_N 48u

static UINT32
d12p_gsh_want_ps_static(UINT64 i)
{
   return i < 32u ? d12p_gsh_texel(i % 16u) : d12p_gsh_texel(15u);
}

/* 纹理与输出缓冲照计算用例的做法建（d12p_gsh_case_setup）：t0 在视图堆第 0 格，u1 在第
 * 1 格；没有堆内采样器。根签名单独建，不用这里的 binds。 */
static const D12P_GSH_CASE d12p_gsh_case_ps_static = {
   "gsh_ps_static", "gsh_ps_static",
   { D12P_GSH_VIEW_SRV, D12P_GSH_VIEW_UAV_RAW }, { 0.0f, 0.0f, 0.0f, 0.0f }, 2, 0, 1,
   { { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 0, 0, 0, 0 } }, 0,
   DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE, 0, 0, D12P_GSH_PS_STATIC_N,
   d12p_gsh_want_ps_static, 0, 0, 0,
};

/* 读回 n 个双字：diff 是不符个数，first 是第一处不符的序号（全对时为 0），got 与 want
 * 是该处的实际值与期望值。返回映射调用的结果；映射失败时 diff 为 n。 */
static HRESULT
d12p_gsh_read_first(ID3D12Resource *rb, unsigned n, UINT32 (*want)(UINT64), unsigned *first,
                    UINT32 *got, UINT32 *wantv, UINT64 *diff)
{
   D3D12_RANGE all = { 0, (SIZE_T)n * 4u };
   D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */
   const UINT32 *v;
   void *p = NULL;
   HRESULT hr;

   *first = 0;
   *got = 0xffffffffu;
   *wantv = want(0);
   *diff = n;
   hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   v = (const UINT32 *)p;
   *got = v[0];
   *diff = 0;
   for (unsigned i = 0; i < n; i++) {
      if (v[i] == want(i))
         continue;
      if (*diff == 0) {
         *first = i;
         *got = v[i];
         *wantv = want(i);
      }
      (*diff)++;
   }
   rb->lpVtbl->Unmap(rb, 0, &none);
   return S_OK;
}

/* gsh_ps_static 的渲染目标：4x4 R8G8B8A8_UNORM 提交纹理，建立时状态即为 RENDER_TARGET，
 * 只作光栅化的目标、不读回，因此不需要状态转换；另建一个 RTV 堆与一个 RTV。不用
 * d3d12probe_draw.h 的 d12p_draw_target_create 与 d12p_draw_begin：那一套从 COMMON 建、
 * 绘制前录一次 COMMON 到 RENDER_TARGET 的纹理屏障，本组不录纹理屏障。 */
typedef struct D12P_GSH_RT {
   ID3D12Resource *tex;
   ID3D12DescriptorHeap *rtv_heap;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
} D12P_GSH_RT;

static HRESULT
d12p_gsh_rt_create(ID3D12Device *dev, D12P_GSH_RT *t, const char **stage)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_HEAP_PROPERTIES props;
   HRESULT hr;

   memset(t, 0, sizeof(*t));
   *stage = "rt";
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_GSH_TEX_W, D12P_GSH_TEX_H, 1, 1,
                         DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   hr = dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &desc,
                                             D3D12_RESOURCE_STATE_RENDER_TARGET, NULL, &IID_ID3D12Resource,
                                             (void **)&t->tex);
   if (FAILED(hr) || t->tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "rtv_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &t->rtv_heap);
   if (FAILED(hr) || t->rtv_heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   t->rtv = d12p_tex_desc_slot(t->rtv_heap, 0,
                               dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV));
   dev->lpVtbl->CreateRenderTargetView(dev, t->tex, NULL, t->rtv);
   *stage = "ok";
   return S_OK;
}

static void
d12p_gsh_rt_destroy(D12P_GSH_RT *t)
{
   if (t->rtv_heap != NULL)
      t->rtv_heap->lpVtbl->Release(t->rtv_heap);
   if (t->tex != NULL)
      t->tex->lpVtbl->Release(t->tex);
   memset(t, 0, sizeof(*t));
}

static void
d12p_gsh_ps_static(unsigned idx, ID3D12Device *dev)
{
   const D12P_GSH_CASE *c = &d12p_gsh_case_ps_static;
   const struct d12p_pso_dxil *vs = d12p_gsh_find("ebar_quad_vs");
   const struct d12p_pso_dxil *ps = d12p_gsh_find(c->shader);
   D12P_GSH_OBJ o;
   D12P_GSH_RT t;
   D12P_DRAW_PASS pass;
   D3D12_DESCRIPTOR_RANGE1 ranges[2];
   D3D12_ROOT_PARAMETER1 param;
   D3D12_STATIC_SAMPLER_DESC ss;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_VIEWPORT vp;
   D3D12_RECT sc;
   D12P_CMD_RUN exec;
   ID3D12GraphicsCommandList *cl;
   const char *stage = "container";
   const char *rs_stage = "serialize";
   HRESULT hr = S_OK, close_hr = E_FAIL, read_hr = E_FAIL;
   UINT32 got = 0xffffffffu, wantv = 0;
   UINT64 diff = D12P_GSH_PS_STATIC_N;
   unsigned first = 0;
   char run_why[128] = "";
   char why[256] = "";

   memset(&o, 0, sizeof(o));
   memset(&t, 0, sizeof(t));
   memset(&pass, 0, sizeof(pass));
   memset(&exec, 0, sizeof(exec));

   if (!d12p_gsh_shaders_ok(vs, ps)) {
      printf("D12P-GSH a%u test=gsh_ps_static stage=container hr=0x%08lx\n", idx, (unsigned long)E_FAIL);
      d12p_test("gsh_ps_static", 0, "shader=ebar_quad_vs,gsh_ps_static stage=container object=DXBC "
                                    "field=magic value=none");
      return;
   }

   hr = d12p_gsh_case_setup(dev, c, &o, &stage);
   if (FAILED(hr))
      goto done;

   /* 根签名：一张像素可见的表（t0 的 SRV、u1 的 UAV），一个像素可见的静态点采样器 s0。
    * 顶点段没有输入，不带 ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT。 */
   memset(ranges, 0, sizeof(ranges));
   ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   ranges[0].NumDescriptors = 1;
   ranges[0].BaseShaderRegister = 0;
   ranges[0].OffsetInDescriptorsFromTableStart = 0;
   ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   ranges[1].NumDescriptors = 1;
   ranges[1].BaseShaderRegister = 1;
   ranges[1].OffsetInDescriptorsFromTableStart = 1;
   memset(&param, 0, sizeof(param));
   param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   param.DescriptorTable.NumDescriptorRanges = 2;
   param.DescriptorTable.pDescriptorRanges = ranges;
   param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
   d12p_gsh_static_sampler(&ss, 0, D3D12_SHADER_VISIBILITY_PIXEL);
   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = 1;
   ver.Desc_1_1.pParameters = &param;
   ver.Desc_1_1.NumStaticSamplers = 1;
   ver.Desc_1_1.pStaticSamplers = &ss;
   ver.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   stage = "root_signature";
   hr = d12p_pso_open_rs(dev, &ver, &o.rs, &rs_stage);
   if (FAILED(hr) || o.rs == NULL) {
      hr = FAILED(hr) ? hr : E_FAIL;
      goto done;
   }

   /* 管线状态、渲染目标与直接队列照 -draw 的写法建 */
   stage = "pso";
   hr = d12p_draw_pso_create(dev, o.rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                             D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, NULL, NULL, NULL,
                             DXGI_FORMAT_UNKNOWN, &o.pso);
   if (FAILED(hr) || o.pso == NULL) {
      hr = FAILED(hr) ? hr : E_FAIL;
      goto done;
   }
   hr = d12p_gsh_rt_create(dev, &t, &stage);
   if (FAILED(hr))
      goto done;
   stage = "pass";
   hr = d12p_draw_pass_create(dev, &pass);
   if (FAILED(hr))
      goto done;

   printf("D12P-GSH a%u test=gsh_ps_static shader=ebar_quad_vs,gsh_ps_static stage=setup hr=0x00000000\n", idx);

   /* 录制：渲染目标已在 RENDER_TARGET 状态，只作光栅化的目标，不读回；视口与裁剪框是
    * 整张 4x4，像素坐标与纹素一一对应。输出缓冲的两次转换与回读拷贝是缓冲操作。 */
   cl = pass.list;
   d12p_compute_transition(cl, o.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &t.rtv, FALSE, NULL);
   cl->lpVtbl->SetGraphicsRootSignature(cl, o.rs);
   cl->lpVtbl->SetPipelineState(cl, o.pso);
   memset(&vp, 0, sizeof(vp));
   vp.Width = (float)D12P_GSH_TEX_W;
   vp.Height = (float)D12P_GSH_TEX_H;
   vp.MaxDepth = 1.0f;
   sc.left = 0;
   sc.top = 0;
   sc.right = (LONG)D12P_GSH_TEX_W;
   sc.bottom = (LONG)D12P_GSH_TEX_H;
   cl->lpVtbl->RSSetViewports(cl, 1, &vp);
   cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
   cl->lpVtbl->SetDescriptorHeaps(cl, 1, &o.view_heap);
   cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(o.vgpu, 0, o.vinc));
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
   d12p_compute_transition(cl, o.out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, o.rb, 0, o.out, 0, (UINT64)D12P_GSH_PS_STATIC_N * 4u);
   close_hr = cl->lpVtbl->Close(cl);
   d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
   d12p_cmd_run_why(&exec, run_why, sizeof(run_why));
   read_hr = d12p_gsh_read_first(o.rb, D12P_GSH_PS_STATIC_N, c->want, &first, &got, &wantv, &diff);

   hr = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf("D12P-GSH a%u test=gsh_ps_static draw=%ux%u close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx first=%u got=0x%08lx want=0x%08lx diff=%llu removed=0x%08lx\n",
          idx, D12P_GSH_TEX_W, D12P_GSH_TEX_H, (unsigned long)close_hr, (unsigned long)exec.fence_hr,
          (unsigned long)exec.wait, (unsigned long)read_hr, first, (unsigned long)got, (unsigned long)wantv,
          (unsigned long long)diff, (unsigned long)hr);

   if (FAILED(close_hr)) {
      snprintf(why, sizeof(why), "stage=close object=ID3D12GraphicsCommandList field=Close value=0x%08lx",
               (unsigned long)close_hr);
   } else if (run_why[0] != '\0') {
      snprintf(why, sizeof(why), "stage=execute object=queue %s", run_why);
   } else if (FAILED(read_hr) || diff != 0ull) {
      snprintf(why, sizeof(why), "stage=read read_hr=0x%08lx diff=%llu object=outbuf field=dword[%u] "
               "value=0x%08lx want=0x%08lx", (unsigned long)read_hr, (unsigned long long)diff, first,
               (unsigned long)got, (unsigned long)wantv);
   } else if (hr != S_OK) {
      snprintf(why, sizeof(why), "stage=device field=GetDeviceRemovedReason value=0x%08lx", (unsigned long)hr);
   }
   hr = S_OK;

done:
   /* 建立阶段的失败：hr 是第一步失败的结果，stage 是那一步 */
   if (why[0] == '\0' && FAILED(hr)) {
      printf("D12P-GSH a%u test=gsh_ps_static stage=%s rs_stage=%s hr=0x%08lx\n", idx, stage, rs_stage,
             (unsigned long)hr);
      snprintf(why, sizeof(why), "stage=%s rs_stage=%s object=%s field=HRESULT value=0x%08lx", stage, rs_stage,
               stage, (unsigned long)hr);
   }
   d12p_draw_pass_destroy(&pass);
   d12p_gsh_rt_destroy(&t);
   d12p_gsh_release(&o);
   d12p_test("gsh_ps_static", why[0] == '\0', why);
}

/* gsh_pssv：十一项，每项在一台新设备上运行（d12p_gfx_reject_device），写法同 gsh_reject：
 * 驱动拒绝管线状态时运行时移除设备，前一项的设备移除不能影响后一项。每项在自己的
 * 设备上建一份 1.2 版空根签名（0 个参数）与一份管线状态；双源混合一项另给混合状态。
 * observe 为 1 的三项是观察项：只打印 hr 与设备状态，返回码按适配器比对（期望表见
 * README.md），不判失败；其余各项须建成且设备未移除。stencilref 一项按能力行分两支，
 * 见下面这一项的说明。
 *   sampleindex     读 SV_SampleIndex，单采样渲染目标（SampleDesc.Count=1），须建成。
 *   sampleindex_4x  同一份像素段，4 采样渲染目标。本驱动的图形管线状态现在只收单采样，
 *                   期望驱动拒绝、设备被移除；WARP 建成。多重采样的管线状态做完之后，
 *                   这一项改为须建成。
 *   stencilref      写 SV_StencilRef，深度模板格式 D24_UNORM_S8_UINT。这一项之前另打
 *                   一行 stage=caps：运行时报告的 PSSpecifiedStencilRefSupported 与这个
 *                   格式的两组支持位（d12p_gsh_stencilref_caps）。能力行报告支持
 *                   时（ps_stencil_ref=1，如 WARP）须建成；报告不支持时
 *                   （ps_stencil_ref=0）是观察项：运行时只在驱动报的最高等级不低于 11_1
 *                   时采用 1004 的 ShaderSpecifiedStencilRef，等级为 11_0 的设备上报告
 *                   不支持，并在调用驱动之前以 E_INVALIDARG 拒绝写 SV_StencilRef 的
 *                   管线状态。
 *   stencilref_nods 同一份像素段，不带深度模板格式。观察项：与 stencilref 只差格式。
 *   depth_d24s8     写 SV_Depth 的像素段，深度模板格式 D24_UNORM_S8_UINT。观察项：与
 *                   stencilref 只差像素段。
 * 后两项与 caps 行用来分辨 stencilref 被运行时拒绝时的原因：stencilref_nods 也被拒
 * 说明原因在像素段的 SV_StencilRef，depth_d24s8 也被拒说明原因在深度模板格式。 */
typedef struct D12P_GSH_PSSV_ITEM {
   const char *item;
   const char *shader;
   DXGI_FORMAT dsv;
   unsigned sample_count;
   int dual_source;
   int observe;
} D12P_GSH_PSSV_ITEM;

static const D12P_GSH_PSSV_ITEM d12p_gsh_pssv_items[] = {
   { "depth",          "gsh_ps_depth",       DXGI_FORMAT_D32_FLOAT,         1, 0, 0 },
   { "depth_ge",       "gsh_ps_depth_ge",    DXGI_FORMAT_D32_FLOAT,         1, 0, 0 },
   { "coverage",       "gsh_ps_coverage",    DXGI_FORMAT_UNKNOWN,           1, 0, 0 },
   { "sampleindex",    "gsh_ps_sampleindex", DXGI_FORMAT_UNKNOWN,           1, 0, 0 },
   { "sampleindex_4x", "gsh_ps_sampleindex", DXGI_FORMAT_UNKNOWN,           4, 0, 1 },
   { "stencilref",     "gsh_ps_stencilref",  DXGI_FORMAT_D24_UNORM_S8_UINT, 1, 0, 0 },
   { "stencilref_nods", "gsh_ps_stencilref", DXGI_FORMAT_UNKNOWN,           1, 0, 1 },
   { "depth_d24s8",    "gsh_ps_depth",       DXGI_FORMAT_D24_UNORM_S8_UINT, 1, 0, 1 },
   { "earlydepth",    "gsh_ps_earlydepth",  DXGI_FORMAT_D32_FLOAT,         1, 0, 0 },
   { "discard",        "gsh_ps_discard",     DXGI_FORMAT_UNKNOWN,           1, 0, 0 },
   { "dualsrc",        "gsh_ps_dualsrc",     DXGI_FORMAT_UNKNOWN,           1, 1, 0 },
};

/* stencilref 一项之前的能力行：运行时报告的 PSSpecifiedStencilRefSupported 与
 * D24_UNORM_S8_UINT 的两组格式支持位。运行时由驱动报的最高等级与 1004 的
 * ShaderSpecifiedStencilRef 两项得出 PSSpecifiedStencilRefSupported，等级低于 11_1 时为 0。
 * 返回打印出的 ps_stencil_ref（查询失败时结构保持清零，为 0），stencilref 一项据此决定
 * 须建成还是只观察。 */
static int
d12p_gsh_stencilref_caps(unsigned idx, ID3D12Device *dev)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS opt;
   D3D12_FEATURE_DATA_FORMAT_SUPPORT fmt;
   HRESULT opt_hr, fmt_hr;
   int ps_stencil_ref;

   memset(&opt, 0, sizeof(opt));
   memset(&fmt, 0, sizeof(fmt));
   fmt.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
   opt_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opt, sizeof(opt));
   fmt_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FORMAT_SUPPORT, &fmt, sizeof(fmt));
   ps_stencil_ref = opt.PSSpecifiedStencilRefSupported ? 1 : 0;
   printf("D12P-GSH a%u test=gsh_pssv item=stencilref stage=caps opt_hr=0x%08lx ps_stencil_ref=%d "
          "fmt_hr=0x%08lx format=d24_unorm_s8_uint support1=0x%08x support2=0x%08x\n",
          idx, (unsigned long)opt_hr, ps_stencil_ref, (unsigned long)fmt_hr,
          (unsigned)fmt.Support1, (unsigned)fmt.Support2);
   return ps_stencil_ref;
}

static void
d12p_gsh_pssv(unsigned idx, ID3D12Device *runner_dev)
{
   const struct d12p_pso_dxil *vs = d12p_gsh_find("gsh_vs_pos");
   D3D12_BLEND_DESC blend;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12Device *dev;
   D12P_GFX_DESC p;
   const unsigned n = (unsigned)(sizeof(d12p_gsh_pssv_items) / sizeof(d12p_gsh_pssv_items[0]));
   char prev[64] = "gsh_pssv";
   char why[224] = "";

   (void)runner_dev; /* 运行器交来的设备不用：第一项开始前即换新设备 */
   if (!d12p_pso_container_ok(vs)) {
      printf("D12P-GSH a%u test=gsh_pssv stage=container hr=0x%08lx\n", idx, (unsigned long)E_FAIL);
      d12p_test("gsh_pssv", 0, "shader=gsh_vs_pos stage=container object=DXBC field=magic value=none");
      return;
   }
   /* 双源混合：目标 0 的源因子与目的因子都取第二个输出（SRC1/INV_SRC1）。 */
   d12p_gfx_default_blend(&blend);
   blend.RenderTarget[0].BlendEnable = TRUE;
   blend.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC1_COLOR;
   blend.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC1_COLOR;
   blend.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
   blend.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_SRC1_ALPHA;
   blend.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC1_ALPHA;
   blend.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;

   for (unsigned i = 0; i < n; i++) {
      const D12P_GSH_PSSV_ITEM *it = &d12p_gsh_pssv_items[i];
      const struct d12p_pso_dxil *ps = d12p_gsh_find(it->shader);
      int observe = it->observe;

      if (!d12p_pso_container_ok(ps)) {
         printf("D12P-GSH a%u test=gsh_pssv item=%s stage=container hr=0x%08lx\n", idx, it->item,
                (unsigned long)E_FAIL);
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "item=%s stage=container object=DXBC field=magic value=none",
                     it->item);
         continue;
      }
      dev = d12p_gfx_reject_device(idx, "gsh_pssv", prev, it->item, why, sizeof(why));
      snprintf(prev, sizeof(prev), "gsh_pssv/%s", it->item);
      d12p_pso_fill_empty(&ver);
      /* 运行时报告不支持像素段写模板参考值时，它在调用驱动之前就拒绝这一份，结果与
       * 驱动无关：按观察项只打印 hr 与设备状态。报告支持时（WARP）仍须建成。 */
      if (dev != NULL && strcmp(it->item, "stencilref") == 0 && !d12p_gsh_stencilref_caps(idx, dev))
         observe = 1;
      if (dev != NULL &&
          d12p_gfx_rs_line(D12P_GSH_TAG, idx, "gsh_pssv", it->item, dev, &ver, &rs, why, sizeof(why))) {
         d12p_gsh_gfx_desc(&p, vs, ps);
         p.blend = it->dual_source ? &blend : NULL;
         p.dsv = it->dsv;
         p.sample_count = it->sample_count;
         d12p_gfx_pso_line(D12P_GSH_TAG, idx, "gsh_pssv", it->item, dev, rs, &p, 0, observe, why,
                           sizeof(why));
         rs->lpVtbl->Release(rs);
         rs = NULL;
      }
   }
   d12p_test("gsh_pssv", why[0] == '\0', why);
}

/* gsh_uav 的两项：顶点段写 RWByteAddressBuffer、像素段写 RWTexture2D 各建一份。
 * 写内存的顶点段要内部设备启用 vertexPipelineStoresAndAtomics，
 * 未启用时管线创建回 E_NOTIMPL；片元段写内存照建。两张 UAV 表各按阶段可见。
 * 两项合成一个子测试，先顶点段后像素段，任一项失败即记失败。 */
static int
d12p_gsh_uav_one(unsigned idx, ID3D12Device *dev, const char *item, int vertex,
                 char *why, size_t why_sz)
{
   const struct d12p_pso_dxil *vs = d12p_gsh_find(vertex ? "gsh_vs_uav" : "gsh_vs_pos");
   const struct d12p_pso_dxil *ps = vertex ? NULL : d12p_gsh_find("gsh_ps_uav");
   D3D12_DESCRIPTOR_RANGE1 range;
   D3D12_ROOT_PARAMETER1 param;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   D12P_GFX_DESC p;
   int ok = 0;

   if (!d12p_gsh_shaders_ok(vs, ps)) {
      printf("D12P-GSH a%u test=gsh_uav item=%s stage=container hr=0x%08lx\n", idx, item,
             (unsigned long)E_FAIL);
      if (why[0] == '\0')
         snprintf(why, why_sz, "item=%s stage=container object=DXBC field=magic value=none", item);
      return 0;
   }
   d12p_gsh_table_param(&param, &range, D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1,
                        vertex ? D3D12_SHADER_VISIBILITY_VERTEX : D3D12_SHADER_VISIBILITY_PIXEL);
   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = 1;
   ver.Desc_1_1.pParameters = &param;
   ver.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   if (d12p_gfx_rs_line(D12P_GSH_TAG, idx, "gsh_uav", item, dev, &ver, &rs, why, why_sz)) {
      d12p_gsh_gfx_desc(&p, vs, ps);
      ok = d12p_gfx_pso_line(D12P_GSH_TAG, idx, "gsh_uav", item, dev, rs, &p, 0, 0, why, why_sz);
      rs->lpVtbl->Release(rs);
   }
   return ok;
}

static void
d12p_gsh_uav_stage(unsigned idx, ID3D12Device *dev)
{
   char why[224] = "";

   (void)d12p_gsh_uav_one(idx, dev, "vs_uav", 1, why, sizeof(why));
   (void)d12p_gsh_uav_one(idx, dev, "ps_uav", 0, why, sizeof(why));
   d12p_test("gsh_uav", why[0] == '\0', why);
}

/* gsh_reject 的两项，每项在一台新设备上运行（d12p_gfx_reject_device）：驱动拒绝管线
 * 状态时运行时移除设备，不论驱动回的是 E_INVALIDARG 还是 E_NOTIMPL，前一项的设备移除
 * 不能影响后一项。两项都只核对调用返回、打印 hr 与设备状态，返回码按适配器比对（期望表
 * 见 README.md），不把 WARP 与本驱动上不同的返回码、也不把拒绝之后的设备移除判成失败。
 *   rta_array_index  读 SV_RenderTargetArrayIndex 的像素段（与 -gfx 的 gfx_reject 第二项
 *                    同一份 gfx_rta_ps），空根签名。本驱动在翻译前按输入签名元数据里的
 *                    系统值名拒绝，回 E_NOTIMPL。
 *   visibility       像素段读 b0，根签名只给顶点可见一个根 CBV b0，可见性不符，资源映射
 *                    失败，本驱动回 E_INVALIDARG。 */
static void
d12p_gsh_reject(unsigned idx, ID3D12Device *runner_dev)
{
   const struct d12p_pso_dxil *vs_pos = d12p_gsh_find("gsh_vs_pos");
   const struct d12p_pso_dxil *ps_rta = d12p_gsh_find("gfx_rta_ps");
   const struct d12p_pso_dxil *vs_res = d12p_gsh_find("gsh_res_vs");
   const struct d12p_pso_dxil *ps_vis = d12p_gsh_find("gsh_reject_vis_ps");
   D3D12_ROOT_PARAMETER param;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12Device *dev;
   D12P_GFX_DESC p;
   char why[224] = "";

   (void)runner_dev; /* 运行器交来的设备不用：第一项开始前即换新设备 */
   if (!d12p_gsh_shaders_ok(vs_pos, ps_rta) || !d12p_gsh_shaders_ok(vs_res, ps_vis)) {
      printf("D12P-GSH a%u test=gsh_reject stage=container hr=0x%08lx\n", idx, (unsigned long)E_FAIL);
      d12p_test("gsh_reject", 0, "stage=container object=DXBC field=magic value=none");
      return;
   }

   /* 1. rta_array_index：1.2 版空根签名，一个渲染目标。 */
   dev = d12p_gfx_reject_device(idx, "gsh_reject", "gsh_reject", "rta_array_index", why, sizeof(why));
   d12p_pso_fill_empty(&ver);
   if (dev != NULL &&
       d12p_gfx_rs_line(D12P_GSH_TAG, idx, "gsh_reject", "rta_array_index", dev, &ver, &rs, why, sizeof(why))) {
      d12p_gsh_gfx_desc(&p, vs_pos, ps_rta);
      d12p_gfx_pso_line(D12P_GSH_TAG, idx, "gsh_reject", "rta_array_index", dev, rs, &p, 0, 1, why, sizeof(why));
      rs->lpVtbl->Release(rs);
      rs = NULL;
   }

   /* 2. visibility：1.0 版的根 CBV，可见性只给顶点，像素段读 b0 时没有覆盖它的根参数。 */
   dev = d12p_gfx_reject_device(idx, "gsh_reject", "gsh_reject/rta_array_index", "visibility", why, sizeof(why));
   memset(&param, 0, sizeof(param));
   param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
   param.Descriptor.ShaderRegister = 0;
   param.Descriptor.RegisterSpace = 0;
   param.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = 1;
   ver.Desc_1_0.pParameters = &param;
   ver.Desc_1_0.NumStaticSamplers = 0;
   ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   if (dev != NULL &&
       d12p_gfx_rs_line(D12P_GSH_TAG, idx, "gsh_reject", "visibility", dev, &ver, &rs, why, sizeof(why))) {
      d12p_gsh_gfx_desc(&p, vs_res, ps_vis);
      d12p_gfx_pso_line(D12P_GSH_TAG, idx, "gsh_reject", "visibility", dev, rs, &p, 0, 1, why, sizeof(why));
      rs->lpVtbl->Release(rs);
   }

   d12p_test("gsh_reject", why[0] == '\0', why);
}

/* ---- DXBC 的两项子测试 -----------------------------------------------------
 * gsh_dxbc 只建图形管线状态，不绘制：三段分别覆盖两段都是 DXBC、带插值量的
 * 两段都是 DXBC、DXBC 顶点加 DXIL 像素，三段共用一份 1.2 版空根签名。
 * cs_dxbc 用计算派发与回读核对 fxc 编的两份计算着色器：cs_5_0 往原始 UAV
 * 写递增值，cs_5_1 把资源声明在 space1，根签名的 UAV 表也写 RegisterSpace=1。
 * 两项都不建窗口、不绘制、不出可见画面。 */

typedef struct D12P_GSH_DXBC_ITEM {
   const char *item;
   const char *vs;
   const char *ps;
   int observe;   /* 1：只打印 hr 与 removed，返回码按适配器比对，不判失败 */
} D12P_GSH_DXBC_ITEM;

static const D12P_GSH_DXBC_ITEM d12p_gsh_dxbc_items[] = {
   { "both_dxbc",       "dxbc_vs_5_0", "dxbc_ps_5_0", 0 },
   { "interp",          "dxbc_vs_5_1", "dxbc_ps_5_1", 0 },
   /* 两段字节码形式不同，运行时可能在驱动之前拒绝：电脑上 WARP 回
    * E_INVALIDARG，返回码按适配器比对，与 gsh_reject 同一口径。 */
   { "vs_dxbc_ps_dxil", "dxbc_vs_5_0", "gfx_color_ps", 1 },
};

static void
d12p_gsh_dxbc(unsigned idx, ID3D12Device *dev)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   D12P_GFX_DESC p;
   const unsigned n = (unsigned)(sizeof(d12p_gsh_dxbc_items) / sizeof(d12p_gsh_dxbc_items[0]));
   char why[224] = "";

   d12p_pso_fill_empty(&ver);
   if (!d12p_gfx_rs_line(D12P_GSH_TAG, idx, "gsh_dxbc", NULL, dev, &ver, &rs, why, sizeof(why))) {
      d12p_test("gsh_dxbc", 0, why);
      return;
   }
   for (unsigned i = 0; i < n; i++) {
      const D12P_GSH_DXBC_ITEM *it = &d12p_gsh_dxbc_items[i];
      const struct d12p_pso_dxil *vs = d12p_gsh_find(it->vs);
      const struct d12p_pso_dxil *ps = d12p_gsh_find(it->ps);

      if (!d12p_gsh_shaders_ok(vs, ps)) {
         printf("D12P-GSH a%u test=gsh_dxbc item=%s stage=container hr=0x%08lx\n", idx, it->item,
                (unsigned long)E_FAIL);
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "item=%s stage=container object=DXBC field=magic value=none",
                     it->item);
         continue;
      }
      d12p_gsh_gfx_desc(&p, vs, ps);
      d12p_gfx_pso_line(D12P_GSH_TAG, idx, "gsh_dxbc", it->item, dev, rs, &p, 0, it->observe, why, sizeof(why));
   }
   rs->lpVtbl->Release(rs);
   d12p_test("gsh_dxbc", why[0] == '\0', why);
}

static UINT32 d12p_gsh_dxbc_want50(UINT64 i) { return 0x1000u + (UINT32)i; }
static UINT32 d12p_gsh_dxbc_want51(UINT64 i) { return 0x2000u + (UINT32)i; }

/* 两个用例都不建纹理：只建原始 UAV 输出缓冲与回读缓冲，各派发一次读回四个
 * 双字。根签名只有一张 UAV 表，cs_5_1 一项的表写在资源空间 1。 */
static const D12P_GSH_CASE d12p_gsh_case_dxbc50 = {
   "cs_dxbc", "dxbc_cs_5_0",
   { D12P_GSH_VIEW_UAV_RAW }, { 0.0f, 0.0f, 0.0f, 0.0f }, 1, 0, 0,
   { { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1, 0, 0, 0 } }, 1,
   DXGI_FORMAT_UNKNOWN, 0, D3D12_RESOURCE_FLAG_NONE, 0, 0, 4,
   d12p_gsh_dxbc_want50, 1, 1, 1,
};

static const D12P_GSH_CASE d12p_gsh_case_dxbc51 = {
   "cs_dxbc", "dxbc_cs_5_1",
   { D12P_GSH_VIEW_UAV_RAW }, { 0.0f, 0.0f, 0.0f, 0.0f }, 1, 0, 0,
   { { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1, 0, 0, 1 } }, 1,
   DXGI_FORMAT_UNKNOWN, 0, D3D12_RESOURCE_FLAG_NONE, 0, 0, 4,
   d12p_gsh_dxbc_want51, 1, 1, 1,
};

/* 两个用例各用一份独立的 why，最后按 cs_5_0、cs_5_1 的次序只写第一条原因。 */
static void
d12p_gsh_cs_dxbc(unsigned idx, ID3D12Device *dev)
{
   char why50[256] = "", why51[256] = "", why[288] = "";

   d12p_gsh_case_run(idx, dev, &d12p_gsh_case_dxbc50, why50, sizeof(why50));
   d12p_gsh_case_run(idx, dev, &d12p_gsh_case_dxbc51, why51, sizeof(why51));
   if (why50[0] != '\0')
      snprintf(why, sizeof(why), "item=cs_5_0 %s", why50);
   else if (why51[0] != '\0')
      snprintf(why, sizeof(why), "item=cs_5_1 %s", why51);
   d12p_test("cs_dxbc", why[0] == '\0', why);
}

static const D12P_SUBTEST d12p_gsh_tests[] = {
   { "cs_tex_load", d12p_gsh_load, NULL },
   { "cs_tex_sample", d12p_gsh_sample, NULL },
   { "cs_tex_static", d12p_gsh_static, NULL },
   { "cs_tex_minlod", d12p_gsh_minlod, NULL },
   { "cs_null_desc", d12p_gsh_null, NULL },
   { "cs_tex_uav", d12p_gsh_uav, NULL },
   { "gsh_res", d12p_gsh_res, NULL },
   { "gsh_ps_static", d12p_gsh_ps_static, NULL },
   { "gsh_pssv", d12p_gsh_pssv, NULL },
   { "gsh_uav", d12p_gsh_uav_stage, NULL },
   { "gsh_reject", d12p_gsh_reject, NULL },
   { "gsh_dxbc", d12p_gsh_dxbc, NULL },
   { "cs_dxbc", d12p_gsh_cs_dxbc, NULL },
};
/* 本组的 gate：d12p_gfx_run_group 建出 11_0 设备、核心级判断之后调用。查
 * D3D12_FEATURE_ARCHITECTURE 并打印一行；不是 UMA（或查询失败）时十三个子测试各打一行
 * SKIP 并写 reason=no_uma，返回 0，运行器释放设备、不运行本组。 */
static int
d12p_gsh_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx);

static const D12P_GROUP d12p_gsh_group = {
   d12p_gsh_tests, (unsigned)(sizeof(d12p_gsh_tests) / sizeof(d12p_gsh_tests[0])), d12p_gsh_gate,
};

static int
d12p_gsh_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D3D12_FEATURE_DATA_ARCHITECTURE arch;
   HRESULT ahr;
   int uma;

   (void)ctx;
   memset(&arch, 0, sizeof(arch));
   arch.NodeIndex = 0;
   ahr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ARCHITECTURE, &arch, (UINT)sizeof(arch));
   uma = SUCCEEDED(ahr) && arch.UMA;
   printf("D12P-GSH a%u test=architecture arch_hr=0x%08lx uma=%u\n", idx, (unsigned long)ahr, uma ? 1u : 0u);
   if (!uma)
      d12p_gfx_skip_all(idx, (unsigned long)ahr,
                        "reason=no_uma object=D3D12_FEATURE_ARCHITECTURE field=UMA value=0", &d12p_gsh_group);
   return uma;
}

#endif

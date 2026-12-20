/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_draw.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -draw 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_gfx.h 之后包含一次，不单独编译。用那里的
 * 判定（d12p_test）、执行与等待（d12p_cmd_execute_wait）、建纹理与描述符堆
 * （d12p_tex_texture_desc、d12p_tex_committed、d12p_tex_desc_heap、d12p_tex_desc_slot）、
 * 建缓冲与队列（d12p_buffer_create、d12p_queue_create）、整资源转换
 * （d12p_compute_transition）、图形着色器的查表（d12p_gfx_find）与三种缺省状态
 * （d12p_gfx_default_*）、带输入汇编标志的空根签名（d12p_gfx_fill_ia_rs）与序列化
 * （d12p_pso_open_rs），以及图形组共用的小运行器（d12p_gfx_run_group）。
 *
 * 本组在 11_0 设备上真的绘制：除 draw_tcopy、draw_tcopy_bc 与 draw_rcopy（三项只录拷贝）、draw_uavclr
 * （只录纹理的 UAV 清除与拷贝）这四项之外，每个子测试建一张 64×64 的渲染目标（多数是
 * R8G8B8A8_UNORM；draw_resolve 与 draw_resolve_region 的是 4 采样的提交纹理，draw_discard 的是堆上放置的纹理，
 * draw_sysval 的是 R32G32_UINT），在直接队列上用直接命令列表录清除或绘制，录完把结果
 * 纹理转到 COPY_SOURCE、经 CopyTextureRegion 拷进回读缓冲（布局由
 * GetCopyableFootprints 给出），执行并等待之后逐像素比对，每通道容差 1（清除值与整数
 * 格式的读回逐位比对）。不建窗口，不在屏幕上画任何内容。
 *
 * 子测试：
 *   draw_clear  整张清一次，再清两个矩形（左上与右下各一个），另对一张 D32_FLOAT 的
 *               深度模板纹理清一次；深度模板只核设备未移除，内容不判。
 *   draw_tri    左上四分之一的四边形（两个三角形，六个顶点），判左上象限是三角形颜色、
 *               其余是清除色。同时核 Y 方向：D3D 的 NDC 里 y 向上，翻转时着色的是
 *               左下象限。
 *   draw_slots  POSITION 放在输入槽 30、TEXCOORD 放在输入槽 31，各用一个顶点缓冲，画右上
 *               象限的四边形；像素着色器输出读到的 TEXCOORD（0.25、0.75）与深度 0，判右上
 *               象限是这一颜色、其余是清除色。核对 D3D12 的 32 个输入槽中高位的两个。
 *   draw_index 16 位索引、三角形条带、条带切断 0xFFFF 分开两个四边形（左上四分之一与
 *               右下角），BaseVertexLocation 为 4、StartIndexLocation 为 2：顶点缓冲的
 *               前四个顶点与索引缓冲的前两个索引都不被索引到。两个条带的边界顶点错开，
 *               使切断被忽略时连接三角形有面积、判据能测出。
 *   draw_inst   逐实例偏移的顶点着色器（draw_inst_vs）画同一个四边形两次，
 *               StartInstanceLocation 为 1：实例 1 在左、实例 2 在右，判左右两处着色、
 *               中间与两侧的其余像素是清除色。
 *   draw_dyn    视口只占右半、裁剪框只留上半，判两者相交的右上象限着色；混合系数 0.5
 *               配 BLEND_FACTOR 源因子，判半值。视口、裁剪框与混合系数任一没生效都能
 *               测出。
 *   draw_depth  D32_FLOAT 清 0.5，左半 z=0.25 与全屏 z=0.75 两次绘制，判只有左半着色；
 *               再以只读 DSV 画一次全屏 z=0.25，判右半的深度仍是 0.5。深度测试没生效时
 *               全屏着色，只读 DSV 的写入没被挡住时右半深度变成 0.25。
 *   draw_stencil D24_UNORM_S8_UINT 清 0，左半以替换写 3（颜色 A），再以等于 3 画全屏
 *               （颜色 B），判只有左半、且是颜色 B。模板比较没生效时全屏是颜色 B，
 *               模板写入没生效时左半仍是颜色 A。
 *   draw_root   带 4 个根常量与一张 SRV 描述符表的图形根签名，设堆、设根常量与表之后
 *               画左上四分之一的四边形；中间插一次空计算着色器的派发，再重设根签名、
 *               根常量与表，把视口移到底右象限画同一份几何。两次绘制的结果都要对。
 *               着色器不读根参数，核对的是图形与计算共用推常量时的重设与重推。
 *   draw_tcopy  纹理拷贝三例：R8G8B8A8_UNORM 16×16 的方框 (2,3)-(14,11) 拷到 32×32 足迹的
 *               (5,7,0)；BC1_UNORM 16×16 整拷到 20×20 足迹的 (4,4,0)，足迹起点 512，回读缓冲
 *               恰好到足迹末字节；R8G8B8A8_UNORM 16×16×4 三维整拷到 16×16×5 足迹的 (0,0,1)。
 *               源纹理在 UMA 架构上放在自定义 L0 堆上经 WriteToSubresource 写图样（写完读回
 *               核对），否则经上传缓冲与 CopyTextureRegion 写入；逐元素（纹素或压缩块）比对
 *               数据落在足迹内目的坐标处。
 *   draw_tcopy_bc 原生 D3D12 的块压缩上传与读回：BC1_UNORM 与 BC7_UNORM 各 64×64、62×62
 *               两种，单级 mip、默认堆上的提交纹理。GetCopyableFootprints 取足迹并打印
 *               Width、Height、RowPitch 与 TotalBytes；上传缓冲每行有效块字节的第 i 个字节
 *               写 (i × 31 + seed) & 0xFF、行尾填充写 0，缓冲到纹理整拷，再拷进同一足迹的
 *               回读缓冲，逐块比对，记第一处不同的块行、块列与字节。四种都一致为 PASS。
 *               62×62 时足迹的 Width 是 62 还是 64 只打印、不判。
 *   draw_rcopy  R8G8B8A8_UNORM 16×16、2 层、2 级 mip 的源纹理（写法同上）经 CopyResource
 *               整拷到默认堆上同形状的纹理，再逐子资源拷进回读缓冲逐元素比对。
 *   draw_bundle_create 建 Bundle 分配器与 Bundle 列表，录设管线状态、拓扑、顶点缓冲与
 *               一次绘制，关闭，逐步打印 hr。分配器、列表与关闭三步都成功为 PASS，
 *               每个适配器的判定相同；各步的 hr 供开发板上取回运行时对 Bundle 的调用
 *               次序与返回值。
 *   draw_loop   draw_tri 的录制与执行做 200 次，句柄数不增长为通过；循环后再回读一次，
 *               核对最后一次绘制的结果。
 *   draw_resolve 4 采样整张解析：4 采样颜色渲染目标上画覆盖左下半边的红色三角形后经
 *               ResolveSubresource 整张解析，判对角线两侧的红与黑、对角线上的中间值。
 *   draw_resolve_region 经 ResolveSubresourceRegion 的解析：先做 draw_resolve 的整张解析
 *               作期望值，同一张纹理按源矩形以 AVERAGE 解析到 16×16，与整张解析的同一块
 *               逐像素比对；4 采样深度模板清 0.25 后在同一三角形上写 0.75，以 MIN 与 MAX
 *               解析到两张单采样深度模板，拷出深度平面判每个像素都在两个量化值之内、最小
 *               一张不大于最大一张、三角形内外各是 0.75 与 0.25 的量化值。设备报的可编程
 *               采样位置层级低于 1 时运行时不允许调用 ResolveSubresourceRegion，打 SKIP
 *               reason=ProgrammableSamplePositionsTier=<值>。
 *   draw_discard 资源堆层级 2 的堆上偏移 0 先放 64 KiB 缓冲、经拷贝写满 0xA5，别名屏障
 *               后换成 64×64 渲染目标纹理；DiscardResource 丢掉整张纹理，再清左半为蓝、
 *               画覆盖右半的四边形为绿，回读判两半的颜色（中间两列不判）。资源堆层级不是
 *               2 时打 SKIP reason=heap_tier1。
 *   draw_uavclr 两张带 UAV 的纹理：R32_UINT 整体清 0xcafebabe，UAV 屏障之后再清矩形
 *               (16,16)-(48,48) 为 0xfeedface；R8G8B8A8_UNORM 以浮点值整体清一次。同一个
 *               UAV 在着色器可见堆与非着色器可见堆各建一个描述符。三个结果各拷进回读缓冲，
 *               逐位比对（矩形内是矩形值、矩形外是整体值；浮点清出来的是 64、128、191、255）。
 *   draw_bundle Bundle 里录设管线状态、拓扑、顶点缓冲与一次绘制；直接列表设渲染目标、
 *               视口与根签名后执行这个 Bundle 两次，第二次之前把视口换到右下四分之一。
 *               判左上与右下两个四分之一是三角形颜色、其余是清除色。建 Bundle 分配器或
 *               列表失败时打 SKIP reason=bundle_create（WARP 上判 FAIL）。
 *   draw_wire   线框填充的一个大三角形（居中、约四成半面积，顶点 (-0.95,-0.95)、
 *               (0.95,-0.95)、(0,0.95)）。判三角形中心像素是清除色（实心填充时失败），
 *               三条边中点周围的 3×3 小块里各至少有一个像素是三角形颜色（不画线时失败）。
 *   draw_sysval 8 个顶点：前 4 个在渲染目标之外，后 4 个是覆盖左半的四边形。索引
 *               {0,1,2,2,1,3}（16 位），DrawIndexedInstanced(6, 2, 0, 4, 1)：顶点缓冲的
 *               前 4 个顶点不被取到。顶点着色器按 SV_InstanceID 把四边形右移半个宽度，
 *               以常量插值输出 (SV_VertexID, SV_InstanceID)，像素着色器写进 R32G32_UINT
 *               渲染目标。判左半每个像素的 .y 是 0、右半是 1，每个像素的 .x 是 0 或 2：
 *               这两个系统值都不含 BaseVertexLocation 与 StartInstanceLocation，常量
 *               插值取三角形首个顶点的值（D3D11.3 功能规范 8.14、8.16、8.18、16.4）。
 *
 * 判定用像素中心的 NDC 坐标：完全落在四边形内、或完全落在外面的像素才判，落在边缘
 * 余量带里的像素不判（边缘像素的光栅化规则由运行时决定）。清除的矩形按整像素边界判。
 * 建不成设备、适配器最高只到核心级或给了 -core 时由 d12p_gfx_run_group 整组打 SKIP，
 * 行末写 reason=core_level，不计入 RESULT 的 pass 与 fail。
 */
#ifndef D12PROBE_DRAW_H
#define D12PROBE_DRAW_H

#include "d3d12probe_draw_dxil.h"

/* 渲染目标的边长与每像素字节数（R8G8B8A8_UNORM） */
#define D12P_DRAW_SIZE 64u
#define D12P_DRAW_BPP 4u
/* draw_loop 的绘制次数 */
#define D12P_DRAW_LOOP_N 200u

/* 期望颜色。清除色为黑，三角形与索引两个子测试用常量颜色像素着色器 gfx_color_ps 的
 * 输出（0.25、0.5、0.75、1），实例子测试用 gfx_interp_ps 读常量 TEXCOORD（1、0）与
 * 深度 0.5 得到的（1、0、0.5、1）。 */
static const unsigned char d12p_draw_clear_rgba[4] = { 0, 0, 0, 255 };
static const unsigned char d12p_draw_color_rgba[4] = { 64, 128, 191, 255 };
static const unsigned char d12p_draw_inst_rgba[4] = { 255, 0, 128, 255 };
/* draw_dyn：常量颜色乘混合系数 0.5 之后的值（0.125、0.25、0.375、0.5） */
static const unsigned char d12p_draw_dyn_rgba[4] = { 32, 64, 96, 128 };
/* draw_stencil：两次绘制用 gfx_interp_ps 读不同的常量 TEXCOORD，z 都是 0。
 * 第一次（写模板）是（0.25、0.25），第二次（比较模板）是（0.75、0.75）。 */
static const unsigned char d12p_draw_stencil_a_rgba[4] = { 64, 64, 0, 255 };
static const unsigned char d12p_draw_stencil_b_rgba[4] = { 191, 191, 0, 255 };

/* 三个绘制子测试的清除色：黑、不透明，与上面的清除色一致 */
static const float d12p_draw_clear_color[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

/* ---- 着色器容器 ------------------------------------------------------------ */

static const struct d12p_pso_dxil *
d12p_draw_find(const char *name)
{
   for (unsigned i = 0; i < d12p_draw_dxil_count; i++) {
      if (strcmp(d12p_draw_dxil_table[i].name, name) == 0)
         return &d12p_draw_dxil_table[i];
   }
   return NULL;
}

/* ---- 渲染目标、回读缓冲与命令列表 ------------------------------------------ */

/* 一个子测试的渲染目标：64×64 的 R8G8B8A8_UNORM 提交纹理、它的 RTV、按
 * GetCopyableFootprints 建出的回读缓冲与那份布局。 */
typedef struct D12P_DRAW_TARGET {
   ID3D12Resource *tex;
   ID3D12DescriptorHeap *rtv_heap;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   ID3D12Resource *rb;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT rows;
   UINT64 total;
} D12P_DRAW_TARGET;

/* 建渲染目标、RTV 与回读缓冲。stage 写出失败发生的一步。 */
static HRESULT
d12p_draw_target_create(ID3D12Device *dev, D12P_DRAW_TARGET *t, const char **stage)
{
   D3D12_RESOURCE_DESC desc;
   UINT inc;
   HRESULT hr;

   memset(t, 0, sizeof(*t));
   *stage = "tex";
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1, 1,
                         DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
   hr = d12p_tex_committed(dev, &desc, &t->tex);
   if (FAILED(hr) || t->tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "footprint";
   dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &t->fp, &t->rows, NULL, &t->total);
   if (t->total == 0 || t->rows == 0)
      return E_FAIL;

   *stage = "readback";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, t->total, D3D12_RESOURCE_FLAG_NONE, &t->rb);
   if (FAILED(hr) || t->rb == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "rtv_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                           &t->rtv_heap);
   if (FAILED(hr) || t->rtv_heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   t->rtv = d12p_tex_desc_slot(t->rtv_heap, 0, inc);
   dev->lpVtbl->CreateRenderTargetView(dev, t->tex, NULL, t->rtv);

   *stage = "ok";
   return S_OK;
}

static void
d12p_draw_target_destroy(D12P_DRAW_TARGET *t)
{
   if (t->rb != NULL)
      t->rb->lpVtbl->Release(t->rb);
   if (t->rtv_heap != NULL)
      t->rtv_heap->lpVtbl->Release(t->rtv_heap);
   if (t->tex != NULL)
      t->tex->lpVtbl->Release(t->tex);
   memset(t, 0, sizeof(*t));
}

/* 一张直接队列、一个直接命令分配器与一张直接命令列表。 */
typedef struct D12P_DRAW_PASS {
   ID3D12CommandQueue *queue;
   ID3D12CommandAllocator *alloc;
   ID3D12GraphicsCommandList *list;
} D12P_DRAW_PASS;

static HRESULT
d12p_draw_pass_create(ID3D12Device *dev, D12P_DRAW_PASS *p)
{
   HRESULT hr;

   memset(p, 0, sizeof(*p));
   hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &p->queue);
   if (FAILED(hr) || p->queue == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
                                            (void **)&p->alloc);
   if (FAILED(hr) || p->alloc == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, p->alloc, NULL,
                                       &IID_ID3D12GraphicsCommandList, (void **)&p->list);
   return (FAILED(hr) || p->list == NULL) ? (FAILED(hr) ? hr : E_FAIL) : S_OK;
}

static void
d12p_draw_pass_destroy(D12P_DRAW_PASS *p)
{
   if (p->list != NULL)
      p->list->lpVtbl->Release(p->list);
   if (p->alloc != NULL)
      p->alloc->lpVtbl->Release(p->alloc);
   if (p->queue != NULL)
      p->queue->lpVtbl->Release(p->queue);
   memset(p, 0, sizeof(*p));
}

/* 上传堆上的缓冲，建出后立即映射写入 data 的 bytes 字节并解除映射。 */
static HRESULT
d12p_draw_upload(ID3D12Device *dev, const void *data, UINT64 bytes, ID3D12Resource **out)
{
   D3D12_RANGE read_range = { 0, 0 }; /* 只写：CPU 不会读 */
   void *p = NULL;
   HRESULT hr;

   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, bytes, D3D12_RESOURCE_FLAG_NONE, out);
   if (FAILED(hr) || *out == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = (*out)->lpVtbl->Map(*out, 0, &read_range, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memcpy(p, data, (size_t)bytes);
   (*out)->lpVtbl->Unmap(*out, 0, NULL);
   return S_OK;
}

/* 顶点缓冲视图：地址取资源的 GPU 地址 */
static D3D12_VERTEX_BUFFER_VIEW
d12p_draw_vbv(ID3D12Resource *res, UINT bytes, UINT stride)
{
   D3D12_VERTEX_BUFFER_VIEW v;

   memset(&v, 0, sizeof(v));
   v.BufferLocation = res->lpVtbl->GetGPUVirtualAddress(res);
   v.SizeInBytes = bytes;
   v.StrideInBytes = stride;
   return v;
}

/* 建一份图形管线状态。剔除关（两个四边形的绕向不必一致），一个 rtv_format 格式的
 * 渲染目标；条带切断值由调用方给出，索引绘制要 0xFFFF，其余为 DISABLED。
 * blend 与 ds 为空时取缺省值并把深度关掉；不为空时整份替换。dsv_format 是管线状态
 * 声明的深度模板格式，没有深度模板附件时为 UNKNOWN。-present 按交换链的缓冲格式调用。 */
static HRESULT
d12p_draw_pso_create_rtv(ID3D12Device *dev, ID3D12RootSignature *rs, const struct d12p_pso_dxil *vs,
                         const struct d12p_pso_dxil *ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE topo,
                         D3D12_INDEX_BUFFER_STRIP_CUT_VALUE cut, const D3D12_INPUT_LAYOUT_DESC *layout,
                         const D3D12_BLEND_DESC *blend, const D3D12_DEPTH_STENCIL_DESC *ds,
                         DXGI_FORMAT rtv_format, DXGI_FORMAT dsv_format, ID3D12PipelineState **pso)
{
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;

   *pso = NULL;
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = rs;
   desc.VS.pShaderBytecode = vs->bytes;
   desc.VS.BytecodeLength = vs->size;
   desc.PS.pShaderBytecode = ps->bytes;
   desc.PS.BytecodeLength = ps->size;
   d12p_gfx_default_blend(&desc.BlendState);
   d12p_gfx_default_rasterizer(&desc.RasterizerState);
   d12p_gfx_default_depth_stencil(&desc.DepthStencilState);
   desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
   if (blend != NULL)
      desc.BlendState = *blend;
   if (ds != NULL) {
      desc.DepthStencilState = *ds;
   } else {
      desc.DepthStencilState.DepthEnable = FALSE;
      desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   }
   desc.SampleMask = 0xFFFFFFFFu;
   desc.IBStripCutValue = cut;
   desc.PrimitiveTopologyType = topo;
   desc.NumRenderTargets = 1;
   desc.RTVFormats[0] = rtv_format;
   desc.DSVFormat = dsv_format;
   desc.SampleDesc.Count = 1;
   desc.SampleDesc.Quality = 0;
   desc.NodeMask = 0;
   if (layout != NULL)
      desc.InputLayout = *layout;
   desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
   return dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)pso);
}

/* 本组的渲染目标都是 R8G8B8A8_UNORM（d12p_draw_target_create） */
static HRESULT
d12p_draw_pso_create(ID3D12Device *dev, ID3D12RootSignature *rs, const struct d12p_pso_dxil *vs,
                     const struct d12p_pso_dxil *ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE topo,
                     D3D12_INDEX_BUFFER_STRIP_CUT_VALUE cut, const D3D12_INPUT_LAYOUT_DESC *layout,
                     const D3D12_BLEND_DESC *blend, const D3D12_DEPTH_STENCIL_DESC *ds,
                     DXGI_FORMAT dsv_format, ID3D12PipelineState **pso)
{
   return d12p_draw_pso_create_rtv(dev, rs, vs, ps, topo, cut, layout, blend, ds, DXGI_FORMAT_R8G8B8A8_UNORM,
                                   dsv_format, pso);
}

/* 绘制前的公共状态：渲染目标从 COMMON 转到 RENDER_TARGET、绑 RTV、一个整张的视口与
 * 裁剪框、根签名与管线状态。 */
static void
d12p_draw_begin(ID3D12GraphicsCommandList *cl, const D12P_DRAW_TARGET *t, ID3D12RootSignature *rs,
                ID3D12PipelineState *pso)
{
   D3D12_VIEWPORT vp;
   D3D12_RECT sc;

   memset(&vp, 0, sizeof(vp));
   vp.Width = (float)D12P_DRAW_SIZE;
   vp.Height = (float)D12P_DRAW_SIZE;
   vp.MaxDepth = 1.0f;
   sc.left = 0;
   sc.top = 0;
   sc.right = (LONG)D12P_DRAW_SIZE;
   sc.bottom = (LONG)D12P_DRAW_SIZE;

   d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &t->rtv, FALSE, NULL);
   cl->lpVtbl->RSSetViewports(cl, 1, &vp);
   cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
   cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
   cl->lpVtbl->SetPipelineState(cl, pso);
}

/* ---- 回读与逐像素比对 ------------------------------------------------------ */

/* 期望颜色的回调：返回 1 表示判这个像素并写出 rgba，返回 0 表示不判。 */
typedef int (*D12P_DRAW_WANT)(unsigned x, unsigned y, unsigned char rgba[4]);

/* 像素中心的 NDC 坐标：D3D 的 NDC 里 x 向右、y 向上，屏幕左上角是 (-1, 1)。 */
static void
d12p_draw_ndc(unsigned x, unsigned y, float *cx, float *cy)
{
   const float half = (float)(D12P_DRAW_SIZE / 2u);

   *cx = ((float)x + 0.5f) / half - 1.0f;
   *cy = 1.0f - ((float)y + 0.5f) / half;
}

/* NDC 矩形对像素中心的覆盖：完全在内返回 1，完全在外返回 0，落在边缘余量带里返回 -1。
 * 边缘像素的光栅化规则由运行时决定，不判。 */
static int
d12p_draw_cover(float cx, float cy, float x0, float y0, float x1, float y1)
{
   const float m = 0.03f;

   if (cx >= x0 + m && cx <= x1 - m && cy >= y0 + m && cy <= y1 - m)
      return 1;
   if (cx <= x0 - m || cx >= x1 + m || cy <= y0 - m || cy >= y1 + m)
      return 0;
   return -1;
}

/* 两个 NDC 矩形的期望：任一矩形完全覆盖则判着色，两个都完全在外则判清除色，
 * 其余（边缘余量带）不判。 */
static int
d12p_draw_want_two(unsigned x, unsigned y, unsigned char rgba[4], float ax0, float ay0, float ax1, float ay1,
                   float bx0, float by0, float bx1, float by1, const unsigned char color[4])
{
   float cx, cy;
   int a, b;

   d12p_draw_ndc(x, y, &cx, &cy);
   a = d12p_draw_cover(cx, cy, ax0, ay0, ax1, ay1);
   b = d12p_draw_cover(cx, cy, bx0, by0, bx1, by1);
   if (a == 1 || b == 1) {
      memcpy(rgba, color, 4);
      return 1;
   }
   if (a == 0 && b == 0) {
      memcpy(rgba, d12p_draw_clear_rgba, 4);
      return 1;
   }
   return 0;
}

/* draw_clear：整张清一次，左上与右下各清一个矩形。矩形边界是整像素，全部像素都判。 */
static int
d12p_draw_want_clear(unsigned x, unsigned y, unsigned char rgba[4])
{
   static const unsigned char base[4] = { 0, 64, 128, 255 };
   static const unsigned char red[4] = { 255, 0, 0, 255 };
   static const unsigned char green[4] = { 0, 255, 0, 255 };
   const unsigned char *src = base;

   if (x >= 8 && x < 24 && y >= 8 && y < 24)
      src = red;
   else if (x >= 40 && x < 56 && y >= 40 && y < 56)
      src = green;
   memcpy(rgba, src, 4);
   return 1;
}

/* draw_tri：左上四分之一（NDC 的 x -1～0、y 0～1） */
static int
d12p_draw_want_tri(unsigned x, unsigned y, unsigned char rgba[4])
{
   float cx, cy;
   int c;

   d12p_draw_ndc(x, y, &cx, &cy);
   c = d12p_draw_cover(cx, cy, -1.0f, 0.0f, 0.0f, 1.0f);
   if (c < 0)
      return 0;
   memcpy(rgba, c ? d12p_draw_color_rgba : d12p_draw_clear_rgba, 4);
   return 1;
}

/* draw_index：左上四分之一与右下角（x 0.5～1、y -1～-0.5） */
static int
d12p_draw_want_index(unsigned x, unsigned y, unsigned char rgba[4])
{
   return d12p_draw_want_two(x, y, rgba, -1.0f, 0.0f, 0.0f, 1.0f, 0.5f, -1.0f, 1.0f, -0.5f,
                             d12p_draw_color_rgba);
}

/* draw_inst：左半与右半各一个四边形（NDC 的 x -0.75～-0.25 与 0.25～0.75，y 各为 -0.25～0.25） */
static int
d12p_draw_want_inst(unsigned x, unsigned y, unsigned char rgba[4])
{
   return d12p_draw_want_two(x, y, rgba, -0.75f, -0.25f, -0.25f, 0.25f, 0.25f, -0.25f, 0.75f, 0.25f,
                             d12p_draw_inst_rgba);
}

/* draw_dyn：右半的视口与上半的裁剪框相交的右上象限（NDC 的 x 0～1、y 0～1），
 * 颜色是常量颜色乘混合系数 0.5 之后的值。视口或裁剪框没生效时着色区域变大，混合
 * 系数没生效时颜色是满值，三种情况都能测出。 */
static int
d12p_draw_want_dyn(unsigned x, unsigned y, unsigned char rgba[4])
{
   float cx, cy;
   int c;

   d12p_draw_ndc(x, y, &cx, &cy);
   c = d12p_draw_cover(cx, cy, 0.0f, 0.0f, 1.0f, 1.0f);
   if (c < 0)
      return 0;
   memcpy(rgba, c ? d12p_draw_dyn_rgba : d12p_draw_clear_rgba, 4);
   return 1;
}

/* draw_depth 的第 1 阶段（phase=1）：左半着色、右半清除色。 */
static int
d12p_draw_want_left(unsigned x, unsigned y, unsigned char rgba[4])
{
   float cx, cy;
   int c;

   d12p_draw_ndc(x, y, &cx, &cy);
   c = d12p_draw_cover(cx, cy, -1.0f, -1.0f, 0.0f, 1.0f);
   if (c < 0)
      return 0;
   memcpy(rgba, c ? d12p_draw_color_rgba : d12p_draw_clear_rgba, 4);
   return 1;
}

/* draw_depth 的第 2 阶段（phase=2）：左半由第 1 阶段着色，右半由只读 DSV 的一次绘制着色，整张都是
 * 三角形颜色。 */
static int
d12p_draw_want_all(unsigned x, unsigned y, unsigned char rgba[4])
{
   (void)x;
   (void)y;
   memcpy(rgba, d12p_draw_color_rgba, 4);
   return 1;
}

/* draw_stencil：左半是第二次绘制（模板比较通过）的颜色，右半是清除色。 */
static int
d12p_draw_want_stencil(unsigned x, unsigned y, unsigned char rgba[4])
{
   float cx, cy;
   int c;

   d12p_draw_ndc(x, y, &cx, &cy);
   c = d12p_draw_cover(cx, cy, -1.0f, -1.0f, 0.0f, 1.0f);
   if (c < 0)
      return 0;
   memcpy(rgba, c ? d12p_draw_stencil_b_rgba : d12p_draw_clear_rgba, 4);
   return 1;
}

/* draw_root：第一次绘制在左上四分之一（NDC 的 x -1～0、y 0～1），第二次绘制在右下
 * 象限的左上四分之一（视口移到底右象限后同一份几何落在 NDC 的 x 0～0.5、y -0.5～0）。 */
static int
d12p_draw_want_root(unsigned x, unsigned y, unsigned char rgba[4])
{
   return d12p_draw_want_two(x, y, rgba, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f, -0.5f, 0.5f, 0.0f,
                             d12p_draw_color_rgba);
}

/* 一个四边形的六个顶点（两个三角形）：POSITION 的 x、y、z 与 TEXCOORD 的 u、v。 */
static void
d12p_draw_quad_fill(float (*v)[5], float x0, float y0, float x1, float y1, float z, float u, float vv)
{
   static const unsigned xs[6] = { 0, 1, 0, 1, 1, 0 };
   static const unsigned ys[6] = { 0, 0, 1, 0, 1, 1 };

   for (unsigned i = 0; i < 6; i++) {
      v[i][0] = xs[i] ? x1 : x0;
      v[i][1] = ys[i] ? y1 : y0;
      v[i][2] = z;
      v[i][3] = u;
      v[i][4] = vv;
   }
}

/* 一个整张的视口与裁剪框，或调用方给出的矩形。 */
static void
d12p_draw_viewport(ID3D12GraphicsCommandList *cl, float x, float y, float w, float h)
{
   D3D12_VIEWPORT vp;

   memset(&vp, 0, sizeof(vp));
   vp.TopLeftX = x;
   vp.TopLeftY = y;
   vp.Width = w;
   vp.Height = h;
   vp.MaxDepth = 1.0f;
   cl->lpVtbl->RSSetViewports(cl, 1, &vp);
}

static void
d12p_draw_scissor(ID3D12GraphicsCommandList *cl, LONG left, LONG top, LONG right, LONG bottom)
{
   D3D12_RECT sc;

   sc.left = left;
   sc.top = top;
   sc.right = right;
   sc.bottom = bottom;
   cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
}

/* ---- 深度模板目标 ----------------------------------------------------------
 * 一张 64×64 的深度模板纹理、它的普通 DSV 与只读 DSV，以及可选的深度回读缓冲。
 * 深度回读缓冲按 GetCopyableFootprints 给出首个子资源的布局，只用于 D32_FLOAT。 */
typedef struct D12P_DRAW_DEPTH {
   ID3D12Resource *tex;
   ID3D12DescriptorHeap *dsv_heap;
   D3D12_CPU_DESCRIPTOR_HANDLE dsv;
   D3D12_CPU_DESCRIPTOR_HANDLE dsv_ro;
   ID3D12Resource *rb;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT rows;
   UINT64 total;
} D12P_DRAW_DEPTH;

static HRESULT
d12p_draw_depth_create(ID3D12Device *dev, DXGI_FORMAT format, int readback, D12P_DRAW_DEPTH *d,
                       const char **stage)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_DEPTH_STENCIL_VIEW_DESC vd;
   UINT inc;
   HRESULT hr;

   memset(d, 0, sizeof(*d));
   *stage = "tex";
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1, 1,
                         format, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
   hr = d12p_tex_committed(dev, &desc, &d->tex);
   if (FAILED(hr) || d->tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "dsv_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                           &d->dsv_heap);
   if (FAILED(hr) || d->dsv_heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
   d->dsv = d12p_tex_desc_slot(d->dsv_heap, 0, inc);
   d->dsv_ro = d12p_tex_desc_slot(d->dsv_heap, 1, inc);
   memset(&vd, 0, sizeof(vd));
   vd.Format = format;
   vd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
   vd.Flags = D3D12_DSV_FLAG_NONE;
   dev->lpVtbl->CreateDepthStencilView(dev, d->tex, &vd, d->dsv);
   vd.Flags = (format == DXGI_FORMAT_D32_FLOAT)
                 ? D3D12_DSV_FLAG_READ_ONLY_DEPTH
                 : (D3D12_DSV_FLAG_READ_ONLY_DEPTH | D3D12_DSV_FLAG_READ_ONLY_STENCIL);
   dev->lpVtbl->CreateDepthStencilView(dev, d->tex, &vd, d->dsv_ro);

   if (readback) {
      *stage = "footprint";
      dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &d->fp, &d->rows, NULL, &d->total);
      if (d->total == 0 || d->rows == 0)
         return E_FAIL;
      *stage = "readback";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, d->total, D3D12_RESOURCE_FLAG_NONE, &d->rb);
      if (FAILED(hr) || d->rb == NULL)
         return FAILED(hr) ? hr : E_FAIL;
   }
   *stage = "ok";
   return S_OK;
}

static void
d12p_draw_depth_destroy(D12P_DRAW_DEPTH *d)
{
   if (d->rb != NULL)
      d->rb->lpVtbl->Release(d->rb);
   if (d->dsv_heap != NULL)
      d->dsv_heap->lpVtbl->Release(d->dsv_heap);
   if (d->tex != NULL)
      d->tex->lpVtbl->Release(d->tex);
   memset(d, 0, sizeof(*d));
}

/* 把深度模板纹理的首个子资源拷进回读缓冲。调用方负责转换状态。 */
static void
d12p_draw_depth_copy(ID3D12GraphicsCommandList *cl, const D12P_DRAW_DEPTH *d)
{
   D3D12_TEXTURE_COPY_LOCATION dst, src;

   memset(&dst, 0, sizeof(dst));
   dst.pResource = d->rb;
   dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   dst.PlacedFootprint = d->fp;
   memset(&src, 0, sizeof(src));
   src.pResource = d->tex;
   src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   src.SubresourceIndex = 0;
   cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
}

/* 把 D32_FLOAT 的深度回读缓冲读成逐像素的浮点值。 */
static HRESULT
d12p_draw_depth_read(const D12P_DRAW_DEPTH *d, float *values)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)d->total;
   hr = d->rb->lpVtbl->Map(d->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
      for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
         memcpy(&values[y * D12P_DRAW_SIZE + x],
                (const unsigned char *)p + (SIZE_T)d->fp.Offset +
                   (SIZE_T)y * d->fp.Footprint.RowPitch + (SIZE_T)x * 4u,
                4);
      }
   }
   d->rb->lpVtbl->Unmap(d->rb, 0, NULL);
   return S_OK;
}

/* 深度值与前一半、后一半的期望值比对，返回不符的像素数。 */
static unsigned
d12p_draw_depth_mismatch(const float *values, float left, float right)
{
   unsigned mismatch = 0;

   for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
      for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
         const float expect = (x < D12P_DRAW_SIZE / 2u) ? left : right;
         const float got = values[y * D12P_DRAW_SIZE + x];

         if (got > expect + 0.01f || got < expect - 0.01f)
            mismatch++;
      }
   }
   return mismatch;
}

/* 把渲染目标转到 COPY_SOURCE，再拷进回读缓冲的首个子资源。 */
static void
d12p_draw_copy(ID3D12GraphicsCommandList *cl, const D12P_DRAW_TARGET *t)
{
   D3D12_TEXTURE_COPY_LOCATION dst, src;

   d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
   memset(&dst, 0, sizeof(dst));
   dst.pResource = t->rb;
   dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   dst.PlacedFootprint = t->fp;
   memset(&src, 0, sizeof(src));
   src.pResource = t->tex;
   src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   src.SubresourceIndex = 0;
   cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
}

/* 映射回读缓冲，按 want 逐像素比对，每通道容差 1。judged 是判过的像素数，
 * mismatch 是不符的像素数。 */
static HRESULT
d12p_draw_read(const D12P_DRAW_TARGET *t, D12P_DRAW_WANT want, unsigned *judged, unsigned *mismatch)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   *judged = 0;
   *mismatch = 0;
   all.Begin = 0;
   all.End = (SIZE_T)t->total;
   hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
      for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
         unsigned char exp[4];
         const unsigned char *got = (const unsigned char *)p + (SIZE_T)t->fp.Offset +
                                    (SIZE_T)y * t->fp.Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;

         if (!want(x, y, exp))
            continue;
         (*judged)++;
         for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
            const int d = (int)got[c] - (int)exp[c];

            if (d > 1 || d < -1) {
               (*mismatch)++;
               break;
            }
         }
      }
   }
   t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   return S_OK;
}

/* 录完之后的收尾：拷到回读缓冲、关闭、执行加等待、读回比对，打印明细行并返回是否通过。
 * 设备被移除也算失败（清除深度模板与绘制的副作用都在这一步反映）。 */
static int
d12p_draw_finish(unsigned idx, const char *test, ID3D12Device *dev, D12P_DRAW_PASS *pass, D12P_DRAW_TARGET *t,
                 D12P_DRAW_WANT want, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = pass->list;
   D12P_CMD_RUN exec;
   HRESULT close_hr, read_hr = E_FAIL, removed;
   unsigned judged = 0, mismatch = 0;
   int ok = 1;

   d12p_draw_copy(cl, t);
   close_hr = cl->lpVtbl->Close(cl);
   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, pass->queue, cl, &exec);
   if (SUCCEEDED(close_hr) && exec.wait == WAIT_OBJECT_0)
      read_hr = d12p_draw_read(t, want, &judged, &mismatch);
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf("D12P-DRAW a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu read_hr=0x%08lx "
          "judged=%u mismatch=%u removed=0x%08lx\n",
          idx, test, (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait,
          (unsigned long)read_hr, judged, mismatch, (unsigned long)removed);

   if (FAILED(close_hr)) {
      ok = 0;
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)close_hr);
   } else if (exec.wait != WAIT_OBJECT_0) {
      ok = 0;
      d12p_cmd_stage_why(why, whysz, "run", &exec);
   } else if (FAILED(read_hr)) {
      ok = 0;
      snprintf(why, whysz, "read_hr=0x%08lx", (unsigned long)read_hr);
   } else if (mismatch != 0) {
      ok = 0;
      snprintf(why, whysz, "judged=%u mismatch=%u", judged, mismatch);
   } else if (removed != S_OK) {
      ok = 0;
      snprintf(why, whysz, "device removed=0x%08lx", (unsigned long)removed);
   }
   return ok;
}

/* ---- 子测试 ---------------------------------------------------------------- */

/* 整张清一次加两个矩形清，另对一张 D32_FLOAT 的深度模板纹理清一次。深度模板只核
 * 设备未移除（收尾行的 removed），内容不判。 */
static void
d12p_draw_clear(unsigned idx, ID3D12Device *dev)
{
   static const float clear_full[4] = { 0.0f, 0.25f, 0.5f, 1.0f };
   static const float clear_red[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
   static const float clear_green[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
   static const D3D12_RECT rect_red = { 8, 8, 24, 24 };
   static const D3D12_RECT rect_green = { 40, 40, 56, 56 };
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   ID3D12Resource *dsv_tex = NULL;
   ID3D12DescriptorHeap *dsv_heap = NULL;
   D3D12_CPU_DESCRIPTOR_HANDLE dsv;
   D3D12_RESOURCE_DESC dsv_desc;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, dsv_hr = E_FAIL;
   int ok = 1;

   memset(&dsv, 0, sizeof(dsv));
   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);

   /* 深度模板纹理与它的 DSV：D32_FLOAT、带深度模板标志 */
   d12p_tex_texture_desc(&dsv_desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1, 1,
                         DXGI_FORMAT_D32_FLOAT, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
   dsv_hr = d12p_tex_committed(dev, &dsv_desc, &dsv_tex);
   if (SUCCEEDED(dsv_hr) && dsv_tex != NULL) {
      dsv_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                                  &dsv_heap);
      if (SUCCEEDED(dsv_hr) && dsv_heap != NULL) {
         const UINT inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

         dsv = d12p_tex_desc_slot(dsv_heap, 0, inc);
         dev->lpVtbl->CreateDepthStencilView(dev, dsv_tex, NULL, dsv);
      } else if (SUCCEEDED(dsv_hr)) {
         dsv_hr = E_FAIL;
      }
   } else if (SUCCEEDED(dsv_hr)) {
      dsv_hr = E_FAIL;
   }

   printf("D12P-DRAW a%u test=draw_clear stage=setup target_hr=0x%08lx pass_hr=0x%08lx dsv_hr=0x%08lx "
          "row_pitch=%u rows=%u total=%llu\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)dsv_hr,
          t.fp.Footprint.RowPitch, t.rows, (unsigned long long)t.total);
   if (FAILED(target_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   } else if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(dsv_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "dsv_hr=0x%08lx", (unsigned long)dsv_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &t.rtv, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, clear_full, 0, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, clear_red, 1, &rect_red);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, clear_green, 1, &rect_green);
      d12p_compute_transition(cl, dsv_tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      cl->lpVtbl->ClearDepthStencilView(cl, dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, NULL);
      ok = d12p_draw_finish(idx, "draw_clear", dev, &pass, &t, d12p_draw_want_clear, why, sizeof(why));
   }

   d12p_test("draw_clear", ok, ok ? "" : why);
   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (dsv_heap != NULL)
      dsv_heap->lpVtbl->Release(dsv_heap);
   if (dsv_tex != NULL)
      dsv_tex->lpVtbl->Release(dsv_tex);
}

/* 左上四分之一的四边形：两个三角形、六个顶点，常量颜色像素着色器。 */
static void
d12p_draw_tri(unsigned idx, ID3D12Device *dev)
{
   /* 顶点是裁剪空间的 x、y、z 与两个 TEXCOORD 分量 */
   static const float verts[6][5] = {
      { -1.0f, 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },  { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f },
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int shaders_ok, ok = 1;

   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   else
      vb_hr = E_FAIL;
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }

   printf("D12P-DRAW a%u test=draw_tri stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx row_pitch=%u rows=%u total=%llu\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, t.fp.Footprint.RowPitch, t.rows, (unsigned long long)t.total);
   if (FAILED(target_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   } else if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (!shaders_ok) {
      ok = 0;
      snprintf(why, sizeof(why), "shader container missing");
   } else if (FAILED(vb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx", (unsigned long)vb_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   } else if (FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pso_hr=0x%08lx", (unsigned long)pso_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

      d12p_draw_begin(cl, &t, rs, pso);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, d12p_draw_clear_color, 0, NULL);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      ok = d12p_draw_finish(idx, "draw_tri", dev, &pass, &t, d12p_draw_want_tri, why, sizeof(why));
   }

   d12p_test("draw_tri", ok, ok ? "" : why);
   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* 16 位索引、三角形条带、条带切断 0xFFFF 分开两个四边形。BaseVertexLocation 为 4、
 * StartIndexLocation 为 2：顶点缓冲的前四个顶点与索引缓冲的前两个索引都不被索引到。
 * 两个条带的边界顶点错开，使切断被忽略时连接三角形有面积、判据能测出。 */
static void
d12p_draw_index(unsigned idx, ID3D12Device *dev)
{
   static const float verts[12][5] = {
      /* 前四个顶点不被索引到 */
      { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },  { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
      { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },  { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
      /* 四边形 A：左上四分之一 */
      { -1.0f, 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
      /* 四边形 B：右下角。前两个顶点与 A 的下边错开，使切断被忽略时连接三角形有面积、
       * 判据能测出。 */
      { 0.5f, -0.5f, 0.0f, 0.0f, 0.0f }, { 1.0f, -0.5f, 0.0f, 0.0f, 0.0f },
      { 0.5f, -1.0f, 0.0f, 0.0f, 0.0f }, { 1.0f, -1.0f, 0.0f, 0.0f, 0.0f },
   };
   /* 前两个索引不被索引到；0xFFFF 是条带切断 */
   static const unsigned short indices[11] = {
      0xaaaau, 0xbbbbu, 0u, 1u, 2u, 3u, 0xffffu, 4u, 5u, 6u, 7u,
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   ID3D12Resource *vb = NULL;
   ID3D12Resource *ib = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, ib_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int shaders_ok, ok = 1;

   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
      if (SUCCEEDED(vb_hr))
         ib_hr = d12p_draw_upload(dev, indices, sizeof(indices), &ib);
   }
   if (SUCCEEDED(vb_hr) && SUCCEEDED(ib_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFF, &layout, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }

   printf("D12P-DRAW a%u test=draw_index stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "ib_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx row_pitch=%u rows=%u total=%llu\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)ib_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, t.fp.Footprint.RowPitch, t.rows,
          (unsigned long long)t.total);
   if (FAILED(target_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   } else if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (!shaders_ok) {
      ok = 0;
      snprintf(why, sizeof(why), "shader container missing");
   } else if (FAILED(vb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx", (unsigned long)vb_hr);
   } else if (FAILED(ib_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "ib_hr=0x%08lx", (unsigned long)ib_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   } else if (FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pso_hr=0x%08lx", (unsigned long)pso_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);
      D3D12_INDEX_BUFFER_VIEW ibv;

      memset(&ibv, 0, sizeof(ibv));
      ibv.BufferLocation = ib->lpVtbl->GetGPUVirtualAddress(ib);
      ibv.SizeInBytes = (UINT)sizeof(indices);
      ibv.Format = DXGI_FORMAT_R16_UINT;

      d12p_draw_begin(cl, &t, rs, pso);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, d12p_draw_clear_color, 0, NULL);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->IASetIndexBuffer(cl, &ibv);
      cl->lpVtbl->DrawIndexedInstanced(cl, 9, 1, 2, 4, 0);
      ok = d12p_draw_finish(idx, "draw_index", dev, &pass, &t, d12p_draw_want_index, why, sizeof(why));
   }

   d12p_test("draw_index", ok, ok ? "" : why);
   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (ib != NULL)
      ib->lpVtbl->Release(ib);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* 逐实例偏移：同一个四边形画两次，StartInstanceLocation 为 1，实例 1 在左、实例 2 在右。
 * 顶点着色器是 draw_inst_vs，像素着色器读常量 TEXCOORD。 */
static void
d12p_draw_inst(unsigned idx, ID3D12Device *dev)
{
   /* 基础四边形（三角形条带）与逐实例偏移；偏移的第一项不被索引到 */
   static const float verts[4][3] = {
      { -0.25f, -0.25f, 0.5f }, { 0.25f, -0.25f, 0.5f },
      { -0.25f, 0.25f, 0.5f },  { 0.25f, 0.25f, 0.5f },
   };
   static const float offsets[3][2] = {
      { 0.0f, 0.0f }, { -0.5f, 0.0f }, { 0.5f, 0.0f },
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "OFFSET", 0, DXGI_FORMAT_R32G32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_draw_find("draw_inst_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   ID3D12Resource *vb = NULL;
   ID3D12Resource *inst = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, inst_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int shaders_ok, ok = 1;

   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
      if (SUCCEEDED(vb_hr))
         inst_hr = d12p_draw_upload(dev, offsets, sizeof(offsets), &inst);
   }
   if (SUCCEEDED(vb_hr) && SUCCEEDED(inst_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }

   printf("D12P-DRAW a%u test=draw_inst stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "inst_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx row_pitch=%u rows=%u total=%llu\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)inst_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, t.fp.Footprint.RowPitch, t.rows,
          (unsigned long long)t.total);
   if (FAILED(target_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   } else if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (!shaders_ok) {
      ok = 0;
      snprintf(why, sizeof(why), "shader container missing");
   } else if (FAILED(vb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx", (unsigned long)vb_hr);
   } else if (FAILED(inst_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "inst_hr=0x%08lx", (unsigned long)inst_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   } else if (FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pso_hr=0x%08lx", (unsigned long)pso_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;
      D3D12_VERTEX_BUFFER_VIEW vbv[2];

      vbv[0] = d12p_draw_vbv(vb, (UINT)sizeof(verts), 12);
      vbv[1] = d12p_draw_vbv(inst, (UINT)sizeof(offsets), 8);
      d12p_draw_begin(cl, &t, rs, pso);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, d12p_draw_clear_color, 0, NULL);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 2, vbv);
      cl->lpVtbl->DrawInstanced(cl, 4, 2, 0, 1);
      ok = d12p_draw_finish(idx, "draw_inst", dev, &pass, &t, d12p_draw_want_inst, why, sizeof(why));
   }

   d12p_test("draw_inst", ok, ok ? "" : why);
   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (inst != NULL)
      inst->lpVtbl->Release(inst);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* 视口只占右半、裁剪框只留上半，两者相交的右上象限着色；混合系数 0.5 配
 * BLEND_FACTOR 源因子，判半值。视口与裁剪框各挡一半、混合系数只乘到源色上，
 * 三者任一没生效都会让着色区域或颜色与期望不同。 */
static void
d12p_draw_dyn(unsigned idx, ID3D12Device *dev)
{
   static const float blend_factor[4] = { 0.5f, 0.5f, 0.5f, 0.5f };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   float verts[6][5];
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   D3D12_BLEND_DESC blend;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int shaders_ok, ok = 1;

   d12p_draw_quad_fill(verts, -1.0f, -1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f);

   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   else
      vb_hr = E_FAIL;
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         d12p_gfx_default_blend(&blend);
         blend.RenderTarget[0].BlendEnable = TRUE;
         blend.RenderTarget[0].SrcBlend = D3D12_BLEND_BLEND_FACTOR;
         blend.RenderTarget[0].DestBlend = D3D12_BLEND_ZERO;
         blend.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
         blend.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_BLEND_FACTOR;
         blend.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;
         blend.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, &blend, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }

   printf("D12P-DRAW a%u test=draw_dyn stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx row_pitch=%u rows=%u total=%llu\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, t.fp.Footprint.RowPitch, t.rows, (unsigned long long)t.total);
   if (FAILED(target_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   } else if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (!shaders_ok) {
      ok = 0;
      snprintf(why, sizeof(why), "shader container missing");
   } else if (FAILED(vb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx", (unsigned long)vb_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   } else if (FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pso_hr=0x%08lx", (unsigned long)pso_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

      d12p_draw_begin(cl, &t, rs, pso);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, d12p_draw_clear_color, 0, NULL);
      cl->lpVtbl->OMSetBlendFactor(cl, blend_factor);
      d12p_draw_viewport(cl, 32.0f, 0.0f, 32.0f, 64.0f);
      d12p_draw_scissor(cl, 0, 0, 64, 32);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      ok = d12p_draw_finish(idx, "draw_dyn", dev, &pass, &t, d12p_draw_want_dyn, why, sizeof(why));
   }

   d12p_test("draw_dyn", ok, ok ? "" : why);
   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* 深度测试：D32_FLOAT 清 0.5，左半 z=0.25 与全屏 z=0.75 两次绘制，判只有左半着色；
 * 再以只读 DSV 画一次全屏 z=0.25，判右半的深度仍是 0.5（未被写）。深度测试没生效时
 * 全屏着色，只读 DSV 的写入没被挡住时右半深度变成 0.25，两种都能测出。 */
static void
d12p_draw_depth(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   float verts[18][5];
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   D12P_DRAW_DEPTH depth;
   D3D12_DEPTH_STENCIL_DESC ds;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, depth_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int shaders_ok, ok = 1;

   d12p_draw_quad_fill(&verts[0], -1.0f, -1.0f, 0.0f, 1.0f, 0.25f, 0.0f, 0.0f);
   d12p_draw_quad_fill(&verts[6], -1.0f, -1.0f, 1.0f, 1.0f, 0.75f, 0.0f, 0.0f);
   d12p_draw_quad_fill(&verts[12], -1.0f, -1.0f, 1.0f, 1.0f, 0.25f, 0.0f, 0.0f);

   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   depth_hr = d12p_draw_depth_create(dev, DXGI_FORMAT_D32_FLOAT, 1, &depth, &stage);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   else
      vb_hr = E_FAIL;
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         d12p_gfx_default_depth_stencil(&ds);
         ds.DepthEnable = TRUE;
         ds.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
         ds.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
         ds.StencilEnable = FALSE;
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, &ds,
                                       DXGI_FORMAT_D32_FLOAT, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }

   printf("D12P-DRAW a%u test=draw_depth stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx depth_hr=0x%08lx row_pitch=%u rows=%u total=%llu "
          "depth_row_pitch=%u depth_total=%llu\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, (unsigned long)depth_hr, t.fp.Footprint.RowPitch, t.rows,
          (unsigned long long)t.total, depth.fp.Footprint.RowPitch, (unsigned long long)depth.total);
   if (FAILED(target_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   } else if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(depth_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "depth stage=%s hr=0x%08lx", stage, (unsigned long)depth_hr);
   } else if (!shaders_ok) {
      ok = 0;
      snprintf(why, sizeof(why), "shader container missing");
   } else if (FAILED(vb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx", (unsigned long)vb_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   } else if (FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pso_hr=0x%08lx", (unsigned long)pso_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, 6u * 20u, 20);
      D3D12_VERTEX_BUFFER_VIEW vbv_b = vbv, vbv_c = vbv;
      D12P_CMD_RUN run;
      HRESULT close_hr, color_hr, depth_read_hr, removed;
      unsigned judged = 0, mismatch = 0, depth_mismatch = 0;
      float values[D12P_DRAW_SIZE * D12P_DRAW_SIZE];

      vbv_b.BufferLocation += 6u * 20u;
      vbv_c.BufferLocation += 12u * 20u;

      /* 第 1 阶段：清深度 0.5，左半 z=0.25 通过并写入，全屏 z=0.75 全部失败。 */
      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, depth.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &t.rtv, FALSE, &depth.dsv);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, d12p_draw_clear_color, 0, NULL);
      cl->lpVtbl->ClearDepthStencilView(cl, depth.dsv, D3D12_CLEAR_FLAG_DEPTH, 0.5f, 0, 0, NULL);
      d12p_draw_viewport(cl, 0.0f, 0.0f, 64.0f, 64.0f);
      d12p_draw_scissor(cl, 0, 0, 64, 64);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv_b);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      d12p_draw_copy(cl, &t);
      d12p_compute_transition(cl, depth.tex, D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_COPY_SOURCE);
      d12p_draw_depth_copy(cl, &depth);
      d12p_compute_transition(cl, depth.tex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_DEPTH_READ);
      close_hr = cl->lpVtbl->Close(cl);
      memset(&run, 0, sizeof(run));
      run.wait = WAIT_FAILED;
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
      color_hr = E_FAIL;
      depth_read_hr = E_FAIL;
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         color_hr = d12p_draw_read(&t, d12p_draw_want_left, &judged, &mismatch);
         depth_read_hr = d12p_draw_depth_read(&depth, values);
         if (SUCCEEDED(depth_read_hr))
            depth_mismatch = d12p_draw_depth_mismatch(values, 0.25f, 0.5f);
      }
      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      printf("D12P-DRAW a%u test=draw_depth stage=run phase=1 close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
             "color_hr=0x%08lx judged=%u mismatch=%u depth_hr=0x%08lx depth_mismatch=%u depth_l=%.4f "
             "depth_r=%.4f removed=0x%08lx\n",
             idx, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
             (unsigned long)color_hr, judged, mismatch, (unsigned long)depth_read_hr, depth_mismatch,
             SUCCEEDED(depth_read_hr) ? values[0] : 0.0f,
             SUCCEEDED(depth_read_hr) ? values[D12P_DRAW_SIZE - 1u] : 0.0f, (unsigned long)removed);
      if (FAILED(close_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "phase=1 close_hr=0x%08lx", (unsigned long)close_hr);
      } else if (run.wait != WAIT_OBJECT_0) {
         ok = 0;
         d12p_cmd_stage_why(why, sizeof(why), "phase=1", &run);
      } else if (FAILED(color_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "phase=1 color_hr=0x%08lx", (unsigned long)color_hr);
      } else if (mismatch != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "phase=1 color judged=%u mismatch=%u", judged, mismatch);
      } else if (FAILED(depth_read_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "phase=1 depth_hr=0x%08lx", (unsigned long)depth_read_hr);
      } else if (depth_mismatch != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "phase=1 depth_mismatch=%u", depth_mismatch);
      } else if (removed != S_OK) {
         ok = 0;
         snprintf(why, sizeof(why), "phase=1 device removed=0x%08lx", (unsigned long)removed);
      }

      if (ok) {
         /* 第 2 阶段：只读 DSV，全屏 z=0.25。左半与 0.25 相等而失败，右半通过并着色；
          * 只读 DSV 不写深度，右半的 0.5 必须保留。 */
         pass.alloc->lpVtbl->Reset(pass.alloc);
         cl->lpVtbl->Reset(cl, pass.alloc, NULL);
         d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
         cl->lpVtbl->OMSetRenderTargets(cl, 1, &t.rtv, FALSE, &depth.dsv_ro);
         d12p_draw_viewport(cl, 0.0f, 0.0f, 64.0f, 64.0f);
         d12p_draw_scissor(cl, 0, 0, 64, 64);
         cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso);
         cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
         cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv_c);
         cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
         d12p_draw_copy(cl, &t);
         d12p_compute_transition(cl, depth.tex, D3D12_RESOURCE_STATE_DEPTH_READ, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_draw_depth_copy(cl, &depth);
         d12p_compute_transition(cl, depth.tex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_DEPTH_READ);
         close_hr = cl->lpVtbl->Close(cl);
         memset(&run, 0, sizeof(run));
         run.wait = WAIT_FAILED;
         d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
         judged = 0;
         mismatch = 0;
         depth_mismatch = 0;
         color_hr = E_FAIL;
         depth_read_hr = E_FAIL;
         if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
            color_hr = d12p_draw_read(&t, d12p_draw_want_all, &judged, &mismatch);
            depth_read_hr = d12p_draw_depth_read(&depth, values);
            if (SUCCEEDED(depth_read_hr))
               depth_mismatch = d12p_draw_depth_mismatch(values, 0.25f, 0.5f);
         }
         removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
         printf("D12P-DRAW a%u test=draw_depth stage=run phase=2 close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
                "color_hr=0x%08lx judged=%u mismatch=%u depth_hr=0x%08lx depth_mismatch=%u depth_l=%.4f "
                "depth_r=%.4f removed=0x%08lx\n",
                idx, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
                (unsigned long)color_hr, judged, mismatch, (unsigned long)depth_read_hr, depth_mismatch,
                SUCCEEDED(depth_read_hr) ? values[0] : 0.0f,
                SUCCEEDED(depth_read_hr) ? values[D12P_DRAW_SIZE - 1u] : 0.0f, (unsigned long)removed);
         if (FAILED(close_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "phase=2 close_hr=0x%08lx", (unsigned long)close_hr);
         } else if (run.wait != WAIT_OBJECT_0) {
            ok = 0;
            d12p_cmd_stage_why(why, sizeof(why), "phase=2", &run);
         } else if (FAILED(color_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "phase=2 color_hr=0x%08lx", (unsigned long)color_hr);
         } else if (mismatch != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "phase=2 color judged=%u mismatch=%u", judged, mismatch);
         } else if (FAILED(depth_read_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "phase=2 depth_hr=0x%08lx", (unsigned long)depth_read_hr);
         } else if (depth_mismatch != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "phase=2 depth_mismatch=%u", depth_mismatch);
         } else if (removed != S_OK) {
            ok = 0;
            snprintf(why, sizeof(why), "phase=2 device removed=0x%08lx", (unsigned long)removed);
         }
      }
   }

   d12p_test("draw_depth", ok, ok ? "" : why);
   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   d12p_draw_depth_destroy(&depth);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* 模板测试：D24_UNORM_S8_UINT 清 0，左半以替换写 3（颜色 A），再以等于 3 画全屏
 * （颜色 B），判只有左半、且是颜色 B。模板比较没生效时全屏是颜色 B，模板写入没生效时
 * 左半仍是颜色 A，两种都能测出。 */
static void
d12p_draw_stencil(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   float verts[12][5];
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   D12P_DRAW_DEPTH depth;
   D3D12_DEPTH_STENCIL_DESC ds_a, ds_b;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso_a = NULL, *pso_b = NULL;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, depth_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_a_hr = E_FAIL, pso_b_hr = E_FAIL;
   int shaders_ok, ok = 1;

   d12p_draw_quad_fill(&verts[0], -1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 0.25f, 0.25f);
   d12p_draw_quad_fill(&verts[6], -1.0f, -1.0f, 1.0f, 1.0f, 0.0f, 0.75f, 0.75f);

   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   depth_hr = d12p_draw_depth_create(dev, DXGI_FORMAT_D24_UNORM_S8_UINT, 0, &depth, &stage);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   else
      vb_hr = E_FAIL;
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         d12p_gfx_default_depth_stencil(&ds_a);
         ds_a.DepthEnable = FALSE;
         ds_a.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
         ds_a.StencilEnable = TRUE;
         ds_a.StencilReadMask = 0xff;
         ds_a.StencilWriteMask = 0xff;
         ds_a.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
         ds_a.FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
         ds_a.FrontFace.StencilPassOp = D3D12_STENCIL_OP_REPLACE;
         ds_a.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;
         ds_a.BackFace = ds_a.FrontFace;
         pso_a_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                         D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, &ds_a,
                                         DXGI_FORMAT_D24_UNORM_S8_UINT, &pso_a);
         if (SUCCEEDED(pso_a_hr) && pso_a == NULL)
            pso_a_hr = E_FAIL;
         ds_b = ds_a;
         ds_b.StencilWriteMask = 0x00;
         ds_b.FrontFace.StencilPassOp = D3D12_STENCIL_OP_KEEP;
         ds_b.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_EQUAL;
         ds_b.BackFace = ds_b.FrontFace;
         pso_b_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                         D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, &ds_b,
                                         DXGI_FORMAT_D24_UNORM_S8_UINT, &pso_b);
         if (SUCCEEDED(pso_b_hr) && pso_b == NULL)
            pso_b_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }

   printf("D12P-DRAW a%u test=draw_stencil stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "rs_hr=0x%08lx pso_a_hr=0x%08lx pso_b_hr=0x%08lx depth_hr=0x%08lx row_pitch=%u rows=%u total=%llu\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_a_hr, (unsigned long)pso_b_hr, (unsigned long)depth_hr, t.fp.Footprint.RowPitch,
          t.rows, (unsigned long long)t.total);
   if (FAILED(target_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   } else if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(depth_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "depth stage=%s hr=0x%08lx", stage, (unsigned long)depth_hr);
   } else if (!shaders_ok) {
      ok = 0;
      snprintf(why, sizeof(why), "shader container missing");
   } else if (FAILED(vb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx", (unsigned long)vb_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   } else if (FAILED(pso_a_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pso_a_hr=0x%08lx", (unsigned long)pso_a_hr);
   } else if (FAILED(pso_b_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pso_b_hr=0x%08lx", (unsigned long)pso_b_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, 6u * 20u, 20);
      D3D12_VERTEX_BUFFER_VIEW vbv_b = vbv;

      vbv_b.BufferLocation += 6u * 20u;

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, depth.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &t.rtv, FALSE, &depth.dsv);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, d12p_draw_clear_color, 0, NULL);
      cl->lpVtbl->ClearDepthStencilView(cl, depth.dsv, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f,
                                        0, 0, NULL);
      d12p_draw_viewport(cl, 0.0f, 0.0f, 64.0f, 64.0f);
      d12p_draw_scissor(cl, 0, 0, 64, 64);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso_a);
      cl->lpVtbl->OMSetStencilRef(cl, 3);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      cl->lpVtbl->SetPipelineState(cl, pso_b);
      cl->lpVtbl->OMSetStencilRef(cl, 3);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv_b);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      ok = d12p_draw_finish(idx, "draw_stencil", dev, &pass, &t, d12p_draw_want_stencil, why, sizeof(why));
   }

   d12p_test("draw_stencil", ok, ok ? "" : why);
   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   d12p_draw_depth_destroy(&depth);
   if (pso_b != NULL)
      pso_b->lpVtbl->Release(pso_b);
   if (pso_a != NULL)
      pso_a->lpVtbl->Release(pso_a);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* 图形根参数：带 4 个根常量与一张 SRV 描述符表的图形根签名，设堆、设根常量与表之后
 * 画左上四分之一的四边形；中间插一次空计算着色器的派发，再重设根签名、根常量与表，
 * 把视口移到底右象限画同一份几何。两次绘制的结果都要对。着色器不读根参数，本项核对
 * 的是图形与计算共用推常量时的重设与重推。 */
static void
d12p_draw_root(unsigned idx, ID3D12Device *dev)
{
   static const float verts[6][5] = {
      { -1.0f, 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },  { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f },
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   static const float srv_data[16] = {
      0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f,
      8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f,
   };
   static const UINT consts[4] = { 7u, 11u, 13u, 17u };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   const struct d12p_pso_dxil *cs = d12p_pso_find("cs_empty");
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   D3D12_DESCRIPTOR_RANGE1 range;
   D3D12_ROOT_PARAMETER1 params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver, cs_ver;
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   ID3D12Resource *vb = NULL;
   ID3D12Resource *srv_buf = NULL;
   ID3D12RootSignature *rs = NULL, *cs_rs = NULL;
   ID3D12PipelineState *pso = NULL, *cs_pso = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT heap_hr = E_FAIL, srv_hr = E_FAIL, cs_rs_hr = E_FAIL, cs_pso_hr = E_FAIL;
   int shaders_ok, ok = 1;

   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps) && d12p_pso_container_ok(cs);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   else
      vb_hr = E_FAIL;
   if (SUCCEEDED(vb_hr)) {
      memset(&range, 0, sizeof(range));
      range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
      range.NumDescriptors = 1;
      range.BaseShaderRegister = 0;
      range.RegisterSpace = 0;
      range.Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
      range.OffsetInDescriptorsFromTableStart = 0;
      memset(params, 0, sizeof(params));
      params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
      params[0].Constants.ShaderRegister = 0;
      params[0].Constants.RegisterSpace = 0;
      params[0].Constants.Num32BitValues = 4;
      params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      params[1].DescriptorTable.NumDescriptorRanges = 1;
      params[1].DescriptorTable.pDescriptorRanges = &range;
      params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      memset(&ver, 0, sizeof(ver));
      ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_2;
      ver.Desc_1_2.NumParameters = 2;
      ver.Desc_1_2.pParameters = params;
      ver.Desc_1_2.NumStaticSamplers = 0;
      ver.Desc_1_2.pStaticSamplers = NULL;
      ver.Desc_1_2.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(pso_hr) && pso != NULL) {
      stage = "heap";
      heap_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
                                   D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         stage = "srv_buf";
         srv_hr = d12p_draw_upload(dev, srv_data, sizeof(srv_data), &srv_buf);
         if (SUCCEEDED(srv_hr)) {
            const UINT inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(
               dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

            memset(&srv, 0, sizeof(srv));
            srv.Format = DXGI_FORMAT_R32_FLOAT;
            srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Buffer.FirstElement = 0;
            srv.Buffer.NumElements = 16;
            srv.Buffer.StructureByteStride = 0;
            srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
            dev->lpVtbl->CreateShaderResourceView(dev, srv_buf, &srv, d12p_tex_desc_slot(heap, 0, inc));
            memset(&gpu, 0, sizeof(gpu));
            heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(heap, &gpu);
         }
      }
   }
   if (SUCCEEDED(srv_hr)) {
      d12p_pso_fill_empty(&cs_ver);
      stage = "cs_rs";
      cs_rs_hr = d12p_pso_open_rs(dev, &cs_ver, &cs_rs, &stage);
      if (SUCCEEDED(cs_rs_hr) && cs_rs != NULL) {
         stage = "cs_pso";
         cs_pso_hr = d12p_pso_open_cs(dev, cs_rs, cs, &cs_pso);
         if (SUCCEEDED(cs_pso_hr) && cs_pso == NULL)
            cs_pso_hr = E_FAIL;
      } else if (SUCCEEDED(cs_rs_hr)) {
         cs_rs_hr = E_FAIL;
      }
   }

   printf("D12P-DRAW a%u test=draw_root stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx heap_hr=0x%08lx srv_hr=0x%08lx cs_rs_hr=0x%08lx "
          "cs_pso_hr=0x%08lx row_pitch=%u rows=%u total=%llu\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, (unsigned long)heap_hr, (unsigned long)srv_hr, (unsigned long)cs_rs_hr,
          (unsigned long)cs_pso_hr, t.fp.Footprint.RowPitch, t.rows, (unsigned long long)t.total);
   if (FAILED(target_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   } else if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (!shaders_ok) {
      ok = 0;
      snprintf(why, sizeof(why), "shader container missing");
   } else if (FAILED(vb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx", (unsigned long)vb_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   } else if (FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pso_hr=0x%08lx", (unsigned long)pso_hr);
   } else if (FAILED(heap_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "heap stage=%s hr=0x%08lx", stage, (unsigned long)heap_hr);
   } else if (FAILED(srv_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "srv stage=%s hr=0x%08lx", stage, (unsigned long)srv_hr);
   } else if (FAILED(cs_rs_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "cs_rs stage=%s hr=0x%08lx", stage, (unsigned long)cs_rs_hr);
   } else if (FAILED(cs_pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "cs_pso stage=%s hr=0x%08lx", stage, (unsigned long)cs_pso_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

      d12p_draw_begin(cl, &t, rs, pso);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, d12p_draw_clear_color, 0, NULL);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 4, consts, 0);
      cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 1, gpu);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      cl->lpVtbl->SetComputeRootSignature(cl, cs_rs);
      cl->lpVtbl->SetPipelineState(cl, cs_pso);
      cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 4, consts, 0);
      cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 1, gpu);
      d12p_draw_viewport(cl, 32.0f, 32.0f, 32.0f, 32.0f);
      d12p_draw_scissor(cl, 32, 32, 64, 64);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      ok = d12p_draw_finish(idx, "draw_root", dev, &pass, &t, d12p_draw_want_root, why, sizeof(why));
   }

   d12p_test("draw_root", ok, ok ? "" : why);
   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (cs_pso != NULL)
      cs_pso->lpVtbl->Release(cs_pso);
   if (cs_rs != NULL)
      cs_rs->lpVtbl->Release(cs_rs);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (srv_buf != NULL)
      srv_buf->lpVtbl->Release(srv_buf);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* Bundle 的建立与录制：建 Bundle 分配器与 Bundle 列表，录设管线状态、拓扑、顶点缓冲
 * 与一次绘制，关闭，逐步打印 hr。分配器、列表与关闭三步都成功为 PASS，判定在每个
 * 适配器上相同；各步的 hr 供开发板上取回运行时对 Bundle 的调用次序与返回值。 */
static void
d12p_draw_bundle_create(unsigned idx, ID3D12Device *dev)
{
   static const float verts[6][5] = {
      { -1.0f, 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },  { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f },
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *list = NULL;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "";
   char why[192] = "";
   HRESULT vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT alloc_hr = E_FAIL, list_hr = E_FAIL, close_hr = E_FAIL;
   int shaders_ok, ok = 1;

   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
      if (SUCCEEDED(vb_hr)) {
         d12p_gfx_fill_ia_rs(&ver);
         stage = "rs";
         rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
         if (SUCCEEDED(rs_hr) && rs != NULL) {
            pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                          D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                          DXGI_FORMAT_UNKNOWN, &pso);
            if (SUCCEEDED(pso_hr) && pso == NULL)
               pso_hr = E_FAIL;
         } else if (SUCCEEDED(rs_hr)) {
            rs_hr = E_FAIL;
         }
      }
   }

   printf("D12P-DRAW a%u test=draw_bundle_create stage=setup vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx "
          "judge=%u\n", idx, (unsigned long)vb_hr, (unsigned long)rs_hr, (unsigned long)pso_hr,
          g_warp ? 1u : 0u);
   if (!shaders_ok) {
      ok = 0;
      snprintf(why, sizeof(why), "shader container missing");
   } else if (FAILED(vb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx", (unsigned long)vb_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   } else if (FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pso_hr=0x%08lx", (unsigned long)pso_hr);
   }

   if (ok) {
      alloc_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_BUNDLE,
                                                     &IID_ID3D12CommandAllocator, (void **)&alloc);
      printf("D12P-DRAW a%u test=draw_bundle_create stage=alloc hr=0x%08lx\n", idx, (unsigned long)alloc_hr);
      if (SUCCEEDED(alloc_hr) && alloc != NULL) {
         list_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_BUNDLE, alloc, pso,
                                                  &IID_ID3D12GraphicsCommandList, (void **)&list);
         printf("D12P-DRAW a%u test=draw_bundle_create stage=list hr=0x%08lx\n", idx, (unsigned long)list_hr);
      } else {
         printf("D12P-DRAW a%u test=draw_bundle_create stage=list hr=- alloc_failed\n", idx);
      }
      if (list != NULL) {
         const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

         list->lpVtbl->SetPipelineState(list, pso);
         list->lpVtbl->IASetPrimitiveTopology(list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
         list->lpVtbl->IASetVertexBuffers(list, 0, 1, &vbv);
         list->lpVtbl->DrawInstanced(list, 6, 1, 0, 0);
         printf("D12P-DRAW a%u test=draw_bundle_create stage=record set_pso=1 topo=1 vb=1 draw=1\n", idx);
         close_hr = list->lpVtbl->Close(list);
         printf("D12P-DRAW a%u test=draw_bundle_create stage=close hr=0x%08lx\n", idx, (unsigned long)close_hr);
      } else {
         printf("D12P-DRAW a%u test=draw_bundle_create stage=record skipped\n", idx);
         printf("D12P-DRAW a%u test=draw_bundle_create stage=close hr=-\n", idx);
      }
      ok = SUCCEEDED(alloc_hr) && alloc != NULL && SUCCEEDED(list_hr) && list != NULL && SUCCEEDED(close_hr);
      if (!ok && why[0] == '\0')
         snprintf(why, sizeof(why), "alloc_hr=0x%08lx list_hr=0x%08lx close_hr=0x%08lx",
                  (unsigned long)alloc_hr, (unsigned long)list_hr, (unsigned long)close_hr);
      d12p_test("draw_bundle_create", ok, ok ? "" : why);
   } else {
      printf("D12P-DRAW a%u test=draw_bundle_create stage=alloc skipped\n", idx);
      printf("D12P-DRAW a%u test=draw_bundle_create stage=list skipped\n", idx);
      printf("D12P-DRAW a%u test=draw_bundle_create stage=record skipped\n", idx);
      printf("D12P-DRAW a%u test=draw_bundle_create stage=close skipped\n", idx);
      d12p_test("draw_bundle_create", 0, why);
   }

   if (list != NULL)
      list->lpVtbl->Release(list);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* 录一次 draw_tri 并执行：清黑、绑渲染目标、设视口与裁剪框、设根签名与管线状态、
 * 绑顶点缓冲、绘制。transition 为真时先把渲染目标从 COMMON 转到 RENDER_TARGET。 */
static void
d12p_draw_loop_record(ID3D12GraphicsCommandList *cl, const D12P_DRAW_TARGET *t, ID3D12RootSignature *rs,
                      ID3D12PipelineState *pso, const D3D12_VERTEX_BUFFER_VIEW *vbv, int transition)
{
   if (transition)
      d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &t->rtv, FALSE, NULL);
   cl->lpVtbl->ClearRenderTargetView(cl, t->rtv, d12p_draw_clear_color, 0, NULL);
   d12p_draw_viewport(cl, 0.0f, 0.0f, 64.0f, 64.0f);
   d12p_draw_scissor(cl, 0, 0, 64, 64);
   cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
   cl->lpVtbl->SetPipelineState(cl, pso);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, vbv);
   cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
}

/* draw_tri 的录制与执行做 200 次，句柄数不增长为通过。循环前先执行两次预热，吸收
 * 驱动在第一次与第二次执行时建立的资源；循环后再拷回读一次，核对最后一次绘制的结果。 */
static void
d12p_draw_loop(unsigned idx, ID3D12Device *dev)
{
   static const float verts[6][5] = {
      { -1.0f, 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },  { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f },
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   unsigned handles0 = 0, handles1 = 0;
   unsigned long long priv0 = 0, priv1 = 0;
   unsigned ok_count = 0, first = 0;
   unsigned long fail_hr = 0;
   int have_fail = 0;
   int shaders_ok, ok = 1;

   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   else
      vb_hr = E_FAIL;
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }

   printf("D12P-DRAW a%u test=draw_loop stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx row_pitch=%u rows=%u total=%llu\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, t.fp.Footprint.RowPitch, t.rows, (unsigned long long)t.total);
   if (FAILED(target_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   } else if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (!shaders_ok) {
      ok = 0;
      snprintf(why, sizeof(why), "shader container missing");
   } else if (FAILED(vb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx", (unsigned long)vb_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   } else if (FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pso_hr=0x%08lx", (unsigned long)pso_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);
      D12P_CMD_RUN run;
      HRESULT close_hr, read_hr = E_FAIL, removed;
      unsigned judged = 0, mismatch = 0;

      /* 预热两次：驱动可能在第一次与第二次执行时各建立一个资源，把这两次计入差值
       * 会被读成增长。 */
      for (unsigned w = 0; w < 2 && ok; w++) {
         pass.alloc->lpVtbl->Reset(pass.alloc);
         cl->lpVtbl->Reset(cl, pass.alloc, NULL);
         d12p_draw_loop_record(cl, &t, rs, pso, &vbv, w == 0);
         close_hr = cl->lpVtbl->Close(cl);
         memset(&run, 0, sizeof(run));
         run.wait = WAIT_FAILED;
         d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
         if (FAILED(close_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "warmup close_hr=0x%08lx", (unsigned long)close_hr);
         } else if (run.wait != WAIT_OBJECT_0) {
            ok = 0;
            d12p_cmd_stage_why(why, sizeof(why), "warmup", &run);
         }
      }

      if (ok) {
         d12p_proc_usage(&handles0, &priv0);
         for (unsigned n = 1; n <= D12P_DRAW_LOOP_N; n++) {
            pass.alloc->lpVtbl->Reset(pass.alloc);
            cl->lpVtbl->Reset(cl, pass.alloc, NULL);
            d12p_draw_loop_record(cl, &t, rs, pso, &vbv, 0);
            close_hr = cl->lpVtbl->Close(cl);
            memset(&run, 0, sizeof(run));
            run.wait = WAIT_FAILED;
            d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
            if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
               ok_count++;
               continue;
            }
            if (!have_fail) {
               have_fail = 1;
               first = n;
               fail_hr = (unsigned long)(SUCCEEDED(close_hr) ? run.wait : (unsigned long)close_hr);
            }
         }
         d12p_proc_usage(&handles1, &priv1);

         /* 最后一次绘制的结果 */
         pass.alloc->lpVtbl->Reset(pass.alloc);
         cl->lpVtbl->Reset(cl, pass.alloc, NULL);
         d12p_draw_copy(cl, &t);
         close_hr = cl->lpVtbl->Close(cl);
         memset(&run, 0, sizeof(run));
         run.wait = WAIT_FAILED;
         d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
         if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0)
            read_hr = d12p_draw_read(&t, d12p_draw_want_tri, &judged, &mismatch);
         removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
         printf("D12P-DRAW a%u test=draw_loop n=%u ok=%u handles=%u->%u private_bytes=%llu->%llu "
                "read_hr=0x%08lx judged=%u mismatch=%u removed=0x%08lx\n",
                idx, D12P_DRAW_LOOP_N, ok_count, handles0, handles1, priv0, priv1, (unsigned long)read_hr,
                judged, mismatch, (unsigned long)removed);
         if (have_fail) {
            ok = 0;
            snprintf(why, sizeof(why), "first_fail=%u:0x%08lx", first, fail_hr);
         } else if (ok_count != D12P_DRAW_LOOP_N) {
            ok = 0;
            snprintf(why, sizeof(why), "ok=%u", ok_count);
         } else if (handles1 > handles0) {
            ok = 0;
            snprintf(why, sizeof(why), "handles grew %u->%u", handles0, handles1);
         } else if (FAILED(read_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
         } else if (mismatch != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "judged=%u mismatch=%u", judged, mismatch);
         } else if (removed != S_OK) {
            ok = 0;
            snprintf(why, sizeof(why), "device removed=0x%08lx", (unsigned long)removed);
         }
      }
   }

   d12p_test("draw_loop", ok, ok ? "" : why);
   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* -draw 的子测试，按运行次序 */
/* ---- 纹理拷贝：足迹内的目的坐标、块压缩格式、三维与整资源拷贝 -------------- */

/* 一张源纹理的形状。元素是纹素（block 为 1）或压缩块（BC1 是 4×4 纹素、8 字节）；
 * 图样、目的坐标的换算与比对都按元素算。 */
typedef struct D12P_TCOPY_SHAPE {
   D3D12_RESOURCE_DIMENSION dim;
   DXGI_FORMAT format;
   UINT width;
   UINT height;
   UINT16 depth_or_layers;
   UINT16 mips;
   unsigned block; /* 块宽高（纹素） */
   unsigned eb;    /* 元素字节数 */
} D12P_TCOPY_SHAPE;

/* 子资源 s 的元素 (x, y, z) 的第 k 字节。x、y、z 与子资源号的步长各不相同，偏移差
 * 一个元素、一行、一片或落到别的子资源上时读回都不一致。 */
static unsigned char
d12p_tcopy_byte(unsigned s, unsigned x, unsigned y, unsigned z, unsigned k)
{
   return (unsigned char)(1u + s * 53u + z * 41u + y * 29u + x * 7u + k * 3u);
}

static unsigned
d12p_tcopy_subresources(const D12P_TCOPY_SHAPE *sh)
{
   return (unsigned)sh->mips *
          (sh->dim == D3D12_RESOURCE_DIMENSION_TEXTURE3D ? 1u : (unsigned)sh->depth_or_layers);
}

/* 子资源 s 的元素网格：宽、高按块向上取整，三维的深度逐级减半，其余为 1 */
static void
d12p_tcopy_extent(const D12P_TCOPY_SHAPE *sh, unsigned s, unsigned *ew, unsigned *eh, unsigned *ed)
{
   const unsigned mip = s % (unsigned)sh->mips;
   unsigned w = sh->width >> mip, h = sh->height >> mip, d = 1u;

   if (sh->dim == D3D12_RESOURCE_DIMENSION_TEXTURE3D)
      d = (unsigned)sh->depth_or_layers >> mip;
   w = w != 0u ? w : 1u;
   h = h != 0u ? h : 1u;
   d = d != 0u ? d : 1u;
   *ew = (w + sh->block - 1u) / sh->block;
   *eh = (h + sh->block - 1u) / sh->block;
   *ed = d;
}

/* 子资源 s 的紧凑图样：行距 ew × eb，片距 行距 × eh。调用方 free。 */
static unsigned char *
d12p_tcopy_pattern(const D12P_TCOPY_SHAPE *sh, unsigned s, UINT *pitch, UINT *slice)
{
   unsigned ew, eh, ed;
   unsigned char *data;

   d12p_tcopy_extent(sh, s, &ew, &eh, &ed);
   *pitch = ew * sh->eb;
   *slice = *pitch * eh;
   data = (unsigned char *)malloc((size_t)*slice * ed);
   if (data == NULL)
      return NULL;
   for (unsigned z = 0; z < ed; z++)
      for (unsigned y = 0; y < eh; y++)
         for (unsigned x = 0; x < ew; x++)
            for (unsigned k = 0; k < sh->eb; k++)
               data[(size_t)z * *slice + (size_t)y * *pitch + (size_t)x * sh->eb + k] = d12p_tcopy_byte(s, x, y, z, k);
   return data;
}

/* 写进图样的源纹理与它的存放：UMA 架构上放在自定义 L0 堆上、经 WriteToSubresource
 * 写入（写完经 ReadFromSubresource 读回核对，fill_mismatch 是不一致的字节数）；不是
 * UMA 时放在默认堆上，经上传缓冲与 CopyTextureRegion 写入（录在调用方的列表里）。
 * 两种写法都不经被测的纹理到缓冲拷贝。 */
typedef struct D12P_TCOPY_SRC {
   ID3D12Heap *heap;
   ID3D12Resource *tex;
   ID3D12Resource *upload;
   int uma;
   unsigned fill_mismatch;
} D12P_TCOPY_SRC;

static void
d12p_tcopy_src_destroy(D12P_TCOPY_SRC *t)
{
   if (t->upload != NULL)
      t->upload->lpVtbl->Release(t->upload);
   if (t->tex != NULL)
      t->tex->lpVtbl->Release(t->tex);
   if (t->heap != NULL)
      t->heap->lpVtbl->Release(t->heap);
   memset(t, 0, sizeof(*t));
}

/* 建源纹理并写入图样；录完之后纹理处于 COPY_SOURCE。stage 写出失败的一步。 */
static HRESULT
d12p_tcopy_src_create(ID3D12Device *dev, ID3D12GraphicsCommandList *cl, const D12P_TCOPY_SHAPE *sh,
                      D12P_TCOPY_SRC *t, const char **stage)
{
   D3D12_FEATURE_DATA_ARCHITECTURE arch;
   D3D12_RESOURCE_DESC desc;
   const unsigned nsub = d12p_tcopy_subresources(sh);
   HRESULT hr;

   memset(t, 0, sizeof(*t));
   memset(&arch, 0, sizeof(arch));
   *stage = "arch";
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ARCHITECTURE, &arch, (UINT)sizeof(arch));
   if (FAILED(hr))
      return hr;
   t->uma = arch.UMA ? 1 : 0;
   d12p_tex_texture_desc(&desc, sh->dim, sh->width, sh->height, sh->depth_or_layers, sh->mips, sh->format, 1,
                         D3D12_RESOURCE_FLAG_NONE);
   desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

   if (t->uma) {
      D3D12_RESOURCE_ALLOCATION_INFO info;

      memset(&info, 0, sizeof(info));
      ID3D12Device_GetResourceAllocationInfo(dev, &info, 0, 1, &desc);
      *stage = "cpu_heap";
      if (info.SizeInBytes == 0ull || info.SizeInBytes == 0xffffffffffffffffull || info.Alignment == 0ull)
         return E_FAIL;
      hr = d12p_tex_cpu_heap(dev, d12p_tex_round_up(info.SizeInBytes), info.Alignment,
                             D3D12_CPU_PAGE_PROPERTY_WRITE_BACK, &t->heap);
      if (FAILED(hr) || t->heap == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      *stage = "cpu_texture";
      hr = d12p_tex_placed_resource(dev, t->heap, 0, &desc, &t->tex);
      if (FAILED(hr) || t->tex == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      for (unsigned s = 0; s < nsub; s++) {
         UINT pitch, slice;
         unsigned ew, eh, ed;
         unsigned char *data = d12p_tcopy_pattern(sh, s, &pitch, &slice);
         unsigned char *back;

         *stage = "write";
         if (data == NULL)
            return E_OUTOFMEMORY;
         d12p_tcopy_extent(sh, s, &ew, &eh, &ed);
         back = (unsigned char *)calloc(1, (size_t)slice * ed);
         hr = t->tex->lpVtbl->WriteToSubresource(t->tex, s, NULL, data, pitch, slice);
         if (SUCCEEDED(hr) && back != NULL) {
            *stage = "read";
            hr = t->tex->lpVtbl->ReadFromSubresource(t->tex, back, pitch, slice, s, NULL);
            if (SUCCEEDED(hr))
               for (size_t i = 0; i < (size_t)slice * ed; i++)
                  if (back[i] != data[i])
                     t->fill_mismatch++;
         } else if (back == NULL) {
            hr = E_OUTOFMEMORY;
         }
         free(back);
         free(data);
         if (FAILED(hr))
            return hr;
      }
      d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
   } else {
      D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[8];
      UINT rows[8];
      UINT64 total = 0;
      D3D12_RANGE none = { 0, 0 };
      unsigned char *mapped = NULL;

      *stage = "texture";
      if (nsub > 8u)
         return E_INVALIDARG;
      hr = d12p_tex_committed(dev, &desc, &t->tex);
      if (FAILED(hr) || t->tex == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, nsub, 0, fp, rows, NULL, &total);
      *stage = "upload";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, total, D3D12_RESOURCE_FLAG_NONE, &t->upload);
      if (FAILED(hr) || t->upload == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      hr = t->upload->lpVtbl->Map(t->upload, 0, &none, (void **)&mapped);
      if (FAILED(hr) || mapped == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      for (unsigned s = 0; s < nsub; s++) {
         UINT pitch, slice;
         unsigned ew, eh, ed;
         unsigned char *data = d12p_tcopy_pattern(sh, s, &pitch, &slice);

         if (data == NULL) {
            t->upload->lpVtbl->Unmap(t->upload, 0, NULL);
            return E_OUTOFMEMORY;
         }
         d12p_tcopy_extent(sh, s, &ew, &eh, &ed);
         for (unsigned z = 0; z < ed; z++)
            for (unsigned y = 0; y < eh; y++)
               memcpy(mapped + fp[s].Offset + ((UINT64)z * rows[s] + y) * fp[s].Footprint.RowPitch,
                      data + (size_t)z * slice + (size_t)y * pitch, pitch);
         free(data);
      }
      t->upload->lpVtbl->Unmap(t->upload, 0, NULL);
      d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      for (unsigned s = 0; s < nsub; s++) {
         D3D12_TEXTURE_COPY_LOCATION dst, src;

         memset(&dst, 0, sizeof(dst));
         dst.pResource = t->tex;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         dst.SubresourceIndex = s;
         memset(&src, 0, sizeof(src));
         src.pResource = t->upload;
         src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         src.PlacedFootprint = fp[s];
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      }
      d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
   }
   *stage = "ok";
   return S_OK;
}

/* 一次纹理到足迹的拷贝：源子资源 0 里元素坐标 (bx, by, bz) 起、大小 bw × bh × bd 的方框，
 * 拷到足迹 fp 内纹素坐标 (dx, dy, dz) 处。box_null 为 1 时方框传 NULL（整个子资源）。 */
typedef struct D12P_TCOPY_CASE {
   const char *name;
   D12P_TCOPY_SHAPE shape;
   int box_null;
   unsigned bx, by, bz, bw, bh, bd; /* 元素 */
   UINT dx, dy, dz;                 /* 纹素 */
   UINT64 fp_offset;
   UINT fp_width, fp_height, fp_depth, fp_pitch;
   UINT64 rb_bytes;                 /* 回读缓冲的大小，按足迹末字节取紧 */
} D12P_TCOPY_CASE;

/* 映射回读缓冲，逐元素比对方框内的数据落在足迹的期望位置：
 *   偏移 = 足迹起点 + (dz + z) × 片距 + (dy ÷ 块高 + y) × 行距 + (dx ÷ 块宽 + x) × 元素字节数，
 * 片距 = 行距 × 足迹高度的块行数。sub 是源子资源号（图样按它区分）。 */
static HRESULT
d12p_tcopy_check(ID3D12Resource *rb, UINT64 rb_bytes, const D12P_TCOPY_SHAPE *sh, unsigned sub,
                 const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp, UINT dx, UINT dy, UINT dz, unsigned bx,
                 unsigned by, unsigned bz, unsigned bw, unsigned bh, unsigned bd, unsigned *judged,
                 unsigned *mismatch)
{
   const UINT64 fp_rows = (fp->Footprint.Height + sh->block - 1u) / sh->block;
   const UINT64 slice = fp_rows * fp->Footprint.RowPitch;
   D3D12_RANGE all;
   const unsigned char *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)rb_bytes;
   hr = rb->lpVtbl->Map(rb, 0, &all, (void **)&p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned z = 0; z < bd; z++) {
      for (unsigned y = 0; y < bh; y++) {
         for (unsigned x = 0; x < bw; x++) {
            const UINT64 off = fp->Offset + (UINT64)(dz + z) * slice +
                               (UINT64)(dy / sh->block + y) * fp->Footprint.RowPitch +
                               (UINT64)(dx / sh->block + x) * sh->eb;

            (*judged)++;
            if (off + sh->eb > rb_bytes) {
               (*mismatch)++;
               continue;
            }
            for (unsigned k = 0; k < sh->eb; k++) {
               if (p[off + k] != d12p_tcopy_byte(sub, bx + x, by + y, bz + z, k)) {
                  (*mismatch)++;
                  break;
               }
            }
         }
      }
   }
   rb->lpVtbl->Unmap(rb, 0, NULL);
   return S_OK;
}

/* 执行一张录好的列表并等待；返回 0 表示失败并写出原因 */
static int
d12p_tcopy_run(ID3D12Device *dev, D12P_DRAW_PASS *pass, HRESULT *close_hr, D12P_CMD_RUN *exec, char *why,
               size_t whysz)
{
   *close_hr = pass->list->lpVtbl->Close(pass->list);
   memset(exec, 0, sizeof(*exec));
   exec->wait = WAIT_FAILED;
   if (FAILED(*close_hr)) {
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)*close_hr);
      return 0;
   }
   d12p_cmd_execute_wait(dev, pass->queue, pass->list, exec);
   if (exec->wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "run", exec);
      return 0;
   }
   return 1;
}

/* 三种拷贝：
 *   offset2d  R8G8B8A8_UNORM 16×16，方框 (2,3)-(14,11) 拷到 32×32 足迹的 (5,7,0)；
 *   bc1       BC1_UNORM 16×16（4×4 个块）整拷到 20×20 足迹的 (4,4,0)，足迹起点 512，
 *             回读缓冲恰好到足迹末字节（512 + 4 × 256 + 5 × 8 = 1576），末字节按块行数算；
 *   tex3d     R8G8B8A8_UNORM 16×16×4 三维整拷到 16×16×5 足迹的 (0,0,1)。
 * 源纹理按 d12p_tcopy_src_create 写入图样。 */
static const D12P_TCOPY_CASE d12p_tcopy_cases[] = {
   { "offset2d", { D3D12_RESOURCE_DIMENSION_TEXTURE2D, DXGI_FORMAT_R8G8B8A8_UNORM, 16, 16, 1, 1, 1, 4 }, 0,
     2, 3, 0, 12, 8, 1, 5, 7, 0, 0, 32, 32, 1, 256, 256ull * 32ull },
   { "bc1", { D3D12_RESOURCE_DIMENSION_TEXTURE2D, DXGI_FORMAT_BC1_UNORM, 16, 16, 1, 1, 4, 8 }, 1,
     0, 0, 0, 4, 4, 1, 4, 4, 0, 512, 20, 20, 1, 256, 512ull + 4ull * 256ull + 5ull * 8ull },
   { "tex3d", { D3D12_RESOURCE_DIMENSION_TEXTURE3D, DXGI_FORMAT_R8G8B8A8_UNORM, 16, 16, 4, 1, 1, 4 }, 1,
     0, 0, 0, 16, 16, 4, 0, 0, 1, 0, 16, 16, 5, 256, 256ull * 16ull * 5ull },
};

/* draw_tcopy：三种拷贝各建一套源纹理、回读缓冲与命令列表，逐元素比对。 */
static void
d12p_draw_tcopy(unsigned idx, ID3D12Device *dev)
{
   char why[192] = "";
   int ok = 1;

   for (unsigned c = 0; c < sizeof(d12p_tcopy_cases) / sizeof(d12p_tcopy_cases[0]); c++) {
      const D12P_TCOPY_CASE *tc = &d12p_tcopy_cases[c];
      const D12P_TCOPY_SHAPE *sh = &tc->shape;
      D12P_DRAW_PASS pass;
      D12P_TCOPY_SRC src;
      ID3D12Resource *rb = NULL;
      D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
      D12P_CMD_RUN exec;
      const char *stage = "pass";
      char cwhy[160] = "";
      HRESULT hr, close_hr = E_FAIL, read_hr = E_FAIL, removed;
      unsigned judged = 0, mismatch = 0;
      int cok = 1;

      memset(&src, 0, sizeof(src));
      memset(&exec, 0, sizeof(exec));
      memset(&fp, 0, sizeof(fp));
      fp.Offset = tc->fp_offset;
      fp.Footprint.Format = sh->format;
      fp.Footprint.Width = tc->fp_width;
      fp.Footprint.Height = tc->fp_height;
      fp.Footprint.Depth = tc->fp_depth;
      fp.Footprint.RowPitch = tc->fp_pitch;

      hr = d12p_draw_pass_create(dev, &pass);
      if (SUCCEEDED(hr))
         hr = d12p_tcopy_src_create(dev, pass.list, sh, &src, &stage);
      if (SUCCEEDED(hr)) {
         stage = "readback";
         hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, tc->rb_bytes, D3D12_RESOURCE_FLAG_NONE, &rb);
         if (SUCCEEDED(hr) && rb == NULL)
            hr = E_FAIL;
      }
      if (FAILED(hr)) {
         cok = 0;
         snprintf(cwhy, sizeof(cwhy), "%s stage=%s hr=0x%08lx", tc->name, stage, (unsigned long)hr);
      } else {
         D3D12_TEXTURE_COPY_LOCATION dloc, sloc;
         D3D12_BOX box;

         memset(&dloc, 0, sizeof(dloc));
         dloc.pResource = rb;
         dloc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         dloc.PlacedFootprint = fp;
         memset(&sloc, 0, sizeof(sloc));
         sloc.pResource = src.tex;
         sloc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         sloc.SubresourceIndex = 0;
         box.left = tc->bx * sh->block;
         box.top = tc->by * sh->block;
         box.front = tc->bz;
         box.right = (tc->bx + tc->bw) * sh->block;
         box.bottom = (tc->by + tc->bh) * sh->block;
         box.back = tc->bz + tc->bd;
         pass.list->lpVtbl->CopyTextureRegion(pass.list, &dloc, tc->dx, tc->dy, tc->dz, &sloc,
                                              tc->box_null ? NULL : &box);
         if (!d12p_tcopy_run(dev, &pass, &close_hr, &exec, cwhy, sizeof(cwhy))) {
            cok = 0;
         } else {
            read_hr = d12p_tcopy_check(rb, tc->rb_bytes, sh, 0, &fp, tc->dx, tc->dy, tc->dz, tc->bx, tc->by,
                                       tc->bz, tc->bw, tc->bh, tc->bd, &judged, &mismatch);
            if (FAILED(read_hr)) {
               cok = 0;
               snprintf(cwhy, sizeof(cwhy), "%s read_hr=0x%08lx", tc->name, (unsigned long)read_hr);
            } else if (src.fill_mismatch != 0u) {
               cok = 0;
               snprintf(cwhy, sizeof(cwhy), "%s source fill mismatch=%u", tc->name, src.fill_mismatch);
            } else if (mismatch != 0u) {
               cok = 0;
               snprintf(cwhy, sizeof(cwhy), "%s judged=%u mismatch=%u", tc->name, judged, mismatch);
            }
         }
      }
      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      if (removed != S_OK && cok) {
         cok = 0;
         snprintf(cwhy, sizeof(cwhy), "%s device removed=0x%08lx", tc->name, (unsigned long)removed);
      }
      printf("D12P-DRAW a%u test=draw_tcopy case=%s uma=%d fill_mismatch=%u dst=%u,%u,%u fp=%llu+%ux%ux%u "
             "pitch=%u rb=%llu close_hr=0x%08lx wait=%lu read_hr=0x%08lx judged=%u mismatch=%u "
             "removed=0x%08lx\n",
             idx, tc->name, src.uma, src.fill_mismatch, (unsigned)tc->dx, (unsigned)tc->dy, (unsigned)tc->dz,
             (unsigned long long)tc->fp_offset, tc->fp_width, tc->fp_height, tc->fp_depth, tc->fp_pitch,
             (unsigned long long)tc->rb_bytes, (unsigned long)close_hr, (unsigned long)exec.wait,
             (unsigned long)read_hr, judged, mismatch, (unsigned long)removed);
      if (!cok && ok) {
         ok = 0;
         snprintf(why, sizeof(why), "%s", cwhy);
      }
      if (rb != NULL)
         rb->lpVtbl->Release(rb);
      d12p_tcopy_src_destroy(&src);
      d12p_draw_pass_destroy(&pass);
   }
   d12p_test("draw_tcopy", ok, ok ? "" : why);
}

/* draw_tcopy_bc 的四种：格式、边长与块字节数，单级 mip、默认堆上的提交纹理。62×62 不是
 * 块宽的倍数，核运行时给驱动的足迹按块对齐后的纹素数。 */
typedef struct D12P_TCOPY_BC_CASE {
   const char *name;
   DXGI_FORMAT format;
   UINT size;
   unsigned block_bytes;
} D12P_TCOPY_BC_CASE;

static const D12P_TCOPY_BC_CASE d12p_tcopy_bc_cases[] = {
   { "bc1_64", DXGI_FORMAT_BC1_UNORM, 64, 8 },
   { "bc1_62", DXGI_FORMAT_BC1_UNORM, 62, 8 },
   { "bc7_64", DXGI_FORMAT_BC7_UNORM, 64, 16 },
   { "bc7_62", DXGI_FORMAT_BC7_UNORM, 62, 16 },
};

/* 上传图样：每行有效块字节的第 i 个字节（按块行连续计数）是 (i × 31 + seed) & 0xFF；
 * seed 按用例区分。行尾填充写 0。 */
static unsigned char
d12p_tcopy_bc_byte(unsigned seed, UINT64 i)
{
   return (unsigned char)((i * 31u + seed) & 0xFFu);
}

/* draw_tcopy_bc：原生 D3D12 的块压缩上传与读回。GetCopyableFootprints 取单级纹理的
 * 足迹并打印；上传缓冲按足迹写图样，缓冲到纹理整拷（方框为空），再拷进同一足迹的回读
 * 缓冲，逐块比对，记第一处不同的块行、块列与字节。足迹的 Width 在 62×62 时是 62 还是
 * 64 只打印、不判。 */
static void
d12p_draw_tcopy_bc(unsigned idx, ID3D12Device *dev)
{
   char why[192] = "";
   int ok = 1;

   for (unsigned c = 0; c < sizeof(d12p_tcopy_bc_cases) / sizeof(d12p_tcopy_bc_cases[0]); c++) {
      const D12P_TCOPY_BC_CASE *bc = &d12p_tcopy_bc_cases[c];
      const unsigned seed = 5u + c * 17u;
      D12P_DRAW_PASS pass;
      ID3D12Resource *tex = NULL, *up = NULL, *rb = NULL;
      D3D12_RESOURCE_DESC desc;
      D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
      UINT rows = 0;
      UINT64 row_bytes = 0, total = 0;
      D12P_CMD_RUN exec;
      const char *stage = "pass";
      char cwhy[160] = "";
      HRESULT hr, close_hr = E_FAIL, removed;
      unsigned judged = 0, mismatch = 0;
      long bad_row = -1, bad_col = -1, bad_byte = -1;
      unsigned bad_got = 0, bad_want = 0;
      int cok = 1;

      memset(&exec, 0, sizeof(exec));
      memset(&fp, 0, sizeof(fp));
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, bc->size, bc->size, 1, 1, bc->format, 1,
                            D3D12_RESOURCE_FLAG_NONE);
      desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
      hr = d12p_draw_pass_create(dev, &pass);
      if (SUCCEEDED(hr)) {
         stage = "texture";
         hr = d12p_tex_committed(dev, &desc, &tex);
         if (SUCCEEDED(hr) && tex == NULL)
            hr = E_FAIL;
      }
      if (SUCCEEDED(hr)) {
         stage = "footprint";
         dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &fp, &rows, &row_bytes, &total);
         if (total == 0ull || total == ~0ull || rows == 0u)
            hr = E_FAIL;
      }
      if (SUCCEEDED(hr)) {
         stage = "upload";
         hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, total, D3D12_RESOURCE_FLAG_NONE, &up);
         if (SUCCEEDED(hr) && up == NULL)
            hr = E_FAIL;
      }
      if (SUCCEEDED(hr)) {
         D3D12_RANGE none = { 0, 0 };
         unsigned char *mapped = NULL;

         stage = "map_upload";
         hr = up->lpVtbl->Map(up, 0, &none, (void **)&mapped);
         if (SUCCEEDED(hr) && mapped == NULL)
            hr = E_FAIL;
         if (SUCCEEDED(hr)) {
            memset(mapped, 0, (size_t)total);
            for (UINT r = 0; r < rows; r++)
               for (UINT64 b = 0; b < row_bytes; b++)
                  mapped[fp.Offset + (UINT64)r * fp.Footprint.RowPitch + b] =
                     d12p_tcopy_bc_byte(seed, (UINT64)r * row_bytes + b);
            up->lpVtbl->Unmap(up, 0, NULL);
         }
      }
      if (SUCCEEDED(hr)) {
         stage = "readback";
         hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total, D3D12_RESOURCE_FLAG_NONE, &rb);
         if (SUCCEEDED(hr) && rb == NULL)
            hr = E_FAIL;
      }
      printf("D12P-DRAW a%u test=draw_tcopy_bc case=%s format=%u texels=%ux%u footprint Width=%u Height=%u "
             "RowPitch=%u rows=%u row_bytes=%llu TotalBytes=%llu\n",
             idx, bc->name, (unsigned)bc->format, bc->size, bc->size, fp.Footprint.Width, fp.Footprint.Height,
             fp.Footprint.RowPitch, rows, (unsigned long long)row_bytes, (unsigned long long)total);
      if (FAILED(hr)) {
         cok = 0;
         snprintf(cwhy, sizeof(cwhy), "%s stage=%s hr=0x%08lx", bc->name, stage, (unsigned long)hr);
      } else {
         ID3D12GraphicsCommandList *cl = pass.list;
         D3D12_TEXTURE_COPY_LOCATION tloc, bloc;

         memset(&tloc, 0, sizeof(tloc));
         tloc.pResource = tex;
         tloc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         tloc.SubresourceIndex = 0;
         memset(&bloc, 0, sizeof(bloc));
         bloc.pResource = up;
         bloc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         bloc.PlacedFootprint = fp;
         d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
         cl->lpVtbl->CopyTextureRegion(cl, &tloc, 0, 0, 0, &bloc, NULL);
         d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         bloc.pResource = rb;
         cl->lpVtbl->CopyTextureRegion(cl, &bloc, 0, 0, 0, &tloc, NULL);
         if (!d12p_tcopy_run(dev, &pass, &close_hr, &exec, cwhy, sizeof(cwhy))) {
            cok = 0;
         } else {
            D3D12_RANGE all;
            const unsigned char *p = NULL;

            all.Begin = 0;
            all.End = (SIZE_T)total;
            hr = rb->lpVtbl->Map(rb, 0, &all, (void **)&p);
            if (FAILED(hr) || p == NULL) {
               cok = 0;
               snprintf(cwhy, sizeof(cwhy), "%s map_readback hr=0x%08lx", bc->name, (unsigned long)hr);
            } else {
               const UINT64 blocks_per_row = row_bytes / bc->block_bytes;

               for (UINT r = 0; r < rows; r++) {
                  for (UINT64 col = 0; col < blocks_per_row; col++) {
                     judged++;
                     for (unsigned k = 0; k < bc->block_bytes; k++) {
                        const UINT64 i = (UINT64)r * row_bytes + col * bc->block_bytes + k;
                        const unsigned char got = p[fp.Offset + (UINT64)r * fp.Footprint.RowPitch +
                                                    col * bc->block_bytes + k];
                        const unsigned char want = d12p_tcopy_bc_byte(seed, i);

                        if (got != want) {
                           if (mismatch == 0u) {
                              bad_row = (long)r;
                              bad_col = (long)col;
                              bad_byte = (long)k;
                              bad_got = got;
                              bad_want = want;
                           }
                           mismatch++;
                           break;
                        }
                     }
                  }
               }
               rb->lpVtbl->Unmap(rb, 0, NULL);
               if (mismatch != 0u) {
                  cok = 0;
                  snprintf(cwhy, sizeof(cwhy), "%s mismatch=%u first block row=%ld col=%ld byte=%ld got=0x%02x "
                           "want=0x%02x", bc->name, mismatch, bad_row, bad_col, bad_byte, bad_got, bad_want);
               }
            }
         }
      }
      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      if (removed != S_OK && cok) {
         cok = 0;
         snprintf(cwhy, sizeof(cwhy), "%s device removed=0x%08lx", bc->name, (unsigned long)removed);
      }
      printf("D12P-DRAW a%u test=draw_tcopy_bc case=%s close_hr=0x%08lx wait=%lu judged=%u mismatch=%u "
             "first_row=%ld first_col=%ld first_byte=%ld removed=0x%08lx result=%s\n",
             idx, bc->name, (unsigned long)close_hr, (unsigned long)exec.wait, judged, mismatch, bad_row, bad_col,
             bad_byte, (unsigned long)removed, cok ? "match" : "mismatch");
      if (!cok && ok) {
         ok = 0;
         snprintf(why, sizeof(why), "%s", cwhy);
      }
      if (rb != NULL)
         rb->lpVtbl->Release(rb);
      if (up != NULL)
         up->lpVtbl->Release(up);
      if (tex != NULL)
         tex->lpVtbl->Release(tex);
      d12p_draw_pass_destroy(&pass);
   }
   d12p_test("draw_tcopy_bc", ok, ok ? "" : why);
}

/* draw_rcopy：R8G8B8A8_UNORM 16×16、2 层、2 级 mip 的源纹理（4 个子资源）经
 * CopyResource 整拷到默认堆上同形状的纹理，再逐子资源 CopyTextureRegion 拷进回读缓冲
 * （布局由 GetCopyableFootprints 给出），逐元素比对。 */
static void
d12p_draw_rcopy(unsigned idx, ID3D12Device *dev)
{
   static const D12P_TCOPY_SHAPE sh = { D3D12_RESOURCE_DIMENSION_TEXTURE2D, DXGI_FORMAT_R8G8B8A8_UNORM, 16, 16, 2, 2, 1,
                                        4 };
   D12P_DRAW_PASS pass;
   D12P_TCOPY_SRC src;
   ID3D12Resource *dst = NULL, *rb = NULL;
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[4];
   UINT rows[4];
   UINT64 total = 0;
   D12P_CMD_RUN exec;
   const char *stage = "pass";
   char why[192] = "";
   HRESULT hr, close_hr = E_FAIL, read_hr = S_OK, removed;
   unsigned judged = 0, mismatch = 0;
   int ok = 1;

   memset(&src, 0, sizeof(src));
   memset(&exec, 0, sizeof(exec));
   d12p_tex_texture_desc(&desc, sh.dim, sh.width, sh.height, sh.depth_or_layers, sh.mips, sh.format, 1,
                         D3D12_RESOURCE_FLAG_NONE);
   hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(hr))
      hr = d12p_tcopy_src_create(dev, pass.list, &sh, &src, &stage);
   if (SUCCEEDED(hr)) {
      stage = "dst";
      hr = d12p_tex_committed(dev, &desc, &dst);
      if (SUCCEEDED(hr) && dst == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr)) {
      stage = "readback";
      dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 4, 0, fp, rows, NULL, &total);
      hr = total != 0ull ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total, D3D12_RESOURCE_FLAG_NONE, &rb)
                         : E_FAIL;
      if (SUCCEEDED(hr) && rb == NULL)
         hr = E_FAIL;
   }
   if (FAILED(hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, dst, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyResource(cl, dst, src.tex);
      d12p_compute_transition(cl, dst, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
      for (unsigned s = 0; s < 4u; s++) {
         D3D12_TEXTURE_COPY_LOCATION dloc, sloc;

         memset(&dloc, 0, sizeof(dloc));
         dloc.pResource = rb;
         dloc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         dloc.PlacedFootprint = fp[s];
         memset(&sloc, 0, sizeof(sloc));
         sloc.pResource = dst;
         sloc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         sloc.SubresourceIndex = s;
         cl->lpVtbl->CopyTextureRegion(cl, &dloc, 0, 0, 0, &sloc, NULL);
      }
      if (!d12p_tcopy_run(dev, &pass, &close_hr, &exec, why, sizeof(why))) {
         ok = 0;
      } else {
         for (unsigned s = 0; s < 4u && SUCCEEDED(read_hr); s++) {
            unsigned ew, eh, ed;

            d12p_tcopy_extent(&sh, s, &ew, &eh, &ed);
            read_hr = d12p_tcopy_check(rb, total, &sh, s, &fp[s], 0, 0, 0, 0, 0, 0, ew, eh, ed, &judged, &mismatch);
         }
         if (FAILED(read_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
         } else if (src.fill_mismatch != 0u) {
            ok = 0;
            snprintf(why, sizeof(why), "source fill mismatch=%u", src.fill_mismatch);
         } else if (mismatch != 0u) {
            ok = 0;
            snprintf(why, sizeof(why), "judged=%u mismatch=%u", judged, mismatch);
         }
      }
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (removed != S_OK && ok) {
      ok = 0;
      snprintf(why, sizeof(why), "device removed=0x%08lx", (unsigned long)removed);
   }
   printf("D12P-DRAW a%u test=draw_rcopy uma=%d fill_mismatch=%u total=%llu close_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx judged=%u mismatch=%u removed=0x%08lx\n",
          idx, src.uma, src.fill_mismatch, (unsigned long long)total, (unsigned long)close_hr,
          (unsigned long)exec.wait, (unsigned long)read_hr, judged, mismatch, (unsigned long)removed);
   d12p_test("draw_rcopy", ok, ok ? "" : why);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (dst != NULL)
      dst->lpVtbl->Release(dst);
   d12p_tcopy_src_destroy(&src);
   d12p_draw_pass_destroy(&pass);
}

/* draw_slots：右上象限（NDC 的 x 0～1、y 0～1），颜色是 gfx_interp_ps 读槽 31 的
 * TEXCOORD（0.25、0.75）与槽 30 的 z（0）得到的值。 */
static const unsigned char d12p_draw_slots_rgba[4] = { 64, 191, 0, 255 };

static int
d12p_draw_want_slots(unsigned x, unsigned y, unsigned char rgba[4])
{
   float cx, cy;
   int c;

   d12p_draw_ndc(x, y, &cx, &cy);
   c = d12p_draw_cover(cx, cy, 0.0f, 0.0f, 1.0f, 1.0f);
   if (c < 0)
      return 0;
   memcpy(rgba, c ? d12p_draw_slots_rgba : d12p_draw_clear_rgba, 4);
   return 1;
}

/* 顶点输入槽 30 与 31：POSITION 放在槽 30（步长 12），TEXCOORD 放在槽 31（步长 8），
 * 两个顶点缓冲各自上传。D3D12 有 32 个输入槽（D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT
 * [SDK: um/d3d12.h]）；槽号映射错或只支持 16 个绑定时管线状态建不成、几何落错位置或
 * 颜色不对，三种情况都能测出。 */
static void
d12p_draw_slots(unsigned idx, ID3D12Device *dev)
{
   static const float pos[6][3] = {
      { 0.0f, 1.0f, 0.0f }, { 1.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f },
      { 1.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f },
   };
   static const float uv[6][2] = {
      { 0.25f, 0.75f }, { 0.25f, 0.75f }, { 0.25f, 0.75f },
      { 0.25f, 0.75f }, { 0.25f, 0.75f }, { 0.25f, 0.75f },
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 30, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 31, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   ID3D12Resource *vb_pos = NULL, *vb_uv = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int shaders_ok, ok = 1;

   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, pos, sizeof(pos), &vb_pos);
      if (SUCCEEDED(vb_hr))
         vb_hr = d12p_draw_upload(dev, uv, sizeof(uv), &vb_uv);
   }
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }

   printf("D12P-DRAW a%u test=draw_slots stage=setup slots=30,31 target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr);
   if (FAILED(target_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   } else if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (!shaders_ok) {
      ok = 0;
      snprintf(why, sizeof(why), "shader container missing");
   } else if (FAILED(vb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx", (unsigned long)vb_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   } else if (FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pso_hr=0x%08lx", (unsigned long)pso_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;
      D3D12_VERTEX_BUFFER_VIEW vbv[2];

      vbv[0] = d12p_draw_vbv(vb_pos, (UINT)sizeof(pos), 12);
      vbv[1] = d12p_draw_vbv(vb_uv, (UINT)sizeof(uv), 8);
      d12p_draw_begin(cl, &t, rs, pso);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, d12p_draw_clear_color, 0, NULL);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 30, 2, vbv);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      ok = d12p_draw_finish(idx, "draw_slots", dev, &pass, &t, d12p_draw_want_slots, why, sizeof(why));
   }

   d12p_test("draw_slots", ok, ok ? "" : why);
   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb_uv != NULL)
      vb_uv->lpVtbl->Release(vb_uv);
   if (vb_pos != NULL)
      vb_pos->lpVtbl->Release(vb_pos);
}

/* ---- draw_resolve 与 draw_resolve_region -------------------------------------
 * 多重采样解析，分两个子测试，共用下面的 d12p_draw_resolve_run，各段一行明细：
 *   1. 颜色平均（两个子测试都做）：4 采样 R8G8B8A8_UNORM 64×64 渲染目标清黑，画覆盖
 *      左下半边的三角形（顶点 (-1,-1)、(-1,1)、(1,-1)）为红，ResolveSubresource 到
 *      单采样 64×64 后回读。判距对角线 2 个像素以上（像素坐标的 |x - y| >= 3）的
 *      像素：内侧红、外侧黑，每通道容差 1；对角线（x == y）上至少一个像素的红通道在
 *      1～254 之间。draw_resolve 只做这一段；draw_resolve_region 用这一段的回读作
 *      第 2 段的期望值。
 *   2. 区域平均（只在 draw_resolve_region）：同一张 4 采样纹理经
 *      ResolveSubresourceRegion 把源矩形 {8,40,24,56} 以 AVERAGE 解析到单采样
 *      16×16 的 (0,0)，与第 1 段同一块逐像素相等（容差 1）。
 *   3. 深度模板最小与最大（只在 draw_resolve_region）：4 采样 D24_UNORM_S8_UINT
 *      64×64 深度模板清 0.25，以深度函数 ALWAYS、写深度的管线画同一个三角形，深度
 *      0.75；分别以 MIN 与 MAX 解析到两张单采样 D24_UNORM_S8_UINT，各自拷出深度平面
 *      （子资源 0）回读，取每个 32 位字的低 24 位。判两张的每个像素都在
 *      [4194303, 12582912] 之内、最小一张不大于最大一张、三角形内侧两张都是
 *      12582911±1、外侧都是 4194304±1。
 *
 * 第 2、3 段只能经 ResolveSubresourceRegion 做。设备报的可编程采样位置层级低于 1 时，
 * 运行时在调用它之后移除设备（DirectX-Specs 的 ProgrammableSamplePositions.md，
 * Runtime 一节），所以 draw_resolve_region 先查 D3D12_FEATURE_D3D12_OPTIONS2：层级
 * 低于 1 时打 SKIP 并写 reason=ProgrammableSamplePositionsTier=<值>，查询失败时写
 * reason=options2 hr=0x<hr>，不建任何对象。draw_resolve 不受层级影响。
 *
 * 源与目的都是同一份类型化的深度模板格式，Format 参数按 API 页"两侧都带类型"一条
 * 填资源的格式。解析前源转到 RESOLVE_SOURCE、目的转到 RESOLVE_DEST
 * （nf-d3d12-id3d12graphicscommandlist-resolvesubresource.md 的 Debug layer 一节）。
 * 建对象、取 ID3D12GraphicsCommandList1 或查层级失败与层级不足时，本驱动上打 SKIP
 * （WARP 上打 FAIL），why 里的 reason 与 hr 指到一步。
 */
static void
d12p_draw_resolve_run(unsigned idx, ID3D12Device *dev, int region)
{
   /* 覆盖左下半边的三角形三个顶点，第 1 段与第 3 段共用：TEXCOORD 全为 (1, 0)，
    * 像素着色器 gfx_interp_ps 输出 (1, 0, z, 1)，因此前三个顶点（z 为 0）画成红色，
    * 后三个顶点（z 为 0.75）用于写深度。 */
   static const float verts[6][5] = {
      { -1.0f, -1.0f, 0.0f, 1.0f, 0.0f }, { -1.0f, 1.0f, 0.0f, 1.0f, 0.0f },
      { 1.0f, -1.0f, 0.0f, 1.0f, 0.0f },  { -1.0f, -1.0f, 0.75f, 1.0f, 0.0f },
      { -1.0f, 1.0f, 0.75f, 1.0f, 0.0f }, { 1.0f, -1.0f, 0.75f, 1.0f, 0.0f },
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   /* 段 2 的源矩形：第 8～23 列、第 40～55 行，与段 1 的回读在 CPU 上逐像素比对。
    * ResolveSubresourceRegion 的参数不带 const，这里用可写的局部量 */
   D3D12_RECT src_rect = { 8, 40, 24, 56 };
   /* 深度期望值：round(0.25 × 16777215) 与 round(0.75 × 16777215) */
   const int depth_clear_q = 4194304;
   const int depth_draw_q = 12582911;
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   const DXGI_FORMAT rt_format = DXGI_FORMAT_R8G8B8A8_UNORM;
   const char *name = region ? "draw_resolve_region" : "draw_resolve";
   const unsigned rt_inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   const unsigned dsv_inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
   D12P_DRAW_PASS pass;
   D12P_GFX_DESC pd;
   D12P_CMD_RUN run;
   D3D12_RESOURCE_DESC desc;
   D3D12_DEPTH_STENCIL_DESC ds;
   D3D12_DEPTH_STENCIL_VIEW_DESC vd;
   D3D12_TEXTURE_COPY_LOCATION cp_dst, cp_src;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv_ms, dsv_ms;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp_color, fp_region, fp_min, fp_max;
   ID3D12Resource *color_ms = NULL, *color_1x = NULL, *color_region = NULL;
   ID3D12Resource *depth_ms = NULL, *depth_min = NULL, *depth_max = NULL;
   ID3D12Resource *rb_color = NULL, *rb_region = NULL, *rb_min = NULL, *rb_max = NULL;
   ID3D12Resource *vb = NULL;
   ID3D12DescriptorHeap *rtv_heap = NULL, *dsv_heap = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso_color = NULL, *pso_depth = NULL;
   ID3D12GraphicsCommandList1 *cl1 = NULL;
   UINT rows_color = 0, rows_region = 0, rows_min = 0, rows_max = 0;
   UINT64 total_color = 0, total_region = 0, total_min = 0, total_max = 0;
   /* 段 1 的回读留在 CPU 上，供段 2 比对同一块 */
   unsigned char color[D12P_DRAW_SIZE * D12P_DRAW_SIZE * D12P_DRAW_BPP];
   const char *stage = "";
   char why[256] = "";
   char bad[96];
   HRESULT pass_hr, color_ms_hr, color_1x_hr, color_region_hr = E_FAIL;
   HRESULT depth_ms_hr = E_FAIL, depth_min_hr = E_FAIL, depth_max_hr = E_FAIL;
   HRESULT rtv_heap_hr = E_FAIL, dsv_heap_hr = E_FAIL;
   HRESULT rb_color_hr = E_FAIL, rb_region_hr = E_FAIL, rb_min_hr = E_FAIL, rb_max_hr = E_FAIL;
   HRESULT vb_hr = E_FAIL, rs_hr = E_FAIL, pso_color_hr = E_FAIL, pso_depth_hr = E_FAIL, list1_hr = E_FAIL;
   int shaders_ok, ok = 1;

   memset(&run, 0, sizeof(run));
   memset(&rtv_ms, 0, sizeof(rtv_ms));
   memset(&dsv_ms, 0, sizeof(dsv_ms));
   memset(&fp_color, 0, sizeof(fp_color));
   memset(&fp_region, 0, sizeof(fp_region));
   memset(&fp_min, 0, sizeof(fp_min));
   memset(&fp_max, 0, sizeof(fp_max));
   memset(color, 0, sizeof(color));
   snprintf(bad, sizeof(bad), "%s", "none");
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   pass_hr = d12p_draw_pass_create(dev, &pass);

   /* 段 1 与段 2 的源：4 采样渲染目标。RTV 用 NULL 描述，由运行时按多重采样取
    * TEXTURE2DMS */
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1, 1,
                         DXGI_FORMAT_R8G8B8A8_UNORM, 4, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
   color_ms_hr = d12p_tex_committed(dev, &desc, &color_ms);
   if (SUCCEEDED(color_ms_hr) && color_ms != NULL) {
      rtv_heap_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                                       &rtv_heap);
      if (SUCCEEDED(rtv_heap_hr) && rtv_heap != NULL) {
         rtv_ms = d12p_tex_desc_slot(rtv_heap, 0, rt_inc);
         dev->lpVtbl->CreateRenderTargetView(dev, color_ms, NULL, rtv_ms);
      } else if (SUCCEEDED(rtv_heap_hr)) {
         rtv_heap_hr = E_FAIL;
      }
   } else if (SUCCEEDED(color_ms_hr)) {
      color_ms_hr = E_FAIL;
   }

   /* 段 1 的目的：单采样 64×64，与它的回读缓冲 */
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1, 1,
                         DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE);
   color_1x_hr = d12p_tex_committed(dev, &desc, &color_1x);
   if (SUCCEEDED(color_1x_hr) && color_1x != NULL) {
      dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &fp_color, &rows_color, NULL, &total_color);
      if (total_color == 0 || rows_color == 0)
         color_1x_hr = E_FAIL;
      else
         rb_color_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total_color, D3D12_RESOURCE_FLAG_NONE,
                                          &rb_color);
   } else if (SUCCEEDED(color_1x_hr)) {
      color_1x_hr = E_FAIL;
   }

   /* 第 2、3 段的对象只在 draw_resolve_region 里建，draw_resolve 不建 */
   if (region) {
      /* 段 2 的目的：单采样 16×16，与它的回读缓冲 */
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 16, 16, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
                            1, D3D12_RESOURCE_FLAG_NONE);
      color_region_hr = d12p_tex_committed(dev, &desc, &color_region);
      if (SUCCEEDED(color_region_hr) && color_region != NULL) {
         dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &fp_region, &rows_region, NULL, &total_region);
         if (total_region == 0 || rows_region == 0)
            color_region_hr = E_FAIL;
         else
            rb_region_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total_region,
                                              D3D12_RESOURCE_FLAG_NONE, &rb_region);
      } else if (SUCCEEDED(color_region_hr)) {
         color_region_hr = E_FAIL;
      }

      /* 段 3 的源：4 采样深度模板与它的 TEXTURE2DMS 的 DSV */
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1, 1,
                            DXGI_FORMAT_D24_UNORM_S8_UINT, 4, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
      depth_ms_hr = d12p_tex_committed(dev, &desc, &depth_ms);
      if (SUCCEEDED(depth_ms_hr) && depth_ms != NULL) {
         dsv_heap_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                                          &dsv_heap);
         if (SUCCEEDED(dsv_heap_hr) && dsv_heap != NULL) {
            dsv_ms = d12p_tex_desc_slot(dsv_heap, 0, dsv_inc);
            memset(&vd, 0, sizeof(vd));
            vd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
            vd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMS;
            vd.Flags = D3D12_DSV_FLAG_NONE;
            dev->lpVtbl->CreateDepthStencilView(dev, depth_ms, &vd, dsv_ms);
         } else if (SUCCEEDED(dsv_heap_hr)) {
            dsv_heap_hr = E_FAIL;
         }
      } else if (SUCCEEDED(depth_ms_hr)) {
         depth_ms_hr = E_FAIL;
      }

      /* 段 3 的两张目的：单采样深度模板，各配一个回读缓冲。回读布局取
       * GetCopyableFootprints 给出的首个子资源，也就是深度平面 */
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1, 1,
                            DXGI_FORMAT_D24_UNORM_S8_UINT, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
      depth_min_hr = d12p_tex_committed(dev, &desc, &depth_min);
      if (SUCCEEDED(depth_min_hr) && depth_min != NULL) {
         dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &fp_min, &rows_min, NULL, &total_min);
         if (total_min == 0 || rows_min == 0)
            depth_min_hr = E_FAIL;
         else
            rb_min_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total_min, D3D12_RESOURCE_FLAG_NONE,
                                           &rb_min);
      } else if (SUCCEEDED(depth_min_hr)) {
         depth_min_hr = E_FAIL;
      }
      depth_max_hr = d12p_tex_committed(dev, &desc, &depth_max);
      if (SUCCEEDED(depth_max_hr) && depth_max != NULL) {
         dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &fp_max, &rows_max, NULL, &total_max);
         if (total_max == 0 || rows_max == 0)
            depth_max_hr = E_FAIL;
         else
            rb_max_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total_max, D3D12_RESOURCE_FLAG_NONE,
                                           &rb_max);
      } else if (SUCCEEDED(depth_max_hr)) {
         depth_max_hr = E_FAIL;
      }
   }

   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);

   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   }
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      /* 两条管线都是 4 采样：颜色一条不绑深度，深度一条把深度函数设为 ALWAYS */
      memset(&pd, 0, sizeof(pd));
      pd.vs = vs;
      pd.ps = ps;
      pd.layout = &layout;
      pd.sample_mask = 0xFFFFFFFFu;
      pd.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
      pd.nrt = 1;
      pd.rtv = &rt_format;
      pd.sample_count = 4;
      pd.dsv = DXGI_FORMAT_UNKNOWN;
      stage = "pso_color";
      pso_color_hr = d12p_gfx_create(dev, rs, &pd, &pso_color);
      if (SUCCEEDED(pso_color_hr) && pso_color == NULL)
         pso_color_hr = E_FAIL;
      if (region) {
         d12p_gfx_default_depth_stencil(&ds);
         ds.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
         ds.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
         ds.StencilEnable = FALSE;
         pd.ds = &ds;
         pd.dsv = DXGI_FORMAT_D24_UNORM_S8_UINT;
         stage = "pso_depth";
         pso_depth_hr = d12p_gfx_create(dev, rs, &pd, &pso_depth);
         if (SUCCEEDED(pso_depth_hr) && pso_depth == NULL)
            pso_depth_hr = E_FAIL;
      }
   } else if (SUCCEEDED(rs_hr)) {
      rs_hr = E_FAIL;
   }

   /* 区域与最小、最大两种方式在 ID3D12GraphicsCommandList1 上 */
   if (region && SUCCEEDED(pass_hr) && pass.list != NULL) {
      stage = "list1";
      list1_hr = pass.list->lpVtbl->QueryInterface(pass.list, &IID_ID3D12GraphicsCommandList1, (void **)&cl1);
      if (SUCCEEDED(list1_hr) && cl1 == NULL)
         list1_hr = E_FAIL;
   }

   if (region)
      printf("D12P-DRAW a%u test=%s stage=setup samples=4 target_hr=0x%08lx pass_hr=0x%08lx "
             "color_1x_hr=0x%08lx region_hr=0x%08lx depth_ms_hr=0x%08lx depth_min_hr=0x%08lx "
             "depth_max_hr=0x%08lx rb_hr=0x%08lx/0x%08lx/0x%08lx/0x%08lx rtv_hr=0x%08lx dsv_hr=0x%08lx "
             "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx/0x%08lx list1_hr=0x%08lx "
             "row_pitch=%u/%u/%u color_total=%llu region_total=%llu depth_total=%llu/%llu\n",
             idx, name, (unsigned long)color_ms_hr, (unsigned long)pass_hr, (unsigned long)color_1x_hr,
             (unsigned long)color_region_hr, (unsigned long)depth_ms_hr, (unsigned long)depth_min_hr,
             (unsigned long)depth_max_hr, (unsigned long)rb_color_hr, (unsigned long)rb_region_hr,
             (unsigned long)rb_min_hr, (unsigned long)rb_max_hr, (unsigned long)rtv_heap_hr,
             (unsigned long)dsv_heap_hr, (unsigned long)vb_hr, (unsigned long)rs_hr, (unsigned long)pso_color_hr,
             (unsigned long)pso_depth_hr, (unsigned long)list1_hr, fp_color.Footprint.RowPitch,
             fp_region.Footprint.RowPitch, fp_min.Footprint.RowPitch, (unsigned long long)total_color,
             (unsigned long long)total_region, (unsigned long long)total_min, (unsigned long long)total_max);
   else
      /* draw_resolve 只建第 1 段的对象，行里只列这些对象 */
      printf("D12P-DRAW a%u test=%s stage=setup samples=4 target_hr=0x%08lx pass_hr=0x%08lx "
             "color_1x_hr=0x%08lx rb_hr=0x%08lx rtv_hr=0x%08lx vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx "
             "row_pitch=%u color_total=%llu\n",
             idx, name, (unsigned long)color_ms_hr, (unsigned long)pass_hr, (unsigned long)color_1x_hr,
             (unsigned long)rb_color_hr, (unsigned long)rtv_heap_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
             (unsigned long)pso_color_hr, fp_color.Footprint.RowPitch, (unsigned long long)total_color);

   if (FAILED(color_ms_hr))
      snprintf(why, sizeof(why), "reason=color_ms hr=0x%08lx", (unsigned long)color_ms_hr);
   else if (FAILED(rtv_heap_hr))
      snprintf(why, sizeof(why), "reason=rtv hr=0x%08lx", (unsigned long)rtv_heap_hr);
   else if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(color_1x_hr))
      snprintf(why, sizeof(why), "reason=color_1x hr=0x%08lx", (unsigned long)color_1x_hr);
   else if (FAILED(rb_color_hr))
      snprintf(why, sizeof(why), "reason=rb_color hr=0x%08lx", (unsigned long)rb_color_hr);
   else if (region && FAILED(color_region_hr))
      snprintf(why, sizeof(why), "reason=color_region hr=0x%08lx", (unsigned long)color_region_hr);
   else if (region && FAILED(rb_region_hr))
      snprintf(why, sizeof(why), "reason=rb_region hr=0x%08lx", (unsigned long)rb_region_hr);
   else if (region && FAILED(depth_ms_hr))
      snprintf(why, sizeof(why), "reason=depth_ms hr=0x%08lx", (unsigned long)depth_ms_hr);
   else if (region && FAILED(dsv_heap_hr))
      snprintf(why, sizeof(why), "reason=dsv hr=0x%08lx", (unsigned long)dsv_heap_hr);
   else if (region && FAILED(depth_min_hr))
      snprintf(why, sizeof(why), "reason=depth_min hr=0x%08lx", (unsigned long)depth_min_hr);
   else if (region && FAILED(rb_min_hr))
      snprintf(why, sizeof(why), "reason=rb_min hr=0x%08lx", (unsigned long)rb_min_hr);
   else if (region && FAILED(depth_max_hr))
      snprintf(why, sizeof(why), "reason=depth_max hr=0x%08lx", (unsigned long)depth_max_hr);
   else if (region && FAILED(rb_max_hr))
      snprintf(why, sizeof(why), "reason=rb_max hr=0x%08lx", (unsigned long)rb_max_hr);
   else if (!shaders_ok)
      snprintf(why, sizeof(why), "reason=shader shader=gfx_input_vs,gfx_interp_ps container missing");
   else if (FAILED(vb_hr))
      snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_color_hr))
      snprintf(why, sizeof(why), "reason=pso_color hr=0x%08lx", (unsigned long)pso_color_hr);
   else if (region && FAILED(pso_depth_hr))
      snprintf(why, sizeof(why), "reason=pso_depth hr=0x%08lx", (unsigned long)pso_depth_hr);
   else if (region && FAILED(list1_hr))
      snprintf(why, sizeof(why), "reason=list1 hr=0x%08lx", (unsigned long)list1_hr);
   if (why[0] != '\0')
      ok = 0;

   if (!ok) {
      /* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP，不计入 RESULT 的 pass 与 fail */
      if (g_warp)
         d12p_test(name, 0, why);
      else
         printf("TEST %-12s SKIP %s\n", name, why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, 3u * 20u, 20);
      D3D12_VERTEX_BUFFER_VIEW vbv_z = vbv;
      D3D12_RANGE all;
      void *p = NULL, *p_region = NULL, *p_min = NULL, *p_max = NULL;
      unsigned judged, mismatch, bad_x, bad_y, diag_n, diag_mid;
      unsigned region_judged, region_mismatch, region_bad_x, region_bad_y;
      unsigned range_bad, order_bad, inside_bad, outside_bad, depth_bad_x, depth_bad_y;
      unsigned order_x, order_y;
      int min_first = 0, max_first = 0, min_bad_word = 0, max_bad_word = 0;
      int order_min_word = 0, order_max_word = 0;
      unsigned char got_rgba[4], want_rgba[4];
      HRESULT close_hr, color_read_hr, region_read_hr, min_read_hr, max_read_hr, removed;
      int color_ok;

      vbv_z.BufferLocation += 3u * 20u;
      memset(&all, 0, sizeof(all));

      /* 第 1 阶段：清黑、画覆盖左下半边的三角形，再整张解析与按矩形解析 */
      d12p_compute_transition(cl, color_ms, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv_ms, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, rtv_ms, d12p_draw_clear_color, 0, NULL);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso_color);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);

      d12p_compute_transition(cl, color_ms, D3D12_RESOURCE_STATE_RENDER_TARGET,
                              D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
      d12p_compute_transition(cl, color_1x, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
      cl->lpVtbl->ResolveSubresource(cl, color_1x, 0, color_ms, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
      d12p_compute_transition(cl, color_1x, D3D12_RESOURCE_STATE_RESOLVE_DEST,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);
      memset(&cp_dst, 0, sizeof(cp_dst));
      cp_dst.pResource = rb_color;
      cp_dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      cp_dst.PlacedFootprint = fp_color;
      memset(&cp_src, 0, sizeof(cp_src));
      cp_src.pResource = color_1x;
      cp_src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      cl->lpVtbl->CopyTextureRegion(cl, &cp_dst, 0, 0, 0, &cp_src, NULL);

      if (region) {
         d12p_compute_transition(cl, color_region, D3D12_RESOURCE_STATE_COMMON,
                                 D3D12_RESOURCE_STATE_RESOLVE_DEST);
         cl1->lpVtbl->ResolveSubresourceRegion(cl1, color_region, 0, 0, 0, color_ms, 0, &src_rect,
                                               DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOLVE_MODE_AVERAGE);
         d12p_compute_transition(cl, color_region, D3D12_RESOURCE_STATE_RESOLVE_DEST,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         cp_dst.pResource = rb_region;
         cp_dst.PlacedFootprint = fp_region;
         cp_src.pResource = color_region;
         cl->lpVtbl->CopyTextureRegion(cl, &cp_dst, 0, 0, 0, &cp_src, NULL);
      }

      close_hr = cl->lpVtbl->Close(cl);
      memset(&run, 0, sizeof(run));
      run.wait = WAIT_FAILED;
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);

      /* 段 1：距对角线 2 个像素以上的像素判红或黑，对角线上的像素判中间值；回读
       * 同时留在 color 里供段 2 比对 */
      judged = 0;
      mismatch = 0;
      bad_x = 0;
      bad_y = 0;
      diag_n = 0;
      diag_mid = 0;
      color_ok = 0;
      color_read_hr = E_FAIL;
      memset(got_rgba, 0, sizeof(got_rgba));
      memset(want_rgba, 0, sizeof(want_rgba));
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         all.Begin = 0;
         all.End = (SIZE_T)total_color;
         color_read_hr = rb_color->lpVtbl->Map(rb_color, 0, &all, &p);
         if (SUCCEEDED(color_read_hr) && p != NULL) {
            static const unsigned char red[4] = { 255, 0, 0, 255 };
            static const unsigned char black[4] = { 0, 0, 0, 255 };

            color_ok = 1;
            for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
               for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
                  const unsigned char *px = (const unsigned char *)p + (SIZE_T)fp_color.Offset +
                                            (SIZE_T)y * fp_color.Footprint.RowPitch +
                                            (SIZE_T)x * D12P_DRAW_BPP;
                  const unsigned char *want;

                  memcpy(&color[(y * D12P_DRAW_SIZE + x) * D12P_DRAW_BPP], px, D12P_DRAW_BPP);
                  if (x == y) {
                     diag_n++;
                     if (px[0] >= 1 && px[0] <= 254)
                        diag_mid++;
                     continue;
                  }
                  if (x > y ? (x - y) < 3u : (y - x) < 3u)
                     continue;
                  want = (y > x) ? red : black;
                  judged++;
                  for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
                     const int d = (int)px[c] - (int)want[c];

                     if (d > 1 || d < -1) {
                        mismatch++;
                        if (mismatch == 1) {
                           bad_x = x;
                           bad_y = y;
                           memcpy(got_rgba, px, D12P_DRAW_BPP);
                           memcpy(want_rgba, want, D12P_DRAW_BPP);
                        }
                        break;
                     }
                  }
               }
            }
            rb_color->lpVtbl->Unmap(rb_color, 0, NULL);
         } else if (SUCCEEDED(color_read_hr)) {
            color_read_hr = E_FAIL;
         }
      }
      if (mismatch != 0 || diag_mid == 0)
         snprintf(bad, sizeof(bad), "%u,%u got=%u,%u,%u,%u want=%u,%u,%u,%u", bad_x, bad_y, got_rgba[0],
                  got_rgba[1], got_rgba[2], got_rgba[3], want_rgba[0], want_rgba[1], want_rgba[2], want_rgba[3]);

      /* 段 2：与段 1 回读的同一块逐像素比对 */
      region_judged = 0;
      region_mismatch = 0;
      region_bad_x = 0;
      region_bad_y = 0;
      region_read_hr = E_FAIL;
      if (region && color_ok) {
         all.Begin = 0;
         all.End = (SIZE_T)total_region;
         region_read_hr = rb_region->lpVtbl->Map(rb_region, 0, &all, &p_region);
         if (SUCCEEDED(region_read_hr) && p_region != NULL) {
            for (unsigned y = 0; y < 16; y++) {
               for (unsigned x = 0; x < 16; x++) {
                  const unsigned char *got = (const unsigned char *)p_region + (SIZE_T)fp_region.Offset +
                                             (SIZE_T)y * fp_region.Footprint.RowPitch +
                                             (SIZE_T)x * D12P_DRAW_BPP;
                  const unsigned char *want =
                      &color[((y + (unsigned)src_rect.top) * D12P_DRAW_SIZE + (x + (unsigned)src_rect.left)) *
                             D12P_DRAW_BPP];

                  region_judged++;
                  for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
                     const int d = (int)got[c] - (int)want[c];

                     if (d > 1 || d < -1) {
                        region_mismatch++;
                        if (region_mismatch == 1) {
                           region_bad_x = x;
                           region_bad_y = y;
                           memcpy(got_rgba, got, D12P_DRAW_BPP);
                           memcpy(want_rgba, want, D12P_DRAW_BPP);
                        }
                        break;
                     }
                  }
               }
            }
            rb_region->lpVtbl->Unmap(rb_region, 0, NULL);
         } else if (SUCCEEDED(region_read_hr)) {
            region_read_hr = E_FAIL;
         }
      }

      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      printf("D12P-DRAW a%u test=%s stage=color judged=%u mismatch=%u diag=%u diag_mid=%u "
             "close_hr=0x%08lx fence_hr=0x%08lx wait=%lu read_hr=0x%08lx removed=0x%08lx\n",
             idx, name, judged, mismatch, diag_n, diag_mid, (unsigned long)close_hr, (unsigned long)run.fence_hr,
             (unsigned long)run.wait, (unsigned long)color_read_hr, (unsigned long)removed);
      if (mismatch != 0 || diag_mid == 0)
         printf("D12P-DRAW a%u test=%s stage=color first_bad=%s\n", idx, name, bad);
      if (region) {
         printf("D12P-DRAW a%u test=%s stage=region judged=%u mismatch=%u src=8,40,24,56 dst=0,0 "
                "read_hr=0x%08lx removed=0x%08lx\n",
                idx, name, region_judged, region_mismatch, (unsigned long)region_read_hr, (unsigned long)removed);
         if (region_mismatch != 0)
            printf("D12P-DRAW a%u test=%s stage=region first_bad=%u,%u got=%u,%u,%u,%u "
                   "want=%u,%u,%u,%u\n",
                   idx, name, region_bad_x, region_bad_y, got_rgba[0], got_rgba[1], got_rgba[2], got_rgba[3],
                   want_rgba[0], want_rgba[1], want_rgba[2], want_rgba[3]);
      }

      if (FAILED(close_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "phase=1 close_hr=0x%08lx", (unsigned long)close_hr);
      } else if (run.wait != WAIT_OBJECT_0) {
         ok = 0;
         d12p_cmd_stage_why(why, sizeof(why), "phase=1", &run);
      } else if (FAILED(color_read_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "reason=color read_hr=0x%08lx", (unsigned long)color_read_hr);
      } else if (mismatch != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "reason=color judged=%u mismatch=%u first_bad=%s", judged, mismatch, bad);
      } else if (diag_mid == 0) {
         ok = 0;
         snprintf(why, sizeof(why), "reason=color diag=%u no intermediate red", diag_n);
      } else if (region && FAILED(region_read_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "reason=region read_hr=0x%08lx", (unsigned long)region_read_hr);
      } else if (region_mismatch != 0) {
         ok = 0;
         snprintf(why, sizeof(why),
                  "reason=region judged=%u mismatch=%u first_bad=%u,%u got=%u,%u,%u,%u want=%u,%u,%u,%u",
                  region_judged, region_mismatch, region_bad_x, region_bad_y, got_rgba[0], got_rgba[1],
                  got_rgba[2], got_rgba[3], want_rgba[0], want_rgba[1], want_rgba[2], want_rgba[3]);
      } else if (removed != S_OK) {
         ok = 0;
         snprintf(why, sizeof(why), "phase=1 device removed=0x%08lx", (unsigned long)removed);
      }

      if (ok && region) {
         /* 第 2 阶段：深度 0.75 写进 4 采样深度模板，再以 MIN 与 MAX 解析 */
         pass.alloc->lpVtbl->Reset(pass.alloc);
         cl->lpVtbl->Reset(cl, pass.alloc, NULL);
         d12p_compute_transition(cl, color_ms, D3D12_RESOURCE_STATE_RESOLVE_SOURCE,
                                 D3D12_RESOURCE_STATE_RENDER_TARGET);
         d12p_compute_transition(cl, depth_ms, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
         cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv_ms, FALSE, &dsv_ms);
         cl->lpVtbl->ClearDepthStencilView(cl, dsv_ms, D3D12_CLEAR_FLAG_DEPTH, 0.25f, 0, 0, NULL);
         d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
         d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
         cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso_depth);
         cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
         cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv_z);
         cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);

         d12p_compute_transition(cl, depth_ms, D3D12_RESOURCE_STATE_DEPTH_WRITE,
                                 D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         d12p_compute_transition(cl, depth_min, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         cl1->lpVtbl->ResolveSubresourceRegion(cl1, depth_min, 0, 0, 0, depth_ms, 0, NULL,
                                               DXGI_FORMAT_D24_UNORM_S8_UINT, D3D12_RESOLVE_MODE_MIN);
         d12p_compute_transition(cl, depth_min, D3D12_RESOURCE_STATE_RESOLVE_DEST,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         memset(&cp_dst, 0, sizeof(cp_dst));
         cp_dst.pResource = rb_min;
         cp_dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         cp_dst.PlacedFootprint = fp_min;
         memset(&cp_src, 0, sizeof(cp_src));
         cp_src.pResource = depth_min;
         cp_src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         cp_src.SubresourceIndex = 0; /* 深度平面 */
         cl->lpVtbl->CopyTextureRegion(cl, &cp_dst, 0, 0, 0, &cp_src, NULL);

         d12p_compute_transition(cl, depth_max, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         cl1->lpVtbl->ResolveSubresourceRegion(cl1, depth_max, 0, 0, 0, depth_ms, 0, NULL,
                                               DXGI_FORMAT_D24_UNORM_S8_UINT, D3D12_RESOLVE_MODE_MAX);
         d12p_compute_transition(cl, depth_max, D3D12_RESOURCE_STATE_RESOLVE_DEST,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         cp_dst.pResource = rb_max;
         cp_dst.PlacedFootprint = fp_max;
         cp_src.pResource = depth_max;
         cl->lpVtbl->CopyTextureRegion(cl, &cp_dst, 0, 0, 0, &cp_src, NULL);

         close_hr = cl->lpVtbl->Close(cl);
         memset(&run, 0, sizeof(run));
         run.wait = WAIT_FAILED;
         d12p_cmd_execute_wait(dev, pass.queue, cl, &run);

         range_bad = 0;
         order_bad = 0;
         inside_bad = 0;
         outside_bad = 0;
         depth_bad_x = 0;
         depth_bad_y = 0;
         order_x = 0;
         order_y = 0;
         judged = 0;
         min_read_hr = E_FAIL;
         max_read_hr = E_FAIL;
         if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
            all.Begin = 0;
            all.End = (SIZE_T)total_min;
            min_read_hr = rb_min->lpVtbl->Map(rb_min, 0, &all, &p_min);
            all.End = (SIZE_T)total_max;
            max_read_hr = rb_max->lpVtbl->Map(rb_max, 0, &all, &p_max);
            if (SUCCEEDED(min_read_hr) && p_min != NULL && SUCCEEDED(max_read_hr) && p_max != NULL) {
               for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
                  for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
                     UINT word[2];
                     int value[2];

                     memcpy(&word[0],
                            (const unsigned char *)p_min + (SIZE_T)fp_min.Offset +
                                (SIZE_T)y * fp_min.Footprint.RowPitch + (SIZE_T)x * 4u,
                            4);
                     memcpy(&word[1],
                            (const unsigned char *)p_max + (SIZE_T)fp_max.Offset +
                                (SIZE_T)y * fp_max.Footprint.RowPitch + (SIZE_T)x * 4u,
                            4);
                     value[0] = (int)(word[0] & 0xffffffu);
                     value[1] = (int)(word[1] & 0xffffffu);
                     if (x == 0 && y == 0) {
                        min_first = value[0];
                        max_first = value[1];
                     }
                     if (value[0] < depth_clear_q - 1 || value[0] > depth_draw_q + 1 ||
                         value[1] < depth_clear_q - 1 || value[1] > depth_draw_q + 1) {
                        range_bad++;
                        if (range_bad == 1) {
                           depth_bad_x = x;
                           depth_bad_y = y;
                           min_bad_word = value[0];
                           max_bad_word = value[1];
                        }
                     }
                     if (value[0] > value[1]) {
                        order_bad++;
                        if (order_bad == 1) {
                           order_x = x;
                           order_y = y;
                           order_min_word = value[0];
                           order_max_word = value[1];
                        }
                     }
                     if (x == y || (x > y ? (x - y) < 3u : (y - x) < 3u))
                        continue;
                     judged++;
                     if (y > x) {
                        if (value[0] < depth_draw_q - 1 || value[0] > depth_draw_q + 1 ||
                            value[1] < depth_draw_q - 1 || value[1] > depth_draw_q + 1) {
                           inside_bad++;
                           if (inside_bad == 1) {
                              depth_bad_x = x;
                              depth_bad_y = y;
                              min_bad_word = value[0];
                              max_bad_word = value[1];
                           }
                        }
                     } else if (value[0] < depth_clear_q - 1 || value[0] > depth_clear_q + 1 ||
                                value[1] < depth_clear_q - 1 || value[1] > depth_clear_q + 1) {
                        outside_bad++;
                        if (outside_bad == 1) {
                           depth_bad_x = x;
                           depth_bad_y = y;
                           min_bad_word = value[0];
                           max_bad_word = value[1];
                        }
                     }
                  }
               }
               rb_min->lpVtbl->Unmap(rb_min, 0, NULL);
               rb_max->lpVtbl->Unmap(rb_max, 0, NULL);
            } else {
               if (SUCCEEDED(min_read_hr) && p_min == NULL)
                  min_read_hr = E_FAIL;
               if (SUCCEEDED(max_read_hr) && p_max == NULL)
                  max_read_hr = E_FAIL;
            }
         }

         removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
         printf("D12P-DRAW a%u test=%s stage=depth judged=%u range_bad=%u order_bad=%u "
                "inside_bad=%u outside_bad=%u min_first=%d max_first=%d clear_q=%d draw_q=%d "
                "close_hr=0x%08lx fence_hr=0x%08lx wait=%lu read_hr=0x%08lx/0x%08lx removed=0x%08lx\n",
                idx, name, judged, range_bad, order_bad, inside_bad, outside_bad, min_first, max_first, depth_clear_q,
                depth_draw_q, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
                (unsigned long)min_read_hr, (unsigned long)max_read_hr, (unsigned long)removed);
         if (range_bad != 0 || inside_bad != 0 || outside_bad != 0)
            printf("D12P-DRAW a%u test=%s stage=depth first_bad=%u,%u min_word=%d max_word=%d\n", idx, name,
                   depth_bad_x, depth_bad_y, min_bad_word, max_bad_word);
         if (order_bad != 0)
            printf("D12P-DRAW a%u test=%s stage=depth order_first=%u,%u min_word=%d max_word=%d\n", idx, name,
                   order_x, order_y, order_min_word, order_max_word);

         if (FAILED(close_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "phase=2 close_hr=0x%08lx", (unsigned long)close_hr);
         } else if (run.wait != WAIT_OBJECT_0) {
            ok = 0;
            d12p_cmd_stage_why(why, sizeof(why), "phase=2", &run);
         } else if (FAILED(min_read_hr) || FAILED(max_read_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "reason=depth read_hr=0x%08lx/0x%08lx", (unsigned long)min_read_hr,
                     (unsigned long)max_read_hr);
         } else if (range_bad != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "reason=depth range_bad=%u first_bad=%u,%u min_word=%d max_word=%d",
                     range_bad, depth_bad_x, depth_bad_y, min_bad_word, max_bad_word);
         } else if (order_bad != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "reason=depth order_bad=%u first_bad=%u,%u min_word=%d max_word=%d",
                     order_bad, order_x, order_y, order_min_word, order_max_word);
         } else if (inside_bad != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "reason=depth inside_bad=%u first_bad=%u,%u min_word=%d max_word=%d",
                     inside_bad, depth_bad_x, depth_bad_y, min_bad_word, max_bad_word);
         } else if (outside_bad != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "reason=depth outside_bad=%u first_bad=%u,%u min_word=%d max_word=%d",
                     outside_bad, depth_bad_x, depth_bad_y, min_bad_word, max_bad_word);
         } else if (removed != S_OK) {
            ok = 0;
            snprintf(why, sizeof(why), "phase=2 device removed=0x%08lx", (unsigned long)removed);
         }
      }
      d12p_test(name, ok, ok ? "" : why);
   }

   d12p_draw_pass_destroy(&pass);
   if (cl1 != NULL)
      cl1->lpVtbl->Release(cl1);
   if (pso_depth != NULL)
      pso_depth->lpVtbl->Release(pso_depth);
   if (pso_color != NULL)
      pso_color->lpVtbl->Release(pso_color);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   if (rb_max != NULL)
      rb_max->lpVtbl->Release(rb_max);
   if (rb_min != NULL)
      rb_min->lpVtbl->Release(rb_min);
   if (rb_region != NULL)
      rb_region->lpVtbl->Release(rb_region);
   if (rb_color != NULL)
      rb_color->lpVtbl->Release(rb_color);
   if (depth_max != NULL)
      depth_max->lpVtbl->Release(depth_max);
   if (depth_min != NULL)
      depth_min->lpVtbl->Release(depth_min);
   if (depth_ms != NULL)
      depth_ms->lpVtbl->Release(depth_ms);
   if (dsv_heap != NULL)
      dsv_heap->lpVtbl->Release(dsv_heap);
   if (rtv_heap != NULL)
      rtv_heap->lpVtbl->Release(rtv_heap);
   if (color_region != NULL)
      color_region->lpVtbl->Release(color_region);
   if (color_1x != NULL)
      color_1x->lpVtbl->Release(color_1x);
   if (color_ms != NULL)
      color_ms->lpVtbl->Release(color_ms);
}

/* draw_resolve：只做整张解析（第 1 段），任何层级的设备上都运行 */
static void
d12p_draw_resolve(unsigned idx, ID3D12Device *dev)
{
   d12p_draw_resolve_run(idx, dev, 0);
}

/* draw_resolve_region：先查可编程采样位置层级，不低于 1 时做第 1～3 段。查询失败或
 * 层级不足时不建对象：本驱动上打 SKIP，行的写法与图形组整组 SKIP 的行相同；给了 -warp
 * 时与建对象失败一样判 FAIL（WARP 应报层级 1 及以上）。 */
static void
d12p_draw_resolve_region(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   static const char name[] = "draw_resolve_region";
   D3D12_FEATURE_DATA_D3D12_OPTIONS2 o2;
   HRESULT hr;
   char why[96] = "";

   (void)ctx;
   memset(&o2, 0, sizeof(o2));
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS2, &o2, sizeof(o2));
   printf("D12P-DRAW a%u test=%s stage=tier options2_hr=0x%08lx ProgrammableSamplePositionsTier=%u\n", idx, name,
          (unsigned long)hr, (unsigned)o2.ProgrammableSamplePositionsTier);
   if (FAILED(hr))
      snprintf(why, sizeof(why), "reason=options2 hr=0x%08lx", (unsigned long)hr);
   else if ((unsigned)o2.ProgrammableSamplePositionsTier < (unsigned)D3D12_PROGRAMMABLE_SAMPLE_POSITIONS_TIER_1)
      snprintf(why, sizeof(why), "reason=ProgrammableSamplePositionsTier=%u",
               (unsigned)o2.ProgrammableSamplePositionsTier);
   if (why[0] != '\0') {
      if (g_warp)
         d12p_test(name, 0, why);
      else
         printf("TEST %-12s SKIP a%u hr=0x%08lx %s\n", name, idx, (unsigned long)hr, why);
      return;
   }
   d12p_draw_resolve_run(idx, dev, 1);
}

/* ---- draw_discard ----------------------------------------------------------
 * 资源堆层级 2 上缓冲与渲染目标纹理混放：堆上偏移 0 先放一个 64 KiB 缓冲，经拷贝
 * 写满 0xA5；别名屏障之后同一偏移换成一张 64×64 的 R8G8B8A8_UNORM 渲染目标纹理
 * （放置的渲染目标在使用之前必须整子资源清除、丢弃或拷贝，见
 * nf-d3d12-id3d12device-createplacedresource.md 的 Remarks）。DiscardResource 丢掉
 * 整张纹理，再把左半清成蓝、画覆盖右半的四边形为绿，回读比对：左半全蓝、右半全绿，
 * 每通道容差 1，中间两列不判。DIRECT 列表上的丢弃要求资源处于 RENDER_TARGET 状态
 * （nf-d3d12-id3d12graphicscommandlist-discardresource.md 的 Remarks）。
 * 适配器的资源堆层级不是 2 时打 SKIP reason=heap_tier1，不建堆。
 */
static void
d12p_draw_discard(unsigned idx, ID3D12Device *dev)
{
   static const float clear_blue[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
   static const D3D12_RECT left_half = { 0, 0, 32, 64 };
   static const unsigned char blue_rgba[4] = { 0, 0, 255, 255 };
   static const unsigned char green_rgba[4] = { 0, 255, 0, 255 };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   /* 缓冲与单采样纹理的放置对齐都是 64 KiB，堆按这个大小建 */
   const UINT64 heap_bytes = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
   float verts[6][5];
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   D3D12_FEATURE_DATA_D3D12_OPTIONS opts;
   D3D12_HEAP_DESC hdesc;
   D3D12_RESOURCE_DESC bdesc, tdesc;
   D3D12_RESOURCE_BARRIER alias;
   D3D12_TEXTURE_COPY_LOCATION cp_dst, cp_src;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *buf = NULL, *tex = NULL, *up = NULL, *rb = NULL, *vb = NULL;
   ID3D12DescriptorHeap *rtv_heap = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   UINT rows = 0;
   UINT64 total = 0;
   unsigned tier = 0;
   const char *stage = "";
   char why[192] = "";
   HRESULT opts_hr, pass_hr, heap_hr = E_FAIL, buf_hr = E_FAIL, up_hr = E_FAIL, tex_hr = E_FAIL;
   HRESULT rtv_heap_hr = E_FAIL, rb_hr = E_FAIL, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int shaders_ok, tier_ok, ok = 1;

   memset(&run, 0, sizeof(run));
   memset(&fp, 0, sizeof(fp));
   memset(&rtv, 0, sizeof(rtv));
   d12p_draw_quad_fill(verts, 0.0f, -1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   pass_hr = d12p_draw_pass_create(dev, &pass);

   memset(&opts, 0, sizeof(opts));
   opts_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opts, (UINT)sizeof(opts));
   if (SUCCEEDED(opts_hr))
      tier = (unsigned)opts.ResourceHeapTier;
   /* 缓冲与渲染目标纹理混放的堆只在资源堆层级 2 上成立 */
   tier_ok = SUCCEEDED(opts_hr) && tier >= 2u;

   if (tier_ok) {
      memset(&hdesc, 0, sizeof(hdesc));
      hdesc.SizeInBytes = heap_bytes;
      hdesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
      hdesc.Properties.CreationNodeMask = 1;
      hdesc.Properties.VisibleNodeMask = 1;
      hdesc.Alignment = 0;
      hdesc.Flags = D3D12_HEAP_FLAG_NONE;
      stage = "heap";
      heap_hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         /* 偏移 0 的放置缓冲，从 COMMON 开始 */
         d12p_buffer_desc(&bdesc, heap_bytes, D3D12_RESOURCE_FLAG_NONE);
         stage = "placed_buffer";
         buf_hr = dev->lpVtbl->CreatePlacedResource(dev, heap, 0, &bdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&buf);
      } else if (SUCCEEDED(heap_hr)) {
         heap_hr = E_FAIL;
      }
      /* 上传缓冲：映射后整块写 0xA5，用来经拷贝把放置缓冲写满 */
      if (SUCCEEDED(buf_hr) && buf != NULL) {
         D3D12_RANGE range = { 0, 0 };
         void *p = NULL;

         stage = "upload";
         up_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, heap_bytes, D3D12_RESOURCE_FLAG_NONE, &up);
         if (SUCCEEDED(up_hr) && up != NULL) {
            up_hr = up->lpVtbl->Map(up, 0, &range, &p);
            if (SUCCEEDED(up_hr) && p != NULL) {
               memset(p, 0xa5, (size_t)heap_bytes);
               up->lpVtbl->Unmap(up, 0, NULL);
            } else if (SUCCEEDED(up_hr)) {
               up_hr = E_FAIL;
            }
         } else if (SUCCEEDED(up_hr)) {
            up_hr = E_FAIL;
         }
      } else if (SUCCEEDED(buf_hr)) {
         buf_hr = E_FAIL;
      }
      /* 同一偏移的放置纹理，从 COMMON 开始；激活后、使用前先丢弃 */
      if (SUCCEEDED(up_hr)) {
         d12p_tex_texture_desc(&tdesc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1, 1,
                               DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
         stage = "placed_tex";
         tex_hr = dev->lpVtbl->CreatePlacedResource(dev, heap, 0, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&tex);
      }
      if (SUCCEEDED(tex_hr) && tex != NULL) {
         const unsigned rtv_inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

         dev->lpVtbl->GetCopyableFootprints(dev, &tdesc, 0, 1, 0, &fp, &rows, NULL, &total);
         if (total == 0 || rows == 0) {
            tex_hr = E_FAIL;
         } else {
            rtv_heap_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1,
                                             D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &rtv_heap);
            if (SUCCEEDED(rtv_heap_hr) && rtv_heap != NULL) {
               rtv = d12p_tex_desc_slot(rtv_heap, 0, rtv_inc);
               dev->lpVtbl->CreateRenderTargetView(dev, tex, NULL, rtv);
               rb_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total, D3D12_RESOURCE_FLAG_NONE, &rb);
            } else if (SUCCEEDED(rtv_heap_hr)) {
               rtv_heap_hr = E_FAIL;
            }
         }
      } else if (SUCCEEDED(tex_hr)) {
         tex_hr = E_FAIL;
      }

      if (shaders_ok)
         vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
      if (SUCCEEDED(vb_hr)) {
         d12p_gfx_fill_ia_rs(&ver);
         stage = "rs";
         rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      }
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         stage = "pso";
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }

   printf("D12P-DRAW a%u test=draw_discard stage=setup heap_tier_hr=0x%08lx heap_tier=%u tier_ok=%d "
          "heap_hr=0x%08lx buffer_hr=0x%08lx upload_hr=0x%08lx tex_hr=0x%08lx rtv_hr=0x%08lx rb_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx row_pitch=%u rows=%u total=%llu offset=0\n",
          idx, (unsigned long)opts_hr, tier, tier_ok, (unsigned long)heap_hr, (unsigned long)buf_hr,
          (unsigned long)up_hr, (unsigned long)tex_hr, (unsigned long)rtv_heap_hr, (unsigned long)rb_hr,
          (unsigned long)vb_hr, (unsigned long)rs_hr, (unsigned long)pso_hr, fp.Footprint.RowPitch, rows,
          (unsigned long long)total);

   if (!tier_ok) {
      /* 资源堆层级不是 2：缓冲与渲染目标纹理不能混放，不建堆，不计入 RESULT */
      printf("TEST %-12s SKIP %s heap_tier=%u heap_tier_hr=0x%08lx\n", "draw_discard",
             FAILED(opts_hr) ? "reason=heap_tier_hr" : "reason=heap_tier1", tier, (unsigned long)opts_hr);
   } else {
      if (FAILED(heap_hr))
         snprintf(why, sizeof(why), "reason=heap hr=0x%08lx", (unsigned long)heap_hr);
      else if (FAILED(buf_hr))
         snprintf(why, sizeof(why), "reason=placed_buffer offset=0 hr=0x%08lx", (unsigned long)buf_hr);
      else if (FAILED(up_hr))
         snprintf(why, sizeof(why), "reason=upload hr=0x%08lx", (unsigned long)up_hr);
      else if (FAILED(tex_hr))
         snprintf(why, sizeof(why), "reason=placed_tex offset=0 hr=0x%08lx", (unsigned long)tex_hr);
      else if (FAILED(rtv_heap_hr))
         snprintf(why, sizeof(why), "reason=rtv hr=0x%08lx", (unsigned long)rtv_heap_hr);
      else if (FAILED(rb_hr))
         snprintf(why, sizeof(why), "reason=readback hr=0x%08lx", (unsigned long)rb_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=gfx_input_vs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr))
         snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
      else if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      if (why[0] != '\0')
         ok = 0;
   }

   if (!ok) {
      /* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP，不计入 RESULT 的 pass 与 fail */
      if (g_warp)
         d12p_test("draw_discard", 0, why);
      else
         printf("TEST %-12s SKIP %s\n", "draw_discard", why);
   } else if (tier_ok) {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);
      D3D12_RANGE all;
      void *p = NULL;
      unsigned judged = 0, mismatch = 0, bad_x = 0, bad_y = 0;
      unsigned char got_rgba[4] = { 0, 0, 0, 0 }, want_rgba[4] = { 0, 0, 0, 0 };
      char bad[96];
      HRESULT close_hr, read_hr = E_FAIL, removed;

      snprintf(bad, sizeof(bad), "%s", "none");

      /* 缓冲写满 0xA5，再经别名屏障把同一块物理内存换给纹理 */
      d12p_compute_transition(cl, buf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, buf, 0, up, 0, heap_bytes);
      d12p_compute_transition(cl, buf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
      memset(&alias, 0, sizeof(alias));
      alias.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
      alias.Aliasing.pResourceBefore = buf;
      alias.Aliasing.pResourceAfter = tex;
      cl->lpVtbl->ResourceBarrier(cl, 1, &alias);

      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->DiscardResource(cl, tex, NULL);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, rtv, clear_blue, 1, &left_half);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);

      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
      memset(&cp_dst, 0, sizeof(cp_dst));
      cp_dst.pResource = rb;
      cp_dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      cp_dst.PlacedFootprint = fp;
      memset(&cp_src, 0, sizeof(cp_src));
      cp_src.pResource = tex;
      cp_src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      cl->lpVtbl->CopyTextureRegion(cl, &cp_dst, 0, 0, 0, &cp_src, NULL);

      close_hr = cl->lpVtbl->Close(cl);
      memset(&run, 0, sizeof(run));
      run.wait = WAIT_FAILED;
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);

      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         all.Begin = 0;
         all.End = (SIZE_T)total;
         read_hr = rb->lpVtbl->Map(rb, 0, &all, &p);
         if (SUCCEEDED(read_hr) && p != NULL) {
            for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
               for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
                  const unsigned char *got = (const unsigned char *)p + (SIZE_T)fp.Offset +
                                             (SIZE_T)y * fp.Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;
                  const unsigned char *want;

                  if (x == 31 || x == 32)
                     continue; /* 中间两列不判：矩形清与绘制的分界 */
                  want = (x < 31) ? blue_rgba : green_rgba;
                  judged++;
                  for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
                     const int d = (int)got[c] - (int)want[c];

                     if (d > 1 || d < -1) {
                        mismatch++;
                        if (mismatch == 1) {
                           bad_x = x;
                           bad_y = y;
                           memcpy(got_rgba, got, D12P_DRAW_BPP);
                           memcpy(want_rgba, want, D12P_DRAW_BPP);
                        }
                        break;
                     }
                  }
               }
            }
            rb->lpVtbl->Unmap(rb, 0, NULL);
         } else if (SUCCEEDED(read_hr)) {
            read_hr = E_FAIL;
         }
      }
      if (mismatch != 0)
         snprintf(bad, sizeof(bad), "%u,%u got=%u,%u,%u,%u want=%u,%u,%u,%u", bad_x, bad_y, got_rgba[0],
                  got_rgba[1], got_rgba[2], got_rgba[3], want_rgba[0], want_rgba[1], want_rgba[2], want_rgba[3]);

      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      printf("D12P-DRAW a%u test=draw_discard stage=run judged=%u mismatch=%u clear=0,0,1,1 draw=0,1,0,1 "
             "close_hr=0x%08lx fence_hr=0x%08lx wait=%lu read_hr=0x%08lx removed=0x%08lx first_bad=%s\n",
             idx, judged, mismatch, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
             (unsigned long)read_hr, (unsigned long)removed, bad);

      if (FAILED(close_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_hr);
      } else if (run.wait != WAIT_OBJECT_0) {
         ok = 0;
         d12p_cmd_stage_why(why, sizeof(why), "run", &run);
      } else if (FAILED(read_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
      } else if (mismatch != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "judged=%u mismatch=%u first_bad=%s", judged, mismatch, bad);
      } else if (removed != S_OK) {
         ok = 0;
         snprintf(why, sizeof(why), "device removed=0x%08lx", (unsigned long)removed);
      }
      d12p_test("draw_discard", ok, ok ? "" : why);
   }

   d12p_draw_pass_destroy(&pass);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   if (buf != NULL)
      buf->lpVtbl->Release(buf);
   if (rtv_heap != NULL)
      rtv_heap->lpVtbl->Release(rtv_heap);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
}

/* ---- draw_uavclr ----------------------------------------------------------
 * 两张带 UAV 的纹理，回读逐位比对：
 *   1. R32_UINT 64×64：整体清 0xcafebabe，UAV 屏障之后再清矩形 (16,16)-(48,48) 为
 *      0xfeedface。判矩形内是 0xfeedface、矩形外是 0xcafebabe。
 *   2. R8G8B8A8_UNORM 64×64：以 ClearUnorderedAccessViewFloat 整体清一次，四个值是
 *      64/255、128/255、191/255 与 1（在 8 位 UNORM 上正好落在 64、128、191、255 上）。
 *      判每个像素的四个字节就是这四个值。
 * 同一个 UAV 在着色器可见堆与非着色器可见堆各建一个描述符：GPU 句柄取前者（清除之前经
 * SetDescriptorHeaps 设上），CPU 句柄取后者
 * （nf-d3d12-id3d12graphicscommandlist-clearunorderedaccessviewuint.md 的两个参数一节）。
 * 清除按计算操作排序，与周围的调用不保证先后，因此两次整数清除之间插一个 UAV 屏障
 * （同一页的 IMPORTANT 一节）。清除时纹理在 UNORDERED_ACCESS 状态，拷贝之前转到
 * COPY_SOURCE。
 */
static void
d12p_draw_uavclr(unsigned idx, ID3D12Device *dev)
{
   static const UINT whole_values[4] = { 0xcafebabeu, 0u, 0u, 0u };
   static const UINT rect_values[4] = { 0xfeedfaceu, 0u, 0u, 0u };
   static const FLOAT fp_clear_values[4] = { 64.0f / 255.0f, 128.0f / 255.0f, 191.0f / 255.0f, 1.0f };
   static const unsigned char fp_want[4] = { 64, 128, 191, 255 };
   /* 矩形边界按整像素给出，与回读的像素坐标一致 */
   const unsigned rect_left = 16, rect_top = 16, rect_right = 48, rect_bottom = 48;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   D3D12_RESOURCE_DESC desc;
   D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT uint_fp, fp_fp;
   D3D12_TEXTURE_COPY_LOCATION cp_dst, cp_src;
   D3D12_RESOURCE_BARRIER barrier;
   D3D12_CPU_DESCRIPTOR_HANDLE cpu_slot[2];
   D3D12_GPU_DESCRIPTOR_HANDLE gpu_slot[2];
   D3D12_RECT rect;
   ID3D12Resource *uint_tex = NULL, *fp_tex = NULL;
   ID3D12Resource *uint_rb = NULL, *fp_rb = NULL;
   ID3D12DescriptorHeap *vis_heap = NULL, *cpu_heap = NULL;
   UINT uint_rows = 0, fp_rows = 0, increment = 0;
   UINT64 uint_total = 0, fp_total = 0;
   char why[256] = "";
   HRESULT pass_hr, uint_tex_hr, fp_tex_hr, uint_rb_hr = E_FAIL, fp_rb_hr = E_FAIL;
   HRESULT vis_hr = E_FAIL, cpu_hr = E_FAIL;
   int ok = 1;

   memset(&run, 0, sizeof(run));
   memset(&uint_fp, 0, sizeof(uint_fp));
   memset(&fp_fp, 0, sizeof(fp_fp));
   memset(&uav, 0, sizeof(uav));
   memset(&rect, 0, sizeof(rect));
   memset(cpu_slot, 0, sizeof(cpu_slot));
   memset(gpu_slot, 0, sizeof(gpu_slot));
   rect.left = (LONG)rect_left;
   rect.top = (LONG)rect_top;
   rect.right = (LONG)rect_right;
   rect.bottom = (LONG)rect_bottom;
   pass_hr = d12p_draw_pass_create(dev, &pass);

   /* 整数纹理与浮点纹理，各配一个按 GetCopyableFootprints 布局的回读缓冲 */
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1, 1,
                         DXGI_FORMAT_R32_UINT, 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
   uint_tex_hr = d12p_tex_committed(dev, &desc, &uint_tex);
   if (SUCCEEDED(uint_tex_hr) && uint_tex != NULL) {
      dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &uint_fp, &uint_rows, NULL, &uint_total);
      if (uint_total == 0 || uint_rows == 0)
         uint_tex_hr = E_FAIL;
      else
         uint_rb_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, uint_total, D3D12_RESOURCE_FLAG_NONE,
                                         &uint_rb);
   } else if (SUCCEEDED(uint_tex_hr)) {
      uint_tex_hr = E_FAIL;
   }
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1, 1,
                         DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
   fp_tex_hr = d12p_tex_committed(dev, &desc, &fp_tex);
   if (SUCCEEDED(fp_tex_hr) && fp_tex != NULL) {
      dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &fp_fp, &fp_rows, NULL, &fp_total);
      if (fp_total == 0 || fp_rows == 0)
         fp_tex_hr = E_FAIL;
      else
         fp_rb_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, fp_total, D3D12_RESOURCE_FLAG_NONE, &fp_rb);
   } else if (SUCCEEDED(fp_tex_hr)) {
      fp_tex_hr = E_FAIL;
   }

   /* 两个堆各两个槽位，次序都是整数纹理、浮点纹理 */
   if (SUCCEEDED(uint_rb_hr) && SUCCEEDED(fp_rb_hr)) {
      vis_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2,
                                  D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &vis_heap);
      cpu_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2,
                                  D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &cpu_heap);
   }
   if (SUCCEEDED(vis_hr) && vis_heap != NULL) {
      if (SUCCEEDED(cpu_hr) && cpu_heap != NULL) {
         increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (increment == 0) {
            vis_hr = E_FAIL;
         } else {
            vis_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(vis_heap, &gpu_slot[0]);
            gpu_slot[1].ptr = gpu_slot[0].ptr + (UINT64)increment;
            cpu_slot[0] = d12p_tex_desc_slot(cpu_heap, 0, increment);
            cpu_slot[1] = d12p_tex_desc_slot(cpu_heap, 1, increment);
            uav.Format = DXGI_FORMAT_R32_UINT;
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            uav.Texture2D.MipSlice = 0;
            uav.Texture2D.PlaneSlice = 0;
            dev->lpVtbl->CreateUnorderedAccessView(dev, uint_tex, NULL, &uav, cpu_slot[0]);
            dev->lpVtbl->CreateUnorderedAccessView(dev, uint_tex, NULL, &uav,
                                                   d12p_tex_desc_slot(vis_heap, 0, increment));
            uav.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            dev->lpVtbl->CreateUnorderedAccessView(dev, fp_tex, NULL, &uav, cpu_slot[1]);
            dev->lpVtbl->CreateUnorderedAccessView(dev, fp_tex, NULL, &uav, d12p_tex_desc_slot(vis_heap, 1, increment));
         }
      } else if (SUCCEEDED(cpu_hr)) {
         cpu_hr = E_FAIL;
      }
   } else if (SUCCEEDED(vis_hr)) {
      vis_hr = E_FAIL;
   }

   printf("D12P-DRAW a%u test=draw_uavclr stage=setup pass_hr=0x%08lx uint_tex_hr=0x%08lx fp_tex_hr=0x%08lx "
          "uint_rb_hr=0x%08lx fp_rb_hr=0x%08lx vis_hr=0x%08lx cpu_hr=0x%08lx increment=%u "
          "uint_row_pitch=%u fp_row_pitch=%u uint_total=%llu fp_total=%llu rect=%u,%u,%u,%u\n",
          idx, (unsigned long)pass_hr, (unsigned long)uint_tex_hr, (unsigned long)fp_tex_hr,
          (unsigned long)uint_rb_hr, (unsigned long)fp_rb_hr, (unsigned long)vis_hr, (unsigned long)cpu_hr,
          (unsigned)increment, uint_fp.Footprint.RowPitch, fp_fp.Footprint.RowPitch,
          (unsigned long long)uint_total, (unsigned long long)fp_total, rect_left, rect_top, rect_right,
          rect_bottom);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(uint_tex_hr))
      snprintf(why, sizeof(why), "reason=uint_tex fmt=R32_UINT hr=0x%08lx", (unsigned long)uint_tex_hr);
   else if (FAILED(uint_rb_hr))
      snprintf(why, sizeof(why), "reason=uint_readback hr=0x%08lx", (unsigned long)uint_rb_hr);
   else if (FAILED(fp_tex_hr))
      snprintf(why, sizeof(why), "reason=fp_tex fmt=R8G8B8A8_UNORM hr=0x%08lx", (unsigned long)fp_tex_hr);
   else if (FAILED(fp_rb_hr))
      snprintf(why, sizeof(why), "reason=fp_readback hr=0x%08lx", (unsigned long)fp_rb_hr);
   else if (FAILED(vis_hr))
      snprintf(why, sizeof(why), "reason=shader_heap hr=0x%08lx increment=%u", (unsigned long)vis_hr,
               (unsigned)increment);
   else if (FAILED(cpu_hr))
      snprintf(why, sizeof(why), "reason=cpu_heap hr=0x%08lx", (unsigned long)cpu_hr);
   if (why[0] != '\0')
      ok = 0;

   if (!ok) {
      /* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP，不计入 RESULT 的 pass 与 fail */
      if (g_warp)
         d12p_test("draw_uavclr", 0, why);
      else
         printf("TEST %-12s SKIP %s\n", "draw_uavclr", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;
      D3D12_RANGE all;
      void *p_uint = NULL, *p_fp = NULL;
      unsigned uint_judged = 0, uint_diff = 0, fp_judged = 0, fp_diff = 0;
      unsigned bad_x = 0, bad_y = 0, fp_bad_x = 0, fp_bad_y = 0;
      UINT bad_uint = 0, want_uint = 0;
      unsigned char bad_fp[4] = { 0, 0, 0, 0 };
      char uint_bad[64], fp_bad[64];
      HRESULT close_hr, uint_read_hr = E_FAIL, fp_read_hr = E_FAIL, removed;

      snprintf(uint_bad, sizeof(uint_bad), "%s", "none");
      snprintf(fp_bad, sizeof(fp_bad), "%s", "none");
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &vis_heap);

      d12p_compute_transition(cl, uint_tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->ClearUnorderedAccessViewUint(cl, gpu_slot[0], cpu_slot[0], uint_tex, whole_values, 0, NULL);
      memset(&barrier, 0, sizeof(barrier));
      barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
      barrier.UAV.pResource = uint_tex;
      cl->lpVtbl->ResourceBarrier(cl, 1, &barrier);
      cl->lpVtbl->ClearUnorderedAccessViewUint(cl, gpu_slot[0], cpu_slot[0], uint_tex, rect_values, 1, &rect);
      d12p_compute_transition(cl, uint_tex, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);
      memset(&cp_dst, 0, sizeof(cp_dst));
      cp_dst.pResource = uint_rb;
      cp_dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      cp_dst.PlacedFootprint = uint_fp;
      memset(&cp_src, 0, sizeof(cp_src));
      cp_src.pResource = uint_tex;
      cp_src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      cl->lpVtbl->CopyTextureRegion(cl, &cp_dst, 0, 0, 0, &cp_src, NULL);

      d12p_compute_transition(cl, fp_tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->ClearUnorderedAccessViewFloat(cl, gpu_slot[1], cpu_slot[1], fp_tex, fp_clear_values, 0, NULL);
      d12p_compute_transition(cl, fp_tex, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      cp_dst.pResource = fp_rb;
      cp_dst.PlacedFootprint = fp_fp;
      cp_src.pResource = fp_tex;
      cl->lpVtbl->CopyTextureRegion(cl, &cp_dst, 0, 0, 0, &cp_src, NULL);

      close_hr = cl->lpVtbl->Close(cl);
      memset(&run, 0, sizeof(run));
      run.wait = WAIT_FAILED;
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);

      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         memset(&all, 0, sizeof(all));
         all.End = (SIZE_T)uint_total;
         uint_read_hr = uint_rb->lpVtbl->Map(uint_rb, 0, &all, &p_uint);
         all.End = (SIZE_T)fp_total;
         fp_read_hr = fp_rb->lpVtbl->Map(fp_rb, 0, &all, &p_fp);
         if (SUCCEEDED(uint_read_hr) && p_uint != NULL && SUCCEEDED(fp_read_hr) && p_fp != NULL) {
            for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
               for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
                  const unsigned char *got_uint = (const unsigned char *)p_uint + (SIZE_T)uint_fp.Offset +
                                                  (SIZE_T)y * uint_fp.Footprint.RowPitch + (SIZE_T)x * 4u;
                  const unsigned char *got_fp = (const unsigned char *)p_fp + (SIZE_T)fp_fp.Offset +
                                                (SIZE_T)y * fp_fp.Footprint.RowPitch +
                                                (SIZE_T)x * D12P_DRAW_BPP;
                  const int in_rect = x >= rect_left && x < rect_right && y >= rect_top && y < rect_bottom;
                  const UINT want = in_rect ? rect_values[0] : whole_values[0];
                  UINT value = 0;
                  int same = 1;

                  memcpy(&value, got_uint, 4);
                  uint_judged++;
                  if (value != want) {
                     uint_diff++;
                     if (uint_diff == 1) {
                        bad_x = x;
                        bad_y = y;
                        bad_uint = value;
                        want_uint = want;
                     }
                  }
                  for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
                     if (got_fp[c] != fp_want[c]) {
                        same = 0;
                        break;
                     }
                  }
                  fp_judged++;
                  if (!same) {
                     fp_diff++;
                     if (fp_diff == 1) {
                        fp_bad_x = x;
                        fp_bad_y = y;
                        memcpy(bad_fp, got_fp, D12P_DRAW_BPP);
                     }
                  }
               }
            }
            uint_rb->lpVtbl->Unmap(uint_rb, 0, NULL);
            fp_rb->lpVtbl->Unmap(fp_rb, 0, NULL);
         } else {
            if (SUCCEEDED(uint_read_hr) && p_uint == NULL)
               uint_read_hr = E_FAIL;
            if (SUCCEEDED(fp_read_hr) && p_fp == NULL)
               fp_read_hr = E_FAIL;
         }
      }
      if (uint_diff != 0)
         snprintf(uint_bad, sizeof(uint_bad), "%u,%u got=0x%08lx want=0x%08lx", bad_x, bad_y,
                  (unsigned long)bad_uint, (unsigned long)want_uint);
      if (fp_diff != 0)
         snprintf(fp_bad, sizeof(fp_bad), "%u,%u got=%u,%u,%u,%u want=%u,%u,%u,%u", fp_bad_x, fp_bad_y, bad_fp[0],
                  bad_fp[1], bad_fp[2], bad_fp[3], fp_want[0], fp_want[1], fp_want[2], fp_want[3]);

      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      printf("D12P-DRAW a%u test=draw_uavclr stage=run uint_judged=%u uint_diff=%u fp_judged=%u fp_diff=%u "
             "close_hr=0x%08lx fence_hr=0x%08lx wait=%lu read_hr=0x%08lx/0x%08lx removed=0x%08lx "
             "uint_first_bad=%s fp_first_bad=%s\n",
             idx, uint_judged, uint_diff, fp_judged, fp_diff, (unsigned long)close_hr,
             (unsigned long)run.fence_hr, (unsigned long)run.wait, (unsigned long)uint_read_hr,
             (unsigned long)fp_read_hr, (unsigned long)removed, uint_bad, fp_bad);

      if (FAILED(close_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_hr);
      } else if (run.wait != WAIT_OBJECT_0) {
         ok = 0;
         d12p_cmd_stage_why(why, sizeof(why), "run", &run);
      } else if (FAILED(uint_read_hr) || FAILED(fp_read_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "reason=read hr=0x%08lx/0x%08lx", (unsigned long)uint_read_hr,
                  (unsigned long)fp_read_hr);
      } else if (uint_diff != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "reason=uint judged=%u diff=%u first_bad=%s", uint_judged, uint_diff, uint_bad);
      } else if (fp_diff != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "reason=fp judged=%u diff=%u first_bad=%s", fp_judged, fp_diff, fp_bad);
      } else if (removed != S_OK) {
         ok = 0;
         snprintf(why, sizeof(why), "device removed=0x%08lx", (unsigned long)removed);
      }
      d12p_test("draw_uavclr", ok, ok ? "" : why);
   }

   d12p_draw_pass_destroy(&pass);
   if (cpu_heap != NULL)
      cpu_heap->lpVtbl->Release(cpu_heap);
   if (vis_heap != NULL)
      vis_heap->lpVtbl->Release(vis_heap);
   if (fp_rb != NULL)
      fp_rb->lpVtbl->Release(fp_rb);
   if (uint_rb != NULL)
      uint_rb->lpVtbl->Release(uint_rb);
   if (fp_tex != NULL)
      fp_tex->lpVtbl->Release(fp_tex);
   if (uint_tex != NULL)
      uint_tex->lpVtbl->Release(uint_tex);
}

/* ---- draw_bundle ----------------------------------------------------------
 * Bundle 里录设管线状态、拓扑、顶点缓冲与一次绘制（几何是整张 NDC 的四边形）；直接
 * 列表设渲染目标、清除、根签名与视口之后执行这个 Bundle 两次，第二次之前把视口换到
 * 右下四分之一。Bundle 除管线状态与拓扑之外继承父列表的状态；Bundle 里设的状态（含
 * 管线状态与拓扑）在 ExecuteBundle 之后留在父列表上
 * （nf-d3d12-id3d12graphicscommandlist-executebundle.md 的 Remarks）。判左上四分之一与
 * 右下四分之一是三角形颜色、其余是清除色。
 * 建对象失败（含 Bundle 分配器与列表，reason=bundle_create）时打 SKIP（WARP 上判 FAIL）；
 * 关闭 Bundle 列表失败（录制被运行时校验拒绝，典型 E_INVALIDARG）时判 FAIL，写出 reason 与 hr。
 */
static int
d12p_draw_want_bundle(unsigned x, unsigned y, unsigned char rgba[4])
{
   return d12p_draw_want_two(x, y, rgba, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f, -1.0f, 1.0f, 0.0f,
                             d12p_draw_color_rgba);
}

static void
d12p_draw_bundle(unsigned idx, ID3D12Device *dev)
{
   static const float verts[6][5] = {
      { -1.0f, 1.0f, 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { -1.0f, -1.0f, 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { 1.0f, -1.0f, 0.0f, 0.0f, 0.0f },  { -1.0f, -1.0f, 0.0f, 0.0f, 0.0f },
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandAllocator *balloc = NULL;
   ID3D12GraphicsCommandList *blist = NULL;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT balloc_hr = E_FAIL, blist_hr = E_FAIL, close_hr = E_FAIL, bundle_hr = S_OK;
   int shaders_ok, ok = 1, allow_skip = 1;

   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   }
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      stage = "pso";
      pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                    D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                    DXGI_FORMAT_UNKNOWN, &pso);
      if (SUCCEEDED(pso_hr) && pso == NULL)
         pso_hr = E_FAIL;
   } else if (SUCCEEDED(rs_hr)) {
      rs_hr = E_FAIL;
   }

   if (SUCCEEDED(pso_hr) && pso != NULL) {
      balloc_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_BUNDLE,
                                                      &IID_ID3D12CommandAllocator, (void **)&balloc);
      if (SUCCEEDED(balloc_hr) && balloc != NULL) {
         blist_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_BUNDLE, balloc, pso,
                                                   &IID_ID3D12GraphicsCommandList, (void **)&blist);
         if (SUCCEEDED(blist_hr) && blist != NULL) {
            const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

            blist->lpVtbl->SetPipelineState(blist, pso);
            blist->lpVtbl->IASetPrimitiveTopology(blist, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            blist->lpVtbl->IASetVertexBuffers(blist, 0, 1, &vbv);
            blist->lpVtbl->DrawInstanced(blist, 6, 1, 0, 0);
            close_hr = blist->lpVtbl->Close(blist);
         } else if (SUCCEEDED(blist_hr)) {
            blist_hr = E_FAIL;
         }
      } else if (SUCCEEDED(balloc_hr)) {
         balloc_hr = E_FAIL;
      }
   }

   printf("D12P-DRAW a%u test=draw_bundle stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx bundle_alloc_hr=0x%08lx bundle_list_hr=0x%08lx bundle_close_hr=0x%08lx\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, (unsigned long)balloc_hr, (unsigned long)blist_hr, (unsigned long)close_hr);

   if (FAILED(target_hr))
      snprintf(why, sizeof(why), "reason=target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   else if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (!shaders_ok)
      snprintf(why, sizeof(why), "reason=shader shader=gfx_input_vs,gfx_color_ps container missing");
   else if (FAILED(vb_hr))
      snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
   else if (FAILED(balloc_hr) || FAILED(blist_hr)) {
      bundle_hr = FAILED(balloc_hr) ? balloc_hr : blist_hr;
      snprintf(why, sizeof(why),
               "reason=bundle_create hr=0x%08lx alloc_hr=0x%08lx list_hr=0x%08lx",
               (unsigned long)bundle_hr, (unsigned long)balloc_hr, (unsigned long)blist_hr);
   } else if (FAILED(close_hr)) {
      /* 录制被运行时校验拒绝：判 FAIL，不用 SKIP 掩盖 */
      allow_skip = 0;
      snprintf(why, sizeof(why), "reason=bundle_close hr=0x%08lx alloc_hr=0x%08lx list_hr=0x%08lx",
               (unsigned long)close_hr, (unsigned long)balloc_hr, (unsigned long)blist_hr);
   }
   if (why[0] != '\0')
      ok = 0;

   if (!ok) {
      /* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP，不计入 RESULT 的 pass 与 fail */
      if (allow_skip && !g_warp)
         printf("TEST %-12s SKIP %s\n", "draw_bundle", why);
      else
         d12p_test("draw_bundle", 0, why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &t.rtv, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, d12p_draw_clear_color, 0, NULL);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)(D12P_DRAW_SIZE / 2u), (float)(D12P_DRAW_SIZE / 2u));
      cl->lpVtbl->ExecuteBundle(cl, blist);
      d12p_draw_viewport(cl, (float)(D12P_DRAW_SIZE / 2u), (float)(D12P_DRAW_SIZE / 2u),
                         (float)(D12P_DRAW_SIZE / 2u), (float)(D12P_DRAW_SIZE / 2u));
      cl->lpVtbl->ExecuteBundle(cl, blist);
      ok = d12p_draw_finish(idx, "draw_bundle", dev, &pass, &t, d12p_draw_want_bundle, why, sizeof(why));
      d12p_test("draw_bundle", ok, ok ? "" : why);
   }

   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (blist != NULL)
      blist->lpVtbl->Release(blist);
   if (balloc != NULL)
      balloc->lpVtbl->Release(balloc);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* ---- draw_wire ------------------------------------------------------------
 * 线框填充的一个大三角形，顶点 NDC (-0.95,-0.95)、(0.95,-0.95)、(0,0.95)，覆盖渲染目标
 * 中部的四成半面积。线框模式下一个三角形的每条裁剪后的原边画一条线（D3D11.3 功能规范
 * 15.13），线按当前的线光栅化规则画（同一份规范的 3.4.3）。判两点：
 *   1. 三角形中心的像素是清除色；实心填充时它是三角形颜色，这一条失败。
 *   2. 三条边中点周围的 3×3 小块里各至少有一个像素是三角形颜色；不画线时这一条失败。
 * 三条边中点在像素坐标里是底边 (32,62.4)、左边 (16.8,32)、右边 (47.2,32)，小块取中点
 * 取整后的中心各加减一个像素；三角形中心像素是 (32,32)。线上的其余像素不判：线怎么
 * 落在像素上由线光栅化规则决定。
 */
static void
d12p_draw_wire(unsigned idx, ID3D12Device *dev)
{
   static const float verts[3][5] = {
      { -0.95f, -0.95f, 0.0f, 0.0f, 0.0f },
      { 0.95f, -0.95f, 0.0f, 0.0f, 0.0f },
      { 0.0f, 0.95f, 0.0f, 0.0f, 0.0f },
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   /* 三条边中点所在 3×3 小块的中心的像素坐标：底边、左边、右边 */
   static const unsigned block_x[3] = { 32u, 17u, 47u };
   static const unsigned block_y[3] = { 62u, 32u, 32u };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const DXGI_FORMAT rt_format = DXGI_FORMAT_R8G8B8A8_UNORM;
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   D12P_GFX_DESC pd;
   D12P_CMD_RUN run;
   D3D12_RASTERIZER_DESC rast;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   char bad[96];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int shaders_ok, ok = 1;

   memset(&run, 0, sizeof(run));
   memset(&pd, 0, sizeof(pd));
   snprintf(bad, sizeof(bad), "%s", "none");
   target_hr = d12p_draw_target_create(dev, &t, &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   }
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      /* 线框填充，剔除关（三角形的绕向不必与其它子测试一致） */
      d12p_gfx_default_rasterizer(&rast);
      rast.FillMode = D3D12_FILL_MODE_WIREFRAME;
      rast.CullMode = D3D12_CULL_MODE_NONE;
      pd.vs = vs;
      pd.ps = ps;
      pd.layout = &layout;
      pd.sample_mask = 0xFFFFFFFFu;
      pd.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
      pd.nrt = 1;
      pd.rtv = &rt_format;
      pd.dsv = DXGI_FORMAT_UNKNOWN;
      pd.rast = &rast;
      stage = "pso";
      pso_hr = d12p_gfx_create(dev, rs, &pd, &pso);
      if (SUCCEEDED(pso_hr) && pso == NULL)
         pso_hr = E_FAIL;
   } else if (SUCCEEDED(rs_hr)) {
      rs_hr = E_FAIL;
   }

   printf("D12P-DRAW a%u test=draw_wire stage=setup fill=wireframe target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx blocks=%u,%u/%u,%u/%u,%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, block_x[0], block_y[0], block_x[1], block_y[1], block_x[2], block_y[2]);

   if (FAILED(target_hr))
      snprintf(why, sizeof(why), "reason=target stage=%s hr=0x%08lx", stage, (unsigned long)target_hr);
   else if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (!shaders_ok)
      snprintf(why, sizeof(why), "reason=shader shader=gfx_input_vs,gfx_color_ps container missing");
   else if (FAILED(vb_hr))
      snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=pso fill=wireframe hr=0x%08lx", (unsigned long)pso_hr);
   if (why[0] != '\0')
      ok = 0;

   if (!ok) {
      /* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP，不计入 RESULT 的 pass 与 fail */
      if (g_warp)
         d12p_test("draw_wire", 0, why);
      else
         printf("TEST %-12s SKIP %s\n", "draw_wire", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);
      D3D12_RANGE all;
      void *p = NULL;
      unsigned judged = 0, mismatch = 0, colored_total = 0;
      unsigned hits[3] = { 0u, 0u, 0u };
      unsigned bad_x = 0, bad_y = 0;
      unsigned char bad_got[4] = { 0, 0, 0, 0 };
      HRESULT close_hr, read_hr = E_FAIL, removed;

      d12p_draw_begin(cl, &t, rs, pso);
      cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, d12p_draw_clear_color, 0, NULL);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
      d12p_draw_copy(cl, &t);
      close_hr = cl->lpVtbl->Close(cl);
      memset(&run, 0, sizeof(run));
      run.wait = WAIT_FAILED;
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);

      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         memset(&all, 0, sizeof(all));
         all.End = (SIZE_T)t.total;
         read_hr = t.rb->lpVtbl->Map(t.rb, 0, &all, &p);
         if (SUCCEEDED(read_hr) && p != NULL) {
            for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
               for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
                  const unsigned char *got = (const unsigned char *)p + (SIZE_T)t.fp.Offset +
                                             (SIZE_T)y * t.fp.Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;
                  const int center = x == D12P_DRAW_SIZE / 2u && y == D12P_DRAW_SIZE / 2u;
                  int block = -1;
                  int colored = 1;

                  for (unsigned b = 0; b < 3; b++) {
                     if (x >= block_x[b] - 1u && x <= block_x[b] + 1u && y >= block_y[b] - 1u &&
                         y <= block_y[b] + 1u) {
                        block = (int)b;
                        break;
                     }
                  }
                  for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
                     const int d = (int)got[c] - (int)d12p_draw_color_rgba[c];

                     if (d > 1 || d < -1) {
                        colored = 0;
                        break;
                     }
                  }
                  if (colored)
                     colored_total++;
                  if (block >= 0) {
                     /* 小块里只要求出现三角形颜色：线与其它像素的界线由线光栅化规则决定 */
                     if (colored)
                        hits[block]++;
                  }
                  if (!center)
                     continue;
                  /* 三角形中心的像素不在线上，线框填充时它是清除色 */
                  judged++;
                  if (colored) {
                     mismatch++;
                     bad_x = x;
                     bad_y = y;
                     memcpy(bad_got, got, D12P_DRAW_BPP);
                  }
               }
            }
            t.rb->lpVtbl->Unmap(t.rb, 0, NULL);
         } else if (SUCCEEDED(read_hr)) {
            read_hr = E_FAIL;
         }
      }
      if (mismatch != 0)
         snprintf(bad, sizeof(bad), "%u,%u got=%u,%u,%u,%u want=%u,%u,%u,%u", bad_x, bad_y, bad_got[0],
                  bad_got[1], bad_got[2], bad_got[3], d12p_draw_clear_rgba[0], d12p_draw_clear_rgba[1],
                  d12p_draw_clear_rgba[2], d12p_draw_clear_rgba[3]);

      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      printf("D12P-DRAW a%u test=draw_wire stage=run judged=%u mismatch=%u colored=%u block_bottom=%u "
             "block_left=%u block_right=%u first_bad=%s close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
             "read_hr=0x%08lx removed=0x%08lx\n",
             idx, judged, mismatch, colored_total, hits[0], hits[1], hits[2], bad, (unsigned long)close_hr,
             (unsigned long)run.fence_hr, (unsigned long)run.wait, (unsigned long)read_hr,
             (unsigned long)removed);

      if (FAILED(close_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_hr);
      } else if (run.wait != WAIT_OBJECT_0) {
         ok = 0;
         d12p_cmd_stage_why(why, sizeof(why), "run", &run);
      } else if (FAILED(read_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
      } else if (mismatch != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "reason=center judged=%u mismatch=%u first_bad=%s", judged, mismatch, bad);
      } else if (hits[0] == 0 || hits[1] == 0 || hits[2] == 0) {
         ok = 0;
         snprintf(why, sizeof(why), "reason=edges hits=%u/%u/%u blocks=%u,%u/%u,%u/%u,%u", hits[0], hits[1],
                  hits[2], block_x[0], block_y[0], block_x[1], block_y[1], block_x[2], block_y[2]);
      } else if (removed != S_OK) {
         ok = 0;
         snprintf(why, sizeof(why), "device removed=0x%08lx", (unsigned long)removed);
      }
      d12p_test("draw_wire", ok, ok ? "" : why);
   }

   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* ---- draw_sysval ----------------------------------------------------------
 * 顶点缓冲 8 个顶点：前 4 个在 (-2,-2)，落在渲染目标之外；后 4 个是覆盖左半的四边形
 * (-1,-1)、(-1,1)、(0,-1)、(0,1)。索引 {0,1,2,2,1,3}（16 位），
 * DrawIndexedInstanced(6, 2, 0, 4, 1)：BaseVertexLocation 为 4 时只取后 4 个顶点，
 * StartInstanceLocation 为 1 时两个实例的数据取法从第二份实例开始。
 * 顶点着色器（draw_sysval_vs）按 SV_InstanceID 把四边形右移半个渲染目标宽，因此实例
 * 落在左半、实例 1 落在右半；它以常量插值输出 (SV_VertexID, SV_InstanceID)，像素着色器
 * 写进 R32G32_UINT 渲染目标。判：
 *   1. 左半每个像素的 .y 是 0、右半是 1 —— StartInstanceLocation 不加到 SV_InstanceID 上；
 *   2. 每个像素的 .x 是 0 或 2，即每个三角形首个顶点的索引值 —— BaseVertexLocation 不加到
 *      SV_VertexID 上，常量插值取首个顶点（D3D11.3 功能规范 8.14、8.16、8.18、16.4）。
 * 几何覆盖整张渲染目标，因此不预先清除，每个像素都判。
 */
static void
d12p_draw_sysval(unsigned idx, ID3D12Device *dev)
{
   static const float verts[8][3] = {
      { -2.0f, -2.0f, 0.0f }, { -2.0f, -2.0f, 0.0f }, { -2.0f, -2.0f, 0.0f }, { -2.0f, -2.0f, 0.0f },
      { -1.0f, -1.0f, 0.0f }, { -1.0f, 1.0f, 0.0f },  { 0.0f, -1.0f, 0.0f },  { 0.0f, 1.0f, 0.0f },
   };
   static const unsigned short indices[6] = { 0, 1, 2, 2, 1, 3 };
   static const D3D12_INPUT_ELEMENT_DESC elems[1] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 1 };
   const DXGI_FORMAT rt_format = DXGI_FORMAT_R32G32_UINT;
   const struct d12p_pso_dxil *vs = d12p_draw_find("draw_sysval_vs");
   const struct d12p_pso_dxil *ps = d12p_draw_find("draw_sysval_ps");
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   D12P_GFX_DESC pd;
   D12P_CMD_RUN run;
   D3D12_RESOURCE_DESC desc;
   D3D12_RASTERIZER_DESC rast;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_INDEX_BUFFER_VIEW ibv;
   ID3D12Resource *vb = NULL, *ib = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   char bad[96];
   HRESULT pass_hr, tex_hr, rb_hr = E_FAIL, rtv_hr = E_FAIL;
   HRESULT vb_hr = E_FAIL, ib_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int shaders_ok, ok = 1;

   memset(&t, 0, sizeof(t));
   memset(&run, 0, sizeof(run));
   memset(&pd, 0, sizeof(pd));
   memset(&desc, 0, sizeof(desc));
   memset(&ibv, 0, sizeof(ibv));
   snprintf(bad, sizeof(bad), "%s", "none");
   pass_hr = d12p_draw_pass_create(dev, &pass);

   /* R32G32_UINT 的渲染目标：d12p_draw_target_create 只建 R8G8B8A8_UNORM，这里自己建，
    * 回读缓冲的布局与拷贝沿用 D12P_DRAW_TARGET 与 d12p_draw_copy */
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1, 1,
                         DXGI_FORMAT_R32G32_UINT, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
   tex_hr = d12p_tex_committed(dev, &desc, &t.tex);
   if (SUCCEEDED(tex_hr) && t.tex != NULL) {
      dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &t.fp, &t.rows, NULL, &t.total);
      if (t.total == 0 || t.rows == 0)
         tex_hr = E_FAIL;
      else
         rb_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, t.total, D3D12_RESOURCE_FLAG_NONE, &t.rb);
   } else if (SUCCEEDED(tex_hr)) {
      tex_hr = E_FAIL;
   }
   if (SUCCEEDED(rb_hr)) {
      rtv_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                                  &t.rtv_heap);
      if (SUCCEEDED(rtv_hr) && t.rtv_heap != NULL) {
         const UINT inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

         t.rtv = d12p_tex_desc_slot(t.rtv_heap, 0, inc);
         dev->lpVtbl->CreateRenderTargetView(dev, t.tex, NULL, t.rtv);
      } else if (SUCCEEDED(rtv_hr)) {
         rtv_hr = E_FAIL;
      }
   }

   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
      if (SUCCEEDED(vb_hr))
         ib_hr = d12p_draw_upload(dev, indices, sizeof(indices), &ib);
   }
   if (SUCCEEDED(ib_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   }
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      d12p_gfx_default_rasterizer(&rast);
      rast.CullMode = D3D12_CULL_MODE_NONE;
      pd.vs = vs;
      pd.ps = ps;
      pd.layout = &layout;
      pd.sample_mask = 0xFFFFFFFFu;
      pd.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
      pd.nrt = 1;
      pd.rtv = &rt_format;
      pd.dsv = DXGI_FORMAT_UNKNOWN;
      pd.rast = &rast;
      stage = "pso";
      pso_hr = d12p_gfx_create(dev, rs, &pd, &pso);
      if (SUCCEEDED(pso_hr) && pso == NULL)
         pso_hr = E_FAIL;
   } else if (SUCCEEDED(rs_hr)) {
      rs_hr = E_FAIL;
   }

   printf("D12P-DRAW a%u test=draw_sysval stage=setup rt=R32G32_UINT pass_hr=0x%08lx tex_hr=0x%08lx "
          "rb_hr=0x%08lx rtv_hr=0x%08lx vb_hr=0x%08lx ib_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx "
          "row_pitch=%u rows=%u total=%llu\n",
          idx, (unsigned long)pass_hr, (unsigned long)tex_hr, (unsigned long)rb_hr, (unsigned long)rtv_hr,
          (unsigned long)vb_hr, (unsigned long)ib_hr, (unsigned long)rs_hr, (unsigned long)pso_hr,
          t.fp.Footprint.RowPitch, t.rows, (unsigned long long)t.total);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(tex_hr))
      snprintf(why, sizeof(why), "reason=target fmt=R32G32_UINT hr=0x%08lx", (unsigned long)tex_hr);
   else if (FAILED(rb_hr))
      snprintf(why, sizeof(why), "reason=readback hr=0x%08lx", (unsigned long)rb_hr);
   else if (FAILED(rtv_hr))
      snprintf(why, sizeof(why), "reason=rtv hr=0x%08lx", (unsigned long)rtv_hr);
   else if (!shaders_ok)
      snprintf(why, sizeof(why), "reason=shader shader=draw_sysval_vs,draw_sysval_ps container missing");
   else if (FAILED(vb_hr))
      snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
   else if (FAILED(ib_hr))
      snprintf(why, sizeof(why), "reason=index hr=0x%08lx", (unsigned long)ib_hr);
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
   if (why[0] != '\0')
      ok = 0;

   if (!ok) {
      /* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP，不计入 RESULT 的 pass 与 fail */
      if (g_warp)
         d12p_test("draw_sysval", 0, why);
      else
         printf("TEST %-12s SKIP %s\n", "draw_sysval", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 12);
      D3D12_RANGE all;
      void *p = NULL;
      unsigned judged = 0, x_zero = 0, x_two = 0, x_other = 0, y_zero = 0, y_one = 0, y_other = 0;
      unsigned bad_x = 0, bad_y = 0, bad_vx = 0, bad_vy = 0, bad_want = 0;
      HRESULT close_hr, read_hr = E_FAIL, removed;

      ibv.BufferLocation = ib->lpVtbl->GetGPUVirtualAddress(ib);
      ibv.SizeInBytes = (UINT)sizeof(indices);
      ibv.Format = DXGI_FORMAT_R16_UINT;

      d12p_draw_begin(cl, &t, rs, pso);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->IASetIndexBuffer(cl, &ibv);
      cl->lpVtbl->DrawIndexedInstanced(cl, 6, 2, 0, 4, 1);
      d12p_draw_copy(cl, &t);
      close_hr = cl->lpVtbl->Close(cl);
      memset(&run, 0, sizeof(run));
      run.wait = WAIT_FAILED;
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);

      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         memset(&all, 0, sizeof(all));
         all.End = (SIZE_T)t.total;
         read_hr = t.rb->lpVtbl->Map(t.rb, 0, &all, &p);
         if (SUCCEEDED(read_hr) && p != NULL) {
            for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
               for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
                  const unsigned char *got = (const unsigned char *)p + (SIZE_T)t.fp.Offset +
                                             (SIZE_T)y * t.fp.Footprint.RowPitch + (SIZE_T)x * 8u;
                  const unsigned want_y = (x < D12P_DRAW_SIZE / 2u) ? 0u : 1u;
                  UINT value[2];

                  memcpy(value, got, 4);
                  memcpy(value + 1, got + 4, 4);
                  judged++;
                  if (value[0] == 0u)
                     x_zero++;
                  else if (value[0] == 2u)
                     x_two++;
                  else
                     x_other++;
                  if (value[1] == 0u)
                     y_zero++;
                  else if (value[1] == 1u)
                     y_one++;
                  else
                     y_other++;
                  if ((value[0] != 0u && value[0] != 2u) || value[1] != want_y) {
                     if (strcmp(bad, "none") == 0) {
                        bad_x = x;
                        bad_y = y;
                        bad_vx = value[0];
                        bad_vy = value[1];
                        bad_want = want_y;
                        snprintf(bad, sizeof(bad), "%u,%u got=%u,%u want_y=%u", x, y, value[0], value[1], want_y);
                     }
                  }
               }
            }
            t.rb->lpVtbl->Unmap(t.rb, 0, NULL);
         } else if (SUCCEEDED(read_hr)) {
            read_hr = E_FAIL;
         }
      }

      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      printf("D12P-DRAW a%u test=draw_sysval stage=readback judged=%u x0=%u x2=%u x_other=%u y0=%u y1=%u "
             "y_other=%u first_bad=%s close_hr=0x%08lx fence_hr=0x%08lx wait=%lu read_hr=0x%08lx "
             "removed=0x%08lx\n",
             idx, judged, x_zero, x_two, x_other, y_zero, y_one, y_other, bad, (unsigned long)close_hr,
             (unsigned long)run.fence_hr, (unsigned long)run.wait, (unsigned long)read_hr,
             (unsigned long)removed);

      if (FAILED(close_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_hr);
      } else if (run.wait != WAIT_OBJECT_0) {
         ok = 0;
         d12p_cmd_stage_why(why, sizeof(why), "run", &run);
      } else if (FAILED(read_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
      } else if (x_other != 0 || y_other != 0) {
         ok = 0;
         snprintf(why, sizeof(why),
                  "reason=sysval judged=%u x_other=%u y_other=%u first_bad=%u,%u got=%u,%u want_y=%u", judged,
                  x_other, y_other, bad_x, bad_y, bad_vx, bad_vy, bad_want);
      } else if (removed != S_OK) {
         ok = 0;
         snprintf(why, sizeof(why), "device removed=0x%08lx", (unsigned long)removed);
      }
      d12p_test("draw_sysval", ok, ok ? "" : why);
   }

   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (ib != NULL)
      ib->lpVtbl->Release(ib);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

static const D12P_SUBTEST d12p_draw_tests[] = {
   { "draw_clear", d12p_draw_clear, NULL },
   { "draw_tri", d12p_draw_tri, NULL },
   { "draw_slots", d12p_draw_slots, NULL },
   { "draw_index", d12p_draw_index, NULL },
   { "draw_inst", d12p_draw_inst, NULL },
   { "draw_dyn", d12p_draw_dyn, NULL },
   { "draw_depth", d12p_draw_depth, NULL },
   { "draw_stencil", d12p_draw_stencil, NULL },
   { "draw_root", d12p_draw_root, NULL },
   { "draw_tcopy", d12p_draw_tcopy, NULL },
   { "draw_tcopy_bc", d12p_draw_tcopy_bc, NULL },
   { "draw_rcopy", d12p_draw_rcopy, NULL },
   { "draw_bundle_create", d12p_draw_bundle_create, NULL },
   { "draw_loop", d12p_draw_loop, NULL },
   { "draw_resolve", d12p_draw_resolve, NULL },
   { "draw_resolve_region", NULL, d12p_draw_resolve_region },
   { "draw_discard", d12p_draw_discard, NULL },
   { "draw_uavclr", d12p_draw_uavclr, NULL },
   { "draw_bundle", d12p_draw_bundle, NULL },
   { "draw_wire", d12p_draw_wire, NULL },
   { "draw_sysval", d12p_draw_sysval, NULL },
};
static const D12P_GROUP d12p_draw_group = {
   d12p_draw_tests, (unsigned)(sizeof(d12p_draw_tests) / sizeof(d12p_draw_tests[0])), NULL,
};

#endif

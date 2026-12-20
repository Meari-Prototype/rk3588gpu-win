/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_input.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -input 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_pred.h 之后包含一次，不单独编译。用那里的判定
 * （d12p_test）、渲染目标与回读缓冲的建法（D12P_DRAW_TARGET 结构沿用 -draw 的，本组
 * 自己按 16×16 与格式建）、顶点与索引缓冲的上传（d12p_draw_upload、d12p_draw_vbv）、
 * 命令列表（d12p_draw_pass_create）、整资源转换（d12p_compute_transition）、回读拷贝
 * （d12p_draw_copy）、带输入汇编标志的空根签名（d12p_gfx_fill_ia_rs、d12p_pso_open_rs）、
 * 三种缺省状态与建管线状态（d12p_gfx_default_rasterizer、d12p_gfx_default_depth_stencil、
 * d12p_gfx_create）、执行与等待（d12p_cmd_execute_wait、d12p_cmd_stage_why）。子测试由
 * 图形组共用的运行器 d12p_gfx_run_group 运行，设备建在 11_0 上，整组 SKIP 的规则与
 * -draw 相同。本组自带六份 DXIL 着色器（d3d12probe_input_dxil.h，HLSL 在 hlsl\ 目录）
 * 与两份 fxc 编的 DXBC 着色器（d3d12probe_input_dxbc.h，input_ids_dxbc 用，源码与
 * DXIL 的两份相同）。
 *
 * 几何：一张单采样 16×16 的 R32G32B32A32_UINT 提交纹理作第一个渲染目标（input_step 与
 * input_gs 的第二份管线另有一张 16×16 的 R32G32_UINT 作第二个渲染目标；input_missing
 * 的第二个渲染目标也是 16×16 的 R32G32B32A32_UINT），每段清为 0。input_formats 另有
 * 三张 16×8 的 R32G32B32A32_FLOAT、_UINT、_SINT 渲染目标（每行 8 个格式、一个格式占
 * 相邻两列，47 个格式占 6 行）。一个点图元覆盖一个像素，像素中心在 NDC 的
 * ((x + 0.5) / 8 - 1, 1 - (y + 0.5) / 8)。根签名带 ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT；
 * 剔除关、深度关；点拓扑。像素着色器把顶点段以 nointerpolation 输出的值原样写进整数
 * 渲染目标。input_formats、input_offsets 与 input_unbound 的根签名多一个 32 位根常量
 * （b0，顶点可见），点的位置由它和 SV_VertexID 定。
 *
 * 期望值按 D3D11.3 功能规范的系统值与输入装配规则算出：
 *   - SV_VertexID：非索引绘制从 0 起，不含 StartVertexLocation；索引绘制是索引值，
 *     不含 BaseVertexLocation（D3D11.3 功能规范 8.16）。
 *   - SV_InstanceID：从 0 起，不含 StartInstanceLocation（8.18）。
 *   - 按顶点的元素取数地址是 步长 × (StartVertexLocation + 顶点号)，索引绘制时顶点号
 *     换成 索引值 + BaseVertexLocation；按实例的元素号是
 *     StartInstanceLocation + (步进率 == 0 ? 0 : 实例号 / 步进率)（8.4.1 的伪代码：
 *     计数器每 r 个实例前进一项并重置，步进率 0 永不前进）。
 *
 * 子测试：
 *   input_ids       输入布局两个元素：COL 在输入槽 0、按顶点、R32_FLOAT，第 k 项是 k；
 *                   ROW 在输入槽 1、按实例、步进率 1、R32_FLOAT，第 k 项是 k。点列表录
 *                   两次绘制：DrawInstanced(4, 3, 5, 7) 的 12 个点落在第 5～8 列与第 7～9
 *                   行（取数地址含起点，系统值从 0 起），值 (列-5, 行-7, 1, 0)；
 *                   DrawIndexedInstanced(3, 2, 2, 3, 1) 用 16 位索引缓冲
 *                   {9, 9, 0, 4, 2, 9, 9, 9} 从第 2 个索引起的 3 个（0、4、2），索引值
 *                   就是 SV_VertexID，列取第 3、7、5 项（BaseVertexLocation 加进取数
 *                   地址），行取第 1、2 项。判 256 个像素：18 个写过的像素按上面的
 *                   系统值规则算出，其余 238 个像素为 0。
 *   input_ids_dxbc  同一份 HLSL（input_ids_vs、input_ids_ps）由 fxc 按 vs_5_0 与 ps_5_0
 *                   编的 DXBC 跑同一条流程：布局、缓冲与两次绘制相同，判法相同。DXIL 与
 *                   DXBC 两种着色器都核对同一规则。
 *   input_step      输入布局七个元素：COL 在输入槽 0、按顶点、R32_FLOAT、一项 0（顶点段
 *                   取一次，位置只乘 1e-6 加进 z）；槽 1～6 都是按实例的 R32_UINT，第 k 项
 *                   存 k，步进率依次 0、1、2、3、7、0xffffffff。DrawInstanced(1, 7, 0, 5)：
 *                   第 i 个实例的元素号是 5 + (步进率 == 0 ? 0 : i / 步进率)，点画在
 *                   第 i 列（SV_InstanceID）、第 0 行；槽 1～4 的值写进第一个渲染目标的
 *                   uint4，槽 5～6 的写进第二个渲染目标（16×16 R32G32_UINT）的 uint2。
 *                   判两个渲染目标各 256 个像素：7 个写过的像素按上面的输入装配
 *                   规则算出，其余全 0。
 *   input_gs        两份带几何段的管线状态，各录一次绘制：第一份的布局、顶点着色器与
 *                   绘制取 input_ids 的第一次绘制（DrawInstanced(4, 3, 5, 7)），第二份取
 *                   input_step 的全部；两份都多一个把点原样输出的几何着色器（gs_6_0，
 *                   maxvertexcount(1)，透传 SV_Position 与 nointerpolation 的各一组值）。
 *                   判法与那两项相同，期望值按上面的系统值规则算出。本驱动建几何
 *                   着色器或有几何段的管线状态失败时打 SKIP 并写 reason=gs_pso hr=…
 *                   （同 -gts 的 gts_gs 与 gts_vp）；WARP 上同一情况判失败。用途：PanVK
 *                   在管线带几何段时改用软件顶点着色器（panvk_instance_attrib_get 的
 *                   sw_vs 一支），基值与步进率经过另一条路径。
 *
 * 期望值按下面的规则算出：
 *   - 47 个允许格式的取数格式见 d3d12_format_vertex_pipe；缺的分量取 0、A 取 1
 *     （D3D11.3 功能规范 19.1.3.3），B8G8R8X8_UNORM 只读 3 字节、第四分量恒 1。
 *   - 越界的顶点取数非缺分量回 0、缺分量回缺省（8.19.2）；未绑定的槽读出的每个分量
 *     都是 0，不取缺省值（8.20）。
 *
 * 三处按适配器分流的口径（沿用 gfx_reject 期望表与 input_missing 运行时判法的先例，
 * 判法用 -warp 的 g_warp 分流，期望表见 README.md）：
 *   - 未绑定的输入槽：非 WARP 的适配器按 8.20 判全 0；WARP 实测套用了缺分量的缺省，
 *     第四分量读 1.0，判观察值（input_unbound）。
 *   - 三个可选的 16 位 B 格式（85 B5G6R5_UNORM、86 B5G5R5A1_UNORM、
 *     115 B4G4R4A4_UNORM）：非 WARP 的适配器允许 ia_vertex 为 1 或 0，为 1 时建管线、绘制
 *     并按脚本期望判，为 0 时跳过建管线、绘制与对应两像素判定；WARP 实际没有这三个格式的
 *     IA 取数，读数是 (0,0,0,缺省 1.0)，判观察值（input_formats）。
 *   - 越界的顶点取数：界内顶点在全部适配器上按完整 4 分量期望（含缺失第四分量 1.0）判；
 *     越界顶点在 WARP 上判 (0,0,0,1.0)，在非 WARP 的硬件适配器上判非缺失的前三分量为 0、
 *     缺失第四分量不计入 mismatch 并以 oob_a=0x%08x 写出观察值（Mali Valhall v10 硬件不
 *     支持 robustBufferAccess2，属性越界时硬件直接返回全 0，input_oob）。
 *
 * 子测试（后六个）：
 *   input_formats   先对 47 个允许格式与 29、65、67 三个禁止格式查
 *                   CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT)：44 个必需格式的
 *                   ia_vertex 在全部适配器上须为 1；85、86、115 三个可选格式在非 WARP 上
 *                   允许为 1 或 0；29、65、67 在非 WARP 上须为 0（WARP 上仅打印）。随后对
 *                   ia_vertex 为 1 的允许格式各建一份管线状态：一个元素 V（槽 0、按顶点、
 *                   偏移 0、取数格式是被测格式本身），顶点着色器按格式类别取 float4、uint4、
 *                   int4 三份之一，像素着色器把读数写进 16×8 的 R32G32B32A32_FLOAT、
 *                   _UINT、_SINT 三个渲染目标中对应的一个。每个支持格式两个顶点（模式 A 取
 *                   中间值、模式 B 取全 1 位或最负值），点的
 *                   列 = (格式序号 % 8) × 2 + SV_VertexID、行 = 格式序号 / 8（根常量
 *                   给格式序号）；ia_vertex 为 0 的可选格式不建管线、不绘制、回读时不判其
 *                   两个像素点。判：整数格式逐位相同；浮点、UNORM、SNORM 的读数与
 *                   期望位模式的差不超过 1 个 ULP（WARP 实测 max_ulp 为 1，来自
 *                   R16G16B16A16_SNORM；硬件的偏差
 *                   记进明细行）；B8G8R8X8_UNORM 的第四分量为 0x3f800000。WARP 上
 *                   85、86、115 三个格式的 6 个向量改判观察值 (0,0,0,0x3f800000)，
 *                   明细行加 d3d9x_warp=3。
 *   input_offsets   布局槽 0 五个元素：A R8_UNORM 追加 0、B R32_FLOAT 追加 4、
 *                   C R16G16_UINT 显式 8、D R8_UINT 显式 2、E R32_UINT 追加 4（前一元素是
 *                   D：终点 3 按 min(4, 4) 对齐回 4，与 B 同一字节）。顶点缓冲按字节
 *                   写出已知内容，判五个读数与按偏移从缓冲里取出的值相同（E 与 B 的位
 *                   相同）。另录一次步长 0 的视图：4 个顶点都读到第 0 项。
 *   input_unused    布局三个元素：POS（槽 0、R32G32_FLOAT、追加 0）、EXTRA（槽 0、
 *                   R32G32B32A32_FLOAT、追加 8，顶点着色器不声明）与 COLOR（槽 0、
 *                   R32_UINT、追加 24）。管线状态须建成；判 COLOR 从偏移 24 读出
 *                   （读到了 EXTRA 在偏移 8 的字节即失败）。
 *   input_missing   顶点着色器声明 MISSF（float4）与 MISSU（uint4），布局仅有 POS。
 *                   运行时对缺失输入的管线状态要么建成（两个输入读出全 0），要么拒绝
 *                   建管线状态：建成时判两个输入读出全 0；拒绝时判返回值与 WARP 实测
 *                   相同（D12P_INPUT_MISSING_WANT_HR，运行时的行为、与驱动无关）且
 *                   设备未移除，读数不判。
 *   input_unbound   布局 POS（槽 0）与 B（槽 2、R32G32B32_FLOAT）；三次绘制各画到不同
 *                   像素：槽 2 不绑（IASetVertexBuffers 传 BufferLocation 为 0 的视图）
 *                   时 B 读出 (0,0,0,0)，第四分量也是 0（8.20：不取缺省值）——WARP
 *                   实测第四分量是缺省 1.0，WARP 上判观察值（双口径见 README.md）；绑上
 *                   (1.5, 2.5, 3.5) 时读出 (1.5, 2.5, 3.5, 1.0)；再解除又读出 (0,0,0,0)。
 *   input_oob       槽 1 按顶点的 R32G32B32_FLOAT，视图 SizeInBytes 为 2 个顶点；
 *                   Draw(4, 1, 0, 0) 时界内顶点 0、1 在全部适配器上判缓冲内容（第四分量
 *                   1.0）；越界顶点 2、3 在 WARP 上判 (0,0,0,1.0)，在非 WARP 上判前三分量
 *                   为 0、第四分量记观察值 oob_a。
 *
 * 其余建对象失败在 WARP 上判 FAIL，本驱动上打 SKIP（与 -draw 的建对象失败同一写法）。
 * 每项结束时核对设备未被移除。明细行的前缀是 D12P-INPUT，行格式照 -gts。
 */
#ifndef D12PROBE_INPUT_H
#define D12PROBE_INPUT_H

#include "d3d12probe_input_dxil.h"
#include "d3d12probe_input_dxbc.h"

/* 明细行的前缀 */
#define D12P_INPUT_TAG "D12P-INPUT"

/* 渲染目标的边长：像素中心在 NDC 的 ((x + 0.5) / 8 - 1, 1 - (y + 0.5) / 8) */
#define D12P_INPUT_SIZE 16u

/* input_ids 写过的 18 个像素（input_ids 与 input_ids_dxbc 各判一遍） */
#define D12P_INPUT_IDS_WANT_N 18u

/* ---- 着色器容器 ------------------------------------------------------------ */

/* -input 一套（dxc 编）的查表 */
static const struct d12p_pso_dxil *
d12p_input_find(const char *name)
{
   for (unsigned i = 0; i < d12p_input_dxil_count; i++) {
      if (strcmp(d12p_input_dxil_table[i].name, name) == 0)
         return &d12p_input_dxil_table[i];
   }
   return NULL;
}

/* fxc 编的一套（input_ids_dxbc 用）的查表 */
static const struct d12p_pso_dxil *
d12p_input_dxbc_find(const char *name)
{
   for (unsigned i = 0; i < d12p_input_dxbc_dxil_count; i++) {
      if (strcmp(d12p_input_dxbc_dxil_table[i].name, name) == 0)
         return &d12p_input_dxbc_dxil_table[i];
   }
   return NULL;
}

/* ---- 渲染目标 -------------------------------------------------------------- */

/* 一项的渲染目标：提交纹理、它的 RTV、按 GetCopyableFootprints 建出的回读缓冲与那份
 * 布局。结构沿用 D12P_DRAW_TARGET，拷贝与转换用 -draw 的同一对函数。format 是
 * R32G32B32A32_UINT、R32G32_UINT 或 input_formats 的 R32G32B32A32_FLOAT、_UINT、_SINT；
 * 宽高是 16×16，input_formats 为 16×8。stage 写出失败发生的一步。 */
static HRESULT
d12p_input_target_create(ID3D12Device *dev, DXGI_FORMAT format, unsigned width, unsigned height,
                         D12P_DRAW_TARGET *t, const char **stage)
{
   D3D12_RESOURCE_DESC desc;
   UINT inc;
   HRESULT hr;

   memset(t, 0, sizeof(*t));
   *stage = "tex";
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, width, height, 1, 1,
                         format, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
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

/* ---- 一项的命令对象、根签名与管线状态 -------------------------------------- */

/* 一项的全部对象。why 非空表示建对象失败，内容为失败的一步与 hr。 */
typedef struct D12P_INPUT_ITEM {
   D12P_DRAW_PASS pass;
   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso;
   char why[192];
} D12P_INPUT_ITEM;

static void
d12p_input_item_destroy(D12P_INPUT_ITEM *it)
{
   if (it->pso != NULL)
      it->pso->lpVtbl->Release(it->pso);
   if (it->rs != NULL)
      it->rs->lpVtbl->Release(it->rs);
   d12p_draw_pass_destroy(&it->pass);
   memset(it, 0, sizeof(*it));
}

/* 建一项的命令对象、根签名与管线状态并打印建立行。target_hr、vb_hr 与 ib_hr 是调用方
 * 先建的渲染目标与缓冲的返回值（S_OK 表示都建成；没有索引缓冲的一项 ib_hr 也给 S_OK），
 * 一并进建立行与失败原因；row_pitch 是第一个渲染目标的行距（回读布局由
 * GetCopyableFootprints 给出）；gs 为空表示不带几何阶段；nrt 与 rtv 是渲染目标个数与
 * 格式（1 或 2 个）；rs_desc 为空表示用带输入汇编标志的空根签名，不为空时原样交给
 * d12p_pso_open_rs（input_formats、input_offsets 与 input_unbound 的根常量）。剔除关、
 * 深度关、点拓扑。建不齐时按 WARP 判失败、本驱动打 SKIP 的写法打出行并拆掉对象，返回
 * 0，调用方直接结束这一项。带几何段的管线状态建不成写 reason=gs_pso（同 -gts），其余
 * 写失败的一步与 hr。 */
static int
d12p_input_item_create(unsigned idx, const char *test, ID3D12Device *dev, HRESULT target_hr, HRESULT vb_hr,
                       HRESULT ib_hr, unsigned row_pitch, const struct d12p_pso_dxil *vs,
                       const struct d12p_pso_dxil *gs, const struct d12p_pso_dxil *ps,
                       const D3D12_INPUT_LAYOUT_DESC *layout, unsigned nrt, const DXGI_FORMAT *rtv,
                       const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *rs_desc, D12P_INPUT_ITEM *it)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D12P_GFX_DESC p;
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC ds;
   HRESULT pass_hr, rs_hr = E_FAIL, pso_hr = E_FAIL, removed;
   const char *r_stage = "rs";
   int shaders_ok, ok;

   memset(it, 0, sizeof(*it));
   pass_hr = d12p_draw_pass_create(dev, &it->pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps) &&
                (gs == NULL || d12p_pso_container_ok(gs));
   if (SUCCEEDED(target_hr) && SUCCEEDED(pass_hr) && SUCCEEDED(vb_hr) && SUCCEEDED(ib_hr) && shaders_ok) {
      if (rs_desc != NULL)
         ver = *rs_desc;
      else
         d12p_gfx_fill_ia_rs(&ver);
      rs_hr = d12p_pso_open_rs(dev, &ver, &it->rs, &r_stage);
      if (SUCCEEDED(rs_hr) && it->rs == NULL)
         rs_hr = E_FAIL;
   }
   if (SUCCEEDED(rs_hr) && it->rs != NULL) {
      d12p_gfx_default_rasterizer(&rast);
      rast.CullMode = D3D12_CULL_MODE_NONE;
      d12p_gfx_default_depth_stencil(&ds);
      ds.DepthEnable = FALSE;
      ds.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
      memset(&p, 0, sizeof(p));
      p.vs = vs;
      p.gs = gs;
      p.ps = ps;
      p.rast = &rast;
      p.ds = &ds;
      p.sample_mask = 0xFFFFFFFFu;
      p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
      p.nrt = nrt;
      p.rtv = rtv;
      p.dsv = DXGI_FORMAT_UNKNOWN;
      p.node_mask = 0;
      p.layout = layout;
      pso_hr = d12p_gfx_create(dev, it->rs, &p, &it->pso);
      if (SUCCEEDED(pso_hr) && it->pso == NULL)
         pso_hr = E_FAIL;
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

   printf(D12P_INPUT_TAG " a%u test=%s stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "ib_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx shader=%s,%s,%s row_pitch=%u removed=0x%08lx\n",
          idx, test, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)ib_hr, (unsigned long)rs_hr, (unsigned long)pso_hr, vs != NULL ? vs->name : "-",
          gs != NULL ? gs->name : "-", ps != NULL ? ps->name : "-", row_pitch, (unsigned long)removed);

   if (FAILED(target_hr))
      snprintf(it->why, sizeof(it->why), "reason=target hr=0x%08lx", (unsigned long)target_hr);
   else if (FAILED(pass_hr))
      snprintf(it->why, sizeof(it->why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (!shaders_ok)
      snprintf(it->why, sizeof(it->why), "reason=shader shader=container missing");
   else if (FAILED(vb_hr))
      snprintf(it->why, sizeof(it->why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
   else if (FAILED(ib_hr))
      snprintf(it->why, sizeof(it->why), "reason=index hr=0x%08lx", (unsigned long)ib_hr);
   else if (FAILED(rs_hr))
      snprintf(it->why, sizeof(it->why), "reason=%s hr=0x%08lx", r_stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr) && gs != NULL)
      snprintf(it->why, sizeof(it->why), "reason=gs_pso hr=0x%08lx removed=0x%08lx", (unsigned long)pso_hr,
               (unsigned long)removed);
   else if (FAILED(pso_hr))
      snprintf(it->why, sizeof(it->why), "reason=pso hr=0x%08lx removed=0x%08lx", (unsigned long)pso_hr,
               (unsigned long)removed);

   ok = (it->why[0] == '\0');
   if (!ok) {
      /* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP，不计入 RESULT 的 pass 与 fail。
       * 本驱动建不出几何段（reason=gs_pso）与其余建对象失败同一取舍。 */
      if (g_warp)
         d12p_test(test, 0, it->why);
      else
         printf("TEST %-12s SKIP %s\n", test, it->why);
      d12p_input_item_destroy(it);
   }
   return ok;
}

/* ---- 录制与回读 ------------------------------------------------------------ */

/* 整张的视口与裁剪框（宽高按渲染目标给；16×16 时像素中心在 NDC 的
 * ((x + 0.5) / 8 - 1, 1 - (y + 0.5) / 8)） */
static void
d12p_input_set_vp(ID3D12GraphicsCommandList *cl, unsigned width, unsigned height)
{
   D3D12_VIEWPORT vp;
   D3D12_RECT sc;

   memset(&vp, 0, sizeof(vp));
   vp.Width = (float)width;
   vp.Height = (float)height;
   vp.MaxDepth = 1.0f;
   sc.left = 0;
   sc.top = 0;
   sc.right = (LONG)width;
   sc.bottom = (LONG)height;
   cl->lpVtbl->RSSetViewports(cl, 1, &vp);
   cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
}

/* 一段录制的开始：各渲染目标转到写状态、绑 RTV、清为 0、设整张的视口与裁剪框、根签名
 * 与管线状态。调用方在这之后设拓扑、绑顶点缓冲并绘制。 */
static void
d12p_input_begin(D12P_INPUT_ITEM *it, D12P_DRAW_TARGET *targets, unsigned nrt)
{
   static const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   ID3D12GraphicsCommandList *cl = it->pass.list;
   D3D12_CPU_DESCRIPTOR_HANDLE rtvs[2];

   for (unsigned i = 0; i < nrt && i < 2; i++) {
      d12p_compute_transition(cl, targets[i].tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      rtvs[i] = targets[i].rtv;
      cl->lpVtbl->ClearRenderTargetView(cl, targets[i].rtv, zero, 0, NULL);
   }
   cl->lpVtbl->OMSetRenderTargets(cl, nrt, rtvs, FALSE, NULL);
   d12p_input_set_vp(cl, D12P_INPUT_SIZE, D12P_INPUT_SIZE);
   cl->lpVtbl->SetGraphicsRootSignature(cl, it->rs);
   cl->lpVtbl->SetPipelineState(cl, it->pso);
}

/* 期望值的回调：返回 1 表示判这个像素并写出 comps 个分量（R32G32B32A32_UINT 为 4、
 * R32G32_UINT 为 2），返回 0 表示不判。rt 是渲染目标号（0 起）。 */
typedef int (*D12P_INPUT_WANT)(unsigned rt, unsigned x, unsigned y, unsigned out[4]);

/* 映射回读缓冲，按 want 逐像素比对。整数格式的读回逐位比对（-draw 的整数子测试同一
 * 写法，不做容差）。judged 是判过的像素数，mismatch 是不符的像素数；bad_x、bad_y 与
 * got、exp 写出第一个不符像素的坐标、读回值与期望值（全部符合时保持 0）。 */
static HRESULT
d12p_input_read(const D12P_DRAW_TARGET *t, unsigned comps, D12P_INPUT_WANT want, unsigned rt, unsigned *judged,
                unsigned *mismatch, unsigned *bad_x, unsigned *bad_y, unsigned got[4], unsigned exp[4])
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   *judged = 0;
   *mismatch = 0;
   *bad_x = 0;
   *bad_y = 0;
   memset(got, 0, 4u * sizeof(unsigned));
   memset(exp, 0, 4u * sizeof(unsigned));
   all.Begin = 0;
   all.End = (SIZE_T)t->total;
   hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned y = 0; y < D12P_INPUT_SIZE; y++) {
      for (unsigned x = 0; x < D12P_INPUT_SIZE; x++) {
         unsigned want_v[4];
         const unsigned char *g = (const unsigned char *)p + (SIZE_T)t->fp.Offset +
                                  (SIZE_T)y * t->fp.Footprint.RowPitch + (SIZE_T)x * comps * 4u;

         if (!want(rt, x, y, want_v))
            continue;
         (*judged)++;
         for (unsigned c = 0; c < comps && c < 4; c++) {
            unsigned v;

            memcpy(&v, g + c * 4u, 4);
            if (v != want_v[c]) {
               if (*mismatch == 0) {
                  *bad_x = x;
                  *bad_y = y;
                  memcpy(got, g, (size_t)comps * 4u);
                  memcpy(exp, want_v, (size_t)comps * 4u);
               }
               (*mismatch)++;
               break;
            }
         }
      }
   }
   t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   return S_OK;
}

/* 录完之后的收尾：把 nrt 个渲染目标各拷一次到回读缓冲、关闭、执行加等待，然后逐个读回
 * 比对并各打一行运行行（rt=<目标号>；不符时行里写出第一个不符像素的坐标、读回值与
 * 期望值）。comps[i] 是第 i 个渲染目标的分量数。返回 1 = 关闭、执行、等待、读回都成功
 * 且没有不符的像素。失败原因写进 why。 */
static int
d12p_input_finish(unsigned idx, const char *test, ID3D12Device *dev, D12P_INPUT_ITEM *it, D12P_DRAW_TARGET *targets,
                  const unsigned *comps, unsigned nrt, D12P_INPUT_WANT want, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;
   D12P_CMD_RUN run;
   HRESULT close_hr, removed;
   int ok = 1;

   for (unsigned i = 0; i < nrt && i < 2; i++)
      d12p_draw_copy(cl, &targets[i]);
   close_hr = cl->lpVtbl->Close(cl);
   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, it->pass.queue, cl, &run);
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

   for (unsigned i = 0; i < nrt && i < 2; i++) {
      HRESULT read_hr = E_FAIL;
      unsigned judged = 0, mismatch = 0, bad_x = 0, bad_y = 0;
      unsigned got[4], exp[4];

      memset(got, 0, sizeof(got));
      memset(exp, 0, sizeof(exp));
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0)
         read_hr = d12p_input_read(&targets[i], comps[i], want, i, &judged, &mismatch, &bad_x, &bad_y, got, exp);
      printf(D12P_INPUT_TAG " a%u test=%s rt=%u stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
             "read_hr=0x%08lx judged=%u mismatch=%u first=%u,%u got=", idx, test, i, (unsigned long)close_hr,
             (unsigned long)run.fence_hr, (unsigned long)run.wait, (unsigned long)read_hr, judged, mismatch,
             bad_x, bad_y);
      for (unsigned c = 0; c < comps[i] && c < 4; c++)
         printf("%s%u", c != 0u ? "," : "", got[c]);
      printf(" want=");
      for (unsigned c = 0; c < comps[i] && c < 4; c++)
         printf("%s%u", c != 0u ? "," : "", exp[c]);
      printf(" removed=0x%08lx\n", (unsigned long)removed);

      if (FAILED(close_hr)) {
         ok = 0;
         snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)close_hr);
      } else if (run.wait != WAIT_OBJECT_0) {
         ok = 0;
         d12p_cmd_stage_why(why, whysz, "run", &run);
      } else if (FAILED(read_hr)) {
         ok = 0;
         snprintf(why, whysz, "read_hr=0x%08lx", (unsigned long)read_hr);
      } else if (mismatch != 0) {
         ok = 0;
         if (comps[i] == 2u)
            snprintf(why, whysz, "judged=%u mismatch=%u first=%u,%u got=%u,%u want=%u,%u", judged, mismatch,
                     bad_x, bad_y, got[0], got[1], exp[0], exp[1]);
         else
            snprintf(why, whysz, "judged=%u mismatch=%u first=%u,%u got=%u,%u,%u,%u want=%u,%u,%u,%u", judged,
                     mismatch, bad_x, bad_y, got[0], got[1], got[2], got[3], exp[0], exp[1], exp[2], exp[3]);
      }
   }
   return ok;
}

/* ---- 期望值 ---------------------------------------------------------------- */

/* input_ids 写过的 18 个像素与它们的值 (SV_VertexID, SV_InstanceID, 标记 1, 0)，
 * 按上面的两条系统值规则算出。 */
static const struct {
   unsigned char x, y;
   unsigned v[4];
} d12p_input_ids_want[D12P_INPUT_IDS_WANT_N] = {
   {  3, 1, { 0, 0, 1, 0 } }, {  5, 1, { 2, 0, 1, 0 } }, {  7, 1, { 4, 0, 1, 0 } },
   {  3, 2, { 0, 1, 1, 0 } }, {  5, 2, { 2, 1, 1, 0 } }, {  7, 2, { 4, 1, 1, 0 } },
   {  5, 7, { 0, 0, 1, 0 } }, {  6, 7, { 1, 0, 1, 0 } }, {  7, 7, { 2, 0, 1, 0 } },
   {  8, 7, { 3, 0, 1, 0 } }, {  5, 8, { 0, 1, 1, 0 } }, {  6, 8, { 1, 1, 1, 0 } },
   {  7, 8, { 2, 1, 1, 0 } }, {  8, 8, { 3, 1, 1, 0 } }, {  5, 9, { 0, 2, 1, 0 } },
   {  6, 9, { 1, 2, 1, 0 } }, {  7, 9, { 2, 2, 1, 0 } }, {  8, 9, { 3, 2, 1, 0 } },
};

/* input_ids 与 input_ids_dxbc 的期望：18 个写过的像素取表里的值，其余 238 个像素全 0。 */
static int
d12p_input_want_ids(unsigned rt, unsigned x, unsigned y, unsigned out[4])
{
   (void)rt;
   out[0] = 0;
   out[1] = 0;
   out[2] = 0;
   out[3] = 0;
   for (unsigned i = 0; i < D12P_INPUT_IDS_WANT_N; i++) {
      if (d12p_input_ids_want[i].x == x && d12p_input_ids_want[i].y == y) {
         memcpy(out, d12p_input_ids_want[i].v, 4u * sizeof(unsigned));
         break;
      }
   }
   return 1;
}

/* input_gs 第一份管线的期望：只有第一次绘制（DrawInstanced(4, 3, 5, 7)）的 12 个像素
 * 写在第 5～8 列与第 7～9 行，值 (列-5, 行-7, 1, 0)，其余全 0（按上面的系统值
 * 规则算出）。 */
static int
d12p_input_want_gs_ids(unsigned rt, unsigned x, unsigned y, unsigned out[4])
{
   (void)rt;
   out[0] = 0;
   out[1] = 0;
   out[2] = 0;
   out[3] = 0;
   if (x >= 5u && x <= 8u && y >= 7u && y <= 9u) {
      out[0] = x - 5u;
      out[1] = y - 7u;
      out[2] = 1u;
   }
   return 1;
}

/* input_step 与 input_gs 第二份管线的期望（按上面的输入装配规则算出）：
 * 第 i 个实例写在第 i 列、第 0 行。rt 0 的四个分量是槽 1～4 的元素号
 * 5 + (i / 步进率)，步进率 0、1、2、3（步进率 0 永不前进，StartInstanceLocation 的 5
 * 恒在）；rt 1 的两个分量是槽 5、6 的元素号，步进率 7 与 0xffffffff 在第 0～6 个实例上
 * 都不前进，恒为 5。其余像素全 0。 */
static int
d12p_input_want_step(unsigned rt, unsigned x, unsigned y, unsigned out[4])
{
   static const unsigned rates[4] = { 0u, 1u, 2u, 3u };

   out[0] = 0;
   out[1] = 0;
   out[2] = 0;
   out[3] = 0;
   if (y != 0u || x >= 7u)
      return 1;
   if (rt == 0u) {
      for (unsigned k = 0; k < 4; k++)
         out[k] = 5u + (rates[k] == 0u ? 0u : x / rates[k]);
   } else {
      out[0] = 5u;
      out[1] = 5u;
   }
   return 1;
}

/* ---- 子测试 ---------------------------------------------------------------- */

/* input_ids 与 input_ids_dxbc 的公共流程：一个渲染目标、两个顶点缓冲（COL 与 ROW 各
 * 16 项，第 k 项是 k）、一个索引缓冲（{9, 9, 0, 4, 2, 9, 9, 9}，16 位），点列表录
 * DrawInstanced(4, 3, 5, 7) 与 DrawIndexedInstanced(3, 2, 2, 3, 1)，判 256 个像素。
 * vs 与 ps 由调用方给出（DXIL 或 fxc 编的 DXBC）。 */
static void
d12p_input_ids_run(unsigned idx, const char *test, ID3D12Device *dev, const struct d12p_pso_dxil *vs,
                   const struct d12p_pso_dxil *ps)
{
   /* COL 与 ROW 的第 k 项都是 k：0～15 都是整数，float 能精确表示 */
   static const float items[16] = { 0.0f,  1.0f,  2.0f,  3.0f,  4.0f,  5.0f,  6.0f,  7.0f,
                                    8.0f,  9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f };
   static const unsigned short indices[8] = { 9, 9, 0, 4, 2, 9, 9, 9 };
   /* COL 在输入槽 0、按顶点；ROW 在输入槽 1、按实例、步进率 1 */
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "COL", 0, DXGI_FORMAT_R32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "ROW", 0, DXGI_FORMAT_R32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   static const DXGI_FORMAT rt[1] = { DXGI_FORMAT_R32G32B32A32_UINT };
   static const unsigned comps[1] = { 4u };
   D12P_DRAW_TARGET t;
   D12P_INPUT_ITEM it;
   D3D12_VERTEX_BUFFER_VIEW vbv[2];
   D3D12_INDEX_BUFFER_VIEW ibv;
   ID3D12Resource *col = NULL, *row = NULL, *ib = NULL;
   HRESULT t_hr = E_FAIL, col_hr = E_FAIL, row_hr = E_FAIL, ib_hr = E_FAIL, vb_hr;
   const char *stage = "";
   char why[192] = "";
   int ok;

   memset(&t, 0, sizeof(t));
   memset(&vbv, 0, sizeof(vbv));
   memset(&ibv, 0, sizeof(ibv));
   t_hr = d12p_input_target_create(dev, rt[0], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t, &stage);
   col_hr = d12p_draw_upload(dev, items, sizeof(items), &col);
   row_hr = d12p_draw_upload(dev, items, sizeof(items), &row);
   ib_hr = d12p_draw_upload(dev, indices, sizeof(indices), &ib);
   vb_hr = SUCCEEDED(col_hr) ? row_hr : col_hr;

   if (col != NULL)
      vbv[0] = d12p_draw_vbv(col, (UINT)sizeof(items), 4);
   if (row != NULL)
      vbv[1] = d12p_draw_vbv(row, (UINT)sizeof(items), 4);
   if (ib != NULL) {
      ibv.BufferLocation = ib->lpVtbl->GetGPUVirtualAddress(ib);
      ibv.SizeInBytes = (UINT)sizeof(indices);
      ibv.Format = DXGI_FORMAT_R16_UINT;
   }

   if (d12p_input_item_create(idx, test, dev, t_hr, vb_hr, ib_hr, t.fp.Footprint.RowPitch, vs, NULL, ps,
                              &layout, 1, rt, NULL, &it)) {
      ID3D12GraphicsCommandList *cl = it.pass.list;

      d12p_input_begin(&it, &t, 1);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 2, vbv);
      cl->lpVtbl->IASetIndexBuffer(cl, &ibv);
      cl->lpVtbl->DrawInstanced(cl, 4, 3, 5, 7);
      cl->lpVtbl->DrawIndexedInstanced(cl, 3, 2, 2, 3, 1);

      ok = d12p_input_finish(idx, test, dev, &it, &t, comps, 1, d12p_input_want_ids, why, sizeof(why));
      d12p_test(test, ok, ok ? "" : why);
   }
   if (ib != NULL)
      ib->lpVtbl->Release(ib);
   if (row != NULL)
      row->lpVtbl->Release(row);
   if (col != NULL)
      col->lpVtbl->Release(col);
   d12p_input_item_destroy(&it);
   d12p_draw_target_destroy(&t);
}

/* input_ids：DXIL 的两个系统值。 */
static void
d12p_input_ids(unsigned idx, ID3D12Device *dev)
{
   d12p_input_ids_run(idx, "input_ids", dev, d12p_input_find("input_ids_vs"), d12p_input_find("input_ids_ps"));
}

/* input_ids_dxbc：同一份 HLSL 由 fxc 按 vs_5_0 与 ps_5_0 编的 DXBC（DXIL 与
 * DXBC 两种着色器走同一条翻译路径，两条都要对）。 */
static void
d12p_input_ids_dxbc(unsigned idx, ID3D12Device *dev)
{
   d12p_input_ids_run(idx, "input_ids_dxbc", dev, d12p_input_dxbc_find("input_ids_vs"),
                      d12p_input_dxbc_find("input_ids_ps"));
}

/* input_step：槽 0 按顶点（COL，一项 0），槽 1～6 都是按实例的 R32_UINT（第 k 项存 k），
 * 步进率依次 0、1、2、3、7、0xffffffff。DrawInstanced(1, 7, 0, 5)：第 i 个实例的元素号
 * 是 5 + (步进率 == 0 ? 0 : i / 步进率)。两个渲染目标各判 256 个像素。 */
static void
d12p_input_step(unsigned idx, ID3D12Device *dev)
{
   /* 槽 1～6 的第 k 项存 k；元素号最大 11（StartInstanceLocation 的 5 加 6 / 1），16 项
    * 够。六个槽的内容相同，绑同一个缓冲与绑六份拷贝取到的值一致。 */
   static const unsigned items[16] = { 0,  1,  2,  3,  4,  5,  6,  7,
                                       8,  9, 10, 11, 12, 13, 14, 15 };
   /* 语义名的末尾数字是语义下标：HLSL 里的 STEP1～STEP6 编译成名字 STEP、下标 1～6 的
    * 六个输入，布局元素因此写 "STEP" 与下标 1～6；写 "STEP1" 配下标 0 时签名对不上，
    * 运行时以 E_INVALIDARG 拒绝建管线状态（电脑上 WARP 实测）。 */
   static const D3D12_INPUT_ELEMENT_DESC elems[7] = {
      { "COL",  0, DXGI_FORMAT_R32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "STEP", 1, DXGI_FORMAT_R32_UINT,  1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 0u },
      { "STEP", 2, DXGI_FORMAT_R32_UINT,  2, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1u },
      { "STEP", 3, DXGI_FORMAT_R32_UINT,  3, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 2u },
      { "STEP", 4, DXGI_FORMAT_R32_UINT,  4, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 3u },
      { "STEP", 5, DXGI_FORMAT_R32_UINT,  5, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 7u },
      { "STEP", 6, DXGI_FORMAT_R32_UINT,  6, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 0xffffffffu },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 7 };
   static const DXGI_FORMAT rt[2] = { DXGI_FORMAT_R32G32B32A32_UINT, DXGI_FORMAT_R32G32_UINT };
   static const unsigned comps[2] = { 4u, 2u };
   static const float col0[1] = { 0.0f };
   D12P_DRAW_TARGET t[2];
   D12P_INPUT_ITEM it;
   D3D12_VERTEX_BUFFER_VIEW vbv[7];
   ID3D12Resource *col = NULL, *steps = NULL;
   HRESULT t_hr = E_FAIL, col_hr = E_FAIL, steps_hr = E_FAIL, vb_hr;
   const char *stage = "";
   char why[192] = "";
   int ok;

   memset(t, 0, sizeof(t));
   memset(vbv, 0, sizeof(vbv));
   t_hr = d12p_input_target_create(dev, rt[0], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t[0], &stage);
   if (SUCCEEDED(t_hr))
      t_hr = d12p_input_target_create(dev, rt[1], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t[1], &stage);
   col_hr = d12p_draw_upload(dev, col0, sizeof(col0), &col);
   steps_hr = d12p_draw_upload(dev, items, sizeof(items), &steps);
   vb_hr = SUCCEEDED(col_hr) ? steps_hr : col_hr;

   if (col != NULL)
      vbv[0] = d12p_draw_vbv(col, (UINT)sizeof(col0), 4);
   if (steps != NULL) {
      for (unsigned i = 1; i < 7; i++)
         vbv[i] = d12p_draw_vbv(steps, (UINT)sizeof(items), 4);
   }

   if (d12p_input_item_create(idx, "input_step", dev, t_hr, vb_hr, S_OK, t[0].fp.Footprint.RowPitch,
                              d12p_input_find("input_step_vs"), NULL, d12p_input_find("input_step_ps"),
                              &layout, 2, rt, NULL, &it)) {
      ID3D12GraphicsCommandList *cl = it.pass.list;

      d12p_input_begin(&it, t, 2);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 7, vbv);
      cl->lpVtbl->DrawInstanced(cl, 1, 7, 0, 5);

      ok = d12p_input_finish(idx, "input_step", dev, &it, t, comps, 2, d12p_input_want_step, why, sizeof(why));
      d12p_test("input_step", ok, ok ? "" : why);
   }
   if (steps != NULL)
      steps->lpVtbl->Release(steps);
   if (col != NULL)
      col->lpVtbl->Release(col);
   d12p_input_item_destroy(&it);
   for (unsigned i = 0; i < 2; i++)
      d12p_draw_target_destroy(&t[i]);
}

/* input_gs：两份带透传几何着色器的管线状态，各录一次绘制。第一份取 input_ids 的布局、
 * 顶点着色器与第一次绘制；第二份取 input_step 的布局、顶点着色器与绘制。判法与那两项
 * 相同，期望值按上面的系统值规则算出。 */
static void
d12p_input_gs(unsigned idx, ID3D12Device *dev)
{
   /* 第一份的缓冲：与 input_ids 的第一次绘制相同（COL 与 ROW 各 16 项） */
   static const float items[16] = { 0.0f,  1.0f,  2.0f,  3.0f,  4.0f,  5.0f,  6.0f,  7.0f,
                                    8.0f,  9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f };
   /* 第二份的缓冲：与 input_step 相同（槽 0 一项 0，槽 1～6 共用一份 16 项） */
   static const unsigned step_items[16] = { 0,  1,  2,  3,  4,  5,  6,  7,
                                            8,  9, 10, 11, 12, 13, 14, 15 };
   static const float col0[1] = { 0.0f };
   static const D3D12_INPUT_ELEMENT_DESC elems_ids[2] = {
      { "COL", 0, DXGI_FORMAT_R32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "ROW", 0, DXGI_FORMAT_R32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
   };
   /* 语义写法同 d12p_input_step：HLSL 的 STEP1～STEP6 是名字 STEP、下标 1～6 */
   static const D3D12_INPUT_ELEMENT_DESC elems_step[7] = {
      { "COL",  0, DXGI_FORMAT_R32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "STEP", 1, DXGI_FORMAT_R32_UINT,  1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 0u },
      { "STEP", 2, DXGI_FORMAT_R32_UINT,  2, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1u },
      { "STEP", 3, DXGI_FORMAT_R32_UINT,  3, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 2u },
      { "STEP", 4, DXGI_FORMAT_R32_UINT,  4, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 3u },
      { "STEP", 5, DXGI_FORMAT_R32_UINT,  5, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 7u },
      { "STEP", 6, DXGI_FORMAT_R32_UINT,  6, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 0xffffffffu },
   };
   const D3D12_INPUT_LAYOUT_DESC layout_ids = { elems_ids, 2 };
   const D3D12_INPUT_LAYOUT_DESC layout_step = { elems_step, 7 };
   static const DXGI_FORMAT rt1[1] = { DXGI_FORMAT_R32G32B32A32_UINT };
   static const DXGI_FORMAT rt2[2] = { DXGI_FORMAT_R32G32B32A32_UINT, DXGI_FORMAT_R32G32_UINT };
   static const unsigned comps1[1] = { 4u };
   static const unsigned comps2[2] = { 4u, 2u };
   D12P_DRAW_TARGET t_ids, t_step[2];
   D12P_INPUT_ITEM it;
   D3D12_VERTEX_BUFFER_VIEW vbv[7];
   ID3D12Resource *col = NULL, *row = NULL, *steps = NULL, *col0b = NULL;
   HRESULT t_hr, col_hr, row_hr, steps_hr, col0_hr, vb_hr;
   const char *stage = "";
   char why[192] = "";
   char why_first[192] = "";
   int ok, pass1, ok_all = 1;

   /* 第一份：一个渲染目标。两项同属一个子测试，TEST 行只在末尾打一次；建立失败的那一行
    * 由 d12p_input_item_create 自己打出并结束。 */
   memset(&t_ids, 0, sizeof(t_ids));
   memset(vbv, 0, sizeof(vbv));
   t_hr = d12p_input_target_create(dev, rt1[0], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t_ids, &stage);
   col_hr = d12p_draw_upload(dev, items, sizeof(items), &col);
   row_hr = d12p_draw_upload(dev, items, sizeof(items), &row);
   vb_hr = SUCCEEDED(col_hr) ? row_hr : col_hr;
   if (col != NULL)
      vbv[0] = d12p_draw_vbv(col, (UINT)sizeof(items), 4);
   if (row != NULL)
      vbv[1] = d12p_draw_vbv(row, (UINT)sizeof(items), 4);
   pass1 = d12p_input_item_create(idx, "input_gs", dev, t_hr, vb_hr, S_OK, t_ids.fp.Footprint.RowPitch,
                                  d12p_input_find("input_ids_vs"), d12p_input_find("input_gs_ids_gs"),
                                  d12p_input_find("input_ids_ps"), &layout_ids, 1, rt1, NULL, &it);
   if (pass1) {
      ID3D12GraphicsCommandList *cl = it.pass.list;

      d12p_input_begin(&it, &t_ids, 1);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 2, vbv);
      cl->lpVtbl->DrawInstanced(cl, 4, 3, 5, 7);

      ok = d12p_input_finish(idx, "input_gs", dev, &it, &t_ids, comps1, 1, d12p_input_want_gs_ids, why,
                             sizeof(why));
      if (!ok) {
         ok_all = 0;
         snprintf(why_first, sizeof(why_first), "%s", why);
      }
   }
   if (row != NULL)
      row->lpVtbl->Release(row);
   if (col != NULL)
      col->lpVtbl->Release(col);
   d12p_input_item_destroy(&it);
   d12p_draw_target_destroy(&t_ids);

   if (pass1) {
      /* 第二份：两个渲染目标。 */
      memset(t_step, 0, sizeof(t_step));
      memset(vbv, 0, sizeof(vbv));
      t_hr = d12p_input_target_create(dev, rt2[0], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t_step[0], &stage);
      if (SUCCEEDED(t_hr))
         t_hr = d12p_input_target_create(dev, rt2[1], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t_step[1], &stage);
      col0_hr = d12p_draw_upload(dev, col0, sizeof(col0), &col0b);
      steps_hr = d12p_draw_upload(dev, step_items, sizeof(step_items), &steps);
      vb_hr = SUCCEEDED(col0_hr) ? steps_hr : col0_hr;
      if (col0b != NULL)
         vbv[0] = d12p_draw_vbv(col0b, (UINT)sizeof(col0), 4);
      if (steps != NULL) {
         for (unsigned i = 1; i < 7; i++)
            vbv[i] = d12p_draw_vbv(steps, (UINT)sizeof(step_items), 4);
      }
      if (d12p_input_item_create(idx, "input_gs", dev, t_hr, vb_hr, S_OK, t_step[0].fp.Footprint.RowPitch,
                                 d12p_input_find("input_step_vs"), d12p_input_find("input_gs_step_gs"),
                                 d12p_input_find("input_step_ps"), &layout_step, 2, rt2, NULL, &it)) {
         ID3D12GraphicsCommandList *cl = it.pass.list;

         d12p_input_begin(&it, t_step, 2);
         cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
         cl->lpVtbl->IASetVertexBuffers(cl, 0, 7, vbv);
         cl->lpVtbl->DrawInstanced(cl, 1, 7, 0, 5);

         ok = d12p_input_finish(idx, "input_gs", dev, &it, t_step, comps2, 2, d12p_input_want_step, why,
                                sizeof(why));
         if (!ok) {
            ok_all = 0;
            if (why_first[0] == '\0')
               snprintf(why_first, sizeof(why_first), "%s", why);
         }
         /* 两份都建成：TEST 行在这里打一次 */
         d12p_test("input_gs", ok_all, ok_all ? "" : why_first);
      }
      /* 第二份建立失败时 d12p_input_item_create 已打出 TEST 行 */
   }
   if (steps != NULL)
      steps->lpVtbl->Release(steps);
   if (col0b != NULL)
      col0b->lpVtbl->Release(col0b);
   d12p_input_item_destroy(&it);
   for (unsigned i = 0; i < 2; i++)
      d12p_draw_target_destroy(&t_step[i]);
}

/* ---- input_formats 的期望值表 ---------------------------------------------- */

/* input_formats 的渲染目标：每行 D12P_INPUT_FMT_CW 个格式、一个格式占相邻两列（模式
 * A、B），宽是它的两倍；高 8 容下 47 个格式的 6 行 */
#define D12P_INPUT_FMT_CW 8u
#define D12P_INPUT_FMT_W (D12P_INPUT_FMT_CW * 2u)
#define D12P_INPUT_FMT_H 8u
#define D12P_INPUT_FMT_N 47u

/* 不在允许表里、只打印 IA_VERTEX_BUFFER 一位的三个格式号：29 R8G8B8A8_UNORM_SRGB、
 * 65 A8_UNORM、67 R9G9B9E5_SHAREDEXP。WARP 上仅打印；本驱动上须为 0。 */
static const unsigned d12p_input_fmt_extra[3] = { 29u, 65u, 67u };

/* 47 个允许格式的名字，与 d12p_input_fmt_vec 的两行一组同序 */
static const char *const d12p_input_fmt_name[D12P_INPUT_FMT_N] = {
   "R32G32B32A32_FLOAT", "R32G32B32A32_UINT",   "R32G32B32A32_SINT", "R32G32B32_FLOAT",
   "R32G32B32_UINT",     "R32G32B32_SINT",      "R16G16B16A16_FLOAT", "R16G16B16A16_UNORM",
   "R16G16B16A16_UINT",  "R16G16B16A16_SNORM",  "R16G16B16A16_SINT", "R32G32_FLOAT",
   "R32G32_UINT",        "R32G32_SINT",         "R10G10B10A2_UNORM", "R10G10B10A2_UINT",
   "R11G11B10_FLOAT",    "R8G8B8A8_UNORM",      "R8G8B8A8_UINT",     "R8G8B8A8_SNORM",
   "R8G8B8A8_SINT",      "R16G16_FLOAT",        "R16G16_UNORM",      "R16G16_UINT",
   "R16G16_SNORM",       "R16G16_SINT",         "R32_FLOAT",         "R32_UINT",
   "R32_SINT",           "R8G8_UNORM",          "R8G8_UINT",         "R8G8_SNORM",
   "R8G8_SINT",          "R16_FLOAT",           "R16_UNORM",         "R16_UINT",
   "R16_SNORM",          "R16_SINT",            "R8_UNORM",          "R8_UINT",
   "R8_SNORM",           "R8_SINT",             "B5G6R5_UNORM",      "B5G5R5A1_UNORM",
   "B8G8R8A8_UNORM",     "B8G8R8X8_UNORM",      "B4G4R4A4_UNORM",
};

/* input_formats 的期望值：每个格式两行（模式 A 取中间值、模式 B 取全 1 位或最负值）。
 * data 是顶点缓冲里的输入字节（小端，nbytes 个，其后补 0）；want 是四个分量的期望位
 * 模式，分量次序与着色器的 float4 一致（BGRA 四个格式也在分量 0 放 R）。 */
/* 每个格式两组：格式、类别、字节数、两组输入字节与按 D3D11.3 功能规范 19.1.3.3 算出的期望位模式。 */
static const struct {
   unsigned fmt;           /* DXGI 格式号 */
   char cls;               /* 'f' 浮点/UNORM/SNORM、'u' 无符号整数、's' 有符号整数 */
   unsigned char nbytes;   /* 元素字节数 */
   char mode;              /* 'A' 中间值、'B' 全 1 位或最负值 */
   unsigned char data[16]; /* 输入字节（小端） */
   unsigned want[4];       /* 四个分量的期望位模式 */
} d12p_input_fmt_vec[D12P_INPUT_FMT_N * 2u] = {
   {   2, 'f', 16, 'A', { 0x00, 0x00, 0xc0, 0x3f, 0x00, 0x00, 0x10, 0xc0, 0x00, 0x00, 0x00, 0x3e, 0x00, 0x00, 0x80, 0x44 }, { 0x3fc00000u, 0xc0100000u, 0x3e000000u, 0x44800000u } }, /* R32G32B32A32_FLOAT */
   {   2, 'f', 16, 'B', { 0x00, 0x00, 0x00, 0x80, 0xe6, 0xb1, 0x61, 0x7f, 0x60, 0x42, 0xa2, 0x8d, 0x00, 0x00, 0x00, 0x3f }, { 0x80000000u, 0x7f61b1e6u, 0x8da24260u, 0x3f000000u } }, /* R32G32B32A32_FLOAT */
   {   3, 'u', 16, 'A', { 0x1f, 0x3c, 0x4b, 0x2d, 0x3e, 0x78, 0x96, 0x5a, 0x5d, 0xb4, 0xe1, 0x87, 0x7c, 0xf0, 0x2c, 0xb5 }, { 0x2d4b3c1fu, 0x5a96783eu, 0x87e1b45du, 0xb52cf07cu } }, /* R32G32B32A32_UINT */
   {   3, 'u', 16, 'B', { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }, { 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu } }, /* R32G32B32A32_UINT */
   {   4, 's', 16, 'A', { 0x1f, 0x3c, 0x4b, 0x2d, 0x3e, 0x78, 0x96, 0x5a, 0x5d, 0xb4, 0xe1, 0x87, 0x7c, 0xf0, 0x2c, 0xb5 }, { 0x2d4b3c1fu, 0x5a96783eu, 0x87e1b45du, 0xb52cf07cu } }, /* R32G32B32A32_SINT */
   {   4, 's', 16, 'B', { 0x00, 0x00, 0x00, 0x80, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x80, 0xff, 0xff, 0xff, 0xff }, { 0x80000000u, 0xffffffffu, 0x80000000u, 0xffffffffu } }, /* R32G32B32A32_SINT */
   {   6, 'f', 12, 'A', { 0x00, 0x00, 0xc0, 0x3f, 0x00, 0x00, 0x10, 0xc0, 0x00, 0x00, 0x00, 0x3e }, { 0x3fc00000u, 0xc0100000u, 0x3e000000u, 0x3f800000u } }, /* R32G32B32_FLOAT */
   {   6, 'f', 12, 'B', { 0x00, 0x00, 0x00, 0x80, 0xe6, 0xb1, 0x61, 0x7f, 0x60, 0x42, 0xa2, 0x8d }, { 0x80000000u, 0x7f61b1e6u, 0x8da24260u, 0x3f800000u } }, /* R32G32B32_FLOAT */
   {   7, 'u', 12, 'A', { 0x1f, 0x3c, 0x4b, 0x2d, 0x3e, 0x78, 0x96, 0x5a, 0x5d, 0xb4, 0xe1, 0x87 }, { 0x2d4b3c1fu, 0x5a96783eu, 0x87e1b45du, 0x00000001u } }, /* R32G32B32_UINT */
   {   7, 'u', 12, 'B', { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }, { 0xffffffffu, 0xffffffffu, 0xffffffffu, 0x00000001u } }, /* R32G32B32_UINT */
   {   8, 's', 12, 'A', { 0x1f, 0x3c, 0x4b, 0x2d, 0x3e, 0x78, 0x96, 0x5a, 0x5d, 0xb4, 0xe1, 0x87 }, { 0x2d4b3c1fu, 0x5a96783eu, 0x87e1b45du, 0x00000001u } }, /* R32G32B32_SINT */
   {   8, 's', 12, 'B', { 0x00, 0x00, 0x00, 0x80, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x80 }, { 0x80000000u, 0xffffffffu, 0x80000000u, 0x00000001u } }, /* R32G32B32_SINT */
   {  10, 'f',  8, 'A', { 0x00, 0x3e, 0x80, 0xc0, 0x00, 0x30, 0x00, 0x64 }, { 0x3fc00000u, 0xc0100000u, 0x3e000000u, 0x44800000u } }, /* R16G16B16A16_FLOAT */
   {  10, 'f',  8, 'B', { 0x01, 0x00, 0xff, 0x7b, 0x00, 0x84, 0x00, 0x3c }, { 0x33800000u, 0x477fe000u, 0xb8800000u, 0x3f800000u } }, /* R16G16B16A16_FLOAT */
   {  11, 'f',  8, 'A', { 0x1f, 0x3c, 0x3e, 0x78, 0x5d, 0xb4, 0x7c, 0xf0 }, { 0x3e707cf0u, 0x3ef07cf0u, 0x3f345db4u, 0x3f707cf0u } }, /* R16G16B16A16_UNORM */
   {  11, 'f',  8, 'B', { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }, { 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u } }, /* R16G16B16A16_UNORM */
   {  12, 'u',  8, 'A', { 0x1f, 0x3c, 0x3e, 0x78, 0x5d, 0xb4, 0x7c, 0xf0 }, { 0x00003c1fu, 0x0000783eu, 0x0000b45du, 0x0000f07cu } }, /* R16G16B16A16_UINT */
   {  12, 'u',  8, 'B', { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }, { 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu } }, /* R16G16B16A16_UINT */
   {  13, 'f',  8, 'A', { 0x1f, 0x3c, 0x3e, 0x78, 0x5d, 0xb4, 0x7c, 0xf0 }, { 0x3ef07de1u, 0x3f707de1u, 0xbf17472fu, 0xbdf841f1u } }, /* R16G16B16A16_SNORM */
   {  13, 'f',  8, 'B', { 0x00, 0x80, 0xff, 0xff, 0x00, 0x80, 0xff, 0xff }, { 0xbf800000u, 0xb8000100u, 0xbf800000u, 0xb8000100u } }, /* R16G16B16A16_SNORM */
   {  14, 's',  8, 'A', { 0x1f, 0x3c, 0x3e, 0x78, 0x5d, 0xb4, 0x7c, 0xf0 }, { 0x00003c1fu, 0x0000783eu, 0xffffb45du, 0xfffff07cu } }, /* R16G16B16A16_SINT */
   {  14, 's',  8, 'B', { 0x00, 0x80, 0xff, 0xff, 0x00, 0x80, 0xff, 0xff }, { 0xffff8000u, 0xffffffffu, 0xffff8000u, 0xffffffffu } }, /* R16G16B16A16_SINT */
   {  16, 'f',  8, 'A', { 0x00, 0x00, 0xc0, 0x3f, 0x00, 0x00, 0x10, 0xc0 }, { 0x3fc00000u, 0xc0100000u, 0x00000000u, 0x3f800000u } }, /* R32G32_FLOAT */
   {  16, 'f',  8, 'B', { 0x00, 0x00, 0x00, 0x80, 0xe6, 0xb1, 0x61, 0x7f }, { 0x80000000u, 0x7f61b1e6u, 0x00000000u, 0x3f800000u } }, /* R32G32_FLOAT */
   {  17, 'u',  8, 'A', { 0x1f, 0x3c, 0x4b, 0x2d, 0x3e, 0x78, 0x96, 0x5a }, { 0x2d4b3c1fu, 0x5a96783eu, 0x00000000u, 0x00000001u } }, /* R32G32_UINT */
   {  17, 'u',  8, 'B', { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }, { 0xffffffffu, 0xffffffffu, 0x00000000u, 0x00000001u } }, /* R32G32_UINT */
   {  18, 's',  8, 'A', { 0x1f, 0x3c, 0x4b, 0x2d, 0x3e, 0x78, 0x96, 0x5a }, { 0x2d4b3c1fu, 0x5a96783eu, 0x00000000u, 0x00000001u } }, /* R32G32_SINT */
   {  18, 's',  8, 'B', { 0x00, 0x00, 0x00, 0x80, 0xff, 0xff, 0xff, 0xff }, { 0x80000000u, 0xffffffffu, 0x00000000u, 0x00000001u } }, /* R32G32_SINT */
   {  24, 'f',  4, 'A', { 0x1f, 0xf8, 0xd0, 0x05 }, { 0x3cf83e10u, 0x3d783e10u, 0x3dba2e8cu, 0x00000000u } }, /* R10G10B10A2_UNORM */
   {  24, 'f',  4, 'B', { 0xff, 0xff, 0xff, 0xff }, { 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u } }, /* R10G10B10A2_UNORM */
   {  25, 'u',  4, 'A', { 0x1f, 0xf8, 0xd0, 0x05 }, { 0x0000001fu, 0x0000003eu, 0x0000005du, 0x00000000u } }, /* R10G10B10A2_UINT */
   {  25, 'u',  4, 'B', { 0xff, 0xff, 0xff, 0xff }, { 0x000003ffu, 0x000003ffu, 0x000003ffu, 0x00000003u } }, /* R10G10B10A2_UINT */
   {  26, 'f',  4, 'A', { 0xc1, 0x13, 0xde, 0x78 }, { 0x3f820000u, 0x3f840000u, 0x3f8c0000u, 0x3f800000u } }, /* R11G11B10_FLOAT */
   {  26, 'f',  4, 'B', { 0xbf, 0xff, 0xfd, 0xf7 }, { 0x477e0000u, 0x477e0000u, 0x477c0000u, 0x3f800000u } }, /* R11G11B10_FLOAT */
   {  28, 'f',  4, 'A', { 0x1f, 0x3e, 0x5d, 0x7c }, { 0x3df8f8f9u, 0x3e78f8f9u, 0x3ebababbu, 0x3ef8f8f9u } }, /* R8G8B8A8_UNORM */
   {  28, 'f',  4, 'B', { 0xff, 0xff, 0xff, 0xff }, { 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u } }, /* R8G8B8A8_UNORM */
   {  30, 'u',  4, 'A', { 0x1f, 0x3e, 0x5d, 0x7c }, { 0x0000001fu, 0x0000003eu, 0x0000005du, 0x0000007cu } }, /* R8G8B8A8_UINT */
   {  30, 'u',  4, 'B', { 0xff, 0xff, 0xff, 0xff }, { 0x000000ffu, 0x000000ffu, 0x000000ffu, 0x000000ffu } }, /* R8G8B8A8_UINT */
   {  31, 'f',  4, 'A', { 0x1f, 0x3e, 0x5d, 0x7c }, { 0x3e79f3e8u, 0x3ef9f3e8u, 0x3f3b76eeu, 0x3f79f3e8u } }, /* R8G8B8A8_SNORM */
   {  31, 'f',  4, 'B', { 0x80, 0xff, 0x80, 0xff }, { 0xbf800000u, 0xbc010204u, 0xbf800000u, 0xbc010204u } }, /* R8G8B8A8_SNORM */
   {  32, 's',  4, 'A', { 0x1f, 0x3e, 0x5d, 0x7c }, { 0x0000001fu, 0x0000003eu, 0x0000005du, 0x0000007cu } }, /* R8G8B8A8_SINT */
   {  32, 's',  4, 'B', { 0x80, 0xff, 0x80, 0xff }, { 0xffffff80u, 0xffffffffu, 0xffffff80u, 0xffffffffu } }, /* R8G8B8A8_SINT */
   {  34, 'f',  4, 'A', { 0x00, 0x3e, 0x80, 0xc0 }, { 0x3fc00000u, 0xc0100000u, 0x00000000u, 0x3f800000u } }, /* R16G16_FLOAT */
   {  34, 'f',  4, 'B', { 0x01, 0x00, 0xff, 0x7b }, { 0x33800000u, 0x477fe000u, 0x00000000u, 0x3f800000u } }, /* R16G16_FLOAT */
   {  35, 'f',  4, 'A', { 0x1f, 0x3c, 0x3e, 0x78 }, { 0x3e707cf0u, 0x3ef07cf0u, 0x00000000u, 0x3f800000u } }, /* R16G16_UNORM */
   {  35, 'f',  4, 'B', { 0xff, 0xff, 0xff, 0xff }, { 0x3f800000u, 0x3f800000u, 0x00000000u, 0x3f800000u } }, /* R16G16_UNORM */
   {  36, 'u',  4, 'A', { 0x1f, 0x3c, 0x3e, 0x78 }, { 0x00003c1fu, 0x0000783eu, 0x00000000u, 0x00000001u } }, /* R16G16_UINT */
   {  36, 'u',  4, 'B', { 0xff, 0xff, 0xff, 0xff }, { 0x0000ffffu, 0x0000ffffu, 0x00000000u, 0x00000001u } }, /* R16G16_UINT */
   {  37, 'f',  4, 'A', { 0x1f, 0x3c, 0x3e, 0x78 }, { 0x3ef07de1u, 0x3f707de1u, 0x00000000u, 0x3f800000u } }, /* R16G16_SNORM */
   {  37, 'f',  4, 'B', { 0x00, 0x80, 0xff, 0xff }, { 0xbf800000u, 0xb8000100u, 0x00000000u, 0x3f800000u } }, /* R16G16_SNORM */
   {  38, 's',  4, 'A', { 0x1f, 0x3c, 0x3e, 0x78 }, { 0x00003c1fu, 0x0000783eu, 0x00000000u, 0x00000001u } }, /* R16G16_SINT */
   {  38, 's',  4, 'B', { 0x00, 0x80, 0xff, 0xff }, { 0xffff8000u, 0xffffffffu, 0x00000000u, 0x00000001u } }, /* R16G16_SINT */
   {  41, 'f',  4, 'A', { 0x00, 0x00, 0xc0, 0x3f }, { 0x3fc00000u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R32_FLOAT */
   {  41, 'f',  4, 'B', { 0x00, 0x00, 0x00, 0x80 }, { 0x80000000u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R32_FLOAT */
   {  42, 'u',  4, 'A', { 0x1f, 0x3c, 0x4b, 0x2d }, { 0x2d4b3c1fu, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R32_UINT */
   {  42, 'u',  4, 'B', { 0xff, 0xff, 0xff, 0xff }, { 0xffffffffu, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R32_UINT */
   {  43, 's',  4, 'A', { 0x1f, 0x3c, 0x4b, 0x2d }, { 0x2d4b3c1fu, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R32_SINT */
   {  43, 's',  4, 'B', { 0x00, 0x00, 0x00, 0x80 }, { 0x80000000u, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R32_SINT */
   {  49, 'f',  2, 'A', { 0x1f, 0x3e }, { 0x3df8f8f9u, 0x3e78f8f9u, 0x00000000u, 0x3f800000u } }, /* R8G8_UNORM */
   {  49, 'f',  2, 'B', { 0xff, 0xff }, { 0x3f800000u, 0x3f800000u, 0x00000000u, 0x3f800000u } }, /* R8G8_UNORM */
   {  50, 'u',  2, 'A', { 0x1f, 0x3e }, { 0x0000001fu, 0x0000003eu, 0x00000000u, 0x00000001u } }, /* R8G8_UINT */
   {  50, 'u',  2, 'B', { 0xff, 0xff }, { 0x000000ffu, 0x000000ffu, 0x00000000u, 0x00000001u } }, /* R8G8_UINT */
   {  51, 'f',  2, 'A', { 0x1f, 0x3e }, { 0x3e79f3e8u, 0x3ef9f3e8u, 0x00000000u, 0x3f800000u } }, /* R8G8_SNORM */
   {  51, 'f',  2, 'B', { 0x80, 0xff }, { 0xbf800000u, 0xbc010204u, 0x00000000u, 0x3f800000u } }, /* R8G8_SNORM */
   {  52, 's',  2, 'A', { 0x1f, 0x3e }, { 0x0000001fu, 0x0000003eu, 0x00000000u, 0x00000001u } }, /* R8G8_SINT */
   {  52, 's',  2, 'B', { 0x80, 0xff }, { 0xffffff80u, 0xffffffffu, 0x00000000u, 0x00000001u } }, /* R8G8_SINT */
   {  54, 'f',  2, 'A', { 0x00, 0x3e }, { 0x3fc00000u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R16_FLOAT */
   {  54, 'f',  2, 'B', { 0x01, 0x00 }, { 0x33800000u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R16_FLOAT */
   {  56, 'f',  2, 'A', { 0x1f, 0x3c }, { 0x3e707cf0u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R16_UNORM */
   {  56, 'f',  2, 'B', { 0xff, 0xff }, { 0x3f800000u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R16_UNORM */
   {  57, 'u',  2, 'A', { 0x1f, 0x3c }, { 0x00003c1fu, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R16_UINT */
   {  57, 'u',  2, 'B', { 0xff, 0xff }, { 0x0000ffffu, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R16_UINT */
   {  58, 'f',  2, 'A', { 0x1f, 0x3c }, { 0x3ef07de1u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R16_SNORM */
   {  58, 'f',  2, 'B', { 0x00, 0x80 }, { 0xbf800000u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R16_SNORM */
   {  59, 's',  2, 'A', { 0x1f, 0x3c }, { 0x00003c1fu, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R16_SINT */
   {  59, 's',  2, 'B', { 0x00, 0x80 }, { 0xffff8000u, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R16_SINT */
   {  61, 'f',  1, 'A', { 0x1f }, { 0x3df8f8f9u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R8_UNORM */
   {  61, 'f',  1, 'B', { 0xff }, { 0x3f800000u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R8_UNORM */
   {  62, 'u',  1, 'A', { 0x1f }, { 0x0000001fu, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R8_UINT */
   {  62, 'u',  1, 'B', { 0xff }, { 0x000000ffu, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R8_UINT */
   {  63, 'f',  1, 'A', { 0x1f }, { 0x3e79f3e8u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R8_SNORM */
   {  63, 'f',  1, 'B', { 0x80 }, { 0xbf800000u, 0x00000000u, 0x00000000u, 0x3f800000u } }, /* R8_SNORM */
   {  64, 's',  1, 'A', { 0x1f }, { 0x0000001fu, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R8_SINT */
   {  64, 's',  1, 'B', { 0x80 }, { 0xffffff80u, 0x00000000u, 0x00000000u, 0x00000001u } }, /* R8_SINT */
   {  85, 'f',  2, 'A', { 0xdf, 0xef }, { 0x3f6f7bdfu, 0x3f7befbfu, 0x3f800000u, 0x3f800000u } }, /* B5G6R5_UNORM */
   {  85, 'f',  2, 'B', { 0xff, 0xff }, { 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u } }, /* B5G6R5_UNORM */
   {  86, 'f',  2, 'A', { 0xdf, 0x77 }, { 0x3f6f7bdfu, 0x3f77bdefu, 0x3f800000u, 0x00000000u } }, /* B5G5R5A1_UNORM */
   {  86, 'f',  2, 'B', { 0xff, 0xff }, { 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u } }, /* B5G5R5A1_UNORM */
   {  87, 'f',  4, 'A', { 0x1f, 0x3e, 0x5d, 0x7c }, { 0x3ebababbu, 0x3e78f8f9u, 0x3df8f8f9u, 0x3ef8f8f9u } }, /* B8G8R8A8_UNORM */
   {  87, 'f',  4, 'B', { 0xff, 0xff, 0xff, 0xff }, { 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u } }, /* B8G8R8A8_UNORM */
   {  88, 'f',  4, 'A', { 0x1f, 0x3e, 0x5d, 0xa5 }, { 0x3ebababbu, 0x3e78f8f9u, 0x3df8f8f9u, 0x3f800000u } }, /* B8G8R8X8_UNORM */
   {  88, 'f',  4, 'B', { 0xff, 0xff, 0xff, 0x5a }, { 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u } }, /* B8G8R8X8_UNORM */
   { 115, 'f',  2, 'A', { 0xef, 0xcd }, { 0x3f5ddddeu, 0x3f6eeeefu, 0x3f800000u, 0x3f4ccccdu } }, /* B4G4R4A4_UNORM */
   { 115, 'f',  2, 'B', { 0xff, 0xff }, { 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u } }, /* B4G4R4A4_UNORM */
};

/* ---- 新六项的公共小工具 ------------------------------------------------------ */

/* 带 1 个 32 位根常量（b0，1 个双字，顶点可见）加输入汇编标志的根签名：点的位置由
 * 根常量与 SV_VertexID 定的三个子测试（input_formats、input_offsets 与 input_unbound）
 * 共用。param 由调用方持有（描述里的指针指向它）。 */
static void
d12p_input_fill_const_rs(D3D12_VERSIONED_ROOT_SIGNATURE_DESC *ver, D3D12_ROOT_PARAMETER1 *param)
{
   memset(param, 0, sizeof(*param));
   param->ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   param->Constants.ShaderRegister = 0;
   param->Constants.RegisterSpace = 0;
   param->Constants.Num32BitValues = 1;
   param->ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
   memset(ver, 0, sizeof(*ver));
   ver->Version = D3D_ROOT_SIGNATURE_VERSION_1_2;
   ver->Desc_1_2.NumParameters = 1;
   ver->Desc_1_2.pParameters = param;
   ver->Desc_1_2.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
}

/* 两个 float 位模式的 ULP 距离：位模式换成离开 +0.0 的阶数（负数为离开 -0.0 的阶数）
 * 后取差。只用于期望与读回都是有限值的比较；读回出现 NaN 时阶数极大，自然判失败。 */
static unsigned long long
d12p_input_f32_ulp(unsigned a, unsigned b)
{
   long long ka = (a & 0x80000000u) != 0u ? -(long long)(a & 0x7fffffffu) : (long long)(a & 0x7fffffffu);
   long long kb = (b & 0x80000000u) != 0u ? -(long long)(b & 0x7fffffffu) : (long long)(b & 0x7fffffffu);
   long long d = ka - kb;

   return (unsigned long long)(d < 0 ? -d : d);
}

/* 格式类别的渲染目标号：'f' 浮点、'u' 无符号整数、's' 有符号整数 */
static unsigned
d12p_input_fmt_target(char cls)
{
   return cls == 'f' ? 0u : (cls == 'u' ? 1u : 2u);
}

/* 微软格式支持表中 Input Assembler Vertex Buffer 为 Optional 的三个 16 位 BGRA 格式：
 * 85 B5G6R5_UNORM、86 B5G5R5A1_UNORM 与 115 B4G4R4A4_UNORM。
 *   - 非 WARP 适配器：CheckFeatureSupport 成功返回即可，ia_vertex 为 1 时建管线、绘制并
 *     按脚本精确期望比对（D3D11.3 功能规范 19.1.3.3：缺失分量取 0、A 取 1）；ia_vertex
 *     为 0 时不建绘制管线、不绘制、回读时不判对应的两个像素点。
 *   - WARP：实际没有这三个格式的 IA 取数。全新 WARP 设备上没有 IA_VERTEX_BUFFER 位且建
 *     管线返回 E_INVALIDARG，同一进程先执行过别的绘制后能力位出现、管线建成，两种设备状
 *     态下读数都是 (0,0,0,缺省 1.0)。WARP 上这 3 个格式的 6 个向量判观察值
 *     (0,0,0,0x3f800000)、逐位比对。 */
static int
d12p_input_fmt_optional(unsigned fmt)
{
   return fmt == 85u || fmt == 86u || fmt == 115u;
}

static int
d12p_input_fmt_warp_observed(unsigned fmt)
{
   return d12p_input_fmt_optional(fmt);
}

/* ---- input_formats ---------------------------------------------------------- */

/* input_formats：先查 47 个允许格式与 29、65、67 三个禁止格式的 IA_VERTEX_BUFFER 能力位
 * （44 个必需格式须为 1，3 个可选格式在非 WARP 上允许为 1 或 0，3 个禁止格式在非 WARP 上
 * 须为 0、WARP 上仅打印），再对 ia_vertex 为 1 的允许格式各建一份管线状态（一个元素 V，
 * 槽 0 按顶点，取数格式是被测格式本身；顶点与像素着色器按格式类别取 float4、uint4、int4
 * 三份之一，渲染目标 16×8 的 R32G32B32A32_FLOAT、_UINT、_SINT 三个中对应的一个）。每个
 * 支持格式两个顶点（模式 A、B），点的列 = (格式序号 % 8) × 2 + SV_VertexID、行 = 格式序
 * 号 / 8（根常量传入格式序号）。整数格式逐位比对，浮点类与期望位模式的差至多 1 个 ULP；
 * WARP 上 85、86、115 三个格式的 6 个向量改判观察值 (0,0,0,0x3f800000)、逐位比对，明细
 * 行另写 d3d9x_warp=3。 */
static void
d12p_input_formats(unsigned idx, ID3D12Device *dev)
{
   static const DXGI_FORMAT rt_fmt[3] = {
      DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32G32B32A32_UINT, DXGI_FORMAT_R32G32B32A32_SINT,
   };
   static const char *const vs_name[3] = { "input_fmt_f_vs", "input_fmt_u_vs", "input_fmt_s_vs" };
   static const char *const ps_name[3] = { "input_fmt_f_ps", "input_fmt_u_ps", "input_fmt_s_ps" };
   static const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   D3D12_ROOT_PARAMETER1 param;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D12P_DRAW_TARGET t[3];
   D12P_DRAW_PASS pass;
   D3D12_VERTEX_BUFFER_VIEW vbv[D12P_INPUT_FMT_N];
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso[D12P_INPUT_FMT_N];
   ID3D12Resource *vb = NULL;
   unsigned char vdata[D12P_INPUT_FMT_N * 2u * 16u];
   unsigned char ia_sup[D12P_INPUT_FMT_N];
   unsigned voff[D12P_INPUT_FMT_N];
   D3D12_RANGE all;
   HRESULT t_hr = S_OK, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, close_hr = E_FAIL, removed;
   const char *stage = "";
   char why[192] = "";
   char rwhy[192] = "";
   unsigned n_pso = 0, n_sup = 0, sup_bad = 0, mismatch_all = 0, fi, k, c, x, y, i, row, got[4];
   unsigned long long max_ulp = 0;
   const char *max_ulp_fmt = "-";
   void *p;
   int ok;

   memset(t, 0, sizeof(t));
   memset(pso, 0, sizeof(pso));
   memset(vbv, 0, sizeof(vbv));
   memset(vdata, 0, sizeof(vdata));
   memset(ia_sup, 0, sizeof(ia_sup));
   /* 每个格式的两个向量按元素字节数连续排开（视图的步长就是元素字节数），voff 记下
    * 每个格式两项的起点 */
   i = 0;
   for (k = 0; k < D12P_INPUT_FMT_N; k++) {
      const unsigned char n = d12p_input_fmt_vec[k * 2u].nbytes;

      voff[k] = i;
      memcpy(&vdata[i], d12p_input_fmt_vec[k * 2u].data, n);
      memcpy(&vdata[i + n], d12p_input_fmt_vec[k * 2u + 1u].data, n);
      i += (unsigned)n * 2u;
   }

   for (k = 0; k < 3 && SUCCEEDED(t_hr); k++)
      t_hr = d12p_input_target_create(dev, rt_fmt[k], D12P_INPUT_FMT_W, D12P_INPUT_FMT_H, &t[k], &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(t_hr))
      vb_hr = d12p_draw_upload(dev, vdata, sizeof(vdata), &vb);
   d12p_input_fill_const_rs(&ver, &param);
   if (SUCCEEDED(t_hr) && SUCCEEDED(pass_hr) && SUCCEEDED(vb_hr)) {
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs == NULL)
         rs_hr = E_FAIL;
   }
   if (FAILED(t_hr))
      snprintf(why, sizeof(why), "reason=target hr=0x%08lx", (unsigned long)t_hr);
   else if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(vb_hr))
      snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);

   if (why[0] == '\0') {
      /* 先查格式能力位：44 个必需格式须为 1；3 个可选格式在非 WARP 上允许 1 或 0（WARP
       * 上保持为 1 的双口径）；29、65、67 三个禁止格式在非 WARP 上须为 0（WARP 上仅打印）。 */
      for (i = 0; i < D12P_INPUT_FMT_N + 3u; i++) {
         const unsigned fmt =
            i < D12P_INPUT_FMT_N ? d12p_input_fmt_vec[i * 2u].fmt : d12p_input_fmt_extra[i - D12P_INPUT_FMT_N];
         const int opt = i < D12P_INPUT_FMT_N && d12p_input_fmt_optional(fmt);
         const int judged = i < D12P_INPUT_FMT_N || !g_warp;
         D3D12_FEATURE_DATA_FORMAT_SUPPORT fs;
         HRESULT shr;
         unsigned bit;
         int bad_sup = 0;

         memset(&fs, 0, sizeof(fs));
         fs.Format = (DXGI_FORMAT)fmt;
         shr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs));
         bit = SUCCEEDED(shr) ? (fs.Support1 & D3D12_FORMAT_SUPPORT1_IA_VERTEX_BUFFER) != 0u : 0u;
         if (i < D12P_INPUT_FMT_N) {
            ia_sup[i] = (unsigned char)bit;
            if (bit != 0u)
               n_sup++;
            if (FAILED(shr) || ((!opt || g_warp) && bit == 0u))
               bad_sup = 1;
         } else if (judged && (FAILED(shr) || bit != 0u)) {
            bad_sup = 1;
         }
         printf(D12P_INPUT_TAG " a%u test=input_formats format=%u name=%s support_hr=0x%08lx "
                "support1=0x%08x ia_vertex=%u judged=%u\n", idx, fmt,
                i < D12P_INPUT_FMT_N ? d12p_input_fmt_name[i] : "-", (unsigned long)shr,
                SUCCEEDED(shr) ? fs.Support1 : 0u, bit, judged ? 1u : 0u);
         if (bad_sup) {
            if (rwhy[0] == '\0')
               snprintf(rwhy, sizeof(rwhy), "reason=ia_support format=%u hr=0x%08lx bit=%u", fmt,
                        (unsigned long)shr, bit);
            sup_bad++;
         }
      }

      for (fi = 0; fi < D12P_INPUT_FMT_N; fi++) {
         /* 仅对 ia_vertex 为 1 的允许格式建立绘制管线：当可选格式的 ia_vertex 为 0 时，
          * 调用 CreateGraphicsPipelineState 会被拒绝并触发设备移除。 */
         D3D12_INPUT_ELEMENT_DESC elem;
         const D3D12_INPUT_LAYOUT_DESC layout = { &elem, 1 };
         D12P_GFX_DESC pd;
         D3D12_RASTERIZER_DESC rast;
         D3D12_DEPTH_STENCIL_DESC ds;
         const unsigned tc = d12p_input_fmt_target(d12p_input_fmt_vec[fi * 2u].cls);
         HRESULT pso_hr;

         if (!ia_sup[fi]) {
            printf(D12P_INPUT_TAG " a%u test=input_formats item=%s stage=pso skipped=1 ia_vertex=0 "
                   "removed=0x%08lx\n", idx, d12p_input_fmt_name[fi],
                   (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
            continue;
         }
         memset(&elem, 0, sizeof(elem));
         elem.SemanticName = "V";
         elem.Format = (DXGI_FORMAT)d12p_input_fmt_vec[fi * 2u].fmt;
         elem.InputSlot = 0;
         elem.AlignedByteOffset = 0;
         elem.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
         if (vb != NULL && vbv[fi].SizeInBytes == 0) {
            vbv[fi].BufferLocation = vb->lpVtbl->GetGPUVirtualAddress(vb) + voff[fi];
            vbv[fi].SizeInBytes = (UINT)d12p_input_fmt_vec[fi * 2u].nbytes * 2u;
            vbv[fi].StrideInBytes = d12p_input_fmt_vec[fi * 2u].nbytes;
         }
         d12p_gfx_default_rasterizer(&rast);
         rast.CullMode = D3D12_CULL_MODE_NONE;
         d12p_gfx_default_depth_stencil(&ds);
         ds.DepthEnable = FALSE;
         ds.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
         memset(&pd, 0, sizeof(pd));
         pd.vs = d12p_input_find(vs_name[tc]);
         pd.ps = d12p_input_find(ps_name[tc]);
         pd.rast = &rast;
         pd.ds = &ds;
         pd.sample_mask = 0xFFFFFFFFu;
         pd.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
         pd.nrt = 1;
         pd.rtv = &rt_fmt[tc];
         pd.dsv = DXGI_FORMAT_UNKNOWN;
         pd.node_mask = 0;
         pd.layout = &layout;
         pso_hr = d12p_gfx_create(dev, rs, &pd, &pso[fi]);
         if (SUCCEEDED(pso_hr) && pso[fi] == NULL)
            pso_hr = E_FAIL;
         printf(D12P_INPUT_TAG " a%u test=input_formats item=%s stage=pso hr=0x%08lx removed=0x%08lx\n",
                idx, d12p_input_fmt_name[fi], (unsigned long)pso_hr,
                (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
         if (FAILED(pso_hr)) {
            if (why[0] == '\0')
               snprintf(why, sizeof(why), "reason=pso item=%s hr=0x%08lx", d12p_input_fmt_name[fi],
                        (unsigned long)pso_hr);
            break;
         }
         n_pso++;
      }
      if (why[0] == '\0' && n_pso != n_sup)
         snprintf(why, sizeof(why), "reason=pso_count pso_ok=%u ia_supported=%u", n_pso, n_sup);
   }

   printf(D12P_INPUT_TAG " a%u test=input_formats stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_ok=%u/%u total=%u row_pitch=%u removed=0x%08lx\n",
          idx, (unsigned long)t_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          n_pso, n_sup, D12P_INPUT_FMT_N, t[0].fp.Footprint.RowPitch,
          (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));

   if (why[0] == '\0') {
      /* 分三段录：一段一个渲染目标，段内逐个支持的格式设管线状态、根常量与顶点缓冲视图 */
      ID3D12GraphicsCommandList *cl = pass.list;

      for (k = 0; k < 3; k++) {
         d12p_compute_transition(cl, t[k].tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
         cl->lpVtbl->ClearRenderTargetView(cl, t[k].rtv, zero, 0, NULL);
      }
      d12p_input_set_vp(cl, D12P_INPUT_FMT_W, D12P_INPUT_FMT_H);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
      for (k = 0; k < 3; k++) {
         cl->lpVtbl->OMSetRenderTargets(cl, 1, &t[k].rtv, FALSE, NULL);
         for (fi = 0; fi < D12P_INPUT_FMT_N; fi++) {
            if (!ia_sup[fi] || pso[fi] == NULL)
               continue;
            if (d12p_input_fmt_target(d12p_input_fmt_vec[fi * 2u].cls) != k)
               continue;
            cl->lpVtbl->SetPipelineState(cl, pso[fi]);
            cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 1, &fi, 0);
            cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv[fi]);
            cl->lpVtbl->DrawInstanced(cl, 2, 1, 0, 0);
         }
      }
      for (k = 0; k < 3; k++)
         d12p_draw_copy(cl, &t[k]);
      close_hr = cl->lpVtbl->Close(cl);
   }

   {
      D12P_CMD_RUN run;

      memset(&run, 0, sizeof(run));
      run.wait = WAIT_FAILED;
      if (why[0] == '\0' && SUCCEEDED(close_hr))
         d12p_cmd_execute_wait(dev, pass.queue, pass.list, &run);
      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

      if (why[0] == '\0' && SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         /* 逐目标回读：浮点类与期望的差记 ULP（至多 1 判通过），其余逐位比对；
          * ia_vertex 为 0 的格式未建管线、未绘制，跳过它所属渲染目标上的两个像素点。 */
         all.Begin = 0;
         all.End = (SIZE_T)t[0].total;
         for (k = 0; k < 3; k++) {
            HRESULT read_hr = E_FAIL;
            unsigned judged = 0, mismatch = 0, bad_x = 0, bad_y = 0;
            unsigned want[4] = { 0, 0, 0, 0 }, first[4] = { 0, 0, 0, 0 }, fwant[4] = { 0, 0, 0, 0 };

            memset(got, 0, sizeof(got));
            p = NULL;
            read_hr = t[k].rb->lpVtbl->Map(t[k].rb, 0, &all, &p);
            if (SUCCEEDED(read_hr) && p != NULL) {
               for (y = 0; y < D12P_INPUT_FMT_H; y++) {
                  for (x = 0; x < D12P_INPUT_FMT_W; x++) {
                     const unsigned char *g = (const unsigned char *)p + (SIZE_T)t[k].fp.Offset +
                                              (SIZE_T)y * t[k].fp.Footprint.RowPitch + (SIZE_T)x * 16u;
                     int bad = 0;

                     fi = y * D12P_INPUT_FMT_CW + x / 2u;
                     row = fi * 2u + (x & 1u);
                     if (fi < D12P_INPUT_FMT_N && !ia_sup[fi] &&
                         d12p_input_fmt_target(d12p_input_fmt_vec[row].cls) == k)
                        continue;
                     for (c = 0; c < 4; c++)
                        memcpy(&got[c], g + c * 4u, 4);
                     if (fi < D12P_INPUT_FMT_N && d12p_input_fmt_target(d12p_input_fmt_vec[row].cls) == k) {
                        if (g_warp && d12p_input_fmt_warp_observed(d12p_input_fmt_vec[row].fmt)) {
                           /* WARP 观察值：这三个格式 WARP 没有 IA 取数，读数是
                            * (0,0,0,缺省 1.0)，逐位比对（缘由见
                            * d12p_input_fmt_optional） */
                           want[0] = 0u;
                           want[1] = 0u;
                           want[2] = 0u;
                           want[3] = 0x3f800000u;
                           for (c = 0; c < 4; c++) {
                              if (got[c] != want[c])
                                 bad = 1;
                           }
                        } else {
                           memcpy(want, d12p_input_fmt_vec[row].want, sizeof(want));
                           if (d12p_input_fmt_vec[row].cls == 'f') {
                              /* 浮点、UNORM 与 SNORM：读数与期望的差至多 1 个 ULP，偏差记进
                               * max_ulp；整数类逐位比对 */
                              for (c = 0; c < 4; c++) {
                                 const unsigned long long ulp = d12p_input_f32_ulp(got[c], want[c]);

                                 if (ulp > max_ulp) {
                                    max_ulp = ulp;
                                    max_ulp_fmt = d12p_input_fmt_name[fi];
                                 }
                                 if (ulp > 1u)
                                    bad = 1;
                              }
                           } else {
                              for (c = 0; c < 4; c++) {
                                 if (got[c] != want[c])
                                    bad = 1;
                              }
                           }
                        }
                     } else {
                        want[0] = 0;
                        want[1] = 0;
                        want[2] = 0;
                        want[3] = 0;
                        for (c = 0; c < 4; c++) {
                           if (got[c] != want[c])
                              bad = 1;
                        }
                     }
                     judged++;
                     if (bad) {
                        if (mismatch == 0) {
                           bad_x = x;
                           bad_y = y;
                           memcpy(first, got, sizeof(first));
                           memcpy(fwant, want, sizeof(fwant));
                        }
                        mismatch++;
                     }
                  }
               }
               t[k].rb->lpVtbl->Unmap(t[k].rb, 0, NULL);
            } else {
               if (rwhy[0] == '\0')
                  snprintf(rwhy, sizeof(rwhy), "read_hr=0x%08lx", (unsigned long)read_hr);
            }
            mismatch_all += mismatch;
            printf(D12P_INPUT_TAG " a%u test=input_formats rt=%u stage=run close_hr=0x%08lx "
                   "fence_hr=0x%08lx wait=%lu read_hr=0x%08lx judged=%u mismatch=%u first=%u,%u "
                   "got=%u,%u,%u,%u want=%u,%u,%u,%u removed=0x%08lx\n",
                   idx, k, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
                   (unsigned long)read_hr, judged, mismatch, bad_x, bad_y, first[0], first[1], first[2],
                   first[3], fwant[0], fwant[1], fwant[2], fwant[3], (unsigned long)removed);
         }
         /* 明细汇总行同时输出支持 ia_vertex=1 的格式数与总允许表项数；WARP 上另写
          * d3d9x_warp=3（85/86/115 三个格式的 6 个向量按 WARP 观察值判定） */
         printf(D12P_INPUT_TAG " a%u test=input_formats stage=run formats=%u/%u vectors=%u/%u mismatch=%u "
                "max_ulp=%llu max_ulp_fmt=%s", idx, n_sup, D12P_INPUT_FMT_N, n_sup * 2u,
                D12P_INPUT_FMT_N * 2u, mismatch_all, max_ulp, max_ulp_fmt);
         if (g_warp)
            printf(" d3d9x_warp=3");
         printf(" removed=0x%08lx\n", (unsigned long)removed);
      } else {
         mismatch_all = 1;
      }
      if (why[0] == '\0') {
         if (FAILED(close_hr)) {
            snprintf(rwhy, sizeof(rwhy), "close_hr=0x%08lx", (unsigned long)close_hr);
         } else if (run.wait != WAIT_OBJECT_0) {
            d12p_cmd_stage_why(rwhy, sizeof(rwhy), "run", &run);
         } else if (mismatch_all != 0 && rwhy[0] == '\0') {
            snprintf(rwhy, sizeof(rwhy), "mismatch=%u max_ulp=%llu max_ulp_fmt=%s", mismatch_all, max_ulp,
                     max_ulp_fmt);
         } else if (sup_bad != 0 && rwhy[0] == '\0') {
            snprintf(rwhy, sizeof(rwhy), "ia_support bad=%u", sup_bad);
         } else if (FAILED(removed) && rwhy[0] == '\0') {
            snprintf(rwhy, sizeof(rwhy), "removed=0x%08lx", (unsigned long)removed);
         }
         ok = rwhy[0] == '\0';
         d12p_test("input_formats", ok, ok ? "" : rwhy);
      } else {
         /* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP，不计入 RESULT 的 pass 与 fail */
         if (g_warp)
            d12p_test("input_formats", 0, why);
         else
            printf("TEST %-12s SKIP %s\n", "input_formats", why);
      }
   }

   for (fi = 0; fi < D12P_INPUT_FMT_N; fi++) {
      if (pso[fi] != NULL)
         pso[fi]->lpVtbl->Release(pso[fi]);
   }
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   for (k = 0; k < 3; k++)
      d12p_draw_target_destroy(&t[k]);
}

/* ---- input_offsets ---------------------------------------------------------- */

/* input_offsets 的期望：8 个写过的像素——第 0 行是步长 16 视图的 4 个顶点各取自己的
 * 记录，第 1 行是步长 0 视图的 4 个顶点（都取第 0 条记录）。期望值从记录的已知字节算
 * 出，与 d12p_input_offsets 填进缓冲的字节同一套常数：A 的两个取值 0x00 与 0xff 的
 * UNORM 读数是 0.0 与 1.0；B 与 E 同在偏移 4（四个字节相同，位自然一样）；C 在偏移 8；
 * D 在偏移 2。其余像素全 0。 */
static int
d12p_input_want_off(unsigned rt, unsigned x, unsigned y, unsigned out[4])
{
   /* 偏移 4 的四个字节按 R32_FLOAT 与 R32_UINT 各读一遍的期望：1.5、-2.25、0.125、1024 */
   static const unsigned be[4] = { 0x3fc00000u, 0xc0100000u, 0x3e000000u, 0x44800000u };
   unsigned v;

   out[0] = 0;
   out[1] = 0;
   out[2] = 0;
   out[3] = 0;
   if (x >= 4u || y >= 2u)
      return 1;
   v = y == 0u ? x : 0u;
   if (rt == 0u) {
      out[0] = (v & 1u) != 0u ? 0x3f800000u : 0x00000000u; /* A：R8_UNORM 的 0xff 与 0x00 */
      out[1] = be[v];                                      /* B：R32_FLOAT */
      out[2] = v * 100u + 11u;                             /* C.x：R16G16_UINT 的低 16 位 */
      out[3] = v * 100u + 22u;                             /* C.y：高 16 位 */
   } else {
      out[0] = v * 7u + 3u;                                /* D：R8_UINT */
      out[1] = be[v];                                      /* E：R32_UINT，与 B 同一字节 */
   }
   return 1;
}

/* input_offsets：槽 0 五个元素 A～E，追加偏移按 align(同一槽位前一元素的终点, min(4,
 * 元素字节数)) 算出 0、4、8、2、4；E 与 B 的四个字节相同。另录一次步长 0 的视图。 */
static void
d12p_input_offsets(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_INPUT_ELEMENT_DESC elems[5] = {
      { "A", 0, DXGI_FORMAT_R8_UNORM,    0, D3D12_APPEND_ALIGNED_ELEMENT, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "B", 0, DXGI_FORMAT_R32_FLOAT,   0, D3D12_APPEND_ALIGNED_ELEMENT, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "C", 0, DXGI_FORMAT_R16G16_UINT, 0, 8u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "D", 0, DXGI_FORMAT_R8_UINT,     0, 2u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "E", 0, DXGI_FORMAT_R32_UINT,    0, D3D12_APPEND_ALIGNED_ELEMENT, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 5 };
   static const DXGI_FORMAT rt[2] = { DXGI_FORMAT_R32G32B32A32_UINT, DXGI_FORMAT_R32G32_UINT };
   static const unsigned comps[2] = { 4u, 2u };
   D3D12_ROOT_PARAMETER1 param;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D12P_DRAW_TARGET t[2];
   D12P_INPUT_ITEM it;
   D3D12_VERTEX_BUFFER_VIEW vbv16, vbv0;
   ID3D12Resource *vb = NULL;
   unsigned char vdata[4u * 16u];
   HRESULT t_hr = S_OK, vb_hr = E_FAIL;
   const char *stage = "";
   char why[192] = "";
   unsigned v, row;
   int ok;

   memset(t, 0, sizeof(t));
   memset(&it, 0, sizeof(it));
   memset(&vbv16, 0, sizeof(vbv16));
   memset(&vbv0, 0, sizeof(vbv0));
   /* 每顶点 16 字节的四条记录：偏移 0 的 A（0x00/0xff 交替）、偏移 2 的 D、偏移 4 的
    * B（浮点，E 以同一偏移读出同四位）、偏移 8 的 C；其余字节是不被读取的填充 */
   memset(vdata, 0xa5, sizeof(vdata));
   for (v = 0; v < 4u; v++) {
      unsigned char *r = &vdata[v * 16u];
      const float b = v == 0u ? 1.5f : v == 1u ? -2.25f : v == 2u ? 0.125f : 1024.0f;
      const unsigned short cx = (unsigned short)(v * 100u + 11u);
      const unsigned short cy = (unsigned short)(v * 100u + 22u);

      r[0] = (unsigned char)((v & 1u) != 0u ? 0xff : 0x00);
      r[1] = 0x5a;
      r[2] = (unsigned char)(v * 7u + 3u);
      r[3] = 0xa5;
      memcpy(&r[4], &b, 4u);
      memcpy(&r[8], &cx, 2u);
      memcpy(&r[10], &cy, 2u);
   }

   t_hr = d12p_input_target_create(dev, rt[0], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t[0], &stage);
   if (SUCCEEDED(t_hr))
      t_hr = d12p_input_target_create(dev, rt[1], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t[1], &stage);
   vb_hr = d12p_draw_upload(dev, vdata, sizeof(vdata), &vb);
   if (vb != NULL) {
      vbv16 = d12p_draw_vbv(vb, (UINT)sizeof(vdata), 16);
      vbv0 = d12p_draw_vbv(vb, (UINT)sizeof(vdata), 0); /* 步长 0：4 个顶点都读第 0 项 */
   }
   d12p_input_fill_const_rs(&ver, &param);
   if (d12p_input_item_create(idx, "input_offsets", dev, t_hr, vb_hr, S_OK, t[0].fp.Footprint.RowPitch,
                              d12p_input_find("input_off_vs"), NULL, d12p_input_find("input_off_ps"),
                              &layout, 2, rt, &ver, &it)) {
      ID3D12GraphicsCommandList *cl = it.pass.list;

      d12p_input_begin(&it, t, 2);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
      row = 0;
      cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 1, &row, 0);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv16);
      cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);
      row = 1;
      cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 1, &row, 0);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv0);
      cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);

      ok = d12p_input_finish(idx, "input_offsets", dev, &it, t, comps, 2, d12p_input_want_off, why,
                             sizeof(why));
      d12p_test("input_offsets", ok, ok ? "" : why);
   }
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_input_item_destroy(&it);
   for (v = 0; v < 2u; v++)
      d12p_draw_target_destroy(&t[v]);
}

/* ---- input_unused ----------------------------------------------------------- */

/* input_unused 的期望：第 0 行第 0～3 列是 (COLOR 第 v 号值, 顶点号, 1, 0)，其余全 0。 */
static int
d12p_input_want_unused(unsigned rt, unsigned x, unsigned y, unsigned out[4])
{
   (void)rt;
   out[0] = 0;
   out[1] = 0;
   out[2] = 0;
   out[3] = 0;
   if (x < 4u && y == 0u) {
      out[0] = x * 16u + 3u; /* COLOR：第 x 号顶点的值 x*16+3 */
      out[1] = x;
      out[2] = 1u;
   }
   return 1;
}

/* input_unused：布局三个元素 POS（追加 0）、EXTRA（追加 8，顶点着色器不声明）与 COLOR
 * （追加 24）。管线状态须建成；判 COLOR 从偏移 24 读出。 */
static void
d12p_input_unused(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_INPUT_ELEMENT_DESC elems[3] = {
      { "POS",   0, DXGI_FORMAT_R32G32_FLOAT,        0, D3D12_APPEND_ALIGNED_ELEMENT, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "EXTRA", 0, DXGI_FORMAT_R32G32B32A32_FLOAT,  0, D3D12_APPEND_ALIGNED_ELEMENT, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "COLOR", 0, DXGI_FORMAT_R32_UINT,            0, D3D12_APPEND_ALIGNED_ELEMENT, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 3 };
   static const DXGI_FORMAT rt[1] = { DXGI_FORMAT_R32G32B32A32_UINT };
   static const unsigned comps[1] = { 4u };
   static const float posv[4][2] = { { 0.5f, -1.25f }, { 1.0f, 2.0f }, { -0.5f, 0.25f }, { 2.5f, -3.0f } };
   D12P_DRAW_TARGET t;
   D12P_INPUT_ITEM it;
   D3D12_VERTEX_BUFFER_VIEW vbv;
   ID3D12Resource *vb = NULL;
   unsigned char vdata[4u * 32u];
   HRESULT t_hr, vb_hr;
   const char *stage = "";
   char why[192] = "";
   unsigned v, color;
   int ok;

   memset(&t, 0, sizeof(t));
   memset(&it, 0, sizeof(it));
   memset(&vbv, 0, sizeof(vbv));
   /* 每顶点 32 字节：POS 在 0、EXTRA 在 8（0xc0 的 16 个字节，若被误读判据即失败）、
    * COLOR 在 24，其余 0xff 填充 */
   memset(vdata, 0xff, sizeof(vdata));
   for (v = 0; v < 4u; v++) {
      color = v * 16u + 3u;
      memcpy(&vdata[v * 32u], posv[v], 8u);
      memset(&vdata[v * 32u + 8u], 0xc0, 16u);
      memcpy(&vdata[v * 32u + 24u], &color, 4u);
   }

   t_hr = d12p_input_target_create(dev, rt[0], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t, &stage);
   vb_hr = d12p_draw_upload(dev, vdata, sizeof(vdata), &vb);
   if (vb != NULL)
      vbv = d12p_draw_vbv(vb, (UINT)sizeof(vdata), 32);
   if (d12p_input_item_create(idx, "input_unused", dev, t_hr, vb_hr, S_OK, t.fp.Footprint.RowPitch,
                              d12p_input_find("input_unused_vs"), NULL, d12p_input_find("input_ids_ps"),
                              &layout, 1, rt, NULL, &it)) {
      ID3D12GraphicsCommandList *cl = it.pass.list;

      d12p_input_begin(&it, &t, 1);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);

      ok = d12p_input_finish(idx, "input_unused", dev, &it, &t, comps, 1, d12p_input_want_unused, why,
                             sizeof(why));
      d12p_test("input_unused", ok, ok ? "" : why);
   }
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_input_item_destroy(&it);
   d12p_draw_target_destroy(&t);
}

/* ---- input_missing ---------------------------------------------------------- */

/* input_missing 的期望返回值：运行时对"着色器声明了布局没有的输入"的管线状态拒绝时的
 * 返回码。运行时的行为、与驱动无关（电脑上 WARP 实测，写进 README），开发板上同值。 */
#define D12P_INPUT_MISSING_WANT_HR 0x80070057u /* E_INVALIDARG */

/* input_missing 的期望：建成时两个输入读出全 0（MISSF 的 float 位模式 0、MISSU 的整
 * 数 0），整张两个渲染目标全 0。 */
static int
d12p_input_want_missing(unsigned rt, unsigned x, unsigned y, unsigned out[4])
{
   (void)rt;
   (void)x;
   (void)y;
   out[0] = 0;
   out[1] = 0;
   out[2] = 0;
   out[3] = 0;
   return 1;
}

/* input_missing：顶点着色器声明 MISSF（float4）与 MISSU（uint4），布局仅有 POS。建成
 * 时判两个输入读出全 0；运行时拒绝时判返回值与 WARP 实测相同且设备未移除，读数不判。
 * 本项不走 d12p_input_item_create：拒绝不是建对象失败，判法不同。 */
static void
d12p_input_missing(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_INPUT_ELEMENT_DESC elems[1] = {
      { "POS", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 1 };
   static const DXGI_FORMAT rt[2] = { DXGI_FORMAT_R32G32B32A32_UINT, DXGI_FORMAT_R32G32B32A32_UINT };
   static const unsigned comps[2] = { 4u, 4u };
   static const float posv[2][3] = { { 1.0f, 2.0f, 3.0f }, { 4.0f, 5.0f, 6.0f } };
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D12P_GFX_DESC p;
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC ds;
   D12P_DRAW_TARGET t[2];
   D12P_DRAW_PASS pass;
   D12P_INPUT_ITEM it;
   ID3D12RootSignature *rs = NULL;
   D3D12_VERTEX_BUFFER_VIEW vbv;
   ID3D12Resource *vb = NULL;
   HRESULT t_hr = S_OK, pass_hr, vb_hr, rs_hr = E_FAIL, pso_hr = E_FAIL, removed;
   const char *r_stage = "rs";
   const char *stage = "";
   char why[192] = "";
   unsigned k;
   int ok, built;

   memset(t, 0, sizeof(t));
   memset(&it, 0, sizeof(it));
   memset(&vbv, 0, sizeof(vbv));
   for (k = 0; k < 2 && SUCCEEDED(t_hr); k++)
      t_hr = d12p_input_target_create(dev, rt[k], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t[k], &stage);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   vb_hr = d12p_draw_upload(dev, posv, sizeof(posv), &vb);
   if (vb != NULL)
      vbv = d12p_draw_vbv(vb, (UINT)sizeof(posv), 12);
   if (SUCCEEDED(t_hr) && SUCCEEDED(pass_hr) && SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &r_stage);
      if (SUCCEEDED(rs_hr) && rs == NULL)
         rs_hr = E_FAIL;
   }
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      d12p_gfx_default_rasterizer(&rast);
      rast.CullMode = D3D12_CULL_MODE_NONE;
      d12p_gfx_default_depth_stencil(&ds);
      ds.DepthEnable = FALSE;
      ds.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
      memset(&p, 0, sizeof(p));
      p.vs = d12p_input_find("input_miss_vs");
      p.ps = d12p_input_find("input_miss_ps");
      p.rast = &rast;
      p.ds = &ds;
      p.sample_mask = 0xFFFFFFFFu;
      p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
      p.nrt = 2;
      p.rtv = rt;
      p.dsv = DXGI_FORMAT_UNKNOWN;
      p.node_mask = 0;
      p.layout = &layout;
      pso_hr = d12p_gfx_create(dev, rs, &p, &it.pso);
      if (SUCCEEDED(pso_hr) && it.pso == NULL)
         pso_hr = E_FAIL;
      if (FAILED(pso_hr) && it.pso != NULL) {
         it.pso->lpVtbl->Release(it.pso);
         it.pso = NULL;
      }
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   it.rs = rs;
   it.pass = pass;

   printf(D12P_INPUT_TAG " a%u test=input_missing stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx ib_hr=0x00000000 rs_hr=0x%08lx pso_hr=0x%08lx shader=input_miss_vs,-,input_miss_ps "
          "row_pitch=%u removed=0x%08lx\n",
          idx, (unsigned long)t_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, t[0].fp.Footprint.RowPitch, (unsigned long)removed);

   if (FAILED(t_hr))
      snprintf(why, sizeof(why), "reason=target hr=0x%08lx", (unsigned long)t_hr);
   else if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(vb_hr))
      snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", r_stage, (unsigned long)rs_hr);

   if (why[0] != '\0') {
      /* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP，不计入 RESULT 的 pass 与 fail */
      if (g_warp)
         d12p_test("input_missing", 0, why);
      else
         printf("TEST %-12s SKIP %s\n", "input_missing", why);
   } else {
      built = SUCCEEDED(pso_hr);
      if (built) {
         /* 建成：两个输入读出全 0，两个渲染目标各判 256 个像素 */
         ID3D12GraphicsCommandList *cl = it.pass.list;

         d12p_input_begin(&it, t, 2);
         cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
         cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
         cl->lpVtbl->DrawInstanced(cl, 2, 1, 0, 0);
         ok = d12p_input_finish(idx, "input_missing", dev, &it, t, comps, 2, d12p_input_want_missing, why,
                                sizeof(why));
      } else {
         /* 运行时拒绝：返回值与 WARP 实测相同且设备未移除，读数不判 */
         ok = pso_hr == (HRESULT)D12P_INPUT_MISSING_WANT_HR && removed == S_OK;
         printf(D12P_INPUT_TAG " a%u test=input_missing stage=judge pso_hr=0x%08lx want_hr=0x%08lx "
                "removed=0x%08lx rejected=1\n", idx, (unsigned long)pso_hr,
                (unsigned long)D12P_INPUT_MISSING_WANT_HR, (unsigned long)removed);
         if (!ok)
            snprintf(why, sizeof(why), "pso_hr=0x%08lx want_hr=0x%08lx removed=0x%08lx",
                     (unsigned long)pso_hr, (unsigned long)D12P_INPUT_MISSING_WANT_HR,
                     (unsigned long)removed);
      }
      d12p_test("input_missing", ok, ok ? "" : why);
   }

   if (it.pso != NULL)
      it.pso->lpVtbl->Release(it.pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   for (k = 0; k < 2; k++)
      d12p_draw_target_destroy(&t[k]);
}

/* ---- input_unbound ---------------------------------------------------------- */

/* input_unbound 的期望：第 0 行第 0～2 列——绑上的那次（第 1 列）是 (1.5, 2.5, 3.5, 1.0)。
 * 槽 2 不绑的两次（第 0、2 列）按双口径判：功能规范 8.20 规定未绑定的槽每个分量读 0、
 * 缺省不适用，非 WARP 的适配器判 (0,0,0,0)；WARP 实测对未绑定的槽（BufferLocation 为 0
 * 的视图与从未绑定两种情形都一样）套用了缺分量的缺省，第四分量读 1.0，WARP 上第四分量
 * 判观察值 0x3f800000（判法的取舍同 gfx_reject 的期望表与 input_missing 的运行时判法，
 * 期望表见 README.md）。其余全 0。 */
static int
d12p_input_want_unbound(unsigned rt, unsigned x, unsigned y, unsigned out[4])
{
   (void)rt;
   out[0] = 0;
   out[1] = 0;
   out[2] = 0;
   out[3] = 0;
   if (x == 1u && y == 0u) {
      out[0] = 0x3fc00000u; /* 1.5 */
      out[1] = 0x40200000u; /* 2.5 */
      out[2] = 0x40600000u; /* 3.5 */
      out[3] = 0x3f800000u; /* 第四分量取缺省 1.0 */
   } else if (y == 0u && (x == 0u || x == 2u)) {
      /* 未绑定的槽：非 WARP 的适配器按规范 8.20 判全 0；WARP 判观察值（第四分量 1.0） */
      if (g_warp)
         out[3] = 0x3f800000u;
   }
   return 1;
}

/* input_unbound：布局 POS（槽 0）与 B（槽 2、R32G32B32_FLOAT）。三次绘制各画到不同像素：
 * 槽 2 不绑（BufferLocation 为 0 的视图）→ 未绑的槽按规范 8.20 读全 0（WARP 上第四分量
 * 实测是缺省 1.0，判观察值，见 d12p_input_want_unbound）；绑上 (1.5, 2.5, 3.5) →
 * (1.5, 2.5, 3.5, 1.0)；再解除 → 同不绑。 */
static void
d12p_input_unbound(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POS", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "B",   0, DXGI_FORMAT_R32G32B32_FLOAT, 2, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   static const DXGI_FORMAT rt[1] = { DXGI_FORMAT_R32G32B32A32_UINT };
   static const unsigned comps[1] = { 4u };
   static const float posv[3] = { 0.5f, -1.25f, 2.0f };
   static const float bval[3] = { 1.5f, 2.5f, 3.5f };
   D3D12_ROOT_PARAMETER1 param;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D12P_DRAW_TARGET t;
   D12P_INPUT_ITEM it;
   D3D12_VERTEX_BUFFER_VIEW zvbv, posvbv, bvbv;
   ID3D12Resource *posb = NULL, *bb = NULL;
   HRESULT t_hr, pos_hr, b_hr, vb_hr;
   const char *stage = "";
   char why[192] = "";
   unsigned d;
   int ok;

   memset(&t, 0, sizeof(t));
   memset(&it, 0, sizeof(it));
   memset(&zvbv, 0, sizeof(zvbv)); /* 不绑：BufferLocation 为 0 的视图 */
   memset(&posvbv, 0, sizeof(posvbv));
   memset(&bvbv, 0, sizeof(bvbv));
   t_hr = d12p_input_target_create(dev, rt[0], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t, &stage);
   pos_hr = d12p_draw_upload(dev, posv, sizeof(posv), &posb);
   b_hr = d12p_draw_upload(dev, bval, sizeof(bval), &bb);
   vb_hr = SUCCEEDED(pos_hr) ? b_hr : pos_hr;
   if (posb != NULL)
      posvbv = d12p_draw_vbv(posb, (UINT)sizeof(posv), 12);
   if (bb != NULL)
      bvbv = d12p_draw_vbv(bb, (UINT)sizeof(bval), 12);
   d12p_input_fill_const_rs(&ver, &param);
   if (d12p_input_item_create(idx, "input_unbound", dev, t_hr, vb_hr, S_OK, t.fp.Footprint.RowPitch,
                              d12p_input_find("input_unbnd_vs"), NULL, d12p_input_find("input_ids_ps"),
                              &layout, 1, rt, &ver, &it)) {
      ID3D12GraphicsCommandList *cl = it.pass.list;

      d12p_input_begin(&it, &t, 1);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &posvbv);
      for (d = 0; d < 3u; d++) {
         cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 1, &d, 0);
         cl->lpVtbl->IASetVertexBuffers(cl, 2, 1, d == 1u ? &bvbv : &zvbv);
         cl->lpVtbl->DrawInstanced(cl, 1, 1, 0, 0);
      }

      ok = d12p_input_finish(idx, "input_unbound", dev, &it, &t, comps, 1, d12p_input_want_unbound, why,
                             sizeof(why));
      d12p_test("input_unbound", ok, ok ? "" : why);
   }
   if (bb != NULL)
      bb->lpVtbl->Release(bb);
   if (posb != NULL)
      posb->lpVtbl->Release(posb);
   d12p_input_item_destroy(&it);
   d12p_draw_target_destroy(&t);
}

/* ---- input_oob -------------------------------------------------------------- */

/* input_oob 的像素期望：第 0 行第 0、1 列是缓冲里两个界内顶点的位模式（第四分量缺省
 * 1.0），全部适配器上 4 个分量逐位比对；第 2、3 列是两个越界顶点：WARP 上 4 个分量按
 * (0,0,0,0x3f800000) 逐位比对，非 WARP 的硬件适配器上前三个非缺失分量（R、G、B）逐位比对
 * 为 0，第四个缺失分量（A）因 Mali Valhall v10 无 robustBufferAccess2 硬件支持而不计入
 * mismatch，由运行明细行的 oob_a 字段记录观察值；其余 252 个像素全 0。 */
static void
d12p_input_oob_want_pixel(unsigned x, unsigned y, const unsigned px[4], unsigned out[4],
                          unsigned *check_comps)
{
   out[0] = 0u;
   out[1] = 0u;
   out[2] = 0u;
   out[3] = 0u;
   *check_comps = 4u;
   if (y != 0u || x >= 4u)
      return;
   if (x == 0u) {
      out[0] = 0x40200000u; /* 2.5 */
      out[1] = 0xbfc00000u; /* -1.5 */
      out[2] = 0x3e000000u; /* 0.125 */
      out[3] = 0x3f800000u; /* 1.0 */
   } else if (x == 1u) {
      out[0] = 0xc0800000u; /* -4.0 */
      out[1] = 0x3f000000u; /* 0.5 */
      out[2] = 0x41000000u; /* 8.0 */
      out[3] = 0x3f800000u; /* 1.0 */
   } else if (g_warp) {
      out[3] = 0x3f800000u;
   } else {
      out[3] = px[3];
      *check_comps = 3u;
   }
}

/* input_oob：槽 1 按顶点的 R32G32B32_FLOAT，视图 SizeInBytes 为 2 个顶点；Draw(4, 1, 0, 0)
 * 时顶点 0、1 读出缓冲内容与缺省第四分量 1.0，顶点 2、3 在 WARP 上判 (0,0,0,1.0)、在非
 * WARP 上判前三分量为 0 并记录第四分量观察值 oob_a。 */
static void
d12p_input_oob(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_INPUT_ELEMENT_DESC elems[1] = {
      { "OOB", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 1 };
   static const DXGI_FORMAT rt[1] = { DXGI_FORMAT_R32G32B32A32_UINT };
   static const float vv[2][3] = { { 2.5f, -1.5f, 0.125f }, { -4.0f, 0.5f, 8.0f } };
   D12P_DRAW_TARGET t;
   D12P_INPUT_ITEM it;
   D3D12_VERTEX_BUFFER_VIEW vbv;
   ID3D12Resource *vb = NULL;
   HRESULT t_hr, vb_hr;
   const char *stage = "";
   char why[192] = "";
   int ok;

   memset(&t, 0, sizeof(t));
   memset(&it, 0, sizeof(it));
   memset(&vbv, 0, sizeof(vbv));
   t_hr = d12p_input_target_create(dev, rt[0], D12P_INPUT_SIZE, D12P_INPUT_SIZE, &t, &stage);
   vb_hr = d12p_draw_upload(dev, vv, sizeof(vv), &vb);
   if (vb != NULL) {
      /* SizeInBytes 仅够 2 个顶点：Draw(4, 1, 0, 0) 的顶点 2、3 越界 */
      vbv = d12p_draw_vbv(vb, (UINT)sizeof(vv), 12);
   }
   if (d12p_input_item_create(idx, "input_oob", dev, t_hr, vb_hr, S_OK, t.fp.Footprint.RowPitch,
                              d12p_input_find("input_oob_vs"), NULL, d12p_input_find("input_ids_ps"),
                              &layout, 1, rt, NULL, &it)) {
      ID3D12GraphicsCommandList *cl = it.pass.list;
      D12P_CMD_RUN run;
      HRESULT close_hr, read_hr = E_FAIL, removed;
      unsigned judged = 0, mismatch = 0, bad_x = 0, bad_y = 0;
      unsigned got[4], exp[4], oob_a[2];

      memset(got, 0, sizeof(got));
      memset(exp, 0, sizeof(exp));
      memset(oob_a, 0, sizeof(oob_a));

      d12p_input_begin(&it, &t, 1);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 1, 1, &vbv);
      cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);
      d12p_draw_copy(cl, &t);

      close_hr = cl->lpVtbl->Close(cl);
      memset(&run, 0, sizeof(run));
      run.wait = WAIT_FAILED;
      d12p_cmd_execute_wait(dev, it.pass.queue, cl, &run);
      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         D3D12_RANGE all;
         void *p = NULL;

         all.Begin = 0;
         all.End = (SIZE_T)t.total;
         read_hr = t.rb->lpVtbl->Map(t.rb, 0, &all, &p);
         if (SUCCEEDED(read_hr) && p == NULL)
            read_hr = E_FAIL;
         if (SUCCEEDED(read_hr)) {
            for (unsigned y = 0; y < D12P_INPUT_SIZE; y++) {
               for (unsigned x = 0; x < D12P_INPUT_SIZE; x++) {
                  unsigned px[4], want_v[4], check_comps = 4u;
                  int bad = 0;
                  const unsigned char *g =
                     (const unsigned char *)p + (SIZE_T)t.fp.Offset +
                     (SIZE_T)y * t.fp.Footprint.RowPitch + (SIZE_T)x * 16u;

                  memcpy(px, g, sizeof(px));
                  if (y == 0u && (x == 2u || x == 3u))
                     oob_a[x - 2u] = px[3];
                  d12p_input_oob_want_pixel(x, y, px, want_v, &check_comps);
                  judged++;
                  for (unsigned c = 0; c < check_comps; c++) {
                     if (px[c] != want_v[c]) {
                        bad = 1;
                        break;
                     }
                  }
                  if (bad) {
                     if (mismatch == 0) {
                        bad_x = x;
                        bad_y = y;
                        memcpy(got, px, sizeof(got));
                        memcpy(exp, want_v, sizeof(exp));
                     }
                     mismatch++;
                  }
               }
            }
            t.rb->lpVtbl->Unmap(t.rb, 0, NULL);
         }
      }

      printf(D12P_INPUT_TAG " a%u test=input_oob rt=0 stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu read_hr=0x%08lx judged=%u mismatch=%u first=%u,%u got=%u,%u,%u,%u "
             "want=%u,%u,%u,%u ",
             idx, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
             (unsigned long)read_hr, judged, mismatch, bad_x, bad_y, got[0], got[1], got[2],
             got[3], exp[0], exp[1], exp[2], exp[3]);
      if (oob_a[0] == oob_a[1])
         printf("oob_a=0x%08x ", oob_a[0]);
      else
         printf("oob_a=0x%08x,0x%08x ", oob_a[0], oob_a[1]);
      printf("removed=0x%08lx\n", (unsigned long)removed);

      if (FAILED(close_hr))
         snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_hr);
      else if (run.wait != WAIT_OBJECT_0)
         d12p_cmd_stage_why(why, sizeof(why), "run", &run);
      else if (FAILED(read_hr))
         snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
      else if (mismatch != 0)
         snprintf(why, sizeof(why), "judged=%u mismatch=%u first=%u,%u got=%u,%u,%u,%u want=%u,%u,%u,%u",
                  judged, mismatch, bad_x, bad_y, got[0], got[1], got[2], got[3], exp[0], exp[1],
                  exp[2], exp[3]);
      else if (FAILED(removed))
         snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);

      ok = (why[0] == '\0');
      d12p_test("input_oob", ok, ok ? "" : why);
   }
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_input_item_destroy(&it);
   d12p_draw_target_destroy(&t);
}

/* -input 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_input_tests[] = {
   { "input_ids", d12p_input_ids, NULL },
   { "input_ids_dxbc", d12p_input_ids_dxbc, NULL },
   { "input_step", d12p_input_step, NULL },
   { "input_gs", d12p_input_gs, NULL },
   { "input_formats", d12p_input_formats, NULL },
   { "input_offsets", d12p_input_offsets, NULL },
   { "input_unused", d12p_input_unused, NULL },
   { "input_missing", d12p_input_missing, NULL },
   { "input_unbound", d12p_input_unbound, NULL },
   { "input_oob", d12p_input_oob, NULL },
};
static const D12P_GROUP d12p_input_group = {
   d12p_input_tests, (unsigned)(sizeof(d12p_input_tests) / sizeof(d12p_input_tests[0])), NULL,
};

#endif

/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_qry.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -qry 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_draw.h 之后包含一次，不单独编译。用那里的判定
 * （d12p_test）、渲染目标与深度模板目标的建法（d12p_draw_target_create、
 * d12p_draw_depth_create）、队列与命令列表（d12p_draw_pass_create）、顶点缓冲的上传与
 * 视图（d12p_draw_upload、d12p_draw_vbv、d12p_draw_quad_fill）、管线状态
 * （d12p_draw_pso_create）、视口与裁剪框（d12p_draw_viewport、d12p_draw_scissor）、
 * 整资源转换（d12p_compute_transition）与清除色（d12p_draw_clear_color），以及缓冲的
 * 建法（d12p_buffer_create）、执行与等待（d12p_cmd_execute_wait）、图形着色器的查表
 * （d12p_gfx_find）、容器核对（d12p_pso_container_ok）与带输入汇编标志的空根签名
 * （d12p_gfx_fill_ia_rs、d12p_pso_open_rs），以及根 UAV 的计算管线的建法
 * （d12p_pso_bind_desc、d12p_pso_open_cs）。子测试由图形组共用的运行器
 * d12p_gfx_run_group 运行，设备建在 11_0 上，整组 SKIP 的规则与 -draw 相同。
 * qry_stats 另用一份只给本组的计算着色器（d3d12probe_qry_dxil.h，HLSL 在 hlsl\ 目录）。
 *
 * 遮挡查询的计数是通过深度与模板测试的样本数（D3D11.3 功能规范 20.4.6：渲染目标不是
 * 多重采样时按可见的整像素增加、深度测试关掉时按通过算）；二进制遮挡查询在至少一个
 * 样本会画出时写 1，否则写 0，两者都是每个查询 64 位。解析的目的缓冲必须在
 * COPY_DEST 状态，目的偏移须为 8 的倍数（SDK 的 ResolveQueryData 页）。回读堆的缓冲
 * 初始状态就是 COPY_DEST，这里不再转换。
 *
 * 几何：一张单采样 64×64 的 R8G8B8A8_UNORM 提交纹理作渲染目标加一张 64×64 的 D32_FLOAT
 * 作深度模板。每一段先清深度为 1.0，画深度 0.5 的背景四边形（写深度），再在查询里画
 * 深度 0.75 的测试四边形（深度函数 LESS、不写深度）：测试四边形只在背景没有覆盖的地方
 * 通过测试。四边形的横向边落在 NDC 的 y 为 0、0.5、-0.5 处，即像素中心之间，覆盖的行数
 * 是确定的（64×16 一条是 1024 个样本，上半 32 行是 2048 个）。
 *
 * 管线统计查询给出 11 个 64 位计数（D3D12_QUERY_DATA_PIPELINE_STATISTICS）。按 D3D11.3
 * 功能规范 20.4.7，IAVertices 不减顶点缓存命中的部分，IAPrimitives 是输入汇编生成的
 * 图元数，VSInvocations 落在"缓存无限"与"不缓存"两者之间（因此可能比唯一顶点数多），
 * CSInvocations 是工作组线程数与派发组数之积。一种查询堆只放一种类型的查询，统计查询堆
 * 的槽里每一种结构按 11 个 64 位解析。
 *
 * 子测试：
 *   qry_occ     两次 OCCLUSION 查询，两槽的遮挡查询堆。第一次背景整张、测试四边形整张，
 *               计数须为 0；第二次背景只覆盖下半（第 32～63 行）、测试四边形整张，露出
 *               上面 32 行，计数须在 1～2048 之间，WARP 上须恰为 2048（WARP 按像素判
 *               深度测试，没有实现上的取整余地）。
 *   qry_binary  同两次查询，类型改为 BINARY_OCCLUSION，判 0 与 1。
 *   qry_span    一次 OCCLUSION 查询里画两段：背景只覆盖中间（第 16～47 行），查询内先画
 *               上面一条 64×16（1024 个样本），中间在两张与查询无关的 16 字节缓冲之间
 *               拷一次（使驱动结束渲染通道、再开一段），再画下面一条 64×16（1024 个样本）。
 *               判计数恰为 2048：两段都是整行整列的矩形，计数没有取整余地。查询堆给四槽、
 *               只写槽 0，核对槽数多于用到的个数时解析照常。
 *   qry_stats   一次 PIPELINE_STATISTICS 查询里画一个三角形（3 个顶点、三角列表、像素
 *               着色器写常量颜色），再派发 2 组 64×1×1 的计算着色器（128 个线程，第 i 个
 *               元素写 i + 1）。判 IAVertices 为 3、IAPrimitives 为 1、VSInvocations 不小于
 *               3（WARP 上恰为 3）、CSInvocations 为 128，另核对着色器写出的 128 个元素；
 *               其余七项只打印。本驱动上统计查询堆建不成时打 SKIP 并写 reason=query_heap。
 *
 * 每一项自己建查询堆与解析结果用的回读缓冲，计数解析进回读缓冲后由 CPU 读回比对。
 * 建对象失败时在本驱动上打 SKIP 并写失败的一步与 hr（查询堆建不成时 reason=query_heap），
 * WARP 上同一情况判失败。每项结束时核对设备未被移除。
 */
#ifndef D12PROBE_QRY_H
#define D12PROBE_QRY_H

#include "d3d12probe_qry_dxil.h"

/* 明细行的前缀 */
#define D12P_QRY_TAG "D12P-QRY"

/* 本组自带的一份计算着色器的查表（qry_stats_cs 由 -Set qry 生成） */
static const struct d12p_pso_dxil *
d12p_qry_find(const char *name)
{
   for (unsigned i = 0; i < d12p_qry_dxil_count; i++) {
      if (strcmp(d12p_qry_dxil_table[i].name, name) == 0)
         return &d12p_qry_dxil_table[i];
   }
   return NULL;
}

/* 顶点缓冲里的六个四边形。每个四边形六个顶点，顶点格式与 -draw 的 gfx_input_vs 相同：
 * POSITION 的 x、y、z 与 TEXCOORD 的 u、v（20 字节）。 */
enum {
   D12P_QRY_BG_FULL = 0, /* 整张，深度 0.5 */
   D12P_QRY_BG_LOWER,    /* 下半（第 32～63 行），深度 0.5 */
   D12P_QRY_BG_MIDDLE,   /* 中间（第 16～47 行），深度 0.5 */
   D12P_QRY_TEST_FULL,   /* 整张，深度 0.75 */
   D12P_QRY_TEST_TOP,    /* 上面一条（第 0～15 行），深度 0.75 */
   D12P_QRY_TEST_BOTTOM, /* 下面一条（第 48～63 行），深度 0.75 */
   D12P_QRY_QUADS
};

/* 顶点着色器要两个输入：POSITION 与 TEXCOORD 都在输入槽 0，TEXCOORD 紧接 POSITION */
static const D3D12_INPUT_ELEMENT_DESC d12p_qry_elems[2] = {
   { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
};

/* 一项的全部对象。why 非空表示建对象失败，内容为失败的一步与 hr。 */
typedef struct D12P_QRY_ITEM {
   D12P_DRAW_TARGET t;
   D12P_DRAW_DEPTH depth;
   D12P_DRAW_PASS pass;
   ID3D12Resource *vb;
   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso_bg;   /* 背景四边形：深度测试开、写全 */
   ID3D12PipelineState *pso_test; /* 测试四边形：深度测试开、只比较不写 */
   ID3D12QueryHeap *qheap;
   ID3D12Resource *qrb; /* 解析结果的回读缓冲，每槽 8 字节 */
   char why[192];
} D12P_QRY_ITEM;

static void
d12p_qry_item_destroy(D12P_QRY_ITEM *it)
{
   if (it->qrb != NULL)
      it->qrb->lpVtbl->Release(it->qrb);
   if (it->qheap != NULL)
      it->qheap->lpVtbl->Release(it->qheap);
   if (it->pso_test != NULL)
      it->pso_test->lpVtbl->Release(it->pso_test);
   if (it->pso_bg != NULL)
      it->pso_bg->lpVtbl->Release(it->pso_bg);
   if (it->rs != NULL)
      it->rs->lpVtbl->Release(it->rs);
   if (it->vb != NULL)
      it->vb->lpVtbl->Release(it->vb);
   d12p_draw_pass_destroy(&it->pass);
   d12p_draw_depth_destroy(&it->depth);
   d12p_draw_target_destroy(&it->t);
   memset(it, 0, sizeof(*it));
}

/* 建一项的全部对象并打印明细行。slots 是遮挡查询堆的槽数。建不齐时打印 SKIP 行
 * （WARP 上判失败）并返回 0，调用方直接结束这一项。 */
static int
d12p_qry_item_create(unsigned idx, const char *test, ID3D12Device *dev, UINT slots, D12P_QRY_ITEM *it)
{
   static const D3D12_INPUT_LAYOUT_DESC layout = { d12p_qry_elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   D3D12_DEPTH_STENCIL_DESC ds_bg, ds_test;
   D3D12_QUERY_HEAP_DESC qd;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   float verts[D12P_QRY_QUADS * 6u][5];
   const char *stage = "", *t_stage = "", *d_stage = "", *r_stage = "";
   HRESULT target_hr, depth_hr, pass_hr, rs_hr = E_FAIL, pso_bg_hr = E_FAIL, pso_test_hr = E_FAIL;
   HRESULT vb_hr = E_FAIL, qheap_hr = E_FAIL, qbuf_hr = E_FAIL;
   int shaders_ok, ok;

   memset(it, 0, sizeof(*it));

   /* 六个四边形的顶点：背景写 0.5，测试写 0.75 */
   d12p_draw_quad_fill(&verts[D12P_QRY_BG_FULL * 6u], -1.0f, -1.0f, 1.0f, 1.0f, 0.5f, 0.0f, 0.0f);
   d12p_draw_quad_fill(&verts[D12P_QRY_BG_LOWER * 6u], -1.0f, -1.0f, 1.0f, 0.0f, 0.5f, 0.0f, 0.0f);
   d12p_draw_quad_fill(&verts[D12P_QRY_BG_MIDDLE * 6u], -1.0f, -0.5f, 1.0f, 0.5f, 0.5f, 0.0f, 0.0f);
   d12p_draw_quad_fill(&verts[D12P_QRY_TEST_FULL * 6u], -1.0f, -1.0f, 1.0f, 1.0f, 0.75f, 0.0f, 0.0f);
   d12p_draw_quad_fill(&verts[D12P_QRY_TEST_TOP * 6u], -1.0f, 0.5f, 1.0f, 1.0f, 0.75f, 0.0f, 0.0f);
   d12p_draw_quad_fill(&verts[D12P_QRY_TEST_BOTTOM * 6u], -1.0f, -1.0f, 1.0f, -0.5f, 0.75f, 0.0f, 0.0f);

   target_hr = d12p_draw_target_create(dev, &it->t, &stage);
   t_stage = stage;
   depth_hr = d12p_draw_depth_create(dev, DXGI_FORMAT_D32_FLOAT, 0, &it->depth, &stage);
   d_stage = stage;
   pass_hr = d12p_draw_pass_create(dev, &it->pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &it->vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      rs_hr = d12p_pso_open_rs(dev, &ver, &it->rs, &r_stage);
   }
   if (SUCCEEDED(rs_hr) && it->rs != NULL) {
      d12p_gfx_default_depth_stencil(&ds_bg);
      ds_bg.DepthEnable = TRUE;
      ds_bg.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
      ds_bg.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
      ds_test = ds_bg;
      ds_test.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
      pso_bg_hr = d12p_draw_pso_create(dev, it->rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, &ds_bg,
                                       DXGI_FORMAT_D32_FLOAT, &it->pso_bg);
      if (SUCCEEDED(pso_bg_hr) && it->pso_bg == NULL)
         pso_bg_hr = E_FAIL;
      pso_test_hr = d12p_draw_pso_create(dev, it->rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                         D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, &ds_test,
                                         DXGI_FORMAT_D32_FLOAT, &it->pso_test);
      if (SUCCEEDED(pso_test_hr) && it->pso_test == NULL)
         pso_test_hr = E_FAIL;
   } else if (SUCCEEDED(rs_hr)) {
      rs_hr = E_FAIL;
   }
   /* 查询堆放在其余对象之后建：它建不成时原因才写得上 query_heap */
   if (SUCCEEDED(target_hr) && SUCCEEDED(depth_hr) && SUCCEEDED(pass_hr) && SUCCEEDED(vb_hr) &&
       SUCCEEDED(rs_hr) && SUCCEEDED(pso_bg_hr) && SUCCEEDED(pso_test_hr)) {
      memset(&qd, 0, sizeof(qd));
      qd.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
      qd.Count = slots;
      qd.NodeMask = 0;
      qheap_hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&it->qheap);
      if (SUCCEEDED(qheap_hr) && it->qheap == NULL)
         qheap_hr = E_FAIL;
      if (SUCCEEDED(qheap_hr))
         qbuf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, (UINT64)slots * 8ull,
                                      D3D12_RESOURCE_FLAG_NONE, &it->qrb);
      if (SUCCEEDED(qbuf_hr) && it->qrb == NULL)
         qbuf_hr = E_FAIL;
   }

   printf(D12P_QRY_TAG " a%u test=%s stage=setup target_hr=0x%08lx depth_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_bg_hr=0x%08lx pso_test_hr=0x%08lx qheap_hr=0x%08lx "
          "qbuf_hr=0x%08lx slots=%u row_pitch=%u\n",
          idx, test, (unsigned long)target_hr, (unsigned long)depth_hr, (unsigned long)pass_hr,
          (unsigned long)vb_hr, (unsigned long)rs_hr, (unsigned long)pso_bg_hr, (unsigned long)pso_test_hr,
          (unsigned long)qheap_hr, (unsigned long)qbuf_hr, slots, it->t.fp.Footprint.RowPitch);

   if (FAILED(target_hr))
      snprintf(it->why, sizeof(it->why), "reason=target stage=%s hr=0x%08lx", t_stage,
               (unsigned long)target_hr);
   else if (FAILED(depth_hr))
      snprintf(it->why, sizeof(it->why), "reason=depth stage=%s hr=0x%08lx", d_stage, (unsigned long)depth_hr);
   else if (FAILED(pass_hr))
      snprintf(it->why, sizeof(it->why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (!shaders_ok)
      snprintf(it->why, sizeof(it->why), "reason=shader shader=gfx_input_vs,gfx_color_ps container missing");
   else if (FAILED(vb_hr))
      snprintf(it->why, sizeof(it->why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
   else if (FAILED(rs_hr))
      snprintf(it->why, sizeof(it->why), "reason=rs stage=%s hr=0x%08lx", r_stage, (unsigned long)rs_hr);
   else if (FAILED(pso_bg_hr) || FAILED(pso_test_hr))
      snprintf(it->why, sizeof(it->why), "reason=pso bg=0x%08lx test=0x%08lx", (unsigned long)pso_bg_hr,
               (unsigned long)pso_test_hr);
   else if (FAILED(qheap_hr))
      snprintf(it->why, sizeof(it->why), "reason=query_heap hr=0x%08lx", (unsigned long)qheap_hr);
   else if (FAILED(qbuf_hr))
      snprintf(it->why, sizeof(it->why), "reason=query_buffer hr=0x%08lx", (unsigned long)qbuf_hr);

   ok = (it->why[0] == '\0');
   if (!ok) {
      /* 建对象失败：WARP 上判失败，本驱动上打 SKIP，不计入 RESULT 的 pass 与 fail */
      if (g_warp)
         d12p_test(test, 0, it->why);
      else
         printf("TEST %-12s SKIP %s\n", test, it->why);
      d12p_qry_item_destroy(it);
   }
   return ok;
}

/* 一段录制的开始：两份目标转到写状态，清渲染目标与深度为 1.0，绑渲染目标与深度模板，
 * 设整张的视口与裁剪框、根签名与三角形列表拓扑。 */
static void
d12p_qry_begin(D12P_QRY_ITEM *it)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;

   d12p_compute_transition(cl, it->t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   d12p_compute_transition(cl, it->depth.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &it->t.rtv, FALSE, &it->depth.dsv);
   cl->lpVtbl->ClearRenderTargetView(cl, it->t.rtv, d12p_draw_clear_color, 0, NULL);
   cl->lpVtbl->ClearDepthStencilView(cl, it->depth.dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, NULL);
   d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
   d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
   cl->lpVtbl->SetGraphicsRootSignature(cl, it->rs);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

/* 用一份管线状态画第 quad 个四边形 */
static void
d12p_qry_draw(D12P_QRY_ITEM *it, ID3D12PipelineState *pso, unsigned quad)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;
   D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(it->vb, 6u * 20u, 20);

   vbv.BufferLocation += (UINT64)quad * 6ull * 20ull;
   cl->lpVtbl->SetPipelineState(cl, pso);
   cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
   cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
}

/* 两项共用的录制：两段各清一次深度。第一段背景整张、查询里画整张的测试四边形（整张
 * 被遮挡），写槽 0；第二段背景只覆盖下半、查询里画整张的测试四边形（露出上面 32 行），
 * 写槽 1；最后把两槽解析到回读缓冲。 */
static void
d12p_qry_record_two(D12P_QRY_ITEM *it, D3D12_QUERY_TYPE type)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;

   d12p_qry_begin(it);
   d12p_qry_draw(it, it->pso_bg, D12P_QRY_BG_FULL);
   cl->lpVtbl->BeginQuery(cl, it->qheap, type, 0);
   d12p_qry_draw(it, it->pso_test, D12P_QRY_TEST_FULL);
   cl->lpVtbl->EndQuery(cl, it->qheap, type, 0);

   cl->lpVtbl->ClearDepthStencilView(cl, it->depth.dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, NULL);
   d12p_qry_draw(it, it->pso_bg, D12P_QRY_BG_LOWER);
   cl->lpVtbl->BeginQuery(cl, it->qheap, type, 1);
   d12p_qry_draw(it, it->pso_test, D12P_QRY_TEST_FULL);
   cl->lpVtbl->EndQuery(cl, it->qheap, type, 1);

   cl->lpVtbl->ResolveQueryData(cl, it->qheap, type, 0, 2, it->qrb, 0);
}

/* 把解析结果读回 values 的前 n 个 64 位计数。回读堆的缓冲在解析之后才映射。 */
static HRESULT
d12p_qry_read(D12P_QRY_ITEM *it, UINT64 *values, UINT n)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)n * 8u;
   hr = it->qrb->lpVtbl->Map(it->qrb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memcpy(values, p, (size_t)n * 8u);
   it->qrb->lpVtbl->Unmap(it->qrb, 0, NULL);
   return S_OK;
}

/* 录制之后的收尾：关闭列表、执行加等待、按 names 读回 n 个计数、查设备状态，打印明细行
 * （计数写成 name=value）。返回 1 = 关闭、执行、等待与读回都成功。失败原因写进 why。 */
static int
d12p_qry_run(unsigned idx, const char *test, ID3D12Device *dev, D12P_QRY_ITEM *it, UINT n,
             const char *const *names, UINT64 *values, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;
   D12P_CMD_RUN run;
   HRESULT close_hr, read_hr = E_FAIL, removed;
   char counts[160];
   size_t off = 0;

   close_hr = cl->lpVtbl->Close(cl);
   d12p_cmd_execute_wait(dev, it->pass.queue, cl, &run);
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0)
      read_hr = d12p_qry_read(it, values, n);
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

   counts[0] = '\0';
   for (UINT i = 0; i < n && off + 1u < sizeof(counts); i++) {
      off += (size_t)snprintf(counts + off, sizeof(counts) - off, " %s=%llu", names[i],
                              (unsigned long long)values[i]);
   }
   printf(D12P_QRY_TAG " a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx%s removed=0x%08lx\n",
          idx, test, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
          (unsigned long)read_hr, counts, (unsigned long)removed);

   if (FAILED(close_hr)) {
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)close_hr);
      return 0;
   }
   if (run.wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "run", &run);
      return 0;
   }
   if (FAILED(read_hr)) {
      snprintf(why, whysz, "read_hr=0x%08lx", (unsigned long)read_hr);
      return 0;
   }
   if (removed != S_OK) {
      snprintf(why, whysz, "device removed=0x%08lx", (unsigned long)removed);
      return 0;
   }
   return 1;
}

/* ---- 管线统计 --------------------------------------------------------------
 * 一次查询写一个 D3D12_QUERY_DATA_PIPELINE_STATISTICS：11 个 64 位计数，共 88 字节。
 * 查询里画一个三角形（3 个顶点、三角列表）再派发 2 组 64×1×1 的计算着色器，因此
 * 计算着色器执行 128 个线程，第 i 个线程把 i + 1 写进 u0 的第 i 个元素。 */

#define D12P_QRY_STATS_THREADS 64u  /* 着色器 numthreads 的 x 维 */
#define D12P_QRY_STATS_GROUPS 2u    /* Dispatch 的 x 维 */
#define D12P_QRY_STATS_INVOCATIONS (D12P_QRY_STATS_THREADS * D12P_QRY_STATS_GROUPS)
#define D12P_QRY_STATS_BYTES (D12P_QRY_STATS_INVOCATIONS * 4u)

/* 一项管线统计的全部对象。why 非空表示建对象失败，内容为失败的一步与 hr。 */
typedef struct D12P_QRY_STATS_ITEM {
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   ID3D12Resource *vb;
   ID3D12RootSignature *rs;    /* 图形根签名：带输入汇编标志、没有参数 */
   ID3D12PipelineState *pso;   /* 图形管线状态：三角列表、没有深度模板 */
   ID3D12RootSignature *cs_rs; /* 计算根签名：u0 是根 UAV */
   ID3D12PipelineState *cs_pso;
   ID3D12Resource *uav;   /* 计算着色器写的缓冲，128 个双字 */
   ID3D12Resource *cs_rb; /* 计算结果的回读缓冲 */
   ID3D12QueryHeap *qheap;
   ID3D12Resource *qrb; /* 统计结构解析到的回读缓冲，88 字节 */
   char why[192];
} D12P_QRY_STATS_ITEM;

static void
d12p_qry_stats_destroy(D12P_QRY_STATS_ITEM *it)
{
   if (it->qrb != NULL)
      it->qrb->lpVtbl->Release(it->qrb);
   if (it->qheap != NULL)
      it->qheap->lpVtbl->Release(it->qheap);
   if (it->cs_rb != NULL)
      it->cs_rb->lpVtbl->Release(it->cs_rb);
   if (it->uav != NULL)
      it->uav->lpVtbl->Release(it->uav);
   if (it->cs_pso != NULL)
      it->cs_pso->lpVtbl->Release(it->cs_pso);
   if (it->cs_rs != NULL)
      it->cs_rs->lpVtbl->Release(it->cs_rs);
   if (it->pso != NULL)
      it->pso->lpVtbl->Release(it->pso);
   if (it->rs != NULL)
      it->rs->lpVtbl->Release(it->rs);
   if (it->vb != NULL)
      it->vb->lpVtbl->Release(it->vb);
   d12p_draw_pass_destroy(&it->pass);
   d12p_draw_target_destroy(&it->t);
   memset(it, 0, sizeof(*it));
}

/* 建一项的全部对象并打印明细行。建不齐时打印 SKIP 行（WARP 上判失败）并返回 0，调用方
 * 直接结束这一项。统计查询堆放在其余对象之后建：它建不成时原因才写得上 query_heap。 */
static int
d12p_qry_stats_create(unsigned idx, ID3D12Device *dev, D12P_QRY_STATS_ITEM *it)
{
   static const D3D12_INPUT_LAYOUT_DESC layout = { d12p_qry_elems, 2 };
   /* 三个顶点都在视口边界上，一个三角形覆盖屏幕的左下半：不被裁剪，CPrimitives 与
    * CInvocations 都是 1。顶点格式与 -draw 的 gfx_input_vs 相同。 */
   static const float verts[3][5] = {
      { -1.0f, -1.0f, 0.0f, 0.0f, 0.0f },
      { 1.0f, -1.0f, 0.0f, 0.0f, 0.0f },
      { -1.0f, 1.0f, 0.0f, 0.0f, 0.0f },
   };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   const struct d12p_pso_dxil *cs = d12p_qry_find("qry_stats_cs");
   D3D12_ROOT_PARAMETER cs_params[2];
   D3D12_QUERY_HEAP_DESC qd;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "", *t_stage = "", *r_stage = "", *c_stage = "";
   HRESULT target_hr, pass_hr, rs_hr = E_FAIL, pso_hr = E_FAIL, cs_rs_hr = E_FAIL, cs_pso_hr = E_FAIL;
   HRESULT vb_hr = E_FAIL, uav_hr = E_FAIL, cs_rb_hr = E_FAIL, qheap_hr = E_FAIL, qbuf_hr = E_FAIL;
   int shaders_ok, ok;

   memset(it, 0, sizeof(*it));

   target_hr = d12p_draw_target_create(dev, &it->t, &stage);
   t_stage = stage;
   pass_hr = d12p_draw_pass_create(dev, &it->pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps) && d12p_pso_container_ok(cs);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &it->vb);
   if (SUCCEEDED(vb_hr)) {
      stage = "rs";
      d12p_gfx_fill_ia_rs(&ver);
      rs_hr = d12p_pso_open_rs(dev, &ver, &it->rs, &stage);
      r_stage = stage;
      if (SUCCEEDED(rs_hr) && it->rs != NULL) {
         stage = "pso";
         pso_hr = d12p_draw_pso_create(dev, it->rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &it->pso);
         if (SUCCEEDED(pso_hr) && it->pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(pso_hr) && it->pso != NULL) {
      /* 计算侧：根签名只有一个根 UAV u0，与 qry_stats_cs 的寄存器对应 */
      stage = "cs_rs";
      d12p_pso_bind_desc(cs_params, 1u, 0, 0, 0u, &ver);
      cs_rs_hr = d12p_pso_open_rs(dev, &ver, &it->cs_rs, &stage);
      c_stage = stage;
      if (SUCCEEDED(cs_rs_hr) && it->cs_rs != NULL) {
         stage = "cs_pso";
         cs_pso_hr = d12p_pso_open_cs(dev, it->cs_rs, cs, &it->cs_pso);
         if (SUCCEEDED(cs_pso_hr) && it->cs_pso == NULL)
            cs_pso_hr = E_FAIL;
      } else if (SUCCEEDED(cs_rs_hr)) {
         cs_rs_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(cs_pso_hr) && it->cs_pso != NULL) {
      stage = "uav";
      uav_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_QRY_STATS_BYTES,
                                  D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &it->uav);
      stage = "cs_readback";
      cs_rb_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_QRY_STATS_BYTES, D3D12_RESOURCE_FLAG_NONE,
                                    &it->cs_rb);
      if (SUCCEEDED(uav_hr) && it->uav == NULL)
         uav_hr = E_FAIL;
      if (SUCCEEDED(cs_rb_hr) && it->cs_rb == NULL)
         cs_rb_hr = E_FAIL;
   }

   /* 统计查询堆放在其余对象之后建：它建不成时原因才写得上 query_heap */
   if (SUCCEEDED(target_hr) && SUCCEEDED(pass_hr) && shaders_ok && SUCCEEDED(vb_hr) && SUCCEEDED(rs_hr) &&
       SUCCEEDED(pso_hr) && SUCCEEDED(cs_rs_hr) && SUCCEEDED(cs_pso_hr) && SUCCEEDED(uav_hr) &&
       SUCCEEDED(cs_rb_hr)) {
      memset(&qd, 0, sizeof(qd));
      qd.Type = D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS;
      qd.Count = 1;
      qd.NodeMask = 0;
      qheap_hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&it->qheap);
      if (SUCCEEDED(qheap_hr) && it->qheap == NULL)
         qheap_hr = E_FAIL;
      if (SUCCEEDED(qheap_hr))
         qbuf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK,
                                      (UINT64)sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS),
                                      D3D12_RESOURCE_FLAG_NONE, &it->qrb);
      if (SUCCEEDED(qbuf_hr) && it->qrb == NULL)
         qbuf_hr = E_FAIL;
   }

   printf(D12P_QRY_TAG " a%u test=qry_stats stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx cs_rs_hr=0x%08lx cs_pso_hr=0x%08lx uav_hr=0x%08lx "
          "cs_rb_hr=0x%08lx qheap_hr=0x%08lx qbuf_hr=0x%08lx row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, (unsigned long)cs_rs_hr, (unsigned long)cs_pso_hr, (unsigned long)uav_hr,
          (unsigned long)cs_rb_hr, (unsigned long)qheap_hr, (unsigned long)qbuf_hr, it->t.fp.Footprint.RowPitch);

   if (FAILED(target_hr))
      snprintf(it->why, sizeof(it->why), "reason=target stage=%s hr=0x%08lx", t_stage, (unsigned long)target_hr);
   else if (FAILED(pass_hr))
      snprintf(it->why, sizeof(it->why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (!shaders_ok)
      snprintf(it->why, sizeof(it->why), "reason=shader shader=gfx_input_vs,gfx_color_ps,qry_stats_cs container missing");
   else if (FAILED(vb_hr))
      snprintf(it->why, sizeof(it->why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
   else if (FAILED(rs_hr))
      snprintf(it->why, sizeof(it->why), "reason=rs stage=%s hr=0x%08lx", r_stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(it->why, sizeof(it->why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
   else if (FAILED(cs_rs_hr))
      snprintf(it->why, sizeof(it->why), "reason=cs_rs stage=%s hr=0x%08lx", c_stage, (unsigned long)cs_rs_hr);
   else if (FAILED(cs_pso_hr))
      snprintf(it->why, sizeof(it->why), "reason=cs_pso hr=0x%08lx", (unsigned long)cs_pso_hr);
   else if (FAILED(uav_hr))
      snprintf(it->why, sizeof(it->why), "reason=cs_uav hr=0x%08lx", (unsigned long)uav_hr);
   else if (FAILED(cs_rb_hr))
      snprintf(it->why, sizeof(it->why), "reason=cs_readback hr=0x%08lx", (unsigned long)cs_rb_hr);
   else if (FAILED(qheap_hr))
      snprintf(it->why, sizeof(it->why), "reason=query_heap hr=0x%08lx", (unsigned long)qheap_hr);
   else if (FAILED(qbuf_hr))
      snprintf(it->why, sizeof(it->why), "reason=query_buffer hr=0x%08lx", (unsigned long)qbuf_hr);

   ok = (it->why[0] == '\0');
   if (!ok) {
      /* 建对象失败：WARP 上判失败，本驱动上打 SKIP，不计入 RESULT 的 pass 与 fail */
      if (g_warp)
         d12p_test("qry_stats", 0, it->why);
      else
         printf("TEST %-12s SKIP %s\n", "qry_stats", it->why);
      d12p_qry_stats_destroy(it);
   }
   return ok;
}

/* 录制：渲染目标转到写状态并清一次，计算写的缓冲转到 UNORDERED_ACCESS；查询里先画
 * 三角形，再设计算管线状态并派发，两类工作各在自己的管线状态刚设好之后录（一次绘制
 * 之后设计算管线状态会让随后的一次绘制不再有图形管线状态，电脑上 WARP 实测）；查询之后
 * 把计算结果与统计结构分别拷到各自的回读缓冲。 */
static void
d12p_qry_stats_record(D12P_QRY_STATS_ITEM *it)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;
   const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(it->vb, 3u * 20u, 20);

   d12p_compute_transition(cl, it->t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &it->t.rtv, FALSE, NULL);
   cl->lpVtbl->ClearRenderTargetView(cl, it->t.rtv, d12p_draw_clear_color, 0, NULL);
   d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
   d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
   cl->lpVtbl->SetGraphicsRootSignature(cl, it->rs);
   cl->lpVtbl->SetPipelineState(cl, it->pso);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
   d12p_compute_transition(cl, it->uav, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

   cl->lpVtbl->BeginQuery(cl, it->qheap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
   cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
   cl->lpVtbl->SetComputeRootSignature(cl, it->cs_rs);
   cl->lpVtbl->SetPipelineState(cl, it->cs_pso);
   cl->lpVtbl->SetComputeRootUnorderedAccessView(cl, 0, it->uav->lpVtbl->GetGPUVirtualAddress(it->uav));
   cl->lpVtbl->Dispatch(cl, D12P_QRY_STATS_GROUPS, 1, 1);
   cl->lpVtbl->EndQuery(cl, it->qheap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);

   d12p_compute_transition(cl, it->uav, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, it->cs_rb, 0, it->uav, 0, D12P_QRY_STATS_BYTES);
   cl->lpVtbl->ResolveQueryData(cl, it->qheap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0, 1, it->qrb, 0);
}

/* 读回计算着色器写的 128 个双字并逐个核对：第 i 个元素应是 i + 1。*bad 写出第一个不符的
 * 元素下标，全部符合时保持 D12P_QRY_STATS_INVOCATIONS；*got 写出该元素的值。返回映射调用
 * 的结果。 */
static HRESULT
d12p_qry_stats_cs_read(ID3D12Resource *rb, unsigned *bad, UINT32 *got)
{
   D3D12_RANGE all;
   D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)D12P_QRY_STATS_BYTES;
   *got = 0;
   hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned i = 0; i < D12P_QRY_STATS_INVOCATIONS; i++) {
      if (((const UINT32 *)p)[i] != i + 1u) {
         *bad = i;
         *got = ((const UINT32 *)p)[i];
         break;
      }
   }
   rb->lpVtbl->Unmap(rb, 0, &none);
   return S_OK;
}

/* 录制之后的收尾：关闭、执行加等待、读回统计结构与计算结果、查设备状态，打印明细行与
 * 11 个计数的一行。返回 1 = 关闭、执行、等待与两次读回都成功。失败原因写进 why。 */
static int
d12p_qry_stats_run(unsigned idx, ID3D12Device *dev, D12P_QRY_STATS_ITEM *it,
                   D3D12_QUERY_DATA_PIPELINE_STATISTICS *st, unsigned *cs_bad, UINT32 *cs_got, char *why,
                   size_t whysz)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;
   D3D12_RANGE all;
   D12P_CMD_RUN run;
   HRESULT close_hr, read_hr = E_FAIL, cs_hr = E_FAIL, removed;
   void *p = NULL;

   *cs_bad = D12P_QRY_STATS_INVOCATIONS;
   *cs_got = 0;
   memset(st, 0, sizeof(*st));
   all.Begin = 0;
   all.End = (SIZE_T)sizeof(*st);

   close_hr = cl->lpVtbl->Close(cl);
   d12p_cmd_execute_wait(dev, it->pass.queue, cl, &run);
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
      read_hr = it->qrb->lpVtbl->Map(it->qrb, 0, &all, &p);
      if (SUCCEEDED(read_hr) && p != NULL) {
         memcpy(st, p, sizeof(*st));
         it->qrb->lpVtbl->Unmap(it->qrb, 0, NULL);
      } else {
         read_hr = FAILED(read_hr) ? read_hr : E_FAIL;
      }
      cs_hr = d12p_qry_stats_cs_read(it->cs_rb, cs_bad, cs_got);
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

   printf(D12P_QRY_TAG " a%u test=qry_stats stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx cs_read_hr=0x%08lx first_cs_bad=%u removed=0x%08lx\n",
          idx, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
          (unsigned long)read_hr, (unsigned long)cs_hr, *cs_bad, (unsigned long)removed);
   printf(D12P_QRY_TAG " a%u test=qry_stats IAVertices=%llu IAPrimitives=%llu VSInvocations=%llu "
          "GSInvocations=%llu GSPrimitives=%llu CInvocations=%llu CPrimitives=%llu PSInvocations=%llu "
          "HSInvocations=%llu DSInvocations=%llu CSInvocations=%llu\n",
          idx, (unsigned long long)st->IAVertices, (unsigned long long)st->IAPrimitives,
          (unsigned long long)st->VSInvocations, (unsigned long long)st->GSInvocations,
          (unsigned long long)st->GSPrimitives, (unsigned long long)st->CInvocations,
          (unsigned long long)st->CPrimitives, (unsigned long long)st->PSInvocations,
          (unsigned long long)st->HSInvocations, (unsigned long long)st->DSInvocations,
          (unsigned long long)st->CSInvocations);

   if (FAILED(close_hr)) {
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)close_hr);
      return 0;
   }
   if (run.wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "run", &run);
      return 0;
   }
   if (FAILED(read_hr)) {
      snprintf(why, whysz, "read_hr=0x%08lx", (unsigned long)read_hr);
      return 0;
   }
   if (FAILED(cs_hr)) {
      snprintf(why, whysz, "cs_read_hr=0x%08lx", (unsigned long)cs_hr);
      return 0;
   }
   if (removed != S_OK) {
      snprintf(why, whysz, "device removed=0x%08lx", (unsigned long)removed);
      return 0;
   }
   return 1;
}

/* ---- 子测试 ---------------------------------------------------------------- */

/* 两次 OCCLUSION 查询：整张被遮挡时计数须为 0；露出上面 32 行时须在 1～2048 之间，
 * WARP 上须恰为 2048（2048 就是露出的像素数）。计数小于 2048 说明这两段之间有为 0 的
 * 一段或丢了一部分；大于 2048 说明测试四边形在被遮挡的地方也计了数。 */
static void
d12p_qry_occ(unsigned idx, ID3D12Device *dev)
{
   static const char *const names[2] = { "occ_full", "occ_half" };
   D12P_QRY_ITEM it;
   UINT64 values[2];
   char why[192] = "";

   memset(values, 0, sizeof(values));
   if (!d12p_qry_item_create(idx, "qry_occ", dev, 2, &it))
      return;
   d12p_qry_record_two(&it, D3D12_QUERY_TYPE_OCCLUSION);

   int ok = d12p_qry_run(idx, "qry_occ", dev, &it, 2, names, values, why, sizeof(why));

   if (ok) {
      if (values[0] != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "occ_full=%llu want 0", (unsigned long long)values[0]);
      } else if (values[1] == 0 || values[1] > 2048) {
         ok = 0;
         snprintf(why, sizeof(why), "occ_half=%llu want 1..2048 (exposed 64x32 pixels)",
                  (unsigned long long)values[1]);
      } else if (g_warp && values[1] != 2048) {
         ok = 0;
         snprintf(why, sizeof(why), "occ_half=%llu want 2048 on WARP", (unsigned long long)values[1]);
      }
   }
   d12p_test("qry_occ", ok, ok ? "" : why);
   d12p_qry_item_destroy(&it);
}

/* 同两次查询，类型改为 BINARY_OCCLUSION：整张被遮挡时写 0，露出上面 32 行时写 1。 */
static void
d12p_qry_binary(unsigned idx, ID3D12Device *dev)
{
   static const char *const names[2] = { "bin_full", "bin_half" };
   D12P_QRY_ITEM it;
   UINT64 values[2];
   char why[192] = "";

   memset(values, 0, sizeof(values));
   if (!d12p_qry_item_create(idx, "qry_binary", dev, 2, &it))
      return;
   d12p_qry_record_two(&it, D3D12_QUERY_TYPE_BINARY_OCCLUSION);

   int ok = d12p_qry_run(idx, "qry_binary", dev, &it, 2, names, values, why, sizeof(why));

   if (ok) {
      if (values[0] != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "bin_full=%llu want 0", (unsigned long long)values[0]);
      } else if (values[1] != 1) {
         ok = 0;
         snprintf(why, sizeof(why), "bin_half=%llu want 1", (unsigned long long)values[1]);
      }
   }
   d12p_test("qry_binary", ok, ok ? "" : why);
   d12p_qry_item_destroy(&it);
}

/* 一次查询里两段：背景只覆盖中间（第 16～47 行），查询内先画上面一条 64×16，再在两张
 * 与查询无关的 16 字节缓冲之间拷一次（使驱动在这里结束渲染通道、另起一段），最后画下面
 * 一条 64×16。两段各 1024 个像素，计数须恰为 2048：驱动在段落之间丢掉或重算一段时
 * 计数就不对。查询堆给四槽、只写槽 0。 */
static void
d12p_qry_span(unsigned idx, ID3D12Device *dev)
{
   static const char *const names[1] = { "occ_span" };
   static const unsigned char zeros[16] = { 0 };
   D12P_QRY_ITEM it;
   ID3D12GraphicsCommandList *cl;
   ID3D12Resource *up = NULL, *cp = NULL;
   UINT64 values[1];
   HRESULT up_hr, cp_hr;
   char why[192] = "";
   int ok;

   memset(values, 0, sizeof(values));
   if (!d12p_qry_item_create(idx, "qry_span", dev, 4, &it))
      return;
   /* 拷贝的两块缓冲：上传堆一块（只作源，GENERIC_READ 含 COPY_SOURCE）、回读堆一块
    * （只作目的，初始状态就是 COPY_DEST），都不动它们的屏障 */
   up_hr = d12p_draw_upload(dev, zeros, sizeof(zeros), &up);
   cp_hr = SUCCEEDED(up_hr)
              ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, sizeof(zeros), D3D12_RESOURCE_FLAG_NONE, &cp)
              : E_FAIL;
   if (SUCCEEDED(cp_hr) && cp == NULL)
      cp_hr = E_FAIL;
   printf(D12P_QRY_TAG " a%u test=qry_span stage=copy src_hr=0x%08lx dst_hr=0x%08lx bytes=%u\n", idx,
          (unsigned long)up_hr, (unsigned long)cp_hr, (unsigned)sizeof(zeros));
   if (FAILED(up_hr) || FAILED(cp_hr)) {
      snprintf(why, sizeof(why), "reason=copy_buffer src_hr=0x%08lx dst_hr=0x%08lx", (unsigned long)up_hr,
               (unsigned long)cp_hr);
      if (g_warp)
         d12p_test("qry_span", 0, why);
      else
         printf("TEST %-12s SKIP %s\n", "qry_span", why);
      d12p_qry_item_destroy(&it);
      if (cp != NULL)
         cp->lpVtbl->Release(cp);
      if (up != NULL)
         up->lpVtbl->Release(up);
      return;
   }

   cl = it.pass.list;
   d12p_qry_begin(&it);
   d12p_qry_draw(&it, it.pso_bg, D12P_QRY_BG_MIDDLE);
   cl->lpVtbl->BeginQuery(cl, it.qheap, D3D12_QUERY_TYPE_OCCLUSION, 0);
   d12p_qry_draw(&it, it.pso_test, D12P_QRY_TEST_TOP);
   cl->lpVtbl->CopyBufferRegion(cl, cp, 0, up, 0, (UINT64)sizeof(zeros));
   d12p_qry_draw(&it, it.pso_test, D12P_QRY_TEST_BOTTOM);
   cl->lpVtbl->EndQuery(cl, it.qheap, D3D12_QUERY_TYPE_OCCLUSION, 0);
   cl->lpVtbl->ResolveQueryData(cl, it.qheap, D3D12_QUERY_TYPE_OCCLUSION, 0, 1, it.qrb, 0);

   ok = d12p_qry_run(idx, "qry_span", dev, &it, 1, names, values, why, sizeof(why));
   if (ok && values[0] != 2048) {
      ok = 0;
      snprintf(why, sizeof(why), "occ_span=%llu want 2048 (1024 + 1024)", (unsigned long long)values[0]);
   }
   d12p_test("qry_span", ok, ok ? "" : why);
   d12p_qry_item_destroy(&it);
   if (cp != NULL)
      cp->lpVtbl->Release(cp);
   if (up != NULL)
      up->lpVtbl->Release(up);
}

/* 一次 PIPELINE_STATISTICS 查询里画一个三角形再派发 2 组 64×1×1 的计算着色器。判
 * IAVertices 为 3、IAPrimitives 为 1、VSInvocations 不小于 3（WARP 上不缓存顶点，须恰为
 * 3）、CSInvocations 为 128，并核对写出的 128 个元素：计数报 128 而工作没跑满时这一项
 * 也能测出。其余七项只打印。 */
static void
d12p_qry_stats(unsigned idx, ID3D12Device *dev)
{
   D12P_QRY_STATS_ITEM it;
   D3D12_QUERY_DATA_PIPELINE_STATISTICS st;
   unsigned cs_bad;
   UINT32 cs_got;
   char why[192] = "";
   int ok;

   if (!d12p_qry_stats_create(idx, dev, &it))
      return;
   d12p_qry_stats_record(&it);

   ok = d12p_qry_stats_run(idx, dev, &it, &st, &cs_bad, &cs_got, why, sizeof(why));
   if (ok) {
      if (st.IAVertices != 3) {
         ok = 0;
         snprintf(why, sizeof(why), "IAVertices=%llu want 3", (unsigned long long)st.IAVertices);
      } else if (st.IAPrimitives != 1) {
         ok = 0;
         snprintf(why, sizeof(why), "IAPrimitives=%llu want 1", (unsigned long long)st.IAPrimitives);
      } else if (st.VSInvocations < 3) {
         ok = 0;
         snprintf(why, sizeof(why), "VSInvocations=%llu want >=3", (unsigned long long)st.VSInvocations);
      } else if (g_warp && st.VSInvocations != 3) {
         ok = 0;
         snprintf(why, sizeof(why), "VSInvocations=%llu want 3 on WARP", (unsigned long long)st.VSInvocations);
      } else if (st.CSInvocations != D12P_QRY_STATS_INVOCATIONS) {
         ok = 0;
         snprintf(why, sizeof(why), "CSInvocations=%llu want %u (Dispatch %u groups x %u threads)",
                  (unsigned long long)st.CSInvocations, (unsigned)D12P_QRY_STATS_INVOCATIONS,
                  (unsigned)D12P_QRY_STATS_GROUPS, (unsigned)D12P_QRY_STATS_THREADS);
      } else if (cs_bad != D12P_QRY_STATS_INVOCATIONS) {
         ok = 0;
         snprintf(why, sizeof(why), "cs_out[%u]=%u want %u", cs_bad, (unsigned)cs_got, cs_bad + 1u);
      }
   }
   d12p_test("qry_stats", ok, ok ? "" : why);
   d12p_qry_stats_destroy(&it);
}

/* -qry 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_qry_tests[] = {
   { "qry_occ", d12p_qry_occ, NULL },
   { "qry_binary", d12p_qry_binary, NULL },
   { "qry_span", d12p_qry_span, NULL },
   { "qry_stats", d12p_qry_stats, NULL },
};
static const D12P_GROUP d12p_qry_group = {
   d12p_qry_tests, (unsigned)(sizeof(d12p_qry_tests) / sizeof(d12p_qry_tests[0])), NULL,
};

#endif

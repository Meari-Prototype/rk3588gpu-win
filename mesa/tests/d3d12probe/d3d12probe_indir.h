/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_indir.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -indir 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_qry.h 之后包含一次，不单独编译。用那里的判定
 * （d12p_test）、渲染目标与命令列表（d12p_draw_target_create、d12p_draw_pass_create、
 * d12p_draw_copy）、顶点缓冲的上传与视图（d12p_draw_upload、d12p_draw_vbv）、管线状态
 * （d12p_draw_pso_create）、视口与裁剪框（d12p_draw_viewport、d12p_draw_scissor）、根签名
 * 与计算管线（d12p_gfx_fill_ia_rs、d12p_pso_open_rs、d12p_pso_bind_desc、d12p_pso_open_cs）、
 * 容器核对（d12p_pso_container_ok）、整资源转换（d12p_compute_transition）与执行等待
 * （d12p_cmd_execute_wait），以及着色器查表（d12p_gfx_find、d12p_draw_find、d12p_qry_find）。
 * 子测试由图形组共用的运行器 d12p_gfx_run_group 运行，设备建在 11_0 上，整组 SKIP 的
 * 规则与 -draw 相同。
 *
 * 每一项把同一组参数画两遍：一遍逐个直接调 DrawInstanced、DrawIndexedInstanced 或
 * Dispatch（参考），另一遍把同样的参数装进参数缓冲、用一次 ExecuteIndirect 执行（间接）。
 * 两遍录进同一张命令列表的两张离屏渲染目标，执行一次之后把两张回读缓冲逐像素比对，
 * 因此判据是两遍逐像素相同（mismatch=0）。另核间接一遍画出的像素不是整张的清除色
 * （drawn>0；计数子测试里计数为 0 的一次除外）：参数一条也没有被采用时两遍都是空图，
 * 这一条把这种情况查出来。
 *
 * 参数按 DirectX 规范（IndirectDrawing.md）：一条命令的字节数是 DRAW 16、DRAW_INDEXED 20、
 * DISPATCH 12；步长是 4 的倍数且不小于它；带计数缓冲时实际条数是 min(计数,
 * MaxCommandCount)；参数缓冲要装下 (MaxCommandCount - 1) × 步长 + 一条命令的字节数。
 *
 * 子测试：
 *   indir_draw      DRAW 签名、步长 16、三条命令；顶点数、实例数、首顶点与首实例各取不
 *                   同的值。
 *   indir_indexed   DRAW_INDEXED 签名、步长 36；参数缓冲在 100 字节缓冲的偏移 8 处占
 *                   (3-1) × 36 + 20 = 92 字节；BaseVertexLocation 取负与正，
 *                   StartInstanceLocation 非 0。
 *   indir_count     DRAW 签名、MaxCommandCount 为 4，计数 0、2、9 各一次：分别画 0、2、
 *                   4 条；计数为 0 的一次两遍都是空图。
 *   indir_gpu       参数由计算着色器 indir_args_cs 写进 UAV，屏障
 *                   UNORDERED_ACCESS → INDIRECT_ARGUMENT 之后执行。
 *   indir_sysval    读 SV_VertexID 与 SV_InstanceID 的着色器，StartVertexLocation 为 5、
 *                   StartInstanceLocation 为 3；两个起始值只经取到的顶点与实例数据体现。
 *   indir_bundle    Bundle 里一次不带计数缓冲的绘制签名执行。
 *   indir_dispatch_range 派发签名、步长 16、MaxCommandCount 为 2，参数缓冲正好 28 字节
 *                   （(2-1) × 16 + 12）；派发结果写进 UAV 并拷回比对。
 *
 * 全部离屏，不建窗口、不在屏幕上绘制。
 */
#ifndef D12PROBE_INDIR_H
#define D12PROBE_INDIR_H

#include "d3d12probe_indir_dxil.h"

/* 明细行的前缀 */
#define D12P_INDIR_TAG "D12P-INDIR"

/* 本组自带的三份着色器（由 -Set indir 生成） */
static const struct d12p_pso_dxil *
d12p_indir_find(const char *name)
{
   for (unsigned i = 0; i < d12p_indir_dxil_count; i++) {
      if (strcmp(d12p_indir_dxil_table[i].name, name) == 0)
         return &d12p_indir_dxil_table[i];
   }
   return NULL;
}

/* ---- 几何 -------------------------------------------------------------------
 * 四个四边形，每个六个顶点（三角列表），顶点格式同 -draw 的 draw_inst_vs：POSITION 的
 * x、y、z（12 字节）。每个四边形占 6 个顶点，因此首顶点取 6 的倍数时选中一个完整的
 * 四边形。z 恒为 0.5，像素着色器 gfx_interp_ps 把它写进蓝通道，与黑色的清除色区分。 */
static const float d12p_indir_verts[24][3] = {
   { -0.90f, -0.90f, 0.5f }, { -0.50f, -0.90f, 0.5f }, { -0.90f, -0.50f, 0.5f },
   { -0.50f, -0.90f, 0.5f }, { -0.50f, -0.50f, 0.5f }, { -0.90f, -0.50f, 0.5f },
   { -0.45f, -0.90f, 0.5f }, { -0.05f, -0.90f, 0.5f }, { -0.45f, -0.50f, 0.5f },
   { -0.05f, -0.90f, 0.5f }, { -0.05f, -0.50f, 0.5f }, { -0.45f, -0.50f, 0.5f },
   { 0.05f, -0.90f, 0.5f },  { 0.45f, -0.90f, 0.5f },  { 0.05f, -0.50f, 0.5f },
   { 0.45f, -0.90f, 0.5f },  { 0.45f, -0.50f, 0.5f },  { 0.05f, -0.50f, 0.5f },
   { 0.55f, -0.90f, 0.5f },  { 0.95f, -0.90f, 0.5f },  { 0.55f, -0.50f, 0.5f },
   { 0.95f, -0.90f, 0.5f },  { 0.95f, -0.50f, 0.5f },  { 0.55f, -0.50f, 0.5f },
};

/* 逐实例偏移（8 字节一份）。索引由 StartInstanceLocation 加实例号得出，因此起始实例号
 * 决定从哪一份偏移开始取。 */
static const float d12p_indir_offsets[4][2] = {
   { 0.0f, 0.0f }, { -0.4f, 0.0f }, { 0.4f, 0.0f }, { 0.0f, 0.6f },
};

/* 16 位索引：两个四边形各六个，共 12 个 */
static const unsigned short d12p_indir_indices[12] = {
   0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u,
};

/* POSITION 在输入槽 0，OFFSET 在输入槽 1、逐实例 */
static const D3D12_INPUT_ELEMENT_DESC d12p_indir_elems[2] = {
   { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   { "OFFSET", 0, DXGI_FORMAT_R32G32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
};
static const D3D12_INPUT_LAYOUT_DESC d12p_indir_layout = { d12p_indir_elems, 2 };

/* 带 TEXCOORD 的同一组四边形（每顶点 20 字节，u 与 v 都是 0），给 Bundle 子测试用：
 * gfx_input_vs 的输入签名要 POSITION 与 TEXCOORD 两项，而 Bundle 里不绑逐实例数据。 */
static const float d12p_indir_flat_verts[24][5] = {
   { -0.90f, -0.90f, 0.5f, 0.0f, 0.0f }, { -0.50f, -0.90f, 0.5f, 0.0f, 0.0f },
   { -0.90f, -0.50f, 0.5f, 0.0f, 0.0f }, { -0.50f, -0.90f, 0.5f, 0.0f, 0.0f },
   { -0.50f, -0.50f, 0.5f, 0.0f, 0.0f }, { -0.90f, -0.50f, 0.5f, 0.0f, 0.0f },
   { -0.45f, -0.90f, 0.5f, 0.0f, 0.0f }, { -0.05f, -0.90f, 0.5f, 0.0f, 0.0f },
   { -0.45f, -0.50f, 0.5f, 0.0f, 0.0f }, { -0.05f, -0.90f, 0.5f, 0.0f, 0.0f },
   { -0.05f, -0.50f, 0.5f, 0.0f, 0.0f }, { -0.45f, -0.50f, 0.5f, 0.0f, 0.0f },
   { 0.05f, -0.90f, 0.5f, 0.0f, 0.0f },  { 0.45f, -0.90f, 0.5f, 0.0f, 0.0f },
   { 0.05f, -0.50f, 0.5f, 0.0f, 0.0f },  { 0.45f, -0.90f, 0.5f, 0.0f, 0.0f },
   { 0.45f, -0.50f, 0.5f, 0.0f, 0.0f },  { 0.05f, -0.50f, 0.5f, 0.0f, 0.0f },
   { 0.55f, -0.90f, 0.5f, 0.0f, 0.0f },  { 0.95f, -0.90f, 0.5f, 0.0f, 0.0f },
   { 0.55f, -0.50f, 0.5f, 0.0f, 0.0f },  { 0.95f, -0.90f, 0.5f, 0.0f, 0.0f },
   { 0.95f, -0.50f, 0.5f, 0.0f, 0.0f },  { 0.55f, -0.50f, 0.5f, 0.0f, 0.0f },
};
/* 读两个系统值的顶点缓冲：前 5 个与最后一个落在渲染目标之外，第 5～10 个是覆盖左下
 * 四分之一的四边形。首顶点取 5 时取到的正好是这个四边形。 */
static const float d12p_indir_sysval_verts[12][3] = {
   { -2.0f, -2.0f, 0.5f }, { -2.0f, -2.0f, 0.5f }, { -2.0f, -2.0f, 0.5f },
   { -2.0f, -2.0f, 0.5f }, { -2.0f, -2.0f, 0.5f },
   { -0.90f, -0.90f, 0.5f }, { -0.50f, -0.90f, 0.5f }, { -0.90f, -0.50f, 0.5f },
   { -0.50f, -0.90f, 0.5f }, { -0.50f, -0.50f, 0.5f }, { -0.90f, -0.50f, 0.5f },
   { -2.0f, -2.0f, 0.5f },
};

/* ---- 一对渲染目标 -----------------------------------------------------------
 * 每对里 ref 录直接绘制、ind 录间接执行。两者用同一份管线状态、同一份几何与同一个
 * 清除色，因此只要两遍的绘制参数相同，逐像素结果就必须相同。 */
typedef struct D12P_INDIR_PAIR {
   D12P_DRAW_TARGET ref;
   D12P_DRAW_TARGET ind;
} D12P_INDIR_PAIR;

/* 建 n 对渲染目标。建不齐时把失败的一步与 hr 写进 why 并返回失败；已建出的由调用方
 * 用 d12p_indir_pairs_destroy 释放。 */
static HRESULT
d12p_indir_pairs_create(ID3D12Device *dev, unsigned n, D12P_INDIR_PAIR *pairs, char *why, size_t whysz)
{
   const char *stage = "";

   memset(pairs, 0, sizeof(*pairs) * (size_t)n);
   for (unsigned i = 0; i < n; i++) {
      HRESULT hr = d12p_draw_target_create(dev, &pairs[i].ref, &stage);

      if (FAILED(hr) || pairs[i].ref.tex == NULL) {
         snprintf(why, whysz, "reason=target pair=%u side=ref stage=%s hr=0x%08lx", i, stage,
                  (unsigned long)hr);
         return FAILED(hr) ? hr : E_FAIL;
      }
      hr = d12p_draw_target_create(dev, &pairs[i].ind, &stage);
      if (FAILED(hr) || pairs[i].ind.tex == NULL) {
         snprintf(why, whysz, "reason=target pair=%u side=ind stage=%s hr=0x%08lx", i, stage,
                  (unsigned long)hr);
         return FAILED(hr) ? hr : E_FAIL;
      }
   }
   return S_OK;
}

static void
d12p_indir_pairs_destroy(D12P_INDIR_PAIR *pairs, unsigned n)
{
   for (unsigned i = 0; i < n; i++) {
      d12p_draw_target_destroy(&pairs[i].ind);
      d12p_draw_target_destroy(&pairs[i].ref);
   }
}

/* ---- 共用的建立与录制 ------------------------------------------------------- */

/* 一份图形管线：带输入汇编标志的空根签名与一份三角列表的管线状态。 */
static HRESULT
d12p_indir_gfx_pso(ID3D12Device *dev, const struct d12p_pso_dxil *vs, const struct d12p_pso_dxil *ps,
                   const D3D12_INPUT_LAYOUT_DESC *layout,
                   ID3D12RootSignature **rs, ID3D12PipelineState **pso, const char **stage)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   HRESULT hr;

   *rs = NULL;
   *pso = NULL;
   d12p_gfx_fill_ia_rs(&ver);
   *stage = "rs";
   hr = d12p_pso_open_rs(dev, &ver, rs, stage);
   if (FAILED(hr) || *rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "pso";
   hr = d12p_draw_pso_create(dev, *rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                             D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, layout, NULL, NULL,
                             DXGI_FORMAT_UNKNOWN, pso);
   return (SUCCEEDED(hr) && *pso != NULL) ? hr : (FAILED(hr) ? hr : E_FAIL);
}

/* 一份单参数的命令签名。参数类型是 type，步长是 stride 字节。根签名传空：命令签名只在
 * 改动根参数时才带根签名，只含绘制或派发参数的签名带上它会被运行时拒绝
 * （DirectX 规范 IndirectDrawing.md："The root signature must be specified if and only
 * if the command signature changes one of the root arguments"）。 */
static HRESULT
d12p_indir_signature(ID3D12Device *dev, D3D12_INDIRECT_ARGUMENT_TYPE type, UINT stride,
                     ID3D12CommandSignature **out)
{
   D3D12_INDIRECT_ARGUMENT_DESC item;
   D3D12_COMMAND_SIGNATURE_DESC desc;
   HRESULT hr;

   memset(&item, 0, sizeof(item));
   item.Type = type;
   memset(&desc, 0, sizeof(desc));
   desc.ByteStride = stride;
   desc.NumArgumentDescs = 1;
   desc.pArgumentDescs = &item;
   desc.NodeMask = 0;
   *out = NULL;
   hr = dev->lpVtbl->CreateCommandSignature(dev, &desc, NULL, &IID_ID3D12CommandSignature, (void **)out);
   return (SUCCEEDED(hr) && *out != NULL) ? hr : (FAILED(hr) ? hr : E_FAIL);
}

/* 一对目标里的一张的开始：目标转到写状态、绑 RTV、整张清除、整张视口与裁剪框、根签名、
 * 管线状态、三角列表拓扑与顶点（索引）缓冲。 */
static void
d12p_indir_begin(ID3D12GraphicsCommandList *cl, const D12P_DRAW_TARGET *t, ID3D12RootSignature *rs,
                 ID3D12PipelineState *pso, const D3D12_VERTEX_BUFFER_VIEW *vbv, unsigned nvbv,
                 const D3D12_INDEX_BUFFER_VIEW *ibv)
{
   d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &t->rtv, FALSE, NULL);
   cl->lpVtbl->ClearRenderTargetView(cl, t->rtv, d12p_draw_clear_color, 0, NULL);
   d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
   d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
   cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
   cl->lpVtbl->SetPipelineState(cl, pso);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   if (nvbv > 0)
      cl->lpVtbl->IASetVertexBuffers(cl, 0, nvbv, vbv);
   if (ibv != NULL)
      cl->lpVtbl->IASetIndexBuffer(cl, ibv);
}

/* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP 并写失败的一步与 hr，不计入 RESULT 的
 * pass 与 fail。 */
static void
d12p_indir_skip(const char *test, const char *why)
{
   if (g_warp)
      d12p_test(test, 0, why);
   else
      printf("TEST %-12s SKIP %s\n", test, why);
}

/* 一对目标的收尾：两张目标各拷进自己的回读缓冲，关闭列表、执行并等待，然后把两遍的
 * 像素逐字节比对。want[i] 为 1 时第 i 对必须画出像素，为 0 时必须整张是清除色。
 * 打印一行运行行并返回是否通过。 */
static int
d12p_indir_pair_finish(unsigned idx, const char *test, ID3D12Device *dev, D12P_DRAW_PASS *pass,
                       D12P_INDIR_PAIR *pairs, unsigned n, const int *want, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = pass->list;
   D12P_CMD_RUN run;
   HRESULT close_hr, read_hr = S_OK, removed;
   D3D12_RANGE all;
   unsigned judged = 0, mismatch = 0, drawn[4] = { 0, 0, 0, 0 };
   unsigned first_pair = 0, first_x = 0, first_y = 0, have_first = 0;
   char drawn_txt[48] = "";
   size_t off = 0;
   int ok = 1;

   for (unsigned i = 0; i < n; i++) {
      d12p_draw_copy(cl, &pairs[i].ref);
      d12p_draw_copy(cl, &pairs[i].ind);
   }
   close_hr = cl->lpVtbl->Close(cl);
   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, pass->queue, cl, &run);

   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
      for (unsigned i = 0; i < n && SUCCEEDED(read_hr); i++) {
         void *pref = NULL, *pind = NULL;
         const D12P_DRAW_TARGET *r = &pairs[i].ref, *d = &pairs[i].ind;
         HRESULT hr;

         all.Begin = 0;
         all.End = (SIZE_T)r->total;
         read_hr = r->rb->lpVtbl->Map(r->rb, 0, &all, &pref);
         if (FAILED(read_hr) || pref == NULL) {
            read_hr = FAILED(read_hr) ? read_hr : E_FAIL;
            break;
         }
         all.End = (SIZE_T)d->total;
         hr = d->rb->lpVtbl->Map(d->rb, 0, &all, &pind);
         if (FAILED(hr) || pind == NULL) {
            read_hr = FAILED(hr) ? hr : E_FAIL;
            r->rb->lpVtbl->Unmap(r->rb, 0, NULL);
            break;
         }
         for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
            for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
               const unsigned char *rp = (const unsigned char *)pref + (SIZE_T)r->fp.Offset +
                                         (SIZE_T)y * r->fp.Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;
               const unsigned char *dp = (const unsigned char *)pind + (SIZE_T)d->fp.Offset +
                                         (SIZE_T)y * d->fp.Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;

               judged++;

               for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
                  if (rp[c] != dp[c]) {
                     mismatch++;
                     if (!have_first) {
                        have_first = 1;
                        first_pair = i;
                        first_x = x;
                        first_y = y;
                     }
                     break;
                  }
               }
               {
                  int nonclear = 0;

                  for (unsigned c = 0; c < D12P_DRAW_BPP; c++)
                     nonclear |= dp[c] != d12p_draw_clear_rgba[c];
                  drawn[i] += (unsigned)nonclear;
               }
            }
         }
         d->rb->lpVtbl->Unmap(d->rb, 0, NULL);
         r->rb->lpVtbl->Unmap(r->rb, 0, NULL);
      }
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   for (unsigned i = 0; i < n; i++)
      off += (size_t)snprintf(drawn_txt + off, sizeof(drawn_txt) - off, "%s%u", i ? "," : "", drawn[i]);
   printf(D12P_INDIR_TAG " a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx judged=%u mismatch=%u drawn=%s first_pair=%u first=%u,%u removed=0x%08lx\n",
          idx, test, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
          (unsigned long)read_hr, judged, mismatch, drawn_txt, first_pair, first_x, first_y,
          (unsigned long)removed);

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
      snprintf(why, whysz, "pair=%u first=%u,%u mismatch=%u (direct and indirect differ)", first_pair,
               first_x, first_y, mismatch);
   } else if (removed != S_OK) {
      ok = 0;
      snprintf(why, whysz, "device removed=0x%08lx", (unsigned long)removed);
   } else {
      for (unsigned i = 0; i < n; i++) {
         if (want[i] == 1 && drawn[i] == 0) {
            ok = 0;
            snprintf(why, whysz, "pair=%u drawn=0 want>0", i);
         } else if (want[i] == 0 && drawn[i] != 0) {
            ok = 0;
            snprintf(why, whysz, "pair=%u drawn=%u want 0", i, drawn[i]);
         }
         if (!ok)
            break;
      }
   }
   return ok;
}

/* ---- 参数缓冲 --------------------------------------------------------------- */


/* 把 n 条命令按 stride 紧密排进 raw（raw 的字节数由调用方给出，其余字节保持 0），
 * 第一条从 base 字节处开始。 */
static void
d12p_indir_args_pack(unsigned char *raw, UINT64 bytes, UINT64 base, const void *args, unsigned n,
                     unsigned arg_bytes, unsigned stride)
{
   memset(raw, 0, (size_t)bytes);
   for (unsigned i = 0; i < n; i++)
      memcpy(raw + base + (UINT64)i * stride, (const unsigned char *)args + (size_t)i * arg_bytes,
             arg_bytes);
}

/* ---- 子测试 ----------------------------------------------------------------- */

/* DRAW 签名、步长 16、三条命令。首条一个实例、第二条两个实例且首实例为 1（读偏移 1
 * 与 2）、第三条从第 12 个顶点起取 12 个顶点（两个四边形）。 */
static void
d12p_indir_draw(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_DRAW_ARGUMENTS args[3] = {
      { 6, 1, 0, 0 },
      { 6, 2, 6, 1 },
      { 12, 1, 12, 3 },
   };
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_draw_find("draw_inst_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_VERTEX_BUFFER_VIEW vbv[2];
   ID3D12Resource *vb = NULL, *inst = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[48];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, inst_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT sig_hr = E_FAIL, args_hr = E_FAIL;
   int shaders_ok, ok = 1;

   memset(&pass, 0, sizeof(pass));
   d12p_indir_args_pack(raw, sizeof(raw), 0, args, 3, (unsigned)sizeof(args[0]), 16);
   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
      if (SUCCEEDED(vb_hr))
         inst_hr = d12p_draw_upload(dev, d12p_indir_offsets, sizeof(d12p_indir_offsets), &inst);
   }
   if (SUCCEEDED(inst_hr)) {
      rs_hr = d12p_indir_gfx_pso(dev, vs, ps, &d12p_indir_layout, &rs, &pso, &stage);
      pso_hr = rs_hr;
      if (SUCCEEDED(rs_hr) && pso != NULL)
         sig_hr = d12p_indir_signature(dev, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, 16, &sig);
      if (SUCCEEDED(sig_hr))
         args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
   }

   printf(D12P_INDIR_TAG " a%u test=indir_draw stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx inst_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx sig_hr=0x%08lx args_hr=0x%08lx "
          "stride=16 arg_bytes=16 commands=3 row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)inst_hr, (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr,
          (unsigned long)args_hr, pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=draw_inst_vs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(inst_hr))
         snprintf(why, sizeof(why), "reason=instance hr=0x%08lx", (unsigned long)inst_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   }
   ok = (why[0] == '\0');
   if (!ok) {
      d12p_indir_skip("indir_draw", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv[0] = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);
      vbv[1] = d12p_draw_vbv(inst, (UINT)sizeof(d12p_indir_offsets), 8);
      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, vbv, 2, NULL);
      for (unsigned i = 0; i < 3; i++) {
         cl->lpVtbl->DrawInstanced(cl, args[i].VertexCountPerInstance, args[i].InstanceCount,
                                   args[i].StartVertexLocation, args[i].StartInstanceLocation);
      }
      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, vbv, 2, NULL);
      cl->lpVtbl->ExecuteIndirect(cl, sig, 3, args_buf, 0, NULL, 0);
      ok = d12p_indir_pair_finish(idx, "indir_draw", dev, &pass, pairs, 1, want, why, sizeof(why));
      d12p_test("indir_draw", ok, ok ? "" : why);
   }
   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (inst != NULL)
      inst->lpVtbl->Release(inst);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 1);
}

/* DRAW_INDEXED 签名、步长 36，参数缓冲在 100 字节里的偏移 8 处占 92 字节。第二条从第
 * 6 个索引起、BaseVertexLocation 为 -6（取回第一个四边形）；第三条 BaseVertexLocation
 * 为 +6、两个实例、首实例为 2。 */
static void
d12p_indir_indexed(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_DRAW_INDEXED_ARGUMENTS args[3] = {
      { 6, 1, 0, 0, 0 },
      { 6, 1, 6, -6, 1 },
      { 6, 2, 0, 6, 2 },
   };
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_draw_find("draw_inst_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_VERTEX_BUFFER_VIEW vbv[2];
   D3D12_INDEX_BUFFER_VIEW ibv;
   ID3D12Resource *vb = NULL, *inst = NULL, *ib = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[100];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, inst_hr = E_FAIL, ib_hr = E_FAIL;
   HRESULT rs_hr = E_FAIL, pso_hr = E_FAIL, sig_hr = E_FAIL, args_hr = E_FAIL;
   int shaders_ok, ok = 1;

   memset(&pass, 0, sizeof(pass));
   memset(&ibv, 0, sizeof(ibv));
   d12p_indir_args_pack(raw, sizeof(raw), 8, args, 3, (unsigned)sizeof(args[0]), 36);
   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
      if (SUCCEEDED(vb_hr)) {
         inst_hr = d12p_draw_upload(dev, d12p_indir_offsets, sizeof(d12p_indir_offsets), &inst);
         if (SUCCEEDED(inst_hr))
            ib_hr = d12p_draw_upload(dev, d12p_indir_indices, sizeof(d12p_indir_indices), &ib);
      }
   }
   if (SUCCEEDED(ib_hr)) {
      rs_hr = d12p_indir_gfx_pso(dev, vs, ps, &d12p_indir_layout, &rs, &pso, &stage);
      pso_hr = rs_hr;
      if (SUCCEEDED(rs_hr) && pso != NULL)
         sig_hr = d12p_indir_signature(dev, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED, 36, &sig);
      if (SUCCEEDED(sig_hr))
         args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
   }

   printf(D12P_INDIR_TAG " a%u test=indir_indexed stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx inst_hr=0x%08lx ib_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx "
          "sig_hr=0x%08lx args_hr=0x%08lx stride=36 arg_bytes=20 offset=8 width=100 commands=3 "
          "row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)inst_hr, (unsigned long)ib_hr, (unsigned long)rs_hr, (unsigned long)pso_hr,
          (unsigned long)sig_hr, (unsigned long)args_hr, pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=draw_inst_vs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(inst_hr))
         snprintf(why, sizeof(why), "reason=instance hr=0x%08lx", (unsigned long)inst_hr);
      else if (FAILED(ib_hr))
         snprintf(why, sizeof(why), "reason=index hr=0x%08lx", (unsigned long)ib_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   }
   ok = (why[0] == '\0');
   if (!ok) {
      d12p_indir_skip("indir_indexed", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv[0] = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);
      vbv[1] = d12p_draw_vbv(inst, (UINT)sizeof(d12p_indir_offsets), 8);
      ibv.BufferLocation = ib->lpVtbl->GetGPUVirtualAddress(ib);
      ibv.SizeInBytes = (UINT)sizeof(d12p_indir_indices);
      ibv.Format = DXGI_FORMAT_R16_UINT;

      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, vbv, 2, &ibv);
      for (unsigned i = 0; i < 3; i++) {
         cl->lpVtbl->DrawIndexedInstanced(cl, args[i].IndexCountPerInstance, args[i].InstanceCount,
                                          args[i].StartIndexLocation, args[i].BaseVertexLocation,
                                          args[i].StartInstanceLocation);
      }
      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, vbv, 2, &ibv);
      cl->lpVtbl->ExecuteIndirect(cl, sig, 3, args_buf, 8, NULL, 0);
      ok = d12p_indir_pair_finish(idx, "indir_indexed", dev, &pass, pairs, 1, want, why, sizeof(why));
      d12p_test("indir_indexed", ok, ok ? "" : why);
   }

   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (ib != NULL)
      ib->lpVtbl->Release(ib);
   if (inst != NULL)
      inst->lpVtbl->Release(inst);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 1);
}

/* 计数缓冲的三种取值。MaxCommandCount 为 4，四次执行分别在四条命令里画 0、2 与 4 条：
 * 计数 0 的一次两遍都是清除色，计数 9 的一次截到上限 4。 */
static void
d12p_indir_count(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_DRAW_ARGUMENTS args[4] = {
      { 6, 1, 0, 0 }, { 6, 1, 6, 0 }, { 6, 1, 12, 0 }, { 12, 1, 18, 0 },
   };
   static const unsigned counts[3] = { 0, 2, 9 };
   static const int want[3] = { 0, 1, 1 };
   const struct d12p_pso_dxil *vs = d12p_draw_find("draw_inst_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_INDIR_PAIR pairs[3];
   D12P_DRAW_PASS pass;
   D3D12_VERTEX_BUFFER_VIEW vbv[2];
   ID3D12Resource *vb = NULL, *inst = NULL, *args_buf = NULL, *count_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[64], craw[12];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, inst_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT sig_hr = E_FAIL, args_hr = E_FAIL, count_hr = E_FAIL;
   int shaders_ok, ok = 1;

   memset(&pass, 0, sizeof(pass));
   d12p_indir_args_pack(raw, sizeof(raw), 0, args, 4, (unsigned)sizeof(args[0]), 16);
   memcpy(craw, counts, sizeof(craw));
   target_hr = d12p_indir_pairs_create(dev, 3, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
      if (SUCCEEDED(vb_hr))
         inst_hr = d12p_draw_upload(dev, d12p_indir_offsets, sizeof(d12p_indir_offsets), &inst);
   }
   if (SUCCEEDED(inst_hr)) {
      rs_hr = d12p_indir_gfx_pso(dev, vs, ps, &d12p_indir_layout, &rs, &pso, &stage);
      pso_hr = rs_hr;
      if (SUCCEEDED(rs_hr) && pso != NULL)
         sig_hr = d12p_indir_signature(dev, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, 16, &sig);
      if (SUCCEEDED(sig_hr)) {
         args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
         count_hr = d12p_draw_upload(dev, craw, sizeof(craw), &count_buf);
      }
   }

   printf(D12P_INDIR_TAG " a%u test=indir_count stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx inst_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx sig_hr=0x%08lx "
          "args_hr=0x%08lx count_hr=0x%08lx max=4 stride=16 counts=0,2,9 row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)inst_hr, (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr,
          (unsigned long)args_hr, (unsigned long)count_hr, pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=draw_inst_vs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(inst_hr))
         snprintf(why, sizeof(why), "reason=instance hr=0x%08lx", (unsigned long)inst_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
      else if (FAILED(count_hr))
         snprintf(why, sizeof(why), "reason=count hr=0x%08lx", (unsigned long)count_hr);
   }
   ok = (why[0] == '\0');
   if (!ok) {
      d12p_indir_skip("indir_count", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv[0] = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);
      vbv[1] = d12p_draw_vbv(inst, (UINT)sizeof(d12p_indir_offsets), 8);
      for (unsigned k = 0; k < 3; k++) {
         const unsigned draws = (counts[k] < 4u) ? counts[k] : 4u;

         d12p_indir_begin(cl, &pairs[k].ref, rs, pso, vbv, 2, NULL);
         for (unsigned i = 0; i < draws; i++) {
            cl->lpVtbl->DrawInstanced(cl, args[i].VertexCountPerInstance, args[i].InstanceCount,
                                      args[i].StartVertexLocation, args[i].StartInstanceLocation);
         }
         d12p_indir_begin(cl, &pairs[k].ind, rs, pso, vbv, 2, NULL);
         cl->lpVtbl->ExecuteIndirect(cl, sig, 4, args_buf, 0, count_buf, (UINT64)k * 4u);
      }
      ok = d12p_indir_pair_finish(idx, "indir_count", dev, &pass, pairs, 3, want, why, sizeof(why));
      d12p_test("indir_count", ok, ok ? "" : why);
   }

   if (count_buf != NULL)
      count_buf->lpVtbl->Release(count_buf);
   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (inst != NULL)
      inst->lpVtbl->Release(inst);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 3);
}

/* 参数由计算着色器写进 UAV：一个线程把四个根常量（顶点数、实例数、首顶点、首实例）
 * 写进参数缓冲的第 0 条命令，屏障 UNORDERED_ACCESS → INDIRECT_ARGUMENT 之后执行。
 * 参数画第三个四边形。 */
static void
d12p_indir_gpu(unsigned idx, ID3D12Device *dev)
{
   static const unsigned params[4] = { 6, 1, 12, 0 };
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_draw_find("draw_inst_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   const struct d12p_pso_dxil *cs = d12p_indir_find("indir_args_cs");
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_VERTEX_BUFFER_VIEW vbv[2];
   D3D12_ROOT_PARAMETER cs_params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12Resource *vb = NULL, *inst = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL, *cs_rs = NULL;
   ID3D12PipelineState *pso = NULL, *cs_pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, inst_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT sig_hr = E_FAIL, args_hr = E_FAIL, cs_rs_hr = E_FAIL, cs_pso_hr = E_FAIL;
   int shaders_ok, ok = 1;

   memset(&pass, 0, sizeof(pass));
   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps) && d12p_pso_container_ok(cs);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
      if (SUCCEEDED(vb_hr))
         inst_hr = d12p_draw_upload(dev, d12p_indir_offsets, sizeof(d12p_indir_offsets), &inst);
   }
   if (SUCCEEDED(inst_hr)) {
      rs_hr = d12p_indir_gfx_pso(dev, vs, ps, &d12p_indir_layout, &rs, &pso, &stage);
      pso_hr = rs_hr;
      if (SUCCEEDED(rs_hr) && pso != NULL)
         sig_hr = d12p_indir_signature(dev, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, 16, &sig);
   }
   if (SUCCEEDED(sig_hr)) {
      args_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, 16, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                   &args_buf);
      if (SUCCEEDED(args_hr) && args_buf != NULL) {
         d12p_pso_bind_desc(cs_params, 2u, 0, 1, 4u, &ver);
         cs_rs_hr = d12p_pso_open_rs(dev, &ver, &cs_rs, &stage);
         if (SUCCEEDED(cs_rs_hr) && cs_rs != NULL) {
            cs_pso_hr = d12p_pso_open_cs(dev, cs_rs, cs, &cs_pso);
            if (SUCCEEDED(cs_pso_hr) && cs_pso == NULL)
               cs_pso_hr = E_FAIL;
         } else if (SUCCEEDED(cs_rs_hr)) {
            cs_rs_hr = E_FAIL;
         }
      } else if (SUCCEEDED(args_hr)) {
         args_hr = E_FAIL;
      }
   }

   printf(D12P_INDIR_TAG " a%u test=indir_gpu stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx inst_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx sig_hr=0x%08lx "
          "args_hr=0x%08lx cs_rs_hr=0x%08lx cs_pso_hr=0x%08lx cs=indir_args_cs "
          "args=6,1,12,0 row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)inst_hr, (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr,
          (unsigned long)args_hr, (unsigned long)cs_rs_hr, (unsigned long)cs_pso_hr,
          pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why),
                  "reason=shader shader=draw_inst_vs,gfx_interp_ps,indir_args_cs container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(inst_hr))
         snprintf(why, sizeof(why), "reason=instance hr=0x%08lx", (unsigned long)inst_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
      else if (FAILED(cs_rs_hr))
         snprintf(why, sizeof(why), "reason=cs_rs stage=%s hr=0x%08lx", stage, (unsigned long)cs_rs_hr);
      else if (FAILED(cs_pso_hr))
         snprintf(why, sizeof(why), "reason=cs_pso hr=0x%08lx", (unsigned long)cs_pso_hr);
   }
   ok = (why[0] == '\0');
   if (!ok) {
      d12p_indir_skip("indir_gpu", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv[0] = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);
      vbv[1] = d12p_draw_vbv(inst, (UINT)sizeof(d12p_indir_offsets), 8);
      d12p_compute_transition(cl, args_buf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->SetComputeRootSignature(cl, cs_rs);
      cl->lpVtbl->SetPipelineState(cl, cs_pso);
      cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0, 4, params, 0);
      cl->lpVtbl->SetComputeRootUnorderedAccessView(cl, 1, args_buf->lpVtbl->GetGPUVirtualAddress(args_buf));
      cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      d12p_compute_transition(cl, args_buf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                              D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);

      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, vbv, 2, NULL);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 12, 0);
      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, vbv, 2, NULL);
      cl->lpVtbl->ExecuteIndirect(cl, sig, 1, args_buf, 0, NULL, 0);
      ok = d12p_indir_pair_finish(idx, "indir_gpu", dev, &pass, pairs, 1, want, why, sizeof(why));
      d12p_test("indir_gpu", ok, ok ? "" : why);
   }

   if (cs_pso != NULL)
      cs_pso->lpVtbl->Release(cs_pso);
   if (cs_rs != NULL)
      cs_rs->lpVtbl->Release(cs_rs);
   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (inst != NULL)
      inst->lpVtbl->Release(inst);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 1);
}

/* 读两个系统值的着色器：首顶点 5（取到左下四分之一的四边形），首实例 3（取到第四份
 * 偏移，向上平移 0.6）。顶点号与实例号都从 0 起，起始值只经取到的顶点与实例数据体现，
 * 两遍必须相同。 */
static void
d12p_indir_sysval(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_DRAW_ARGUMENTS arg = { 6, 1, 5, 3 };
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_indir_find("indir_sysval_vs");
   const struct d12p_pso_dxil *ps = d12p_indir_find("indir_sysval_ps");
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_VERTEX_BUFFER_VIEW vbv[2];
   ID3D12Resource *vb = NULL, *inst = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, inst_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT sig_hr = E_FAIL, args_hr = E_FAIL;
   int shaders_ok, ok = 1;

   memset(&pass, 0, sizeof(pass));
   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, d12p_indir_sysval_verts, sizeof(d12p_indir_sysval_verts), &vb);
      if (SUCCEEDED(vb_hr))
         inst_hr = d12p_draw_upload(dev, d12p_indir_offsets, sizeof(d12p_indir_offsets), &inst);
   }
   if (SUCCEEDED(inst_hr)) {
      rs_hr = d12p_indir_gfx_pso(dev, vs, ps, &d12p_indir_layout, &rs, &pso, &stage);
      pso_hr = rs_hr;
      if (SUCCEEDED(rs_hr) && pso != NULL)
         sig_hr = d12p_indir_signature(dev, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, 16, &sig);
      if (SUCCEEDED(sig_hr))
         args_hr = d12p_draw_upload(dev, &arg, sizeof(arg), &args_buf);
   }

   printf(D12P_INDIR_TAG " a%u test=indir_sysval stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx inst_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx sig_hr=0x%08lx args_hr=0x%08lx "
          "start_vertex=5 start_instance=3 stride=16 arg_bytes=16 row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)inst_hr, (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr,
          (unsigned long)args_hr, pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=indir_sysval_vs,indir_sysval_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(inst_hr))
         snprintf(why, sizeof(why), "reason=instance hr=0x%08lx", (unsigned long)inst_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   }
   ok = (why[0] == '\0');
   if (!ok) {
      d12p_indir_skip("indir_sysval", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv[0] = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_sysval_verts), 12);
      vbv[1] = d12p_draw_vbv(inst, (UINT)sizeof(d12p_indir_offsets), 8);
      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, vbv, 2, NULL);
      cl->lpVtbl->DrawInstanced(cl, arg.VertexCountPerInstance, arg.InstanceCount, arg.StartVertexLocation,
                                arg.StartInstanceLocation);
      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, vbv, 2, NULL);
      cl->lpVtbl->ExecuteIndirect(cl, sig, 1, args_buf, 0, NULL, 0);
      ok = d12p_indir_pair_finish(idx, "indir_sysval", dev, &pass, pairs, 1, want, why, sizeof(why));
      d12p_test("indir_sysval", ok, ok ? "" : why);
   }
   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (inst != NULL)
      inst->lpVtbl->Release(inst);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 1);
}
/* Bundle 里一次不带计数缓冲的绘制签名执行。Bundle 录三条 DRAW 命令（只改顶点数与首顶点，
 * 不绑逐实例数据），执行一次；参考一遍在父列表上直接画同样三条。Bundle 继承父列表的
 * 渲染目标与视口，自己设管线状态、拓扑、顶点缓冲与根签名。 */
static void
d12p_indir_bundle(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_DRAW_ARGUMENTS args[3] = {
      { 6, 1, 0, 0 },
      { 12, 1, 6, 0 },
      { 6, 1, 18, 0 },
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_VERTEX_BUFFER_VIEW vbv[1];
   ID3D12Resource *vb = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   ID3D12CommandAllocator *balloc = NULL;
   ID3D12GraphicsCommandList *blist = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[48];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT sig_hr = E_FAIL, args_hr = E_FAIL, balloc_hr = E_FAIL, blist_hr = E_FAIL, bclose_hr = E_FAIL;
   int shaders_ok, ok = 1, allow_skip = 1;

   memset(&pass, 0, sizeof(pass));
   d12p_indir_args_pack(raw, sizeof(raw), 0, args, 3, (unsigned)sizeof(args[0]), 16);
   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, d12p_indir_flat_verts, sizeof(d12p_indir_flat_verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      rs_hr = d12p_indir_gfx_pso(dev, vs, ps, &layout, &rs, &pso, &stage);
      pso_hr = rs_hr;
      if (SUCCEEDED(rs_hr) && pso != NULL)
         sig_hr = d12p_indir_signature(dev, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, 16, &sig);
      if (SUCCEEDED(sig_hr))
         args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
   }
   if (SUCCEEDED(args_hr)) {
      balloc_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_BUNDLE,
                                                      &IID_ID3D12CommandAllocator, (void **)&balloc);
      if (SUCCEEDED(balloc_hr) && balloc != NULL) {
         blist_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_BUNDLE, balloc, pso,
                                                   &IID_ID3D12GraphicsCommandList, (void **)&blist);
         if (SUCCEEDED(blist_hr) && blist != NULL) {
            vbv[0] = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_flat_verts), 20);
            blist->lpVtbl->SetGraphicsRootSignature(blist, rs);
            blist->lpVtbl->SetPipelineState(blist, pso);
            blist->lpVtbl->IASetPrimitiveTopology(blist, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            blist->lpVtbl->IASetVertexBuffers(blist, 0, 1, vbv);
            blist->lpVtbl->ExecuteIndirect(blist, sig, 3, args_buf, 0, NULL, 0);
            bclose_hr = blist->lpVtbl->Close(blist);
         } else if (SUCCEEDED(blist_hr)) {
            blist_hr = E_FAIL;
         }
      } else if (SUCCEEDED(balloc_hr)) {
         balloc_hr = E_FAIL;
      }
   }

   printf(D12P_INDIR_TAG " a%u test=indir_bundle stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx sig_hr=0x%08lx args_hr=0x%08lx "
          "bundle_alloc_hr=0x%08lx bundle_list_hr=0x%08lx bundle_close_hr=0x%08lx row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr, (unsigned long)args_hr,
          (unsigned long)balloc_hr, (unsigned long)blist_hr, (unsigned long)bclose_hr,
          pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=gfx_input_vs,gfx_color_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
      else if (FAILED(balloc_hr) || FAILED(blist_hr))
         snprintf(why, sizeof(why), "reason=bundle_create alloc_hr=0x%08lx list_hr=0x%08lx",
                  (unsigned long)balloc_hr, (unsigned long)blist_hr);
      else if (FAILED(bclose_hr)) {
         /* 录制被运行时校验拒绝：判 FAIL，不用 SKIP 掩盖 */
         allow_skip = 0;
         snprintf(why, sizeof(why), "reason=bundle_close hr=0x%08lx", (unsigned long)bclose_hr);
      }
   }
   ok = (why[0] == '\0');
   if (!ok) {
      if (allow_skip)
         d12p_indir_skip("indir_bundle", why);
      else
         d12p_test("indir_bundle", 0, why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv[0] = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_flat_verts), 20);
      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, vbv, 1, NULL);
      for (unsigned i = 0; i < 3; i++) {
         cl->lpVtbl->DrawInstanced(cl, args[i].VertexCountPerInstance, args[i].InstanceCount,
                                   args[i].StartVertexLocation, args[i].StartInstanceLocation);
      }
      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, vbv, 1, NULL);
      cl->lpVtbl->ExecuteBundle(cl, blist);
      ok = d12p_indir_pair_finish(idx, "indir_bundle", dev, &pass, pairs, 1, want, why, sizeof(why));
      d12p_test("indir_bundle", ok, ok ? "" : why);
   }

   if (blist != NULL)
      blist->lpVtbl->Release(blist);
   if (balloc != NULL)
      balloc->lpVtbl->Release(balloc);
   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 1);
}


/* 派发签名、步长 16、MaxCommandCount 为 2，参数缓冲正好 28 字节：第一条 12 字节，第二条
 * 从偏移 16 开始的 12 字节正好落在缓冲末尾。两条命令依次派发 1 组与 2 组，都写同一个
 * 输出的前 64 与 128 个元素；参考一遍直接派发两次，间接一遍一次执行。两块输出预先填
 * 0xCD，执行后逐字节比对（元素 64～127 只有第二条命令会写）。 */
static void
d12p_indir_dispatch_range(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_DISPATCH_ARGUMENTS args[2] = { { 1, 1, 1 }, { 2, 1, 1 } };
   const struct d12p_pso_dxil *cs = d12p_qry_find("qry_stats_cs");
   D12P_DRAW_PASS pass;
   D3D12_ROOT_PARAMETER cs_params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D12P_CMD_RUN run;
   ID3D12Resource *uav_ref = NULL, *uav_ind = NULL, *rb_ref = NULL, *rb_ind = NULL, *prefill = NULL;
   ID3D12Resource *args_buf = NULL;
   ID3D12RootSignature *cs_rs = NULL;
   ID3D12PipelineState *cs_pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   const unsigned bytes = 128u * 4u;
   unsigned char raw[28], fill[512];
   char why[192] = "";
   HRESULT pass_hr, rs_hr = E_FAIL, pso_hr = E_FAIL, sig_hr = E_FAIL;
   HRESULT args_hr = E_FAIL, uav_hr = E_FAIL, rb_hr = E_FAIL, prefill_hr = E_FAIL;
   HRESULT close_hr, read_hr = S_OK, removed;
   unsigned mismatch = 0, first = 0;
   int ok = 1;

   memset(&pass, 0, sizeof(pass));
   memset(fill, 0xCD, sizeof(fill));
   d12p_indir_args_pack(raw, sizeof(raw), 0, args, 2, (unsigned)sizeof(args[0]), 16);
   rs_hr = d12p_pso_container_ok(cs) ? S_OK : E_FAIL;
   pass_hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(rs_hr)) {
      d12p_pso_bind_desc(cs_params, 1u, 0, 0, 0u, &ver);
      rs_hr = d12p_pso_open_rs(dev, &ver, &cs_rs, &stage);
      if (SUCCEEDED(rs_hr) && cs_rs != NULL) {
         pso_hr = d12p_pso_open_cs(dev, cs_rs, cs, &cs_pso);
         if (SUCCEEDED(pso_hr) && cs_pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(pso_hr)) {
      sig_hr = d12p_indir_signature(dev, D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH, 16, &sig);
      if (SUCCEEDED(sig_hr))
         args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
   }
   if (SUCCEEDED(args_hr)) {
      uav_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                  &uav_ref);
      if (SUCCEEDED(uav_hr) && uav_ref != NULL) {
         const HRESULT hr2 = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, bytes,
                                                D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav_ind);

         if (FAILED(hr2) || uav_ind == NULL)
            uav_hr = FAILED(hr2) ? hr2 : E_FAIL;
      } else if (SUCCEEDED(uav_hr)) {
         uav_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(uav_hr)) {
      rb_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, bytes, D3D12_RESOURCE_FLAG_NONE, &rb_ref);
      if (SUCCEEDED(rb_hr) && rb_ref != NULL) {
         const HRESULT hr2 = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, bytes, D3D12_RESOURCE_FLAG_NONE,
                                                &rb_ind);

         if (FAILED(hr2) || rb_ind == NULL)
            rb_hr = FAILED(hr2) ? hr2 : E_FAIL;
      } else if (SUCCEEDED(rb_hr)) {
         rb_hr = E_FAIL;
      }
      if (SUCCEEDED(rb_hr))
         prefill_hr = d12p_draw_upload(dev, fill, bytes, &prefill);
   }

   printf(D12P_INDIR_TAG " a%u test=indir_dispatch_range stage=setup pass_hr=0x%08lx cs_container=%s "
          "cs_rs_hr=0x%08lx cs_pso_hr=0x%08lx sig_hr=0x%08lx args_hr=0x%08lx uav_hr=0x%08lx "
          "rb_hr=0x%08lx prefill_hr=0x%08lx max=2 stride=16 arg_bytes=12 width=28 bytes=%u\n",
          idx, (unsigned long)pass_hr, d12p_pso_container_ok(cs) ? "ok" : "missing",
          (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr, (unsigned long)args_hr,
          (unsigned long)uav_hr, (unsigned long)rb_hr, (unsigned long)prefill_hr, bytes);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (!d12p_pso_container_ok(cs))
      snprintf(why, sizeof(why), "reason=shader shader=qry_stats_cs container missing");
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=cs_pso hr=0x%08lx", (unsigned long)pso_hr);
   else if (FAILED(sig_hr))
      snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
   else if (FAILED(args_hr))
      snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   else if (FAILED(uav_hr))
      snprintf(why, sizeof(why), "reason=uav hr=0x%08lx", (unsigned long)uav_hr);
   else if (FAILED(rb_hr))
      snprintf(why, sizeof(why), "reason=readback hr=0x%08lx", (unsigned long)rb_hr);
   else if (FAILED(prefill_hr))
      snprintf(why, sizeof(why), "reason=prefill hr=0x%08lx", (unsigned long)prefill_hr);
   ok = (why[0] == '\0');
   if (!ok) {
      d12p_indir_skip("indir_dispatch_range", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, uav_ref, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      d12p_compute_transition(cl, uav_ind, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, uav_ref, 0, prefill, 0, bytes);
      cl->lpVtbl->CopyBufferRegion(cl, uav_ind, 0, prefill, 0, bytes);
      d12p_compute_transition(cl, uav_ref, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      d12p_compute_transition(cl, uav_ind, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->SetComputeRootSignature(cl, cs_rs);
      cl->lpVtbl->SetPipelineState(cl, cs_pso);

      cl->lpVtbl->SetComputeRootUnorderedAccessView(cl, 0, uav_ref->lpVtbl->GetGPUVirtualAddress(uav_ref));
      for (unsigned i = 0; i < 2; i++)
         cl->lpVtbl->Dispatch(cl, args[i].ThreadGroupCountX, args[i].ThreadGroupCountY,
                              args[i].ThreadGroupCountZ);

      cl->lpVtbl->SetComputeRootUnorderedAccessView(cl, 0, uav_ind->lpVtbl->GetGPUVirtualAddress(uav_ind));
      cl->lpVtbl->ExecuteIndirect(cl, sig, 2, args_buf, 0, NULL, 0);

      d12p_compute_transition(cl, uav_ref, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);
      d12p_compute_transition(cl, uav_ind, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb_ref, 0, uav_ref, 0, bytes);
      cl->lpVtbl->CopyBufferRegion(cl, rb_ind, 0, uav_ind, 0, bytes);

      close_hr = cl->lpVtbl->Close(cl);
      memset(&run, 0, sizeof(run));
      run.wait = WAIT_FAILED;
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         D3D12_RANGE all;
         void *pr = NULL, *pi = NULL;

         all.Begin = 0;
         all.End = (SIZE_T)bytes;
         read_hr = rb_ref->lpVtbl->Map(rb_ref, 0, &all, &pr);
         if (FAILED(read_hr) || pr == NULL)
            read_hr = FAILED(read_hr) ? read_hr : E_FAIL;
         else {
            const HRESULT hr2 = rb_ind->lpVtbl->Map(rb_ind, 0, &all, &pi);

            if (FAILED(hr2) || pi == NULL) {
               read_hr = FAILED(hr2) ? hr2 : E_FAIL;
            } else {
               for (unsigned i = 0; i < bytes / 4u; i++) {
                  if (((const unsigned *)pr)[i] != ((const unsigned *)pi)[i]) {
                     if (mismatch == 0)
                        first = i;
                     mismatch++;
                  }
               }
               rb_ind->lpVtbl->Unmap(rb_ind, 0, NULL);
            }
            rb_ref->lpVtbl->Unmap(rb_ref, 0, NULL);
         }
      }
      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      printf(D12P_INDIR_TAG " a%u test=indir_dispatch_range stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu read_hr=0x%08lx judged=%u mismatch=%u first=%u removed=0x%08lx\n",
             idx, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
             (unsigned long)read_hr, bytes / 4u, mismatch, first, (unsigned long)removed);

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
         snprintf(why, sizeof(why), "first=%u mismatch=%u (direct and indirect differ)", first, mismatch);
      } else if (removed != S_OK) {
         ok = 0;
         snprintf(why, sizeof(why), "device removed=0x%08lx", (unsigned long)removed);
      }
      d12p_test("indir_dispatch_range", ok, ok ? "" : why);
   }

   if (prefill != NULL)
      prefill->lpVtbl->Release(prefill);
   if (rb_ind != NULL)
      rb_ind->lpVtbl->Release(rb_ind);
   if (rb_ref != NULL)
      rb_ref->lpVtbl->Release(rb_ref);
   if (uav_ind != NULL)
      uav_ind->lpVtbl->Release(uav_ind);
   if (uav_ref != NULL)
      uav_ref->lpVtbl->Release(uav_ref);
   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (cs_pso != NULL)
      cs_pso->lpVtbl->Release(cs_pso);
   if (cs_rs != NULL)
      cs_rs->lpVtbl->Release(cs_rs);
   d12p_draw_pass_destroy(&pass);
}

/* -indir 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_indir_tests[] = {
   { "indir_draw", d12p_indir_draw, NULL },
   { "indir_indexed", d12p_indir_indexed, NULL },
   { "indir_count", d12p_indir_count, NULL },
   { "indir_gpu", d12p_indir_gpu, NULL },
   { "indir_sysval", d12p_indir_sysval, NULL },
   { "indir_bundle", d12p_indir_bundle, NULL },
   { "indir_dispatch_range", d12p_indir_dispatch_range, NULL },
};
static const D12P_GROUP d12p_indir_group = {
   d12p_indir_tests, (unsigned)(sizeof(d12p_indir_tests) / sizeof(d12p_indir_tests[0])), NULL,
};

#endif

/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_pred.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -pred 组（模块文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_indir.h 之后包含一次，不单独编译。用那里的判定
 * （d12p_test）、渲染目标与命令列表（d12p_draw_target_create、d12p_draw_pass_create、
 * d12p_draw_target_destroy、d12p_draw_depth_create、d12p_draw_depth_read）、顶点缓冲的上传
 * 与视图（d12p_draw_upload、d12p_draw_vbv、d12p_indir_verts、d12p_indir_offsets、
 * d12p_indir_layout）、管线状态（d12p_draw_pso_create）、视口与裁剪框（d12p_draw_viewport、
 * d12p_draw_scissor）、根签名与计算管线（d12p_gfx_fill_ia_rs、d12p_pso_open_rs、
 * d12p_pso_bind_desc、d12p_pso_open_cs、d12p_compute_uav）、容器核对
 * （d12p_pso_container_ok）、整资源转换（d12p_compute_transition）、执行等待
 * （d12p_cmd_execute_wait、d12p_cmd_stage_why）、缓冲与队列（d12p_buffer_create、
 * d12p_queue_create）、命令签名（d12p_indir_signature），以及着色器查表（d12p_gfx_find、
 * d12p_draw_find、d12p_qry_find）。子测试由图形组共用的运行器 d12p_gfx_run_group 运行，
 * 设备建在 11_0 上，整组 SKIP 的规则与 -draw 相同。
 *
 * 每一项先把目的填成已知图样，再录同样的命令：一遍不设谓词（参考），其余各遍在
 * SetPredication 之后录（被预测）。判据是"跳过即读回与图样相同、执行即与无谓词时结果
 * 相同"：谓词解析出的 32 位值为 0 时被预测的命令不执行，读回与图样逐像素（逐双字）
 * 相同；不为 0 时执行，与无谓词的一遍逐字相同。另核无谓词的一遍确实与图样不同，否则
 * 这一项的期望无从体现。四份目的的下标固定：图样、无谓词、谓词槽 A、谓词槽 B。
 *
 * 谓词的取值：
 *   EQUAL_ZERO      值 0            跳过
 *   EQUAL_ZERO      值 1            执行
 *   EQUAL_ZERO      值 0x100000000  执行（64 位里有一个非零位）
 *   NOT_EQUAL_ZERO  值 0            执行
 *   NOT_EQUAL_ZERO  值 1            跳过
 *   NOT_EQUAL_ZERO  值 0x100000000  跳过
 * 值由 CPU 写进上传堆的 16 字节缓冲（pred_draw、pred_dispatch、pred_indirect、pred_copy、
 * pred_clear、pred_resolve、pred_bundle），或由 GPU 写进默认堆的缓冲（pred_snap 用
 * CopyBufferRegion 改写、pred_uav 用计算着色器、pred_occ 用查询解析、pred_so 用查询与
 * 计算着色器）。PREDICATION 与 INDIRECT_ARGUMENT 同值（0x200），上传堆的 GENERIC_READ
 * 已含这一位，因此 CPU 写的谓词不再转换；GPU 写的都按 COPY_DEST 或 UNORDERED_ACCESS →
 * PREDICATION 转换，转换之后再设谓词。
 *
 * 子测试：
 *   pred_draw      DRAW 一条、六种"值×操作"组合各画一次，期望按上面的 executes 列。
 *   pred_dispatch  Dispatch 一组 qry_stats_cs（64 个线程各写 i + 1），值 0 跳过、值 1 执行。
 *   pred_indirect  绘制签名与派发签名各一次 ExecuteIndirect，值 0 跳过、值 1 执行。
 *   pred_copy      CopyBufferRegion（64 字节）、CopyTextureRegion（整子资源）、CopyResource
 *                  三种拷贝，值 0 跳过、值 1 执行。
 *   pred_clear     ClearRenderTargetView 整张与带矩形、ClearDepthStencilView、
 *                  ClearUnorderedAccessViewUint 与 …Float，值 0 跳过、值 1 执行。
 *   pred_resolve   4 采样到单采样的 ResolveSubresource，值 0 跳过、值 1 执行。
 *   pred_snap      每种操作一遍：缓冲填执行值、设谓词后画一次（执行），谓词仍开着用
 *                  CopyBufferRegion 把它置为跳过值再画一次（仍执行，快照保留旧值），
 *                  清谓词后重设到已改写的缓冲画一次（跳过）。NOT_EQUAL_ZERO 的执行值
 *                  为 0、EQUAL_ZERO 为 1，跳过值各为另一个。
 *   pred_occ       二值遮挡查询 → ResolveQueryData → 屏障 COPY_DEST → PREDICATION →
 *                  SetPredication(EQUAL_ZERO)：被全遮挡时跳过、可见时执行。
 *   pred_uav       计算着色器 pred_value_cs 把谓词写进 UAV → 屏障 UNORDERED_ACCESS →
 *                  PREDICATION → SetPredication(NOT_EQUAL_ZERO)：值 0 执行、值 1 跳过。
 *   pred_so        流输出统计查询 → 解析 → pred_so_cs 比较写入数与所需数写 64 位布尔（另与
 *                  应用维护的 BufferFilledSize 交叉核对）→ SetPredication(NOT_EQUAL_ZERO)：
 *                  溢出时跳过、不溢出时执行。SO_STATISTICS 查询堆、流输出根签名或流输出
 *                  图形管线状态建不出时打 SKIP 并写 reason=so_statistics_heap 与失败对象、hr。
 *   pred_bundle    谓词设成"跳过"时执行一次含一条绘制的 Bundle（绘制被跳过），
 *                  SetPredication(NULL) 之后执行同一 Bundle（绘制执行）。
 *   pred_query     遮挡查询包住被跳过的绘制，ResolveQueryData 照常写出 0（目的预填 0xCD）。
 *   pred_lists     计算列表上的派发按谓词跳过一次；复制列表上的 CopyBufferRegion 三段
 *                  都执行。核心运行时在复制列表上不接受 SetPredication（关闭列表回
 *                  0x80004005 并移除设备，电脑上 WARP 实测），因此复制列表一项不设谓词，
 *                  谓词下的 CopyBufferRegion 由 pred_copy（直接列表）覆盖。
 *
 * 全部离屏，不建窗口、不在屏幕上绘制。
 */
#ifndef D12PROBE_PRED_H
#define D12PROBE_PRED_H

#include "d3d12probe_pred_dxil.h"

/* 明细行的前缀 */
#define D12P_PRED_TAG "D12P-PRED"

/* 四份目的的下标：图样、无谓词、谓词槽 A、谓词槽 B */
#define D12P_PRED_PAT 0u
#define D12P_PRED_REF 1u
#define D12P_PRED_A 2u
#define D12P_PRED_B 3u
#define D12P_PRED_Q 4u

/* 图样就是 -draw 的不透明黑清除色；清除用的第二种颜色是 (64, 0, 128, 255)。 */
static const float d12p_pred_second_color[4] = { 0.25f, 0.0f, 0.5f, 1.0f };
/* 缓冲的图样与清成值（逐双字比较） */
static const UINT d12p_pred_pattern_dword = 0xcdcdcdcdu;
static const UINT d12p_pred_clear_dword = 0xa5a5a5a5u;
/* pred_so 的图元：点列表的 4 个点，每点 8 字节（TEXCOORD 的 float2） */
#define D12P_PRED_SO_POINTS 4u
#define D12P_PRED_SO_VERTEX_BYTES 8u
#define D12P_PRED_SO_NEEDED (D12P_PRED_SO_POINTS * D12P_PRED_SO_VERTEX_BYTES)

/* 本组自带的两份计算着色器（由 -Set pred 生成） */
static const struct d12p_pso_dxil *
d12p_pred_find(const char *name)
{
   for (unsigned i = 0; i < d12p_pred_dxil_count; i++) {
      if (strcmp(d12p_pred_dxil_table[i].name, name) == 0)
         return &d12p_pred_dxil_table[i];
   }
   return NULL;
}

/* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP 并写失败的一步与 hr，与 -indir 相同。 */
static void
d12p_pred_skip(const char *test, const char *why)
{
   if (g_warp)
      d12p_test(test, 0, why);
   else
      printf("TEST %-12s SKIP %s\n", test, why);
}

/* ---- 谓词缓冲 ---------------------------------------------------------------- */

/* 一个 CPU 写好的 64 位谓词值，上传堆的 16 字节缓冲。按两个双字写，不依赖 64 位存法。 */
static HRESULT
d12p_pred_value_create(ID3D12Device *dev, UINT64 value, ID3D12Resource **out)
{
   unsigned char raw[16];

   memset(raw, 0, sizeof(raw));
   ((UINT *)raw)[0] = (UINT)(value & 0xffffffffull);
   ((UINT *)raw)[1] = (UINT)(value >> 32);
   return d12p_draw_upload(dev, raw, sizeof(raw), out);
}

/* 上传堆上一份按双字 pattern 填满 bytes 的缓冲。 */
static HRESULT
d12p_pred_pattern_upload(ID3D12Device *dev, UINT64 bytes, UINT pattern, ID3D12Resource **out)
{
   unsigned char raw[512];
   unsigned i;

   memset(raw, 0, sizeof(raw));
   for (i = 0; i < (unsigned)(bytes / 4u) && i < sizeof(raw) / 4u; i++)
      ((UINT *)raw)[i] = pattern;
   return d12p_draw_upload(dev, raw, bytes, out);
}

/* ---- 渲染目标 ----------------------------------------------------------------- */

/* 建 n 张渲染目标与各自的回读缓冲。失败时把失败的一张、一步与 hr 写进 why 并返回 0。 */
static int
d12p_pred_targets(ID3D12Device *dev, unsigned n, D12P_DRAW_TARGET *t, char *why, size_t whysz)
{
   const char *stage = "";

   for (unsigned i = 0; i < n; i++) {
      const HRESULT hr = d12p_draw_target_create(dev, &t[i], &stage);

      if (FAILED(hr) || t[i].tex == NULL) {
         snprintf(why, whysz, "reason=target index=%u stage=%s hr=0x%08lx", i, stage,
                  (unsigned long)hr);
         return 0;
      }
   }
   return 1;
}

static void
d12p_pred_targets_destroy(D12P_DRAW_TARGET *t, unsigned n)
{
   for (unsigned i = 0; i < n; i++)
      d12p_draw_target_destroy(&t[i]);
}

/* 一张目的的开始：从 COMMON 转到 RENDER_TARGET、绑 RTV（不绑深度）、整张清成 color、
 * 整张视口与裁剪框。 */
static void
d12p_pred_target_begin(ID3D12GraphicsCommandList *cl, const D12P_DRAW_TARGET *t, const float color[4])
{
   d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &t->rtv, FALSE, NULL);
   cl->lpVtbl->ClearRenderTargetView(cl, t->rtv, color, 0, NULL);
   d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
   d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
}

/* 把一张目的纹理从 before 状态拷进它的回读缓冲。 */
static void
d12p_pred_copy_target(ID3D12GraphicsCommandList *cl, const D12P_DRAW_TARGET *t, D3D12_RESOURCE_STATES before)
{
   D3D12_TEXTURE_COPY_LOCATION dst, src;

   d12p_compute_transition(cl, t->tex, before, D3D12_RESOURCE_STATE_COPY_SOURCE);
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

/* 映射两张回读缓冲，逐像素逐字节比对。judged 是判过的像素数，mismatch 是不符的像素数。 */
static HRESULT
d12p_pred_compare(const D12P_DRAW_TARGET *a, const D12P_DRAW_TARGET *b, unsigned *judged,
                  unsigned *mismatch)
{
   D3D12_RANGE all;
   void *pa = NULL, *pb = NULL;
   HRESULT hr, hr2;

   *judged = 0;
   *mismatch = 0;
   all.Begin = 0;
   all.End = (SIZE_T)a->total;
   hr = a->rb->lpVtbl->Map(a->rb, 0, &all, &pa);
   if (FAILED(hr) || pa == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   all.End = (SIZE_T)b->total;
   hr2 = b->rb->lpVtbl->Map(b->rb, 0, &all, &pb);
   if (FAILED(hr2) || pb == NULL) {
      a->rb->lpVtbl->Unmap(a->rb, 0, NULL);
      return FAILED(hr2) ? hr2 : E_FAIL;
   }
   for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
      for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
         const unsigned char *p = (const unsigned char *)pa + (SIZE_T)a->fp.Offset +
                                  (SIZE_T)y * a->fp.Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;
         const unsigned char *q = (const unsigned char *)pb + (SIZE_T)b->fp.Offset +
                                  (SIZE_T)y * b->fp.Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;

         (*judged)++;
         for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
            if (p[c] != q[c]) {
               (*mismatch)++;
               break;
            }
         }
      }
   }
   b->rb->lpVtbl->Unmap(b->rb, 0, NULL);
   a->rb->lpVtbl->Unmap(a->rb, 0, NULL);
   return S_OK;
}

/* ---- 执行与判定 --------------------------------------------------------------- */

/* 一次关闭、执行加等待的结果 */
typedef struct D12P_PRED_RUN {
   HRESULT close_hr;
   HRESULT removed;
   D12P_CMD_RUN cmd;
} D12P_PRED_RUN;

static void
d12p_pred_exec(ID3D12Device *dev, D12P_DRAW_PASS *pass, D12P_PRED_RUN *r)
{
   memset(r, 0, sizeof(*r));
   r->close_hr = pass->list->lpVtbl->Close(pass->list);
   r->cmd.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, pass->queue, pass->list, &r->cmd);
   r->removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
}

/* 关闭、执行、等待与设备状态都正常时返回 1；否则把原因写进 why。 */
static int
d12p_pred_run_ok(const D12P_PRED_RUN *r, char *why, size_t whysz)
{
   if (FAILED(r->close_hr)) {
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)r->close_hr);
      return 0;
   }
   if (r->cmd.wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "run", &r->cmd);
      return 0;
   }
   if (r->removed != S_OK) {
      snprintf(why, whysz, "device removed=0x%08lx", (unsigned long)r->removed);
      return 0;
   }
   return 1;
}

/* 一组四份目的的三处比对：参考须与图样不同，槽 A、槽 B 按 exec_a、exec_b 各与参考或
 * 图样相同。what 是这一组的名字（buffer、texture_copy 等）。why 只在为空时写第一处不符。 */
static int
d12p_pred_verdict(const char *what, int exec_a, int exec_b, UINT64 ref_pat, UINT64 a_pat,
                  UINT64 a_ref, UINT64 b_pat, UINT64 b_ref, char *why, size_t whysz)
{
   if (ref_pat == 0) {
      if (why[0] == '\0')
         snprintf(why, whysz, "%s: ref matches the pattern (the reference did nothing)", what);
      return 0;
   }
   if (exec_a ? a_ref != 0 : a_pat != 0) {
      if (why[0] == '\0')
         snprintf(why, whysz, "%s: slot a %s (%llu units)", what,
                  exec_a ? "executes but differs from the reference" : "skips but differs from the pattern",
                  (unsigned long long)(exec_a ? a_ref : a_pat));
      return 0;
   }
   if (exec_b ? b_ref != 0 : b_pat != 0) {
      if (why[0] == '\0')
         snprintf(why, whysz, "%s: slot b %s (%llu units)", what,
                  exec_b ? "executes but differs from the reference" : "skips but differs from the pattern",
                  (unsigned long long)(exec_b ? b_ref : b_pat));
      return 0;
   }
   return 1;
}

/* ---- 缓冲组 ------------------------------------------------------------------- */

/* 四份缓冲（图样、无谓词、谓词槽 A、谓词槽 B）、各自的回读缓冲，以及一份上传堆的图样。 */
typedef struct D12P_PRED_BUF {
   ID3D12Resource *b[D12P_PRED_Q];
   ID3D12Resource *rb[D12P_PRED_Q];
   ID3D12Resource *prefill; /* 上传堆上的图样 */
   UINT64 bytes;
} D12P_PRED_BUF;

/* 建缓冲组。n 份默认堆缓冲（flags 决定能否作 UAV）、n 份回读缓冲与一份按双字 pattern
 * 填满的上传图样。失败时写原因并返回 0。 */
static int
d12p_pred_buf_create(ID3D12Device *dev, unsigned n, UINT64 bytes, UINT pattern,
                     D3D12_RESOURCE_FLAGS flags, D12P_PRED_BUF *s, char *why, size_t whysz)
{
   unsigned i;

   memset(s, 0, sizeof(*s));
   s->bytes = bytes;
   for (i = 0; i < n; i++) {
      const HRESULT hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, bytes, flags, &s->b[i]);

      if (FAILED(hr) || s->b[i] == NULL) {
         snprintf(why, whysz, "reason=buffer index=%u hr=0x%08lx", i, (unsigned long)hr);
         return 0;
      }
      {
         const HRESULT hr2 = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, bytes,
                                                D3D12_RESOURCE_FLAG_NONE, &s->rb[i]);

         if (FAILED(hr2) || s->rb[i] == NULL) {
            snprintf(why, whysz, "reason=readback index=%u hr=0x%08lx", i, (unsigned long)hr2);
            return 0;
         }
      }
   }
   {
      const HRESULT hr = d12p_pred_pattern_upload(dev, bytes, pattern, &s->prefill);

      if (FAILED(hr) || s->prefill == NULL) {
         snprintf(why, whysz, "reason=prefill hr=0x%08lx", (unsigned long)hr);
         return 0;
      }
   }
   return 1;
}

/* 从图样上传缓冲预填一份目的：COMMON 转到 COPY_DEST 再拷 bytes 字节。 */
static void
d12p_pred_buf_prefill(ID3D12GraphicsCommandList *cl, ID3D12Resource *dst, ID3D12Resource *prefill,
                      UINT64 bytes)
{
   d12p_compute_transition(cl, dst, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
   cl->lpVtbl->CopyBufferRegion(cl, dst, 0, prefill, 0, bytes);
}

/* 把一份缓冲从 before 状态拷进它的回读缓冲。 */
static void
d12p_pred_buf_readback(ID3D12GraphicsCommandList *cl, ID3D12Resource *src, ID3D12Resource *rb,
                       D3D12_RESOURCE_STATES before, UINT64 bytes)
{
   d12p_compute_transition(cl, src, before, D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, rb, 0, src, 0, bytes);
}

static void
d12p_pred_buf_destroy(D12P_PRED_BUF *s, unsigned n)
{
   for (unsigned i = 0; i < n; i++) {
      if (s->rb[i] != NULL)
         s->rb[i]->lpVtbl->Release(s->rb[i]);
      if (s->b[i] != NULL)
         s->b[i]->lpVtbl->Release(s->b[i]);
   }
   if (s->prefill != NULL)
      s->prefill->lpVtbl->Release(s->prefill);
   memset(s, 0, sizeof(*s));
}

/* 两张回读缓冲逐双字比对。mismatch 是不符的双字数。 */
static HRESULT
d12p_pred_buf_compare(ID3D12Resource *a, ID3D12Resource *b, UINT64 bytes, UINT64 *mismatch)
{
   D3D12_RANGE all;
   void *pa = NULL, *pb = NULL;
   HRESULT hr, hr2;

   *mismatch = 0;
   all.Begin = 0;
   all.End = (SIZE_T)bytes;
   hr = a->lpVtbl->Map(a, 0, &all, &pa);
   if (FAILED(hr) || pa == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr2 = b->lpVtbl->Map(b, 0, &all, &pb);
   if (FAILED(hr2) || pb == NULL) {
      a->lpVtbl->Unmap(a, 0, NULL);
      return FAILED(hr2) ? hr2 : E_FAIL;
   }
   for (UINT64 i = 0; i * 4u < bytes; i++)
      if (((const UINT *)pa)[i] != ((const UINT *)pb)[i])
         (*mismatch)++;
   b->lpVtbl->Unmap(b, 0, NULL);
   a->lpVtbl->Unmap(a, 0, NULL);
   return S_OK;
}

/* 缓冲组的三处比对，返回各处的双字分歧数。映射失败时把 hr 写进 err。 */
static HRESULT
d12p_pred_buf_counts(const D12P_PRED_BUF *s, UINT64 *ref_pat, UINT64 *a_pat, UINT64 *a_ref,
                     UINT64 *b_pat, UINT64 *b_ref)
{
   HRESULT hr;

   hr = d12p_pred_buf_compare(s->rb[D12P_PRED_PAT], s->rb[D12P_PRED_REF], s->bytes, ref_pat);
   if (FAILED(hr))
      return hr;
   hr = d12p_pred_buf_compare(s->rb[D12P_PRED_PAT], s->rb[D12P_PRED_A], s->bytes, a_pat);
   if (FAILED(hr))
      return hr;
   hr = d12p_pred_buf_compare(s->rb[D12P_PRED_REF], s->rb[D12P_PRED_A], s->bytes, a_ref);
   if (FAILED(hr))
      return hr;
   hr = d12p_pred_buf_compare(s->rb[D12P_PRED_PAT], s->rb[D12P_PRED_B], s->bytes, b_pat);
   if (FAILED(hr))
      return hr;
   return d12p_pred_buf_compare(s->rb[D12P_PRED_REF], s->rb[D12P_PRED_B], s->bytes, b_ref);
}

/* ---- 图形绘制的共用对象 -------------------------------------------------------- */

/* 一份图形管线状态与几何：draw_inst_vs 读 POSITION 与逐实例 OFFSET，gfx_interp_ps 写常量
 * 颜色 (255, 0, 128, 255)，覆盖左下四分之一。 */
typedef struct D12P_PRED_DRAW {
   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso;
   ID3D12Resource *vb;
   ID3D12Resource *inst;
   D3D12_VERTEX_BUFFER_VIEW vbv[2];
} D12P_PRED_DRAW;

static HRESULT
d12p_pred_draw_create(ID3D12Device *dev, D12P_PRED_DRAW *d, const char **stage)
{
   const struct d12p_pso_dxil *vs = d12p_draw_find("draw_inst_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   HRESULT hr;

   memset(d, 0, sizeof(*d));
   *stage = "container";
   if (!d12p_pso_container_ok(vs) || !d12p_pso_container_ok(ps))
      return E_FAIL;
   *stage = "vb";
   hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &d->vb);
   if (FAILED(hr) || d->vb == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "instance";
   hr = d12p_draw_upload(dev, d12p_indir_offsets, sizeof(d12p_indir_offsets), &d->inst);
   if (FAILED(hr) || d->inst == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "rs";
   d12p_gfx_fill_ia_rs(&ver);
   hr = d12p_pso_open_rs(dev, &ver, &d->rs, stage);
   if (FAILED(hr) || d->rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "pso";
   hr = d12p_draw_pso_create(dev, d->rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                             D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &d12p_indir_layout, NULL,
                             NULL, DXGI_FORMAT_UNKNOWN, &d->pso);
   if (FAILED(hr) || d->pso == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   d->vbv[0] = d12p_draw_vbv(d->vb, (UINT)sizeof(d12p_indir_verts), 12);
   d->vbv[1] = d12p_draw_vbv(d->inst, (UINT)sizeof(d12p_indir_offsets), 8);
   return S_OK;
}

static void
d12p_pred_draw_destroy(D12P_PRED_DRAW *d)
{
   if (d->pso != NULL)
      d->pso->lpVtbl->Release(d->pso);
   if (d->rs != NULL)
      d->rs->lpVtbl->Release(d->rs);
   if (d->inst != NULL)
      d->inst->lpVtbl->Release(d->inst);
   if (d->vb != NULL)
      d->vb->lpVtbl->Release(d->vb);
   memset(d, 0, sizeof(*d));
}

/* 设根签名、管线状态、三角列表拓扑与两块顶点缓冲。 */
static void
d12p_pred_draw_begin(ID3D12GraphicsCommandList *cl, const D12P_PRED_DRAW *d)
{
   cl->lpVtbl->SetGraphicsRootSignature(cl, d->rs);
   cl->lpVtbl->SetPipelineState(cl, d->pso);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->IASetVertexBuffers(cl, 0, 2, d->vbv);
}

/* 一次绘制：一个四边形，一个实例。 */
static void
d12p_pred_draw_once(ID3D12GraphicsCommandList *cl)
{
   cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
}

/* ---- pred_draw --------------------------------------------------------------- */

/* 六种"值×操作"组合各画一次。期望：值 0 配
 * EQUAL_ZERO、值 1 与 0x100000000 配 NOT_EQUAL_ZERO 的两种跳过，其余四种执行。 */
static void
d12p_pred_draw(unsigned idx, ID3D12Device *dev)
{
   static const UINT64 values[6] = { 0ull, 1ull, 0x100000000ull, 0ull, 1ull, 0x100000000ull };
   static const D3D12_PREDICATION_OP ops[6] = {
      D3D12_PREDICATION_OP_EQUAL_ZERO, D3D12_PREDICATION_OP_EQUAL_ZERO,
      D3D12_PREDICATION_OP_EQUAL_ZERO, D3D12_PREDICATION_OP_NOT_EQUAL_ZERO,
      D3D12_PREDICATION_OP_NOT_EQUAL_ZERO, D3D12_PREDICATION_OP_NOT_EQUAL_ZERO,
   };
   static const int executes[6] = { 0, 1, 1, 1, 0, 0 };
   D12P_DRAW_TARGET t[6][3];
   D12P_PRED_DRAW d;
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   ID3D12Resource *pred[6];
   HRESULT pred_hr[6];
   const char *stage = "";
   char why[192] = "";
   HRESULT pass_hr, draw_hr = E_FAIL;
   int ok = 1;
   unsigned k;

   memset(t, 0, sizeof(t));
   memset(pred, 0, sizeof(pred));
   memset(&d, 0, sizeof(d));
   memset(&pass, 0, sizeof(pass));
   for (k = 0; k < 6; k++)
      pred_hr[k] = E_FAIL;
   pass_hr = d12p_draw_pass_create(dev, &pass);
   d12p_pred_targets(dev, 18, &t[0][0], why, sizeof(why));
   draw_hr = d12p_pred_draw_create(dev, &d, &stage);
   if (SUCCEEDED(draw_hr))
      for (k = 0; k < 6; k++)
         pred_hr[k] = d12p_pred_value_create(dev, values[k], &pred[k]);

   printf(D12P_PRED_TAG " a%u test=pred_draw stage=setup pass_hr=0x%08lx draw_hr=0x%08lx "
          "cases=6 targets=18 stride=16\n", idx, (unsigned long)pass_hr, (unsigned long)draw_hr);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (why[0] != '\0')
      ; /* 目标建不齐时 why 已写好 */
   else if (FAILED(draw_hr))
      snprintf(why, sizeof(why), "reason=draw stage=%s hr=0x%08lx", stage, (unsigned long)draw_hr);
   for (k = 0; k < 6 && why[0] == '\0'; k++)
      if (FAILED(pred_hr[k]) || pred[k] == NULL)
         snprintf(why, sizeof(why), "reason=predicate_buffer case=%u hr=0x%08lx",
                  k, (unsigned long)pred_hr[k]);
   ok = (why[0] == '\0');
   if (!ok) {
      d12p_pred_skip("pred_draw", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;
      unsigned judged = 0, m = 0;
      UINT64 first_bad = 6;

      for (k = 0; k < 6; k++) {
         d12p_pred_target_begin(cl, &t[k][D12P_PRED_PAT], d12p_draw_clear_color);
         d12p_pred_target_begin(cl, &t[k][D12P_PRED_REF], d12p_draw_clear_color);
         d12p_pred_draw_begin(cl, &d);
         d12p_pred_draw_once(cl);

         d12p_pred_target_begin(cl, &t[k][2], d12p_draw_clear_color);
         cl->lpVtbl->SetPredication(cl, pred[k], 0, ops[k]);
         d12p_pred_draw_begin(cl, &d);
         d12p_pred_draw_once(cl);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      }
      for (k = 0; k < 6; k++) {
         d12p_pred_copy_target(cl, &t[k][0], D3D12_RESOURCE_STATE_RENDER_TARGET);
         d12p_pred_copy_target(cl, &t[k][1], D3D12_RESOURCE_STATE_RENDER_TARGET);
         d12p_pred_copy_target(cl, &t[k][2], D3D12_RESOURCE_STATE_RENDER_TARGET);
      }
      d12p_pred_exec(dev, &pass, &run);
      if (d12p_pred_run_ok(&run, why, sizeof(why)) == 0)
         ok = 0;
      for (k = 0; k < 6 && ok; k++) {
         const D12P_DRAW_TARGET *pat = &t[k][0], *ref = &t[k][1], *got = &t[k][2];

         if (FAILED(d12p_pred_compare(pat, ref, &judged, &m)) || m == 0) {
            first_bad = k;
            break;
         }
         if (executes[k])
            d12p_pred_compare(ref, got, &judged, &m);
         else
            d12p_pred_compare(pat, got, &judged, &m);
         if (m != 0)
            first_bad = k;
      }
      if (ok && first_bad < 6) {
         ok = 0;
         snprintf(why, sizeof(why), "case=%llu op=%d value=0x%llx executes=%d does not match",
                  (unsigned long long)first_bad, (int)ops[first_bad],
                  (unsigned long long)values[first_bad], executes[first_bad]);
      }
      printf(D12P_PRED_TAG " a%u test=pred_draw stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu judged=%u cases=6 first_bad=%d removed=0x%08lx\n",
             idx, (unsigned long)run.close_hr, (unsigned long)run.cmd.fence_hr,
             (unsigned long)run.cmd.wait, judged, first_bad < 6 ? (int)first_bad : -1,
             (unsigned long)run.removed);
      d12p_test("pred_draw", ok, ok ? "" : why);
   }

   for (k = 0; k < 6; k++)
      if (pred[k] != NULL)
         pred[k]->lpVtbl->Release(pred[k]);
   d12p_pred_draw_destroy(&d);
   d12p_draw_pass_destroy(&pass);
   d12p_pred_targets_destroy(&t[0][0], 18);
}

/* 一组四份目的的三处比对，返回各处的像素分歧数。 */
static HRESULT
d12p_pred_rt_counts(const D12P_DRAW_TARGET t[D12P_PRED_Q], unsigned *ref_pat, unsigned *a_pat,
                    unsigned *a_ref, unsigned *b_pat, unsigned *b_ref, unsigned *judged)
{
   HRESULT hr;

   hr = d12p_pred_compare(&t[D12P_PRED_PAT], &t[D12P_PRED_REF], judged, ref_pat);
   if (FAILED(hr))
      return hr;
   hr = d12p_pred_compare(&t[D12P_PRED_PAT], &t[D12P_PRED_A], judged, a_pat);
   if (FAILED(hr))
      return hr;
   hr = d12p_pred_compare(&t[D12P_PRED_REF], &t[D12P_PRED_A], judged, a_ref);
   if (FAILED(hr))
      return hr;
   hr = d12p_pred_compare(&t[D12P_PRED_PAT], &t[D12P_PRED_B], judged, b_pat);
   if (FAILED(hr))
      return hr;
   return d12p_pred_compare(&t[D12P_PRED_REF], &t[D12P_PRED_B], judged, b_ref);
}

/* ---- pred_dispatch ----------------------------------------------------------- */

/* 计算派发：一组 qry_stats_cs（64 个线程，第 i 个写 i + 1）。值 0 跳过、值 1 执行。 */
static void
d12p_pred_dispatch(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *cs = d12p_qry_find("qry_stats_cs");
   D12P_PRED_BUF buf;
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   D3D12_ROOT_PARAMETER params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Resource *pred[2];
   HRESULT pred_hr[2];
   const char *r_stage = "";
   char why[192] = "";
   HRESULT pass_hr, rs_hr = E_FAIL, pso_hr = E_FAIL;
   UINT64 ref_pat = 0, a_pat = 0, a_ref = 0, b_pat = 0, b_ref = 0;
   int ok = 1, built = 1;
   unsigned k;

   memset(&buf, 0, sizeof(buf));
   memset(&pass, 0, sizeof(pass));
   memset(pred, 0, sizeof(pred));
   pred_hr[0] = E_FAIL;
   pred_hr[1] = E_FAIL;
   pass_hr = d12p_draw_pass_create(dev, &pass);
   if (d12p_pso_container_ok(cs)) {
      d12p_pso_bind_desc(params, 1u, 0, 0, 0u, &ver);
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &r_stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_pso_open_cs(dev, rs, cs, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(pso_hr))
      for (k = 0; k < 2; k++)
         pred_hr[k] = d12p_pred_value_create(dev, k == 0 ? 0ull : 1ull, &pred[k]);
   if (SUCCEEDED(pso_hr) && pred[0] != NULL && pred[1] != NULL)
      built = d12p_pred_buf_create(dev, D12P_PRED_Q, 256, d12p_pred_pattern_dword,
                                  D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                   &buf, why, sizeof(why));

   printf(D12P_PRED_TAG " a%u test=pred_dispatch stage=setup pass_hr=0x%08lx cs=%s rs_hr=0x%08lx "
          "pso_hr=0x%08lx pred0_hr=0x%08lx pred1_hr=0x%08lx bytes=256\n", idx,
          (unsigned long)pass_hr, d12p_pso_container_ok(cs) ? "ok" : "missing",
          (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)pred_hr[0],
          (unsigned long)pred_hr[1]);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (!d12p_pso_container_ok(cs))
      snprintf(why, sizeof(why), "reason=shader shader=qry_stats_cs container missing");
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", r_stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=cs_pso hr=0x%08lx", (unsigned long)pso_hr);
   else if (FAILED(pred_hr[0]) || pred[0] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_buffer case=0 hr=0x%08lx",
               (unsigned long)pred_hr[0]);
   else if (FAILED(pred_hr[1]) || pred[1] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_buffer case=1 hr=0x%08lx",
               (unsigned long)pred_hr[1]);
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_dispatch", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_buf_prefill(cl, buf.b[k], buf.prefill, buf.bytes);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetComputeRootUnorderedAccessView(
         cl, 0, buf.b[D12P_PRED_REF]->lpVtbl->GetGPUVirtualAddress(buf.b[D12P_PRED_REF]));
      cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      for (k = 0; k < 2; k++) {
         const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;

         d12p_compute_transition(cl, buf.b[slot], D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         cl->lpVtbl->SetPredication(cl, pred[k], 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         cl->lpVtbl->SetComputeRootUnorderedAccessView(
            cl, 0, buf.b[slot]->lpVtbl->GetGPUVirtualAddress(buf.b[slot]));
         cl->lpVtbl->Dispatch(cl, 1, 1, 1);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      }
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_buf_readback(cl, buf.b[k], buf.rb[k],
                                k < 2 ? D3D12_RESOURCE_STATE_COPY_DEST
                                      : D3D12_RESOURCE_STATE_UNORDERED_ACCESS, buf.bytes);
      d12p_pred_exec(dev, &pass, &run);
      ok = d12p_pred_run_ok(&run, why, sizeof(why));
      if (ok) {
         HRESULT hr = d12p_pred_buf_counts(&buf, &ref_pat, &a_pat, &a_ref, &b_pat, &b_ref);

         if (FAILED(hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "cmp_hr=0x%08lx", (unsigned long)hr);
         } else {
            ok = d12p_pred_verdict("buffer", 0, 1, ref_pat, a_pat, a_ref, b_pat, b_ref, why,
                                   sizeof(why));
         }
      }
      printf(D12P_PRED_TAG " a%u test=pred_dispatch stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu bytes=256 ref_pat=%llu a_pat=%llu a_ref=%llu b_pat=%llu b_ref=%llu "
             "removed=0x%08lx\n", idx, (unsigned long)run.close_hr, (unsigned long)run.cmd.fence_hr,
             (unsigned long)run.cmd.wait, (unsigned long long)ref_pat, (unsigned long long)a_pat,
             (unsigned long long)a_ref, (unsigned long long)b_pat, (unsigned long long)b_ref,
             (unsigned long)run.removed);
      d12p_test("pred_dispatch", ok, ok ? "" : why);
   }

   for (k = 0; k < 2; k++)
      if (pred[k] != NULL)
         pred[k]->lpVtbl->Release(pred[k]);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_pred_buf_destroy(&buf, D12P_PRED_Q);
   d12p_draw_pass_destroy(&pass);
}

/* ---- pred_indirect ------------------------------------------------------------ */

/* 间接执行的两种签名：一条 DRAW 与一条 DISPATCH 各执行一次。值 0 跳过、值 1 执行。 */
static void
d12p_pred_indirect(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_DRAW_ARGUMENTS draw_arg = { 6, 1, 0, 0 };
   static const D3D12_DISPATCH_ARGUMENTS disp_arg = { 1, 1, 1 };
   const struct d12p_pso_dxil *cs = d12p_qry_find("qry_stats_cs");
   D12P_DRAW_TARGET t[D12P_PRED_Q];
   D12P_PRED_BUF buf;
   D12P_PRED_DRAW d;
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   D3D12_ROOT_PARAMETER params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12CommandSignature *dsig = NULL, *csig = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Resource *draw_args = NULL, *disp_args = NULL, *pred[2];
   HRESULT pred_hr[2];
   const char *d_stage = "", *r_stage = "";
   char why[192] = "";
   HRESULT pass_hr, draw_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT dsig_hr = E_FAIL, csig_hr = E_FAIL, dargs_hr = E_FAIL, dargs2_hr = E_FAIL;
   unsigned rp = 0, ap = 0, ar = 0, bp = 0, br = 0, judged = 0;
   UINT64 f_rp = 0, f_ap = 0, f_ar = 0, f_bp = 0, f_br = 0;
   int ok = 1, built = 1;
   unsigned k;

   memset(t, 0, sizeof(t));
   memset(&buf, 0, sizeof(buf));
   memset(&pass, 0, sizeof(pass));
   memset(&d, 0, sizeof(d));
   memset(pred, 0, sizeof(pred));
   pred_hr[0] = E_FAIL;
   pred_hr[1] = E_FAIL;
   pass_hr = d12p_draw_pass_create(dev, &pass);
   draw_hr = d12p_pred_draw_create(dev, &d, &d_stage);
   if (d12p_pso_container_ok(cs)) {
      d12p_pso_bind_desc(params, 1u, 0, 0, 0u, &ver);
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &r_stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_pso_open_cs(dev, rs, cs, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(pso_hr)) {
      dsig_hr = d12p_indir_signature(dev, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, 16, &dsig);
      csig_hr = d12p_indir_signature(dev, D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH, 16, &csig);
      dargs_hr = d12p_draw_upload(dev, &draw_arg, sizeof(draw_arg), &draw_args);
      dargs2_hr = d12p_draw_upload(dev, &disp_arg, sizeof(disp_arg), &disp_args);
      for (k = 0; k < 2; k++)
         pred_hr[k] = d12p_pred_value_create(dev, k == 0 ? 0ull : 1ull, &pred[k]);
   }
   if (SUCCEEDED(draw_hr) && SUCCEEDED(pso_hr) && pred[0] != NULL && pred[1] != NULL)
      built = d12p_pred_targets(dev, D12P_PRED_Q, t, why, sizeof(why)) &&
              d12p_pred_buf_create(dev, D12P_PRED_Q, 256, d12p_pred_pattern_dword,
                                  D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                   &buf, why, sizeof(why));

   printf(D12P_PRED_TAG " a%u test=pred_indirect stage=setup pass_hr=0x%08lx draw_hr=0x%08lx cs=%s "
          "rs_hr=0x%08lx pso_hr=0x%08lx draw_sig_hr=0x%08lx dispatch_sig_hr=0x%08lx "
          "draw_args_hr=0x%08lx dispatch_args_hr=0x%08lx stride=16\n",
          idx, (unsigned long)pass_hr, (unsigned long)draw_hr,
          d12p_pso_container_ok(cs) ? "ok" : "missing", (unsigned long)rs_hr,
          (unsigned long)pso_hr, (unsigned long)dsig_hr, (unsigned long)csig_hr,
          (unsigned long)dargs_hr, (unsigned long)dargs2_hr);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(draw_hr))
      snprintf(why, sizeof(why), "reason=draw stage=%s hr=0x%08lx", d_stage, (unsigned long)draw_hr);
   else if (!d12p_pso_container_ok(cs))
      snprintf(why, sizeof(why), "reason=shader shader=qry_stats_cs container missing");
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", r_stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=cs_pso hr=0x%08lx", (unsigned long)pso_hr);
   else if (FAILED(dsig_hr))
      snprintf(why, sizeof(why), "reason=draw_signature hr=0x%08lx", (unsigned long)dsig_hr);
   else if (FAILED(csig_hr))
      snprintf(why, sizeof(why), "reason=dispatch_signature hr=0x%08lx", (unsigned long)csig_hr);
   else if (FAILED(dargs_hr) || FAILED(dargs2_hr))
      snprintf(why, sizeof(why), "reason=args hr=0x%08lx/0x%08lx", (unsigned long)dargs_hr,
               (unsigned long)dargs2_hr);
   else if (FAILED(pred_hr[0]) || pred[0] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_buffer case=0 hr=0x%08lx",
               (unsigned long)pred_hr[0]);
   else if (FAILED(pred_hr[1]) || pred[1] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_buffer case=1 hr=0x%08lx",
               (unsigned long)pred_hr[1]);
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_indirect", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_pred_target_begin(cl, &t[D12P_PRED_PAT], d12p_draw_clear_color);
      d12p_pred_target_begin(cl, &t[D12P_PRED_REF], d12p_draw_clear_color);
      d12p_pred_draw_begin(cl, &d);
      cl->lpVtbl->ExecuteIndirect(cl, dsig, 1, draw_args, 0, NULL, 0);
      for (k = 0; k < 2; k++) {
         const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;

         d12p_pred_target_begin(cl, &t[slot], d12p_draw_clear_color);
         cl->lpVtbl->SetPredication(cl, pred[k], 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         d12p_pred_draw_begin(cl, &d);
         cl->lpVtbl->ExecuteIndirect(cl, dsig, 1, draw_args, 0, NULL, 0);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      }
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_buf_prefill(cl, buf.b[k], buf.prefill, buf.bytes);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetComputeRootUnorderedAccessView(
         cl, 0, buf.b[D12P_PRED_REF]->lpVtbl->GetGPUVirtualAddress(buf.b[D12P_PRED_REF]));
      cl->lpVtbl->ExecuteIndirect(cl, csig, 1, disp_args, 0, NULL, 0);
      for (k = 0; k < 2; k++) {
         const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;

         d12p_compute_transition(cl, buf.b[slot], D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         cl->lpVtbl->SetPredication(cl, pred[k], 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         cl->lpVtbl->SetComputeRootUnorderedAccessView(
            cl, 0, buf.b[slot]->lpVtbl->GetGPUVirtualAddress(buf.b[slot]));
         cl->lpVtbl->ExecuteIndirect(cl, csig, 1, disp_args, 0, NULL, 0);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      }
      for (k = 0; k < D12P_PRED_Q; k++) {
         d12p_pred_copy_target(cl, &t[k], D3D12_RESOURCE_STATE_RENDER_TARGET);
         d12p_pred_buf_readback(cl, buf.b[k], buf.rb[k],
                                k < 2 ? D3D12_RESOURCE_STATE_COPY_DEST
                                      : D3D12_RESOURCE_STATE_UNORDERED_ACCESS, buf.bytes);
      }
      d12p_pred_exec(dev, &pass, &run);
      ok = d12p_pred_run_ok(&run, why, sizeof(why));
      if (ok) {
         HRESULT hr = d12p_pred_rt_counts(t, &rp, &ap, &ar, &bp, &br, &judged);

         if (FAILED(hr))
            ok = 0;
         else
            ok = d12p_pred_verdict("draw_indirect", 0, 1, rp, ap, ar, bp, br, why, sizeof(why));
         if (ok) {
            hr = d12p_pred_buf_counts(&buf, &f_rp, &f_ap, &f_ar, &f_bp, &f_br);
            if (FAILED(hr))
               ok = 0;
            else
               ok = d12p_pred_verdict("dispatch_indirect", 0, 1, f_rp, f_ap, f_ar, f_bp, f_br, why,
                                      sizeof(why));
         }
      }
      printf(D12P_PRED_TAG " a%u test=pred_indirect stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu draw_ref_pat=%u draw_a_pat=%u draw_a_ref=%u draw_b_pat=%u draw_b_ref=%u "
             "disp_ref_pat=%llu disp_a_pat=%llu disp_a_ref=%llu disp_b_pat=%llu disp_b_ref=%llu "
             "removed=0x%08lx\n", idx, (unsigned long)run.close_hr, (unsigned long)run.cmd.fence_hr,
             (unsigned long)run.cmd.wait, rp, ap, ar, bp, br, (unsigned long long)f_rp,
             (unsigned long long)f_ap, (unsigned long long)f_ar, (unsigned long long)f_bp,
             (unsigned long long)f_br, (unsigned long)run.removed);
      d12p_test("pred_indirect", ok, ok ? "" : why);
   }

   for (k = 0; k < 2; k++)
      if (pred[k] != NULL)
         pred[k]->lpVtbl->Release(pred[k]);
   if (disp_args != NULL)
      disp_args->lpVtbl->Release(disp_args);
   if (draw_args != NULL)
      draw_args->lpVtbl->Release(draw_args);
   if (csig != NULL)
      csig->lpVtbl->Release(csig);
   if (dsig != NULL)
      dsig->lpVtbl->Release(dsig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_pred_buf_destroy(&buf, D12P_PRED_Q);
   d12p_pred_draw_destroy(&d);
   d12p_draw_pass_destroy(&pass);
   d12p_pred_targets_destroy(t, D12P_PRED_Q);
}

/* ---- pred_copy ---------------------------------------------------------------- */

/* 三种拷贝各一次：CopyBufferRegion（64 字节）、CopyTextureRegion（整子资源）与
 * CopyResource。值 0 跳过、值 1 执行。 */
static void
d12p_pred_copy(unsigned idx, ID3D12Device *dev)
{
   static const UINT copy_src_dword = 0xa5a5a5a5u;
   D12P_DRAW_TARGET src, tcr[D12P_PRED_Q], tres[D12P_PRED_Q];
   D12P_PRED_BUF buf;
   D12P_PRED_DRAW d;
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   ID3D12Resource *copy_src = NULL, *pred[2];
   const char *d_stage = "";
   char why[192] = "";
   HRESULT pass_hr, draw_hr = E_FAIL, pred_hr[2] = { E_FAIL, E_FAIL }, copy_src_hr = E_FAIL;
   unsigned rp[3] = { 0, 0, 0 }, ap[3] = { 0, 0, 0 }, ar[3] = { 0, 0, 0 }, bp[3] = { 0, 0, 0 };
   unsigned br[3] = { 0, 0, 0 }, judged = 0;
   UINT64 f_rp = 0, f_ap = 0, f_ar = 0, f_bp = 0, f_br = 0;
   int ok = 1, built = 1, src_ok = 0;
   unsigned k, g;

   memset(&src, 0, sizeof(src));
   memset(tcr, 0, sizeof(tcr));
   memset(tres, 0, sizeof(tres));
   memset(&buf, 0, sizeof(buf));
   memset(&pass, 0, sizeof(pass));
   memset(&d, 0, sizeof(d));
   memset(pred, 0, sizeof(pred));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   draw_hr = d12p_pred_draw_create(dev, &d, &d_stage);
   for (k = 0; k < 2; k++)
      pred_hr[k] = d12p_pred_value_create(dev, k == 0 ? 0ull : 1ull, &pred[k]);
   if (SUCCEEDED(draw_hr))
      src_ok = d12p_pred_targets(dev, 1, &src, why, sizeof(why));
   if (src_ok)
      d12p_pred_targets(dev, D12P_PRED_Q, tcr, why, sizeof(why));
   if (src_ok && why[0] == '\0')
      d12p_pred_targets(dev, D12P_PRED_Q, tres, why, sizeof(why));
   if (src_ok && why[0] == '\0')
      built = d12p_pred_buf_create(dev, D12P_PRED_Q, 64, d12p_pred_pattern_dword,
                                   D3D12_RESOURCE_FLAG_NONE, &buf, why, sizeof(why));
   if (built && why[0] == '\0')
      copy_src_hr = d12p_pred_pattern_upload(dev, 64, copy_src_dword, &copy_src);
   if (built && why[0] == '\0' && (FAILED(copy_src_hr) || copy_src == NULL))
      snprintf(why, sizeof(why), "reason=copy_src hr=0x%08lx", (unsigned long)copy_src_hr);

   printf(D12P_PRED_TAG " a%u test=pred_copy stage=setup pass_hr=0x%08lx draw_hr=0x%08lx "
          "src_ok=%d targets=9 buffer_bytes=64 texture_bytes=%llu\n", idx,
          (unsigned long)pass_hr, (unsigned long)draw_hr, src_ok,
          (unsigned long long)src.total);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(draw_hr))
      snprintf(why, sizeof(why), "reason=draw stage=%s hr=0x%08lx", d_stage, (unsigned long)draw_hr);
   else if (FAILED(pred_hr[0]) || FAILED(pred_hr[1]))
      snprintf(why, sizeof(why), "reason=predicate hr=0x%08lx/0x%08lx", (unsigned long)pred_hr[0],
               (unsigned long)pred_hr[1]);
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_copy", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      /* 源纹理：黑底加一个四边形；之后作两份纹理拷贝的源 */
      d12p_pred_target_begin(cl, &src, d12p_draw_clear_color);
      d12p_pred_draw_begin(cl, &d);
      d12p_pred_draw_once(cl);
      d12p_compute_transition(cl, src.tex, D3D12_RESOURCE_STATE_RENDER_TARGET,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);

      /* CopyBufferRegion */
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_buf_prefill(cl, buf.b[k], buf.prefill, buf.bytes);
      cl->lpVtbl->CopyBufferRegion(cl, buf.b[D12P_PRED_REF], 0, copy_src, 0, buf.bytes);
      for (k = 0; k < 2; k++) {
         const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;

         cl->lpVtbl->SetPredication(cl, pred[k], 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         cl->lpVtbl->CopyBufferRegion(cl, buf.b[slot], 0, copy_src, 0, buf.bytes);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      }
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_buf_readback(cl, buf.b[k], buf.rb[k], D3D12_RESOURCE_STATE_COPY_DEST, buf.bytes);

      /* CopyTextureRegion 与 CopyResource：各四张目的，先清成第二种颜色再转到拷贝目的 */
      for (k = 0; k < D12P_PRED_Q; k++) {
         d12p_pred_target_begin(cl, &tcr[k], d12p_pred_second_color);
         d12p_compute_transition(cl, tcr[k].tex, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                 D3D12_RESOURCE_STATE_COPY_DEST);
         d12p_pred_target_begin(cl, &tres[k], d12p_pred_second_color);
         d12p_compute_transition(cl, tres[k].tex, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                 D3D12_RESOURCE_STATE_COPY_DEST);
      }
      for (g = 0; g < 2; g++) {
         D12P_DRAW_TARGET *dst = g == 0 ? tcr : tres;

         for (k = 0; k < D12P_PRED_Q; k++) {
            const unsigned slot = k;

            if (slot == D12P_PRED_PAT)
               continue; /* 图样一份不拷，留作"跳过"的对照 */
            if (slot == D12P_PRED_A || slot == D12P_PRED_B)
               cl->lpVtbl->SetPredication(cl, pred[slot - D12P_PRED_A], 0,
                                          D3D12_PREDICATION_OP_EQUAL_ZERO);
            if (g == 0) {
               D3D12_TEXTURE_COPY_LOCATION dloc, sloc;

               memset(&dloc, 0, sizeof(dloc));
               dloc.pResource = dst[slot].tex;
               dloc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
               dloc.SubresourceIndex = 0;
               memset(&sloc, 0, sizeof(sloc));
               sloc.pResource = src.tex;
               sloc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
               sloc.SubresourceIndex = 0;
               cl->lpVtbl->CopyTextureRegion(cl, &dloc, 0, 0, 0, &sloc, NULL);
            } else {
               cl->lpVtbl->CopyResource(cl, dst[slot].tex, src.tex);
            }
            if (slot == D12P_PRED_A || slot == D12P_PRED_B)
               cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         }
         for (k = 0; k < D12P_PRED_Q; k++)
            d12p_pred_copy_target(cl, &dst[k], D3D12_RESOURCE_STATE_COPY_DEST);
      }
      d12p_pred_exec(dev, &pass, &run);
      ok = d12p_pred_run_ok(&run, why, sizeof(why));
      if (ok) {
         HRESULT hr = d12p_pred_buf_counts(&buf, &f_rp, &f_ap, &f_ar, &f_bp, &f_br);

         if (FAILED(hr))
            ok = 0;
         else
            ok = d12p_pred_verdict("buffer_copy", 0, 1, f_rp, f_ap, f_ar, f_bp, f_br, why,
                                   sizeof(why));
         for (g = 0; g < 2 && ok; g++) {
            hr = d12p_pred_rt_counts(g == 0 ? tcr : tres, &rp[g], &ap[g], &ar[g], &bp[g], &br[g],
                                     &judged);
            if (FAILED(hr))
               ok = 0;
            else
               ok = d12p_pred_verdict(g == 0 ? "texture_copy" : "resource_copy", 0, 1, rp[g], ap[g],
                                      ar[g], bp[g], br[g], why, sizeof(why));
         }
      }
      printf(D12P_PRED_TAG " a%u test=pred_copy stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu buffer=%llu/%llu/%llu/%llu/%llu tex_copy=%u/%u/%u/%u/%u "
             "tex_res=%u/%u/%u/%u/%u removed=0x%08lx\n", idx, (unsigned long)run.close_hr,
             (unsigned long)run.cmd.fence_hr, (unsigned long)run.cmd.wait,
             (unsigned long long)f_rp, (unsigned long long)f_ap, (unsigned long long)f_ar,
             (unsigned long long)f_bp, (unsigned long long)f_br, rp[0], ap[0], ar[0], bp[0], br[0],
             rp[1], ap[1], ar[1], bp[1], br[1], (unsigned long)run.removed);
      d12p_test("pred_copy", ok, ok ? "" : why);
   }

   for (k = 0; k < 2; k++)
      if (pred[k] != NULL)
         pred[k]->lpVtbl->Release(pred[k]);
   if (copy_src != NULL)
      copy_src->lpVtbl->Release(copy_src);
   d12p_pred_buf_destroy(&buf, D12P_PRED_Q);
   d12p_pred_draw_destroy(&d);
   d12p_draw_pass_destroy(&pass);
   d12p_pred_targets_destroy(tres, D12P_PRED_Q);
   d12p_pred_targets_destroy(tcr, D12P_PRED_Q);
   d12p_pred_targets_destroy(&src, 1);
}

/* ---- pred_resolve ------------------------------------------------------------ */

/* 4 采样到单采样的 ResolveSubresource。源整张清成第二种颜色，解析结果整张都是它。
 * 值 0 跳过、值 1 执行。 */
static void
d12p_pred_resolve(unsigned idx, ID3D12Device *dev)
{
   D12P_DRAW_TARGET t[D12P_PRED_Q];
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   D3D12_RESOURCE_DESC desc;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv_ms;
   ID3D12Resource *ms = NULL, *pred[2];
   ID3D12DescriptorHeap *rtv_heap = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT pass_hr, ms_hr = E_FAIL, heap_hr = E_FAIL, pred_hr[2] = { E_FAIL, E_FAIL };
   unsigned rp = 0, ap = 0, ar = 0, bp = 0, br = 0, judged = 0;
   int ok = 1, built = 1;
   unsigned k;

   memset(t, 0, sizeof(t));
   memset(&pass, 0, sizeof(pass));
   memset(pred, 0, sizeof(pred));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE, 1,
                         1, DXGI_FORMAT_R8G8B8A8_UNORM, 4, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
   ms_hr = d12p_tex_committed(dev, &desc, &ms);
   if (SUCCEEDED(ms_hr) && ms != NULL) {
      heap_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1,
                                   D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &rtv_heap);
      if (SUCCEEDED(heap_hr) && rtv_heap != NULL) {
         const UINT inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev,
                                                                         D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

         rtv_ms = d12p_tex_desc_slot(rtv_heap, 0, inc);
         dev->lpVtbl->CreateRenderTargetView(dev, ms, NULL, rtv_ms);
      } else if (SUCCEEDED(heap_hr)) {
         heap_hr = E_FAIL;
      }
   } else if (SUCCEEDED(ms_hr)) {
      ms_hr = E_FAIL;
   }
   for (k = 0; k < 2; k++)
      pred_hr[k] = d12p_pred_value_create(dev, k == 0 ? 0ull : 1ull, &pred[k]);
   if (SUCCEEDED(ms_hr) && SUCCEEDED(heap_hr) && pred[0] != NULL && pred[1] != NULL)
      built = d12p_pred_targets(dev, D12P_PRED_Q, t, why, sizeof(why));

   printf(D12P_PRED_TAG " a%u test=pred_resolve stage=setup pass_hr=0x%08lx ms_hr=0x%08lx "
          "rtv_heap_hr=0x%08lx samples=4 format=R8G8B8A8_UNORM targets=4\n", idx,
          (unsigned long)pass_hr, (unsigned long)ms_hr, (unsigned long)heap_hr);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(ms_hr))
      snprintf(why, sizeof(why), "reason=ms_texture stage=%s hr=0x%08lx", stage,
               (unsigned long)ms_hr);
   else if (FAILED(heap_hr))
      snprintf(why, sizeof(why), "reason=rtv_heap hr=0x%08lx", (unsigned long)heap_hr);
   else if (pred_hr[0] != S_OK || pred[0] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_buffer case=0 hr=0x%08lx",
               (unsigned long)pred_hr[0]);
   else if (pred_hr[1] != S_OK || pred[1] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_buffer case=1 hr=0x%08lx",
               (unsigned long)pred_hr[1]);
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_resolve", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;
      const DXGI_FORMAT fmt = DXGI_FORMAT_R8G8B8A8_UNORM;

      /* 源：整张清成第二种颜色，所有采样都是它 */
      d12p_compute_transition(cl, ms, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv_ms, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, rtv_ms, d12p_pred_second_color, 0, NULL);
      d12p_compute_transition(cl, ms, D3D12_RESOURCE_STATE_RENDER_TARGET,
                              D3D12_RESOURCE_STATE_RESOLVE_SOURCE);

      for (k = 0; k < D12P_PRED_Q; k++) {
         d12p_pred_target_begin(cl, &t[k], d12p_draw_clear_color);
         d12p_compute_transition(cl, t[k].tex, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                 D3D12_RESOURCE_STATE_RESOLVE_DEST);
      }
      cl->lpVtbl->ResolveSubresource(cl, t[D12P_PRED_REF].tex, 0, ms, 0, fmt);
      for (k = 0; k < 2; k++) {
         const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;

         cl->lpVtbl->SetPredication(cl, pred[k], 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         cl->lpVtbl->ResolveSubresource(cl, t[slot].tex, 0, ms, 0, fmt);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      }
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_copy_target(cl, &t[k], D3D12_RESOURCE_STATE_RESOLVE_DEST);
      d12p_pred_exec(dev, &pass, &run);
      ok = d12p_pred_run_ok(&run, why, sizeof(why));
      if (ok) {
         HRESULT hr = d12p_pred_rt_counts(t, &rp, &ap, &ar, &bp, &br, &judged);

         if (FAILED(hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "cmp_hr=0x%08lx", (unsigned long)hr);
         } else {
            ok = d12p_pred_verdict("resolve", 0, 1, rp, ap, ar, bp, br, why, sizeof(why));
         }
      }
      printf(D12P_PRED_TAG " a%u test=pred_resolve stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu judged=%u ref_pat=%u a_pat=%u a_ref=%u b_pat=%u b_ref=%u removed=0x%08lx\n",
             idx, (unsigned long)run.close_hr, (unsigned long)run.cmd.fence_hr,
             (unsigned long)run.cmd.wait, judged, rp, ap, ar, bp, br, (unsigned long)run.removed);
      d12p_test("pred_resolve", ok, ok ? "" : why);
   }

   for (k = 0; k < 2; k++)
      if (pred[k] != NULL)
         pred[k]->lpVtbl->Release(pred[k]);
   if (rtv_heap != NULL)
      rtv_heap->lpVtbl->Release(rtv_heap);
   if (ms != NULL)
      ms->lpVtbl->Release(ms);
   d12p_draw_pass_destroy(&pass);
   d12p_pred_targets_destroy(t, D12P_PRED_Q);
}

/* ---- pred_clear --------------------------------------------------------------- */

/* 五种清除各一次：ClearRenderTargetView 整张与带矩形、ClearDepthStencilView、
 * ClearUnorderedAccessViewUint 与 …Float。RTV 与 UAV 清成第二种颜色（UAV 的双字是
 * 0xa5a5a5a5 与 1.0f），深度清成 0.25；值 0 跳过、值 1 执行。 */
static void
d12p_pred_clear(unsigned idx, ID3D12Device *dev)
{
   static const UINT uav_want[4] = { 0xa5a5a5a5u, 0u, 0u, 0u };
   static const FLOAT fp_want[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
   static float depth_values[D12P_PRED_Q][D12P_DRAW_SIZE * D12P_DRAW_SIZE];
   D12P_DRAW_TARGET rtw[D12P_PRED_Q], rtr[D12P_PRED_Q];
   D12P_DRAW_DEPTH dp[D12P_PRED_Q];
   D12P_PRED_BUF uav_u, uav_f;
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   D3D12_RECT rect;
   D3D12_CPU_DESCRIPTOR_HANDLE cpu_slot[8];
   D3D12_GPU_DESCRIPTOR_HANDLE gpu_base;
   ID3D12DescriptorHeap *vis_heap = NULL, *cpu_heap = NULL;
   ID3D12Resource *prefill_u = NULL, *pred[2];
   const char *stage = "";
   char why[192] = "";
   HRESULT pass_hr, prefill_hr = E_FAIL, vis_hr = E_FAIL, cpu_hr = E_FAIL;
   HRESULT pred_hr[2] = { E_FAIL, E_FAIL };
   unsigned rt_counts[2][5] = { { 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0 } };
   UINT64 uav_u_counts[5] = { 0, 0, 0, 0, 0 }, uav_f_counts[5] = { 0, 0, 0, 0, 0 };
   unsigned depth_counts[5] = { 0, 0, 0, 0, 0 };
   unsigned depth_judged = 0, rtv_judged[2] = { 0, 0 }, increment = 0;
   unsigned judged = 0;
   int ok = 1, built = 1;
   unsigned k, g;

   memset(rtw, 0, sizeof(rtw));
   memset(rtr, 0, sizeof(rtr));
   memset(dp, 0, sizeof(dp));
   memset(&uav_u, 0, sizeof(uav_u));
   memset(&uav_f, 0, sizeof(uav_f));
   memset(&pass, 0, sizeof(pass));
   memset(pred, 0, sizeof(pred));
   memset(cpu_slot, 0, sizeof(cpu_slot));
   memset(&gpu_base, 0, sizeof(gpu_base));
   rect.left = 8;
   rect.top = 8;
   rect.right = 24;
   rect.bottom = 24;
   pass_hr = d12p_draw_pass_create(dev, &pass);
   for (k = 0; k < 2; k++)
      pred_hr[k] = d12p_pred_value_create(dev, k == 0 ? 0ull : 1ull, &pred[k]);
   prefill_hr = d12p_pred_pattern_upload(dev, 256, d12p_pred_pattern_dword, &prefill_u);
   if (SUCCEEDED(prefill_hr) && pred[0] != NULL && pred[1] != NULL) {
      built = d12p_pred_targets(dev, D12P_PRED_Q, rtw, why, sizeof(why)) &&
              d12p_pred_targets(dev, D12P_PRED_Q, rtr, why, sizeof(why));
      if (built) {
         for (k = 0; k < D12P_PRED_Q && built; k++) {
            const HRESULT hr = d12p_draw_depth_create(dev, DXGI_FORMAT_D32_FLOAT, 1, &dp[k], &stage);

            if (FAILED(hr) || dp[k].tex == NULL || dp[k].rb == NULL) {
               built = 0;
               snprintf(why, sizeof(why), "reason=depth index=%u stage=%s hr=0x%08lx", k, stage,
                        (unsigned long)hr);
            }
         }
      }
      if (built)
         built = d12p_pred_buf_create(dev, D12P_PRED_Q, 256, d12p_pred_pattern_dword,
                                      D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav_u, why,
                                      sizeof(why)) &&
                 d12p_pred_buf_create(dev, D12P_PRED_Q, 256, d12p_pred_pattern_dword,
                                      D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav_f, why,
                                      sizeof(why));
      if (built) {
         vis_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 8,
                                     D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &vis_heap);
         cpu_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 8,
                                     D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &cpu_heap);
         if (SUCCEEDED(vis_hr) && SUCCEEDED(cpu_hr)) {
            increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(
               dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            vis_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(vis_heap, &gpu_base);
            for (k = 0; k < 8; k++) {
               const DXGI_FORMAT f = k < 4 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R32_FLOAT;
               D3D12_CPU_DESCRIPTOR_HANDLE vcpu;
               ID3D12Resource *res = k < 4 ? uav_u.b[k] : uav_f.b[k - 4];

               cpu_slot[k] = d12p_tex_desc_slot(cpu_heap, k, increment);
               vcpu = d12p_tex_desc_slot(vis_heap, k, increment);
               d12p_compute_uav(dev, res, NULL, f, 0, 64, 0, 0, cpu_slot[k]);
               d12p_compute_uav(dev, res, NULL, f, 0, 64, 0, 0, vcpu);
            }
         } else {
            built = 0;
            snprintf(why, sizeof(why), "reason=descriptor_heap vis=0x%08lx cpu=0x%08lx",
                     (unsigned long)vis_hr, (unsigned long)cpu_hr);
         }
      }
   } else if (why[0] == '\0') {
      built = 0;
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (FAILED(prefill_hr))
         snprintf(why, sizeof(why), "reason=prefill hr=0x%08lx", (unsigned long)prefill_hr);
      else
         snprintf(why, sizeof(why), "reason=predicate hr=0x%08lx/0x%08lx", (unsigned long)pred_hr[0],
                  (unsigned long)pred_hr[1]);
   }
   printf(D12P_PRED_TAG " a%u test=pred_clear stage=setup pass_hr=0x%08lx prefill_hr=0x%08lx "
          "vis_hr=0x%08lx cpu_hr=0x%08lx targets=8 depth=4 buffers=8 rect=8,8,24,24 "
          "increment=%u\n", idx, (unsigned long)pass_hr, (unsigned long)prefill_hr,
          (unsigned long)vis_hr, (unsigned long)cpu_hr, increment);
   if (why[0] == '\0' && !built)
      snprintf(why, sizeof(why), "reason=objects were not built");
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_clear", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;
      HRESULT hr;

      /* RTV：整张（rect 为空）与带矩形 */
      for (g = 0; g < 2; g++) {
         D12P_DRAW_TARGET *dst = g == 0 ? rtw : rtr;
         const D3D12_RECT *prect = g == 0 ? NULL : &rect;

         for (k = 0; k < D12P_PRED_Q; k++)
            d12p_pred_target_begin(cl, &dst[k], d12p_draw_clear_color);
         cl->lpVtbl->ClearRenderTargetView(cl, dst[D12P_PRED_REF].rtv, d12p_pred_second_color, 0,
                                           prect);
         for (k = 0; k < 2; k++) {
            const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;

            cl->lpVtbl->SetPredication(cl, pred[k], 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
            cl->lpVtbl->ClearRenderTargetView(cl, dst[slot].rtv, d12p_pred_second_color, 0, prect);
            cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         }
         for (k = 0; k < D12P_PRED_Q; k++)
            d12p_pred_copy_target(cl, &dst[k], D3D12_RESOURCE_STATE_RENDER_TARGET);
      }

      /* 深度模板：图样是 1.0，清成 0.25 */
      for (k = 0; k < D12P_PRED_Q; k++) {
         d12p_compute_transition(cl, dp[k].tex, D3D12_RESOURCE_STATE_COMMON,
                                 D3D12_RESOURCE_STATE_DEPTH_WRITE);
         cl->lpVtbl->ClearDepthStencilView(cl, dp[k].dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, NULL);
      }
      cl->lpVtbl->ClearDepthStencilView(cl, dp[D12P_PRED_REF].dsv, D3D12_CLEAR_FLAG_DEPTH, 0.25f, 0,
                                        0, NULL);
      for (k = 0; k < 2; k++) {
         const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;

         cl->lpVtbl->SetPredication(cl, pred[k], 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         cl->lpVtbl->ClearDepthStencilView(cl, dp[slot].dsv, D3D12_CLEAR_FLAG_DEPTH, 0.25f, 0, 0,
                                           NULL);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      }
      for (k = 0; k < D12P_PRED_Q; k++) {
         d12p_compute_transition(cl, dp[k].tex, D3D12_RESOURCE_STATE_DEPTH_WRITE,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_draw_depth_copy(cl, &dp[k]);
      }

      /* UAV：图样是 0xcdcdcdcd 与同一位型，uint 清成 0xa5a5a5a5、float 清成 1.0 */
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &vis_heap);
      for (g = 0; g < 2; g++) {
         D12P_PRED_BUF *set = g == 0 ? &uav_u : &uav_f;

         for (k = 0; k < D12P_PRED_Q; k++)
            d12p_pred_buf_prefill(cl, set->b[k], prefill_u, set->bytes);
         for (k = 0; k < D12P_PRED_Q; k++) {
            D3D12_GPU_DESCRIPTOR_HANDLE gh;
            const unsigned slot = k;
            const unsigned dslot = g == 0 ? k : k + 4;

            if (k != D12P_PRED_PAT)
               d12p_compute_transition(cl, set->b[k], D3D12_RESOURCE_STATE_COPY_DEST,
                                       D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            if (k == D12P_PRED_PAT)
               continue;
            gh.ptr = gpu_base.ptr + (UINT64)dslot * (UINT64)increment;
            if (slot == D12P_PRED_A || slot == D12P_PRED_B)
               cl->lpVtbl->SetPredication(cl, pred[slot - D12P_PRED_A], 0,
                                          D3D12_PREDICATION_OP_EQUAL_ZERO);
            if (g == 0)
               cl->lpVtbl->ClearUnorderedAccessViewUint(cl, gh, cpu_slot[dslot], set->b[k], uav_want,
                                                        0, NULL);
            else
               cl->lpVtbl->ClearUnorderedAccessViewFloat(cl, gh, cpu_slot[dslot], set->b[k], fp_want,
                                                         0, NULL);
            if (slot == D12P_PRED_A || slot == D12P_PRED_B)
               cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         }
         if (g == 0)
            for (k = 0; k < D12P_PRED_Q; k++) {
               D3D12_RESOURCE_BARRIER b;

               memset(&b, 0, sizeof(b));
               b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
               b.UAV.pResource = set->b[k];
               cl->lpVtbl->ResourceBarrier(cl, 1, &b);
            }
         for (k = 0; k < D12P_PRED_Q; k++)
            d12p_pred_buf_readback(cl, set->b[k], set->rb[k],
                                   k == D12P_PRED_PAT ? D3D12_RESOURCE_STATE_COPY_DEST
                                                      : D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                   set->bytes);
      }
      d12p_pred_exec(dev, &pass, &run);
      ok = d12p_pred_run_ok(&run, why, sizeof(why));
      if (ok) {
         for (g = 0; g < 2; g++) {
            hr = d12p_pred_rt_counts(g == 0 ? rtw : rtr, &rt_counts[g][0], &rt_counts[g][1],
                                     &rt_counts[g][2], &rt_counts[g][3], &rt_counts[g][4],
                                     &rtv_judged[g]);
            if (FAILED(hr))
               ok = 0;
            else
               ok = d12p_pred_verdict(g == 0 ? "rtv_whole" : "rtv_rect", 0, 1, rt_counts[g][0],
                                      rt_counts[g][1], rt_counts[g][2], rt_counts[g][3],
                                      rt_counts[g][4], why, sizeof(why));
         }
         for (k = 0; k < D12P_PRED_Q && ok; k++)
            if (FAILED(d12p_draw_depth_read(&dp[k], depth_values[k])))
               ok = 0;
         if (!ok && why[0] == '\0')
            snprintf(why, sizeof(why), "reason=depth readback failed");
         if (ok) {
            for (g = 0; g < D12P_DRAW_SIZE * D12P_DRAW_SIZE; g++) {
               depth_judged++;
               if (depth_values[D12P_PRED_PAT][g] != depth_values[D12P_PRED_REF][g])
                  depth_counts[0]++;
               if (depth_values[D12P_PRED_PAT][g] != depth_values[D12P_PRED_A][g])
                  depth_counts[1]++;
               if (depth_values[D12P_PRED_REF][g] != depth_values[D12P_PRED_A][g])
                  depth_counts[2]++;
               if (depth_values[D12P_PRED_PAT][g] != depth_values[D12P_PRED_B][g])
                  depth_counts[3]++;
               if (depth_values[D12P_PRED_REF][g] != depth_values[D12P_PRED_B][g])
                  depth_counts[4]++;
            }
            ok = d12p_pred_verdict("dsv", 0, 1, depth_counts[0], depth_counts[1], depth_counts[2],
                                   depth_counts[3], depth_counts[4], why, sizeof(why));
         }
         if (ok) {
            hr = d12p_pred_buf_counts(&uav_u, &uav_u_counts[0], &uav_u_counts[1], &uav_u_counts[2],
                                      &uav_u_counts[3], &uav_u_counts[4]);
            if (FAILED(hr))
               ok = 0;
            else
               ok = d12p_pred_verdict("uav_uint", 0, 1, uav_u_counts[0], uav_u_counts[1],
                                      uav_u_counts[2], uav_u_counts[3], uav_u_counts[4], why,
                                      sizeof(why));
         }
         if (ok) {
            hr = d12p_pred_buf_counts(&uav_f, &uav_f_counts[0], &uav_f_counts[1], &uav_f_counts[2],
                                      &uav_f_counts[3], &uav_f_counts[4]);
            if (FAILED(hr))
               ok = 0;
            else
               ok = d12p_pred_verdict("uav_float", 0, 1, uav_f_counts[0], uav_f_counts[1],
                                      uav_f_counts[2], uav_f_counts[3], uav_f_counts[4], why,
                                      sizeof(why));
         }
         judged = rtv_judged[0];
      }
      printf(D12P_PRED_TAG " a%u test=pred_clear stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu rtv_whole=%u/%u/%u/%u/%u rtv_rect=%u/%u/%u/%u/%u "
             "dsv=%u/%u/%u/%u/%u uav_uint=%llu/%llu/%llu/%llu/%llu "
             "uav_float=%llu/%llu/%llu/%llu/%llu judged=%u/%u removed=0x%08lx\n", idx,
             (unsigned long)run.close_hr, (unsigned long)run.cmd.fence_hr,
             (unsigned long)run.cmd.wait, rt_counts[0][0], rt_counts[0][1], rt_counts[0][2],
             rt_counts[0][3], rt_counts[0][4], rt_counts[1][0], rt_counts[1][1], rt_counts[1][2],
             rt_counts[1][3], rt_counts[1][4], depth_counts[0], depth_counts[1], depth_counts[2],
             depth_counts[3], depth_counts[4],
             (unsigned long long)uav_u_counts[0], (unsigned long long)uav_u_counts[1],
             (unsigned long long)uav_u_counts[2], (unsigned long long)uav_u_counts[3],
             (unsigned long long)uav_u_counts[4], (unsigned long long)uav_f_counts[0],
             (unsigned long long)uav_f_counts[1], (unsigned long long)uav_f_counts[2],
             (unsigned long long)uav_f_counts[3], (unsigned long long)uav_f_counts[4], judged,
             depth_judged, (unsigned long)run.removed);
      d12p_test("pred_clear", ok, ok ? "" : why);
   }

   for (k = 0; k < 2; k++)
      if (pred[k] != NULL)
         pred[k]->lpVtbl->Release(pred[k]);
   if (prefill_u != NULL)
      prefill_u->lpVtbl->Release(prefill_u);
   if (cpu_heap != NULL)
      cpu_heap->lpVtbl->Release(cpu_heap);
   if (vis_heap != NULL)
      vis_heap->lpVtbl->Release(vis_heap);
   d12p_pred_buf_destroy(&uav_f, D12P_PRED_Q);
   d12p_pred_buf_destroy(&uav_u, D12P_PRED_Q);
   for (k = 0; k < D12P_PRED_Q; k++)
      d12p_draw_depth_destroy(&dp[k]);
   d12p_draw_pass_destroy(&pass);
   d12p_pred_targets_destroy(rtr, D12P_PRED_Q);
   d12p_pred_targets_destroy(rtw, D12P_PRED_Q);
}

/* ---- pred_snap ---------------------------------------------------------------- */

/* SetPredication 的快照：谓词缓冲的值在 SetPredication 执行时取，之后 GPU 改写它不影响
 * 已经设上的谓词。两种操作各做一遍，次序是：
 *   1. 缓冲填"执行值"，设谓词后画一次，必须执行；
 *   2. 谓词仍开着，用 CopyBufferRegion 把缓冲置为"跳过值"（该拷贝在执行值下执行），
 *      读回确认缓冲已是新值；
 *   3. 再画一次，仍必须执行（快照保留旧值，若每个绘制前重读就会跳过）；
 *   4. 清谓词，再以同一操作设到已改写的缓冲，画一次，必须跳过（证明缓冲已是新值）。
 * 两种操作的执行值与跳过值：
 * NOT_EQUAL_ZERO 为 0 与 1，EQUAL_ZERO 为 1 与 0。每一步的谓词值与缓冲读回值都打印。 */
static void
d12p_pred_snap(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_PREDICATION_OP ops[2] = { D3D12_PREDICATION_OP_NOT_EQUAL_ZERO,
                                                D3D12_PREDICATION_OP_EQUAL_ZERO };
   enum { PAT = 0, REF = 1, G1 = 2, G2 = 3, G3 = 4, NSLOT = 5 };
   D12P_DRAW_TARGET t[2][NSLOT];
   D12P_PRED_DRAW d;
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   ID3D12Resource *pb[2], *rb[2], *up_zero = NULL, *up_one = NULL;
   const char *d_stage = "";
   char why[192] = "";
   HRESULT pass_hr, draw_hr = E_FAIL, pb_hr[2] = { E_FAIL, E_FAIL }, rb_hr[2] = { E_FAIL, E_FAIL };
   HRESULT up_zero_hr = E_FAIL, up_one_hr = E_FAIL;
   UINT64 seen[2][3];
   unsigned counts[2][4];
   unsigned judged = 0;
   int ok = 1, built = 1;
   unsigned k;

   memset(t, 0, sizeof(t));
   memset(&d, 0, sizeof(d));
   memset(&pass, 0, sizeof(pass));
   memset(pb, 0, sizeof(pb));
   memset(rb, 0, sizeof(rb));
   memset(seen, 0, sizeof(seen));
   memset(counts, 0, sizeof(counts));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   draw_hr = d12p_pred_draw_create(dev, &d, &d_stage);
   up_zero_hr = d12p_pred_value_create(dev, 0ull, &up_zero);
   up_one_hr = d12p_pred_value_create(dev, 1ull, &up_one);
   for (k = 0; k < 2; k++) {
      pb_hr[k] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, 8, D3D12_RESOURCE_FLAG_NONE,
                                    &pb[k]);
      rb_hr[k] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 24, D3D12_RESOURCE_FLAG_NONE,
                                    &rb[k]);
   }
   if (SUCCEEDED(draw_hr) && up_zero != NULL && up_one != NULL)
      built = d12p_pred_targets(dev, 2 * NSLOT, &t[0][0], why, sizeof(why));

   printf(D12P_PRED_TAG " a%u test=pred_snap stage=setup pass_hr=0x%08lx draw_hr=0x%08lx "
          "up_zero_hr=0x%08lx up_one_hr=0x%08lx pred0_hr=0x%08lx pred1_hr=0x%08lx "
          "targets=10 ops=not_equal_zero,equal_zero\n",
          idx, (unsigned long)pass_hr, (unsigned long)draw_hr, (unsigned long)up_zero_hr,
          (unsigned long)up_one_hr, (unsigned long)pb_hr[0], (unsigned long)pb_hr[1]);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(draw_hr))
      snprintf(why, sizeof(why), "reason=draw stage=%s hr=0x%08lx", d_stage, (unsigned long)draw_hr);
   else if (FAILED(up_zero_hr) || up_zero == NULL)
      snprintf(why, sizeof(why), "reason=predicate_upload value=0 hr=0x%08lx",
               (unsigned long)up_zero_hr);
   else if (FAILED(up_one_hr) || up_one == NULL)
      snprintf(why, sizeof(why), "reason=predicate_upload value=1 hr=0x%08lx",
               (unsigned long)up_one_hr);
   else if (FAILED(pb_hr[0]) || pb[0] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_buffer case=0 hr=0x%08lx",
               (unsigned long)pb_hr[0]);
   else if (FAILED(pb_hr[1]) || pb[1] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_buffer case=1 hr=0x%08lx",
               (unsigned long)pb_hr[1]);
   else if (FAILED(rb_hr[0]) || rb[0] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_readback case=0 hr=0x%08lx",
               (unsigned long)rb_hr[0]);
   else if (FAILED(rb_hr[1]) || rb[1] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_readback case=1 hr=0x%08lx",
               (unsigned long)rb_hr[1]);
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_snap", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      for (k = 0; k < 2; k++) {
         const UINT64 exec_value = k == 0 ? 0ull : 1ull; /* NOT_EQUAL_ZERO 0、EQUAL_ZERO 1 */
         const UINT64 skip_value = k == 0 ? 1ull : 0ull;
         ID3D12Resource *init_up = exec_value == 0ull ? up_zero : up_one;
         ID3D12Resource *skip_up = skip_value == 0ull ? up_zero : up_one;

         /* 五份目的先全部清成图样：清除本身也是被预测的命令，须在设谓词之前 */
         for (unsigned s = 0; s < NSLOT; s++)
            d12p_pred_target_begin(cl, &t[k][s], d12p_draw_clear_color);
         /* 参考一份：无谓词画一次 */
         cl->lpVtbl->OMSetRenderTargets(cl, 1, &t[k][REF].rtv, FALSE, NULL);
         d12p_pred_draw_begin(cl, &d);
         d12p_pred_draw_once(cl);

         /* 第 1 步：缓冲填执行值，读回，设谓词后画一次 */
         d12p_compute_transition(cl, pb[k], D3D12_RESOURCE_STATE_COMMON,
                                 D3D12_RESOURCE_STATE_COPY_DEST);
         cl->lpVtbl->CopyBufferRegion(cl, pb[k], 0, init_up, 0, 8);
         d12p_compute_transition(cl, pb[k], D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, rb[k], 0, pb[k], 0, 8);
         d12p_compute_transition(cl, pb[k], D3D12_RESOURCE_STATE_COPY_SOURCE,
                                 D3D12_RESOURCE_STATE_PREDICATION);
         cl->lpVtbl->SetPredication(cl, pb[k], 0, ops[k]);
         cl->lpVtbl->OMSetRenderTargets(cl, 1, &t[k][G1].rtv, FALSE, NULL);
         d12p_pred_draw_begin(cl, &d);
         d12p_pred_draw_once(cl);

         /* 第 2 步：谓词仍开着，把缓冲置为跳过值，读回确认 */
         d12p_compute_transition(cl, pb[k], D3D12_RESOURCE_STATE_PREDICATION,
                                 D3D12_RESOURCE_STATE_COPY_DEST);
         cl->lpVtbl->CopyBufferRegion(cl, pb[k], 0, skip_up, 0, 8);
         d12p_compute_transition(cl, pb[k], D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, rb[k], 8, pb[k], 0, 8);
         d12p_compute_transition(cl, pb[k], D3D12_RESOURCE_STATE_COPY_SOURCE,
                                 D3D12_RESOURCE_STATE_PREDICATION);

         /* 第 3 步：再画一次，仍须执行（快照保留旧值） */
         cl->lpVtbl->OMSetRenderTargets(cl, 1, &t[k][G2].rtv, FALSE, NULL);
         d12p_pred_draw_begin(cl, &d);
         d12p_pred_draw_once(cl);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);

         /* 第 4 步：清谓词后以同一操作设到已改写的缓冲，画一次，须跳过 */
         d12p_compute_transition(cl, pb[k], D3D12_RESOURCE_STATE_PREDICATION,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, rb[k], 16, pb[k], 0, 8);
         d12p_compute_transition(cl, pb[k], D3D12_RESOURCE_STATE_COPY_SOURCE,
                                 D3D12_RESOURCE_STATE_PREDICATION);
         cl->lpVtbl->SetPredication(cl, pb[k], 0, ops[k]);
         cl->lpVtbl->OMSetRenderTargets(cl, 1, &t[k][G3].rtv, FALSE, NULL);
         d12p_pred_draw_begin(cl, &d);
         d12p_pred_draw_once(cl);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      }
      for (k = 0; k < 2 * NSLOT; k++)
         d12p_pred_copy_target(cl, &t[k / NSLOT][k % NSLOT], D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_pred_exec(dev, &pass, &run);
      ok = d12p_pred_run_ok(&run, why, sizeof(why));
      for (k = 0; k < 2 && ok; k++) {
         const char *name = k == 0 ? "not_equal_zero" : "equal_zero";
         unsigned m = 0;
         HRESULT hr;

         hr = d12p_pred_compare(&t[k][PAT], &t[k][REF], &judged, &m);
         if (FAILED(hr) || m == 0) {
            ok = 0;
            snprintf(why, sizeof(why), "item=%s reference %s (hr=0x%08lx)", name,
                     FAILED(hr) ? "compare failed" : "matches the pattern", (unsigned long)hr);
         } else {
            counts[k][0] = m;
         }
         hr = d12p_pred_compare(&t[k][REF], &t[k][G1], &judged, &m);
         if (ok && (FAILED(hr) || m != 0)) {
            ok = 0;
            snprintf(why, sizeof(why), "item=%s draw1 differs from the reference (%u pixels, hr=0x%08lx)",
                     name, m, (unsigned long)hr);
         } else {
            counts[k][1] = m;
         }
         hr = d12p_pred_compare(&t[k][REF], &t[k][G2], &judged, &m);
         if (ok && (FAILED(hr) || m != 0)) {
            ok = 0;
            snprintf(why, sizeof(why),
                     "item=%s draw2 after the rewrite differs from the reference (%u pixels, "
                     "hr=0x%08lx): the snapshot was lost", name, m, (unsigned long)hr);
         } else {
            counts[k][2] = m;
         }
         hr = d12p_pred_compare(&t[k][PAT], &t[k][G3], &judged, &m);
         if (ok && (FAILED(hr) || m != 0)) {
            ok = 0;
            snprintf(why, sizeof(why),
                     "item=%s draw3 with the rewritten buffer differs from the pattern (%u pixels, "
                     "hr=0x%08lx)", name, m, (unsigned long)hr);
         } else {
            counts[k][3] = m;
         }
      }
      for (k = 0; k < 2 && ok; k++) {
         D3D12_RANGE all;
         void *p = NULL;

         all.Begin = 0;
         all.End = 24;
         if (SUCCEEDED(rb[k]->lpVtbl->Map(rb[k], 0, &all, &p)) && p != NULL) {
            memcpy(seen[k], p, sizeof(seen[k]));
            rb[k]->lpVtbl->Unmap(rb[k], 0, NULL);
         } else {
            ok = 0;
            snprintf(why, sizeof(why), "item=%s readback=%u map failed",
                     k == 0 ? "not_equal_zero" : "equal_zero", k);
         }
      }
      for (k = 0; k < 2; k++) {
         const char *name = k == 0 ? "not_equal_zero" : "equal_zero";
         const UINT64 exec_value = k == 0 ? 0ull : 1ull;
         const UINT64 skip_value = k == 0 ? 1ull : 0ull;

         printf(D12P_PRED_TAG " a%u test=pred_snap item=%s stage=run op=%u exec_value=0x%llx "
                "skip_value=0x%llx buffer=0x%llx,0x%llx,0x%llx draw1=%s draw2=%s draw3=%s "
                "ref_pat=%u g1_ref=%u g2_ref=%u g3_pat=%u close_hr=0x%08lx fence_hr=0x%08lx "
                "wait=%lu removed=0x%08lx\n",
                idx, name, (unsigned)ops[k], (unsigned long long)exec_value,
                (unsigned long long)skip_value, (unsigned long long)seen[k][0],
                (unsigned long long)seen[k][1], (unsigned long long)seen[k][2],
                counts[k][1] == 0 && seen[k][0] == exec_value ? "exec" : "not-exec",
                counts[k][2] == 0 ? "exec" : "not-exec", counts[k][3] == 0 ? "skip" : "not-skip",
                counts[k][0], counts[k][1], counts[k][2], counts[k][3], (unsigned long)run.close_hr,
                (unsigned long)run.cmd.fence_hr, (unsigned long)run.cmd.wait,
                (unsigned long)run.removed);

         if (!ok)
            continue;
         if (seen[k][0] != exec_value) {
            ok = 0;
            snprintf(why, sizeof(why), "item=%s step=1 buffer=0x%llx want exec_value=0x%llx", name,
                     (unsigned long long)seen[k][0], (unsigned long long)exec_value);
         } else if (seen[k][1] != skip_value) {
            ok = 0;
            snprintf(why, sizeof(why), "item=%s step=2 buffer=0x%llx want skip_value=0x%llx", name,
                     (unsigned long long)seen[k][1], (unsigned long long)skip_value);
         } else if (seen[k][2] != skip_value) {
            ok = 0;
            snprintf(why, sizeof(why), "item=%s step=4 buffer=0x%llx want skip_value=0x%llx", name,
                     (unsigned long long)seen[k][2], (unsigned long long)skip_value);
         }
      }
      d12p_test("pred_snap", ok, ok ? "" : why);
   }

   for (k = 0; k < 2; k++) {
      if (rb[k] != NULL)
         rb[k]->lpVtbl->Release(rb[k]);
      if (pb[k] != NULL)
         pb[k]->lpVtbl->Release(pb[k]);
   }
   if (up_one != NULL)
      up_one->lpVtbl->Release(up_one);
   if (up_zero != NULL)
      up_zero->lpVtbl->Release(up_zero);
   d12p_pred_draw_destroy(&d);
   d12p_draw_pass_destroy(&pass);
   d12p_pred_targets_destroy(&t[0][0], 2 * NSLOT);
}

/* ---- pred_bundle -------------------------------------------------------------- */

/* 谓词设成"跳过"时执行一次含一条绘制的 Bundle（绘制被跳过），SetPredication(NULL) 之后
 * 执行同一 Bundle（绘制执行）。 */
static void
d12p_pred_bundle(unsigned idx, ID3D12Device *dev)
{
   D12P_DRAW_TARGET t[D12P_PRED_Q];
   D12P_PRED_DRAW d;
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   ID3D12CommandAllocator *balloc = NULL;
   ID3D12GraphicsCommandList *blist = NULL;
   ID3D12Resource *pred[2];
   const char *d_stage = "";
   char why[192] = "";
   HRESULT pass_hr, draw_hr = E_FAIL, alloc_hr = E_FAIL, list_hr = E_FAIL, close_hr = E_FAIL;
   HRESULT pred_hr[2] = { E_FAIL, E_FAIL };
   unsigned rp = 0, ap = 0, ar = 0, bp = 0, br = 0, judged = 0;
   int ok = 1, built = 1;
   unsigned k;

   memset(t, 0, sizeof(t));
   memset(&d, 0, sizeof(d));
   memset(&pass, 0, sizeof(pass));
   memset(pred, 0, sizeof(pred));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   draw_hr = d12p_pred_draw_create(dev, &d, &d_stage);
   for (k = 0; k < 2; k++)
      pred_hr[k] = d12p_pred_value_create(dev, k == 0 ? 0ull : 1ull, &pred[k]);
   if (SUCCEEDED(draw_hr) && pred[0] != NULL && pred[1] != NULL) {
      alloc_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_BUNDLE,
                                                     &IID_ID3D12CommandAllocator, (void **)&balloc);
      if (SUCCEEDED(alloc_hr) && balloc != NULL) {
         list_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_BUNDLE, balloc, NULL,
                                                  &IID_ID3D12GraphicsCommandList, (void **)&blist);
         if (SUCCEEDED(list_hr) && blist != NULL) {
            d12p_pred_draw_begin(blist, &d);
            d12p_pred_draw_once(blist);
            close_hr = blist->lpVtbl->Close(blist);
         } else if (SUCCEEDED(list_hr)) {
            list_hr = E_FAIL;
         }
      } else if (SUCCEEDED(alloc_hr)) {
         alloc_hr = E_FAIL;
      }
      built = d12p_pred_targets(dev, D12P_PRED_Q, t, why, sizeof(why));
   }

   printf(D12P_PRED_TAG " a%u test=pred_bundle stage=setup pass_hr=0x%08lx draw_hr=0x%08lx "
          "bundle_alloc_hr=0x%08lx bundle_list_hr=0x%08lx bundle_close_hr=0x%08lx\n", idx,
          (unsigned long)pass_hr, (unsigned long)draw_hr, (unsigned long)alloc_hr,
          (unsigned long)list_hr, (unsigned long)close_hr);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(draw_hr))
      snprintf(why, sizeof(why), "reason=draw stage=%s hr=0x%08lx", d_stage, (unsigned long)draw_hr);
   else if (FAILED(pred_hr[0]) || FAILED(pred_hr[1]))
      snprintf(why, sizeof(why), "reason=predicate hr=0x%08lx/0x%08lx", (unsigned long)pred_hr[0],
               (unsigned long)pred_hr[1]);
   else if (FAILED(alloc_hr) || FAILED(list_hr))
      snprintf(why, sizeof(why), "reason=bundle_create alloc_hr=0x%08lx list_hr=0x%08lx",
               (unsigned long)alloc_hr, (unsigned long)list_hr);
   else if (FAILED(close_hr))
      snprintf(why, sizeof(why), "reason=bundle_close hr=0x%08lx", (unsigned long)close_hr);
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_bundle", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_pred_target_begin(cl, &t[D12P_PRED_PAT], d12p_draw_clear_color);
      d12p_pred_target_begin(cl, &t[D12P_PRED_REF], d12p_draw_clear_color);
      cl->lpVtbl->ExecuteBundle(cl, blist);
      for (k = 0; k < 2; k++) {
         const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;

         d12p_pred_target_begin(cl, &t[slot], d12p_draw_clear_color);
         cl->lpVtbl->SetPredication(cl, pred[k], 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         cl->lpVtbl->ExecuteBundle(cl, blist);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      }
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_copy_target(cl, &t[k], D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_pred_exec(dev, &pass, &run);
      ok = d12p_pred_run_ok(&run, why, sizeof(why));
      if (ok) {
         HRESULT hr = d12p_pred_rt_counts(t, &rp, &ap, &ar, &bp, &br, &judged);

         if (FAILED(hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "cmp_hr=0x%08lx", (unsigned long)hr);
         } else {
            ok = d12p_pred_verdict("bundle", 0, 1, rp, ap, ar, bp, br, why, sizeof(why));
         }
      }
      printf(D12P_PRED_TAG " a%u test=pred_bundle stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu judged=%u ref_pat=%u a_pat=%u a_ref=%u b_pat=%u b_ref=%u removed=0x%08lx\n",
             idx, (unsigned long)run.close_hr, (unsigned long)run.cmd.fence_hr,
             (unsigned long)run.cmd.wait, judged, rp, ap, ar, bp, br, (unsigned long)run.removed);
      d12p_test("pred_bundle", ok, ok ? "" : why);
   }

   for (k = 0; k < 2; k++)
      if (pred[k] != NULL)
         pred[k]->lpVtbl->Release(pred[k]);
   if (blist != NULL)
      blist->lpVtbl->Release(blist);
   if (balloc != NULL)
      balloc->lpVtbl->Release(balloc);
   d12p_pred_draw_destroy(&d);
   d12p_draw_pass_destroy(&pass);
   d12p_pred_targets_destroy(t, D12P_PRED_Q);
}

/* ---- pred_query --------------------------------------------------------------- */

/* 遮挡查询包住被跳过的绘制：BeginQuery 与 ResolveQueryData 在谓词开着时录，照常写出 0。
 * 目的预填 0xCD，解析之后读回须为 0。 */
static void
d12p_pred_query(unsigned idx, ID3D12Device *dev)
{
   D12P_DRAW_TARGET t;
   D12P_PRED_DRAW d;
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   D3D12_QUERY_HEAP_DESC qd;
   ID3D12QueryHeap *heap = NULL;
   ID3D12Resource *qbuf = NULL, *rb = NULL, *prefill = NULL, *pred0 = NULL;
   const char *d_stage = "";
   char why[192] = "";
   HRESULT pass_hr, draw_hr = E_FAIL, qheap_hr = E_FAIL, qbuf_hr = E_FAIL, rb_hr = E_FAIL;
   HRESULT prefill_hr = E_FAIL, pred_hr = E_FAIL;
   UINT64 resolved = 0xffffffffffffffffull;
   int ok = 1, built = 1;

   memset(&t, 0, sizeof(t));
   memset(&d, 0, sizeof(d));
   memset(&pass, 0, sizeof(pass));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   draw_hr = d12p_pred_draw_create(dev, &d, &d_stage);
   pred_hr = d12p_pred_value_create(dev, 0ull, &pred0);
   prefill_hr = d12p_pred_pattern_upload(dev, 8, 0xcdcdcdcdu, &prefill);
   qbuf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, 8, D3D12_RESOURCE_FLAG_NONE, &qbuf);
   rb_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 8, D3D12_RESOURCE_FLAG_NONE, &rb);
   memset(&qd, 0, sizeof(qd));
   qd.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
   qd.Count = 1;
   qd.NodeMask = 0;
   qheap_hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&heap);
   if (SUCCEEDED(draw_hr) && pred0 != NULL && SUCCEEDED(qbuf_hr) && SUCCEEDED(rb_hr))
      built = d12p_pred_targets(dev, 1, &t, why, sizeof(why));

   printf(D12P_PRED_TAG " a%u test=pred_query stage=setup pass_hr=0x%08lx draw_hr=0x%08lx "
          "qheap_hr=0x%08lx qbuf_hr=0x%08lx rb_hr=0x%08lx prefill_hr=0x%08lx type=occlusion\n",
          idx, (unsigned long)pass_hr, (unsigned long)draw_hr, (unsigned long)qheap_hr,
          (unsigned long)qbuf_hr, (unsigned long)rb_hr, (unsigned long)prefill_hr);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(draw_hr))
      snprintf(why, sizeof(why), "reason=draw stage=%s hr=0x%08lx", d_stage, (unsigned long)draw_hr);
   else if (FAILED(pred_hr))
      snprintf(why, sizeof(why), "reason=predicate hr=0x%08lx", (unsigned long)pred_hr);
   else if (FAILED(qheap_hr))
      snprintf(why, sizeof(why), "reason=query_heap hr=0x%08lx", (unsigned long)qheap_hr);
   else if (FAILED(qbuf_hr) || FAILED(rb_hr))
      snprintf(why, sizeof(why), "reason=query_buffer hr=0x%08lx/0x%08lx", (unsigned long)qbuf_hr,
               (unsigned long)rb_hr);
   else if (FAILED(prefill_hr))
      snprintf(why, sizeof(why), "reason=prefill hr=0x%08lx", (unsigned long)prefill_hr);
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_query", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_pred_target_begin(cl, &t, d12p_draw_clear_color);
      d12p_compute_transition(cl, qbuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, qbuf, 0, prefill, 0, 8);
      /* 查询在谓词之外开始与结束：电脑上的 WARP 在谓词开着时连 ResolveQueryData 也不写出
       * （本项最初把 Resolve 也放在谓词区间里，读回仍是预填的 0xcd）。谓词只包住被跳过的
       * 那一次绘制，查询计数由此为 0。 */
      cl->lpVtbl->BeginQuery(cl, heap, D3D12_QUERY_TYPE_OCCLUSION, 0);
      cl->lpVtbl->SetPredication(cl, pred0, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      d12p_pred_draw_begin(cl, &d);
      d12p_pred_draw_once(cl);
      cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      cl->lpVtbl->EndQuery(cl, heap, D3D12_QUERY_TYPE_OCCLUSION, 0);
      cl->lpVtbl->ResolveQueryData(cl, heap, D3D12_QUERY_TYPE_OCCLUSION, 0, 1, qbuf, 0);
      d12p_compute_transition(cl, qbuf, D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, qbuf, 0, 8);
      d12p_pred_exec(dev, &pass, &run);
      ok = d12p_pred_run_ok(&run, why, sizeof(why));
      if (ok) {
         D3D12_RANGE all;
         void *p = NULL;

         all.Begin = 0;
         all.End = 8;
         if (SUCCEEDED(rb->lpVtbl->Map(rb, 0, &all, &p)) && p != NULL) {
            memcpy(&resolved, p, 8);
            rb->lpVtbl->Unmap(rb, 0, NULL);
         } else {
            ok = 0;
            snprintf(why, sizeof(why), "reason=readback map failed");
         }
      }
      if (ok && resolved != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "resolved=0x%llx want 0 (ResolveQueryData must not be predicated)",
                  (unsigned long long)resolved);
      }
      printf(D12P_PRED_TAG " a%u test=pred_query stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu resolved=0x%llx removed=0x%08lx\n", idx, (unsigned long)run.close_hr,
             (unsigned long)run.cmd.fence_hr, (unsigned long)run.cmd.wait,
             (unsigned long long)resolved, (unsigned long)run.removed);
      d12p_test("pred_query", ok, ok ? "" : why);
   }

   if (pred0 != NULL)
      pred0->lpVtbl->Release(pred0);
   if (prefill != NULL)
      prefill->lpVtbl->Release(prefill);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (qbuf != NULL)
      qbuf->lpVtbl->Release(qbuf);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   d12p_pred_draw_destroy(&d);
   d12p_draw_pass_destroy(&pass);
   d12p_pred_targets_destroy(&t, 1);
}

/* ---- pred_lists --------------------------------------------------------------- */

/* 计算列表上的派发与复制列表上的 CopyBufferRegion 各录"图样、无谓词、值 0、值 1"四份。 */
static void
d12p_pred_lists(unsigned idx, ID3D12Device *dev)
{
   static const UINT copy_dword = 0xa5a5a5a5u;
   const struct d12p_pso_dxil *cs = d12p_qry_find("qry_stats_cs");
   D12P_PRED_BUF cbuf, xbuf;
   D3D12_ROOT_PARAMETER params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12CommandQueue *cq = NULL, *xq = NULL;
   ID3D12CommandAllocator *calloc = NULL, *xalloc = NULL;
   ID3D12GraphicsCommandList *clist = NULL, *xlist = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Resource *copy_src = NULL, *prefill = NULL, *pred[2];
   HRESULT pred_hr[2];
   const char *r_stage = "";
   char why[192] = "";
   HRESULT rs_hr = E_FAIL, pso_hr = E_FAIL, cq_hr = E_FAIL, xq_hr = E_FAIL;
   HRESULT calloc_hr = E_FAIL, xalloc_hr = E_FAIL, clist_hr = E_FAIL, xlist_hr = E_FAIL;
   HRESULT prefill_hr = E_FAIL, copy_src_hr = E_FAIL;
   UINT64 cc[5] = { 0, 0, 0, 0, 0 }, xc[5] = { 0, 0, 0, 0, 0 };
   int ok = 1, built = 1;
   unsigned k;

   memset(&cbuf, 0, sizeof(cbuf));
   memset(&xbuf, 0, sizeof(xbuf));
   memset(pred, 0, sizeof(pred));
   pred_hr[0] = E_FAIL;
   pred_hr[1] = E_FAIL;
   if (d12p_pso_container_ok(cs)) {
      d12p_pso_bind_desc(params, 1u, 0, 0, 0u, &ver);
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &r_stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_pso_open_cs(dev, rs, cs, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }
   for (k = 0; k < 2; k++)
      pred_hr[k] = d12p_pred_value_create(dev, k == 0 ? 0ull : 1ull, &pred[k]);
   prefill_hr = d12p_pred_pattern_upload(dev, 256, d12p_pred_pattern_dword, &prefill);
   copy_src_hr = d12p_pred_pattern_upload(dev, 64, copy_dword, &copy_src);
   cq_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &cq);
   xq_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COPY, &xq);
   if (SUCCEEDED(cq_hr) && SUCCEEDED(xq_hr)) {
      calloc_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                                      &IID_ID3D12CommandAllocator, (void **)&calloc);
      xalloc_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COPY,
                                                      &IID_ID3D12CommandAllocator, (void **)&xalloc);
      if (SUCCEEDED(calloc_hr) && SUCCEEDED(xalloc_hr)) {
         clist_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, calloc, NULL,
                                                   &IID_ID3D12GraphicsCommandList, (void **)&clist);
         xlist_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COPY, xalloc, NULL,
                                                   &IID_ID3D12GraphicsCommandList, (void **)&xlist);
      }
   }
   if (SUCCEEDED(pso_hr) && pred[0] != NULL && pred[1] != NULL && SUCCEEDED(prefill_hr) &&
       SUCCEEDED(copy_src_hr))
      built = d12p_pred_buf_create(dev, D12P_PRED_Q, 256, d12p_pred_pattern_dword,
                                  D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                   &cbuf, why, sizeof(why)) &&
              d12p_pred_buf_create(dev, D12P_PRED_Q, 64, d12p_pred_pattern_dword,
                                   D3D12_RESOURCE_FLAG_NONE, &xbuf, why, sizeof(why));

   printf(D12P_PRED_TAG " a%u test=pred_lists stage=setup cs=%s rs_hr=0x%08lx pso_hr=0x%08lx "
          "compute_queue_hr=0x%08lx copy_queue_hr=0x%08lx compute_list_hr=0x%08lx "
          "copy_list_hr=0x%08lx compute_bytes=256 copy_bytes=64\n", idx,
          d12p_pso_container_ok(cs) ? "ok" : "missing", (unsigned long)rs_hr, (unsigned long)pso_hr,
          (unsigned long)cq_hr, (unsigned long)xq_hr, (unsigned long)clist_hr,
          (unsigned long)xlist_hr);

   if (!d12p_pso_container_ok(cs))
      snprintf(why, sizeof(why), "reason=shader shader=qry_stats_cs container missing");
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", r_stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=cs_pso hr=0x%08lx", (unsigned long)pso_hr);
   else if (FAILED(pred_hr[0]) || pred[0] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_buffer case=0 hr=0x%08lx",
               (unsigned long)pred_hr[0]);
   else if (FAILED(pred_hr[1]) || pred[1] == NULL)
      snprintf(why, sizeof(why), "reason=predicate_buffer case=1 hr=0x%08lx",
               (unsigned long)pred_hr[1]);
   else if (FAILED(cq_hr) || FAILED(xq_hr))
      snprintf(why, sizeof(why), "reason=queue hr=0x%08lx/0x%08lx", (unsigned long)cq_hr,
               (unsigned long)xq_hr);
   else if (FAILED(calloc_hr) || FAILED(xalloc_hr))
      snprintf(why, sizeof(why), "reason=allocator hr=0x%08lx/0x%08lx", (unsigned long)calloc_hr,
               (unsigned long)xalloc_hr);
   else if (FAILED(clist_hr) || FAILED(xlist_hr))
      snprintf(why, sizeof(why), "reason=list hr=0x%08lx/0x%08lx", (unsigned long)clist_hr,
               (unsigned long)xlist_hr);
   else if (FAILED(prefill_hr) || FAILED(copy_src_hr))
      snprintf(why, sizeof(why), "reason=upload hr=0x%08lx/0x%08lx", (unsigned long)prefill_hr,
               (unsigned long)copy_src_hr);
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_lists", why);
   } else {
      D12P_CMD_RUN crun, xrun;
      HRESULT close_hr, xclose_hr;

      /* 计算列表：四份 UAV 缓冲 */
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_buf_prefill(clist, cbuf.b[k], prefill, cbuf.bytes);
      clist->lpVtbl->SetComputeRootSignature(clist, rs);
      clist->lpVtbl->SetPipelineState(clist, pso);
      clist->lpVtbl->SetComputeRootUnorderedAccessView(
         clist, 0, cbuf.b[D12P_PRED_REF]->lpVtbl->GetGPUVirtualAddress(cbuf.b[D12P_PRED_REF]));
      clist->lpVtbl->Dispatch(clist, 1, 1, 1);
      for (k = 0; k < 2; k++) {
         const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;

         d12p_compute_transition(clist, cbuf.b[slot], D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         clist->lpVtbl->SetPredication(clist, pred[k], 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         clist->lpVtbl->SetComputeRootUnorderedAccessView(
            clist, 0, cbuf.b[slot]->lpVtbl->GetGPUVirtualAddress(cbuf.b[slot]));
         clist->lpVtbl->Dispatch(clist, 1, 1, 1);
         clist->lpVtbl->SetPredication(clist, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      }
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_buf_readback(clist, cbuf.b[k], cbuf.rb[k],
                                k < 2 ? D3D12_RESOURCE_STATE_COPY_DEST
                                      : D3D12_RESOURCE_STATE_UNORDERED_ACCESS, cbuf.bytes);
      close_hr = clist->lpVtbl->Close(clist);
      memset(&crun, 0, sizeof(crun));
      crun.wait = WAIT_FAILED;
      d12p_cmd_execute_wait(dev, cq, clist, &crun);

      /* 复制列表：四份目的缓冲。核心运行时在复制列表上不接受 SetPredication：这里关闭
       * 列表回 0x80004005 并移除设备（电脑上 WARP 实测），方法表里复制一列也是空的
       * （recording-command-lists-and-bundles.md）。因此复制列表只核三段复制本身都能拷，
       * 谓词下的 CopyBufferRegion 在 pred_copy（直接列表）与本组的计算列表上覆盖。 */
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_buf_prefill(xlist, xbuf.b[k], prefill, xbuf.bytes);
      for (k = 1; k < D12P_PRED_Q; k++)
         xlist->lpVtbl->CopyBufferRegion(xlist, xbuf.b[k], 0, copy_src, 0, xbuf.bytes);
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_buf_readback(xlist, xbuf.b[k], xbuf.rb[k], D3D12_RESOURCE_STATE_COPY_DEST,
                                xbuf.bytes);
      xclose_hr = xlist->lpVtbl->Close(xlist);
      memset(&xrun, 0, sizeof(xrun));
      xrun.wait = WAIT_FAILED;
      d12p_cmd_execute_wait(dev, xq, xlist, &xrun);

      if (FAILED(close_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "compute_close_hr=0x%08lx", (unsigned long)close_hr);
      } else if (crun.wait != WAIT_OBJECT_0) {
         ok = 0;
         d12p_cmd_stage_why(why, sizeof(why), "compute_run", &crun);
      } else if (FAILED(xclose_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "copy_close_hr=0x%08lx", (unsigned long)xclose_hr);
      } else if (xrun.wait != WAIT_OBJECT_0) {
         ok = 0;
         d12p_cmd_stage_why(why, sizeof(why), "copy_run", &xrun);
      }
      if (ok) {
         HRESULT hr = d12p_pred_buf_counts(&cbuf, &cc[0], &cc[1], &cc[2], &cc[3], &cc[4]);

         if (FAILED(hr))
            ok = 0;
         else
            ok = d12p_pred_verdict("compute_list", 0, 1, cc[0], cc[1], cc[2], cc[3], cc[4], why,
                                   sizeof(why));
      }
      if (ok) {
         HRESULT hr = d12p_pred_buf_counts(&xbuf, &xc[0], &xc[1], &xc[2], &xc[3], &xc[4]);

         if (FAILED(hr))
            ok = 0;
         else
            ok = d12p_pred_verdict("copy_list", 1, 1, xc[0], xc[1], xc[2], xc[3], xc[4], why,
                                   sizeof(why));
      }
      printf(D12P_PRED_TAG " a%u test=pred_lists stage=run compute_close_hr=0x%08lx "
             "compute_wait=%lu copy_close_hr=0x%08lx copy_wait=%lu compute=%llu/%llu/%llu/%llu/%llu "
             "copy=%llu/%llu/%llu/%llu/%llu copy_predicated=0 removed=0x%08lx\n", idx,
             (unsigned long)close_hr, (unsigned long)crun.wait, (unsigned long)xclose_hr,
             (unsigned long)xrun.wait, (unsigned long long)cc[0], (unsigned long long)cc[1],
             (unsigned long long)cc[2], (unsigned long long)cc[3], (unsigned long long)cc[4],
             (unsigned long long)xc[0], (unsigned long long)xc[1], (unsigned long long)xc[2],
             (unsigned long long)xc[3], (unsigned long long)xc[4],
             (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
      d12p_test("pred_lists", ok, ok ? "" : why);
   }

   for (k = 0; k < 2; k++)
      if (pred[k] != NULL)
         pred[k]->lpVtbl->Release(pred[k]);
   if (copy_src != NULL)
      copy_src->lpVtbl->Release(copy_src);
   if (prefill != NULL)
      prefill->lpVtbl->Release(prefill);
   if (xlist != NULL)
      xlist->lpVtbl->Release(xlist);
   if (clist != NULL)
      clist->lpVtbl->Release(clist);
   if (xalloc != NULL)
      xalloc->lpVtbl->Release(xalloc);
   if (calloc != NULL)
      calloc->lpVtbl->Release(calloc);
   if (xq != NULL)
      xq->lpVtbl->Release(xq);
   if (cq != NULL)
      cq->lpVtbl->Release(cq);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_pred_buf_destroy(&xbuf, D12P_PRED_Q);
   d12p_pred_buf_destroy(&cbuf, D12P_PRED_Q);
}

/* ---- pred_occ ----------------------------------------------------------------- */

/* 二值遮挡查询 → ResolveQueryData → 屏障 COPY_DEST → PREDICATION → SetPredication。
 * 查询里画深度 0.75 的测试四边形：先画深度 0.5 的背景四边形时它被挡住，查询写 0（EQUAL_ZERO
 * 跳过）；不画背景时它通过，查询写 1（执行）。 */
static void
d12p_pred_occ(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   float verts[12][5];
   D12P_DRAW_TARGET t[D12P_PRED_Q], q;
   D12P_DRAW_DEPTH depth;
   D12P_PRED_DRAW d;
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   D3D12_QUERY_HEAP_DESC qd;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_DEPTH_STENCIL_DESC ds_bg, ds_test;
   ID3D12QueryHeap *heap = NULL;
   ID3D12RootSignature *qrs = NULL;
   ID3D12PipelineState *pso_bg = NULL, *pso_test = NULL;
   ID3D12Resource *vb = NULL, *qbuf[2], *rb[2], *prefill = NULL;
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   const char *stage = "", *d_stage = "", *r_stage = "";
   char why[192] = "";
   HRESULT pass_hr, draw_hr = E_FAIL, depth_hr = E_FAIL, vb_hr = E_FAIL;
   HRESULT qrs_hr = E_FAIL, pso_bg_hr = E_FAIL, pso_test_hr = E_FAIL, qheap_hr = E_FAIL;
   HRESULT qbuf_hr[2] = { E_FAIL, E_FAIL }, rb_hr[2] = { E_FAIL, E_FAIL }, prefill_hr = E_FAIL;
   UINT64 occ[2] = { 0xffffffffffffffffull, 0xffffffffffffffffull };
   unsigned rp = 0, ap = 0, ar = 0, bp = 0, br = 0, judged = 0;
   int target_ok = 0;
   int ok = 1, built = 1;
   unsigned k;

   memset(&t, 0, sizeof(t));
   memset(&q, 0, sizeof(q));
   memset(&depth, 0, sizeof(depth));
   memset(&d, 0, sizeof(d));
   memset(&pass, 0, sizeof(pass));
   memset(qbuf, 0, sizeof(qbuf));
   memset(rb, 0, sizeof(rb));
   d12p_draw_quad_fill(&verts[0], -1.0f, -1.0f, 1.0f, 1.0f, 0.5f, 0.0f, 0.0f);
   d12p_draw_quad_fill(&verts[6], -1.0f, -1.0f, 1.0f, 1.0f, 0.75f, 0.0f, 0.0f);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   draw_hr = d12p_pred_draw_create(dev, &d, &d_stage);
   target_ok = d12p_pred_targets(dev, 1, &q, why, sizeof(why));
   depth_hr = d12p_draw_depth_create(dev, DXGI_FORMAT_D32_FLOAT, 0, &depth, &stage);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps)) {
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
      if (SUCCEEDED(vb_hr)) {
         d12p_gfx_fill_ia_rs(&ver);
         qrs_hr = d12p_pso_open_rs(dev, &ver, &qrs, &r_stage);
      }
   }
   if (SUCCEEDED(qrs_hr) && qrs != NULL) {
      d12p_gfx_default_depth_stencil(&ds_bg);
      ds_bg.DepthEnable = TRUE;
      ds_bg.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
      ds_bg.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
      ds_test = ds_bg;
      ds_test.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
      pso_bg_hr = d12p_draw_pso_create(dev, qrs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL,
                                       &ds_bg, DXGI_FORMAT_D32_FLOAT, &pso_bg);
      if (SUCCEEDED(pso_bg_hr) && pso_bg == NULL)
         pso_bg_hr = E_FAIL;
      pso_test_hr = d12p_draw_pso_create(dev, qrs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                         D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout,
                                         NULL, &ds_test, DXGI_FORMAT_D32_FLOAT, &pso_test);
      if (SUCCEEDED(pso_test_hr) && pso_test == NULL)
         pso_test_hr = E_FAIL;
   } else if (SUCCEEDED(qrs_hr)) {
      qrs_hr = E_FAIL;
   }
   for (k = 0; k < 2; k++) {
      qbuf_hr[k] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, 8, D3D12_RESOURCE_FLAG_NONE,
                                      &qbuf[k]);
      rb_hr[k] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 8, D3D12_RESOURCE_FLAG_NONE,
                                    &rb[k]);
   }
   prefill_hr = d12p_pred_pattern_upload(dev, 8, 0xcdcdcdcdu, &prefill);
   memset(&qd, 0, sizeof(qd));
   qd.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
   qd.Count = 2;
   qd.NodeMask = 0;
   qheap_hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&heap);
   if (SUCCEEDED(draw_hr))
      built = d12p_pred_targets(dev, D12P_PRED_Q, t, why, sizeof(why));

   printf(D12P_PRED_TAG " a%u test=pred_occ stage=setup pass_hr=0x%08lx draw_hr=0x%08lx "
          "target_ok=%d depth_hr=0x%08lx vb_hr=0x%08lx qrs_hr=0x%08lx "
          "pso_bg_hr=0x%08lx pso_test_hr=0x%08lx qheap_hr=0x%08lx qbuf_hr=0x%08lx/0x%08lx\n",
          idx, (unsigned long)pass_hr, (unsigned long)draw_hr, target_ok,
          (unsigned long)depth_hr, (unsigned long)vb_hr, (unsigned long)qrs_hr,
          (unsigned long)pso_bg_hr, (unsigned long)pso_test_hr, (unsigned long)qheap_hr,
          (unsigned long)qbuf_hr[0], (unsigned long)qbuf_hr[1]);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(draw_hr))
      snprintf(why, sizeof(why), "reason=draw stage=%s hr=0x%08lx", d_stage, (unsigned long)draw_hr);
   else if (!target_ok || FAILED(depth_hr))
      snprintf(why, sizeof(why), "reason=query_target depth_hr=0x%08lx target_stage=%s",
               (unsigned long)depth_hr, stage);
   else if (!d12p_pso_container_ok(vs) || !d12p_pso_container_ok(ps))
      snprintf(why, sizeof(why), "reason=shader shader=gfx_input_vs,gfx_color_ps container missing");
   else if (FAILED(vb_hr))
      snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
   else if (FAILED(qrs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", r_stage, (unsigned long)qrs_hr);
   else if (FAILED(pso_bg_hr) || FAILED(pso_test_hr))
      snprintf(why, sizeof(why), "reason=pso bg=0x%08lx test=0x%08lx", (unsigned long)pso_bg_hr,
               (unsigned long)pso_test_hr);
   else if (FAILED(qheap_hr))
      snprintf(why, sizeof(why), "reason=query_heap hr=0x%08lx", (unsigned long)qheap_hr);
   else if (FAILED(qbuf_hr[0]) || FAILED(qbuf_hr[1]) || FAILED(rb_hr[0]) || FAILED(rb_hr[1]))
      snprintf(why, sizeof(why), "reason=query_buffer hr=0x%08lx", (unsigned long)qbuf_hr[0]);
   else if (FAILED(prefill_hr))
      snprintf(why, sizeof(why), "reason=prefill hr=0x%08lx", (unsigned long)prefill_hr);
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_occ", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_VERTEX_BUFFER_VIEW qvb = d12p_draw_vbv(vb, 12u * 20u, 20u);

      d12p_compute_transition(cl, q.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, depth.tex, D3D12_RESOURCE_STATE_COMMON,
                              D3D12_RESOURCE_STATE_DEPTH_WRITE);
      d12p_pred_target_begin(cl, &t[D12P_PRED_PAT], d12p_draw_clear_color);
      d12p_pred_target_begin(cl, &t[D12P_PRED_REF], d12p_draw_clear_color);
      d12p_pred_draw_begin(cl, &d);
      d12p_pred_draw_once(cl);

      for (k = 0; k < 2; k++) {
         const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;
         D3D12_VERTEX_BUFFER_VIEW qv = qvb;

         cl->lpVtbl->OMSetRenderTargets(cl, 1, &q.rtv, FALSE, &depth.dsv);
         cl->lpVtbl->ClearRenderTargetView(cl, q.rtv, d12p_draw_clear_color, 0, NULL);
         cl->lpVtbl->ClearDepthStencilView(cl, depth.dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, NULL);
         d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
         d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
         cl->lpVtbl->SetGraphicsRootSignature(cl, qrs);
         cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
         if (k == 0) {
            cl->lpVtbl->SetPipelineState(cl, pso_bg);
            cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &qv);
            cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
         }
         d12p_compute_transition(cl, qbuf[k], D3D12_RESOURCE_STATE_COMMON,
                                 D3D12_RESOURCE_STATE_COPY_DEST);
         cl->lpVtbl->CopyBufferRegion(cl, qbuf[k], 0, prefill, 0, 8);
         qv.BufferLocation += 6ull * 20ull;
         cl->lpVtbl->SetPipelineState(cl, pso_test);
         cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &qv);
         cl->lpVtbl->BeginQuery(cl, heap, D3D12_QUERY_TYPE_BINARY_OCCLUSION, k);
         cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
         cl->lpVtbl->EndQuery(cl, heap, D3D12_QUERY_TYPE_BINARY_OCCLUSION, k);
         cl->lpVtbl->ResolveQueryData(cl, heap, D3D12_QUERY_TYPE_BINARY_OCCLUSION, k, 1, qbuf[k], 0);
         d12p_compute_transition(cl, qbuf[k], D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_PREDICATION);
         d12p_pred_target_begin(cl, &t[slot], d12p_draw_clear_color);
         cl->lpVtbl->SetPredication(cl, qbuf[k], 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         d12p_pred_draw_begin(cl, &d);
         d12p_pred_draw_once(cl);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         d12p_compute_transition(cl, qbuf[k], D3D12_RESOURCE_STATE_PREDICATION,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, rb[k], 0, qbuf[k], 0, 8);
      }
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_copy_target(cl, &t[k], D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_pred_exec(dev, &pass, &run);
      ok = d12p_pred_run_ok(&run, why, sizeof(why));
      if (ok) {
         HRESULT hr = d12p_pred_rt_counts(t, &rp, &ap, &ar, &bp, &br, &judged);

         if (FAILED(hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "cmp_hr=0x%08lx", (unsigned long)hr);
         } else {
            ok = d12p_pred_verdict("target", 0, 1, rp, ap, ar, bp, br, why, sizeof(why));
         }
      }
      for (k = 0; k < 2 && ok; k++) {
         D3D12_RANGE all;
         void *p = NULL;

         all.Begin = 0;
         all.End = 8;
         if (SUCCEEDED(rb[k]->lpVtbl->Map(rb[k], 0, &all, &p)) && p != NULL) {
            memcpy(&occ[k], p, 8);
            rb[k]->lpVtbl->Unmap(rb[k], 0, NULL);
         } else {
            ok = 0;
            snprintf(why, sizeof(why), "reason=query readback map failed");
         }
      }
      printf(D12P_PRED_TAG " a%u test=pred_occ stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu judged=%u occ_occluded=%llu occ_visible=%llu ref_pat=%u a_pat=%u a_ref=%u "
             "b_pat=%u b_ref=%u removed=0x%08lx\n", idx, (unsigned long)run.close_hr,
             (unsigned long)run.cmd.fence_hr, (unsigned long)run.cmd.wait, judged,
             (unsigned long long)occ[0], (unsigned long long)occ[1], rp, ap, ar, bp, br,
             (unsigned long)run.removed);
      if (ok && occ[0] != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "occ_occluded=%llu want 0", (unsigned long long)occ[0]);
      }
      if (ok && occ[1] != 1) {
         ok = 0;
         snprintf(why, sizeof(why), "occ_visible=%llu want 1", (unsigned long long)occ[1]);
      }
      d12p_test("pred_occ", ok, ok ? "" : why);
   }

   for (k = 0; k < 2; k++) {
      if (rb[k] != NULL)
         rb[k]->lpVtbl->Release(rb[k]);
      if (qbuf[k] != NULL)
         qbuf[k]->lpVtbl->Release(qbuf[k]);
   }
   if (prefill != NULL)
      prefill->lpVtbl->Release(prefill);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (pso_test != NULL)
      pso_test->lpVtbl->Release(pso_test);
   if (pso_bg != NULL)
      pso_bg->lpVtbl->Release(pso_bg);
   if (qrs != NULL)
      qrs->lpVtbl->Release(qrs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_pred_draw_destroy(&d);
   d12p_draw_pass_destroy(&pass);
   d12p_draw_depth_destroy(&depth);
   d12p_pred_targets_destroy(&q, 1);
   d12p_pred_targets_destroy(t, D12P_PRED_Q);
}

/* ---- pred_uav ---------------------------------------------------------------- */

/* 计算着色器 pred_value_cs 把谓词写进 UAV，屏障 UNORDERED_ACCESS → PREDICATION 之后设
 * 谓词。NOT_EQUAL_ZERO：值 0（槽 A）执行、值 1（槽 B）跳过。 */
static void
d12p_pred_uav(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *cs = d12p_pred_find("pred_value_cs");
   D12P_DRAW_TARGET t[D12P_PRED_Q];
   D12P_PRED_DRAW d;
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   D3D12_ROOT_PARAMETER params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Resource *pb[2], *rb[2];
   const char *d_stage = "", *r_stage = "";
   char why[192] = "";
   HRESULT pass_hr, draw_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT pb_hr[2] = { E_FAIL, E_FAIL }, rb_hr[2] = { E_FAIL, E_FAIL };
   UINT64 values[2] = { 0xffffffffffffffffull, 0xffffffffffffffffull };
   unsigned rp = 0, ap = 0, ar = 0, bp = 0, br = 0, judged = 0;
   int ok = 1, built = 1;
   unsigned k;

   memset(t, 0, sizeof(t));
   memset(&d, 0, sizeof(d));
   memset(&pass, 0, sizeof(pass));
   memset(pb, 0, sizeof(pb));
   memset(rb, 0, sizeof(rb));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   draw_hr = d12p_pred_draw_create(dev, &d, &d_stage);
   if (d12p_pso_container_ok(cs)) {
      d12p_pso_bind_desc(params, 2u, 0, 1, 2u, &ver);
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &r_stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_pso_open_cs(dev, rs, cs, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }
   for (k = 0; k < 2; k++) {
      pb_hr[k] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, 8,
                                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &pb[k]);
      rb_hr[k] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 8, D3D12_RESOURCE_FLAG_NONE,
                                    &rb[k]);
   }
   if (SUCCEEDED(draw_hr) && SUCCEEDED(pso_hr))
      built = d12p_pred_targets(dev, D12P_PRED_Q, t, why, sizeof(why));

   printf(D12P_PRED_TAG " a%u test=pred_uav stage=setup pass_hr=0x%08lx draw_hr=0x%08lx cs=%s "
          "rs_hr=0x%08lx pso_hr=0x%08lx pred_buffer_hr=0x%08lx/0x%08lx cs_name=pred_value_cs\n",
          idx, (unsigned long)pass_hr, (unsigned long)draw_hr,
          d12p_pso_container_ok(cs) ? "ok" : "missing", (unsigned long)rs_hr, (unsigned long)pso_hr,
          (unsigned long)pb_hr[0], (unsigned long)pb_hr[1]);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(draw_hr))
      snprintf(why, sizeof(why), "reason=draw stage=%s hr=0x%08lx", d_stage, (unsigned long)draw_hr);
   else if (!d12p_pso_container_ok(cs))
      snprintf(why, sizeof(why), "reason=shader shader=pred_value_cs container missing");
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", r_stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=cs_pso hr=0x%08lx", (unsigned long)pso_hr);
   else if (FAILED(pb_hr[0]) || FAILED(pb_hr[1]))
      snprintf(why, sizeof(why), "reason=predicate_buffer hr=0x%08lx/0x%08lx",
               (unsigned long)pb_hr[0], (unsigned long)pb_hr[1]);
   else if (FAILED(rb_hr[0]) || FAILED(rb_hr[1]))
      snprintf(why, sizeof(why), "reason=readback hr=0x%08lx/0x%08lx", (unsigned long)rb_hr[0],
               (unsigned long)rb_hr[1]);
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_uav", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_pred_target_begin(cl, &t[D12P_PRED_PAT], d12p_draw_clear_color);
      d12p_pred_target_begin(cl, &t[D12P_PRED_REF], d12p_draw_clear_color);
      d12p_pred_draw_begin(cl, &d);
      d12p_pred_draw_once(cl);
      for (k = 0; k < 2; k++) {
         const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;
         UINT words[2];
         D3D12_RESOURCE_BARRIER bar;

         words[0] = k == 0 ? 0u : 1u;
         words[1] = 0u;
         d12p_compute_transition(cl, pb[k], D3D12_RESOURCE_STATE_COMMON,
                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         cl->lpVtbl->SetComputeRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso);
         cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0, 2, words, 0);
         cl->lpVtbl->SetComputeRootUnorderedAccessView(
            cl, 1, pb[k]->lpVtbl->GetGPUVirtualAddress(pb[k]));
         cl->lpVtbl->Dispatch(cl, 1, 1, 1);
         memset(&bar, 0, sizeof(bar));
         bar.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
         bar.UAV.pResource = pb[k];
         cl->lpVtbl->ResourceBarrier(cl, 1, &bar);
         d12p_compute_transition(cl, pb[k], D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                 D3D12_RESOURCE_STATE_PREDICATION);
         d12p_pred_target_begin(cl, &t[slot], d12p_draw_clear_color);
         cl->lpVtbl->SetPredication(cl, pb[k], 0, D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
         d12p_pred_draw_begin(cl, &d);
         d12p_pred_draw_once(cl);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         d12p_compute_transition(cl, pb[k], D3D12_RESOURCE_STATE_PREDICATION,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, rb[k], 0, pb[k], 0, 8);
      }
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_copy_target(cl, &t[k], D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_pred_exec(dev, &pass, &run);
      ok = d12p_pred_run_ok(&run, why, sizeof(why));
      if (ok) {
         HRESULT hr = d12p_pred_rt_counts(t, &rp, &ap, &ar, &bp, &br, &judged);

         if (FAILED(hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "cmp_hr=0x%08lx", (unsigned long)hr);
         } else {
            ok = d12p_pred_verdict("target", 1, 0, rp, ap, ar, bp, br, why, sizeof(why));
         }
      }
      for (k = 0; k < 2 && ok; k++) {
         D3D12_RANGE all;
         void *p = NULL;

         all.Begin = 0;
         all.End = 8;
         if (SUCCEEDED(rb[k]->lpVtbl->Map(rb[k], 0, &all, &p)) && p != NULL) {
            memcpy(&values[k], p, 8);
            rb[k]->lpVtbl->Unmap(rb[k], 0, NULL);
         } else {
            ok = 0;
            snprintf(why, sizeof(why), "reason=uav readback map failed");
         }
      }
      printf(D12P_PRED_TAG " a%u test=pred_uav stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu judged=%u uav_zero=%llu uav_one=%llu ref_pat=%u a_pat=%u a_ref=%u "
             "b_pat=%u b_ref=%u removed=0x%08lx\n", idx, (unsigned long)run.close_hr,
             (unsigned long)run.cmd.fence_hr, (unsigned long)run.cmd.wait, judged,
             (unsigned long long)values[0], (unsigned long long)values[1], rp, ap, ar, bp, br,
             (unsigned long)run.removed);
      d12p_test("pred_uav", ok, ok ? "" : why);
   }

   for (k = 0; k < 2; k++) {
      if (rb[k] != NULL)
         rb[k]->lpVtbl->Release(rb[k]);
      if (pb[k] != NULL)
         pb[k]->lpVtbl->Release(pb[k]);
   }
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_pred_draw_destroy(&d);
   d12p_draw_pass_destroy(&pass);
   d12p_pred_targets_destroy(t, D12P_PRED_Q);
}

/* ---- pred_so ----------------------------------------------------------------- */

/* 流输出统计查询 → 解析 → pred_so_cs 比较写入数与所需数写 64 位布尔 → SetPredication
 * (NOT_EQUAL_ZERO)。第一段的流输出缓冲只装得下一个点，四个点溢出（跳过）；第二段装得下
 * 四个点（执行）。SO_STATISTICS 查询堆或流输出管线状态建不出时 SKIP。 */
static void
d12p_pred_so(unsigned idx, ID3D12Device *dev)
{
   static const UINT payload[2] = { 8u, 64u };
   D12P_DRAW_TARGET t[D12P_PRED_Q];
   D12P_PRED_DRAW d;
   D12P_DRAW_PASS pass;
   D12P_PRED_RUN run;
   D3D12_QUERY_HEAP_DESC qd;
   D3D12_SO_DECLARATION_ENTRY entry;
   D3D12_GRAPHICS_PIPELINE_STATE_DESC pdesc;
   D3D12_ROOT_PARAMETER params[4];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12QueryHeap *heap = NULL;
   ID3D12RootSignature *srs = NULL;
   ID3D12RootSignature *so_gfx_rs = NULL;
   ID3D12PipelineState *so_pso = NULL;
   ID3D12PipelineState *so_gfx_pso = NULL;
   ID3D12Resource *sobuf[2], *stats[2], *predb[2], *rb_stats[2], *rb_pred[2], *rb_so[2];
   ID3D12Resource *sob_zero = NULL;
   const struct d12p_pso_dxil *cs = d12p_pred_find("pred_so_cs");
   const struct d12p_pso_dxil *vs = d12p_draw_find("draw_inst_vs");
   const char *d_stage = "", *r_stage = "";
   char why[192] = "";
   HRESULT pass_hr, draw_hr = E_FAIL, heap_hr = E_FAIL;
   HRESULT rs_cs_hr = E_FAIL, pso_cs_hr = E_FAIL, rs_gfx_hr = E_FAIL, pso_gfx_hr = E_FAIL;
   HRESULT so_hr[2] = { E_FAIL, E_FAIL }, st_hr[2] = { E_FAIL, E_FAIL }, pr_hr[2] = { E_FAIL, E_FAIL };
   HRESULT rbs_hr[2] = { E_FAIL, E_FAIL }, rbp_hr[2] = { E_FAIL, E_FAIL };
   HRESULT sob_hr = E_FAIL;
   UINT64 written[2] = { 0, 0 }, needed[2] = { 0, 0 };
   UINT so_filled[2] = { 0, 0 }, so_first[2] = { 0, 0 };
   UINT pred_out[2] = { 0, 0 }, so_seen[2] = { 0, 0 }, so_need[2] = { 0, 0 };
   unsigned rp = 0, ap = 0, ar = 0, bp = 0, br = 0, judged = 0;
   int ok = 1, built = 1;
   unsigned k;

   memset(t, 0, sizeof(t));
   memset(&d, 0, sizeof(d));
   memset(&pass, 0, sizeof(pass));
   memset(sobuf, 0, sizeof(sobuf));
   memset(stats, 0, sizeof(stats));
   memset(predb, 0, sizeof(predb));
   memset(rb_stats, 0, sizeof(rb_stats));
   memset(rb_pred, 0, sizeof(rb_pred));
   memset(rb_so, 0, sizeof(rb_so));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   draw_hr = d12p_pred_draw_create(dev, &d, &d_stage);
   for (k = 0; k < 2; k++) {
      so_hr[k] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, payload[k] + 4u,
                                    D3D12_RESOURCE_FLAG_NONE, &sobuf[k]);
      st_hr[k] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, sizeof(D3D12_QUERY_DATA_SO_STATISTICS),
                                    D3D12_RESOURCE_FLAG_NONE, &stats[k]);
      pr_hr[k] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, 32,
                                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &predb[k]);
      rbs_hr[k] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK,
                                     sizeof(D3D12_QUERY_DATA_SO_STATISTICS), D3D12_RESOURCE_FLAG_NONE,
                                     &rb_stats[k]);
      rbp_hr[k] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 32, D3D12_RESOURCE_FLAG_NONE,
                                     &rb_pred[k]);
      if (SUCCEEDED(rbp_hr[k])) {
         const HRESULT h = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 72,
                                              D3D12_RESOURCE_FLAG_NONE, &rb_so[k]);

         if (FAILED(h))
            rbp_hr[k] = h;
      }
   }
   if (d12p_pso_container_ok(cs)) {
      memset(params, 0, sizeof(params));
      /* 参数 0：两个根常量（BufferFilledSize 的偏移、本次绘制应写入的字节数）；
       * 参数 1、2：两份根 SRV（流输出统计、流输出缓冲）；参数 3：根 UAV（谓词）。 */
      params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
      params[0].Constants.ShaderRegister = 0;
      params[0].Constants.RegisterSpace = 0;
      params[0].Constants.Num32BitValues = 2;
      params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
      params[1].Descriptor.ShaderRegister = 0;
      params[1].Descriptor.RegisterSpace = 0;
      params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
      params[2].Descriptor.ShaderRegister = 1;
      params[2].Descriptor.RegisterSpace = 0;
      params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
      params[3].Descriptor.ShaderRegister = 0;
      params[3].Descriptor.RegisterSpace = 0;
      params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      memset(&ver, 0, sizeof(ver));
      ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
      ver.Desc_1_0.NumParameters = 4;
      ver.Desc_1_0.pParameters = params;
      ver.Desc_1_0.NumStaticSamplers = 0;
      ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
      r_stage = "so_cs_rs";
      rs_cs_hr = d12p_pso_open_rs(dev, &ver, &srs, &r_stage);
      if (SUCCEEDED(rs_cs_hr) && srs != NULL) {
         r_stage = "so_cs_pso";
         pso_cs_hr = d12p_pso_open_cs(dev, srs, cs, &so_pso);
         if (SUCCEEDED(pso_cs_hr) && so_pso == NULL)
            pso_cs_hr = E_FAIL;
      } else if (SUCCEEDED(rs_cs_hr)) {
         rs_cs_hr = E_FAIL;
      }
   }
   /* 流输出管线状态：只有顶点段、无渲染目标、点拓扑、流送光栅化。
    * 根签名要带 ALLOW_STREAM_OUTPUT，否则建立时回 E_INVALIDARG（电脑上 WARP 实测）。 */
   memset(&entry, 0, sizeof(entry));
   entry.Stream = 0;
   entry.SemanticName = "TEXCOORD";
   entry.SemanticIndex = 0;
   entry.StartComponent = 0;
   entry.ComponentCount = 2;
   entry.OutputSlot = 0;
   memset(&pdesc, 0, sizeof(pdesc));
   sob_hr = d12p_pred_pattern_upload(dev, 72, 0u, &sob_zero);
   if (d12p_pso_container_ok(vs)) {
      d12p_pso_fill_empty(&ver);
      ver.Desc_1_2.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                           D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT;
      r_stage = "so_gfx_rs";
      rs_gfx_hr = d12p_pso_open_rs(dev, &ver, &so_gfx_rs, &r_stage);
   }
   if (SUCCEEDED(rs_gfx_hr) && so_gfx_rs != NULL) {
      pdesc.pRootSignature = so_gfx_rs;
      pdesc.VS.pShaderBytecode = vs->bytes;
      pdesc.VS.BytecodeLength = vs->size;
      d12p_gfx_default_blend(&pdesc.BlendState);
      d12p_gfx_default_rasterizer(&pdesc.RasterizerState);
      d12p_gfx_default_depth_stencil(&pdesc.DepthStencilState);
      pdesc.SampleMask = 0;
      pdesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
      pdesc.NumRenderTargets = 0;
      pdesc.DSVFormat = DXGI_FORMAT_UNKNOWN;
      pdesc.SampleDesc.Count = 1;
      pdesc.NodeMask = 0;
      pdesc.InputLayout = d12p_indir_layout;
      pdesc.StreamOutput.NumEntries = 1;
      pdesc.StreamOutput.pSODeclaration = &entry;
      pdesc.StreamOutput.RasterizedStream = 0;
      pdesc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
      r_stage = "so_gfx_pso";
      pso_gfx_hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &pdesc, &IID_ID3D12PipelineState,
                                                            (void **)&so_gfx_pso);
      if (SUCCEEDED(pso_gfx_hr) && so_gfx_pso == NULL)
         pso_gfx_hr = E_FAIL;
   }
   memset(&qd, 0, sizeof(qd));
   qd.Type = D3D12_QUERY_HEAP_TYPE_SO_STATISTICS;
   qd.Count = 2;
   qd.NodeMask = 0;
   heap_hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&heap);
   if (SUCCEEDED(draw_hr) && SUCCEEDED(pso_cs_hr) && SUCCEEDED(pso_gfx_hr) && SUCCEEDED(heap_hr))
      built = d12p_pred_targets(dev, D12P_PRED_Q, t, why, sizeof(why));

   printf(D12P_PRED_TAG " a%u test=pred_so stage=setup pass_hr=0x%08lx draw_hr=0x%08lx cs=%s "
          "so_cs_rs_hr=0x%08lx so_cs_pso_hr=0x%08lx so_gfx_rs_hr=0x%08lx "
          "so_gfx_pso_hr=0x%08lx qheap_hr=0x%08lx points=%u vertex_bytes=%u payload=8,64\n",
          idx, (unsigned long)pass_hr, (unsigned long)draw_hr,
          d12p_pso_container_ok(cs) ? "ok" : "missing", (unsigned long)rs_cs_hr,
          (unsigned long)pso_cs_hr, (unsigned long)rs_gfx_hr, (unsigned long)pso_gfx_hr,
          (unsigned long)heap_hr, D12P_PRED_SO_POINTS, D12P_PRED_SO_VERTEX_BYTES);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(draw_hr))
      snprintf(why, sizeof(why), "reason=draw stage=%s hr=0x%08lx", d_stage, (unsigned long)draw_hr);
   else if (!d12p_pso_container_ok(cs))
      snprintf(why, sizeof(why), "reason=shader shader=pred_so_cs container missing");
   else if (!d12p_pso_container_ok(vs))
      snprintf(why, sizeof(why), "reason=shader shader=draw_inst_vs container missing");
   else if (FAILED(rs_cs_hr) || srs == NULL)
      snprintf(why, sizeof(why), "reason=so_cs_root_signature hr=0x%08lx", (unsigned long)rs_cs_hr);
   else if (FAILED(pso_cs_hr) || so_pso == NULL)
      snprintf(why, sizeof(why), "reason=so_cs_pipeline_state hr=0x%08lx", (unsigned long)pso_cs_hr);
   else if (FAILED(heap_hr) || heap == NULL)
      snprintf(why, sizeof(why), "reason=so_statistics_heap object=query_heap hr=0x%08lx",
               (unsigned long)heap_hr);
   else if (FAILED(rs_gfx_hr) || so_gfx_rs == NULL)
      snprintf(why, sizeof(why), "reason=so_statistics_heap object=root_signature hr=0x%08lx",
               (unsigned long)rs_gfx_hr);
   else if (FAILED(pso_gfx_hr) || so_gfx_pso == NULL)
      snprintf(why, sizeof(why), "reason=so_statistics_heap object=pipeline_state hr=0x%08lx",
               (unsigned long)pso_gfx_hr);
   else if (FAILED(so_hr[0]) || FAILED(so_hr[1]) || FAILED(st_hr[0]) || FAILED(st_hr[1]) ||
            FAILED(pr_hr[0]) || FAILED(pr_hr[1]))
      snprintf(why, sizeof(why), "reason=so_buffers hr=0x%08lx/0x%08lx/0x%08lx",
               (unsigned long)so_hr[0], (unsigned long)st_hr[0], (unsigned long)pr_hr[0]);
   else if (FAILED(rbs_hr[0]) || FAILED(rbs_hr[1]) || FAILED(rbp_hr[0]) || FAILED(rbp_hr[1]))
      snprintf(why, sizeof(why), "reason=so_readback hr=0x%08lx/0x%08lx",
               (unsigned long)rbs_hr[0], (unsigned long)rbp_hr[0]);
   else if (FAILED(sob_hr))
      snprintf(why, sizeof(why), "reason=so_zero hr=0x%08lx", (unsigned long)sob_hr);
   ok = built && why[0] == '\0';
   if (!ok) {
      d12p_pred_skip("pred_so", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_pred_target_begin(cl, &t[D12P_PRED_PAT], d12p_draw_clear_color);
      d12p_pred_target_begin(cl, &t[D12P_PRED_REF], d12p_draw_clear_color);
      d12p_pred_draw_begin(cl, &d);
      d12p_pred_draw_once(cl);
      for (k = 0; k < 2; k++) {
         const unsigned slot = k == 0 ? D12P_PRED_A : D12P_PRED_B;
         D3D12_STREAM_OUTPUT_BUFFER_VIEW view;
         D3D12_RESOURCE_BARRIER bar;

         d12p_compute_transition(cl, sobuf[k], D3D12_RESOURCE_STATE_COMMON,
                                 D3D12_RESOURCE_STATE_COPY_DEST);
         cl->lpVtbl->CopyBufferRegion(cl, sobuf[k], 0, sob_zero, 0, payload[k] + 4u);
         d12p_compute_transition(cl, sobuf[k], D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_STREAM_OUT);
         memset(&view, 0, sizeof(view));
         view.BufferLocation = sobuf[k]->lpVtbl->GetGPUVirtualAddress(sobuf[k]);
         view.SizeInBytes = payload[k];
         view.BufferFilledSizeLocation = view.BufferLocation + payload[k];
         cl->lpVtbl->SetPipelineState(cl, so_gfx_pso);
         cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
         cl->lpVtbl->IASetVertexBuffers(cl, 0, 2, d.vbv);
         cl->lpVtbl->SOSetTargets(cl, 0, 1, &view);
         d12p_compute_transition(cl, stats[k], D3D12_RESOURCE_STATE_COMMON,
                                 D3D12_RESOURCE_STATE_COPY_DEST);
         cl->lpVtbl->BeginQuery(cl, heap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, k);
         cl->lpVtbl->DrawInstanced(cl, D12P_PRED_SO_POINTS, 1, 0, 0);
         cl->lpVtbl->EndQuery(cl, heap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, k);
         cl->lpVtbl->SOSetTargets(cl, 0, 0, NULL);
         d12p_compute_transition(cl, sobuf[k], D3D12_RESOURCE_STATE_STREAM_OUT,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, rb_so[k], 0, sobuf[k], 0, payload[k] + 4u);
         cl->lpVtbl->ResolveQueryData(cl, heap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, k, 1,
                                      stats[k], 0);
         d12p_compute_transition(cl, stats[k], D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
         d12p_compute_transition(cl, sobuf[k], D3D12_RESOURCE_STATE_COPY_SOURCE,
                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
         d12p_compute_transition(cl, predb[k], D3D12_RESOURCE_STATE_COMMON,
                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         {
            const UINT words[2] = { payload[k], D12P_PRED_SO_NEEDED };

            cl->lpVtbl->SetComputeRootSignature(cl, srs);
            cl->lpVtbl->SetPipelineState(cl, so_pso);
            cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0, 2, words, 0);
            cl->lpVtbl->SetComputeRootShaderResourceView(
               cl, 1, stats[k]->lpVtbl->GetGPUVirtualAddress(stats[k]));
            cl->lpVtbl->SetComputeRootShaderResourceView(
               cl, 2, sobuf[k]->lpVtbl->GetGPUVirtualAddress(sobuf[k]));
            cl->lpVtbl->SetComputeRootUnorderedAccessView(
               cl, 3, predb[k]->lpVtbl->GetGPUVirtualAddress(predb[k]));
         }
         cl->lpVtbl->Dispatch(cl, 1, 1, 1);
         memset(&bar, 0, sizeof(bar));
         bar.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
         bar.UAV.pResource = predb[k];
         cl->lpVtbl->ResourceBarrier(cl, 1, &bar);
         d12p_compute_transition(cl, predb[k], D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                 D3D12_RESOURCE_STATE_PREDICATION);
         d12p_pred_target_begin(cl, &t[slot], d12p_draw_clear_color);
         cl->lpVtbl->SetPredication(cl, predb[k], 0, D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
         d12p_pred_draw_begin(cl, &d);
         d12p_pred_draw_once(cl);
         cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
         d12p_compute_transition(cl, predb[k], D3D12_RESOURCE_STATE_PREDICATION,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, rb_pred[k], 0, predb[k], 0, 32);
         d12p_compute_transition(cl, stats[k], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, rb_stats[k], 0, stats[k], 0,
                                      sizeof(D3D12_QUERY_DATA_SO_STATISTICS));
      }
      for (k = 0; k < D12P_PRED_Q; k++)
         d12p_pred_copy_target(cl, &t[k], D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_pred_exec(dev, &pass, &run);
      ok = d12p_pred_run_ok(&run, why, sizeof(why));
      if (ok) {
         HRESULT hr = d12p_pred_rt_counts(t, &rp, &ap, &ar, &bp, &br, &judged);

         if (FAILED(hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "cmp_hr=0x%08lx", (unsigned long)hr);
         } else {
            ok = d12p_pred_verdict("target", 0, 1, rp, ap, ar, bp, br, why, sizeof(why));
         }
      }
      for (k = 0; k < 2 && ok; k++) {
         D3D12_RANGE all;
         void *p = NULL;

         all.Begin = 0;
         all.End = sizeof(D3D12_QUERY_DATA_SO_STATISTICS);
         if (SUCCEEDED(rb_stats[k]->lpVtbl->Map(rb_stats[k], 0, &all, &p)) && p != NULL) {
            const D3D12_QUERY_DATA_SO_STATISTICS *st = (const D3D12_QUERY_DATA_SO_STATISTICS *)p;

            written[k] = st->NumPrimitivesWritten;
            needed[k] = st->PrimitivesStorageNeeded;
            rb_stats[k]->lpVtbl->Unmap(rb_stats[k], 0, NULL);
         } else {
            ok = 0;
            snprintf(why, sizeof(why), "reason=stats readback map failed");
         }
      }
      for (k = 0; k < 2; k++) {
         D3D12_RANGE all;
         void *p = NULL;

         all.Begin = 0;
         all.End = 72;
         if (SUCCEEDED(rb_so[k]->lpVtbl->Map(rb_so[k], 0, &all, &p)) && p != NULL) {
            const UINT *d = (const UINT *)p;

            so_filled[k] = d[payload[k] / 4u];
            so_first[k] = d[0];
            rb_so[k]->lpVtbl->Unmap(rb_so[k], 0, NULL);
         }
      }
      for (k = 0; k < 2; k++) {
         D3D12_RANGE all;
         void *p = NULL;

         all.Begin = 0;
         all.End = 32;
         if (SUCCEEDED(rb_pred[k]->lpVtbl->Map(rb_pred[k], 0, &all, &p)) && p != NULL) {
            const UINT *d = (const UINT *)p;

            pred_out[k] = d[0];
            so_seen[k] = d[2];
            so_need[k] = d[3];
            rb_pred[k]->lpVtbl->Unmap(rb_pred[k], 0, NULL);
         }
      }
      printf(D12P_PRED_TAG " a%u test=pred_so stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu judged=%u overflow_written=%llu overflow_needed=%llu fit_written=%llu "
             "fit_needed=%llu so_filled=%u,%u so_first=0x%08x,0x%08x pred=%u,%u seen_filled=%u,%u "
             "seen_needed_bytes=%u,%u ref_pat=%u a_pat=%u a_ref=%u b_pat=%u b_ref=%u "
             "removed=0x%08lx\n",
             idx, (unsigned long)run.close_hr, (unsigned long)run.cmd.fence_hr,
             (unsigned long)run.cmd.wait, judged, (unsigned long long)written[0],
             (unsigned long long)needed[0], (unsigned long long)written[1],
             (unsigned long long)needed[1], so_filled[0], so_filled[1], so_first[0], so_first[1],
             pred_out[0], pred_out[1], so_seen[0], so_seen[1], so_need[0], so_need[1], rp, ap, ar,
             bp, br, (unsigned long)run.removed);
      if (ok && written[0] >= needed[0]) {
         ok = 0;
         snprintf(why, sizeof(why), "overflow case wrote %llu of %llu (no overflow)",
                  (unsigned long long)written[0], (unsigned long long)needed[0]);
      }
      d12p_test("pred_so", ok, ok ? "" : why);
   }

   for (k = 0; k < 2; k++) {
      if (rb_pred[k] != NULL)
         rb_pred[k]->lpVtbl->Release(rb_pred[k]);
      if (rb_so[k] != NULL)
         rb_so[k]->lpVtbl->Release(rb_so[k]);
      if (rb_stats[k] != NULL)
         rb_stats[k]->lpVtbl->Release(rb_stats[k]);
      if (predb[k] != NULL)
         predb[k]->lpVtbl->Release(predb[k]);
      if (stats[k] != NULL)
         stats[k]->lpVtbl->Release(stats[k]);
      if (sobuf[k] != NULL)
         sobuf[k]->lpVtbl->Release(sobuf[k]);
   }
   if (so_pso != NULL)
      so_pso->lpVtbl->Release(so_pso);
   if (so_gfx_pso != NULL)
      so_gfx_pso->lpVtbl->Release(so_gfx_pso);
   if (so_gfx_rs != NULL)
      so_gfx_rs->lpVtbl->Release(so_gfx_rs);
   if (srs != NULL)
      srs->lpVtbl->Release(srs);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (sob_zero != NULL)
      sob_zero->lpVtbl->Release(sob_zero);
   d12p_pred_draw_destroy(&d);
   d12p_draw_pass_destroy(&pass);
   d12p_pred_targets_destroy(t, D12P_PRED_Q);
}

/* -pred 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_pred_tests[] = {
   { "pred_draw", d12p_pred_draw, NULL },
   { "pred_dispatch", d12p_pred_dispatch, NULL },
   { "pred_indirect", d12p_pred_indirect, NULL },
   { "pred_copy", d12p_pred_copy, NULL },
   { "pred_clear", d12p_pred_clear, NULL },
   { "pred_resolve", d12p_pred_resolve, NULL },
   { "pred_snap", d12p_pred_snap, NULL },
   { "pred_occ", d12p_pred_occ, NULL },
   { "pred_uav", d12p_pred_uav, NULL },
   { "pred_so", d12p_pred_so, NULL },
   { "pred_bundle", d12p_pred_bundle, NULL },
   { "pred_query", d12p_pred_query, NULL },
   { "pred_lists", d12p_pred_lists, NULL },
};
static const D12P_GROUP d12p_pred_group = {
   d12p_pred_tests, (unsigned)(sizeof(d12p_pred_tests) / sizeof(d12p_pred_tests[0])), NULL,
};

#endif

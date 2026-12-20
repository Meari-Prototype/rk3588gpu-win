/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_istat.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -istat 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_pred.h 之后包含一次，不单独编译。用 -indir 组的
 * 判定（d12p_test）、一对渲染目标的建立与释放（d12p_indir_pairs_create、
 * d12p_indir_pairs_destroy、D12P_INDIR_PAIR）、录制一张目标的开头（d12p_indir_begin）
 * 与参数缓冲的排布（d12p_indir_args_pack），以及 -draw 组的上传与视图
 * （d12p_draw_upload、d12p_draw_vbv）、渲染目标与命令列表（d12p_draw_pass_create、
 * d12p_draw_pass_destroy、d12p_draw_copy）、管线状态（d12p_draw_pso_create 的缺省状态，
 * 见 d12p_gfx_default_blend 等）、根签名与计算管线（d12p_pso_open_rs、d12p_pso_open_cs）、
 * 容器核对（d12p_pso_container_ok）、整资源转换（d12p_compute_transition）、执行等待
 * （d12p_cmd_execute_wait、d12p_cmd_stage_why）、缓冲（d12p_buffer_create）与着色器查表
 * （d12p_gfx_find、d12p_draw_find）。子测试由图形组共用的运行器 d12p_gfx_run_group 运行，
 * 设备建在 11_0 上，整组 SKIP 的规则与 -draw 相同。
 *
 * 每一项把同一组命令做两遍：一遍逐个直接调 DrawInstanced、DrawIndexedInstanced 或
 * Dispatch，另一遍把命令装进参数缓冲、用一次 ExecuteIndirect 执行（计算的一项两遍都写
 * 缓冲）。图形的各项两遍录进同一张命令列表的两张离屏渲染目标，执行一次之后把两张回读
 * 缓冲逐像素比对，判据是两遍逐像素相同（mismatch=0）且间接一遍画出的像素不是整张的清除
 * 色（drawn>0）。计算的一项把两遍的输出与按参数算出的期望逐双字比对。
 *
 * 参数按 DirectX 规范（IndirectDrawing.md）：根常量 4 字节一个，根视图 8 字节，顶点缓冲
 * 视图 16 字节（地址、大小、步长），索引缓冲视图 16 字节（地址、大小、格式），绘制 16
 * 字节，带索引绘制 20 字节，派发 12 字节。递增常量不占参数缓冲的任何字节，它的值由运行时
 * 按命令序号写进根常量。
 *
 * 子测试：
 *   istat_const    [CONSTANT(rp0, dest0, num2), DRAW]，步长 24、四条命令；每条命令的两个
 *                  根常量是四边形的位移。
 *   istat_views    [CBV(rp1), SRV(rp2), DRAW_INDEXED]，每条命令的常量缓冲地址加不同的 256
 *                  字节偏移、SRV 指向不同的颜色；rp0 是一份不读取的根常量。
 *   istat_vb       [VB(slot0), VB(slot1), DRAW]，槽 0 的步长在两条命令间不同（12 与 20，
 *                  后者带 8 字节填充），第三条命令槽 1 的地址为 0（直接一遍用空视图；WARP
 *                  上换成全零缓冲，原因见该子测试的注释）。
 *   istat_ib       [IB, DRAW_INDEXED]，两条命令交替用 R16_UINT 与 R32_UINT 的索引缓冲。
 *   istat_count    [CONSTANT, DRAW]，MaxCommandCount 4，计数 0、2、9 各一次，分别画 0、2、
 *                  4 条。
 *   istat_gpu      参数（含根常量）由计算着色器 istat_args_cs 写进 UAV，屏障
 *                  UNORDERED_ACCESS → INDIRECT_ARGUMENT 之后执行。
 *   istat_incr     [INCREMENTING_CONSTANT(rp0, dest2), DRAW]，着色器按这个常量选位移；
 *                  设备的 D3D12_FEATURE_D3D12_OPTIONS21 报 1_0 时整项 SKIP。
 *   istat_compute  计算签名 [UAV(rp0), CONSTANT(rp1, dest0, num2), DISPATCH]，四条命令各把
 *                  自己的两个常量写进自己的根 UAV 地址；读回与按参数算出的期望逐字相同。
 *   istat_reset    执行一次 [CONSTANT, DRAW] 之后不设常量直接画一次，结果与"常量设为 0 的
 *                  直接绘制"相同。执行的那条命令把四边形移出裁剪空间，因此只有运行时把
 *                  根常量复位成 0 时后一次绘制才落在目标里。
 *   istat_gs       带直通几何着色器的管线状态与线框管线状态各一遍，签名
 *                  [CONSTANT, IB, DRAW_INDEXED]。
 *   istat_instance 槽 1 是逐实例数据，签名 [VB(slot1), DRAW]，每条命令的
 *                  StartInstanceLocation 非 0 且槽 1 的步长不同。
 *
 * 全部离屏，不建窗口、不在屏幕上绘制。
 */
#ifndef D12PROBE_ISTAT_H
#define D12PROBE_ISTAT_H

#include "d3d12probe_istat_dxil.h"

/* 明细行的前缀 */
#define D12P_ISTAT_TAG "D12P-ISTAT"

/* 本组自带的着色器（由 -Set istat 生成） */
static const struct d12p_pso_dxil *
d12p_istat_find(const char *name)
{
   for (unsigned i = 0; i < d12p_istat_dxil_count; i++) {
      if (strcmp(d12p_istat_dxil_table[i].name, name) == 0)
         return &d12p_istat_dxil_table[i];
   }
   return NULL;
}

/* ---- 几何 -------------------------------------------------------------------
 * 位置沿用 -indir 的四个四边形（每个六个顶点、每顶点 12 字节）。槽 0 的步长为 20 时用同
 * 位置、每顶点 20 字节（12 字节位置加 8 字节填充）的一份。
 * 32 位索引与 16 位索引指向同一组顶点序号。 */
static const unsigned d12p_istat_indices32[6] = { 0u, 1u, 2u, 3u, 4u, 5u };

/* 逐实例偏移的两份：每项 8 字节，以及每项 16 字节（后 8 字节是填充）。两份的取值相同，
 * 因此两条命令画出同一个四边形。 */
static const float d12p_istat_inst16[4][4] = {
   { 0.0f, 0.0f, 0.0f, 0.0f }, { -0.4f, 0.0f, 0.0f, 0.0f },
   { 0.4f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.6f, 0.0f, 0.0f },
};

/* 根视图那一项的位移与颜色，各四条命令。四个位移互不相同，四个颜色也互不相同。 */
static const float d12p_istat_view_offsets[4][2] = {
   { 0.0f, 0.0f }, { -0.45f, -0.45f }, { 0.45f, -0.45f }, { 0.0f, 0.45f },
};

static const float d12p_istat_view_colors[4][4] = {
   { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f, 1.0f },
   { 0.0f, 0.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 0.0f, 1.0f },
};

/* 根视图的地址按 256 字节对齐，四个颜色与四个位移各占一段 */
#define D12P_ISTAT_SLOT_BYTES 256u

/* 一条 [CONSTANT(dest0, num2), DRAW] 命令：两个双字的根常量在前，DRAW 参数在后，
 * 共 24 字节，与 DirectX 规范的紧密排布一致。 */
typedef struct D12P_ISTAT_CMD {
   float disp[2];
   D3D12_DRAW_ARGUMENTS draw;
} D12P_ISTAT_CMD;

/* 一条 [VB(slot0), VB(slot1), DRAW] 命令：两块顶点缓冲视图各 16 字节，绘制参数 16 字节，
 * 共 48 字节。 */
typedef struct D12P_ISTAT_VB_ARG {
   D3D12_VERTEX_BUFFER_VIEW vb[2];
   D3D12_DRAW_ARGUMENTS draw;
} D12P_ISTAT_VB_ARG;

/* 一条 [INCREMENTING_CONSTANT(rp0, dest2), DRAW] 命令：参数缓冲里只有绘制参数 16 字节。
 * 递增常量不占参数缓冲（DirectX 规范 IndirectDrawing.md："doesn't occupy any argument
 * buffer space"），它的值由运行时按命令序号写进根常量。 */
typedef struct D12P_ISTAT_INCR_ARG {
   D3D12_DRAW_ARGUMENTS draw;
} D12P_ISTAT_INCR_ARG;

/* 一条 [IB, DRAW_INDEXED] 命令：索引缓冲视图 16 字节在前，带索引绘制 20 字节在后，共
 * 36 字节。结构体本身按 8 字节对齐会补到 40 字节，因此参数缓冲按 36 字节手工排布。 */
typedef struct D12P_ISTAT_IB_ARG {
   D3D12_INDEX_BUFFER_VIEW ib;
   D3D12_DRAW_INDEXED_ARGUMENTS draw;
} D12P_ISTAT_IB_ARG;

/* 一条 [VB(slot1), DRAW] 命令：顶点缓冲视图 16 字节，绘制参数 16 字节，共 32 字节。 */
typedef struct D12P_ISTAT_INST_ARG {
   D3D12_VERTEX_BUFFER_VIEW vb;
   D3D12_DRAW_ARGUMENTS draw;
} D12P_ISTAT_INST_ARG;

/* ---- 根签名与命令签名 -------------------------------------------------------- */

/* 只有 POSITION 一项的输入布局（每顶点 12 字节）。 */
static const D3D12_INPUT_ELEMENT_DESC d12p_istat_pos_elem[1] = {
   { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
};

static const D3D12_INPUT_LAYOUT_DESC d12p_istat_pos_layout = { d12p_istat_pos_elem, 1 };

/* 根签名的一项。同一份根签名里根常量、根 CBV、根 SRV、根 UAV 各至多一项，寄存器由
 * 调用方给出（根常量与根 CBV 都从 b0 起算，两者同时出现时其中一个换到 b1）。 */
static void
d12p_istat_param(D3D12_ROOT_PARAMETER *p, D3D12_ROOT_PARAMETER_TYPE type, UINT reg, UINT dwords)
{
   memset(p, 0, sizeof(*p));
   p->ParameterType = type;
   p->ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   if (type == D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS) {
      p->Constants.ShaderRegister = reg;
      p->Constants.RegisterSpace = 0;
      p->Constants.Num32BitValues = dwords;
   } else {
      p->Descriptor.ShaderRegister = reg;
      p->Descriptor.RegisterSpace = 0;
   }
}

/* 建一份 1.0 版根签名。ia 为 1 时带输入汇编标志（建图形管线状态要它）。 */
static HRESULT
d12p_istat_rs(ID3D12Device *dev, D3D12_ROOT_PARAMETER *params, unsigned n, int ia, ID3D12RootSignature **rs,
              const char **stage)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;

   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = n;
   ver.Desc_1_0.pParameters = n != 0 ? params : NULL;
   ver.Desc_1_0.NumStaticSamplers = 0;
   ver.Desc_1_0.pStaticSamplers = NULL;
   ver.Desc_1_0.Flags = ia ? D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT
                           : D3D12_ROOT_SIGNATURE_FLAG_NONE;
   return d12p_pso_open_rs(dev, &ver, rs, stage);
}

/* 命令签名的一项：只给出类型（绘制、带索引绘制、派发、顶点缓冲、索引缓冲）。 */
static void
d12p_istat_item(D3D12_INDIRECT_ARGUMENT_DESC *it, D3D12_INDIRECT_ARGUMENT_TYPE type)
{
   memset(it, 0, sizeof(*it));
   it->Type = type;
}

/* 命令签名的一项：顶点缓冲视图，给出槽号。 */
static void
d12p_istat_item_vb(D3D12_INDIRECT_ARGUMENT_DESC *it, UINT slot)
{
   d12p_istat_item(it, D3D12_INDIRECT_ARGUMENT_TYPE_VERTEX_BUFFER_VIEW);
   it->VertexBuffer.Slot = slot;
}

/* 命令签名的一项：根常量。 */
static void
d12p_istat_item_const(D3D12_INDIRECT_ARGUMENT_DESC *it, UINT rp, UINT dest, UINT num)
{
   d12p_istat_item(it, D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT);
   it->Constant.RootParameterIndex = rp;
   it->Constant.DestOffsetIn32BitValues = dest;
   it->Constant.Num32BitValuesToSet = num;
}

/* 命令签名的一项：三种根视图之一。 */
static void
d12p_istat_item_view(D3D12_INDIRECT_ARGUMENT_DESC *it, D3D12_INDIRECT_ARGUMENT_TYPE type, UINT rp)
{
   d12p_istat_item(it, type);
   it->ConstantBufferView.RootParameterIndex = rp;
}

/* 建一份命令签名。改根参数的签名必须带根签名，不改的带 NULL（DirectX 规范
 * IndirectDrawing.md："The root signature must be specified if and only if the command
 * signature changes one of the root arguments"）。 */
static HRESULT
d12p_istat_signature(ID3D12Device *dev, const D3D12_INDIRECT_ARGUMENT_DESC *items, UINT n, UINT stride,
                     ID3D12RootSignature *root, ID3D12CommandSignature **out)
{
   D3D12_COMMAND_SIGNATURE_DESC desc;
   HRESULT hr;

   memset(&desc, 0, sizeof(desc));
   desc.ByteStride = stride;
   desc.NumArgumentDescs = n;
   desc.pArgumentDescs = items;
   desc.NodeMask = 0;
   *out = NULL;
   hr = dev->lpVtbl->CreateCommandSignature(dev, &desc, root, &IID_ID3D12CommandSignature, (void **)out);
   return (SUCCEEDED(hr) && *out != NULL) ? hr : (FAILED(hr) ? hr : E_FAIL);
}

/* 建一份图形管线状态：剔除关、深度关、一个 R8G8B8A8_UNORM 渲染目标、三角列表、条带切断
 * 关。gs 为空时不带几何段；wire 为 1 时按线框光栅化。 */
static HRESULT
d12p_istat_pso(ID3D12Device *dev, ID3D12RootSignature *rs, const struct d12p_pso_dxil *vs,
               const struct d12p_pso_dxil *gs, const struct d12p_pso_dxil *ps,
               const D3D12_INPUT_LAYOUT_DESC *layout, int wire, ID3D12PipelineState **pso)
{
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;

   *pso = NULL;
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = rs;
   desc.VS.pShaderBytecode = vs->bytes;
   desc.VS.BytecodeLength = vs->size;
   if (gs != NULL) {
      desc.GS.pShaderBytecode = gs->bytes;
      desc.GS.BytecodeLength = gs->size;
   }
   desc.PS.pShaderBytecode = ps->bytes;
   desc.PS.BytecodeLength = ps->size;
   d12p_gfx_default_blend(&desc.BlendState);
   d12p_gfx_default_rasterizer(&desc.RasterizerState);
   d12p_gfx_default_depth_stencil(&desc.DepthStencilState);
   desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
   desc.RasterizerState.FillMode = wire ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
   desc.DepthStencilState.DepthEnable = FALSE;
   desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   desc.SampleMask = 0xFFFFFFFFu;
   desc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
   desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   desc.NumRenderTargets = 1;
   desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
   desc.SampleDesc.Count = 1;
   desc.SampleDesc.Quality = 0;
   desc.NodeMask = 0;
   desc.InputLayout = *layout;
   desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
   return dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)pso);
}

/* 建对象失败：WARP 上判 FAIL，本驱动上打 SKIP 并写失败的一步与 hr，不计入 RESULT 的
 * pass 与 fail。 */
static void
d12p_istat_skip(const char *test, const char *why)
{
   if (g_warp)
      d12p_test(test, 0, why);
   else
      printf("TEST %-12s SKIP %s\n", test, why);
}

/* 适配器不支持的层级或功能：WARP 与硬件适配器都打 SKIP，不计入 pass 与 fail。 */
static void
d12p_istat_skip_always(const char *test, const char *why)
{
   printf("TEST %-12s SKIP %s\n", test, why);
}

/* 一对目标的收尾：两张目标各拷进自己的回读缓冲，关闭列表、执行并等待，然后把两遍的
 * 像素逐字节比对。want[i] 为 1 时第 i 对必须画出像素，为 0 时必须整张是清除色。
 * 打印一行运行行并返回是否通过。 */
static int
d12p_istat_finish(unsigned idx, const char *test, ID3D12Device *dev, D12P_DRAW_PASS *pass,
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

   printf(D12P_ISTAT_TAG " a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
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

/* ---- istat_const ------------------------------------------------------------- */

/* 四条命令各用两个根常量把同一个四边形摆到一处，四处互不重合。 */
static void
d12p_istat_const(unsigned idx, ID3D12Device *dev)
{
   static const float disps[4][2] = {
      { 0.0f, 0.0f }, { -0.45f, 0.0f }, { 0.45f, 0.0f }, { 0.0f, 0.45f },
   };
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_istat_find("istat_const_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_ISTAT_CMD cmds[4];
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_ROOT_PARAMETER params[1];
   D3D12_INDIRECT_ARGUMENT_DESC items[2];
   D3D12_VERTEX_BUFFER_VIEW vbv;
   ID3D12Resource *vb = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[4 * sizeof(D12P_ISTAT_CMD)];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL, sig_hr = E_FAIL;
   HRESULT args_hr = E_FAIL;
   int shaders_ok, ok;

   memset(&pass, 0, sizeof(pass));
   memset(cmds, 0, sizeof(cmds));
   for (unsigned i = 0; i < 4; i++) {
      cmds[i].disp[0] = disps[i][0];
      cmds[i].disp[1] = disps[i][1];
      cmds[i].draw.VertexCountPerInstance = 6;
      cmds[i].draw.InstanceCount = 1;
   }
   d12p_indir_args_pack(raw, sizeof(raw), 0, cmds, 4, (unsigned)sizeof(cmds[0]), (unsigned)sizeof(cmds[0]));

   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_istat_param(&params[0], D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 2);

      rs_hr = d12p_istat_rs(dev, params, 1, 1, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_istat_pso(dev, rs, vs, NULL, ps, &d12p_istat_pos_layout, 0, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
      if (SUCCEEDED(pso_hr)) {
         d12p_istat_item_const(&items[0], 0, 0, 2);

         d12p_istat_item(&items[1], D3D12_INDIRECT_ARGUMENT_TYPE_DRAW);
         sig_hr = d12p_istat_signature(dev, items, 2, (UINT)sizeof(D12P_ISTAT_CMD), rs, &sig);
         if (SUCCEEDED(sig_hr))
            args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
      }
   }

   printf(D12P_ISTAT_TAG " a%u test=istat_const stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx sig_hr=0x%08lx args_hr=0x%08lx "
          "stride=24 arg_bytes=24 commands=4 row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr, (unsigned long)args_hr,
          pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=istat_const_vs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr))
         snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   }

   ok = (why[0] == '\0');
   if (!ok) {
      d12p_istat_skip("istat_const", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);

      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, &vbv, 1, NULL);

      for (unsigned i = 0; i < 4; i++) {
         cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 2, disps[i], 0);
         cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      }

      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, &vbv, 1, NULL);

      cl->lpVtbl->ExecuteIndirect(cl, sig, 4, args_buf, 0, NULL, 0);

      ok = d12p_istat_finish(idx, "istat_const", dev, &pass, pairs, 1, want, why, sizeof(why));

      d12p_test("istat_const", ok, ok ? "" : why);
   }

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

/* ---- istat_views ------------------------------------------------------------- */

/* 四条命令各取一份常量缓冲与一段颜色：常量缓冲地址加 256 字节的倍数，SRV 指向 256 字节
 * 一段里的不同颜色。 */
static void
d12p_istat_views(unsigned idx, ID3D12Device *dev)
{
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_istat_find("istat_views_vs");
   const struct d12p_pso_dxil *ps = d12p_istat_find("istat_views_ps");
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_ROOT_PARAMETER params[3];
   D3D12_INDIRECT_ARGUMENT_DESC items[3];
   D3D12_DRAW_INDEXED_ARGUMENTS draw;
   D3D12_VERTEX_BUFFER_VIEW vbv;
   D3D12_INDEX_BUFFER_VIEW ibv;
   ID3D12Resource *vb = NULL, *ib = NULL, *cbv_buf = NULL, *srv_buf = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char cbv_raw[4 * D12P_ISTAT_SLOT_BYTES], srv_raw[4 * D12P_ISTAT_SLOT_BYTES];
   unsigned char raw[4 * 36];
   D3D12_GPU_VIRTUAL_ADDRESS cbv_addr[4], srv_addr[4];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, ib_hr = E_FAIL, cbv_hr = E_FAIL, srv_hr = E_FAIL;
   HRESULT rs_hr = E_FAIL, pso_hr = E_FAIL, sig_hr = E_FAIL, args_hr = E_FAIL;
   int shaders_ok, ok;

   memset(&pass, 0, sizeof(pass));
   memset(&draw, 0, sizeof(draw));
   draw.IndexCountPerInstance = 6;
   draw.InstanceCount = 1;
   memset(cbv_raw, 0, sizeof(cbv_raw));
   memset(srv_raw, 0, sizeof(srv_raw));
   memset(raw, 0, sizeof(raw));
   for (unsigned i = 0; i < 4; i++) {
      memcpy(cbv_raw + (size_t)i * D12P_ISTAT_SLOT_BYTES, d12p_istat_view_offsets[i], 8);
      memcpy(srv_raw + (size_t)i * D12P_ISTAT_SLOT_BYTES, d12p_istat_view_colors[i], 16);
   }

   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
      if (SUCCEEDED(vb_hr))
         ib_hr = d12p_draw_upload(dev, d12p_indir_indices, sizeof(d12p_indir_indices), &ib);
      if (SUCCEEDED(ib_hr)) {
         cbv_hr = d12p_draw_upload(dev, cbv_raw, sizeof(cbv_raw), &cbv_buf);
         if (SUCCEEDED(cbv_hr))
            srv_hr = d12p_draw_upload(dev, srv_raw, sizeof(srv_raw), &srv_buf);
      }
   }
   if (SUCCEEDED(srv_hr)) {
      d12p_istat_param(&params[0], D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 1, 1);
      d12p_istat_param(&params[1], D3D12_ROOT_PARAMETER_TYPE_CBV, 0, 0);
      d12p_istat_param(&params[2], D3D12_ROOT_PARAMETER_TYPE_SRV, 0, 0);

      rs_hr = d12p_istat_rs(dev, params, 3, 1, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_istat_pso(dev, rs, vs, NULL, ps, &d12p_istat_pos_layout, 0, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
      if (SUCCEEDED(pso_hr)) {
         d12p_istat_item_view(&items[0], D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT_BUFFER_VIEW, 1);

         d12p_istat_item_view(&items[1], D3D12_INDIRECT_ARGUMENT_TYPE_SHADER_RESOURCE_VIEW, 2);

         d12p_istat_item(&items[2], D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED);
         sig_hr = d12p_istat_signature(dev, items, 3, 36, rs, &sig);
         if (SUCCEEDED(sig_hr)) {
            for (unsigned i = 0; i < 4; i++) {
               cbv_addr[i] = cbv_buf->lpVtbl->GetGPUVirtualAddress(cbv_buf) +
                             (D3D12_GPU_VIRTUAL_ADDRESS)i * D12P_ISTAT_SLOT_BYTES;
               srv_addr[i] = srv_buf->lpVtbl->GetGPUVirtualAddress(srv_buf) +
                             (D3D12_GPU_VIRTUAL_ADDRESS)i * D12P_ISTAT_SLOT_BYTES;
               memcpy(raw + (size_t)i * 36 + 0, &cbv_addr[i], 8);
               memcpy(raw + (size_t)i * 36 + 8, &srv_addr[i], 8);
               memcpy(raw + (size_t)i * 36 + 16, &draw, sizeof(draw));
            }
            args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
         }
      }
   }

   printf(D12P_ISTAT_TAG " a%u test=istat_views stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx ib_hr=0x%08lx cbv_hr=0x%08lx srv_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx "
          "sig_hr=0x%08lx args_hr=0x%08lx stride=36 arg_bytes=36 commands=4 slot_bytes=%u "
          "row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)ib_hr, (unsigned long)cbv_hr, (unsigned long)srv_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, (unsigned long)sig_hr, (unsigned long)args_hr,
          D12P_ISTAT_SLOT_BYTES, pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=istat_views_vs,istat_views_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(ib_hr))
         snprintf(why, sizeof(why), "reason=index hr=0x%08lx", (unsigned long)ib_hr);
      else if (FAILED(cbv_hr))
         snprintf(why, sizeof(why), "reason=cbv hr=0x%08lx", (unsigned long)cbv_hr);
      else if (FAILED(srv_hr))
         snprintf(why, sizeof(why), "reason=srv hr=0x%08lx", (unsigned long)srv_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr))
         snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   }

   ok = (why[0] == '\0');
   if (!ok) {
      d12p_istat_skip("istat_views", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);
      ibv.BufferLocation = ib->lpVtbl->GetGPUVirtualAddress(ib);
      ibv.SizeInBytes = (UINT)sizeof(d12p_indir_indices);
      ibv.Format = DXGI_FORMAT_R16_UINT;

      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, &vbv, 1, &ibv);

      for (unsigned i = 0; i < 4; i++) {
         cl->lpVtbl->SetGraphicsRootConstantBufferView(cl, 1, cbv_addr[i]);
         cl->lpVtbl->SetGraphicsRootShaderResourceView(cl, 2, srv_addr[i]);
         cl->lpVtbl->DrawIndexedInstanced(cl, 6, 1, 0, 0, 0);
      }

      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, &vbv, 1, &ibv);

      cl->lpVtbl->ExecuteIndirect(cl, sig, 4, args_buf, 0, NULL, 0);

      ok = d12p_istat_finish(idx, "istat_views", dev, &pass, pairs, 1, want, why, sizeof(why));

      d12p_test("istat_views", ok, ok ? "" : why);
   }

   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (srv_buf != NULL)
      srv_buf->lpVtbl->Release(srv_buf);
   if (cbv_buf != NULL)
      cbv_buf->lpVtbl->Release(cbv_buf);
   if (ib != NULL)
      ib->lpVtbl->Release(ib);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 1);
}

/* ---- istat_vb ---------------------------------------------------------------- */

/* 两条命令换槽 0 的步长（12 与 20），第三条命令槽 1 的地址为 0。三个四边形落在三处。 */
static void
d12p_istat_vb(unsigned idx, ID3D12Device *dev)
{
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_draw_find("draw_inst_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_ISTAT_VB_ARG cmds[3];
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_INDIRECT_ARGUMENT_DESC items[3];
   D3D12_VERTEX_BUFFER_VIEW empty;
   ID3D12Resource *vb_dense = NULL, *vb_pad = NULL, *inst = NULL, *args_buf = NULL, *zero_vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[3 * sizeof(D12P_ISTAT_VB_ARG)];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, pad_hr = E_FAIL, inst_hr = E_FAIL, rs_hr = E_FAIL;
   HRESULT pso_hr = E_FAIL, sig_hr = E_FAIL, args_hr = E_FAIL, empty_hr = S_OK;
   int shaders_ok, ok;

   memset(&pass, 0, sizeof(pass));
   memset(&empty, 0, sizeof(empty));
   memset(cmds, 0, sizeof(cmds));

   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb_dense);
      if (SUCCEEDED(vb_hr))
         pad_hr = d12p_draw_upload(dev, d12p_indir_flat_verts, sizeof(d12p_indir_flat_verts), &vb_pad);
      if (SUCCEEDED(pad_hr))
         inst_hr = d12p_draw_upload(dev, d12p_indir_offsets, sizeof(d12p_indir_offsets), &inst);
   }

   /* 槽 1 的空视图：地址 0、大小 0、步长 0。本驱动在命令里读到地址 0 时换成设备级的全零
    * 缓冲；WARP（26100）的间接执行把地址 0 当普通地址读，设备被移除（实测 0x887a0005），
    * 因此 WARP 上改用一块全零的上传缓冲（大小 64、步长 0）。两条路径读出的偏移都是 0，
    * 命令条数与判据不变。 */
   if (g_warp) {
      static const unsigned zeros[16];

      empty_hr = d12p_draw_upload(dev, zeros, sizeof(zeros), &zero_vb);
      if (SUCCEEDED(empty_hr))
         empty = d12p_draw_vbv(zero_vb, 64, 0);
   }
   if (SUCCEEDED(inst_hr)) {
      rs_hr = d12p_istat_rs(dev, NULL, 0, 1, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_istat_pso(dev, rs, vs, NULL, ps, &d12p_indir_layout, 0, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
      if (SUCCEEDED(pso_hr)) {
         d12p_istat_item_vb(&items[0], 0);

         d12p_istat_item_vb(&items[1], 1);

         d12p_istat_item(&items[2], D3D12_INDIRECT_ARGUMENT_TYPE_DRAW);
         sig_hr = d12p_istat_signature(dev, items, 3, (UINT)sizeof(D12P_ISTAT_VB_ARG), NULL, &sig);
         if (SUCCEEDED(sig_hr)) {
            cmds[0].vb[0] = d12p_draw_vbv(vb_dense, (UINT)sizeof(d12p_indir_verts), 12);
            cmds[0].vb[1] = d12p_draw_vbv(inst, (UINT)sizeof(d12p_indir_offsets), 8);
            cmds[0].draw.VertexCountPerInstance = 6;
            cmds[0].draw.InstanceCount = 1;
            cmds[1].vb[0] = d12p_draw_vbv(vb_pad, (UINT)sizeof(d12p_indir_flat_verts), 20);
            cmds[1].vb[1] = cmds[0].vb[1];
            cmds[1].draw.VertexCountPerInstance = 6;
            cmds[1].draw.InstanceCount = 1;
            cmds[1].draw.StartVertexLocation = 6;
            cmds[2].vb[0] = cmds[0].vb[0];
            cmds[2].vb[1] = empty;
            cmds[2].draw.VertexCountPerInstance = 6;
            cmds[2].draw.InstanceCount = 1;
            cmds[2].draw.StartVertexLocation = 12;
            d12p_indir_args_pack(raw, sizeof(raw), 0, cmds, 3, (unsigned)sizeof(cmds[0]),
                                 (unsigned)sizeof(cmds[0]));
            args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
         }
      }
   }

   printf(D12P_ISTAT_TAG " a%u test=istat_vb stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx pad_hr=0x%08lx inst_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx "
          "sig_hr=0x%08lx args_hr=0x%08lx stride=48 arg_bytes=48 commands=3 strides=12,20,0 null_vb=%s "
          "row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)pad_hr, (unsigned long)inst_hr, (unsigned long)rs_hr, (unsigned long)pso_hr,
          (unsigned long)sig_hr, (unsigned long)args_hr, g_warp ? "zero_buffer" : "address0",
          pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=draw_inst_vs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(pad_hr))
         snprintf(why, sizeof(why), "reason=vb_padded hr=0x%08lx", (unsigned long)pad_hr);
      else if (FAILED(inst_hr))
         snprintf(why, sizeof(why), "reason=instance hr=0x%08lx", (unsigned long)inst_hr);
      else if (FAILED(empty_hr))
         snprintf(why, sizeof(why), "reason=empty_view hr=0x%08lx", (unsigned long)empty_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr))
         snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   }

   ok = (why[0] == '\0');
   if (!ok) {
      d12p_istat_skip("istat_vb", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, NULL, 0, NULL);

      for (unsigned i = 0; i < 3; i++) {
         cl->lpVtbl->IASetVertexBuffers(cl, 0, 2, cmds[i].vb);
         cl->lpVtbl->DrawInstanced(cl, 6, 1, cmds[i].draw.StartVertexLocation, 0);
      }

      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, NULL, 0, NULL);

      cl->lpVtbl->ExecuteIndirect(cl, sig, 3, args_buf, 0, NULL, 0);

      ok = d12p_istat_finish(idx, "istat_vb", dev, &pass, pairs, 1, want, why, sizeof(why));

      d12p_test("istat_vb", ok, ok ? "" : why);
   }

   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (zero_vb != NULL)
      zero_vb->lpVtbl->Release(zero_vb);
   if (inst != NULL)
      inst->lpVtbl->Release(inst);
   if (vb_pad != NULL)
      vb_pad->lpVtbl->Release(vb_pad);
   if (vb_dense != NULL)
      vb_dense->lpVtbl->Release(vb_dense);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 1);
}

/* ---- istat_ib ---------------------------------------------------------------- */

/* 两条命令交替用 16 位与 32 位的索引缓冲：同一组六个索引，第二条的基顶点为 6。 */
static void
d12p_istat_ib(unsigned idx, ID3D12Device *dev)
{
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_istat_find("istat_plain_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_INDIRECT_ARGUMENT_DESC items[2];
   D3D12_INDEX_BUFFER_VIEW ibv[2];
   D3D12_VERTEX_BUFFER_VIEW vbv;
   ID3D12Resource *vb = NULL, *ib16 = NULL, *ib32 = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[2 * 36];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, ib16_hr = E_FAIL, ib32_hr = E_FAIL, rs_hr = E_FAIL;
   HRESULT pso_hr = E_FAIL, sig_hr = E_FAIL, args_hr = E_FAIL;
   int shaders_ok, ok;

   memset(&pass, 0, sizeof(pass));
   memset(raw, 0, sizeof(raw));

   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
      if (SUCCEEDED(vb_hr))
         ib16_hr = d12p_draw_upload(dev, d12p_indir_indices, sizeof(d12p_indir_indices), &ib16);
      if (SUCCEEDED(ib16_hr))
         ib32_hr = d12p_draw_upload(dev, d12p_istat_indices32, sizeof(d12p_istat_indices32), &ib32);
   }
   if (SUCCEEDED(ib32_hr)) {
      rs_hr = d12p_istat_rs(dev, NULL, 0, 1, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_istat_pso(dev, rs, vs, NULL, ps, &d12p_istat_pos_layout, 0, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
      if (SUCCEEDED(pso_hr)) {
         d12p_istat_item(&items[0], D3D12_INDIRECT_ARGUMENT_TYPE_INDEX_BUFFER_VIEW);

         d12p_istat_item(&items[1], D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED);
         sig_hr = d12p_istat_signature(dev, items, 2, 36, NULL, &sig);
         if (SUCCEEDED(sig_hr)) {
            D12P_ISTAT_IB_ARG args[2];

            memset(args, 0, sizeof(args));
            args[0].ib.BufferLocation = ib16->lpVtbl->GetGPUVirtualAddress(ib16);
            args[0].ib.SizeInBytes = (UINT)sizeof(d12p_indir_indices);
            args[0].ib.Format = DXGI_FORMAT_R16_UINT;
            args[0].draw.IndexCountPerInstance = 6;
            args[0].draw.InstanceCount = 1;
            args[1].ib.BufferLocation = ib32->lpVtbl->GetGPUVirtualAddress(ib32);
            args[1].ib.SizeInBytes = (UINT)sizeof(d12p_istat_indices32);
            args[1].ib.Format = DXGI_FORMAT_R32_UINT;
            args[1].draw.IndexCountPerInstance = 6;
            args[1].draw.InstanceCount = 1;
            args[1].draw.BaseVertexLocation = 6;
            ibv[0] = args[0].ib;
            ibv[1] = args[1].ib;
            memcpy(raw + 0, &args[0].ib, sizeof(args[0].ib));
            memcpy(raw + 16, &args[0].draw, sizeof(args[0].draw));
            memcpy(raw + 36, &args[1].ib, sizeof(args[1].ib));
            memcpy(raw + 36 + 16, &args[1].draw, sizeof(args[1].draw));
            args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
         }
      }
   }

   printf(D12P_ISTAT_TAG " a%u test=istat_ib stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx ib16_hr=0x%08lx ib32_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx "
          "sig_hr=0x%08lx args_hr=0x%08lx stride=36 arg_bytes=36 commands=2 formats=57,42 "
          "row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)ib16_hr, (unsigned long)ib32_hr, (unsigned long)rs_hr, (unsigned long)pso_hr,
          (unsigned long)sig_hr, (unsigned long)args_hr, pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=istat_plain_vs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(ib16_hr))
         snprintf(why, sizeof(why), "reason=index16 hr=0x%08lx", (unsigned long)ib16_hr);
      else if (FAILED(ib32_hr))
         snprintf(why, sizeof(why), "reason=index32 hr=0x%08lx", (unsigned long)ib32_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr))
         snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   }

   ok = (why[0] == '\0');
   if (!ok) {
      d12p_istat_skip("istat_ib", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);

      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, &vbv, 1, NULL);

      cl->lpVtbl->IASetIndexBuffer(cl, &ibv[0]);
      cl->lpVtbl->DrawIndexedInstanced(cl, 6, 1, 0, 0, 0);
      cl->lpVtbl->IASetIndexBuffer(cl, &ibv[1]);
      cl->lpVtbl->DrawIndexedInstanced(cl, 6, 1, 0, 6, 0);

      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, &vbv, 1, NULL);

      cl->lpVtbl->ExecuteIndirect(cl, sig, 2, args_buf, 0, NULL, 0);

      ok = d12p_istat_finish(idx, "istat_ib", dev, &pass, pairs, 1, want, why, sizeof(why));

      d12p_test("istat_ib", ok, ok ? "" : why);
   }

   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (ib32 != NULL)
      ib32->lpVtbl->Release(ib32);
   if (ib16 != NULL)
      ib16->lpVtbl->Release(ib16);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 1);
}

/* ---- istat_count ------------------------------------------------------------- */

/* 计数缓冲的三个取值。MaxCommandCount 为 4，三次执行分别画 0、2 与 4 条：计数 0 的一次
 * 两遍都是清除色，计数 9 的一次截到上限 4。 */
static void
d12p_istat_count(unsigned idx, ID3D12Device *dev)
{
   static const float disps[4][2] = {
      { 0.0f, 0.0f }, { -0.45f, 0.0f }, { 0.45f, 0.0f }, { 0.0f, 0.45f },
   };
   static const unsigned counts[3] = { 0, 2, 9 };
   static const int want[3] = { 0, 1, 1 };
   const struct d12p_pso_dxil *vs = d12p_istat_find("istat_const_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_ISTAT_CMD cmds[4];
   D12P_INDIR_PAIR pairs[3];
   D12P_DRAW_PASS pass;
   D3D12_ROOT_PARAMETER params[1];
   D3D12_INDIRECT_ARGUMENT_DESC items[2];
   D3D12_VERTEX_BUFFER_VIEW vbv;
   ID3D12Resource *vb = NULL, *args_buf = NULL, *count_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[4 * sizeof(D12P_ISTAT_CMD)], craw[12];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL, sig_hr = E_FAIL;
   HRESULT args_hr = E_FAIL, count_hr = E_FAIL;
   int shaders_ok, ok;

   memset(&pass, 0, sizeof(pass));
   memset(cmds, 0, sizeof(cmds));
   for (unsigned i = 0; i < 4; i++) {
      cmds[i].disp[0] = disps[i][0];
      cmds[i].disp[1] = disps[i][1];
      cmds[i].draw.VertexCountPerInstance = 6;
      cmds[i].draw.InstanceCount = 1;
   }
   d12p_indir_args_pack(raw, sizeof(raw), 0, cmds, 4, (unsigned)sizeof(cmds[0]), (unsigned)sizeof(cmds[0]));
   memcpy(craw, counts, sizeof(craw));

   target_hr = d12p_indir_pairs_create(dev, 3, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_istat_param(&params[0], D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 2);

      rs_hr = d12p_istat_rs(dev, params, 1, 1, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_istat_pso(dev, rs, vs, NULL, ps, &d12p_istat_pos_layout, 0, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
      if (SUCCEEDED(pso_hr)) {
         d12p_istat_item_const(&items[0], 0, 0, 2);

         d12p_istat_item(&items[1], D3D12_INDIRECT_ARGUMENT_TYPE_DRAW);
         sig_hr = d12p_istat_signature(dev, items, 2, (UINT)sizeof(D12P_ISTAT_CMD), rs, &sig);
         if (SUCCEEDED(sig_hr)) {
            args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
            count_hr = d12p_draw_upload(dev, craw, sizeof(craw), &count_buf);
         }
      }
   }

   printf(D12P_ISTAT_TAG " a%u test=istat_count stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx sig_hr=0x%08lx args_hr=0x%08lx "
          "count_hr=0x%08lx max=4 stride=24 arg_bytes=24 counts=0,2,9 row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr, (unsigned long)args_hr,
          (unsigned long)count_hr, pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=istat_const_vs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr))
         snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
      else if (FAILED(count_hr))
         snprintf(why, sizeof(why), "reason=count hr=0x%08lx", (unsigned long)count_hr);
   }

   ok = (why[0] == '\0');
   if (!ok) {
      d12p_istat_skip("istat_count", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);
      for (unsigned k = 0; k < 3; k++) {
         const unsigned draws = (counts[k] < 4u) ? counts[k] : 4u;

         d12p_indir_begin(cl, &pairs[k].ref, rs, pso, &vbv, 1, NULL);

         for (unsigned i = 0; i < draws; i++) {
            cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 2, disps[i], 0);
            cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
         }
         d12p_indir_begin(cl, &pairs[k].ind, rs, pso, &vbv, 1, NULL);

         cl->lpVtbl->ExecuteIndirect(cl, sig, 4, args_buf, 0, count_buf, (UINT64)k * 4u);
      }

      ok = d12p_istat_finish(idx, "istat_count", dev, &pass, pairs, 3, want, why, sizeof(why));

      d12p_test("istat_count", ok, ok ? "" : why);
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
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 3);
}

/* ---- istat_gpu --------------------------------------------------------------- */

/* 参数由计算着色器 istat_args_cs 写进 UAV：六个根常量依次是位移（两个）与 DRAW 的四个
 * 字段。屏障 UNORDERED_ACCESS → INDIRECT_ARGUMENT 之后执行。 */
static void
d12p_istat_gpu(unsigned idx, ID3D12Device *dev)
{
   static const float disp[2] = { 0.45f, 0.45f };
   static const unsigned params[6] = { 0, 0, 6, 1, 0, 0 };
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_istat_find("istat_const_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   const struct d12p_pso_dxil *cs = d12p_istat_find("istat_args_cs");
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_ROOT_PARAMETER params_rs[2];
   D3D12_INDIRECT_ARGUMENT_DESC items[2];
   D3D12_VERTEX_BUFFER_VIEW vbv;
   unsigned cparams[6];
   ID3D12Resource *vb = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL, *cs_rs = NULL;
   ID3D12PipelineState *pso = NULL, *cs_pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL, sig_hr = E_FAIL;
   HRESULT args_hr = E_FAIL, cs_rs_hr = E_FAIL, cs_pso_hr = E_FAIL;
   int shaders_ok, ok;

   memset(&pass, 0, sizeof(pass));
   memcpy(cparams, params, sizeof(cparams));
   memcpy(&cparams[0], disp, 8);

   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps) && d12p_pso_container_ok(cs);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_istat_param(&params_rs[0], D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 2);

      rs_hr = d12p_istat_rs(dev, params_rs, 1, 1, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_istat_pso(dev, rs, vs, NULL, ps, &d12p_istat_pos_layout, 0, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
      if (SUCCEEDED(pso_hr)) {
         d12p_istat_item_const(&items[0], 0, 0, 2);

         d12p_istat_item(&items[1], D3D12_INDIRECT_ARGUMENT_TYPE_DRAW);
         sig_hr = d12p_istat_signature(dev, items, 2, 24, rs, &sig);
      }
   }
   if (SUCCEEDED(sig_hr)) {
      args_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, 24, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                   &args_buf);
      if (SUCCEEDED(args_hr) && args_buf != NULL) {
         d12p_istat_param(&params_rs[0], D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 6);
         d12p_istat_param(&params_rs[1], D3D12_ROOT_PARAMETER_TYPE_UAV, 0, 0);
         cs_rs_hr = d12p_istat_rs(dev, params_rs, 2, 0, &cs_rs, &stage);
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

   printf(D12P_ISTAT_TAG " a%u test=istat_gpu stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx sig_hr=0x%08lx args_hr=0x%08lx "
          "cs_rs_hr=0x%08lx cs_pso_hr=0x%08lx cs=istat_args_cs stride=24 arg_bytes=24 commands=1 "
          "args=0.45,0.45,6,1,0,0 row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr, (unsigned long)args_hr,
          (unsigned long)cs_rs_hr, (unsigned long)cs_pso_hr, pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why),
                  "reason=shader shader=istat_const_vs,gfx_interp_ps,istat_args_cs container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr))
         snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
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
      d12p_istat_skip("istat_gpu", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);
      d12p_compute_transition(cl, args_buf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

      cl->lpVtbl->SetComputeRootSignature(cl, cs_rs);
      cl->lpVtbl->SetPipelineState(cl, cs_pso);
      cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0, 6, cparams, 0);
      cl->lpVtbl->SetComputeRootUnorderedAccessView(cl, 1, args_buf->lpVtbl->GetGPUVirtualAddress(args_buf));
      cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      d12p_compute_transition(cl, args_buf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                              D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);

      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, &vbv, 1, NULL);

      cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 2, disp, 0);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);

      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, &vbv, 1, NULL);

      cl->lpVtbl->ExecuteIndirect(cl, sig, 1, args_buf, 0, NULL, 0);

      ok = d12p_istat_finish(idx, "istat_gpu", dev, &pass, pairs, 1, want, why, sizeof(why));

      d12p_test("istat_gpu", ok, ok ? "" : why);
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
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 1);
}

/* ---- istat_incr -------------------------------------------------------------- */

/* 四条命令的递增常量依次是 0、1、2、3，着色器按它选位移。层级 1.0 的设备上整项 SKIP：
 * 递增常量是 1.1 才有的参数类型，运行时在建设备时就按层级回答，驱动一侧无从补上。 */
static void
d12p_istat_incr(unsigned idx, ID3D12Device *dev)
{
   static const UINT disps[4][3] = {
      { 0, 0, 0 }, { 0, 0, 1 }, { 0, 0, 2 }, { 0, 0, 3 },
   };
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_istat_find("istat_incr_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_ISTAT_INCR_ARG cmds[4];
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_ROOT_PARAMETER params[1];
   D3D12_INDIRECT_ARGUMENT_DESC items[2];
   D3D12_VERTEX_BUFFER_VIEW vbv;
   D3D12_FEATURE_DATA_D3D12_OPTIONS21 o21;
   ID3D12Resource *vb = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[4 * sizeof(D12P_ISTAT_INCR_ARG)];
   HRESULT tier_hr, target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT sig_hr = E_FAIL, args_hr = E_FAIL;
   int shaders_ok, ok;

   memset(&pass, 0, sizeof(pass));
   memset(&o21, 0, sizeof(o21));
   memset(cmds, 0, sizeof(cmds));
   tier_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS21, &o21, sizeof(o21));

   printf(D12P_ISTAT_TAG " a%u test=istat_incr stage=tier options21_hr=0x%08lx tier=%d\n", idx,
          (unsigned long)tier_hr, (int)o21.ExecuteIndirectTier);
   if (FAILED(tier_hr) || o21.ExecuteIndirectTier < D3D12_EXECUTE_INDIRECT_TIER_1_1) {
      snprintf(why, sizeof(why), "reason=tier_1_1 options21_hr=0x%08lx tier=%d",
               (unsigned long)tier_hr, (int)o21.ExecuteIndirectTier);
      d12p_istat_skip_always("istat_incr", why);
      return;
   }
   for (unsigned i = 0; i < 4; i++) {
      cmds[i].draw.VertexCountPerInstance = 6;
      cmds[i].draw.InstanceCount = 1;
   }
   d12p_indir_args_pack(raw, sizeof(raw), 0, cmds, 4, (unsigned)sizeof(cmds[0]), (unsigned)sizeof(cmds[0]));

   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_istat_param(&params[0], D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 3);

      rs_hr = d12p_istat_rs(dev, params, 1, 1, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_istat_pso(dev, rs, vs, NULL, ps, &d12p_istat_pos_layout, 0, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
      if (SUCCEEDED(pso_hr)) {
         d12p_istat_item(&items[0], D3D12_INDIRECT_ARGUMENT_TYPE_INCREMENTING_CONSTANT);
         items[0].IncrementingConstant.RootParameterIndex = 0;
         items[0].IncrementingConstant.DestOffsetIn32BitValues = 2;
         d12p_istat_item(&items[1], D3D12_INDIRECT_ARGUMENT_TYPE_DRAW);
         sig_hr = d12p_istat_signature(dev, items, 2, (UINT)sizeof(D12P_ISTAT_INCR_ARG), rs, &sig);
         if (SUCCEEDED(sig_hr))
            args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
      }
   }

   printf(D12P_ISTAT_TAG " a%u test=istat_incr stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx sig_hr=0x%08lx args_hr=0x%08lx "
          "stride=16 arg_bytes=16 commands=4 dest=2 incrementing_bytes=0 row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr, (unsigned long)args_hr,
          pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=istat_incr_vs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr))
         snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   }

   ok = (why[0] == '\0');
   if (!ok) {
      d12p_istat_skip("istat_incr", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);

      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, &vbv, 1, NULL);

      for (unsigned i = 0; i < 4; i++) {
         cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 3, disps[i], 0);
         cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      }

      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, &vbv, 1, NULL);

      cl->lpVtbl->ExecuteIndirect(cl, sig, 4, args_buf, 0, NULL, 0);

      ok = d12p_istat_finish(idx, "istat_incr", dev, &pass, pairs, 1, want, why, sizeof(why));

      d12p_test("istat_incr", ok, ok ? "" : why);
   }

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

/* ---- istat_compute ----------------------------------------------------------- */

/* 计算签名 [UAV(rp0), CONSTANT(rp1, dest0, num2), DISPATCH] 的四条命令：每条把自己的两个
 * 常量写进自己的根 UAV。四条命令的 UAV 各是一块 256 字节的缓冲，两遍的输出与按参数算出
 * 的期望逐双字比对：头两个双字是这条命令的常量，其余是预填的 0xCD。 */
static void
d12p_istat_compute(unsigned idx, ID3D12Device *dev)
{
   enum { D12P_ISTAT_CMDS = 4 };
   const struct d12p_pso_dxil *cs = d12p_istat_find("istat_compute_cs");
   static const unsigned words = D12P_ISTAT_CMDS * (D12P_ISTAT_SLOT_BYTES / 4u);
   const UINT64 bytes = (UINT64)words * 4u;
   D12P_DRAW_PASS pass;
   D3D12_ROOT_PARAMETER params[2];
   D3D12_INDIRECT_ARGUMENT_DESC items[3];
   D12P_CMD_RUN run;
   ID3D12Resource *uav_ref[D12P_ISTAT_CMDS] = { NULL }, *uav_ind[D12P_ISTAT_CMDS] = { NULL };
   ID3D12Resource *rb_ref = NULL, *rb_ind = NULL, *prefill = NULL, *args_buf = NULL;
   ID3D12RootSignature *cs_rs = NULL;
   ID3D12PipelineState *cs_pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[D12P_ISTAT_CMDS * 28], fill[D12P_ISTAT_SLOT_BYTES];
   HRESULT pass_hr, rs_hr = E_FAIL, pso_hr = E_FAIL, sig_hr = E_FAIL, args_hr = E_FAIL;
   HRESULT uav_hr = E_FAIL, rb_hr = E_FAIL, prefill_hr = E_FAIL, close_hr = E_FAIL, read_hr = S_OK;
   unsigned mismatch = 0, bad = 0, first = words, removed;
   int ok;

   memset(&pass, 0, sizeof(pass));
   memset(raw, 0, sizeof(raw));
   memset(fill, 0xCD, sizeof(fill));

   pass_hr = d12p_draw_pass_create(dev, &pass);
   if (!d12p_pso_container_ok(cs)) {
      rs_hr = E_FAIL; /* 容器缺失时下面按 reason=shader 写原因 */
   } else {
      d12p_istat_param(&params[0], D3D12_ROOT_PARAMETER_TYPE_UAV, 0, 0);
      d12p_istat_param(&params[1], D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 2);

      rs_hr = d12p_istat_rs(dev, params, 2, 0, &cs_rs, &stage);
      if (SUCCEEDED(rs_hr) && cs_rs != NULL) {
         pso_hr = d12p_pso_open_cs(dev, cs_rs, cs, &cs_pso);
         if (SUCCEEDED(pso_hr) && cs_pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(pso_hr)) {
      d12p_istat_item_view(&items[0], D3D12_INDIRECT_ARGUMENT_TYPE_UNORDERED_ACCESS_VIEW, 0);

      d12p_istat_item_const(&items[1], 1, 0, 2);

      d12p_istat_item(&items[2], D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH);
      sig_hr = d12p_istat_signature(dev, items, 3, 28, cs_rs, &sig);
   }
   if (SUCCEEDED(sig_hr)) {
      uav_hr = S_OK;
      for (unsigned i = 0; i < D12P_ISTAT_CMDS && SUCCEEDED(uav_hr); i++) {
         HRESULT hr;

         hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_ISTAT_SLOT_BYTES,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav_ref[i]);

         if (FAILED(hr) || uav_ref[i] == NULL) {
            uav_hr = FAILED(hr) ? hr : E_FAIL;
            break;
         }
         hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_ISTAT_SLOT_BYTES,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav_ind[i]);

         if (FAILED(hr) || uav_ind[i] == NULL)
            uav_hr = FAILED(hr) ? hr : E_FAIL;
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
      }
      if (SUCCEEDED(rb_hr))
         prefill_hr = d12p_draw_upload(dev, fill, sizeof(fill), &prefill);
      if (SUCCEEDED(prefill_hr)) {
         for (unsigned i = 0; i < D12P_ISTAT_CMDS; i++) {
            const UINT64 uav = uav_ind[i]->lpVtbl->GetGPUVirtualAddress(uav_ind[i]);
            const unsigned vals[2] = { i * 10u + 1u, i * 100u + 2u };
            D3D12_DISPATCH_ARGUMENTS dispatch;

            memset(&dispatch, 0, sizeof(dispatch));
            dispatch.ThreadGroupCountX = 1;
            dispatch.ThreadGroupCountY = 1;
            dispatch.ThreadGroupCountZ = 1;
            memcpy(raw + (size_t)i * 28 + 0, &uav, 8);
            memcpy(raw + (size_t)i * 28 + 8, vals, 8);
            memcpy(raw + (size_t)i * 28 + 16, &dispatch, sizeof(dispatch));
         }
         args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
      }
   }

   printf(D12P_ISTAT_TAG " a%u test=istat_compute stage=setup pass_hr=0x%08lx cs_container=%s "
          "cs_rs_hr=0x%08lx cs_pso_hr=0x%08lx sig_hr=0x%08lx args_hr=0x%08lx uav_hr=0x%08lx "
          "rb_hr=0x%08lx prefill_hr=0x%08lx max=4 stride=28 arg_bytes=28 commands=4 slot_bytes=%u "
          "words=%u\n",
          idx, (unsigned long)pass_hr, d12p_pso_container_ok(cs) ? "ok" : "missing",
          (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr, (unsigned long)args_hr,
          (unsigned long)uav_hr, (unsigned long)rb_hr, (unsigned long)prefill_hr, D12P_ISTAT_SLOT_BYTES,
          words);


   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (!d12p_pso_container_ok(cs))
      snprintf(why, sizeof(why), "reason=shader shader=istat_compute_cs container missing");
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=cs_pso hr=0x%08lx", (unsigned long)pso_hr);
   else if (FAILED(sig_hr))
      snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
   else if (FAILED(uav_hr))
      snprintf(why, sizeof(why), "reason=uav hr=0x%08lx", (unsigned long)uav_hr);
   else if (FAILED(rb_hr))
      snprintf(why, sizeof(why), "reason=readback hr=0x%08lx", (unsigned long)rb_hr);
   else if (FAILED(prefill_hr))
      snprintf(why, sizeof(why), "reason=prefill hr=0x%08lx", (unsigned long)prefill_hr);
   else if (FAILED(args_hr))
      snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);

   ok = (why[0] == '\0');
   if (!ok) {
      d12p_istat_skip("istat_compute", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      for (unsigned i = 0; i < D12P_ISTAT_CMDS; i++) {
         d12p_compute_transition(cl, uav_ref[i], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);

         d12p_compute_transition(cl, uav_ind[i], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);

         cl->lpVtbl->CopyBufferRegion(cl, uav_ref[i], 0, prefill, 0, D12P_ISTAT_SLOT_BYTES);
         cl->lpVtbl->CopyBufferRegion(cl, uav_ind[i], 0, prefill, 0, D12P_ISTAT_SLOT_BYTES);
         d12p_compute_transition(cl, uav_ref[i], D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

         d12p_compute_transition(cl, uav_ind[i], D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      }
      cl->lpVtbl->SetComputeRootSignature(cl, cs_rs);
      cl->lpVtbl->SetPipelineState(cl, cs_pso);
      for (unsigned i = 0; i < D12P_ISTAT_CMDS; i++) {
         const unsigned vals[2] = { i * 10u + 1u, i * 100u + 2u };

         cl->lpVtbl->SetComputeRootUnorderedAccessView(
            cl, 0, uav_ref[i]->lpVtbl->GetGPUVirtualAddress(uav_ref[i]));
         cl->lpVtbl->SetComputeRoot32BitConstants(cl, 1, 2, vals, 0);
         cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      }
      cl->lpVtbl->ExecuteIndirect(cl, sig, D12P_ISTAT_CMDS, args_buf, 0, NULL, 0);

      for (unsigned i = 0; i < D12P_ISTAT_CMDS; i++) {
         d12p_compute_transition(cl, uav_ref[i], D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);

         d12p_compute_transition(cl, uav_ind[i], D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                 D3D12_RESOURCE_STATE_COPY_SOURCE);

         cl->lpVtbl->CopyBufferRegion(cl, rb_ref, (UINT64)i * D12P_ISTAT_SLOT_BYTES, uav_ref[i], 0,
                                      D12P_ISTAT_SLOT_BYTES);

         cl->lpVtbl->CopyBufferRegion(cl, rb_ind, (UINT64)i * D12P_ISTAT_SLOT_BYTES, uav_ind[i], 0,
                                      D12P_ISTAT_SLOT_BYTES);
      }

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
               for (unsigned w = 0; w < words; w++) {
                  const unsigned slot = w / (D12P_ISTAT_SLOT_BYTES / 4u);
                  const unsigned within = w % (D12P_ISTAT_SLOT_BYTES / 4u);
                  const unsigned want_word = within == 0 ? slot * 10u + 1u
                                             : within == 1 ? slot * 100u + 2u
                                                           : 0xCDCDCDCDu;

                  if (((const unsigned *)pr)[w] != ((const unsigned *)pi)[w]) {
                     if (mismatch == 0)
                        first = w;
                     mismatch++;
                  }
                  if (((const unsigned *)pi)[w] != want_word) {
                     if (bad == 0 && mismatch == 0)
                        first = w;
                     bad++;
                  }
               }
               rb_ind->lpVtbl->Unmap(rb_ind, 0, NULL);
            }
            rb_ref->lpVtbl->Unmap(rb_ref, 0, NULL);
         }
      }
      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      printf(D12P_ISTAT_TAG " a%u test=istat_compute stage=run close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu read_hr=0x%08lx judged=%u mismatch=%u bad=%u first=%u removed=0x%08lx\n",
             idx, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
             (unsigned long)read_hr, words, mismatch, bad, first, (unsigned long)removed);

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
      } else if (bad != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "first=%u bad=%u (indirect differs from the expected values)", first, bad);
      } else if (removed != S_OK) {
         ok = 0;
         snprintf(why, sizeof(why), "device removed=0x%08lx", (unsigned long)removed);
      }

      d12p_test("istat_compute", ok, ok ? "" : why);
   }

   if (prefill != NULL)
      prefill->lpVtbl->Release(prefill);
   if (rb_ind != NULL)
      rb_ind->lpVtbl->Release(rb_ind);
   if (rb_ref != NULL)
      rb_ref->lpVtbl->Release(rb_ref);
   for (unsigned i = 0; i < D12P_ISTAT_CMDS; i++) {
      if (uav_ind[i] != NULL)
         uav_ind[i]->lpVtbl->Release(uav_ind[i]);
      if (uav_ref[i] != NULL)
         uav_ref[i]->lpVtbl->Release(uav_ref[i]);
   }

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

/* ---- istat_reset ------------------------------------------------------------- */

/* 执行一次 [CONSTANT, DRAW] 之后不设常量直接画一次。执行的那条命令把四边形移出裁剪
 * 空间（位移 2.0），因此间接一遍只有"运行时在执行之后把根常量复位成 0"时，后一次绘制才
 * 落在参考一遍的位置上。 */
static void
d12p_istat_reset(unsigned idx, ID3D12Device *dev)
{
   static const float offscreen[2] = { 2.0f, 2.0f };
   static const unsigned zeros[2] = { 0, 0 };
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_istat_find("istat_const_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_ISTAT_CMD cmd;
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_ROOT_PARAMETER params[1];
   D3D12_INDIRECT_ARGUMENT_DESC items[2];
   D3D12_VERTEX_BUFFER_VIEW vbv;
   ID3D12Resource *vb = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL, sig_hr = E_FAIL;
   HRESULT args_hr = E_FAIL;
   int shaders_ok, ok;

   memset(&pass, 0, sizeof(pass));
   memset(&cmd, 0, sizeof(cmd));
   cmd.disp[0] = offscreen[0];
   cmd.disp[1] = offscreen[1];
   cmd.draw.VertexCountPerInstance = 6;
   cmd.draw.InstanceCount = 1;

   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok)
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_istat_param(&params[0], D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 2);

      rs_hr = d12p_istat_rs(dev, params, 1, 1, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_istat_pso(dev, rs, vs, NULL, ps, &d12p_istat_pos_layout, 0, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
      if (SUCCEEDED(pso_hr)) {
         d12p_istat_item_const(&items[0], 0, 0, 2);

         d12p_istat_item(&items[1], D3D12_INDIRECT_ARGUMENT_TYPE_DRAW);
         sig_hr = d12p_istat_signature(dev, items, 2, (UINT)sizeof(D12P_ISTAT_CMD), rs, &sig);
         if (SUCCEEDED(sig_hr))
            args_hr = d12p_draw_upload(dev, &cmd, sizeof(cmd), &args_buf);
      }
   }

   printf(D12P_ISTAT_TAG " a%u test=istat_reset stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx sig_hr=0x%08lx args_hr=0x%08lx "
          "stride=24 arg_bytes=24 commands=1 reset_to=0 row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)sig_hr, (unsigned long)args_hr,
          pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=istat_const_vs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr))
         snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   }

   ok = (why[0] == '\0');
   if (!ok) {
      d12p_istat_skip("istat_reset", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);

      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, &vbv, 1, NULL);

      cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 2, zeros, 0);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);

      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, &vbv, 1, NULL);

      cl->lpVtbl->ExecuteIndirect(cl, sig, 1, args_buf, 0, NULL, 0);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);

      ok = d12p_istat_finish(idx, "istat_reset", dev, &pass, pairs, 1, want, why, sizeof(why));

      d12p_test("istat_reset", ok, ok ? "" : why);
   }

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

/* ---- istat_gs ---------------------------------------------------------------- */

/* 带直通几何着色器的管线状态与线框管线状态各一遍，签名 [CONSTANT, IB, DRAW_INDEXED]。
 * 两条命令的位移与基顶点不同，因此两处各画一个四边形。 */
static void
d12p_istat_gs(unsigned idx, ID3D12Device *dev)
{
   static const float disps[2][2] = { { 0.0f, 0.0f }, { 0.45f, 0.0f } };
   static const int want[2] = { 1, 1 };
   const struct d12p_pso_dxil *vs = d12p_istat_find("istat_const_vs");
   const struct d12p_pso_dxil *gs = d12p_istat_find("istat_gs_gs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_INDIR_PAIR pairs[2];
   D12P_DRAW_PASS pass;
   D3D12_ROOT_PARAMETER params[1];
   D3D12_INDIRECT_ARGUMENT_DESC items[3];
   D3D12_VERTEX_BUFFER_VIEW vbv;
   D3D12_INDEX_BUFFER_VIEW ibv;
   ID3D12Resource *vb = NULL, *ib = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso[2] = { NULL, NULL };
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[2 * 44];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, ib_hr = E_FAIL, rs_hr = E_FAIL;
   HRESULT pso_hr[2] = { E_FAIL, E_FAIL }, sig_hr = E_FAIL, args_hr = E_FAIL;
   int shaders_ok, ok;

   memset(&pass, 0, sizeof(pass));
   memset(raw, 0, sizeof(raw));

   target_hr = d12p_indir_pairs_create(dev, 2, pairs, why, sizeof(why));

   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(gs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
      if (SUCCEEDED(vb_hr))
         ib_hr = d12p_draw_upload(dev, d12p_indir_indices, sizeof(d12p_indir_indices), &ib);
   }
   if (SUCCEEDED(ib_hr)) {
      d12p_istat_param(&params[0], D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, 0, 2);

      rs_hr = d12p_istat_rs(dev, params, 1, 1, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         for (unsigned i = 0; i < 2; i++) {
            pso_hr[i] = d12p_istat_pso(dev, rs, vs, gs, ps, &d12p_istat_pos_layout, (int)i, &pso[i]);
            if (SUCCEEDED(pso_hr[i]) && pso[i] == NULL)
               pso_hr[i] = E_FAIL;
         }
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
      if (SUCCEEDED(pso_hr[0]) && SUCCEEDED(pso_hr[1])) {
         d12p_istat_item_const(&items[0], 0, 0, 2);

         d12p_istat_item(&items[1], D3D12_INDIRECT_ARGUMENT_TYPE_INDEX_BUFFER_VIEW);

         d12p_istat_item(&items[2], D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED);
         sig_hr = d12p_istat_signature(dev, items, 3, 44, rs, &sig);
         if (SUCCEEDED(sig_hr)) {
            D3D12_DRAW_INDEXED_ARGUMENTS draw[2];
            D3D12_INDEX_BUFFER_VIEW view;

            memset(draw, 0, sizeof(draw));
            view.BufferLocation = ib->lpVtbl->GetGPUVirtualAddress(ib);
            view.SizeInBytes = (UINT)sizeof(d12p_indir_indices);
            view.Format = DXGI_FORMAT_R16_UINT;
            for (unsigned i = 0; i < 2; i++) {
               draw[i].IndexCountPerInstance = 6;
               draw[i].InstanceCount = 1;
               draw[i].BaseVertexLocation = (INT)(i * 6);
               memcpy(raw + (size_t)i * 44 + 0, disps[i], 8);
               memcpy(raw + (size_t)i * 44 + 8, &view, sizeof(view));
               memcpy(raw + (size_t)i * 44 + 24, &draw[i], sizeof(draw[i]));
            }
            ibv = view;
            args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
         }
      }
   }

   printf(D12P_ISTAT_TAG " a%u test=istat_gs stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx ib_hr=0x%08lx rs_hr=0x%08lx pso_solid_hr=0x%08lx pso_wire_hr=0x%08lx "
          "sig_hr=0x%08lx args_hr=0x%08lx stride=44 arg_bytes=44 commands=2 items=solid,wire "
          "row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)ib_hr, (unsigned long)rs_hr, (unsigned long)pso_hr[0], (unsigned long)pso_hr[1],
          (unsigned long)sig_hr, (unsigned long)args_hr, pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why),
                  "reason=shader shader=istat_const_vs,istat_gs_gs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(ib_hr))
         snprintf(why, sizeof(why), "reason=index hr=0x%08lx", (unsigned long)ib_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr[0]))
         snprintf(why, sizeof(why), "reason=pso item=solid hr=0x%08lx", (unsigned long)pso_hr[0]);
      else if (FAILED(pso_hr[1]))
         snprintf(why, sizeof(why), "reason=pso item=wire hr=0x%08lx", (unsigned long)pso_hr[1]);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   }

   ok = (why[0] == '\0');
   if (!ok) {
      d12p_istat_skip("istat_gs", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;

      vbv = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);
      for (unsigned i = 0; i < 2; i++) {
         d12p_indir_begin(cl, &pairs[i].ref, rs, pso[i], &vbv, 1, &ibv);

         for (unsigned c = 0; c < 2; c++) {
            cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 2, disps[c], 0);
            cl->lpVtbl->DrawIndexedInstanced(cl, 6, 1, 0, (INT)(c * 6), 0);
         }
         d12p_indir_begin(cl, &pairs[i].ind, rs, pso[i], &vbv, 1, &ibv);

         cl->lpVtbl->ExecuteIndirect(cl, sig, 2, args_buf, 0, NULL, 0);
      }

      ok = d12p_istat_finish(idx, "istat_gs", dev, &pass, pairs, 2, want, why, sizeof(why));

      d12p_test("istat_gs", ok, ok ? "" : why);
   }

   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   for (unsigned i = 0; i < 2; i++)
      if (pso[i] != NULL)
         pso[i]->lpVtbl->Release(pso[i]);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (ib != NULL)
      ib->lpVtbl->Release(ib);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 2);
}

/* ---- istat_instance ---------------------------------------------------------- */

/* 槽 1 是逐实例数据。两条命令的首实例分别为 1 与 2，槽 1 的步长分别为 8 与 16（后者带
 * 8 字节填充），因此每条命令的逐实例属性偏移是"起始实例 × 该命令的步长"。 */
static void
d12p_istat_instance(unsigned idx, ID3D12Device *dev)
{
   static const int want[1] = { 1 };
   const struct d12p_pso_dxil *vs = d12p_draw_find("draw_inst_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   D12P_ISTAT_INST_ARG cmds[2];
   D12P_INDIR_PAIR pairs[1];
   D12P_DRAW_PASS pass;
   D3D12_INDIRECT_ARGUMENT_DESC items[2];
   D3D12_VERTEX_BUFFER_VIEW vb0;
   ID3D12Resource *vb = NULL, *inst8 = NULL, *inst16 = NULL, *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[2 * sizeof(D12P_ISTAT_INST_ARG)];
   HRESULT target_hr, pass_hr, vb_hr = E_FAIL, inst8_hr = E_FAIL, inst16_hr = E_FAIL, rs_hr = E_FAIL;
   HRESULT pso_hr = E_FAIL, sig_hr = E_FAIL, args_hr = E_FAIL;
   int shaders_ok, ok;

   memset(&pass, 0, sizeof(pass));
   memset(cmds, 0, sizeof(cmds));

   target_hr = d12p_indir_pairs_create(dev, 1, pairs, why, sizeof(why));
   pass_hr = d12p_draw_pass_create(dev, &pass);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   if (shaders_ok) {
      vb_hr = d12p_draw_upload(dev, d12p_indir_verts, sizeof(d12p_indir_verts), &vb);
      if (SUCCEEDED(vb_hr))
         inst8_hr = d12p_draw_upload(dev, d12p_indir_offsets, sizeof(d12p_indir_offsets), &inst8);
      if (SUCCEEDED(inst8_hr))
         inst16_hr = d12p_draw_upload(dev, d12p_istat_inst16, sizeof(d12p_istat_inst16), &inst16);
   }
   if (SUCCEEDED(inst16_hr)) {
      rs_hr = d12p_istat_rs(dev, NULL, 0, 1, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_istat_pso(dev, rs, vs, NULL, ps, &d12p_indir_layout, 0, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      } else if (SUCCEEDED(rs_hr)) {
         rs_hr = E_FAIL;
      }
      if (SUCCEEDED(pso_hr)) {
         d12p_istat_item_vb(&items[0], 1);

         d12p_istat_item(&items[1], D3D12_INDIRECT_ARGUMENT_TYPE_DRAW);
         sig_hr = d12p_istat_signature(dev, items, 2, (UINT)sizeof(D12P_ISTAT_INST_ARG), NULL, &sig);
         if (SUCCEEDED(sig_hr)) {
            cmds[0].vb = d12p_draw_vbv(inst8, (UINT)sizeof(d12p_indir_offsets), 8);
            cmds[0].draw.VertexCountPerInstance = 6;
            cmds[0].draw.InstanceCount = 2;
            cmds[0].draw.StartInstanceLocation = 1;
            cmds[1].vb = d12p_draw_vbv(inst16, (UINT)sizeof(d12p_istat_inst16), 16);
            cmds[1].draw.VertexCountPerInstance = 6;
            cmds[1].draw.InstanceCount = 2;
            cmds[1].draw.StartVertexLocation = 6;
            cmds[1].draw.StartInstanceLocation = 2;
            d12p_indir_args_pack(raw, sizeof(raw), 0, cmds, 2, (unsigned)sizeof(cmds[0]),
                                 (unsigned)sizeof(cmds[0]));
            args_hr = d12p_draw_upload(dev, raw, sizeof(raw), &args_buf);
         }
      }
   }

   printf(D12P_ISTAT_TAG " a%u test=istat_instance stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx inst8_hr=0x%08lx inst16_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx "
          "sig_hr=0x%08lx args_hr=0x%08lx stride=32 arg_bytes=32 commands=2 strides=8,16 "
          "row_pitch=%u\n",
          idx, (unsigned long)target_hr, (unsigned long)pass_hr, (unsigned long)vb_hr,
          (unsigned long)inst8_hr, (unsigned long)inst16_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, (unsigned long)sig_hr, (unsigned long)args_hr,
          pairs[0].ref.fp.Footprint.RowPitch);

   if (why[0] == '\0') {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "reason=shader shader=draw_inst_vs,gfx_interp_ps container missing");
      else if (FAILED(vb_hr))
         snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      else if (FAILED(inst8_hr))
         snprintf(why, sizeof(why), "reason=instance8 hr=0x%08lx", (unsigned long)inst8_hr);
      else if (FAILED(inst16_hr))
         snprintf(why, sizeof(why), "reason=instance16 hr=0x%08lx", (unsigned long)inst16_hr);
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "reason=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr))
         snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
      else if (FAILED(sig_hr))
         snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
      else if (FAILED(args_hr))
         snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   }

   ok = (why[0] == '\0');
   if (!ok) {
      d12p_istat_skip("istat_instance", why);
   } else {
      ID3D12GraphicsCommandList *cl = pass.list;
      vb0 = d12p_draw_vbv(vb, (UINT)sizeof(d12p_indir_verts), 12);

      d12p_indir_begin(cl, &pairs[0].ref, rs, pso, &vb0, 1, NULL);

      for (unsigned i = 0; i < 2; i++) {
         cl->lpVtbl->IASetVertexBuffers(cl, 1, 1, &cmds[i].vb);
         cl->lpVtbl->DrawInstanced(cl, 6, cmds[i].draw.InstanceCount, cmds[i].draw.StartVertexLocation,
                                   cmds[i].draw.StartInstanceLocation);
      }

      d12p_indir_begin(cl, &pairs[0].ind, rs, pso, &vb0, 1, NULL);

      cl->lpVtbl->ExecuteIndirect(cl, sig, 2, args_buf, 0, NULL, 0);

      ok = d12p_istat_finish(idx, "istat_instance", dev, &pass, pairs, 1, want, why, sizeof(why));

      d12p_test("istat_instance", ok, ok ? "" : why);
   }

   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (inst16 != NULL)
      inst16->lpVtbl->Release(inst16);
   if (inst8 != NULL)
      inst8->lpVtbl->Release(inst8);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   d12p_draw_pass_destroy(&pass);
   d12p_indir_pairs_destroy(pairs, 1);
}

/* -istat 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_istat_tests[] = {
   { "istat_const", d12p_istat_const, NULL },
   { "istat_views", d12p_istat_views, NULL },
   { "istat_vb", d12p_istat_vb, NULL },
   { "istat_ib", d12p_istat_ib, NULL },
   { "istat_count", d12p_istat_count, NULL },
   { "istat_gpu", d12p_istat_gpu, NULL },
   { "istat_incr", d12p_istat_incr, NULL },
   { "istat_compute", d12p_istat_compute, NULL },
   { "istat_reset", d12p_istat_reset, NULL },
   { "istat_gs", d12p_istat_gs, NULL },
   { "istat_instance", d12p_istat_instance, NULL },
};

static const D12P_GROUP d12p_istat_group = {
   d12p_istat_tests, (unsigned)(sizeof(d12p_istat_tests) / sizeof(d12p_istat_tests[0])), NULL,
};
#endif

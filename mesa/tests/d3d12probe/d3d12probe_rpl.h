/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_rpl.h
 *
 * -rplayers 组：显式无附件渲染通道的层数复现项，只记录读数。由 d3d12probe.c 在 -fl 组
 * 之后包含：复用 -fl 的 UAV 根签名（d12p_fl_rs_uav）与 16x16 的视口与裁剪框
 * （d12p_fl_viewport）。不开窗口、不建渲染目标、不画到屏幕。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * 两项，次序固定，每项在每个目标适配器上各建一台新的 11_0 设备，项后释放：前一项若使
 * 设备被移除，后一项不受影响。
 *   rpl_flat         顶点段不写层号，交给像素段的层号属性恒为 0。
 *   rpl_layered_256  顶点段写 SV_RenderTargetArrayIndex = SV_InstanceID，属性取同一值。
 *                    设备的 1006 不报
 *                    VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation
 *                    时打 SKIP。
 * 两项共同的录制：一块 256 项 32 位计数的原始缓冲经上传堆的零拷贝清零；
 * ID3D12GraphicsCommandList4::BeginRenderPass(0, NULL, NULL,
 * D3D12_RENDER_PASS_FLAG_ALLOW_UAV_WRITES)，不绑渲染目标与深度模板；视口与裁剪框 16x16；
 * DrawInstanced(6, 256, 0, 0)，每个实例的两个三角形盖满视口；像素着色器对第 layer 项
 * 原子加 1；EndRenderPass 后拷进回读缓冲。
 *
 * 期望（按顶点表、像素中心采样与左上规则由脚本算出：每个实例覆盖 256 个像素，每个像素
 * 恰好一次）：
 *   rpl_flat         0 号层 256 x 256 = 65536，1～255 号层 0；layers_hit=1/256。
 *   rpl_layered_256  每层 256；layers_hit=256/256。
 *
 * 读数：每项一行
 *   D12P-RPL a<n> test=<名> INFO device_hr= setup_hr= close_hr= fence_hr= event_err=
 *   signal_hr= set_event_hr= exec_wait= removed= read_hr= layers_hit=<有计数的层数>/256
 *   first_zero_layer= min_count= max_count= expect_per_layer= mismatch_layers= elapsed_ms=
 * 没有走到执行段时栅栏四个字段写 na；没有读回时（等待未成功或映射失败）各计数字段写 na。
 *
 * 判定：读回的 256 个计数都等于期望才记 PASS。记 FAIL 并在判定行写出原因的情形，按
 * 判定次序：
 *   1. 建设备、建资源、建管线状态、取 ID3D12GraphicsCommandList4 失败：stage= 与 hr。
 *   2. 命令列表 Close 失败：stage=close 与 hr。
 *   3. 设备被移除（GetDeviceRemovedReason 不是 S_OK）：removed= 与 exec_wait=。此时栅栏
 *      各步的失败是移除的后果，不另判。
 *   4. 设备未被移除而建栅栏、建事件、Signal、SetEventOnCompletion 失败：那一步与 hr。
 *   5. 等待没有成功（超时等）：exec_wait=。
 *   6. 回读缓冲映射失败：stage=read 与 hr。
 *   7. 计数与期望不同：mismatch_layers= 与 layers_hit=。
 */
#ifndef D12PROBE_RPL_H
#define D12PROBE_RPL_H

#include "d3d12probe_rpl_dxil.h"

#define D12P_RPL_TAG "D12P-RPL"
/* 计数缓冲的项数，也是写层号一项的实例数与驱动开出的层数上限 */
#define D12P_RPL_LAYERS 256u
#define D12P_RPL_INSTANCES 256u
/* 每个实例覆盖的像素数：16x16 视口被两个三角形恰好覆盖一次（脚本算出） */
#define D12P_RPL_PIXELS_PER_INSTANCE 256u
#define D12P_RPL_BYTES (D12P_RPL_LAYERS * 4u)

/* 一项的参数 */
typedef struct D12P_RPL_ITEM {
   const char *name;
   const char *vs;
   int layered;     /* 顶点段写层号：要 1006 的层号能力 */
   const char *expect_text; /* INFO 行 expect_per_layer 的取值 */
} D12P_RPL_ITEM;

static const D12P_RPL_ITEM d12p_rpl_items[2] = {
   { "rpl_flat", "rpl_flat_vs", 0, "l0:65536,l1-255:0" },
   { "rpl_layered_256", "rpl_layered_vs", 1, "l0-255:256" },
};

/* 一项在一台设备上的读数 */
typedef struct D12P_RPL_READ {
   HRESULT device_hr;
   HRESULT setup_hr;
   HRESULT close_hr;
   int executed;       /* 已走到执行段：栅栏三步的返回值有效 */
   HRESULT fence_hr;   /* CreateFence */
   DWORD event_err;    /* CreateEventW 失败时的 GetLastError；成功为 0 */
   HRESULT signal_hr;  /* 队列 Signal；没有调用时为 E_FAIL */
   HRESULT set_hr;     /* SetEventOnCompletion；没有调用时为 E_FAIL */
   DWORD exec_wait;
   HRESULT removed;
   HRESULT read_hr;
   int have_counts;
   unsigned counts[D12P_RPL_LAYERS];
   unsigned long long elapsed_ms;
} D12P_RPL_READ;

static const struct d12p_pso_dxil *
d12p_rpl_find(const char *name)
{
   for (unsigned i = 0; i < d12p_rpl_dxil_count; i++) {
      if (strcmp(d12p_rpl_dxil_table[i].name, name) == 0)
         return &d12p_rpl_dxil_table[i];
   }
   return NULL;
}

/* 第 layer 层的期望计数：不写层号时全部实例落在 0 号层，写层号时每层一个实例 */
static unsigned
d12p_rpl_expect(const D12P_RPL_ITEM *item, unsigned layer)
{
   if (item->layered)
      return D12P_RPL_PIXELS_PER_INSTANCE;
   return layer == 0u ? D12P_RPL_INSTANCES * D12P_RPL_PIXELS_PER_INSTANCE : 0u;
}

/* 不绑渲染目标与深度模板的管线状态：剔除关、深度与模板关、没有输入布局（顶点着色器
 * 只按 SV_VertexID 出顶点）、单采样、不强制采样数。 */
static HRESULT
d12p_rpl_pso_create(ID3D12Device *dev, ID3D12RootSignature *rs, const D12P_RPL_ITEM *item,
                    ID3D12PipelineState **pso)
{
   const struct d12p_pso_dxil *vs = d12p_rpl_find(item->vs);
   const struct d12p_pso_dxil *ps = d12p_rpl_find("rpl_count_ps");
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;

   *pso = NULL;
   if (!d12p_pso_container_ok(vs) || !d12p_pso_container_ok(ps))
      return E_FAIL;
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = rs;
   desc.VS.pShaderBytecode = vs->bytes;
   desc.VS.BytecodeLength = vs->size;
   desc.PS.pShaderBytecode = ps->bytes;
   desc.PS.BytecodeLength = ps->size;
   d12p_gfx_default_blend(&desc.BlendState);
   d12p_gfx_default_rasterizer(&desc.RasterizerState);
   desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
   d12p_gfx_default_depth_stencil(&desc.DepthStencilState);
   desc.DepthStencilState.DepthEnable = FALSE;
   desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   desc.DepthStencilState.StencilEnable = FALSE;
   desc.SampleMask = UINT_MAX;
   desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   desc.NumRenderTargets = 0;
   desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
   desc.SampleDesc.Count = 1;
   return dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)pso);
}

/* 映射回读缓冲取出 256 个计数 */
static HRESULT
d12p_rpl_read(ID3D12Resource *rb, unsigned *counts)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = D12P_RPL_BYTES;
   hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memcpy(counts, p, D12P_RPL_BYTES);
   rb->lpVtbl->Unmap(rb, 0, NULL);
   return S_OK;
}

/* 一项的 INFO 行。计数字段按读回值算；没有读回时写 na。有读回时把有计数的层数与不符
 * 期望的层数交给调用方作判定；没有读回时两个输出不写。 */
static void
d12p_rpl_info(unsigned idx, const D12P_RPL_ITEM *item, const D12P_RPL_READ *r, unsigned *hit_out,
              unsigned *mismatch_out)
{
   unsigned hit = 0, mismatch = 0, minc = UINT_MAX, maxc = 0;
   int first_zero = -1;

   printf(D12P_RPL_TAG " a%u test=%s INFO device_hr=0x%08lx setup_hr=0x%08lx close_hr=0x%08lx", idx, item->name,
          (unsigned long)r->device_hr, (unsigned long)r->setup_hr, (unsigned long)r->close_hr);
   if (r->executed)
      printf(" fence_hr=0x%08lx event_err=%lu signal_hr=0x%08lx set_event_hr=0x%08lx", (unsigned long)r->fence_hr,
             (unsigned long)r->event_err, (unsigned long)r->signal_hr, (unsigned long)r->set_hr);
   else
      printf(" fence_hr=na event_err=na signal_hr=na set_event_hr=na");
   printf(" exec_wait=%lu removed=0x%08lx read_hr=0x%08lx", (unsigned long)r->exec_wait, (unsigned long)r->removed,
          (unsigned long)r->read_hr);
   if (!r->have_counts) {
      printf(" layers_hit=na first_zero_layer=na min_count=na max_count=na expect_per_layer=%s"
             " mismatch_layers=na elapsed_ms=%llu\n",
             item->expect_text, r->elapsed_ms);
      return;
   }
   for (unsigned l = 0; l < D12P_RPL_LAYERS; l++) {
      const unsigned c = r->counts[l];

      if (c != 0u)
         hit++;
      else if (first_zero < 0)
         first_zero = (int)l;
      if (c < minc)
         minc = c;
      if (c > maxc)
         maxc = c;
      if (c != d12p_rpl_expect(item, l))
         mismatch++;
   }
   printf(" layers_hit=%u/%u first_zero_layer=%d min_count=%u max_count=%u expect_per_layer=%s"
          " mismatch_layers=%u elapsed_ms=%llu\n",
          hit, D12P_RPL_LAYERS, first_zero, minc, maxc, item->expect_text, mismatch, r->elapsed_ms);
   *hit_out = hit;
   *mismatch_out = mismatch;
}

/* 执行段里探针自身的栅栏与事件一步失败时写出该步与返回值，返回 1；都成功返回 0。
 * 只在已走到执行段、设备未被移除时调用：设备已移除时这几步的失败是移除的后果。 */
static int
d12p_rpl_fence_why(unsigned idx, const D12P_RPL_READ *r, char *why, size_t whysz)
{
   if (FAILED(r->fence_hr))
      snprintf(why, whysz, "a%u stage=fence hr=0x%08lx", idx, (unsigned long)r->fence_hr);
   else if (r->event_err != 0)
      snprintf(why, whysz, "a%u stage=event last_error=%lu", idx, (unsigned long)r->event_err);
   else if (FAILED(r->signal_hr))
      snprintf(why, whysz, "a%u stage=signal hr=0x%08lx", idx, (unsigned long)r->signal_hr);
   else if (FAILED(r->set_hr))
      snprintf(why, whysz, "a%u stage=set_event hr=0x%08lx", idx, (unsigned long)r->set_hr);
   else
      return 0;
   return 1;
}

/* 一项：建设备与对象、录制、执行与等待、读回，打 INFO 行与判定行。判定次序见文件头。 */
static void
d12p_rpl_item_run(PfnD3D12CreateDevice create12, unsigned idx, IUnknown *adapter, const D12P_RPL_ITEM *item)
{
   D12P_DLLNOTES notes;
   D12P_RPL_READ r;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN exec;
   ID3D12Device *dev = NULL;
   ID3D12GraphicsCommandList4 *list4 = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Resource *counts = NULL, *zeros = NULL, *rb = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   D3D12_CPU_DESCRIPTOR_HANDLE cpu;
   D3D12_RESOURCE_BARRIER barrier;
   static const unsigned zero_words[D12P_RPL_LAYERS]; /* 清零用的上传数据 */
   const char *stage = "device";
   unsigned long long t0;
   unsigned hit = 0, mismatch = 0;
   HRESULT hr;
   char why[192];

   memset(&r, 0, sizeof(r));
   memset(&pass, 0, sizeof(pass));
   r.setup_hr = S_OK;
   r.close_hr = E_FAIL;
   r.exec_wait = WAIT_FAILED;
   r.removed = E_FAIL;
   r.read_hr = E_FAIL;

   hr = d12p_create12(create12, adapter, (unsigned)D3D_FEATURE_LEVEL_11_0, &notes, &dev, NULL);
   r.device_hr = hr;
   printf(D12P_RPL_TAG " a%u test=%s stage=device requested=0x%x hr=0x%08lx\n", idx, item->name,
          (unsigned)D3D_FEATURE_LEVEL_11_0, (unsigned long)hr);
   if (FAILED(hr) || dev == NULL)
      goto setup_fail;
   if (item->layered) {
      D3D12_FEATURE_DATA_D3D12_OPTIONS opts;
      HRESULT opt_hr;

      memset(&opts, 0, sizeof(opts));
      opt_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opts, (UINT)sizeof(opts));
      if (FAILED(opt_hr) || !opts.VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation) {
         snprintf(why, sizeof(why),
                  "VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation opt_hr=0x%08lx value=%u",
                  (unsigned long)opt_hr,
                  SUCCEEDED(opt_hr) ?
                     (unsigned)opts.VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation : 0u);
         d12p_test_skip(item->name, idx, why);
         goto cleanup;
      }
   }
   stage = "rs";
   hr = d12p_fl_rs_uav(dev, &rs);
   if (FAILED(hr) || rs == NULL)
      goto setup_fail;
   stage = "pass";
   hr = d12p_draw_pass_create(dev, &pass);
   if (FAILED(hr) || pass.list == NULL)
      goto setup_fail;
   stage = "list4";
   hr = pass.list->lpVtbl->QueryInterface(pass.list, &IID_ID3D12GraphicsCommandList4, (void **)&list4);
   if (FAILED(hr) || list4 == NULL)
      goto setup_fail;
   stage = "counts";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_RPL_BYTES, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                           &counts);
   if (FAILED(hr) || counts == NULL)
      goto setup_fail;
   stage = "zeros";
   hr = d12p_draw_upload(dev, zero_words, D12P_RPL_BYTES, &zeros);
   if (FAILED(hr) || zeros == NULL)
      goto setup_fail;
   stage = "readback";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_RPL_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
   if (FAILED(hr) || rb == NULL)
      goto setup_fail;
   stage = "heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
                           &heap);
   if (FAILED(hr) || heap == NULL)
      goto setup_fail;
   memset(&uav, 0, sizeof(uav));
   uav.Format = DXGI_FORMAT_R32_TYPELESS;
   uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
   uav.Buffer.NumElements = D12P_RPL_LAYERS;
   uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
   heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &cpu);
   heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(heap, &gpu);
   dev->lpVtbl->CreateUnorderedAccessView(dev, counts, NULL, &uav, cpu);
   stage = "pso";
   hr = d12p_rpl_pso_create(dev, rs, item, &pso);
   if (FAILED(hr) || pso == NULL)
      goto setup_fail;

   /* 缓冲在 COMMON 下按拷贝目的隐式提升，拷完转到 UNORDERED_ACCESS */
   pass.list->lpVtbl->CopyBufferRegion(pass.list, counts, 0, zeros, 0, D12P_RPL_BYTES);
   d12p_compute_transition(pass.list, counts, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   pass.list->lpVtbl->SetDescriptorHeaps(pass.list, 1, &heap);
   /* 命令列表开头的根签名未定义，设管线状态不会设根签名，绘制前要单独设图形根签名 */
   pass.list->lpVtbl->SetGraphicsRootSignature(pass.list, rs);
   pass.list->lpVtbl->SetGraphicsRootDescriptorTable(pass.list, 0, gpu);
   /* 显式通道开在绑管线之前：驱动在 BeginRenderPass 处看不到之后的管线 */
   list4->lpVtbl->BeginRenderPass(list4, 0, NULL, NULL, D3D12_RENDER_PASS_FLAG_ALLOW_UAV_WRITES);
   d12p_fl_viewport(pass.list);
   pass.list->lpVtbl->SetPipelineState(pass.list, pso);
   pass.list->lpVtbl->IASetPrimitiveTopology(pass.list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   pass.list->lpVtbl->DrawInstanced(pass.list, 6, D12P_RPL_INSTANCES, 0, 0);
   list4->lpVtbl->EndRenderPass(list4);
   /* 拷贝前让像素段的原子写对拷贝可见 */
   memset(&barrier, 0, sizeof(barrier));
   barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
   barrier.UAV.pResource = counts;
   pass.list->lpVtbl->ResourceBarrier(pass.list, 1, &barrier);
   d12p_compute_transition(pass.list, counts, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                           D3D12_RESOURCE_STATE_COPY_SOURCE);
   pass.list->lpVtbl->CopyBufferRegion(pass.list, rb, 0, counts, 0, D12P_RPL_BYTES);
   r.close_hr = pass.list->lpVtbl->Close(pass.list);
   if (SUCCEEDED(r.close_hr)) {
      memset(&exec, 0, sizeof(exec));
      exec.wait = WAIT_FAILED;
      t0 = d12p_ticks();
      /* 执行段与等待段分开调用：执行段返回后 exec.event 为空即 CreateEventW 失败 */
      d12p_cmd_execute(dev, pass.queue, pass.list, &exec);
      if (SUCCEEDED(exec.fence_hr) && exec.fence != NULL && exec.event == NULL) {
         r.event_err = GetLastError();
         if (r.event_err == 0)
            r.event_err = ERROR_GEN_FAILURE;
      }
      d12p_cmd_run_wait(&exec);
      r.elapsed_ms = d12p_us_since(t0) / 1000ull;
      r.executed = 1;
      r.fence_hr = exec.fence_hr;
      r.signal_hr = exec.signal_hr;
      r.set_hr = exec.set_hr;
      r.exec_wait = exec.wait;
      if (exec.wait == WAIT_OBJECT_0) {
         r.read_hr = d12p_rpl_read(rb, r.counts);
         r.have_counts = SUCCEEDED(r.read_hr);
      }
   }
   r.removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   d12p_rpl_info(idx, item, &r, &hit, &mismatch);
   /* 判定次序见文件头。设备已移除时栅栏、事件、Signal 与 SetEventOnCompletion 可能返回
    * DXGI_ERROR_DEVICE_REMOVED 一类的值：D3D12 文档对这几步只写"返回 D3D12 返回码之一"，
    * 没有逐一列出移除后的取值，所以按 GetDeviceRemovedReason 区分，不按返回值区分，
    * 先判移除。 */
   if (FAILED(r.close_hr))
      snprintf(why, sizeof(why), "a%u stage=close hr=0x%08lx", idx, (unsigned long)r.close_hr);
   else if (r.removed != S_OK)
      snprintf(why, sizeof(why), "a%u device removed: removed=0x%08lx exec_wait=%lu", idx, (unsigned long)r.removed,
               (unsigned long)r.exec_wait);
   else if (d12p_rpl_fence_why(idx, &r, why, sizeof(why))) {
      /* 原因已由 d12p_rpl_fence_why 写进 why */
   } else if (r.exec_wait != WAIT_OBJECT_0)
      snprintf(why, sizeof(why), "a%u wait not completed: exec_wait=%lu", idx, (unsigned long)r.exec_wait);
   else if (!r.have_counts)
      snprintf(why, sizeof(why), "a%u stage=read hr=0x%08lx", idx, (unsigned long)r.read_hr);
   else if (mismatch != 0u)
      snprintf(why, sizeof(why), "a%u counts differ from %s: mismatch_layers=%u layers_hit=%u/%u", idx,
               item->expect_text, mismatch, hit, D12P_RPL_LAYERS);
   else {
      d12p_test(item->name, 1, "");
      goto cleanup;
   }
   d12p_test(item->name, 0, why);
   goto cleanup;

setup_fail:
   r.setup_hr = FAILED(hr) ? hr : E_FAIL;
   if (dev != NULL)
      r.removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   d12p_rpl_info(idx, item, &r, &hit, &mismatch);
   snprintf(why, sizeof(why), "a%u stage=%s hr=0x%08lx", idx, stage, (unsigned long)r.setup_hr);
   d12p_test(item->name, 0, why);
cleanup:
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (zeros != NULL)
      zeros->lpVtbl->Release(zeros);
   if (counts != NULL)
      counts->lpVtbl->Release(counts);
   if (list4 != NULL)
      list4->lpVtbl->Release(list4);
   d12p_draw_pass_destroy(&pass);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (dev != NULL)
      dev->lpVtbl->Release(dev);
}

/* 入口：目标是硬件适配器，给 -warp 时只有 WARP 适配器；每个目标适配器按次序跑两项 */
static void
d12p_rpl_run(PfnD3D12CreateDevice create12)
{
   int targets = 0;

   for (unsigned i = 0; i < g_nad; i++) {
      if (!g_warp && g_ad[i].software)
         continue;
      targets++;
      for (unsigned k = 0; k < (unsigned)(sizeof(d12p_rpl_items) / sizeof(d12p_rpl_items[0])); k++)
         d12p_rpl_item_run(create12, i + 1u, (IUnknown *)g_ad[i].dxgi, &d12p_rpl_items[k]);
   }
   if (!targets)
      d12p_test("rpl_adapter", 0, "no hardware adapter (or WARP with -warp)");
}

#endif

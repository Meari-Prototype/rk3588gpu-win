/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_bgp.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-LOAD-BGP、D12-TEST-PCS
 *
 * d3d12probe 的 -bgp 组（文档 docs\d3d12\loading\background\ 与
 * docs\d3d12\testing\probe-compute\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_cache.h 之后包含一次，不单独编译。用那里的
 * 适配器表（g_ad、g_nad、g_warp、g_core）、建设备（d12p_create12）、计时（d12p_ticks、
 * d12p_us_since）、判定（d12p_test）、根签名与计算管线状态（d12p_pso_find、
 * d12p_pso_container_ok、d12p_pso_bind_desc、d12p_pso_open_rs、d12p_pso_open_cs）。
 *
 * 做法（离屏，不开窗口，不绘制）：
 *   每个目标适配器按 11_0 建设备，建不成（或给出 -core）时退回 1_0_CORE。
 *   1. bgp_caps：查 D3D12_FEATURE_D3D12_OPTIONS6，打印 BackgroundProcessingSupported；
 *      判：查询返回成功。
 *   2. bgp_mode：QueryInterface 取 ID3D12Device6（取不到时剩余子测试整组打 SKIP
 *      reason=no_device6）；further 预置为 TRUE，调用 SetBackgroundProcessingMode
 *      (ALLOWED, KEEP_ALL, NULL, &further)；判：hr 为 S_OK，并打印 further。
 *   3. bgp_commit：建一份计算管线状态（cs_root_uav_raw），CreateEventW 后调用
 *      SetBackgroundProcessingMode(ALLOWED, COMMIT_RESULTS, hEvent, &further)，
 *      WaitForSingleObject(hEvent, 5000)；判：hr 为 S_OK 且等到 WAIT_OBJECT_0，
 *      打印等待耗时（毫秒）与建管线耗时。
 *   4. bgp_disable：调用 SetBackgroundProcessingMode(DISABLE_BACKGROUND_WORK,
 *      KEEP_ALL, NULL, NULL) 并打印 hr，再建一份计算管线状态（cs_root_constants），
 *      最后恢复 ALLOWED；只记录，计入 pass。
 */
#ifndef D12PROBE_BGP_H
#define D12PROBE_BGP_H

#define D12P_BGP_TAG "D12P-BGP"

/* 跳过一个子测试并标记已出结果，格式与各组一致；只在本组设备已建出、准备打判定行时调用，
 * 返回后 g_test_reported 为 1 */
static void
d12p_bgp_skip(const char *name, unsigned idx, HRESULT hr, const char *reason)
{
   printf("TEST %-12s SKIP a%u hr=0x%08lx reason=%s\n", name, idx, (unsigned long)hr, reason);
   g_test_reported = 1;
}

/* 取已有计算着色器并建一份根签名与计算管线状态；只计 CreateComputePipelineState 耗时 */
static HRESULT
d12p_bgp_build_cs(ID3D12Device *dev, const char *shader, int with_const, unsigned const_dwords,
                  ID3D12PipelineState **out_pso, const char **out_stage, unsigned long long *out_us)
{
   const struct d12p_pso_dxil *sh = d12p_pso_find(shader);
   D3D12_ROOT_PARAMETER params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "container";
   HRESULT hr = E_FAIL;
   unsigned long long t0;

   *out_pso = NULL;
   *out_us = 0;
   if (!d12p_pso_container_ok(sh)) {
      *out_stage = stage;
      return E_FAIL;
   }
   d12p_pso_bind_desc(params, with_const ? 2u : 1u, 0, with_const, const_dwords, &ver);
   hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   if (FAILED(hr) || rs == NULL) {
      *out_stage = stage;
      return SUCCEEDED(hr) ? E_FAIL : hr;
   }
   stage = "pso";
   t0 = d12p_ticks();
   hr = d12p_pso_open_cs(dev, rs, sh, &pso);
   *out_us = d12p_us_since(t0);
   rs->lpVtbl->Release(rs);
   if (FAILED(hr) || pso == NULL) {
      if (pso != NULL)
         pso->lpVtbl->Release(pso);
      *out_stage = stage;
      return SUCCEEDED(hr) ? E_FAIL : hr;
   }
   *out_stage = stage;
   *out_pso = pso;
   return S_OK;
}

/* 11_0 建不成或给了 -core 时退回 1_0_CORE */
static ID3D12Device *
d12p_bgp_open_device(PfnD3D12CreateDevice create12, unsigned idx, IDXGIAdapter1 *ad, HRESULT *last_hr)
{
   static const struct {
      const char *name;
      D3D_FEATURE_LEVEL fl;
   } attempts[2] = {
      { "11_0", D3D_FEATURE_LEVEL_11_0 },
      { "1_0_core", D3D_FEATURE_LEVEL_1_0_CORE },
   };
   const int start = g_core ? 1 : 0;
   HRESULT hr = E_FAIL;

   for (int k = start; k < 2; k++) {
      D12P_DLLNOTES notes;
      ID3D12Device *dev = NULL;
      char lb[1024], ub[1024];
      unsigned long long us = 0;

      hr = d12p_create12(create12, (IUnknown *)ad, (unsigned)attempts[k].fl, &notes, &dev, &us);
      printf("D12P-CREATE a%u via=dxgi fl=%s hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", idx,
             attempts[k].name, (unsigned long)hr,
             d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
             d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
      if (SUCCEEDED(hr) && dev != NULL) {
         *last_hr = hr;
         return dev;
      }
      if (dev != NULL)
         dev->lpVtbl->Release(dev);
      if (SUCCEEDED(hr))
         hr = E_FAIL;
   }
   *last_hr = hr;
   return NULL;
}

static void
d12p_bgp_caps(unsigned idx, ID3D12Device *dev)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS6 opt6;
   HRESULT hr;
   char why[64] = "";

   memset(&opt6, 0, sizeof(opt6));
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS6, &opt6, (UINT)sizeof(opt6));
   printf("%s a%u test=bgp_caps hr=0x%08lx BackgroundProcessingSupported=%d\n", D12P_BGP_TAG, idx,
          (unsigned long)hr, SUCCEEDED(hr) ? (int)opt6.BackgroundProcessingSupported : 0);
   if (FAILED(hr))
      snprintf(why, sizeof(why), "hr=0x%08lx", (unsigned long)hr);
   d12p_test("bgp_caps", SUCCEEDED(hr), why);
}

static void
d12p_bgp_mode(unsigned idx, ID3D12Device6 *dev6)
{
   BOOL further = TRUE;
   HRESULT hr;
   char why[64] = "";

   hr = dev6->lpVtbl->SetBackgroundProcessingMode(dev6, D3D12_BACKGROUND_PROCESSING_MODE_ALLOWED,
                                                  D3D12_MEASUREMENTS_ACTION_KEEP_ALL, NULL, &further);
   printf("%s a%u test=bgp_mode hr=0x%08lx further=%d\n", D12P_BGP_TAG, idx, (unsigned long)hr,
          (int)further);
   if (hr != S_OK)
      snprintf(why, sizeof(why), "hr=0x%08lx", (unsigned long)hr);
   d12p_test("bgp_mode", hr == S_OK, why);
}

static void
d12p_bgp_commit(unsigned idx, ID3D12Device *dev, ID3D12Device6 *dev6)
{
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   unsigned long long pso_us = 0;
   HRESULT pso_hr;
   HANDLE ev = NULL;
   BOOL further = TRUE;
   HRESULT hr = E_FAIL;
   DWORD wait_rc = WAIT_FAILED;
   unsigned long long wait_us = 0;
   char why[160] = "";

   pso_hr = d12p_bgp_build_cs(dev, "cs_root_uav_raw", 0, 0u, &pso, &stage, &pso_us);
   if (FAILED(pso_hr) || pso == NULL) {
      printf("%s a%u test=bgp_commit shader=cs_root_uav_raw stage=%s pso_hr=0x%08lx pso_us=%llu "
             "pso_ms=%.3f\n",
             D12P_BGP_TAG, idx, stage, (unsigned long)pso_hr, pso_us, (double)pso_us / 1000.0);
      snprintf(why, sizeof(why), "stage=%s pso_hr=0x%08lx", stage, (unsigned long)pso_hr);
      d12p_test("bgp_commit", 0, why);
      return;
   }

   ev = CreateEventW(NULL, FALSE, FALSE, NULL);
   if (ev == NULL) {
      const DWORD err = GetLastError();

      pso->lpVtbl->Release(pso);
      printf("%s a%u test=bgp_commit shader=cs_root_uav_raw pso_hr=0x%08lx pso_us=%llu pso_ms=%.3f "
             "event_err=%lu\n",
             D12P_BGP_TAG, idx, (unsigned long)pso_hr, pso_us, (double)pso_us / 1000.0,
             (unsigned long)err);
      snprintf(why, sizeof(why), "CreateEventW err=%lu", (unsigned long)err);
      d12p_test("bgp_commit", 0, why);
      return;
   }

   {
      const unsigned long long t0 = d12p_ticks();

      hr = dev6->lpVtbl->SetBackgroundProcessingMode(dev6, D3D12_BACKGROUND_PROCESSING_MODE_ALLOWED,
                                                     D3D12_MEASUREMENTS_ACTION_COMMIT_RESULTS, ev,
                                                     &further);
      if (hr == S_OK)
         wait_rc = WaitForSingleObject(ev, 5000u);
      wait_us = d12p_us_since(t0);
   }

   printf("%s a%u test=bgp_commit shader=cs_root_uav_raw pso_hr=0x%08lx pso_us=%llu pso_ms=%.3f "
          "hr=0x%08lx further=%d wait=0x%08lx wait_ms=%.3f wait_us=%llu\n",
          D12P_BGP_TAG, idx, (unsigned long)pso_hr, pso_us, (double)pso_us / 1000.0, (unsigned long)hr,
          (int)further, (unsigned long)wait_rc, (double)wait_us / 1000.0, wait_us);
   if (hr != S_OK || wait_rc != WAIT_OBJECT_0)
      snprintf(why, sizeof(why), "hr=0x%08lx wait=0x%08lx", (unsigned long)hr, (unsigned long)wait_rc);

   CloseHandle(ev);
   pso->lpVtbl->Release(pso);
   d12p_test("bgp_commit", hr == S_OK && wait_rc == WAIT_OBJECT_0, why);
}

static void
d12p_bgp_disable(unsigned idx, ID3D12Device *dev, ID3D12Device6 *dev6)
{
   ID3D12PipelineState *pso = NULL;
   const char *pso_stage = "";
   unsigned long long pso_us = 0;
   HRESULT hr_dis;
   HRESULT pso_hr;
   HRESULT hr_rest;
   BOOL further = TRUE;

   hr_dis = dev6->lpVtbl->SetBackgroundProcessingMode(
       dev6, D3D12_BACKGROUND_PROCESSING_MODE_DISABLE_BACKGROUND_WORK,
       D3D12_MEASUREMENTS_ACTION_KEEP_ALL, NULL, NULL);
   pso_hr = d12p_bgp_build_cs(dev, "cs_root_constants", 1, 4u, &pso, &pso_stage, &pso_us);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   hr_rest = dev6->lpVtbl->SetBackgroundProcessingMode(
       dev6, D3D12_BACKGROUND_PROCESSING_MODE_ALLOWED, D3D12_MEASUREMENTS_ACTION_KEEP_ALL, NULL,
       &further);

   printf("%s a%u test=bgp_disable disable_hr=0x%08lx shader=cs_root_constants pso_stage=%s "
          "pso_hr=0x%08lx pso_us=%llu pso_ms=%.3f restore_hr=0x%08lx further=%d\n",
          D12P_BGP_TAG, idx, (unsigned long)hr_dis, pso_stage, (unsigned long)pso_hr, pso_us,
          (double)pso_us / 1000.0, (unsigned long)hr_rest, (int)further);
   d12p_test("bgp_disable", 1, "");
}

static void
d12p_bgp_run(PfnD3D12CreateDevice create12)
{
   for (unsigned i = 0; i < g_nad; i++) {
      const unsigned idx = i + 1u;
      HRESULT open_hr = E_FAIL;
      ID3D12Device *dev = d12p_bgp_open_device(create12, idx, g_ad[i].dxgi, &open_hr);
      ID3D12Device6 *dev6 = NULL;
      HRESULT qi_hr;

      if (dev == NULL) {
         d12p_bgp_skip("bgp_caps", idx, open_hr, "no_device");
         d12p_bgp_skip("bgp_mode", idx, open_hr, "no_device");
         d12p_bgp_skip("bgp_commit", idx, open_hr, "no_device");
         d12p_bgp_skip("bgp_disable", idx, open_hr, "no_device");
         continue;
      }

      d12p_bgp_caps(idx, dev);

      qi_hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device6, (void **)&dev6);
      if (FAILED(qi_hr) || dev6 == NULL) {
         if (dev6 != NULL)
            dev6->lpVtbl->Release(dev6);
         if (SUCCEEDED(qi_hr))
            qi_hr = E_NOINTERFACE;
         printf("%s a%u test=bgp_mode stage=qi_device6 hr=0x%08lx reason=no_device6\n", D12P_BGP_TAG,
                idx, (unsigned long)qi_hr);
         d12p_bgp_skip("bgp_mode", idx, qi_hr, "no_device6");
         d12p_bgp_skip("bgp_commit", idx, qi_hr, "no_device6");
         d12p_bgp_skip("bgp_disable", idx, qi_hr, "no_device6");
         dev->lpVtbl->Release(dev);
         continue;
      }

      d12p_bgp_mode(idx, dev6);
      d12p_bgp_commit(idx, dev, dev6);
      d12p_bgp_disable(idx, dev, dev6);

      dev6->lpVtbl->Release(dev6);
      {
         const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

         if (removed != S_OK)
            printf("D12P-DEV a%u device removed after bgp reason=0x%08lx\n", idx,
                   (unsigned long)removed);
      }
      dev->lpVtbl->Release(dev);
   }
}

#endif

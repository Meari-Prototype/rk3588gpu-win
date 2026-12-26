/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_device.c
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST
 *
 * d3d12probe 的 -caps 与 -device 步骤：逐项能力行（D12P-FEAT）、设备对象事实（D12P-DEVOBJ）、建拆循环
 * （-device 的 -loop 与 -devloop）、DXGI 枚举与适配器入表（含 -adapter 的取舍）、D12P-KMT 行与 DXCore 枚举。
 *
 * 从 d3d12probe.c 原样搬出（只做去 static、原型进 d3d12probe_priv.h、调整包含），次序与原文相同。
 * main 调用的五个入口去掉了 static，原型在 d3d12probe_priv.h；其余保持 static。
 */
#include "d3d12probe_priv.h"

static unsigned g_adapter_dropped;          /* 枚举时按 -adapter 放弃的适配器个数 */

/* ---- -device：能力查询、设备对象事实与建拆循环 ---------------------------- */

/* 能力行的公共前缀；字段由调用方追加后换行 */
static void
d12p_feat_head(unsigned idx, const char *flname, const char *feat, HRESULT hr)
{
   printf("D12P-FEAT a%u fl=%s feat=%s hr=0x%08lx", idx, flname, feat, (unsigned long)hr);
}

/* D12P-FEAT：对建出的设备逐项调用 CheckFeatureSupport，每项一行。
 * 查询失败时只写 hr、不写字段：失败时驱动可能未写入结构，写了会把垃圾当成结果。 */
static void
d12p_feat_lines(unsigned idx, const char *flname, ID3D12Device *dev)
{
   /* 最高功能等级：请求 12_0、11_0 与两个核心级，取能支持的最高一个 */
   {
      D3D12_FEATURE_DATA_FEATURE_LEVELS fl;
      memset(&fl, 0, sizeof(fl));
      fl.NumFeatureLevels = 4;
      fl.pFeatureLevelsRequested = g_req_levels;
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FEATURE_LEVELS, &fl, (UINT)sizeof(fl));
      d12p_feat_head(idx, flname, "feature_levels", hr);
      if (SUCCEEDED(hr))
         printf(" max=0x%x", (unsigned)fl.MaxSupportedFeatureLevel);
      printf("\n");
   }
   /* 资源绑定、平铺资源与资源堆三个层级 */
   {
      D3D12_FEATURE_DATA_D3D12_OPTIONS o;
      memset(&o, 0, sizeof(o));
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &o, (UINT)sizeof(o));
      d12p_feat_head(idx, flname, "d3d12_options", hr);
      if (SUCCEEDED(hr))
         printf(" binding=%u tiled=%u heap=%u", (unsigned)o.ResourceBindingTier, (unsigned)o.TiledResourcesTier,
                (unsigned)o.ResourceHeapTier);
      printf("\n");
   }
   /* 波操作、波宽上下限、总线程数与 64 位整数 */
   {
      D3D12_FEATURE_DATA_D3D12_OPTIONS1 o;
      memset(&o, 0, sizeof(o));
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS1, &o, (UINT)sizeof(o));
      d12p_feat_head(idx, flname, "d3d12_options1", hr);
      if (SUCCEEDED(hr))
         printf(" wave_ops=%u wave_min=%u wave_max=%u lanes=%u int64=%u", o.WaveOps ? 1u : 0u, o.WaveLaneCountMin,
                o.WaveLaneCountMax, o.TotalLaneCount, o.Int64ShaderOps ? 1u : 0u);
      printf("\n");
   }
   /* 复制队列时间戳与立即写入的队列标志 */
   {
      D3D12_FEATURE_DATA_D3D12_OPTIONS3 o;
      memset(&o, 0, sizeof(o));
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS3, &o, (UINT)sizeof(o));
      d12p_feat_head(idx, flname, "d3d12_options3", hr);
      if (SUCCEEDED(hr))
         printf(" copy_ts=%u imm_flags=0x%x", o.CopyQueueTimestampQueriesSupported ? 1u : 0u,
                (unsigned)o.WriteBufferImmediateSupportFlags);
      printf("\n");
   }
   /* 架构：UMA、缓存一致 UMA、分块渲染与独立 MMU；只看节点 0 */
   {
      D3D12_FEATURE_DATA_ARCHITECTURE1 a;
      memset(&a, 0, sizeof(a));
      a.NodeIndex = 0;
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ARCHITECTURE1, &a, (UINT)sizeof(a));
      d12p_feat_head(idx, flname, "architecture1", hr);
      if (SUCCEEDED(hr))
         printf(" uma=%u cc_uma=%u tbdr=%u iso_mmu=%u", a.UMA ? 1u : 0u, a.CacheCoherentUMA ? 1u : 0u,
                a.TileBasedRenderer ? 1u : 0u, a.IsolatedMMU ? 1u : 0u);
      printf("\n");
   }
   /* 最高着色器模型：max 是运行时写回的值，requested 是这次调用的输入值；一行写最后
    * 尝试的返回值 */
   {
      unsigned sm_max = 0, sm_requested = 0;
      const HRESULT hr = d12p_highest_sm(dev, &sm_max, &sm_requested);
      d12p_feat_head(idx, flname, "shader_model", hr);
      printf(" max=0x%x requested=0x%x\n", sm_max, sm_requested);
   }
   /* 每资源与每进程的 GPU 虚拟地址位数 */
   {
      D3D12_FEATURE_DATA_GPU_VIRTUAL_ADDRESS_SUPPORT g;
      memset(&g, 0, sizeof(g));
      const HRESULT hr =
          dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_GPU_VIRTUAL_ADDRESS_SUPPORT, &g, (UINT)sizeof(g));
      d12p_feat_head(idx, flname, "gpu_va", hr);
      if (SUCCEEDED(hr))
         printf(" per_res=%u per_proc=%u", g.MaxGPUVirtualAddressBitsPerResource,
                g.MaxGPUVirtualAddressBitsPerProcess);
      printf("\n");
   }
   /* 根签名版本：从 1.2 往下试；驱动可以降低请求的版本，写驱动写回的版本 */
   {
      HRESULT hr = E_FAIL;
      unsigned rs_max = 0;
      for (unsigned v = 0x3u; v >= 0x1u; v--) {
         D3D12_FEATURE_DATA_ROOT_SIGNATURE r;
         memset(&r, 0, sizeof(r));
         r.HighestVersion = (D3D_ROOT_SIGNATURE_VERSION)v;
         hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ROOT_SIGNATURE, &r, (UINT)sizeof(r));
         if (SUCCEEDED(hr)) {
            rs_max = (unsigned)r.HighestVersion;
            break;
         }
      }
      d12p_feat_head(idx, flname, "root_signature", hr);
      printf(" version=0x%x\n", rs_max);
   }
   /* 计算队列的高优先级 */
   {
      D3D12_FEATURE_DATA_COMMAND_QUEUE_PRIORITY q;
      memset(&q, 0, sizeof(q));
      q.CommandListType = D3D12_COMMAND_LIST_TYPE_COMPUTE;
      q.Priority = D3D12_COMMAND_QUEUE_PRIORITY_HIGH;
      const HRESULT hr =
          dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_COMMAND_QUEUE_PRIORITY, &q, (UINT)sizeof(q));
      d12p_feat_head(idx, flname, "cmd_queue_priority", hr);
      if (SUCCEEDED(hr))
         printf(" type=%u prio=%u supported=%u", (unsigned)q.CommandListType, q.Priority,
                q.PriorityForTypeIsSupported ? 1u : 0u);
      printf("\n");
   }
   /* 着色器缓存支持的各项 */
   {
      D3D12_FEATURE_DATA_SHADER_CACHE c;
      memset(&c, 0, sizeof(c));
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_SHADER_CACHE, &c, (UINT)sizeof(c));
      d12p_feat_head(idx, flname, "shader_cache", hr);
      if (SUCCEEDED(hr))
         printf(" flags=0x%x", (unsigned)c.SupportFlags);
      printf("\n");
   }
}

/* D12P-DEVOBJ：设备对象的节点数、四类描述符增量、移除原因与最后一次 Release
 * 的返回值；返回时设备已释放。 */
static void
d12p_devobj_line(unsigned idx, const char *flname, ID3D12Device *dev)
{
   const unsigned nodes = dev->lpVtbl->GetNodeCount(dev);
   const unsigned inc_cbv =
       dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   const unsigned inc_smp =
       dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
   const unsigned inc_rtv = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   const unsigned inc_dsv = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
   const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   const ULONG refs = dev->lpVtbl->Release(dev);
   printf("D12P-DEVOBJ a%u fl=%s nodes=%u desc_inc=%u,%u,%u,%u removed=0x%08lx refs=%lu\n", idx, flname, nodes,
          inc_cbv, inc_smp, inc_rtv, inc_dsv, (unsigned long)removed, (unsigned long)refs);
}

/* 一组建拆循环的结果。-device 的 -loop 与 -devloop 共用。 */
typedef struct D12P_LOOPSTAT {
   unsigned ok;         /* 建出的次数，不含预热 */
   unsigned first_fail; /* 第一个失败的序号，0 表示预热那一次失败 */
   int have_fail;
   int warm_ok;
   unsigned long fail_hr;
   unsigned handles0, handles1;     /* 循环前后的句柄数 */
   unsigned long long priv0, priv1; /* 循环前后的私有字节数 */
} D12P_LOOPSTAT;

/* 建拆设备 n 次：先建拆一次预热，记下进程用量，再建拆 n 次，再记一次。
 * 预热不计入 ok，用量也取自预热之后：第一次建会装载 DLL 并建立运行时缓存，计入前后
 * 的差值会被读成增长。 */
static void
d12p_create_destroy(D12P_LOOPSTAT *st, unsigned n, unsigned fl, IUnknown *adapter,
                    PfnD3D12CreateDevice create12)
{
   ID3D12Device *dev = NULL;

   memset(st, 0, sizeof(*st));
   HRESULT hr = create12(adapter, (D3D_FEATURE_LEVEL)fl, &IID_ID3D12Device, (void **)&dev);
   st->warm_ok = SUCCEEDED(hr) && dev != NULL;
   if (dev != NULL)
      dev->lpVtbl->Release(dev);
   if (!st->warm_ok) {
      st->have_fail = 1;
      st->fail_hr = (unsigned long)hr;
   }
   d12p_proc_usage(&st->handles0, &st->priv0);
   for (unsigned i = 1; i <= n; i++) {
      dev = NULL;
      hr = create12(adapter, (D3D_FEATURE_LEVEL)fl, &IID_ID3D12Device, (void **)&dev);
      if (SUCCEEDED(hr) && dev != NULL) {
         st->ok++;
         dev->lpVtbl->Release(dev);
         continue;
      }
      if (dev != NULL)
         dev->lpVtbl->Release(dev);
      if (!st->have_fail) {
         st->have_fail = 1;
         st->first_fail = i;
         st->fail_hr = (unsigned long)hr;
      }
   }
   d12p_proc_usage(&st->handles1, &st->priv1);
}

/* first_fail 字段：第一个失败的序号与返回值，全部建出时为 - */
static void
d12p_print_first_fail(const D12P_LOOPSTAT *st)
{
   if (st->have_fail)
      printf("%u:0x%08lx", st->first_fail, st->fail_hr);
   else
      printf("-");
}

/* -device 的建拆循环行。返回 1 = 预热与 g_loop_n 次都建出。 */
static int
d12p_loop(unsigned idx, const char *flname, unsigned fl, IUnknown *adapter, PfnD3D12CreateDevice create12)
{
   D12P_LOOPSTAT st;

   d12p_create_destroy(&st, g_loop_n, fl, adapter, create12);
   printf("D12P-LOOP a%u fl=%s n=%u ok=%u first_fail=", idx, flname, g_loop_n, st.ok);
   d12p_print_first_fail(&st);
   printf(" handles=%u->%u private_kb=%llu->%llu\n", st.handles0, st.handles1, st.priv0 / 1024ull,
          st.priv1 / 1024ull);
   return st.warm_ok && st.ok == g_loop_n;
}

/* -device：每个目标适配器按两个核心级各建一次设备，对建出的设备打能力行与设备对象行，
 * 再对第一个建出的等级做建拆循环。返回 1 = 跑过的循环都建出。 */
int
d12p_device_mode(PfnD3D12CreateDevice create12)
{
   static const struct { const char *name; unsigned fl; } levels[2] = {
      { "1_0_core", D3D_FEATURE_LEVEL_1_0_CORE },
      { "1_0_generic", D3D_FEATURE_LEVEL_1_0_GENERIC },
   };
   int ran_loop = 0, all_ok = 1;

   for (unsigned i = 0; i < g_nad; i++) {
      const char *first_name = NULL;
      unsigned first_fl = 0;
      for (int f = 0; f < 2; f++) {
         D12P_DLLNOTES notes;
         ID3D12Device *dev = NULL;
         char lb[1024], ub[1024];
         unsigned long long us = 0;
         const HRESULT hr =
             d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, levels[f].fl, &notes, &dev, &us);
         printf("D12P-CREATE a%u via=dxgi fl=%s hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", i + 1u,
                levels[f].name, (unsigned long)hr, d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
                d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
         if (dev == NULL)
            continue;
         d12p_feat_lines(i + 1u, levels[f].name, dev);
         d12p_devobj_line(i + 1u, levels[f].name, dev); /* 内部释放设备 */
         if (first_name == NULL) {
            first_name = levels[f].name;
            first_fl = levels[f].fl;
         }
      }
      /* 第 2 步一次也没建出的适配器不做循环 */
      if (first_name != NULL) {
         ran_loop = 1;
         if (!d12p_loop(i + 1u, first_name, first_fl, (IUnknown *)g_ad[i].dxgi, create12))
            all_ok = 0;
      }
   }
   if (ran_loop)
      d12p_test("device_loop", all_ok, all_ok ? "" : "a create/destroy iteration failed");
   else
      fprintf(stderr, "d3d12probe: no device was created, -device loop skipped\n");
   return all_ok;
}

/* -devloop：对每个目标适配器按 1_0_CORE 建拆设备 g_devloop_n 次，不查能力。返回 1 =
 * 跑过的循环都建出。
 * 调用条件：g_nad 至少为 1。g_nad 为 0 时，main 写出原因并计入 fail，不调用本函数。
 * 只打印前后两次的句柄数与私有字节数，不判定增长：模块装载与堆缓存会让差值抖动，
 * 判定条件只看建出次数；前后两次的数值留给人工与同一进程的其它适配器对照。 */
int
d12p_devloop_mode(PfnD3D12CreateDevice create12)
{
   int all_ok = 1;

   for (unsigned i = 0; i < g_nad; i++) {
      D12P_LOOPSTAT st;

      d12p_create_destroy(&st, g_devloop_n, D3D_FEATURE_LEVEL_1_0_CORE, (IUnknown *)g_ad[i].dxgi, create12);
      printf("D12P-DEVLOOP a%u fl=1_0_core n=%u ok=%u first_fail=", i + 1u, g_devloop_n, st.ok);
      d12p_print_first_fail(&st);
      printf(" handles=%u->%u private_bytes=%llu->%llu\n", st.handles0, st.handles1, st.priv0, st.priv1);
      if (!st.warm_ok || st.ok != g_devloop_n)
         all_ok = 0;
   }
   d12p_test("devloop", all_ok, all_ok ? "" : "a create/destroy iteration failed");
   return all_ok;
}

/* 适配器入表（取得引用），表满时释放并丢弃 */
static void
d12p_take_adapter(IDXGIAdapter1 *a)
{
   if (g_nad >= D12P_MAX_AD) {
      a->lpVtbl->Release(a);
      return;
   }
   DXGI_ADAPTER_DESC1 d;
   memset(&d, 0, sizeof(d));
   if (SUCCEEDED(a->lpVtbl->GetDesc1(a, &d))) {
      /* -device、-devloop、-mem、-pso、-queue、-bind、-cmd、-compute、-hang、-tex、-sm6、-bgp、-vcaps、-vres、-vdec、-vhist、
       * -vdeclegacy、-vdecjpeg、-venc、-vproc、-vlut 与 -vaux 要测的是本项目装在硬件上的驱动：软件适配器（Basic Render
       * Driver）除 -warp 指定的 WARP 适配器外都不是目标，释放后不入表（WARP 没有视频，视频组不与 -warp 同用）。 */
      if ((g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute || g_hang || g_tex || g_sm6 ||
           g_bgp || g_vcaps || g_vres || g_vdec || g_vhist || g_vdeclegacy || g_vdecjpeg || g_venc || g_vproc || g_vlut || g_vaux) &&
          !g_warp &&
          (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
         a->lpVtbl->Release(a);
         return;
      }
      /* -adapter：first 只留第一个硬件适配器（表里已有一个，或这一个是软件适配器时放弃），
       * <high>:<low> 只留 LUID 相同的那一个 */
      if ((g_adapter_pick == D12P_PICK_FIRST && (g_nad != 0 || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))) ||
          (g_adapter_pick == D12P_PICK_LUID && ((uint32_t)d.AdapterLuid.HighPart != g_adapter_luid_hi ||
                                                (uint32_t)d.AdapterLuid.LowPart != g_adapter_luid_lo))) {
         g_adapter_dropped++;
         a->lpVtbl->Release(a);
         return;
      }
      D12P_ADAPTER *p = &g_ad[g_nad++];
      p->dxgi = a;
      p->luid = d.AdapterLuid;
      d12p_w2u(d.Description, p->desc, sizeof(p->desc));
      p->ven = d.VendorId;
      p->dev = d.DeviceId;
      p->software = (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) ? 1 : 0;
   } else {
      a->lpVtbl->Release(a);
   }
}

/* D12P-ADAPTER：枚举 DXGI（-warp 下只取 WARP 适配器）。返回枚举是否可用。 */
int
d12p_enum_dxgi(void)
{
   IDXGIFactory1 *fac = NULL;
   const int fac_ok = SUCCEEDED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&fac));
   g_nad = 0;
   if (fac_ok) {
      if (g_warp) {
         IDXGIFactory4 *fac4 = NULL;
         if (SUCCEEDED(fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory4, (void **)&fac4))) {
            IDXGIAdapter1 *a = NULL;
            if (SUCCEEDED(fac4->lpVtbl->EnumWarpAdapter(fac4, &IID_IDXGIAdapter1, (void **)&a)))
               d12p_take_adapter(a); /* 引用交给 g_ad */
            fac4->lpVtbl->Release(fac4);
         }
      } else {
         for (unsigned i = 0; g_nad < D12P_MAX_AD; i++) {
            IDXGIAdapter1 *a = NULL;
            if (fac->lpVtbl->EnumAdapters1(fac, (UINT)i, &a) != S_OK)
               break;
            d12p_take_adapter(a);
         }
      }
   }
   for (unsigned i = 0; i < g_nad; i++) {
      const D12P_ADAPTER *p = &g_ad[i];
      printf("D12P-ADAPTER a%u luid=%x:%x desc=\"%s\" ven=0x%x dev=0x%x software=%u\n",
             i + 1u, (unsigned)p->luid.HighPart, (unsigned)p->luid.LowPart, p->desc, p->ven, p->dev,
             (unsigned)p->software);
   }
   /* -adapter 的选法与放弃的个数：表里只剩一行 D12P-ADAPTER 时，读者据此知道是有意选的 */
   if (g_adapter_pick == D12P_PICK_FIRST)
      printf("D12P-ADAPTER-PICK mode=first kept=%u dropped=%u\n", g_nad, g_adapter_dropped);
   else if (g_adapter_pick == D12P_PICK_LUID)
      printf("D12P-ADAPTER-PICK mode=luid luid=%x:%x kept=%u dropped=%u\n", (unsigned)g_adapter_luid_hi,
             (unsigned)g_adapter_luid_lo, g_nad, g_adapter_dropped);
   return fac_ok && g_nad >= 1;
}

/* D12P-KMT：一个适配器四个接口的用户态驱动文件名。返回适配器是否打开成功。 */
int
d12p_kmt_line(unsigned idx, const LUID *luid)
{
   D3DKMT_OPENADAPTERFROMLUID oa;
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = *luid;
   const NTSTATUS st = D3DKMTOpenAdapterFromLuid(&oa);
   const int open_ok = (st == 0);
   printf("D12P-KMT a%u", idx);
   for (unsigned v = (unsigned)KMTUMDVERSION_DX9; v <= (unsigned)KMTUMDVERSION_DX12; v++) {
      /* 打开失败时四项都打打开的返回码；查询失败打 status_ 码（被测结果） */
      char buf[D12P_NAME_LEN];
      buf[0] = '\0';
      NTSTATUS q = st;
      if (open_ok) {
         D3DKMT_UMDFILENAMEINFO u;
         D3DKMT_QUERYADAPTERINFO qi;
         memset(&u, 0, sizeof(u));
         memset(&qi, 0, sizeof(qi));
         u.Version = (KMTUMDVERSION)v;
         qi.hAdapter = oa.hAdapter;
         qi.Type = KMTQAITYPE_UMDRIVERNAME;
         qi.pPrivateDriverData = &u;
         qi.PrivateDriverDataSize = (UINT)sizeof(u);
         q = D3DKMTQueryAdapterInfo(&qi);
         if (q == 0) {
            u.UmdFileName[MAX_PATH - 1] = 0;
            d12p_w2u(u.UmdFileName, buf, sizeof(buf));
         }
      }
      if (q == 0)
         printf(" umd%u=%s", v + 9u, buf); /* umd9 ～ umd12 */
      else
         printf(" umd%u=status_0x%08lx", v + 9u, (unsigned long)q);
   }
   printf("\n");
   if (open_ok) {
      D3DKMT_CLOSEADAPTER ca;
      memset(&ca, 0, sizeof(ca));
      ca.hAdapter = oa.hAdapter;
      D3DKMTCloseAdapter(&ca);
   }
   return open_ok;
}

/* ---- DXCore 步骤 ---------------------------------------------------------- */

static const struct { const char *name; const GUID *guid; } D12P_DXC_ATTRS[4] = {
   { "d3d11_graphics",     &D12P_ATTR_D3D11_GRAPHICS },
   { "d3d12_graphics",     &D12P_ATTR_D3D12_GRAPHICS },
   { "d3d12_core_compute", &D12P_ATTR_D3D12_CORE_COMPUTE },
   { "d3d12_generic_ml",   &D12P_ATTR_D3D12_GENERIC_ML },
};

/* 按四个属性各取一次适配器列表，打 D12P-DXCORE 行。返回 1 = 四个列表都取得。 */
int
d12p_enum_dxcore(D12P_DXC_FACTORY *dcf, D12P_DXC_LIST *lists[4], HRESULT *hrs)
{
   int all = (dcf != NULL);
   for (int k = 0; k < 4; k++) {
      hrs[k] = E_FAIL;
      lists[k] = NULL;
      if (all)
         hrs[k] = dcf->lpVtbl->CreateAdapterList(dcf, 1, D12P_DXC_ATTRS[k].guid,
                                                 &D12P_IID_IDXCoreAdapterList, (void **)&lists[k]);
      unsigned cnt = 0;
      if (lists[k] != NULL)
         cnt = lists[k]->lpVtbl->GetAdapterCount(lists[k]);
      printf("D12P-DXCORE attr=%s hr=0x%08lx count=%u luids=", D12P_DXC_ATTRS[k].name,
             (unsigned long)hrs[k], cnt);
      for (unsigned j = 0; j < cnt; j++) {
         D12P_DXC_ADAPTER *ca = NULL;
         LUID l;
         memset(&l, 0, sizeof(l));
         if (lists[k]->lpVtbl->GetAdapter(lists[k], j, &D12P_IID_IDXCoreAdapter, (void **)&ca) == S_OK &&
             SUCCEEDED(ca->lpVtbl->GetProperty(ca, D12P_DXC_PROP_INSTANCELUID, sizeof(l), &l)))
            printf("%s%x:%x", j ? "," : "", (unsigned)l.HighPart, (unsigned)l.LowPart);
         else
            printf("%snull", j ? "," : "");
         if (ca != NULL)
            ca->lpVtbl->Release(ca);
      }
      printf("\n");
      if (!SUCCEEDED(hrs[k]))
         all = 0;
   }
   return all;
}

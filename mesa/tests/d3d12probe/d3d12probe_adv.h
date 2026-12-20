/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_adv.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -adv 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_gfx.h 之后包含一次，不单独编译。复用公共的
 * 判定、缓冲与队列建法，-compute 的命令三件套，-cmd 的图样、执行等待与逐字节比对，
 * 以及图形组的 11_0 checked 运行器。整组不开窗口、不画任何东西。
 *
 * 子测试（每项一行 TEST <名> PASS|FAIL）：
 *   adv_caps          以六次查询读平铺资源、深度边界、仅 SRV 的三维平铺、采样器反馈、
 *                     网格着色层级与受保护资源会话的七项能力（采样器反馈与网格着色层级
 *                     同在 OPTIONS7），打印各项 hr 与取值；只判查询成功，不判取值。
 *   adv_prot_caps     再查受保护会话支持、类型数与类型列表；PASS 要求三次查询成功、
 *                     Support 为 NONE、类型数与 TYPES 返回的 Count 都为 0。
 *   adv_prot_create   QI ID3D12Device4，以 NodeMask=0、FLAGS_NONE 建受保护会话；
 *                     PASS 要求 QI 成功且建立失败，建出对象也判 FAIL 并释放。
 *   adv_prot_set_null QI ID3D12GraphicsCommandList3，SetProtectedResourceSession(NULL)
 *                     后录 256 字节上传堆→默认堆→回读堆拷贝，关闭、执行并等栅栏，
 *                     逐字节比对，且 Close 与 GetDeviceRemovedReason 都为 S_OK。
 *   adv_til3d_reserved 建 64×64×32、R8G8B8A8_UNORM、单 mip、单采样、
 *                     64KB_UNDEFINED_SWIZZLE 的 TEXTURE3D 保留资源；只记录，恒 PASS。
 *
 * 明细行的前缀是 D12P-ADV；末行 RESULT 由 main 打印。核心级整组 SKIP 与换设备由
 * d12p_gfx_run_group_checked 处理；子测试提前返回而没有判定时由运行器记 FAIL。
 */
#ifndef D12PROBE_ADV_H
#define D12PROBE_ADV_H

#define D12P_ADV_TAG "D12P-ADV"
#define D12P_ADV_COPY_BYTES 256

/* -adv：七项能力、受保护会话三项与三维保留资源一项（11_0 设备；-warp 时测 WARP） */
static int g_adv;

/* 六个能力查询共用一份结果。prot_caps 另做 TYPES 查询，保留 Count=0、pTypes=NULL
 * 这一最小调用形状；WARP 应在没有受保护会话类型时接受它。 */
typedef struct D12P_ADV_CAPS {
   D3D12_FEATURE_DATA_D3D12_OPTIONS options;
   D3D12_FEATURE_DATA_D3D12_OPTIONS2 options2;
   D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5;
   D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7;
   D3D12_FEATURE_DATA_PROTECTED_RESOURCE_SESSION_SUPPORT prot_support;
   D3D12_FEATURE_DATA_PROTECTED_RESOURCE_SESSION_TYPE_COUNT prot_count;
   D3D12_FEATURE_DATA_PROTECTED_RESOURCE_SESSION_TYPES prot_types;
   HRESULT options_hr;
   HRESULT options2_hr;
   HRESULT options5_hr;
   HRESULT options7_hr;
   HRESULT prot_support_hr;
   HRESULT prot_count_hr;
   HRESULT prot_types_hr;
} D12P_ADV_CAPS;

static void
d12p_adv_query_caps(ID3D12Device *dev, D12P_ADV_CAPS *caps, int query_types)
{
   memset(caps, 0, sizeof(*caps));
   caps->options_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &caps->options,
                                                       (UINT)sizeof(caps->options));
   caps->options2_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS2, &caps->options2,
                                                        (UINT)sizeof(caps->options2));
   caps->options5_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS5, &caps->options5,
                                                        (UINT)sizeof(caps->options5));
   caps->options7_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS7, &caps->options7,
                                                        (UINT)sizeof(caps->options7));
   caps->prot_support_hr = dev->lpVtbl->CheckFeatureSupport(
       dev, D3D12_FEATURE_PROTECTED_RESOURCE_SESSION_SUPPORT, &caps->prot_support,
       (UINT)sizeof(caps->prot_support));
   caps->prot_count_hr = dev->lpVtbl->CheckFeatureSupport(
       dev, D3D12_FEATURE_PROTECTED_RESOURCE_SESSION_TYPE_COUNT, &caps->prot_count,
       (UINT)sizeof(caps->prot_count));
   if (query_types) {
      caps->prot_types.Count = 0;
      caps->prot_types.pTypes = NULL;
      caps->prot_types_hr = dev->lpVtbl->CheckFeatureSupport(
          dev, D3D12_FEATURE_PROTECTED_RESOURCE_SESSION_TYPES, &caps->prot_types,
          (UINT)sizeof(caps->prot_types));
   }
}

static void
d12p_adv_caps(unsigned idx, ID3D12Device *dev)
{
   D12P_ADV_CAPS caps;
   char why[160] = "";

   d12p_adv_query_caps(dev, &caps, 0);
   printf(D12P_ADV_TAG " a%u test=adv_caps feature=OPTIONS field=TiledResourcesTier hr=0x%08lx value=%u\n", idx,
          (unsigned long)caps.options_hr, (unsigned)caps.options.TiledResourcesTier);
   printf(D12P_ADV_TAG " a%u test=adv_caps feature=OPTIONS2 field=DepthBoundsTestSupported hr=0x%08lx value=%u\n",
          idx, (unsigned long)caps.options2_hr, (unsigned)caps.options2.DepthBoundsTestSupported);
   printf(D12P_ADV_TAG " a%u test=adv_caps feature=OPTIONS5 field=SRVOnlyTiledResourceTier3 hr=0x%08lx value=%u\n",
          idx, (unsigned long)caps.options5_hr, (unsigned)caps.options5.SRVOnlyTiledResourceTier3);
   printf(D12P_ADV_TAG " a%u test=adv_caps feature=OPTIONS7 field=SamplerFeedbackTier hr=0x%08lx value=%u\n", idx,
          (unsigned long)caps.options7_hr, (unsigned)caps.options7.SamplerFeedbackTier);
   /* 网格着色层级只记录读数：本驱动在内部设备同时支持网格与任务着色器时报 TIER_1（10），
    * 否则报 0。网格与放大着色器的行为由 -mesh 组核对。 */
   printf(D12P_ADV_TAG " a%u test=adv_caps feature=OPTIONS7 field=MeshShaderTier hr=0x%08lx value=%u\n", idx,
          (unsigned long)caps.options7_hr, (unsigned)caps.options7.MeshShaderTier);
   printf(D12P_ADV_TAG
          " a%u test=adv_caps feature=PROTECTED_RESOURCE_SESSION_SUPPORT field=Support hr=0x%08lx value=%u\n",
          idx, (unsigned long)caps.prot_support_hr, (unsigned)caps.prot_support.Support);
   printf(D12P_ADV_TAG
          " a%u test=adv_caps feature=PROTECTED_RESOURCE_SESSION_TYPE_COUNT field=Count hr=0x%08lx value=%u\n",
          idx, (unsigned long)caps.prot_count_hr, (unsigned)caps.prot_count.Count);

   if (FAILED(caps.options_hr))
      snprintf(why, sizeof(why), "OPTIONS hr=0x%08lx", (unsigned long)caps.options_hr);
   else if (FAILED(caps.options2_hr))
      snprintf(why, sizeof(why), "OPTIONS2 hr=0x%08lx", (unsigned long)caps.options2_hr);
   else if (FAILED(caps.options5_hr))
      snprintf(why, sizeof(why), "OPTIONS5 hr=0x%08lx", (unsigned long)caps.options5_hr);
   else if (FAILED(caps.options7_hr))
      snprintf(why, sizeof(why), "OPTIONS7 hr=0x%08lx", (unsigned long)caps.options7_hr);
   else if (FAILED(caps.prot_support_hr))
      snprintf(why, sizeof(why), "PROTECTED_RESOURCE_SESSION_SUPPORT hr=0x%08lx",
               (unsigned long)caps.prot_support_hr);
   else if (FAILED(caps.prot_count_hr))
      snprintf(why, sizeof(why), "PROTECTED_RESOURCE_SESSION_TYPE_COUNT hr=0x%08lx",
               (unsigned long)caps.prot_count_hr);
   d12p_test("adv_caps", why[0] == '\0', why);
}

static void
d12p_adv_prot_caps(unsigned idx, ID3D12Device *dev)
{
   D12P_ADV_CAPS caps;
   char why[256] = "";
   int ok;

   d12p_adv_query_caps(dev, &caps, 1);
   printf(D12P_ADV_TAG " a%u test=adv_prot_caps stage=support hr=0x%08lx Support=%u\n", idx,
          (unsigned long)caps.prot_support_hr, (unsigned)caps.prot_support.Support);
   printf(D12P_ADV_TAG " a%u test=adv_prot_caps stage=type_count hr=0x%08lx Count=%u\n", idx,
          (unsigned long)caps.prot_count_hr, (unsigned)caps.prot_count.Count);
   printf(D12P_ADV_TAG " a%u test=adv_prot_caps stage=types hr=0x%08lx Count=%u pTypes=NULL\n", idx,
          (unsigned long)caps.prot_types_hr, (unsigned)caps.prot_types.Count);

   ok = SUCCEEDED(caps.prot_support_hr) && SUCCEEDED(caps.prot_count_hr) && SUCCEEDED(caps.prot_types_hr) &&
        caps.prot_support.Support == D3D12_PROTECTED_RESOURCE_SESSION_SUPPORT_FLAG_NONE &&
        caps.prot_count.Count == 0 && caps.prot_types.Count == 0;
   if (FAILED(caps.prot_support_hr))
      snprintf(why, sizeof(why), "support_hr=0x%08lx", (unsigned long)caps.prot_support_hr);
   else if (FAILED(caps.prot_count_hr))
      snprintf(why, sizeof(why), "type_count_hr=0x%08lx", (unsigned long)caps.prot_count_hr);
   else if (FAILED(caps.prot_types_hr))
      snprintf(why, sizeof(why), "types_hr=0x%08lx", (unsigned long)caps.prot_types_hr);
   else if (caps.prot_support.Support != D3D12_PROTECTED_RESOURCE_SESSION_SUPPORT_FLAG_NONE)
      snprintf(why, sizeof(why), "Support=%u expected=NONE", (unsigned)caps.prot_support.Support);
   else if (caps.prot_count.Count != 0 || caps.prot_types.Count != 0)
      snprintf(why, sizeof(why), "type_count=%u types_count=%u expected=0", (unsigned)caps.prot_count.Count,
               (unsigned)caps.prot_types.Count);
   d12p_test("adv_prot_caps", ok, why);
}

static void
d12p_adv_prot_create(unsigned idx, ID3D12Device *dev)
{
   ID3D12Device4 *dev4 = NULL;
   ID3D12ProtectedResourceSession *session = NULL;
   D3D12_PROTECTED_RESOURCE_SESSION_DESC desc;
   HRESULT qi_hr;
   HRESULT create_hr = E_FAIL;
   char why[160] = "";
   int ok;

   memset(&desc, 0, sizeof(desc));
   desc.NodeMask = 0;
   desc.Flags = D3D12_PROTECTED_RESOURCE_SESSION_FLAG_NONE;
   qi_hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device4, (void **)&dev4);
   if (SUCCEEDED(qi_hr) && dev4 != NULL)
      create_hr = dev4->lpVtbl->CreateProtectedResourceSession(
          dev4, &desc, &IID_ID3D12ProtectedResourceSession, (void **)&session);
   printf(D12P_ADV_TAG
          " a%u test=adv_prot_create qi_hr=0x%08lx NodeMask=0 Flags=NONE create_hr=0x%08lx created=%u\n",
          idx, (unsigned long)qi_hr, (unsigned long)create_hr, session != NULL ? 1u : 0u);

   ok = SUCCEEDED(qi_hr) && dev4 != NULL && FAILED(create_hr) && session == NULL;
   if (FAILED(qi_hr) || dev4 == NULL)
      snprintf(why, sizeof(why), "qi_device4_hr=0x%08lx", (unsigned long)qi_hr);
   else if (SUCCEEDED(create_hr) || session != NULL)
      snprintf(why, sizeof(why), "create unexpectedly succeeded hr=0x%08lx created=%u",
               (unsigned long)create_hr, session != NULL ? 1u : 0u);
   if (session != NULL)
      session->lpVtbl->Release(session);
   if (dev4 != NULL)
      dev4->lpVtbl->Release(dev4);
   d12p_test("adv_prot_create", ok, why);
}

static void
d12p_adv_prot_set_null(unsigned idx, ID3D12Device *dev)
{
   D12P_COMPUTE_PASS pass;
   D12P_CMD_RUN run;
   ID3D12Resource *up = NULL, *middle = NULL, *readback = NULL;
   ID3D12GraphicsCommandList3 *list3 = NULL;
   HRESULT pass_hr, up_hr = E_FAIL, middle_hr = E_FAIL, readback_hr = E_FAIL;
   HRESULT qi_hr = E_FAIL, write_hr = E_FAIL, close_hr = E_FAIL, read_hr = E_FAIL, removed_hr;
   UINT64 diff = D12P_ADV_COPY_BYTES;
   char why[256] = "";
   char runwhy[160] = "";
   int recorded = 0;
   int ok;

   memset(&run, 0, sizeof(run));
   run.fence_hr = E_FAIL;
   run.signal_hr = E_FAIL;
   run.set_hr = E_FAIL;
   run.wait = WAIT_FAILED;
   pass_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &pass);
   if (SUCCEEDED(pass_hr) && pass.list != NULL) {
      qi_hr = pass.list->lpVtbl->QueryInterface(pass.list, &IID_ID3D12GraphicsCommandList3, (void **)&list3);
      up_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, D12P_ADV_COPY_BYTES, D3D12_RESOURCE_FLAG_NONE, &up);
      middle_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_ADV_COPY_BYTES,
                                     D3D12_RESOURCE_FLAG_NONE, &middle);
      readback_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_ADV_COPY_BYTES,
                                       D3D12_RESOURCE_FLAG_NONE, &readback);
      if (SUCCEEDED(up_hr) && up != NULL)
         write_hr = d12p_cmd_write_pattern(up, D12P_ADV_COPY_BYTES);
      if (SUCCEEDED(qi_hr) && list3 != NULL && SUCCEEDED(up_hr) && up != NULL && SUCCEEDED(middle_hr) &&
          middle != NULL && SUCCEEDED(readback_hr) && readback != NULL && SUCCEEDED(write_hr)) {
         list3->lpVtbl->SetProtectedResourceSession(list3, NULL);
         pass.list->lpVtbl->CopyBufferRegion(pass.list, middle, 0, up, 0, D12P_ADV_COPY_BYTES);
         pass.list->lpVtbl->CopyBufferRegion(pass.list, readback, 0, middle, 0, D12P_ADV_COPY_BYTES);
         recorded = 1;
         close_hr = pass.list->lpVtbl->Close(pass.list);
         if (SUCCEEDED(close_hr)) {
            d12p_cmd_execute_wait(dev, pass.queue, pass.list, &run);
            if (run.wait == WAIT_OBJECT_0)
               read_hr = d12p_cmd_read_compare(readback, D12P_ADV_COPY_BYTES, d12p_cmd_pattern_byte, &diff);
         }
      }
   }
   removed_hr = dev->lpVtbl->GetDeviceRemovedReason(dev);
   d12p_cmd_run_why(&run, runwhy, sizeof(runwhy));
   printf(D12P_ADV_TAG
          " a%u test=adv_prot_set_null pass_hr=0x%08lx up_hr=0x%08lx default_hr=0x%08lx readback_hr=0x%08lx "
          "qi_hr=0x%08lx write_hr=0x%08lx recorded=%u close_hr=0x%08lx fence_hr=0x%08lx signal_hr=0x%08lx "
          "set_event_hr=0x%08lx wait=%lu read_hr=0x%08lx diff=%llu removed=0x%08lx\n",
          idx, (unsigned long)pass_hr, (unsigned long)up_hr, (unsigned long)middle_hr, (unsigned long)readback_hr,
          (unsigned long)qi_hr, (unsigned long)write_hr, recorded ? 1u : 0u, (unsigned long)close_hr,
          (unsigned long)run.fence_hr, (unsigned long)run.signal_hr, (unsigned long)run.set_hr,
          (unsigned long)run.wait, (unsigned long)read_hr, (unsigned long long)diff, (unsigned long)removed_hr);

   ok = SUCCEEDED(pass_hr) && SUCCEEDED(up_hr) && up != NULL && SUCCEEDED(middle_hr) && middle != NULL &&
        SUCCEEDED(readback_hr) && readback != NULL && SUCCEEDED(qi_hr) && list3 != NULL && SUCCEEDED(write_hr) &&
        recorded && close_hr == S_OK && SUCCEEDED(run.fence_hr) && SUCCEEDED(run.signal_hr) &&
        SUCCEEDED(run.set_hr) && run.wait == WAIT_OBJECT_0 && SUCCEEDED(read_hr) && diff == 0 && removed_hr == S_OK;
   if (FAILED(pass_hr) || pass.list == NULL)
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   else if (FAILED(qi_hr) || list3 == NULL)
      snprintf(why, sizeof(why), "qi_list3_hr=0x%08lx", (unsigned long)qi_hr);
   else if (FAILED(up_hr) || FAILED(middle_hr) || FAILED(readback_hr) || up == NULL || middle == NULL ||
            readback == NULL)
      snprintf(why, sizeof(why), "buffer up=0x%08lx default=0x%08lx readback=0x%08lx", (unsigned long)up_hr,
               (unsigned long)middle_hr, (unsigned long)readback_hr);
   else if (FAILED(write_hr))
      snprintf(why, sizeof(why), "write_hr=0x%08lx", (unsigned long)write_hr);
   else if (close_hr != S_OK)
      snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_hr);
   else if (runwhy[0] != '\0')
      snprintf(why, sizeof(why), "%s", runwhy);
   else if (FAILED(read_hr) || diff != 0)
      snprintf(why, sizeof(why), "read_hr=0x%08lx diff=%llu", (unsigned long)read_hr, (unsigned long long)diff);
   else if (removed_hr != S_OK)
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed_hr);

   if (list3 != NULL)
      list3->lpVtbl->Release(list3);
   if (readback != NULL)
      readback->lpVtbl->Release(readback);
   if (middle != NULL)
      middle->lpVtbl->Release(middle);
   if (up != NULL)
      up->lpVtbl->Release(up);
   d12p_compute_pass_destroy(&pass);
   d12p_test("adv_prot_set_null", ok, why);
}

static void
d12p_adv_til3d_reserved(unsigned idx, ID3D12Device *dev)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS options;
   D3D12_RESOURCE_DESC desc;
   ID3D12Resource *resource = NULL;
   HRESULT options_hr;
   HRESULT create_hr;
   HRESULT removed_hr;

   memset(&options, 0, sizeof(options));
   options_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &options, (UINT)sizeof(options));
   printf(D12P_ADV_TAG
          " a%u test=adv_til3d_reserved INFO width=64 height=64 depth=32 format=R8G8B8A8_UNORM mips=1 "
          "samples=1 layout=64KB_UNDEFINED_SWIZZLE\n",
          idx);
   printf(D12P_ADV_TAG " a%u test=adv_til3d_reserved stage=options hr=0x%08lx TiledResourcesTier=%u\n", idx,
          (unsigned long)options_hr, (unsigned)options.TiledResourcesTier);

   memset(&desc, 0, sizeof(desc));
   desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
   desc.Width = 64;
   desc.Height = 64;
   desc.DepthOrArraySize = 32;
   desc.MipLevels = 1;
   desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   desc.SampleDesc.Count = 1;
   desc.Layout = D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE;
   desc.Flags = D3D12_RESOURCE_FLAG_NONE;
   create_hr = dev->lpVtbl->CreateReservedResource(dev, &desc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&resource);
   removed_hr = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_ADV_TAG " a%u test=adv_til3d_reserved stage=create hr=0x%08lx created=%u removed=0x%08lx\n", idx,
          (unsigned long)create_hr, resource != NULL ? 1u : 0u, (unsigned long)removed_hr);
   if (SUCCEEDED(options_hr) && options.TiledResourcesTier >= D3D12_TILED_RESOURCES_TIER_3)
      printf(D12P_ADV_TAG " a%u test=adv_til3d_reserved NOTE tier3_reported\n", idx);
   if (resource != NULL)
      resource->lpVtbl->Release(resource);
   d12p_test("adv_til3d_reserved", 1, "");
}

static const D12P_SUBTEST d12p_adv_tests[] = {
   { "adv_caps", d12p_adv_caps, NULL },
   { "adv_prot_caps", d12p_adv_prot_caps, NULL },
   { "adv_prot_create", d12p_adv_prot_create, NULL },
   { "adv_prot_set_null", d12p_adv_prot_set_null, NULL },
   { "adv_til3d_reserved", d12p_adv_til3d_reserved, NULL },
};
static const D12P_GROUP d12p_adv_group = {
   d12p_adv_tests, (unsigned)(sizeof(d12p_adv_tests) / sizeof(d12p_adv_tests[0])), NULL,
};

#endif
